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
		constexpr ui::ImVec4 kTitle{ 1.0f, 0.78f, 0.47f, 1.0f };

		constexpr const char* kPicture = "Data/SKSE/Plugins/BinauralX/BinauralX.png";
		constexpr float       kPictureShape = 484.0f / 768.0f;

		void Line(const std::string& a_text) { ui::TextWrapped("%s", a_text.c_str()); }

		bool RenderPicture()
		{
			static const auto picture = SKSEMenuFramework::LoadTexture(kPicture);
			if (!picture) {
				return false;
			}
			const float width = ui::GetFontSize() * 6.5f;
			ui::Image(picture, { width, width * kPictureShape });
			return true;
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
				ui::TextDisabled("%s", std::format("Audio device: {} channels, {} Hz", a_status.deviceChannels, a_status.deviceRate).c_str());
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

		void RenderHeader()
		{
			if (RenderPicture()) {
				ui::SameLine(0.0f, ui::GetFontSize());
			}
			ui::BeginGroup();
			RenderStatus(Hrtf::GetStatus());
			auto& settings = Settings::GetSingleton();
			bool enabled = settings.enabled;
			if (ui::Checkbox("Enabled", &enabled)) {
				settings.enabled = enabled;
				settings.Save();
			}
			Tooltip("Turns the plugin on or off.");
			ui::EndGroup();
		}

		void Label(const char* a_text)
		{
			ui::TextUnformatted(a_text);
			ui::SetNextItemWidth(-1.0f);
		}

		void RenderSettings()
		{
			auto& settings = Settings::GetSingleton();

			int hrtf = settings.hrtf;
			constexpr std::array<const char*, Settings::kHrtfCount> kHrtfs{ "Steam Audio built-in (CIPIC HRTF Database, subject 124, real person)", "SADIE II Database, subject D1 (KU100 dummy head)", "SADIE II Database, subject H12 (real person)" };
			Label("HRTF");
			if (ui::Combo("##HRTF", &hrtf, kHrtfs.data(), static_cast<int>(kHrtfs.size()))) {
				settings.hrtf = std::clamp(hrtf, 0, Settings::kHrtfCount - 1);
				Binaural::RebuildHrtfs();
				settings.Save();
			}
			Tooltip("The head used for the HRTF. CIPIC: Center for Image Processing and Integrated Computing (University of California, Davis). SADIE: Spatial Audio For Domestic Interactive Entertainment (University of York). Choose whatever sounds great to you.");
			float volume = settings.hrtfVolume;
			Label("HRTF volume");
			if (ui::SliderFloat("##HRTF volume", &volume, 0.0f, Settings::kMaxHrtfVolume, "%.2f")) {
				settings.hrtfVolume = std::clamp(std::round(volume * 100.0f) / 100.0f, 0.0f, Settings::kMaxHrtfVolume);
				Binaural::RebuildHrtfs();
			}
			if (ui::IsItemDeactivatedAfterEdit()) {
				settings.Save();
			}
			Tooltip("Steam Audio's volume correction factor for the HRTF data. 1.0 (default) uses the HRTF data without any change; 0.5 makes binaural sounds about 6 dB quieter and 2.0 about 6 dB louder. 0.0 is silent.");
			float distance = settings.distanceEffect;
			Label("Voice distance fade");
			if (ui::SliderFloat("##Voice distance fade", &distance, 0.0f, 1.0f, "%.2f")) {
				settings.distanceEffect = std::clamp(std::round(distance * 100.0f) / 100.0f, 0.0f, 1.0f);
			}
			if (ui::IsItemDeactivatedAfterEdit()) {
				settings.Save();
			}
			Tooltip("Makes NPC and creature voices fade faster with distance.\n\nAt 1.0, a normal NPC voice gets this much quieter than with this setting off:\n5 m: 1 dB (barely noticeable)\n10 m: 5.5 dB (clearly quieter)\n15 m: 12 dB (less than half as loud)\n20 m: 20 dB (about a quarter as loud)\n\nCloser than 3 m nothing changes. 0.5 gives half of these dB values. 0.7 is the default, 0.0 is off.");
			bool rms = settings.rmsNormalization;
			if (ui::Checkbox("RMS normalization", &rms)) {
				settings.rmsNormalization = rms;
				Binaural::RebuildHrtfs();
				settings.Save();
			}
			Tooltip("Root-mean-square normalization: normalizes the HRTF volume to ensure similar volume from all directions, based on the root-mean-square value of each HRTF.");
		}

		void DrawHead(const ui::ImVec2& a_centre, float a_radius)
		{
			auto* const list = ui::GetWindowDrawList();
			const auto  colour = ui::GetColorU32(ui::ImGuiCol_Text);
			const float line = (std::max)(a_radius * 0.1f, 1.0f);
			const float x = a_centre.x, y = a_centre.y, r = a_radius;
			ui::ImDrawListManager::AddCircle(list, a_centre, r, colour, 0, line);
			ui::ImDrawListManager::AddLine(list, { x - r * 0.3f, y - r * 0.95f }, { x, y - r * 1.35f }, colour, line);
			ui::ImDrawListManager::AddLine(list, { x + r * 0.3f, y - r * 0.95f }, { x, y - r * 1.35f }, colour, line);
			ui::ImDrawListManager::AddRect(list, { x - r * 1.3f, y - r * 0.4f }, { x - r * 1.05f, y + r * 0.4f }, colour, r * 0.1f, 0, line);
			ui::ImDrawListManager::AddRect(list, { x + r * 1.05f, y - r * 0.4f }, { x + r * 1.3f, y + r * 0.4f }, colour, r * 0.1f, 0, line);
		}

		void RenderSoundTest()
		{
			const bool available = SoundTest::Available();
			if (!available) {
				ui::BeginDisabled();
			}
			const float font = ui::GetFontSize();
			const float height = ui::GetFrameHeight();
			const float width = font * 3.4f;
			const float reach = width + font * 0.4f;
			const float rise = height + font * 0.8f;
			const float middle = (std::max)(ui::GetContentRegionAvail().x * 0.5f, reach + width * 0.5f);
			const auto  start = ui::GetCursorPos();
			const auto  screen = ui::GetCursorScreenPos();
			const auto  place = [&](float a_x, float a_y) { ui::SetCursorPos({ start.x + middle + a_x - width * 0.5f, start.y + a_y }); };
			const auto  play = [&](const char* a_label, SoundTest::Position a_position, float a_x, float a_y) {
				place(a_x, a_y);
				if (ui::Button(a_label, { width, 0.0f })) {
					SoundTest::Play(a_position);
				}
				Tooltip("Enabled on: you hear the HRTF. Enabled off: you hear the original game sound. Switch it for comparison.");
			};
			DrawHead({ screen.x + middle, screen.y + rise + height * 0.5f }, font * 0.8f);
			play("Front", SoundTest::Position::kFront, 0.0f, 0.0f);
			play("Left", SoundTest::Position::kLeft, -reach, rise);
			play("Right", SoundTest::Position::kRight, reach, rise);
			play("Behind", SoundTest::Position::kBehind, 0.0f, rise * 2.0f);
			play("Circle", SoundTest::Position::kCircle, -reach * 0.5f, rise * 3.2f);
			place(reach * 0.5f, rise * 3.2f);
			if (ui::Button("Stop", { width, 0.0f })) {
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
			RenderHeader();
			ui::Separator();
			const bool wide = ui::GetContentRegionAvail().x >= ui::GetFontSize() * 26.0f;
			if (ui::BeginTable("##columns", wide ? 2 : 1, ui::ImGuiTableFlags_SizingStretchProp | ui::ImGuiTableFlags_BordersInnerV)) {
				ui::TableSetupColumn("##sound", ui::ImGuiTableColumnFlags_WidthStretch, 0.64f);
				if (wide) {
					ui::TableSetupColumn("##test", ui::ImGuiTableColumnFlags_WidthStretch, 0.36f);
				}
				ui::TableNextColumn();
				ui::TextColored(kTitle, "Sound");
				RenderSettings();
				ui::TableNextColumn();
				ui::TextColored(kTitle, "Sound test");
				RenderSoundTest();
				ui::EndTable();
			}
			ui::Separator();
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
