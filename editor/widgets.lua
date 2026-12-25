-- The in-game editor's widgets: buttons, lists and text fields, drawn with yfm.ui (or the tests' stand-in for it).
--
-- Immediate mode: a screen calls them in its draw, every time, and each call is also what makes the widget answer
-- until the next draw. `event` matches an event against the last draw and says what it did:
--     {id = , kind = "press"}                        a button
--     {id = , kind = "row", row = , keys = true|nil} a list's row, pressed (or Enter on it), or (keys) moved to with
--                                                    the keyboard
--                                                    a field's "done" that came first is in the action's `before`
--     {id = , kind = "change", text = }              a field's text after an edit
--     {id = , kind = "done", text = , enter = true|nil} Enter in a field, or the focus left it
local W = {}
W.__index = W

W.colors = {
    panel = 0x23272e, button = 0x383d48, hover = 0x464c59, accent = 0x356dd0, text = 0xffffff, muted = 0x9aa3b2,
    selected = 0x2a3f60, field = 0x101216, bar = 0x5d6b82, disabled = 0x2b2f37,
    background = 0x181b20, -- editor_window.c's
}
local colors = W.colors

-- The height of a button, a field or a list's row.
local function row_height(ui) return math.max(28 * ui.unit, ui.touch) end

function W.new(ui)
    return setmetatable({
        ui = ui,
        row = row_height(ui),
        widgets = {},                           -- what the last draw put on the screen, in order
        states = {},                            -- a list's scroll, a field's caret, by id
        waiting = {},                           -- keys and text for a field not drawn yet, in order
    }, W)
end

function W:begin()
    self.row = row_height(self.ui) -- the window may have another size now
    self.widgets = {}
end

-- What is no longer on the screen forgets its scroll and its focus.
function W:finish()
    local drawn = {}
    for _, g in ipairs(self.widgets) do drawn[g.id] = true end
    for id in pairs(self.states) do
        if not drawn[id] then self.states[id] = nil end
    end
    if self.focus_id and not drawn[self.focus_id] then self.focus_id, self.select = nil, nil end
    if self.keys_list and not drawn[self.keys_list] then self.keys_list = nil end
end

local function state_of(self, id)
    self.states[id] = self.states[id] or {}
    return self.states[id]
end

