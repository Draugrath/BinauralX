#pragma once

namespace Hrtf
{
	void Install();
	void CheckOtherMods();
	void UpdateSurround();

	enum class State
	{
		kNotInstalled,
		kFailed,
		kWaiting,
		kWrongMix,
		kReady
	};
	struct Status
	{
		State         state;
		std::uint32_t gameChannels, deviceChannels, deviceRate;
	};
	Status GetStatus();

	struct Output
	{
		void*         engine;
		void*         master;
		std::uint32_t channels;
	};
	Output GetOutput();
	void   Calculate(const void* a_instance, const void* a_listener, const void* a_emitter, std::uint32_t a_flags, void* a_dsp);
}
