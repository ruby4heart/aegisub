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
/// @file simple_title.cpp
/// @see simple_title.h

#include "simple_title.h"

#include "ass_dialogue.h"
#include "ass_file.h"
#include "ass_style.h"
#include "async_video_provider.h"
#include "compat.h"
#include "dialogs.h"
#include "font_picker.h"
#include "fx_apply.h"
#include "fx_preview.h"
#include "fx_strips.h"
#include "fx_title.h"
#include "fx_widgets.h"
#include "include/aegisub/context.h"
#include "libresrc/libresrc.h"
#include "project.h"
#include "simple_view.h"
#include "simple_widgets.h"
#include "theme.h"
#include "utils.h"
#include "video_controller.h"
#include "video_frame.h"

#include <libaegisub/format.h>

#include <algorithm>
#include <map>
#include <wx/dcbuffer.h>
#include <wx/image.h>
#include <wx/intl.h>
#include <wx/panel.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>

namespace {
struct Design { const char *id, *name; };
constexpr Design designs[] = {
	{"simple", wxTRANSLATE("Simple")}, {"letters", wxTRANSLATE("Letter by letter")}, {"shine", wxTRANSLATE("Gleam")},
	{"film", wxTRANSLATE("Film")}, {"player", wxTRANSLATE("Record")}, {"neon", wxTRANSLATE("Neon")},
	{"corner", wxTRANSLATE("In the corner")}, {"vertical", wxTRANSLATE("From top to bottom")}, {"typing", wxTRANSLATE("Typewriter")},
};
constexpr int pictures = 16, sample = 5000;

wxColour FromBGR(std::string const& text) {
	long bgr = strtol(text.c_str(), nullptr, 16);
	return wxColour(bgr & 255, bgr >> 8 & 255, bgr >> 16 & 255);
}

/// Small moving pictures of all designs with the real text
class Gallery final : public wxScrolled<wxWindow> {
	std::map<std::string, std::vector<wxBitmap>> films;
	std::string active;
	int hover = -1, frame = 0, columns = 3, width = 0, height = 0;
	wxTimer timer;
	FxWorker worker;
	std::shared_ptr<VideoFrame> background;
	wxString background_key;

	void Arrange() {
		int gap = FromDIP(10), full = GetClientSize().x;
		columns = std::max(1, (full + gap) / (FromDIP(112) + gap));
		width = (full + gap) / columns - gap;
		height = width * 9 / 16 + FromDIP(28);
		int rows = (static_cast<int>(std::size(designs)) + columns - 1) / columns;
		SetVirtualSize(full, rows * (height + gap));
		Refresh(false);
	}

	wxRect Card(int n) const {
		int gap = FromDIP(10), x = n % columns * (width + gap), y = n / columns * (height + gap);
		CalcScrolledPosition(x, y, &x, &y);
		return wxRect(x, y, width, height);
	}

	int Find(wxPoint pos) const {
		for (int n = 0; n < static_cast<int>(std::size(designs)); ++n)
			if (Card(n).Contains(pos)) return n;
		return -1;
	}

	void OnPaint(wxPaintEvent&) {
		auto const& p = theme::Get();
		wxAutoBufferedPaintDC dc(this);
		dc.SetBackground(wxBrush(GetParent()->GetBackgroundColour()));
		dc.Clear();
		for (int n = 0; n < static_cast<int>(std::size(designs)); ++n) {
			auto rect = Card(n);
			if (rect.y > GetClientSize().y || rect.GetBottom() < 0) continue;
			bool chosen = active == designs[n].id;
			wxRect picture(rect.x, rect.y, width, width * 9 / 16);
			auto const& film = films[designs[n].id];
			// A moment in which everything is there
			int now = n == hover ? frame : pictures * 6 / 10;
			if (now < static_cast<int>(film.size()) && film[now].IsOk())
				dc.DrawBitmap(film[now], picture.GetPosition());
			else {
				dc.SetPen(*wxTRANSPARENT_PEN);
				dc.SetBrush(wxBrush(p.hover));
				dc.DrawRectangle(picture);
			}
			flat::Frame(dc, picture, FromDIP(8), chosen ? p.accent : n == hover ? p.dim : p.border, GetParent()->GetBackgroundColour());
			if (chosen) flat::Frame(dc, wxRect(picture).Deflate(1), FromDIP(7), p.accent, p.accent);
			dc.SetFont(chosen ? GetFont().Bold() : GetFont());
			dc.SetTextForeground(chosen ? p.accent : p.text);
			dc.DrawLabel(wxGetTranslation(designs[n].name), wxRect(rect.x, picture.GetBottom() + 1, width, FromDIP(24)), wxALIGN_CENTER);
		}
	}

public:
	std::function<void (std::string const&)> on_select;

