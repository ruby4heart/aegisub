-- Copyright (c) 2027, Aegisub FX contributors
--
-- Permission to use, copy, modify, and distribute this software for any
-- purpose with or without fee is hereby granted, provided that the above
-- copyright notice and this permission notice appear in all copies.
--
-- THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
-- WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
-- MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
-- ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
-- WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
-- ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
-- OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.

-- Players move lines apart which are shown at the same time, for example the
-- two languages of bilingual subtitles. Karaoke templates can't know about
-- that: they calculate positions from the margins, and every line with the
-- same margins ends up at the same place. They don't know about \pos, \an and
-- \N either.
--
-- Players also break lines which are wider than the picture, while templates
-- let them run out of it.
--
-- This finds out where the lines are shown, and writes it into their margins.
-- Margins are what templates use, so everything stays in its place afterwards,
-- in every version of Aegisub and in every player. Works in any Aegisub with
-- Automation 4, and the effect studio uses it as well.

local tr = aegisub.gettext

script_name = tr"Keep positions for karaoke templates"
script_description = tr"Write the positions of lines which are shown at the same time into their margins, so that karaoke templates don't put them on top of each other"
script_author = "Aegisub FX contributors"
script_version = "1.0"

local function copy(t)
	local r = {}
	for k, v in pairs(t) do r[k] = v end
	return r
end

local function round(x) return math.floor(x + .5) end

-- What tags can change and styles can have as well
local looks = {"fontname", "fontsize", "bold", "italic", "underline", "strikeout", "scale_x", "scale_y", "spacing",
	"color1", "color2", "color3", "color4", "outline", "shadow"}

local function same_look(a, b)
	for _, key in ipairs(looks) do
		if a[key] ~= b[key] then return false end
	end
	return true
end

-- Put the digits of a tag into a style colour, which is &HAABBGGRR
local function set_colour(style, n, digits, is_alpha)
	local key = "color" .. n
	local old = ("00000000" .. (style[key]:match("&?[hH](%x+)") or "")):sub(-8)
	local new = is_alpha and ("00" .. digits):sub(-2) .. old:sub(3) or old:sub(1, 2) .. ("000000" .. digits):sub(-6)
	if new:upper() ~= old:upper() then style[key] = "&H" .. new:upper() .. "&" end
end

-- Apply the tags of an override block to the state of a line
local function apply_tags(state, block, base, styles)
	local style = state.style
	-- Animations start with the look in front of them
	block = block:gsub("\\t%s*%b()", "")
	for name, args in block:gmatch("\\(%a+)%s*(%b())") do
		if (name == "pos" or name == "move") and not state.x then
			local x, y = args:match("^%(%s*(%-?[%d.]+)%s*,%s*(%-?[%d.]+)")
			state.x, state.y = tonumber(x), tonumber(y)
		end
	end
	for tag in block:gsub("%b()", ""):gmatch("\\([^\\{}]+)") do
		tag = tag:gsub("%s+$", "")
		local name, sign, value = tag:match("^(%d?%a+)([+-]?)([%d.]*)$")
		value = tonumber(value)
		local number = value and sign == "-" and -value or value
		local on = value == 1 or (value or 0) >= 550
		local n, alpha, digits = tag:match("^([1-4]?)(%a+)&[hH](%x+)&?$")
		if digits then
			if alpha == "c" then set_colour(style, n == "" and 1 or n, digits)
			elseif alpha == "a" and n ~= "" then set_colour(style, n, digits, true)
			elseif alpha == "alpha" and n == "" then
				for i = 1, 4 do set_colour(style, i, digits, true) end
			end
		elseif tag:sub(1, 2) == "fn" and #tag > 2 then style.fontname = tag:sub(3)
		elseif tag:sub(1, 1) == "r" and not tag:match("^rnd") then
			state.style = copy(styles[tag:sub(2)] or base)
			style = state.style
		elseif name == "an" and value and not state.align then state.align = value
		elseif name == "a" and value and not state.align then
			state.align = value % 4 + (value >= 9 and 3 or value >= 5 and 6 or 0)
		elseif name == "fs" and value and value > 0 then
			style.fontsize = sign == "" and value or style.fontsize * (1 + number / 10)
		elseif name == "fscx" and value then style.scale_x = value
		elseif name == "fscy" and value then style.scale_y = value
		elseif name == "fsp" and value then style.spacing = number
		elseif name == "bord" and value then style.outline = value
		elseif name == "shad" and value then style.shadow = value
		elseif name == "b" and value then style.bold = on
		elseif name == "i" and value then style.italic = on
		elseif name == "u" and value then style.underline = on
		elseif name == "s" and value then style.strikeout = on
		elseif name == "p" and value and value > 0 then state.drawing = true
		elseif name == "q" and value then state.no_wrap = value == 2
		end
	end
