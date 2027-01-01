#!/usr/bin/env python3
"""Disc-backed check of a mod's monsters of any size (a model's "glb", API 38; src/pc/models/skins.h).

examples/mods/own-monster's dragon, made with as many triangles as asked for, fights in the 3D battle three times over: where it
is shown (Internal 2x), where it is not (the same with Video > 3D models on the GPU off) and at 1x, where its body, the disc's
Blue-eyes, is seen. The game must not know: its video memory is the same in every look. Then every state saved in one of them is
loaded in each, with the same video memory from there on. The log says each time that it is shown, or why not. With the setting switched off and on again in the middle of the fight the body
is what is seen in between, and the dragon after it. And in a duel the dragon has to be what the Library and 3D Monsters' field
show, again with the game's video memory as it is without. A file that this machine cannot read, broken in its head, changes nothing either.
The rest's clip goes by the game's own clock, in the run that a state was saved in and in the one that loads it.

    python3 tools/pc/test_skins.py --binary tmp/pc/game32/memories-pc [--triangles 14000] [--output DIR] [--gles]

Needs the player's disc (MEMORIES_DISC) and an OpenGL driver; no window opens. The pictures stay in the output folder to look at."""
import argparse
import json
import os
import re
import shutil
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "tools/pc"), str(ROOT / "examples/mods/own-monster")]
import make_monster
from test_gpu_models import apart
from model_oracle import OUTCOMES, PROPERTIES
from test_mod_models import SESSION
from yfm_control import Game

WAYS = {"shown": (2, 1), "body": (2, 0), "1x": (1, 1)}   # Internal, and 3D models on the GPU
DRAGON = 0x8000 + 1   # the first model of the mods', as the battle has it (one-based)
LOOKS, EVERY, STATE_EVERY = 300, 6, 60
OFF, ON, SETTLE = 170, 210, 20   # looks: the setting is switched off and on; and until what was between two clips is over
FRAMES = {}
REST = 2.0   # seconds: the dragon's clip (make_monster.py)


def mods_of(folder: Path, binary: Path, triangles: int) -> Path:
    """The shipped mods and one with the dragon, as card 1's model."""
    mods = folder / "mods"
    shutil.copytree(binary.parent / "mods" if (binary.parent / "mods").is_dir() else ROOT / "mods", mods)
    own = mods / "test-skins"
    (own / "models").mkdir(parents=True)
    made = make_monster.write(own / "models/dragon.glb", triangles, 256)
    (own / "mod.json").write_text(json.dumps({
        "id": "test-skins", "name": "Test skins", "version": "1", "author": "test", "min_api": 38,
        "models": [{"name": "dragon", "glb": "models/dragon.glb", "base": 1}], "cards": [{"replace": 1, "model": "dragon"}]}))
    print(f"a dragon of {made} triangles")
    return mods


def game_of(args, mods: Path, name: str, way: str, field: bool = False, asks: str = "") -> Game:
    scale, gpu = WAYS[way]
    settings = {"menu_scale": 1, "touch_controls": 0, "msaa": 0, "internal_scale": scale, "gpu_models": gpu, "pgxp": 2 if scale > 1 else 0,
                "mod.test-skins": 1, "mod.3d-monsters": int(field), "mod.hand-camera": 0, "mod.ai-hard-mode": 0, "mod.yamyi-mods": 0,
                "mod.drop-missing-cards": 0, "mod.reward-pool-selector": 0}
    env = {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "MEMORIES_DUMP_PICTURE": "1", "MEMORIES_TRACE": "frames,mods", "MEMORIES_TRACE_SKINS": "1",
           **({"MEMORIES_GLES": "1"} if args.gles else {}), **({"MEMORIES_REPLAY_HOLD_AT": asks} if asks else {})}
    return Game(args.binary, out=args.output / name, mods_dir=mods, settings=settings, env=env, headless=False, timeout=900)


