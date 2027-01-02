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
/// @file simple_model.cpp
/// @see simple_model.h

#include "simple_model.h"

#include "ass_dialogue.h"
#include "ass_file.h"
#include "ass_karaoke.h"
#include "ass_style.h"
#include "async_video_provider.h"
#include "auto4_base.h"
#include "compat.h"
#include "dialog_karaoke_match.h"
#include "dialog_listen.h"
#include "fx_apply.h"
#include "fx_library.h"
#include "fx_meeting.h"
#include "fx_params.h"
#include "fx_recipe.h"
#include "fx_title.h"
#include "include/aegisub/context.h"
#include "karaoke_auto.h"
#include "font_picker.h"
#include "karaoke_split.h"
#include "listen/listen.h"
#include "lyrics_import.h"
#include "options.h"
#include "project.h"
#include "selection_controller.h"
#include "song_beats.h"
#include "video_controller.h"

#include <libaegisub/ass/karaoke.h>
#include <libaegisub/format.h>
#include <libaegisub/split.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>
#include <set>
#include <wx/intl.h>

const char *const simple_effect_key = "aegisub-fx-effect";

namespace {
/// Style of the translations
constexpr const char *second_style = "翻译";
/// Extradata of a line: what was chosen for it, and how it was before it got its effect
constexpr const char *source_key = "aegisub-fx-source";
/// On the first line of a title: what it depends on, and what it shows
constexpr const char *title_key = "aegisub-fx-title";
/// Effect for translations, as nobody sings them
constexpr const char *quiet_effect = "p1";
constexpr int everything = AssFile::COMMIT_STYLES | AssFile::COMMIT_DIAG_ADDREM | AssFile::COMMIT_DIAG_FULL;

std::vector<std::string> SplitBy(std::string const& text, char separator) {
	std::vector<std::string> ret;
	agi::Split(ret, text, separator);
	return ret;
}

/// How a line looked at some point
struct Look {
	std::string style, text;
	std::array<int, 3> margin{};

	Look() = default;
	explicit Look(AssDialogue const& line) : style(line.Style), text(line.Text), margin(line.Margin) { }
	bool operator==(Look const&) const = default;
	void Apply(AssDialogue& line) const { line.Style = style; line.Text = text; line.Margin = margin; }
};

/// The source_key entry of a line
struct Record {
	int id = 0; ///< All rows of a line which had to be split for its effect have the same one
	Look before, after;
	bool finished = false; ///< Is there something in after?

	std::string Write() const {
		std::string ret = std::to_string(id);
		auto add = [&](Look const& look) {
			ret += agi::format("\t%d\t%d\t%d\t%s\t%s", look.margin[0], look.margin[1], look.margin[2], look.style, look.text);
		};
		add(before);
		if (finished) add(after);
		return ret;
	}

	static Record Read(std::string const& text) {
		Record ret;
		auto fields = SplitBy(text, '\t');
		auto get = [&](size_t n, Look& look) {
			if (fields.size() < n + 5) return false;
			for (int i = 0; i < 3; ++i) look.margin[i] = atoi(fields[n + i].c_str());
			look.style = fields[n + 3];
			look.text = fields[n + 4];
			return true;
		};
		ret.id = atoi(fields[0].c_str());
		get(1, ret.before);
		ret.finished = get(6, ret.after);
		return ret;
	}
};

std::string FromPeople(wxString text) {
	text.Replace(wxString::FromUTF8(" ⏎ "), "\\N");
	text.Replace(wxString::FromUTF8("⏎"), "\\N");
	text.Replace("\n", "\\N");
	// Braces would hide the text
	text.Replace("{", "(");
	text.Replace("}", ")");
	return from_wx(text.Strip(wxString::both));
}

/// Replace the text of a line and keep the tags in front of it
void SetText(AssDialogue& line, wxString const& text) {
	std::string old = line.Text, tags;
	if (!HasKaraoke(old))
		while (!old.empty() && old[0] == '{') {
			auto end = old.find('}');
			if (end == old.npos) break;
			tags += old.substr(0, end + 1);
			old.erase(0, end + 1);
		}
	line.Text = tags + FromPeople(text);
}

/// Break the parts of a text which players show outside of the picture
/// @param[out] stuck There is something which can't be broken
std::string BreakWide(AssStyle const& look, std::string text, double width, double wanted_width, bool& stuck) {
	static const std::string never_first = "，。、！？；：）」』】》〉”’…—～·ー々ぁぃぅぇぉっゃゅょァィゥェォッャュョ,.!?;:)";
	static const std::string never_last = "（「『【《〈“‘(";
	AssStyle style(look);
	auto measure = [&](std::string const& str) {
		double w = 0, h, d, e;
		Automation4::CalculateTextExtents(&style, str, w, h, d, e);
		return w;
	};
	// Find the first thing between blanks which is too wide
	size_t at = 0;
	for (int rounds = 0; at < text.size() && rounds < 1000; ++rounds) {
		struct Char { std::string text; size_t end; };
		std::vector<Char> chars;
		std::string all;
		while (at < text.size()) {
			if (text[at] == '{') {
				if (auto end = text.find('}', at); end != text.npos) {
					at = end + 1;
					continue;
				}
			}
			if (text[at] == ' ') {
				++at;
				break;
			}
			if (text[at] == '\\' && at + 1 < text.size() && strchr("Nnh", text[at + 1])) {
				at += 2;
				break;
			}
			auto c = static_cast<unsigned char>(text[at]);
			size_t length = std::min<size_t>(c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1, text.size() - at);
			chars.push_back({text.substr(at, length), at + length});
			all += chars.back().text;
			at += length;
		}
		double w = all.empty() ? 0 : measure(all);
		if (w <= width) continue;

		double wanted = w / std::ceil(w / wanted_width), best = 0;
		size_t place = 0, rest = 0;
		std::string before;
		for (size_t i = 1; i < chars.size(); ++i) {
			auto const& last = chars[i - 1].text, next = chars[i].text;
			before += last;
			auto is_wide = [](std::string const& c) { return c.size() == 4 || (c.size() == 3 && static_cast<unsigned char>(c[0]) >= 0xE3); };
			if ((!is_wide(last) && !is_wide(next)) || never_first.find(next) != never_first.npos || never_last.find(last) != never_last.npos) continue;
			double here = measure(before);
			if (here > wanted_width) break;
			// It's nicer after a comma
			double distance = std::abs(here - wanted) - (never_first.find(last) != never_first.npos ? wanted_width / 5 : 0);
			if (place && distance >= best) continue;
			best = distance;
			place = chars[i - 1].end;
			rest = place + 2;
		}
		if (!place) {
			stuck = true;
			continue;
		}
		text.insert(place, "\\N");
		at = rest;
	}
	return text;
}

/// Take the tags away which the second row of a line got to start at its time
/// @param time How long the rows before it take, in hundredths of seconds
std::string WithoutLead(std::string text, int time, std::string const& first) {
	while (text.compare(0, 2, "{\\") == 0) {
		auto end = text.find('}');
		if (end == text.npos) break;
		auto block = text.substr(0, end + 1);
		int length = 0;
		char last = 0;
		if (time > 0 && sscanf(block.c_str(), "{\\k%d%c", &length, &last) == 2 && last == '}') {
			if (length > time) return agi::format("{\\k%d}", length - time) + text.substr(end + 1);
			time -= length;
		}
		else if (block.compare(0, 5, "{\\fad") || first.find(block) == first.npos) break;
		text.erase(0, end + 1);
	}
	return text;
}

int KaraokeLength(std::string const& text) {
	int ret = 0;
	for (size_t at = 0; at + 2 < text.size(); ++at) {
		if (text[at] != '\\' || (text[at + 1] | 0x20) != 'k') continue;
		at += 2;
		if (text[at] == 'f' || text[at] == 'o') ++at;
		ret += atoi(text.c_str() + at);
	}
	return ret;
}
}

