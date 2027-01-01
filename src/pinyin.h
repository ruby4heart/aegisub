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
/// @file pinyin.h
/// @brief Finds Chinese text which is typed the way it's spoken

#pragma once

#include <string>
#include <utility>
#include <vector>
#include <wx/string.h>

/// Text which can be searched by itself and by its pronunciation: "特效" is
/// found by 特, texiao, tx, texi and txiao
class SpokenText {
	struct Letter {
		wchar_t letter; ///< Lower case
		std::vector<const char *> const *readings;
	};
	std::vector<Letter> letters;
public:
	/// Letters which fit, as positions in the text
	typedef std::vector<size_t> Marks;

	SpokenText() = default;
	SpokenText(wxString const& text);

	/// @param words Lower case, separated by spaces. All of them have to be there.
	/// @param[out] marks Letters which were found
	/// @return 0 if it doesn't fit, otherwise more for better results, up to 100
	int Find(wxString const& words, Marks *marks = nullptr) const;
};
