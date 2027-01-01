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
/// @file fx_library.h
/// @brief The collection of effects which the studio offers

#pragma once

#include "fx_engine.h"

#include <libaegisub/fs.h>

#include <memory>
#include <string>
#include <vector>

/// An effect of the library: either one part of a template or a whole one
struct FxItem {
	enum Phase { In, Sing, Out, Line, Whole };
	enum Kind { Text, Shape, Particle, Image };
	enum Origin { Bundled, Original, Mine };

	std::string id;
	std::string title;
	std::string source;       ///< Name of the file it comes from
	std::string note;         ///< What had to be repaired
	std::string like;         ///< Id of an item which only differs in numbers
	Phase phase = Whole;
	Kind kind = Text;
	Origin origin = Bundled;
	std::vector<std::string> tags;
	bool per_char = false;
	bool mod = false;         ///< Needs VSFilterMod
	bool random = false;
	bool heavy = false;       ///< Can need gigabytes of memory, so it's only previewed when asked for
	int index = 1, count = 1; ///< Number among the parts of the template with the same phase and kind
	int used = 1;             ///< Number of templates which contain it
	std::string style;        ///< Style the template was made with
	/// Times in which it shows the text by itself: i(n), s(ing), o(ut), l(ead-in,
	/// until the line starts), r(est, when the line is over), or - if it only
	/// adds something to the text. Measured by tools/fxlib.
	std::string places;
	/// 2: fits to everything, 1: the text jumps or can't be read for a moment, 0: doesn't work by itself
	int quality = 1;
	std::string recipe;       ///< Pieces it can be taken apart into, see FxRecipe
	std::vector<FxRow> rows;

	bool Shows(char place) const { return places.find(place) != places.npos; }
};

class FxLibrary {
	std::vector<std::unique_ptr<FxItem>> items;

	void Load(agi::fs::path const& file, FxItem::Origin origin);
	void WriteMine() const;

	FxLibrary();
public:
	static FxLibrary& Get();

	std::vector<std::unique_ptr<FxItem>> const& Items() const { return items; }
	FxItem const* Find(std::string const& id) const;

	/// Add an effect of the user, or replace the one with the same title
	FxItem const* SaveMine(FxItem item);
	void RemoveMine(std::string const& id);

	static agi::fs::path StripFile(std::string const& id);
	/// Get the preview images of an effect as a JPEG file, empty if there are none
	std::string GetStrip(std::string const& id) const;

private:
	struct Strip {
		uint32_t offset, size;
		size_t file; ///< Index in strip_files
	};
	std::vector<std::pair<std::string, Strip>> strips; ///< Sorted by id
	std::vector<agi::fs::path> strip_files;
	void LoadStrips(agi::fs::path const& path);
};