	Gallery(wxWindow *parent) : wxScrolled<wxWindow>(parent, -1, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE), timer(this) {
		SetBackgroundStyle(wxBG_STYLE_PAINT);
		SetScrollRate(0, FromDIP(24));
		Bind(wxEVT_PAINT, &Gallery::OnPaint, this);
		Bind(wxEVT_SIZE, [this](wxSizeEvent& evt) { evt.Skip(); Arrange(); });
		Bind(wxEVT_MOTION, [this](wxMouseEvent& evt) {
			int now = Find(evt.GetPosition());
			if (now == hover) return;
			hover = now;
			frame = 0;
			if (hover >= 0) timer.Start(sample / pictures / 2);
			else timer.Stop();
			SetCursor(hover >= 0 ? wxCursor(wxCURSOR_HAND) : wxNullCursor);
			Refresh(false);
		});
		Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) { hover = -1; timer.Stop(); Refresh(false); });
		Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
			frame = (frame + 1) % pictures;
			if (hover >= 0) RefreshRect(Card(hover), false);
		});
		Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& evt) {
			if (int n = Find(evt.GetPosition()); n >= 0) on_select(designs[n].id);
		});
	}

	void SetActive(std::string const& id) {
		if (active == id) return;
		active = id;
		Refresh(false);
	}

	/// Make the pictures again
	void Render(agi::Context *c, FxTitle title, AssStyle const& base, int start) {
		worker.Clear();
		int w = c->ass->GetScriptInfoAsInt("PlayResX"), h = c->ass->GetScriptInfoAsInt("PlayResY");
		if (w <= 0 || h <= 0) w = 1920, h = 1080;
		if (title.IsEmpty()) {
			title.title = from_wx(_("Name of the song"));
			title.artist = from_wx(_("Singer"));
		}
		int shot_width = h > w ? 400 : 560, shot_height = shot_width * h / w;
		auto key = wxString::Format("%d %d %d %s", shot_width, shot_height, start / 1000, c->project->VideoName().wstring());
		if (key != background_key || !background) {
			background_key = key;
			background = MakeFxBackground(shot_width, shot_height);
			try {
				if (auto provider = c->project->VideoProvider()) {
					int n = std::clamp(c->videoController->FrameAtTime(start + 1500), 0, provider->GetFrameCount() - 1);
					auto image = GetImage(*provider->GetFrame(n, c->videoController->TimeAtFrame(n) / 1000., true));
					image.Rescale(shot_width, shot_height, wxIMAGE_QUALITY_BILINEAR);
					auto from = image.GetData();
					for (size_t i = 0; i < static_cast<size_t>(shot_width) * shot_height; ++i)
						for (int k = 0; k < 3; ++k) background->data[i * 4 + k] = from[i * 3 + 2 - k];
				}
			}
			catch (...) { }
		}

		auto scene = MakeFxScene(c);
		auto style = MakeTitleStyle(base);
		scene.styles.erase(std::remove_if(scene.styles.begin(), scene.styles.end(), [](std::string const& line) { return line.find(fx_title_style) != line.npos; }), scene.styles.end());
		scene.styles.push_back(style.GetEntryData());
		for (auto const& design : designs) {
			title.design = design.id;
			scene.others.clear();
			for (auto const& part : MakeTitle(title, style, w, h, sample)) {
				AssDialogue line;
				line.Layer = part.layer;
				line.Start = part.start;
				line.End = part.end;
				line.Style = fx_title_style;
				line.Text = part.text;
				scene.others.push_back(line.GetEntryData());
			}
			FxShot shot;
			shot.width = shot_width;
			shot.height = shot_height;
			shot.background = background;
			shot.start = 0;
			shot.end = sample / 1000.;
			shot.count = pictures;
			auto part = title.GetView(w, h);
			shot.crop.x = static_cast<int>(part.x * shot_width);
			shot.crop.y = static_cast<int>(part.y * shot_height);
			shot.crop.width = std::min(static_cast<int>(part.width * shot_width), shot_width - shot.crop.x);
			shot.crop.height = std::min(shot.crop.width * 9 / 16, shot_height - shot.crop.y);
			worker.Add(scene, shot, nullptr, [this, id = std::string(design.id)](int n, std::shared_ptr<VideoFrame> frame, int) {
				auto& film = films[id];
				film.resize(pictures);
				film[n] = wxBitmap(GetImage(*frame).Scale(width, width * 9 / 16, wxIMAGE_QUALITY_BICUBIC));
				if (n == pictures * 6 / 10) Refresh(false);
			});
		}
	}
};

