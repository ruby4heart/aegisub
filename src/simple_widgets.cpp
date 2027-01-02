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
/// @file simple_widgets.cpp
/// @see simple_widgets.h

#include "simple_widgets.h"

#include "ass_dialogue.h"
#include "async_video_provider.h"
#include "compat.h"
#include "include/aegisub/context.h"
#include "libresrc/libresrc.h"
#include "project.h"
#include "simple_model.h"
#include "theme.h"

#include <libaegisub/audio/provider.h>

#include <algorithm>
#include <cmath>
#include <wx/dcbuffer.h>
#include <wx/dcclient.h>
#include <wx/dcmemory.h>
#include <wx/display.h>
#include <wx/menu.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#ifdef _WIN32
#include <wx/msw/private.h>
#endif

namespace flat {
std::vector<wxString> WrapText(wxDC& dc, wxString const& text, int width, size_t most) {
	std::vector<wxString> ret;
	for (size_t start = 0; start <= text.size();) {
		size_t end = text.find('\n', start);
		if (end == text.npos) end = text.size();
		wxString rest = text.substr(start, end - start);
		start = end + 1;
		do {
			wxArrayInt widths;
			dc.GetPartialTextExtents(rest, widths);
			size_t fit = 0;
			while (fit < rest.size() && widths[fit] <= width) ++fit;
			if (fit < rest.size()) {
				// Not inside of a word, and no row starts with punctuation
				size_t cut = std::max<size_t>(1, fit);
				auto breaks = [&](size_t at) {
					wxUniChar a = rest[at - 1], b = rest[at];
					static const wxString closing = wxString::FromUTF8("，。！？、；：”’）》」』…,.!?;:)");
					if (closing.find(b) != wxString::npos) return false;
					return a == ' ' || b == ' ' || a >= 0x2E80 || b >= 0x2E80;
				};
				while (cut > 1 && !breaks(cut)) --cut;
				if (cut <= 1) cut = std::max<size_t>(1, fit);
				ret.push_back(rest.substr(0, cut).Trim());
				rest = rest.substr(cut).Trim(false);
			}
			else {
				ret.push_back(rest);
				rest.clear();
			}
			if (ret.size() == most && (!rest.empty() || start <= text.size())) {
				if (!rest.empty()) ret.back() = wxControl::Ellipsize(ret.back() + rest, dc, wxELLIPSIZE_END, width);
				return ret;
			}
		} while (!rest.empty());
	}
	return ret;
}

wxBitmap Tinted(wxBitmapBundle const& icon, int size, wxColour const& colour) {
	auto image = icon.GetBitmap(wxSize(size, size)).ConvertToImage();
	if (!image.HasAlpha()) image.InitAlpha();
	auto data = image.GetData();
	for (int i = 0, n = image.GetWidth() * image.GetHeight(); i < n; ++i)
		data[i * 3] = colour.Red(), data[i * 3 + 1] = colour.Green(), data[i * 3 + 2] = colour.Blue();
	return wxBitmap(image);
}

wxString ShowDay(wxDateTime const& time) {
	auto today = wxDateTime::Today();
	if (time >= today) return _("Today");
	if (time >= today - wxDateSpan::Day()) return _("Yesterday");
	return time.FormatDate();
}

wxString ShowTime(int ms, bool tenths) {
	ms = std::max(0, tenths ? ms + 50 : ms);
	int seconds = ms / 1000;
	wxString ret = seconds >= 3600 ? wxString::Format("%d:%02d:%02d", seconds / 3600, seconds / 60 % 60, seconds % 60) : wxString::Format("%d:%02d", seconds / 60, seconds % 60);
	return tenths ? ret + wxString::Format(".%d", ms / 100 % 10) : ret;
}

namespace {
void Centred(wxDC& dc, wxString const& text, wxRect const& rect, int flags = wxALIGN_CENTER) {
	dc.DrawLabel(wxControl::Ellipsize(text, dc, wxELLIPSIZE_END, rect.width), rect, flags);
}

/// Colour for the fill of something which can be clicked
wxColour Fill(theme::Palette const& p, bool hovered, bool pressed, wxColour const& normal) {
	return pressed && hovered ? p.accent_soft : hovered ? p.hover : normal;
}
}

// ------------------------------------------------------------------ Text

Text::Text(wxWindow *parent, wxString const& text, Kind kind)
: Control(parent)
, text(text)
, kind(kind)
{
	if (kind == TITLE) SetFont(GetFont().Scaled(1.45f).Bold());
	if (kind == BIG) SetFont(GetFont().Scaled(1.15f));
	SetMinSize(DoGetBestSize());
	Bind(wxEVT_SIZE, [this](wxSizeEvent& evt) {
		evt.Skip();
		Fit(evt.GetSize().x);
	});
}

void Text::Fit(int width) {
	if (width < FromDIP(20) || kind == LABEL) return;
	wxClientDC dc(this);
	dc.SetFont(GetFont());
	int rows = WrapText(dc, text, width).size();
	int height = rows * (dc.GetCharHeight() + FromDIP(kind == TITLE ? 2 : 4));
	if (height == GetMinSize().y) return;
	SetMinSize(wxSize(FromDIP(20), height));
	CallAfter([this] { if (GetParent()) GetParent()->Layout(); });
}

void Text::SetText(wxString const& new_text) {
	if (text == new_text) return;
	text = new_text;
	Fit(GetClientSize().x);
	Refresh();
}

wxSize Text::DoGetBestSize() const {
	int width = FromDIP(20);
	if (kind == LABEL) width = GetTextExtent(text).x + FromDIP(1);
	return wxSize(width, GetCharHeight() + FromDIP(4));
}

void Text::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	dc.SetTextForeground(colour.IsOk() ? colour : kind == DIM || kind == LABEL ? p.dim : p.text);
	int y = FromDIP(kind == TITLE ? 1 : 2), height = dc.GetCharHeight() + FromDIP(kind == TITLE ? 2 : 4);
	for (auto const& row : WrapText(dc, text, GetClientSize().x)) {
		dc.DrawText(row, 0, y);
		y += height;
	}
}

// ------------------------------------------------------------------ Card

Card::Card(wxWindow *parent, wxBitmapBundle const& icon, wxString const& title, wxString const& text, bool wide, std::function<void ()> on_click)
: Control(parent)
, icon(icon), title(title), text(text), wide(wide)
, on_click(std::move(on_click))
{
	SetCursor(wxCursor(wxCURSOR_HAND));
	SetMinSize(DoGetBestSize());
}

void Card::SetText(wxString const& new_title, wxString const& new_text) {
	title = new_title;
	text = new_text;
	Refresh();
}

void SetDialogSize(wxTopLevelWindow *dialog, wxSize wanted, wxSize least) {
	int n = wxDisplay::GetFromWindow(dialog->GetParent() ? dialog->GetParent() : dialog);
	auto frame = dialog->GetSize() - dialog->GetClientSize();
	wxSize most = wxDisplay(n == wxNOT_FOUND ? 0u : static_cast<unsigned>(n)).GetClientArea().GetSize() - frame;
	wanted = dialog->FromDIP(wanted);
	least = dialog->FromDIP(least);
	wanted.DecTo(most);
	least.DecTo(most);
	dialog->SetMinClientSize(least);
	dialog->SetClientSize(wanted);
	dialog->Layout();
}

Notice::Notice(wxWindow *parent, wxBitmapBundle const& icon, wxString const& action, std::function<void ()> on_click)
: Control(parent)
, icon(icon), action(action)
, on_click(std::move(on_click))
{
	SetCursor(wxCursor(wxCURSOR_HAND));
	SetMinSize(FromDIP(wxSize(200, 46)));
}

void Notice::SetText(wxString const& new_text, wxString const& new_action, bool new_warn) {
	if (text == new_text && action == new_action && warn == new_warn) return;
	text = new_text;
	action = new_action;
	warn = new_warn;
	SetToolTip(text);
	Refresh();
}

