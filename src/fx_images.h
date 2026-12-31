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
/// @file fx_images.h
/// @brief Images which are used with \1img and similar tags

#pragma once

#include <string>
#include <vector>

namespace agi { struct Context; }

/// A path in a line of text
struct ImageReference {
	size_t pos, len; ///< Position of the path in the text
	std::string path;
};
std::vector<ImageReference> FindImages(std::string const& text);

/// Put the subtitles and their images into a zip file chosen by the user
void PackImages(agi::Context *c);

/// Make sure that the file has a folder to put images in, asks the user to
/// save it if necessary
bool HasScriptFolder(agi::Context *c);
