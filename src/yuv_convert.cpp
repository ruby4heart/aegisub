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
/// @file yuv_convert.cpp
/// @see yuv_convert.h

#include "yuv_convert.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(__x86_64__) || defined(_M_X64)
#define FX_SSE2
#include <emmintrin.h>
#endif

namespace {
/// Bicubic filter for half of the size, from the middle to the outside
constexpr int16_t taps[] = {7142, 1971, -691, -230};
constexpr int16_t filter[] = {taps[3], taps[2], taps[1], taps[0], taps[0], taps[1], taps[2], taps[3]};
constexpr int padding = 8;

unsigned char Clip(int value) { return static_cast<unsigned char>(std::clamp(value, 0, 255)); }

#ifdef FX_SSE2
/// Weighted sums of four pixels
__m128i Weigh(__m128i pixels, __m128i weights) {
	__m128i zero = _mm_setzero_si128();
	__m128 a = _mm_castsi128_ps(_mm_madd_epi16(_mm_unpacklo_epi8(pixels, zero), weights));
	__m128 b = _mm_castsi128_ps(_mm_madd_epi16(_mm_unpackhi_epi8(pixels, zero), weights));
	return _mm_add_epi32(_mm_castps_si128(_mm_shuffle_ps(a, b, _MM_SHUFFLE(2, 0, 2, 0))), _mm_castps_si128(_mm_shuffle_ps(a, b, _MM_SHUFFLE(3, 1, 3, 1))));
}

/// Sums of the four numbers in each of four registers
__m128i Sums(__m128i a, __m128i b, __m128i c, __m128i d) {
	__m128i ab = _mm_add_epi32(_mm_unpacklo_epi32(a, b), _mm_unpackhi_epi32(a, b));
	__m128i cd = _mm_add_epi32(_mm_unpacklo_epi32(c, d), _mm_unpackhi_epi32(c, d));
	return _mm_add_epi32(_mm_unpacklo_epi64(ab, cd), _mm_unpackhi_epi64(ab, cd));
}
#endif

/// Half as many values, the row needs room at both ends
void Narrow(int16_t *row, int width, int16_t *out) {
	for (int i = 1; i <= 4; ++i) row[-i] = row[0], row[width - 1 + i] = row[width - 1];
	int n = 0;
#ifdef FX_SSE2
	__m128i f = _mm_loadu_si128(reinterpret_cast<const __m128i *>(filter)), half = _mm_set1_epi32(1 << 13);
	auto part = [&](int i) { return _mm_madd_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(row + 2 * i - 3)), f); };
	for (; n + 8 <= width / 2; n += 8) {
		__m128i a = Sums(part(n), part(n + 1), part(n + 2), part(n + 3)), b = Sums(part(n + 4), part(n + 5), part(n + 6), part(n + 7));
		_mm_storeu_si128(reinterpret_cast<__m128i *>(out + n), _mm_packs_epi32(_mm_srai_epi32(_mm_add_epi32(a, half), 14), _mm_srai_epi32(_mm_add_epi32(b, half), 14)));
	}
#endif
	for (; n < width / 2; ++n) {
		int sum = 1 << 13;
		for (int k = 0; k < 8; ++k) sum += row[2 * n - 3 + k] * filter[k];
		out[n] = static_cast<int16_t>(std::clamp(sum >> 14, -32768, 32767));
	}
}

