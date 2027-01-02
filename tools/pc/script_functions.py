#!/usr/bin/env python3
"""src/pc/mods/script_functions.inc: what each of the game's functions takes and gives, for yfm.game (lua_game.c).

  script_functions.py DIR [--check]   DIR: the arm64 build's raw IR (tmp/pc/a64/raw), whose "define" lines have the exact types
  script_functions.py --frames [--check]   script_frames.inc: those of them that draw frames, from the game's C (frames(), below)

A signature is the result, then each argument: v nothing, p a pointer, l a C long, i 32 bits, h/H 16 bits signed/unsigned, b/B 8 bits.
The IR does not say whether a narrow value is signed: the C's own definition does. A function with a type of another kind,
with more than eight arguments, or variadic, is left out: a script is told that it cannot be reached."""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

from build_config import NOT_HOST_UNITS

ROOT = Path(__file__).resolve().parents[2]
OUTPUT = ROOT / "src/pc/mods/script_functions.inc"
FRAMES = ROOT / "src/pc/mods/script_frames.inc"
DEFINE = re.compile(r'^define (?P<head>[^@]*?)(?P<result>void|i\d+|ptr|\S+) @"?(?P<name>[\w.]+)"?\((?P<arguments>.*)\)', re.M)
WIDE = {"void": "v", "ptr": "p", "i32": "i"}
NARROW = {"i16": "hH", "i8": "bB"}
COMMENT = re.compile(r"/\*.*?\*/|//[^\n]*", re.S)
MOST = 8
# The port's own that a script may call beside the game's: what C mods already lean on to read cards, effects and tables, and
# the console's library where it has them (src/pc/sdk): to draw with, and its angles, which floats would not give alike on every
# system.
PORT = {
    "Cards_AiId", "Cards_CardEffects", "Cards_CardEffectsEx", "Cards_CardEffectsReplace", "Cards_EffectId", "Cards_ModelId", "Cards_MonsterEffects", "Cards_MonsterEffectsEx", "Cards_Refreshes", "Cards_Type",
    "Cards_Valid", "DrawSync", "Fields_Active", "GsSortPoly", "LoadImage", "MonsterEffects_AiBattleEdge",
    "MonsterEffects_BattleImmunity", "MonsterEffects_DestroysBoth", "MonsterEffects_HasPiercingDamage", "StoreImage",
    "Tables_TerrainBonus", "Tables_Value", "ratan2", "rcos", "rsin",
}


def definitions() -> dict[str, tuple[str, list[str]]]:
    """The C's result and parameters of each definition, for the signs of narrow ones. Of the units the game is built from
    only: another region's has functions of the same names."""
    found = {}
    for path in sorted([*ROOT.glob("src/game/*.c"), *ROOT.glob("src/overlays/**/*.c")]):
        if path.relative_to(ROOT).as_posix() in NOT_HOST_UNITS:
            continue
        text = COMMENT.sub(" ", path.read_text(encoding="utf-8", errors="replace"))
        for result, name, arguments in re.findall(r"^([A-Za-z_][\w \*]*?[ \*])([A-Za-z_]\w+)\s*\(([^()]*)\)\s*\{", text, re.M):
            found.setdefault(name, (result, [one.strip() for one in arguments.split(",")]))
    return found


def unsigned(text: str) -> bool:
    return bool(re.search(r"\b(u8|u16|unsigned|u_char|u_short)\b", text))


def signatures(raw: Path) -> dict[str, str]:
    known, found, left = definitions(), {}, []
    for path in sorted(raw.glob("*.ll")):
        port = path.name.startswith("src_pc_") and not path.name.startswith("src_pc_game_")
        if not port and not path.name.startswith(("src_game_", "src_overlays_")):
            continue
        for match in DEFINE.finditer(path.read_text(encoding="utf-8", errors="replace")):
            if "internal" in match["head"].split() or match["name"].startswith("__") or port and match["name"] not in PORT:
                continue
            types = [match["result"], *(one.split()[0] for one in match["arguments"].split(",") if one.strip())]
            source = known.get(match["name"], ("", []))
            texts = [source[0], *source[1]]
            code = ""
            for index, one in enumerate(types):
                if one in NARROW:
                    code += NARROW[one][index < len(texts) and unsigned(texts[index])]
                else:
                    # a long of the port's; the game's i64 are small structures passed by value
                    code += "l" if port and one == "i64" else WIDE.get(one, "?")
            if "?" in code or "v" in code[1:] or len(code) > MOST + 1:
                left.append(match["name"])
            elif found.setdefault(match["name"], code) != code:
                left.append(match["name"])   # two units' functions of one name: neither can be meant
    return {name: code for name, code in found.items() if name not in left}


