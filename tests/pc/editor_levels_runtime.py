#!/usr/bin/env python3
"""The in-game editor's "AI strength", in the game (needs the player's disc): in a duel against Simon Muran, whom no mod gives a
level, the editor is opened as a player does, his AI set to Hard on the Decks screen and saved. AI Hard Mode, which nobody turned
on, is on from then and plays his next turn with it, with no restart; the mod.json has the entry and the rest of what it had.

The clicks are a script of the window's (MEMORIES_SDL_SCRIPT), read once as the game starts and keyed by its first event's frame:
so the duel is played twice, once to learn the frame.

    python3 tests/pc/editor_levels_runtime.py [--executable PATH] [--out DIR]"""
import argparse
import json
from pathlib import Path
import re
import shutil
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/pc"))
from yfm_control import EXECUTABLE, Game  # noqa: E402

MOD = {"id": "ladder", "name": "Ladder", "version": "1.0", "decks": {"Simon Muran": {"Kuriboh": 60}}}
SETTINGS = {"menu_scale": 1, "touch_controls": 0, "scale": 2, "mod.ladder": 1, "mod.3d-monsters": 0, "mod.hand-camera": 0}
# What is clicked, in a window of scale 2 at menu scale 1, and how long after the one before (the game stands still).
CLICKS = [("Game", 200, 13), ("Editor...", 228, 95), ("Ladder", 100, 110), ("Decks", 159, 58), ("Simon Muran", 60, 90),
          ("AI strength...", 574, 90), ("Hard", 300, 298), ("Save", 350, 22), ("Back", 579, 22), ("Close", 579, 22)]
LINE = re.compile(r"ai-hard-mode: opponent=(\d+) phase=(\w+) .* level=(\w+)")


def play(executable: Path, out: Path, frame: int, clicks: list) -> tuple[int, str]:
    """The duel to the player's first turn, the clicks there, a turn after them: the frame of that turn, and the log."""
    shutil.rmtree(out, ignore_errors=True)
    folder = out / "user/mods/ladder"
    folder.mkdir(parents=True)
    (folder / "mod.json").write_text(json.dumps(MOD, indent=4), encoding="utf-8")
    env = {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "MEMORIES_TRACE": "mods", "MEMORIES_SCREENSHOT_DIR": str(out),
           "MEMORIES_MOD_AI_HARD_MODE_TRACE": "1"}
    if frame:
        script = [f"{frame}:click:{clicks[0][1]}:{clicks[0][2]}"]
        for name, *at in clicks[1:]:
            script += [f"+500:{at[0]}" if isinstance(at[0], str) else f"+500:click:{at[0]}:{at[1]}", "+300:shot"]
        env["MEMORIES_SDL_SCRIPT"] = ",".join(script)
    with Game(executable, out=out, settings=SETTINGS, env=env, headless=False) as game:
        game.goto("duel", opponent=1, deck="4,8,9,16,24")
        game.duel_ready()
        game.wait_turn(("hand",))
        now = game.frame
        if frame:
            game.step(max(frame - now, 0) + 900)   # the editor is up in there, 500 ms on at any speed, and the game still until it is left
        game.play_card(0)
        game.end_turn()
        return now, game.log_path.read_text(encoding="utf-8", errors="replace")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--executable", type=Path, default=EXECUTABLE)
    parser.add_argument("--out", type=Path, default=ROOT / "tmp/pc/editor-levels")
    arguments = parser.parse_args()
    executable, out = arguments.executable.resolve(), arguments.out.resolve()
    frame, log = play(executable, out / "learn", 0, [])
    assert not LINE.search(log), "nobody gave him a level, and AI Hard Mode plays"
    _, log = play(executable, out / "play", frame + 20, CLICKS)
    written = json.loads((out / "play/user/mods/ladder/mod.json").read_text(encoding="utf-8"))
    assert written == {**MOD, "ai_levels": {"Simon Muran": "hard"}}, written
    made = LINE.findall(log)
    assert made and all(who == "1" and level == "hard" for who, _, level in made), made
    stored = (out / "play/settings.txt").read_text(encoding="utf-8")
    assert "mod.ai-hard-mode=" not in stored, "it was stored as the player's choice"
    print(f"editor levels: set in the duel, and the next turn has it ({len(made)} decisions)")


if __name__ == "__main__":
    main()
