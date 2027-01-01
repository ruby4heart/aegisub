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
/// @file song_beats.h
/// @brief The sound of the open file, and effects which follow its beats

#pragma once

#include "listen/listen.h"

#include <vector>

namespace agi {
	class AudioProvider;
	class ProgressSink;
	struct Context;
}
struct FxRow;
class wxWindow;

namespace song {
/// The sound for everything which listens to it
hearing::Source Sound(agi::AudioProvider *audio);

/// The sound may still be loading in the background
/// @param until Sample which is needed
/// @throws hearing::Cancelled
void Wait(agi::AudioProvider *audio, int64_t until, agi::ProgressSink *ps);

/// Times of the beats in milliseconds. Empty if there is no music.
/// @param parent Listen to the music if this hasn't been done yet, and show
///               how far it is. Otherwise only what is known already.
/// @param[out] cancelled Someone didn't want to wait
std::vector<int> Beats(agi::Context *c, wxWindow *parent, bool *cancelled = nullptr);

/// Remember the beats in the templates of the file, for the time when its music isn't there
void KeepBeats(agi::Context *c);

/// Is this the text of a row with the beats in it?
bool HasBeats(std::string const& text);

/// Put the beats into templates which follow the music
/// @return false if someone didn't want to wait
bool FillBeats(agi::Context *c, std::vector<FxRow>& rows, wxWindow *parent);
}
