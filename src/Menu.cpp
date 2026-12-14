#include "PCH.h"
#include "Menu.h"
#include "Binaural.h"
#include "Hrtf.h"
#include "Recorder.h"
#include "Settings.h"
#include "SoundTest.h"

#include "SKSEMenuFramework.h"

namespace Menu
{
	namespace
	{
		namespace ui = ImGuiMCP;

		constexpr const char* kPicture = "Data/SKSE/Plugins/BinauralX/BinauralX.dds";
		constexpr float       kPictureShape = 324.0f / 512.0f;
		constexpr float       kFont = 32.0f;
		constexpr float       kBig = 1.36f;
		constexpr float       kSmall = 0.82f;
		constexpr float       kColumn = 660.0f;

		constexpr ui::ImVec4 Colour(int a_red, int a_green, int a_blue)
		{
			return { static_cast<float>(a_red) / 255.0f, static_cast<float>(a_green) / 255.0f, static_cast<float>(a_blue) / 255.0f, 1.0f };
		}

		constexpr ui::ImVec4 kGreen = Colour(115, 217, 115);
		constexpr ui::ImVec4 kOrange = Colour(255, 166, 64);
		constexpr ui::ImVec4 kWhite = Colour(240, 240, 240);
		constexpr ui::ImVec4 kGrey = Colour(160, 168, 172);
		constexpr ui::ImVec4 kLine = Colour(120, 130, 135);
		constexpr ui::ImVec4 kGrab = Colour(150, 160, 165);
		constexpr ui::ImVec4 kPage = Colour(7, 17, 23);
		constexpr ui::ImVec4 kButton = Colour(22, 36, 43);
		constexpr ui::ImVec4 kHovered = Colour(38, 58, 68);
		constexpr ui::ImVec4 kPressed = Colour(54, 80, 92);

		constexpr std::array<std::pair<ui::ImGuiCol, ui::ImVec4>, 16> kColours{ { { ui::ImGuiCol_Text, kWhite }, { ui::ImGuiCol_TextDisabled, kGrey }, { ui::ImGuiCol_Border, kLine },
			{ ui::ImGuiCol_BorderShadow, {} }, { ui::ImGuiCol_PopupBg, kPage }, { ui::ImGuiCol_FrameBg, kPage }, { ui::ImGuiCol_FrameBgHovered, kButton }, { ui::ImGuiCol_FrameBgActive, kButton },
			{ ui::ImGuiCol_CheckMark, kWhite }, { ui::ImGuiCol_SliderGrab, kGrab }, { ui::ImGuiCol_SliderGrabActive, kWhite }, { ui::ImGuiCol_Button, kButton },
			{ ui::ImGuiCol_ButtonHovered, kHovered }, { ui::ImGuiCol_ButtonActive, kPressed }, { ui::ImGuiCol_Header, kButton }, { ui::ImGuiCol_HeaderHovered, kHovered } } };

		struct Page
		{
			float unit, left, width;
			float down{ 0.0f };

			void At(float a_x, float a_middle, float a_height) const { ui::SetCursorPos({ left + a_x * unit, (a_middle + down) * unit - a_height * 0.5f }); }

			void Text(float a_x, float a_middle, const char* a_text) const
			{
				At(a_x, a_middle, ui::GetFontSize());
				ui::TextUnformatted(a_text);
			}

			void Centred(float a_middle, const ui::ImVec4& a_colour, const char* a_text) const
			{
				At((width - ui::CalcTextSize(a_text).x) * 0.5f / unit, a_middle, ui::GetFontSize());
				ui::TextColored(a_colour, "%s", a_text);
			}

			void Frame(float a_middle, float a_height, float a_x = 0.0f) const
			{
				ui::PushStyleVar(ui::ImGuiStyleVar_FramePadding, ui::ImVec2{ 10.0f * unit, (std::max)((a_height * unit - ui::GetFontSize()) * 0.5f, 0.0f) });
				At(a_x, a_middle, a_height * unit);
			}
		};

		void Tooltip(const char* a_text)
		{
			if (ui::BeginItemTooltip()) {
				ui::PushTextWrapPos(ui::GetFontSize() * 25.0f);
				ui::TextUnformatted(a_text);
				ui::PopTextWrapPos();
				ui::EndTooltip();
			}
		}

		void RenderPicture(const Page& a_page)
		{
			static const auto picture = SKSEMenuFramework::LoadTexture(kPicture);
			if (!picture) {
				return;
			}
			const float width = 240.0f * a_page.unit;
			const float height = width * kPictureShape;
			a_page.At((a_page.width - width) * 0.5f / a_page.unit, 80.0f, height);
			ui::Image(picture, { width, height });
		}

