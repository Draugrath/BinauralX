#include "PCH.h"
#include "Recorder.h"

namespace Recorder
{
	namespace
	{
#pragma pack(push, 1)
		struct WavHeader
		{
			char          riff[4]{ 'R', 'I', 'F', 'F' };
			std::uint32_t size{ 0 };
			char          wave[4]{ 'W', 'A', 'V', 'E' }, format[4]{ 'f', 'm', 't', ' ' };
			std::uint32_t formatSize{ 16 };
			std::uint16_t tag{ 3 }, channels{ 2 };
			std::uint32_t rate{ 0 }, bytesPerSecond{ 0 };
			std::uint16_t blockSize{ 8 }, bits{ 32 };
			char          data[4]{ 'd', 'a', 't', 'a' };
			std::uint32_t dataSize{ 0 };
		};
#pragma pack(pop)
		static_assert(sizeof(WavHeader) == 44);

		std::atomic<std::uint32_t> g_rate{ 0 }, g_frames{ 0 };
		std::atomic<State>         g_state{ State::kIdle };
		std::vector<float>&        g_samples = *new std::vector<float>();
		std::uint32_t              g_length{ 0 }, g_recordRate{ 0 };

		std::string FileName()
		{
			SYSTEMTIME t{};
			GetLocalTime(&t);
			return std::format("BinauralX-{:04}-{:02}-{:02}-{:02}{:02}{:02}.wav", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
		}

		bool Save(const std::filesystem::path& a_folder)
		{
			const auto  count = static_cast<std::size_t>(g_frames.load(std::memory_order_acquire)) * 2;
			float       peak = 0.0f;
			std::size_t broken = 0;
			for (std::size_t i = 0; i < count; ++i) {
				if (!std::isfinite(g_samples[i])) {
					g_samples[i] = 0.0f;
					++broken;
				}
				peak = (std::max)(peak, std::fabs(g_samples[i]));
			}
			WavHeader header;
			header.rate = g_recordRate;
			header.bytesPerSecond = g_recordRate * 8;
			header.dataSize = static_cast<std::uint32_t>(count * sizeof(float));
			header.size = header.dataSize + 36;
			const auto    name = FileName();
			std::ofstream file(a_folder / name, std::ios::binary | std::ios::trunc);
			file.write(reinterpret_cast<const char*>(&header), sizeof(header));
			file.write(reinterpret_cast<const char*>(g_samples.data()), static_cast<std::streamsize>(header.dataSize));
			file.close();
			if (!count || !file) {
				logger::error("Recording not saved: {}", count ? "the file could not be written" : "the game played no sound");
				return false;
			}
			logger::info("Recording saved: {} ({:.1f} s, loudest {:.1f} dB, {} broken samples)", name, static_cast<double>(count) / 2.0 / g_recordRate, 20.0f * std::log10((std::max)(peak, 1e-6f)), broken);
			return true;
		}
	}

	void SetRate(std::uint32_t a_rate) { g_rate.store(a_rate); }

	bool Available() { return g_rate.load() != 0; }

	State GetState() { return g_state.load(); }

	std::uint32_t SecondsLeft()
	{
		const auto done = g_frames.load(std::memory_order_relaxed);
		return g_recordRate && done < g_length ? (g_length - done + g_recordRate - 1) / g_recordRate : 0;
	}

	bool Start(const std::filesystem::path& a_folder)
	{
		const auto state = g_state.load();
		if (!Available() || state == State::kRecording || state == State::kSaving) {
			return false;
		}
		g_recordRate = g_rate.load();
		g_length = g_recordRate * kSeconds;
		g_samples.assign(static_cast<std::size_t>(g_length) * 2, 0.0f);
		g_frames.store(0);
		g_state.store(State::kRecording, std::memory_order_release);
		logger::info("Recording {} s of the game's sound", kSeconds);
		std::thread([folder = a_folder] {
			for (std::uint32_t i = 0; i < (kSeconds + 10) * 10 && g_state.load(std::memory_order_acquire) == State::kRecording; ++i) {
				std::this_thread::sleep_for(100ms);
			}
			g_state.store(State::kSaving);
			std::this_thread::sleep_for(100ms);
			const bool saved = Save(folder);
			std::vector<float>().swap(g_samples);
			g_state.store(saved ? State::kSaved : State::kFailed);
		}).detach();
		return true;
	}

	float* Block(std::uint32_t a_frames)
	{
		if (g_state.load(std::memory_order_acquire) != State::kRecording) {
			return nullptr;
		}
		const auto at = g_frames.load(std::memory_order_relaxed);
		if (at + a_frames > g_length) {
			g_state.store(State::kSaving, std::memory_order_release);
			return nullptr;
		}
		return g_samples.data() + static_cast<std::size_t>(at) * 2;
	}

	void Commit(std::uint32_t a_frames) { g_frames.fetch_add(a_frames, std::memory_order_release); }
}
