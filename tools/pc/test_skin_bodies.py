#!/usr/bin/env python3
"""Disc-backed check of how large a mod's .glb monster is made and where it stands (src/pc/models/model_check.c, ModelCheck_Rest).

A mod gives every battle model of the disc the same .glb, a post. A script loads each, has the game measure what the body's polygons
cover on the screen as it rests, and draws it, which the post is seen in the place of. The post has to be as high as the body and to
stand where the body does. The two are told in different ways: the one from the record's corners, the other from the packets that the
game's own drivers made.

    python3 tools/pc/test_skin_bodies.py --binary tmp/pc/game32/memories-pc [--output DIR] [--all]

--all: a line for each body. Needs the player's disc (MEMORIES_DISC) and an OpenGL driver; no window opens."""
import argparse
import json
import os
import re
import shutil
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "tools/pc")]
from yfm_control import Game

CARDS = 722   # one that has no model of its own has another's
# How far apart the two may be, in parts of the body's height or in units: the screen has perspective, one pixel is some 8 units, and the
# packets have parts that an animation has made nothing of (card 419's). Half of the bodies have to be far nearer than that.
NEAR, FEW, HALF = 0.2, 30, 0.03
SCRIPT = """
local card, held, age = 0, nil, 0
function frame()
    if not yfm.model.field() then return end
    if not held then
        if card >= CARDS then
            if card == CARDS then print("BODIES done") card = card + 1 end
            return
        end
        card = card + 1
        held, age = yfm.model.load("post" .. card), 0
        if not held then return end
    end
    -- The first drawing of a model may have polygons where they do not belong yet: the second is measured.
    local at = { view = "screen", scale = 2048, z = 0 }
    age = age + 1
    if age == 2 then
        local _, top, _, bottom = yfm.model.bounds(held, at)
        -- The body stands before or behind its origin, and what is nearer is larger.
        local parts, z = yfm.model.parts(held, at), 0
        for _, part in ipairs(parts) do z = z + part.z / #parts end
        z = math.floor(z)
        local _, zero = yfm.model.project("screen", 0, 0, z)
        local _, up = yfm.model.project("screen", 0, -1000, z)
        print("BODY", card, top and top - zero or 0, bottom and bottom - zero or 0, zero - up)
    end
    yfm.model.draw(held, at)
    if age == 2 then yfm.model.free(held) held = nil end
end
"""


def post() -> bytes:
    """Two metres high and a tenth broad."""
    places = struct.pack("<12f", -0.05, 0, 0, 0.05, 0, 0, 0.05, 2, 0, -0.05, 2, 0)
    data = places + struct.pack("<6H", 0, 1, 2, 0, 2, 3)
    text = json.dumps({
        "asset": {"version": "2.0"}, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1}]}],
        "accessors": [{"bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC3"}, {"bufferView": 1, "componentType": 5123, "count": 6, "type": "SCALAR"}],
        "bufferViews": [{"buffer": 0, "byteLength": 48}, {"buffer": 0, "byteOffset": 48, "byteLength": 12}], "buffers": [{"byteLength": len(data)}]}).encode()
    text += b" " * (-len(text) % 4)
    return struct.pack("<5I", 0x46546C67, 2, 28 + len(text) + len(data), len(text), 0x4E4F534A) + text + struct.pack("<2I", len(data), 0x004E4942) + data


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--output", type=Path, default=ROOT / "tmp/skin-bodies-test")
    parser.add_argument("--all", action="store_true")
    args = parser.parse_args()
    args.binary, args.output = args.binary.resolve(), args.output.resolve()
    if "MEMORIES_DISC" not in os.environ:
        parser.error("MEMORIES_DISC names no disc")
    shutil.rmtree(args.output, ignore_errors=True)
    mods = args.output / "mods"
    shutil.copytree(args.binary.parent / "mods" if (args.binary.parent / "mods").is_dir() else ROOT / "mods", mods)
    own = mods / "test-bodies"
    own.mkdir()
    (own / "post.glb").write_bytes(post())
    (own / "main.lua").write_text(SCRIPT.replace("CARDS", str(CARDS)))
    (own / "mod.json").write_text(json.dumps({
        "id": "test-bodies", "name": "Test bodies", "version": "1", "author": "test", "min_api": 38, "script": "main.lua",
        "models": [{"name": f"post{card}", "glb": "post.glb", "base": card} for card in range(1, CARDS + 1)]}))
    settings = {"menu_scale": 1, "touch_controls": 0, "msaa": 0, "internal_scale": 2, "gpu_models": 1, "pgxp": 2, "mod.test-bodies": 1, "mod.3d-monsters": 0,
                "mod.hand-camera": 0, "mod.ai-hard-mode": 0, "mod.yamyi-mods": 0, "mod.drop-missing-cards": 0, "mod.reward-pool-selector": 0}
    env = {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "MEMORIES_TRACE_SKINS": "1"}
    with Game(args.binary, out=args.output, mods_dir=mods, settings=settings, env=env, headless=False, timeout=900) as game:
        game.goto("duel", opponent=1, deck=[1] * 40)
        game.duel_ready()
        game.step(4 * CARDS + 60)
    log = (args.output / "game.log").read_text(errors="replace")
    assert "BODIES done" in log, "the script did not come to its end"
    bodies, high, floor = {}, {}, {}
    for line in log.splitlines():
        if found := re.search(r"BODY\s+(\d+)\s+(-?[\d.]+)\s+(-?[\d.]+)\s+(\d+)", line):
            bodies[int(found[1])] = float(found[2]) * 2000 / float(found[4]), float(found[3]) * 2000 / float(found[4])
        elif found := re.search(r"skin \d+ of (\d+): ([\d.]+) high, its floor at (-?[\d.]+)", line):
            high[int(found[1]) + 1], floor[int(found[1]) + 1] = float(found[2]), float(found[3])
    wrong, worst, apart = [], (0.0, 0.0), []
    for card, (top, bottom) in sorted(bodies.items()):
        tall = max(bottom - top, 1)
        if card not in high:
            wrong.append(f"card {card}: no post")
            continue
        size, off = high[card] / tall, (floor[card] - bottom) / tall
        text = f"card {card}: the body {tall:.0f} high, its lowest at {bottom:.0f}; the post {high[card]:.0f} ({size:.2f}), its floor at {floor[card]:.0f} ({off:+.2f})"
        if args.all:
            print(text)
        worst = max(worst[0], abs(size - 1)), max(worst[1], abs(off))
        apart.append((abs(size - 1), abs(off)))
        if (abs(size - 1) > NEAR and abs(high[card] - tall) > FEW) or (abs(off) > NEAR and abs(floor[card] - bottom) > FEW):
            wrong.append(text)
    print("\n".join(wrong))
    half = [sorted(one[k] for one in apart)[len(apart) // 2] for k in range(2)]
    print(f"skin bodies: {len(bodies)} bodies, {len(wrong)} wrong; half of them within {half[0]:.3f} of the height and {half[1]:.3f} of the feet; at most {worst[0]:.2f} of a body's height too high or low, its feet {worst[1]:.2f} off")
    assert len(bodies) == CARDS and not wrong and max(half) <= HALF


if __name__ == "__main__":
    main()
