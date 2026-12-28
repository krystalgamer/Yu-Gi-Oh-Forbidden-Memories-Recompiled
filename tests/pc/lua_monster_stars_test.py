#!/usr/bin/env python3
"""A monster of 3D Monsters (mods/3d-monsters) fights with the attack that the game's own 3D battle
plays for the same card and Guardian Star: CTest's. Skipped (77) without the game (YFM_EXECUTABLE, else
tmp/pc/game32/memories-pc[.exe]), its mods or the disc (MEMORIES_DISC).

A card has two attacks, rows 3 and 4 of its model, one for each of its stars (guardian_star_selection + 3). A Blue-Eyes White
Dragon is put down with each star the way a player does it, stands in attack and in defense, and attacks another, which has
either star, stands in either position and is weaker, or stronger and strikes back. Each of those battles is fought from one
save state as the 3D battle (Square) and by the script on the field, on the big cards and on both.

--shots FOLDER keeps pictures of the two attacks on the field. --mod FOLDER plays another copy of the mod, as one in a player's mods folder."""

from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import shutil
import struct
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/pc"))
import yfm_control  # noqa: E402

BUILD = ROOT / "tmp/pc/game32"
EXECUTABLE = Path(os.environ.get("YFM_EXECUTABLE") or BUILD / ("memories-pc.exe" if sys.platform == "win32" else "memories-pc"))
CARD = 1
RECORDS, RECORD = "gDuel_aCardRecords", yfm_control.RECORD_SIZE
MODIFIER, FLAGS = 0x12, 0x16               # duel_card.h
DEFENSE, FACE_DOWN, STAR_2 = 0x800, 0x1000, 0x200
SLOT, SLOT_ROW = 0xE20, 0xBF5              # model.h: a ModelSlot, and its current_animation_row
WAYS = {"on the big cards": 1, "on the field": 2, "on both": 3}


def monster(game: yfm_control.Game, side: int) -> int:
    """The record of the side's first monster."""
    return next(15 * side + place for place in yfm_control.MONSTER_RECORDS
                if game.u16(RECORDS, (15 * side + place) * RECORD + FLAGS) & yfm_control.CARD_OCCUPIED)


def flags(game: yfm_control.Game, record: int) -> int:
    return game.u16(RECORDS, record * RECORD + FLAGS)


def same_deck(game: yfm_control.Game) -> None:
    """The opponent's deck is the player's, forty of the card."""
    deck = bytearray(game.peek("gDuel_aDeckCardRecords", 80 * 6))
    for card in range(40, 80):
        for byte in (0, 1, 3):             # the id and its data, as arrange_deck
            deck[6 * card + byte] = deck[byte]
    game.poke("gDuel_aDeckCardRecords", bytes(deck))


def text(game: yfm_control.Game) -> str:
    return game.log_path.read_text(errors="replace")


def loaded(log: str) -> set[int]:
    """The stars, 1 and 2, that the card's models were loaded with."""
    return {int(star) + 1 for star in re.findall(rf"card {CARD} stance (\d) loaded", log)}


def put_down(game: yfm_control.Game, star: int, state: Path, shots: Path | None, wrong: list[str]) -> tuple[int, int]:
    """Put down with this star, by the pad, and in defense and back; then its attack on the opponent's monster about to be
    confirmed. The two records."""
    game.goto("duel", opponent=1, deck=str(CARD))
    game.duel_ready(before_deal=same_deck)
    said = len(text(game))
    game.play_card(0, face_up=True, star=star - 1)
    own = monster(game, 0)
    assert bool(flags(game, own) & STAR_2) == (star == 2), f"put down with star {star}, the record has {flags(game, own):#x}"
    game.step(60)
    if loaded(text(game)[said:]) != {star}:
        wrong.append(f"put down with star {star}, the monster is that of {loaded(text(game)[said:])}")
    game.end_turn()
    assert not game.duel_over() and flags(game, own) & yfm_control.CARD_OCCUPIED, "the monster did not last a turn"
    game.play_card(0)
    foe = monster(game, 1)
    field = game.field()
    game.wait_turn(("field",))
    for _ in range(4):
        if game.u8(yfm_control.FIELD_CURSOR + 1) == 2:
            break
        game.press("up", hold=4, after=16)
    grid = game.peek("gDuel_abFieldGridCardRecordIndices", 20)
    game._cursor_to(yfm_control.FIELD_CURSOR, list(grid[10:15]).index(own), "field")
    said = len(text(game))
    game.press("l1", hold=4, after=60)     # into defense
    assert flags(game, own) & DEFENSE and bool(flags(game, own) & STAR_2) == (star == 2), hex(flags(game, own))
    if shots:
        game.shot(shots / f"star{star}-in-defense.png")
    game.press("l1", hold=4, after=60)
    assert not flags(game, own) & DEFENSE
    if not loaded(text(game)[said:]) <= {star}:
        wrong.append(f"in defense the monster of star {star} is loaded again as that of {loaded(text(game)[said:])}")
    game.press("cross", hold=4, after=40)
    target = list(grid[5:10]).index(foe)
    assert field[1][target] == CARD
    game._cursor_to(yfm_control.TARGET_CURSOR, target, "target")
    game.step(20)
    game.save(state)
    return own, foe


