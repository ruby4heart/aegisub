-- luajit split.lua FILE...
-- Splits every template into parts: a template row together with exactly the
-- code rows it needs. A part is only accepted if it generates the same lines by
-- itself as that row does within the complete template.
local R = dofile((arg[0]:match("^(.*/)") or "./") .. "runtime.lua")

local fixes = os.getenv("FXLIB_FIXES") and dofile(os.getenv("FXLIB_FIXES")) or {}

local function out_of(fx, key)
	local o = {}
	for _, l in ipairs(fx) do
		if l.from == key then o[#o + 1] = l.layer .. "," .. l.start_time .. "," .. l.end_time .. "," .. l.style .. "," .. l.text end
	end
	return o
end
local function same(a, b)
	if #a ~= #b then return false end
	for i = 1, #a do if a[i] ~= b[i] then return false end end
	return true
end
local function clean(x) return (tostring(x):gsub("[\r\n\t]+.*", ""):sub(1, 300)) end

for _, path in ipairs(arg) do
	local all = R.parse_ass(path)
	local base, rows = {}, {}
	local fix = fixes[path:match("([^/]*)%.ass$")]
	local seen = {}
	for i, code in ipairs(fix and fix.add or {}) do
		rows[i] = {class = "dialogue", section = "[Events]", comment = true, layer = 0, start_time = 0, end_time = 0, style = "Default",
			actor = "", margin_l = 0, margin_r = 0, margin_t = 0, margin_b = 0, effect = "code once all", text = code, extra = {}, kind = "code", n = i}
	end
	for _, r in ipairs(all) do
		local head = r.class == "dialogue" and r.effect:lower():match("^%s*(%a+)")
		if head == "template" or head == "code" then
			if fix and fix.replace and fix.replace[r.text] then r.text = fix.replace[r.text] end
			for _, sub in ipairs(fix and fix.sub or {}) do
				local a, b = r.text:find(sub[1], 1, true)
				if a then r.text = r.text:sub(1, a - 1) .. sub[2] .. r.text:sub(b + 1) end
			end
			for _, head in ipairs(fix and fix.hoist or {}) do
				if r.text:sub(1, #head) == head then r.effect = "code once all" end
			end
			-- Some templates have the same row twice
			local id = r.effect .. "\1" .. r.layer .. "\1" .. r.style .. "\1" .. r.text
			if not seen[id] then r.kind = head; rows[#rows + 1] = r; r.n = #rows end
			seen[id] = true
		elseif r.class ~= "dialogue" or r.effect ~= "fx" and r.text ~= "" then base[#base + 1] = r end
	end
	-- A few files come without a line to use the template on
	local has_line = false
	for _, r in ipairs(base) do has_line = has_line or r.class == "dialogue" end
	if not has_line then
		base[#base + 1] = {class = "dialogue", section = "[Events]", comment = false, layer = 0, start_time = 0, end_time = 5000, style = "Default",
			actor = "", margin_l = 0, margin_r = 0, margin_t = 0, margin_b = 0, effect = "", extra = {}, raw = "",
			text = "{\\k50}特{\\k50}效{\\k50}字{\\k50}幕{\\k300}Aegisub"}
	end
	local function build(set)
		local list = {}
		for _, r in ipairs(base) do list[#list + 1] = r end
		for _, r in ipairs(rows) do if set[r.n] then list[#list + 1] = R.mark(r) end end
		return list
	end
	local everything = {}
	for _, r in ipairs(rows) do everything[r.n] = true end
	local ok, err, fx, lg, trace = R.run(build(everything))
	-- Rows for lines with a certain word in the actor field never run on the
	-- sample line, so take the condition away
	local alive, changed = {}, false
	for _, l in ipairs(fx) do alive[l.from or ""] = true end
	for _, r in ipairs(rows) do
		if ok and r.kind == "template" and not alive[tostring(r.n)] then
			local effect, n = r.effect:gsub("%s+[fF][xX][gG][rR][oO][uU][pP]%s+(%S+)", function(name) r.trigger = name; return "" end)
			if n > 0 then r.effect, changed = effect, true end
		end
	end
	if changed then
		local ok2, err2, fx2, lg2, trace2 = R.run(build(everything))
		if ok2 then ok, err, fx, lg, trace = ok2, err2, fx2, lg2, trace2
		else
			-- One of them doesn't work after all: keep those that do
			local bad = {}
			for _, r in ipairs(rows) do
				if r.trigger then
					local set = {}
					for _, c in ipairs(rows) do if not c.trigger or c == r then set[c.n] = true end end
					if not R.run(build(set)) then bad[r] = true end
				end
			end
			for r in pairs(bad) do r.effect = r.effect .. " fxgroup " .. r.trigger; r.trigger = nil end
			ok, err, fx, lg, trace = R.run(build(everything))
		end
	end
	local res = {file = path, ok = ok, err = ok and "" or clean(err), fx = #fx, rows = {}, parts = {}}
	local karaoke
	for _, r in ipairs(base) do
		if r.class == "style" and not res.style then res.style = r.raw end
		if r.class == "dialogue" and not karaoke then karaoke = r; res.line = r.raw end
	end

	local writers, first_reader = {}, {}
	for _, r in ipairs(rows) do
		local t = trace[tostring(r.n)] or {r = {}, w = {}}
		r.reads, r.writes = t.r, t.w
		for k in pairs(t.w) do writers[k] = writers[k] or {}; table.insert(writers[k], r.n) end
		local rd, wr = {}, {}
		for k in pairs(t.r) do rd[#rd + 1] = k end
		for k in pairs(t.w) do wr[#wr + 1] = k end
		table.sort(rd); table.sort(wr)
		res.rows[r.n] = {kind = r.kind, effect = r.effect, layer = r.layer, actor = r.actor, style = r.style, text = r.text, trigger = r.trigger, reads = rd, writes = wr}
	end

	-- Everything a row reads has to be written by something, transitively
	local function closure(seed)
		local set, todo = {}, {seed}
		while #todo > 0 do
			local n = table.remove(todo)
			if not set[n] then
				set[n] = true
				for k in pairs(rows[n].reads) do for _, w in ipairs(writers[k] or {}) do if not set[w] then todo[#todo + 1] = w end end end
			end
		end
		return set
	end

	for _, r in ipairs(rows) do
		if r.kind == "template" then
			local want = out_of(fx, tostring(r.n))
			local part = {row = r.n, want = #want}
			local function try(set, how)
				local o, e, f = R.run(build(set))
				if o and same(out_of(f, tostring(r.n)), want) then
					part.status, part.uses = how, {}
					for i = 1, #rows do if set[i] and i ~= r.n then table.insert(part.uses, i) end end
					return true
				end
				part.err = o and "different output" or clean(e)
			end
			if ok then
				local set = closure(r.n)
				local done = try(set, "ok")
				if not done then
					-- Functions which were only ever run by code rows leave their
					-- effect behind in tables: add every code row
					local s2 = {}
					for k in pairs(set) do s2[k] = true end
					for _, c in ipairs(rows) do if c.kind == "code" then for k in pairs(closure(c.n)) do s2[k] = true end end end
					done = try(s2, "code")
					if not done then
						-- State left behind by other template rows: the ones which
						-- touch the same variables, then all which come before
						local s3 = {}
						for k in pairs(s2) do s3[k] = true end
						for _, c in ipairs(rows) do
							for k in pairs(c.reads) do if r.reads[k] and writers[k] then s3[c.n] = true end end
						end
						done = try(s3, "rows")
						if not done then
							for i = 1, #rows do s3[i] = true end
							done = try(s3, "all")
						end
					end
				end
				if done and part.status ~= "ok" then
					-- Take out again whatever turns out not to matter
					local keep = {[r.n] = true}
					for _, u in ipairs(part.uses) do keep[u] = true end
					local how = part.status
					for i = #rows, 1, -1 do
						if keep[i] and i ~= r.n then keep[i] = nil; if not try(keep, how) then keep[i] = true end end
					end
					try(keep, how)
				end
				if not done then part.status = "fail" end
			else
				local o, e, f = R.run(build(closure(r.n)))
				part.status, part.err, part.want = "broken", o and "" or clean(e), #f
			end
			if part.status ~= "fail" then part.err = part.status == "broken" and part.err or nil end
			local s, e, neg = nil, nil, 0
			for _, l in ipairs(fx) do
				if l.from == tostring(r.n) then
					if l.end_time <= l.start_time then neg = neg + 1 end
					s = math.min(s or 1e9, l.start_time); e = math.max(e or 0, l.end_time)
				end
			end
			part.first, part.last, part.neg = s, e, neg
			res.parts[#res.parts + 1] = part
		end
	end
	io.write(R.json(res), "\n")
	io.flush()
end
