#!/usr/bin/env python3
"""Live test of a texture pack's images on the models the GPU draws (notes/gpu-models.md, "A texture pack's image").

A pack is made for the run, over what a 3D battle, a duel's board and the campaign map draw: where its images go is read from a
run that traces its textures (MEMORIES_DUMP_TEXTURES) and from the disc's map (fm_editor/map_art.py); what is on them is a pattern
of this file's own, four times as large as the texture, a third of them partly see-through. Then the battle, the board and the map
are played twice in step, with Video > 3D models on the GPU off and on: the game's memory must be the same in every look, and the
picture pixel for pixel, and with it on the models must have been the GPU's with the pack's images. The board once more with the
images drawn from their own textures (as when they are too large for one sheet), and with as many draws as the polygons.

    python3 tools/pc/test_pack_models.py [--executable PATH] [--scale 2] [--gles] [--set pgxp=0 ...] [--output DIR]

Needs the player's disc (MEMORIES_DISC), an OpenGL driver, numpy and Pillow; no window opens. The pack has nothing of the disc's
in it, but where things are."""
import argparse
import json
import os
import re
import shutil
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/pc"))
import numpy as np
from PIL import Image

import extract_images
from fm_editor import campaign_map, disc as disc_files, map_art
from test_gpu_models import apart, start_battle
from yfm_control import Game

FIGHTERS = 35, 9          # Dark Magician and another: his cape and staff are in palettes of their own
DECK = [35] * 3 + [37] * 3 + [1] * 34
SCENES = ("battle", "board", "map")


class Places(extract_images.Extractor):
    """Where each traced texture lies, without a look at what it shows."""
    def image(self, archive, offset, words, rows, bpp, clut_offset, path, alias, clut_entries=None, stride=None, row_offsets=None,
              crop=None, sheet=None, column=0):
        entries = clut_entries if clut_entries is not None else {4: 16, 8: 256, 16: 0}[bpp]
        width = words * 16 // bpp
        left, width = crop if crop else (0, width)
        entry = {"archive": archive, "offset": offset, "words": words, "rows": rows, "bpp": bpp, "width": width, "height": rows, "crop_left": left,
                 "clut_offset": clut_offset, "clut_entries": entries, "stride": words if stride is None else stride, "row_offsets": row_offsets}
        if entry not in self.manifest:
            self.manifest.append(entry)


def play(game, scene: str, look) -> None:
    if scene == "battle":
        start_battle(game, *FIGHTERS)
        look(60, 8)      # both are brought in
        look(180, 8)
    elif scene == "board":
        game.goto("duel", opponent=1, deck=DECK)
        look(40, 6)      # it opens
        game.duel_ready()
        game.wait_turn(("hand",))
        game.play_card(0, face_up=True)
        game.wait_turn(("field",))
        look(40, 6)
    else:
        game.goto("map")
        look(30, 6)
        for way in ("up", "right", "down", "left"):
            game.press(way, after=0)
            look(20, 6)


