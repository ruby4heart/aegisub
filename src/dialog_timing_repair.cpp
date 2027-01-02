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
/// @file dialog_timing_repair.cpp
/// @brief Shows places where subtitles flicker and repairs them

#include "ass_dialogue.h"
#include "ass_file.h"
#include "ass_style.h"
#include "audio_controller.h"
#include "compat.h"
#include "dialogs.h"
#include "format.h"
#include "frame_main.h"
#include "fx_apply.h"
#include "fx_widgets.h"
#include "include/aegisub/context.h"
#include "karaoke_auto.h"
#include "libresrc/libresrc.h"
#include "line_place.h"
#include "project.h"
#include "selection_controller.h"
#include "simple_model.h"
#include "simple_widgets.h"
#include "theme.h"
#include "time_range.h"
#include "timing_repair.h"
#include "video_controller.h"

#include <algorithm>
#include <wx/dialog.h>
#include <wx/sizer.h>

namespace {
class TimingRepairDialog final : public wxDialog {
	agi::Context *c;
	TimingRules rules;
	std::vector<AssDialogue *> lines;
	std::vector<TimedLine> timed;
	TimingFindings found;
	std::vector<TimingRepair> shown; ///< In the order of the list
	int signs = 0;
	std::function<void (std::vector<std::pair<AssDialogue *, int>> const&)> on_repair;

	flat::Text *head, *note;
	flat::ReviewList *list;
	flat::Button *ok, *all;

	static wxString Seconds(int ms) { return wxString::Format("%.2f", ms / 1000.); }

	void Collect(std::vector<AssDialogue *> const& chosen) {
		if (on_repair) {
			for (auto line : chosen) {
				TimedLine one;
				one.start = line->Start;
				one.end = line->End;
				one.exact = IsSign(*line);
				one.place = std::to_string(GetRow(c, *line));
				signs += one.exact;
				lines.push_back(line);
				timed.push_back(one);
			}
			return;
		}
		bool templates = std::any_of(c->ass->Events.begin(), c->ass->Events.end(), [](AssDialogue const& line) { return IsFxTemplate(line); });
		for (auto& line : c->ass->Events) {
			if (!IsFxLine(line) || GetPlainText(line).empty()) continue;
			if (chosen.size() > 1 && std::find(chosen.begin(), chosen.end(), &line) == chosen.end()) continue;
			// Nobody could make its effect again
			if (line.Comment && !templates) continue;
			TimedLine one;
			one.start = line.Start;
			one.end = line.End;
			one.exact = IsSign(line);
			one.place = std::to_string(GetRow(c, line));
			signs += one.exact;
			lines.push_back(&line);
			timed.push_back(one);
		}
	}

	void Update() {
		found = FindTimingRepairs(timed, rules);
		std::vector<flat::ReviewList::Row> rows;
		shown.clear();
		for (auto const& repair : found.repairs) {
			flat::ReviewList::Row row;
			row.time = flat::ShowTime(repair.start, true);
			for (size_t n : repair.lines) {
				auto text = GetPlainText(*lines[n]);
				if (row.text.empty()) row.text = text;
				else if (row.below.empty()) row.below = text;
			}
			bool room = repair.new_end != repair.end;
			if (repair.reason == TimingRepair::GAP) row.note = fmt_tl("Gap of %s s: stays until the next one", Seconds(repair.next - repair.end));
			else if (repair.reason == TimingRepair::OVERLAP) row.note = fmt_tl("%s s too long: ends with the next one", Seconds(repair.end - repair.next));
			else if (room) row.note = fmt_tl("Only %s s: stays for %s s", Seconds(repair.end - repair.start), Seconds(repair.new_end - repair.start));
			else row.note = fmt_tl("Only %s s, and no room. Look at it yourself.", Seconds(repair.end - repair.start));
			if (room && !repair.sure) row.note += " · " + _("something else at that time");
			row.warn = !repair.sure;
			row.tick = room ? repair.sure : -1;
			rows.push_back(row);
			shown.push_back(repair);
		}
		list->SetRows(std::move(rows));
		Count();
	}

