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

#include "fx_engine.h"

#include "ass_dialogue.h"
#include "ass_karaoke.h"
#include "ass_style.h"
#include "auto4_base.h"
#include "options.h"

#include <algorithm>
#include <libaegisub/ass/karaoke.h>
#include <libaegisub/ass/time.h>
#include <libaegisub/dispatch.h>
#include <libaegisub/format.h>
#include <libaegisub/fs.h>
#include <libaegisub/log.h>
#include <libaegisub/lua/modules.h>
#include <libaegisub/lua/script_reader.h>
#include <libaegisub/lua/utils.h>
#include <libaegisub/path.h>

#include <boost/algorithm/string/predicate.hpp>
#include <sstream>

using namespace agi::lua;

namespace {
FxEngine *GetEngine(lua_State *L) {
	lua_getfield(L, LUA_REGISTRYINDEX, "fx_engine");
	auto engine = static_cast<FxEngine *>(lua_touserdata(L, -1));
	lua_pop(L, 1);
	return engine;
}

std::string StringField(lua_State *L, int idx, const char *name) {
	lua_getfield(L, idx, name);
	std::string ret = lua_isstring(L, -1) ? lua_tostring(L, -1) : "";
	lua_pop(L, 1);
	return ret;
}

double NumberField(lua_State *L, int idx, const char *name) {
	lua_getfield(L, idx, name);
	double ret = lua_tonumber(L, -1);
	lua_pop(L, 1);
	return ret;
}

bool BoolField(lua_State *L, int idx, const char *name) {
	lua_getfield(L, idx, name);
	bool ret = !!lua_toboolean(L, -1);
	lua_pop(L, 1);
	return ret;
}

int TextExtents(lua_State *L) {
	argcheck(L, !!lua_istable(L, 1), 1, "");
	argcheck(L, !!lua_isstring(L, 2), 2, "");

	AssStyle style;
	style.font = StringField(L, 1, "fontname");
	style.fontsize = NumberField(L, 1, "fontsize");
	style.bold = BoolField(L, 1, "bold");
	style.italic = BoolField(L, 1, "italic");
	style.underline = BoolField(L, 1, "underline");
	style.strikeout = BoolField(L, 1, "strikeout");
	style.scalex = NumberField(L, 1, "scale_x");
	style.scaley = NumberField(L, 1, "scale_y");
	style.spacing = NumberField(L, 1, "spacing");
	style.encoding = NumberField(L, 1, "encoding");
	std::string text = check_string(L, 2);

	double width = 0, height = 0, descent = 0, extlead = 0;
	bool ok = false;
#ifdef _WIN32
	ok = Automation4::CalculateTextExtents(&style, text, width, height, descent, extlead);
#else
	agi::dispatch::Main().Sync([&] { ok = Automation4::CalculateTextExtents(&style, text, width, height, descent, extlead); });
#endif
	if (!ok) return error(L, "Could not measure the text");
	push_value(L, width);
	push_value(L, height);
	push_value(L, descent);
	push_value(L, extlead);
	return 4;
}

int ParseKaraokeData(lua_State *L) {
	argcheck(L, !!lua_istable(L, 1), 1, "");
	AssDialogue line;
	line.Start = NumberField(L, 1, "start_time");
	line.End = NumberField(L, 1, "end_time");
	line.Text = StringField(L, 1, "text");

	int idx = 0;
	auto push = [&](int start, int duration, std::string const& tag, std::string const& text, std::string const& stripped) {
		lua_createtable(L, 0, 6);
		set_field(L, "duration", duration);
		set_field(L, "start_time", start);
		set_field(L, "end_time", start + duration);
		set_field(L, "tag", tag);
		set_field(L, "text", text);
		set_field(L, "text_stripped", stripped);
		lua_rawseti(L, -2, idx++);
	};

	// Same as the function for normal scripts: karaskel expects an empty
	// syllable in front
	lua_newtable(L);
	push(0, 0, "", "", "");

	agi::ass::Karaoke kara;
	SetKaraokeLine(kara, &line, false, false);
	for (auto const& syl : kara)
		push(syl.start_time - line.Start, syl.duration, syl.tag_type, syl.GetText(false), syl.text);
	return 1;
}

int CheckCancelled(lua_State *L) {
	push_value(L, GetEngine(L)->IsCancelled());
	return 1;
}

/// include for file names relative to automation/fxstudio or to the include folder
int Include(lua_State *L) {
	std::string name = check_string(L, 1);
	auto data = config::path->Decode("?data/automation/");
	auto file = data / "fxstudio" / name;
	if (name.find_first_of("/\\") == name.npos) {
		file = config::path->Decode("?user/automation/include/") / name;
		if (!agi::fs::FileExists(file))
			file = data / "include" / name;
	}
	if (!agi::fs::FileExists(file))
		return error(L, "Lua include not found: %s", name.c_str());
	if (!LoadFile(L, file))
		return error(L, "Error loading \"%s\": %s", name.c_str(), get_string_or_default(L, -1).c_str());
	int top = lua_gettop(L) - 1;
	lua_call(L, 0, LUA_MULTRET);
	return lua_gettop(L) - top;
}
}

