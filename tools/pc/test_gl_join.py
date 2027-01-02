#!/usr/bin/env python3
"""Subtractive primitives in layers and late fills against two passes as they come (src/pc/render/gl_join_fuzz.inc, notes/pc-build.md).

The built game, no release's, draws random lists each way from one VRAM and compares the pictures, with and without anti-aliasing, in widescreen
and with Precise geometry. Then the same with a fault of each kind put in, which it has to find. The disc is the user's. No window opens (SDL's
offscreen driver). OpenGL ES 3 needs a library path for the executable's word size; without --gles the runs that need it are left out,
and with them the late fills, which nothing else has.

    python3 tools/pc/test_gl_join.py [--executable PATH] [--gles] [--lists 200] [--first 1000] [--jobs 2]
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import shutil
import sys

from yfm_control import ControlError, Game

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "tmp/pc/gl-join-test"
RUNS = {  # settings, and whether it is OpenGL ES
    "plain": ({}, False),
    "precise": ({"pgxp": 2}, False),
    "smooth": ({"msaa": 4, "pgxp": 2, "aspect": 2}, False),
    "es": ({"pgxp": 1, "aspect": 2}, True),
    "es-smooth": ({"msaa": 4, "pgxp": 2}, True),
    "es-smooth-wide": ({"msaa": 4, "aspect": 2}, True),
}
FAULTS = {  # gl_join.inc's JOIN_FAULTs; what has to differ then
    1: ("the grid's layers are not kept", "layers"),
    2: ("a triangle marks one cell of a row", "layers"),
    3: ("every palette is taken for one without an opaque colour", "layers"),
    4: ("the copy of VRAM does not hear of a load", "layers"),
    5: ("late fills do not reach VRAM's texture", "late"),
    6: ("late fills are left out of a target that the flush does not draw into", "late"),
    7: ("a fill is left out of VRAM's texture where something was written since", "layers"),
    8: ("a move is left out where something was drawn since", "layers"),
}
END = re.compile(r"fuzz: (\d+) lists at .*?: (\d+) differ by layers, (\d+) with late fills, (\d+) with both; (\d+) subtractive triangles in layers, "
                 r"(\d+) with opaque texels, in (\d+) draws; OpenGL error 0x0\b")


def run(arguments, name, settings, gles, fault=0):
    out = OUT / name
    shutil.rmtree(out, ignore_errors=True)
    env = {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "MEMORIES_GL_FUZZ": f"{arguments.first}:{arguments.lists}:{fault}",
           "LP_NUM_THREADS": "0"}  # Mesa's llvmpipe with several threads reads old words after a move, now and then: the same list, drawn twice, is not the same
    if gles:
        env["MEMORIES_GLES"] = "1"
    try:
        with Game(arguments.executable, out=out, env=env, headless=False, timeout=3000, command_timeout=3000,
                  settings={"menu_scale": 1, "touch_controls": 0, "internal_scale": arguments.scale, **settings}) as game:
            game.step(200)
    except ControlError:
        pass  # the test ends the game
    log = (out / "game.log").read_text(errors="replace")
    found = END.search(log)
    return tuple(map(int, found.groups())) if found else None, [line for line in log.splitlines() if "fuzz: list" in line]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--executable", type=Path, default=ROOT / "tmp/pc/game32/memories-pc")
    parser.add_argument("--scale", type=int, default=2)
    parser.add_argument("--gles", action="store_true")
    parser.add_argument("--first", type=int, default=1000)
    parser.add_argument("--lists", type=int, default=200)
    parser.add_argument("--jobs", type=int, default=2)
    arguments = parser.parse_args()
    jobs = [(name, settings, gles, 0) for name, (settings, gles) in RUNS.items() if arguments.gles or not gles]
    for fault, (_, by) in FAULTS.items():
        if arguments.gles or by == "layers":
            jobs.append((f"fault-{fault}", *(RUNS["es-smooth-wide"] if by == "late" else RUNS["plain"]), fault))
    ok = True
    with ThreadPoolExecutor(arguments.jobs) as pool:
        for (name, _, _, fault), (counts, lines) in zip(jobs, pool.map(lambda job: run(arguments, *job), jobs)):
            if not counts:
                ok, said = False, "WRONG: it did not come to its end (a release's game has no such test)"
            elif fault:
                caught = counts[1 if FAULTS[fault][1] == "layers" else 2]
                ok &= caught > 0
                said = f"{FAULTS[fault][0]}: {f'found in {caught} lists of {counts[0]}' if caught else 'NOT FOUND'}"
            else:
                wrong = any(counts[1:4]) or not counts[4]
                ok &= not wrong
                said = (f"{counts[0]} lists, {counts[4]} subtractive triangles, {counts[5]} with opaque texels, in {counts[6]} draws: "
                        + (f"WRONG: {counts[1]} lists differ by layers, {counts[2]} with late fills, {counts[3]} with both; {lines[:3]}" if wrong else "ok"))
            print(f"{name}: {said}", flush=True)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
