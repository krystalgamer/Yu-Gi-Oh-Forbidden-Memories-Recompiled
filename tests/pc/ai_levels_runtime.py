#!/usr/bin/env python3
"""A mod's strength for each duelist (mods/ai-hard-mode/README.md, "ai_levels"), played in the built game (needs the player's
disc), with AI Hard Mode never turned on by anyone but the mod:

  levels    one of the disc's by name and one of the mod's own by its id play with their levels, by the log and by how far into
            the deck their choices go; one that is not named keeps the disc's AI
  player    AI Hard Mode off in the settings: nobody plays with it; turned on by the player: the ones without a level too
  tower     two floors, each opponent with its own level
  ways      the mod's own duelist picked on the Free Duel grid, and the campaign's first duel from NEW GAME
  example   the README's worked example as it is written there: nothing wrong is said of it, and its first two play
  spells    a deck of a spell whose effect the mod replaced with damage: played with the option, set without it
  share     a thought that is cut looks as far and chooses the same with half of each frame, and beside another mod's endless work
  types     a deck of a spell that destroys a type: one that the mod added, which is not Dragon

    python3 tests/pc/ai_levels_runtime.py [--executable PATH] [--out DIR] [--only NAME]"""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import re
import shutil
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "tools/pc"), str(ROOT / "tools/pc/examples"), str(ROOT / "tests/pc/tower")]
from yfm_control import EXECUTABLE, Game  # noqa: E402

HARD, MOD = "ai-hard-mode", "ladder"
SIMON, TEANA, JONO, SQUIRE = 1, 2, 3, 40
WINDOWS = {"easy": 7, "hard": 15}
SPARKS = 343   # a burn of the disc's, 50 LP
FILLER = ",".join(["4", "8", "9", "16", "24"])   # monsters to 40 cards, one of them set each turn
MANIFEST = {
    "id": MOD, "name": "Ladder", "min_api": 39,
    "duelists": [{"id": "squire", "copy": "Simon Muran", "name": "The Squire"}],
    "ai_levels": {"Simon Muran": {"level": "easy", "trace": True}, "squire": {"level": "hard", "trace": True}},
}
TOWER = {"name": "The Ladder", "unlock": "always", "floors": [
    {"duelist": "Simon Muran", "checkpoint": True, "life_points": {"opponent": 100}}, {"duelist": "ladder:squire"}]}
SPELLS = {
    "id": MOD, "name": "Ladder", "min_api": 39,
    "cards": [{"replace": "Sparks", "card_effects_mode": "replace", "card_effects": [{"do": "damage", "amount": 700}]}],
    "decks": {"Simon Muran": {"fixed": True, "Sparks": 40}},
    "ai_levels": {"Simon Muran": {"level": "hard", "trace": True}},
}
LINE = re.compile(r"ai-hard-mode: opponent=(\d+) phase=(hand|field) result=(\d+) card=(\d+) .*?nodes=\d+(?: level=(.*))?$", re.M)


THOUGHT = re.compile(r"ai-hard-mode: opponent=\d+ phase=hand result=\d+ card=(\d+) target=(\d+) .*?score=(-?\d+) nodes=(\d+)")
BUSY = {"id": "busy", "name": "Busy", "min_api": 39, "game": "slus_01411", "script": "main.lua"}


def start(executable: Path, out: Path, manifest: dict, settings: dict | None = None, busy: bool = False) -> Game:
    shutil.rmtree(out, ignore_errors=True)
    folder = out / "mods" / MOD
    folder.mkdir(parents=True)
    (folder / "mod.json").write_text(json.dumps(manifest, indent=1), encoding="utf-8")
    shutil.copytree(ROOT / "mods" / HARD, out / "mods" / HARD)
    if busy:
        (out / "mods/busy").mkdir()
        (out / "mods/busy/mod.json").write_text(json.dumps(BUSY), encoding="utf-8")
        (out / "mods/busy/main.lua").write_text("local n = 0\nfunction reset() yfm.work(function() while true do n = n + 1 end end) end\nreset()\n",
                                                encoding="utf-8")
        settings = {"mod.busy": 1, **(settings or {})}
    return Game(executable, out=out, mods_dir=out / "mods", env={"MEMORIES_TRACE": "mods"},
                settings={f"mod.{MOD}": 1, **(settings or {})})


def decisions(game: Game, since: int = 0) -> list[tuple[int, str, int, str]]:
    """Whose, in which phase, the card's place, the level: every decision in the log from byte `since` on."""
    text = game.log_path.read_bytes()[since:].decode("utf-8", "replace")
    return [(int(who), phase, int(card), (level or "").strip()) for who, phase, _, card, level in LINE.findall(text)]


