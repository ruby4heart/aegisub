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
/// @file timing_repair.h
/// @brief Finds places where subtitles flicker

#pragma once

#include <cstddef>
#include <string>
#include <vector>

/// What subtitle groups usually agree on
struct TimingRules {
	int gap = 300;      ///< Shorter gaps between two lines are closed, and shorter overlaps removed
	int shortest = 500; ///< Lines stay at least as long as this
};

struct TimedLine {
	int start = 0, end = 0;
	std::string place;  ///< Lines only disturb each other if they are shown at the same place
	bool exact = false; ///< Belongs to something in the picture, so nobody may move it
};

struct TimingRepair {
	enum Reason { GAP, OVERLAP, TOO_SHORT };
	Reason reason;
	std::vector<size_t> lines; ///< Lines with the same times, like the two languages of a sentence
	int start, end;            ///< As it is
	int new_end;               ///< As it should be. The same as the end if people have to decide.
	int next;                  ///< Where the next one starts, or -1
	bool sure;                 ///< Nothing else happens at that moment
};

struct TimingFindings {
	std::vector<TimingRepair> repairs; ///< In the order of their times
	int long_overlaps = 0;             ///< Places which were probably made like that on purpose
};

/// Only the ends of lines are changed, so that everything still starts when it's said
TimingFindings FindTimingRepairs(std::vector<TimedLine> const& lines, TimingRules const& rules = {});