wxString GetPlainText(AssDialogue const& line) {
	wxString text = to_wx(line.GetStrippedText());
	text.Replace("\\N", wxString::FromUTF8(" ⏎ "));
	text.Replace("\\n", " ");
	text.Replace("\\h", " ");
	return text.Strip(wxString::both);
}

std::string GetNiceFont() {
	static const std::string name = [] {
		for (auto font : {"Microsoft YaHei", "微软雅黑", "SimHei", "黑体", "Noto Sans CJK SC", "Source Han Sans SC", "PingFang SC"})
			if (IsFontInstalled(font)) return std::string(font);
		return std::string("Microsoft YaHei");
	}();
	return name;
}

// ---------------------------------------------------------- SimpleEffect

std::string SimpleEffect::Write() const {
	if (id.empty()) return "";
	auto ret = agi::format("%s\t%d\t%d\t%d", id, strength, seed, second ? 1 : 0);
	for (auto const& [from, to] : colours) ret += "\t" + from + to;
	return ret;
}

SimpleEffect SimpleEffect::Read(std::string const& text) {
	SimpleEffect ret;
	auto fields = SplitBy(text, '\t');
	if (fields.size() < 4) return ret;
	ret.id = fields[0];
	ret.strength = atoi(fields[1].c_str());
	ret.seed = atoi(fields[2].c_str());
	ret.second = fields[3] == "1";
	for (size_t i = 4; i < fields.size(); ++i)
		if (fields[i].size() == 12) ret.colours[fields[i].substr(0, 6)] = fields[i].substr(6);
	return ret;
}

FxRecipe SimpleEffect::Recipe() const {
	if (id.empty()) return {};
	FxRecipe recipe;
	if (id[0] == '=') recipe = FxRecipe::Read(id.substr(1));
	else if (auto item = FxLibrary::Get().Find(id)) recipe = FxRecipe::Read(item->recipe.empty() ? id : item->recipe);
	for (auto& piece : recipe.pieces) {
		if (strength != 1) piece.strength = strength;
		for (auto const& [from, to] : colours) piece.colours[from] = to;
	}
	return recipe;
}

std::vector<FxRow> SimpleEffect::Rows(int room) const {
	if (!id.empty() && id[0] == '=') return Recipe().Rows(true, room);
	auto item = FxLibrary::Get().Find(id);
	if (!item) return {};
	auto rows = AdjustFxRows(item->rows, strength, colours);
	if (room) {
		if (item->origin == FxItem::Original) HurryFxRows(rows, room);
		else if (!(room & FX_FORMER)) ShortenFxRows(rows, room, true);
	}
	int n = 0;
	for (auto& row : rows) row.number = ++n;
	return rows;
}

// ----------------------------------------------------------- SimpleModel

SimpleModel::SimpleModel(agi::Context *c)
: c(c)
{
	BindConnection(c->ass->AddCommitListener([this](int type, AssDialogue const*) { OnCommit(type); }));
	BindConnection(c->selectionController->AddActiveLineListener([this](AssDialogue *) { OnActiveLine(); }));

	Reset();
	Collect();
	OnActiveLine();
}

SimpleModel::~SimpleModel() { }

void SimpleModel::Reset() {
	regenerate = false;

	// Forget what was known about lines which have been changed in the
	// professional view since then
	std::set<std::string> changed;
	std::set<std::pair<std::string, std::string>> checked;
	auto describe = [](std::vector<FxRow> const& rows) {
		std::vector<std::string> ret;
		for (auto const& row : rows) {
			// Not everything is written into the file as it is in the library
			AssDialogue line(row.ToAss("Default"));
			ret.push_back(line.Effect.get() + "\n" + (song::HasBeats(line.Text) ? "" : line.Text.get()));
		}
		return ret;
	};
	constexpr int rooms[] = {0, FX_SHORT_START, FX_SHORT_END, FX_SHORT, FX_SHORT | FX_FORMER, FX_LATE_START, FX_LATE_START | FX_SHORT_END,
		FX_LATE_START | FX_SHORT_START, FX_LATE_START | FX_SHORT};
	// Translations don't know what was chosen, and have the same effect or a quiet one
	std::set<std::vector<std::string>> known;
	auto add = [&](SimpleEffect const& effect) {
		for (int room : rooms) known.insert(describe(effect.Rows(room)));
	};
	for (auto& line : c->ass->Events) {
		if (!line.Comment || GetExtra(line, source_key).empty()) continue;
		auto chosen = GetExtra(line, simple_effect_key);
		if (!chosen.empty() && checked.insert({"", chosen}).second) add(SimpleEffect::Read(chosen));
	}
	SimpleEffect quiet;
	quiet.id = quiet_effect;
	add(quiet);
	for (auto& line : c->ass->Events) {
		if (!line.Comment || GetExtra(line, source_key).empty()) continue;
		auto chosen = GetExtra(line, simple_effect_key);
		if (!checked.insert({line.Style, chosen}).second) continue;
		auto effect = SimpleEffect::Read(chosen);
		auto found = describe(GetFileRows(c, line.Style, true));
		if (effect.id.empty() ? !known.count(found) : std::none_of(std::begin(rooms), std::end(rooms), [&](int room) { return found == describe(effect.Rows(room)); }))
			changed.insert(line.Style);
	}
	if (changed.empty()) return;
	for (auto& line : c->ass->Events)
		if (line.Comment && changed.count(line.Style) && IsFxLine(line)) {
			SetExtra(line, source_key, "");
			SetExtra(line, simple_effect_key, "");
		}
}

