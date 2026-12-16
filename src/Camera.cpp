#include "PCH.h"
#include "Camera.h"
#include "Screen.h"
#include "Settings.h"

namespace Camera
{
	namespace
	{
		constexpr std::size_t kUpdate = 3;
		constexpr std::size_t kCamera = 0x10;
		constexpr std::size_t kWorldFov = 0x13C;

		using Update_t = void (*)(void*, void*);

		struct View
		{
			std::string_view name;
			Update_t         update{ nullptr };
		};
		std::array<View, 2>           g_views{ { { ".?AVFirstPersonState@@" }, { ".?AVThirdPersonState@@" } } };
		std::uintptr_t                g_cameraVtable{ 0 };
		std::atomic<const std::byte*> g_camera{ nullptr };

		float FieldOfView(const std::byte* a_camera) { return *reinterpret_cast<const float*>(a_camera + kWorldFov); }

		template <std::size_t I>
		void UpdateThunk(void* a_state, void* a_next)
		{
			if (!g_camera.load(std::memory_order_relaxed)) {
				const auto* const camera = *reinterpret_cast<const std::byte* const*>(static_cast<const std::byte*>(a_state) + kCamera);
				if (camera && *reinterpret_cast<const std::uintptr_t*>(camera) == g_cameraVtable) {
					g_camera.store(camera, std::memory_order_release);
					logger::info("Perspective correction: field of view {:.1f} degrees", FieldOfView(camera));
				}
			}
			if (Settings::GetSingleton().perspectiveCorrection.load(std::memory_order_relaxed)) {
				Screen::Refresh();
			}
			g_views[I].update(a_state, a_next);
		}

		bool Follow(std::uintptr_t* a_vtable, Update_t& a_original, Update_t a_thunk)
		{
			auto* const slot = a_vtable + kUpdate;
			DWORD       old{};
			if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old)) {
				return false;
			}
			a_original = reinterpret_cast<Update_t>(*slot);
			std::atomic_ref(*slot).store(reinterpret_cast<std::uintptr_t>(a_thunk));
			VirtualProtect(slot, sizeof(*slot), old, &old);
			return true;
		}

		std::uintptr_t* FindVtable(std::string_view a_class)
		{
			const auto  base = reinterpret_cast<std::uintptr_t>(::GetModuleHandleW(nullptr));
			const auto* headers = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
			std::vector<std::string_view> sections;
			const auto*                   section = IMAGE_FIRST_SECTION(headers);
			for (int i = 0; i < headers->FileHeader.NumberOfSections; ++i, ++section) {
				const std::string_view name(reinterpret_cast<const char*>(section->Name), strnlen(reinterpret_cast<const char*>(section->Name), IMAGE_SIZEOF_SHORT_NAME));
				if (name == ".rdata" || name == ".data") {
					sections.emplace_back(reinterpret_cast<const char*>(base + section->VirtualAddress), section->Misc.VirtualSize);
				}
			}
			const std::string_view name(a_class.data(), a_class.size() + 1);
			std::uintptr_t         type = 0;
			for (const auto& data : sections) {
				if (const auto found = data.find(name); found != std::string_view::npos) {
					type = reinterpret_cast<std::uintptr_t>(data.data()) + found - 16;
				}
			}
			if (!type) {
				return nullptr;
			}
			const auto     typeOffset = static_cast<std::uint32_t>(type - base);
			std::uintptr_t locator = 0;
			for (const auto& data : sections) {
				const auto* words = reinterpret_cast<const std::uint32_t*>(data.data());
				for (std::size_t i = 3; i + 2 < data.size() / sizeof(std::uint32_t); ++i) {
					const auto start = reinterpret_cast<std::uintptr_t>(words + i - 3);
					if (words[i] == typeOffset && words[i - 3] == 1 && words[i - 2] == 0 && words[i + 2] == start - base) {
						locator = start;
					}
				}
			}
			if (!locator) {
				return nullptr;
			}
			for (const auto& data : sections) {
				auto* words = reinterpret_cast<std::uintptr_t*>(const_cast<char*>(data.data()));
				for (std::size_t i = 0; i + 1 < data.size() / sizeof(std::uintptr_t); ++i) {
					if (words[i] == locator) {
						return words + i + 1;
					}
				}
			}
			return nullptr;
		}
	}

	bool Supported() { return !REL::Module::IsVR(); }

	void Install()
	{
		static std::once_flag once;
		std::call_once(once, [] {
			if (!Supported()) {
				logger::warn("Perspective correction is not available in VR");
				return;
			}
			const auto* const camera = FindVtable(".?AVPlayerCamera@@");
			auto* const       first = FindVtable(g_views[0].name);
			auto* const       third = FindVtable(g_views[1].name);
			if (!camera || !first || !third) {
				logger::error("Perspective correction: the game's camera was not found, it stays off");
				return;
			}
			g_cameraVtable = reinterpret_cast<std::uintptr_t>(camera);
			if (!Follow(first, g_views[0].update, &UpdateThunk<0>) || !Follow(third, g_views[1].update, &UpdateThunk<1>)) {
				logger::error("Perspective correction: the game's camera could not be followed");
				return;
			}
			logger::info("Perspective correction: waiting for the game's camera");
		});
	}

	float PerspectiveScale()
	{
		const auto& settings = Settings::GetSingleton();
		if (!settings.perspectiveCorrection.load(std::memory_order_relaxed)) {
			return 1.0f;
		}
		const auto* const camera = g_camera.load(std::memory_order_acquire);
		const float       fov = camera ? FieldOfView(camera) : 0.0f;
		if (!(fov >= 1.0f && fov <= 170.0f)) {
			return 1.0f;
		}
		return 0.5f * Screen::Factor() / std::tan(fov * std::numbers::pi_v<float> / 360.0f);
	}
}
