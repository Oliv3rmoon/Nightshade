// SPDX-License-Identifier: GPL-3.0-or-later
// The catalog skips artwork, manuals and videos inside recognized collections
// to avoid scanning large numbers of auxiliary files on network shares.
#pragma once
#include <cstddef>
#include <string_view>

namespace Nightshade::Systems
{
	inline bool MediaFolder(std::string_view name)
	{
		static constexpr std::string_view kNames[] = {"covers", "manuals", "videos", "screenshots", "titlescreens", "marquees",
			"miximages", "3dboxes", "backcovers", "fanart", "physicalmedia", "downloaded_media", "media", "images", "snaps",
			"wheel", "boxart", "box2dfront"};
		for (std::string_view known : kNames)
		{
			if (known.size() != name.size())
				continue;
			bool same = true;
			for (std::size_t i = 0; same && i < name.size(); i++)
			{
				const char c = name[i] >= 'A' && name[i] <= 'Z' ? char(name[i] - 'A' + 'a') : name[i];
				same = c == known[i];
			}
			if (same)
				return true;
		}
		return false;
	}
}
