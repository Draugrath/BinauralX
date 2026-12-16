#include "PCH.h"
#include "Menu.h"
#include "Binaural.h"
#include "Camera.h"
#include "Hrtf.h"
#include "Recorder.h"
#include "Screen.h"
#include "Settings.h"
#include "SoundTest.h"

#include "SKSEMenuFramework.h"

namespace Menu
{
	namespace
	{
		namespace ui = ImGuiMCP;

		constexpr float kTitle = 1.5f;

		constexpr ui::ImVec4 Colour(int a_red, int a_green, int a_blue)
		{
			return { static_cast<float>(a_red) / 255.0f, static_cast<float>(a_green) / 255.0f, static_cast<float>(a_blue) / 255.0f, 1.0f };
		}

		constexpr ui::ImVec4 kGreen = Colour(115, 217, 115);
		constexpr ui::ImVec4 kOrange = Colour(255, 166, 64);

		void Centred(const char* a_text)
		{
			ui::SetCursorPosX(ui::GetCursorPosX() + (std::max)((ui::GetContentRegionAvail().x - ui::CalcTextSize(a_text).x) * 0.5f, 0.0f));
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

		void RenderTitle()
		{
			constexpr const char* kName = "BinauralX";
			ui::SetWindowFontScale(kTitle);
			Centred(kName);
			ui::TextUnformatted(kName);
			ui::SetWindowFontScale(1.0f);
		}

		void RenderStatus(const Hrtf::Status& a_status)
		{
			const bool  enabled = Settings::GetSingleton().enabled;
			const bool  on = enabled && a_status.state == Hrtf::State::kReady;
			std::string message;
			switch (a_status.state) {
			case Hrtf::State::kReady:
				if (!enabled) {
					message = "BinauralX is turned off below. Sounds play as in the original game.";
				} else if (a_status.deviceChannels > 2) {
					message = "BinauralX plays the game in stereo. If Windows or your headset's software adds virtual surround, turn it off, or the 3D effect is applied twice.";
				}
				break;
			case Hrtf::State::kWrongMix:
				message = std::format("The game mixes its sound in {} channels; BinauralX needs 6.", a_status.gameChannels);
				break;
			case Hrtf::State::kWaiting:
				message = "The game has not started its audio yet.";
				break;
			default:
				message = "BinauralX could not start. See BinauralX.log.";
				break;
			}
			const char* const state = on ? "HRTF is ON" : "HRTF is OFF";
			Centred(state);
			ui::TextColored(on ? kGreen : kOrange, "%s", state);
			if (a_status.deviceChannels) {
				const auto device = std::format("Audio device: {} channels, {} Hz", a_status.deviceChannels, a_status.deviceRate);
				Centred(device.c_str());
				ui::TextUnformatted(device.c_str());
			}
			if (!message.empty()) {
				ui::PushTextWrapPos(0.0f);
				ui::TextUnformatted(message.c_str());
				ui::PopTextWrapPos();
			}
			ui::Separator();
		}

		bool Slider(const char* a_name, const char* a_id, float& a_value, float a_max, float a_min = 0.0f, const char* a_format = "%.2f")
		{
			ui::TextUnformatted(a_name);
			ui::SetNextItemWidth(-1.0f);
			return ui::SliderFloat(a_id, &a_value, a_min, a_max, a_format);
		}

		void RenderHrtfs()
		{
			auto& settings = Settings::GetSingleton();
			constexpr std::array<const char*, Settings::kHrtfCount> kHrtfs{ "Steam Audio built-in (CIPIC HRTF Database, subject 124, real person)", "SADIE II Database, subject D1 (KU100 dummy head)", "SADIE II Database, subject H12 (real person)", "BinauralX balanced (made from SADIE II D1, left and right equal)" };
			ui::TextUnformatted("HRTF");
			static std::vector<std::string> files;
			static bool                     open = false;
			const int                       current = std::clamp(settings.hrtf.load(), 0, Settings::kCustomHrtf);
			const auto                      custom = settings.CustomHrtf();
			const auto                      name = current == Settings::kCustomHrtf ? std::format("Custom: {}", custom.empty() ? "no file" : custom) : std::string(kHrtfs[current]);
			ui::SetNextItemWidth(-1.0f);
			if (ui::BeginCombo("##HRTF", name.c_str())) {
				if (!open) {
					files = Binaural::CustomHrtfs();
				}
				open = true;
				for (int i = 0; i < Settings::kHrtfCount; ++i) {
					if (ui::Selectable(kHrtfs[i], i == current) && i != current) {
						settings.hrtf = i;
						Binaural::RebuildHrtfs();
						settings.Save();
					}
				}
				for (const auto& file : files) {
					const bool selected = current == Settings::kCustomHrtf && file == custom;
					if (ui::Selectable(std::format("Custom: {}##{}", file, file).c_str(), selected) && !selected) {
						settings.SetCustomHrtf(file);
						settings.hrtf = Settings::kCustomHrtf;
						Binaural::RebuildHrtfs();
						settings.Save();
					}
				}
				ui::EndCombo();
			} else {
				open = false;
			}
			Tooltip("The head used for the HRTF. CIPIC: Center for Image Processing and Integrated Computing (University of California, Davis). SADIE: Spatial Audio For Domestic Interactive Entertainment (University of York). BinauralX balanced: subject D1 changed so that left and right are equal, with a smoother tone and more accurate timing between heights. Each HRTF has its own tone, and some make 3D sounds (voices, footsteps, creatures) a little louder or quieter than others. Choose the one that sounds best to you, then adjust the HRTF volume if 3D sounds are too loud or too quiet.\n\nTo use your own HRTF, put its .sofa file in SKSE/Plugins/BinauralX and choose it in this list.");
			if (Binaural::HrtfFailed()) {
				ui::PushTextWrapPos(0.0f);
				ui::TextColored(kOrange, "%s", "This HRTF could not be loaded, so Steam Audio's built-in one is used. See BinauralX.log.");
				ui::PopTextWrapPos();
			}
		}

		void RenderPerspective()
		{
			auto&      settings = Settings::GetSingleton();
			const bool supported = Camera::Supported();
			if (!supported) {
				ui::BeginDisabled();
			}
			bool perspective = settings.perspectiveCorrection;
			if (ui::Checkbox("Perspective correction", &perspective)) {
				settings.perspectiveCorrection = perspective;
				if (perspective) {
					Camera::Install();
				}
				settings.Save();
			}
			Tooltip("Makes you hear people and sounds where you see them on your screen.\n\nSkyrim squeezes a wide view onto your screen, so someone who looks only a little to the side can sound far to the side.\n\nOff: you hear them at their real angle in the game world.\nOn: you hear them where you see them, so voices sound less one-sided.\n\nExample: an NPC 30 degrees to the side sounds like about 19 degrees (field of view 80, 27 inch screen, 60 cm away). Sounds straight ahead or exactly to your left or right stay the same.\n\nWorks in first and third person, not in VR. Off by default. Based on the perspective correction in Steam Audio's Unity plugin.");
			if (perspective) {
				Screen::Refresh();
				float distance = Screen::Distance();
				if (Slider("Distance to the screen", "##Distance to the screen", distance, Settings::kMaxScreenDistance, Settings::kMinScreenDistance, "%.0f cm")) {
					settings.screenDistance = std::clamp(std::round(distance), Settings::kMinScreenDistance, Settings::kMaxScreenDistance);
				}
				if (ui::IsItemDeactivatedAfterEdit()) {
					settings.Save();
				}
				Tooltip("How far your eyes are from the screen. An arm's length is about 60 to 70 cm.\n\nThe closer you sit, the bigger the screen looks to you, and the further to the side you see things on it.\n\nLonger distance: sounds in front of you move closer to the middle.\nShorter distance: they spread further to the sides.\n\nStarts at 60 cm for a monitor and 250 cm for a TV (over 45 inches).");
				const auto screen = Screen::Get();
				if (settings.screenSize > 0.0f) {
					ui::TextUnformatted(std::format("Screen: {:.0f} inch (set in the INI)", screen.inches).c_str());
				} else if (screen.found) {
					ui::TextUnformatted(std::format("Screen: {:.0f} inch (found automatically)", screen.inches).c_str());
				} else {
					ui::PushTextWrapPos(0.0f);
					ui::TextUnformatted(std::format("Screen size not found, {:.0f} inch is used. You can set yours in BinauralX.ini (fScreenSize).", screen.inches).c_str());
					ui::PopTextWrapPos();
				}
			}
			if (!supported) {
				ui::EndDisabled();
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
			ui::SameLine();
			bool rms = settings.rmsNormalization;
			if (ui::Checkbox("RMS normalization", &rms)) {
				settings.rmsNormalization = rms;
				Binaural::RebuildHrtfs();
				settings.Save();
			}
			Tooltip("Root-mean-square normalization: normalizes the HRTF volume to ensure similar volume from all directions, based on the root-mean-square value of each HRTF.");
			RenderHrtfs();
			float volume = settings.hrtfVolume;
			if (Slider("HRTF volume", "##HRTF volume", volume, Settings::kMaxHrtfVolume)) {
				settings.hrtfVolume = std::clamp(std::round(volume * 100.0f) / 100.0f, 0.0f, Settings::kMaxHrtfVolume);
				Binaural::RebuildHrtfs();
			}
			if (ui::IsItemDeactivatedAfterEdit()) {
				settings.Save();
			}
			Tooltip("Steam Audio's volume correction factor for the HRTF data. 1.3 is the default (about 2 dB louder than 1.0); 1.0 uses the HRTF data without any change, 0.5 makes binaural sounds about 6 dB quieter and 2.0 about 6 dB louder. 0.0 is silent.");
			float distance = settings.distanceEffect;
			if (Slider("Voice distance fade", "##Voice distance fade", distance, 1.0f)) {
				settings.distanceEffect = std::clamp(std::round(distance * 100.0f) / 100.0f, 0.0f, 1.0f);
			}
			if (ui::IsItemDeactivatedAfterEdit()) {
				settings.Save();
			}
			Tooltip("Makes NPC and creature voices fade faster with distance.\n\nAt 1.0, a normal NPC voice gets this much quieter than with this setting off:\n5 m: 1 dB (barely noticeable)\n10 m: 5.5 dB (clearly quieter)\n15 m: 12 dB (less than half as loud)\n20 m: 20 dB (about a quarter as loud)\n\nCloser than 3 m nothing changes. 0.5 gives half of these dB values. 0.2 is the default, 0.0 is off.");
			RenderPerspective();
		}

		void RenderSoundTest()
		{
			constexpr std::array<std::pair<const char*, SoundTest::Position>, 5> kTests{ { { "Front", SoundTest::Position::kFront }, { "Left", SoundTest::Position::kLeft }, { "Right", SoundTest::Position::kRight },
				{ "Behind", SoundTest::Position::kBehind }, { "Circle", SoundTest::Position::kCircle } } };
			ui::SeparatorText("Sound test");
			const bool available = SoundTest::Available();
			if (!available) {
				ui::BeginDisabled();
			}
			for (const auto& [label, position] : kTests) {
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
			bool  log = settings.log;
			ui::SeparatorText("Log");
			if (ui::Checkbox("Write a summary to the log every 10 seconds", &log)) {
				settings.log = log;
				settings.Save();
			}
			Tooltip("Writes a summary to the log every 10 seconds (binaural audio time, sounds processed and CPU use).");
		}

		void RenderRecord()
		{
			const auto  state = Recorder::GetState();
			const bool  busy = !Recorder::Available() || state == Recorder::State::kRecording || state == Recorder::State::kSaving;
			std::string label = std::format("Record {} s", Recorder::kSeconds);
			if (state == Recorder::State::kRecording) {
				label = std::format("{} s left", Recorder::SecondsLeft());
			} else if (state == Recorder::State::kSaving) {
				label = "Saving";
			} else if (state == Recorder::State::kSaved) {
				label = "Saved";
			} else if (state == Recorder::State::kFailed) {
				label = "Not saved";
			}
			if (busy) {
				ui::BeginDisabled();
			}
			if (ui::Button((label + "###Record").c_str())) {
				if (const auto folder = logger::log_directory()) {
					Recorder::Start(*folder);
				}
			}
			if (busy) {
				ui::EndDisabled();
			}
			Tooltip("Saves the next 30 seconds of the game's sound as a WAV file in the folder of BinauralX.log. Close the menu and play on while it records. Useful for a bug report: if the problem is not in the file, it comes from something after the game, like Windows or the headset.");
		}

		void __stdcall Render()
		{
			RenderTitle();
			RenderStatus(Hrtf::GetStatus());
			RenderSettings();
			RenderSoundTest();
			RenderLog();
			RenderRecord();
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