std::string SimpleModel::GetExtra(AssDialogue const& line, std::string const& key) const {
	if (line.ExtradataIds.get().empty()) return "";
	for (auto const& entry : c->ass->GetExtradata(line.ExtradataIds))
		if (entry.key == key) return entry.value;
	return "";
}

void SimpleModel::SetExtra(AssDialogue& line, std::string const& key, std::string const& value) {
	if (value.empty() && line.ExtradataIds.get().empty()) return;
	std::vector<uint32_t> ids;
	for (auto const& entry : c->ass->GetExtradata(line.ExtradataIds))
		if (entry.key != key) ids.push_back(entry.id);
	if (!value.empty()) ids.push_back(c->ass->AddExtradata(key, value));
	std::sort(ids.begin(), ids.end());
	line.ExtradataIds = ids;
}

std::string SimpleModel::BaseStyle(AssDialogue const& line) const {
	if (auto text = GetExtra(line, source_key); !text.empty()) {
		auto record = Record::Read(text);
		if (!record.before.style.empty()) return record.before.style;
	}
	return FxBaseStyle(line.Style);
}

std::string SimpleModel::Join(std::vector<AssDialogue *> const& rows) const {
	std::string ret = rows.front()->Text;
	if (rows.size() == 1) return ret;
	AssDialogue before;
	before.Text = Record::Read(GetExtra(*rows.front(), source_key)).before.text;
	// It was too long if nobody has asked for several rows
	bool wanted = before.GetStrippedText().find("\\N") != std::string::npos;
	for (size_t i = 1; i < rows.size(); ++i) {
		AssDialogue above, below;
		above.Text = ret;
		below.Text = WithoutLead(rows[i]->Text, KaraokeLength(ret), ret);
		auto end = above.GetStrippedText(), start = below.GetStrippedText();
		if (wanted) ret += "\\N";
		// Chinese has no blanks between words
		else if (!end.empty() && !start.empty() && static_cast<unsigned char>(end.back()) < 0x80 && static_cast<unsigned char>(start[0]) < 0xE3) ret += " ";
		ret += below.Text;
	}
	return ret;
}

void SimpleModel::Collect() {
	sentences.clear();
	std::map<int, std::vector<AssDialogue *>> groups;
	for (auto& line : c->ass->Events)
		if (line.Comment && IsFxLine(line))
			if (auto text = GetExtra(line, source_key); !text.empty()) groups[atoi(text.c_str())].push_back(&line);
	std::set<int> seen;
	std::string last_style;
	for (auto& line : c->ass->Events) {
		if (!IsFxLine(line)) continue;
		std::string whole = line.Text;
		if (line.Comment) {
			// The other rows of a line which was split for its effect
			if (auto source = GetExtra(line, source_key); !source.empty()) {
				int id = atoi(source.c_str());
				if (!seen.insert(id).second) continue;
				whole = Join(groups[id]);
			}
		}
		AssDialogue all;
		all.Text = whole;
		auto text = GetPlainText(all);
		if (text.empty()) continue;
		auto style = BaseStyle(line);
		if (!sentences.empty()) {
			auto& last = sentences.back();
			if (!last.second && last.start == line.Start && last.end == line.End && style != last_style && (last.IsTimed() || style == second_style)) {
				last.second = &line;
				last.second_text = text;
				continue;
			}
		}
		sentences.push_back({&line, nullptr, line.Start, line.End, text, "", whole});
		last_style = style;
	}

	// The translations may also be in a block after all of the other lines
	std::map<std::pair<int, int>, size_t> times;
	std::vector<Sentence> ret;
	for (auto& sentence : sentences) {
		auto [it, added] = times.try_emplace({sentence.start, sentence.end}, ret.size());
		if (!added && sentence.IsTimed() && !sentence.second && !ret[it->second].second && BaseStyle(*sentence.main) != BaseStyle(*ret[it->second].main)) {
			ret[it->second].second = sentence.main;
			ret[it->second].second_text = sentence.text;
			continue;
		}
		ret.push_back(std::move(sentence));
	}
	sentences = std::move(ret);
	current = std::min<int>(current, sentences.size() - 1);
}

void SimpleModel::OnCommit(int type) {
	if (busy) return;
	// Another file, or undo
	if (type == AssFile::COMMIT_NEW) Reset();
	auto active = c->selectionController->GetActiveLine();
	Collect();
	// After undo the active line is set a bit later
	for (size_t i = 0; i < sentences.size(); ++i)
		if (sentences[i].main == active || sentences[i].second == active) current = i;
	if (current < 0 && !sentences.empty()) current = 0;
	AnnounceChange();
}

void SimpleModel::OnActiveLine() {
	if (busy) return;
	auto active = c->selectionController->GetActiveLine();
	for (size_t i = 0; i < sentences.size(); ++i) {
		if (sentences[i].main != active && sentences[i].second != active) continue;
		if (current == static_cast<int>(i)) return;
		current = i;
		AnnounceCurrent();
		return;
	}
	if (current < 0 && !sentences.empty()) current = 0;
}

void SimpleModel::SetCurrent(int n) {
	if (n < 0 || n >= static_cast<int>(sentences.size())) return;
	bool changed = n != current;
	current = n;
	auto line = sentences[n].main;
	if (c->selectionController->GetActiveLine() != line) {
		busy = true;
		c->selectionController->SetSelectionAndActive({line}, line);
		busy = false;
	}
	if (changed) AnnounceCurrent();
}

int SimpleModel::Find(int ms) const {
	for (size_t i = 0; i < sentences.size(); ++i)
		if (sentences[i].IsTimed() && sentences[i].start <= ms && ms < sentences[i].end) return i;
	return -1;
}

bool SimpleModel::IsBilingual() const {
	return std::any_of(sentences.begin(), sentences.end(), [](Sentence const& s) { return s.second; });
}

int SimpleModel::CountUntimed() const {
	return std::count_if(sentences.begin(), sentences.end(), [](Sentence const& s) { return !s.IsTimed(); });
}

int SimpleModel::GetEnd() const {
	int ret = 0;
	for (auto const& s : sentences) ret = std::max(ret, s.end);
	return ret;
}

void SimpleModel::Remove(std::function<bool (AssDialogue const&)> const& which) {
	c->ass->Events.remove_and_dispose_if(which, [&](AssDialogue *line) { removed.emplace_back(line); });
}

