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
/// @file song_beats.cpp
/// @see song_beats.h

#include "song_beats.h"

#include "ass_dialogue.h"
#include "ass_file.h"
#include "compat.h"
#include "dialog_progress.h"
#include "fx_engine.h"
#include "include/aegisub/context.h"
#include "listen/sound.h"
#include "project.h"

#include <libaegisub/audio/provider.h>
#include <libaegisub/background_runner.h>
#include <libaegisub/exception.h>
#include <libaegisub/fs.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>

#include <wx/intl.h>

namespace {
const char beats_start[] = "fxbeats = {";

struct Memory {
	agi::fs::path name;
	int64_t length = -1;
	std::vector<int> beats;
} memory;

/// Beats which were in the file
struct Kept {
	AssFile const *file = nullptr;
	std::vector<int> beats;
} kept;

std::vector<int> ReadBeats(std::string const& text) {
	std::vector<int> ret;
	int number = -1;
	for (size_t i = sizeof(beats_start) - 1; i < text.size(); ++i) {
		char c = text[i];
		if (c >= '0' && c <= '9') number = std::max(number, 0) * 10 + (c - '0');
		else {
			if (number >= 0) ret.push_back(number);
			number = -1;
			if (c == '}') break;
		}
	}
	return ret;
}
}

namespace song {
hearing::Source Sound(agi::AudioProvider *audio) {
	return {audio->GetSampleRate(), audio->GetNumSampleFrames(), [audio](int64_t start, int64_t count, float *left, float *right) {
		int channels = audio->GetChannels(), bytes = audio->GetBytesPerSample();
		std::vector<char> raw(count * channels * bytes);
		audio->GetAudio(raw.data(), start, count);
		auto value = [&](int64_t at) -> float {
			if (bytes == 2) return reinterpret_cast<int16_t *>(raw.data())[at] / 32768.f;
			if (bytes == 1) return (static_cast<unsigned char>(raw[at]) - 128) / 128.f;
			return audio->AreSamplesFloat() && bytes == 4 ? reinterpret_cast<float *>(raw.data())[at] : 0.f;
		};
		for (int64_t i = 0; i < count; ++i) {
			left[i] = value(i * channels);
			right[i] = channels > 1 ? value(i * channels + 1) : left[i];
		}
	}};
}

void Wait(agi::AudioProvider *audio, int64_t until, agi::ProgressSink *ps) {
	until = std::min(until, audio->GetNumSampleFrames());
	for (bool first = true; audio->GetDecodedSampleFrames() < until; first = false) {
		if (first) ps->SetMessage(from_wx(_("Loading the sound...")));
		if (ps->IsCancelled()) throw hearing::Cancelled();
		ps->SetProgress(audio->GetDecodedSampleFrames(), std::max<int64_t>(1, until));
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	}
}

std::vector<int> Beats(agi::Context *c, wxWindow *parent, bool *cancelled) {
	if (cancelled) *cancelled = false;
	auto audio = c->project->AudioProvider();
	if (!audio) return kept.file == c->ass.get() ? kept.beats : std::vector<int>();
	if (memory.name == c->project->AudioName() && memory.length == audio->GetNumSampleFrames()) return memory.beats;
	if (!parent) return {};

	std::vector<int> ret;
	bool done = false;
	DialogProgress progress(parent, _("Finding the beats"), _("Listening to the music..."));
	try {
		progress.Run([&](agi::ProgressSink *ps) {
			try {
				Wait(audio, audio->GetNumSampleFrames(), ps);
				ps->SetMessage(from_wx(_("Listening to the music...")));
				auto sound = Sound(audio);
				const int64_t step = 1 << 16;
				// Everything which matters is far below 11 kHz
				hearing::Resampler resampler(sound.rate, 22050);
				std::vector<float> left(step), right(step), all;
				all.reserve(static_cast<size_t>(sound.length * 22050. / sound.rate) + step);
				for (int64_t at = 0; at < sound.length; at += step) {
					auto count = std::min(step, sound.length - at);
					sound.read(at, count, left.data(), right.data());
					for (int64_t i = 0; i < count; ++i) left[i] = (left[i] + right[i]) / 2;
					resampler.Push(left.data(), count, all);
					ps->SetProgress(at / 2, sound.length);
					if (ps->IsCancelled()) return;
				}
				resampler.Finish(all);
				auto found = hearing::FindBeats(all, 22050, [&](double part) {
					ps->SetProgress(std::lround(500 + part * 500), 1000);
					return !ps->IsCancelled();
				});
				if (ps->IsCancelled()) return;
				for (double time : found.times) ret.push_back(static_cast<int>(std::lround(time * 1000)));
				done = true;
			}
			catch (hearing::Cancelled const&) { }
			// Without the beats there is still a regular one
			catch (std::exception const&) { ret.clear(); done = true; }
		});
	}
	catch (agi::UserCancelException const&) { done = false; }
	if (!done) {
		if (cancelled) *cancelled = true;
		return {};
	}
	memory = Memory{c->project->AudioName(), audio->GetNumSampleFrames(), ret};
	return ret;
}

void KeepBeats(agi::Context *c) {
	for (auto const& line : c->ass->Events) {
		if (!line.Comment || !HasBeats(line.Text)) continue;
		auto beats = ReadBeats(line.Text);
		if (beats.empty()) continue;
		kept.file = c->ass.get();
		kept.beats = std::move(beats);
		return;
	}
}

bool HasBeats(std::string const& text) { return text.compare(0, sizeof(beats_start) - 1, beats_start) == 0; }

bool FillBeats(agi::Context *c, std::vector<FxRow>& rows, wxWindow *parent) {
	if (std::none_of(rows.begin(), rows.end(), [](FxRow const& row) { return row.code && HasBeats(row.text); })) return true;
	KeepBeats(c);
	bool cancelled = false;
	auto beats = Beats(c, parent, &cancelled);
	if (cancelled) return false;
	std::string text = beats_start;
	for (size_t i = 0; i < beats.size(); ++i) text += (i ? "," : "") + std::to_string(beats[i]);
	text += "}";
	for (auto& row : rows)
		if (row.code && HasBeats(row.text)) row.text = text;
	return true;
}
}