end

-- Split a line at \N and find out how every row looks
local function read_rows(line, base, styles)
	local state = {style = copy(base)}
	local rows, row = {}, nil
	local time, syllable = 0, nil -- karaoke up to now, and its last syllable
	local function start_row()
		row = {text = "", visible = "", before = time, syllable = syllable}
		rows[#rows + 1] = row
	end
	start_row()
	local text, at = line.text, 1
	while at <= #text do
		local block = text:sub(at):match("^%b{}")
		if block then
			apply_tags(state, block, base, styles)
			for tag, length in block:gmatch("\\([kK][fo]?)%s*(%d+)") do
				if row.visible == "" and not row.has_karaoke then row.before = time end
				time = time + length
				syllable = {tag = tag, length = tonumber(length)}
				row.has_karaoke = true
			end
			row.text = row.text .. block
			at = at + #block
		elseif text:sub(at, at + 1) == "\\N" then
			start_row()
			at = at + 2
		else
			if not row.style then
				row.style = copy(state.style)
				row.middle_of_syllable = not row.has_karaoke
			end
			local piece = text:sub(at):match("^\\[nh]") or text:sub(at):match("^[^{\\]+") or text:sub(at, at)
			row.visible = row.visible .. (#piece == 2 and piece:match("^\\[nh]") and " " or piece)
			row.text = row.text .. piece
			at = at + #piece
		end
	end
	for _, r in ipairs(rows) do r.style = r.style or copy(state.style) end
	state.rows = rows
	return state
end

-- Can a row start with this character, and can it end with the one before?
local wide_start = "[\227-\233\234-\237\239\240]" -- first bytes of Chinese, Japanese and Korean characters
local never_first = {}
for c in ("，。、！？；：）」』】》〉”’…—～·ー々ぁぃぅぇぉっゃゅょァィゥェォッャュョ,.!?;:)"):gmatch("[%z\1-\127\194-\244][\128-\191]*") do never_first[c] = true end
local never_last = {}
for c in ("（「『【《〈“‘("):gmatch("[%z\1-\127\194-\244][\128-\191]*") do never_last[c] = true end

-- Break one row of a line in two where it is best, or return nil if that's not
-- possible. wanted is the width which the first one should have.
local function break_row(text, number, wanted, available, width_of)
	local places = {}
	local row, visible, last, at = 1, "", nil, 1
	-- The karaoke tag in front of a character belongs to it
	local function before_tags(from)
		while true do
			local rest = text:sub(1, from - 1):match("^(.*){[^{}]*}$")
			if not rest then return from end
			from = #rest + 1
		end
	end
	while at <= #text do
		local block = text:sub(at):match("^%b{}")
		if block then
			at = at + #block
		elseif text:sub(at, at + 1) == "\\N" then
			row, at = row + 1, at + 2
		else
			local piece = text:sub(at):match("^\\[nh]") or text:sub(at):match("^[%z\1-\127\194-\244][\128-\191]*") or text:sub(at, at)
			if row == number then
				if piece == " " or piece == "\\n" then
					local blanks = text:sub(at + #piece):match("^ *")
					if visible:find("%S") then
						places[#places + 1] = {cut = before_tags(at), from = at, to = at + #piece + #blanks, before = visible}
					end
				elseif last and not never_first[piece] and not never_last[last] and (piece:find("^" .. wide_start) or last:find("^" .. wide_start)) then
					places[#places + 1] = {cut = before_tags(at), from = at, to = at, before = visible,
						cost = never_first[last] and -available / 5 or available / 8}
				end
				last = piece ~= " " and piece or nil
				visible = visible .. (#piece == 2 and piece:sub(1, 1) == "\\" and " " or piece)
			end
			at = at + #piece
		end
	end

	local best, distance
	for _, place in ipairs(places) do
		local width = width_of(place.before)
		-- Between words is better than between characters, and after a comma is best
		local d = math.abs(width - wanted) + (place.cost or 0)
		if width <= available and visible:sub(#place.before + 1):find("%S") and (not best or d < distance) then
			best, distance = place, d
		end
	end
	return best and text:sub(1, best.cut - 1) .. "\\N" .. text:sub(best.cut, best.from - 1) .. text:sub(best.to)
end

-- The text of one of several rows as a line of its own
local function row_text(rows, n)
	local row = rows[n]
	local text = row.text:gsub("%b{}", function(block)
		block = block:gsub("\\pos%s*%b()", ""):gsub("\\move%s*%b()", ""):gsub("\\an?%d+", "")
		return block == "{}" and "" or block
	end)
	if n > 1 then
		local fade = rows[1].text:match("\\fade?%s*%b()")
		if fade and not text:find("\\fad", 1, true) then text = "{" .. fade .. "}" .. text end
	end
	-- Its karaoke goes on where the row above has ended
	if row.has_karaoke and row.before > 0 then
		if row.middle_of_syllable and row.syllable then
			text = ("{\\%s%d}"):format(row.syllable.tag, row.syllable.length) .. text
			row.before = row.before - row.syllable.length
		end
		if row.before > 0 then text = ("{\\k%d}"):format(row.before) .. text end
	end
	return text
end

-- Lines which follow each other often overlap for a moment, and they
-- shouldn't jump up because of that
local function same_time(a, b)
	local overlap = math.min(a.end_time, b.end_time) - math.max(a.start_time, b.start_time)
	return overlap > math.min(500, math.min(a.end_time - a.start_time, b.end_time - b.start_time) / 2)
end

-- Find out where lines are shown.
--
-- lines:  array of dialogue lines. Their field role is "effect" for those
--         which are going to have an effect, "fixed" for those which have one
--         already, and "plain" for all others.
-- styles: styles by name, and the first one as styles[1]
-- no_wrap: true if the file says that lines aren't broken (WrapStyle 2)
--
-- Returns an array with what has to be changed:
--   line              index in lines
--   part, parts       which row of the line this is, and how many it has
--   margin_l, margin_r, margin_v
--   text              the text of the row
--   style             name of the style
--   look              style with the changes from the tags of the line, or nil if
--                     the style fits as it is
function arrange_lines(lines, styles, width, height, no_wrap)
	local function margins(line, style)
		local function get(name) return line[name] and line[name] > 0 and line[name] or style[name] end
		return get("margin_l"), get("margin_r"), get("margin_t")
	end
	local function measure(style, text)
		local w, h = aegisub.text_extents(style, text == "" and "A" or text)
		return text == "" and 0 or w, h
	end

	local effects = {}
	for _, line in ipairs(lines) do
		if line.role == "effect" then effects[#effects + 1] = line end
	end

	local boxes, moving = {}, {}
	for i, line in ipairs(lines) do
		local wanted = line.role == "effect"
		for _, other in ipairs(wanted and {} or effects) do
			if same_time(line, other) then wanted = true; break end
		end
		if wanted then
			local base = styles[line.style] or styles[1]
			local box = {index = i, line = line, role = line.role, base = base}
			box.l, box.r, box.v = margins(line, base)
			if line.role == "fixed" then
				-- Templates only know the style
				box.rows = {{style = base, visible = line.text:gsub("%b{}", "")}}
				box.align = base.align
			else
				local state = read_rows(line, base, styles)
				local available = width - box.l - box.r
				if box.role == "effect" and not state.drawing and not (state.no_wrap or state.no_wrap == nil and no_wrap) and available > 0 then
					local n = 1
					while state.rows[n] and #state.rows < 20 do
						local row = state.rows[n]
						local function width_of(text) return (measure(row.style, text)) end
						local w = width_of(row.visible)
						local text = w > available and break_row(box.text or line.text, n, w / math.ceil(w / available), available, width_of)
						if text then
							box.text = text
							state = read_rows(setmetatable({text = text}, {__index = line}), base, styles)
						end
						n = n + 1
					end
				end
				box.rows, box.x, box.y, box.drawing = state.rows, state.x, state.y, state.drawing
				box.align = state.align and state.align >= 1 and state.align <= 9 and state.align or base.align
			end

			box.width, box.height, box.border = 0, 0, 0
			for n, row in ipairs(box.rows) do
				row.width, row.height = measure(row.style, row.visible)
				if row.visible == "" then row.height = row.height / 2 end
				box.border = math.max(box.border, row.style.outline)
				box.width = math.max(box.width, row.width)
				-- Templates don't wrap lines, players do
				local available = width - box.l - box.r
				if box.role == "plain" and not box.x and row.width > available and available > 0 and row.visible:find("%S +%S") then
					row.height = row.height * math.ceil(row.width / available)
					box.width = available
				end
				row.offset = box.height + (n > 1 and box.role == "effect" and row.style.outline + box.rows[n - 1].style.outline or 0)
				box.height = row.offset + row.height
			end

			local column, band = (box.align - 1) % 3, math.floor((box.align - 1) / 3)
			local x = box.x or (column == 0 and box.l or column == 2 and width - box.r or (box.l + width - box.r) / 2)
			local y = box.y or (band == 0 and height - box.v or band == 2 and box.v or height / 2)
			box.column, box.band = column, band
			box.anchor = x
			box.left = x - box.width * column / 2
			box.top = y - box.height * (2 - band) / 2
			box.home = box.top

			if not box.drawing then
				if box.role == "fixed" then boxes[#boxes + 1] = box else moving[#moving + 1] = box end
			end
		end
	end

	-- The same as what players do: whoever comes first stays, the next one is
	-- moved until it doesn't touch any other. Lines with \pos neither move nor
	-- are they in the way.
	--
	-- Players don't break Chinese lines though, so there the one which is
	-- nearer to the edge stays. The translation would jump over its line otherwise.
	local broken = {}
	for _, box in ipairs(moving) do
		if box.text then broken[box.line.start_time] = true end
	end
	table.sort(moving, function(a, b)
		if a.line.start_time ~= b.line.start_time then return a.line.start_time < b.line.start_time end
		if broken[a.line.start_time] and a.v ~= b.v then return a.v < b.v end
		return a.index < b.index
	end)
	for _, box in ipairs(moving) do
		if not box.x then
			for _ = 1, #boxes + 1 do
				local hit
				for _, other in ipairs(boxes) do
					local gap = box.border + other.border
					if not other.x and other.line.layer == box.line.layer and same_time(box.line, other.line)
						and box.left < other.left + other.width and other.left < box.left + box.width
						and box.top < other.top + other.height + gap - .01 and other.top < box.top + box.height + gap - .01 then
						hit = other
						box.top = box.band == 0 and other.top - gap - box.height or other.top + other.height + gap
						if other.role ~= "plain" then box.pushed = true end
						break
					end
				end
				if not hit then break end
			end
		end
		boxes[#boxes + 1] = box
	end

	local changes = {}
	for _, box in ipairs(moving) do
		local moved = math.abs(box.top - box.home) >= .5
		local l, r, v = box.line.margin_l or 0, box.line.margin_r or 0, box.line.margin_t or 0

		if box.role == "plain" then
			-- The player doesn't move it anymore when the other one has an effect
			if moved and box.pushed and box.band ~= 1 then
				v = box.band == 0 and height - box.top - box.height or box.top
				changes[#changes + 1] = {line = box.index, part = 1, parts = 1, margin_l = l, margin_r = r,
					margin_v = math.max(1, round(v)), text = box.line.text, style = box.line.style}
			end
		else
			local filled = {}
			for n, row in ipairs(box.rows) do
				if row.visible:find("%S") then filled[#filled + 1] = n end
			end
			local split = #box.rows > 1 and #filled > 0
			if #filled == 0 then filled = {1} end
			for part, n in ipairs(filled) do
				local row = box.rows[n]
				-- \r can switch to another style
				local style = styles[row.style.name] or box.base
				local look = copy(row.style)
				look.align = box.align
				local change = {line = box.index, part = part, parts = #filled, margin_l = l, margin_r = r, margin_v = v,
					text = split and row_text(box.rows, n) or box.line.text,
					style = style == box.base and box.line.style or style.name}

				if box.x then
					-- Margins of 0 stand for those of the style, so avoid them
					if box.column == 1 then
						local offset = round(2 * box.anchor - width)
						change.margin_l, change.margin_r = math.max(0, offset) + 1, math.max(0, -offset) + 1
					elseif box.column == 0 then change.margin_l = math.max(1, round(box.anchor))
					else change.margin_r = math.max(1, round(width - box.anchor)) end
				elseif style ~= box.base then
					change.margin_l, change.margin_r = math.max(1, box.l), math.max(1, box.r)
				end
				if box.x or moved or split or style ~= box.base then
					local top = box.top + row.offset
					-- There is no margin for the middle, so count from the bottom
					if box.band == 1 then look.align = box.align - 3 end
					change.margin_v = math.max(1, round(box.band == 2 and top or height - top - row.height))
				end
				if look.align ~= style.align or not same_look(look, style) then change.look = look end

				if change.look or split or change.style ~= box.line.style or change.margin_l ~= l or change.margin_r ~= r or change.margin_v ~= v then
					changes[#changes + 1] = change
				end
			end
		end
	end
	table.sort(changes, function(a, b)
		if a.line ~= b.line then return a.line < b.line end
		return a.part < b.part
	end)
	return changes
end

-- ---------------------------------------------------------------------------

local function first_word(effect) return (effect:match("^%s*(%S*)") or ""):lower() end

local function is_usable(line)
	if line.class ~= "dialogue" or line.effect == "fx" then return false end
	return not line.comment or first_word(line.effect) == "karaoke"
end

local function keep_positions(subs, selection)
	local width, height = subs.script_resolution()
	local selected = {}
	for _, i in ipairs(selection) do selected[i] = true end

	local lines, numbers, styles, last_style, no_wrap = {}, {}, {}, 0, false
	for i = 1, #subs do
		local line = subs[i]
		if line.class == "style" then
			styles[line.name] = line
			styles[1] = styles[1] or line
			last_style = i
		elseif line.class == "info" and line.key == "WrapStyle" then
			no_wrap = tonumber(line.value) == 2
		elseif is_usable(line) then
			line.role = selected[i] and "effect" or line.comment and "fixed" or "plain"
			lines[#lines + 1] = line
			numbers[#numbers + 1] = i
		end
	end
	if not styles[1] then return end

	local changes = arrange_lines(lines, styles, width, height, no_wrap)
	if #changes == 0 then
		aegisub.log(tr"All of these lines already are where karaoke templates put them.")
		return
	end

	-- Rows with a look of their own need a style, and the templates of the old one
	local new_styles, by_look = {}, {}
	for _, change in ipairs(changes) do
		if change.look then
			local key = {change.style, change.look.align}
			for _, name in ipairs(looks) do key[#key + 1] = tostring(change.look[name]) end
			key = table.concat(key, "\1")
			if not by_look[key] then
				local style, n = copy(styles[change.style] or styles[1]), 2
				for _, name in ipairs(looks) do style[name] = change.look[name] end
				style.align = change.look.align
				while styles[change.style .. " " .. n] do n = n + 1 end
				style.name = change.style .. " " .. n
				styles[style.name] = style
				new_styles[#new_styles + 1] = {style = style, from = change.style}
				by_look[key] = style.name
			end
			change.style = by_look[key]
		end
	end

	-- From the end to the start, so that the numbers stay right
	for c = #changes, 1, -1 do
		local change = changes[c]
		local i = numbers[change.line]
		local line = subs[i]
		line.margin_l, line.margin_r = change.margin_l, change.margin_r
		line.margin_t, line.margin_b = change.margin_v, change.margin_v
		line.text, line.style = change.text, change.style
		if change.part > 1 then subs.insert(i + 1, line) else subs[i] = line end
	end
	for _, new in ipairs(new_styles) do
		for i = #subs, 1, -1 do
			local line = subs[i]
			local word = line.class == "dialogue" and line.comment and line.style == new.from and first_word(line.effect)
			if (word == "template" or word == "code") and not line.effect:lower():find("once") and not line.effect:lower():find("%f[%w]all%f[%W]") then
				line.style = new.style.name
				subs.insert(i + 1, line)
			end
		end
	end
	for n = #new_styles, 1, -1 do subs.insert(last_style + 1, new_styles[n].style) end
	aegisub.set_undo_point(script_name)
end

aegisub.register_macro(script_name, script_description, keep_positions, function(subs, selection)
	for _, i in ipairs(selection) do
		if is_usable(subs[i]) then return true end
	end
	return false
end)