void SimpleModel::Plain() {
	std::set<std::string> styles;
	std::set<AssDialogue const*> rows;
	// Lines which were split for their effect
	std::map<int, std::vector<AssDialogue *>> groups;
	for (auto& line : c->ass->Events)
		if (auto text = GetExtra(line, source_key); line.Comment && !text.empty()) groups[atoi(text.c_str())].push_back(&line);
	for (auto& line : c->ass->Events) {
		auto text = GetExtra(line, source_key);
		if (text.empty()) continue;
		auto record = Record::Read(text);
		if (line.Comment) {
			styles.insert(line.Style);
			auto const& group = groups[record.id];
			if (group.front() != &line) {
				rows.insert(&line);
				continue;
			}
			bool changed = false;
			for (size_t i = 1; i < group.size(); ++i) {
				auto other = Record::Read(GetExtra(*group[i], source_key));
				// Older versions only knew how the first one was
				changed = changed || !(other.after == record.after || other.after == Look(*group[i]));
			}
			if (group.size() > 1 && record.finished && (changed || !(record.after == Look(line)))) {
				// Something was changed in the professional view
				record.before.text = Join(group);
				record.finished = false;
			}
		}
		if (!record.finished || record.after == Look(line)) record.before.Apply(line);
		line.Comment = false;
		line.Effect = "";
		SetExtra(line, source_key, "");
	}
	Remove([&](AssDialogue const& line) {
		return rows.count(&line) || (styles.count(line.Style) && (IsFxGenerated(line) || IsStudioTemplate(line)));
	});
	// Copies of styles which were only needed for the effect
	for (auto const& line : c->ass->Events) styles.erase(line.Style);
	c->ass->Styles.remove_and_dispose_if([&](AssStyle const& style) {
		return styles.count(style.name) && FxBaseStyle(style.name) != style.name;
	}, [](AssStyle *style) { delete style; });

	// Effects which were not made here
	if (std::any_of(c->ass->Events.begin(), c->ass->Events.end(), [](AssDialogue const& line) { return IsFxGenerated(line); })) {
		regenerate = true;
		Remove([](AssDialogue const& line) { return IsFxGenerated(line); });
		for (auto& line : c->ass->Events) {
			if (!line.Comment || !IsFxLine(line)) continue;
			line.Comment = false;
			line.Effect = "";
		}
	}
}

std::string SimpleModel::TimeSyllables(AssDialogue const& line, bool *guessed) const {
	auto text = GetKnownKaraoke(c, line);
	if (guessed) *guessed = text.empty();
	if (text.empty()) text = KaraokeBySound(line, c->project->AudioProvider());
	if (!text.empty()) return text;
	auto syllables = GetSyllables(line);
	return MakeKaraoke(syllables, EvenDurations(syllables, line.End - line.Start, true));
}

bool SimpleModel::Meeting::IsClash() const { return Overlap() > fx_crossfade; }

std::vector<SimpleModel::Meeting> SimpleModel::Meetings() const {
	std::vector<int> order;
	for (size_t i = 0; i < sentences.size(); ++i)
		if (sentences[i].IsTimed()) order.push_back(static_cast<int>(i));
	std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return sentences[a].start < sentences[b].start; });
	// It only has to be measured once for sentences of about the same length
	static std::map<std::string, FxReach> known;
	auto reach = [&](int n) {
		auto effect = GetEffect(n);
		if (effect.id.empty()) return FxReach();
		size_t syllables = (GetSyllables(*sentences[n].main).size() + 3) / 4 * 4;
		auto key = effect.Write() + "\n" + std::to_string(syllables);
		auto it = known.find(key);
		if (it == known.end()) it = known.emplace(key, GetNaturalFxReach(effect.Rows(), effect.seed, syllables)).first;
		return it->second;
	};
	std::vector<Meeting> ret;
	for (size_t i = 0; i < order.size(); ++i) {
		auto const& before = sentences[order[i]];
		for (size_t j = i + 1; j < order.size(); ++j) {
			auto const& after = sentences[order[j]];
			int gap = after.start - before.end;
			// Somebody else who talks at the same time has another place
			if (gap < -200) continue;
			if (gap > 5000) break;
			auto first = reach(order[i]), second = reach(order[j]);
			if (!GetEffect(order[i]).id.empty() || !GetEffect(order[j]).id.empty())
				ret.push_back({order[i], order[j], gap, first.tail, second.lead, GetFxGiveWay(c, *before.main)});
			break;
		}
	}
	return ret;
}

std::vector<SimpleModel::Meeting> SimpleModel::Clashes() const {
	auto ret = Meetings();
	std::erase_if(ret, [](Meeting const& meeting) { return !meeting.IsClash(); });
	return ret;
}

void SimpleModel::SetMeeting(int before, FxGiveWay choice) { SetFxGiveWay(c, *sentences[before].main, choice); }

void SimpleModel::SetSecondKaraoke(int n, std::string const& text) {
	if (sentences[n].second) SetExtra(*sentences[n].second, known_karaoke_key, text);
}

std::string SimpleModel::GetSecondKaraoke(int n) const { return sentences[n].second ? GetKnownKaraoke(c, *sentences[n].second) : ""; }

std::string SimpleModel::GetMainKaraoke(int n, bool& guessed) const {
	guessed = false;
	if (HasKaraoke(sentences[n].whole)) return sentences[n].whole;
	return TimeSyllables(*sentences[n].main, &guessed);
}

