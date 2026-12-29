#!/usr/bin/env python3
"""A save state loaded with 3D Monsters and Hand Camera on goes on as the game that saved it (notes/replays.md, "Jumping in
a replay", D5): CTest's. Skipped (77) without the game (YFM_EXECUTABLE, else tmp/pc/game32/memories-pc[.exe]), its mods
or the disc (MEMORIES_DISC).

Three stretches of a duel are played on the virtual clock and VRAM is hashed at every VBlank: monsters at rest, one put
down, and a fight on the field from before it starts to after it ends. Then each is played again up to a point, saved
there, and the state loaded: every VBlank from there must hash as it did. Before, each model read again after a load took
a VBlank, and nothing after it matched; and the monsters began their rest again.

Not asked of a load that lands inside the fight: the mod drops a fight on a load, and it begins again. There the camera
has to go in from where the duel has it, as near as it did, and come back to it.

One more stretch is an attack with the monsters standing on its cards, from in the middle of which it has to go on, too.
Beside the two runs a script that loads a model again in its reset(), which takes no time of the game either, and draws
another twice a frame."""

from __future__ import annotations

import json
import os
from pathlib import Path
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/pc"))
import yfm_control  # noqa: E402

BUILD = ROOT / "tmp/pc/game32"
EXECUTABLE = Path(os.environ.get("YFM_EXECUTABLE") or BUILD / ("memories-pc.exe" if sys.platform == "win32" else "memories-pc"))
SETTINGS = {"mod.3d-monsters": 1, "mod.3d-monsters.attack": 2, "mod.3d-monsters.effects": 1,
            "mod.3d-monsters.summon": 1, "mod.hand-camera": 1, "mod.probe": 1}
# A script beside: what it loads in reset() is no VBlank, and the angles that no positive number has are no crash. A model that
# it draws twice a frame goes on from where the second drawing left its parts.
PROBE = """yfm.state = {}
function frame()
    if not yfm.model.field() then return end
    yfm.state.model = yfm.state.model or yfm.model.load(9)
    yfm.state.twice = yfm.state.twice or yfm.model.load(35)
    for x = -190, 190, 380 do yfm.model.draw(yfm.state.twice, {stand = true, x = x, y = 0, z = 0, scale = 1000}) end
end
function reset()
    if not yfm.state.model then return end
    yfm.model.free(yfm.state.model)
    yfm.state.model = assert(yfm.model.load(9))
    local least = -(1 << 31)
    assert(yfm.game.call("ratan2", 0, least) == 2048 and yfm.game.call("ratan2", least, 0) == -1024)
    yfm.log("probe: loaded again")
end
"""
DECK = "53,137,69,182,217,89,188,219,243,228,5-34"


def hashes(game: yfm_control.Game, end: int) -> dict[int, int]:
    out = {}
    while game.vblank < end:
        game.step(1)
        out[game.vblank] = game.hash()
    return out


def stretch(game: yfm_control.Game, name: str, state: Path, press, length: int, points: tuple[int, ...]) -> None:
    game.load(state)
    press()
    start = game.vblank
    played = hashes(game, start + length)
    for point in points:
        game.load(state)
        press()
        game.step(point)
        saved = state.with_name(f"{name}-{point}.state")
        game.save(saved)
        game.load(saved)
        after = hashes(game, start + length)
        both = sorted(played.keys() & after.keys())
        wrong = [at - start for at in both if played[at] != after[at]]
        assert len(both) > length - point - 10, f"{name} at {point}: only {len(both)} VBlanks to compare"
        assert not wrong, f"{name}: loaded at {point}, {len(wrong)} of {len(both)} VBlanks differ, the first at {wrong[0]}"
        print(f"mod_jumps_test: {name}: loaded at {point}, {len(both)} VBlanks as played", flush=True)


