#!/usr/bin/env python3
"""Regression for rejected native-mod callbacks, with one object on both OSes,
and for the mods' overlay drawn again where it changed (mods_overlay_test.c).

--target windows-x64 is the same test in a 64-bit Windows process, with the
x86_64-windows objects the 64-bit Windows game loads (under Wine off
Windows): an i386 object is refused by class with the reason the player sees,
a code mod that has only the 32-bit object is off with its note, and a
data-only mod works. --target linux-x64 is the same on 64-bit Linux, with
the x86_64-linux objects (clang builds both).

--target android-arm64 runs only the function hooks test, built with the NDK
for the arm64 game's layout, on the device adb has (ANDROID_SERIAL picks one):
once patching the text in place, once with MEMORIES_TEST_ANON_TEXT=1, which
makes hooks.c take the anonymous copy an app's SELinux policy may force."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import build_mod
import build_win32_deps
from build_config import LUA_SOURCES

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "tmp/pc/mods-lifecycle"
SOURCES = ["src/pc/compat/fs.c", "tests/pc/mods_lifecycle_test.c", "tests/pc/skins_none.c", "src/pc/platform/loading.c", "src/pc/mods/mods.c", "src/pc/mods/link.c", "src/pc/mods/mod_budget.c", "src/pc/mods/events.c", "src/pc/mods/hooks.c",
           "src/pc/mods/manager.c", "src/pc/mods/overlap.c", "src/pc/mods/mod_libc.c", "src/pc/mods/object_loader.c", "src/pc/guest/branch_thunks.c", "src/pc/mod_packets.c",
           "src/pc/mods/json.c", "src/pc/platform/settings.c", "src/pc/platform/paths.c", "src/pc/mods/model_rows.c",
           "src/pc/guest/sha256.c"] + sorted(LUA_SOURCES)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--target", choices=("linux", "linux-x64", "windows", "windows-x64", "both", "android-arm64"), default="linux")
    args = parser.parse_args()
    os.chdir(ROOT)
    OUT.mkdir(parents=True, exist_ok=True)
    if args.target == "android-arm64":
        android_hooks()
        return
    os.environ["TMPDIR"] = str(OUT)
    for target in ("linux", "windows") if args.target == "both" else (args.target,):
        linux = target in ("linux", "linux-x64")
        mod_target = {"windows-x64": "x86_64-windows", "linux-x64": "x86_64-linux"}.get(target, "i386")
        wide = mod_target != "i386"
        suffix = "" if mod_target == "i386" else f"-{mod_target}"
        fixture = OUT / f"rejected{suffix}.o"
        build_mod.compile_object(["tests/pc/mod_fixtures/rejected.c"], str(fixture), str(OUT / f"obj{suffix}"), (),
                                 mod_target)
        no_api = OUT / f"no_api{suffix}.o"
        build_mod.compile_object(["tests/pc/mod_fixtures/no_api.c"], str(no_api), str(OUT / f"obj-no-api{suffix}"), (),
                                 mod_target)
        overlay = OUT / f"overlay{suffix}.o"
        build_mod.compile_object(["tests/pc/mod_fixtures/overlay.c"], str(overlay), str(OUT / f"obj-overlay{suffix}"), (),
                                 mod_target)
        model_rows = OUT / f"model_rows{suffix}.o"   # a code mod's control-module rows (mod API 29)
        build_mod.compile_object(["tests/pc/mod_fixtures/model_rows.c"], str(model_rows),
                                 str(OUT / f"obj-model-rows{suffix}"), (), mod_target)
        flags = ["-std=gnu11", "-Wall", "-Wextra", "-Isrc"]
        environment = dict(os.environ, TMPDIR=str(OUT))
        if target == "linux":
            program = OUT / "lifecycle"
            # As the game is built (build_game32.py): without 64-bit readdir the
            # scan of the mods folder fails with EOVERFLOW on a file system whose
            # inode numbers need more than 32 bits (a mounted Windows drive in
            # WSL, btrfs, XFS, NFS) and finds no mods at all.
            compile_cmd = ["gcc", "-m32", "-msse2", "-mfpmath=sse", *flags, "-D_FILE_OFFSET_BITS=64", *SOURCES, "-lpng", "-lm",
                           "-o", str(program)]
            launch = [str(program)]
        elif target == "linux-x64":
            program = OUT / "lifecycle64"
            # Below 4 GB, as the 64-bit game is linked (build_game32.py).
            below_4gb = ["-no-pie", "-Wl,-Ttext-segment=0x08000000"]
            compile_cmd = ["clang", *flags, "-fpie", *SOURCES, *below_4gb, "-lpng", "-lm", "-o", str(program)]
            launch = [str(program)]
        else:
            build_win32_deps.use_toolchain()
            # The 64-bit process is built and run as the 64-bit game is (its own
            # object loader test, test_object_loader.py --target windows-x64).
            program = OUT / ("lifecycle64.exe" if wide else "lifecycle.exe")
            # libpng: a mod's pictures (host->load_image), of this process's width (configure
            # moves OUT to tmp/pc/win64-deps for the 64-bit one), so read after it.
            if wide:
                build_win32_deps.configure("x86_64")
            deps = build_win32_deps.OUT
            # Below 4 GB, as the 64-bit game is linked (build_game32.py): a
            # mod's 4-byte guest pointers must reach its code and data.
            below_4gb = ["-Wl,--image-base=0x40000000", "-Wl,--disable-dynamicbase", "-Wl,--disable-high-entropy-va"] \
                if wide else []
            compile_cmd = ["x86_64-w64-mingw32-clang" if wide else "i686-w64-mingw32-clang", *flags,
                           "-I" + os.path.join(deps, "include"), *SOURCES, "-static", *below_4gb,
                           "-L" + os.path.join(deps, "lib"), "-lpng", "-lzs", "-lshell32", "-lole32", "-lws2_32", "-lwinpthread", "-o",
                           str(program)]
            launch = [str(program)]
            if sys.platform != "win32":
                launch = ["wine", str(program)]
                environment.update(WINEPREFIX=str(ROOT / "tmp/pc/wine-prefix"), WINEDLLOVERRIDES="mscoree,mshtml=", WINEDEBUG="-all")
        subprocess.run(compile_cmd, check=True)
        # The 64-bit run gets the i386 object of the same fixture as a 5th
        # argument: a code mod with only the 32-bit object.
        plain = OUT / "rejected.o"
        if wide:
            build_mod.compile_object(["tests/pc/mod_fixtures/rejected.c"], str(plain), str(OUT / "obj"), (), "i386")
        extra = [str(plain)] if wide else []
        subprocess.run([*launch, str(fixture), str(no_api), str(model_rows), *extra], env=environment, check=True,
                       timeout=60)
        print(f"mods lifecycle: {target} passed")
        # The overlay drawn again in part: the same program with the overlay
        # test in place of the lifecycle's.
        overlay_program = program.with_name(program.name.replace("lifecycle", "overlay"))
        overlay_cmd = [str(overlay_program) if part == str(program) else
                       "tests/pc/mods_overlay_test.c" if part == "tests/pc/mods_lifecycle_test.c" else part
                       for part in compile_cmd]
        overlay_cmd.insert(1, "-DMEMORIES_TEST_OVERLAY_CACHE")
        subprocess.run(overlay_cmd, check=True)
        subprocess.run([*launch[:-1], str(overlay_program), str(overlay)], env=environment, check=True, timeout=120)
        print(f"mods overlay: {target} passed")
        # Function hooks, on targets laid out as the game units are.
        hooks_program = str(OUT / program.name.replace("lifecycle", "hooks"))
        hooks_cmd = [compile_cmd[0], *compile_cmd[1:compile_cmd.index(SOURCES[0])], "-O0",
                     "tests/pc/hooks_test.c", "src/pc/mods/hooks.c", "-o", hooks_program]
        if target != "linux":   # -static on Windows, and below 4 GB for the 64-bit ones
            hooks_cmd[-2:-2] = [*([] if linux else ["-static"]), *below_4gb]
        subprocess.run(hooks_cmd, check=True)
        subprocess.run([*launch[:-1], hooks_program], env=environment, check=True, timeout=60)
        if linux:
            state_program = str(program) + "-state"
            state_command = [*compile_cmd[:compile_cmd.index(SOURCES[0])], "-ffunction-sections", "-fdata-sections",
                             "tests/pc/mods_state_test.c", "-Wl,--gc-sections", "-o", state_program]
            subprocess.run(state_command, check=True)
            subprocess.run([state_program, str(OUT / "state-chunks.bin")], env=environment, check=True, timeout=60)
            print(f"mod save-state compatibility: {target} passed")

def android_hooks():
    sys.path.insert(0, str(ROOT / "tools/pc/android"))
    import build_android_deps
    import device_run
    program = OUT / "hooks-arm64"
    subprocess.run([str(Path(build_android_deps.llvm_bin()) / "clang"), "--target=aarch64-linux-android24", "-fPIE", "-pie",
                    "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Isrc", "-O0", "-DMEMORIES_TEST_HOOKS",
                    "tests/pc/hooks_test.c", "src/pc/mods/hooks.c", "src/pc/compat/fs.c", "-o", str(program)], check=True)
    remote = f"{device_run.REMOTE}/hooks-test"
    device_run.call("shell", f"mkdir -p {device_run.REMOTE}")
    device_run.call("push", str(program), remote)
    device_run.call("shell", f"chmod 755 {remote}")
    for anonymous, path in (("0", "patched in place"), ("1", "anonymous copy of the text")):
        result = subprocess.run(device_run.adb() + ["shell", f"MEMORIES_TEST_ANON_TEXT={anonymous} {remote}; echo exit=$?"],
                                capture_output=True, text=True, timeout=60)
        output = result.stdout + result.stderr
        if "exit=0" not in output or "hooks: passed" not in output or path not in output:
            sys.exit(f"hooks: android-arm64 (MEMORIES_TEST_ANON_TEXT={anonymous}) failed:\n{output}")
        print(f"hooks: android-arm64 passed, {path}")


if __name__ == "__main__":
    main()
