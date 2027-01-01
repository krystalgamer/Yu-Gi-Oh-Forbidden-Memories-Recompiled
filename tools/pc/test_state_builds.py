#!/usr/bin/env python3
"""A save state goes by the build of the executable that runs, and one of another build is carried over whole (state.c, relocate).

    python3 tools/pc/test_state_builds.py [--executable PATH] [--disc PATH]

One state, of the town map, is loaded three times and the frames after it compared:

- as it is, in the build's own folder;
- `stale`: with the program folder's buildid and symbol table of another build, as they are for an executable kept while the
  folder was built again (that build's functions of the port's own lie elsewhere). The state is the executable's own, so
  nothing in it may move: the map keeps the addresses of HMD drivers;
- `carried`: as a state of another build in which a function lay where a link of the frame's ordering tables looks like it
  does. A link's top byte is the length of its packet, and one of nine words at 0x0C9E10 is the word 0x090C9E10.

Another, of a 3D battle whose two monsters are a mod's bigger model, twice: as it is, and

- `fight`: as a state of another build that had the drivers of the models' polygons elsewhere. The slots' arenas keep their
  addresses in every primitive. That build also had other functions where corners and texels of the arenas would point, and
  drivers where words that begin in the middle of two would: none of those may move.

Each ended the game when it was carried wrong. Needs the disc (notes/pc-build.md; the fight cuts its model from the image,
--disc or MEMORIES_DISC, and is left out without one) and a Linux game, of 32 or 64 bits."""
import argparse
import itertools
import os
from pathlib import Path
import shutil
import struct
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_mod_models as models  # noqa: E402
from test_gpu_models import chunk, start_battle  # noqa: E402
from yfm_control import ControlError, Game  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
FRAMES = 40
NATIVE = 0x08000000   # the port's own code on Linux (build_game32.py, link_linux)
TABLES = 0xE9D90      # gGraphics_apOrderingTables
OTHER = "0badb01d"    # the other build's id
ELSEWHERE = 0xB8000000   # where it had the drivers: no code of a build's own, nor an address of the console's
NEGATIVE = 0xC0000000    # a small corner's or normal's two numbers, from here on
LOOKALIKES = 100      # of each kind


def town(game):
    game.goto("map")
    game.step(200)


def fight(game):
    start_battle(game, models.MOD_MODEL_CARD, models.MOD_MODEL_CARD)
    game.step(860)   # slot 0's is seen


def play(executable, out, program, state, make=None, mods=None):
    """The hashes of the frames after `state` is loaded (or, to `make` it, saved), and the log."""
    env = {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "MEMORIES_PROGRAM_DIR": str(program)}
    settings = {"menu_scale": 1, "touch_controls": 0, "internal_scale": 1}
    if mods:
        env["MEMORIES_TRACE"] = "mods"
        settings["mod.test-models"] = 1
    seen = []
    with Game(executable, out=out, settings=settings, env=env, headless=False, timeout=300, mods_dir=mods) as game:
        if make:
            make(game)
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


def of_other_build(state):
    return state[:12] + struct.pack("<I", int(OTHER, 16)) + state[16:]


