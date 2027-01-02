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
/// @file simple_pages.cpp
/// @brief The four steps of the simple view

#include "simple_view.h"

#include "ass_dialogue.h"
#include "ass_file.h"
#include "ass_style.h"
#include "async_video_provider.h"
#include "auto4_base.h"
#include "compat.h"
#include "dialog_karaoke_match.h"
#include "dialog_listen.h"
#include "dialogs.h"
#include "font_picker.h"
#include "format.h"
#include "fx_board.h"
#include "fx_gallery.h"
#include "fx_images.h"
#include "fx_library.h"
#include "fx_meeting.h"
#include "fx_params.h"
#include "fx_recipe.h"
#include "fx_strips.h"
#include "fx_title.h"
#include "include/aegisub/context.h"
#include "libresrc/libresrc.h"
#include "line_place.h"
#include "listen/listen.h"
#include "lyrics_export.h"
#include "lyrics_import.h"
#include "options.h"
#include "project.h"
#include "simple_title.h"
#include "simple_widgets.h"
#include "subs_controller.h"
#include "text_file_writer.h"
#include "theme.h"
#include "timing_repair.h"
#include "utils.h"
#include "video_controller.h"
#include "video_frame.h"

#include <libaegisub/format_path.h>
#include <libaegisub/fs.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <wx/menu.h>
#include <wx/sizer.h>
#include <wx/stc/stc.h>
#include <wx/textdlg.h>
#include <wx/tokenzr.h>
#include <wx/utils.h>

namespace {
/// Sentences which flicker or are too short. Their numbers are in the order of the sentences.
TimingFindings FindFlicker(SimpleModel const& model, std::vector<int>& which) {
	std::vector<TimedLine> lines;
	which.clear();
	for (size_t n = 0; n < model.Sentences().size(); ++n) {
		auto const& s = model.Sentences()[n];
		if (!s.IsTimed()) continue;
		TimedLine line;
		line.start = s.start;
		line.end = s.end;
		line.exact = IsSign(*s.main);
		lines.push_back(line);
		which.push_back(static_cast<int>(n));
	}
	return FindTimingRepairs(lines);
}

/// How many of them can be repaired without asking anybody?
int CountFlicker(SimpleModel const& model) {
	std::vector<int> which;
	auto found = FindFlicker(model, which);
	return std::count_if(found.repairs.begin(), found.repairs.end(), [](TimingRepair const& repair) { return repair.sure && repair.new_end != repair.end; });
}

/// Let people decide about sentences whose effects are on top of each other
/// @return Did they?
bool DecideMeetings(SimpleView& view) {
	auto& model = view.Model();
	auto clashes = model.Clashes();
	std::vector<FxMeetingRow> rows;
	for (auto const& clash : clashes) {
		auto const& before = model.Sentences()[clash.before];
		auto const& after = model.Sentences()[clash.after];
		rows.push_back({before.text, after.text, before.end, after.start, clash.tail, clash.lead, clash.choice});
	}
	if (!AskFxGiveWay(view.Context(), &view, rows)) return false;
	wxBusyCursor wait;
	model.Change(_("make room between effects"), [&] {
		for (size_t i = 0; i < rows.size(); ++i) model.SetMeeting(clashes[i].before, rows[i].choice);
	}, &view);
	view.Say(_("Done. Only the effects are different, the times of the sentences are the same."), 6000);
	return true;
}

// ---------------------------------------------------------- 1. The text

class WordsPage final : public SimplePage {
	enum { NORMAL = 0, SECOND = 1, NUMBERS = 2 };
	wxStyledTextCtrl *text;
	flat::Text *hint, *count;
	flat::Button *two, *hear;
	wxTimer timer;
	bool bilingual = false, dirty = false, updating = false, pasted = false;
	int merge = -1;
	std::vector<std::pair<wxString, wxString>> shown;

	static wxString Clean(wxString line) {
		line.Replace("{", "(");
		line.Replace("}", ")");
		return line.Strip(wxString::both);
	}

	/// Sentence of every row, and whether it is the translation
	std::vector<std::pair<int, bool>> Rows() const {
		std::vector<std::pair<int, bool>> ret;
		int n = -1;
		bool open = false; // Could the next row be a translation?
		for (int i = 0; i < text->GetLineCount(); ++i) {
			bool empty = Clean(text->GetLine(i)).empty();
			if (empty) ret.emplace_back(-1, false), open = false;
			else if (bilingual && open) ret.emplace_back(n, true), open = false;
			else ret.emplace_back(++n, false), open = true;
		}
		return ret;
	}

	std::vector<std::pair<wxString, wxString>> Parse() const {
		std::vector<std::pair<wxString, wxString>> ret;
		auto rows = Rows();
		for (size_t i = 0; i < rows.size(); ++i) {
			if (rows[i].first < 0) continue;
			auto line = Clean(text->GetLine(i));
			if (rows[i].second) ret.back().second = line;
			else ret.emplace_back(line, "");
		}
		return ret;
	}

	std::vector<std::pair<wxString, wxString>> Wanted() const {
		std::vector<std::pair<wxString, wxString>> ret;
		for (auto const& s : model.Sentences()) ret.emplace_back(s.text, s.second_text);
		return ret;
	}

	void Decorate() {
		auto rows = Rows();
		text->ClearDocumentStyle();
		for (int i = 0; i < text->GetLineCount(); ++i) {
			bool number = i < static_cast<int>(rows.size()) && rows[i].first >= 0 && !rows[i].second;
			text->MarginSetText(i, number ? std::to_string(rows[i].first + 1) : "");
			text->MarginSetStyle(i, NUMBERS);
			int start = text->PositionFromLine(i);
			text->StartStyling(start);
			text->SetStyling(text->GetLineEndPosition(i) - start, rows[i].second ? SECOND : NORMAL);
		}
		hint->Show(text->GetTextLength() == 0);
		int n = 0, seconds = 0;
		for (auto [row, second] : rows) n = std::max(n, row + 1), seconds += second;
		count->SetText(!n ? wxString() : bilingual ? fmt_tl("%d sentences, %d with translation", n, seconds) : fmt_tl("%d sentences", n));
	}

	void SetStyles() {
		auto const& p = theme::Get();
		auto font = GetFont().Scaled(1.2f);
		text->StyleSetFont(wxSTC_STYLE_DEFAULT, font);
		text->StyleSetForeground(wxSTC_STYLE_DEFAULT, p.text);
		text->StyleSetBackground(wxSTC_STYLE_DEFAULT, p.window);
		text->StyleClearAll();
		text->StyleSetForeground(SECOND, p.dim);
		text->StyleSetFont(NUMBERS, GetFont());
		text->StyleSetForeground(NUMBERS, theme::Blend(p.dim, p.window, .3));
		text->StyleSetBackground(NUMBERS, p.window);
		text->StyleSetBackground(wxSTC_STYLE_LINENUMBER, p.window);
		text->SetBackgroundColour(p.window);
		text->SetCaretForeground(p.accent);
		text->SetCaretWidth(FromDIP(2));
		text->SetSelBackground(true, theme::Blend(p.window, p.accent, .25));
		text->SetSelForeground(false, p.text);
		text->SetExtraAscent(FromDIP(3));
		text->SetExtraDescent(FromDIP(3));
	}

	void ShowModel() {
		wxString all;
		for (auto const& [main, second] : Wanted()) {
			if (!all.empty()) all += "\n";
			all += main;
			if (bilingual) all += "\n" + second;
		}
		updating = true;
		int pos = text->GetCurrentPos(), first = text->GetFirstVisibleLine();
		text->SetText(all);
		text->EmptyUndoBuffer();
		text->GotoPos(std::min(pos, text->GetTextLength()));
		text->SetFirstVisibleLine(first);
		updating = dirty = false;
		merge = -1;
		Decorate();
	}

	void SetBilingual(bool on) {
		bilingual = on;
		two->SetActive(on);
	}

	void Sync() {
		timer.Stop();
		if (!dirty) return;
		dirty = false;
		std::string raw = from_wx(text->GetText());
		if (HasLyricTimes(raw)) {
			auto lyrics = ParseLyrics(raw);
			if (lyrics.timed && !lyrics.lines.empty()) {
				SetBilingual(lyrics.bilingual);
				updating = true;
				model.Import(lyrics);
				updating = false;
				ShowModel();
				view.Say(fmt_tl("These lyrics come with their times: %d sentences are ready. You can choose an effect now.", model.Sentences().size()), 7000);
				return;
			}
		}
		if (pasted && !bilingual && ParseLyrics(raw).bilingual) {
			SetBilingual(true);
			view.Say(_("This looks like lyrics with translation, so every second line is the translation now."), 7000);
			Decorate();
		}
		pasted = false;
		updating = true;
		model.SetTexts(Parse(), bilingual, &merge);
		updating = false;
	}

	/// Let the computer write the text
	void WriteDown() {
		Sync();
		view.Stop();
		if (!model.Sentences().empty() && flat::Ask(&view, GETBUNDLE(easy_write, 24), _("Write everything again?"),
			_("The sentences which are there now will be replaced by what the computer hears. If you already have the lyrics, go on to the next step instead: it finds the times for them."),
			{_("Keep my text"), _("Replace it")}) != 1) return;
		if (!PrepareListening(&view, c)) return;
		auto lines = ListenForText(&view, c);
		if (!lines) return;
		if (lines->empty()) {
			flat::Ask(&view, GETBUNDLE(easy_write, 24), _("No words were found"), _("Maybe nobody sings in this song, or the music is too loud. You can write the text yourself."), {_("OK")});
			return;
		}
		Lyrics lyrics;
		lyrics.timed = true;
		for (auto const& line : *lines) {
			LyricLine row;
			row.start = line.start;
			row.end = line.end;
			for (size_t i = 0; i < line.syllables.size(); ++i) {
				row.text += line.syllables[i];
				row.words.emplace_back(line.times[i], line.syllables[i]);
			}
			lyrics.lines.push_back(std::move(row));
		}
		SetBilingual(false);
		updating = true;
		model.Import(lyrics);
		updating = false;
		ShowModel();
		view.Say(fmt_tl("%d sentences were written down, with their times. The computer makes mistakes: play the song and correct the words.", lines->size()), 9000);
	}

