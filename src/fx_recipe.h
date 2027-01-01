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
/// @file fx_recipe.h
/// @brief Puts pieces together to an effect

#pragma once

#include "fx_board.h"
#include "fx_engine.h"

#include <map>
#include <string>
#include <vector>

struct FxItem;

/// One piece and how it was adjusted
struct FxPiece {
	std::string id;      ///< Item of the effect library
	int strength = 1;    ///< 0: soft, 1: as it is, 2: strong
	std::map<std::string, std::string> colours; ///< Original and new ones as BBGGRR

	bool operator==(FxPiece const&) const = default;
	FxItem const *Item() const;
	std::vector<FxRow> Rows() const;
};

/// Where a piece belongs
FxPlace GetFxPlace(FxItem const& item);
/// Number of places for text it takes, 0 if it isn't about the text
int GetFxLength(FxItem const& item);
/// Do two pieces need the same place?
bool FxCollide(FxItem const& a, FxItem const& b);

/// Pieces which make one effect, from back to front
struct FxRecipe {
	std::vector<FxPiece> pieces;

	bool operator==(FxRecipe const&) const = default;
	/// Ids with + between them, every one may have ~strength and ~colours after it
	std::string Write() const;
	static FxRecipe Read(std::string const& text);

	/// Use a piece and take away everything which needs the same place
	/// @param instead Number of the piece it replaces or -1
	/// @return Its number
	int Put(FxPiece piece, int instead = -1);

	/// @param fill Show the plain text wherever no piece does
	/// @param quick For a line which is right before or after another one
	std::vector<FxRow> Rows(bool fill = true, bool quick = false) const;
};

/// Show the plain text in front of rows whenever none of these effects does
void FillFxRows(std::vector<FxRow>& rows, std::vector<FxItem const *> const& items, bool quick = false);
/// Make the bundled effects shorter, for a line which is right before or after another one
void HurryFxRows(std::vector<FxRow>& rows);

/// Change strength and colours of the rows of an effect
std::vector<FxRow> AdjustFxRows(std::vector<FxRow> rows, int strength, std::map<std::string, std::string> const& colours);

/// Put rows behind others. Pieces of the same template can need the same rows, which mustn't run twice.
void AddFxRows(std::vector<FxRow>& rows, std::vector<FxRow> more);
