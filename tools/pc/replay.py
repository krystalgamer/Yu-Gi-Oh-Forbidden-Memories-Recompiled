#!/usr/bin/env python3
"""Replays: a run of the game kept as a file, played again and checked
(notes/agent-control.md, step 4).

A replay is a folder (tests/pc/replays/<name>/, text that diffs) or the same
files in a zip (.yfmreplay, to pass around):

    replay.json    {"format": 1, "kind": "recorded" | "scripted", "header": {...},
                    "start": {"kind": "boot"} | {"kind": "state", "file": "start.state"},
                    "recording": "recording.txt", "script": "scenario.py"}
    recording.txt  recorded: MEMORIES_RECORD's lines (src/pc/debug/recorder.h): the
                   pad bits per VBlank, a frame hash at every safe point (H), save
                   states (S), the host actions a player's recording holds (A: the
                   deck slots, P: a game setting changed; both done again by the
                   play, which writes them again, and neither part of the check)
                   and the end (E)
    scenario.py    scripted: run(game, out) on tools/pc/yfm_control.py; its
                   assertions are the verdict, so it survives timing changes
    progress/      a player's replay (Game > Record replay, notes/replays.md): the
                   saves as they were when it began, put in the play's user folder
    mod-data/<id>/ a player's replay: what a code mod kept in its own folder (the ini a mod
                   reads), as it was when the recording began, put in the play's user folder
                   too; `F mod-data:` of the recording says which mods have one, and which were
                   left out (too big, the mod's choice, changed since it read it)
    mods.py        optional: make(folder, root) writes the data mods the run had
                   into folder and returns their ids (made from the repository and
                   the player's disc at play time, as a texture pack's images
                   are the game's); the game gets them as MEMORIES_MODS_DIR
    *.state        a start state and state checkpoints (never in tests/pc/replays:
                   a state holds the game's RAM, which is the disc's data)

The header holds the build id, the OS, the settings and the mods the run had
(the game's own facts, the recording's F lines) and the language.

    replay.py record OUT --session FILE.py   run FILE.py's run(game, out) on the
                                             client, recording; a recorded replay
    replay.py record OUT --recording REC     package a MEMORIES_RECORD file
    replay.py record OUT --scripted FILE.py  a scripted replay of FILE.py
    replay.py play FILE [--check] [--update] play it; --check reports the first
                                             VBlank whose frame differs (and, with
                                             state checkpoints, the first RAM range)
    replay.py run [DIR]                      every replay in tests/pc/replays with
                                             --check, like smoke.py: a local gate
                                             (CI has no disc)

play and run take --env KEY=VALUE for the game (the play's own MEMORIES_*
variables replace the caller's, which a game here never sees).
"""
from __future__ import annotations

import argparse
import importlib.util
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import urllib.parse
import time
import unittest
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from smoke import launcher  # noqa: E402
import yfm_control  # noqa: E402


def report(message: str, *, file=None) -> None:
    """Keep diagnostics usable with Unicode paths on legacy Windows consoles."""
    stream = sys.stdout if file is None else file
    encoding = getattr(stream, "encoding", None) or "utf-8"
    print(message.encode(encoding, errors="backslashreplace").decode(encoding), file=stream)


ROOT = Path(__file__).resolve().parents[2]
REPLAYS = ROOT / "tests/pc/replays"
OUTPUT = ROOT / "tmp/pc/replays"
GUEST_RAM, RAM_SIZE, SCRATCHPAD = 0x80000000, 0x200000, 0x1F800000


# The container: a folder or a zip of the same files.

class Replay:
    def __init__(self, path: Path):
        self.path = Path(path)
        self.folder = self.path if self.path.is_dir() else Path(tempfile.mkdtemp(prefix="replay-"))
        if not self.path.is_dir():
            with zipfile.ZipFile(self.path) as archive:
                archive.extractall(self.folder)
        self.meta = json.loads((self.folder / "replay.json").read_text(encoding="utf-8"), object_pairs_hook=first_wins)
        if self.meta.get("format") != 1 or self.meta.get("kind") not in ("recorded", "scripted"):
            raise SystemExit(f"{path}: not a replay this tool reads")

    @property
    def name(self) -> str:
        return self.path.stem if self.path.suffix == ".yfmreplay" else self.path.name

    def file(self, name: str) -> Path:
        return self.folder / name


