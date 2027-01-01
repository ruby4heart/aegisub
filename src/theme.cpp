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

#include "theme.h"

#include "compat.h"
#include "libresrc/libresrc.h"
#include "options.h"

#include <libaegisub/color.h>
#include <libaegisub/exception.h>

#include <map>

#include <wx/app.h>
#include <wx/dc.h>
#include <wx/graphics.h>
#include <wx/dcmemory.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/statbox.h>
#include <wx/window.h>
#ifdef __WXMSW__
#include <wx/msw/darkmode.h>
#include <wx/msw/wrapwin.h>
#include <wx/platinfo.h>
#endif

namespace {
enum { CLASSIC, LIGHT, DARK };
int kind = CLASSIC;
theme::Palette palette;

/// Colour options which follow the theme until the user picks something else
struct ThemedOption {
	const char *name;
	const char *value[3];
};

const ThemedOption themed[] = {
	//                                                    classic               light                 dark
	{"Colour/Subtitle Grid/Active Border",               {"rgb(255, 91, 239)", "rgb(79, 93, 255)",   "rgb(124, 140, 255)"}},
	{"Colour/Subtitle Grid/Background/Background",       {"rgb(255,255,255)",  "rgb(255,255,255)",   "rgb(21, 23, 28)"}},
	{"Colour/Subtitle Grid/Background/Comment",          {"rgb(216, 222, 245)", "rgb(243, 244, 249)", "rgb(28, 31, 40)"}},
	{"Colour/Subtitle Grid/Background/Inframe",          {"rgb(255, 253, 234)", "rgb(255, 248, 225)", "rgb(48, 43, 29)"}},
	{"Colour/Subtitle Grid/Background/Selected Comment", {"rgb(211, 238, 238)", "rgb(221, 226, 250)", "rgb(47, 52, 82)"}},
	{"Colour/Subtitle Grid/Background/Selection",        {"rgb(206, 255, 231)", "rgb(226, 230, 255)", "rgb(50, 57, 97)"}},
	{"Colour/Subtitle Grid/Collision",                   {"rgb(255,0,0)",      "rgb(214, 48, 64)",   "rgb(255, 119, 128)"}},
	{"Colour/Subtitle Grid/CPS Error",                   {"rgb(255,0,0)",      "rgb(238, 78, 92)",   "rgb(190, 52, 68)"}},
	{"Colour/Subtitle Grid/Header",                      {"rgb(165, 207, 231)", "rgb(243, 244, 248)", "rgb(29, 32, 39)"}},
	{"Colour/Subtitle Grid/Left Column",                 {"rgb(196, 236, 201)", "rgb(248, 249, 251)", "rgb(25, 27, 33)"}},
	{"Colour/Subtitle Grid/Lines",                       {"rgb(190,190,190)",  "rgb(231, 234, 240)", "rgb(37, 41, 50)"}},
	{"Colour/Subtitle Grid/Selection",                   {"rgb(0,0,0)",        "rgb(24, 30, 48)",    "rgb(245, 247, 255)"}},
	{"Colour/Subtitle Grid/Standard",                    {"rgb(0,0,0)",        "rgb(38, 44, 58)",    "rgb(214, 219, 230)"}},
	{"Colour/Subtitle/Background",                       {"rgb(255, 255, 255)", "rgb(255,255,255)",  "rgb(21, 23, 28)"}},
	{"Colour/Subtitle/Syntax/Background/Error",          {"rgb(255, 200, 200)", "rgb(255, 222, 224)", "rgb(84, 32, 40)"}},
	{"Colour/Subtitle/Syntax/Brackets",                  {"rgb(20, 50, 255)",  "rgb(79, 93, 255)",   "rgb(124, 140, 255)"}},
	{"Colour/Subtitle/Syntax/Comment",                   {"rgb(0,0,0)",        "rgb(122, 131, 148)", "rgb(125, 133, 150)"}},
	{"Colour/Subtitle/Syntax/Drawing Command",           {"rgb(0,0,0)",        "rgb(168, 85, 20)",   "rgb(255, 178, 107)"}},
	{"Colour/Subtitle/Syntax/Drawing X",                 {"rgb(90,40,40)",     "rgb(150, 60, 70)",   "rgb(240, 158, 165)"}},
	{"Colour/Subtitle/Syntax/Drawing Y",                 {"rgb(40,90,40)",     "rgb(32, 118, 92)",   "rgb(140, 214, 180)"}},
	{"Colour/Subtitle/Syntax/Error",                     {"rgb(200, 0, 0)",    "rgb(200, 24, 44)",   "rgb(255, 132, 140)"}},
	{"Colour/Subtitle/Syntax/Karaoke Template",          {"rgb(128, 0, 192)",  "rgb(140, 40, 200)",  "rgb(214, 151, 255)"}},
	{"Colour/Subtitle/Syntax/Karaoke Variable",          {"rgb(128, 0, 192)",  "rgb(190, 60, 140)",  "rgb(255, 145, 200)"}},
	{"Colour/Subtitle/Syntax/Line Break",                {"rgb(160, 160, 160)", "rgb(150, 158, 172)", "rgb(110, 118, 135)"}},
	{"Colour/Subtitle/Syntax/Normal",                    {"rgb(0,0,0)",        "rgb(28, 34, 48)",    "rgb(232, 235, 243)"}},
	{"Colour/Subtitle/Syntax/Parameters",                {"rgb(40, 90, 40)",   "rgb(24, 122, 94)",   "rgb(125, 218, 180)"}},
	{"Colour/Subtitle/Syntax/Slashes",                   {"rgb(255, 0, 200)",  "rgb(150, 158, 180)", "rgb(105, 114, 135)"}},
	{"Colour/Subtitle/Syntax/Tags",                      {"rgb(90, 90, 90)",   "rgb(75, 84, 104)",   "rgb(178, 186, 204)"}},
	{"Colour/Style Editor/Background/Preview",           {"rgb(125, 153, 176)", "rgb(125, 153, 176)", "rgb(52, 60, 78)"}},
};

int ParseKind(std::string const& name) {
	if (name == "dark") return DARK;
	if (name == "light") return LIGHT;
	return CLASSIC;
}

theme::Palette MakePalette(int kind) {
	theme::Palette palette;
	if (kind == DARK) {
		palette.window = wxColour(21, 23, 28);
		palette.panel = wxColour(29, 32, 39);
		palette.raised = wxColour(38, 42, 52);
		palette.hover = wxColour(48, 53, 66);
		palette.border = wxColour(54, 60, 74);
		palette.text = wxColour(228, 231, 238);
		palette.dim = wxColour(146, 154, 171);
		palette.accent = wxColour(124, 140, 255);
		palette.accent_text = wxColour(16, 18, 30);
		palette.accent_soft = wxColour(50, 57, 97);
		palette.ok = wxColour(83, 211, 163);
		palette.warn = wxColour(255, 196, 92);
		palette.bad = wxColour(255, 119, 128);
	}
	else if (kind == LIGHT) {
		palette.window = wxColour(255, 255, 255);
		palette.panel = wxColour(245, 246, 249);
		palette.raised = wxColour(255, 255, 255);
		palette.hover = wxColour(236, 239, 249);
		palette.border = wxColour(217, 221, 230);
		palette.text = wxColour(30, 36, 48);
		palette.dim = wxColour(100, 109, 127);
		palette.accent = wxColour(79, 93, 255);
		palette.accent_text = wxColour(255, 255, 255);
		palette.accent_soft = wxColour(226, 230, 255);
		palette.ok = wxColour(22, 150, 104);
		palette.warn = wxColour(178, 116, 0);
		palette.bad = wxColour(208, 40, 58);
	}
	else {
		palette.window = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW);
		palette.panel = wxSystemSettings::GetColour(wxSYS_COLOUR_3DFACE);
		palette.raised = palette.window;
		palette.text = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT);
		palette.accent = wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHT);
		palette.accent_text = wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHTTEXT);
		palette.border = wxSystemSettings::GetColour(wxSYS_COLOUR_3DSHADOW);
		palette.dim = wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT);
		palette.hover = theme::Blend(palette.window, palette.accent, .12);
		palette.accent_soft = theme::Blend(palette.window, palette.accent, .25);
		palette.ok = wxColour(0, 130, 60);
		palette.warn = wxColour(170, 100, 0);
		palette.bad = wxColour(200, 0, 0);
	}
	// White on top of the bright accent of the dark theme is hard to read
	palette.primary = kind == DARK ? wxColour(92, 107, 238) : palette.accent;
	palette.primary_text = kind == CLASSIC ? palette.accent_text : *wxWHITE;
	return palette;
}

