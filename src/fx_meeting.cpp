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
/// @file fx_meeting.cpp
/// @see fx_meeting.h

#include "fx_meeting.h"

#include "ass_dialogue.h"
#include "ass_file.h"
#include "ass_style.h"
#include "audio_controller.h"
#include "compat.h"
#include "format.h"
#include "frame_main.h"
#include "fx_apply.h"
#include "fx_engine.h"
#include "fx_recipe.h"
#include "fx_widgets.h"
#include "include/aegisub/context.h"
#include "libresrc/libresrc.h"
#include "line_place.h"
#include "project.h"
#include "selection_controller.h"
#include "simple_model.h"
#include "simple_widgets.h"
#include "theme.h"
#include "time_range.h"
#include "video_controller.h"

#include <libaegisub/format.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <wx/dialog.h>
#include <wx/sizer.h>

namespace {
constexpr const char *reach_key = "aegisub-fx-reach";
constexpr const char *choice_key = "aegisub-fx-meeting";

std::string GetExtra(agi::Context *c, AssDialogue const& line, std::string const& key) {
	if (line.ExtradataIds.get().empty()) return "";
	for (auto const& entry : c->ass->GetExtradata(line.ExtradataIds))
		if (entry.key == key) return entry.value;
	return "";
}

void SetExtra(agi::Context *c, AssDialogue& line, std::string const& key, std::string const& value) {
	if (value.empty() && line.ExtradataIds.get().empty()) return;
	std::vector<uint32_t> ids;
	for (auto const& entry : c->ass->GetExtradata(line.ExtradataIds))
		if (entry.key != key) ids.push_back(entry.id);
	if (!value.empty()) ids.push_back(c->ass->AddExtradata(key, value));
	std::sort(ids.begin(), ids.end());
	line.ExtradataIds = ids;
}

/// The numbers after a tag
std::vector<double> Numbers(std::string const& text, size_t at) {
	std::vector<double> ret;
	while (at < text.size() && text[at] != ')' && text[at] != '\\') {
		char *end = nullptr;
		double value = strtod(text.c_str() + at, &end);
		if (end == text.c_str() + at) break;
		ret.push_back(value);
		at = end - text.c_str();
		if (at < text.size() && text[at] == ',') ++at;
		else break;
	}
	return ret;
}

/// When half of the line has appeared and when half of it is gone
std::pair<int, int> Visible(AssDialogue const& line) {
	auto const& text = line.Text.get();
	int start = line.Start, end = line.End, length = end - start;
	double in = 0, out = length;
	if (auto at = text.find("\\fad("); at != text.npos) {
		auto numbers = Numbers(text, at + 5);
		if (numbers.size() == 2) in = numbers[0] / 2, out = length - numbers[1] / 2;
	}
	else if (at = text.find("\\fade("); at != text.npos) {
		auto numbers = Numbers(text, at + 6);
		if (numbers.size() == 7 && numbers[0] > 200) in = (numbers[3] + numbers[4]) / 2;
		if (numbers.size() == 7 && numbers[2] > 200) out = (numbers[5] + numbers[6]) / 2;
	}
	bool hidden = text.find("\\alpha&HFF&") < text.find("\\t(");
	for (size_t at = 0; (at = text.find("\\t(", at)) != text.npos; ++at) {
		auto numbers = Numbers(text, at + 3);
		auto close = std::min(text.find("\\t(", at + 3), text.size());
		auto alpha = text.find("\\alpha&H", at);
		if (alpha >= close) continue;
		double from = numbers.size() >= 2 ? numbers[0] : 0, to = numbers.size() >= 2 ? numbers[1] : length;
		bool gone = text.compare(alpha, 11, "\\alpha&HFF&") == 0;
		if (gone && to > length * .6) out = std::min(out, (from + to) / 2);
		if (!gone && hidden) in = std::max(in, (from + to) / 2), hidden = false;
	}
	return {start + static_cast<int>(std::clamp<double>(in, 0, length)), start + static_cast<int>(std::clamp<double>(out, 0, length))};
}

/// What can be read in a line. Shapes don't count.
std::string Letters(std::string const& text) {
	std::string ret;
	bool drawing = false;
	for (size_t i = 0; i < text.size(); ++i) {
		if (text[i] == '{') {
			auto end = std::min(text.find('}', i), text.size());
			for (size_t at = i; (at = text.find("\\p", at)) < end; at += 2)
				if (at + 2 < text.size() && isdigit(static_cast<unsigned char>(text[at + 2]))) drawing = text[at + 2] != '0';
			i = end;
		}
		else if (drawing) ;
		else if (text[i] == '\\' && i + 1 < text.size() && (text[i + 1] == 'N' || text[i + 1] == 'n' || text[i + 1] == 'h')) ++i;
		else if (text[i] != ' ') ret += text[i];
	}
	return ret;
}
}