std::string FxRow::ToAss(std::string const& style) const {
	// The row is for this style, so it mustn't be used for the other language
	// of bilingual subtitles just because it was written for all styles
	std::string words, last;
	for (size_t at = 0; at < effect.size();) {
		size_t end = std::min(effect.find(' ', at), effect.size());
		auto word = effect.substr(at, end - at);
		if (!word.empty()) {
			if (word != "all" || last == "fxgroup") (words += words.empty() ? "" : " ") += word;
			last = std::move(word);
		}
		at = end + 1;
	}
	return agi::format("Comment: %d,0:00:00.00,0:00:00.00,%s,,0,0,0,%s,%s", layer, style, words, text);
}

FxEngine::FxEngine() {
	L = luaL_newstate();
	if (!L) {
		load_error = "Could not initialize Lua";
		return;
	}

	preload_modules(L);
	push_value(L, exception_wrapper<Include>);
	lua_setglobal(L, "include");
	std::vector<agi::fs::path> include_path{config::path->Decode("?user/automation/include/"), config::path->Decode("?data/automation/include/")};
	if (!Install(L, include_path, config::path->Decode("?data/automation/include/"), config::path->Decode("?cache/auto4cache"))) {
		load_error = get_string_or_default(L, -1);
		return;
	}

	lua_pushlightuserdata(L, this);
	lua_setfield(L, LUA_REGISTRYINDEX, "fx_engine");

	lua_newtable(L);
	set_field<TextExtents>(L, "text_extents");
	set_field<ParseKaraokeData>(L, "parse_karaoke_data");
	set_field(L, "lua_automation_version", 4);
	lua_setglobal(L, "aegisub");
	push_value(L, exception_wrapper<CheckCancelled>);
	lua_setglobal(L, "fx_is_cancelled");

	if (!LoadFile(L, config::path->Decode("?data/automation/fxstudio/engine.lua")) || lua_pcall(L, 0, 0, 0))
		load_error = get_string_or_default(L, -1);
	lua_settop(L, 0);
}

FxEngine::~FxEngine() {
	if (L) lua_close(L);
}

FxEngine::Result FxEngine::Run(std::vector<std::string> const& styles, std::vector<FxRow> const& rows, std::string const& style,
	std::vector<std::string> const& lines, Options const& options)
{
	std::string script;
	for (auto const& line : styles) (script += line) += '\n';
	for (auto const& row : rows) (script += row.ToAss(style)) += '\n';
	for (auto const& line : lines) (script += line) += '\n';
	return RunScript(script, options);
}

FxEngine::Result FxEngine::RunScript(std::string const& script, Options const& options) {
	Result result;
	if (!load_error.empty()) {
		result.error = load_error;
		return result;
	}

	lua_getglobal(L, "fx_run");
	push_value(L, script);
	push_value(L, options.seed);
	push_value(L, options.width);
	push_value(L, options.height);
	push_value(L, options.fps);
	if (lua_pcall(L, 5, 3, 0)) {
		result.error = get_string_or_default(L, -1);
		lua_settop(L, 0);
	}
	else if (lua_isnil(L, 1))
		result.error = get_string_or_default(L, 2);
	else {
		result.ok = true;
		size_t len = 0;
		const char *text = lua_tolstring(L, 1, &len);
		std::string_view rest(text, len);
		while (!rest.empty()) {
			auto end = std::min(rest.find('\n'), rest.size());
			result.lines.emplace_back(rest.substr(0, end));
			rest.remove_prefix(std::min(end + 1, rest.size()));
		}
		std::istringstream used(get_string_or_default(L, 2));
		for (size_t n; used >> n; ) result.used.push_back(n - 1);
		std::istringstream from(get_string_or_default(L, 3));
		for (size_t n; from >> n; ) result.from.push_back(n - 1);
	}
	lua_settop(L, 0);
	// Effects leave a lot of garbage behind
	lua_gc(L, LUA_GCSTEP, 200);
	result.cancelled = IsCancelled();
	return result;
}

std::vector<FxEngine::Place> FxEngine::Arrange(std::string const& script, Options const& options) {
	std::vector<Place> ret;
	if (!load_error.empty()) return ret;

	lua_getglobal(L, "fx_arrange");
	push_value(L, script);
	push_value(L, options.width);
	push_value(L, options.height);
	push_value(L, options.wrap);
	if (!lua_pcall(L, 4, 1, 0)) {
		std::istringstream lines(get_string_or_default(L, 1));
		for (std::string line; std::getline(lines, line); ) {
			Place place;
			std::istringstream fields(line);
			fields >> place.line >> place.part >> place.parts >> place.margin[0] >> place.margin[1] >> place.margin[2];
			fields.ignore(1);
			std::getline(fields, place.style, '\t');
			std::getline(fields, place.look, '\t');
			std::getline(fields, place.text);
			if (!place.line) continue;
			--place.line;
			ret.push_back(std::move(place));
		}
	}
	else
		LOG_E("fx/arrange") << get_string_or_default(L, 1);
	lua_settop(L, 0);
	return ret;
}
