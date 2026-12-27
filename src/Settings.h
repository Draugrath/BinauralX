#pragma once

#include "PCH.h"

class Settings
{
public:
	static Settings& GetSingleton()
	{
		static Settings instance;
		return instance;
	}

	static constexpr const char* kPath = "Data/SKSE/Plugins/BinauralX.ini";
	static constexpr int         kHrtfCount = 4;
	static constexpr int         kCustomHrtf = kHrtfCount;
	static constexpr float       kMaxHrtfVolume = 5.0f;
	static constexpr float       kDefaultHrtfVolume = 1.3f;
	static constexpr float       kMaxOtherVolume = 2.0f;
	static constexpr float       kMinScreenDistance = 30.0f;
	static constexpr float       kMaxScreenDistance = 400.0f;
	static constexpr float       kMinScreenSize = 5.0f;
	static constexpr float       kMaxScreenSize = 300.0f;

	void Load()
	{
		std::ifstream file(kPath);
		std::string   line;
		while (std::getline(file, line)) {
			const auto equals = line.find('=');
			if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[' || equals == std::string::npos) {
				continue;
			}
			const auto key = Trim(line.substr(0, equals));
			const auto value = Trim(line.substr(equals + 1));
			const bool on = value == "true" || value == "1";
			if (key == "bEnabled") {
				enabled = on;
			} else if (key == "bLog") {
				log = on;
			} else if (key == "bRMSNormalization") {
				rmsNormalization = on;
			} else if (key == "iHRTF") {
				hrtf = std::clamp(std::atoi(value.c_str()), 0, kCustomHrtf);
			} else if (key == "sCustomHRTF") {
				SetCustomHrtf(value);
			} else if (key == "fHRTFVolume") {
				hrtfVolume = std::fmin(std::fmax(std::strtof(value.c_str(), nullptr), 0.0f), kMaxHrtfVolume);
			} else if (key == "fOtherVolume") {
				otherVolume = std::fmin(std::fmax(std::strtof(value.c_str(), nullptr), 0.0f), kMaxOtherVolume);
			} else if (key == "fDistanceEffect") {
				distanceEffect = std::clamp(std::strtof(value.c_str(), nullptr), 0.0f, 1.0f);
			} else if (key == "bPerspectiveCorrection") {
				perspectiveCorrection = on;
			} else if (key == "fScreenDistance") {
				screenDistance = Automatic(value, kMinScreenDistance, kMaxScreenDistance);
			} else if (key == "fScreenSize") {
				screenSize = Automatic(value, kMinScreenSize, kMaxScreenSize);
			}
		}
		logger::info("Settings: enabled {}, log {}, HRTF {}, RMS normalization {}, HRTF volume {:.2f}, other sounds volume {:.2f}, distance effect {:.2f}, perspective correction {}, screen distance {:.0f}, screen size {:.1f}", enabled.load(), log.load(), hrtf.load(), rmsNormalization.load(), hrtfVolume.load(), otherVolume.load(), distanceEffect.load(), perspectiveCorrection.load(), screenDistance.load(), screenSize.load());
	}

	void Save() const
	{
		std::string text;
		{
			std::ifstream file(kPath, std::ios::binary);
			text.assign(std::istreambuf_iterator<char>(file), {});
		}
		SetBool(text, "bEnabled", enabled);
		if (const auto old = Find(text, "iHRTF"); !old || std::atoi(old->value.c_str()) != hrtf) {
			Set(text, "iHRTF", std::format("{}", hrtf.load()));
		}
		if (const auto custom = CustomHrtf(), saved = SavedText(text, "sCustomHRTF"); custom != saved) {
			Set(text, "sCustomHRTF", custom);
		}
		SetBool(text, "bRMSNormalization", rmsNormalization);
		if (const auto old = Find(text, "fHRTFVolume"); !old || std::strtof(old->value.c_str(), nullptr) != hrtfVolume) {
			Set(text, "fHRTFVolume", std::format("{:.2f}", hrtfVolume.load()));
		}
		if (const auto old = Find(text, "fOtherVolume"); !old || std::strtof(old->value.c_str(), nullptr) != otherVolume) {
			Set(text, "fOtherVolume", std::format("{:.2f}", otherVolume.load()));
		}
		if (const auto old = Find(text, "fDistanceEffect"); !old || std::strtof(old->value.c_str(), nullptr) != distanceEffect) {
			Set(text, "fDistanceEffect", std::format("{:.2f}", distanceEffect.load()));
		}
		SetBool(text, "bPerspectiveCorrection", perspectiveCorrection);
		if (const auto old = Find(text, "fScreenDistance"); !old || Automatic(old->value, kMinScreenDistance, kMaxScreenDistance) != screenDistance) {
			Set(text, "fScreenDistance", std::format("{:.0f}", screenDistance.load()));
		}
		if (!Find(text, "fScreenSize")) {
			Set(text, "fScreenSize", std::format("{:g}", screenSize.load()));
		}
		SetBool(text, "bLog", log);

		std::ofstream file(kPath, std::ios::binary | std::ios::trunc);
		file.write(text.data(), static_cast<std::streamsize>(text.size()));
		file.close();
		if (file) {
			logger::info("Settings saved: enabled {}, log {}, HRTF {}, RMS normalization {}, HRTF volume {:.2f}, other sounds volume {:.2f}, distance effect {:.2f}, perspective correction {}, screen distance {:.0f}, screen size {:.1f}", enabled.load(), log.load(), hrtf.load(), rmsNormalization.load(), hrtfVolume.load(), otherVolume.load(), distanceEffect.load(), perspectiveCorrection.load(), screenDistance.load(), screenSize.load());
		} else {
			logger::error("Settings not saved: {} could not be written", kPath);
		}
	}