void Notice::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	wxRect rect = GetClientRect();
	auto colour = warn ? p.warn : p.dim;
	Round(dc, rect, FromDIP(10), theme::Blend(p.panel, colour, hovered ? .17 : .11), theme::Blend(p.panel, colour, hovered ? .55 : .35));
	int pad = FromDIP(12), x = pad;
	auto bitmap = Tinted(icon, FromDIP(20), colour);
	dc.DrawBitmap(bitmap, x, (rect.height - bitmap.GetHeight()) / 2, true);
	x += FromDIP(20) + FromDIP(10);

	dc.SetFont(GetFont().Bold());
	auto size = dc.GetTextExtent(action);
	wxRect button(rect.width - size.x - FromDIP(34), FromDIP(8), size.x + FromDIP(26), rect.height - FromDIP(16));
	Round(dc, button, FromDIP(8), Fill(p, hovered, pressed, p.raised), p.border);
	dc.SetTextForeground(p.text);
	dc.DrawText(action, button.x + (button.width - size.x) / 2, button.y + (button.height - size.y) / 2);

	dc.SetFont(GetFont());
	int width = button.x - x - FromDIP(10);
	auto rows = WrapText(dc, text, width, 2);
	int height = dc.GetCharHeight(), y = (rect.height - height * static_cast<int>(rows.size())) / 2;
	for (auto const& row : rows) {
		dc.DrawText(row, x, y);
		y += height;
	}
}

wxSize Card::DoGetBestSize() const { return FromDIP(wide ? wxSize(220, 72) : wxSize(200, 168)); }

void Card::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	wxRect rect = GetClientRect();
	wxColour fill = strong ? (hovered ? theme::Blend(p.primary, p.primary_text, .12) : p.primary) : Fill(p, hovered, pressed, p.raised);
	wxColour title_colour = strong ? p.primary_text : p.text, text_colour = strong ? theme::Blend(p.primary, p.primary_text, .8) : p.dim;
	Round(dc, rect, FromDIP(12), fill, strong ? p.primary : hovered ? p.accent : p.border);

	int size = FromDIP(wide ? 40 : 52), icon_size = FromDIP(wide ? 22 : 28), pad = FromDIP(wide ? 16 : 20);
	wxRect disc(pad, wide ? (rect.height - size) / 2 : pad, size, size);
	Round(dc, disc, size / 2., strong ? theme::Blend(p.primary, p.primary_text, .18) : p.accent_soft);
	auto bitmap = Tinted(icon, icon_size, strong ? p.primary_text : p.accent);
	dc.DrawBitmap(bitmap, disc.x + (size - bitmap.GetWidth()) / 2, disc.y + (size - bitmap.GetHeight()) / 2, true);

	int x = wide ? disc.GetRight() + FromDIP(14) : pad, width = rect.width - x - pad;
	dc.SetFont(GetFont().Scaled(wide ? 1.1f : 1.25f).Bold());
	int title_height = dc.GetCharHeight();
	dc.SetFont(GetFont());
	auto rows = WrapText(dc, text, width, wide ? 2 : 3);
	// Two rows need to be closer to each other, as some fonts are tall
	bool tight = wide && rows.size() > 1;
	int row_height = dc.GetCharHeight() + FromDIP(tight ? 0 : 3), gap = FromDIP(tight ? 1 : wide ? 4 : 7);
	int y = wide ? (rect.height - title_height - gap - row_height * static_cast<int>(rows.size())) / 2 : disc.GetBottom() + FromDIP(14);
	dc.SetFont(GetFont().Scaled(wide ? 1.1f : 1.25f).Bold());
	dc.SetTextForeground(title_colour);
	dc.DrawText(wxControl::Ellipsize(title, dc, wxELLIPSIZE_END, width), x, y);
	y += title_height + gap;
	dc.SetFont(GetFont());
	dc.SetTextForeground(text_colour);
	for (auto const& row : rows) {
		dc.DrawText(row, x, y);
		y += row_height;
	}
}

// ----------------------------------------------------------------- Steps

Steps::Steps(wxWindow *parent, std::vector<wxString> labels, std::function<void (int)> on_step)
: Control(parent)
, labels(std::move(labels))
, on_step(std::move(on_step))
{
	done.resize(this->labels.size());
	SetMinSize(DoGetBestSize());
	Bind(wxEVT_MOTION, [this](wxMouseEvent& evt) {
		int now = Find(evt.GetPosition());
		if (now == hover) return;
		hover = now;
		SetCursor(now >= 0 ? wxCursor(wxCURSOR_HAND) : wxNullCursor);
		Refresh();
	});
}

void Steps::SetDone(int step, bool is_done) {
	if (done[step] == is_done) return;
	done[step] = is_done;
	Refresh();
}

wxRect Steps::GetRect(int step) const {
	int x = 0;
	for (int i = 0;; ++i) {
		int width = GetTextExtent(labels[i]).x + FromDIP(24 + 8 + 22);
		if (i == step) return wxRect(x, (GetClientSize().y - FromDIP(36)) / 2, width, FromDIP(36));
		x += width + FromDIP(26);
	}
}

wxSize Steps::DoGetBestSize() const {
	int width = 0;
	for (auto const& label : labels) width += GetTextExtent(label).x + FromDIP(24 + 8 + 22 + 26);
	return wxSize(width - FromDIP(26), FromDIP(40));
}

int Steps::Find(wxPoint pos) const {
	for (size_t i = 0; i < labels.size(); ++i)
		if (GetRect(i).Contains(pos)) return i;
	return -1;
}

void Steps::Click(wxPoint pos) {
	int i = Find(pos);
	if (i >= 0) on_step(i);
}

void Steps::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	for (int i = 0; i < static_cast<int>(labels.size()); ++i) {
		auto rect = GetRect(i);
		bool active = i == current, hot = hovered && i == hover;
		if (i) {
			int x = rect.x - FromDIP(21);
			Round(dc, wxRect(x, rect.y + rect.height / 2 - 1, FromDIP(16), std::max(2, FromDIP(2))), 1, done[i - 1] ? p.accent : p.border);
		}
		if (active || hot) Round(dc, rect, rect.height / 2., active ? p.accent_soft : p.hover);
		int size = FromDIP(24);
		wxRect disc(rect.x + FromDIP(6), rect.y + (rect.height - size) / 2, size, size);
		bool full = active || done[i];
		Round(dc, disc, size / 2., full ? p.accent : p.raised, full ? p.accent : p.border);
		if (done[i] && !active) {
			auto point = [&](double x, double y) { return wxRealPoint(disc.x + x * size, disc.y + y * size); };
			Lines(dc, {point(.3, .52), point(.45, .67), point(.72, .36)}, size * .09, p.accent_text);
		}
		else {
			dc.SetFont(GetFont().Bold());
			dc.SetTextForeground(full ? p.accent_text : p.dim);
			dc.DrawLabel(std::to_string(i + 1), disc, wxALIGN_CENTER);
		}
		dc.SetFont(active ? GetFont().Bold() : GetFont());
		dc.SetTextForeground(active ? p.accent : hot || done[i] ? p.text : p.dim);
		dc.DrawLabel(labels[i], wxRect(disc.GetRight() + FromDIP(8), rect.y, rect.width, rect.height), wxALIGN_CENTER_VERTICAL);
	}
}

// ------------------------------------------------------------ PlayButton

PlayButton::PlayButton(wxWindow *parent, std::function<void ()> on_click)
: Control(parent)
, play(GETBUNDLE(button_play, 20))
, pause(GETBUNDLE(button_pause, 20))
, on_click(std::move(on_click))
{
	SetCursor(wxCursor(wxCURSOR_HAND));
	SetMinSize(DoGetBestSize());
	SetToolTip(_("Play or stop (space bar)"));
}

wxSize PlayButton::DoGetBestSize() const { return FromDIP(wxSize(42, 42)); }

