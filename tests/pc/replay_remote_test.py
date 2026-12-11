#!/usr/bin/env python3
"""The replay remote (notes/replays.md, "Jumping in a replay"; src/pc/debug/replay_remote.c): while a player's replay plays,
the viewer's pad drives the play. CTest's (pc_replay_remote), as CI has no disc: skipped (77) without the game (YFM_EXECUTABLE,
else tmp/pc/game32/memories-pc[.exe]) or the disc (MEMORIES_DISC). Headless, on the virtual clock, with SDL's dummy sound,
through MEMORIES_PLAY, the pad pressed by MEMORIES_REPLAY_REMOTE_AT (a headless game has no devices; the window's pad, its
repeat and the strip are pc_replay_remote_unit's and the windowed check's).

  1. Jumps with no client: Left (10 s back: a checkpoint loads), R1 (60 s forward into new ground: a run, no load), L1 and Right
     on the battle file: each lands at the first point at or after the frame the play's own clock (its H lines' VBlank and
     frame) gives for the VBlank asked, and the play then matches every H line to its end (the game's check, "all as
     recorded").
  2. L2 with no client and no MEMORIES_CONTROL: the play restarts from boot, the new game (which does not press
     MEMORIES_REPLAY_REMOTE_AT again) never waits for a client, and plays to its end as recorded.
     A Left whose target is before the first checkpoint, with no client: the restart carries the jump (replays/next.txt's
     `seek` line), and the new game lands there by itself and plays on to its end as recorded.
  3. L2 with a client (yfm_control.Game): the client sees the connection end, Game.follow_restart() connects to the new game
     (on Windows with the crash monitor, and without it: then the new game is a new process the Game owns), and the play goes
     to its end as recorded.
  4. Presses during a running jump: a Right during the R1's run moves its target (no landing in between, never "cut short");
     a Right during a Left's run from a checkpoint waits for the landing and is applied after it; two presses at once are one
     jump. The end as recorded. A press during a control client's jump waits until the client has been answered where
     its own jump landed.
  5. A press at a frame that is not a state point (a VSync called from native code; the base game has none, which the trace's
     gaps show, so MEMORIES_REPLAY_REMOTE_NOT_POINT makes some) waits for the next point and is applied there.
  6. The refusals: with the checkpoints off, and with the play also recorded, Left/Right/L1/L2 are refused with one notice a
     play (and a log line each); Start, Select and Cross still work; the plays end as recorded.

The text of the game's log is read as UTF-8, and no path is matched by a pattern: the work folder may hold spaces and letters
that are not ASCII (win_unicode_ctest.py)."""
from __future__ import annotations

import os
import re
import shutil
import signal
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import player_replay_test as player  # noqa: E402
import replay_seek_test as seeking  # noqa: E402
import yfm_control  # noqa: E402  (player put tools/pc on the path)
from gameplay_inputs import animated_battle_inputs  # noqa: E402

EXE, SKIP = player.EXE, player.SKIP
PRESSED = re.compile(r"replay: remote: (\w+) pressed \(([^)]*)\) at frame (\d+) VBlank (\d+)")
QUEUED = re.compile(r"replay: remote: (\w+) at frame (\d+): (?:to the start,|to) VBlank (\d+) \((\d+) press(?:es)? queued\)")
APPLIED = re.compile(r"replay: remote: (\w+) \(queued at frame (\d+), (\d+) press(?:es)?\) applied at frame (\d+): a jump to "
                     r"frame (\d+) \(VBlank (\d+)\)")
RETARGET = re.compile(r"replay: seek to frame (\d+): its target moves to frame (\d+)")
REFUSED = re.compile(r"replay: remote: (\w+) refused: ")
WAITS = re.compile(r"replay: remote: frame (\d+) is not a state point: the jump waits for one")
GAP = re.compile(r"state point gap: (\d+) VBlanks, to VBlank (\d+)")
OFF_NOTICE = "Replay jump: Jumps are off in this play: it keeps no checkpoints"
RECORDED_NOTICE = "Replay jump: Jumps are off in this play: it is also being recorded"
SHORT, LONG = 600, 3600