def drawn(args, name: str) -> int:
    log = (args.output / name / "game.log").read_text(errors="replace")
    reasons = [line for line in log.splitlines() if "is not shown, its body stands in" in line]
    want = {"shown": "", "switched": "Video > 3D models on the GPU is off", "body": "Video > 3D models on the GPU is off", "broken": "its JSON is broken", "1x": "Internal resolution is 1x"}[name.split("-")[1]]
    assert bool(reasons) == bool(want) and all(want in line for line in reasons), f"{name}: {reasons}"
    assert ("dragon.glb is shown" in log) == (name.split("-")[1] in ("shown", "switched")), f"{name}: the log does not say whether it is shown"
    return sum(int(count) for count in re.findall(r"drawn \((\d+) monsters", log))


def fight(args, mods: Path, way: str, name: str = "", asks: str = "") -> tuple[list, list]:
    """The game's video memory (its hash) in each look, and the states saved on the way. FRAMES has each look's frame."""
    seen, states = [], []
    name = name or f"fight-{way}"
    FRAMES[name] = []
    with game_of(args, mods, name, way, asks=asks) as game:
        game.goto("debug")
        game.step(30)
        first, second = OUTCOMES["attacker"]
        game.poke("gMain_aAnimatedBattleModels", PROPERTIES.pack(DRAGON, first, 0, 0, 0) + PROPERTIES.pack(DRAGON, second, 0, 0, 0))
        game.poke("gMain_bReturnMode", bytes([0]))
        game.poke("gMain_bActiveModeState", bytes([1]))
        for look in range(LOOKS):
            game.step(EVERY)
            seen.append(game.hash())
            FRAMES[name].append(game.frame)
            game.shot(f"{look:03d}.png")
            if look % STATE_EVERY == STATE_EVERY - 1:
                states.append(Path(game.save(f"{look}.state")).resolve())
    return seen, states


def switched(args, mods: Path, fights: dict) -> int:
    """The fight once more, the setting off from OFF to ON: how many looks showed the body, and all as the runs without a change."""
    frames = FRAMES["fight-shown"]
    seen, _ = fight(args, mods, "shown", "fight-switched", f"{frames[OFF]}:gpu_models=0,{frames[ON]}:gpu_models=1")
    assert seen == fights["body"][0] and FRAMES["fight-switched"] == frames, "switched in play, the fight is another in the game's memory"
    differs = 0
    for look in range(LOOKS):
        if any(0 <= look - at < SETTLE for at in (OFF, ON)):
            continue
        shown, body, now = (args.output / f"fight-{way}" / f"{look:03d}.png" for way in ("shown", "body", "switched"))
        differs += apart(shown, body)[0] > 2000
        # A few pixels: precise geometry goes by what it has seen (notes/pc-build.md, "Precise geometry").
        assert apart(now, body if OFF <= look < ON else shown)[0] < 40, f"look {look}: the picture is not {'the body' if OFF <= look < ON else 'the monster'}'s"
    return differs


def clocks(args, name: str) -> dict:
    """What the log has of each frame's skins: (the frame, who) to (the clock, the row, how far in its clip)."""
    log = (args.output / name / "game.log").read_text(errors="replace")
    seen = {}
    for who, frame, clock, row, at in re.findall(r"skin (\d+) of \d+: frame (\d+), clock (\d+), row (\d+), at ([\d.]+) s", log):
        seen[int(frame), int(who)] = int(clock), int(row), float(at)
        if row == "1":
            away = (float(at) - int(clock) / 60) % REST
            assert min(away, REST - away) < 0.001, f"{name}: frame {frame}: the rest is at {at} s with the clock at {clock}"
    assert seen, f"{name}: no skin was placed"
    return seen


def loaded(args, mods: Path, way: str, states: list) -> list:
    seen = []
    with game_of(args, mods, f"load-{way}", way) as game:
        game.goto("debug")
        game.step(30)
        for number, state in enumerate(states):
            game.load(state)
            for look in range(4):
                game.step(EVERY)
                seen.append(game.hash())
            game.shot(f"{number:03d}.png")
    return seen


