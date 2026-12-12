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
		constexpr std::uint32_t kOut = 3;
		constexpr GUID          kIXAPO{ 0xA90BC001, 0xE897, 0xE897, { 0x55, 0xE4, 0x9E, 0x47, 0x00, 0x00, 0x00, 0x00 } };
		constexpr GUID          kClsid{ 0x3f8c2d61, 0x4b7a, 0x4e19, { 0x8d, 0x52, 0x71, 0xa9, 0x0e, 0x3b, 0xc4, 0x27 } };

		IPLContext g_context{ nullptr };

		struct Hrtf
		{
			std::uint32_t              rate, frames;
			std::atomic<IPLHRTF>       handle;
			std::atomic<std::uint32_t> users{ 0 };
		};

		struct Library
		{
			std::mutex                               lock;
			std::condition_variable                  wake;
			std::unordered_map<std::uint64_t, Hrtf*> hrtfs;
			bool                                     rebuild{ false };
		};
		Library& g_library = *new Library();

		std::atomic<std::uint64_t> g_binauralFrames{ 0 }, g_passFrames{ 0 }, g_locks{ 0 }, g_badLocks{ 0 }, g_ticks{ 0 };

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
				g_ticks.fetch_add(static_cast<std::uint64_t>(end.QuadPart - start.QuadPart), std::memory_order_relaxed);
			}
		};

		IPLHRTF BuildHrtf(std::uint32_t a_rate, std::uint32_t a_frames)
		{
			IPLAudioSettings audio{ static_cast<IPLint32>(a_rate), static_cast<IPLint32>(a_frames) };
			IPLHRTFSettings  settings{};
			settings.type = IPL_HRTFTYPE_DEFAULT;
			settings.volume = Settings::GetSingleton().hrtfVolume;
			settings.normType = Settings::GetSingleton().rmsNormalization ? IPL_HRTFNORMTYPE_RMS : IPL_HRTFNORMTYPE_NONE;
			IPLHRTF    hrtf{ nullptr };
			const auto err = iplHRTFCreate(g_context, &audio, &settings, &hrtf);
			if (err != IPL_STATUS_SUCCESS) {
				logger::error("HRTF for {} Hz, {} frames: iplHRTFCreate failed ({})", a_rate, a_frames, static_cast<int>(err));
				return nullptr;
			}
			return hrtf;
		}

		Hrtf* HrtfFor(std::uint32_t a_rate, std::uint32_t a_frames)
		{
			const std::uint64_t key = (std::uint64_t(a_rate) << 32) | a_frames;
			std::scoped_lock    guard(g_library.lock);
			if (const auto it = g_library.hrtfs.find(key); it != g_library.hrtfs.end()) {
				return it->second;
			}
			const auto handle = BuildHrtf(a_rate, a_frames);
			auto*      hrtf = handle ? new Hrtf{ a_rate, a_frames, handle } : nullptr;
			if (hrtf) {
				logger::info("HRTF ready for {} Hz, {} frames", a_rate, a_frames);
			}
			g_library.hrtfs.emplace(key, hrtf);
			return hrtf;
		}

		void RebuildLoop()
		{
			for (;;) {
				std::vector<Hrtf*> hrtfs;
				{
					std::unique_lock guard(g_library.lock);
					g_library.wake.wait(guard, [] { return g_library.rebuild; });
					g_library.rebuild = false;
					for (const auto& [key, hrtf] : g_library.hrtfs) {
						if (hrtf) {
							hrtfs.push_back(hrtf);
						}
					}
				}
				for (auto* const hrtf : hrtfs) {
					const auto next = BuildHrtf(hrtf->rate, hrtf->frames);
					if (!next) {
						continue;
					}
					auto previous = hrtf->handle.exchange(next);
					while (hrtf->users.load() != 0) {
						std::this_thread::sleep_for(1ms);
					}
					iplHRTFRelease(&previous);
				}
				std::this_thread::sleep_for(30ms);
			}
		}

		struct Direction
		{
			float    x, y, z;
			bool     on;
			Distance distance{};
		};
	}

	class Effect final
	{
	public:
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
			distanceOn = false;
		}
		virtual HRESULT __stdcall LockForProcess(std::uint32_t a_inCount, const LockBuffer* a_in, std::uint32_t a_outCount, const LockBuffer* a_out)
		{
			const WAVEFORMATEX* in = a_inCount && a_in ? a_in->format : nullptr;
			const WAVEFORMATEX* out = a_outCount && a_out ? a_out->format : nullptr;
			working = false;
			if (in && out && in->nChannels == 1 && out->nChannels == kOut && in->wBitsPerSample == 32 && out->wBitsPerSample == 32 && in->nSamplesPerSec > 0 &&
				in->nSamplesPerSec == out->nSamplesPerSec && a_in->maxFrames > 0) {
				const auto rate = in->nSamplesPerSec;
				frames = a_in->maxFrames;
				if (auto* const hrtf = HrtfFor(rate, frames)) {
					if (effect && (rate != effectRate || frames != effectFrames)) {
						iplBinauralEffectRelease(&effect);
					}
					if (direct && (rate != directRate || frames != directFrames)) {
						iplDirectEffectRelease(&direct);
					}
					if (!direct) {
						IPLAudioSettings        audio{ static_cast<IPLint32>(rate), static_cast<IPLint32>(frames) };
						IPLDirectEffectSettings settings{ 1 };
						if (iplDirectEffectCreate(g_context, &audio, &settings, &direct) != IPL_STATUS_SUCCESS) {
							direct = nullptr;
						}
						directRate = rate;
						directFrames = frames;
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
					distant.assign(frames, 0.0f);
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
			distanceOn = false;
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

			if (!run) {
				if (wasOn && effect) {
					iplBinauralEffectReset(effect);
				}
				wasOn = false;
				distanceOn = false;
				if (silentIn) {
					a_out->flags = kSilent;
					return;
				}
				for (std::uint32_t i = 0; i < n; ++i) {
					dst[i * kOut + 0] = 0.0f;
					dst[i * kOut + 1] = 0.0f;
					dst[i * kOut + 2] = src[i];
				}
				a_out->flags = kValid;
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
			float*         inData[1]{ silentIn ? zero.data() : const_cast<float*>(src) };
			float*         outData[2]{ left.data(), right.data() };
			IPLAudioBuffer inBuf{ 1, static_cast<IPLint32>(n), inData };
			IPLAudioBuffer outBuf{ 2, static_cast<IPLint32>(n), outData };
			if (d.distance.on && direct) {
				if (!distanceOn) {
					iplDirectEffectReset(direct);
				}
				float*                distantData[1]{ distant.data() };
				IPLAudioBuffer        distantBuf{ 1, static_cast<IPLint32>(n), distantData };
				IPLDirectEffectParams distance{};
				distance.flags = IPL_DIRECTEFFECTFLAGS_APPLYDISTANCEATTENUATION;
				distance.distanceAttenuation = d.distance.gain;
				iplDirectEffectApply(direct, &distance, &inBuf, &distantBuf);
				inData[0] = distant.data();
				distanceOn = true;
			} else {
				distanceOn = false;
			}
			IPLBinauralEffectParams params{};
			params.direction = { d.x, d.y, d.z };
			params.interpolation = IPL_HRTFINTERPOLATION_BILINEAR;
			params.spatialBlend = 1.0f;
			params.peakDelays = nullptr;
			current->users.fetch_add(1);
			params.hrtf = current->handle.load();
			tail = iplBinauralEffectApply(effect, &params, &inBuf, &outBuf) == IPL_AUDIOEFFECTSTATE_TAILREMAINING;
			current->users.fetch_sub(1);
			for (std::uint32_t i = 0; i < n; ++i) {
				dst[i * kOut + 0] = left[i];
				dst[i * kOut + 1] = right[i];
				dst[i * kOut + 2] = silentIn ? 0.0f : src[i];
			}
			wasOn = true;
			a_out->flags = kValid;
			g_binauralFrames.fetch_add(n, std::memory_order_relaxed);
		}
		virtual std::uint32_t __stdcall CalcInputFrames(std::uint32_t a_frames) { return a_frames; }
		virtual std::uint32_t __stdcall CalcOutputFrames(std::uint32_t a_frames) { return a_frames; }

		void Set(bool a_on, float a_x, float a_y, float a_z, const Distance& a_distance)
		{
			const int next = 1 - slot.load(std::memory_order_relaxed);
			slots[next] = { a_x, a_y, a_z, a_on, a_distance };
			slot.store(next, std::memory_order_release);
		}

	private:
		~Effect()
		{
			if (effect) {
				iplBinauralEffectRelease(&effect);
			}
			if (direct) {
				iplDirectEffectRelease(&direct);
			}
		}

		std::atomic<ULONG> refs{ 1 };
		bool               working{ false };
		bool               wasOn{ false };
		bool               tail{ false };
		std::uint32_t      frames{ 0 };
		std::uint32_t      effectRate{ 0 }, effectFrames{ 0 };
		IPLBinauralEffect  effect{ nullptr };
		bool               distanceOn{ false };
		std::uint32_t      directRate{ 0 }, directFrames{ 0 };
		IPLDirectEffect    direct{ nullptr };
		Hrtf*              current{ nullptr };
		std::vector<float> left, right, zero, distant;
		Direction          slots[2]{ { 0.0f, 0.0f, -1.0f, false }, { 0.0f, 0.0f, -1.0f, false } };
		std::atomic<int>   slot{ 0 };
	};

	bool Initialize(const std::filesystem::path& a_phonon)
	{
		if (!LoadLibraryExW(a_phonon.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH)) {
			logger::error("Steam Audio not loaded from {} (error {})", a_phonon.string(), GetLastError());
			return false;
		}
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

	Effect*     Create() { return g_context ? new Effect() : nullptr; }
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
	void        SetDirection(Effect* a_effect, bool a_on, float a_x, float a_y, float a_z, const Distance& a_distance)
	{
		if (a_effect) {
			a_effect->Set(a_on, a_x, a_y, a_z, a_distance);
		}
	}
	void Release(Effect* a_effect)
	{
		if (a_effect) {
			a_effect->Release();
		}
	}

	Counters TakeCounters()
	{
		LARGE_INTEGER freq;
		::QueryPerformanceFrequency(&freq);
		return { g_binauralFrames.exchange(0), g_passFrames.exchange(0), g_locks.load(), g_badLocks.load(), static_cast<double>(g_ticks.exchange(0)) * 1000.0 / static_cast<double>(freq.QuadPart) };
	}

	void RebuildHrtfs()
	{
		static std::once_flag once;
		std::call_once(once, [] { std::thread(RebuildLoop).detach(); });
		{
			std::scoped_lock guard(g_library.lock);
			g_library.rebuild = true;
		}
		g_library.wake.notify_one();
	}
}
