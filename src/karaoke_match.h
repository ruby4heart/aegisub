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
/// @file karaoke_match.h
/// @brief Gives a translation the times of the words in the original

#pragma once

#include <map>
#include <string>
#include <vector>

/// A syllable of the original. Times are in milliseconds since the start of the line.
struct SungSyllable {
	std::string text; ///< With or without tags
	int start, end;
};

struct MatchedSyllable {
	std::string text; ///< With the tags it had before
	int start, end;
	int word = -1;    ///< Number of the word, if it has the same meaning as one of the original
	bool fixed = false;
};

/// Syllables which mean the same
struct MatchedWord {
	size_t from, to;           ///< Syllables of the original, without the last one
	size_t other_from, other_to; ///< Syllables of the translation
};

struct KaraokeMatch {
	std::vector<MatchedSyllable> syllables;
	std::vector<MatchedWord> words;
	/// Was there nothing to go by except for the rhythm?
	bool doubtful = false;
};

/// The translation is sung from left to right like the original, so words
/// which are somewhere else can't have their time. Everything in between is
/// spread so that it starts together with syllables of the original.
/// @param translation Text, karaoke tags are ignored
/// @param fixed Starts of syllables of the translation which people have chosen
KaraokeMatch MatchKaraoke(std::vector<SungSyllable> const& original, std::string const& translation, std::map<size_t, int> const& fixed = {});

/// Only spread the syllables over the time in which something is sung
KaraokeMatch SpreadKaraoke(std::vector<SungSyllable> const& original, std::string const& translation);

/// Text with karaoke tags
std::string MakeKaraoke(KaraokeMatch const& match, const char *tag = "\\k");

/// Does the text have kana, i.e. is it Japanese for sure?
bool HasKana(std::string const& text);
/// Is it written with Chinese characters only?
bool IsChinese(std::string const& text);
