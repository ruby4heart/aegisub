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
/// @file fx_title.cpp
/// @see fx_title.h

#include "fx_title.h"

#include "ass_style.h"
#include "auto4_base.h"
#include "font_picker.h"

#include <libaegisub/format.h>
#include <libaegisub/unicode.h>

#include <algorithm>
#include <boost/algorithm/string/replace.hpp>
#include <boost/algorithm/string/trim.hpp>
#include <cmath>
#include <map>

namespace {
/// Numbers as short as possible
std::string N(double value) {
	auto text = agi::format("%.1f", value);
	if (text.size() > 2 && text.compare(text.size() - 2, 2, ".0") == 0) text.resize(text.size() - 2);
	return text == "-0" ? "0" : text;
}

/// Text which can't be mistaken for codes
std::string Clean(std::string text) {
	boost::replace_all(text, "\\", "＼");
	boost::replace_all(text, "{", "｛");
	boost::replace_all(text, "}", "｝");
	boost::replace_all(text, "\n", " ");
	boost::replace_all(text, "\r", "");
	boost::trim(text);
	return text;
}

std::vector<std::string> Characters(std::string const& text) {
	std::vector<std::string> ret;
	agi::BreakIterator it;
	for (it.set_text(text); !it.done(); it.next()) ret.emplace_back(it.current());
	return ret;
}

/// Characters which can be written below each other
bool IsWide(std::string const& character) { return !character.empty() && static_cast<unsigned char>(character[0]) >= 0xE2; }

bool IsMostlyWide(std::string const& text) {
	int wide = 0, all = 0;
	for (auto const& ch : Characters(text)) if (ch != " ") ++all, wide += IsWide(ch);
	return wide * 2 > all;
}

/// Mix a colour with white
std::string Lighter(std::string const& bgr, double white) {
	long value = strtol(bgr.c_str(), nullptr, 16);
	std::string ret;
	for (int shift : {16, 8, 0}) {
		int part = value >> shift & 255;
		ret += agi::format("%02X", static_cast<int>(part + (255 - part) * white));
	}
	return ret;
}

// Shapes, all of them start at 0, 0
std::string Box(double w, double h) {
	return "m 0 0 l " + N(w) + " 0 " + N(w) + " " + N(h) + " 0 " + N(h);
}
std::string Round(double w, double h, double r) {
	double k = r * .45; // Distance of the control points to the corners
	auto p = [](double x, double y) { return N(x) + " " + N(y) + " "; };
	return "m " + p(r, 0) + "l " + p(w - r, 0) + "b " + p(w - k, 0) + p(w, k) + p(w, r) +
		"l " + p(w, h - r) + "b " + p(w, h - k) + p(w - k, h) + p(w - r, h) +
		"l " + p(r, h) + "b " + p(k, h) + p(0, h - k) + p(0, h - r) +
		"l " + p(0, r) + "b " + p(0, k) + p(k, 0) + N(r) + " 0";
}
std::string Circle(double r) { return Round(r * 2, r * 2, r); }

class Maker {
	FxTitle const& what;
	AssStyle style;

	double Width(std::string const& text, double size, std::string const& font = "") {
		AssStyle copy(style);
		copy.fontsize = size;
		if (!font.empty()) copy.font = font;
		double width = 0, height, descent, lead;
		if (!Automation4::CalculateTextExtents(&copy, text, width, height, descent, lead) || width <= 0)
			width = size * .6 * text.size() / 2;
		return width;
	}

	/// Size with which the text isn't wider than that
	double Fit(std::string const& text, double size, double most, double spacing = 0, std::string const& font = "") {
		double width = Width(text, size, font) + spacing * Characters(text).size();
		return width > most ? size * most / width : size;
	}