def in_the_battle(game: yfm_control.Game) -> dict[int, set[int]]:
    """The attack rows, 3 or 4, that each side plays in the 3D battle that is about to begin."""
    rows: dict[int, set[int]] = {0: set(), 1: set()}
    game.press("square", hold=4, after=0)
    game.wait_until(lambda g: g.mode() == yfm_control.MODE["animated_battle"], 1500, what="the 3D battle")
    for _ in range(800):
        game.step(8)                       # a row lasts for longer
        if game.mode() != yfm_control.MODE["animated_battle"]:
            return rows
        for side in (0, 1):
            row = game.u8("gModel_aSlots", side * SLOT + SLOT_ROW)
            if row in (3, 4):
                rows[side].add(row)
    raise AssertionError("the 3D battle did not end")


def by_the_script(game: yfm_control.Game, shots: Path | None) -> tuple[dict[int, set[int]], set[int]]:
    """The same of the script's fight, and the stars that its models were loaded with."""
    said = len(text(game))
    game.press("cross", hold=4, after=4)
    for frame in range(0, 2400, 10):
        game.step(10)
        if shots and 60 <= frame <= 400:
            game.shot(shots / f"{frame:04d}.png")
        if game.phase() != yfm_control.DUEL_PHASES["battle"] and frame > 100:
            break
    log = text(game)[said:]
    rows: dict[int, set[int]] = {0: set(), 1: set()}
    for side, row in re.findall(r"attack: side (\d) plays row (\d)", log):
        if row in "34":
            rows[int(side)].add(int(row))
    return rows, loaded(log)


def play(way: str | None, star: int, work: Path, mod: Path | None, shots: Path | None,
         wrong: list[str]) -> dict[tuple, dict[int, set[int]]]:
    """Every battle of a monster of this star, `way` the script's or None for the 3D battle: the rows of each. In a game of
    its own: the script goes on with the models that it has, and here it is to load them."""
    out, result = work / f"{way or '3D battle'} {star}".replace(" ", "-"), {}
    if mod:
        shutil.copytree(mod, out / "user/mods/3d-monsters")
    settings = {"mod.hand-camera": 0, "mod.3d-monsters": 1, "mod.3d-monsters.battle": 1,
                "mod.3d-monsters.attack": WAYS.get(way, 0), "mod.3d-monsters.effects": 1,
                "mod.3d-monsters.board": 1}    # they stand seen from above too, where a card is turned to defense
    with yfm_control.Game(EXECUTABLE, out=out, settings=settings, env={"SDL_AUDIODRIVER": "dummy", "MEMORIES_TRACE": "mods"}) as game:
        state = out / f"star{star}.state"
        own, foe = put_down(game, star, state, shots if way == "on the field" else None, wrong)
        for its in (1, 2):
            for position in ("attack", "defense"):
                for stronger in (True, False):
                    game.load(state)
                    game.poke(RECORDS, struct.pack("<h", 1500 if stronger else -1500), own * RECORD + MODIFIER)
                    now = flags(game, foe) & ~(DEFENSE | FACE_DOWN | STAR_2)
                    now |= (DEFENSE if position == "defense" else 0) | (STAR_2 if its == 2 else 0)
                    game.poke(RECORDS, struct.pack("<H", now), foe * RECORD + FLAGS)
                    case = (star, its, position, stronger)
                    if way is None:
                        result[case] = in_the_battle(game)
                        continue
                    folder = None
                    if shots and way == "on the field" and its == 1 and position == "attack" and stronger:
                        folder = shots / f"star{star}"
                        folder.mkdir(parents=True, exist_ok=True)
                    result[case], stars = by_the_script(game, folder)
                    if not stars <= {star, its}:
                        wrong.append(f"{way}, {case}: models of the stars {stars}")
        assert "script error" not in text(game), re.search(r".*script error.*", text(game)).group(0)
    return result


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--shots", type=Path)
    parser.add_argument("--mod", type=Path)
    options = parser.parse_args()
    if options.shots:
        options.shots = options.shots.resolve()    # a relative path is one in the game's folder
        options.shots.mkdir(parents=True, exist_ok=True)
    if not (EXECUTABLE.parent / "mods/3d-monsters").is_dir() or not EXECUTABLE.is_file() or not os.environ.get("MEMORIES_DISC"):
        print("lua_monster_stars_test: skipped: needs the game, its mods and MEMORIES_DISC")
        return 77
    wrong: list[str] = []
    with tempfile.TemporaryDirectory(prefix="memories-stars-") as folder, ThreadPoolExecutor(4) as pool:
        runs = {(way, star): pool.submit(play, way, star, Path(folder), options.mod, options.shots, wrong)
                for way in (None, *WAYS) for star in (1, 2)}

        def rows(way):
            found = {}
            for star in (1, 2):
                try:
                    found.update(runs[way, star].result())
                except (AssertionError, yfm_control.ControlError) as why:
                    wrong.append(f"{way or 'the 3D battle'}: {why}")
            return found
        battle = rows(None)
        for case, played in battle.items():
            star, its, position, stronger = case
            back = position == "attack" and not stronger     # the attacked strikes back
            if played != {0: {star + 2}, 1: {its + 2} if back else set()}:
                wrong.append(f"the 3D battle, {case}: rows {played}")
        for way in WAYS:
            fights = rows(way)
            for case, played in fights.items():
                if case in battle and played != battle[case]:
                    wrong.append(f"{way}, {case}: rows {played}, in the 3D battle {battle[case]}")
            print(f"lua_monster_stars_test: {way}: {len(fights.keys() & battle.keys())} battles compared with the 3D battle", flush=True)
    for line in wrong:
        print("lua_monster_stars_test:", line)
    print("lua_monster_stars_test:", f"{len(wrong)} wrong" if wrong else "passed")
    return 1 if wrong else 0


if __name__ == "__main__":
    raise SystemExit(main())
