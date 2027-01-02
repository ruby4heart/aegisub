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
/// @file video_encoder.cpp
/// @see video_encoder.h

#include "video_encoder.h"

#include "child_process.h"
#include "compat.h"

#include <libaegisub/exception.h>
#include <libaegisub/format.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <future>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

#include <wx/utils.h>

#ifdef _WIN32
#include <windows.h>
#undef min
#undef max
#endif

std::vector<std::string> VideoEncoder::Arguments(int quality, int effort, int width, int height, double fps) const {
	auto q = [&](int more) { return std::to_string(std::clamp(quality + more, 1, 51)); };
	effort = std::clamp(effort, 0, 2);
	switch (kind) {
		case NVIDIA: {
			static const char *presets[] = {"p3", "p5", "p7"}, *passes[] = {"disabled", "qres", "fullres"};
			std::vector<std::string> ret{"-c:v", "h264_nvenc", "-preset", presets[effort], "-tune", "hq", "-profile:v", "high",
				"-rc", "vbr", "-cq", q(0), "-b:v", "0", "-spatial-aq", "1", "-pix_fmt", "nv12"};
			if (variant == 0) ret.insert(ret.end(), {"-multipass", passes[effort], "-rc-lookahead", "20", "-temporal-aq", "1", "-bf", "3", "-b_ref_mode", "middle"});
			else ret.insert(ret.end(), {std::string("-bf"), std::string("0")});
			return ret;
		}
		case AMD: {
			static const char *presets[] = {"speed", "balanced", "quality"};
			return {"-c:v", "h264_amf", "-usage", "transcoding", "-quality", presets[effort], "-profile:v", "high",
				"-rc", "cqp", "-qp_i", q(-1), "-qp_p", q(1), "-qp_b", q(3), "-pix_fmt", "nv12"};
		}
		case SYSTEM: {
			if (variant == 0)
				return {"-c:v", "h264_mf", "-hw_encoding", "1", "-rate_control", "quality", "-quality", std::to_string(std::clamp(130 - quality * 5 / 2, 30, 100)), "-pix_fmt", "nv12"};
			// Bits for every pixel, twice as many for 6 steps more quality
			double bits = .16 * std::pow(2., (18 - quality) / 6.) * width * height * std::clamp(fps, 10., 120.);
			auto rate = std::to_string(static_cast<int>(std::clamp(bits, 1e6, 1.2e8)));
			return {"-c:v", "h264_mf", "-hw_encoding", "1", "-rate_control", variant == 1 ? "u_vbr" : "cbr", "-b:v", rate, "-pix_fmt", "nv12"};
		}
		case PROCESSOR: break;
	}
	static const char *presets[] = {"veryfast", "medium", "slow"};
	return {"-c:v", "libx264", "-preset", presets[effort], "-crf", q(0), "-pix_fmt", "yuv420p"};
}

namespace {
std::string ReadAll(agi::fs::path const& file) {
	std::ifstream in(file, std::ios::binary);
	std::stringstream all;
	all << in.rdbuf();
	return all.str();
}

bool Has(std::string const& text, const char *what) { return text.find(what) != text.npos; }

/// Name of the first graphics card whose name has one of the words in it
std::string CardName([[maybe_unused]] std::vector<const char *> const& words) {
#ifdef _WIN32
	DISPLAY_DEVICEW device{};
	device.cb = sizeof(device);
	for (DWORD n = 0; EnumDisplayDevicesW(nullptr, n, &device, 0); ++n) {
		auto name = from_wx(wxString(device.DeviceString));
		if (words.empty()) return name;
		for (auto word : words) if (Has(name, word)) return name;
	}
#endif
	return "";
}

class Search {
	agi::fs::path ffmpeg, temp;
	int width, height;
	static constexpr int rate = 30, timeout = 20000;

	/// Everything which is hard to encode: movement, sharp edges and noise
	std::string Picture() const { return agi::format("testsrc2=size=%dx%d:rate=%d:duration=0.5,noise=alls=4:allf=t:all_seed=7,format=yuv420p", width, height, rate); }

	bool Run(std::vector<std::string> args, std::string& output) const {
		args.insert(args.begin(), {ffmpeg.string(), "-hide_banner", "-nostats", "-y"});
		auto log = temp / agi::format("aegisub_fx_%d_gpu.log", static_cast<long long>(wxGetProcessId()));
		bool ok = false;
		try {
			ChildProcess process(args, log);
			ok = process.Finish(timeout);
			output = ReadAll(log);
		}
		catch (agi::Exception const& e) { output = e.GetMessage(); }
		std::error_code ignored;
		std::filesystem::remove(log, ignored);
		return ok;
	}