	void Add(int layer, int start, int end, std::string tags, std::string const& text) {
		if (!text.empty() && end > start) lines.push_back({layer, start, end, "{\\q2" + tags + "}" + text});
	}
	void Draw(int layer, int start, int end, std::string const& tags, std::string const& shape) {
		Add(layer, start, end, tags + "\\bord0\\shad0\\p1", shape);
	}

	static std::string At(int align, double x, double y) { return "\\an" + std::to_string(align) + "\\pos(" + N(x) + "," + N(y) + ")"; }
	static std::string Move(int align, double x, double y, double x2, double y2, int from, int to) {
		return "\\an" + std::to_string(align) + "\\move(" + N(x) + "," + N(y) + "," + N(x2) + "," + N(y2) + "," + std::to_string(from) + "," + std::to_string(to) + ")";
	}
	static std::string Fade(int in, int out) { return "\\fad(" + std::to_string(in) + "," + std::to_string(out) + ")"; }
	static std::string To(int from, int to, std::string const& tags, double speed = 1) {
		return "\\t(" + std::to_string(from) + "," + std::to_string(to) + "," + (speed == 1 ? "" : N(speed) + ",") + tags + ")";
	}
	static std::string Size(double size) { return "\\fs" + N(size); }
	static std::string Fill(std::string const& colour) { return "\\1c&H" + colour + "&"; }
	static std::string Border(std::string const& colour) { return "\\3c&H" + colour + "&"; }
	/// Soft dark edge which keeps text readable on everything
	std::string Edge(double width, double blur = .6) const { return "\\bord" + N(width * u) + "\\shad0\\blur" + N(std::max(.4, blur * u)); }

	void Simple();
	void Letters();
	void Film();
	void Shine();
	void Neon();
	void Player();
	void Corner();
	void Vertical();
	void Typing();

public:
	double const w, h;
	double u;       ///< 1 for a picture with 1080 lines
	int const T;    ///< Duration
	double middle;  ///< Center of everything from top to bottom
	double most;    ///< Widest text
	std::string title, artist, more, accent;
	std::vector<FxTitleLine> lines;

	Maker(FxTitle const& what, AssStyle const& base, int width, int height, int duration)
	: what(what), style(MakeTitleStyle(base)), w(width), h(height)
	, u(std::max(.05, std::min(w / 1200., h / 1080.))), T(std::max(1500, duration))
	, middle(h * (h > w ? .38 : .45)), most(w * .84)
	, title(Clean(what.title)), artist(Clean(what.artist)), more(Clean(what.more)), accent(what.GetAccent())
	{
		// Everything is made for a large text with a smaller one below
		if (title.empty()) std::swap(title, artist);
		if (title.empty()) std::swap(title, more);
		if (artist.empty()) std::swap(artist, more);
	}

