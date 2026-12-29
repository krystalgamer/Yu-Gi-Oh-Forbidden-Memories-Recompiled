#!/usr/bin/env python3
"""The player's replays against the game (notes/replays.md): CTest's, as CI
has no disc to run tools/pc/replay.py with and tests/pc/replays holds no
state. Skipped (77) without the game (YFM_EXECUTABLE, else
tmp/pc/game32/memories-pc[.exe]) or the disc (MEMORIES_DISC).

Headless, on the virtual clock, with SDL's dummy sound:

  1. A recording made from boot plays back with every frame hash the same.
  2. A recording started and stopped at run time (the control channel's
     `record`, as Game > Record replay does) is a .yfmreplay with its start
     state, the player's progress, an E line and no C line; a second
     `record` is refused while it runs, and `record stop` when none does.
     Along the way the game saves at the shop (gameplay_inputs.py's save).
  3. That replay plays back with every frame hash the same, and the save it
     makes goes to the scratch progress: the player's own saves hash the same
     before and after.
  4. The same replay with a C line in it is refused: nothing plays. So is one
     whose start state does not load (damaged here): no frame is played onto
     the game booting without it.
  5. Game > Record replay from boot... (the control channel's `record_boot`,
     which does what the menu's item does after its question): the game
     restarts and records from its first frame. The .yfmreplay has no start
     state at all (replay.json says the start is boot) and still carries the
     player's progress; the channel refuses it while a recording runs and for
     a name that is not a .yfmreplay. Its play, through MEMORIES_PLAY, has
     every frame hash as recorded and leaves the player's saves as they were.
  6. A leftover marker is no order: replays/next-record.txt and next.txt of
     the older format (no time) or made long ago are dropped and removed, and
     nothing records or plays from them.
  7. The .yfmreplay is packed on a thread of its own (notes/replays.md,
     "Packing"). A recording that a host action ends (a control client's
     `load`, which a player's replay cannot hold, as F8 ends one), whose
     game is then asked to quit at once, is a whole file after the game
     exits; so is one stopped and followed at once by a new recording, to
     the same name and to another. Each pack's thread is held for 3 s
     (MEMORIES_REPLAY_PACK_HOLD_MS), so that these do not depend on how fast
     the zip is made: a new recording to the name of a pack that runs is
     refused, whichever way the name is spelled, one to another name starts
     at once, and the quit waits through the recorder's own exit handler for
     the packs still held. The game's thread spends a few milliseconds at
     each stop (a generous absolute limit, and the log says no pack ran on
     it). `record stop` whose wait runs out (MEMORIES_REPLAY_PACK_WAIT_MS)
     answers "err ... still being packed" and the file appears when the
     pack ends.

  8. The deck slot screen the GAME opens (Build Deck with a forty-card deck,
     deck_slots on by default) plays from the file's pads and nothing else:
     a recording whose pads answer that screen plays back with every frame
     hash the same with nobody at the keys, and again while the viewer's own
     input (here MEMORIES_INPUT, a Cross pressed again and again) is pressing
     the whole time. The screen once
     read the live keys and mouse, which a play replaces for everything else
     (libetc.c run_vblank), and the viewer's Cross closed the list early.

  9. A replay plays with the settings it was recorded with (Recorder_Prepare,
     Settings_Override): recorded from boot with Card drops, Japanese buttons,
     Card browse, the wide picture and no deck slots (the card shop's menu
     shows that one), it plays frame for frame for a viewer whose settings
     have none of them, beats an environment variable of the viewer's with one
     line, leaves the viewer's settings.txt and progress byte for byte as they
     were, and the same pads on the viewer's settings are another game. A host
     action that ends the play gives the viewer's settings back, with no
     restart.
 10. A game or picture setting changed while recording does not end it: it is a `P` line (19); the volume
     writes nothing.
 11. audio_interpolation (a host setting) recorded at 0 and played at 1 gives
     every frame and the RAM at every checkpoint the same.
 12. The markers are taken in Recorder_Prepare with their rules: 100 s old is
     an order, 130 s old is dropped; the from-boot target's own folder is not
     swept as a leftover. A replay of the real-time clock, or of a newer
     format, is refused.
 13. A replay plays with the mods it was recorded with (Recorder_Prepare, Mods_ReplayBegin): recorded from boot
     with a data mod and a code mod on and one option changed, it plays for a viewer who has both off and the
     option at its default: they are on, with the option, the mod lines the play writes as it plays are the
     recording's, every frame is as recorded, and the viewer's settings.txt (after a save that really ran, during
     the play: MEMORIES_REPLAY_SAVE_AT), mods folder and mod-data/ are byte for byte as they were. The code mod's
     own file (open_data) is under replays/.playing/mod-data. The recording says how long the mods took to hash,
     under a millisecond.
 14. A look-only mod (a texture pack, named images) on in one run and off in the other is no difference: not
     told (strict included), not turned on or off, and the frames of the two recordings are the same.
 15. A missing mod that counts: one `differs` line, and the play goes on to its end; with
     MEMORIES_REPLAY_STRICT=1 the game refuses with exit status 3.
 16. A play that stops (a host action) with the game going on: the fixed settings go back, the replay's mods stay
     until a restart and the notice says so, and the viewer's settings.txt is as it was after saves during the
     play and after the stop.
 17. A file from before the mod lines (only `F mods:`) plays with those ids on and nothing compared.
 18. A texture pack is not look-only: the repo's x64-gate-textures duel replay has other guest RAM, not only other
     frame hashes, with the pack and without it. What an earlier play left in the replay's mod-data is gone at the
     next start, and after a play stops the saves and mod data are the replay's own copy, which the notice says is lost.

 19. Host actions in the file (notes/replays.md): Card drops, Use deck slots, the Japanese buttons and the aspect
     changed in the middle of a recording from boot are four `P` lines and no end; the play makes them at the same
     points, frame for frame (the card shop's menu has no DECK SLOTS entry after the change), leaves the viewer's
     settings.txt as it was and writes the lines again, and the same file without them parts. F6 at the Free Duel
     screen (MEMORIES_DECKS_AT, through the recorder's request) is an `A` line, the list opens at its point in the
     play, the viewer's own request is dropped, and without the line the play parts.
 20. Out of step: a play of an unchanged file says no word and "N frames checked: all as recorded"; one H line
     changed gives exactly one `out of step` line at that frame, `info` says `replay playing` before and
     `replay parted <frame>` after, and the play goes on to its end; MEMORIES_REPLAY_CHECK_EVERY=4 finds a line
     changed at a sampled frame there, does not look at one changed at another (and says how many it skipped), and
     finds a difference that stays at the next sampled frame. A play without the texture packs or images the
     recording had compares no hash and says why.

 21. A code mod's own folder is in the replay (notes/replays.md, "A mod's data"): recorded from boot with Yamyi
     Mods' name colors on and its ini changed (every card name red), the file carries mod-data/yamyi-mods/ and
     `F mod-data:`, and a viewer with another ini and the mod off plays it frame for frame, its own mod-data/ as
     it was, what a stranger's extra entries name left unpacked and what an earlier play left in replays/.playing
     gone; the same file without the entries parts where the first name is drawn. A mod whose manifest says
     "replay_data": false (a test-made copy of Yamyi Mods under another id, in the player's own mods folder) is
     marked `optout`, with no entry, one `differs: mod-data:` line at the start of a play and the reason in the
     out-of-step notice (and a refusal when strict). A folder over the caps (a file over 16 MB) is marked `big`
     the same way. After a play stops with the game going on the mod's first read is of the replay's folder (the test takes
     the replay's ini away: the default file the mod writes is under replays/.playing, and the viewer's mod-data/ is not made).
 22. The same from here (F8): a recording made after the mod read its ini carries it, and a viewer with another ini plays it
     frame for frame; the ini edited after the mod read it is `changed`, said at the recording and at the start of the play;
     a mod that wrote its default file and read it back is not `changed`. A hostile ini (long lines, binary, huge numbers)
     read by the recording game and by the play changes nothing: both reach their ends, frame for frame.
 23. A script's long work (yfm.work) under way as a recording begins, from boot and from here: the answer comes in the
     same frame of the play, a new process, though no state holds the work.

What this does not cover. MEMORIES_PLAY is the environment's way into the
same unpack, progress folder and playback that File > Play replay... reaches
through replays/next.txt (and the restart it makes); the test reaches it only
by the variable, headless, on the virtual clock. Not covered here: the menu
item and its question, a windowed game's clock (pacing, the pause at the end),
the audio FIFO and its device, the tower guards of a restart, and the notices.
A fresh marker's restart is covered for Record replay from boot... (item 5)
and not for Play replay...
"""
from __future__ import annotations

import hashlib
import importlib.util
import json
import os
import re
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time
import zipfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/pc"))
import replay  # noqa: E402
import yfm_control  # noqa: E402
from gameplay_inputs import inputs  # noqa: E402

SKIP = 77
EXE = Path(os.environ.get("YFM_EXECUTABLE") or yfm_control.EXECUTABLE)
DISC = os.environ.get("MEMORIES_DISC", "")
SETTINGS = "mod.3d-monsters=0\nmod.hand-camera=0\n"
HOLD_MS = 3000        # a pack's thread sleeps this long before it starts (MEMORIES_REPLAY_PACK_HOLD_MS)
STOP_LIMIT_MS = 50    # the game's thread at a stop: 0.6 ms measured; the zip it replaced took 108 ms there


def save_timeline() -> str:
    """tools/pc/test_arm64_save_load.py's: the campaign's opening, then a save at the shop."""
    opening = [part for part in inputs().split(",") if int(part.split(":")[0]) <= 4906]
    events = [(5600, "0040"), (5900, "0020"), (6200, "0020"), (6500, "4000")]
    events += [(f, "4000") for f in (6800, 7100, 7400, 7800, 8200, 8600)]
    events += [(f + 6, "0000") for f, _ in list(events)]
    return ",".join(opening + [f"{f}:{b}" for f, b in sorted(events)])


def environment(user: Path, settings_text: str = SETTINGS, **extra: str) -> dict[str, str]:
    env = {key: value for key, value in os.environ.items() if not key.startswith("MEMORIES_")}
    user.mkdir(parents=True, exist_ok=True)
    settings = user.parent / f"{user.name}-settings.txt"
    settings.write_text(settings_text, encoding="utf-8")
    env.update(MEMORIES_DISC=DISC, MEMORIES_HEADLESS="1", MEMORIES_DETERMINISTIC="1", SDL_AUDIODRIVER="dummy",
               MEMORIES_NO_GAMEPAD="1", MEMORIES_NO_UPDATE_CHECK="1", MEMORIES_WATCHDOG="0",
               MEMORIES_SHOW_HUD="0", MEMORIES_USER_DIR=str(user), MEMORIES_SETTINGS=str(settings))
    env.update(extra)
    return env


def run_game(env: dict[str, str], log: Path, timeout: float = 900) -> str:
    command, wine = yfm_control.launcher(EXE)
    with log.open("wb") as out:
        code = subprocess.run(command, cwd=ROOT, env={**env, **wine}, stdout=out, stderr=subprocess.STDOUT,
                              timeout=timeout).returncode
    text = log.read_text(encoding="utf-8", errors="replace")
    assert code == 0, f"the game ended with {code}; see {log}"
    return text


def checked(expected_folder: Path, actual: Path, what: str) -> int:
    """replay.py's check: every frame hash of the recording, in the play."""
    expected = replay.Replay(expected_folder)
    assert replay.check(expected, actual), f"{what}: the play differs (see above)"
    count = len(replay.parse(expected.file(expected.meta["recording"]))["H"])
    print(f"player_replay_test: {what}: {count} frames as recorded")
    return count


def progress_digest(user: Path) -> dict[str, str]:
    """The player's progress files (paths.h, Paths_IsProgress) by SHA-256."""
    found = {}
    for name in ("saves", "cards", "packs", "duelists", "decks", "tower", "memcard1.mcd", "memcard2.mcd"):
        path = user / name
        files = [path] if path.is_file() else sorted(p for p in path.rglob("*") if p.is_file()) if path.is_dir() else []
        for file in files:
            found[str(file.relative_to(user))] = hashlib.sha256(file.read_bytes()).hexdigest()
    return found


def from_boot(work: Path) -> None:
    recording, played = work / "boot.txt", work / "boot-played.txt"
    presses = "700:0008,706:0000,800:4000,806:0000,950:4000,956:0000"
    run_game(environment(work / "boot-user", MEMORIES_RECORD=str(recording), MEMORIES_INPUT=presses,
                         MEMORIES_DUMP_FRAME="1500", MEMORIES_DUMP_PATH=str(work / "boot.ppm")), work / "boot.log")
    folder = work / "boot-replay"
    replay.package_recording(folder, recording, None, 1, None, "player_replay_test")
    run_game(environment(work / "boot-play-user", MEMORIES_PLAY=str(recording), MEMORIES_RECORD=str(played)),
             work / "boot-play.log")
    assert checked(folder, played, "from boot") > 500


def deck_slots_from_the_game(work: Path) -> None:
    """Build Deck, entered with a forty-card deck, opens the deck slot list (DeckMenu_BuildDeckEntry) and holds
    the game there until the list is answered. The recording answers it with a control client's pad (Down)
    and then a Cross (MEMORIES_INPUT, the keyboard's part of the same pads): the list closes and Build Deck
    goes on. The play must give the list what the recording gave it and nothing else: here MEMORIES_INPUT
    presses Cross again and again from the moment the list is open, which a screen that reads the live pad
    takes for its own answer, long before the recorded one (and Build Deck's frames then move)."""
    recording = work / "deck.txt"
    cross = 900   # the recorded answer, in presented frames; the list opens at about frame 820
    answer = f"{cross}:4000,{cross + 6}:0000"
    game = yfm_control.Game(EXE, out=work / "deck", env={"MEMORIES_RECORD": str(recording), "MEMORIES_INPUT": answer,
                                                         "SDL_AUDIODRIVER": "dummy"},
                            settings={"mod.3d-monsters": 0, "mod.hand-camera": 0})
    try:
        game.step(900)   # the logos, the movie and the title
        game.poke("gDuel_awPlayerDeck", struct.pack("<40H", *range(1, 41)))
        game.poke("gLibrary_abCardChest", bytes([3]) * 722)
        game.goto("build_deck")
        game.step(120)   # the list is open, the game waits behind it
        opened = game.info()["frame"]
        game.press("down", hold=6, after=40)

        def run_to(frame: int) -> None:
            while game.info()["frame"] < frame:
                game.step(1)

        run_to(cross - 4)
        assert game.info()["frame"] < cross, f"the list opened too late ({opened}) for the recorded answer"
        # gMain_bActiveModeState is the mode: 0x40 is Build Deck set up, which it is not until the list is answered.
        assert not game.u8("gMain_bActiveModeState") & 0x40, "Build Deck went on before the recorded answer"
        run_to(cross + 40)
        assert game.u8("gMain_bActiveModeState") & 0x40, "the recorded Cross did not answer the list: Build Deck never set up"
        game.step(300)
        game.quit()
    finally:
        game.close()

    def held_until_the_answer(played: Path, what: str) -> None:
        """The frames from the list's opening to the recorded Cross are the one the game holds behind the
        list (the hash of VRAM does not move), and 40 frames after that Cross Build Deck has set up: the
        list was answered at the file's point, not before and not never."""
        by_frame = {frame: value for (_, frame), value in replay.parse(played)["H"].items()}
        held = by_frame[opened + 10]
        early = [frame for frame in range(opened + 10, cross - 2) if by_frame.get(frame, held) != held]
        assert not early, f"{what}: the list was answered before the recorded Cross, at frame {early[0]}"
        assert by_frame[cross + 40] != held, f"{what}: the list was not answered by the recorded Cross"

    held_until_the_answer(recording, "recording")
    live = ",".join(f"{frame}:4000,{frame + 6}:0000" for frame in range(opened + 8, cross - 10, 12))
    folder = work / "deck-replay"
    replay.package_recording(folder, recording, None, 1, None, "player_replay_test")
    # The play with nobody at the keys (the recorded Cross is in the file, not on this machine), then the same
    # play with the viewer pressing.
    for name, extra in (("untouched", {}), ("pressing", {"MEMORIES_INPUT": live})):
        run_game(environment(work / f"deck-{name}-user", MEMORIES_PLAY=str(recording),
                             MEMORIES_RECORD=str(work / f"deck-{name}.txt"), **extra), work / f"deck-{name}.log")
        count = checked(folder, work / f"deck-{name}.txt", f"the deck slot list, viewer {name}")
        assert count > 1000, count
        held_until_the_answer(work / f"deck-{name}.txt", f"play, viewer {name}")


def stale_markers(work: Path) -> None:
    """A marker a restart left and nobody took is dropped, not obeyed: next-record.txt of the older format
    (the file only, no time) and next.txt made at the epoch. The game starts as usual, says so, removes both,
    and neither records nor plays."""
    user = work / "stale-user"
    (user / "replays").mkdir(parents=True)
    wanted = work / "stale.yfmreplay"
    (user / "replays/next-record.txt").write_text(f"{wanted}\n", encoding="utf-8")
    (user / "replays/next.txt").write_text(f"1\n{work / 'not-played.yfmreplay'}\n", encoding="utf-8")
    log = work / "stale.log"
    text = run_game(environment(user, MEMORIES_DUMP_FRAME="120", MEMORIES_DUMP_PATH=str(work / "stale.ppm")), log)
    assert text.count("is a leftover") == 2, f"the leftovers were not dropped and said so; see {log}"
    # ...and to the player, not only to the log: each refusal is a notice (Recorder_Prepare).
    assert text.count("was too old to be honoured") == 2, f"the player was not told of the leftovers; see {log}"
    for name in ("next-record.txt", "next.txt"):
        assert not (user / "replays" / name).exists(), f"{name} was not removed"
    assert not wanted.exists() and "recording to" not in text, "a leftover marker started a recording"
    assert "replay: playing" not in text, "a leftover marker started a play"
    print("player_replay_test: leftover markers dropped, nothing recorded or played")


def process_table() -> dict[int, tuple[int, str]]:
    """yfm_control's (a seek's restart follows the game the same way)."""
    return yfm_control.process_table()


def restarted_games(root: int) -> set[int]:
    """The game processes that descend from `root`, the process the test started, and are still running (yfm_control's
    descendants: a Windows restart is the crash monitor starting the game again, or with no monitor a new process started by
    the one that ends). The test never started either itself, so it finds them there and ends them by pid only."""
    return yfm_control.descendants(root, EXE.name)


def end_restarted_games(root: int) -> None:
    for pid in restarted_games(root):
        try:
            os.kill(pid, signal.SIGTERM)   # Windows: TerminateProcess of this pid
        except OSError:
            pass


def wait_for_package(game: yfm_control.Game, file: Path, timeout: float = 600) -> None:
    """The restarted game (no client follows it: Linux execs the same process; on Windows the monitor, or
    the game itself, starts another) ends by itself at MEMORIES_DUMP_FRAME and packs the file; its parts
    folder goes last."""
    root = game.process.pid
    parts = Path(str(file) + ".parts")
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if file.is_file() and not parts.exists():
            break
        time.sleep(0.5)
    else:
        raise AssertionError(f"{file} was not made; see {game.log_path}")
    deadline = time.monotonic() + 120
    while (game.process.poll() is None or restarted_games(root)) and time.monotonic() < deadline:
        time.sleep(0.5)
    left = restarted_games(root)
    assert game.process.poll() is not None and not left,         f"the restarted game did not end (pids {sorted(left)}); see {game.log_path}"
    code = game.process.returncode
    assert code == 0, f"the restarted game ended with {code}; see {game.log_path}"