/// Colours next to each other, and one which can be anything
class Swatches final : public flat::Control {
	static constexpr const char *ready[] = {"FF8C5B", "916FFF", "57C8FF", "ACD654", "4C8AFF", "D06BFF", "313AC4", "F5F0F0"};
	std::string colour;
	std::function<void (std::string const&)> on_change;

	static constexpr int count = std::size(ready) + 1;
	int Step() const { return FromDIP(30); }

	void Paint(wxDC& dc) override {
		auto const& p = theme::Get();
		bool known = std::find(std::begin(ready), std::end(ready), colour) != std::end(ready);
		int r = FromDIP(9);
		for (int n = 0; n < count; ++n) {
			bool own = n + 1 == count, active = own ? !known : colour == ready[n];
			wxPoint center(Step() * n + Step() / 2, GetClientSize().y / 2);
			auto fill = own ? (known ? p.hover : FromBGR(colour)) : FromBGR(ready[n]);
			if (active) flat::Round(dc, wxRect(center.x - r - FromDIP(4), center.y - r - FromDIP(4), 2 * r + FromDIP(8), 2 * r + FromDIP(8)), r + FromDIP(4), Background(), p.accent);
			flat::Round(dc, wxRect(center.x - r, center.y - r, 2 * r, 2 * r), r, fill, theme::Blend(fill, p.text, .3));
			if (own && known) {
				dc.SetPen(wxPen(p.dim, FromDIP(2)));
				dc.DrawLine(center.x - r / 2, center.y, center.x + r / 2 + 1, center.y);
				dc.DrawLine(center.x, center.y - r / 2, center.x, center.y + r / 2 + 1);
			}
		}
	}

	void Click(wxPoint pos) override {
		int n = pos.x / Step();
		if (n < 0 || n >= count) return;
		if (n + 1 < count) return on_change(ready[n]);
		CallAfter([this] {
			auto now = FromBGR(colour);
			std::string picked;
			GetColorFromUser(GetParent(), agi::Color(now.Red(), now.Green(), now.Blue()), false, [&](agi::Color c) { picked = agi::format("%02X%02X%02X", c.b, c.g, c.r); });
			if (!picked.empty()) on_change(picked);
		});
	}

	wxSize DoGetBestSize() const override { return wxSize(Step() * count, FromDIP(30)); }

public:
	Swatches(wxWindow *parent, std::function<void (std::string const&)> on_change) : Control(parent), on_change(std::move(on_change)) {
		SetCursor(wxCursor(wxCURSOR_HAND));
		SetToolTip(_("Colour of the small parts"));
	}
	void SetColour(std::string const& bgr) { colour = bgr; Refresh(); }
};