	void Run() {
		if (title.empty()) return;
		if (what.design == "letters") Letters();
		else if (what.design == "film") Film();
		else if (what.design == "shine") Shine();
		else if (what.design == "neon") Neon();
		else if (what.design == "player") Player();
		else if (what.design == "corner") Corner();
		else if (what.design == "vertical") Vertical();
		else if (what.design == "typing") Typing();
		else Simple();
	}
};

/// Title, a line which grows out of the middle, and the singer
void Maker::Simple() {
	double size = Fit(title, 128 * u, most), x = w / 2;
	double length = std::clamp(Width(title, size) * .55, 200 * u, most);
	double line = middle + 14 * u;
	Add(1, 0, T, Move(2, x, line + 14 * u, x, line - 12 * u, 0, 900) + Fade(700, 600) + Size(size) + Edge(2.5, 8) + To(0, 700, "\\blur" + N(std::max(.4, .6 * u))), title);
	Draw(1, 150, T, At(5, x, line) + Fade(200, 500) + Fill(accent) + "\\fscx0" + To(0, 900, "\\fscx100", .5) + To(T - 750, T - 150, "\\fscx0", 1.6), Box(length, std::max(2., 4 * u)));
	Add(1, 350, T, Move(8, x, line + 8 * u, x, line + 24 * u, 0, 900) + Fade(700, 600) + Size(Fit(artist, 52 * u, most, 6 * u)) + "\\fsp" + N(6 * u) + Edge(2), artist);
	Add(1, 600, T, At(8, x, line + 96 * u) + Fade(700, 600) + Size(Fit(more, 34 * u, most)) + Edge(1.6) + "\\1a&H38&", more);
}

/// Every letter floats in by itself
void Maker::Letters() {
	auto row = [&](std::string const& text, double size, double y, int from, int step, double lift, std::string const& tags, double spacing) {
		auto all = Characters(text);
		double width = 0;
		std::vector<double> widths;
		for (auto const& ch : all) widths.push_back(Width(ch, size) + spacing), width += widths.back();
		// Everything has to be there after a third of the time
		step = std::min<int>(step, T * .3 / std::max<size_t>(1, all.size()));
		double x = w / 2 - width / 2;
		for (size_t i = 0; i < all.size(); ++i) {
			int start = from + static_cast<int>(i) * step;
			double center = x + widths[i] / 2;
			x += widths[i];
			if (all[i] == " ") continue;
			Add(1, start, T, Move(5, center, y + lift, center, y, 0, 620) + Fade(420, 550) + Size(size) + Edge(2.5, 7) + "\\frz" + N(i % 2 ? -7 : 7) +
				To(0, 620, "\\frz0\\blur" + N(std::max(.4, .6 * u)), .6) + tags, all[i]);
		}
		return from + static_cast<int>(all.size()) * step;
	};
	double size = Fit(title, 126 * u, most, 8 * u);
	int next = row(title, size, middle - 20 * u, 0, 95, 46 * u, "", 8 * u);
	next = row(artist, Fit(artist, 54 * u, most, 6 * u), middle + 80 * u, next, 45, 22 * u, Fill(accent), 6 * u);
	Add(1, next, T, At(5, w / 2, middle + 146 * u) + Fade(600, 550) + Size(Fit(more, 34 * u, most)) + Edge(1.6) + "\\1a&H38&", more);
}

/// Black bars and wide letters which slowly drift apart
void Maker::Film() {
	double bar = h * .11;
	auto black = Fill("000000");
	Draw(0, 0, T, Move(7, 0, -bar, 0, 0, 0, 700) + Fade(0, 500) + black, Box(w, bar));
	Draw(0, 0, T, Move(7, 0, h, 0, h - bar, 0, 700) + Fade(0, 500) + black, Box(w, bar));
	double wide = 34 * u;
	double size = Fit(title, 100 * u, most, wide);
	wide = std::min(wide, size * .5);
	Add(1, 300, T, At(5, w / 2, middle) + Fade(1100, 900) + Size(size) + "\\b0\\fsp" + N(wide * .45) + Edge(1.5, 5) + To(0, T - 300, "\\fsp" + N(wide)) + To(0, 1000, "\\blur" + N(std::max(.4, .6 * u))), title);
	double little = Fit(artist, 40 * u, most, 16 * u);
	Add(1, 1000, T, At(5, w / 2, middle + size * .62 + 46 * u) + Fade(900, 900) + Size(little) + "\\b0\\fsp" + N(16 * u) + Edge(1.5) + Fill(accent), artist);
	Add(1, 1300, T, At(5, w / 2, middle + size * .62 + 108 * u) + Fade(900, 900) + Size(Fit(more, 30 * u, most, 6 * u)) + "\\b0\\fsp" + N(6 * u) + Edge(1.5) + "\\1a&H48&", more);
}

/// Hollow letters which are filled, then light runs over them
void Maker::Shine() {
	// The text may be wider with another font, so nothing is cut off once it's there
	double size = Fit(title, 140 * u, most), x = w / 2, y = middle - 10 * u;
	double width = Width(title, size), left = x - width / 2 - 20 * u, right = x + width / 2 + 20 * u, top = y - size * .75, bottom = y + size * .75;
	auto clip = [&](double a, double b) { return "\\clip(" + N(a) + "," + N(top) + "," + N(b) + "," + N(bottom) + ")"; };
	auto place = At(5, x, y) + Size(size);
	Add(1, 0, T, place + Fade(500, 600) + "\\1a&HFF&\\shad0\\blur" + N(std::max(.4, .5 * u)) + "\\bord" + N(1.6 * u) + Border(accent), title);
	Add(2, 500, T, place + Fade(0, 600) + Edge(2.6, .6) + Fill(Lighter(accent, .45)) + clip(0, left) + To(0, 1000, clip(0, right), .8) + To(1000, 1020, clip(0, w)), title);
	// A narrow bright part which is the same text in white
	double band = std::max(40 * u, size * .55);
	Add(3, 1600, std::min(2500, T), place + "\\bord0\\shad0\\blur" + N(3 * u) + Fill("FFFFFF") + "\\alpha&H20&" + clip(left - band, left) + To(0, 850, clip(right, right + band)), title);
	Add(1, 1100, T, Move(5, x, y + size * .62 + 46 * u, x, y + size * .62 + 36 * u, 0, 700) + Fade(600, 600) + Size(Fit(artist, 50 * u, most, 8 * u)) + "\\fsp" + N(8 * u) + Edge(2), artist);
	Add(1, 1350, T, At(5, x, y + size * .62 + 98 * u) + Fade(600, 600) + Size(Fit(more, 34 * u, most)) + Edge(1.6) + "\\1a&H38&", more);
}

/// Glowing tubes which flicker when they are switched on
void Maker::Neon() {
	double size = Fit(title, 120 * u, most * .86), x = w / 2, y = middle;
	double little = Fit(artist, 46 * u, most * .86);
	double width = std::max({Width(title, size), Width(artist, little), 300 * u}) + 130 * u, height = size * 1.15 + (artist.empty() ? 40 : 110) * u;
	double ty = artist.empty() ? y : y - 32 * u;
	auto flicker = [&](std::string const& on, int from) {
		auto set = [&](int a, std::string const& alpha) { return To(from + a, from + a + 20, "\\alpha&H" + alpha + "&"); };
		return "\\alpha&HFF&" + set(0, on) + set(70, "E0") + set(150, on) + set(200, "F0") + set(330, on);
	};
	// The glow breathes a little
	std::string breathe;
	for (int t = 1100; t + 1600 < T; t += 1600) breathe += To(t, t + 800, "\\blur" + N(26 * u)) + To(t + 800, t + 1600, "\\blur" + N(16 * u));
	auto tube = [&](int from, std::string const& place, std::string const& content, std::string const& colour, double thick, bool shape) {
		auto draw = shape ? std::string("\\p1") : std::string();
		auto fill = shape ? std::string("\\1a&HFF&") : std::string();
		Add(0, 0, T, place + Fade(0, 450) + flicker("50", from) + "\\1a&HFF&\\shad0\\bord" + N(thick * 3.2 * u) + "\\blur" + N(16 * u) + Border(colour) + (shape ? "" : breathe) + draw, content);
		Add(1, 0, T, place + Fade(0, 450) + flicker("00", from) + "\\shad0\\bord" + N(thick * u) + "\\blur" + N(std::max(.5, 1.6 * u)) + Border(colour) + Fill("FFFFFF") + (shape ? "" : "") + draw + fill, content);
	};
	tube(0, At(5, x, y), Round(width, height, 34 * u), accent, 3, true);
	tube(250, At(5, x, ty) + Size(size), title, accent, 3.4, false);
	if (!artist.empty()) tube(600, At(5, x, ty + size * .6 + 34 * u) + Size(little) + "\\fsp" + N(4 * u), artist, "FFE08A", 2, false);
	Add(1, 900, T, At(8, x, y + height / 2 + 22 * u) + Fade(500, 450) + Size(Fit(more, 32 * u, most)) + Edge(1.6) + "\\1a&H38&", more);
}

/// A card like in a player for music, with a record which turns
void Maker::Player() {
	double cw = std::min(860 * u, w * .88), ch = 236 * u, cx = w / 2, cy = middle, left = cx - cw / 2;
	double r = 82 * u, dx = left + 34 * u + r;
	double tx = dx + r + 40 * u, room = left + cw - 48 * u - tx;
	Draw(0, 0, T, At(5, cx, cy + 8 * u) + Fade(500, 500) + Fill("000000") + "\\1a&H80&\\blur" + N(18 * u), Round(cw, ch, 30 * u));
	Draw(1, 0, T, At(5, cx, cy) + Fade(500, 500) + Fill("241C1A") + "\\1a&H18&\\blur" + N(std::max(.4, .6 * u)), Round(cw, ch, 30 * u));
	auto disc = [&](int layer, double radius, std::string const& tags, int from = 150) {
		Draw(layer, from, T, At(5, dx, cy) + Fade(500, 500) + "\\blur" + N(std::max(.4, .6 * u)) + tags, Circle(radius));
	};
	disc(2, r, Fill("0E0A0A"));
	for (double part : {.88, .76, .64, .52})
		Add(3, 150, T, At(5, dx, cy) + Fade(500, 500) + "\\1a&HFF&\\shad0\\blur0.4\\3a&H90&\\bord" + N(std::max(.6, u)) + Border("5A4E4A") + "\\p1", Circle(r * part));
	// Light on both sides, so that one can see it turning
	double a = .34, sx = r * std::cos(a), sy = r * std::sin(a);
	auto p = [&](double x, double y) { return N(r + x) + " " + N(sy + y) + " "; };
	double k = r * 1.02;
	Draw(4, 150, T, At(5, dx, cy) + Fade(500, 500) + Fill("FFFFFF") + "\\1a&HD0&\\blur" + N(2 * u) + To(0, T, "\\frz" + N(-T * .09)),
		"m " + p(0, 0) + "l " + p(sx, -sy) + "b " + p(k, -sy * .5) + p(k, sy * .5) + p(sx, sy) + "l " + p(0, 0) + p(-sx, sy) + "b " + p(-k, sy * .5) + p(-k, -sy * .5) + p(-sx, -sy));
	disc(5, r * .38, Fill(accent));
	disc(6, r * .09, Fill("241C1A"));

	double size = Fit(title, 66 * u, room), little = Fit(artist, 36 * u, room);
	Add(2, 300, T, Move(1, tx + 24 * u, cy - 6 * u, tx, cy - 6 * u, 0, 600) + Fade(450, 500) + Size(size) + "\\bord0\\shad0\\blur0.4" + Fill("FFFFFF"), title);
	Add(2, 420, T, Move(7, tx + 24 * u, cy + 2 * u, tx, cy + 2 * u, 0, 600) + Fade(450, 500) + Size(little) + "\\b0\\bord0\\shad0\\blur0.4" + Fill("D8D0CC"), artist);
	double by = cy + 72 * u, thick = std::max(2., 6 * u);
	Draw(2, 500, T, At(4, tx, by) + Fade(450, 500) + Fill("FFFFFF") + "\\1a&HC0&", Round(room, thick, thick / 2));
	Draw(3, 500, T, At(4, tx, by) + Fade(450, 500) + Fill(accent) + "\\fscx0" + To(0, T - 500, "\\fscx100"), Round(room, thick, thick / 2));
	Draw(4, 500, T, Move(5, tx, by, tx + room, by, 0, T - 500) + Fade(450, 500) + Fill("FFFFFF") + "\\blur0.5", Circle(9 * u));
	Add(1, 700, T, At(8, cx, cy + ch / 2 + 24 * u) + Fade(500, 500) + Size(Fit(more, 32 * u, most)) + Edge(1.6) + "\\1a&H38&", more);
}

/// Small text in the corner, for songs which start at once
void Maker::Corner() {
	double x = w * .055, y = h * .085, gap = 26 * u, thick = std::max(3., 9 * u);
	double size = Fit(title, 76 * u, w * .62), little = Fit(artist, 42 * u, w * .62), tiny = Fit(more, 30 * u, w * .62);
	double height = size * 1.02 + (artist.empty() ? 0 : little * 1.12) + (more.empty() ? 0 : tiny * 1.2), left = x + thick + gap;
	int off = T - 650;
	Draw(2, 0, T, At(7, x, y) + Fade(0, 200) + Fill(accent) + "\\org(" + N(x) + "," + N(y + height / 2) + ")\\clip(" + N(x - 2) + "," + N(y + height / 2) + "," + N(x + thick + 2) + "," + N(y + height / 2) + ")" +
		To(0, 350, "\\clip(" + N(x - 2) + "," + N(y - 2) + "," + N(x + thick + 2) + "," + N(y + height + 2) + ")", .6) +
		To(off + 300, T, "\\clip(" + N(x - 2) + "," + N(y + height / 2) + "," + N(x + thick + 2) + "," + N(y + height / 2) + ")"), Box(thick, height));
	double top = y;
	auto row = [&](std::string const& text, double size, double line, int from, std::string const& tags) {
		if (text.empty()) return;
		// The text comes out from behind the line
		double end = left + Width(text, size) + 30 * u, a = top - 8 * u, b = top + line + 8 * u;
		auto clip = [&](double to) { return "\\clip(" + N(x + thick) + "," + N(a) + "," + N(to) + "," + N(b) + ")"; };
		Add(1, from, T, Move(4, left - 60 * u, top + line / 2, left, top + line / 2, 0, 550) + Size(size) + Edge(2.2) + tags + clip(x + thick) + To(0, 550, clip(end), .6) + To(550, 570, clip(w)) + To(off - from - 20, off - from, clip(end)) + To(off - from, off - from + 400, clip(x + thick)), text);
		top += line;
	};
	row(title, size, size * 1.02, 280, "");
	row(artist, little, little * 1.12, 420, "\\1a&H18&");
	row(more, tiny, tiny * 1.2, 540, "\\b0\\1a&H40&");
}

/// From top to bottom with a red seal, like on a scroll
void Maker::Vertical() {
	// A brush looks best, it's there on every Windows in Chinese
	std::string font = IsMostlyWide(title) && IsFontInstalled("KaiTi") ? "KaiTi" : "";
	auto face = font.empty() ? "" : "\\b0\\fn" + font;
	double tall = h * .62, top = h * (h > w ? .14 : .13);
	double size = 118 * u, x = w / 2 + 52 * u;
	double length = 0;
	auto column = [&](std::string const& text, double x, double top, double size, int from, int step, double blur, std::string const& tags) {
		auto all = Characters(text);
		if (!IsMostlyWide(text)) {
			// Letters would fall apart, so the whole text is turned
			size = Fit(text, size, tall, 0, font);
			double length = Width(text, size, font);
			Add(1, from, T, At(5, x, top + length / 2) + Fade(800, 600) + Size(size) + "\\frz-90" + Edge(2.2, blur) + To(0, 800, "\\blur" + N(std::max(.4, .6 * u))) + tags, text);
			return length;
		}
		double line = size * 1.06;
		if (line * all.size() > tall) line = tall / all.size(), size = line / 1.06;
		step = std::min<int>(step, T * .3 / std::max<size_t>(1, all.size()));
		for (size_t i = 0; i < all.size(); ++i)
			if (all[i] != " ")
				Add(1, from + static_cast<int>(i) * step, T, At(5, x, top + line * (i + .5)) + Fade(650, 600) + Size(size) + Edge(2.2, blur) + To(0, 650, "\\blur" + N(std::max(.4, .6 * u))) + tags, all[i]);
		return line * all.size();
	};
	length = column(title, x, top, size, 0, 180, 12, face);
	double second = x - 104 * u, start = top + 70 * u, used = start;
	if (!artist.empty()) {
		used = start + column(artist, second, start, 46 * u, 600, 80, 6, face);
		double seal = 50 * u;
		std::string sign = Characters(artist).front();
		Draw(1, 1300, T, At(8, second, used + 20 * u) + Fade(250, 600) + Fill(accent) + "\\blur0.5", Round(seal, seal, 8 * u));
		Add(2, 1300, T, At(5, second, used + 20 * u + seal / 2) + Fade(250, 600) + Size(36 * u) + "\\bord0\\shad0" + Fill("FFFFFF") + face, sign);
	}
	double line = std::max(length, used - top) + 20 * u;
	double lx = (x - size / 2 + second + 23 * u) / 2;
	if (!artist.empty())
		Draw(1, 300, T, At(7, lx, top) + Fade(300, 600) + "\\1a&H70&\\clip(0," + N(top) + "," + N(w) + "," + N(top) + ")" + To(0, 1100, "\\clip(0," + N(top) + "," + N(w) + "," + N(top + line) + ")", .7), Box(std::max(1., 2 * u), line));
	if (!more.empty()) column(more, second - 72 * u, start, 30 * u, 1000, 50, 4, face + "\\1a&H38&");
}

/// Somebody types it
void Maker::Typing() {
	double size = Fit(title, 104 * u, most), little = Fit(artist, 50 * u, most);
	double thick = std::max(3., 7 * u);
	int now = 350;
	auto total = Characters(title).size() + Characters(artist).size();
	int step = std::min<int>(130, T * .5 / std::max<size_t>(1, total));
	double x = 0, y = 0, height = 0;
	auto cursor = [&](int from, int to) { Draw(2, from, to, At(4, x + 5 * u, y) + Fill(accent), Box(thick, height)); };
	auto row = [&](std::string const& text, double text_size, double at, std::string const& tags) {
		if (text.empty()) return;
		x = w / 2 - Width(text, text_size) / 2;
		y = at;
		height = text_size * .86;
		cursor(now - 250, now);
		for (auto const& ch : Characters(text)) {
			Add(1, now, T, At(4, x, y) + Fade(0, 500) + Size(text_size) + Edge(2.2) + tags, ch);
			x += Width(ch, text_size);
			// Nobody types with the speed of a clock
			int next = now + step * (ch == " " ? 7 : 10) / 10;
			cursor(now, next);
			now = next;
		}
	};
	row(title, size, middle - 20 * u, "");
	if (!artist.empty()) {
		cursor(now, now + 250);
		now += 500;
		row(artist, little, middle + size * .55 + 24 * u, "\\1a&H18&");
	}
	for (int t = now; t < T - 500; t += 900) cursor(t, std::min(t + 500, T - 500));
	Add(1, now, T, At(5, w / 2, middle + size * .55 + 92 * u) + Fade(500, 500) + Size(Fit(more, 32 * u, most)) + Edge(1.6) + "\\1a&H38&", more);
}
}

