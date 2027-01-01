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
/// @file lyrics_export.cpp
/// @brief Writes sentences in the formats of players and websites

#include "lyrics_export.h"

#include <algorithm>
#include <cstdio>

namespace {
/// hours:minutes:seconds,milliseconds
std::string SrtTime(int ms) {
	char ret[32];
	snprintf(ret, sizeof(ret), "%02d:%02d:%02d,%03d", ms / 3600000, ms / 60000 % 60, ms / 1000 % 60, ms % 1000);
	return ret;
}

/// Hundredths of seconds, because many players don't know anything else. There are no hours.
std::string LrcTime(int ms, char open = '[', char close = ']') {
	int cs = (std::max(0, ms) + 5) / 10;
	char ret[32];
	snprintf(ret, sizeof(ret), "%c%02d:%02d.%02d%c", open, cs / 6000, cs / 100 % 60, cs % 100, close);
	return ret;
}

/// A line of the file can't have a line break in it
std::string OneLine(std::string text) {
	std::replace(text.begin(), text.end(), '\n', ' ');
	return text;
}

/// The name of the song is written in brackets
std::string Tag(const char *name, std::string value) {
	value = OneLine(value);
	value.erase(std::remove_if(value.begin(), value.end(), [](char c) { return c == '[' || c == ']'; }), value.end());
	return value.empty() ? "" : std::string("[") + name + ":" + value + "]\n";
}

std::string WriteSrt(std::vector<LyricLine> const& lines) {
	std::string ret;
	int n = 0;
	for (auto const& line : lines)
		ret += std::to_string(++n) + "\n" + SrtTime(line.start) + " --> " + SrtTime(line.end) + "\n" +
			line.text + "\n" + (line.second.empty() ? "" : line.second + "\n") + "\n";
	return ret;
}

std::string WriteLrc(std::vector<LyricLine> const& lines, bool words, SongName const& song) {
	std::string ret = Tag("ti", song.title) + Tag("ar", song.artist);
	for (size_t i = 0; i < lines.size(); ++i) {
		auto const& line = lines[i];
		auto time = LrcTime(line.start);
		ret += time;
		if (words && !line.words.empty()) {
			for (auto const& [start, word] : line.words) ret += LrcTime(start, '<', '>') + OneLine(word);
			ret += LrcTime(line.end, '<', '>');
		}
		else
			ret += OneLine(line.text);
		ret += "\n";
		// Players take two lines with the same time as a sentence and its translation
		if (!line.second.empty()) ret += time + OneLine(line.second) + "\n";
		// A sentence stays until the next one comes, so breaks need an empty one
		if (i + 1 == lines.size() || lines[i + 1].start - line.end > 1500) ret += LrcTime(line.end) + "\n";
	}
	return ret;
}
}

std::string WriteLyrics(Lyrics const& lyrics, LyricsFormat format, SongName const& song) {
	if (format == LyricsFormat::TEXT) {
		std::string ret;
		for (auto const& line : lyrics.lines)
			ret += line.text + "\n" + (line.second.empty() ? "" : line.second + "\n");
		return ret;
	}
	auto lines = lyrics.lines;
	std::erase_if(lines, [](LyricLine const& line) { return line.end <= line.start; });
	std::stable_sort(lines.begin(), lines.end(), [](LyricLine const& a, LyricLine const& b) { return a.start < b.start; });
	return format == LyricsFormat::SRT ? WriteSrt(lines) : WriteLrc(lines, format == LyricsFormat::LRC_WORDS, song);
}
