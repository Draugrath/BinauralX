#pragma once

namespace Recorder
{
	inline constexpr std::uint32_t kSeconds = 30;

	enum class State
	{
		kIdle,
		kRecording,
		kSaving,
		kSaved,
		kFailed
	};

	void SetRate(std::uint32_t a_rate);
	bool Available();
	bool Start(const std::filesystem::path& a_folder);
	State GetState();
	std::uint32_t SecondsLeft();

	float* Block(std::uint32_t a_frames);
	void   Commit(std::uint32_t a_frames);
}
