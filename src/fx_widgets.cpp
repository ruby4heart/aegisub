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
#include "easy_colour.h"
#include "include/aegisub/toolbar.h"
#include "theme.h"
#include "video_frame.h"

#include <libaegisub/color.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <wx/scrolwin.h>
#include <tuple>
#include <wx/dcbuffer.h>
#include <wx/image.h>
#include <wx/menu.h>
#include <wx/numdlg.h>
#include <wx/sizer.h>
#include <wx/tooltip.h>
#include <wx/settings.h>
#include <wx/textdlg.h>

namespace flat {
namespace {
/// Picture which gets its opacity from a function of the distance to a shape.
/// The drawing functions of the system don't smooth everywhere, and lines
/// with them end up in another pixel depending on the version.
struct Canvas {
	wxImage image;
	Canvas(int width, int height) : image(width, height, true) {
		image.InitAlpha();
		std::fill_n(image.GetAlpha(), static_cast<size_t>(width) * height, 0);
	}

	void Set(int x, int y, wxColour const& colour, double opacity) {
		auto i = static_cast<size_t>(y) * image.GetWidth() + x;
		auto data = image.GetData() + 3 * i;
		data[0] = colour.Red();
		data[1] = colour.Green();
		data[2] = colour.Blue();
		image.GetAlpha()[i] = static_cast<unsigned char>(std::clamp(opacity, 0., 1.) * 255 + .5);
	}
};

wxBitmap const& RoundBitmap(int width, int height, double radius, wxColour const& fill, wxColour const& border) {
	using Key = std::tuple<int, int, int, wxUint32, wxUint32>;
	static std::map<Key, wxBitmap> cache;
	auto code = [](wxColour const& c) { return c.IsOk() ? c.GetRGBA() : 0; };
	Key key{width, height, static_cast<int>(radius * 64), code(fill), code(border)};
	if (auto it = cache.find(key); it != cache.end()) return it->second;
	if (cache.size() > 800) cache.clear();

	Canvas canvas(width, height);
	double cx = width / 2., cy = height / 2.;
	for (int y = 0; y < height; ++y)
		for (int x = 0; x < width; ++x) {
			double dx = std::fabs(x + .5 - cx) - cx + radius, dy = std::fabs(y + .5 - cy) - cy + radius;
			double distance = std::hypot(std::max(dx, 0.), std::max(dy, 0.)) + std::min(std::max(dx, dy), 0.) - radius;
			double outer = std::clamp(.5 - distance, 0., 1.), inner = border.IsOk() ? std::clamp(-.5 - distance, 0., 1.) : outer;
			if (outer <= 0) continue;
			if (!fill.IsOk())
				canvas.Set(x, y, border, outer - inner);
			else
				canvas.Set(x, y, border.IsOk() ? theme::Blend(border, fill, inner / outer) : fill, outer);
		}
	return cache[key] = wxBitmap(canvas.image);
}
}

void Round(wxDC& dc, wxRect const& rect, double radius, wxColour const& fill, wxColour const& border) {
	if (rect.width <= 0 || rect.height <= 0 || (!fill.IsOk() && !border.IsOk())) return;
	radius = std::min({radius, rect.width / 2., rect.height / 2.});
	int c = static_cast<int>(std::ceil(radius)) + 1, patch = 2 * c + 1;
	if (rect.width <= patch || rect.height <= patch) {
		dc.DrawBitmap(RoundBitmap(rect.width, rect.height, radius, fill, border), rect.x, rect.y, true);
		return;
	}

	wxBitmap const& corners = RoundBitmap(patch, patch, radius, fill, border);
	int x2 = rect.x + rect.width - c, y2 = rect.y + rect.height - c;
	for (auto [x, sx] : {std::pair{rect.x, 0}, {x2, c + 1}})
		for (auto [y, sy] : {std::pair{rect.y, 0}, {y2, c + 1}})
			dc.DrawBitmap(corners.GetSubBitmap(wxRect(sx, sy, c, c)), x, y, true);
	dc.SetPen(*wxTRANSPARENT_PEN);
	if (fill.IsOk()) {
		dc.SetBrush(wxBrush(fill));
		dc.DrawRectangle(rect.x + c, rect.y, rect.width - 2 * c, rect.height);
		dc.DrawRectangle(rect.x, rect.y + c, c, rect.height - 2 * c);
		dc.DrawRectangle(x2, rect.y + c, c, rect.height - 2 * c);
	}
	if (border.IsOk()) {
		dc.SetBrush(wxBrush(border));
		dc.DrawRectangle(rect.x + c, rect.y, rect.width - 2 * c, 1);
		dc.DrawRectangle(rect.x + c, rect.GetBottom(), rect.width - 2 * c, 1);
		dc.DrawRectangle(rect.x, rect.y + c, 1, rect.height - 2 * c);
		dc.DrawRectangle(rect.GetRight(), rect.y + c, 1, rect.height - 2 * c);
	}
}

void Frame(wxDC& dc, wxRect const& rect, int radius, wxColour const& border, wxColour const& outside) {
	Canvas canvas(2 * radius, 2 * radius);
	for (int y = 0; y < 2 * radius; ++y)
		for (int x = 0; x < 2 * radius; ++x) {
			// Distance from the outer edge, positive outside
			double distance = std::hypot(x + .5 - radius, y + .5 - radius) - radius;
			double out = std::clamp(distance + .5, 0., 1.), line = std::clamp(distance + 1.5, 0., 1.) - out;
			if (out + line > 0) canvas.Set(x, y, theme::Blend(border, outside, out / (out + line)), out + line);
		}
	dc.SetPen(*wxTRANSPARENT_PEN);
	dc.SetBrush(wxBrush(border));
	dc.DrawRectangle(rect.x + radius, rect.y, rect.width - 2 * radius, 1);
	dc.DrawRectangle(rect.x + radius, rect.GetBottom(), rect.width - 2 * radius, 1);
	dc.DrawRectangle(rect.x, rect.y + radius, 1, rect.height - 2 * radius);
	dc.DrawRectangle(rect.GetRight(), rect.y + radius, 1, rect.height - 2 * radius);
	for (int x : {0, 1})
		for (int y : {0, 1})
			dc.DrawBitmap(wxBitmap(canvas.image.GetSubImage(wxRect(x * radius, y * radius, radius, radius))),
				x ? rect.GetRight() + 1 - radius : rect.x, y ? rect.GetBottom() + 1 - radius : rect.y, true);
}

void Corners(wxDC& dc, wxRect const& rect, int radius, wxColour const& outside) {
	Canvas canvas(2 * radius, 2 * radius);
	for (int y = 0; y < 2 * radius; ++y)
		for (int x = 0; x < 2 * radius; ++x)
			canvas.Set(x, y, outside, std::hypot(x + .5 - radius, y + .5 - radius) - radius + .5);
	for (int x : {0, 1})
		for (int y : {0, 1})
			dc.DrawBitmap(wxBitmap(canvas.image.GetSubImage(wxRect(x * radius, y * radius, radius, radius))),
				x ? rect.GetRight() + 1 - radius : rect.x, y ? rect.GetBottom() + 1 - radius : rect.y, true);
}

void Lines(wxDC& dc, std::vector<wxRealPoint> const& points, double width, wxColour const& colour) {
	double left = 1e9, top = 1e9, right = -1e9, bottom = -1e9;
	for (auto const& p : points) {
		left = std::min(left, p.x), right = std::max(right, p.x);
		top = std::min(top, p.y), bottom = std::max(bottom, p.y);
	}
	int x0 = static_cast<int>(std::floor(left - width)), y0 = static_cast<int>(std::floor(top - width));
	Canvas canvas(static_cast<int>(std::ceil(right + width)) - x0 + 1, static_cast<int>(std::ceil(bottom + width)) - y0 + 1);
	for (int y = 0; y < canvas.image.GetHeight(); ++y)
		for (int x = 0; x < canvas.image.GetWidth(); ++x) {
			double px = x0 + x + .5, py = y0 + y + .5, distance = 1e9;
			for (size_t i = 1; i < points.size(); ++i) {
				double dx = points[i].x - points[i - 1].x, dy = points[i].y - points[i - 1].y, vx = px - points[i - 1].x, vy = py - points[i - 1].y;
				double t = std::clamp((vx * dx + vy * dy) / std::max(1e-9, dx * dx + dy * dy), 0., 1.);
				distance = std::min(distance, std::hypot(vx - t * dx, vy - t * dy));
			}
			canvas.Set(x, y, colour, width / 2 + .5 - distance);
		}
	dc.DrawBitmap(wxBitmap(canvas.image), x0, y0, true);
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

wxColour Control::Background() const { return theme::Behind(this); }

void Control::ChangeTip(wxString const& tip) {
	if (GetToolTipText() == tip) return;
	if (tip.empty())
		UnsetToolTip();
	else
		SetToolTip(tip);
}

wxBitmap Faded(wxBitmap const& bitmap, double opacity) {
	auto image = bitmap.ConvertToImage();
	if (!image.HasAlpha()) image.InitAlpha();
	auto alpha = image.GetAlpha(), data = image.GetData();
	for (int i = 0, n = image.GetWidth() * image.GetHeight(); i < n; ++i) {
		alpha[i] = static_cast<unsigned char>(alpha[i] * opacity);
		unsigned char grey = (data[i * 3] * 30 + data[i * 3 + 1] * 59 + data[i * 3 + 2] * 11) / 100;
		data[i * 3] = data[i * 3 + 1] = data[i * 3 + 2] = grey;
	}
	return wxBitmap(image);
}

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
	wxColour fill = look == PRIMARY ? p.primary : active ? p.accent_soft : look == GHOST ? wxColour() : p.raised;
	wxColour text = look == PRIMARY ? p.primary_text : active ? p.accent : p.text;
	wxColour border = look == NORMAL ? (active ? p.accent : p.border) : wxColour();
	if (!IsThisEnabled()) {
		if (look == PRIMARY) fill = p.raised;
		text = theme::Blend(p.dim, p.panel, .4);
	}
	else if (pressed && hovered)
		fill = look == PRIMARY ? theme::Blend(p.primary, p.window, .2) : p.accent_soft;
	else if (hovered)
		fill = look == PRIMARY ? theme::Blend(p.primary, p.primary_text, .12) : active ? fill : p.hover;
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
		wxColour fill = chip.active ? (multiple ? p.accent_soft : p.primary) : hot ? p.hover : p.raised;
		Round(dc, chip.rect, chip.rect.height / 2., fill, chip.active ? (multiple ? p.accent : p.primary) : p.border);
		dc.SetTextForeground(chip.active ? (multiple ? p.accent : p.primary_text) : p.text);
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
	// Values which can be negative grow from the middle
	int origin = minimum < 0 ? middle : track.x;
	Round(dc, wxRect(std::min(knob, origin), track.y, std::abs(knob - origin) + 1, track.height), FromDIP(2), p.accent);
	// The usual value
	int mark = FromDIP(8);
	Round(dc, wxRect(middle - 1, height / 2 - mark / 2, std::max(2, FromDIP(2)), mark), 1, theme::Blend(p.border, p.dim, .5));
	int r = FromDIP(hovered || pressed ? 7 : 6);
	Round(dc, wxRect(knob - r, height / 2 - r, 2 * r, 2 * r), r, value == normal ? p.text : p.accent, p.panel);

	auto number = wxString::Format("%g", value) + unit;
	dc.SetTextForeground(value == normal ? p.dim : p.accent);
	dc.DrawText(number, GetClientSize().x - dc.GetTextExtent(number).x, (height - dc.GetCharHeight()) / 2);
}

// ---------------------------------------------------------------- Swatch

Swatch::Swatch(wxWindow *parent, wxString const& label, std::string colour, std::function<void(std::string)> on_change, bool easy)
: Control(parent)
, easy(easy)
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
	agi::Color current(bgr & 255, bgr >> 8 & 255, bgr >> 16 & 255);
	if (easy) PickEasyColour(this, current, update);
	else GetColorFromUser(this, current, false, update);
}