std::vector<FxReach> MeasureFxReach(std::vector<AssDialogue> const& sources, std::vector<std::string> const& lines, std::vector<size_t> const& from) {
	struct Span { int start = 1 << 30, end = -1; };
	std::vector<Span> spans(sources.size());
	std::vector<std::string> letters;
	for (auto const& source : sources) letters.push_back(Letters(source.Text));
	auto add = [](Span& span, std::pair<int, int> const& shown) {
		if (shown.second <= shown.first) return;
		span.start = std::min(span.start, shown.first);
		span.end = std::max(span.end, shown.second);
	};
	for (size_t i = 0; i < lines.size() && i < from.size(); ++i) {
		size_t n = from[i];
		if (n >= sources.size()) continue;
		AssDialogue line(lines[i]);
		auto part = Letters(line.Text);
		if (!part.empty() && letters[n].find(part) != std::string::npos) add(spans[n], Visible(line));
	}
	std::vector<FxReach> ret(sources.size());
	for (size_t n = 0; n < sources.size(); ++n)
		if (spans[n].end >= 0) ret[n] = {sources[n].Start - spans[n].start, spans[n].end - sources[n].End};
	return ret;
}

FxReach GetNaturalFxReach(std::vector<FxRow> const& rows, int seed, size_t syllables, std::string *error) {
	AssStyle style;
	style.name = "Default";
	style.fontsize = 80;
	style.UpdateData();
	FxEngine::Options options;
	options.seed = seed;
	std::string text = "Dialogue: 0,0:00:10.00,0:00:13.00,Default,,0,0,0,,";
	syllables = std::clamp<size_t>(syllables, 1, 40);
	for (size_t i = 0; i < syllables; ++i) text += agi::format("{\\k%d}字", 300 * (i + 1) / syllables - 300 * i / syllables);
	FxEngine engine;
	auto result = engine.Run({style.GetEntryData()}, rows, "Default", {text}, options);
	if (error) *error = result.ok ? "" : result.error.empty() ? "?" : result.error;
	if (!result.ok || result.lines.empty()) return {};
	return MeasureFxReach({AssDialogue(text)}, result.lines, result.from).front();
}

void SetFxReach(agi::Context *c, AssDialogue& source, FxReach const& reach) { SetExtra(c, source, reach_key, agi::format("%d %d", reach.lead, reach.tail)); }

std::optional<FxReach> GetFxReach(agi::Context *c, AssDialogue const& source) {
	FxReach ret;
	auto text = GetExtra(c, source, reach_key);
	if (text.empty() || sscanf(text.c_str(), "%d %d", &ret.lead, &ret.tail) != 2) return {};
	return ret;
}

FxGiveWay GetFxGiveWay(agi::Context *c, AssDialogue const& before) {
	auto text = GetExtra(c, before, choice_key);
	return text == "end" ? FxGiveWay::END : text == "start" ? FxGiveWay::START : text == "keep" ? FxGiveWay::KEEP : FxGiveWay::NOBODY_ASKED;
}

void SetFxGiveWay(agi::Context *c, AssDialogue& before, FxGiveWay choice) {
	SetExtra(c, before, choice_key, choice == FxGiveWay::END ? "end" : choice == FxGiveWay::START ? "start" : choice == FxGiveWay::KEEP ? "keep" : "");
}

