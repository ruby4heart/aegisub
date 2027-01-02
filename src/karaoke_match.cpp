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
/// @file karaoke_match.cpp
/// @brief Gives a translation the times of the words in the original

#include "karaoke_match.h"

#include "karaoke_split.h"
#include "karaoke_words.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <set>
#include <string_view>
#include <unordered_map>

namespace {
std::u32string Decode(std::string_view s) {
	std::u32string ret;
	for (size_t i = 0; i < s.size();) {
		unsigned char c = s[i++];
		int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
		char32_t ch = more ? c & (0x3F >> more) : c;
		while (more-- && i < s.size()) ch = (ch << 6) | (s[i++] & 0x3F);
		ret += ch;
	}
	return ret;
}

bool IsIdeograph(char32_t c) { return (c >= 0x3400 && c <= 0x9FFF) || c == U'々' || c >= 0x20000; }
bool IsKana(char32_t c) { return (c >= 0x3041 && c <= 0x3096) || (c >= 0x30A1 && c <= 0x30FA) || (c >= 0xFF66 && c <= 0xFF9D); }
/// Belongs to the kana in front of it
bool IsSmall(char32_t c) { return std::u32string_view(U"ぁぃぅぇぉゃゅょゎァィゥェォャュョヮー〜～").find(c) != std::u32string_view::npos; }
bool IsLatin(char32_t c) { return (c < 0x80 && isalnum(static_cast<int>(c))) || (c >= 0xC0 && c < 0x250 && c != 0xD7 && c != 0xF7); }
bool IsSung(char32_t c) { return IsIdeograph(c) || IsKana(c) || IsSmall(c) || IsLatin(c) || (c >= 0xAC00 && c < 0xD7A4); }

/// Text without tags and without what is only there to help with reading
std::u32string Visible(std::string const& text) {
	std::string plain;
	for (size_t i = 0; i < text.size(); ++i) {
		if (text[i] == '{') {
			auto end = text.find('}', i);
			if (end != text.npos) { i = end; continue; }
		}
		if (text[i] == '\\' && i + 1 < text.size() && (text[i + 1] == 'N' || text[i + 1] == 'n' || text[i + 1] == 'h')) {
			plain += ' ';
			++i;
			continue;
		}
		plain += text[i];
	}
	return Decode(plain);
}

struct Dictionary {
	struct Entry {
		double weight;
		std::vector<std::u32string> meanings;
	};
	std::unordered_map<char32_t, char32_t> simple;
	std::unordered_map<std::u32string, Entry> words;
	size_t longest = 0;

	/// The same character for everything which is only another way to write it
	char32_t Normal(char32_t c) const {
		if (c >= 0x30A1 && c <= 0x30F6) return c - 0x60;
		if (c >= 'A' && c <= 'Z') return c + 0x20;
		if (c == 0x2019) return '\'';
		auto it = simple.find(c);
		return it == simple.end() ? c : it->second;
	}
	std::u32string Normal(std::u32string text) const {
		for (size_t i = 0; i < text.size(); ++i) {
			if (text[i] == U'々' && i) text[i] = text[i - 1];
			text[i] = Normal(text[i]);
		}
		return text;
	}

	Dictionary() {
		for (auto row : karaoke_characters) {
			auto text = Decode(row);
			for (size_t i = 0; i + 1 < text.size(); i += 2) simple.emplace(text[i], text[i + 1]);
		}
		auto split = [&](std::u32string_view text) {
			std::vector<std::u32string> ret;
			while (true) {
				auto end = text.find(U',');
				ret.push_back(Normal(std::u32string(text.substr(0, end))));
				if (end == text.npos) return ret;
				text.remove_prefix(end + 1);
			}
		};
		for (auto row : karaoke_words) {
			auto text = Decode(row);
			auto middle = text.find(U'=');
			auto meanings = split(std::u32string_view(text).substr(middle + 1));
			for (auto& word : split(std::u32string_view(text).substr(0, middle))) {
				bool kanji = std::any_of(word.begin(), word.end(), IsIdeograph);
				double weight = kanji || IsLatin(word[0]) ? std::min(3.2, 1.8 + .5 * word.size()) : word.size() < 2 ? .35 : word.size() == 2 ? 1.3 : std::min(2.6, 1.1 + .4 * word.size());
				longest = std::max(longest, word.size());
				auto& entry = words[word];
				entry.weight = std::max(entry.weight, weight);
				entry.meanings.insert(entry.meanings.end(), meanings.begin(), meanings.end());
			}
		}
	}

