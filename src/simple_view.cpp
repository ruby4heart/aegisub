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
/// @file simple_view.cpp
/// @see simple_view.h

#include "simple_view.h"

#include "ass_dialogue.h"
#include "ass_file.h"
#include "async_video_provider.h"
#include "audio_controller.h"
#include "audio_provider_factory.h"
#include "command/command.h"
#include "compat.h"
#include "dialogs.h"
#include "finder.h"
#include "format.h"
#include "frame_main.h"
#include "include/aegisub/context.h"
#include "libresrc/libresrc.h"
#include "lyrics_import.h"
#include "options.h"
#include "project.h"
#include "simple_tour.h"
#include "simple_widgets.h"
#include "subs_controller.h"
#include "theme.h"
#include "utils.h"
#include "video_controller.h"
#include "video_display.h"
#include "video_provider_dummy.h"
#include "video_provider_manager.h"

#include <libaegisub/audio/provider.h>
#include <libaegisub/charset.h>
#include <libaegisub/charset_conv.h>
#include <libaegisub/format_path.h>
#include <libaegisub/fs.h>
#include <libaegisub/mru.h>
#include <libaegisub/path.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <wx/filename.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>

namespace {
enum { TICK_MS = 30 };

std::string Extension(agi::fs::path const& file) {
	auto ret = file.extension().string();
	std::transform(ret.begin(), ret.end(), ret.begin(), [](unsigned char ch) { return ch < 128 ? tolower(ch) : ch; });
	return ret;
}

bool IsOneOf(std::string const& extension, std::initializer_list<const char *> list) {
	return std::any_of(list.begin(), list.end(), [&](const char *other) { return extension == other; });
}

enum class Kind { SUBTITLES, LYRICS, VIDEO, SOUND, PICTURE, OTHER };
Kind GetKind(agi::fs::path const& file) {
	auto ext = Extension(file);
	if (IsOneOf(ext, {".ass", ".ssa", ".sub", ".ttxt"})) return Kind::SUBTITLES;
	if (IsOneOf(ext, {".txt", ".lrc", ".srt", ".vtt"})) return Kind::LYRICS;
	if (IsOneOf(ext, {".jpg", ".jpeg", ".png", ".bmp", ".gif"})) return Kind::PICTURE;
	if (IsOneOf(ext, {".mp3", ".wav", ".flac", ".m4a", ".aac", ".ogg", ".opus", ".wma", ".ape", ".ac3", ".mka", ".tta", ".w64"})) return Kind::SOUND;
	auto formats = VideoProviderFactory::GetFileExtensions();
	if (std::binary_search(formats.begin(), formats.end(), ext)) return Kind::VIDEO;
	return Kind::OTHER;
}

std::string Filter(std::vector<std::string> const& extensions) {
	std::string ret;
	for (auto const& ext : extensions) ret += (ret.empty() ? "*" : ";*") + ext;
	return ret;
}

/// Plain area in one colour
wxPanel *MakeArea(wxWindow *parent) {
	auto ret = new wxPanel(parent, -1, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxCLIP_CHILDREN);
	theme::Apply(ret);
	return ret;
}

wxPanel *MakeLine(wxWindow *parent, bool vertical) {
	auto ret = new wxPanel(parent, -1, wxDefaultPosition, vertical ? wxSize(1, -1) : wxSize(-1, 1));
	ret->SetBackgroundColour(theme::Get().border);
	return ret;
}

/// One of the files which were open before
class Recent final : public flat::Control {
	wxString name, folder;
	std::function<void ()> on_click;
	void Click(wxPoint) override { on_click(); }
	wxSize DoGetBestSize() const override { return FromDIP(wxSize(300, 34)); }
	void Paint(wxDC& dc) override {
		auto const& p = theme::Get();
		auto rect = GetClientRect();
		if (hovered) flat::Round(dc, rect, FromDIP(8), p.hover);
		auto icon = flat::Tinted(GETBUNDLE(easy_recent, 18), FromDIP(18), hovered ? p.accent : p.dim);
		dc.DrawBitmap(icon, FromDIP(10), (rect.height - icon.GetHeight()) / 2, true);
		int x = FromDIP(38), room = rect.width - x - FromDIP(10);
		dc.SetTextForeground(p.text);
		wxString shown = wxControl::Ellipsize(name, dc, wxELLIPSIZE_MIDDLE, room * 2 / 3);
		dc.DrawLabel(shown, wxRect(x, 0, room, rect.height), wxALIGN_CENTER_VERTICAL);
		int width = dc.GetTextExtent(shown).x + FromDIP(14);
		dc.SetFont(GetFont().Scaled(.92f));
		dc.SetTextForeground(p.dim);
		dc.DrawLabel(wxControl::Ellipsize(folder, dc, wxELLIPSIZE_MIDDLE, room - width), wxRect(x + width, 0, room - width, rect.height), wxALIGN_CENTER_VERTICAL);
	}
public:
	Recent(wxWindow *parent, agi::fs::path const& file, std::function<void ()> on_click)
	: Control(parent), name(file.filename().wstring()), folder(file.parent_path().wstring()), on_click(std::move(on_click)) {
		SetCursor(wxCursor(wxCURSOR_HAND));
		SetMinSize(DoGetBestSize());
	}
};

/// Page which is open when there isn't anything to work on
class WelcomePage final : public wxPanel {
	SimpleView& view;
	wxBoxSizer *recent, *unfinished;
	flat::Text *recent_title;
	bool dismissed = false;
public:
	flat::Card *practice;
	wxWindow *space;
	WelcomePage(wxWindow *parent, SimpleView& view) : wxPanel(parent, -1, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxCLIP_CHILDREN), view(view) {
		theme::Apply(this);
		auto column = new wxBoxSizer(wxVERTICAL);
		int gap = FromDIP(14), width = FromDIP(880);
		auto title = new flat::Text(this, _("What do you want to put subtitles on?"), flat::Text::TITLE);
		auto hint = new flat::Text(this, _("Choose one, or drag a file into the window."), flat::Text::DIM);
		column->SetMinSize(width, -1);
		unfinished = new wxBoxSizer(wxHORIZONTAL);
		column->Add(unfinished, wxSizerFlags().Expand());
		space = new wxPanel(this, -1, wxDefaultPosition, wxSize(1, FromDIP(26)));
		theme::Apply(space);
		column->Add(space);
		column->Add(title, wxSizerFlags().Expand());
		column->Add(hint, wxSizerFlags().Expand().Border(wxTOP, FromDIP(4)));

		auto cards = new wxBoxSizer(wxHORIZONTAL);
		auto add = [&](wxBitmapBundle const& icon, wxString const& name, wxString const& text, std::function<void ()> work) {
			auto card = new flat::Card(this, icon, name, text, false, std::move(work));
			if (!cards->IsEmpty()) cards->AddSpacer(gap);
			cards->Add(card, wxSizerFlags(1).Expand());
		};
		add(GETBUNDLE(easy_video, 32), _("I have a video"), _("Write lyrics or subtitles on top of it, with effects"), [&view] { view.OpenVideo(false); });
		add(GETBUNDLE(easy_music, 32), _("I only have a song"), _("The background can be a picture of yours or a nice colour"), [&view] { view.OpenMusic(); });
		add(GETBUNDLE(easy_open, 32), _("Go on with a file"), _("Open subtitles you have saved before"), [&view] { view.OpenSubtitles(); });
		column->Add(cards, wxSizerFlags().Expand().Border(wxTOP, FromDIP(18)));

		practice = new flat::Card(this, GETBUNDLE(easy_learn, 24), _("Is it your first time? Learn it in 3 minutes"), _("You make a real one together with the program, everything you need is already there"), true, [&view] { view.StartTour(); });
		column->Add(practice, wxSizerFlags().Expand().Border(wxTOP, gap));

		recent_title = new flat::Text(this, _("Opened recently"), flat::Text::DIM);
		column->Add(recent_title, wxSizerFlags().Expand().Border(wxTOP, FromDIP(22)));
		recent = new wxBoxSizer(wxVERTICAL);
		column->Add(recent, wxSizerFlags().Expand().Border(wxTOP, FromDIP(4)));

		auto all = new wxBoxSizer(wxVERTICAL);
		all->AddStretchSpacer(2);
		all->Add(column, wxSizerFlags().CenterHorizontal().Border(wxLEFT | wxRIGHT, FromDIP(20)));
		all->AddStretchSpacer(3);
		SetSizer(all);
		Reload();
	}

