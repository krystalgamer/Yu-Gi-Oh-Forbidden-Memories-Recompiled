#!/usr/bin/env python3
"""The checkpoints of a player's replay in play and the seek that uses them (notes/replays.md, "Jumping in a replay";
src/pc/debug/replay_seek.c, recorder.c's Recorder_Seek): CTest's, as CI has no disc. Skipped (77) without the game
(YFM_EXECUTABLE, else tmp/pc/game32/memories-pc[.exe]) or the disc (MEMORIES_DISC). Headless, on the virtual clock, with SDL's
dummy sound, through MEMORIES_PLAY.

The checkpoints:

  1. The control: a play with MEMORIES_REPLAY_CHECKPOINT_EVERY=60 ends `all as recorded` and takes checkpoints, on
     - a replay recorded from boot that reaches the first duel (a checkpoint is taken in the duel's mode),
     - a replay recorded from here (F8, the control channel's `record`) with a save at the shop,
     - one replay recorded from boot per code mod of tests/pc/replays/mod-*, with that fixture's mods and options on.
       The fixtures themselves are not played: they were recorded from a script (`C 1 1 jump duel ...`), and a player's
       replay never holds a C line (it is refused), so each mod's set is recorded again from boot with the pads of the
       first duel played on to a battle (gameplay_inputs.animated_battle_inputs: a spell, the CPU's summon and attack,
       a summon and an attack of the player's, about 20,000 frames): the serializer holds the SPU and tells the mod its
       SAVE event at every checkpoint, which is what the control is for, and the mod is on for the whole play, with
       checkpoints taken in the duel.
     The same file with no variable takes them at the default interval (600 VBlanks where the seek's gate ran: the Windows
     game, i686 and x64, and the Linux game, i686; none elsewhere), and with EVERY=0 takes none; both end as recorded too. A play from here keeps its start state as
     the first checkpoint (VBlank 0).
  2. What a checkpoint does and does not wait for: from boot the first is taken after the logos and the movie (mode byte
     not 0), they are VBlanks apart as asked, and never in the opening movie.
  3. The control channel's `checkpoints` says how many are kept, the bytes of their pages, and the newest one's frame.
  4. A recording plain (a recording.txt, no .yfmreplay) takes none, whatever the variable says.
  5. The budget: MEMORIES_REPLAY_CHECKPOINT_MB=16 over the longest file thins the older half, keeps the first checkpoint
     and the newest, holds the bytes to the budget, and the play is still `all as recorded`.

The seek (`seek F` on the control channel), every play of it without MEMORIES_RECORD (a play that is recorded refuses it),
each landing's hash and the frames stepped after it compared with the recording's H lines by the client's `hash`, and the game's
own check on through every run:

  6. §3 case 2: step to frame 2500 of the from-boot file that reaches the first duel, `seek 1200` (a load); case 3: forward over
     visited ground (a load) and into new ground (a run, no load); then on to the end, as recorded. A seek before the first
     checkpoint of a play from boot is refused (that restart is S2c's), naming the earliest frame a jump reaches.
  7. A seek while paused lands paused; after a host action a seek is refused; and with nothing playing, with the play recorded
     and with the checkpoints off. A seek back before the frame a play parted at plays again and parts there again (one
     notice). A play from here recorded inside the opening movie takes no checkpoint until the movie is over.
  8. §3 case 6 from here and case 5's A line on player_replay_test's F6 replay: a seek before the first checkpoint taken loads the
     start state and the play crosses the A line; back from the (paused) end it plays again, and both ends are as recorded.
  9. §3 case 5's P lines: settings changed mid-recording, crossed by a seek back.
 10. The hard gate across a duel: animated_battle_inputs recorded from boot with no mod, seeked back across the battle and forward
     again, the end as recorded. The same on each mod set of 1. is printed, never a failure (§3 case 9 is S2c's).

The text of the game's log is read as UTF-8, and no path is matched by a pattern: the work folder may hold spaces and
letters that are not ASCII (win_unicode_ctest.py)."""
from __future__ import annotations

import hashlib
import json
import os
import re
import shutil
import signal
import sys
import tempfile
import time
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import player_replay_test as player  # noqa: E402  (its helpers: recording, running and checking replays)
import yfm_control  # noqa: E402  (player put tools/pc on the path)
from gameplay_inputs import animated_battle_inputs  # noqa: E402

ROOT, EXE, SKIP = player.ROOT, player.EXE, player.SKIP
FIXTURES = ROOT / "tests/pc/replays"
SUMMARY = re.compile(r"replay: checkpoints: (\d+) kept of (\d+) taken \((\d+) thinned, (\d+) left out\), the first at VBlank (\d+) "
                     r"and the newest at VBlank (\d+), ([0-9.]+) MiB unique of (\d+) MiB, every (\d+) VBlanks; on the game's thread "
                     r"([0-9.]+) ms median, ([0-9.]+) ms longest")
TAKEN = re.compile(r"replay checkpoint (\d+): VBlank (\d+) frame (\d+) mode ([0-9a-f]{2}),")
CHECKED = player.CHECKED
DUEL = 3
BATTLE_FRAMES = 20500   # animated_battle_inputs' last press is at frame 20,006


class Play:
    """What a play of a file told: the summary line, the checkpoints it traced, the check's end."""

    def __init__(self, text: str, every: int | None):
        self.text = text
        self.every = every
        self.played = None   # the recording the play wrote (MEMORIES_RECORD), with the mod lines it played with
        found = SUMMARY.findall(text)
        assert len(found) <= 1, f"the summary was told {len(found)} times"
        self.summary = found[0] if found else None
        self.points = [(int(n), int(v), int(f), int(m, 16)) for n, v, f, m in TAKEN.findall(text)]
        done = CHECKED.search(text)
        self.done = done.group(2) if done else None
        self.frames = int(done.group(1)) if done else 0

    @property
    def kept(self) -> int:
        return int(self.summary[0]) if self.summary else 0

    @property
    def taken(self) -> int:
        return int(self.summary[1]) if self.summary else 0

    @property
    def thinned(self) -> int:
        return int(self.summary[2]) if self.summary else 0

    @property
    def left_out(self) -> int:
        return int(self.summary[3]) if self.summary else 0

    @property
    def first(self) -> int:
        return int(self.summary[4])

    @property
    def newest(self) -> int:
        return int(self.summary[5])

    @property
    def unique(self) -> float:
        return float(self.summary[6])

    @property
    def budget(self) -> int:
        return int(self.summary[7])

    @property
    def median_ms(self) -> float:
        return float(self.summary[9])

    @property
    def longest_ms(self) -> float:
        return float(self.summary[10])


def play(work: Path, tag: str, file: Path, every: int | None, mb: int | None = None) -> Play:
    """The file played through MEMORIES_PLAY by a viewer with every shipped code mod off, with the checkpoint variables
    (EVERY unset when None), traced; its frames compared with the recording's by replay.py as well as by the game."""
    played = work / f"{tag}-played.txt"
    extra = {"MEMORIES_PLAY": str(file), "MEMORIES_RECORD": str(played), "MEMORIES_TRACE": "state"}
    if every is not None:
        extra["MEMORIES_REPLAY_CHECKPOINT_EVERY"] = str(every)
    if mb is not None:
        extra["MEMORIES_REPLAY_CHECKPOINT_MB"] = str(mb)
    text = player.run_game(player.environment(work / f"{tag}-user", player.settings_for(), **extra), work / f"{tag}.log")
    result = Play(text, every)
    result.played = played
    assert result.done == "all as recorded", f"{tag}: the play is not as recorded ({result.done}); see {work / f'{tag}.log'}"
    player.checked(file, played, tag)
    return result


def takes_none(result: Play, tag: str) -> None:
    assert result.summary is None and not result.points, f"{tag}: a play with checkpoints off took some: {result.points[:2]}"
    assert "replay checkpoint" not in result.text and "checkpoints:" not in result.text, f"{tag}: the log speaks of checkpoints"


