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
/// @file download.h
/// @brief Get a large file from the first place which has it

#pragma once

#include <libaegisub/fs.h>

#include <cstdint>
#include <string>
#include <vector>

namespace agi { class ProgressSink; }

struct Download {
	std::vector<std::string> places; ///< Addresses, all of them have the same file
	agi::fs::path target;
	int64_t size = 0;
	std::string sha256;              ///< In small letters
};

/// Get the file. What is already there from the last time isn't loaded again.
/// @return Nothing, or what went wrong. Also nothing if it was cancelled.
std::string RunDownload(Download const& download, agi::ProgressSink *ps);

/// SHA-256 of a file in small letters, or nothing if it can't be read or ps was cancelled
std::string HashFile(agi::fs::path const& file, agi::ProgressSink *ps);