// --------------------------------------------------------------- ToolBar

ToolBar::ToolBar(wxWindow *parent, bool vertical, int icon_size)
: Control(parent)
, vertical(vertical)
, icon_size(icon_size)
{
	Bind(wxEVT_SIZE, [this](wxSizeEvent& evt) { evt.Skip(); Arrange(); });
	Bind(wxEVT_MOTION, [this](wxMouseEvent& evt) {
		int now = Find(evt.GetPosition());
		if (now == hover) return;
		hover = now;
		ChangeTip(now >= 0 && now < static_cast<int>(tools.size()) ? tools[now].tip : now >= 0 ? wxString(_("More")) : wxString());
		Refresh(false);
	});
	Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent& evt) { evt.Skip(); hover = -1; });
	auto press = [this](wxMouseEvent& evt) { evt.Skip(); down = Find(evt.GetPosition()); };
	Bind(wxEVT_LEFT_DOWN, press);
	Bind(wxEVT_LEFT_DCLICK, press);
}

int ToolBar::Cell() const { return FromDIP((icon_size ? icon_size : toolbar::GetIconSize()) + (theme::IsModern() ? 10 : 8)); }

void ToolBar::AddTool(int id, wxString const& label, wxBitmapBundle const& icon, wxString const& tip, wxItemKind kind) {
	tools.push_back({id, label, "", tip, icon, kind, true, false, {}});
}

