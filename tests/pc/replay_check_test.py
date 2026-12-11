"""replay.py's check on made-up recordings (CTest pc_replay_check): no game needed.

A game closed while it waits for a VBlank presents its last frame without
one, so the recording ends with two frame hashes at one VBlank, which the
play reaches a VBlank later; the check must pass a play that agrees, and
still name the first frame that differs."""
import io
import json
from pathlib import Path
import sys
import tempfile
from unittest import mock
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/pc"))
import replay  # noqa: E402

HEAD = "yfm-recording 1\nbuild 0000abcd\nstart boot\nF clock: virtual\nI 1 0000 0000 0000 0000 0\n"
RECORDED = HEAD + "H 1 1 aa\nH 2 2 bb\nH 7307 6399 cc\nH 7307 6400 dd\nE 7307 6400\n"


def replay_of(folder: Path, text: str, clock: str = "virtual") -> replay.Replay:
    folder.mkdir(parents=True)
    (folder / "recording.txt").write_text(text)
    (folder / "replay.json").write_text(json.dumps({"format": 1, "kind": "recorded", "start": {"kind": "boot"},
                                                    "recording": "recording.txt",
                                                    "header": {"clock": clock}}))
    return replay.Replay(folder)


def failed_runs(work: Path) -> None:
    """Exercise real subprocess exits/timeouts, including --update's writes."""
    expected_text = HEAD + "H 1 1 aa\nE 100 100\n"  # thinned hashes
    expected = replay_of(work / "failures", expected_text)
    script = work / "fake_game.py"
    cases = (
        ("crash", HEAD + "H 1 1 aa\nE 100 100\n", "raise SystemExit(17)", 5),
        ("timeout", HEAD + "H 1 1 aa\nE 100 100\n", "import time; time.sleep(10)", 0.5),
        ("missing-end", HEAD + "H 1 1 aa\n", "", 5),
        ("premature-end", HEAD + "H 1 1 aa\nE 2 2\n", "", 5),
        ("missing-output", None, "", 5),
    )
    with mock.patch.object(replay, "OUTPUT", work / "output"), \
         mock.patch.object(replay, "launcher", return_value=([sys.executable, str(script)], {})):
        for name, recording, tail, timeout in cases:
            script.write_text("import os\nfrom pathlib import Path\n" +
                (f"Path(os.environ['MEMORIES_RECORD']).write_text({recording!r})\n" if recording is not None else "") +
                tail + "\n")
            for check, update in ((True, False), (False, True), (False, False)):
                before = set(replay.OUTPUT.iterdir()) if replay.OUTPUT.exists() else set()
                assert not replay.play(expected.path, Path(sys.executable), check, update, timeout), name
                assert (expected.path / "recording.txt").read_text() == expected_text, name
                created = set(replay.OUTPUT.iterdir()) - before
                assert len(created) == 1 and (created.pop() / "game.log").is_file(), name
        # An update still accepts changed hashes from a complete successful run.
        updated = HEAD + "H 1 1 bb\nE 100 100\n"
        script.write_text("import os\nfrom pathlib import Path\n" +
                          f"Path(os.environ['MEMORIES_RECORD']).write_text({updated!r})\n")
        assert replay.play(expected.path, Path(sys.executable), False, True, 5)
        assert (expected.path / "recording.txt").read_text() == updated
        assert replay.play(expected.path, Path(sys.executable), True, False, 5)


MODDED = HEAD.replace("F clock: virtual\n", "F clock: virtual\nF mods: alpha look-pack\n"
                      "F mod-set: alpha=1a2b3c4d/code/1.2%20beta/i386:00c0ffee look-pack=00000000/look/ gone=deadbeef/data/2.0\n"
                      "F data-signatures: cards=0000abcd packs=00000000 disc=00000000\n"
                      "F mod-settings: mod.alpha.order=2 mod.alpha.level=3\nF mod-signature: 0badf00d\n")


