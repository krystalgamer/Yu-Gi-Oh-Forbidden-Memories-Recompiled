#!/usr/bin/env python3
"""Turn a mod written in C into one written as a Lua script (notes/modding.md, "From C to a script").

  mod_to_lua.py my-mod [--out DIR] [--force] [--report FILE]

writes DIR (my-mod-lua beside it) with main.lua, a mod.json that names it instead of the library, and the mod's other files, and
reports what is left to do by file and line. It needs what build_mod.py needs: Python and a clang.

What it can translate comes over with C's own meaning. What it cannot is a todo("file.c:12: why") at that place, which ends the script
with that text when it is reached: nothing is left out in silence. How it goes about it: mod_to_lua_c.py reads the C with clang,
mod_to_lua_flow.py finds out what points where and how big the numbers get, this file writes the Lua."""
from __future__ import annotations

import argparse
import functools
import json
import os
import re
import shutil
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # an embeddable Python does not look there by itself
import build_mod  # noqa: E402
import mod_to_lua_c as c_side  # noqa: E402
import mod_to_lua_check as lua_side  # noqa: E402
from mod_to_lua_c import Symbol  # noqa: E402
from mod_to_lua_flow import (  # noqa: E402
    CTYPE, EVENT, HOST, MOD, WRAPPERS, Group, bit_range, character_value, given_fields, limits, Pointers, Ranges, Texts, alike, arguments, bare, bare_null, callee, constant, constant_zero, field_of, is_address,
    is_cast, is_read_text, is_text, named, named_place, peel, place_of_record, points_to, pointer, size_of, under, walk)

KEYWORDS = set("and break do else elseif end false for function goto if in local nil not or repeat return then true until while".split())
LIBRARY = set("yfm game string table math utf8 coroutine assert error ipairs load next pairs pcall print rawequal rawget rawlen rawset select "
              "setmetatable getmetatable tonumber tostring type xpcall _G _ENV _VERSION self".split())
CALLBACKS = {"init", "frame", "overlay", "reset", "stop"}
MOST_LOCALS = 180  # Lua takes 200 in one function
WORDS = {(8, True): "", (8, False): "", (1, True): "s8", (1, False): "u8", (2, True): "s16", (2, False): "u16", (4, True): "s32", (4, False): "u32"}
PACKED = {(8, True): "<i8", (8, False): "<i8", (1, True): "b", (1, False): "B", (2, True): "<i2", (2, False): "<I2", (4, True): "<i4", (4, False): "<I4"}

# What no script can do, or not in this way, and what to look at instead.
HOST_GAPS = {
    "now_us": "a script has no clock: a replay would differ. Count frames in frame()",
    "map_fixed": "a script gets no memory at an address of its choice; yfm.game.buffer(bytes) gives some at any",
    "packet_area": "a script has no packet area of its own; GsSortPoly puts polygons in the frame's",
    "unhook": "a script's hook stays until it ends; let the replacement call the original instead",
    "symbol": "a script reaches the game by name: yfm.game.call(\"Name\"), yfm.game.address(\"Name\")",
    "provide": "scripts share values, not pointers: yfm.share(name, value)",
    "find": "scripts share values, not pointers: yfm.shared(\"mod-id:name\")",
    "alloc_image": "a script makes a picture from a text of R, G, B, A bytes: yfm.draw.image(w, h, pixels)",
    "image_changed": "a script gives a picture its new pixels with yfm.draw.image(w, h, pixels, picture)",
    "model_module": "a battle model's module is C only", "model_module_remove": "a battle model's module is C only",
    "model_module_base": "a battle model's module is C only",
    "menu_item": "a script is told the item's name: e.item in yfm.on(\"menu\", ...)",
    **{name: "a script has no link to another device" for name in
       ("link_open", "link_state", "link_port", "link_send", "link_recv", "link_close", "link_why")},
}
# The port's own names that a C mod reaches and a script has another way to: a plain translation where there is one ...
TWINS = {
    "Menu_Height": ("yfm.draw.menu_height()", ()),
    "Cards_Named": ("(asked(yfm.cards.find, {0}) or -1)", ("text",)),
    "SaveMenu_Active": ("(yfm.menu_open() == \"save\" and 1 or 0)", ()),
    "DeckMenu_Active": ("(yfm.menu_open() == \"decks\" and 1 or 0)", ()),
    "Menu_IsOpen": ("(yfm.menu_open() == \"bar\" and 1 or 0)", ()),
}
# ... and a word of advice where there is none.
HINTS = {
    "Tables_PoolFor": "yfm.duelists.drops(id, pool) and .deck(id) give the weights with every mod's changes",
    "Tables_DuelistNames": "yfm.duelists.get(id).name", "Text_Resolve": "yfm.cards.get(id).name", "Glyphs_Character": "yfm.cards.get(id).name",
    "Cards_NameText": "yfm.cards.get(id).name", "Cards_BaseId": "yfm.duelists.get(id).base for a duelist; a card's is not told to scripts",
}
# The port's model functions a C mod calls (src/pc/models/model_service.h) and yfm.model (script API 4) has: Converter.model_*. Of the rest,
# what MODEL_NAMES finds is a todo that says so, with a word of advice where there is one.
MODEL_HINTS = {
    "ModelService_Save": "nothing to do: the models of a script with a yfm.state are in its save states by themselves",
    "ModelService_Restore": "nothing to do: the models of a script with a yfm.state are back, under their numbers, before reset()",
    "Cards_ModelId": "yfm.model.load(card) takes the card and finds its model itself: keep the card's number where the C keeps the model's",
    "ModelService_Sounds": "yfm.model.sounds(model) gives a list of {row, note, when, voice}",
    "GetTPage": "the number that libgpu's GetTPage makes: (abr & 3) << 5 | (tp & 3) << 7 | (y & 0x100) >> 4 | (x & 0x3FF) >> 6 | (y & 0x200) << 2",
    "GetClut": "the number that libgpu's GetClut makes: y << 6 | x >> 4 & 0x3F",
    "RotTransPers": "yfm.model.project(\"field\", x, y, z) gives a place's x and y on the screen and its depth",
    "SoftGpu_Bank": "texture banks are the port's own: yfm.model.picture(w, h, texels, colors) makes a picture, yfm.model.quad draws it",
    "ModelService_Parts": "yfm.model.parts(model, where) gives a list of {x, y, z}",
    "Cards_FieldArtRecord": "yfm.model.card_picture(card) is a card's art as a picture of yfm.model",
    "Cards_PatchArtRecord": "yfm.model.card_picture(card) is a card's art, with every mod's changes",
}
MODEL_NAMES = re.compile(r"Model|FieldArt|Pgxp|SoftGpu|^(Gs|Gte|RotTrans|SetGeom|SetFog|SetFar|GetTPage|GetClut|Memories_Gpu)")
DRAWS_ITSELF = ("a script does not drive the GPU or the GTE itself: yfm.model.draw and .quad put models and pictures into the scene, yfm.model.project tells where a "
                "place is on the screen, GsSortPoly takes a packet of your own")
EVENTS = {  # MEMORIES_EVENT_*: the script's event, what a, b and c are (0 as in C, None untold), the one that may be changed, what an answer is, the result after
    1: ("damage", ("e.side", "e.amount", '(e.kind == "battle" and 0 or 1)'), "b", "event.result", "e.life"),
    2: ("reward", ("e.card", "0", "0"), "a", "false", None),
    3: ("fusion", ("e.first", "e.second", "0"), None, "event.result", "e.made"),
    8: None,
    10: ("equip", ("e.equip", "e.monster", "0"), None, "event.result ~= 0", "(e.fits and 1 or 0)"),
    11: ("saved", ("e.slot", "e.token", None), None, None, None),
    12: ("loaded", ("e.slot", "e.token", None), None, None, None),
    13: ("starchip", ("e.prize", "0", "0"), "a", "false", "e.given"),
    14: ("menu", (None, "e.menu", "e.value"), None, "event.result >= 0 and event.result", None),
    15: ("monster", ("e.card", "e.zone and e.side * 15 + e.zone + 4", "MONSTER_EVENTS[e.what]"), None, "false", None),
}
EVENT_GAPS = {
    0: "the pad's event is no script's: yfm.input.take(buttons) keeps buttons from the game",
    4: "a script hears of an effect as it begins, not of its every step: yfm.on(\"effect\", ...)",
    5: "the CPU's choice is no script event: yfm.game.hook(\"AiScript_Run\", ...)",
    6: "yfm.on(\"scene\", ...) cannot leave the scene out as a C mod can",
    7: "what a script keeps in save states is in yfm.state, packed for it",
    8: "after a load the game calls the script's reset(), with yfm.state already there",
    9: "yfm.after(\"option\", ...) gives the setting's key and value, not its numbers",
}

HELPERS = {  # name: (what it needs, the Lua)
    "todo": ((), """
-- What the C did here is not converted: the script ends, and says which part.
local function todo(what) error("not converted from C: " .. what, 2) end"""),
    "div": ((), """
-- C's division: what is left over is dropped, so -7 / 2 is -3.
local function div(a, b)
    local q = a // b
    if q < 0 and q * b ~= a then q = q + 1 end
    return q
end"""),
    "s8": ((), "\n-- A number as C keeps it in 8 bits with a sign.\nlocal function s8(n) return (n & 0xFF ~ 0x80) - 0x80 end"),
    "s16": ((), "\n-- A number as C keeps it in 16 bits with a sign.\nlocal function s16(n) return (n & 0xFFFF ~ 0x8000) - 0x8000 end"),
    "s32": ((), "\n-- A number as C keeps it in 32 bits with a sign.\nlocal function s32(n) return (n & 0xFFFFFFFF ~ 0x80000000) - 0x80000000 end"),
    "udiv": ((), """
-- The division of two unsigned numbers of 64 bits, and what is left over.
local function udiv(a, b)
    if b < 0 then return math.ult(a, b) and 0 or 1, math.ult(a, b) and a or a - b end
    local q = (a >> 1) // b << 1
    local rest = a - q * b
    if not math.ult(rest, b) then return q + 1, rest - b end
    return q, rest
end"""),
    "f32": ((), "\n-- A number as a C float keeps it.\nlocal function f32(n) return (string.unpack(\"<f\", string.pack(\"<f\", n))) end"),
    "whole": ((), """
-- A float without what is after its point.
local function whole(n) return n == n and math.tointeger(n < 0 and math.ceil(n) or math.floor(n)) or math.mininteger end"""),
    "array": (("fenced",), """
-- An array of C's, its first place 0: of numbers, or of what `make` gives. A place outside it is an error.
local function array(count, make)
    local new, filled = make ~= nil and fenced({}) or {}, 0
    if type(make) == "function" then
        for i = 0, count - 1 do rawset(new, i, make()) end
    elseif count > 0 then -- by doubling: table.move is quick, and a callback's instructions are counted
        rawset(new, 0, make)
        setmetatable(new, nil)
        filled = 1
        while filled < count do
            table.move(new, 0, math.min(filled, count - filled) - 1, filled)
            filled = filled * 2
        end
        if make ~= nil then fenced(new) end
    end
    return new
end"""),
    "fenced": ((), """
-- An array whose places are all there: one outside it is an error, where C would go on into what is next to it.
local fence = {
    __index = function(_, at) if math.type(at) then error("place " .. at .. " is outside an array", 2) end end,
    __newindex = function(_, at) error("place " .. tostring(at) .. " is outside an array", 2) end,
}
local function fenced(places) return setmetatable(places, fence) end"""),
    "start": ((), """
-- A pointer to the first place of an array, nil for nil.
local function start(of) return of and {of = of, at = 0} end"""),
    "ptr": ((), """
-- A pointer to a place of an array (or a field): what it is of, and where in it.
local function ptr(of, at) return {of = of, at = at} end"""),
    "add": ((), "\nlocal function add(p, n) return {of = p.of, at = p.at + n} end"),
    "same": ((), "\n-- Whether two pointers are to the same place.\nlocal function same(p, q) return p == q or p and q and p.of == q.of and p.at == q.at or false end"),
    "place": ((), """
-- The array and the place in it that a pointer, or an array itself, stands for.
local function place(p)
    if rawget(p, "of") then return p.of, p.at end
    return p, 0
end"""),
    "bytes": ((), """
-- A text as the array of characters that C has, with zeros up to `size` places; `unsigned`: of u8.
local function bytes(text, size, unsigned)
    if not text then return nil end
    local new = {[0] = 0}
    for i = 1, #text do
        local one = text:byte(i)
        new[i - 1] = one > 127 and not unsigned and one - 256 or one
    end
    for i = #text, (size or #text + 1) - 1 do new[i] = 0 end
    return new
end"""),
    "str": (("place",), """
-- The text that C has in an array of characters, up to its 0; `at` may be an address in the game.
local function str(at)
    if not at then return nil end
    local out = {}
    if math.type(at) then
        for i = 0, 65535 do
            local one = yfm.game.read(at, "u8", i)
            if one == 0 then break end
            out[i + 1] = string.char(one)
        end
        return table.concat(out)
    end
    local of, first = place(at)
    while of[first] ~= 0 do
        out[#out + 1] = string.char(of[first] & 0xFF)
        first = first + 1
    end
    return table.concat(out)
end"""),
    "put": (("place", "bytes"), """
-- A text into an array of `size` characters, as snprintf leaves it: cut where it does not fit. Gives its whole length.
local function put(to, size, text)
    if size > 0 then
        local of, first = place(to)
        table.move(bytes(text:sub(1, size - 1)), 0, math.min(#text, size - 1), first, of)
    end
    return #text
end"""),
    "first_of": ((), """
-- What "%.*s" prints of a text.
local function first_of(text, n) return n < 0 and text or text:sub(1, n) end"""),
    "snprintf_cut": ((), """
-- What snprintf leaves in an array of `size` characters that had `old`.
local function snprintf_cut(old, text, size) return size > 0 and text:sub(1, size - 1) or old end"""),
    "strcmp": ((), """
-- Which text comes first: below 0, 0 or above 0.
local function strcmp(a, b)
    for i = 1, math.max(#a, #b) do
        local order = (a:byte(i) or 0) - (b:byte(i) or 0)
        if order ~= 0 then return order end
    end
    return 0
end"""),
    "strchr": (("place",), """
-- A pointer to the first `char` in an array of characters, or nil.
local function strchr(at, char)
    local of, i = place(at)
    while of[i] ~= char do
        if of[i] == 0 then return nil end
        i = i + 1
    end
    return {of = of, at = i}
end"""),
    "strrchr": (("place",), """
-- A pointer to the last `char` in an array of characters, or nil.
local function strrchr(at, char)
    local of, i = place(at)
    local last
    while true do
        if of[i] == char then last = i end
        if of[i] == 0 then return last and {of = of, at = last} end
        i = i + 1
    end
end"""),
    "strchr_at": ((), """
-- The address of the first `char` of a text in memory, or of the last, or 0.
local function strchr_at(at, char, last)
    local found = 0
    if type(at) == "string" then at = yfm.game.address(at) end
    while true do
        local one = yfm.game.read(at, "s8")
        if one == char then found = at end
        if one == 0 or found ~= 0 and not last then return found end
        at = at + 1
    end
end"""),
    "strstr_at": (("str",), """
-- The address of where a text stands in another in memory, or 0.
local function strstr_at(at, text)
    local found = str(at):find(text, 1, true)
    return found and (type(at) == "string" and yfm.game.address(at) or at) + found - 1 or 0
end"""),
    "strstr": (("place", "str"), """
-- A pointer to where a text stands in an array of characters, or nil.
local function strstr(at, text)
    local of, i = place(at)
    local found = str(at):find(text, 1, true)
    return found and {of = of, at = i + found - 1}
end"""),
    "put_at": ((), """
-- As put(), at an address.
local function put_at(address, size, text)
    text = size > 0 and text:sub(1, size - 1) .. "\\0" or ""
    for i = 1, #text do yfm.game.write(address, "u8", i - 1, text:byte(i)) end
    return #text
end"""),
    "popcount": ((), """
-- How many bits of a number are 1.
local function popcount(n)
    local count = 0
    while n ~= 0 do n, count = n & n - 1, count + 1 end
    return count
end"""),
    "strcat": (("place", "put", "str", "put_at"), """
-- A text behind the one that is in an array of characters.
local function strcat(to, text)
    if math.type(to) or type(to) == "string" then
        put_at(to, math.maxinteger, str(to) .. text)
        return
    end
    local of, i = place(to)
    while of[i] ~= 0 do i = i + 1 end
    put({of = of, at = i}, math.maxinteger, text)
end"""),
    "memcmp": (("place",), """
-- Which of two arrays of numbers comes first by their bytes: below 0, 0 or above 0.
local function memcmp(a, b, count)
    local x, i = place(a)
    local y, j = place(b)
    for n = 0, count - 1 do
        if x[i + n] ~= y[j + n] then return (x[i + n] & 0xFF) - (y[j + n] & 0xFF) end
    end
    return 0
end"""),
    "strtol": ((), """
-- The number that a text begins with, and how many characters it takes.
local function strtol(text, base)
    local space, sign, digits = text:match("^(%s*)([+-]?)(%w*)")
    local skipped = 0
    if (base == 16 or base == 0) and digits:match("^0[xX]%x") then base, digits, skipped = 16, digits:sub(3), 2 end
    if base == 0 then base = digits:sub(1, 1) == "0" and 8 or 10 end
    local n, count = 0, 0
    for i = 1, #digits do
        local digit = tonumber(digits:sub(i, i), 36)
        if digit >= base then break end
        n, count = n * base + digit, i
    end
    if count == 0 then return 0, 0 end
    return sign == "-" and -n or n, #space + #sign + skipped + count
end"""),
    "move": (("place",), """
-- `count` things of one array to another (memcpy).
local function move(to, from, count)
    local a, i = place(to)
    local b, j = place(from)
    table.move(b, j, j + count - 1, i, a)
    return to
end"""),
    "steps": ((), """
-- The order to copy `count` things in, from one place of an array to another of it perhaps, that writes over none before it is read.
local function steps(count, to, from)
    if to <= from then return 0, count - 1, 1 end
    return count - 1, 0, -1
end"""),
    "fill": (("place",), """
-- The same value in `count` places of an array (memset).
local function fill(to, value, count)
    local of, first = place(to)
    local filled = 1
    if count > 0 then of[first] = value end
    while filled < count do -- by doubling: table.move is quick, and a callback's instructions are counted
        table.move(of, first, first + math.min(filled, count - filled) - 1, first + filled)
        filled = filled * 2
    end
    return to
end"""),
    "sort": (("place",), """
-- As C's qsort: `compare` gives below 0, 0 or above 0. What it finds equal stays in its order.
local function sort(array, count, compare)
    local of, first = place(array)
    for i = first + 1, first + count - 1 do
        local one, j = of[i], i
        while j > first and compare(of[j - 1], one) > 0 do
            of[j] = of[j - 1]
            j = j - 1
        end
        of[j] = one
    end
end"""),
    "copy_bytes": ((), """
-- `size` bytes from one address of the game to another.
local function copy_bytes(to, from, size)
    local kept = {}
    for i = 0, size - 1 do kept[i] = yfm.game.read(from, "u8", i) end
    for i = 0, size - 1 do yfm.game.write(to, "u8", i, kept[i]) end
    return to
end"""),
    "copy_bytes_of": ((), """
-- The first `most` bytes of a text to an address.
local function copy_bytes_of(address, text, most)
    for i = 1, math.min(#text, most) do yfm.game.write(address, "u8", i - 1, text:byte(i)) end
end"""),
    "fill_bytes": ((), """
local function fill_bytes(to, value, size)
    for i = 0, size - 1 do yfm.game.write(to, "u8", i, value) end
    return to
end"""),
    "read64": ((), """
-- A number of 64 bits, which yfm reads by its halves.
local function read64(at, offset) return yfm.game.read(at, "u32", offset) | yfm.game.read(at, "s32", offset + 4) << 32 end"""),
    "write64": ((), """
local function write64(at, offset, value)
    yfm.game.write(at, "u32", offset, value)
    yfm.game.write(at, "u32", offset + 4, value >> 32)
end"""),
    "read_float": (("read64",), """
-- A float of 4 or 8 bytes, as C keeps it.
local function read_float(at, offset, size)
    if size == 4 then return (string.unpack("<f", string.pack("<I4", yfm.game.read(at, "u32", offset)))) end
    return (string.unpack("<d", string.pack("<i8", read64(at, offset))))
end"""),
    "write_float": (("write64",), """
local function write_float(at, offset, value, size)
    if size == 4 then yfm.game.write(at, "u32", offset, (string.unpack("<I4", string.pack("<f", value))))
    else write64(at, offset, (string.unpack("<i8", string.pack("<d", value)))) end
end"""),
    "sar": ((), """
-- >> of a number of 64 bits with its sign.
local function sar(a, n) return n > 62 and (a < 0 and -1 or 0) or a // (1 << n) end"""),
    "long_float": (("f32",), """
-- A whole number of 64 bits, with a sign or not, as a float of 4 or 8 bytes, rounded once.
local function long_float(n, signed, size)
    local rest, by = 0, 1.0
    if not signed and n < 0 then rest, n, by = n & 1, n >> 1, 2.0
    elseif n < 1 << 53 and n > -1 << 53 then return size == 4 and f32(n + 0.0) or n + 0.0 end
    if size == 4 then
        rest, n, by = rest | n & 0x7FF, n // 0x800, by * 0x800
        if rest ~= 0 then n = n | 1 end
        return f32(n * by)
    end
    return (n | rest) * by
end"""),
    "to_game": (("place", "write64"), """
-- `count` numbers of an array into the game's memory, `size` bytes each.
local function to_game(address, from, count, kind, size)
    local of, first = place(from)
    for i = 0, count - 1 do
        if size == 8 then write64(address, i * 8, of[first + i]) else yfm.game.write(address, kind, i * size, of[first + i]) end
    end
    return address
end"""),
    "from_game": (("place", "read64"), """
-- `count` numbers of the game's memory, `size` bytes each, into an array.
local function from_game(to, address, count, kind, size)
    local of, first = place(to)
    for i = 0, count - 1 do of[first + i] = size == 8 and read64(address, i * 8) or yfm.game.read(address, kind, i * size) end
    return to
end"""),
    "cstring": ((), """
-- A text where the game can read it: its address, the same one each time.
local texts = {}
local function cstring(text)
    if not text then return 0 end
    if not texts[text] then
        texts[text] = yfm.game.buffer(#text + 1)
        yfm.game.copy(texts[text], text)
    end
    return texts[text]
end"""),
    "lent": ((), """
-- A text that changes, where the game can read it: its address. Each place of the script that asks (`by`) has eight buffers, used in turn.
local lent_by = {}
local function lent(by, text)
    if not text then return 0 end
    local mine = lent_by[by] or {next = 1}
    lent_by[by] = mine
    for i = 1, #mine do if mine[i].text == text then return mine[i].at end end
    local one = mine[mine.next] or {room = 0}
    mine[mine.next], mine.next = one, mine.next % 8 + 1
    if one.room <= #text then
        one.room = math.max(32, one.room)
        while one.room <= #text do one.room = one.room * 2 end
        one.at = yfm.game.buffer(one.room)
    end
    one.text = text
    yfm.game.copy(one.at, text .. "\\0")
    return one.at
end"""),
    "hook": ((), """
-- As host->hook: puts `replacement` in the function's place, and gives what it was. The game tells that at the first call; before it, a
-- call of the original goes round the hook.
local replacements, running = {}, {}
local function hook(name, replacement)
    local original, round
    replacements[name] = replacement
    yfm.game.hook(name, function(given, ...)
        original = given
        if round then return given(...) end
        running[name] = true
        local result = replacement(...)
        running[name] = false
        return result
    end)
    return function(...)
        if original then return original(...) end
        round = true
        local result = yfm.game.call(name, ...)
        round = false
        return result
    end
end"""),
    "call_hooked": (("hook",), """
-- Calls a function that this script has replaced. From inside the replacement yfm.game.call would give the game's own; C gets the replacement again.
local function call_hooked(name, ...)
    if running[name] then return replacements[name](...) end
    return yfm.game.call(name, ...)
end"""),
    "asked": ((), """
-- What a call gives, or nil where yfm ends a script and the C host only said no: the cards and limits are not there yet, a name is unknown.
local function asked(call, ...)
    local fine, value = pcall(call, ...)
    if fine then return value end
end"""),
    "whole32": (("whole",), """
-- A float as an int: one that does not fit gives the number that the processors of a PC give.
local function whole32(n)
    local i = whole(n)
    return i >= -0x80000000 and i <= 0x7FFFFFFF and i or -0x80000000
end"""),
    "model_begin": ((), """
-- As ModelService_Begin: whether there is a camera for the view. The first drawing begins the pass by itself.
local function model_begin(view, back)
    yfm.model.keep_view(back == 0)
    return (view == 1 or yfm.model.project("field", 0, 0, 0)) and 1 or 0
end"""),
    "model_free_all": ((), """
-- As ModelService_FreeOwner: every model and picture of the script's.
local function model_free_all()
    for number = 1, 56 do if yfm.model.has(number) then yfm.model.free(number) end end
end"""),
    "model_animation": ((), """
-- As ModelService_Animation, which counts in sixteenths of a frame.
local function model_animation(model, out)
    if not yfm.model.has(model) then return 0 end
    local row, position, length, stopped, attack = yfm.model.at(model)
    out.row, out.position, out.length = row, position * 16 // 1 | 0, length * 16 // 1 | 0
    out.stopped, out.attack = stopped and 1 or 0, attack
    return 1
end"""),
    "model_pose": ((), """
-- As ModelService_Pose: at the origin of the field, of size 1.
local function model_pose(out)
    out.view, out.x, out.y, out.z, out.yaw, out.scale, out.height = 0, 0, 0, 0, 0, 4096, 4096
    out.tint, out.blend, out.fade, out.table, out.depth, out.nearer, out.leave_out = 0x808080, 0, 0, 2, -1, 0, 0
end"""),
    "model_body": ((), """
-- As ModelService_Body.
local function model_body(model, yaw, out)
    local x, y, z, feet
    if yfm.model.has(model) then x, y, z, feet = yfm.model.body(model, yaw & 4095) end
    out.x, out.y, out.z, out.feet = x or 0, y or 0, z or 0, feet or 0
    return x and 1 or 0
end"""),
    "hold_to": ((), """
-- As the C function holds its numbers: to what there is room for.
local function hold_to(n, low, high) return math.max(low, math.min(n, high)) end"""),
    "model_where": (("hold_to",), """
-- What a ModelPose and a ModelQuad say, in yfm.model's words.
local BLENDS, TABLES = {[0] = "none", "half", "add", "subtract", "quarter"}, {"face", "scene"}
local function model_table(n) return TABLES[n] or error("yfm.model draws to the tables \\"face\\" and \\"scene\\", not to " .. n) end
local function model_where(p)
    return {view = p.view == 0 and "field" or "screen", x = p.x, y = p.y, z = p.z, yaw = p.yaw & 4095, scale = hold_to(p.scale, 0, 0xFFFF), height = hold_to(p.height, 0, 0x7FFF),
        tint = p.tint & 0xFFFFFF, blend = BLENDS[p.blend], fade = hold_to(p.fade, 0, 255), table = model_table(p.table),
        depth = p.depth >= 0 and math.min(p.depth, 0xFFFF) or nil, nearer = hold_to(p.nearer, -0xFFFF, 0xFFFF), leave_out = p.leave_out ~= 0}
end"""),
    "model_project": ((), """
-- As ModelService_Project, whose depths are four to an entry of the drawing order.
local function model_project(view, px, py, pz)
    local x, y, depth = yfm.model.project(view, px, py, pz)
    return x, y, x and depth * 4 // 1 | 0
end"""),
    "model_drawn": ((), """
-- As ModelService_Draw and _Bounds, whose depths are four to an entry of the drawing order.
local function model_drawn(what, model, pose, out)
    local left, top, right, bottom, nearest
    if yfm.model.has(model) then left, top, right, bottom, nearest = what(model, model_where(pose)) end
    if out then
        out.left, out.top, out.right, out.bottom, out.nearest = left or 0, top or 0, right or 0, bottom or 0, (nearest or 0) * 4 // 1 | 0
    end
    return left and 1 or 0
end"""),
    "packed": (("place",), """
-- `count` numbers, from an array or from memory, as the bytes that C has.
local function packed(from, kind, count)
    if math.type(from) or type(from) == "string" then
        local parts, size = {}, string.packsize(kind)
        for i = 0, count * size - 1 do parts[i + 1] = string.char(yfm.game.read(from, "u8", i)) end
        return table.concat(parts)
    end
    local of, first = place(from)
    local parts = {}
    for i = 0, count - 1 do parts[i + 1] = string.pack(kind, of[i > 0 and first + i or first]) end -- `first` is a field's name for a pointer to one
    return table.concat(parts)
end"""),
    "model_picture": (("packed",), """
-- As ModelService_Picture, whose rows are padded to an even width.
local function model_picture(texels, texel, colors, color, w, h)
    if w < 1 or h < 1 or w > 256 or h > 224 then return 0 end
    local wide = w + w % 2
    local bytes = packed(texels, texel, wide * h // string.packsize(texel))
    if wide ~= w then
        local rows = {}
        for y = 0, h - 1 do rows[y + 1] = bytes:sub(y * wide + 1, y * wide + w) end
        bytes = table.concat(rows)
    end
    return yfm.model.picture(w, h, bytes, packed(colors, color, 512 // string.packsize(color))) or 0
end"""),
    "model_quad": (("model_where",), """
-- As ModelService_DrawPicture.
local function model_quad(picture, q)
    return yfm.model.has(picture) and yfm.model.quad(picture, {left = q.left, top = q.top, right = q.right, bottom = q.bottom, tint = q.tint & 0xFFFFFF,
        blend = BLENDS[q.blend], fade = hold_to(q.fade, 0, 255), table = model_table(q.table), depth = q.depth}) and 1 or 0
end"""),
    "model_effect": ((), """
-- As ModelService_Effect.
local function model_effect(model, target, x, z)
    if not yfm.model.has(model) then return 0 end
    if target ~= 0 then return yfm.model.has(target) and yfm.model.effect(model, target) and 1 or 0 end
    return yfm.model.effect(model, x, z) and 1 or 0
end"""),
    "model_effect_state": ((), """
-- As ModelService_EffectState.
local function model_effect_state(model, out)
    local now = yfm.model.has(model) and yfm.model.effect_state(model)
    out.on, out.started, out.hit, out.done, out.frames = now and 1 or 0, now and now.started and 1 or 0, now and now.hit and 1 or 0,
        now and now.done and 1 or 0, now and now.frames or 0
    return now and 1 or 0
end"""),
    "model_record": ((), """
-- As ModelService_ReadRecord: how many sectors, and their bytes.
local function model_record(model, first, sectors)
    local bytes = yfm.model.has(model) and yfm.model.record(model, first, sectors)
    return bytes and sectors or 0, bytes or ""
end"""),
    "model_places": (("place", "model_where"), """
-- As ModelService_Parts.
local function model_places(model, pose, out, most)
    if not yfm.model.has(model) then return 0 end
    local parts, of, first = yfm.model.parts(model, model_where(pose)), place(out)
    local count = math.min(#parts, most)
    for i = 1, count do
        local to = of[first + i - 1]
        to.x, to.y, to.z = parts[i].x, parts[i].y, parts[i].z
    end
    return count
end"""),
    "model_sounds": (("place",), """
-- As ModelService_Sounds, which counts in sixteenths of a frame.
local function model_sounds(model, out, most)
    if not yfm.model.has(model) then return 0 end
    local sounds, of, first = yfm.model.sounds(model), place(out)
    local count = math.min(#sounds, most)
    for i = 1, count do
        local one, to = sounds[i], of[first + i - 1]
        to.row, to.note, to.when, to.voice = one.row, one.note, one.when * 16 // 1 | 0, one.voice and 1 or 0
    end
    return count
end"""),
    "draw_image": ((), """
-- As host->draw_image: nothing without a picture or a size.
local function draw_image(picture, x, y, w, h, alpha)
    if picture and w > 0 and h > 0 then yfm.draw.picture(picture, x, y, w, h, math.min(alpha, 255)) end
end"""),
    "disc": ((), """
-- As host->disc_file_start and disc_read: a script reads the disc by file, so a file's first sector is a number made up here.
local disc_files, FAR_APART = {}, 1 << 20 -- sectors, 2 GiB: more than a disc
local function disc_file_start(path)
    local name = path:gsub("^\\\\", ""):gsub("\\\\", "/"):gsub(";%d+$", "")
    if not yfm.disc.read(name, 0, 1) then return -1 end
    for i, one in ipairs(disc_files) do if one == name then return i * FAR_APART end end
    disc_files[#disc_files + 1] = name
    return #disc_files * FAR_APART
end
-- How many sectors it read, and their bytes.
local function disc_read(sector, count)
    local name, first, parts = disc_files[sector // FAR_APART], sector % FAR_APART, {}
    assert(name, "a sector that disc_file_start did not give")
    for at = 0, count - 1, 512 do
        local part = yfm.disc.read(name, (first + at) * 2048, math.min(count - at, 512) * 2048)
        parts[#parts + 1] = part
        if not part or #part < math.min(count - at, 512) * 2048 then break end
    end
    local text = table.concat(parts)
    return #text // 2048, text:sub(1, #text // 2048 * 2048)
end"""),
    "unpack_to": (("place",), """
-- The numbers that a text of bytes holds, into an array, or into the one field that `to` points at. The bytes of half a number leave the rest of it.
local function unpack_to(to, text, format, size)
    local of, first = place(to)
    local whole, half = #text // size, #text % size
    for i = 0, whole - 1 do of[i > 0 and first + i or first] = string.unpack(format, text, i * size + 1) end
    if half > 0 then
        local at = whole > 0 and first + whole or first
        of[at] = string.unpack(format, text:sub(-half) .. string.pack(format, of[at]):sub(half + 1))
    end
end"""),
    "copy_text": ((), """
-- A text's bytes to an address: in a buffer of this script's at once, in the game's own memory one by one.
local function copy_text(address, text)
    if #text > 0 and not pcall(yfm.game.copy, address, text:sub(1, 1)) then
        for i = 1, #text do yfm.game.write(address, "u8", i - 1, text:byte(i)) end
        return
    end
    for at = 1, #text, 4096 do yfm.game.copy(address, text:sub(at, at + 4095), at - 1) end
end"""),
    "samples": (("place",), """
-- `count` 16-bit samples as the text that yfm.sound.new takes.
local function samples(from, count)
    local of, first = place(from)
    local out = {}
    for i = 0, count - 1 do out[i + 1] = string.pack("<i2", of[first + i]) end
    return table.concat(out)
end"""),
    "hide_hud": ((), """
-- As host->hide_hud, by its bits.
local function hide_hud(mask)
    local names = {}
    for bit, name in ipairs({"fusion_helper", "rank", [4] = "free_duel_progress"}) do
        if mask & bit ~= 0 then names[#names + 1] = name end
    end
    if mask & 4 ~= 0 then names[#names + 1] = "free_duel_progress" end
    yfm.hud.hide(table.unpack(names))
end"""),
    "text_key": ((), """
-- As host->text_key: the next key typed as a number, 0 for none.
local function text_key()
    local key = yfm.input.key()
    return key and (({backspace = 8, enter = 13, escape = 27})[key] or key:byte()) or 0
end"""),
    "clip": ((), """
-- As host->clip: a rectangle with nothing in it takes the clip away.
local function clip(x, y, w, h)
    if w > 0 and h > 0 then yfm.draw.clip(x, y, w, h) else yfm.draw.clip() end
end"""),
    "MONSTER_EVENTS": ((), """
local MONSTER_EVENTS = {summon = 0, flip = 1, draw = 2, combat = 3, destroyed = 4, destroy_opponent = 5}"""),
    "files": (("place", "bytes"), """
-- The files that host->open_asset and open_data open, as far as C's calls below need: the whole text is read at once, and written as the file is closed.
local function open_asset(name)
    local text = yfm.files.read(name)
    return text and {text = text, at = 0}
end
local function open_data(name, mode)
    local text = not mode:find("w") and yfm.save.read(name) or nil
    if not text and mode:find("r") then return nil end
    local file = {text = text or "", at = 0, name = (mode:find("[wa+]")) and name}
    if mode:find("a") then file.at = #file.text end
    return file
end
local function fwrite(text, size, count, file)
    text = text:sub(1, size * count)
    file.text = file.text:sub(1, file.at) .. text .. file.text:sub(file.at + #text + 1)
    file.at = file.at + #text
    return size > 0 and #text // size or 0
end
-- The next line of up to size - 1 characters, or nil at the end.
local function fgets(size, file)
    if file.at >= #file.text then return nil end
    local line = file.text:match("^[^\\n]*\\n?", file.at + 1):sub(1, size - 1)
    file.at = file.at + #line
    return line
end
local function fread(size, count, file)
    local text = file.text:sub(file.at + 1, file.at + size * count)
    file.at = file.at + #text
    return size > 0 and #text // size or 0, text
end
local function fseek(file, offset, origin)
    file.at = offset + (origin == 1 and file.at or origin == 2 and #file.text or 0)
    return 0
end
local function fclose(file)
    if file.name then yfm.save.write(file.name, file.text) end
    return 0
end"""),
}
HELPER_NAMES = {name for _, text in HELPERS.values() for line in re.findall(r"^local (?:function )?([\w, ]+)", text, re.M)
                for name in line.split(", ")}


