#!/usr/bin/env python3
"""A save state goes by the build of the executable that runs, and one of another build is carried over whole (state.c, relocate).

    python3 tools/pc/test_state_builds.py [--executable PATH]

One state, of the town map, is loaded three times and the frames after it compared:

- as it is, in the build's own folder;
- `stale`: with the program folder's buildid and symbol table of another build, as they are for an executable kept while the
  folder was built again (that build's functions of the port's own lie elsewhere). The state is the executable's own, so
  nothing in it may move: the map keeps the addresses of HMD drivers;
- `carried`: as a state of another build in which a function lay where a link of the frame's ordering tables looks like it
  does. A link's top byte is the length of its packet, and one of nine words at 0x0C9E10 is the word 0x090C9E10.

Either ended the game when it was carried wrong. Needs the disc (notes/pc-build.md) and a
Linux game, of 32 or 64 bits."""
import argparse
import os
from pathlib import Path
import shutil
import struct
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_gpu_models import chunk  # noqa: E402
from yfm_control import ControlError, Game  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
FRAMES = 40
NATIVE = 0x08000000   # the port's own code on Linux (build_game32.py, link_linux)
TABLES = 0xE9D90      # gGraphics_apOrderingTables
OTHER = "0badb01d"    # the other build's id


def play(executable, out, program, state, make=False):
    """The hashes of the frames after `state` is loaded (or, to make it, saved), and the log."""
    env = {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "MEMORIES_PROGRAM_DIR": str(program)}
    settings = {"menu_scale": 1, "touch_controls": 0, "internal_scale": 1}
    seen = []
    with Game(executable, out=out, settings=settings, env=env, headless=False, timeout=300) as game:
        if make:
            game.goto("map")
            game.step(200)
            game.save(state)
        else:
            game.step(30)
        game.load(state)
        for _ in range(FRAMES):
            game.step(1)
            seen.append(game.hash())
    return seen, (out / "game.log").read_text(errors="replace")


def rows_of(path):
    return [(int(at, 16), int(size, 16), name) for at, size, name in
            (line.split() for line in path.read_text().splitlines())]


def folder(program, to, build_id, rows):
    """The program folder again at `to`, with `rows` as the symbol table of `build_id`."""
    to.mkdir()
    for entry in program.iterdir():
        if entry.name not in ("buildid", "symbols"):
            (to / entry.name).symlink_to(entry)
    shutil.copytree(program / "symbols", to / "symbols")
    shutil.copy2(program / "buildid", to / "buildid")
    (to / "symbols" / f"{build_id}.txt").write_text("".join(f"{at:08x} {size:08x} {name}\n" for at, size, name in sorted(rows)))
    return to


def link_like_code(state):
    """A link of the frame's lists that has the top byte of an address of the port's code or more."""
    ram = chunk(state, "memory")[:0x200000]

    def word(at):
        return struct.unpack_from("<I", ram, at & 0xFFFFFF)[0]

    for table in range(4):
        at = word(word(TABLES + 4 * table) + 16) & 0xFFFFFF
        while at < len(ram):
            if NATIVE <= word(at) < 0x10000000:
                return word(at)
            at = word(at) & 0xFFFFFF
    sys.exit("the map's lists have no packet of eight words or more: another scene is needed")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--executable", type=Path, default=ROOT / "tmp/pc/game32/memories-pc")
    executable = parser.parse_args().executable.resolve()
    program = executable.parent
    own = (program / "buildid").read_text().strip()
    rows = rows_of(program / "symbols" / f"{own}.txt")
    out = ROOT / "tmp/pc/state-builds"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    failed = False
    with tempfile.TemporaryDirectory(prefix="yfm-state-builds-") as made:
        made, state = Path(made), out / "map.state"
        want, _ = play(executable, out / "own", program, state, make=True)

        # Every function of the port's own 256 bytes on.
        stale = folder(program, made / "stale", OTHER, [(at + 256 * (NATIVE <= at), size, name) for at, size, name in rows])
        (stale / "buildid").write_text(OTHER + "\n")

        # GsSortOt, whose address the map keeps nowhere, where the link points.
        data = state.read_bytes()
        link = link_like_code(data)
        other = [row for row in rows if row[2] != "GsSortOt" and not row[0] <= link < row[0] + max(row[1], 1)]
        carried = folder(program, made / "carried", OTHER, other + [(link, 1, "GsSortOt")])
        moved = made / "moved.state"
        moved.write_bytes(data[:12] + struct.pack("<I", int(OTHER, 16)) + data[16:])

        for name, where, what in (("stale", stale, state), ("carried", carried, moved)):
            try:
                seen, log = play(executable, out / name, where, what)
                same = seen == want
                told = f"{sum(a == b for a, b in zip(seen, want))} of {FRAMES} frames as the build's own"
                if name == "carried" and "carried over to" not in log:
                    same, told = False, "the state was not taken for another build's"
            except ControlError as error:
                same, told = False, "the game ended: " + str(error).splitlines()[0][:160]
            failed |= not same
            print(f"{name}: {told}: {'ok' if same else 'FAILED'}", flush=True)
    sys.exit(failed)


if __name__ == "__main__":
    main()
