#!/usr/bin/env python3
"""Live test of the mods' overlays as the window shows them (built game and user-supplied disc; src/pc/render/overlay_gl.h).

A script mod draws over the game's picture what overlays are made of, and the window is saved. MIXED is opaque and clear fills, one
over another, pictures with soft edges stretched, shrunk and faded, one whose pixels change every frame, text and clips: OpenGL ES's
program has to give what desktop OpenGL's fixed pipeline gives, and the CPU's canvas within CANVAS. SOLID has nothing one sees through, and lies over the menu bar and the
statistics: the GPU has to give what the CPU's canvas does to the last bit, the mod over both.
(With the menu open the canvas is not asked: the menu's shadow cuts through the overlay there.) Without --gles desktop OpenGL
is held against the canvas.

In OpenGL ES the overlays are drawn in the context of SDL's renderer, which draws the picture before them and the menu and the HUD
after: its state is looked at before every frame (MEMORIES_TEST_ES_STATE), and those must be whole, with the menu open, with an effect on the picture, and once the context was lost. Where the GPU
refuses, the window must be the canvas's to the last bit. VRAM is the same in all of them. The log has to say which of the two drew:
a machine without OpenGL ES 3 would compare the CPU with itself.

No window opens (SDL's offscreen driver). --gles needs a library path with OpenGL ES 3 for the executable's word size.

    python3 tools/pc/test_mod_overlays.py [--executable PATH] [--gles] [--scale 2] [--frame 460] [--only NAME ...]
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
# The most a pixel's red, green or blue may be off the fixed pipeline's: 0 with Mesa, a rounding on another driver. An effect on the
# picture has sums of its own in each.
NEAR = 1
# And off the canvas's, which rounds every layer in 8 bits, and a stretched picture's texels otherwise; how many pixels of a million may
# be further off: the edges of text and pictures.
CANVAS, EDGES = 2, 300
STATE = "MEMORIES_TEST_ES_STATE: "
GPU = "the mods' overlays are drawn by the GPU"
CPU = "the mods' overlays are drawn by the CPU"

MIXED = """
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

SOLID = """
local tile = yfm.draw.image(8, 8, string.rep(string.char(200, 30, 60, 255, 20, 90, 220, 255), 32))
function frame() end
function overlay()
    local w, h = yfm.draw.size()
    yfm.draw.fill(w // 40, 0, w, h // 3, 0x3060C0, 255) -- the statistics too, which are not the same in two runs
    yfm.draw.picture(tile, w // 3, 0)
    yfm.draw.clip(0, 0, w // 2, h // 4)
    yfm.draw.fill(w // 5, h // 50, w * 3 // 4, h // 2, 0x20C040, 255)
end
"""
BARE = "function frame() end\n"

MENU = {"MEMORIES_SDL_SCRIPT": "{before}:key:f10"}
# name: (what the mod draws, settings, environment)
WINDOWS = {
    "plain": (MIXED, {}, {}),
    "menu": (MIXED, {}, MENU),
    "touch pad": (MIXED, {"touch_controls": 1}, {}),
    "effects": (MIXED, {"crt": 1, "brightness": 90}, {}),
    "over the bar": (SOLID, {}, {"MEMORIES_SHOW_HUD": "1"}),
}
REFUSED = {"program": "no program", "sample": "a sample came out wrong", "picture": "drawn by the CPU from here on"}


def make_mod(out, script):
    folder = out / "mods/overlay-test"
    shutil.rmtree(out, ignore_errors=True)
    folder.mkdir(parents=True)
    (folder / "main.lua").write_text(script)
    (folder / "mod.json").write_text(json.dumps({"id": "overlay-test", "name": "Overlay test", "script": "main.lua", "enabled": True}))
    return out / "mods"


def window(arguments, name, script, settings, env):
    """The window at the frame, what VRAM was, and the log."""
    from PIL import Image

    out = OUT / name.replace(" ", "-")
    mods = make_mod(out, script)
    env = {key: value.format(before=arguments.frame - 30) for key, value in env.items()}
    env = {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "MEMORIES_TRACE": "window,frames,mods", "MEMORIES_TEST_ES_STATE": "1", "MEMORIES_WINDOW_SHOT": str(arguments.frame),
           "MEMORIES_SCREENSHOT_DIR": str(out / "shots"), **env}
    with Game(arguments.executable, out=out, settings={"touch_controls": 0, "internal_scale": arguments.scale, **settings}, env=env,
              mods_dir=mods, headless=False, timeout=300) as game:
        while game.frame < arguments.frame + 2:  # a step is a VBlank, and a frame may take more
            game.step(10)
        vram = game.hash()
    shots = list((out / "shots").glob("*.bmp"))
    if len(shots) != 1:
        raise SystemExit(f"{name}: {len(shots)} windows were saved, not 1; see {out / 'game.log'}")
    return Image.open(shots[0]).convert("RGB"), vram, (out / "game.log").read_text(errors="replace")