	void Reload() {
		unfinished->Clear(true);
		if (auto all = SubsController::FindUnfinished(); !all.empty() && !dismissed) {
			auto file = all.front();
			auto name = (file.original.empty() ? file.copy.stem().stem().stem() : file.original.filename()).wstring();
			auto when = wxFileName(file.copy.wstring()).GetModificationTime();
			auto card = new flat::Card(this, GETBUNDLE(easy_history, 24), _("Your last work wasn't saved. Go on with it"),
				fmt_tl("%s, as it was on %s", name, flat::ShowDay(when) + " " + when.Format("%H:%M")), true, [this, file] { CallAfter([=, this] { view.OpenUnfinished(file.marker, file.copy, file.original); }); });
			card->SetStrong(true);
			auto no = new flat::Button(this, _("Don't need it"), flat::Button::GHOST);
			no->Bind(wxEVT_BUTTON, [this, all](wxCommandEvent&) {
				for (auto const& file : all) agi::fs::Remove(file.marker);
				dismissed = true;
				CallAfter([this] { Reload(); });
			});
			unfinished->Add(card, wxSizerFlags(1).Expand());
			unfinished->Add(no, wxSizerFlags().Center().Border(wxLEFT, FromDIP(8)));
			unfinished->AddSpacer(1);
			unfinished->SetMinSize(wxSize(-1, card->GetMinSize().y));
		}
		space->Show(!unfinished->IsEmpty());
		// Only one thing can be the most important one
		practice->SetStrong(unfinished->IsEmpty());
		recent->Clear(true);
		int count = 0;
		for (auto const& file : *config::mru->Get("Subtitle")) {
			if (count == 4) break;
			if (!agi::fs::FileExists(file)) continue;
			recent->Add(new Recent(this, file, [this, file] { CallAfter([=, this] { view.Open({file}); }); }), wxSizerFlags().Expand());
			++count;
		}
		recent_title->Show(count);
		Layout();
	}
};
}

// ------------------------------------------------------------ SimplePage

SimplePage::SimplePage(wxWindow *parent, SimpleView& view)
: wxPanel(parent, -1, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxCLIP_CHILDREN)
, view(view)
, model(view.Model())
, c(view.Context())
, rows(new wxBoxSizer(wxVERTICAL))
{
	theme::Apply(this);
	SetSizer(rows);
}

flat::Text *SimplePage::AddHead(wxString const& title, wxString const& text) {
	int pad = FromDIP(18);
	rows->Add(new flat::Text(this, title, flat::Text::TITLE), wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, pad));
	rows->AddSpacer(FromDIP(4));
	auto explanation = new flat::Text(this, text, flat::Text::DIM);
	rows->Add(explanation, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, pad));
	return explanation;
}

void SimplePage::AddFoot(wxString const& label) {
	int pad = FromDIP(18);
	next = new flat::Button(this, label, flat::Button::PRIMARY);
	next->SetFont(GetFont().Scaled(1.15f).Bold());
	next->SetMinSize(wxSize(-1, FromDIP(44)));
	next->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { OnNext(); });
	rows->Add(next, wxSizerFlags().Expand().Border(wxALL, pad));
}

void SimplePage::OnNext() { view.Go(view.Step() + 1); }

// ------------------------------------------------------------ SimpleView

