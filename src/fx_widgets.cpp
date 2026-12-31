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
#include "fx_widgets.h"

#include "dialogs.h"
#include "theme.h"
#include "video_frame.h"

#include <libaegisub/color.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/image.h>
#include <wx/numdlg.h>
#include <wx/settings.h>
#include <wx/textdlg.h>

namespace flat {
void Round(wxDC& dc, wxRect const& rect, double radius, wxColour const& fill, wxColour const& border) {
	std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(dc));
	if (!gc) {
		theme::RoundRect(dc, rect, radius, fill, border.IsOk() ? border : fill, fill);
		return;
	}
	gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
	gc->SetBrush(fill.IsOk() ? wxBrush(fill) : *wxTRANSPARENT_BRUSH);
	if (border.IsOk()) {
		gc->SetPen(wxPen(border));
		gc->DrawRoundedRectangle(rect.x + .5, rect.y + .5, rect.width - 1, rect.height - 1, radius);
	}
	else {
		gc->SetPen(*wxTRANSPARENT_PEN);
		gc->DrawRoundedRectangle(rect.x, rect.y, rect.width, rect.height, radius);
	}
}

Control::Control(wxWindow *parent, wxSize const& size)
: wxWindow(parent, -1, wxDefaultPosition, size, wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE)
{
	SetBackgroundStyle(wxBG_STYLE_PAINT);
	SetFont(parent->GetFont());
	Bind(wxEVT_PAINT, [this](wxPaintEvent&) {
		wxAutoBufferedPaintDC dc(this);
		dc.SetBackground(wxBrush(Background()));
		dc.Clear();
		dc.SetFont(GetFont());
		Paint(dc);
	});
	Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) { hovered = true; Refresh(); });
	Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) { hovered = false; Refresh(); });
	auto down = [this](wxMouseEvent&) {
		pressed = true;
		Refresh();
		if (!HasCapture()) CaptureMouse();
	};
	Bind(wxEVT_LEFT_DOWN, down);
	Bind(wxEVT_LEFT_DCLICK, down);
	Bind(wxEVT_LEFT_UP, [this](wxMouseEvent& evt) {
		if (HasCapture()) ReleaseMouse();
		bool was = pressed;
		pressed = false;
		Refresh();
		if (was && GetClientRect().Contains(evt.GetPosition()) && IsThisEnabled()) Click(evt.GetPosition());
	});
	Bind(wxEVT_MOUSE_CAPTURE_LOST, [this](wxMouseCaptureLostEvent&) { pressed = false; Refresh(); });
}

wxColour Control::Background() const { return GetParent()->GetBackgroundColour(); }

bool Control::Enable(bool enable) {
	bool ret = wxWindow::Enable(enable);
	Refresh();
	return ret;
}

// ---------------------------------------------------------------- Button

Button::Button(wxWindow *parent, wxString const& label, Look look, wxBitmapBundle const& icon, wxString const& tip)
: Control(parent)
, look(look)
, icon(icon)
{
	wxWindow::SetLabel(label);
	if (!tip.empty()) SetToolTip(tip);
	SetCursor(wxCursor(wxCURSOR_HAND));
	SetMinSize(DoGetBestSize());
}

void Button::SetLabel(wxString const& label) {
	if (label == GetLabel()) return;
	wxWindow::SetLabel(label);
	InvalidateBestSize();
	SetMinSize(DoGetBestSize());
	Refresh();
}

wxSize Button::DoGetBestSize() const {
	int w = 0, h = 0;
	if (!GetLabel().empty()) GetTextExtent(GetLabel(), &w, &h);
	int icon_width = icon.IsOk() ? FromDIP(18) : 0;
	int padding = GetLabel().empty() ? FromDIP(7) : FromDIP(look == GHOST ? 8 : 13);
	return wxSize(w + icon_width + (icon_width && w ? FromDIP(6) : 0) + 2 * padding, FromDIP(30));
}

