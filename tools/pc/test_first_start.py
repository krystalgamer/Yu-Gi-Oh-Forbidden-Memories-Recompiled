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

With --gles also what a new install on a phone starts with, 4x anti-aliasing (MEMORIES_TEST_PHONE), and the watch over the
pace it leaves (picture_guard.h): the screens are played on the virtual clock, where a picture takes the time
MEMORIES_TEST_SLOW_PICTURE says, so that nothing here depends on this machine's speed. The samples have to stay in the GPU's
tiles for that: Mesa's llvmpipe has no such thing, its Zink has (LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=zink). Without, the
phone's cases see it go Off, and the watch is not tried.

    python3 tools/pc/test_first_start.py [--executable PATH] [--gles] [--jobs N] [--only TEXT]
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import shutil
import sys
import time

from model_oracle import OUTCOMES, PROPERTIES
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


# On a phone, where the samples stay in the tiles. name: (what is there, [(variables, the anti-aliasing saved and its mark, in the
# log, not in it)]).
PICK_4X_AA = ",".join(f"{20 + 3 * at}:key:{key}" for at, key in enumerate(["f10", "right"] + ["down"] * 11 + ["right", "down", "down", "return"]))
PICK_1X = ",".join(f"{20 + 3 * at}:key:{key}" for at, key in enumerate(["f10", "right"] + ["down"] * 7 + ["right", "return"]))
OFF, MINE = "anti-aliasing is turned off", {"reports/x": "", "settings.txt": "internal_scale=2\npgxp=2\nmsaa=4\nnew_install_msaa=1\n"}
PHONE = {
    "phone, new": (NOTHING, [({}, "4 mark 1", "works here", OFF), ({}, "4 mark 1", "", OFF)]),
    "phone, a player already": (PLAYED, [({}, None, "", OFF)]),
    "phone, a player's 1x": ({"settings.txt": "internal_scale=1\n"}, [({}, None, "", OFF)]),
    "phone, killed while 2x is tried": (NOTHING, [({"end": "kill"}, "4 mark 2", "", OFF), ({}, "0", OFF + ": the last run ended in its first pictures", NEVER)]),
    "phone, killed later": (NOTHING, [({"end": "killed late"}, "4 mark 2", "works here", OFF), ({}, "0", OFF + ": the last run ended while it drew with it", NEVER),
                                     ({}, "0", "", OFF)]),
    "phone, closed": (NOTHING, [({"end": "quit"}, "4 mark 1", "", OFF), ({}, "4 mark 1", "works here", OFF)]),
    "phone, restarted": (NOTHING, [({"end": "restart"}, "4 mark 1", "works here", OFF)]),
    "phone, the driver fails its trial": (NOTHING, [({"MEMORIES_GL_SAMPLES_CHECK": "wrong"}, "0", OFF + ": the samples do not stay", "notice \"Anti")]),
    "phone, no complete framebuffer": (NOTHING, [({"MEMORIES_GL_SAMPLES_CHECK": "refuse"}, "0", OFF + ": the samples do not stay", "notice \"Anti")]),
    "phone, no extension": (NOTHING, [({"MEMORIES_GL_TILE_MSAA": "0"}, "0", OFF + ": the samples would not stay", "notice \"Anti"), ({}, "0", "", OFF)]),
    "phone, a player's 4x in renderbuffers": ({"settings.txt": "internal_scale=2\nmsaa=4\n"}, [({"MEMORIES_GL_TILE_MSAA": "0"}, "4", "", OFF)]),
    "phone, 2x refused": (NOTHING, [({"MEMORIES_GL_FAIL_SCALE": "2"}, "0", OFF, TOLD)]),
    "phone, no OpenGL picture": (NOTHING, [({"MEMORIES_GL_PICTURE": "0"}, "0", OFF, TOLD)]),
    "phone, the console look": (NOTHING, [({"MEMORIES_ORIGINAL_LOOK": "1"}, "4 mark 1", "", OFF), ({}, "4 mark 1", "the driver was tried", OFF)]),
    "phone, the look and back": (NOTHING, [({"MEMORIES_REPLAY_HOLD_AT": "10:original_look=1,60:original_look=0"}, "4 mark 1", "the driver was tried", OFF)]),
    "phone, its context lost": (NOTHING, [({"MEMORIES_TEST_GL_RESET": "100"}, "4 mark 1", "device was reset", OFF)]),
    "phone, 2x picked": (NOTHING, [({"MEMORIES_SDL_SCRIPT": PICK_2X}, "4 mark 1", "", OFF)]),
    "phone, 1x picked": (NOTHING, [({"MEMORIES_SDL_SCRIPT": PICK_1X, "end": "killed late"}, "4 mark 1", "", OFF), ({}, "4 mark 1", "", OFF)]),
    "phone, 4x of the same picked": (NOTHING, [({"MEMORIES_SDL_SCRIPT": PICK_4X_AA}, "4", "works here", OFF)]),
    "phone, killed in the background": (NOTHING, [({"MEMORIES_SDL_SCRIPT": "150:away", "end": "killed late"}, "4 mark 1", "", OFF),
                                                 ({}, "4 mark 1", "", OFF)]),
    "phone, killed back in front": (NOTHING, [({"MEMORIES_SDL_SCRIPT": "150:away,170:back", "end": "killed late"}, "4 mark 2", "", OFF)]),
    "phone, a variable": (NOTHING, [({"MEMORIES_MSAA": "0"}, "4 mark 1", "", OFF)]),
}

