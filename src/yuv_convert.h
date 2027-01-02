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
/// @file yuv_convert.h
/// @brief Fast conversion of pictures for video decoders and encoders
///
/// swscale gives the same results with its accurate settings, apart from
/// rounding, but it needs several times as long.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

/// Converts BGRX to planar YUV with a quarter of the colours (yuv420p)
class RgbToYuv {
public:
	struct Matrix {
		double red = .2126, blue = .0722; ///< Weights, BT.709
		bool full = false;                ///< Use all values from 0 to 255
	};

	/// @param width,height Have to be even
	RgbToYuv(Matrix const& matrix, int width, int height);

	/// @param source Rows with 4 bytes per pixel
	/// @param target All planes without gaps, GetSize bytes
	void Convert(const unsigned char *source, ptrdiff_t pitch, unsigned char *target);

	static size_t GetSize(int width, int height) { return static_cast<size_t>(width) * height * 3 / 2; }

private:
	int width, height;
	int16_t luma[4], u[4], v[4];
	int luma_offset;
	std::vector<int16_t> full; ///< Colours of one row, with room at both ends
	std::vector<int16_t> half; ///< Eight rows which are already narrow

	void Row(const unsigned char *source, unsigned char *y, int16_t *narrow_u, int16_t *narrow_v);
};

/// Converts planar YUV with a quarter of the colours (yuv420p with 8 or 10
/// bits) to BGRA
class YuvToRgb {
public:
	/// @param width,height Have to be even
	/// @param bits 8 or 10
	YuvToRgb(RgbToYuv::Matrix const& matrix, int width, int height, int bits);

	/// @param planes,pitches Y, U and V
	/// @param target Rows with 4 bytes per pixel and no gaps
	void Convert(const unsigned char *const planes[3], const int pitches[3], unsigned char *target);

private:
	int width, height, bits;
	int16_t light, red_v, green_u, green_v, blue_u;
	int offset;
	std::vector<int16_t> u, v;    ///< Half of a row, with room at both ends
	std::vector<int16_t> row;     ///< A complete one: U and then V

	void Tall(const unsigned char *plane, int pitch, int y, int16_t *out) const;
	void Row(const unsigned char *y, unsigned char *out) const;
};
