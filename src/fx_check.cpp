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
/// @file fx_strips.h
/// @file fx_check.cpp
/// @brief Measures what pieces of effects do to the text, for tools/fxlib

#include "fx_recipe.h"

#include "ass_style.h"
#include "fx_library.h"
#include "fx_meeting.h"
#include "fx_recipe.h"
#include "fx_strips.h"
#include "include/aegisub/subtitles_provider.h"
#include "video_frame.h"

#include <libaegisub/format.h>
#include <libaegisub/fs.h>
#include <libaegisub/split.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>

namespace {
constexpr int width = 960, height = 540;
constexpr size_t syllables = 4;

/// Opacity and colour of everything which was drawn
struct Picture {
	std::vector<float> alpha;
	std::vector<std::array<float, 3>> colour; ///< RGB, multiplied with the opacity
};

std::shared_ptr<VideoFrame> Plain(unsigned char value) {
	auto frame = std::make_shared<VideoFrame>();
	frame->width = width;
	frame->height = height;
	frame->pitch = width * 4;
	frame->flipped = false;
	frame->data.assign(static_cast<size_t>(frame->pitch) * height, value);
	return frame;
}

Picture Draw(SubtitlesProvider& provider, double time) {
	static const auto black = Plain(0), white = Plain(255);
	auto a = *black, b = *white;
	provider.DrawSubtitles(a, time);
	provider.DrawSubtitles(b, time);
	Picture ret;
	ret.alpha.resize(width * height);
	ret.colour.resize(width * height);
	for (size_t i = 0; i < ret.alpha.size(); ++i) {
		auto x = &a.data[i * 4], y = &b.data[i * 4];
		ret.alpha[i] = std::clamp(1 - ((y[0] - x[0]) + (y[1] - x[1]) + (y[2] - x[2])) / 765.f, 0.f, 1.f);
		ret.colour[i] = {x[2] / 255.f, x[1] / 255.f, x[0] / 255.f};
	}
	return ret;
}

/// Pixels of a syllable and the ones around it
struct Area { std::vector<size_t> inside, around; };

std::vector<Area> MakeAreas(FxScene const& scene, std::vector<std::string> const& lines) {
	std::vector<Area> ret(lines.size());
	std::vector<char> text(width * height);
	std::vector<std::vector<char>> reach(lines.size());
	auto provider = SubtitlesProviderFactory::GetProvider(nullptr);
	for (size_t n = 0; n < lines.size(); ++n) {
		double middle = (FxLineStart(lines[n]) + FxLineEnd(lines[n])) / 2;
		auto line = lines[n];
		provider->LoadText(scene.ToAss({line}));
		auto whole = Draw(*provider, middle);
		line.insert(line.find('}'), "\\bord0\\shad0");
		provider->LoadText(scene.ToAss({line}));
		auto fill = Draw(*provider, middle);
		reach[n].resize(width * height);
		for (int y = 0; y < height; ++y)
			for (int x = 0; x < width; ++x) {
				size_t i = y * width + x;
				if (fill.alpha[i] > .95) ret[n].inside.push_back(i);
				if (whole.alpha[i] < .05) continue;
				text[i] = 1;
				for (int dy = -7; dy <= 7; ++dy)
					for (int dx = -7; dx <= 7; ++dx)
						if (dx * dx + dy * dy <= 49 && y + dy >= 0 && y + dy < height && x + dx >= 0 && x + dx < width)
							reach[n][(y + dy) * width + x + dx] = 1;
			}
	}
	for (size_t n = 0; n < lines.size(); ++n)
		for (size_t i = 0; i < text.size(); ++i)
			if (reach[n][i] && !text[i]) ret[n].around.push_back(i);
	return ret;
}

std::string Measure(Picture const& picture, std::vector<size_t> const& pixels) {
	double alpha = 0;
	std::array<double, 3> colour{};
	for (auto i : pixels) {
		alpha += picture.alpha[i];
		for (int c = 0; c < 3; ++c) colour[c] += picture.colour[i][c];
	}
	double n = std::max<size_t>(1, pixels.size());
	return agi::format("%.2f %.2f %.2f %.2f", alpha / n, colour[0] / n, colour[1] / n, colour[2] / n);
}
}

