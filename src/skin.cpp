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

/// @file skin.cpp
/// @brief Paints the native controls, so that they look the same on every version of Windows
///
/// The controls keep working as they are, including the keyboard, input
/// methods and screen readers. Only their messages for painting are handled
/// here.

#include "theme.h"

#ifdef __WXMSW__
#include "fx_widgets.h"

#include <memory>
#include <algorithm>
#include <functional>
#include <wx/app.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/renderer.h>
#include <wx/srchctrl.h>
#include <wx/checklst.h>
#include <wx/combobox.h>
#include <wx/dataview.h>
#include <wx/dcmemory.h>
#include <wx/listbox.h>
#include <wx/listctrl.h>
#include <wx/msw/private.h>
#include <wx/msw/wrapcctl.h>
#include <wx/radiobut.h>
#include <wx/slider.h>
#include <wx/spinbutt.h>
#include <wx/spinctrl.h>
#include <wx/statbox.h>
#include <wx/statline.h>
#include <wx/stattext.h>
#include <wx/statusbr.h>
#include <wx/textctrl.h>
#include <wx/tglbtn.h>
#include <wx/toplevel.h>
#include <wx/treectrl.h>
#include <wx/dialog.h>
#include <wx/timer.h>

namespace {
enum Kind {
	BUTTON,     ///< Push and toggle buttons
	CHECK,      ///< Checkboxes and radio buttons
	COMBO,      ///< Drop-down lists with or without a text field
	COMBO_EDIT, ///< Text field inside of a drop-down list
	EDIT,       ///< Text field
	ARROWS,     ///< Pair of arrow buttons
	GROUP,      ///< Frame with a title
	LIST, ITEMS,       ///< Anything which only needs another border
	HEADER,     ///< Titles of columns
	TRACK,      ///< Slider
	LINE,
	STATUS
};

struct Skin {
	Kind kind;
	/// Window which the control belongs to. It can have more than one native control.
	wxWindow *win;
	/// The arrow buttons next to a text field
	HWND partner = nullptr;
	bool hot = false;
	bool ready = false;
	/// Space for the longest text of a drop-down list
	int widest = 0;
	/// The text field isn't complete yet
	bool waiting = false;
	/// The height gets changed right now
	bool fitting = false;
};

const UINT_PTR SKIN_ID = 0xFE10;

/// Common height of everything that sits in one row with others
int RowHeight(wxWindow *win) { return win->FromDIP(28); }

void Buffered(HDC target, wxSize size, wxWindow *win, std::function<void(wxDC&)> const& paint) {
	if (size.x <= 0 || size.y <= 0) return;
	wxBitmap bitmap(size.x, size.y, 24);
	wxMemoryDC dc(bitmap);
	// Bitmaps count as screens with 96 dpi
	dc.SetFont(win->GetFont().Scaled(win->GetDPI().y / 96.f));
	paint(dc);
	::BitBlt(target, 0, 0, size.x, size.y, GetHdcOf(dc), 0, 0, SRCCOPY);
}

wxRect ToRect(RECT const& r) { return wxRect(r.left, r.top, r.right - r.left, r.bottom - r.top); }

wxString Text(HWND hwnd) {
	// Translations for Asian languages have the access key in parentheses, which only is noise once it isn't underlined
	wxString text = wxGetWindowText(hwnd);
	if (size_t pos = text.find(wxS("(&")); pos != wxString::npos && pos + 3 < text.size() && text[pos + 3] == ')') text.erase(pos, 4);
	return wxStripMenuCodes(text, wxStrip_Mnemonics);
}

void Clear(wxDC& dc, wxColour const& colour, wxSize size) {
	dc.SetPen(*wxTRANSPARENT_PEN);
	dc.SetBrush(wxBrush(colour));
	dc.DrawRectangle(wxPoint(), size);
}

/// Arrow made of two lines
void Chevron(wxDC& dc, wxPoint middle, int r, bool up, wxColour const& colour, double width) {
	double s = up ? r * .5 : -r * .5;
	flat::Lines(dc, {{middle.x + .5 - r, middle.y + .5 + s}, {middle.x + .5, middle.y + .5 - s}, {middle.x + .5 + r, middle.y + .5 + s}}, width, colour);
}

bool ShowsFocus(HWND hwnd) {
	return ::GetFocus() == hwnd && !(::SendMessage(hwnd, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS);
}

/// Without the parents, as every window is disabled while a dialog is open
bool IsEnabled(wxWindow *win) { return ::IsWindowEnabled(GetHwndOf(win)); }

wxColour FieldColour(Skin const& skin) {
	return IsEnabled(skin.win) ? skin.win->GetBackgroundColour() : theme::Blend(theme::Get().panel, theme::Get().border, .25);
}

void PaintButton(HWND hwnd, Skin const& skin, wxDC& dc, wxSize size) {
	auto const& p = theme::Get();
	wxWindow *win = skin.win;
	auto button = dynamic_cast<wxAnyButton *>(win);
	wxBitmap bitmap = button && button->GetBitmap().IsOk() ? button->GetBitmap() : wxNullBitmap;
	wxString label = Text(hwnd);
	bool enabled = ::IsWindowEnabled(hwnd), flat = win->HasFlag(wxBORDER_NONE);
	bool main = (::GetWindowLong(hwnd, GWL_STYLE) & BS_TYPEMASK) == BS_DEFPUSHBUTTON && !label.empty();
	auto state = ::SendMessage(hwnd, BM_GETSTATE, 0, 0);
	bool down = state & BST_PUSHED, on = (state & 3) == BST_CHECKED;

	wxColour behind = theme::Behind(win);
	Clear(dc, behind, size);
	wxColour fill = main ? p.primary : on ? p.accent_soft : flat ? wxColour() : p.raised, border = main || flat ? wxColour() : on ? p.accent : p.border, text = main ? p.primary_text : on ? p.accent : p.text;
	if (!enabled) {
		if (!flat) fill = theme::Blend(behind, p.raised, .5), border = theme::Blend(behind, p.border, .6);
		text = theme::Blend(behind, p.dim, .55);
	}
	else if (down)
		fill = main ? theme::Blend(p.primary, p.window, .2) : p.accent_soft;
	else if (skin.hot)
		fill = main ? theme::Blend(p.primary, p.primary_text, .12) : on ? fill : p.hover;
	double radius = win->FromDIP(6);
	if (fill.IsOk()) flat::Round(dc, size, radius, fill, border);
	if (ShowsFocus(hwnd) && enabled) {
		wxRect ring = wxRect(size).Deflate(main ? win->FromDIP(2) : 0);
		flat::Round(dc, ring, main ? radius - 2 : radius, wxNullColour, main ? theme::Blend(p.primary, p.primary_text, .55) : p.accent);
	}

	wxSize extent = label.empty() ? wxSize() : dc.GetMultiLineTextExtent(label);
	int gap = bitmap.IsOk() && !label.empty() ? win->FromDIP(6) : 0, x = (size.x - extent.x - gap - (bitmap.IsOk() ? bitmap.GetWidth() : 0)) / 2;
	if (bitmap.IsOk()) {
		if (!enabled) bitmap = flat::Faded(bitmap, .4);
		dc.DrawBitmap(bitmap, x, (size.y - bitmap.GetHeight()) / 2, true);
		x += bitmap.GetWidth() + gap;
	}
	dc.SetTextForeground(text);
	dc.DrawLabel(label, wxRect(x, 0, extent.x, size.y), wxALIGN_CENTER);
}

void PaintCheck(HWND hwnd, Skin const& skin, wxDC& dc, wxSize size) {
	auto const& p = theme::Get();
	wxWindow *win = skin.win;
	wxColour behind = theme::Behind(win);
	Clear(dc, behind, size);
	// The native state is missing if the control is marked as painted by its owner
	auto radio = dynamic_cast<wxRadioButton *>(win);
	int state = radio ? radio->GetValue() : static_cast<wxCheckBox *>(win)->Get3StateValue();
	bool enabled = ::IsWindowEnabled(hwnd);
	int box = win->FromDIP(15), y = (size.y - box) / 2;
	wxRect rect(0, y, box, box);
	wxColour fill = state ? p.accent : skin.hot ? p.hover : theme::IsDark() ? p.window : p.raised, border = state ? p.accent : skin.hot ? p.accent : theme::Blend(p.border, p.dim, .5);
	if (!enabled) fill = theme::Blend(behind, fill, .4), border = theme::Blend(behind, border, .5);
	flat::Round(dc, rect, radio ? box / 2. : win->FromDIP(4), fill, border);
	if (state) {
		wxColour mark = enabled ? p.accent_text : behind;
		double x0 = rect.x, y0 = rect.y, line = box * .13;
		if (radio) {
			int r = (box + 1) / 5;
			flat::Round(dc, wxRect(rect.x + (box - 2 * r - 1) / 2, rect.y + (box - 2 * r - 1) / 2, 2 * r + 1, 2 * r + 1), r + .5, mark);
		}
		else if (state == wxCHK_UNDETERMINED)
			flat::Lines(dc, {{x0 + box * .28, y0 + box * .5}, {x0 + box * .72, y0 + box * .5}}, line, mark);
		else
			flat::Lines(dc, {{x0 + box * .26, y0 + box * .53}, {x0 + box * .43, y0 + box * .7}, {x0 + box * .75, y0 + box * .33}}, line, mark);
	}
	dc.SetTextForeground(enabled ? win->UseForegroundColour() ? win->GetForegroundColour() : p.text : theme::Blend(behind, p.dim, .6));
	int left = box + win->FromDIP(6);
	wxString label = Text(hwnd);
	dc.DrawLabel(label, wxRect(left, 0, size.x - left, size.y), wxALIGN_CENTER_VERTICAL);
	if (ShowsFocus(hwnd))
		flat::Round(dc, label.empty() ? rect : wxRect(left - win->FromDIP(3), 0, size.x - left + win->FromDIP(3), size.y), win->FromDIP(4), wxNullColour, p.accent);
}

COMBOBOXINFO ComboInfo(HWND hwnd) {
	COMBOBOXINFO info = {};
	info.cbSize = sizeof info;
	::GetComboBoxInfo(hwnd, &info);
	return info;
}

bool HasFocus(HWND hwnd) {
	HWND focus = ::GetFocus();
	return focus && (focus == hwnd || ::IsChild(hwnd, focus));
}

void PaintCombo(HWND hwnd, Skin const& skin, wxDC& dc, wxSize size) {
	auto const& p = theme::Get();
	wxWindow *win = skin.win;
	wxColour behind = theme::Behind(win), field = FieldColour(skin);
	bool enabled = IsEnabled(win), list = (::GetWindowLong(hwnd, GWL_STYLE) & 3) == CBS_DROPDOWNLIST;
	if (list && enabled && skin.hot) field = p.hover;
	Clear(dc, behind, size);
	flat::Round(dc, size, win->FromDIP(6), field, HasFocus(hwnd) ? p.accent : p.border);
	int arrow = win->FromDIP(22), side = win->FromDIP(8);
	Chevron(dc, wxPoint(size.x - arrow / 2 - win->FromDIP(2), size.y / 2), win->FromDIP(4), false, enabled ? p.dim : theme::Blend(field, p.dim, .5), win->FromDIP(15) / 10.);
	if (list) {
		wxRect rect(side, 0, size.x - side - arrow, size.y);
		dc.SetTextForeground(enabled ? p.text : theme::Blend(field, p.dim, .7));
		dc.DrawLabel(wxControl::Ellipsize(wxGetWindowText(hwnd), dc, wxELLIPSIZE_END, rect.width), rect, wxALIGN_CENTER_VERTICAL);
	}
}

void PaintArrows(HWND hwnd, Skin const& skin, wxDC& dc, wxSize size) {
	auto const& p = theme::Get();
	wxWindow *win = skin.win;
	wxColour field = FieldColour(skin), behind = theme::Behind(win);
	Clear(dc, behind, size);
	HWND buddy = reinterpret_cast<HWND>(::SendMessage(hwnd, UDM_GETBUDDY, 0, 0));
	int hidden = buddy ? win->FromDIP(12) : 0;
	flat::Round(dc, wxRect(-hidden, 0, size.x + hidden, size.y), win->FromDIP(6), field, buddy && ::GetFocus() == buddy ? p.accent : p.border);
	POINT mouse;
	::GetCursorPos(&mouse);
	::ScreenToClient(hwnd, &mouse);
	for (bool up : {true, false}) {
		bool hot = skin.hot && up == (mouse.y < size.y / 2);
		wxColour colour = !IsEnabled(win) ? theme::Blend(field, p.dim, .5) : hot ? p.accent : p.dim;
		Chevron(dc, wxPoint(size.x / 2 - win->FromDIP(1), up ? size.y / 2 - win->FromDIP(5) : size.y / 2 + win->FromDIP(5)), win->FromDIP(3), up, colour, win->FromDIP(15) / 10.);
	}
}

void PaintTrack(HWND hwnd, Skin const& skin, wxDC& dc, wxSize size) {
	auto const& p = theme::Get();
	wxWindow *win = skin.win;
	Clear(dc, theme::Behind(win), size);
	RECT thumb;
	::SendMessage(hwnd, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&thumb));
	int height = win->FromDIP(4), knob = win->FromDIP(14);
	int from = win->FromDIP(7), to = size.x - from, x = std::clamp<int>((thumb.left + thumb.right) / 2, from, std::max(from, to)), y = (thumb.top + thumb.bottom) / 2;
	bool enabled = IsEnabled(win);
	flat::Round(dc, wxRect(from, y - height / 2, to - from, height), height / 2., theme::Blend(p.panel, p.dim, enabled ? .45 : .25));
	if (enabled && x > from) flat::Round(dc, wxRect(from, y - height / 2, x - from, height), height / 2., p.accent);
	flat::Round(dc, wxRect(x - knob / 2, y - knob / 2, knob, knob), knob / 2., enabled ? p.accent : p.border, HasFocus(hwnd) ? p.text : wxNullColour);
}

void PaintHeader(HWND hwnd, Skin const& skin, wxDC& dc, wxSize size) {
	auto const& p = theme::Get();
	wxWindow *win = skin.win;
	Clear(dc, p.panel, size);
	dc.SetBrush(wxBrush(p.border));
	dc.DrawRectangle(0, size.y - 1, size.x, 1);
	dc.SetTextForeground(p.dim);
	int count = ::SendMessage(hwnd, HDM_GETITEMCOUNT, 0, 0), side = win->FromDIP(6);
	for (int i = 0; i < count; ++i) {
		RECT rect;
		if (!::SendMessage(hwnd, HDM_GETITEMRECT, i, reinterpret_cast<LPARAM>(&rect))) continue;
		wchar_t text[260] = L"";
		HDITEMW item = {};
		item.mask = HDI_TEXT | HDI_FORMAT;
		item.pszText = text;
		item.cchTextMax = 259;
		::SendMessageW(hwnd, HDM_GETITEMW, i, reinterpret_cast<LPARAM>(&item));
		dc.DrawRectangle(rect.right - 1, size.y / 4, 1, size.y / 2);
		wxRect label(rect.left + side, 0, rect.right - rect.left - 2 * side, size.y - 1);
		if (label.width > 0) dc.DrawLabel(wxControl::Ellipsize(text, dc, wxELLIPSIZE_END, label.width), label, wxALIGN_CENTER_VERTICAL);
		if (item.fmt & (HDF_SORTUP | HDF_SORTDOWN))
			Chevron(dc, wxPoint(rect.right - side - win->FromDIP(4), size.y / 2), win->FromDIP(3), item.fmt & HDF_SORTUP, p.dim, win->FromDIP(15) / 10.);
	}
}

/// All visible items of a tree
void PaintTree(HWND hwnd, Skin const& skin, wxDC& dc, wxSize size) {
	auto const& p = theme::Get();
	wxWindow *win = skin.win;
	Clear(dc, FieldColour(skin), size);
	auto next = [&](WPARAM kind, HTREEITEM item) { return reinterpret_cast<HTREEITEM>(::SendMessage(hwnd, TVM_GETNEXTITEM, kind, reinterpret_cast<LPARAM>(item))); };
	HTREEITEM selected = next(TVGN_CARET, nullptr);
	int side = win->FromDIP(2);
	for (HTREEITEM item = next(TVGN_FIRSTVISIBLE, nullptr); item; item = next(TVGN_NEXTVISIBLE, item)) {
		RECT row, label;
		*reinterpret_cast<HTREEITEM *>(&row) = item;
		*reinterpret_cast<HTREEITEM *>(&label) = item;
		if (!::SendMessage(hwnd, TVM_GETITEMRECT, FALSE, reinterpret_cast<LPARAM>(&row)) || row.top >= size.y) break;
		::SendMessage(hwnd, TVM_GETITEMRECT, TRUE, reinterpret_cast<LPARAM>(&label));
		wchar_t text[260] = L"";
		TVITEMW info = {};
		info.mask = TVIF_TEXT | TVIF_STATE | TVIF_CHILDREN;
		info.hItem = item;
		info.stateMask = TVIS_EXPANDED;
		info.pszText = text;
		info.cchTextMax = 259;
		::SendMessageW(hwnd, TVM_GETITEMW, 0, reinterpret_cast<LPARAM>(&info));
		if (item == selected) flat::Round(dc, wxRect(side, row.top + 1, size.x - 2 * side, row.bottom - row.top - 2), win->FromDIP(5), p.accent_soft);
		int middle = (row.top + row.bottom) / 2, arrow = label.left - win->FromDIP(8), r = win->FromDIP(3);
		if (info.cChildren) {
			double x = arrow + .5, y = middle + .5;
			if (info.state & TVIS_EXPANDED)
				Chevron(dc, wxPoint(arrow, middle), r, false, p.dim, win->FromDIP(15) / 10.);
			else
				flat::Lines(dc, {{x - r * .5, y - r}, {x + r * .5, y}, {x - r * .5, y + r}}, win->FromDIP(15) / 10., p.dim);
		}
		dc.SetTextForeground(item == selected && theme::IsDark() ? *wxWHITE : p.text);
		dc.DrawLabel(text, wxRect(label.left + win->FromDIP(3), row.top, size.x, row.bottom - row.top), wxALIGN_CENTER_VERTICAL);
	}
}

/// All visible items of a list
void PaintList(HWND hwnd, Skin const& skin, wxDC& dc, wxSize size) {
	auto const& p = theme::Get();
	wxWindow *win = skin.win;
	wxColour field = FieldColour(skin);
	Clear(dc, field, size);
	auto checks = dynamic_cast<wxCheckListBox *>(win);
	int count = ::SendMessage(hwnd, LB_GETCOUNT, 0, 0), side = win->FromDIP(4);
	bool multiple = ::GetWindowLong(hwnd, GWL_STYLE) & (LBS_MULTIPLESEL | LBS_EXTENDEDSEL), focus = ::GetFocus() == hwnd;
	int current = ::SendMessage(hwnd, LB_GETCURSEL, 0, 0), caret = ::SendMessage(hwnd, LB_GETCARETINDEX, 0, 0);
	for (int i = ::SendMessage(hwnd, LB_GETTOPINDEX, 0, 0); i < count; ++i) {
		RECT bounds;
		if (::SendMessage(hwnd, LB_GETITEMRECT, i, reinterpret_cast<LPARAM>(&bounds)) == LB_ERR || bounds.top >= size.y) break;
		wxRect rect(side / 2, bounds.top, size.x - side, bounds.bottom - bounds.top);
		bool selected = multiple ? ::SendMessage(hwnd, LB_GETSEL, i, 0) > 0 : i == current;
		if (selected || (focus && i == caret && multiple))
			flat::Round(dc, rect, win->FromDIP(4), selected ? p.accent_soft : wxColour(), focus && i == caret ? p.accent : wxColour());
		int x = bounds.left + 2 * side;
		if (checks) {
			bool on = checks->IsChecked(i);
			int box = win->FromDIP(14);
			double x0 = bounds.left + side, y0 = bounds.top + (rect.height - box) / 2;
			flat::Round(dc, wxRect(x0, y0, box, box), win->FromDIP(4), on ? p.accent : p.raised, on ? p.accent : theme::Blend(p.border, p.dim, .5));
			if (on) flat::Lines(dc, {{x0 + box * .26, y0 + box * .53}, {x0 + box * .43, y0 + box * .7}, {x0 + box * .75, y0 + box * .33}}, box * .13, p.accent_text);
			x = bounds.left + side + box + win->FromDIP(6);
		}
		dc.SetTextForeground(IsEnabled(win) ? p.text : p.dim);
		dc.DrawLabel(static_cast<wxListBox *>(win)->GetString(i), wxRect(x, bounds.top, std::max(size.x, int(bounds.right)) - x, rect.height), wxALIGN_CENTER_VERTICAL);
	}
}

/// Rectangles of other controls on top of a window in its own coordinates
void ExcludeOthers(HDC dc, HWND hwnd) {
	auto exclude = [&](HWND first) {
		for (HWND other = first; other; other = ::GetWindow(other, GW_HWNDNEXT)) {
			if (other == hwnd || !::IsWindowVisible(other)) continue;
			RECT rect, own, common;
			::GetWindowRect(other, &rect);
			::GetWindowRect(hwnd, &own);
			if (!::IntersectRect(&common, &rect, &own)) continue;
			// A frame around this one
			if (::EqualRect(&common, &own)) continue;
			::MapWindowPoints(nullptr, hwnd, reinterpret_cast<POINT *>(&common), 2);
			::ExcludeClipRect(dc, common.left, common.top, common.right, common.bottom);
		}
	};
	exclude(::GetWindow(hwnd, GW_CHILD));
	exclude(::GetWindow(::GetParent(hwnd), GW_CHILD));
}

void PaintGroup(HWND hwnd, Skin const& skin, wxDC& dc, wxSize size) {
	auto const& p = theme::Get();
	wxWindow *win = skin.win;
	wxColour behind = theme::Behind(win);
	Clear(dc, behind, size);
	wxString label = Text(hwnd);
	int top = label.empty() ? 0 : dc.GetCharHeight() / 2;
	flat::Round(dc, wxRect(0, top, size.x, size.y - top), win->FromDIP(7), wxNullColour, p.border);
	if (label.empty()) return;
	wxSize extent = dc.GetTextExtent(label);
	int x = win->FromDIP(10), gap = win->FromDIP(4);
	dc.SetPen(*wxTRANSPARENT_PEN);
	dc.SetBrush(wxBrush(behind));
	dc.DrawRectangle(x - gap, 0, extent.x + 2 * gap, extent.y);
	dc.SetTextForeground(IsEnabled(win) ? theme::Blend(p.dim, p.text, .35) : p.dim);
	dc.DrawText(label, x, 0);
}

void PaintStatus(Skin const& skin, wxDC& dc, wxSize size) {
	auto const& p = theme::Get();
	auto bar = static_cast<wxStatusBar *>(skin.win);
	Clear(dc, p.panel, size);
	dc.SetPen(wxPen(p.border));
	dc.DrawLine(0, 0, size.x, 0);
	for (int i = 0; i < bar->GetFieldsCount(); ++i) {
		wxRect rect;
		if (!bar->GetFieldRect(i, rect)) continue;
		rect.Deflate(bar->FromDIP(8), 0);
		dc.SetTextForeground(i ? p.accent : p.dim);
		wxString text = wxControl::Ellipsize(wxStripMenuCodes(bar->GetStatusText(i)), dc, wxELLIPSIZE_END, rect.width);
		dc.DrawLabel(text, rect, wxALIGN_CENTER_VERTICAL | (i ? wxALIGN_RIGHT : wxALIGN_LEFT));
	}
}

/// Paint the border of text fields and lists
void PaintFrame(HWND hwnd, Skin const& skin) {
	RECT window, client;
	::GetWindowRect(hwnd, &window);
	::GetClientRect(hwnd, &client);
	::MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT *>(&client), 2);
	::OffsetRect(&client, -window.left, -window.top);
	wxSize size(window.right - window.left, window.bottom - window.top);