def settings_whole(lines: list[str], meta: dict) -> None:
    """Every key the game has is in the recording's `F settings:` line and in replay.json, with its value: no
    key is cut off the end of a line that outgrew a buffer (it was 900 bytes in main.c's note_settings, 1024 in
    the monitor's facts, then 4096 in the recorder and the pack's header)."""
    keys = re.findall(r'\[SET_\w+\] = \{"(\w+)"', (ROOT / "src/pc/platform/settings.c").read_text(encoding="utf-8"))
    assert len(keys) > 50, keys
    line = next(line for line in lines if line.startswith("F settings: "))
    words = dict(word.split("=", 1) for word in line[len("F settings: "):].split())
    assert sorted(words) == sorted(keys), f"the recording's settings line lacks {sorted(set(keys) - set(words))} "                                 f"or has others ({len(words)} of {len(keys)} keys, {len(line)} bytes)"
    assert meta["header"]["settings"] == words, "replay.json's settings are not the recording's"


def record_from_boot_item(work: Path, tag: str = "boot-item", game_settings: dict | None = None,
                          presses: str = "700:0008,706:0000,800:4000,806:0000,950:4000,956:0000",
                          frames: int = 1500, prepare=None, env: dict | None = None, before_request=None) -> Path:
    """The control channel's `record_boot`, from a game that is well into its run, with `game_settings` (by
    key) in the player's settings.txt: the restarted game reads them and records them, pressing `presses`
    until frame `frames`. `before_request(user)` runs just before the request, with the game running."""
    file = work / f"{tag}.yfmreplay"
    user = work / f"{tag}-player"
    (user / "decks").mkdir(parents=True)
    (user / "decks/DEADBEEF.txt").write_text("player_replay_test\n")
    if prepare:
        prepare(user)   # the player's mods folder, say
    # The restarted game has the old one's environment (a restart keeps it, MEMORIES_CONTROL aside): it
    # replays these presses from its first frame and ends, closing the recording, at frame 1500.
    game = yfm_control.Game(EXE, out=work / tag, env={"MEMORIES_INPUT": presses,
                                                      "MEMORIES_USER_DIR": str(user),
                                                      "MEMORIES_DUMP_FRAME": str(frames),
                                                      "MEMORIES_DUMP_PATH": str(work / f"{tag}.ppm"),
                                                      "SDL_AUDIODRIVER": "dummy", **(env or {})},
                            settings={"mod.3d-monsters": 0, "mod.hand-camera": 0, **(game_settings or {})})
    try:
        game.wait_until(lambda g: g.info()["frame"] >= 1000, 3000, what="frame 1000")
        try:
            game.command(f"record_boot {work / 'not-a-replay.txt'}")
            raise AssertionError("a recording from boot to a name that is not a .yfmreplay was taken")
        except yfm_control.ControlError as refused:
            assert ".yfmreplay" in str(refused), refused
        assert not (user / "replays/next-record.txt").exists(), "a refused request was left for the next start"
        if before_request:
            before_request(user)
        game.command(f"record_boot {file}")   # "ok", then the restart
        wait_for_package(game, file)
    finally:
        end_restarted_games(game.process.pid)   # on a failure or a timeout: by pid, never by name
        game.close()
    with zipfile.ZipFile(file) as archive:
        names = set(archive.namelist())
        lines = archive.read("recording.txt").decode().splitlines()
        meta = json.loads(archive.read("replay.json"))
    for name in ("replay.json", "recording.txt"):
        assert name in names, f"{file} has no {name}: {sorted(names)}"
    states = sorted(name for name in names if name.endswith(".state"))
    assert not states, f"a recording from boot holds a state: {states}"
    assert meta["start"] == {"kind": "boot"} and meta.get("player") is True, meta
    settings_whole(lines, meta)
    assert "progress/decks/DEADBEEF.txt" in names, f"{file} has not the player's progress: {sorted(names)}"
    assert "start boot" in lines[:3] and lines[-1].startswith("E "), lines[:3] + lines[-2:]
    assert not any(line.startswith(("C ", "S ")) for line in lines), "a player's recording has a C or S line"
    frames_h = [line for line in lines if line.startswith("H ")]
    assert len(frames_h) > 500 and frames_h[0].split()[1] in ("0", "1"), \
        f"the recording does not start at the game's first frame: {frames_h[:1]} ({len(frames_h)} frames)"
    assert not (user / "replays/next-record.txt").exists(), "the request was not taken at the restart"
    print(f"player_replay_test: recorded {file.name} from boot through the restart: {len(frames_h)} frames, "
          f"{len(names)} files, no state")
    return file


def play_from_boot_item(work: Path, file: Path) -> None:
    """The file plays back through MEMORIES_PLAY, frame for frame, on a fresh player's folder: the unpack, the
    scratch progress and the playback File > Play replay... also uses. Not the menu item, its restart through
    next.txt, a window's clock, the FIFO or the tower guards (see the module's note)."""
    user = work / "boot-listener"
    (user / "saves").mkdir(parents=True)
    (user / "saves/slot05.sav").write_bytes(bytes(range(256)) * 32)
    before = progress_digest(user)
    played = work / "boot-item-played.txt"
    text = run_game(environment(user, MEMORIES_PLAY=str(file), MEMORIES_RECORD=str(played)),
                    work / "boot-item-play.log")
    assert "replay: playing" in text, f"the replay did not play; see {work / 'boot-item-play.log'}"
    assert before == progress_digest(user), "the play changed the player's saves"
    assert (user / "replays/.playing/progress/decks/DEADBEEF.txt").is_file(), "the replay's progress was not unpacked"
    count = checked(file, played, "recorded from boot by the restart")
    assert count > 500, count


REFUSED_MOD = {"id": "fusing", "name": "Fusing", "version": "1", "enabled": True,
               "cards": [{"id": "a", "copy": 1, "name": "Fusing A"}, {"id": "b", "copy": 2, "name": "Fusing B"}],
               "fusions": [{"with": [1, 2], "result": 3}, {"with": [1, 4], "result": 5}]}


def a_refusal_while_recording_from_boot(work: Path) -> None:
    """A mod whose fusions memory runs out for (MEMORIES_FUSION_ROWS_MAX=1, its two rules) as the start that
    records from boot applies it: that start has added its cards already, so a recording made there would name
    no such mod and hold its cards, and could not be played back. The start restarts with the request put back
    (Recorder_RestartForMods); the next has the mod refused at the scan (refused-mods.txt) and records, and the
    file plays frame for frame on a player who has the mod. Installed while the first game runs, so that the
    start the request restarts into is the first to see it."""
    def install_fusing(user: Path) -> None:
        (user / "mods/fusing").mkdir(parents=True)
        (user / "mods/fusing/mod.json").write_text(json.dumps(REFUSED_MOD), encoding="utf-8")

    file = record_from_boot_item(work, "refused-boot", dict(SHIPPED_OFF), env={"MEMORIES_FUSION_ROWS_MAX": "1", "MEMORIES_TRACE": "mods"},
                                 before_request=install_fusing)
    user = work / "refused-boot-player"
    listed = (user / "refused-mods.txt").read_text(encoding="utf-8")
    assert "fusing\t" in listed, f"the refusal was not written down: {listed!r}"
    log = (work / "refused-boot" / "game.log").read_text(encoding="utf-8", errors="replace")
    assert "fusing: refused: not enough memory for its fusions" in log, "the start that records was not the one refusing"
    assert log.count("from boot (the mods hashed in") == 1, "not one recording from boot"
    assert "Recording not started" not in log, "the recording was dropped instead of asked for again"
    recorded = facts(recording_lines(file), *MOD_FACTS)
    assert "fusing" not in recorded.get("mod-set", "") and "fusing" not in recorded.get("mods", ""), recorded
    viewer = work / "refused-viewer"
    install_fusing(viewer)
    played = work / "refused-played.txt"
    out = run_game(environment(viewer, MEMORIES_PLAY=str(file), MEMORIES_RECORD=str(played)), work / "refused-play.log")
    assert "replay: playing" in out and not differs(out), f"the play differs: {differs(out)}"
    assert facts(played, "data-signatures") == facts(recording_lines(file), "data-signatures"), "the cards are not the recording's"
    count = checked(file, played, "recorded from boot after a refusal")
    print(f"player_replay_test: a refusal as the recording from boot began restarted it: the mod left out at the "
          f"scan, {count} frames played as recorded")


def a_refusal_in_place_drops_the_recording(work: Path) -> None:
    """The same refusal when it cannot restart (refused-mods.txt cannot be written: a folder stands where its
    temporary file goes): the mod goes off in place, its cards stay, and no recording is made, with the notice
    Recorder_ModsRefusedInPlace gives; nothing of it is left in replays/ for a later start to recover."""
    tag = "dropped-boot"
    file = work / f"{tag}.yfmreplay"
    user = work / f"{tag}-player"
    (user / "refused-mods.txt.tmp").mkdir(parents=True)
    game = yfm_control.Game(EXE, out=work / tag, env={"MEMORIES_USER_DIR": str(user), "MEMORIES_DUMP_FRAME": "600",
                                                      "MEMORIES_DUMP_PATH": str(work / f"{tag}.ppm"),
                                                      "MEMORIES_FUSION_ROWS_MAX": "1", "MEMORIES_TRACE": "mods",
                                                      "SDL_AUDIODRIVER": "dummy"},
                            settings={"mod.3d-monsters": 0, "mod.hand-camera": 0})
    try:
        game.wait_until(lambda g: g.info()["frame"] >= 300, 3000, what="frame 300")
        (user / "mods/fusing").mkdir(parents=True)
        (user / "mods/fusing/mod.json").write_text(json.dumps(REFUSED_MOD), encoding="utf-8")
        game.command(f"record_boot {file}")
        told = log_until(Path(game.log_path), lambda text: "a recording made now could not be played back" in text, 300)
        assert "Recording not started" in told, f"no notice that the recording was dropped; see {game.log_path}"
        deadline = time.monotonic() + 300
        while (game.process.poll() is None or restarted_games(game.process.pid)) and time.monotonic() < deadline:
            time.sleep(0.5)
    finally:
        end_restarted_games(game.process.pid)
        game.close()
    log = Path(game.log_path).read_text(encoding="utf-8", errors="replace")
    assert "fusing: refused: not enough memory for its fusions" in log
    assert "record: recording to" not in log, "a recording was made after a refusal in place"
    assert not file.exists() and not Path(str(file) + ".parts").exists(), "a recording, or its parts, was left"
    assert not (user / "replays/next-record.txt").exists(), "the request was left for a later start"
    print("player_replay_test: a refusal in place as the recording from boot began dropped it, with a notice")


def a_refusal_in_place_refuses_later_recordings(work: Path) -> None:
    """A mod refused in place at a plain start (refused-mods.txt cannot be written, so no restart): its cards stay
    while a recording's mod list would leave it out, so a recording asked for later in that session is refused."""
    tag = "inplace-later"
    user = work / f"{tag}-player"
    (user / "refused-mods.txt.tmp").mkdir(parents=True)
    (user / "mods/fusing").mkdir(parents=True)
    (user / "mods/fusing/mod.json").write_text(json.dumps(REFUSED_MOD), encoding="utf-8")
    game = yfm_control.Game(EXE, out=work / tag, env={"MEMORIES_USER_DIR": str(user), "MEMORIES_FUSION_ROWS_MAX": "1",
                                                      "MEMORIES_TRACE": "mods", "SDL_AUDIODRIVER": "dummy"},
                            settings={"mod.3d-monsters": 0, "mod.hand-camera": 0})
    try:
        game.wait_until(lambda g: g.info()["frame"] >= 300, 3000, what="frame 300")
        try:
            game.command(f"record {work / (tag + '.yfmreplay')}")
            raise AssertionError("a recording started after a mod went off in place")
        except yfm_control.ControlError as refused:
            assert "Restart the game first" in str(refused), refused
    finally:
        game.close()
    log = Path(game.log_path).read_text(encoding="utf-8", errors="replace")
    assert "fusing: refused: not enough memory for its fusions" in log
    assert "record: recording to" not in log, "a recording was made after a refusal in place"
    assert not (work / f"{tag}.yfmreplay").exists()
    print("player_replay_test: after a refusal in place, a recording asked for later in the session is refused")


def record_at_run_time(work: Path) -> Path:
    file = work / "shop.yfmreplay"
    user = work / "player"
    # Something of the player's progress to be copied in: a deck slot file kept
    # beside a save by its token (paths.h), which no save here has.
    (user / "decks").mkdir(parents=True)
    (user / "decks/DEADBEEF.txt").write_text("player_replay_test\n")
    game = yfm_control.Game(EXE, out=work / "record", env={"MEMORIES_INPUT": save_timeline(),
                                                           "MEMORIES_USER_DIR": str(user),
                                                           "SDL_AUDIODRIVER": "dummy"},
                            settings={"mod.3d-monsters": 0, "mod.hand-camera": 0})
    try:
        game.wait_until(lambda g: g.info()["frame"] >= 600, 3000, what="frame 600")
        try:
            game.command("record stop")
            raise AssertionError("record stop with no recording was taken")
        except yfm_control.ControlError as refused:
            assert "not recording" in str(refused), refused
        for _ in range(20):
            try:
                game.command(f"record {file}")
                break
            except yfm_control.ControlError as refused:   # not a state point: the next one
                assert "state point" in str(refused), refused
                game.step(1)
        else:
            raise AssertionError("the recording never started")
        assert "clock virtual" in game.command("info")
        assert game.command("info").endswith(" replay none"), game.command("info")   # the replay's state is last: a recording plays nothing
        try:
            game.command(f"record {work / 'second.yfmreplay'}")
            raise AssertionError("a second recording was started")
        except yfm_control.ControlError as refused:
            assert "Already recording" in str(refused), refused
        try:
            game.command(f"record_boot {work / 'third.yfmreplay'}")
            raise AssertionError("a recording from boot was started while one runs")
        except yfm_control.ControlError as refused:
            assert "Already recording" in str(refused), refused
        game.wait_until(lambda g: g.info()["frame"] >= 9000, 40000, every=60, what="frame 9000")
        game.command("record stop")
        game.quit()
    finally:
        game.close()
    assert (user / "saves/slot01.sav").is_file(), f"the session did not save at the shop; see {work / 'record'}"
    with zipfile.ZipFile(file) as archive:
        names = set(archive.namelist())
        lines = archive.read("recording.txt").decode().splitlines()
    for name in ("replay.json", "recording.txt", "start.state"):
        assert name in names, f"{file} has no {name}: {sorted(names)}"
    assert "progress/decks/DEADBEEF.txt" in names, f"{file} has not the player's progress: {sorted(names)}"
    assert "start state start.state" in lines and lines[-1].startswith("E "), lines[:3] + lines[-2:]
    assert not any(line.startswith("C ") for line in lines), "a player's recording has a C line"
    print(f"player_replay_test: recorded {file.name}: {sum(l.startswith('H ') for l in lines)} frames, "
          f"{len(names)} files")
    return file


def start_recording(game: yfm_control.Game, file: Path | str, refused_for: tuple[str, ...] = ()) -> int:
    """`record file` at the next state point; how many tries were refused for one of `refused_for`
    (a pack of that name still running; waited for in real time: the pack is held for seconds)."""
    waited = 0
    for _ in range(400):
        try:
            game.command(f"record {file}")
            return waited
        except yfm_control.ControlError as refused:   # not a state point: the next one
            reason = str(refused)
            if any(text in reason for text in refused_for):
                waited += 1
                time.sleep(0.1)
            else:
                assert "state point" in reason, refused
            game.step(1)
    raise AssertionError("the recording never started")


def refused_while_packing(game: yfm_control.Game, file: Path | str) -> None:
    """`record file` at once: refused because the pack of that file still runs, never for another reason."""
    try:
        game.command(f"record {file}")
    except yfm_control.ControlError as refused:
        assert "still being packed" in str(refused), refused
        return
    raise AssertionError(f"a recording to {file} started while its pack ran")


def log_until(path: Path, wanted, timeout: float = 20.0) -> str:
    """The game's log once `wanted(text)` holds. On Windows the game's output reaches the file through the crash
    monitor's relay, a little after the channel's reply, and later still with another game running beside it."""
    deadline = time.monotonic() + timeout
    while True:
        text = path.read_text(encoding="utf-8", errors="replace") if path.exists() else ""
        if wanted(text) or time.monotonic() > deadline:
            return text
        time.sleep(0.05)


def whole_replay(file: Path) -> list[str]:
    """The .yfmreplay is a whole zip with its recording ended, and nothing of the pack is left beside it."""
    assert file.is_file(), f"{file} was not made"
    assert not Path(str(file) + ".partial").exists(), f"{file}.partial was left"
    assert not Path(str(file) + ".parts").exists(), f"{file}.parts was left"
    with zipfile.ZipFile(file) as archive:
        assert archive.testzip() is None, f"{file} is damaged"
        names = set(archive.namelist())
        lines = archive.read("recording.txt").decode().splitlines()
    for name in ("replay.json", "recording.txt", "start.state"):
        assert name in names, f"{file} has no {name}: {sorted(names)}"
    assert lines[-1].startswith("E ") and any(line.startswith("H ") for line in lines), lines[-2:]
    return lines


def stop_at_once(work: Path) -> None:
    """The pack runs on its own thread: a recording a host action ends (the game's thread returns at once)
    and the game then quits at once, or another recording starts at once, loses nothing."""
    user = work / "stop-user"
    first, second = work / "stop-a.yfmreplay", work / "stop-b.yfmreplay"
    missing = work / "no-such.state"
    game = yfm_control.Game(EXE, out=work / "stop", env={"MEMORIES_USER_DIR": str(user), "SDL_AUDIODRIVER": "dummy",
                                                         "MEMORIES_REPLAY_PACK_HOLD_MS": str(HOLD_MS)},
                            settings={"mod.3d-monsters": 0, "mod.hand-camera": 0})
    waited = 0
    try:
        game.wait_until(lambda g: g.info()["frame"] >= 600, 3000, what="frame 600")

        def end_by_host_action() -> None:
            """A control client's load ends a player's recording before it (Recorder_HostAction): the same stop
            as F8 but for the notice, with the pack handed to its thread. The load itself fails."""
            try:
                game.command(f"load {missing}")
                raise AssertionError("a state that is not there was loaded")
            except yfm_control.ControlError:
                pass

        start_recording(game, first)
        game.step(100)
        end_by_host_action()
        # At once, to the same name: refused while the pack of it runs (held, so it does), whichever way the
        # name is spelled, and taken the moment it is done.
        refused_while_packing(game, first)
        refused_while_packing(game, f"{first.parent}/./{first.name}")
        if os.name == "nt":
            refused_while_packing(game, str(first).upper().replace("/", "\\"))
        waited = start_recording(game, first, refused_for=("still being packed",))
        game.step(200)
        end_by_host_action()
        # At once, to another name: nothing of its name is packing, so it starts at once.
        assert start_recording(game, second, refused_for=("still being packed",)) == 0
        game.step(120)
        end_by_host_action()
        # At once: the recorder's exit handler must wait for the packs still held, not leave half a file.
        game.quit()
    finally:
        game.close()
    log = (work / "stop" / "game.log").read_text(encoding="utf-8", errors="replace")
    lines = whole_replay(first)
    # The second recording to the name (200 VBlanks) is the file, not the first one (100).
    assert int(lines[-1].split()[1]) >= 180, f"the file is not the second recording to its name: {lines[-1]}"
    whole_replay(second)
    stops = [float(ms) for ms in re.findall(r"record: stopped, ([0-9.]+) ms on the game's thread", log)]
    packs = [float(ms) for ms in re.findall(r"replay: packed .* in ([0-9.]+) ms on a thread of its own", log)]
    assert len(stops) == 3 and len(packs) == 3, f"expected 3 stops and 3 packs; see {work / 'stop' / 'game.log'}"
    # No wall-clock ratio (a loaded runner stretches both sides): no pack ran on the game's thread, which the
    # log says, and the median stop is far under the 100 ms or more the zip takes there (a generous limit).
    assert "on the game's thread." not in log, "a pack ran on the game's thread"
    assert sorted(stops)[1] < STOP_LIMIT_MS, f"the game's thread spent {stops} ms at the stops (limit {STOP_LIMIT_MS})"
    assert "could not be packed" not in log, "a pack failed"
    print(f"player_replay_test: three stops at once handed to their threads ({waited} start(s) of the same name "
          f"waited): game's thread {', '.join(f'{ms:.2f}' for ms in stops)} ms, packs on their own "
          f"{', '.join(f'{ms:.0f}' for ms in packs)} ms; both files whole after the quit")


