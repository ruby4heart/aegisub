-- Runs kara-templater for the effect studio.
--
-- The studio generates effects over and over while the user is choosing them,
-- so this runs in a Lua state of its own on a background thread, works on text
-- rather than on the open file, and draws the random numbers of every template
-- row from a seed, which makes a result one likes repeatable.
--
-- Provided by the host: aegisub.text_extents, aegisub.parse_karaoke_data,
-- fx_is_cancelled and include.

local unicode = require "aegisub.unicode"

local log = {}
local fps, resx, resy, seed = 24000 / 1001, 1920, 1080, 0

aegisub.gettext = function(s) return s end
aegisub.video_size = function() return resx, resy, resx / resy, 0 end
aegisub.ms_from_frame = function(f) return math.floor(f * 1000 / fps + .5) end
aegisub.frame_from_ms = function(ms) return math.floor(ms * fps / 1000) end
aegisub.set_undo_point = function() end
aegisub.register_filter = function() end
aegisub.register_macro = function() end
aegisub.cancel = function() error("__cancel__", 0) end
aegisub.progress = {
	set = function() if fx_is_cancelled() then aegisub.cancel() end end,
	task = function() end,
	title = function() end,
	is_cancelled = function() return fx_is_cancelled() end
}
aegisub.debug = {out = function(level, format, ...)
	if type(level) == "number" and level <= 3 and #log < 20 then
		log[#log + 1] = select("#", ...) > 0 and format:format(...) or format
	end
end}
aegisub.log = aegisub.debug.out
aegisub.dialog = {display = function(def)
	-- Nothing should open windows during a preview, so go with the defaults
	local result = {}
	for _, control in pairs(def) do
		if control.name then result[control.name] = control.value or control.text or (control.items and control.items[1]) end
	end
	return true, result
end}

-- The fake subtitles object has to work with ipairs
local rawipairs = ipairs
function ipairs(t)
	if type(t) == "userdata" then
		return function(_, i) i = i + 1; local v = t[i]; if v ~= nil then return i, v end end, t, 0
	end
	return rawipairs(t)
end

include "../autoload/kara-templater.lua"
include "../autoload/keep-positions.lua"

-- Many templates spread colours over the syllables of a line with (i-1)/(n-1),
-- which isn't a number if there is only one
local real_hsv = HSV_to_RGB
function HSV_to_RGB(h, s, v)
	if h - h ~= 0 then h = 0 end
	return real_hsv(h, s, v)
end

-- The nth random number of a row only depends on the seed and on what the row
-- looks like without its numbers and colours. That way neither adding another
-- effect nor adjusting one shuffles everything.
-- Every row carries the seed of its style: "key:seed".
local current, calls = "", {}
local bit = require "bit"
local function hash(s)
	local h = 5381
	for i = 1, #s do h = (h * 33 + s:byte(i)) % 4294967296 end
	return h
end
-- 32 bit multiplication, the product of two such numbers does not fit into a double
local function mul(a, b)
	local low = a % 65536
	return (low * b + (a - low) / 65536 * (b % 65536) * 65536) % 4294967296
end
-- The last steps of MurmurHash3, neighbouring numbers have nothing in common afterwards
local function mix(h)
	h = mul(bit.bxor(h, bit.rshift(h, 16)) % 4294967296, 0x85ebca6b)
	h = mul(bit.bxor(h, bit.rshift(h, 13)) % 4294967296, 0xc2b2ae35)
	return bit.bxor(h, bit.rshift(h, 16)) % 4294967296
end
math.random = function(a, b)
	calls[current] = (calls[current] or 0) + 1
	local h = mix((mix(hash(current ~= "" and current or ":" .. seed)) + calls[current]) % 4294967296)
	local r = h / 4294967296
	if not a then return r end
	if not b then a, b = 1, a end
	if b < a then a, b = b, a end
	return math.floor(a) + math.floor(r * (math.floor(b) - math.floor(a) + 1))
end
math.randomseed = function() end

local count = 0
local function enter(text)
	local old = current
	current = text:match("\1(.-)\1") or ""
	count = count + 1
	if count % 64 == 0 and fx_is_cancelled() then aegisub.cancel() end
	return old, (text:gsub("\1.-\1", ""))
end
local run_code, run_text = run_code_template, run_text_template
function run_code_template(template, env)
	local old, code = enter(template.code)
	run_code(setmetatable({code = code}, {__index = template}), env)
	current = old
end
function run_text_template(template, env, varctx)
	local old, text = enter(template)
	local result = run_text(text, env, varctx)
	current = old
	return result
end

local function to_ms(time)
	local h, m, s, c = time:match("(%d+):(%d+):(%d+)%.(%d+)")
	return ((h * 60 + m) * 60 + s) * 1000 + c * 10
end
local function to_time(ms)
	local cs = math.max(0, math.floor(ms / 10 + .5))
	return ("%d:%02d:%02d.%02d"):format(cs / 360000, cs / 6000 % 60, cs / 100 % 60, cs % 100)
end

local function row_key(effect, text, seen)
	local key = hash((effect .. text):gsub("&H%x+&?", "C"):gsub("%d+%.?%d*", "#"))
	seen[key] = (seen[key] or 0) + 1
	return key .. "." .. seen[key]
end

-- Scripts see the colours of styles with the & which ends them in tags
local function c(colour)
	return (colour:gsub("&$", "")) .. "&"
end

local function parse(text)
	local lines = {
		{class = "info", section = "[Script Info]", key = "PlayResX", value = tostring(resx)},
		{class = "info", section = "[Script Info]", key = "PlayResY", value = tostring(resy)},
	}
	local seen, seeds, source = {}, {}, 0
	for line in text:gmatch("[^\n]+") do
		local key, value = line:match("^(%a+):%s?(.*)$")
		if key == "Style" then
			local f, n = {}, tonumber
			for x in (value .. ","):gmatch("(.-),") do f[#f + 1] = x end
			lines[#lines + 1] = {class = "style", section = "[V4+ Styles]", raw = line, name = f[1], fontname = f[2],
				fontsize = n(f[3]), color1 = c(f[4]), color2 = c(f[5]), color3 = c(f[6]), color4 = c(f[7]), bold = f[8] ~= "0",
				italic = f[9] ~= "0", underline = f[10] ~= "0", strikeout = f[11] ~= "0", scale_x = n(f[12]),
				scale_y = n(f[13]), spacing = n(f[14]), angle = n(f[15]), borderstyle = n(f[16]), outline = n(f[17]),
				shadow = n(f[18]), align = n(f[19]), margin_l = n(f[20]), margin_r = n(f[21]), margin_t = n(f[22]),
				margin_b = n(f[22]), encoding = n(f[23]), fields = f}
		elseif key == "Dialogue" or key == "Comment" then
			local f, rest = {}, value
			for i = 1, 9 do f[i], rest = rest:match("^(.-),(.*)$") end
			local kind = key == "Comment" and f[9]:lower():match("^%s*(%a+)")
			if kind == "template" or kind == "code" then
				-- Written into files by the studio
				local own = tonumber(rest:match("^%s*fxseed%s*=%s*(%d+)%s*$"))
				if own then seeds[f[4]], seed = own, own end
				seen[f[4]] = seen[f[4]] or {}
				rest = rest .. "\1" .. row_key(f[9], rest, seen[f[4]]) .. ":" .. (seeds[f[4]] or seed) .. "\1"
			else
				source = source + 1
			end
			lines[#lines + 1] = {class = "dialogue", section = "[Events]", raw = line, comment = key == "Comment",
				layer = tonumber(f[1]) or 0, start_time = to_ms(f[2]), end_time = to_ms(f[3]), style = f[4], actor = f[5],
				margin_l = tonumber(f[6]), margin_r = tonumber(f[7]), margin_t = tonumber(f[8]),
				margin_b = tonumber(f[8]), effect = f[9], text = rest, extra = {},
				source = kind ~= "template" and kind ~= "code" and source or nil}
		end
	end
	return lines
end

local function clone(t)
	local r = {}
	for k, v in pairs(t) do r[k] = v end
	return r
end

-- Returns the generated lines as text, the numbers of the lines which got an
-- effect and the numbers of the lines which every generated one was made of, or
-- nil and what went wrong
function fx_run(text, new_seed, w, h, frame_rate)
	log, calls, current = {}, {}, ""
	seed, resx, resy, fps = new_seed, w, h, frame_rate

	local list = parse(text)
	local subs = newproxy(true)
	local mt = getmetatable(subs)
	mt.__len = function() return #list end
	mt.__index = function(_, k)
		if type(k) == "number" then return list[k] and clone(list[k]) end
		if k == "n" then return #list end
		if k == "script_resolution" then return function() return resx, resy end end
		if k == "append" then return function(line) list[#list + 1] = clone(line) end end
		if k == "insert" then return function(i, line) table.insert(list, i, clone(line)) end end
		if k == "delete" then return function(i) table.remove(list, i) end end
	end
	mt.__newindex = function(_, k, v)
		if k < 0 then table.insert(list, -k, clone(v)) else list[k] = clone(v) end
	end

	local ok, err = pcall(macro_apply_templates, subs, {})
	if not ok then
		if err == "__cancel__" then err = log[1] or "cancelled" end
		return nil, tostring(err)
	end

	local out, used, from = {}, {}, {}
	for _, line in rawipairs(list) do
		if line.source and line.comment and line.effect == "karaoke" then used[#used + 1] = line.source end
		if line.class == "dialogue" and line.effect == "fx" and line.end_time > line.start_time then
			from[#from + 1] = line.source or 0
			out[#out + 1] = ("Dialogue: %d,%s,%s,%s,%s,%d,%d,%d,fx,%s"):format(math.max(0, line.layer), to_time(line.start_time),
				to_time(line.end_time), line.style, line.actor or "", line.margin_l or 0, line.margin_r or 0, line.margin_t or 0,
				(line.text:gsub("[\r\n]", " ")))
		end
	end
	return table.concat(out, "\n"), table.concat(used, " "), table.concat(from, " ")
end

-- Find out where lines are shown, see keep-positions.lua. Their effect field
-- is the role they have. Returns one line of text for every change.
function fx_arrange(text, w, h, wrap)
	log, resx, resy = {}, w, h
	local lines, styles = {}, {}
	for _, line in rawipairs(parse(text)) do
		if line.class == "style" then
			styles[line.name] = line
			styles[1] = styles[1] or line
		elseif line.class == "dialogue" then
			line.role = line.effect
			lines[#lines + 1] = line
		end
	end
	if not styles[1] then return "" end

	local function flag(x) return x and "-1" or "0" end
	local out = {}
	for _, change in rawipairs(arrange_lines(lines, styles, w, h, not wrap)) do
		local look, style = change.look, ""
		if look then
			local f = clone(look.fields)
			f[1], f[2], f[3] = change.style, look.fontname, ("%g"):format(look.fontsize)
			for i = 1, 4 do f[3 + i] = look["color" .. i]:gsub("&$", "") end
			f[8], f[9], f[10], f[11] = flag(look.bold), flag(look.italic), flag(look.underline), flag(look.strikeout)
			f[12], f[13], f[14] = ("%g"):format(look.scale_x), ("%g"):format(look.scale_y), ("%g"):format(look.spacing)
			f[17], f[18], f[19] = ("%g"):format(look.outline), ("%g"):format(look.shadow), ("%d"):format(look.align)
			style = "Style: " .. table.concat(f, ",", 1, 23)
		end
		out[#out + 1] = ("%d %d %d %d %d %d\t%s\t%s\t%s"):format(change.line, change.part, change.parts, change.margin_l,
			change.margin_r, change.margin_v, change.style, style, change.text)
	end
	return table.concat(out, "\n")
end
