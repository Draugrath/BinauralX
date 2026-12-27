#include "PCH.h"
#include "Binaural.h"
#include "Settings.h"

namespace Binaural
{
	namespace
	{
#pragma pack(push, 1)
		struct Registration
		{
			CLSID         clsid;
			wchar_t       name[256];
			wchar_t       copyright[256];
			std::uint32_t major, minor, flags, minIn, maxIn, minOut, maxOut;
		};
		struct LockBuffer
		{
			const WAVEFORMATEX* format;
			std::uint32_t       maxFrames;
		};
		struct ProcessBuffer
		{
			void*         buffer;
			std::uint32_t flags;
			std::uint32_t frames;
		};
#pragma pack(pop)
		static_assert(sizeof(LockBuffer) == 12 && sizeof(ProcessBuffer) == 16);
		constexpr std::uint32_t kSilent = 0, kValid = 1;
		constexpr std::uint32_t kFlags = 0x2 | 0x4 | 0x8;
		constexpr GUID          kIXAPO{ 0xA90BC001, 0xE897, 0xE897, { 0x55, 0xE4, 0x9E, 0x47, 0x00, 0x00, 0x00, 0x00 } };
		constexpr GUID          kClsid{ 0x3f8c2d61, 0x4b7a, 0x4e19, { 0x8d, 0x52, 0x71, 0xa9, 0x0e, 0x3b, 0xc4, 0x27 } };
		constexpr GUID          kFoldClsid{ 0x3f8c2d63, 0x4b7a, 0x4e19, { 0x8d, 0x52, 0x71, 0xa9, 0x0e, 0x3b, 0xc4, 0x27 } };
		constexpr std::uint32_t kMixChannels = 6;
		constexpr float         kFoldFront = 81.0f / 275.0f, kFoldCentre = 229.0f / 1100.0f, kFoldLfe = 1.0f / 11.0f, kFoldRearSame = 277.0f / 1100.0f, kFoldRearOther = 17.0f / 110.0f;

		IPLContext            g_context{ nullptr };
		std::filesystem::path g_folder;

		constexpr std::array<const char*, Settings::kHrtfCount> kSofaFiles{ "", "sadie_d1.sofa", "sadie_d2.sofa" };
		constexpr std::array<float, Settings::kHrtfCount>       kCalibrationGainRms{ 0.99f, 3.07f, 3.87f };
		constexpr std::array<float, Settings::kHrtfCount>       kCalibrationGainRaw{ -0.42f, 2.44f, 3.39f };

		constexpr std::uint32_t                         kCentre = 2, kLfe = 3;
		constexpr std::array<std::uint32_t, 5>          kSpeakers{ 0, 1, 2, 4, 5 };
		constexpr float                                 kLfeIntoCentre = kFoldLfe / kFoldCentre;
		constexpr std::array<std::array<float, 2>, 5>   kSpeakerFold{ { { kFoldFront, 0.0f }, { 0.0f, kFoldFront }, { kFoldCentre, kFoldCentre }, { kFoldRearSame, kFoldRearOther }, { kFoldRearOther, kFoldRearSame } } };

		struct Hrtf
		{
			std::uint32_t              rate, frames;
			std::atomic<IPLHRTF>       handle;
			std::atomic<std::uint32_t> users{ 0 };
			std::string                file;
			std::array<std::array<std::atomic<float>, 5>, 5> cross{};
			std::atomic<float>         volume{ 0.0f };
		};

		struct Library
		{
			std::mutex                               lock;
			std::condition_variable                  wake;
			std::unordered_map<std::uint64_t, Hrtf*> hrtfs;
			bool                                     rebuild{ false };
			bool                                     wakeUp{ false };
		};
		Library& g_library = *new Library();
		std::atomic<bool> g_hrtfFailed{ false };

		std::atomic<std::uint64_t> g_binauralFrames{ 0 }, g_passFrames{ 0 }, g_surroundFrames{ 0 }, g_locks{ 0 }, g_badLocks{ 0 }, g_ticks{ 0 }, g_passTicks{ 0 };
		std::atomic<std::uint64_t> g_brokenInput{ 0 }, g_brokenHrtf{ 0 }, g_brokenOutput{ 0 }, g_loudSamples{ 0 }, g_slowPasses{ 0 };
		std::atomic<float>         g_peak{ 0.0f }, g_slowestMs{ 0.0f }, g_passMs{ 0.0f };
		std::atomic<float>         g_mixPeakLeft{ 0.0f }, g_mixPeakRight{ 0.0f };
		std::atomic<double>        g_mixPowerLeft{ 0.0 }, g_mixPowerRight{ 0.0 };
		std::atomic<std::uint64_t> g_mixFrames{ 0 };
		std::atomic<std::uint32_t> g_positionedNow{ 0 }, g_plainNow{ 0 }, g_positionedMost{ 0 }, g_plainMost{ 0 };

		double TicksPerSecond()
		{
			static const double perSecond = [] {
				LARGE_INTEGER freq;
				::QueryPerformanceFrequency(&freq);
				return static_cast<double>(freq.QuadPart);
			}();
			return perSecond;
		}

		std::mutex                           g_rateLock;
		std::map<std::string, std::uint64_t> g_rates;

		struct Timer
		{
			LARGE_INTEGER start;
			Timer() { ::QueryPerformanceCounter(&start); }
			~Timer()
			{
				LARGE_INTEGER end;
				::QueryPerformanceCounter(&end);
				const auto spent = static_cast<std::uint64_t>(end.QuadPart - start.QuadPart);
				g_ticks.fetch_add(spent, std::memory_order_relaxed);
				g_passTicks.fetch_add(spent, std::memory_order_relaxed);
			}
		};

		std::filesystem::path PathOf(const std::string& a_file) { return std::filesystem::path(std::u8string(a_file.begin(), a_file.end())).filename(); }

		std::string SofaFile()
		{
			const auto& settings = Settings::GetSingleton();
			const int   head = settings.hrtf;
			return head == Settings::kCustomHrtf ? settings.CustomHrtf() : kSofaFiles[head];
		}

		std::vector<char> ReadSofa(const std::string& a_file)
		{
			std::vector<char> data;
			if (a_file.empty()) {
				return data;
			}
			std::ifstream file(g_folder / PathOf(a_file), std::ios::binary | std::ios::ate);
			if (file) {
				data.resize(static_cast<std::size_t>(file.tellg()));
				file.seekg(0);
				file.read(data.data(), static_cast<std::streamsize>(data.size()));
			}
			if (!file || data.empty()) {
				logger::error("{} could not be read: Steam Audio's built-in HRTF is used", a_file);
				data.clear();
			}
			return data;
		}

