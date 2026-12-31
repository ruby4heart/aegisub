// Copyright (c) 2026, Aegisub FX Studio contributors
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

/// @file overlay_cache.h
/// @brief Remembers what the subtitles changed on frames which were already rendered

#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <utility>
#include <vector>

struct VideoFrame;

/// Subtitles usually cover a small part of the picture, so only the tiles which
/// are different from the bare video frame are kept.
class OverlayCache {
	struct Entry {
		size_t width, height, pitch;
		std::vector<uint32_t> tiles;
		std::vector<unsigned char> pixels;
		size_t size() const { return tiles.size() * sizeof(uint32_t) + pixels.size() + sizeof(Entry); }
	};
	std::map<int, Entry> frames;
	size_t used = 0;
	size_t limit = 0;
	mutable std::mutex mutex;

public:
	void SetLimit(size_t bytes);
	/// Draw the remembered subtitles of a frame onto the bare frame
	/// @return false if there are none
	bool Draw(int frame, VideoFrame &dst) const;
	/// @param current When space runs out frames far away from this one go first
	/// @return false if there was no room for the frame
	bool Store(int frame, int current, VideoFrame const& before, VideoFrame const& after);
	bool Contains(int frame) const;
	void Clear();
	/// Forget frames in an inclusive range
	void Clear(int first, int last);
	/// Inclusive ranges of consecutive frames which are present
	std::vector<std::pair<int, int>> Ranges() const;
	bool Enabled() const { return limit > 0; }
};