	static Dictionary const& Get() {
		static Dictionary const dictionary;
		return dictionary;
	}
};

/// Romaji to hiragana, so that it can be found in the dictionary
std::u32string FromRomaji(std::u32string const& text) {
	static const std::unordered_map<std::string, std::u32string_view> table = {
		{"a", U"あ"}, {"i", U"い"}, {"u", U"う"}, {"e", U"え"}, {"o", U"お"},
		{"ka", U"か"}, {"ki", U"き"}, {"ku", U"く"}, {"ke", U"け"}, {"ko", U"こ"}, {"ga", U"が"}, {"gi", U"ぎ"}, {"gu", U"ぐ"}, {"ge", U"げ"}, {"go", U"ご"},
		{"sa", U"さ"}, {"shi", U"し"}, {"si", U"し"}, {"su", U"す"}, {"se", U"せ"}, {"so", U"そ"}, {"za", U"ざ"}, {"ji", U"じ"}, {"zi", U"じ"}, {"zu", U"ず"}, {"ze", U"ぜ"}, {"zo", U"ぞ"},
		{"ta", U"た"}, {"chi", U"ち"}, {"ti", U"ち"}, {"tsu", U"つ"}, {"tu", U"つ"}, {"te", U"て"}, {"to", U"と"}, {"da", U"だ"}, {"de", U"で"}, {"do", U"ど"},
		{"na", U"な"}, {"ni", U"に"}, {"nu", U"ぬ"}, {"ne", U"ね"}, {"no", U"の"}, {"ha", U"は"}, {"hi", U"ひ"}, {"fu", U"ふ"}, {"hu", U"ふ"}, {"he", U"へ"}, {"ho", U"ほ"},
		{"ba", U"ば"}, {"bi", U"び"}, {"bu", U"ぶ"}, {"be", U"べ"}, {"bo", U"ぼ"}, {"pa", U"ぱ"}, {"pi", U"ぴ"}, {"pu", U"ぷ"}, {"pe", U"ぺ"}, {"po", U"ぽ"},
		{"ma", U"ま"}, {"mi", U"み"}, {"mu", U"む"}, {"me", U"め"}, {"mo", U"も"}, {"ya", U"や"}, {"yu", U"ゆ"}, {"yo", U"よ"},
		{"ra", U"ら"}, {"ri", U"り"}, {"ru", U"る"}, {"re", U"れ"}, {"ro", U"ろ"}, {"wa", U"わ"}, {"wo", U"を"}, {"n", U"ん"}, {"m", U"ん"},
		{"kya", U"きゃ"}, {"kyu", U"きゅ"}, {"kyo", U"きょ"}, {"gya", U"ぎゃ"}, {"gyu", U"ぎゅ"}, {"gyo", U"ぎょ"}, {"sha", U"しゃ"}, {"shu", U"しゅ"}, {"sho", U"しょ"}, {"ja", U"じゃ"}, {"ju", U"じゅ"}, {"jo", U"じょ"},
		{"cha", U"ちゃ"}, {"chu", U"ちゅ"}, {"cho", U"ちょ"}, {"nya", U"にゃ"}, {"nyu", U"にゅ"}, {"nyo", U"にょ"}, {"hya", U"ひゃ"}, {"hyu", U"ひゅ"}, {"hyo", U"ひょ"},
		{"bya", U"びゃ"}, {"byu", U"びゅ"}, {"byo", U"びょ"}, {"mya", U"みゃ"}, {"myu", U"みゅ"}, {"myo", U"みょ"}, {"rya", U"りゃ"}, {"ryu", U"りゅ"}, {"ryo", U"りょ"}, {"fa", U"ふぁ"}, {"fi", U"ふぃ"}, {"fe", U"ふぇ"}, {"fo", U"ふぉ"}};
	std::string latin;
	for (char32_t c : text) {
		if (c >= 0x80) return U"";
		if (isalpha(static_cast<int>(c))) latin += static_cast<char>(tolower(static_cast<int>(c)));
	}
	std::u32string ret;
	for (size_t i = 0; i < latin.size();) {
		size_t length = std::min<size_t>(3, latin.size() - i);
		for (; length; --length)
			if (auto it = table.find(latin.substr(i, length)); it != table.end()) {
				ret += it->second;
				break;
			}
		if (length) { i += length; continue; }
		if (i + 1 < latin.size() && (latin[i] == latin[i + 1] || latin.compare(i, 3, "tch") == 0)) { ret += U'っ'; ++i; continue; }
		// It can be the end of a syllable like in "yatt" and "a", but otherwise it's another language
		if (i + 1 == latin.size() && i) return ret + U'っ';
		return U"";
	}
	return ret;
}

/// Everything the original consists of
struct Original {
	struct Char {
		char32_t c;      ///< As it is in the dictionary
		size_t syllable;
		int start, end;
		bool starts;     ///< Can something else start here?
		bool pause;      ///< Does a new phrase start here?
		bool word;       ///< Is there at least a blank in front of it?
	};
	std::vector<Char> chars;
	std::u32string text;
	std::vector<std::pair<int, int>> sung; ///< Times without the pauses
	bool pauses = false;

