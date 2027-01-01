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
/// @file karaoke_auto.cpp
/// @see karaoke_auto.h

#include "karaoke_auto.h"

#include "ass_dialogue.h"
#include "ass_file.h"
#include "ass_karaoke.h"
#include "include/aegisub/context.h"
#include "karaoke_split.h"

#include <libaegisub/ass/karaoke.h>
#include <libaegisub/audio/provider.h>

#include <algorithm>
#include <numeric>

std::vector<std::string> GetSyllables(AssDialogue const& line) {
	if (!HasKaraoke(line.Text)) return SplitSyllables(line.Text);
	std::vector<std::string> ret;
	for (auto const& syl : ParseKaraokeSyllables(&line)) {
		auto text = syl.GetText(false);
		if (!text.empty()) ret.push_back(std::move(text));
	}
	return ret;
}

namespace {
std::vector<float> GetSamples(agi::AudioProvider *audio, int start_ms, int end_ms) {
	int64_t rate = audio->GetSampleRate(), start = start_ms * rate / 1000, count = (end_ms - start_ms) * rate / 1000;
	int channels = audio->GetChannels();
	std::vector<float> ret(count);
	std::vector<char> raw(count * channels * audio->GetBytesPerSample());
	audio->GetAudio(raw.data(), start, count);
	for (int64_t i = 0; i < count; ++i) {
		double sum = 0;
		for (int ch = 0; ch < channels; ++ch) {
			int64_t at = i * channels + ch;
			if (audio->GetBytesPerSample() == 2) sum += reinterpret_cast<int16_t *>(raw.data())[at] / 32768.;
			else if (audio->GetBytesPerSample() == 1) sum += (static_cast<unsigned char>(raw[at]) - 128) / 128.;
			else if (audio->AreSamplesFloat() && audio->GetBytesPerSample() == 4) sum += reinterpret_cast<float *>(raw.data())[at];
		}
		// Singers are nearly always in the middle, so this makes them louder than the music
		ret[i] = static_cast<float>(sum / channels);
	}
	return ret;
}
}

std::string KaraokeBySound(AssDialogue const& line, agi::AudioProvider *audio) {
	auto syllables = GetSyllables(line);
	if (!audio || syllables.empty() || line.End - line.Start <= 0) return "";
	auto timing = DetectSyllables(GetSamples(audio, line.Start, line.End), audio->GetSampleRate(), SyllableWeights(syllables));
	return timing.durations.size() == syllables.size() ? MakeKaraoke(syllables, timing.durations, timing.lead) : "";
}

std::string FitKaraoke(AssDialogue const& line, int start, int end) {
	int first = line.Start - start, last = line.End - end, length = line.End - line.Start;
	if (!HasKaraoke(line.Text) || length <= 0 || first == last) return line.Text;
	std::vector<std::string> texts;
	std::vector<int> durations;
	std::string tag = "\\k";
	for (auto const& syl : ParseKaraokeSyllables(&line)) {
		tag = syl.tag_type;
		texts.push_back(syl.GetText(false));
		durations.push_back(syl.duration);
	}
	// The line begins with the silence before the first syllable
	int lead = 0;
	while (!texts.empty() && texts.front().empty()) {
		lead += durations.front();
		texts.erase(texts.begin());
		durations.erase(durations.begin());
	}
	if (texts.empty()) return line.Text;
	constexpr int least = 60;
	int new_lead = std::max(0, lead - first), head = durations.front() + std::min(0, lead - first), tail = (texts.size() > 1 ? durations.back() : head) + last;
	if (head >= least && tail >= least) {
		// Everything in between stays where it is
		durations.front() = head;
		durations.back() = tail;
		lead = new_lead;
	}
	else {
		double all = lead + std::accumulate(durations.begin(), durations.end(), 0);
		double scale = all > 0 ? length / all : 1;
		lead = static_cast<int>(lead * scale);
		for (auto& duration : durations) duration = static_cast<int>(duration * scale);
	}
	return MakeKaraoke(texts, durations, lead, tag.c_str());
}

std::string GetKnownKaraoke(agi::Context *c, AssDialogue const& line) {
	if (line.ExtradataIds.get().empty()) return "";
	for (auto const& entry : c->ass->GetExtradata(line.ExtradataIds)) {
		if (entry.key != known_karaoke_key) continue;
		AssDialogue timed(line);
		timed.Text = entry.value;
		if (timed.GetStrippedText() == line.GetStrippedText()) return entry.value;
	}
	return "";
}
