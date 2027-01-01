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
#include "karaoke_split.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <functional>
#include <numeric>
#include <string_view>

namespace {
char32_t DecodeOne(std::string const& s, size_t& i) {
	unsigned char c = s[i++];
	if (c < 0x80) return c;
	int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
	char32_t ret = c & (0x3F >> more);
	while (more-- && i < s.size()) ret = (ret << 6) | (s[i++] & 0x3F);
	return ret;
}

enum Class { SPACE, PUNCT, LATIN, SMALL_KANA, KANA, IDEOGRAPH };

Class Classify(char32_t c) {
	if (c == ' ' || c == 0x3000 || c == '\t' || c == 0xA0) return SPACE;
	if (c < 0x80) return isalnum(static_cast<int>(c)) || c == '\'' ? LATIN : PUNCT;
	// Small kana, the prolonged sound mark and combining marks belong to the kana before them
	static constexpr std::u32string_view little = U"ぁぃぅぇぉゃゅょゎァィゥェォャュョヮー〜～";
	if (little.find(c) != little.npos) return SMALL_KANA;
	if ((c >= 0x3041 && c <= 0x30FF) || (c >= 0xFF66 && c <= 0xFF9D)) return KANA;
	if (c < 0x250) return LATIN;
	if ((c >= 0x2000 && c <= 0x2BFF) || (c >= 0x3001 && c <= 0x303F && c != 0x3005) || (c >= 0xFF00 && c <= 0xFF0F) || (c >= 0xFF1A && c <= 0xFF20) || (c >= 0xFF3B && c <= 0xFF40) || (c >= 0xFF5B && c <= 0xFF65)) return PUNCT;
	if (c < 0x1100) return LATIN;
	return IDEOGRAPH;
}

bool IsVowel(char32_t c) {
	static constexpr std::u32string_view vowels = U"aeiouyAEIOUYàáâãäåèéêëìíîïòóôõöùúûüýÿāēīōūĀĒĪŌŪ";
	return vowels.find(c) != vowels.npos;
}

struct Char {
	std::string text; ///< Including the tags in front of it
	char32_t c;
	Class cls;
};

/// Split a word at the consonants between its vowels
std::vector<size_t> LatinBreaks(std::vector<Char> const& chars, size_t start, size_t end) {
	std::vector<size_t> vowels;
	for (size_t i = start; i < end; ++i)
		if (IsVowel(chars[i].c) && (i == start || !IsVowel(chars[i - 1].c))) vowels.push_back(i);
	// A single e at the end isn't pronounced in English, but it is in romaji,
	// where nearly all syllables end with a vowel
	bool romaji = true;
	for (size_t i = start; i + 1 < end; ++i) {
		auto low = [&](size_t n) { return static_cast<char32_t>(tolower(static_cast<int>(chars[n].c & 0x7F))); };
		if (IsVowel(chars[i].c) || IsVowel(chars[i + 1].c)) continue;
		if (low(i) == low(i + 1) || low(i) == 'n' || (low(i) == 't' && low(i + 1) == 's') || (low(i + 1) == 'h' && (low(i) == 's' || low(i) == 'c'))) continue;
		romaji = false;
	}
	if (end > start && !IsVowel(chars[end - 1].c) && chars[end - 1].c != 'n') romaji = false;
	if (!romaji && vowels.size() > 1 && vowels.back() == end - 1 && (chars[end - 1].c | 0x20) == 'e') vowels.pop_back();

	std::vector<size_t> breaks;
	for (size_t v = 1; v < vowels.size(); ++v) {
		size_t first = vowels[v - 1];
		while (first < vowels[v] && IsVowel(chars[first].c)) ++first;
		size_t consonants = vowels[v] - first;
		size_t at = consonants <= 1 ? first : first + 1;
		// sh, ch, th, ts, ... aren't split
		if (consonants == 2) {
			auto a = chars[first].c | 0x20, b = chars[first + 1].c | 0x20;
			if (b == 'h' || b == 'r' || b == 'l' || (a == 't' && b == 's')) at = first;
		}
		breaks.push_back(at);
	}
	return breaks;
}
}

