// Copyright (c) 2026, the Aegisub FX contributors
//
// Permission to use, copy, modify, and distribute this software for any
// purpose with or without fee is hereby granted, provided that the above
// copyright notice and this permission notice appear in all copies.
//
// THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
// WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
// MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
// ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
// WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
// ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
// OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
/// @file frame_maker.h
/// @brief Makes the pictures of a video with subtitles, as fast as possible

#pragma once

#include "yuv_convert.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class AssFile;
class AsyncVideoProvider;
class SubtitlesProvider;

/// Decodes, draws and converts at the same time
///
/// More processes are started to help with drawing when everything else has to
/// wait for that. The pictures don't depend on who draws them.
class FrameMaker {
	struct Private;
	std::unique_ptr<Private> d;

public:
	struct Options {
		int64_t count = 0;
		/// Frame of the video and exact time in seconds for each picture
		std::function<std::pair<int, double> (int64_t)> position;
		/// Only the subtitles, BGRA with everything else transparent
		bool transparent = false;
		/// Convert to yuv420p, otherwise the pictures are BGRX
		std::optional<RgbToYuv::Matrix> yuv;
		/// How many can draw at the same time, including this process. 0 to find out.
		int most = 0;
	};

	/// @param renderer Name of the renderer which is behind subs
	/// @param subs Has to have the script already, and isn't used elsewhere meanwhile
	FrameMaker(AsyncVideoProvider *video, SubtitlesProvider& subs, std::string const& renderer, AssFile& script, Options options);
	~FrameMaker();

	/// Get the next picture. Throws if it couldn't be made.
	/// @return Rows without gaps, until the next call. nullptr if there isn't one yet after a moment.
	const std::vector<unsigned char> *Next();

	/// How long Next had to wait, in seconds
	double WaitedForVideo() const;
	double WaitedForDrawing() const;
	/// How many have been drawing at the same time
	int Drawers() const;
};
