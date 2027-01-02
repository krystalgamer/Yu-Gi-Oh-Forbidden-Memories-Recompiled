"""The mods of this replay: one that gives Simon Muran a level ("ai_levels"), and AI Hard Mode as it ships, which nobody turned
on. tools/pc/replay.py calls make() before the game starts, when playing and when recording (`record --mods`)."""
import json
import shutil
from pathlib import Path


def make(folder: Path, root: Path) -> list[str]:
    shutil.rmtree(folder / "levels", ignore_errors=True)
    shutil.rmtree(folder / "ai-hard-mode", ignore_errors=True)
    (folder / "levels").mkdir(parents=True)
    (folder / "levels/mod.json").write_text(json.dumps({"id": "levels", "name": "Levels", "ai_levels": {"Simon Muran": "hard"}}),
                                            encoding="utf-8")
    shutil.copytree(root / "mods/ai-hard-mode", folder / "ai-hard-mode")
    return ["levels"]   # the other goes on by itself
