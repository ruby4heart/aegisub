// Copyright (c) 2026, Aegisub FX contributors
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

/// @file dialog_theme.cpp
/// @brief Lets the user choose the look on the first start

#include "fx_widgets.h"
#include "theme.h"

#include <algorithm>
#include <wx/dc.h>
#include <wx/dialog.h>
#include <wx/intl.h>
#include <wx/sizer.h>

namespace {
const char *const names[] = {"dark", "light", "classic"};

/// The whole contents of the dialog. Shows itself in the chosen colours.
class Chooser final : public flat::Control {
	int selection = 0, hover = -1;

	wxRect Scaled(int x, int y, int w, int h) const { return wxRect(FromDIP(wxPoint(x, y)), FromDIP(wxSize(w, h))); }
	wxRect Card(int i) const { return Scaled(28 + i * 222, 92, 206, 200); }
	wxRect Start() const { return Scaled(28 + 2 * 222 + 66, 316, 140, 36); }

	/// The first theme which works on this system
	static int First() { return theme::HasDark() ? 0 : 1; }

	int Find(wxPoint pos) const {
		for (int i = First(); i < 3; ++i)
			if (Card(i).Contains(pos)) return i;
		return Start().Contains(pos) ? 3 : -1;
	}

	/// Small picture of the main window
	void Preview(wxDC& dc, wxRect const& rect, theme::Palette const& p, bool modern) {
		auto block = [&](int x, int y, int w, int h, int radius, wxColour const& fill, wxColour const& border = wxNullColour) {
			wxRect r = Scaled(x, y, w, h);
			r.Offset(rect.GetPosition());
			flat::Round(dc, r, modern ? FromDIP(radius) : 0, fill, border);
		};
		flat::Round(dc, rect, FromDIP(6), p.panel, p.border);
		for (int i = 0; i < 7; ++i) block(8 + i * 11, 7, 6, 6, 2, i % 3 == 0 ? p.accent : p.dim);
		block(138, 6, 40, 8, 4, p.accent_soft);
		block(8, 20, 84, 48, 3, wxColour(44, 36, 86));
		block(66, 26, 9, 9, 5, wxColour(255, 244, 214));
		block(22, 56, 56, 4, 2, wxColour(255, 255, 255));
		block(98, 20, 82, 18, 3, modern && theme::Blend(p.window, p.text, .5) == p.window ? p.raised : wxColour(20, 18, 32));
		for (int i = 0; i < 13; ++i) block(102 + i * 6, 29 - (i * 7 % 5) - 2, 2, (i * 7 % 5) * 2 + 4, 1, p.accent);
		block(98, 43, 50, 8, 3, p.window, p.border);
		block(152, 43, 28, 8, 3, p.window, p.border);
		block(98, 55, 82, 13, 3, p.window, p.border);
		block(8, 74, 172, 40, 3, p.window, p.border);
		block(10, 76, 168, 10, 2, p.accent_soft);
		for (int i = 0; i < 3; ++i) {
			block(14, 79 + i * 12, 22, 4, 2, i ? p.dim : p.text);
			block(42, 79 + i * 12, 90 - i * 18, 4, 2, i ? p.dim : p.text);
		}
	}