std::vector<FxMeeting> FindFxMeetings(agi::Context *c, bool *known) {
	struct Shown { AssDialogue *line; int start, end; bool effect; };
	std::map<std::string, std::vector<Shown>> places;
	if (known) *known = true;
	for (auto& line : c->ass->Events) {
		if (!IsFxLine(line) || line.End <= line.Start || GetPlainText(line).empty()) continue;
		Shown shown{&line, line.Start, line.End, false};
		if (line.Comment) {
			auto reach = GetFxReach(c, line);
			if (!reach) {
				if (known) *known = false;
				continue;
			}
			shown.start -= reach->lead;
			shown.end += reach->tail;
			shown.effect = true;
		}
		places[GetLinePlace(c, line)].push_back(shown);
	}
	std::vector<FxMeeting> ret;
	std::set<std::pair<int, int>> seen;
	for (auto& [place, lines] : places) {
		std::stable_sort(lines.begin(), lines.end(), [](Shown const& a, Shown const& b) { return a.line->Start < b.line->Start; });
		for (size_t i = 0; i < lines.size(); ++i) {
			auto const& before = lines[i];
			// The next one which doesn't belong to the same moment
			size_t j = i + 1;
			while (j < lines.size() && lines[j].line->Start < before.line->End) ++j;
			if (j == lines.size()) continue;
			auto const& after = lines[j];
			if (!before.effect && !after.effect) continue;
			int overlap = before.end - after.start;
			if (overlap <= fx_crossfade) continue;
			// Lines with two rows, or two languages in the same row, are one place
			if (!seen.emplace(before.line->End, after.line->Start).second) continue;
			ret.push_back({before.line, after.line, after.line->Start - before.line->End, overlap, GetFxGiveWay(c, *before.line)});
		}
	}
	std::stable_sort(ret.begin(), ret.end(), [](FxMeeting const& a, FxMeeting const& b) { return a.before->End < b.before->End; });
	return ret;
}

namespace {
class MeetingDialog final : public wxDialog {
	agi::Context *c;
	std::vector<FxMeetingRow>& rows;
	std::vector<flat::Card *> cards;
	flat::ReviewList *list;
	flat::Segments *single;
	flat::Text *single_label;
	int way = 0; ///< Number of the card

	static constexpr FxGiveWay ways[] = {FxGiveWay::END, FxGiveWay::START, FxGiveWay::NOBODY_ASKED, FxGiveWay::KEEP};
	static constexpr FxGiveWay singles[] = {FxGiveWay::END, FxGiveWay::START, FxGiveWay::KEEP};

	static wxString Name(FxGiveWay choice) {
		return choice == FxGiveWay::END ? _("Change the end") : choice == FxGiveWay::START ? _("Change the start") : _("Leave it");
	}

	void Update() {
		for (size_t i = 0; i < cards.size(); ++i) cards[i]->SetStrong(static_cast<int>(i) == way);
		auto& shown = list->Rows();
		for (size_t i = 0; i < rows.size(); ++i) {
			auto const& row = rows[i];
			auto seconds = [](int ms) { return wxString::Format("%.2f", ms / 1000.); };
			shown[i].note = fmt_tl("together for %s s", seconds(row.tail + row.lead - row.start + row.end)) + wxString::FromUTF8("  ·  ") + Name(row.choice);
			// Sentences are always complete while they are said, so one side can be too little
			auto room = [&](bool second) { return GetFxRoom(row.choice, row.tail, row.lead, row.start - row.end, second); };
			if (room(false) && room(true)) shown[i].note += _(", and a bit of the other side");
			shown[i].warn = row.choice == FxGiveWay::KEEP;
		}
		list->Refresh();
		int n = list->Current();
		single->Enable(n >= 0);
		if (n < 0 && !rows.empty()) n = 0;
		for (size_t i = 0; i < std::size(singles) && n >= 0; ++i)
			if (rows[n].choice == singles[i]) single->SetSelection(static_cast<int>(i));
	}

	void Use(int card) {
		way = card;
		if (ways[card] != FxGiveWay::NOBODY_ASKED)
			for (auto& row : rows) row.choice = ways[card];
		else if (list->Current() < 0 && !rows.empty())
			Select(0, false);
		Update();
	}