def mod_lines(work: Path) -> None:
    """The game's mod lines (recorder.c, write_mod_facts) in the header replay.py makes and reads: the new
    fields when the recording has them, none when it does not; the options reach the settings the game is
    started with, and a mod that counts and is not installed is told, as the build is, with the frames
    still the verdict. A replay with no mod-data has none put in the play (mod_data, below)."""
    recorded = MODDED + "H 1 1 aa\nE 100 100\n"
    plain = work / "modded.txt"
    plain.write_text(recorded)
    header = replay.header_from(replay.parse(plain))
    assert header["mod_set"] == {"alpha": "1a2b3c4d/code/1.2%20beta/i386:00c0ffee", "look-pack": "00000000/look/",
                                 "gone": "deadbeef/data/2.0"}, header
    assert header["mod_settings"] == {"mod.alpha.order": "2", "mod.alpha.level": "3"}
    assert header["data_signatures"]["cards"] == "0000abcd" and header["mod_signature"] == "0badf00d"
    assert header["mods"] == ["alpha", "look-pack"]
    old = replay.header_from(replay.parse(work / "same.txt"))
    assert not {"mod_set", "mod_settings", "data_signatures", "mod_signature"} & set(old), old
    # What is installed beside the executable: alpha (another version), a look-only pack, and not "gone".
    program = work / "program"
    for name, version in (("alpha", "1.3"), ("look-pack", "1")):
        (program / "mods" / name).mkdir(parents=True)
        (program / "mods" / name / "mod.json").write_text(json.dumps({"id": name, "version": version}))
    executable = program / "memories-pc"
    warnings = replay.mod_set_warnings(header, executable)
    assert warnings == ["mod alpha: recorded 1.2 beta, installed 1.3",
                        "recorded with mod gone 2.0, which is not installed here"], warnings
    assert replay.mod_set_warnings(old, executable) == [] and replay.mod_set_warnings({"mod_set": {}}, executable) == []
    text = replay.settings_text(header, executable)
    assert "mod.alpha.level=3\n" in text and "mod.alpha.order=2\n" in text and "mod.alpha=1\n" in text, text
    assert "mod.look-pack=1\n" in text
    assert "mod.alpha.level" not in replay.settings_text(old, executable)
    # Through a play: the settings the game starts with, and the warning; the frames are the verdict.
    folder = work / "modded"
    folder.mkdir()
    (folder / "recording.txt").write_text(recorded)
    (folder / "replay.json").write_text(json.dumps({"format": 1, "kind": "recorded", "start": {"kind": "boot"},
                                                    "recording": "recording.txt", "header": header}))
    seen = work / "settings-seen.txt"
    script = work / "modded_game.py"
    script.write_text("import os, shutil\nfrom pathlib import Path\n"
                      f"shutil.copy(os.environ['MEMORIES_SETTINGS'], {str(seen)!r})\n"
                      f"Path(os.environ['MEMORIES_RECORD']).write_text({recorded!r})\n", encoding="utf-8")
    output = io.StringIO()
    with mock.patch.object(replay, "OUTPUT", work / "output"), \
         mock.patch.object(replay, "launcher", return_value=([sys.executable, str(script)], {})), \
         mock.patch.object(sys, "stdout", output):
        assert replay.play(folder, executable, True, False, 20)
    assert "mod.alpha.level=3" in seen.read_text(encoding="utf-8") and "mod.alpha=1" in seen.read_text(encoding="utf-8")
    assert "recorded with mod gone 2.0, which is not installed here" in output.getvalue(), output.getvalue()
    assert not list((work / "output").glob("*/user/mod-data")), "a replay with no mod-data has none put in the play's folder"


DATA = "F mod-data: alpha=copied/3/9/0badcafe/2 bigmod=big/3/20971520 private=optout changed=changed\n"


