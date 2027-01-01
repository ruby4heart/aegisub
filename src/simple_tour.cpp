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
/// @file simple_tour.cpp
/// @see simple_tour.h

#include "simple_tour.h"

#include "fx_widgets.h"
#include "libresrc/libresrc.h"
#include "lyrics_import.h"
#include "simple_view.h"
#include "simple_widgets.h"
#include "theme.h"

#include <algorithm>
#include <wx/dcclient.h>
#include <wx/dcmemory.h>
#include <wx/frame.h>
#include <wx/region.h>
#include <wx/sizer.h>
#include <wx/toplevel.h>

namespace {
/// Words of the song for practice and when they are sung
struct PracticeLine { const char *text; int start, end; };
const PracticeLine practice[] = {
	{"星星挂在夜空上", 2000, 5850},
	{"轻轻眨着小眼睛", 6000, 9850},
	{"微风吹过小山岗", 10000, 13850},
	{"月亮陪我慢慢行", 14000, 17850},
	{"把心愿写在信上", 18000, 21850},
	{"明天一定会天晴", 22000, 25850},
};

}

/// Frame around the thing which is explained
class SimpleTour::Ring final : public wxFrame {
	wxSize shape;
public:
	Ring(wxWindow *parent) : wxFrame(parent, -1, "", wxDefaultPosition, wxDefaultSize, flat::overlay_style) {
		SetBackgroundColour(theme::Get().accent);
	}
	void Place(wxRect rect) {
		rect.Inflate(FromDIP(4));
		if (GetRect() != rect) SetSize(rect);
		if (shape != rect.GetSize()) {
			shape = rect.GetSize();
			int line = std::max(3, FromDIP(3)), radius = FromDIP(10);
			auto region = flat::RoundRegion(shape, radius);
			auto inner = flat::RoundRegion(shape - wxSize(2 * line, 2 * line), std::max(1, radius - line));
			inner.Offset(line, line);
			region.Subtract(inner);
			SetShape(region);
		}
		if (!IsShown()) ShowWithoutActivating();
	}
	bool AcceptsFocus() const override { return false; }
};

/// Explanation with buttons
class SimpleTour::Bubble final : public wxFrame {
	wxPanel *panel;
	flat::Text *title, *text, *progress;
	flat::Button *next, *help, *leave;
public:
	std::function<void ()> on_next, on_help, on_leave;

