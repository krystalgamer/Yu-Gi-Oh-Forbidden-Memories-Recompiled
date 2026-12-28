#!/usr/bin/env python3
"""A mod in C in the built game: the mods that ship are scripts, and a modder's C goes on working.

examples/mods/quiet-sounds is built by build_mod.py for this game, put in a player's mods folder and turned on. It has to load; its
function has to be the one that the game calls, with the volume that its settings give in a duel and out of one; the game's
own has to play each sound; and with the mod turned off nothing of it is called. Needs the game and MEMORIES_DISC."""

from __future__ import annotations

import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/pc"))
import yfm_control  # noqa: E402

BUILD = ROOT / "tmp/pc/game32"
EXECUTABLE = Path(os.environ.get("YFM_EXECUTABLE") or BUILD / ("memories-pc.exe" if sys.platform == "win32" else "memories-pc"))
MOD = "quiet-sounds"


def target() -> str:
    """build_mod.py's for this game, by its header."""
    head = EXECUTABLE.read_bytes()[:4096]
    if head[:2] == b"MZ":
        at = int.from_bytes(head[0x3C:0x40], "little")
        return "x86_64-windows" if head[at + 4:at + 6] == b"\x64\x86" else "i386"
    return "x86_64-linux" if head[4] == 2 else "i386"


def sounds(work: Path, on: int) -> tuple[list[tuple[int, str, int, int]], str]:
    """What the mod says of each sound: its number, where, its volume and what it was."""
    out = work / f"on{on}"
    shutil.copytree(work / MOD, out / "user/mods" / MOD)
    settings = {"mod.3d-monsters": 0, "mod.hand-camera": 0, f"mod.{MOD}": on, f"mod.{MOD}.elsewhere": 20, f"mod.{MOD}.duel": 60}
    with yfm_control.Game(EXECUTABLE, out=out, settings=settings, env={"SDL_AUDIODRIVER": "dummy", "MEMORIES_TRACE": "mods"}) as game:
        game.goto("build_deck", deck="1-40")
        game.step(300)
        for key in ("down", "down", "up"):
            game.press(key, after=20)
        game.goto("duel", opponent=1, deck="1-40")
        game.duel_ready()
        for key in ("right", "right", "left"):
            game.press(key, after=20)
    log = game.log_path.read_text(errors="replace")   # once it has ended: what it says takes a moment to be in the file
    return [(int(sound), where, int(volume), int(was)) for sound, where, volume, was in
            re.findall(rf"{MOD}: sound (\d+), (in a duel|elsewhere), volume (\d+) of (\d+)", log)], log


def main() -> int:
    if not EXECUTABLE.is_file() or not os.environ.get("MEMORIES_DISC"):
        print("c_mod_test: skipped: needs the game and MEMORIES_DISC")
        return 77
    with tempfile.TemporaryDirectory(prefix="memories-c-mod-") as folder:
        work = Path(folder)
        shutil.copytree(ROOT / "examples/mods" / MOD, work / MOD)
        subprocess.run([sys.executable, str(ROOT / "tools/pc/build_mod.py"), str(work / MOD), "--target", target(),
                        "--game", str(EXECUTABLE.parent)], cwd=ROOT, check=True)
        said, log = sounds(work, 1)
        assert re.search(rf"{MOD}: loaded .*\.o", log), "the mod did not load"
        for where, percent in (("elsewhere", 20), ("in a duel", 60)):
            here = [(volume, was) for _, place, volume, was in said if place == where]
            assert here and all(volume == was * percent // 100 for volume, was in here), (where, here)
        # The port's log has a sound that is played again and again once.
        assert all(f"audio: sfx 0x{sound:X} plays" in log for sound, *_ in said), "the game's own function did not play them"
        said, log = sounds(work, 0)
        assert not said and "audio: sfx" in log, "it is called with the mod off"
    print("c_mod_test: passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