/// One row out of eight
void Blend(const int16_t *const rows[8], int width, unsigned char *out) {
	constexpr int round = (128 << 21) + (1 << 20);
	int n = 0;
#ifdef FX_SSE2
	__m128i offset = _mm_set1_epi32(round), pairs[4];
	for (int k = 0; k < 4; ++k) pairs[k] = _mm_unpacklo_epi16(_mm_set1_epi16(filter[2 * k]), _mm_set1_epi16(filter[2 * k + 1]));
	auto eight = [&](int at) {
		__m128i low = offset, high = offset;
		for (int k = 0; k < 4; ++k) {
			__m128i a = _mm_loadu_si128(reinterpret_cast<const __m128i *>(rows[2 * k] + at)), b = _mm_loadu_si128(reinterpret_cast<const __m128i *>(rows[2 * k + 1] + at));
			low = _mm_add_epi32(low, _mm_madd_epi16(_mm_unpacklo_epi16(a, b), pairs[k]));
			high = _mm_add_epi32(high, _mm_madd_epi16(_mm_unpackhi_epi16(a, b), pairs[k]));
		}
		return _mm_packs_epi32(_mm_srai_epi32(low, 21), _mm_srai_epi32(high, 21));
	};
	for (; n + 16 <= width; n += 16)
		_mm_storeu_si128(reinterpret_cast<__m128i *>(out + n), _mm_packus_epi16(eight(n), eight(n + 8)));
#endif
	for (; n < width; ++n) {
		int sum = round;
		for (int k = 0; k < 8; ++k) sum += rows[k][n] * filter[k];
		out[n] = Clip(sum >> 21);
	}
}
}

RgbToYuv::RgbToYuv(Matrix const& matrix, int width, int height)
: width(width)
, height(height)
, full(2 * (width + 2 * padding))
, half(8 * width)
{
	double kr = matrix.red, kb = matrix.blue, kg = 1 - kr - kb;
	double light = (matrix.full ? 1. : 219. / 255) * 32768, colour = (matrix.full ? 1. : 224. / 255) * 32768;
	auto set = [](int16_t (&to)[4], double b, double g, double r, double sum) {
		to[0] = static_cast<int16_t>(std::lround(b));
		to[2] = static_cast<int16_t>(std::lround(r));
		// Grey has to stay grey, and white has to stay white
		to[1] = static_cast<int16_t>(std::lround(sum) - to[0] - to[2]);
		to[3] = 0;
		(void)g;
	};
	set(luma, kb * light, kg * light, kr * light, light);
	set(u, .5 * colour, -.5 * kg / (1 - kb) * colour, -.5 * kr / (1 - kb) * colour, 0);
	set(v, -.5 * kb / (1 - kr) * colour, -.5 * kg / (1 - kr) * colour, .5 * colour, 0);
	luma_offset = ((matrix.full ? 0 : 16) << 15) + (1 << 14);
}

void RgbToYuv::Row(const unsigned char *source, unsigned char *y, int16_t *narrow_u, int16_t *narrow_v) {
	int16_t *wide_u = full.data() + padding, *wide_v = wide_u + width + 2 * padding;
	int n = 0;
#ifdef FX_SSE2
	__m128i wl = _mm_unpacklo_epi64(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(luma)), _mm_loadl_epi64(reinterpret_cast<const __m128i *>(luma)));
	__m128i wu = _mm_unpacklo_epi64(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(u)), _mm_loadl_epi64(reinterpret_cast<const __m128i *>(u)));
	__m128i wv = _mm_unpacklo_epi64(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(v)), _mm_loadl_epi64(reinterpret_cast<const __m128i *>(v)));
	__m128i light = _mm_set1_epi32(luma_offset), half = _mm_set1_epi32(128);
	for (; n + 8 <= width; n += 8) {
		__m128i a = _mm_loadu_si128(reinterpret_cast<const __m128i *>(source + 4 * n)), b = _mm_loadu_si128(reinterpret_cast<const __m128i *>(source + 4 * n + 16));
		__m128i l = _mm_packs_epi32(_mm_srai_epi32(_mm_add_epi32(Weigh(a, wl), light), 15), _mm_srai_epi32(_mm_add_epi32(Weigh(b, wl), light), 15));
		_mm_storel_epi64(reinterpret_cast<__m128i *>(y + n), _mm_packus_epi16(l, l));
		_mm_storeu_si128(reinterpret_cast<__m128i *>(wide_u + n), _mm_packs_epi32(_mm_srai_epi32(_mm_add_epi32(Weigh(a, wu), half), 8), _mm_srai_epi32(_mm_add_epi32(Weigh(b, wu), half), 8)));
		_mm_storeu_si128(reinterpret_cast<__m128i *>(wide_v + n), _mm_packs_epi32(_mm_srai_epi32(_mm_add_epi32(Weigh(a, wv), half), 8), _mm_srai_epi32(_mm_add_epi32(Weigh(b, wv), half), 8)));
	}
