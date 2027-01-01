-- Runs Aegisub's own kara-templater outside of Aegisub, with enough
-- instrumentation to tell which row of a template produced which line and which
-- variables every row reads and writes.
local M = {}
local rawipairs = ipairs
function ipairs(t)
	if type(t) == "userdata" then
		return function(_, i) i = i + 1; local v = t[i]; if v ~= nil then return i, v end end, t, 0
	end
	return rawipairs(t)
end

local ROOT = os.getenv("AEGISUB_AUTOMATION") or "../../automation/"
package.path = ROOT .. "include/?.lua;" .. package.path
require "moonscript"
local moon = require "moonscript.base"
table.insert(package.loaders, 2, function(n)
	local p = ROOT .. "include/" .. n:gsub("%.", "/") .. ".moon"
	local h = io.open(p)
	if not h then return "\n\tno moon " .. p end
	h:close()
	return assert(moon.loadfile(p))
end)
package.preload["aegisub.unicode"] = function()
	local function w(b) return (not b or b < 0x80) and 1 or b < 0xE0 and 2 or b < 0xF0 and 3 or 4 end
	local u = {charwidth = function(s, i) return w(s:byte(i or 1)) end}
	u.chars = function(s)
		local i, n = 1, 0
		return function()
			if i > #s then return end
			local k = w(s:byte(i)); local c = s:sub(i, i + k - 1)
			i = i + k; n = n + 1
			return c, n
		end
	end
	u.len = function(s) local n = 0; for _ in u.chars(s) do n = n + 1 end; return n end
	u.codepoint = function(s) return s:byte(1) end
	u.to_lower_case, u.to_upper_case, u.to_fold_case = string.lower, string.upper, string.lower
	return u
end

local unicode = require "aegisub.unicode"
local function t2ms(x)
	local h, m, s, c = x:match("(%d+):(%d+):(%d+)%.(%d+)")
	return ((h * 60 + m) * 60 + s) * 1000 + c * 10
end
function M.ms2t(ms)
	if ms < 0 then ms = 0 end
	local cs = math.floor(ms / 10 + .5)
	return ("%d:%02d:%02d.%02d"):format(cs / 360000, cs / 6000 % 60, cs / 100 % 60, cs % 100)
end

