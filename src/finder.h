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
/// @file finder.h
/// @brief Search for functions, effects, sentences and files in one place

#pragma once

#include <functional>
#include <string>
#include <vector>
#include <wx/bmpbndl.h>
#include <wx/string.h>

namespace agi { struct Context; }
class SimpleView;
class wxWindow;

struct FinderItem {
	wxString title;
	wxString words;          ///< Other names for it
	wxString note;           ///< Shown at the right
	wxString group;
	wxBitmapBundle icon;
	std::string effect = {}; ///< Show the picture of an effect instead of the icon
	bool first = false;      ///< Show it before anything was typed
	int rank = 0;            ///< More for things which are wanted more often
	std::function<void ()> run = {};
};

/// Open the search. It closes itself as soon as something else is clicked.
void ShowFinder(wxWindow *parent, std::vector<FinderItem> items);

/// Everything which can be found in the simple mode
std::vector<FinderItem> MakeFinderItems(SimpleView& view);
/// Everything which can be found in the professional mode
std::vector<FinderItem> MakeFinderItems(agi::Context *c);
