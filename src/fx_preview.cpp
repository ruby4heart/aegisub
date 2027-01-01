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
#include "fx_preview.h"

#include "ass_dialogue.h"
#include "fx_apply.h"
#include "fx_arrange.h"
#include "include/aegisub/subtitles_provider.h"
#include "video_frame.h"

#include <libaegisub/dispatch.h>
#include <libaegisub/exception.h>
#include <libaegisub/util.h>

#include <algorithm>
#include <chrono>
#include <cstring>

namespace {
double ParseTime(std::string const& line, int field) {
	size_t pos = 0;
	while (field-- && pos != line.npos)
		pos = line.find(',', pos) + 1;
	int h = 0, m = 0;
	double s = 0;
	if (pos == line.npos || sscanf(line.c_str() + pos, "%d:%d:%lf", &h, &m, &s) != 3) return 0;
	return h * 3600 + m * 60 + s;
}

/// Generate the effect for all lines which are shown at the same time
/// @param[in,out] scene Gets everything which has to be drawn besides the effect
FxEngine::Result RunTogether(FxEngine& engine, FxScene& scene) {
	double start = FxLineStart(scene.lines[0]), end = FxLineEnd(scene.lines[0]);
	auto visible = [&](std::string const& line) { return FxLineStart(line) < end && FxLineEnd(line) > start; };
	auto arrangement = ArrangeFx(engine, scene.styles, scene.events, scene.options);

	for (size_t i = 0; i < scene.events.size(); ++i) {
		AssDialogue line(scene.events[i]);
		if (line.Effect.get() != "plain" || !visible(scene.events[i])) continue;
		for (auto const& place : arrangement.plain)
			if (place.line == i) line.Margin = {place.margin[0], place.margin[1], place.margin[2]};
		line.Effect = "";
		scene.others.push_back(line.GetEntryData());
	}

	std::vector<std::vector<FxPart>> groups;
	for (auto& part : arrangement.parts) {
		if (!visible(part.event)) continue;
		auto it = std::find_if(groups.begin(), groups.end(), [&](std::vector<FxPart> const& g) { return g.front().SameStyle(part); });
		if (it == groups.end()) it = groups.insert(it, std::vector<FxPart>());
		it->push_back(std::move(part));
	}

	FxEngine::Result ret;
	ret.ok = true;
	scene.lines.clear();
	for (size_t n = 0; n < groups.size(); ++n) {
		auto style = groups[n].front().style;
		if (auto const& look = groups[n].front().look; !look.empty()) {
			style = "fx preview " + std::to_string(n);
			scene.styles.push_back(RenameStyle(look, style));
		}
		std::vector<std::string> lines;
		for (auto const& part : groups[n]) lines.push_back(FxSourceLine(AssDialogue(part.event), style));
		auto result = engine.Run(scene.styles, scene.rows, style, lines, scene.options);
		if (!result.ok || result.cancelled) return result;
		ret.lines.insert(ret.lines.end(), result.lines.begin(), result.lines.end());
		scene.lines.insert(scene.lines.end(), lines.begin(), lines.end());
	}
	return ret;
}
}

double FxLineStart(std::string const& line) { return ParseTime(line, 1); }
double FxLineEnd(std::string const& line) { return ParseTime(line, 2); }

std::string FxScene::ToAss(std::vector<std::string> const& generated) const {
	std::string ass = "[Script Info]\n";
	bool scaled = false;
	for (auto const& line : info) {
		if (line.compare(0, 7, "PlayRes") == 0) continue;
		scaled = scaled || line.compare(0, 21, "ScaledBorderAndShadow") == 0;
		(ass += line) += '\n';
	}
	if (info.empty()) ass += "ScriptType: v4.00+\nWrapStyle: 0\n";
	if (!scaled) ass += "ScaledBorderAndShadow: yes\n";
	ass += "PlayResX: " + std::to_string(options.width) + "\nPlayResY: " + std::to_string(options.height) + "\n";
	ass += "\n[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n";
	for (auto const& line : styles) (ass += line) += '\n';
	ass += "\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";
	for (auto const& line : others) (ass += line) += '\n';
	for (auto const& line : generated) (ass += line) += '\n';
	return ass;
}

FxWorker::FxWorker() : thread([this] { Run(); }) { }

