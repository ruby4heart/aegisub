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
/// @file font_picker.cpp
/// @see font_picker.h

#include "font_picker.h"

#include "compat.h"
#include "fx_widgets.h"
#include "theme.h"

#include <algorithm>
#include <functional>
#include <set>
#include <vector>
#include <wx/dialog.h>
#include <wx/fontenum.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>
#ifdef _WIN32
#include <wx/msw/wrapwin.h>
#endif

namespace {
std::vector<wxString> const& Fonts(bool chinese) {
	static const auto load = [](wxFontEncoding encoding) {
		std::set<wxString> names;
		for (auto const& name : wxFontEnumerator::GetFacenames(encoding))
			// Variants for vertical text
			// and names which only stand for other fonts
			if (!name.empty() && name[0] != '@' && !name.StartsWith("MS Shell Dlg")) names.insert(name);
		return std::vector<wxString>(names.begin(), names.end());
	};
	static const auto all = load(wxFONTENCODING_SYSTEM), some = load(wxFONTENCODING_GB2312);
	return chinese ? some : all;
}

class FontList final : public flat::Control {
	std::vector<wxString> fonts;
	wxString current;
	int scroll = 0, hover = -1;
	flat::ScrollBar *bar = nullptr;

	int Row() const { return FromDIP(46); }
	int Range() const { return std::max(0, static_cast<int>(fonts.size()) * Row() - GetClientSize().y); }

	void Paint(wxDC& dc) override {
		auto const& p = theme::Get();
		dc.SetBackground(wxBrush(p.window));
		dc.Clear();
		if (fonts.empty()) {
			dc.SetTextForeground(p.dim);
			dc.DrawLabel(_("There is no font with this name"), GetClientRect(), wxALIGN_CENTER);
			return;
		}
		int width = GetClientSize().x, half = width * 45 / 100;
		for (int n = scroll / Row(); n < static_cast<int>(fonts.size()) && n * Row() - scroll < GetClientSize().y; ++n) {
			wxRect rect(FromDIP(4), n * Row() - scroll + FromDIP(1), width - FromDIP(8), Row() - FromDIP(2));
			bool active = fonts[n] == current;
			if (active || (hovered && n == hover)) flat::Round(dc, rect, FromDIP(8), active ? p.accent_soft : p.hover);
			dc.SetFont(GetFont());
			dc.SetTextForeground(active ? p.accent : p.text);
			dc.DrawLabel(wxControl::Ellipsize(fonts[n], dc, wxELLIPSIZE_END, half - FromDIP(20)), wxRect(rect.x + FromDIP(12), rect.y, half, rect.height), wxALIGN_CENTER_VERTICAL);
			dc.SetFont(wxFont(wxFontInfo(wxSize(0, FromDIP(24))).FaceName(fonts[n])));
			dc.SetTextForeground(p.text);
			wxRect sample(rect.x + half, rect.y, rect.width - half - FromDIP(8), rect.height);
			wxDCClipper clip(dc, sample);
			dc.DrawLabel(wxString::FromUTF8("字幕歌词 Lyrics"), sample, wxALIGN_CENTER_VERTICAL);
		}
	}

	void ScrollTo(int pos) {
		scroll = std::clamp(pos, 0, Range());
		if (bar) bar->SetScrollbar(scroll, GetClientSize().y, static_cast<int>(fonts.size()) * Row());
		Refresh();
	}

	void Click(wxPoint pos) override {
		int n = (pos.y + scroll) / Row();
		if (n >= 0 && n < static_cast<int>(fonts.size())) on_pick(fonts[n]);
	}

public:
	std::function<void (wxString)> on_pick;

	FontList(wxWindow *parent, wxString const& current) : Control(parent), current(current) {
		SetCursor(wxCursor(wxCURSOR_HAND));
		SetMinSize(FromDIP(wxSize(480, 420)));
		Bind(wxEVT_MOUSEWHEEL, [this](wxMouseEvent& evt) { ScrollTo(scroll - evt.GetWheelRotation() * Row() * 2 / std::max(1, evt.GetWheelDelta())); });
		Bind(wxEVT_SIZE, [this](wxSizeEvent& evt) { evt.Skip(); ScrollTo(scroll); });
		Bind(wxEVT_MOTION, [this](wxMouseEvent& evt) {
			int n = (evt.GetY() + scroll) / Row();
			if (n == hover) return;
			hover = n;
			Refresh();
		});
	}
	void SetBar(flat::ScrollBar *new_bar) { bar = new_bar; }
	void OnBar(int pos) { ScrollTo(pos); }