def mod_data(work: Path) -> None:
    """A code mod's mod-data/<id>/ in a replay (the .yfmreplay's entries `mod-data/<id>/<name>`, or the folder in a
    replay folder, notes/replays.md): replay.py's own play puts it in the game's user folder, where the mod reads
    it; `F mod-data:` is a header field (`mod_data`) and a warning for a mod that is installed and had its data left
    out; `--update` rewrites the recording from the play (which never writes the line: a plain play does not copy)
    and keeps the line, and leaves the entries as they were; a replay with none, as every older one, is unchanged."""
    recorded = MODDED + DATA + "H 1 1 aa\nE 100 100\n"
    plain = work / "data.txt"
    plain.write_text(recorded)
    header = replay.header_from(replay.parse(plain))
    assert header["mod_data"] == {"alpha": "copied/3/9/0badcafe/2", "bigmod": "big/3/20971520", "private": "optout",
                                  "changed": "changed"}, header
    assert "mod_data" not in replay.header_from(replay.parse(work / "same.txt"))
    program = work / "data-program"
    for name in ("alpha", "bigmod", "private", "changed", "look-pack"):
        (program / "mods" / name).mkdir(parents=True)
        (program / "mods" / name / "mod.json").write_text(json.dumps({"id": name, "version": "1.2 beta" if name == "alpha" else "1"}))
    warnings = replay.mod_set_warnings(header, program / "memories-pc")
    assert "mod bigmod: its data was left out of the recording (too big)" in warnings, warnings
    assert "mod private: its data was left out of the recording (the mod keeps it out of replays)" in warnings, warnings
    assert "mod changed: its data was left out of the recording (changed after the mod read it)" in warnings, warnings
    assert "mod alpha: 2 things in its folder were left out of the recording" in warnings, warnings   # copied, with some left out
    assert not [w for w in warnings if "alpha" in w and "data was left out" in w], warnings
    # A replay folder with the entries, and the same as a .yfmreplay.
    folder = work / "with-data"
    folder.mkdir()
    (folder / "recording.txt").write_text(recorded)
    (folder / "replay.json").write_text(json.dumps({"format": 1, "kind": "recorded", "start": {"kind": "boot"},
                                                    "recording": "recording.txt", "header": header}))
    (folder / "mod-data/alpha").mkdir(parents=True)
    (folder / "mod-data/alpha/a.ini").write_bytes(b"one=1\r\n")
    (folder / "mod-data/alpha/b.bin").write_bytes(bytes(range(256)))
    (folder / "mod-data/alpha/.hidden").write_bytes(b"a hidden file is a file\n")
    # What the game takes and replay.py's play does not: a device name, a folder inside, an id the recording left out, one that is not in
    # its mod set, and one whose name is not an id.
    (folder / "mod-data/alpha/nul.txt").write_bytes(b"x")
    (folder / "mod-data/alpha/sub").mkdir()
    (folder / "mod-data/alpha/sub/deep.ini").write_bytes(b"x")
    for other in ("bigmod", "private", "stranger", "bad id"):
        (folder / "mod-data" / other).mkdir()
        (folder / "mod-data" / other / "x.ini").write_bytes(b"x")
    seen = work / "data-seen"
    script = work / "data_game.py"
    script.write_text("import os, shutil\nfrom pathlib import Path\n"
                      f"user = Path(os.environ['MEMORIES_USER_DIR'])\nseen = Path({str(seen)!r})\n"
                      "shutil.rmtree(seen, ignore_errors=True)\n"
                      "if (user / 'mod-data').is_dir(): shutil.copytree(user / 'mod-data', seen)\n"
                      f"Path(os.environ['MEMORIES_RECORD']).write_text({recorded.replace(DATA, '')!r})\n", encoding="utf-8")
    zipped = work / "with-data.yfmreplay"
    with zipfile.ZipFile(zipped, "w") as archive:
        for item in sorted(folder.rglob("*")):
            if item.is_file():
                archive.write(item, item.relative_to(folder).as_posix())
    before = {p.relative_to(folder).as_posix(): p.read_bytes() for p in sorted(folder.rglob("*")) if p.is_file()}
    output = io.StringIO()
    with mock.patch.object(replay, "OUTPUT", work / "output"), \
         mock.patch.object(replay, "launcher", return_value=([sys.executable, str(script)], {})), \
         mock.patch.object(sys, "stdout", output):
        for source in (folder, zipped):
            assert replay.play(source, program / "memories-pc", True, False, 20), source
            assert (seen / "alpha/a.ini").read_bytes() == b"one=1\r\n" and (seen / "alpha/b.bin").read_bytes() == bytes(range(256)), source
            assert sorted(p.name for p in (seen / "alpha").iterdir()) == [".hidden", "a.ini", "b.bin"], source
            assert sorted(p.name for p in seen.iterdir()) == ["alpha"], source
        assert "mod private: its data was left out of the recording" in output.getvalue(), output.getvalue()
        # --update: the recording is the play's, which has no F mod-data line, and the line stays; the entries are as they were.
        assert replay.play(folder, program / "memories-pc", False, True, 20)
    after = {p.relative_to(folder).as_posix(): p.read_bytes() for p in sorted(folder.rglob("*")) if p.is_file()}
    assert {k: v for k, v in after.items() if k.startswith("mod-data/")} == {k: v for k, v in before.items() if k.startswith("mod-data/")}
    text = (folder / "recording.txt").read_text().splitlines()
    assert text.count(DATA.strip()) == 1, text
    assert text.index(DATA.strip()) < min(i for i, line in enumerate(text) if line.startswith(("I ", "H "))), "the line is in the header"
    assert replay.header_from(replay.parse(folder / "recording.txt"))["mod_data"] == header["mod_data"]
    # ...and once more over a file that already has the line (a play that writes it): not twice.
    with mock.patch.object(replay, "OUTPUT", work / "output"), \
         mock.patch.object(replay, "launcher", return_value=([sys.executable, str(script)], {})), \
         mock.patch.object(sys, "stdout", io.StringIO()):
        assert replay.play(folder, program / "memories-pc", False, True, 20)
    assert (folder / "recording.txt").read_text().splitlines().count(DATA.strip()) == 1