class Clock:
    """The play's clock from its recording's H lines, as the game reads it (replay_remote.c, ReplayRemote_FrameAt)."""

    def __init__(self, file: Path):
        self.pairs = [(vblank, frame) for vblank, frame, _ in player.hashes_of(file)]
        self.vblank_of = {frame: vblank for vblank, frame in self.pairs}
        self.end_vblank, self.end_frame = self.pairs[-1]

    def frame_at(self, vblank: int) -> int:
        for v, f in self.pairs:
            if v >= vblank:
                return f
        return self.pairs[-1][1] + vblank - self.pairs[-1][0]


def run_play(work: Path, tag: str, file: Path, extra: dict) -> str:
    """The file played to its end through MEMORIES_PLAY, with no client (the end ends the game), `extra` in the environment."""
    env = player.environment(work / f"{tag}-user", player.settings_for(), MEMORIES_PLAY=str(file), MEMORIES_TRACE="state",
                             **extra)
    if not seeking.DEFAULT_EVERY and "MEMORIES_REPLAY_CHECKPOINT_EVERY" not in extra:
        env["MEMORIES_REPLAY_CHECKPOINT_EVERY"] = "600"
    return player.run_game(env, work / f"{tag}.log", timeout=1800)


def as_recorded(text: str, tag: str, least: int = 1000) -> int:
    done = player.CHECKED.findall(text)
    assert done, f"{tag}: the play said nothing of its check"
    assert done[-1][1] == "all as recorded", f"{tag}: the end says {done[-1][1]}"
    assert int(done[-1][0]) >= least, f"{tag}: the end checked only {done[-1][0]} frames"
    assert "out of step" not in text, f"{tag}: the play parted from its recording"
    assert "cut short" not in text, f"{tag}: a jump was cut short"
    return int(done[-1][0])


def landings(text: str) -> list[tuple[int, int]]:
    return [(int(m.group(1)), int(m.group(2))) for m in seeking.LANDED.finditer(text)]


def check_applied(text: str, clock: Clock, tag: str) -> list[dict]:
    """Each applied press: its target is the play's clock's frame for the VBlank asked, and a landing follows at the first
    point at or after it (within the 5 VBlanks of the longest gap between two points), on an H line of the recording."""
    out = []
    for m in APPLIED.finditer(text):
        target, goal = int(m.group(5)), int(m.group(6))
        assert target == clock.frame_at(goal), f"{tag}: VBlank {goal} is frame {clock.frame_at(goal)}, the jump went to {target}"
        after = seeking.LANDED.search(text, m.end())
        assert after, f"{tag}: no landing after {m.group(0)}"
        moved = [int(r.group(2)) for r in RETARGET.finditer(text, m.end(), after.start())]
        if moved:   # a press while it ran moved its target (a run on with no load)
            target = moved[-1]
        frame, vblank = int(after.group(1)), int(after.group(2))
        assert target <= frame <= target + 5 or frame == clock.end_frame, (tag, m.group(0), after.group(0))
        assert clock.vblank_of.get(frame) == vblank, f"{tag}: landed at frame {frame} VBlank {vblank}, not an H line's"
        out.append({"button": m.group(1), "presses": int(m.group(3)), "applied": int(m.group(4)), "target": target,
                    "goal": goal, "landed": frame, "load": " loaded the checkpoint" in after.group(0),
                    "line": after.group(0)})
    return out


def pressed(text: str) -> list[tuple[str, int, int]]:
    return [(m.group(1), int(m.group(3)), int(m.group(4))) for m in PRESSED.finditer(text)]