	void OnCaret() {
		if (updating) return;
		auto rows = Rows();
		int line = text->GetCurrentLine();
		if (line < static_cast<int>(rows.size()) && rows[line].first >= 0 && rows[line].first < static_cast<int>(model.Sentences().size()) && rows[line].first != model.Current() && !dirty)
			model.SetCurrent(rows[line].first);
	}

public:
	WordsPage(wxWindow *parent, SimpleView& view) : SimplePage(parent, view) {
		AddHead(_("Write the text"), _("One sentence per line. You can also paste the whole lyrics, or drag a lyrics file into the window."));
		int pad = FromDIP(18);

		auto tools = new wxBoxSizer(wxHORIZONTAL);
		auto import = new flat::Button(this, _("From a file"), flat::Button::NORMAL, GETBUNDLE(easy_import, 18), _("Text, LRC and SRT files. Times are used as well if there are any."));
		import->Bind(wxEVT_BUTTON, [&view](wxCommandEvent&) { view.OpenLyrics(); });
		two = new flat::Button(this, _("With translation"), flat::Button::NORMAL, GETBUNDLE(easy_translate, 18), _("The line below a sentence is its translation. It's shown smaller and below the sentence."));
		two->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
			Sync();
			if (bilingual) {
				bool any = model.IsBilingual();
				SetBilingual(false);
				auto texts = Wanted();
				for (auto& sentence : texts) sentence.second.clear();
				updating = true;
				model.SetTexts(texts, false);
				updating = false;
				ShowModel();
				if (any) this->view.Say(_("The translation was removed. Undo brings it back."));
				return;
			}
			std::vector<std::string> lines;
			for (auto const& s : model.Sentences()) lines.push_back(from_wx(s.text));
			bool pairs = LooksBilingual(lines);
			SetBilingual(true);
			if (pairs) {
				dirty = true;
				Sync();
			}
			ShowModel();
			text->SetFocus();
			if (!pairs && !model.Sentences().empty()) this->view.Say(_("There is an empty line below every sentence now. Write the translation there."), 6000);
		});
		tools->Add(import);
		hear = new flat::Button(this, _("Write it for me"), flat::Button::NORMAL, GETBUNDLE(easy_write, 18), _("No lyrics? The computer listens to the song or to what somebody says and writes it down"));
		hear->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { WriteDown(); });
		tools->Add(two, wxSizerFlags().Border(wxLEFT, FromDIP(8)));
		tools->Add(hear, wxSizerFlags().Border(wxLEFT, FromDIP(8)));
		rows->Add(tools, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, pad));

		auto field = new flat::Field(this, 6);
		text = new wxStyledTextCtrl(field, -1, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE);
		text->SetLexer(wxSTC_LEX_CONTAINER);
		text->SetWrapMode(wxSTC_WRAP_WORD);
		text->SetEOLMode(wxSTC_EOL_LF);
		text->SetUseHorizontalScrollBar(false);
		text->SetMarginCount(1);
		text->SetMarginType(0, wxSTC_MARGIN_RTEXT);
		text->SetMarginWidth(0, FromDIP(38));
		text->SetMarginLeft(FromDIP(10));
		SetStyles();
		field->SetChild(text);
		hint = new flat::Text(text, _("Write or paste the lyrics here.\n\nFor example:\nThe first sentence\nThe second sentence"), flat::Text::DIM);
		hint->SetBackgroundColour(theme::Get().window);
		hint->SetPosition(FromDIP(wxPoint(50, 4)));
		hint->SetSize(FromDIP(wxSize(300, 160)));
		hint->Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&) { text->SetFocus(); });
		rows->Add(field, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT | wxTOP, pad));
		count = new flat::Text(this, "", flat::Text::DIM);
		rows->AddSpacer(FromDIP(8));
		rows->Add(count, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, pad));
		AddFoot(_("Next: set the times"));

		timer.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Sync(); });
		text->Bind(wxEVT_STC_MODIFIED, [this](wxStyledTextEvent& evt) {
			if (updating || !(evt.GetModificationType() & (wxSTC_MOD_INSERTTEXT | wxSTC_MOD_DELETETEXT))) return;
			dirty = true;
			if (evt.GetLinesAdded() > 3) pasted = true;
			timer.StartOnce(pasted ? 50 : 500);
			// The text can't be styled while it's being changed
			CallAfter([this] { Decorate(); });
		});
		text->Bind(wxEVT_STC_UPDATEUI, [this](wxStyledTextEvent& evt) { evt.Skip(); OnCaret(); });
	}

	void Enter() override {
		text->SetFocus();
	}
	void Leave() override { Sync(); merge = -1; }

	void OnChange() override {
		if (updating) return;
		if (model.IsBilingual() && !bilingual) SetBilingual(true);
		dirty = false;
		timer.Stop();
		if (Wanted() != Parse()) ShowModel();
		else Decorate();
	}

	void OnNext() override {
		Sync();
		SimplePage::OnNext();
	}

	bool OnKey(wxKeyEvent& evt) override {
		int key = evt.GetKeyCode();
		if (!evt.ControlDown() || (key != 'Z' && key != 'Y') || wxWindow::FindFocus() != text) return false;
		if (key == 'Z' && !evt.ShiftDown()) {
			if (!text->CanUndo()) { Sync(); return false; }
			text->Undo();
		}
		else {
			if (!text->CanRedo()) return false;
			text->Redo();
		}
		return true;
	}

	wxWindow *Find(std::string const& name) override { return name == "text" ? static_cast<wxWindow *>(text) : name == "field" ? text->GetParent() : name == "import" ? static_cast<wxWindow *>(two) : name == "write" ? hear : nullptr; }
	void Do(std::string const& what) override {
		if (what == "write") WriteDown();
		if (what == "two" && !bilingual) {
			wxCommandEvent evt(wxEVT_BUTTON, two->GetId());
			two->GetEventHandler()->ProcessEvent(evt);
		}
	}
};

// ---------------------------------------------------------- 2. The times

class TimingPage final : public SimplePage {
	flat::Card *automatic;
	flat::HoldPad *pad;
	flat::SentenceList *list;
	flat::Button *back, *again, *stop;
	flat::Notice *flicker;

	int target = -1;         ///< Sentence which gets its time next
	bool running = false;    ///< Is the song playing for that?
	bool chosen = false;     ///< Did people ask for this sentence?
	int down = -1;           ///< Time at which the current sentence starts
	bool with_key = false;
	int open = -1;           ///< Sentence which only has a guessed end
	int stopped = -1;        ///< Where the song was when it was stopped
	int shift_merge = -1, shifted = 0;
	struct Step { int n, start, end; };
	std::vector<Step> history;

	std::vector<Sentence> const& All() const { return model.Sentences(); }
	int Count() const { return static_cast<int>(All().size()); }

	int NextUntimed(int from) const {
		for (int n = from; n < Count(); ++n)
			if (!All()[n].IsTimed()) return n;
		for (int n = 0; n < std::min(from, Count()); ++n)
			if (!All()[n].IsTimed()) return n;
		return -1;
	}

	/// Time people usually need for a text
	static int Guess(wxString const& text) {
		int units = 0;
		bool word = false;
		for (wxUniChar ch : text) {
			if (ch >= 0x2E80) units += 1, word = false;
			else if (ch == ' ') word = false;
			else if (!word) units += 2, word = true;
		}
		return std::clamp(units * 330 + 400, 1200, 7000);
	}

	void Begin() {
		if (!Count()) return;
		if (target < 0 || target >= Count()) target = NextUntimed(0);
		if (target < 0) return view.TogglePlay();
		int now = view.Now(), from = 0;
		if (chosen && All()[target].IsTimed())
			from = All()[target].start - 2500;
		else if (target > 0 && All()[target - 1].IsTimed())
			from = now == stopped || now < All()[target - 1].end ? All()[target - 1].end - 1500 : now;
		else
			from = now > view.Context()->videoController->TimeAtFrame(view.Context()->project->VideoProvider()->GetFrameCount() - 3) ? 0 : now;
		open = -1;
		view.Play(from);
		running = view.IsPlaying();
		UpdatePad();
	}

	/// Everything from the start
	void Watch() {
		int first = -1;
		for (auto const& s : All())
			if (s.IsTimed() && (first < 0 || s.start < first)) first = s.start;
		view.Play(std::max(0, first - 1500));
	}

	void Down(bool key) {
		if (down >= 0) return;
		if (target < 0 && !running) return Watch();
		if (!running) return Begin();
		if (target < 0) return;
		// Nobody is faster than the song
		down = std::max(0, view.Now() - 70);
		with_key = key;
		UpdatePad();
	}

	void Up() {
		if (down < 0) return;
		int start = down, end = view.Now(), n = target;
		down = -1;
		view.Find("strip")->Refresh();
		static_cast<flat::TimeStrip *>(view.Find("strip"))->SetPending(0, 0, "");
		if (n < 0 || n >= Count()) return;
		bool tapped = end - start < 260;
		if (tapped) end = start + Guess(All()[n].text);
		history.push_back({n, All()[n].start, All()[n].end});
		int cut = open >= 0 && open < Count() && open != n && All()[open].end > start ? open : -1;
		// A little overlap only means that the key was released late
		if (cut < 0 && n > 0 && All()[n - 1].IsTimed() && All()[n - 1].end > start && All()[n - 1].end < start + 400 && All()[n - 1].start < start - 300) cut = n - 1;
		Checked(n);
		model.Change(_("set the time"), [&] {
			if (cut >= 0) model.SetTime(cut, All()[cut].start, start);
			model.SetTime(n, start, end);
		});
		open = tapped ? n : -1;
		model.SetCurrent(n);
		list->Reveal(n);
		// Whoever asked for one sentence may want to go on with the ones after it
		target = chosen ? (n + 1 < Count() ? n + 1 : -1) : NextUntimed(n + 1);
		UpdatePad();
		if (target < 0 && !model.CountUntimed()) view.Say(_("Every sentence has its time now. Well done!"));
	}

	void Back() {
		if (history.empty()) return;
		auto last = history.back();
		history.pop_back();
		down = -1;
		if (last.n >= Count()) return history.clear();
		int start = All()[last.n].start;
		view.Stop();
		model.Change(_("set the time"), [&] { model.SetTime(last.n, last.start, last.end); });
		target = last.n;
		open = -1;
		model.SetCurrent(target);
		view.Play(start - 2500);
		running = view.IsPlaying();
		UpdatePad();
	}

	void Shift(int ms) {
		if (shifted == 0) shift_merge = -1;
		shifted += ms;
		shift_merge = model.Change(_("change the time"), [&] {
			for (int n = 0; n < Count(); ++n)
				if (All()[n].IsTimed()) model.SetTime(n, All()[n].start + ms, All()[n].end + ms);
		}, nullptr, shift_merge);
		auto seconds = wxString::Format("%.1f", std::abs(shifted) / 1000.);
		view.Say(shifted == 0 ? _("Back where it was") : shifted < 0 ? fmt_tl("All sentences are %s seconds earlier", seconds) : fmt_tl("All sentences are %s seconds later", seconds));
	}

	/// Let the computer find the times
	void Listen() {
		if (!Count()) return view.Say(_("Write the text first. Then the computer can find out when it's sung."));
		view.Stop();
		int timed = Count() - model.CountUntimed();
		// Nobody wants to lose what was timed by hand
		bool keep = false;
		if (timed) {
			int answer = flat::Choose(&view, GETBUNDLE(easy_listen, 24), fmt_tl("%d sentences have a time already", timed), "", {
				{GETBUNDLE(easy_done, 24), timed < Count() ? _("Keep the times and find the others") : _("Keep the times"), _("Not a single start or end is changed. Only every word gets its time, for effects which follow the singer.")},
				{GETBUNDLE(easy_rewind, 24), _("Find all times again"), _("The times as they are now are thrown away")}});
			if (answer < 0) return;
			keep = answer == 0;
		}
		if (!PrepareListening(&view, c)) return;
		auto lines = model.ToListen();
		std::vector<bool> fixed(Count());
		for (int n = 0; keep && n < Count(); ++n)
			if (All()[n].IsTimed()) fixed[n] = true, lines[n].start = All()[n].start, lines[n].end = All()[n].end;
		if (!(keep ? ListenWithinTimes(&view, c, lines) : ListenForTimes(&view, c, lines))) return;
		int found = 0;
		std::set<int> doubtful;
		for (int n = 0; n < Count(); ++n) {
			if (lines[n].end <= lines[n].start || lines[n].times.empty()) continue;
			++found;
			if (IsDoubtful(lines[n])) doubtful.insert(n);
		}
		if (!found) {
			flat::Ask(&view, GETBUNDLE(easy_listen, 24), _("The text was not found in this song"), _("Are these the right lyrics? If nobody can be understood because the music is too loud, set the times with the space bar."), {_("OK")});
			return;
		}
		model.Change(keep ? _("find the words") : _("find the times"), [&] {
			for (int n = 0; n < Count(); ++n) {
				if (lines[n].end > lines[n].start && !lines[n].times.empty()) model.SetHeard(n, lines[n], fixed[n]);
				else if (!keep) model.SetTime(n, 0, 0);
			}
		});
		if (keep && timed == Count()) {
			history.clear();
			list->SetMarks(doubtful);
			UpdatePad();
			view.Say(found < Count() ? fmt_tl("Every word of %d sentences has its time. The sentences start and end as before.", found) : _("Every word has its time now. The sentences start and end as before."), 9000);
			return;
		}
		if (keep) found = Count() - model.CountUntimed();
		history.clear();
		target = NextUntimed(0);
		list->SetMarks(doubtful);
		UpdatePad();
		int missing = Count() - found;
		if (missing) {
			wxString names;
			int shown = 0;
			for (int n = 0; n < Count() && shown < 4; ++n)
				if (!All()[n].IsTimed()) names += "\n" + All()[n].text, ++shown;
			if (missing > shown) names += "\n...";
			if (flat::Ask(&view, GETBUNDLE(easy_listen, 24), fmt_tl("%d sentences are ready, %d are left", found, missing), _("These were not found in the song. Maybe nobody sings them, like the names of the singer and the writer:") + names, {_("Remove them"), _("Keep them, I set the times")}) == 0) {
				model.Change(_("remove sentences"), [&] {
					for (int n = Count() - 1; n >= 0; --n)
						if (!All()[n].IsTimed()) model.RemoveSentence(n);
				});
				// The numbers are different now
				std::set<int> marks;
				for (int n = 0, k = 0; n < static_cast<int>(lines.size()); ++n) {
					if (lines[n].end <= lines[n].start) continue;
					if (doubtful.count(n)) marks.insert(k);
					++k;
				}
				list->SetMarks(doubtful = marks);
				target = NextUntimed(0);
				missing = 0;
				UpdatePad();
			}
		}
		if (missing) ;
		else if (!doubtful.empty()) view.Say(fmt_tl("All %d sentences have their time, and every word as well. Check the ones with a dot, the computer isn't sure about them.", found), 9000);
		else view.Say(fmt_tl("All %d sentences have their time, and every word as well. Play it once and watch.", found), 7000);
		if (target < 0) Watch();
	}

