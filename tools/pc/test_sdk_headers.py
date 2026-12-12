#!/usr/bin/env python3
"""The released-SDK header compatibility files (tools/pc/sdk_headers.py): what
write_sdk stages into an SDK's include folder from
config/pc/sdk_header_aliases.txt, and that no released header path can be
dropped silently. No compiler starts here.

- every row of the table reads, and each target it names is a header the SDK
  stages (a path under src/, so it exists in this tree);
- a staged header is its guard, one comment and the includes of its targets:
  it compiles to the same as including the targets alone (the table's rows
  are checked for it here by reading, not by clang);
- stage() writes them under a folder and writes nothing twice: a second run
  leaves every file as it was;
- the released SDKs' header paths this build no longer has (the three
  release packages in tmp/pc/mod-compat, and preview.3 in tmp) are each in the
  table, when their packages are unpacked here (check_mod_abi.py unpacks
  them); a path missing from the table fails, so a sync cannot drop one
  silently.

    python tools/pc/test_sdk_headers.py
"""
import os
import pathlib
import sys
import tempfile
import unittest
import zipfile

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))
import sdk_headers  # noqa: E402

SDK_INCLUDE = ROOT / "tmp/pc/game32/sdk/include"
CACHE = ROOT / "tmp/pc/mod-compat"
PREVIEW = ROOT / "tmp/abi64/p3-linux/yfm-redecomp-v0.3.1-preview.3/sdk/include"


def released_headers():
    """{old header path: the release it came from}: the released SDKs'
    include folders that are here (an unpacked release, a package's zip read
    whole, preview.3's folder)."""
    found = {}
    for tag in ("v0.1.2", "v0.2.0", "v0.3.0"):
        folder = CACHE / tag / "windows"
        top = f"yfm-redecomp-{tag}"
        if (folder / "verified" / top / "sdk/include").is_dir():
            root = folder / "verified" / top / "sdk/include"
            for path in root.rglob("*.h"):
                found.setdefault(path.relative_to(root).as_posix(), tag)
        else:
            for package in sorted(folder.glob(f"{top}-windows.zip")) if folder.is_dir() else []:
                with zipfile.ZipFile(package) as archive:
                    for name in archive.namelist():
                        if f"/sdk/include/" in name and name.endswith(".h"):
                            found.setdefault(name.split("/sdk/include/", 1)[1], tag)
    if PREVIEW.is_dir():
        for path in PREVIEW.rglob("*.h"):
            found.setdefault(path.relative_to(PREVIEW).as_posix(), "v0.3.1-preview.3")
    return found


class Table(unittest.TestCase):
    def test_every_row_names_headers_the_sdk_has(self):
        rows = sdk_headers.read()
        self.assertTrue(rows)
        self.assertEqual(len({old for old, _ in rows}), len(rows), "a header is listed twice")
        for old, targets in rows:
            self.assertEqual(len(set(targets)), len(targets), old)
            for target in targets:
                self.assertTrue((ROOT / "src" / target).is_file() or target in {o for o, _ in rows},
                                f"{old}: {target} is not a header of this tree")
    def test_a_compatibility_header_is_a_door(self):
        for old, targets in sdk_headers.read():
            text = sdk_headers.text(old, targets)
            guard = sdk_headers.guard(old)
            self.assertTrue(text.startswith(f"#ifndef {guard}\n#define {guard}\n"))
            self.assertTrue(text.endswith(f"#endif /* {guard} */\n"))
            self.assertEqual([line for line in text.splitlines() if line.startswith("#include")],
                             [f'#include "{target}"' for target in targets])

    def test_stage_writes_them_once(self):
        with tempfile.TemporaryDirectory(prefix="sdk-headers-") as folder:
            include = pathlib.Path(folder)
            sdk_headers.stage(include)
            rows = sdk_headers.read()
            for old, targets in rows:
                self.assertEqual((include / old).read_text(encoding="utf-8"), sdk_headers.text(old, targets))
            stamp = {p: (p.stat().st_mtime_ns, p.read_bytes()) for p in include.rglob("*.h")}
            sdk_headers.stage(include)
            self.assertEqual({p: (p.stat().st_mtime_ns, p.read_bytes()) for p in include.rglob("*.h")}, stamp)

    def test_no_released_header_path_is_dropped(self):
        released = released_headers()
        if not released:
            self.skipTest("no released SDK is unpacked here (tools/pc/check_mod_abi.py unpacks them)")
        listed = {old for old, _ in sdk_headers.read()}
        current = set()
        if SDK_INCLUDE.is_dir():
            current = {p.relative_to(SDK_INCLUDE).as_posix() for p in SDK_INCLUDE.rglob("*.h")}
        missing = sorted(f"{header} ({tag})" for header, tag in released.items()
                         if header not in listed and header not in current)
        self.assertEqual(missing, [], "released SDK headers this build no longer has, not in "
                                      f"{sdk_headers.TABLE}: add each (tools/pc/sdk_headers.py)")


if __name__ == "__main__":
    unittest.main()
