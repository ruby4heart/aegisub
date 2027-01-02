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
/// @file fx_strips.h
#include "fx_recipe.h"

#include "fx_library.h"
#include "fx_params.h"
#include "fx_strips.h"

#include <libaegisub/split.h>

#include <algorithm>

namespace {
std::vector<std::string> SplitBy(std::string const& text, char separator) {
	std::vector<std::string> ret;
	agi::Split(ret, std::string_view(text), separator);
	return ret;
}

void ReplaceAll(std::string& text, std::string const& from, std::string const& to) {
	for (size_t pos = 0; (pos = text.find(from, pos)) != text.npos; pos += to.size()) text.replace(pos, from.size(), to);
}

/// Make all whole numbers of a part of a text smaller. The ones below 10 aren't times.
std::string Shorten(std::string const& text, bool late = false) {
	std::string ret;
	for (size_t i = 0; i < text.size();) {
		if (!isdigit(static_cast<unsigned char>(text[i]))) {
			ret += text[i++];
			continue;
		}
		size_t end = i;
		while (end < text.size() && (isdigit(static_cast<unsigned char>(text[end])) || text[end] == '.')) ++end;
		auto number = text.substr(i, end - i);
		bool time = number.size() > 1 && number.find('.') == number.npos && (i == 0 || (text[i - 1] != '.' && !isalpha(static_cast<unsigned char>(text[i - 1]))));
		ret += time ? std::to_string(late ? (atoi(number.c_str()) * 8 + 8) / 45 : (atoi(number.c_str()) * 4 + 4) / 9) : number;
		i = end;
	}
	return ret;
}

/// Behind everything else that changes the times of a row
size_t AfterTimes(std::string const& text) {
	size_t at = 0;
	for (size_t pos = 0; (pos = text.find("retime(", pos)) != text.npos; ++pos) {
		size_t from = 0, end = text.npos;
		for (bool inside = false; (from = text.find('!', from)) != text.npos; ++from) {
			if (inside && from > pos) { end = from; break; }
			inside = !inside;
		}
		if (end != text.npos) at = std::max(at, end + 1);
	}
	return at;
}

/// The same for effects which weren't made for that: the text just doesn't
/// start and end as far outside of the line
void Cut(std::vector<FxRow>& rows, int room) {
	auto is_drawing = [](std::string const& text) {
		for (size_t at = 0; (at = text.find("\\p", at)) != text.npos; at += 2)
			if (at + 2 < text.size() && text[at + 2] >= '1' && text[at + 2] <= '9') return true;
		return false;
	};
	// Some write the text themselves
	auto is_text = [&](FxRow const& row) { return !row.code && (row.effect.find("notext") == row.effect.npos || !(room & FX_FORMER || is_drawing(row.text))); };
	if (room & FX_FORMER) {
		for (auto& row : rows)
			if (is_text(row)) row.text.insert(AfterTimes(row.text), "!retime(\"set\",math.max(line.start_time,orgline.start_time-200),math.max(line.start_time+20,math.min(line.end_time,orgline.end_time-60)))!");
		return;
	}
	// A separate row for the end of the effect has to be shown while the line is still there
	auto is_end = [](FxRow const& row) { return row.text.find("\"postline\"") != row.text.npos; };
	bool separate = std::any_of(rows.begin(), rows.end(), [&](FxRow const& row) { return is_text(row) && is_end(row); });
	std::string first = room & FX_LATE_START ? "orgline.start_time-80" : "orgline.start_time-200";
	for (auto& row : rows) {
		if (!is_text(row)) continue;
		std::string start = "line.start_time", end = "line.end_time";
		if (room & FX_SHORT_END && is_end(row)) {
			start = "math.max(orgline.start_time,orgline.end_time-310)";
			end = "math.max(orgline.start_time+20,orgline.end_time-60)";
		}
		else {
			// Every row keeps at least a moment, as nobody can divide by nothing
			if (room & (FX_SHORT_START | FX_LATE_START)) {
				start = "math.max(" + start + "," + first + ")";
				end = "math.max(" + end + "," + first + "+20)";
			}
			if (room & FX_SHORT_END) {
				std::string last = std::string("math.max(orgline.start_time+40,orgline.end_time-") + (separate ? "310)" : "60)");
				start = "math.min(" + start + "," + last + "-20)";
				end = "math.min(" + end + "," + last + ")";
			}
		}
		auto times = "!retime(\"set\"," + start + "," + end + ")!";
		auto at = AfterTimes(row.text);
		// Functions of the template can change the times as well
		bool calls = false;
		for (size_t i = at; (i = row.text.find('(', i)) != row.text.npos; ++i) calls = calls || (i > 2 && row.text[i - 3] == '_' && isalpha(static_cast<unsigned char>(row.text[i - 1])));
		if (calls) row.text += times;
		row.text.insert(at, times);
	}
}
}