# The watch. name: (variables, settings besides MINE's, the screen, VBlanks of it, the anti-aliasing saved then, "off", "proved" or "").
FIRED, PROVED, SLOW = "turned off: too slow here", "anti-aliasing stays", "MEMORIES_TEST_SLOW_PICTURE"
LONG = 1800      # VBlanks in which it would have gone off, 27 seconds; it ends sooner once it has
BRIEF = 800      # and in which it would have looked, 9 seconds

WATCH = {
    "a slow map": ({SLOW: "20000"}, "", "map", LONG, "0", "off"),
    "a slow duel": ({SLOW: "20000"}, "", "duel", LONG, "0", "off"),
    "a slow battle": ({SLOW: "45000"}, "", "battle", LONG, "0", "off"),
    "a slow map, in French": ({SLOW: "20000", "MEMORIES_LANGUAGE": "2"}, "", "map", LONG, "0", "off"),
    "a map in time": ({SLOW: "15000"}, "", "map", LONG, "4 mark 1", ""),
    "a battle at its own 30": ({SLOW: "16000"}, "", "battle", LONG, "4 mark 1", ""),
    "a slow CPU": ({SLOW: "25000,cpu"}, "", "map", LONG, "4 mark 1", ""),
    "a control client": ({SLOW: "25000,held"}, "", "map", BRIEF, "4 mark 1", ""),
    "a hitch": ({SLOW: "900000,900-901"}, "", "map", LONG, "4 mark 1", ""),
    "hot for a moment": ({SLOW: "25000,900-1500"}, "", "map", LONG, "4 mark 1", ""),
    "twice the speed": ({SLOW: "25000", "MEMORIES_SPEED": "200"}, "", "map", BRIEF, "4 mark 1", ""),
    "uncapped": ({SLOW: "25000", "MEMORIES_SPEED": "-1"}, "", "map", BRIEF, "4 mark 1", ""),
    "30 frames shown": ({SLOW: "25000", "MEMORIES_FPS": "30"}, "", "map", BRIEF, "4 mark 1", ""),
    "the logos, the movie and the title": ({SLOW: "45000"}, "", "", 3000, "4 mark 1", ""),
    "a recording": ({SLOW: "25000", "record": "1"}, "", "map", BRIEF, "4 mark 1", ""),
    "a replay": ({SLOW: "25000", "play": "1"}, "", "", 1100, "4 mark 1", ""),   # of the map, from the boot
    "the console look": ({SLOW: "25000", "MEMORIES_ORIGINAL_LOOK": "1"}, "", "map", BRIEF, "4 mark 1", ""),
    "a variable": ({SLOW: "25000", "MEMORIES_MSAA": "4"}, "", "map", BRIEF, "4 mark 1", ""),
    "a player's own 4x": ({SLOW: "25000"}, None, "map", BRIEF, "4", ""),
    "the menu open": ({SLOW: "25000", "MEMORIES_SDL_SCRIPT": "600:key:f10,603:key:down"}, "", "map", BRIEF, "4 mark 1", ""),
    "a notice up": ({SLOW: "25000", "MEMORIES_SDL_SCRIPT": "450:key:escape"}, "", "map", BRIEF, "4 mark 1", ""),   # Quit the game?
    "away every 4 seconds": ({SLOW: "25000", "MEMORIES_SDL_SCRIPT": ",".join(f"{at}:away,{at + 5}:back" for at in range(450, 2000, 160))}, "", "map", BRIEF, "4 mark 1", ""),
    "2x picked, on a slow map": ({SLOW: "20000", "MEMORIES_SDL_SCRIPT": PICK_2X}, "", "map", LONG, "0", "off"),
    "2x picked, the proof anew": ({SLOW: "15000", "MEMORIES_SDL_SCRIPT": PICK_2X}, "new_install_msaa_good=898\n", "battle", LONG, "4 mark 1", ""),
    "1x picked": ({SLOW: "25000", "MEMORIES_SDL_SCRIPT": PICK_1X}, "", "map", BRIEF, "4 mark 1", ""),
    "proved in a battle": ({SLOW: "15000"}, "new_install_msaa_good=898\n", "battle", LONG, "4", "proved"),
    "not proved on the map": ({SLOW: "15000"}, "new_install_msaa_good=869\n", "map", LONG, "4 mark 1", ""),
}


