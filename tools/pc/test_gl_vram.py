#!/usr/bin/env python3
"""The OpenGL picture's copy of VRAM kept without uploading it (notes/pc-build.md, "What a replay costs on a still screen").

The built game, no release's, plays screens twice: as it is, and with MEMORIES_GL_VRAM_COPY=always, which uploads all of VRAM after every
replay and makes every fill in its texture. The pictures and VRAM's hashes, looked at now and then, have to be the same. In the first the
texture is read back wherever nothing went up and compared with VRAM (MEMORIES_GL_VRAM_CHECK), and in the still screens nothing may go up
in most replays, and in a battle most of the moves of its ground's texels are left out. The disc is the user's. No window opens (SDL's offscreen driver). --gles needs OpenGL ES 3 for the executable's word size
on the library path. --each N plays N frames of every screen and compares the picture of every replay by the game's own hash
(MEMORIES_GL_PICTURE_HASHES), as a look at VRAM from outside has all of it uploaded; --env is set in the first of the two only. So is Mesa's Zink tried, whose copies may go before draws that were asked for first:

    LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=zink python3 tools/pc/test_gl_vram.py --screens battle --each 300 [--env MEMORIES_GL_EARLY_COPIES=0]

    python3 tools/pc/test_gl_vram.py [--executable PATH] [--scale 2] [--gles] [--set msaa=4 ...] [--screens options duel ...] [--time]
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
from pathlib import Path
import re
import shutil
import sys

from test_gpu_models import DECK, start_battle
from yfm_control import Game

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "tmp/pc/gl-vram-test"
STILL = ("title", "options", "free_duel", "build_deck", "library", "password", "map", "duel")
MOVING = ("battle", "state")
CHECK = re.compile(r"VRAM check: (\d+) replays without an upload, (\d+) wrong")
PARTS = re.compile(r"OpenGL picture's parts, us per replay: (.*?); (\d+) of the thread's own time; VRAM uploaded (\d+) times in 120, "
                   r"(\d+) fills made in its texture, (\d+) left out; (\d+) moves left out")
PICTURE = re.compile(r"memories-pc: picture \d+: ([0-9a-f]{16})")
REPLAY = re.compile(r"OpenGL picture: (\d+) us per replay")


def go(game, screen):
    if screen in ("duel", "state"):
        game.goto("duel", opponent=1, deck=DECK)
        game.duel_ready()
        game.wait_turn(("hand",))
    elif screen == "battle":
        start_battle(game, 37, 1)
    else:
        game.goto(screen)
    game.step(60)


def play(arguments, screen, way):
    """The looks (picture, VRAM) and the log since the screen was there. way: check, always, or time (as it is, no check, no looks)."""
    out = OUT / f"{screen}-{way}"
    shutil.rmtree(out, ignore_errors=True)
    env = {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "MEMORIES_TRACE": "frames", "MEMORIES_DUMP_PICTURE": "1"}
    if way.startswith("always"):
        env["MEMORIES_GL_VRAM_COPY"] = "always"
    if way == "check":
        env["MEMORIES_GL_VRAM_CHECK"] = "1"
    if arguments.gles:
        env["MEMORIES_GLES"] = "1"
    settings = {"menu_scale": 1, "touch_controls": 0, "internal_scale": arguments.scale, "mod.3d-monsters": 0, **dict(one.split("=", 1) for one in arguments.set)}
    if not way.startswith("always"):
        env.update(one.split("=", 1) for one in arguments.env)
    if way.endswith("each"):
        env["MEMORIES_GL_PICTURE_HASHES"] = "1"
    looks = []
    with Game(arguments.executable, out=out, settings=settings, env=env, headless=False, timeout=600) as game:
        go(game, screen)
        start = len((out / "game.log").read_text(errors="replace"))
        for at in range(arguments.each):
            game.pad(("right", "down", "left", "up")[at // 4 % 4] if at % 40 < 2 else 0)
            game.step(2)
        for at in range(0 if arguments.each else arguments.looks):
            if screen == "state" and at == 1:
                game.save("one.state")
            if screen == "state" and at == 3:
                game.load("one.state")
            game.press(("right", "down", "left", "up")[at % 4], after=arguments.every - 6)
            if "time" not in way:
                looks.append((hashlib.sha1(game.shot(f"{at:03d}.png").read_bytes()).hexdigest(), game.hash()))
    return looks, (out / "game.log").read_text(errors="replace")[start:], (out / "game.log").read_text(errors="replace")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--executable", type=Path, default=ROOT / "tmp/pc/game32/memories-pc")
    parser.add_argument("--scale", type=int, default=2)
    parser.add_argument("--gles", action="store_true")
    parser.add_argument("--set", action="append", default=[], metavar="NAME=VALUE")
    parser.add_argument("--screens", nargs="+", default=[*STILL, *MOVING])
    parser.add_argument("--looks", type=int, default=6)
    parser.add_argument("--every", type=int, default=130, help="VBlanks between two looks")
    parser.add_argument("--time", action="store_true", help="the parts of a replay's time each way, nothing looked at")
    parser.add_argument("--each", type=int, default=0, metavar="N")
    parser.add_argument("--env", action="append", default=[], metavar="NAME=VALUE")
    parser.add_argument("--jobs", type=int, default=2)
    arguments = parser.parse_args()
    ways = ("check-each", "always-each") if arguments.each else ("time", "always-time") if arguments.time else ("check", "always")
    jobs = [(screen, way) for screen in arguments.screens for way in ways]
    ok = True
    with ThreadPoolExecutor(arguments.jobs) as pool:
        done = dict(zip(jobs, pool.map(lambda job: play(arguments, *job), jobs)))
    for screen in arguments.screens:
        if arguments.each:
            (_, log, _), (_, other, _) = done[screen, "check-each"], done[screen, "always-each"]
            looks, others = PICTURE.findall(log), set(PICTURE.findall(other))  # one may start a replay before the other
            apart = [at for at, one in enumerate(looks) if one not in others]
            uploads = [int(one[2]) for one in PARTS.findall(log)]
            ok &= len(apart) <= 1 and len(looks) > arguments.each // 2 and (screen != "battle" or len(set(looks)) > 50)
            print(f"{'WRONG' if len(apart) > 1 else 'same'}: {screen}: {len(apart)} of {len(looks)} pictures apart {apart[:8]}, {len(set(looks))} different ones; uploads in 120: {uploads}")
            continue
        if arguments.time:
            for way in ways:
                log = done[screen, way][1]
                print(f"{screen:10} {way:11} {REPLAY.findall(log)[-1]} us: " + "%s; own %s; uploads %s, fills %s made %s left out, moves %s left out" % PARTS.findall(log)[-1])
            continue
        (looks, log, whole), (others, _, _) = done[screen, "check"], done[screen, "always"]
        same = sum(a == b for a, b in zip(looks, others))
        checks = CHECK.findall(whole)
        parts = PARTS.findall(log)
        still = min((int(one[2]) for one in parts), default=120)
        moves = max((int(one[5]) for one in parts), default=0)
        good = same == len(others) == arguments.looks and checks and checks[-1][1] == "0" and "of the texture are not VRAM's" not in whole
        good = good and (screen not in STILL or still < 12) and (screen != "battle" or moves >= 60)
        ok &= bool(good)
        print(f"{'same' if good else 'WRONG'}: {screen}: {same} of {len(others)} looks, {checks[-1] if checks else 'no'} replays without an upload and wrong ones, "
              f"at least {still} uploads and at most {moves} moves left out in 120")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