bool SimpleModel::MakeEffects(wxWindow *parent) {
	error.clear();
	bool templates = false, generated = false;
	for (auto const& line : c->ass->Events) {
		templates = templates || IsFxTemplate(line);
		generated = generated || IsFxGenerated(line);
	}
	if (regenerate && templates && !generated) {
		auto result = RegenerateFx(c, parent, false);
		if (!result.ok) {
			error = result.error;
			return false;
		}
	}
	regenerate = false;

	struct Job {
		SimpleEffect effect;
		int room;
		std::vector<AssDialogue *> lines;
	};
	std::vector<Job> jobs;
	auto add = [&](SimpleEffect effect, int room, AssDialogue *line) {
		effect.second = false;
		auto it = std::find_if(jobs.begin(), jobs.end(), [&](Job const& job) { return job.effect == effect && job.room == room; });
		if (it == jobs.end()) it = jobs.insert(it, Job{effect, room, {}});
		it->lines.push_back(line);
	};
	Collect();
	// Is there another sentence shortly before or after this one? The bundled
	// effects can be faster without losing anything, others only if people want it.
	std::vector<int> decided(sentences.size()), automatic(sentences.size());
	for (auto const& meeting : Meetings()) {
		if (meeting.choice != FxGiveWay::NOBODY_ASKED && meeting.IsClash()) {
			decided[meeting.before] |= GetFxRoom(meeting.choice, meeting.tail, meeting.lead, meeting.gap, false);
			decided[meeting.after] |= GetFxRoom(meeting.choice, meeting.tail, meeting.lead, meeting.gap, true);
		}
		else if (meeting.gap <= 700) {
			automatic[meeting.before] |= FX_SHORT_END;
			automatic[meeting.after] |= FX_SHORT_START;
		}
	}
	auto room = [&](SimpleEffect const& effect, size_t n) {
		auto item = effect.id[0] == '=' ? nullptr : FxLibrary::Get().Find(effect.id);
		return decided[n] | (item && item->origin != FxItem::Original ? 0 : automatic[n]);
	};
	std::vector<std::pair<AssDialogue *, AssDialogue *>> translations; ///< Which have to follow their original
	for (size_t i = 0; i < sentences.size(); ++i) {
		auto const& s = sentences[i];
		auto effect = GetEffect(i);
		if (!s.IsTimed() || s.main->Comment || effect.id.empty()) continue;
		add(effect, room(effect, i), s.main);
		if (!s.second || s.second->Comment) continue;
		if (!effect.second) {
			effect = SimpleEffect();
			effect.id = quiet_effect;
		}
		else
			translations.emplace_back(s.main, s.second);
		add(effect, room(effect, i), s.second);
	}
	if (jobs.empty()) return true;
	// What is nearest to the edge stays there, and the other language makes room for it
	auto margin = [&](Job const& job) {
		auto style = c->ass->GetStyle(job.lines.front()->Style);
		return style ? style->Margin[2] : 0;
	};
	std::stable_sort(jobs.begin(), jobs.end(), [&](Job const& a, Job const& b) { return margin(a) < margin(b); });

	// Lines without an effect may have to make room, so everything is remembered
	for (auto& line : c->ass->Events) {
		if (!IsFxLine(line) || line.Comment) continue;
		Record record;
		record.id = line.Id;
		record.before = Look(line);
		SetExtra(line, source_key, record.Write());
	}
	// Every character of a translation lights up together with what it means
	for (auto [main, second] : translations) {
		if (HasKaraoke(second->Text)) continue;
		if (!HasKaraoke(main->Text)) main->Text = TimeSyllables(*main);
		auto known = GetKnownKaraoke(c, *second);
		second->Text = known.empty() ? MatchKaraoke(main->Text, second->Text) : known;
	}
	for (auto const& job : jobs) {
		for (auto line : job.lines)
			if (!HasKaraoke(line->Text)) line->Text = TimeSyllables(*line);
		auto result = ApplyFx(c, job.lines, job.effect.Rows(job.room), job.effect.seed, parent, false);
		if (result.ok) continue;
		error = result.cancelled ? "" : result.error.empty() ? "?" : result.error;
		Plain();
		return false;
	}
	for (auto& line : c->ass->Events) {
		auto text = GetExtra(line, source_key);
		if (text.empty()) continue;
		auto record = Record::Read(text);
		if (record.finished) continue;
		record.after = Look(line);
		record.finished = true;
		SetExtra(line, source_key, !line.Comment && record.before == record.after ? "" : record.Write());
	}
	return true;
}

void SettleEffects(agi::Context *c) {
	if (!OPT_GET("App/Simple")->GetBool()) SimpleModel(c).Settle(c->parent);
}

int SimpleModel::Change(wxString const& name, std::function<void ()> const& work, wxWindow *effects, int merge) {
	busy = true;
	int keep = current;
	auto find = [&](AssDialogue *line) {
		for (size_t i = 0; i < sentences.size(); ++i)
			if (sentences[i].main == line) return static_cast<int>(i);
		return -1;
	};
	auto line = current >= 0 && current < static_cast<int>(sentences.size()) ? sentences[current].main : nullptr;
	song::KeepBeats(c);
	Plain();
	Collect();
	current = keep < static_cast<int>(sentences.size()) ? keep : -1;
	work();
	if (effects) MakeEffects(effects);
	Collect();
	WriteTitle(GetTitle());
	current = find(line);
	if (current < 0 && !sentences.empty()) current = std::clamp<int>(keep, 0, sentences.size() - 1);

	if (c->ass->Events.empty()) {
		auto empty = new AssDialogue;
		empty->End = 0;
		c->ass->Events.push_back(*empty);
	}
	int id = last_commit = c->ass->Commit(name, everything, merge);
	last_name = name;
	auto active = current >= 0 ? sentences[current].main : &c->ass->Events.front();
	c->selectionController->SetSelectionAndActive({active}, active);
	removed.clear();
	busy = false;
	AnnounceChange();
	return id;
}

bool SimpleModel::Settle(wxWindow *parent) {
	error.clear();
	bool needed = regenerate;
	for (size_t i = 0; i < sentences.size() && !needed; ++i)
		needed = sentences[i].IsTimed() && !sentences[i].main->Comment && !GetEffect(i).id.empty();
	if (!needed) return true;
	busy = true;
	int keep = current;
	bool ok = MakeEffects(parent);
	Collect();
	current = std::min<int>(keep, sentences.size() - 1);
	last_commit = c->ass->Commit(last_name.empty() ? _("apply effect") : last_name, everything, last_commit);
	auto active = current >= 0 ? sentences[current].main : &c->ass->Events.front();
	c->selectionController->SetSelectionAndActive({active}, active);
	removed.clear();
	busy = false;
	AnnounceChange();
	return ok;
}

void SimpleModel::SetTime(int n, int start, int end) {
	auto& s = sentences[n];
	start = std::max(0, start);
	end = std::max(start, end);
	for (auto line : {s.main, s.second}) {
		if (!line) continue;
		auto words = GetKnownKaraoke(c, *line);
		int old_start = line->Start, old_end = line->End;
		line->Start = start;
		line->End = end;
		if (old_end <= old_start) continue;
		line->Text = FitKaraoke(*line, old_start, old_end);
		if (words.empty()) continue;
		AssDialogue timed(*line);
		timed.Text = words;
		SetExtra(*line, known_karaoke_key, FitKaraoke(timed, old_start, old_end));
	}
	s.start = s.main->Start;
	s.end = s.main->End;
}

std::vector<hearing::Line> SimpleModel::ToListen() const {
	std::vector<hearing::Line> ret;
	for (auto const& s : sentences) {
		AssDialogue line(*s.main);
		line.Text = s.whole;
		ret.emplace_back().syllables = GetSyllables(line);
	}
	return ret;
}

void SimpleModel::SetHeard(int n, hearing::Line const& line, bool keep) {
	if (!keep) SetTime(n, line.start, line.end);
	auto exact = line;
	// The file only has hundredths of seconds
	exact.start = sentences[n].start;
	exact.end = sentences[n].end;
	// What was matched to the old times doesn't fit any more
	if (sentences[n].second) SetExtra(*sentences[n].second, known_karaoke_key, "");
	// Without an effect nobody wants to see it
	SetExtra(*sentences[n].main, known_karaoke_key, MakeKaraoke(exact));
}