def apart(a, b, near=NEAR):
    """The most two pictures differ in a pixel, and how many pixels are past `near`."""
    from PIL import ImageChops

    if a.size != b.size:
        return 255, a.size[0] * a.size[1]
    red, green, blue = ImageChops.difference(a, b).split()
    most = ImageChops.lighter(ImageChops.lighter(red, green), blue)
    return most.getextrema()[1], sum(most.histogram()[near + 1:])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--executable", type=Path, default=EXECUTABLE)
    parser.add_argument("--gles", action="store_true")
    parser.add_argument("--scale", type=int, default=2)
    parser.add_argument("--frame", type=int, default=460)
    parser.add_argument("--only", nargs="*")
    arguments = parser.parse_args()
    failed = []
    gles = {"MEMORIES_GLES": "1"} if arguments.gles else {}
    on_cpu = {"MEMORIES_OVERLAY_CPU": "1"}
    renderer = "OpenGL ES renderer" if arguments.gles else "OpenGL renderer"

    def say(name, problems, told=""):
        print(f"{name}: {'; '.join(problems) or 'ok'}{' (' + told + ')' if told else ''}", flush=True)
        failed.extend(name for _ in problems[:1])

    def wanted(name):
        return not arguments.only or name in arguments.only

    for name, (script, settings, env) in WINDOWS.items():
        if not wanted(name):
            continue
        if not arguments.gles and (script is SOLID or env is MENU):
            continue  # the fixed pipeline's quads go under the bar
        gpu = window(arguments, f"{name} gpu", script, settings, {**env, **gles})
        bare = window(arguments, f"{name} bare", BARE, settings, {**env, **gles})
        if script is MIXED and arguments.gles:
            other, by = window(arguments, f"{name} desktop", script, settings, env), "the fixed pipeline's"
            right = GPU in other[2] and "OpenGL renderer" in other[2]
        else:
            other, by = window(arguments, f"{name} cpu", script, settings, {**env, **gles, **on_cpu}), "the canvas's"
            right = CPU in other[2] and GPU not in other[2]
        problems = []
        if renderer not in gpu[2]:
            problems.append(f"no {renderer.replace(' renderer', '')} here: nothing was tried")
        if GPU not in gpu[2] or CPU in gpu[2]:
            problems.append("the GPU did not draw the overlays")
        if not right:
            problems.append(f"the other window is not {by}")
        if apart(gpu[0], bare[0])[1] < 1000:
            problems.append("no overlay shows")
        most, many = apart(gpu[0], other[0])
        if script is MIXED and env is not MENU:
            drawn = window(arguments, f"{name} cpu", script, settings, {**env, **gles, **on_cpu})
            off, edges = apart(gpu[0], drawn[0], CANVAS)
            if edges * 1000000 > EDGES * gpu[0].size[0] * gpu[0].size[1]:
                problems.append(f"{edges} pixels are more than {CANVAS} off the canvas's, {off} at most")
            if arguments.gles:
                print(f"  {name}: the canvas is at most {off} off, {edges} pixels by more than {CANVAS}")
        if STATE + "frame" in gpu[2]:
            problems.append("something was left that SDL's renderer does not expect")
        if arguments.gles and STATE not in gpu[2]:
            problems.append("the state was not looked at")
        if (many and (arguments.gles or script is SOLID)) or (script is SOLID and most):
            problems.append(f"{many} pixels are more than {NEAR} off {by}")
        if len({bare[1], other[1], gpu[1]}) != 1:
            problems.append("VRAM is not the same")
        quads = re.findall(r"the last: (\d+ quads in \d+ draws)", gpu[2])
        say(name, problems, f"at most {most} off {by}; {quads[-1] if quads else 'no quads told'}")

    canvas = None
    for name, told in REFUSED.items():
        if not wanted(name) or (not arguments.gles and name != "picture"):  # the fixed pipeline has no program
            continue
        canvas = canvas or window(arguments, "canvas", MIXED, {}, {**gles, **on_cpu})
        refused = window(arguments, name, MIXED, {}, {**gles, "MEMORIES_TEST_OVERLAY_GL": name})
        problems = [] if told in refused[2] else ["it was not refused"]
        if refused[0].tobytes() != canvas[0].tobytes():
            problems.append("the window is not the canvas's")
        say(name, problems)

    # The context lost and made again some frames before; "for good": the picture's programs do not start again, the overlays' do.
    kept = None
    for name, lost_at in (("lost", "{before}"), ("lost for good", "{before}fail")):
        if not arguments.gles or not wanted(name):
            continue
        # At 1x the picture is the same by the GPU and by the software GPU, which draws it once it is lost for good.
        kept = kept or window(arguments, "kept", MIXED, {"internal_scale": 1}, gles)
        lost = window(arguments, name, MIXED, {"internal_scale": 1}, {**gles, "MEMORIES_TEST_GL_RESET": lost_at})
        problems = [] if lost[2].count(GPU) == 2 else ["they did not start again"]
        most, many = apart(lost[0], kept[0])
        if many:
            problems.append(f"{many} pixels are more than {NEAR} off what they are without")
        say(name, problems)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