def write_replay(out: Path, meta: dict, files: dict[str, Path | str]) -> None:
    """`files`: name in the replay -> a path to copy, or text."""
    public = out.resolve().is_relative_to(REPLAYS.resolve())
    states = [name for name in files if name.endswith(".state")]
    if public and states:
        raise SystemExit(f"{out}: a replay in tests/pc/replays carries no save state (it holds the game's RAM); "
                         "record from boot, or keep it outside the repository")
    # Read first: a source may sit in the folder about to be replaced.
    files = {name: source.read_bytes() if isinstance(source, Path) else source.encode()
             for name, source in files.items()}
    out_dir = out if out.suffix != ".yfmreplay" else Path(tempfile.mkdtemp(prefix="replay-"))
    out_dir.mkdir(parents=True, exist_ok=True)
    for stale in [*out_dir.glob("*.state"), out_dir / "recording.txt", out_dir / "scenario.py"]:
        stale.unlink(missing_ok=True)   # what else is there (a session.py) stays
    (out_dir / "replay.json").write_text(json.dumps(meta, indent=1) + "\n", encoding="utf-8")
    for name, data in files.items():
        (out_dir / name).write_bytes(data)
    if out.suffix == ".yfmreplay":
        out.parent.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as archive:
            for item in sorted(out_dir.iterdir()):
                archive.write(item, item.name)
        shutil.rmtree(out_dir, ignore_errors=True)
    report(f"replay: wrote {out}")


# Recordings (recorder.h's lines).

def parse(path: Path) -> dict:
    result = {"I": [], "H": {}, "S": {}, "F": {}, "A": [], "P": [], "E": None, "start": "boot", "build": None}
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        kind, _, rest = line.partition(" ")
        if kind == "I":
            result["I"].append(line)
        elif kind == "H":
            index, frame, value = rest.split()
            result["H"][(int(index), int(frame))] = value
        elif kind == "S":
            index, frame, state = rest.split(" ", 2)
            result["S"][int(index)] = (int(frame), state)
        elif kind in ("A", "P"):
            result[kind].append(line)   # the host actions: kept, never compared (the frames they change are)
        elif kind == "F":
            key, _, value = rest.partition(": ")
            result["F"][key] = value
        elif kind == "E":
            result["E"] = tuple(int(x) for x in rest.split())
        elif kind == "start":
            result["start"] = rest
        elif kind == "build":
            result["build"] = rest
    return result


def first_wins(pairs) -> dict:
    """The game takes the first of a repeated key (a stranger's file may repeat an id), not the last, which dict() and json.loads keep."""
    found: dict = {}
    for key, value in pairs:
        found.setdefault(key, value)
    return found


def header_from(recording: dict, extra_settings: dict | None = None) -> dict:
    settings = dict(item.split("=", 1) for item in recording["F"].get("settings", "").split() if "=" in item)
    settings.update({key: str(value) for key, value in (extra_settings or {}).items()})
    mods = recording["F"].get("mods", "none")
    header = {"build": recording["build"], "clock": recording["F"].get("clock", "virtual"),
              "os": recording["F"].get("os", sys.platform), "recorded_on": sys.platform,
              "commit": recording["F"].get("build", ""), "settings": settings,
              "mods": [] if mods == "none" else mods.split(), "language": settings.get("language", "0")}
    # The game's own mod lines (recorder.c, write_mod_facts), as replay.json carries them: optional, none in a
    # recording from before them. mod_set: id -> "hash/kind/version" (the version %XX-escaped).
    for key, field in (("mod-set", "mod_set"), ("mod-settings", "mod_settings"), ("data-signatures", "data_signatures"),
                       ("mod-data", "mod_data")):
        if key in recording["F"]:
            value = recording["F"][key]
            header[field] = {} if value == "none" else first_wins(item.split("=", 1) for item in value.split() if "=" in item)
    if "mod-signature" in recording["F"]:
        header["mod_signature"] = recording["F"]["mod-signature"]
    return header


def thin(lines: list[str], every: int) -> list[str]:
    """Keep every `every`-th H line (by order); I, S, F and the rest stay."""
    kept, count = [], 0
    for line in lines:
        if line.startswith("H "):
            count += 1
            if (count - 1) % every:
                continue
        kept.append(line)
    return kept


