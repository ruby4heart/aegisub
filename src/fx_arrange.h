// Copyright (c) 2027, the Aegisub FX contributors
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

/// @file fx_arrange.h
/// @brief Keeps lines which get an effect where they are shown without it

#pragma once

#include "fx_engine.h"

#include <string>
#include <vector>

/// Something which templates are going to be used on. Usually a whole line,
/// but lines with several rows have one of these for each.
struct FxPart {
	size_t line;       ///< Number of the event it comes from
	std::string event; ///< In ASS format, with margins that lead to the right place
	std::string style; ///< Name of its style
	std::string look;  ///< Style line if it needs a changed copy of the style

	bool SameStyle(FxPart const& other) const { return style == other.style && look == other.look; }
};

struct FxArrangement {
	std::vector<FxPart> parts;
	/// Changes of lines without an effect, which would fall onto the ones with an effect
	std::vector<FxEngine::Place> plain;
};

/// @param events Events in ASS format with their role in the effect field, see FxEngine::Arrange
FxArrangement ArrangeFx(FxEngine& engine, std::vector<std::string> const& styles, std::vector<std::string> const& events, FxEngine::Options const& options);

/// Style line with another name
std::string RenameStyle(std::string const& style, std::string const& name);

/// Text of all style lines and events as one script
std::string JoinScript(std::vector<std::string> const& styles, std::vector<std::string> const& events);