	void Count() {
		auto const& rows = list->Rows();
		int ticked = std::count_if(rows.begin(), rows.end(), [](auto const& row) { return row.tick == 1; });
		int possible = std::count_if(rows.begin(), rows.end(), [](auto const& row) { return row.tick >= 0; });
		head->SetText(rows.empty() ? _("Nothing flickers here") : fmt_tl("%d places flicker", static_cast<int>(rows.size())));
		wxString text = _("Only the ends of lines are changed. Everything still starts when it's said.");
		if (signs) text += " " + fmt_tl("%d lines which belong to something in the picture stay as they are.", signs);
		if (found.long_overlaps) text += " " + fmt_tl("%d long overlaps, where several people talk, stay as well.", found.long_overlaps);
		note->SetText(text);
		ok->SetLabel(ticked ? fmt_tl("Repair %d places", ticked) : _("Repair"));
		ok->SetMinSize(ok->GetBestSize());
		ok->Enable(ticked > 0);
		all->Enable(possible > 0);
		all->SetLabel(ticked < possible ? _("Tick all") : _("Tick none"));
		all->SetMinSize(all->GetBestSize());
		Layout();
	}

	void Show(int n, bool play) {
		auto const& repair = shown[n];
		auto line = lines[repair.lines.front()];
		c->selectionController->SetSelectionAndActive({line}, line);
		if (!c->project->VideoProvider()) {
			if (play && c->project->AudioProvider()) c->audioController->PlayRange(TimeRange(std::max(0, repair.end - 1000), repair.end + 1000));
			return;
		}
		if (play) c->videoController->PlayRange(std::max(0, repair.end - 1000), repair.end + 1000);
		else c->videoController->JumpToTime(repair.start);
	}

	void Repair() {
		if (on_repair) {
			std::vector<std::pair<AssDialogue *, int>> changes;
			for (size_t i = 0; i < shown.size(); ++i)
				if (list->Rows()[i].tick == 1)
					for (size_t n : shown[i].lines) changes.emplace_back(lines[n], shown[i].new_end);
			EndModal(wxID_OK);
			return on_repair(changes);
		}
		bool effects = false;
		AssDialogue *first = nullptr;
		int count = 0;
		for (size_t i = 0; i < shown.size(); ++i) {
			if (list->Rows()[i].tick != 1) continue;
			++count;
			for (size_t n : shown[i].lines) {
				auto line = lines[n];
				int start = line->Start, end = line->End;
				line->End = shown[i].new_end;
				// Nothing is sung in the added time, so only less time changes the syllables
				if (line->End < end) line->Text = FitKaraoke(*line, start, end);
				effects = effects || line->Comment;
				if (!first) first = line;
			}
		}
		c->selectionController->SetSelectionAndActive({first}, first);
		if (effects) {
			auto result = RegenerateFx(c, this, false);
			if (!result.ok && !result.error.empty()) flat::Ask(this, GETBUNDLE(easy_warning, 24), _("The effects could not be made again"), to_wx(result.error), {_("OK")});
		}
		c->ass->Commit(_("repair flickering subtitles"), effects ? AssFile::COMMIT_STYLES | AssFile::COMMIT_DIAG_ADDREM | AssFile::COMMIT_DIAG_FULL : AssFile::COMMIT_DIAG_TIME | AssFile::COMMIT_DIAG_TEXT);
		c->selectionController->SetSelectionAndActive({first}, first);
		c->frame->StatusTimeout(fmt_tl("%d places don't flicker any more. Undo brings back how it was.", count), 10000);
		EndModal(wxID_OK);
	}

public:
	TimingRepairDialog(agi::Context *c, wxWindow *parent, std::vector<AssDialogue *> const& chosen, std::function<void (std::vector<std::pair<AssDialogue *, int>> const&)> work)
	: wxDialog(parent, -1, _("Flickering subtitles"), wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
	, c(c)
	, on_repair(std::move(work))
	{
		theme::Apply(this);
		int gap = FromDIP(10), edge = FromDIP(20);
		auto sizer = new wxBoxSizer(wxVERTICAL);
		head = new flat::Text(this, "", flat::Text::TITLE);
		note = new flat::Text(this, "", flat::Text::DIM);
		sizer->Add(head, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, edge));
		sizer->AddSpacer(gap / 2);
		sizer->Add(note, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, edge));