def make_mods(script: Path, folder: Path) -> list[str]:
    """Run a replay's mods.py: its mods in `folder`, and their ids. Its
    make(folder, root) gets the repository's root, as the replay may be a
    .yfmreplay unpacked elsewhere. A missing script, or one that fails,
    stops with a message (ModsError)."""
    if not script.is_file():
        raise ModsError(f"{script}: no such mods.py")
    try:
        spec = importlib.util.spec_from_file_location("replay_mods", script)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return list(module.make(folder, ROOT))
    except Exception as failure:
        raise ModsError(f"{script} could not make its mods: {type(failure).__name__}: {failure}") from failure


class ModsError(Exception):
    pass


def package_recording(out: Path, recording_path: Path, start_state: Path | None, hash_every: int,
                      settings: dict | None, notes: str = "", mods_script: Path | None = None) -> None:
    recording = parse(recording_path)
    if recording["E"] is None:
        raise SystemExit(f"{recording_path}: no E line (the game did not end cleanly); quit it, don't kill it")
    if recording["F"].get("clock") == "real":
        report(f"replay: WARNING: {recording_path} ran on the real-time clock: it will not play back the same "
              "(record with MEMORIES_DETERMINISTIC=1; notes/agent-control.md, step 3)", file=sys.stderr)
    lines = thin(recording_path.read_text(encoding="utf-8").splitlines(), max(hash_every, 1))
    files: dict[str, Path | str] = {}
    states = []
    for index, (frame, state) in sorted(recording["S"].items()):
        name = f"checkpoint-{index}.state"
        files[name] = Path(state)
        states.append({"index": index, "frame": frame, "file": name})
    lines = [line if not line.startswith("S ") else
             f"S {line.split()[1]} {line.split()[2]} checkpoint-{line.split()[1]}.state" for line in lines]
    files["recording.txt"] = "\n".join(lines) + "\n"
    start = {"kind": "boot"}
    if start_state:
        files["start.state"] = start_state
        start = {"kind": "state", "file": "start.state"}
    every = sorted(states[i + 1]["index"] - states[i]["index"] for i in range(len(states) - 1))
    meta = {"format": 1, "kind": "recorded", "header": header_from(recording, settings), "start": start,
            "recording": "recording.txt", "states_every": every[0] if every else 0, "notes": notes}
    if mods_script:
        meta["mods"] = "mods.py"
        files["mods.py"] = mods_script
    write_replay(out, meta, files)


# Running the game.

def environment(settings_file: Path, user: Path, extra: dict[str, str]) -> dict[str, str]:
    env = {key: value for key, value in os.environ.items() if not key.startswith("MEMORIES_")}
    if os.environ.get("MEMORIES_DISC"):
        env["MEMORIES_DISC"] = os.environ["MEMORIES_DISC"]
    env.update(MEMORIES_HEADLESS="1", MEMORIES_DETERMINISTIC="1", MEMORIES_NO_AUDIO="1", MEMORIES_NO_GAMEPAD="1",
               MEMORIES_NO_UPDATE_CHECK="1", MEMORIES_WATCHDOG="0", MEMORIES_SHOW_HUD="0",
               MEMORIES_SETTINGS=str(settings_file), MEMORIES_USER_DIR=str(user))
    env.update(extra)
    return env


def settings_text(header: dict, executable: Path, mods: Path | None = None) -> str:
    """The recorded settings, and each mod beside the executable (and in the
    replay's own mods folder) on or off as the recording had it."""
    settings = dict(header.get("settings", {}))
    # What the game applied of the mods' own settings (their order and options, as the recording had them): the
    # player's replay reads them from its own file (the in-game player), a play of recording.txt from here.
    settings.update(header.get("mod_settings", {}))
    manifests = sorted((executable.parent / "mods").glob("*/mod.json"))
    if mods:
        manifests += sorted(mods.glob("*/mod.json"))
    for manifest in manifests:
        settings[f"mod.{manifest.parent.name}"] = "1" if manifest.parent.name in header.get("mods", []) else "0"
    return "".join(f"{key}={value}\n" for key, value in settings.items())


