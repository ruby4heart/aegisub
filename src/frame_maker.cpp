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
/// @file frame_maker.cpp
/// @see frame_maker.h

#include "frame_maker.h"

#include "ass_dialogue.h"
#include "ass_file.h"
#include "async_video_provider.h"
#include "draw_helper.h"
#include "include/aegisub/subtitles_provider.h"
#include "video_frame.h"

#include <libaegisub/exception.h>
#include <libaegisub/log.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <exception>
#include <list>
#include <map>
#include <mutex>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#undef min
#undef max
#endif

namespace {
using Clock = std::chrono::steady_clock;
using Bytes = std::vector<unsigned char>;
double Seconds(Clock::duration time) { return std::chrono::duration<double>(time).count(); }

/// Free memory in bytes
uint64_t FreeMemory() {
#ifdef _WIN32
	MEMORYSTATUSEX status{};
	status.dwLength = sizeof(status);
	if (GlobalMemoryStatusEx(&status)) return std::min(status.ullAvailPhys, status.ullAvailPageFile);
#endif
	return 0;
}

/// Put the rows where they belong, if the decoder had other ideas
void Tidy(VideoFrame& frame) {
	size_t row = static_cast<size_t>(frame.width) * 4, pitch = static_cast<size_t>(frame.pitch);
	if (frame.flipped) {
		Bytes other(row * frame.height);
		for (int y = 0; y < frame.height; ++y) memcpy(&other[y * row], &frame.data[(frame.height - 1 - y) * pitch], row);
		frame.data = std::move(other);
	}
	else if (pitch != row)
		for (int y = 1; y < frame.height; ++y) memmove(&frame.data[y * row], &frame.data[y * pitch], row);
	frame.flipped = false;
	frame.pitch = static_cast<int>(row);
}
}

struct FrameMaker::Private {
	AsyncVideoProvider *video;
	SubtitlesProvider& subs;
	std::string renderer, script;
	Options options;
	int width, height;
	/// When there is something to see at all
	std::vector<std::pair<int, int>> times;

	struct Job {
		int64_t n = 0;
		double time = 0;
		VideoFrame picture;
	};

	std::mutex mutex;
	std::condition_variable todo;     ///< For those who decode and draw
	std::condition_variable progress; ///< For the one who waits for pictures
	std::deque<Job> jobs;             ///< Nobody draws on them yet
	std::map<int64_t, Bytes> finished;
	std::vector<VideoFrame> spare_pictures;
	std::vector<Bytes> spare_bytes;
	int64_t next = 0;                 ///< Which one is needed
	int64_t ahead = 8;                ///< How many there can be at a time
	bool stop = false;
	std::exception_ptr failed;
	Bytes current;

	/// The helpers
	std::vector<std::thread> threads;
	std::list<DrawHelper *> helpers;
	int starting = 0, retire = 0, most = 1, highest = 1;
	size_t biggest = 0;               ///< Memory of the largest helper
	struct Sample { VideoFrame before, after; double time; };
	int samples_wanted = 0;
	std::optional<Sample> sample;

	double waited_video = 0, waited_drawing = 0, waited_now = 0;
	Clock::time_point begin = Clock::now(), looked = begin;

	Private(AsyncVideoProvider *video, SubtitlesProvider& subs, std::string const& renderer, AssFile& file, Options wanted)
	: video(video)
	, subs(subs)
	, renderer(renderer)
	, options(std::move(wanted))
	, width(video->GetWidth())
	, height(video->GetHeight())
	{
		if (DrawHelper::IsPossible(renderer)) {
			script = DrawHelper::GetScript(file);
			most = options.most ? options.most : std::clamp(static_cast<int>(std::thread::hardware_concurrency()) - 1, 1, 8);
		}
		if (options.transparent) {
			for (auto const& line : file.Events)
				if (!line.Comment && line.End > line.Start) times.emplace_back(line.Start, line.End);
			std::sort(times.begin(), times.end());
		}
		// Large pictures need a lot of memory
		ahead = std::clamp<int64_t>((700ll << 20) / (static_cast<int64_t>(width) * height * 4), most + 2, most + 8);
		threads.emplace_back([this] { Guard([this] { Decode(); }); });
		threads.emplace_back([this] { Guard([this] { Draw([this](VideoFrame& picture, double time) { return DrawHere(picture, time); }); }); });
	}

	~Private() {
		{
			std::lock_guard<std::mutex> lock(mutex);
			stop = true;
			for (auto helper : helpers) helper->Stop();
		}
		todo.notify_all();
		for (size_t n = 0; n < threads.size(); ++n) threads[n].join();
	}