	void Paint(wxDC& dc) override {
		auto p = theme::Get();
		// The grey of the system can be very light
		if (!theme::IsModern()) p.dim = theme::Blend(p.text, p.panel, .4);
		dc.SetBackground(wxBrush(p.panel));
		dc.Clear();

		dc.SetTextForeground(p.text);
		dc.SetFont(GetFont().Scaled(1.7f).Bold());
		dc.DrawText(_("Choose a look"), FromDIP(wxPoint(28, 22)));
		dc.SetFont(GetFont());
		dc.SetTextForeground(p.dim);
		dc.DrawText(_("You can change it at any time in View > Theme."), FromDIP(wxPoint(28, 58)));

		const wxString titles[] = {_("Dark theme"), _("Light theme"), _("Classic theme")};
		const wxString texts[] = {First() ? _("Needs Windows 10 version 1903") : _("Easy on the eyes, made for effects"), _("Bright and clear"), _("Like the original Aegisub")};
		for (int i = 0; i < 3; ++i) {
			wxRect card = Card(i);
			bool selected = i == selection;
			flat::Round(dc, card, FromDIP(10), selected ? p.accent_soft : i == hover ? p.hover : p.raised, selected ? p.accent : p.border);
			if (selected) flat::Round(dc, wxRect(card).Deflate(1), FromDIP(10) - 1, wxNullColour, p.accent);
			Preview(dc, wxRect(card.GetPosition() + FromDIP(wxPoint(9, 9)), FromDIP(wxSize(188, 122))), theme::GetPalette(names[i]), i < 2);

			wxRect ring(card.GetPosition() + FromDIP(wxPoint(12, 145)), FromDIP(wxSize(15, 15)));
			flat::Round(dc, ring, ring.width / 2., selected ? p.accent : p.window, selected ? p.accent : theme::Blend(p.border, p.dim, .5));
			if (selected) flat::Round(dc, wxRect(ring).Deflate(FromDIP(4)), FromDIP(4), p.accent_text);
			dc.SetFont(GetFont().Bold());
			dc.SetTextForeground(i < First() ? p.dim : p.text);
			dc.DrawLabel(titles[i], wxRect(ring.GetRight() + FromDIP(8), ring.y, card.width, ring.height), wxALIGN_CENTER_VERTICAL);
			dc.SetFont(GetFont());
			dc.SetTextForeground(p.dim);
			dc.DrawLabel(wxControl::Ellipsize(texts[i], dc, wxELLIPSIZE_END, card.width - FromDIP(24)), wxRect(ring.x, ring.GetBottom() + FromDIP(7), card.width, FromDIP(18)), wxALIGN_CENTER_VERTICAL);
		}

		wxRect start = Start();
		flat::Round(dc, start, FromDIP(7), hover == 3 ? theme::Blend(p.primary, p.primary_text, .12) : p.primary);
		dc.SetTextForeground(p.primary_text);
		dc.SetFont(GetFont().Bold());
		dc.DrawLabel(_("Get started"), start, wxALIGN_CENTER);
	}

	void Click(wxPoint pos) override {
		int i = Find(pos);
		if (i == 3)
			static_cast<wxDialog *>(GetParent())->EndModal(wxID_OK);
		else if (i >= 0)
			Select(i);
	}

public:
	Chooser(wxWindow *parent, std::string const& current)
	: Control(parent)
	{
		for (int i = 0; i < 3; ++i)
			if (current == names[i]) selection = i;
		selection = std::max(selection, First());
		SetMinSize(FromDIP(wxSize(706, 376)));
		theme::Use(names[selection]);
		Bind(wxEVT_MOTION, [this](wxMouseEvent& evt) {
			evt.Skip();
			int now = Find(evt.GetPosition());
			if (now == hover) return;
			hover = now;
			SetCursor(now >= 0 ? wxCursor(wxCURSOR_HAND) : wxNullCursor);
			Refresh();
		});
	}

	void Select(int i) {
		selection = i < First() ? 2 : i > 2 ? First() : i;
		theme::Use(names[selection]);
		Refresh();
	}
	int GetSelection() const { return selection; }
};
}

namespace theme {
std::string Choose(std::string const& current) {
	wxDialog d(nullptr, -1, "Aegisub FX", wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX);
	auto chooser = new Chooser(&d, current);
	auto sizer = new wxBoxSizer(wxVERTICAL);
	sizer->Add(chooser, wxSizerFlags(1).Expand());
	d.SetSizerAndFit(sizer);
	d.CenterOnScreen();
	d.Bind(wxEVT_CHAR_HOOK, [&](wxKeyEvent& evt) {
		switch (evt.GetKeyCode()) {
			case WXK_LEFT: chooser->Select(chooser->GetSelection() - 1); break;
			case WXK_RIGHT: chooser->Select(chooser->GetSelection() + 1); break;
			case WXK_RETURN: case WXK_NUMPAD_ENTER: d.EndModal(wxID_OK); break;
			case WXK_ESCAPE: d.EndModal(wxID_CANCEL); break;
			default: evt.Skip();
		}
	});
	return d.ShowModal() == wxID_OK ? names[chooser->GetSelection()] : current;
}
}
