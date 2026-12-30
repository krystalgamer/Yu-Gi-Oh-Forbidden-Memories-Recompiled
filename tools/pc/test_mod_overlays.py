#!/usr/bin/env python3
"""Live test of the mods' overlays as the window shows them (built game and user-supplied disc; src/pc/render/overlay_gl.h).

A script mod draws over the game's picture what overlays are made of: opaque and clear fills, one over another, pictures with clear
edges stretched and shrunk and faded, a picture whose pixels change every frame, text, clips. The window is saved with the CPU
drawing them on its canvas (MEMORIES_OVERLAY_CPU=1), which is what the GPU has to give: pixel by pixel within NEAR, and the very same
where the mod draws nothing. In OpenGL ES the overlays are drawn in the context of SDL's renderer, which draws the picture before
them and the menu and the HUD after: those must be whole, with the menu open, with an effect on the picture, and once the context
was lost. Where the GPU refuses, the window must be the canvas's to the last bit. VRAM is the same in all of them.

The log has to say which of the two drew: a machine without OpenGL ES 3 would compare the CPU with itself.

No window opens (SDL's offscreen driver). --gles needs a library path with OpenGL ES 3 for the executable's word size.

    python3 tools/pc/test_mod_overlays.py [--executable PATH] [--gles] [--scale 2] [--frame 700] [--only NAME ...]
"""
import argparse
import json
from pathlib import Path
import re
import shutil
import sys

from yfm_control import EXECUTABLE, Game

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "tmp/pc/mod-overlays-test"
# The most a pixel's red, green or blue may be off the canvas's: each blends in 8 bits, one after another over the picture there, over
# nothing first here; and a stretched picture's texels are weighed by the GPU in its own steps. And the mean over the window.
NEAR, MEAN = 6, 0.25
GPU = "the mods' overlays are drawn by the GPU"
CPU = "the mods' overlays are drawn by the CPU"

SCRIPT = """
local frames = 0
local function made(w, h, pixel)
    local rows = {}
    for y = 0, h - 1 do for x = 0, w - 1 do rows[#rows + 1] = string.char(pixel(x, y)) end end
    return table.concat(rows)
end
local function disc(x, y) -- clear outside, with a soft edge; red goes across and blue down
    local far = math.sqrt((x - 15.5) ^ 2 + (y - 15.5) ^ 2)
    local alpha = math.max(0, math.min(255, math.floor((15 - far) * 80)))
    return x * 8, 40, y * 8, alpha
end
local ball = yfm.draw.image(32, 32, made(32, 32, disc))
local wide = yfm.draw.image(100, 4, made(100, 4, function(x, y) return 255, x * 2, 0, 255 end))
local live = yfm.draw.image(16, 16, made(16, 16, function(x, y) return 0, 0, 0, 255 end))

function frame()
    frames = frames + 1
    live = yfm.draw.image(16, 16, made(16, 16, function(x, y) return (frames * 3 + x * 16) % 256, y * 16, 128, 255 end), live)
end

function overlay()
    local draw = yfm.draw
    local w, h, scale = draw.size()
    local u = h // 24
    draw.fill(0, h // 2, w // 2, h // 4, 0x000040, 96)              -- a quarter dimmed, and again
    draw.fill(w // 4, h // 2, w // 2, h // 4, 0xFF8000, 128)
    draw.fill(2 * u, 6 * u, 4 * u, 3 * u, 0x3060C0, 255)
    draw.picture(ball, 3 * u, 5 * u, 5 * u, 5 * u)                  -- stretched, over the fill
    draw.picture(ball, 9 * u, 6 * u)                                -- at its size
    draw.picture(ball, 11 * u, 6 * u, 20, 20, 100)                  -- shrunk and faded
    draw.picture(wide, 13 * u, 6 * u, 9 * u, u)
    draw.picture(live, 24 * u, 6 * u, 3 * u, 3 * u, 200)
    draw.clip(13 * u, 8 * u, 5 * u, 2 * u)
    draw.fill(12 * u, 7 * u, 9 * u, 9 * u, 0x20C040, 180)
    draw.picture(ball, 15 * u, 7 * u, 6 * u, 6 * u)
    draw.clip()
    draw.text(2 * u, 14 * u, "Overlay " .. frames, 0xFFD060, scale)
    draw.text_px(12 * u, 15 * u, "half there", 2 * u, 0xFFFFFF, 128)
    draw.fill(w - 5 * u, h - 5 * u, 9 * u, 9 * u, 0xFF00FF, 60)     -- past the window's corner
end
"""

# name: (settings, environment, "gpu" or "cpu" by the log)
WINDOWS = {
    "plain": ({}, {}),
    "menu": ({"show_hud": 1}, {"MEMORIES_SDL_SCRIPT": "{before}:key:f10", "MEMORIES_SHOW_HUD": "1"}),
    "effects": ({"crt": 1, "brightness": 90}, {}),
}
REFUSED = {"program": "no program", "sample": "a sample came out wrong", "picture": "drawn by the CPU from here on"}


def make_mod(out, draws):
    folder = out / "mods/overlay-test"
    shutil.rmtree(out, ignore_errors=True)
    folder.mkdir(parents=True)
    (folder / "main.lua").write_text(SCRIPT if draws else "function frame() end\n")
    (folder / "mod.json").write_text(json.dumps({"id": "overlay-test", "name": "Overlay test", "script": "main.lua", "enabled": True}))
    return out / "mods"