# What the game takes of a code mod's own folder (replay_file.h): the same names and caps, so that replay.py's play has what the
# game's would.
DATA_FILE_MAX, DATA_BYTES, DATA_FILES, DATA_FILES_ALL, DATA_NAME_MAX = 16 << 20, 16 << 20, 64, 256, 100
DATA_DEVICES = {"con", "prn", "aux", "nul", "conin$", "conout$", "clock$"}


def plain_name(name: str) -> bool:
    """replay_file.c's plain_name: a name every file system takes that reaches nothing but itself (a leading dot is a name)."""
    raw = name.encode("utf-8", "surrogatepass")
    if not raw or len(raw) > DATA_NAME_MAX or name[-1] in ". ":
        return False
    if any(ord(c) < 0x20 or ord(c) == 0x7F or c in '/\\:<>"|?*' for c in name):
        return False
    base = ascii_lower(name.split(".", 1)[0].rstrip(" "))
    if base in DATA_DEVICES:
        return False
    if len(base) == 4 and base[:3] in ("com", "lpt") and base[3] in "0123456789¹²³":
        return False
    return True


def plain_id(mod_id: str) -> bool:
    return 0 < len(mod_id) < 64 and all(c.isascii() and (c.isalnum() or c in "_-") for c in mod_id)


def ascii_lower(name: str) -> str:
    """A name's letters as replay_file.c compares them: A-Z folded, nothing else (str.lower folds every alphabet)."""
    return "".join(chr(ord(c) + 32) if "A" <= c <= "Z" else c for c in name)


def copy_mod_data(replay: "Replay", user: Path) -> None:
    """The mods' own folders of a player's replay into the play's user folder: only the ids the recording's `F mod-data:` marks
    `copied` and its mod set names, only the plain files right in `mod-data/<id>/` (never a link or a name replay_file.c would
    not take), within the caps of a file, of a mod and of the replay."""
    header = replay.meta["header"]
    # The mod set the file names: its `F mod-set` when it has one (even an empty one), else the ids of `F mods` (as the game).
    in_set = set(header.get("mod_set") or {}) if "mod_set" in header else set(header.get("mods") or [])
    root = replay.file("mod-data")
    if not root.is_dir():
        return
    total_bytes, total_files = 0, 0
    for mod_id, detail in (header.get("mod_data") or {}).items():
        if not plain_id(mod_id) or mod_id not in in_set or detail.partition("/")[0] != "copied":
            continue
        source = root / mod_id
        if source.is_symlink() or not source.is_dir():
            continue
        files, taken = [], set()
        for p in sorted(source.iterdir(), key=lambda q: q.name):
            # Another spelling of a name already taken (a file system that does not tell "A" from "a" would make one file of two)
            # is left out, as the game leaves it out.
            if p.is_file() and not p.is_symlink() and plain_name(p.name) and ascii_lower(p.name) not in taken:
                files.append(p)
                taken.add(ascii_lower(p.name))
        sizes = [p.stat().st_size for p in files]
        if len(files) > DATA_FILES or any(s > DATA_FILE_MAX for s in sizes) or total_bytes + sum(sizes) > DATA_BYTES \
                or total_files + len(files) > DATA_FILES_ALL:
            report(f"replay: mod-data of {mod_id} is over the caps: not put in the play")
            continue
        target = user / "mod-data" / mod_id
        target.mkdir(parents=True, exist_ok=True)
        for path in files:
            shutil.copyfile(path, target / path.name)
        total_bytes += sum(sizes)
        total_files += len(files)


DATA_LEFT_OUT = {"big": "too big", "optout": "the mod keeps it out of replays", "changed": "changed after the mod read it",
                 "failed": "it could not be copied"}


