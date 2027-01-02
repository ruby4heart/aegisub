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
/// @file line_place.h
/// @brief Where in the picture a line is shown

#pragma once

#include <string>

namespace agi { struct Context; }
class AssDialogue;

/// Is it a sign or something else which belongs to the picture, and not
/// something that is said?
bool IsSign(AssDialogue const& line);

/// 0 at the bottom, 1 in the middle, 2 at the top
int GetRow(agi::Context *c, AssDialogue const& line);

/// The same for lines which would cover each other at the same time
std::string GetLinePlace(agi::Context *c, AssDialogue const& line);