	/// The user has looked at a sentence
	void Checked(int n) {
		auto marks = list->GetMarks();
		if (marks.erase(n)) list->SetMarks(marks);
	}

	void UpdatePad() {
		automatic->SetStrong(Count() && model.CountUntimed() == Count());
		auto text = [&](int n) { return n >= 0 && n < Count() ? All()[n].text : wxString(); };
		auto state = target < 0 ? flat::HoldPad::FINISHED : down >= 0 ? flat::HoldPad::HOLDING : running ? flat::HoldPad::WAITING : flat::HoldPad::IDLE;
		if (state == flat::HoldPad::FINISHED)
			pad->Set(state, "", _("All sentences have their time"), _("Play it once and watch if everything fits"), "");
		else
			pad->Set(state, text(target - 1), text(target), All()[target].second_text, target + 1 < Count() ? fmt_tl("After that: %s", text(target + 1)) : wxString());
		back->Enable(!history.empty());
		stop->Show(running);
		again->Show(!running);
		again->Enable(model.Current() >= 0);
		// It's only in the way while there is still something to do
		int count = running || down >= 0 || target >= 0 || view.IsLearning() ? 0 : CountFlicker(model);
		if (count) flicker->SetText(count == 1 ? _("One sentence flickers: it's gone for a moment too short to be seen") : fmt_tl("%d places flicker: the text is gone for just a moment", count));
		flicker->Show(count > 0);
		Layout();
	}

	void RepairFlicker() {
		std::vector<AssDialogue *> lines;
		std::map<AssDialogue *, int> numbers;
		for (int n = 0; n < Count(); ++n) {
			if (!All()[n].IsTimed()) continue;
			lines.push_back(All()[n].main);
			numbers[lines.back()] = n;
		}
		ShowTimingRepairDialog(view.Context(), &view, lines, [&](std::vector<std::pair<AssDialogue *, int>> const& changes) {
			std::vector<std::pair<int, int>> ends;
			for (auto const& [line, end] : changes) ends.emplace_back(numbers[line], end);
			wxBusyCursor wait;
			model.Change(_("repair flickering subtitles"), [&] { for (auto [n, end] : ends) model.SetTime(n, All()[n].start, end); });
			view.Say(fmt_tl("%d places don't flicker any more. Undo brings back how it was.", static_cast<int>(ends.size())), 6000);
		});
		UpdatePad();
	}

public:
	TimingPage(wxWindow *parent, SimpleView& view) : SimplePage(parent, view) {
		AddHead(_("Set the times"), _("Start the song. Hold the space bar down while a sentence is sung and let go when it ends. That's all."));
		int pad_size = FromDIP(18), gap = FromDIP(8);
		automatic = new flat::Card(this, GETBUNDLE(easy_listen, 32), _("Let the computer do it"), _("It listens to the song and times every word. Takes about half a minute."), true, [this] { Listen(); });
		rows->Add(automatic, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, pad_size));
		pad = new flat::HoldPad(this);
		pad->on_down = [this] { Down(false); };
		pad->on_up = [this] { if (!with_key) Up(); };
		pad->Bind(wxEVT_KEY_UP, [this](wxKeyEvent& evt) { if (evt.GetKeyCode() == WXK_SPACE && with_key) Up(); });
		rows->Add(pad, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, pad_size));

		auto line = new wxBoxSizer(wxHORIZONTAL);
		auto add = [&](wxString const& label, wxBitmapBundle const& icon, wxString const& tip, std::function<void ()> work) {
			auto button = new flat::Button(this, label, flat::Button::NORMAL, icon, tip);
			button->Bind(wxEVT_BUTTON, [=, this](wxCommandEvent&) { work(); pad->SetFocus(); });
			line->Add(button, wxSizerFlags().Border(wxRIGHT, gap));
			return button;
		};
		back = add(_("Once more"), GETBUNDLE(easy_rewind, 18), _("Go back one sentence and try it again (Backspace)"), [this] { Back(); });
		again = add(_("Start at this sentence"), GETBUNDLE(easy_tap, 18), _("Set the time of the chosen sentence again, and of the ones after it if you want"), [this] {
			chosen = true;
			target = this->model.Current();
			Begin();
		});
		stop = add(_("Pause"), GETBUNDLE(button_pause, 18), _("Stop the song (Esc)"), [this] { this->view.Stop(); });
		rows->AddSpacer(gap);
		rows->Add(line, wxSizerFlags().Border(wxLEFT | wxRIGHT, pad_size));

		list = new flat::SentenceList(this, model);
		list->on_select = [this](int n) {
			if (running) this->view.Stop();
			Checked(n);
			this->model.SetCurrent(n);
			auto const& s = All()[n];
			if (s.IsTimed()) {
				this->view.Seek(s.start);
				static_cast<flat::TimeStrip *>(this->view.Find("strip"))->Reveal(s.start, s.end);
			}
			else
				target = n;
			UpdatePad();
			pad->SetFocus();
		};
		list->on_play = [this](int n) { Checked(n); this->view.PlaySentence(n); };
		rows->AddSpacer(gap);
		rows->Add(list, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT, pad_size));

		flicker = new flat::Notice(this, GETBUNDLE(fx_flicker, 20), _("Have a look"), [this] { CallAfter([this] { RepairFlicker(); }); });
		flicker->Hide();
		rows->Add(flicker, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, pad_size));

		auto all = new wxBoxSizer(wxHORIZONTAL);
		auto label = new flat::Text(this, _("Does everything come too late or too early?"), flat::Text::DIM);
		auto earlier = new flat::Button(this, _("Earlier"), flat::Button::NORMAL, wxBitmapBundle(), _("All sentences 0.1 seconds earlier"));
		auto later = new flat::Button(this, _("Later"), flat::Button::NORMAL, wxBitmapBundle(), _("All sentences 0.1 seconds later"));
		earlier->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Shift(-100); });
		later->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Shift(100); });
		all->Add(label, wxSizerFlags(1).Center());
		all->Add(earlier, wxSizerFlags().Center().Border(wxLEFT, gap));
		all->Add(later, wxSizerFlags().Center().Border(wxLEFT, gap));
		rows->AddSpacer(gap);
		rows->Add(all, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, pad_size));
		AddFoot(_("Next: choose the look"));
	}

	void Enter() override {
		history.clear();
		running = chosen = false;
		down = open = -1;
		shifted = 0;
		target = NextUntimed(0);
		UpdatePad();
		if (target >= 0) list->Reveal(target);
		pad->SetFocus();
	}
	void Leave() override { down = -1; running = false; static_cast<flat::TimeStrip *>(view.Find("strip"))->SetPending(0, 0, ""); }

	void OnChange() override {
		if (!list->GetMarks().empty() && *list->GetMarks().rbegin() >= Count()) list->SetMarks({});
		list->Reload();
		if (target >= Count() || (target >= 0 && !chosen && down < 0 && All()[target].IsTimed()) || (target < 0 && model.CountUntimed())) target = NextUntimed(0);
		UpdatePad();
	}

	void OnCurrent() override {
		list->Refresh();
		list->Reveal(model.Current());
		again->Enable(model.Current() >= 0);
	}

	bool IsBusy() const override { return running || down >= 0; }

	void Tick() override {
		if (running && !view.IsPlaying()) {
			Up();
			running = chosen = false;
			stopped = view.Now();
			UpdatePad();
		}
		// The release of the key can get lost when something else gets the focus
		if (down >= 0 && with_key && !wxGetKeyState(WXK_SPACE)) Up();
		auto strip = static_cast<flat::TimeStrip *>(view.Find("strip"));
		if (down >= 0) strip->SetPending(down, view.Now(), All()[target].text);
		list->SetPlaying(view.IsPlaying() ? model.Find(view.Now()) : -1);
	}

	bool OnKey(wxKeyEvent& evt) override {
		switch (evt.GetKeyCode()) {
			case WXK_SPACE:
				if (evt.IsAutoRepeat()) return true;
				pad->SetFocus();
				if (target < 0 && !running) return false;
				Down(true);
				return true;
			case WXK_BACK: Back(); return true;
			case WXK_ESCAPE: view.Stop(); return true;
			case WXK_DELETE: {
				int n = model.Current();
				if (n >= 0 && !running) model.Change(_("change the time"), [&] { model.SetTime(n, 0, 0); });
				return true;
			}
		}
		return false;
	}

	void OnNext() override {
		if (int missing = model.CountUntimed()) {
			if (missing == Count()) return view.Say(_("Set the time of at least one sentence first, otherwise it's never shown."));
			if (flat::Ask(&view, GETBUNDLE(easy_warning, 24), _("Some sentences don't have a time yet"), fmt_tl("%d sentences wouldn't be shown in the video.", missing), {_("Go on with them"), _("Skip them for now")}) != 1)
				return Enter();
		}
		SimplePage::OnNext();
	}

	wxWindow *Find(std::string const& name) override { return name == "pad" ? static_cast<wxWindow *>(pad) : name == "list" ? static_cast<wxWindow *>(list) : name == "listen" ? automatic : nullptr; }
	void Do(std::string const& what) override {
		if (what == "listen") Listen();
		if (what == "flicker") RepairFlicker();
		if (what == "earlier") Shift(-100);
		if (what == "later") Shift(100);
	}
};

// ----------------------------------------------------------- 3. The look

/// Ready-made looks for the text
struct ReadyLook { const char *name; uint32_t text, border, background; double width; };
const ReadyLook ready_looks[] = {
	{N_("Clean white"), 0xFFFFFF, 0x1A1A26, 0x5B6B86, 1},
	{N_("Warm yellow"), 0xFFE48A, 0x5A3510, 0x8A6A48, 1},
	{N_("Cherry pink"), 0xFFFFFF, 0xE0578F, 0xF3C4D6, 1.15},
	{N_("Sea blue"), 0xFFFFFF, 0x2F7BD0, 0xA9CDEE, 1.15},
	{N_("Mint"), 0xF2FFF8, 0x1F8A68, 0xA4DCC8, 1.15},
	{N_("Fire"), 0xFFF3C4, 0xD3321F, 0x4A1C18, 1.15},
	{N_("Dream violet"), 0xF4E9FF, 0x7B4BC8, 0xC5B2E8, 1.15},
	{N_("Dark on white"), 0x2A2A35, 0xFFFFFF, 0x8C96A8, 1.3},
};

wxColour FromRGB(uint32_t rgb) { return wxColour(rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255); }
agi::Color ToColour(uint32_t rgb) { return agi::Color(rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255); }
std::string ToBGR(agi::Color const& colour) { return agi::format("%02X%02X%02X", static_cast<int>(colour.b), static_cast<int>(colour.g), static_cast<int>(colour.r)); }

class LookPage final : public SimplePage {
	flat::Segments *tabs;
	wxPanel *effects, *looks;
	TitlePage *title;

	// Pieces
	bool puzzle = false;
	flat::Text *head;
	FxBoard *board;
	flat::Text *board_hint;
	flat::Chips *kinds;
	std::vector<std::string> kind_names;
	FxPlace place = FxPlace::In;
	int piece = -1;            ///< Number in the recipe
	wxBoxSizer *first_row;
	flat::Button *keep, *apart;
	FxWorker saver;

	// Effects
	flat::Chips *groups;
	std::vector<std::string> group_names;
	FxGallery *gallery;
	wxPanel *options;
	flat::Segments *scope, *strength;
	flat::Button *other, *none, *translation, *match;
	flat::Notice *meeting;
	wxBoxSizer *dots;
	bool only_one = false;

	// Font and colours
	wxPanel *controls = nullptr;
	std::vector<flat::StyleCard *> cards;
	bool second = false;
	int merge = -1;
	wxString last_state;
	std::map<std::string, std::function<void (AssStyle&)>> queue;
	wxTimer queue_timer;

	int Target() const { return only_one ? std::max(0, model.Current()) : -1; }

	/// Own effects are in the file with everything they consist of, so that it
	/// works for others as well
	static std::string IdOf(FxItem const& item) {
		return item.origin == FxItem::Mine && !item.recipe.empty() ? "=" + item.recipe : item.id;
	}

	/// The effect of the library with that id
	static FxItem const *Known(std::string const& id) {
		auto const& all = FxLibrary::Get().Items();
		auto it = std::find_if(all.begin(), all.end(), [&](auto const& item) { return IdOf(*item) == id; });
		return id.empty() || it == all.end() ? nullptr : it->get();
	}

