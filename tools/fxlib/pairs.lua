-- Checks whether the pieces of the library work, by themselves and together
--
-- usage: luajit pairs.lua single <part>/<parts> library.txt originals.txt ...
--        luajit pairs.lua pairs <part>/<parts> library.txt originals.txt ...
--        luajit pairs.lua wholes <part>/<parts> library.txt originals.txt ...
--        luajit pairs.lua again 0/1 library.txt originals.txt ... < pairs of ids
--
-- "single" runs every piece with all kinds of sentences. "pairs" puts the
-- pieces into groups so that every two of them are together in two groups, once
-- in each order, and checks that everything in a group still makes the same
-- lines as by itself. It writes "error" or "changed" for pairs which don't work,
-- and "random" if only the random numbers are different.
local here = arg[0]:match("^.*/") or ""
local R = dofile(here .. "runtime.lua")
local stubs = {text_extents = aegisub.text_extents, parse_karaoke_data = aegisub.parse_karaoke_data}
local ROOT = os.getenv("AEGISUB_AUTOMATION") or here .. "../../automation/"

-- The engine brings its own version of everything else
function fx_is_cancelled() return false end
function include(name)
	local file = name:find("/") and ROOT .. "fxstudio/" .. name or ROOT .. "include/" .. name
	return assert(loadfile(file))()
end
aegisub = {text_extents = stubs.text_extents, parse_karaoke_data = stubs.parse_karaoke_data}
assert(loadfile(ROOT .. "fxstudio/engine.lua"))()