def takes_some(result: Play, tag: str, every: int, from_boot: bool) -> None:
    assert result.summary, f"{tag}: no checkpoint was taken (the summary line is missing)"
    assert result.kept > 0 and result.taken >= result.kept and result.left_out == 0, result.summary
    assert int(result.summary[8]) == every, result.summary
    assert result.budget in (64, 128, 256), result.summary   # 32-bit desktop, Android, 64-bit desktop
    assert len(result.points) == result.taken, f"{tag}: {len(result.points)} traced, {result.taken} taken"
    vblanks = [vblank for _, vblank, _, _ in result.points]
    assert vblanks == sorted(set(vblanks)), "the checkpoints are not in order"
    assert all(later - earlier >= every for earlier, later in zip(vblanks, vblanks[1:])), \
        f"{tag}: two checkpoints less than {every} VBlanks apart: {vblanks[:8]}"
    # Every checkpoint of a play from boot is after the logos and the movie: the mode byte is not 0 (and the opening's
    # frames, 316 to 600, are not among them).
    if from_boot:
        assert all(mode for _, _, _, mode in result.points), f"{tag}: a checkpoint was taken with the mode byte 0"
        assert result.points[0][2] > 600, f"{tag}: the first checkpoint is at frame {result.points[0][2]}, in the opening"
    assert result.first == vblanks[0], f"{tag}: the first checkpoint was dropped or never kept: {result.summary}"
    assert result.newest == vblanks[-1], f"{tag}: the newest checkpoint is not the last taken: {result.summary}"
    assert result.unique <= result.budget, result.summary
    print(f"replay_seek_test: {tag}: {result.frames} frames as recorded, {result.kept} checkpoints "
          f"({result.unique:.1f} MiB unique of {result.budget}), the first at frame {result.points[0][2]}, "
          f"{result.median_ms:.2f} ms median and {result.longest_ms:.2f} ms longest on the game's thread")


def gate(work: Path, label: str, file: Path, from_boot: bool) -> Play:
    """D7's control: the same file with EVERY=60, with none asked for (the default), and with EVERY=0."""
    on = play(work, f"{label}-60", file, 60)
    takes_some(on, f"{label}, EVERY=60", 60, from_boot)
    unset = play(work, f"{label}-unset", file, None)
    if DEFAULT_EVERY:
        takes_some(unset, f"{label}, EVERY unset (the default)", DEFAULT_EVERY, from_boot)
    else:
        takes_none(unset, f"{label}, EVERY unset")
    takes_none(play(work, f"{label}-0", file, 0), f"{label}, EVERY=0")
    return on


def mod_settings(fixture: Path) -> dict[str, int]:
    header = json.loads((fixture / "replay.json").read_text(encoding="utf-8"))["header"]
    return {key: int(value) for key, value in header["settings"].items() if key.startswith("mod.")}


def the_control_channel(work: Path, file: Path) -> None:
    """`checkpoints` while the play runs: none before the first point is taken, then a count, the bytes and the newest
    frame that grow with the play; and with EVERY=0 it says none, and `info` still ends as it did."""
    for every, wanted in ((60, True), (0, False)):
        tag = f"channel-{every}"
        game = yfm_control.Game(EXE, out=work / tag, env={"MEMORIES_PLAY": str(file), "MEMORIES_USER_DIR": str(work / f"{tag}-user"),
                                                          "MEMORIES_REPLAY_CHECKPOINT_EVERY": str(every), "SDL_AUDIODRIVER": "dummy",
                                                          "MEMORIES_REPLAY_CHECKPOINT_MB": ""},   # the default, not one inherited
                                settings={"mod.3d-monsters": 0, "mod.hand-camera": 0})
        try:
            before = game.checkpoints()   # at the start, before the recorder has read its variables or any point has passed
            assert before["checkpoints"] == 0 and before["unique"] == 0 and "newest" not in before, before
            game.wait_until(lambda g: g.info()["frame"] >= 1500, 3000, every=100, what="frame 1500")
            reached = game.info()["frame"]
            first = game.checkpoints()
            assert first["every"] == every, first
            if wanted:
                assert first["checkpoints"] > 0 and first["unique"] > 4 << 20 and 600 < first["newest"] <= reached, first
                assert first["vblank"] >= first["newest"] - 1, first
                game.step(300)
                later = game.checkpoints()
                assert later["checkpoints"] > first["checkpoints"] and later["newest"] > first["newest"], (first, later)
                assert later["unique"] >= first["unique"], (first, later)
            else:
                assert first == {"checkpoints": 0, "unique": 0, "every": 0}, first
            assert game.command("info").endswith(" replay playing"), game.command("info")
            try:
                game.command("checkpoints 1")
                raise AssertionError("an argument to checkpoints was taken")
            except yfm_control.ControlError as refused:
                assert "usage: checkpoints" in str(refused), refused
        finally:
            game.close()
    print("replay_seek_test: the control channel's checkpoints: none before the first, counted after, none when off")


def a_plain_play_takes_none(work: Path, file: Path) -> None:
    """A recording.txt (MEMORIES_PLAY of a plain recording, not a .yfmreplay) is the agents' play: no checkpoint."""
    with zipfile.ZipFile(file) as archive:
        plain = work / "plain-recording.txt"
        plain.write_bytes(archive.read("recording.txt"))
    played = work / "plain-played.txt"
    text = player.run_game(player.environment(work / "plain-user", MEMORIES_PLAY=str(plain), MEMORIES_RECORD=str(played),
                                              MEMORIES_REPLAY_CHECKPOINT_EVERY="60", MEMORIES_TRACE="state"), work / "plain.log")
    takes_none(Play(text, 60), "a plain play")
    assert "the recording ends at VBlank" in text
    print("replay_seek_test: a plain recording takes no checkpoint")


def the_deck_slot_list(work: Path) -> None:
    """A checkpoint at every point (EVERY=1) of a replay whose `A ... deck-slots` line opens the list: none is taken at the
    line's point, where the list is asked for and not open yet (DeckMenu_Pending: a state does not keep the request), nor
    while it is up, and the play is as recorded. player_replay_test makes the file (and checks it without checkpoints)."""
    player.deck_slots_are_in_the_replay(work)
    file = work / "decks.yfmreplay"
    actions = [line for line in player.whole_replay(file) if line.startswith("A ")]
    assert len(actions) == 1, actions
    asked = int(actions[0].split()[2])
    result = play(work, "decks-1", file, 1)
    frames = [frame for _, _, frame, _ in result.points]
    assert frames and asked not in frames, f"a checkpoint was taken at the deck slot list's request, frame {asked}"
    before = [frame for frame in frames if frame < asked]
    after = [frame for frame in frames if frame > asked]
    assert before and after, f"no checkpoint around frame {asked}: {frames[:4]} ... {frames[-4:]}"
    # Every point but the list's takes one: the gap is the request and the list (answered with five presses, 30 frames apart).
    assert after[0] - asked > 60, f"checkpoints were taken while the list was up: {before[-3:]} {after[:3]}"
    assert asked - before[-1] <= 10 and all(b - a <= 10 for a, b in zip(before, before[1:])), \
        f"points before the list were skipped: {before[-8:]}, the request at {asked}"
    assert result.left_out == 0, result.summary
    print(f"replay_seek_test: at every point, none from the deck slot list's request (frame {asked}) to frame {after[0]}, "
          f"{result.taken} taken, as recorded")


