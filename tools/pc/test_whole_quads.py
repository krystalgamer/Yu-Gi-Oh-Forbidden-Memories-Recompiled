#!/usr/bin/env python3
"""Live test of the big card's quads drawn whole (built game with the OpenGL picture and user-supplied disc).

The Password screen's card, lying still and turning in, and the Library's as it is opened and shut, each twice in step: in the
pieces the game cuts it in (MEMORIES_WHOLE_QUADS=0) and whole (notes/pc-build.md, "The big card's quads whole"). VRAM's hash is
the same at every picture, and so are the game's memory, the GTE and the software GPU's state in a save state every STATE_EVERY
pictures. The picture may differ on the card alone, and there by which of two neighbouring texels a pixel shows: next to nothing
of either picture may be unlike all that the other has within a pixel of the console's (STRANGE of a million; STILL while the
card lies still). The log must say that quads were drawn whole, and that the picture had fewer triangles for it: the 128 of a quad's
pieces less the two of the quad, or the pieces were drawn as well (FEWER: how much of that is asked for, as the log counts the
quads by the game's lists and the triangles by the pictures).

Scene `pack`: a texture pack made here from what the Password screen draws, in tmp/, whose images lie under some of a quad's
pieces and not under others. Whole, the picture must have each image where the pieces have it. (It has more of them: a piece
looks for its image under its first corner, which for most lies past its own texels.)

    python3 tools/pc/test_whole_quads.py [--executable PATH] [--scale 2] [--gles] [--set msaa=4 ...] [--only password library pack]
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import re
import shutil
import struct
import sys

from yfm_control import Game

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "tmp/pc/whole-quads-test"
# Of the memory: other from run to run with nothing changed. The first two are words of the sound driver's.
UNSTEADY = (slice(0x1E0384, 0x1E0388), slice(0x1E0404, 0x1E0438), slice(0x1E1000, 0x1E2000))
KEPT = ("memory", "bss:game", "data:game", "gte", "soft_gpu", "libgpu", "libgte")  # not the sound's, which goes by the clock
STATE_EVERY = 10
STRANGE, STILL = 20000, 300
LEVELS = 24
FEWER = 0.7
CARD = 290  # the console's columns the Password screen's card stays in
PAINT = (255, 0, 255)


def parts(state):
    """The sums of a save state's parts (state_io.c, Memories_StateChunk) in KEPT."""
    at, found = 16, {}
    while at + 20 <= len(state):
        size = struct.unpack_from("<I", state, at + 16)[0]
        name = state[at:at + 16].rstrip(b"\0").decode()
        if name in KEPT:
            held = bytearray(state[at + 20:at + 20 + size])
            if name == "memory":
                for some in UNSTEADY:
                    held[some] = bytes(some.stop - some.start)
            found[name] = hashlib.sha256(held).hexdigest()
        at += 20 + size
    return found


def play(arguments, scene, way, settings, env, mods=None):
    out = OUT / scene / way
    shutil.rmtree(out, ignore_errors=True)
    env = {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "MEMORIES_TRACE": "frames", "MEMORIES_DUMP_PICTURE": "1", **env}
    if way != "dump":
        env["MEMORIES_WHOLE_QUADS"] = str(int(way == "whole"))
    settings = {"menu_scale": 1, "touch_controls": 0, "internal_scale": arguments.scale, "pgxp": 2, "mod.3d-monsters": 0, **settings}
    looked = []
    with Game(arguments.executable, out=out, settings=settings, env=env, headless=False, timeout=300, mods_dir=mods) as game:
        def look(pictures, step, tag):
            for picture in range(pictures):
                game.step(step)
                name = f"{tag}-{picture:03d}"
                game.shot(f"{name}.png")
                state = parts(game.save("each.state").read_bytes()) if picture % STATE_EVERY == 0 else None
                looked.append((name, game.hash(), state))

        if scene == "library":
            game.poke("gLibrary_abCardChest", bytes([3] * 722))
            game.goto("library")
            game.step(100)
            game.press("cross", after=0)
            look(50, 2, "open")
            game.press("circle", after=0)
            look(25, 2, "shut")
            game.step(130)  # the log's last 120 pictures are told
        else:
            game.goto("password")
            game.step(300)
            look(10, 7, "still")
            game.poke("gPassword_abDigits", bytes(map(int, "89631139")))
            game.press("cross", after=0)
            look(30, 1, "turn")
            game.step(130)
    return looked, (out / "game.log").read_text(errors="replace")