		float CalibrationGain(bool a_builtIn)
		{
			const auto& settings = Settings::GetSingleton();
			const int   head = a_builtIn ? 0 : settings.hrtf.load();
			if (head >= Settings::kHrtfCount) {
				return 1.0f;
			}
			const float db = (settings.rmsNormalization ? kCalibrationGainRms : kCalibrationGainRaw)[head];
			return std::pow(10.0f, db / 20.0f);
		}

		IPLVirtualSurroundEffect CreateSurround(IPLHRTF a_hrtf, std::uint32_t a_rate, std::uint32_t a_frames)
		{
			IPLAudioSettings                 audio{ static_cast<IPLint32>(a_rate), static_cast<IPLint32>(a_frames) };
			IPLVirtualSurroundEffectSettings settings{};
			settings.speakerLayout.type = IPL_SPEAKERLAYOUTTYPE_SURROUND_5_1;
			settings.hrtf = a_hrtf;
			IPLVirtualSurroundEffect effect{ nullptr };
			return iplVirtualSurroundEffectCreate(g_context, &audio, &settings, &effect) == IPL_STATUS_SUCCESS ? effect : nullptr;
		}

		void MeasureSpeakers(Hrtf& a_hrtf, IPLHRTF a_handle, float a_volume)
		{
			constexpr std::size_t kLength = 8192;
			const std::size_t     blocks = (kLength + a_hrtf.frames - 1) / a_hrtf.frames, length = blocks * a_hrtf.frames;
			std::vector<float>    pink(length, 0.0f);
			double                b0 = 0.0, b1 = 0.0, b2 = 0.0, power = 0.0;
			for (std::size_t i = 0; i < length / 2; ++i) {
				const double white = i == 0 ? 1.0 : 0.0;
				b0 = 0.99765 * b0 + white * 0.0990460;
				b1 = 0.96300 * b1 + white * 0.2965164;
				b2 = 0.57000 * b2 + white * 1.0526913;
				pink[i] = static_cast<float>(b0 + b1 + b2 + white * 0.1848);
				power += static_cast<double>(pink[i]) * pink[i];
			}
			auto effect = a_volume > 1e-6f ? CreateSurround(a_handle, a_hrtf.rate, a_hrtf.frames) : nullptr;
			std::array<std::vector<float>, 5> heard;
			if (effect) {
				std::vector<float> none(a_hrtf.frames, 0.0f);
				for (std::size_t k = 0; k < kSpeakers.size(); ++k) {
					heard[k].assign(length * 2, 0.0f);
					iplVirtualSurroundEffectReset(effect);
					for (std::size_t b = 0; b < blocks; ++b) {
						std::array<float*, kMixChannels> in;
						in.fill(none.data());
						in[kSpeakers[k]] = pink.data() + b * a_hrtf.frames;
						float*                         out[2]{ heard[k].data() + b * a_hrtf.frames, heard[k].data() + length + b * a_hrtf.frames };
						IPLAudioBuffer                 inBuf{ kMixChannels, static_cast<IPLint32>(a_hrtf.frames), in.data() }, outBuf{ 2, static_cast<IPLint32>(a_hrtf.frames), out };
						IPLVirtualSurroundEffectParams params{ a_handle };
						iplVirtualSurroundEffectApply(effect, &params, &inBuf, &outBuf);
					}
				}
				iplVirtualSurroundEffectRelease(&effect);
			}
			a_hrtf.volume.store(a_volume, std::memory_order_relaxed);
			for (std::size_t i = 0; i < kSpeakers.size(); ++i) {
				for (std::size_t j = 0; j < kSpeakers.size(); ++j) {
					double sum = 0.0;
					for (std::size_t t = 0; t < heard[i].size() && t < heard[j].size(); ++t) {
						sum += static_cast<double>(heard[i][t]) * heard[j][t];
					}
					const double cross = sum > 0.0 || sum < 0.0 ? sum / (power * a_volume * a_volume) : 0.0;
					a_hrtf.cross[i][j].store(static_cast<float>(cross), std::memory_order_relaxed);
				}
			}
		}

		IPLHRTF BuildHrtf(std::uint32_t a_rate, std::uint32_t a_frames, std::vector<char>& a_sofa, float& a_volume)
		{
			a_volume = Settings::GetSingleton().volume;
			IPLAudioSettings audio{ static_cast<IPLint32>(a_rate), static_cast<IPLint32>(a_frames) };
			IPLHRTFSettings  settings{};
			settings.type = a_sofa.empty() ? IPL_HRTFTYPE_DEFAULT : IPL_HRTFTYPE_SOFA;
			settings.sofaData = a_sofa.empty() ? nullptr : reinterpret_cast<const IPLuint8*>(a_sofa.data());
			settings.sofaDataSize = static_cast<int>(a_sofa.size());
			settings.volume = a_volume * CalibrationGain(a_sofa.empty());
			settings.normType = Settings::GetSingleton().rmsNormalization ? IPL_HRTFNORMTYPE_RMS : IPL_HRTFNORMTYPE_NONE;
			IPLHRTF    hrtf{ nullptr };
			const auto err = iplHRTFCreate(g_context, &audio, &settings, &hrtf);
			if (err != IPL_STATUS_SUCCESS && !a_sofa.empty()) {
				logger::error("The SOFA file could not be loaded for {} Hz ({}): Steam Audio's built-in HRTF is used", a_rate, static_cast<int>(err));
				a_sofa.clear();
				return BuildHrtf(a_rate, a_frames, a_sofa, a_volume);
			}
			if (err != IPL_STATUS_SUCCESS) {
				logger::error("HRTF for {} Hz, {} frames: iplHRTFCreate failed ({})", a_rate, a_frames, static_cast<int>(err));
				return nullptr;
			}
			return hrtf;
		}

		void RebuildLoop();

		void WakeBuilder()
		{
			static std::once_flag once;
			std::call_once(once, [] { std::thread(RebuildLoop).detach(); });
			g_library.wakeUp = true;
			g_library.wake.notify_one();
		}