SimpleView::SimpleView(wxWindow *parent, agi::Context *c)
: wxPanel(parent, -1, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxCLIP_CHILDREN | wxWANTS_CHARS)
, c(c)
, model(c)
, old_display(c->videoDisplay)
, old_slider(c->videoSlider)
{
	theme::Apply(this);
	// A bit larger than in the window for professionals
	SetFont(GetFont().Scaled(1.1f));
	c->videoController->SetFollowLine(false);
	c->videoController->Stop();
	c->audioController->Stop();

	MakeHeader();
	work = MakeArea(this);
	start = new WelcomePage(this, *this);
	MakeVideo();

	auto columns = new wxBoxSizer(wxHORIZONTAL);
	columns->Add(left, wxSizerFlags(1).Expand());
	columns->Add(MakeLine(work, true), wxSizerFlags().Expand());
	for (auto make : {MakeWordsPage, MakeTimingPage, MakeLookPage, MakeExportPage}) {
		auto page = make(work, *this);
		page->SetMinSize(wxSize(FromDIP(430), FromDIP(200)));
		page->Hide();
		pages.push_back(page);
		columns->Add(page, wxSizerFlags().Expand());
	}
	work->SetSizer(columns);

	auto all = new wxBoxSizer(wxVERTICAL);
	all->Add(header, wxSizerFlags().Expand());
	all->Add(MakeLine(this, false), wxSizerFlags().Expand());
	all->Add(work, wxSizerFlags(1).Expand());
	all->Add(start, wxSizerFlags(1).Expand());
	SetSizer(all);
	toast = new flat::Toast(this);
	toast->avoid = [this] { return tour ? tour->BubbleRect() : wxRect(); };
	work->Hide();

	BindConnection(model.AddChangeListener([this] { OnModel(); }));
	BindConnection(model.AddCurrentListener([this] {
		strip->Refresh();
		if (step >= 0) pages[step]->OnCurrent();
	}));
	BindConnection(c->project->AddAudioProviderListener([this](agi::AudioProvider *) { strip->ResetSound(); }));
	BindConnection(c->subsController->AddFileSaveListener([this] { UpdateHeader(); }));
	BindConnection(c->audioController->AddSilenceListener([this] {
		Say(_("No sound device was found, so you can't hear anything. Plug in headphones or speakers and play it again. Everything else works without them."), 8000);
	}));

	tick.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { OnTick(); });
	tick.Start(TICK_MS);
	settle.Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
		if (step <= 0) return;
		if (IsPlaying() || pages[step]->IsBusy()) settle.StartOnce(500);
		else Settle();
	});
	UpdateHeader();

	// Controls which are moved bring what was on top of them with them
	for (wxWindow *area : std::initializer_list<wxWindow *>{start, left, header})
		area->Bind(wxEVT_SIZE, [=](wxSizeEvent& evt) { evt.Skip(); area->CallAfter([=] { area->Refresh(); }); });
	for (wxWindow *page : pages)
		page->Bind(wxEVT_SIZE, [=](wxSizeEvent& evt) { evt.Skip(); page->CallAfter([=] { page->Refresh(); }); });

	// The window may have been in the other mode with everything open
	if (!model.Sentences().empty() || c->project->VideoProvider() || c->project->AudioProvider())
		AfterOpen(false);
}

SimpleView::~SimpleView() {
	tour.reset();
	toast->Destroy();
	tick.Stop();
	settle.Stop();
	c->videoController->SetFollowLine(true);
	c->videoDisplay = old_display;
	c->videoSlider = old_slider;
}

void SimpleView::MakeHeader() {
	header = MakeArea(this);
	auto bar = new wxBoxSizer(wxHORIZONTAL);
	int gap = FromDIP(4);

	struct Name final : flat::Control {
		std::function<void ()> on_click;
		Name(wxWindow *parent, std::function<void ()> on_click) : Control(parent), on_click(std::move(on_click)) {
			SetFont(GetFont().Scaled(1.2f).Bold());
			SetMinSize(DoGetBestSize());
			SetToolTip(_("Back to the start page"));
			SetCursor(wxCursor(wxCURSOR_HAND));
		}
		void Click(wxPoint) override { on_click(); }
		wxSize DoGetBestSize() const override { return wxSize(GetTextExtent("Aegisub FX").x + FromDIP(44), FromDIP(40)); }
		void Paint(wxDC& dc) override {
			auto const& p = theme::Get();
			auto rect = GetClientRect();
			int size = FromDIP(28);
			wxRect box(FromDIP(4), (rect.height - size) / 2, size, size);
			flat::Round(dc, box, FromDIP(8), p.accent);
			auto icon = flat::Tinted(GETBUNDLE(easy_magic, 18), FromDIP(18), p.accent_text);
			dc.DrawBitmap(icon, box.x + (size - icon.GetWidth()) / 2, box.y + (size - icon.GetHeight()) / 2, true);
			dc.SetTextForeground(hovered ? p.accent : p.text);
			dc.DrawLabel("Aegisub FX", wxRect(box.GetRight() + FromDIP(9), 0, rect.width, rect.height), wxALIGN_CENTER_VERTICAL);
		}
	};
	auto name = new Name(header, [this] { Go(-1); });
	steps = new flat::Steps(header, {_("Write the text"), _("Set the times"), _("Choose the look"), _("Finish")}, [this](int n) { Go(n); });

	auto add = [&](wxString const& label, wxBitmapBundle const& icon, wxString const& tip, std::function<void ()> work) {
		auto button = new flat::Button(header, label, flat::Button::GHOST, icon, tip);
		button->Bind(wxEVT_BUTTON, [=](wxCommandEvent&) { work(); });
		return button;
	};
	undo = add("", GETBUNDLE(undo_button, 18), _("Undo the last step (Ctrl+Z)"), [this] { Stop(); c->subsController->Undo(); });
	redo = add("", GETBUNDLE(redo_button, 18), _("Do it again (Ctrl+Y)"), [this] { Stop(); c->subsController->Redo(); });
	search = add(_("Search"), GETBUNDLE(easy_search, 18), _("Find a function, an effect or a sentence (Ctrl+F)"), [this] { Search(); });
	learn = add(_("Tutorial"), GETBUNDLE(easy_learn, 18), _("Make your first subtitles together with the program"), [this] { StartTour(); });
	professional = add(_("Professional mode"), GETBUNDLE(easy_pro, 18), _("All functions of Aegisub. You can come back at any time."), [this] { GoProfessional(); });
	more = add("", GETBUNDLE(easy_more, 18), _("Save, open and more"), [this] { ShowMore(); });

	bar->AddSpacer(FromDIP(12));
	bar->Add(name, wxSizerFlags().Center());
	bar->AddStretchSpacer();
	bar->Add(steps, wxSizerFlags().Center());
	bar->AddStretchSpacer();
	for (auto button : {undo, redo, search, learn, professional, more}) bar->Add(button, wxSizerFlags().Center().Border(wxLEFT, gap));
	bar->AddSpacer(FromDIP(10));
	auto rows = new wxBoxSizer(wxVERTICAL);
	rows->Add(bar, wxSizerFlags(1).Expand().Border(wxTOP | wxBOTTOM, FromDIP(7)));
	header->SetSizer(rows);
	header->SetMinSize(wxSize(-1, FromDIP(54)));
}

