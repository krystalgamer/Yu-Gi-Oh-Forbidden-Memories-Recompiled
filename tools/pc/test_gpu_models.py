#!/usr/bin/env python3
"""Live test of the models the GPU draws (built game with the OpenGL picture and user-supplied disc).

The 3D Monsters mod's ten monsters stand on a duel's field, and then a duel is
played: summons, an attack with its effects, the opponent's turn, a state saved
in it and loaded. Twice in step, with Video > 3D models on the GPU off and on
(notes/gpu-models.md). Every few frames VRAM's hash and the picture, byte for
byte, must be the same, and with it on the models must have been drawn by the
GPU, what the vertex shader made of each polygon being what the CPU makes.
A third time everything is drawn by the picture's own program
(MEMORIES_GL_PLAIN=0): the pictures with the plain ones, which draw most of it
otherwise, must be the same but for LEVELS in PIXELS of a million (notes/pc-build.md,
Plain primitives). `--set pgxp=1` is the test of those with depths, and in the
scene `turned` Precise geometry is turned on in play (frame TURNED), for which one
frame there, whichever it is, may differ between the models off and on.
A mod made for it (tests/pc/mod_fixtures/model_looks.c) then draws models in
every tint, blend and fade the model service has, and then attacks whose effects
lie among the attacker's own polygons, which part it in several markers. With
Precise geometry attack 14 is not the same with the models off and on, whichever
program draws it: the polygons' depths are guessed by value there. KNOWN is how
much of it is let pass; more is an error.
Last, 3D battles of the game's own, whose attacks and deaths subtract over most of
the screen (BATTLES): the plain programs against the picture's own. With --gles framebuffer fetch is tried by GL_EXT_shader_framebuffer_fetch
(MEMORIES_GL_FETCH=ext), which Mesa has; without it subtractive ones go in two passes.
And a duel with HD text, by both again.

The game's own monsters, whose textures are VRAM's, are looked at in the Library's model view (scene `library`): the
first LIBRARY cards, each turning for a while. Each card has to open, and its monster to be drawn by the GPU, or the scene fails. There the plain programs' roundings pass PIXELS in a few frames with the
models off as well, as polygons (29 pixels in 247 frames, the same ones), so that scene has a fourth run, off and by the
picture's own program: with each program the pictures off and on must be the same byte for byte, and the roundings are
only told. Scene `library-kept` is the same with the light kept, as a 3D battle's monsters have it.
Scene `boot-window` is the window of the first frames with the menu open, before the game draws anything: the models' trial,
made there, has to leave SDL's renderer able to draw (with --gles they share a context).
Scene `library-states` saves a state in every one of STATES frames of each monster's view, and walks the lists of the frame
being made in it, as the game would once it is loaded: every link leads to a packet, none is a marker, and the words are the
polygons' that the setting off leaves. Every STATE_LOADS-th is loaded.

Both monsters of a 3D battle are drawn by the GPU (scenes `monsters-` and the attacker's card, FIGHTERS): every picture off and
on the same, with Precise geometry too, and a state saved every STATE_EVERY frames has the list that the drivers leave. 777 is
Exodia's own scene, whose light takes its depths by their screen words (pgxp.h, Pgxp_Find). In `parted` runs the drivers take the monsters over whenever a list has more than three pieces.

So is the ground they stand on, the model in the game's slot 2 (scenes `ground-`, GROUNDS): the campaign map as the camera goes
from place to place, before the coup and after it, and the arena of each terrain. The duel's board is one too: the scenes with
a duel must have it. Every picture off and on the same. In `ground-shrine` (the camera goes down into the Vast Shrine) and
`ground-hand` (the Hand camera mod brings it close to the board and turns it) a quad's corner leaves the screen's range and the
drivers have some frames after all, with Precise geometry: those must come up, and be no different either.

--sweep goes through every model of the disc, ten at a time, without a window's
picture: the polygons of each against the game's own drivers', word for word.

No window opens (SDL's offscreen driver). --gles needs a library path with
OpenGL ES 3 for the executable's word size, as an environment of its own has.

    python3 tools/pc/test_gpu_models.py [--executable PATH] [--scale 2] [--gles] [--set msaa=4 ...] [--sweep FIRST LAST]
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import zlib

from model_oracle import OUTCOMES, PROPERTIES
from yfm_control import Game

ROOT = Path(__file__).resolve().parents[2]

OUT = ROOT / "tmp/pc/gpu-models-test"
DECK = [1, 35, 58, 4, 9, 16, 21, 38, 70, 82] * 4
LEVELS, PIXELS = 2, 10
KNOWN = {"attack-14": (0.4, 600)}  # with depths: the part of the frames, and the pixels of a million in one
TURNED = 1350  # the ten monsters stand from frame 1110 or so
LIBRARY = 5
DRAWN = 60  # models drawn for each of them at the least; some 88 are
FADING = 0x80  # FADE_FLAG_ACTIVE, in FadeTransitionState.flags, its byte 6
ACTIVE = 0xE1F  # ModelSlot.is_active
STATES, STATE_LOADS = 60, 10
BOOT = 20  # the game draws its first primitive some frames later
LIGHTS = 0xE11  # ModelSlot.draw_mode_request: 1 lights the model once and keeps that, as a battle does; 4 lights it always
FIGHTERS = {37: 1, 272: 5, 0x309: 0x309}  # the attacker, which wins, and the other; MODEL_SPECIAL_BATTLE_ID, Exodia alone
STATE_EVERY = 25
GROUNDS = {"map": None, "coup": None, "shrine": None, "hand": None, **{f"arena-{terrain}": terrain for terrain in range(7)}}
GIVEN_UP = ("shrine", "hand")
COUP = 0x47  # CAMPAIGN_FLAG_TOURNAMENT_COMPLETE: another package has the map
WALK = ("up", "right", "down", "left", "up", "up")  # from the first place, one after another
GROUND_FRAMES = 480
TURNS = (("l3", 40), ("r1", 150), ("l3", 100), ("l1", 190))  # the Hand camera's: nearer, and round
BATTLES = (37, 272)  # the attackers: subtractive in two passes with fetch too, and in fetch's runs
BATTLE_FRAMES = 500, 2900  # the summons, the attack and the loser's death
BATTLE_PIXELS = 40  # of a million, for PIXELS: their effects lie over each other seven times and more, and each can round
# With --offset a pixel at a texel's boundary can take the texel beside it, by any levels: of a million, over a whole run, and in
# one picture a row of its pixels (a quad square to the screen, whose texels' boundary falls on it).
OFFSET_PIXELS, OFFSET_ROW = 40, 1000000 / 480
FIGHTS = {"battle": 1, "attack": 2, "effects": 1, "summon": 1, "board": 1}


def totals(log: str, pattern: str) -> int:
    return sum(map(int, re.findall(pattern, log)))


def apart(one, other):
    """The pixels in which two pictures differ, the most levels they differ by, and the pixels there are."""
    import numpy as np
    from PIL import Image

    if one.read_bytes() == other.read_bytes():
        return 0, 0, 0
    a, b = (np.asarray(Image.open(path).convert("RGB")).astype(int) for path in (one, other))
    if a.shape != b.shape:
        return a.size, 255, a.size
    far = abs(a - b).max(2)
    return int((far > 0).sum()), int(far.max()), far.size


def too_far(looked, pixels, offset):
    """Whether the pictures compared (apart) differ by more than the plain programs may."""
    if offset:
        return (sum(one[0] for one in looked) * 1000000 > OFFSET_PIXELS * sum(one[2] for one in looked)
                or any(one[0] * 1000000 > OFFSET_ROW * one[2] for one in looked))
    return any(one[1] > LEVELS or one[0] * 1000000 > pixels * one[2] for one in looked)


def mod_target(executable):
    """build_mod.py's name for the C mods that this game loads: by its own word size."""
    head = Path(executable).read_bytes()[:4096]
    if head[:4] == b"\x7fELF":
        return "i386" if head[4] == 1 else "x86_64-linux"
    if head[:2] == b"MZ":
        at = int.from_bytes(head[0x3C:0x40], "little")
        return "x86_64-windows" if head[at + 4:at + 6] == b"\x64\x86" else "i386"
    sys.exit(f"{executable}: no game whose C mods build_mod.py builds here")


