# Agent control and replays

Testing a change in the running game is too slow today, so it gets skipped,
and bugs reach players: mods built with the FM Editor broke in game in ways
no unit test saw. This is the plan for tools that let a test, or an agent,
drive the game completely, and that turn a bug report into a replay that
fails until the bug is fixed and is kept from then on.

Status: phase 1 steps 1 to 4 and 6 landed, step 5 in part (see the
**Landed** notes under each). Each phase below lands
with its own code and updates this file.

## Quickstart: drive the game from Python

```python
import sys; sys.path.insert(0, "tools/pc")
from yfm_control import Game
with Game() as game:                    # its own settings, user folder and log; virtual clock; headless
    game.goto("duel", opponent=3, deck="1-40")   # through the debug menu (step 6)
    game.duel_ready()                   # past the deck screen every duel opens with, to the dealt hand
    game.play_card(0)                   # also fuse([0, 1]), attack(column, target), end_turn()
    print(game.state())                 # mode, starchips, deck, chest; in a duel LP, hand, field()
    game.shot("hand.png")               # in the run's folder (game.out)
    game.save("hand.state"); game.step(60); game.load("hand.state")
```

`step(n)`, `press("cross")`, `press_until(predicate, keys)`, `wait_until(predicate)`,
`peek`/`poke`/`u8` (addresses, or the names of game variables: the game itself
says where a name is, see "Symbols" below) are the primitives under it. Replays: `python3 tools/pc/replay.py run` before a PR.

Gotchas:
- One client at a time; another is answered `err busy`. A client that leaves
  lets the game run on, pads released; `Game` kills its own game when it goes.
- `shot()` and `hash()` are the game's frame (VRAM), not the window: the menu
  bar, notices and the port's save slot menu are not in them.
