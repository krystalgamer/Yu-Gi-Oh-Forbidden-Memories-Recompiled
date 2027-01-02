#!/usr/bin/env python3
"""A mod's card text longer than the card view, in the running game: the duel's
viewer, Build Deck's and the Library's card page show its first lines and the
game's arrow, Down, Up, L1 and R1 turn it, and the held mouse and a finger drag
it; a save state has the lines on view. A text that fits is as it was.

    python tests/pc/card_text_scroll_e2e.py --exe tmp/pc/game32/memories-pc \\
        [--baseline <a build of master>]

Needs the disc (MEMORIES_DISC). Every line of a test text is one letter, so the
lines on view are read from the game's own letters (gDuelEffect_aEntries)."""
import argparse
import json
import shutil
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/pc"))
from yfm_control import Game  # noqa: E402

ENTRY, ENTRIES, TEXT_TOP, LINE = 0x1C, 600, 80, 12
LONG, FULL, FITS, DISC = 1, 2, 4, 5
LETTERS = "ABCDEFGHIJKLMNOPQRSTUVW"


def lines(count, width):
    return "\n".join(LETTERS[i] * width for i in range(count))


CARDS = [{"replace": LONG, "description": lines(3, 15) + "\n{f8 0A 01}" + "\n".join(LETTERS[i] * 15 for i in range(3, 14))},
         {"replace": FULL, "description": lines(8, 20)},
         {"replace": FITS, "description": lines(8, 12)}]
failures = []


def check(name, ok, detail=""):
    print(("ok    " if ok else "FAIL  ") + name + (f": {detail}" if not ok else ""), flush=True)
    if not ok:
        failures.append(name)


def view(game):
    """The card's text on view: a letter for each line, in the order of their first sight."""
    data = game.peek("gDuelEffect_aEntries", ENTRY * ENTRIES)
    boxes = {}
    for at in range(0, len(data), ENTRY):
        code, x, y = struct.unpack_from("<H10xHH", data, at)
        if data[at + 0x11] & 0x80 and not data[at + 0x11] & 0x60 and TEXT_TOP <= y < 192:
            boxes.setdefault(data[at + 0x12], {}).setdefault(y, []).append((x, code, data[at + 0x16]))
    for rows in boxes.values():
        if sorted(rows) == [TEXT_TOP + LINE * i for i in range(len(rows))] and len(rows) > 5:
            return [(len(row), {code for _, code, _ in row}, {color for _, _, color in row})
                    for _, row in sorted(rows.items())]
    return []


class Text:
    """Which line of the text a letter is, learnt from the first page on."""
    def __init__(self):
        self.seen = []

    def read(self, game):
        out = []
        for count, codes, colors in view(game):
            code = next(iter(codes)) if len(codes) == 1 else None
            if code not in self.seen:
                self.seen.append(code)
            out.append(self.seen.index(code))
        return out


def press(game, key):
    game.press(key, hold=3, after=5)


def turn_through(game, where, total, shown, out):
    text = Text()
    check(f"{where}: the first {shown} lines", text.read(game) == list(range(shown)), text.read(game))
    game.shot(out / f"{where}-top.png")
    press(game, "up")
    check(f"{where}: Up at the start turns nothing", text.read(game) == list(range(shown)), text.read(game))
    press(game, "down")
    check(f"{where}: Down turns a line", text.read(game) == list(range(1, shown + 1)), text.read(game))
    game.save(out / f"{where}.state")
    for _ in range(total):
        press(game, "down")
    end = list(range(total - shown, total))
    check(f"{where}: to the last line and no further", text.read(game) == end, text.read(game))
    game.shot(out / f"{where}-end.png")
    press(game, "l1")
    check(f"{where}: L1 turns a page back", text.read(game)[0] == max(0, total - shown - (shown - 1)), text.read(game))
    press(game, "r1")
    check(f"{where}: R1 a page on", text.read(game) == end, text.read(game))
    game.load(out / f"{where}.state")
    game.step(2)
    check(f"{where}: a state has the lines it was saved with", text.read(game) == list(range(1, shown + 1)), text.read(game))
    press(game, "down")
    check(f"{where}: and turns on from there", text.read(game) == list(range(2, shown + 2)) or total - shown == 1,
          text.read(game))
    return text


def still(game, where, out):
    """A text that fits: the buttons do nothing."""
    before = game.hash()
    rows = len(view(game))
    for key in ("down", "r1", "up", "l1"):
        press(game, key)
    check(f"{where}: a text of {rows} lines that fits stays as it is", game.hash() == before and rows == 8)
    game.shot(out / f"{where}-fits.png")