local function put(self, g)
    self.widgets[#self.widgets + 1] = g
    return g
end

local function inside(g, x, y)
    return x >= g.x and x < g.x + g.w and y >= g.y and y < g.y + g.h
end

local function at(self, x, y)
    for i = #self.widgets, 1, -1 do
        local g = self.widgets[i]
        if not g.shut and inside(g, x, y) then return g end
    end
end

local function named(self, id)
    for _, g in ipairs(self.widgets) do
        if g.id == id then return g end
    end
end

function W:drawn(id) return named(self, id) end

-- What was drawn so far does not answer, under a question drawn after it.
function W:shut()
    for _, g in ipairs(self.widgets) do g.shut = true end
end

-- The text cut to `width` with "...", never inside a UTF-8 character.
local function fit(ui, text, width)
    if ui.text_width(text) <= width then return text end
    while text ~= "" and ui.text_width(text .. "...") > width do
        text = text:sub(1, (utf8.offset(text, -1) or 1) - 1)
    end
    return text .. "..."
end

function W:label(x, y, width, text, color)
    self.ui.text(x, y + self.row // 2, fit(self.ui, text, width), color or colors.text)
end

-- options: accent = the one that matters, disabled.
function W:button(id, x, y, width, text, options)
    local ui, pad = self.ui, 8 * self.ui.unit
    local off = options and options.disabled
    local back = off and colors.disabled or options and options.accent and colors.accent or colors.button
    if self.hover == id and back == colors.button then back = colors.hover end
    ui.fill(x, y, width, self.row, back)
    text = fit(ui, text, width - 2 * pad)
    ui.text(x + (width - ui.text_width(text)) // 2, y + self.row // 2, text, off and colors.bar or colors.text)
    put(self, {kind = "button", id = id, x = x, y = y, w = width, h = self.row, off = off})
end

-- --- lists ----------------------------------------------------------------

local function scroll_to(state, g, scroll)
    state.scroll = math.max(0, math.min(scroll, g.most))
end

-- A list's bar: the thumb's top and height.
local function thumb(g, scroll)
    local h = math.max(g.bar, g.h * g.h // (g.count * g.row))
    return g.y + (g.most > 0 and (g.h - h) * scroll // g.most or 0), h
end

-- `count` rows, of which row_text(i) -> text[, right] is asked only for those in sight; `selected` is lit.
function W:list(id, x, y, width, height, count, row_text, selected)
    local ui, pad, state = self.ui, 8 * self.ui.unit, state_of(self, id)
    local g = put(self, {kind = "list", id = id, x = x, y = y, w = width, h = math.max(height, 0), count = count,
                         row = self.row, selected = selected, bar = math.max(10 * ui.unit, ui.touch // 3)})
    g.most = math.max(0, count * g.row - g.h)
    if state.show then -- scroll_to: that row in the middle
        scroll_to(state, g, (state.show - 1) * g.row - (g.h - g.row) // 2)
        state.show = nil
    end
    scroll_to(state, g, state.scroll or 0)
    ui.fill(x, y, width, height, colors.panel)
    ui.clip(x, y, width, height)
    local room = width - (g.most > 0 and g.bar or 0)
    for i = state.scroll // g.row + 1, math.min(count, (state.scroll + g.h - 1) // g.row + 1) do
        local top = y + (i - 1) * g.row - state.scroll
        local text, right = row_text(i)
        if i == selected then ui.fill(x, top, room, g.row, colors.selected) end
        if right then -- a long one is cut too: the row's own text keeps up to two fifths of the row
            right = fit(ui, right, room - 3 * pad - math.min(ui.text_width(text), (room - 2 * pad) * 2 // 5))
        end
        local used = right and ui.text_width(right) + pad or 0
        ui.text(x + pad, top + g.row // 2, fit(ui, text, room - 2 * pad - used), colors.text)
        if right then ui.text(x + room - used, top + g.row // 2, right, colors.muted) end
    end
    if g.most > 0 then
        local top, h = thumb(g, state.scroll)
        ui.fill(x + width - g.bar + 2 * ui.unit, top, g.bar - 4 * ui.unit, h, colors.bar)
    end
    ui.clip()
end

-- The keys move in that list, until another is pressed.
function W:keys_to(id) self.keys_list = id end

-- The list shows that row at its next draw.
function W:scroll_to(id, row) state_of(self, id).show = row end

local function on_bar(g, x) return g.kind == "list" and g.most > 0 and x >= g.x + g.w - g.bar end

local STEPS = {up = -1, down = 1, home = -math.huge, ["end"] = math.huge}

local function list_key(self, g, key)
    if key == "enter" and g.selected then return {id = g.id, kind = "row", row = g.selected}, true end
    local page = math.max(1, g.h // g.row - 1)
    local step = STEPS[key] or key == "page_up" and -page or key == "page_down" and page
    if not step or g.count == 0 then return nil, false end
    local state = state_of(self, g.id)
    local row = math.max(1, math.min(g.count, (g.selected or 0) + step))
    row = math.tointeger(row)
    if (row - 1) * g.row < state.scroll then scroll_to(state, g, (row - 1) * g.row) end
    if row * g.row > state.scroll + g.h then scroll_to(state, g, row * g.row - g.h) end
    if row == g.selected then return nil, true end
    return {id = g.id, kind = "row", row = row, keys = true}, true
end

-- --- fields ---------------------------------------------------------------

-- Byte offsets of a caret, which stands before a character or at the end (#text + 1).
local function before(text, caret) return caret > 1 and utf8.offset(text, -1, caret) or 1 end
local function after(text, caret) return caret <= #text and utf8.offset(text, 2, caret) or #text + 1 end

-- options: digits = only 0-9 are taken, and the focus selects the whole number, for the typing to replace it;
--  signed = a minus too, max = characters, placeholder = shown while it is empty,
--  keeps = the focus stays here while the keys move in a list (a search of that list).
function W:field(id, x, y, width, text, options)
    local ui, pad, state = self.ui, 8 * self.ui.unit, state_of(self, id)
    if state.text ~= text then -- the screen's value, not what was typed here
        state.text, state.caret, state.all = text, #text + 1, nil
    end
    if self.select and self.focus_id == id then -- a focus given by W:focus: a number selected whole
        state.all = options and (options.digits or options.select) and text ~= "" or nil
        self.select = nil
    end
    local focused = self.focus_id == id
    local caret = ui.text_width(text:sub(1, state.caret - 1))
    local room = width - 2 * pad
    -- A long text slides so that the caret stays in sight.
    state.slide = focused and math.max(0, math.min(state.slide or 0, caret), caret - room) or 0
    ui.fill(x, y, width, self.row, focused and colors.accent or colors.button)
    ui.fill(x + ui.unit, y + ui.unit, width - 2 * ui.unit, self.row - 2 * ui.unit, colors.field)
    ui.clip(x + pad // 2, y, width - pad, self.row)
    if focused and state.all then
        ui.fill(x + pad - state.slide, y + self.row // 2 - 9 * ui.unit, ui.text_width(text), 18 * ui.unit, colors.accent)
    end
    if text == "" and options and options.placeholder then
        ui.text(x + pad, y + self.row // 2, options.placeholder, colors.muted)
    else
        ui.text(x + pad - state.slide, y + self.row // 2, text, colors.text)
    end
    if focused and not state.all then
        ui.fill(x + pad - state.slide + caret, y + self.row // 2 - 9 * ui.unit, ui.unit, 18 * ui.unit, colors.text)
    end
    ui.clip()
    put(self, {kind = "field", id = id, x = x, y = y, w = width, h = self.row, options = options or {}, pad = pad})
end

-- A field of several lines, `height` tall: `lines(text)` gives them ({first = , last = }, bytes of the text, every place in
-- one). Enter, or a break in what is pasted, breaks a line there; Escape or a press elsewhere finishes it.
local LINE = 20 -- a line's height, in ui units
function W:area(id, x, y, width, height, text, lines)
    local ui, pad, state = self.ui, 8 * self.ui.unit, state_of(self, id)
    if state.text ~= text then state.text, state.caret = text, math.min(state.caret or #text + 1, #text + 1) end
    local rows, tall, focused = lines(text), LINE * ui.unit, self.focus_id == id
    local g = put(self, {kind = "field", id = id, x = x, y = y, w = width, h = height, options = {}, pad = pad,
                         rows = rows, tall = tall})
    local at = W.row_of(rows, state.caret)
    local room = math.max(1, (height - pad) // tall) -- the caret's line stays in sight
    state.top = math.max(1, math.min(state.top or 1, #rows - room + 1))
    if focused then state.top = math.max(math.min(state.top, at), at - room + 1) end
    g.top = state.top
    ui.fill(x, y, width, height, focused and colors.accent or colors.button)
    ui.fill(x + ui.unit, y + ui.unit, width - 2 * ui.unit, height - 2 * ui.unit, colors.field)
    ui.clip(x + pad // 2, y + pad // 2, width - pad, height - pad)
    for i = state.top, math.min(#rows, state.top + room - 1) do
        local middle = y + pad // 2 + (i - state.top) * tall + tall // 2
        ui.text(x + pad, middle, text:sub(rows[i].first, rows[i].last), colors.text)
        if focused and i == at then
            ui.fill(x + pad + ui.text_width(text:sub(rows[i].first, state.caret - 1)), middle - 9 * ui.unit, ui.unit,
                    18 * ui.unit, colors.text)
        end
    end
    ui.clip()
end

-- Whether a field of several lines has the focus, as last drawn.
function W:writing()
    local g = self.focus_id and self:drawn(self.focus_id)
    return g ~= nil and g.rows ~= nil
end

-- The line a place of the text is in: the last that begins at it or before.
function W.row_of(rows, caret)
    local at = 1
    for i, row in ipairs(rows) do if row.first <= caret then at = i end end
    return at
end

function W:focused() return self.focus_id end

-- Whether a field has the focus with a finger's keyboard up: a picker's search then takes the window (main.lua).
function W:typing(id) return self.ui.touch > 0 and self.focus_id == id end

-- The field with the focus, as its place among those drawn (0: none): one field is told from another by it.
function W:field_number()
    if not self.focus_id then return 0 end
    for i, g in ipairs(self.widgets) do if g.id == self.focus_id and g.kind == "field" then return i end end
    return 0
end

-- Gives a field the focus (nil: none has it). The one that had it is done: its action.
-- A field not drawn yet (the next frame's) takes it then; `select` selects its number whole, as a press does.
function W:focus(id, select)
    local old = self.focus_id
    self.focus_id, self.select = id, select
    if old and old ~= id and self.states[old] then
        return {id = old, kind = "done", text = self.states[old].text}
    end
end

-- The focus moved here by a press or Tab: a number (or a field that asks for it, `select`) is selected whole.
local function enter(self, g)
    self.focus_id, self.select = g.id, nil
    state_of(self, g.id).all = (g.options.digits or g.options.select) and state_of(self, g.id).text ~= "" or nil
end

-- The caret goes to the character nearest to x.
local function caret_at(self, g, x, row)
    local state, best = state_of(self, g.id), nil
    x = x - g.x - g.pad + (state.slide or 0)
    local first, last = 1, #state.text
    if row then first, last = g.rows[row].first, g.rows[row].last end
    -- A line broken at a space ends before it: the place after it is the next line's.
    if row and g.rows[row + 1] and g.rows[row + 1].first == last + 1 then last = last - 1 end
    local caret = first
    state.caret = first
    while true do
        local away = math.abs(self.ui.text_width(state.text:sub(first, caret - 1)) - x)
        if best and away >= best then return end
        best, state.caret = away, caret
        if caret > last then return end
        caret = after(state.text, caret)
    end
end

local function edit(self, g, from, to, new)
    local state = state_of(self, g.id)
    if state.all then from, to, state.all = 1, #state.text + 1, nil end
    state.text = state.text:sub(1, from - 1) .. new .. state.text:sub(to)
    state.caret = from + #new
    return {id = g.id, kind = "change", text = state.text}, true
end

local function field_key(self, g, key)
    local state = state_of(self, g.id)
    local text, caret = state.text, state.caret
    if state.all and (key == "backspace" or key == "delete") then return edit(self, g, 1, 1, "") end
    if key == "left" or key == "right" or key == "home" or key == "end" then state.all = nil end
    if g.rows then
        local at = W.row_of(g.rows, caret)
        local row = g.rows[at]
        if key == "enter" then return edit(self, g, caret, caret, "\n") end
        if key == "up" or key == "down" then
            local to = at + (key == "up" and -1 or 1)
            if g.rows[to] then caret_at(self, g, g.x + g.pad + self.ui.text_width(text:sub(row.first, caret - 1)), to) end
            return nil, true
        elseif key == "home" then state.caret = row.first return nil, true
        elseif key == "end" then caret_at(self, g, g.x + g.w * 4, at) return nil, true end
    end
    if key == "left" then state.caret = before(text, caret)
    elseif key == "right" then state.caret = after(text, caret)
    elseif key == "home" then state.caret = 1
    elseif key == "end" then state.caret = #text + 1
    elseif key == "backspace" then
        if caret > 1 then return edit(self, g, before(text, caret), caret, "") end
    elseif key == "delete" then
        if caret <= #text then return edit(self, g, caret, after(text, caret), "") end
    elseif key == "enter" then
        self.focus_id = nil
        return {id = g.id, kind = "done", text = text, enter = true}, true
    elseif key == "tab" then
        local first, seen, next_id
        for _, other in ipairs(self.widgets) do
            if other.kind == "field" then
                first = first or other.id
                if seen then next_id = next_id or other.id end
                seen = seen or other.id == g.id
            end
        end
        next_id = next_id or first
        local action = self:focus(next_id)
        if next_id ~= g.id then enter(self, named(self, next_id)) end
        return action, true
    else return nil, false end
    return nil, true
end

local function type_text(self, g, new)
    local state, options = state_of(self, g.id), g.options
    if g.rows then new = new:gsub("\r\n?", "\n"):gsub("[^\n%C]", "") else new = new:gsub("%c", "") end
    if options.digits then new = new:gsub(options.signed and "[^%d%-]" or "%D", "") end
    if not utf8.len(new) then return nil, false end
    local kept = state.all and 0 or utf8.len(state.text)
    while new ~= "" and options.max and kept + utf8.len(new) > options.max do
        new = new:sub(1, utf8.offset(new, -1) - 1)
    end
    if new == "" then return nil, false end
    return edit(self, g, state.caret, state.caret, new)
end

-- --- events ----------------------------------------------------------------

-- A press there follows the finger, not scrolls the list.
function W:grabs(x, y)
    local g = at(self, x, y)
    return g ~= nil and on_bar(g, x)
end

-- The thumb's middle to y (less where it was held).
local function pull(self, g, y)
    local state = state_of(self, g.id)
    local _, h = thumb(g, state.scroll)
    if g.h > h then scroll_to(state, g, (y - g.y - h // 2) * g.most // (g.h - h)) end
end

local function down(self, e)
    local g = at(self, e.x, e.y)
    self.pressed = g and {id = g.id, row = nil} or nil
    local action = self.focus_id and (not g or g.id ~= self.focus_id) and self:focus(nil) or nil
    if not g then return action, true end
    if on_bar(g, e.x) then
        local top, h = thumb(g, state_of(self, g.id).scroll)
        local held = e.y >= top and e.y < top + h
        self.pressed.bar = held and e.y - top - h // 2 or 0
        pull(self, g, e.y - self.pressed.bar)
    elseif g.kind == "list" then
        self.keys_list = g.id
        self.pressed.row = (e.y - g.y + state_of(self, g.id).scroll) // g.row + 1
    elseif g.kind == "field" then
        if self.focus_id ~= g.id then enter(self, g) else state_of(self, g.id).all = nil end
        caret_at(self, g, e.x, g.rows and math.max(1, math.min(#g.rows, g.top + (e.y - g.y - g.pad // 2) // g.tall)))
    end
    return action, true
end

local function up(self, e)
    local held, g = self.pressed, at(self, e.x, e.y)
    self.pressed = nil
    if not held or not g or held.id ~= g.id or held.bar then return nil, held ~= nil end
    if g.kind == "button" and not g.off then return {id = g.id, kind = "press"}, true end
    if g.kind == "list" then
        local row = (e.y - g.y + state_of(self, g.id).scroll) // g.row + 1
        if row == held.row and row <= g.count then return {id = g.id, kind = "row", row = row}, true end
    end
    return nil, true
end

local function scrolled(self, x, y, pixels)
    local g = at(self, x, y)
    if not g or g.kind ~= "list" then return nil, false end
    local state = state_of(self, g.id)
    local old = state.scroll
    scroll_to(state, g, old + pixels)
    return nil, state.scroll ~= old
end

-- What an event did (nil for nothing a screen must know), and whether the screen must be drawn again.
function W:event(e)
    -- Typed between a focus given to a field and the draw that puts it there: main.lua gives it back after that draw.
    if (e.type == "text" or e.type == "key") and self.focus_id and not named(self, self.focus_id) then
        self.waiting[#self.waiting + 1] = e
        return nil, true
    end
    if e.type == "down" then
        if e.button ~= 1 then return nil, false end
        return down(self, e)
    elseif e.type == "up" then
        if e.button ~= 1 then return nil, false end
        return up(self, e)
    elseif e.type == "move" then
        local held = self.pressed and self.pressed.bar and named(self, self.pressed.id)
        if held then
            pull(self, held, e.y - self.pressed.bar)
            return nil, true
        end
        local g, old = at(self, e.x, e.y), self.hover
        self.hover = g and g.kind == "button" and g.id or nil
        return nil, self.hover ~= old
    elseif e.type == "leave" then
        local old = self.hover
        self.hover = nil
        return nil, old ~= nil
    elseif e.type == "wheel" then
        return scrolled(self, e.x, e.y, -3 * e.wheel * self.row)
    elseif e.type == "drag" then
        return scrolled(self, e.x, e.y, -e.dy)
    elseif e.type == "text" then
        local g = self.focus_id and named(self, self.focus_id)
        if g then return type_text(self, g, e.text) end
    elseif e.type == "key" then
        local g = self.focus_id and named(self, self.focus_id)
        if g then
            local action, redraw = field_key(self, g, e.key)
            if action or redraw then return action, redraw end
        elseif e.key == "tab" then
            for _, other in ipairs(self.widgets) do
                if other.kind == "field" then
                    enter(self, other)
                    return nil, true
                end
            end
        end
        -- The keys move in the list pressed last, or the first one there is: also while a search is being typed.
        local list = self.keys_list and named(self, self.keys_list)
        if list and list.shut then list = nil end
        for _, other in ipairs(self.widgets) do
            if not list and other.kind == "list" and not other.shut then list = other end
        end
        if list then
            local action, redraw = list_key(self, list, e.key)
            -- Another row may mean another thing in the same field: what was typed belongs to the row left.
            if action and g and not g.options.keeps then action.before = self:focus(nil) end
            return action, redraw
        end
    end
    return nil, false
end

return W