	/// Effect which is shown as chosen
	SimpleEffect Chosen() const {
		auto effect = model.GetEffect(std::max(0, model.Current()));
		if (effect.id.empty() && !only_one)
			for (size_t n = 0; n < model.Sentences().size() && effect.id.empty(); ++n) effect = model.GetEffect(n);
		return effect;
	}

	void Use(SimpleEffect const& effect) {
		if (model.CountUntimed() == static_cast<int>(model.Sentences().size()))
			return view.Say(_("No sentence has a time yet, so there is nothing to see. Set the times first."));
		view.Stop();
		{
			wxBusyCursor wait;
			model.SetEffect(Target(), effect, &view);
		}
		if (!model.GetError().empty()) {
			view.Say(_("This effect doesn't work with these sentences. Please choose another one."), 6000);
			return;
		}
		if (!effect.id.empty()) PlayOne();
	}

	void PlayOne() {
		int n = model.Current();
		auto const& all = model.Sentences();
		if (n < 0 || !all[n].IsTimed())
			for (n = 0; n < static_cast<int>(all.size()) - 1 && !all[n].IsTimed();) ++n;
		view.PlaySentence(n);
	}

	// ---------------------------------------------------------- Pieces

	static std::mt19937& Random() {
		static std::mt19937 random{std::random_device{}()};
		return random;
	}

	/// Was it checked that the piece works together with all others?
	static bool IsUsable(FxItem const& item) {
		return item.phase != FxItem::Whole && !item.heavy && item.quality == 2 && item.origin != FxItem::Mine;
	}

	/// Places in which a piece is offered
	static bool FitsTo(FxItem const& item, FxPlace place) {
		if (GetFxLength(item) == 3) return place == FxPlace::Line;
		return GetFxPlace(item) == place;
	}

	void ShowBoard() {
		auto recipe = Chosen().Recipe();
		std::vector<FxBoard::Piece> pieces;
		bool taken[4] = {};
		wxString trouble;
		for (size_t i = 0; i < recipe.pieces.size(); ++i) {
			auto item = recipe.pieces[i].Item();
			if (!item) continue;
			FxBoard::Piece shown;
			shown.id = static_cast<int>(i);
			shown.place = GetFxPlace(*item);
			shown.length = std::max(1, GetFxLength(*item));
			shown.name = FxItemTitle(*item);
			shown.trouble = item->phase != FxItem::Whole && item->quality < 2;
			board->Fit(shown, taken);
			if (shown.trouble && trouble.empty()) trouble = shown.name;
			pieces.push_back(std::move(shown));
		}
		board->Set(std::move(pieces), place, piece < static_cast<int>(recipe.pieces.size()) ? piece : -1);
		if (trouble.empty())
			board_hint->SetText(PlaceHint());
		else
			board_hint->SetText(fmt_tl("\"%s\" jumps a little next to the others. Another piece would look better.", trouble));
	}

	wxString PlaceHint() const {
		switch (place) {
			case FxPlace::In: return _("How do the words appear?");
			case FxPlace::Sing: return _("What does a word do at the moment it is sung?");
			case FxPlace::Out: return _("How do the words go away?");
			case FxPlace::Line: return _("Something for the whole sentence, from its start to its end");
			default: return _("Small things which fly around. You can have several of them.");
		}
	}

	void ShowPieces() {
		auto const& kind = kind_names[std::max(0, kinds->GetSelection())];
		std::vector<FxItem const *> items;
		for (auto const& item : FxLibrary::Get().Items()) {
			if (!IsUsable(*item) || !FitsTo(*item, place)) continue;
			if (kind.empty() ? item->origin != FxItem::Original : !item->like.empty() || (kind != "*" && std::find(item->tags.begin(), item->tags.end(), kind) == item->tags.end())) continue;
			items.push_back(item.get());
		}
		if (items.empty() && !kind.empty()) {
			kinds->SetSelection(0);
			return ShowPieces();
		}
		gallery->SetItems(std::move(items));
		SelectPiece();
	}

	void SelectPiece() {
		auto recipe = Chosen().Recipe();
		gallery->Select(piece >= 0 && piece < static_cast<int>(recipe.pieces.size()) ? recipe.pieces[piece].id : "");
	}

	void ChoosePlace(FxPlace new_place, int id) {
		bool other = new_place != place;
		place = new_place;
		piece = id;
		ShowBoard();
		if (other || gallery->GetSelection() == nullptr) ShowPieces();
		else SelectPiece();
		UpdateOptions();
	}

	/// Use other pieces
	void UseRecipe(FxRecipe const& recipe, int chosen) {
		auto effect = Chosen();
		effect.id = recipe.pieces.empty() ? "" : "=" + recipe.Write();
		effect.strength = 1;
		effect.colours.clear();
		piece = chosen;
		Use(effect);
		ShowBoard();
		UpdateOptions();
	}

	void PutPiece(FxItem const& item) {
		auto recipe = Chosen().Recipe();
		FxPiece added;
		added.id = item.id;
		int instead = -1;
		if (GetFxPlace(item) == FxPlace::Extra) {
			auto same = std::find_if(recipe.pieces.begin(), recipe.pieces.end(), [&](FxPiece const& p) { return p.id == item.id; });
			if (same != recipe.pieces.end()) {
				piece = static_cast<int>(same - recipe.pieces.begin());
				ShowBoard();
				UpdateOptions();
				return PlayOne();
			}
			if (piece >= 0 && piece < static_cast<int>(recipe.pieces.size()) && GetFxPlace(*recipe.pieces[piece].Item()) == FxPlace::Extra) instead = piece;
			int count = std::count_if(recipe.pieces.begin(), recipe.pieces.end(), [](FxPiece const& p) { auto i = p.Item(); return i && GetFxPlace(*i) == FxPlace::Extra; });
			if (instead < 0 && count >= 6) return view.Say(_("That's enough flying around. Click on one of the six to replace it."));
		}
		int n = recipe.Put(std::move(added), instead);
		bool several = GetFxLength(item) > 1;
		UseRecipe(recipe, n);
		if (several) view.Say(_("This piece does several things at once, so it takes the place of the others."));
	}

	void RemovePiece(int id) {
		auto recipe = Chosen().Recipe();
		if (id < 0 || id >= static_cast<int>(recipe.pieces.size())) return;
		place = GetFxPlace(*recipe.pieces[id].Item());
		recipe.pieces.erase(recipe.pieces.begin() + id);
		UseRecipe(recipe, -1);
		ShowPieces();
	}

	/// Put any pieces together
	void AnyRecipe() {
		auto any = [&](FxPlace wanted, int length) -> FxItem const * {
			std::vector<FxItem const *> items;
			for (auto const& item : FxLibrary::Get().Items())
				// Not those which only hide the text
				if (IsUsable(*item) && item->origin == FxItem::Original && !item->mod && std::any_of(item->rows.begin(), item->rows.end(), [](FxRow const& row) { return !row.code; }) && GetFxPlace(*item) == wanted && GetFxLength(*item) == length) items.push_back(item.get());
			return items.empty() ? nullptr : items[Random()() % items.size()];
		};
		FxRecipe recipe;
		auto put = [&](FxItem const *item) { if (item) { FxPiece p; p.id = item->id; recipe.Put(std::move(p)); } };
		for (auto p : {FxPlace::In, FxPlace::Sing, FxPlace::Out}) put(any(p, 1));
		if (Random()() % 5 < 2) put(any(FxPlace::Line, 0));
		for (int n = 1 + Random()() % 2; n > 0; --n) put(any(FxPlace::Extra, 0));
		place = FxPlace::In;
		UseRecipe(recipe, 0);
		ShowPieces();
	}

	void KeepMine() {
		auto effect = Chosen();
		auto recipe = effect.Recipe();
		if (recipe.pieces.empty()) return view.Say(_("Put a few pieces together first."));
		int n = 1;
		auto const& all = FxLibrary::Get().Items();
		auto taken = [&](wxString const& name) { return std::any_of(all.begin(), all.end(), [&](auto const& item) { return item->origin == FxItem::Mine && to_wx(item->title) == name; }); };
		while (taken(fmt_tl("My effect %d", n))) ++n;
		wxTextEntryDialog dialog(&view, _("What should it be called?"), _("Keep this effect"), fmt_tl("My effect %d", n));
		theme::Apply(&dialog);
		if (dialog.ShowModal() != wxID_OK) return;
		auto name = dialog.GetValue().Strip(wxString::both);
		if (name.empty()) return;

		FxItem item;
		item.title = from_wx(name);
		item.phase = FxItem::Whole;
		item.kind = FxItem::Particle;
		item.places = "iso";
		item.quality = 2;
		item.recipe = recipe.Write();
		item.rows = recipe.Rows();
		for (auto const& p : recipe.pieces) {
			auto part = p.Item();
			if (!part) continue;
			item.mod = item.mod || part->mod;
			item.random = item.random || part->random;
			if (item.style.empty()) item.style = part->style;
			for (auto const& tag : part->tags)
				if (std::find(item.tags.begin(), item.tags.end(), tag) == item.tags.end()) item.tags.push_back(tag);
		}
		auto saved = FxLibrary::Get().SaveMine(std::move(item));
		auto pictures = std::make_shared<std::vector<std::shared_ptr<VideoFrame>>>();
		saver.Add(fx_strip::MakeScene(*saved), fx_strip::MakeShot(), nullptr, [=, this, id = saved->id](int, std::shared_ptr<VideoFrame> frame, int) {
			pictures->push_back(std::move(frame));
			if (pictures->size() < static_cast<size_t>(fx_strip::frames)) return;
			auto data = fx_strip::Join(*pictures);
			std::ofstream(FxLibrary::StripFile(id), std::ios::binary).write(data.data(), data.size());
			gallery->Forget(id);
		});
		view.Say(fmt_tl("Kept \"%s\". You find it under Effects, My own.", name), 6000);
	}

	void ShowMenu(FxItem const& item, wxPoint pos) {
		if (item.origin != FxItem::Mine) return;
		wxMenu menu;
		menu.Append(1, _("Delete this effect"));
		if (gallery->GetPopupMenuSelectionFromUser(menu, pos) != 1) return;
		FxLibrary::Get().RemoveMine(std::string(item.id));
		ShowGroup();
	}

	// ---------------------------------------------------------- Effects

	void ShowGroup() {
		if (puzzle) return ShowPieces();
		int selection = std::max(0, groups->GetSelection());
		auto const& name = group_names[selection];
		std::vector<FxItem const *> items;
		for (auto const& item : FxLibrary::Get().Items()) {
			if (item->phase != FxItem::Whole || item->heavy) continue;
			bool preset = item->origin == FxItem::Original && item->id[0] == 'p';
			if (name == "*" ? !preset && item->origin != FxItem::Mine && item->like.empty() : name == "mine" ? item->origin == FxItem::Mine : preset && (name == "all" || item->source == name))
				items.push_back(item.get());
		}
		gallery->SetItems(std::move(items));
		auto known = Known(Chosen().id);
		gallery->Select(known ? known->id : "");
	}

	void UpdateOptions() {
		auto effect = Chosen();
		bool any = !effect.id.empty();
		auto recipe = effect.Recipe();
		auto known = Known(effect.id);
		if (!puzzle) gallery->Select(known ? known->id : "");
		scope->SetSelection(only_one);
		// What can be adjusted is the whole effect or one of its pieces
		FxPiece shown;
		if (puzzle) {
			if (piece >= 0 && piece < static_cast<int>(recipe.pieces.size())) shown = recipe.pieces[piece];
		}
		else if (any) {
			shown.id = known ? known->id : effect.id;
			shown.strength = effect.strength;
			shown.colours = effect.colours;
		}
		auto item = shown.Item();
		if (!puzzle && any && !item) item = known;
		strength->SetSelection(shown.strength);
		strength->Enable(puzzle ? item != nullptr : any);
		apart->Enable(any);
		keep->Enable(any);
		other->Enable(std::any_of(recipe.pieces.begin(), recipe.pieces.end(), [](FxPiece const& p) { auto i = p.Item(); return i && i->random; }));
		none->Enable(any || model.HasOtherEffects());
		translation->Show(model.IsBilingual());
		translation->Enable(any);
		translation->SetActive(effect.second);
		match->Show(model.IsBilingual() && any && effect.second);
		ShowMeetings();

		dots->Clear(true);
		if (item) {
			int count = 0;
			for (auto const& param : FindFxParams(item->rows)) {
				if (param.type != FxParam::COLOUR || count == 5) continue;
				if (param.colour == "FFFFFF" || param.colour == "000000") continue;
				++count;
				auto now = shown.colours.count(param.colour) ? shown.colours[param.colour] : param.colour;
				long bgr = strtol(now.c_str(), nullptr, 16);
				auto dot = new flat::ColourDot(options, "", _("Colour of the effect, click to change it"), [=, this] {
					// The dots are made again when something changes
					CallAfter([=, this] {
						GetColorFromUser(this, agi::Color(bgr & 255, bgr >> 8 & 255, bgr >> 16 & 255), false, [&](agi::Color colour) { picked = ToBGR(colour); });
						if (picked.empty()) return;
						auto next = shown;
						next.colours[param.colour] = picked;
						if (picked == param.colour) next.colours.erase(param.colour);
						picked.clear();
						Adjust(next);
					});
				});
				dot->SetColour(wxColour(bgr & 255, bgr >> 8 & 255, bgr >> 16 & 255));
				dots->Add(dot, wxSizerFlags().Center().Border(wxRIGHT, FromDIP(6)));
			}
		}
		options->Layout();
		effects->Layout();
	}
	std::string picked;