std::vector<std::string> SplitSyllables(std::string const& text) {
	std::vector<Char> chars;
	std::string pending;
	for (size_t i = 0; i < text.size();) {
		if (text[i] == '{') {
			size_t end = text.find('}', i);
			if (end != text.npos) {
				pending += text.substr(i, end + 1 - i);
				i = end + 1;
				continue;
			}
		}
		if (text[i] == '\\' && i + 1 < text.size() && (text[i + 1] == 'N' || text[i + 1] == 'n' || text[i + 1] == 'h')) {
			chars.push_back({pending + text.substr(i, 2), ' ', SPACE});
			pending.clear();
			i += 2;
			continue;
		}
		size_t start = i;
		char32_t c = DecodeOne(text, i);
		chars.push_back({pending + text.substr(start, i - start), c, Classify(c)});
		pending.clear();
	}

	std::vector<bool> starts(chars.size());
	bool have_one = false;
	for (size_t i = 0; i < chars.size();) {
		if (chars[i].cls == LATIN) {
			size_t end = i;
			while (end < chars.size() && chars[end].cls == LATIN) ++end;
			starts[i] = true;
			for (size_t at : LatinBreaks(chars, i, end)) starts[at] = true;
			i = end;
		}
		else {
			starts[i] = chars[i].cls == KANA || chars[i].cls == IDEOGRAPH || (chars[i].cls == SMALL_KANA && !have_one);
			// The nasal and the small tsu belong to the syllable in front as well
			if (have_one && starts[i] && (chars[i].c == U'っ' || chars[i].c == U'ッ')) starts[i] = false;
			++i;
		}
		have_one = true;
	}

	std::vector<std::string> ret;
	std::string before; // Punctuation in front of the first syllable
	for (size_t i = 0; i < chars.size(); ++i) {
		if (starts[i]) {
			// Opening brackets go with what comes after them
			ret.push_back(before + chars[i].text);
			before.clear();
		}
		else if (ret.empty() || (i + 1 < chars.size() && std::u32string_view(U"([{「『（【《“‘〈").find(chars[i].c) != std::u32string_view::npos && chars[i].cls == PUNCT))
			before += chars[i].text;
		else
			ret.back() += before + chars[i].text, before.clear();
	}
	if (!before.empty() || !pending.empty()) {
		if (ret.empty()) ret.emplace_back();
		ret.back() += before + pending;
	}
	return ret;
}

std::vector<double> SyllableWeights(std::vector<std::string> const& syllables) {
	std::vector<double> ret;
	for (auto const& syl : syllables) {
		double weight = 0;
		int letters = 0;
		for (size_t i = 0; i < syl.size();) {
			if (syl[i] == '{') {
				size_t end = syl.find('}', i);
				if (end != syl.npos) { i = end + 1; continue; }
			}
			char32_t c = DecodeOne(syl, i);
			switch (Classify(c)) {
				case KANA: weight += c == U'っ' || c == U'ッ' ? .6 : 1; break;
				case SMALL_KANA: weight += c == U'ー' ? .8 : .25; break;
				case IDEOGRAPH: weight += 1.4; break;
				case LATIN: ++letters; break;
				case PUNCT: weight += .15; break;
				case SPACE: weight += .1; break;
			}
		}
		ret.push_back(std::max(.3, weight + (letters ? .8 + .12 * letters : 0)));
	}
	return ret;
}

bool HasKaraoke(std::string const& text) {
	for (size_t i = 0; (i = text.find('\\', i)) != text.npos; ++i) {
		size_t k = i + 1;
		if (k < text.size() && (text[k] == 'k' || text[k] == 'K')) {
			++k;
			if (k < text.size() && (text[k] == 'f' || text[k] == 'o' || text[k] == 't')) ++k;
			if (k < text.size() && isdigit(static_cast<unsigned char>(text[k]))) return true;
		}
	}
	return false;
}

std::string MakeKaraoke(std::vector<std::string> const& syllables, std::vector<int> const& durations, int lead, const char *tag) {
	std::string ret;
	// Round the ends rather than the durations so that the errors don't add up
	int time = lead, last = (lead + 5) / 10;
	if (last > 0) ret = std::string("{") + tag + std::to_string(last) + "}";
	for (size_t i = 0; i < syllables.size(); ++i) {
		time += durations[i];
		int end = (time + 5) / 10;
		ret += std::string("{") + tag + std::to_string(end - last) + "}" + syllables[i];
		last = end;
	}
	return ret;
}

