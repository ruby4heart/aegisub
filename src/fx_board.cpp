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
/// @file fx_strips.h
#include "fx_board.h"

#include "theme.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>
#include <wx/control.h>
#include <wx/dc.h>
#include <wx/image.h>
#include <wx/intl.h>

wxString FxPlaceName(FxPlace place) {
	switch (place) {
		case FxPlace::In: return _("Coming in");
		case FxPlace::Sing: return _("Word by word");
		case FxPlace::Out: return _("Going away");
		case FxPlace::Line: return _("The whole line");
		default: return _("Particles");
	}
}

wxColour FxPlaceColour(FxPlace place) {
	switch (place) {
		case FxPlace::In: return wxColour(64, 132, 246);
		case FxPlace::Sing: return wxColour(240, 158, 30);
		case FxPlace::Out: return wxColour(228, 92, 140);
		case FxPlace::Line: return wxColour(34, 166, 128);
		default: return wxColour(146, 104, 240);
	}
}

namespace {
/// Distance to the edge of a piece, negative inside
struct Jigsaw {
	double width, height, radius, knob;
	int left, right, top, bottom;
	double column; ///< Of the upper and the lower knob

	double operator()(double x, double y) const {
		double dx = std::fabs(x - width / 2) - width / 2 + radius, dy = std::fabs(y - height / 2) - height / 2 + radius;
		double ret = std::hypot(std::max(dx, 0.), std::max(dy, 0.)) + std::min(std::max(dx, dy), 0.) - radius;
		auto add = [&](int kind, double cx, double cy, double nx, double ny) {
			if (!kind) return;
			// The centre of a knob is a bit outside, the one of a hole a bit inside
			double shift = knob * .5;
			double distance = std::hypot(x - cx - nx * shift * kind, y - cy - ny * shift * kind) - knob;
			ret = kind > 0 ? std::min(ret, distance) : std::max(ret, -distance);
		};
		add(left, 0, height / 2, -1, 0);
		add(right, width, height / 2, 1, 0);
		add(top, column, 0, 0, -1);
		add(bottom, column, height, 0, 1);
		return ret;
	}
};

struct Look { wxColour fill, border; double line; };

void DrawPiece(wxDC& dc, wxRect const& rect, Jigsaw const& shape, Look const& look, double opacity) {
	int margin = static_cast<int>(std::ceil(shape.knob * 1.5)) + 1, w = rect.width + 2 * margin, h = rect.height + 2 * margin;
	using Key = std::tuple<int, int, int, int, wxUint32, wxUint32, int, int>;
	static std::map<Key, wxBitmap> cache;
	auto code = [](wxColour const& c) { return c.IsOk() ? c.GetRGBA() : 0; };
	Key key{w, h, (shape.left + 1) * 27 + (shape.right + 1) * 9 + (shape.top + 1) * 3 + shape.bottom + 1, static_cast<int>(opacity * 255),
		code(look.fill), code(look.border), static_cast<int>(look.line * 100), static_cast<int>(shape.column)};
	auto it = cache.find(key);
	if (it == cache.end()) {
		if (cache.size() > 300) cache.clear();
		wxImage image(w, h, true);
		image.InitAlpha();
		auto data = image.GetData();
		auto alpha = image.GetAlpha();
		for (int y = 0; y < h; ++y)
			for (int x = 0; x < w; ++x) {
				size_t i = static_cast<size_t>(y) * w + x;
				double distance = shape(x - margin + .5, y - margin + .5);
				double outer = std::clamp(.5 - distance, 0., 1.), inner = std::clamp(.5 - distance - look.line, 0., 1.);
				auto colour = outer > 0 ? theme::Blend(look.border, look.fill, inner / outer) : look.fill;
				data[i * 3] = colour.Red();
				data[i * 3 + 1] = colour.Green();
				data[i * 3 + 2] = colour.Blue();
				alpha[i] = static_cast<unsigned char>(outer * opacity * 255 + .5);
			}
		it = cache.emplace(key, wxBitmap(image)).first;
	}
	dc.DrawBitmap(it->second, rect.x - margin, rect.y - margin, true);
}
}

