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
/// @file pinyin.cpp
/// @see pinyin.h

#include "pinyin.h"

#include <algorithm>
#include <unordered_map>
#include <wx/tokenzr.h>

namespace {
struct { const char *reading, *letters; } const table[] = {
#include "pinyin_table.inc"
};

std::vector<const char *> const *Readings(wchar_t letter) {
	static const auto all = [] {
		std::unordered_map<wchar_t, std::vector<const char *>> ret;
		for (auto const& row : table) {
			std::wstring letters = wxString::FromUTF8(row.letters).ToStdWstring();
			for (auto c : letters) ret[c].push_back(row.reading);
		}
		return ret;
	}();
	if (letter < 0x3400) return nullptr;
	auto it = all.find(letter);
	return it == all.end() ? nullptr : &it->second;
}

bool IsSpace(wchar_t c) { return c == ' ' || c == L'\t' || c == 0x3000 || c == 0xB7 || c == '-' || c == '/' || c == '(' || c == ')'; }
}

SpokenText::SpokenText(wxString const& text) {
	std::wstring all = text.Lower().ToStdWstring();
	for (auto c : all) letters.push_back({c, Readings(c)});
}

int SpokenText::Find(wxString const& words, Marks *marks) const {
	int total = 0, count = 0;
	wxStringTokenizer parts(words, " ");
	while (parts.HasMoreTokens()) {
		auto word = parts.GetNextToken().ToStdWstring();
		Marks found;
		int spoken = 0;
		// Goes on with the letter i of the text and k of the word
		auto match = [&](auto& self, size_t i, size_t k) -> bool {
			if (k == word.size()) return true;
			while (i < letters.size() && !found.empty() && letters[i].letter != word[k] && IsSpace(letters[i].letter)) ++i;
			if (i == letters.size()) return false;
			auto const& letter = letters[i];
			found.push_back(i);
			if (letter.letter == word[k] && self(self, i + 1, k + 1)) return true;
			if (letter.readings && word[k] < 128) {
				for (auto reading : *letter.readings) {
					size_t n = 0;
					while (reading[n] && k + n < word.size() && static_cast<wchar_t>(reading[n]) == word[k + n]) ++n;
					for (; n > 0; --n) {
						++spoken;
						if (self(self, i + 1, k + n)) return true;
						--spoken;
					}
				}
			}
			found.pop_back();
			return false;
		};
		int best = 0;
		Marks best_marks;
		for (size_t i = 0; i < letters.size(); ++i) {
			found.clear();
			spoken = 0;
			if (!match(match, i, 0)) continue;
			bool begins = i == 0 || IsSpace(letters[i - 1].letter) || (letters[i].letter >= 0x80 && !spoken);
			int score = (i == 0 ? 60 : begins ? 45 : 25) + (spoken ? 0 : 20) + static_cast<int>(20 * found.size() / std::max<size_t>(1, letters.size()));
			if (score > best) best = score, best_marks = found;
		}
		if (!best) return 0;
		if (marks) marks->insert(marks->end(), best_marks.begin(), best_marks.end());
		total += best;
		++count;
	}
	return count ? std::max(1, std::min(100, total / count)) : 0;
}