	Bubble(wxWindow *parent, wxFont const& view_font) : wxFrame(parent, -1, "", wxDefaultPosition, wxDefaultSize, flat::overlay_style) {
		auto const& p = theme::Get();
		SetBackgroundColour(p.raised);
		SetFont(view_font);
		panel = new wxPanel(this);
		panel->SetBackgroundColour(p.raised);
		title = new flat::Text(panel, " ", flat::Text::TITLE);
		text = new flat::Text(panel, " ");
		progress = new flat::Text(panel, " ", flat::Text::DIM);
		leave = new flat::Button(panel, _("End the tutorial"), flat::Button::GHOST);
		help = new flat::Button(panel, " ", flat::Button::NORMAL);
		next = new flat::Button(panel, " ", flat::Button::PRIMARY);
		leave->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_leave(); });
		help->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_help(); });
		next->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_next(); });
		auto line = new wxBoxSizer(wxHORIZONTAL);
		line->Add(leave, wxSizerFlags().Center());
		line->AddStretchSpacer();
		line->Add(help, wxSizerFlags().Center());
		line->Add(next, wxSizerFlags().Center().Border(wxLEFT, FromDIP(8)));
		auto rows = new wxBoxSizer(wxVERTICAL);
		int pad = FromDIP(18);
		rows->Add(progress, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, pad));
		rows->AddSpacer(FromDIP(2));
		rows->Add(title, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, pad));
		rows->AddSpacer(FromDIP(6));
		rows->Add(text, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, pad));
		rows->AddStretchSpacer();
		rows->Add(line, wxSizerFlags().Expand().Border(wxALL, FromDIP(14)));
		panel->SetSizer(rows);
		panel->Bind(wxEVT_PAINT, [this](wxPaintEvent&) {
			wxPaintDC dc(panel);
			flat::Round(dc, panel->GetClientRect(), FromDIP(12), theme::Get().raised, theme::Get().accent);
		});
	}

	void Set(Step const& step, int n, int count) {
		progress->SetText(fmt_progress(n, count));
		title->SetText(step.title);
		text->SetText(step.text);
		next->Show(!step.button.empty());
		if (!step.button.empty()) next->SetLabel(step.button);
		help->Show(!step.help_label.empty());
		if (!step.help_label.empty()) help->SetLabel(step.help_label);
		leave->Show(n < count);

		int width = FromDIP(380), pad = FromDIP(18);
		wxClientDC dc(panel);
		dc.SetFont(title->GetFont());
		int height = FromDIP(18) + GetCharHeight() + FromDIP(4) + FromDIP(2) + static_cast<int>(flat::WrapText(dc, step.title, width - 2 * pad).size()) * (dc.GetCharHeight() + FromDIP(2));
		dc.SetFont(text->GetFont());
		height += FromDIP(6) + static_cast<int>(flat::WrapText(dc, step.text, width - 2 * pad).size()) * (dc.GetCharHeight() + FromDIP(4)) + FromDIP(28) + next->GetBestSize().y + FromDIP(6);
		SetSize(width, height);
		panel->SetSize(GetClientSize());
		SetShape(flat::RoundRegion(wxSize(width, height), FromDIP(12)));
		panel->Layout();
		Refresh();
	}

	static wxString fmt_progress(int n, int count) { return wxString::Format(_("Tutorial, %d of %d"), n, count); }

	/// Next to something without covering it
	void Place(wxRect const& target, wxRect const& area) {
		int gap = FromDIP(14);
		wxSize size = GetSize();
		auto fit = [&](wxPoint pos) {
			pos.x = std::clamp(pos.x, area.x + gap, std::max(area.x + gap, area.GetRight() - size.x - gap));
			pos.y = std::clamp(pos.y, area.y + gap, std::max(area.y + gap, area.GetBottom() - size.y - gap));
			return pos;
		};
		wxPoint centre(target.x + (target.width - size.x) / 2, target.y + (target.height - size.y) / 2);
		wxPoint best = fit({centre.x, centre.y});
		if (target.x - area.x > size.x + 2 * gap) best = fit({target.x - size.x - gap, std::min(centre.y, target.y + FromDIP(40))});
		else if (target.width > 2 * size.x) best = fit({target.x + gap, target.y - size.y - gap});
		else if (area.GetBottom() - target.GetBottom() > size.y + 2 * gap) best = fit({centre.x, target.GetBottom() + gap});
		else if (target.y - area.y > size.y + 2 * gap) best = fit({centre.x, target.y - size.y - gap});
		else if (area.GetRight() - target.GetRight() > size.x + 2 * gap) best = fit({target.GetRight() + gap, centre.y});
		if (GetPosition() != best) Move(best);
		if (!IsShown()) ShowWithoutActivating();
	}
};

SimpleTour::SimpleTour(SimpleView& view, std::function<void ()> on_end)
: view(view)
, on_end(std::move(on_end))
, bubble(new Bubble(wxGetTopLevelParent(&view), view.GetFont()))
, ring(new Ring(wxGetTopLevelParent(&view)))
{
	bubble->on_next = [this] { Go(current + 1); };
	bubble->on_help = [this] { if (current >= 0 && steps[current].help) steps[current].help(); };
	bubble->on_leave = [this] { this->on_end(); };
	timer.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { OnTimer(); });
	MakeSteps();
	Go(0);
	timer.Start(100);
}

SimpleTour::~SimpleTour() {
	timer.Stop();
	bubble->Destroy();
	ring->Destroy();
}

void SimpleTour::TimeTheRest() {
	auto& model = view.Model();
	view.Stop();
	model.Change(_("set the time"), [&] {
		for (size_t n = 0; n < model.Sentences().size() && n < std::size(practice); ++n)
			if (!model.Sentences()[n].IsTimed()) model.SetTime(n, practice[n].start, practice[n].end);
	});
}

