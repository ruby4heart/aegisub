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
/// @file lyrics_export.h
/// @brief Writes sentences in the formats of players and websites

#pragma once

#include "lyrics_import.h"

enum class LyricsFormat {
	SRT,       ///< Websites, video players and programs for cutting
	LRC,       ///< Music players
	LRC_WORDS, ///< Music players which know the time of every word
	TEXT       ///< Without times
};

/// What music players show about a song
struct SongName {
	std::string title, artist;
};

/// @return UTF-8 with \n at the end of every line. ParseLyrics reads the same sentences from it.
std::string WriteLyrics(Lyrics const& lyrics, LyricsFormat format, SongName const& song = {});
