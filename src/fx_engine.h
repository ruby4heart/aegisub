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

/// @file fx_engine.h
/// @brief Runs karaoke templates in the background

#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <vector>

struct lua_State;

/// A row of a karaoke template
struct FxRow {
	int number = 0; ///< Position in the file the row comes from
	bool code = false;
	int layer = 0;
	std::string effect;
	std::string text;

	bool operator==(FxRow const&) const = default;

	/// @param style Style of the lines the row should be used for
	std::string ToAss(std::string const& style) const;
};

/// Runs kara-templater in a Lua state of its own
///
/// An engine must only be used by one thread at a time, except for Cancel
class FxEngine {
	lua_State *L = nullptr;
	std::string load_error;
	std::atomic<bool> cancelled = false;

public:
	struct Options {
		int seed = 0;
		int width = 1920;
		int height = 1080;
		double fps = 24000 / 1001.;
		bool wrap = true; ///< Lines which are too long get more than one row
	};

	struct Result {
		bool ok = false;
		bool cancelled = false;
		std::string error;
		std::vector<std::string> lines; ///< Generated lines in ASS format
		std::vector<size_t> from; ///< Which one each of them was made of, counted like used, or npos
		std::vector<size_t> used; ///< Which of the lines that aren't rows had a template, starting at 0
	};

	/// Where a line is shown, if its style and margins don't say that
	struct Place {
		size_t line;       ///< Number of the event in the script, starting at 0
		int part, parts;   ///< Lines with several rows become several lines
		int margin[3];     ///< Left, right, vertical
		std::string style; ///< Name of the style
		std::string look;  ///< Style line if the tags of the line need another style
		std::string text;
	};

	FxEngine();
	~FxEngine();
	FxEngine(FxEngine const&) = delete;
	FxEngine& operator=(FxEngine const&) = delete;

	/// Generate an effect
	/// @param styles Style lines in ASS format
	/// @param rows Template rows
	/// @param style Name of the style the rows are for
	/// @param lines Karaoke lines in ASS format
	Result Run(std::vector<std::string> const& styles, std::vector<FxRow> const& rows, std::string const& style,
		std::vector<std::string> const& lines, Options const& options);

	/// Run all templates of a file
	/// @param script Style and event lines in ASS format
	Result RunScript(std::string const& script, Options const& options);

	/// Find out where lines are shown. Only returns what has to be changed.
	/// @param script Style and event lines in ASS format. The effect field of
	///               the events is "effect" for lines which get one, "fixed" for
	///               those which have one and "plain" for the others.
	std::vector<Place> Arrange(std::string const& script, Options const& options);

	/// Make a running Run return as soon as possible. Can be called from any
	/// thread, stays in effect until Resume is called.
	void Cancel() { cancelled = true; }
	void Resume() { cancelled = false; }
	bool IsCancelled() const { return cancelled || (is_cancelled && is_cancelled()); }
	/// Called on the thread the engine runs on
	std::function<bool()> is_cancelled;
};