def jumps(work: Path, battle: Path) -> None:
    """Case 1: Left, R1, L1, Right with no client, on the battle file."""
    clock = Clock(battle)
    tag = "remote-jumps"
    text = run_play(work, tag, battle, {"MEMORIES_REPLAY_REMOTE_AT": "3000:left,3200:r1,9000:l1,9100:right"})
    presses = pressed(text)
    assert [p[0] for p in presses] == ["Left", "R1", "L1", "Right"], presses
    applied = check_applied(text, clock, tag)
    assert [a["button"] for a in applied] == ["Left", "R1", "L1", "Right"], applied
    for (button, _, vblank), a in zip(presses, applied):
        step = {"Left": -SHORT, "Right": SHORT, "L1": -LONG, "R1": LONG}[button]
        assert a["goal"] == max(0, min(vblank + step, clock.end_vblank)), (button, vblank, a)
    assert applied[0]["load"], f"{tag}: the Left did not load a checkpoint: {applied[0]['line']}"
    assert not applied[1]["load"], f"{tag}: the R1 into new ground loaded: {applied[1]['line']}"
    assert applied[2]["load"], f"{tag}: the L1 did not load a checkpoint: {applied[2]['line']}"
    count = as_recorded(text, tag)
    print(f"replay_remote_test: jumps: " + "; ".join(f"{a['button']} to {a['target']} landed {a['landed']}"
                                                    f"{' (a load)' if a['load'] else ''}" for a in applied) +
          f"; {count} frames checked, all as recorded")


def to_the_start_alone(work: Path, boot: Path) -> None:
    """Case 2: L2 with no client and no MEMORIES_CONTROL: the restart lands and plays on, waiting for nobody."""
    tag = "remote-start"
    text = run_play(work, tag, boot, {"MEMORIES_REPLAY_REMOTE_AT": "2000:l2"})
    assert "replay: remote: L2: the play restarts from boot" in text, f"{tag}: no restart; see {work / (tag + '.log')}"
    assert "the play restarts from boot" in text.split("replay: remote: L2: the play restarts from boot", 1)[1], text[-800:]
    assert "is not pressed in a game started by a restart" in text, f"{tag}: the restarted game pressed again"
    assert "Waiting for a control client" not in text and "control: listening" not in text, f"{tag}: a channel was opened"
    assert text.count("replay: remote: L2 pressed") == 1, f"{tag}: L2 was pressed {text.count('replay: remote: L2 pressed')} times"
    assert not (work / f"{tag}-user" / "replays/next.txt").exists(), f"{tag}: the marker was left"
    count = as_recorded(text, tag)
    print(f"replay_remote_test: L2 with no client: the play restarted from boot and played to its end ({count} frames, all as "
          f"recorded); the new game pressed nothing again and opened no channel")


def a_jump_before_the_first_checkpoint(work: Path, boot: Path) -> None:
    """Case 2b: a Left whose target is before the first checkpoint of a play from boot, with no client and no
    MEMORIES_CONTROL: the play restarts from boot with the jump in replays/next.txt, the new game runs to the target
    and lands there (seek_after_restart), waiting for nobody, and plays to its end as recorded."""
    clock = Clock(boot)
    tag = "remote-restart-jump"
    text = run_play(work, tag, boot, {"MEMORIES_REPLAY_REMOTE_AT": "1000:left"})
    taken = seeking.TAKEN.search(text)
    assert taken and int(taken.group(3)) > 500, f"{tag}: the first checkpoint: {taken.group(0) if taken else None}"
    applied = APPLIED.search(text)
    assert applied, f"{tag}: the Left was not applied; see {work / (tag + '.log')}"
    target, goal = int(applied.group(5)), int(applied.group(6))
    assert target == clock.frame_at(goal) and target < int(taken.group(3)), (applied.group(0), taken.group(0))
    assert f"replay: remote: Left: frame {target} is before the first checkpoint: the play restarts from boot" in text, \
        f"{tag}: no restart for the jump"
    assert f"replays/next.txt asks for frame {target} of the replay" in text, f"{tag}: the new game did not take the jump"
    landed = seeking.LANDED.search(text, applied.end())
    assert landed and landed.group(11) is not None and target <= int(landed.group(1)) <= target + 5, \
        f"{tag}: no landing of the restart's jump: {landed.group(0) if landed else None}"
    assert "Waiting for a control client" not in text and "control: listening" not in text, f"{tag}: a channel was opened"
    count = as_recorded(text, tag)
    print(f"replay_remote_test: a Left before the first checkpoint ({taken.group(3)}) with no client: the play restarted for "
          f"frame {target} and landed at {landed.group(1)} by itself; {count} frames checked, all as recorded")