#endif
	for (; n < width; ++n) {
		auto weigh = [p = source + 4 * n](const int16_t *w) { return p[0] * w[0] + p[1] * w[1] + p[2] * w[2]; };
		y[n] = Clip((weigh(luma) + luma_offset) >> 15);
		wide_u[n] = static_cast<int16_t>((weigh(u) + 128) >> 8);
		wide_v[n] = static_cast<int16_t>((weigh(v) + 128) >> 8);
	}
	Narrow(wide_u, width, narrow_u);
	Narrow(wide_v, width, narrow_v);
}

void RgbToYuv::Convert(const unsigned char *source, ptrdiff_t pitch, unsigned char *target) {
	unsigned char *y = target, *cb = y + static_cast<size_t>(width) * height, *cr = cb + static_cast<size_t>(width / 2) * (height / 2);
	int done = 0;
	auto narrow = [&](int row) { return half.data() + static_cast<size_t>(row & 7) * width; };
	for (int n = 0; n < height / 2; ++n) {
		for (int last = std::min(2 * n + 4, height - 1); done <= last; ++done)
			Row(source + done * pitch, y + static_cast<size_t>(done) * width, narrow(done), narrow(done) + width / 2);
		const int16_t *us[8], *vs[8];
		for (int k = 0; k < 8; ++k) {
			us[k] = narrow(std::clamp(2 * n - 3 + k, 0, height - 1));
			vs[k] = us[k] + width / 2;
		}
		Blend(us, width / 2, cb + static_cast<size_t>(n) * (width / 2));
		Blend(vs, width / 2, cr + static_cast<size_t>(n) * (width / 2));
	}
}

namespace {
/// Bicubic filter for twice the size, from the nearest to the farthest
constexpr int16_t up[] = {14285, 3942, -1382, -461};

/// Twice as many values, needs room at both ends
void Widen(int16_t *half, int width, int16_t *out) {
	int n = 0, count = width / 2;
	for (int i = 1; i <= 2; ++i) half[-i] = half[0], half[count - 1 + i] = half[count - 1];
#ifdef FX_SSE2
	// Left: -2 -1 0 1, right: -1 0 1 2
	__m128i l1 = _mm_unpacklo_epi16(_mm_set1_epi16(up[3]), _mm_set1_epi16(up[1])), l2 = _mm_unpacklo_epi16(_mm_set1_epi16(up[0]), _mm_set1_epi16(up[2]));
	__m128i r1 = _mm_unpacklo_epi16(_mm_set1_epi16(up[2]), _mm_set1_epi16(up[0])), r2 = _mm_unpacklo_epi16(_mm_set1_epi16(up[1]), _mm_set1_epi16(up[3]));
	__m128i round = _mm_set1_epi32(1 << 13);
	auto at = [&](int i) { return _mm_loadu_si128(reinterpret_cast<const __m128i *>(half + i)); };
	auto sum = [&](__m128i ab, __m128i cd, __m128i f, __m128i g) { return _mm_srai_epi32(_mm_add_epi32(_mm_add_epi32(_mm_madd_epi16(ab, f), _mm_madd_epi16(cd, g)), round), 14); };
	for (; n + 8 <= count; n += 8) {
		__m128i a = at(n - 2), b = at(n - 1), c = at(n), d = at(n + 1), e = at(n + 2);
		__m128i left = _mm_packs_epi32(sum(_mm_unpacklo_epi16(a, b), _mm_unpacklo_epi16(c, d), l1, l2), sum(_mm_unpackhi_epi16(a, b), _mm_unpackhi_epi16(c, d), l1, l2));
		__m128i right = _mm_packs_epi32(sum(_mm_unpacklo_epi16(b, c), _mm_unpacklo_epi16(d, e), r1, r2), sum(_mm_unpackhi_epi16(b, c), _mm_unpackhi_epi16(d, e), r1, r2));
		_mm_storeu_si128(reinterpret_cast<__m128i *>(out + 2 * n), _mm_unpacklo_epi16(left, right));
		_mm_storeu_si128(reinterpret_cast<__m128i *>(out + 2 * n + 8), _mm_unpackhi_epi16(left, right));
	}
#endif
	for (; n < count; ++n) {
		auto p = half + n;
		out[2 * n] = static_cast<int16_t>((p[-2] * up[3] + p[-1] * up[1] + p[0] * up[0] + p[1] * up[2] + (1 << 13)) >> 14);
		out[2 * n + 1] = static_cast<int16_t>((p[-1] * up[2] + p[0] * up[0] + p[1] * up[1] + p[2] * up[3] + (1 << 13)) >> 14);
	}
}
}