void ToolBar::AddSeparator() { tools.emplace_back(); }

void ToolBar::ClearTools() {
	tools.clear();
	on_tool = nullptr;
	hover = down = -1;
}

int ToolBar::Place(bool with_captions) {
	int cell = Cell(), pos = 0;
	for (auto& tool : tools) {
		if (tool.kind == wxITEM_SEPARATOR) {
			int size = FromDIP(theme::IsModern() ? 13 : 9);
			tool.rect = vertical ? wxRect(0, pos, cell, size) : wxRect(pos, 0, size, cell);
			pos += size;
			continue;
		}
		int size = cell;
		if (with_captions && !tool.caption.empty()) size += GetTextExtent(tool.caption).x + FromDIP(8);
		tool.rect = vertical ? wxRect(0, pos, cell, size) : wxRect(pos, 0, size, cell);
		pos += size;
	}
	return pos;
}

void ToolBar::Realize() {
	InvalidateBestSize();
	int length = Place(!vertical && !shrink);
	SetMinSize(vertical ? wxSize(Cell(), length) : wxSize(shrink ? 3 * Cell() : length, Cell()));
	Arrange();
}

void ToolBar::Arrange() {
	int space = vertical ? GetClientSize().y : GetClientSize().x;
	captions = !vertical && Place(true) <= space;
	int length = captions ? 0 : Place(false);
	visible = tools.size();
	more = wxRect();
	if (!vertical && length > space) {
		while (visible > 0 && tools[visible - 1].rect.GetRight() + Cell() > space) --visible;
		while (visible > 0 && tools[visible - 1].kind == wxITEM_SEPARATOR) --visible;
		more = wxRect(visible ? tools[visible - 1].rect.GetRight() + 1 : 0, 0, Cell(), Cell());
	}
	// Center in the other direction
	int offset = vertical ? (GetClientSize().x - Cell()) / 2 : (GetClientSize().y - Cell()) / 2;
	for (auto& tool : tools) vertical ? tool.rect.x += offset : tool.rect.y += offset;
	more.y += offset;
	Refresh(false);
}