def mod_set_warnings(header: dict, executable: Path, mods: Path | None = None) -> list[str]:
    """How the mods installed here differ from the ones the recording was made with (its `mod_set`, which a
    file from before the game wrote it lacks): a mod that counts and is not here, or is another version. The
    verdict stays the frames', as for the build; a look-only mod (kind `look`: metadata and sounds only, the game's
    `Mods_LookOnly`; a texture pack or named images are kind `data`) is not told. A mod's own data (mod-data/<id>/)
    is in the replay when the recording says so (`mod_data`: copied, or left out and why): a play puts it where
    the game reads it, and one that was left out is told here, as the game's play tells it."""
    recorded = header.get("mod_set") or {}
    installed = {}
    for manifest in sorted((executable.parent / "mods").glob("*/mod.json")) + (sorted(mods.glob("*/mod.json")) if mods else []):
        try:
            installed[manifest.parent.name] = json.loads(manifest.read_text(encoding="utf-8")).get("version", "")
        except (OSError, ValueError, AttributeError):
            installed[manifest.parent.name] = None
    warnings = []
    for mod_id, detail in recorded.items():
        _, _, rest = detail.partition("/")
        kind, _, version = rest.partition("/")
        version = urllib.parse.unquote(version.partition("/")[0])   # then, for a code mod, "<target>:<code fingerprint>"
        if kind == "look":
            continue
        if mod_id not in installed:
            warnings.append(f"recorded with mod {mod_id} {version}, which is not installed here")
        elif installed[mod_id] is not None and str(installed[mod_id]) != version:
            warnings.append(f"mod {mod_id}: recorded {version}, installed {installed[mod_id]}")
    for mod_id, detail in (header.get("mod_data") or {}).items():
        status, _, rest = detail.partition("/")
        if status != "copied" and mod_id in installed:
            warnings.append(f"mod {mod_id}: its data was left out of the recording ({DATA_LEFT_OUT.get(status, status)})")
        elif status == "copied" and mod_id in installed:
            left_out = rest.split("/")[3] if len(rest.split("/")) > 3 else "0"
            if left_out.isdigit() and int(left_out) > 0:
                warnings.append(f"mod {mod_id}: {left_out} things in its folder were left out of the recording")
    return warnings


def play_recorded(replay: Replay, executable: Path, out: Path, timeout: float,
                  more_env: dict[str, str] | None = None) -> Path | None:
    out.mkdir(parents=True, exist_ok=True)
    (out / "user").mkdir(exist_ok=True)
    if replay.meta.get("progress") and replay.file(replay.meta["progress"]).is_dir():
        # A player's replay (Game > Record replay): the saves as they were when it began.
        shutil.copytree(replay.file(replay.meta["progress"]), out / "user", dirs_exist_ok=True)
    # What the code mods had in their own folders (the game's play puts them under replays/.playing).
    copy_mod_data(replay, out / "user")
    settings = out / "settings.txt"
    mods = None
    if replay.meta.get("mods"):
        mods = out / "mods"
        try:
            make_mods(replay.file(replay.meta["mods"]), mods)
        except ModsError as failure:
            report(f"replay: {replay.name}: FAILED: {failure}")
            return None
    for warning in mod_set_warnings(replay.meta["header"], executable, mods):
        report(f"replay: {replay.name}: {warning}")
    settings.write_text(settings_text(replay.meta["header"], executable, mods), encoding="utf-8")
    actual = out / "actual.txt"
    extra = {"MEMORIES_PLAY": str(replay.file(replay.meta["recording"])), "MEMORIES_RECORD": str(actual)}
    if mods:
        extra["MEMORIES_MODS_DIR"] = str(mods)
    if replay.meta["start"]["kind"] == "state":
        extra["MEMORIES_LOAD_STATE"] = str(replay.file(replay.meta["start"]["file"]))
    if replay.meta.get("states_every"):
        extra["MEMORIES_RECORD_STATES"] = str(replay.meta["states_every"])
    extra.update(more_env or {})
    command, wine = launcher(executable)
    started = time.monotonic()
    with (out / "game.log").open("wb") as log:
        try:
            code = subprocess.run(command, cwd=ROOT, env={**environment(settings, out / "user", extra), **wine},
                                  stdout=log, stderr=subprocess.STDOUT, timeout=timeout).returncode
        except subprocess.TimeoutExpired:
            code = "timeout"
    report(f"replay: {replay.name}: played in {time.monotonic() - started:.0f} s (exit {code})")
    if code != 0:
        report(f"replay: {replay.name}: FAILED: game exit {code}; see {out / 'game.log'}")
        return None
    if not actual.is_file():
        report(f"replay: {replay.name}: FAILED: the game wrote no recording; see {out / 'game.log'}")
        return None
    return actual