def strangers(one, other, reach):
    """The pixels of `one` that `other` has nothing like within `reach` pixels."""
    import numpy as np

    least = np.full(one.shape[:2], 255 * 3)
    for down in range(-reach, reach + 1):
        for across in range(-reach, reach + 1):
            least = np.minimum(least, abs(one - np.roll(other, (down, across), (0, 1))).max(2))
    return int((least > LEVELS).sum())


def near_by(pixels, reach):
    """The pixels that have one of those within `reach`."""
    import numpy as np

    found = pixels.copy()
    for down in range(-reach, reach + 1):
        for across in range(-reach, reach + 1):
            found |= np.roll(pixels, (down, across), (0, 1))
    return found


def compare(arguments, scene, settings, env, mods=None):
    import numpy as np
    from PIL import Image

    with ThreadPoolExecutor(2) as pool:
        (cut, cut_log), (whole, whole_log) = pool.map(lambda way: play(arguments, scene, way, settings, env, mods), ("cut", "whole"))
    problems, differ, worst, painted, gone = [], 0, {"still": 0, "moving": 0}, 0, 0
    if [one[0] for one in cut] != [one[0] for one in whole]:
        problems.append("the two went apart")
    hashes = sum(one[1] != other[1] for one, other in zip(cut, whole))
    if hashes:
        problems.append(f"VRAM differs in {hashes} pictures")
    states = [(one[2], other[2]) for one, other in zip(cut, whole) if one[2]]
    unlike = sorted({name for one, other in states for name in one if one[name] != other.get(name)})
    if unlike or not states or not states[0][0].get("memory"):
        problems.append(f"the states differ in {unlike}")
    for name, *_ in cut:
        files = [OUT / scene / way / f"{name}.png" for way in ("cut", "whole")]
        a, b = (np.asarray(Image.open(path).convert("RGB")).astype(int) for path in files)
        reach = max(1, a.shape[1] // 320)
        plain = [abs(picture - PAINT).max(2) < 40 for picture in (a, b)]
        painted += int(plain[0].sum())
        gone += int((plain[0] & ~near_by(plain[1], reach)).sum())
        if (a == b).all():
            continue
        differ += 1
        if scene != "library" and (a[:, CARD * a.shape[1] // 640:] != b[:, CARD * a.shape[1] // 640:]).any():
            problems.append(f"{name}: the picture differs beside the card")
        found = max(strangers(a, b, reach), strangers(b, a, reach)) * 1000000 // (a.shape[0] * a.shape[1])
        kind = "still" if name.startswith("still") else "moving"
        worst[kind] = max(worst[kind], found)
    if scene == "pack":
        if painted < 1000 or gone * 100 > painted:
            problems.append(f"of {painted} pixels of the pack's images {gone} are not there")
        if not re.search(r"texture packs: [1-9]\d* images", whole_log):
            problems.append("the pack was not loaded")
    elif worst["still"] > STILL or worst["moving"] > STRANGE:
        problems.append("the card is another")
    quads = sum(map(int, re.findall(r"whole quads over 120 DrawOTags: (\d+)", whole_log)))
    lost = sum(map(int, re.findall(r"(\d+) whose pieces had changed", whole_log)))
    if not quads or lost or not differ:
        problems.append(f"{quads} quads were drawn whole, {lost} not found again, {differ} pictures differ: not what was to be tried")
    triangles = [120 * sum(map(float, re.findall(r"draw calls, ([\d.]+) triangles", log))) for log in (cut_log, whole_log)]
    saved, wanted = triangles[0] - triangles[1], quads * (128 - 2)
    if scene != "pack" and saved < FEWER * wanted:  # a pack's quads are drawn in parts
        problems.append(f"the picture had {saved:.0f} triangles fewer, not some {wanted}: the pieces were drawn too")
    if "whole quads over" in cut_log:
        problems.append("quads were drawn whole though that was off")
    print(f"{scene}: {len(cut)} pictures, {len(states)} states, {quads} quads whole, {saved:.0f} triangles fewer; {differ} pictures differ, the unlike pixels of a million "
          f"{worst['still']} still, {worst['moving']} moving: {'; '.join(problems[:4]) or 'ok'}", flush=True)
    return not problems


def pack(arguments, settings, env):
    """A mods folder with a pack: a plain colour for every third piece of the card's back."""
    from PIL import Image

    dump, mods = OUT / "dump", OUT / "mods"
    shutil.rmtree(dump, ignore_errors=True)
    shutil.rmtree(mods, ignore_errors=True)
    play(arguments, "pack", "dump", settings, {**env, "MEMORIES_DUMP_TEXTURES": str(dump)})
    images = mods / "whole-quads-pack" / "images"
    images.mkdir(parents=True)
    Image.new("RGBA", (16, 16), (*PAINT, 255)).save(images / "plain.png")
    archives, pieces = [], {}
    for line in (dump / "assets.txt").read_text().splitlines():
        kind, *fields = line.split()
        values = dict(field.split("=", 1) for field in fields if "=" in field)
        if kind == "archive":
            archives.append((fields[0].split(";")[0], int(values["lba"]) * 2048, int(values["bytes"])))
        elif kind == "asset" and "rowofs" not in values:
            offset, clut, bpp, rows = (int(values[name]) for name in ("offset", "clut", "bpp", "rows"))
            left, width = map(int, values["px"].split(","))
            home = [one for one in archives if one[1] <= offset < one[1] + one[2]]
            if home and 14 <= width <= 16 and 14 <= rows <= 16:  # a piece of a cell of 128 by 128, which the card's back has
                pieces[offset] = {
                    "file": "plain.png", "alias": values["png"], "archive": home[0][0], "offset": offset - home[0][1], "words": int(values["words"]),
                    "rows": rows, "bpp": bpp, "width": width, "height": rows, "crop_left": left, "clut_offset": clut - home[0][1],
                    "clut_entries": int(values["entries"]), "stride": int(values["stride"]), "row_offsets": None}
    kept = [pieces[offset] for offset in sorted(pieces)][::3]
    (images / "manifest.json").write_text(json.dumps(kept))
    (images.parent / "mod.json").write_text(json.dumps({"id": "whole-quads-pack", "name": "Whole quads test", "textures": "images"}))
    print(f"pack: {len(kept)} images of single pieces", flush=True)
    return mods


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--executable", type=Path, default=ROOT / "tmp/pc/game32/memories-pc")
    parser.add_argument("--scale", type=int, default=2)
    parser.add_argument("--gles", action="store_true", help="OpenGL ES 3, with a library path for the executable's word size")
    parser.add_argument("--set", nargs="*", default=[], metavar="KEY=VALUE", help="settings for all, as msaa=4")
    parser.add_argument("--only", nargs="*", default=["password", "library", "pack"])
    arguments = parser.parse_args()
    settings = dict(item.split("=", 1) for item in arguments.set)
    env = {"MEMORIES_GLES": "1"} if arguments.gles else {}
    ok = True
    for scene in arguments.only:
        if scene == "pack":
            mods = pack(arguments, settings, env)
            ok = compare(arguments, scene, {**settings, "mod.whole-quads-pack": 1}, env, mods) and ok
        else:
            ok = compare(arguments, scene, settings, env) and ok
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