def data_replay(folder: Path, header: dict, files: dict[str, bytes]) -> replay.Replay:
    """A replay folder with a header (as the game's replay.json has it) and mod-data files named "<id>/<name>"."""
    folder.mkdir(parents=True)
    (folder / "recording.txt").write_text(HEAD + "H 1 1 aa\nE 100 100\n")
    (folder / "replay.json").write_text(json.dumps({"format": 1, "kind": "recorded", "start": {"kind": "boot"},
                                                    "recording": "recording.txt", "header": header}))
    for name, data in files.items():
        (folder / "mod-data" / name).parent.mkdir(parents=True, exist_ok=True)
        (folder / "mod-data" / name).write_bytes(data)
    return replay.Replay(folder)


def taken_of(source: replay.Replay, work: Path, tag: str) -> list[str]:
    user = work / f"{tag}-user"
    user.mkdir()
    replay.copy_mod_data(source, user)
    return sorted(p.relative_to(user / "mod-data").as_posix() for p in (user / "mod-data").rglob("*") if p.is_file()) if (user / "mod-data").is_dir() else []


def mod_data_read_like_the_game(work: Path) -> None:
    """A stranger's file read as the game reads it: a repeated id is the first's (dict() and json.loads keep the last), the mods
    that count are the file's mod set when it has one (empty included) and its `F mods` ids only when it has none, never both, and
    a name another spells in other letters is taken once."""
    plain = work / "dup.txt"
    plain.write_text(MODDED + "F mod-data: alpha=copied/1/2/00000001/0 alpha=big/1/1 beta=optout beta=copied/1/2/00000002/0\n"
                     "H 1 1 aa\nE 100 100\n")
    assert replay.header_from(replay.parse(plain))["mod_data"] == {"alpha": "copied/1/2/00000001/0", "beta": "optout"}
    assert json.loads('{"a": {"x": 1, "x": 2}}', object_pairs_hook=replay.first_wins) == {"a": {"x": 1}}
    twice = work / "twice"
    twice.mkdir()
    (twice / "recording.txt").write_text(HEAD + "H 1 1 aa\nE 100 100\n")
    (twice / "replay.json").write_text('{"format": 1, "kind": "recorded", "start": {"kind": "boot"}, "recording": "recording.txt", '
                                       '"header": {"mod_data": {"alpha": "copied/1/2/00000001/0", "alpha": "optout"}}}')
    assert replay.Replay(twice).meta["header"]["mod_data"] == {"alpha": "copied/1/2/00000001/0"}
    copied = "copied/1/2/00000001/0"
    files = {"alpha/a.ini": b"a", "beta/b.ini": b"b"}
    # only `F mods`: those ids
    source = data_replay(work / "set-a", {"mods": ["alpha"], "mod_data": {"alpha": copied, "beta": copied}}, files)
    assert taken_of(source, work, "set-a") == ["alpha/a.ini"]
    # a mod set that is empty: it is the set, and nothing is in it (not the `F mods` ids)
    source = data_replay(work / "set-b", {"mods": ["alpha"], "mod_set": {}, "mod_data": {"alpha": copied}}, files)
    assert taken_of(source, work, "set-b") == []
    # a mod set and `F mods` that differ: the mod set's
    source = data_replay(work / "set-c", {"mods": ["beta"], "mod_set": {"alpha": "00000000/code/1"}, "mod_data": {"alpha": copied, "beta": copied}}, files)
    assert taken_of(source, work, "set-c") == ["alpha/a.ini"]
    # a name in other letters is taken once (where the file system holds both)
    probe = work / "case-probe"
    probe.mkdir()
    (probe / "x").write_bytes(b"1")
    (probe / "X").write_bytes(b"2")
    if len(list(probe.iterdir())) == 2:
        source = data_replay(work / "set-d", {"mods": ["alpha"], "mod_data": {"alpha": copied}}, {"alpha/Good.ini": b"1", "alpha/good.INI": b"2"})
        assert taken_of(source, work, "set-d") == ["alpha/Good.ini"]