def stop_wait_runs_out(work: Path) -> None:
    """`record stop` whose wait for the pack runs out is an err, not an ok: the recording is stopped, the
    file is not there yet, and it appears when the pack ends."""
    file = work / "slow.yfmreplay"
    game = yfm_control.Game(EXE, out=work / "slow", env={"MEMORIES_USER_DIR": str(work / "slow-user"),
                                                         "SDL_AUDIODRIVER": "dummy",
                                                         "MEMORIES_REPLAY_PACK_HOLD_MS": "4000",
                                                         "MEMORIES_REPLAY_PACK_WAIT_MS": "300"},
                            settings={"mod.3d-monsters": 0, "mod.hand-camera": 0})
    try:
        game.wait_until(lambda g: g.info()["frame"] >= 600, 3000, what="frame 600")
        start_recording(game, file)
        game.step(60)
        try:
            game.command("record stop")
            raise AssertionError("record stop said ok with the pack still held")
        except yfm_control.ControlError as late:
            assert "still being packed" in str(late), late
        assert not file.exists(), "the file was there while its pack was held"
        try:
            game.command("record stop")
            raise AssertionError("the recording was still running after record stop")
        except yfm_control.ControlError as stopped:
            assert "not recording" in str(stopped), stopped
        deadline = time.time() + 30
        while not file.is_file() and time.time() < deadline:
            time.sleep(0.2)
        game.quit()
    finally:
        game.close()
    whole_replay(file)
    log = (work / "slow" / "game.log").read_text(encoding="utf-8", errors="replace")
    assert "still being packed after 300 ms" in log, "the wait did not run out in the log"
    print("player_replay_test: record stop whose wait ran out was an err, and the file came when the pack ended")


def play_without_touching_the_saves(work: Path, file: Path) -> None:
    user = work / "listener"
    (user / "saves").mkdir(parents=True)
    (user / "saves/slot05.sav").write_bytes(bytes(range(256)) * 32)   # the player's own, which must stay
    before = progress_digest(user)
    played = work / "shop-played.txt"
    text = run_game(environment(user, MEMORIES_PLAY=str(file), MEMORIES_RECORD=str(played)), work / "play.log")
    assert "replay: playing" in text, f"the replay did not play; see {work / 'play.log'}"
    after = progress_digest(user)
    assert before == after, f"the play changed the player's saves: {before} -> {after}"
    scratch = user / "replays/.playing/progress/saves/slot01.sav"
    assert scratch.is_file(), f"the play did not save at the shop (no {scratch})"
    assert (user / "replays/.playing/progress/decks/DEADBEEF.txt").is_file(), "the replay's progress was not unpacked"
    count = checked(file, played, "at run time")
    print(f"player_replay_test: the play saved to the scratch copy; the player's {len(before)} progress files "
          f"hash the same ({count} frames)")


def altered(file: Path, out: Path, name: str, change) -> Path:
    with zipfile.ZipFile(file) as source, zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as copy:
        for item in source.infolist():
            data = source.read(item)
            copy.writestr(item, change(data) if item.filename == name else data)
    return out


def refuse_commands(work: Path, file: Path) -> None:
    def poke(data: bytes) -> bytes:
        lines = data.decode().splitlines()
        first = next(i for i, line in enumerate(lines) if line.startswith("H "))
        lines.insert(first + 1, "C 2 2 poke 80000000 00")
        return ("\n".join(lines) + "\n").encode()
    poked = altered(file, work / "poked.yfmreplay", "recording.txt", poke)
    text = run_game(environment(work / "refuser", MEMORIES_PLAY=str(poked), MEMORIES_DUMP_FRAME="120",
                                MEMORIES_DUMP_PATH=str(work / "refused.ppm")), work / "refused.log")
    assert "holds control commands" in text and "replay: playing" not in text, f"not refused; see {work / 'refused.log'}"
    print("player_replay_test: a replay with a C line is refused")


def refuse_damaged_state(work: Path, file: Path) -> None:
    """A start state that does not load is not played onto a booting game."""
    damaged = altered(file, work / "damaged.yfmreplay", "start.state", lambda data: data[:16] + b"\0" * 4096)
    played = work / "damaged-played.txt"
    text = run_game(environment(work / "damaged-user", MEMORIES_PLAY=str(damaged), MEMORIES_RECORD=str(played),
                                MEMORIES_DUMP_FRAME="400", MEMORIES_DUMP_PATH=str(work / "damaged.ppm")),
                    work / "damaged.log")
    assert "start state could not be loaded" in text, f"not refused; see {work / 'damaged.log'}"
    # The play that did not start gives the settings it had laid over the viewer's back.
    assert "the replay is over: the player's own game settings are back (18)" in text, "a refused start kept them"
    assert not any(line.startswith("H ") for line in played.read_text(encoding="utf-8").splitlines()), "it played anyway"
    # A check that never ran says so, and does not claim "0 frames checked: all as recorded".
    assert "all as recorded" not in text and "the frame hashes were not compared: no frame of the replay was played" in text, \
        "a play that never began reported on its check"
    print("player_replay_test: a replay whose start state does not load is stopped")


# Not the defaults (1, 0, 0, 1, 0, US English). Of these the frames show the language (the text is built before the
# game starts: French, from the game's languages/ folder) and Use deck slots, which puts a fifth entry in the card
# shop's menu (the guest's own text): the opening's pads reach the shop by frame 6000, and a play with the viewer's
# defaults has another text and another menu. MEMORIES_INPUT's pads are exempt from the Japanese buttons (libetc.c,
# fixed bits), nothing here duels or browses cards, and the aspect is the host's to draw: those are checked by what
# the play says it ran with.
GAME_SETTINGS = {"card_drops": 3, "jp_buttons": 1, "card_browse": 1, "deck_slots": 0, "aspect": 2, "language": 2}


def settings_words(lines: list[str]) -> dict[str, str]:
    line = next(line for line in lines if line.startswith("F settings: "))
    return dict(word.split("=", 1) for word in line[len("F settings: "):].split())


def recorded_settings(file: Path) -> dict[str, str]:
    with zipfile.ZipFile(file) as archive:
        return settings_words(archive.read("recording.txt").decode().splitlines())


def settings_follow_the_replay(work: Path) -> Path:
    """A replay plays with the settings it was recorded with, never with the viewer's, and never writes the
    viewer's (Recorder_Prepare, Settings_Override). Recorded from boot with Card drops 3, Japanese buttons,
    Card browse and the wide picture on and Use deck slots off, played by a viewer whose settings.txt has none of it (and whose environment says Card drops
    5, which the replay beats, with a line on stderr): every frame as recorded, the viewer's settings.txt and
    progress byte for byte as they were. The same recording as a plain recording (MEMORIES_PLAY of its
    recording.txt: the agents' way, with no settings of its own) played with the viewer's settings is another
    game: the settings are what the test is about."""
    presses = ",".join(part for part in save_timeline().split(",") if int(part.split(":")[0]) <= 7800)
    file = record_from_boot_item(work, "settings-boot", GAME_SETTINGS, presses, 8000)
    words = recorded_settings(file)
    assert {key: words[key] for key in GAME_SETTINGS} == {key: str(value) for key, value in GAME_SETTINGS.items()}, words
    user = work / "settings-viewer"
    (user / "saves").mkdir(parents=True)
    (user / "saves/slot05.sav").write_bytes(bytes(range(256)) * 32)
    before = progress_digest(user)
    played = work / "settings-played.txt"
    env = environment(user, MEMORIES_PLAY=str(file), MEMORIES_RECORD=str(played), MEMORIES_CARD_DROPS="5")
    settings_file = Path(env["MEMORIES_SETTINGS"])
    settings_before = settings_file.read_bytes()
    text = run_game(env, work / "settings-play.log")
    assert "replay: playing" in text, f"the replay did not play; see {work / 'settings-play.log'}"
    assert "18 game settings follow the recording" in text, "the replay's settings were not laid over the player's"
    assert "the replay's card_drops=3 wins over the variable MEMORIES_CARD_DROPS=5" in text, "the variable was not told"
    assert text.count("wins over the variable") == 1, "told more than once"
    assert settings_file.read_bytes() == settings_before, "the play wrote the viewer's settings.txt"
    # The play's end (headless: the E line) is where the replay stops driving the game: its settings let go.
    assert "the replay is over: the player's own game settings are back (18)" in text, "the end did not release them"
    assert "Replay language not installed" not in text, "French is in the game's languages folder"
    assert before == progress_digest(user), "the play changed the viewer's saves"
    in_play = settings_words(played.read_text(encoding="utf-8").splitlines())
    assert {key: in_play[key] for key in GAME_SETTINGS} == {key: str(value) for key, value in GAME_SETTINGS.items()}, \
        f"the play ran with {in_play}"
    assert checked(file, played, "settings from the replay, viewer's at the defaults") > 500
    # The control: the same pads on the viewer's settings (the file as a plain recording, which lays nothing
    # over them) are not the same game, so the frames above are the settings' doing.
    plain = work / "settings-plain.txt"
    with zipfile.ZipFile(file) as archive:
        plain.write_bytes(archive.read("recording.txt"))
    plain_played = work / "settings-plain-played.txt"
    text = run_game(environment(work / "settings-plain-user", MEMORIES_PLAY=str(plain), MEMORIES_RECORD=str(plain_played)),
                    work / "settings-plain.log")
    assert "game settings follow" not in text
    assert not replay.check(replay.Replay(file), plain_played), \
        "the pads played on the viewer's settings gave the same frames: this recording says nothing about the settings"
    print("player_replay_test: the replay's game settings are the play's, the viewer's files are as they were")
    return file


def replay_stop_gives_the_settings_back(work: Path, file: Path) -> None:
    """A host action ends a play and the game goes on in this process (a restart is the player's to ask for):
    the replay's settings go, the viewer's own come back, with no restart."""
    user = work / "stopped-viewer"
    game = yfm_control.Game(EXE, out=work / "stopped", env={"MEMORIES_PLAY": str(file), "MEMORIES_USER_DIR": str(user),
                                                           "SDL_AUDIODRIVER": "dummy"},
                            settings={"mod.3d-monsters": 0, "mod.hand-camera": 0})
    try:
        game.step(300)
        log = log_until(work / "stopped" / "game.log", lambda text: "18 game settings follow the recording" in text)
        assert "18 game settings follow the recording" in log and "player's own game settings are back" not in log, log[-400:]
        try:
            game.command(f"load {work / 'no-such.state'}")
            raise AssertionError("a state that is not there was loaded")
        except yfm_control.ControlError:
            pass
        game.step(5)
        settings_back = re.compile(r"the replay is over: the player's own game settings are back \(18\)")
        log = log_until(work / "stopped" / "game.log", lambda text: settings_back.search(text) is not None
                        and ("Load state" in text or "ended the replay" in text))
        assert settings_back.search(log), log[-600:]
        assert "Load state" in log or "ended the replay" in log
        game.quit()
    finally:
        game.close()
    print("player_replay_test: a play ended by a host action gave the viewer's settings back")


def setting_change_is_recorded(work: Path) -> None:
    """A game or picture setting changed while recording is in the file (a `P` line, written at the next safe
    point, where the value is made: settings_are_in_the_replay) and does not end the recording, the cheats' included;
    a host's setting (the volume) is not the game's and writes nothing. The menu has no window to click in a
    headless run, so MEMORIES_REPLAY_SET_AT=<VBlank>:<key>=<value> sets it at the first safe point from that VBlank of
    the recording, as the menu would between two frames. Language takes effect at the next launch and is no P line (the
    settings_follow_the_replay test has it recorded); the one-shot cheats and Reload settings, which are menu rows,
    still end a recording (a host action: the control channel's `load` is the headless one, in stop_at_once)."""
    for key, value, ends in (("card_drops", 7, False), ("jp_buttons", 1, False), ("aspect", 2, False),
                             ("cheat_free_spending", 1, False), ("master_volume", 50, False), ("language", 2, False)):
        file = work / f"set-{key}.yfmreplay"
        game = yfm_control.Game(EXE, out=work / f"set-{key}", env={"MEMORIES_USER_DIR": str(work / f"set-{key}-user"),
                                                                  "SDL_AUDIODRIVER": "dummy",
                                                                  "MEMORIES_REPLAY_SET_AT": f"60:{key}={value}"},
                                settings={"mod.3d-monsters": 0, "mod.hand-camera": 0})
        try:
            game.wait_until(lambda g: g.info()["frame"] >= 600, 3000, what="frame 600")
            start_recording(game, file)
            game.step(150)
            if ends:
                try:
                    game.command("record stop")
                    raise AssertionError(f"{key}: the recording was still running after the change")
                except yfm_control.ControlError as stopped:
                    assert "not recording" in str(stopped), stopped
            else:
                game.command("record stop")
            game.step(2)
            game.quit()
        finally:
            game.close()
        log = (work / f"set-{key}" / "game.log").read_text(encoding="utf-8", errors="replace")
        lines = whole_replay(file)
        length = int(lines[-1].split()[1])
        assert "is not part of a replay" not in log, f"{key}: a setting ended the recording"
        assert length >= 140, f"{key}: the recording is {length} VBlanks"
        p_lines = [line for line in lines if line.startswith("P ")]
        if key in ("master_volume", "language"):
            # The volume is the host's; the language takes effect at the next launch: neither is a P line, neither ends it.
            assert not p_lines, f"{key} wrote a P line: {p_lines}"
        else:
            assert len(p_lines) == 1 and p_lines[0].split()[3] == f"{key}={value}" and int(p_lines[0].split()[1]) >= 60, p_lines
            # A P line in a replay from a start state (this one is) plays back as recorded, and the play that is recorded too
            # writes it again at the same point.
            played = work / f"set-{key}-played.txt"
            out = run_game(environment(work / f"set-{key}-viewer", MEMORIES_PLAY=str(file), MEMORIES_RECORD=str(played)),
                           work / f"set-{key}-play.log")
            assert "out of step" not in out, f"{key}: the play of a file with its P line parted"
            assert [line for line in played.read_text(encoding="utf-8").splitlines() if line.startswith("P ")] == p_lines, key
            checked(file, played, f"{key} changed mid-recording, from a state, played back")
    print("player_replay_test: a game or picture setting changed mid-recording is a P line and does not end the recording; "
          "the volume and the language write nothing")


def audio_interpolation_is_the_viewers(work: Path) -> None:
    """audio_interpolation is a host setting (settings.c, Settings_InReplay): a play uses the viewer's. The guest
    must therefore read nothing derived from it: the opening of the campaign (the logos, the movie, the title and
    the first cutscenes, with its music and voices), recorded at 0 and played at 1, gives every frame hash and
    the guest's RAM at every checkpoint the same."""
    presses = ",".join(part for part in inputs().split(",") if int(part.split(":")[0]) <= 4906)
    recording, played = work / "audio-0.txt", work / "audio-1.txt"
    common = {"MEMORIES_INPUT": presses, "MEMORIES_DUMP_FRAME": "4950", "MEMORIES_RECORD_STATES": "1000"}
    run_game(environment(work / "audio-0-user", SETTINGS + "audio_interpolation=0" + chr(10), MEMORIES_RECORD=str(recording),
                         MEMORIES_DUMP_PATH=str(work / "audio-0.ppm"), **common), work / "audio-0.log")
    folder = work / "audio-replay"
    replay.package_recording(folder, recording, None, 1, None, "player_replay_test")
    run_game(environment(work / "audio-1-user", SETTINGS + "audio_interpolation=1" + chr(10), MEMORIES_PLAY=str(recording),
                         MEMORIES_RECORD=str(played), MEMORIES_DUMP_PATH=str(work / "audio-1.ppm"),
                         MEMORIES_RECORD_STATES="1000"), work / "audio-1.log")
    assert settings_words(recording.read_text(encoding="utf-8").splitlines())["audio_interpolation"] == "0"
    assert settings_words(played.read_text(encoding="utf-8").splitlines())["audio_interpolation"] == "1"
    assert len(replay.parse(played)["S"]) >= 4, "no RAM checkpoints were taken"
    assert checked(folder, played, "audio_interpolation 0 recorded, 1 played") > 3000


def language_not_installed(work: Path, file: Path) -> None:
    """A replay in a language this game has no text for (MEMORIES_LANGUAGES_DIR names a folder with none, so
    the French of `file` is gone) plays on in English (US) and says so, once, to the player (a notice) and in the
    log: it is not refused (language.c only logs the fallback)."""
    empty = work / "no-languages"
    empty.mkdir()
    text = run_game(environment(work / "nolang-user", MEMORIES_PLAY=str(file), MEMORIES_LANGUAGES_DIR=str(empty),
                                MEMORIES_DUMP_FRAME="300", MEMORIES_DUMP_PATH=str(work / "nolang.ppm")), work / "nolang.log")
    assert "replay: playing" in text, f"it was refused; see {work / 'nolang.log'}"
    assert text.count("Replay language not installed: This replay was recorded in") == 1, \
        f"not told once; see {work / 'nolang.log'}"
    assert "which is not installed here: it may not play as it was recorded." in text
    print("player_replay_test: a replay in a language that is not installed plays on, and says so once")