void PlayButton::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	wxRect rect = GetClientRect();
	Round(dc, rect, rect.width / 2., hovered ? theme::Blend(p.primary, p.primary_text, .12) : p.primary);
	double s = rect.width;
	dc.SetPen(*wxTRANSPARENT_PEN);
	if (playing) {
		for (double x : {.36, .55})
			Round(dc, wxRect(static_cast<int>(x * s), static_cast<int>(.33 * s), std::max(2, static_cast<int>(.1 * s)), static_cast<int>(.35 * s)), 1, p.primary_text);
		return;
	}
	// Filled triangle with round corners
	std::vector<wxRealPoint> row;
	wxPoint triangle[] = {wxPoint(static_cast<int>(.42 * s), static_cast<int>(.35 * s)), wxPoint(static_cast<int>(.42 * s), static_cast<int>(.66 * s)), wxPoint(static_cast<int>(.67 * s), static_cast<int>(.505 * s))};
	dc.SetBrush(wxBrush(p.primary_text));
	dc.DrawPolygon(3, triangle);
	Lines(dc, {wxRealPoint(.42 * s, .35 * s), wxRealPoint(.42 * s, .66 * s), wxRealPoint(.67 * s, .505 * s), wxRealPoint(.42 * s, .35 * s)}, s * .05, p.primary_text);
}

// --------------------------------------------------------------- SeekBar

SeekBar::SeekBar(wxWindow *parent, std::function<void (double)> on_seek)
: Control(parent)
, on_seek(std::move(on_seek))
{
	SetCursor(wxCursor(wxCURSOR_HAND));
	SetMinSize(DoGetBestSize());
	Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& evt) { evt.Skip(); Drag(evt.GetX()); });
	Bind(wxEVT_MOTION, [this](wxMouseEvent& evt) { evt.Skip(); if (pressed) Drag(evt.GetX()); });
}

wxSize SeekBar::DoGetBestSize() const { return FromDIP(wxSize(120, 24)); }

wxRect SeekBar::Track() const {
	int pad = FromDIP(8), height = FromDIP(5);
	return wxRect(pad, (GetClientSize().y - height) / 2, std::max(1, GetClientSize().x - 2 * pad), height);
}

void SeekBar::SetPosition(double new_position) {
	if (pressed) return;
	auto track = Track();
	if (static_cast<int>(position * track.width) != static_cast<int>(new_position * track.width)) Refresh();
	position = new_position;
}

void SeekBar::Drag(int x) {
	auto track = Track();
	position = std::clamp(static_cast<double>(x - track.x) / track.width, 0., 1.);
	Refresh();
	on_seek(position);
}

void SeekBar::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	auto track = Track();
	Round(dc, track, track.height / 2., theme::Blend(p.border, p.dim, .25));
	wxRect full = track;
	full.width = static_cast<int>(track.width * position);
	if (full.width > 2) Round(dc, full, track.height / 2., p.accent);
	int size = FromDIP(hovered || pressed ? 14 : 11);
	wxRect knob(track.x + full.width - size / 2, track.y + (track.height - size) / 2, size, size);
	Round(dc, knob, size / 2., p.accent);
}

// ---------------------------------------------------------- SentenceList

SentenceList::SentenceList(wxWindow *parent, SimpleModel& model)
: Control(parent)
, model(model)
{
	SetMinSize(FromDIP(wxSize(200, 100)));
	Bind(wxEVT_MOUSEWHEEL, [this](wxMouseEvent& evt) { ScrollTo(scroll - evt.GetWheelRotation() * Row() * 2 / std::max(1, evt.GetWheelDelta())); });
	Bind(wxEVT_SIZE, [this](wxSizeEvent& evt) { evt.Skip(); ScrollTo(scroll); });
	Bind(wxEVT_MOTION, [this](wxMouseEvent& evt) {
		if (grab >= 0) {
			auto thumb = Thumb();
			ScrollTo(static_cast<int>(static_cast<double>(evt.GetY() - grab) * Range() / std::max(1, GetClientSize().y - thumb.height)));
			return;
		}
		int now = Find(evt.GetPosition());
		if (now == hover) return;
		hover = now;
		SetCursor(now >= 0 ? wxCursor(wxCURSOR_HAND) : wxNullCursor);
		Refresh();
	});
	Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& evt) {
		evt.Skip();
		auto thumb = Thumb();
		grab = !thumb.IsEmpty() && evt.GetX() >= thumb.x - FromDIP(4) ? evt.GetY() - thumb.y : -1;
	});
	Bind(wxEVT_LEFT_UP, [this](wxMouseEvent& evt) { evt.Skip(); CallAfter([this] { grab = -1; }); });
	Bind(wxEVT_LEFT_DCLICK, [this](wxMouseEvent& evt) {
		evt.Skip();
		int n = Find(evt.GetPosition());
		if (n >= 0 && on_play) on_play(n);
	});
}

int SentenceList::Row() const { return FromDIP(model.IsBilingual() ? 54 : 40); }
int SentenceList::Range() const { return std::max(0, static_cast<int>(model.Sentences().size()) * Row() - GetClientSize().y); }

void SentenceList::ScrollTo(int pos) {
	scroll = std::clamp(pos, 0, Range());
	Refresh();
}

void SentenceList::Reload() { ScrollTo(scroll); }

void SentenceList::SetPlaying(int n) {
	if (n == playing) return;
	playing = n;
	if (n >= 0) Reveal(n);
	Refresh();
}

void SentenceList::Reveal(int n) {
	int row = Row(), height = GetClientSize().y;
	// With a bit of what comes next
	if (n * row < scroll) ScrollTo(n * row - row / 2);
	else if ((n + 2) * row > scroll + height) ScrollTo((n + 2) * row - height);
}

wxRect SentenceList::GetRowRect(int n) const {
	return wxRect(0, n * Row() - scroll, GetClientSize().x - (Range() ? FromDIP(12) : 0), Row());
}

wxRect SentenceList::Thumb() const {
	int range = Range(), height = GetClientSize().y;
	if (!range) return {};
	int size = std::max(FromDIP(30), static_cast<int>(static_cast<double>(height) * height / (range + height)));
	return wxRect(GetClientSize().x - FromDIP(7), static_cast<int>(static_cast<double>(scroll) * (height - size) / range), FromDIP(5), size);
}

wxRect SentenceList::PlayRect(int n) const {
	auto row = GetRowRect(n);
	return wxRect(row.x, row.y, FromDIP(40), row.height);
}

int SentenceList::Find(wxPoint pos) const {
	if (pos.x < 0 || pos.y < 0 || pos.x >= GetClientSize().x - (Range() ? FromDIP(12) : 0)) return -1;
	int n = (pos.y + scroll) / Row();
	return n < static_cast<int>(model.Sentences().size()) ? n : -1;
}

void SentenceList::Click(wxPoint pos) {
	if (grab >= 0) return;
	int n = Find(pos);
	if (n < 0) return;
	if (PlayRect(n).Contains(pos)) {
		if (on_play) on_play(n);
	}
	else if (on_select)
		on_select(n);
}

void SentenceList::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	auto const& all = model.Sentences();
	auto little = GetFont().Scaled(.92f);
	int current = model.Current();
	for (int n = scroll / Row(); n < static_cast<int>(all.size()); ++n) {
		auto rect = GetRowRect(n);
		if (rect.y > GetClientSize().y) break;
		auto const& s = all[n];
		bool hot = hovered && n == hover;
		if (n == current || hot) Round(dc, wxRect(rect).Deflate(0, FromDIP(1)), FromDIP(8), n == current ? p.accent_soft : p.hover);
		if (n == playing) Round(dc, wxRect(rect.x, rect.y + FromDIP(8), FromDIP(3), rect.height - FromDIP(16)), FromDIP(1), p.accent);

		auto number = PlayRect(n);
		if (hot && s.IsTimed()) {
			double x = number.x + number.width * .42, y = number.y + number.height / 2., r = FromDIP(5);
			wxPoint triangle[] = {wxPoint(static_cast<int>(x), static_cast<int>(y - r)), wxPoint(static_cast<int>(x), static_cast<int>(y + r)), wxPoint(static_cast<int>(x + r * 1.6), static_cast<int>(y))};
			dc.SetPen(*wxTRANSPARENT_PEN);
			dc.SetBrush(wxBrush(p.accent));
			dc.DrawPolygon(3, triangle);
		}
		else {
			dc.SetFont(little);
			dc.SetTextForeground(n == current ? p.accent : p.dim);
			dc.DrawLabel(std::to_string(n + 1), number, wxALIGN_CENTER);
		}

		dc.SetFont(little);
		wxString time = s.IsTimed() ? ShowTime(s.start) : _("no time yet");
		int time_width = dc.GetTextExtent(time).x + FromDIP(10);
		dc.SetTextForeground(s.IsTimed() ? p.dim : p.warn);
		dc.DrawLabel(time, wxRect(rect.GetRight() - time_width, rect.y, time_width - FromDIP(8), rect.height), wxALIGN_CENTER_VERTICAL | wxALIGN_RIGHT);
		if (marks.count(n)) {
			int size = FromDIP(8);
			time_width += size + FromDIP(4);
			Round(dc, wxRect(rect.GetRight() - time_width, rect.y + (rect.height - size) / 2, size, size), size / 2., p.warn);
		}

		int x = number.GetRight(), width = rect.GetRight() - time_width - x - FromDIP(6);
		bool two = model.IsBilingual() && !s.second_text.empty();
		dc.SetFont(n == current ? GetFont().Bold() : GetFont());
		dc.SetTextForeground(p.text);
		int height = dc.GetCharHeight(), y = two ? rect.y + (rect.height - 2 * height - FromDIP(2)) / 2 : rect.y + (rect.height - height) / 2;
		dc.DrawText(wxControl::Ellipsize(s.text, dc, wxELLIPSIZE_END, width), x, y);
		if (two) {
			dc.SetFont(little);
			dc.SetTextForeground(p.dim);
			dc.DrawText(wxControl::Ellipsize(s.second_text, dc, wxELLIPSIZE_END, width), x, y + height + FromDIP(3));
		}
	}
	if (auto thumb = Thumb(); !thumb.IsEmpty()) Round(dc, thumb, thumb.width / 2., theme::Blend(p.border, p.dim, hovered ? .6 : .2));
}

