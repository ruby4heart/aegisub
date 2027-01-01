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
/// @file karaoke_auto.h
/// @brief Times syllables without anybody having to do it

#pragma once

#include <string>
#include <vector>

namespace agi { class AudioProvider; struct Context; }
class AssDialogue;

/// Syllables of a line. Ones made by hand are kept, only their times change.
std::vector<std::string> GetSyllables(AssDialogue const& line);

/// Text of the line with karaoke tags which were found by listening. Empty if that isn't possible.
std::string KaraokeBySound(AssDialogue const& line, agi::AudioProvider *audio);

/// Let the karaoke tags of a line fit to new times
/// @param start, end Times of the line before
std::string FitKaraoke(AssDialogue const& line, int start, int end);

/// Extradata of a line: the text with karaoke tags, if its words were
/// recognised but shouldn't be highlighted as long as there is no effect
constexpr const char *known_karaoke_key = "aegisub-fx-words";

/// Get that, or nothing if it doesn't belong to the text of the line any more
std::string GetKnownKaraoke(agi::Context *c, AssDialogue const& line);
