#include "PCH.h"
#include "Hrtf.h"
#include "Camera.h"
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
		struct PerformanceData
		{
			std::uint64_t audioCycles, totalCycles;
			std::uint32_t minimumCycles, maximumCycles, memory, latency, glitches;
			std::uint32_t voices[8];
		};
#pragma pack(pop)
		static_assert(sizeof(VoiceSends) == 12 && sizeof(SendDescriptor) == 12 && sizeof(VoiceDetails) == 12);
		static_assert(sizeof(EffectChain) == 12 && sizeof(EffectDescriptor) == 16);

		using Calculate_t = void (*)(const void*, const X3DAUDIO_LISTENER*, const X3DAUDIO_EMITTER*, std::uint32_t, DSPSettings*);
		using CoCreateInstance_t = HRESULT(__stdcall*)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID*);
		using CreateMasteringVoice_t = HRESULT(__stdcall*)(void*, void**, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, const void*);
		using CreateSourceVoice_t = HRESULT(__stdcall*)(void*, void**, const WAVEFORMATEX*, std::uint32_t, float, void*, const void*, const EffectChain*);
		using CreateSubmixVoice_t = HRESULT(__stdcall*)(void*, void**, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, const void*, const EffectChain*);
		using GetDeviceDetails_t = HRESULT(__stdcall*)(void*, std::uint32_t, void*);
		using GetPerformanceData_t = void(__stdcall*)(void*, PerformanceData*);
		using GetVoiceDetails_t = void(__stdcall*)(void*, VoiceDetails*);
		using SetVolume_t = HRESULT(__stdcall*)(void*, float, std::uint32_t);
		using SetOutputMatrix_t = HRESULT(__stdcall*)(void*, void*, std::uint32_t, std::uint32_t, const float*, std::uint32_t);
		using DestroyVoice_t = void(__stdcall*)(void*);

		constexpr std::uint32_t kCalculateMatrix = 0x1;
		constexpr std::uint32_t kGameChannels = 6;
		constexpr std::size_t   kGetVoiceDetails = 0;
		constexpr std::size_t   kGetDeviceDetails = 4;
		constexpr std::size_t   kCreateSourceVoice = 8;
		constexpr std::size_t   kCreateSubmixVoice = 9;
		constexpr std::size_t   kCreateMasteringVoice = 10;
		constexpr std::size_t   kGetPerformanceData = 14;
		constexpr std::size_t   kSetVolume = 12;
		constexpr std::size_t   kSetOutputMatrix = 16;
		constexpr std::size_t   kDestroyVoice = 18;
		constexpr double        kFront = 81.0 / 275.0, kCentre = 229.0 / 1100.0, kRearSame = 277.0 / 1100.0, kRearOther = 17.0 / 110.0;
		constexpr double        kBinauralLevel = 0.70710678118654752;
		constexpr float         kDistanceStrength = 2.0f;
		constexpr float         kFadeStart = 210.0f, kFadeFull = 560.0f;
		constexpr std::uint32_t kFadeSteps = 10;
		constexpr std::size_t   kGameSoundVoice = 0x128;
		constexpr std::size_t   kGameSoundDsp = 0x130;
		constexpr std::size_t   kSuspects = 3;
		constexpr float         kAudible = 0.001f;
		constexpr float         kMetresPerUnit = 0.01428f;
		constexpr std::uint32_t kVoiceCategory = 0x000876BB, kVoiceGeneralCategory = 0x000876BD;

		constexpr GUID kXAudio2{ 0x5a508685, 0xa254, 0x4fba, { 0x9b, 0x82, 0x9a, 0x24, 0xb0, 0x03, 0x06, 0xaf } };
		constexpr GUID kXAudio2Debug{ 0xdb05ea35, 0x0329, 0x4d4b, { 0xa5, 0x3a, 0x6d, 0xea, 0xd0, 0x3d, 0x38, 0x52 } };
		constexpr GUID kIXAudio2{ 0x8bcf1f58, 0x9fe7, 0x4583, { 0x8a, 0xc6, 0xe2, 0xad, 0xc4, 0x65, 0xc8, 0xbb } };
		bool           Same(const GUID& a, const GUID& b) { return std::memcmp(&a, &b, sizeof(GUID)) == 0; }

		Calculate_t            g_next{ nullptr };
		CoCreateInstance_t     g_coCreateInstance{ nullptr };
		CreateMasteringVoice_t g_createMasteringVoice{ nullptr };
		CreateSourceVoice_t    g_createSourceVoice{ nullptr };
		CreateSubmixVoice_t    g_createSubmixVoice{ nullptr };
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
			SetVolume_t       setVolume;
		};
		std::mutex                                          g_lock;
		std::vector<VoiceClass>                             g_classes;

		struct Sound
		{
			RE::BSResource::ID file{};
			std::string_view   type;
			std::uint32_t      category{ 0 };
			float              metres{ 0.0f }, volume{ 1.0f }, share{ static_cast<float>(kFront) };
			bool               known{ false }, positioned{ false }, badVolume{ false };
		};
		struct Voice
		{
			Binaural::Effect* effect;
			Sound             sound;
		};
		struct Suspect
		{
			Sound       sound;
			float       level;
			const void* effect;
		};
		std::unordered_map<void*, Voice> g_voices;
		std::vector<Suspect>             g_loudest, g_broken;

		struct Pending
		{
			bool               valid;
			float              x, y, z;
			Binaural::Distance distance;
			const void*        voice;
			Sound              sound;
		};
		thread_local Pending t_pending{};
		thread_local bool    t_soundTest{ false };

		std::atomic<std::uint64_t> g_calcs{ 0 }, g_binauralSets{ 0 }, g_plainSets{ 0 }, g_otherSets{ 0 }, g_nullDest{ 0 }, g_otherSounds{ 0 }, g_voicesMade{ 0 }, g_voicesFailed{ 0 };
		std::atomic<std::uint64_t> g_badListener{ 0 }, g_badSound{ 0 }, g_badVolume{ 0 };
		std::atomic<std::int64_t>  g_lastLog{ 0 }, g_lastCheck{ 0 };

		std::int64_t Now() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

		std::wstring FilePath(HMODULE a_module)
		{
			std::wstring buffer(32768, L'\0');
			buffer.resize(GetModuleFileNameW(a_module, buffer.data(), static_cast<DWORD>(buffer.size())));
			return buffer;
		}

		bool FromWindows(const std::wstring& a_path)
		{
			std::wstring system(MAX_PATH, L'\0');
			system.resize(GetSystemDirectoryW(system.data(), static_cast<UINT>(system.size())));
			if (!system.empty() && _wcsnicmp(a_path.c_str(), system.c_str(), system.size()) == 0) {
				return true;
			}
			DWORD                  ignored{};
			std::vector<std::byte> info(GetFileVersionInfoSizeW(a_path.c_str(), &ignored));
			struct Language
			{
				WORD language, codePage;
			}* languages{ nullptr };
			UINT size{};
			if (info.empty() || !GetFileVersionInfoW(a_path.c_str(), 0, static_cast<DWORD>(info.size()), info.data()) ||
				!VerQueryValueW(info.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&languages), &size) || size < sizeof(Language)) {
				return false;
			}
			wchar_t*   company{ nullptr };
			const auto key = std::format(L"\\StringFileInfo\\{:04x}{:04x}\\CompanyName", languages->language, languages->codePage);
			return VerQueryValueW(info.data(), key.c_str(), reinterpret_cast<void**>(&company), &size) && size && std::wstring_view(company).starts_with(L"Microsoft");
		}

		std::string Utf8(std::wstring_view a_text)
		{
			const auto  length = static_cast<int>(a_text.size());
			std::string text(static_cast<std::size_t>(WideCharToMultiByte(CP_UTF8, 0, a_text.data(), length, nullptr, 0, nullptr, nullptr)), '\0');
			WideCharToMultiByte(CP_UTF8, 0, a_text.data(), length, text.data(), static_cast<int>(text.size()), nullptr, nullptr);
			return text;
		}

		HMODULE ModuleOf(const void* a_address)
		{
			HMODULE module{ nullptr };
			GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(a_address), &module);
			return module;
		}

		const void* JumpTarget(const void* a_code)
		{
			const auto* const code = static_cast<const std::uint8_t*>(a_code);
			std::int32_t      offset{};
			if (code[0] == 0xE9) {
				std::memcpy(&offset, code + 1, sizeof(offset));
				return code + 5 + offset;
			}
			const std::size_t prefix = code[0] == 0x48 ? 1 : 0;
			const void*       target{ nullptr };
			if (code[prefix] == 0xFF && code[prefix + 1] == 0x25) {
				std::memcpy(&offset, code + prefix + 2, sizeof(offset));
				std::memcpy(&target, code + prefix + 6 + offset, sizeof(target));
			} else if (code[0] == 0x48 && code[1] == 0xB8 && code[10] == 0xFF && code[11] == 0xE0) {
				std::memcpy(&target, code + 2, sizeof(target));
			}
			return target;
		}

		std::string OtherOwner(const void* a_function)
		{
			const auto  self = ModuleOf(reinterpret_cast<const void*>(&OtherOwner));
			const void* code = a_function;
			bool        known = true;
			for (int i = 0; code && i < 5; ++i) {
				const auto module = ModuleOf(code);
				known = module != nullptr;
				if (module == self) {
					return {};
				}
				if (module) {
					const auto path = FilePath(module);
					if (!FromWindows(path)) {
						return Utf8(std::filesystem::path(path).filename().native());
					}
				}
				code = JumpTarget(code);
			}
			return known ? std::string{} : "unknown code";
		}

		void NoteOwner(std::string_view a_name, const void* a_function)
		{
			static std::mutex                      lock;
			static std::unordered_set<std::string> seen;
			const auto                             owner = OtherOwner(a_function);
			if (owner.empty()) {
				return;
			}
			auto             text = std::format("{} is also changed by {}", a_name, owner);
			std::scoped_lock guard(lock);
			if (const auto [it, added] = seen.insert(std::move(text)); added) {
				logger::info("Other sound mod: {}", *it);
			}
		}

		void FindOtherMods();

		std::string Describe(const Suspect& a_suspect)
		{
			const auto& sound = a_suspect.sound;
			std::string text = sound.positioned ? "3D sound" : Settings::GetSingleton().enabled ? "2D sound" : "Sound";
			if (sound.known) {
				std::string extension;
				for (const char letter : sound.file.ext) {
					if ((letter >= '0' && letter <= '9') || (letter >= 'a' && letter <= 'z')) {
						extension += letter;
					}
				}
				text += std::format(" \"{}\" (file {:08X}.{}, folder {:08X}, category {:08X}), {:.1f} m away", sound.type, sound.file.file, extension, sound.file.dir, sound.category, sound.metres);
			}
			text += std::format(", volume {:.2f}", sound.volume);
			return a_suspect.level > 0.0f ? text + std::format(", {:.1f} dB", 20.0f * std::log10(a_suspect.level)) : text;
		}

		std::string Describe(const std::vector<Suspect>& a_suspects)
		{
			std::string text;
			for (const auto& suspect : a_suspects) {
				text += std::format("{}{}", text.empty() ? "" : "; ", Describe(suspect));
			}
			return text;
		}

		bool SameFile(const Sound& a_left, const Sound& a_right)
		{
			return a_left.known == a_right.known && a_left.positioned == a_right.positioned && std::memcmp(&a_left.file, &a_right.file, sizeof(a_left.file)) == 0;
		}

		void Judge(Voice& a_voice)
		{
			const auto level = Binaural::TakeLevel(a_voice.effect);
			const auto isSame = [&](const Suspect& a_suspect) { return SameFile(a_suspect.sound, a_voice.sound); };
			if ((level.broken || a_voice.sound.badVolume) && g_broken.size() < kSuspects && std::ranges::none_of(g_broken, isSame)) {
				g_broken.push_back({ a_voice.sound, 0.0f, a_voice.effect });
			}
			a_voice.sound.badVolume = false;
			const float loud = level.peak * a_voice.sound.share * a_voice.sound.volume;
			if (!(loud > kAudible) || !std::isfinite(loud)) {
				return;
			}
			if (const auto it = std::ranges::find_if(g_loudest, [&](const Suspect& a_suspect) { return a_suspect.effect == a_voice.effect && isSame(a_suspect); }); it != g_loudest.end()) {
				if (loud > it->level) {
					*it = { a_voice.sound, loud, a_voice.effect };
				}
			} else {
				g_loudest.push_back({ a_voice.sound, loud, a_voice.effect });
			}
			std::ranges::sort(g_loudest, std::ranges::greater{}, &Suspect::level);
			if (g_loudest.size() > kSuspects) {
				g_loudest.pop_back();
			}
		}

		struct Found
		{
			std::vector<Suspect> loudest, broken;
			std::uint64_t      listener{ 0 }, sound{ 0 }, volume{ 0 }, dropouts{ 0 };
			Binaural::Problems audio{};

			bool Positions() const { return listener || sound; }
			bool Broken() const { return volume || audio.brokenInput || audio.brokenHrtf || audio.brokenOutput; }
			bool Slow() const { return dropouts || audio.slowPasses; }
		};

		void LogProblems()
		{
			const auto now = Now();
			auto       last = g_lastCheck.load(std::memory_order_relaxed);
			if (now - last < 1000 || !g_lastCheck.compare_exchange_strong(last, now)) {
				return;
			}
			static std::mutex    lock;
			static Found         found;
			static std::int64_t  written = now - 10000;
			static std::uint32_t glitches = 0;
			std::scoped_lock     guard(lock);
			const auto audio = Binaural::TakeProblems();
			{
				std::scoped_lock voices(g_lock);
				for (auto& [voice, entry] : g_voices) {
					Judge(entry);
				}
				if (audio.loudSamples && audio.peak > found.audio.peak) {
					found.loudest = g_loudest;
				}
				for (const auto& suspect : g_broken) {
					if (found.broken.size() < kSuspects && std::ranges::none_of(found.broken, [&](const Suspect& a_known) { return SameFile(a_known.sound, suspect.sound); })) {
						found.broken.push_back(suspect);
					}
				}
				g_loudest.clear();
				g_broken.clear();
			}
			found.listener += g_badListener.exchange(0);
			found.sound += g_badSound.exchange(0);
			found.volume += g_badVolume.exchange(0);
			found.audio.brokenInput += audio.brokenInput;
			found.audio.brokenHrtf += audio.brokenHrtf;
			found.audio.brokenOutput += audio.brokenOutput;
			found.audio.loudSamples += audio.loudSamples;
			found.audio.slowPasses += audio.slowPasses;
			found.audio.peak = (std::max)(found.audio.peak, audio.peak);
			found.audio.slowestMs = (std::max)(found.audio.slowestMs, audio.slowestMs);
			found.audio.passMs = audio.passMs;
			if (g_engine) {
				PerformanceData data{};
				reinterpret_cast<GetPerformanceData_t>((*static_cast<void***>(g_engine))[kGetPerformanceData])(g_engine, &data);
				found.dropouts += data.glitches > glitches ? data.glitches - glitches : 0;
				glitches = data.glitches;
			}
			if (now - written < 10000) {
				return;
			}
			const bool any = found.Positions() || found.Broken() || found.audio.loudSamples || found.Slow();
			if (found.Positions()) {
				logger::warn("Invalid positions from the game: camera or headset {} times, sounds {} times", found.listener, found.sound);
			}
			if (found.Broken()) {
				logger::warn("Broken sound: invalid volumes from the game {}, broken blocks in the game's sounds {}, broken blocks after the HRTF {}, broken samples in the output {}", found.volume, found.audio.brokenInput,
					found.audio.brokenHrtf, found.audio.brokenOutput);
				if (!found.broken.empty()) {
					logger::warn("Broken sounds: {}", Describe(found.broken));
				}
			}
			if (found.audio.loudSamples) {
				logger::warn("Sound too loud: up to {:.1f} dB over the limit, {} samples (HRTF {}, volume {:.2f})", 20.0f * std::log10(found.audio.peak), found.audio.loudSamples,
					Settings::GetSingleton().enabled ? "on" : "off", Settings::GetSingleton().volume.load());
				if (!found.loudest.empty()) {
					logger::warn("Loudest sounds at that time: {}", Describe(found.loudest));
				}
			}
			if (found.Slow()) {
				logger::warn("Sound processing too slow: {} dropouts, BinauralX needed up to {:.2f} ms of the {:.1f} ms available, {} times more than half", found.dropouts, found.audio.slowestMs, found.audio.passMs,
					found.audio.slowPasses);
			}
			if (any) {
				FindOtherMods();
				written = now;
			}
			found = {};
		}

		bool Finite(const X3DAUDIO_VECTOR& a_vector) { return std::isfinite(a_vector.x) && std::isfinite(a_vector.y) && std::isfinite(a_vector.z); }
		bool Direction(const X3DAUDIO_VECTOR& a_vector) { return Finite(a_vector) && a_vector.x * a_vector.x + a_vector.y * a_vector.y + a_vector.z * a_vector.z > 0.25f; }

		void CheckPositions(const X3DAUDIO_LISTENER& a_listener, const X3DAUDIO_EMITTER& a_emitter)
		{
			if (!Finite(a_listener.Position) || !Direction(a_listener.OrientFront) || !Direction(a_listener.OrientTop)) {
				g_badListener.fetch_add(1, std::memory_order_relaxed);
			} else if (!Finite(a_emitter.Position)) {
				g_badSound.fetch_add(1, std::memory_order_relaxed);
			}
		}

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
						 "{:.1f} s binaural audio, {:.1f} s passed through, {:.1f} s binaural diffuse reverb; effect locks {} ({} not binaural); effect time {:.1f} ms ({:.3f} % of one core)",
				g_calcs.exchange(0), g_binauralSets.exchange(0), g_plainSets.exchange(0), g_otherSounds.exchange(0), g_otherSets.exchange(0), g_nullDest.exchange(0), live, g_voicesMade.load(), g_voicesFailed.load(),
				c.binauralFrames / 48000.0, c.passFrames / 48000.0, c.reverbFrames / 48000.0, c.locks, c.badLocks, c.effectMs, c.effectMs / 100.0);
			const auto mix = Binaural::TakeMix();
			const auto decibels = [](float a_level) { return 20.0f * std::log10((std::max)(a_level, 1e-6f)); };
			logger::info("Mix: loudest left {:.1f} dB, right {:.1f} dB; average left {:.1f} dB, right {:.1f} dB; at most {} 3D and {} 2D sounds at once", decibels(mix.peakLeft), decibels(mix.peakRight), decibels(mix.averageLeft),
				decibels(mix.averageRight), mix.positioned, mix.plain);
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

		std::string_view Readable(std::string_view a_name)
		{
			constexpr std::array<std::pair<std::string_view, std::string_view>, 7> kNames{ { { "VOC", "Voice" }, { "FST", "Footsteps" }, { "SFX", "Effects" }, { "AMB", "Ambience" }, { "MAG", "Magic" }, { "MUS", "Music" }, { "UI", "Menu" } } };
			constexpr std::string_view                                             kPrefix = "AudioCategory";
			if (!a_name.starts_with(kPrefix)) {
				return a_name;
			}
			a_name.remove_prefix(kPrefix.size());
			for (const auto& [code, name] : kNames) {
				if (a_name.starts_with(code)) {
					return name;
				}
			}
			return a_name;
		}

		void Classify(Sound& a_sound, const void* a_category)
		{
			a_sound.type = "unknown";
			const auto name = a_category ? ClassName(a_category) : std::string_view{};
			if (name.starts_with(".?AUNonDialogSubCategory@")) {
				a_sound.type = "Voice";
			}
			if (name != ".?AVBGSSoundCategory@@") {
				return;
			}
			const auto* form = static_cast<const RE::BGSSoundCategory*>(static_cast<const RE::BSISoundCategory*>(a_category));
			a_sound.category = form->GetFormID();
			for (; form; form = form->parentCategory) {
				if (const auto* const text = form->GetFullName(); text && *text) {
					a_sound.type = Readable(text);
					return;
				}
			}
		}

		Sound SoundOf(const std::byte* a_sound, float a_units)
		{
			Sound sound;
			sound.positioned = true;
			sound.metres = a_units * kMetresPerUnit;
			if (a_sound) {
				sound.known = true;
				sound.file = reinterpret_cast<const RE::BSGameSound*>(a_sound)->resourceID;
				Classify(sound, reinterpret_cast<const RE::BSGameSound*>(a_sound)->category);
			}
			return sound;
		}

		void Remember(void* a_voice, Sound a_sound)
		{
			std::scoped_lock guard(g_lock);
			const auto       it = g_voices.find(a_voice);
			if (it == g_voices.end()) {
				return;
			}
			Judge(it->second);
			a_sound.volume = it->second.sound.volume;
			it->second.sound = a_sound;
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

		Binaural::Distance DistanceFor(float a_units, const X3DAUDIO_EMITTER& a_emitter, const DSPSettings* a_dsp, float a_behind)
		{
			const float behind = a_behind > 0.0f ? (std::min)(a_behind, 1.0f) : 0.0f;
			const float strength = kDistanceStrength * Settings::GetSingleton().distanceEffect.load(std::memory_order_relaxed) * behind;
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
			CheckPositions(*a_listener, *a_emitter);
			const auto& f = a_listener->OrientFront;
			const auto& t = a_listener->OrientTop;
			const X3DAUDIO_VECTOR r{ t.y * f.z - t.z * f.y, t.z * f.x - t.x * f.z, t.x * f.y - t.y * f.x };
			const X3DAUDIO_VECTOR d{ a_emitter->Position.x - a_listener->Position.x, a_emitter->Position.y - a_listener->Position.y, a_emitter->Position.z - a_listener->Position.z };
			float x = d.x * r.x + d.y * r.y + d.z * r.z;
			float y = d.x * t.x + d.y * t.y + d.z * t.z;
			float z = -(d.x * f.x + d.y * f.y + d.z * f.z);
			if (const float scale = t_soundTest ? 1.0f : Camera::PerspectiveScale(); scale != 1.0f) {
				x *= scale;
				y *= scale;
			}
			Normalize(x, y, z);
			const float       units = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
			const auto* const sound = GameSound(a_dsp);
			t_pending = { true, x, y, z, DistanceFor(units, *a_emitter, a_dsp, z), sound ? *reinterpret_cast<const void* const*>(sound + kGameSoundVoice) : nullptr, SoundOf(sound, units) };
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

		std::string_view SlotName(std::size_t a_slot)
		{
			switch (a_slot) {
			case kCreateSourceVoice:
				return "CreateSourceVoice";
			case kCreateMasteringVoice:
				return "CreateMasteringVoice";
			case kCreateSubmixVoice:
				return "CreateSubmixVoice";
			case kSetOutputMatrix:
				return "SetOutputMatrix";
			case kSetVolume:
				return "SetVolume";
			default:
				return "DestroyVoice";
			}
		}

		void FindOtherMods()
		{
			const auto import = [](std::string_view a_dll, std::string_view a_name) {
				if (const auto address = SKSE::GetIATAddr(a_dll, a_name)) {
					NoteOwner(a_name, *reinterpret_cast<void* const*>(address));
				}
			};
			import("X3DAudio1_7.dll", "X3DAudioCalculate");
			import("ole32.dll", "CoCreateInstance");
			if (g_engine) {
				auto** const vtable = *static_cast<void***>(g_engine);
				NoteOwner(SlotName(kCreateMasteringVoice), vtable[kCreateMasteringVoice]);
				NoteOwner(SlotName(kCreateSourceVoice), vtable[kCreateSourceVoice]);
				NoteOwner(SlotName(kCreateSubmixVoice), vtable[kCreateSubmixVoice]);
			}
			std::vector<void**> classes;
			{
				std::scoped_lock guard(g_lock);
				for (const auto& c : g_classes) {
					classes.push_back(c.vtable);
				}
			}
			for (auto** const vtable : classes) {
				NoteOwner(SlotName(kSetOutputMatrix), vtable[kSetOutputMatrix]);
				NoteOwner(SlotName(kDestroyVoice), vtable[kDestroyVoice]);
				NoteOwner(SlotName(kSetVolume), vtable[kSetVolume]);
			}
		}

		template <class T>
		T PatchSlot(void** a_vtable, std::size_t a_slot, void* a_thunk)
		{
			DWORD old{};
			VirtualProtect(&a_vtable[a_slot], sizeof(void*), PAGE_EXECUTE_READWRITE, &old);
			const auto original = reinterpret_cast<T>(a_vtable[a_slot]);
			NoteOwner(SlotName(a_slot), a_vtable[a_slot]);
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
					effect = it->second.effect;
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
				auto         sound = t_pending.sound;
				sound.share = static_cast<float>(gain * kFront);
				if (!std::isfinite(gain)) {
					g_badVolume.fetch_add(1, std::memory_order_relaxed);
					sound.badVolume = true;
				}
				Remember(a_voice, sound);
				m[0 * layout.out + layout.left] = static_cast<float>(gain);
				m[1 * layout.out + layout.right] = static_cast<float>(gain);
				Binaural::SetDirection(effect, true, t_pending.x, t_pending.y, t_pending.z, t_pending.distance);
				t_pending.valid = false;
				g_binauralSets.fetch_add(1, std::memory_order_relaxed);
			} else {
				if (master) {
					Binaural::SetDirection(effect, false, 0.0f, 0.0f, -1.0f);
					Sound  sound;
					double left = 0.0, right = 0.0;
					for (std::uint32_t s = 0; s < layout.in && a_dstCh == kGameChannels; ++s) {
						const auto at = [&](std::uint32_t a_channel) { return static_cast<double>(a_matrix[a_channel * layout.in + s]); };
						left += std::fabs(kFront * at(0) + kCentre * at(2) + kRearSame * at(4) + kRearOther * at(5));
						right += std::fabs(kFront * at(1) + kCentre * at(2) + kRearSame * at(5) + kRearOther * at(4));
					}
					sound.share = static_cast<float>((std::max)(left, right));
					Remember(a_voice, sound);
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
			LogProblems();
			return original(a_voice, a_dest, layout.out, a_dstCh, m.data(), a_op);
		}

		HRESULT __stdcall SetVolumeThunk(void* a_voice, float a_volume, std::uint32_t a_op)
		{
			SetVolume_t original{ nullptr };
			{
				std::scoped_lock guard(g_lock);
				const auto*      c = ClassOf(a_voice);
				original = c ? c->setVolume : nullptr;
				if (const auto it = g_voices.find(a_voice); it != g_voices.end() && it->second.sound.volume != a_volume) {
					Judge(it->second);
					it->second.sound.volume = a_volume;
				}
			}
			return original ? original(a_voice, a_volume, a_op) : E_FAIL;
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
					Judge(it->second);
					effect = it->second.effect;
					g_voices.erase(it);
				}
			}
			if (original) {
				original(a_voice);
			}
			Binaural::Release(effect);
		}

		SetOutputMatrix_t HookVoice(void* a_voice)
		{
			if (const auto* const c = ClassOf(a_voice)) {
				return c->setOutputMatrix;
			}
			auto** vtable = *static_cast<void***>(a_voice);
			g_classes.push_back({ vtable, PatchSlot<SetOutputMatrix_t>(vtable, kSetOutputMatrix, reinterpret_cast<void*>(SetOutputMatrixThunk)),
				PatchSlot<DestroyVoice_t>(vtable, kDestroyVoice, reinterpret_cast<void*>(DestroyVoiceThunk)), PatchSlot<SetVolume_t>(vtable, kSetVolume, reinterpret_cast<void*>(SetVolumeThunk)) });
			logger::info("Source voice class {} hooked", g_classes.size());
			return g_classes.back().setOutputMatrix;
		}

		HRESULT CreatePlainVoice(void* a_engine, void** a_voice, const WAVEFORMATEX* a_format, std::uint32_t a_flags, float a_maxRatio, void* a_callback, const void* a_sends, const EffectChain* a_chain)
		{
			const auto result = g_createSourceVoice(a_engine, a_voice, a_format, a_flags, a_maxRatio, a_callback, a_sends, a_chain);
			if (SUCCEEDED(result) && a_voice && *a_voice) {
				std::scoped_lock guard(g_lock);
				HookVoice(*a_voice);
			}
			return result;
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
				return CreatePlainVoice(a_engine, a_voice, a_format, a_flags, a_maxRatio, a_callback, a_sends, a_chain);
			}
			const auto& layout = channels == 1 ? Binaural::kMono : Binaural::kStereo;
			auto* const effect = Binaural::Create(layout);
			if (!effect) {
				return CreatePlainVoice(a_engine, a_voice, a_format, a_flags, a_maxRatio, a_callback, a_sends, a_chain);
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
				return CreatePlainVoice(a_engine, a_voice, a_format, a_flags, a_maxRatio, a_callback, a_sends, a_chain);
			}
			SetOutputMatrix_t setOutputMatrix{ nullptr };
			{
				std::scoped_lock guard(g_lock);
				g_voices[*a_voice] = { effect, {} };
				setOutputMatrix = HookVoice(*a_voice);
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
			std::array<wchar_t, 256>    name{};
			const auto                  hr = get(a_engine, a_device, details.data());
			if (SUCCEEDED(hr)) {
				std::memcpy(&channels, details.data() + 1028 + 2, sizeof(channels));
				std::memcpy(&rate, details.data() + 1028 + 4, sizeof(rate));
				std::memcpy(name.data(), details.data() + 512, sizeof(name) - sizeof(wchar_t));
			}
			const bool on = a_channels == kGameChannels;
			HRESULT    result = E_FAIL;
			if (on && channels >= 2) {
				const auto* const             chain = static_cast<const EffectChain*>(a_chain);
				std::vector<EffectDescriptor> descriptors;
				if (chain && chain->count && chain->descriptors) {
					descriptors.assign(chain->descriptors, chain->descriptors + chain->count);
				}
				auto* const output = Binaural::CreateOutput(channels);
				descriptors.push_back({ output, TRUE, kGameChannels });
				const EffectChain withOutput{ static_cast<std::uint32_t>(descriptors.size()), descriptors.data() };
				result = g_createMasteringVoice(a_engine, a_voice, a_channels, a_rate, a_flags, a_device, &withOutput);
				output->Release();
				if (FAILED(result)) {
					logger::error("Output with the {} failed (0x{:X}); made without it", channels > 2 ? "stereo fold" : "output check", static_cast<std::uint32_t>(result));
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
			logger::info("Game mix {} channels, device {} channels {} Hz ({}): {}", a_channels, channels, rate, Utf8(name.data()), on ? "binaural on for 3D sounds" : "nothing changed (not a 6 channel game mix)");
			return result;
		}

		HMODULE ModuleAt(const void* a_address)
		{
			HMODULE module{ nullptr };
			GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(a_address), &module);
			return module;
		}

		bool IsGameReverb(void* a_engine, std::uint32_t a_channels, const EffectChain* a_chain)
		{
			if (a_engine != g_engine || a_channels != 2 || !a_chain || !a_chain->count || !a_chain->descriptors) {
				return false;
			}
			const auto& last = a_chain->descriptors[a_chain->count - 1];
			const auto  engine = ModuleAt(*static_cast<void**>(a_engine));
			return last.effect && last.outputChannels == 2 && engine && ModuleAt(*reinterpret_cast<void**>(last.effect)) == engine;
		}

		HRESULT __stdcall CreateSubmixVoiceThunk(void* a_engine, void** a_voice, std::uint32_t a_channels, std::uint32_t a_rate, std::uint32_t a_flags, std::uint32_t a_stage, const void* a_sends,
			const EffectChain* a_chain)
		{
			if (g_active.load() && IsGameReverb(a_engine, a_channels, a_chain)) {
				std::vector<EffectDescriptor> descriptors(a_chain->descriptors, a_chain->descriptors + a_chain->count);
				auto* const                   reverb = Binaural::CreateReverb();
				descriptors.push_back({ reverb, TRUE, 2 });
				const EffectChain chain{ static_cast<std::uint32_t>(descriptors.size()), descriptors.data() };
				const auto        result = g_createSubmixVoice(a_engine, a_voice, a_channels, a_rate, a_flags, a_stage, a_sends, &chain);
				reverb->Release();
				if (SUCCEEDED(result) && a_voice && *a_voice) {
					logger::info("Game reverb found ({} effects, {} Hz): binaural diffuse reverb added", a_chain->count, a_rate);
					return result;
				}
				logger::error("Reverb with the binaural diffuse reverb failed (0x{:X}); made without it", static_cast<std::uint32_t>(result));
			}
			return g_createSubmixVoice(a_engine, a_voice, a_channels, a_rate, a_flags, a_stage, a_sends, a_chain);
		}

		void HookEngine(void* a_engine)
		{
			static void** hooked{ nullptr };
			auto** const  vtable = *static_cast<void***>(a_engine);
			if (vtable == hooked) {
				return;
			}
			if (hooked && hooked[kCreateMasteringVoice] == reinterpret_cast<void*>(CreateMasteringVoiceThunk) && hooked[kCreateSourceVoice] == reinterpret_cast<void*>(CreateSourceVoiceThunk)) {
				PatchSlot<CreateMasteringVoice_t>(hooked, kCreateMasteringVoice, reinterpret_cast<void*>(g_createMasteringVoice));
				PatchSlot<CreateSourceVoice_t>(hooked, kCreateSourceVoice, reinterpret_cast<void*>(g_createSourceVoice));
				PatchSlot<CreateSubmixVoice_t>(hooked, kCreateSubmixVoice, reinterpret_cast<void*>(g_createSubmixVoice));
			}
			hooked = vtable;
			g_createMasteringVoice = PatchSlot<CreateMasteringVoice_t>(vtable, kCreateMasteringVoice, reinterpret_cast<void*>(CreateMasteringVoiceThunk));
			g_createSourceVoice = PatchSlot<CreateSourceVoice_t>(vtable, kCreateSourceVoice, reinterpret_cast<void*>(CreateSourceVoiceThunk));
			g_createSubmixVoice = PatchSlot<CreateSubmixVoice_t>(vtable, kCreateSubmixVoice, reinterpret_cast<void*>(CreateSubmixVoiceThunk));
			logger::info("XAudio2 created: voice creation hooked");
		}

		HRESULT __stdcall CoCreateInstanceThunk(REFCLSID a_clsid, LPUNKNOWN a_outer, DWORD a_context, REFIID a_iid, LPVOID* a_out)
		{
			const bool audio = !g_engine && a_out && (Same(a_clsid, kXAudio2) || Same(a_clsid, kXAudio2Debug)) && Same(a_iid, kIXAudio2);
			void*      first{ nullptr };
			if (audio && SUCCEEDED(CoCreateInstance(a_clsid, nullptr, a_context, a_iid, &first)) && first) {
				HookEngine(first);
			}
			const auto result = g_coCreateInstance(a_clsid, a_outer, a_context, a_iid, a_out);
			if (audio && SUCCEEDED(result) && *a_out) {
				g_engine = *a_out;
				HookEngine(g_engine);
			}
			if (first) {
				static_cast<IUnknown*>(first)->Release();
			}
			return result;
		}

		void CheckOtherHrtf()
		{
			const auto module = GetModuleHandleW(L"X3DAudio1_7.dll");
			if (module && !FromWindows(FilePath(module))) {
				logger::warn("Another x3daudio1_7.dll is installed in the game folder, probably another HRTF mod. Remove it: the game can crash with both");
			}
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
		CheckOtherHrtf();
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
		NoteOwner("CoCreateInstance", reinterpret_cast<const void*>(create));
		const auto calculate = SKSE::PatchIAT(CalculateThunk, "X3DAudio1_7.dll", "X3DAudioCalculate");
		if (!calculate) {
			SKSE::PatchIAT(create, "ole32.dll", "CoCreateInstance");
			logger::error("X3DAudioCalculate import not found, nothing installed");
			return;
		}
		g_next = reinterpret_cast<Calculate_t>(calculate);
		NoteOwner("X3DAudioCalculate", reinterpret_cast<const void*>(calculate));
		g_state.store(State::kWaiting);
		logger::info("Installed: X3DAudioCalculate and CoCreateInstance imports");
	}

	void CheckOtherMods()
	{
		if (g_next) {
			FindOtherMods();
		}
	}

	Status GetStatus() { return { g_state.load(), g_gameChannels.load(), g_deviceChannels.load(), g_deviceRate.load() }; }

	Output GetOutput() { return { g_engine, g_master, g_gameChannels.load() }; }

	void Calculate(const void* a_instance, const void* a_listener, const void* a_emitter, std::uint32_t a_flags, void* a_dsp)
	{
		t_soundTest = true;
		CalculateThunk(a_instance, static_cast<const X3DAUDIO_LISTENER*>(a_listener), static_cast<const X3DAUDIO_EMITTER*>(a_emitter), a_flags, static_cast<DSPSettings*>(a_dsp));
		t_soundTest = false;
	}
}
