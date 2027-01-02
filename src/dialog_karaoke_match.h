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
/// @file dialog_karaoke_match.h
/// @brief Gives translations the times of the words in the original

#pragma once

#include "karaoke_match.h"

#include <string>
#include <vector>

namespace agi { struct Context; }
class AssDialogue;
class wxWindow;

/// A sentence in two languages
struct KaraokePair {
	std::string original;    ///< Text with karaoke tags
	std::string translation; ///< Text with or without them
	int start = 0, end = 0;
	bool guessed = false;    ///< Nobody has timed the syllables of the original yet

	bool use = true;         ///< Should it be changed?
	std::string result;      ///< The translation with karaoke tags
};

/// Syllables of a line with karaoke tags
std::vector<SungSyllable> GetSungSyllables(std::string const& text);

/// The translation with the karaoke of the original, without asking anybody
std::string MatchKaraoke(std::string const& original, std::string const& translation);

/// Let people look at the sentences and move what isn't right
/// @param current The first one to show
/// @return Should the results be used?
bool EditKaraokePairs(agi::Context *c, wxWindow *parent, std::vector<KaraokePair>& pairs, size_t current);

/// Do that with the lines of the file
void ShowKaraokeMatchDialog(agi::Context *c);