	Original(std::vector<SungSyllable> const& syllables) {
		auto const& dictionary = Dictionary::Get();
		std::vector<std::u32string> texts;
		bool kana = false;
		for (auto const& syllable : syllables) {
			auto visible = Visible(syllable.text);
			// Furigana
			if (auto bar = visible.find_first_of(U"|｜"); bar != visible.npos) visible.resize(bar);
			kana = kana || std::any_of(visible.begin(), visible.end(), [](char32_t c) { return IsKana(c) || IsIdeograph(c); });
			texts.push_back(std::move(visible));
		}
		// Only if it can be nothing else
		bool is_romaji = !kana && std::all_of(texts.begin(), texts.end(), [](std::u32string const& text) {
			return std::none_of(text.begin(), text.end(), IsLatin) || !FromRomaji(text).empty();
		});
		bool pause = false, blank = false;
		int last_end = -1;
		for (size_t i = 0; i < syllables.size(); ++i) {
			auto const& visible = texts[i];
			int start = syllables[i].start, end = syllables[i].end;
			bool same = visible == U"#" || visible == U"＃";
			size_t count = std::count_if(visible.begin(), visible.end(), IsSung);
			if (!count && !same) {
				if (!visible.empty() || end - start >= 100) pause = true;
				continue;
			}
			if (end <= start) end = start + 10;
			if (last_end >= 0 && start - last_end >= 100) pause = true;
			if (sung.empty() || sung.back().second < start) sung.emplace_back(start, end);
			else sung.back().second = std::max(sung.back().second, end);
			last_end = end;
			if (same) {
				// The same character is sung with several notes
				if (!chars.empty()) chars.back().end = end;
				continue;
			}

			std::u32string romaji;
			if (is_romaji) romaji = FromRomaji(visible);
			auto const& wanted = romaji.empty() ? visible : romaji;
			size_t beats = 0, beat = 0;
			bool word = false;
			auto is_start = [&](size_t n) {
				char32_t c = wanted[n];
				if (IsLatin(c)) return !word;
				return IsSung(c) && !IsSmall(c);
			};
			for (size_t n = 0; n < wanted.size(); ++n) beats += is_start(n), word = IsLatin(wanted[n]);
			beats = std::max<size_t>(beats, 1);
			word = false;
			for (size_t n = 0; n < wanted.size(); ++n) {
				char32_t c = wanted[n];
				if (!IsSung(c)) {
					// What comes before the first character doesn't matter
					if (c == '\'' && word) text += c, chars.push_back({c, i, chars.back().start, chars.back().end, false, false, false});
					if (c == '\'') continue;
					// There is a blank after every word in other languages
					(kana || c != ' ' ? pause : blank) = true;
					word = false;
					continue;
				}
				bool starts = is_start(n);
				word = IsLatin(c);
				if (starts) ++beat;
				size_t at = beat ? beat - 1 : 0;
				auto normal = c == U'々' && !text.empty() ? text.back() : dictionary.Normal(c);
				text += normal;
				chars.push_back({normal, i, start + static_cast<int>((end - start) * at / beats), start + static_cast<int>((end - start) * (at + 1) / beats), starts || n == 0 || chars.empty(), pause && !chars.empty(), pause || blank});
				pauses = pauses || chars.back().pause;
				pause = blank = false;
			}
		}
	}