def smooth(user):
    path = user / "settings.txt"
    lines = dict(line.split("=", 1) for line in path.read_text().split() if "=" in line) if path.is_file() else {}
    if "msaa" not in lines:
        return None
    mark = lines.get("new_install_msaa")
    return lines["msaa"] + (f" mark {mark}" if mark else "")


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


def folder(name, files):
    out = OUT / name.replace(" ", "-").replace(",", "").replace("'", "")
    shutil.rmtree(out, ignore_errors=True)
    for path, text in files.items():
        (out / "player" / path).parent.mkdir(parents=True, exist_ok=True)
        (out / "player" / path).write_text(text)
    return out, out / "player"


def phone(arguments, name, files, starts):
    out, user = folder(name, files)
    wrong = []
    for at, (env, kept, said, unsaid) in enumerate(starts):
        env = {"MEMORIES_TEST_PHONE": "1", **env}
        end = env.pop("end", "")
        if end == "restart":
            env.update(MEMORIES_DUMP_FRAME=str(LOGO), MEMORIES_DUMP_PATH=str(out / f"start-{at}/logo.ppm"))
        with Game(arguments.executable, out=out / f"start-{at}", env=environment(arguments, user, env), headless=False, timeout=600) as game:
            game.wait_until(lambda g: g.frame >= (EARLY if end in ("quit", "kill", "restart") else LOGO), 3000, what="the logos")
            if end == "restart":
                game.command(f"record_boot {out / 'boot.yfmreplay'}")
                game.process.wait(300)
            if end.startswith("kill"):
                game.process.kill()
                game.process.wait()
        log = (out / f"start-{at}/game.log").read_text(errors="replace")
        if smooth(user) != kept:
            wrong.append(f"start {at}: anti-aliasing {smooth(user)!r} is saved, not {kept!r}")
        if said not in log or unsaid in log:
            wrong.append(f"start {at}: the log lacks {said!r} or has {unsaid!r}")
        # The driver is tried, and what draws with the samples made, while 2x is.
        works = log.find("works here")
        if works >= 0 and (kept or "").startswith("4 mark") and "MEMORIES_MSAA" not in env:
            for what in ("4x anti-aliasing: the driver was tried", "plain programs with depths for anti-aliasing", "for two passes put together made", "models on the GPU: the driver was tried"):
                if not 0 <= log.find(what) < works:
                    wrong.append(f"start {at}: {what!r} is not in the log before 2x works")
    print(f"{name}: {'; '.join(wrong) or 'ok'}", flush=True)
    return not wrong