def markers_are_taken_early(work: Path, file: Path) -> None:
    """The markers are taken by Recorder_Prepare (before the window opens) with every rule they had at
    Recorder_Init (where they were taken before): a marker made 100 s ago is still an order (the limit is 120 s) and starts the play, the
    replay's settings and all; one made 130 s ago is dropped with its notice, removed, and plays nothing; the
    from-boot target's own `.parts` is kept for its recording to take over (ReplayFile_RemoveLeftovers is told
    the name Prepare took) while another leftover of the same age is removed. The play through next.txt matches
    its recording frame for frame, and `file` is in French (GAME_SETTINGS): the text is built in the language of the
    replay only if the marker was taken, the replay read and its language laid over the viewer's before
    Platform_Open and main()'s Text_Build, as Recorder_Prepare does. Taken at Recorder_Init, as it was, the viewer's
    US English would have been built, and the first dialog would part from the recording."""
    user = work / "marker-user"
    (user / "replays").mkdir(parents=True)
    # Bytes, not text: a marker's stamp line ends in a bare newline, which Windows' text mode would not write.
    (user / "replays/next.txt").write_bytes(f"{int(time.time()) - 100}\n{file}\n".encode())
    played = work / "marker-played.txt"
    text = run_game(environment(user, MEMORIES_RECORD=str(played)), work / "marker-play.log")
    assert "replay: playing" in text and "18 game settings follow the recording" in text, \
        f"a marker made 100 s ago was not played; see {work / 'marker-play.log'}"
    assert not (user / "replays/next.txt").exists(), "the marker was not removed"
    assert checked(file, played, "played through replays/next.txt") > 500
    user = work / "marker-late-user"
    (user / "replays").mkdir(parents=True)
    (user / "replays/next.txt").write_bytes(f"{int(time.time()) - 130}\n{file}\n".encode())
    text = run_game(environment(user, MEMORIES_DUMP_FRAME="120", MEMORIES_DUMP_PATH=str(work / "marker-late.ppm")),
                    work / "marker-late.log")
    assert text.count("is a leftover") == 1 and "replay: playing" not in text, "a marker made 130 s ago was obeyed"
    assert not (user / "replays/next.txt").exists(), "the stale marker was not removed"
    # The from-boot target's folder is its own; another recording's, as old, is a leftover.
    user = work / "marker-boot-user"
    replays = user / "replays"
    target = replays / "target.yfmreplay"
    old = time.time() - 7200
    for name in ("target.yfmreplay.parts", "other.yfmreplay.parts"):
        (replays / name).mkdir(parents=True)
        (replays / name / "recording.txt").write_text("I 0 0000 0000 0000 0000 0" + chr(10))
        os.utime(replays / name / "recording.txt", (old, old))
        os.utime(replays / name, (old, old))
    (replays / "next-record.txt").write_bytes(f"{int(time.time()) - 100}\n{target}\n".encode())
    text = run_game(environment(user, MEMORIES_DUMP_FRAME="300", MEMORIES_DUMP_PATH=str(work / "marker-boot.ppm")),
                    work / "marker-boot.log")
    assert "recording to" in text and "from boot" in text, f"a marker made 100 s ago did not record; see {work / 'marker-boot.log'}"
    assert "other.yfmreplay.parts, left by a recording that was never packed" in text, "the other leftover stayed"
    assert "target.yfmreplay.parts, left by" not in text, "the leftover sweep took the from-boot target's own folder"
    assert not (replays / "next-record.txt").exists(), "the marker was not removed"
    assert not (replays / "other.yfmreplay.parts").exists()
    deadline = time.monotonic() + 60
    while not target.is_file() and time.monotonic() < deadline:
        time.sleep(0.2)
    whole_replay_from_boot(target)
    print("player_replay_test: markers taken early: 100 s old honoured, 130 s old dropped, the from-boot target kept")


def whole_replay_from_boot(file: Path) -> None:
    with zipfile.ZipFile(file) as archive:
        assert archive.testzip() is None, f"{file} is damaged"
        lines = archive.read("recording.txt").decode().splitlines()
    assert "start boot" in lines[:3] and lines[-1].startswith("E "), lines[:3] + lines[-2:]


def refuse_real_clock_and_newer_format(work: Path, file: Path) -> None:
    """A play needs the virtual clock, and a format this game knows: a file recorded on the real-time clock, or
    by a newer format, is refused with a notice before anything is laid over the viewer's settings."""
    def real(data: bytes) -> bytes:
        text = data.decode()
        assert "F clock: virtual" in text
        return text.replace("F clock: virtual", "F clock: real").encode()

    def newer(data: bytes) -> bytes:
        text = data.decode()
        assert text.startswith("yfm-recording 1")
        return ("yfm-recording 2" + text[len("yfm-recording 1"):]).encode()

    for name, change, words in (("real", real, "real-time clock"), ("newer", newer, "newer version of the game")):
        altered_file = altered(file, work / f"refused-{name}.yfmreplay", "recording.txt", change)
        text = run_game(environment(work / f"refused-{name}-user", MEMORIES_PLAY=str(altered_file), MEMORIES_DUMP_FRAME="120",
                                    MEMORIES_DUMP_PATH=str(work / f"refused-{name}.ppm")), work / f"refused-{name}.log")
        assert "Replay not played" in text and words in text, f"{name}: not refused with a notice; see {work / f'refused-{name}.log'}"
        assert "replay: playing" not in text and "game settings follow" not in text, f"{name}: it played"
    print("player_replay_test: a replay on the real-time clock, or of a newer format, is refused")


# --- the mods of a replay (notes/replays.md, "Mods") ---------------------------------------------------------

# The mods the build ships (tmp/pc/game32/mods): every one is off in these tests unless a test turns it on.
SHIPPED_OFF = {"mod.3d-monsters": 0, "mod.hand-camera": 0, "mod.ai-hard-mode": 0, "mod.drop-missing-cards": 0}


def settings_for(**on: int) -> str:
    """A settings.txt: the shipped mods off, then `on` (a key with its dots written as __: mod__yamyi-mods=1)."""
    lines = {**SHIPPED_OFF, **{key.replace("__", "."): value for key, value in on.items()}}
    return "".join(f"{key}={value}\n" for key, value in lines.items())


def png(width: int, height: int, rgba: tuple[int, int, int, int]) -> bytes:
    def chunk(kind: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    row = b"\x00" + bytes(rgba) * width
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(row * height)) + chunk(b"IEND", b""))