// ------------------------------------------------------------ ReviewList

ReviewList::ReviewList(wxWindow *parent)
: Control(parent)
{
	SetMinSize(FromDIP(wxSize(200, 100)));
	Bind(wxEVT_MOUSEWHEEL, [this](wxMouseEvent& evt) { ScrollTo(scroll - evt.GetWheelRotation() * Height() * 2 / std::max(1, evt.GetWheelDelta())); });
	Bind(wxEVT_SIZE, [this](wxSizeEvent& evt) { evt.Skip(); ScrollTo(scroll); });
	Bind(wxEVT_MOTION, [this](wxMouseEvent& evt) {
		if (grab >= 0) {
			auto thumb = Thumb();
			return ScrollTo(static_cast<int>(static_cast<double>(evt.GetY() - grab) * Range() / std::max(1, GetClientSize().y - thumb.height)));
		}
		int now = Find(evt.GetPosition());
		if (now == hover) return;
		hover = now;
		SetCursor(now >= 0 ? wxCursor(wxCURSOR_HAND) : wxNullCursor);
		Refresh();
	});
	Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& evt) {
		evt.Skip();
		auto thumb = Thumb();
		grab = !thumb.IsEmpty() && evt.GetX() >= thumb.x - FromDIP(4) ? evt.GetY() - thumb.y : -1;
	});
	Bind(wxEVT_LEFT_UP, [this](wxMouseEvent& evt) { evt.Skip(); CallAfter([this] { grab = -1; }); });
	Bind(wxEVT_LEFT_DCLICK, [this](wxMouseEvent& evt) {
		evt.Skip();
		int n = Find(evt.GetPosition());
		if (n >= 0 && !OnTick(n, evt.GetPosition()) && on_play) on_play(n);
	});
}

int ReviewList::Height() const { return FromDIP(std::any_of(rows.begin(), rows.end(), [](Row const& row) { return !row.below.empty(); }) ? 52 : 38); }
int ReviewList::Range() const { return std::max(0, static_cast<int>(rows.size()) * Height() - GetClientSize().y); }

void ReviewList::ScrollTo(int pos) {
	scroll = std::clamp(pos, 0, Range());
	Refresh();
}

void ReviewList::SetRows(std::vector<Row> new_rows) {
	rows = std::move(new_rows);
	if (current >= static_cast<int>(rows.size())) current = -1;
	ScrollTo(scroll);
}

void ReviewList::SetCurrent(int n) {
	current = n;
	int row = Height(), height = GetClientSize().y;
	if (n >= 0 && n * row < scroll) ScrollTo(n * row - row / 2);
	else if (n >= 0 && (n + 1) * row > scroll + height) ScrollTo((n + 1) * row + row / 2 - height);
	Refresh();
}

wxRect ReviewList::RowRect(int n) const { return wxRect(0, n * Height() - scroll, GetClientSize().x - (Range() ? FromDIP(12) : 0), Height()); }

wxRect ReviewList::Thumb() const {
	int range = Range(), height = GetClientSize().y;
	if (!range) return {};
	int size = std::max(FromDIP(30), static_cast<int>(static_cast<double>(height) * height / (range + height)));
	return wxRect(GetClientSize().x - FromDIP(7), static_cast<int>(static_cast<double>(scroll) * (height - size) / range), FromDIP(5), size);
}

int ReviewList::Find(wxPoint pos) const {
	if (pos.x < 0 || pos.y < 0 || pos.x >= GetClientSize().x - (Range() ? FromDIP(12) : 0)) return -1;
	int n = (pos.y + scroll) / Height();
	return n < static_cast<int>(rows.size()) ? n : -1;
}

bool ReviewList::OnTick(int n, wxPoint pos) const { return rows[n].tick >= 0 && pos.x < FromDIP(38); }

void ReviewList::Click(wxPoint pos) {
	if (grab >= 0) return;
	int n = Find(pos);
	if (n < 0) return;
	if (OnTick(n, pos)) {
		rows[n].tick = !rows[n].tick;
		Refresh();
		if (on_tick) on_tick(n);
		return;
	}
	current = n;
	Refresh();
	if (on_select) on_select(n);
}

void ReviewList::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	auto little = GetFont().Scaled(.92f);
	for (int n = scroll / Height(); n < static_cast<int>(rows.size()); ++n) {
		auto rect = RowRect(n);
		if (rect.y > GetClientSize().y) break;
		auto const& row = rows[n];
		if (n == current || (hovered && n == hover)) Round(dc, wxRect(rect).Deflate(0, FromDIP(1)), FromDIP(8), n == current ? p.accent_soft : p.hover);
		int x = rect.x + FromDIP(10);
		if (row.tick >= 0) {
			int size = FromDIP(18);
			wxRect box(x, rect.y + (rect.height - size) / 2, size, size);
			Round(dc, box, FromDIP(5), row.tick ? p.primary : p.window, row.tick ? p.primary : p.dim);
			if (row.tick) {
				double s = size / 18.;
				Lines(dc, {wxRealPoint(box.x + 4.5 * s, box.y + 9.3 * s), wxRealPoint(box.x + 7.8 * s, box.y + 12.6 * s), wxRealPoint(box.x + 13.6 * s, box.y + 5.8 * s)}, 1.9 * s, p.primary_text);
			}
			x = box.GetRight() + FromDIP(12);
		}
		dc.SetFont(little);
		dc.SetTextForeground(p.dim);
		dc.DrawLabel(row.time, wxRect(x, rect.y, FromDIP(58), rect.height), wxALIGN_CENTER_VERTICAL);
		x += FromDIP(62);
		int right = rect.GetRight() - FromDIP(10);
		if (!row.note.empty()) {
			int width = dc.GetTextExtent(row.note).x;
			dc.SetTextForeground(row.warn ? p.warn : p.dim);
			dc.DrawLabel(row.note, wxRect(right - width, rect.y, width, rect.height), wxALIGN_CENTER_VERTICAL);
			right -= width + FromDIP(12);
		}
		if (row.warn) {
			int size = FromDIP(8);
			Round(dc, wxRect(right - size, rect.y + (rect.height - size) / 2, size, size), size / 2., p.warn);
			right -= size + FromDIP(8);
		}
		dc.SetFont(GetFont());
		dc.SetTextForeground(p.text);
		int height = dc.GetCharHeight(), y = rect.y + (rect.height - (row.below.empty() ? height : 2 * height + FromDIP(2))) / 2;
		dc.DrawText(wxControl::Ellipsize(row.text, dc, wxELLIPSIZE_END, std::max(10, right - x)), x, y);
		if (!row.below.empty()) {
			dc.SetFont(little);
			dc.SetTextForeground(p.dim);
			dc.DrawText(wxControl::Ellipsize(row.below, dc, wxELLIPSIZE_END, std::max(10, right - x)), x, y + height + FromDIP(3));
		}
	}
	if (auto thumb = Thumb(); !thumb.IsEmpty()) Round(dc, thumb, thumb.width / 2., theme::Blend(p.border, p.dim, hovered ? .6 : .2));
}

