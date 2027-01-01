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
/// @file fx_strips.h
/// @file fx_board.h
/// @brief Shows an effect as a jigsaw: what happens when, and where something is missing

#pragma once

#include "fx_widgets.h"

#include <functional>
#include <vector>
#include <wx/string.h>
#include <wx/timer.h>

/// Places for pieces. The first three are the text in the order of time.
enum class FxPlace { In, Sing, Out, Line, Extra };
constexpr int fx_place_count = 5;

wxString FxPlaceName(FxPlace place);
wxColour FxPlaceColour(FxPlace place);

class FxBoard final : public flat::Control {
public:
	struct Piece {
		FxPlace place = FxPlace::Extra; ///< The first one it takes
		int length = 1;                 ///< Number of places for text it takes
		int id = 0;                     ///< For the callbacks
		wxString name;
		bool enabled = true;
		bool trouble = false;           ///< Doesn't fit to the others
	};

	/// A piece or, if the id is -1, an empty place was clicked
	std::function<void (FxPlace place, int id)> on_select;
	std::function<void (int id)> on_remove;
	std::function<void (int id, wxPoint pos)> on_menu;

	FxBoard(wxWindow *parent, int width);
	/// Templates can have several pieces for the same place. All but the first
	/// one are shown in the last rows.
	/// @param taken Which of the first four places aren't empty, updated
	static void Fit(Piece& piece, bool (&taken)[4]);
	/// @param place Selected place
	/// @param id Selected piece or -1
	void Set(std::vector<Piece> pieces, FxPlace place, int id);
	/// Most pieces next to each other in the last rows
	static constexpr int columns = 3;

private:
	struct Cell {
		wxRect rect;
		FxPlace place;
		int piece = -1;           ///< Index
		int left = 0, right = 0, top = 0, bottom = 0; ///< 1 for a knob, -1 for a hole
	};
	std::vector<Piece> pieces;
	std::vector<Cell> cells;
	FxPlace place = FxPlace::In;
	int selected = -1, hover = -1, width, middle = 0;
	bool hover_cross = false;
	/// The piece which was just put there slides into its place
	int fresh = -1, slide = 0;
	wxTimer timer;

	int Arrange();
	wxRect Cross(Cell const& cell) const;
	int Find(wxPoint pos) const;
	void Paint(wxDC& dc) override;
	void Click(wxPoint pos) override;
	wxSize DoGetBestSize() const override;
};