def reports(call) -> list[str]:
    """What replay.py says (replay.report) while `call` runs."""
    said: list[str] = []
    with mock.patch.object(replay, "report", side_effect=lambda message, **_: said.append(message)):
        call()
    return said


def host_actions(work: Path) -> None:
    """A and P lines (the deck slots, a game setting changed: recorder.h) are neither frames nor checkpoints. A check over a file
    that has them, played by a game that writes them again, reports every frame as recorded and no difference; one whose play
    lacks them (a build that skips them) says the same, as the frames are the verdict; a frame after an A line that differs is
    the first difference. `parse` keeps them, and `--update` keeps what the play wrote (they are the play's lines) while it
    still keeps only the hashes the file had (a thinned file stays thinned: the filter drops H lines, never an A or a P)."""
    actions = ("H 1 1 aa\nP 2 2 jp_buttons=1\nH 2 2 bb\nA 5 5 deck-slots\nH 5 5 cc\nP 6 6 card_drops=7\nH 6 6 dd\n"
               "E 6 6\n")
    recorded = replay_of(work / "actions", HEAD + actions)
    again = work / "actions-again.txt"
    again.write_text(HEAD + actions)
    said = reports(lambda: assert_true(replay.check(recorded, again)))
    assert said == ["replay: actions: 4 frames as recorded"], said
    skipped = work / "actions-skipped.txt"
    skipped.write_text(HEAD + actions.replace("P 2 2 jp_buttons=1\n", "").replace("A 5 5 deck-slots\n", ""))
    said = reports(lambda: assert_true(replay.check(recorded, skipped)))
    assert said == ["replay: actions: 4 frames as recorded"], said   # the lines are no frames
    wrong = work / "actions-wrong.txt"
    wrong.write_text(HEAD + actions.replace("H 5 5 cc", "H 5 5 c0"))
    said = reports(lambda: assert_true(not replay.check(recorded, wrong)))
    assert len(said) == 1 and "FIRST DIFFERENCE at VBlank 5 (frame 5 when recorded): expected cc, got c0" in said[0], said
    parsed = replay.parse(again)
    assert parsed["A"] == ["A 5 5 deck-slots"] and parsed["P"] == ["P 2 2 jp_buttons=1", "P 6 6 card_drops=7"], parsed
    assert parsed["H"][(6, 6)] == "dd" and parsed["E"] == (6, 6) and len(parsed["H"]) == 4 and len(parsed["I"]) == 1
    # A thinned file (two of the four hashes): a play that has all of them, and the lines, is as recorded for those two.
    thin = replay_of(work / "actions-thin", HEAD + "H 2 2 bb\nH 6 6 dd\nE 6 6\n")
    said = reports(lambda: assert_true(replay.check(thin, again)))
    assert said == ["replay: actions-thin: 2 frames as recorded"], said
    # --update: the play's own lines are the file's afterwards, with the hashes the file had and no others.
    with mock.patch.object(replay, "OUTPUT", work / "output"), \
         mock.patch.object(replay, "launcher", return_value=([sys.executable, str(work / "actions_game.py")], {})):
        (work / "actions_game.py").write_text("import os\nfrom pathlib import Path\n"
                                              f"Path(os.environ['MEMORIES_RECORD']).write_text({HEAD + actions.replace('dd', 'd1')!r})\n")
        assert replay.play(thin.path, Path(sys.executable), False, True, 5)
    text = (thin.path / "recording.txt").read_text().splitlines()
    assert [line for line in text if line.startswith(("A ", "P "))] == ["P 2 2 jp_buttons=1", "A 5 5 deck-slots", "P 6 6 card_drops=7"], text
    assert [line for line in text if line.startswith("H ")] == ["H 2 2 bb", "H 6 6 d1"], text   # thinned still: 2 of 4, updated
    # ...and the updated file checks clean against the play that wrote it, with its lines in place.
    said = reports(lambda: assert_true(replay.check(thin, work / "actions-again.txt") is False))
    assert len(said) == 1 and "expected d1, got dd" in said[0], said   # a play of the old hashes is now the one that differs