def start(exe, out, mods, settings=None, env=None, headless=True):
    shutil.rmtree(out, ignore_errors=True)
    game = Game(executable=exe, out=out, mods_dir=mods, env=env, headless=headless, settings={
        "mod.long-texts": 1, "mod.3d-monsters": 0, "mod.hand-camera": 0, "mod.ai-hard-mode": 0, "mod.yamyi-mods": 0,
        "deck_slots": 0, **(settings or {})})
    game.wait_until(lambda g: g.resident("main_menu"), 3000, what="the title")
    return game


def duel(game, hand):
    game.goto("duel", opponent=2, deck=f"{LONG},{FULL},{FITS},{DISC},6-20")
    game.duel_ready(before_deal=lambda g: g.arrange_deck(0, hand))


def open_card(game, slot):
    game._hand_to(slot)
    game.press("triangle", hold=4, after=90)


def close_card(game):
    game.press("circle", hold=4, after=90)


def variants(exe, out):
    """The Library's page with another version of the card (R3) that has a text of its own, the password shown too: that
    text is turned, or stays where it fits, whatever the entry's own card has."""
    small = "abcdefghijklmnopq"
    cards = [{"replace": LONG, "description": lines(14, 15)}, {"replace": FITS, "description": lines(7, 12)}]
    cards += [{"copy": card, "id": f"other{card}", "description": "\n".join(small[i] * 15 for i in range(count)),
               "variant_permille": 1, "variant_label": "Other"} for card, count in ((LONG, 7), (FITS, 12))]
    folder = out / "mods-variants/long-texts"
    folder.mkdir(parents=True)
    (folder / "mod.json").write_text(json.dumps({"id": "long-texts", "name": "Variants", "cards": cards}), encoding="utf-8")
    game = start(exe, out / "variants", folder.parent, {"card_passwords": 1}, {"MEMORIES_DEBUG_CHEST": "3"})
    duel(game, [LONG, FULL, FITS, DISC, 6])
    for card in (LONG, FITS):   # seen: the Library's flags
        flag = 0x120 + card
        at = 0x801D0618 + (flag >> 3)
        game.poke(at, bytes([game.u8(at) | 0x80 >> (flag & 7)]))
    game.goto("library")
    game.step(200)
    for moves, name, count in ((0, "a short one of a long card", 7), (FITS - LONG, "a long one of a short card", 12)):
        for _ in range(moves):
            game.press("right", hold=4, after=30)
        game.press("cross", hold=4, after=400)
        base = view(game)
        game.press("r3", hold=4, after=300)
        text = Text()
        first = text.read(game)
        check(f"library, {name}: its own text", first == list(range(min(count, 8))) and
              not any(row[1] & other[1] for row in view(game) for other in base), (first, base))
        press(game, "down")
        check(f"library, {name}: Down", text.read(game) == (first if count <= 8 else list(range(1, 9))), text.read(game))
        press(game, "r1")
        check(f"library, {name}: to its end", text.read(game) == (first if count <= 8 else list(range(4, 12))), text.read(game))
        game.shot(out / f"library-other-{count}.png")
        game.press("circle", hold=4, after=260)
    game.quit()


def drag(exe, out, mods):
    """The held mouse, and a finger with the touch buttons shown and a wide picture, drag the duel's text three lines on
    and one back, in a window (offscreen), and it is recorded as presses."""
    def opened(name, env, settings, headless):
        game = start(exe, out / name, mods, settings, env, headless)
        duel(game, [LONG, FULL, FITS, DISC, 6])
        open_card(game, 0)
        return game
    game = opened("drag-probe", None, None, True)
    at = game.frame + 20
    game.quit()
    # The offscreen window: the picture twice as big, 426 columns of it with aspect 2, under a bar of 26 pixels.
    for name, touch, settings, x in (("mouse", "", {}, 2 * 230), ("finger", "t", {"aspect": 2, "touch_controls": 1}, 2 * (230 + 53))):
        y = 26 + 2 * 180
        script = f"{at}:{touch}press:{x}:{y},{at + 2}:{touch}drag:{x}:{y - 40},{at + 4}:{touch}drag:{x}:{y - 76}," \
                 f"{at + 40}:{touch}drag:{x}:{y - 52},{at + 60}:{touch}lift:{x}:{y - 52}"
        game = opened(name, {"MEMORIES_SDL_SCRIPT": script}, settings, False)
        text = Text()
        check(f"{name}: the first lines", text.read(game) == list(range(8)))
        recording = out / f"{name}.yfmreplay"
        game.command(f"record {recording}")
        seen = []
        while game.frame < at + 80:
            game.step(1)
            top = text.read(game)[:1]
            if top and top != seen[-1:]:
                seen += top
        game.command("record stop")
        check(f"{name}: three lines on, one by one, and one back", seen == [0, 1, 2, 3, 2], seen)
        game.shot(out / f"{name}.png")
        game.quit()