def mod_fixtures(work: Path) -> Path:
    """The repository's own mods the tests install into a player's folder: `example-cards` (data: cards, a
    fusion), `audio-replace` (replacement sounds: look-only), `image-assets` (named images) and, with the disc's
    files at game/DATA, `x64-gate-textures` (a texture pack of the screens' sheets with every colour turned
    around), the last two being mods that count (frames show them). Yamyi Mods (code,
    with a mod-data/ of its own) is the build's: tmp/pc/game32/mods/yamyi-mods."""
    folder = work / "mod-fixtures"
    shutil.copytree(ROOT / "examples/mods/card-pack", folder / "example-cards")
    shutil.copytree(ROOT / "examples/mods/audio-replace", folder / "audio-replace")
    subprocess.run([sys.executable, str(folder / "audio-replace/make_tone.py")], check=True, capture_output=True)
    (folder / "image-assets").mkdir(parents=True)
    (folder / "image-assets/mod.json").write_text(json.dumps({
        "id": "image-assets", "name": "Image assets", "version": "1.0", "enabled": False,
        "assets": {"UI/plus_1": {"image": "plus.png"}}}), encoding="utf-8")
    (folder / "image-assets/plus.png").write_bytes(png(8, 8, (255, 0, 0, 255)))
    if (ROOT / "game/DATA").is_dir():
        spec = importlib.util.spec_from_file_location("x64_mods", ROOT / "tests/pc/replays/x64-data-mods/mods.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        module.make(folder, ROOT)   # example-cards again, and x64-gate-textures
        (folder / "x64-gate-textures/mod.json").write_text(json.dumps({
            "id": "x64-gate-textures", "name": "x64 gate textures", "version": "1.0", "enabled": False,
            "textures": "images"}), encoding="utf-8")
    return folder


def install(user: Path, fixtures: Path, *names: str) -> None:
    for name in names:
        shutil.copytree(fixtures / name, user / "mods" / name)


def tree_digest(folder: Path) -> dict[str, str]:
    return {str(path.relative_to(folder)): hashlib.sha256(path.read_bytes()).hexdigest()
            for path in sorted(folder.rglob("*")) if path.is_file()} if folder.is_dir() else {}


def recording_lines(file: Path) -> list[str]:
    """The recording of a .yfmreplay, by lines."""
    with zipfile.ZipFile(file) as archive:
        return archive.read("recording.txt").decode().splitlines()


def facts(lines: list[str] | Path, *keys: str) -> dict[str, str]:
    """The `F` lines of a recording (a file, or its lines) by key."""
    if isinstance(lines, Path):
        lines = lines.read_text(encoding="utf-8").splitlines()
    found = {}
    for line in lines:
        key, _, value = line[2:].partition(": ")
        if line.startswith("F ") and key in keys:
            found[key] = value
    return found


MOD_FACTS = ("mod-set", "mod-settings", "mod-signature", "data-signatures", "mods")


def lines_put_together(log: str) -> str:
    """The game's log without the lines that name the disc's files. Those come through stdout, which is written when its
    buffer is full or the game says so: at times in the middle of a line of stderr, which goes to the same file."""
    return re.sub(r"\\DATA\\\S+ --> [0-9a-f]+\n", "", log)


def differs(text: str) -> list[str]:
    return re.findall(r"memories-pc: replay: differs: (.*)", text)


def run_status(env: dict[str, str], log: Path, timeout: float = 900) -> tuple[int, str]:
    """The game's exit status and its log, whatever the status is (run_game asserts a clean exit)."""
    command, wine = yfm_control.launcher(EXE)
    with log.open("wb") as out:
        code = subprocess.run(command, cwd=ROOT, env={**env, **wine}, stdout=out, stderr=subprocess.STDOUT,
                              timeout=timeout).returncode
    return code, log.read_text(encoding="utf-8", errors="replace")


def primed_settings(user: Path, text: str, work: Path, tag: str) -> bytes:
    """The viewer's settings.txt as the game writes it: a short run of the game that saves the settings
    (MEMORIES_REPLAY_SAVE_AT), so that "the play left it as it was" compares the game's own bytes with the game's
    own bytes, after a save that really ran. Returns them."""
    env = environment(user, text, MEMORIES_REPLAY_SAVE_AT="60", MEMORIES_DUMP_FRAME="200",
                      MEMORIES_DUMP_PATH=str(work / f"{tag}-prime.ppm"))
    run_game(env, work / f"{tag}-prime.log")
    return Path(env["MEMORIES_SETTINGS"]).read_bytes()


def mods_follow_the_replay(work: Path, fixtures: Path) -> Path:
    """A replay plays with the mods it was recorded with (Recorder_Prepare, Mods_ReplayBegin). Recorded from boot
    with a data mod and a code mod on and one of the code mod's options changed, played by a viewer whose
    settings.txt has both off and the option at its default: the play turns them on, with the option, and is the
    game that was recorded (its own mod lines, written as it plays, are the recording's, and every frame is as
    recorded). Along the way the viewer's files are as they were (the settings file after a save that really ran
    during the play, the mods folder and the mod-data/ it had), the code mod's own file is the replay's (it
    is the replay's: see mods_from_a_state), and the line that says the recording began says
    how long the mods took to hash. The same pads on the viewer's own mods are another set of mods."""
    on = {"mod.example-cards": 1, "mod.yamyi-mods": 1, "mod.yamyi-mods.drop_rows": 7}
    file = record_from_boot_item(work, "mods-boot", {**SHIPPED_OFF, **on}, prepare=lambda user: install(user, fixtures, "example-cards"))
    lines = recording_lines(file)
    recorded = facts(lines, *MOD_FACTS)
    assert re.search(r"(^| )example-cards=[0-9a-f]{8}/data/1\.0( |$)", recorded["mod-set"]), recorded
    assert re.search(r"(^| )yamyi-mods=[0-9a-f]{8}/code/2\.0( |$)", recorded["mod-set"]), recorded
    assert "mod.yamyi-mods.drop_rows=7" in recorded["mod-settings"].split(), recorded["mod-settings"]
    assert sorted(recorded["mods"].split()) == ["example-cards", "yamyi-mods"], recorded
    assert re.fullmatch(r"[0-9a-f]{8}", recorded["mod-signature"]), recorded
    assert re.fullmatch(r"cards=[0-9a-f]{8} packs=[0-9a-f]{8} disc=[0-9a-f]{8}", recorded["data-signatures"]), recorded
    with zipfile.ZipFile(file) as archive:
        header = json.loads(archive.read("replay.json"))["header"]
    assert set(header["mod_set"]) == {"example-cards", "yamyi-mods"} and header["mod_settings"]["mod.yamyi-mods.drop_rows"] == "7", header
    assert header["mod_signature"] == recorded["mod-signature"] and "cards" in header["data_signatures"], header
    # What hashing the mods cost is said on the line that begins the recording (about 0.2 ms here; no limit is tested:
    # a loaded machine would make it flaky, and notes/replays.md has the measure).
    log = lines_put_together((work / "mods-boot" / "game.log").read_text(encoding="utf-8", errors="replace"))
    began = re.search(r"record: recording to .+? from boot \(the mods hashed in ([0-9.]+) ms(?:, their data copied in [0-9.]+ ms)?\)", log)
    assert began and float(began.group(1)) >= 0.0, "the line that begins the recording does not say how long the mods took"
    print(f"player_replay_test: the recording began with its mods hashed in {began.group(1)} ms")

    viewer = work / "mods-viewer"
    install(viewer, fixtures, "example-cards")
    ini = viewer / "mod-data/yamyi-mods/card_name_color.ini"
    ini.parent.mkdir(parents=True)
    ini.write_text("the viewer's own file\n", encoding="utf-8")
    text = settings_for(**{"mod.example-cards": 0, "mod.yamyi-mods": 0, "mod.yamyi-mods.drop_rows": 3})
    settings_bytes = primed_settings(viewer, text, work, "mods-viewer")
    mods_before, data_before = tree_digest(viewer / "mods"), tree_digest(viewer / "mod-data")
    played = work / "mods-played.txt"
    env = environment(viewer, text, MEMORIES_PLAY=str(file), MEMORIES_RECORD=str(played), MEMORIES_REPLAY_SAVE_AT="150")
    settings_file = Path(env["MEMORIES_SETTINGS"])
    settings_file.write_bytes(settings_bytes)
    log = work / "mods-play.log"
    out = run_game(env, log)
    assert "2 mods and " in out and "follow the recording" in out, f"the replay's mods were not laid over the viewer's; see {log}"
    assert not differs(out), f"a play of its own mods differs from the recording: {differs(out)}"
    assert "the settings were saved at VBlank" in out, "the save the check relies on never ran (MEMORIES_REPLAY_SAVE_AT)"
    assert settings_file.read_bytes() == settings_bytes, "the play changed the viewer's settings.txt"
    assert tree_digest(viewer / "mods") == mods_before, "the play changed the viewer's mods folder"
    assert tree_digest(viewer / "mod-data") == data_before and ini.read_text(encoding="utf-8") == "the viewer's own file\n", \
        "the play changed the viewer's mod-data"
    # The play ran with the recording's mods: the lines it wrote as it played (it was recording too) are the same.
    assert facts(played, *MOD_FACTS) == recorded, (facts(played, *MOD_FACTS), recorded)
    assert checked(file, played, "the mods of the replay, the viewer's off") > 500
    # The control: the same pads as a plain recording (MEMORIES_PLAY of its recording.txt lays nothing over the viewer's
    # mods) run with the viewer's own mods: another set.
    plain = work / "mods-plain.txt"
    with zipfile.ZipFile(file) as archive:
        plain.write_bytes(archive.read("recording.txt"))
    plain_played = work / "mods-plain-played.txt"
    out = run_game(environment(work / "mods-plain-user", text, MEMORIES_PLAY=str(plain), MEMORIES_RECORD=str(plain_played)),
                   work / "mods-plain.log")
    assert "follow the recording" not in out
    assert facts(plain_played, "mod-set")["mod-set"] != recorded["mod-set"], "the viewer's own mods were the replay's"
    print("player_replay_test: the replay's mods and options are the play's; the viewer's settings, mods and mod-data are as they were")
    return file


def look_only_mods_are_not_compared(work: Path, fixtures: Path) -> None:
    """A look-only mod (replacement sounds: Mods_LookOnly) on in one run and off in the other is no difference: not
    told (strict included), not turned on or off by a play from boot, and the frames are the same: the recordings of
    the same pads with and without it have the same hashes. Recorded with it on and played by a viewer who has it
    off, and the other way round. Then the other presentation mods, which count because they do change the frames:
    a texture pack (the repo's x64-gate-textures, when the disc's files are at game/DATA) gives other frame hashes
    from the first screen it replaces, and named images (`assets`) are the same code; both are recorded as mods
    that count, and told when the viewer lacks them."""
    look = ["audio-replace"]
    on, off = {"mod.audio-replace": 1}, {"mod.audio-replace": 0}

    def hashes(file: Path) -> dict:
        recording = work / f"{file.stem}-hashes.txt"
        recording.write_text("\n".join(recording_lines(file)) + "\n", encoding="utf-8")
        return replay.parse(recording)["H"]

    with_look = record_from_boot_item(work, "look-on", {**SHIPPED_OFF, **on}, prepare=lambda user: install(user, fixtures, *look))
    without = record_from_boot_item(work, "look-off", {**SHIPPED_OFF, **off}, prepare=lambda user: install(user, fixtures, *look))
    assert re.search(r"(^| )audio-replace=[0-9a-f]{8}/look/", facts(recording_lines(with_look), "mod-set")["mod-set"])
    assert facts(recording_lines(without), "mod-set")["mod-set"] == "none"
    assert hashes(with_look) == hashes(without), "a look-only mod changed the frames of a recording"
    for tag, file, viewer_has in (("on-by-off", with_look, off), ("off-by-on", without, on)):
        viewer = work / f"look-{tag}"
        install(viewer, fixtures, *look)
        played = work / f"look-{tag}.txt"
        out = run_game(environment(viewer, settings_for(**viewer_has), MEMORIES_PLAY=str(file), MEMORIES_RECORD=str(played),
                                   MEMORIES_REPLAY_STRICT="1"), work / f"look-{tag}.log")
        assert not differs(out), f"{tag}: a look-only mod was told: {differs(out)}"
        played_set = facts(played, "mod-set")["mod-set"]
        # The viewer's own choice stands: a play from boot does not turn a look-only mod on or off.
        assert ("audio-replace" in played_set) == bool(viewer_has["mod.audio-replace"]), (tag, played_set)
        assert checked(file, played, f"a look-only mod, {tag}") > 500
    # A viewer who does not have it at all: a look-only mod is no difference from boot.
    out = run_game(environment(work / "look-bare", settings_for(), MEMORIES_PLAY=str(with_look), MEMORIES_REPLAY_STRICT="1"),
                   work / "look-bare.log")
    assert not differs(out), differs(out)
    # The presentation mods that count.
    counted = ["image-assets"] + (["x64-gate-textures"] if (fixtures / "x64-gate-textures").is_dir() else [])
    pictured = record_from_boot_item(work, "picture-on", {**SHIPPED_OFF, **{f"mod.{name}": 1 for name in counted}},
                                     prepare=lambda user: install(user, fixtures, *counted))
    kinds = facts(recording_lines(pictured), "mod-set")["mod-set"]
    assert all(re.search(rf"(^| ){name}=[0-9a-f]{{8}}/data/", kinds) for name in counted), kinds
    if "x64-gate-textures" in counted:
        assert hashes(pictured) != hashes(without), "a texture pack did not change the frames of a recording: it may be look-only"
    played = work / "picture-played.txt"
    out = run_game(environment(work / "picture-bare", settings_for(), MEMORIES_PLAY=str(pictured), MEMORIES_RECORD=str(played)),
                   work / "picture-bare.log")
    assert sorted(re.findall(r"mod (\S+) 1\.0: recorded, not installed here", "\n".join(differs(out)))) == sorted(counted), differs(out)
    # The recording names the mods that paint over the pictures, so that a play that lacks them knows why its frame hashes are
    # not the recording's: it compares none (out of step, recorder.c) and says so, whatever the pack did to the frames.
    assert sorted(facts(recording_lines(pictured), "mod-pictures")["mod-pictures"].split()) == sorted(counted), facts(recording_lines(pictured), "mod-pictures")
    assert "mod-pictures" not in facts(recording_lines(with_look), "mod-pictures"), "a look-only mod was listed as one that paints over the pictures"
    assert "out of step" not in out and "Replay out of step" not in out, "a play without the texture pack was told to be out of step"
    assert re.search(r"the frame hashes are not compared: this game's texture packs or images are not the recording's \(([^)]*)\)", out), \
        "the log does not say why no hash was compared"
    assert "frames checked" not in out, out[-400:]
    if "x64-gate-textures" in counted:
        # Without the skip the hashes really differ (the pack recolours the screens), so the check would have cried at once.
        assert not replay.check(replay.Replay(pictured), played), "the frames of a play without the pack are the recording's: no control"
    print(f"player_replay_test: a look-only mod (audio-replace) on in one run and off in the other: no difference, same frames; "
          f"{' and '.join(counted)} count")


def textures_do_not_reach_guest_ram(work: Path) -> None:
    """A texture pack changes the frames, not the guest's RAM: the repo's x64-data-mods recording, a duel under the
    recolored sheets, is played with the pack, without it and with it again, each taking a state every 60 VBlanks
    (MEMORIES_RECORD_STATES), and the guest RAM is compared at every checkpoint the three share. The frame hashes
    show the pack was on (on and off apart, on and on again the same). The 15 bytes at 0x801E006C this case once
    found apart (at 3 of 94 checkpoints, VBlanks 5059 to 5179) are attributed to the sound driver's copy of the last
    request's words that its builder never writes (0x801E005C.., sound.h, SD_COMMAND_CLEAR), which held what host
    code had left on the game stack; they were not a read-back picture. Needs the disc's files at game/DATA (the
    pack is made from them)."""
    if not (ROOT / "game/DATA").is_dir():
        print("player_replay_test: textures and guest RAM: skipped (no game/DATA)")
        return
    source = ROOT / "tests/pc/replays/x64-data-mods"
    checkpoints, hashes = {}, {}
    for name in ("on", "off", "on-again"):
        folder = work / f"ram-{name}-replay"
        shutil.copytree(source, folder, ignore=shutil.ignore_patterns("__pycache__"))
        game = replay.Replay(folder)
        if name == "off":
            game.meta["header"]["mods"] = [mod for mod in game.meta["header"]["mods"] if mod != "x64-gate-textures"]
        played = replay.play_recorded(game, EXE, work / f"ram-{name}", 900, {"MEMORIES_RECORD_STATES": "60"})
        assert played, f"the {name} play did not end as recorded"
        parsed = replay.parse(played)
        hashes[name] = parsed["H"]
        checkpoints[name] = {index: Path(state) for index, (_, state) in parsed["S"].items()}
    apart = sum(1 for key, value in hashes["on"].items() if hashes["off"].get(key) != value)
    assert apart, "the play without the pack has the same frames: the pack was not on, and the RAMs say nothing"
    assert hashes["on"] == hashes["on-again"], "the play with the pack twice has other frames: no control"
    shared = sorted(set(checkpoints["on"]) & set(checkpoints["off"]) & set(checkpoints["on-again"]))
    assert len(shared) >= 90 and any(5059 <= index <= 5179 for index in shared), \
        f"too few checkpoints shared ({len(shared)}), or none in VBlanks 5059 to 5179"
    for index in shared:
        for name in ("on-again", "off"):
            difference = replay.first_ram_difference(checkpoints["on"][index], checkpoints[name][index])
            assert difference is None, \
                f"the play with the pack and the play {name} have other guest RAM at VBlank {index}: {difference}"
    for states in checkpoints.values():
        for state in states.values():
            state.unlink(missing_ok=True)
    print(f"player_replay_test: a texture pack moves {apart} of {len(hashes['on'])} frame hashes and leaves guest RAM "
          f"as it was at all {len(shared)} checkpoints (VBlanks {shared[0]} to {shared[-1]}; on, off, on again)")


def a_missing_mod_is_told_and_the_play_goes_on(work: Path, fixtures: Path, file: Path) -> None:
    """The replay of `mods_follow_the_replay` played by a viewer who lacks the data mod: one `differs` line, and the
    play goes on to its end, every frame the game's own (the mod changes no frame early on). With
    MEMORIES_REPLAY_STRICT=1 it is refused, exit status 3, before a frame is played."""
    text = settings_for(**{"mod.yamyi-mods": 0})
    for strict in (False, True):
        tag = "strict" if strict else "told"
        extra = {"MEMORIES_REPLAY_STRICT": "1"} if strict else {}
        played = work / f"missing-{tag}.txt"
        env = environment(work / f"missing-{tag}-user", text, MEMORIES_PLAY=str(file), MEMORIES_RECORD=str(played), **extra)
        code, out = run_status(env, work / f"missing-{tag}.log")
        if strict:
            assert code == 3, f"a strict play of a replay with a missing mod ended with {code}, not 3; see {work / 'missing-strict.log'}"
            assert "replay: refused" in out and "the recording ends" not in out
            # A refusal the game chose and explained: the crash monitor writes no report (on Windows it took the 3
            # for abort()'s).
            assert "report written to" not in out, "a strict refusal was reported as a crash"
        else:
            assert code == 0, f"the game ended with {code}"
            assert differs(out) == ["mod example-cards 1.0: recorded, not installed here"], differs(out)
            assert "the recording ends at VBlank" in out, "the play did not go on to the end"
            assert facts(played, "mod-set")["mod-set"].startswith("yamyi-mods="), "the mods that are here were not the replay's"
    print("player_replay_test: a missing mod: one difference line and the play goes on; strict refuses with status 3")


def mods_from_a_state(work: Path, fixtures: Path) -> None:
    """A replay from a start state (Game > Record replay, at run time) carries the mods too, and the state loaded
    at its start is checked against them (Mods_Signature, state.c): recorded with a data mod, a code mod and a
    look-only mod on, played by a viewer who has all three off, it plays frame for frame, which is only so if
    the replay's mods and options are what the state was made with (a look-only mod is set as recorded here,
    not left the viewer's). The code mod reads its file as the game starts, its name colors being on: that is the replay's own, under
    replays/.playing/mod-data, and the viewer's is as it was. A viewer who lacks the look-only mod cannot load
    the state: the replay stops with a notice that names the mod."""
    file = work / "mods-state.yfmreplay"
    user = work / "mods-state-user"
    (user / "decks").mkdir(parents=True)
    install(user, fixtures, "example-cards", "audio-replace")
    on = {"mod.example-cards": 1, "mod.audio-replace": 1, "mod.yamyi-mods": 1, "mod.yamyi-mods.drop_rows": 7,
          "mod.yamyi-mods.rarity_name_colors": 1}
    game = yfm_control.Game(EXE, out=work / "mods-state", env={"MEMORIES_USER_DIR": str(user), "SDL_AUDIODRIVER": "dummy",
                                                             "MEMORIES_INPUT": "700:0008,706:0000,800:4000,806:0000"},
                            settings={**SHIPPED_OFF, **on})
    try:
        game.wait_until(lambda g: g.info()["frame"] >= 600, 3000, what="frame 600")
        start_recording(game, file)
        game.wait_until(lambda g: g.info()["frame"] >= 1300, 3000, what="frame 1300")
        game.command("record stop")
        game.quit()
    finally:
        game.close()
    lines = whole_replay(file)
    recorded = facts(lines, *MOD_FACTS)
    assert "start state start.state" in lines
    assert re.search(r"audio-replace=[0-9a-f]{8}/look/1\.0", recorded["mod-set"]), recorded
    assert "mod.yamyi-mods.drop_rows=7" in recorded["mod-settings"].split(), recorded
    log = lines_put_together((work / "mods-state" / "game.log").read_text(encoding="utf-8", errors="replace"))
    began = re.search(r"record: recording to .+? from a state taken at VBlank \d+ \(the mods hashed in ([0-9.]+) ms(?:, their data copied in [0-9.]+ ms)?\)", log)
    assert began and float(began.group(1)) >= 0.0, "the line that begins the recording does not say how long the mods took"
    viewer = work / "mods-state-viewer"
    install(viewer, fixtures, "example-cards", "audio-replace")
    ini = viewer / "mod-data/yamyi-mods/card_name_color.ini"
    ini.parent.mkdir(parents=True)
    ini.write_text("the viewer's own file\n", encoding="utf-8")
    text = settings_for(**{"mod.example-cards": 0, "mod.audio-replace": 0, "mod.yamyi-mods": 0, "mod.yamyi-mods.drop_rows": 3})
    data_before, mods_before = tree_digest(viewer / "mod-data"), tree_digest(viewer / "mods")
    # What an earlier play left in the replay's own mod-data cannot change this one: the folder is emptied at the start.
    stale = viewer / "replays/.playing/mod-data/yamyi-mods"
    stale.mkdir(parents=True)
    (stale / "card_name_color.ini").write_text("stale from an earlier play\n", encoding="utf-8")
    (stale / "left-over.txt").write_text("stale\n", encoding="utf-8")
    played = work / "mods-state-played.txt"
    out = run_game(environment(viewer, text, MEMORIES_PLAY=str(file), MEMORIES_RECORD=str(played), MEMORIES_REPLAY_STRICT="1"),
                   work / "mods-state-play.log")
    assert "3 mods and " in out and not differs(out), (differs(out), out[-600:])
    assert "could not be loaded" not in out, "the start state was refused with the replay's mods on"
    assert facts(played, *MOD_FACTS) == recorded, (facts(played, *MOD_FACTS), recorded)
    assert tree_digest(viewer / "mod-data") == data_before and tree_digest(viewer / "mods") == mods_before
    inside = viewer / "replays/.playing/mod-data/yamyi-mods/card_name_color.ini"
    assert inside.is_file() and not inside.read_text(encoding="utf-8", errors="replace").startswith(("the viewer's", "stale")), \
        "the code mod's file was not the replay's, made fresh"
    assert not (inside.parent / "left-over.txt").exists(), "a file of an earlier play was still in the replay's mod-data"
    assert checked(file, played, "a replay from a start state, the viewer's mods off") > 500
    # A viewer without the look-only mod: its manifest is part of what the state checks, so the state is refused.
    bare = work / "mods-state-bare"
    install(bare, fixtures, "example-cards")
    out = run_game(environment(bare, text, MEMORIES_PLAY=str(file), MEMORIES_DUMP_FRAME="400",
                               MEMORIES_DUMP_PATH=str(work / "mods-state-bare.ppm")), work / "mods-state-bare.log")
    assert differs(out) == ["mod audio-replace 1.0: recorded, not installed here"], differs(out)
    assert "Its start state could not be loaded" in out and "This game differs from the recording: mod audio-replace 1.0" in out, out[-800:]
    print("player_replay_test: a replay from a start state plays with its mods (a look-only one too), "
          "and the refused state names the missing mod")


def a_play_that_stops_keeps_the_replays_mods(work: Path, file: Path) -> None:
    """A play can stop and the game go on in the same process (here a host action: the control channel's `load`).
    The fixed settings go back to the viewer's, but the replay's mods stay on until the game restarts, and the
    notice says so; the viewer's settings.txt never gets a value of the replay's, though the game saves it during
    the play and again after the stop (MEMORIES_REPLAY_SAVE_AT), and its mods folder and mod-data/ are as they were."""
    viewer = work / "keep-viewer"
    text = settings_for(**{"mod.example-cards": 0, "mod.yamyi-mods": 0, "mod.yamyi-mods.drop_rows": 3})
    install(viewer, work / "mod-fixtures", "example-cards")
    settings_bytes = primed_settings(viewer, text, work, "keep")
    settings_file = work / "keep-settings.txt"
    settings_file.write_bytes(settings_bytes)
    mods_before = tree_digest(viewer / "mods")
    game = yfm_control.Game(EXE, out=work / "keep", settings={},
                            env={"MEMORIES_PLAY": str(file), "MEMORIES_USER_DIR": str(viewer), "MEMORIES_SETTINGS": str(settings_file),
                                 "MEMORIES_REPLAY_SAVE_AT": "150,450", "SDL_AUDIODRIVER": "dummy"})
    log_path = work / "keep" / "game.log"
    try:
        game.step(300)
        # The game's output reaches the file through the crash monitor's relay, a little after the channel's reply.
        before = log_until(log_path, lambda text: "2 mods and " in text and "follow the recording" in text)
        assert "2 mods and " in before and "follow the recording" in before and "replay is over" not in before
        assert settings_file.read_bytes() == settings_bytes, "the game saved the replay's mods during the play"
        try:
            game.command(f"load {work / 'no-such.state'}")
            raise AssertionError("a state that is not there was loaded")
        except yfm_control.ControlError:
            pass
        game.step(10)
        stopped = log_path.read_text(encoding="utf-8", errors="replace")
        assert "the player's own game settings are back" in stopped, stopped[-600:]
        assert "the replay's mods stay on until the game restarts" in stopped, "the stop does not say the mods stay"
        assert re.search(r"saves go to .*?\.playing.*?progress and mod data to .*?\.playing[^,]*, never the player's own", stopped), \
            "after the stop the saves and the mod data are not the replay's own copy"
        assert "Anything saved now goes to the replay's own copy and is lost" in stopped, "the notice does not say saves are not kept"
        assert "stay that way until then" in stopped, "the notice does not say the mods stay"
        game.step(250)   # past the save after the stop: the game saves its settings with the replay's mods on
        saves = log_path.read_text(encoding="utf-8", errors="replace").count("the settings were saved at VBlank")
        assert saves == 2, f"the game saved {saves} times, not during the play and after the stop"
        game.quit()
    finally:
        game.close()
    assert settings_file.read_bytes() == settings_bytes, "the viewer's settings.txt got a value of the replay's"
    assert tree_digest(viewer / "mods") == mods_before
    print("player_replay_test: a play stopped by a host action keeps the replay's mods until a restart, and says so; "
          "the viewer's settings.txt is as it was after saves during and after it")


def a_file_from_before_the_mod_lines_plays(work: Path, file: Path) -> None:
    """A replay made before the mods' lines (`F mods:` and nothing else of them: every file from #540 on) plays
    with those ids on and the others off, and with no hash, version or option to compare, so nothing is told even
    when strict: the frames are as recorded."""
    def before(data: bytes) -> bytes:
        keep = [line for line in data.decode().splitlines()
                if not line.startswith(("F mod-set: ", "F mod-settings: ", "F mod-signature: ", "F data-signatures: "))]
        return ("\n".join(keep) + "\n").encode()

    old = altered(file, work / "old-mods.yfmreplay", "recording.txt", before)
    viewer = work / "old-viewer"
    install(viewer, work / "mod-fixtures", "example-cards")
    played = work / "old-played.txt"
    out = run_game(environment(viewer, settings_for(**{"mod.example-cards": 0, "mod.yamyi-mods": 0}), MEMORIES_PLAY=str(old),
                               MEMORIES_RECORD=str(played), MEMORIES_REPLAY_STRICT="1"), work / "old-play.log")
    assert "2 mods and 0 of their settings follow the recording" in out, out[-800:]
    assert not differs(out), differs(out)
    assert sorted(word.split("=")[0] for word in facts(played, "mod-set")["mod-set"].split()) == ["example-cards", "yamyi-mods"],         "the ids of F mods: were not turned on"
    assert checked(old, played, "a file from before the mods' lines") > 500
    print("player_replay_test: a file from before the mod lines plays with its F mods ids and nothing compared")


NAMES_FRAMES = 4400   # the first duel's first card name is drawn at frame 4105 (tests/pc/replays/first-duel's pads)


def names_presses() -> str:
    """The pads of the repository's first-duel replay as MEMORIES_INPUT presses (the virtual clock counts VBlanks and
    frames together): a game that reaches the first duel and draws card names, which Yamyi Mods' name colors change."""
    presses = []
    for line in (ROOT / "tests/pc/replays/first-duel/recording.txt").read_text(encoding="utf-8").splitlines():
        if line.startswith("I "):
            _, index, bits, *_ = line.split()
            presses.append(f"{int(index)}:{bits}")
    return ",".join(presses)


def tiers_ini(color: str) -> str:
    """A card_name_color.ini that gives every card name one color (Yamyi Mods reads it when the first name is drawn)."""
    tiers = "".join(f"{name} = {color}\n" for name in
                    ("undroppable_color", "legendary_color", "ultra_rare_color", "super_rare_color", "rare_color",
                     "uncommon_color", "default_color"))
    return ("[tiers]\nlegendary_threshold = 2\nultra_rare_threshold = 5\nsuper_rare_threshold = 7\nrare_threshold = 11\n"
            "uncommon_threshold = 16\n" + tiers + "\n[Colors]\nwhite = 0\nyellow = 1\nblue = 2\ngreen = 3\ngrey = 4\norange = 5\n"
            "red = 6\nmagenta = 7 (255,0,255)\n")


def write_ini(user: Path, text: str, mod: str = "yamyi-mods", extra: dict[str, bytes] | None = None) -> None:
    folder = user / "mod-data" / mod
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "card_name_color.ini").write_text(text, encoding="utf-8", newline="")
    for name, data in (extra or {}).items():
        (folder / name).write_bytes(data)


def without_data(file: Path, out: Path) -> Path:
    """The same file as one from before the mod-data entries: no entry, no `F mod-data:` line, no `mod_data` field."""
    with zipfile.ZipFile(file) as source, zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as copy:
        for item in source.infolist():
            if item.filename.startswith("mod-data/"):
                continue
            data = source.read(item)
            if item.filename == "recording.txt":
                data = b"".join(line for line in data.splitlines(True) if not line.startswith(b"F mod-data: "))
            elif item.filename == "replay.json":
                meta = json.loads(data)
                meta["header"].pop("mod_data", None)
                data = json.dumps(meta, indent=1).encode()
            copy.writestr(item, data)
    return out


def out_of_step_notice(text: str) -> str:
    found = re.findall(r"memories-pc: replay: Replay out of step: (.*)", text)
    return found[0] if found else ""


