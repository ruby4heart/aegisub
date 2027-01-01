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
/// @file easy_colour.cpp
/// @see easy_colour.h

#include "easy_colour.h"

#include "fx_widgets.h"
#include "theme.h"

#include <algorithm>
#include <cmath>
#include <wx/dcclient.h>
#include <wx/dialog.h>
#include <wx/display.h>
#include <wx/image.h>
#include <wx/intl.h>
#include <wx/sizer.h>

namespace {
wxColour FromHSV(double hue, double saturation, double value) {
	auto rgb = wxImage::HSVtoRGB({hue, saturation, value});
	return wxColour(rgb.red, rgb.green, rgb.blue);
}

/// Good colours for text, light ones first
class Palette final : public flat::Control {
	static constexpr int columns = 10, rows = 6;
	wxColour current;
	int hover = -1;
	std::function<void (wxColour)> on_pick;

	static wxColour At(int n) {
		static const double hues[] = {0, .06, .125, .2, .38, .49, .58, .68, .78, .92};
		static const double tones[][2] = {{.18, 1}, {.42, 1}, {.72, 1}, {.9, .85}, {.85, .5}};
		int row = n / columns, column = n % columns;
		if (row == 0) return wxColour(*wxWHITE).ChangeLightness(100 - column * 100 / (columns - 1));
		return FromHSV(hues[column], tones[row - 1][0], tones[row - 1][1]);
	}
	wxSize Cell() const { return wxSize(GetClientSize().x / columns, GetClientSize().y / rows); }
	int Find(wxPoint pos) const {
		auto cell = Cell();
		int x = pos.x / std::max(1, cell.x), y = pos.y / std::max(1, cell.y);
		return x >= 0 && y >= 0 && x < columns && y < rows ? y * columns + x : -1;
	}

	void Paint(wxDC& dc) override {
		auto const& p = theme::Get();
		auto cell = Cell();
		for (int n = 0; n < columns * rows; ++n) {
			wxRect rect(n % columns * cell.x, n / columns * cell.y, cell.x, cell.y);
			auto colour = At(n);
			bool active = colour == current;
			if (active) flat::Round(dc, wxRect(rect).Deflate(FromDIP(1)), FromDIP(8), p.accent);
			rect.Deflate(FromDIP(active || (hovered && n == hover) ? 3 : 4));
			flat::Round(dc, rect, FromDIP(6), colour, active ? p.panel : hovered && n == hover ? p.accent : p.border);
		}
	}
	void Click(wxPoint pos) override {
		if (int n = Find(pos); n >= 0) on_pick(At(n));
	}

public:
	Palette(wxWindow *parent, std::function<void (wxColour)> on_pick) : Control(parent), on_pick(std::move(on_pick)) {
		SetMinSize(FromDIP(wxSize(columns * 36, rows * 32)));
		SetCursor(wxCursor(wxCURSOR_HAND));
		Bind(wxEVT_MOTION, [this](wxMouseEvent& evt) {
			int n = Find(evt.GetPosition());
			if (n != hover) hover = n, Refresh();
		});
	}
	void SetCurrent(wxColour const& colour) { current = colour; Refresh(); }
};

/// Bar with colours to choose from by moving a knob
class Bar final : public flat::Control {
	wxString label;
	double value = 0;
	std::function<wxColour (double)> colour;
	std::function<void (double)> on_change;

	wxRect Track() const {
		int left = FromDIP(52), height = FromDIP(14);
		return wxRect(left, (GetClientSize().y - height) / 2, std::max(1, GetClientSize().x - left - FromDIP(8)), height);
	}
	void Drag(int x) {
		auto track = Track();
		value = std::clamp(static_cast<double>(x - track.x) / track.width, 0., 1.);
		Refresh();
		on_change(value);
	}
	void Paint(wxDC& dc) override {
		auto const& p = theme::Get();
		auto track = Track();
		dc.SetTextForeground(p.text);
		dc.DrawText(label, FromDIP(4), (GetClientSize().y - dc.GetCharHeight()) / 2);
		for (int x = 0; x < track.width; ++x) {
			dc.SetPen(wxPen(colour(static_cast<double>(x) / track.width)));
			dc.DrawLine(track.x + x, track.y, track.x + x, track.y + track.height);
		}
		flat::Frame(dc, track, track.height / 2, p.border, Background());
		int size = FromDIP(20), x = track.x + static_cast<int>(value * track.width);
		flat::Round(dc, wxRect(x - size / 2, (GetClientSize().y - size) / 2, size, size), size / 2., *wxWHITE, p.dim);
		size -= 2 * FromDIP(3);
		flat::Round(dc, wxRect(x - size / 2, (GetClientSize().y - size) / 2, size, size), size / 2., colour(value));
	}

public:
	Bar(wxWindow *parent, wxString const& label, std::function<wxColour (double)> colour, std::function<void (double)> on_change)
	: Control(parent), label(label), colour(std::move(colour)), on_change(std::move(on_change))
	{
		SetMinSize(FromDIP(wxSize(360, 32)));
		SetCursor(wxCursor(wxCURSOR_HAND));
		Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& evt) { if (!HasCapture()) CaptureMouse(); Drag(evt.GetX()); });
		Bind(wxEVT_LEFT_UP, [this](wxMouseEvent&) { if (HasCapture()) ReleaseMouse(); });
		Bind(wxEVT_MOUSE_CAPTURE_LOST, [](wxMouseCaptureLostEvent&) { });
		Bind(wxEVT_MOTION, [this](wxMouseEvent& evt) { if (HasCapture()) Drag(evt.GetX()); });
	}
	void Set(double new_value) { value = new_value; Refresh(); }
	double Get() const { return value; }
};

