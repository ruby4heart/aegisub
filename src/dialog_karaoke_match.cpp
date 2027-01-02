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
/// @file dialog_karaoke_match.cpp
/// @see dialog_karaoke_match.h

#include "dialog_karaoke_match.h"

#include "ass_dialogue.h"
#include "ass_file.h"
#include "ass_karaoke.h"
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
#include "karaoke_split.h"
#include "libresrc/libresrc.h"
#include "project.h"
#include "selection_controller.h"
#include "simple_model.h"
#include "simple_widgets.h"
#include "theme.h"
#include "time_range.h"
#include "video_controller.h"

#include <libaegisub/ass/karaoke.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <set>
#include <wx/dcgraph.h>
#include <wx/dialog.h>
#include <wx/sizer.h>
#include <wx/timer.h>

std::vector<SungSyllable> GetSungSyllables(std::string const& text) {
	AssDialogue line;
	line.Start = 0;
	line.Text = text;
	std::vector<SungSyllable> ret;
	for (auto const& syllable : ParseKaraokeSyllables(&line))
		if (syllable.duration > 0 || !syllable.text.empty())
			ret.push_back({syllable.GetText(false), syllable.start_time, syllable.start_time + syllable.duration});
	return ret;
}

namespace {
std::string GetTag(std::string const& text) {
	AssDialogue line;
	line.Text = text;
	return ParseKaraokeSyllables(&line).back().tag_type;
}

wxString Shown(std::string const& syllable) {
	AssDialogue line;
	line.Text = syllable;
	auto text = to_wx(line.GetStrippedText());
	// Furigana
	text = text.BeforeFirst('|').BeforeFirst(wxUniChar(0xFF5C));
	for (auto tag : {"\\N", "\\n", "\\h"}) text.Replace(tag, " ");
	return text.Trim().Trim(false);
}

/// Something that is being edited
struct Sentence2 {
	std::vector<SungSyllable> original;
	KaraokeMatch match;
	std::map<size_t, int> fixed;
	bool own = false; ///< The translation had its karaoke already, and nobody has changed it here

	Sentence2(KaraokePair const& pair) : original(GetSungSyllables(pair.original)) {
		if (HasKaraoke(pair.translation)) {
			own = true;
			for (auto& syllable : GetSungSyllables(pair.translation))
				if (!Shown(syllable.text).empty()) match.syllables.push_back({syllable.text, syllable.start, syllable.end});
		}
		else
			Match(pair);
	}

	void Match(KaraokePair const& pair) {
		own = false;
		match = MatchKaraoke(original, pair.translation, fixed);
	}

	/// Keep what is there when people start to change something
	void Keep(KaraokePair const& pair) {
		if (!own) return;
		auto automatic = MatchKaraoke(original, pair.translation);
		if (automatic.syllables.size() != match.syllables.size()) return;
		for (size_t i = 0; i < match.syllables.size(); ++i) fixed[i] = match.syllables[i].start;
	}
};

/// The syllables of both languages below each other
class MatchBoard final : public flat::Control {
	enum Part { NOTHING, ABOVE, BELOW, EDGE };
	int length = 1000, position = -1;
	int chosen = -1, dragged = -1, drag_time = -1;
	std::pair<Part, int> hot{NOTHING, -1};

	wxRect Row(bool below) const {
		int edge = FromDIP(8), height = FromDIP(58), width = GetClientSize().x;
		return wxRect(edge, below ? FromDIP(26) + height + FromDIP(58) : FromDIP(26), width - 2 * edge, height);
	}
	int X(int ms) const { auto row = Row(false); return row.x + static_cast<int>(static_cast<double>(row.width) * ms / length); }
	int Time(int x) const { auto row = Row(false); return std::clamp(static_cast<int>(static_cast<double>(x - row.x) * length / std::max(1, row.width)), 0, length); }
	wxRect Block(bool below, int start, int end) const {
		auto row = Row(below);
		int left = X(start), right = X(end);
		return wxRect(left + 1, row.y, std::max(2, right - left - 2), row.height);
	}