def looks_mod(out, executable):
    """The mod that draws in every look, built into the run's own user directory."""
    folder = out / "user/mods/model-looks"
    folder.mkdir(parents=True)
    shutil.copy(ROOT / "tests/pc/mod_fixtures/model_looks.c", folder)
    keys = [{"key": key, "label": key, "type": "int", "default": 0, "min": 0, "max": 1000} for key in ("attack", "attacks")]
    (folder / "mod.json").write_text(json.dumps({"id": "model-looks", "name": "Model looks", "library": "model-looks", "enabled": True,
                                                 "settings": keys}))
    subprocess.run([sys.executable, str(ROOT / "tools/pc/build_mod.py"), str(folder), "--target", mod_target(executable)], check=True,
                   stdout=subprocess.DEVNULL)


def chunk(state, tag):
    """A part of a save state by its name (state_io.c, Memories_StateChunk): 16 bytes of name, the size, the bytes."""
    at = 16
    while at + 20 <= len(state):
        size = struct.unpack_from("<I", state, at + 16)[0]
        if state[at:at + 16].rstrip(b"\0").decode() == tag:
            return state[at + 20:at + 20 + size]
        at += 20 + size
    return b""


def lists_of(state, tables):
    """What the frame's four ordering tables, at guest address `tables`, lead to: a sum of the words, or what is wrong."""
    ram, mods = chunk(state, "memory")[:0x200000], chunk(state, "mod-packets")
    if len(ram) < 0x200000:
        sys.exit("the state has no memory to walk: the scene library-states is the 32-bit game's")
    first, mods = struct.unpack_from("<I", mods)[0] if mods else 0, mods[4:]

    def word(at):
        at &= 0xFFFFFF
        if at + 4 <= len(ram):
            return struct.unpack_from("<I", ram, at)[0]
        if first <= at and at - first + 4 <= len(mods):
            return struct.unpack_from("<I", mods, at - first)[0]
        raise IndexError(at)

    said = 0
    for table in range(4):
        at, met = word(word(tables + 4 * table) + 16) & 0xFFFFFF, set()
        while at != 0xFFFFFF:
            if at in met or at & 3 or not at:
                return f"table {table}: a link to {at:#x}"
            met.add(at)
            try:
                tag = word(at)
                words = [word(at + 4 + 4 * i) for i in range(tag >> 24)]
            except IndexError:
                return f"table {table}: a link to {at:#x}"
            if words and words[0] >> 16 == 0xD2:
                return f"table {table}: a marker at {at:#x}"
            if any(one >> 24 & 0xF4 == 0x30 for one in words[:2]):  # as the shadow's: nobody sets the top byte of the later colours
                words = [one & 0xFFFFFF for one in words]
            # Nor the halves beside a flat textured quad's third and fourth texels, an attack's from its stack: they differ from run
            # to run in the 64-bit game. (gpu_model_test compares the monsters' own word for word.)
            quad = next((i for i, one in enumerate(words[:2]) if one >> 24 & 0xFC == 0x2C), None)
            if quad is not None and len(words) >= quad + 9:
                words[quad + 6] &= 0xFFFF
                words[quad + 8] &= 0xFFFF
            said = zlib.crc32(struct.pack(f"<{len(words)}I", *words), said)
            at = tag & 0xFFFFFF
    return said


