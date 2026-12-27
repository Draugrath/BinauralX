#pragma once

#include <phonon.h>

namespace Binaural
{
	struct Distance
	{
		float gain{ 1.0f };
		bool  on{ false };
	};

	bool Initialize(const std::filesystem::path& a_phonon);

	struct Layout
	{
		std::uint32_t in, out, left, right, plain;
	};
	inline constexpr Layout kMono{ 1, 3, 0, 1, 2 };
	inline constexpr Layout kStereo{ 2, 4, 2, 3, 0 };

	class Effect;
	Effect*     Create(const Layout& a_layout);
	const Layout& LayoutOf(const Effect* a_effect);
	void        SetFileRate(Effect* a_effect, std::uint32_t a_rate);
	std::string TakeRates();
	::IUnknown* AsUnknown(Effect* a_effect);
	void        SetDirection(Effect* a_effect, bool a_on, float a_x, float a_y, float a_z, const Distance& a_distance = {});
	void        Release(Effect* a_effect);
	::IUnknown* CreateOutput(std::uint32_t a_deviceChannels);
	::IUnknown* CreateReverb();

	struct Counters
	{
		std::uint64_t binauralFrames, passFrames, locks, badLocks;
		double        effectMs;
		std::uint64_t reverbFrames;
	};
	Counters TakeCounters();

	struct Mix
	{
		float         peakLeft{ 0.0f }, peakRight{ 0.0f }, averageLeft{ 0.0f }, averageRight{ 0.0f };
		std::uint32_t positioned{ 0 }, plain{ 0 };
	};
	Mix TakeMix();

	struct Level
	{
		float         peak{ 0.0f };
		std::uint32_t broken{ 0 };
	};
	Level TakeLevel(Effect* a_effect);

	struct Problems
	{
		std::uint64_t brokenInput{ 0 }, brokenHrtf{ 0 }, brokenOutput{ 0 }, loudSamples{ 0 }, slowPasses{ 0 };
		float         peak{ 0.0f }, slowestMs{ 0.0f }, passMs{ 0.0f };
	};
	Problems TakeProblems();

	void                     RebuildHrtfs();
	bool                     HrtfFailed();
	std::vector<std::string> CustomHrtfs();
}