void SetPalette() {
	palette = MakePalette(kind);
	libresrc_set_icon_style(kind != CLASSIC,
		kind == DARK ? wxColour(208, 214, 226) : wxColour(66, 74, 92), palette.accent, palette.panel);
}

/// Change the colours which still have the value one of the themes gave them
void SetOptions() {
	for (auto const& opt : themed) {
		auto value = OPT_SET(opt.name);
		auto current = value->GetColor();
		bool untouched = false;
		for (auto preset : opt.value)
			untouched = untouched || current == agi::Color(preset);
		if (untouched && current != agi::Color(opt.value[kind]))
			value->SetColor(agi::Color(opt.value[kind]));
	}
}

#ifdef __WXMSW__
class DarkSettings final : public wxDarkModeSettings {
	wxColour GetColour(wxSystemColour index) override {
		switch (index) {
			case wxSYS_COLOUR_BTNFACE:
			case wxSYS_COLOUR_MENUBAR:
			case wxSYS_COLOUR_ACTIVECAPTION:
			case wxSYS_COLOUR_INACTIVECAPTION:
				return palette.panel;
			case wxSYS_COLOUR_WINDOW:
			case wxSYS_COLOUR_LISTBOX:
				return palette.window;
			case wxSYS_COLOUR_MENU:
			case wxSYS_COLOUR_INFOBK:
				return palette.raised;
			case wxSYS_COLOUR_WINDOWTEXT:
			case wxSYS_COLOUR_BTNTEXT:
			case wxSYS_COLOUR_MENUTEXT:
			case wxSYS_COLOUR_LISTBOXTEXT:
			case wxSYS_COLOUR_CAPTIONTEXT:
			case wxSYS_COLOUR_INFOTEXT:
				return palette.text;
			case wxSYS_COLOUR_GRAYTEXT:
			case wxSYS_COLOUR_INACTIVECAPTIONTEXT:
				return palette.dim;
			default:
				return wxDarkModeSettings::GetColour(index);
		}
	}
};
#endif
}