def assert_true(value) -> None:
    assert value


def main() -> int:
    work = Path(tempfile.mkdtemp())
    host_actions(work)
    expected = replay_of(work / "replay", RECORDED)
    same = work / "same.txt"
    same.write_text(RECORDED)
    assert replay.check(expected, same), "a play that agrees, with two frames in its last VBlank, passes"
    later = work / "later.txt"
    later.write_text(HEAD + "H 1 1 aa\nH 2 2 bb\nH 7307 6399 cc\nH 7308 6400 dd\nE 7308 6400\n")
    assert replay.check(expected, later), "the last frame a VBlank later in the play (the quit cut its wait) passes"
    stopped = work / "stopped.txt"
    stopped.write_text(HEAD + "H 1 1 aa\nH 2 2 bb\nH 7307 6399 cc\nE 7307 6399\n")
    assert not replay.check(expected, stopped), "a play that stops a frame early fails"
    stopped.write_text(RECORDED.rsplit("E ", 1)[0])
    assert not replay.check(expected, stopped), "all hashes without a clean end still fail"
    stopped.write_text(RECORDED.replace("E 7307 6400", "E 7308 6399"))
    assert not replay.check(expected, stopped), "a later VBlank does not excuse an early final frame"
    other = work / "other.txt"
    other.write_text(RECORDED.replace("H 2 2 bb", "H 2 2 b0"))
    assert not replay.check(expected, other), "a frame that differs fails"
    parsed = replay.parse(same)
    assert parsed["H"][(7307, 6399)] == "cc" and parsed["H"][(7307, 6400)] == "dd"
    assert replay.header_from(parsed)["clock"] == "virtual"
    real = replay_of(work / "real", RECORDED.replace("clock: virtual", "clock: real"), clock="real")
    assert not replay.play(real.path, Path(sys.executable), True, False, 1), "a real-time recording is refused"
    mod_lines(work)
    mod_data(work)
    mod_data_read_like_the_game(work)
    # Windows CI runs under Unicode temp paths with a legacy stdout code page.
    # Failure reporting must not throw before returning the failed verdict.
    output = io.BytesIO()
    with io.TextIOWrapper(output, encoding="cp1252", write_through=True) as console:
        with mock.patch.object(sys, "stdout", console):
            failed_runs(work / "paths-e\u0301-\u6771\u4eac")
        assert b"\\u6771" in output.getvalue()
    print("replay check: ok")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