		void RenderStatus(Page& a_page, const Hrtf::Status& a_status)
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
			ui::SetWindowFontScale(kBig);
			a_page.Centred(176.0f, on ? kGreen : kOrange, on ? "HRTF is ON" : "HRTF is OFF");
			ui::SetWindowFontScale(kSmall);
			if (a_status.deviceChannels) {
				a_page.Centred(212.0f, kGrey, std::format("Audio device: {} channels, {} Hz", a_status.deviceChannels, a_status.deviceRate).c_str());
			}
			if (!message.empty()) {
				const float height = ui::CalcTextSize(message.c_str(), nullptr, false, a_page.width).y;
				a_page.At(0.0f, 232.0f, 0.0f);
				ui::PushTextWrapPos(a_page.left + a_page.width);
				ui::TextUnformatted(message.c_str());
				ui::PopTextWrapPos();
				a_page.down += height / a_page.unit + 8.0f;
			}
			ui::SetWindowFontScale(1.0f);
		}

		bool Check(const Page& a_page, float a_x, float a_middle, const char* a_label, bool& a_value)
		{
			a_page.Frame(a_middle, 34.0f, a_x);
			const bool changed = ui::Checkbox(a_label, &a_value);
			ui::PopStyleVar();
			return changed;
		}

		bool Slider(const Page& a_page, float a_middle, const char* a_name, const char* a_id, float& a_value, float a_max)
		{
			a_page.Text(0.0f, a_middle, a_name);
			a_page.Frame(a_middle + 38.0f, 36.0f);
			ui::SetNextItemWidth(a_page.width);
			const bool changed = ui::SliderFloat(a_id, &a_value, 0.0f, a_max, "%.2f");
			ui::PopStyleVar();
			return changed;
		}

		void RenderHrtfs(const Page& a_page)
		{
			auto& settings = Settings::GetSingleton();
			constexpr std::array<const char*, Settings::kHrtfCount> kHrtfs{ "Steam Audio built-in (CIPIC HRTF Database, subject 124, real person)", "SADIE II Database, subject D1 (KU100 dummy head)", "SADIE II Database, subject H12 (real person)" };
			a_page.Text(0.0f, 310.0f, "HRTF");
			ui::SetWindowFontScale(kSmall);
			a_page.Frame(348.0f, 36.0f);
			const auto  corner = ui::GetCursorScreenPos();
			const int   current = std::clamp(settings.hrtf.load(), 0, Settings::kHrtfCount - 1);
			const float unit = a_page.unit;
			ui::SetNextItemWidth(a_page.width);
			if (ui::BeginCombo("##HRTF", kHrtfs[current], ui::ImGuiComboFlags_NoArrowButton)) {
				for (int i = 0; i < Settings::kHrtfCount; ++i) {
					if (ui::Selectable(kHrtfs[i], i == current) && i != current) {
						settings.hrtf = i;
						Binaural::RebuildHrtfs();
						settings.Save();
					}
				}
				ui::EndCombo();
			}
			ui::PopStyleVar();
			const float right = corner.x + a_page.width, top = corner.y;
			ui::ImDrawListManager::AddTriangleFilled(ui::GetWindowDrawList(), { right - 32.0f * unit, top + 11.0f * unit }, { right - 12.0f * unit, top + 11.0f * unit }, { right - 22.0f * unit, top + 26.0f * unit }, ui::GetColorU32(ui::ImGuiCol_Text));
			ui::SetWindowFontScale(1.0f);
			Tooltip("The head used for the HRTF. CIPIC: Center for Image Processing and Integrated Computing (University of California, Davis). SADIE: Spatial Audio For Domestic Interactive Entertainment (University of York). Choose whatever sounds great to you.");
		}

