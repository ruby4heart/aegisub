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
#include "fx_params.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace {
using sv = std::string_view;

bool IsHex(char c) { return isxdigit(static_cast<unsigned char>(c)); }
bool IsDigit(char c) { return c >= '0' && c <= '9'; }
bool IsName(char c) { return isalnum(static_cast<unsigned char>(c)) || c == '_'; }

/// Length of the number at pos, 0 if there is none
size_t NumberLength(sv text, size_t pos, bool sign) {
	size_t i = pos;
	if (sign && i < text.size() && text[i] == '-') ++i;
	size_t digits = i;
	while (i < text.size() && (IsDigit(text[i]) || text[i] == '.')) ++i;
	return i == digits || (i == digits + 1 && text[digits] == '.') ? 0 : i - pos;
}

double ToNumber(sv text) { return atof(std::string(text).c_str()); }

std::string FromNumber(double value) {
	char buf[32];
	snprintf(buf, sizeof buf, "%.3f", value);
	std::string ret = buf;
	while (ret.back() == '0') ret.pop_back();
	if (ret.back() == '.') ret.pop_back();
	return ret == "-0" ? "0" : ret;
}

bool StartsWith(sv text, size_t pos, sv what) { return text.substr(pos, what.size()) == what; }

/// Is pos in the parentheses of a \t tag?
bool InTransform(sv text, size_t pos) {
	size_t t = text.rfind("\\t(", pos);
	if (t == text.npos) return false;
	int depth = 0;
	for (size_t i = t; i < pos; ++i) {
		if (text[i] == '(') ++depth;
		if (text[i] == ')' && --depth == 0) return false;
	}
	return true;
}

class Finder {
	std::vector<FxParam> params;

	void Scale(const char *label, FxParam::Spot spot, double maximum = 300) {
		auto it = std::find_if(params.begin(), params.end(), [&](auto const& p) { return p.label == label; });
		if (it == params.end()) {
			FxParam param;
			param.type = FxParam::SCALE;
			param.label = label;
			param.value = 100;
			param.maximum = maximum;
			it = params.insert(params.end(), param);
		}
		it->spots.push_back(spot);
	}

	void Offset(const char *label, FxParam::Spot spot) {
		auto it = std::find_if(params.begin(), params.end(), [&](auto const& p) { return p.label == label; });
		if (it == params.end()) {
			FxParam param;
			param.type = FxParam::OFFSET;
			param.label = label;
			param.minimum = -2000;
			param.maximum = 2000;
			it = params.insert(params.end(), param);
		}
		it->spots.push_back(spot);
	}

	void Colour(sv text, size_t row, size_t pos, bool code) {
		// &HBBGGRR& or &HAABBGGRR
		size_t digits = 0;
		while (pos + 2 + digits < text.size() && IsHex(text[pos + 2 + digits])) ++digits;
		if (digits != 6 && digits != 8) return;
		size_t start = pos + 2 + (digits - 6);
		std::string value(text.substr(start, 6));
		for (char& c : value) c = toupper(static_cast<unsigned char>(c));

		const char *label = "Colour";
		if (!code) {
			size_t tag = text.rfind('\\', pos);
			sv name;
			if (tag != text.npos) {
				size_t end = tag + 1;
				while (end < pos && IsName(text[end])) ++end;
				name = text.substr(tag + 1, end - tag - 1);
			}
			bool changed = InTransform(text, pos);
			if (name == "c" || name == "1c") label = changed ? "Text colour (changes to)" : "Text colour";
			else if (name == "2c") label = "Second colour";
			else if (name == "3c") label = changed ? "Border colour (changes to)" : "Border colour";
			else if (name == "4c") label = "Shadow colour";
			else if (name.size() == 3 && name.substr(1) == "vc") label = "Gradient colour";
		}

		for (auto& param : params)
			if (param.type == FxParam::COLOUR && param.label == label && param.colour == value) {
				param.spots.push_back({row, start, 6, 0, 0});
				return;
			}
		FxParam param;
		param.type = FxParam::COLOUR;
		param.label = label;
		param.colour = param.new_colour = value;
		param.spots.push_back({row, start, 6, 0, 0});
		params.push_back(std::move(param));
	}

