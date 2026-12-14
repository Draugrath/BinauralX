#include "PCH.h"
#include "Hrtf.h"
#include "Binaural.h"
#include "Settings.h"

#include <X3DAudio.h>

namespace Hrtf
{
	namespace
	{
		struct DSPSettings
		{
			float*        matrix;
			float*        delays;
			std::uint32_t src;
			std::uint32_t dst;
			float         lpfDirect;
			float         lpfReverb;
			float         reverbLevel;
			float         doppler;
			float         angle;
			float         distance;
		};

#pragma pack(push, 1)
		struct EffectDescriptor
		{
			::IUnknown*   effect;
			BOOL          initialState;
			std::uint32_t outputChannels;
		};
		struct EffectChain
		{
			std::uint32_t           count;
			const EffectDescriptor* descriptors;
		};
		struct SendDescriptor
		{
			std::uint32_t flags;
			void*         voice;
		};
		struct VoiceSends
		{
			std::uint32_t         count;
			const SendDescriptor* descriptors;
		};
		struct VoiceDetails
		{
			std::uint32_t flags, channels, rate;
		};
#pragma pack(pop)
		static_assert(sizeof(VoiceSends) == 12 && sizeof(SendDescriptor) == 12 && sizeof(VoiceDetails) == 12);
		static_assert(sizeof(EffectChain) == 12 && sizeof(EffectDescriptor) == 16);

		using Calculate_t = void (*)(const void*, const X3DAUDIO_LISTENER*, const X3DAUDIO_EMITTER*, std::uint32_t, DSPSettings*);
		using CoCreateInstance_t = HRESULT(__stdcall*)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID*);
		using CreateMasteringVoice_t = HRESULT(__stdcall*)(void*, void**, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, const void*);
		using CreateSourceVoice_t = HRESULT(__stdcall*)(void*, void**, const WAVEFORMATEX*, std::uint32_t, float, void*, const void*, const EffectChain*);
		using GetDeviceDetails_t = HRESULT(__stdcall*)(void*, std::uint32_t, void*);
		using GetVoiceDetails_t = void(__stdcall*)(void*, VoiceDetails*);
		using SetOutputMatrix_t = HRESULT(__stdcall*)(void*, void*, std::uint32_t, std::uint32_t, const float*, std::uint32_t);
		using DestroyVoice_t = void(__stdcall*)(void*);

		constexpr std::uint32_t kCalculateMatrix = 0x1;
		constexpr std::uint32_t kGameChannels = 6;
		constexpr std::size_t   kGetVoiceDetails = 0;
		constexpr std::size_t   kGetDeviceDetails = 4;
		constexpr std::size_t   kCreateSourceVoice = 8;
		constexpr std::size_t   kCreateMasteringVoice = 10;
		constexpr std::size_t   kSetOutputMatrix = 16;
		constexpr std::size_t   kDestroyVoice = 18;
		constexpr double        kFront = 81.0 / 275.0, kCentre = 229.0 / 1100.0, kRearSame = 277.0 / 1100.0, kRearOther = 17.0 / 110.0;
		constexpr double        kBinauralLevel = 0.70710678118654752;
		constexpr float         kDistanceStrength = 2.0f;
		constexpr float         kFadeStart = 210.0f, kFadeFull = 560.0f;
		constexpr std::uint32_t kFadeSteps = 10;
		constexpr std::size_t   kGameSoundVoice = 0x128;
		constexpr std::size_t   kGameSoundDsp = 0x130;
		constexpr std::uint32_t kVoiceCategory = 0x000876BB, kVoiceGeneralCategory = 0x000876BD;

		constexpr GUID kXAudio2{ 0x5a508685, 0xa254, 0x4fba, { 0x9b, 0x82, 0x9a, 0x24, 0xb0, 0x03, 0x06, 0xaf } };
		constexpr GUID kXAudio2Debug{ 0xdb05ea35, 0x0329, 0x4d4b, { 0xa5, 0x3a, 0x6d, 0xea, 0xd0, 0x3d, 0x38, 0x52 } };
		constexpr GUID kIXAudio2{ 0x8bcf1f58, 0x9fe7, 0x4583, { 0x8a, 0xc6, 0xe2, 0xad, 0xc4, 0x65, 0xc8, 0xbb } };
		bool           Same(const GUID& a, const GUID& b) { return std::memcmp(&a, &b, sizeof(GUID)) == 0; }