	void Guard(std::function<void ()> work) {
		try { work(); }
		catch (...) {
			std::lock_guard<std::mutex> lock(mutex);
			if (!failed) failed = std::current_exception();
			progress.notify_all();
		}
	}

	void Decode() {
		for (int64_t n = 0; n < options.count; ++n) {
			Job job;
			{
				std::unique_lock<std::mutex> lock(mutex);
				todo.wait(lock, [&] { return stop || n < next + ahead; });
				if (stop) return;
				if (!spare_pictures.empty()) {
					job.picture = std::move(spare_pictures.back());
					spare_pictures.pop_back();
				}
			}
			int frame;
			std::tie(frame, job.time) = options.position(n);
			job.n = n;
			if (!options.transparent) {
				// The provider gets memory to use in exchange
				std::swap(job.picture, *video->GetFrame(frame, job.time * 1000, true));
				Tidy(job.picture);
			}
			std::lock_guard<std::mutex> lock(mutex);
			jobs.push_back(std::move(job));
			todo.notify_all();
		}
	}

	/// Draw with the renderer of this process
	bool DrawHere(VideoFrame& picture, double time) {
		bool copy;
		{
			std::lock_guard<std::mutex> lock(mutex);
			copy = samples_wanted && !sample;
		}
		Sample taken;
		if (copy) taken.before = picture;
		subs.DrawSubtitles(picture, time);
		if (copy && taken.before.data != picture.data) {
			taken.after = picture;
			taken.time = time;
			std::lock_guard<std::mutex> lock(mutex);
			sample = std::move(taken);
			todo.notify_all();
		}
		return true;
	}

	using DrawOn = std::function<bool (VideoFrame&, double)>;

	/// Draw only the subtitles
	///
	/// Renderers can't tell how transparent something is, but what is on black
	/// and on white can only look different where the background is visible.
	bool DrawTransparent(VideoFrame& black, VideoFrame& white, double time, DrawOn const& draw) const {
		black.width = width;
		black.height = height;
		black.pitch = width * 4;
		black.flipped = false;
		size_t size = static_cast<size_t>(black.pitch) * height;
		black.data.assign(size, 0);
		double ms = time * 1000;
		bool any = false;
		for (auto [start, end] : times) {
			if (start > ms + 50) break;
			if (end >= ms - 50) { any = true; break; }
		}
		if (!any) return true;
		white.width = width;
		white.height = height;
		white.pitch = black.pitch;
		white.flipped = false;
		white.data.assign(size, 255);
		if (!draw(black, time) || !draw(white, time)) return false;
		auto b = black.data.data();
		auto w = white.data.data();
		for (size_t i = 0; i < size; i += 4) {
			int seen = 0;
			for (int k = 0; k < 3; ++k) seen += std::max(0, w[i + k] - b[i + k]);
			int alpha = 255 - (seen + 1) / 3;
			if (alpha <= 0) { b[i] = b[i + 1] = b[i + 2] = b[i + 3] = 0; continue; }
			for (int k = 0; k < 3; ++k) b[i + k] = static_cast<unsigned char>(std::min(255, (b[i + k] * 255 + alpha / 2) / alpha));
			b[i + 3] = static_cast<unsigned char>(alpha);
		}
		return true;
	}

	/// Work until there is nothing left
	/// @param helping Can be sent away
	/// @return Was it able to draw until the end?
	bool Draw(DrawOn const& draw, bool helping = false) {
		std::optional<RgbToYuv> yuv;
		if (options.yuv) yuv.emplace(*options.yuv, width, height);
		VideoFrame white;
		for (;;) {
			Job job;
			Bytes result;
			{
				std::unique_lock<std::mutex> lock(mutex);
				todo.wait(lock, [&] { return stop || !jobs.empty() || next >= options.count || (helping && retire); });
				if (stop || next >= options.count) return true;
				if (helping && retire) { --retire; return true; }
				job = std::move(jobs.front());
				jobs.pop_front();
				if (!spare_bytes.empty()) {
					result = std::move(spare_bytes.back());
					spare_bytes.pop_back();
				}
			}
			bool good = options.transparent ? DrawTransparent(job.picture, white, job.time, draw) : draw(job.picture, job.time);
			if (!good) {
				// Somebody else has to do it
				std::lock_guard<std::mutex> lock(mutex);
				jobs.push_front(std::move(job));
				todo.notify_all();
				return false;
			}
			if (yuv) {
				result.resize(RgbToYuv::GetSize(width, height));
				yuv->Convert(job.picture.data.data(), job.picture.pitch, result.data());
			}
			else
				std::swap(result, job.picture.data);

			std::lock_guard<std::mutex> lock(mutex);
			finished[job.n] = std::move(result);
			spare_pictures.push_back(std::move(job.picture));
			if (job.n == next) progress.notify_all();
		}
	}

