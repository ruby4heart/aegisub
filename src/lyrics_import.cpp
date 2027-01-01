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
/// @file lyrics_import.cpp
/// @see lyrics_import.h

#include "lyrics_import.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <map>
#include <regex>

namespace {
std::string Trim(std::string str) {
	// Including the space which is as wide as a Chinese character and the one which doesn't break
	static const std::string spaces[] = {" ", "\t", "\r", "\n", "\xE3\x80\x80", "\xC2\xA0", "\xEF\xBB\xBF", "\xE2\x80\x8B"};
	for (bool again = true; again;) {
		again = false;
		for (auto const& space : spaces) {
			if (str.starts_with(space)) str.erase(0, space.size()), again = true;
			if (str.ends_with(space)) str.resize(str.size() - space.size()), again = true;
		}
	}
	return str;
}

std::vector<std::string> SplitLines(std::string const& text) {
	std::vector<std::string> ret;
	std::string line;
	for (size_t i = 0; i <= text.size(); ++i) {
		if (i == text.size() || text[i] == '\n' || text[i] == '\r') {
			if (i < text.size() && text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') ++i;
			ret.push_back(Trim(line));
			line.clear();
		}
		else
			line += text[i];
	}
	return ret;
}

int Milliseconds(std::string const& hours, std::string const& minutes, std::string const& seconds, std::string fraction) {
	fraction = (fraction + "000").substr(0, 3);
	return ((atoi(hours.c_str()) * 60 + atoi(minutes.c_str())) * 60 + atoi(seconds.c_str())) * 1000 + atoi(fraction.c_str());
}

std::regex const& LrcTime() {
	static const std::regex re(R"([\[<](\d{1,3}):(\d{1,2})(?:[.:](\d{1,3}))?[\]>])");
	return re;
}

std::regex const& SrtTime() {
	static const std::regex re(R"((?:(\d+):)?(\d{1,2}):(\d{1,2})[,.](\d{1,3})\s*-+>\s*(?:(\d+):)?(\d{1,2}):(\d{1,2})[,.](\d{1,3}))");
	return re;
}

/// How much of a text is written in Chinese characters, kana, hangul or other letters
struct Script {
	int han = 0, kana = 0, hangul = 0, latin = 0;
	/// 0: nothing, 1: Chinese, 2: Japanese, 3: Korean, 4: Latin and everything else
	int Kind() const {
		if (kana) return 2;
		if (hangul) return 3;
		if (han) return 1;
		return latin ? 4 : 0;
	}
};

Script GetScript(std::string const& text) {
	Script ret;
	for (size_t i = 0; i < text.size();) {
		auto c = static_cast<unsigned char>(text[i]);
		int len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
		uint32_t code = len == 1 ? c : c & (0x7F >> len);
		for (int n = 1; n < len && i + n < text.size(); ++n) code = code << 6 | (static_cast<unsigned char>(text[i + n]) & 0x3F);
		i += len;
		if ((code >= 0x4E00 && code < 0xA000) || (code >= 0x3400 && code < 0x4DC0) || code >= 0x20000) ++ret.han;
		else if (code >= 0x3041 && code <= 0x30FE && code != 0x30FB) ++ret.kana;
		else if (code >= 0xAC00 && code < 0xD7B0) ++ret.hangul;
		else if ((code < 0x80 && isalpha(code)) || (code >= 0xC0 && code < 0x1000)) ++ret.latin;
	}
	return ret;
}

/// Time a sentence usually needs if nobody knows when it ends
int GuessLength(std::string const& text) {
	auto script = GetScript(text);
	return std::clamp(1200 + (script.han + script.kana + script.hangul) * 380 + script.latin * 90, 2000, 9000);
}

std::string WithoutTags(std::string const& text) {
	static const std::regex tags(R"(</?[a-zA-Z][^>]*>|\{[^}]*\})");
	return Trim(std::regex_replace(text, tags, ""));
}

Lyrics ParseLrc(std::vector<std::string> const& lines) {
	struct Entry { int start; std::string text; std::vector<std::pair<int, std::string>> words; };
	std::vector<Entry> entries;
	int offset = 0;
	static const std::regex offset_tag(R"(^\[offset:\s*([+-]?\d+)\s*\])", std::regex::icase), info_tag(R"(^\[[a-zA-Z#][a-zA-Z_]*:.*\]$)");
	std::smatch match;
	for (auto const& line : lines) {
		if (std::regex_search(line, match, offset_tag)) { offset = atoi(match[1].str().c_str()); continue; }
		if (std::regex_match(line, info_tag)) continue;

		// Times at the front are for the whole line, others for the words after them
		std::vector<int> starts;
		std::vector<std::pair<int, std::string>> words;
		std::string text, rest = line;
		while (std::regex_search(rest, match, LrcTime())) {
			int time = Milliseconds("0", match[1], match[2], match[3]);
			std::string before = match.prefix();
			if (Trim(before).empty() && text.empty() && words.empty() && line[line.size() - rest.size()] != '<' && match.str()[0] == '[')
				starts.push_back(time);
			else {
				if (!words.empty()) words.back().second += before;
				else if (!before.empty()) words.emplace_back(starts.empty() ? time : starts.back(), before);
				text += before;
				words.emplace_back(time, "");
			}
			rest = match.suffix();
		}
		if (!words.empty()) words.back().second += rest;
		text += rest;
		while (!words.empty() && Trim(words.front().second).empty()) words.erase(words.begin());
		if (starts.empty() && !words.empty()) starts.push_back(words.front().first);
		if (starts.size() != 1) words.clear();
		for (int start : starts) entries.push_back({start, Trim(text), words});
	}
	std::stable_sort(entries.begin(), entries.end(), [](Entry const& a, Entry const& b) { return a.start < b.start; });

	// Two lines with the same time are a sentence and its translation
	std::map<int, int> same;
	int filled = 0, pairs = 0;
	for (auto const& entry : entries)
		if (!entry.text.empty()) ++same[entry.start];
	for (auto const& [start, n] : same) ++filled, pairs += n == 2;
	Lyrics ret;
	ret.timed = true;
	ret.bilingual = pairs * 2 > filled;

	for (size_t i = 0; i < entries.size();) {
		size_t next = i + 1;
		while (next < entries.size() && entries[next].start == entries[i].start) ++next;
		std::vector<Entry const*> group;
		for (size_t n = i; n < next; ++n)
			if (!entries[n].text.empty()) group.push_back(&entries[n]);
		int start = std::max(0, entries[i].start - offset), limit = next < entries.size() ? std::max(0, entries[next].start - offset) : 1 << 30;
		i = next;
		if (group.empty()) continue;
		LyricLine line;
		line.start = start;
		line.text = group[0]->text;
		line.words = group[0]->words;
		for (auto& word : line.words) word.first = std::max(0, word.first - offset);
		for (size_t n = 1; n < group.size(); ++n) {
			if (ret.bilingual && n == 1) line.second = group[n]->text;
			else line.text += "\n" + group[n]->text;
		}
		int guess = GuessLength(line.text);
		// The last time of a line with words often only says when it ends
		if (!line.words.empty()) {
			if (Trim(line.words.back().second).empty() && line.words.size() > 1) {
				guess = line.words.back().first - start;
				line.words.pop_back();
			}
			else
				guess = std::max(guess, line.words.back().first - start + 600);
		}
		// People don't breathe exactly between the lines, so short gaps belong to the line before
		line.end = limit - start <= guess + 2500 && line.words.empty() ? limit : std::min(limit, start + guess);
		if (line.end > line.start) ret.lines.push_back(std::move(line));
	}
	return ret;
}

Lyrics ParseSrt(std::vector<std::string> const& lines) {
	Lyrics ret;
	ret.timed = true;
	std::vector<std::vector<std::string>> texts;
	std::smatch match;
	for (auto const& line : lines) {
		if (std::regex_search(line, match, SrtTime())) {
			// The line before is the number of this one
			if (!texts.empty() && !texts.back().empty() && texts.back().back().find_first_not_of("0123456789") == std::string::npos) texts.back().pop_back();
			LyricLine cue;
			cue.start = Milliseconds(match[1], match[2], match[3], match[4]);
			cue.end = Milliseconds(match[5], match[6], match[7], match[8]);
			ret.lines.push_back(cue);
			texts.emplace_back();
		}
		else if (!texts.empty())
			if (auto text = WithoutTags(line); !text.empty()) texts.back().push_back(text);
	}
	std::vector<std::string> all;
	int filled = 0;
	for (auto const& text : texts) {
		filled += !text.empty();
		if (text.size() == 2) all.insert(all.end(), text.begin(), text.end());
	}
	ret.bilingual = all.size() > static_cast<size_t>(filled) && LooksBilingual(all);
	for (size_t i = 0; i < texts.size(); ++i) {
		auto& line = ret.lines[i];
		for (size_t n = 0; n < texts[i].size(); ++n) {
			if (ret.bilingual && n == 1) line.second = texts[i][n];
			else line.text += (line.text.empty() ? "" : "\n") + texts[i][n];
		}
	}
	std::erase_if(ret.lines, [](LyricLine const& line) { return line.text.empty() || line.end <= line.start; });
	return ret;
}
}

bool LooksBilingual(std::vector<std::string> const& lines) {
	if (lines.size() < 4 || lines.size() % 2) return false;
	std::map<std::pair<int, int>, int> kinds;
	int pairs = 0, most = 0;
	for (size_t i = 0; i < lines.size() / 2; ++i) {
		std::pair kind(GetScript(lines[i * 2]).Kind(), GetScript(lines[i * 2 + 1]).Kind());
		// Japanese lines without kana look like Chinese ones
		if (kind.second == 1 && kind.first == 1) continue;
		++pairs;
		if (kind.first != kind.second) most = std::max(most, ++kinds[kind]);
	}
	return pairs > 1 && most * 10 >= pairs * 7;
}

bool HasLyricTimes(std::string const& text) {
	static const std::regex lrc(R"((^|\n)\s*\[\d{1,3}:\d{1,2}([.:]\d{1,3})?\])");
	auto begin = std::sregex_iterator(text.begin(), text.end(), lrc), end = std::sregex_iterator();
	return std::distance(begin, end) > 1 || std::regex_search(text, SrtTime());
}

Lyrics ParseLyrics(std::string const& text) {
	auto lines = SplitLines(text);
	if (HasLyricTimes(text)) {
		bool srt = std::any_of(lines.begin(), lines.end(), [](std::string const& line) { return line.find("->") != line.npos && std::regex_search(line, SrtTime()); });
		auto ret = srt ? ParseSrt(lines) : ParseLrc(lines);
		if (!ret.lines.empty()) return ret;
	}
	std::erase_if(lines, [](std::string const& line) { return line.empty(); });
	Lyrics ret;
	ret.bilingual = LooksBilingual(lines);
	for (size_t i = 0; i < lines.size(); ++i) {
		if (ret.bilingual && i % 2) ret.lines.back().second = lines[i];
		else ret.lines.push_back({0, 0, lines[i], "", {}});
	}
	return ret;
}