		Calculate_t            g_next{ nullptr };
		CoCreateInstance_t     g_coCreateInstance{ nullptr };
		CreateMasteringVoice_t g_createMasteringVoice{ nullptr };
		CreateSourceVoice_t    g_createSourceVoice{ nullptr };
		void*                  g_engine{ nullptr };
		void*                  g_master{ nullptr };
		std::atomic<bool>      g_active{ false };

		std::atomic<State>         g_state{ State::kNotInstalled };
		std::atomic<std::uint32_t> g_gameChannels{ 0 }, g_deviceChannels{ 0 }, g_deviceRate{ 0 };

		struct VoiceClass
		{
			void**            vtable;
			SetOutputMatrix_t setOutputMatrix;
			DestroyVoice_t    destroyVoice;
		};
		std::mutex                                          g_lock;
		std::vector<VoiceClass>                             g_classes;
		std::unordered_map<void*, Binaural::Effect*>        g_voices;

		struct Pending
		{
			bool               valid;
			float              x, y, z;
			Binaural::Distance distance;
			const void*        voice;
		};
		thread_local Pending t_pending{};

		std::atomic<std::uint64_t> g_calcs{ 0 }, g_binauralSets{ 0 }, g_plainSets{ 0 }, g_otherSets{ 0 }, g_nullDest{ 0 }, g_otherSounds{ 0 }, g_voicesMade{ 0 }, g_voicesFailed{ 0 };
		std::atomic<std::int64_t>  g_lastLog{ 0 };

		void LogSummary()
		{
			if (!Settings::GetSingleton().log) {
				return;
			}
			const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
			auto       last = g_lastLog.load(std::memory_order_relaxed);
			if (now - last < std::chrono::duration_cast<std::chrono::steady_clock::duration>(10s).count() || !g_lastLog.compare_exchange_strong(last, now)) {
				return;
			}
			const auto c = Binaural::TakeCounters();
			std::size_t live = 0;
			{
				std::scoped_lock guard(g_lock);
				live = g_voices.size();
			}
			logger::info("Last 10 s: {} 3D calculations, {} binaural updates, {} plain updates, {} directions kept for another sound, {} other sends ({} without destination); voices with the effect {} live, {} made, {} failed; "
						 "{:.1f} s binaural audio, {:.1f} s passed through; effect locks {} ({} not binaural); effect time {:.1f} ms ({:.3f} % of one core)",
				g_calcs.exchange(0), g_binauralSets.exchange(0), g_plainSets.exchange(0), g_otherSounds.exchange(0), g_otherSets.exchange(0), g_nullDest.exchange(0), live, g_voicesMade.load(), g_voicesFailed.load(),
				c.binauralFrames / 48000.0, c.passFrames / 48000.0, c.locks, c.badLocks, c.effectMs, c.effectMs / 100.0);
			logger::info("Sample rates of new effects (sound file -> effect): {}", Binaural::TakeRates());
		}

		void Normalize(float& x, float& y, float& z)
		{
			const float len = std::sqrt(x * x + y * y + z * z);
			if (len < 1e-6f) {
				x = 0.0f, y = 0.0f, z = -1.0f;
				return;
			}
			x /= len, y /= len, z /= len;
		}

		float GameFade(float a_units, const X3DAUDIO_EMITTER& a_emitter)
		{
			const float at = a_emitter.CurveDistanceScaler > 0.0f ? a_units / a_emitter.CurveDistanceScaler : 1.0f;
			const auto* const curve = a_emitter.pVolumeCurve;
			if (!curve) {
				return at > 1.0f ? 1.0f / at : 1.0f;
			}
			if (!curve->pPoints || curve->PointCount == 0) {
				return 1.0f;
			}
			const auto* const points = curve->pPoints;
			if (at <= points[0].Distance) {
				return points[0].DSPSetting;
			}
			for (std::uint32_t i = 1; i < curve->PointCount; ++i) {
				if (at <= points[i].Distance) {
					const float span = points[i].Distance - points[i - 1].Distance;
					return span > 0.0f ? std::lerp(points[i - 1].DSPSetting, points[i].DSPSetting, (at - points[i - 1].Distance) / span) : points[i].DSPSetting;
				}
			}
			return points[curve->PointCount - 1].DSPSetting;
		}