	/// Say if sentences are still there when the next one appears
	void ShowMeetings() {
		auto clashes = model.Clashes();
		int count = static_cast<int>(clashes.size());
		int open = std::count_if(clashes.begin(), clashes.end(), [](auto const& clash) { return clash.choice == FxGiveWay::NOBODY_ASKED; });
		if (open) meeting->SetText(open == 1 ? _("At one place, a sentence isn't gone yet when the next one appears") : fmt_tl("At %d places, a sentence isn't gone yet when the next one appears", open), _("Decide"), true);
		else if (count) meeting->SetText(_("Sentences close to each other: as you wanted it"), _("Choose again"), false);
		meeting->Show(count > 0 && !view.IsLearning());
	}

	/// Which character of the translation belongs to which word of the original?
	void MatchTranslation() {
		std::vector<KaraokePair> pairs;
		std::vector<int> which;
		size_t current = 0;
		for (int n = 0; n < static_cast<int>(model.Sentences().size()); ++n) {
			auto const& s = model.Sentences()[n];
			if (!s.IsTimed() || !s.second || s.second_text.empty() || !model.GetEffect(n).second) continue;
			KaraokePair pair;
			pair.original = model.GetMainKaraoke(n, pair.guessed);
			pair.translation = model.GetSecondKaraoke(n);
			if (pair.translation.empty()) pair.translation = from_wx(s.second_text);
			pair.start = s.start;
			pair.end = s.end;
			if (n <= model.Current()) current = pairs.size();
			pairs.push_back(std::move(pair));
			which.push_back(n);
		}
		if (pairs.empty()) return view.Say(_("No sentence with a translation has a time yet"));
		view.Stop();
		if (!EditKaraokePairs(c, &view, pairs, current)) return;
		wxBusyCursor wait;
		model.Change(_("match the translation"), [&] {
			for (size_t i = 0; i < pairs.size(); ++i)
				if (pairs[i].use && !pairs[i].result.empty()) model.SetSecondKaraoke(which[i], pairs[i].result);
		}, &view);
		view.Say(_("The translation lights up together with the original now"), 6000);
		PlayOne();
	}

	/// Use the effect or the chosen piece with other settings
	void Adjust(FxPiece const& changed) {
		auto effect = Chosen();
		if (!puzzle) {
			effect.strength = changed.strength;
			effect.colours = changed.colours;
			return Use(effect);
		}
		auto recipe = effect.Recipe();
		if (piece < 0 || piece >= static_cast<int>(recipe.pieces.size())) return;
		recipe.pieces[piece] = changed;
		UseRecipe(recipe, piece);
	}

	void MakeEffects() {
		effects = new wxPanel(this, -1, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxCLIP_CHILDREN);
		theme::Apply(effects);
		auto all = new wxBoxSizer(wxVERTICAL);
		int gap = FromDIP(8);

		std::vector<wxString> labels{_("All")};
		group_names = {"all"};
		bool others = false;
		for (auto const& item : FxLibrary::Get().Items()) {
			if (item->phase != FxItem::Whole || item->heavy) continue;
			if (item->origin == FxItem::Mine) continue;
			if (item->origin == FxItem::Original && item->id[0] == 'p') {
				if (std::find(group_names.begin(), group_names.end(), item->source) != group_names.end()) continue;
				group_names.push_back(item->source);
				labels.push_back(wxGetTranslation(to_wx(item->source)));
			}
			else
				others = true;
		}
		group_names.push_back("mine"), labels.push_back(_("My own"));
		if (others) group_names.push_back("*"), labels.push_back(_("Many more"));
		groups = new flat::Chips(effects, labels, false, [this] { ShowGroup(); });
		groups->SetMinSize(wxSize(-1, groups->Layout(FromDIP(394))));
		groups->SetSelection(0);

		board = new FxBoard(effects, FromDIP(394));
		board->on_select = [this](FxPlace new_place, int id) { CallAfter([=, this] { ChoosePlace(new_place, id); }); };
		board->on_remove = [this](int id) { CallAfter([=, this] { RemovePiece(id); }); };
		board_hint = new flat::Text(effects, PlaceHint(), flat::Text::LABEL);
		kind_names = {"", "*", "节拍", "缩放", "旋转", "变色", "发光"};
		std::vector<wxString> kind_labels{_("Recommended"), _("All")};
		for (size_t i = 2; i < kind_names.size(); ++i) kind_labels.push_back(wxGetTranslation(to_wx(kind_names[i])));
		kinds = new flat::Chips(effects, kind_labels, false, [this] {
			// Following the music is something for the whole sentence
			if (kind_names[std::max(0, kinds->GetSelection())] == "节拍" && place != FxPlace::Line && place != FxPlace::Extra) {
				auto recipe = Chosen().Recipe();
				int there = -1;
				for (size_t i = 0; i < recipe.pieces.size(); ++i)
					if (auto item = recipe.pieces[i].Item(); item && GetFxPlace(*item) == FxPlace::Line) there = static_cast<int>(i);
				return ChoosePlace(FxPlace::Line, there);
			}
			ShowPieces();
		});
		kinds->SetMinSize(wxSize(-1, kinds->Layout(FromDIP(394))));
		kinds->SetSelection(0);
		all->Add(groups, wxSizerFlags().Expand());
		all->Add(board, wxSizerFlags().Expand());
		all->Add(board_hint, wxSizerFlags().Expand().Border(wxTOP | wxBOTTOM, gap));
		all->Add(kinds, wxSizerFlags().Expand());

		auto area = new wxBoxSizer(wxHORIZONTAL);
		gallery = new FxGallery(effects);
		gallery->SetSimple();
		gallery->SetMinSize(FromDIP(wxSize(200, 120)));
		gallery->on_menu = [this](FxItem const& item, wxPoint pos) { ShowMenu(item, pos); };
		gallery->on_select = [this](FxItem const& item) {
			if (puzzle) return CallAfter([=, this, id = item.id] { if (auto found = FxLibrary::Get().Find(id)) PutPiece(*found); });
			auto effect = Chosen();
			auto id = IdOf(item);
			if (effect.id != id) {
				effect.id = id;
				effect.colours.clear();
				effect.seed = 1;
			}
			CallAfter([=, this] { Use(effect); });
		};
		auto bar = new flat::ScrollBar(effects);
		bar->Follow(gallery);
		area->Add(gallery, wxSizerFlags(1).Expand());
		area->Add(bar, wxSizerFlags().Expand());
		all->Add(area, wxSizerFlags(1).Expand().Border(wxTOP, gap));

		options = new wxPanel(effects, -1, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxCLIP_CHILDREN);
		theme::Apply(options);
		auto lines = new wxBoxSizer(wxVERTICAL);
		auto button = [&](wxString const& label, wxBitmapBundle const& icon, wxString const& tip, std::function<void ()> work) {
			auto ret = new flat::Button(options, label, flat::Button::NORMAL, icon, tip);
			ret->Bind(wxEVT_BUTTON, [=](wxCommandEvent&) { work(); });
			return ret;
		};
		auto first = new wxBoxSizer(wxHORIZONTAL);
		first_row = first;
		first->Add(button(_("Surprise me"), GETBUNDLE(easy_magic, 18), _("Choose any of the effects"), [this] {
			if (puzzle) return AnyRecipe();
			std::vector<FxItem const *> items;
			auto now = Chosen().id;
			for (auto const& item : FxLibrary::Get().Items())
				if (item->phase == FxItem::Whole && item->origin == FxItem::Original && item->id[0] == 'p' && item->id != now) items.push_back(item.get());
			if (items.empty()) return;
			auto item = items[Random()() % items.size()];
			groups->SetSelection(0);
			SimpleEffect effect;
			effect.id = item->id;
			effect.second = Chosen().second;
			Use(effect);
			ShowGroup();
		}));
		other = button(_("Shuffle"), GETBUNDLE(easy_dice, 18), _("The same effect, but stars, petals and so on are at other places"), [this] {
			auto effect = Chosen();
			++effect.seed;
			Use(effect);
		});
		none = button(_("No effect"), GETBUNDLE(easy_none, 18), _("Only show the text"), [this] { Use({}); });
		apart = button(_("Change it"), GETBUNDLE(easy_puzzle, 18), _("Take this effect apart and replace pieces of it"), [this] { ShowTab(1); });
		keep = button(_("Keep it"), GETBUNDLE(easy_save, 18), _("Keep what you have put together, so that you can use it for other songs, too"), [this] { CallAfter([this] { KeepMine(); }); });
		first->Add(other, wxSizerFlags().Border(wxLEFT, gap));
		first->Add(none, wxSizerFlags().Border(wxLEFT, gap));
		first->Add(apart, wxSizerFlags().Border(wxLEFT, gap));
		first->Add(keep, wxSizerFlags().Border(wxLEFT, gap));
		lines->Add(first);

		auto name = [&](wxString const& label) { return new flat::Text(options, label, flat::Text::LABEL); };
		auto line = new wxBoxSizer(wxHORIZONTAL);
		strength = new flat::Segments(options, {_("Soft"), _("Medium"), _("Strong")}, {_("Less movement"), _("As in the picture"), _("More movement")}, [this](int n) {
			auto effect = Chosen();
			FxPiece changed;
			if (puzzle) {
				auto recipe = effect.Recipe();
				if (piece < 0 || piece >= static_cast<int>(recipe.pieces.size())) return;
				changed = recipe.pieces[piece];
			}
			else
				changed.colours = effect.colours;
			changed.strength = n;
			Adjust(changed);
		});
		dots = new wxBoxSizer(wxHORIZONTAL);
		line->Add(name(_("Movement")), wxSizerFlags().Center().Border(wxRIGHT, gap));
		line->Add(strength, wxSizerFlags().Center());
		line->AddSpacer(FromDIP(16));
		line->Add(dots, wxSizerFlags().Center());
		lines->Add(line, wxSizerFlags().Border(wxTOP, gap));

		auto last = new wxBoxSizer(wxHORIZONTAL);
		scope = new flat::Segments(options, {_("All sentences"), _("Only this one")}, {_("Every sentence gets the effect"), _("Only the chosen sentence gets another effect. Click on a block below the video to choose one.")}, [this](int n) {
			only_one = n;
			UpdateOptions();
			if (only_one && this->model.CurrentSentence()) this->view.Say(fmt_tl("The next effect is only for: %s", this->model.CurrentSentence()->text));
		});
		translation = button(_("Translation, too"), GETBUNDLE(easy_translate, 18), _("Use the same effect for the translation. Otherwise it's only faded in and out."), [this] {
			auto effect = Chosen();
			effect.second = !effect.second;
			Use(effect);
		});
		last->Add(name(_("Used for")), wxSizerFlags().Center().Border(wxRIGHT, gap));
		last->Add(scope, wxSizerFlags().Center());
		match = button("", GETBUNDLE(fx_match, 18), _("Look which characters of the translation light up together with which word, and correct it"), [this] { CallAfter([this] { MatchTranslation(); }); });
		last->Add(translation, wxSizerFlags().Center().Border(wxLEFT, gap));
		last->Add(match, wxSizerFlags().Center().Border(wxLEFT, FromDIP(4)));
		lines->Add(last, wxSizerFlags().Border(wxTOP, gap));
		options->SetSizer(lines);
		meeting = new flat::Notice(effects, GETBUNDLE(fx_meeting, 20), _("Decide"), [this] { CallAfter([this] { DecideMeetings(view); }); });
		meeting->Hide();
		all->Add(meeting, wxSizerFlags().Expand().Border(wxTOP, FromDIP(10)));
		all->Add(options, wxSizerFlags().Expand().Border(wxTOP, FromDIP(12)));
		effects->SetSizer(all);
	}