def pattern(number: int, width: int, height: int) -> Image.Image:
    y, x = np.mgrid[0:height * 4, 0:width * 4]
    pixels = np.empty((height * 4, width * 4, 4), np.uint8)
    pixels[..., 0] = np.where((x // 4 + y // 4) % 2, 60 + number * 37 % 190, 230)
    pixels[..., 1] = (x * 3 + number * 53) % 256
    pixels[..., 2] = (y * 5 + number * 91) % 256
    pixels[..., 3] = np.where((x // 8 + y // 8) % 7 == 0, 110, 255) if number % 3 == 0 else 255
    return Image.fromarray(pixels)


def make_pack(args, mods: Path) -> int:
    places = Places("", "")
    for scene in SCENES[:2]:
        dump = args.output / f"dump-{scene}"
        with Game(args.executable, out=args.output / f"trace-{scene}", settings={"menu_scale": 1, "touch_controls": 0, "internal_scale": 1, "mod.3d-monsters": 0},
                  env={"SDL_AUDIODRIVER": "dummy", "MEMORIES_DUMP_TEXTURES": str(dump)}, headless=True, timeout=900) as game:
            play(game, scene, lambda count, each: game.step(count * each))
        places.assets(str(dump / "assets.txt"))
        shutil.rmtree(dump)
    entries = places.manifest
    wa = disc_files.load(Path(os.environ["MEMORIES_DISC"])).wa
    for package, _ in campaign_map.PACKAGES:
        entries += [map_art.texture_entry(texture, "") for texture in map_art.textures(wa, package)]
    folder = mods / "test-pack"
    (folder / "images").mkdir(parents=True)
    for number, entry in enumerate(entries):
        entry["file"] = f"{number:05d}.png"
        entry.setdefault("alias", "a pattern")
        pattern(number, entry["width"], entry["height"]).save(folder / "images" / entry["file"])
    (folder / "images/manifest.json").write_text(json.dumps(entries))
    (folder / "mod.json").write_text(json.dumps({"id": "test-pack", "name": "Test pack", "version": "1", "textures": "images"}))
    return len(entries)


def seen(args, mods: Path, scene: str, on: int, check: str = "") -> tuple[list, Path, str]:
    out, hashes = args.output / f"{scene}-{on}{check}", []
    settings = {"menu_scale": 1, "touch_controls": 0, "internal_scale": args.scale, "pgxp": 2, "msaa": 0, "mod.3d-monsters": 0, "mod.test-pack": 1,
                "gpu_models": on, **dict(item.split("=", 1) for item in args.set)}
    env = {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "MEMORIES_DUMP_PICTURE": "1", "MEMORIES_TRACE": "frames",
           **({"MEMORIES_GLES": "1"} if args.gles else {}), **({"MEMORIES_GPU_MODELS_CHECK": check} if check else {})}
    with Game(args.executable, out=out, mods_dir=mods, settings=settings, env=env, headless=False, timeout=1800) as game:
        def look(count, each):
            for _ in range(count):
                game.step(each)
                game.shot(f"{len(hashes):04d}.png")
                hashes.append(game.hash())
        play(game, scene, look)
    return hashes, out, (out / "game.log").read_text(errors="replace")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--executable", type=Path, default=ROOT / "tmp/pc/game32/memories-pc")
    parser.add_argument("--scale", type=int, default=2)
    parser.add_argument("--gles", action="store_true")
    parser.add_argument("--set", nargs="*", default=[], metavar="KEY=VALUE", help="more settings, as pgxp=0")
    parser.add_argument("--output", type=Path, default=ROOT / "tmp/pack-models-test")
    args = parser.parse_args()
    args.executable, args.output = args.executable.resolve(), args.output.resolve()
    if "MEMORIES_DISC" not in os.environ:
        parser.error("MEMORIES_DISC names no disc")
    shutil.rmtree(args.output, ignore_errors=True)
    mods = args.output / "mods"
    mods.mkdir(parents=True)
    print(f"a pack of {make_pack(args, mods)} images", flush=True)
    ok = True
    for scene, check in (*((scene, "") for scene in SCENES), ("board", "apart")):
        with ThreadPoolExecutor(2) as pool:
            (off, one, _), (on, other, log) = pool.map(lambda way: seen(args, mods, scene, way, check), (0, 1))
        by = [apart(one / f"{look:04d}.png", other / f"{look:04d}.png") for look in range(len(off))]
        # An image is finer than the texel it lies on: where a pixel falls between two of its own, the two ways may round apart. Seen
        # once in 510 looks, at 4x: a pixel of 1.2 million, two levels off, as the patterns' neighbours are.
        near = [look for look, (pixels, levels, _) in enumerate(by) if pixels and pixels <= args.scale / 2 and levels <= 4]
        unlike = [look for look, (pixels, _, _) in enumerate(by) if pixels and look not in near]
        images = sum(int(count) for count in re.findall(r"(\d+) with a pack's image", log))
        fine = off == on and not unlike and len(near) <= len(off) // 100 and images > 0
        ok &= fine
        print(f"{scene}{', apart' if check else ''}: {len(off)} looks, {len(unlike)} other pictures {unlike[:4]}, {len(near)} by a pixel or two, memory in {sum(a != b for a, b in zip(off, on))}, "
              f"{images} draws of models with an image: {'ok' if fine else 'WRONG'}", flush=True)
    print("test_pack_models:", "passed" if ok else "FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
