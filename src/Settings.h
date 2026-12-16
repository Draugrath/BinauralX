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
	static constexpr int         kHrtfCount = 3;
	static constexpr float       kMaxHrtfVolume = 5.0f;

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
				hrtf = std::clamp(std::atoi(value.c_str()), 0, kHrtfCount - 1);
			} else if (key == "fHRTFVolume") {
				hrtfVolume = std::fmin(std::fmax(std::strtof(value.c_str(), nullptr), 0.0f), kMaxHrtfVolume);
			} else if (key == "fDistanceEffect") {
				distanceEffect = std::clamp(std::strtof(value.c_str(), nullptr), 0.0f, 1.0f);
			}
		}
		logger::info("Settings: enabled {}, log {}, HRTF {}, RMS normalization {}, HRTF volume {:.2f}, distance effect {:.2f}", enabled.load(), log.load(), hrtf.load(), rmsNormalization.load(), hrtfVolume.load(), distanceEffect.load());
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
		SetBool(text, "bRMSNormalization", rmsNormalization);
		if (const auto old = Find(text, "fHRTFVolume"); !old || std::strtof(old->value.c_str(), nullptr) != hrtfVolume) {
			Set(text, "fHRTFVolume", std::format("{:.2f}", hrtfVolume.load()));
		}
		if (const auto old = Find(text, "fDistanceEffect"); !old || std::strtof(old->value.c_str(), nullptr) != distanceEffect) {
			Set(text, "fDistanceEffect", std::format("{:.2f}", distanceEffect.load()));
		}
		SetBool(text, "bLog", log);

		std::ofstream file(kPath, std::ios::binary | std::ios::trunc);
		file.write(text.data(), static_cast<std::streamsize>(text.size()));
		file.close();
		if (file) {
			logger::info("Settings saved: enabled {}, log {}, HRTF {}, RMS normalization {}, HRTF volume {:.2f}, distance effect {:.2f}", enabled.load(), log.load(), hrtf.load(), rmsNormalization.load(), hrtfVolume.load(), distanceEffect.load());
		} else {
			logger::error("Settings not saved: {} could not be written", kPath);
		}
	}

	std::atomic<bool>  enabled{ true };
	std::atomic<bool>  log{ false };
	std::atomic<int>   hrtf{ 0 };
	std::atomic<bool>  rmsNormalization{ true };
	std::atomic<float> hrtfVolume{ 1.0f };
	std::atomic<float> distanceEffect{ 0.7f };

private:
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
				const auto offset = value.empty() ? equals + 1 : line.find(value, equals + 1);
				found = Entry{ start + offset, value.size(), value };
			}
			start = end + 1;
		}
		return found;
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
