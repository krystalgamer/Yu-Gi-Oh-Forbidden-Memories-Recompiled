-- A card's text in the lines the game shows it in: broken as src/pc/cards/cards.c encode_description breaks it, at spaces
-- before a line passes twenty letters, and at each "\n". The card view shows eight of them at a time.
local Text = {LETTERS = 20, LINES = 8}

-- The letters a word takes: an icon's code is two wide, a color's none, a glyph's one.
local function letters(word)
    local codes = 0
    word = word:gsub("{f8 0[bB] %x%x}", function() codes = codes + 2 return "" end):gsub("{f8 0[aA] %x%x}", "")
        :gsub("{g %x+}", function() codes = codes + 1 return "" end)
    return (utf8.len(word) or #word) + codes
end

-- The words of a text, each with where it begins; a code has a space in it, and is no two words.
local function next_word(text, at)
    local first, last = at, at
    while last <= #text do
        local code = text:match("^{%a%x?[%x ]*}", last)
        if code then last = last + #code
        elseif text:find("^[ \n]", last) then break
        else last = last + 1 end
    end
    return text:sub(first, last - 1), last
end

-- The lines, {first = , last = }: the bytes of the text in each. The spaces a line is broken at stay at its end, so that
-- every place of the text is in one of them. `room`, `measure` and `space` break another text than a card's by its
-- width: the room of a line, a word's width and a space's.
function Text.lines(text, room, measure, space)
    room, measure, space = room or Text.LETTERS, measure or letters, space or 1
    local lines, first, column, at = {}, 1, 0, 1
    while at <= #text do
        local byte = text:sub(at, at)
        if byte == "\n" then
            lines[#lines + 1] = {first = first, last = at - 1}
            first, column, at = at + 1, 0, at + 1
        elseif byte == " " then
            at = at + 1
        else
            local word, after = next_word(text, at)
            local wide = measure(word)
            if column > 0 and column + space + wide > room then
                lines[#lines + 1] = {first = first, last = at - 1}
                first, column = at, wide
            else
                column = column > 0 and column + space + wide or wide
            end
            at = after
        end
    end
    lines[#lines + 1] = {first = first, last = #text}
    return lines
end

return Text