std::vector<int> EvenDurations(std::vector<std::string> const& syllables, int duration, bool weighted) {
	std::vector<double> weights = weighted ? SyllableWeights(syllables) : std::vector<double>(syllables.size(), 1.);
	double total = std::accumulate(weights.begin(), weights.end(), 0.), sum = 0;
	std::vector<int> ret;
	int last = 0;
	for (double w : weights) {
		sum += w;
		int end = static_cast<int>(std::lround(duration * sum / total));
		ret.push_back(end - last);
		last = end;
	}
	return ret;
}

SyllableTiming DetectSyllables(std::vector<float> const& samples, int sample_rate, std::vector<double> const& weights) {
	constexpr int step_ms = 10;
	const int hop = sample_rate * step_ms / 1000;
	const int count = static_cast<int>(weights.size());
	const int steps = hop ? static_cast<int>(samples.size()) / hop : 0;
	const int duration = sample_rate ? static_cast<int>(samples.size() * 1000. / sample_rate) : 0;

	SyllableTiming ret;
	auto fallback = [&] {
		double total = std::accumulate(weights.begin(), weights.end(), 0.), sum = 0;
		int last = 0;
		for (double w : weights) {
			sum += w;
			int end = static_cast<int>(duration * sum / total);
			ret.durations.push_back(end - last);
			last = end;
		}
		return ret;
	};
	if (count == 0) return ret;
	if (steps < count * 3 + 4) return fallback();

	// Loudness of some bands which matter for voices, 10 ms apart
	int size = 256;
	while (size < sample_rate * 25 / 1000) size *= 2;
	constexpr int band_count = 28;
	std::vector<int> edges;
	for (int b = 0; b <= band_count; ++b) {
		double mel = 2595 * std::log10(1 + 120 / 700.) + (2595 * std::log10(1 + 7500 / 700.) - 2595 * std::log10(1 + 120 / 700.)) * b / band_count;
		edges.push_back(std::max(b ? edges.back() + 1 : 1, static_cast<int>(700 * (std::pow(10, mel / 2595) - 1) * size / sample_rate)));
	}
	std::vector<std::vector<double>> bands(steps, std::vector<double>(band_count));
	std::vector<double> energy(steps);
	std::vector<std::complex<double>> fft(size);
	const double pi = std::acos(-1.);
	for (int s = 0; s < steps; ++s) {
		for (int i = 0; i < size; ++i) {
			long long at = static_cast<long long>(s) * hop + i - size / 2;
			double v = at >= 0 && at < static_cast<long long>(samples.size()) ? samples[at] : 0;
			fft[i] = v * (.5 - .5 * std::cos(2 * pi * i / size));
		}
		for (int i = 1, j = 0; i < size; ++i) {
			int bit = size >> 1;
			for (; j & bit; bit >>= 1) j ^= bit;
			j ^= bit;
			if (i < j) std::swap(fft[i], fft[j]);
		}
		for (int len = 2; len <= size; len <<= 1) {
			std::complex<double> turn = std::polar(1., -2 * pi / len);
			for (int i = 0; i < size; i += len) {
				std::complex<double> w = 1;
				for (int k = 0; k < len / 2; ++k) {
					auto a = fft[i + k], b = fft[i + k + len / 2] * w;
					fft[i + k] = a + b;
					fft[i + k + len / 2] = a - b;
					w *= turn;
				}
			}
		}
		for (int b = 0; b < band_count; ++b) {
			double sum = 0;
			for (int i = edges[b]; i < edges[b + 1] && i < size / 2; ++i) sum += std::norm(fft[i]);
			bands[s][b] = std::log10(1e-4 + sum / (edges[b + 1] - edges[b]));
			// Voices are mostly between 200 and 4000 Hz
			energy[s] += bands[s][b] * (b > 2 && b < 22 ? 1 : .3);
		}
	}

	// A new syllable is where many bands become louder at once, or where the
	// distribution of the loudness changes
	std::vector<double> onset(steps);
	for (int s = 2; s + 2 < steps; ++s) {
		double rise = 0, change = 0;
		for (int b = 0; b < band_count; ++b) {
			double d = (bands[s + 1][b] + bands[s + 2][b]) - (bands[s - 1][b] + bands[s - 2][b]);
			rise += std::max(0., d);
			change += std::fabs(d);
		}
		// Drums are over after a moment, but a new syllable stays different
		double lasting = 0;
		for (int b = 0; b < band_count; ++b) {
			double before = 0, after = 0;
			int n = 0;
			for (int d = 3; d <= 7; ++d) {
				if (s - d + 1 < 0 || s + d >= steps) break;
				before += bands[s - d + 1][b];
				after += bands[s + d][b];
				++n;
			}
			if (n) lasting += std::fabs(after - before) / n;
		}
		onset[s] = std::sqrt((rise + .35 * change) * lasting);
	}
	std::vector<double> flat(steps);
	for (int s = 0; s < steps; ++s) {
		std::vector<double> around(onset.begin() + std::max(0, s - 30), onset.begin() + std::min(steps, s + 31));
		std::nth_element(around.begin(), around.begin() + around.size() / 2, around.end());
		flat[s] = std::max(0., onset[s] - around[around.size() / 2]);
	}
	// Only the peaks count. There should be about as many real ones as there
	// are syllables, so compare them to the weakest one of those rather than to
	// the strongest, which may well be a drum.
	std::vector<double> peaks(steps), sizes;
	for (int s = 1; s + 1 < steps; ++s)
		if (flat[s] >= flat[s - 1] && flat[s] > flat[s + 1]) sizes.push_back(peaks[s] = flat[s]);
	std::sort(sizes.begin(), sizes.end(), std::greater<>());
	double typical = sizes.empty() ? 1 : std::max(1e-9, sizes[std::min<size_t>(sizes.size() - 1, count * 6 / 5)]);
	// Noise and steady tones have no syllables. In singing and music at least half of the peaks is much stronger.
	if (sizes.empty() || sizes[std::min<size_t>(sizes.size() - 1, count / 2)] < 3) return fallback();
	std::vector<double> score(steps);
	for (int s = 0; s < steps; ++s)
		for (int d = -1; d <= 1; ++d)
			if (s + d >= 0 && s + d < steps) score[s] = std::max(score[s], std::min(1.5, peaks[s + d] / typical) * (d ? .8 : 1));

	// Silence at the ends of the line
	std::vector<double> sorted = energy;
	std::sort(sorted.begin(), sorted.end());
	double quiet = sorted[steps / 20], loud = sorted[steps * 9 / 10];
	int first = 0, last = steps;
	if (loud - quiet > 6) {
		double limit = quiet + (loud - quiet) * .35;
		while (first < steps / 2 && energy[first] < limit) ++first;
		while (last > steps / 2 && energy[last - 1] < limit) --last;
		if (first < 6) first = 0;
	}
	if (last - first < count * 3) first = 0, last = steps;

	// Pick the ends of the syllables so that they are at strong onsets, but
	// also so that no syllable gets an unlikely duration
	double total = std::accumulate(weights.begin(), weights.end(), 0.);
	const int span = last - first;
	std::vector<double> expected;
	for (double w : weights) expected.push_back(std::max(3., span * w / total));
	constexpr double stiffness = .1;
	const double none = -1e18;
	std::vector<std::vector<double>> best(count, std::vector<double>(span + 1, none));
	std::vector<std::vector<int>> from(count, std::vector<int>(span + 1, 0));
	auto cost = [&](int syl, int length) {
		double r = std::log(length / expected[syl]);
		return stiffness * r * r;
	};
	for (int syl = 0; syl < count; ++syl) {
		int longest = std::min<int>(span, static_cast<int>(expected[syl] * 6) + 10);
		for (int end = syl + 1; end <= span; ++end) {
			if (syl == count - 1 && end != span) continue;
			double here = syl == count - 1 ? 0 : score[first + end];
			for (int length = 3; length <= std::min(longest, end); ++length) {
				int start = end - length;
				double before = syl == 0 ? (start == 0 ? 0 : none) : best[syl - 1][start];
				if (before <= none / 2) continue;
				double value = before + here - cost(syl, length);
				if (value > best[syl][end]) {
					best[syl][end] = value;
					from[syl][end] = start;
				}
			}
		}
	}
	if (best[count - 1][span] <= none / 2) return fallback();

	std::vector<int> ends(count);
	for (int syl = count - 1, end = span; syl >= 0; --syl) {
		ends[syl] = end;
		end = from[syl][end];
	}
	ret.lead = first * step_ms;
	int at = 0;
	for (int syl = 0; syl < count; ++syl) {
		ret.durations.push_back((ends[syl] - at) * step_ms);
		at = ends[syl];
	}
	// The last syllable takes the rest of the line
	ret.durations.back() += duration - ret.lead - at * step_ms;
	return ret;
}