def in_order(names):
    """The helpers after what they need."""
    done = []

    def add(name):
        for one in HELPERS[name][0]:
            add(one)
        if name not in done:
            done.append(name)
    for name in names:
        add(name)
    return done


OUTPUT_ORDER = in_order(HELPERS)

# How tightly Lua's operators bind.
OR, AND, COMPARE, BIT_OR, BIT_XOR, BIT_AND, SHIFT, JOIN, SUM, PRODUCT, UNARY, ATOM = range(1, 13)
BINDS = {"or": OR, "and": AND, "==": COMPARE, "~=": COMPARE, "<": COMPARE, ">": COMPARE, "<=": COMPARE, ">=": COMPARE, "|": BIT_OR,
         "~": BIT_XOR, "&": BIT_AND, "<<": SHIFT, ">>": SHIFT, "..": JOIN, "+": SUM, "-": SUM, "*": PRODUCT, "/": PRODUCT, "//": PRODUCT,
         "%": PRODUCT}
OPERATORS = {"BinaryOperator": set("+ - * / % & | ^ << >> == != < > <= >= && || = ,".split()),
             "CompoundAssignOperator": set("+= -= *= /= %= &= |= ^= <<= >>=".split()), "UnaryOperator": set("+ - ~ ! & * ++ -- __extension__".split())}
CONTRARY = {"==": "~=", "~=": "==", "<": ">=", ">=": "<", ">": "<=", "<=": ">"}


class Gap(Exception):
    """What cannot be translated, and why."""

    def __init__(self, node, why):
        super().__init__(why)
        self.node, self.why = node, why


class E:
    """A Lua expression: its text, how tightly it binds, whether it is one of Lua's own true and false, whether it is the same at any time."""
    __slots__ = ("s", "bind", "truth", "still", "contrary", "fresh", "real")

    def __init__(self, s, bind=ATOM, truth=False, still=False, contrary=None, fresh=False, real=False):
        self.s, self.bind, self.truth, self.still, self.contrary, self.fresh, self.real = s, bind, truth, still, contrary, fresh, real

    def within(self, bind):
        return self.s if self.bind >= bind else f"({self.s})"


def op(what, a, b, truth=False):
    bind = BINDS[what]
    left, right = a.within(bind if bind not in (COMPARE,) else bind + 1), b.within(bind + 1)
    if BIT_OR <= bind <= SHIFT:  # Lua binds these as one expects and C does not: brackets for who reads both
        left = left if a.bind in (bind, UNARY, ATOM) else f"({a.s})"
        right = right if b.bind in (UNARY, ATOM) else f"({b.s})"
    contrary = None
    if what in CONTRARY and not (a.real or b.real):  # nothing is above, below or like a NaN
        contrary = f"{left} {CONTRARY[what]} {right}"
    return E(f"{left} {what} {right}", bind, truth or bind == COMPARE, a.still and b.still, contrary)


def number(value):
    return E(str(value), ATOM if value >= 0 else UNARY, still=True)


def negation(a):
    if a.contrary:
        return E(a.contrary, COMPARE, True, a.still, a.s)
    if a.s in ("true", "false"):
        return E("false" if a.s == "true" else "true", truth=True, still=True)
    return E(f"not {a.within(UNARY)}", UNARY, True, a.still, a.s if a.truth and a.bind >= COMPARE else None)


def quoted(data):
    """A Lua literal of these bytes, a line of it to a line where it has several."""
    text = data.decode("utf-8", "surrogateescape")
    out = []
    for char in text:
        code = ord(char)
        if 0xDC80 <= code <= 0xDCFF:
            out.append(f"\\x{code - 0xDC00:02X}")
        elif char in '"\\':
            out.append("\\" + char)
        elif char == "\n":
            out.append("\\n")
        elif code < 32 or code == 127:
            out.append({9: "\\t", 13: "\\r"}.get(code, f"\\x{code:02X}"))
        else:
            out.append(char)
    line = "".join(out)
    if line.count("\\n") > 2:
        line = re.sub(r"(?<!\\)((?:\\\\)*)\\n(?! |$)", "\\1\\\\n\\\\z\n        ", line)  # not before a blank: \\z would eat it
    return f'"{line}"'


ESCAPES = {"n": 10, "t": 9, "r": 13, "0": 0, "a": 7, "b": 8, "f": 12, "v": 11, "\\": 92, '"': 34, "'": 39, "?": 63, "e": 27}


def literal_bytes(node):
    """What a StringLiteral holds: clang gives it as C would write it."""
    text, out, at = node.d["value"], bytearray(), 1
    while at < len(text) - 1:
        char = text[at]
        if char != "\\":
            out += char.encode("utf-8")
            at += 1
            continue
        octal = re.match(r"[0-7]{1,3}", text[at + 1:])
        hexadecimal = re.match(r"x([0-9a-fA-F]{1,2})", text[at + 1:])
        unicode_ = re.match(r"u([0-9a-fA-F]{4})|U([0-9a-fA-F]{8})", text[at + 1:])
        if octal:
            out.append(int(octal[0], 8) & 255)
            at += 1 + len(octal[0])
        elif hexadecimal:
            out.append(int(hexadecimal[1], 16))
            at += 1 + len(hexadecimal[0])
        elif unicode_:
            out += chr(int(unicode_[1] or unicode_[2], 16)).encode("utf-8")
            at += 1 + len(unicode_[0])
        else:
            out.append(ESCAPES[text[at + 1]])
            at += 2
    return bytes(out)


class Place:
    """An lvalue. Lua's: `text` is what to read and assign. The game's: `base` (a name in quotes or an address) and `terms` to add to it."""
    __slots__ = ("text", "base", "terms", "type", "bits", "first_bit", "whole", "still", "string", "native")

    def __init__(self, type_, text=None, base=None, terms=(), whole=False, still=False, string=False):
        self.type, self.text, self.base, self.terms, self.whole, self.still, self.string = type_, text, base, list(terms), whole, still, string
        self.bits = self.first_bit = 0
        self.native = False


def total(terms):
    """The sum of numbers and expressions."""
    plain = sum(one for one in terms if isinstance(one, int))
    out = None
    for one in terms:
        if not isinstance(one, int):
            out = one if out is None else op("+", out, one)
    if out is None:
        return number(plain)
    return out if not plain else op("+", out, number(plain)) if plain > 0 else op("-", out, number(-plain))


def times(a, size):
    if isinstance(a, int):
        return a * size
    return a if size == 1 else op("*", a, number(size))


FIRST_MARK, BESIDE = 0xF0000, "\U0010FFFD"
MARKS = re.compile("[\U000F0000-\U0010FFFC]")


def does(method):
    """For the rules of what a script must do: they leave their node's mark."""
    @functools.wraps(method)
    def marked(self, node, *more):
        out, start, behind = self.out, len(self.out), len(self.after or ())
        value = method(self, node, *more)
        self.stamped(node, value, out, start, behind)
        return value
    return marked


def does_call(method):
    """The same for allocate(), which does its second node."""
    @functools.wraps(method)
    def marked(self, node, call, *more):
        out, start = self.out, len(self.out)
        value = method(self, node, call, *more)
        self.stamped(call, value, out, start, len(self.after or ()))
        return value
    return marked


def effects(node):
    """The calls, assignments, ++ and -- under a node, but for what C never works out."""
    found, left = [], [node]
    while left:
        one = left.pop()
        if one.kind == "UnaryExprOrTypeTraitExpr":
            continue
        if one.kind in ("CallExpr", "CompoundAssignOperator") or one.kind == "BinaryOperator" and one.d["opcode"] == "=" or \
                one.kind == "UnaryOperator" and one.d["opcode"] in ("++", "--"):
            found.append(one)
        left.extend(reversed(one.inner))
    return found


class Report:
    def __init__(self):
        self.gaps, self.notes = [], []

    def gap(self, node, why, lines):
        self.gaps.append((os.path.basename(node.file), node.line, why, lines))

    def note(self, node, why):
        place = (os.path.basename(node.file), node.line) if node is not None else ("", 0)
        if (*place, why) not in self.notes:
            self.notes.append((*place, why))