	static wxColour WordColour(int word) {
		static const wxColour colours[] = {wxColour(0x5B, 0x8D, 0xEF), wxColour(0xF2, 0x8C, 0x5A), wxColour(0x4C, 0xB7, 0x82), wxColour(0xC9, 0x6B, 0xD6), wxColour(0xE0, 0xA9, 0x2E), wxColour(0x3D, 0xB5, 0xC6), wxColour(0xE8, 0x69, 0x8E)};
		return colours[word % std::size(colours)];
	}

	std::pair<Part, int> Find(wxPoint pos) const {
		if (!sentence) return {NOTHING, -1};
		auto const& below = sentence->match.syllables;
		auto reach = wxRect(Row(true)).Inflate(0, FromDIP(6));
		if (pos.y >= reach.y && pos.y <= reach.GetBottom()) {
			int best = FromDIP(6), found = -1;
			for (size_t i = 0; i < below.size(); ++i)
				if (int d = std::abs(X(below[i].start) - pos.x); d < best) best = d, found = static_cast<int>(i);
			if (found >= 0) return {EDGE, found};
			for (size_t i = 0; i < below.size(); ++i)
				if (Block(true, below[i].start, below[i].end).Contains(pos)) return {BELOW, static_cast<int>(i)};
		}
		for (size_t i = 0; i < sentence->original.size(); ++i)
			if (Block(false, sentence->original[i].start, sentence->original[i].end).Contains(pos)) return {ABOVE, static_cast<int>(i)};
		return {NOTHING, -1};
	}

	/// Starts of syllables of the original attract what is dragged
	int Snap(int time) const {
		int best = Time(X(0) + FromDIP(9)), ret = time;
		for (auto const& syllable : sentence->original)
			for (int at : {syllable.start, syllable.end})
				if (std::abs(at - time) < best) best = std::abs(at - time), ret = at;
		return ret;
	}

	void Mouse(wxMouseEvent& evt) {
		evt.Skip();
		if (!sentence) return;
		auto now = Find(evt.GetPosition());
		if (evt.LeftDown()) {
			if (now.first == EDGE) dragged = now.second, drag_time = -1, chosen = now.second;
			else if (now.first == BELOW) chosen = now.second == chosen ? -1 : now.second;
			else if (now.first == ABOVE && chosen >= 0) on_move(chosen, sentence->original[now.second].start, false);
			else chosen = -1;
			Refresh();
			return;
		}
		if (evt.Dragging() && dragged >= 0) {
			int time = Snap(Time(evt.GetX()));
			if (time != drag_time) on_move(dragged, drag_time = time, true);
			return;
		}
		if (now != hot) {
			hot = now;
			SetCursor(now.first == EDGE ? wxCursor(wxCURSOR_SIZEWE) : now.first == NOTHING ? wxNullCursor : wxCursor(wxCURSOR_HAND));
			Refresh();
		}
	}

	void Label(wxDC& dc, wxRect const& box, wxString const& text) {
		auto font = GetFont().Scaled(1.45f);
		dc.SetFont(font);
		for (float scale : {1.15f, .95f, .8f, .65f}) {
			if (dc.GetTextExtent(text).x <= box.width - 2) break;
			dc.SetFont(GetFont().Scaled(scale));
		}
		dc.SetClippingRegion(box);
		dc.DrawLabel(text, box, wxALIGN_CENTER);
		dc.DestroyClippingRegion();
	}