wxSize ToolBar::DoGetBestSize() const {
	int length = 0;
	for (auto const& tool : tools) length += vertical ? tool.rect.height : tool.rect.width;
	return vertical ? wxSize(Cell(), length) : wxSize(length, Cell());
}

int ToolBar::Find(wxPoint pos) const {
	for (int i = 0; i < visible; ++i)
		if (tools[i].kind != wxITEM_SEPARATOR && tools[i].rect.Contains(pos)) return i;
	return more.width && more.Contains(pos) ? static_cast<int>(tools.size()) : -1;
}

void ToolBar::EnableTool(int id, bool enable) {
	for (auto& tool : tools)
		if (tool.kind != wxITEM_SEPARATOR && tool.id == id && tool.enabled != enable) {
			tool.enabled = enable;
			Refresh(false);
		}
}

void ToolBar::ToggleTool(int id, bool active) {
	for (auto& tool : tools)
		if (tool.kind != wxITEM_SEPARATOR && tool.id == id && tool.active != active) {
			tool.active = active;
			Refresh(false);
		}
}

void ToolBar::SetToolNormalBitmap(int id, wxBitmapBundle const& icon) {
	for (auto& tool : tools)
		if (tool.kind != wxITEM_SEPARATOR && tool.id == id) tool.icon = icon;
	Refresh(false);
}