// ------------------------------------------------------------- TimeStrip

TimeStrip::TimeStrip(wxWindow *parent, agi::Context *c, SimpleModel& model)
: Control(parent)
, c(c)
, model(model)
{
	SetMinSize(DoGetBestSize());
	decoding.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Refresh(); });
	Bind(wxEVT_MOUSEWHEEL, [this](wxMouseEvent& evt) {
		double steps = static_cast<double>(evt.GetWheelRotation()) / std::max(1, evt.GetWheelDelta());
		if (evt.ControlDown()) Zoom(std::pow(1.25, steps), evt.GetX());
		else SetLeft(left - steps * FromDIP(90) / PixelsPerMs());
	});
	Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& evt) {
		evt.Skip();
		auto [n, part] = Find(evt.GetPosition());
		dragged = n;
		drag_part = part;
		grab_x = evt.GetX();
		moved = false;
		moves.clear();
		seeking = n < 0;
		if (n >= 0) {
			drag_start = model_start = this->model.Sentences()[n].start;
			drag_end = model_end = this->model.Sentences()[n].end;
			if (on_select) on_select(n);
		}
		else if (on_seek)
			on_seek(std::clamp(static_cast<int>(Time(evt.GetX())), 0, Length()));
	});
	Bind(wxEVT_MOTION, [this](wxMouseEvent& evt) {
		evt.Skip();
		if (pressed && seeking) {
			if (on_seek) on_seek(std::clamp(static_cast<int>(Time(evt.GetX())), 0, Length()));
			return;
		}
		if (pressed && dragged >= 0) return Drag(evt.GetPosition());
		auto [n, part] = Find(evt.GetPosition());
		if (n == hover && part == hover_part) return;
		hover = n;
		hover_part = part;
		SetCursor(part == LEFT || part == RIGHT ? wxCursor(wxCURSOR_SIZEWE) : part == BODY ? wxCursor(wxCURSOR_HAND) : wxNullCursor);
		ChangeTip(part == BODY ? _("Drag to move the sentence, double-click to hear it") : part != NOTHING ? _("Drag to make the sentence start earlier or end later") : wxString());
		Refresh();
	});
	Bind(wxEVT_LEFT_UP, [this](wxMouseEvent& evt) {
		evt.Skip();
		int n = dragged;
		dragged = -1;
		seeking = false;
		if (n < 0) return;
		if (moved && n < static_cast<int>(this->model.Sentences().size()) && (drag_start != model_start || drag_end != model_end)) {
			if (on_change) on_change(moves);
		}
		else if (!moved && on_seek)
			on_seek(model_start);
		Refresh();
	});
	Bind(wxEVT_MOUSE_CAPTURE_LOST, [this](wxMouseCaptureLostEvent& evt) { evt.Skip(); dragged = -1; seeking = false; });
	Bind(wxEVT_LEFT_DCLICK, [this](wxMouseEvent& evt) {
		evt.Skip();
		dragged = -1;
		int n = Find(evt.GetPosition()).first;
		if (n >= 0 && on_play) CallAfter([=, this] { on_play(n); });
	});
	Bind(wxEVT_RIGHT_UP, [this](wxMouseEvent& evt) {
		int n = Find(evt.GetPosition()).first;
		if (n >= 0 && on_menu) on_menu(n, evt.GetPosition());
	});
}

double TimeStrip::PixelsPerMs() const { return FromDIP(1000) / 1000. * scale; }
int TimeStrip::X(double ms) const { return static_cast<int>(std::lround((ms - left) * PixelsPerMs())); }
double TimeStrip::Time(int x) const { return left + x / PixelsPerMs(); }

int TimeStrip::Length() const {
	int length = model.GetEnd();
	if (auto audio = c->project->AudioProvider()) length = std::max(length, static_cast<int>(audio->GetNumSampleFrames() * 1000 / std::max(1, audio->GetSampleRate())));
	if (auto video = c->project->VideoProvider()) length = std::max(length, c->project->Timecodes().TimeAtFrame(video->GetFrameCount() - 1));
	return std::max(length, 1000);
}

void TimeStrip::SetLeft(double ms) {
	left = std::clamp(ms, 0., std::max(0., Length() + 2000 - GetClientSize().x / PixelsPerMs()));
	Refresh();
}

void TimeStrip::Zoom(double factor, int x) {
	if (x < 0) x = std::clamp(X(position), 0, GetClientSize().x);
	double time = Time(x);
	scale = std::clamp(scale * factor, .008, .5);
	SetLeft(time - x / PixelsPerMs());
}

void TimeStrip::ResetSound() {
	peaks.clear();
	loudest = 30;
	Refresh();
}

void TimeStrip::SetPosition(int ms, bool follow) {
	int old = X(position);
	double old_left = left;
	bool jumped = position != ms;
	position = ms;
	int width = GetClientSize().x, x = X(ms);
	// Scrolling by hand isn't undone as long as the position stays the same
	if (!pressed && ((follow && x > width * 3 / 4) || ((follow || jumped) && (x < 0 || x > width)))) SetLeft(ms - width / 4 / PixelsPerMs());
	if (old != X(position) || old_left != left) Refresh();
}

void TimeStrip::SetPending(int start, int end, wxString const& text) {
	if (pending_start == start && pending_end == end) return;
	pending_start = start;
	pending_end = end;
	pending_text = text;
	Refresh();
}

void TimeStrip::Reveal(int start, int end) {
	int width = GetClientSize().x;
	if (X(start) < FromDIP(20) || X(end) > width - FromDIP(20)) SetLeft(start - std::max(0., (width / PixelsPerMs() - (end - start)) / 3));
}

wxRect TimeStrip::Blocks() const {
	int top = FromDIP(62);
	return wxRect(0, top, GetClientSize().x, GetClientSize().y - top - FromDIP(8));
}

wxRect TimeStrip::GetBlockRect(int n) const {
	auto const& s = model.Sentences()[n];
	int start = s.start, end = s.end;
	if (dragged >= 0 && moved)
		for (auto const& move : moves)
			if (move.n == n) start = move.start, end = move.end;
	auto area = Blocks();
	return wxRect(X(start), area.y, std::max(FromDIP(4), X(end) - X(start) - 1), area.height);
}

std::pair<int, TimeStrip::Part> TimeStrip::Find(wxPoint pos) const {
	auto area = Blocks();
	if (pos.y < area.y - FromDIP(4) || pos.y > area.GetBottom() + FromDIP(4)) return {-1, NOTHING};
	auto const& all = model.Sentences();
	int reach = FromDIP(6);
	std::pair<int, Part> ret{-1, NOTHING};
	auto test = [&](int n) {
		if (!all[n].IsTimed()) return;
		auto rect = GetBlockRect(n);
		int inside = std::min(reach, rect.width / 3);
		if (pos.x >= rect.x - (inside < reach ? reach : 2) && pos.x < rect.x + inside) ret = {n, LEFT};
		else if (pos.x > rect.GetRight() - inside && pos.x <= rect.GetRight() + (inside < reach ? reach : 2)) ret = {n, RIGHT};
		else if (rect.x <= pos.x && pos.x <= rect.GetRight()) ret = {n, BODY};
	};
	for (size_t n = 0; n < all.size(); ++n) test(n);
	// The chosen one is on top
	if (int n = model.Current(); n >= 0) test(n);
	return ret;
}