def window(arguments, name, settings, env, draws=True):
    """The window at the frame, what VRAM was, and the log."""
    from PIL import Image

    out = OUT / name.replace(" ", "-")
    mods = make_mod(out, draws)
    env = {key: value.format(before=arguments.frame - 30) for key, value in env.items()}
    env = {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "MEMORIES_TRACE": "window,frames,mods", "MEMORIES_WINDOW_SHOT": str(arguments.frame),
           "MEMORIES_SCREENSHOT_DIR": str(out / "shots"), **env}
    with Game(arguments.executable, out=out, settings={"touch_controls": 0, "internal_scale": arguments.scale, **settings}, env=env,
              mods_dir=mods, headless=False, timeout=300) as game:
        game.step(arguments.frame + 3)
        vram = game.hash()
    shots = list((out / "shots").glob("*.bmp"))
    if len(shots) != 1:
        raise SystemExit(f"{name}: {len(shots)} windows were saved, not 1; see {out / 'game.log'}")
    return Image.open(shots[0]).convert("RGB"), vram, (out / "game.log").read_text(errors="replace")


def apart(a, b):
    """The most two pictures differ in a pixel, the mean, and how many pixels are past NEAR."""
    from PIL import ImageChops, ImageStat

    if a.size != b.size:
        return 255, 255.0, a.size[0] * a.size[1]
    lumps = ImageChops.difference(a, b)
    red, green, blue = lumps.split()
    most = ImageChops.lighter(ImageChops.lighter(red, green), blue)
    return most.getextrema()[1], sum(ImageStat.Stat(lumps).mean) / 3, sum(most.histogram()[NEAR + 1:])


def outside(gpu, cpu, bare):
    """How many pixels differ where the mod draws nothing, by the canvas."""
    from PIL import ImageChops

    def differs(a, b):
        red, green, blue = ImageChops.difference(a, b).split()
        return ImageChops.lighter(ImageChops.lighter(red, green), blue).point(lambda v: 255 if v else 0)

    return sum(ImageChops.multiply(differs(gpu, cpu), ImageChops.invert(differs(cpu, bare))).histogram()[1:])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--executable", type=Path, default=EXECUTABLE)
    parser.add_argument("--gles", action="store_true")
    parser.add_argument("--scale", type=int, default=2)
    parser.add_argument("--frame", type=int, default=700)
    parser.add_argument("--only", nargs="*")
    arguments = parser.parse_args()
    failed = []

    def say(name, problems, told=""):
        print(f"{name}: {'; '.join(problems) or 'ok'}{' (' + told + ')' if told else ''}", flush=True)
        failed.extend(name for _ in problems[:1])

    def wanted(name):
        return not arguments.only or name in arguments.only

    gles = {"MEMORIES_GLES": "1"} if arguments.gles else {}
    on_cpu = {"MEMORIES_OVERLAY_CPU": "1"}
    renderer = "OpenGL ES renderer" if arguments.gles else "OpenGL renderer"
    canvas = {}
    for name, (settings, env) in WINDOWS.items():
        if not wanted(name) and not (name == "plain" and any(map(wanted, (*REFUSED, "lost", "lost for good")))):
            continue
        bare = window(arguments, f"{name} bare", settings, {**env, **gles, **on_cpu}, draws=False)
        cpu = canvas[name] = window(arguments, f"{name} cpu", settings, {**env, **gles, **on_cpu})
        gpu = window(arguments, f"{name} gpu", settings, {**env, **gles})
        problems = []
        if renderer not in gpu[2]:
            problems.append(f"no {renderer.replace(' renderer', '')} here: nothing was tried")
        if GPU not in gpu[2] or f"{CPU}" in gpu[2]:
            problems.append("the GPU did not draw the overlays")
        if CPU not in cpu[2]:
            problems.append("the CPU did not draw the canvas's")
        if "in " in (quads := "".join(re.findall(r"mods' overlays by the GPU.*", cpu[2])[:1])):
            problems.append("the canvas's run had quads too")
        if apart(cpu[0], bare[0])[2] < 1000:
            problems.append("no overlay shows")
        most, mean, many = apart(gpu[0], cpu[0])
        if most > NEAR or mean > MEAN:
            problems.append(f"{many} pixels are more than {NEAR} off the canvas's")
        if left := outside(gpu[0], cpu[0], bare[0]):
            problems.append(f"{left} pixels differ where the mod draws nothing")
        if len({bare[1], cpu[1], gpu[1]}) != 1:
            problems.append("VRAM is not the same")
        quads = re.findall(r"the last: (\d+ quads in \d+ draws)", gpu[2])
        say(name, problems, f"at most {most} off, {mean:.3f} in the mean; {quads[-1] if quads else 'no quads told'}")
    for name, told in REFUSED.items():
        if not wanted(name) or (not arguments.gles and name != "picture"):  # the fixed pipeline has no program
            continue
        refused = window(arguments, name, {}, {**gles, "MEMORIES_TEST_OVERLAY_GL": name})
        problems = [] if told in refused[2] else ["it was not refused"]
        if refused[0].tobytes() != canvas["plain"][0].tobytes():
            problems.append("the window is not the canvas's")
        say(name, problems)
    for name, env, drew in (("lost", "{before}", "GPU"), ("lost for good", "{before}fail", "GPU")):
        if not arguments.gles or not wanted(name):
            continue
        lost = window(arguments, name, {}, {**gles, "MEMORIES_TEST_GL_RESET": env})
        problems = []
        if lost[2].count(f"the mods' overlays are drawn by the {drew}") != 2:
            problems.append("they did not start again")
        most, mean, many = apart(lost[0], canvas["plain"][0]) if name == "lost" else (0, 0, 0)
        if most > NEAR or mean > MEAN:
            problems.append(f"{many} pixels are more than {NEAR} off the canvas's")
        if name != "lost" and apart(lost[0], canvas["plain"][0])[1] > 8:  # the picture is the software GPU's, at 1x
            problems.append("the window is another")
        say(name, problems)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