void ToolBar::ShowMore() {
	wxMenu menu;
	for (size_t i = visible; i < tools.size(); ++i) {
		auto const& tool = tools[i];
		if (tool.kind == wxITEM_SEPARATOR) {
			if (menu.GetMenuItemCount()) menu.AppendSeparator();
			continue;
		}
		bool check = tool.active;
		auto item = new wxMenuItem(&menu, wxID_ANY, tool.label, "", check ? wxITEM_CHECK : wxITEM_NORMAL);
		if (!check) item->SetBitmap(tool.icon);
		menu.Append(item);
		item->Enable(tool.enabled);
		if (check) item->Check();
		menu.Bind(wxEVT_MENU, [this, id = tool.id](wxCommandEvent&) { CallAfter([this, id] { if (on_tool) on_tool(id); }); }, item->GetId());
	}
	PopupMenu(&menu, more.GetBottomLeft());
}

void ToolBar::Click(wxPoint pos) {
	int i = Find(pos);
	if (i < 0 || i != down) return;
	if (i == static_cast<int>(tools.size()))
		ShowMore();
	else if (tools[i].enabled && on_tool) {
		// Commands can replace the buttons
		auto call = on_tool;
		call(tools[i].id);
	}
}

void ToolBar::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	double radius = FromDIP(theme::IsModern() ? 6 : 2);
	wxColour behind = Background();
	auto cell = [&](wxRect const& rect, int index, bool active, bool enabled) {
		bool hot = hovered && hover == index && enabled;
		if (!active && !hot) return;
		wxRect inner = wxRect(rect).Deflate(FromDIP(1));
		wxColour fill = active ? p.accent_soft : pressed && down == index ? p.accent_soft : theme::IsModern() ? p.hover : theme::Blend(behind, p.accent, .15);
		if (!enabled) fill = theme::Blend(behind, fill, .5);
		Round(dc, inner, radius, fill, !theme::IsModern() ? theme::Blend(fill, p.accent, .6) : wxNullColour);
	};
	for (int i = 0; i < visible; ++i) {
		auto const& tool = tools[i];
		if (tool.kind == wxITEM_SEPARATOR) {
			dc.SetPen(wxPen(p.border));
			int gap = FromDIP(7);
			if (vertical)
				dc.DrawLine(tool.rect.x + gap, tool.rect.y + tool.rect.height / 2, tool.rect.GetRight() - gap + 1, tool.rect.y + tool.rect.height / 2);
			else
				dc.DrawLine(tool.rect.x + tool.rect.width / 2, tool.rect.y + gap, tool.rect.x + tool.rect.width / 2, tool.rect.GetBottom() - gap + 1);
			continue;
		}
		cell(tool.rect, i, tool.active, tool.enabled);
		auto bitmap = tool.icon.GetBitmapFor(this);
		if (!tool.enabled) bitmap = Faded(bitmap, theme::IsDark() ? .32 : .4);
		int size = Cell();
		dc.DrawBitmap(bitmap, tool.rect.x + (size - bitmap.GetWidth()) / 2, tool.rect.y + (tool.rect.height - bitmap.GetHeight()) / 2, true);
		if (captions && !tool.caption.empty()) {
			dc.SetTextForeground(!tool.enabled ? theme::Blend(behind, p.dim, .6) : p.text);
			dc.DrawText(tool.caption, tool.rect.x + size - FromDIP(1), tool.rect.y + (tool.rect.height - dc.GetCharHeight()) / 2);
		}
	}
	if (more.width) {
		cell(more, tools.size(), false, true);
		int r = FromDIP(3), x = more.x + more.width / 2, y = more.y + more.height / 2;
		for (int i = -1; i <= 1; ++i) Round(dc, wxRect(x + i * FromDIP(6) - r / 2, y - r / 2, r, r), r / 2., p.text);
	}
}

// -------------------------------------------------------------- Segments

Segments::Segments(wxWindow *parent, std::vector<wxString> labels, std::vector<wxString> tips, std::function<void(int)> on_change)
: Control(parent)
, labels(std::move(labels))
, tips(std::move(tips))
, on_change(std::move(on_change))
{
	SetMinSize(DoGetBestSize());
	SetCursor(wxCursor(wxCURSOR_HAND));
	Bind(wxEVT_MOTION, [this](wxMouseEvent& evt) {
		int now = Find(evt.GetPosition());
		if (now == hover) return;
		hover = now;
		if (now >= 0) ChangeTip(this->tips[now]);
		Refresh(false);
	});
}

