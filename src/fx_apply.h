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
/// @file fx_apply.h
/// @brief Puts effects into the file

#pragma once

#include "fx_engine.h"
#include "fx_preview.h"

#include <string>
#include <vector>

namespace agi { struct Context; }
class AssDialogue;
class wxWindow;

struct FxApplyResult {
	bool ok = false;
	bool cancelled = false;
	std::string error;
	size_t source_lines = 0;
	size_t generated = 0;
};

/// Lines of the selection which effects can be used on, i.e. neither generated
/// ones nor templates
std::vector<AssDialogue *> GetFxLines(agi::Context *c);

/// Can effects be used on the line, or has it already got one?
bool IsFxLine(AssDialogue const& line);
/// Was the line made by a template?
bool IsFxGenerated(AssDialogue const& line);
bool IsFxTemplate(AssDialogue const& line);
/// Was the template put into the file by ApplyFx?
bool IsStudioTemplate(AssDialogue const& line);
/// Name of the style which a copy of ApplyFx was made from
std::string FxBaseStyle(std::string const& name);

/// All lines which could have an effect, in ASS format and with their role for
/// FxEngine::Arrange
/// @param lines Lines which are going to have one
/// @param[out] all The same lines as they are in the file
std::vector<std::string> GetFxEvents(agi::Context *c, std::vector<AssDialogue *> const& lines, std::vector<AssDialogue *> *all = nullptr);

/// Everything about the open file which is needed to preview effects
FxScene MakeFxScene(agi::Context *c);

/// The line as it is passed to the templates: not commented, and with karaoke
/// tags for every syllable if it doesn't have any
std::string FxSourceLine(AssDialogue const& line, std::string const& style);

/// Use template rows on lines. The rows are stored in the file as well, so
/// that the result can be generated again, by the original Aegisub, too.
/// @param commit Tell everybody about the change and select the lines
FxApplyResult ApplyFx(agi::Context *c, std::vector<AssDialogue *> const& lines, std::vector<FxRow> const& rows, int seed, wxWindow *parent, bool commit = true);

/// Generate the lines of all templates in the file again
FxApplyResult RegenerateFx(agi::Context *c, wxWindow *parent, bool commit = true);

/// Delete generated lines and make the original ones visible again
/// @param templates Also delete the template rows
/// @return Number of deleted lines
size_t RemoveFx(agi::Context *c, bool templates);

/// Template rows which are used for a style of the open file
std::vector<FxRow> GetFileRows(agi::Context *c, std::string const& style, bool only_own = false);
