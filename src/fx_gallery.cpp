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
#include "fx_gallery.h"

#include "compat.h"
#include "fx_recipe.h"
#include "fx_strips.h"
#include "fx_widgets.h"
#include "theme.h"

#include <algorithm>
#include <wx/dcbuffer.h>
#include <wx/dcmemory.h>
#include <wx/image.h>
#include <wx/log.h>
#include <wx/mstream.h>
#include <wx/control.h>

wxString FxPlacesName(FxItem const& item) {
	if (item.phase == FxItem::Whole) return _("Complete");
	int first = static_cast<int>(GetFxPlace(item));
	wxString ret;
	for (int i = 0; i < std::max(1, GetFxLength(item)); ++i)
		ret += (i ? " + " : "") + FxPlaceName(static_cast<FxPlace>(first + i));
	return ret;
}

wxString FxKindName(FxItem::Kind kind) {
	switch (kind) {
		case FxItem::Text: return _("Characters");
		case FxItem::Shape: return _("Shapes");
		case FxItem::Particle: return _("Particles");
		default: return _("Images");
	}
}

wxString FxItemTitle(FxItem const& item) {
	return to_wx(item.title) + (item.count > 1 ? wxString::Format(" %d", item.index) : wxString());
}

wxString FxItemName(FxItem const& item) {
	wxString name = FxItemTitle(item);
	if (item.phase != FxItem::Whole)
		name += wxString::FromUTF8(" · ") + FxPlacesName(item) + wxString::FromUTF8(" · ") + FxKindName(item.kind);
	return name;
}

FxGallery::FxGallery(wxWindow *parent)
: wxScrolled<wxWindow>(parent, -1, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE | wxWANTS_CHARS)
, timer(this)
{
	SetBackgroundStyle(wxBG_STYLE_PAINT);
	SetBackgroundColour(theme::Get().window);
	SetScrollRate(0, FromDIP(28));
	Bind(wxEVT_PAINT, &FxGallery::OnPaint, this);
	Bind(wxEVT_SIZE, [this](wxSizeEvent& evt) { evt.Skip(); Arrange(); });
	Bind(wxEVT_MOTION, [this](wxMouseEvent& evt) {
		int now = Find(evt.GetPosition());
		if (now == hover) return;
		if (hover >= 0) RefreshRect(CardRect(hover), false);
		hover = now;
		frame = 0;
		if (hover >= 0) {
			RefreshRect(CardRect(hover), false);
			auto const& item = *items[hover];
			if (simple) {
				timer.Start(130);
				return;
			}
			wxString tip = FxItemName(item);
			if (!item.tags.empty()) {
				tip += "\n";
				for (auto const& tag : item.tags) tip += to_wx(tag) + " ";
			}
			if (item.used > 1) tip += "\n" + wxString::Format(_("Used by %d templates"), item.used);
			if (!item.source.empty()) tip += "\n" + to_wx(item.source);
			if (!item.note.empty()) tip += "\n" + wxString::Format(_("Repaired: %s"), to_wx(item.note));
			SetToolTip(tip);
			timer.Start(130);
		}
		else {
			UnsetToolTip();
			timer.Stop();
		}
	});
	Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) {
		if (hover >= 0) RefreshRect(CardRect(hover), false);
		hover = -1;
		timer.Stop();
	});
	Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
		if (hover < 0) return;
		frame = (frame + 1) % fx_strip::frames;
		RefreshRect(CardRect(hover), false);
	});
	Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& evt) {
		SetFocus();
		int i = Find(evt.GetPosition());
		if (i < 0) return;
		selected = items[i];
		Refresh(false);
		if (on_select) on_select(*selected);
	});
	Bind(wxEVT_LEFT_DCLICK, [this](wxMouseEvent& evt) {
		int i = Find(evt.GetPosition());
		if (i >= 0 && on_activate) on_activate(*items[i]);
	});
	Bind(wxEVT_RIGHT_UP, [this](wxMouseEvent& evt) {
		int i = Find(evt.GetPosition());
		if (i < 0) return;
		selected = items[i];
		Refresh(false);
		if (on_menu) on_menu(*selected, evt.GetPosition());
	});
}

void FxGallery::SetItems(std::vector<FxItem const *> new_items) {
	items = std::move(new_items);
	hover = -1;
	timer.Stop();
	if (std::find(items.begin(), items.end(), selected) == items.end()) selected = nullptr;
	Scroll(0, 0);
	Arrange();
}

void FxGallery::Forget(std::string const& id) {
	auto it = strips.find(id);
	if (it == strips.end()) return;
	ages.erase(it->second.age);
	strips.erase(it);
	Refresh(false);
}