def watch(arguments, name, env, more, screen, vblanks, kept, does):
    files = dict(MINE)
    files["settings.txt"] = files["settings.txt"].replace("new_install_msaa=1\n", "") if more is None else files["settings.txt"] + more
    out, user = folder("watch " + name, files)
    wrong, env = [], {"MEMORIES_TEST_PHONE": "1", **env}
    if env.pop("record", None):
        env["MEMORIES_RECORD"] = str(out / "it.yfmreplay")
    if env.pop("play", None):
        with Game(arguments.executable, out=out / "recorded", env=environment(arguments, out / "another", {"MEMORIES_RECORD": str(out / "it.rec")}),
                  headless=False, timeout=900) as game:
            game.goto("map")
            game.step(BRIEF)
        env["MEMORIES_PLAY"] = str(out / "it.rec")
    with Game(arguments.executable, out=out / "run", env=environment(arguments, user, env), headless=False, timeout=900) as game:
        if screen == "battle":
            game.goto("debug")
            game.step(30)
            first, second = OUTCOMES["attacker"]
            game.poke("gMain_aAnimatedBattleModels", PROPERTIES.pack(37, first, 0, 0, 0) + PROPERTIES.pack(1, second, 0, 0, 0))
            game.poke("gMain_bReturnMode", bytes([0]))
        elif screen == "duel":
            game.goto("duel", opponent=1, deck=[1, 35, 58, 4, 9, 16, 21, 38, 70, 82] * 4)
            game.duel_ready()
        elif screen:
            game.goto(screen)
        until, run = game.vblank + vblanks, out / "run/game.log"
        while game.vblank < until and not (does and (FIRED if does == "off" else PROVED) in run.read_text(errors="replace")):
            if screen == "battle" and game.u8("gMain_bActiveModeState") & 31 != 1:   # over: the same one again
                game.poke("gMain_bActiveModeState", bytes([1]))
            game.step(60)
        if name == "a replay":   # it ends the game soon
            if game.info()["replay"] != "playing" or game.u8("gMain_bActiveModeState") & 31 != 5:
                wrong.append(f"no replay of the map plays: {game.info()}")
        else:
            game.step(200)   # the notice, and nothing more
    log = (out / "run/game.log").read_text(errors="replace")
    if smooth(user) != kept:
        wrong.append(f"{smooth(user)!r} is saved, not {kept!r}")
    for text, wanted in ((FIRED, does == "off"), (PROVED, does == "proved")):
        if log.count(text) != wanted:
            wrong.append(f"{text!r} is {log.count(text)} times in the log")
    title = "Anticrénelage désactivé" if "French" in name else "Anti-aliasing turned off"
    if log.count(f'notice "{title}"') != (does == "off"):
        wrong.append(f"the notice was shown {log.count(title)} times")
    looked = log.count("anti-aliasing's watch: mode")
    if (looked > 0) != (name in LOOKED):
        wrong.append(f"{looked} windows were looked at")
    frames = [int(n) for n in re.findall(r"watch: mode 1, (\d+) frames", log)]
    if screen == "battle" and not (frames and max(frames) <= 62):   # 30 a second is all the game wants of them
        wrong.append(f"windows of {frames} frames in a battle")
    if name == "a map in time" and int(precise(user, "new_install_msaa_good") or 0) < looked - 1:
        wrong.append("the good windows are not kept for the next run")
    print(f"watch, {name}: {'; '.join(wrong) or 'ok'} ({looked} windows)", flush=True)
    return not wrong