	void Select(int n, bool play) {
		list->SetCurrent(n);
		auto const& row = rows[n];
		int from = std::max(0, row.end - 900), to = row.start + 900;
		if (c->project->VideoProvider()) {
			if (play) c->videoController->PlayRange(from, to);
			else c->videoController->JumpToTime((row.end + row.start) / 2);
		}
		else if (play && c->project->AudioProvider())
			c->audioController->PlayRange(TimeRange(from, to));
		Update();
	}

public:
	MeetingDialog(agi::Context *c, wxWindow *parent, std::vector<FxMeetingRow>& rows)
	: wxDialog(parent, -1, _("Effects which meet"), wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
	, c(c)
	, rows(rows)
	{
		theme::Apply(this);
		int gap = FromDIP(10), edge = FromDIP(20);
		auto sizer = new wxBoxSizer(wxVERTICAL);
		sizer->Add(new flat::Text(this, fmt_tl("At %d places, one sentence isn't gone yet when the next one appears", static_cast<int>(rows.size())), flat::Text::TITLE), wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, edge));
		sizer->AddSpacer(gap / 2);
		sizer->Add(new flat::Text(this, _("What should give way? Only the effects change. The times of the subtitles stay exactly as they are."), flat::Text::DIM), wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, edge));
		sizer->AddSpacer(gap);

		auto choices = new wxBoxSizer(wxHORIZONTAL);
		auto add = [&](wxBitmapBundle const& icon, wxString const& title, wxString const& text) {
			int n = static_cast<int>(cards.size());
			auto card = new flat::Card(this, icon, title, text, false, [=, this] { Use(n); });
			card->SetMinSize(FromDIP(wxSize(212, 148)));
			if (n) choices->AddSpacer(gap);
			choices->Add(card, wxSizerFlags(1).Expand());
			cards.push_back(card);
		};
		add(GETBUNDLE(easy_end, 32), _("Change the end"), _("The first sentence goes away faster, and the next one appears as it is."));
		add(GETBUNDLE(easy_start, 32), _("Change the start"), _("The next sentence appears later, and the first one goes away as it is."));
		add(GETBUNDLE(easy_tap, 32), _("I decide myself"), _("Something else for every place in the list below."));
		add(GETBUNDLE(easy_none, 32), _("Leave it"), _("Both are shown at the same time for a moment."));
		sizer->Add(choices, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, edge));
		sizer->AddSpacer(gap);

