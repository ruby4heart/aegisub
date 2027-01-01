// Copyright (c) 2027, the Aegisub FX contributors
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
#include "fx_arrange.h"

#include "ass_dialogue.h"
#include "ass_style.h"
#include "karaoke_split.h"

#include <algorithm>

std::string RenameStyle(std::string const& line, std::string const& name) {
	AssStyle style(line);
	style.name = name;
	style.UpdateData();
	return style.GetEntryData();
}

std::string JoinScript(std::vector<std::string> const& styles, std::vector<std::string> const& events) {
	std::string script;
	for (auto const& line : styles) (script += line) += '\n';
	for (auto const& line : events) (script += line) += '\n';
	return script;
}

FxArrangement ArrangeFx(FxEngine& engine, std::vector<std::string> const& styles, std::vector<std::string> const& given, FxEngine::Options const& options) {
	FxArrangement ret;
	auto events = given;
	for (auto& event : events) {
		// A line which is too long is going to be broken, and its second row has
		// to start when the first one has ended
		AssDialogue line(event);
		if (line.Effect.get() != "effect" || HasKaraoke(line.Text) || line.Text.get().find("\\N") != std::string::npos) continue;
		auto syllables = SplitSyllables(line.Text);
		line.Text = MakeKaraoke(syllables, EvenDurations(syllables, line.End - line.Start, true));
		event = line.GetEntryData();
	}
	auto places = engine.Arrange(JoinScript(styles, events), options);
	auto place = places.begin();
	for (size_t i = 0; i < events.size(); ++i) {
		AssDialogue line(events[i]);
		auto end = std::find_if(place, places.end(), [=](FxEngine::Place const& p) { return p.line != i; });
		if (line.Effect.get() != "effect") {
			ret.plain.insert(ret.plain.end(), place, end);
			place = end;
			continue;
		}
		line.Effect = "";
		if (place == end) {
			ret.parts.push_back({i, line.GetEntryData(), line.Style, ""});
			continue;
		}
		for (; place != end; ++place) {
			line.Margin = {place->margin[0], place->margin[1], place->margin[2]};
			line.Text = place->text;
			line.Style = place->style;
			ret.parts.push_back({i, line.GetEntryData(), place->style, place->look});
		}
	}
	return ret;
}
