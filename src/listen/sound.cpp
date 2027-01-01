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
/// @file sound.cpp
/// @see sound.h

#include "sound.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

namespace hearing {
Fft::Fft(int size) : size(size), order(size), turns(size / 2) {
	for (int i = 1, j = 0; i < size; ++i) {
		int bit = size >> 1;
		for (; j & bit; bit >>= 1) j ^= bit;
		j ^= bit;
		order[i] = j;
	}
	for (int i = 0; i < size / 2; ++i)
		turns[i] = std::complex<float>(std::polar(1., -2 * std::numbers::pi * i / size));
}

void Fft::Forward(std::complex<float> *data) const {
	for (int i = 0; i < size; ++i)
		if (i < order[i]) std::swap(data[i], data[order[i]]);
	for (int half = 1; half < size; half *= 2) {
		int step = size / 2 / half;
		for (int i = 0; i < size; i += half * 2) {
			for (int k = 0; k < half; ++k) {
				float wr = turns[k * step].real(), wi = turns[k * step].imag();
				auto& a = data[i + k];
				auto& b = data[i + k + half];
				float br = b.real() * wr - b.imag() * wi, bi = b.real() * wi + b.imag() * wr;
				b = {a.real() - br, a.imag() - bi};
				a = {a.real() + br, a.imag() + bi};
			}
		}
	}
}

void Fft::Backward(std::complex<float> *data) const {
	for (int i = 0; i < size; ++i) data[i] = std::conj(data[i]);
	Forward(data);
	for (int i = 0; i < size; ++i) data[i] = std::conj(data[i]);
}

namespace {
constexpr int phases = 256;
}

Resampler::Resampler(double from, double to) : step(from / to), position(0), first(0) {
	// Everything the new rate can't have has to go away
	double cut = std::min(1., to / from) * .94;
	reach = static_cast<int>(std::ceil(16 / cut));
	curve.resize((2 * reach + 1) * phases + 1);
	for (size_t i = 0; i < curve.size(); ++i) {
		double x = static_cast<double>(i) / phases - reach - .5;
		double window = std::abs(x) >= reach + .5 ? 0 : .5 + .5 * std::cos(std::numbers::pi * x / (reach + .5));
		double a = std::numbers::pi * x * cut;
		curve[i] = static_cast<float>((std::abs(a) < 1e-9 ? 1 : std::sin(a) / a) * cut * window);
	}
	history.assign(reach, 0);
	first = -reach;
}

void Resampler::Push(const float *samples, size_t count, std::vector<float>& out) {
	history.insert(history.end(), samples, samples + count);
	int64_t end = first + static_cast<int64_t>(history.size());
	while (true) {
		int64_t middle = std::llround(position);
		if (middle + reach >= end) break;
		// Place on the curve of the sample which is the farthest to the left
		double at = (position - middle + .5) * phases;
		double sum = 0;
		int index = static_cast<int>(at);
		float part = static_cast<float>(at - index);
		const float *in = history.data() + (middle - reach - first);
		// The curve is symmetric, so the direction doesn't matter
		for (int i = 0; i <= 2 * reach; ++i) {
			int c = (2 * reach - i) * phases + index;
			sum += in[i] * (curve[c] + (curve[std::min<size_t>(c + 1, curve.size() - 1)] - curve[c]) * part);
		}
		out.push_back(static_cast<float>(sum));
		position += step;
	}
	int64_t keep = std::llround(position) - reach;
	if (keep > first) {
		int64_t drop = std::min<int64_t>(keep - first, history.size());
		history.erase(history.begin(), history.begin() + drop);
		first += drop;
	}
}

void Resampler::Finish(std::vector<float>& out) {
	std::vector<float> silence(reach + 1);
	Push(silence.data(), silence.size(), out);
}

std::vector<float> Onsets(std::vector<float> const& sound, int rate, int hop, float low, float high) {
	constexpr int bands = 40;
	int size = 512;
	while (size < rate / 24) size *= 2;
	Fft fft(size);
	auto mel = [](double f) { return 1127 * std::log(1 + f / 700); };
	std::vector<int> band(size / 2, -1);
	std::vector<float> width(bands);
	for (int i = 1; i < size / 2; ++i) {
		double f = static_cast<double>(i) * rate / size;
		if (f < low || f >= high) continue;
		band[i] = std::min(bands - 1, static_cast<int>((mel(f) - mel(low)) / (mel(high) - mel(low)) * bands));
		width[band[i]] += 1;
	}
	std::vector<float> window(size);
	for (int i = 0; i < size; ++i) window[i] = static_cast<float>(.5 - .5 * std::cos(2 * std::numbers::pi * i / size));

	int steps = static_cast<int>(sound.size() / hop) + 1;
	std::vector<std::vector<float>> loud(steps, std::vector<float>(bands));
	std::vector<std::complex<float>> data(size);
	// Two steps at once, one in the real and one in the imaginary part
	for (int s = 0; s < steps; s += 2) {
		auto sample = [&](int64_t at) { return at >= 0 && at < static_cast<int64_t>(sound.size()) ? sound[at] : 0.f; };
		for (int i = 0; i < size; ++i)
			data[i] = {sample(static_cast<int64_t>(s) * hop + i - size / 2) * window[i], sample(static_cast<int64_t>(s + 1) * hop + i - size / 2) * window[i]};
		fft.Forward(data.data());
		for (int i = 1; i < size / 2; ++i) {
			if (band[i] < 0) continue;
			auto a = data[i], b = std::conj(data[size - i]);
			loud[s][band[i]] += std::norm(a + b) / 4;
			if (s + 1 < steps) loud[s + 1][band[i]] += std::norm(a - b) / 4;
		}
	}
	float most = -200;
	for (auto& step : loud)
		for (int b = 0; b < bands; ++b) {
			step[b] = 10 * std::log10(step[b] / std::max(1.f, width[b]) + 1e-9f);
			most = std::max(most, step[b]);
		}
	std::vector<float> ret(steps);
	int before = std::max(1, static_cast<int>(.03 * rate / hop + .5));
	for (int s = before; s < steps; ++s) {
		float sum = 0;
		for (int b = 0; b < bands; ++b)
			sum += std::max(0.f, std::max(loud[s][b], most - 60) - std::max(loud[s - before][b], most - 60));
		// The change is between the two steps
		ret[s - before / 2] = sum / bands;
	}
	return ret;
}

std::vector<float> Loudness(std::vector<float> const& sound, int hop, int window) {
	std::vector<double> sum(sound.size() + 1);
	for (size_t i = 0; i < sound.size(); ++i) sum[i + 1] = sum[i] + static_cast<double>(sound[i]) * sound[i];
	std::vector<float> ret(sound.size() / hop + 1);
	for (size_t s = 0; s < ret.size(); ++s) {
		int64_t middle = static_cast<int64_t>(s) * hop, size = sound.size();
		auto a = std::clamp<int64_t>(middle - window / 2, 0, size), b = std::clamp<int64_t>(middle + window / 2, 0, size);
		ret[s] = static_cast<float>(10 * std::log10((sum[b] - sum[a]) / window + 1e-12));
	}
	return ret;
}

Beats FindBeats(std::vector<float> const& sound, int rate, std::function<bool (double)> const& progress) {
	Beats ret;
	constexpr double fps = 100;
	int hop = static_cast<int>(rate / fps);
	if (static_cast<int64_t>(sound.size()) < rate * 4) return ret;
	// Drums have a lot of low sound, and the voice should not matter much
	auto all = Onsets(sound, rate, hop, 30, 8000);
	if (progress && !progress(.45)) return ret;
	auto low = Onsets(sound, rate, hop, 30, 180);
	if (progress && !progress(.8)) return ret;
	int n = static_cast<int>(all.size());
	double mean_all = std::accumulate(all.begin(), all.end(), 0.) / n, mean_low = std::accumulate(low.begin(), low.end(), 0.) / n;
	if (mean_all < 1e-3) return ret;
	std::vector<double> onset(n), flat(n);
	for (int i = 0; i < n; ++i) onset[i] = all[i] / mean_all + .6 * low[i] / std::max(1e-6, mean_low);
	// Quiet parts should count as much as loud ones
	int around = static_cast<int>(2 * fps);
	std::vector<double> sum(n + 1), square(n + 1);
	for (int i = 0; i < n; ++i) sum[i + 1] = sum[i] + onset[i], square[i + 1] = square[i] + onset[i] * onset[i];
	for (int i = 0; i < n; ++i) {
		int a = std::max(0, i - around), b = std::min(n, i + around + 1);
		double mean = (sum[b] - sum[a]) / (b - a), spread = std::sqrt(std::max(1e-9, (square[b] - square[a]) / (b - a) - mean * mean));
		flat[i] = std::max(0., (onset[i] - mean) / (spread + .2));
	}

	// The distance of the beats: where the curve is similar to itself, if in
	// doubt something close to 120 per minute
	int shortest = static_cast<int>(fps * 60 / 210), longest = static_cast<int>(fps * 60 / 55);
	std::vector<double> same(longest * 4 + 2);
	for (int lag = 1; lag < static_cast<int>(same.size()); ++lag) {
		double total = 0;
		for (int i = lag; i < n; ++i) total += flat[i] * flat[i - lag];
		same[lag] = total / n;
	}
	double best = -1;
	int period = 50;
	for (int lag = shortest; lag <= longest; ++lag) {
		double octaves = std::log2(60 * fps / lag / 118), score = 0;
		// Beats are also similar to the ones two and four beats later
		for (int k : {1, 2, 4}) {
			double most = 0;
			for (int d = -k / 2; d <= k / 2; ++d) most = std::max(most, same[std::min<int>(lag * k + d, same.size() - 1)]);
			score += most / (k == 1 ? 1 : 1.5);
		}
		score *= std::exp(-.5 * std::pow(octaves / .9, 2));
		if (score > best) best = score, period = lag;
	}
	// More exact, with a beat which is far away
	double exact = period;
	{
		double top = 0;
		for (int lag = period * 4 - 4; lag <= period * 4 + 4 && lag < static_cast<int>(same.size()); ++lag)
			if (same[lag] > top) top = same[lag], exact = lag / 4.;
	}
	if (progress && !progress(.9)) return ret;

	// The best way through the song with about this distance
	std::vector<double> score(n);
	std::vector<int> from(n, -1);
	double tightness = 300;
	for (int i = 0; i < n; ++i) {
		// A beat is a little wider than one step
		double here = .25 * (i ? flat[i - 1] : 0) + .5 * flat[i] + .25 * (i + 1 < n ? flat[i + 1] : 0);
		double most = 0;
		for (int k = std::max(0, i - static_cast<int>(exact * 2)); k <= i - static_cast<int>(exact / 2); ++k) {
			double miss = std::log((i - k) / exact), value = score[k] - tightness * miss * miss;
			if (value > most) most = value, from[i] = k;
		}
		score[i] = here + most;
	}
	int at = n - 1;
	double top = -1;
	for (int i = std::max(0, n - static_cast<int>(exact * 1.5)); i < n; ++i)
		if (score[i] > top) top = score[i], at = i;
	std::vector<int> found;
	for (; at >= 0; at = from[at]) found.push_back(at);
	std::reverse(found.begin(), found.end());

	// Nobody likes pictures which are in such a hurry, so only every second one
	// counts then. The drums tell which ones they are.
	if (60 * fps / exact > 150 && found.size() > 3) {
		double sides[2] = {};
		for (size_t i = 0; i < found.size(); ++i)
			for (int d = -4; d <= 4; ++d)
				if (found[i] + d >= 0 && found[i] + d < n) sides[i % 2] += low[found[i] + d];
		size_t first = sides[1] * (found.size() - found.size() / 2) > sides[0] * (found.size() / 2);
		std::vector<int> half;
		for (size_t i = first; i < found.size(); i += 2) half.push_back(found[i]);
		found = std::move(half);
		exact *= 2;
	}

	// Nothing can be heard before the first and after the last loud one
	auto loud = [&](int i) {
		double most = 0;
		for (int d = -4; d <= 4; ++d)
			if (i + d >= 0 && i + d < n) most = std::max(most, onset[i + d]);
		return most;
	};
	std::vector<double> levels;
	for (int i : found) levels.push_back(loud(i));
	auto sorted = levels;
	std::sort(sorted.begin(), sorted.end());
	double usual = sorted.empty() ? 1 : sorted[sorted.size() / 2], strong = sorted.empty() ? 1 : sorted[sorted.size() * 9 / 10];
	size_t a = 0, b = found.size();
	while (a < b && levels[a] < usual * .25) ++a;
	while (b > a && levels[b - 1] < usual * .25) --b;
	for (size_t i = a; i < b; ++i) {
		ret.times.push_back(found[i] / fps);
		ret.strength.push_back(static_cast<float>(std::clamp(levels[i] / std::max(1e-6, strong), 0., 1.)));
	}
	if (ret.times.size() > 1) {
		ret.tempo = 60 * fps / exact;
	}
	if (progress) progress(1);
	return ret;
}
}