void Button::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	wxColour fill = look == PRIMARY ? p.accent : active ? p.accent_soft : look == GHOST ? wxColour() : p.raised;
	wxColour text = look == PRIMARY ? p.accent_text : active ? p.accent : p.text;
	wxColour border = look == NORMAL ? (active ? p.accent : p.border) : wxColour();
	if (!IsThisEnabled()) {
		if (look == PRIMARY) fill = p.raised;
		text = theme::Blend(p.dim, p.panel, .4);
	}
	else if (pressed && hovered)
		fill = look == PRIMARY ? theme::Blend(p.accent, p.window, .2) : p.accent_soft;
	else if (hovered)
		fill = look == PRIMARY ? theme::Blend(p.accent, p.text, .15) : active ? fill : p.hover;
	if (fill.IsOk()) Round(dc, GetClientRect(), FromDIP(6), fill, border);

	wxSize size = GetClientSize();
	int w = 0, h = 0;
	if (!GetLabel().empty()) dc.GetTextExtent(GetLabel(), &w, &h);
	int icon_size = icon.IsOk() ? FromDIP(18) : 0, gap = icon_size && w ? FromDIP(6) : 0;
	int x = std::max(FromDIP(4), (size.x - w - icon_size - gap) / 2);
	if (icon_size) {
		auto bitmap = icon.GetBitmap(wxSize(icon_size, icon_size));
		if (look == PRIMARY || !IsThisEnabled()) {
			auto image = bitmap.ConvertToImage();
			if (!image.HasAlpha()) image.InitAlpha();
			auto data = image.GetData();
			for (int i = 0; i < image.GetWidth() * image.GetHeight(); ++i) data[i * 3] = text.Red(), data[i * 3 + 1] = text.Green(), data[i * 3 + 2] = text.Blue();
			bitmap = wxBitmap(image);
		}
		dc.DrawBitmap(bitmap, x, (size.y - bitmap.GetHeight()) / 2, true);
		x += icon_size + gap;
	}
	dc.SetTextForeground(text);
	dc.DrawText(GetLabel(), x, (size.y - h) / 2);
}

void Button::Click(wxPoint) {
	wxCommandEvent evt(wxEVT_BUTTON, GetId());
	evt.SetEventObject(this);
	ProcessWindowEvent(evt);
}

// ----------------------------------------------------------------- Chips

Chips::Chips(wxWindow *parent, std::vector<wxString> labels, bool multiple, std::function<void()> on_change)
: Control(parent)
, multiple(multiple)
, on_change(std::move(on_change))
{
	for (auto& label : labels) chips.push_back({label, {}, !multiple && chips.empty()});
	SetCursor(wxCursor(wxCURSOR_HAND));
	SetMinSize(wxSize(FromDIP(80), Layout(10000)));
	Bind(wxEVT_SIZE, [this](wxSizeEvent& evt) {
		evt.Skip();
		int height = Layout(evt.GetSize().x);
		if (height != GetMinSize().y) {
			SetMinSize(wxSize(FromDIP(80), height));
			CallAfter([this] { GetParent()->Layout(); });
		}
		Refresh();
	});
	Bind(wxEVT_MOTION, [this](wxMouseEvent& evt) {
		int now = Find(evt.GetPosition());
		if (now != hover) { hover = now; Refresh(); }
	});
}

int Chips::Layout(int width) {
	int x = 0, y = 0, height = FromDIP(26), gap = FromDIP(6);
	for (auto& chip : chips) {
		int w = GetTextExtent(chip.label).x + FromDIP(22);
		if (x && x + w > width) x = 0, y += height + gap;
		chip.rect = wxRect(x, y, w, height);
		x += w + gap;
	}
	return y + height;
}

wxSize Chips::DoGetBestSize() const { return wxSize(FromDIP(200), FromDIP(26)); }

int Chips::Find(wxPoint pos) const {
	for (size_t i = 0; i < chips.size(); ++i)
		if (chips[i].rect.Contains(pos)) return i;
	return -1;
}

int Chips::GetSelection() const {
	for (size_t i = 0; i < chips.size(); ++i)
		if (chips[i].active) return i;
	return -1;
}

void Chips::SetSelection(size_t n) {
	for (size_t i = 0; i < chips.size(); ++i) chips[i].active = i == n;
	Refresh();
}

void Chips::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	for (size_t i = 0; i < chips.size(); ++i) {
		auto const& chip = chips[i];
		bool hot = hovered && hover == static_cast<int>(i);
		wxColour fill = chip.active ? (multiple ? p.accent_soft : p.accent) : hot ? p.hover : p.raised;
		Round(dc, chip.rect, chip.rect.height / 2., fill, chip.active ? p.accent : p.border);
		dc.SetTextForeground(chip.active ? (multiple ? p.accent : p.accent_text) : p.text);
		wxSize size = dc.GetTextExtent(chip.label);
		dc.DrawText(chip.label, chip.rect.x + (chip.rect.width - size.x) / 2, chip.rect.y + (chip.rect.height - size.y) / 2);
	}
}