namespace theme {
Palette GetPalette(std::string const& name) { return MakePalette(ParseKind(name)); }

bool HasDark() {
#ifdef __WXMSW__
	// The same conditions as in wxWidgets: Windows 10 version 1903 and some
	// functions which the system only exports by number
	static const bool result = [] {
		if (!wxCheckOsVersion(10, 0, 18362)) return false;
		auto dll = LoadLibraryW(L"uxtheme.dll");
		for (int number : {104, 132, 133, 135, 136})
			if (!dll || !GetProcAddress(dll, MAKEINTRESOURCEA(number))) return false;
		return true;
	}();
	return result;
#else
	return true;
#endif
}

void Use(std::string const& name) {
	kind = ParseKind(name);
	SetPalette();
}

void Init() {
	auto name = OPT_GET("App/Theme")->GetString();
#ifdef __WXMSW__
	if (!OPT_GET("App/Theme Chosen")->GetBool()) {
		// Like the other programs on this computer
		name = HasDark() && wxSystemSettings::GetAppearance().AreAppsDark() ? "dark" : "light";
		OPT_SET("App/Theme")->SetString(name);
		OPT_SET("App/Theme Chosen")->SetBool(true);
		try {
			config::opt->Flush();
		}
		catch (agi::Exception const&) { /* asks again the next time */ }
	}
#endif
	kind = ParseKind(name);
	SetPalette();
	SetOptions();

#ifdef __WXMSW__
	// The native controls only follow after a restart
	if (kind == DARK && !wxTheApp->MSWEnableDarkMode(wxApp::DarkMode_Always, new DarkSettings)) {
		// Too old for dark controls, and half of a dark window is worse than none
		kind = LIGHT;
		SetPalette();
		SetOptions();
	}
#endif

	InitSkin();

	static agi::signal::Connection slot = OPT_SUB("App/Theme", [](agi::OptionValue const& opt) {
		kind = ParseKind(opt.GetString());
		SetPalette();
		SetOptions();
	});
}

bool IsModern() { return kind != CLASSIC; }
bool IsDark() { return kind == DARK; }
Palette const& Get() { return palette; }

wxColour Blend(wxColour const& a, wxColour const& b, double t) {
	auto mix = [=](int x, int y) { return static_cast<unsigned char>(x + (y - x) * t + .5); };
	return wxColour(mix(a.Red(), b.Red()), mix(a.Green(), b.Green()), mix(a.Blue(), b.Blue()));
}

TagKind GetTagKind(std::string_view name) {
	static const std::map<std::string_view, TagKind> kinds = [] {
		std::map<std::string_view, TagKind> map;
		for (auto n : {"pos", "move", "mover", "moves3", "moves4", "movevc", "org", "an", "a", "clip", "iclip", "jitter", "z", "ortho", "lua"})
			map[n] = TAG_POSITION;
		for (auto n : {"fs", "fsc", "fscx", "fscy", "fsp", "fsvp", "fr", "frx", "fry", "frz", "frs", "fax", "fay", "fn", "b", "i", "u", "s", "distort", "rnd", "rndx", "rndy", "rndz", "rnds", "p", "pbo", "q", "r", "fe"})
			map[n] = TAG_SHAPE;
		for (auto n : {"c", "1c", "2c", "3c", "4c", "alpha", "1a", "2a", "3a", "4a", "1vc", "2vc", "3vc", "4vc", "1va", "2va", "3va", "4va", "1img", "2img", "3img", "4img"})
			map[n] = TAG_COLOUR;
		for (auto n : {"bord", "xbord", "ybord", "shad", "xshad", "yshad", "be", "blur", "xblur", "yblur"})
			map[n] = TAG_EDGE;
		for (auto n : {"t", "fad", "fade", "k", "kf", "K", "ko", "kt"})
			map[n] = TAG_TIME;
		return map;
	}();
	auto it = kinds.find(name);
	return it == kinds.end() ? TAG_OTHER : it->second;
}

wxColour GetTagColour(TagKind tag) {
	static const wxColour dark[] = {{104, 196, 255}, {186, 160, 255}, {255, 170, 120}, {240, 208, 110}, {120, 226, 170}};
	static const wxColour light[] = {{0, 110, 186}, {112, 66, 214}, {200, 84, 20}, {146, 104, 0}, {10, 130, 84}};
	return (kind == DARK ? dark : light)[tag];
}

void RoundRect(wxDC &dc, wxRect const& rect, int radius, wxColour const& fill, wxColour const& border, wxColour const& outside) {
	dc.SetPen(wxPen(border));
	dc.SetBrush(wxBrush(fill));
	dc.DrawRoundedRectangle(rect, radius);

	// GDI doesn't smooth the corners, so soften the steps by hand
	wxColour half = Blend(outside, border, .45);
	int r = radius * 3 / 10;
	if (r < 1) return;
	int x1 = rect.x, x2 = rect.GetRight(), y1 = rect.y, y2 = rect.GetBottom();
	dc.SetPen(wxPen(half));
	for (auto [x, sx] : {std::pair{x1, 1}, {x2, -1}})
		for (auto [y, sy] : {std::pair{y1, 1}, {y2, -1}}) {
			dc.DrawPoint(x + sx * r, y + sy * r);
			dc.DrawPoint(x, y + sy * (radius - 1));
			dc.DrawPoint(x + sx * (radius - 1), y);
		}
}

wxColour Behind(wxWindow const *window) {
	auto parent = window->GetParent();
	if (!IsModern()) return (parent ? parent : window)->GetBackgroundColour();
	for (; parent; parent = parent->IsTopLevel() ? nullptr : parent->GetParent())
		if (parent->UseBgCol()) return parent->GetBackgroundColour();
	return palette.panel;
}

namespace {
/// Keeps the content away from the frame
struct Group final : public wxStaticBox {
	Group(wxWindow *parent, wxString const& label) : wxStaticBox(parent, -1, label) { }
	void GetBordersForSizer(int *top, int *other) const override {
		wxStaticBox::GetBordersForSizer(top, other);
		if (!IsModern()) return;
		*top += FromDIP(5);
		*other += FromDIP(4);
	}
};
}

int ButtonGap(wxWindow const *window) { return IsModern() ? window->FromDIP(6) : 0; }

wxStaticBoxSizer *GroupBox(int orient, wxWindow *parent, wxString const& label) {
	return new wxStaticBoxSizer(new Group(parent, label), orient);
}

void Apply(wxWindow *window) {
	if (!IsModern()) return;
	window->SetBackgroundColour(palette.panel);
	window->SetForegroundColour(palette.text);
}
}
