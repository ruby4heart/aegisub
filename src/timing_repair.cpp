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
/// @file timing_repair.cpp
/// @brief Finds places where subtitles flicker

#include "timing_repair.h"

#include <algorithm>
#include <map>
#include <tuple>

TimingFindings FindTimingRepairs(std::vector<TimedLine> const& lines, TimingRules const& rules) {
	struct Cue {
		int start, end;
		std::vector<size_t> lines;
	};
	std::map<std::string, std::vector<Cue>> places;
	std::vector<std::pair<int, int>> exact;
	{
		std::map<std::tuple<std::string, int, int>, std::vector<size_t>> same;
		for (size_t i = 0; i < lines.size(); ++i) {
			auto const& line = lines[i];
			if (line.end <= line.start) continue;
			if (line.exact) exact.emplace_back(line.start, line.end);
			else same[{line.place, line.start, line.end}].push_back(i);
		}
		for (auto& [key, members] : same)
			places[std::get<0>(key)].push_back({std::get<1>(key), std::get<2>(key), std::move(members)});
	}

	TimingFindings ret;
	for (auto& [place, cues] : places) {
		// Sorted by start and end because of the map
		for (size_t i = 0; i < cues.size(); ++i) {
			auto const& cue = cues[i];
			int next = -1;
			bool long_overlap = false;
			for (size_t j = i + 1; j < cues.size(); ++j) {
				if (cues[j].start == cue.start) continue;
				if (cues[j].start > cue.end - rules.gap) {
					next = cues[j].start;
					break;
				}
				long_overlap = true;
			}
			ret.long_overlaps += long_overlap;

			TimingRepair repair{TimingRepair::GAP, cue.lines, cue.start, cue.end, cue.end, next, true};
			bool found = false;
			if (next >= 0 && next != cue.end && std::abs(next - cue.end) < rules.gap) {
				found = true;
				repair.reason = next > cue.end ? TimingRepair::GAP : TimingRepair::OVERLAP;
				repair.new_end = next;
			}
			if (repair.new_end - cue.start < rules.shortest) {
				int wanted = cue.start + rules.shortest;
				if (next >= 0) {
					wanted = std::min(wanted, next);
					// It would only be another gap which is too small
					if (next - wanted < rules.gap) wanted = next;
				}
				if (wanted < cue.end) {
					// The overlap is what makes it long enough
					repair.sure = false;
					repair.new_end = cue.end;
				}
				else if (wanted > cue.end) {
					found = true;
					repair.new_end = wanted;
					if (wanted - cue.end >= rules.gap || next != wanted) repair.reason = TimingRepair::TOO_SHORT;
				}
				else if (!found) {
					// There is no room for it
					found = true;
					repair.reason = TimingRepair::TOO_SHORT;
					repair.sure = false;
				}
			}
			if (!found) continue;

			// Who knows what belongs to what if there is something else at the same time?
			int from = std::min(cue.end, repair.new_end), to = std::max(cue.end, repair.new_end);
			if (long_overlap) repair.sure = false;
			for (size_t j = 0; j < cues.size() && repair.sure; ++j)
				if (j != i && cues[j].start != cue.start && cues[j].start < from && cues[j].end > from && cues[j].end != cue.end) repair.sure = false;
			for (auto [start, end] : exact)
				if (start < to && end > from && (std::abs(start - cue.end) < rules.gap || std::abs(end - cue.end) < rules.gap)) repair.sure = false;
			ret.repairs.push_back(std::move(repair));
		}
	}
	std::stable_sort(ret.repairs.begin(), ret.repairs.end(), [](TimingRepair const& a, TimingRepair const& b) { return a.start < b.start; });
	return ret;
}