wxSize Segments::DoGetBestSize() const {
	int w = 0;
	for (auto const& label : labels) w = std::max(w, GetTextExtent(label).x);
	return wxSize((w + FromDIP(24)) * labels.size() + FromDIP(4), FromDIP(28));
}

wxRect Segments::Rect(size_t i) const {
	int edge = FromDIP(2), w = GetClientSize().x - 2 * edge, n = labels.size();
	int left = w * static_cast<int>(i) / n, right = w * static_cast<int>(i + 1) / n;
	return wxRect(edge + left, edge, right - left, GetClientSize().y - 2 * edge);
}

int Segments::Find(wxPoint pos) const {
	for (size_t i = 0; i < labels.size(); ++i)
		if (Rect(i).Contains(pos)) return i;
	return -1;
}

void Segments::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	Round(dc, GetClientRect(), FromDIP(7), theme::IsDark() ? p.window : theme::Blend(p.panel, p.dim, .12), p.border);
	for (int i = 0; i < static_cast<int>(labels.size()); ++i) {
		auto rect = Rect(i);
		if (i == selection)
			Round(dc, rect, FromDIP(5), theme::IsDark() ? p.accent_soft : p.window, theme::IsDark() ? wxNullColour : p.border);
		dc.SetTextForeground(i == selection ? (theme::IsDark() ? p.text : p.accent) : hovered && hover == i ? p.text : p.dim);
		dc.DrawLabel(labels[i], rect, wxALIGN_CENTER);
	}
}

void Segments::Click(wxPoint pos) {
	int i = Find(pos);
	if (i < 0 || i == selection) return;
	SetSelection(i);
	on_change(i);
}

// ------------------------------------------------------------- ScrollBar

ScrollBar::ScrollBar(wxWindow *parent, std::function<void(int)> on_scroll)
: Control(parent)
, on_scroll(std::move(on_scroll))
{
	SetMinSize(DoGetBestSize());
	SetSize(DoGetBestSize());
	Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& evt) {
		evt.Skip();
		if (!IsThisEnabled()) return;
		auto thumb = Thumb();
		grab = thumb.Contains(thumb.x, evt.GetY()) ? evt.GetY() - thumb.y : thumb.height / 2;
		Drag(evt.GetY());
	});
	Bind(wxEVT_MOTION, [this](wxMouseEvent& evt) { if (pressed) Drag(evt.GetY()); });
}

wxSize ScrollBar::DoGetBestSize() const { return wxSize(FromDIP(13), FromDIP(40)); }

void ScrollBar::Follow(wxScrollHelper *helper) {
	helper->ShowScrollbars(wxSHOW_SB_NEVER, wxSHOW_SB_NEVER);
	SetBackgroundColour(helper->GetTargetWindow()->GetBackgroundColour());
	on_scroll = [=](int position) { helper->Scroll(0, position); };
	// There is no event which covers everything that changes the size or the position
	Bind(wxEVT_IDLE, [=, this](wxIdleEvent& evt) {
		evt.Skip();
		int unit, now;
		helper->GetScrollPixelsPerUnit(nullptr, &unit);
		helper->GetViewStart(nullptr, &now);
		if (unit <= 0) return;
		wxWindow *window = helper->GetTargetWindow();
		int client = window->GetClientSize().y, all = window->GetVirtualSize().y;
		int new_page = std::max(1, client / unit), new_range = all <= client ? new_page : (all + unit - 1) / unit;
		if (new_page != page || new_range != range || now != position) SetScrollbar(now, new_page, new_range);
	});
}

void ScrollBar::SetScrollbar(int new_position, int new_page, int new_range) {
	position = new_position;
	page = std::max(1, new_page);
	range = std::max(1, new_range);
	Refresh(false);
}

void ScrollBar::SetThumbPosition(int new_position) {
	if (position == new_position) return;
	position = new_position;
	Refresh(false);
}