	/// How similar is the result? In dB, 0 if there is none.
	double Try(VideoEncoder const& encoder, std::string& output) const {
		auto file = temp / agi::format("aegisub_fx_%d_gpu.mp4", static_cast<long long>(wxGetProcessId()));
		// It only says which one it has found at the higher level
		std::vector<std::string> args{"-loglevel", encoder.kind == VideoEncoder::SYSTEM ? "info" : "warning", "-f", "lavfi", "-i", Picture()};
		auto options = encoder.Arguments(18, 1, width, height, rate);
		args.insert(args.end(), options.begin(), options.end());
		args.insert(args.end(), {"-f", "mp4", file.string()});
		double same = 0;
		if (Run(args, output)) {
			std::string result;
			if (Run({"-loglevel", "info", "-i", file.string(), "-f", "lavfi", "-i", Picture(), "-lavfi", "[0:v]format=yuv420p[a];[a][1:v]psnr=shortest=1", "-f", "null", "-"}, result)) {
				// "[Parsed_psnr_1 @ ...] PSNR y:40.1 u:.. v:.. average:41.2 min:.. max:.."
				auto at = result.find("PSNR y:");
				if (at != result.npos) at = result.find("min:", at);
				if (at != result.npos) same = result.compare(at + 4, 3, "inf") == 0 ? 100 : std::atof(result.c_str() + at + 4);
				// Some lose the last pictures
				at = result.rfind("frame=");
				if (at == result.npos || std::atoi(result.c_str() + at + 6) != rate / 2) same = 0;
			}
			output += result;
		}
		std::error_code ignored;
		std::filesystem::remove(file, ignored);
		return same;
	}

public:
	Search(agi::fs::path const& ffmpeg, agi::fs::path const& temp, int width, int height)
	: ffmpeg(ffmpeg), temp(temp), width(width / 2 * 2), height(height / 2 * 2) { }

	GpuEncoder Find() const {
		GpuEncoder ret;
		static constexpr std::pair<VideoEncoder::Kind, int> all[] = {
			{VideoEncoder::NVIDIA, 0}, {VideoEncoder::NVIDIA, 1}, {VideoEncoder::AMD, 0},
			{VideoEncoder::SYSTEM, 0}, {VideoEncoder::SYSTEM, 1}, {VideoEncoder::SYSTEM, 2}};
		static const char *names[] = {"processor", "NVENC", "AMF", "Media Foundation"};
		bool missing[4] = {};
		for (auto [kind, variant] : all) {
			if (missing[kind]) continue;
			VideoEncoder encoder{kind, variant, ""};
			std::string output;
			auto begin = std::chrono::steady_clock::now();
			double same = Try(encoder, output);
			auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count();
			ret.log += agi::format("%s %d: %s, %d ms\n", names[kind], variant, same ? agi::format("%.1f dB", same) : std::string("doesn't work"), ms);
			if (!same) ret.log += output + "\n";
			if (kind == VideoEncoder::NVIDIA && Has(output, "minimum required Nvidia driver")) ret.old_driver = true;
			// There is no such card or driver, other options don't change that
			if (Has(output, "Cannot load nv") || Has(output, "No capable devices found") || Has(output, "minimum required Nvidia driver") || Has(output, "could not find any MFT")) missing[kind] = true;
			// Something is wrong with it if it looks a lot worse than it should.
			// x264 has 41 dB here, and 35 with a tenth of the bits it needs.
			if (same < 36) continue;
			if (kind == VideoEncoder::NVIDIA) encoder.name = CardName({"NVIDIA", "GeForce", "Quadro"});
			else if (kind == VideoEncoder::AMD) encoder.name = CardName({"AMD", "Radeon"});
			else if (Has(output, "NVIDIA")) encoder.name = CardName({"NVIDIA"});
			else if (Has(output, "Intel")) encoder.name = CardName({"Intel"});
			else if (Has(output, "AMD")) encoder.name = CardName({"AMD", "Radeon"});
			if (encoder.name.empty()) encoder.name = kind == VideoEncoder::NVIDIA ? "NVIDIA" : kind == VideoEncoder::AMD ? "AMD" : CardName({});
			ret.works = true;
			ret.encoder = encoder;
			break;
		}
		return ret;
	}
};

std::mutex known_mutex;
std::map<std::pair<int, int>, std::shared_future<GpuEncoder>> known;
bool broken = false;

std::shared_future<GpuEncoder> Get(agi::fs::path const& ffmpeg, agi::fs::path const& temp, int width, int height) {
	std::lock_guard<std::mutex> lock(known_mutex);
	auto& search = known[{width, height}];
	if (!search.valid()) {
		// Nobody has to wait for this thread when the program ends
		auto result = std::make_shared<std::promise<GpuEncoder>>();
		search = result->get_future().share();
		std::thread([=] {
			// Never at the same time as another one, they use the same files
			static std::mutex one;
			std::lock_guard<std::mutex> alone(one);
			try { result->set_value(Search(ffmpeg, temp, width, height).Find()); }
			catch (...) { result->set_value({}); }
		}).detach();
	}
	return search;
}
}

GpuEncoder FindGpuEncoder(agi::fs::path const& ffmpeg, agi::fs::path const& temp, int width, int height) {
	auto ret = Get(ffmpeg, temp, width, height).get();
	std::lock_guard<std::mutex> lock(known_mutex);
	if (broken) ret.works = false;
	return ret;
}

void PrepareGpuEncoder(agi::fs::path const& ffmpeg, agi::fs::path const& temp, int width, int height) { Get(ffmpeg, temp, width, height); }

bool KnowsGpuEncoder(int width, int height) {
	std::lock_guard<std::mutex> lock(known_mutex);
	auto it = known.find({width, height});
	return it != known.end() && it->second.valid() && it->second.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

void ForgetGpuEncoder() {
	std::lock_guard<std::mutex> lock(known_mutex);
	broken = true;
}
