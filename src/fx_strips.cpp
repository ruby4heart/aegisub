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
#include "fx_strips.h"

#include "fx_recipe.h"

#include "ass_style.h"
#include "include/aegisub/subtitles_provider.h"
#include "video_frame.h"

#include <libaegisub/format.h>
#include <libaegisub/io.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <wx/image.h>
#include <wx/mstream.h>

namespace {
// Everything in the library was made for this size
constexpr int script_width = 1920, script_height = 1080;
constexpr int render_width = 1440, render_height = 810;
}

std::shared_ptr<VideoFrame> MakeFxBackground(int width, int height) {
	auto frame = std::make_shared<VideoFrame>();
	frame->width = width;
	frame->height = height;
	frame->pitch = width * 4;
	frame->flipped = false;
	frame->data.resize(static_cast<size_t>(frame->pitch) * height);
	for (int y = 0; y < height; ++y) {
		double t = static_cast<double>(y) / height;
		auto mix = [=](int a, int b) { return static_cast<unsigned char>(a + (b - a) * t); };
		unsigned char px[] = {mix(74, 34), mix(54, 24), mix(46, 20), 255};
		for (int x = 0; x < width; ++x)
			std::copy_n(px, 4, &frame->data[static_cast<size_t>(y) * frame->pitch + x * 4]);
	}
	return frame;
}

std::vector<FxRow> MakeFillRows(bool in, bool sing, bool out) {
	std::vector<FxRow> rows;
	auto add = [&](const char *when) {
		FxRow row;
		row.effect = "template syl noblank";
		row.text = agi::format("!retime(\"%s\",0,0)!{\\an5\\pos($center,$middle)}", when);
		rows.push_back(std::move(row));
	};
	if (in && sing && out) return rows;
	if (!in && !sing && !out)
		add("line");
	else {
		if (!in) add("start2syl");
		if (!sing) add("syl");
		if (!out) add("syl2end");
	}
	return rows;
}