void TimeStrip::Drag(wxPoint pos) {
	if (!moved && std::abs(pos.x - grab_x) < FromDIP(3)) return;
	moved = true;
	constexpr int shortest = 200;
	int delta = static_cast<int>((pos.x - grab_x) / PixelsPerMs());
	int before = -1, after = -1;
	auto const& all = model.Sentences();
	for (int n = 0; n < static_cast<int>(all.size()); ++n) {
		if (n == dragged || !all[n].IsTimed()) continue;
		// Sentences which overlap already may stay like that
		if (all[n].end <= model_start + 10 && (before < 0 || all[n].end > all[before].end)) before = n;
		if (all[n].start >= model_end - 10 && (after < 0 || all[n].start < all[after].start)) after = n;
	}
	int reach = static_cast<int>(FromDIP(7) / PixelsPerMs());
	auto snap = [&](int ms) {
		for (int target : {before >= 0 ? all[before].end : 0, after >= 0 ? all[after].start : 0, position})
			if (target > 0 && std::abs(ms - target) < reach) return target;
		return ms;
	};
	// The neighbours get shorter when there is no room
	int first = before >= 0 ? std::min(all[before].start + shortest, model_start) : 0;
	int last = after >= 0 ? std::max(all[after].end - shortest, model_end) : 1 << 30;
	drag_start = model_start;
	drag_end = model_end;
	if (drag_part == LEFT) drag_start = std::clamp(snap(model_start + delta), std::min(first, model_end - shortest), std::max(first, model_end - shortest));
	if (drag_part == RIGHT) drag_end = std::clamp(snap(model_end + delta), std::min(model_start + shortest, last), last);
	if (drag_part == BODY) {
		int length = model_end - model_start, start = snap(model_start + delta);
		if (start == model_start + delta) start = snap(start + length) - length;
		drag_start = std::max(first, std::min(start, last - length));
		drag_end = drag_start + length;
	}
	moves = {{dragged, drag_start, drag_end}};
	if (before >= 0 && all[before].end > drag_start && drag_start < model_start) moves.push_back({before, all[before].start, drag_start});
	if (after >= 0 && all[after].start < drag_end && drag_end > model_end) moves.push_back({after, drag_end, all[after].end});
	if (pos.x < FromDIP(16)) SetLeft(left - FromDIP(8) / PixelsPerMs());
	if (pos.x > GetClientSize().x - FromDIP(16)) SetLeft(left + FromDIP(8) / PixelsPerMs());
	Refresh();
}

/// Loudest sample of 10 ms, from 1 to 255, or 0 if it isn't decoded yet
int TimeStrip::Peak(int n) {
	auto audio = c->project->AudioProvider();
	if (!audio || n < 0) return 0;
	int64_t rate = audio->GetSampleRate(), count = rate / 100, start = n * rate / 100;
	if (start + count > audio->GetNumSampleFrames()) return 0;
	if (peaks.size() <= static_cast<size_t>(n)) peaks.resize(std::max<size_t>(n + 1, audio->GetNumSampleFrames() * 100 / rate + 1));
	if (peaks[n]) return peaks[n];
	if (start + count > audio->GetDecodedSampleFrames()) return 0;
	int channels = audio->GetChannels(), bytes = audio->GetBytesPerSample();
	static std::vector<char> raw;
	raw.resize(count * channels * bytes);
	audio->GetAudio(raw.data(), start, count);
	double most = 0;
	for (int64_t i = 0; i < count * channels; ++i) {
		double value = bytes == 2 ? reinterpret_cast<int16_t *>(raw.data())[i] / 32768. :
			bytes == 1 ? (static_cast<unsigned char>(raw[i]) - 128) / 128. :
			audio->AreSamplesFloat() && bytes == 4 ? reinterpret_cast<float *>(raw.data())[i] : 0;
		most = std::max(most, std::fabs(value));
	}
	return peaks[n] = static_cast<unsigned char>(std::clamp(most * 255, 1., 255.));
}

void TimeStrip::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	int width = GetClientSize().x, height = GetClientSize().y;
	double per_ms = PixelsPerMs();
	auto little = GetFont().Scaled(.85f);

	// Times at the top
	dc.SetFont(little);
	dc.SetTextForeground(p.dim);
	int step = 1000;
	for (int next : {1000, 2000, 5000, 10000, 15000, 30000, 60000, 120000, 300000}) {
		step = next;
		if (step * per_ms >= FromDIP(70)) break;
	}
	dc.SetPen(*wxTRANSPARENT_PEN);
	dc.SetBrush(wxBrush(p.border));
	for (int ms = static_cast<int>(left / step) * step; X(ms) < width; ms += step) {
		dc.DrawText(ShowTime(ms, false), X(ms) + FromDIP(4), FromDIP(3));
		dc.DrawRectangle(X(ms), FromDIP(3), 1, FromDIP(12));
	}

	// The sound
	int middle = FromDIP(40), half = FromDIP(17), bar = std::max(2, FromDIP(2)), gap = std::max(1, FromDIP(1));
	wxColour quiet = theme::Blend(p.panel, p.accent, .5);
	dc.SetBrush(wxBrush(quiet));
	bool missing = false;
	// Bars stay with their sound while scrolling
	double per_bar = std::max(10., (bar + gap) / per_ms);
	for (double ms = std::floor(left / per_bar) * per_bar; X(ms) < width; ms += per_bar) {
		int most = 0, first = static_cast<int>(ms / 10), last = std::max(first + 1, static_cast<int>((ms + per_bar) / 10));
		// A few samples are enough to see the shape when a lot of time is visible
		for (int n = first; n < last; n += std::max(1, (last - first) / 8)) most = std::max(most, Peak(n));
		if (!most) { missing = true; continue; }
		loudest = std::max<int>(loudest, most);
		int size = std::max(1, static_cast<int>(half * std::pow(static_cast<double>(most) / loudest, .8)));
		dc.DrawRectangle(X(ms), middle - size, bar, 2 * size);
	}
	if (!c->project->AudioProvider()) {
		dc.SetBrush(wxBrush(p.border));
		dc.DrawRectangle(0, middle, width, 1);
	}
	// Look again later while the sound is still being decoded. Only then, as the
	// sentences may go on after its end, and not at once, as other windows
	// wouldn't get the time to be drawn.
	auto audio = c->project->AudioProvider();
	if (missing && audio && audio->GetDecodedSampleFrames() < audio->GetNumSampleFrames() && !decoding.IsRunning())
		decoding.StartOnce(60);

	// The sentences
	auto area = Blocks();
	Round(dc, wxRect(area).Inflate(FromDIP(8), FromDIP(3)), FromDIP(6), p.window);
	auto const& all = model.Sentences();
	auto draw = [&](wxRect rect, wxString const& text, wxString const& second, wxColour const& fill, wxColour const& border, wxColour const& colour) {
		if (rect.GetRight() < 0 || rect.x > width) return;
		Round(dc, rect, std::min<double>(FromDIP(7), rect.width / 2.), fill, border);
		// Long blocks show their text as long as any of them is visible
		int pad = FromDIP(9), x = std::max(rect.x, 0) + pad, room = std::min(rect.GetRight(), width) - x - pad;
		if (room < FromDIP(12)) return;
		dc.SetFont(GetFont());
		dc.SetTextForeground(colour);
		int line = dc.GetCharHeight();
		bool two = !second.empty() && rect.height > 2 * line;
		dc.DrawText(wxControl::Ellipsize(text, dc, wxELLIPSIZE_END, room), x, two ? rect.y + (rect.height - 2 * line) / 2 : rect.y + (rect.height - line) / 2);
		if (!two) return;
		dc.SetFont(little);
		dc.SetTextForeground(theme::Blend(colour, fill, .35));
		dc.DrawText(wxControl::Ellipsize(second, dc, wxELLIPSIZE_END, room), x, rect.y + rect.height / 2 + FromDIP(1));
	};
	bool any = false;
	int current = model.Current();
	auto block = [&](int n) {
		auto const& s = all[n];
		bool chosen = n == current, hot = hovered && n == hover;
		auto rect = GetBlockRect(n);
		draw(rect, s.text, s.second_text, chosen ? p.primary : hot ? p.hover : p.raised, chosen ? p.primary : hot ? p.accent : theme::Blend(p.border, p.dim, .3), chosen ? p.primary_text : p.text);
		if ((chosen || hot) && rect.width > FromDIP(26))
			for (int x : {rect.x + FromDIP(4), rect.GetRight() - FromDIP(5)})
				Round(dc, wxRect(x, rect.y + rect.height / 2 - FromDIP(7), std::max(2, FromDIP(2)), FromDIP(14)), 1, theme::Blend(chosen ? p.primary_text : p.dim, chosen ? p.primary : p.raised, .3));
	};
	for (int n = 0; n < static_cast<int>(all.size()); ++n) {
		if (!all[n].IsTimed()) continue;
		any = true;
		if (n != current) block(n);
	}
	if (current >= 0 && all[current].IsTimed()) block(current);
	if (pending_end > pending_start)
		draw(wxRect(X(pending_start), area.y, std::max(FromDIP(4), X(pending_end) - X(pending_start)), area.height), pending_text, "", p.primary, p.primary, p.primary_text);
	else if (!any) {
		dc.SetFont(GetFont());
		dc.SetTextForeground(p.dim);
		Centred(dc, _("Every sentence becomes a block here as soon as it has its time"), area);
	}

	// Position
	int x = X(position);
	if (x >= -FromDIP(6) && x < width + FromDIP(6)) {
		wxColour line = p.bad;
		dc.SetPen(*wxTRANSPARENT_PEN);
		dc.SetBrush(wxBrush(line));
		int thick = std::max(2, FromDIP(2));
		dc.DrawRectangle(x - thick / 2, FromDIP(8), thick, height - FromDIP(8));
		Round(dc, wxRect(x - FromDIP(5), FromDIP(2), FromDIP(10), FromDIP(10)), FromDIP(5), line);
	}
}