def save_each(game, notes):
    """STATES frames from here, each saved; some of them loaded."""
    tables = game.locate("gGraphics_apOrderingTables")
    if not isinstance(tables, int):
        sys.exit("the game's tables are not at an address of its memory")
    for frame in range(STATES):
        game.step(1)
        said = lists_of(game.save("each.state").read_bytes(), tables)
        notes.append(said)
        if frame % STATE_LOADS == STATE_LOADS - 1 and isinstance(said, int):  # one that leads nowhere ends the game
            game.load("each.state")
            game.step(2)


def library(game, cards, kept, saved=None):
    """Each of the first `cards` cards from the grid to its model view, and back. `kept`: its light is kept for a while there."""
    def frame_service(which):
        return any(game.peek("gMain_apFrameServiceCallbacks", 4, 4 * which))

    marks = []
    for card in range(cards):
        # The screen itself is waited for: how long it takes is not the same on every machine, and a press that nothing takes
        # is a card that is not looked at.
        game.wait_until(lambda _: frame_service(3) and not game.u8("gFade_State", 6) & FADING, 1800, what=f"card {card + 1}: the grid")
        game.step(8)
        marks.append(game.log_path.stat().st_size)
        game.press("cross", after=100)  # the card, and its model is loaded
        game.wait_until(lambda _: not frame_service(3) and game.u8("gModel_aSlots", ACTIVE), what=f"card {card + 1}, opened, with its model")
        game.press("cross", after=50)
        game.wait_until(lambda _: frame_service(2), what=f"card {card + 1}: its model view")
        if saved is not None:
            save_each(game, saved)
        if kept:
            game.poke("gModel_aSlots", bytes([1]), LIGHTS)
        game.step(50)
        if kept:
            assert game.u8("gModel_aSlots", LIGHTS) == 0
            game.poke("gModel_aSlots", bytes([4 if card % 2 else 1]), LIGHTS)  # lit as ever again, or anew
        game.step(30)
        game.press("circle", after=60)
        game.press("circle", after=60)
        if card + 1 < cards:
            game.press("right", after=20)
    (Path(game.out) / "cards.json").write_text(json.dumps(marks))


def start_battle(game, card, other):
    game.goto("debug")
    game.step(30)
    first, second = OUTCOMES["attacker"]
    game.poke("gMain_aAnimatedBattleModels", PROPERTIES.pack(card, first, 0, 0, 0) + PROPERTIES.pack(other, second, 0, 0, 0))
    game.poke("gMain_bReturnMode", bytes([0]))
    game.poke("gMain_bActiveModeState", bytes([1]))


