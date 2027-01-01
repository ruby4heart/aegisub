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
/// @file sound.h
/// @brief Calculations with sound: spectra, other sample rates, onsets and beats

#pragma once

#include <complex>
#include <cstdint>
#include <functional>
#include <vector>

namespace hearing {
/// Fourier transform for one size, which has to be a power of two
class Fft {
	int size;
	std::vector<int> order;
	std::vector<std::complex<float>> turns;
public:
	Fft(int size);
	void Forward(std::complex<float> *data) const;
	/// Not divided by the size
	void Backward(std::complex<float> *data) const;
};

/// Changes the sample rate of sound which comes in pieces
class Resampler {
	double step, position;
	int reach;                  ///< Samples on both sides which are needed
	std::vector<float> curve;   ///< Windowed sinc
	std::vector<float> history;
	int64_t first;              ///< Number of the first sample in the history
public:
	Resampler(double from, double to);
	void Push(const float *samples, size_t count, std::vector<float>& out);
	/// Get what is still missing at the end
	void Finish(std::vector<float>& out);
};

/// How much louder the sound gets at each moment
/// @param hop Samples per step
std::vector<float> Onsets(std::vector<float> const& sound, int rate, int hop, float low, float high);

/// Loudness in dB
std::vector<float> Loudness(std::vector<float> const& sound, int hop, int window);

struct Beats {
	double tempo = 0;            ///< Beats per minute
	std::vector<double> times;   ///< In seconds
	std::vector<float> strength; ///< 0 to 1, how clearly each one can be heard
};

/// Find the beats of music
/// @param sound Mono
/// @param progress Called with 0 to 1. Returns false to stop.
Beats FindBeats(std::vector<float> const& sound, int rate, std::function<bool (double)> const& progress = {});
}