def to_the_start_with_a_client(work: Path, boot: Path, no_monitor: bool = False) -> None:
    """Case 3: L2 with a client: the connection ends, Game.follow_restart() reaches the new game, the play ends as recorded."""
    tag = "remote-start-client" + ("-no-monitor" if no_monitor else "")
    env = {"MEMORIES_REPLAY_REMOTE_AT": "1500:l2"}
    if no_monitor:
        env["MEMORIES_NO_MONITOR"] = "1"
    seeker = seeking.Seeker(work, tag, boot, env)
    root = seeker.game.process.pid
    try:
        try:
            while True:
                seeker.game.step(100)
        except (yfm_control.ControlError, OSError) as ended:
            said = str(ended)
        info = seeker.game.follow_restart(timeout=120)
        seeker.offset = None
        # The old game's lines reach the file a little after the channel (on Linux the restart is an exec, with no monitor
        # to relay them): waited for, never read once.
        log = seeker.log_until(lambda text: "replay: remote: L2: the play restarts from boot" in text and
                               "the play restarts (the replay remote)" in text, timeout=60)
        assert "replay: remote: L2: the play restarts from boot" in log, f"{tag}: no restart ({said}); see {seeker.game.log_path}"
        assert "the play restarts (the replay remote)" in log, f"{tag}: the client was not let go as a restart's"
        assert info["frame"] < 1500, f"{tag}: the new game is at frame {info['frame']}: not a play from boot"
        if no_monitor and os.name == "nt":
            assert seeker.game.process.pid != root, f"{tag}: the Game does not own the new process"
        done = seeker.run_to_end()
        assert done == "all as recorded", f"{tag}: the end says {done}"
        print(f"replay_remote_test: L2 with a client{' (no monitor)' if no_monitor else ''}: the connection ended, "
              f"follow_restart found the new game at frame {info['frame']}, the end as recorded")
    finally:
        seeker.close()
        deadline = time.monotonic() + 30
        while yfm_control.descendants(root, EXE.name) and time.monotonic() < deadline:
            time.sleep(0.2)
        left = yfm_control.descendants(root, EXE.name)
        for pid in left:
            try:
                os.kill(pid, signal.SIGTERM)
            except OSError:
                pass
        assert not left, f"{tag}: quit left the game running (pids {sorted(left)})"


def a_press_during_a_client_jump(work: Path, boot: Path) -> None:
    """Case 4b: a press while a control client's jump runs waits for that jump to land and be answered: the client gets the
    landing it asked for (not the remote's), and the press is applied after it."""
    clock = Clock(boot)
    tag = "remote-client-jump"
    seeker = seeking.Seeker(work, tag, boot, {"MEMORIES_REPLAY_REMOTE_AT": "1700:right"})
    try:
        seeker.to_frame(1200)
        landed = seeker.seek(2400, compare=0)   # asserts the answer is 2400 (to 2405): the client's own landing
        seeker.game.step(1)   # the client holds the game at the landing's point; the press is applied as it runs on
        said = seeker.log_until(lambda text: APPLIED.search(text) and seeking.LANDED.search(text, APPLIED.search(text).end()))
        applied = APPLIED.search(said)
        assert applied and applied.group(1) == "Right", f"{tag}: the Right was not applied; see {seeker.game.log_path}"
        client = seeking.LANDED.search(said)
        assert client.start() < applied.start(), f"{tag}: the press was applied before the client's jump landed"
        assert int(applied.group(5)) == clock.frame_at(int(applied.group(6))), applied.group(0)
        done = seeker.run_to_end()
        assert done == "all as recorded", f"{tag}: the end says {done}"
        print(f"replay_remote_test: a Right during a client's jump: the client was answered at frame {landed['frame']}, then "
              f"the Right was applied at frame {applied.group(4)}; the end as recorded")
    finally:
        seeker.close()