FxBoard::FxBoard(wxWindow *parent, int width)
: Control(parent)
, width(width)
, timer(this)
{
	SetCursor(wxCursor(wxCURSOR_HAND));
	Bind(wxEVT_MOTION, [this](wxMouseEvent& evt) {
		int now = Find(evt.GetPosition());
		bool cross = now >= 0 && cells[now].piece >= 0 && Cross(cells[now]).Contains(evt.GetPosition());
		if (now == hover && cross == hover_cross) return;
		hover = now;
		hover_cross = cross;
		if (hover < 0) ChangeTip("");
		else if (cells[hover].piece < 0) ChangeTip(_("Click here, then choose a piece below"));
		else ChangeTip(cross ? _("Take this piece away") : pieces[cells[hover].piece].name);
		Refresh(false);
	});
	Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent& evt) { hover = -1; hover_cross = false; Refresh(false); evt.Skip(); });
	Bind(wxEVT_RIGHT_UP, [this](wxMouseEvent& evt) {
		int i = Find(evt.GetPosition());
		if (i >= 0 && cells[i].piece >= 0 && on_menu) on_menu(pieces[cells[i].piece].id, evt.GetPosition());
	});
	Bind(wxEVT_SIZE, [this](wxSizeEvent& evt) { evt.Skip(); Arrange(); Refresh(false); });
	Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
		if (--slide <= 0) { timer.Stop(); fresh = -1; }
		Refresh(false);
	});
	SetMinSize(wxSize(width, Arrange()));
}

void FxBoard::Fit(Piece& piece, bool (&taken)[4]) {
	int from = static_cast<int>(piece.place);
	if (from >= 4) return;
	int to = std::min(4, from + piece.length);
	if (std::any_of(taken + from, taken + to, [](bool t) { return t; })) {
		piece.place = FxPlace::Extra;
		piece.length = 1;
	}
	else
		std::fill(taken + from, taken + to, true);
}

int FxBoard::Arrange() {
	int w = std::max(width, GetClientSize().x), left = FromDIP(1), gap = FromDIP(2);
	int high = FromDIP(50), low = FromDIP(32), y = FromDIP(1);
	w -= 2 * left;
	auto column = [&](int n) { return left + n * (w + gap) / columns; };
	cells.clear();

	// The text. Every piece has a knob on its right side.
	for (int n = 0; n < 3;) {
		Cell cell;
		cell.place = static_cast<FxPlace>(n);
		int length = 1;
		for (size_t i = 0; i < pieces.size(); ++i)
			if (pieces[i].place == cell.place) {
				cell.piece = static_cast<int>(i);
				length = std::clamp(pieces[i].length, 1, 3 - n);
			}
		cell.rect = wxRect(column(n), y, column(n + length) - gap - column(n), high);
		cell.left = n > 0 ? -1 : 0;
		cell.right = n + length < 3 ? 1 : 0;
		cells.push_back(cell);
		n += length;
	}
	// Where the rows are connected, next to the names
	middle = left + w * 61 / 100;
	for (auto& cell : cells)
		if (cell.rect.x < middle && middle <= cell.rect.GetRight()) cell.bottom = -1;
	y += high + gap;

	Cell line;
	line.place = FxPlace::Line;
	for (size_t i = 0; i < pieces.size(); ++i)
		if (pieces[i].place == FxPlace::Line) line.piece = static_cast<int>(i);
	line.rect = wxRect(left, y, w, low);
	line.top = 1;
	line.bottom = -1;
	cells.push_back(line);
	y += low + gap;

	std::vector<int> extras;
	for (size_t i = 0; i < pieces.size(); ++i)
		if (pieces[i].place == FxPlace::Extra) extras.push_back(static_cast<int>(i));
	// Always a place for one more
	extras.push_back(-1);
	while (extras.size() % columns) extras.push_back(-1);
	for (size_t i = 0; i < extras.size(); ++i) {
		int n = static_cast<int>(i) % columns;
		Cell cell;
		cell.place = FxPlace::Extra;
		cell.piece = extras[i];
		cell.rect = wxRect(column(n), y + static_cast<int>(i) / columns * (low + gap), column(n + 1) - gap - column(n), low);
		cell.left = n > 0 ? -1 : 0;
		cell.right = n + 1 < columns ? 1 : 0;
		cell.top = i == 1 ? 1 : 0;
		cells.push_back(cell);
	}
	return y + static_cast<int>(extras.size()) / columns * (low + gap);
}

