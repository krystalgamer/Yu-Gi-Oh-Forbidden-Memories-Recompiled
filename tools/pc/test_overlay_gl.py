#!/usr/bin/env python3
"""The GPU's ways of drawing the mods' overlays against each other (tests/pc/overlay_gl_test.c), on Linux.

The fixed pipeline, the core profile that macOS has, and with --gles OpenGL ES 3, which needs a library path for 32-bit programs.
Wants the SDL that build_game32.py made. No window opens (SDL's offscreen driver).

    python3 tools/pc/test_overlay_gl.py [--gles]
"""
import argparse
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--gles", action="store_true")
    arguments = parser.parse_args()
    out = ROOT / "tmp/pc/overlay-gl-test"
    out.mkdir(parents=True, exist_ok=True)
    include = next((ROOT / "tmp/pc/sdl-source").glob("SDL3-*/include"))
    # The 32-bit library of the game's own sysroot, or the machine's.
    held = ROOT / "tmp/pc/linux-sysroot/usr/lib/i386-linux-gnu/libGL.so.1"
    gl = ["-Wl,--allow-shlib-undefined", str(held)] if held.exists() else ["-lGL"]
    subprocess.run(["cc", "-m32", "-std=gnu11", "-O2", "-Wall", "-DMEMORIES_PC", "-Isrc", f"-I{include}", "tests/pc/overlay_gl_test.c",
                    "src/pc/render/overlay_gl.c", "tmp/pc/sdl-m32-portable/libSDL3.a", *gl, "-ldl", "-lpthread", "-lm",
                    "-o", str(out / "overlay_gl_test")], cwd=ROOT, check=True)
    env = {"SDL_VIDEODRIVER": "offscreen", **os.environ}
    return subprocess.run([str(out / "overlay_gl_test"), *(["gles"] if arguments.gles else [])], cwd=ROOT, env=env, timeout=120).returncode


if __name__ == "__main__":
    sys.exit(main())