	// ------------------------------------------------- Font and colours

	/// Height of the script and space below the text in percent
	double Height() const { return std::max(1, c->ass->GetScriptInfoAsInt("PlayResY")); }
	double GetPlace(AssStyle const& style) const {
		int row = (style.alignment - 1) / 3;
		double low = row == 0 ? style.Margin[2] : row == 1 ? (Height() - style.fontsize) / 2 : Height() - style.Margin[2] - style.fontsize;
		return std::clamp(low * 100 / Height(), 0., 92.);
	}
	/// Do both styles belong together, so that one has to stay above the other?
	bool AreStacked() const {
		auto main = model.GetStyle(false), below = model.GetStyle(true);
		return main && below && main != below && (main->alignment - 1) / 3 == 0 && (below->alignment - 1) / 3 == 0;
	}

	void Flush() {
		queue_timer.Stop();
		if (queue.empty()) return;
		auto work = std::move(queue);
		queue.clear();
		merge = model.ChangeStyle(second, [&](AssStyle& style) { for (auto const& [key, change] : work) change(style); }, nullptr, merge);
		last_state = State();
	}

	void Later(std::string const& key, std::function<void (AssStyle&)> change) {
		if (queue.empty()) ShowText();
		queue[key] = std::move(change);
		// It isn't one of the ready-made looks any more
		if (key == "text" || key == "edge")
			for (auto card : cards) card->SetActive(false);
		if (!queue_timer.IsRunning()) queue_timer.StartOnce(60);
	}

	/// Changes are only useful if there is any text to see
	void ShowText() {
		if (view.IsPlaying() || model.Find(view.Now()) >= 0) return;
		auto const& all = model.Sentences();
		int n = std::max(0, model.Current());
		for (size_t i = 0; i < all.size(); ++i, n = (n + 1) % all.size())
			if (all[n].IsTimed()) return view.Seek((all[n].start + all[n].end) / 2);
	}

	/// Keep the sentence above its translation after one of them has changed
	void Stack(double place) {
		if (!AreStacked()) return;
		auto main = const_cast<AssStyle *>(model.GetStyle(false)), below = const_cast<AssStyle *>(model.GetStyle(true));
		below->Margin[2] = static_cast<int>(place * Height() / 100);
		main->Margin[2] = below->Margin[2] + static_cast<int>(below->fontsize * 1.35);
		below->UpdateData();
		main->UpdateData();
	}

	void SetPlace(double place) {
		ShowText();
		bool stacked = AreStacked();
		auto change = [=, this](AssStyle& style) {
			if (stacked) return;
			style.alignment = (style.alignment - 1) % 3 + 1;
			style.Margin[2] = static_cast<int>(std::min(place, 97 - style.fontsize * 100 / Height()) * Height() / 100);
		};
		if (!stacked) return Later("place", change);
		merge = model.Change(_("change the look"), [&] { Stack(place); }, nullptr, merge);
		last_state = State();
	}

	wxString State() const {
		wxString ret;
		for (bool n : {false, true})
			if (auto style = model.GetStyle(n)) ret += to_wx(style->GetEntryData()) + "\n";
		return ret + (second ? "2" : "1");
	}

	void MakeControls() {
		auto style = model.GetStyle(second);
		if (!style && second) { second = false; style = model.GetStyle(false); }
		last_state = State();
		merge = -1;
		looks->Freeze();
		if (controls) controls->Destroy();
		cards.clear();
		controls = new wxPanel(looks, -1, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxCLIP_CHILDREN);
		theme::Apply(controls);
		auto all = new wxBoxSizer(wxVERTICAL);
		controls->SetSizer(all);
		looks->GetSizer()->Add(controls, wxSizerFlags(1).Expand());
		int gap = FromDIP(8);
		if (!style) {
			looks->Layout();
			looks->Thaw();
			return;
		}

		if (model.IsBilingual()) {
			auto which = new flat::Segments(controls, {_("Sentences"), _("The translation")}, {"", ""}, [this](int n) { CallAfter([=, this] { Flush(); second = n; MakeControls(); }); });
			which->SetSelection(second);
			all->Add(which, wxSizerFlags().Border(wxBOTTOM, FromDIP(10)));
		}

		double normal_border = std::max(1., std::round(style->fontsize * .45) / 10);
		auto grid = new wxGridSizer(4, gap, gap);
		for (auto const& look : ready_looks) {
			auto card = new flat::StyleCard(controls, {wxGetTranslation(look.name), style->font, FromRGB(look.text), FromRGB(look.border), FromRGB(look.background), style->bold, 4 * look.width}, [this, &look, normal_border] {
				CallAfter([=, this, &look] {
					ShowText();
					Later("look", [&look, normal_border](AssStyle& s) {
						s.primary = ToColour(look.text);
						s.outline = ToColour(look.border);
						s.secondary = ToColour(look.border);
						s.shadow = agi::Color(0, 0, 0, 120);
						s.outline_w = std::round(normal_border * look.width * 10) / 10;
					});
					Flush();
					MakeControls();
				});
			});
			card->SetActive(style->primary == ToColour(look.text) && style->outline == ToColour(look.border));
			cards.push_back(card);
			grid->Add(card, wxSizerFlags().Expand());
		}
		all->Add(grid, wxSizerFlags().Expand());

		auto font_line = new wxBoxSizer(wxHORIZONTAL);
		auto font = new flat::Button(controls, fmt_tl("Font: %s", FontLabel(style->font)), flat::Button::NORMAL, GETBUNDLE(easy_text, 18), _("Choose another font"));
		font->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
			CallAfter([this] {
				auto picked = PickFont(&view, model.GetStyle(second)->font);
				if (!picked) return;
				Later("font", [name = *picked](AssStyle& s) { s.font = name; });
				Flush();
				MakeControls();
			});
		});
		auto bold = new flat::Button(controls, _("Bold text"), flat::Button::NORMAL);
		bold->SetActive(style->bold);
		bold->Bind(wxEVT_BUTTON, [=, this](wxCommandEvent&) {
			bool on = !bold->IsActive();
			bold->SetActive(on);
			Later("bold", [=](AssStyle& s) { s.bold = on; });
		});
		font_line->Add(font, wxSizerFlags(1));
		font_line->Add(bold, wxSizerFlags().Border(wxLEFT, gap));
		all->Add(font_line, wxSizerFlags().Expand().Border(wxTOP, FromDIP(12)));

		auto slider = [&](wxString const& label, double value, double low, double high, double normal, double step, std::function<void (double)> change) {
			all->Add(new flat::Slider(controls, label, std::clamp(std::round(value / step) * step, low, high), low, high, normal, step, "", std::move(change)), wxSizerFlags().Expand().Border(wxTOP, FromDIP(3)));
		};
		int lines = static_cast<int>(Height()), columns = c->ass->GetScriptInfoAsInt("PlayResX");
		double height = SimpleModel::GetScale(columns > 0 ? columns : lines * 16 / 9, lines) * 1080;
		auto add_colours = new wxBoxSizer(wxHORIZONTAL);
		add_colours->Add(new flat::Swatch(controls, _("Colour of the text"), ToBGR(style->primary), [this](std::string bgr) {
			long value = strtol(bgr.c_str(), nullptr, 16);
			Later("text", [=](AssStyle& s) { s.primary = agi::Color(value & 255, value >> 8 & 255, value >> 16 & 255); });
		}, true), wxSizerFlags(1));
		add_colours->Add(new flat::Swatch(controls, _("Colour of the edge"), ToBGR(style->outline), [this](std::string bgr) {
			long value = strtol(bgr.c_str(), nullptr, 16);
			Later("edge", [=](AssStyle& s) { s.outline = agi::Color(value & 255, value >> 8 & 255, value >> 16 & 255); });
		}, true), wxSizerFlags(1).Border(wxLEFT, FromDIP(20)));
		all->Add(add_colours, wxSizerFlags().Expand().Border(wxTOP, FromDIP(8)));
		// Sizes as people see them: 100 is what fits to most videos
		double full = height * (second ? .047 : .078);
		slider(_("Size"), style->fontsize / full * 100, 40, 220, 100, 1, [=, this](double value) {
			double place = AreStacked() ? GetPlace(*model.GetStyle(true)) : -1;
			Later("size", [=, this](AssStyle& s) {
				s.fontsize = std::round(full * value / 100 * 10) / 10;
				if (place >= 0) Stack(place);
			});
		});
		slider(_("Edge width"), style->outline_w / (height * .0035) * 10, 0, 40, 10, 1, [=, this](double value) { Later("width", [=](AssStyle& s) { s.outline_w = std::round(value / 10 * height * .0035 * 10) / 10; }); });
		slider(_("Shadow"), style->shadow_w / (height * .0017) * 10, 0, 50, 10, 1, [=, this](double value) { Later("shadow", [=](AssStyle& s) { s.shadow_w = std::round(value / 10 * height * .0017 * 10) / 10; }); });
		auto lowest = AreStacked() ? model.GetStyle(true) : style;
		slider(_("Height above the lower edge"), GetPlace(*lowest), 0, 92, lines > columns && columns > 0 ? 14 : 6, 1, [this](double value) { SetPlace(value); });
		all->AddStretchSpacer();
		controls->Layout();
		looks->Layout();
		looks->Thaw();
	}

	void ShowTab(int n) {
		Flush();
		if (title->Window()->IsShown()) title->Leave();
		tabs->SetSelection(n);
		effects->Show(n < 2);
		looks->Show(n == 2);
		title->Window()->Show(n == 3);
		if (n == 3) {
			view.Stop();
			Layout();
			title->Enter();
		}
		else if (n == 2) {
			view.Stop();
			MakeControls();
			ShowText();
		}
		else {
			puzzle = n == 1;
			groups->Show(!puzzle);
			for (wxWindow *part : std::initializer_list<wxWindow *>{board, board_hint, kinds}) part->Show(puzzle);
			apart->Show(!puzzle);
			head->SetText(puzzle ? _("Click on a place, then choose a piece below. Every combination works.") : _("Click on an effect and it's played at once. You can change your mind as often as you want."));
			keep->Show(puzzle);
			gallery->SetEmptyText(puzzle ? _("Nothing of this kind") : _("You don't have any effects of your own yet.\nPut one together from pieces and keep it."));
			if (puzzle) {
				piece = Chosen().Recipe().pieces.empty() ? -1 : 0;
				if (auto recipe = Chosen().Recipe(); piece == 0 && recipe.pieces[0].Item()) place = GetFxPlace(*recipe.pieces[0].Item());
				ShowBoard();
			}
			ShowGroup();
			UpdateOptions();
			effects->Layout();
		}
		Layout();
		Refresh();
	}