wxRect ScrollBar::Thumb() const {
	int space = GetClientSize().y - 2 * FromDIP(3), steps = std::max(1, range - page);
	int height = std::clamp(static_cast<int>(static_cast<int64_t>(space) * page / range), std::min(space, FromDIP(28)), std::max(space, FromDIP(28)));
	int y = static_cast<int>(static_cast<int64_t>(space - height) * std::clamp(position, 0, steps) / steps);
	return wxRect(0, FromDIP(3) + y, GetClientSize().x, height);
}

void ScrollBar::Drag(int y) {
	int space = GetClientSize().y - 2 * FromDIP(3) - Thumb().height, steps = range - page;
	if (space <= 0 || steps <= 0) return;
	int now = std::clamp(static_cast<int>((static_cast<int64_t>(y - grab - FromDIP(3)) * steps + space / 2) / space), 0, steps);
	if (now == position) return;
	position = now;
	Refresh(false);
	on_scroll(now);
}

void ScrollBar::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	dc.SetPen(*wxTRANSPARENT_PEN);
	dc.SetBrush(wxBrush(UseBgCol() ? GetBackgroundColour() : p.window));
	dc.DrawRectangle(GetClientRect());
	if (!IsThisEnabled() || range <= page) return;
	auto thumb = Thumb();
	int width = FromDIP(hovered || pressed ? 8 : 5);
	thumb.x = (thumb.width - width) / 2;
	thumb.width = width;
	Round(dc, thumb, width / 2., theme::Blend(p.window, p.dim, pressed ? .9 : hovered ? .7 : .45));
}

// ----------------------------------------------------------------- Fader

Fader::Fader(wxWindow *parent, int value, int minimum, int maximum, wxBitmapBundle const& icon, wxString const& tip, std::function<void(int)> on_change)
: Control(parent)
, value(value), minimum(minimum), maximum(maximum)
, icon(icon)
, on_change(std::move(on_change))
{
	SetMinSize(DoGetBestSize());
	SetToolTip(tip);
	Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& evt) { evt.Skip(); if (IsThisEnabled()) Drag(evt.GetY()); });
	Bind(wxEVT_MOTION, [this](wxMouseEvent& evt) { if (pressed && IsThisEnabled()) Drag(evt.GetY()); });
	Bind(wxEVT_MOUSEWHEEL, [this](wxMouseEvent& evt) {
		if (!IsThisEnabled()) return;
		int old = this->value;
		SetValue(old + (evt.GetWheelRotation() > 0 ? 1 : -1) * std::max(1, (this->maximum - this->minimum) / 25));
		if (old != this->value) this->on_change(this->value);
	});
}

wxSize Fader::DoGetBestSize() const { return wxSize(FromDIP(24), FromDIP(60)); }

wxRect Fader::Track() const {
	int top = FromDIP(9), bottom = GetClientSize().y - FromDIP(icon.IsOk() ? 31 : 9);
	return wxRect(GetClientSize().x / 2 - FromDIP(2), top, FromDIP(4), std::max(1, bottom - top));
}

void Fader::SetValue(int new_value) {
	new_value = std::clamp(new_value, minimum, maximum);
	if (value == new_value) return;
	value = new_value;
	Refresh(false);
}

void Fader::Drag(int y) {
	auto track = Track();
	double t = std::clamp(1. - static_cast<double>(y - track.y) / track.height, 0., 1.);
	int old = value;
	SetValue(minimum + static_cast<int>(std::lround(t * (maximum - minimum))));
	if (old != value) on_change(value);
}

void Fader::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	auto track = Track();
	bool on = IsThisEnabled();
	int knob = track.y + track.height - track.height * (value - minimum) / std::max(1, maximum - minimum);
	Round(dc, track, FromDIP(2), p.border);
	wxColour colour = on ? p.accent : theme::Blend(p.panel, p.dim, .5);
	Round(dc, wxRect(track.x, knob, track.width, std::max(1, track.GetBottom() - knob + 1)), FromDIP(2), colour);
	int r = FromDIP(hovered && on ? 7 : 6), x = track.x + track.width / 2;
	Round(dc, wxRect(x - r, knob - r, 2 * r, 2 * r), r, on ? colour : theme::Blend(p.panel, p.dim, .6), p.panel);
	if (icon.IsOk()) {
		auto bitmap = icon.GetBitmapFor(this);
		if (!on) bitmap = Faded(bitmap, .4);
		dc.DrawBitmap(bitmap, (GetClientSize().x - bitmap.GetWidth()) / 2, GetClientSize().y - bitmap.GetHeight() - FromDIP(2), true);
	}
}