void FxGallery::Arrange() {
	int gap = FromDIP(10), width = GetClientSize().x - gap;
	int minimum = FromDIP(simple ? 120 : 190);
	columns = std::max(1, width / (minimum + gap));
	card_width = std::max(minimum, width / columns - gap);
	card_height = FromDIP(4) + (card_width - FromDIP(8)) * fx_strip::height / fx_strip::width + FromDIP(simple ? 30 : 48);
	int rows = (static_cast<int>(items.size()) + columns - 1) / columns;
	SetVirtualSize(GetClientSize().x, rows * (card_height + gap) + gap);
	Refresh(false);
}

void FxGallery::Select(std::string const& id) {
	selected = nullptr;
	for (size_t i = 0; i < items.size(); ++i) {
		if (items[i]->id != id) continue;
		selected = items[i];
		auto rect = CardRect(i);
		if (rect.y < 0 || rect.GetBottom() > GetClientSize().y)
			Scroll(-1, (static_cast<int>(i) / columns * (card_height + FromDIP(10))) / FromDIP(28));
	}
	Refresh(false);
}

wxRect FxGallery::CardRect(int index) const {
	int gap = FromDIP(10);
	int x = gap + index % columns * (card_width + gap), y = gap + index / columns * (card_height + gap);
	CalcScrolledPosition(x, y, &x, &y);
	return wxRect(x, y, card_width, card_height);
}

int FxGallery::Find(wxPoint pos) const {
	int gap = FromDIP(10), x, y;
	CalcUnscrolledPosition(pos.x, pos.y, &x, &y);
	x -= gap, y -= gap;
	if (x < 0 || y < 0 || x % (card_width + gap) >= card_width || y % (card_height + gap) >= card_height) return -1;
	int column = x / (card_width + gap);
	if (column >= columns) return -1;
	int index = y / (card_height + gap) * columns + column;
	return index < static_cast<int>(items.size()) ? index : -1;
}

/// Choose the picture which shows best what an effect does
static int BestPicture(wxImage const& image, FxItem::Phase phase) {
	int ink[fx_strip::frames] = {}, most = 0, width = image.GetWidth() / fx_strip::frames;
	if (width < 8) return 0;
	for (int n = 0; n < fx_strip::frames; ++n) {
		for (int y = 0; y < image.GetHeight(); y += 2) {
			auto row = image.GetData() + (y * image.GetWidth() + n * width) * 3;
			for (int x = 6; x < width * 3; ++x)
				ink[n] += abs(row[x] - row[x % 3]) > 32;
		}
		if (ink[n] > ink[most]) most = n;
	}
	// The first moments of something that appears and the last ones of something that vanishes
	if (phase == FxItem::In)
		for (int n = 0; n < most; ++n)
			if (ink[n] * 4 > ink[most]) return n;
	if (phase == FxItem::Out)
		for (int n = fx_strip::frames - 1; n > most; --n)
			if (ink[n] * 4 > ink[most]) return n;
	return most;
}

wxImage GetFxPicture(FxItem const& item) {
	auto data = FxLibrary::Get().GetStrip(item.id);
	if (data.empty()) return {};
	wxLogNull no_messages;
	wxMemoryInputStream stream(data.data(), data.size());
	wxImage image(stream, wxBITMAP_TYPE_JPEG);
	if (!image.IsOk()) return {};
	int width = image.GetWidth() / fx_strip::frames;
	return image.GetSubImage(wxRect(BestPicture(image, item.phase) * width, 0, width, image.GetHeight()));
}

FxGallery::Strip& FxGallery::GetStrip(FxItem const& item) {
	auto it = strips.find(item.id);
	if (it != strips.end()) {
		ages.splice(ages.begin(), ages, it->second.age);
		return it->second;
	}
	if (strips.size() > 400) {
		strips.erase(ages.back());
		ages.pop_back();
	}
	ages.push_front(item.id);
	auto& strip = strips[item.id];
	strip.age = ages.begin();
	auto data = FxLibrary::Get().GetStrip(item.id);
	if (!data.empty()) {
		wxLogNull no_messages;
		wxMemoryInputStream stream(data.data(), data.size());
		wxImage image(stream, wxBITMAP_TYPE_JPEG);
		if (image.IsOk()) {
			strip.image = image;
			strip.still = BestPicture(image, item.phase);
		}
	}
	return strip;
}

wxBitmap const& FxGallery::GetPicture(Strip& strip, int n, wxSize size) {
	if (strip.width != size.x) strip.scaled.clear();
	strip.width = size.x;
	auto& bitmap = strip.scaled[n];
	if (!bitmap.IsOk()) {
		int width = strip.image.GetWidth() / fx_strip::frames;
		auto image = strip.image.GetSubImage(wxRect(n * width, 0, width, strip.image.GetHeight()));
		bitmap = wxBitmap(image.Scale(size.x, size.y, size.x < width ? wxIMAGE_QUALITY_BOX_AVERAGE : wxIMAGE_QUALITY_BICUBIC));
	}
	return bitmap;
}