	HDC dc = ::GetWindowDC(hwnd);
	if (!dc) return;
	auto style = ::GetWindowLong(hwnd, GWL_STYLE);
	if (style & WS_VSCROLL) client.right += ::GetSystemMetrics(SM_CXVSCROLL);
	if (style & WS_HSCROLL) client.bottom += ::GetSystemMetrics(SM_CYHSCROLL);
	::ExcludeClipRect(dc, client.left, client.top, client.right, client.bottom);

	auto const& p = theme::Get();
	wxColour field = FieldColour(skin);
	Buffered(dc, size, skin.win, [&](wxDC& dc) {
		if (skin.kind == COMBO_EDIT) {
			Clear(dc, field, size);
			return;
		}
		Clear(dc, theme::Behind(skin.win), size);
		// The arrows continue the field on the right
		int more = skin.partner ? skin.win->FromDIP(12) : 0;
		flat::Round(dc, wxRect(0, 0, size.x + more, size.y), skin.win->FromDIP(skin.kind == LIST || skin.kind == ITEMS ? 4 : 6), field, HasFocus(hwnd) ? p.accent : p.border);
	});
	::ReleaseDC(hwnd, dc);
}

void UpdateFrame(HWND hwnd) {
	::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

void RedrawFrame(HWND hwnd) { ::RedrawWindow(hwnd, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE); }

bool IsMultiLine(HWND hwnd) { return ::GetWindowLong(hwnd, GWL_STYLE) & ES_MULTILINE; }

/// Leave space around the text of a field and put it into the middle
void PlaceText(HWND hwnd, Skin const& skin, RECT& rect) {
	wxWindow *win = skin.win;
	if (IsMultiLine(hwnd)) {
		::InflateRect(&rect, -win->FromDIP(4), -win->FromDIP(4));
		return;
	}
	HDC dc = ::GetDC(hwnd);
	HGDIOBJ old = ::SelectObject(dc, reinterpret_cast<HGDIOBJ>(::SendMessage(hwnd, WM_GETFONT, 0, 0)));
	TEXTMETRIC metric;
	::GetTextMetrics(dc, &metric);
	::SelectObject(dc, old);
	::ReleaseDC(hwnd, dc);
	int extra = std::max<int>(0, rect.bottom - rect.top - metric.tmHeight);
	rect.top += extra / 2;
	rect.bottom = rect.top + std::min<int>(metric.tmHeight, rect.bottom - rect.top);
	int side = skin.kind == COMBO_EDIT ? win->FromDIP(4) : std::min<int>(win->FromDIP(6), (rect.right - rect.left) / 8);
	rect.left += side;
	rect.right -= skin.partner || skin.kind == COMBO_EDIT ? 0 : side;
}

void Attach(HWND hwnd, Kind kind, wxWindow *win, HWND partner = nullptr);

wxSize CheckSize(HWND hwnd, wxWindow *win) {
	wxString label = Text(hwnd);
	wxSize size = label.empty() ? wxSize() : win->GetTextExtent(label);
	return wxSize(win->FromDIP(15) + (label.empty() ? 0 : win->FromDIP(10) + size.x), std::max(size.y, win->FromDIP(17)));
}

/// Parts which only exist once the control is complete
void Finish(HWND hwnd, Skin& skin) {
	wxWindow *win = skin.win;
	bool again = skin.ready && skin.waiting;
	if (skin.ready && !again) { }
	else if (skin.kind == LIST) {
		HWND header = ::FindWindowExW(hwnd, nullptr, L"SysHeader32", nullptr);
		if (!header) return;
		Attach(header, HEADER, win);
		// The height of the rows comes from the icons
		auto list = dynamic_cast<wxListCtrl *>(win);
		if (list && !list->GetImageList(wxIMAGE_LIST_SMALL))
			list->AssignImageList(new wxImageList(1, win->FromDIP(22)), wxIMAGE_LIST_SMALL);
	}
	else if (skin.kind == COMBO) {
		auto info = ComboInfo(hwnd);
		if (info.hwndItem && info.hwndItem != hwnd) {
			// wxWidgets remembers only one original procedure for all fields, so this has to come after it each time
			skin.waiting = dynamic_cast<wxComboBox *>(win) && ::GetWindowLongPtrW(info.hwndItem, GWLP_WNDPROC) == static_cast<LONG_PTR>(::GetClassLongPtrW(info.hwndItem, GCLP_WNDPROC));
			if (!skin.waiting) Attach(info.hwndItem, COMBO_EDIT, win);
		}
	}
	else if (skin.kind == ARROWS) {
		if (auto buddy = reinterpret_cast<HWND>(::SendMessage(hwnd, UDM_GETBUDDY, 0, 0)))
			Attach(buddy, EDIT, win, hwnd);
		else if (dynamic_cast<wxSpinCtrl *>(win))
			return;
	}
	skin.ready = true;
	if (again) return;

	if (skin.kind == CHECK) {
		if (win->GetLabel().find('\n') == wxString::npos) win->SetMinSize(CheckSize(hwnd, win));
		return;
	}

	if (skin.kind == ITEMS) {
		if (dynamic_cast<wxTreeCtrl *>(win)) {
			int height = win->FromDIP(26);
			if (::SendMessage(hwnd, TVM_GETITEMHEIGHT, 0, 0) < height) ::SendMessage(hwnd, TVM_SETITEMHEIGHT, height, 0);
			return;
		}
		int height = win->FromDIP(22);
		if (::SendMessage(hwnd, LB_GETITEMHEIGHT, 0, 0) < height) ::SendMessage(hwnd, LB_SETITEMHEIGHT, 0, height);
		return;
	}

	bool row = skin.kind == COMBO || (skin.kind == ARROWS && dynamic_cast<wxSpinCtrl *>(win)) || (skin.kind == EDIT && !skin.partner && !IsMultiLine(hwnd))
		|| (skin.kind == BUTTON && ::GetWindowTextLength(hwnd) > 0);
	if (!row) return;
	wxSize minimum = win->GetMinSize();
	if (minimum.y < RowHeight(win)) win->SetMinSize(wxSize(minimum.x, RowHeight(win)));
}

/// Make a drop-down list without a given width as wide as its longest text needs
void FitCombo(Skin& skin, int widest) {
	wxSize minimum = skin.win->GetMinSize();
	bool own = minimum.x == -1 || minimum.x == skin.widest;
	skin.widest = widest;
	if (own && widest && minimum.x != widest) skin.win->SetMinSize(wxSize(widest, minimum.y));
}

LRESULT CALLBACK SkinProc(HWND hwnd, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
	auto& skin = *reinterpret_cast<Skin *>(data);
	bool framed = skin.kind == EDIT || skin.kind == COMBO_EDIT || skin.kind == LIST || skin.kind == ITEMS;

	if (skin.kind == ITEMS) {
		// Numbers of messages mean something different in each class
		if (message >= WM_USER && dynamic_cast<wxTreeCtrl *>(skin.win)) {
			LRESULT result = ::DefSubclassProc(hwnd, message, w, l);
			if (message == TVM_SELECTITEM || message == TVM_EXPAND || message == TVM_ENSUREVISIBLE) ::InvalidateRect(hwnd, nullptr, FALSE);
			return result;
		}
		switch (message) {
			case WM_PAINT: {
				Finish(hwnd, skin);
				PAINTSTRUCT ps;
				HDC dc = ::BeginPaint(hwnd, &ps);
				RECT client;
				::GetClientRect(hwnd, &client);
				wxSize size(client.right, client.bottom);
				Buffered(dc, size, skin.win, [&](wxDC& dc) {
					if (dynamic_cast<wxTreeCtrl *>(skin.win))
						PaintTree(hwnd, skin, dc, size);
					else
						PaintList(hwnd, skin, dc, size);
				});
				::EndPaint(hwnd, &ps);
				return 0;
			}
			case WM_ERASEBKGND:
				return 1;
			case WM_MOUSEMOVE:
				if (::GetCapture() != hwnd) break;
				[[fallthrough]];
			case WM_LBUTTONDOWN:
			case WM_LBUTTONUP:
			case WM_LBUTTONDBLCLK:
			case WM_KEYDOWN:
			case WM_CHAR:
			case WM_TIMER:
			case WM_VSCROLL:
			case WM_HSCROLL:
			case WM_MOUSEWHEEL:
			case WM_SETFONT:
			case LB_SETCURSEL:
			case LB_SETSEL:
			case LB_SELITEMRANGE:
			case LB_SELITEMRANGEEX:
			case LB_SETTOPINDEX:
			case LB_SETCARETINDEX: {
				// The system paints changed items at once, and a handler can open another window before this returns
				::InvalidateRect(hwnd, nullptr, FALSE);
				LRESULT result = ::DefSubclassProc(hwnd, message, w, l);
				if (::IsWindow(hwnd)) ::InvalidateRect(hwnd, nullptr, FALSE);
				return result;
			}
		}
	}

	switch (message) {
	case WM_NCDESTROY:
		::RemoveWindowSubclass(hwnd, SkinProc, SKIN_ID);
		delete &skin;
		return ::DefSubclassProc(hwnd, message, w, l);

	case CB_ADDSTRING:
	case CB_INSERTSTRING:
		if (skin.kind == COMBO && l)
			FitCombo(skin, std::max(skin.widest, skin.win->GetTextExtent(reinterpret_cast<wchar_t const *>(l)).x + skin.win->FromDIP(34)));
		break;

	case WM_SIZE:
		Finish(hwnd, skin);
		if (skin.kind == COMBO) FitCombo(skin, skin.widest);
		if (!framed) ::InvalidateRect(hwnd, nullptr, FALSE);
		break;

	case WM_PAINT: {
		if (framed) {
			if (skin.kind == LIST || IsMultiLine(hwnd)) break;
			if (!::IsWindowEnabled(hwnd)) {
				// The system would use other colours than the frame
				PAINTSTRUCT ps;
				HDC dc = ::BeginPaint(hwnd, &ps);
				RECT client;
				::GetClientRect(hwnd, &client);
				wxSize size(client.right, client.bottom);
				wxString text = wxGetWindowText(hwnd);
				auto style = ::GetWindowLong(hwnd, GWL_STYLE);
				Buffered(dc, size, skin.win, [&](wxDC& dc) {
					Clear(dc, FieldColour(skin), size);
					dc.SetTextForeground(theme::Blend(theme::Get().panel, theme::Get().dim, .7));
					dc.DrawLabel(text, wxRect(size), wxALIGN_CENTER_VERTICAL | (style & ES_RIGHT ? wxALIGN_RIGHT : style & ES_CENTER ? wxALIGN_CENTER_HORIZONTAL : wxALIGN_LEFT));
				});
				::EndPaint(hwnd, &ps);
				return 0;
			}
			// These paint a border of their own around the text
			LRESULT result = ::DefSubclassProc(hwnd, message, w, l);
			RECT client;
			::GetClientRect(hwnd, &client);
			HDC dc = ::GetDC(hwnd);
			::FrameRect(dc, &client, GetHbrushOf(wxBrush(FieldColour(skin))));
			::ReleaseDC(hwnd, dc);
			return result;
		}
		Finish(hwnd, skin);
		PAINTSTRUCT ps;
		HDC dc = ::BeginPaint(hwnd, &ps);
		RECT client;
		::GetClientRect(hwnd, &client);
		wxSize size(client.right, client.bottom);
		if (skin.kind == COMBO) {
			auto info = ComboInfo(hwnd);
			if (info.hwndItem && info.hwndItem != hwnd) {
				RECT edit;
				::GetWindowRect(info.hwndItem, &edit);
				::MapWindowPoints(nullptr, hwnd, reinterpret_cast<POINT *>(&edit), 2);
				::ExcludeClipRect(dc, edit.left, edit.top, edit.right, edit.bottom);
			}
		}
		else if (skin.kind == GROUP)
			ExcludeOthers(dc, hwnd);
		Buffered(dc, size, skin.win, [&](wxDC& dc) {
			switch (skin.kind) {
				case BUTTON: PaintButton(hwnd, skin, dc, size); break;
				case CHECK: PaintCheck(hwnd, skin, dc, size); break;
				case COMBO: PaintCombo(hwnd, skin, dc, size); break;
				case ARROWS: PaintArrows(hwnd, skin, dc, size); break;
				case GROUP: PaintGroup(hwnd, skin, dc, size); break;
				case STATUS: PaintStatus(skin, dc, size); break;
				case HEADER: PaintHeader(hwnd, skin, dc, size); break;
				case TRACK: PaintTrack(hwnd, skin, dc, size); break;
				default:
					Clear(dc, theme::Behind(skin.win), size);
					dc.SetBrush(wxBrush(theme::Get().border));
					if (size.x > size.y)
						dc.DrawRectangle(0, size.y / 2, size.x, 1);
					else
						dc.DrawRectangle(size.x / 2, 0, 1, size.y);
			}
		});
		::EndPaint(hwnd, &ps);
		return 0;
	}

	case TBM_SETPOS:
	case WM_KEYDOWN:
	case WM_MOUSEWHEEL:
		if (skin.kind == TRACK) {
			LRESULT result = ::DefSubclassProc(hwnd, message, w, l);
			::InvalidateRect(hwnd, nullptr, FALSE);
			return result;
		}
		break;

	case CB_SETITEMHEIGHT:
		// All of them have the height of a row, see below
		if (static_cast<int>(w) == -1) return 0;
		break;

	case WM_WINDOWPOSCHANGED: {
		LRESULT result = ::DefSubclassProc(hwnd, message, w, l);
		if (skin.kind == COMBO && !skin.fitting) {
			// The system goes back to its own height whenever the size changes, and how much
			// the border adds depends on the version
			skin.fitting = true;
			int row = RowHeight(skin.win), height = row - 6;
			for (int round = 0; round < 3; ++round) {
				RECT rect;
				::GetWindowRect(hwnd, &rect);
				int missing = row - static_cast<int>(rect.bottom - rect.top);
				if (!missing) break;
				if (round) height = std::clamp(height + missing, 8, 250);
				::DefSubclassProc(hwnd, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), height);
			}
			skin.fitting = false;
		}
		return result;
	}

	case WM_ERASEBKGND:
		if (framed) break;
		return 1;

	case WM_NCCALCSIZE:
		if (skin.kind != EDIT && skin.kind != COMBO_EDIT) break;
		PlaceText(hwnd, skin, w ? reinterpret_cast<NCCALCSIZE_PARAMS *>(l)->rgrc[0] : *reinterpret_cast<RECT *>(l));
		// This only takes the scrollbars away as the border is already done
		if (IsMultiLine(hwnd)) {
			RECT& rect = w ? reinterpret_cast<NCCALCSIZE_PARAMS *>(l)->rgrc[0] : *reinterpret_cast<RECT *>(l);
			auto style = ::GetWindowLong(hwnd, GWL_STYLE);
			if (style & WS_VSCROLL) rect.right = std::max(rect.left, rect.right - ::GetSystemMetrics(SM_CXVSCROLL));
			if (style & WS_HSCROLL) rect.bottom = std::max(rect.top, rect.bottom - ::GetSystemMetrics(SM_CYHSCROLL));
		}
		return 0;

	case WM_NCPAINT:
		if (!framed) break;
		if (!skin.ready) Finish(hwnd, skin);
		// Single line fields have nothing else there
		if (skin.kind == LIST || skin.kind == ITEMS || IsMultiLine(hwnd)) ::DefSubclassProc(hwnd, message, w, l);
		PaintFrame(hwnd, skin);
		return 0;

	case WM_NCHITTEST:
		if (skin.kind == EDIT || skin.kind == COMBO_EDIT) {
			LRESULT hit = ::DefSubclassProc(hwnd, message, w, l);
			return hit == HTVSCROLL || hit == HTHSCROLL ? hit : HTCLIENT;
		}
		break;

	case WM_MOUSEMOVE:
		if (skin.kind == TRACK && ::GetCapture() == hwnd) {
			LRESULT result = ::DefSubclassProc(hwnd, message, w, l);
			::InvalidateRect(hwnd, nullptr, FALSE);
			return result;
		}
		if (!framed && (!skin.hot || skin.kind == ARROWS)) {
			skin.hot = true;
			TRACKMOUSEEVENT track = {sizeof track, TME_LEAVE, hwnd, 0};
			::TrackMouseEvent(&track);
			::InvalidateRect(hwnd, nullptr, FALSE);
		}
		break;

	case WM_MOUSELEAVE:
		skin.hot = false;
		if (!framed) ::InvalidateRect(hwnd, nullptr, FALSE);
		break;

	case WM_SETFOCUS:
	case WM_KILLFOCUS:
	case WM_ENABLE:
	case WM_SETTEXT:
	case WM_SETFONT:
	case WM_LBUTTONDOWN:
	case WM_LBUTTONUP:
	case WM_CAPTURECHANGED:
	case WM_UPDATEUISTATE:
	case WM_THEMECHANGED:
	case BM_SETCHECK:
	case BM_SETSTATE:
	case BM_SETSTYLE:
	case BM_SETIMAGE:
	case CB_SETCURSEL:
	case CB_SHOWDROPDOWN: {
		// Some controls paint themselves without waiting for a message
		LRESULT result = ::DefSubclassProc(hwnd, message, w, l);
		if (message == WM_SETFONT && framed)
			UpdateFrame(hwnd);
		else if (framed) {
			if (message == WM_SETFOCUS || message == WM_KILLFOCUS || message == WM_ENABLE) {
				RedrawFrame(hwnd);
				if (skin.partner) ::InvalidateRect(skin.partner, nullptr, FALSE);
				if (skin.kind == COMBO_EDIT) ::InvalidateRect(::GetParent(hwnd), nullptr, FALSE);
			}
		}
		else if (::IsWindow(hwnd)) {
			if (message == WM_SETTEXT && skin.kind == CHECK) Finish(hwnd, skin);
			::InvalidateRect(hwnd, nullptr, FALSE);
		}
		return result;
	}
	}
	return ::DefSubclassProc(hwnd, message, w, l);
}

