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
/// @file fx_params.h
/// @brief Finds the things worth adjusting in template rows

#pragma once

#include "fx_engine.h"

#include <string>
#include <vector>

/// Something which can be adjusted in a list of template rows
struct FxParam {
	enum Type {
		COLOUR,
		SCALE,  ///< Percentage by which all numbers of that kind are multiplied
		OFFSET  ///< Milliseconds which are added to a time
	};

	Type type;
	std::string label; ///< Untranslated
	int number = 0;    ///< Shown after the label if there are several of them

	std::string colour;     ///< Original colour as BBGGRR
	std::string new_colour;
	double value = 0;       ///< Percentage or milliseconds
	double minimum = 0, maximum = 0;

	struct Spot {
		size_t row, pos, len;
		double base, base2; ///< base2 only for random ranges
	};
	std::vector<Spot> spots;

	bool IsChanged() const;
	void Reset();
	/// The same thing with the same original value?
	bool Matches(FxParam const& other) const;
};

std::vector<FxParam> FindFxParams(std::vector<FxRow> const& rows);
std::vector<FxRow> ApplyFxParams(std::vector<FxRow> rows, std::vector<FxParam> const& params);

/// Rotate the hue of a BBGGRR colour. Grey stays grey.
std::string RotateHue(std::string const& colour, double degrees);
