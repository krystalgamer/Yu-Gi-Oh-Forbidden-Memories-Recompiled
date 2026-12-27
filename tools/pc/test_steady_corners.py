#!/usr/bin/env python3
"""Live test of Video > Precise geometry (built game with the OpenGL picture and user-supplied disc).

A duel with 3D Monsters' ten monsters, a 3D battle from the debug menu and the
campaign's map, each three times in step: precise geometry off, "Textures" and
"Textures and positions" (notes/pc-build.md, "Steady corners"). VRAM's hash is
the same in all three at every picture, and so are the packets a save state
has: only the picture may know of it. With positions the log must say that
polygons the game leaves out were drawn (that what is drawn has no gaps is not
looked at here), and corners must stand off the whole pixels: the picture is
another than with textures alone.

    python3 tools/pc/test_steady_corners.py [--executable PATH] [--scale 2] [--set msaa=4 ...]
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import shutil
import sys

from model_oracle import OUTCOMES, PROPERTIES
from test_gpu_models import DECK
from yfm_control import Game

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "tmp/pc/steady-corners-test"
PACKETS = ("gGraphics_abPacketBuffers", 0x20000)


def play(executable, out, scale, settings, scene, level):
    """The hashes, the packet buffers at the end, the pictures' names and the log."""
    env = {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "MEMORIES_TRACE": "frames", "MEMORIES_DUMP_PICTURE": "1"}
    if scene == "monsters":
        env["MEMORIES_MOD_3D_MONSTERS_TEST"] = "1"
    settings = {"menu_scale": 1, "touch_controls": 0, "internal_scale": scale, "gpu_models": 0, "mod.3d-monsters": int(scene == "monsters"),
                **settings, "pgxp": level}
    hashes = []
    with Game(executable, out=out, settings=settings, env=env, headless=False, timeout=300) as game:
        if scene == "monsters":
            game.goto("duel", opponent=1, deck=DECK)
            game.duel_ready()
            game.wait_turn(("hand",))
        elif scene == "battle":
            game.goto("debug")
            game.step(30)
            first, second = next(iter(OUTCOMES.values()))
            game.poke("gMain_aAnimatedBattleModels", PROPERTIES.pack(35, first, 0, 0, 0) + PROPERTIES.pack(70, second, 0, 0, 0))
            game.poke("gMain_bReturnMode", bytes([0]))
            game.poke("gMain_bActiveModeState", bytes([1]))
            game.step(700)
        else:
            game.goto("map")
            game.step(60)
            game.pad("up")
        for shot in range(24):
            game.step(10)
            game.shot(f"{shot:02d}.png")
            hashes.append(game.hash())
        packets = game.peek(*PACKETS)
    return hashes, packets, (Path(out) / "game.log").read_text(errors="replace")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--executable", type=Path, default=ROOT / "tmp/pc/game32/memories-pc")
    parser.add_argument("--scale", type=int, default=2)
    parser.add_argument("--set", nargs="*", default=[], metavar="KEY=VALUE", help="settings for all, as msaa=4")
    arguments = parser.parse_args()
    settings = dict(item.split("=", 1) for item in arguments.set)
    shutil.rmtree(OUT, ignore_errors=True)
    ok = True
    for scene in ("monsters", "battle", "map"):
        with ThreadPoolExecutor(3) as pool:
            runs = list(pool.map(lambda level: play(arguments.executable, OUT / scene / str(level), arguments.scale, settings, scene, level), range(3)))
        problems = []
        for level in (1, 2):
            if runs[level][0] != runs[0][0]:
                problems.append(f"VRAM differs at {level}")
            if runs[level][1] != runs[0][1]:
                problems.append(f"the packets differ at {level}")
        if any("nearly edge-on" in runs[level][2] for level in (0, 1)):
            problems.append("polygons the game leaves out were drawn without positions")
        edges = sum(map(int, re.findall(r"pgxp: (\d+) polygons nearly edge-on", runs[2][2])))
        if not edges:
            problems.append("no polygon nearly edge-on")
        other = sum((OUT / scene / "1" / f"{i:02d}.png").read_bytes() != (OUT / scene / "2" / f"{i:02d}.png").read_bytes() for i in range(24))
        if other < 20:
            problems.append(f"only {other} pictures are other than with textures alone")
        print(f"{scene}: {len(runs[0][0])} pictures, {edges} polygons nearly edge-on a frame in the log's samples: {'; '.join(problems) or 'ok'}", flush=True)
        ok = ok and not problems
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
