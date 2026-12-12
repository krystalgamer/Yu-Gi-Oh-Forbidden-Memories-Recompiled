"""config/pc/released_exports.txt: the names released SDKs lent code mods.

Upstream's decomp renamed or folded symbols that a released SDK gave a mod
(#520). The file lists each released name once:

  NAME = TARGET   the name is now TARGET (an alias: a mod that names NAME
                  must reach what TARGET is)
  NAME @ ADDRESS  a guest variable pinned at its retail address (no object
                  of the build holds it under any name)

Every build that lends mods reads it through here: build_game32.py (the
i386 and x64 games), build_arm64.py (the translated Android and macOS game)
and check_mod_abi.py (a released name is held to its target's declaration).
"""
import os

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
PATH = "config/pc/released_exports.txt"


def read(path=None):
    """({released name: the symbol it stands for}, {pinned name: address}).

    The pinned addresses come back as ints, parsed from the file's hex."""
    aliases, pinned = {}, {}
    with open(path or os.path.join(ROOT, PATH), encoding="utf-8") as handle:
        for number, line in enumerate(handle, 1):
            words = line.split()
            if not words or words[0].startswith("#"):
                continue
            if len(words) >= 3 and words[1] == "=":
                aliases[words[0]] = words[2]
            elif len(words) >= 3 and words[1] == "@":
                pinned[words[0]] = int(words[2], 16)
            else:
                raise SystemExit(f"{path or PATH}:{number}: expected NAME = TARGET or NAME @ ADDRESS: {line.strip()}")
    return aliases, pinned