// --------------------------------------------------------------- HoldPad

HoldPad::HoldPad(wxWindow *parent)
: Control(parent)
{
	SetMinSize(DoGetBestSize());
	SetCursor(wxCursor(wxCURSOR_HAND));
	Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& evt) { evt.Skip(); SetFocus(); if (on_down) on_down(); });
	Bind(wxEVT_LEFT_DCLICK, [this](wxMouseEvent& evt) { evt.Skip(); if (on_down) on_down(); });
	Bind(wxEVT_LEFT_UP, [this](wxMouseEvent& evt) { evt.Skip(); if (on_up) on_up(); });
	Bind(wxEVT_MOUSE_CAPTURE_LOST, [this](wxMouseCaptureLostEvent& evt) { evt.Skip(); if (on_up) on_up(); });
}

void HoldPad::Set(State new_state, wxString const& new_before, wxString const& new_now, wxString const& new_second, wxString const& new_after) {
	if (state == new_state && before == new_before && now == new_now && second == new_second && after == new_after) return;
	state = new_state;
	before = new_before;
	now = new_now;
	second = new_second;
	after = new_after;
	Refresh();
}

void HoldPad::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	wxRect rect = GetClientRect();
	bool down = state == HOLDING;
	Round(dc, rect, FromDIP(12), down ? p.accent : state == WAITING ? p.accent_soft : p.raised, down || state == WAITING ? p.accent : p.border);
	wxColour strong = down ? p.accent_text : p.text, weak = down ? theme::Blend(p.accent_text, p.accent, .3) : p.dim;
	int pad = FromDIP(16), width = rect.width - 2 * pad, y = FromDIP(14);

	dc.SetFont(GetFont());
	dc.SetTextForeground(weak);
	int line = dc.GetCharHeight();
	Centred(dc, before, wxRect(pad, y, width, line));
	y += line + FromDIP(8);

	auto big = GetFont().Scaled(1.7f).Bold();
	dc.SetFont(big);
	auto rows = WrapText(dc, now, width, 2);
	if (rows.size() > 1) {
		big = GetFont().Scaled(1.35f).Bold();
		dc.SetFont(big);
		rows = WrapText(dc, now, width, 2);
	}
	int big_line = dc.GetCharHeight(), space = FromDIP(70);
	if (rows.size() < 2) y += (space - big_line - (second.empty() ? 0 : line)) / 2;
	dc.SetTextForeground(strong);
	for (auto const& row : rows) {
		Centred(dc, row, wxRect(pad, y, width, big_line));
		y += big_line;
	}
	if (!second.empty()) {
		dc.SetFont(GetFont());
		dc.SetTextForeground(weak);
		Centred(dc, second, wxRect(pad, y + FromDIP(2), width, line));
	}

	// The key, pushed in while it's held
	wxRect key((rect.width - FromDIP(210)) / 2, rect.height - FromDIP(72), FromDIP(210), FromDIP(34));
	wxColour face = down ? theme::Blend(p.accent, p.accent_text, .2) : p.primary;
	if (!down) Round(dc, wxRect(key.x, key.y + FromDIP(4), key.width, key.height), FromDIP(8), theme::Blend(p.primary, p.window, .45));
	if (down) key.Offset(0, FromDIP(3));
	Round(dc, key, FromDIP(8), face);
	dc.SetFont(GetFont().Bold());
	dc.SetTextForeground(down ? p.accent_text : p.primary_text);
	Centred(dc, state == IDLE ? _("Start the song") : state == WAITING ? _("Hold the space bar while it's sung") : state == HOLDING ? _("Let go when it ends") : _("Play it"), key);
	dc.SetFont(GetFont());
	dc.SetTextForeground(weak);
	Centred(dc, after, wxRect(pad, rect.height - line - FromDIP(9), width, line));
}

// ------------------------------------------------------------- StyleCard

StyleCard::StyleCard(wxWindow *parent, Look const& look, std::function<void ()> on_click)
: Control(parent)
, look(look)
, on_click(std::move(on_click))
{
	SetCursor(wxCursor(wxCURSOR_HAND));
	SetMinSize(DoGetBestSize());
}

void StyleCard::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	wxRect rect = GetClientRect();
	Round(dc, rect, FromDIP(8), active ? p.accent_soft : Fill(p, hovered, pressed, p.raised), active || hovered ? p.accent : p.border);
	wxRect sample(FromDIP(4), FromDIP(4), rect.width - FromDIP(8), rect.height - FromDIP(28));
	Round(dc, sample, FromDIP(6), look.background);

	// The border is drawn larger and then made smaller, so that it's smooth
	constexpr int times = 4;
	wxBitmap bitmap(sample.width * times, sample.height * times, 24);
	{
		wxMemoryDC big(bitmap);
		big.SetBackground(wxBrush(look.background));
		big.Clear();
		wxFont font(wxFontInfo(wxSize(0, sample.height * times * 11 / 16)).FaceName(to_wx(look.font)).Bold(look.bold));
		big.SetFont(font);
		wxString text = wxString::FromUTF8("歌词");
		auto size = big.GetTextExtent(text);
		int x = (sample.width * times - size.x) / 2, y = (sample.height * times - size.y) / 2;
		int radius = static_cast<int>(look.border_width * FromDIP(100) / 100. * times / 2);
		big.SetTextForeground(look.border);
		if (radius)
			for (int i = 0; i < 32; ++i) {
				double angle = i * 2 * 3.14159265 / 32;
				big.DrawText(text, x + static_cast<int>(std::lround(std::cos(angle) * radius)), y + static_cast<int>(std::lround(std::sin(angle) * radius)));
			}
		big.SetTextForeground(look.text);
		big.DrawText(text, x, y);
	}
	auto image = bitmap.ConvertToImage();
	image.Rescale(sample.width, sample.height, wxIMAGE_QUALITY_BOX_AVERAGE);
	dc.DrawBitmap(wxBitmap(image), sample.x, sample.y);
	Corners(dc, sample, FromDIP(6), active ? p.accent_soft : Fill(p, hovered, pressed, p.raised));

	dc.SetFont(GetFont().Scaled(.92f));
	dc.SetTextForeground(active ? p.accent : p.text);
	Centred(dc, look.name, wxRect(sample.x, sample.GetBottom(), sample.width, rect.height - sample.GetBottom()));
}

// ----------------------------------------------------------------- Toast

wxRegion RoundRegion(wxSize size, int radius) {
	wxBitmap bitmap(size.x, size.y, 24);
	{
		wxMemoryDC dc(bitmap);
		dc.SetBackground(*wxBLACK_BRUSH);
		dc.Clear();
		dc.SetPen(*wxTRANSPARENT_PEN);
		dc.SetBrush(*wxWHITE_BRUSH);
		dc.DrawRoundedRectangle(0, 0, size.x, size.y, radius);
	}
	return wxRegion(bitmap, *wxBLACK);
}