void Chips::Click(wxPoint pos) {
	int i = Find(pos);
	if (i < 0) return;
	if (multiple)
		chips[i].active = !chips[i].active;
	else
		SetSelection(i);
	Refresh();
	on_change();
}

// ---------------------------------------------------------------- Slider

Slider::Slider(wxWindow *parent, wxString const& label, double value, double minimum, double maximum, double normal, double step, wxString const& unit, std::function<void(double)> on_change)
: Control(parent)
, label(label), unit(unit)
, value(value), minimum(minimum), maximum(maximum), normal(normal), step(step)
, on_change(std::move(on_change))
{
	SetMinSize(DoGetBestSize());
	SetToolTip(_("Drag to change, double-click to type a value, right-click to reset"));
	Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& evt) {
		evt.Skip();
		if (Track().Inflate(FromDIP(6), FromDIP(12)).Contains(evt.GetPosition())) Drag(evt.GetX());
	});
	Bind(wxEVT_MOTION, [this](wxMouseEvent& evt) { if (pressed) Drag(evt.GetX()); });
	Bind(wxEVT_RIGHT_UP, [this](wxMouseEvent&) { Set(this->normal); });
	Bind(wxEVT_LEFT_DCLICK, [this](wxMouseEvent&) {
		auto text = wxGetTextFromUser(this->label, _("Value"), wxString::Format("%g", this->value), this);
		double typed;
		if (text.ToCDouble(&typed)) Set(typed);
	});
}

wxSize Slider::DoGetBestSize() const { return wxSize(FromDIP(200), FromDIP(28)); }

wxRect Slider::Track() const {
	int left = FromDIP(96), right = GetClientSize().x - FromDIP(66);
	return wxRect(left, GetClientSize().y / 2 - FromDIP(2), std::max(1, right - left), FromDIP(4));
}

void Slider::Set(double new_value) {
	new_value = std::clamp(new_value, minimum, maximum);
	if (new_value == value) return;
	value = new_value;
	Refresh();
	on_change(value);
}

void Slider::Drag(int x) {
	auto track = Track();
	double t = std::clamp(static_cast<double>(x - track.x) / track.width, 0., 1.);
	double v = std::round((minimum + t * (maximum - minimum)) / step) * step;
	if (std::fabs(v - normal) < (maximum - minimum) * .012) v = normal;
	Set(v);
}

void Slider::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	int height = GetClientSize().y;
	auto track = Track();
	dc.SetTextForeground(p.text);
	auto shown = wxControl::Ellipsize(label, dc, wxELLIPSIZE_END, track.x - FromDIP(8));
	dc.DrawText(shown, 0, (height - dc.GetCharHeight()) / 2);

	double t = (value - minimum) / (maximum - minimum), n = (normal - minimum) / (maximum - minimum);
	int knob = track.x + static_cast<int>(t * track.width), middle = track.x + static_cast<int>(n * track.width);
	Round(dc, track, FromDIP(2), p.border);
	Round(dc, wxRect(std::min(knob, middle), track.y, std::abs(knob - middle) + 1, track.height), FromDIP(2), p.accent);
	int r = FromDIP(hovered || pressed ? 7 : 6);
	Round(dc, wxRect(knob - r, height / 2 - r, 2 * r, 2 * r), r, value == normal ? p.text : p.accent, p.panel);

	auto number = wxString::Format("%g", value) + unit;
	dc.SetTextForeground(value == normal ? p.dim : p.accent);
	dc.DrawText(number, GetClientSize().x - dc.GetTextExtent(number).x, (height - dc.GetCharHeight()) / 2);
}

// ---------------------------------------------------------------- Swatch

Swatch::Swatch(wxWindow *parent, wxString const& label, std::string colour, std::function<void(std::string)> on_change)
: Control(parent)
, label(label)
, colour(std::move(colour))
, on_change(std::move(on_change))
{
	SetMinSize(DoGetBestSize());
	SetCursor(wxCursor(wxCURSOR_HAND));
	SetToolTip(_("Click to change the colour"));
}

wxSize Swatch::DoGetBestSize() const { return wxSize(FromDIP(150), FromDIP(28)); }

void Swatch::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	long bgr = strtol(colour.c_str(), nullptr, 16);
	wxColour actual(bgr & 255, bgr >> 8 & 255, bgr >> 16 & 255);
	int height = GetClientSize().y, width = FromDIP(34);
	Round(dc, wxRect(0, FromDIP(4), width, height - FromDIP(8)), FromDIP(5), actual, hovered ? p.accent : p.border);
	dc.SetTextForeground(p.text);
	dc.DrawText(wxControl::Ellipsize(label, dc, wxELLIPSIZE_END, GetClientSize().x - width - FromDIP(8)), width + FromDIP(8), (height - dc.GetCharHeight()) / 2);
}