/// Every line of jobs.tsv has a name, the ids of the pieces with + between
/// them and the number of milliseconds between two pictures. The rows of the
/// result have the opacity and colour inside and around of every syllable.
void CheckFxPieces(std::string const& job) {
	int index = 0, count = 1;
	sscanf(job.c_str(), "%d/%d", &index, &count);
	agi::fs::path folder(job.substr(job.find(';') + 1));
	std::ifstream jobs(folder / "jobs.tsv", std::ios::binary);
	std::ofstream report(folder / agi::format("result%d.tsv", index), std::ios::binary);

	FxScene scene;
	scene.options.width = 1920;
	scene.options.height = 1080;
	scene.options.seed = 7;
	scene.style = "Default";
	// Colours no effect uses by itself
	AssStyle style;
	style.name = "Default";
	style.font = "Noto Sans CJK SC";
	style.bold = true;
	style.fontsize = 130;
	style.outline_w = 4;
	style.shadow_w = 0;
	style.alignment = 5;
	style.primary = agi::Color(232, 196, 76);
	style.secondary = agi::Color(40, 60, 200);
	style.outline = agi::Color(30, 90, 84);
	style.UpdateData();
	scene.styles.push_back(style.GetEntryData());
	scene.lines.push_back("Dialogue: 0,0:00:02.00,0:00:04.40,Default,,0,0,0,,{\\k60}特{\\k60}效{\\k60}字{\\k60}幕");

	FxEngine engine;
	auto run = [&](std::vector<FxRow> const& rows) { return engine.Run(scene.styles, rows, scene.style, scene.lines, scene.options); };
	FxRow plain;
	plain.effect = "template syl noblank";
	plain.text = "!retime(\"line\",0,0)!{\\an5\\pos($center,$middle)}";
	auto areas = MakeAreas(scene, run({plain}).lines);

	auto provider = SubtitlesProviderFactory::GetProvider(nullptr);
	std::string line;
	for (int n = 0; std::getline(jobs, line); ++n) {
		if (n % count != index) continue;
		std::vector<std::string> fields;
		agi::Split(fields, std::string_view(line), '\t');
		if (fields.size() < 3) continue;
		FxRecipe recipe = FxRecipe::Read(fields[1]);
		report << "J\t" << fields[0] << std::flush;
		auto result = run(recipe.Rows(fields.size() < 4 || fields[3] != "bare"));
		std::replace_if(result.error.begin(), result.error.end(), [](char c) { return c == '\n' || c == '\t' || c == '\r'; }, ' ');
		report << '\t' << (result.ok ? "ok" : "error") << '\t' << result.lines.size() << '\t' << result.error << '\n';
		if (!result.ok || result.lines.empty()) continue;
		provider->LoadText(scene.ToAss(result.lines));
		double first = 1e9, last = 0;
		for (auto const& generated : result.lines) {
			first = std::min(first, FxLineStart(generated));
			last = std::max(last, FxLineEnd(generated));
		}
		report << "T\t" << first << '\t' << last << '\n';
		first = std::max(first, .6);
		last = std::min(last, 6.);
		int step = atoi(fields[2].c_str());
		for (int time = static_cast<int>(first * 1000) / step * step + step / 2; time < last * 1000; time += step) {
			auto picture = Draw(*provider, time / 1000.);
			report << time;
			for (auto const& area : areas) report << '\t' << Measure(picture, area.inside) << ' ' << Measure(picture, area.around);
			report << '\n';
		}
	}
}

void CheckFxRoom(std::string const& job) {
	int index = 0, count = 1;
	sscanf(job.c_str(), "%d/%d", &index, &count);
	std::ofstream report(agi::fs::path(job.substr(job.find(';') + 1)) / agi::format("room%d.tsv", index), std::ios::binary);
	int n = 0;
	for (auto const& item : FxLibrary::Get().Items()) {
		if (n++ % count != index) continue;
		report << item->id << '\t' << item->origin << '\t' << item->phase << '\t' << item->heavy;
		for (bool force : {false, true})
			for (int room : {0, FX_SHORT_START + 0, FX_LATE_START + 0, FX_SHORT_END + 0, FX_SHORT + 0}) {
				if (force && !room) continue;
				std::vector<FxRow> rows;
				if (item->phase == FxItem::Whole)
					rows = item->rows;
				else {
					FxRecipe recipe;
					FxPiece piece;
					piece.id = item->id;
					recipe.pieces.push_back(std::move(piece));
					rows = recipe.Rows();
				}
				if (room) ShortenFxRows(rows, room, force);
				std::string error;
				auto reach = GetNaturalFxReach(rows, 7, 8, &error);
				if (!error.empty()) reach = {-99999, -99999};
				report << '\t' << reach.lead << ' ' << reach.tail;
			}
		report << std::endl;
	}
}