def fits_walk(exe, out, mods):
    """Picture hashes of two cards whose text fits, a mod's and the disc's, opened, pressed at and closed, and of the
    Library's card page of one."""
    game = start(exe, out, mods)
    duel(game, [FITS, DISC, FULL, LONG, 6])
    seen = []
    step = game.step

    def counted(vblanks=1):
        result = step(vblanks)
        seen.append(game.hash())
        return result
    game.step = counted
    for slot in (0, 1):
        game._hand_to(slot)
        for key in ("triangle", "down", "r1", "up", "circle"):
            press(game, key)
            for _ in range(24):
                game.step(4)
    game.goto("library")
    for _ in range(50):
        game.step(4)
    for key in ("right", "right", "right", "right", "cross", "down", "up", "circle"):
        press(game, key)
        for _ in range(50):
            game.step(4)
    game.quit()
    return seen


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", type=Path, default=ROOT / "tmp/pc/game32" /
                        ("memories-pc.exe" if sys.platform == "win32" else "memories-pc"))
    parser.add_argument("--baseline", type=Path)
    parser.add_argument("--out", type=Path, default=ROOT / "tmp/pc/card-text-scroll-e2e")
    options = parser.parse_args()
    out = options.out.resolve()
    shutil.rmtree(out, ignore_errors=True)
    mod = out / "mods/long-texts"
    mod.mkdir(parents=True)
    (mod / "mod.json").write_text(json.dumps({"id": "long-texts", "name": "Long texts", "cards": CARDS}), encoding="utf-8")

    hand = [LONG, FULL, FITS, DISC, 6]
    game = start(options.exe, out / "game", out / "mods")
    duel(game, hand)
    open_card(game, 0)
    turn_through(game, "duel", 14, 8, out)
    press(game, "up")
    press(game, "up")   # the text's second line: two in the first color, the rest in the other
    colors = [next(iter(row[2])) for row in view(game)]
    for _ in range(4):
        press(game, "down")
    later = {color for row in view(game) for color in row[2]}
    check("duel: a color begun above the lines on view is theirs too, and only from there on",
          colors == [0] * (8 - colors.count(1)) + [1] * colors.count(1) and 0 < colors.count(1) < 8 and later == {1}, (colors, later))
    close_card(game)
    open_card(game, 1)
    rows = len(view(game))
    check("duel: more letters than its box has room for: fewer lines, all of them whole",
          5 < rows < 8 and all(row[0] == 20 for row in view(game)), [row[0] for row in view(game)])
    turn_through(game, "duel-full", 8, rows, out)
    close_card(game)
    open_card(game, 2)
    still(game, "duel", out)
    close_card(game)
    game.play_card(0, face_up=True)   # seen, for the Library

    game.poke("gDuel_awPlayerDeck", struct.pack("<40H", *([LONG] * 3 + [FULL] * 3 + [FITS] * 3 + [DISC] * 31)))
    game.goto("build_deck")
    game.step(120)
    game.press("right", hold=4, after=90)
    game.press("triangle", hold=4, after=120)
    turn_through(game, "build-deck", 14, 8, out)
    close_card(game)

    game.goto("library")
    game.step(200)
    game.press("cross", hold=4, after=400)
    text = turn_through(game, "library", 14, 8, out)
    game.press("circle", hold=4, after=200)
    game.shot(out / "library-closed.png")
    # Again, and Down as soon as the page takes buttons, its text half typed.
    game.press("cross", hold=4, after=0)
    game.wait_until(lambda g: g.u8("gLibrary_State", 1) & 0x1F == 5, 1200, what="the card page")
    typed = view(game)
    press(game, "down")
    rows = view(game)
    check("library: Down while the text is typed turns it, all of it there",
          len(typed) < 8 and len(rows) == 8 and all(row[0] == 15 for row in rows) and
          rows[0][1] == {text.seen[1]}, (typed, rows))
    game.quit()

    variants(options.exe, out)
    drag(options.exe, out, out / "mods")
    if options.baseline:
        mine, theirs = (fits_walk(exe, out / name, out / "mods") for exe, name in
                        ((options.exe, "walk"), (options.baseline, "walk-baseline")))
        differ = next((i for i, (a, b) in enumerate(zip(mine, theirs)) if a != b), None)
        check(f"texts that fit, opened and closed, are the baseline's pictures ({len(mine)})",
              differ is None and len(mine) == len(theirs), f"first at {differ}, {len(mine)}/{len(theirs)}")
    print(f"{len(failures)} failed" if failures else "all passed")
    return bool(failures)


if __name__ == "__main__":
    sys.exit(main())