void Attach(HWND hwnd, Kind kind, wxWindow *win, HWND partner) {
	DWORD_PTR old;
	if (!hwnd || ::GetWindowSubclass(hwnd, SkinProc, SKIN_ID, &old)) return;
	auto skin = new Skin{kind, win, partner};
	if (!::SetWindowSubclass(hwnd, SkinProc, SKIN_ID, reinterpret_cast<DWORD_PTR>(skin))) {
		delete skin;
		return;
	}
	if (kind == EDIT || kind == COMBO_EDIT) {
		// Painted in PaintFrame, and some versions would paint another one around the text
		if (!IsMultiLine(hwnd)) {
			::SetWindowLong(hwnd, GWL_STYLE, ::GetWindowLong(hwnd, GWL_STYLE) & ~WS_BORDER);
			::SetWindowLong(hwnd, GWL_EXSTYLE, ::GetWindowLong(hwnd, GWL_EXSTYLE) & ~WS_EX_CLIENTEDGE);
		}
		UpdateFrame(hwnd);
	}
}

/// Windows 11 can give the title bar the colour of the window below. Older versions ignore it.
void PaintTitle(HWND hwnd) {
	using Set = HRESULT (WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
	static const auto set = reinterpret_cast<Set>(reinterpret_cast<void *>(::GetProcAddress(::LoadLibraryW(L"dwmapi.dll"), "DwmSetWindowAttribute")));
	if (!set) return;
	auto const& p = theme::Get();
	COLORREF caption = wxColourToRGB(theme::IsDark() ? p.panel : p.window), text = wxColourToRGB(p.text), border = wxColourToRGB(p.border);
	set(hwnd, 35, &caption, sizeof caption);
	set(hwnd, 36, &text, sizeof text);
	set(hwnd, 34, &border, sizeof border);
}

void OnCreate(wxWindowCreateEvent& evt) {
	evt.Skip();
	wxWindow *win = evt.GetWindow();
	if (!win || !win->GetHWND()) return;
	HWND hwnd = GetHwndOf(win);
	bool borderless = win->HasFlag(wxBORDER_NONE);

	// The class for these is private
	wchar_t name[32] = L"";
	::GetClassNameW(hwnd, name, 31);

	if (win->IsTopLevel()) {
		theme::Apply(win);
		PaintTitle(hwnd);
		// Windows without an icon of their own get the one of the program
		win->Bind(wxEVT_SHOW, [win](wxShowEvent& evt) {
			evt.Skip();
			auto window = dynamic_cast<wxTopLevelWindow *>(win), main = dynamic_cast<wxTopLevelWindow *>(wxTheApp->GetTopWindow());
			if (evt.IsShown() && window && main && window != main && window->GetIcons().IsEmpty() && !main->GetIcons().IsEmpty())
				window->SetIcons(main->GetIcons());
		});
		// The system moves the pictures of the controls when a dialog grows, and
		// some of them stay behind at the old place
		if (dynamic_cast<wxDialog *>(win)) {
			auto timer = std::make_shared<wxTimer>();
			timer->Bind(wxEVT_TIMER, [hwnd](wxTimerEvent&) {
				::RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
			});
			win->Bind(wxEVT_SIZE, [timer](wxSizeEvent& evt) {
				evt.Skip();
				timer->StartOnce(60);
			});
		}
	}
	else if (!wcscmp(name, L"SysHeader32"))
		Attach(hwnd, HEADER, win);
	else if (dynamic_cast<wxAnyButton *>(win))
		Attach(hwnd, BUTTON, win);
	else if (dynamic_cast<wxCheckBox *>(win) || dynamic_cast<wxRadioButton *>(win))
		Attach(hwnd, CHECK, win);
	else if (dynamic_cast<wxChoice *>(win)) {
		auto style = ::GetWindowLong(hwnd, GWL_STYLE);
		if (!(style & (CBS_OWNERDRAWFIXED | CBS_OWNERDRAWVARIABLE)) && (style & 3) != CBS_SIMPLE) {
			Attach(hwnd, COMBO, win);
		}
	}
	else if (auto text = dynamic_cast<wxTextCtrl *>(win)) {
		// The system has a grey background for text which can only be read
		if (::GetWindowLong(hwnd, GWL_STYLE) & ES_READONLY) win->SetBackgroundColour(theme::Get().window);
		if (!borderless && !text->IsRich()) Attach(hwnd, EDIT, win);
	}
	else if (dynamic_cast<wxSlider *>(win) && !win->HasFlag(wxSL_VERTICAL))
		Attach(hwnd, TRACK, win);
	else if (dynamic_cast<wxSpinButton *>(win))
		Attach(hwnd, ARROWS, win);
	else if (dynamic_cast<wxStaticBox *>(win))
		Attach(hwnd, GROUP, win);
	else if (dynamic_cast<wxStatusBar *>(win))
		Attach(hwnd, STATUS, win);
	else if (dynamic_cast<wxStaticLine *>(win))
		Attach(hwnd, LINE, win);
	else if (dynamic_cast<wxListBox *>(win) || dynamic_cast<wxTreeCtrl *>(win))
		Attach(hwnd, ITEMS, win);
	else if (dynamic_cast<wxSearchCtrl *>(win)) {
		win->SetBackgroundColour(theme::Get().window);
		win->SetMinSize(wxSize(win->GetMinSize().x, RowHeight(win)));
		Attach(hwnd, LIST, win);
	}
	else if (dynamic_cast<wxListCtrl *>(win) || dynamic_cast<wxDataViewCtrl *>(win)) {
		if (!borderless) Attach(hwnd, LIST, win);
	}
	else if (dynamic_cast<wxStaticText *>(win))
		win->SetForegroundColour(theme::Get().text);
	else if (dynamic_cast<wxPanel *>(win))
		theme::Apply(win);
}
}

namespace {
/// Parts which wxWidgets paints itself
struct Renderer final : public wxDelegateRendererNative {
	Renderer() : wxDelegateRendererNative(wxRendererNative::GetDefault()) { }
	void DrawTreeItemButton(wxWindow *win, wxDC& dc, wxRect const& rect, int flags) override {
		auto const& p = theme::Get();
		double x = rect.x + rect.width / 2., y = rect.y + rect.height / 2., r = win->FromDIP(3), width = win->FromDIP(15) / 10.;
		if (flags & wxCONTROL_EXPANDED)
			flat::Lines(dc, {{x - r, y - r * .5}, {x, y + r * .5}, {x + r, y - r * .5}}, width, p.dim);
		else
			flat::Lines(dc, {{x - r * .5, y - r}, {x + r * .5, y}, {x - r * .5, y + r}}, width, p.dim);
	}
};
}

namespace theme {
void InitSkin() {
	if (!IsModern()) return;
	wxTheApp->Bind(wxEVT_CREATE, OnCreate);
	// Otherwise the first use would replace it again
	wxRendererNative::Get();
	delete wxRendererNative::Set(new Renderer);
}
}
#else
namespace theme {
void InitSkin() { }
}
#endif