std::vector<std::string> FxTitle::Designs() {
	return {"simple", "letters", "shine", "film", "player", "neon", "corner", "vertical", "typing"};
}

std::string FxTitle::GetAccent() const {
	if (!accent.empty()) return accent;
	static std::map<std::string, std::string> const suitable = {
		{"letters", "9FD8FF"}, {"shine", "57C8FF"}, {"film", "A8D2E8"}, {"player", "916FFF"},
		{"neon", "D06BFF"}, {"corner", "4C8AFF"}, {"vertical", "313AC4"}, {"typing", "ACD654"}};
	auto it = suitable.find(design);
	return it == suitable.end() ? "FF8C5B" : it->second;
}

FxTitle::View FxTitle::GetView(int width, int height) const {
	// Small pictures only show the part where something is
	double tall = static_cast<double>(height) / width, letters = 0;
	for (auto const& ch : Characters(title.empty() ? artist : title)) letters += IsWide(ch) ? 1 : .55;
	double unit = std::min(width / 1200., height / 1080.) / width;
	double wide = std::max(letters * 170, 800.) * unit;
	if (design == "player") wide = 1000 * unit;
	else if (design == "neon") wide += 60 * unit;
	else if (design == "vertical") wide = .85 / 9 * 16 * tall;
	else if (design == "film") wide = 1;
	wide = std::clamp(wide, .3, 1.);
	double high = wide * 9 / 16 / tall;
	// It starts at the top, and a whole column doesn't fit
	if (design == "vertical" && tall > 1) return {0, .11, 1};
	if (design == "corner") return {0, 0, std::max(wide * .8, .4)};
	return {(1 - wide) / 2, std::clamp((tall > 1 ? .38 : .47) - high / 2, 0., std::max(0., 1 - high)), wide};
}