int SimpleModel::CountTooWide(bool second, bool& stuck) const {
	int ret = 0;
	auto style = GetStyle(second);
	double width = c->ass->GetScriptInfoAsInt("PlayResX");
	if (!style || width <= 0) return 0;
	for (size_t i = 0; i < sentences.size(); ++i) {
		auto text = FromPeople(second ? sentences[i].second_text : sentences[i].text);
		bool this_one = false;
		bool changed = BreakWide(*style, text, width * .97, width - style->Margin[0] - style->Margin[1], this_one) != text;
		if (this_one || (changed && GetEffect(i).id.empty())) ++ret;
		stuck = stuck || this_one;
	}
	return ret;
}

void SimpleModel::BreakTooWide(bool second) {
	auto style = GetStyle(second);
	double width = c->ass->GetScriptInfoAsInt("PlayResX");
	if (!style) return;
	bool stuck = false;
	for (size_t i = 0; i < sentences.size(); ++i) {
		auto line = second ? sentences[i].second : sentences[i].main;
		if (line && GetEffect(i).id.empty())
			line->Text = BreakWide(*style, line->Text, width * .97, width - style->Margin[0] - style->Margin[1], stuck);
	}
}

void SimpleModel::RemoveSentence(int n) {
	auto s = sentences[n];
	Remove([&](AssDialogue const& line) { return &line == s.main || &line == s.second; });
	sentences.erase(sentences.begin() + n);
}

bool SimpleModel::SetTexts(std::vector<std::pair<wxString, wxString>> const& texts, bool bilingual, int *merge) {
	std::vector<std::pair<wxString, wxString>> old;
	for (auto const& s : sentences) old.emplace_back(s.text, s.second_text);
	if (old == texts) return false;

	// Longest common part, so that everything which stays keeps its time
	size_t n = old.size(), m = texts.size(), head = 0, tail = 0;
	while (head < n && head < m && old[head] == texts[head]) ++head;
	while (tail < n - head && tail < m - head && old[n - 1 - tail] == texts[m - 1 - tail]) ++tail;
	size_t a = n - head - tail, b = m - head - tail;
	std::vector<std::pair<size_t, size_t>> same; // numbers in old and texts
	if (a && b && a * b < 4000000) {
		std::vector<std::vector<int>> length(a + 1, std::vector<int>(b + 1));
		auto equal = [&](size_t i, size_t k) { return old[head + i].first == texts[head + k].first; };
		for (size_t i = a; i-- > 0;)
			for (size_t k = b; k-- > 0;)
				length[i][k] = equal(i, k) ? length[i + 1][k + 1] + 1 : std::max(length[i + 1][k], length[i][k + 1]);
		for (size_t i = 0, k = 0; i < a && k < b;) {
			if (equal(i, k)) same.emplace_back(head + i++, head + k++);
			else if (length[i + 1][k] >= length[i][k + 1]) ++i;
			else ++k;
		}
	}
	same.emplace_back(n - tail, m - tail);

	int id = Change(_("change the text"), [&] {
		std::string main_style = sentences.empty() ? "" : sentences.front().main->Style.get();
		if (main_style.empty()) {
			auto style = GetStyle(false);
			main_style = style ? style->name : "Default";
		}
		if (bilingual && !c->ass->GetStyle(second_style) && !IsBilingual()) {
			// The translation is smaller and below the sentence
			auto first = c->ass->GetStyle(main_style);
			auto style = first ? new AssStyle(*first) : new AssStyle;
			style->name = second_style;
			style->fontsize = std::round(style->fontsize * .6);
			style->outline_w = std::round(style->outline_w * 7) / 10;
			if (first) {
				first->Margin[2] += static_cast<int>(style->fontsize * 1.35);
				first->UpdateData();
			}
			style->UpdateData();
			c->ass->Styles.push_back(*style);
		}

		// Lines after which new ones are put
		AssDialogue *after = nullptr;
		auto insert = [&](AssDialogue *line) {
			auto& events = c->ass->Events;
			events.insert(after ? std::next(events.iterator_to(*after)) : events.begin(), *line);
			after = line;
		};
		auto lines = sentences;
		std::set<AssDialogue const*> gone;
		auto set = [&](Sentence s, std::pair<wxString, wxString> const& text) {
			if (!s.main) {
				s.main = new AssDialogue;
				s.main->Start = s.main->End = 0;
				s.main->Style = main_style;
				insert(s.main);
				s.main->Text = FromPeople(text.first);
			}
			else if (s.text != text.first)
				SetText(*s.main, text.first);
			after = s.main;
			if (text.second.empty()) {
				if (s.second) gone.insert(s.second);
				return;
			}
			if (!s.second) {
				s.second = new AssDialogue;
				s.second->Start = s.main->Start;
				s.second->End = s.main->End;
				s.second->Style = second_style;
				insert(s.second);
				s.second->Text = FromPeople(text.second);
			}
			else {
				if (s.second_text != text.second) SetText(*s.second, text.second);
				// It can be somewhere else in the file
				if (std::next(c->ass->Events.iterator_to(*s.main)) == c->ass->Events.iterator_to(*s.second)) after = s.second;
			}
		};

		if (head) after = lines[head - 1].second ? lines[head - 1].second : lines[head - 1].main;
		size_t i = head, k = head;
		for (auto [next_i, next_k] : same) {
			for (; i < next_i && k < next_k; ++i, ++k) set(lines[i], texts[k]);
			for (; k < next_k; ++k) set({}, texts[k]);
			for (; i < next_i; ++i) gone.insert(lines[i].main), gone.insert(lines[i].second);
			if (i < n - tail) set(lines[i++], texts[k++]);
		}
		// Empty lines are only there because a file can't be empty
		Remove([&](AssDialogue const& line) { return gone.count(&line) || (IsFxLine(line) && line.Text.get().empty()); });
		// New sentences look like the ones around them
		SimpleEffect effect;
		for (size_t n = 0; n < lines.size() && effect.id.empty(); ++n)
			if (!gone.count(lines[n].main)) effect = SimpleEffect::Read(GetExtra(*lines[n].main, simple_effect_key));
		if (!effect.id.empty())
			for (auto& line : c->ass->Events)
				if (IsFxLine(line) && line.ExtradataIds.get().empty() && line.Start == line.End) SetExtra(line, simple_effect_key, effect.Write());
	}, nullptr, merge ? *merge : -1);
	if (merge) *merge = id;
	return true;
}

