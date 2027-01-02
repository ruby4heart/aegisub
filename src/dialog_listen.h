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
/// @file dialog_listen.h
/// @brief Lets the computer listen to the song: times for known lyrics, or the lyrics themselves

#pragma once

#include <libaegisub/fs.h>

#include <optional>
#include <string>
#include <vector>

namespace agi { class ProgressSink; struct Context; }
class wxWindow;
namespace hearing { struct Line; }

/// Is there everything which is needed to recognise words?
bool CanListen();

/// Is there everything? Explains what is missing and gets it if wanted.
/// @param words Is it about words, or only about the voice?
bool PrepareListening(wxWindow *parent, agi::Context *c, bool words = true);

/// Find the times of these lines. They have to be in the order in which they are sung.
/// @param start Part of the sound in milliseconds, everything if both are 0
/// @return Was it finished? Lines which were not found have no end.
bool ListenForTimes(wxWindow *parent, agi::Context *c, std::vector<hearing::Line>& lines, int start = 0, int end = 0);

/// The same for lines of which some have their time already, so their start and
/// end must stay exactly as they are. Only their syllables get times, which are
/// empty if they weren't found. Lines without a time get one between the others.
/// @return Was it finished?
bool ListenWithinTimes(wxWindow *parent, agi::Context *c, std::vector<hearing::Line>& lines);

/// Write down what is sung
std::optional<std::vector<hearing::Line>> ListenForText(wxWindow *parent, agi::Context *c);

/// Text with karaoke tags for a line from start to end
std::string MakeKaraoke(hearing::Line const& line);

/// Listening isn't perfect: does this line need a look?
bool IsDoubtful(hearing::Line const& line);

/// Write a WAV file without the voice, for karaoke
/// @param end End in milliseconds
/// @throws hearing::Error, hearing::Cancelled
void SaveMusicOnly(agi::Context *c, agi::fs::path const& target, int start, int end, agi::ProgressSink *ps);