std::string FxTitle::Write() const {
	// Nobody writes tabs into a name
	return design + "\t" + accent + "\t" + std::to_string(seconds) + "\t" + title + "\t" + artist + "\t" + more;
}

FxTitle FxTitle::Read(std::string const& text) {
	std::vector<std::string> parts{""};
	for (char ch : text) {
		if (ch == '\t') parts.emplace_back();
		else parts.back() += ch;
	}
	parts.resize(6);
	FxTitle ret;
	ret.design = parts[0];
	ret.accent = parts[1];
	ret.seconds = atoi(parts[2].c_str());
	ret.title = parts[3];
	ret.artist = parts[4];
	ret.more = parts[5];
	return ret;
}

FxTitle FxTitle::Guess(std::string const& file) {
	FxTitle ret;
	auto name = file;
	// Additions like [mqms2] or (Live 1080P)
	for (auto [open, close] : {std::pair<std::string, std::string>{"[", "]"}, {"【", "】"}}) {
		for (size_t pos; (pos = name.find(open)) != name.npos;) {
			auto end = name.find(close, pos);
			if (end == name.npos) break;
			auto inside = name.substr(pos + open.size(), end - pos - open.size());
			name.erase(pos, end + close.size() - pos);
			if (boost::trim_copy(name).empty()) { name = inside; break; }
		}
	}
	for (std::string separator : {" - ", " – ", " — ", "－", "_-_", "-"}) {
		auto pos = name.find(separator);
		if (pos == name.npos || pos == 0 || pos + separator.size() >= name.size()) continue;
		// Shops for music write the singer first
		ret.artist = name.substr(0, pos);
		ret.title = name.substr(pos + separator.size());
		break;
	}
	if (ret.title.empty()) ret.title = name;
	boost::replace_all(ret.title, "_", " ");
	boost::replace_all(ret.artist, "_", " ");
	boost::trim(ret.title);
	boost::trim(ret.artist);
	return ret;
}

AssStyle MakeTitleStyle(AssStyle const& base) {
	AssStyle style(base.GetEntryData());
	style.name = fx_title_style;
	style.fontsize = 100;
	style.scalex = style.scaley = 100;
	style.spacing = style.angle = 0;
	style.italic = style.underline = style.strikeout = false;
	style.borderstyle = 1;
	style.outline_w = 3;
	style.shadow_w = 0;
	style.alignment = 5;
	style.Margin = {0, 0, 0};
	style.UpdateData();
	return style;
}

std::vector<FxTitleLine> MakeTitle(FxTitle const& what, AssStyle const& style, int width, int height, int duration) {
	Maker maker(what, style, width, height, duration);
	maker.Run();
	return std::move(maker.lines);
}
