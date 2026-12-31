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

/// @file overlay_cache.cpp
/// @see overlay_cache.h

#include "overlay_cache.h"

#include "video_frame.h"

#include <algorithm>
#include <cstring>

namespace {
constexpr size_t tile_bytes = 64 * 4;
constexpr size_t tile_rows = 16;

/// Call fn(tile number, byte offset, bytes per row, rows) for every tile
template<typename Fn>
void each_tile(size_t width, size_t height, size_t pitch, Fn&& fn) {
	uint32_t n = 0;
	for (size_t y = 0; y < height; y += tile_rows) {
		size_t rows = std::min(tile_rows, height - y);
		for (size_t x = 0; x < width * 4; x += tile_bytes)
			fn(n++, y * pitch + x, std::min(tile_bytes, width * 4 - x), rows);
	}
}
}

void OverlayCache::SetLimit(size_t bytes) {
	std::lock_guard<std::mutex> lock(mutex);
	limit = bytes;
	if (used > limit) {
		frames.clear();
		used = 0;
	}
}

bool OverlayCache::Draw(int frame, VideoFrame &dst) const {
	std::lock_guard<std::mutex> lock(mutex);
	auto it = frames.find(frame);
	if (it == frames.end()) return false;
	auto const& entry = it->second;
	if (entry.width != dst.width || entry.height != dst.height || entry.pitch != dst.pitch) return false;

	size_t next = 0;
	const unsigned char *src = entry.pixels.data();
	each_tile(dst.width, dst.height, dst.pitch, [&](uint32_t n, size_t offset, size_t bytes, size_t rows) {
		if (next >= entry.tiles.size() || entry.tiles[next] != n) return;
		++next;
		for (size_t row = 0; row < rows; ++row, src += bytes)
			memcpy(dst.data.data() + offset + row * dst.pitch, src, bytes);
	});
	return true;
}

bool OverlayCache::Store(int frame, int current, VideoFrame const& before, VideoFrame const& after) {
	if (before.data.size() != after.data.size() || before.pitch != after.pitch) return false;

	Entry entry{after.width, after.height, after.pitch, {}, {}};
	each_tile(after.width, after.height, after.pitch, [&](uint32_t n, size_t offset, size_t bytes, size_t rows) {
		bool changed = false;
		for (size_t row = 0; row < rows && !changed; ++row)
			changed = memcmp(before.data.data() + offset + row * after.pitch, after.data.data() + offset + row * after.pitch, bytes) != 0;
		if (!changed) return;
		entry.tiles.push_back(n);
		for (size_t row = 0; row < rows; ++row) {
			auto src = after.data.data() + offset + row * after.pitch;
			entry.pixels.insert(entry.pixels.end(), src, src + bytes);
		}
	});
	entry.pixels.shrink_to_fit();

	std::lock_guard<std::mutex> lock(mutex);
	if (auto old = frames.find(frame); old != frames.end()) {
		used -= old->second.size();
		frames.erase(old);
	}
	const size_t size = entry.size();
	while (used + size > limit && !frames.empty()) {
		// What was already watched is worth less than what is still to come
		auto distance = [=](int n) { return n < current ? (current - n) * 4LL : n - (long long)current; };
		auto victim = distance(frames.begin()->first) > distance(frames.rbegin()->first) ? frames.begin() : std::prev(frames.end());
		if (distance(victim->first) <= distance(frame)) return false;
		used -= victim->second.size();
		frames.erase(victim);
	}
	if (used + size > limit) return false;
	used += size;
	frames.emplace(frame, std::move(entry));
	return true;
}

bool OverlayCache::Contains(int frame) const {
	std::lock_guard<std::mutex> lock(mutex);
	return frames.count(frame) != 0;
}

void OverlayCache::Clear() {
	std::lock_guard<std::mutex> lock(mutex);
	frames.clear();
	used = 0;
}

void OverlayCache::Clear(int first, int last) {
	std::lock_guard<std::mutex> lock(mutex);
	for (auto it = frames.lower_bound(first); it != frames.end() && it->first <= last; ) {
		used -= it->second.size();
		it = frames.erase(it);
	}
}

std::vector<std::pair<int, int>> OverlayCache::Ranges() const {
	std::lock_guard<std::mutex> lock(mutex);
	std::vector<std::pair<int, int>> ret;
	for (auto const& frame : frames) {
		if (!ret.empty() && ret.back().second + 1 == frame.first)
			ret.back().second = frame.first;
		else
			ret.emplace_back(frame.first, frame.first);
	}
	return ret;
}