		list = new flat::ReviewList(this);
		list->SetMinSize(FromDIP(wxSize(400, 120)));
		list->on_select = [this](int n) { Select(n, false); };
		list->on_play = [this](int n) { Select(n, true); };
		sizer->Add(list, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT, edge - FromDIP(8)));

		auto buttons = new wxBoxSizer(wxHORIZONTAL);
		single_label = new flat::Text(this, _("This place:"), flat::Text::LABEL);
		single = new flat::Segments(this, {_("Change the end"), _("Change the start"), _("Leave it")}, {"", "", ""}, [this](int n) {
			int current = list->Current();
			if (current < 0) return;
			this->rows[current].choice = singles[n];
			bool same = std::all_of(this->rows.begin(), this->rows.end(), [&](FxMeetingRow const& row) { return row.choice == singles[n]; });
			way = same ? n == 2 ? 3 : n : 2;
			Update();
		});
		buttons->Add(single_label, wxSizerFlags().Center());
		buttons->Add(single, wxSizerFlags().Center().Border(wxLEFT, FromDIP(8)));
		auto watch = new flat::Button(this, _("Play"), flat::Button::GHOST, GETBUNDLE(button_play, 18), _("Play the chosen place (double click)"));
		watch->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { if (!this->rows.empty()) Select(std::max(0, list->Current()), true); });
		buttons->Add(watch, wxSizerFlags().Center().Border(wxLEFT, FromDIP(8)));
		buttons->AddStretchSpacer();
		auto cancel = new flat::Button(this, _("Not now"));
		cancel->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
		auto ok = new flat::Button(this, _("Do it like that"), flat::Button::PRIMARY);
		ok->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_OK); });
		buttons->Add(cancel, wxSizerFlags().Center());
		buttons->Add(ok, wxSizerFlags().Center().Border(wxLEFT, FromDIP(8)));
		sizer->Add(buttons, wxSizerFlags().Expand().Border(wxALL, edge));

		std::vector<flat::ReviewList::Row> shown;
		bool asked = true;
		std::set<FxGiveWay> used;
		for (auto& row : rows) {
			flat::ReviewList::Row one;
			one.time = flat::ShowTime(row.start);
			one.text = row.before;
			one.below = wxString::FromUTF8("→ ") + row.after;
			shown.push_back(one);
			asked = asked && row.choice != FxGiveWay::NOBODY_ASKED;
			used.insert(row.choice);
			if (row.choice == FxGiveWay::NOBODY_ASKED) row.choice = FxGiveWay::END;
		}
		list->SetRows(std::move(shown));
		// What was chosen before
		way = !asked ? 0 : used.size() > 1 ? 2 : *used.begin() == FxGiveWay::END ? 0 : *used.begin() == FxGiveWay::START ? 1 : 3;
		SetSizer(sizer);
		flat::SetDialogSize(this, {960, std::clamp(350 + 52 * static_cast<int>(rows.size()), 500, 760)}, {900, 480});
		CentreOnParent();
		Update();
		Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& evt) {
			int key = evt.GetKeyCode(), n = list->Current(), count = static_cast<int>(this->rows.size());
			if (key == WXK_ESCAPE) EndModal(wxID_CANCEL);
			else if (key == WXK_RETURN || key == WXK_NUMPAD_ENTER) EndModal(wxID_OK);
			else if (key == WXK_SPACE && count) Select(std::max(0, n), true);
			else if (key == WXK_DOWN && n + 1 < count) Select(n + 1, false);
			else if (key == WXK_UP && n > 0) Select(n - 1, false);
			else if (key >= '1' && key <= '4') Use(key - '1');
			else evt.Skip();
		});
	}
	~MeetingDialog() { if (c->project->VideoProvider()) c->videoController->Stop(); else c->audioController->Stop(); }
};

/// The number which the effect of a style was made with
int GetSeed(agi::Context *c, std::string const& style) {
	int ret = 0;
	for (auto const& line : c->ass->Events)
		if (IsFxTemplate(line) && line.Style.get() == style) sscanf(line.Text.get().c_str(), "fxseed = %d", &ret);
	return ret;
}
}

bool AskFxGiveWay(agi::Context *c, wxWindow *parent, std::vector<FxMeetingRow>& rows) {
	if (rows.empty()) return false;
	if (c->project->VideoProvider()) c->videoController->Stop();
	return MeetingDialog(c, parent, rows).ShowModal() == wxID_OK;
}

