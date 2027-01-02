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
/// @file video_encoder.h
/// @brief Finds out how H.264 can be made on this computer

#pragma once

#include <libaegisub/fs.h>

#include <string>
#include <vector>

struct VideoEncoder {
	enum Kind {
		PROCESSOR, ///< x264
		NVIDIA,    ///< NVENC
		AMD,       ///< AMF
		SYSTEM     ///< Whatever Windows knows (Media Foundation), for Intel and old drivers
	} kind = PROCESSOR;
	int variant = 0;  ///< Old cards can't do everything
	std::string name; ///< Of the graphics card, can be empty

	/// Options for ffmpeg
	/// @param quality Like the crf of x264, smaller is better
	/// @param effort 0: fast, 1: medium, 2: thorough
	std::vector<std::string> Arguments(int quality, int effort, int width, int height, double fps) const;
};

/// What was found out about the graphics card
struct GpuEncoder {
	bool works = false;
	bool old_driver = false; ///< It would work with a newer driver
	VideoEncoder encoder;
	std::string log;         ///< What was tried
};

/// Encode some pictures with each graphics card and compare the result
///
/// Only returns an encoder which really works for videos with this size. Takes
/// some time when it's called for the first time and remembers the result.
/// @param ffmpeg The program
/// @param temp Folder for files
GpuEncoder FindGpuEncoder(agi::fs::path const& ffmpeg, agi::fs::path const& temp, int width, int height);
/// Start to find out in the background
void PrepareGpuEncoder(agi::fs::path const& ffmpeg, agi::fs::path const& temp, int width, int height);
/// Is the result known already?
bool KnowsGpuEncoder(int width, int height);
/// Don't use it any more because it failed later
void ForgetGpuEncoder();