	void Paint(wxDC& dc) override {
		auto const& p = theme::Get();
		flat::Round(dc, GetClientRect(), FromDIP(10), p.window, p.border);
		if (!sentence) return;
		auto const& match = sentence->match;
		dc.SetFont(GetFont().Scaled(.88f));
		dc.SetTextForeground(p.dim);
		dc.DrawText(_("Original"), FromDIP(10), FromDIP(7));

		// What means the same
		for (size_t i = 0; i < match.words.size(); ++i) {
			auto const& word = match.words[i];
			if (word.to > sentence->original.size() || word.other_to > match.syllables.size() || word.from >= word.to || word.other_from >= word.other_to) continue;
			int top = Row(false).GetBottom() + 2, bottom = Row(true).y - 2;
			auto colour = theme::Blend(p.window, WordColour(static_cast<int>(i)), .28);
			wxPoint shape[] = {{X(sentence->original[word.from].start) + 2, top}, {X(sentence->original[word.to - 1].end) - 2, top},
				{X(match.syllables[word.other_to - 1].end) - 2, bottom}, {X(match.syllables[word.other_from].start) + 2, bottom}};
			dc.SetPen(*wxTRANSPARENT_PEN);
			dc.SetBrush(wxBrush(colour));
			dc.DrawPolygon(4, shape);
		}
		auto draw = [&](bool below, int start, int end, wxString const& text, int word, bool is_hot, bool is_chosen) {
			auto box = Block(below, start, end);
			if (text.empty()) {
				flat::Round(dc, wxRect(box.x, box.y + box.height / 2 - FromDIP(1), box.width, FromDIP(3)), 1, p.border);
				return;
			}
			auto fill = word >= 0 ? theme::Blend(p.raised, WordColour(word), is_hot ? .5 : .36) : is_hot ? p.hover : p.raised;
			flat::Round(dc, box, FromDIP(6), fill, is_chosen ? p.accent : word >= 0 ? WordColour(word) : p.border);
			if (is_chosen) flat::Round(dc, wxRect(box).Deflate(1), FromDIP(5), fill, p.accent);
			if (position > start) {
				wxDCClipper clip(dc, wxRect(box.x, box.y, std::max(1, std::min(X(position), box.GetRight() + 1) - box.x), box.height));
				flat::Round(dc, box, FromDIP(6), theme::Blend(fill, p.accent, .55), p.accent);
			}
			dc.SetTextForeground(p.text);
			Label(dc, box, text);
		};
		for (size_t i = 0; i < sentence->original.size(); ++i) {
			auto const& syllable = sentence->original[i];
			int word = -1;
			for (size_t n = 0; n < match.words.size(); ++n)
				if (i >= match.words[n].from && i < match.words[n].to) word = static_cast<int>(n);
			draw(false, syllable.start, syllable.end, Shown(syllable.text), word, hot == std::pair{ABOVE, static_cast<int>(i)} && chosen >= 0, false);
		}
		for (size_t i = 0; i < match.syllables.size(); ++i) {
			auto const& syllable = match.syllables[i];
			draw(true, syllable.start, syllable.end, Shown(syllable.text), syllable.word, hot == std::pair{BELOW, static_cast<int>(i)}, chosen == static_cast<int>(i));
			// Chosen by people
			bool edge = hot == std::pair{EDGE, static_cast<int>(i)} || dragged == static_cast<int>(i);
			if (!syllable.fixed && !edge) continue;
			auto row = Row(true);
			int x = X(syllable.start), width = FromDIP(edge ? 4 : 3);
			flat::Round(dc, wxRect(x - width / 2, row.y - FromDIP(5), width, row.height + FromDIP(10)), width / 2., edge ? p.accent : p.warn);
		}
		dc.SetFont(GetFont().Scaled(.88f));
		dc.SetTextForeground(p.dim);
		dc.DrawText(_("Translation"), FromDIP(10), Row(true).GetBottom() + FromDIP(8));
		if (position >= 0) flat::Round(dc, wxRect(X(position) - 1, FromDIP(22), FromDIP(2), Row(true).GetBottom() - FromDIP(14)), 1, p.accent);
	}

public:
	Sentence2 const *sentence = nullptr;
	/// A syllable of the translation should start at another time
	std::function<void (int n, int time, bool dragging)> on_move;

	MatchBoard(wxWindow *parent) : Control(parent) {
		SetMinSize(FromDIP(wxSize(640, 232)));
		for (auto type : {wxEVT_LEFT_DOWN, wxEVT_MOTION}) Bind(type, &MatchBoard::Mouse, this);
		Bind(wxEVT_LEFT_UP, [this](wxMouseEvent& evt) { evt.Skip(); dragged = -1; Refresh(); });
		Bind(wxEVT_MOUSE_CAPTURE_LOST, [this](wxMouseCaptureLostEvent& evt) { evt.Skip(); dragged = -1; });
		Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent& evt) { evt.Skip(); hot = {NOTHING, -1}; });
	}

	void Show(Sentence2 const *what, int duration) {
		sentence = what;
		length = std::max(100, duration);
		chosen = dragged = -1;
		Refresh();
	}
	int Chosen() const { return chosen; }
	void Choose(int n) { chosen = n; Refresh(); }
	void SetPosition(int ms) { if (position != ms) position = ms, Refresh(); }
};