def memory(path: Path) -> bytes:
    data = path.read_bytes()
    at = 16
    while at + 20 <= len(data):
        tag = data[at:at + 16].split(b"\0")[0]
        size, = struct.unpack_from("<I", data, at + 16)
        if tag == b"memory":
            return data[at + 20:at + 20 + size]
        at += 20 + size
    raise SystemExit(f"{path}: no memory chunk")


def first_ram_difference(expected: Path, actual: Path) -> str | None:
    """The first differing range of guest RAM and the scratchpad, none of it
    masked; None when they agree."""
    a, b = memory(expected), memory(actual)
    for at in range(0, min(len(a), len(b)), 4096):
        if a[at:at + 4096] != b[at:at + 4096]:
            start = next(i for i in range(at, at + 4096) if a[i] != b[i])
            end = start
            while end < len(a) and (a[end] != b[end] or a[end + 1:end + 16] != b[end + 1:end + 16]):
                end += 1
            base = GUEST_RAM if start < RAM_SIZE else SCRATCHPAD - RAM_SIZE
            count = sum(1 for i in range(len(a)) if a[i] != b[i])
            return f"0x{base + start:08X}..0x{base + end:08X} ({count} bytes differ in all)"
    return None


def completed(expected: dict, actual: dict, name: str) -> bool:
    """Require a clean, complete run even when hashes are thinned or updated."""
    if expected["E"] is None or actual["E"] is None:
        which = "expected recording" if expected["E"] is None else "playback"
        report(f"replay: {name}: FAILED: {which} has no end marker")
        return False
    if any(got < wanted for got, wanted in zip(actual["E"], expected["E"])):
        report(f"replay: {name}: ended at VBlank {actual['E'][0]} (frame {actual['E'][1]}), the recording "
              f"at {expected['E'][0]} ({expected['E'][1]})")
        return False
    return True


def check(replay: Replay, actual_path: Path) -> bool:
    expected = parse(replay.file(replay.meta["recording"]))
    actual = parse(actual_path)
    if not completed(expected, actual, replay.name):
        return False
    ok = True
    # A game closed while it waited for a VBlank presents its last frame
    # without one (the wait ends on the quit): the frames at the recording's
    # last VBlank are looked up by frame alone, as the play reaches them a
    # VBlank later.
    by_frame = {frame: value for (_, frame), value in actual["H"].items()}
    last = expected["E"][0] if expected["E"] else None
    for (index, frame), value in sorted(expected["H"].items()):
        got = actual["H"].get((index, frame)) or (by_frame.get(frame) if index == last else None)
        if got != value:
            report(f"replay: {replay.name}: FIRST DIFFERENCE at VBlank {index} (frame {frame} when recorded): "
                  f"expected {value}, got {got or 'no such frame (the run ended or took another path)'}")
            ok = False
            break
    else:
        report(f"replay: {replay.name}: {len(expected['H'])} frames as recorded")
    for index, (frame, name) in sorted(expected["S"].items()):
        mine = actual["S"].get(index)
        if not mine:
            report(f"replay: {replay.name}: no state taken at VBlank {index} in the play")
            ok = False
            continue
        difference = first_ram_difference(replay.file(Path(name).name), Path(mine[1]))
        if difference:
            report(f"replay: {replay.name}: RAM at the state checkpoint of VBlank {index} differs first at "
                  f"{difference}")
            ok = False
            break
    return ok


def play_scripted(replay: Replay, executable: Path, out: Path, more_env: dict[str, str] | None = None) -> bool:
    spec = importlib.util.spec_from_file_location("scenario", replay.file(replay.meta["script"]))
    scenario = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(scenario)
    out.mkdir(parents=True, exist_ok=True)
    yfm_control.EXTRA_ENV = dict(more_env or {})   # the scenario's games get --env too
    try:
        scenario.run(executable, out)
    except unittest.SkipTest as reason:   # what it needs is not here (a reference build): said, not failed
        report(f"replay: {replay.name}: skipped: {reason}")
        return True
    except AssertionError as failure:
        report(f"replay: {replay.name}: FAILED: {failure}")
        return False
    except Exception as failure:   # the scenario could not run on this build
        report(f"replay: {replay.name}: FAILED to run: {type(failure).__name__}: {failure}")
        return False
    finally:
        yfm_control.EXTRA_ENV = {}
    report(f"replay: {replay.name}: passed")
    return True