void SimpleView::MakeVideo() {
	left = MakeArea(work);
	auto stage = new wxPanel(left, -1, wxDefaultPosition, wxDefaultSize, wxCLIP_CHILDREN);
	stage->SetBackgroundColour(*wxBLACK);
	old_display->Unload();
	display = new VideoDisplay(nullptr, true, nullptr, stage, c);
	display->SetMinSize(wxSize(1, 1));
	display->on_mouse = [this](wxMouseEvent& evt) {
		if (evt.LeftDown()) {
			SetFocus();
			TogglePlay();
		}
	};
	auto stage_sizer = new wxBoxSizer(wxVERTICAL);
	stage_sizer->Add(display, wxSizerFlags(1).Expand());
	stage->SetSizer(stage_sizer);

	auto bar = new wxBoxSizer(wxHORIZONTAL);
	play = new flat::PlayButton(left, [this] { TogglePlay(); });
	time = new flat::Text(left, "0:00 / 0:00", flat::Text::DIM);
	time->SetMinSize(wxSize(time->GetTextExtent("00:00 / 00:00").x + FromDIP(12), time->GetMinSize().y));
	seek = new flat::SeekBar(left, [this](double pos) {
		if (auto video = this->c->project->VideoProvider()) this->c->videoController->JumpToFrame(static_cast<int>(pos * (video->GetFrameCount() - 1)));
	});
	hear = new flat::Button(left, _("Hear this sentence"), flat::Button::GHOST, GETBUNDLE(easy_rewind, 18), _("Play only the chosen sentence (Enter)"));
	hear->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { PlaySentence(model.Current()); });
	struct Speaker final : flat::Control {
		Speaker(wxWindow *parent) : Control(parent) { SetMinSize(DoGetBestSize()); }
		wxSize DoGetBestSize() const override { return FromDIP(wxSize(18, 18)); }
		void Paint(wxDC& dc) override { dc.DrawBitmap(flat::Tinted(GETBUNDLE(fx_volume, 18), FromDIP(18), theme::Get().dim), 0, 0, true); }
	};
	volume = new flat::SeekBar(left, [this](double pos) {
		OPT_SET("Audio/Volume")->SetInt(static_cast<int>(pos * 100));
		this->c->audioController->SetVolume(std::pow(pos * 2, 3));
	});
	volume->SetMinSize(FromDIP(wxSize(90, 24)));
	volume->SetPosition(OPT_GET("Audio/Volume")->GetInt() / 100.);
	volume->SetToolTip(_("Volume"));
	int gap = FromDIP(10);
	bar->Add(play, wxSizerFlags().Center().Border(wxLEFT, gap));
	bar->Add(time, wxSizerFlags().Center().Border(wxLEFT, gap));
	bar->Add(seek, wxSizerFlags(1).Center());
	bar->Add(hear, wxSizerFlags().Center().Border(wxLEFT, FromDIP(6)));
	bar->Add(new Speaker(left), wxSizerFlags().Center().Border(wxLEFT, gap));
	bar->Add(volume, wxSizerFlags().Center().Border(wxRIGHT, gap));

	strip_area = MakeArea(left);
	strip = new flat::TimeStrip(strip_area, c, model);
	strip->on_seek = [this](int ms) { Seek(ms); };
	strip->on_select = [this](int n) { model.SetCurrent(n); };
	strip->on_play = [this](int n) { PlaySentence(n); };
	strip->on_change = [this](std::vector<flat::TimeStrip::Move> moves) {
		CallAfter([=, this] {
			model.Change(_("change the time"), [&] {
				for (auto const& move : moves)
					if (move.n < static_cast<int>(model.Sentences().size())) model.SetTime(move.n, move.start, move.end);
			});
			Seek(moves.front().start);
		});
	};
	strip->on_menu = [this](int n, wxPoint pos) { ShowSentenceMenu(n, pos); };
	auto zoom = new wxBoxSizer(wxVERTICAL);
	auto closer = new flat::Button(strip_area, "", flat::Button::GHOST, GETBUNDLE(easy_plus, 16), _("Show it larger (Ctrl + mouse wheel)"));
	auto farther = new flat::Button(strip_area, "", flat::Button::GHOST, GETBUNDLE(easy_minus, 16), _("Show more of the song (Ctrl + mouse wheel)"));
	closer->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { strip->Zoom(1.5); });
	farther->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { strip->Zoom(1 / 1.5); });
	zoom->AddStretchSpacer();
	zoom->Add(closer);
	zoom->Add(farther, wxSizerFlags().Border(wxTOP, FromDIP(4)));
	zoom->AddStretchSpacer();
	auto strip_row = new wxBoxSizer(wxHORIZONTAL);
	strip_row->Add(strip, wxSizerFlags(1).Expand());
	strip_row->Add(zoom, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, FromDIP(6)));
	strip_area->SetSizer(strip_row);

	auto rows = new wxBoxSizer(wxVERTICAL);
	rows->Add(stage, wxSizerFlags(1).Expand());
	rows->Add(bar, wxSizerFlags().Expand().Border(wxTOP | wxBOTTOM, FromDIP(6)));
	rows->Add(strip_area, wxSizerFlags().Expand().Border(wxBOTTOM, FromDIP(6)));
	left->SetSizer(rows);
}

void SimpleView::UpdateHeader() {
	undo->Enable(!c->subsController->IsUndoStackEmpty());
	redo->Enable(!c->subsController->IsRedoStackEmpty());
	bool any = !model.Sentences().empty(), timed = any && !model.CountUntimed();
	steps->Show(step >= 0);
	steps->SetCurrent(step);
	steps->SetDone(0, any);
	steps->SetDone(1, timed);
	steps->SetDone(2, timed && model.HasEffects());
	hear->Enable(model.CurrentSentence() && model.CurrentSentence()->IsTimed());
	header->Layout();
}

void SimpleView::OnModel() {
	UpdateHeader();
	strip->Refresh();
	if (step < 0) return;
	pages[step]->OnChange();
	if (step > 0) settle.StartOnce(700);
}