		Hrtf* HrtfFor(std::uint32_t a_rate, std::uint32_t a_frames)
		{
			const std::uint64_t key = (std::uint64_t(a_rate) << 32) | a_frames;
			std::scoped_lock    guard(g_library.lock);
			if (const auto it = g_library.hrtfs.find(key); it != g_library.hrtfs.end()) {
				return it->second;
			}
			std::vector<char> builtIn;
			float             volume{ 0.0f };
			const auto        handle = BuildHrtf(a_rate, a_frames, builtIn, volume);
			auto*      hrtf = handle ? new Hrtf{ a_rate, a_frames, handle } : nullptr;
			if (hrtf) {
				MeasureSpeakers(*hrtf, handle, volume);
				logger::info("HRTF ready for {} Hz, {} frames", a_rate, a_frames);
			}
			g_library.hrtfs.emplace(key, hrtf);
			if (hrtf && Settings::GetSingleton().hrtf != 0) {
				WakeBuilder();
			}
			return hrtf;
		}

		void RebuildLoop()
		{
			for (;;) {
				std::vector<Hrtf*> hrtfs;
				std::string        file;
				bool               custom{ false };
				{
					std::unique_lock guard(g_library.lock);
					g_library.wake.wait(guard, [] { return g_library.wakeUp; });
					file = SofaFile();
					custom = Settings::GetSingleton().hrtf == Settings::kCustomHrtf;
					for (const auto& [key, hrtf] : g_library.hrtfs) {
						if (hrtf && (g_library.rebuild || hrtf->file != file)) {
							hrtfs.push_back(hrtf);
						}
					}
					g_library.wakeUp = false;
					g_library.rebuild = false;
				}
				auto sofa = hrtfs.empty() ? std::vector<char>{} : ReadSofa(file);
				if (custom && file.empty()) {
					logger::error("iHRTF is {} but sCustomHRTF is empty: Steam Audio's built-in HRTF is used", Settings::kCustomHrtf);
					g_hrtfFailed = true;
				}
				for (auto* const hrtf : hrtfs) {
					const auto start = std::chrono::steady_clock::now();
					float      volume{ 0.0f };
					const auto next = BuildHrtf(hrtf->rate, hrtf->frames, sofa, volume);
					if (!next) {
						continue;
					}
					MeasureSpeakers(*hrtf, next, volume);
					auto previous = hrtf->handle.exchange(next);
					if (hrtf->file != file) {
						hrtf->file = file;
						logger::info("HRTF {} in use for {} Hz, {} frames ({} ms)", sofa.empty() ? "built-in" : file, hrtf->rate, hrtf->frames,
							std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
					}
					while (hrtf->users.load() != 0) {
						std::this_thread::sleep_for(1ms);
					}
					iplHRTFRelease(&previous);
				}
				if (!hrtfs.empty()) {
					g_hrtfFailed = sofa.empty() && (custom || !file.empty());
				}
				std::this_thread::sleep_for(30ms);
			}
		}

		struct Direction
		{
			float                 x, y, z;
			bool                  on;
			bool                  surround{ false };
			std::array<float, 12> levels{};
		};
	}

	float Peak(const float* a_data, std::size_t a_count)
	{
		std::int32_t top = 0;
		for (std::size_t i = 0; i < a_count; ++i) {
			const auto bits = std::bit_cast<std::int32_t>(a_data[i]) & 0x7FFFFFFF;
			top = bits > top ? bits : top;
		}
		return std::bit_cast<float>(top);
	}

	template <class T>
	void Raise(std::atomic<T>& a_value, T a_new)
	{
		T now = a_value.load(std::memory_order_relaxed);
		while (a_new > now && !a_value.compare_exchange_weak(now, a_new, std::memory_order_relaxed)) {
		}
	}

	float PlainGain()
	{
		const auto& settings = Settings::GetSingleton();
		if (!settings.enabled.load(std::memory_order_relaxed)) {
			return 1.0f;
		}
		const float gain = settings.volume.load(std::memory_order_relaxed);
		return std::isfinite(gain) && gain >= 0.0f ? gain : 1.0f;
	}