public:
	LookPage(wxWindow *parent, SimpleView& view) : SimplePage(parent, view) {
		head = AddHead(_("Choose the look"), _("Click on an effect and it's played at once. You can change your mind as often as you want."));
		int pad = FromDIP(18);
		tabs = new flat::Segments(this, {_("Effects"), _("Build your own"), _("Font and colours"), _("Title")}, {_("Ready-made effects"), _("Put your own effect together from small pieces"), "", _("The name of the song before the first sentence")}, [this](int n) { ShowTab(n); });
		rows->AddSpacer(FromDIP(12));
		rows->Add(tabs, wxSizerFlags().Border(wxLEFT | wxRIGHT, pad));
		MakeEffects();
		looks = new wxPanel(this, -1, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxCLIP_CHILDREN);
		theme::Apply(looks);
		looks->SetSizer(new wxBoxSizer(wxVERTICAL));
		looks->Hide();
		rows->AddSpacer(FromDIP(12));
		title = MakeTitlePage(this, view);
		title->Window()->Hide();
		for (auto part : {effects, looks, title->Window()}) rows->Add(part, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT, pad));
		AddFoot(_("Next: finish the video"));
		queue_timer.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Flush(); });
	}

	void Enter() override {
		only_one = false;
		second = false;
		auto now = Chosen().id;
		auto item = Known(now);
		// Somebody's own one
		ShowTab(!now.empty() && !item);
		if (item)
			if (item->id[0] != 'p')
				if (auto it = std::find(group_names.begin(), group_names.end(), item->origin == FxItem::Mine ? "mine" : "*"); it != group_names.end()) groups->SetSelection(it - group_names.begin());
		ShowGroup();
		ShowText();
	}
	void Leave() override {
		Flush();
		merge = -1;
		if (title->Window()->IsShown()) title->Leave();
	}

	void OnChange() override {
		if (title->Window()->IsShown()) return title->OnChange();
		if (effects->IsShown()) {
			if (puzzle) ShowBoard();
			return UpdateOptions();
		}
		// Undo, or a change from somewhere else
		if (queue.empty() && State() != last_state) CallAfter([this] { if (looks->IsShown() && State() != last_state) MakeControls(); });
	}

	void OnCurrent() override {
		if (!effects->IsShown()) return;
		if (puzzle) ShowBoard();
		UpdateOptions();
	}

	bool IsBusy() const override { return !queue.empty() || wxGetMouseState().LeftIsDown(); }

	void OnNext() override {
		Flush();
		auto clashes = model.Clashes();
		if (!view.IsLearning() && std::any_of(clashes.begin(), clashes.end(), [](auto const& clash) { return clash.choice == FxGiveWay::NOBODY_ASKED; }))
			DecideMeetings(view);
		SimplePage::OnNext();
	}

	void Do(std::string const& what) override {
		auto rest = what.substr(what.find(':') + 1);
		if (what.compare(0, 4, "tab:") == 0) return ShowTab(rest == "puzzle" ? 1 : rest == "looks" ? 2 : rest == "title" ? 3 : 0);
		if (what == "meeting" || what == "match") {
			if (!effects->IsShown()) ShowTab(0);
			if (what == "match") return MatchTranslation();
			if (!model.Clashes().empty()) { DecideMeetings(view); return; }
			return view.Say(_("No effects get in the way of each other"));
		}
		if (what == "none") {
			if (!effects->IsShown()) ShowTab(0);
			return Use({});
		}
		auto item = FxLibrary::Get().Find(rest);
		if (!item) return;
		if (what.compare(0, 6, "piece:") == 0) {
			ShowTab(1);
			ChoosePlace(GetFxPlace(*item), -1);
			return PutPiece(*item);
		}
		ShowTab(0);
		SimpleEffect effect;
		effect.id = IdOf(*item);
		effect.second = Chosen().second;
		Use(effect);
		groups->SetSelection(0);
		for (size_t i = 0; i < group_names.size(); ++i)
			if (group_names[i] == (item->origin == FxItem::Mine ? "mine" : item->origin == FxItem::Original && item->id[0] == 'p' ? "all" : "*")) groups->SetSelection(static_cast<int>(i));
		ShowGroup();
	}

	wxWindow *Find(std::string const& name) override {
		if (name == "tab effects" || name == "tab puzzle" || name == "tab looks" || name == "tab title") { ShowTab(name == "tab title" ? 3 : name == "tab looks" ? 2 : name == "tab puzzle"); return tabs; }
		if (name == "board") return puzzle && effects->IsShown() ? board : nullptr;
		return name == "gallery" ? static_cast<wxWindow *>(gallery) : name == "tabs" ? static_cast<wxWindow *>(tabs) : name == "options" ? options : name == "looks" && looks->IsShown() ? looks : name == "title" && title->Window()->IsShown() ? title->Window() : nullptr;
	}
};

// ------------------------------------------------------------- 4. Finish

/// Something which could be wrong with the subtitles
struct Problem {
	wxString text, fix;
	std::function<void ()> work;
};

class ExportPage final : public SimplePage {
	wxPanel *checks = nullptr;
	flat::Chips *quality, *sound, *encoder;
	flat::Text *card_text; ///< Can the graphics card help?
	wxTimer look;
	flat::Card *video, *transparent, *clip, *lyrics;

	void ShowGraphicsCard() {
		bool known = true;
		wxString brief = _("Takes longer"), all = _("The processor encodes the video. That takes longer.");
		if (encoder->GetSelection() == 0) all = DescribeGraphicsCard(c, known, &brief);
		card_text->SetText(brief);
		card_text->SetToolTip(all);
		encoder->SetToolTip(all);
		if (!known) look.StartOnce(300);
	}

	std::vector<Problem> FindProblems() {
		std::vector<Problem> ret;
		auto const& all = model.Sentences();
		int count = static_cast<int>(all.size());
		auto change = [this](std::function<void ()> work) {
			return [=, this] {
				wxBusyCursor wait;
				model.Change(_("repair"), work, &view);
				view.Say(_("Repaired. Undo brings back how it was before."));
			};
		};

		if (int n = model.CountUntimed())
			ret.push_back({fmt_tl("%d sentences don't have a time and won't be shown", n), _("Set the times"), [this] { view.Go(1); }});

		// In the order in which they are shown
		std::vector<int> order;
		for (int n = 0; n < count; ++n) if (all[n].IsTimed()) order.push_back(n);
		std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return all[a].start < all[b].start; });
		int overlaps = 0;
		for (size_t i = 0; i < order.size(); ++i) {
			auto const& s = all[order[i]];
			if (i + 1 < order.size() && s.end > all[order[i + 1]].start + 300) ++overlaps;
		}
		if (overlaps && overlaps * 2 < static_cast<int>(order.size()) + 2)
			ret.push_back({fmt_tl("%d sentences are still there when the next one starts", overlaps), _("Repair"), change([=, this] {
				for (size_t i = 0; i + 1 < order.size(); ++i) {
					auto const& s = model.Sentences()[order[i]];
					int next = model.Sentences()[order[i + 1]].start;
					if (s.end > next && next > s.start + 200) model.SetTime(order[i], s.start, next);
				}
			})});
		// The tutorial only shows one thing after the other
		if (int flicker = view.IsLearning() ? 0 : CountFlicker(model))
			ret.push_back({fmt_tl("%d places flicker: gaps or sentences which are too short to be seen", flicker), _("Repair"), change([this] {
				std::vector<int> which;
				for (auto const& repair : FindFlicker(model, which).repairs)
					if (repair.sure && repair.new_end != repair.end)
						for (size_t n : repair.lines) model.SetTime(which[n], model.Sentences()[which[n]].start, repair.new_end);
			})});
		auto clashes = view.IsLearning() ? std::vector<SimpleModel::Meeting>() : model.Clashes();
		if (int open = std::count_if(clashes.begin(), clashes.end(), [](auto const& clash) { return clash.choice == FxGiveWay::NOBODY_ASKED; }))
			ret.push_back({fmt_tl("At %d places, a sentence isn't gone yet when the next one appears", open), _("Decide"), [this] { DecideMeetings(view); }});

		int end = c->videoController->TimeAtFrame(c->project->VideoProvider()->GetFrameCount());
		if (int late = std::count_if(all.begin(), all.end(), [&](Sentence const& s) { return s.IsTimed() && s.start >= end - 100; }))
			ret.push_back({fmt_tl("%d sentences start after the end of the video", late), _("Look at the times"), [this] { view.Go(1); }});

		double width = c->ass->GetScriptInfoAsInt("PlayResX");
		for (bool second : {false, true}) {
			auto style = model.GetStyle(second);
			if (!style || (second && style == model.GetStyle(false))) continue;
			if (!IsFontInstalled(style->font))
				ret.push_back({fmt_tl("The font \"%s\" isn't installed here, so it looks different from what it should", style->font), _("Use another one"), change([=, this] {
					auto changed = const_cast<AssStyle *>(model.GetStyle(second));
					changed->font = GetNiceFont();
					changed->UpdateData();
				})});
			bool stuck = false;
			if (!model.CountTooWide(second, stuck)) continue;
			auto what = second ? _("The longest translation is wider than the picture") : _("The longest sentence is wider than the picture");
			if (!stuck) {
				ret.push_back({what, _("Put it into two rows"), change([=, this] { model.BreakTooWide(second); })});
				continue;
			}
			double most = 0;
			AssStyle copy(*style);
			for (auto const& s : all) {
				double w = 0, h, d, e;
				for (wxStringTokenizer words(second ? s.second_text : s.text, wxString::FromUTF8(" ⏎")); words.HasMoreTokens();)
					if (Automation4::CalculateTextExtents(&copy, from_wx(words.GetNextToken()), w, h, d, e)) most = std::max(most, w);
			}
			double size = std::floor(style->fontsize * width * .92 / std::max(most, width));
			ret.push_back({what, _("Make the text smaller"), change([=, this] {
				auto changed = const_cast<AssStyle *>(model.GetStyle(second));
				changed->outline_w *= size / changed->fontsize;
				changed->fontsize = size;
				changed->UpdateData();
			})});
		}
		return ret;
	}

	void MakeChecks() {
		Freeze();
		checks->GetSizer()->Clear(true);
		auto problems = FindProblems();
		auto const& p = theme::Get();
		struct Icon final : flat::Control {
			wxBitmapBundle icon;
			wxColour colour;
			Icon(wxWindow *parent, wxBitmapBundle const& icon, wxColour const& colour) : Control(parent), icon(icon), colour(colour) { SetMinSize(FromDIP(wxSize(20, 20))); }
			void Paint(wxDC& dc) override { dc.DrawBitmap(flat::Tinted(icon, FromDIP(20), colour), 0, 0, true); }
		};
		auto add = [&](wxBitmapBundle const& icon, wxColour const& colour, wxString const& text, wxString const& fix, std::function<void ()> work) {
			auto line = new wxBoxSizer(wxHORIZONTAL);
			line->Add(new Icon(checks, icon, colour), wxSizerFlags().Center());
			line->Add(new flat::Text(checks, text), wxSizerFlags(1).Center().Border(wxLEFT, FromDIP(10)));
			if (!fix.empty()) {
				auto button = new flat::Button(checks, fix, flat::Button::NORMAL);
				button->Bind(wxEVT_BUTTON, [=, this](wxCommandEvent&) { CallAfter([=] { work(); }); });
				line->Add(button, wxSizerFlags().Center().Border(wxLEFT, FromDIP(10)));
			}
			checks->GetSizer()->Add(line, wxSizerFlags().Expand().Border(wxTOP, FromDIP(8)));
		};
		if (problems.empty())
			add(GETBUNDLE(easy_done, 20), p.ok, _("Everything was checked and looks good. You can finish it."), "", {});
		for (auto const& problem : problems) add(GETBUNDLE(easy_warning, 20), p.warn, problem.text, problem.fix, problem.work);
		Layout();
		Thaw();
		Refresh();
	}

	/// Name of the song or video without what it ends with
	std::string GetName(wxString const& otherwise) const {
		auto source = c->project->VideoName();
		if (source.string().compare(0, 1, "?") == 0) source = c->project->AudioName();
		auto name = source.stem().string();
		// "practice" is the song of the tutorial
		return name.empty() || name == "practice" ? from_wx(otherwise) : name;
	}

	/// Write the sentences for players and websites
	void MakeLyrics() {
		auto lyrics = model.ToLyrics();
		bool words = std::any_of(lyrics.lines.begin(), lyrics.lines.end(), [](LyricLine const& line) { return !line.words.empty(); });
		std::vector<std::pair<LyricsFormat, flat::Choice>> all;
		if (lyrics.timed) {
			all.push_back({LyricsFormat::SRT, {GETBUNDLE(easy_video, 24), _("Subtitles (SRT)"), _("For websites, video players and cutting programs")}});
			all.push_back({LyricsFormat::LRC, {GETBUNDLE(easy_music, 24), _("Lyrics (LRC)"), _("For music players, sentence by sentence")}});
			if (words) all.push_back({LyricsFormat::LRC_WORDS, {GETBUNDLE(easy_beat, 24), _("Lyrics word by word (LRC)"), _("For music players which highlight every word")}});
		}
		all.push_back({LyricsFormat::TEXT, {GETBUNDLE(easy_text, 24), _("Only the text (TXT)"), _("Without any times, for reading or printing")}});
		std::vector<flat::Choice> choices;
		for (auto const& one : all) choices.push_back(one.second);
		int answer = flat::Choose(&view, GETBUNDLE(easy_export, 24), _("For players and websites"), _("These files only have the text and the times. Nobody else knows effects, so they aren't in there."), choices);
		if (answer < 0) return;

		auto format = all[answer].first;
		std::string type = format == LyricsFormat::SRT ? "srt" : format == LyricsFormat::TEXT ? "txt" : "lrc";
		auto target = SaveFileSelector(c, _("Save subtitles"), "Path/Last/Subtitles", GetName(_("My subtitles")) + "." + type, type, from_wx(all[answer].second.title) + "|*." + type, &view);
		if (target.empty()) return;
		if (!agi::fs::HasExtension(target, type)) target += "." + type;
		auto title = model.GetTitle();
		try {
			TextFileWriter file(target, "utf-8");
			std::istringstream text(WriteLyrics(lyrics, format, {title.title, title.artist}));
			for (std::string line; std::getline(text, line);) file.WriteLineToFile(line);
		}
		catch (agi::Exception const& e) {
			flat::Ask(&view, GETBUNDLE(easy_warning, 24), _("The file could not be saved"), to_wx(e.GetMessage()), {_("OK")});
			return;
		}
		int missing = format == LyricsFormat::TEXT ? 0 : model.CountUntimed();
		view.Say(missing ? fmt_tl("Saved as %s. %d sentences without a time aren't in it.", target.filename(), missing) : fmt_tl("Saved as %s", target.filename()), 5000);
	}

	/// Save what is shown at the moment
	void MakePicture() {
		view.Stop();
		if (!view.Settle() && !model.GetError().empty()) return;
		if (flat::Ask(&view, GETBUNDLE(easy_photo, 24), _("Save this picture"), _("The picture which you see on the left is saved in its full size, with the subtitles. Click the strip below the video to choose another moment."), {_("Save it"), _("Cancel")}) != 0) return;
		auto target = SaveFileSelector(c, _("Save picture"), "Path/Last/Video", GetName(_("My video")) + from_wx(_(" cover")) + ".png", "png", "PNG (*.png)|*.png|JPG (*.jpg)|*.jpg", &view);
		if (target.empty()) return;
		// Windows puts the chosen type behind the one which was typed
		if (auto typed = target.parent_path() / target.stem(); agi::fs::HasExtension(typed, "jpg") || agi::fs::HasExtension(typed, "jpeg") || agi::fs::HasExtension(typed, "png")) target = typed;
		bool jpeg = agi::fs::HasExtension(target, "jpg") || agi::fs::HasExtension(target, "jpeg");
		if (!jpeg && !agi::fs::HasExtension(target, "png")) target += ".png";
		bool good = false;
		try {
			wxBusyCursor wait;
			int frame = c->videoController->GetFrameN();
			auto image = GetImage(*c->project->VideoProvider()->GetFrame(frame, c->project->Timecodes().TimeAtFrame(frame), false));
			image.SetOption(wxIMAGE_OPTION_QUALITY, 95);
			wxLogNull quiet;
			good = image.SaveFile(target.wstring(), jpeg ? wxBITMAP_TYPE_JPEG : wxBITMAP_TYPE_PNG);
		}
		catch (agi::Exception const&) { }
		if (!good) {
			flat::Ask(&view, GETBUNDLE(easy_warning, 24), _("The file could not be saved"), target.wstring(), {_("OK")});
			return;
		}
		int answer = flat::Ask(&view, GETBUNDLE(easy_done, 24), _("The picture is saved"), target.wstring(), {_("Look at it"), _("Open its folder"), _("Close")});
		if (answer == 0) wxLaunchDefaultApplication(target.wstring());
		if (answer == 1) wxLaunchDefaultApplication(target.parent_path().wstring());
	}

	/// Ask for a file, make it and show it
	void Make(FxExport what, wxString const& addition) {
		view.Stop();
		if (!view.Settle() && !model.GetError().empty()) return;
		auto name = GetName(_("My video"));
		std::string type = what.output == FxOutput::VIDEO ? "mp4" : what.output == FxOutput::GIF ? "gif" : "mov";
		auto target = SaveFileSelector(c, _("Save video"), "Path/Last/Video", name + from_wx(addition) + "." + type, type,
			from_wx(what.output == FxOutput::GIF ? _("Animated pictures") : _("Videos")) + " (*." + type + ")|*." + type, &view);
		if (target.empty()) return;
		if (target == c->project->VideoName() || target == c->project->AudioName())
			return view.Say(_("The video can't replace the file it's made from. Please choose another name."), 6000);
		view.TrimBackground();
		what.target = target;
		if (!agi::fs::HasExtension(what.target, type)) what.target += "." + type;
		if (!ExportFx(c, what, &view)) return;
		int answer = flat::Ask(&view, GETBUNDLE(easy_done, 24), what.output == FxOutput::GIF ? _("Your picture is ready") : _("Your video is ready"),
			wxString(what.target.wstring()) + "\n" + what.took + (what.output == FxOutput::OVERLAY ? "\n\n" + _("Put it on a track above your video in the other program. Everything around the text is transparent.") : wxString()),
			{what.output == FxOutput::OVERLAY ? _("OK") : _("Watch it"), _("Open its folder"), _("Close")});
		if (answer == 0 && what.output != FxOutput::OVERLAY) wxLaunchDefaultApplication(what.target.wstring());
		if (answer == 1) wxLaunchDefaultApplication(what.target.parent_path().wstring());
	}

	void MakeVideo() {
		FxExport what;
		what.quality = quality->GetSelection();
		what.music_only = sound->GetSelection() == 1;
		if (what.music_only && !PrepareListening(&view, c, false)) return;
		Make(what, what.music_only ? _(" for karaoke") : _(" with subtitles"));
	}

	void MakeTransparent() {
		if (flat::Ask(&view, GETBUNDLE(easy_alpha, 24), _("Only the subtitles, for another program"),
			_("This makes a MOV video where everything except the subtitles is transparent. Programs like CapCut, Premiere, After Effects or DaVinci Resolve can put it on top of any video. The file can get large."),
			{_("Make it"), _("Cancel")}) != 0) return;
		FxExport what;
		what.output = FxOutput::OVERLAY;
		Make(what, _(" only subtitles"));
	}

	void MakeClip() {
		auto const& all = model.Sentences();
		int n = model.Current();
		if (n < 0 || !all[n].IsTimed())
			n = static_cast<int>(std::find_if(all.begin(), all.end(), [](Sentence const& s) { return s.IsTimed(); }) - all.begin());
		if (n >= static_cast<int>(all.size())) return view.Say(_("Set the time of at least one sentence first, otherwise it's never shown."));
		int answer = flat::Ask(&view, GETBUNDLE(easy_gif, 24), _("Only this sentence"), wxString::FromUTF8("“") + all[n].text + wxString::FromUTF8("”") + "\n\n" + _("Click another sentence in the strip below the video to use that one."),
			{_("Animated picture (GIF)"), _("Short video"), _("Cancel")});
		if (answer != 0 && answer != 1) return;
		FxExport what;
		what.output = answer == 0 ? FxOutput::GIF : FxOutput::VIDEO;
		// Effects begin a little earlier and end a little later
		what.start = std::max(1, all[n].start - 500);
		what.end = all[n].end + 600;
		if (n + 1 < static_cast<int>(all.size()) && all[n + 1].start > all[n].start) what.end = std::min(what.end, std::max(all[n].end, all[n + 1].start - 50));
		auto words = all[n].text.Left(12);
		for (auto c : wxString("\\/:*?\"<>|")) words.Replace(c, "");
		Make(what, " " + words.Strip(wxString::both));
	}