void HideQuietly(wxTopLevelWindow *window) {
#ifdef _WIN32
	// wxWidgets activates the parent of floating windows when they are hidden,
	// even if the user is typing in another window at that time
	auto handle = static_cast<HWND>(window->GetHandle());
	if (window->IsShown() && ::GetActiveWindow() != handle) {
		::ShowWindow(handle, SW_HIDE);
		window->wxWindowBase::Show(false);
		return;
	}
#endif
	window->Hide();
}

Toast::Toast(wxWindow *owner)
: wxFrame(wxGetTopLevelParent(owner), -1, "", wxDefaultPosition, wxDefaultSize, overlay_style)
, owner(owner)
{
	SetFont(owner->GetFont());
	SetBackgroundStyle(wxBG_STYLE_PAINT);
	Bind(wxEVT_PAINT, [this](wxPaintEvent&) {
		auto const& p = theme::Get();
		wxAutoBufferedPaintDC dc(this);
		wxRect rect = GetClientRect();
		dc.SetBackground(wxBrush(p.text));
		dc.Clear();
		dc.SetFont(GetFont());
		dc.SetTextForeground(p.panel);
		auto rows = WrapText(dc, text, rect.width - FromDIP(36), 3);
		int height = dc.GetCharHeight() + FromDIP(4), y = (rect.height - height * static_cast<int>(rows.size())) / 2;
		for (auto const& row : rows) {
			dc.DrawLabel(row, wxRect(0, y, rect.width, height), wxALIGN_CENTER);
			y += height;
		}
	});
	Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&) { HideQuietly(this); });
	timer.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { HideQuietly(this); });
	wxGetTopLevelParent(owner)->Bind(wxEVT_MOVE, [this](wxMoveEvent& evt) { evt.Skip(); if (IsShown()) Place(); });
}

void Toast::Place() {
	auto room = owner->GetScreenRect();
	wxRect rect(wxPoint(room.x + (room.width - GetSize().x) / 2, room.y + FromDIP(66)), GetSize());
	auto other = avoid ? avoid() : wxRect();
	if (!other.IsEmpty() && rect.Intersects(other)) {
		int left = other.x - FromDIP(12) - rect.width;
		if (left >= room.x + FromDIP(8)) rect.x = left;
		else rect.y = other.GetBottom() + FromDIP(12);
	}
	if (rect.GetPosition() != GetPosition()) Move(rect.GetPosition());
}

void Toast::Say(wxString const& message, int ms) {
	text = message;
	wxClientDC dc(this);
	dc.SetFont(GetFont());
	int widest = 0, most = std::min(FromDIP(560), owner->GetClientSize().x - FromDIP(80));
	auto rows = WrapText(dc, text, most, 3);
	for (auto const& row : rows) widest = std::max(widest, dc.GetTextExtent(row).x);
	wxSize size(widest + FromDIP(40), static_cast<int>(rows.size()) * (dc.GetCharHeight() + FromDIP(4)) + FromDIP(20));
	SetSize(size);
	SetShape(RoundRegion(size, FromDIP(rows.size() > 1 ? 14 : 19)));
	Place();
	if (!IsShown()) ShowWithoutActivating();
	Refresh();
	timer.StartOnce(ms);
}

// ------------------------------------------------------------------- Ask

namespace {
/// A dialog which begins with an icon and a question
struct Question final : wxDialog {
	wxBoxSizer *sizer = new wxBoxSizer(wxVERTICAL);
	/// Show which answer the Enter key gives. In the order in which the keys go through them.
	std::vector<std::function<void (bool)>> marks;
	int chosen = 0;

	void Move(int by) {
		if (marks.empty()) return;
		int n = static_cast<int>(marks.size());
		marks[chosen](false);
		chosen = (chosen + by + n) % n;
		marks[chosen](true);
	}

	struct Head final : Control {
		wxBitmapBundle icon;
		wxString title;
		Head(wxWindow *parent, wxBitmapBundle const& icon, wxString const& title) : Control(parent), icon(icon), title(title) { SetMinSize(FromDIP(wxSize(380, 48))); }
		void Paint(wxDC& dc) override {
			auto const& p = theme::Get();
			int size = FromDIP(44);
			Round(dc, wxRect(0, 0, size, size), size / 2., p.accent_soft);
			auto bitmap = Tinted(icon, FromDIP(24), p.accent);
			dc.DrawBitmap(bitmap, (size - bitmap.GetWidth()) / 2, (size - bitmap.GetHeight()) / 2, true);
			dc.SetFont(GetFont().Scaled(1.35f).Bold());
			dc.SetTextForeground(p.text);
			dc.DrawLabel(title, wxRect(size + FromDIP(14), 0, GetClientSize().x, size), wxALIGN_CENTER_VERTICAL);
		}
	};

	Question(wxWindow *parent, wxBitmapBundle const& icon, wxString const& title, wxString const& text)
	: wxDialog(parent, -1, title, wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX)
	{
		theme::Apply(this);
		sizer->Add(new Head(this, icon, title), wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(22)));
		if (text.empty()) return;
		auto label = new Text(this, text);
		// Dialogs are measured before anything has its size
		wxClientDC dc(label);
		dc.SetFont(label->GetFont());
		int rows = WrapText(dc, text, FromDIP(420)).size();
		label->SetMinSize(wxSize(FromDIP(420), rows * (dc.GetCharHeight() + FromDIP(4))));
		sizer->Add(label, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxTOP, FromDIP(22)));
	}

	/// @return Number of the answer, or -1 if it was closed
	int Answer() {
		SetSizerAndFit(sizer);
		CentreOnParent();
		Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& evt) {
			switch (evt.GetKeyCode()) {
				case WXK_ESCAPE: EndModal(-1); break;
				case WXK_RETURN: case WXK_NUMPAD_ENTER: case WXK_SPACE: EndModal(1000 + chosen); break;
				case WXK_TAB: Move(evt.ShiftDown() ? -1 : 1); break;
				case WXK_DOWN: Move(1); break;
				case WXK_UP: Move(-1); break;
				// The first answer is on the right
				case WXK_LEFT: Move(1); break;
				case WXK_RIGHT: Move(-1); break;
				default: evt.Skip();
			}
		});
		int ret = ShowModal();
		return ret >= 1000 ? ret - 1000 : -1;
	}
};
}

int Ask(wxWindow *parent, wxBitmapBundle const& icon, wxString const& title, wxString const& text, std::vector<wxString> const& buttons) {
	Question d(parent, icon, title, text);
	auto row = new wxBoxSizer(wxHORIZONTAL);
	row->AddStretchSpacer();
	d.marks.resize(buttons.size());
	for (size_t i = buttons.size(); i-- > 0;) {
		auto button = new Button(&d, buttons[i], i ? Button::NORMAL : Button::PRIMARY);
		button->Bind(wxEVT_BUTTON, [&d, i](wxCommandEvent&) { d.EndModal(1000 + static_cast<int>(i)); });
		d.marks[i] = [button](bool on) { button->SetLook(on ? Button::PRIMARY : Button::NORMAL); };
		row->Add(button, wxSizerFlags().Border(wxLEFT, d.FromDIP(8)));
	}
	d.sizer->Add(row, wxSizerFlags().Expand().Border(wxALL, d.FromDIP(22)));
	return d.Answer();
}

int Choose(wxWindow *parent, wxBitmapBundle const& icon, wxString const& title, wxString const& text, std::vector<Choice> const& choices) {
	Question d(parent, icon, title, text);
	d.sizer->AddSpacer(d.FromDIP(14));
	for (size_t i = 0; i < choices.size(); ++i) {
		// The card is still busy with the click when this is called
		auto card = new Card(&d, choices[i].icon, choices[i].title, choices[i].text, true, [&d, i] { d.CallAfter([&d, i] { d.EndModal(1000 + static_cast<int>(i)); }); });
		if (!i) card->SetStrong(true);
		d.marks.push_back([card](bool on) { card->SetStrong(on); });
		d.sizer->Add(card, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, d.FromDIP(22)));
		if (i + 1 < choices.size()) d.sizer->AddSpacer(d.FromDIP(8));
	}
	d.sizer->AddSpacer(d.FromDIP(22));
	return d.Answer();
}
}