YuvToRgb::YuvToRgb(RgbToYuv::Matrix const& matrix, int width, int height, int bits)
: width(width)
, height(height)
, bits(bits)
, u(width / 2 + 2 * padding)
, v(width / 2 + 2 * padding)
, row(2 * width)
{
	double kr = matrix.red, kb = matrix.blue, kg = 1 - kr - kb;
	// The samples get 6 bits more, these factors have 13
	double y = (matrix.full ? 1. : 255. / 219) * 8192, colour = (matrix.full ? 1. : 255. / 224) * 8192;
	auto set = [](int16_t& to, double value) { to = static_cast<int16_t>(std::lround(value)); };
	set(light, y);
	set(red_v, 2 * (1 - kr) * colour);
	set(blue_u, 2 * (1 - kb) * colour);
	set(green_u, -2 * kb * (1 - kb) / kg * colour);
	set(green_v, -2 * kr * (1 - kr) / kg * colour);
	offset = (1 << 18) - (matrix.full ? 0 : static_cast<int>(std::lround(16 * 64 * y)));
}

/// Colours for one row, which is between two rows of the plane
void YuvToRgb::Tall(const unsigned char *plane, int pitch, int y, int16_t *out) const {
	int count = width / 2, rows = height / 2, middle = y / 2, side = y % 2 ? 1 : -1;
	const unsigned char *from[4];
	// From the nearest to the farthest, like the filter
	int which[4] = {middle, middle + side, middle - side, middle + 2 * side};
	for (int k = 0; k < 4; ++k) from[k] = plane + static_cast<ptrdiff_t>(std::clamp(which[k], 0, rows - 1)) * pitch;
	// 6 bits more than 8
	int shift = bits == 8 ? 8 : 10, grey = 1 << (bits - 1), n = 0;
#ifdef FX_SSE2
	__m128i f = _mm_unpacklo_epi16(_mm_set1_epi16(up[0]), _mm_set1_epi16(up[1])), g = _mm_unpacklo_epi16(_mm_set1_epi16(up[2]), _mm_set1_epi16(up[3]));
	__m128i round = _mm_set1_epi32(1 << (shift - 1)), middle_grey = _mm_set1_epi16(static_cast<int16_t>(grey)), zero = _mm_setzero_si128(), by = _mm_cvtsi32_si128(shift);
	for (; n + 8 <= count; n += 8) {
		auto load = [&](int k) {
			__m128i value = bits == 8 ? _mm_unpacklo_epi8(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(from[k] + n)), zero) :
				_mm_loadu_si128(reinterpret_cast<const __m128i *>(from[k] + 2 * n));
			return _mm_sub_epi16(value, middle_grey);
		};
		__m128i a = load(0), b = load(1), c = load(2), d = load(3);
		__m128i low = _mm_add_epi32(_mm_add_epi32(_mm_madd_epi16(_mm_unpacklo_epi16(a, b), f), _mm_madd_epi16(_mm_unpacklo_epi16(c, d), g)), round);
		__m128i high = _mm_add_epi32(_mm_add_epi32(_mm_madd_epi16(_mm_unpackhi_epi16(a, b), f), _mm_madd_epi16(_mm_unpackhi_epi16(c, d), g)), round);
		_mm_storeu_si128(reinterpret_cast<__m128i *>(out + n), _mm_packs_epi32(_mm_sra_epi32(low, by), _mm_sra_epi32(high, by)));
	}
