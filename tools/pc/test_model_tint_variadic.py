#!/usr/bin/env python3
"""Execute the translated tint-mask builder using native variadic arguments."""

import argparse
import re
from pathlib import Path

from guest_test_ir import read_guest_source, run_translated_fixture, select_functions
from translate_guest_ir import translate

ROOT = Path(__file__).resolve().parents[2]

# model.c's guest pointer tables: the selected functions never read them, and
# their addrspacecast initializers are not something a code generator accepts
# (neither the NDK's nor llvm-mingw's clang lowers them). Their declarations
# stay, as every other unit's do.
UNUSED_TABLES = ("gModel_pBackgroundRecord", "gModel_apfnEffectHandlers")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--sanitize", action="store_true")
    a = p.parse_args()
    out = ROOT / "tmp/model-tint-variadic"
    out.mkdir(parents=True, exist_ok=True)
    # Upstream folds the tint request into model.c (#520).
    raw = read_guest_source(ROOT / "src/game/model.c", out)
    for name in UNUSED_TABLES:
        raw, dropped = re.subn(
            rf"^@{name} = global .*\n", f"@{name} = external global ptr\n", raw, flags=re.M
        )
        assert dropped == 1, name
    ir = translate(
        select_functions(raw, {"Model_QueueTintRequestForParts", "mark_part"}), {}
    )
    (out / "tint.ll").write_text(ir)
    run_translated_fixture(
        [out / "tint.ll"],
        ROOT / "tests/pc/model_tint_variadic_test.c",
        out,
        sanitize=a.sanitize,
    )


if __name__ == "__main__":
    main()
