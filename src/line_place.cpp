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
/// @file line_place.cpp
/// @brief Where in the picture a line is shown

#include "line_place.h"

#include "ass_dialogue.h"
#include "ass_file.h"
#include "ass_style.h"
#include "include/aegisub/context.h"

#include <libaegisub/format.h>

#include <algorithm>
#include <boost/algorithm/string/case_conv.hpp>

namespace {
/// The last alignment tag counts in some programs and the first one in others, but nobody uses two
int GetAlignment(agi::Context *c, AssDialogue const& line) {
	auto const& text = line.Text.get();
	for (size_t at = 0; (at = text.find("\\a", at)) != text.npos; ++at) {
		bool numpad = at + 2 < text.size() && text[at + 2] == 'n';
		int value = atoi(text.c_str() + at + (numpad ? 3 : 2));
		if (numpad && value >= 1 && value <= 9) return value;
		// The old ones are 1 to 3 at the bottom, 5 to 7 at the top and 9 to 11 in the middle
		if (!numpad && at + 2 < text.size() && isdigit(static_cast<unsigned char>(text[at + 2])) && value >= 1 && value <= 11)
			return (value & 3) + (value & 4 ? 6 : value & 8 ? 3 : 0);
	}
	auto style = c->ass->GetStyle(line.Style);
	return style ? style->alignment : 2;
}
}

bool IsSign(AssDialogue const& line) {
	auto const& text = line.Text.get();
	for (auto tag : {"\\pos(", "\\move(", "\\org(", "\\clip(", "\\iclip(", "\\p1", "\\p2", "\\p3", "\\p4", "\\frx", "\\fry", "\\mover(", "\\moves3(", "\\moves4("})
		if (text.find(tag) != text.npos) return true;
	auto const& effect = line.Effect.get();
	if (effect.compare(0, 6, "Banner") == 0 || effect.compare(0, 6, "Scroll") == 0) return true;
	auto style = boost::to_lower_copy(line.Style.get());
	for (auto word : {"sign", "staff", "title", "logo", "note", "credit", "屏幕", "屏字", "对帧", "對幀", "注释", "注釋", "标题", "標題", "字牌", "贴字"})
		if (style.find(word) != style.npos) return true;
	return false;
}

int GetRow(agi::Context *c, AssDialogue const& line) { return (GetAlignment(c, line) - 1) / 3; }

std::string GetLinePlace(agi::Context *c, AssDialogue const& line) {
	auto const& text = line.Text.get();
	for (auto tag : {"\\pos(", "\\move("})
		if (auto at = text.find(tag); at != text.npos) return text.substr(at, text.find(')', at) - at);
	auto style = c->ass->GetStyle(line.Style);
	auto margin = [&](int n) { return line.Margin[n] || !style ? line.Margin[n] : style->Margin[n]; };
	int alignment = GetAlignment(c, line);
	// Only what is wider than the picture would notice the margins at the sides of a centred line
	int side = alignment % 3 == 1 ? margin(0) : alignment % 3 == 0 ? margin(1) : 0;
	return agi::format("%d %d %d", alignment, margin(2), side);
}