void SimpleModel::Import(Lyrics const& lyrics) {
	std::vector<std::pair<wxString, wxString>> texts;
	auto text = [](std::string const& str) {
		auto ret = to_wx(str);
		ret.Replace("{", "(");
		ret.Replace("}", ")");
		ret.Replace("\n", wxString::FromUTF8(" ⏎ "));
		return ret;
	};
	for (auto const& line : lyrics.lines) texts.emplace_back(text(line.text), text(line.second));
	if (!lyrics.timed) {
		SetTexts(texts, lyrics.bilingual);
		return;
	}
	// The sentences before were maybe the same with a mistake in them, so the new ones look like most of them did
	std::map<std::string, int> effects;
	std::string effect;
	for (int n = 0; n < static_cast<int>(sentences.size()); ++n) {
		auto one = GetEffect(n);
		auto key = one.id.empty() ? "" : one.Write();
		if (++effects[key] > effects[effect]) effect = key;
	}
	// These have their own times, so the old ones don't matter
	int id = -1;
	if (!sentences.empty()) SetTexts({}, false, &id);
	SetTexts(texts, lyrics.bilingual, &id);
	Change(_("import lyrics"), [&] {
		for (size_t i = 0; i < lyrics.lines.size() && i < sentences.size(); ++i) {
			auto const& line = lyrics.lines[i];
			SetTime(i, line.start, line.end);
			if (!effect.empty()) SetExtra(*sentences[i].main, simple_effect_key, effect);
			if (line.words.empty()) continue;
			std::vector<std::string> syllables;
			std::vector<int> durations;
			for (size_t n = 0; n < line.words.size(); ++n) {
				syllables.push_back(line.words[n].second);
				durations.push_back(std::max(0, (n + 1 < line.words.size() ? line.words[n + 1].first : line.end) - line.words[n].first));
			}
			SetExtra(*sentences[i].main, known_karaoke_key, MakeKaraoke(syllables, durations, std::max(0, line.words.front().first - line.start)));
		}
	}, nullptr, id);
}

Lyrics SimpleModel::ToLyrics() const {
	Lyrics ret;
	ret.bilingual = IsBilingual();
	ret.timed = CountUntimed() < static_cast<int>(sentences.size());
	auto text = [](wxString str) {
		str.Replace(wxString::FromUTF8(" ⏎ "), "\n");
		str.Replace(wxString::FromUTF8("⏎"), "\n");
		return from_wx(str.Strip(wxString::both));
	};
	for (auto const& s : sentences) {
		LyricLine line;
		line.start = s.start;
		line.end = s.end;
		line.text = text(s.text);
		line.second = text(s.second_text);
		if (line.text.empty()) std::swap(line.text, line.second);
		if (line.text.empty()) continue;
		AssDialogue timed(*s.main);
		timed.Text = s.whole;
		// Effects are made with the same times
		if (auto known = GetKnownKaraoke(c, timed); !known.empty()) timed.Text = known;
		if (s.IsTimed() && HasKaraoke(timed.Text)) {
			for (auto const& syllable : ParseKaraokeSyllables(&timed)) {
				auto word = to_wx(syllable.text);
				word.Replace("\\N", " ");
				word.Replace("\\n", " ");
				word.Replace("\\h", " ");
				if (!word.empty()) line.words.emplace_back(syllable.start_time, from_wx(word));
			}
			if (line.words.size() < 2) line.words.clear();
		}
		ret.lines.push_back(std::move(line));
	}
	return ret;
}

SimpleEffect SimpleModel::GetEffect(int n) const {
	if (n < 0 || n >= static_cast<int>(sentences.size())) return {};
	auto effect = SimpleEffect::Read(GetExtra(*sentences[n].main, simple_effect_key));
	auto recipe = effect.Recipe();
	// The library of somebody else can be a smaller one
	bool known = std::any_of(recipe.pieces.begin(), recipe.pieces.end(), [](FxPiece const& piece) { return piece.Item(); });
	return known ? effect : SimpleEffect();
}

void SimpleModel::SetEffect(int n, SimpleEffect const& effect, wxWindow *parent, int merge) {
	Change(effect.id.empty() ? _("remove effects") : _("apply effect"), [&] {
		if (n < 0) {
			// Nothing of the professional effects has to stay
			regenerate = false;
			Remove([](AssDialogue const& line) { return IsFxTemplate(line); });
		}
		for (size_t i = 0; i < sentences.size(); ++i)
			if (n < 0 || n == static_cast<int>(i)) SetExtra(*sentences[i].main, simple_effect_key, effect.Write());
	}, parent, merge);
}

bool SimpleModel::HasEffects() const {
	for (size_t i = 0; i < sentences.size(); ++i)
		if (!GetEffect(i).id.empty()) return true;
	return HasOtherEffects();
}

bool SimpleModel::HasOtherEffects() const {
	if (regenerate) return true;
	return std::any_of(sentences.begin(), sentences.end(), [&](Sentence const& s) { return s.main->Comment && GetExtra(*s.main, source_key).empty(); });
}

static bool IsTitle(AssDialogue const& line) { return line.Actor.get() == fx_title_actor; }

FxTitle SimpleModel::GetTitle() const {
	for (auto const& line : c->ass->Events) {
		if (!IsTitle(line)) continue;
		auto text = GetExtra(line, title_key);
		if (auto pos = text.find('\n'); pos != text.npos) return FxTitle::Read(text.substr(pos + 1));
	}
	return {};
}

std::pair<int, int> SimpleModel::GetTitleTime(int seconds) const {
	int first = 1 << 30, last = 1 << 30;
	for (auto const& s : sentences) if (s.IsTimed()) first = std::min(first, s.start);
	if (auto provider = c->project->VideoProvider()) last = c->videoController->TimeAtFrame(provider->GetFrameCount() - 1);
	int room = std::min(first, last) - 500;
	int length = seconds ? seconds * 1000 : std::min(6000, room);
	// It has to be readable even if somebody starts to sing at once
	if (!seconds && length < 3000) length = 4000;
	length = std::min(length, std::max(1500, last - 100));
	int start = std::clamp((room - length) / 2, 200, 1000);
	return {start, start + length};
}

void SimpleModel::WriteTitle(FxTitle const& title) {
	AssDialogue *old = nullptr;
	for (auto& line : c->ass->Events) if (IsTitle(line)) { old = &line; break; }
	if (!old && title.IsEmpty()) return;

	auto base = GetStyle(false);
	AssStyle style = MakeTitleStyle(base ? *base : AssStyle());
	int width = c->ass->GetScriptInfoAsInt("PlayResX"), height = c->ass->GetScriptInfoAsInt("PlayResY");
	if (width <= 0 || height <= 0) width = 384, height = 288;
	auto [start, end] = GetTitleTime(title.seconds);
	auto state = agi::format("%s|%d|%d|%d|%d\n%s", style.GetEntryData(), width, height, start, end, title.Write());
	if (old && GetExtra(*old, title_key) == state) return;

	Remove(IsTitle);
	c->ass->Styles.remove_and_dispose_if([](AssStyle const& s) { return s.name == fx_title_style; }, [](AssStyle *s) { delete s; });
	if (title.IsEmpty()) return;

	c->ass->Styles.push_back(*new AssStyle(style));
	bool first = true;
	for (auto const& part : MakeTitle(title, style, width, height, end - start)) {
		auto line = new AssDialogue;
		line->Layer = 20 + part.layer;
		line->Start = start + part.start;
		line->End = std::min(end, start + part.end);
		line->Style = fx_title_style;
		line->Actor = fx_title_actor;
		line->Text = part.text;
		if (first) SetExtra(*line, title_key, state);
		first = false;
		c->ass->Events.push_back(*line);
	}
}