/// White, the pure colour in the middle, black
wxColour Shade(double hue, double tone) {
	return tone < .5 ? FromHSV(hue, tone * 2, 1) : FromHSV(hue, 1, 2 - tone * 2);
}
}

bool PickEasyColour(wxWindow *anchor, agi::Color original, std::function<void (agi::Color)> callback) {
	wxDialog d(wxGetTopLevelParent(anchor), -1, _("Choose a colour"), wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX);
	theme::Apply(&d);

	Palette *palette;
	Bar *hue, *tone;
	auto use = [&](wxColour const& colour) {
		palette->SetCurrent(colour);
		callback(agi::Color(colour.Red(), colour.Green(), colour.Blue()));
	};
	auto show = [&](wxColour const& colour) {
		auto hsv = wxImage::RGBtoHSV({colour.Red(), colour.Green(), colour.Blue()});
		// Grey doesn't have a hue, so the knob stays where it is
		if (hsv.saturation > 0) hue->Set(hsv.hue);
		tone->Set(hsv.value > .995 ? hsv.saturation / 2 : hsv.saturation > 0 ? .5 + (1 - hsv.value) / 2 : 1 - hsv.value);
		tone->Refresh();
	};
	palette = new Palette(&d, [&](wxColour colour) { show(colour); use(colour); });
	hue = new Bar(&d, _("Hue"), [](double t) { return FromHSV(t, .85, 1); }, [&](double t) {
		// White and black look the same in every colour
		if (tone->Get() < .1 || tone->Get() > .95) tone->Set(.4);
		tone->Refresh();
		use(Shade(t, tone->Get()));
	});
	tone = new Bar(&d, _("Light or dark"), [&](double t) { return Shade(hue->Get(), t); }, [&](double t) { use(Shade(hue->Get(), t)); });

	wxColour first(original.r, original.g, original.b);
	show(first);
	palette->SetCurrent(first);

	auto buttons = new wxBoxSizer(wxHORIZONTAL);
	auto ok = new flat::Button(&d, _("Use this one"), flat::Button::PRIMARY), cancel = new flat::Button(&d, _("Cancel"));
	ok->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { d.EndModal(wxID_OK); });
	cancel->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { d.EndModal(wxID_CANCEL); });
	buttons->AddStretchSpacer();
	buttons->Add(cancel, wxSizerFlags());
	buttons->Add(ok, wxSizerFlags().Border(wxLEFT, d.FromDIP(8)));

	int pad = d.FromDIP(16);
	auto all = new wxBoxSizer(wxVERTICAL);
	all->AddSpacer(pad);
	all->Add(palette, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, pad));
	all->AddSpacer(d.FromDIP(10));
	all->Add(hue, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, pad));
	all->Add(tone, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, pad));
	all->Add(buttons, wxSizerFlags().Expand().Border(wxALL, pad));
	d.SetSizerAndFit(all);
	// Below the clicked thing, so that the subtitles can still be seen
	auto pos = anchor->GetScreenPosition() + wxPoint(0, anchor->GetSize().y + d.FromDIP(6));
	int screen = wxDisplay::GetFromWindow(anchor);
	auto area = wxDisplay(screen == wxNOT_FOUND ? 0 : screen).GetClientArea();
	pos.x = std::clamp(pos.x, area.x, std::max(area.x, area.GetRight() - d.GetSize().x));
	pos.y = std::clamp(pos.y, area.y, std::max(area.y, area.GetBottom() - d.GetSize().y));
	d.SetPosition(pos);
	d.Bind(wxEVT_CHAR_HOOK, [&](wxKeyEvent& evt) {
		if (evt.GetKeyCode() == WXK_ESCAPE) d.EndModal(wxID_CANCEL);
		else if (evt.GetKeyCode() == WXK_RETURN || evt.GetKeyCode() == WXK_NUMPAD_ENTER) d.EndModal(wxID_OK);
		else evt.Skip();
	});
	if (d.ShowModal() == wxID_OK) return true;
	callback(original);
	return false;
}