class Page final : public wxPanel, public TitlePage {
	SimpleView& view;
	SimpleModel& model;
	agi::Context *c;
	wxTextCtrl *title, *artist, *more;
	Gallery *gallery;
	Swatches *colours;
	flat::Chips *length;
	flat::Button *play, *remove;
	flat::Text *hint;
	wxTimer typing;
	FxTitle now;
	bool there = false; ///< Is it in the file?
	bool busy = false;
	int merge = -1;
	std::string rendered;

	static constexpr int lengths[] = {0, 3, 5, 8};

	void Read() {
		auto text = [](wxTextCtrl *from) { return from_wx(from->GetValue().Strip(wxString::both)); };
		now.title = text(title);
		now.artist = text(artist);
		now.more = text(more);
	}

	void ShowState() {
		gallery->SetActive(there ? now.design : "");
		colours->SetColour(now.GetAccent());
		play->Enable(there);
		remove->Enable(there);
		auto [start, end] = model.GetTitleTime(now.seconds);
		int first = 1 << 30;
		for (auto const& s : model.Sentences()) if (s.IsTimed()) first = std::min(first, s.start);
		hint->SetText(!there ? _("Click on a design to use it. It's shown before the first sentence.") :
			first < end ? _("The first sentence comes early, so both are visible at the same time. \"In the corner\" fits best then.") :
			_("It's shown before the first sentence. Everything can still be changed."));
	}

	/// Pictures only depend on some of the settings
	void Render() {
		auto base = model.GetStyle(false);
		AssStyle style = base ? *base : AssStyle();
		auto what = now;
		what.design.clear();
		auto state = what.Write() + style.GetEntryData() + c->project->VideoName().string() + std::string(c->ass->GetScriptInfo("PlayResX"));
		if (state == rendered) return;
		rendered = state;
		gallery->Render(c, now, style, model.GetTitleTime(now.seconds).first);
	}

	void Use(bool show) {
		typing.Stop();
		Read();
		if (now.IsEmpty() && show) {
			view.Say(_("Write the name of the song first."));
			title->SetFocus();
			return;
		}
		there = !now.IsEmpty();
		busy = true;
		view.Stop();
		merge = model.SetTitle(now, merge);
		busy = false;
		ShowState();
		Render();
		if (show && there) Play();
	}

