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
			} else if (key == "fSpatialBlend") {
				spatialBlend = std::clamp(std::strtof(value.c_str(), nullptr), 0.0f, 1.0f);
			}
		}
		logger::info("Settings: enabled {}, log {}, RMS normalization {}, spatial blend {:.2f}", enabled, log, rmsNormalization, spatialBlend);
	}

	bool enabled{ true };
	bool log{ true };
	bool rmsNormalization{ false };
	float spatialBlend{ 1.0f };

private:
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
