#pragma once

namespace Screen
{
	struct Info
	{
		float inches;
		float picture;
		bool  found;
	};

	void  Refresh();
	Info  Get();
	float Distance();
	float Factor();
}
