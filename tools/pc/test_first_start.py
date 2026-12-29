#!/usr/bin/env python3
"""What an install starts at, in the built game (user-supplied disc; notes/pc-build.md, "What a new install starts
at"): Internal 2x and Precise geometry at Textures and positions (macOS: Off) where no start of the game left anything
yet, and what it had everywhere else.

Each case is a user directory and one or more starts in it, with a window that does not open (SDL's offscreen driver)
and no settings file named, from a folder that is no checkout, as a release runs. The size of the picture at the boot
logos and the resolution and Precise geometry in settings.txt are looked at, and with them the mark of a new install
(menu.c, INSTALL_NEW).
--gles tries OpenGL ES 3, and its context lost in the first run; it needs one for the executable's word size.
A machine without a graphics card is told to pass for one that has it (MEMORIES_TEST_GL_RENDERER).

    python3 tools/pc/test_first_start.py [--executable PATH] [--gles] [--jobs N]
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import shutil
import sys

import yfm_control
from yfm_control import Game

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "tmp/pc/first-start-test"
LOGO = 200      # a frame of the boot's 320x240 pictures (the movie after them is never scaled), past the trial of 2x
EARLY = 60      # one within it
QUIET = "a new install without the 2x picture"
TOLD = "refused ("
NEVER = "\0"
FIRST = "0" if sys.platform == "darwin" else "2"   # Precise geometry, of a new install

# Video > Resolution > Internal 2x, by the keyboard
PICK_2X = ",".join(f"{20 + 3 * at}:key:{key}" for at, key in enumerate(["f10", "right"] + ["down"] * 7 + ["right", "down", "return"]))

# name: (what is in the user directory, [(variables, the scale seen, what is saved, in the log, not in it)]).
# "end" among the variables is how the start ends: "quit" at LOGO, else "quit", "kill" or "restart" at EARLY, or "killed late".
NOTHING, PLAYED = {}, {"reports/last-session.log": "x\n", "cache/card-art/x": ""}
CASES = {
    "new": (NOTHING, [({}, 2, "2", "works here", QUIET), ({}, 2, "2", "", QUIET)]),
    "new, a card and a mod first": ({"saves/my.mcr": "x", "mods/one/readme.txt": "x"}, [({}, 2, "2", "", QUIET)]),
    "left at the disc's dialog": ({"reports/x": "", "settings.txt": f"internal_scale=2\npgxp={FIRST}\nnew_install=1\n"}, [({}, 2, "2", "", QUIET)]),
    "played, no settings": (PLAYED, [({}, 1, None, "", QUIET), ({}, 1, None, "", QUIET)]),
    "played, only its saves": ({"saves/slot03.sav": "x"}, [({}, 1, None, "", QUIET)]),
    "settings without the key": ({"settings.txt": "volume=40\n"}, [({}, 1, None, "", QUIET), ({}, 1, None, "", QUIET)]),
    "1x chosen": ({"settings.txt": "internal_scale=1\n"}, [({}, 1, "1", "", QUIET)]),
    "4x chosen": ({"settings.txt": "internal_scale=4\n"}, [({}, 4, "4", "", QUIET)]),
    "no OpenGL picture": (NOTHING, [({"MEMORIES_GL_PICTURE": "0"}, 1, "1", QUIET, TOLD), ({}, 1, "1", "", QUIET)]),
    "OpenGL by the CPU": (NOTHING, [({"MEMORIES_TEST_GL_RENDERER": "llvmpipe (LLVM 21, 256 bits)"}, 1, "1", QUIET, TOLD), ({}, 1, "1", "", QUIET)]),
    "2x refused": (NOTHING, [({"MEMORIES_GL_FAIL_SCALE": "2"}, 1, "1", QUIET, TOLD), ({}, 1, "1", "", QUIET)]),
    "2x refused to a player": ({"settings.txt": "internal_scale=2\n"}, [({"MEMORIES_GL_FAIL_SCALE": "2"}, 1, "2", TOLD, QUIET), ({}, 2, "2", "", QUIET)]),
    "killed while 2x is tried": (NOTHING, [({"end": "kill"}, 2, "2 trying", "", QUIET), ({}, 1, "1", QUIET, NEVER), ({}, 1, "1", "", QUIET)]),
    "killed once it works": (NOTHING, [({"end": "killed late"}, 2, "2", "works here", QUIET), ({}, 2, "2", "", QUIET)]),
    "closed while 2x is tried": (NOTHING, [({"end": "quit"}, 2, "2 new", "", QUIET), ({}, 2, "2", "works here", QUIET)]),
    "restarted while 2x is tried": (NOTHING, [({"end": "restart"}, 2, "2", "works here", QUIET)]),
    "a variable": (NOTHING, [({"MEMORIES_INTERNAL_SCALE": "4"}, 4, "2", "", QUIET), ({}, 2, "2", "", QUIET)]),
    "the console look": (NOTHING, [({"MEMORIES_ORIGINAL_LOOK": "1"}, 1, "2 new", "", "works here"), ({}, 2, "2", "works here", QUIET)]),
    "headless": (NOTHING, [({"MEMORIES_HEADLESS": "1"}, 1, None, "", QUIET)]),
}
LOST = {
    "context lost": (NOTHING, [({"MEMORIES_TEST_GL_RESET": "100"}, 2, "2", "device was reset", QUIET), ({}, 2, "2", "", QUIET)]),
    "context lost for good": (NOTHING, [({"MEMORIES_TEST_GL_RESET": "100fail"}, 1, "1", QUIET, NEVER), ({}, 1, "1", "", QUIET)]),
    "...after the console look": (NOTHING, [({"MEMORIES_TEST_GL_RESET": "150fail", "MEMORIES_REPLAY_HOLD_AT": "30:original_look=1,60:original_look=0"},
                                             1, "1", QUIET, NEVER)]),
    "...after 2x was picked": (NOTHING, [({"MEMORIES_TEST_GL_RESET": "150fail", "MEMORIES_SDL_SCRIPT": PICK_2X}, 2, "2", "", QUIET)]),
}

# What settings.txt then has of Precise geometry after each start (None: nothing), where it is not a new install's FIRST.
PRECISE = {
    "played, no settings": (None, None), "played, only its saves": (None,), "settings without the key": (None, None),
    "1x chosen": (None,), "4x chosen": (None,), "2x refused to a player": (None, None), "headless": (None,),
    "killed while 2x is tried": (FIRST, "0", "0"),   # what the driver may have died of
}


def saved(user):
    path = user / "settings.txt"
    lines = dict(line.split("=", 1) for line in path.read_text().split() if "=" in line) if path.is_file() else {}
    if "internal_scale" not in lines:
        return None
    return lines["internal_scale"] + {None: "", "1": " new", "2": " trying"}[lines.get("new_install")]


def precise(user, key="pgxp"):
    path = user / "settings.txt"
    return dict(line.split("=", 1) for line in path.read_text().split() if "=" in line).get(key) if path.is_file() else None


def environment(arguments, user, env):
    return {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "MEMORIES_DUMP_PICTURE": "1", "MEMORIES_TRACE": "menu,frames",
            "MEMORIES_NO_MONITOR": "1", "MEMORIES_TEST_GL_RENDERER": "a graphics card", "MEMORIES_SETTINGS": "",
            "MEMORIES_USER_DIR": str(user), **({"MEMORIES_GLES": "1"} if arguments.gles else {}), **env}


def run(arguments, name, files, starts):
    out = OUT / name.replace(" ", "-").replace(",", "").replace("'", "")
    shutil.rmtree(out, ignore_errors=True)
    user, wrong = out / "player", []
    for path, text in files.items():
        (user / path).parent.mkdir(parents=True, exist_ok=True)
        (user / path).write_text(text)
    for at, (env, scale, kept, said, unsaid) in enumerate(starts):
        env = dict(env)
        end = env.pop("end", "")
        shot = out / f"start-{at}/logo.ppm"
        if end == "restart":   # the game it becomes has no control channel: it ends itself
            env.update(MEMORIES_DUMP_FRAME=str(LOGO), MEMORIES_DUMP_PATH=str(shot))
        with Game(arguments.executable, out=out / f"start-{at}", env=environment(arguments, user, env), headless=False, timeout=600) as game:
            game.wait_until(lambda g: g.frame >= (EARLY if end in ("quit", "kill", "restart") else LOGO), 3000, what="the logos")
            if end == "restart":
                game.command(f"record_boot {out / 'boot.yfmreplay'}")
                game.process.wait(300)
            else:
                game.shot(shot)
            size = tuple(map(int, shot.read_bytes()[:20].split()[1:3]))
            if end.startswith("kill"):
                game.process.kill()
                game.process.wait()
        log = (out / f"start-{at}/game.log").read_text(errors="replace")
        if size != (320 * scale, 240 * scale):
            wrong.append(f"start {at}: the picture is {size}, not {scale}x")
        if saved(user) != kept:
            wrong.append(f"start {at}: {saved(user)!r} is saved, not {kept!r}")
        want = PRECISE.get(name, (FIRST,) * len(starts))[at]
        if precise(user) != want:
            wrong.append(f"start {at}: Precise geometry {precise(user)!r} is saved, not {want!r}")
        if (precise(user, "gpu_models") == "0") != (name == "killed while 2x is tried" and at > 0):   # died of its programs, it may have
            wrong.append(f"start {at}: the models on the GPU are {precise(user, 'gpu_models')!r}")
        made, works = log.find("plain programs with depths are made"), log.find("works here")
        if FIRST != "0" and works >= 0 and want == FIRST and not 0 <= made < works:
            wrong.append(f"start {at}: Precise geometry's programs were not made while 2x was tried")
        tried = log.find("models on the GPU: the driver was tried")
        if works >= 0 and not 0 <= tried < works:
            wrong.append(f"start {at}: the models' programs were not made while 2x was tried")
        if said not in log or unsaid in log:
            wrong.append(f"start {at}: the log lacks {said!r} or has {unsaid!r}")
        if "MEMORIES_HEADLESS" not in env and not (user / "reports").is_dir():
            wrong.append(f"start {at}: no reports/ in the user directory: this is not how a release runs")
    print(f"{name}: {'; '.join(wrong) or 'ok'}", flush=True)
    return not wrong


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--executable", type=Path, default=ROOT / "tmp/pc/game32/memories-pc")
    parser.add_argument("--gles", action="store_true")
    parser.add_argument("--jobs", type=int, default=2)
    arguments = parser.parse_args()
    # The game's working directory: with a tmp/pc in it (a checkout) it would keep its reports there (crash.c).
    yfm_control.ROOT = OUT / "elsewhere"
    yfm_control.ROOT.mkdir(parents=True, exist_ok=True)
    with Game(arguments.executable, out=OUT / "probe", env=environment(arguments, OUT / "probe/player", {}), headless=False, timeout=600) as game:
        game.step(5)
    if "OpenGL picture pass on" not in (OUT / "probe/game.log").read_text(errors="replace"):
        print(f"test_first_start: no OpenGL {'ES ' if arguments.gles else ''}3 here for {arguments.executable}: nothing was tried")
        return 2
    cases = {**CASES, **(LOST if arguments.gles else {})}
    with ThreadPoolExecutor(arguments.jobs) as pool:
        good = list(pool.map(lambda case: run(arguments, case[0], *case[1]), cases.items()))
    print("test_first_start:", "passed" if all(good) else "FAILED")
    return 0 if all(good) else 1


if __name__ == "__main__":
    sys.exit(main())