local function split(s, sep)
	local r = {}
	for x in (s .. sep):gmatch("(.-)" .. sep) do r[#r + 1] = x end
	return r
end

local items, PIECES = {}, {}
for i = 3, #arg do
	local rows, title
	for line in io.lines(arg[i]) do
		local f = split(line, "\t")
		if f[1] == "T" then rows, title = {}, f[2]
		elseif f[1] == "R" then rows[f[2]] = {code = f[3] == "code", layer = f[4], effect = f[5], text = f[6], n = tonumber(f[2])}
		elseif f[1] == "P" then
			local mine = {}
			if f[11] == "*" then
				for _, r in pairs(rows) do mine[#mine + 1] = r end
				table.sort(mine, function(a, b) return a.n < b.n end)
			else for _, n in ipairs(split(f[11], ",")) do mine[#mine + 1] = rows[n] end end
			-- PIECES has the ones which aren't checked
			local list = (f[3] == "whole") == (arg[1] == "wholes") and items or PIECES
			list[#list + 1] = {recipe = f[13], id = f[2], title = title, rows = mine, heavy = f[6]:find("h") ~= nil, like = f[7]}
		end
	end
end

local style = "Style: Default,Noto Sans CJK SC,80,&H00FFFFFF,&H000000FF,&H00202020,&H80000000,-1,0,0,0,100,100,0,0,1,3,2,2,40,40,50,1"
local function kara(start, stop, text) return ("Dialogue: 0,%s,%s,Default,,0,0,0,,%s"):format(start, stop, text) end
local scenes = {
	{"normal", kara("0:00:02.00", "0:00:04.40", "{\\k60}特{\\k60}效{\\k60}字{\\k60}幕")},
	{"one", kara("0:00:02.00", "0:00:03.00", "{\\k100}啊")},
	{"plain", kara("0:00:02.00", "0:00:05.00", "没有逐字时间")},
	{"long", kara("0:00:02.00", "0:00:09.60", ("{\\k40}我{\\k36}们"):rep(10))},
	{"english", kara("0:00:02.00", "0:00:04.50", "{\\k50}Hello {\\k50}my {\\k60}dear {\\k90}friend")},
	{"short", kara("0:00:02.00", "0:00:02.40", "{\\k10}快{\\k10}一{\\k10}点{\\k10}唱")},
	{"first", kara("0:00:00.00", "0:00:02.00", "{\\k50}开{\\k50}头{\\k50}就{\\k50}唱")},
	{"blank", kara("0:00:02.00", "0:00:04.60", "{\\k30}{\\k50}星 {\\k30}　{\\k50}星{\\k0}，{\\k100}star")},
	{"two", kara("0:00:02.00", "0:00:04.40", "{\\k60}上{\\k60}下\\N{\\k60}两{\\k60}行")},
}

local function key(r) return (r.code and "c" or "t") .. r.layer .. "\n" .. r.effect .. "\n" .. r.text end
local function script(list, scene)
	-- The same as AddFxRows in fx_recipe.cpp
	local rows = {}
	for _, item in ipairs(list) do
		local done, waiting, where = 0, {}, {}
		for i = #rows, 1, -1 do where[rows[i].key] = i end
		local before = #rows
		local merged = {}
		for _, r in ipairs(item.rows) do
			r.key = r.key or key(r)
			local k = where[r.key]
			if k and k > done then
				for i = done + 1, k - 1 do merged[#merged + 1] = rows[i] end
				for _, w in ipairs(waiting) do merged[#merged + 1] = w end
				merged[#merged + 1], done, waiting = rows[k], k, {}
			elseif not k then waiting[#waiting + 1] = r end
		end
		for i = done + 1, before do merged[#merged + 1] = rows[i] end
		for _, w in ipairs(waiting) do merged[#merged + 1] = w end
		rows = merged
	end
	local out = {style}
	for _, r in ipairs(rows) do
		local words = {}
		for w in r.effect:gmatch("%S+") do if w ~= "all" or words[#words] == "fxgroup" then words[#words + 1] = w end end
		out[#out + 1] = ("Comment: %s,0:00:00.00,0:00:00.00,Default,,0,0,0,%s,%s"):format(r.layer, table.concat(words, " "), r.text)
	end
	out[#out + 1] = scene
	return table.concat(out, "\n")
end
local function run(list, scene)
	local text, err = fx_run(script(list, scene), 7, 1920, 1080, 24000 / 1001)
	return text, err
end
-- What a line looks like without its random numbers
local function shape(line)
	line = line:gsub("&H%x+&", "&"):gsub("%-?%d+%.?%d*", "0"):gsub("\\t(%b())", "T"):gsub("T[T0%s]*", "T")
	-- Drawings
	return (line:gsub("[mnlb] 0[mnlbspc 0]*", "D"))
end
local function clean(s) return (tostring(s):gsub("%s+", " "):sub(1, 200)) end

-- Some effects go to the left for every other line of the file. The rows of
-- other pieces move the lines, which is fine, so this mustn't count.
if arg[1] ~= "single" then
	for _, item in ipairs(items) do
		for _, r in ipairs(item.rows) do r.text = r.text:gsub("%f[%w]line%.i%f[%W]", "3"):gsub("%$li%f[%W]", "3") end
	end
end

if arg[1] == "wholes" then
	-- Is an effect still the same after it was taken apart?
	local part, parts = arg[2]:match("(%d+)/(%d+)")
	local all = {}
	for _, item in ipairs(PIECES) do all[item.id] = item end
	local function shapes(list)
		local text, err = run(list, scenes[1][2])
		if not text then return nil, err end
		local r, n = {}, 0
		for line in text:gmatch("[^\n]+") do
			line = shape(line)
			r[line] = (r[line] or 0) + 1
			n = n + 1
		end
		return r, n
	end
	for i, item in ipairs(items) do
		if i % parts == tonumber(part) and (item.recipe or "") ~= "" and not item.heavy then
			local list, missing = {}, nil
			for _, id in ipairs(split(item.recipe, "+")) do
				if all[id] then list[#list + 1] = all[id] else missing = id end
			end
			local a, n = shapes({item})
			local b, m = shapes(list)
			local lost, more = 0, 0
			if a and b then
				for line in pairs(a) do if not b[line] then lost = lost + 1 end end
				for line in pairs(b) do if not a[line] then more = more + 1 end end
			end
			print(item.id, missing and "missing " .. missing or not a and "whole fails" or not b and "parts fail" or lost + more > 0 and "different" or n ~= m and "count" or "same", tostring(n):sub(1, 120), tostring(m):sub(1, 120), lost, more)
			io.flush()
		end
	end
	return
end

local part, parts = arg[2]:match("(%d+)/(%d+)")
part, parts = tonumber(part), tonumber(parts)

if arg[1] == "single" then
	for i, item in ipairs(items) do
		if i % parts == part then
			for _, scene in ipairs(scenes) do
				local start = os.clock()
				local text, err = run({item}, scene[2])
				local n = 0
				if text then for _ in text:gmatch("[^\n]+") do n = n + 1 end end
				-- Expressions which give nil stay in the text
				local left = text and text:match("nil") or ""
				print(item.id, scene[1], text and "ok" or "error", n, #(text or ""), ("%.2f"):format(os.clock() - start), left ~= "" and "nil in the text" or "", text and "" or clean(err))
				io.flush()
			end
		end
	end
	return
end

-- All points and lines of a plane over a field with q elements: any two points are on exactly one line
local usable = {}
for _, item in ipairs(items) do
	if not item.heavy then
		local text = run({item}, scenes[1][2])
		if text and text ~= "" and #text < 3e6 then
			item.lines, item.count = {}, 0
			for line in text:gmatch("[^\n]+") do item.lines[line] = (item.lines[line] or 0) + 1; item.count = item.count + 1 end
			usable[#usable + 1] = item
		end
	end
end
local function prime(n) for i = 2, math.sqrt(n) do if n % i == 0 then return false end end return true end
local q = math.ceil(math.sqrt(#usable))
while not prime(q) do q = q + 1 end
io.stderr:write(#usable, " pieces, groups of ", q, "\n")

-- Returns the pieces which aren't the same as by themselves
-- @param loose Other random numbers are fine, which the same template in two pieces gives
local function check(list, loose)
	local text, err = run(list, scenes[1][2])
	if not text then return nil, err end
	local found = {}
	for line in text:gmatch("[^\n]+") do
		if loose then line = shape(line) end
		found[line] = (found[line] or 0) + 1
	end
	local bad = {}
	for _, item in ipairs(list) do
		local lines = item.lines
		if loose then
			lines = {}
			for line, n in pairs(item.lines) do line = shape(line); lines[line] = 1 end
		end
		for line, n in pairs(lines) do
			if (found[line] or 0) < n then bad[#bad + 1] = item; break end
		end
	end
	return bad
end
local pairs_done, groups = 0, 0
local function group(list)
	groups = groups + 1
	if #list < 2 or groups % parts ~= part then return end
	pairs_done = pairs_done + #list * (#list - 1) / 2
	local bad, err = check(list)
	if bad and #bad == 0 then return end
	-- Find the ones which don't like each other
	local seen = {}
	for a = 1, #list do
		for b = a + 1, #list do
			local worse, e = check({list[a], list[b]})
			if not worse then print("error", list[a].id, list[b].id, clean(e)); seen[1] = true
			else
				local rest = #worse > 0 and check({list[a], list[b]}, true) or {}
				for _, item in ipairs(worse) do
					print(#rest > 0 and "changed" or "random", list[a].id, list[b].id, item.id)
					seen[1] = true
				end
			end
		end
	end
	if not seen[1] then
		local ids = {}
		for _, item in ipairs(bad or list) do ids[#ids + 1] = item.id end
		print("group", clean(err or ""), table.concat(ids, ","))
	end
	io.flush()
end
if arg[1] == "again" then
	-- Only these pairs, from standard input
	local known = {}
	for _, item in ipairs(usable) do known[item.id] = item end
	parts, part = 1, 0
	for line in io.lines() do
		local a, b = line:match("^(%S+)%s+(%S+)")
		if known[a] and known[b] then group({known[a], known[b]}); group({known[b], known[a]}) end
	end
	return
end
local function at(x, y) return usable[x * q + y + 1] end
local function reversed(list) local r = {}; for i = #list, 1, -1 do r[#r + 1] = list[i] end; return r end
for slope = 0, q do
	for start = 0, q - 1 do
		local list = {}
		for x = 0, q - 1 do
			local item
			if slope == q then item = at(start, x) else item = at(x, (slope * x + start) % q) end
			if item then list[#list + 1] = item end
		end
		group(list)
		group(reversed(list))
	end
end
io.stderr:write(("part %d: %d pairs\n"):format(part, pairs_done))
