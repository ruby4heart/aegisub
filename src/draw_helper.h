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
/// @file draw_helper.h
/// @brief Draws subtitles in another process
///
/// VSFilter can only draw one picture at a time, which takes long with many
/// effects. Several processes with one VSFilter each don't have to wait for
/// each other.

#pragma once

#include <memory>
#include <string>

class AssFile;
class ChildProcess;
struct VideoFrame;

class DrawHelper {
	std::unique_ptr<ChildProcess> process;
	void *mapping = nullptr;
	unsigned char *shared = nullptr;

public:
	/// Returns when the process is ready, which can take some seconds
	/// @param provider Name of the subtitle renderer
	/// @param script Complete file, see GetScript
	DrawHelper(std::string const& provider, std::string const& script, int width, int height);
	~DrawHelper();

	/// Draw on a picture
	/// @param[in,out] frame Rows without gaps, the first one is at the top
	/// @return Did it work? The helper is of no use any more if it didn't.
	bool Draw(VideoFrame& frame, double time);
	/// End the process, can be called while another thread waits for it
	void Stop();
	/// Memory the process uses in bytes
	size_t Memory() const;

	/// Is there a way to use this at all?
	static bool IsPossible(std::string const& provider);
	/// What a renderer gets for these subtitles
	static std::string GetScript(AssFile& subs);
};

/// The other side: draws until nobody needs it any more
/// @param argument What the program was started with
void RunDrawHelper(std::string const& argument);
/// First argument for the program
constexpr const char *draw_helper_argument = "--draw-subtitles";