	void SetFonts(std::vector<wxString> new_fonts) {
		fonts = std::move(new_fonts);
		auto it = std::find(fonts.begin(), fonts.end(), current);
		ScrollTo(it == fonts.end() ? 0 : static_cast<int>(it - fonts.begin()) * Row() - Row() * 3);
	}
	std::vector<wxString> const& GetFonts() const { return fonts; }
};
}

/// Windows knows fonts by their English and their local names, but only lists the local ones
static wxString LocalName(std::string const& name) {
	auto font = to_wx(name);
	if (font.StartsWith("@")) font = font.substr(1);
#ifdef _WIN32
	LOGFONTW wanted{};
	wanted.lfCharSet = DEFAULT_CHARSET;
	wcsncpy(wanted.lfFaceName, font.wc_str(), LF_FACESIZE - 1);
	wxString found;
	HDC dc = GetDC(nullptr);
	EnumFontFamiliesExW(dc, &wanted, [](const LOGFONTW *info, const TEXTMETRICW *, DWORD, LPARAM out) -> int {
		*reinterpret_cast<wxString *>(out) = info->lfFaceName;
		return 0;
	}, reinterpret_cast<LPARAM>(&found), 0);
	ReleaseDC(nullptr, dc);
	return found;
#else
	return wxFontEnumerator::IsValidFacename(font) ? font : wxString();
#endif
}

bool IsFontInstalled(std::string const& name) { return !LocalName(name).empty(); }

std::string FontLabel(std::string const& name) {
	auto local = LocalName(name);
	return local.empty() ? name : from_wx(local);
}

std::optional<std::string> PickFont(wxWindow *parent, std::string const& current) {
	wxDialog d(parent, -1, _("Choose a font"), wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX);
	theme::Apply(&d);
	auto const& p = theme::Get();
	std::optional<std::string> ret;
	bool chinese = Fonts(true).size() > 2;

	auto field = new flat::Field(&d, 7);
	auto search = new wxTextCtrl(field, -1, "", wxDefaultPosition, wxDefaultSize, wxBORDER_NONE);
	search->SetBackgroundColour(p.window);
	search->SetForegroundColour(p.text);
	search->SetHint(_("Search for a name"));
	field->SetChild(search);

	auto list = new FontList(&d, to_wx(FontLabel(current)));
	auto bar = new flat::ScrollBar(&d, [=](int pos) { list->OnBar(pos); });
	list->SetBar(bar);
	auto update = [&, list, search] {
		auto wanted = search->GetValue().Lower();
		std::vector<wxString> fonts;
		for (auto const& name : Fonts(chinese))
			if (wanted.empty() || name.Lower().Contains(wanted)) fonts.push_back(name);
		list->SetFonts(std::move(fonts));
	};
	auto which = new flat::Segments(&d, {_("With Chinese characters"), _("All fonts")}, {"", ""}, [&](int n) { chinese = n == 0; update(); });
	which->SetSelection(chinese ? 0 : 1);
	search->Bind(wxEVT_TEXT, [&](wxCommandEvent&) { update(); });
	list->on_pick = [&](wxString name) { ret = from_wx(name); d.EndModal(wxID_OK); };

	int pad = d.FromDIP(16);
	auto top = new wxBoxSizer(wxHORIZONTAL);
	top->Add(field, wxSizerFlags(1).Center());
	top->Add(which, wxSizerFlags().Center().Border(wxLEFT, d.FromDIP(10)));
	auto middle = new wxBoxSizer(wxHORIZONTAL);
	middle->Add(list, wxSizerFlags(1).Expand());
	middle->Add(bar, wxSizerFlags().Expand());
	auto all = new wxBoxSizer(wxVERTICAL);
	all->Add(top, wxSizerFlags().Expand().Border(wxALL, pad));
	all->Add(middle, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT | wxBOTTOM, pad));
	d.SetSizerAndFit(all);
	d.CentreOnParent();
	update();
	search->SetFocus();
	d.Bind(wxEVT_CHAR_HOOK, [&](wxKeyEvent& evt) {
		if (evt.GetKeyCode() == WXK_ESCAPE) d.EndModal(wxID_CANCEL);
		else if (evt.GetKeyCode() == WXK_RETURN && !list->GetFonts().empty()) list->on_pick(list->GetFonts().front());
		else evt.Skip();
	});
	d.ShowModal();
	return ret;
}