		void RenderSettings(const Page& a_page)
		{
			auto& settings = Settings::GetSingleton();

			bool enabled = settings.enabled;
			if (Check(a_page, 0.0f, 260.0f, "Enabled", enabled)) {
				settings.enabled = enabled;
				settings.Save();
			}
			Tooltip("Turns the plugin on or off.");
			bool rms = settings.rmsNormalization;
			if (Check(a_page, a_page.width * 0.5f / a_page.unit + 10.0f, 260.0f, "RMS normalization", rms)) {
				settings.rmsNormalization = rms;
				Binaural::RebuildHrtfs();
				settings.Save();
			}
			Tooltip("Root-mean-square normalization: normalizes the HRTF volume to ensure similar volume from all directions, based on the root-mean-square value of each HRTF.");
			RenderHrtfs(a_page);
			float volume = settings.hrtfVolume;
			if (Slider(a_page, 400.0f, "HRTF volume", "##HRTF volume", volume, Settings::kMaxHrtfVolume)) {
				settings.hrtfVolume = std::clamp(std::round(volume * 100.0f) / 100.0f, 0.0f, Settings::kMaxHrtfVolume);
				Binaural::RebuildHrtfs();
			}
			if (ui::IsItemDeactivatedAfterEdit()) {
				settings.Save();
			}
			Tooltip("Steam Audio's volume correction factor for the HRTF data. 1.0 (default) uses the HRTF data without any change; 0.5 makes binaural sounds about 6 dB quieter and 2.0 about 6 dB louder. 0.0 is silent.");
			float distance = settings.distanceEffect;
			if (Slider(a_page, 490.0f, "Voice distance fade", "##Voice distance fade", distance, 1.0f)) {
				settings.distanceEffect = std::clamp(std::round(distance * 100.0f) / 100.0f, 0.0f, 1.0f);
			}
			if (ui::IsItemDeactivatedAfterEdit()) {
				settings.Save();
			}
			Tooltip("Makes NPC and creature voices fade faster with distance.\n\nAt 1.0, a normal NPC voice gets this much quieter than with this setting off:\n5 m: 1 dB (barely noticeable)\n10 m: 5.5 dB (clearly quieter)\n15 m: 12 dB (less than half as loud)\n20 m: 20 dB (about a quarter as loud)\n\nCloser than 3 m nothing changes. 0.5 gives half of these dB values. 0.7 is the default, 0.0 is off.");
		}

		void DrawHead(const Page& a_page, float a_x, float a_middle)
		{
			a_page.At(a_x, a_middle, 0.0f);
			auto* const list = ui::GetWindowDrawList();
			const auto  centre = ui::GetCursorScreenPos();
			const auto  fill = ui::GetColorU32(ui::ImGuiCol_Button);
			const auto  colour = ui::GetColorU32(ui::ImGuiCol_Border);
			const float line = ui::GetStyle()->FrameBorderSize;
			const float x = centre.x, y = centre.y, r = 18.0f * a_page.unit;
			for (const float side : { -1.0f, 1.0f }) {
				const ui::ImVec2 from{ x + side * r * 1.05f - r * 0.2f, y - r * 0.28f }, to{ x + side * r * 1.05f + r * 0.2f, y + r * 0.38f };
				ui::ImDrawListManager::AddRectFilled(list, from, to, fill, r * 0.2f, 0);
				ui::ImDrawListManager::AddRect(list, from, to, colour, r * 0.2f, 0, line);
			}
			const ui::ImVec2 left{ x - r * 0.27f, y - r * 0.93f }, tip{ x, y - r * 1.36f }, right{ x + r * 0.27f, y - r * 0.93f };
			ui::ImDrawListManager::AddTriangleFilled(list, left, tip, right, fill);
			ui::ImDrawListManager::AddLine(list, left, tip, colour, line);
			ui::ImDrawListManager::AddLine(list, tip, right, colour, line);
			ui::ImDrawListManager::AddCircleFilled(list, centre, r, fill, 0);
			ui::ImDrawListManager::AddCircle(list, centre, r, colour, 0, line);
		}

		void RenderSoundTest(const Page& a_page)
		{
			const float width = a_page.width / a_page.unit;
			const float scale = (std::min)(width / 540.0f, 1.0f);
			const float middle = width * 0.5f;
			const float side = 104.0f * scale;
			const float edge = width - 50.0f * scale;
			const ui::ImVec2 size{ 100.0f * scale * a_page.unit, 36.0f * a_page.unit };
			const auto button = [&](const char* a_label, float a_x, float a_middle) {
				a_page.At(a_x - 50.0f * scale, a_middle, size.y);
				return ui::Button(a_label, size);
			};
			const auto play = [&](const char* a_label, SoundTest::Position a_position, float a_x, float a_middle) {
				if (button(a_label, a_x, a_middle)) {
					SoundTest::Play(a_position);
				}
				Tooltip("Enabled on: you hear the HRTF. Enabled off: you hear the original game sound. Switch it for comparison.");
			};
			a_page.Text(0.0f, 627.0f, "Sound test");
			const bool available = SoundTest::Available();
			if (!available) {
				ui::BeginDisabled();
			}
			ui::PushStyleVar(ui::ImGuiStyleVar_FramePadding, ui::ImVec2{ 0.0f, 0.0f });
			DrawHead(a_page, middle, 629.0f);
			play("Front", SoundTest::Position::kFront, middle, 583.0f);
			play("Left", SoundTest::Position::kLeft, middle - side, 627.0f);
			play("Right", SoundTest::Position::kRight, middle + side, 627.0f);
			play("Behind", SoundTest::Position::kBehind, middle, 671.0f);
			play("Circle", SoundTest::Position::kCircle, edge, 605.0f);
			if (button("Stop", edge, 649.0f)) {
				SoundTest::Stop();
			}
			ui::PopStyleVar();
			if (!available) {
				ui::EndDisabled();
			}
		}