void Swatch::Click(wxPoint) {
	long bgr = strtol(colour.c_str(), nullptr, 16);
	auto update = [this](agi::Color c) {
		char buf[8];
		snprintf(buf, sizeof buf, "%02X%02X%02X", c.b, c.g, c.r);
		if (colour == buf) return;
		colour = buf;
		Refresh();
		on_change(colour);
	};
	GetColorFromUser(this, agi::Color(bgr & 255, bgr >> 8 & 255, bgr >> 16 & 255), false, update);
}

// ------------------------------------------------------------------ Film

Film::Film(wxWindow *parent, wxSize const& size)
: Control(parent, size)
, timer(this)
{
	SetMinSize(size);
	SetCursor(wxCursor(wxCURSOR_HAND));
	Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
		if (ready < 2 || !IsShownOnScreen()) return;
		current = (current + 1) % ready;
		Refresh(false);
	});
}

void Film::Restart() {
	if (playing && frames.size() > 1)
		timer.Start(std::clamp(static_cast<int>(duration * 1000 / frames.size()), 20, 1000));
	else
		timer.Stop();
}

void Film::Reset(int count, double new_start, double new_duration) {
	frames.assign(count, wxNullBitmap);
	ready = current = 0;
	start = new_start;
	duration = new_duration;
	stale = false;
	Restart();
	Refresh(false);
}

void Film::SetFrame(int index, std::shared_ptr<VideoFrame> const& frame) {
	if (index < 0 || index >= static_cast<int>(frames.size())) return;
	frames[index] = wxBitmap(GetImage(*frame));
	// They arrive in the right order
	ready = index + 1;
	if (ready == 1 || !playing) Refresh(false);
}

void Film::SetText(wxString const& new_text) { text = new_text; Refresh(false); }
void Film::SetSelected(bool now) { selected = now; Refresh(false); }

void Film::SetPlaying(bool play) {
	playing = play;
	Restart();
	Refresh(false);
}

double Film::GetTime() const { return start + (frames.empty() ? 0 : duration * (current + .5) / frames.size()); }

void Film::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	wxSize size = GetClientSize();
	if (current < ready && frames[current].IsOk()) {
		auto const& bitmap = frames[current];
		if (bitmap.GetSize() == size)
			dc.DrawBitmap(bitmap, 0, 0);
		else {
			wxMemoryDC source(const_cast<wxBitmap&>(bitmap));
			dc.StretchBlit(0, 0, size.x, size.y, &source, 0, 0, bitmap.GetWidth(), bitmap.GetHeight());
		}
	}
	else {
		dc.SetPen(*wxTRANSPARENT_PEN);
		dc.SetBrush(wxBrush(p.window));
		dc.DrawRectangle(size);
	}
	if (!frames.empty()) {
		// Loaded part and position
		int h = FromDIP(3), y = size.y - h;
		dc.SetPen(*wxTRANSPARENT_PEN);
		dc.SetBrush(wxBrush(theme::Blend(p.window, p.dim, .5)));
		dc.DrawRectangle(0, y, size.x * ready / static_cast<int>(frames.size()), h);
		dc.SetBrush(wxBrush(p.accent));
		dc.DrawRectangle(0, y, size.x * (current + 1) / static_cast<int>(frames.size()), h);
	}
	if (!text.empty()) {
		dc.SetTextForeground(p.dim);
		wxRect rect(FromDIP(12), 0, size.x - FromDIP(24), size.y);
		if (ready) {
			wxSize extent = dc.GetMultiLineTextExtent(text);
			Round(dc, wxRect(FromDIP(8), FromDIP(8), extent.x + FromDIP(14), extent.y + FromDIP(8)), FromDIP(5), p.panel);
			dc.SetTextForeground(p.text);
			dc.DrawText(text, FromDIP(15), FromDIP(12));
		}
		else
			dc.DrawLabel(text, rect, wxALIGN_CENTER);
	}
	if (selected || (hovered && on_click)) {
		dc.SetBrush(*wxTRANSPARENT_BRUSH);
		dc.SetPen(wxPen(selected ? p.accent : p.dim, FromDIP(selected ? 3 : 1)));
		dc.DrawRectangle(size);
	}
}

void Film::Click(wxPoint) {
	if (on_click)
		on_click();
	else
		SetPlaying(!playing);
}
}