void SimpleView::OnTick() {
	if (step < 0) return;
	int now = Now();
	bool playing = IsPlaying();
	play->SetPlaying(playing);
	if (auto video = c->project->VideoProvider()) {
		int length = c->videoController->TimeAtFrame(video->GetFrameCount() - 1);
		time->SetText(flat::ShowTime(now, false) + " / " + flat::ShowTime(length, false));
		seek->SetPosition(length ? static_cast<double>(now) / length : 0);
	}
	if (step > 0) strip->SetPosition(now, playing);
	hear->Enable(model.CurrentSentence() && model.CurrentSentence()->IsTimed());
	pages[step]->Tick();
	was_playing = playing;
}

void SimpleView::Say(wxString const& message, int ms) { toast->Say(message, ms); }

void SimpleView::PlaceToast() { if (toast->IsShown()) toast->Place(); }

void SimpleView::Go(int new_step) {
	if (new_step >= static_cast<int>(pages.size()) || (new_step == step && step >= 0)) return;
	if (new_step >= 0 && !c->project->VideoProvider() && !OpenBackground()) return;
	Stop();
	if (step >= 0) pages[step]->Leave();
	if (new_step > 0 && model.Sentences().empty()) {
		Say(_("Write the text first, one sentence per line."));
		if (step == 0) return;
		new_step = 0;
	}
	if (new_step >= 2) Settle();
	Freeze();
	step = new_step;
	for (size_t i = 0; i < pages.size(); ++i) pages[i]->Show(static_cast<int>(i) == step);
	strip_area->Show(step > 0);
	work->Show(step >= 0);
	start->Show(step < 0);
	if (step < 0) static_cast<WelcomePage *>(start)->Reload();
	UpdateHeader();
	Layout();
	left->Layout();
	work->Layout();
	Thaw();
	Refresh();
	SetFocus();
	if (step < 0) return;
	display->FitClientSizeToVideo();
	c->videoController->JumpToFrame(c->videoController->GetFrameN());
	pages[step]->OnChange();
	pages[step]->Enter();
}

// -------------------------------------------------------------- Playback

int SimpleView::Now() const { return c->videoController->GetPlayTime(); }
bool SimpleView::IsPlaying() const { return c->videoController->IsPlaying(); }
void SimpleView::Stop() { c->videoController->Stop(); }

void SimpleView::Seek(int ms) {
	Stop();
	c->videoController->JumpToTime(std::max(0, ms));
}

void SimpleView::Play(int from) {
	Stop();
	c->videoController->JumpToTime(std::max(0, from));
	c->videoController->Play();
}

void SimpleView::PlayRange(int from, int to) { c->videoController->PlayRange(std::max(0, from), to); }

void SimpleView::PlaySentence(int n) {
	if (n < 0 || n >= static_cast<int>(model.Sentences().size())) return;
	model.SetCurrent(n);
	auto const& s = model.Sentences()[n];
	if (!s.IsTimed()) return Say(_("This sentence doesn't have a time yet."));
	if (step != 1) Settle();
	strip->Reveal(s.start, s.end);
	// Effects can start a bit earlier and end later
	int more = step >= 2 ? 500 : 0;
	PlayRange(s.start - more, s.end + more);
}

void SimpleView::ShowSentence(int n) {
	if (n < 0 || n >= static_cast<int>(model.Sentences().size()) || !model.Sentences()[n].IsTimed()) return;
	auto const& s = model.Sentences()[n];
	// With an effect nothing may be there yet at the very beginning
	Seek(step >= 2 ? (s.start + s.end) / 2 : s.start);
	strip->Reveal(s.start, s.end);
}

void SimpleView::TogglePlay() {
	if (IsPlaying()) return Stop();
	if (step != 1) Settle();
	auto video = c->project->VideoProvider();
	if (video && c->videoController->GetFrameN() >= video->GetFrameCount() - 2) Seek(0);
	c->videoController->Play();
}

bool SimpleView::Settle() {
	settle.Stop();
	wxBusyCursor wait;
	bool ok = model.Settle(this);
	settle.Stop();
	if (!ok && !model.GetError().empty()) Say(_("This effect doesn't work with these sentences. Please choose another one."), 6000);
	return ok;
}

// ----------------------------------------------------------------- Files

bool SimpleView::MayClose() {
	Stop();
	Settle();
	return c->subsController->TryToClose(true) != wxCANCEL;
}

void SimpleView::CloseEverything() {
	c->project->CloseVideo();
	c->project->CloseAudio();
	c->project->CloseSubtitles();
}

bool SimpleView::IsBackground() const {
	return c->project->VideoProvider() && c->project->VideoName().string().compare(0, 7, "?dummy:") == 0;
}

bool SimpleView::OpenBackground(std::string const& pattern, agi::Color colour) {
	int length = model.GetEnd() + 5000;
	if (auto audio = c->project->AudioProvider())
		length = std::max<int>(length, audio->GetNumSampleFrames() * 1000 / std::max(1, audio->GetSampleRate()));
	else
		length = std::max(length, 180000);
	// Subtitles which were made for another size keep it
	int width = 1920, height = 1080;
	if (!model.Sentences().empty()) {
		int x = c->ass->GetScriptInfoAsInt("PlayResX"), y = c->ass->GetScriptInfoAsInt("PlayResY");
		if (x > 0 && y > 0) {
			double scale = std::min({1., 1920. / x, 1920. / y});
			if (std::max(x, y) < 1000) scale = 1280. / std::max(x, y);
			width = static_cast<int>(x * scale / 2) * 2;
			height = static_cast<int>(y * scale / 2) * 2;
		}
	}
	c->project->LoadVideo(DummyVideoProvider::MakeFilename("30", length * 30 / 1000, width, height, colour, pattern.empty() ? "g1A4B6E" : pattern));
	return c->project->VideoProvider();
}

void SimpleView::TrimBackground() {
	// With a song the song decides
	if (!IsBackground() || c->project->AudioProvider() || !model.GetEnd()) return;
	auto name = c->project->VideoName().string();
	auto from = name.find(':', 7), to = name.find(':', from + 1);
	if (to == name.npos) return;
	auto frames = std::to_string((model.GetEnd() + 2000) * 30 / 1000);
	if (name.substr(from + 1, to - from - 1) != frames) c->project->LoadVideo(name.replace(from + 1, to - from - 1, frames));
}