void ShortenFxRows(std::vector<FxRow>& rows, int room, bool force) {
	auto before = rows;
	HurryFxRows(rows, room);
	// The bundled ones know how to be fast
	bool changed = false;
	for (size_t i = 0; i < rows.size(); ++i) changed = changed || rows[i].text != before[i].text;
	if (!changed || force) Cut(rows, room);
}

int GetFxRoom(FxGiveWay choice, int tail, int lead, int gap, bool second) {
	if (choice == FxGiveWay::KEEP) return 0;
	if (!second) {
		// The next one is as fast as possible already if it's the one that should give way
		int rest = choice == FxGiveWay::START ? std::min(lead, 60) : std::min(lead, 180);
		return choice != FxGiveWay::START || tail + rest - gap > fx_crossfade ? FX_SHORT_END : 0;
	}
	if (choice == FxGiveWay::START) return FX_LATE_START;
	// Lines are complete until they end, so there can be too little time for a long entrance
	return choice != FxGiveWay::END || lead - gap > fx_crossfade ? FX_SHORT_START : 0;
}

std::vector<FxRow> AdjustFxRows(std::vector<FxRow> rows, int strength, std::map<std::string, std::string> const& colours) {
	auto params = FindFxParams(rows);
	for (auto& param : params) {
		if (param.type == FxParam::COLOUR) {
			auto it = colours.find(param.colour);
			if (it != colours.end()) param.new_colour = it->second;
		}
		if (strength != 1 && param.label == "Amount") param.value = strength ? 170 : 50;
	}
	rows = ApplyFxParams(std::move(rows), params);
	if (strength != 1)
		// All distances of the bundled effects go through one function
		for (auto& row : rows) {
			static const std::string size = "orgline.height / 80 * 10";
			auto pos = row.code ? row.text.find(size) : row.text.npos;
			if (pos != row.text.npos) row.text.insert(pos + size.size(), strength ? " * 1.5" : " * .6");
		}
	return rows;
}

void AddFxRows(std::vector<FxRow>& rows, std::vector<FxRow> more) {
	auto same = [](FxRow const& a, FxRow const& b) { return a.code == b.code && a.layer == b.layer && a.effect == b.effect && a.text == b.text; };
	// Keep the order of both: what a piece needs before a row which is already
	// there has to be put in front of that row
	size_t done = 0;
	std::vector<FxRow> waiting;
	for (auto& row : more) {
		auto it = std::find_if(rows.begin() + done, rows.end(), [&](FxRow const& r) { return same(r, row); });
		if (it != rows.end()) {
			size_t at = it - rows.begin();
			rows.insert(it, waiting.begin(), waiting.end());
			done = at + waiting.size() + 1;
			waiting.clear();
		}
		else if (std::none_of(rows.begin(), rows.begin() + done, [&](FxRow const& r) { return same(r, row); }))
			waiting.push_back(std::move(row));
	}
	rows.insert(rows.end(), waiting.begin(), waiting.end());
}

FxPlace GetFxPlace(FxItem const& item) {
	if (item.phase == FxItem::Whole) return FxPlace::In;
	// What isn't a readable text doesn't take the place of the text
	bool text = item.kind == FxItem::Text && item.places != "-";
	if (!text) return item.phase == FxItem::Line && item.kind != FxItem::Particle ? FxPlace::Line : FxPlace::Extra;
	if (item.Shows('i') || item.Shows('l')) return FxPlace::In;
	if (item.Shows('s')) return FxPlace::Sing;
	return FxPlace::Out;
}