def in_the_fight(game: yfm_control.Game, state: Path, point: int, length: int) -> None:
    """The fight of `state` loaded in its middle, where the camera is the fight's."""
    def distances(count: int) -> list[int]:
        """How far the camera is, while the battle waits for the fight: the duel's own goes nearer after it."""
        out = []
        for _ in range(count):
            game.step(1)
            if game.phase() == 9 and game.u8("gDuel_bSceneSubStep") == 2:
                out.append(int.from_bytes(game.peek("gViewState_Current", 2), "little", signed=True))
        return out

    def view() -> bytes:
        return game.peek("gViewState_Current", 4) + game.peek("gViewState_Current", 12, 0x1C)
    game.load(state)
    game.press("cross", hold=4, after=4)
    before = distances(point)
    middle = state.with_name("in-the-fight.state")
    game.save(middle)
    moved, played = view(), before + distances(length)
    home = view()
    assert before and moved != home, f"at {point} the camera is not in the fight"
    assert min(played) < max(played), "the fight's camera did not move"
    game.load(middle)
    after = distances(length + point)
    assert after and min(after) == min(played), f"loaded in a fight: the camera went in to {min(after, default=None)}, as played to {min(played)}"
    assert view() == home, "loaded in a fight: the camera did not come back to where the duel had it"
    print(f"mod_jumps_test: loaded in the middle of a fight: in to {min(after)} and back, as played", flush=True)


def set_up(game: yfm_control.Game, work: Path) -> None:
    """The three states in `work`: monsters standing, a card about to be put down, and an attack about to be made."""
    game.goto("duel", opponent=1, deck=DECK)
    game.duel_ready()
    for _ in range(2):
        game.play_card(0, face_up=True)
        game.end_turn()
    game.wait_turn(("hand",))
    game.step(30)
    game.save(work / "rest.state")
    game._hand_to(0)
    game.press("cross", hold=4, after=30)
    game.press("right", hold=4, after=12)
    game.press("cross", hold=4, after=60)
    game.save(work / "summon.state")
    for _ in range(3):
        game.press("cross", hold=4, after=60)
    game.step(300)
    field = game.field()
    game._cursor_to(yfm_control.FIELD_CURSOR, next(i for i, card in enumerate(field[2]) if card), "field")
    game.press("cross", hold=4, after=40)
    targets = [i for i, card in enumerate(field[1]) if card]
    if targets:
        game._cursor_to(yfm_control.TARGET_CURSOR, targets[0], "target")
    game.step(20)
    game.save(work / "fight.state")


def probe_mod(user: Path) -> None:
    """The probe in the player's mods folder."""
    (user / "mods/probe").mkdir(parents=True)
    (user / "mods/probe/mod.json").write_text(json.dumps({"id": "probe", "script": "main.lua", "script_game": True}))
    (user / "mods/probe/main.lua").write_text(PROBE)


def main() -> int:
    if not EXECUTABLE.is_file() or not os.environ.get("MEMORIES_DISC") or not (EXECUTABLE.parent / "mods/3d-monsters").is_dir():
        print("mod_jumps_test: skipped: needs the game, its mods and MEMORIES_DISC")
        return 77
    with tempfile.TemporaryDirectory(prefix="memories-mod-jumps-") as folder:
        work = Path(folder)
        probe_mod(work / "game/user")
        with yfm_control.Game(EXECUTABLE, out=work / "game", settings=SETTINGS,
                              env={"SDL_AUDIODRIVER": "dummy", "MEMORIES_TRACE": "mods"}) as game:
            set_up(game, work)

            stretch(game, "monsters at rest", work / "rest.state", lambda: None, 120, (31, 74))

            def put_down() -> None:
                for _ in range(2):
                    game.press("cross", hold=4, after=60)
            stretch(game, "a monster put down", work / "summon.state", put_down, 200, (20, 60, 100, 140))
            stretch(game, "a fight on the field", work / "fight.state", lambda: game.press("cross", hold=4, after=4), 400,
                    (20, 340))
            in_the_fight(game, work / "fight.state", 150, 700)
            log = game.log_path.read_text(errors="replace")
            assert "blow lands" in log, "no fight was played: nothing was tested"
            assert "probe: loaded again" in log and "script error" not in log, "a script did not run"
        settings = {**SETTINGS, "mod.3d-monsters.attack": 0, "mod.3d-monsters.battle": 1}
        probe_mod(work / "cards/user")
        with yfm_control.Game(EXECUTABLE, out=work / "cards", settings=settings,
                              env={"SDL_AUDIODRIVER": "dummy", "MEMORIES_TRACE": "mods"}) as game:
            set_up(game, work)
            stretch(game, "monsters on the attack cards", work / "fight.state",
                    lambda: game.press("cross", hold=4, after=4), 400, (60, 100, 140, 340))
            log = game.log_path.read_text(errors="replace")
            assert "on its battle card" in log and "script error" not in log, "no monster stood on a card"
    print("mod_jumps_test: passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