	class Effect final
	{
	public:
		explicit Effect(const Layout& a_layout) :
			layout(a_layout) {}
		virtual HRESULT __stdcall QueryInterface(REFIID a_iid, void** a_out)
		{
			if (!a_out) {
				return E_POINTER;
			}
			if (std::memcmp(&a_iid, &__uuidof(::IUnknown), sizeof(GUID)) == 0 || std::memcmp(&a_iid, &kIXAPO, sizeof(GUID)) == 0) {
				*a_out = this;
				AddRef();
				return S_OK;
			}
			*a_out = nullptr;
			return E_NOINTERFACE;
		}
		virtual ULONG __stdcall AddRef() { return ++refs; }
		std::uint32_t fileRate{ 0 };
		const Layout  layout;
		virtual ULONG __stdcall Release()
		{
			const auto left = --refs;
			if (left == 0) {
				delete this;
			}
			return left;
		}
		virtual HRESULT __stdcall GetRegistrationProperties(Registration** a_out)
		{
			if (!a_out) {
				return E_POINTER;
			}
			auto* r = static_cast<Registration*>(CoTaskMemAlloc(sizeof(Registration)));
			if (!r) {
				return E_OUTOFMEMORY;
			}
			*r = Registration{};
			r->clsid = kClsid;
			wcscpy_s(r->name, L"BinauralX HRTF");
			wcscpy_s(r->copyright, L"Steam Audio (c) Valve Corporation, Apache-2.0");
			r->major = 1;
			r->flags = kFlags;
			r->minIn = r->maxIn = r->minOut = r->maxOut = 1;
			*a_out = r;
			return S_OK;
		}
		virtual HRESULT __stdcall IsInputFormatSupported(const WAVEFORMATEX*, const WAVEFORMATEX* a_requested, WAVEFORMATEX** a_supported)
		{
			if (a_supported) {
				*a_supported = nullptr;
			}
			return a_requested ? S_OK : E_POINTER;
		}
		virtual HRESULT __stdcall IsOutputFormatSupported(const WAVEFORMATEX*, const WAVEFORMATEX* a_requested, WAVEFORMATEX** a_supported)
		{
			if (a_supported) {
				*a_supported = nullptr;
			}
			return a_requested ? S_OK : E_POINTER;
		}
		virtual HRESULT __stdcall Initialize(const void*, std::uint32_t) { return S_OK; }
		virtual void __stdcall Reset()
		{
			if (effect) {
				iplBinauralEffectReset(effect);
			}
			wasOn = false;
			LeaveSurround();
		}
		virtual HRESULT __stdcall LockForProcess(std::uint32_t a_inCount, const LockBuffer* a_in, std::uint32_t a_outCount, const LockBuffer* a_out)
		{
			const WAVEFORMATEX* in = a_inCount && a_in ? a_in->format : nullptr;
			const WAVEFORMATEX* out = a_outCount && a_out ? a_out->format : nullptr;
			working = false;
			if (in && out && in->nChannels == layout.in && out->nChannels == layout.out && in->wBitsPerSample == 32 && out->wBitsPerSample == 32 && in->nSamplesPerSec > 0 &&
				in->nSamplesPerSec == out->nSamplesPerSec && a_in->maxFrames > 0) {
				const auto rate = in->nSamplesPerSec;
				frames = a_in->maxFrames;
				if (auto old = around.load(); old && (rate != aroundRate || frames != aroundFrames)) {
					around = nullptr;
					iplVirtualSurroundEffectRelease(&old);
				}
				if (auto* const hrtf = HrtfFor(rate, frames)) {
					if (effect && (rate != effectRate || frames != effectFrames)) {
						iplBinauralEffectRelease(&effect);
					}
					if (!effect) {
						IPLAudioSettings          audio{ static_cast<IPLint32>(rate), static_cast<IPLint32>(frames) };
						hrtf->users.fetch_add(1);
						IPLBinauralEffectSettings settings{ hrtf->handle.load() };
						if (iplBinauralEffectCreate(g_context, &audio, &settings, &effect) != IPL_STATUS_SUCCESS) {
							effect = nullptr;
						}
						hrtf->users.fetch_sub(1);
						effectRate = rate;
						effectFrames = frames;
					}
					current = hrtf;
					left.assign(frames, 0.0f);
					right.assign(frames, 0.0f);
					mixed.assign(frames, 0.0f);
					working = effect != nullptr;
				}
			}
			{
				std::scoped_lock guard(g_rateLock);
				++g_rates[std::format("{}->{}{}", fileRate, in ? in->nSamplesPerSec : 0, working ? "" : " (passed through)")];
			}
			const auto n = g_locks.fetch_add(1) + 1;
			if (!working) {
				g_badLocks.fetch_add(1);
			}
			if (n <= 3 || !working) {
				logger::info("Voice effect: in {} ch {} Hz {} bit, out {} ch, {} frames: {}", in ? in->nChannels : 0, in ? in->nSamplesPerSec : 0, in ? in->wBitsPerSample : 0,
					out ? out->nChannels : 0, a_inCount && a_in ? a_in->maxFrames : 0, working ? "binaural ready" : "passed through");
			}
			wasOn = false;
			wasAround = false;
			return S_OK;
		}
		virtual void __stdcall UnlockForProcess() {}
		virtual void __stdcall Process(std::uint32_t a_inCount, const ProcessBuffer* a_in, std::uint32_t a_outCount, ProcessBuffer* a_out, BOOL a_enabled)
		{
			const Timer timer;
			if (!a_inCount || !a_in || !a_outCount || !a_out || !a_out->buffer) {
				return;
			}
			const std::uint32_t n = a_in->frames;
			a_out->frames = n;
			auto* const       dst = static_cast<float*>(a_out->buffer);
			const auto* const src = static_cast<const float*>(a_in->buffer);
			const Direction   d = slots[slot.load(std::memory_order_acquire)];
			const bool        run = working && a_enabled && d.on && n == frames;
			const bool        silentIn = a_in->flags == kSilent || !src;

			const float target = PlainGain();
			const float from = quiet ? target : plainGain;
			plainGain = target;
			quiet = silentIn;
			const auto gainAt = [&](std::uint32_t a_frame) { return from + (target - from) * static_cast<float>(a_frame + 1) / static_cast<float>(n); };
			if (d.surround) {
				if (wasOn && effect) {
					iplBinauralEffectReset(effect);
				}
				wasOn = false;
				ProcessSurround(d, src, dst, n, silentIn, from, target, a_out->flags);
				return;
			}
			LeaveSurround();
			if (!run) {
				if (wasOn && effect) {
					iplBinauralEffectReset(effect);
				}
				wasOn = false;
				if (silentIn) {
					a_out->flags = kSilent;
					return;
				}
				for (std::uint32_t i = 0; i < n; ++i) {
					const float gain = gainAt(i);
					dst[i * layout.out + layout.left] = 0.0f;
					dst[i * layout.out + layout.right] = 0.0f;
					for (std::uint32_t c = 0; c < layout.in; ++c) {
						dst[i * layout.out + layout.plain + c] = src[i * layout.in + c] * gain;
					}
				}
				a_out->flags = kValid;
				if (const float top = Peak(src, static_cast<std::size_t>(n) * layout.in); std::isfinite(top)) {
					Raise(peak, top * (std::max)(from, target));
				} else {
					broken.fetch_add(1, std::memory_order_relaxed);
					g_brokenInput.fetch_add(1, std::memory_order_relaxed);
				}
				g_plainNow.fetch_add(1, std::memory_order_relaxed);
				g_passFrames.fetch_add(n, std::memory_order_relaxed);
				return;
			}

			if (silentIn && !tail) {
				wasOn = true;
				a_out->flags = kSilent;
				return;
			}
			if (silentIn) {
				zero.assign(n, 0.0f);
			}
			if (!silentIn && !std::isfinite(Peak(src, static_cast<std::size_t>(n) * layout.in))) {
				broken.fetch_add(1, std::memory_order_relaxed);
				g_brokenInput.fetch_add(1, std::memory_order_relaxed);
			}
			float* inData[1]{ silentIn ? zero.data() : const_cast<float*>(src) };
			if (!silentIn && layout.in == 2) {
				for (std::uint32_t i = 0; i < n; ++i) {
					mixed[i] = src[i * 2] + src[i * 2 + 1];
				}
				inData[0] = mixed.data();
			}
			float*         outData[2]{ left.data(), right.data() };
			IPLAudioBuffer inBuf{ 1, static_cast<IPLint32>(n), inData };
			IPLAudioBuffer outBuf{ 2, static_cast<IPLint32>(n), outData };
			IPLBinauralEffectParams params{};
			params.direction = { d.x, d.y, d.z };
			params.interpolation = IPL_HRTFINTERPOLATION_BILINEAR;
			params.spatialBlend = 1.0f;
			params.peakDelays = nullptr;
			current->users.fetch_add(1);
			params.hrtf = current->handle.load();
			tail = iplBinauralEffectApply(effect, &params, &inBuf, &outBuf) == IPL_AUDIOEFFECTSTATE_TAILREMAINING;
			current->users.fetch_sub(1);
			const float topLeft = Peak(left.data(), n), topRight = Peak(right.data(), n);
			if (std::isfinite(topLeft) && std::isfinite(topRight)) {
				Raise(peak, (std::max)(topLeft, topRight));
			} else {
				broken.fetch_add(1, std::memory_order_relaxed);
				g_brokenHrtf.fetch_add(1, std::memory_order_relaxed);
			}
			for (std::uint32_t i = 0; i < n; ++i) {
				dst[i * layout.out + layout.left] = left[i];
				dst[i * layout.out + layout.right] = right[i];
				const float gain = gainAt(i);
				for (std::uint32_t c = 0; c < layout.in; ++c) {
					dst[i * layout.out + layout.plain + c] = silentIn ? 0.0f : src[i * layout.in + c] * gain;
				}
			}
			wasOn = true;
			a_out->flags = kValid;
			if (!silentIn) {
				g_positionedNow.fetch_add(1, std::memory_order_relaxed);
			}
			g_binauralFrames.fetch_add(n, std::memory_order_relaxed);
		}
		virtual std::uint32_t __stdcall CalcInputFrames(std::uint32_t a_frames) { return a_frames; }
		virtual std::uint32_t __stdcall CalcOutputFrames(std::uint32_t a_frames) { return a_frames; }