def moved_drivers(state, rows):
    """The state as a build with the drivers elsewhere would have saved it, and that build's symbols."""
    arenas = chunk(state, "mod-arenas")
    assert len(arenas) > 1 << 20, "the state has no arenas of a bigger model"
    at, first = state.index(arenas), len(arenas) % 4
    words = list(struct.unpack_from(f"<{len(arenas) // 4}I", arenas, first))
    # Three primitives of a kind at the least: a corner may be like a function's address, once.
    starts = {row[0] for row in rows if row[2].startswith("Model_")}
    drivers = sorted(word for word in starts.intersection(words) if words.count(word) >= 3)
    assert len(drivers) >= 2, f"the arenas have {len(drivers)} drivers"
    there = {driver: ELSEWHERE + 0x10000 * i for i, driver in enumerate(drivers)}
    words = [there.get(word, word) for word in words]
    changed = arenas[:first] + struct.pack(f"<{len(words)}I", *words)

    # Words that mean something else: those of a corner or a texel, for one who takes any function's address; and what begins
    # inside of two, for one who reads at any offset. None that the state has anywhere else.
    rest = state[:at] + state[at + len(arenas):]

    def lookalikes(start, but):
        found = {}
        for word in struct.unpack_from(f"<{(len(changed) - start) // 4}I", changed, start):
            if NEGATIVE <= word < 0xFFFFFFFF and word not in but:
                found[word] = found.get(word, 0) + 1
        often = (word for word in sorted(found, key=lambda word: (-found[word], word)) if struct.pack("<I", word) not in rest)
        taken = list(itertools.islice(often, LOOKALIKES))
        assert len(taken) == LOOKALIKES, f"only {len(taken)} words are like an address"
        return taken

    whole, inside = lookalikes(first, ()), lookalikes(first + 2, set(words))
    # A byte each, under the names of functions that the fight has nothing of.
    code = [row for row in rows if (row[0] < 0x03000000 or row[0] >= NATIVE) and row[0] not in there]
    moved = dict(zip([row[2] for row in code if not row[2].startswith(("Model_", "GsU_"))][-LOOKALIKES:], whole))
    moved |= zip([row[2] for row in code if row[2].startswith("Model_")][-LOOKALIKES:], inside)
    assert len(moved) == 2 * LOOKALIKES
    other = [(moved[name], 1, name) if name in moved else (there.get(address, address), size, name)
             for address, size, name in rows]
    return state[:at] + changed + state[at + len(arenas):], other


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--executable", type=Path, default=ROOT / "tmp/pc/game32/memories-pc")
    parser.add_argument("--disc", type=Path, default=os.environ.get("MEMORIES_DISC"))
    args = parser.parse_args()
    if args.disc:
        os.environ["MEMORIES_DISC"] = str(args.disc.resolve())
    executable = args.executable.resolve()
    program = executable.parent
    own = (program / "buildid").read_text().strip()
    rows = rows_of(program / "symbols" / f"{own}.txt")
    out = ROOT / "tmp/pc/state-builds"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    failed = False
    with tempfile.TemporaryDirectory(prefix="yfm-state-builds-") as made:
        made, state = Path(made), out / "map.state"
        want, _ = play(executable, out / "own", program, state, make=town)

        # Every function of the port's own 256 bytes on.
        stale = folder(program, made / "stale", OTHER, [(at + 256 * (NATIVE <= at), size, name) for at, size, name in rows])
        (stale / "buildid").write_text(OTHER + "\n")

        # GsSortOt, whose address the map keeps nowhere, where the link points.
        data = state.read_bytes()
        link = link_like_code(data)
        other = [row for row in rows if row[2] != "GsSortOt" and not row[0] <= link < row[0] + max(row[1], 1)]
        carried = folder(program, made / "carried", OTHER, other + [(link, 1, "GsSortOt")])
        moved = made / "moved.state"
        moved.write_bytes(of_other_build(data))
        cases = [("stale", stale, state, want, None), ("carried", carried, moved, want, None)]

        if args.disc:
            mods, battle = made / "mods", out / "battle.state"
            models.write_mod(mods, "middle", models.disc_record(args.disc, models.DARK_MAGICIAN))
            fought, _ = play(executable, out / "own-fight", program, battle, make=fight, mods=mods)
            data, other = moved_drivers(battle.read_bytes(), rows)
            moved = made / "moved-battle.state"
            moved.write_bytes(of_other_build(data))
            cases.append(("fight", folder(program, made / "fight", OTHER, other), moved, fought, mods))
        else:
            print("fight: left out without a disc image (--disc, MEMORIES_DISC)")

        for name, where, what, want, mods in cases:
            try:
                seen, log = play(executable, out / name, where, what, mods=mods)
                same = seen == want
                told = f"{sum(a == b for a, b in zip(seen, want))} of {FRAMES} frames as the build's own"
                if name != "stale" and "carried over to" not in log:
                    same, told = False, "the state was not taken for another build's"
            except ControlError as error:
                same, told = False, "the game ended: " + str(error).splitlines()[0][:160]
            failed |= not same
            print(f"{name}: {told}: {'ok' if same else 'FAILED'}", flush=True)
    sys.exit(failed)


if __name__ == "__main__":
    main()