void SimpleTour::MakeSteps() {
	auto& model = view.Model();
	int page = 0;
	auto add = [&](Step step) { step.page = page; steps.push_back(std::move(step)); };
	add({"field", _("Here is where the lyrics go"), _("One sentence per line, like in a letter. A song for practice is already open. Write something of your own, or let the program fill in lyrics which fit to the song."),
		"", [&] { return model.Sentences().size() >= 4; }, {}, [&, this] {
			Lyrics lyrics;
			for (auto const& line : practice) lyrics.lines.push_back({0, 0, line.text, "", {}});
			model.Import(lyrics);
			Go(current + 1);
		}, _("Fill it in for me")});
	add({"next", _("Well done. On to the next step"), _("The large button at the bottom always leads to the next step. At the top you can see where you are, and go back at any time."),
		"", [this] { return view.Step() == 1; }, {}, {}, ""});
	page = 1;
	add({"pad", _("Now the sentences learn when to appear"), _("Press the space bar once to start the song. As soon as you hear the melody of the first sentence, hold the space bar down. Let go when it ends. Then the same for the next one."),
		"", [&] { return model.Sentences().size() - model.CountUntimed() >= 2; }, {}, [&, this] { TimeTheRest(); Go(current + 1); }, _("Show me")});
	add({"pad", _("That's how it's done!"), _("It doesn't have to be perfect. \"Once more\" goes back one sentence. Go on until the end, or let the program do the rest this time."),
		"", [&] { return model.CountUntimed() == 0; }, {}, [&, this] { TimeTheRest(); Go(current + 1); }, _("Do the rest for me")});
	add({"strip", _("Every sentence is a block"), _("Grab a block with the mouse to move it, or its edges to make it longer or shorter. A double-click plays it. This is how you repair small mistakes."),
		_("Got it"), {}, [this] { view.Stop(); }, {}, ""});
	add({"listen", _("Or let the computer listen"), _("With a real song you can click here instead. The computer listens to the song and finds the time of every sentence and every word. It has to download something once for this, so skip it for now."),
		_("Got it"), {}, {}, {}, ""});
	add({"next", _("Now the fun part"), _("Go to the next step to choose an effect."), "", [this] { return view.Step() == 2; }, {}, {}, ""});
	page = 2;
	add({"gallery", _("Click on any effect"), _("It's used for all sentences and played right away. Try a few of them. Move the mouse over a picture to see it move. The ones under \"Beat\" dance to the music."),
		"", [&] { return model.HasEffects(); }, {}, {}, ""});
	add({"tabs", _("Every effect is a puzzle"), _("Click on \"Build your own\" up here. The effect you have just chosen is taken apart into its pieces there."),
		"", [this] { return view.Find("board") != nullptr; }, {}, [this] { view.Find("tab puzzle"); Go(current + 1); }, _("Show me")});
	add({"board", _("Make your own effect"), _("Click on a place of the board, then on one of the pieces below. Whatever you put together fits. \"Surprise me\" puts one together for you, and \"Keep it\" saves it for other songs."),
		_("Go on"), [&] { return model.Sentences().size() > 0 && model.GetEffect(0).id.starts_with("="); }, {}, {}, ""});
	add({"tabs", _("Looks good, doesn't it?"), _("Under \"Font and colours\" you find ready-made looks, all your fonts, the size and the position. \"Title\" puts the name of the song at the beginning. Try it if you like."),
		_("Go on"), {}, {}, {}, ""});
	add({"next", _("Nearly there"), _("The last step makes a video out of it."), "", [this] { return view.Step() == 3; }, {}, {}, ""});
	page = 3;
	add({"video", _("And this makes the video"), _("The program has already checked if anything is wrong. Click here to save the video, or keep the subtitles as a file to go on later. Below it you find videos with a transparent background, short clips and more."),
		_("Go on"), {}, {}, {}, ""});
	add({"search", _("If you can't find something, search for it"), _("Functions, effects and sentences are all in here, and the first letters of the pinyin are enough. The program also keeps a copy every minute, you find them under \"Earlier versions\". That's everything, you can do it now!"),
		_("Finish the tutorial"), {}, {}, {}, ""});
}

void SimpleTour::Go(int n) {
	if (n >= static_cast<int>(steps.size())) return on_end();
	current = n;
	wait = 0;
	if (steps[n].enter) steps[n].enter();
	bubble->Set(steps[n], n + 1, steps.size());
	Place();
}

void SimpleTour::Place() {
	auto top = static_cast<wxTopLevelWindow *>(wxGetTopLevelParent(&view));
	auto target = view.Find(steps[current].target);
	// Another window of the program is more important at the moment
	if (top->IsIconized() || !top->IsEnabled() || !target || !target->IsShownOnScreen()) {
		flat::HideQuietly(ring);
		if (top->IsIconized() || !top->IsEnabled()) flat::HideQuietly(bubble);
		else bubble->Place(view.GetScreenRect(), view.GetScreenRect());
		return;
	}
	ring->Place(target->GetScreenRect());
	bubble->Place(target->GetScreenRect(), view.GetScreenRect());
	view.PlaceToast();
}

wxRect SimpleTour::BubbleRect() const { return bubble->IsShown() ? bubble->GetScreenRect() : wxRect(); }

void SimpleTour::OnTimer() {
	if (current < 0) return;
	// People may go on or back on their own
	int page = view.Step();
	if (page >= 0 && page != steps[current].page && (!steps[current].done || !steps[current].done())) {
		int next = current;
		if (page > steps[current].page)
			while (steps[next].page < page) ++next;
		else
			while (steps[next].page > page) --next;
		return Go(next);
	}
	Place();
	if (!steps[current].done || !steps[current].done()) {
		wait = 0;
		return;
	}
	// Give people a moment to see what they have done
	if (++wait > 6) Go(current + 1);
}