		void Set(bool a_on, float a_x, float a_y, float a_z)
		{
			const int  last = slot.load(std::memory_order_relaxed);
			const int  next = 1 - last;
			const bool valid = a_x * a_x + a_y * a_y + a_z * a_z > 0.5f;
			slots[next] = valid ? Direction{ a_x, a_y, a_z, a_on } : Direction{ slots[last].x, slots[last].y, slots[last].z, a_on };
			slot.store(next, std::memory_order_release);
		}

		bool SetSurround(const float* a_matrix)
		{
			if (!working || !current) {
				return false;
			}
			for (std::uint32_t i = 0; i < kMixChannels * layout.in; ++i) {
				if (!std::isfinite(a_matrix[i])) {
					return false;
				}
			}
			if (!around.load()) {
				current->users.fetch_add(1);
				const auto made = CreateSurround(current->handle.load(), effectRate, effectFrames);
				current->users.fetch_sub(1);
				if (!made) {
					return false;
				}
				aroundRate = effectRate;
				aroundFrames = effectFrames;
				bed.assign(static_cast<std::size_t>(kMixChannels) * effectFrames, 0.0f);
				around = made;
			}
			const int next = 1 - slot.load(std::memory_order_relaxed);
			Direction d{ 0.0f, 0.0f, -1.0f, false, true };
			for (std::uint32_t c = 0; c < kMixChannels; ++c) {
				for (std::uint32_t s = 0; s < layout.in; ++s) {
					d.levels[c * 2 + s] = a_matrix[c * layout.in + s];
				}
			}
			slots[next] = d;
			slot.store(next, std::memory_order_release);
			return true;
		}

		Level Take() { return { peak.exchange(0.0f, std::memory_order_relaxed), broken.exchange(0, std::memory_order_relaxed) }; }

	private:
		~Effect()
		{
			if (effect) {
				iplBinauralEffectRelease(&effect);
			}
			if (auto old = around.exchange(nullptr)) {
				iplVirtualSurroundEffectRelease(&old);
			}
		}

		using Speakers = std::array<std::array<float, 2>, 5>;
		static constexpr double kTrustSeconds = 0.05, kFollowSeconds = 2.0;

		void LeaveSurround()
		{
			if (const auto now = around.load(); wasAround && now) {
				iplVirtualSurroundEffectReset(now);
			}
			wasAround = false;
		}

		float SurroundLevel(const Speakers& a_speakers) const
		{
			const std::uint32_t                 in = layout.in;
			std::array<std::array<double, 2>, 2> alike{ { { 1.0, 0.0 }, { 0.0, 1.0 } } };
			if (in == 2 && alikeLeft + alikeRight > 0.0) {
				alike = { { { alikeLeft, alikeBoth }, { alikeBoth, alikeRight } } };
			}
			double plainPower = 0.0, surroundPower = 0.0;
			for (std::uint32_t s = 0; s < in; ++s) {
				for (std::uint32_t t = 0; t < in; ++t) {
					for (std::size_t ear = 0; ear < 2; ++ear) {
						double one = 0.0, two = 0.0;
						for (std::size_t k = 0; k < kSpeakers.size(); ++k) {
							one += static_cast<double>(a_speakers[k][s]) * kSpeakerFold[k][ear];
							two += static_cast<double>(a_speakers[k][t]) * kSpeakerFold[k][ear];
						}
						plainPower += alike[s][t] * one * two;
					}
					for (std::size_t i = 0; i < kSpeakers.size(); ++i) {
						for (std::size_t j = 0; j < kSpeakers.size(); ++j) {
							surroundPower += alike[s][t] * a_speakers[i][s] * a_speakers[j][t] * current->cross[i][j].load(std::memory_order_relaxed);
						}
					}
				}
			}
			const double level = plainPower > 0.0 && surroundPower > plainPower * 1e-6 ? std::sqrt(plainPower / surroundPower) : 0.0;
			return static_cast<float>(level / kFoldFront);
		}

