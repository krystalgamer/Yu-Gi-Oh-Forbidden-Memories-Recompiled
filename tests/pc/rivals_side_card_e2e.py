#!/usr/bin/env python3
"""A script mod gives a card of the player's deck to the rival, in the running
game: on the field, and in the rival's hand. It stays that card when the board
is made again after a 3D battle, when the rival's hand is laid out, and in a
save state.

    python tests/pc/rivals_side_card_e2e.py --exe tmp/pc/game32/memories-pc

Needs the disc (MEMORIES_DISC). tests/pc/rivals_side_card_test.c goes through
each of the game's functions that set a card up again, the computer's fusion
and hand change among them."""
import argparse
import importlib.util
import json
import shutil
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/pc"))
from yfm_control import Game  # noqa: E402

spec = importlib.util.spec_from_file_location("full_duel", ROOT / "tests/pc/replays/full-duel/session.py")
full_duel = importlib.util.module_from_spec(spec)
spec.loader.exec_module(full_duel)

BLUE_EYES, DARK_MAGICIAN = 1, 35
GIVEN_NUMBER, HAND_NUMBER = 2, 30   # places in the player's deck: below 40, as a draw of the rival's counts
SIDE_SIZE, SIDE_HAND, RECORD_SIZE = 0x20, 0x1A, 28

# As soon as both are on the player's side and the field waits for the player, Dark Magician changes sides: its record as it is,
# with a card object of its own over there.
SCRIPT = """
local game = yfm.game
local function record(i) return game.address("gDuel_aCardRecords") + i * 28 end
local function card(i)
    return game.read(record(i), "u16", 0x16) & 0x8000 ~= 0 and game.read(record(i), "s16", 0xC) or nil
end
function frame()
    if not yfm.duel() or game.read("gDuel_wSceneStateFlags", "u16") & 0xF ~= 5 then return end
    local from, blue, to
    for i = 5, 9 do
        if card(i) == 35 then from = i elseif card(i) == 1 then blue = i end
    end
    for i = 20, 24 do if not card(i) then to = to or i end end
    if not (from and blue and to) then return end
    game.call("DisplayObject_ReleaseIfPresent", game.read(record(from), "pointer", 0))
    for at = 4, 27 do game.write(record(to), "u8", at, game.read(record(from), "u8", at)) end
    game.write(record(to), "u8", 0x18, to)
    game.write(record(from), "pointer", 0, 0)
    game.write(record(from), "u16", 0x16, 0)
    local place = game.address("gDuel_aCardSlotGroundPositions") + to * 4
    local object = game.call("Duel_CreateFieldCardObject", 35, game.read(place, "s16", 0), game.read(place, "s16", 2))
    game.write(record(to), "pointer", 0, object)
    game.write(object, "u8", 0x6A, to)
    game.call("Duel_ApplyCardObjectFlags", object)
    yfm.log("given: %d to %d", from, to)
end
"""
failures = []


def check(name, ok, detail=""):
    print(("ok    " if ok else "FAIL  ") + name + (f": {detail}" if detail and not ok else ""), flush=True)
    if not ok:
        failures.append(name)


def holds(game, record):
    """The card id of a record, and the number of the deck card it points to."""
    data = game.peek("gDuel_aCardRecords", RECORD_SIZE, record * RECORD_SIZE)
    return struct.unpack_from("<h", data, 0xC)[0], \
        (struct.unpack_from("<I", data, 4)[0] - (game.address("gDuel_aDeckCardRecords") & 0xFFFFFFFF)) // 6


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", type=Path, default=ROOT / "tmp/pc/game32" /
                        ("memories-pc.exe" if sys.platform == "win32" else "memories-pc"))
    parser.add_argument("--out", type=Path, default=ROOT / "tmp/pc/rivals-side-card-e2e")
    options = parser.parse_args()
    shutil.rmtree(options.out, ignore_errors=True)
    mod = options.out / "mods/give-away"
    mod.mkdir(parents=True)
    (mod / "mod.json").write_text(json.dumps({"id": "give-away", "name": "Give away", "script": "main.lua",
                                              "script_game": True}), encoding="utf-8")
    (mod / "main.lua").write_text(SCRIPT, encoding="utf-8")
    game = Game(executable=options.exe, out=options.out / "game", mods_dir=options.out / "mods",
                settings={"mod.give-away": 1, "mod.3d-monsters": 0, "mod.hand-camera": 0, "mod.ai-hard-mode": 0,
                          "mod.yamyi-mods": 0}, env={"MEMORIES_LOG": "mods"})
    game.wait_until(lambda g: g.resident("main_menu"), 3000, what="the title")
    game.goto("duel", opponent=2, deck="1-40")
    game.duel_ready(before_deal=lambda g: g.arrange_deck(0, [BLUE_EYES, 21, DARK_MAGICIAN, 38, 4]))
    game.play_card(2, face_up=True)
    game.end_turn()
    game.play_card(0, face_up=True)
    game.step(30)
    given = next((i for i in range(20, 25) if holds(game, i)[0] == DARK_MAGICIAN), None)
    check("the script gave Dark Magician to the rival", given is not None, game.field())
    if given is not None:
        game.shot(options.out / "1-given.png")
        theirs = {i: holds(game, i) for i in range(20, 30) if i != given and game.field()}
        # Blue-eyes against a monster the rival had of its own, in 3D.
        grid = list(game.peek("gDuel_abFieldGridCardRecordIndices", 20))
        target = next(column for column in range(5) if game.field()[1][column] and grid[5 + column] != given)
        column = game.field()[2].index(BLUE_EYES)
        full_duel.attack_3d(game, column, target)
        game.step(60)
        game.shot(options.out / "2-after-battle.png")
        check("after the 3D battle it is Dark Magician still, of the player's deck",
              holds(game, given) == (DARK_MAGICIAN, GIVEN_NUMBER), holds(game, given))
        check("and the rival's own cards are their own", all(holds(game, i) == theirs[i] for i in theirs if i != grid[5 + target]))
        # A card the player has not drawn, in the rival's hand.
        card = game.decks()[0][HAND_NUMBER]
        game.poke("gDuel_aSideStates", struct.pack("<b", HAND_NUMBER), SIDE_SIZE + SIDE_HAND)
        game.save(options.out / "given.state")
        for time in ("", " (from the state)"):
            game.press_until(lambda g: g.turn() == 1 or g.duel_over(), "start", every=60, timeout=1200, what="the turn's end")
            game.wait_until(lambda g: g.phase() == 3, 6000, what="the rival's draw")
            check("the rival's hand has the player's card" + time, holds(game, 15) == (card, HAND_NUMBER), (holds(game, 15), card))
            cursor = game.duel()[1]["deck_cursor"]
            game.wait_until(lambda g: g.phase() not in (2, 3), 6000, what="the rival's hand")
            drawn = game.duel()[1]["hand_slots"]
            check("and what it drew is its own" + time, drawn[1:] and all(slot >= 40 for slot in drawn[1:]), (cursor, drawn))
            game.shot(options.out / "3-rivals-turn.png")
            game.wait_turn(("hand",), 30000)
            if game.turn() == 0 and holds(game, given)[0]:
                check("as the player's turn begins it is Dark Magician still" + time,
                      holds(game, given)[1] == GIVEN_NUMBER, holds(game, given))
            game.load(options.out / "given.state")
    game.quit()
    print(f"{len(failures)} failed" if failures else "all passed")
    return bool(failures)


if __name__ == "__main__":
    sys.exit(main())