void SimpleView::FitToVideo() {
	auto provider = c->project->VideoProvider();
	if (!provider || IsBackground()) return;
	auto [width, height] = provider->GetDisplayResolution();
	if (model.Fit(width, height, this)) Say(_("The size and position of the text were adapted to the new video."));
}

void SimpleView::AfterOpen(bool was_empty) {
	if (!c->project->VideoProvider()) {
		if (!model.Sentences().empty() && !c->project->AudioProvider() && !was_empty)
			Say(_("The video of these subtitles wasn't found, so there is a plain background for now. Another one can be chosen in the menu at the top right."), 9000);
		if (!OpenBackground()) return;
	}
	model.Prepare();
	strip->ResetSound();
	int next = model.Sentences().empty() ? 0 : model.CountUntimed() ? 1 : 2;
	if (step == next) {
		display->FitClientSizeToVideo();
		pages[step]->OnChange();
		pages[step]->Enter();
	}
	else
		Go(next);
	if (model.IsComplicated()) {
		int answer = flat::Ask(this, GETBUNDLE(easy_pro, 24), _("These subtitles are a bit special"),
			_("They have a lot of different styles or signs at fixed places. Here you only see simple sentences, so the professional mode fits better for changing them. Nothing gets lost either way."),
			{_("Use the professional mode"), _("Stay here")});
		if (answer == 0) GoProfessional();
	}
}

void SimpleView::New() {
	if (!MayClose()) return;
	CloseEverything();
	Go(-1);
}

void SimpleView::OpenVideo(bool replace) {
	Stop();
	auto file = OpenFileSelector(c, _("Choose a video"), "Path/Last/Video", "", "", from_wx(_("Videos")) + "|" + Filter(VideoProviderFactory::GetFileExtensions()) + "|" + from_wx(_("All Files")) + " (*.*)|*.*", this);
	if (file.empty()) return;
	if (!replace && !model.Sentences().empty()) {
		if (!MayClose()) return;
		CloseEverything();
	}
	if (!replace) c->project->CloseAudio();
	c->project->LoadVideo(file);
	if (c->project->VideoName() != file) return;
	FitToVideo();
	AfterOpen(model.Sentences().empty());
}

void SimpleView::OpenMusic() {
	Stop();
	auto file = OpenFileSelector(c, _("Choose a song"), "Path/Last/Audio", "", "", from_wx(_("Songs")) + "|" + Filter(GetAudioProviderFileExtensions()) + "|" + from_wx(_("All Files")) + " (*.*)|*.*", this);
	if (!file.empty()) Open({file});
}

void SimpleView::OpenSubtitles() {
	Stop();
	auto file = OpenFileSelector(c, _("Open subtitles"), "Path/Last/Subtitles", "", "", from_wx(_("Subtitles and lyrics")) + "|*.ass;*.ssa;*.srt;*.lrc;*.vtt;*.txt;*.sub;*.ttxt|" + from_wx(_("All Files")) + " (*.*)|*.*", this);
	if (!file.empty()) Open({file});
}

void SimpleView::OpenLyrics() {
	Stop();
	auto file = OpenFileSelector(c, _("Choose a file with lyrics"), "Path/Last/Subtitles", "", "", from_wx(_("Lyrics")) + "|*.txt;*.lrc;*.srt;*.vtt|" + from_wx(_("All Files")) + " (*.*)|*.*", this);
	if (!file.empty()) ImportLyrics(file);
}

bool SimpleView::ImportLyrics(agi::fs::path const& file) {
	std::string text;
	try {
		std::ifstream in(file, std::ios::binary);
		std::stringstream all;
		all << in.rdbuf();
		text = all.str();
		auto charset = agi::charset::Detect(file);
		if (!charset.empty() && charset != "utf-8" && charset != "binary") text = agi::charset::IconvWrapper(charset.c_str(), "utf-8").Convert(text);
	}
	catch (agi::Exception const&) { }
	auto lyrics = ParseLyrics(text);
	if (lyrics.lines.empty()) {
		Say(_("There is no text in this file."));
		return false;
	}
	if (!model.Sentences().empty() && flat::Ask(this, GETBUNDLE(easy_import, 24), _("Replace the text?"), _("The sentences which are there now will be replaced by the ones of the file."), {_("Replace"), _("Cancel")}) != 0)
		return false;
	model.Import(lyrics);
	Say(lyrics.timed ? fmt_tl("%d sentences, and their times as well. They are ready for effects.", model.Sentences().size()) : fmt_tl("%d sentences were taken from the file.", model.Sentences().size()));
	return true;
}

void SimpleView::ChooseBackground() {
	wxMenu menu;
	static const std::pair<const char *, const char *> gradients[] = {
		{N_("Night blue"), "38 34 72 g1A4B6E"}, {N_("Sunset"), "92 48 96 gD9785F"}, {N_("Forest"), "18 58 56 g4E8C66"}, {N_("Cherry blossom"), "150 82 122 gE8B0B8"}, {N_("Black"), "0 0 0 g000000"}
	};
	menu.Append(1, _("Picture from my computer..."));
	menu.Append(2, _("Video from my computer..."));
	menu.AppendSeparator();
	for (size_t i = 0; i < std::size(gradients); ++i) menu.Append(10 + i, wxGetTranslation(gradients[i].first));
	int id = GetPopupMenuSelectionFromUser(menu);
	if (id == 2) return OpenVideo(true);
	if (id == 1) {
		auto file = OpenFileSelector(c, _("Choose a picture"), "Path/Last/Video", "", "", from_wx(_("Pictures")) + "|*.jpg;*.jpeg;*.png;*.bmp", this);
		if (!file.empty()) OpenBackground("i" + DummyVideoProvider::EncodePath(file.string()));
	}
	else if (id >= 10) {
		int r, g, b;
		char pattern[16];
		sscanf(gradients[id - 10].second, "%d %d %d %15s", &r, &g, &b, pattern);
		OpenBackground(pattern, agi::Color(r, g, b));
	}
	else
		return;
	AfterOpen(model.Sentences().empty());
}