void FxBoard::Set(std::vector<Piece> new_pieces, FxPlace new_place, int id) {
	// Which one is new?
	int added = -1;
	for (size_t i = 0; i < new_pieces.size(); ++i)
		if (std::none_of(pieces.begin(), pieces.end(), [&](Piece const& old) { return old.name == new_pieces[i].name && old.place == new_pieces[i].place; }))
			added = added < 0 ? static_cast<int>(i) : -2;
	bool first = pieces.empty() && new_pieces.size() > 1;
	pieces = std::move(new_pieces);
	place = new_place;
	selected = id;
	hover = -1;
	if (added >= 0 && !first) {
		fresh = added;
		slide = 9;
		timer.Start(16);
	}
	int height = Arrange();
	if (GetMinSize().y != height) {
		SetMinSize(wxSize(width, height));
		if (auto sizer = GetParent()->GetSizer()) sizer->Layout();
	}
	Refresh(false);
}

wxSize FxBoard::DoGetBestSize() const { return GetMinSize(); }

wxRect FxBoard::Cross(Cell const& cell) const {
	int size = FromDIP(18);
	return wxRect(cell.rect.GetRight() - size - FromDIP(cell.right ? 6 : 3), cell.rect.y + (cell.rect.height > FromDIP(40) ? FromDIP(4) : (cell.rect.height - size) / 2), size, size);
}

int FxBoard::Find(wxPoint pos) const {
	for (size_t i = 0; i < cells.size(); ++i)
		if (cells[i].rect.Contains(pos)) return static_cast<int>(i);
	return -1;
}

void FxBoard::Click(wxPoint pos) {
	int i = Find(pos);
	if (i < 0) return;
	auto cell = cells[i];
	if (cell.piece >= 0 && Cross(cell).Contains(pos)) {
		if (on_remove) on_remove(pieces[cell.piece].id);
		return;
	}
	if (on_select) on_select(cell.place, cell.piece < 0 ? -1 : pieces[cell.piece].id);
}