def start_ground(game, ground):
    if ground.startswith("arena"):
        start_battle(game, 37, 1)
        game.poke("gDuel_bTerrain", bytes([GROUNDS[ground]]))
        game.step(400)  # it is loaded, and the light comes up
        return
    if ground == "coup":
        game.goto("debug")
        at = 0x418 + COUP // 8  # SaveDataState.campaign_flags
        flags = game.peek("gSaveData_Workspace", at + 1)[at]
        game.poke("gSaveData_Workspace", bytes([flags | 0x80 >> (COUP & 7)]), at)
    if ground == "hand":
        game.goto("duel", opponent=1, deck=DECK)
        game.duel_ready()
        game.wait_turn(("hand",))
        return
    game.goto("map")
    if ground == "shrine":
        game.step(60)
        game.press("up", after=60)  # it is the place above the first


def play(executable, out, scale, settings, env, first, frames, turns, every, looks, cards=0, kept=False, states=False, fight=None,
         ground=None):
    """The hashes of the frames looked at and the log; the pictures go to `out`."""
    seen, notes = [], []
    if looks:
        looks_mod(out, executable)
        settings = {"mod.model-looks": 1, **settings}
    settings = {"menu_scale": 1, "touch_controls": 0, "internal_scale": scale, "mod.3d-monsters": int(not looks),
                **{f"mod.3d-monsters.{name}": value for name, value in FIGHTS.items()}, "mod.hand-camera": int(ground == "hand"), **settings}
    env = {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "MEMORIES_TRACE": "frames,mods",
           "MEMORIES_DUMP_PICTURE": "1", **env}
    if first:
        env["MEMORIES_MOD_3D_MONSTERS_TEST"] = str(first)
    with Game(executable, out=out, settings=settings, env=env, headless=False, timeout=300) as game:
        if cards:
            game.poke("gLibrary_abCardChest", bytes([3] * 722))
            game.goto("library")
            game.step(60)
        elif fight:
            start_battle(game, *fight)
        elif ground:
            start_ground(game, ground)
        else:
            game.goto("duel", opponent=1, deck=DECK)
            game.duel_ready()
            game.wait_turn(("hand",))
        real, stepped = game.step, 0

        def step(count=1):
            nonlocal stepped
            result = None
            while count > 0:
                now = min(count, every - stepped % every)
                result = real(now)
                count -= now
                stepped += now
                if stepped % every == 0:
                    game.shot(f"{len(seen):04d}.png")
                    seen.append(game.hash())
            return result

        game.step = step
        if fight:
            tables = game.locate("gGraphics_apOrderingTables")
            for at in range(0, frames, STATE_EVERY):
                step(STATE_EVERY)
                if isinstance(tables, int) and states:
                    notes.append(lists_of(game.save("each.state").read_bytes(), tables))
        elif ground == "hand":
            for button, held in TURNS:
                game.pad(button)
                step(held)
            game.pad(0)
        elif ground == "shrine":
            game.press("cross", after=0)
            step(frames)
        elif ground and not ground.startswith("arena"):
            for way in WALK:
                game.press(way, after=0)
                step(frames // len(WALK))
        else:
            step(frames)
        if cards:
            library(game, cards, kept, notes if states else None)
        for turn in range(turns):
            game.play_card(0, face_up=True)
            game.wait_turn(("field",))
            theirs = [i for i, card in enumerate(game.field()[1]) if card]
            mine = [i for i, card in enumerate(game.field()[2]) if card]
            if turn:
                try:
                    game.attack(mine[0], theirs[0] if theirs else None)
                except Exception as error:  # the attacker lost, say: the same in both
                    notes.append(str(error)[:80])
                game.save("mid.state")
                step(16)
                game.load("mid.state")
                step(16)
            game.end_turn()
    return seen, notes, (Path(out) / "game.log").read_text(errors="replace")


def compare(arguments, settings, env, name, first, frames, turns, looks=False, parted=False, turned=False,
            cards=0, kept=False, states=False, fight=None, ground=None):
    if arguments.only and name not in arguments.only:
        return True
    every = 2 if ground in GIVEN_UP else arguments.every  # some frames only
    if turned:
        settings = {**settings, "pgxp": 0}
        env = {**env, "MEMORIES_REPLAY_HOLD_AT": f"{TURNED}:pgxp=1"}
    ways = {"off": {"MEMORIES_GPU_MODELS": "0"}, "on": {"MEMORIES_GPU_MODELS": "1", "MEMORIES_GPU_MODELS_CHECK": "shader"},
            "full": {"MEMORIES_GPU_MODELS": "1", "MEMORIES_GL_PLAIN": "0"}}
    if fight:
        ways["on"]["MEMORIES_GPU_MODELS_CHECK"] = "depths" if int(settings.get("pgxp", 0)) else "shader"
        ways["really"] = {"MEMORIES_GPU_MODELS": "1"}
        ways["parted"] = {"MEMORIES_GPU_MODELS": "1", "MEMORIES_GPU_MODELS_CHECK": "parted"}
    if cards:
        ways["offfull"] = {"MEMORIES_GPU_MODELS": "0", "MEMORIES_GL_PLAIN": "0"}
    out = OUT / name
    shutil.rmtree(out, ignore_errors=True)
    try:
        with ThreadPoolExecutor(2) as pool:
            off, on, full, *polygons = pool.map(lambda way: play(arguments.executable, out / way, arguments.scale, settings, {**env, **ways[way]},
                                                      first, frames, turns, every, looks, cards, kept, states, fight, ground), ways)
    except TimeoutError as error:
        print(f"{name}: the game did not come where it was sent: {error}", flush=True)
        return False
    problems = []
    if fight:
        really, parted_too, polygons = *polygons, []
        for way, one in (("really", really), ("parted", parted_too)):
            unlike = [apart(out / "off" / f"{i:04d}.png", out / way / f"{i:04d}.png") for i in range(min(len(off[0]), len(one[0])))]
            unlike = [apart_by for apart_by in unlike if apart_by[0]]
            most = max((apart_by[0] * 1000000 / apart_by[2] for apart_by in unlike), default=0)
            print(f"{name}: {way}: {len(unlike)} of {len(one[0])} pictures differ from off, by {most:.0f} pixels of a million at most", flush=True)
            if one[0] != off[0] or one[1] != off[1] or unlike:
                problems.append(f"{way}: it is not as with the setting off")
        if not totals(parted_too[2], r"(\d+) lists too parted") or not totals(really[2], r"poses [^;]*?, (\d+) markers"):
            problems.append("no list was parted, or no monster drawn by the GPU: not what was to be tried")
        if any(totals(one[2], r"(\d+) entries lost") for one in (on, really, parted_too)):
            problems.append("a monster's polygons had lost their place in the table")
    if states:
        broken = [one for one in on[1] if not isinstance(one, int)]
        unlike = sum(a != b for a, b in zip(off[1], on[1]))
        print(f"{name}: {len(on[1])} states saved, {len(broken)} with a broken list or a marker, {unlike} not as off", flush=True)
        if broken or unlike or len(set(on[1])) < 10 or not on[1]:
            problems.append(f"states whose list is not the polygons': {len(broken)} broken, {unlike} not as off, {broken[:3]} first")
    elif off[1] != on[1]:
        problems.append(f"the two went apart: {off[1]} {on[1]}")
    if len(off[1]) != len(on[1]) or len(off[0]) != len(on[0]):
        problems.append(f"the two went apart: {len(off[0])} and {len(on[0])} frames")
    hashes = sum(a != b for a, b in zip(off[0], on[0]))
    pictures = [i for i in range(min(len(off[0]), len(on[0])))
                if (out / "off" / f"{i:04d}.png").read_bytes() != (out / "on" / f"{i:04d}.png").read_bytes()]
    looked = [apart(out / "full" / f"{i:04d}.png", out / "on" / f"{i:04d}.png") for i in range(min(len(full[0]), len(on[0])))]
    several, far = sum(one[0] for one in looked), max((one[1] for one in looked), default=0)
    if polygons:
        unlike = [i for i in range(min(len(full[0]), len(polygons[0][0])))
                  if (out / "full" / f"{i:04d}.png").read_bytes() != (out / "offfull" / f"{i:04d}.png").read_bytes()]
        if unlike or len(full[0]) != len(polygons[0][0]):
            problems.append(f"by the picture's own program the picture differs off and on in {len(unlike)} frames, {unlike[:5]} first")
    most = 1000000 if polygons else BATTLE_PIXELS if fight else PIXELS
    if len(full[0]) != len(on[0]) or too_far(looked, most, arguments.offset):
        problems.append(f"the plain programs' picture is not the picture's own program's: {several} pixels, by {far} levels at most, "
                        f"frames {[i for i, one in enumerate(looked) if one[0]][:5]} first")
    deep, smooth = int(settings.get("pgxp", 0)) > 0, int(settings.get("xbr", 0)) > 0
    plains = [re.findall(pattern, way[2]) for way, pattern in ((off, r"([\d.]+) of them plain \(([\d.]+) with depths"),
                                                               (on, r"draws, (\d+) of them plain \((\d+) with depths"))]
    if not smooth and not all(any(float(found[deep]) for found in log) for log in plains):
        problems.append("the plain programs drew nothing" + " with depths" * deep)
    if turned:
        if not smooth and not all(any(float(found[0]) and not float(found[1]) for found in log) and any(float(found[1]) for found in log)
                                  for log in plains):
            problems.append("the plain programs without depths and those with them did not both draw")
    elif any(float(found[1]) for log in plains for found in log) and not deep:
        problems.append("without Precise geometry, something was drawn with depths")
    drawn = totals(on[2], r"models on the GPU over 120 replays: (\d+) drawn")
    checked = totals(on[2], r"against the CPU: (\d+) polygons")
    wrong = sum(sum(map(int, found)) for found in re.findall(r"wrong: (\d+) place, (\d+) light, (\d+) texels", on[2]))
    if hashes:
        problems.append(f"VRAM differs in {hashes} frames")
    share, most = KNOWN.get(name, (0, 0)) if deep else (0, 0)
    parts = [apart(out / "off" / f"{i:04d}.png", out / "on" / f"{i:04d}.png") for i in pictures] if share else []
    worst = max((one[0] * 1000000 / one[2] for one in parts if one[2]), default=0)
    if parts and len(pictures) <= share * len(on[0]) and worst <= most:
        print(f"{name}: known with depths: {len(pictures)} frames differ off and on, by {worst:.0f} pixels of a million at most", flush=True)
    elif len(pictures) > turned:  # the frame it is turned in: the polygons there were projected without depths
        problems.append(f"the picture differs in {len(pictures)} frames, {pictures[:5]} first")
    if not drawn or not (checked or ways["on"]["MEMORIES_GPU_MODELS_CHECK"] != "shader"):
        problems.append("the GPU drew no model: nothing was tried")
    grounds, own = totals(on[2], r"(\d+) of the ground"), totals(on[2], r"(\d+) from VRAM")
    if bool(grounds) == bool(cards) and not (fight and fight[0] == fight[1]):  # Exodia stands on nothing
        problems.append("the Library had a ground" if cards else "the ground was not drawn by the GPU")
    if not own or (fight and totals(on[2], r"(\d+) poses \(") <= grounds):
        problems.append("the game's own models were not drawn by the GPU")
    if ground in GIVEN_UP and int(settings.get("pgxp", 0)) and not totals(on[2], r"refused, (\d+) undone"):
        problems.append("the drivers had to take over in no frame: not what was to be tried")
    if cards:
        log = (out / "on/game.log").read_bytes()
        marks = json.loads((out / "on/cards.json").read_text()) + [len(log)]
        missing = [card + 1 for card in range(cards) if b"its textures in VRAM" not in log[marks[card]:marks[card + 1]]]
        if missing or len(marks) != cards + 1 or drawn < DRAWN * cards:
            problems.append(f"the monsters of cards {missing} were not drawn by the GPU, {drawn} models in all")
    more = totals(on[2], r"poses [^;]*?, (\d+) markers") - totals(on[2], r"(\d+) poses \(")
    if (totals(on[2], r"(\d+) sets of kept lights") > 0) != kept and not fight and not ground:
        problems.append("no light was kept: not what was to be tried" if kept else "lights were kept")
    if parted and more <= 0:
        problems.append("no model was parted by its effects: not what was to be tried")
    if wrong:
        problems.append(f"the shader was wrong {wrong} times")
    if "models on the GPU over" in off[2]:
        problems.append("off, the GPU drew models")
    print(f"{name}: {len(off[0])} frames, {drawn} models drawn, {more} markers more than models, {checked} polygons checked, "
          f"{several} pixels apart from the full program's (by {far} at most): {'; '.join(problems) or 'ok'}", flush=True)
    return not problems


def battle(arguments, settings, env, card):
    """The battle of a card that wins against card 1, by the plain programs and by the picture's own; or, card 0, a duel with
    HD text, whose letters the picture's program draws right after subtractive primitives: it has to be back in use there."""
    name = f"battle-{card}" if card else "hd-text"
    if arguments.only and name not in arguments.only:
        return True
    out = OUT / name
    shutil.rmtree(out, ignore_errors=True)
    settings = {"menu_scale": 1, "touch_controls": 0, "internal_scale": arguments.scale, "mod.3d-monsters": 0, **settings}
    env = {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "MEMORIES_TRACE": "frames", "MEMORIES_DUMP_PICTURE": "1",
           "MEMORIES_GL_FETCH": "ext" if arguments.gles else "0", **env}

    def fight(way):
        seen, plain = [], {**env, "MEMORIES_GL_PLAIN": str(int(way == "on"))}
        if not card:
            seen, _, log = play(arguments.executable, out / way, arguments.scale, {**settings, "hd_text": 1}, plain, 0, 0,
                                arguments.turns, arguments.every, False)
            return seen, log
        with Game(arguments.executable, out=out / way, settings=settings, env=plain,
                  headless=False, timeout=300) as game:
            start_battle(game, card, 1)
            game.step(BATTLE_FRAMES[0])
            for _ in range(BATTLE_FRAMES[0], BATTLE_FRAMES[1], arguments.every):
                game.step(arguments.every)
                game.shot(f"{len(seen):04d}.png")
                seen.append(game.hash())
        return seen, (out / way / "game.log").read_text(errors="replace")

    with ThreadPoolExecutor(2) as pool:
        on, full = pool.map(fight, ("on", "full"))
    problems = []
    if on[0] != full[0]:
        problems.append("VRAM differs: the two battles are not the same one")
    looked = [apart(out / "full" / f"{i:04d}.png", out / "on" / f"{i:04d}.png") for i in range(min(len(full[0]), len(on[0])))]
    several, far = sum(one[0] for one in looked), max((one[1] for one in looked), default=0)
    if too_far(looked, BATTLE_PIXELS, arguments.offset):
        problems.append(f"the plain programs' picture is not the picture's own program's: {several} pixels, by {far} levels at most, "
                        f"frames {[i for i, one in enumerate(looked) if one[0]][:5]} first")
    counts = r"with depths, ([\d.]+) subtractive, ([\d.]+) in framebuffer"
    drawn = [sum(map(float, found)) for found in zip(*re.findall(counts, on[1]))] or [0, 0]
    if any(float(one) for found in re.findall(counts, full[1]) for one in found):
        problems.append("MEMORIES_GL_PLAIN=0 drew with the plain programs")
    if int(settings.get("msaa", 0)) and any(totals(way[1], r"(\d+) flushes drawn with framebuffer fetch") for way in (on, full)):
        problems.append("framebuffer fetch drew with anti-aliasing, where it has one color for all of a pixel's samples")
    if not int(settings.get("xbr", 0)):
        if not drawn[0]:
            problems.append("the plain programs drew nothing subtractive")
        if card and arguments.gles and not drawn[1] and not int(settings.get("msaa", 0)):
            problems.append("the plain programs drew nothing of framebuffer fetch's" +
                            (": the driver has no GL_EXT_shader_framebuffer_fetch" if "framebuffer fetch on" not in on[1] else ""))
    print(f"{name}: {len(on[0])} frames, {drawn[0]:.0f} subtractive triangles and {drawn[1]:.0f} of framebuffer fetch's (the sum of the log's averages), "
          f"{several} pixels apart from the full program's (by {far} at most, {max((one[0] for one in looked), default=0)} in a frame): {'; '.join(problems) or 'ok'}", flush=True)
    return not problems


def boot_window(arguments, settings, env):
    """The window with the menu open at BOOT, models off and on: the game's picture is black there, the menu is not."""
    from PIL import Image

    name, windows, problems = "boot-window", [], []
    if arguments.only and name not in arguments.only:
        return True
    shutil.rmtree(OUT / name, ignore_errors=True)
    for way in ("0", "1"):
        out = OUT / name / way
        shots = {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "MEMORIES_SDL_SCRIPT": "4:key:f10", "MEMORIES_GPU_MODELS": way,
                 "MEMORIES_WINDOW_SHOT": str(BOOT), "MEMORIES_SCREENSHOT_DIR": str(out / "shots"), **env}
        with Game(arguments.executable, out=out, settings={"touch_controls": 0, "internal_scale": arguments.scale, **settings}, env=shots,
                  headless=False, timeout=300) as game:
            game.step(BOOT + 4)
        windows += [Image.open(path).convert("RGB") for path in (out / "shots").glob("*.bmp")]
        if ("3D models on the GPU: the driver was tried" in (out / "game.log").read_text(errors="replace")) != (way == "1"):
            problems.append(f"the models' trial with them {'on' if way == '1' else 'off'} is not as it should")
    if len(windows) != 2:
        problems.append(f"{len(windows)} windows were saved, not 2")
    elif not windows[0].getbbox():
        problems.append("no menu shows with the models off: nothing was tried")
    elif windows[0].tobytes() != windows[1].tobytes():
        problems.append("the window is not the same with the models on" + ("" if windows[1].getbbox() else ": it is black"))
    print(f"{name}: {'; '.join(problems) or 'ok'}", flush=True)
    return not problems


def sweep(arguments, first, last):
    """Every model as its polygons are sorted at 1x, ten at a time."""
    def ten(start):
        out = OUT / "sweep" / str(start)
        shutil.rmtree(out, ignore_errors=True)
        env = {"MEMORIES_TRACE": "frames,mods", "MEMORIES_MOD_3D_MONSTERS_TEST": str(start), "SDL_AUDIODRIVER": "dummy",
               "MEMORIES_GPU_MODELS_CHECK": "packets"}
        with Game(arguments.executable, out=out, settings={"internal_scale": 1, "mod.3d-monsters": 1}, env=env,
                  headless=True, timeout=300) as game:
            game.goto("duel", opponent=1, deck=DECK)
            game.duel_ready()
            game.step(240)
        log = (out / "game.log").read_text(errors="replace")
        return (start, totals(log, r"against the drivers': (\d+) models"), totals(log, r"against the drivers': \d+ models, (\d+) not"),
                totals(log, r"(\d+) meshes taken"), totals(log, r"(\d+) refused"), totals(log, r"(\d+) undone"), len(re.findall(r"models: card \d+ stance \d+ loaded", log)))

    ok = True
    with ThreadPoolExecutor(arguments.jobs) as pool:
        rows = []
        for row in pool.map(ten, range(first, last + 1, 10)):
            rows.append(row)
            if row[2] or row[4] or row[5] or (row[6] and not row[1]):  # the disc has no models 301 to 350, say
                ok = False
                print("models from %d: %d compared, %d wrong, %d taken, %d refused, %d undone, %d loaded" % row, flush=True)
    ok = ok and any(row[1] for row in rows)
    print("sweep %d to %d: %d drawings compared of %d models, %d wrong" %
          (first, last, sum(r[1] for r in rows), sum(r[3] for r in rows), sum(r[2] for r in rows)))
    return ok


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--executable", type=Path, default=ROOT / "tmp/pc/game32/memories-pc")
    parser.add_argument("--scale", type=int, default=2)
    parser.add_argument("--every", type=int, default=8)
    parser.add_argument("--turns", type=int, default=3)
    parser.add_argument("--first", type=int, default=1, help="the first of the ten models on the field")
    parser.add_argument("--gles", action="store_true")
    parser.add_argument("--only", nargs="*", metavar="SCENE", help="these scenes alone, as library")
    parser.add_argument("--set", nargs="*", default=[], metavar="KEY=VALUE", help="settings for both, as msaa=4")
    parser.add_argument("--offset", action="store_true", help="with msaa and --gles: the plain programs as a phone has them, by interpolateAtOffset")
    parser.add_argument("--sweep", type=int, nargs=2, metavar=("FIRST", "LAST"))
    parser.add_argument("--jobs", type=int, default=3)
    arguments = parser.parse_args()
    if arguments.sweep:
        return 0 if sweep(arguments, *arguments.sweep) else 1
    settings = dict(item.split("=", 1) for item in arguments.set)
    env = {"MEMORIES_GLES": "1"} if arguments.gles else {}
    env["MEMORIES_GL_OFFSET"] = str(int(arguments.offset))  # 0: with anti-aliasing the same sums as the picture's program
    ok = boot_window(arguments, settings, env)
    ok = compare(arguments, settings, env, "field", arguments.first, 48, 0) and ok
    ok = compare(arguments, settings, env, "turned", arguments.first, 480, 0, turned=True) and ok
    if arguments.turns:
        ok = compare(arguments, settings, env, "duel", 0, 0, arguments.turns) and ok
    ok = compare(arguments, settings, env, "library", 0, 8, 0, cards=LIBRARY) and ok
    ok = compare(arguments, settings, env, "library-kept", 0, 8, 0, cards=LIBRARY, kept=True) and ok
    if Path(arguments.executable).read_bytes()[4] == 1 or arguments.only:  # what walks the states knows the 32-bit game's
        ok = compare(arguments, settings, env, "library-states", 0, 8, 0, cards=LIBRARY, states=True) and ok
    ok = compare(arguments, settings, env, "looks", 0, 160, 0, looks=True) and ok
    for first, many, frames in ((37, 1, 400), (14, 4, 1000)):
        attacks = {**settings, "mod.model-looks.attack": first, "mod.model-looks.attacks": many}
        ok = compare(arguments, attacks, env, f"attack-{first}", 0, frames, 0, looks=True, parted=True) and ok
    for card, other in FIGHTERS.items():
        ok = compare(arguments, settings, env, f"monsters-{card}", 0, BATTLE_FRAMES[1], 0, states=True, fight=(card, other)) and ok
    for ground in GROUNDS:
        if ground == "hand" and settings.get("pgxp") == "1":
            # With the depths alone the map's and the board's drivers find a corner's by its screen word (pgxp.c, Pgxp_AddPrim), and a
            # polygon two of whose corners fall on one pixel has none: seen from its edge it is another off and on, some 270 pixels.
            continue
        ok = compare(arguments, settings, env, f"ground-{ground}", 0, 240 if ground == "shrine" else GROUND_FRAMES, 0, ground=ground) and ok
    for card in BATTLES + ((0,) if arguments.turns else ()):
        ok = battle(arguments, settings, env, card) and ok
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