def the_budget(work: Path, file: Path, unlimited: Play) -> None:
    """MEMORIES_REPLAY_CHECKPOINT_MB=16: the first and the newest stay, the bytes hold, the play is as recorded. When
    16 MiB are never reached (the pages are 97 to 99 % shared) a tighter budget says the same, and the test says so."""
    mb = 16
    result = play(work, "budget-16", file, 60, mb)
    if not result.thinned:
        print(f"replay_seek_test: {mb} MiB was never reached ({unlimited.unique:.1f} MiB unique over {unlimited.taken} checkpoints): "
              "a tighter budget")
        mb = max(1, int(unlimited.unique) // 2)
        result = play(work, f"budget-{mb}", file, 60, mb)
    assert result.thinned > 0, f"nothing was thinned at {mb} MiB: {result.summary}"
    assert result.budget == mb and result.kept == result.taken - result.thinned and result.kept >= 2, result.summary
    assert result.first == result.points[0][1] and result.newest == result.points[-1][1], \
        f"the first or the newest checkpoint was thinned: {result.summary}, first {result.points[0]}, last {result.points[-1]}"
    assert result.unique <= mb or result.kept == 2, result.summary
    assert result.left_out == 0, result.summary
    print(f"replay_seek_test: at {mb} MiB {result.thinned} of {result.taken} checkpoints were thinned, {result.kept} kept "
          f"({result.unique:.1f} MiB unique), the first and the newest among them")
    # An impossible budget: under one image. The first and the newest are all that stay.
    result = play(work, "budget-1", file, 60, 1)
    assert result.kept == 2 and result.first == result.points[0][1] and result.newest == result.points[-1][1], result.summary
    print("replay_seek_test: at 1 MiB (under one state) the first and the newest are the two that stay")


LANDED = re.compile(r"replay: seek: landed at frame (\d+) VBlank (\d+) in ([0-9.]+) ms: (?:loaded the checkpoint at frame (\d+)"
                    r"(?: \(the start state\))? \(assembled in ([0-9.]+) ms, its checks ([0-9.]+) ms, applied in ([0-9.]+) ms\), "
                    r"then ran (\d+) frames|ran (\d+) frames from frame (\d+), no load|the play restarted from boot for it, then ran "
                    r"(\d+) frames)")
LOADS = re.compile(r"replay: seek to frame (\d+) from frame (\d+): loads the checkpoint at frame (\d+) VBlank (\d+)( \(the start state\))?")
RUNS = re.compile(r"replay: seek to frame (\d+) from frame (\d+): runs on, no load")
RESTARTS = re.compile(r"replay: seek to frame (\d+) from frame (\d+): before the first checkpoint \((?:kept|none kept yet)\): the "
                      r"play restarts from boot")
SEARCH_DIFFERS = "the I lines' cursor of the checkpoint at VBlank"
END_PAUSE = {"MEMORIES_REPLAY_END_PAUSE": "1"}   # the end pauses, as in a window: a client can seek back from it


# What MEMORIES_REPLAY_CHECKPOINT_EVERY is when it is not set (replay_seek.h, REPLAY_SEEK_EVERY_DEFAULT): 600 VBlanks where the seek's
# gate ran (the Windows game, i686 and x64, and the Linux game), 0 elsewhere.
DEFAULT_EVERY = 600 if sys.platform == "win32" or sys.platform.startswith("linux") else 0


class Seeker:
    """A player's replay played through the control channel, with no MEMORIES_RECORD (a play that is recorded refuses a seek),
    the frames it lands on and steps through compared with the recording's H lines by the client's `hash`."""

    def __init__(self, work: Path, tag: str, file: Path, env: dict | None = None):
        self.tag = tag
        self.file = file
        self.hashes = {frame: (vblank, value) for vblank, frame, value in player.hashes_of(file)}
        self.end = max(self.hashes)
        self.offset = None   # the process's presented frame minus the replay's, known once a seek has landed
        self.vblank_offset = 0   # the process's VBlank count minus the replay's (the state brings the count back)
        self.seeks: list[dict] = []
        self.compared = 0
        self.user = work / f"{tag}-user"   # the viewer's folder; the play's own is replays/.playing in it
        extra = {"MEMORIES_PLAY": str(file), "MEMORIES_USER_DIR": str(self.user), "SDL_AUDIODRIVER": "dummy",
                 "MEMORIES_REPLAY_CHECKPOINT_MB": "", "MEMORIES_TRACE": "state", **END_PAUSE}
        if not DEFAULT_EVERY:
            extra["MEMORIES_REPLAY_CHECKPOINT_EVERY"] = "600"   # where they are off by default, the seek is what is tested
        extra.update(env or {})
        self.game = yfm_control.Game(EXE, out=work / tag, env=extra, settings={"mod.3d-monsters": 0, "mod.hand-camera": 0})

    def log(self) -> str:
        return self.game.log_path.read_text(encoding="utf-8", errors="replace")

    def log_until(self, wanted, start: int = 0, timeout: float = 20.0) -> str:
        """The log from `start` once `wanted(text)` holds: the game's output reaches the file a little after the channel's
        reply (seen with the x64 game), so a line the game wrote before it answered may not be there yet."""
        deadline = time.monotonic() + timeout
        while True:
            text = self.log()[start:]
            if wanted(text) or time.monotonic() > deadline:
                return text
            time.sleep(0.05)

    def frame(self) -> int:
        """Where the play is, in the replay's numbering (from boot it is the process's until a seek)."""
        return self.game.info()["frame"] - (self.offset or 0)

    def to_frame(self, frame: int) -> None:
        """Run on until the replay's frame is at least `frame`."""
        while self.frame() < frame - 200:
            self.game.step(200)
        while self.frame() < frame:
            self.game.step(1)

    def seek(self, target: int, compare: int = 300) -> dict:
        """`seek target`: where it landed (at the first point at or after it, within the 5 VBlanks the longest gap between two
        state points takes), what the log says it did, its hash as recorded, then `compare` frames stepped one by one, each
        hash as recorded."""
        before = len(self.log())
        landed = self.game.seek(target)
        assert target <= landed["frame"] <= target + 5 or landed["frame"] == self.end, (target, landed)
        assert landed["frame"] in self.hashes and self.hashes[landed["frame"]][0] == landed["vblank"], \
            f"{self.tag}: landed at frame {landed['frame']} VBlank {landed['vblank']}, the recording has {self.hashes.get(landed['frame'])}"
        said = self.log_until(lambda text: LANDED.search(text), before)
        line = LANDED.search(said)
        assert line, f"{self.tag}: no landing line for the seek to {target}: {said[-600:]}"
        loads, runs = LOADS.search(said), RUNS.search(said)
        restarted = line.group(11) is not None
        record = {"target": target, "frame": landed["frame"], "ms": float(line.group(3)), "load": bool(loads), "run": bool(runs),
                  "restarted": restarted, "files_not_put_back": landed.get("files_not_put_back", 0),
                  "from": int(loads.group(3)) if loads else None, "start": bool(loads and loads.group(5)),
                  "assemble_ms": float(line.group(5)) if loads else None, "checks_ms": float(line.group(6)) if loads else None,
                  "apply_ms": float(line.group(7)) if loads else None, "paused": "paused, as it was" in said[line.start():],
                  "ran": int(line.group(8) or line.group(9) or line.group(11)),
                  "text": said}
        assert loads or runs or restarted, f"{self.tag}: the seek to {target} said neither a load nor a run: {said[-400:]}"
        assert restarted == bool(landed.get("restarted")), (self.tag, landed, said[-400:])
        assert SEARCH_DIFFERS not in said, f"{self.tag}: the I lines' search disagrees with a checkpoint: {said[-400:]}"
        assert "out of step" not in said, f"{self.tag}: the seek to {target} parted from the recording: {said[-600:]}"
        stood = self.game.info()
        self.offset = stood["frame"] - landed["frame"]
        self.vblank_offset = stood["vblank"] - landed["vblank"]
        self.expect(landed["frame"])
        for _ in range(compare):
            if self.frame() >= self.end - 2:
                break
            stopped = self.game.step(1)
            frame = stopped["frame"] - self.offset
            if frame in self.hashes:
                self.expect(frame)
        assert self.game.command("info").endswith(" replay playing"), (self.tag, self.game.command("info"))
        self.seeks.append(record)
        return record

    def expect(self, frame: int) -> None:
        got = f"{self.game.hash():016x}"
        assert got == self.hashes[frame][1], f"{self.tag}: frame {frame}: the hash is {got}, the recording's {self.hashes[frame][1]}"
        self.compared += 1

    def run_to_end(self, least: int = 100) -> str:
        """On to the end, where the play pauses (MEMORIES_REPLAY_END_PAUSE): the check's last word on it, which must have
        counted at least `least` frames (a check left off after a restore would still say "all as recorded")."""
        before = len(player.CHECKED.findall(self.log()))
        while self.game.command("info").endswith(" replay playing"):
            self.game.step(600)
        done = player.CHECKED.findall(self.log_until(lambda text: len(player.CHECKED.findall(text)) > before))
        assert len(done) > before, f"{self.tag}: the end said nothing of the check"
        assert int(done[-1][0]) >= least, f"{self.tag}: the end checked only {done[-1][0]} frames"
        return done[-1][1]

    def close(self) -> None:
        self.game.quit()


def describe(record: dict) -> str:
    how = (f"loaded the {'start state' if record['start'] else 'checkpoint at frame %d' % record['from']}" if record["load"]
           else "restarted the play from boot" if record.get("restarted") else "ran, no load")
    return f"to {record['target']}: at {record['frame']} in {record['ms']:.0f} ms, {how}"


def seek_back_and_forward(work: Path, file: Path) -> dict:
    """§3 cases 2 and 3 on the from-boot file that reaches the first duel: step to frame 2500, seek 1200 (a load), 300 frames
    compared; forward over visited ground (the newest checkpoint is ahead: a load) and into new ground (past every checkpoint: a
    run, no load). A target before the first checkpoint restarts the play (case 6 from boot, restart_before_the_first_checkpoint)."""
    seeker = Seeker(work, "seek-boot", file)
    try:
        seeker.to_frame(2500)
        at = seeker.frame()
        back = seeker.seek(1200)
        assert back["load"] and not back["start"] and back["from"] < 1200, back
        newest = seeker.game.checkpoints()
        # The ordering rule: no checkpoint was added behind the newest by the 300 frames played again.
        taken = Play(seeker.log_until(lambda text: f"frame {newest['newest']} mode" in text), None).points
        assert [vblank for _, vblank, _, _ in taken] == sorted(vblank for _, vblank, _, _ in taken), taken
        assert newest["newest"] == taken[-1][2] and newest["newest"] > back["frame"] + 300, (newest, taken)
        # Forward over visited ground: to just past a checkpoint an interval or more ahead of here (D5: a load), the newest
        # such; when none is (the checkpoints are 600 VBlanks apart), back a little first.
        here = seeker.game.info()["vblank"] - seeker.vblank_offset
        ahead = [frame for _, vblank, frame, _ in taken if vblank >= here + 650 and frame < at]
        if not ahead:
            seeker.seek(back["frame"] - 300, compare=0)
            here = seeker.game.info()["vblank"] - seeker.vblank_offset
            ahead = [frame for _, vblank, frame, _ in taken if vblank >= here + 650 and frame < at]
        assert ahead, f"no checkpoint an interval ahead of VBlank {here}: {taken}"
        visited = seeker.seek(ahead[-1] + 10)
        assert visited["load"] and visited["from"] == ahead[-1], (visited, ahead)
        fresh = seeker.seek(seeker.frame() + 400)
        assert fresh["run"] and not fresh["load"], fresh
        after = seeker.game.checkpoints()
        assert after["newest"] > newest["newest"], f"no checkpoint was taken on new ground: {newest} then {after}"
        done = seeker.run_to_end()
        assert done == "all as recorded", f"seek-boot: the end says {done}"
        print(f"replay_seek_test: cases 2 and 3: {'; '.join(describe(r) for r in seeker.seeks)}; {seeker.compared} frames "
              f"compared by hash; the end as recorded")
        return {"back": back, "visited": visited, "fresh": fresh}
    finally:
        seeker.close()


ANSWER = """
-- An answer that comes 80 frames after it is asked for, every 300 frames, and is a pixel of the video memory from then on.
yfm.state = {frame = 0}
local answer = 0
local area, pixel = yfm.game.buffer(8), yfm.game.buffer(4)
yfm.game.copy(area, string.pack("<i2i2i2i2", 1022, 511, 1, 1))
local function ask()
    local round = yfm.state.frame // 300
    yfm.work(function()
        local n = 0
        for i = 1, 500000 do n = (n * 31 + i) % 251 end
        return 1000 + 10 * n + round
    end, function(n) answer = n yfm.log("answer: %d at %d", n, yfm.state.frame) end)
end
function reset() answer = 0 yfm.log("answer: loaded at %d", yfm.state.frame) ask() end
function frame()
    yfm.state.frame = yfm.state.frame + 1
    if yfm.state.frame % 300 == 0 then ask() end
    yfm.game.copy(pixel, string.pack("<I4", answer))
    yfm.game.call("LoadImage", area, pixel)
end
"""
CHAIN = """
-- One work after another, for ever: each counts a round, and the count is a pixel.
yfm.state = {round = 0, frame = 0}
local area, pixel = yfm.game.buffer(8), yfm.game.buffer(4)
yfm.game.copy(area, string.pack("<i2i2i2i2", 1022, 511, 1, 1))
local function begin()
    yfm.work(function() for i = 1, 500000 do end end, function()
        yfm.state.round = yfm.state.round + 1
        yfm.log("chain: round %d at %d", yfm.state.round, yfm.state.frame)
        begin()
    end)
end
function reset() yfm.log("chain: loaded in round %d at %d", yfm.state.round, yfm.state.frame) begin() end
function frame()
    yfm.state.frame = yfm.state.frame + 1
    yfm.game.copy(pixel, string.pack("<I4", yfm.state.round))
    yfm.game.call("LoadImage", area, pixel)
end
begin()
"""
ENDLESS = "yfm.work(function() while true do end end) function reset() yfm.work(function() while true do end end) end"


def a_scripts_answer_after_a_jump(work: Path) -> None:
    """A script's long work (yfm.work) and jumps. No checkpoint is taken while one is under way, and after a jump's load the ones
    that the script's reset() begins again are at their end before the first frame: the answer is there as it was, to the pixel.
    One that never ends holds a checkpoint back for a while and not for ever, and leaves the jump its time."""
    def recorded(tag: str, script: str, frames: int) -> Path:
        user, file = work / f"{tag}-player", work / f"{tag}.yfmreplay"
        folder = user / "mods/script-answer"
        folder.mkdir(parents=True)
        (folder / "mod.json").write_text(json.dumps({"id": "script-answer", "name": "Script answer", "version": "1.0", "enabled": False,
                                                     "script": "main.lua", "script_game": True}), encoding="utf-8")
        (folder / "main.lua").write_text(script, encoding="utf-8")
        game = yfm_control.Game(EXE, out=work / tag, env={"MEMORIES_USER_DIR": str(user), "SDL_AUDIODRIVER": "dummy"},
                                settings={**player.SHIPPED_OFF, "mod.script-answer": 1})
        try:
            game.wait_until(lambda g: g.info()["frame"] >= 900, 3000, what="frame 900")
            player.start_recording(game, file)
            game.step(frames)
            game.command("record stop")
            player.wait_for_pack(file)
            game.quit()
        finally:
            game.close()
        shutil.copytree(user / "mods", work / f"seek-{tag}-user/mods")
        return file

    env = {"MEMORIES_REPLAY_CHECKPOINT_EVERY": "60", "MEMORIES_TRACE": "state,mods"}
    seeker = Seeker(work, "seek-answer", recorded("answer", ANSWER, 1200), env)
    try:
        seeker.to_frame(1000)
        points = [frame for _, _, frame, _ in Play(seeker.log(), None).points]
        asked = [int(at) for at in re.findall(r"answer: \d+ at (\d+)", seeker.log())]
        assert len(points) >= 8 and len(asked) >= 4 and max(b - a for a, b in zip(points, points[1:])) >= 80, (points, asked)
        for target in (points[-1] + 5, points[len(points) // 2] + 5, points[2] + 5):   # each answer there, and the next one in its frame
            back = seeker.seek(target, compare=150)
            assert back["load"] and not back["start"], back
        start = seeker.seek(20, compare=150)   # from the start state, where the recording began its work too
        assert start["start"], start
        done = seeker.run_to_end()
        assert done == "all as recorded", f"the end says {done}"
        print(f"replay_seek_test: a script's answer after jumps: {'; '.join(describe(r) for r in seeker.seeks)}; "
              f"{seeker.compared} frames compared by hash")
    finally:
        seeker.close()
    seeker = Seeker(work, "seek-endless", recorded("endless", ENDLESS, 1000), env)
    try:
        seeker.to_frame(900)
        points = [vblank for _, vblank, _, _ in Play(seeker.log(), None).points][1:]   # after the start state
        gaps = [b - a for a, b in zip(points, points[1:])]
        assert len(points) >= 3 and all(240 <= gap <= 250 for gap in gaps), points
        back = seeker.seek(400, compare=30)
        assert back["load"], back
        print(f"replay_seek_test: a work that never ends: a checkpoint every {gaps[0]} VBlanks for 60, and a jump lands in {back['ms']:.0f} ms")
    finally:
        seeker.close()
    # Works that begin the next one: a checkpoint has to be taken with one under way, and after a jump to it they are where they
    # were but for the one that was cut, not hundreds of rounds on.
    seeker = Seeker(work, "seek-chain", recorded("chain", CHAIN, 1000), env)
    try:
        seeker.to_frame(900)
        before = len(seeker.log())
        landed = seeker.game.seek(500)
        seeker.game.step(120)
        said = seeker.log_until(lambda text: "chain: loaded" in text and "chain: round" in text, before)
        at, start = map(int, re.search(r"chain: loaded in round (\d+) at (\d+)", said).groups())
        rounds = [(int(n), int(frame)) for n, frame in re.findall(r"chain: round (\d+) at (\d+)", said)]
        assert LOADS.search(said) and at > 5, (landed, at)
        times = [start, *(frame for _, frame in rounds)]
        assert [n for n, _ in rounds] == list(range(at + 1, at + 1 + len(rounds))) and len(rounds) >= 3, (at, rounds)
        assert all(20 <= b - a <= 22 for a, b in zip(times, times[1:])), (at, start, rounds)   # each its 500,000 instructions
        print(f"replay_seek_test: works one after another: loaded in round {at} at {start}, then {rounds[:3]}")
    finally:
        seeker.close()


def seek_while_paused(work: Path, file: Path) -> None:
    """A seek while the clock is paused (rate 0: the player's pause, here MEMORIES_CRASH_TEST=pause) lands paused. A client
    steps the game whatever the rate (pace() leaves a controlled game alone), so the log's landing line is what says it."""
    seeker = Seeker(work, "seek-paused", file, {"MEMORIES_CRASH_TEST": "pause@2000"})
    try:
        seeker.to_frame(2100)
        assert "crash test: pause now" in seeker.log_until(lambda text: "crash test: pause now" in text), "the pause never came"
        landed = seeker.seek(1500, compare=30)
        assert landed["paused"], f"the seek did not land paused: {landed['text'][-300:]}"
        # A host action ends the play (a client's poke): a seek after it is refused, the play is not this file's any more.
        seeker.game.command("poke 1f8003fc 00")
        try:
            seeker.game.seek(1000)
            raise AssertionError("a seek after a host action was taken")
        except yfm_control.ControlError as refused:
            assert "play it again to jump in it" in str(refused), refused
        print("replay_seek_test: a seek while paused lands paused; after a host action a seek is refused")
    finally:
        seeker.close()


def a_host_action_cuts_a_seek_short(work: Path, file: Path) -> None:
    """A host action in the window while a seek runs (F7's load, a menu row, the mods window; here
    MEMORIES_REPLAY_HOLD_AT's host-action, as a click in the menu between two frames) ends the play and the jump with it:
    the client is answered that it was cut short, the clock back at its rate, and the channel serves the game on (before,
    the jump never landed: the client waited for ever and the game ran uncapped and mute). Asked paused, the cut pauses
    the game again at once, before its Control_Point: the answer comes from the paused game's channel."""
    for paused in (False, True):
        env = {"MEMORIES_REPLAY_HOLD_AT": "1700:host-action"}
        if paused:
            env["MEMORIES_CRASH_TEST"] = "pause@1000"
        seeker = Seeker(work, "seek-cut-paused" if paused else "seek-cut", file, env)
        try:
            seeker.to_frame(1200)
            if paused:
                assert "crash test: pause now" in seeker.log_until(lambda text: "crash test: pause now" in text), \
                    "the pause never came"
            try:
                seeker.game.seek(2700)
                raise AssertionError("a seek ran through a host action to its target")
            except yfm_control.ControlError as cut:
                said = str(cut)
            assert "was cut short at frame" in said and "A test's host action (MEMORIES_REPLAY_HOLD_AT) ended the replay" in said, said
            log = seeker.log_until(lambda text: "seek to frame 2700 cut short" in text)
            assert "seek to frame 2700 cut short" in log, log[-600:]
            info = seeker.game.info()
            assert info["replay"] == "none", info
            before = info["frame"]
            seeker.game.step(30)   # a client steps the game whatever the rate
            assert seeker.game.info()["frame"] >= before + 25, "the game did not go on after the cut"
            print(f"replay_seek_test: a host action during a seek{' asked paused' if paused else ''} cuts it short: {said[:200]}")
        finally:
            seeker.close()


def refusals(work: Path, file: Path) -> None:
    """Build step 2's refusals that need a game of their own: nothing playing, a play that is also recorded, checkpoints off."""
    cases = [("no play", {"MEMORIES_PLAY": ""}, "no player's replay is playing"),
             ("recorded", {"MEMORIES_RECORD": str(work / "refused-recorded.txt")}, "the recording would have a hole"),
             ("every 0", {"MEMORIES_REPLAY_CHECKPOINT_EVERY": "0"}, "the checkpoints are off")]
    for tag, env, wanted in cases:
        seeker = Seeker(work, f"refused-{tag.replace(' ', '-')}", file, env)
        try:
            seeker.game.step(1500)
            try:
                seeker.game.seek(1000)
                raise AssertionError(f"{tag}: the seek was taken")
            except yfm_control.ControlError as refused:
                assert wanted in str(refused), (tag, refused)
        finally:
            seeker.close()
    print("replay_seek_test: refused with nothing playing, with the play recorded, with the checkpoints off")


def across_a_deck_slot_line_and_back_from_the_end(work: Path, file: Path) -> None:
    """§3 case 6 from here and case 5's A line, on player_replay_test's F6 replay (recorded from here): a seek before the first
    checkpoint taken loads the start state, and the play from there crosses the A line (the deck slot list opens and the pads
    answer it) with every frame compared; at the end (paused, the store kept) a seek back plays again and the second end is as
    recorded too."""
    asked = int([line for line in player.whole_replay(file) if line.startswith("A ")][0].split()[2])
    seeker = Seeker(work, "seek-decks", file)
    try:
        # From the play's first frames: a run, no load (and the numbering is known). The play begins once its start state is in,
        # some frames into the boot: until then a seek is refused as too early.
        for _ in range(200):
            try:
                ahead = seeker.seek(asked + 100, compare=0)
                break
            except yfm_control.ControlError as refused:
                assert "has not begun yet" in str(refused), refused
                seeker.game.step(30)
        else:
            raise AssertionError("the play from here never began")
        assert ahead["run"], ahead
        kept = seeker.game.checkpoints()
        assert kept["checkpoints"] >= 2, kept
        start = seeker.seek(60, compare=0)
        assert start["load"] and start["start"], f"a seek before the first checkpoint taken did not load the start state: {start}"
        while seeker.frame() < asked + 200:
            stopped = seeker.game.step(1)
            frame = stopped["frame"] - seeker.offset
            if frame in seeker.hashes:
                seeker.expect(frame)
        done = seeker.run_to_end()
        assert done == "all as recorded", f"seek-decks: the end says {done}"
        assert seeker.game.command("info").endswith(" replay none")
        again = seeker.seek(asked - 120, compare=0)
        assert again["load"], again
        assert "all as recorded" == seeker.run_to_end(), "the end after a seek back from the end"
        print(f"replay_seek_test: cases 5 (A line at frame {asked}) and 6 from here: {'; '.join(describe(r) for r in seeker.seeks)}; "
              f"{seeker.compared} frames compared; back from the end it plays again, and ends as recorded")
    finally:
        seeker.close()


def across_settings_lines(work: Path) -> None:
    """§3 case 5's P lines: player_replay_test's settings changed mid-recording (MEMORIES_REPLAY_SET_AT), here later than its
    own (VBlank 5000 on, after the first checkpoint of a play from boot, which is at frame 1951 here), so that a seek back crosses them: the overlay is
    laid back as the checkpoint had it, the P lines come again, every frame compared, and the end as recorded."""
    presses = ",".join(part for part in player.save_timeline().split(",") if int(part.split(":")[0]) <= 7800)
    changes = {"deck_slots": 0, "card_drops": 7, "jp_buttons": 1, "aspect": 2}
    spec = ",".join(f"{5000 + 10 * at}:{key}={value}" for at, (key, value) in enumerate(changes.items()))
    file = player.record_from_boot_item(work, "p-late", {}, presses, 8000, env={"MEMORIES_REPLAY_SET_AT": spec})
    p_frames = [int(line.split()[2]) for line in player.recording_lines(file) if line.startswith("P ")]
    assert len(p_frames) == len(changes), p_frames
    seeker = Seeker(work, "seek-p", file)
    try:
        seeker.to_frame(max(p_frames) + 900)
        first = Play(seeker.log(), None).points[0][2]
        assert first + 50 < min(p_frames), f"the first checkpoint (frame {first}) is not before the P lines {p_frames}"
        crossing = seeker.seek(max(first + 50, min(p_frames) - 300), compare=0)
        assert crossing["load"] and crossing["from"] < min(p_frames), crossing
        while seeker.frame() < max(p_frames) + 300:
            stopped = seeker.game.step(1)
            frame = stopped["frame"] - seeker.offset
            if frame in seeker.hashes:
                seeker.expect(frame)
        done = seeker.run_to_end()
        assert done == "all as recorded", f"seek-p: the end says {done}"
        print(f"replay_seek_test: case 5 (P lines at frames {p_frames}): {describe(crossing)}; {seeker.compared} frames compared; "
              f"the end as recorded")
    finally:
        seeker.close()


def across_a_duel(work: Path, file: Path, tag: str, gate: bool = True, env: dict | None = None) -> dict:
    """Back across the battle of animated_battle_inputs (to the first checkpoint in the duel), played through it again to near
    the end, back once more and forward over it (visited ground: a load), the game's own check comparing every H line on the
    way and each landing and the 120 frames after it compared by the client; the end as recorded. `gate` False: the report of a mod's set (§3 case 9's preview), which
    never fails: what matched, and if not, the first frame that differs and what the log says."""
    seeker = Seeker(work, tag, file, env)
    result: dict = {"tag": tag}
    try:
        end = seeker.end
        seeker.to_frame(end - 300)
        duel = [frame for _, _, frame, mode in Play(seeker.log(), None).points if mode & 0x1F == DUEL]
        assert duel, f"{tag}: no checkpoint in the duel"
        try:
            result["back"] = seeker.seek(duel[0] + 30, compare=120)
            # Through the battle again from there, every H line compared by the game's check, then back once more and forward
            # over it (visited ground: a load).
            seeker.to_frame(end - 1500)
            assert "out of step" not in seeker.log(), f"{tag}: the play after the seek back parted"
            seeker.seek(duel[0] + 30, compare=0)
            result["forward"] = seeker.seek(end - 600, compare=120)
            assert result["forward"]["load"], result["forward"]
            result["done"] = seeker.run_to_end()
        except AssertionError as failed:
            if gate:
                raise
            result["failed"] = str(failed).splitlines()[0][:300]
        text = seeker.log()
        result["text"] = text
        parted = player.OUT_OF_STEP.search(text)
        result["first_difference"] = int(parted.group(2)) if parted else None
        result["matched"] = parted is None and result.get("done") == "all as recorded"
        if gate:
            assert result["matched"], f"{tag}: {result}"
            summary = Play(text, None)
            result["summary"] = summary
        return result
    finally:
        seeker.close()


# §3 case 9: the shipped code mods a seek is known to part with (M1's input): {fixture name: what was found}. A mod here is
# reported, not gated; every other one is.
SEEK_KNOWN_TO_PART: dict[str, str] = {}
DATA_PUT_BACK = re.compile(r"replay: seek: the play's files are put back as the checkpoint at frame \d+ had them: (\d+) written, "
                           r"(\d+) removed")


def each_code_mod(work: Path, files: list[tuple[str, Path]]) -> None:
    """§3 case 9, a gate: the same seeks as the battle's (back across the duel's battle, through it again, back and forward over
    visited ground, to the end) on each mod set recorded on the battle, every H line as recorded. A mod of SEEK_KNOWN_TO_PART
    is reported (the first frame that differs and the log's lines), never a failure; any other that parts fails."""
    failed = []
    for name, file in files:
        result = across_a_duel(work, file, f"seek-{name}", gate=False)
        data = [(int(w), int(r)) for w, r in DATA_PUT_BACK.findall(result.get("text", ""))]
        written = sum(w for w, _ in data)
        removed = sum(r for _, r in data)
        if result["matched"]:
            print(f"replay_seek_test: case 9, {name}: matched ({describe(result['back'])}; {describe(result['forward'])}); the "
                  f"play's files put back at {len(data)} loads ({written} written, {removed} removed)")
            if name in SEEK_KNOWN_TO_PART:
                print(f"replay_seek_test: case 9, {name} matched: it can leave SEEK_KNOWN_TO_PART")
            continue
        lines = [line for line in result.get("text", "").splitlines() if "out of step" in line or "replay: seek:" in line][:6]
        report = (f"first difference at frame {result['first_difference']}; "
                  f"{result.get('failed', 'the end: ' + str(result.get('done')))}; the log: {' | '.join(lines)}")
        if name in SEEK_KNOWN_TO_PART:
            print(f"replay_seek_test: case 9, {name}: parts, as known ({SEEK_KNOWN_TO_PART[name]}): {report}")
        else:
            print(f"replay_seek_test: case 9, {name}: PARTS: {report}")
            failed.append(name)
    assert not failed, f"case 9: a seek parts with {failed} (see above)"


SLOT_TAG = b"YFMSLOT\x01"   # save_slots.c: the port's token after it, made from the time and the clock at each save


def folder_digest(folder: Path, tokens: bool = True) -> dict[str, str]:
    """Every file under `folder` by SHA-256, its path under it (the names may hold any letter: compared, never matched).
    `tokens` False: a save slot's token (save_slots.c, fresh_token: the time and the clock, never the same twice) is left
    out, so that two saves of the same game compare equal."""
    if not folder.is_dir():
        return {}
    found = {}
    for path in sorted(folder.rglob("*")):
        if not path.is_file():
            continue
        data = bytearray(path.read_bytes())
        at = data.find(SLOT_TAG) if not tokens else -1
        if at >= 0:
            data[at + len(SLOT_TAG):at + len(SLOT_TAG) + 4] = bytes(4)
        found[path.relative_to(folder).as_posix()] = hashlib.sha256(data).hexdigest()
    return found


PUT_BACK = re.compile(r"replay: seek: the play's files are put back as the checkpoint at frame (\d+) had them: (\d+) written, "
                      r"(\d+) removed(?:, (\d+) could not be)?")


def the_play_begins(seeker: Seeker, target: int) -> dict:
    """A play from here begins once its start state is in, some frames into the boot: until then a seek is refused as too
    early. The first seek (a run) gives the replay's numbering."""
    for _ in range(200):
        try:
            return seeker.seek(target, compare=0)
        except yfm_control.ControlError as refused:
            assert "has not begun yet" in str(refused), refused
            seeker.game.step(30)
    raise AssertionError(f"{seeker.tag}: the play from here never began")


def across_a_save(work: Path, file: Path) -> dict:
    """§3 case 4, a seek across a save (D4): record_at_run_time's file (from here) saves at the shop, in the save slot menu,
    which reads the slots from the play's progress folder when it opens (a used slot is drawn so, and asks before it is
    saved over). Played to past the save, then back to before it: the play's progress/ must be as it was there (the slot
    the save wrote is gone again), and the save after it, the menu reading the slots again, must play as recorded to the
    end. Without the files put back the slot is there when the menu opens (S2b's game: the negative control). The viewer's
    own progress is never touched."""
    seeker = Seeker(work, "seek-save", file)
    progress = seeker.user / "replays/.playing/progress"
    viewer = player.progress_digest(seeker.user)
    result: dict = {}
    try:
        first = the_play_begins(seeker, 1000)
        before = folder_digest(progress)
        slot = progress / "saves/slot01.sav"
        assert not slot.exists(), f"seek-save: the slot is there before the save: {sorted(before)}"
        while not slot.exists() and seeker.frame() < seeker.end - 300:
            seeker.game.step(100)
        assert slot.exists(), "seek-save: the play never saved"
        saved_at = seeker.frame()
        seeker.game.step(200)
        after, after_frame = folder_digest(progress, tokens=False), seeker.frame()
        assert after != before, "seek-save: the save changed nothing in the play's progress"
        at = len(seeker.log())
        back = seeker.seek(first["frame"], compare=0)
        result["back"] = back
        result["digest_at_landing"] = folder_digest(progress) == before
        said = seeker.log_until(lambda text: PUT_BACK.search(text), at, timeout=5)
        put = PUT_BACK.search(said)
        result["put_back"] = put.group(0) if put else None
        # Saved again after the jump, at the same frame: the play's progress is what the play without the jump made (the same
        # slot's bytes but its token, which is new at every save, and no file the linear play never wrote, such as a deck
        # slots file a load's redraft could make).
        seeker.to_frame(after_frame)
        result["slot_again"] = slot.exists()
        result["same_after"] = folder_digest(progress, tokens=False) == after
        result["done"] = seeker.run_to_end()
        print(f"replay_seek_test: case 4: saved by frame {saved_at}; {describe(back)}; the play's progress at the landing as it "
              f"was there: {result['digest_at_landing']}; {result['put_back']}; the end: {result['done']}; saved again as the play "
              f"without the jump had it: {result['same_after']}")
        assert back["load"], back
        assert result["digest_at_landing"], f"seek-save: the play's progress is not as it was at frame {first['frame']}"
        assert put and int(put.group(3)) >= 1 and not put.group(4), f"seek-save: {result['put_back']}"
        assert result["done"] == "all as recorded", f"seek-save: the end says {result['done']}"
        assert result["slot_again"], "seek-save: the play did not save again after the seek"
        assert result["same_after"], "seek-save: after the jump the play's progress is not what the play without it made"
        assert player.progress_digest(seeker.user) == viewer, "seek-save: the play changed the viewer's saves"
        return result
    finally:
        seeker.close()


def restart_before_the_first_checkpoint(work: Path, file: Path, no_monitor: bool = False) -> dict:
    """§3 case 6 from boot (D6): on the from-boot file, past its first checkpoint, `seek 300` is before it: the game answers
    `ok restart frame 300` and restarts the play (replays/next.txt with `seek 300`); yfm_control follows (the client closes,
    connects again to the same port, asks `seek 300` once more) and gets where the new game landed, every frame after it as
    recorded, then the end as recorded. The marker was taken, and `quit` ends the new game: nothing of the family is left.
    With MEMORIES_NO_MONITOR=1 on Windows the restart is a new process, which the Game owns from then on."""
    tag = "seek-restart" + ("-no-monitor" if no_monitor else "")
    seeker = Seeker(work, tag, file, {"MEMORIES_NO_MONITOR": "1"} if no_monitor else None)
    root = seeker.game.process.pid
    try:
        seeker.to_frame(1500)
        first = Play(seeker.log(), None).points[0][2]
        assert 300 < first, f"{tag}: the first checkpoint is at frame {first}"
        before = len(seeker.log())
        landed = seeker.seek(300)
        said = seeker.log()[before:]
        assert landed["restarted"] and not landed["load"] and RESTARTS.search(said), (landed, said[-600:])
        assert "replays/next.txt asks for frame 300 of the replay" in said, said[-600:]
        assert not (seeker.user / "replays/next.txt").exists(), f"{tag}: the marker was left"
        if no_monitor and os.name == "nt":
            assert seeker.game.process.pid != root, f"{tag}: the Game does not own the new process"
        done = seeker.run_to_end()
        assert done == "all as recorded", f"{tag}: the end says {done}"
        print(f"replay_seek_test: case 6 from boot{' (no monitor)' if no_monitor else ''}: from frame 1500 (the first checkpoint "
              f"at {first}): {describe(landed)}; {seeker.compared} frames compared, the end as recorded")
        return landed
    finally:
        seeker.close()
        deadline = time.monotonic() + 30
        while yfm_control.descendants(root, EXE.name) and time.monotonic() < deadline:
            time.sleep(0.2)
        left = yfm_control.descendants(root, EXE.name)
        for pid in left:   # this test's own processes: ended before the assert, so a failure leaks none
            try:
                os.kill(pid, signal.SIGTERM)
            except OSError:
                pass
        assert not left and seeker.game.process.poll() is not None, f"{tag}: quit left the game running (pids {sorted(left)})"


def edit_h_line(recording: Path, frame: int) -> None:
    """The H line of `frame` in the play's own recording.txt, its hash's last digit changed, in place and of the same length:
    the check reads it again when a seek puts its cursor back before it."""
    data = bytearray(recording.read_bytes())
    at = 0
    while True:
        end = data.index(b"\n", at)
        words = bytes(data[at:end]).split()
        if len(words) == 4 and words[0] == b"H" and int(words[2]) == frame:
            last = end - 1 if data[end - 1] != 0x0D else end - 2
            data[last] = ord("0") if data[last] != ord("0") else ord("1")
            break
        at = end + 1
    with recording.open("r+b") as out:
        out.write(data)


def a_part_after_a_jump(work: Path, file: Path) -> None:
    """D7. The high-water mark is the highest frame the play has matched; a part at or below it after a jump is the jump's, a
    part above it is an ordinary one. Both notices say "after a jump".
      - Above: the file's H line of frame X is changed beforehand; the play goes to X - 600, jumps back to 1200 and on: it parts
        at X, past the mark: the log says so, the notice says "after a jump".
      - At or below: the play goes to frame 3000 as recorded (the mark), then the H line of 2500 is changed in the play's own
        recording.txt; a jump back to 1200 runs to 2500 and parts there, under the mark: the log names the checkpoint loaded and
        says the jump caused it, the notice that the jump did not resume it exactly (no code mod is on).
      - With MEMORIES_REPLAY_CHECK_EVERY=0 a jump works and the log says once that the jumps are not verified."""
    x = [frame for _, frame, _ in player.hashes_of(file) if frame > 2400][0]
    altered = player.with_hashes_changed(file, work / "jump-parted.yfmreplay", lambda frame: frame == x)
    seeker = Seeker(work, "seek-part-above", altered)
    try:
        seeker.to_frame(x - 600)
        seeker.seek(1200)
        seeker.to_frame(x + 100)
        log = seeker.log_until(lambda text: "Replay out of step:" in text)
        assert f"the play parted at frame {x}, past the highest frame it had matched (" in log, log[-800:]
        assert f"From frame {x} the game no longer matches the recording, after a jump. It keeps playing" in log, log[-800:]
    finally:
        seeker.close()
    seeker = Seeker(work, "seek-part-below", file)
    try:
        seeker.to_frame(3000)
        mark = seeker.frame()
        recording = seeker.user / "replays/.playing/recording.txt"
        y = [frame for _, frame, _ in player.hashes_of(file) if frame >= 2500][0]
        edit_h_line(recording, y)
        back = seeker.seek(1200)
        seeker.to_frame(y + 50)
        log = seeker.log_until(lambda text: "Replay out of step:" in text)
        info = seeker.game.info()
        assert info["replay"] == "parted" and info["replay_frame"] == y, info
        wanted = (f"the play parted at frame {y}, at or below the highest frame it had matched (", "): the jump caused it (it "
                  f"loaded the checkpoint at frame {back['from']})")
        assert all(part in log for part in wanted), log[-800:]
        assert (f"From frame {y} the game no longer matches the recording, after a jump, which did not resume it exactly. Play the "
                "replay again from its start to see it exactly.") in log, log[-800:]
    finally:
        seeker.close()
    seeker = Seeker(work, "seek-unverified", file, {"MEMORIES_REPLAY_CHECK_EVERY": "0"})
    try:
        seeker.to_frame(2000)
        landed = seeker.game.seek(1200)
        assert 1200 <= landed["frame"] <= 1205, landed
        seeker.game.seek(1300)
        log = seeker.log_until(lambda text: "the jumps are not verified" in text)
        assert log.count("replay: seek: the jumps are not verified (MEMORIES_REPLAY_CHECK_EVERY=0)") == 1, log[-800:]
    finally:
        seeker.close()
    print(f"replay_seek_test: D7: a part above the mark (frame {x}, the mark under it) and one at or below it (frame {y}, the mark "
          f"{mark}) say \"after a jump\", the second naming the checkpoint at frame {back['from']}; with the check off a jump says "
          f"the jumps are not verified")


def the_budget_across_a_duel(work: Path, file: Path) -> None:
    """§3 case 8: MEMORIES_REPLAY_CHECKPOINT_MB=16 over the longest file (the battle file, 20,499 frames): the checkpoints are
    thinned, the first and the newest are kept, and the seeks back across the battle and forward again still match."""
    crossed = across_a_duel(work, file, "seek-budget", env={"MEMORIES_REPLAY_CHECKPOINT_MB": "16"})
    summary = crossed["summary"]
    assert summary.budget == 16 and summary.thinned > 0, summary.summary
    assert summary.first == summary.points[0][1] and summary.newest == summary.points[-1][1], \
        (summary.summary, summary.points[:1], summary.points[-1:])
    assert summary.unique <= 16 or summary.kept == 2, summary.summary
    print(f"replay_seek_test: case 8: at 16 MiB, {summary.thinned} of {summary.taken} checkpoints thinned, {summary.kept} kept "
          f"({summary.unique:.1f} MiB, the play's files counted), the first and the newest among them; {describe(crossed['back'])}; "
          f"{describe(crossed['forward'])}; the end as recorded")


def back_before_a_part(work: Path, file: Path) -> None:
    """A seek back before the frame a play parted at clears the part and checks again (D7): the file's H line of one frame X is
    changed, so the play parts at X (`info` says `replay parted X`); a seek back to before X plays again (`replay playing`) and
    parts at X again, the log saying each part and the notice told once. Also the control that the check is on after a seek:
    a load that left it off would not part the second time."""
    hashes = player.hashes_of(file)
    x = [frame for _, frame, _ in hashes if frame > 1500][0]
    altered = player.with_hashes_changed(file, work / "parted.yfmreplay", lambda frame: frame == x)
    seeker = Seeker(work, "seek-parted", altered)
    try:
        seeker.to_frame(x + 100)
        info = seeker.game.info()
        assert info["replay"] == "parted" and info["replay_frame"] == x, info
        landed = seeker.game.seek(x - 200)
        assert x - 200 <= landed["frame"] <= x - 195, landed
        assert seeker.game.command("info").endswith(" replay playing"), seeker.game.command("info")
        seeker.offset = seeker.game.info()["frame"] - landed["frame"]
        seeker.to_frame(x + 100)
        info = seeker.game.info()
        assert info["replay"] == "parted" and info["replay_frame"] == x, info
        log = seeker.log_until(lambda text: len(player.OUT_OF_STEP.findall(text)) >= 2)
        parts = [int(frame) for _, frame, _, _ in player.OUT_OF_STEP.findall(log)]
        assert parts == [x, x], f"the parts were at {parts}, the changed line at {x}"
        assert log.count("Replay out of step:") == 1, f"the notice was told {log.count('Replay out of step:')} times"
        print(f"replay_seek_test: parted at frame {x}, a seek back before it plays again and parts there again, the notice told once")
    finally:
        seeker.close()


def checkpoints_wait_out_the_movie(work: Path) -> None:
    """s2b-notes.md: a play from here skips the mode byte's wait (it has no logos to wait out), so the movie's own test
    (LibDs_MovieStreaming) is all that keeps a checkpoint out of the opening movie. A recording from here started inside the
    movie (the opening plays from about frame 316 to 600), played with a checkpoint at every point: none but the start
    state is taken until the movie is over, then one at every point, and the play is as recorded."""
    file = work / "movie.yfmreplay"
    game = yfm_control.Game(EXE, out=work / "movie", env={"MEMORIES_USER_DIR": str(work / "movie-player"), "SDL_AUDIODRIVER": "dummy"},
                            settings={"mod.3d-monsters": 0, "mod.hand-camera": 0})
    try:
        game.wait_until(lambda g: g.info()["frame"] >= 400, 3000, every=20, what="frame 400")
        for _ in range(40):
            try:
                game.command(f"record {file}")
                break
            except yfm_control.ControlError as refused:
                assert "state point" in str(refused), refused
                game.step(1)
        else:
            raise AssertionError("the movie: no recording could start inside the opening movie (not at a state point at any "
                                 "of 40 points)")
        started = game.info()["frame"]
        game.step(900)
        game.command("record stop")
        game.quit()
    finally:
        game.close()
    text = player.run_game(player.environment(work / "movie-1-user", player.settings_for(), MEMORIES_PLAY=str(file),
                                              MEMORIES_REPLAY_CHECKPOINT_EVERY="1", MEMORIES_TRACE="state"), work / "movie-1.log")
    result = Play(text, 1)
    assert result.done == "all as recorded", (f"the movie: the play of a recording started in the movie (frame {started}) is "
                                              f"not as recorded ({result.done})")
    after = [frame for _, vblank, frame, _ in result.points if vblank > 0]
    assert after, result.points[:3]
    gap = after[0]
    # The movie plays to about frame 600 of the process (frame 619 measured on the Windows and Linux i686 games): a checkpoint well
    # before that is one taken inside it.
    assert started < 600 and started + gap >= 560, (f"recorded from frame {started}: the first checkpoint after the start "
                                                    f"state is at frame {gap} of the play, {started + gap} of the process")
    assert all(b - a <= 10 for a, b in zip(after, after[1:])), f"points after the movie were skipped: {after[:12]}"
    print(f"replay_seek_test: a play from here started in the opening movie (frame {started}): no checkpoint until frame {gap} "
          f"of the play, then at every point; as recorded")


def main() -> int:
    if not EXE.is_file() or not player.DISC or not Path(player.DISC).is_file():
        print("replay_seek_test: skipped (needs the game and MEMORIES_DISC)")
        return SKIP
    work = Path(tempfile.mkdtemp(prefix="replay-seek-", dir=os.environ.get("PLAYER_REPLAY_TMP")))
    try:
        # From boot, to the first duel.
        boot = player.record_from_boot_item(work, "ck-boot", dict(player.SHIPPED_OFF), presses=player.names_presses(),
                                            frames=player.NAMES_FRAMES)
        on = gate(work, "from boot", boot, True)
        assert any(mode & 0x1F == DUEL for _, _, _, mode in on.points), f"no checkpoint was taken in a duel: {on.points[-3:]}"
        the_control_channel(work, boot)
        a_plain_play_takes_none(work, boot)
        # The seek: cases 2 and 3, paused, the refusals.
        measured = seek_back_and_forward(work, boot)
        seek_while_paused(work, boot)
        a_host_action_cuts_a_seek_short(work, boot)
        refusals(work, boot)
        back_before_a_part(work, boot)
        a_part_after_a_jump(work, boot)
        # Case 6 from boot: before the first checkpoint, the play restarts (and on Windows, once more with no crash monitor:
        # the restart is then a new process, which the client owns).
        restart_before_the_first_checkpoint(work, boot)
        if os.name == "nt":
            restart_before_the_first_checkpoint(work, boot, no_monitor=True)
        checkpoints_wait_out_the_movie(work)
        a_scripts_answer_after_a_jump(work)
        # From here (F8), through a save at the shop.
        here = player.record_at_run_time(work)
        longest = gate(work, "from here", here, False)
        the_budget(work, here, longest)
        # Case 4: back across that save, the play's files put back.
        across_a_save(work, here)
        the_deck_slot_list(work)
        # Cases 5 and 6 from here, and back from the end, on the F6 replay; case 5's P lines.
        across_a_deck_slot_line_and_back_from_the_end(work, work / "decks.yfmreplay")
        across_settings_lines(work)
        # The hard gate: across a duel's battle, with no mod.
        battle = player.record_from_boot_item(work, "ck-battle", dict(player.SHIPPED_OFF), presses=animated_battle_inputs(),
                                              frames=BATTLE_FRAMES)
        crossed = across_a_duel(work, battle, "seek-battle")
        summary = crossed["summary"]
        the_budget_across_a_duel(work, battle)
        print(f"replay_seek_test: across a duel: {describe(crossed['back'])}; {describe(crossed['forward'])}; the end as recorded")
        print(f"replay_seek_test: measured: back {measured['back']['frame']} from 2500 in {measured['back']['ms']:.0f} ms (the load: "
              f"assembled {measured['back']['assemble_ms']:.2f} ms, checks {measured['back']['checks_ms']:.2f} ms, applied "
              f"{measured['back']['apply_ms']:.2f} ms); forward over visited ground in {measured['visited']['ms']:.0f} ms; forward "
              f"{measured['fresh']['ran']} frames on new ground (no load) in "
              f"{measured['fresh']['ms']:.0f} ms; over the {summary.frames}-frame battle play at EVERY={summary.summary[8]}: "
              f"{summary.kept} checkpoints, {summary.unique:.1f} MiB unique, {summary.median_ms:.2f} ms median and "
              f"{summary.longest_ms:.2f} ms longest on the game's thread")
        mod_files = []
        # Each code mod's own set, recorded from boot (see the module's note: the fixtures hold C lines).
        for fixture in sorted(FIXTURES.glob("mod-*")):
            assert (fixture / "recording.txt").read_text(encoding="utf-8").count("\nC ") >= 1, \
                f"{fixture.name} no longer has a C line: play the fixture itself, packed with replay.py's packer"
            settings = {**player.SHIPPED_OFF, **mod_settings(fixture)}
            file = player.record_from_boot_item(work, f"ck-{fixture.name}", settings, presses=animated_battle_inputs(),
                                                frames=BATTLE_FRAMES)
            mod_files.append((fixture.name, file))
            wanted = sorted(json.loads((fixture / "replay.json").read_text(encoding="utf-8"))["header"]["mods"])
            recorded = sorted(player.facts(player.recording_lines(file), "mods").get("mods", "").split())
            assert recorded == wanted, f"{fixture.name}: the replay was recorded with the mods {recorded}, the fixture's are {wanted}"
            on = gate(work, fixture.name, file, True)
            in_duel = sum(1 for _, _, _, mode in on.points if mode & 0x1F == DUEL)
            assert in_duel >= 100 and on.frames > BATTLE_FRAMES - 600, \
                f"{fixture.name}: {in_duel} checkpoints in the duel over {on.frames} frames: the play did not reach the battle"
            # The mods were on in the play too, with the fixture's options (the replay turns them on for the viewer).
            played = player.facts(on.played, "mods", "mod-settings")
            assert sorted(played["mods"].split()) == wanted, f"{fixture.name}: the play ran with {played['mods']}, not {wanted}"
            options = {key: value for key, value in mod_settings(fixture).items() if key.count(".") > 1}
            for key, value in options.items():
                assert f"{key}={value}" in played.get("mod-settings", "").split(), f"{fixture.name}: {key} did not reach the play: {played}"
        # §3 case 9, a gate: the same seeks on each mod's set.
        each_code_mod(work, mod_files)
    except BaseException:
        print(f"replay_seek_test: kept {str(work).encode('ascii', 'backslashreplace').decode()}")   # the console may not take the path
        raise
    shutil.rmtree(work, ignore_errors=True)
    print("replay_seek_test: passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