		std::string_view ClassName(const void* a_object)
		{
			static const auto base = reinterpret_cast<std::uintptr_t>(::GetModuleHandleW(nullptr));
			static const auto size = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew)->OptionalHeader.SizeOfImage;
			const auto inGame = [](std::uintptr_t a_address) { return a_address >= base && a_address < base + size - 64; };
			const auto vtable = *static_cast<const std::uintptr_t*>(a_object);
			if (!inGame(vtable) || vtable % sizeof(void*) != 0) {
				return {};
			}
			const auto locator = reinterpret_cast<const std::uintptr_t*>(vtable)[-1];
			if (!inGame(locator)) {
				return {};
			}
			const auto type = base + reinterpret_cast<const std::uint32_t*>(locator)[3];
			return inGame(type) ? std::string_view(reinterpret_cast<const char*>(type + 16)) : std::string_view{};
		}

		const std::byte* GameSound(const DSPSettings* a_dsp)
		{
			const auto* const sound = reinterpret_cast<const std::byte*>(a_dsp) - kGameSoundDsp;
			return ClassName(sound) == ".?AVBSXAudio2GameSound@@" ? sound : nullptr;
		}

		const void* VoiceOf(const DSPSettings* a_dsp)
		{
			const auto* const sound = GameSound(a_dsp);
			return sound ? *reinterpret_cast<const void* const*>(sound + kGameSoundVoice) : nullptr;
		}

		bool IsVoiceLine(const DSPSettings* a_dsp)
		{
			const auto* const sound = GameSound(a_dsp);
			if (!sound) {
				return false;
			}
			const auto* const category = reinterpret_cast<const RE::BSGameSound*>(sound)->category;
			if (!category) {
				return false;
			}
			const auto name = ClassName(category);
			if (name.starts_with(".?AUNonDialogSubCategory@")) {
				return true;
			}
			if (name != ".?AVBGSSoundCategory@@") {
				return false;
			}
			for (const auto* form = static_cast<const RE::BGSSoundCategory*>(category); form; form = form->parentCategory) {
				if (form->GetFormID() == kVoiceCategory || form->GetFormID() == kVoiceGeneralCategory) {
					return true;
				}
			}
			return false;
		}

		float SoftFade(float a_units, const X3DAUDIO_EMITTER& a_emitter, float a_strength)
		{
			if (a_units <= kFadeStart) {
				return 1.0f;
			}
			const auto fade = [&](float a_at) { return std::clamp(GameFade(a_at, a_emitter), 0.0f, 1.0f); };
			const float soft = a_units < kFadeFull ? a_units : kFadeFull;
			const float step = (soft - kFadeStart) / kFadeSteps;
			float       gain = 1.0f;
			float       from = fade(kFadeStart);
			const auto  add = [&](float a_at, float a_share) {
				const float to = fade(a_at);
				if (from > 0.0f) {
					gain *= std::pow(to / from, a_strength * a_share);
				}
				from = to;
			};
			for (std::uint32_t i = 0; i < kFadeSteps; ++i) {
				const float t = (step * (static_cast<float>(i) + 0.5f)) / (kFadeFull - kFadeStart);
				add(kFadeStart + step * static_cast<float>(i + 1), t * t * (3.0f - 2.0f * t));
			}
			if (a_units > kFadeFull) {
				add(a_units, 1.0f);
			}
			return std::clamp(gain, 0.0f, 1.0f);
		}

		Binaural::Distance DistanceFor(float a_units, const X3DAUDIO_EMITTER& a_emitter, const DSPSettings* a_dsp)
		{
			const float strength = kDistanceStrength * Settings::GetSingleton().distanceEffect.load(std::memory_order_relaxed);
			if (strength <= 0.0f || !IsVoiceLine(a_dsp)) {
				return {};
			}
			return { SoftFade(a_units, a_emitter, strength), true };
		}

		void CalculateThunk(const void* a_instance, const X3DAUDIO_LISTENER* a_listener, const X3DAUDIO_EMITTER* a_emitter, std::uint32_t a_flags, DSPSettings* a_dsp)
		{
			g_next(a_instance, a_listener, a_emitter, a_flags, a_dsp);
			t_pending.valid = false;
			if (!g_active.load(std::memory_order_relaxed) || !Settings::GetSingleton().enabled.load(std::memory_order_relaxed) || !(a_flags & kCalculateMatrix) || !a_dsp || !a_listener || !a_emitter || (a_dsp->src != 1 && a_dsp->src != 2) || a_dsp->dst != kGameChannels) {
				return;
			}
			const auto& f = a_listener->OrientFront;
			const auto& t = a_listener->OrientTop;
			const X3DAUDIO_VECTOR r{ t.y * f.z - t.z * f.y, t.z * f.x - t.x * f.z, t.x * f.y - t.y * f.x };
			const X3DAUDIO_VECTOR d{ a_emitter->Position.x - a_listener->Position.x, a_emitter->Position.y - a_listener->Position.y, a_emitter->Position.z - a_listener->Position.z };
			float x = d.x * r.x + d.y * r.y + d.z * r.z;
			float y = d.x * t.x + d.y * t.y + d.z * t.z;
			float z = -(d.x * f.x + d.y * f.y + d.z * f.z);
			Normalize(x, y, z);
			t_pending = { true, x, y, z, DistanceFor(std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z), *a_emitter, a_dsp), VoiceOf(a_dsp) };
			g_calcs.fetch_add(1, std::memory_order_relaxed);
		}

		VoiceClass* ClassOf(void* a_voice)
		{
			auto** vtable = *static_cast<void***>(a_voice);
			for (auto& c : g_classes) {
				if (c.vtable == vtable) {
					return &c;
				}
			}
			return nullptr;
		}

		template <class T>
		T PatchSlot(void** a_vtable, std::size_t a_slot, void* a_thunk)
		{
			DWORD old{};
			VirtualProtect(&a_vtable[a_slot], sizeof(void*), PAGE_EXECUTE_READWRITE, &old);
			const auto original = reinterpret_cast<T>(a_vtable[a_slot]);
			a_vtable[a_slot] = a_thunk;
			VirtualProtect(&a_vtable[a_slot], sizeof(void*), old, &old);
			return original;
		}

		HRESULT __stdcall SetOutputMatrixThunk(void* a_voice, void* a_dest, std::uint32_t a_srcCh, std::uint32_t a_dstCh, const float* a_matrix, std::uint32_t a_op)
		{
			SetOutputMatrix_t  original{ nullptr };
			Binaural::Effect*  effect{ nullptr };
			bool               otherSound{ false };
			{
				std::scoped_lock guard(g_lock);
				const auto*      c = ClassOf(a_voice);
				original = c ? c->setOutputMatrix : nullptr;
				if (const auto it = g_voices.find(a_voice); it != g_voices.end()) {
					effect = it->second;
				}
				otherSound = t_pending.valid && t_pending.voice != a_voice && g_voices.contains(const_cast<void*>(t_pending.voice));
			}
			if (!original) {
				return E_FAIL;
			}
			if (!effect || !a_matrix || a_dstCh == 0 || a_dstCh > 64) {
				return original(a_voice, a_dest, a_srcCh, a_dstCh, a_matrix, a_op);
			}
			const auto&           layout = Binaural::LayoutOf(effect);
			std::array<float, Binaural::kStereo.out * 64> m{};
			const bool                   master = a_dest == g_master || a_dest == nullptr;
			if (!a_dest) {
				g_nullDest.fetch_add(1, std::memory_order_relaxed);
			}
			if (master && otherSound) {
				g_otherSounds.fetch_add(1, std::memory_order_relaxed);
			}
			if (master && t_pending.valid && !otherSound && a_dstCh == kGameChannels) {
				double power = 0.0;
				for (std::uint32_t s = 0; s < layout.in; ++s) {
					const double fl = a_matrix[0 * layout.in + s], fr = a_matrix[1 * layout.in + s], c = a_matrix[2 * layout.in + s], bl = a_matrix[4 * layout.in + s], br = a_matrix[5 * layout.in + s];
					const double foldLeft = kFront * fl + kCentre * c + kRearSame * bl + kRearOther * br;
					const double foldRight = kFront * fr + kCentre * c + kRearSame * br + kRearOther * bl;
					power += foldLeft * foldLeft + foldRight * foldRight;
					m[3 * layout.out + layout.plain + s] = a_matrix[3 * layout.in + s];
				}
				const double gain = std::sqrt(power / layout.in) * kBinauralLevel / kFront;
				m[0 * layout.out + layout.left] = static_cast<float>(gain);
				m[1 * layout.out + layout.right] = static_cast<float>(gain);
				Binaural::SetDirection(effect, true, t_pending.x, t_pending.y, t_pending.z, t_pending.distance);
				t_pending.valid = false;
				g_binauralSets.fetch_add(1, std::memory_order_relaxed);
			} else {
				if (master) {
					Binaural::SetDirection(effect, false, 0.0f, 0.0f, -1.0f);
					g_plainSets.fetch_add(1, std::memory_order_relaxed);
				} else {
					g_otherSets.fetch_add(1, std::memory_order_relaxed);
				}
				for (std::uint32_t d = 0; d < a_dstCh; ++d) {
					for (std::uint32_t s = 0; s < layout.in; ++s) {
						m[d * layout.out + layout.plain + s] = a_matrix[d * layout.in + s];
					}
				}
			}
			LogSummary();
			return original(a_voice, a_dest, layout.out, a_dstCh, m.data(), a_op);
		}

		void __stdcall DestroyVoiceThunk(void* a_voice)
		{
			DestroyVoice_t    original{ nullptr };
			Binaural::Effect* effect{ nullptr };
			{
				std::scoped_lock guard(g_lock);
				const auto*      c = ClassOf(a_voice);
				original = c ? c->destroyVoice : nullptr;
				if (const auto it = g_voices.find(a_voice); it != g_voices.end()) {
					effect = it->second;
					g_voices.erase(it);
				}
			}
			if (original) {
				original(a_voice);
			}
			Binaural::Release(effect);
		}

		void KeepDefaultLevels(void* a_voice, SetOutputMatrix_t a_set, const void* a_sends, bool a_gameEngine, const Binaural::Layout& a_layout)
		{
			const auto set = [&](void* a_dest, std::uint32_t a_channels) {
				if (a_channels == 0 || a_channels > 64) {
					return;
				}
				std::array<float, Binaural::kStereo.out * 64> m{};
				if (a_channels == 1) {
					for (std::uint32_t s = 0; s < a_layout.in; ++s) {
						m[a_layout.plain + s] = 1.0f / static_cast<float>(a_layout.in);
					}
				} else {
					m[0 * a_layout.out + a_layout.plain] = 1.0f;
					m[1 * a_layout.out + a_layout.plain + a_layout.in - 1] = 1.0f;
				}
				a_set(a_voice, a_dest, a_layout.out, a_channels, m.data(), 0);
			};
			const auto* const sends = static_cast<const VoiceSends*>(a_sends);
			if (!sends) {
				if (a_gameEngine) {
					set(g_master, kGameChannels);
				}
				return;
			}
			for (std::uint32_t i = 0; i < sends->count && sends->descriptors; ++i) {
				auto* const voice = sends->descriptors[i].voice;
				if (!voice) {
					continue;
				}
				VoiceDetails details{};
				reinterpret_cast<GetVoiceDetails_t>((*static_cast<void***>(voice))[kGetVoiceDetails])(voice, &details);
				set(voice, details.channels);
			}
		}

		HRESULT __stdcall CreateSourceVoiceThunk(void* a_engine, void** a_voice, const WAVEFORMATEX* a_format, std::uint32_t a_flags, float a_maxRatio, void* a_callback, const void* a_sends,
			const EffectChain* a_chain)
		{
			const std::uint32_t channels = a_format ? a_format->nChannels : 0;
			const bool          chainSame = !a_chain || !a_chain->count || !a_chain->descriptors || a_chain->descriptors[a_chain->count - 1].outputChannels == channels;
			if (!g_active.load() || (channels != 1 && (channels != 2 || a_engine != g_engine)) || !chainSame) {
				return g_createSourceVoice(a_engine, a_voice, a_format, a_flags, a_maxRatio, a_callback, a_sends, a_chain);
			}
			const auto& layout = channels == 1 ? Binaural::kMono : Binaural::kStereo;
			auto* const effect = Binaural::Create(layout);
			if (!effect) {
				return g_createSourceVoice(a_engine, a_voice, a_format, a_flags, a_maxRatio, a_callback, a_sends, a_chain);
			}
			Binaural::SetFileRate(effect, a_format->nSamplesPerSec);
			std::vector<EffectDescriptor> descriptors;
			if (a_chain && a_chain->count && a_chain->descriptors) {
				descriptors.assign(a_chain->descriptors, a_chain->descriptors + a_chain->count);
			}
			descriptors.push_back({ Binaural::AsUnknown(effect), TRUE, layout.out });
			const EffectChain chain{ static_cast<std::uint32_t>(descriptors.size()), descriptors.data() };
			auto              result = g_createSourceVoice(a_engine, a_voice, a_format, a_flags, a_maxRatio, a_callback, a_sends, &chain);
			if (FAILED(result) || !a_voice || !*a_voice) {
				Binaural::Release(effect);
				if (g_voicesFailed.fetch_add(1) < 5) {
					logger::error("Source voice with the effect failed (0x{:X}); made without it", static_cast<std::uint32_t>(result));
				}
				return g_createSourceVoice(a_engine, a_voice, a_format, a_flags, a_maxRatio, a_callback, a_sends, a_chain);
			}
			SetOutputMatrix_t setOutputMatrix{ nullptr };
			{
				std::scoped_lock guard(g_lock);
				if (!ClassOf(*a_voice)) {
					auto** vtable = *static_cast<void***>(*a_voice);
					g_classes.push_back({ vtable, PatchSlot<SetOutputMatrix_t>(vtable, kSetOutputMatrix, reinterpret_cast<void*>(SetOutputMatrixThunk)),
						PatchSlot<DestroyVoice_t>(vtable, kDestroyVoice, reinterpret_cast<void*>(DestroyVoiceThunk)) });
					logger::info("Source voice class {} hooked", g_classes.size());
				}
				g_voices[*a_voice] = effect;
				setOutputMatrix = ClassOf(*a_voice)->setOutputMatrix;
			}
			KeepDefaultLevels(*a_voice, setOutputMatrix, a_sends, a_engine == g_engine, layout);
			g_voicesMade.fetch_add(1, std::memory_order_relaxed);
			return result;
		}

		HRESULT __stdcall CreateMasteringVoiceThunk(void* a_engine, void** a_voice, std::uint32_t a_channels, std::uint32_t a_rate, std::uint32_t a_flags, std::uint32_t a_device, const void* a_chain)
		{
			std::array<std::byte, 2048> details{};
			const auto                  get = reinterpret_cast<GetDeviceDetails_t>((*static_cast<void***>(a_engine))[kGetDeviceDetails]);
			std::uint16_t               channels{};
			std::uint32_t               rate{};
			const auto                  hr = get(a_engine, a_device, details.data());
			if (SUCCEEDED(hr)) {
				std::memcpy(&channels, details.data() + 1028 + 2, sizeof(channels));
				std::memcpy(&rate, details.data() + 1028 + 4, sizeof(rate));
			}
			const bool on = a_channels == kGameChannels;
			HRESULT    result = E_FAIL;
			if (on && channels > 2) {
				const auto* const             chain = static_cast<const EffectChain*>(a_chain);
				std::vector<EffectDescriptor> descriptors;
				if (chain && chain->count && chain->descriptors) {
					descriptors.assign(chain->descriptors, chain->descriptors + chain->count);
				}
				auto* const fold = Binaural::CreateFold(channels);
				descriptors.push_back({ fold, TRUE, kGameChannels });
				const EffectChain withFold{ static_cast<std::uint32_t>(descriptors.size()), descriptors.data() };
				result = g_createMasteringVoice(a_engine, a_voice, a_channels, a_rate, a_flags, a_device, &withFold);
				fold->Release();
				if (FAILED(result)) {
					logger::error("Output with the stereo fold failed (0x{:X}); made without it", static_cast<std::uint32_t>(result));
				}
			}
			if (FAILED(result)) {
				result = g_createMasteringVoice(a_engine, a_voice, a_channels, a_rate, a_flags, a_device, a_chain);
			}
			if (FAILED(result) || !a_voice || !*a_voice) {
				return result;
			}
			g_master = *a_voice;
			g_active.store(on);
			g_gameChannels.store(a_channels);
			g_deviceChannels.store(channels);
			g_deviceRate.store(rate);
			g_state.store(on ? State::kReady : State::kWrongMix);
			logger::info("Game mix {} channels, device {} channels {} Hz: {}", a_channels, channels, rate, on ? "binaural on for 3D sounds" : "nothing changed (not a 6 channel game mix)");
			return result;
		}

		HRESULT __stdcall CoCreateInstanceThunk(REFCLSID a_clsid, LPUNKNOWN a_outer, DWORD a_context, REFIID a_iid, LPVOID* a_out)
		{
			const auto result = g_coCreateInstance(a_clsid, a_outer, a_context, a_iid, a_out);
			if (SUCCEEDED(result) && a_out && *a_out && !g_engine && (Same(a_clsid, kXAudio2) || Same(a_clsid, kXAudio2Debug)) && Same(a_iid, kIXAudio2)) {
				g_engine = *a_out;
				auto** vtable = *static_cast<void***>(g_engine);
				g_createMasteringVoice = PatchSlot<CreateMasteringVoice_t>(vtable, kCreateMasteringVoice, reinterpret_cast<void*>(CreateMasteringVoiceThunk));
				g_createSourceVoice = PatchSlot<CreateSourceVoice_t>(vtable, kCreateSourceVoice, reinterpret_cast<void*>(CreateSourceVoiceThunk));
				logger::info("XAudio2 created: voice creation hooked");
			}
			return result;
		}

		std::filesystem::path PhononPath()
		{
			HMODULE self{ nullptr };
			GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&PhononPath), &self);
			std::wstring buffer(MAX_PATH, L'\0');
			const auto   size = GetModuleFileNameW(self, buffer.data(), static_cast<DWORD>(buffer.size()));
			buffer.resize(size);
			return std::filesystem::path(buffer).parent_path() / "BinauralX" / "phonon.dll";
		}
	}

	void Install()
	{
		g_state.store(State::kFailed);
		if (!Binaural::Initialize(PhononPath())) {
			logger::error("Nothing installed");
			return;
		}
		const auto create = SKSE::PatchIAT(CoCreateInstanceThunk, "ole32.dll", "CoCreateInstance");
		if (!create) {
			logger::error("CoCreateInstance import not found, nothing installed");
			return;
		}
		g_coCreateInstance = reinterpret_cast<CoCreateInstance_t>(create);
		const auto calculate = SKSE::PatchIAT(CalculateThunk, "X3DAudio1_7.dll", "X3DAudioCalculate");
		if (!calculate) {
			SKSE::PatchIAT(create, "ole32.dll", "CoCreateInstance");
			logger::error("X3DAudioCalculate import not found, nothing installed");
			return;
		}
		g_next = reinterpret_cast<Calculate_t>(calculate);
		g_state.store(State::kWaiting);
		logger::info("Installed: X3DAudioCalculate and CoCreateInstance imports");
	}

	Status GetStatus() { return { g_state.load(), g_gameChannels.load(), g_deviceChannels.load(), g_deviceRate.load() }; }

	Output GetOutput() { return { g_engine, g_master, g_gameChannels.load() }; }

	void Calculate(const void* a_instance, const void* a_listener, const void* a_emitter, std::uint32_t a_flags, void* a_dsp)
	{
		CalculateThunk(a_instance, static_cast<const X3DAUDIO_LISTENER*>(a_listener), static_cast<const X3DAUDIO_EMITTER*>(a_emitter), a_flags, static_cast<DSPSettings*>(a_dsp));
	}
}
