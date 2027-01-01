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

/// @file theme.h
/// @brief Colours of the user interface

#pragma once

#include <string>
#include <string_view>
#include <wx/colour.h>
#include <wx/string.h>

class wxDC;
class wxRect;
class wxStaticBoxSizer;
class wxWindow;

namespace theme {
	struct Palette {
		wxColour window;      ///< Background of lists and text fields
		wxColour panel;       ///< Background of everything else
		wxColour raised;      ///< Cards and headers
		wxColour hover;       ///< Card below the mouse
		wxColour border;
		wxColour text;
		wxColour dim;         ///< Less important text
		wxColour accent;
		wxColour accent_text; ///< Text on top of accent
		wxColour accent_soft; ///< Background of selected things
		wxColour primary;     ///< Background of the most important button
		wxColour primary_text;
		wxColour ok;
		wxColour warn;
		wxColour bad;
	};

	/// Set everything up. Has to be called before the first window is created.
	void Init();
	/// Let the program paint the native controls (only for the modern themes)
	void InitSkin();

	/// Does the system have dark controls?
	bool HasDark();
	/// Ask for the theme and return its name
	std::string Choose(std::string const& current);
	/// Switch to the colours of a theme for the moment
	void Use(std::string const& name);
	/// Colours of a theme which doesn't have to be the active one
	Palette GetPalette(std::string const& name);

	/// False for the classic look
	bool IsModern();
	bool IsDark();
	Palette const& Get();

	/// a at t = 0, b at t = 1
	wxColour Blend(wxColour const& a, wxColour const& b, double t);

	/// Kinds of override tags which the edit box tells apart
	enum TagKind { TAG_POSITION, TAG_SHAPE, TAG_COLOUR, TAG_EDGE, TAG_TIME, TAG_KIND_COUNT, TAG_OTHER = TAG_KIND_COUNT };
	/// @param name Tag name without the backslash
	TagKind GetTagKind(std::string_view name);
	wxColour GetTagColour(TagKind kind);

	/// Draw a filled rectangle with smooth round corners
	void RoundRect(wxDC &dc, wxRect const& rect, int radius, wxColour const& fill, wxColour const& border, wxColour const& outside);

	/// Colour which shows through behind a window
	wxColour Behind(wxWindow const *window);

	/// Space between neighbouring buttons. The classic look doesn't have any.
	int ButtonGap(wxWindow const *window);

	/// Frame with a title around other controls
	wxStaticBoxSizer *GroupBox(int orient, wxWindow *parent, wxString const& label = wxString());

	/// Give a window without native look (plain panels, scrolled windows, ...) the colours of the theme
	void Apply(wxWindow *window);
}