def presses_during_a_jump(work: Path, battle: Path) -> None:
    """Case 4: a Right during R1's run moves its target; a Right during a Left's run from a checkpoint waits for its landing;
    two presses at once are one jump."""
    clock = Clock(battle)
    tag = "remote-coalesce"
    # 1:right after an entry fires at the very next frame: inside the run the entry before it began.
    text = run_play(work, tag, battle, {"MEMORIES_REPLAY_REMOTE_AT": "3000:r1,1:right,9000:left,1:right,12000:l1,12000:left"})
    moved = RETARGET.findall(text)
    assert moved, f"{tag}: the Right during the R1's run did not move its target; see {work / (tag + '.log')}"
    applied = check_applied(text, clock, tag)
    lands = landings(text)
    # The R1 and its Right: one jump, one landing, at the frame of the R1's VBlank + 3600 + 600.
    r1 = next(p for p in pressed(text) if p[0] == "R1")
    # The Right adds to the running jump's target, its frame's VBlank (replay_remote.c, queue_jump).
    first = clock.frame_at(min(r1[2] + LONG, clock.end_vblank))
    want = clock.frame_at(min(clock.vblank_of[first] + SHORT, clock.end_vblank))
    assert int(moved[0][1]) == want, f"{tag}: the target moved to {moved[0][1]}, not {want}"
    assert applied[0]["button"] == "R1" and want <= lands[0][0] <= want + 5, (applied[0], lands[0])
    # The Left and the Right during its run: two landings, the second applied after the first, back where it was asked
    # from (VBlank - 600 + 600).
    left_at = [a for a in applied if a["button"] in ("Left", "Right")]
    assert len(left_at) >= 2 and left_at[0]["button"] == "Left" and left_at[1]["button"] == "Right", left_at
    assert left_at[0]["load"], f"{tag}: the Left did not load: {left_at[0]['line']}"
    left_press = next(p for p in pressed(text) if p[0] == "Left")
    assert left_at[1]["goal"] == min(left_at[0]["goal"] + SHORT, clock.end_vblank) or \
        left_at[1]["goal"] == min(clock.vblank_of[left_at[0]["target"]] + SHORT, clock.end_vblank), (left_press, left_at)
    # L1 and Left at the same frame: one jump of 4200 VBlanks, two presses in it.
    both = [a for a in applied if a["presses"] == 2]
    assert both and both[0]["button"] == "Left", f"{tag}: the two presses at frame 12000 were not one jump: {applied}"
    count = as_recorded(text, tag)
    print(f"replay_remote_test: presses during a jump: R1's target moved to {want} (one landing at {lands[0][0]}); a Right "
          f"during a Left's run waited and was applied at frame {left_at[1]['applied']}; L1 and Left at once were one jump to "
          f"{both[0]['target']}; {count} frames checked, all as recorded")


def a_press_between_state_points(work: Path, boot: Path, gaps_from: str) -> None:
    """Case 5: a press at a frame that is not a state point waits for the next one, and is applied there.

    The base game has no point that is not a state point in its plays: every gap MEMORIES_TRACE=state shows between two
    state points is one frame that took several VBlanks (no H line inside it), which this checks first. So the frames
    2000-2003 are taken as none by MEMORIES_REPLAY_REMOTE_NOT_POINT, as a VSync a code mod's loop calls would be."""
    clock = Clock(boot)
    for m in GAP.finditer(gaps_from):
        length, end = int(m.group(1)), int(m.group(2))
        inside = [f for v, f in clock.pairs if end - length < v < end]
        assert not inside, f"the gap to VBlank {end} has points inside it ({inside}): the test could press there instead"
    first, last = 2000, 2003
    tag = "remote-gap"
    text = run_play(work, tag, boot, {"MEMORIES_REPLAY_REMOTE_AT": f"{first}:right",
                                      "MEMORIES_REPLAY_REMOTE_NOT_POINT": f"{first}-{last}"})
    waits = WAITS.search(text)
    assert waits and int(waits.group(1)) == first, f"{tag}: the press at frame {first} did not wait; see {work / (tag + '.log')}"
    applied = check_applied(text, clock, tag)
    assert applied and applied[0]["applied"] == last + 1, (waits.group(0), applied)
    count = as_recorded(text, tag)
    print(f"replay_remote_test: a press at frame {first}, not a state point until {last}, waited and was applied at frame "
          f"{applied[0]['applied']}, landing at {applied[0]['landed']}; {count} frames checked, all as recorded")


