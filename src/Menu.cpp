#include "PCH.h"
#include "Menu.h"
#include "Binaural.h"
#include "Hrtf.h"
#include "Settings.h"
#include "SoundTest.h"

#include "SKSEMenuFramework.h"

namespace Menu
{
	namespace
	{
		namespace ui = ImGuiMCP;

		constexpr ui::ImVec4 kGreen{ 0.45f, 0.85f, 0.45f, 1.0f };
		constexpr ui::ImVec4 kOrange{ 1.0f, 0.65f, 0.25f, 1.0f };

		void Line(const std::string& a_text) { ui::TextWrapped("%s", a_text.c_str()); }

		void RenderStatus(const Hrtf::Status& a_status)
		{
			const bool enabled = Settings::GetSingleton().enabled;
			const bool on = enabled && a_status.state == Hrtf::State::kReady;
			ui::TextColored(on ? kGreen : kOrange, on ? "HRTF is ON" : "HRTF is OFF");
			switch (a_status.state) {
			case Hrtf::State::kReady:
				if (!enabled) {
					Line("BinauralX is turned off below. Sounds play as in the original game.");
				}
				break;
			case Hrtf::State::kWrongDevice:
				Line(std::format("Windows reports {} channels for your audio device; BinauralX needs 2. Set your headphones to Stereo in Windows, turn off virtual surround, and restart the game.",
					a_status.deviceChannels));
				break;
			case Hrtf::State::kWaiting:
				Line("The game has not started its audio yet.");
				break;
			default:
				Line("BinauralX could not start. See BinauralX.log.");
				break;
			}
			if (a_status.deviceChannels) {
				Line(std::format("Audio device: {} channels, {} Hz", a_status.deviceChannels, a_status.deviceRate));
			}
		}

		void Tooltip(const char* a_text)
		{
			if (ui::BeginItemTooltip()) {
				ui::PushTextWrapPos(ui::GetFontSize() * 25.0f);
				ui::TextUnformatted(a_text);
				ui::PopTextWrapPos();
				ui::EndTooltip();
			}
		}

		void RenderSettings()
		{
			auto& settings = Settings::GetSingleton();

			bool enabled = settings.enabled;
			if (ui::Checkbox("Enabled", &enabled)) {
				settings.enabled = enabled;
				settings.Save();
			}
			Tooltip("Turns the plugin on or off.");
			int hrtf = settings.hrtf;
			constexpr std::array<const char*, Settings::kHrtfCount> kHrtfs{ "Steam Audio built-in", "SADIE D1", "SADIE H12" };
			if (ui::Combo("HRTF", &hrtf, kHrtfs.data(), static_cast<int>(kHrtfs.size()))) {
				settings.hrtf = std::clamp(hrtf, 0, Settings::kHrtfCount - 1);
				Binaural::RebuildHrtfs();
				settings.Save();
			}
			Tooltip("The head used for the HRTF. Steam Audio built-in: the original data. SADIE D1: a dummy head. SADIE H12: a real person. Both SADIE heads come from the SADIE II database of the University of York. Try which one gives you the best direction.");
			bool rms = settings.rmsNormalization;
			if (ui::Checkbox("RMS normalization", &rms)) {
				settings.rmsNormalization = rms;
				Binaural::RebuildHrtfs();
				settings.Save();
			}
			Tooltip("Root-mean-square normalization: normalizes the HRTF volume to ensure similar volume from all directions, based on the root-mean-square value of each HRTF.");
			float volume = settings.hrtfVolume;
			if (ui::SliderFloat("HRTF volume", &volume, 0.0f, 2.0f, "%.2f")) {
				settings.hrtfVolume = (std::max)(std::round(volume * 100.0f) / 100.0f, 0.0f);
				Binaural::RebuildHrtfs();
			}
			if (ui::IsItemDeactivatedAfterEdit()) {
				settings.Save();
			}
			Tooltip("Steam Audio's volume correction factor for the HRTF data. 1.0 (default) uses the HRTF data without any change; 0.5 makes binaural sounds about 6 dB quieter and 2.0 about 6 dB louder. 0.0 is silent.");
			float distance = settings.distanceEffect;
			if (ui::SliderFloat("Voice distance fade", &distance, 0.0f, 1.0f, "%.2f")) {
				settings.distanceEffect = std::clamp(std::round(distance * 100.0f) / 100.0f, 0.0f, 1.0f);
			}
			if (ui::IsItemDeactivatedAfterEdit()) {
				settings.Save();
			}
			Tooltip("Makes distant voices quieter: NPCs talking, shouting and fighting, and creatures that have voice lines. Other sounds do not change. This is an extra fade on top of the game's own distance fade. It does not replace it, so each voice keeps the fade and range the game gave it. Voices closer than 3 m do not change; the extra fade comes in slowly from 3 m and is at full strength from 8 m. 0.0 (default) is off: only the game's own fade. At full strength, 0.5 makes the game's fade twice as strong, 1.0 three times as strong.");
		}

		void RenderSoundTest()
		{
			const bool available = SoundTest::Available();
			if (!available) {
				ui::BeginDisabled();
			}
			constexpr std::array<std::pair<const char*, SoundTest::Position>, 5> kButtons{ { { "Left", SoundTest::Position::kLeft }, { "Right", SoundTest::Position::kRight },
				{ "Front", SoundTest::Position::kFront }, { "Behind", SoundTest::Position::kBehind }, { "Circle", SoundTest::Position::kCircle } } };
			for (const auto& [label, position] : kButtons) {
				if (ui::Button(label)) {
					SoundTest::Play(position);
				}
				Tooltip("Enabled on: you hear the HRTF. Enabled off: you hear the original game sound. Switch it for comparison.");
				ui::SameLine();
			}
			if (ui::Button("Stop")) {
				SoundTest::Stop();
			}
			if (!available) {
				ui::EndDisabled();
			}
		}

		void RenderLog()
		{
			auto& settings = Settings::GetSingleton();
			bool log = settings.log;
			if (ui::Checkbox("Write a summary to the log every 10 seconds", &log)) {
				settings.log = log;
				settings.Save();
			}
			Tooltip("Writes a summary to the log every 10 seconds (binaural audio time, sounds processed and CPU use).");
		}

		void __stdcall Render()
		{
			RenderStatus(Hrtf::GetStatus());
			ui::SeparatorText("Settings");
			RenderSettings();
			ui::SeparatorText("HRTF sound test");
			RenderSoundTest();
			ui::SeparatorText("Log");
			RenderLog();
		}
	}

	bool Register()
	{
		if (!GetMenuFrameworkModule()) {
			logger::info("SKSE Menu Framework not found: no in-game menu, settings come from the INI");
			return false;
		}
		SKSEMenuFramework::SetSection("BinauralX");
		SKSEMenuFramework::AddSectionItem("Settings", Render);
		logger::info("In-game menu added to SKSE Menu Framework");
		return true;
	}
}