public:
	ExportPage(wxWindow *parent, SimpleView& view) : SimplePage(parent, view) {
		AddHead(_("Finish"), _("Turn it into a video which plays everywhere, or keep the subtitles as a file of their own."));
		int pad = FromDIP(18), gap = FromDIP(10);
		rows->AddSpacer(FromDIP(20));
		rows->Add(new flat::Text(this, _("Last check"), flat::Text::BIG), wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, pad));
		checks = new wxPanel(this, -1, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxCLIP_CHILDREN);
		theme::Apply(checks);
		checks->SetSizer(new wxBoxSizer(wxVERTICAL));
		rows->Add(checks, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, pad));

		rows->AddSpacer(FromDIP(24));
		rows->Add(new flat::Text(this, _("What do you need?"), flat::Text::BIG), wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, pad));
		video = new flat::Card(this, GETBUNDLE(easy_video, 24), _("Make a video"), _("Subtitles become a part of the picture. For sharing and uploading."), true, [this] { CallAfter([this] { MakeVideo(); }); });
		video->SetStrong(true);
		rows->AddSpacer(gap);
		rows->Add(video, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, pad));
		auto choices = new wxFlexGridSizer(2, gap, gap);
		auto add = [&](wxString const& label, std::vector<wxString> const& options, std::function<void ()> change = [] { }) {
			auto text = new flat::Text(this, label, flat::Text::DIM);
			text->SetMinSize(wxSize(GetTextExtent(label).x + FromDIP(4), GetCharHeight() + FromDIP(4)));
			auto chips = new flat::Chips(this, options, false, change);
			chips->SetMinSize(FromDIP(wxSize(300, 26)));
			choices->Add(text, wxSizerFlags().Center());
			choices->Add(chips, wxSizerFlags().CenterVertical());
			return chips;
		};
		quality = add(_("Quality"), {_("Small file"), _("Good"), _("Best")});
		quality->SetSelection(1);
		sound = add(_("Sound"), {_("As it is"), _("Without the voice (karaoke)")});
		sound->SetSelection(0);
		encoder = add(_("Encode with"), {_("Graphics card"), _("Processor")}, [this] {
			OPT_SET("Video/Export/Graphics Card")->SetBool(encoder->GetSelection() == 0);
			ShowGraphicsCard();
		});
		encoder->SetSelection(OPT_GET("Video/Export/Graphics Card")->GetBool() ? 0 : 1);
		look.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { ShowGraphicsCard(); });
		// What it means for this computer is next to it
		card_text = new flat::Text(this, " ", flat::Text::LABEL);
		auto both = new wxBoxSizer(wxHORIZONTAL);
		choices->Detach(encoder);
		encoder->SetMinSize(wxSize(GetTextExtent(_("Graphics card") + _("Processor")).x + FromDIP(2 * 24 + 8), FromDIP(26)));
		both->Add(encoder, wxSizerFlags().Center());
		both->Add(card_text, wxSizerFlags(1).Center().Border(wxLEFT, FromDIP(10)));
		choices->Add(both, wxSizerFlags().Expand());
		choices->AddGrowableCol(1, 1);
		rows->AddSpacer(gap);
		rows->Add(choices, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, pad));
		rows->AddSpacer(FromDIP(16));
		auto more = new wxGridSizer(2, gap, gap);
		auto card = [&](wxBitmapBundle const& icon, wxString const& title, wxString const& text, std::function<void ()> work) {
			auto ret = new flat::Card(this, icon, title, text, true, [=, this] { CallAfter([=] { work(); }); });
			more->Add(ret, wxSizerFlags().Expand());
			return ret;
		};
		transparent = card(GETBUNDLE(easy_alpha, 24), _("For other programs"), _("Only the subtitles on a transparent video"), [this] { MakeTransparent(); });
		clip = card(GETBUNDLE(easy_gif, 24), _("Only one sentence"), _("As GIF or as a short video"), [this] { MakeClip(); });
		card(GETBUNDLE(easy_photo, 24), _("Save a picture"), _("This moment, as a cover"), [this] { MakePicture(); });
		lyrics = card(GETBUNDLE(easy_music, 24), _("For players and websites"), _("SRT, LRC, text"), [this] { MakeLyrics(); });
		card(GETBUNDLE(easy_text, 24), _("Save the subtitles"), _("To open and change them again later"), [this] { this->view.Save(true); });
		card(GETBUNDLE(easy_package, 24), _("Pack everything"), _("Subtitles and their pictures in one file"), [this] { if (this->view.Save(false)) PackImages(c); });
		rows->Add(more, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, pad));
		rows->AddStretchSpacer();
	}

	void Enter() override {
		MakeChecks();
		encoder->SetSelection(OPT_GET("Video/Export/Graphics Card")->GetBool() ? 0 : 1);
		ShowGraphicsCard();
	}
	void OnChange() override { MakeChecks(); }
	wxWindow *Find(std::string const& name) override { return name == "video" ? static_cast<wxWindow *>(video) : name == "checks" ? static_cast<wxWindow *>(checks) : name == "transparent" ? transparent : name == "clip" ? clip : name == "lyrics" ? lyrics : nullptr; }
	void Do(std::string const& what) override {
		if (what == "video") MakeVideo();
		if (what == "karaoke") sound->SetSelection(1), MakeVideo();
		if (what == "transparent") MakeTransparent();
		if (what == "clip") MakeClip();
		if (what == "picture") MakePicture();
		if (what == "lyrics") MakeLyrics();
		if (what == "pack" && view.Save(false)) PackImages(c);
	}
};
}

SimplePage *MakeWordsPage(wxWindow *parent, SimpleView& view) { return new WordsPage(parent, view); }
SimplePage *MakeTimingPage(wxWindow *parent, SimpleView& view) { return new TimingPage(parent, view); }
SimplePage *MakeLookPage(wxWindow *parent, SimpleView& view) { return new LookPage(parent, view); }
SimplePage *MakeExportPage(wxWindow *parent, SimpleView& view) { return new ExportPage(parent, view); }