		void ProcessSurround(const Direction& a_d, const float* a_src, float* a_dst, std::uint32_t a_frames, bool a_silent, float a_from, float a_to, std::uint32_t& a_flags)
		{
			const std::uint32_t in = layout.in;
			const auto&         settings = Settings::GetSingleton();
			const auto          now = around.load(std::memory_order_acquire);
			const bool          run = now && working && a_frames == aroundFrames && settings.enabled && settings.virtualSurround;
			Speakers            speakers{};
			for (std::size_t k = 0; k < kSpeakers.size(); ++k) {
				for (std::uint32_t s = 0; s < in; ++s) {
					speakers[k][s] = a_d.levels[kSpeakers[k] * 2 + s] + (kSpeakers[k] == kCentre ? a_d.levels[kLfe * 2 + s] * kLfeIntoCentre : 0.0f);
				}
			}
			if (!run) {
				LeaveSurround();
			}
			if (a_silent && !(run && wasAround && aroundTail)) {
				a_flags = kSilent;
				return;
			}
			const float top = a_silent ? 0.0f : Peak(a_src, static_cast<std::size_t>(a_frames) * in);
			if (!std::isfinite(top)) {
				broken.fetch_add(1, std::memory_order_relaxed);
				g_brokenInput.fetch_add(1, std::memory_order_relaxed);
			}
			const float step = 1.0f / static_cast<float>(a_frames);
			for (std::uint32_t i = 0; i < a_frames; ++i) {
				const float gain = a_from + (a_to - a_from) * static_cast<float>(i + 1) * step;
				for (std::uint32_t s = 0; s < in; ++s) {
					a_dst[i * layout.out + layout.plain + s] = a_silent ? 0.0f : a_src[i * in + s] * gain;
				}
			}
			std::array<std::array<float, 2>, 2> fold{};
			for (std::size_t k = 0; k < kSpeakers.size(); ++k) {
				for (std::uint32_t s = 0; s < in; ++s) {
					fold[0][s] += speakers[k][s] * kSpeakerFold[k][0] / kFoldFront;
					fold[1][s] += speakers[k][s] * kSpeakerFold[k][1] / kFoldFront;
				}
			}
			if (!run) {
				for (std::uint32_t i = 0; i < a_frames; ++i) {
					const float* const plain = a_dst + i * layout.out + layout.plain;
					const float        l = plain[0] * fold[0][0] + (in == 2 ? plain[1] * fold[0][1] : 0.0f);
					const float        r = plain[0] * fold[1][0] + (in == 2 ? plain[1] * fold[1][1] : 0.0f);
					a_dst[i * layout.out + layout.left] = l;
					a_dst[i * layout.out + layout.right] = r;
				}
				if (std::isfinite(top)) {
					Raise(peak, top * (std::max)(a_from, a_to));
				}
				a_flags = kValid;
				g_plainNow.fetch_add(1, std::memory_order_relaxed);
				g_passFrames.fetch_add(a_frames, std::memory_order_relaxed);
				return;
			}
			if (!wasAround) {
				alikeLeft = alikeRight = alikeBoth = 0.0;
				plainEnergy = surroundEnergy = heardSeconds = 0.0;
			}
			if (in == 2 && !a_silent && std::isfinite(top)) {
				const double keep = std::exp(-static_cast<double>(a_frames) / aroundRate);
				alikeLeft *= keep, alikeRight *= keep, alikeBoth *= keep;
				for (std::uint32_t i = 0; i < a_frames; ++i) {
					const double l = a_src[i * 2], r = a_src[i * 2 + 1];
					alikeLeft += l * l, alikeRight += r * r, alikeBoth += l * r;
				}
			}
			const double share = heardSeconds > 0.0 ? kTrustSeconds / heardSeconds : 0.0;
			const float  correction = plainEnergy > 0.0 && surroundEnergy > 0.0 ?
			                              static_cast<float>(std::clamp(std::sqrt(plainEnergy * (1.0 + share) / (surroundEnergy + share * plainEnergy)), 0.5, 2.0)) :
			                              1.0f;
			const float level = SurroundLevel(speakers) * correction;
			for (auto& speaker : speakers) {
				for (auto& value : speaker) {
					value *= level;
				}
			}
			if (!wasAround) {
				iplVirtualSurroundEffectReset(now);
				last = speakers;
			}
			std::array<float*, kMixChannels> inData;
			for (std::uint32_t c = 0; c < kMixChannels; ++c) {
				inData[c] = bed.data() + static_cast<std::size_t>(c) * a_frames;
			}
			for (std::size_t k = 0; k < kSpeakers.size(); ++k) {
				float* const channel = inData[kSpeakers[k]];
				for (std::uint32_t i = 0; i < a_frames; ++i) {
					const float at = static_cast<float>(i + 1) * step;
					float       sum = 0.0f;
					for (std::uint32_t s = 0; s < in && !a_silent; ++s) {
						sum += a_src[i * in + s] * (last[k][s] + (speakers[k][s] - last[k][s]) * at);
					}
					channel[i] = sum;
				}
			}
			last = speakers;
			float*                         outData[2]{ left.data(), right.data() };
			IPLAudioBuffer                 inBuf{ kMixChannels, static_cast<IPLint32>(a_frames), inData.data() }, outBuf{ 2, static_cast<IPLint32>(a_frames), outData };
			IPLVirtualSurroundEffectParams params{};
			current->users.fetch_add(1);
			params.hrtf = current->handle.load();
			aroundTail = iplVirtualSurroundEffectApply(now, &params, &inBuf, &outBuf) == IPL_AUDIOEFFECTSTATE_TAILREMAINING;
			current->users.fetch_sub(1);
			wasAround = true;
			double heard = 0.0, plainNow = 0.0;
			for (std::uint32_t i = 0; i < a_frames; ++i) {
				a_dst[i * layout.out + layout.left] = left[i];
				a_dst[i * layout.out + layout.right] = right[i];
				heard += static_cast<double>(left[i]) * left[i] + static_cast<double>(right[i]) * right[i];
				for (std::uint32_t ear = 0; ear < 2 && !a_silent; ++ear) {
					const float value = a_src[i * in] * fold[ear][0] + (in == 2 ? a_src[i * 2 + 1] * fold[ear][1] : 0.0f);
					plainNow += static_cast<double>(value) * value;
				}
			}
			const double volume = current->volume.load(std::memory_order_relaxed);
			if (volume > 1e-6 && std::isfinite(heard) && std::isfinite(plainNow)) {
				const double seconds = static_cast<double>(a_frames) / aroundRate, keep = std::exp(-seconds / kFollowSeconds);
				plainEnergy = plainEnergy * keep + plainNow;
				surroundEnergy = surroundEnergy * keep + heard / (static_cast<double>(correction) * correction * volume * volume);
				heardSeconds = heardSeconds * keep + (a_silent ? 0.0 : seconds);
			}
			const float topLeft = Peak(left.data(), a_frames), topRight = Peak(right.data(), a_frames);
			if (std::isfinite(topLeft) && std::isfinite(topRight)) {
				Raise(peak, (std::max)(topLeft, topRight));
			} else {
				broken.fetch_add(1, std::memory_order_relaxed);
				g_brokenHrtf.fetch_add(1, std::memory_order_relaxed);
			}
			a_flags = kValid;
			if (!a_silent) {
				g_plainNow.fetch_add(1, std::memory_order_relaxed);
			}
			g_surroundFrames.fetch_add(a_frames, std::memory_order_relaxed);
		}

		std::atomic<ULONG> refs{ 1 };
		bool               working{ false };
		bool               wasOn{ false };
		bool               tail{ false };
		float              plainGain{ 1.0f };
		bool               quiet{ true };
		std::uint32_t      frames{ 0 };
		std::uint32_t      effectRate{ 0 }, effectFrames{ 0 };
		IPLBinauralEffect  effect{ nullptr };
		Hrtf*              current{ nullptr };
		std::vector<float> left, right, zero, mixed;
		std::atomic<IPLVirtualSurroundEffect> around{ nullptr };
		std::uint32_t      aroundRate{ 0 }, aroundFrames{ 0 };
		bool               wasAround{ false }, aroundTail{ false };
		std::vector<float> bed;
		Speakers           last{};
		double             alikeLeft{ 0.0 }, alikeRight{ 0.0 }, alikeBoth{ 0.0 };
		double             plainEnergy{ 0.0 }, surroundEnergy{ 0.0 }, heardSeconds{ 0.0 };
		Direction          slots[2]{ { 0.0f, 0.0f, -1.0f, false }, { 0.0f, 0.0f, -1.0f, false } };
		std::atomic<int>   slot{ 0 };
		std::atomic<float> peak{ 0.0f };
		std::atomic<std::uint32_t> broken{ 0 };
	};

