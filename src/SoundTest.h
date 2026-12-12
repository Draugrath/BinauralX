#pragma once

namespace SoundTest
{
	enum class Position
	{
		kLeft,
		kRight,
		kFront,
		kBehind,
		kCircle
	};

	bool Available();
	bool Playing();
	void Play(Position a_position);
	void Stop();
}
