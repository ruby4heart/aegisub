// Copyright (c) 2007, Rodrigo Braz Monteiro
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//
//   * Redistributions of source code must retain the above copyright notice,
//     this list of conditions and the following disclaimer.
//   * Redistributions in binary form must reproduce the above copyright notice,
//     this list of conditions and the following disclaimer in the documentation
//     and/or other materials provided with the distribution.
//   * Neither the name of the Aegisub Group nor the names of its contributors
//     may be used to endorse or promote products derived from this software
//     without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
// ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE
// LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
// CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
// SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
// CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
// ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
// POSSIBILITY OF SUCH DAMAGE.
//
// Aegisub Project http://www.aegisub.org/

/// @file video_provider_dummy.cpp
/// @brief Video provider returning a constant frame
/// @ingroup video_input
///

#include "video_provider_dummy.h"

#include "colorspace.h"
#include "video_frame.h"

#include <libaegisub/color.h>
#include <libaegisub/exception.h>
#include <libaegisub/split.h>
#include <libaegisub/util.h>

#include <libaegisub/format.h>
#include <boost/gil.hpp>

#include <cmath>
#include <limits>
#include <wx/image.h>
#include <wx/log.h>

namespace {
std::string DecodePath(std::string const& str) {
	std::string ret;
	for (size_t i = 0; i < str.size(); ++i) {
		if (str[i] == '%' && i + 2 < str.size()) {
			ret += static_cast<char>(strtol(str.substr(i + 1, 2).c_str(), nullptr, 16));
			i += 2;
		}
		else
			ret += str[i];
	}
	return ret;
}

/// Fill everything with a picture, cut off what is too much
bool DrawPicture(unsigned char *out, int width, int height, std::string const& path) {
	wxLogNull no_messages;
	wxImage image(wxString::FromUTF8(path));
	if (!image.IsOk()) return false;
	double scale = std::max(static_cast<double>(width) / image.GetWidth(), static_cast<double>(height) / image.GetHeight());
	int w = std::max(width, static_cast<int>(std::lround(image.GetWidth() * scale))), h = std::max(height, static_cast<int>(std::lround(image.GetHeight() * scale)));
	image.Rescale(w, h, scale < 1 ? wxIMAGE_QUALITY_BOX_AVERAGE : wxIMAGE_QUALITY_BICUBIC);
	auto data = image.GetData();
	for (int y = 0; y < height; ++y) {
		auto in = data + (static_cast<size_t>(y + (h - height) / 2) * w + (w - width) / 2) * 3;
		for (int x = 0; x < width; ++x, in += 3, out += 4)
			out[0] = in[2], out[1] = in[1], out[2] = in[0], out[3] = 0;
	}
	return true;
}

/// Diagonal gradient. The noise keeps it free of visible steps.
void DrawGradient(unsigned char *out, int width, int height, agi::Color from, agi::Color to) {
	unsigned noise = 1;
	double a[] = {static_cast<double>(from.b), static_cast<double>(from.g), static_cast<double>(from.r)}, b[] = {static_cast<double>(to.b), static_cast<double>(to.g), static_cast<double>(to.r)};
	for (int y = 0; y < height; ++y)
		for (int x = 0; x < width; ++x, out += 4) {
			double t = (static_cast<double>(x) / width * .35 + static_cast<double>(y) / height * .65);
			noise = noise * 1103515245 + 12345;
			double shake = (noise >> 16 & 255) / 255.;
			for (int i = 0; i < 3; ++i) out[i] = static_cast<unsigned char>(a[i] + (b[i] - a[i]) * t + shake);
			out[3] = 0;
		}
}

constexpr ptrdiff_t max_dummy_frame_bytes = 256 * 1024 * 1024;

ptrdiff_t checked_frame_size(int width, int height) {
	if (width <= 0 || height <= 0)
		throw VideoOpenError("Dummy video resolution must be positive");
	if (width > std::numeric_limits<int>::max() / 4)
		throw VideoOpenError("Dummy video width is too large");

	if (height > max_dummy_frame_bytes / 4 / width)
		throw VideoOpenError("Dummy video frame is too large");

	return width * height * 4;
}
}