#endif
	for (; n < count; ++n) {
		int sum = 1 << (shift - 1);
		for (int k = 0; k < 4; ++k) sum += ((bits == 8 ? from[k][n] : from[k][2 * n] | from[k][2 * n + 1] << 8) - grey) * up[k];
		out[n] = static_cast<int16_t>(sum >> shift);
	}
}

void YuvToRgb::Row(const unsigned char *y, unsigned char *out) const {
	const int16_t *us = row.data(), *vs = us + width;
	int n = 0;
#ifdef FX_SSE2
	auto pair = [](int16_t a, int16_t b) { return _mm_unpacklo_epi16(_mm_set1_epi16(a), _mm_set1_epi16(b)); };
	__m128i red = pair(light, red_v), blue = pair(light, blue_u), green = pair(light, green_u), more_green = pair(green_v, 0);
	__m128i add = _mm_set1_epi32(offset), zero = _mm_setzero_si128(), solid = _mm_set1_epi8(-1);
	for (; n + 8 <= width; n += 8) {
		__m128i l = bits == 8 ? _mm_slli_epi16(_mm_unpacklo_epi8(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(y + n)), zero), 6) :
			_mm_slli_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(y + 2 * n)), 4);
		__m128i cu = _mm_loadu_si128(reinterpret_cast<const __m128i *>(us + n)), cv = _mm_loadu_si128(reinterpret_cast<const __m128i *>(vs + n));
		__m128i lu1 = _mm_unpacklo_epi16(l, cu), lu2 = _mm_unpackhi_epi16(l, cu), lv1 = _mm_unpacklo_epi16(l, cv), lv2 = _mm_unpackhi_epi16(l, cv);
		auto finish = [&](__m128i a, __m128i b) { return _mm_packs_epi32(_mm_srai_epi32(_mm_add_epi32(a, add), 19), _mm_srai_epi32(_mm_add_epi32(b, add), 19)); };
		__m128i r = finish(_mm_madd_epi16(lv1, red), _mm_madd_epi16(lv2, red)), b = finish(_mm_madd_epi16(lu1, blue), _mm_madd_epi16(lu2, blue));
		__m128i g = finish(_mm_add_epi32(_mm_madd_epi16(lu1, green), _mm_madd_epi16(_mm_unpacklo_epi16(cv, zero), more_green)),
			_mm_add_epi32(_mm_madd_epi16(lu2, green), _mm_madd_epi16(_mm_unpackhi_epi16(cv, zero), more_green)));
		__m128i bg = _mm_unpacklo_epi8(_mm_packus_epi16(b, b), _mm_packus_epi16(g, g)), ra = _mm_unpacklo_epi8(_mm_packus_epi16(r, r), solid);
		_mm_storeu_si128(reinterpret_cast<__m128i *>(out + 4 * n), _mm_unpacklo_epi16(bg, ra));
		_mm_storeu_si128(reinterpret_cast<__m128i *>(out + 4 * n + 16), _mm_unpackhi_epi16(bg, ra));
	}
#endif
	for (; n < width; ++n) {
		int l = (bits == 8 ? y[n] << 6 : (y[2 * n] | y[2 * n + 1] << 8) << 4) * light + offset;
		out[4 * n] = Clip((l + us[n] * blue_u) >> 19);
		out[4 * n + 1] = Clip((l + us[n] * green_u + vs[n] * green_v) >> 19);
		out[4 * n + 2] = Clip((l + vs[n] * red_v) >> 19);
		out[4 * n + 3] = 255;
	}
}

void YuvToRgb::Convert(const unsigned char *const planes[3], const int pitches[3], unsigned char *target) {
	for (int y = 0; y < height; ++y) {
		Tall(planes[1], pitches[1], y, u.data() + padding);
		Tall(planes[2], pitches[2], y, v.data() + padding);
		Widen(u.data() + padding, width, row.data());
		Widen(v.data() + padding, width, row.data() + width);
		Row(planes[0] + static_cast<ptrdiff_t>(y) * pitches[0], target + static_cast<size_t>(y) * width * 4);
	}
}
