#!/usr/bin/env python3
"""Live test of Video > Precise geometry (built game with the OpenGL picture and user-supplied disc).

A duel with 3D Monsters' ten monsters, a 3D battle from the debug menu and the
campaign's map, each three times in step: precise geometry off, "Textures" and
"Textures and positions" (notes/pc-build.md, "Steady corners"). VRAM's hash is
the same in all of them at every picture, and so are the packets a save state
has: only the picture may know of it. With positions the log must say that
polygons the game leaves out were handed over, that no corner was looked up by
its word where the game's code puts all of them, and corners must stand off the
whole pixels: the picture is another than with textures alone.

That those polygons are drawn, and where the table has them, the monsters say:
once more with positions and Video > 3D models on the GPU, which finds them and
their places by itself, and every picture must be the same. Then the setting is
turned down in play, from positions to textures and to off, with the monsters
drawn either way: from a few frames after, the pictures must be those of a game
that never had it higher. And a state of a battle is loaded in the middle of
that battle, eight times, and from the debug menu: its first frame must be the
same picture, with nothing of the frame it replaces.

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
SHOTS, TURNED = 24, 6


def play(executable, out, scale, settings, scene, level, gpu=0, down=None):
    """The hashes, the packet buffers at the end the log and the frame of picture TURNED. `down`: a frame, and what `pgxp` is turned to there."""
    env = {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "MEMORIES_TRACE": "frames", "MEMORIES_DUMP_PICTURE": "1"}
    if scene == "monsters":
        env["MEMORIES_MOD_3D_MONSTERS_TEST"] = "1"
    if down:
        env["MEMORIES_REPLAY_HOLD_AT"] = "%d:pgxp=%d" % down
    settings = {"menu_scale": 1, "touch_controls": 0, "internal_scale": scale, "gpu_models": gpu, "mod.3d-monsters": int(scene == "monsters"),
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
        for shot in range(SHOTS):
            game.step(10)
            if shot == TURNED:
                turned = game.frame
            game.shot(f"{shot:02d}.png")
            hashes.append(game.hash())
        packets = game.peek(*PACKETS)
    return hashes, packets, (Path(out) / "game.log").read_text(errors="replace"), turned


def same(one, other, first=0):
    """The pictures from `first` on that are not the same in two runs."""
    return [i for i in range(first, SHOTS) if (OUT / one / f"{i:02d}.png").read_bytes() != (OUT / other / f"{i:02d}.png").read_bytes()]


def loaded(arguments, settings):
    """The first frame of a battle's state, loaded in that battle and where there was nothing to be seen."""
    out = OUT / "loaded"
    env = {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "MEMORIES_DUMP_PICTURE": "1"}
    settings = {"menu_scale": 1, "touch_controls": 0, "internal_scale": arguments.scale, "mod.3d-monsters": 0, **settings, "pgxp": 2}
    with Game(arguments.executable, out=out, settings=settings, env=env, headless=False, timeout=300) as game:
        game.goto("debug")
        game.step(30)
        first, second = next(iter(OUTCOMES.values()))
        game.poke("gMain_aAnimatedBattleModels", PROPERTIES.pack(35, first, 0, 0, 0) + PROPERTIES.pack(70, second, 0, 0, 0))
        game.poke("gMain_bReturnMode", bytes([0]))
        game.poke("gMain_bActiveModeState", bytes([1]))
        game.step(700)
        state = game.save("battle.state")
        for load in range(8):
            game.step(20 + load * 7)
            game.load(state)
            game.step(2)
            game.shot(f"{load}.png")
        game.goto("debug")
        game.step(60)
        game.load(state)
        game.step(2)
        game.shot("nothing.png")
    want = (out / "nothing.png").read_bytes()
    wrong = [load for load in range(8) if (out / f"{load}.png").read_bytes() != want]
    print(f"a state loaded over a battle: {'the first frame is another in ' + str(len(wrong)) + ' of 8, ' + str(wrong) if wrong else 'ok'}", flush=True)
    return not wrong


def drawn(arguments, settings, turned):
    """The monsters by the CPU and by the GPU with positions, and turned down from there."""
    jobs = {"monsters/gpu": (2, 1, None), "monsters/gpu-1": (1, 1, None), "monsters/gpu-0": (0, 1, None),
            "monsters/gpu-to-1": (2, 1, (turned, 1)), "monsters/gpu-to-0": (2, 1, (turned, 0)),
            "monsters/to-1": (2, 0, (turned, 1)), "monsters/to-0": (2, 0, (turned, 0))}
    with ThreadPoolExecutor(3) as pool:
        list(pool.map(lambda job: play(arguments.executable, OUT / job[0], arguments.scale, settings, "monsters", *job[1]), jobs.items()))
    pairs = [("monsters/2", "monsters/gpu", 0, "by the GPU with positions"),
             ("monsters/gpu-1", "monsters/gpu-to-1", TURNED + 1, "by the GPU, turned down to textures"),
             ("monsters/gpu-0", "monsters/gpu-to-0", TURNED + 1, "by the GPU, turned off"),
             ("monsters/1", "monsters/to-1", TURNED + 1, "turned down to textures"),
             ("monsters/0", "monsters/to-0", TURNED + 1, "turned off")]
    ok = True
    for one, other, first, what in pairs:
        wrong = same(one, other, first)
        print(f"monsters, {what}: {'the picture differs in ' + str(len(wrong)) + ' of ' + str(SHOTS - first) + ', ' + str(wrong[:5]) if wrong else 'ok'}", flush=True)
        ok = ok and not wrong
    return ok


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--executable", type=Path, default=ROOT / "tmp/pc/game32/memories-pc")
    parser.add_argument("--scale", type=int, default=2)
    parser.add_argument("--set", nargs="*", default=[], metavar="KEY=VALUE", help="settings for all, as msaa=4")
    arguments = parser.parse_args()
    settings = dict(item.split("=", 1) for item in arguments.set)
    shutil.rmtree(OUT, ignore_errors=True)
    ok, turned = True, 0
    for scene in ("monsters", "battle", "map"):
        with ThreadPoolExecutor(3) as pool:
            runs = list(pool.map(lambda level: play(arguments.executable, OUT / scene / str(level), arguments.scale, settings, scene, level), range(3)))
        turned = runs[0][3] if scene == "monsters" else turned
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
        other = sum((OUT / scene / "1" / f"{i:02d}.png").read_bytes() != (OUT / scene / "2" / f"{i:02d}.png").read_bytes() for i in range(SHOTS))
        looked_up = [int(found) for found in re.findall(r"pgxp: \d+ precise vertex words per DrawOTag \(\d+ by address, (\d+) by value", runs[2][2])]
        if scene == "battle" and (not looked_up or looked_up[-1]):
            problems.append(f"corners found by their words alone: {looked_up[-1:]}")
        if other < 20:
            problems.append(f"only {other} pictures are other than with textures alone")
        print(f"{scene}: {len(runs[0][0])} pictures, {edges} polygons nearly edge-on a frame in the log's samples: {'; '.join(problems) or 'ok'}", flush=True)
        ok = ok and not problems
    ok = drawn(arguments, settings, turned) and ok
    ok = loaded(arguments, settings) and ok
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