def duel(game: Game, opponent: int, turns: int = 3) -> list[tuple[int, str, int, str]]:
    since = game.log_path.stat().st_size
    game.goto("duel", opponent=opponent, deck=FILLER)
    game.duel_ready()
    for turn in range(turns):
        if game.duel_over():
            break
        game.play_card(turn % 5)
        if not game.duel_over():
            game.end_turn()
    return decisions(game, since)


def wanted(what: str, true: object) -> None:
    print(f"{'ok  ' if true else 'FAIL'} {what}", flush=True)
    if not true:
        raise SystemExit(1)


def levels(executable: Path, out: Path) -> None:
    with start(executable, out, MANIFEST) as game:
        simon, squire, jono = duel(game, SIMON), duel(game, SQUIRE), duel(game, JONO)
        print("   ", simon, squire, jono, sep="\n    ")
        for name, who, level, made in (("Simon Muran", SIMON, "easy", simon), ("the squire", SQUIRE, "hard", squire)):
            wanted(f"{name} plays with '{level}'", len(made) >= 6 and all(d[0] == who and d[3] == level for d in made))
            cards = [d[2] for d in made if d[1] == "hand"]
            wanted(f"{name} goes no further than {WINDOWS[level]} cards ({cards})", cards and max(cards) < 11 + WINDOWS[level])
        wanted("Jono, whom the mod does not name, plays as on the disc", not jono)


def player(executable: Path, out: Path) -> None:
    with start(executable, out / "off", MANIFEST, {f"mod.{HARD}": 0}) as game:
        wanted("AI Hard Mode off by the player: Simon Muran plays as on the disc", not duel(game, SIMON, 2))
    with start(executable, out / "on", MANIFEST, {f"mod.{HARD}": 1, f"mod.{HARD}.trace": 1}) as game:
        simon, jono = duel(game, SIMON, 2), duel(game, JONO, 2)
        wanted("on by the player: Simon Muran keeps his level", simon and all(d[3] == "easy" for d in simon))
        wanted("on by the player: Jono plays with it too, with no level", jono and all(d[0] == JONO and not d[3] for d in jono))
    bare = {**MANIFEST, "ai_levels": {"Simon Muran": "original"}}
    with start(executable, out / "bare", bare, {f"mod.{HARD}": 1, f"mod.{HARD}.trace": 1}) as game:
        squire, simon = duel(game, SQUIRE, 2), duel(game, SIMON, 2)
        wanted("on by the player: the mod's own duelist without a level plays with it",
               squire and all(d[0] == SQUIRE and not d[3] for d in squire))
        wanted("on by the player: 'original' keeps Simon Muran on the disc's AI", not simon)


def tower(executable: Path, out: Path) -> None:
    import tower_e2e
    with start(executable, out, {**MANIFEST, "tower": TOWER}) as game:
        climb = tower_e2e.Tower.__new__(tower_e2e.Tower)   # its helpers over this game
        climb.out, climb.game, climb.read = out, game, 0
        tower_e2e.to_second_menu(game)
        tower_e2e.enter_tower(climb)
        for floor, who, level in ((1, SIMON, "easy"), (2, SQUIRE, "hard")):
            since = game.log_path.stat().st_size
            tower_e2e.to_duel(climb)
            if floor == 1:
                wanted("floor 1 is won", tower_e2e.win_quickly(game))
            else:
                game.duel_ready()
                game.play_card(0)
                game.end_turn()
            made = decisions(game, since)
            wanted(f"floor {floor}: opponent {who} plays with '{level}'", made and all(d[0] == who and d[3] == level for d in made))
            if floor == 1:
                tower_e2e.back_to_tower(climb)


def ways(executable: Path, out: Path) -> None:
    import control_first_duel
    import tower_e2e
    with start(executable, out / "free", MANIFEST) as game:
        grid = tower_e2e.Tower.__new__(tower_e2e.Tower)
        grid.out, grid.game = out, game
        tower_e2e.to_second_menu(game)
        since = game.log_path.stat().st_size
        wanted("the grid's second page begins with the squire", tower_e2e.free_duel_cell(grid, 1) == SQUIRE)
        game.duel_ready()
        game.play_card(0)
        game.end_turn()
        made = decisions(game, since)
        wanted(f"Free Duel: the squire plays with 'hard' ({made})", made and all(d[0] == SQUIRE and d[3] == "hard" for d in made))
    everyone = {**MANIFEST, "ai_levels": {"all": {"level": 60, "trace": True}}}
    with start(executable, out / "campaign", everyone) as game:
        record: dict = {}
        control_first_duel.drive(game, record)
        game.end_turn()
        made = decisions(game)
        wanted(f"the campaign's first opponent, {record['opponent']}, plays with 60 ({made})",
               made and all(d[0] == record["opponent"] and d[3] == "60" for d in made))


