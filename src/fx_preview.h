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
/// @file fx_preview.h
/// @brief Renders effects in the background

#pragma once

#include "fx_engine.h"

#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct VideoFrame;

/// Everything which is needed to make lines out of templates
struct FxScene {
	std::vector<std::string> info;   ///< Script properties
	std::vector<std::string> styles; ///< Style lines
	std::string style;               ///< Name of the style the rows are for
	std::vector<FxRow> rows;
	std::vector<std::string> lines;  ///< Lines to use the rows on
	std::vector<std::string> others; ///< Lines which are shown as they are
	/// Everything in the file with its role, see FxEngine::Arrange. If there is
	/// something, all lines which are shown together with the first one of
	/// lines are used instead of lines and others.
	std::vector<std::string> events;
	FxEngine::Options options;

	/// Get the finished subtitles
	std::string ToAss(std::vector<std::string> const& generated) const;
};

/// What to draw of a scene
struct FxShot {
	int width = 640;
	int height = 360;
	std::shared_ptr<VideoFrame> background; ///< Frame of the same size, or null
	double start = 0;  ///< Seconds
	double end = 0;    ///< Seconds. If not after start, the time in which there are generated lines is used.
	int count = 1;     ///< Number of frames
	/// Part of the picture which is wanted, everything if the width is 0
	struct { int x = 0, y = 0, width = 0, height = 0; } crop;
};

/// A thread which turns scenes into pictures
class FxWorker {
public:
	struct Info {
		FxEngine::Result const *result;
		double start, end; ///< Time of the shot
	};
	/// Both are called on the main thread
	using InfoCallback = std::function<void(FxEngine::Result const& result, double start, double end)>;
	using FrameCallback = std::function<void(int index, std::shared_ptr<VideoFrame> frame, int ms)>;

	FxWorker();
	~FxWorker();

	void Add(FxScene scene, FxShot shot, InfoCallback on_info, FrameCallback on_frame);
	/// Drop everything which isn't finished yet. None of the callbacks are
	/// called anymore after this.
	void Clear();

private:
	struct Job {
		FxScene scene;
		FxShot shot;
		InfoCallback on_info;
		FrameCallback on_frame;
	};
	/// Number of times Clear was called. Shared with the callbacks which are
	/// on their way to the main thread, as they may arrive after the worker
	/// was destroyed.
	std::shared_ptr<std::atomic<int>> generation = std::make_shared<std::atomic<int>>(0);

	std::unique_ptr<FxEngine> engine;
	std::mutex mutex;
	std::condition_variable wake;
	std::deque<Job> jobs;
	bool stop = false;
	std::thread thread;

	void Run();
	void Do(Job const& job, int gen);
};

/// Lines from "Dialogue: ..." text
double FxLineStart(std::string const& line);
double FxLineEnd(std::string const& line);