void SimpleView::Open(std::vector<agi::fs::path> const& files) {
	std::map<Kind, agi::fs::path> found;
	for (auto const& file : files)
		if (agi::fs::FileExists(file)) found.emplace(GetKind(file), file);
	if (found.empty()) return;
	if (found.count(Kind::OTHER) && found.size() == 1) return Say(_("This kind of file can't be used here."));
	tour.reset();
	Stop();

	bool empty = model.Sentences().empty();
	if (auto it = found.find(Kind::SUBTITLES); it != found.end()) {
		if (!MayClose()) return;
		c->project->CloseVideo();
		c->project->CloseAudio();
		c->project->LoadSubtitles(it->second);
		if (model.Sentences().empty() && c->subsController->Filename() != it->second) return;
		if (!found.count(Kind::VIDEO) && !c->project->VideoProvider())
			// It may just have been moved together with the subtitles
			for (auto ext : {".mp4", ".mkv", ".mov", ".avi", ".flv", ".webm", ".wmv"}) {
				auto video = it->second;
				video.replace_extension(ext);
				if (!agi::fs::FileExists(video)) continue;
				c->project->LoadVideo(video);
				break;
			}
		empty = false;
	}
	else if (!empty && step >= 0 && (found.count(Kind::VIDEO) || found.count(Kind::SOUND))) {
		bool replaces = true;
		if (!IsBackground() || c->project->AudioProvider()) {
			int answer = flat::Ask(this, GETBUNDLE(easy_video, 24), _("What is the file for?"), _("You are already working on something."), {_("Use it for the sentences I have"), _("Start something new")});
			if (answer < 0) return;
			replaces = answer == 0;
		}
		if (!replaces) {
			if (!MayClose()) return;
			CloseEverything();
			empty = true;
		}
	}

	if (auto it = found.find(Kind::VIDEO); it != found.end()) {
		c->project->CloseAudio();
		c->project->LoadVideo(it->second);
		if (c->project->VideoName() == it->second) FitToVideo();
	}
	if (auto it = found.find(Kind::SOUND); it != found.end()) {
		c->project->LoadAudio(it->second);
		if (c->project->AudioName() != it->second) return;
		if (!found.count(Kind::VIDEO) && !found.count(Kind::SUBTITLES) && (!c->project->VideoProvider() || IsBackground() || empty)) {
			// The cover is often next to the song
			std::string pattern;
			for (auto ext : {".jpg", ".jpeg", ".png"}) {
				auto cover = it->second;
				cover.replace_extension(ext);
				if (pattern.empty() && agi::fs::FileExists(cover)) pattern = "i" + DummyVideoProvider::EncodePath(cover.string());
			}
			OpenBackground(pattern);
			if (empty) Say(_("The background can be changed in the menu at the top right."));
		}
	}
	if (auto it = found.find(Kind::PICTURE); it != found.end() && !found.count(Kind::VIDEO))
		OpenBackground("i" + DummyVideoProvider::EncodePath(it->second.string()));

	if (auto it = found.find(Kind::LYRICS); it != found.end()) {
		if (!c->project->VideoProvider()) OpenBackground();
		model.Prepare();
		// Lyrics of a song often have the same name as the song
		if (!ImportLyrics(it->second) && step >= 0) return;
	}
	if (found.size() == 1 && found.count(Kind::OTHER)) return;
	AfterOpen(empty);
}

void SimpleView::OpenUnfinished(agi::fs::path const& marker, agi::fs::path const& copy, agi::fs::path const& original) {
	if (!MayClose()) return;
	tour.reset();
	c->project->CloseVideo();
	c->project->CloseAudio();
	if (!c->project->LoadUnfinished(marker, copy, original)) return;
	AfterOpen(false);
	Say(_("Everything is back. Don't forget to save it."), 6000);
}

bool SimpleView::Save(bool other_name) {
	Stop();
	Settle();
	auto file = c->subsController->Filename();
	if (other_name || !c->subsController->CanSave() || file.parent_path().empty()) {
		auto name = file.parent_path().empty() ? IsBackground() ? c->project->AudioName().stem() : c->project->VideoName().stem() : file.stem();
		if (name.empty() || name == "practice") name = from_wx(_("My subtitles"));
		file = SaveFileSelector(c, _("Save subtitles"), "Path/Last/Subtitles", name.string() + ".ass", "ass", from_wx(_("Subtitles")) + " (*.ass)|*.ass", this);
		if (file.empty()) return false;
	}
	try {
		c->subsController->Save(file);
	}
	catch (agi::Exception const& e) {
		flat::Ask(this, GETBUNDLE(easy_warning, 24), _("The file could not be saved"), to_wx(e.GetMessage()), {_("OK")});
		return false;
	}
	Say(fmt_tl("Saved as %s", file.filename()));
	return true;
}

// ----------------------------------------------------------------- Menus

void SimpleView::ShowMore() {
	enum { NEW = 1, OPEN, SAVE, SAVE_AS, BACKGROUND, LYRICS, DARK, LIGHT, MANUAL, VERSIONS, RECENT = 100 };
	wxMenu menu;
	menu.Append(NEW, _("Start something new"));
	menu.Append(OPEN, _("Open...") + "\tCtrl+O");
	auto recent = new wxMenu;
	std::vector<agi::fs::path> files;
	for (auto const& file : *config::mru->Get("Subtitle")) {
		if (files.size() == 10) break;
		if (!agi::fs::FileExists(file)) continue;
		recent->Append(RECENT + files.size(), wxControl::EscapeMnemonics(file.filename().wstring()));
		files.push_back(file);
	}
	menu.AppendSubMenu(recent, _("Opened recently"))->Enable(!files.empty());
	menu.AppendSeparator();
	menu.Append(SAVE, _("Save") + "\tCtrl+S")->Enable(step >= 0);
	menu.Append(SAVE_AS, _("Save with another name..."))->Enable(step >= 0);
	menu.Append(VERSIONS, _("Earlier versions..."))->Enable(step >= 0);
	menu.AppendSeparator();
	menu.Append(BACKGROUND, _("Change the video or background..."))->Enable(step >= 0);
	menu.Append(LYRICS, _("Take lyrics from a file..."))->Enable(step >= 0);
	menu.AppendSeparator();
	auto colours = new wxMenu;
	auto now = OPT_GET("App/Theme")->GetString();
	if (theme::HasDark()) colours->AppendRadioItem(DARK, _("Dark"))->Check(now == "dark");
	colours->AppendRadioItem(LIGHT, _("Light"))->Check(now != "dark");
	menu.AppendSubMenu(colours, _("Colours of the program"));
	menu.Append(MANUAL, _("How to use it"));
	auto pos = more->GetPosition() + wxPoint(0, more->GetSize().y);
	int id = header->GetPopupMenuSelectionFromUser(menu, pos);
	switch (id) {
		case NEW: New(); break;
		case OPEN: OpenSubtitles(); break;
		case SAVE: Save(false); break;
		case SAVE_AS: Save(true); break;
		case BACKGROUND: ChooseBackground(); break;
		case LYRICS: Go(0); OpenLyrics(); break;
		case DARK: cmd::call("app/theme/dark", c); break;
		case LIGHT: cmd::call("app/theme/light", c); break;
		case MANUAL: ShowManual(); break;
		case VERSIONS: ShowVersions(); break;
		default: if (id >= RECENT) Open({files[id - RECENT]});
	}
}