	class Fold final
	{
	public:
		Fold(float a_level, bool a_fold) :
			level(a_level), fold(a_fold) {}
		virtual HRESULT __stdcall QueryInterface(REFIID a_iid, void** a_out)
		{
			if (!a_out) {
				return E_POINTER;
			}
			if (std::memcmp(&a_iid, &__uuidof(::IUnknown), sizeof(GUID)) == 0 || std::memcmp(&a_iid, &kIXAPO, sizeof(GUID)) == 0) {
				*a_out = this;
				AddRef();
				return S_OK;
			}
			*a_out = nullptr;
			return E_NOINTERFACE;
		}
		virtual ULONG __stdcall AddRef() { return ++refs; }
		virtual ULONG __stdcall Release()
		{
			const auto left = --refs;
			if (left == 0) {
				delete this;
			}
			return left;
		}
		virtual HRESULT __stdcall GetRegistrationProperties(Registration** a_out)
		{
			if (!a_out) {
				return E_POINTER;
			}
			auto* r = static_cast<Registration*>(CoTaskMemAlloc(sizeof(Registration)));
			if (!r) {
				return E_OUTOFMEMORY;
			}
			*r = Registration{};
			r->clsid = kFoldClsid;
			wcscpy_s(r->name, L"BinauralX stereo fold");
			r->major = 1;
			r->flags = kFlags | 0x1 | 0x10;
			r->minIn = r->maxIn = r->minOut = r->maxOut = 1;
			*a_out = r;
			return S_OK;
		}
		virtual HRESULT __stdcall IsInputFormatSupported(const WAVEFORMATEX*, const WAVEFORMATEX* a_requested, WAVEFORMATEX** a_supported)
		{
			if (a_supported) {
				*a_supported = nullptr;
			}
			return a_requested ? S_OK : E_POINTER;
		}
		virtual HRESULT __stdcall IsOutputFormatSupported(const WAVEFORMATEX*, const WAVEFORMATEX* a_requested, WAVEFORMATEX** a_supported)
		{
			if (a_supported) {
				*a_supported = nullptr;
			}
			return a_requested ? S_OK : E_POINTER;
		}
		virtual HRESULT __stdcall Initialize(const void*, std::uint32_t) { return S_OK; }
		virtual void __stdcall Reset() {}
		virtual HRESULT __stdcall LockForProcess(std::uint32_t a_inCount, const LockBuffer* a_in, std::uint32_t, const LockBuffer*)
		{
			const WAVEFORMATEX* in = a_inCount && a_in ? a_in->format : nullptr;
			channels = in ? in->nChannels : 0;
			working = channels == kMixChannels && in->wBitsPerSample == 32;
			rate = in ? in->nSamplesPerSec : 0;
			logger::info("{}: {} ch, {} bit: {}", fold ? "Stereo fold" : "Output check", channels, in ? in->wBitsPerSample : 0, working ? "ready" : "passed through");
			return S_OK;
		}
		virtual void __stdcall UnlockForProcess() {}
		virtual void __stdcall Process(std::uint32_t a_inCount, const ProcessBuffer* a_in, std::uint32_t a_outCount, ProcessBuffer* a_out, BOOL a_enabled)
		{
			const Timer timer;
			if (!a_inCount || !a_in || !a_outCount || !a_out) {
				return;
			}
			const std::uint32_t n = a_in->frames;
			CheckTime(n);
			Raise(g_positionedMost, g_positionedNow.exchange(0, std::memory_order_relaxed));
			Raise(g_plainMost, g_plainNow.exchange(0, std::memory_order_relaxed));
			const bool summary = working && Settings::GetSingleton().log;
			if (summary) {
				g_mixFrames.fetch_add(n, std::memory_order_relaxed);
			}
			const auto* const   src = static_cast<const float*>(a_in->buffer);
			auto* const         dst = static_cast<float*>(a_out->buffer);
			a_out->frames = n;
			a_out->flags = a_in->flags;
			if (a_in->flags == kSilent || !src || !dst) {
				return;
			}
			const bool folding = fold && a_enabled && Settings::GetSingleton().enabled.load(std::memory_order_relaxed);
			if (!working || !folding) {
				if (working && (!fold || summary)) {
					Meter meter;
					for (std::uint32_t i = 0; i < n; ++i) {
						const auto [l, r] = Mix(src + i * kMixChannels);
						meter.Add(l, r);
					}
					if (!fold) {
						meter.Report();
					}
					if (summary) {
						meter.Summarize();
					}
				}
				if (dst != src) {
					std::memcpy(dst, src, sizeof(float) * n * channels);
				}
				return;
			}
			Meter meter;
			for (std::uint32_t i = 0; i < n; ++i) {
				float* const d = dst + i * kMixChannels;
				const auto [l, r] = Mix(src + i * kMixChannels);
				meter.Add(l, r);
				d[0] = l * level;
				d[1] = r * level;
				d[2] = d[3] = d[4] = d[5] = 0.0f;
			}
			meter.Report();
			if (summary) {
				meter.Summarize();
			}
		}
		virtual std::uint32_t __stdcall CalcInputFrames(std::uint32_t a_frames) { return a_frames; }
		virtual std::uint32_t __stdcall CalcOutputFrames(std::uint32_t a_frames) { return a_frames; }

	private:
		struct Meter
		{
			float         peak{ 0.0f };
			std::uint32_t loud{ 0 }, broken{ 0 };
			float         peakLeft{ 0.0f }, peakRight{ 0.0f }, powerLeft{ 0.0f }, powerRight{ 0.0f };

			void Add(float a_left, float a_right)
			{
				const float top = (std::max)(std::fabs(a_left), std::fabs(a_right));
				if (!std::isfinite(a_left) || !std::isfinite(a_right)) {
					++broken;
					return;
				}
				if (top > 1.0f) {
					++loud;
					peak = (std::max)(peak, top);
				}
				peakLeft = (std::max)(peakLeft, std::fabs(a_left));
				peakRight = (std::max)(peakRight, std::fabs(a_right));
				powerLeft += a_left * a_left;
				powerRight += a_right * a_right;
			}