	/// How long something was sung until then
	int SungUntil(int time) const {
		int ret = 0;
		for (auto [start, end] : sung) ret += std::clamp(time, start, end) - start;
		return ret;
	}
	/// Where the singer stopped before a time
	int EndBefore(int time) const {
		for (size_t i = 0; i + 1 < sung.size(); ++i)
			if (sung[i].second < time && time <= sung[i + 1].first) return sung[i].second;
		return std::min(time, sung.back().second);
	}
};

/// Where a syllable of the translation can start
struct Place {
	int time;
	double cost;
	size_t character; ///< In the original, or npos in the middle of one
	bool pause;
};

struct Link {
	size_t from, to, other_from, other_to; ///< Characters of the original and of the translation
	double weight;
};

/// Words of the original whose meaning is somewhere in the translation
std::vector<Link> FindLinks(Original const& original, std::u32string const& other) {
	auto const& dictionary = Dictionary::Get();
	std::vector<Link> ret;
	auto const& text = original.text;
	auto add = [&](size_t from, size_t to, std::u32string const& meaning, double weight) {
		for (size_t at = 0; (at = other.find(meaning, at)) != other.npos; ++at) ret.push_back({from, to, at, at + meaning.size(), weight});
	};
	for (size_t i = 0; i < text.size();) {
		size_t length = std::min(dictionary.longest, text.size() - i);
		auto it = dictionary.words.end();
		for (; length; --length) {
			it = dictionary.words.find(text.substr(i, length));
			if (it == dictionary.words.end()) continue;
			// Other languages need whole words
			if (IsLatin(text[i]) && ((i && IsLatin(text[i - 1]) && !original.chars[i].word) || (i + length < text.size() && IsLatin(text[i + length]) && !original.chars[i + length].word))) continue;
			break;
		}
		if (!length) {
			++i;
			continue;
		}
		size_t end = i + length;
		// The ending of a verb or an adjective belongs to it
		if (std::any_of(text.begin() + i, text.begin() + end, IsIdeograph)) {
			for (size_t more = 0; more < 4 && end < text.size() && IsKana(text[end]) && !original.chars[end].pause; ++more, ++end) {
				bool te = text[end] == U'で' && (text[end - 1] == U'ん' || text[end - 1] == U'い');
				if (!te && std::u32string_view(U"はがをにのともへで").find(text[end]) != std::u32string_view::npos) break;
			}
		}
		for (auto const& meaning : it->second.meanings) add(i, end, meaning, it->second.weight + .25 * (meaning.size() - 1));
		i += length;
	}
	// The same characters mean the same most of the time
	for (size_t i = 0; i < text.size(); ++i) {
		if (!IsIdeograph(text[i]) && !IsKana(text[i]) && !IsLatin(text[i])) continue;
		for (size_t j = 0; j < other.size(); ++j) {
			if (other[j] != text[i] || (i && j && other[j - 1] == text[i - 1])) continue;
			size_t length = 1;
			while (i + length < text.size() && j + length < other.size() && text[i + length] == other[j + length]) ++length;
			double each = IsIdeograph(text[i]) ? 1.6 : .7;
			if (IsLatin(text[i]) && length < 3) continue;
			ret.push_back({i, i + length, j, j + length, std::min(3.4, .5 + each * length)});
		}
	}
	// Only the whole word and not a part of it as well
	std::erase_if(ret, [&](Link const& a) {
		return std::any_of(ret.begin(), ret.end(), [&](Link const& b) {
			bool within = b.from <= a.from && a.to <= b.to && b.other_from <= a.other_from && a.other_to <= b.other_to;
			return &a != &b && within && b.weight >= a.weight && (b.other_to - b.other_from > a.other_to - a.other_from || (b.other_from == a.other_from && b.other_to == a.other_to && b.to - b.from > a.to - a.from));
		});
	});
	return ret;
}

KaraokeMatch Spread(std::vector<std::string> const& units, int start, int end) {
	KaraokeMatch ret;
	ret.doubtful = true;
	auto durations = EvenDurations(units, std::max(0, end - start), true);
	for (size_t i = 0; i < units.size(); ++i) {
		ret.syllables.push_back({units[i], start, start + durations[i]});
		start += durations[i];
	}
	return ret;
}

std::string WithoutKaraoke(std::string const& text) {
	std::string ret;
	for (size_t i = 0; i < text.size();) {
		if (text[i] != '{') {
			ret += text[i++];
			continue;
		}
		auto end = text.find('}', i);
		if (end == text.npos) return ret + text.substr(i);
		auto block = text.substr(i + 1, end - i - 1);
		for (size_t at = 0; (at = block.find('\\', at)) != block.npos;) {
			size_t k = at + 1;
			if (k < block.size() && (block[k] | 0x20) == 'k') {
				++k;
				if (k < block.size() && (block[k] == 'f' || block[k] == 'o' || block[k] == 't')) ++k;
				size_t digits = k;
				while (k < block.size() && (isdigit(static_cast<unsigned char>(block[k])) || block[k] == '.')) ++k;
				if (k > digits) {
					block.erase(at, k - at);
					continue;
				}
			}
			++at;
		}
		if (!block.empty()) ret += "{" + block + "}";
		i = end + 1;
	}
	return ret;
}

/// Something between two words
bool IsBreak(std::string const& syllable, bool at_end) {
	auto text = Visible(syllable);
	if (text.empty()) return false;
	return !IsSung(at_end ? text.back() : text.front());
}
}