def mod_data_is_in_the_replay(work: Path) -> Path:
    """A code mod's own folder is in the replay (#523, notes/replays.md, "A mod's data"). Yamyi Mods draws every card
    name in the color its ini says when the first name is drawn. Recorded from boot with the ini changed (every name
    red), the replay carries it as `mod-data/yamyi-mods/card_name_color.ini`, `F mod-data:` and replay.json's `mod_data`.
    A viewer whose own ini is another one (every name blue), with the mod off in its settings.txt, plays it frame for
    frame: the replay's ini is what the mod reads (under replays/.playing, which holds nothing of an earlier play and
    nothing a stranger's file names for a mod that is not in it), and the viewer's folder is byte for byte as it was.
    The same file without its mod-data (as every file from before) parts from its recording where the first name is drawn,
    and that is what the copy is for."""
    on = {"mod.yamyi-mods": 1, "mod.yamyi-mods.rarity_name_colors": 1}
    red, blue = tiers_ini("red"), tiers_ini("blue")
    file = record_from_boot_item(work, "data-boot", {**SHIPPED_OFF, **on}, presses=names_presses(), frames=NAMES_FRAMES,
                                 prepare=lambda user: write_ini(user, red))
    lines = recording_lines(file)
    data = facts(lines, "mod-data")["mod-data"]
    assert re.fullmatch(rf"yamyi-mods=copied/1/{len(red.encode())}/[0-9a-f]{{8}}/0", data), data
    with zipfile.ZipFile(file) as archive:
        names = set(archive.namelist())
        assert archive.read("mod-data/yamyi-mods/card_name_color.ini") == red.encode(), "the ini in the file is not the recorded one"
        header = json.loads(archive.read("replay.json"))["header"]
    assert {n for n in names if n.startswith("mod-data/")} == {"mod-data/yamyi-mods/card_name_color.ini"}, sorted(names)
    assert header["mod_data"] == {"yamyi-mods": data.split("=", 1)[1]}, header
    log = (work / "data-boot" / "game.log").read_text(encoding="utf-8", errors="replace")
    began = re.search(r"record: recording to .+? from boot \(the mods hashed in [0-9.]+ ms, their data copied in ([0-9.]+) ms\)", log)
    assert began, "the line that begins the recording does not say how long the data took"
    assert "the data of yamyi-mods is in the replay: 1 files" in log, log[-800:]
    print(f"player_replay_test: from boot the replay carries the mod's ini ({len(red)} bytes copied in {began.group(1)} ms)")

    # The viewer: its own ini is another one, and the mod is off in its settings.txt.
    stranger = work / "data-stranger.yfmreplay"
    with zipfile.ZipFile(file) as source, zipfile.ZipFile(stranger, "w", zipfile.ZIP_DEFLATED) as copy:
        for item in source.infolist():
            copy.writestr(item, source.read(item))
        # What a stranger's file may add: a mod that is not in the file's mod set, and a folder inside the mod's own.
        copy.writestr("mod-data/ghost/x.ini", b"nobody's\n")
        copy.writestr("mod-data/yamyi-mods/sub/deep.ini", b"inside\n")
    viewer = work / "data-viewer"
    write_ini(viewer, blue)
    text = settings_for(**{"mod.yamyi-mods": 0, "mod.yamyi-mods.rarity_name_colors": 0})
    before = tree_digest(viewer / "mod-data")
    playing = viewer / "replays/.playing/mod-data"
    for stale in (playing / "yamyi-mods/left-over.txt", playing / "ghost/old.ini"):
        stale.parent.mkdir(parents=True, exist_ok=True)
        stale.write_text("stale\n", encoding="utf-8")   # what an earlier play left, and what the sweep of leftovers never touches
    played = work / "data-played.txt"
    out = run_game(environment(viewer, text, MEMORIES_PLAY=str(stranger), MEMORIES_RECORD=str(played), MEMORIES_REPLAY_STRICT="1"),
                   work / "data-play.log")
    assert not differs(out) and "out of step" not in out, (differs(out), out_of_step_notice(out))
    assert "the data of yamyi-mods is the replay's: 1 files" in out, out[-800:]
    assert tree_digest(viewer / "mod-data") == before, "the play changed the viewer's own mod-data"
    unpacked = playing / "yamyi-mods/card_name_color.ini"
    assert unpacked.read_bytes() == red.encode() and not (playing / "yamyi-mods/left-over.txt").exists(), "the replay's folder is not fresh"
    assert not (playing / "ghost").exists() and not (playing / "yamyi-mods/sub").exists(), "an entry the file had no right to was unpacked"
    assert sorted(p.name for p in (playing / "yamyi-mods").iterdir()) == ["card_name_color.ini"]
    count = checked(file, played, "the replay's own ini, the viewer's another")
    assert count > 4000, count
    assert "frames checked: all as recorded" in out
    print("player_replay_test: a viewer with another ini plays it frame for frame; its own mod-data is as it was, "
          "and a stranger's extra entries are not unpacked")

    # The control: the file without its mod-data parts where the first name is drawn (the viewer's ini is not read either).
    bare = without_data(file, work / "data-bare.yfmreplay")
    out = run_game(environment(viewer, text, MEMORIES_PLAY=str(bare), MEMORIES_REPLAY_STRICT="1"), work / "data-bare.log")
    found = OUT_OF_STEP.findall(out)
    assert found, "the replay without its mod-data did not part: the copy proves nothing"
    assert 4000 < int(found[0][1]) < 4400, found[0]
    assert tree_digest(viewer / "mod-data") == before
    print(f"player_replay_test: without the entries the same play parts at frame {found[0][1]}")
    return file


def a_scripts_data_is_in_the_replay(work: Path) -> None:
    """A script's own folder too (yfm.save), before its first line runs. This one reads a number there, writes the file with 1
    when there is none, and clears the screen to that much red at every frame, which the frames' hashes hold. Recorded from
    boot and from here with 200 in the file; played by a viewer who has 100 and the mod off."""
    def player(user: Path, number: int) -> None:
        folder = user / "mods/script-data"
        folder.mkdir(parents=True)
        (folder / "mod.json").write_text(json.dumps({"id": "script-data", "name": "Script data", "version": "1.0", "enabled": False,
                                                     "script": "main.lua", "script_game": True}), encoding="utf-8")
        (folder / "main.lua").write_text(
            "local text = yfm.save.read('number.txt')\n"
            "if not text then text = '1' yfm.save.write('number.txt', text) end\n"
            "local number = tonumber(text)\n"
            "function frame() yfm.game.write('gGraphics_bClearRed', 'u8', 0, number) end\n", encoding="utf-8")
        (user / "mod-data/script-data").mkdir(parents=True)
        (user / "mod-data/script-data/number.txt").write_text(str(number), encoding="utf-8")

    def plays(file: Path, tag: str, least: int) -> None:
        with zipfile.ZipFile(file) as archive:
            assert archive.read("mod-data/script-data/number.txt") == b"200", "the file in the replay is not the recorded one"
        viewer, played = work / f"{tag}-viewer", work / f"{tag}-played.txt"
        player(viewer, 100)
        before = tree_digest(viewer / "mod-data")
        out = run_game(environment(viewer, settings_for(**{"mod.script-data": 0}), MEMORIES_PLAY=str(file), MEMORIES_RECORD=str(played),
                                   MEMORIES_REPLAY_STRICT="1"), work / f"{tag}-play.log")
        assert not differs(out) and "out of step" not in out, (differs(out), out_of_step_notice(out))
        assert tree_digest(viewer / "mod-data") == before, "the play changed the viewer's own mod-data"
        assert (viewer / "replays/.playing/mod-data/script-data/number.txt").read_bytes() == b"200"
        count = checked(file, played, f"{tag}: a script's own file, the viewer's another")
        assert count > least, count

    boot = record_from_boot_item(work, "script-boot", {**SHIPPED_OFF, "mod.script-data": 1}, prepare=lambda user: player(user, 200))
    plays(boot, "script-boot", 1000)
    out = run_game(environment(work / "script-boot-viewer", settings_for(**{"mod.script-data": 0}),
                               MEMORIES_PLAY=str(without_data(boot, work / "script-bare.yfmreplay"))), work / "script-bare.log")
    assert OUT_OF_STEP.findall(out), "the replay without the script's file did not part: the copy proves nothing"
    here, user = work / "script-here.yfmreplay", work / "script-here-player"
    player(user, 200)
    game = yfm_control.Game(EXE, out=work / "script-here", env={"MEMORIES_USER_DIR": str(user), "SDL_AUDIODRIVER": "dummy"},
                            settings={**SHIPPED_OFF, "mod.script-data": 1})
    try:
        game.wait_until(lambda g: g.info()["frame"] >= 1000, 3000, what="frame 1000")
        start_recording(game, here)
        game.step(150)
        game.command("record stop")
        wait_for_pack(here)
        game.quit()
    finally:
        game.close()
    plays(here, "script-here", 100)
    print("player_replay_test: a script plays with the file it was recorded with, from boot and from here")


def a_scripts_work_is_in_step(work: Path) -> None:
    """yfm.work: the answer of a script's long work comes in the frame it came in as recorded, though no state holds the
    work. The script asks again and again; an answer takes 80 frames, and is a pixel of the video memory, which the frames' hashes hold. Recorded
    from boot, and from here while a work is under way; each is played by a new process, whose own works are elsewhere when
    the state is loaded."""
    script = """
local busy, began, f, red = false, 0, 0, 0
local area = yfm.game.buffer(8) -- one pixel, in a corner that the game's own screens do not use
yfm.game.copy(area, string.pack("<i2i2i2i2", 1022, 511, 1, 1))
local pixel = yfm.game.buffer(4)
local function begin()
    busy, began, red = true, f, 0
    yfm.log("work: begins")
    yfm.work(function()
        local n = 0
        for i = 1, 500000 do n = (n * 31 + i) % 251 end
        return n
    end, function(n)
        busy, red = false, 40 + n % 200
        yfm.log("work: %d after %d frames", n, f - began)
    end)
end
function reset()
    yfm.log("work: loaded, busy %s for %d frames", tostring(busy), f - began)
    begin()
end
function frame()
    f = f + 1
    if red > 0 and f - began > 170 then begin() end
    yfm.game.copy(pixel, string.pack("<I4", red))
    yfm.game.call("LoadImage", area, pixel)
end
begin()
"""

    def player(user: Path) -> None:
        folder = user / "mods/script-work"
        folder.mkdir(parents=True)
        (folder / "mod.json").write_text(json.dumps({"id": "script-work", "name": "Script work", "version": "1.0", "enabled": False,
                                                     "script": "main.lua", "script_game": True}), encoding="utf-8")
        (folder / "main.lua").write_text(script, encoding="utf-8")

    def said(log: Path) -> list[str]:
        return re.findall(r"script-work: work: (.*)", log.read_text(encoding="utf-8", errors="replace"))

    def plays(file: Path, tag: str, least: int) -> list[str]:
        viewer, played, log = work / f"{tag}-viewer", work / f"{tag}-played.txt", work / f"{tag}-played.log"
        player(viewer)
        out = run_game(environment(viewer, settings_for(**{"mod.script-work": 0}), MEMORIES_PLAY=str(file), MEMORIES_RECORD=str(played),
                                   MEMORIES_LOG=str(log), MEMORIES_TRACE="mods", MEMORIES_REPLAY_STRICT="1"), work / f"{tag}-play.log")
        assert not differs(out) and "out of step" not in out, (differs(out), out_of_step_notice(out))
        count = checked(file, played, f"{tag}: a script's long work")
        assert count > least, count
        return said(log)

    trace = {"MEMORIES_TRACE": "mods", "MEMORIES_LOG": str(work / "work-boot.log")}
    boot = record_from_boot_item(work, "work-boot", {**SHIPPED_OFF, "mod.script-work": 1}, prepare=player, env=trace)
    told = [line for line in plays(boot, "work-boot", 1000) if "after" in line]
    told = told[1:]   # the first was begun before there was a frame, one earlier
    assert len(told) >= 3 and len(set(told)) == 1, told
    here, user, log = work / "work-here.yfmreplay", work / "work-here-player", work / "work-here/game.log"
    player(user)
    game = yfm_control.Game(EXE, out=work / "work-here", env={"MEMORIES_USER_DIR": str(user), "SDL_AUDIODRIVER": "dummy",
                                                              "MEMORIES_TRACE": "mods"},
                            settings={**SHIPPED_OFF, "mod.script-work": 1})
    try:
        game.wait_until(lambda g: g.info()["frame"] >= 1000 and said(log)[-1:] == ["begins"], 3000, what="a work under way")
        game.step(40)
        start_recording(game, here)
        game.step(600)
        game.command("record stop")
        wait_for_pack(here)
        game.quit()
    finally:
        game.close()
    recorded, played = said(log), plays(here, "work-here", 200)
    recorded = recorded[next(i for i, line in enumerate(recorded) if line.startswith("loaded")):]
    played = played[next(i for i, line in enumerate(played) if line.startswith("loaded")):]
    assert recorded[0].startswith("loaded, busy true for ") and recorded[0] != played[0], (recorded[0], played[0])
    assert recorded[1:5] == played[1:5] and recorded[4] == told[0], (recorded[:6], played[:6], told[0])
    print(f"player_replay_test: a script's long work is in step, from boot and from here: {told[0]}, {recorded[0]} and {played[0]}")


def mod_data_the_mod_keeps_out(work: Path, fixtures: Path) -> None:
    """`"replay_data": false` in a mod's manifest keeps its mod-data/ out of the replays made with it (a mod whose files are
    the player's own). A test-made copy of Yamyi Mods under another id (in a temp mods folder, never the build's) says so:
    the recording lists it as `optout` and carries no file; the start of a play says so in one `differs:` line, and the
    play, which reads no ini, parts: its out-of-step notice gives the reason."""
    source = EXE.parent / "mods/yamyi-mods"
    manifest = json.loads((source / "mod.json").read_text(encoding="utf-8"))
    manifest.update(id="yamyi-private", name="Yamyi private", replay_data=False)

    def install_private(user: Path) -> None:
        shutil.copytree(source, user / "mods/yamyi-private")
        (user / "mods/yamyi-private/mod.json").write_text(json.dumps(manifest), encoding="utf-8")

    on = {"mod.yamyi-private": 1, "mod.yamyi-private.rarity_name_colors": 1}
    red = tiers_ini("red")
    file = record_from_boot_item(work, "data-private", {**SHIPPED_OFF, **on}, presses=names_presses(), frames=NAMES_FRAMES,
                                 prepare=lambda user: (install_private(user), write_ini(user, red, "yamyi-private")))
    assert facts(recording_lines(file), "mod-data")["mod-data"] == "yamyi-private=optout"
    with zipfile.ZipFile(file) as archive:
        assert not [n for n in archive.namelist() if n.startswith("mod-data/")], archive.namelist()
        assert json.loads(archive.read("replay.json"))["header"]["mod_data"] == {"yamyi-private": "optout"}
    log = (work / "data-private" / "game.log").read_text(encoding="utf-8", errors="replace")
    assert "the data of yamyi-private is not in the replay: its manifest says" in log, log[-600:]
    viewer = work / "data-private-viewer"
    install_private(viewer)
    write_ini(viewer, tiers_ini("blue"), "yamyi-private")
    before = tree_digest(viewer / "mod-data")
    out = run_game(environment(viewer, settings_for(**{"mod.yamyi-private": 0}), MEMORIES_PLAY=str(file)), work / "data-private-play.log")
    assert differs(out) == ["mod-data: yamyi-private (the mod keeps it out of replays)"], differs(out)
    found = OUT_OF_STEP.findall(out)
    assert found and 4000 < int(found[0][1]) < 4400, "the play with no ini did not part where the first name is drawn"
    notice = out_of_step_notice(out)
    assert "the data of its mods is not all in the replay (yamyi-private (the mod keeps it out of replays))" in notice, notice
    assert tree_digest(viewer / "mod-data") == before
    # A viewer who STRICTly wants a replay that is whole is refused: a difference is a difference.
    code, text = run_status(environment(viewer, settings_for(**{"mod.yamyi-private": 0}), MEMORIES_PLAY=str(file),
                                        MEMORIES_REPLAY_STRICT="1"), work / "data-private-strict.log")
    assert code == 3 and "refused" in text, (code, text[-300:])
    print("player_replay_test: replay_data=false keeps a mod's data out, says so once at the start, and the notice names it")


def mod_data_over_the_cap(work: Path) -> None:
    """A folder over the replay's caps (a file over 16 MB here) is not copied: `big`, the play says so in one line and its
    out-of-step notice gives the reason; the viewer's own folder is not read."""
    red = tiers_ini("red")
    big = bytes(16 * 1024 * 1024 + 1)
    file = record_from_boot_item(work, "data-big", {**SHIPPED_OFF, "mod.yamyi-mods": 1, "mod.yamyi-mods.rarity_name_colors": 1},
                                 presses=names_presses(), frames=NAMES_FRAMES,
                                 prepare=lambda user: write_ini(user, red, extra={"big.bin": big}))
    data = facts(recording_lines(file), "mod-data")["mod-data"]
    assert re.fullmatch(rf"yamyi-mods=big/2/{len(red.encode()) + len(big)}", data), data
    with zipfile.ZipFile(file) as archive:
        assert not [n for n in archive.namelist() if n.startswith("mod-data/")], archive.namelist()
    log = (work / "data-big" / "game.log").read_text(encoding="utf-8", errors="replace")
    assert "the data of yamyi-mods is not in the replay: it is over the replay's caps" in log, log[-600:]
    viewer = work / "data-big-viewer"
    write_ini(viewer, tiers_ini("blue"))
    out = run_game(environment(viewer, settings_for(**{"mod.yamyi-mods": 0}), MEMORIES_PLAY=str(file)), work / "data-big-play.log")
    assert differs(out) == ["mod-data: yamyi-mods (too big to be in the replay)"], differs(out)
    assert "yamyi-mods (too big to be in the replay)" in out_of_step_notice(out), out_of_step_notice(out)
    print("player_replay_test: a folder over the caps is marked big, not copied, and the play says so")


def mod_data_stays_the_replays_after_a_stop(work: Path) -> None:
    """A play that stops with the game going on (the control channel's `load`, a host action) keeps the replay's mod-data
    redirect. The play is stopped at frame 360, and the mod has not read its ini by then (its name colors are off), so
    what matters is what the mod does when it reads afterwards: its ini (the replay's, which the test takes away) is looked
    for under replays/.playing, its default file is written there, and the viewer's own mod-data/ (none at all here, so that a
    default file written into it would show) is never touched. The read is forced with the Library, whose table of drops needs it."""
    viewer = work / "data-stop-viewer"
    viewer.mkdir(parents=True, exist_ok=True)
    red = tiers_ini("red")
    file = record_from_boot_item(work, "data-stop-file", {**SHIPPED_OFF, "mod.yamyi-mods": 1}, prepare=lambda user: write_ini(user, red))
    game = yfm_control.Game(EXE, out=work / "data-stop", settings={**SHIPPED_OFF, "mod.yamyi-mods": 0},
                            env={"MEMORIES_PLAY": str(file), "MEMORIES_USER_DIR": str(viewer), "SDL_AUDIODRIVER": "dummy"})
    log_path = work / "data-stop" / "game.log"
    inside = viewer / "replays/.playing/mod-data/yamyi-mods/card_name_color.ini"
    try:
        game.step(300)
        assert inside.read_text(encoding="utf-8") == red, "the replay's ini was not unpacked at the start"
        try:
            game.command(f"load {work / 'no-such.state'}")
            raise AssertionError("a state that is not there was loaded")
        except yfm_control.ControlError:
            pass
        game.step(60)
        stopped = log_path.read_text(encoding="utf-8", errors="replace")
        assert re.search(r"mod data to .*?\.playing[^,]*, never the player's own", stopped), "after the stop the mod data is not the replay's own copy"
        assert not (viewer / "mod-data").exists()
        # Past the stop, the mod reads for the first time: its ini is not there (the replay's is taken away), so it writes its
        # default file, and where that goes says which folder it read.
        inside.unlink()
        game.poke("gLibrary_abCardChest", bytes([1]) * 722)
        game.goto("library")
        game.step(300)
        assert inside.is_file() and inside.stat().st_size > 5000, "the mod's read after the stop did not reach the replay's folder"
        assert not (viewer / "mod-data").exists(), "a mod that read after the stop made its file in the viewer's own mod-data"
        game.quit()
    finally:
        game.close()
    assert not (viewer / "mod-data").exists()
    print("player_replay_test: after a stop the mod's first read is of the replay's folder (its default file is written there), "
          "and the viewer's own mod-data/ is not made")


