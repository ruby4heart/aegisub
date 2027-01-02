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
/// @file fx_meeting.h
/// @brief Finds effects which are still there when the next line appears

#pragma once

#include "fx_recipe.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <wx/string.h>

namespace agi { struct Context; }
class AssDialogue;
class wxWindow;

/// How long a line with an effect can be read before its start and after its
/// end, in milliseconds. Both can be negative.
struct FxReach { int lead = 0, tail = 0; };

/// Measure what was generated. Sparks and other things which aren't text don't count.
/// @param lines Generated lines in ASS format
/// @param from Number of the source of each one
std::vector<FxReach> MeasureFxReach(std::vector<AssDialogue> const& sources, std::vector<std::string> const& lines, std::vector<size_t> const& from);
/// The same for any line of this number of syllables with an effect, without using it on a file
FxReach GetNaturalFxReach(std::vector<FxRow> const& rows, int seed, size_t syllables, std::string *error = nullptr);
/// Remember it, so that nobody has to generate the effect again
void SetFxReach(agi::Context *c, AssDialogue& source, FxReach const& reach);
std::optional<FxReach> GetFxReach(agi::Context *c, AssDialogue const& source);

/// The choice for the end of a line and the start of the next one is a part of the file
FxGiveWay GetFxGiveWay(agi::Context *c, AssDialogue const& before);
void SetFxGiveWay(agi::Context *c, AssDialogue& before, FxGiveWay choice);

/// A line whose effect is still visible when the next one appears at the same place
struct FxMeeting {
	AssDialogue *before = nullptr, *after = nullptr;
	int gap = 0;      ///< Between the lines themselves
	int overlap = 0;  ///< How long both can be seen
	FxGiveWay choice = FxGiveWay::NOBODY_ASKED;
};

/// @param known Lines with effects which were made elsewhere can't be measured
std::vector<FxMeeting> FindFxMeetings(agi::Context *c, bool *known = nullptr);

/// Something to show in the window
struct FxMeetingRow {
	wxString before, after;
	int end = 0, start = 0; ///< Of the lines themselves
	int tail = 0, lead = 0; ///< How far the effects reach into the time between them
	FxGiveWay choice = FxGiveWay::NOBODY_ASKED;
};

/// Ask people what to do
/// @return Did they decide? Then every row has a choice.
bool AskFxGiveWay(agi::Context *c, wxWindow *parent, std::vector<FxMeetingRow>& rows);

/// Look for such places among the lines of the file, and let people decide
/// @param quiet Only say something if there is something new to decide
void CheckFxMeetings(agi::Context *c, wxWindow *parent, bool quiet);
