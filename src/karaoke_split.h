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
/// @file karaoke_split.h
/// @brief Finds syllables in the text and in the sound of a line

#pragma once

#include <string>
#include <vector>

/// Split a line into the units which are usually sung: one per CJK character
/// or kana, one per syllable in Latin text. Override tags, spaces and
/// punctuation stay with the syllable they belong to.
std::vector<std::string> SplitSyllables(std::string const& text);

/// How long each syllable probably takes compared to the others
std::vector<double> SyllableWeights(std::vector<std::string> const& syllables);

/// Does the text have karaoke tags?
bool HasKaraoke(std::string const& text);

/// Put karaoke tags in front of the syllables
/// @param lead Milliseconds before the first syllable
/// @param durations Durations of the syllables in milliseconds
std::string MakeKaraoke(std::vector<std::string> const& syllables, std::vector<int> const& durations, int lead = 0, const char *tag = "\\k");

/// Spread the syllables evenly
/// @param weighted Give long syllables more time than short ones
std::vector<int> EvenDurations(std::vector<std::string> const& syllables, int duration, bool weighted);

struct SyllableTiming {
	int lead = 0;               ///< Silence in front of the first syllable
	std::vector<int> durations;
};

/// Find the syllables by listening for the points where the sound changes
/// @param samples Mono samples between -1 and 1 of the whole line
SyllableTiming DetectSyllables(std::vector<float> const& samples, int sample_rate, std::vector<double> const& weights);