def changed(raw: Path) -> list[str]:
    """What the table says otherwise than this build: a script's call would go wrong. New and lost functions are no matter."""
    table = dict(re.findall(r'^\{"(\w+)", "(\w+)"\},$', OUTPUT.read_text(encoding="utf-8"), re.M))
    return sorted(f"{name}: {table[name]} in the table, {code} in the build" for name, code in signatures(raw).items()
                  if table.get(name, code) != code)


def bodies() -> dict[str, str]:
    """The body of each function of the game's C."""
    found = {}
    for path in sorted([*ROOT.glob("src/game/*.c"), *ROOT.glob("src/overlays/**/*.c")]):
        if path.relative_to(ROOT).as_posix() in NOT_HOST_UNITS:
            continue
        text = re.sub(r'"(?:\\.|[^"\\\n])*"', '""', COMMENT.sub(" ", path.read_text(encoding="utf-8", errors="replace")))
        text = re.sub(r"^[ \t]*#(?:[^\n]*\\\n)*[^\n]*", "", text, flags=re.M)
        for match in re.finditer(r"^[A-Za-z_][\w \t*]*?\b([A-Za-z_]\w+)\s*\([^(){};]*\)\s*\{", text, re.M):
            depth, at = 1, match.end()
            while depth and at < len(text):
                depth += (text[at] == "{") - (text[at] == "}")
                at += 1
            found.setdefault(match[1], text[match.end():at - 1])
    return found


def always(body: str) -> set[str]:
    """What a body calls whatever happens: in no block but do { }, and in no condition's statement."""
    kept, depth = "", 0
    for piece in re.split(r"([{}])", re.sub(r"\bdo\s*\{", ";", body)):
        if piece == "{":
            kept += "" if depth else ";" if kept.rstrip().endswith(";") else "{}"
            depth += 1
        elif piece == "}":
            depth = max(0, depth - 1)
            kept += "" if depth else ";"
        elif not depth:
            kept += piece
    return {name for one in kept.split(";") if not re.search(r"\b(if|else|for|while|switch|case)\b", one)
            for name in re.findall(r"\b([A-Za-z_]\w+)\s*\(", one)}


def frames() -> list[str]:
    """The functions that always draw a frame of the game's (Graphics_BeginFrame) before they return, those that run a screen
    (Main_Run..., Main_Loop) and the wait for a file. Not the hundred others that wait only while something is still being read
    or in one of their cases: a script may call those where it is not so, Model_DrawSlot for one."""
    def reach(calls: dict[str, set[str]]) -> set[str]:
        found = {"Graphics_BeginFrame"}
        while more := {name for name, called in calls.items() if called & found} - found:
            found |= more
        return found

    text = bodies()
    may = reach({name: set(re.findall(r"\b[A-Za-z_]\w+\b", body)) for name, body in text.items()})
    found = reach({name: always(body) for name, body in text.items()})
    found |= {name for name in may if name.startswith("Main_Run")} | {"Main_Loop", "File_WaitForTransfers"}
    return sorted(found & set(re.findall(r'^\{"(\w+)"', OUTPUT.read_text(encoding="utf-8"), re.M)))


def write_frames(check: bool) -> int:
    names = frames()
    if not {"Main_AdvanceFrame", "Main_AdvanceFrames", "Main_RunDuel", "Fade_Wait"} <= set(names) or "Model_DrawSlot" in names:
        sys.exit(f"the game's C was not read as it should be: {names}")
    text = ("/* Written by tools/pc/script_functions.py --frames from the game's C; do not edit. The functions that draw frames of the\n"
            " * game's own: see that file. */\n" + "".join(f'"{name}",\n' for name in names))
    if check:
        if FRAMES.read_text(encoding="utf-8") != text:
            sys.exit(f"{FRAMES.relative_to(ROOT)} is out of date: run tools/pc/script_functions.py --frames")
        return 0
    FRAMES.write_text(text, encoding="utf-8", newline="\n")
    print(f"{len(names)} functions")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("raw", type=Path, nargs="?")
    parser.add_argument("--frames", action="store_true")
    parser.add_argument("--check", action="store_true")
    options = parser.parse_args()
    if options.frames:
        return write_frames(options.check)
    if not options.raw:
        parser.error("the arm64 build's raw IR, or --frames")
    found = signatures(options.raw)
    if len(found) < 1000:
        sys.exit(f"{options.raw}: {len(found)} functions: not the arm64 build's raw IR")
    text = ("/* Written by tools/pc/script_functions.py from the arm64 build's IR; do not edit. The game's functions a script may\n"
            " * reach (yfm.game), sorted by name, each with its result and arguments: see that file. */\n"
            + "".join(f'{{"{name}", "{code}"}},\n' for name, code in sorted(found.items())))
    if options.check:
        wrong = changed(options.raw)
        if wrong:
            sys.exit(f"{OUTPUT.relative_to(ROOT)}: run tools/pc/script_functions.py {options.raw}\n  " + "\n  ".join(wrong))
        return 0
    OUTPUT.write_text(text, encoding="utf-8", newline="\n")
    print(f"{len(found)} functions")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