	std::string CustomHrtf() const
	{
		std::scoped_lock guard(customLock);
		return customHrtf;
	}

	void SetCustomHrtf(const std::string& a_file)
	{
		std::scoped_lock guard(customLock);
		customHrtf = a_file;
	}

	std::atomic<bool>  enabled{ true };
	std::atomic<bool>  log{ false };
	std::atomic<int>   hrtf{ 3 };
	std::atomic<bool>  rmsNormalization{ true };
	std::atomic<float> hrtfVolume{ kDefaultHrtfVolume };
	std::atomic<float> otherVolume{ 1.0f };
	std::atomic<float> distanceEffect{ 0.2f };
	std::atomic<bool>  perspectiveCorrection{ false };
	std::atomic<float> screenDistance{ 0.0f };
	std::atomic<float> screenSize{ 0.0f };

private:
	mutable std::mutex customLock;
	std::string        customHrtf;

	struct Entry
	{
		std::size_t begin, size;
		std::string value;
	};

	static std::optional<Entry> Find(const std::string& a_text, std::string_view a_key)
	{
		std::optional<Entry> found;
		for (std::size_t start = 0; start < a_text.size();) {
			const auto end = (std::min)(a_text.find('\n', start), a_text.size());
			const auto line = a_text.substr(start, end - start);
			const auto equals = line.find('=');
			if (line[0] != '#' && line[0] != ';' && line[0] != '[' && equals != std::string::npos && Trim(line.substr(0, equals)) == a_key) {
				const auto value = Trim(line.substr(equals + 1));
				const auto offset = value.empty() ? equals + (line.compare(equals + 1, 1, " ") == 0 ? 2 : 1) : line.find(value, equals + 1);
				found = Entry{ start + offset, value.size(), value };
			}
			start = end + 1;
		}
		return found;
	}

	static std::string SavedText(const std::string& a_text, std::string_view a_key)
	{
		const auto entry = Find(a_text, a_key);
		return entry ? entry->value : std::string{};
	}

	static void Set(std::string& a_text, std::string_view a_key, const std::string& a_value)
	{
		if (const auto entry = Find(a_text, a_key)) {
			a_text.replace(entry->begin, entry->size, a_value);
			return;
		}
		const std::string newline = a_text.empty() || a_text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
		if (a_text.empty()) {
			a_text = "[General]" + newline;
		} else if (a_text.back() != '\n') {
			a_text += newline;
		}
		a_text += std::format("{} = {}{}", a_key, a_value, newline);
	}

	static void SetBool(std::string& a_text, std::string_view a_key, bool a_value)
	{
		const auto entry = Find(a_text, a_key);
		if (!entry || (entry->value == "true" || entry->value == "1") != a_value) {
			Set(a_text, a_key, a_value ? "true" : "false");
		}
	}

	static float Automatic(const std::string& a_value, float a_min, float a_max)
	{
		const float value = std::strtof(a_value.c_str(), nullptr);
		return value > 0.0f ? std::clamp(value, a_min, a_max) : 0.0f;
	}

	static std::string Trim(std::string a_text)
	{
		const auto first = a_text.find_first_not_of(" \t\r");
		if (first == std::string::npos) {
			return {};
		}
		const auto last = a_text.find_last_not_of(" \t\r");
		return a_text.substr(first, last - first + 1);
	}
};