	/// Literal numbers directly after a tag
	void Tag(sv text, size_t row, size_t pos) {
		size_t end = pos + 1;
		while (end < text.size() && isalpha(static_cast<unsigned char>(text[end]))) ++end;
		sv name = text.substr(pos + 1, end - pos - 1);

		auto number = [&](const char *label, bool sign, size_t at, double maximum) {
			size_t len = NumberLength(text, at, sign);
			if (!len) return at;
			double value = ToNumber(text.substr(at, len));
			if (value != 0) Scale(label, {row, at, len, value, 0}, maximum);
			return at + len;
		};

		if (name == "blur" || name == "be") number("Blur", false, end, 400);
		else if (name == "bord" || name == "xbord" || name == "ybord") number("Border width", false, end, 400);
		else if (name == "shad" || name == "xshad" || name == "yshad") number("Shadow distance", true, end, 400);
		else if (name == "fscx" || name == "fscy" || name == "fsc") number("Size", false, end, 300);
		else if (name == "fr" || name == "frx" || name == "fry" || name == "frz") number("Rotation", true, end, 300);
		else if (name == "fad" && end < text.size() && text[end] == '(') {
			end = number("Fade time", false, end + 1, 300);
			if (end < text.size() && text[end] == ',') number("Fade time", false, end + 1, 300);
		}
	}

	/// Literal offset after a position variable: $center-50
	void Position(sv text, size_t row, size_t pos) {
		static constexpr sv names[] = {"center", "middle", "left", "right", "top", "bottom", "x", "y"};
		size_t end = pos + 1;
		while (end < text.size() && IsName(text[end])) ++end;
		sv name = text.substr(pos + 1, end - pos - 1);
		if (std::find(std::begin(names), std::end(names), name) == std::end(names) &&
			!(name.size() > 1 && (name[0] == 's' || name[0] == 'l') && std::find(std::begin(names), std::end(names), name.substr(1)) != std::end(names)))
			return;
		while (end < text.size() && text[end] == ' ') ++end;
		if (end + 1 >= text.size() || (text[end] != '+' && text[end] != '-')) return;
		size_t len = NumberLength(text, end + 1, false);
		if (!len) return;
		size_t after = end + 1 + len;
		if (after < text.size() && !strchr(",)! ", text[after])) return;
		Scale("Movement", {row, end + 1, len, ToNumber(text.substr(end + 1, len)), 0}, 400);
	}

	void Random(sv text, size_t row, size_t pos) {
		// Indexes of tables have to stay in range
		size_t before = text.find_last_not_of(' ', pos ? pos - 1 : 0);
		if (before != text.npos && before < pos && text[before] == '[') return;
		size_t start = pos + sv("math.random(").size();
		size_t len = NumberLength(text, start, true);
		if (!len || start + len >= text.size() || text[start + len] != ',') return;
		size_t start2 = start + len + 1;
		size_t len2 = NumberLength(text, start2, true);
		if (!len2 || start2 + len2 >= text.size() || text[start2 + len2] != ')') return;
		Scale("Randomness", {row, start, start2 + len2 - start, ToNumber(text.substr(start, len)), ToNumber(text.substr(start2, len2))}, 300);
	}

	void Retime(sv text, size_t row, size_t pos) {
		int depth = 0, arg = 0;
		bool quoted = false;
		for (size_t i = pos + 6; i < text.size(); ++i) {
			char c = text[i];
			if (c == '"') quoted = !quoted;
			if (quoted) continue;
			if (c == '(') ++depth;
			if (c == ')') --depth;
			if ((c == ',' && depth == 1) || depth == 0) {
				if (arg == 1) Offset("Start time", {row, i, 0, 0, 0});
				if (arg == 2) Offset("End time", {row, i, 0, 0, 0});
				++arg;
			}
			if (depth == 0) return;
		}
	}

	void Count(FxRow const& row, size_t index) {
		// "loop 20" is in the effect field, which gets row numbers from size on
		size_t loop = row.effect.find("loop ");
		if (loop != row.effect.npos) {
			size_t len = NumberLength(row.effect, loop + 5, false);
			double value = ToNumber(sv(row.effect).substr(loop + 5, len));
			if (len && value > 2) Scale("Amount", {index + effect_rows, loop + 5, len, value, 0}, 300);
		}
		for (size_t pos = 0; (pos = row.text.find("maxloop", pos)) != row.text.npos; ++pos) {
			size_t start = row.text.find('(', pos);
			if (start == row.text.npos) return;
			size_t len = NumberLength(row.text, start + 1, false);
			double value = ToNumber(sv(row.text).substr(start + 1, len));
			if (len && value > 2 && row.text[start + 1 + len] == ')') Scale("Amount", {index, start + 1, len, value, 0}, 300);
		}
	}

public:
	static constexpr size_t effect_rows = 100000;