		void RenderLog(const Page& a_page)
		{
			auto& settings = Settings::GetSingleton();
			bool  log = settings.log;
			ui::SetWindowFontScale(kSmall);
			if (Check(a_page, 0.0f, 712.0f, "Write a summary to the log every 10 seconds", log)) {
				settings.log = log;
				settings.Save();
			}
			ui::SetWindowFontScale(1.0f);
			Tooltip("Writes a summary to the log every 10 seconds (binaural audio time, sounds processed and CPU use).");
		}

		void RenderRecord(const Page& a_page)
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
			const ui::ImVec2 size{ 150.0f * a_page.unit, 34.0f * a_page.unit };
			ui::SetWindowFontScale(kSmall);
			ui::PushStyleVar(ui::ImGuiStyleVar_FramePadding, ui::ImVec2{ 0.0f, 0.0f });
			if (busy) {
				ui::BeginDisabled();
			}
			a_page.At(a_page.width / a_page.unit - 150.0f, 712.0f, size.y);
			if (ui::Button((label + "###Record").c_str(), size)) {
				if (const auto folder = logger::log_directory()) {
					Recorder::Start(*folder);
				}
			}
			if (busy) {
				ui::EndDisabled();
			}
			ui::PopStyleVar();
			ui::SetWindowFontScale(1.0f);
			Tooltip("Saves the next 30 seconds of the game's sound as a WAV file in the folder of BinauralX.log. Close the menu and play on while it records. Useful for a bug report: if the problem is not in the file, it comes from something after the game, like Windows or the headset.");
		}

		void RenderBackground()
		{
			const auto  corner = ui::GetWindowPos();
			const auto  size = ui::GetWindowSize();
			const float edge = ui::GetStyle()->ChildBorderSize;
			const ui::ImVec2 from{ corner.x + edge, corner.y + edge }, to{ corner.x + size.x - edge, corner.y + size.y - edge };
			auto* const list = ui::GetWindowDrawList();
			ui::ImDrawListManager::PushClipRect(list, from, to, false);
			ui::ImDrawListManager::AddRectFilled(list, from, to, ui::GetColorU32(kPage), 0.0f, 0);
			ui::ImDrawListManager::PopClipRect(list);
		}

		void __stdcall Render()
		{
			const float unit = ui::GetFontSize() / kFont;
			const float line = (std::max)(std::round(2.0f * unit), 1.0f);
			RenderBackground();
			for (const auto& [index, colour] : kColours) {
				ui::PushStyleColor(index, colour);
			}
			ui::PushStyleVar(ui::ImGuiStyleVar_FrameBorderSize, line);
			ui::PushStyleVar(ui::ImGuiStyleVar_FrameRounding, 0.0f);
			ui::PushStyleVar(ui::ImGuiStyleVar_GrabRounding, 0.0f);
			ui::PushStyleVar(ui::ImGuiStyleVar_GrabMinSize, 12.0f * unit);
			ui::PushStyleVar(ui::ImGuiStyleVar_ItemInnerSpacing, ui::ImVec2{ 12.0f * unit, 4.0f * unit });
			if (ui::BeginChild("##BinauralX")) {
				const float space = ui::GetContentRegionAvail().x;
				const float width = (std::min)(kColumn * unit, space);
				Page        page{ unit, (space - width) * 0.5f, width };
				RenderPicture(page);
				RenderStatus(page, Hrtf::GetStatus());
				RenderSettings(page);
				RenderSoundTest(page);
				RenderLog(page);
				RenderRecord(page);
			}
			ui::EndChild();
			ui::PopStyleVar(5);
			ui::PopStyleColor(static_cast<int>(kColours.size()));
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
