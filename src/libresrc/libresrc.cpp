// Copyright (c) 2009, Amar Takhar <verm@aegisub.org>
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

#include "libresrc.h"

#include <algorithm>
#include <map>
#include <vector>

#include <wx/bitmap.h>
#include <wx/bmpbndl.h>
#include <wx/colour.h>
#include <wx/icon.h>
#include <wx/iconbndl.h>
#include <wx/image.h>
#include <wx/intl.h>
#include <wx/mstream.h>

namespace {
bool modern = false;
wxColour line_colour, accent_colour, background_colour;

// These should only ever be used on the GUI thread but declaring them thread_local is the safe way
thread_local std::map<std::tuple<const LibresrcBlob *, int, int>, wxBitmapBundle> bundle_cache;
thread_local std::map<const LibresrcBlob *, wxIconBundle> icon_cache;

/// The line icons use pure red, green and blue as placeholders for the actual colours
wxImage Recolour(wxImage img) {
	auto data = img.GetData();
	for (int i = 0, n = img.GetWidth() * img.GetHeight(); i < n; ++i, data += 3) {
		int r = data[0], g = data[1], b = data[2], sum = std::max(1, r + g + b);
		auto mix = [=](int line, int accent, int bg) { return static_cast<unsigned char>((line * r + accent * g + bg * b) / sum); };
		data[0] = mix(line_colour.Red(), accent_colour.Red(), background_colour.Red());
		data[1] = mix(line_colour.Green(), accent_colour.Green(), background_colour.Green());
		data[2] = mix(line_colour.Blue(), accent_colour.Blue(), background_colour.Blue());
	}
	return img;
}

wxImage LoadIcon(LibresrcBlob const& blob, int dir) {
	static const auto lookup = [] {
		std::map<const unsigned char *, LibresrcModernIcon const *> map;
		for (auto const& icon : modern_icons)
			map[icon.classic] = &icon;
		return map;
	}();
	auto it = lookup.find(blob.data);
	// Icons without a classic version only exist as line icons
	bool use_modern = it != lookup.end() && (modern || it->second->classic == it->second->data);
	wxMemoryInputStream mem(use_modern ? it->second->data : blob.data, use_modern ? it->second->size : blob.size);
	wxImage img(mem);
	if (use_modern)
		img = Recolour(img);
	return dir == wxLayout_RightToLeft ? img.Mirror() : img;
}
}

void libresrc_set_icon_style(bool use_modern, wxColour const& line, wxColour const& accent, wxColour const& background) {
	modern = use_modern;
	line_colour = line;
	accent_colour = accent;
	background_colour = background;
	bundle_cache.clear();
	icon_cache.clear();
}

wxBitmap libresrc_getimage(const unsigned char *buff, size_t size, int dir) {
	wxMemoryInputStream mem(buff, size);
	if (dir != wxLayout_RightToLeft)
		return wxBitmap(wxImage(mem));
	return wxBitmap(wxImage(mem).Mirror());
}

wxIcon libresrc_geticon(const unsigned char *buff, size_t size) {
	wxMemoryInputStream mem(buff, size);
	wxIcon icon;
	icon.CopyFromBitmap(wxBitmap(wxImage(mem)));
	return icon;
}

wxBitmapBundle libresrc_getbitmapbundle(const LibresrcBlob *images, size_t count, int height, int dir) {
	auto key = std::make_tuple(images, height, dir);

	if (auto cached = bundle_cache.find(key); cached != bundle_cache.end()) {
		return cached->second;
	}

	wxVector<wxBitmap> bitmaps;
	bitmaps.reserve(count);
	for (size_t i = 0; i < count; i++) {
		bitmaps.push_back(wxBitmap(LoadIcon(images[i], dir)));
		bitmaps.back().SetScaleFactor(double(images[i].scale) / height);
	}

	auto bundle = wxBitmapBundle::FromBitmaps(bitmaps);
	bundle_cache[key] = bundle;

	return bundle;
}

wxIconBundle libresrc_geticonbundle(const LibresrcBlob *images, size_t count) {
	if (auto cached = icon_cache.find(images); cached != icon_cache.end()) {
		return cached->second;
	}

	wxIconBundle bundle;
	for (size_t i = 0; i < count; i++) {
		wxIcon icon;
		icon.CopyFromBitmap(wxBitmap(LoadIcon(images[i], wxLayout_LeftToRight)));
		bundle.AddIcon(icon);
	}

	icon_cache[images] = bundle;

	return bundle;
}