def elsewhere(args, mods: Path, way: str) -> tuple[list, int]:
    """The Library's view of card 1, then a duel with it on 3D Monsters' field."""
    seen = []

    def look(count: int) -> None:
        for _ in range(count):
            game.step(20)
            game.shot(f"{len(seen):03d}.png")
            seen.append(game.hash())

    with game_of(args, mods, f"else-{way}", way, True) as game:
        game.poke("gLibrary_abCardChest", bytes([3] * 722))
        game.goto("library")
        game.step(200)
        game.press("cross", after=160)
        game.press("cross", after=60)
        look(8)
        game.goto("duel", opponent=1, deck=[1] * 40)
        game.duel_ready()
        game.play_card(0, face_up=True)
        game.wait_turn(("field",))
        look(8)
        # And the 3D battle that a duel begins: the card's model, not a model that the test names.
        for _ in range(4):
            theirs = [column for column, card in enumerate(game.field()[1]) if card]
            if theirs:
                break
            game.end_turn()
            game.play_card(0, face_up=True)
        settle = SESSION.settle

        def watch(game, timeout=8000):
            look(40)
            settle(game, timeout)

        SESSION.settle = watch
        SESSION.attack_3d(game, next(column for column, card in enumerate(game.field()[2]) if card == 1), theirs[0], animated=True)
        SESSION.settle = settle
    return seen


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--triangles", type=int, default=14000)
    parser.add_argument("--output", type=Path, default=ROOT / "tmp/skins-test")
    parser.add_argument("--gles", action="store_true")
    args = parser.parse_args()
    args.binary, args.output = args.binary.resolve(), args.output.resolve()
    if "MEMORIES_DISC" not in os.environ:
        parser.error("MEMORIES_DISC names no disc")
    shutil.rmtree(args.output, ignore_errors=True)
    args.output.mkdir(parents=True)
    mods = mods_of(args.output, args.binary, args.triangles)
    with ThreadPoolExecutor(len(WAYS)) as pool:
        fights = dict(zip(WAYS, pool.map(lambda way: fight(args, mods, way), WAYS)))
        states = [state for way in WAYS for state in fights[way][1]]
        loads = dict(zip(WAYS, pool.map(lambda way: loaded(args, mods, way, states), WAYS)))
    others = {way: elsewhere(args, mods, way) for way in WAYS}   # one after the other: SESSION is the three games' alike
    differs = switched(args, mods, fights)
    broken = args.output / "mods-broken"
    shutil.copytree(mods, broken)
    whole = (broken / "test-skins/models/dragon.glb").read_bytes()
    (broken / "test-skins/models/dragon.glb").write_bytes(whole[:40] + b"x" + whole[41:])
    assert fight(args, broken, "shown", "fight-broken")[0] == fights["body"][0], "with a file that cannot be read the fight is another in the game's memory"
    assert not drawn(args, "fight-broken")
    played, again = clocks(args, "fight-shown"), clocks(args, "load-shown")
    clocks(args, "else-shown")
    both = played.keys() & again.keys()
    assert len(both) > 40 and all(played[key] == again[key] for key in both), "after a state its clip is somewhere else"
    assert differs > 50, f"the monster and its body look alike ({differs} looks)"
    assert drawn(args, "fight-switched") > 0
    sizes = {state.stat().st_size for state in states}
    for way in WAYS:
        assert fights[way][0] == fights["body"][0], f"{way}: the fight is another in the game's memory"
        assert loads[way] == loads["body"], f"{way}: a state goes on differently"
        assert others[way] == others["body"], f"{way}: the Library or the duel is another in the game's memory"
        for name in (f"fight-{way}", f"load-{way}", f"else-{way}"):
            count = drawn(args, name)
            assert (count > 0) == (way == "shown"), f"{name}: the dragon was drawn {count} times"
    print(f"skins: {LOOKS} looks at a fight, {len(states)} states loaded in each of {len(WAYS)} ways, a switch in play, a file that cannot be read, the Library, a duel and its 3D battle: the game's video memory is "
          f"the same whether the monster or its body is shown; states of {', '.join(map(str, sorted(sizes)))} bytes; {args.output}")


if __name__ == "__main__":
    main()