def wait_for_pack(file: Path, timeout: float = 120) -> None:
    """A recording that was stopped (`record stop`) is packed on a thread of its own: the file is there when its parts folder is gone."""
    deadline = time.monotonic() + timeout
    parts = Path(str(file) + ".parts")
    while time.monotonic() < deadline:
        if file.is_file() and not parts.exists():
            return
        time.sleep(0.2)
    raise AssertionError(f"{file} was not packed")


def mod_data_from_here(work: Path) -> None:
    """A recording from here (F8, a start state) carries the mod's ini as well, and says when it cannot. Yamyi Mods reads its ini
    when the first card name is drawn (frame 4105 of these pads). A game that is past it records with the changed ini (every
    name red), and a viewer with another ini (blue) and the mod off plays it frame for frame, its own mod-data/ as it was. Then
    the ini is edited, a file the mod read that is not what it read: the next F8 says `changed`, copies nothing, and the play
    says so at its start. A game with no ini at all, where the mod writes its default file and reads it back, is not `changed`:
    that file is copied."""
    on = {"mod.yamyi-mods": 1, "mod.yamyi-mods.rarity_name_colors": 1}
    red, blue = tiers_ini("red"), tiers_ini("blue")
    user = work / "data-here-player"
    write_ini(user, red)
    first, second = work / "data-here-a.yfmreplay", work / "data-here-b.yfmreplay"
    game = yfm_control.Game(EXE, out=work / "data-here", env={"MEMORIES_INPUT": names_presses(), "MEMORIES_USER_DIR": str(user),
                                                              "SDL_AUDIODRIVER": "dummy"},
                            settings={**SHIPPED_OFF, **on})
    try:
        game.wait_until(lambda g: g.info()["frame"] >= 4140, 6000, every=60, what="a card name drawn")
        start_recording(game, first)
        game.wait_until(lambda g: g.info()["frame"] >= 4300, 400, every=10, what="frame 4300")
        game.command("record stop")
        wait_for_pack(first)
        # The player edits the file the mod has read (another size and time), and records again.
        (user / "mod-data/yamyi-mods/card_name_color.ini").write_text(tiers_ini("green") + "# edited after the mod read it\n",
                                                                       encoding="utf-8", newline="")
        start_recording(game, second)
        game.step(20)
        game.command("record stop")
        wait_for_pack(second)
        game.quit()
    finally:
        game.close()
    lines = recording_lines(first)
    assert "start state start.state" in lines
    data = facts(lines, "mod-data")["mod-data"]
    assert re.fullmatch(rf"yamyi-mods=copied/1/{len(red.encode())}/[0-9a-f]{{8}}/0", data), data
    with zipfile.ZipFile(first) as archive:
        assert archive.read("mod-data/yamyi-mods/card_name_color.ini") == red.encode()
    log = (work / "data-here" / "game.log").read_text(encoding="utf-8", errors="replace")
    assert re.search(r"from a state taken at VBlank \d+ \(the mods hashed in [0-9.]+ ms, their data copied in [0-9.]+ ms\)", log), log[-600:]
    assert "the data of yamyi-mods is in the replay: 1 files" in log
    viewer = work / "data-here-viewer"
    write_ini(viewer, blue)
    text = settings_for(**{"mod.yamyi-mods": 0, "mod.yamyi-mods.rarity_name_colors": 0})
    before = tree_digest(viewer / "mod-data")
    played = work / "data-here-played.txt"
    out = run_game(environment(viewer, text, MEMORIES_PLAY=str(first), MEMORIES_RECORD=str(played), MEMORIES_REPLAY_STRICT="1"),
                   work / "data-here-play.log")
    assert not differs(out) and "out of step" not in out, (differs(out), out_of_step_notice(out))
    assert tree_digest(viewer / "mod-data") == before, "the play changed the viewer's own mod-data"
    assert (viewer / "replays/.playing/mod-data/yamyi-mods/card_name_color.ini").read_bytes() == red.encode()
    count = checked(first, played, "from here, with the replay's own ini and the viewer's another")
    assert count > 100, count
    # The ini edited after the mod read it: said, not copied.
    assert facts(recording_lines(second), "mod-data")["mod-data"] == "yamyi-mods=changed"
    with zipfile.ZipFile(second) as archive:
        assert not [n for n in archive.namelist() if n.startswith("mod-data/")], archive.namelist()
    assert "the data of yamyi-mods is not in the replay: a file the mod read has been changed since" in log, log[-800:]
    out = run_game(environment(viewer, text, MEMORIES_PLAY=str(second), MEMORIES_DUMP_FRAME="40",
                               MEMORIES_DUMP_PATH=str(work / "data-here-b.ppm")), work / "data-here-b-play.log")
    assert differs(out) == ["mod-data: yamyi-mods (it was changed after the mod read it)"], differs(out)
    assert tree_digest(viewer / "mod-data") == before

    # No ini at all: the mod writes its default file ("w", then "r"), which is its own and not a change.
    user = work / "data-here-default-player"
    user.mkdir()
    third = work / "data-here-c.yfmreplay"
    game = yfm_control.Game(EXE, out=work / "data-here-default", env={"MEMORIES_INPUT": names_presses(), "MEMORIES_USER_DIR": str(user),
                                                                      "SDL_AUDIODRIVER": "dummy"},
                            settings={**SHIPPED_OFF, **on})
    try:
        game.wait_until(lambda g: g.info()["frame"] >= 4140, 6000, every=60, what="a card name drawn")
        assert (user / "mod-data/yamyi-mods/card_name_color.ini").is_file(), "the mod did not write its default file"
        start_recording(game, third)
        game.step(20)
        game.command("record stop")
        wait_for_pack(third)
        game.quit()
    finally:
        game.close()
    data = facts(recording_lines(third), "mod-data")["mod-data"]
    assert re.fullmatch(r"yamyi-mods=copied/1/\d{4,}/[0-9a-f]{8}/0", data), data   # its default file: some KB
    print("player_replay_test: a recording from here carries the ini the mod read, says `changed` when it was edited after, "
          "and does not take a file the mod wrote and read back for a change")


def hostile_ini() -> bytes:
    """Bytes for a mod to parse that nobody wrote for it: very long lines (one of 300 000 bytes with no end of line), binary, NUL
    and 0xFF bytes, numbers that do not fit, signs where there are none, colors out of range, a section of 3000 cards."""
    return (b"[tiers]\n" + b"undroppable_color = " + b"9" * 20000 + b"\n" + b"A" * 100000 + b"\n" + bytes(range(256)) * 40 + b"\n" +
            b"legendary_threshold = 99999999999999999999999999\nlegendary_color = 99999999999999999999\ndefault_color = -5\n"
            b"uncommon_threshold = -99999999999999999999\nuncommon_color = 6\n"
            b"[Colors]\nred = 99999999999999999999 (999999999999,-5,1e99)\nx = 7 (255,0,255\ny = 8 (1,2,3)\nz = 1 (1,2,3,4)\n"
            b"w = -1 (1,2,3)\n" + b"n = 7 (" + b"1," * 5000 + b")\n"
            b"[rank_multipliers]\ns_a_pow = 99999999999999999999.99999999999999999\nb_c_d = -3\ns_a_tec = " + b"7" * 5000 + b"\n"
            b"[duelist_tier_multipliers]\ndefault = 1e99\n" + b"q" * 200 + b" = 3\n"
            b"[duelist_tiers]\nHeishin = nosuchtier\n" + b"z" * 400 + b" = default\n"
            b"[cards]\n" + b"1 = red\n" * 3000 + b"-1 = red\n0 = red\n99999999999999999999 = red\n= red\n= \n" +
            b"\x00" * 500 + b"x" * 300000)   # no end of line at the end of the file


def mod_data_hostile_ini(work: Path) -> None:
    """A replay's mod-data is someone's bytes (notes/modding.md): a hostile ini for Yamyi Mods, in the file from the recording
    and read by the recorder's own game and by the viewer's, does not crash either: both reach their end, and the play is as
    recorded."""
    on = {"mod.yamyi-mods": 1, "mod.yamyi-mods.rarity_name_colors": 1}
    bad = hostile_ini()
    file = record_from_boot_item(work, "data-hostile", {**SHIPPED_OFF, **on}, presses=names_presses(), frames=NAMES_FRAMES,
                                 prepare=lambda user: write_ini(user, "", extra={"card_name_color.ini": bad}))
    with zipfile.ZipFile(file) as archive:
        assert archive.read("mod-data/yamyi-mods/card_name_color.ini") == bad
    viewer = work / "data-hostile-viewer"
    write_ini(viewer, tiers_ini("blue"))
    played = work / "data-hostile-played.txt"
    out = run_game(environment(viewer, settings_for(**{"mod.yamyi-mods": 0}), MEMORIES_PLAY=str(file), MEMORIES_RECORD=str(played),
                               MEMORIES_REPLAY_STRICT="1"), work / "data-hostile-play.log")
    assert not differs(out) and "out of step" not in out, (differs(out), out_of_step_notice(out))
    assert "frames checked: all as recorded" in out, out[-600:]
    print(f"player_replay_test: a hostile ini ({len(bad)} bytes) is read by the recording game and the play, which reach their ends as recorded")


def hashes_of(file: Path) -> list[tuple[int, int, str]]:
    """The recording's H lines of a .yfmreplay: (VBlank, frame, hash)."""
    return [(int(line.split()[1]), int(line.split()[2]), line.split()[3])
            for line in recording_lines(file) if line.startswith("H ")]


def with_hashes_changed(file: Path, out: Path, which) -> Path:
    """The same .yfmreplay with the hash of every H line whose frame `which` accepts turned into another one."""
    def change(data: bytes) -> bytes:
        lines = data.decode().split("\n")
        for at, line in enumerate(lines):
            if line.startswith("H "):
                _, index, frame, value = line.split()
                if which(int(frame)):
                    lines[at] = f"H {index} {frame} {int(value, 16) ^ 1:016x}"
        return "\n".join(lines).encode()
    return altered(file, out, "recording.txt", change)


OUT_OF_STEP = re.compile(r"replay: out of step at VBlank (\d+) frame (\d+): recorded ([0-9a-f]{16}), got ([0-9a-f]{16})")
CHECKED = re.compile(r"replay: (\d+) frames checked: (all as recorded|first difference at frame (\d+))")


def play_the_check(work: Path, file: Path, tag: str, **extra: str) -> str:
    return run_game(environment(work / f"{tag}-user", MEMORIES_PLAY=str(file), **extra), work / f"{tag}.log")


