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
/// @file lyrics_import.h
/// @brief Understands lyrics in the formats people have them in

#pragma once

#include <string>
#include <utility>
#include <vector>

struct LyricLine {
	int start = 0, end = 0;  ///< In milliseconds, both 0 if it isn't known
	std::string text;        ///< Line breaks are \n
	std::string second;      ///< Translation
	/// Time at which a word starts and the word, for formats with karaoke times
	std::vector<std::pair<int, std::string>> words;
};

struct Lyrics {
	std::vector<LyricLine> lines;
	bool timed = false;
	bool bilingual = false;
};

/// Read lyrics as plain text, LRC or SRT, whatever it looks like
/// @param text UTF-8
Lyrics ParseLyrics(std::string const& text);

/// Does the text have times like the ones in LRC or SRT files?
bool HasLyricTimes(std::string const& text);

/// Are these lines taking turns with their translation?
bool LooksBilingual(std::vector<std::string> const& lines);