void SimpleView::ShowSentenceMenu(int n, wxPoint pos) {
	model.SetCurrent(n);
	wxMenu menu;
	menu.Append(1, _("Hear this sentence"));
	menu.Append(2, _("Start at the red line"));
	menu.Append(3, _("End at the red line"));
	menu.AppendSeparator();
	menu.Append(4, _("Take its time away"));
	menu.Append(5, _("Delete this sentence"));
	int id = strip->GetPopupMenuSelectionFromUser(menu, pos);
	auto s = model.Sentences()[n];
	int now = Now();
	if (id == 1) PlaySentence(n);
	if (id == 2 && now < s.end) model.Change(_("change the time"), [&] { model.SetTime(n, now, s.end); });
	if (id == 3 && now > s.start) model.Change(_("change the time"), [&] { model.SetTime(n, s.start, now); });
	if (id == 4) model.Change(_("change the time"), [&] { model.SetTime(n, 0, 0); });
	if (id == 5) model.Change(_("delete sentence"), [&] { model.RemoveSentence(n); });
}

void SimpleView::ShowManual() { wxLaunchDefaultApplication(c->path->Decode("?data/使用说明.html").wstring()); }

void SimpleView::Do(int page, std::string const& what) {
	Go(page);
	if (step == page && !what.empty()) pages[page]->Do(what);
}

void SimpleView::Search() {
	// The last step of the tutorial points here
	if (tour && !tour->AtEnd()) return Say(_("The search comes at the end of the tutorial. To use it now, end the tutorial first."), 5000);
	tour.reset();
	Stop();
	ShowFinder(this, MakeFinderItems(*this));
}

void SimpleView::ShowVersions() {
	Stop();
	Settle();
	if (ShowHistory(c, this)) Say(_("This is the earlier version. Undo brings the other one back."), 6000);
}

void SimpleView::GoProfessional() {
	Stop();
	Settle();
	// This window is going to be deleted
	wxTheApp->CallAfter([] { OPT_SET("App/Simple")->SetBool(false); });
}

// -------------------------------------------------------------- Tutorial

void SimpleView::OpenPractice() {
	CloseEverything();
	auto song = c->path->Decode("?data/automation/fxstudio/practice.ogg"), picture = c->path->Decode("?data/automation/fxstudio/practice.jpg");
	if (agi::fs::FileExists(song)) c->project->LoadAudio(song);
	OpenBackground(agi::fs::FileExists(picture) ? "i" + DummyVideoProvider::EncodePath(picture.string()) : "");
	model.Prepare();
	Go(0);
}

void SimpleView::StartTour() {
	if (!MayClose()) return;
	tour.reset();
	OpenPractice();
	tour = std::make_unique<SimpleTour>(*this, [this] {
		CallAfter([this] {
			tour.reset();
			// What the tutorial kept quiet about can be said now
			if (step >= 0 && step < static_cast<int>(pages.size())) pages[step]->OnChange();
		});
	});
}

wxWindow *SimpleView::Find(std::string const& name) {
	if (name == "strip") return strip;
	if (name == "display") return display;
	if (name == "play") return play;
	if (name == "steps") return steps;
	if (name == "more") return more;
	if (name == "learn") return learn;
	if (name == "search") return search;
	if (step < 0) return nullptr;
	return name == "next" ? pages[step]->next : pages[step]->Find(name);
}

wxRect SimpleView::StepRect(int n) const { return steps->GetRect(n); }

// ------------------------------------------------------------------ Keys

bool SimpleView::OnKey(wxKeyEvent& evt) {
	int key = evt.GetKeyCode();
	if (evt.ControlDown() && !evt.AltDown()) {
		switch (key) {
			case 'S': if (step >= 0) Save(evt.ShiftDown()); return true;
			case 'O': OpenSubtitles(); return true;
			case 'N': New(); return true;
			case 'F': case 'P': Search(); return true;
			case 'Z': case 'Y': {
				// The text field has its own undo while typing
				if (step == 0 && pages[0]->OnKey(evt)) return true;
				Stop();
				if (key == 'Z' && !evt.ShiftDown()) c->subsController->Undo();
				else c->subsController->Redo();
				return true;
			}
		}
		return false;
	}
	if (step < 0) return false;
	if (pages[step]->OnKey(evt)) return true;
	// Everything else would get in the way of typing
	auto focus = wxWindow::FindFocus();
	if (focus && (dynamic_cast<wxTextEntry *>(focus) || focus->IsKindOf(wxCLASSINFO(wxTextCtrl)) || focus == pages[step]->Find("text"))) return false;
	switch (key) {
		case WXK_SPACE: TogglePlay(); return true;
		case WXK_RETURN: case WXK_NUMPAD_ENTER: PlaySentence(model.Current()); return true;
		case WXK_LEFT: Seek(Now() - (evt.ShiftDown() ? 100 : 2000)); return true;
		case WXK_RIGHT: Seek(Now() + (evt.ShiftDown() ? 100 : 2000)); return true;
		case WXK_UP: case WXK_DOWN: {
			int n = std::clamp<int>(model.Current() + (key == WXK_UP ? -1 : 1), 0, static_cast<int>(model.Sentences().size()) - 1);
			if (model.Sentences().empty()) return true;
			model.SetCurrent(n);
			if (model.Sentences()[n].IsTimed()) {
				Seek(model.Sentences()[n].start);
				strip->Reveal(model.Sentences()[n].start, model.Sentences()[n].end);
			}
			return true;
		}
	}
	return false;
}