def out_of_step_is_told_once(work: Path, file: Path) -> None:
    """The game tells the player, once, when a play of a player's replay no longer matches its recording (Recorder_Point,
    recorder.c). `file` is recorded from boot. Played as it is: no out-of-step line, and the end says every frame that has an
    H line was checked and was as recorded. With one H line changed (altered(), the file's own hashes are the ones
    that are wrong) exactly one `out of step` line, at that frame, with both hashes, and the play goes on to its end:
    the control channel's `info` says `replay playing` before it and `replay parted <frame>` after it, at the end of the line.
    MEMORIES_REPLAY_CHECK_EVERY=4 compares the recorded frames that are a multiple of 4 only: a line changed at one of
    them is found there, one changed at another is not looked at (and the end says how many were skipped), and a
    difference that stays is found at the next sampled frame. The check's cost is on the end line."""
    hashes = hashes_of(file)
    count = len(hashes)
    assert count > 500, count
    frames_seen = {}
    for _, frame, _ in hashes:
        frames_seen[frame] = frames_seen.get(frame, 0) + 1
    # One H line of its own frame to change, past the opening (frame 700 is the first press), a multiple of 4 and not.
    unique = [frame for _, frame, _ in hashes if frame_seen_once(frames_seen, frame) and frame > 760]
    target = next(frame for frame in unique if frame % 4 == 0)
    other = next(frame for frame in unique if frame % 4 == 1)

    out = play_the_check(work, file, "oos-same")
    assert "out of step" not in out and "Replay out of step" not in out, "an unchanged replay was told to be out of step"
    done = CHECKED.search(out)
    assert done and done.group(2) == "all as recorded" and int(done.group(1)) == count, (done and done.group(0), count)
    cost = re.search(r"the check cost ([0-9.]+) ms a frame on average \((\d+) hashes made", out)
    assert cost and int(cost.group(2)) == count, out[-500:]
    print(f"player_replay_test: out of step: {count} frames checked, all as recorded; the check cost {cost.group(1)} ms a frame")

    # A thinned file (every 7th H line kept, the shape replay.py's --update leaves): the points between have no line and are not
    # looked at; the end counts the kept lines, and none is out of step.
    def thin(data: bytes) -> bytes:
        kept, lines = 0, []
        for line in data.decode().split("\n"):
            if line.startswith("H "):
                kept += 1
                if kept % 7:
                    continue
            lines.append(line)
        return "\n".join(lines).encode()
    thinned = altered(file, work / "oos-thin.yfmreplay", "recording.txt", thin)
    out = play_the_check(work, thinned, "oos-thin")
    done = CHECKED.search(out)
    kept_count = len(hashes_of(thinned))
    assert kept_count == count // 7 and "out of step" not in out, (kept_count, count, out[-300:])
    assert done and done.group(2) == "all as recorded" and int(done.group(1)) == kept_count, (done and done.group(0), kept_count)
    print(f"player_replay_test: out of step: a thinned file (every 7th line) plays with {kept_count} frames checked, none out of step")

    changed = with_hashes_changed(file, work / "oos-one.yfmreplay", lambda frame: frame == target)
    # The control channel's own run of the same file: `info` before, at and after the frame it parts at.
    game = yfm_control.Game(EXE, out=work / "oos-one", env={"MEMORIES_PLAY": str(changed), "MEMORIES_USER_DIR": str(work / "oos-one-user"),
                                                            "SDL_AUDIODRIVER": "dummy"},
                            settings={"mod.3d-monsters": 0, "mod.hand-camera": 0})
    try:
        game.wait_until(lambda g: g.info()["frame"] >= target - 20, 3000, every=20, what="the frame before the difference")
        before = game.info()
        assert before["replay"] == "playing" and "replay_frame" not in before, before
        assert game.command("info").endswith(" replay playing"), game.command("info")
        game.wait_until(lambda g: g.info()["frame"] >= target + 5, 100, what="the frame after the difference")
        after = game.info()
        assert after["replay"] == "parted" and after["replay_frame"] == target, after
        assert game.command("info").endswith(f" replay parted {target}"), game.command("info")
        for _ in range(400):   # on, to the end of the recording: the game ends there and the channel closes
            try:
                game.step(100)
            except (yfm_control.ControlError, OSError):   # the game ended with the recording: Windows resets the channel
                break
        else:
            raise AssertionError("the play did not reach its end")
    finally:
        game.close()
    log = (work / "oos-one" / "game.log").read_text(encoding="utf-8", errors="replace")
    lines = OUT_OF_STEP.findall(log)
    assert len(lines) == 1 and int(lines[0][1]) == target, lines
    recorded_hash = next(value for _, frame, value in hashes_of(changed) if frame == target)
    original_hash = next(value for _, frame, value in hashes if frame == target)
    assert lines[0][2] == recorded_hash and lines[0][3] == original_hash != recorded_hash, (lines, recorded_hash, original_hash)
    assert log.count("Replay out of step") == 1 and "From frame %d the game no longer matches the recording" % target in log
    assert "the recording ends at VBlank" in log, "the play did not go on to its end"
    done = CHECKED.search(log)
    assert done and int(done.group(3)) == target, done and done.group(0)
    print(f"player_replay_test: out of step: one changed H line gave one line, at frame {target}; info said parted; the play went on")

    for tag, wanted, which in (("sampled", target, lambda frame: frame == target),
                               ("unsampled", None, lambda frame: frame == other),
                               ("persistent", None, lambda frame: frame >= other)):
        sampled = with_hashes_changed(file, work / f"oos-{tag}.yfmreplay", which)
        out = play_the_check(work, sampled, f"oos-{tag}", MEMORIES_REPLAY_CHECK_EVERY="4")
        found = OUT_OF_STEP.findall(out)
        done = CHECKED.search(out)
        skipped = re.search(r"replay: (\d+) frames with a hash were skipped \(MEMORIES_REPLAY_CHECK_EVERY=4\)", out)
        # Nothing is compared after a difference, so the frames skipped are those before it (a clean play: three in four).
        assert skipped and int(skipped.group(1)) >= (count * 3 // 4 - 2 if tag == "unsampled" else 100), (tag, out[-600:])
        if tag == "sampled":
            assert [int(line[1]) for line in found] == [target] and int(done.group(3)) == target, (tag, found)
        elif tag == "unsampled":
            assert not found and done.group(2) == "all as recorded", (tag, found, done and done.group(0))
            assert int(done.group(1)) < count // 3, "a check of every 4th frame looked at most of them"
        else:   # it stays from `other` on: found at the next frame that is a multiple of 4
            first = next(frame for _, frame, _ in hashes if frame >= other and frame % 4 == 0)
            assert [int(line[1]) for line in found] == [first] and first > other, (tag, found, first, other)
    print(f"player_replay_test: out of step, every 4th frame: found at a sampled frame ({target}), not at another ({other}, "
          f"and the end says so), a difference that stays at the next sampled one")


def frame_seen_once(frames_seen: dict[int, int], frame: int) -> bool:
    return frames_seen[frame] == 1


def deck_slots_are_in_the_replay(work: Path) -> None:
    """F6 and Game > Deck slots, while recording, wait for the next safe point of the recording, where the line
    `A <VBlank> <frame> deck-slots` is written and the list is opened (Recorder_DeckSlots); a play does the same at the
    same point, from the file, and ignores the viewer's own F6 (MEMORIES_DECKS_AT is the test's F6, routed through the
    same request). Here: a player's recording at the Free Duel screen, a forty-card deck poked in, MEMORIES_DECKS_AT
    asking at frame 1500; the list is answered with the pad (Down, Down, Cross, Circle, Circle: the game gets none of them
    while it is open). The recording does not end at it, its play (the viewer's own request at frame 1300, which must change
    nothing) gives every frame as recorded and no out-of-step line, and the same file without its A line parts."""
    file = work / "decks.yfmreplay"
    asked = 1500
    game = yfm_control.Game(EXE, out=work / "decks", env={"MEMORIES_USER_DIR": str(work / "decks-player"), "SDL_AUDIODRIVER": "dummy",
                                                          "MEMORIES_DECKS_AT": str(asked)},
                            settings={"mod.3d-monsters": 0, "mod.hand-camera": 0})
    try:
        game.step(900)   # the logos, the movie and the title
        game.poke("gDuel_awPlayerDeck", struct.pack("<40H", *range(1, 41)))
        game.poke("gLibrary_abCardChest", bytes([3]) * 722)
        game.goto("free_duel")
        game.step(60)
        assert game.info()["frame"] < asked - 100, game.info()
        start_recording(game, file)
        started = game.info()["frame"]   # the frames of the file count from here
        game.wait_until(lambda g: g.info()["frame"] >= asked + 30, 3000, every=10, what="the list open")
        for _ in range(2):
            game.press("down", hold=6, after=30)
        game.press("cross", hold=6, after=30)   # the list uses the slot (its message says so); Free Duel would pick an opponent
        game.press("circle", hold=6, after=30)
        game.press("circle", hold=6, after=60)
        game.step(300)
        game.command("record stop")
        game.quit()
    finally:
        game.close()
    lines = whole_replay(file)
    actions = [line for line in lines if line.startswith("A ")]
    assert len(actions) == 1 and re.fullmatch(r"A \d+ \d+ deck-slots", actions[0]), actions
    log = (work / "decks" / "game.log").read_text(encoding="utf-8", errors="replace")
    assert "is not part of a replay" not in log and "Recording stopped" not in log, "F6 ended the recording"
    asked_at = int(actions[0].split()[2])
    assert 0 <= asked_at - (asked - started) <= 6, (actions, asked, started)   # the point after the request: its own frame or a next
    # The play: the viewer's request of its own (a play counts its frames from its start state), long before the recorded one, is not
    # the replay's: it is dropped, once, with a line, and the frames are as recorded.
    played = work / "decks-played.txt"
    out = run_game(environment(work / "decks-viewer", MEMORIES_PLAY=str(file), MEMORIES_RECORD=str(played),
                               MEMORIES_DECKS_AT="20,60"), work / "decks-play.log")
    assert out.count("the deck slots asked for by the viewer are ignored while a replay plays") == 1, "the viewer's request was not dropped, once"
    assert "out of step" not in out, "the play parted from a recording that has its F6"
    assert checked(file, played, "F6 recorded and played back") > 100
    assert [line for line in played.read_text(encoding="utf-8").splitlines() if line.startswith("A ")] == actions, \
        "the play did not write the A line again at the same point"
    # Falsifiable: without the line the list never opens and the pads go to the game itself (the Cross picks an opponent).
    stripped = altered(file, work / "decks-stripped.yfmreplay", "recording.txt",
                       lambda data: "\n".join(line for line in data.decode().split("\n") if not line.startswith("A ")).encode())
    out = play_the_check(work, stripped, "decks-stripped")
    assert OUT_OF_STEP.search(out), "a replay without its A line did not part: its F6 changes no frame, so this test says nothing"
    print(f"player_replay_test: F6 is recorded ({actions[0]}) and played back frame for frame; without the line the play parts")


def settings_are_in_the_replay(work: Path) -> None:
    """A game setting changed while recording (Card drops, Use deck slots, Japanese buttons and the picture's aspect here, set by
    MEMORIES_REPLAY_SET_AT as the menu does between two frames) no longer ends the recording: it waits for the next safe
    point (Settings_Hold), where `P <VBlank> <frame> key=value` is written and the value made, and a play does the same
    at that point over the file's own start (Settings_Override). The play matches frame for frame (the shop's menu has no
    DECK SLOTS entry after the change), leaves the viewer's settings.txt as it was, and writes the P lines again;
    without them the play parts."""
    # The campaign's opening and the first shop (settings_follow_the_replay's pads): the shop's menu has a fifth entry,
    # DECK SLOTS, only while deck_slots is on, so that one is in the frames and a play without it parts.
    presses = ",".join(part for part in save_timeline().split(",") if int(part.split(":")[0]) <= 7800)
    changes = {"deck_slots": 0, "card_drops": 7, "jp_buttons": 1, "aspect": 2}
    spec = ",".join(f"{100 + 10 * at}:{key}={value}" for at, (key, value) in enumerate(changes.items()))
    file = record_from_boot_item(work, "p-boot", {}, presses, 8000, env={"MEMORIES_REPLAY_SET_AT": spec})
    lines = recording_lines(file)
    p_lines = [line for line in lines if line.startswith("P ")]
    assert [line.split()[3] for line in p_lines] == [f"{key}={value}" for key, value in changes.items()], p_lines
    start = settings_words(lines)
    assert all(start[key] != str(value) for key, value in changes.items()), start   # the file starts from the settings as they were
    log = (work / "p-boot" / "game.log").read_text(encoding="utf-8", errors="replace")
    assert "is not part of a replay" not in log, "a game setting ended the recording"
    # Each P line is at a safe point at or after the VBlank it was asked at, and before the next.
    for line, at in zip(p_lines, (100 + 10 * n for n in range(len(changes)))):
        assert int(line.split()[1]) >= at, (line, at)
    user = work / "p-viewer"
    played = work / "p-played.txt"
    # The viewer's settings.txt as the game writes it, and a save that really runs during the play after the last P line
    # (MEMORIES_REPLAY_SAVE_AT): the stored values are the viewer's, not the P lines'.
    before = primed_settings(user, SETTINGS, work, "p-viewer")
    env = environment(user, MEMORIES_PLAY=str(file), MEMORIES_RECORD=str(played), MEMORIES_REPLAY_SAVE_AT="500,3000")
    settings_file = Path(env["MEMORIES_SETTINGS"])
    settings_file.write_bytes(before)
    out = run_game(env, work / "p-play.log")
    assert "out of step" not in out, "a replay with its P lines parted"
    assert out.count("the settings were saved at VBlank") == 2, "the saves the check relies on never ran (MEMORIES_REPLAY_SAVE_AT)"
    assert settings_file.read_bytes() == before, "the play changed the viewer's settings.txt"
    assert [line for line in played.read_text(encoding="utf-8").splitlines() if line.startswith("P ")] == p_lines, \
        "the play did not write the P lines again"
    assert checked(file, played, "settings changed mid-recording, played back") > 500
    stripped = altered(file, work / "p-stripped.yfmreplay", "recording.txt",
                       lambda data: "\n".join(line for line in data.decode().split("\n") if not line.startswith("P ")).encode())
    out = play_the_check(work, stripped, "p-stripped")
    assert OUT_OF_STEP.search(out), "a replay without its P lines did not part: its settings change no frame, so this test says nothing"
    print(f"player_replay_test: {len(p_lines)} settings changed mid-recording are P lines, played back frame for frame, the viewer's "
          f"settings.txt untouched; without them the play parts")


def the_check_and_a_file_that_is_not_in_order(work: Path, file: Path) -> None:
    """What the check says about the recording's own lines. H lines out of order (or a point twice) stop it with one log line,
    no notice and an end line that says so: the cursor goes one way, and a file like that cannot be said to have been parted
    from (replay.py, which keeps a table, does not care). A line that starts with H and is no hash is skipped, told once, and
    the rest is compared. MEMORIES_REPLAY_CHECK_EVERY=abc is told and means every frame. The hash is made once for a play that
    is recorded too: the cost line counts the hashes made."""
    hashes = hashes_of(file)
    count = len(hashes)

    def swap(data: bytes) -> bytes:
        lines = data.decode().split("\n")
        at = [i for i, line in enumerate(lines) if line.startswith("H ")]
        lines[at[200]], lines[at[201]] = lines[at[201]], lines[at[200]]
        return "\n".join(lines).encode()

    out = play_the_check(work, altered(file, work / "ord-swapped.yfmreplay", "recording.txt", swap), "ord-swapped")
    assert out.count("lines are not in order (VBlank") == 1 and "out of step at" not in out, out[-400:]
    assert "Replay out of step" not in out
    done = re.search(r"replay: (\d+) frames checked: stopped, the recording's H lines are not in order", out)
    assert done and 200 <= int(done.group(1)) <= 202, (done and done.group(0))   # the cursor reads one line ahead

    def doubled(data: bytes) -> bytes:
        lines = data.decode().split("\n")
        at = [i for i, line in enumerate(lines) if line.startswith("H ")][300]
        lines.insert(at, lines[at])   # the same point twice
        return "\n".join(lines).encode()

    out = play_the_check(work, altered(file, work / "ord-doubled.yfmreplay", "recording.txt", doubled), "ord-doubled")
    assert out.count("lines are not in order (VBlank") == 1 and "out of step at" not in out, out[-400:]

    def broken(data: bytes) -> bytes:
        lines = data.decode().split("\n")
        at = [i for i, line in enumerate(lines) if line.startswith("H ")]
        lines[at[100]] = "H 12 not-a-frame"
        lines[at[400]] = "H nonsense"
        return "\n".join(lines).encode()

    out = play_the_check(work, altered(file, work / "ord-broken.yfmreplay", "recording.txt", broken), "ord-broken")
    assert out.count("is no frame hash: skipped (told once)") == 1 and "out of step at" not in out, out[-400:]
    done = CHECKED.search(out)
    assert done and done.group(2) == "all as recorded" and int(done.group(1)) == count - 2, (done and done.group(0), count)

    out = play_the_check(work, file, "ord-every-abc", MEMORIES_REPLAY_CHECK_EVERY="abc")
    assert "MEMORIES_REPLAY_CHECK_EVERY=abc is not a number" in out, out[-400:]
    done = CHECKED.search(out)
    assert done and int(done.group(1)) == count, (done and done.group(0))   # not off, and not every 4th: every frame

    # Nothing to compare is not "all as recorded": no H line at all, every one malformed, every one sampled away.
    def without(keep) -> "callable":
        def change(data: bytes) -> bytes:
            lines = data.decode().split("\n")
            return "\n".join(keep(line) for line in lines if keep(line) is not None).encode()
        return change

    cases = (("none", without(lambda line: None if line.startswith("H ") else line), {}),
             ("malformed", without(lambda line: "H x" if line.startswith("H ") else line), {}),
             ("sampled", without(lambda line: None if line.startswith("H ") and line.split()[2] == "0" else line),
              {"MEMORIES_REPLAY_CHECK_EVERY": "1000000"}))
    for tag, change, extra in cases:
        out = play_the_check(work, altered(file, work / f"ord-nothing-{tag}.yfmreplay", "recording.txt", change), f"ord-nothing-{tag}", **extra)
        assert "0 frames checked: no frame had a hash to compare" in out and "all as recorded" not in out, (tag, out[-500:])
        assert "out of step at" not in out, tag

    played = work / "ord-recorded.txt"
    out = run_game(environment(work / "ord-recorded-user", MEMORIES_PLAY=str(file), MEMORIES_RECORD=str(played)), work / "ord-recorded.log")
    cost = re.search(r"the check cost [0-9.]+ ms a frame on average \((\d+) hashes made", out)
    done = CHECKED.search(out)
    # One hash a point, for the recording of the play and for the check: as many as the play wrote H lines (it may play one point
    # more than the file has, the one the quit cut), not twice that.
    written = sum(1 for line in played.read_text(encoding="utf-8").splitlines() if line.startswith("H "))
    assert cost and done and int(cost.group(1)) == written and int(done.group(1)) == count and count <= written <= count + 2,         (cost and cost.group(0), count, written)
    print(f"player_replay_test: the check: H lines out of order or twice stop it with a line, a malformed one is skipped and told "
          f"once, a bad MEMORIES_REPLAY_CHECK_EVERY is told, and a play that is recorded too hashes {count} frames, not twice that")


def held_settings_wait_for_the_point(work: Path) -> None:
    """A setting changed between two safe points (MEMORIES_REPLAY_HOLD_AT, which asks from the frame hook ahead of the wait for
    the VBlank, where the menu is served, and not from Recorder_Point) waits for the next point. A player's recording is not
    ended by it (a value made at the click would end it: the observer), its P line is at a later VBlank than the ask, two
    changes of one setting before a point are one line with the last value, a change and its revert are none, and a value held
    when the recording stops is made at once, with no line (and told). The recording plays back as recorded."""
    def record(tag: str, spec: str) -> tuple[Path, str]:
        file = work / f"hold-{tag}.yfmreplay"
        game = yfm_control.Game(EXE, out=work / f"hold-{tag}", env={"MEMORIES_USER_DIR": str(work / f"hold-{tag}-user"),
                                                                    "SDL_AUDIODRIVER": "dummy", "MEMORIES_REPLAY_HOLD_AT": spec},
                                settings={"mod.3d-monsters": 0, "mod.hand-camera": 0})
        try:
            game.wait_until(lambda g: g.info()["frame"] >= 600, 3000, what="frame 600")
            start_recording(game, file)   # at the next state point: up to 400 steps after frame 600
            started = game.info()["frame"]
            assert started < 1050, f"the recording began at frame {started}: the asks (frames 1100 and 1160) would come first"
            game.wait_until(lambda g: g.info()["frame"] >= 1300, 3000, every=10, what="frame 1300")
            if "record-stop" not in spec:
                game.command("record stop")
            game.step(2)
            game.quit()
        finally:
            game.close()
        return file, (work / f"hold-{tag}" / "game.log").read_text(encoding="utf-8", errors="replace")

    file, log = record("changes", "1100:card_drops=7,1100:card_drops=9,1160:jp_buttons=1,1160:jp_buttons=0")
    lines = whole_replay(file)
    p_lines = [line for line in lines if line.startswith("P ")]
    assert "is not part of a replay" not in log and "Recording stopped" not in log, "a held setting ended the recording"
    assert [line.split()[3] for line in p_lines] == ["card_drops=9"], p_lines
    asked = [int(index) for index in re.findall(r"card_drops=\d asked at frame 1100, recording index (\d+)", log)]
    assert len(asked) == 2 and int(p_lines[0].split()[1]) > max(asked), (asked, p_lines)   # made at a later VBlank than the ask
    assert "jp_buttons=0 asked at frame 1160" in log and not any("jp_buttons" in line for line in lines if line.startswith("P ")), \
        "a change and its revert wrote a line"
    played = work / "hold-changes-played.txt"
    out = run_game(environment(work / "hold-changes-viewer", MEMORIES_PLAY=str(file), MEMORIES_RECORD=str(played)), work / "hold-changes-play.log")
    assert "out of step" not in out
    assert [line for line in played.read_text(encoding="utf-8").splitlines() if line.startswith("P ")] == p_lines
    checked(file, played, "settings held between two points, played back")

    file, log = record("stop", "1100:deck_slots=0,1100:record-stop")
    lines = whole_replay(file)
    assert not any(line.startswith("P ") for line in lines), "a value held when the recording stopped was written after the end"
    assert "deck_slots=0, asked for before the recording ended, is made at once" in log, "the held value was dropped at the stop"
    assert "is not part of a replay" not in log
    print("player_replay_test: a setting held between two points waits for the next one (a later VBlank than the ask), two changes "
          "are one line, a change and its revert none, and one held when the recording stops is made at once")


def original_look_is_the_viewers(work: Path) -> None:
    """Video > Original console look is a host setting (settings.c, Settings_InReplay), but the HD text it turns off is in a
    replay: turned on and off while recording it writes HD text's P lines, at a point as any other's, and does not end the
    recording. A replay recorded with it on plays the same with it off, and the other way round, and the player's settings
    file is what it was."""
    raised = {"internal_scale": 4, "msaa": 4, "xbr": 1, "hd_text": 1, "pgxp": 1}

    def record(tag: str, look: int, ask: str) -> Path:
        file = work / f"look-{tag}.yfmreplay"
        game = yfm_control.Game(EXE, out=work / f"look-{tag}", env={"MEMORIES_USER_DIR": str(work / f"look-{tag}-user"),
                                                                    "SDL_AUDIODRIVER": "dummy", "MEMORIES_REPLAY_HOLD_AT": ask},
                                settings={"mod.3d-monsters": 0, "mod.hand-camera": 0, **raised, "original_look": look})
        try:
            game.wait_until(lambda g: g.info()["frame"] >= 600, 3000, what="frame 600")
            start_recording(game, file)
            started = game.info()["frame"]
            assert started < 1050, f"the recording began at frame {started}: the asks would come first"
            game.wait_until(lambda g: g.info()["frame"] >= 1300, 3000, every=10, what="frame 1300")
            game.command("record stop")
            game.step(2)
            game.quit()
        finally:
            game.close()
        log = (work / f"look-{tag}" / "game.log").read_text(encoding="utf-8", errors="replace")
        assert "is not part of a replay" not in log and "Recording stopped" not in log, f"{tag}: the switch ended the recording"
        return file

    def play(tag: str, file: Path, look: int) -> None:
        text = SETTINGS + "".join(f"{key}={value}\n" for key, value in raised.items()) + f"original_look={look}\n"
        played = work / f"look-{tag}-played-{look}.txt"
        out = run_game(environment(work / f"look-{tag}-viewer-{look}", text, MEMORIES_PLAY=str(file), MEMORIES_RECORD=str(played),
                                   MEMORIES_REPLAY_SAVE_AT="200"), work / f"look-{tag}-play-{look}.log")
        assert "out of step" not in out
        checked(file, played, f"recorded {tag}, played with the original look {'on' if look else 'off'}")
        saved = (work / f"look-{tag}-viewer-{look}-settings.txt").read_text(encoding="utf-8").splitlines()
        assert "original_look=" + str(look) in saved and all(f"{key}={value}" in saved for key, value in raised.items()), saved

    for tag, look, ask in (("on", 1, ""), ("off", 0, ""), ("switched", 0, "1100:original_look=1,1160:original_look=0")):
        file = record(tag, look, ask)
        lines = whole_replay(file)
        facts = next(line for line in lines if line.startswith("F settings: ")).split()
        assert f"hd_text={0 if look else 1}" in facts and f"original_look={look}" in facts, facts
        p_lines = [line.split()[3] for line in lines if line.startswith("P ")]
        assert p_lines == (["hd_text=0", "hd_text=1"] if ask else []), p_lines
        for viewer in (0, 1):
            play(tag, file, viewer)
    print("player_replay_test: the original console look is the viewer's, and what it does to HD text is in the file")


def main() -> int:
    if not EXE.is_file() or not DISC or not Path(DISC).is_file():
        print("player_replay_test: skipped (needs the game and MEMORIES_DISC)")
        return SKIP
    work = Path(tempfile.mkdtemp(prefix="player-replay-", dir=os.environ.get("PLAYER_REPLAY_TMP")))
    try:
        from_boot(work)
        boot_file = record_from_boot_item(work)
        play_from_boot_item(work, boot_file)
        out_of_step_is_told_once(work, boot_file)
        the_check_and_a_file_that_is_not_in_order(work, boot_file)
        held_settings_wait_for_the_point(work)
        original_look_is_the_viewers(work)
        settings_are_in_the_replay(work)
        deck_slots_are_in_the_replay(work)
        deck_slots_from_the_game(work)
        file = record_at_run_time(work)
        stop_at_once(work)
        stop_wait_runs_out(work)
        play_without_touching_the_saves(work, file)
        refuse_commands(work, file)
        refuse_damaged_state(work, file)
        stale_markers(work)
        settings_file = settings_follow_the_replay(work)
        replay_stop_gives_the_settings_back(work, settings_file)
        setting_change_is_recorded(work)
        audio_interpolation_is_the_viewers(work)
        markers_are_taken_early(work, settings_file)
        language_not_installed(work, settings_file)
        refuse_real_clock_and_newer_format(work, boot_file)
        fixtures = mod_fixtures(work)
        modded = mods_follow_the_replay(work, fixtures)
        look_only_mods_are_not_compared(work, fixtures)
        textures_do_not_reach_guest_ram(work)
        a_missing_mod_is_told_and_the_play_goes_on(work, fixtures, modded)
        mods_from_a_state(work, fixtures)
        a_play_that_stops_keeps_the_replays_mods(work, modded)
        a_file_from_before_the_mod_lines_plays(work, modded)
        mod_data_is_in_the_replay(work)
        a_scripts_data_is_in_the_replay(work)
        a_scripts_work_is_in_step(work)
        mod_data_the_mod_keeps_out(work, fixtures)
        mod_data_over_the_cap(work)
        mod_data_stays_the_replays_after_a_stop(work)
        mod_data_from_here(work)
        mod_data_hostile_ini(work)
        a_refusal_while_recording_from_boot(work)
        a_refusal_in_place_drops_the_recording(work)
        a_refusal_in_place_refuses_later_recordings(work)
    except BaseException:
        print(f"player_replay_test: kept {str(work).encode('ascii', 'backslashreplace').decode()}")   # the console may not take the path
        raise
    shutil.rmtree(work, ignore_errors=True)
    print("player_replay_test: passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