def play(path: Path, executable: Path, do_check: bool, update: bool, timeout: float,
         more_env: dict[str, str] | None = None, keep: bool = False) -> bool:
    """Play a replay in a folder of its own under tmp/pc/replays, removed when
    it passes and kept when it fails, for a look."""
    out: list[Path] = []
    passed = False
    try:
        passed = play_in(path, executable, do_check, update, timeout, out, more_env)
    finally:
        if out and passed and not keep:
            shutil.rmtree(out[0], ignore_errors=True)
        elif out:
            report(f"replay: kept {out[0]}")
    return passed


def play_in(path: Path, executable: Path, do_check: bool, update: bool, timeout: float, folder: list,
            more_env: dict[str, str] | None = None) -> bool:
    replay = Replay(path)
    OUTPUT.mkdir(parents=True, exist_ok=True)
    out = Path(tempfile.mkdtemp(prefix=f"{replay.name}-", dir=OUTPUT))
    folder.append(out)
    if replay.meta["kind"] == "scripted":
        return play_scripted(replay, executable, out, more_env)
    header = replay.meta["header"]
    if header.get("clock") == "real":
        report(f"replay: {replay.name}: recorded on the real-time clock, where each VBlank came at its own moment: "
              "it cannot be played back (only a run with MEMORIES_DETERMINISTIC=1 can)")
        return False
    build = (executable.parent / "buildid").read_text().strip() if (executable.parent / "buildid").exists() else "?"
    if header.get("build") and header["build"] != build:
        report(f"replay: {replay.name}: recorded by build {header['build']}, playing on {build}")
    actual = play_recorded(replay, executable, out, timeout, more_env)
    if actual is None:
        return False
    if not completed(parse(replay.file(replay.meta["recording"])), parse(actual), replay.name):
        return False
    if update:
        recording = replay.file(replay.meta["recording"])
        keep = {tuple(line.split()[1:3]) for line in recording.read_text().splitlines() if line.startswith("H ")}
        lines = [line for line in actual.read_text().splitlines()
                 if not line.startswith("H ") or tuple(line.split()[1:3]) in keep]
        # `F mod-data:` is what the recording copied, not what a play does (a plain play never copies): it stays.
        data = [line for line in recording.read_text().splitlines() if line.startswith("F mod-data: ")]
        if data and not any(line.startswith("F mod-data: ") for line in lines):
            # The header block: the lines up to the first that is none of its own (the pads, the frames), and the F lines in it.
            header_end = next((i for i, line in enumerate(lines) if not line.startswith(("yfm-recording", "build ", "start ", "F "))),
                              len(lines))
            at = max((i for i in range(header_end) if lines[i].startswith("F ")), default=header_end - 1) + 1
            lines[at:at] = data
        if not path.is_dir():
            raise SystemExit("--update rewrites a replay folder, not a zip")
        (path / replay.meta["recording"]).write_text("\n".join(lines) + "\n", encoding="utf-8")
        report(f"replay: {replay.name}: checkpoints updated from this build")
        return True
    return check(replay, actual) if do_check else True


def record(arguments) -> int:
    settings = dict(item.split("=", 1) for item in arguments.settings or [])
    out = arguments.out.resolve()
    if arguments.scripted:
        meta = {"format": 1, "kind": "scripted", "header": {"os": sys.platform, "settings": settings},
                "start": {"kind": "boot"}, "script": "scenario.py", "notes": arguments.notes or ""}
        write_replay(out, meta, {"scenario.py": arguments.scripted})
        return 0
    if arguments.recording:
        package_recording(out, arguments.recording.resolve(), arguments.state, arguments.hash_every, settings,
                          arguments.notes or "")
        return 0
    # A client session, recorded.
    if arguments.mods and not arguments.mods.is_file():
        raise SystemExit(f"replay: {arguments.mods}: no such mods.py")
    OUTPUT.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="record-", dir=OUTPUT))
    spec = importlib.util.spec_from_file_location("session", arguments.session)
    session = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(session)
    env = {"MEMORIES_RECORD": str(work / "recording.txt")}
    if arguments.state:
        env["MEMORIES_LOAD_STATE"] = str(arguments.state.resolve())
    if arguments.states_every:
        env["MEMORIES_RECORD_STATES"] = str(arguments.states_every)
    mods = None
    if arguments.mods:
        mods = work / "mods"
        try:
            settings.update({f"mod.{mod}": "1" for mod in make_mods(arguments.mods.resolve(), mods)})
        except ModsError as failure:
            raise SystemExit(f"replay: {failure}") from None
    with yfm_control.Game(arguments.executable, out=work / "game", settings=settings, env=env,
                          mods_dir=mods) as game:
        session.run(game, work)
    package_recording(out, work / "recording.txt", arguments.state, arguments.hash_every, settings,
                      arguments.notes or "", arguments.mods.resolve() if arguments.mods else None)
    return 0