	std::vector<FxParam> Find(std::vector<FxRow> const& rows) {
		for (size_t r = 0; r < rows.size(); ++r) {
			sv text = rows[r].text;
			for (size_t i = 0; i + 1 < text.size(); ++i) {
				if (text[i] == '&' && (text[i + 1] == 'H' || text[i + 1] == 'h')) Colour(text, r, i, rows[r].code);
				if (rows[r].code) continue;
				if (text[i] == '\\') Tag(text, r, i);
				else if (text[i] == '$') Position(text, r, i);
				else if (text[i] == 'm' && StartsWith(text, i, "math.random(")) Random(text, r, i);
				else if (text[i] == 'r' && StartsWith(text, i, "retime(") && (i == 0 || !IsName(text[i - 1]))) Retime(text, r, i);
			}
			if (!rows[r].code) Count(rows[r], r);
		}

		// Always in the same order, no matter what comes first in the text
		static constexpr sv order[] = {"Text colour", "Text colour (changes to)", "Border colour", "Border colour (changes to)", "Shadow colour",
			"Second colour", "Gradient colour", "Colour", "Start time", "End time", "Fade time", "Amount", "Size", "Movement", "Randomness",
			"Rotation", "Blur", "Border width", "Shadow distance"};
		auto rank = [](FxParam const& p) { return std::find(std::begin(order), std::end(order), p.label) - std::begin(order); };
		std::stable_sort(params.begin(), params.end(), [&](auto const& a, auto const& b) { return rank(a) < rank(b); });
		for (size_t i = 0; i < params.size(); ++i) {
			int same = std::count_if(params.begin(), params.end(), [&](auto const& p) { return p.label == params[i].label; });
			if (same > 1)
				params[i].number = 1 + std::count_if(params.begin(), params.begin() + i, [&](auto const& p) { return p.label == params[i].label; });
		}
		return std::move(params);
	}
};
}

bool FxParam::IsChanged() const {
	if (type == COLOUR) return colour != new_colour;
	return value != (type == SCALE ? 100 : 0);
}

void FxParam::Reset() {
	new_colour = colour;
	value = type == SCALE ? 100 : 0;
}

bool FxParam::Matches(FxParam const& other) const {
	return type == other.type && label == other.label && colour == other.colour;
}

std::vector<FxParam> FindFxParams(std::vector<FxRow> const& rows) { return Finder().Find(rows); }

std::vector<FxRow> ApplyFxParams(std::vector<FxRow> rows, std::vector<FxParam> const& params) {
	struct Change {
		size_t row, pos, len;
		std::string text;
	};
	std::vector<Change> changes;
	for (auto const& param : params) {
		if (!param.IsChanged()) continue;
		for (auto const& spot : param.spots) {
			std::string text;
			if (param.type == FxParam::COLOUR)
				text = param.new_colour;
			else if (param.type == FxParam::OFFSET) {
				text = FromNumber(param.value);
				text = param.value < 0 ? text : "+" + text;
			}
			else if (param.label == "Randomness") {
				double centre = (spot.base + spot.base2) / 2, half = (spot.base2 - spot.base) / 2 * param.value / 100;
				text = FromNumber(std::round(centre - half)) + "," + FromNumber(std::round(centre + half));
			}
			else if (param.label == "Amount")
				text = FromNumber(std::max(1., std::round(spot.base * param.value / 100)));
			else
				text = FromNumber(spot.base * param.value / 100);
			changes.push_back({spot.row, spot.pos, spot.len, std::move(text)});
		}
	}
	// From back to front so that the positions stay valid
	std::stable_sort(changes.begin(), changes.end(), [](auto const& a, auto const& b) { return a.pos > b.pos; });
	for (auto const& change : changes) {
		bool effect = change.row >= Finder::effect_rows;
		auto& row = rows[effect ? change.row - Finder::effect_rows : change.row];
		(effect ? row.effect : row.text).replace(change.pos, change.len, change.text);
	}
	return rows;
}

std::string RotateHue(std::string const& colour, double degrees) {
	if (colour.size() != 6) return colour;
	double c[3];
	for (int i = 0; i < 3; ++i) c[i] = strtol(colour.substr(i * 2, 2).c_str(), nullptr, 16) / 255.;
	double b = c[0], g = c[1], r = c[2];
	double mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
	if (d < .06) return colour;
	double h = mx == r ? std::fmod((g - b) / d + 6, 6) : mx == g ? (b - r) / d + 2 : (r - g) / d + 4;
	h = std::fmod(h + degrees / 60 + 12, 6);
	double x = d * (1 - std::fabs(std::fmod(h, 2) - 1));
	std::array<double, 3> rgb = h < 1 ? std::array<double, 3>{d, x, 0} : h < 2 ? std::array<double, 3>{x, d, 0} : h < 3 ? std::array<double, 3>{0, d, x}
		: h < 4 ? std::array<double, 3>{0, x, d} : h < 5 ? std::array<double, 3>{x, 0, d} : std::array<double, 3>{d, 0, x};
	char buf[8];
	auto byte = [&](double v) { return static_cast<int>(std::lround((v + mn) * 255)); };
	snprintf(buf, sizeof buf, "%02X%02X%02X", byte(rgb[2]), byte(rgb[1]), byte(rgb[0]));
	return buf;
}
