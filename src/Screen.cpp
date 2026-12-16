#include "PCH.h"
#include "Screen.h"
#include "Settings.h"

namespace Screen
{
	namespace
	{
		constexpr float         kInch = 2.54f;
		constexpr float         kWide = 16.0f / 9.0f;
		constexpr float         kUnknownInches = 27.0f;
		constexpr float         kTvInches = 45.0f;
		constexpr float         kMonitorDistance = 60.0f;
		constexpr float         kTvDistance = 250.0f;
		constexpr std::uint64_t kInterval = 2000;

		struct Size
		{
			float width{ 0.0f }, height{ 0.0f };
		};

		std::mutex                 g_lock;
		std::atomic<std::uint64_t> g_next{ 0 };
		std::atomic<float>         g_inches{ kUnknownInches }, g_picture{ 0.0f };
		std::atomic<bool>          g_found{ false };

		float Diagonal(float a_width, float a_height) { return std::sqrt(a_width * a_width + a_height * a_height); }

		Size ReadEdid(const std::vector<BYTE>& a_edid)
		{
			constexpr std::array<BYTE, 8> kHeader{ 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00 };
			if (a_edid.size() < 128 || !std::equal(kHeader.begin(), kHeader.end(), a_edid.begin())) {
				return {};
			}
			const Size whole{ static_cast<float>(a_edid[21]), static_cast<float>(a_edid[22]) };
			if (whole.width < 10.0f || whole.height < 5.0f || (whole.width == 16.0f && (whole.height == 9.0f || whole.height == 10.0f))) {
				return {};
			}
			const auto* const timing = a_edid.data() + 54;
			if (timing[0] || timing[1]) {
				const Size exact{ static_cast<float>(timing[12] | (timing[14] & 0xF0) << 4) / 10.0f, static_cast<float>(timing[13] | (timing[14] & 0x0F) << 8) / 10.0f };
				if (std::fabs(exact.width - whole.width) <= 1.5f && std::fabs(exact.height - whole.height) <= 1.5f) {
					return exact;
				}
			}
			return whole;
		}

		Size MonitorSize(const wchar_t* a_device)
		{
			DISPLAY_DEVICEW monitor{};
			monitor.cb = sizeof(monitor);
			for (DWORD i = 0; EnumDisplayDevicesW(a_device, i, &monitor, EDD_GET_DEVICE_INTERFACE_NAME); ++i) {
				if (!(monitor.StateFlags & DISPLAY_DEVICE_ACTIVE)) {
					continue;
				}
				std::wstring id(monitor.DeviceID);
				const auto   first = id.find(L'#');
				const auto   second = first == std::wstring::npos ? first : id.find(L'#', first + 1);
				const auto   third = second == std::wstring::npos ? second : id.find(L'#', second + 1);
				if (third == std::wstring::npos) {
					continue;
				}
				const auto key = L"SYSTEM\\CurrentControlSet\\Enum\\DISPLAY\\" + id.substr(first + 1, second - first - 1) + L"\\" + id.substr(second + 1, third - second - 1) + L"\\Device Parameters";
				DWORD      bytes = 0;
				if (RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), L"EDID", RRF_RT_REG_BINARY, nullptr, nullptr, &bytes) != ERROR_SUCCESS) {
					continue;
				}
				std::vector<BYTE> edid(bytes);
				if (RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), L"EDID", RRF_RT_REG_BINARY, nullptr, edid.data(), &bytes) == ERROR_SUCCESS) {
					return ReadEdid(edid);
				}
			}
			return {};
		}

		HWND GameWindow()
		{
			struct Search
			{
				HWND window{ nullptr };
				LONG area{ 0 };
			} search;
			EnumWindows(
				[](HWND a_window, LPARAM a_search) -> BOOL {
					auto& best = *reinterpret_cast<Search*>(a_search);
					DWORD process = 0;
					GetWindowThreadProcessId(a_window, &process);
					RECT rect{};
					if (process == GetCurrentProcessId() && IsWindowVisible(a_window) && !IsIconic(a_window) && GetClientRect(a_window, &rect) && rect.right * rect.bottom > best.area) {
						best = { a_window, rect.right * rect.bottom };
					}
					return TRUE;
				},
				reinterpret_cast<LPARAM>(&search));
			return search.window;
		}
	}

	void Refresh()
	{
		const auto now = GetTickCount64();
		auto       next = g_next.load(std::memory_order_relaxed);
		if (now < next || !g_next.compare_exchange_strong(next, now + kInterval)) {
			return;
		}
		std::scoped_lock guard(g_lock);
		const auto       window = GameWindow();
		const auto       monitor = MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY);
		MONITORINFOEXW   info{};
		info.cbSize = sizeof(info);
		if (!GetMonitorInfoW(monitor, &info)) {
			return;
		}
		const float pixelsWide = static_cast<float>(info.rcMonitor.right - info.rcMonitor.left);
		const float pixelsHigh = static_cast<float>(info.rcMonitor.bottom - info.rcMonitor.top);
		if (pixelsWide <= 0.0f || pixelsHigh <= 0.0f) {
			return;
		}

		static std::wstring device;
		static Size         reported;
		if (device != info.szDevice) {
			device = info.szDevice;
			reported = MonitorSize(info.szDevice);
		}
		Size size = reported;
		if ((size.width > size.height) != (pixelsWide > pixelsHigh)) {
			std::swap(size.width, size.height);
		}
		const bool  found = size.height > 0.0f;
		const float set = Settings::GetSingleton().screenSize.load(std::memory_order_relaxed);
		if (set > 0.0f) {
			size.height = set * kInch * pixelsHigh / Diagonal(pixelsWide, pixelsHigh);
		}
		const float inches = set > 0.0f ? set : found ? Diagonal(size.width, size.height) / kInch : kUnknownInches;
		float       height = set > 0.0f || found ? size.height : kUnknownInches * kInch * 9.0f / Diagonal(16.0f, 9.0f);
		RECT        client{};
		if (window && GetClientRect(window, &client) && client.bottom > 0) {
			height *= (std::min)(static_cast<float>(client.bottom) / pixelsHigh, 1.0f);
		}
		const float picture = height * kWide;
		g_found.store(found, std::memory_order_relaxed);
		g_inches.store(inches, std::memory_order_relaxed);
		if (std::fabs(g_picture.exchange(picture, std::memory_order_relaxed) - picture) > 0.05f) {
			logger::info("Perspective correction: screen {:.1f} inches ({}), picture {:.1f} cm high, distance {:.0f} cm, factor {:.2f}", inches, set > 0.0f ? "from the INI" : found ? "found" : "not found", height, Distance(), Factor());
		}
	}

	Info Get() { return { g_inches.load(std::memory_order_relaxed), g_picture.load(std::memory_order_relaxed), g_found.load(std::memory_order_relaxed) }; }

	float Distance()
	{
		const float set = Settings::GetSingleton().screenDistance.load(std::memory_order_relaxed);
		return set > 0.0f ? set : g_inches.load(std::memory_order_relaxed) > kTvInches ? kTvDistance : kMonitorDistance;
	}

	float Factor()
	{
		const float picture = g_picture.load(std::memory_order_relaxed);
		return picture > 0.0f ? std::clamp(picture / Distance(), 0.1f, 4.0f) : 1.0f;
	}
}