	/// Start another process and draw with it
	void Help() {
		std::unique_ptr<DrawHelper> helper;
		auto start = Clock::now();
		std::string problem;
		try { helper = std::make_unique<DrawHelper>(renderer, script, width, height); }
		catch (agi::Exception const& e) { problem = e.GetMessage(); }
		catch (std::exception const& e) { problem = e.what(); }

		// Does it draw exactly the same?
		std::unique_lock<std::mutex> lock(mutex);
		if (helper && !stop) {
			helpers.push_back(helper.get());
			++samples_wanted;
			todo.wait(lock, [&] { return stop || sample || next >= options.count; });
			if (sample) {
				auto test = *sample;
				lock.unlock();
				bool worked = helper->Draw(test.before, test.time);
				lock.lock();
				if (!worked) problem = "it doesn't answer";
				else if (test.before.data != test.after.data) problem = "it draws something else";
			}
			if (!--samples_wanted) sample.reset();
		}
		--starting;
		if (!problem.empty()) {
			LOG_W("video/helper") << "Can't draw in parallel: " << problem;
			most = 1;
		}
		else if (helper && !stop) {
			LOG_D("video/helper") << "Another helper draws after " << Seconds(Clock::now() - start) << " seconds";
			highest = std::max(highest, static_cast<int>(helpers.size()) + 1);
			lock.unlock();
			bool worked = Draw([&](VideoFrame& picture, double time) { return helper->Draw(picture, time); }, true);
			lock.lock();
			if (!worked && !stop) {
				LOG_W("video/helper") << "A helper has ended, going on without it";
				most = 1;
			}
		}
		if (helper) helpers.remove(helper.get());
		lock.unlock();
	}

	/// Would it be faster with more or fewer helpers? Needs the lock.
	void Balance(Clock::time_point now) {
		double period = Seconds(now - looked);
		if (period < .5) return;
		bool slow = waited_now > period * .2;
		looked = now;
		waited_now = 0;
		if (most < 2) return;

		for (auto helper : helpers) biggest = std::max(biggest, helper->Memory());
		auto available = FreeMemory();
		int count = static_cast<int>(helpers.size()) - retire;
		if (available < (500u << 20) && count > starting) {
			LOG_D("video/helper") << "Not enough memory, one helper less";
			++retire;
			most = std::max(1, count);
			todo.notify_all();
			return;
		}
		if (!slow || starting || retire || count + 1 >= most) return;
		if (available < std::max<uint64_t>(biggest, 400u << 20) * 3 / 2 + (1ull << 30)) return;
		// Starting one takes a while
		double speed = next / std::max(.1, Seconds(now - begin));
		if (next > 20 && (options.count - next) / speed < 4) return;
		++starting;
		threads.emplace_back([this] { Guard([this] { Help(); }); });
	}

	const Bytes *Next() {
		std::unique_lock<std::mutex> lock(mutex);
		if (!current.empty()) {
			spare_bytes.push_back(std::move(current));
			current.clear();
		}
		auto start = Clock::now();
		bool drawing = !jobs.empty() || options.transparent;
		progress.wait_for(lock, std::chrono::milliseconds(100), [&] { return failed || finished.count(next); });
		if (failed) std::rethrow_exception(failed);
		auto now = Clock::now();
		double waited = Seconds(now - start);
		(drawing ? waited_drawing : waited_video) += waited;
		if (drawing) waited_now += waited;
		Balance(now);

		auto it = finished.find(next);
		if (it == finished.end()) return nullptr;
		current = std::move(it->second);
		finished.erase(it);
		++next;
		todo.notify_all();
		return &current;
	}
};

FrameMaker::FrameMaker(AsyncVideoProvider *video, SubtitlesProvider& subs, std::string const& renderer, AssFile& script, Options options)
: d(std::make_unique<Private>(video, subs, renderer, script, std::move(options))) { }
FrameMaker::~FrameMaker() = default;
const std::vector<unsigned char> *FrameMaker::Next() { return d->Next(); }
double FrameMaker::WaitedForVideo() const { return d->waited_video; }
double FrameMaker::WaitedForDrawing() const { return d->waited_drawing; }
int FrameMaker::Drawers() const { return d->highest; }
