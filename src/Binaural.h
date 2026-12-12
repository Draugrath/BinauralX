#pragma once

#include <phonon.h>

namespace Binaural
{
	bool Initialize(const std::filesystem::path& a_phonon);

	struct Distance
	{
		float gain{ 1.0f };
		bool  on{ false };
	};

	class Effect;
	Effect*     Create();
	void        SetFileRate(Effect* a_effect, std::uint32_t a_rate);
	std::string TakeRates();
	::IUnknown* AsUnknown(Effect* a_effect);
	void        SetDirection(Effect* a_effect, bool a_on, float a_x, float a_y, float a_z, const Distance& a_distance = {});
	void        Release(Effect* a_effect);

	struct Counters
	{
		std::uint64_t binauralFrames, passFrames, locks, badLocks;
		double        effectMs;
	};
	Counters TakeCounters();

	void RebuildHrtfs();
}