void CheckFxMeetings(agi::Context *c, wxWindow *parent, bool quiet) {
	bool known;
	auto meetings = FindFxMeetings(c, &known);
	if (!known && !quiet) {
		// The effects come from an older version or from the original Aegisub
		auto result = RegenerateFx(c, parent);
		if (!result.ok) {
			if (!result.error.empty()) flat::Ask(parent, GETBUNDLE(easy_warning, 24), _("These effects can't be checked"), to_wx(result.error), {_("OK")});
			return;
		}
		meetings = FindFxMeetings(c);
	}
	// What was decided for another effect is asked again, with the same answer ready. Only "leave it" stays as it is.
	if (quiet) std::erase_if(meetings, [](FxMeeting const& meeting) { return meeting.choice == FxGiveWay::KEEP; });
	if (meetings.empty()) {
		if (!quiet) flat::Ask(parent, GETBUNDLE(easy_done, 24), _("No effects get in the way of each other"), _("Every sentence is gone before the next one appears."), {_("OK")});
		return;
	}
	std::vector<FxMeetingRow> rows;
	for (auto const& meeting : meetings) {
		auto before = GetFxReach(c, *meeting.before), after = GetFxReach(c, *meeting.after);
		int tail = meeting.before->Comment && before ? before->tail : 0, lead = meeting.after->Comment && after ? after->lead : 0;
		rows.push_back({GetPlainText(*meeting.before), GetPlainText(*meeting.after), meeting.before->End, meeting.after->Start, tail, lead, meeting.choice});
	}
	if (!AskFxGiveWay(c, parent, rows)) return;

	auto active = c->selectionController->GetActiveLine();
	if (!active || !IsFxLine(*active)) active = meetings.front().before;
	auto selected = c->selectionController->GetSelectedSet();
	c->selectionController->SetSelectionAndActive({active}, active);
	std::map<AssDialogue *, FxGiveWay> chosen;
	for (size_t i = 0; i < rows.size(); ++i) {
		chosen[meetings[i].before] = rows[i].choice;
		SetFxGiveWay(c, *meetings[i].before, rows[i].choice);
	}
	wxString error;
	bool changed = false;
	// The second time is for effects which don't know how to be shorter
	for (bool force : {false, true}) {
		std::map<AssDialogue *, int> room;
		for (auto const& meeting : force ? FindFxMeetings(c) : meetings) {
			auto choice = chosen.find(meeting.before);
			if (choice == chosen.end()) continue;
			auto before = GetFxReach(c, *meeting.before), after = GetFxReach(c, *meeting.after);
			int lead = meeting.after->Comment && after ? after->lead : 0, tail = meeting.before->Comment && before ? before->tail : 0;
			int end = GetFxRoom(choice->second, tail, lead, meeting.gap, false), start = GetFxRoom(choice->second, tail, lead, meeting.gap, true);
			// Lines at the same time and place belong together
			for (auto& line : c->ass->Events) {
				if (!line.Comment || !IsFxLine(line)) continue;
				if (end && line.End == meeting.before->End && line.Start == meeting.before->Start) room[&line] |= end;
				if (start && line.Start == meeting.after->Start && line.End == meeting.after->End) room[&line] |= start;
			}
		}
		std::map<std::pair<std::string, int>, std::vector<AssDialogue *>> groups;
		for (auto& line : c->ass->Events)
			if (auto it = room.find(&line); it != room.end()) groups[{line.Style, it->second}].push_back(&line);
		if (groups.empty()) break;
		changed = true;
		std::map<std::string, std::pair<std::vector<FxRow>, int>> effects;
		for (auto const& [key, lines] : groups)
			if (!effects.count(key.first)) effects[key.first] = {GetFileRows(c, key.first), GetSeed(c, key.first)};
		for (auto const& [key, lines] : groups) {
			auto [effect, seed] = effects[key.first];
			ShortenFxRows(effect, key.second, force);
			auto result = ApplyFx(c, lines, effect, seed, parent, false);
			if (!result.ok) { error = to_wx(result.error); break; }
		}
		// Takes away what was generated before
		auto result = RegenerateFx(c, parent, false);
		if (!result.ok && error.empty()) error = to_wx(result.error);
		if (!error.empty()) break;
	}
	c->ass->Commit(_("make room between effects"), AssFile::COMMIT_STYLES | AssFile::COMMIT_DIAG_ADDREM | AssFile::COMMIT_DIAG_FULL);
	// What was generated is different now, but the lines themselves are still there
	Selection still;
	for (auto& line : c->ass->Events)
		if (selected.count(&line) && !IsFxGenerated(line)) still.insert(&line);
	still.insert(active);
	c->selectionController->SetSelectionAndActive(std::move(still), active);
	if (!error.empty()) {
		flat::Ask(parent, GETBUNDLE(easy_warning, 24), _("The effects could not be made again"), error, {_("OK")});
		return;
	}
	int left = 0;
	for (auto const& meeting : FindFxMeetings(c)) left += meeting.choice != FxGiveWay::KEEP;
	if (!changed) c->frame->StatusTimeout(_("These places stay as they are and aren't shown again"));
	else if (left) c->frame->StatusTimeout(fmt_tl("The effects make room now. %d places are still close, because there is no time between the lines.", left), 12000);
	else c->frame->StatusTimeout(_("No effects get in the way of each other any more. The times of the lines are the same as before."), 12000);
}