void FxGallery::OnPaint(wxPaintEvent&) {
	auto const& p = theme::Get();
	wxAutoBufferedPaintDC dc(this);
	dc.SetBackground(wxBrush(p.window));
	dc.Clear();
	dc.SetFont(GetFont());

	if (items.empty()) {
		dc.SetTextForeground(p.dim);
		dc.DrawLabel(empty_text.empty() ? _("No effect matches the filters") : empty_text, GetClientSize(), wxALIGN_CENTER);
		return;
	}

	wxFont little = GetFont();
	little.SetPointSize(std::max(7, little.GetPointSize() - 1));
	wxRect visible = GetClientSize();
	int gap = FromDIP(10), unscrolled;
	CalcUnscrolledPosition(0, 0, nullptr, &unscrolled);
	int first = std::max(0, unscrolled / (card_height + gap)) * columns;
	for (int i = first; i < static_cast<int>(items.size()); ++i) {
		auto rect = CardRect(i);
		if (rect.y > visible.height) break;
		auto const& item = *items[i];
		bool active = &item == selected;
		flat::Round(dc, rect, FromDIP(8), active ? p.accent_soft : i == hover ? p.hover : p.raised, active ? p.accent : p.border);

		wxRect image(rect.x + FromDIP(4), rect.y + FromDIP(4), rect.width - FromDIP(8), (rect.width - FromDIP(8)) * fx_strip::height / fx_strip::width);
		auto& strip = GetStrip(item);
		if (strip.image.IsOk()) {
			dc.DrawBitmap(GetPicture(strip, i == hover ? frame : strip.still, image.GetSize()), image.x, image.y);
			flat::Corners(dc, image, FromDIP(5), active ? p.accent_soft : i == hover ? p.hover : p.raised);
		}
		else {
			dc.SetPen(*wxTRANSPARENT_PEN);
			dc.SetBrush(wxBrush(p.window));
			dc.DrawRectangle(image);
			dc.SetTextForeground(p.dim);
			dc.DrawLabel(_("No picture"), image, wxALIGN_CENTER);
		}

		// Pieces which are larger than the others
		if (simple && item.phase != FxItem::Whole && GetFxLength(item) > 1) {
			dc.SetFont(little);
			auto label = FxPlacesName(item);
			auto size = dc.GetTextExtent(label);
			wxRect badge(image.x + FromDIP(5), image.y + FromDIP(5), size.x + FromDIP(10), size.y + FromDIP(4));
			auto colour = FxPlaceColour(GetFxPlace(item));
			flat::Round(dc, badge, FromDIP(5), theme::Blend(wxColour(24, 26, 36), colour, .55));
			dc.SetTextForeground(*wxWHITE);
			dc.DrawText(label, badge.x + FromDIP(5), badge.y + FromDIP(2));
		}

		int x = rect.x + FromDIP(8), y = image.GetBottom() + FromDIP(5), width = rect.width - FromDIP(16);
		dc.SetFont(GetFont());
		dc.SetTextForeground(p.text);
		wxString title = FxItemTitle(item);
		if (simple) {
			if (active) dc.SetTextForeground(p.accent);
			dc.DrawLabel(wxControl::Ellipsize(title, dc, wxELLIPSIZE_END, width), wxRect(x, image.GetBottom(), width, rect.GetBottom() - image.GetBottom()), wxALIGN_CENTER);
			continue;
		}
		dc.DrawText(wxControl::Ellipsize(title, dc, wxELLIPSIZE_END, width), x, y);
		y += dc.GetCharHeight() + FromDIP(1);

		dc.SetFont(little);
		dc.SetTextForeground(p.dim);
		wxString details = FxPlacesName(item);
		if (item.phase != FxItem::Whole) details += wxString::FromUTF8(" · ") + FxKindName(item.kind);
		if (item.origin == FxItem::Mine) details = _("Mine") + wxString::FromUTF8(" · ") + details;
		if (item.origin == FxItem::Original) details = _("New ones") + wxString::FromUTF8(" · ") + details;
		dc.DrawText(details, x, y);
		if (item.mod) {
			wxSize size = dc.GetTextExtent("MOD");
			wxRect badge(rect.GetRight() - size.x - FromDIP(15), y, size.x + FromDIP(8), size.y);
			flat::Round(dc, badge, FromDIP(4), wxNullColour, p.warn);
			dc.SetTextForeground(p.warn);
			dc.DrawText("MOD", badge.x + FromDIP(4), y);
		}
	}
}