	void Play() {
		auto [start, end] = model.GetTitleTime(now.seconds);
		view.PlayRange(std::max(0, start - 150), end + 100);
	}

public:
	Page(wxWindow *parent, SimpleView& view)
	: wxPanel(parent, -1, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxCLIP_CHILDREN)
	, view(view), model(view.Model()), c(view.Context())
	{
		theme::Apply(this);
		auto all = new wxBoxSizer(wxVERTICAL);
		int gap = FromDIP(8);
		auto grid = new wxFlexGridSizer(2, gap, gap);
		grid->AddGrowableCol(1, 1);
		auto add = [&](wxString const& label, wxString const& example) {
			auto text = new flat::Text(this, label, flat::Text::DIM);
			text->SetMinSize(wxSize(GetTextExtent(label).x + FromDIP(4), GetCharHeight() + FromDIP(4)));
			auto field = new wxTextCtrl(this, -1, "", wxDefaultPosition, FromDIP(wxSize(100, 28)), wxTE_PROCESS_ENTER);
			theme::Apply(field);
			field->SetHint(example);
			field->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { typing.StartOnce(400); });
			field->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) { Use(true); });
			grid->Add(text, wxSizerFlags().Center());
			grid->Add(field, wxSizerFlags().Expand());
			return field;
		};
		title = add(_("Song"), _("Name of the song"));
		artist = add(_("Singer"), _("Who sings it"));
		more = add(_("Small"), _("Anything else, for example who wrote it"));
		all->Add(grid, wxSizerFlags().Expand());
		all->AddSpacer(FromDIP(10));
		hint = new flat::Text(this, _("Click on a design to use it. It's shown before the first sentence."), flat::Text::DIM);
		all->Add(hint, wxSizerFlags().Expand());
		all->AddSpacer(FromDIP(8));
		gallery = new Gallery(this);
		gallery->on_select = [this](std::string const& id) {
			now.design = id;
			CallAfter([this] { Use(true); });
		};
		all->Add(gallery, wxSizerFlags(1).Expand());
		all->AddSpacer(gap);

		auto row = [&](wxString const& label, wxWindow *control) {
			auto line = new wxBoxSizer(wxHORIZONTAL);
			auto text = new flat::Text(this, label, flat::Text::DIM);
			text->SetMinSize(wxSize(std::max(GetTextExtent(_("Colour")).x, GetTextExtent(_("Duration")).x) + FromDIP(8), GetCharHeight() + FromDIP(4)));
			line->Add(text, wxSizerFlags().Center());
			line->Add(control, wxSizerFlags().Center());
			all->Add(line, wxSizerFlags().Border(wxBOTTOM, FromDIP(4)));
		};
		colours = new Swatches(this, [this](std::string const& colour) {
			now.accent = colour;
			colours->SetColour(colour);
			if (there) Use(true);
			else Render();
		});
		row(_("Colour"), colours);
		length = new flat::Chips(this, {_("Automatic"), _("3 seconds"), _("5 seconds"), _("8 seconds")}, false, [this] {
			now.seconds = lengths[length->GetSelection()];
			if (there) Use(true);
		});
		length->SetMinSize(FromDIP(wxSize(310, 26)));
		row(_("Duration"), length);

		auto buttons = new wxBoxSizer(wxHORIZONTAL);
		play = new flat::Button(this, _("Play it again"), flat::Button::NORMAL, GETBUNDLE(button_play, 18));
		play->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Play(); });
		remove = new flat::Button(this, _("Without a title"), flat::Button::NORMAL);
		remove->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
			typing.Stop();
			there = false;
			busy = true;
			this->view.Stop();
			model.SetTitle({});
			merge = -1;
			busy = false;
			ShowState();
		});
		buttons->Add(play);
		buttons->Add(remove, wxSizerFlags().Border(wxLEFT, gap));
		all->AddSpacer(FromDIP(4));
		all->Add(buttons);
		SetSizer(all);

		typing.Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
			if (there) return Use(false);
			Read();
			Render();
		});
	}

	wxPanel *Window() override { return this; }

	void Enter() override {
		auto old = model.GetTitle();
		there = !old.IsEmpty();
		merge = -1;
		if (there)
			now = old;
		else if (now.IsEmpty()) {
			auto file = c->project->VideoName();
			if (file.empty() || file.string()[0] == '?') file = c->project->AudioName();
			auto name = file.string()[0] == '?' ? std::string() : file.stem().string();
			// "practice" is the song of the tutorial
			auto guess = name.empty() || name == "practice" ? FxTitle() : FxTitle::Guess(name);
			now.title = guess.title;
			now.artist = guess.artist;
		}
		for (auto [field, text] : {std::pair{title, &now.title}, {artist, &now.artist}, {more, &now.more}}) field->ChangeValue(to_wx(*text));
		length->SetSelection(std::find(std::begin(lengths), std::end(lengths), now.seconds) - std::begin(lengths));
		ShowState();
		Render();
	}

	void Leave() override {
		if (!typing.IsRunning()) return;
		typing.Stop();
		Read();
		if (there) Use(false);
	}

	void OnChange() override {
		// Undo, or a change from somewhere else
		if (busy || typing.IsRunning()) return;
		auto old = model.GetTitle();
		if (old != now || old.IsEmpty() == there) Enter();
		else ShowState();
	}
};
}

TitlePage *MakeTitlePage(wxWindow *parent, SimpleView& view) { return new Page(parent, view); }