- The credits start with the save prompt (the port's slot menu) and SECRET NO.
- A deck given to `goto("duel", ...)` replaces the save's deck.
- `load()` stops one frame into the state; the frame count is the run's own.
- Only the virtual clock replays (`MEMORIES_DETERMINISTIC=1`, which `Game`
  sets). Host keys (F5/F7, F6, the menus) are not recorded; the client's
  `goto` (`jump`) and `poke` are.
- `MEMORIES_CONTROL` alone makes a game wait 10 s at its first frame for a
  client (`MEMORIES_CONTROL_WAIT`); `Game` sets it to wait for good.

## What exists

- **Before launch, environment variables decide everything:**
  - `MEMORIES_INPUT` is a pad script keyed to *presented* frames, which drifts when a load runs behind VBlanks;
  - `MEMORIES_MODE_AT` and `MEMORIES_TITLE_AT` jump scenes;
  - `MEMORIES_LOAD_STATE` and `MEMORIES_SAVE_STATE` load and save states;
  - `MEMORIES_DEBUG_DECK`, `MEMORIES_DEBUG_CHEST` and `MEMORIES_DEBUG_STARCHIPS` set up a save;
  - `MEMORIES_DUMP_FRAME` writes one picture, then exits;
  - `MEMORIES_FRAME_HASHES` writes a hash per presented frame.
- **Determinism:** a run was deterministic only with HEADLESS (or DETERMINISTIC) and DUMP_FRAME and SPEED=-1 together (`MEMORIES_DETERMINISTIC=1` alone since step 1 below).
  - The silent mixer thread still runs in real time, so the sound driver's work area (`g_SDValue`, `0x801E0384..0x801E1B44`) and the spu chunks differ between two runs.
- **No live channel:** no socket, no pipe, no recorder, and no way to read the game's state as data. Tests patch a state's `memory` chunk offline and read raw addresses. (Steps 2 and 5 below add the channel and its client; no recorder yet.)
- **Debug > Jump to** had only Title Screen (step 6 below adds the rest).
- **Existing tests:** `tools/pc/smoke.py` (8 frame-hash cases) and `tools/pc/test_packs.py` (state patching) are the closest thing to replays. About 600 one-off agent scripts in `tmp/` repeat the same environment boilerplate, button macros, one-process-per-frame captures and RAM peeks.

## Phase 1: control and replays

### 1. One deterministic switch

`MEMORIES_DETERMINISTIC=1` alone gives the virtual clock, headless or
windowed, with no frame dump needed and no exit. Proven by the smoke hashes
staying the same and by two runs giving identical frame hashes. With no
audio device (`MEMORIES_NO_AUDIO=1`, `MEMORIES_DUMP_AUDIO=path`, headless,
no window, or none opens) the switch also mixes the SPU on the game thread
by virtual time, 44.1 frames for each 1 ms step, instead of on a thread
paced by the host's clock, so the sound driver's memory (`g_SDValue` and
its secondary state, 0x801E0000 to about 0x801E1B50) is the same in two
lockstep runs too, as are the spu and libspu chunks of a state saved at the
same VBlank. Before, that driver memory differed in every run, which is why
replay.py's RAM comparisons once masked it; with the dead game stack
scrubbed as well, they mask nothing: every byte of RAM and scratchpad is
compared. Headless or `MEMORIES_NO_AUDIO=1` is the deterministic path: a
run with a device keeps the device-paced mixer, and so does a
windowed run with `SDL_AUDIODRIVER=dummy` (SDL's dummy device opens) or a
windowed `yfm_control.py` game, which sets `MEMORIES_DETERMINISTIC` but
not `MEMORIES_NO_AUDIO`: their driver memory still differs from run to
run. The old combination (no `MEMORIES_DETERMINISTIC`) keeps the mixer
thread as well, and Android keeps it in every case.

**Landed** (`platform_common.c`, `virtual_clock()`). The old combination
(HEADLESS or DETERMINISTIC, with DUMP_FRAME and SPEED=-1) still selects it,
evaluated as before. In a window the virtual clock is shown at the game
speed: `pace()` sleeps before each VBlank until its real time at the speed
setting, and pause (P, focus loss) and frame step (`.`) hold or release the
next VBlank; neither changes what the game sees. Headless runs flat out
whatever the speed. The display's re-phasing of the VBlank at 100%
(`Platform_NotifyPresent`) is off under the virtual clock. Checked on
Windows, with the duel-hand-camera case's input through the first duel:
7000 frame hashes (3425 distinct) identical between two headless runs (one
under the crash monitor, one without), two windowed runs at SPEED=-1, the
first 1500 of a windowed run paced at 100%, and a run of the origin/master
build with the old combination; the eight smoke cases unchanged.

### 2. A control channel

- **Where:** a command loop serviced at `Memories_StatePoint` (the end of `VSync(0)`), the one point where the game's state is whole.
- **Transport:** TCP on localhost (`MEMORIES_CONTROL=port`). Not stdin: the game runs as a child of the crash monitor, and a socket also reaches an Android device through `adb forward`. Linux and Windows from the start.
- **Cost:** nothing when no controller is attached. A run without it is the same, bit for bit.
- **Lockstep:** while a controller is attached the game advances only when told to, and the freeze watchdog is off.
- **Commands** are line-based and kept dumb on purpose; no game knowledge goes in C:

| Command | Does |
|---|---|
| `step N` | run N VBlanks |
| `pad P BITS` | hold pad P's active-high bits from now on, read at each VBlank |
| `shot PATH` | write the presented picture as PNG, and keep running |
| `hash` | the VRAM hash of the last presented frame |
| `peek ADDR LEN` / `poke ADDR HEX` | guest memory; ADDR may be `@NAME[+OFF]`, a game variable by name (see below) |
| `save PATH` / `load PATH` | a save state |
| `savemem SLOT` / `loadmem SLOT` | a save state in the game's memory, slot 0 to 7 (below) |
| `info` | frame, VBlank, mode, build id |
| `checkpoints` | a player's replay in play: how many checkpoints it has kept, and their bytes (below) |
| `seek F` | a player's replay in play jumps to frame F of its own numbering; the reply is where it landed, in that numbering (below) |
| `wheel N` | turn the mouse wheel N notches (decimal, signed, positive away from the player), once, for `host->wheel` |
| `key N` | type a key for `host->text_key`, once: N the decimal ASCII code (32 to 126), 8 Backspace, 13 Enter or 27 Escape |
| `pointer X Y [BTN]` / `pointer off` | put the mouse at picture coordinates (decimal, 320x240; widescreen x -53 to 372) holding BTN (hex: 1 left, 2 right, 4 middle) for `host->pointer`, until `pointer off` or the client leaves; the real mouse is ignored meanwhile. It makes no pad bits, so a mod that reads it drives itself |
| `quit` | exit |
| `jump TARGET [OPPONENT [DECK]]` | another screen, as Debug > Jump to goes there (step 6; added with it) |
| `record PATH` / `record stop` | a player's recording from here, as Game > Record replay makes one (notes/replays.md): PATH a `.yfmreplay`, or a plain recording with its start state beside it; the `ok` comes at the next point, after the start state is loaded |
| `record_boot PATH` | Game > Record replay from boot...: the game restarts and records PATH (a `.yfmreplay`, with no start state) from its first frame; the `ok` comes before the restart (a restart that works never returns, so no reply can wait for it): when it fails the request is taken back and the connection is closed, so the client sees EOF as it does after a working restart, and tells them apart by connecting again (only a game that did not restart answers); no client follows the new game (a restart drops `MEMORIES_CONTROL`; on Android the new process reads it from `environment.txt` again, and `follow_restart(reconnect_only=True)` follows it), and the game, with the environment it had, ends the recording when it exits; refused while a recording or a play runs |

**Landed** (`src/pc/debug/control.c`, `control_net.c`, `control_protocol.c`;
`tools/pc/yfm_control.py` is the client, section 5):

- **Where:** `Control_Point()`, called by `Memories_VSync` right after
  `Memories_StatePoint` at the end of every `VSync(0)`, whoever called it.
  Checked that it is reached often enough: with `step 1` from boot through
  the duel-hand-camera input to frame 7000 (title, new game, name entry, the
  story, the map and the first duel), every stop came one VBlank after the
  last, except in the opening logos and movie (mode byte 0, about frames
  316-600), where the game presents every 3 to 5 VBlanks and polls
  `VSync(-1)` between. No load ran past a VBlank without reaching it. So
  `step N` runs until at least N VBlanks have passed and stops at the next
  point; its reply says where (`ok frame F vblank V`). `save` and `load` are
  refused (`err not at a state point`) when that `VSync(0)` came from
  native code, as `Memories_StatePoint` refuses its own.
- **Transport:** `MEMORIES_CONTROL=port` listens on 127.0.0.1 only (0 lets
  the system pick; the port is logged). The listener opens at the first
  `VSync(0)` of the game process, so under the crash monitor it is the
  child's (checked with `netstat`: the listening PID is the game's, not the
  launched monitor's), and it works with `MEMORIES_NO_MONITOR=1`. Neither
  socket is inherited (`WSA_FLAG_NO_HANDLE_INHERIT`, `SOCK_CLOEXEC`), so a
  restart can listen again; Linux sends with `MSG_NOSIGNAL`; on Windows the
  port is the game's alone (`SO_EXCLUSIVEADDRUSE`). A restart (the language
  change's, the credits') drops `MEMORIES_CONTROL` from the new game's
  environment (`MEMORIES_RESTART_ENV` may set it again): no client follows.
  Replies use nonblocking writes with a one-second deadline, which is the
  client's: it runs only while the socket is full and the client takes not
  one byte, from the first write that would block, and it is read only
  after another write was tried. Time the game itself is held (its window's
  pump, a loaded machine not scheduling it) never counts against a client
  that reads. (It used to run from the start of every reply, the pump
  before the first write included: in menus runs through `goto duel` with
  a window, on Windows and with no build running, the window's event pump
  now and then held the game 1.4 to 2.8 s, SDL taking over a second over a
  desktop-mode change. That dropped 5 runs of 20 before a byte of their
  reply, a 3- to 25-byte `ok`, was written; the client saw "the game closed
  the channel" with the game still running. A reply that fits the socket
  now goes out without a pump, and the picture, frames and hashes of those
  runs are unchanged.) While a client is slow to read, the game continues
  servicing its window; a timeout (logged: "the client took none of a reply
  for a second") or a window-close request ends the send and drops the
  client. Its queued commands and held pads are discarded, and another
  client can connect. `yfm_control.py`'s
  `ControlError` for a closed channel says whether the game still runs and
  ends with the log's last lines, where such a drop is named.
- **The first client:** the game waits at its first `VSync(0)` for
  `MEMORIES_CONTROL_WAIT` seconds (10 unset; a negative number as long as it
  takes, which `yfm_control.py` sets, its game being its own; 0 not at
  all), so a client's run is its own from the first frame. In a window a
  notice says so, with Play now, over the menu bar. Before its first frame
  the window has no picture to draw them over, so the wait gives it the
  display area as it stands (black at boot) twice a second
  (`Memories_ShowStill`: no frame counted, nothing drawn), and the clock
  stands paused so that the backend's pumps repaint the menu (checked with
  a capture of the game's window alone, under the crash monitor: the bar,
  the notice and its button are there at 3, 6 and 10 s). Closing the
  window (or Esc) quits at once,
  whatever Confirm before quitting says. The freeze watches see a heartbeat
  and stay on: the watchdog goes off only once a client is attached. Past
  the time the game goes on by itself, logs it, and a client may attach at
  any later frame (checked: a stray `MEMORIES_CONTROL` headless ran on
  after its 3 s, with no hang report, and a client attached later; a window
  closed while waiting ended the game, with and without the question).
- **One client:** another that connects while one is attached is answered
  `err busy: another client is attached` and closed. A client that leaves
  (closes without `quit`) lets the game run on with its pads released, even
  in the middle of a `step` (its end is seen at the next frame); the next
  client stops it at the next point.
- **Lockstep:** while a client is attached the game runs only for a `step`.
  The watchdog is off (`Platform_ControlAttach`: the Windows stall
  reporter, the Linux interrupt watchdog and the crash monitor's freeze
  check), and the time the client takes counts for nothing
  (`Platform_ControlHold`: the virtual clock's spin check and the real-time
  clock's catch-up start again when the game goes on); in a window the
  events are pumped while it waits, and the virtual clock neither paces nor
  pauses. Checked: 7000 frames stepped one at a time hash the same as a free
  deterministic run, and a 3 s wait between two steps changes nothing.
  `MEMORIES_CLOCK=interrupt` keeps its timer running while the client holds
  the game (logged); lockstep needs the default cooperative clock.
- **While the game is paused** (rate 0: a player's pause, the end of a
  windowed play): the game waits inside a frame, not at a `Control_Point`,
  and used to answer no one for as long as the pause lasted. Now its wait
  calls `serve_paused` (`Platform_OnPaused`), which takes a client (as
  `Control_Point` does) and answers, in order, `info`, `step 0`, `peek`,
  `quit` and a line that does not parse: they read the game or ask it to
  close, and run no clock, VBlank or guest code. Everything else (`pad`,
  `pointer`, `wheel`, `key`, `step N`, `poke`, `jump`, `load`, `save`,
  `shot`, `hash`, `record`...) waits queued until the game runs again, and
  the first of them holds back the ones behind it, so replies stay in the
  commands' order; a client attached before the pause, with a step in
  flight, is answered `quit` only, and that ends the step: the step's
  reply comes first, as `err the game quit before that command finished`,
  then the quit's `ok` (one reply per command, in order); a line over the
  size limit behind that step is a command too, its `err line too long`
  goes out after the step's reply and before the quit's `ok`. While a command
  waits, what the client sends goes on being read (unparsed, into the line
  buffer, served when the game runs), so a client that closes is dropped at
  once and the next one is taken, whatever it had sent behind the waiting
  command; only a full buffer falls back to peeking one byte. The pause is
  the player's until the next `Control_Point`: attaching does not end it and
  a frame step ends the wait for one VBlank as it does without a client; what
  waited is served at that `Control_Point`, in order. The player's pause
  wins there too: at rate 0 on the real clock a client's `step N` taken at
  that point still needs N VBlanks and the pause brings none, so it waits
  until the player ends the pause (or is answered with an err on a quit).
  Checked headless on the real clock (`MEMORIES_CRASH_TEST=pause@60`, CTest
  `pc_control_paused`); the window's pause loop in `pace()` runs the same
  function and is not run by that test.
- **A pause where the game polls:** a game that polls `VSync(-1)` or
  `VSync(1)` instead of waiting for a VBlank (the intro movie's wait for
  sectors; `MEMORIES_CRASH_TEST=pause@600` headless) never reached the hook
  on the real clock: `Platform_PollTime` only ran the clock. Paused there it
  answered no one, a `quit` included (`vsync` returns early for
  `VSync(-1)`, before its exit), spun the game's thread at full speed (about
  two cores' CPU time measured over 3 s) and, in a window, pumped no events
  (only the waits and a present reach `Platform_PumpEvents`, none of which a
  polling loop runs): a player's pause during the movie left the window
  unresponsive too, by the code; no window run has checked it. At rate 0 the poll is now one more pass of the
  pause's wait: after its `service()` (which takes a frame step's VBlank, so
  stepping works as before), it pumps the window's events, serves the hook
  and naps 0.5 ms (not while a step is waiting), and `VSync(-1)` ends in
  `LibEtc_ExitIfQuit` at rate 0 as `VSync(1)` does. Other rates are
  untouched (the clock, the VBlank count and determinism are those of a
  game that is not paused); the virtual clock's polls already reach
  `pace()` and its loop, so they are not served twice; a poll inside the
  game's own interrupt code is not served. Checked by `pause@600` in
  `pc_control_paused`.
- **A quit while the game waits outside `VSync(0)`:** the wait ends at once and
  brings no VBlank, so a loop that waits for the count to move spun at full
  speed and never reached `VSync`'s exit (`VSync(n)`, `MemCardSync`,
  `Graphics_SyncFrame`; it came with closing the window too). They now end
  through `LibEtc_ExitIfQuit`, the shutdown `VSync` always did (timers, then
  the mods' hooks). Checked by `MEMORIES_CRASH_TEST=pausewait@60` (CTest
  `pc_control_paused` too).