			void Summarize() const
			{
				Raise(g_mixPeakLeft, peakLeft);
				Raise(g_mixPeakRight, peakRight);
				g_mixPowerLeft.fetch_add(powerLeft, std::memory_order_relaxed);
				g_mixPowerRight.fetch_add(powerRight, std::memory_order_relaxed);
			}

			void Report() const
			{
				if (broken) {
					g_brokenOutput.fetch_add(broken, std::memory_order_relaxed);
				}
				if (loud) {
					g_loudSamples.fetch_add(loud, std::memory_order_relaxed);
					Raise(g_peak, peak);
				}
			}
		};

		static std::pair<float, float> Mix(const float* a_frame)
		{
			const float both = kFoldCentre * a_frame[2] + kFoldLfe * a_frame[3];
			return { kFoldFront * a_frame[0] + both + kFoldRearSame * a_frame[4] + kFoldRearOther * a_frame[5],
				kFoldFront * a_frame[1] + both + kFoldRearSame * a_frame[5] + kFoldRearOther * a_frame[4] };
		}

		void CheckTime(std::uint32_t a_frames) const
		{
			if (!rate) {
				return;
			}
			const float spent = static_cast<float>(static_cast<double>(g_passTicks.exchange(0, std::memory_order_relaxed)) * 1000.0 / TicksPerSecond());
			const float length = static_cast<float>(a_frames) * 1000.0f / static_cast<float>(rate);
			g_passMs.store(length, std::memory_order_relaxed);
			Raise(g_slowestMs, spent);
			if (spent > length * 0.5f) {
				g_slowPasses.fetch_add(1, std::memory_order_relaxed);
			}
		}

		~Fold() = default;

		std::atomic<ULONG> refs{ 1 };
		bool               working{ false };
		std::uint32_t      channels{ 0 }, rate{ 0 };
		const float        level;
		const bool         fold;
	};

	bool Initialize(const std::filesystem::path& a_phonon)
	{
		if (!LoadLibraryExW(a_phonon.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH)) {
			logger::error("Steam Audio not loaded from {} (error {})", a_phonon.string(), GetLastError());
			return false;
		}
		g_folder = a_phonon.parent_path();
		IPLContextSettings settings{};
		settings.version = STEAMAUDIO_VERSION;
		const auto err = iplContextCreate(&settings, &g_context);
		if (err != IPL_STATUS_SUCCESS) {
			logger::error("Steam Audio context not created ({})", static_cast<int>(err));
			g_context = nullptr;
			return false;
		}
		logger::info("Steam Audio {}.{}.{} loaded", STEAMAUDIO_VERSION_MAJOR, STEAMAUDIO_VERSION_MINOR, STEAMAUDIO_VERSION_PATCH);
		return true;
	}

	Effect*     Create(const Layout& a_layout) { return g_context ? new Effect(a_layout) : nullptr; }
	const Layout& LayoutOf(const Effect* a_effect) { return a_effect->layout; }
	void SetFileRate(Effect* a_effect, std::uint32_t a_rate)
	{
		if (a_effect) {
			a_effect->fileRate = a_rate;
		}
	}

	std::string TakeRates()
	{
		std::scoped_lock guard(g_rateLock);
		std::string      text;
		for (const auto& [key, count] : g_rates) {
			text += std::format("{}{} x{}", text.empty() ? "" : ", ", key, count);
		}
		g_rates.clear();
		return text.empty() ? "none" : text;
	}

	::IUnknown* AsUnknown(Effect* a_effect) { return reinterpret_cast<::IUnknown*>(a_effect); }
	void        SetDirection(Effect* a_effect, bool a_on, float a_x, float a_y, float a_z)
	{
		if (a_effect) {
			a_effect->Set(a_on, a_x, a_y, a_z);
		}
	}
	bool SetSurround(Effect* a_effect, const float* a_matrix) { return a_effect && a_effect->SetSurround(a_matrix); }
	void Release(Effect* a_effect)
	{
		if (a_effect) {
			a_effect->Release();
		}
	}

	::IUnknown* CreateOutput(std::uint32_t a_deviceChannels)
	{
		constexpr std::array<float, 6> kFrontShare{ 1.0f, 1.0f, 1.0f, 0.3240f, 0.5581f, 0.9615f };
		return reinterpret_cast<::IUnknown*>(new Fold(a_deviceChannels < kFrontShare.size() ? 1.0f / kFrontShare[a_deviceChannels] : 1.0f, a_deviceChannels > 2));
	}

	Counters TakeCounters()
	{
		return { g_binauralFrames.exchange(0), g_passFrames.exchange(0), g_surroundFrames.exchange(0), g_locks.load(), g_badLocks.load(), static_cast<double>(g_ticks.exchange(0)) * 1000.0 / TicksPerSecond() };
	}

	Mix TakeMix()
	{
		const auto frames = static_cast<double>((std::max)(g_mixFrames.exchange(0), std::uint64_t{ 1 }));
		return { g_mixPeakLeft.exchange(0.0f), g_mixPeakRight.exchange(0.0f), static_cast<float>(std::sqrt(g_mixPowerLeft.exchange(0.0) / frames)), static_cast<float>(std::sqrt(g_mixPowerRight.exchange(0.0) / frames)),
			g_positionedMost.exchange(0), g_plainMost.exchange(0) };
	}

	Level TakeLevel(Effect* a_effect) { return a_effect ? a_effect->Take() : Level{}; }

	Problems TakeProblems()
	{
		return { g_brokenInput.exchange(0), g_brokenHrtf.exchange(0), g_brokenOutput.exchange(0), g_loudSamples.exchange(0), g_slowPasses.exchange(0), g_peak.exchange(0.0f), g_slowestMs.exchange(0.0f), g_passMs.load() };
	}

	void RebuildHrtfs()
	{
		std::scoped_lock guard(g_library.lock);
		g_library.rebuild = true;
		WakeBuilder();
	}

	bool HrtfFailed() { return g_hrtfFailed; }

	std::vector<std::string> CustomHrtfs()
	{
		std::vector<std::string> files;
		std::error_code          error;
		for (std::filesystem::directory_iterator it(g_folder, error), end; !error && it != end; it.increment(error)) {
			const auto name = it->path().filename().u8string();
			std::string file(name.begin(), name.end());
			if (!it->is_directory(error) && _wcsicmp(it->path().extension().c_str(), L".sofa") == 0 && std::ranges::none_of(kSofaFiles, [&](const char* a_own) { return _stricmp(a_own, file.c_str()) == 0; })) {
				files.push_back(std::move(file));
			}
		}
		std::ranges::sort(files);
		return files;
	}
}