namespace fx_strip {
FxScene MakeScene(FxItem const& item) {
	AssStyle style;
	try { if (!item.style.empty()) style = AssStyle(item.style); }
	catch (...) { }
	style.name = "Default";
	style.font = "Noto Sans CJK SC";
#ifdef _WIN32
	if (!wxGetEnv("AEGISUB_FX_STRIPS", nullptr)) style.font = "Microsoft YaHei";
#endif
	style.bold = true;
	style.fontsize = std::clamp(style.fontsize, 80., 120.);
	style.alignment = 5;
	style.scalex = style.scaley = 100;
	style.angle = style.spacing = 0;
	std::fill(style.Margin.begin(), style.Margin.end(), 0);
	// Don't let the text vanish in the background
	if (style.primary.r + style.primary.g + style.primary.b < 150 && style.outline.r + style.outline.g + style.outline.b < 150)
		style.primary = agi::Color(255, 255, 255);
	style.UpdateData();

	FxScene scene;
	scene.options.width = script_width;
	scene.options.height = script_height;
	scene.options.seed = 7;
	scene.style = "Default";
	scene.styles.push_back(style.GetEntryData());
	scene.lines.push_back("Dialogue: 0,0:00:02.00,0:00:04.40,Default,,0,0,0,,{\\k60}特{\\k60}效{\\k60}字{\\k60}幕");
	scene.rows = item.rows;
	if (item.phase != FxItem::Whole && item.kind != FxItem::Text && item.phase != FxItem::Line) {
		// Dim text shows where the shapes are
		auto fill = MakeFillRows(false, false, false);
		fill[0].text = "!retime(\"line\",0,0)!{\\an5\\pos($center,$middle)\\alpha&H60&}";
		scene.rows.insert(scene.rows.begin(), fill.begin(), fill.end());
	}
	else if (std::all_of(item.rows.begin(), item.rows.end(), [](FxRow const& row) { return row.code; }))
		// Pieces which hide the text
		FillFxRows(scene.rows, {&item});
	return scene;
}

FxShot MakeShot() {
	FxShot shot;
	shot.width = render_width;
	shot.height = render_height;
	shot.count = frames;
	shot.background = MakeFxBackground(render_width, render_height);
	return shot;
}

std::string Join(std::vector<std::shared_ptr<VideoFrame>> const& pictures) {
	auto background = MakeFxBackground(render_width, render_height);

	// Zoom in until the effect fills the picture. Single particles may stay outside.
	constexpr int steps = 100;
	std::vector<double> ink(steps + 1);
	double all = 0;
	for (auto const& picture : pictures)
		for (int y = 0; y < render_height; y += 3)
			for (int x = 0; x < render_width; x += 3) {
				auto a = &picture->data[static_cast<size_t>(y) * picture->pitch + x * 4], b = &background->data[static_cast<size_t>(y) * background->pitch + x * 4];
				int diff = abs(a[0] - b[0]) + abs(a[1] - b[1]) + abs(a[2] - b[2]);
				if (diff < 24) continue;
				double dx = std::abs(x * 2. / render_width - 1), dy = std::abs(y * 2. / render_height - 1);
				ink[static_cast<int>(std::max(dx, dy) * steps)] += diff;
				all += diff;
			}
	double zoom = 1, sum = 0;
	for (int i = 0; i <= steps; ++i) {
		sum += ink[i];
		if (all > 0 && sum >= all * .93) {
			zoom = std::clamp(steps / (i * 1.15 + 1), 1., 5.2);
			break;
		}
	}

	wxImage strip(width * frames, height);
	for (size_t i = 0; i < pictures.size() && i < static_cast<size_t>(frames); ++i) {
		auto image = GetImage(*pictures[i]);
		int w = render_width / zoom, h = render_height / zoom;
		image = image.GetSubImage(wxRect((render_width - w) / 2, (render_height - h) / 2, w, h));
		image.Rescale(width, height, wxIMAGE_QUALITY_HIGH);
		strip.Paste(image, width * static_cast<int>(i), 0);
	}
	strip.SetOption(wxIMAGE_OPTION_QUALITY, 86);
	wxMemoryOutputStream stream;
	if (!strip.SaveFile(stream, wxBITMAP_TYPE_JPEG)) return "";
	std::string data(stream.GetSize(), '\0');
	stream.CopyTo(&data[0], data.size());
	return data;
}

void BuildLibrary(std::string const& job) {
	int index = 0, count = 1;
	sscanf(job.c_str(), "%d/%d", &index, &count);
	agi::fs::path folder(job.substr(job.find(';') + 1));
	std::ofstream report(folder / agi::format("report%d.tsv", index), std::ios::binary | std::ios::app);

	FxEngine engine;
	auto shot = MakeShot();
	auto const& items = FxLibrary::Get().Items();
	for (size_t i = index; i < items.size(); i += count) {
		auto const& item = *items[i];
		if (agi::fs::FileExists(folder / (item.id + ".jpg"))) continue;
		auto start = std::chrono::steady_clock::now();
		auto passed = [&] { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count(); };
		// Written first so that it is known where it stopped if it crashes
		report << item.id << '\t' << std::flush;
		auto scene = MakeScene(item);
		FxEngine::Result result;
		long long ink = 0, generated = 0;
		// Some templates only work for lines with many syllables, some only have
		// the shapes of English letters
		static const char *texts[] = {"", "{\\k30}特{\\k30}效{\\k30}字{\\k30}幕{\\k30}工{\\k30}作{\\k30}台{\\k30}示{\\k30}例", "{\\k60}s{\\k60}t{\\k60}a{\\k60}r"};
		for (std::string text : texts) {
			if (item.note.find("英文字母") != item.note.npos && text != texts[2]) continue;
			if (!text.empty()) scene.lines.assign(1, "Dialogue: 0,0:00:02.00,0:00:04.70,Default,,0,0,0,," + text);
			auto tried = engine.Run(scene.styles, scene.rows, scene.style, scene.lines, scene.options);
			if (!generated) {
				result = tried;
				generated = std::max<long long>(1, passed());
			}
			if (!tried.ok) continue;

			double first = 1e9, last = 0;
			for (auto const& line : tried.lines) {
				first = std::min(first, FxLineStart(line));
				last = std::max(last, FxLineEnd(line));
			}
			first = std::max(first, .5);
			last = std::min(last, 5.9);
			if (last <= first) continue;

			auto provider = SubtitlesProviderFactory::GetProvider(nullptr);
			provider->LoadText(scene.ToAss(tried.lines));
			// Text that flips can be seen edge-on in all of the pictures, so have another go then
			for (double when : {.5, .3}) {
				long long now = 0;
				std::vector<std::shared_ptr<VideoFrame>> pictures;
				for (int n = 0; n < frames; ++n) {
					auto frame = std::make_shared<VideoFrame>(*shot.background);
					provider->DrawSubtitles(*frame, first + (last - first) * (n + when) / frames);
					for (size_t p = 0; p < frame->data.size(); p += 4)
						now += abs(frame->data[p] - shot.background->data[p]) + abs(frame->data[p + 1] - shot.background->data[p + 1]) > 16;
					pictures.push_back(std::move(frame));
				}
				if (now <= ink * 2) continue;
				ink = now;
				result = tried;
				std::ofstream file(folder / (item.id + ".jpg"), std::ios::binary);
				auto data = Join(pictures);
				file.write(data.data(), data.size());
				if (ink) break;
			}
			if (ink > 1000) break;
		}
		std::replace_if(result.error.begin(), result.error.end(), [](char c) { return c == '\n' || c == '\t' || c == '\r'; }, ' ');
		report << (result.ok ? "ok" : "error") << '\t' << result.lines.size() << '\t' << ink << '\t' << generated << '\t' << passed() << '\t' << result.error << std::endl;
	}
}
}