		auto options = new wxBoxSizer(wxHORIZONTAL);
		auto slider = [&](wxString const& label, int& value, double least, double most) {
			auto ret = new flat::Slider(this, label, value / 1000., least, most, value / 1000., .05, " s", [this, &value](double x) {
				value = static_cast<int>(x * 100 + .5) * 10;
				Update();
			});
			ret->SetMinSize(FromDIP(wxSize(330, 28)));
			options->Add(ret, wxSizerFlags(1).Center().Border(wxRIGHT, FromDIP(24)));
		};
		slider(_("Close gaps below"), rules.gap, .1, 1);
		slider(_("Shown for at least"), rules.shortest, .2, 2);
		sizer->AddSpacer(gap);
		sizer->Add(options, wxSizerFlags().Expand().Border(wxLEFT, edge));

		list = new flat::ReviewList(this);
		list->SetMinSize(FromDIP(wxSize(400, 120)));
		list->on_select = [this](int n) { Show(n, false); };
		list->on_play = [this](int n) { Show(n, true); };
		list->on_tick = [this](int) { Count(); };
		sizer->AddSpacer(gap);
		sizer->Add(list, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT, edge - FromDIP(8)));

		auto buttons = new wxBoxSizer(wxHORIZONTAL);
		all = new flat::Button(this, _("Tick none"));
		all->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
			auto& rows = list->Rows();
			bool on = std::any_of(rows.begin(), rows.end(), [](auto const& row) { return row.tick == 0; });
			for (auto& row : rows) if (row.tick >= 0) row.tick = on;
			list->Refresh();
			Count();
		});
		buttons->Add(all, wxSizerFlags().Center());
		auto hint = new flat::Text(this, _("Click: look at it. Double click: play it."), flat::Text::LABEL);
		buttons->Add(hint, wxSizerFlags(1).Center().Border(wxLEFT, FromDIP(14)));
		auto cancel = new flat::Button(this, _("Cancel"));
		cancel->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
		ok = new flat::Button(this, _("Repair"), flat::Button::PRIMARY);
		ok->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Repair(); });
		buttons->Add(cancel, wxSizerFlags().Center());
		buttons->Add(ok, wxSizerFlags().Center().Border(wxLEFT, FromDIP(8)));
		sizer->Add(buttons, wxSizerFlags().Expand().Border(wxALL, edge));

		Collect(chosen);
		Update();
		SetSizer(sizer);
		// The explanations need a width before they know how many rows they have
		flat::SetDialogSize(this, {860, std::clamp(250 + 38 * static_cast<int>(shown.size()), 400, 660)}, {760, 360});
		CentreOnParent();
		Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& evt) {
			if (evt.GetKeyCode() == WXK_ESCAPE) EndModal(wxID_CANCEL);
			else if ((evt.GetKeyCode() == WXK_RETURN || evt.GetKeyCode() == WXK_NUMPAD_ENTER) && ok->IsEnabled()) Repair();
			else if (evt.GetKeyCode() == WXK_SPACE && list->Current() >= 0) Show(list->Current(), true);
			else evt.Skip();
		});
	}
	~TimingRepairDialog() { if (c->project->VideoProvider()) c->videoController->Stop(); else c->audioController->Stop(); }
};
}

void ShowTimingRepairDialog(agi::Context *c) {
	if (c->project->VideoProvider()) c->videoController->Stop();
	TimingRepairDialog(c, c->parent, GetFxLines(c), {}).ShowModal();
}

void ShowTimingRepairDialog(agi::Context *c, wxWindow *parent, std::vector<AssDialogue *> const& lines, std::function<void (std::vector<std::pair<AssDialogue *, int>> const&)> repair) {
	if (c->project->VideoProvider()) c->videoController->Stop();
	TimingRepairDialog(c, parent, lines, std::move(repair)).ShowModal();
}
