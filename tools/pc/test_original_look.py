#!/usr/bin/env python3
"""Live test of Video > Original console look (built game with the OpenGL picture and user-supplied disc).

A duel with a card played, then a 3D battle of the game's own (both monsters and
the start of an attack), four times in step: `raised`, with everything the switch holds turned up; `plain`, a player who
turned none of it up; `look`, the raised settings with the switch on; and
`switched`, the raised ones with the switch turned on and off again in the
middle of the duel and of the battle. Every few VBlanks the hash of VRAM must be
the same in all four, and the picture, pixel for pixel, plain's while the switch
is on and raised's while it is off, from the first look a few frames after the
change. The window as composed is compared too, look's against plain's.

Then states: one saved with the switch on is loaded with it off, and the other
way round, and each must go on as a state of its own kind does.

No window opens (SDL's offscreen driver). --gles needs OpenGL ES 3 for the
executable's word size. Anti-aliased pictures may differ from run to run
(notes/pc-build.md, "Internal resolution"), so it is raised only with --set msaa=4.

    python3 tools/pc/test_original_look.py [--executable PATH] [--scale 2] [--gles] [--set msaa=4 ...]
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import shutil
import struct
import sys

from yfm_control import Game

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "tmp/pc/original-look-test"
DECK = [1, 35, 58, 4, 9, 16, 21, 38, 70, 82] * 4
RAISED = {"gpu_models": 1, "xbr": 1, "hd_text": 1, "pgxp": 1}
PLAIN = {"internal_scale": 1, "gpu_models": 0, "msaa": 0, "xbr": 0, "hd_text": 0, "pgxp": 0}
BLUE_EYES, DARK_MAGICIAN = 1, 35
ANIMATED_BATTLE = 1
EVERY = 12     # VBlanks between two looks
SETTLE = 8     # frames after a change before the picture must be the other one


class Run:
    def __init__(self, arguments, name, settings, env, shots=()):
        self.name, self.looks, self.marks, self.states = name, [], {}, {}
        self.out = OUT / name
        shutil.rmtree(self.out, ignore_errors=True)
        (self.out / "shots").mkdir(parents=True)
        env = {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "MEMORIES_DUMP_PICTURE": "1",
               "MEMORIES_SCREENSHOT_DIR": str(self.out / "shots"), **({"MEMORIES_GLES": "1"} if arguments.gles else {}), **env}
        if shots:
            env["MEMORIES_SDL_SCRIPT"] = ",".join(f"{frame}:shot" for frame in shots)
        settings = {"menu_scale": 1, "touch_controls": 0, "scale": 2, "mod.3d-monsters": 0, "mod.hand-camera": 0, **settings}
        self.game = Game(arguments.executable, out=self.out, settings=settings, env=env, headless=False, timeout=600)

    def step(self, count):
        for _ in range(count // EVERY):
            self.real_step(EVERY)
            self.looks.append((self.game.frame, self.game.hash(), self.game.shot(f"{len(self.looks):04d}.ppm")))

    def play(self):
        with self.game as game:
            game.goto("duel", opponent=1, deck=DECK)
            game.duel_ready()
            game.wait_turn(("hand",))
            self.real_step = game.step
            self.marks["duel"] = game.frame
            self.step(60)
            self.states["duel"] = game.save("duel.state")
            game.press("right", hold=4, after=8)
            for key in ("cross", "right", "cross", "cross", "cross", "cross"):   # raised, face up, a zone, a star, down
                game.press(key, hold=4, after=6)
                self.step(48)
            self.step(60)
            self.marks["duel over"] = game.frame
            game.goto("debug")
            battle = b"".join(struct.pack("<4H", *side) for side in ((BLUE_EYES, 0, 0, 0), (DARK_MAGICIAN, 1, 0, 0)))
            game.poke("gMain_aAnimatedBattleModels", battle)
            game.poke("gMain_bReturnMode", bytes([0]))
            game.poke("gMain_bActiveModeState", bytes([ANIMATED_BATTLE]))
            game.step(1500)   # both monsters are in, and the attack begins
            self.marks["battle"] = game.frame
            self.step(120)
            self.states["battle"] = game.save("battle.state")
            self.step(240)
            self.marks["battle over"] = game.frame
        return self


def after(arguments, name, settings, state):
    """What a state goes on as: the hash and the picture of every look for a second."""
    run = Run(arguments, name, settings, {})
    with run.game as game:
        run.real_step = game.step
        game.step(30)
        game.load(state)
        run.step(60)
    return [(value, path.read_bytes()) for _, value, path in run.looks]


def menu_rows(arguments, raised):
    """The Video menu's rows, from the log as it opens: which are dimmed, and what they say."""
    held = {"Video | Resolution", "Video | HD text", "Video | Fast HD pack drawing", "Video | 3D models on the GPU", "Video | Anti-aliasing",
            "Video | Precise geometry", "Effects | xBR pixel smoothing"} | {f"Resolution | {row}" for row in ("Console resolution", "Internal 2x", "Internal 4x")}
    problems = []
    for name, settings, env, live in (("off", raised, {}, held), ("on", {**raised, "original_look": 1}, {}, set()),
                                      ("on, a variable", {**raised, "original_look": 1}, {"MEMORIES_INTERNAL_SCALE": "2"},
                                       {row for row in held if "Resolution" in row or "Fast" in row})):
        run = Run(arguments, "menu-" + name.replace(", ", "-").replace(" ", "-"), settings,
                  {"MEMORIES_TRACE": "menu", "MEMORIES_SDL_SCRIPT": "40:key:f10,44:key:right", **env})
        with run.game as game:
            game.wait_until(lambda g: g.frame >= 60, 3000)
        rows = {}
        for line in game.log_path.read_text(errors="replace").splitlines():
            if "row: " in line:
                menu, label, state, hint = (line.split("row: ", 1)[1] + " ").split(" | ")
                rows[f"{menu} | {label}"] = (state, hint.strip())
        for row in sorted(held):
            want = ("live",) if row in live else ("dimmed", "set by Original console look")
            if rows.get(row, ())[:len(want)] != want:
                problems.append(f"the look {name}: {row} is {rows.get(row)}, not {want}")
        said = {row for row, (state, hint) in rows.items() if hint == "set by Original console look"}
        if said - held - {"Resolution | Internal 8x"} - {row for row in said if row.split(" | ")[0] in ("Anti-aliasing", "Precise geometry")}:
            problems.append(f"the look {name}: it holds rows it should not: {sorted(said)}")
    print("the menu's rows:", "; ".join(problems) or "ok", flush=True)
    return problems


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--executable", type=Path, default=ROOT / "tmp/pc/game32/memories-pc")
    parser.add_argument("--scale", type=int, default=2)
    parser.add_argument("--gles", action="store_true")
    parser.add_argument("--set", nargs="*", default=[], metavar="KEY=VALUE", help="more raised settings, as msaa=4; a mod's (mod.3d-monsters=1) are for all four")
    parser.add_argument("--jobs", type=int, default=2)
    arguments = parser.parse_args()
    more = dict(item.split("=", 1) for item in arguments.set)
    raised = {**RAISED, "internal_scale": arguments.scale, **more}
    plain = {**{key: value for key, value in more.items() if key.startswith("mod.")}, **PLAIN}
    problems = []

    def check(ok, what):
        if not ok:
            problems.append(what)
            print("WRONG:", what, flush=True)

    problems += menu_rows(arguments, raised)
    first = Run(arguments, "raised", raised, {}).play()
    marks = first.marks
    changes = []   # (from, until): the switch on
    for scene in ("duel", "battle"):
        length = marks[scene + " over"] - marks[scene]
        changes.append((marks[scene] + length // 4, marks[scene] + length * 2 // 3))
    asks = ",".join(f"{on}:original_look=1,{off}:original_look=0" for on, off in changes)
    shots = [sum(change) // 2 for change in changes]
    with ThreadPoolExecutor(arguments.jobs) as pool:
        console, look, switched = pool.map(lambda run: Run(arguments, *run).play(), (
            ("plain", plain, {}, shots),
            ("look", {**raised, "original_look": 1}, {}, shots),
            ("switched", raised, {"MEMORIES_REPLAY_HOLD_AT": asks})))
    runs = (first, console, look, switched)
    print(f"{len(first.looks)} looks, the switch on at {changes}")
    for run in runs[1:]:
        check([(frame, value) for frame, value, _ in run.looks] == [(frame, value) for frame, value, _ in first.looks],
              f"{run.name}: VRAM is not raised's")
    differs, slowest = {"duel": 0, "battle": 0}, 0
    for looks in zip(*(run.looks for run in runs)):
        frame = looks[0][0]
        up, down, on, turned = (path.read_bytes() for _, _, path in looks)
        scene = "duel" if frame <= marks["duel over"] else "battle"
        differs[scene] += up != down
        check(on == down, f"look: the picture of frame {frame} is not plain's")
        within = [change for change in changes if change[0] <= frame < change[1]]
        since = min([frame - at for change in changes for at in change if at <= frame] or [1 << 30])
        want = down if within else up
        if turned != want and since <= SETTLE:
            slowest = max(slowest, since)
            continue
        check(turned == want, f"switched: the picture of frame {frame}, {since} after a change, is not {'plain' if within else 'raised'}'s")
    check(all(differs.values()), f"raised looks as plain does ({differs}): nothing was tried")
    print(f"raised is not plain in {differs} looks; the latest look still changing after a switch: {slowest} frames")
    windows = [sorted((run.out / "shots").glob("*.bmp"), key=lambda path: int(path.stem.rsplit("-", 1)[1])) for run in (console, look)]
    check(len(windows[0]) == len(windows[1]) == len(shots), f"window pictures: {[len(w) for w in windows]}")
    check(all(a.read_bytes() == b.read_bytes() for a, b in zip(*windows)), "look: the window is not plain's")

    on = {**raised, "original_look": 1}
    jobs = [(scene, kind, settings, run) for scene in ("duel", "battle") for kind, settings in (("off", raised), ("on", on))
            for run in (first, look)]
    with ThreadPoolExecutor(arguments.jobs) as pool:
        went = list(pool.map(lambda job: after(arguments, f"after-{job[0]}-{job[1]}-{job[3].name}", job[2], job[3].states[job[0]]), jobs))
    for at in range(0, len(jobs), 2):
        scene, kind = jobs[at][:2]
        for what, part in (("VRAM", 0), ("picture", 1)):
            check([look[part] for look in went[at]] == [look[part] for look in went[at + 1]],
                  f"{scene}, played with the switch {kind}: the {what} differs with where the state was saved")
    print(f"{len(jobs)} plays of states")
    print("test_original_look:", "FAILED" if problems else "passed")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