int SimpleModel::SetTitle(FxTitle const& title, int merge) {
	busy = true;
	WriteTitle(title);
	int id = last_commit = c->ass->Commit(_("change the title"), everything, merge);
	last_name = _("change the title");
	auto active = current >= 0 ? sentences[current].main : &c->ass->Events.front();
	c->selectionController->SetSelectionAndActive({active}, active);
	removed.clear();
	busy = false;
	AnnounceChange();
	return id;
}

AssStyle const* SimpleModel::GetStyle(bool second) const {
	// The file has the styles of the effects as well, the original ones are what people change
	std::string name = second ? "" : "Default";
	auto n = std::max(0, current);
	if (!sentences.empty()) {
		if (!second)
			name = BaseStyle(*sentences[n].main);
		else
			for (size_t i = 0; i < sentences.size() && name.empty(); ++i)
				if (auto line = sentences[(n + i) % sentences.size()].second) name = BaseStyle(*line);
	}
	if (second && name.empty()) return nullptr;
	auto style = c->ass->GetStyle(name);
	return style || second || c->ass->Styles.empty() ? style : &c->ass->Styles.front();
}

int SimpleModel::ChangeStyle(bool second, std::function<void (AssStyle&)> const& work, wxWindow *effects, int merge) {
	return Change(_("change the look"), [&] {
		auto style = const_cast<AssStyle *>(GetStyle(second));
		if (!style) return;
		work(*style);
		style->UpdateData();
	}, effects, merge);
}

double SimpleModel::GetScale(int width, int height) {
	// Videos for phones are narrow and watched on a small screen
	return std::max(height > width ? width / 990. : std::min(height, width * 3 / 4) / 1080., .05);
}

void SimpleModel::Prepare() {
	if (!sentences.empty()) return;
	int width = 1920, height = 1080;
	if (auto provider = c->project->VideoProvider()) std::tie(width, height) = provider->GetDisplayResolution();
	c->ass->SetScriptInfo("PlayResX", std::to_string(width));
	c->ass->SetScriptInfo("PlayResY", std::to_string(height));
	c->ass->SetScriptInfo("LayoutResX", std::to_string(width));
	c->ass->SetScriptInfo("LayoutResY", std::to_string(height));
	c->ass->SetScriptInfo("WrapStyle", "0");

	auto style = c->ass->GetStyle("Default");
	if (style && c->ass->Styles.size() == 1) {
		// Phones have buttons on top of the lower end
		bool tall = height > width;
		double scale = GetScale(width, height);
		style->font = GetNiceFont();
		style->bold = true;
		style->fontsize = std::round(84 * scale);
		style->primary = agi::Color(255, 255, 255);
		style->outline = agi::Color(26, 26, 38);
		style->shadow = agi::Color(0, 0, 0, 110);
		style->outline_w = std::round(38 * scale) / 10;
		style->shadow_w = std::round(18 * scale) / 10;
		style->alignment = 2;
		style->Margin = {static_cast<int>(60 * scale), static_cast<int>(60 * scale), static_cast<int>(tall ? height * .14 : 70 * scale)};
		style->UpdateData();
	}
	busy = true;
	for (auto& line : c->ass->Events)
		if (line.Text.get().empty()) line.Start = line.End = 0;
	c->ass->Commit("", AssFile::COMMIT_NEW);
	busy = false;
}

bool SimpleModel::Fit(int width, int height, wxWindow *parent) {
	double x = c->ass->GetScriptInfoAsInt("PlayResX"), y = c->ass->GetScriptInfoAsInt("PlayResY");
	if (sentences.empty() || x <= 0 || y <= 0 || width <= 0 || height <= 0 || IsComplicated()) return false;
	if (std::abs(x / y / (static_cast<double>(width) / height) - 1) < .03) return false;
	double zoom = GetScale(width, height) / GetScale(x, y);
	Change(_("adapt to the video"), [&] {
		c->ass->SetScriptInfo("PlayResX", std::to_string(width));
		c->ass->SetScriptInfo("PlayResY", std::to_string(height));
		c->ass->SetScriptInfo("LayoutResX", std::to_string(width));
		c->ass->SetScriptInfo("LayoutResY", std::to_string(height));
		// The lowest text goes to where new text would be, the others keep their distance
		int lowest = 1 << 30;
		for (auto const& style : c->ass->Styles)
			if (style.alignment <= 3) lowest = std::min(lowest, style.Margin[2]);
		double place = lowest / y;
		if (std::abs(place - (y > x ? .14 : .065)) < .03) place = height > width ? .14 : .065;
		for (auto& style : c->ass->Styles) {
			style.fontsize = std::round(style.fontsize * zoom * 10) / 10;
			style.outline_w = std::round(style.outline_w * zoom * 10) / 10;
			style.shadow_w = std::round(style.shadow_w * zoom * 10) / 10;
			style.spacing *= zoom;
			for (int i : {0, 1}) style.Margin[i] = static_cast<int>(style.Margin[i] * zoom);
			style.Margin[2] = static_cast<int>(style.alignment <= 3 ? place * height + (style.Margin[2] - lowest) * zoom : style.Margin[2] * zoom);
			style.UpdateData();
		}
	}, parent);
	return true;
}

bool SimpleModel::IsComplicated() const {
	std::set<std::string> styles;
	int tags = 0, lines = 0;
	for (auto const& line : c->ass->Events) {
		if (IsFxGenerated(line) || IsFxTemplate(line)) continue;
		if (line.Comment && !IsFxLine(line)) continue;
		if (line.Actor.get() == fx_title_actor) continue;
		++lines;
		auto const& text = line.Text.get();
		// Signs which were put on top of something in the video
		tags += text.find("\\pos") != text.npos || text.find("\\move") != text.npos || text.find("\\p1") != text.npos || text.find("\\clip") != text.npos;
		styles.insert(BaseStyle(line));
	}
	return styles.size() > 4 || tags * 10 > lines * 2 || lines > 3000;
}