class KaraokeMatchDialog final : public wxDialog {
	agi::Context *c;
	std::vector<KaraokePair>& pairs;
	std::vector<Sentence2> sentences;
	size_t current = 0;

	flat::Text *head, *note, *hint;
	flat::ReviewList *list;
	MatchBoard *board;
	flat::Button *play, *ok;
	wxTimer timer;
	std::chrono::steady_clock::time_point began;
	int play_from = -1;

	wxString Note(size_t n) const {
		auto const& s = sentences[n];
		if (s.own) return _("had karaoke already");
		if (!s.fixed.empty()) return _("by hand");
		return s.match.doubtful ? _("only by the rhythm") : wxString();
	}

	void Count() {
		int used = std::count_if(pairs.begin(), pairs.end(), [](KaraokePair const& pair) { return pair.use; });
		int doubtful = 0;
		for (size_t i = 0; i < pairs.size(); ++i) doubtful += !sentences[i].own && sentences[i].fixed.empty() && sentences[i].match.doubtful;
		head->SetText(fmt_tl("%d sentences in two languages", static_cast<int>(pairs.size())));
		wxString text = _("Every character of the translation lights up when its word is sung. The same colour means the same word.");
		if (doubtful) text += " " + fmt_tl("%d sentences with a dot have no words in common, so look at them.", doubtful);
		int guessed = std::count_if(pairs.begin(), pairs.end(), [](KaraokePair const& pair) { return pair.guessed; });
		if (guessed) text += " " + fmt_tl("%d originals had no karaoke yet, so it was found by listening and is written as well.", guessed);
		note->SetText(text);
		ok->SetLabel(used ? fmt_tl("Use it for %d sentences", used) : _("Use it"));
		ok->SetMinSize(ok->GetBestSize());
		ok->Enable(used > 0);
		Layout();
	}

	void UpdateRow(size_t n) {
		auto& row = list->Rows()[n];
		row.note = Note(n);
		row.warn = !sentences[n].own && sentences[n].fixed.empty() && sentences[n].match.doubtful;
		row.tick = pairs[n].use;
		list->Refresh();
	}

	void Show(size_t n) {
		Stop();
		current = n;
		list->SetCurrent(static_cast<int>(n));
		board->Show(&sentences[n], pairs[n].end - pairs[n].start);
		if (c->project->VideoProvider()) c->videoController->JumpToTime(pairs[n].start + 20);
	}

	void Changed() {
		pairs[current].use = true;
		UpdateRow(current);
		board->Refresh();
		Count();
	}

	void Move(int n, int time, bool) {
		auto& s = sentences[current];
		auto const& all = s.match.syllables;
		if (n < 0 || n >= static_cast<int>(all.size())) return;
		s.Keep(pairs[current]);
		// What was put somewhere by hand before can't be jumped over
		for (auto it = s.fixed.begin(); it != s.fixed.end();) {
			int between = std::abs(static_cast<int>(it->first) - n) * 20;
			bool wrong = (static_cast<int>(it->first) < n && it->second > time - between) || (static_cast<int>(it->first) > n && it->second < time + between);
			if (wrong) it = s.fixed.erase(it);
			else ++it;
		}
		s.fixed[n] = std::clamp(time, n * 20, std::max(n * 20, pairs[current].end - pairs[current].start - (static_cast<int>(all.size()) - n) * 20));
		s.Match(pairs[current]);
		Changed();
	}

	void Step(int by) {
		// To the next place where something could start
		int n = board->Chosen();
		auto& s = sentences[current];
		if (n < 0 || n >= static_cast<int>(s.match.syllables.size())) return;
		int now = s.match.syllables[n].start, best = -1;
		for (auto const& syllable : s.original)
			for (int at : {syllable.start, (syllable.start + syllable.end) / 2}) {
				if (by > 0 ? at <= now + 9 : at >= now - 9) continue;
				if (best < 0 || (by > 0 ? at < best : at > best)) best = at;
			}
		if (best >= 0) Move(n, best, false);
	}