// ----------------------------------------------------------------- Field

Field::Field(wxWindow *parent, int padding)
: wxWindow(parent, -1, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE | wxTAB_TRAVERSAL | wxFULL_REPAINT_ON_RESIZE | wxCLIP_CHILDREN)
, padding(padding)
{
	SetBackgroundStyle(wxBG_STYLE_PAINT);
	Bind(wxEVT_PAINT, [this](wxPaintEvent&) {
		wxAutoBufferedPaintDC dc(this);
		auto const& p = theme::Get();
		dc.SetBackground(wxBrush(theme::Behind(this)));
		dc.Clear();
		bool focus = child && child->HasFocus();
		Round(dc, GetClientRect(), FromDIP(6), child ? child->GetBackgroundColour() : p.window, focus ? p.accent : p.border);
	});
}

void Field::SetChild(wxWindow *window) {
	child = window;
	auto sizer = new wxBoxSizer(wxVERTICAL);
	sizer->Add(window, 1, wxEXPAND | wxALL, FromDIP(padding));
	SetSizerAndFit(sizer);
	auto focus = [this](wxFocusEvent& evt) { evt.Skip(); Refresh(); };
	window->Bind(wxEVT_SET_FOCUS, focus);
	window->Bind(wxEVT_KILL_FOCUS, focus);
}

// -------------------------------------------------------------- Progress

Progress::Progress(wxWindow *parent, int range)
: Control(parent)
, range(range)
, timer(this)
{
	SetMinSize(FromDIP(wxSize(320, 6)));
	Bind(wxEVT_TIMER, [this](wxTimerEvent&) { phase = (phase + 2) % 130; Refresh(false); });
}

void Progress::SetValue(int new_value) {
	timer.Stop();
	phase = -1;
	value = std::clamp(new_value, 0, range);
	Refresh(false);
	Update();
}

void Progress::Pulse() {
	if (timer.IsRunning()) return;
	phase = 0;
	timer.Start(25);
}

void Progress::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	wxSize size = GetClientSize();
	int height = std::min(size.y, FromDIP(6)), y = (size.y - height) / 2;
	Round(dc, wxRect(0, y, size.x, height), height / 2., p.border);
	int left = 0, right = size.x * value / range;
	if (phase >= 0) left = std::max(0, size.x * (phase - 30) / 100), right = std::min(size.x, size.x * phase / 100);
	if (right > left) Round(dc, wxRect(left, y, std::max(height, right - left), height), height / 2., p.accent);
}

// ------------------------------------------------------------- ColourDot

ColourDot::ColourDot(wxWindow *parent, wxString const& mark, wxString const& tip, std::function<void()> on_click)
: Control(parent)
, mark(mark)
, colour(theme::Get().raised)
, on_click(std::move(on_click))
{
	SetMinSize(DoGetBestSize());
	SetToolTip(tip);
	SetCursor(wxCursor(wxCURSOR_HAND));
}

wxSize ColourDot::DoGetBestSize() const { return FromDIP(wxSize(28, 28)); }

void ColourDot::SetColour(wxColour const& new_colour) {
	if (colour == new_colour) return;
	colour = new_colour;
	Refresh(false);
}

void ColourDot::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	wxSize size = GetClientSize();
	if (hovered && IsThisEnabled()) Round(dc, GetClientRect(), FromDIP(6), p.hover);
	int r = FromDIP(9);
	wxColour fill = IsThisEnabled() ? colour : theme::Blend(Background(), colour, .35);
	Round(dc, wxRect(size.x / 2 - r, size.y / 2 - r, 2 * r, 2 * r), r, fill, theme::Blend(fill, p.text, .45));
	auto font = GetFont();
	font.SetPointSize(std::max(6, font.GetPointSize() - 1));
	dc.SetFont(font);
	bool bright = fill.Red() * 30 + fill.Green() * 59 + fill.Blue() * 11 > 14000;
	dc.SetTextForeground(bright ? wxColour(20, 22, 28) : wxColour(245, 246, 250));
	dc.DrawLabel(mark, GetClientRect(), wxALIGN_CENTER);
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