DummyVideoProvider::DummyVideoProvider(agi::vfr::Framerate fps, int frames, int width, int height, agi::Color colour, std::string const& pattern)
: framecount(frames)
, fps(fps)
, width(width)
, height(height)
{
	if (frames <= 0)
		throw VideoOpenError("Dummy video frame count must be positive");

	data.resize(checked_frame_size(width, height));

	auto red = colour.r;
	auto green = colour.g;
	auto blue = colour.b;

	using namespace boost::gil;
	auto dst = interleaved_view(width, height, (bgra8_pixel_t*)data.data(), 4 * width);

	bgra8_pixel_t colors[2] = {
		bgra8_pixel_t(blue, green, red, 0),
		bgra8_pixel_t(blue, green, red, 0)
	};

	if (pattern.size() > 1 && pattern[0] == 'i' && DrawPicture(data.data(), width, height, DecodePath(pattern.substr(1))))
		return;
	if (pattern.size() == 7 && pattern[0] == 'g')
		DrawGradient(data.data(), width, height, colour, agi::Color("#" + pattern.substr(1)));
	else if (pattern == "c") {
		// Generate light version
		unsigned char h, s, l;
		rgb_to_hsl(red, blue, green, &h, &s, &l);
		l += 24;
		if (l < 24) l -= 48;
		hsl_to_rgb(h, s, l, &red, &blue, &green);
		colors[1] = bgra8_pixel_t(blue, green, red, 0);

		// Divide into a 8x8 grid and use light colours when row % 2 != col % 2
		auto out = dst.begin();
		for (int y = 0; y < height; ++y)
			for (int x = 0; x < width; ++x)
				*out++ = colors[((y / 8) & 1) != ((x / 8) & 1)];
	}
	else {
		fill_pixels(dst, colors[0]);
	}
}

std::optional<agi::vfr::Framerate> DummyVideoProvider::TryParseFramerate(std::string fps_string) {
	using agi::util::try_parse;

	double fps_double;
	if (try_parse(fps_string, &fps_double)) {
		try {
			return agi::vfr::Framerate(fps_double);
		} catch (agi::vfr::InvalidFramerate) {
			return {};
		}
	} else {
		std::vector<std::string> numden;
		agi::Split(numden, fps_string, '/');
		if (numden.size() != 2)
			return {};

		int num, den;
		if (!try_parse(numden[0], &num)) return {};
		if (!try_parse(numden[1], &den)) return {};

		try {
			return agi::vfr::Framerate(num, den);
		} catch (agi::vfr::InvalidFramerate) {
			return {};
		}
	}
}

std::string DummyVideoProvider::MakeFilename(std::string fps, int frames, int width, int height, agi::Color colour, bool pattern) {
	return MakeFilename(fps, frames, width, height, colour, pattern ? "c" : "");
}

std::string DummyVideoProvider::MakeFilename(std::string fps, int frames, int width, int height, agi::Color colour, std::string const& pattern) {
	return agi::format("?dummy:%s:%d:%d:%d:%d:%d:%d:%s", fps, frames, width, height, (int)colour.r, (int)colour.g, (int)colour.b, pattern);
}

std::string DummyVideoProvider::EncodePath(std::string const& path) {
	std::string ret;
	for (unsigned char c : path) {
		if (isalnum(c) || c == '-' || c == '_' || c == '.') ret += c;
		else ret += agi::format("%%%02X", static_cast<int>(c));
	}
	return ret;
}

void DummyVideoProvider::GetFrame(int, VideoFrame &frame) {
	frame.data    = data;
	frame.width   = width;
	frame.height  = height;
	frame.pitch   = width * 4;
	frame.flipped = false;
}

namespace agi { class BackgroundRunner; }
std::unique_ptr<VideoProvider> CreateDummyVideoProvider(agi::fs::path const& filename, agi::ycbcr::Header, agi::BackgroundRunner *) {
	// Use filename.generic_string here so forward slashes stay as they are
	if (!filename.generic_string().starts_with("?dummy"))
		return {};

	std::vector<std::string> toks;
	auto fields = filename.generic_string().substr(7);
	agi::Split(toks, fields, ':');
	if (toks.size() != 8)
		throw VideoOpenError("Too few fields in dummy video parameter list");

	size_t i = 0;
	int frames, width, height, red, green, blue;

	using agi::util::try_parse;
	auto fps = DummyVideoProvider::TryParseFramerate(toks[i++]);
	if (!fps.has_value())				throw VideoOpenError("Unable to parse fps field in dummy video parameter list");
	if (!try_parse(toks[i++], &frames)) throw VideoOpenError("Unable to parse framecount field in dummy video parameter list");
	if (!try_parse(toks[i++], &width))  throw VideoOpenError("Unable to parse width field in dummy video parameter list");
	if (!try_parse(toks[i++], &height)) throw VideoOpenError("Unable to parse height field in dummy video parameter list");
	if (!try_parse(toks[i++], &red))    throw VideoOpenError("Unable to parse red colour field in dummy video parameter list");
	if (!try_parse(toks[i++], &green))  throw VideoOpenError("Unable to parse green colour field in dummy video parameter list");
	if (!try_parse(toks[i++], &blue))   throw VideoOpenError("Unable to parse blue colour field in dummy video parameter list");

	return std::make_unique<DummyVideoProvider>(fps.value(), frames, width, height, agi::Color(red, green, blue), toks[i]);
}