	void Play() {
		if (play_from >= 0) return Stop();
		auto const& pair = pairs[current];
		if (c->project->VideoProvider()) c->videoController->PlayRange(pair.start, pair.end);
		else if (c->project->AudioProvider()) c->audioController->PlayRange(TimeRange(pair.start, pair.end));
		play_from = pair.start;
		began = std::chrono::steady_clock::now();
		play->SetLabel(_("Stop"));
		timer.Start(30);
	}

	void Stop() {
		timer.Stop();
		if (play_from < 0) return;
		play_from = -1;
		if (c->project->VideoProvider()) c->videoController->Stop();
		else if (c->project->AudioProvider()) c->audioController->Stop();
		play->SetLabel(_("Listen"));
		board->SetPosition(-1);
	}

	void Tick() {
		if (play_from < 0) return;
		int now = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count());
		if (c->project->VideoProvider() && c->videoController->IsPlaying()) now = c->videoController->GetPlayTime() - play_from;
		else if (!c->project->VideoProvider() && c->project->AudioProvider() && c->audioController->IsPlaying()) now = c->audioController->GetPlaybackPosition() - play_from;
		if (now > pairs[current].end - pairs[current].start) return Stop();
		board->SetPosition(std::max(0, now));
	}

public:
	KaraokeMatchDialog(agi::Context *c, wxWindow *parent, std::vector<KaraokePair>& pairs, size_t first)
	: wxDialog(parent, -1, _("Match the karaoke of two languages"), wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
	, c(c)
	, pairs(pairs)
	{
		theme::Apply(this);
		{
			wxBusyCursor wait;
			for (auto& pair : pairs) {
				sentences.emplace_back(pair);
				// What people have made before isn't replaced on its own
				pair.use = !sentences.back().own;
			}
		}
		int gap = FromDIP(10), edge = FromDIP(20);
		auto sizer = new wxBoxSizer(wxVERTICAL);
		head = new flat::Text(this, "", flat::Text::TITLE);
		note = new flat::Text(this, "", flat::Text::DIM);
		sizer->Add(head, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, edge));
		sizer->AddSpacer(gap / 2);
		sizer->Add(note, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, edge));
		sizer->AddSpacer(gap);

		board = new MatchBoard(this);
		board->on_move = [this](int n, int time, bool dragging) { Move(n, time, dragging); };
		sizer->Add(board, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, edge));
		sizer->AddSpacer(gap);

		auto tools = new wxBoxSizer(wxHORIZONTAL);
		auto button = [&](wxString const& label, wxBitmapBundle const& icon, wxString const& tip, std::function<void ()> work) {
			auto ret = new flat::Button(this, label, flat::Button::NORMAL, icon, tip);
			ret->Bind(wxEVT_BUTTON, [=](wxCommandEvent&) { work(); });
			tools->Add(ret, wxSizerFlags().Center().Border(wxRIGHT, FromDIP(8)));
			return ret;
		};
		play = button(_("Listen"), GETBUNDLE(button_play, 18), _("Play this sentence and watch the characters (space bar)"), [this] { Play(); });
		button(_("Match it again"), GETBUNDLE(easy_magic, 18), _("Forget what was moved by hand in this sentence"), [this] {
			sentences[current].fixed.clear();
			sentences[current].Match(this->pairs[current]);
			board->Choose(-1);
			Changed();
		});
		button(_("Evenly"), GETBUNDLE(fx_karaoke, 18), _("Only spread the characters over the sentence"), [this] {
			auto& s = sentences[current];
			s.fixed.clear();
			s.own = false;
			s.match = SpreadKaraoke(s.original, this->pairs[current].translation);
			Changed();
		});
		hint = new flat::Text(this, _("Drag the left edge of a character. Or click on a character and then on the syllable above with which it starts."), flat::Text::LABEL);
		tools->Add(hint, wxSizerFlags(1).Center().Border(wxLEFT, FromDIP(8)));
		sizer->Add(tools, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, edge));
		sizer->AddSpacer(gap);

		list = new flat::ReviewList(this);
		list->SetMinSize(FromDIP(wxSize(400, 120)));
		list->on_select = [this](int n) { Show(n); };
		list->on_play = [this](int n) { Show(n); Play(); };
		list->on_tick = [this](int n) { this->pairs[n].use = list->Rows()[n].tick == 1; Count(); };
		sizer->Add(list, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT, edge - FromDIP(8)));

		auto buttons = new wxBoxSizer(wxHORIZONTAL);
		buttons->AddStretchSpacer();
		auto cancel = new flat::Button(this, _("Cancel"));
		cancel->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
		ok = new flat::Button(this, _("Use it"), flat::Button::PRIMARY);
		ok->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_OK); });
		buttons->Add(cancel, wxSizerFlags().Center());
		buttons->Add(ok, wxSizerFlags().Center().Border(wxLEFT, FromDIP(8)));
		sizer->Add(buttons, wxSizerFlags().Expand().Border(wxALL, edge));

		std::vector<flat::ReviewList::Row> rows;
		for (size_t i = 0; i < pairs.size(); ++i) {
			flat::ReviewList::Row row;
			row.time = flat::ShowTime(pairs[i].start);
			AssDialogue line;
			line.Text = pairs[i].original;
			row.text = GetPlainText(line);
			line.Text = pairs[i].translation;
			row.below = GetPlainText(line);
			rows.push_back(row);
		}
		list->SetRows(std::move(rows));
		for (size_t i = 0; i < pairs.size(); ++i) UpdateRow(i);
		Count();
		SetSizer(sizer);
		flat::SetDialogSize(this, {1000, std::clamp(480 + 52 * static_cast<int>(pairs.size()), 600, 820)}, {860, 560});
		CentreOnParent();
		timer.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Tick(); });
		Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& evt) {
			switch (evt.GetKeyCode()) {
				case WXK_ESCAPE: EndModal(wxID_CANCEL); break;
				case WXK_RETURN:
				case WXK_NUMPAD_ENTER: if (ok->IsEnabled()) EndModal(wxID_OK); break;
				case WXK_SPACE: Play(); break;
				case WXK_LEFT: Step(-1); break;
				case WXK_RIGHT: Step(1); break;
				case WXK_UP: if (current > 0) Show(current - 1); break;
				case WXK_DOWN: if (current + 1 < this->pairs.size()) Show(current + 1); break;
				default: evt.Skip();
			}
		});
		Show(std::min(first, pairs.size() - 1));
	}

	~KaraokeMatchDialog() { Stop(); }

	void Write() {
		for (size_t i = 0; i < pairs.size(); ++i) {
			if (!pairs[i].use) continue;
			pairs[i].result = sentences[i].own ? pairs[i].translation : MakeKaraoke(sentences[i].match, GetTag(pairs[i].original).c_str());
		}
	}
};