class Converter:
    def __init__(self, directory, earlier=None, crowded=False, given_up=None):
        """`earlier`: a converter of the same mod whose script was not good. `crowded`: it had more locals than Lua takes, and this one uses
        globals. `given_up`: {(file, function): why}, those whose Lua does not load, to be places to do."""
        self.directory = directory
        self.manifest = read_manifest(directory)
        if earlier:
            self.program, self.pointers, self.texts, self.ranges = earlier.program, earlier.pointers, earlier.texts, earlier.ranges
        else:
            self.program = c_side.Program(directory)
            self.pointers = Pointers(self.program)
            self.texts = Texts(self.program, self.pointers)
            self.ranges = Ranges(self.program, self.pointers)
        self.crowded = crowded
        self.report = Report()
        self.refused = {}
        self.functions, self.exports = game_functions(), game_names()
        self.helpers, self.constants, self.offsets, self.makers, self.settings = set(), {}, {}, {}, {}
        self.version = 3  # of the script API
        self.uses_game, self.gap_count, self.lent_places = False, 0, 0
        self.layout_gaps = {}
        self.kept_state = None  # the registered state that pointers are kept to, and the name of its first table
        self.out, self.depth, self.after, self.temporaries = [], 0, None, 0
        self.marks, self.settled, self.done, self.broken = {}, set(), set(), set()
        self.given_up = given_up or {}
        self.function, self.names, self.lines = None, {}, {}
        self.callbacks, self.state_name, self.first_call = {}, None, {}
        self.comments, self.comment_at = {}, {}
        self.loops, self.hoisted, self.names_outside, self.labels = [], None, set(), 0
        self.record_names, self.floats = {}, False
        self.maker_names, self.made, self.spelled = {}, set(), set()  # the names the C spells
        for unit in self.program.units:
            self.spelled |= {symbol.name for symbol in (*unit.scope.values(), *unit.by_id.values()) if symbol.own or symbol.function}
            self.spelled |= {node.d["name"] for function in unit.functions for node in walk(function.body) if node.kind == "LabelStmt"}
        self.one_buffer, self.buffer_bytes, self.declared = [], 0, set()
        self.boxed, self.declares, self.loop_only, self.following = set(), {}, set(), []
        self.asked_at_start = {}  # a variable: those that begin with something of it
        for unit in self.program.units:
            for symbol in {*unit.scope.values(), *(one for one in unit.by_id.values() if isinstance(one, Symbol) and one.static)}:
                for one in effects_free(symbol.init) if symbol.own and symbol.kind == "variable" and symbol.init is not None else ():
                    if one.kind == "DeclRefExpr" and isinstance(one.unit.symbol(one), Symbol) and one.unit.symbol(one).kind == "variable":
                        self.asked_at_start.setdefault(one.unit.symbol(one), set()).add(symbol)
        for node, value in list(self.pointers.nodes.items()):
            if node.kind == "UnaryOperator" and node.d["opcode"] == "&" and value and len(value) == 2:
                inner = bare(node.inner[0])
                symbol = inner.unit.symbol(inner) if inner.kind == "DeclRefExpr" else None
                if isinstance(symbol, Symbol) and symbol.kind == "variable" and symbol.own and inner.type.k != "array" and \
                        (inner.type.k != "rec" or self.form(value, inner.type) == "pair"):
                    self.boxed.add(symbol)
        self.refuse()
        self.look_at_writes()
        self.inside_hook = {}  # the game's function: those of the mod's that may run inside its replacement
        for function in self.program.functions():
            for node in walk(function.body):
                if node.kind == "CallExpr" and callee(node) == ("host", "hook"):
                    hooked, replacement = named(arguments(node)[0]), named(arguments(node)[1])
                    if hooked and replacement and replacement.own:
                        reached, todo = {replacement}, [replacement]
                        while todo:
                            new = self.calls.get(todo.pop(), set()) - reached
                            reached |= new
                            todo += new
                        self.inside_hook.setdefault(hooked.name, set()).update(reached)
        self.formats = set()  # the parameters that are only a format for vsnprintf
        for function in self.program.functions():
            uses = [node for node in walk(function.body) if node.kind == "DeclRefExpr" and function.type.variadic and
                    function.params and node.unit.symbol(node) is function.params[-1]]
            there = [node for one in walk(function.body) if one.kind == "CallExpr" and callee(one)[1] in ("vsnprintf", "va_start") and
                     callee(one)[0] == "libc" for node in walk(one.inner[3 if callee(one)[1] == "vsnprintf" else 2])]
            if uses and all(any(one is node for node in there) for one in uses):
                self.formats.add(function.params[-1])
        self.assigned, self.shares, self.good_loops = {}, set(), set()
        for function in self.program.functions():
            for node in walk(function.body):
                self.count_assignment(node)

    def count_assignment(self, node):
        place = None
        if node.kind == "BinaryOperator" and node.d["opcode"] == "=" or node.kind == "CompoundAssignOperator":
            place = node.inner[0]
        elif node.kind == "UnaryOperator" and node.d["opcode"] in ("++", "--", "&"):
            place = node.inner[0]
        if place is None:
            return
        place = bare(place)
        if node.kind == "UnaryOperator" and node.d["opcode"] == "&" and place.type is not None and place.type.k == "rec":
            return
        if place.kind == "DeclRefExpr":
            symbol = place.unit.symbol(place)
            if isinstance(symbol, Symbol):
                self.assigned[symbol] = self.assigned.get(symbol, 0) + 1

    # --- writing ------------------------------------------------------------

    def emit(self, line):
        for one in line.split("\n"):
            self.out.append("    " * self.depth + one if one else one)

    # Nothing of the C may vanish: each call, assignment, ++ and -- of the C leaves a mark in the Lua that does it, a character that no source
    # has. statement() looks for the marks of what it was given, and convert() for those of the whole mod; one that is missing, and was
    # neither a place to do nor `settled`, is a mistake of the tool's, and a place to do. The marks go as the lines are done.

    def mark_of(self, node):
        if node not in self.marks:
            self.marks[node] = chr(FIRST_MARK + len(self.marks))
        return self.marks[node]

    def stamped(self, node, value, out, start, behind):
        """The mark of what was just written: in the expression where the call is there, else on the last of its lines."""
        mark, new = self.mark_of(node), self.out is out and len(out) > start
        if node.kind == "CallExpr" and value is not None and "(" in value.s and not (new and callee(node)[0] == "libc"):  # snprintf's length
            value.s = value.s.replace("(", "(" + mark, 1)
            if value.contrary and "(" in value.contrary:
                value.contrary = value.contrary.replace("(", "(" + mark, 1)
        elif self.after is not None and len(self.after) > behind:
            self.after[-1] += mark
        elif new:
            out[-1] += mark
        elif node.kind == "CallExpr" and (callee(node)[0] in ("libc", "host") or callee(node)[1] in ("ModelService_End", "ModelService_Owner")):
            self.settled.add(node)  # it stands for nothing in a script: free(), va_end(), a log's test

    def settle(self, node):
        """What stands under a node is told as a place to do, or C never comes to it."""
        self.settled.update(effects(node))

    def lost(self, node, lines):
        """The first call or assignment under a statement that its Lua does not do, or does twice in one line: (it, what is wrong)."""
        there = "".join(lines)
        for one in effects(node):
            if one not in self.settled:
                mark = self.marks.get(one)
                if mark is None or mark not in there:
                    return one, "the tool left something out here"
                if there.count(mark) > 1 if not (node.kind or "").endswith("Stmt") or node.kind in ("DeclStmt", "ReturnStmt") else \
                        any(line.count(mark) > 1 for line in lines):
                    return one, "the tool would do something twice here"
        return None

    def need(self, helper):
        self.helpers.add(helper)
        return helper

    def temporary(self, word="value"):
        self.temporaries += 1
        while f"{word}{self.temporaries}" in self.spelled:  # a name of the C's
            self.temporaries += 1
        return f"{word}{self.temporaries}"

    def made_name(self, name):
        """A name of the tool's own at the top of the script: none that the C has, and each once."""
        while name in self.spelled or name in self.made or name in self.constants or name in KEYWORDS | LIBRARY | HELPER_NAMES | CALLBACKS:
            name += "_"
        self.made.add(name)
        return name

    def several(self, makers):
        """Each maker's expression, worked out in C's order: one that a later one's statements could change is kept aside before them."""
        got = []
        for make in makers:
            mark = len(self.out)
            one = make()
            if len(self.out) > mark:
                for index, before in enumerate(got):
                    if not before.still:
                        name = self.temporary()
                        self.out.insert(mark, "    " * self.depth + f"local {name} = {before.s}")
                        mark += 1
                        got[index] = E(name, truth=before.truth, still=True, fresh=before.fresh)
            got.append(one)
        return got

    def apart(self, make):
        """(what make() gives, the statements it wrote), those not in the output yet."""
        kept, self.out = self.out, []
        after, self.after = self.after, None
        try:
            value = make()
            return value, self.out
        finally:
            self.out, self.after = kept, after

    # --- names

    def name_of(self, symbol):
        if symbol in self.names:
            return self.names[symbol]
        name = symbol.name or "_"
        if symbol.kind == "variable" and symbol.function and not symbol.param and (symbol.static or self.pointers.flat(symbol)):
            self.names[symbol] = self.made_name(f"{symbol.function.name}_{name}")
            return self.names[symbol]
        elif self.crowded and symbol.static and symbol.function is None and any(
                unit is not symbol.unit and symbol.name in unit.scope and unit.scope[symbol.name].own for unit in self.program.units):
            name = f"{re.sub(r'[^A-Za-z0-9_]', '_', os.path.splitext(symbol.unit.name)[0])}_{name}"  # as globals the files share their names
        taken = KEYWORDS | LIBRARY | HELPER_NAMES
        if symbol.function is None or symbol.static:
            if name in CALLBACKS and self.callbacks.get(name) is not symbol:
                name += "_"
        first = name
        while name in taken or name in self.constants or name in self.made or name != first and name in self.spelled or \
                (symbol in (self.hoisted or ()) and (name in self.hoisted.values() or name in self.names_outside)):
            name += "_"
        self.names[symbol] = name
        return name

    def record_name(self, record):
        if record not in self.record_names:
            self.record_names[record] = self.made_name(re.sub(r"\W", "_", record.name) or "record")
        return self.record_names[record]

    def layout(self, record, why):
        """A gap for a structure that has to be in memory as C lays it out, and cannot be."""
        gap = Gap(None, why)
        self.layout_gaps[why] = record
        return gap

    def causes(self):
        """What makes many of the places that are left: [(how many, what it is)]. One reason may show in every line that uses a structure."""
        found = {}
        for *_, why, _ in self.report.gaps:
            record, said = self.layout_gaps.get(why), why
            if record is not None:
                spaces = {place[0].find() for node, place in self.pointers.nodes.items() if node.type is not None and node.type.element.k == "rec" and
                          node.type.element.rec is record and place and isinstance(place[0], Group)}
                because = {}
                for space, node, word in self.pointers.because:
                    if space.find() in spaces:
                        because.setdefault(word, word if word.startswith("the union") else f"{word} ({os.path.basename(node.file)}:{node.line})")
                said = ", and ".join(list(because.values())[:3]) if because else f"structure {record.name} ({place_of_record(record)}): {why}"
            found[said] = found.get(said, 0) + 1
        return [(count, said) for said, count in sorted(found.items(), key=lambda one: -one[1]) if count > 3]

    def offset(self, field):
        record = field.rec
        if not record.known:
            raise self.layout(record, f"the layout of {record.name or 'a structure'} is not known")
        if record.differs:
            raise self.layout(record, f"{record.name or 'a structure'}: {record.differs}")
        if not field.name or not record.name:
            return field.offset
        self.offsets.setdefault(record, {})[field.name] = field.offset
        return E(f"{self.record_name(record)}.{self.field_key(field)}", still=True)

    def size(self, type_):
        element = type_
        count = 1
        while element.k == "array":
            count, element = count * element.n, element.to
        if element.k == "rec":
            if not element.rec.known:
                raise self.layout(element.rec, f"the size of {element.rec.name} is not known")
            if element.rec.differs:
                raise self.layout(element.rec, f"{element.rec.name}: {element.rec.differs}")
        if element.k == "ptr" and not element.g32:
            raise Gap(None, "a pointer that is not the game's own has another size in the 32-bit game")
        return count * element.size()

    # --- what a pointer is in Lua

    def form(self, value, pointee):
        if value is None:
            return "array"
        space, shape = value[0].space, value[1]
        if pointee.k == "func":
            return "address" if space.has("game") else "function"
        if space.has("game", "bytes"):
            return "address"
        if space.has("picture"):
            return "picture"
        if shape.has("moved", "element"):
            return "pair"
        if pointee.k == "rec":
            if pointee.rec.name in ("MemoriesSdkFile", "FILE", "_IO_FILE"):
                return "table"
            many = shape.has("array", "indexed")
            return ("pair" if shape.has("whole") else "array") if many else "table"
        return "array"

    def form_of(self, node):
        """The form of a pointer expression."""
        if node.type.to.k == "void" and bare(node).type.k == "ptr":
            node = bare(node)
        found = self.pointers.nodes.get(node)
        if found is None and node.kind in WRAPPERS:
            return self.form_of(node.inner[0])
        if found and isinstance(found[0], Group):  # a place that keeps a pointer
            found = pointer(found[1])
        return self.form(found, node.type.to)

    def null(self, node):
        return E("0", still=True) if self.form_of(node) == "address" else E("nil", still=True)

    # --- expressions ----------------------------------------------------------

    def value(self, node, low=False):
        """An expression's value. `low`: only its lowest 32 bits matter to whoever asks."""
        self.check(node)
        named_constant = self.constant_name(node)
        if named_constant is not None:
            return named_constant
        method = getattr(self, "of_" + (node.kind or ""), None)
        if method is None:
            raise Gap(node, f"no rule for {node.kind}")
        try:
            return method(node, low)
        except Gap as gap:
            gap.node = gap.node or node
            raise

    def check(self, node):
        """What the tool has no rule for is a gap wherever it stands, also where nobody would have looked at it."""
        why = self.refused.get(node)
        if why:
            raise Gap(node, why)

    def refuse(self):
        """Every node of the C that has no rule, and with it each expression that it is in: a new kind of node, cast, attribute or type is one of
        these until there is a rule for it."""
        self.refused = {}
        for function in self.program.functions():
            for node in walk(function.body):
                self.judge(node)
        for unit in self.program.units:
            for symbol in unit.scope.values():
                if symbol.own and symbol.init is not None:
                    for node in walk(symbol.init):
                        self.judge(node)
        for node, over in self.pointers.rows:
            up = node.parent
            if over and up is not None:
                self.refused[up] = "a pointer that goes from one row of an array into the next: index the array by row and column"
            else:
                self.report.note(node, "a pointer to a row of an array: the script ends if it goes on into the next row, as C may")

    def judge(self, node):
        kind, why = node.kind, ""
        if kind is None or kind.endswith("Stmt") and not is_cast(node):
            if kind and not hasattr(self, "do_" + kind) and kind not in ("CaseStmt", "DefaultStmt"):
                why = f"no rule for {kind}"
        elif kind.endswith("Attr"):
            why = "" if kind in c_side.HARMLESS else f"no rule for the attribute {kind[:-4]}"
        elif kind.endswith("Decl"):
            if kind not in ("VarDecl", "TypedefDecl", "RecordDecl", "FieldDecl", "EnumDecl", "EnumConstantDecl", "FunctionDecl", "ParmVarDecl", "LabelDecl",
                            "StaticAssertDecl", "EmptyDecl", "IndirectFieldDecl"):
                why = f"no rule for {kind}"
            elif kind == "VarDecl":
                symbol = node.unit.by_id.get(node.d["id"])
                if isinstance(symbol, Symbol) and symbol.type.unknown and "va_list" not in node.d["type"]["qualType"]:
                    why = f"no rule for the type {symbol.type.unknown}"
        elif is_cast(node):
            if not hasattr(self, "cast_" + node.d["castKind"]):
                why = f"no rule for the conversion {node.d['castKind']}"
        elif not hasattr(self, "of_" + kind) and kind not in ("PredefinedExpr",):
            why = f"no rule for {kind}"
        elif kind == "PredefinedExpr":
            why = "the name of a function as a text"
        elif kind in ("BinaryOperator", "CompoundAssignOperator", "UnaryOperator") and node.d["opcode"] not in OPERATORS[kind]:
            why = f"no rule for the operator {node.d['opcode']}"
        if not why and node.type is not None and node.type.unknown:
            why = f"no rule for the type {node.type.unknown}"
        while why and node is not None and node.kind and node not in self.refused:
            self.refused[node] = why
            up = node.parent
            if up is None or up.kind is None or up.kind.endswith("Stmt") and not is_cast(up):
                break
            node = up

    def constant_name(self, node):
        """A #define with a plain value keeps its name."""
        if not node.macro or node.type is None or node.macro in ("NULL", "TRUE", "FALSE", "true", "false") or node.macro.startswith("__"):
            return None
        whole = node  # all that the macro stands for: a part of it has no name
        while whole.parent is not None and whole.parent.macro == node.macro and whole.parent.at == node.at and whole.parent.kind and \
                not whole.parent.kind.endswith(("Stmt", "Decl")):
            whole = whole.parent
        if not all(self.is_plain(one) for one in walk(whole)):  # a value that is always the same may still do something
            return None
        inside = bare(node)
        value = None
        if node.type.k == "int" and node.range and node.range[0] == node.range[1]:
            value = str(node.range[0])
            body = re.fullmatch(r"\(?(0[xX][0-9a-fA-F]+)[uUlL]*\)?", node.unit.macros.get(node.macro, "").strip())
            if body and int(body[1], 16) == node.range[0]:
                value = body[1]
        elif inside.kind == "FloatingLiteral":
            value = self.of_FloatingLiteral(inside, False).s
        if value is None or bare_int(whole) is not bare_int(node):
            return None
        return self.constant(node, node.macro, value)

    @staticmethod
    def is_plain(node):
        """Part of an expression that reads no variable and does nothing."""
        if node.kind == "DeclRefExpr":
            return isinstance(node.unit.symbol(node), tuple)
        return node.kind in ("IntegerLiteral", "CharacterLiteral", "FloatingLiteral", "ConditionalOperator", "UnaryExprOrTypeTraitExpr") or \
            node.kind in WRAPPERS or is_cast(node) or node.kind == "BinaryOperator" and node.d["opcode"][-1] != "=" or \
            node.kind == "BinaryOperator" and node.d["opcode"] in ("==", "!=", "<=", ">=") or node.kind == "UnaryOperator" and node.d["opcode"] in "+-~!"

    def constant(self, node, name, value):
        known = self.constants.get(name)
        if known is None:
            if name in KEYWORDS | LIBRARY | HELPER_NAMES | CALLBACKS or name in self.made or name in self.spelled:
                return None
            self.constants[name] = known = (value, node)
        return E(name, still=True) if known[0] == value else None

    def converted(self, expression, node, low):
        """A result of C's type, which it may not fit."""
        type_ = node.type
        if type_.k != "int" or type_.w == 8 or node.range is not None and "raw" not in node.d or low and type_.w == 4:
            return expression
        return self.narrow(expression, type_)

    def narrow(self, expression, type_, bits=0):
        """A number cut to a type, or to the bits of a field."""
        if type_.name == "_Bool":
            if re.fullmatch(r"-?\d+", expression.s):
                return number(int(expression.s != "0"))
            return E(f"{op('~=', expression, number(0)).s} and 1 or 0", OR, still=expression.still)
        if bits and bits < type_.w * 8:
            half, mask = 1 << bits - 1, E("0x%X" % ((1 << bits) - 1), still=True)
            if re.fullmatch(r"-?\d+", expression.s):
                value = int(expression.s) & (1 << bits) - 1
                return number(value - (1 << bits) if type_.s and value >= half else value)
            cut = op("&", expression, mask)
            return op("-", op("~", cut, number(half)), number(half)) if type_.s else cut
        if type_.w == 8:
            return expression
        if re.fullmatch(r"-?\d+", expression.s):
            value = int(expression.s) & (1 << type_.w * 8) - 1
            return number(value - (1 << type_.w * 8) if type_.s and value >> type_.w * 8 - 1 else value)
        if type_.s:
            return E(f"{self.need('s%d' % (type_.w * 8))}({expression.s})", still=expression.still)
        return op("&", expression, E("0x" + "F" * (type_.w * 2), still=True))

    def of_ParenExpr(self, node, low):
        return self.value(node.inner[0], low)

    of_ConstantExpr = of_ExprWithCleanups = of_MaterializeTemporaryExpr = of_ParenExpr

    def of_IntegerLiteral(self, node, low):
        value = int(node.d["value"])
        token = self.program.text(node.file)[node.at:node.end].decode("utf-8", "replace") if "offset" in node.d["range"]["begin"] else ""
        if re.fullmatch(r"0[xX][0-9a-fA-F]+[uUlL]*", token) and int(re.match(r"0[xX][0-9a-fA-F]+", token)[0], 16) == value:
            return E(re.match(r"0[xX][0-9a-fA-F]+", token)[0], still=True)
        if value > 0x7FFFFFFFFFFFFFFF:
            return E(hex(value), still=True)
        return number(value)

    def of_CharacterLiteral(self, node, low):
        value = character_value(node)
        shown = {0: "\\0", 9: "\\t", 10: "\\n", 13: "\\r"}.get(value, chr(value) if 32 <= value < 127 else None)
        return E(f"{value} --[['{shown}']]" if shown and shown != "]" else str(value), ATOM if value >= 0 else UNARY, still=True)

    def of_FloatingLiteral(self, node, low):
        value = float(node.d["value"])
        if node.type.w == 4:
            value = struct.unpack("<f", struct.pack("<f", value))[0]  # clang prints it shorter than it is
        text = repr(value)
        self.floats = True
        return E({"inf": "math.huge"}.get(text, text), still=True)

    def of_StringLiteral(self, node, low):
        return E(quoted(literal_bytes(node)), still=True)

    def of_UnaryExprOrTypeTraitExpr(self, node, low):
        size = size_of(node)
        if size is None:
            raise Gap(node, f"{node.d.get('name')} of this")
        given = node.d.get("argType")
        type_ = node.unit.type_of(given["qualType"]) if given else peel(node.inner[0]).type
        up = node.parent
        while up is not None and up.kind in ("ParenExpr", "ImplicitCastExpr", "BinaryOperator") and up.d.get("opcode") in (None, "*"):
            up = up.parent
        counts = up is not None and (up.d.get("opcode") == "/" or up.kind == "CallExpr" and callee(up)[0] == "libc")  # of things, not of bytes
        if not counts and (type_.element.k == "ptr" and not type_.element.g32 or type_.element.k == "rec" and type_.element.rec.differs):
            self.report.note(node, "a sizeof that the 32-bit game answers otherwise: it is the 64-bit one here")
        return number(size)

    def of_DeclRefExpr(self, node, low):
        symbol = node.unit.symbol(node)
        if isinstance(symbol, tuple):
            return self.constant(node, *map(str, symbol)) or number(symbol[1])
        if symbol.kind == "function":
            return self.function_value(node, symbol)
        return self.read(self.place(node), node)

    def function_value(self, node, symbol):
        """A function as a value."""
        if symbol.own:
            if self.function_group(node).has("game"):
                raise Gap(node, f"the game cannot call a function of a script ({symbol.name}); hook the function that would call it")
            return E(self.name_of(symbol), still=True)
        if self.function_group(node).has("game"):
            self.reachable(node, symbol.name)
            self.uses_game = True
            return E(f'game.address("{symbol.name}")', still=True)
        types = self.callable(node, symbol.name)
        arguments_ = ", ".join("abcdefgh"[:len(types) - 1])
        self.uses_game = True
        given = f", {arguments_}" if arguments_ else ""
        return E(f'function({arguments_}) return game.call("{symbol.name}"{given}) end', OR, still=True)

    def function_group(self, node):
        up = node
        while up is not None and not (is_cast(up) and up.d["castKind"] == "FunctionToPointerDecay"):
            up = up.parent if up.parent is not None and (is_cast(up.parent) or up.parent.kind in ("ParenExpr", "UnaryOperator")) else None
        while up is not None:
            found = self.pointers.nodes.get(up)
            if found and hasattr(found[0], "space"):
                return found[0].space
            up = up.parent if up.parent is not None and is_cast(up.parent) else None
        return Group("space")

    def of_MemberExpr(self, node, low):
        return self.read(self.place(node), node)

    of_ArraySubscriptExpr = of_MemberExpr

    def of_CompoundLiteralExpr(self, node, low):
        place = self.pointers.nodes.get(node) if node.type.k == "array" else None
        return self.initial(node.type, node.inner[0], ("cell", place[1].find()) if place and not is_text(node.type) else None, place[1] if place else None)

    def of_InitListExpr(self, node, low):
        return self.initial(node.type, node)

    def of_ImplicitValueInitExpr(self, node, low):
        return self.zero(node.type, node)

    def of_ConditionalOperator(self, node, low):
        condition = self.condition(node.inner[0])
        if constant(node.inner[0]) is not None and condition.still:
            self.settle(node.inner[2 if constant(node.inner[0]) else 1])
            return self.value(node.inner[1 if constant(node.inner[0]) else 2], low)
        side = lambda one: self.value(one, low)
        if is_text(node.type) and node.type.k == "ptr" and not self.is_string(node) and self.form_of(node) != "address":
            side = self.characters  # one side is an array of characters: the other one as well
        yes, wrote = self.apart(lambda: side(node.inner[1]))
        no, wrote_too = self.apart(lambda: side(node.inner[2]))
        if not wrote and not wrote_too:
            if yes.truth or no.truth:
                yes, no = self.numbers(yes), self.numbers(no)
            if not self.may_be_nil(node.inner[1], yes) or no.s == "nil" and yes.s == "nil":
                left = condition.within(AND)
                return E(f"{left} and {yes.within(AND + 1)} or {no.within(OR)}", OR, still=condition.still and yes.still and no.still)
            if not self.may_be_nil(node.inner[2], no):
                turned = negation(condition)
                return E(f"{turned.within(AND)} and {no.within(AND + 1)} or {yes.within(OR)}", OR)
        name = self.temporary()
        self.emit(f"local {name}")
        self.emit(f"if {condition.s} then")
        self.branch(wrote, f"{name} = {self.numbers(yes).s}")
        self.emit("else")
        self.branch(wrote_too, f"{name} = {self.numbers(no).s}")
        self.emit("end")
        return E(name, still=True)

    def branch(self, wrote, last):
        for line in wrote:
            self.out.append("    " + line if line else line)
        self.depth += 1
        self.emit(last)
        self.depth -= 1

    def may_be_nil(self, node, expression):
        if node.type.k != "ptr":
            return False
        if expression.s.startswith('"') or self.form_of(node) == "address":
            return False
        inside = bare(node)
        return not (is_address(node) or is_cast(inside) and inside.d["castKind"] == "ArrayToPointerDecay")

    def numbers(self, expression):
        """One of Lua's truths as C's 1 or 0."""
        if not expression.truth:
            return expression
        if expression.s in ("true", "false"):
            return number(int(expression.s == "true"))
        return E(f"{expression.within(AND)} and 1 or 0", OR, still=expression.still)

    def integer(self, node, low=False):
        return self.numbers(self.value(node, low))

    def condition(self, node):
        """An expression as what an `if` asks."""
        self.check(node)
        inside = peel(node)
        if is_cast(inside) and inside.d["castKind"] in ("IntegralToBoolean", "PointerToBoolean", "FloatingToBoolean"):
            return self.condition(inside.inner[0])
        member = bare(bare(inside).inner[0]) if is_cast(bare(inside)) else inside
        if inside.type.k == "ptr" and (points_to(inside.type, HOST) or member.kind == "MemberExpr" and field_of(member) and
                                       field_of(member).rec.name == HOST and hasattr(self, "host_" + field_of(member).name)):
            return E("true", truth=True, still=True)
        if inside.kind == "UnaryOperator" and inside.d["opcode"] == "!":
            return negation(self.condition(inside.inner[0]))
        if inside.kind == "BinaryOperator" and inside.d["opcode"] in ("&&", "||"):
            return self.both(inside)
        empty = self.begins(inside)
        if empty is not None:
            return empty
        found = self.value(node)
        if found.truth:
            return found
        if inside.type.k == "ptr":
            if self.form_of(inside) == "address" and not found.s.startswith('"'):
                return op("~=", found, number(0))
            return E(found.s, found.bind, True, found.still)
        if inside.kind == "CallExpr" and callee(inside)[0] == "host" and found.s in ("0", "1") or re.fullmatch(r"-?\d+", found.s):
            return E("true" if found.s != "0" else "false", truth=True, still=True)
        return op("~=", found, number(0))

    def begins(self, node):
        """text[0] != 0 of a Lua string: whether there is anything in it."""
        node = peel(node)
        while is_cast(node) and node.d["castKind"] == "IntegralCast":
            node = peel(node.inner[0])
        if not is_cast(node) or node.d["castKind"] != "LValueToRValue":
            return None
        key, place = self.texts.first(node.inner[0]), bare(node.inner[0])
        if key is None or not self.texts.ok(key) or place.kind == "ArraySubscriptExpr" and not constant_zero(place.inner[1]):
            return None
        source = bare(place.inner[0]).inner[0]
        text = self.read(self.place(source), source).s
        return E(f'{text} ~= ""', COMPARE, True, contrary=f'{text} == ""')

    def both(self, node):
        """&& and ||: the right side is only worked out when the left one asks for it."""
        both = node.d["opcode"] == "&&"
        left = self.condition(node.inner[0])
        if left.s == ("true" if both else "false"):
            return self.condition(node.inner[1])
        if left.s in ("true", "false"):
            self.settle(node.inner[1])
            return left
        right, wrote = self.apart(lambda: self.condition(node.inner[1]))
        if not wrote:
            if right.s == ("true" if both else "false"):
                return left
            return op("and" if both else "or", left, right, truth=True)
        name = self.temporary("so")
        self.emit(f"local {name} = {left.s}")
        self.emit(f"if {name if both else 'not ' + name} then")
        self.branch(wrote, f"{name} = {right.s}")
        self.emit("end")
        return E(name, truth=True, still=True)

    def of_BinaryOperator(self, node, low):
        what, (left, right) = node.d["opcode"], node.inner
        if what == "=":
            return self.assign(node, True)
        if what == ",":
            self.effect(left)
            return self.value(right, low)
        if what in ("&&", "||"):
            return self.both(node)
        if what in ("==", "!=", "<", ">", "<=", ">="):
            return self.compare(node, {"!=": "~="}.get(what, what), left, right)
        if node.type.k == "ptr":
            p, n = (left, right) if left.type.k == "ptr" else (right, left)
            return self.moved(p, *self.several([lambda: self.value(p), lambda: self.integer(n)]), what)
        if left.type.k == "ptr":
            return self.distance(node, left, right)
        if node.type.k == "float":
            a, b = self.several([lambda: self.value(left), lambda: self.value(right)])
            return self.rounded(op(what, a, b), node.type)
        return self.arithmetic(node, what, left, right, low)

    def arithmetic(self, node, what, left, right, low):
        easy = low and node.type.w == 4
        if what == "&" and node.type.w == 4 and not easy:
            for one, other in ((left, right), (right, left)):  # one side that cannot be negative keeps only good bits of the other
                if one.range and one.range[0] >= 0:
                    a, b = self.several([lambda: self.integer(left, left is other), lambda: self.integer(right, right is other)])
                    return op("&", a, b)
        # an overflow below another that is cut does not show: both come to the same bits
        under_ = (easy or self.wraps(node) and node.type.k == "int" and node.type.w == 4) if what in ("+", "-", "*") else \
            easy if what in ("&", "|", "^") else False
        a, b = self.several([lambda: self.integer(left, under_ or (low and what == "<<")), lambda: self.integer(right, under_)])
        return self.converted(self.operate(node, what, a, b, left.range, right.range, node.type), node, low)

    def wraps(self, node):
        return node.range is None or "raw" in node.d

    def operate(self, node, what, a, b, first, second, type_):
        """One of C's operators on whole numbers, before the result is cut to its type. `first`, `second`: what the operands can be."""
        first, second = first or type_.range, second or type_.range
        good = first[0] >= 0 and second[0] > 0
        if type_.w == 8 and not type_.s and (what in ("/", "%", ">>") and (first[1] > 0x7FFFFFFFFFFFFFFF or first[0] < 0) or
                                             what in ("/", "%") and (second[1] > 0x7FFFFFFFFFFFFFFF or second[0] < 0)):
            if what == ">>":
                return op(">>", a, b)
            self.need("udiv")
            return E(f"(udiv({a.s}, {b.s}))" if what == "/" else f"(select(2, udiv({a.s}, {b.s})))")
        if what == "/":
            return op("//", a, b) if good else E(f"{self.need('div')}({a.s}, {b.s})", still=a.still and b.still)
        if what == "%":
            return op("%", a, b) if good else E(f"math.fmod({a.s}, {b.s})", still=a.still and b.still)
        if what == ">>" and first[0] < 0 and second[1] >= 63 and type_.w == 8:
            if second[0] != 63 or second[1] != 63:
                return E(f"{self.need('sar')}({a.s}, {b.s})", still=a.still and b.still)
            return E(f"{a.within(COMPARE + 1)} < 0 and -1 or 0", OR, still=a.still)
        if what == ">>" and first[0] < 0:
            by = number(1 << second[0]) if second[0] == second[1] and 0 <= second[0] < 63 and re.fullmatch(r"\d+", b.s) else \
                E(f"1 << {b.within(SHIFT + 1)}", SHIFT)
            return op("//", a, by)
        return op({"^": "~"}.get(what, what), a, b)

    def rounded(self, expression, type_):
        self.floats = True
        if type_.w == 4:
            return E(f"{self.need('f32')}({expression.s})", still=expression.still, real=True)
        expression.real = True
        return expression

    def compare(self, node, what, left, right):
        if left.type.k == "ptr" and points_to(left.type, HOST):
            return E("false" if what == "==" else "true", truth=True, still=True)
        if left.type.k == "ptr":
            a, b = self.several([lambda: self.value(left), lambda: self.value(right)])
            if "nil" in (a.s, b.s) and what in ("==", "~="):
                other = a if b.s == "nil" else b
                return op(what, other, E("nil", still=True))
            if what not in ("==", "~="):
                if self.form_of(left) == "pair":
                    return op(what, E(f"{a.within(ATOM)}.at"), E(f"{b.within(ATOM)}.at"))
                if self.form_of(left) != "address":
                    raise Gap(node, "an order of two pointers")
                return op(what, a, b)
            if self.form_of(left) == "pair":
                call = E(f"{self.need('same')}({a.s}, {b.s})", truth=True)
                return call if what == "==" else negation(call)
            if a.s.startswith('"') or b.s.startswith('"') or self.is_string(left) or self.is_string(right):
                raise Gap(node, "whether two texts are the same place in memory")
            return op(what, a, b)
        if what in ("==", "~=") and constant(right) == 0:
            empty = self.begins(left)
            if empty is not None:
                return empty if what == "~=" else negation(empty)
        a, b = self.several([lambda: self.value(left), lambda: self.value(right)])
        if a.truth and b.s == "0" and what in ("==", "~="):
            return a if what == "~=" else negation(a)
        a, b = self.numbers(a), self.numbers(b)
        if left.type.k == "int" and left.type.w == 8 and not left.type.s and what not in ("==", "~=") and \
                max((left.range or left.type.range)[1], (right.range or right.type.range)[1]) > 0x7FFFFFFFFFFFFFFF:
            if what in (">", "<="):
                if not a.still and (self.busy(left) or self.busy(right)):
                    a = E(self.kept_as(a), still=True)  # the left one is still worked out first
                a, b = b, a
            call = E(f"math.ult({a.s}, {b.s})", truth=True)
            return call if what in ("<", ">") else negation(call)
        if a.still and b.still and re.fullmatch(r"-?\d+", a.s) and re.fullmatch(r"-?\d+", b.s):
            x, y = int(a.s), int(b.s)
            result = {"==": x == y, "~=": x != y, "<": x < y, ">": x > y, "<=": x <= y, ">=": x >= y}[what]
            return E("true" if result else "false", truth=True, still=True)
        found = op(what, a, b)
        if left.type.k == "float":
            found.contrary = None  # neither side of a NaN is so
        return found

    @staticmethod
    def does_something(node):
        """Whether this node by itself, not its parts, may change what another reads."""
        return node.kind in ("CallExpr", "CompoundAssignOperator") or \
            node.kind == "BinaryOperator" and node.d["opcode"] == "=" or node.kind == "UnaryOperator" and node.d["opcode"] in ("++", "--")

    @staticmethod
    def busy(node):
        """Whether an expression runs code that may change what another reads."""
        return any(one.kind == "CallExpr" and callee(one)[0] in ("own", "pointer", "game") for one in walk(node))

    def moved(self, node, p, n, what):
        """p + n, p - n."""
        form, element = self.form_of(node), node.type.to
        if form == "address":
            by = n if self.size(element) == 1 else op("*", n, number(self.size(element)))
            return op(what, p, by)
        if form != "pair":
            raise Gap(node, "arithmetic on this pointer")
        if self.is_string(node):
            raise Gap(node, "arithmetic on a text")
        if what == "-":
            n = E("-" + n.within(UNARY), UNARY, still=n.still)
        made = re.fullmatch(r"ptr\((\w+), (\w+)\)", p.s)
        if made:
            return E(f"ptr({made[1]}, {n.s if made[2] == '0' else op('+', E(made[2]), n).s})")
        return E(f"{self.need('add')}({p.s}, {n.s})")

    def distance(self, node, left, right):
        a, b = self.several([lambda: self.value(left), lambda: self.value(right)])
        if self.form_of(left) == "address":
            size = self.size(left.type.to)
            return op("-", a, b) if size == 1 else op("//", op("-", a, b), number(size))
        if self.form_of(left) == "pair":
            return op("-", E(f"{a.within(ATOM)}.at"), E(f"{b.within(ATOM)}.at"))
        raise Gap(node, "the distance between two pointers")

    def of_UnaryOperator(self, node, low):
        what, inner = node.d["opcode"], node.inner[0]
        if what == "&":
            return self.address(node, inner)
        if what == "*":
            if bare(inner).type.k == "ptr" and bare(inner).type.to.k == "func" or inner.type.to.k == "func":
                return self.value(inner)
            return self.read(self.place(node), node)
        if what in ("++", "--"):
            return self.step(node, True)
        if what == "!":
            return negation(self.condition(inner))
        if what in ("+", "__extension__"):
            return self.value(inner, low)
        a = self.integer(inner, low)
        if node.type.k == "float":
            return E("-" + a.within(UNARY), UNARY, still=a.still)
        if what == "-":
            if re.fullmatch(r"-?\d+", a.s) and not self.wraps(node):
                return number(-int(a.s))
            return self.converted(E("-" + (a.within(UNARY) if not a.s.startswith("-") else f"({a.s})"), UNARY, still=a.still), node, low)
        if what == "~":
            return self.converted(E("~" + a.within(UNARY), UNARY, still=a.still), node, low)
        raise Gap(node, f"no rule for {what}")

    # --- casts

    def of_ImplicitCastExpr(self, node, low):
        what, inner = node.d["castKind"], node.inner[0]
        rule = getattr(self, "cast_" + what, None)
        if rule is None:
            raise Gap(node, f"no rule for the conversion {what}")
        return rule(node, inner, low)

    of_CStyleCastExpr = of_ImplicitCastExpr

    def cast_LValueToRValue(self, node, inner, low):
        character = self.character(inner)
        if character is not None:
            return character
        return self.read(self.place(inner), node)

    def cast_NoOp(self, node, inner, low):
        return self.value(inner, low)

    cast_AddressSpaceConversion = cast_NoOp
    cast_BuiltinFnToFnPtr = cast_NoOp

    def cast_FunctionToPointerDecay(self, node, inner, low):
        return self.value(inner)

    def cast_BitCast(self, node, inner, low):
        call = peel(inner)
        if call.kind == "CallExpr" and callee(call) in (("libc", "malloc"), ("libc", "calloc")) and node.type.k == "ptr":
            return self.allocate(node, call, node.type.to)
        return self.value(inner)

    def cast_NullToPointer(self, node, inner, low):
        return self.null(node)

    def cast_ToVoid(self, node, inner, low):
        self.effect(inner)
        return E("nil")

    def cast_ArrayToPointerDecay(self, node, inner, low):
        inside = peel(inner)
        form = self.form_of(node)
        if inside.kind == "StringLiteral":
            data = literal_bytes(inside)
            if b"\0" in data and form != "address":
                made = f"{self.need('bytes')}({quoted(data)})"
                return E(f"{self.need('ptr')}({made}, 0)" if form == "pair" else made)
            name = inside.macro or node.macro
            text = self.constant(inside, name, quoted(data)) if name else None
            text = text or E(quoted(data), still=True)
            if form == "address":
                self.uses_game = True
                return E(f"{self.need('cstring')}({text.s})", still=True)
            return text  # `characters` makes an array of it where one is wanted
        place = self.place(inner)
        if place.text is not None:
            if form == "pair":
                return E(f"{self.need('ptr')}({place.text}, 0)")
            return E(place.text, still=place.still)
        return self.address_of(place)

    def cast_IntegralCast(self, node, inner, low):
        if node.type.w >= 4 or inner.type.w <= node.type.w:
            inside = low and node.type.w == 4
        else:
            inside = True
        lossy = "raw" in node.d or node.range is None
        value = self.integer(inner, (inside or lossy and node.type.w <= 4) and inner.type.w == 4 and node.type.w <= 4)
        if node.type.w == 4 and low:
            return value
        return self.converted(value, node, False)

    def cast_IntegralToBoolean(self, node, inner, low):
        return self.condition(inner)

    cast_PointerToBoolean = cast_IntegralToBoolean

    def cast_FloatingToBoolean(self, node, inner, low):
        return op("~=", self.value(inner), number(0))

    def cast_IntegralToFloating(self, node, inner, low):
        self.floats = True
        value = self.integer(inner)
        known = inner.range or inner.type.range
        if inner.type.w == 8 and max(-known[0], known[1]) > 1 << 53:  # more digits than a float of either kind has
            return E(f"{self.need('long_float')}({value.s}, {'true' if inner.type.s else 'false'}, {node.type.w})", real=True)
        if re.fullmatch(r"-?\d+", value.s) and abs(int(value.s)) < 1 << 24:
            return E(value.s + ".0", value.bind, still=True)
        turned = op("+", value, E("0.0", still=True))
        turned.real = True
        most = max(abs(one) for one in inner.range or inner.type.range)
        return turned if node.type.w == 8 or most <= 1 << 24 else self.rounded(turned, node.type)

    def cast_FloatingToIntegral(self, node, inner, low):
        self.floats = True
        value = self.value(inner)
        return self.cut_float(value, node.type)

    def cut_float(self, value, type_):
        """A float as a whole number of a type: narrower ones by way of an int, as clang does."""
        if type_.w == 8 and not type_.s:
            raise Gap(None, "a float as an unsigned number of 64 bits")
        if type_.w == 4 and not type_.s:
            return self.narrow(E(f"{self.need('whole')}({value.s})"), type_)
        cut = E(f"{self.need('whole' if type_.w == 8 else 'whole32')}({value.s})")
        return self.narrow(cut, type_) if type_.w < 4 else cut

    def cast_FloatingCast(self, node, inner, low):
        value = self.value(inner)
        if node.type.w == 4 and inner.type.w == 8:
            if peel(inner).kind == "FloatingLiteral":
                exact = struct.unpack("<f", struct.pack("<f", float(peel(inner).d["value"])))[0]
                return E(repr(exact), still=True)
            return self.rounded(value, node.type)
        return value

    def cast_IntegralToPointer(self, node, inner, low):
        return self.integer(inner)

    def cast_PointerToIntegral(self, node, inner, low):
        value = self.value(inner)
        if self.form_of(inner) != "address":
            raise Gap(node, "a pointer to something of the script's own as a number")
        return self.narrow(value, node.type) if node.type.w < 8 else value

    # --- texts

    def is_string(self, node):
        """Whether a pointer to characters is a Lua string here."""
        node = peel(node)
        inside = bare(node)
        if not is_text(inside.type):
            return False
        if inside.kind == "StringLiteral":
            return self.form_of(node) != "address" and b"\0" not in literal_bytes(inside)
        if is_cast(inside) and inside.d["castKind"] in ("LValueToRValue", "ArrayToPointerDecay"):
            if bare(inside.inner[0]).kind == "StringLiteral":
                return self.form_of(node) != "address" and b"\0" not in literal_bytes(bare(inside.inner[0]))
            return self.texts.ok(self.texts.key(inside.inner[0]))
        if inside.kind == "CallExpr":
            kind, what = callee(inside)
            return kind == "host" or kind == "own" and self.texts.ok(("result", what))
        if inside.kind == "ConditionalOperator":
            return all(self.is_string(one) or bare_null(one).kind == "ImplicitCastExpr" and bare_null(one).d["castKind"] == "NullToPointer"
                       for one in inside.inner[1:])
        return False

    def text(self, node):
        """A pointer to characters as a Lua string."""
        value = self.value(node)
        if self.is_string(node) or value.s == "nil":
            return value
        self.need("str")
        return E(f"str({value.s})")

    def characters(self, node, key=None):
        """A pointer to characters for a place that keeps `key`: a string where that one is, else an array or an address."""
        if key is not None and self.texts.ok(key):
            return self.text(node)
        value = self.value(node)
        if not self.is_string(node) or value.s == "nil" or self.form_of(node) == "address":
            return value
        made = E(f"{self.need('bytes')}({value.s})")
        first = "start({})" if self.may_be_nil(node, value) else "ptr({}, 0)"
        return E(first.format(made.s).replace(first.split("(")[0], self.need(first.split("(")[0]), 1)) if self.form_of(node) == "pair" else made

    def character(self, node):
        """One character of a text that is a Lua string, as a number."""
        key = self.texts.first(node)
        if key is None or not self.texts.ok(key):
            return None
        place = bare(node)
        base = bare(place.inner[0])
        value = self.read(self.place(base.inner[0]), base.inner[0])
        index = self.integer(place.inner[1]) if place.kind == "ArraySubscriptExpr" else number(0)
        at = "1" if index.s == "0" else op("+", index, number(1)).s
        code = E(f"({value.within(ATOM)}:byte({at}) or 0)")
        return E(f"{self.need('s8')}{code.s}") if place.type.s else code

    # --- places

    def read(self, place, node):
        """What is in a place. A structure is the one that is there: who keeps it copies it."""
        type_ = place.type
        if place.text is not None:
            return E(place.text, still=place.still)
        if type_.k in ("rec", "array"):
            if type_.k == "array":
                return self.address_of(place)
            maker = self.maker("load", type_.rec)
            offset = total(place.terms)
            return E(f"{maker}({place.base.s}{'' if offset.s == '0' else ', ' + offset.s})", fresh=True)
        self.uses_game = True
        value = self.game_read(place)
        if place.bits:
            mask = E(hex((1 << place.bits) - 1).upper().replace("0X", "0x"), still=True)
            value = op("&", op(">>", value, number(place.first_bit)) if place.first_bit else value, mask)
            if type_.s:
                half = 1 << place.bits - 1
                value = op("-", op("~", value, number(half)), number(half))
        return value

    def word(self, place):
        type_ = place.type
        if type_.k == "ptr":
            if type_.to.k == "func":
                if not type_.g32:
                    raise Gap(None, "a pointer to a function that is not kept as the game keeps them")
                return "function"
            return "pointer" if type_.g32 else "written"
        if type_.k == "int" and type_.w <= 4:
            return WORDS[type_.w, type_.s]
        return "float" if type_.k == "float" else "long"  # yfm reads 8, 16 and 32 bits: helpers put these together

    def is_wide(self, type_):
        return type_.k == "float" or type_.k == "int" and type_.w == 8

    def game_read(self, place):
        offset = total(place.terms)
        if self.word(place) == "written" and not place.native:
            raise Gap(None, "a pointer that is not kept as the game keeps them: its size is another in the 32-bit game")
        if self.is_wide(place.type):
            if place.type.k == "float":
                self.floats = True
                return E(f"{self.need('read_float')}({place.base.s}, {offset.s}, {place.type.w})", real=True)
            return E(f"{self.need('read64')}({place.base.s}, {offset.s})")
        return E(f"game.read({place.base.s}, \"{self.word(place)}\"{'' if offset.s == '0' else ', ' + offset.s})")

    def address_of(self, place):
        self.uses_game = True
        base = place.base
        if base.s.startswith('"'):
            base = E(f"game.address({base.s})", still=True)
        offset = total(place.terms)
        return base if offset.s == "0" else op("+", base, offset)

    def address(self, node, inner):
        inside = peel(inner)
        if inside.type.k == "func":
            return self.value(inner)
        form = self.form_of(node)
        if inside.kind == "UnaryOperator" and inside.d["opcode"] == "*":
            return self.value(inside.inner[0])
        if form == "address":
            place = self.place(inner)
            if place.text is not None:
                raise Gap(node, "the address of something that is kept in Lua")
            return self.address_of(place)
        if inside.kind == "DeclRefExpr":
            symbol = inside.unit.symbol(inside)
            name = self.reference(symbol)
            if inside.type.k == "rec" and symbol not in self.boxed or inside.type.k == "array":
                return E(name) if form != "pair" else E(f"{self.need('ptr')}({name}, 0)")
            if inside.type.k == "rec" and form == "table":
                return E(f"{name}[0]")
            return E(name, still=True) if form == "array" else E(f"{self.need('ptr')}({name}, 0)")
        if inside.type.k == "rec" and form == "table":
            return E(self.place(inner).text)
        if inside.kind == "MemberExpr" and inside.type.k == "array":
            text = self.place(inner).text
            return E(text) if form != "pair" else E(f"{self.need('ptr')}({text}, 0)")
        if inside.kind == "ArraySubscriptExpr":
            array, index = self.several([lambda: self.value(inside.inner[0]), lambda: self.integer(inside.inner[1])])
            base = inside.inner[0]
            if self.form_of(base) == "pair":
                made = re.fullmatch(r"ptr\((.+), 0\)", array.s)
                return E(f"{self.need('ptr')}({made[1]}, {index.s})") if made else E(f"{self.need('add')}({array.s}, {index.s})")
            return E(f"{self.need('ptr')}({array.s}, {index.s})")
        if inside.kind == "MemberExpr" and form == "pair":
            place = self.place(inner)
            holder, _, field = place.text.rpartition(".")
            return E(f'{self.need("ptr")}({holder}, "{field}")')
        raise Gap(node, "the address of this")

    def reference(self, symbol):
        """A variable's own name, wherever it is kept."""
        if self.pointers.of_symbol(symbol)[0].has("state") and not symbol.local:
            return f"yfm.state.{self.state_key(symbol)}"
        return self.name_of(symbol)

    def state_key(self, symbol):
        return symbol.name if symbol.name not in KEYWORDS else symbol.name + "_"

    def place(self, node):
        """An lvalue."""
        self.check(node)
        try:
            return self.place_of(node)
        except Gap as gap:
            gap.node = gap.node or node
            raise

    def place_of(self, node):
        kind = node.kind
        if kind in WRAPPERS or kind == "UnaryOperator" and node.d["opcode"] == "__extension__":
            return self.place(node.inner[0])
        if kind == "DeclRefExpr":
            return self.place_of_symbol(node, node.unit.symbol(node))
        if kind == "MemberExpr":
            return self.member(node)
        if kind == "ArraySubscriptExpr":
            array, index = node.inner
            if array.type.k != "ptr":
                array, index = index, array
            return self.element(node, array, index)
        if kind == "UnaryOperator" and node.d["opcode"] == "*":
            return self.element(node, node.inner[0], None)
        if kind == "CompoundLiteralExpr":
            return Place(node.type, text=self.kept(self.value(node), "value"))
        if kind == "CallExpr" or node.type is not None and node.type.k == "rec":
            return Place(node.type, text=self.kept(self.value(node), "value"))
        if is_cast(node) and node.d["castKind"] in ("NoOp",):
            return self.place(node.inner[0])
        raise Gap(node, f"no rule for a place that is {kind}")

    def place_of_symbol(self, node, symbol):
        type_ = symbol.type
        if not symbol.own:
            if self.exports is not None and symbol.name not in self.exports:
                raise Gap(node, f"{symbol.name} is not among the names the game lends")
            if type_.element.k == "ptr" and not type_.element.g32:
                hint = HINTS.get(symbol.name)
                raise Gap(node, f"{symbol.name} is a table of the port's own pointers, which no script can read" + (f"; {hint}" if hint else ""))
            self.uses_game = True
            return Place(type_, base=E(f'"{symbol.name}"', still=True))
        if self.pointers.flat(symbol):
            self.uses_game = True
            place = Place(type_, base=E(self.name_of(symbol), still=True))
            place.native = True
            return place
        name = self.reference(symbol)
        if symbol in self.boxed:
            name += "[0]"
        still = symbol.local and symbol not in self.boxed and self.assigned.get(symbol, 0) == 0 or type_.k in ("rec", "array") and "." not in name
        return Place(type_, text=name, still=still, string=self.texts.ok(symbol))

    def member(self, node):
        field, base = field_of(node), node.inner[0]
        if field is None:
            raise Gap(node, "a field clang does not tell of")
        if node.d.get("isArrow"):
            if points_to(base.type, HOST):
                return self.host_field(node, field)
            place = self.element(node, base, None)
        else:
            place = self.place(base)
        if place.text is not None:
            if field.rec.union:
                raise Gap(node, "a union in Lua")
            if not field.name:
                return Place(field.type, text=place.text)
            found = Place(field.type, text=f"{place.text}.{self.field_key(field)}", string=self.texts.ok(self.texts.key(node)))
            found.bits = field.bits
            return found
        return self.field_place(place, field)

    def field_place(self, place, field):
        """A field of a structure that is in memory."""
        inner = Place(field.type, base=place.base, terms=place.terms + [self.offset(field)])
        inner.native = False
        inner.bits, inner.first_bit = field.bits, field.first_bit
        if field.bits:  # clang counts the bit from the byte it is in
            width = field.type.w * 8
            inner.first_bit += (field.offset % (width // 8)) * 8
            if inner.first_bit + field.bits > width:
                raise Gap(None, f"{field.rec.name}.{field.name}: bits that go on into the next word")
            inner.terms[-1] = field.offset - field.offset % (width // 8)
        return inner

    def host_field(self, node, field):
        names = {"api": "yfm.api", "id": "yfm.id"}
        if field.name not in names:
            raise Gap(node, f"host->{field.name}: a script is not told")
        return Place(field.type, text=names[field.name], still=True, string=field.name == "id")

    def element(self, node, base, index):
        """base[index], *base."""
        form, element = self.form_of(base), base.type.to
        if form == "picture":
            raise Gap(node, "the pixels of a picture: a script draws one, or makes it whole with yfm.draw.image(w, h, pixels)")
        at, constant_ = None, 0
        decayed = peel(base)
        if form != "address" and is_cast(decayed) and decayed.d["castKind"] == "ArrayToPointerDecay" and peel(decayed.inner[0]).kind != "StringLiteral":
            makers = [lambda: self.read(self.place(decayed.inner[0]), decayed.inner[0])]  # an array by its name, whatever else points into it
            form = "array"
        else:
            makers = [lambda: self.characters(base) if form != "address" else self.value(base)]
        if index is not None:
            makers.append(lambda: self.integer(index))
        got = self.several(makers)
        p = got[0]
        if index is not None:
            constant_ = constant(index) if re.fullmatch(r"-?\d+", got[1].s) else None
            at = got[1]
        if form == "address":
            place = decayed.kind == "ImplicitCastExpr" and decayed.d["castKind"] == "ArrayToPointerDecay" and peel(decayed.inner[0]).kind != "StringLiteral"
            whole = re.fullmatch(r'game\.address\(("\w+")\)', p.s)
            under_ = self.place(decayed.inner[0]) if place else Place(element, base=E(whole[1], still=True) if whole else p)
            step = self.size(element) if at is not None and constant_ != 0 else 0
            terms = under_.terms + ([constant_ * step if constant_ is not None else times(at, step)] if at is not None else [])
            found = Place(element, base=under_.base, terms=[one for one in terms if one != 0])
            found.native = not place and element.k == "ptr" and not element.g32
            return found
        if form == "table":
            if at is not None and constant_ != 0:
                raise Gap(node, "an index on a pointer to one structure")
            return Place(element, text=p.within(ATOM), whole=True)
        if form == "pair":
            made = re.fullmatch(r"ptr\((.+), (\w+)\)", p.s)
            if not made:
                p = E(self.kept(p, "p"))
            array, first = (made[1], E(made[2])) if made else (f"{p.s}.of", E(f"{p.s}.at"))
            inside = first if at is None or constant_ == 0 else at if first.s == "0" else op("+", first, at)
            return Place(element, text=f"{array}[{inside.s}]")
        text = f"{p.within(ATOM)}[{'0' if at is None else at.s}]"
        return Place(element, text=text, string=self.texts.ok(self.texts.key(node)))

    def kept(self, expression, word):
        """The expression by a name, for one that is used twice."""
        if re.fullmatch(r"[\w.]+", expression.s):
            return expression.s
        name = self.temporary(word)
        self.emit(f"local {name} = {expression.s}")
        return name

    def may_move(self, left):
        """Whether what is run meanwhile may make another place of an lvalue: it reads more than plain locals."""
        for one in walk(left):
            if is_cast(one) and one.d["castKind"] == "LValueToRValue":
                read = self.plain_place(one.inner[0])
                if read is None or not read.local or read.static or read in self.boxed:
                    return True
        return False

    def pinned(self, place):
        """The same place, whatever is run before it is written."""
        if place.text is not None:
            holder, last = split_place(place.text)
            if last and not re.fullmatch(r"\w+", holder) or "(" in holder:
                holder = self.kept_as(E(holder))
            if last.startswith("[") and not re.fullmatch(r"\[\d+\]", last):
                last = f"[{self.kept_as(E(last[1:-1]))}]"
            place.text = holder + last
            return place
        place.base = place.base if place.base.still else E(self.kept_as(place.base), still=True)
        offset = total(place.terms)
        if not offset.still:
            place.terms = [E(self.kept_as(offset), still=True)]
        return place

    def steady(self, place):
        """The same place with nothing in it that would be worked out twice."""
        if place.text is not None:
            holder, last = split_place(place.text)
            if "(" in holder:
                holder = self.kept(E(holder), "of")
            if "(" in last:
                last = f"[{self.kept(E(last[1:-1]), 'at')}]"
            place.text = holder + last
            return place
        if "(" in place.base.s:
            place.base = E(self.kept(place.base, "at"), still=True)
        offset = total(place.terms)
        if "(" in offset.s:
            place.terms = [E(self.kept(offset, "offset"), still=True)]
        return place

    # --- assignments

    def write(self, place, value):
        """The statement that puts a value into a place."""
        type_ = place.type
        if place.text is not None:
            if place.whole and type_.k == "rec":
                self.emit(f"{self.maker('copy', type_.rec)}({value.s}, {place.text})")
            else:
                self.emit(f"{place.text} = {value.s}")
            return
        self.uses_game = True
        offset = total(place.terms).s
        if type_.k == "rec":
            self.emit(f"{self.maker('store', type_.rec)}({place.base.s}, {offset}, {value.s})")
            return
        if place.bits:
            whole = E(f'game.read({place.base.s}, "{self.word(place)}", {offset})')
            mask = (1 << place.bits) - 1
            put = op("&", value, E(hex(mask), still=True))
            put = op("<<", put, number(place.first_bit)) if place.first_bit else put
            value = op("|", op("&", whole, E(f"~{hex(mask << place.first_bit)}", UNARY)), put)
        if self.word(place) == "written" and not place.native:
            raise Gap(None, "a pointer that is not kept as the game keeps them")
        if self.is_wide(type_):
            size = f", {type_.w}" if type_.k == "float" else ""
            self.emit(f"{self.need('write_float' if type_.k == 'float' else 'write64')}({place.base.s}, {offset}, {value.s}{size})")
            return
        self.emit(f'game.write({place.base.s}, "{self.word(place)}", {offset}, {value.s})')

    @does
    def assign(self, node, wanted):
        left, right = node.inner
        left_place = bare(left)
        if points_to(left.type, HOST):
            self.settled.add(node)
            return E("nil")
        if left_place.kind == "MemberExpr" and field_of(left_place) and field_of(left_place).rec.name == MOD and field_of(left_place).name in ("api", "name"):
            self.settled.add(node)
            return E("nil")
        if self.mod_param is not None and left_place.kind == "MemberExpr" and named(left_place.inner[0]) is self.mod_param:
            self.settled.add(node)
            return E("nil")  # it is one of the script's own callbacks
        ended = self.shorten(left, right)
        if ended:
            return E("0")
        type_ = left.type
        if type_.k == "rec" and self.game_place(left) and self.from_game(right):
            to, source = self.place(left), self.place(self.from_game(right))
            self.emit(f"{self.need('copy_bytes')}({self.address_of(to).s}, {self.address_of(source).s}, {self.size(type_)})")
            return E("nil")
        flat = self.game_place(left)
        first = None
        if type_.k == "rec" and node not in self.declares and (self.busy(left) or self.busy(right) and self.may_move(left)):
            first = self.pinned(self.place(left))  # clang works out where a structure goes before what goes there, and a number after it
        low = flat and type_.k == "int" and type_.w <= 4 and not wanted
        if low:
            right_inside = peel(right)
            while is_cast(right_inside) and right_inside.d["castKind"] == "IntegralCast" and right_inside.type.w <= 4 and \
                    right_inside.type.w >= type_.w and peel(right_inside.inner[0]).type.w == 4:
                right_inside = peel(right_inside.inner[0])  # the write itself keeps only the bits it has room for
            value = self.integer(right_inside, True)
        else:
            value = self.kept_value(right, type_, self.texts.key(left) if is_text(type_) else None, left)
        field = field_of(left_place) if left_place.kind == "MemberExpr" else None
        if field is not None and field.bits:
            low_end, high_end = bit_range(field)
            if (not flat or wanted) and not (right.range and low_end <= right.range[0] and right.range[1] <= high_end):
                value = self.narrow(value, type_, field.bits)
        if first is None and not value.still and (self.busy(right) or self.busy(left)) and not self.fixed_place(left_place) and node not in self.declares:
            value = E(self.kept_as(value), still=True, fresh=value.fresh)  # clang works out the right side first
        if node in self.declares:
            self.declare(self.declares[node], value)
            return value
        mark = len(self.out)
        place = first or self.place(left)
        if len(self.out) > mark and not value.still:  # clang works out the right side first
            name = self.temporary()
            self.out.insert(mark, "    " * self.depth + f"local {name} = {value.s}")
            value = E(name, still=True, fresh=value.fresh)
        if type_.k == "rec" and place.text is not None and self.whole_place(left):
            place.whole = True
        if wanted:
            place = self.steady(place)
            if type_.k in ("int", "float", "ptr") and not value.still:
                name = self.temporary()
                self.emit(f"local {name} = {value.s}")
                value = E(name, still=True)
        self.write(place, value)
        return value

    def kept_as(self, value):
        name = self.temporary()
        self.emit(f"local {name} = {value.s}")
        return name

    @staticmethod
    def fixed_place(node):
        """An lvalue that no code run meanwhile can move: a plain variable, a place of an array by its number."""
        while node.kind in WRAPPERS or node.kind == "ArraySubscriptExpr" and constant(node.inner[1]) is not None:
            node = bare(node.inner[0])
            if is_cast(node):
                if node.d["castKind"] != "ArrayToPointerDecay":
                    return False
                node = bare(node.inner[0])
        return node.kind == "DeclRefExpr"

    def game_place(self, node):
        found = self.pointers.nodes.get(peel(node))
        return bool(found) and not hasattr(found[0], "space") and found[0].has("game", "bytes")

    def from_game(self, node):
        """The place in the game's memory that a structure is read from, or None."""
        node = bare(node)
        if is_cast(node) and node.d["castKind"] == "LValueToRValue" and self.game_place(node.inner[0]):
            return node.inner[0]
        return None

    def shorten(self, left, right):
        """text[n] = 0: the text ends there."""
        key = self.texts.first(left, True)
        if key is None or not self.texts.ok(key) or constant(right) != 0:
            return False
        place = bare(left)
        text = self.place(bare(place.inner[0]).inner[0]).text
        index = self.integer(place.inner[1]) if place.kind == "ArraySubscriptExpr" else number(0)
        self.emit(f'{text} = ""' if index.s == "0" else f"{text} = {text}:sub(1, {index.s})")
        return True

    def kept_value(self, node, type_, key=None, place=None):
        """A value to be kept in a place of this type: a structure is copied, unless nobody else has it."""
        if type_.k == "rec":
            value = self.value(node)
            if value.fresh or self.is_fresh(node):
                return value
            if place is not None and self.whole_place(place):
                return value
            if place is not None and self.pointers.nodes.get(peel(place)) and self.game_place(place):
                return value
            symbol = named_place(place) if place is not None else None
            if place is not None and not (symbol and bare(place).kind == "DeclRefExpr" and symbol not in self.boxed):
                return E(f"{self.maker('copy', type_.rec)}({value.s})", fresh=True)
            return E(f"{self.maker('copy', type_.rec)}({value.s})", fresh=True)
        if is_text(type_):
            return self.characters(node, key)
        value = self.value(node)
        return self.numbers(value)

    def whole_place(self, node):
        """Whether an assignment copies into the structure that is there: a pointer may be to it."""
        node = bare(node)
        found = self.pointers.nodes.get(node)
        if found and isinstance(found[0], Group) and found[0].has("pointed"):
            return True
        return node.kind == "UnaryOperator" and self.form_of(node.inner[0]) == "table"

    def is_fresh(self, node):
        """A structure that was just made, or that dies here."""
        node = bare(node)
        if is_cast(node) and node.d["castKind"] == "LValueToRValue":
            node = bare(node.inner[0])
        if node.kind == "ConditionalOperator":
            return all(self.is_fresh(one) for one in node.inner[1:])
        return node.kind in ("CallExpr", "InitListExpr", "CompoundLiteralExpr")

    @does
    def of_CompoundAssignOperator(self, node, low):
        left, right = node.inner
        what = node.d["opcode"][:-1]
        if node.type.k == "ptr":
            amount = self.integer(right)
            if not amount.still and (self.busy(right) or self.busy(left)):
                amount = E(self.kept_as(amount), still=True)
            place = self.steady(self.place(left))
            value = self.moved(left, self.read(place, left), amount, what)
            self.write(place, value)
            return self.read(place, left)
        amount = self.integer(right) if left.type.k == "int" and right.type.k == "int" else self.numbers(self.value(right))
        symbol = self.plain_place(left)
        if not amount.still and (self.busy(right) or self.busy(left)) and not (symbol and symbol.local and not symbol.static and symbol not in self.boxed):
            amount = E(self.kept_as(amount), still=True)  # clang works out the right side first
        amount_still = amount
        place = self.steady(self.place(left))
        old = self.read(place, left)
        within = node.unit.type_of(node.d["computeResultType"]["qualType"])
        before = node.unit.type_of(node.d["computeLHSType"]["qualType"])
        if before.k == "int" and left.type.k == "int" and not before.s and before.w == 4 and limits(left)[0] < 0:
            old = self.narrow(old, before)  # what C makes of it before the two meet
        if before.k == "float" and before.w == 4 and left.type.k == "int":
            old = self.rounded(op("+", old, E("0.0", still=True)), before)
        if within.k == "float":
            value = self.rounded(op(what, old if left.type.k == "float" or before.w == 4 else op("+", old, E("0.0")), amount_still), within)
            if left.type.k == "float" and left.type.w == 4 and within.w == 8:
                value = self.rounded(value, left.type)
            if left.type.k == "int":
                value = self.cut_float(value, left.type)
                if place.bits:
                    value = self.narrow(value, left.type, place.bits)
        else:
            value = self.operate(node, what, old, amount_still, node.d.get("left"), right.range, within)
            raw = node.d.get("raw")
            low, high = limits(left)
            fits = raw is not None and low <= raw[0] and raw[1] <= high
            if left.type.name == "_Bool":
                pass
            elif place.text is None and left.type.w <= 4 and what not in ("/", "%", ">>"):
                fits = True  # the write cuts it
            if not fits:
                if within.w < 8 and within.name != "_Bool" and (left.type.w >= within.w or left.type.name == "_Bool") and \
                        not (raw and within.range[0] <= raw[0] and raw[1] <= within.range[1]) and (left.type.w, left.type.s) != (within.w, within.s):
                    value = self.narrow(value, within)
                value = self.narrow(value, left.type, place.bits)
        self.write(place, value)
        return self.read(place, left)

    @does
    def step(self, node, wanted):
        """++ and --."""
        inner, what = node.inner[0], node.d["opcode"][0]
        place = self.steady(self.place(inner))
        old = self.read(place, inner)
        if inner.type.k == "ptr":
            new = self.moved(inner, old, number(1), what)
        elif inner.type.k == "float":
            new = self.rounded(op(what, old, E("1.0")), inner.type)
        else:
            new = op(what, old, number(1))
            if inner.type.name == "_Bool" or place.text is not None and (node.range is None or "raw" in node.d):
                new = self.narrow(new, inner.type, place.bits)
        if not wanted or not node.d.get("isPostfix"):
            self.write(place, new)
            return self.read(place, inner)
        if self.after is not None and place.text is not None and bare(inner).kind == "DeclRefExpr":
            symbol = bare(inner).unit.symbol(bare(inner))
            root = node
            while root.parent is not None and not (root.parent.kind or "Stmt").endswith("Stmt") and root.parent.kind != "VarDecl":
                root = root.parent
            alone = sum(one.kind == "DeclRefExpr" and one.unit.symbol(one) is symbol for one in walk(root)) == 1
            if symbol.local and symbol not in self.boxed and alone:
                kept, self.out = self.out, []
                self.write(place, new)
                self.after += self.out
                self.out = kept
                return old
        name = self.temporary("old")
        self.emit(f"local {name} = {old.s}")
        self.write(place, new)
        return E(name, still=True)

    # --- structures and arrays

    def maker(self, what, record):
        """The function that makes, copies, loads or stores a structure."""
        for one in ("a union",) if record.union else ():
            raise self.layout(record, f"{record.name or 'a structure'} is {one}: a copy of it in Lua would not be its bytes")
        if (what, record) not in self.maker_names:
            self.maker_names[what, record] = self.made_name(f"{what}_{re.sub(r'[^A-Za-z0-9_]', '_', record.name) or 'record'}")
        name = self.maker_names[what, record]
        if (what, record) not in self.makers:
            self.makers[what, record] = ""
            try:
                text = getattr(self, "make_" + what)(name, record)
            finally:
                del self.makers[what, record]
            self.makers[what, record] = text  # after the ones it uses
        return name

    def field_key(self, field):
        if not field.name:
            raise Gap(None, f"{field.rec.name} has a part without a name")
        return field.name if field.name not in KEYWORDS else field.name + "_"

    def zero(self, type_, node=None, key=None, cell=None):
        """What a place of this type starts with."""
        if type_.k == "int":
            return number(0)
        if type_.k == "float":
            return E("0.0", still=True)
        if type_.k == "ptr":
            cell = cell.find() if cell is not None else None
            space = cell.target.space if cell is not None and cell.target else None
            return number(0) if space is not None and space.has("game", "bytes") else E("nil", still=True)
        if type_.k == "rec":
            return E(f"{self.maker('new', type_.rec)}()", fresh=True)
        if type_.k == "array":
            if is_text(type_) and self.texts.ok(key):
                return E('""', still=True)
            inner = self.zero(type_.to, node, self.texts.elements(key), cell)
            if type_.to.k == "rec":
                inner = E(self.maker("new", type_.to.rec))
            elif type_.to.k == "array":
                inner = E(f"function() return {inner.s} end")
            elif inner.s == "nil":
                return E("{}", fresh=True)
            return E(f"{self.need('array')}({type_.n}, {inner.s})", fresh=True)
        raise Gap(node, "no rule for how this begins")

    def field_zero(self, field):
        index = field.rec.fields.index(field)
        return self.zero(field.type, None, ("field", field.rec.key, index), self.pointers.fields.get((field.rec.key, index)))

    def make_new(self, name, record):
        parts = []
        for field in self.named_fields(record):
            zero = self.field_zero(field)
            if zero.s != "nil":
                parts.append(f"{self.field_key(field)} = {zero.s}")
        return f"local function {name}()\n    return {{{wrapped(parts)}}}\nend"

    def make_copy(self, name, record):
        lines, plain = [], []
        for index, field in enumerate(record.fields):
            if field not in self.named_fields(record):
                continue
            key, type_ = self.field_key(field), field.type
            if type_.k == "rec":
                lines.append(f"    {self.maker('copy', type_.rec)}(from.{key}, to.{key})")
            elif type_.k == "array" and not (is_text(type_) and self.texts.ok(("field", record.key, index))):
                lines += self.copied_array(type_, f"from.{key}", f"to.{key}", "    ", 0)
            else:
                plain.append(key)
        if not lines:
            body = [f"    to = to or {{}}"]
        else:
            body = [f"    to = to or {self.maker('new', record)}()"]
        for at in range(0, len(plain), 6):
            some = plain[at:at + 6]
            body.append(f"    {', '.join('to.' + one for one in some)} = {', '.join('from.' + one for one in some)}")
        return "\n".join([f"local function {name}(from, to)", *body, *lines, "    return to", "end"])

    def copied_array(self, type_, source, target, indent, depth):
        if type_.to.k in ("int", "float", "ptr"):
            return [f"{indent}table.move({source}, 0, {type_.n - 1}, 0, {target})"]
        i = "ijklm"[depth]
        if type_.to.k == "rec":
            inside = [f"{indent}    {self.maker('copy', type_.to.rec)}({source}[{i}], {target}[{i}])"]
        else:
            inside = self.copied_array(type_.to, f"{source}[{i}]", f"{target}[{i}]", indent + "    ", depth + 1)
        return [f"{indent}for {i} = 0, {type_.n - 1} do", *inside, f"{indent}end"]

    def named_fields(self, record):
        return [field for field in record.fields if field.name or not field.bits]

    def make_load(self, name, record):
        self.uses_game = True

        def load(type_, place, target, depth):
            if type_.k == "array":
                i = "ijklm"[depth]
                self.emit(f"for {i} = 0, {type_.n - 1} do")
                self.depth += 1
                load(type_.to, Place(type_.to, base=place.base, terms=place.terms + [times(E(i), self.size(type_.to))]), f"{target}[{i}]", depth + 1)
                self.depth -= 1
                self.emit("end")
            elif type_.k == "rec":
                self.emit(f"{target} = {self.maker('load', type_.rec)}(at, {total(place.terms).s})")
            else:
                self.emit(f"{target} = {self.read(place, None).s}")
        lines = self.each_field(record, lambda field, place: load(field.type, place, f"to.{self.field_key(field)}", 0))
        return "\n".join([f"local function {name}(at, offset)", "    offset = offset or 0", f"    local to = {self.maker('new', record)}()", *lines, "    return to", "end"])

    def each_field(self, record, make):
        """The lines that make() writes for each field of a structure at `at`, `offset`."""
        if record.union:
            raise Gap(None, f"{record.name or 'a structure'} is a union: a copy of it in Lua would not be its bytes")

        def all_of_them():
            kept, self.depth = self.depth, 1
            try:
                for field in self.named_fields(record):
                    if field.type.k == "array" and is_text(field.type) and self.texts.ok(("field", record.key, record.fields.index(field))):
                        raise Gap(None, f"{record.name}.{field.name}: a text that is kept in Lua and in memory")
                    make(field, self.field_place(Place(None, base=E("at"), terms=[E("offset")]), field))
            finally:
                self.depth = kept
        return self.apart(all_of_them)[1]

    def make_store(self, name, record):
        self.uses_game = True

        def store(type_, place, source, depth):
            if type_.k == "array":
                i = "ijklm"[depth]
                self.emit(f"for {i} = 0, {type_.n - 1} do")
                self.depth += 1
                store(type_.to, Place(type_.to, base=place.base, terms=place.terms + [times(E(i), self.size(type_.to))]), f"{source}[{i}]", depth + 1)
                self.depth -= 1
                self.emit("end")
            else:
                self.write(place, E(source))
        lines = self.each_field(record, lambda field, place: store(field.type, place, f"from.{self.field_key(field)}", 0))
        # an address in the place of a table: from the game's memory to the game's memory
        self.need("copy_bytes")
        return "\n".join([f"local function {name}(at, offset, from)",
                          f"    if math.type(from) then return copy_bytes((type(at) == \"string\" and game.address(at) or at) + offset, from, {record.size}) end",
                          *lines, "end"])

    def bit_initial(self, field, value, node):
        """A field of bits begins with what has room in it."""
        if field.bits and not (node.range and bit_range(field)[0] <= node.range[0] and node.range[1] <= bit_range(field)[1]):
            return self.narrow(value, field.type, field.bits)
        return value

    def initial(self, type_, node, key=None, cell=None, row=False):
        """An initialiser's value."""
        self.check(node)
        node = peel(node)
        if node.kind == "ImplicitValueInitExpr":
            return self.zero(type_, node, key, cell)
        if type_.k == "array" and bare(node).kind == "StringLiteral":
            data = literal_bytes(bare(node))
            if self.texts.ok(key):
                return E(quoted(data), still=True)
            return E(f"{self.need('bytes')}({quoted(data)}, {type_.n}{'' if type_.to.s else ', true'})", fresh=True)
        if node.kind != "InitListExpr":
            if type_.k == "ptr" and is_text(type_):
                return self.characters(node, key)
            return self.kept_value(node, type_, key)
        if type_.k == "rec":
            if type_.rec.union:
                raise Gap(node, "a union in Lua")
            given = given_fields(type_, node)
            if len(given) != sum(bool(field.name or not field.bits) for field in type_.rec.fields):
                raise Gap(node, "an initialiser that does not give every field")
            if all(one.kind == "ImplicitValueInitExpr" or field.type.k == "int" and constant_zero(bare(one)) for _, field, one in given):
                return self.zero(type_, node)
            values = self.several([(lambda f=field, o=one, i=index: self.bit_initial(f, self.initial(f.type, o, ("field", type_.rec.key, i),
                                                                                                    self.pointers.of_field(f)), o))
                                   for index, field, one in given])
            parts = [f"{self.field_key(field)} = {value.s}" for (_, field, _), value in zip(given, values) if value.s != "nil"]
            return E(f"{{{wrapped(parts)}}}", fresh=True)
        if type_.k == "array":
            given = list(node.inner)
            if all(one.kind == "ImplicitValueInitExpr" or type_.to.k == "int" and constant_zero(bare(one)) for one in given):
                return self.zero(type_, node, key, cell)
            values = self.several([(lambda o=one: self.initial(type_.to, o, self.texts.elements(key), cell, True)) for one in given])
            texts = [one.s for one in values]
            missing = type_.n - len(texts)
            if missing > 0:
                zero = self.zero(type_.to, node, self.texts.elements(key), cell).s
                if missing > 64:
                    raise Gap(node, f"an array of {type_.n} with its first {len(texts)} given")
                texts += [zero] * missing if zero != "nil" else []
            if not texts:
                return E("{}", fresh=True)
            if any(one == "nil" for one in texts) and type_.to.k != "ptr":
                raise Gap(node, "an array with a hole")
            made = f"{{[0] = {wrapped(texts)}}}"
            return E(f"{self.need('fenced')}({made})" if row and type_.to.k in ("int", "float") else made, fresh=True)
        return self.initial(type_, node.inner[0], key, cell) if node.inner else self.zero(type_, node, key, cell)

    @does_call
    def allocate(self, node, call, element):
        kind, what = callee(call)
        form = self.form_of(node)
        size = self.size(element) if form == "address" else element.size()
        args = arguments(call)
        product = peel(args[0])
        count = None
        if what == "calloc":
            count = args[0] if constant(args[1]) == size else args[1] if constant(args[0]) == size else None
        elif product.kind == "BinaryOperator" and product.d["opcode"] == "*":
            a, b = product.inner
            count = a if constant(b) == size else b if constant(a) == size else None
        if count is not None:
            number_ = self.integer(count)
        else:
            whole = [self.integer(one) for one in args]
            whole = whole[0] if len(whole) == 1 else op("*", *whole)
            if constant(args[0]) is not None and (len(args) == 1 or constant(args[1]) is not None):
                bytes_ = constant(args[0]) * (constant(args[1]) if len(args) > 1 else 1)
                number_ = number(bytes_ // size)
            else:
                number_ = whole if size == 1 else op("//", whole, number(size))
        if form == "address":
            self.uses_game = True
            self.report.note(call, f"{what} of memory that the game reads: from the 64 KiB all scripts share, and given back only when the script ends")
            return E(f"game.buffer({number_.s if size == 1 else op('*', number_, number(size)).s})")
        if form == "table" and element.k == "rec":
            return self.zero(element, node)
        zero = self.maker("new", element.rec) if element.k == "rec" else self.zero(element, node).s
        if element.k == "array":
            zero = f"function() return {zero} end"
        made = E(f"{self.need('array')}({number_.s}, {zero})", fresh=True)
        return E(f"{self.need('ptr')}({made.s}, 0)") if form == "pair" else made

    # --- calls ----------------------------------------------------------------

    @does
    def of_CallExpr(self, node, low):
        kind, what = callee(node)
        self.low = low
        if kind == "host":
            return self.host(node, what)
        if kind == "libc":
            return self.libc(node, what)
        if kind == "own":
            return self.own(node, what)
        if kind == "game":
            return self.game(node, what)
        return self.through(node, what)

    def passed(self, params, nodes):
        """The arguments for functions of the mod's own: `params` their symbols or types."""
        makers = []
        for param, one in zip(params, nodes):
            if points_to(one.type, HOST):
                continue
            type_ = param.type if isinstance(param, Symbol) else param
            key = param if isinstance(param, Symbol) else None
            if type_.k == "rec":
                makers.append(lambda o=one, p=param: self.by_value(o, p))
            elif key is not None and is_read_text(one.type):
                makers.append(lambda o=one, k=key: self.handed_text(o, k))
            else:
                makers.append(lambda o=one, t=type_, k=key: self.kept_value(o, t, k))
        return self.in_clangs_order(makers, [one for one in nodes if not points_to(one.type, HOST)])

    def in_clangs_order(self, makers, nodes):
        """The arguments of a call: a structure that is given by its name is copied last, after what the arguments behind it do."""
        does = [any(self.does_something(part) for part in walk(one)) for one in nodes]
        late = [index for index, one in enumerate(nodes) if one.type.k == "rec" and any(does[index + 1:]) and
                is_cast(peel(one)) and peel(one).d["castKind"] == "LValueToRValue"]
        if not late:
            return self.several(makers)
        for index in late:
            for part in walk(peel(nodes[index]).inner[0]):
                read = self.plain_place(part.inner[0]) if is_cast(part) and part.d["castKind"] == "LValueToRValue" else None
                fixed = read is not None and read.local and not read.static and read not in self.boxed
                if does[index] or is_cast(part) and part.d["castKind"] == "LValueToRValue" and not fixed:
                    raise Gap(nodes[index], "a structure as an argument, from a place that an argument behind it may move")
        rest = [index for index in range(len(makers)) if index not in late]
        given = {index: value if value.still else E(self.kept_as(value), still=True) for index, value in zip(rest, self.several([makers[index] for index in rest]))}
        given.update(zip(late, self.several([makers[index] for index in late])))
        return [given[index] for index in range(len(makers))]

    def handed_text(self, node, param):
        """A text for a function that only reads it, in the form that the function takes."""
        if self.texts.ok(param):
            return self.text(node)
        value, ours = self.value(node), self.form_of(node)
        theirs = self.form(pointer(self.pointers.of_symbol(param)[1]), param.type.to)
        if value.s in ("nil", "0"):
            return E("0" if theirs == "address" else "nil", still=True)
        whole = self.is_string(node)
        if theirs == ours and not whole:
            return value
        if theirs == "address":
            return self.lent(node, value if whole else self.text(node))
        if ours == "array" and not whole:
            array = value
        elif ours == "pair" and not whole and (made := re.fullmatch(r"ptr\((\w+), 0\)", value.s)):
            array = E(made[1])
        else:
            array = E(f"{self.need('bytes')}({value.s if whole else self.text(node).s})")
            if theirs == "pair" and self.may_be_nil(node, value):
                return E(f"{self.need('start')}({array.s})")
        return E(f"{self.need('ptr')}({array.s}, 0)") if theirs == "pair" else array

    def lent(self, node, text, name=None):
        """The address of a text of Lua's. One that is written in the C stays where it is for good, as C's does; for others there are buffers used in turn."""
        self.uses_game = True
        inside = bare(node)
        place = self.pointers.nodes.get(node)
        written = is_cast(inside) and bare(inside.inner[0]).kind == "StringLiteral" or inside.kind == "StringLiteral"
        if written or place and place[0].space.has("literal") and not self.filled_texts(place[0].cell):
            return E(f"{self.need('cstring')}({text.s})")
        self.lent_places += 1
        if name or self.recursive(self.function, True):
            self.report.note(node, f"a text that changes, given to {name or 'a function that may run inside itself'}: it is copied into one of eight buffers used in "
                             "turn, so what is kept of its address shows a later text after eight others")
        return E(f"{self.need('lent')}({self.lent_places}, {text.s})")

    def filled_texts(self, cell):
        """Whether what a pointer points to may be an array of the mod's, and not only texts that are written in the C."""
        cell = cell.find()
        return any(found[1].find() is cell and not (symbol.type.const or symbol.type.k == "ptr") for symbol, found in self.pointers.symbols.items()
                   if symbol.kind == "variable" and is_text(symbol.type) and symbol.type.k == "array") or any(
            group.find() is cell for group in self.pointers.fields.values()) or any(
            node.kind == "CallExpr" and is_text(node.type) and callee(node)[0] != "own" and found and found[0].cell.find() is cell for node, found in self.pointers.nodes.items())

    def by_value(self, node, param):
        """A structure as an argument: a copy where the function may change it, or change the one it was taken from."""
        value = self.value(node)
        if value.fresh or self.is_fresh(node):
            return value
        if isinstance(param, Symbol) and not self.is_written(param.type.rec, self.writes[param.function]) and param not in self.own_writes[param.function] and \
                not self.keeps(param):
            return value
        return E(f"{self.maker('copy', param.type.rec if isinstance(param, Symbol) else param.rec)}({value.s})", fresh=True)

    def look_at_writes(self):
        """What each function writes: the structures and variables it reaches (`writes`, those it calls included), and the locals of its own."""
        self.writes, self.own_writes, self.calls = {}, {}, {}
        self.plain_calls = {one: {callee(node)[1] for node in walk(one.body) if node.kind == "CallExpr" and callee(node)[0] == "own"}
                            for one in self.program.functions()}
        for one in self.program.functions():
            writes, own, calls = set(), set(), set()

            def written(target):
                """A place that is written: by its variable when that is a local, else by all that anybody may know it by."""
                found, local = set(), None
                place = self.pointers.nodes.get(target)
                if place and isinstance(place[0], Group):
                    found.add(place[1].find())
                while target is not None:
                    if target.type is not None and target.type.k == "rec":
                        found.add(target.type.rec)
                    if target.kind == "MemberExpr":
                        found.add(field_of(target).rec)
                        if target.d.get("isArrow"):
                            break
                    elif target.kind == "DeclRefExpr":
                        symbol = target.unit.symbol(target)
                        found.add(symbol)
                        local = symbol if symbol.local else None
                        break
                    elif target.kind != "ArraySubscriptExpr":
                        break
                    target = bare(target.inner[0])
                    if is_cast(target):
                        if target.d["castKind"] != "ArrayToPointerDecay":
                            break
                        target = bare(target.inner[0])
                (own if local else writes).update(found)

            def written_through(pointer_):
                """What a call writes by a pointer it is given."""
                inside = bare(pointer_)
                if is_address(inside) or is_cast(inside) and inside.d["castKind"] == "ArrayToPointerDecay":
                    written(bare(inside.inner[0]))
                    return
                value = self.pointers.nodes.get(pointer_)
                if value and not isinstance(value[0], Group):
                    writes.add(value[0].cell.find())
                if inside.type.k == "ptr" and inside.type.to.k == "rec":
                    writes.add(inside.type.to.rec)
            for node in walk(one.body):
                if node.kind == "BinaryOperator" and node.d["opcode"] == "=" or node.kind == "CompoundAssignOperator" or \
                        node.kind == "UnaryOperator" and node.d["opcode"] in ("++", "--"):
                    written(bare(node.inner[0]))
                elif node.kind == "CallExpr":
                    kind, what = callee(node)
                    if kind == "own":
                        calls.add(what)
                        continue
                    if kind in ("pointer", "game"):
                        calls |= self.ranges.taken
                    for arg in arguments(node):
                        if arg.type.k == "ptr" and not arg.type.to.const and arg.type.to.k != "func":
                            written_through(arg)
            self.writes[one], self.own_writes[one], self.calls[one] = writes, own, calls
        grown = True
        while grown:
            grown = False
            for one, calls in self.calls.items():
                new = set().union(*(self.writes[other] for other in calls)) - self.writes[one] if calls else set()
                if new:
                    self.writes[one] |= new
                    grown = True

    def is_written(self, record, writes):
        """Whether a structure of this type may be among what is written: itself, or any of its fields, however it was reached."""
        if record in writes:
            return True
        for field in record.fields:
            if self.pointers.of_field(field).find() in writes or field.type.element.k == "rec" and self.is_written(field.type.element.rec, writes):
                return True
        return False

    def keeps(self, param):
        """Whether the function hands the structure's own table on: returns it, or keeps it somewhere."""
        for node in walk(param.function.body):
            if node.kind == "DeclRefExpr" and node.unit.symbol(node) is param:
                up = node.parent
                while up is not None and up.kind in ("ParenExpr", "ImplicitCastExpr", "ConstantExpr"):
                    up = up.parent
                if up is None or up.kind != "MemberExpr":
                    if up is not None and up.kind == "CallExpr" or up is not None and up.kind == "VarDecl" or \
                            up is not None and up.kind == "BinaryOperator" and up.d["opcode"] == "=":
                        continue  # those copy it themselves
                    return True
        return False

    def own(self, node, symbol):
        given = node.inner[1:]
        if len(given) != len(symbol.params) and not symbol.type.variadic:
            raise Gap(node, f"{symbol.name} takes {len(symbol.params)} arguments and gets {len(given)}")
        if symbol.type.variadic:  # one that hands its arguments to vsnprintf: the format is made Lua's here, where it is written out
            fixed = len(symbol.params) - 1
            if not symbol.params or not is_text(symbol.params[-1].type) or symbol.params[-1] not in self.formats:
                raise Gap(node, f"{symbol.name} takes any number of arguments, and not for vsnprintf")
            format_, rest = self.formatted(node, given[fixed], given[fixed + 1:])
            given = self.passed(symbol.params[:-1], given[:fixed]) + [E(one) for one in (format_, *rest)]
        else:
            given = self.passed(symbol.params, given)
        return E(f"{self.name_of(symbol)}({', '.join(one.s for one in given)})", fresh=symbol.type.to.k == "rec")

    def through(self, node, called):
        """A call by a pointer to a function."""
        type_ = node.inner[0].type.to
        if self.function_pointer_is_address(node.inner[0]):
            raise Gap(node, "a call of whatever function an address of the game's is; a script calls them by name")
        if len(type_.args) != len(node.inner) - 1 or type_.variadic:
            raise Gap(node, "a call by a pointer that does not say what the function takes")
        makers = [lambda: self.value(node.inner[0])]
        what, *given = self.in_clangs_order(makers + [lambda o=one, t=t: self.by_value(o, t) if t.k == "rec" else self.kept_value(o, t)
                                                      for t, one in zip(type_.args, node.inner[1:]) if not points_to(one.type, HOST)],
                                            [node.inner[0], *(one for one in node.inner[1:] if not points_to(one.type, HOST))])
        return E(f"{what.within(ATOM)}({', '.join(one.s for one in given)})", fresh=type_.to.k == "rec")

    def function_pointer_is_address(self, node):
        found = self.pointers.nodes.get(node)
        return bool(found) and hasattr(found[0], "space") and found[0].space.has("game")

    def reachable(self, node, name):
        if self.exports is not None and name not in self.exports:
            raise Gap(node, f"{name} is not among the names the game lends")

    def callable(self, node, name):
        types = self.functions.get(name)
        if types is None:
            if MODEL_NAMES.search(name):
                raise Gap(node, f"{name}: {MODEL_HINTS.get(name) or DRAWS_ITSELF}")
            hint = HINTS.get(name)
            raise Gap(node, f"{name} is no function that a script can call" + (f"; {hint}" if hint else ""))
        return types

    def game(self, node, name):
        args, low = node.inner[1:], self.low
        if name.startswith("ModelService_") and hasattr(self, "model_" + name[13:]) and (name not in MODEL_HINTS or name in ("ModelService_Sounds", "ModelService_Parts")):
            made = getattr(self, "model_" + name[13:])(node, args[1:])
            self.version = 4
            if name == "ModelService_Owner":
                pass
            elif self.function is self.init or self.init is not None and self.init in self.callers_of(self.function):
                self.report.note(node, f"{name} as the mod is loaded: a script has yfm.model in frame() and in events only, and the script ends here. Call it from frame()")
            elif name in ("ModelService_Draw", "ModelService_Bounds", "ModelService_DrawPicture"):
                self.report.note(None, "yfm.model draws and measures in frame() only: a hook or an event that does it ends the script, where C's draws in the frame under way")
            return made
        if name in TWINS:
            pattern, kinds = TWINS[name]
            if len(kinds) != len(args):
                raise Gap(node, f"{name} with {len(args)} arguments")
            given = self.several([lambda o=one, k=kind: self.text(o) if k == "text" else self.integer(o) for kind, one in zip(kinds, args)])
            if "asked(" in pattern:
                self.need("asked")
            return E(pattern.format(*[one.s for one in given]))
        types = self.callable(node, name)
        if len(args) != len(types) - 1:
            raise Gap(node, f"{name} takes {len(types) - 1} arguments in the game and {len(args)} here")
        makers = []
        again = self.function is not None and self.function in self.inside_hook.get(name, ())
        for one in args:
            if one.type.k in ("rec", "float"):
                raise Gap(node, f"{name} with {'a structure' if one.type.k == 'rec' else 'a float'} for an argument")
            if is_read_text(one.type) and self.form_of(one) != "address":
                makers.append(lambda o=one: self.lent(o, self.text(o), name))
                continue
            makers.append(lambda o=one: self.value(o) if o.type.k == "ptr" else self.integer(o, not again))
        given = self.several(makers)
        self.uses_game = True
        call = E(f"{self.need('call_hooked') if again else 'game.call'}({', '.join([quoted(name.encode())] + [one.s for one in given])})")
        if again:
            self.report.note(node, f"{name} is called from inside its own replacement: that is the replacement again, as in C, but not another mod's on top of it")
        result = node.type
        if result.k == "int":
            gives = {"i": (-1 << 31, (1 << 31) - 1), "h": (-32768, 32767), "H": (0, 65535), "b": (-128, 127), "B": (0, 255)}.get(types[0])
            if gives and not (result.range[0] <= gives[0] and gives[1] <= result.range[1]) and not (low and result.w == 4):
                return self.narrow(call, result)
        return call

    # the port's 3D models: C's calls with 0, or with what is no model, do nothing and answer 0; yfm.model's of a number that is no model
    # are an error, which is let be, but for the 0

    def model_Owner(self, node, args):
        return number(0)

    def model_FreeOwner(self, node, args):
        return E(f"{self.need('model_free_all')}()")

    model_Forget = model_FreeOwner

    def model_End(self, node, args):
        return E("nil")

    def model_Begin(self, node, args):
        self.report.note(node, "a script's drawing is one pass a frame, from the first to the end of frame(): with two in one frame the C mod's "
                               "models would move on twice")
        if self.function is not None and sum(one.kind == "CallExpr" and callee(one)[1] == "ModelService_Begin" for one in walk(self.function.body)) > 1:
            raise Gap(node, "ModelService_Begin more than once in a function")
        view, back = self.several([lambda: self.integer(args[0]), lambda: self.integer(args[1])])
        return E(f"{self.need('model_begin')}({view.s}, {back.s})")

    def model_Load(self, node, args):
        asked = bare_int(args[0])
        if asked.kind != "CallExpr" or callee(asked)[1] != "Cards_ModelId":
            raise Gap(node, "ModelService_Load of a model's number: yfm.model.load(card) takes the card and finds its model itself")
        self.settled.add(asked)  # yfm.model.load does that
        card, star = self.several([lambda: self.integer(asked.inner[1]), lambda: self.integer(args[1])])
        card = E(self.kept(card, "card"))
        return E(f"({card.s} > 0 and yfm.model.load({card.s}, {star.within(COMPARE + 1)} ~= 0 and 2 or 1) or 0)")

    def model_Free(self, node, args):
        model = self.kept(self.integer(args[0]), "model")
        if self.unused(node):
            self.emit(f"if yfm.model.has({model}) then yfm.model.free({model}) end")
            return E("nil")
        raise Gap(node, "what ModelService_Free answers")

    def unused(self, node):
        up, here = node.parent, node
        while up is not None and (up.kind == "ParenExpr" or is_cast(up) and up.d["castKind"] == "ToVoid"):
            up, here = up.parent, up
        if up is not None and up.kind == "BinaryOperator" and up.d["opcode"] == ",":
            return up.inner[0] is here or self.unused(up)
        return up is None or not (up.kind or "").endswith(("Expr", "Operator", "Decl", "Cast")) and up.kind not in ("ReturnStmt", "SwitchStmt") and \
            not (up.kind in ("IfStmt", "WhileStmt", "ForStmt", "DoStmt") and node.type.name != "void" and self.asks_for(up, node))

    @staticmethod
    def asks_for(up, node):
        """Whether the statement asks for the node's value: any place but its bodies and a for's steps."""
        inside = next(index for index, one in enumerate(up.inner) if any(part is node for part in walk(one)))
        return inside == {"IfStmt": 0, "WhileStmt": 0, "ForStmt": 2, "DoStmt": 1}[up.kind]

    def on_model(self, name, *given):
        """A call that C answers with 1 or 0."""
        return E(f"yfm.model.has({given[0].s}) and yfm.model.{name}({', '.join(one.s for one in given)})", AND, True)

    def model_numbers(self, args):
        first, *rest = self.several([lambda o=one: self.integer(o) for one in args])
        return [E(self.kept(first, "model"), still=True), *rest]

    @staticmethod
    def model_row(row):
        return E("\"attack\"") if row.s == "-1" else row if re.fullmatch(r"\d+", row.s) else E(f"{row.within(COMPARE + 1)} == -1 and \"attack\" or {row.within(COMPARE + 1)}", OR)

    def as_number(self, node, call):
        if self.unused(node):
            return self.if_model(call)
        return E(f"{call.s} and 1 or 0", OR)

    def if_model(self, call):
        head, _, rest = call.s.partition(" and ")
        self.emit(f"if {head} then {rest} end")
        return E("nil")

    def model_Play(self, node, args):
        model, row, percent, once = self.model_numbers(args)
        percent = self.held_percent(args[2], percent)
        return self.as_number(node, self.on_model("play", model, self.model_row(row), percent, op("~=", once, number(0))))

    def held_percent(self, node, percent):
        known = node.range or node.type.range
        return percent if 0 <= known[0] and known[1] <= 10000 else E(f"{self.need('hold_to')}({percent.s}, 0, 10000)")

    def model_Seek(self, node, args):
        model, row, frame = self.model_numbers(args)
        return self.as_number(node, self.on_model("seek", model, self.model_row(row), frame))

    def model_Speed(self, node, args):
        model, percent = self.model_numbers(args)
        percent = self.held_percent(args[1], percent)
        if not self.unused(node):
            raise Gap(node, "what ModelService_Speed answers")
        return self.if_model(self.on_model("speed", model, percent))

    def model_Settle(self, node, args):
        if not self.unused(node):
            raise Gap(node, "what ModelService_Settle answers")
        return self.if_model(self.on_model("settle", *self.model_numbers(args)))

    def model_RowFrames(self, node, args):
        model, row = self.model_numbers(args)
        return E(f"({self.on_model('frames', model, self.model_row(row)).s} or 0)")

    def callers_of(self, function):
        """Every function of the mod's that gets to this one by names."""
        found, new = set(), {function}
        while new:
            new = {one for one, calls in self.plain_calls.items() if calls & new} - found
            found |= new
        return found

    def model_struct(self, node, given):
        """A structure of the mod's that a call reads or fills, as its table."""
        if self.form_of(given) == "address":
            raise Gap(node, f"{under(given).rec.name} in the game's memory")
        return self.single(given)

    def not_told(self, node, record, *fields):
        """Fields that yfm.model does not fill: a mod that reads one has to do it another way."""
        for unit in self.program.units:
            for function in self.program.functions():
                for one in walk(function.body):
                    field = field_of(one) if one.kind == "MemberExpr" else None
                    if field is not None and field.rec.name == record and field.name in fields:
                        raise Gap(node, f"{record}.{field.name} is not told to a script")
            break

    def model_Animation(self, node, args):
        model, out = self.several([lambda: self.integer(args[0]), lambda: self.model_struct(node, args[1])])
        return E(f"{self.need('model_animation')}({model.s}, {out.s})")

    def model_Body(self, node, args):
        self.not_told(node, "ModelBody", "parts")
        model, yaw, out = self.several([lambda: self.integer(args[0]), lambda: self.integer(args[1]), lambda: self.model_struct(node, args[2])])
        return E(f"{self.need('model_body')}({model.s}, {yaw.s}, {out.s})")

    def model_Pose(self, node, args):
        return E(f"{self.need('model_pose')}({self.model_struct(node, node.inner[1]).s})")

    def model_drawn(self, node, args, name):
        self.need("model_where")
        makers = [lambda: self.integer(args[0]), lambda: self.model_struct(node, args[1])]
        if not constant_zero(bare_null(args[2])) and not (is_cast(bare_null(args[2])) and bare_null(args[2]).d["castKind"] == "NullToPointer"):
            if bare(args[2]).kind == "ConditionalOperator":
                condition, yes, no = bare(args[2]).inner
                none = bare_null(no)
                if not (constant_zero(none) or is_cast(none) and none.d["castKind"] == "NullToPointer"):
                    raise Gap(node, "where the bounds go")
                makers.append(lambda: E(f"{self.condition(condition).within(COMPARE)} and {self.model_struct(node, yes).s} or nil", OR))
            else:
                makers.append(lambda: self.model_struct(node, args[2]))
        given = self.several(makers)
        return E(f"{self.need('model_drawn')}(yfm.model.{name}, {', '.join(one.s for one in given)})")

    def model_Draw(self, node, args):
        return self.model_drawn(node, args, "draw")

    def model_Bounds(self, node, args):
        return self.model_drawn(node, args, "bounds")

    def model_Project(self, node, args):
        short = c_side.Type("int", 2, True)

        def place(one):
            known = one.range or one.type.range
            return self.integer(one) if -0x8000 <= known[0] and known[1] <= 0x7FFF else self.narrow(self.integer(one), short)  # as an SVECTOR keeps it
        view, x, y, z = self.several([lambda: self.integer(args[0]), *(lambda o=one: place(o) for one in args[1:4])])
        name = '"field"' if view.s == "0" else '"screen"' if view.s == "1" else f'({view.s}) == 0 and "field" or "screen"'
        first = self.filled_in(f"{self.need('model_project')}({name}, {x.s}, {y.s}, {z.s})", args[4:], check=True)
        return E(f"{first} ~= nil", COMPARE, True)

    def model_Picture(self, node, args):
        if any(self.form_of(one) not in ("array", "pair", "address") or under(one).k != "int" for one in args[:2]):
            raise Gap(node, "a picture of this")
        texels, colors, w, h = self.several([lambda: self.value(args[0]), lambda: self.value(args[1]), lambda: self.integer(args[2]), lambda: self.integer(args[3])])
        for one in args[:2]:
            if self.form_of(one) == "address":
                self.uses_game = True
        self.need("packed")
        kinds = [PACKED[under(one).w, under(one).s] for one in args[:2]]
        return E(f'{self.need("model_picture")}({texels.s}, "{kinds[0]}", {colors.s}, "{kinds[1]}", {w.s}, {h.s})')

    def model_DrawPicture(self, node, args):
        self.need("model_where")
        picture, quad = self.several([lambda: self.integer(args[0]), lambda: self.model_struct(node, args[1])])
        return E(f"{self.need('model_quad')}({picture.s}, {quad.s})")

    def model_Effect(self, node, args):
        return E(f"{self.need('model_effect')}({', '.join(one.s for one in self.several([lambda o=one: self.integer(o) for one in args]))})")

    def model_EffectState(self, node, args):
        model, out = self.several([lambda: self.integer(args[0]), lambda: self.model_struct(node, args[1])])
        return E(f"{self.need('model_effect_state')}({model.s}, {out.s})")

    def model_EffectEnd(self, node, args):
        return E("yfm.model.effect_end()")

    def model_list(self, node, given):
        """An array of the mod's structures that a call fills."""
        if self.form_of(given) not in ("array", "pair") or under(given).k != "rec":
            raise Gap(node, "a list of the model service's into this")
        return self.value(given)

    def model_Parts(self, node, args):
        model, pose, out, most = self.several([lambda: self.integer(args[0]), lambda: self.model_struct(node, args[1]), lambda: self.model_list(node, args[2]),
                                               lambda: self.integer(args[3])])
        return E(f"{self.need('model_places')}({model.s}, {pose.s}, {out.s}, {most.s})")

    def model_Sounds(self, node, args):
        if self.form_of(args[1]) not in ("array", "pair") or under(args[1]).k != "rec":
            raise Gap(node, MODEL_HINTS["ModelService_Sounds"])
        model, out, most = self.several([lambda: self.integer(args[0]), lambda: self.model_list(node, args[1]), lambda: self.integer(args[2])])
        return E(f"{self.need('model_sounds')}({model.s}, {out.s}, {most.s})")

    def model_ReadRecord(self, node, args):
        model, first, count = self.several([lambda: self.integer(one) for one in ()] or [lambda o=one: self.integer(o) for one in args[:3]])
        n, text = self.temporary("sectors"), self.temporary("text")
        self.emit(f"local {n}, {text} = {self.need('model_record')}({model.s}, {first.s}, {count.s})")
        self.filled(args[3], text)
        return E(n, still=True)

    # the C library

    def libc(self, node, name):
        args = arguments(node)
        rule = getattr(self, "libc_" + name, None)
        if rule:
            return rule(node, args)
        if name in CTYPE:
            return self.ctype(node, args, name)
        if name in ("sin", "cos", "tan", "asin", "acos", "atan", "exp", "sqrt", "log", "fabs", "floor", "ceil", "log10", "atan2", "pow", "fmod",
                    "sinf", "cosf", "tanf", "expf", "logf", "sqrtf", "fabsf", "floorf", "ceilf", "atan2f", "powf", "fmodf"):
            given = self.several([lambda o=one: self.value(o) for one in args])
            plain = name[:-1] if name.endswith("f") else name
            said = ", ".join(one.s for one in given)
            made = {"fabs": f"math.abs({said})", "log10": f"math.log({said}, 10)", "atan2": f"math.atan({said})"}.get(plain, f"math.{plain}({said})")
            value = E(made)
            if plain == "pow":
                value = E(f"{given[0].within(ATOM)} ^ {given[1].within(ATOM)}", UNARY)
            if plain in ("floor", "ceil"):  # as floats, and -0.0 as C has it
                less = lambda one: E(f"-{one.within(ATOM)}", UNARY)
                value = op("//", given[0], E("1.0", still=True)) if plain == "floor" else less(op("//", less(given[0]), E("1.0", still=True)))
            return self.rounded(value, node.type)
        raise Gap(node, f"{name} of the C library")

    def libc_va_start(self, node, args):
        return E("nil")

    libc_va_end = libc_va_start

    def libc_abs(self, node, args):
        value = self.integer(args[0])
        made = E(f"math.abs({value.s})", still=value.still)
        return self.narrow(made, node.type) if (args[0].range or args[0].type.range)[0] <= node.type.range[0] else made

    libc_labs = libc_abs

    def libc_rand(self, node, args):
        return E("yfm.random()")

    def libc_srand(self, node, args):
        self.effect(args[0])
        self.report.note(node, "srand is left out: what yfm.random gives goes by the game's own seed, which a replay needs, so the numbers are others than C's")
        return E("nil")

    def libc_popcount(self, node, args):
        value, width = self.integer(args[0]), args[0].type.w
        return E(f"{self.need('popcount')}({value.s if width == 8 or (args[0].range or (-1,))[0] >= 0 else op('&', value, E('0xFFFFFFFF', still=True)).s})")

    libc_popcountl = libc_popcountll = libc_popcount

    def libc_free(self, node, args):
        value = self.value(args[0]) if self.form_of(args[0]) == "address" else None
        del value  # Lua frees what nobody has any more; a buffer stays the script's until it ends
        return E("nil")

    def libc_strlen(self, node, args):
        return E("#" + self.text(args[0]).within(ATOM), UNARY)

    def libc_strcmp(self, node, args):
        a, b = self.several([lambda: self.text(args[0]), lambda: self.text(args[1])])
        up = node.parent
        while up is not None and (up.kind == "ParenExpr" or is_cast(up)):
            up = up.parent
        if up is not None and up.kind == "UnaryOperator" and up.d["opcode"] == "!" or up is not None and up.kind == "BinaryOperator" and \
                up.d["opcode"] in ("==", "!=") and any(constant(one) == 0 for one in up.inner):
            return E(f"{a.within(COMPARE + 1)} ~= {b.within(COMPARE + 1)}", COMPARE, True, contrary=f"{a.within(COMPARE + 1)} == {b.within(COMPARE + 1)}")
        return E(f"{self.need('strcmp')}({a.s}, {b.s})")

    def libc_strncmp(self, node, args):
        a, b, n = self.several([lambda: self.text(args[0]), lambda: self.text(args[1]), lambda: self.integer(args[2])])
        n = E(self.kept(n, "n"), still=True) if "(" in n.s else n
        return E(f"{self.need('strcmp')}({a.within(ATOM)}:sub(1, {n.s}), {self.quoted_method(b)}:sub(1, {n.s}))")

    def as_char(self, node):
        """The int that a function of C's makes a char of."""
        value, known = self.integer(node), node.range or node.type.range
        return value if -128 <= known[0] and known[1] <= 127 else self.narrow(value, c_side.Type("int", 1, True))

    @staticmethod
    def quoted_method(text):
        return f"({text.s})" if text.s.startswith('"') else text.within(ATOM)

    def libc_strchr(self, node, args):
        p, char = self.several([lambda: self.characters(args[0]), lambda: self.as_char(args[1])])
        if self.form_of(args[0]) == "address":
            return self.found_at(p, char, "false")
        return E(f"{self.need('strchr')}({p.s}, {char.s})")

    def found_at(self, p, char, last):
        self.uses_game = True
        return E(f"{self.need('strchr_at')}({p.s}, {char.s}, {last})")

    def libc_strrchr(self, node, args):
        p, char = self.several([lambda: self.characters(args[0]), lambda: self.as_char(args[1])])
        if self.form_of(args[0]) == "address":
            return self.found_at(p, char, "true")
        return E(f"{self.need('strrchr')}({p.s}, {char.s})")

    def libc_strstr(self, node, args):
        p, text = self.several([lambda: self.characters(args[0]), lambda: self.text(args[1])])
        if self.form_of(args[0]) == "address":
            self.uses_game = True
            return E(f"{self.need('strstr_at')}({p.s}, {text.s})")
        return E(f"{self.need('strstr')}({p.s}, {text.s})")

    def libc_memcmp(self, node, args):
        a, b = under(args[0]), under(args[1])
        if "address" in (self.form_of(args[0]), self.form_of(args[1])) or a.k != "int" or not alike(a, b):
            raise Gap(node, "memcmp of structures, which looks at the bytes between the fields as well: compare the fields that count, one by one" if "rec" in (a.k, b.k) else
                      "memcmp of two kinds of things: compare them in a loop")
        up = node.parent
        while up is not None and (up.kind == "ParenExpr" or is_cast(up)):
            up = up.parent
        asks = up is not None and (up.kind == "UnaryOperator" and up.d["opcode"] == "!" or up.kind == "BinaryOperator" and
                                   (up.d["opcode"] in ("&&", "||") or up.d["opcode"] in ("==", "!=") and any(constant(one) == 0 for one in up.inner)) or up.kind == "IfStmt")
        if a.w != 1 and not asks:
            raise Gap(node, "which of two arrays memcmp puts first, by the bytes of bigger numbers")
        x, y = self.several([lambda: self.value(args[0]), lambda: self.value(args[1])])
        return E(f"{self.need('memcmp')}({x.s}, {y.s}, {self.count_of(node, args[2], a).s})")

    def libc_atoi(self, node, args):
        return E(f"({self.need('strtol')}({self.text(args[0]).s}, 10))")

    def libc_strtol(self, node, args):
        text = self.text(args[0])
        base = self.integer(args[2])
        self.need("strtol")
        if constant_zero(bare(args[1])) or bare_null(args[1]).kind == "ImplicitCastExpr" and bare_null(args[1]).d["castKind"] == "NullToPointer":
            return E(f"(strtol({text.s}, {base.s}))")
        n, count = self.temporary("n"), self.temporary("length")
        source = self.value(args[0]) if not self.is_string(args[0]) else None
        if source is None:
            raise Gap(node, "where strtol stopped in a text")
        self.emit(f"local {n}, {count} = strtol({text.s}, {base.s})")
        place = self.place(bare(args[1]).inner[0])
        form = self.form_of(args[0])
        made = re.fullmatch(r"ptr\((.+), 0\)", source.s)
        self.write(place, E(f"{self.need('ptr')}({source.s if form != 'pair' else made[1]}, {count})") if form != "pair" or made else
                   E(f"{self.need('add')}({source.s}, {count})"))
        return E(n, still=True)

    libc_strtoul = libc_strtol

    def ctype(self, node, args, name):
        c = E(self.kept(self.integer(args[0]), "c"))
        s = c.s
        digit, upper, lower = f"{s} >= 48 and {s} <= 57", f"{s} >= 65 and {s} <= 90", f"{s} >= 97 and {s} <= 122"
        tests = {"isdigit": digit, "isupper": upper, "islower": lower, "isalpha": f"{upper} or {lower}", "isalnum": f"{digit} or {upper} or {lower}",
                 "isxdigit": f"{digit} or {s} >= 65 and {s} <= 70 or {s} >= 97 and {s} <= 102", "isspace": f"{s} == 32 or {s} >= 9 and {s} <= 13",
                 "isprint": f"{s} >= 32 and {s} < 127",
                 "ispunct": f"{s} > 32 and {s} < 127 and not ({digit} or {upper} or {lower})"}
        if name == "toupper":
            return E(f"{lower} and {s} - 32 or {s}", OR)
        if name == "tolower":
            return E(f"{upper} and {s} + 32 or {s}", OR)
        return E(tests[name], OR if " or " in tests[name] and name != "ispunct" else AND, True)

    def formatted(self, node, format_node, given):
        """What printf's format and its arguments make: ('"%d cards"', ["n"])."""
        literal = bare(format_node)
        if is_cast(literal):
            literal = bare(literal.inner[0])
        if literal.kind == "ConditionalOperator":  # one of two that take the same
            condition = self.condition(literal.inner[0])
            condition = condition if condition.still else E(self.kept_as(condition), still=True)
            (one, first), (other, second) = (self.formatted(node, side, given) for side in literal.inner[1:])
            if first != second or any(MARKS.search(text) for text in first):
                raise Gap(node, "one of two formats that take different things")
            return f"({condition.within(AND)} and {one} or {other})", first
        if literal.kind != "StringLiteral":
            raise Gap(node, "a format that is not written out where it is used")
        text, out, makers, stars, at, index = literal_bytes(literal).decode("utf-8", "surrogateescape"), [], [], [], 0, 0
        for spec in re.finditer(r"%([-+ #0]*)(\*|\d*)(?:\.(\*|\d*))?(hh|h|ll|l|z|j|t)?([a-zA-Z%])", text):
            out.append(text[at:spec.start()])
            at = spec.end()
            flags, width, precision, length, letter = spec.groups()
            if precision == "*" and letter == "s" and width != "*" and index + 1 < len(given) and is_text(given[index + 1].type):  # so many of its letters
                many, text_ = given[index], given[index + 1]
                index += 2

                def first(many=many, text_=text_):
                    n, s = self.several([lambda: self.integer(many), lambda: self.printed_text(text_)])
                    return E(f"{self.need('first_of')}({s.s}, {n.s})")
                makers.append(first)
                out.append(f"%{'-' if '-' in flags else ''}{width}s")
                continue
            for which, given_ in (("width", width), ("precision", precision)):
                if given_ == "*" and index < len(given) and given[index].type.k == "int":  # a number among the arguments
                    known = given[index].range or given[index].type.range
                    if known[0] < (-99 if which == "width" else 0) or known[1] > 99:
                        raise Gap(node, f"the format {spec[0]} with a {which} that may be below {'-99' if which == 'width' else '0'} or above 99")
                    makers.append(lambda o=given[index]: self.integer(o))
                    stars.append(len(makers) - 1)
                    mark = f"\0{stars[-1]}\0"
                    width, precision = (mark, precision) if which == "width" else (width, mark)
                    index += 1
            if letter == "%":
                out.append("%%")
                continue
            if "*" in (width, precision or "") or any(len(one or "") > 2 and "\0" not in one for one in (width, precision)) or letter not in "diuxXocsfgeEG" or index >= len(given):
                raise Gap(node, f"the format {spec[0]}")
            one = given[index]
            index += 1
            if letter == "s" and one.type.k == "ptr" and one.type.to.k == "int" and one.type.to.w == 1:
                makers.append(lambda o=one: self.printed_text(o))
            elif letter in "diuxXoc" and one.type.k == "int":
                width_ = {"hh": 1, "h": 2, None: 4}.get(length, 8) if letter != "c" else 1
                if (one.type.w == 8) != (width_ == 8):
                    raise Gap(node, f"the format {spec[0]} with a number of {one.type.w * 8} bits")
                makers.append(lambda o=one, w=width_, s=letter in "di": self.printed_number(node, o, w, s))
            elif letter in "feEgG" and one.type.k == "float" and length in (None, "l"):
                makers.append(lambda o=one: self.value(o))
            else:
                raise Gap(node, f"the format {spec[0]} with this argument")
            letter = "d" if letter in "iu" else letter
            if letter == "c" and precision is not None:
                raise Gap(node, f"the format {spec[0]}")
            flags = "".join(one for one in dict.fromkeys(flags) if one in {"d": "-+0 ", "x": "-#0", "X": "-#0", "o": "-#0", "c": "-", "s": "-"}.get(letter, "-+#0 ")
                            and not (spec[5] == "u" and one in "+ "))
            out.append(f"%{flags}{width}{'' if precision is None else '.' + precision}{letter}")
        out.append(text[at:])
        values = [one.within(JOIN + 1) if index in stars else one.s for index, one in enumerate(self.several(makers))]
        parts = re.split(r"\0(\d+)\0", "".join(out))
        parts = [values[int(one)] if index % 2 else quoted(one.encode("utf-8", "surrogateescape")) for index, one in enumerate(parts)]
        return " .. ".join(parts), [one for index, one in enumerate(values) if index not in stars]

    def printed_text(self, node):
        value = self.text(node)
        return E(f'{value.within(OR)} or "(null)"', OR) if self.may_be_nil(node, value) else value

    def printed_number(self, node, one, width, signed):
        """An argument of printf as its letters read it: so many of its bits, with a sign or not."""
        value, known = self.integer(one), one.range or one.type.range
        if width == 8:
            if not signed and known[0] < 0 or known[1] > 0x7FFFFFFFFFFFFFFF:
                raise Gap(node, "a number of 64 bits without a sign in a text")
            return value
        asked = c_side.Type("int", width, signed)
        return value if asked.range[0] <= known[0] and known[1] <= asked.range[1] else self.narrow(value, asked)

    def string_of(self, node, format_node, given):
        format_, values = self.formatted(node, format_node, given)
        if not values and "%" not in format_:
            return E(format_, still=True)
        if format_ == '"%s"':
            return E(values[0], OR if values[0].endswith(' or "(null)"') else ATOM)
        return E(f"string.format({', '.join([format_, *values])})")

    def target_key(self, node):
        """The text that snprintf and the like fill, when it is a Lua string."""
        inside = bare(node)
        if is_cast(inside) and inside.d["castKind"] == "ArrayToPointerDecay":
            key = self.texts.key(inside.inner[0])
            if self.texts.ok(key):
                return self.place(inside.inner[0]).text
        return None

    def libc_vsnprintf(self, node, args):
        symbol = named(args[2])
        if symbol not in self.formats:
            raise Gap(node, "vsnprintf of another format than its function's own")
        return self.libc_snprintf(node, args, E(f"string.format({self.name_of(symbol)}, ...)"))

    def libc_snprintf(self, node, args, text=None):
        size = self.integer(args[1])
        text = text or self.string_of(node, args[2], args[3:])
        whole = self.target_key(args[0])
        whole_text = text.within(ATOM)
        if whole is not None and "%c" in re.sub(r"%[-0-9.]*c", "%c", text.s):  # a character that is 0 ends it
            text = E(self.kept(text, "text"))
            whole_text = f"{text.s}:match(\"^[^\\0]*\")"
        if whole is None:
            to = self.value(args[0])
            if self.form_of(args[0]) == "address":
                self.uses_game = True
                return E(f"{self.need('put_at')}({to.s}, {size.s}, {text.s})")
            return E(f"{self.need('put')}({to.s}, {size.s}, {text.s})")
        wanted = not self.is_statement(node)
        if wanted and whole_text == text.within(ATOM):
            text = E(self.kept(text, "text"))
            whole_text = text.s
        if size.s.isdigit() and int(size.s) > 0:
            self.emit(f"{whole} = {self.cut(E(whole_text), str(int(size.s) - 1))}")
        else:
            self.emit(f"{whole} = {self.need('snprintf_cut')}({whole}, {whole_text}, {size.s})")
        return E("#" + text.within(ATOM), UNARY) if wanted else E("nil")

    @staticmethod
    def cut(text, keep):
        if text.s.startswith('"') and "\\" not in text.s and keep.isdigit() and len(text.s) - 2 <= int(keep):
            return text.s
        return f"({text.s}):sub(1, {keep})" if text.s.startswith('"') else f"{text.within(ATOM)}:sub(1, {keep})"

    def is_statement(self, node):
        up = node.parent
        while up is not None and (up.kind == "ParenExpr" or is_cast(up) and up.d["castKind"] == "ToVoid"):
            up = up.parent
        return up is None or up.kind.endswith("Stmt") and not (up.kind == "ReturnStmt" or up.kind in ("IfStmt", "WhileStmt", "DoStmt", "ForStmt") and
                                                               self.asks_for(up, node))

    @staticmethod
    def is_condition(statement, node):
        index = {"IfStmt": 0, "WhileStmt": 0, "DoStmt": 1, "ForStmt": 2, "SwitchStmt": 0}[statement.kind]
        return any(one is node for one in walk(statement.inner[index]))

    def libc_strcpy(self, node, args):
        text, whole = self.text(args[1]), self.target_key(args[0])
        if whole is not None:
            self.emit(f"{whole} = {text.s}")
            return E(whole)
        to, at = self.value(args[0]), self.form_of(args[0]) == "address"
        self.uses_game = self.uses_game or at
        if not self.is_statement(node):
            to = E(self.kept(to, "to"), still=True)
        self.emit(f"{self.need('put_at' if at else 'put')}({to.s}, math.maxinteger, {text.s})")
        return to if not self.is_statement(node) else E("nil")

    def libc_strncpy(self, node, args):
        text, size, whole = self.text(args[1]), self.integer(args[2]), self.target_key(args[0])
        if whole is not None:
            self.emit(f"{whole} = {self.cut(text, size.s)}")
            return E(whole)
        to = self.kept(self.value(args[0]), "to")
        if self.form_of(args[0]) == "address":
            self.uses_game = True
            text = self.kept(text, "text")
            self.emit(f"{self.need('fill_bytes')}({to}, 0, {size.s})")
            self.emit(f"{self.need('copy_bytes_of')}({to}, {text}, {size.s})")
            return E(to)
        self.emit(f"{self.need('fill')}({to}, 0, {size.s})")
        text = self.kept(text, "text")
        self.emit(f"{self.need('move')}({to}, {self.need('bytes')}({text}), math.min(#{text}, {size.s}))")
        return E(to)

    def libc_strncat(self, node, args):
        return self.libc_strcat(node, args)

    def libc_strcat(self, node, args):
        whole = self.target_key(args[0])
        if len(args) == 3:  # strncat: no more than so many of them
            text, most = self.several([lambda: self.text(args[1]), lambda: self.integer(args[2])])
            text = E(f"{self.quoted_method(text)}:sub(1, {most.s})")
        else:
            text = self.text(args[1])
        if whole is None:
            to = self.value(args[0])
            self.uses_game = self.uses_game or self.form_of(args[0]) == "address"
            self.emit(f"{self.need('strcat')}({to.s}, {text.s})")
            return to
        self.emit(f"{whole} = {whole} .. {text.within(JOIN)}")
        return E(whole)

    def count_of(self, node, size, element):
        """How many things of `element` a number of bytes is."""
        width = element.size()
        value = constant(size)
        if value is not None:
            if value % width:
                raise Gap(node, f"{value} bytes of things of {width}")
            return number(value // width)
        product = peel(size)
        if product.kind == "BinaryOperator" and product.d["opcode"] == "*":
            a, b = product.inner
            for one, other in ((a, b), (b, a)):
                if constant(other) == width:
                    return self.integer(one)
        if width != 1:
            raise Gap(node, f"a number of bytes that is not written as so many things of {width}")
        return self.integer(size)

    def libc_memcpy(self, node, args):
        to, source = args[0], args[1]
        element = under(to) if under(to).k != "void" else under(source)
        a, b = self.form_of(to), self.form_of(source)
        if a == "address" and b == "address":
            x, y, n = self.several([lambda: self.value(to), lambda: self.value(source), lambda: self.integer(args[2])])
            self.uses_game = True
            return E(f"{self.need('copy_bytes')}({x.s}, {y.s}, {n.s})")
        if element.k == "void" or not alike(under(to), under(source)):
            raise Gap(node, "memcpy between two kinds of things")
        if element.k == "array" or under(source).k == "array":
            if element.k != "array" or under(source).k != "array" or element.size() != under(source).size() or element.to.k == "ptr":
                raise Gap(node, "memcpy of rows of an array of rows")
            if "address" in (a, b):
                if element.to.k != "int":
                    raise Gap(node, "memcpy of rows of an array of rows between Lua and the game")
                self.uses_game = True
                x, y = self.several([lambda: self.value(to), lambda: self.value(source)])
                count, i = self.count_of(node, args[2], element), self.temporary("i")
                lua, game_ = (y, x) if a == "address" else (x, y)
                of, first, at = self.temporary("of"), self.temporary("first"), self.temporary("at")
                self.need("place")
                self.emit(f"local {of}, {first} = place({lua.s})")
                self.emit(f"local {at} = {game_.s}")
                row = f"{of}[{first} + {i}]"
                there = f"{at} + {i} * {element.size()}"
                self.emit(f"for {i} = 0, {op('-', count, number(1)).s} do {self.need('to_game' if a == 'address' else 'from_game')}"
                          f"({there + ', ' + row if a == 'address' else row + ', ' + there}, {element.n}, \"{WORDS[element.to.w, element.to.s]}\", {element.to.w}) end")
                return E("nil")
        if element.k == "array" or element.k == "rec" and constant(args[2]) != element.size():
            if "address" in (a, b) or "table" in (a, b):
                raise Gap(node, "memcpy of several structures" + (" between Lua and the game" if "address" in (a, b) else ""))
            self.need("place")
            count = self.count_of(node, args[2], element)
            of, first, source_of, from_, i = (self.temporary(one) for one in ("of", "first", "from", "at", "i"))
            x, y = self.several([lambda: self.value(to), lambda: self.value(source)])
            self.emit(f"local {of}, {first} = place({x.s})")
            self.emit(f"local {source_of}, {from_} = place({y.s})")
            a, b = f"{source_of}[{from_} + {i}]", f"{of}[{first} + {i}]"
            begin, end, by = (self.temporary(one) for one in ("begin", "last", "by"))
            self.emit(f"local {begin}, {end}, {by} = {self.need('steps')}({count.s}, {first}, {from_})")
            self.emit(f"for {i} = {begin}, {end}, {by} do")
            for line in [f"    {self.maker('copy', element.rec)}({a}, {b})"] if element.k == "rec" else self.copied_array(element, a, b, "    ", 0):
                self.emit(line)
            self.emit("end")
            return E("nil")
        if element.k == "rec":
            if a == "address":
                x, y = self.several([lambda: self.value(to), lambda: self.value(source)])
                return E(f"{self.maker('store', element.rec)}({x.s}, 0, {y.s})")
            if b == "address":
                return E(f"{self.maker('copy', element.rec)}({self.maker('load', element.rec)}({self.value(source).s}), {self.value(to).s})")
            x, y = self.several([lambda: self.single(to), lambda: self.single(source)])
            return E(f"{self.maker('copy', element.rec)}({y.s}, {x.s})")
        if element.k != "int" and not (a != "address" and b != "address"):
            raise Gap(node, "memcpy of pointers or floats between Lua and the game")
        source_value = (lambda: self.characters(source))
        x, y = self.several([lambda: self.value(to), source_value])
        count = self.count_of(node, args[2], element)
        if a == "address" or b == "address":
            self.uses_game = True
            helper = self.need("to_game" if a == "address" else "from_game")
            return E(f'{helper}({x.s}, {y.s}, {count.s}, "{WORDS[element.w, element.s]}", {element.w})')
        return E(f"{self.need('move')}({x.s}, {y.s}, {count.s})")

    libc_memmove = libc_memcpy

    def single(self, node):
        """A pointer to one structure, as the structure."""
        form, value = self.form_of(node), self.value(node)
        if form == "table":
            return value
        if form == "array":
            return E(f"{value.within(ATOM)}[0]")
        p = self.kept(value, "p")
        return E(f"{p}.of[{p}.at]")

    def libc_qsort(self, node, args):
        """Things that the function finds equal stay in their order, which C leaves open."""
        array, element = args[0], under(args[0])
        compare = named(args[3])
        if compare is None or not compare.own or self.form_of(array) == "address" or element.k not in ("rec", "int", "float") or constant(args[2]) != element.size():
            raise Gap(node, "qsort of pointers or of things in memory: write the sort yourself, as a loop that moves each thing in front of the ones it goes before, "
                      "or sort an array of their numbers")
        kinds = {self.form(pointer(self.pointers.of_symbol(one)[1]), element) for one in compare.params}
        if kinds != {"table" if element.k == "rec" else "array"}:
            raise Gap(node, "qsort with a function that does more than look at two things")
        if self.form_of(array) == "table":
            raise Gap(node, "qsort from a pointer to one structure")
        given, count = self.several([lambda: self.value(array), lambda: self.integer(args[1])])
        name = self.name_of(compare)
        if element.k == "rec" and self.pointers.nodes[array][0].space.has("pointed"):
            self.report.note(node, "after qsort a pointer to one of the structures follows it to its new place, where C's stays")
        self.report.note(node, "qsort: what the function finds equal stays in its order here. C leaves that open, and its library may put them in another")
        order = name if element.k == "rec" else f"function(a, b) return {name}({{[0] = a}}, {{[0] = b}}) end"
        return E(f"{self.need('sort')}({given.s}, {count.s}, {order})")

    def of_bytes(self, byte, type_):
        """The number whose bytes are all this one, which memset makes."""
        if byte == 0 or type_.k != "int":
            return "0"
        return str(byte & 1) if type_.name == "_Bool" else self.narrow(number(int.from_bytes(bytes([byte & 0xFF]) * type_.w, "little")), type_).s

    def cleared(self, type_, text, value="0"):
        """The lines that put zeros, or another number, everywhere in a place of this type."""
        if type_.k == "rec":
            return [f"{self.maker('copy', type_.rec)}({self.maker('new', type_.rec)}(), {text})"]
        if type_.k == "array" and type_.to.k == "int":
            return [f"{self.need('fill')}({text}, {value}, {type_.n})"]
        if type_.k != "array":
            raise Gap(None, "memset of this")
        i = self.temporary("i")
        return [f"for {i} = 0, {type_.n - 1} do", *("    " + one for one in self.cleared(type_.to, f"{text}[{i}]", value)), "end"]

    def libc_memset(self, node, args):
        to = args[0]
        whole = bare(to)
        if is_cast(whole) and whole.d["castKind"] == "ArrayToPointerDecay" and self.form_of(to) != "address" and constant(args[1]) is not None:
            type_ = bare(whole.inner[0]).type
            if type_.to.k in ("rec", "array") and constant(args[2]) == type_.size() and (constant(args[1]) == 0 or type_.element.k == "int"):
                for line in self.cleared(type_, self.place(whole.inner[0]).text, self.of_bytes(constant(args[1]), type_.element)):
                    self.emit(line)
                return E("nil")
        element = under(to)
        if self.form_of(to) == "address":
            a, value, n = self.several([lambda: self.value(to), lambda: self.integer(args[1]), lambda: self.integer(args[2])])
            self.uses_game = True
            return E(f"{self.need('fill_bytes')}({a.s}, {value.s}, {n.s})")
        if element.k == "rec":
            if constant(args[1]) != 0:
                raise Gap(node, "memset of a structure to another byte than 0: give each field its value")
            source = bare(to)
            whole = constant(args[2])
            if whole == element.size() and self.form_of(to) in ("table", "pair") and not (is_cast(source) and source.d["castKind"] == "ArrayToPointerDecay"):
                return E(f"{self.maker('copy', element.rec)}({self.maker('new', element.rec)}(), {self.single(to).s})")
            count = self.count_of(node, args[2], element)
            if self.form_of(to) == "table":
                raise Gap(node, "memset of several structures")
            self.maker("copy", element.rec)
            self.need("place")
            of, first, i = self.temporary("of"), self.temporary("first"), self.temporary("i")
            value = self.value(to)
            self.emit(f"local {of}, {first} = place({value.s})")
            self.emit(f"for {i} = {first}, {first} + {op('-', count, number(1)).s} do {self.maker('copy', element.rec)}"
                      f"({self.maker('new', element.rec)}(), {of}[{i}]) end")
            return E("nil")
        if is_address(to) and element.k == "array" and element.to.k == "int":  # a row of an array of rows
            count = self.count_of(node, args[2], element.to)
            if constant(args[1]) != 0 or constant(args[2]) is None or constant(args[2]) > element.size():
                raise Gap(node, "memset of this")
            return E(f"{self.need('fill')}({self.place(bare(to).inner[0]).text}, 0, {count.s})")
        if element.k == "int" and element.w != 1 and constant(args[1]) not in (0, None):  # each number is made of the same bytes
            a, count = self.value(to), self.count_of(node, args[2], element)
            return E(f"{self.need('fill')}({a.s}, {self.of_bytes(constant(args[1]), element)}, {count.s})")
        if element.k == "int" and element.w != 1 and element.name != "_Bool" and constant(args[1]) is None:
            a, value = self.several([lambda: self.value(to), lambda: self.integer(args[1])])
            value = self.narrow(op("*", op("&", value, number(255)), E("0x" + "01" * element.w, still=True)), element)
            return E(f"{self.need('fill')}({a.s}, {value.s}, {self.count_of(node, args[2], element).s})")
        if element.k == "array" or element.k != "int" or (constant(args[1]) != 0 and element.w != 1):
            raise Gap(node, "memset of this")
        a, value = self.several([lambda: self.value(to), lambda: self.integer(args[1])])
        count = self.count_of(node, args[2], element)
        if constant(args[1]) != 0:
            value = self.narrow(value, element)
        return E(f"{self.need('fill')}({a.s}, {value.s}, {count.s})")

    # files

    def libc_fgets(self, node, args):
        n, file = self.several([lambda: self.integer(args[1]), lambda: self.value(args[2])])
        self.need("files")
        line = self.temporary("line")
        self.emit(f"local {line} = fgets({n.s}, {file.s})")
        whole = self.target_key(args[0])
        if whole is not None:
            self.emit(f"if {line} then {whole} = {line} end")
        else:
            self.emit(f"if {line} then {self.need('put')}({self.value(args[0]).s}, {n.s}, {line}) end")
        return E(line, still=True)

    def libc_fwrite(self, node, args):
        element = under(args[0])
        if element.k != "int":
            raise Gap(node, "fwrite of what is not plain numbers: put its fields together with string.pack and write that")
        self.need("files")
        whole = self.is_string(args[0])
        source, size, count, file = self.several([lambda: self.text(args[0]) if whole else self.value(args[0]),
                                                  *[lambda o=one: self.integer(o) if o.type.k == "int" else self.value(o) for one in args[1:]]])
        if whole:  # with its 0, where the C may ask for it
            text = source if self.texts.length_of(args[1], args[2], bare(args[0])) else self.with_its_end(source, size, count)
            return E(f"fwrite({text.s}, {size.s}, {count.s}, {file.s})")
        size, count = E(self.kept(size, "size"), still=True), E(self.kept(count, "count"), still=True)
        self.uses_game = self.uses_game or self.form_of(args[0]) == "address"
        if size.s.isdigit() and count.s.isdigit():
            many = number((int(size.s) * int(count.s) + element.w - 1) // element.w)
        elif size.s.isdigit() and int(size.s) % element.w == 0:
            many = count if size.s == str(element.w) else op("*", count, number(int(size.s) // element.w))
        else:
            many = op("*", size, count)
            many = many if element.w == 1 else op("//", op("+", many, number(element.w - 1)), number(element.w))  # fwrite() takes as many bytes of them as it is told
        return E(f'fwrite({self.need("packed")}({source.s}, "{PACKED[element.w, element.s]}", {many.s}), {size.s}, {count.s}, {file.s})')

    @staticmethod
    def with_its_end(text, size, count):
        """A text that is written in the C, with the 0 behind it unless less than that is written."""
        written = re.fullmatch(r'"([^"\\]|\\.)*"', text.s)
        if written and size.s.isdigit() and count.s.isdigit() and int(size.s) * int(count.s) <= len(re.findall(r"\\x..|\\.|[^\\]", text.s[1:-1])) and text.s.isascii():
            return text
        return E(f"{text.within(JOIN)} .. \"\\0\"", JOIN)

    def libc_fread(self, node, args):
        element = under(args[0])
        if element.k != "int":
            raise Gap(node, "fread of what is not plain numbers: read the text and take it apart with string.unpack")
        size, count, file = self.several([lambda o=one: self.integer(o) if o.type.k == "int" else self.value(o) for one in args[1:]])
        self.need("files")
        n, text = self.temporary("n"), self.temporary("text")
        self.emit(f"local {n}, {text} = fread({size.s}, {count.s}, {file.s})")
        self.filled(args[0], text)
        return E(n, still=True)

    def filled(self, node, text):
        """Bytes from outside into memory of the mod's."""
        if self.form_of(node) == "address":
            self.uses_game = True
            self.emit(f"{self.need('copy_text')}({self.value(node).s}, {text})")
            return
        element = under(node)
        if element.k != "int":
            raise Gap(node, "bytes from a file or the disc into structures: take them apart with string.unpack")
        self.emit(f'{self.need("unpack_to")}({self.value(node).s}, {text}, "{PACKED[element.w, element.s]}", {element.w})')

    def libc_fseek(self, node, args):
        file, offset, origin = self.several([lambda: self.value(args[0]), lambda: self.integer(args[1]), lambda: self.integer(args[2])])
        self.need("files")
        return E(f"fseek({file.s}, {offset.s}, {origin.s})")

    def libc_ftell(self, node, args):
        return E(f"{self.value(args[0]).within(ATOM)}.at")

    def libc_fclose(self, node, args):
        self.need("files")
        return E(f"fclose({self.value(args[0]).s})")

    # --- the host's functions

    def host(self, node, name):
        args = arguments(node)
        rule = getattr(self, "host_" + name, None)
        if rule is None:
            raise Gap(node, f"host->{name}: {HOST_GAPS.get(name, 'scripts have nothing like it')}")
        return rule(node, args)

    def plain(self, node, args, call):
        given = self.several([lambda o=one: self.text(o) if is_text(o.type) else self.value(o) if o.type.k == "ptr" else self.integer(o) for one in args])
        return E(f"{call}({', '.join(one.s for one in given)})")

    def filled_in(self, call, outs, check=None):
        """a, b = call: what a host call writes through pointers."""
        places = []
        for one in outs:
            inside = bare_null(one)
            if is_cast(inside) and inside.d["castKind"] == "NullToPointer":
                places.append(None)
            else:
                places.append(self.place(bare(one).inner[0]) if is_address(one) else self.element(one, one, None))
        if check is None and all(one is None or one.text is not None for one in places):
            self.emit(f"{', '.join(one.text if one else '_' for one in places)} = {call}")
            return None
        names = [self.temporary("got") if one is not None or index == 0 else "_" for index, one in enumerate(places)]
        self.emit(f"local {', '.join(names)} = {call}")
        if check:
            self.emit(f"if {names[0]} then")
            self.depth += 1
        for one, name in zip(places, names):
            if one is not None:
                self.write(one, E(name))
        if check:
            self.depth -= 1
            self.emit("end")
        return names[0]

    def host_log(self, node, args):
        format_, values = self.formatted(node, args[0], args[1:])
        if re.search(r"%[-+ #0-9.]*[cEG]", format_.replace("%%", "")):  # yfm.log does not know these, string.format does
            return E(f"yfm.log(\"%s\", string.format({', '.join([format_, *values])}))")
        return E(f"yfm.log({', '.join([format_, *values])})")

    def host_log_enabled(self, node, args):
        return E("yfm.log_enabled()", truth=True)

    def host_applied(self, node, args):
        return number(1)  # a script only runs while its mod is applied

    def host_setting(self, node, args):
        self.fallback(node, args)
        return self.plain(node, args, "yfm.setting")

    def fallback(self, node, args):
        """What the C takes for a setting that the player never changed, to be the new mod.json's default."""
        key, value = bare(args[0]), args[1]
        if is_cast(key):
            literal = bare(key.inner[0])
            if literal.kind == "StringLiteral":
                if constant(value) is None:
                    self.report.note(node, f"the setting {literal_bytes(literal).decode()} has a fallback worked out as it runs; a script gets mod.json's default first")
                else:
                    self.settings.setdefault(literal_bytes(literal).decode("utf-8", "replace"), []).append((constant(value), node))
                return
            symbol = literal.unit.symbol(literal) if literal.kind == "DeclRefExpr" else None
            other = named(value)
            if isinstance(symbol, Symbol) and symbol.param:  # a function that asks for its caller: look at those
                function = symbol.function
                first = function.params.index(symbol)
                second = function.params.index(other) if other in function.params else None
                for one in self.program.functions():
                    for call in walk(one.body):
                        if call.kind == "CallExpr" and callee(call) == ("own", function):
                            given = [bare(call.inner[1 + first]), args[1] if second is None else call.inner[1 + second]]
                            text = bare(given[0].inner[0]) if is_cast(given[0]) else given[0]
                            if text.kind == "StringLiteral" and constant(given[1]) is not None:
                                self.settings.setdefault(literal_bytes(text).decode("utf-8", "replace"), []).append((constant(given[1]), call))
                            else:
                                self.report.note(call, "a setting whose key or fallback is worked out as it runs: compare it with mod.json's default")
                return
        self.report.note(node, "a setting whose key is worked out as it runs: compare its fallback with mod.json's default")

    def host_set_setting(self, node, args):
        return self.plain(node, args, "yfm.set_setting")

    def host_pad(self, node, args):
        return self.plain(node, args, "yfm.input.pad")

    def careful(self, node, args, call):
        """A yfm call that ends the script where C's host says there is nothing."""
        inside = self.plain(node, args, call).s[len(call) + 1:]
        return f"{self.need('asked')}({call}, {inside}"

    def host_limit(self, node, args):
        return E(f"({self.careful(node, args, 'yfm.limit')} or -1)")

    def host_card_id(self, node, args):
        return E(f"({self.careful(node, args, 'yfm.cards.find')} or 0)")

    def host_duelist_id(self, node, args):
        return E(f"({self.careful(node, args, 'yfm.duelists.find')} or 0)")

    def host_card_notes(self, node, args):
        return E(self.careful(node, args, "yfm.cards.notes"))

    def host_card_tag(self, node, args):
        id_, key = self.several([lambda: self.integer(args[0]), lambda: self.text(args[1])])
        tag = self.temporary("tag")
        self.emit(f"local {tag} = {self.need('asked')}(yfm.cards.tag, {id_.s}, {key.s})")
        size, to = self.integer(args[3]), self.value(args[2])
        self.emit(f"if {tag} then {self.need('put')}({to.s}, {size.s}, {tag}) end")
        return E(f"({tag} and #{tag} or -1)")

    def host_overlay_size(self, node, args):
        self.filled_in("yfm.draw.size()", args)
        return E("nil")

    def host_overlay_picture(self, node, args):
        self.filled_in("yfm.draw.area()", args)
        return E("nil")

    def host_draw_text(self, node, args):
        return self.plain(node, args, "yfm.draw.text")

    def host_text_width(self, node, args):
        return self.plain(node, args, "yfm.draw.text_width")

    def host_fill(self, node, args):
        return self.plain(node, args, "yfm.draw.fill")

    def host_draw_text_alpha(self, node, args):
        raise Gap(node, "host->draw_text_alpha: yfm.draw.text_px(x, middle, text, px, color, alpha) draws at a size in pixels, 13 for each step of `scale`; compare the picture")

    def host_draw_text_px(self, node, args):
        x, middle, text, color, px, alpha = self.several([lambda o=one: self.text(o) if o.type.k == "ptr" else self.integer(o) for one in args])
        return E(f"yfm.draw.text_px({x.s}, {middle.s}, {text.s}, {px.s}, {color.s}, {alpha.s})")

    def host_text_width_px(self, node, args):
        return self.plain(node, args, "yfm.draw.text_width_px")

    def host_clip(self, node, args):
        return self.plain(node, args, self.need("clip"))

    def host_hide_hud(self, node, args):
        return self.plain(node, args, self.need("hide_hud"))

    def host_mouse(self, node, args):
        self.filled_in("yfm.input.mouse()", args)
        return E("nil")

    def host_pointer(self, node, args):
        first = self.filled_in("yfm.input.pointer()", args, check=True)
        return E(f"{first} ~= nil", COMPARE, True)

    def host_capture_mouse(self, node, args):
        mode = self.integer(args[0])
        if not (args[0].range and 0 <= args[0].range[0] and args[0].range[1] <= 2):
            mode = E(self.kept(mode, "mode"))
            mode = E(f"{mode.s} >= 0 and {mode.s} <= 2 and {mode.s} or 1", OR)
        return E(f"yfm.input.capture({mode.s})")

    def host_wheel(self, node, args):
        return E("yfm.input.wheel()")

    def host_take_wheel(self, node, args):
        return E(f"yfm.input.wheel({self.condition(args[0]).s})")

    def host_text_capture(self, node, args):
        if (args[0].range or args[0].type.range)[1] > 1:
            raise Gap(node, "host->text_capture(2), text alone: yfm.input.typing(true) takes the whole keyboard")
        return E(f"yfm.input.typing({self.condition(args[0]).s})")

    def host_text_key(self, node, args):
        return E(f"{self.need('text_key')}()")

    def host_load_image(self, node, args):
        name = self.text(args[0])
        picture = self.temporary("picture")
        places = [self.place(bare(one).inner[0]) if is_address(one) else self.element(one, one, None) for one in args[1:]]
        w, h = self.temporary("w"), self.temporary("h")
        self.emit(f"local {picture}, {w}, {h} = yfm.draw.load({name.s})")
        self.emit(f"if {picture} then")
        self.depth += 1
        for place, one in zip(places, (w, h)):
            self.write(place, E(one))
        self.depth -= 1
        self.emit("end")
        return E(picture, still=True)

    def host_free_image(self, node, args):
        picture = self.kept(self.value(args[0]), "picture")
        self.emit(f"if {picture} then yfm.draw.free({picture}) end")
        return E("nil")

    def host_draw_image(self, node, args):
        if self.form_of(args[0]) != "picture":
            raise Gap(node, "host->draw_image of pixels made by the mod: yfm.draw.image(w, h, pixels) makes a picture of them")
        self.report.note(node, "a picture is drawn whole: the width and height given to draw_image have to be its own")
        picture, x, y, w, h, alpha = self.several([lambda: self.value(args[0]), *[lambda o=one: self.integer(o) for one in args[3:]]])
        return E(f"{self.need('draw_image')}({picture.s}, {x.s}, {y.s}, {w.s}, {h.s}, {alpha.s})")

    def host_prefetch_image(self, node, args):
        self.report.note(node, "host->prefetch_image is left out: it only saves time, and a script loads its pictures at its top")
        return E("nil")

    def host_picture_only_frame(self, node, args):
        self.report.note(node, "host->picture_only_frame is left out: it only saves time")
        return E("nil")

    def host_sound_add(self, node, args):
        samples_, frames, channels, rate = self.several([lambda: self.value(args[0]), *[lambda o=one: self.integer(o) for one in args[1:]]])
        if self.form_of(args[0]) == "address":
            raise Gap(node, "a sound out of the game's memory")
        return E(f"({self.need('asked')}(yfm.sound.new, {rate.s}, {channels.s}, {self.need('samples')}({samples_.s}, {op('*', frames, channels).s})) or -1)")

    def host_sound_play(self, node, args):
        sound, volume, pan = self.several([lambda o=one: self.integer(o) for one in args])
        for index, (low, high) in ((1, (0, 255)), (2, (-128, 128))):  # yfm ends the script past these, the host holds to them
            known, value = args[index].range or args[index].type.range, (volume, pan)[index - 1]
            if known[0] < low or known[1] > high:
                self.report.note(node, f"host->sound_play with a {('volume', 'pan')[index - 1]} that may be outside {low} to {high}: it is held to those here, and C passes it on")
                value.s, value.bind = f"math.max({low}, math.min({value.s}, {high}))", ATOM
        return E(f"yfm.sound.play({sound.s}, {volume.s}, {pan.s})", truth=True)

    def host_sound_free(self, node, args):
        return self.plain(node, args, "yfm.sound.free")

    def host_open_asset(self, node, args):
        self.need("files")
        return self.plain(node, args, "open_asset")

    def host_open_data(self, node, args):
        self.need("files")
        if not any(one.kind == "CallExpr" and callee(one) == ("libc", "fclose") for function in self.program.functions() for one in walk(function.body)):
            self.report.note(node, "a file that nothing closes: C writes it as the game ends, a script only at fclose")
        return self.plain(node, args, "open_data")

    def host_disc_file_start(self, node, args):
        self.need("disc")
        return self.plain(node, args, "disc_file_start")

    def host_disc_read(self, node, args):
        first, count = self.several([lambda: self.integer(args[0]), lambda: self.integer(args[1])])
        self.need("disc")
        n, text = self.temporary("sectors"), self.temporary("text")
        self.emit(f"local {n}, {text} = disc_read({first.s}, {count.s})")
        self.filled(args[2], text)
        return E(n, still=True)

    def host_register_state(self, node, args):
        symbol = named_place(args[0])
        if symbol is None or symbol.local or not symbol.own:
            raise Gap(node, "host->register_state of this: put what has to be kept into yfm.state")
        if self.state_name not in (None, symbol):
            raise Gap(node, "a second host->register_state: a script has one yfm.state")
        why = self.pointers.flat(symbol)
        if why:
            raise Gap(node, f"{symbol.name} is registered as state, and {why}: yfm.state holds plain values only")
        self.state_name = symbol
        return number(1)  # yfm.state, declared at the top

    def host_hook(self, node, args):
        function, replacement = named(args[0]), args[1]
        if function is None or function.own:
            raise Gap(node, "host->hook of a function that is not named here")
        types = self.functions.get(function.name)
        if types is None:
            raise Gap(node, f"{function.name} is no function of the game's that a script can replace")
        with_ = self.value(replacement)
        symbol = named(replacement)
        if symbol is not None and symbol.own and len(symbol.type.args) != len(types) - 1:
            raise Gap(node, f"{function.name} takes {len(types) - 1} arguments in the game and its replacement {len(symbol.type.args)}")
        if symbol is not None and symbol.own:
            for param, type_ in zip(symbol.params, symbol.type.args):
                if type_.k == "ptr" and not self.pointers.of_symbol(param)[1].find().target.space.has("game", "bytes"):
                    raise Gap(node, f"a mistake of mod_to_lua: {param.name}, which the game gives to {symbol.name}, would be read as a table of the script's")
        self.uses_game = True
        call = E(f"{self.need('hook')}(\"{function.name}\", {with_.s})")
        nothing = bare_null(args[2])
        if is_cast(nothing) and nothing.d["castKind"] == "NullToPointer":
            self.emit(call.s)
        else:
            self.write(self.place(bare(args[2]).inner[0]) if is_address(args[2]) else self.element(args[2], args[2], None), call)
        return number(1)

    def host_subscribe(self, node, args):
        event, function = constant(args[0]), named(args[2])
        if event is None or function is None or not function.own:
            raise Gap(node, "host->subscribe with an event or a function worked out as it runs")
        if event in EVENT_GAPS or EVENTS.get(event) is None:
            raise Gap(node, EVENT_GAPS.get(event, "no event of a script's"))
        name, fields, edited, answer, result = EVENTS[event]
        used, writes, all_of_it = self.event_uses(function), self.event_writes(function), self.event_goes_on(function)
        if all_of_it:
            used, writes = used | set("abc") | {"type", "result"}, writes | set("abc") | {"handled"}
        if event == 14 and "a" in used and not all_of_it:
            raise Gap(node, "the number of a menu's item: a script is told its name, e.item in yfm.on(\"menu\", ...)")
        if event in (11, 12) and "c" in used and not all_of_it:
            raise Gap(node, "a save's sequence: a script is told the slot and its token")
        priority = self.integer(args[1])
        ending = "end)" if priority.s == "0" else f"end, {priority.s})"
        call = self.name_of(function)
        if event == 15 and "c" in used:
            self.need("MONSTER_EVENTS")
        before, after = self.phases(function)
        if name in ("saved", "loaded"):
            before = False
        given = [f"type = {event}"] if "type" in used else []
        for letter, one in zip("abc", fields):
            if letter in used:
                if one is None and all_of_it:
                    continue
                if one is None:
                    raise Gap(node, f"event->{letter} of \"{name}\": a script is not told")
                given.append(f"{letter} = {one}")
        self.need("todo")
        known = lambda table: table
        if all_of_it and (None in fields or result is None):
            known = lambda table: f'setmetatable({table}, {{__index = function(_, name) todo("event->" .. name .. " of \\"{name}\\": a script is not told") end}})'
        if event == 15 and "b" in used:  # only asked for, it ends the script: most handlers look at event->c first
            known = lambda table: (f'setmetatable({table}, {{__index = function()\n        todo("the record of a monster that is not in a zone (event->b)")\n    end}})')
        if before:
            start = {"damage": "e.life", "menu": "-1"}.get(name, "0")
            self.emit(f'yfm.on("{name}", function(e)')
            self.depth += 1
            self.emit("local event = " + known(f"{{{', '.join(['phase = 0', *given, f'result = {start}', 'handled = 0'])}}}"))
            self.emit(f"{call}(event)")
            for letter, one in zip("abc", fields):
                if letter in writes and one is not None:
                    if letter == edited:
                        self.emit(f"{one} = {self.held(node, function, all_of_it, event, name, letter)}")
                    else:
                        if letter in self.event_writes(function):
                            self.report.note(node, f"a script cannot change event->{letter} of \"{name}\": the script ends if it is changed")
                        now = f'rawget(event, "{letter}")' if event == 15 else f"event.{letter}"
                        self.emit(f'if {now} ~= {one} then todo("a script cannot change event->{letter} of \\"{name}\\"") end')
            if "handled" in writes:
                if answer == "event.result":
                    answer = self.held(node, function, all_of_it, event, name, "result")
                self.emit(f"if event.handled ~= 0 then return {answer} end")
            self.depth -= 1
            self.emit(ending)
        if after:
            done = result or "0"
            if result is None and "result" in used and not all_of_it:
                raise Gap(node, f"event->result after \"{name}\": a script is not told")
            self.emit(f'yfm.after("{name}", function(e)')
            self.depth += 1
            self.emit(f"{call}(" + known(f"{{{', '.join(['phase = 1', *given, *([f'result = {done}'] if result is not None or not all_of_it else []), 'handled = 0'])}}}") + ")")
            self.depth -= 1
            self.emit(ending)
        return number(1)

    def held(self, node, function, all_of_it, event, name, letter):
        """What a handler leaves in the event, held to what yfm takes: past it the script would end."""
        top = 65535 if letter == "result" else (1 << 31) - 1
        given = [] if all_of_it else [value for field, value in self.event_values(function) if field == letter]
        low = min((value[0] for value in given), default=-1) if None not in given else -1
        high = max((value[1] for value in given), default=top + 1) if None not in given else top + 1
        if low >= 0 and high <= top:
            return f"event.{letter}"
        value = f"event.{letter}" if high <= top or letter != "result" else f"math.min(event.{letter}, {top})"
        own = event == 1 or event == 13
        self.report.note(node, f"event->{letter} of \"{name}\" is held to 0{' to 65535' if letter == 'result' else ' or more'}: a script ends if it gives another number, " +
                         ("and the game itself holds it to the same" if own else "where C hands it on"))
        return f"math.max(0, {value})"

    def event_values(self, function, seen=None):
        """(the field, the range of what it is given) for each place that writes one of the event's; None for one that is reckoned from what it was."""
        seen = seen if seen is not None else set()
        if function in seen:
            return
        seen.add(function)
        for node in walk(function.body):
            if node.kind == "BinaryOperator" and node.d["opcode"] == "=" or node.kind == "CompoundAssignOperator" or \
                    node.kind == "UnaryOperator" and node.d["opcode"] in ("++", "--", "&"):
                target = bare(node.inner[0])
                if target.kind == "MemberExpr" and field_of(target) and field_of(target).rec.name in (EVENT, ""):
                    given = node.inner[1] if node.kind == "BinaryOperator" else None
                    yield field_of(target).name, (given.range or given.type.range) if given is not None else None
            if node.kind == "CallExpr" and callee(node)[0] == "own":
                yield from self.event_values(callee(node)[1], seen)

    def event_fields(self, function, seen=None):
        """Every use of the event in a function and those it hands it to: (field, whether it is written)."""
        seen = seen if seen is not None else set()
        if function in seen:
            return
        seen.add(function)
        for node in walk(function.body):
            if node.kind == "MemberExpr" and field_of(node) and field_of(node).rec.name in (EVENT, "") and \
                    {one.name for one in field_of(node).rec.fields} >= {"phase", "handled", "result"}:
                up = node.parent
                while up is not None and up.kind == "ParenExpr":
                    up = up.parent
                writes = up is not None and (up.kind == "CompoundAssignOperator" or up.kind == "BinaryOperator" and up.d["opcode"] == "=" or
                                             up.kind == "UnaryOperator" and up.d["opcode"] in ("++", "--", "&")) and any(
                    one is node for one in walk(up.inner[0]))
                yield field_of(node).name, writes, up is not None and up.kind == "BinaryOperator" and up.d["opcode"] == "=" and writes
            if node.kind == "CallExpr" and callee(node)[0] == "own":
                yield from self.event_fields(callee(node)[1], seen)

    def event_uses(self, function):
        return {name for name, _, only_written in self.event_fields(function) if not only_written} | self.event_writes(function)

    def event_writes(self, function):
        return {name for name, writes, _ in self.event_fields(function) if writes}

    def event_goes_on(self, function, seen=()):
        """Whether the event is handed to who knows whom: a function by its pointer, a variable."""
        if function in seen:
            return False
        for node in walk(function.body):
            if node.kind != "DeclRefExpr" or not points_to(node.type, EVENT):
                continue
            up, here = node.parent, node
            while up is not None and (up.kind in WRAPPERS or is_cast(up)):
                up, here = up.parent, up
            if up is not None and up.kind == "CallExpr" and callee(up)[0] == "own":
                if self.event_goes_on(callee(up)[1], (*seen, function)):
                    return True
            elif up is None or up.kind != "MemberExpr" and not (up.kind == "UnaryOperator" and up.d["opcode"] in ("*", "!")) and not (
                    up.kind == "BinaryOperator" and up.d["opcode"] in ("==", "!=", "&&", "||")) and up.kind != "IfStmt":
                return True
        return False

    def phases(self, function):
        """Whether the function does anything before, and after."""
        statements = function.body.inner

        def phase_test(node):
            """The phase that a condition lets through, None when it says nothing of it."""
            node = peel(node)
            if node.kind == "BinaryOperator" and node.d["opcode"] in ("==", "!="):
                left = bare(node.inner[0])
                while is_cast(left):
                    left = bare(left.inner[0])
                if left.kind == "MemberExpr" and field_of(left) and field_of(left).name == "phase" and constant(node.inner[1]) in (0, 1):
                    return constant(node.inner[1]) if node.d["opcode"] == "==" else 1 - constant(node.inner[1])
            if node.kind == "BinaryOperator" and node.d["opcode"] == "&&":
                found = phase_test(node.inner[0])
                return found if found is not None or effects(node.inner[0]) else phase_test(node.inner[1])
            return None

        def refused(node):
            """The phase that `if (...) return;` sends away."""
            node = peel(node)
            if node.kind == "BinaryOperator" and node.d["opcode"] == "||":
                found = refused(node.inner[0])
                return found if found is not None or effects(node.inner[0]) else refused(node.inner[1])
            return phase_test(node) if not (node.kind == "BinaryOperator" and node.d["opcode"] == "&&") else None
        if statements and statements[0].kind == "IfStmt":
            first = statements[0]
            only = phase_test(first.inner[0])
            if len(statements) == 1 and only is not None and len(first.inner) == 2:
                return only == 0, only == 1
            gone = refused(first.inner[0])
            body = first.inner[1]
            body = body.inner[0] if body.kind == "CompoundStmt" and len(body.inner) == 1 else body
            if gone is not None and body.kind == "ReturnStmt":
                return gone != 0, gone != 1
        return True, True

    # --- statements -------------------------------------------------------------

    def guarded(self, node, make, instead):
        """make(), or a todo in its place; `instead` says how the todo is written."""
        mark = len(self.out)
        after, temporaries, depth = self.after, self.temporaries, self.depth
        try:
            return make()
        except Gap as gap:
            del self.out[mark:]
            self.after, self.temporaries, self.depth = after, temporaries, depth
            where = gap.node or node
            line = where.line if where.file == node.file else node.line
            self.gap(node, line, gap.why)
            self.settle(node)
            self.broken.add(self.function)
            return instead(f'{self.need("todo")}({quoted(f"{os.path.basename(node.file)}:{line}: {gap.why}".encode())})')

    def gap(self, node, line, why):
        text = self.program.text(node.file)
        first, last = text.count(b"\n", 0, node.at) + 1, text.count(b"\n", 0, node.end) + 1
        shown = Shown(node.file, line)
        self.report.gap(shown, why, (node.file, first, last))
        self.gap_count += 1
        source = text[node.at:node.end].decode("utf-8", "replace").replace("\r", "").split("\n")
        self.emit("-- C: " + source[0].strip())
        for one in source[1:4]:
            self.emit("--    " + one.strip())
        if len(source) > 4:
            self.emit(f"--    ... ({len(source) - 4} more lines)")

    def said(self, node):
        """The comments up to a place, each on lines of its own."""
        found = self.comments_of(node.file)
        at = self.comment_at.get(node.file, 0)
        while at < len(found) and found[at].at < node.at:
            for line in found[at].lines:
                self.emit(f"-- {line}".rstrip())
            at += 1
        self.comment_at[node.file] = max(at, self.comment_at.get(node.file, 0))

    def comments_of(self, file):
        if file not in self.comments:
            self.comments[file] = c_side.comments(self.program.text(file))
        return self.comments[file]

    def beside(self, node):
        """A comment behind the code, at the end of its line."""
        found, at = self.comments_of(node.file), self.comment_at.get(node.file, 0)
        text = self.program.text(node.file)
        if at < len(found) and found[at].at >= node.end and b"\n" not in text[node.end:found[at].at] and len(found[at].lines) == 1 and self.out and \
                b"{" not in text[node.end:found[at].at] and not self.out[-1].lstrip().startswith("--"):
            self.out[-1] += f"{BESIDE} -- {found[at].lines[0]}"
            self.comment_at[node.file] = at + 1

    def blank(self, before, node):
        """The blank lines between two statements stay one."""
        text = self.program.text(node.file)
        found = [one for one in self.comments_of(node.file) if before.end <= one.at < node.at and one.own_line]
        stop = found[0].at if found else node.at
        if re.search(rb"\n[ \t\r]*\n", text[before.end:stop]) and self.out and self.out[-1].strip():
            self.out.append("")

    def block(self, nodes):
        before, labelled = None, any(one.kind == "LabelStmt" for one in nodes)
        for index, node in enumerate(nodes):
            if node.kind is None:
                continue
            if before is not None and node.file == before.file:
                self.blank(before, node)
            self.said(node)
            self.following = nodes[index + 1:]
            mark = len(self.out)
            self.statement(node)
            if labelled and any(line.startswith("    " * self.depth + "local ") for line in self.out[mark:]):
                first = mark + (node.kind == "LabelStmt")  # a goto may not jump over a local of the tool's
                pad = "    " * self.depth
                self.out[first:] = [pad + "do", *("    " + line if line else line for line in self.out[first:]), pad + "end"]
            if len(self.out) > mark:
                self.beside(node)
            before = node
            if node.kind in ("ReturnStmt", "BreakStmt", "ContinueStmt", "GotoStmt"):
                if not any(one.kind == "LabelStmt" or any(inner.kind == "LabelStmt" for inner in walk(one)) for one in nodes[index + 1:]):
                    for one in nodes[index + 1:]:
                        self.settle(one)
                    return
                if node.kind == "ReturnStmt":
                    last, _, comment = self.out.pop().partition(BESIDE)
                    self.out.append(re.sub(r"^(\s*)(.*)$", r"\1do \2 end", last) + (BESIDE + comment if comment else ""))

    def inside(self, node):
        """A statement as the body of something."""
        self.depth += 1
        self.block(node.inner if node.kind == "CompoundStmt" else [node])
        if node.kind == "CompoundStmt":  # what is said before the brace
            end = Shown(node.file, node.line)
            end.at = node.end - 1
            self.said(end)
        self.depth -= 1

    def statement(self, node):
        mark, after, temporaries, depth, told_ = len(self.out), self.after, self.temporaries, self.depth, len(self.report.gaps)
        self.put_statement(node)
        wrong = self.lost(node, self.out[mark:])
        if wrong:  # as guarded() has it, for what was found only now
            del self.out[mark:]
            self.gap_count -= len(self.report.gaps) - told_
            del self.report.gaps[told_:]  # all of it is one place to do
            self.after, self.temporaries, self.depth = after, temporaries, depth
            self.guarded(node, lambda: self.fail(*wrong), self.emit)

    def put_statement(self, node):
        rule = getattr(self, "do_" + node.kind, None)
        if rule and node in self.refused:
            return self.guarded(node, lambda: self.check(node), self.emit)
        if rule:
            return rule(node)
        if node.kind.endswith("Stmt"):
            return self.guarded(node, lambda: self.fail(node, f"no rule for {node.kind}"), self.emit)
        self.guarded(node, lambda: self.effect(node, True), self.emit)

    @staticmethod
    def fail(node, why):
        raise Gap(node, why)

    def effect(self, node, last=False):
        """An expression for what it does."""
        self.check(node)
        inside = peel(node)
        if is_cast(inside) and inside.d["castKind"] == "ToVoid":
            inside = peel(inside.inner[0])
        kept, self.after = self.after, [] if last else None
        try:
            if inside.kind == "BinaryOperator" and inside.d["opcode"] == "=":
                self.assign(inside, False)
            elif inside.kind == "BinaryOperator" and inside.d["opcode"] == ",":
                self.effect(inside.inner[0])
                self.effect(inside.inner[1])
            elif inside.kind == "UnaryOperator" and inside.d["opcode"] in ("++", "--"):
                self.step(inside, False)
            elif inside.kind == "CompoundAssignOperator":
                self.of_CompoundAssignOperator(inside, False)
            elif inside.kind == "ConditionalOperator":
                self.emit(f"if {self.condition(inside.inner[0]).s} then")
                self.depth += 1
                self.effect(inside.inner[1])
                self.depth -= 1
                self.emit("else")
                self.depth += 1
                self.effect(inside.inner[2])
                self.depth -= 1
                self.emit("end")
            elif inside.kind in ("CallExpr", "ImplicitCastExpr", "CStyleCastExpr", "ParenExpr"):
                value = self.value(inside)
                if re.fullmatch(r"(?:\w+[.:])*\w+\(.*\)", value.s, re.S) and balanced(value.s) and not value.s.startswith("function("):
                    self.emit(value.s)
                elif MARKS.search(value.s):
                    self.emit(f"local _ = {value.s}")
            elif inside.kind == "BinaryOperator" and inside.d["opcode"] in ("&&", "||"):
                self.emit(f"local _ = {self.both(inside).s}")
            else:
                value = self.value(inside)
                if "(" in value.s:
                    self.emit(f"local _ = {value.s}")
            if last:
                self.out += self.after
        finally:
            self.after = kept

    def do_NullStmt(self, node):
        pass

    def do_AttributedStmt(self, node):
        self.block([one for one in node.inner if not one.kind.endswith("Attr")])

    def do_CompoundStmt(self, node):
        self.emit("do")
        self.inside(node)
        self.emit("end")

    def do_ReturnStmt(self, node):
        if not node.inner:
            self.emit("return")
            return
        type_ = self.function.type.to

        def make():
            if type_.k == "rec":
                inner = bare(node.inner[0])
                if is_cast(inner):
                    inner = bare(inner.inner[0])
                symbol = inner.unit.symbol(inner) if inner.kind == "DeclRefExpr" else None
                if isinstance(symbol, Symbol) and symbol.local and not symbol.param and symbol not in self.shares and symbol not in self.boxed and not self.pointers.flat(symbol):
                    value = self.value(node.inner[0])  # it dies here
                else:
                    value = self.kept_value(node.inner[0], type_)
            elif is_text(type_):
                value = self.characters(node.inner[0], ("result", self.function))
            else:
                value = self.integer(node.inner[0])
            self.emit(f"return {value.s}")
        self.guarded(node, make, lambda todo: self.emit(f"return {todo}"))

    def do_DeclStmt(self, node):
        plain = []
        for one in node.inner:
            if one.kind != "VarDecl":
                continue
            symbol = node.unit.by_id[one.d["id"]]
            if symbol.static or not symbol.local:
                continue
            if points_to(symbol.type, HOST) or "va_list" in one.d["type"]["qualType"]:
                continue
            if self.pointers.flat(symbol):
                self.guarded(node, lambda s=symbol: self.start_flat(s), self.emit)
                continue
            if symbol.init is None:
                if symbol in self.loop_only or self.first_statement(symbol, node) is not None and self.hoisted is None:
                    continue
                plain.append(symbol)
                continue
            self.flush(plain)

            def make(s=symbol):
                kept, self.after = self.after, []
                try:
                    if self.can_share(s):
                        self.shares.add(s)
                        value = self.value(s.init)
                    else:
                        value = self.initial(s.type, s.init, s, self.pointers.of_symbol(s)[1])
                    self.declare(s, value)
                    self.out += self.after
                finally:
                    self.after = kept
            self.guarded(node, make, lambda todo, s=symbol: self.declare(s, E(todo)))
        self.flush(plain)

    def can_share(self, symbol):
        """A copy of a structure that nobody can tell from the structure itself: neither changes as long as the function runs."""
        if symbol.type.k != "rec" or symbol in self.boxed or self.is_fresh(symbol.init) or self.game_place(bare(symbol.init).inner[0] if is_cast(
                bare(symbol.init)) else symbol.init):
            return False
        record = symbol.type.rec
        return not self.is_written(record, self.writes[self.function]) and not self.is_written(record, self.own_writes[self.function])

    def flush(self, symbols):
        """Variables that C leaves without a value start at zero."""
        if not symbols:
            return
        values = []
        for symbol in symbols:
            value = self.guarded(symbol.node, lambda s=symbol: self.zero(s.type, s.node, s, self.pointers.of_symbol(s)[1]), E)
            values.append(f"{{[0] = {value.s}}}" if symbol in self.boxed else value.s)
        names = [self.name_of(one) for one in symbols]
        simple = [index for index, one in enumerate(symbols) if one.type.k in ("int", "float", "ptr")]
        if len(simple) == len(symbols):
            while values and values[-1] == "nil":
                values.pop()
            given = f" = {', '.join(values)}" if values else " = nil" if symbols[0] in (self.hoisted or ()) else ""
            self.emit(f"{'' if symbols[0] in (self.hoisted or ()) else 'local '}{', '.join(names)}{given}")
        else:
            for name, value in zip(names, values):
                self.emit(f"{'' if symbols[0] in (self.hoisted or ()) else 'local '}{name} = {value}")
        symbols.clear()

    def declare(self, symbol, value):
        text = f"{{[0] = {value.s}}}" if symbol in self.boxed else value.s
        name = self.name_of(symbol)
        above = symbol in (self.hoisted or ())
        self.emit(f"{'' if above else 'local '}{name}" + (f" = {text}" if text != "nil" or above else ""))

    def start_flat(self, symbol):
        """A variable in memory of its own: what it starts with is written there."""
        if self.recursive(symbol.function, False):
            raise Gap(symbol.node, f"{symbol.name} needs memory of its own at each call ({self.pointers.flat(symbol)}), and {symbol.function.name} calls itself")
        if self.recursive(symbol.function, True):
            self.one_buffer.append(f"{symbol.name} of {symbol.function.name}")
        if symbol.init is None:
            return
        self.uses_game = True
        self.write_initial(Place(symbol.type, base=E(self.name_of(symbol))), symbol.init)

    def write_initial(self, place, node):
        node = peel(node)
        type_ = place.type
        if type_.k == "array" and bare(node).kind == "StringLiteral":
            data = literal_bytes(bare(node))[:type_.n]
            if type_.n - len(data) > 32:
                self.emit(f"{self.need('fill_bytes')}({self.address_of(place).s}, 0, {type_.n})")
            else:
                data = data.ljust(type_.n, bytes(1))  # C clears what the text leaves of it
            if data:
                self.emit(f"{self.need('copy_text')}({self.address_of(place).s}, {quoted(data)})")
            return
        if node.kind == "ImplicitValueInitExpr" and type_.k in ("rec", "array"):
            self.emit(f"{self.need('fill_bytes')}({self.address_of(place).s}, 0, {self.size(type_)})")
        elif node.kind == "InitListExpr" and type_.k == "rec":
            if type_.rec.union or any(field.bits for field in type_.rec.fields):
                self.emit(f"{self.need('fill_bytes')}({self.address_of(place).s}, 0, {self.size(type_)})")
            for _, field, one in given_fields(type_, node):
                self.write_initial(self.field_place(place, field), one)
        elif node.kind == "InitListExpr" and type_.k == "array":
            given = node.inner
            if len(given) < type_.n:
                self.emit(f"{self.need('fill_bytes')}({self.address_of(place).s}, 0, {self.size(type_)})")
            for index, one in enumerate(given):
                self.write_initial(Place(type_.to, base=place.base, terms=place.terms + [index * self.size(type_.to)]), one)
        elif node.kind == "InitListExpr":
            self.write_initial(place, node.inner[0])
        else:
            place.native = type_.k == "ptr" and not type_.g32
            self.write(place, self.kept_value(node, type_) if type_.k != "int" else self.integer(node, True))

    def recursive(self, function, by_the_game):
        """Whether a function may run inside itself: by the mod's own calls, or by any that the game or a pointer could make."""
        calls = self.calls if by_the_game else self.plain_calls
        seen, todo = set(), list(calls.get(function, ()))
        while todo:
            one = todo.pop()
            if one is function:
                return True
            if one not in seen:
                seen.add(one)
                todo += calls.get(one, ())
        return False

    def first_statement(self, symbol, declaration):
        """The later statement of the same block that gives a variable its first value, where it can be declared instead."""
        if symbol in self.first_call:
            return self.first_call[symbol]
        self.first_call[symbol] = None
        if symbol in self.boxed or symbol.type.k in ("rec", "array"):
            return None
        for one in self.following:
            if one in self.good_loops and self.plain_place(peel(one.inner[0]).inner[0]) is symbol:
                continue  # that loop has a variable of its own
            if not any(inner.kind == "DeclRefExpr" and inner.unit.symbol(inner) is symbol for inner in walk(one)):
                if any(inner.kind in ("CaseStmt", "LabelStmt") for inner in walk(one)):
                    return None
                continue
            inside = peel(one.inner[0] if one.kind == "ForStmt" and one.inner[0].kind is not None else one)
            if inside.kind == "BinaryOperator" and inside.d["opcode"] == "=" and bare(inside.inner[0]).kind == "DeclRefExpr" and \
                    inside.inner[0].unit.symbol(bare(inside.inner[0])) is symbol and \
                    not any(inner.kind == "DeclRefExpr" and inner.unit.symbol(inner) is symbol for inner in walk(inside.inner[1])):
                self.first_call[symbol] = inside
                self.declares[inside] = symbol
            return self.first_call[symbol]
        return None

    def do_IfStmt(self, node, word="if"):
        condition = self.guarded(node.inner[0], lambda: self.condition(node.inner[0]), E)
        self.emit(f"{word} {condition.s} then")
        self.inside(node.inner[1])
        if len(node.inner) > 2:
            other = node.inner[2]
            if other.kind == "IfStmt":
                self.said(other)
                (_, wrote) = self.apart(lambda: self.quietly(lambda: self.condition(other.inner[0])))
                if not wrote and not (self.out and self.out[-1].lstrip().startswith("--")):
                    self.do_IfStmt(other, "elseif")
                    return
            self.emit("else")
            self.inside(other)
        self.emit("end")

    def quietly(self, make):
        """make() for what it writes alone: a gap in it is reported when it is made for good."""
        kept = self.temporaries
        try:
            return make()
        except Gap:
            self.emit("--")
            return None
        finally:
            self.temporaries = kept

    # loops

    def do_WhileStmt(self, node):
        self.loop(node, node.inner[0], node.inner[1], None)

    def do_ForStmt(self, node):
        start, _, condition, step, body = node.inner
        counted = self.counted(node)
        if counted:
            symbol, first, last, by = counted
            tail = f", {by}" if by != "1" else ""
            did = "".join(map(self.mark_of, effects(step) + [one for one in effects(start) if one is peel(start)]))
            self.emit(f"for {self.name_of(symbol)} = {first.s}, {last.s}{tail} do{did}")
            self.body(body, None)
            self.emit("end")
            return
        scoped = start.kind == "DeclStmt"
        if scoped:
            self.emit("do")
            self.depth += 1
        if start.kind is not None:
            self.following = []
            self.statement(start)
        self.loop(node, condition if condition.kind is not None else None, body, step if step.kind is not None else None)
        if scoped:
            self.depth -= 1
            self.emit("end")

    def do_DoStmt(self, node):
        body, condition = node.inner
        value, wrote = self.apart(lambda: self.quietly(lambda: self.condition(condition)))
        if value is not None and not wrote and not self.continues(body):
            if value.s == "false":
                self.emit("do")
                if not any(one.kind == "BreakStmt" for one in walk(body)):
                    self.inside(body)
                    self.emit("end")
                    return
                self.out.pop()
            self.loops.append(("loop", None))
            self.emit("repeat")
            self.closed(body)
            self.emit(f"until {negation(value).s}")
            self.loops.pop()
            return
        self.emit("while true do")
        self.body(body, condition, ends=True)
        self.emit("end")

    def loop(self, node, condition, body, step):
        if condition is None:
            self.emit("while true do")
        else:
            value, wrote = self.apart(lambda: self.quietly(lambda: self.condition(condition)))
            if wrote or value is None:
                self.emit("while true do")
                self.depth += 1
                test = self.guarded(condition, lambda: self.condition(condition), E)
                self.emit(f"if {negation(test).s} then break end")
                self.depth -= 1
            else:
                self.emit(f"while {value.s} do")
        self.body(body, step)
        self.emit("end")

    def continues(self, node, top=True):
        """Whether a `continue` of this loop's own is in it."""
        if node.kind == "ContinueStmt":
            return True
        if node.kind in ("WhileStmt", "ForStmt", "DoStmt") and not top:
            return False
        return any(self.continues(one, False) for one in node.inner)

    def body(self, body, step, ends=False):
        """A loop's body and what comes after it at each turn."""
        self.loops.append(("loop", None))
        again = self.continues(body, body.kind not in ("WhileStmt", "ForStmt", "DoStmt"))
        if again and (step is not None or self.ends_in_return(body)):
            self.closed(body, True)
        elif step is not None:
            self.closed(body)
        else:
            self.inside(body)
        self.loops.pop()
        self.depth += 1
        if again:
            self.emit("::continue::")
        if step is not None:
            if ends:
                test = self.guarded(step, lambda: self.condition(step), E)
                self.emit(f"if {negation(test).s} then break end")
            else:
                self.guarded(step, lambda: self.effect(step), self.emit)
        self.depth -= 1

    def closed(self, body, always=False):
        """A body with something after it in the same turn, which must not see the body's own names."""
        mark = len(self.out)
        self.inside(body)
        inner = "    " * (self.depth + 1)
        if always or any(line.startswith(inner + "local ") for line in self.out[mark:]):
            self.out[mark:] = [inner + "do", *("    " + line if line else line for line in self.out[mark:]), inner + "end"]

    def ends_in_return(self, node):
        """Lua has nothing after a `return`, not even a label."""
        if node.kind == "CompoundStmt":
            nodes = [one for one in node.inner if one.kind not in ("NullStmt", None)]
            return bool(nodes) and self.ends_in_return(nodes[-1])
        return node.kind == "ReturnStmt"

    def counted(self, node):
        """A loop that counts: (its variable, the first number, the last, the step), or None."""
        start, _, condition, step, body = node.inner
        start = peel(start) if start.kind is not None else start
        if start.kind == "DeclStmt" and len(start.inner) == 1:
            symbol = node.unit.by_id[start.inner[0].d["id"]]
            first = symbol.init
            if any(one.kind == "UnaryOperator" and one.d["opcode"] == "&" and named_place(one) is symbol for one in walk(body)):
                return None
        elif start.kind == "BinaryOperator" and start.d["opcode"] == "=" and bare(start.inner[0]).kind == "DeclRefExpr":
            symbol, first = node.unit.symbol(bare(start.inner[0])), start.inner[1]
            if node not in self.good_loops:
                return None
        else:
            return None
        parts = self.count_parts(node, symbol)
        if parts is None or first is None:
            return None
        what, limit, by = parts
        (value, last), wrote = self.apart(lambda: (self.quietly(lambda: self.integer(first)), self.quietly(lambda: self.integer(limit))))
        if wrote or value is None or last is None:
            return None
        if what == "<":
            last = number(int(last.s) - 1) if re.fullmatch(r"\d+", last.s) else op("-", last, number(1))
        elif what == ">":
            last = number(int(last.s) + 1) if re.fullmatch(r"-?\d+", last.s) else op("+", last, number(1))
        return symbol, value, last, by

    def count_parts(self, node, symbol):
        """(the comparison, the limit, the step) of a loop that counts with `symbol`, when nothing in it can change either."""
        _, _, condition, step, body = node.inner
        if condition.kind is None or step.kind is None or symbol.type.k != "int" or symbol in self.boxed or self.pointers.flat(symbol) or not symbol.local:
            return None
        condition, step = peel(condition), peel(step)
        if condition.kind != "BinaryOperator" or condition.d["opcode"] not in ("<", "<=", ">", ">="):
            return None
        left, limit = condition.inner
        if self.plain_symbol(left) is not symbol:
            return None
        if step.kind == "UnaryOperator" and step.d["opcode"] in ("++", "--") and self.plain_place(step.inner[0]) is symbol:
            by = 1 if step.d["opcode"] == "++" else -1
        elif step.kind == "CompoundAssignOperator" and step.d["opcode"] in ("+=", "-=") and self.plain_place(step.inner[0]) is symbol and \
                constant(step.inner[1]):
            by = constant(step.inner[1]) * (1 if step.d["opcode"] == "+=" else -1)
        else:
            return None
        if (by > 0) != (condition.d["opcode"][0] == "<"):
            return None
        changed, calls = set(), False
        for one in walk(body):
            target = None
            if one.kind == "BinaryOperator" and one.d["opcode"] == "=" or one.kind == "CompoundAssignOperator" or \
                    one.kind == "UnaryOperator" and one.d["opcode"] in ("++", "--", "&"):
                target = bare(one.inner[0])
            if one.kind in ("LabelStmt", "GotoStmt"):
                return None
            if one.kind == "CallExpr":
                calls = calls or []
                calls.append(one)
                if callee(one) == ("host", "hook") or callee(one)[0] == "host":
                    for arg in one.inner[1:]:
                        if is_address(arg):
                            target = bare(bare(arg).inner[0])
            if target is not None:
                changed.add(target.unit.symbol(target) if target.kind == "DeclRefExpr" else "memory")
        if symbol in changed:
            return None
        for one in walk(limit):
            if one.kind == "CallExpr":
                return None
            if one.kind == "DeclRefExpr" and isinstance(one.unit.symbol(one), Symbol):
                used = one.unit.symbol(one)
                if used in changed or used is symbol or used.kind == "variable" and not used.type.const and \
                        (used in self.boxed and (calls or "memory" in changed) or not used.local and self.may_change(calls, used)):
                    return None
            if one.kind in ("MemberExpr", "ArraySubscriptExpr") and (calls and not self.never_changed(one) or "memory" in changed) or \
                    one.kind == "UnaryOperator" and one.d["opcode"] in ("*", "++", "--"):
                return None
        return condition.d["opcode"][0] if len(condition.d["opcode"]) == 1 else condition.d["opcode"], limit, str(by)

    def may_change(self, calls, symbol):
        """Whether one of these calls may give a variable that is not a local another value."""
        reached = set()
        for one in calls or ():
            kind, what = callee(one)
            reached |= {what} if kind == "own" else self.ranges.taken if kind in ("pointer", "game") else set()
        return bool(calls) and not symbol.own or any(symbol in self.writes[one] for one in reached)

    def never_changed(self, node):
        """A field that no function of the mod writes, by its name or with a structure that it is in, in memory that the game does not have."""
        field = field_of(node) if node.kind == "MemberExpr" else None
        if field is None or self.game_place(node):
            return False
        for function in self.program.functions():
            for one in walk(function.body):
                target = one.inner[0] if one.kind in ("CompoundAssignOperator",) or one.kind == "BinaryOperator" and one.d["opcode"] == "=" or \
                    one.kind == "UnaryOperator" and one.d["opcode"] in ("++", "--", "&") else None
                if target is not None and bare(target).kind == "MemberExpr" and field_of(bare(target)) is field:
                    return False
                if target is not None and one.kind == "BinaryOperator" and holds(bare(target).type, field.rec):
                    return False
                if one.kind == "CallExpr" and callee(one)[0] != "own" and any(
                        arg.type.k == "ptr" and bare(arg).type.k in ("ptr", "array") and not under(arg).const and holds(under(arg), field.rec) for arg in arguments(one)):
                    return False
        return True

    def plain_place(self, node):
        node = bare(node)
        symbol = node.unit.symbol(node) if node.kind == "DeclRefExpr" else None
        return symbol if isinstance(symbol, Symbol) else None

    def plain_symbol(self, node):
        """The variable an expression reads, when C's conversions of it cannot matter."""
        node = peel(node)
        while is_cast(node) and node.d["castKind"] == "IntegralCast" and node.range is not None and "raw" not in node.d:
            node = peel(node.inner[0])
        return self.plain_place(node.inner[0]) if is_cast(node) and node.d["castKind"] == "LValueToRValue" else None

    def find_loops(self, function):
        """The loops that can be Lua's `for`, which has a variable of its own: nobody asks for C's after them."""
        self.loop_only, self.good_loops, loops, uses = set(), set(), {}, {}
        for node in walk(function.body):
            if node.kind == "DeclRefExpr" and isinstance(node.unit.symbol(node), Symbol) and node.unit.symbol(node).local:
                uses.setdefault(node.unit.symbol(node), []).append(node)
            if node.kind == "ForStmt" and node.inner[0].kind is not None:
                start = peel(node.inner[0])
                if start.kind == "BinaryOperator" and start.d["opcode"] == "=" and self.plain_place(start.inner[0]):
                    loops.setdefault(self.plain_place(start.inner[0]), []).append(node)
        for symbol, found in loops.items():
            if symbol not in uses:
                continue  # not a local: anybody may ask for it
            self.live_after = {}
            self.live(function.body, symbol, False, False, False)
            good = {loop for loop in found if not self.live_after.get(loop, True) and self.count_parts(loop, symbol) is not None and
                    not self.reads(loop.inner[0], symbol, False) and self.can_count(loop)}
            self.good_loops |= good
            for one in uses[symbol]:
                while one is not None and one not in good:
                    one = one.parent
                if one is None:
                    break
            else:
                if symbol.init is None and not symbol.param:
                    self.loop_only.add(symbol)

    def reads(self, node, symbol, after):
        """Whether a variable's value is wanted before an expression, when it is or is not after it."""
        inside = peel(node)
        if inside.kind == "BinaryOperator" and inside.d["opcode"] == "=" and self.plain_place(inside.inner[0]) is symbol and \
                not any(self.plain_place(one) is symbol for one in walk(inside.inner[1]) if one.kind == "DeclRefExpr"):
            return False
        return after or any(self.plain_place(one) is symbol for one in walk(inside) if one.kind == "DeclRefExpr")

    def live(self, node, symbol, after, left, again):
        """The same of a statement; `left` and `again`: whether it is wanted where a `break` and a `continue` go."""
        kind = node.kind
        if kind is None or kind == "NullStmt":
            return after
        if kind == "CompoundStmt":
            for one in reversed(node.inner):
                after = self.live(one, symbol, after, left, again)
            return after
        if kind == "IfStmt":
            ways = [self.live(one, symbol, after, left, again) for one in node.inner[1:]]
            return self.reads(node.inner[0], symbol, any(ways) or len(ways) == 1 and after)
        if kind in ("ForStmt", "WhileStmt", "DoStmt"):
            self.live_after[node] = self.live_after.get(node, False) or after
            start = None
            if kind == "ForStmt":
                start, _, condition, step, body = node.inner
            else:
                condition, step, body = (node.inner[0], None, node.inner[1]) if kind == "WhileStmt" else (node.inner[1], None, node.inner[0])
            wanted = False
            for _ in range(3):
                test = self.reads(condition, symbol, wanted or after) if condition.kind is not None else wanted
                turn = self.reads(step, symbol, test) if step is not None and step.kind is not None else test
                inside = self.live(body, symbol, turn, after, turn)
                wanted = wanted or inside
            entry = inside if kind == "DoStmt" else self.reads(condition, symbol, inside or after) if condition.kind is not None else inside
            return self.live(start, symbol, entry, False, False) if start is not None else entry
        if kind == "SwitchStmt":
            wanted, state = after, after
            for one in reversed(node.inner[1].inner):
                state = self.live(one, symbol, state, after, again)
                wanted = wanted or state
            return self.reads(node.inner[0], symbol, wanted)
        if kind in ("CaseStmt", "DefaultStmt"):
            return self.live(node.inner[-1], symbol, after, left, again)
        if kind == "ReturnStmt":
            return bool(node.inner) and self.reads(node.inner[0], symbol, False)
        if kind == "BreakStmt":
            return left
        if kind == "ContinueStmt":
            return again
        if kind == "DeclStmt":
            for one in reversed(node.inner):
                for part in one.inner:
                    after = self.reads(part, symbol, after) if part.type is not None else after
            return after
        if kind.endswith("Stmt"):
            return True
        return self.reads(node, symbol, after)

    def can_count(self, loop):
        """Whether the loop's first number and limit are plain expressions."""
        for part in (loop.inner[0].inner[1], peel(loop.inner[2]).inner[1]):
            kept = self.gap_count
            try:
                _, wrote = self.apart(lambda: self.integer(part))
            except Gap:
                return False
            finally:
                self.gap_count = kept
            if wrote:
                return False
        return True

    def do_BreakStmt(self, node):
        kind, label = self.loops[-1]
        if kind == "loop":
            self.emit("break")
        elif not self.last_of_case(node):
            label["used"] = True
            self.emit(f"goto {label['name']}")

    def last_of_case(self, node):
        """Whether nothing of the case comes after this `break`, so that an if chain ends there by itself."""
        up = node.parent
        while up is not None and up.kind != "SwitchStmt":
            if up.kind in ("WhileStmt", "ForStmt", "DoStmt"):
                return False
            if up.kind == "CompoundStmt" and up.parent.kind != "SwitchStmt" and up.inner[-1] is not node:
                return False
            if up.kind == "CompoundStmt" and up.parent.kind == "SwitchStmt":
                index = up.inner.index(node)
                return self.loops[-1][1]["chain"] and (index + 1 == len(up.inner) or up.inner[index + 1].kind in ("CaseStmt", "DefaultStmt"))
            node, up = up, up.parent
        return False

    def do_ContinueStmt(self, node):
        self.emit("goto continue")

    def do_SwitchStmt(self, node):
        body = node.inner[1]
        sections = []
        for one in body.inner if body.kind == "CompoundStmt" else [body]:
            labels, first = [], one
            while one.kind in ("CaseStmt", "DefaultStmt"):
                labels.append(one)
                one = one.inner[-1]
            if labels and (not sections or sections[-1][1]):
                sections.append([[], [], first])
            if not sections:
                self.guarded(node, lambda: self.fail(node, "something before the first case of a switch"), self.emit)
                return
            sections[-1][0] += labels
            sections[-1][1].append(one)
        chain = all(self.leaves(section[1]) for section in sections[:-1])
        value = self.guarded(node.inner[0], lambda: self.integer(node.inner[0]), E)
        name = value.s if re.fullmatch(r"[\w.]+", value.s) else None
        if name is None:
            name = self.temporary("case")
            self.emit(f"local {name} = {value.s}")
        self.labels += 1
        label = {"name": f"done{self.labels}", "used": False, "chain": chain}
        self.loops.append(("switch", label))
        ways = []
        for labels, _, _ in sections:
            tests = []
            for one in labels:
                if one.kind == "CaseStmt":
                    if len(one.inner) > 2:
                        tests.append(None)
                    else:
                        tests.append(op("==", E(name), self.integer(one.inner[0])).s)
            ways.append((tests, any(one.kind == "DefaultStmt" for one in labels)))
        if any(None in tests for tests, _ in ways):
            self.loops.pop()
            self.guarded(node, lambda: self.fail(node, "a case with a range"), self.emit)
            return
        if chain:
            order = sorted(range(len(sections)), key=lambda index: ways[index][1])
            word = "if"
            for index in order:
                tests, default = ways[index]
                if default:
                    if word != "if" and all(one.kind in ("BreakStmt", "NullStmt", None) for one in sections[index][1]):
                        continue
                    self.emit("do" if word == "if" else "else")
                else:
                    self.emit(f"{word} {' or '.join(tests)} then")
                self.section(sections[index], True)
                word = "elseif"
            if sections:
                self.emit("end")
        else:
            here = [f"case{self.labels}_{index + 1}" for index in range(len(sections))]
            label["used"] = True
            self.emit("do")
            self.depth += 1
            word, default = "if", label["name"]
            for (tests, is_default), at in zip(ways, here):
                default = at if is_default else default
                if tests:
                    self.emit(f"{word} {' or '.join(tests)} then goto {at}")
                    word = "elseif"
            self.emit(f"else goto {default} end" if word == "elseif" else f"goto {default}")
            for section, at in zip(sections, here):
                self.emit(f"::{at}:: do")
                self.section(section, False)
                self.emit("end")
            self.depth -= 1
            self.emit("end")
        self.loops.pop()
        if label["used"]:
            self.emit(f"::{label['name']}::")

    def section(self, section, chain):
        nodes = section[1]
        if len(nodes) >= 1 and nodes[0].kind == "CompoundStmt" and all(one.kind == "BreakStmt" for one in nodes[1:]) and (chain or len(nodes) == 1):
            self.inside(nodes[0])
            return
        self.depth += 1
        self.block(nodes)
        self.depth -= 1

    def leaves(self, nodes):
        """Whether the statements never run on into the next case."""
        nodes = [one for one in nodes if one.kind not in ("NullStmt", None)]
        if not nodes:
            return False
        last = nodes[-1]
        if last.kind in ("BreakStmt", "ReturnStmt", "ContinueStmt", "GotoStmt"):
            return True
        if last.kind == "CompoundStmt":
            return self.leaves(last.inner)
        return last.kind == "IfStmt" and len(last.inner) > 2 and self.leaves([last.inner[1]]) and self.leaves([last.inner[2]])

    def do_LabelStmt(self, node):
        self.emit(f"::{node.d['name']}_::")
        self.statement(node.inner[0])

    def do_GotoStmt(self, node):
        target = node.d.get("targetLabelDeclId")
        for one in walk(self.function.body):
            if one.kind == "LabelStmt" and one.d.get("declId") == target:
                up = one.parent
                while up is not None and up.kind != "CompoundStmt":
                    up = up.parent
                inside, here = up, node
                while here is not None and here is not inside:
                    here = here.parent
                if here is None or one.parent is not inside:
                    self.guarded(node, lambda: self.fail(node, "a goto into another block"), self.emit)
                    return
                self.emit(f"goto {one.d['name']}_")
                return
        self.guarded(node, lambda: self.fail(node, "a goto to a label clang does not tell of"), self.emit)

    # --- functions ----------------------------------------------------------------

    def convert_function(self, symbol):
        """The function's Lua, and the statics that go before it."""
        self.function, self.temporaries, self.labels = symbol, 0, 0
        self.first_call, self.declares, self.following = {}, {}, []
        self.hoisted = None
        self.find_loops(symbol)
        before = []
        for node in walk(symbol.body):
            if node.kind == "VarDecl":
                local = node.unit.by_id[node.d["id"]]
                if isinstance(local, Symbol) and (local.static or local.own and local.local and self.pointers.flat(local)):
                    before.append((local, node))
        if any(node.kind in ("GotoStmt", "LabelStmt") for node in walk(symbol.body)):
            self.loop_only, self.good_loops, self.hoisted = set(), set(), {}
            for node in walk(symbol.body):
                if node.kind == "VarDecl":
                    local = node.unit.by_id[node.d["id"]]
                    if isinstance(local, Symbol) and local.local and not local.static and not self.pointers.flat(local) and beside_label(node):
                        self.hoisted[local] = None  # a goto may not jump over a Lua local either: these are declared at the function's top
            self.names_outside = {self.name_of(one.unit.symbol(one)) for one in walk(symbol.body) if one.kind == "DeclRefExpr" and
                                  isinstance(one.unit.symbol(one), Symbol) and one.unit.symbol(one) not in self.hoisted}
            for local in self.hoisted:
                self.names.pop(local, None)
                self.hoisted[local] = self.name_of(local)
        kept, self.out, self.depth = self.out, [], 0
        for local, node in before:
            if local.static:
                self.variable(local, node)
            else:
                self.buffer(local)
        statics, self.out = self.out, []
        self.depth = 1
        self.comment_at[symbol.node.file] = max(self.comment_at.get(symbol.node.file, 0),
                                                sum(1 for one in self.comments_of(symbol.node.file) if one.at < symbol.body.at))
        params = []
        strange = next((one for one in symbol.node.inner if one.kind and one.kind.endswith("Attr") and one.kind not in c_side.HARMLESS), None)
        if strange is not None or symbol.type.unknown:
            self.guarded(symbol.node, lambda: self.fail(symbol.node, f"no rule for the attribute {strange.kind[:-4]}" if strange is not None else
                                                        f"no rule for the type {symbol.type.unknown}"), self.emit)
        for index, param in enumerate(symbol.params):
            if points_to(param.type, HOST):
                continue
            if param is self.mod_param:
                continue
            params.append(self.name_of(param) if param.name else f"_{index}")
            if self.pointers.flat(param):
                self.guarded(param.node, lambda p=param: self.fail(p.node, f"the parameter {p.name}: {self.pointers.flat(p)}"), self.emit)
            elif param in self.boxed:
                self.emit(f"{self.name_of(param)} = {{[0] = {self.name_of(param)}}}")
        if symbol.type.variadic:
            params.append("...")
        if self.hoisted:
            self.emit(f"local {', '.join(sorted(set(self.hoisted.values())))}")
        why = self.given_up.get((symbol.unit.name, symbol.name))
        if why is not None:
            self.guarded(symbol.body, lambda: self.fail(symbol.body, f"the Lua that the tool writes for {symbol.name} does not load ({why})"), self.emit)
        else:
            self.block(symbol.body.inner)
        end = Shown(symbol.node.file, 0)
        end.at = symbol.body.end - 1
        self.said(end)
        body, self.out, self.depth = self.out, kept, 0
        return statics, params, body

    def buffer(self, symbol):
        self.uses_game = True

        def make():
            type_ = symbol.type
            size = 8 if type_.k == "ptr" and not type_.g32 else self.size(type_)
            if size < 1 or self.buffer_bytes + size > 65536:
                raise Gap(symbol.node, f"{symbol.name} needs {size} bytes of memory of its own ({self.pointers.flat(symbol)}), and all scripts have 65,536 together"
                                       + (f", {self.buffer_bytes} of them asked for already" if self.buffer_bytes else ""))
            self.buffer_bytes += size + -size % 16
            self.emit(f"local {self.name_of(symbol)} = game.buffer({size}) -- {self.pointers.flat(symbol)}")
        self.guarded(symbol.node, make, lambda todo: self.emit(f"local {self.name_of(symbol)} = {todo}"))

    def variable(self, symbol, node):
        """A static, or a variable of the file's."""
        cell = self.pointers.of_symbol(symbol)[1]
        word = "" if symbol in self.shared or symbol in self.declared or self.crowded else "local "
        if symbol.init is None and symbol.type.unknown or any(one.kind.endswith("Attr") and one.kind not in c_side.HARMLESS for one in node.inner if one.kind):
            self.guarded(node, lambda: self.fail(node, f"no rule for this type or attribute ({symbol.type.unknown or 'attribute'})"),
                         lambda todo: self.emit(f"{word}{self.name_of(symbol)} = {todo}"))
            return
        if points_to(symbol.type, HOST):
            return
        if self.pointers.of_symbol(symbol)[0].has("state") and not self.pointers.flat(symbol):
            def make_state():
                value = self.initial(symbol.type, symbol.init, symbol, cell) if symbol.init is not None else self.zero(symbol.type, node, symbol, cell)
                key = self.state_key(symbol)
                if symbol in self.boxed and not value.s.startswith("{[0]"):
                    value = E(f"{{[0] = {value.s}}}")
                pointed = self.points_into_state(self.pointers.of_symbol(symbol)[0])
                self.emit("-- Kept in save states, as host->register_state had it. " + (
                    "A load brings another table, and reset() below puts what it holds into this one, which the pointers are to." if pointed else
                    "Read from yfm.state each time: a load brings another table."))
                self.emit(f"yfm.state = {{{key} = {value.s}}}")
                if pointed:
                    self.kept_state = symbol, self.made_name("first_" + symbol.name)
                    self.emit(f"{'' if self.crowded else 'local '}{self.kept_state[1]} = yfm.state.{key}")
                self.look_at_state(symbol, node)
            self.guarded(node, make_state, self.emit)
            return
        if self.pointers.flat(symbol):
            self.buffer(symbol)
            if symbol.init is not None:
                self.guarded(node, lambda: self.write_initial(Place(symbol.type, base=E(self.name_of(symbol))), symbol.init), self.emit)
            return

        def make():
            value = self.initial(symbol.type, symbol.init, symbol, cell) if symbol.init is not None else self.zero(symbol.type, node, symbol, cell)
            text = f"{{[0] = {value.s}}}" if symbol in self.boxed else value.s
            waits = symbol.init is not None and self.waits(symbol.init)
            asked = self.asked_at_start.get(symbol, set())
            if symbol.init is not None and value.s.startswith(("{", "array(")) and (symbol in asked or waits and asked):
                name = self.name_of(symbol)  # others, or it itself, point to it before it is filled: it has to be there, and each of its structures
                zero = self.zero(symbol.type, node, symbol, cell).s
                self.emit(f"{word}{name} = {f'{{[0] = {zero}}}' if symbol in self.boxed else zero}")
                place = f"{name}[0]" if symbol in self.boxed else name
                lines = ["do", f"    local new = {value.s}"]
                lines += [f"    {self.maker('copy', symbol.type.rec)}(new, {place})"] if symbol.type.k == "rec" else self.copied_array(symbol.type, "new", place, "    ", 0)
                for line in "\n".join([*lines, "end"]).split("\n"):
                    (self.late.append if waits else self.emit)(line)
                return
            if waits:
                if word:
                    self.emit(f"local {self.name_of(symbol)}")
                if symbol in self.boxed and asked:
                    self.out[-1:] = [self.out[-1] + " = {}"] if word else [*self.out[-1:], f"{self.name_of(symbol)} = {{}}"]
                    self.late.append(f"{self.name_of(symbol)}[0] = {value.s}")
                    return
                self.late.append(f"{self.name_of(symbol)} = {text}")
                return
            if text == "nil" and not word:
                return
            self.emit(f"{word}{self.name_of(symbol)}" + ("" if text == "nil" else f" = {text}"))
        self.guarded(node, make, lambda todo: self.emit(f"{word}{self.name_of(symbol)} = {todo}"))

    def points_into_state(self, space):
        """Whether a pointer to something in the registered state is kept anywhere but in a local variable: C's is as good after a load as before."""
        space = space.find()

        def there(cell):
            cell = cell.find()
            return cell.target is not None and cell.target.space.find() is space
        return any(there(cell) for symbol, (_, cell) in self.pointers.symbols.items() if symbol.kind == "variable" and not symbol.local and symbol.type.element.k == "ptr") or \
            any(there(cell) for cell in self.pointers.fields.values()) or \
            any(there(found[1]) for node, found in self.pointers.nodes.items() if found and isinstance(found[0], Group) and isinstance(found[1], Group) and
                node.type is not None and node.type.k == "ptr" and bare(node).kind != "DeclRefExpr")

    def look_at_state(self, symbol, node, type_=None, seen=()):
        """What a structure that is registered as state should not have in it."""
        type_ = (type_ or symbol.type).element
        if type_.k == "ptr" and not is_text(type_):
            self.report.note(node, f"{symbol.name}{seen[-1] if seen else ''}: a pointer in what is registered as state. " + (
                "A function cannot be kept in yfm.state: the script ends as the player saves a state. Keep a number that says which" if type_.to.k == "func" else
                "What it points to is packed again behind it, so after a load it is to a copy, and a list that comes back to itself ends the script as the player saves "
                "a state. Keep the number of its place in the array"))
        if type_.k == "rec":
            for field in type_.rec.fields:
                if field.type.element.k == "ptr" or field.type.element.k == "rec" and field.type.element.rec not in seen:
                    self.look_at_state(symbol, node, field.type, (*seen, type_.rec, f".{field.name}"))

    def waits(self, node):
        """An initialiser that names a function or a variable of the mod's which is not there yet."""
        later = [one.unit.symbol(one) for one in walk(node) if one.kind == "DeclRefExpr" and isinstance(one.unit.symbol(one), Symbol) and
                 one.unit.symbol(one).own and one.unit.symbol(one).function is None and one.unit.symbol(one) not in self.defined]
        if any(one.unit is not self.unit for one in later):
            raise Gap(node, f"what it begins with is in another .c file ({later[0].name}): give it that in MemoriesModInit")
        return bool(later)

    # --- the whole ------------------------------------------------------------------

    def find_callbacks(self):
        """What MemoriesModInit puts into `mod`, when it does nothing else with it: those become the script's own callbacks."""
        init = next((one for one in self.program.functions() if one.name == "MemoriesModInit"), None)
        self.init, self.mod_param, self.direct = init, None, {}
        if init is None:
            return
        mod = next((one for one in init.params if points_to(one.type, MOD)), None)
        if mod is None:
            return
        sets, uses = {}, [one for one in walk(init.body) if one.kind == "DeclRefExpr" and one.unit.symbol(one) is mod]
        for statement in init.body.inner:
            inside = peel(statement) if statement.kind is not None else statement
            if inside.kind != "BinaryOperator" or inside.d["opcode"] != "=" or bare(inside.inner[0]).kind != "MemberExpr":
                continue
            field = field_of(bare(inside.inner[0]))
            base = [one for one in walk(inside.inner[0]) if one.kind == "DeclRefExpr" and one.unit.symbol(one) is mod]
            if field is None or field.rec.name != MOD or not base:
                continue
            function = named(inside.inner[1])
            if field.name in ("api", "name"):
                uses = [one for one in uses if one not in base]
            elif function is not None and function.kind == "function" and function.own:
                sets[field.name] = function
                uses = [one for one in uses if one not in base]
        if not uses:
            self.mod_param, self.direct = mod, sets
            for name in ("frame", "reset", "overlay"):
                if name in sets and sets[name].name == name:
                    self.callbacks[name] = sets[name]

    def convert(self):
        self.find_callbacks()
        self.shared = {symbol for symbol in self.program.symbols.values() if len(self.program.units) > 1 and
                       any(symbol in unit.scope.values() for unit in self.program.units if unit is not symbol.unit)}
        units = sorted(self.program.units, key=lambda unit: self.init is not None and self.init.unit is unit)
        texts = []
        for unit in units:
            texts.append(self.convert_unit(unit))
        for function in self.program.functions():
            for node in effects(function.body):
                if node not in self.settled and self.marks.get(node) not in self.done:
                    raise c_side.Problem(f"{os.path.basename(node.file)}:{node.line}: the script does not do what stands there, and nothing says so. "
                                         "That is a mistake of mod_to_lua.py: please report it with these lines")
        self.weigh_functions()
        self.long_lines = self.find_long()
        for node, why in self.program.strange:
            self.report.gap(Shown(node.file, node.line), why, (node.file, node.line, node.line))
            self.gap_count += 1
        for one in self.pending_notes():
            self.report.note(None, one)
        return self.assemble(units, texts)

    def find_long(self):
        """The lines where a number of a C long's type may have more than 32 bits."""
        found = []
        for function in self.program.functions():
            for node in walk(function.body):
                type_ = node.unit.type_of(node.d["computeResultType"]["qualType"]) if node.kind == "CompoundAssignOperator" else node.type
                if type_ is None or type_.k != "int" or not re.fullmatch(r"(unsigned )?long|__(signed_)?size_t|__ptrdiff_t", type_.name) or node.kind not in (
                        "BinaryOperator", "UnaryOperator", "CompoundAssignOperator", "ImplicitCastExpr", "CStyleCastExpr"):
                    continue
                if is_cast(node) and (node.d["castKind"] != "IntegralCast" or node.type.s or node.parent is not None and node.parent.kind == "CallExpr"):
                    continue  # a size given to a function is one that either can hold
                up = node.parent
                while up is not None and up.kind in WRAPPERS:
                    up = up.parent
                if is_cast(node) and up is not None and up.kind == "BinaryOperator" and up.d["opcode"] in ("<", "<=", ">", ">=", "==", "!=") and all(
                        one.range and one.range[1] < 1 << 31 or peel(one) is node for one in up.inner):
                    continue  # i < sizeof a / sizeof *a: below 0 it is more than the other side with 32 bits as well
                low, high = node.d.get("raw") or node.range or type_.range
                if node.kind == "CompoundAssignOperator":  # what it was goes through the type as well
                    left = node.inner[0].range or node.inner[0].type.range
                    low, high = min(low, left[0]), max(high, left[1])
                if low < (-(1 << 31) if type_.s else 0) or high >= 1 << (31 if type_.s else 32):
                    place = f"{os.path.basename(node.file)}:{node.line}"
                    if place not in found:
                        found.append(place)
        return found

    def weigh_functions(self):
        """A guess at the instructions of what is sure to run in one go: loops whose turns are known. The rest cannot be told from the C."""
        weights = {}

        def weigh(node):
            if node.kind is None:
                return 0
            if node.kind == "ForStmt":
                turns = 1
                symbol = self.plain_place(peel(node.inner[0]).inner[0]) if node.inner[0].kind == "BinaryOperator" else \
                    node.unit.by_id.get(node.inner[0].inner[0].d.get("id")) if node.inner[0].kind == "DeclStmt" else None
                parts = self.count_parts(node, symbol) if isinstance(symbol, Symbol) else None
                first = (node.inner[0].inner[1] if node.inner[0].kind == "BinaryOperator" else symbol.init) if parts else None
                if parts and first is not None and constant(first) is not None and constant(parts[1]) is not None:
                    turns = max(0, (constant(parts[1]) - constant(first)) // int(parts[2]))
                return turns * (2 + weigh(node.inner[4]))
            if node.kind == "WhileStmt":  # one that counts a variable to a number that is written there, from 0 for all we know
                test, turns = peel(node.inner[0]), 1
                counter = self.plain_symbol(test.inner[0]) if test.kind == "BinaryOperator" and test.d["opcode"] in ("<", "<=") else None
                steps = [one for one in walk(node.inner[1]) if one.kind == "UnaryOperator" and one.d["opcode"] == "++" and
                         self.plain_place(one.inner[0]) is counter] if counter else []
                if len(steps) == 1 and constant(test.inner[1]) is not None:
                    turns = max(1, constant(test.inner[1]))
                return turns * (2 + weigh(node.inner[1]))
            own = 0
            if node.kind == "CallExpr":
                kind, what = callee(node)
                own = 4 + (whole(what) if kind == "own" else 0)
            elif node.type is not None and node.kind in ("BinaryOperator", "CompoundAssignOperator", "ImplicitCastExpr") and node.type.k == "float" and \
                    node.type.w == 4 and node.d.get("castKind") not in ("LValueToRValue", "NoOp"):
                own = 9  # f32()
            elif node.type is not None and not is_cast(node) and node.kind not in WRAPPERS:
                own = 1.5
            return own + sum(weigh(one) for one in node.inner)

        def whole(function):
            if function not in weights:
                weights[function] = 0  # one that calls itself is counted once
                kept, self.function = self.function, function
                weights[function] = weigh(function.body)
                self.function = kept
            return weights[function]
        for function in self.program.functions():
            if whole(function) > 120000 and all(weights.get(one, 0) <= 120000 for one in self.plain_calls[function]):
                self.report.note(function.node, f"{function.name} takes some {round(weights[function], -4):,.0f} instructions in one go, and a callback or hook "
                                 "has 200,000: call it at the script's top level if it can run there, or spread it over frames: yfm.work(fn, done), "
                                 "with what follows the call in done and the work begun again in reset(); it draws nothing. For an answer the "
                                 "game wants at once it is too late, but AiScript_Run is asked again after a 0")

    def pending_notes(self):
        if self.one_buffer:
            yield (f"one buffer each, where C had a new one at every call: {', '.join(self.one_buffer)}. That is the same unless the game comes back to "
                   "the function from inside it")
        if self.floats:
            yield "it reckons with floats: the 32-bit game's C keeps more digits between two steps than a script, so the last ones may differ"
        if self.direct.get("applied") or self.direct.get("shutdown"):
            yield "applied(0) and shutdown() are both called from stop(): a script is not told whether its mod is turned off or the game is closed"
        if self.buffer_bytes:
            yield f"{self.buffer_bytes} bytes of yfm.game.buffer, of the 65,536 that all scripts have together"
        if self.long_lines:
            some = ", ".join(self.long_lines[:12]) + (f" and {len(self.long_lines) - 12} more" if len(self.long_lines) > 12 else "")
            yield f"long, unsigned long and size_t have 64 bits here and 32 in the 32-bit game's C; where a number may pass those the two differ: {some}"
        if self.pointers_used("overlay_signature"):
            yield "overlay_signature is not used: the game sees by itself whether a script's overlay changed"

    def pointers_used(self, name):
        return name in self.direct

    def convert_unit(self, unit):
        self.unit, self.late, self.defined = unit, [], getattr(self, "defined", set())
        self.out, self.depth = [], 0
        declared, before = self.declared, None
        own = [node for node in unit.top if node.file == unit.path or self.program.is_ours(node.file)]
        first = own[0] if own else None
        if first is not None:
            found = self.comments_of(unit.path)
            text = self.program.text(unit.path)
            head = [one for one in found if not text[:one.at].strip() or one is found[0] and not c_side.LEXEME.sub(b"", text[:one.at]).strip()]
            for one in head[:1]:  # the file's own comment stays at its top
                for line in one.lines:
                    self.emit(f"-- {line}".rstrip())
                self.out.append("")
                self.comment_at[unit.path] = 1
        for node in own:
            symbol = unit.scope[node.d["name"]]
            if symbol.node is not node:  # a prototype: Lua needs none
                self.skip_comments(node)
                continue
            if before is not None and before.file == node.file and node.kind == "VarDecl":
                self.blank(before, node)
            elif self.out and self.out[-1].strip():
                self.out.append("")
            self.top_comments(node)
            if node.kind == "VarDecl":
                self.function = None
                self.variable(symbol, node)
                self.beside(node)
                self.defined.add(symbol)
                before = node
                continue
            ahead = []
            for one in walk(node):
                if one.kind == "DeclRefExpr" and isinstance(one.unit.symbol(one), Symbol):
                    used = one.unit.symbol(one)
                    if used.own and used.function is None and used not in self.defined and used not in declared and used is not symbol and \
                            used not in self.shared and used not in self.callbacks.values() and used.unit is unit:
                        ahead.append(used)
                        declared.add(used)
            statics, params, body = self.convert_function(symbol)
            comment = []
            while self.out and self.out[-1].startswith("--"):
                comment.insert(0, self.out.pop())
            if ahead and not self.crowded:
                self.emit(f"local {', '.join(self.name_of(one) for one in ahead)} -- below")
            self.out += statics + comment
            name = self.name_of(symbol)
            plain = symbol in declared or symbol in self.shared or symbol in self.callbacks.values() or self.crowded
            self.emit(f"{'' if plain else 'local '}function {name}({', '.join(params)})")
            self.out += body
            self.emit("end")
            self.defined.add(symbol)
            before = node
        if self.late:
            self.out += ["", *self.late]
        if self.init is not None and self.init.unit is unit:
            self.ending()
        self.done.update("".join(self.out))
        lines = []
        for line in self.out:
            line, _, comment = MARKS.sub("", line).partition(BESIDE)
            lines += folded(line)
            lines[-1] += comment
        return lines

    def skip_comments(self, node):
        """A prototype's own comment stays, for the function it is about."""
        self.top_comments(node)

    def top_comments(self, node):
        found, at = self.comments_of(node.file), self.comment_at.get(node.file, 0)
        text = self.program.text(node.file)
        while at < len(found) and found[at].at < node.at:
            comment = found[at]
            line = text[text.rfind(b"\n", 0, comment.at) + 1:comment.at].strip()
            at += 1
            if line.startswith(b"#") or not comment.own_line:
                name = re.match(rb"#\s*define\s+(\w+)", line)
                if name and len(comment.lines) == 1:
                    self.lines[name[1].decode()] = comment.lines[0]
                continue
            for one in comment.lines:
                self.emit(f"-- {one}".rstrip())
            if at < len(found) and found[at].at < node.at and self.out:
                self.out.append("")
        self.comment_at[node.file] = max(at, self.comment_at.get(node.file, 0))

    def ending(self):
        """What the game does with a C mod as it loads it."""
        self.start_mod()
        used = {callee(node)[1] for function in self.program.functions() for node in walk(function.body) if node.kind == "CallExpr" and callee(node)[0] == "game"}
        if used & {"ModelService_Load", "ModelService_Picture"} and "ModelService_Restore" not in used:
            before = self.made_name("reset_of_the_mod")
            self.out += ["", "-- No model of the C mod's outlives a load, and its reset() goes by that. yfm.model would have them back."]
            self.emit(f"local {before} = reset")
            self.emit("function reset()")
            self.emit(f"    {self.need('model_free_all')}()")
            self.emit(f"    if {before} then {before}() end")
            self.emit("end")
        if not self.kept_state:
            return
        symbol, first = self.kept_state
        there = f"yfm.state.{self.state_key(symbol)}"
        type_, before = symbol.type, self.made_name("reset_as_in_c")
        source, target = (there + "[0]", first + "[0]") if symbol in self.boxed else (there, first)
        lines = [f"{self.maker('copy', type_.rec)}({source}, {target})"] if type_.k == "rec" else self.copied_array(type_, there, first, "", 0) if type_.k == "array" else \
            [f"{target} = {source}"]
        self.out += ["", "-- After a load: what it brought goes into the table that the pointers are to."]
        self.emit(f"local {before} = reset")
        self.emit("function reset()")
        self.emit(f"    if {there} ~= {first} then")
        for line in lines:
            self.emit("        " + line)
        self.emit(f"        {there} = {first}")
        self.emit("    end")
        self.emit(f"    if {before} then {before}() end")
        self.emit("end")

    def start_mod(self):
        self.out += ["", "-- What the game did with the C mod as it was loaded, and when it calls back."]
        name = self.name_of(self.init)
        if self.mod_param is None:
            self.emit("local mod = {}")
            self.emit(f"if {name}(mod) == 0 then error(\"{name} refused to load the mod\", 0) end")
            for one in ("frame", "reset", "overlay"):
                self.emit(f"{one} = mod.{one}")
            self.emit("function init()\n    if mod.applied then mod.applied(1) end\nend")
            self.emit("function stop()\n    if mod.applied then mod.applied(0) end\n    if mod.shutdown then mod.shutdown() end\nend")
            return
        self.emit(f"if {name}() == 0 then error(\"{name} refused to load the mod\", 0) end")
        for one in ("frame", "reset", "overlay"):
            if one in self.direct and self.callbacks.get(one) is not self.direct[one]:
                self.emit(f"{one} = {self.name_of(self.direct[one])}")
        if "applied" in self.direct:
            self.emit(f"function init() {self.name_of(self.direct['applied'])}(1) end")
        ends = [f"{self.name_of(self.direct['applied'])}(0)"] if "applied" in self.direct else []
        ends += [f"{self.name_of(self.direct['shutdown'])}()"] if "shutdown" in self.direct else []
        if ends:
            self.emit(f"function stop() {' '.join(ends)} end")

    def assemble(self, units, texts):
        name = self.manifest.get("name") or self.manifest.get("id") or "a mod"
        head = [f"-- {name}, converted from C by mod_to_lua.py ({', '.join(unit.name for unit in self.program.units)}).",
                f'assert(yfm.version >= {self.version}, "this script needs a newer version of the game (script API {self.version})")']
        self.collect_helpers()
        if self.gap_count:
            head += [f"-- {self.gap_count} place{'s' if self.gap_count > 1 else ''} of the C could not be converted: look for todo( below.",
                     f'yfm.log("{self.gap_count} place{"s" if self.gap_count > 1 else ""} of this script {"are" if self.gap_count > 1 else "is"} not converted '
                     'from C yet: it ends where it reaches one")']
        if self.uses_game or any("game." in line for text in texts for line in text):
            self.uses_game = True
            head.append("local game = yfm.game")
        for helper in OUTPUT_ORDER:
            if helper in self.helpers:
                head += HELPERS[helper][1].split("\n")
        out = head
        if self.constants:
            out += ["", "-- The C's names for its numbers"]
            block = []
            for key, (value, _) in self.constants.items():
                comment = self.lines.get(key)
                block.append(f"local {key} <const> = {value}" + (f" -- {comment}" if comment else ""))
            if self.crowded:  # Lua counts them among a function's 200 locals: as globals they are slower but as good
                block = [re.sub(r"^local (\w+) <const>", r"\1", one) for one in block]
            out += block
        if self.offsets:
            out += ["", "-- Where the fields of the game's structures are, in bytes"]
            for record, fields in self.offsets.items():
                said = [f"{key if key not in KEYWORDS else key + '_'} = {value}" for key, value in sorted(fields.items(), key=lambda one: one[1])]
                out += f"local {self.record_name(record)} = {{{wrapped(said)}}}".split("\n")
        if self.makers:
            out += ["", "-- The C's structures: new ones, all zeros, and copies"]
            for text in self.makers.values():
                out += MARKS.sub("", text).split("\n")
        if len(texts) == 1:
            return "\n".join([*out, "", *texts[0]]) + "\n"
        shared = [self.name_of(one) for one in sorted(self.shared, key=lambda one: one.name)]
        if shared and not self.crowded:
            out += ["", "-- What the C files have of each other", f"local {', '.join(shared)}"]
        for unit, text in zip(units, texts):
            out += ["", f"---- {unit.name} " + "-" * max(4, 100 - len(unit.name)), "do", *text, "end"]
        return "\n".join(out) + "\n"

    def collect_helpers(self):
        todo = list(self.helpers)
        while todo:
            for one in HELPERS[todo.pop()][0]:
                if one not in self.helpers:
                    self.helpers.add(one)
                    todo.append(one)

    # --- mod.json

    def new_manifest(self):
        data = {}
        for key, value in self.manifest.items():
            if key in ("library", "libraries"):
                if "script" not in data:
                    data["script"] = "main.lua"
                    if self.uses_game:
                        data["script_game"] = True
                continue
            data[key] = value
        data.setdefault("script", "main.lua")
        if self.uses_game:
            data.setdefault("script_game", True)
        declared = {one.get("key"): one for one in data.get("settings", []) if isinstance(one, dict)}
        for key, given in self.settings.items():
            values = {value for value, _ in given}
            option = declared.get(key)
            node = given[0][1]
            if len(values) > 1:
                self.report.note(node, f"the setting {key} has several fallbacks in C ({', '.join(map(str, sorted(values)))}): a script gets mod.json's default first")
            elif option is not None and not isinstance(option.get("default", 0), int):
                self.report.note(node, f"the setting {key} has the default {option['default']!r} in mod.json, which is no whole number: the new mod.json says "
                                       f"{given[0][0]}, as the C did")
                option["default"] = given[0][0]
            elif option is not None and "default" in option and int(option["default"]) != given[0][0]:
                self.report.note(node, f"the setting {key} is {given[0][0]} in C until the player changes it, and {int(option['default'])} in mod.json, which the Mods "
                                       f"window shows: the new mod.json says {given[0][0]}, as the C did")
                option["default"] = given[0][0]
        return data


def most_locals(text):
    """How many locals the script itself has at once, at the most."""
    most = shared = here = 0
    inside = False
    for line in re.sub(r'"(?:\\.|[^"\\])*"', '""', text, flags=re.S).split("\n"):
        if line == "do":
            inside, here = True, 0
        found = re.match(r"local (?:function \w+|([\w, <>]+))", line)
        if found:
            count = found[1].count(",") + 1 if found[1] else 1
            here, shared = here + count * inside, shared + count * (not inside)
        most = max(most, shared + here)
    return most


class Shown:
    """A place to report."""

    def __init__(self, file, line):
        self.file, self.line, self.at = file, line, 0


def folded(line, width=140):
    """A long line of Lua over several, broken after a comma or before an `and` or `or`, never inside a text."""
    indent, out = re.match(r" *", line)[0], []
    while len(line) > width and "--" not in line:
        quote, best, level, at = False, 0, 0, len(indent)
        while at < width:
            char = line[at]
            if char == "\\" and quote:
                at += 2
                continue
            if char == '"':
                quote = not quote
            elif not quote:
                level += (char in "({[") - (char in ")}]")
                if line[at:at + 5] == " and " or line[at:at + 4] == " or " or line[at:at + 2] == ", ":
                    cut = at + (1 if char == "," else 0)
                    if cut > len(indent) + 40 and (not best or level <= best[1]):
                        best = cut, level
            at += 1
        if not best:
            break
        out.append(line[:best[0]])
        if len(out) == 1:
            indent += "    "
        line = indent + line[best[0]:].lstrip()
    return [*out, line]


def holds(type_, record):
    """Whether there is a structure of this kind in a place of the type."""
    if type_ is None or type_.element.k != "rec":
        return False
    return type_.element.rec is record or any(holds(field.type, record) for field in type_.element.rec.fields)


def effects_free(node):
    """The nodes of an initialiser but for those that only a size is asked of."""
    left = [node]
    while left:
        one = left.pop()
        yield one
        if one.kind != "UnaryExprOrTypeTraitExpr":
            left.extend(one.inner)


def beside_label(node):
    """Whether a declaration stands in the same block as a label."""
    while node.kind != "CompoundStmt":
        node = node.parent
    left = list(node.inner)
    while left:
        one = left.pop()
        if one.kind == "LabelStmt":
            return True
        if one.kind != "CompoundStmt":
            left.extend(one.inner)
    return False


def split_place(text):
    """"a.b[i + 1]" as ("a.b", "[i + 1]"), "a.b" as ("a", ".b"), "a" as ("a", "")."""
    if text.endswith("]"):
        deep = 0
        for at in range(len(text) - 1, -1, -1):
            deep += (text[at] == "]") - (text[at] == "[")
            if not deep:
                return text[:at], text[at:]
    found = re.fullmatch(r"(.+)(\.\w+)", text, re.S)
    return (found[1], found[2]) if found else (text, "")


def bare_int(node):
    """Without parentheses and the casts between whole numbers."""
    node = peel(node)
    while is_cast(node):
        node = peel(node.inner[0])
    return node


def balanced(text):
    """Whether a call is one call: f(a)(b) or f(a) + g(b) is not."""
    depth, quote = 0, False
    for index, char in enumerate(text):
        if char == '"' and text[index - 1] != "\\":
            quote = not quote
        if quote:
            continue
        depth += (char == "(") - (char == ")")
        if not depth and char == ")" and index + 1 < len(text):
            return False
    return True


def wrapped(parts):
    """A list, over several lines when it is long."""
    lines, line = [], ""
    for index, part in enumerate(parts):
        piece = part + (", " if index + 1 < len(parts) else "")
        if len(line) + len(piece) > 110 and line:
            lines.append(line.rstrip())
            line = ""
        line += piece
    lines.append(line)
    return "\n        ".join(lines)


def game_functions():
    """What a script can call or replace, and what each takes: the game's own table."""
    path = os.path.join(build_mod.include_root(), "pc", "mods", "script_functions.inc")
    if not os.path.exists(path):
        path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "script_functions.inc")
    with open(path, encoding="utf-8") as handle:
        return dict(re.findall(r'^\{"(\w+)", "(\w+)"\},$', handle.read(), re.M))


def game_names():
    """Every name the game lends, or None when there is no list here."""
    for target in ("x86_64-linux", "x86_64-windows", "i386", "aarch64-translated"):
        for build in build_mod.game_builds(target):
            names = build_mod.provided(build, target)
            if names:
                return names
    return None


def read_manifest(directory):
    path = os.path.join(directory, "mod.json")
    try:
        with open(path, encoding="utf-8-sig") as handle:
            data = json.load(handle)
    except (ValueError, OSError) as error:
        raise c_side.Problem(f"{path} cannot be read: {error}")
    if not isinstance(data, dict):
        raise c_side.Problem(f"{path} is no mod's: it has to be an object, {{ ... }}")
    return data


def statement_lines(program):
    """The lines of the statements that clang kept, in the functions and initialisers of the mod's own .c files: {file: the lines' numbers}."""
    found = {}

    def count(node, end=None):
        text = program.text(node.file)
        lines = found.setdefault(node.file, set())
        first = text.count(b"\n", 0, node.at) + 1
        lines.update(range(first, first + text.count(b"\n", node.at, node.end if end is None else end) + 1))

    def statement(node):
        kind = node.kind
        if kind is None or kind in ("NullStmt", "CompoundStmt", "CaseStmt", "DefaultStmt", "LabelStmt", "AttributedStmt"):
            for one in node.inner:
                if one.kind and (one.kind.endswith("Stmt") or kind == "CompoundStmt" or one is node.inner[-1]):
                    statement(one)
        elif kind in ("IfStmt", "WhileStmt", "SwitchStmt"):
            count(node, node.inner[0].end)
            for one in node.inner[1:]:
                statement(one)
        elif kind == "DoStmt":
            statement(node.inner[0])
            count(node.inner[1])
        elif kind == "ForStmt":
            count(node, max(one.end for one in node.inner[:4] if one.kind) if any(one.kind for one in node.inner[:4]) else node.at)
            statement(node.inner[4])
        else:
            count(node)
    for unit in program.units:
        for function in unit.functions:
            if function.node.file == unit.path:
                statement(function.body)
        for symbol in unit.scope.values():
            if symbol.own and symbol.kind == "variable" and symbol.init is not None and symbol.node.file == unit.path:
                count(symbol.node)
    return {file: lines & c_side.code_lines(program.text(file)) for file, lines in found.items()}


def function_at(converter, lines, line):
    """The C function whose Lua has this line."""
    unit, name = None, None
    for one in range(line - 1, -1, -1):
        found = re.match(r"(?:local )?function (\w+)\(", lines[one])
        if found and name is None:
            name = found[1]
        if one < line - 1 and lines[one] == "end" and name is None:
            break  # it stands between functions
        if lines[one].startswith("---- "):
            unit = lines[one][5:].split(" ")[0]
            break
    return next((symbol for symbol in converter.program.functions() if converter.name_of(symbol) == name and unit in (None, symbol.unit.name)), None)


def translate(source, wide=None):
    """(the converter, its script) of a mod: one that Lua loads. A function whose Lua does not is a place to do. `wide`: a converter to begin with."""
    given_up, crowded, earlier = {}, False, wide
    while True:
        converter = Converter(source, earlier, crowded, given_up)
        text = converter.convert()
        if not crowded and most_locals(text) > MOST_LOCALS:
            crowded, earlier = True, converter
            continue
        lines, own = text.split("\n"), {converter.name_of(one) for unit in converter.program.units for one in unit.scope.values() if one.own}
        for line, why, missing in lua_side.problems(text):
            made = function_at(converter, lines, line)
            if missing in own or missing and made in converter.broken:
                continue  # a variable of the file's that is nil so far, or one that a place to do before it was to fill
            break
        else:
            return converter, text
        key = (made.unit.name, made.name) if made else None
        if key is None or key in given_up:
            raise c_side.Problem(f"the script does not load (line {line}: {why}). That is a mistake of mod_to_lua.py: please report it with this mod\n"
                                 + "\n".join(lines[max(0, line - 4):line + 1]))
        given_up[key] = why
        earlier = converter


def told(converter, target=None):
    """The report: what was translated, what is left, what to look at, and how to compare the two."""
    report = converter.report
    lines = statement_lines(converter.program)
    whole = sum(map(len, lines.values()))
    left = {(file, line) for *_, (file, first, last) in report.gaps for line in range(first, last + 1) if line in lines.get(file, ())}
    name = converter.manifest.get("id") or os.path.basename(converter.directory)
    many = f"{len(report.gaps)} place{'s' if len(report.gaps) != 1 else ''} left for you to do"
    out = [f"{name}: {whole - len(left)} of {whole} lines of statements were translated; {many}" if report.gaps else
           f"{name}: all {whole} lines of statements were translated; nothing is known to be left"]
    out += [f"  {count} of the {len(report.gaps)} places come from {said}. Write that in another way in the C and convert it again first" for count, said in converter.causes()]
    out.append("That does not say that the script does what the C does. Compare the two in the game, as below, before you give the script to anybody.")
    if report.gaps:
        out += ["", "To do (each a todo( in main.lua, where the script ends if it gets there):"]
        out += [f"  {file}:{line}: {why}" for file, line, why, _ in sorted(report.gaps)]
    if report.notes:
        out += ["", "To know:"]
        out += [f"  {file + ':' + str(line) + ': ' if file else ''}{why}" for file, line, why in report.notes]
    script = target or converter.directory + "-lua"
    out += ["", "To compare: build the C mod (build_mod.py), play a while with it from Game > Record replay from boot..., in the places where it does something, and run",
            f'  python "{os.path.join(os.path.dirname(os.path.abspath(__file__)), "mod_compare.py")}" "{converter.directory}" "{script}" --replay YOUR.yfmreplay',
            "It plays that with the C mod and with the script, saves and loads a state on the way, and names the first frame that differs. Without --replay it goes "
            "through some screens and presses buttons at random, which reaches less.",
            "", "In the game: a script has 200,000 instructions for each callback and hook (yfm.left() tells how many are left). And where the game itself "
            "calls a function from inside this mod's replacement of it, it gets its own, and C the replacement again."]
    return "\n".join(out) + "\n", whole, len(left)


BUILT = (".o", ".obj", ".so", ".dll", ".dylib", ".a", ".lib", ".exe", ".pdb")


def plan(source, target):
    """The mod's other files: ([(from, to)], what is said of those that are left out)."""
    copies, said = [], []
    for folder, folders, names in os.walk(source):
        folders[:] = [name for name in folders if os.path.realpath(os.path.join(folder, name)) != os.path.realpath(target)]
        for name in sorted(names):
            path = os.path.join(folder, name)
            place = os.path.relpath(path, source)
            if place == "mod.json" or folder == source and name.endswith((".c", ".h", ".o")):
                continue
            if name.endswith((".c", ".h")):
                said.append(f"{place} is in a folder of its own: it is not converted, as build_mod.py does not build it, and not copied")
            elif name.lower().endswith(BUILT):
                said.append(f"{place} is built code: it is not copied")
            else:
                copies.append((path, os.path.join(target, place)))
    return copies, said


def main(arguments_=None):
    for stream in (sys.stdout, sys.stderr):  # a name that the console cannot show is no reason to stop
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(errors="backslashreplace")
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("mod", help="the mod's folder, with its mod.json and .c files")
    parser.add_argument("--out", help="where the script mod goes (the mod's folder with -lua added)")
    parser.add_argument("--force", action="store_true", help="write over files that are there")
    parser.add_argument("--report", help="the report into a file as well")
    options = parser.parse_args(arguments_)
    source = os.path.abspath(options.mod)
    if not os.path.exists(os.path.join(source, "mod.json")):
        sys.exit(f"mod_to_lua: {options.mod}: no mod.json (notes/modding.md)")
    try:
        manifest = read_manifest(source)
    except c_side.Problem as problem:
        sys.exit(f"mod_to_lua: {problem}")
    if not any(name.endswith(".c") for name in os.listdir(source)):
        if manifest.get("library") or manifest.get("libraries"):
            sys.exit(f"mod_to_lua: {options.mod}: the mod is C and only what a compiler made of it is here: the .c files are needed")
        print(f"{os.path.basename(source)}: no .c files, so nothing to convert: the mod works as it is, on every system")
        return 0
    target = os.path.abspath(options.out or source + "-lua")
    if os.path.realpath(target) == os.path.realpath(source):
        sys.exit("mod_to_lua: --out is the C mod's own folder")
    if os.path.exists(target) and not os.path.isdir(target):
        sys.exit(f"mod_to_lua: {target} is a file")
    if manifest.get("script"):
        sys.exit(f"mod_to_lua: the mod has a script already ({manifest['script']}), and a mod has one: take \"script\" out of a copy of its mod.json, convert that, "
                 "and put the two scripts together by hand")
    copies, left_out = plan(source, target)
    report = os.path.abspath(options.report) if options.report else None
    written = [to for _, to in copies] + [os.path.join(target, "main.lua"), os.path.join(target, "mod.json")]
    if report:
        if os.path.commonpath([os.path.realpath(report), os.path.realpath(source)]) == os.path.realpath(source) if same_drive(report, source) else False:
            sys.exit("mod_to_lua: --report in the C mod's own folder, which is only read")
        if not os.path.isdir(os.path.dirname(report)) and os.path.dirname(report) != target:
            sys.exit(f"mod_to_lua: --report: there is no folder {os.path.dirname(report)}")
        if os.path.realpath(report) in map(os.path.realpath, written):
            sys.exit("mod_to_lua: --report is one of the files of the new mod")
        written.append(report)
    there = [path for path in written if os.path.exists(path)]
    if there and not options.force:
        sys.exit(f"mod_to_lua: {there[0]} is there already{f', and {len(there) - 1} more' if len(there) > 1 else ''}; --force writes over what is there")
    try:
        converter, text = translate(source)
        manifest = converter.new_manifest()
    except c_side.Problem as problem:
        if "mistake of mod_to_lua" in str(problem):
            sys.exit(f"mod_to_lua: {problem}")
        sys.exit(f"mod_to_lua: clang does not take the mod's C as it is; build it first (build_mod.py)\n{problem}")
    if converter.init is None:
        sys.exit("mod_to_lua: no MemoriesModInit in the mod's .c files. Where it is in an object that came without its C (.o), that object cannot be converted:"
                 " the script has to be written anew from what the mod does")
    for one in left_out:
        converter.report.note(None, one)
    try:
        os.makedirs(target, exist_ok=True)
        for path, to in copies:
            os.makedirs(os.path.dirname(to), exist_ok=True)
            shutil.copyfile(path, to)
        with open(os.path.join(target, "main.lua"), "w", encoding="utf-8", errors="surrogateescape", newline="\n") as handle:
            handle.write(text)
        with open(os.path.join(target, "mod.json"), "w", encoding="utf-8", newline="\n") as handle:
            handle.write(json.dumps(manifest, indent=4, ensure_ascii=False) + "\n")
        said = told(converter, target)[0]
        print(said + f"\nWritten: {os.path.join(target, 'main.lua')}")
        if report:
            with open(report, "w", encoding="utf-8", errors="backslashreplace", newline="\n") as handle:
                handle.write(said)
    except OSError as error:
        sys.exit(f"mod_to_lua: {error.filename or target} cannot be written: {error.strerror or error}")
    return 0


def same_drive(a, b):
    return os.path.splitdrive(os.path.realpath(a))[0].lower() == os.path.splitdrive(os.path.realpath(b))[0].lower()


if __name__ == "__main__":
    raise SystemExit(main())
