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
/// @file fx_title.h
/// @brief Shows the name of the song and who sings it, before the first sentence

#pragma once

#include <string>
#include <vector>

class AssStyle;

/// What is shown, and how
struct FxTitle {
	std::string design = "simple";
	std::string title, artist, more; ///< UTF-8, without any codes
	std::string accent;              ///< BBGGRR, empty for what suits the design
	int seconds = 0;                 ///< 0 for what fits

	bool operator==(FxTitle const&) const = default;
	bool IsEmpty() const { return title.empty() && artist.empty() && more.empty(); }
	std::string Write() const;
	static FxTitle Read(std::string const& text);

	std::string GetAccent() const;

	/// Names of all designs
	static std::vector<std::string> Designs();
	/// Part of the picture where the design is, from 0 to 1
	struct View { double x, y, width; };
	View GetView(int width, int height) const;

	/// Get the name of the song and the singer out of a file name
	static FxTitle Guess(std::string const& file);
};

struct FxTitleLine {
	int layer, start, end; ///< Milliseconds since the start of the title
	std::string text;
};

/// Name of the style and the actor of the lines
constexpr const char *fx_title_style = "FX-Title";
constexpr const char *fx_title_actor = "fx title";

/// Make the lines of a title. They only use what every renderer knows.
/// @param style Font and colours of the other subtitles
/// @param duration Milliseconds
std::vector<FxTitleLine> MakeTitle(FxTitle const& what, AssStyle const& style, int width, int height, int duration);

/// Style for these lines
AssStyle MakeTitleStyle(AssStyle const& style);