MEMORY_HELP = ("a scripted replay's saves and loads go through the game's memory (savemem and loadmem), "
               "not state files: the state-load replays' hashes must be the same")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
                                     formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    making = commands.add_parser("record", help="make a replay")
    making.add_argument("out", type=Path, help="a folder, or a .yfmreplay zip")
    source = making.add_mutually_exclusive_group(required=True)
    source.add_argument("--session", type=Path, help="a Python file with run(game, out), recorded")
    source.add_argument("--recording", type=Path, help="a MEMORIES_RECORD file")
    source.add_argument("--scripted", type=Path, help="a Python file with run(executable, out)")
    making.add_argument("--state", type=Path, help="the state the recording starts at")
    making.add_argument("--states-every", type=int, help="a state checkpoint every N VBlanks")
    making.add_argument("--hash-every", type=int, default=1, help="keep every Nth frame hash")
    making.add_argument("--settings", nargs="*", help="key=value settings of the run (the session's)")
    making.add_argument("--notes", help="what the replay is for")
    making.add_argument("--mods", type=Path, help="a mods.py whose make(folder, root) writes the data mods the run has")
    making.add_argument("--executable", type=Path)
    playing = commands.add_parser("play", help="play a replay")
    playing.add_argument("replay", type=Path)
    playing.add_argument("--check", action="store_true")
    playing.add_argument("--update", action="store_true", help="take this build's frame hashes as the expected")
    playing.add_argument("--executable", type=Path)
    playing.add_argument("--timeout", type=float, default=900)
    playing.add_argument("--env", action="append", default=[], metavar="KEY=VALUE",
                         help="a variable for the game (MEMORIES_TRACE...); repeat for more")
    playing.add_argument("--keep", action="store_true", help="keep the play's folder (its log) when it passes")
    playing.add_argument("--memory", action="store_true", help=MEMORY_HELP)
    running = commands.add_parser("run", help="every replay in a folder, checked")
    running.add_argument("folder", type=Path, nargs="?", default=REPLAYS)
    running.add_argument("--executable", type=Path)
    running.add_argument("--timeout", type=float, default=900)
    running.add_argument("--env", action="append", default=[], metavar="KEY=VALUE",
                         help="a variable for every replay's game (MEMORIES_X64_HIGH_HEAP=1...); repeat for more")
    running.add_argument("--memory", action="store_true", help=MEMORY_HELP)
    arguments = parser.parse_args()
    executable = Path(arguments.executable or os.environ.get("YFM_EXECUTABLE") or yfm_control.EXECUTABLE).resolve()
    if arguments.command == "record":
        arguments.executable = executable
        return record(arguments)
    bad = [item for item in arguments.env if "=" not in item or item.startswith("=")]
    if bad:
        (playing if arguments.command == "play" else running).error(f"--env takes KEY=VALUE, not {bad[0]!r}")
    more_env = dict(item.split("=", 1) for item in arguments.env)
    yfm_control.MEMORY_STATES = arguments.memory
    if arguments.command == "play":
        return 0 if play(arguments.replay, executable, arguments.check, arguments.update, arguments.timeout,
                         more_env, arguments.keep) else 1
    replays = sorted(path for path in arguments.folder.iterdir()
                     if (path / "replay.json").exists() or path.suffix == ".yfmreplay")
    failed = [path.name for path in replays if not play(path, executable, True, False, arguments.timeout, more_env)]
    report(f"replay: {len(replays) - len(failed)} of {len(replays)} passed" + (f"; failed: {', '.join(failed)}"
                                                                               if failed else ""))
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