def refusals(work: Path, boot: Path) -> None:
    """Case 6: with the checkpoints off, and with the play also recorded: one notice a play, a line a press; Start, Select
    and Cross still work."""
    others = "1300:start,1310:select,1320:cross,1330:start"
    tag = "remote-off"
    text = run_play(work, tag, boot, {"MEMORIES_REPLAY_CHECKPOINT_EVERY": "0",
                                      "MEMORIES_REPLAY_REMOTE_AT": f"{others},1500:left,1600:right,1700:l1"})
    assert text.count(OFF_NOTICE) == 1, f"{tag}: the notice came {text.count(OFF_NOTICE)} times; see {work / (tag + '.log')}"
    assert [m.group(1) for m in REFUSED.finditer(text)] == ["Left", "Right", "L1"], REFUSED.findall(text)
    assert [p[0] for p in pressed(text)][:4] == ["Start", "Select", "Cross", "Start"], pressed(text)
    as_recorded(text, tag)
    tag = "remote-recorded"
    played = work / f"{tag}-played.txt"
    text = run_play(work, tag, boot, {"MEMORIES_RECORD": str(played), "MEMORIES_REPLAY_REMOTE_AT": f"{others},1500:left,1600:l2"})
    assert text.count(RECORDED_NOTICE) == 1, f"{tag}: the notice came {text.count(RECORDED_NOTICE)} times"
    assert [m.group(1) for m in REFUSED.finditer(text)] == ["Left", "L2"], REFUSED.findall(text)
    as_recorded(text, tag)
    print("replay_remote_test: refusals: the checkpoints off and the play recorded each told once (a line a press); Start, "
          "Select and Cross worked; both plays as recorded")


def main() -> int:
    if not EXE.is_file() or not player.DISC or not Path(player.DISC).is_file():
        print("replay_remote_test: skipped (needs the game and MEMORIES_DISC)")
        return SKIP
    work = Path(tempfile.mkdtemp(prefix="replay-remote-", dir=os.environ.get("PLAYER_REPLAY_TMP")))
    try:
        boot = player.record_from_boot_item(work, "ck-boot", dict(player.SHIPPED_OFF), presses=player.names_presses(),
                                            frames=player.NAMES_FRAMES)
        refusals(work, boot)
        gaps = (work / "remote-off.log").read_text(encoding="utf-8", errors="replace")
        a_press_between_state_points(work, boot, gaps)
        to_the_start_alone(work, boot)
        a_jump_before_the_first_checkpoint(work, boot)
        to_the_start_with_a_client(work, boot)
        a_press_during_a_client_jump(work, boot)
        if os.name == "nt":
            to_the_start_with_a_client(work, boot, no_monitor=True)
        battle = player.record_from_boot_item(work, "ck-battle", dict(player.SHIPPED_OFF), presses=animated_battle_inputs(),
                                              frames=seeking.BATTLE_FRAMES)
        jumps(work, battle)
        presses_during_a_jump(work, battle)
    except BaseException:
        print(f"replay_remote_test: kept {str(work).encode('ascii', 'backslashreplace').decode()}")
        raise
    shutil.rmtree(work, ignore_errors=True)
    print("replay_remote_test: passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