- **Cost:** with `MEMORIES_CONTROL` unset, `Control_Point` returns at its
  first test and the pads it adds are 0. The eight smoke cases pass, and
  7000 frame hashes of a run without it equal the origin/master build's.
- **Commands as built** (numbers: hex where marked, else decimal; `0x`
  accepted on both):
  - `step N`: `ok frame F vblank V` once stopped. `step 0` answers at once.
  - `pad P BITS`: P is 1 or 2, BITS hex. ORed into what `run_vblank` gives
    the game, with the keyboard's and the controllers' and like
    `MEMORIES_INPUT`'s: the mods' `INPUT` hooks see them, the deck slot
    screen holds them back with the rest, and View > Japanese buttons does
    not exchange them. Pad 2 counts as connected once set. While a replay is
    recorded or played, the deck slot list the game opens answers these pads
    too (the bits the `I` lines hold, `Recorder_DeckScreenPad`); outside
    one it reads the keyboard and the controllers only.
  - `shot PATH`: `Memories_DumpFrame`'s picture (widescreen and the scaled
    picture as it dumps them) as PNG, or as PPM for a `.ppm` path.
  - `hash`: FNV-1a of VRAM, the hash `MEMORIES_FRAME_HASHES` writes. Taken
    at the stop, after the VBlank: checked equal to that file's line for
    the same frame at 140 frames through the first duel.
  - `peek ADDR LEN` (ADDR hex, LEN up to 16384) answers `ok HEX`; `poke ADDR
    HEX`. KSEG0, KSEG1 and physical addresses name the same 2 MiB of RAM;
    the scratchpad is `1F800000`-`1F8003FF`; anything else, or a range past
    an end, is refused. A poke into RAM tells the module registry
    (`Memories_GuestWritten`).
  - `@NAME[+OFF]` in place of ADDR (OFF hex) is the game variable NAME
    wherever this process keeps it, found in the build's own
    `symbols/<build id>.vars.txt` (below). It is for the variables the game
    units define, the small data (`.sdata`, `.sbss`: `gGraphics_sViewportX`)
    among them: those are in the executable's `game_data`/`game_bss`, not at
    the retail address of `config/pc/guest_addresses.txt`, which only a
    *pinned* global (one the units leave undefined) has; so are the modules'
    that have `ovl_*` sections of their own (which ones, and which keep
    their variables in `game_data`, is whatever the target's link says; the
    Win32 build has free_duel, overworld and password:
    `gCampaignMap_Location`, `gPassword_ModuleState`) and those native code
    defines (`gRand_dwSeed`). A constant in read-only data (`D_80180004`) can
    be read, and a poke into it is `err ... is read-only`, since the write
    would fault the game. A pinned name answers `err NAME is pinned at retail
    address ADDR`: the client then peeks and pokes ADDR. The range is the
    variable's own: a peek or poke past its end is `err` (never the next
    variable), a name the build neither defines nor pins is `err no variable
    NAME in this build`, a build without a variable table `err no variable
    table`. A recording keeps the line with the name, so a replay finds the
    variable in any build.
  - `save PATH`; `load PATH` resumes the state and answers at the next stop,
    one frame into it (`ok frame F vblank V`), or `err` with the reason
    (no notice on screen). The frame count is the run's own and is not in a
    state; the VBlank count is. Checked in the story and in the duel: the 60
    frames after a load hash as the 60 after the save; and, since states
    carry the random seed (chunk `rng`, which this check found missing), a
    pack bought from a state twice, loaded in place, deals the same cards.
    A state saved during the opening movie did not resume pixel-exact.
  - `savemem SLOT`; `loadmem SLOT`: the same state, kept in the game's memory
    (eight slots, 0 to 7) and not in a file: nothing is written to disk, no
    "state saved" line, and a tower mod's ban on save states is not asked (a
    state in memory is never the player's: no hotkey reaches it). Only at a
    state point, like `save` (`err not at a state point ...`). `loadmem`
    resumes and answers as `load` does; an empty slot is `err memory slot N is
    empty`. The images of the slots share what did not change (state_pages.h):
    each is cut into 4 KiB pages per chunk and a page equal to the one at the
    same place of the image saved before it (or loaded last: the game goes on
    from that one) is kept once. `savemem` answers `ok slot S bytes B pages P
    shared H new N unique U serialize_us A add_us C`: B the image's raw size,
    P its pages and H how many of those were shared, N the bytes it added to
    the store and U all of the store's, A the time the state took to write and
    C the time to cut it into pages. A save that runs out of memory is `err`,
    the slot as it was, with a line on stderr. How long a load's checks and its
    apply took is in the log with `MEMORIES_TRACE=state` (`state applied in N
    us`), as are the places where the game went half a second or more of
    VBlanks without one (`state point gap`). `replay.py play` and `run` take
    `--memory`: a scripted replay's `save` and `load` go through these two
    (a name a slot), so that `state-load-cpu`, `-rng` and `-mips-stack` check the
    memory path with the same hashes (`-mips-stack` only on a reference build,
    given as the executable or in `MEMORIES_REFERENCE_EXE`; without one it
    skips).
  - `checkpoints`: `ok checkpoints N unique U every E newest F vblank V`: a player's replay in
    play keeps a save state in memory every E VBlanks (`MEMORIES_REPLAY_CHECKPOINT_EVERY`: 600 by
    default on Windows and Linux, 0 elsewhere; 0 is off; notes/replays.md, "Jumping in a replay"): N are kept, U is the bytes of
    their pages and of the play's files they keep (what `MEMORIES_REPLAY_CHECKPOINT_MB` counts) and `newest F vblank V` is the
    frame (in the replay's own numbering) and VBlank of the newest, which is left out when none
    is kept (`ok checkpoints 0 unique 0 every 0`). It is also what the game says when the play
    stops (one `replay: checkpoints: ...` line, only when they are on) and, with
    `MEMORIES_TRACE=state`, at each one (`replay checkpoint N: VBlank I frame F mode M, ...`).
    Answered while the game is paused, like `info`. `yfm_control.Game.checkpoints()` parses it.
  - `seek F`: a player's replay in play (`MEMORIES_PLAY` of a .yfmreplay) jumps to frame F (decimal) of
    its own numbering, the `H` lines' (notes/replays.md, "Jumping in a replay", has its rules). It loads the
    newest checkpoint before F and runs on to it uncapped, or runs on from here when F is ahead and no
    checkpoint is an interval ahead, and answers `ok frame F vblank V` where it landed: the first point at or
    after F, F and V in the replay's numbering (the `H` line's frame and VBlank), not the process's counts that
    `step` and `info` give, which go on from where they were (a client that steps after a jump takes
    `info`'s frame minus the landed frame as the offset). Nothing is read until it lands, as during a
    `step`. A load puts the play's own progress and mod-data files back as the checkpoint had them
    (notes/replays.md); a file it cannot put back (Windows refuses to remove one a mod holds open) is left,
    the jump goes on, and the answer ends ` files_not_put_back N`. Refused (`err ...`, with why): no player's
    replay playing; the play also recorded (`MEMORIES_RECORD`, `replay.py --update`); a host action stopped
    it (a `poke`, a `load`, a jump); the checkpoints off; the play not begun; and, from here, a target before
    the start state when it could not be kept. A seek while the clock is paused (rate 0) lands paused; from
    the end (`MEMORIES_REPLAY_END_PAUSE=1` holds the end for a client, as a window's end is held) it plays
    again. A host action in the window while it runs (F7's load, a menu row that ends replays, the mods
    window) ends the play and the jump with it: the answer is `err the jump to frame F was cut short at
    frame G: ... ended the replay`, the clock back at its rate. `yfm_control.Game.seek(F)` gives
    `{"frame", "vblank"}` (and `"files_not_put_back"` when the load left some).

    **A target before the first checkpoint of a play from boot restarts the play** (there is no state to
    load before it), and the client follows the restart:
    1. The game stops listening, answers `ok restart frame F` (F the target, clamped to the end), lets the
       client go (it ends its sending side and waits a moment for the client's close; the new game binds
       the port at once all the same), and restarts as File > Play replay... does,
       with replays/next.txt naming the file and a third line `seek F`. Unlike any other restart this one
       keeps `MEMORIES_CONTROL`, set to the port the old game bound, so `MEMORIES_CONTROL=0` (any free
       port) listens again where the client is (`Platform_RestartKeepsControl`; under the Windows crash
       monitor the monitor sets it too), and the rest of the environment is the old game's: `MEMORIES_PLAY`, when it
       names the same file as next.txt, plays it with the jump (it names another: `MEMORIES_PLAY` wins and
       the marker is dropped, as before).
    2. The new game plays from boot and runs uncapped to F. It listens on the same port, and at its first
       frame waits for a client as any game with `MEMORIES_CONTROL_WAIT` does (yfm_control's -1: as long as
       it takes, so the jump has not run yet when the client arrives).
    3. The client connects again (refused until the new game listens) and sends `seek F` once more: that is
       the jump the restart began, and the answer is where it lands, `ok frame F' vblank V`, as for any seek.
       A client that comes while the game is still at the landing gets it; one that comes after the game
       ran on from there (a game with a shorter wait) has its `seek F` taken as a new jump; one that asks
       another frame while the jump runs is told a jump is running.
    The PID: on Linux the restart execs the same process; on Windows under the crash monitor the process
    the client started is the monitor, which starts the new game; with `MEMORIES_NO_MONITOR=1` the new game
    is a new process, which `yfm_control.Game` finds by its parent (yfm_control.descendants) and owns from
    then on, so `quit` and `close` end it. `Game.seek(F)` does all three steps and returns the landing with
    `"restarted": 1`. A restart that fails (next.txt cannot be written, or, without the crash monitor,
    `execv` or `CreateProcessW` refused; the marker is taken back) listens again on the same port and lets
    the client go: it connects again and finds the same game, whose answer to the next `seek F` is `err the
    restart for the jump to frame F failed: ...` (not another restart; a seek to another frame drops the
    reason). When the failure was the process's start, `Recorder_BeforeRestart` had run, so the play goes on
    unchecked and with no checkpoints, as a stopped play: later seeks are refused with `this replay was
    stopped (its restart from boot failed)` (play it again to jump in it). `yfm_control` without the
    monitor, waiting for a new process that does not come, connects again to the same game after 10 s. Under the Windows monitor the game has ended before the
    restart is tried, and the monitor takes the marker back. "To the start" (S3's
    key) is this restart with no `seek` line (`Recorder_SeekRestart(-1, ...)`).

    **A restart the client did not ask for.** The replay remote (notes/replays.md, "The remote": its L2, or
    its jump before the first checkpoint of a play from boot, pressed on the window's pad, from File > Replay or
    by `MEMORIES_REPLAY_REMOTE_AT`) restarts the play the same way (`Control_RestartPlay`): the game stops
    listening, keeps its port for the new game, and lets the client go with no line, so a command in flight
    (a `step`) sees the connection end (`ControlError`, or `OSError` on Windows). `Game.follow_restart(timeout)`
    then connects again as `seek` does after its own restart (on Windows without the crash monitor the new game
    is a new process, which the Game adopts; which kind it is was learnt when the Game connected) and returns the
    new game's `info`. The new game plays from boot and waits for the client at its first frame
    (`MEMORIES_CONTROL_WAIT`), as after `seek`'s restart; a jump's restart then runs to its frame once resumed,
    and lands with no answer owed (nobody asked it). A restart that fails listens again on the same port, and
    `follow_restart` finds the same game after a while.

    **On Android** (a game reached through `adb forward`, which the client did not start) every restart keeps the
    channel: the new process reads `MEMORIES_CONTROL` from `environment.txt` again and listens on the same port, and
    the forward stays. `Game.follow_restart(timeout, reconnect_only=True)` follows it with no process handling: it
    waits for the old connection's end, then connects again until a game answers `info` (through the forward a
    connect succeeds and is closed at once while nothing listens on the phone yet). It serves `record_boot` too,
    whose new game there does listen. `seek` answers `err Jumping in a replay is not on Android yet.`
  - `info`: `ok frame F vblank V mode M build B jumps J clock C replay R` (M the raw
    mode byte `D_8009B26C`, B the build id in hex, J the jumps taken so far,
    step 6, C `virtual` or `real`, the clock running, and R, last, `none`, `playing`
    or `parted <frame>`: a replay in play, and the frame of its own count at which it
    first parted from its recording, notes/replays.md, "Out of step". `parted` is the
    only value with a second word: a client that reads pairs of words, as `yfm_control.py`
    did, reads that one by name (`replay` and `replay_frame` in `Game.info()`)).
  - `quit`: `ok`, then the game ends as when its window is closed (exit 0).
  - `jump TARGET [OPPONENT [DECK]]` (step 6): `ok` once accepted (or `err`
    with why: an unknown screen, a duel without a duelist, a deck without a
    card, a duel with no deck given and none in the save); the game goes
    there at its next point between two screens' frames, and `info`'s
    `jumps` counts it once it has.
  - `shot` and `hash` see the game's frame (VRAM), not the window: the
    port's overlays (the menu bar, notices, the save slot menu) are not in
    them.
  - Errors: `err` and the reason (an unknown command, a usage, a line over
    64 KiB). The connection stays open.

### 3. A recorder

`MEMORIES_RECORD=path` records the pad bits at the point the game reads them
(`run_vblank`), once per VBlank, from every source: keyboard, gamepad, mouse,
script and controller. VBlank indices count from the recording's start, so a
replay can begin at a state.

**Landed** (`src/pc/debug/recorder.c`, format in `recorder.h`):

- **Where:** `run_vblank` now ORs every source first (`Platform_Pad`,
  `Control_Pad`, and the part exempt from View > Japanese buttons) and hands
  them to `Recorder_Pads`, which notes them or, playing, replaces them;
  then the deck slot screen's hold, the mods' `INPUT` hooks and the
  Japanese buttons act on them as before, once. A change is buffered at the
  VBlank (it may run from the timer) and written at the end of the
  `VSync(0)` (`Recorder_Point`, before `Control_Point`), with a frame hash
  (`H`) at every such point and a state every `MEMORIES_RECORD_STATES`
  VBlanks (`S`). The file starts with the build and the facts every crash
  report has (`F build`, `os`, `settings`, `mods`) and ends with `E`
  when the game exits.
- **Start:** from boot the indices are the VBlank count; with
  `MEMORIES_LOAD_STATE` the recording starts at the first safe point after
  the startup load (`Memories_StateStartupDone`), and so does a play. The
  frames count from there too (a state does not carry the presented frame
  count), and until then both give the game no pads.
- **At run time** (the channel's `record`, Game > Record replay): the
  recording starts at a `VSync(0)` from a start state taken there and loaded
  at once, so that it begins as a play of it does, with only what the state
  holds; `record stop` (and a restart, which skips atexit on Windows) writes
  its `E`; the `.yfmreplay` is packed on a thread of its own, and `record stop`
  answers `ok` once it is whole, or `err ... still being packed` when the 30 s
  wait ran out (the recording is stopped, the file appears when the pack ends;
  notes/replays.md, "Packing"). That is the player's format (notes/replays.md): a `poke`, a
  `jump`, a `load` or a host action ends it instead of being recorded. The
  channel's `record_boot` (Game > Record replay from boot...) restarts the
  game and records from boot instead, with no start state in the file.
- **Play:** `MEMORIES_PLAY=path` gives the pads the file's bits (the live
  ones are ignored) and ends the game at its `E`; a player's `.yfmreplay`
  in a window pauses there instead (notes/replays.md), unless
  `MEMORIES_CONTROL` is set: a script that plays a replay waits for the game
  to end, which a pause would not (the pause answers `info` and `quit` now,
  but is no end). A mod's `host->pad`
  reads the played bits too (`Mods_PadSource`): it used to read the
  keyboard directly, so the hand camera's L1 was lost in a play. It now
  also sees a control client's bits, which it did not.
- **Not recorded:** host actions (F5/F7, the menus, Esc), and a `load`
  through the channel (the indices would jump back): a replay that needs
  those is a scripted one.
- **The deck slots and a game setting are recorded** (`A <index> <frame>
  deck-slots`, `P <index> <frame> <key>=<value>`, notes/replays.md, "Host
  actions in the file"): asked for between two safe points, written and done at
  the next one, after its frame hash, and done again by a play at the same
  point (written again when the play is recorded too, `--update` keeps them;
  `replay.py parse` lists them and the check does not compare them). A plain
  recording with `MEMORIES_RECORD` has them too, and `MEMORIES_DECKS_AT`
  is the test's F6 through the same request.
- **The client's `jump` and `poke` are recorded** (`C <index> <frame>
  <line>`, the command as sent), once the game has taken them, at the safe
  point where the client stopped; a play does them again at the same point,
  after that point's frame hash, in the order they came (`Control_Apply`),
  and writes them into its own recording, so `--update` keeps them. A
  session that goes to a screen with `goto` or arranges a deck before the
  deal (`duel_ready(before_deal=...)`) is then a recorded replay like any
  other. A command whose point the play passes without reaching it exactly
  is done at the next one and reported, as is one the game refuses.
- **The clock:** only a run on the virtual clock plays back. The file says
  which ran (`F clock: virtual` or `real`, at its first frame), the game
  warns on stderr when it records on the real-time one, `replay.py record`
  warns too, and `play` refuses such a replay. Recording or playing now
  turns the virtual clock on by itself (`Platform_SetVirtualClock`, from the
  VSync a recording starts at), with the stepped mixer feeding the sound
  device (`Platform_SetSteppedAudio`, notes/replays.md), so `F clock: real`
  only comes from older builds. On the real-time clock each
  VBlank and each tick comes when the host's time says, at whichever
  service point the game reaches then (a VSync, one turn of a VBlank wait,
  a DrawSync, a `VSync(-1)` poll), so the same pad bits meet the game at
  other moments of its own work: a windowed session diverged at VBlank 35.
- **The end:** a game closed while it waits for a VBlank presents its last
  frame without one (the wait ends on the quit), so a recording ends with a
  frame at a VBlank the play reaches one VBlank later. The play ends once
  past the end's VBlank or at its frame, and the check keys frames by VBlank
  and frame, looking the last VBlank's up by frame alone (`pc_replay_check`
  covers it; a windowed session closed by its window now checks, 585 of 585
  frames).
- **Mods' `host->pad`** reads the last VBlank's bits while recording as
  while playing, so a mod sees the same in both; with neither on it reads
  the live pad, as before. With `MEMORIES_CLOCK=interrupt` the buffer the
  VBlank fills is taken with the timer's signal held.
- **For phase 2** (a player's report from normal play, which runs on the
  real-time clock): two ways, the first the plan. The first is what Game >
  Record replay does from the VSync it starts at (notes/replays.md); the
  pacer for a slow host is not built: a frame that overruns slows the game.
  1. Run players on the virtual clock: `MEMORIES_DETERMINISTIC` in a window
     is already paced to the game speed, and pause and frame step work. What
     it changes: a host too slow for a frame slows the game instead of
     letting VBlanks pass (the console's way, and the real-time clock's, is
     a frame that counts two VBlanks), and the music's sequencer follows
     game time, not the wall clock. The audio mixer stays on real time.
     This needs a pacer that lets a slow frame cost VBlanks the way real
     time does, decided only from virtual time (for one, a frame that overruns its VBlank budget, as
     measured in virtual time by the work done, gets its second VBlank),
     and a check that a played session looks and sounds the same.
  2. Record the real-time clock instead: at every `advance()` the elapsed
     time it took (`elapsed`, and `real_now` for the sequencer's counter,
     `run_tick` in libetc.c) and at every `Platform_WaitVBlank` turn, keyed
     by a count of service calls since the start; a play feeds the same
     values to the same calls. About two thousand service calls a second
     (the VBlank wait wakes every 0.5 ms on Linux, about every millisecond
     on Windows), so a few tens of KB a second
     before compression; the interrupt clock (`MEMORIES_CLOCK=interrupt`,
     the profiler) would be left out. Not built: the first way makes every
     session replayable with nothing recorded but the pads.
- **Checked:** the duel-hand-camera input recorded to frame 7143 and played
  back without it: the 7143 frame hashes and the 213 input changes agree.
  A play from a state with state checkpoints agrees; with its first press
  removed, the check names VBlank 3 and the first RAM range that differs.
  Unset, a run's 7000 frame hashes equal origin/master's.

### 4. Replays

A replay is a file with:
- **a header:** the build id, OS, mods and load order, language and settings;
- **a start:** boot, or a state;
- **its kind:**
  - **recorded:** the exact per-VBlank input stream, plus checkpoints (a frame hash every N VBlanks, and optional states). Exact, but code that shifts timing breaks it;
  - **scripted:** a Python scenario on the client below (`wait_until`, semantic actions). It survives timing changes.

The two kinds are named in the format from the start, so the first one does
not decide the shape of the second.

`tools/pc/replay.py play FILE --check` runs a replay and reports the first
VBlank whose frame differs. When a state checkpoint exists, it also reports
the first RAM range that differs, none of it masked.

Replays live in `tests/pc/replays/`. They need the disc, which the port's CI
does not have (only the matching build gets the retail executable, through a
secret). So they are a **local gate**, run like `smoke.py` before a PR, until
CI can hold retail inputs.

**Landed** (`tools/pc/replay.py`; its docstring has the format):

- **Container:** a folder of text (`replay.json`, `recording.txt` or
  `scenario.py`), which is what `tests/pc/replays/` holds, or the same files
  in a zip (`.yfmreplay`) with any states, to pass around. The header is the
  recording's own lines: the build id, the OS, every setting, the mods that
  were on (the crash reports' `mods` fact: the order is the manifests', not
  the load order yet), the language. A play writes that settings file and
  turns each mod beside the executable on or off as the header says.
- **No game data:** a save state holds the 2 MiB of guest RAM, the disc's
  code and data, so `record` refuses a start state or a state checkpoint for
  a replay under `tests/pc/replays/`: those start from boot and check frame
  hashes. Replays with states stay outside the repository.
- **Making one:** `replay.py record OUT --session FILE.py` runs FILE.py's
  `run(game, out)` on the client with `MEMORIES_RECORD` on and packages the
  recording (`--state` to start at one, `--states-every N` for checkpoints,
  `--hash-every N` to keep every Nth frame hash); `--recording` packages a
  `MEMORIES_RECORD` file made any other way; `--scripted FILE.py` keeps a
  scenario, `run(executable, out)`, whose assertions are the verdict.
  `--mods FILE.py` records with the data mods FILE.py's `make(folder, root)`
  writes (from the repository and the disc: a texture pack's images are the
  game's, never kept in the replay) and keeps it as the replay's `mods.py`,
  which every play runs into its own folder (`MEMORIES_MODS_DIR`).
- **Checking:** `replay.py play FILE --check` plays a recorded replay with
  `MEMORIES_PLAY`, records the play, and names the first frame hash that
  differs (its VBlank and the frame it was; one the play does not reach,
  the run having ended or taken another path) and, at the first state
  checkpoint whose RAM differs (the `memory` chunk, all of it; the
  other chunks not compared), the first differing range. `--update` takes
  this build's hashes as the expected ones. A nonzero game exit, timeout,
  missing recording/end marker, or premature end fails playback, including
  when hashes are thinned or `--check` is omitted. `--update` leaves the
  expected recording untouched on these failures, and the run's diagnostic
  folder is kept. `replay.py run` checks every
  replay in `tests/pc/replays/`, like `smoke.py`. Each play gets a folder of
  its own (`tmp/pc/replays/<name>-XXXXXXXX`), so two at once never share one.
- **In `tests/pc/replays/`:** `first-duel` (recorded: boot to the first
  card played in the first story duel, a frame hash every 4 frames;
  `session.py` records it again), `full-duel`, `credits` and `menus` (the
  64-bit build's gate on feat/x64-x1: a duel with a fusion, magic cards
  and 3D battles to its rewards, the whole credits, the main menu's
  screens; recorded with `goto` and arranged decks, which the C lines
  replay), `state-load-rng` (scripted: a real bug, below) and
  `state-load-cpu` (scripted: a state saved while the CPU duelist thinks,
  loaded again in the same game, must replay its 600 frames; it failed at
  the first before "Port: a loaded state finishes the VSync(0) it resumes
  in", and passes with it), `state-load-mips-stack` (scripted: record 330's
  3D battle from a state, record 320's, then 330's from the same state
  again must draw the same frames; it failed from +679 before "Port: save
  states carry the interpreter's stack", and passes with it; it runs the
  reference build with every module interpreted, as no shipped game has the
  interpreter), and
  `x64-data-mods` (recorded with two data
  mods, a card pack and a recolored texture pack, made by its `mods.py`:
  the 64-bit build's data mods gate), `dark-hole` and `spellbinding` (the
  bolt effect, 17 and 13, which crashed the 64-bit build until its vertex
  step stopped sign-extending a guest address; recorded on 32-bit, they
  fail on that build) and `build-deck-add` (a card back to the chest and
  another into the deck, the path that crashed arm64).
- **The bug as a replay:** `state-load-rng` buys a pack from a state, loads
  the state in the same game and buys it again with the same presses. On
  this branch without "Port: save states carry the game's random seed" it
  fails (`dealt {4, 5, 7, 7, 9}, then {2, 4, 5, 6, 8} after loading it`);
  with it, it passes.

### 5. The Python client

`tools/pc/yfm_control.py` holds all the game knowledge:
- **Launch:** starts the game with the usual private settings, user and mods folders.
- **Symbols and structs:** reads symbols from the symbol table the port already ships for state relocation, and decodes structs from `src/game/*.h` and `notes/`. `state()` gives the mode, both duel sides (LP, hand, field), the deck, chest, starchips and opponent as data.
- **Primitives:** `press(keys)`, `wait_until(predicate, timeout)`, `shot()`, `ram()`.
- **Semantic layer:** `goto_free_duel(opponent, deck)`, `play_card`, `attack`, `fuse`, built on pad and poke.

**First cut landed** (`tools/pc/yfm_control.py`, `Game`):

- **Launch:** like `smoke.py`: a `tmp/pc/control/run-XXXXXXXX` folder of
  its own (or `out=`) with the settings file (`settings=` by key, the rest
  the defaults), the user folder and the log; the mods shipped beside the
  executable, or `mods_dir=`; `MEMORIES_DETERMINISTIC=1`, headless by
  default; Wine for a Windows build off Windows (`smoke.launcher`). A free
  port is picked and retried if the game cannot listen on it. The process
  ends with its `Game` (`with`, `quit()`, or when the object or the
  interpreter goes), since a game whose client has gone runs on. A command
  whose reply takes over `command_timeout` seconds (300 by default, `None`
  for no limit) takes the game for hung: it is ended and `GameHung` (not a
  `RuntimeError` or `TimeoutError`, which scenario loops catch to go on)
  names the command, the last frame and the log's last lines, again for any
  later command, instead of the client waiting for good.
- **Primitives:** `step`, `info`, `mode`, `resident(module)` (an overlay's
  identifier word at its load address), `pad`, `press(keys, hold=6,
  after=6)` and `presses` (names: `start`, `cross`, `up+cross`...),
  `wait_until(predicate, timeout)`, `wait_mode`, `press_until(predicate,
  keys)` (a press every so many VBlanks until something holds: dialogue
  and menus without counting frames), `shot`, `hash`, `peek`/`poke`/`u8`/
  `u16`/`u32` by address or symbol, `save`/`load`, `quit`.
- **Symbols:** three kinds of name. A *pinned* global (a game unit declares
  it and nothing defines it: `D_8009B26C`, `gDuel_aDeckCardRecords`) is at
  its retail guest address, which the build's own `vars.txt` gives. A name
  the build neither defines nor pins (`gDuel_wPlayerLifePoint`: no code of
  the game's refers to it) has one copy, guest RAM at its retail address,
  read from `config/pc/guest_addresses.txt` with constants as fallbacks, each
  with the header it comes from. A variable a
  game unit *defines* (all of the small data, `.sdata` and `.sbss`, and some
  `.data`: `gGraphics_sViewportX`, `D_800907D8`) is in the executable at an
  address of the build's own, and its retail address reads the guest RAM
  beside it (0, with the Deck on screen; a poke there did nothing). The
  build writes those to `symbols/<build id>.vars.txt` on every target: one
  `address size name` line for every variable it defines that a client may
  name (every data and bss symbol between the `game_data`, `game_bss` and
  `ovl_*` markers, and the ones the retail table names that the game's or
  the port's own objects define outside them, not a library's: `open` is
  not the game's; those in read-only data end in ` ro`) and one `address 0
  name pinned` line for each global it pins to its retail guest address. A
  function's static is listed under the compiler's name
  (`Duel_RitualFlight.flight`; GCC on Linux may add a number to it,
  `passwords.6979`, which changes from one build to the next, so those
  names are not stable across builds). It is a separate file,
  since the table state relocation reads would have to find the variables in
  the same place in two builds. The client (`Game.locate`) asks the game with
  `peek @NAME 1`: a defined name is then read in the process, a pinned one
  at the retail address the game gives, and a name the table does not have
  at its address in the retail table, or a `KeyError` when that has no
  such name either; a game with no variable table is a `ControlError`
  naming the variable, not a guess, and a name with a `+`, a blank or other
  characters a name does not have a `ValueError` (the offset is `peek`'s
  argument). An executable too old to be asked (it
  answers `usage`) gets the retail table, with a warning on stderr that says
  it is wrong for small data. The file is shipped with the build: in the
  desktop package (`symbols/`), in the APK (`build/symbols/<id>.vars.txt`,
  unpacked by `android.c`) and by `tools/pc/android/device_run.py`. The
  translated ARM64 backend has no table (`Memories_SymbolTablePath` in
  `state_translated.c` always fails), so by name it raises until that backend
  writes and loads its own.
  `tests/pc/control_small_data_runtime.py` is the gate.
- **`state()`:** the mode (and its flags), the opponent
  (`gDuel_bOpponentID`), the starchips, the deck (`gDuel_awPlayerDeck`),
  the chest (`gLibrary_abCardChest`) and, in the story or a duel, both sides
  (`D_800E9FF0`, `duel_side_state.h`): LP shown and real, the maximum, the
  deck cursor, the hand and the field. Cards come from the 30 records at
  `D_801A7AD8` (`duel_card.h`), 15 a side: five hand slots, five monster
  zones, five spell and trap zones (`D_800907CC`, `D_800907D8`); a hand slot
  is empty when its byte at +0x1A is negative (the record keeps the card).
  Checked against pictures of the first duel's hand and its first monster.
- **Example:** `tools/pc/examples/control_first_duel.py` boots, starts a new
  game, follows the story to the first duel by the mode and the modules,
  reads both LP and the hand, plays the first card and takes four pictures,
  in one process (about 13 s), with no frame number anywhere. Two runs
  agree on every number and picture.
- **Semantic layer** (on pad presses and waits on what the game holds):
  `goto(target, opponent, deck)` (step 6) and `duel_ready()`; in a duel
  `phase()` (`gDuel_wSceneStateFlags & 0xF`, the index into
  `gDuel_apfnSceneStateHandler`: 4 hand, 5 field, 7 placement, 8 position
  and guardian star, 9 battle, 10 turn switch, 12-14 the result), `turn()`
  (`D_8009B1D5`), `wait_turn()`, `field()` (four rows of five as the player
  sees them, laid out by the game's grid `D_800907D8[0]`), `play_card(slot,
  face_up, star)`, `fuse(slots)` (Up marks each, in order), `attack(column,
  target)` and `end_turn()`. The hand's cursor is found by
  `gDuel_wSelectedCardID`, the field's and the attack target's by their
  `DuelFieldCursor` column bytes (`0x800E9F57`, `0x800E9F73`, found by
  watching RAM while pressing). A card goes to the zone the game offers
  first; the game asks for a card every turn, so an attack follows a play.
  A card record counts only with `DUEL_CARD_FLAG_OCCUPIED`; its flags are
  decoded (face down, defense position, used this turn). Checked in a duel
  against duelist 3 with cards 1-40: a monster played, the turn ended and
  the opponent's monster came, a second played and an attack on the
  opponent's defending monster (6500 LP after it, the attacker kept), and
  a fusion of two hand cards.
- **A 3D battle without a duel:** from the debug menu (`goto("debug")`),
  poke the two model records into `D_800EF658` (card id, then who wins,
  defense and the guardian star), the mode to come back to into
  `D_8009B269` and 1 into `D_8009B26C`; the battle runs as the duel's
  Square would start it and ends when the mode byte leaves 1.
  `tools/pc/model_oracle.py` runs every MODEL.MRG record's battle this way
  (notes/pc-build.md, "The model modules' oracle").
- **Acceptance rewrites:** see Acceptance below.

### 6. Jump to

One code path, used by both Debug > Jump to and the client's `goto`. It
wraps the game's own debug menu (mode 0, 20 entries) with parameters: the
opponent, and the deck through the `DEBUG_DECK` path. Built once, offered in
two places.

**Landed** (`src/pc/platform/title_jump.c` and its game side
`src/pc/overrides/title_jump.c`; the channel's `jump`; the client's
`goto`; Debug > Jump to):

- **The path:** a jump to another screen is held (`TitleJump_RequestTo`)
  and taken where Title Screen's is, between two mode runners. From
  anywhere but the debug menu the game first leaves for the title exactly
  as Title Screen does (the sequence checked from eleven screens). The
  title skips its opening movie and its menu gives way at once with the
  choice retail has no case for, 10 (the hidden SAVE), which
  `Main_ApplyMenuSelection` turns into the debug menu (mode 0). Once that
  menu is idle (mode byte `0xC0`, no step running), the target's entry is
  taken as Cross takes it: the cursor on it and `D_8009B2EB = entry + 1`.
  Entries: Free Duel 8, DeckEdit 7, Detail 3 (the Library), Password 11,
  3D MAP 6 (the campaign map), Option 16; `debug` stops at the menu. The
  menu's DUEL entry fights duelist 1 with the debug arming, so `duel` is
  armed as the Free Duel screen arms one (`func_80024DC8(-1, opponent,
  0x6000, 0x6000)`, back to Free Duel after), with the deck first set
  through `MEMORIES_DEBUG_DECK`'s parser (`Cheats_SetDeck`); a duel with
  no deck given and none in the save is refused. The credits have no entry:
  their mode is set, as `MEMORIES_MODE_AT` does. A state load drops a
  waiting jump, as it does Title Screen's request.
- **Offered in two places:** Debug > Jump to lists Debug Menu, Free Duel,
  Build Deck, Library, Password, Map, Options and Credits under Title
  Screen (no parameters there: a duel needs an opponent and a deck, which
  only the channel takes); `jump TARGET [OPPONENT [DECK]]` on the channel,
  and `Game.goto(target, opponent, deck)` on the client, which steps until
  the target's mode runs. `Game.duel_ready()` then leaves the deck screen
  every duel opens with (Circle) and waits for the dealt hand.
- **Checked:** one game, from before the title, jumping in turn to the
  Library, Build Deck, Password, the map, Options, Free Duel, the debug
  menu, a duel against duelist 3 with cards 1-40 (its hand dealt from
  them), the title and the credits; each screen's picture is the one its
  menu opens. `pc_title_jump` covers the request, the title's hand-over,
  the wait for the idle menu and the state load.
- **Not yet:** a jump during the credits restarts the game (Title Screen's
  rule) and is lost with the process.
- **Checked before it is taken:** `TitleJump_RequestTo` refuses an unknown
  screen, a duel without a duelist (0 is none), a deck that names no card
  (parsed by `Cheats_DeckCount`, nothing written) and a duel with no deck
  given and none in the save; the channel answers `err` with the reason. A
  deck given replaces the save's deck, as `MEMORIES_DEBUG_DECK` does. Each
  jump taken is counted (`TitleJump_Count`, `info`'s `jumps`), so `goto`
  waits for its own to land even to the screen already running (it leaves
  and comes back), and a duel after a duel gets its own opponent and deck.
  A `jump title` while the credits' save prompt is up waits for it to close,
  as Title Screen's request does.
- **Also:** the new menu items run the same `TitleJump_RequestTo` as the
  channel and were checked through the channel, not clicked in a window. A
  jump asked for during the opening movie waits for its end (the movie
  skip is decided as it starts). `goto("title")` at boot only waits for
  the title there (no jump is made: it is already the title's loop).

### Acceptance

The tool is accepted when it does these in game, with less code than today:
- **`fx.py`:** the duel-effect scenarios rewritten on the client.
- **`test_packs.py`:** rewritten on the client.
- **A real recent bug:** one (the Raigeki crash, or the CPU planning with replaced cards from #232) turned into a replay that fails on the build before its fix and passes on master.

If the API cannot express these cleanly, the API is wrong.

**Where it stands:**

- **`fx.py`:** `tools/pc/test_duel_effects.py` (162 lines; the review's
  `fx.py`, `scenarios.py`, `stateedit.py` and the state-making script were
  219, with a story-input prefix and twenty saved states besides). One game
  a side, native and `MEMORIES_DUEL_EFFECTS=interpreter` (on the reference
  build: the game with the MIPS interpreter, which no shipped game has;
  `tools/pc/reference_build.py` builds it when it is missing), run side by side;
  each of the twenty scenarios is a `goto("duel", opponent=1, deck=...)`
  and the duel actions, the review's state edits done in the one frame
  between the shuffle and the deal (`duel_ready(before_deal=...)`:
  `arrange_deck` for the opening hands, the opponent's deck made a trap).
  The two sides must agree on every frame hash and effect call, and each
  scenario must call an effect: 20 of 20 agree, in 1 min 41 s for both,
  with the effect ids the review saw (Raigeki's 2, the ritual's 22, Exodia's
  19 and 24, the battle's 2 and 3...). Two scenarios changed: the review's
  story duel had Simon attack Kuriboh; in a free duel he does not, so
  Kuriboh attacks his monster instead; and the ritual's guardian star is
  asked during the card's use, which the actions now answer.
- **`test_packs.py`:** rewritten on the client: the Password screen by
  `goto`, the starchips and the owned cards poked in place of a state
  patched offline, each purchase from the same state loaded in the same
  game, the checks read as data, the resumed purchase in a second game and
  the no-mod case in a third. The same nineteen checks pass, in 16 s
  against 54 s for the old one (fifteen processes) on the same build; 265
  lines against 279, most of both being the mod it makes.
- **A real recent bug:** `tests/pc/replays/state-load-rng` (step 4) fails on
  this branch without the random-seed fix and passes with it.

## Phase 2: a bug report that is a replay

**Help > Report a problem** writes a zip a player can attach:
- a replay of the last minutes: a recent state checkpoint plus the input recorded since;
- the active mods, with versions and load order;
- the settings and system info (Help > System info);
- the end of the log;
- a picture.

An agent reproduces the report from the replay, fixes the bug, and the
replay joins `tests/pc/replays/`.

## Rules

- **Opt-in:** pixel-identical when off.
- **Port only:** everything is under `src/pc` and `tools/pc`, so the console build is untouched.
- **x64-clean:** G32 annotations; `check-g32` stays at 0.
- `src/pc/render/present_pass.c` is not touched.