def example(executable: Path, out: Path) -> None:
    readme = (ROOT / "mods" / HARD / "README.md").read_text(encoding="utf-8")
    manifest = json.loads(re.search(r"```json\n(\{\n    \"id\": \"ladder\".*?\n\})\n```", readme, re.S)[1])
    with start(executable, out, manifest, {f"mod.{HARD}.trace": 1}) as game:
        squire, simon = duel(game, SQUIRE, 1), duel(game, SIMON, 1)
        said = [line for line in game.log_path.read_text(encoding="utf-8", errors="replace").splitlines()
                if f"mod {MOD}:" in line or f"mod {HARD}:" in line]
        wanted(f"the README's example has nothing wrong in it {said}", not said)
        wanted("its squire plays with 5, its Simon Muran with 20",
               squire and simon and all(d[3] == "5" for d in squire) and all(d[3] == "20" for d in simon))


def spells(executable: Path, out: Path) -> None:
    lost = {}
    for name, setting in (("weighed", 1), ("left set", 0)):
        manifest = json.loads(json.dumps(SPELLS))
        manifest["ai_levels"]["Simon Muran"]["card_effects"] = bool(setting)
        with start(executable, out / str(setting), manifest) as game:
            made = duel(game, SIMON, 2)
            lost[name] = 8000 - game.duel()[0]["lp"]
            print(f"    {name}: {made}, the player lost {lost[name]} LP")
            wanted(f"{name}: the AI decides", made)
    wanted("the replaced spell is played, and only when it is weighed", lost["weighed"] >= 700 and lost["left set"] == 0)


def share(executable: Path, out: Path) -> None:
    manifest = {**MANIFEST, "ai_levels": {"Simon Muran": {"level": "expert", "think_frames": 20, "trace": True}}}
    first = {}
    for name, part, busy in (("whole", 100, False), ("half", 50, False), ("busy", 100, True), ("half and busy", 50, True)):
        with start(executable, out / name.replace(" ", "-"), manifest, {f"mod.{HARD}.think_share": part}, busy) as game:
            duel(game, SIMON, 1)
            first[name] = tuple(map(int, THOUGHT.search(game.log_path.read_text(encoding="utf-8", errors="replace")).groups()))
        print(f"    {name}: card {first[name][0]}, target {first[name][1]}, score {first[name][2]}, {first[name][3]} looked at")
    whole = first.pop("whole")
    for name, made in first.items():
        wanted(f"{name}: the same choice, and no fewer looked at", made[:3] == whole[:3] and made[3] >= whole[3] * 97 // 100)


def types(executable: Path, out: Path) -> None:
    left = {}
    for name in ("Dragon", "Cyberse"):
        manifest = {
            "id": MOD, "name": "Ladder", "min_api": 39, "card_types": {"types": [{"id": 30, "name": "Cyberse"}]},
            "cards": [{"replace": "Sparks", "card_effects_mode": "replace", "card_effects": [{"do": "destroy", "target": "opponent", "type": name}]},
                      *({"replace": int(card), "type": "Cyberse"} for card in FILLER.split(","))],
            "decks": {"Simon Muran": {"fixed": True, "Sparks": 40}},
            "ai_levels": {"Simon Muran": {"level": "expert", "trace": True}},
        }
        with start(executable, out / name, manifest) as game:
            made = duel(game, SIMON, 2)
            player, simon = game.duel()
            left[name] = (sum(card is not None for card in player["monsters"]), sum(card is not None for card in simon["spells"]))
            print(f"    {name}: {made}, the player has {left[name][0]} monsters, Simon Muran {left[name][1]} cards set")
    wanted("a spell against Dragons stays set before a field of Cyberse", left["Dragon"] == (2, 2))
    wanted("one against Cyberse is played", left["Cyberse"][0] == 0 and left["Cyberse"][1] == 0)


CASES = {"levels": levels, "player": player, "tower": tower, "ways": ways, "example": example, "spells": spells, "share": share, "types": types}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--executable", type=Path, default=EXECUTABLE)
    parser.add_argument("--out", type=Path, default=ROOT / "tmp/pc/ai-levels")
    parser.add_argument("--only", choices=CASES)
    arguments = parser.parse_args()
    for name in [arguments.only] if arguments.only else CASES:
        CASES[name](arguments.executable.resolve(), arguments.out.resolve() / name)
    print("AI levels: all as wanted")


if __name__ == "__main__":
    main()