int GetFxLength(FxItem const& item) {
	if (item.phase == FxItem::Whole) return 3;
	if (GetFxPlace(item) >= FxPlace::Line) return 0;
	int first = static_cast<int>(GetFxPlace(item)), last = item.Shows('o') ? 2 : item.Shows('s') ? 1 : first;
	return std::max(1, last - first + 1);
}

bool FxCollide(FxItem const& a, FxItem const& b) {
	int first = static_cast<int>(GetFxPlace(a)), second = static_cast<int>(GetFxPlace(b)), length = GetFxLength(a), other = GetFxLength(b);
	if (!length || !other) return first == second && GetFxPlace(a) == FxPlace::Line;
	return first < second + other && second < first + length;
}

void FillFxRows(std::vector<FxRow>& rows, std::vector<FxItem const *> const& items, int room) {
	auto shown = [&](char place) { return std::any_of(items.begin(), items.end(), [=](FxItem const *item) { return item->Shows(place); }); };
	auto more = MakeFillRows(shown('i'), shown('s'), shown('o'));
	if (room & FX_SHORT_END)
		for (auto& row : more) {
			ReplaceAll(row.text, "(\"syl2end\",0,0)", "(\"syl2end\",0,math.max(60-$ldur+$end,-60))");
			ReplaceAll(row.text, "(\"line\",0,0)", "(\"line\",0,-60)");
		}
	rows.insert(rows.begin(), more.begin(), more.end());
}

FxItem const *FxPiece::Item() const { return FxLibrary::Get().Find(id); }

std::vector<FxRow> FxPiece::Rows() const {
	auto item = Item();
	return item ? AdjustFxRows(item->rows, strength, colours) : std::vector<FxRow>();
}

std::string FxRecipe::Write() const {
	std::string ret;
	for (auto const& piece : pieces) {
		if (!ret.empty()) ret += '+';
		ret += piece.id;
		if (piece.strength != 1 || !piece.colours.empty()) ret += "~" + std::to_string(piece.strength);
		for (auto const& [from, to] : piece.colours) ret += "~" + from + to;
	}
	return ret;
}

FxRecipe FxRecipe::Read(std::string const& text) {
	FxRecipe ret;
	if (text.empty()) return ret;
	for (auto const& part : SplitBy(text, '+')) {
		auto fields = SplitBy(part, '~');
		FxPiece piece;
		piece.id = fields[0];
		if (fields.size() > 1) piece.strength = std::clamp(atoi(fields[1].c_str()), 0, 2);
		for (size_t i = 2; i < fields.size(); ++i)
			if (fields[i].size() == 12) piece.colours[fields[i].substr(0, 6)] = fields[i].substr(6);
		ret.pieces.push_back(std::move(piece));
	}
	return ret;
}

int FxRecipe::Put(FxPiece piece, int instead) {
	auto item = piece.Item();
	if (!item) return -1;
	if (instead >= 0 && instead < static_cast<int>(pieces.size())) pieces.erase(pieces.begin() + instead);
	std::erase_if(pieces, [&](FxPiece const& other) {
		auto old = other.Item();
		return !old || old == item || FxCollide(*item, *old);
	});
	// Always in the same order, so that the same pieces give the same effect
	auto rank = [](FxItem const& x) { return static_cast<int>(GetFxPlace(x)); };
	auto it = std::find_if(pieces.begin(), pieces.end(), [&](FxPiece const& other) { return rank(*other.Item()) > rank(*item); });
	return static_cast<int>(pieces.insert(it, std::move(piece)) - pieces.begin());
}

std::vector<FxRow> FxRecipe::Rows(bool fill, int room) const {
	std::vector<FxRow> rows;
	std::vector<FxItem const *> items;
	for (auto const& piece : pieces) {
		auto item = piece.Item();
		if (!item) continue;
		auto more = piece.Rows();
		if (room) item->origin == FxItem::Original ? HurryFxRows(more, room) : Cut(more, room);
		AddFxRows(rows, std::move(more));
		items.push_back(item);
	}
	if (fill && !rows.empty()) FillFxRows(rows, items, room);
	int n = 0;
	for (auto& row : rows) row.number = ++n;
	return rows;
}