/// Languages of a line, as far as they matter here
struct Kind {
	bool karaoke, kana, chinese;
	Kind(AssDialogue const& line) : karaoke(HasKaraoke(line.Text)), kana(HasKana(line.Text)), chinese(IsChinese(line.Text)) { }
	/// How likely the others are made from this one
	int Rank() const { return karaoke * 4 + kana * 2 + !chinese; }
};

/// Lines with both languages become two lines
/// @return How many there were
int SplitLanguages(agi::Context *c, std::vector<AssDialogue *> const& lines) {
	std::map<std::string, std::string> styles;
	int count = 0;
	for (auto line : lines) {
		auto text = line->Text.get();
		auto at = text.find("\\N");
		auto first = text.substr(0, at), second = text.substr(at + 2);
		bool original_first = HasKana(first);
		// Tags at the start are for both
		std::string tags;
		while (!first.empty() && first[0] == '{' && first.find('}') != first.npos) {
			tags += first.substr(0, first.find('}') + 1);
			first.erase(0, first.find('}') + 1);
		}
		auto other = new AssDialogue(*line);
		auto upper = original_first ? line : other, lower = original_first ? other : line;
		upper->Text = tags + first;
		lower->Text = tags + second;
		// The second row often has a style of its own
		if (second.compare(0, 3, "{\\r") == 0) {
			auto name = second.substr(3, second.find_first_of("\\}", 3) - 3);
			if (c->ass->GetStyle(name)) {
				lower->Style = name;
				second.erase(1, 2 + name.size());
				if (second.compare(0, 2, "{}") == 0) second.erase(0, 2);
				lower->Text = tags + second;
			}
		}
		auto style = c->ass->GetStyle(line->Style);
		if (style && upper->Style.get() == lower->Style.get()) {
			auto& name = styles[style->name];
			if (name.empty()) {
				name = style->name + " 中文";
				if (!c->ass->GetStyle(name)) {
					auto copy = new AssStyle(*style);
					copy->name = name;
					copy->UpdateData();
					c->ass->Styles.push_back(*copy);
				}
			}
			other->Style = name;
		}
		// Each one stays where it was
		auto place = c->ass->GetStyle(lower->Style);
		if (place && place->alignment <= 3) {
			lower->Margin[2] = line->Margin[2] ? line->Margin[2] : style ? style->Margin[2] : 0;
			upper->Margin[2] = lower->Margin[2] + static_cast<int>(place->fontsize * place->scaley / 100);
		}
		else if (place && place->alignment >= 7 && style) {
			upper->Margin[2] = line->Margin[2] ? line->Margin[2] : style->Margin[2];
			lower->Margin[2] = upper->Margin[2] + static_cast<int>(style->fontsize * style->scaley / 100);
		}
		c->ass->Events.insert(std::next(c->ass->Events.iterator_to(*line)), *other);
		++count;
	}
	return count;
}
}