FxWorker::~FxWorker() {
	Clear();
	{
		std::lock_guard<std::mutex> lock(mutex);
		stop = true;
	}
	wake.notify_one();
	thread.join();
}

void FxWorker::Add(FxScene scene, FxShot shot, InfoCallback on_info, FrameCallback on_frame) {
	{
		std::lock_guard<std::mutex> lock(mutex);
		jobs.push_back(Job{std::move(scene), std::move(shot), std::move(on_info), std::move(on_frame)});
	}
	wake.notify_one();
}

void FxWorker::Clear() {
	std::lock_guard<std::mutex> lock(mutex);
	jobs.clear();
	++*generation;
	if (engine) engine->Cancel();
}

void FxWorker::Run() {
	agi::util::SetThreadName("FxPreview");
	std::unique_lock<std::mutex> lock(mutex);
	while (true) {
		wake.wait(lock, [this] { return stop || !jobs.empty(); });
		if (stop) return;
		if (!engine) {
			lock.unlock();
			auto created = std::make_unique<FxEngine>();
			lock.lock();
			engine = std::move(created);
			continue;
		}
		auto job = std::move(jobs.front());
		jobs.pop_front();
		int gen = *generation;
		engine->Resume();
		lock.unlock();
		Do(job, gen);
		lock.lock();
	}
}

void FxWorker::Do(Job const& job, int gen) {
	auto valid = [&] { return *generation == gen; };
	auto post = [&](std::function<void()> callback) {
		agi::dispatch::Main().Async([callback = std::move(callback), generation = generation, gen] {
			if (*generation == gen) callback();
		});
	};

	auto scene = job.scene;
	auto result = std::make_shared<FxEngine::Result>(scene.events.empty() || scene.lines.empty()
		? engine->Run(scene.styles, scene.rows, scene.style, scene.lines, scene.options) : RunTogether(*engine, scene));
	if (!valid()) return;

	double start = job.shot.start, end = job.shot.end;
	if (end <= start) {
		start = 1e9, end = 0;
		for (auto const& line : result->lines) {
			start = std::min(start, FxLineStart(line));
			end = std::max(end, FxLineEnd(line));
		}
		// Some effects have a few particles which last much longer
		double first = 1e9, last = 0;
		for (auto const& line : scene.lines) {
			first = std::min(first, FxLineStart(line));
			last = std::max(last, FxLineEnd(line));
		}
		start = std::max(start, first - 1.5);
		end = std::min(end, last + 1.5);
		if (end <= start) start = first, end = last;
	}

	if (job.on_info)
		post([=, callback = job.on_info] { callback(*result, start, end); });
	if (!job.on_frame) return;

	std::unique_ptr<SubtitlesProvider> provider;
	try {
		provider = SubtitlesProviderFactory::GetProvider(nullptr);
		provider->LoadText(scene.ToAss(result->lines));
	}
	catch (...) { return; }

	int count = std::max(1, job.shot.count);
	for (int i = 0; i < count && valid(); ++i) {
		auto frame = std::make_shared<VideoFrame>();
		if (job.shot.background)
			*frame = *job.shot.background;
		else {
			frame->width = job.shot.width;
			frame->height = job.shot.height;
			frame->pitch = frame->width * 4;
			frame->flipped = false;
			frame->data.resize(static_cast<size_t>(frame->pitch) * frame->height);
		}
		auto before = std::chrono::steady_clock::now();
		try { provider->DrawSubtitles(*frame, start + (end - start) * (i + .5) / count); }
		catch (...) { return; }
		int ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - before).count();
		if (auto const& crop = job.shot.crop; crop.width > 0) {
			auto part = std::make_shared<VideoFrame>();
			part->width = crop.width;
			part->height = crop.height;
			part->pitch = crop.width * 4;
			part->flipped = false;
			part->data.resize(static_cast<size_t>(part->pitch) * part->height);
			for (int y = 0; y < crop.height; ++y)
				memcpy(&part->data[static_cast<size_t>(y) * part->pitch], &frame->data[static_cast<size_t>(crop.y + y) * frame->pitch + crop.x * 4], part->pitch);
			frame = part;
		}
		post([=, callback = job.on_frame] { callback(i, frame, ms); });
	}
}
