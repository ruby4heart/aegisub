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
/// @file fx_gallery.h
/// @brief Shows the effect library as a grid of small animations

#pragma once

#include "fx_library.h"

#include <functional>
#include <list>
#include <unordered_map>
#include <vector>
#include <wx/bitmap.h>
#include <wx/image.h>
#include <wx/scrolwin.h>
#include <wx/timer.h>

/// Translated name of an item, e.g. "Star rain · Particles while sung 2"
wxString FxItemName(FxItem const& item);
/// Title with the number if there are several ones
wxString FxItemTitle(FxItem const& item);
wxString FxKindName(FxItem::Kind kind);
/// Where a piece belongs in the line
wxString FxPlacesName(FxItem const& item);
/// The picture which shows best what an effect does, if there is one
wxImage GetFxPicture(FxItem const& item);

class FxGallery final : public wxScrolled<wxWindow> {
public:
	std::function<void(FxItem const&)> on_select;   ///< Single click
	std::function<void(FxItem const&)> on_activate; ///< Double click
	std::function<void(FxItem const&, wxPoint)> on_menu;

	FxGallery(wxWindow *parent);
	void SetItems(std::vector<FxItem const *> new_items);
	/// Only show the names of the effects
	void SetSimple() { simple = true; }
	void SetEmptyText(wxString const& text) { empty_text = text; }
	void Select(std::string const& id);
	/// Forget the pictures of an item
	void Forget(std::string const& id);
	FxItem const *GetSelection() const { return selected; }

private:
	struct Strip {
		int still = 0; ///< Picture to show while it doesn't move
		wxImage image;
		/// Pictures in the size of the cards
		std::map<int, wxBitmap> scaled;
		int width = 0;
		std::list<std::string>::iterator age;
	};
	std::vector<FxItem const *> items;
	FxItem const *selected = nullptr;
	int hover = -1, frame = 0;
	bool simple = false;
	wxString empty_text;
	int columns = 1, card_width = 0, card_height = 0;
	std::unordered_map<std::string, Strip> strips;
	std::list<std::string> ages; ///< Most recently used first
	wxTimer timer;

	Strip& GetStrip(FxItem const& item);
	wxBitmap const& GetPicture(Strip& strip, int n, wxSize size);
	void Arrange();
	wxRect CardRect(int index) const;
	int Find(wxPoint pos) const;
	void OnPaint(wxPaintEvent&);
};