void FxBoard::Paint(wxDC& dc) {
	auto const& p = theme::Get();
	double strength = theme::IsDark() ? .28 : .17;
	wxFont normal = GetFont(), little = normal.Scaled(.88f);
	double knob = FromDIP(76) / 10.;
	bool extra_marked = false;

	// The sliding piece is on top, and the selected one on top of its neighbours
	std::vector<size_t> order(cells.size());
	for (size_t i = 0; i < order.size(); ++i) order[i] = i;
	auto is_selected = [&](Cell const& cell) {
		if (cell.piece >= 0) return selected >= 0 && pieces[cell.piece].id == selected;
		return selected < 0 && cell.place == place;
	};
	std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
		auto rank = [&](size_t i) { return cells[i].piece >= 0 && cells[i].piece == fresh ? 3 : is_selected(cells[i]) ? 2 : cells[i].piece >= 0 ? 1 : 0; };
		return rank(a) < rank(b);
	});

	for (auto i : order) {
		auto const& cell = cells[i];
		auto colour = FxPlaceColour(cell.place);
		bool active = is_selected(cell);
		// Only one of the empty places for particles is the next one
		if (active && cell.piece < 0 && cell.place == FxPlace::Extra) {
			active = !extra_marked && std::none_of(cells.begin(), cells.begin() + i, [&](Cell const& c) { return c.place == FxPlace::Extra && c.piece < 0; });
			extra_marked = extra_marked || active;
		}
		bool over = static_cast<int>(i) == hover;
		auto rect = cell.rect;
		double opacity = 1;
		if (cell.piece >= 0 && cell.piece == fresh) {
			double t = slide / 9.;
			rect.y += static_cast<int>(std::lround(FromDIP(22) * t * t));
			opacity = 1 - .7 * t;
		}
		Jigsaw shape{static_cast<double>(rect.width), static_cast<double>(rect.height), static_cast<double>(FromDIP(7)), knob, cell.left, cell.right, cell.top, cell.bottom, static_cast<double>(middle - rect.x)};
		Look look;
		look.line = FromDIP(active ? 20 : 10) / 10.;
		if (cell.piece < 0) {
			look.fill = over || active ? theme::Blend(p.panel, colour, strength / 2) : theme::Blend(p.panel, p.raised, .35);
			look.border = active ? colour : theme::Blend(p.border, colour, over ? .6 : .12);
		}
		else {
			auto const& piece = pieces[cell.piece];
			double amount = piece.enabled ? strength * (active ? 1.5 : over ? 1.25 : 1) : strength * .25;
			look.fill = theme::Blend(p.raised, colour, amount);
			look.border = piece.trouble ? p.warn : active ? colour : theme::Blend(p.border, colour, piece.enabled ? .55 : .15);
			if (piece.trouble) look.line = FromDIP(20) / 10.;
		}
		DrawPiece(dc, rect, shape, look, opacity);

		int pad = FromDIP(10), x = rect.x + pad + (cell.left ? FromDIP(4) : 0), space = rect.GetRight() - FromDIP(6) - x;
		auto caption_colour = theme::Blend(p.dim, colour, theme::IsDark() ? .35 : .5);
		auto title = FxPlaceName(cell.place);
		if (cell.piece < 0) {
			dc.SetFont(normal);
			dc.SetTextForeground(active ? theme::Blend(p.text, colour, .5) : p.dim);
			dc.DrawLabel(wxString("+ ") + title, wxRect(x, rect.y, space, rect.height), wxALIGN_CENTER_VERTICAL | (cell.place == FxPlace::Line ? wxALIGN_CENTER_HORIZONTAL : wxALIGN_LEFT));
			continue;
		}
		auto const& piece = pieces[cell.piece];
		int right = over ? Cross(cell).x - x - FromDIP(2) : space;
		if (rect.height > FromDIP(40)) {
			if (piece.length > 1) {
				title.clear();
				for (int n = 0; n < piece.length; ++n) title += (n ? " + " : "") + FxPlaceName(static_cast<FxPlace>(static_cast<int>(piece.place) + n));
			}
			dc.SetFont(little);
			dc.SetTextForeground(caption_colour);
			int caption_height = dc.GetCharHeight();
			dc.SetFont(normal);
			int y = rect.y + (rect.height - caption_height - dc.GetCharHeight() - FromDIP(1)) / 2;
			dc.SetFont(little);
			dc.DrawText(wxControl::Ellipsize(title, dc, wxELLIPSIZE_END, right), x, y);
			dc.SetFont(normal);
			dc.SetTextForeground(piece.enabled ? p.text : p.dim);
			int free = cell.bottom && piece.length == 1 ? std::min(space, middle - static_cast<int>(knob) - x) : space;
			dc.DrawText(wxControl::Ellipsize(piece.name, dc, wxELLIPSIZE_END, free), x, y + caption_height + FromDIP(1));
		}
		else {
			if (cell.place == FxPlace::Line) {
				dc.SetFont(little);
				dc.SetTextForeground(caption_colour);
				dc.DrawText(title, x, rect.y + (rect.height - dc.GetCharHeight()) / 2);
				int used = dc.GetTextExtent(title).x + FromDIP(10);
				x += used;
				right -= used;
			}
			dc.SetFont(normal);
			dc.SetTextForeground(piece.enabled ? p.text : p.dim);
			dc.DrawText(wxControl::Ellipsize(piece.name, dc, wxELLIPSIZE_END, right), x, rect.y + (rect.height - dc.GetCharHeight()) / 2);
		}
		if (over) {
			auto cross = Cross(cell);
			if (hover_cross) flat::Round(dc, cross, FromDIP(5), theme::Blend(look.fill, colour, .35));
			double cx = cross.x + cross.width / 2., cy = cross.y + cross.height / 2., s = FromDIP(4);
			auto pen = hover_cross ? p.text : p.dim;
			flat::Lines(dc, {{cx - s, cy - s}, {cx + s, cy + s}}, FromDIP(15) / 10., pen);
			flat::Lines(dc, {{cx - s, cy + s}, {cx + s, cy - s}}, FromDIP(15) / 10., pen);
		}
	}
}
