#!/usr/bin/env python3
"""Free Duel with a mod's locked duelists, before and after the unlock cheat,
in the running game.

    python tests/pc/unlock_cheat_e2e.py --exe tmp/pc/game32/memories-pc

Needs the disc (MEMORIES_DISC). The cheat is a row of the window's menu, which
the control channel does not reach, so the flags it sets are set here
(tests/pc/cheats_unlock_test.c holds the cheat to them)."""
import argparse
import json
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/pc"))
from yfm_control import Game  # noqa: E402

STORY_FLAGS, FREE_DUEL, CHEAT = 0x801D0618, 0x6E0, 0x6E0 + 39
SETO = {"beat": "Seto", "wins": 3}
DUELISTS = [{"id": "open", "copy": "Simon Muran"}, {"id": "locked", "copy": "Heishin", "unlock": SETO},
            {"id": "tower", "copy": "Teana", "tower_only": True},
            {"id": "kept", "copy": "Jono", "unlock": SETO, "cheat_unlock": False},
            {"id": "given", "copy": "Pegasus", "tower_only": True, "cheat_unlock": True},
            {"replace": "Nitemare", "unlock": SETO}]
NITEMARE = 38
failures = []


def check(name, ok, detail=""):
    print(("ok    " if ok else "FAIL  ") + name + (f": {detail}" if not ok else ""), flush=True)
    if not ok:
        failures.append(name)


def grid(game, picture):
    """Who is on the grid: the five the mod adds, and Nitemare."""
    game.goto("free_duel")
    game.step(90)
    added = game.peek("gFreeDuel_abExtraAvailable", 45)[40:45]
    shown = [bool(one) for one in added] + [bool(game.peek("gFreeDuel_abGridAvailable", 40)[NITEMARE])]
    game.press("cross", hold=4, after=30)   # SELECT OPPONENT!
    game.press("r1", hold=4, after=70)
    game.shot(picture)
    return shown


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", type=Path, default=ROOT / "tmp/pc/game32" /
                        ("memories-pc.exe" if sys.platform == "win32" else "memories-pc"))
    parser.add_argument("--out", type=Path, default=ROOT / "tmp/pc/unlock-cheat-e2e")
    options = parser.parse_args()
    out = options.out.resolve()
    shutil.rmtree(out, ignore_errors=True)
    mod = out / "mods/locked"
    mod.mkdir(parents=True)
    (mod / "mod.json").write_text(json.dumps({"id": "locked", "name": "Locked", "duelists": DUELISTS}), encoding="utf-8")
    game = Game(executable=options.exe, out=out / "game", mods_dir=out / "mods", env={"MEMORIES_TRACE": "mods"},
                settings={"mod.locked": 1, "mod.3d-monsters": 0, "mod.hand-camera": 0, "mod.ai-hard-mode": 0,
                          "mod.yamyi-mods": 0, "deck_slots": 0})
    game.wait_until(lambda g: g.resident("main_menu"), 3000, what="the title")
    game.goto("duel", opponent=1, deck="1-40")   # a save in play
    game.step(30)
    before = grid(game, out / "1-before.png")
    check("before the cheat only the one without conditions is there", before == [True] + [False] * 5, before)
    for flag in range(FREE_DUEL + 1, CHEAT + 1):
        at = STORY_FLAGS + (flag >> 3)
        game.poke(at, bytes([game.u8(at) | 0x80 >> (flag & 7)]))
    after = grid(game, out / "2-after.png")
    check("after it the locked one, the one the tower's entry gives and the replaced one too",
          after == [True, True, False, False, True, True], after)
    game.quit()
    print(f"{len(failures)} failed" if failures else "all passed")
    return bool(failures)


if __name__ == "__main__":
    sys.exit(main())
