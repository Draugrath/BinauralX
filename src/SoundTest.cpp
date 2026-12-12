#include "PCH.h"
#include "SoundTest.h"
#include "Hrtf.h"

#include <X3DAudio.h>
#pragma warning(push)
#pragma warning(disable : 5103)
#include <XAudio2.h>
#pragma warning(pop)

namespace SoundTest
{
	namespace
	{
		using Initialize_t = void (*)(UINT32, FLOAT32, BYTE*);

		constexpr std::uint32_t kRate = 48000;
		constexpr std::uint32_t kSpeakers = 0x3F;
		constexpr std::uint32_t kGameChannels = 6;
		constexpr float         kLevel = 0.1f;
		constexpr float         kFixedSeconds = 2.0f;
		constexpr float         kCircleSeconds = 8.0f;
		constexpr float         kPi = 3.14159265f;

		std::atomic<std::uint32_t> g_current{ 0 };
		std::atomic<std::uint32_t> g_playing{ 0 };

		std::vector<float> MakeSound()
		{
			constexpr std::uint32_t kPeriod = kRate / 4, kBurst = kRate * 3 / 20, kFade = kRate / 100;
			std::vector<float>      data(kRate);
			std::uint32_t           seed = 1;
			float                   b0 = 0.0f, b1 = 0.0f, b2 = 0.0f;
			double                  sum = 0.0;
			for (auto& sample : data) {
				seed = seed * 1664525u + 1013904223u;
				const float white = static_cast<float>(seed >> 8) / 8388608.0f - 1.0f;
				b0 = 0.99765f * b0 + white * 0.0990460f;
				b1 = 0.96300f * b1 + white * 0.2965164f;
				b2 = 0.57000f * b2 + white * 1.0526913f;
				sample = b0 + b1 + b2 + white * 0.1848f;
				sum += sample * sample;
			}
			const float scale = kLevel / static_cast<float>(std::sqrt(sum / static_cast<double>(data.size())));
			for (std::uint32_t i = 0; i < data.size(); ++i) {
				const auto  at = i % kPeriod;
				const auto  edge = at < kBurst ? (std::min)(at, kBurst - 1 - at) : 0;
				const float fade = edge >= kFade ? 1.0f : 0.5f - 0.5f * std::cos(kPi * static_cast<float>(edge) / static_cast<float>(kFade));
				data[i] *= scale * fade;
			}
			return data;
		}

		float Azimuth(Position a_position, float a_seconds)
		{
			switch (a_position) {
			case Position::kLeft:
				return -kPi / 2.0f;
			case Position::kRight:
				return kPi / 2.0f;
			case Position::kBehind:
				return kPi;
			case Position::kCircle:
				return 2.0f * kPi * a_seconds / kCircleSeconds;
			default:
				return 0.0f;
			}
		}

		void Place(IXAudio2SourceVoice* a_voice, void* a_master, const BYTE* a_instance, float a_azimuth)
		{
			X3DAUDIO_LISTENER listener{};
			listener.OrientFront = { 0.0f, 0.0f, 1.0f };
			listener.OrientTop = { 0.0f, 1.0f, 0.0f };
			X3DAUDIO_EMITTER emitter{};
			emitter.OrientFront = { 0.0f, 0.0f, 1.0f };
			emitter.OrientTop = { 0.0f, 1.0f, 0.0f };
			emitter.Position = { std::sin(a_azimuth), 0.0f, std::cos(a_azimuth) };
			emitter.ChannelCount = 1;
			emitter.CurveDistanceScaler = 1.0f;
			emitter.DopplerScaler = 1.0f;
			std::array<float, kGameChannels> matrix{};
			X3DAUDIO_DSP_SETTINGS            dsp{};
			dsp.pMatrixCoefficients = matrix.data();
			dsp.SrcChannelCount = 1;
			dsp.DstChannelCount = kGameChannels;
			Hrtf::Calculate(a_instance, &listener, &emitter, X3DAUDIO_CALCULATE_MATRIX, &dsp);
			a_voice->SetOutputMatrix(static_cast<IXAudio2Voice*>(a_master), 1, kGameChannels, matrix.data());
		}

		void Run(Position a_position, std::uint32_t a_id)
		{
			static const auto sound = MakeSound();

			const auto output = Hrtf::GetOutput();
			const auto module = ::GetModuleHandleW(L"X3DAudio1_7.dll");
			const auto initialize = module ? reinterpret_cast<Initialize_t>(::GetProcAddress(module, "X3DAudioInitialize")) : nullptr;
			if (!initialize) {
				logger::error("Sound test: X3DAudioInitialize not found");
				return;
			}
			std::array<BYTE, X3DAUDIO_HANDLE_BYTESIZE> instance{};
			initialize(kSpeakers, X3DAUDIO_SPEED_OF_SOUND, instance.data());

			WAVEFORMATEX format{};
			format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
			format.nChannels = 1;
			format.nSamplesPerSec = kRate;
			format.wBitsPerSample = 32;
			format.nBlockAlign = sizeof(float);
			format.nAvgBytesPerSec = kRate * sizeof(float);
			IXAudio2SourceVoice* voice{ nullptr };
			if (const auto hr = static_cast<IXAudio2*>(output.engine)->CreateSourceVoice(&voice, &format); FAILED(hr) || !voice) {
				logger::error("Sound test: voice not created (0x{:X})", static_cast<std::uint32_t>(hr));
				return;
			}
			XAUDIO2_BUFFER buffer{};
			buffer.AudioBytes = static_cast<UINT32>(sound.size() * sizeof(float));
			buffer.pAudioData = reinterpret_cast<const BYTE*>(sound.data());
			buffer.LoopCount = XAUDIO2_LOOP_INFINITE;
			Place(voice, output.master, instance.data(), Azimuth(a_position, 0.0f));
			if (SUCCEEDED(voice->SubmitSourceBuffer(&buffer)) && SUCCEEDED(voice->Start(0))) {
				const float length = a_position == Position::kCircle ? kCircleSeconds : kFixedSeconds;
				const auto  start = std::chrono::steady_clock::now();
				for (float seconds = 0.0f; seconds < length && g_current.load() == a_id;) {
					std::this_thread::sleep_for(10ms);
					seconds = std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count();
					Place(voice, output.master, instance.data(), Azimuth(a_position, seconds));
				}
				voice->SetVolume(0.0f);
				std::this_thread::sleep_for(50ms);
				voice->Stop(0);
			}
			voice->DestroyVoice();
		}
	}

	bool Available()
	{
		const auto output = Hrtf::GetOutput();
		return output.engine && output.master && output.channels == kGameChannels;
	}

	bool Playing() { return g_playing.load() != 0; }

	void Play(Position a_position)
	{
		if (!Available()) {
			return;
		}
		const auto id = g_current.fetch_add(1) + 1;
		g_playing.fetch_add(1);
		std::thread([a_position, id] {
			Run(a_position, id);
			g_playing.fetch_sub(1);
		}).detach();
	}

	void Stop() { g_current.fetch_add(1); }
}
