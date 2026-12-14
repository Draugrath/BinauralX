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

		constexpr const char* kPicture = "Data/SKSE/Plugins/BinauralX/BinauralX.png";
		constexpr float       kPictureShape = 484.0f / 768.0f;

		void Line(const std::string& a_text) { ui::TextWrapped("%s", a_text.c_str()); }

		void RenderPicture()
		{
			static const auto picture = SKSEMenuFramework::LoadTexture(kPicture);
			if (!picture) {
				return;
			}
			const float width = (std::min)(ui::GetFontSize() * 10.0f, ui::GetContentRegionAvail().x);
			ui::Image(picture, { width, width * kPictureShape });
		}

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
			case Hrtf::State::kWrongMix:
				Line(std::format("The game mixes its sound in {} channels; BinauralX needs 6.", a_status.gameChannels));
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
			if (on && a_status.deviceChannels > 2) {
				Line("BinauralX plays the game in stereo. If Windows or your headset's software adds virtual surround, turn it off, or the 3D effect is applied twice.");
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
			constexpr std::array<const char*, Settings::kHrtfCount> kHrtfs{ "Steam Audio built-in (CIPIC HRTF Database, subject 124, real person)", "SADIE II Database, subject D1 (KU100 dummy head)", "SADIE II Database, subject H12 (real person)" };
			if (ui::Combo("HRTF", &hrtf, kHrtfs.data(), static_cast<int>(kHrtfs.size()))) {
				settings.hrtf = std::clamp(hrtf, 0, Settings::kHrtfCount - 1);
				Binaural::RebuildHrtfs();
				settings.Save();
			}
			Tooltip("The head used for the HRTF. CIPIC: Center for Image Processing and Integrated Computing (University of California, Davis). SADIE: Spatial Audio For Domestic Interactive Entertainment (University of York). Choose whatever sounds great to you.");
			bool rms = settings.rmsNormalization;
			if (ui::Checkbox("RMS normalization", &rms)) {
				settings.rmsNormalization = rms;
				Binaural::RebuildHrtfs();
				settings.Save();
			}
			Tooltip("Root-mean-square normalization: normalizes the HRTF volume to ensure similar volume from all directions, based on the root-mean-square value of each HRTF.");
			float volume = settings.hrtfVolume;
			if (ui::SliderFloat("HRTF volume", &volume, 0.0f, Settings::kMaxHrtfVolume, "%.2f")) {
				settings.hrtfVolume = std::clamp(std::round(volume * 100.0f) / 100.0f, 0.0f, Settings::kMaxHrtfVolume);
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
			Tooltip("Makes NPC and creature voices fade faster with distance.\n\nAt 1.0, a normal NPC voice gets this much quieter than with this setting off:\n5 m: 1 dB (barely noticeable)\n10 m: 5.5 dB (clearly quieter)\n15 m: 12 dB (less than half as loud)\n20 m: 20 dB (about a quarter as loud)\n\nCloser than 3 m nothing changes. 0.5 gives half of these dB values. 0.7 is the default, 0.0 is off.");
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
			RenderPicture();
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