KaraokeMatch SpreadKaraoke(std::vector<SungSyllable> const& syllables, std::string const& translation) {
	Original original(syllables);
	auto units = SplitSyllables(WithoutKaraoke(translation));
	if (original.sung.empty()) return Spread(units, syllables.empty() ? 0 : syllables.front().start, syllables.empty() ? 0 : syllables.back().end);
	return Spread(units, original.sung.front().first, original.sung.back().second);
}

KaraokeMatch MatchKaraoke(std::vector<SungSyllable> const& syllables, std::string const& translation, std::map<size_t, int> const& fixed) {
	auto const& dictionary = Dictionary::Get();
	Original original(syllables);
	auto units = SplitSyllables(WithoutKaraoke(translation));
	if (units.empty()) return {};
	if (original.sung.empty()) return SpreadKaraoke(syllables, translation);
	const int first = original.sung.front().first, last = original.sung.back().second;
	const size_t count = units.size(), npos = std::string::npos;

	// The characters of the translation and which syllable they belong to
	std::u32string other;
	std::vector<size_t> unit_of;
	std::vector<bool> unit_starts;
	std::vector<bool> breaks(count + 1);
	bool any_break = false;
	for (size_t i = 0; i < count; ++i) {
		auto text = Visible(units[i]);
		bool begin = true;
		for (char32_t c : text) {
			if (!IsSung(c) && c != '\'') continue;
			other += dictionary.Normal(c);
			unit_of.push_back(i);
			unit_starts.push_back(begin);
			begin = false;
		}
		if (i && (IsBreak(units[i - 1], true) || IsBreak(units[i], false))) breaks[i] = any_break = true;
	}

	// The same for the original
	std::vector<Place> places;
	for (size_t i = 0; i < original.chars.size(); ++i) {
		auto const& c = original.chars[i];
		if (!c.starts) continue;
		bool inside = i && original.chars[i - 1].syllable == c.syllable;
		double cost = inside ? .12 : 0;
		// Particles are sung with the word in front of them
		if (i && !c.pause && std::u32string_view(U"はがをにのともへでんっ").find(c.c) != std::u32string_view::npos) cost += IsIdeograph(original.chars[i - 1].c) || c.c == U'ん' || c.c == U'っ' ? .25 : .08;
		if (IsIdeograph(c.c) && (!i || !IsIdeograph(original.chars[i - 1].c))) cost -= .12;
		places.push_back({c.start, cost, i, c.pause});
	}
	// More places between them, for long syllables and if there aren't enough
	auto divide = [&](int parts, double cost, int shortest) {
		for (size_t i = 0; i < original.chars.size(); ++i) {
			auto const& c = original.chars[i];
			if (!c.starts && i) continue;
			for (int n = 1; n < parts; ++n)
				if ((c.end - c.start) / parts >= shortest) places.push_back({c.start + (c.end - c.start) * n / parts, cost, npos, false});
		}
	};
	divide(2, .45, 120);
	divide(3, .55, 120);
	divide(4, .6, 140);
	for (int parts = 2; places.size() < count * 2 && parts < 40; ++parts) divide(parts, .8, 20);
	std::set<int> chosen;
	for (auto [n, time] : fixed)
		if (n < count) chosen.insert(std::clamp(time, 0, last - 10)), places.push_back({std::clamp(time, 0, last - 10), 0, npos, false});
	std::stable_sort(places.begin(), places.end(), [](Place const& a, Place const& b) { return a.time != b.time ? a.time < b.time : (a.character != npos) > (b.character != npos); });
	places.erase(std::unique(places.begin(), places.end(), [](Place const& a, Place const& b) { return a.time == b.time || (a.character == npos && b.character == npos && b.time - a.time < 10); }), places.end());
	// Hundredths of seconds are all the file has, and what people chose has to be there
	for (int time : chosen)
		if (std::none_of(places.begin(), places.end(), [=](Place const& place) { return place.time == time; }))
			places.insert(std::find_if(places.begin(), places.end(), [=](Place const& place) { return place.time > time; }), {time, 0, npos, false});
	if (places.size() < count) return Spread(units, first, last);

	std::vector<size_t> place_of(original.chars.size() + 1, npos);
	for (size_t i = 0; i < places.size(); ++i)
		if (places[i].character != npos) place_of[places[i].character] = i;

	// What is won if a syllable starts at a place
	auto links = FindLinks(original, other);
	std::vector<std::vector<double>> starts(count, std::vector<double>(places.size())), ends = starts;
	for (auto const& link : links) {
		if (!unit_starts[link.other_from]) continue;
		size_t unit = unit_of[link.other_from], place = place_of[link.from];
		if (place != npos) starts[unit][place] = std::max(starts[unit][place], link.weight);
		if (link.other_to >= other.size() || !unit_starts[link.other_to]) continue;
		size_t to = link.to;
		while (to < original.chars.size() && place_of[to] == npos) ++to;
		if (to < original.chars.size()) ends[unit_of[link.other_to]][place_of[to]] = std::max(ends[unit_of[link.other_to]][place_of[to]], link.weight * .45);
	}

	auto weights = SyllableWeights(units);
	double total = std::accumulate(weights.begin(), weights.end(), 0.);
	const int length = original.SungUntil(last);
	std::vector<double> expected;
	for (double weight : weights) expected.push_back(std::max(20., length * weight / total));
	std::vector<int> sung;
	for (auto const& place : places) sung.push_back(original.SungUntil(place.time));
	sung.push_back(length);

	constexpr double none = -1e18;
	std::vector<std::vector<double>> best(count, std::vector<double>(places.size(), none));
	std::vector<std::vector<size_t>> from(count, std::vector<size_t>(places.size()));
	auto value = [&](size_t unit, size_t place) {
		if (auto it = fixed.find(unit); it != fixed.end() && places[place].time != std::clamp(it->second, 0, last - 10)) return none;
		double ret = starts[unit][place] + ends[unit][place] - places[place].cost;
		if (breaks[unit]) ret += places[place].pause ? 1.6 : original.pauses ? -.5 : 0;
		else if (places[place].pause && unit) ret -= any_break ? .6 : 0;
		return ret;
	};
	auto spend = [&](size_t unit, size_t place, size_t next) {
		double ratio = std::log(std::max(5, sung[next] - sung[place]) / expected[unit]);
		if (ratio < 0) return 1.15 * ratio * ratio;
		// The last syllable before a pause is often a long one
		bool held = next == places.size() || places[next].pause;
		return (held ? .45 : .8) * ratio * ratio;
	};
	for (size_t place = 0; place < places.size(); ++place) {
		// It starts together with the song, unless somebody wants something else
		double late = sung[place] / expected[0];
		best[0][place] = value(0, place) - (fixed.count(0) ? 0 : 2.5 * late);
	}
	for (size_t unit = 1; unit < count; ++unit)
		for (size_t place = unit; place < places.size(); ++place) {
			double here = value(unit, place);
			if (here <= none / 2) continue;
			for (size_t before = unit - 1; before < place; ++before) {
				if (best[unit - 1][before] <= none / 2) continue;
				double sum = best[unit - 1][before] + here - spend(unit - 1, before, place);
				if (sum > best[unit][place]) best[unit][place] = sum, from[unit][place] = before;
			}
		}
	size_t end = npos;
	double highest = none;
	for (size_t place = count - 1; place < places.size(); ++place) {
		if (best[count - 1][place] <= none / 2) continue;
		double sum = best[count - 1][place] - spend(count - 1, place, places.size());
		if (sum > highest) highest = sum, end = place;
	}
	if (end == npos) return fixed.empty() ? Spread(units, first, last) : MatchKaraoke(syllables, translation);

	std::vector<size_t> result(count);
	for (size_t unit = count; unit-- > 0; end = from[unit][end]) result[unit] = end;

	KaraokeMatch ret;
	for (size_t i = 0; i < count; ++i) {
		int start = places[result[i]].time, stop = i + 1 < count ? places[result[i + 1]].time : last;
		ret.syllables.push_back({units[i], start, std::max(start + 10, original.EndBefore(stop)), -1, fixed.count(i) > 0});
		if (ret.syllables.back().end > stop) ret.syllables.back().end = stop;
	}

	// Which words got their time?
	std::stable_sort(links.begin(), links.end(), [](Link const& a, Link const& b) { return a.weight > b.weight; });
	std::vector<bool> taken(syllables.size());
	size_t found = 0;
	for (auto const& link : links) {
		if (link.weight < 1 || !unit_starts[link.other_from]) continue;
		size_t unit = unit_of[link.other_from], stop = unit_of[link.other_to - 1] + 1;
		if (places[result[unit]].character != link.from) continue;
		size_t syllable = original.chars[link.from].syllable, syllable_end = original.chars[link.to - 1].syllable + 1;
		bool free = true;
		for (size_t i = unit; i < stop; ++i) free = free && ret.syllables[i].word < 0;
		for (size_t i = syllable; i < syllable_end; ++i) free = free && !taken[i];
		if (!free) continue;
		for (size_t i = unit; i < stop; ++i) ret.syllables[i].word = static_cast<int>(ret.words.size());
		for (size_t i = syllable; i < syllable_end; ++i) taken[i] = true;
		ret.words.push_back({syllable, syllable_end, unit, stop});
		found += stop - unit;
	}
	ret.doubtful = count > 4 && found < 1;
	return ret;
}

std::string MakeKaraoke(KaraokeMatch const& match, const char *tag) {
	std::vector<std::string> texts;
	std::vector<int> durations;
	int time = match.syllables.empty() ? 0 : match.syllables.front().start, lead = time;
	for (auto const& syllable : match.syllables) {
		if (syllable.start > time) texts.emplace_back(), durations.push_back(syllable.start - time);
		texts.push_back(syllable.text);
		durations.push_back(syllable.end - syllable.start);
		time = syllable.end;
	}
	return MakeKaraoke(texts, durations, lead, tag);
}

bool HasKana(std::string const& text) {
	auto visible = Visible(text);
	return std::any_of(visible.begin(), visible.end(), IsKana);
}

bool IsChinese(std::string const& text) {
	auto visible = Visible(text);
	return std::any_of(visible.begin(), visible.end(), IsIdeograph) && std::none_of(visible.begin(), visible.end(), IsKana);
}