std::string MatchKaraoke(std::string const& original, std::string const& translation) {
	return MakeKaraoke(MatchKaraoke(GetSungSyllables(original), translation), GetTag(original).c_str());
}

bool EditKaraokePairs(agi::Context *c, wxWindow *parent, std::vector<KaraokePair>& pairs, size_t current) {
	if (pairs.empty()) return false;
	KaraokeMatchDialog dialog(c, parent, pairs, current);
	if (dialog.ShowModal() != wxID_OK) return false;
	dialog.Write();
	return true;
}

void ShowKaraokeMatchDialog(agi::Context *c) {
	if (c->project->VideoProvider()) c->videoController->Stop();
	bool templates = std::any_of(c->ass->Events.begin(), c->ass->Events.end(), [](AssDialogue const& line) { return IsFxTemplate(line); });
	auto chosen = GetFxLines(c);
	std::vector<std::pair<AssDialogue *, AssDialogue *>> lines;
	bool split = false;
	while (true) {
		std::vector<AssDialogue *> all, both;
		for (auto& line : c->ass->Events) {
			if (!IsFxLine(line) || line.End <= line.Start || GetPlainText(line).empty() || (line.Comment && !templates)) continue;
			all.push_back(&line);
			auto at = line.Text.get().find("\\N");
			if (at == std::string::npos || line.Comment || HasKaraoke(line.Text)) continue;
			auto first = line.Text.get().substr(0, at), second = line.Text.get().substr(at + 2);
			if ((HasKana(first) && IsChinese(second)) || (HasKana(second) && IsChinese(first))) both.push_back(&line);
		}
		std::stable_sort(all.begin(), all.end(), [](AssDialogue *a, AssDialogue *b) { return a->Start < b->Start; });
		for (size_t i = 0; i < all.size(); ++i) {
			auto line = all[i];
			Kind kind(*line);
			if (kind.kana && kind.karaoke) continue;
			AssDialogue *best = nullptr;
			double most = 0;
			for (auto other : all) {
				if (other == line || other->Start >= line->End || other->End <= line->Start) continue;
				if (FxBaseStyle(other->Style) == FxBaseStyle(line->Style)) continue;
				Kind from(*other);
				if (from.Rank() <= kind.Rank() || (kind.karaoke && !kind.chinese)) continue;
				double shared = std::min(line->End, other->End) - std::max(line->Start, other->Start);
				shared /= std::max(1, std::max(line->End, other->End) - std::min(line->Start, other->Start));
				if (shared < .5) continue;
				if (shared + from.Rank() > most) most = shared + from.Rank(), best = other;
			}
			if (!best) continue;
			if (chosen.size() > 1 && std::none_of(chosen.begin(), chosen.end(), [&](AssDialogue *one) { return one == line || one == best; })) continue;
			lines.emplace_back(best, line);
		}
		if (!lines.empty() || both.empty() || split) break;
		if (flat::Ask(c->parent, GETBUNDLE(easy_translate, 24), _("Both languages are in the same line"),
			fmt_tl("In %d lines, the translation is the second row of the original. For karaoke, each language needs a line of its own. They stay at the same place in the picture.", static_cast<int>(both.size())),
			{_("Make two lines"), _("Cancel")}) != 0) return;
		SplitLanguages(c, both);
		split = true;
	}
	if (lines.empty()) {
		flat::Ask(c->parent, GETBUNDLE(easy_translate, 24), _("There are no sentences in two languages"),
			_("The original and the translation have to be lines with different styles and the same times. The original gets its karaoke first, then the translation follows it."), {_("OK")});
		if (split) c->ass->Commit(_("separate the languages"), AssFile::COMMIT_STYLES | AssFile::COMMIT_DIAG_ADDREM | AssFile::COMMIT_DIAG_FULL);
		return;
	}

	std::vector<KaraokePair> pairs;
	std::map<AssDialogue *, std::string> guessed;
	size_t current = 0;
	{
		wxBusyCursor wait;
		auto active = c->selectionController->GetActiveLine();
		for (auto [from, to] : lines) {
			KaraokePair pair;
			pair.original = from->Text;
			if (!HasKaraoke(from->Text)) {
				pair.guessed = true;
				auto& text = guessed[from];
				if (text.empty()) text = GetKnownKaraoke(c, *from);
				if (text.empty()) text = KaraokeBySound(*from, c->project->AudioProvider());
				if (text.empty()) {
					auto syllables = GetSyllables(*from);
					text = MakeKaraoke(syllables, EvenDurations(syllables, from->End - from->Start, true));
				}
				pair.original = text;
			}
			pair.translation = to->Text;
			pair.start = from->Start;
			pair.end = from->End;
			if (active == from || active == to) current = pairs.size();
			pairs.push_back(std::move(pair));
		}
	}
	bool accepted = EditKaraokePairs(c, c->parent, pairs, current);
	if (!accepted && !split) return;

	int count = 0;
	bool effects = false;
	AssDialogue *first = nullptr;
	for (size_t i = 0; accepted && i < pairs.size(); ++i) {
		if (!pairs[i].use || pairs[i].result.empty()) continue;
		auto [from, to] = lines[i];
		auto text = pairs[i].result;
		// Times of the lines are never changed, so a different start means more or less silence in front
		if (from->Start != to->Start) {
			AssDialogue line(*to);
			line.Text = text;
			text = FitKaraoke(line, from->Start, from->End);
		}
		to->Text = text;
		if (pairs[i].guessed) from->Text = guessed[from];
		effects = effects || to->Comment || from->Comment;
		if (!first) first = to;
		++count;
	}
	if (!first) first = lines[current].second;
	c->selectionController->SetSelectionAndActive({first}, first);
	if (effects) {
		auto result = RegenerateFx(c, c->parent, false);
		if (!result.ok && !result.error.empty()) flat::Ask(c->parent, GETBUNDLE(easy_warning, 24), _("The effects could not be made again"), to_wx(result.error), {_("OK")});
	}
	c->ass->Commit(_("match the karaoke"), split || effects ? AssFile::COMMIT_STYLES | AssFile::COMMIT_DIAG_ADDREM | AssFile::COMMIT_DIAG_FULL : AssFile::COMMIT_DIAG_TEXT);
	c->selectionController->SetSelectionAndActive({first}, first);
	if (count) c->frame->StatusTimeout(fmt_tl("%d translations have the karaoke of their original now. Choose an effect for them next.", count), 10000);
}