/// The bundled effects appear within 450 ms before a line and disappear
/// within 450 ms after it. When one sentence follows right after another they
/// would be on top of each other for that long, so there both have to be
/// faster, and the old one has to go before the new one is there.
void HurryFxRows(std::vector<FxRow>& rows, int room) {
	bool late = room & FX_LATE_START, first = late || room & FX_SHORT_START, last = room & FX_SHORT_END;
	const std::string lead = late ? "-80" : "-200";
	for (auto& row : rows) {
		if (row.code) continue;
		auto& text = row.text;
		bool entrance = first && text.starts_with("!retime(\"start2syl\",-4"), exit = last && text.starts_with("!retime(\"syl2end\",0,4");
		if (first)
			ReplaceAll(text, "-450+math.min(($si-1)*40,$start)", lead + (late ? "+math.min(($si-1)*6,$start)" : "+math.min(($si-1)*18,$start)"));
		if (last) {
			ReplaceAll(text, "(\"syl2end\",0,450+($si-1)*35)", "(\"syl2end\",0,math.max(60-$ldur+$end,($si-1)*16-60))");
			ReplaceAll(text, "!$ldur-$end+($si-1)*35!", "!math.max(0,$ldur-$end+($si-1)*16-260)!");
			ReplaceAll(text, "!$ldur-$end+($si-1)*35+450!", "!math.max(60,$ldur-$end+($si-1)*16-60)!");
		}
		if (text.find("(\"start2syl\",-250,0)") != text.npos || text.find("(\"syl2end\",0,250)") != text.npos || text.find("(\"line\",-250,250)") != text.npos || text.find("(\"line\",0,250)") != text.npos || text.find(",$lend+250)") != text.npos) {
			if (first) {
				ReplaceAll(text, "$lstart-250", "$lstart" + lead);
				ReplaceAll(text, "(\"start2syl\",-250,0)", "(\"start2syl\"," + lead + ",0)");
				ReplaceAll(text, "(\"line\",-250,", "(\"line\"," + lead + ",");
				ReplaceAll(text, "\\fad(250,", late ? "\\fad(80," : "\\fad(200,");
				// Time before the first syllable
				ReplaceAll(text, "\\k25", late ? "\\k8" : "\\k20");
			}
			if (last) {
				ReplaceAll(text, ",$lend+250)", ",$lend-60)");
				ReplaceAll(text, "(\"syl2end\",0,250)", "(\"syl2end\",0,math.max(60-$ldur+$end,-60))");
				ReplaceAll(text, "(\"line\",-250,250)", "(\"line\",-250,-60)");
				ReplaceAll(text, "(\"line\"," + lead + ",250)", "(\"line\"," + lead + ",-60)");
				ReplaceAll(text, "(\"line\",0,250)", "(\"line\",0,-60)");
				ReplaceAll(text, ",250)", ",200)");
			}
		}
		if (!entrance && !exit) continue;
		for (std::string tag : {"\\t(", "\\fad(", "\\move("}) {
			// The other times of the end are already right
			if (exit && tag[1] != 'f') continue;
			for (size_t pos = 0; (pos = text.find(tag, pos)) != text.npos;) {
				size_t begin = pos += tag.size(), end = begin, depth = 1, args = 1;
				std::vector<size_t> starts{begin};
				for (; end < text.size(); ++end) {
					if (tag[1] == 't' && text[end] == '\\') break;
					if (text[end] == '(') ++depth;
					if (text[end] == ')' && !--depth) break;
					if (text[end] == ',' && depth == 1) starts.push_back(end + 1), ++args;
				}
				if (tag[1] == 'm') {
					if (args < 6) continue;
					begin = starts[4];
				}
				text.replace(begin, end - begin, Shorten(text.substr(begin, end - begin), late && entrance));
			}
		}
	}
}
