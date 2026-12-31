-- Checks the parts written by build.py
--
-- usage: luajit verify.lua parts.tsv
--
-- Every line of the input is an item: id, template file and rows (number, kind,
-- layer, style, old effect, old text, new effect, new text), separated by \31.
-- An item is good if it generates the same lines after its variables got new
-- names, both by itself and together with the previous item from another file.
local R = dofile((arg[0]:match("^.*/") or "") .. "runtime.lua")

local function split(s, sep)
	local r = {}
	for x in (s .. sep):gmatch("(.-)" .. sep) do r[#r + 1] = x end
	return r
end
local function row(n, kind, layer, style, effect, text)
	return R.mark{class = "dialogue", section = "[Events]", comment = true, layer = tonumber(layer), start_time = 0, end_time = 0, style = style,
		actor = "", margin_l = 0, margin_r = 0, margin_t = 0, margin_b = 0, effect = effect, text = text, extra = {}, n = n}
end
local bases = {}
local function base(path)
	if not bases[path] then
		local b, has_line = {}, false
		for _, r in ipairs(R.parse_ass(path)) do
			local head = r.class == "dialogue" and r.effect:lower():match("^%s*(%a+)")
			if head ~= "template" and head ~= "code" and (r.class ~= "dialogue" or r.effect ~= "fx" and r.text ~= "") then b[#b + 1] = r; has_line = has_line or r.class == "dialogue" end
		end
		if not has_line then
			b[#b + 1] = {class = "dialogue", section = "[Events]", comment = false, layer = 0, start_time = 0, end_time = 5000, style = "Default",
				actor = "", margin_l = 0, margin_r = 0, margin_t = 0, margin_b = 0, effect = "", extra = {},
				text = "{\\k50}特{\\k50}效{\\k50}字{\\k50}幕{\\k300}Aegisub"}
		end
		bases = {[path] = b}
	end
	return bases[path]
end
local function run(path, rows)
	local list = {}
	for _, r in ipairs(base(path)) do list[#list + 1] = r end
	for _, r in ipairs(rows) do list[#list + 1] = r end
	return R.run(list)
end
local function show(fx, mine)
	-- Expressions which give nil are left in the text, together with the new names
	local out = {}
	for _, l in ipairs(fx) do if not mine or mine[l.from] then out[#out + 1] = table.concat({l.layer, l.start_time, l.end_time, l.style, (l.text:gsub("([%a_]%w*)_[a-z][a-z]%f[%W]", "%1"))}, "|") end end
	return table.concat(out, "\n"), #out
end

local previous
for line in io.lines(arg[1]) do
	local f = split(line, "\31")
	local id, path, old, new, mine = f[1], f[2], {}, {}, {}
	for i = 3, #f, 8 do
		old[#old + 1] = row(f[i], f[i + 1], f[i + 2], f[i + 3], f[i + 4], f[i + 5])
		new[#new + 1] = row(f[i], f[i + 1], f[i + 2], f[i + 3], f[i + 6], f[i + 7])
		mine[f[i]] = true
	end
	local ok1, err1, fx1 = run(path, old)
	local ok2, err2, fx2 = run(path, new)
	local want, n = show(fx1, mine)
	local status = not ok1 and "broken" or not ok2 and "renaming broke it" or show(fx2, mine) ~= want and "renaming changed it" or n == 0 and "empty" or "ok"
	local mixed = ""
	if status == "ok" then
		if previous and previous.path ~= path then
			-- Other numbers for the rows of the other file, whose lines are ignored
			local both = {}
			for i, r in ipairs(previous.new) do both[i] = R.clone(r); both[i].text = r.text:gsub("\1(.-)\1", "\1p%1\1") end
			for _, r in ipairs(new) do both[#both + 1] = r end
			local ok, err, fx = run(path, both)
			mixed = not ok and "error: " .. tostring(err):sub(1, 160):gsub("%s+", " ") or show(fx, mine) ~= want and "changed" or "ok"
			mixed = mixed == "ok" and "" or mixed .. " (with " .. previous.id .. ")"
		end
		previous = {id = id, path = path, new = new}
	end
	print(id, status, n, (tostring(err2 or err1 or ""):sub(1, 160):gsub("%s+", " ")), mixed)
	io.flush()
end