# Where the watch looks at all, whatever it then says.
LOOKED = {name for name, (_, _, screen, _, _, does) in WATCH.items() if does} | {
    "2x picked, the proof anew", "a map in time", "a battle at its own 30", "a slow CPU", "a hitch", "hot for a moment", "not proved on the map"}


def measured(arguments):
    """The wait for the GPU as sdl.c measures it, on this machine's own time: a picture that waits 30 ms more, and one that computes
    30 ms more. By what the log says a late frame waited, whatever this machine makes of the rest."""
    wrong, told = [], []
    for slow, right in (("30000", lambda us: us > 25000), ("30000,cpu", lambda us: us < 10000)):
        out, user = folder("measured " + slow, MINE)
        env = {"MEMORIES_DETERMINISTIC": "0", SLOW: slow}
        with Game(arguments.executable, out=out / "run", env=environment(arguments, user, env), headless=False, timeout=900) as game:
            game.goto("library")
            waits, until = [], time.monotonic() + 120
            while len(waits) < 3 and time.monotonic() < until:
                game.step(60)
                waits = [int(us) for us in re.findall(r"a late one waited (\d+) us", (out / "run/game.log").read_text(errors="replace"))]
        told.append(waits)
        if len(waits) < 3 or not right(sorted(waits)[len(waits) // 2]):
            wrong.append(f"{slow}: late frames waited {waits} us")
    print(f"measured on the host's time: {'; '.join(wrong) or 'ok'} {told}", flush=True)
    return not wrong


def run(arguments, name, files, starts):
    out, user = folder(name, files)
    wrong = []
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
        if smooth(user) not in (None, "0"):   # a phone's alone
            wrong.append(f"start {at}: anti-aliasing {smooth(user)!r} is saved")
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
    parser.add_argument("--only", default="", help="the cases whose name has this text; \"phone\" and \"watch\" begin those of theirs")
    arguments = parser.parse_args()
    # The game's working directory: with a tmp/pc in it (a checkout) it would keep its reports there (crash.c).
    yfm_control.ROOT = OUT / "elsewhere"
    yfm_control.ROOT.mkdir(parents=True, exist_ok=True)
    shutil.rmtree(OUT / "probe", ignore_errors=True)   # a log is added to: the last run's may be of another driver
    with Game(arguments.executable, out=OUT / "probe", env=environment(arguments, OUT / "probe/player", {}), headless=False, timeout=600) as game:
        game.step(5)
    if "OpenGL picture pass on" not in (OUT / "probe/game.log").read_text(errors="replace"):
        print(f"test_first_start: no OpenGL {'ES ' if arguments.gles else ''}3 here for {arguments.executable}: nothing was tried")
        return 2
    log = (OUT / "probe/game.log").read_text(errors="replace")
    tiles = "anti-aliasing, if on, is in the tiles" in log
    cases = [(name, lambda name=name, case=case: run(arguments, name, *case)) for name, case in {**CASES, **(LOST if arguments.gles else {})}.items()]
    if arguments.gles and tiles:
        cases += [(name, lambda name=name, case=case: phone(arguments, name, *case)) for name, case in PHONE.items()]
        cases += [("watch, " + name, lambda name=name, case=case: watch(arguments, name, *case)) for name, case in WATCH.items()]
        cases.append(("measured", lambda: measured(arguments)))
    elif arguments.gles:
        print("test_first_start: no samples in the tiles here: a phone's anti-aliasing is only seen to go Off")
        cases.append(("phone, no tiles", lambda: phone(arguments, "phone, no tiles", NOTHING, [({}, "0", OFF + ": the samples would not stay", "notice \"Anti")])))
    cases = [case for name, case in cases if arguments.only in name]
    with ThreadPoolExecutor(arguments.jobs) as pool:
        good = list(pool.map(lambda case: case(), cases))
    print("test_first_start:", "passed" if good and all(good) else "FAILED")
    return 0 if good and all(good) else 1


if __name__ == "__main__":
    sys.exit(main())