function M.parse_ass(path)
	local out, sec = {}, ""
	for l in io.lines(path) do
		l = l:gsub("\r$", ""):gsub("^\239\187\191", "")
		local s = l:match("^%[(.-)%]"); if s then sec = s end
		local k, v = l:match("^([^:;!]+):%s?(.*)$")
		if sec == "Script Info" and k then
			out[#out + 1] = {class = "info", section = "[Script Info]", key = k, value = v, raw = l}
		elseif k == "Style" then
			local f, n = {}, tonumber
			for x in (v .. ","):gmatch("(.-),") do f[#f + 1] = x end
			-- One of the templates lost its shadow and vertical margin fields
			if #f == 21 then table.insert(f, 18, "0"); table.insert(f, 22, "10") end
			out[#out + 1] = {class = "style", section = "[V4+ Styles]", raw = l, name = f[1], fontname = f[2],
				fontsize = n(f[3]), color1 = f[4], color2 = f[5], color3 = f[6], color4 = f[7], bold = f[8] ~= "0",
				italic = f[9] ~= "0", underline = f[10] ~= "0", strikeout = f[11] ~= "0", scale_x = n(f[12]),
				scale_y = n(f[13]), spacing = n(f[14]), angle = n(f[15]), borderstyle = n(f[16]), outline = n(f[17]),
				shadow = n(f[18]), align = n(f[19]), margin_l = n(f[20]), margin_r = n(f[21]), margin_t = n(f[22]),
				margin_b = n(f[22]), encoding = n(f[23])}
		elseif k == "Dialogue" or k == "Comment" then
			local f, rest = {}, v
			for i = 1, 9 do local a, b = rest:match("^(.-),(.*)$"); f[i] = a; rest = b end
			out[#out + 1] = {class = "dialogue", section = "[Events]", raw = l, comment = k == "Comment",
				layer = tonumber(f[1]) or 0, start_time = t2ms(f[2]), end_time = t2ms(f[3]), style = f[4], actor = f[5],
				margin_l = tonumber(f[6]), margin_r = tonumber(f[7]), margin_t = tonumber(f[8]),
				margin_b = tonumber(f[8]), effect = f[9], text = rest, extra = {}}
		end
	end
	return out
end

local function clone(t) local r = {}; for k, v in pairs(t) do r[k] = v end; return r end
M.clone = clone

local log
aegisub = {
	gettext = function(s) return s end,
	video_size = function() return 1920, 1080, 16 / 9, 0 end,
	set_undo_point = function() end, register_filter = function() end, register_macro = function() end,
	progress = {set = function() end, task = function() end, title = function() end, is_cancelled = function() return false end},
	debug = {out = function(l, f, ...)
		if type(l) == "number" and l <= 3 and #log < 50 then log[#log + 1] = select("#", ...) > 0 and f:format(...) or f end
	end},
	ms_from_frame = function(f) return math.floor(f * 1001 / 24 + .5) end,
	frame_from_ms = function(m) return math.floor(m * 24 / 1001) end,
	cancel = function() error("__cancel__", 0) end,
	dialog = {display = function(def)
		local r = {}
		for _, c in pairs(def) do if c.name then r[c.name] = c.value or c.text or (c.items and c.items[1]) end end
		return true, r
	end},
	text_extents = function(st, s)
		local n = 0; for c in unicode.chars(s) do n = n + (#c > 1 and 1 or .55) end
		return n * st.fontsize * st.scale_x / 100, st.fontsize * st.scale_y / 100, st.fontsize * .2, 0
	end,
	parse_karaoke_data = function(line)
		local r, t = {[0] = {duration = 0, start_time = 0, end_time = 0, tag = "", text = "", text_stripped = ""}}, 0
		for tag, d, txt in line.text:gmatch("{\\([kK][of]?)(%d+)[^}]*}([^{]*)") do
			d = d * 10
			r[#r + 1] = {duration = d, start_time = t, end_time = t + d, tag = tag, text = txt, text_stripped = txt}
			t = t + d
		end
		if #r == 0 then
			local d = line.end_time - line.start_time
			r[1] = {duration = d, start_time = 0, end_time = d, tag = "", text = line.text,
				text_stripped = (line.text:gsub("{.-}", ""))}
		end
		return r
	end}
function include(n) return assert(loadfile(ROOT .. "include/" .. n))() end
assert(loadfile(ROOT .. "autoload/kara-templater.lua"))()

-- Names the templater itself keeps in the environment
local builtin = {}
for n in ("meta string math _G tenv retime fxgroup relayer restyle maxloop maxloops loopctl recall remember remember_line remember_syl remember_basesyl remember_if line syl basesyl orgline j maxj aegisub unicode"):gmatch("%S+") do builtin[n] = true end
M.builtin = builtin

local cur, trace, calls, last_row
local real_random, real_seed = math.random, math.randomseed
M.fixed_random = true
local function hash(s) local h = 5381; for i = 1, #s do h = (h * 33 + s:byte(i)) % 4294967296 end; return h end
-- The nth random number of a row depends on that row alone, so that a row
-- gives the same result by itself as it does among others
math.random = function(a, b)
	if not M.fixed_random then
		if b then return real_random(a, b) elseif a then return real_random(a) else return real_random() end
	end
	local key = M.random_key and M.random_key[cur] or cur or "?"
	calls[key] = (calls[key] or 0) + 1
	local h = (hash(key) + calls[key] * 2654435761) % 4294967296
	h = (h * 1103515245 + 12345) % 4294967296
	local r = math.floor(h / 65536) / 65536
	if not a then return r end
	if not b then a, b = 1, a end
	if b < a then error("bad argument #2 to 'random' (interval is empty)", 2) end
	return math.floor(a) + math.floor(r * (math.floor(b) - math.floor(a) + 1))
end
math.randomseed = function(s) if not M.fixed_random then real_seed(s) end end

local orig_code, orig_text = run_code_template, run_text_template
local proxies = setmetatable({}, {__mode = "k"})
local function proxy(tenv)
	if not proxies[tenv] then
		proxies[tenv] = setmetatable({}, {
			__index = function(_, k) if cur and not builtin[k] then trace[cur].r[k] = true end; return tenv[k] end,
			__newindex = function(_, k, v) if cur and not builtin[k] then trace[cur].w[k] = true end; tenv[k] = v end})
		tenv.tenv = proxies[tenv]
	end
	return proxies[tenv]
end
local function enter(key) if not trace[key] then trace[key] = {r = {}, w = {}} end; local old = cur; cur = key; return old end
-- Rows are told apart by an invisible number after their text, as the same text
-- can be in more than one row
local function split_key(t) return t:match("\1(.-)\1") or t, (t:gsub("\1.-\1", "")) end
function M.mark(r) r = clone(r); r.text = r.text .. "\1" .. r.n .. "\1"; return r end
function run_code_template(t, tenv)
	local key, code = split_key(t.code)
	local old = enter(key)
	orig_code(setmetatable({code = code}, {__index = t}), proxy(tenv))
	cur = old
end
function run_text_template(t, tenv, varctx)
	local key, text = split_key(t)
	local old = enter(key)
	local r = orig_text(text, proxy(tenv), varctx)
	cur = old; last_row = key
	return r
end

-- Returns ok, error, generated lines, log, trace
function M.run(rows)
	log, trace, calls, cur, last_row = {}, {}, {}, nil, nil
	local list = {}
	for i, r in ipairs(rows) do list[i] = clone(r) end
	local subs = newproxy(true)
	local mt = getmetatable(subs)
	mt.__len = function() return #list end
	mt.__index = function(_, k)
		if type(k) == "number" then return list[k] and clone(list[k]) end
		if k == "n" then return #list end
		if k == "script_resolution" then return function() return M.resx or 1920, M.resy or 1080 end end
		if k == "append" then return function(l) l = clone(l); l.from = last_row; list[#list + 1] = l end end
		if k == "insert" then return function(i, l) table.insert(list, i, clone(l)) end end
		if k == "delete" then return function(i) table.remove(list, i) end end
	end
	mt.__newindex = function(_, k, v) if k < 0 then table.insert(list, -k, clone(v)) else list[k] = clone(v) end end
	local ok, err = pcall(macro_apply_templates, subs, {})
	cur = nil
	local fx = {}
	for _, l in ipairs(list) do if l.class == "dialogue" and l.effect == "fx" then fx[#fx + 1] = l end end
	if not ok and err == "__cancel__" then err = log[#log] or "cancelled" end
	return ok, err, fx, log, trace
end

function M.json(v)
	local t = type(v)
	if t == "string" then
		return '"' .. v:gsub('[%z\1-\31\\"]', function(c) return ("\\u%04x"):format(c:byte()) end) .. '"'
	elseif t == "number" then
		return (v ~= v or v == math.huge or v == -math.huge) and "null" or ("%.14g"):format(v)
	elseif t == "table" then
		local o = {}
		if #v > 0 or next(v) == nil then
			for _, x in ipairs(v) do o[#o + 1] = M.json(x) end
			return "[" .. table.concat(o, ",") .. "]"
		end
		for k, x in pairs(v) do o[#o + 1] = M.json(tostring(k)) .. ":" .. M.json(x) end
		table.sort(o)
		return "{" .. table.concat(o, ",") .. "}"
	end
	return tostring(v)
end
return M
