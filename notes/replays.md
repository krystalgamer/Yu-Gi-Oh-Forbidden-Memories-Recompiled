# Replays for players (#523)

A replay is a play session kept as one file, a `.yfmreplay`, that the game
plays back exactly: the same frames, the same sound, the same duel. This is
the desktop's first part; [agent control](agent-control.md) has the
recorder underneath and the agents' tools.

## Recording

**Game > Record replay** (or **F8**, bindable in Game > Controls) starts at
the game's next frame; **Game > Stop recording** (F8 again) ends it. The
file goes to the user folder's `replays/` (on Windows
`Documents\My Games\YFM Re-Decomp\replays\replay-YYYYMMDD-HHMMSS.yfmreplay`),
and a notice names it. Closing the game, or anything that restarts it
(Apply & restart in Mods, a language change, Stop replay), saves it too.

When a recording stops, its file is made **on a thread of its own**, and the
game goes on: see "Packing" below. The notice ("Replay saved", or why not)
comes when the file is whole.

When a recording starts:

- The game switches to the **virtual clock** (the one the agents' replays
  have always run on) from that frame until the recording stops. In a
  window it is paced to the game speed; Pause, Frame step and Turbo work as
  before. A host too slow for a frame now slows the game instead of letting
  a VBlank go by.
- The **sound** is mixed on the game's thread as the virtual clock steps,
  and the sound device plays those frames from a queue (`src/pc/audio/fifo.h`)
  instead of mixing them itself. The game's sound driver reads the voices'
  levels, so where the device's thread mixed, a device that asked a little
  earlier or later changed the game. At 100 % the queue's fill paces the
  game (`pace()`, which calls `AudioFifo_PaceGrid`, the one function the
  pacer test runs too): each VBlank's period is nudged
  by at most 1/128 toward about 70 ms queued (3072 frames, ±512, or ± the
  device's own pull where that is more, up to 1024: `AudioFifo_Burst`, the
  latest pull that played, 1024 for AAudio on a phone, whose pulls swing
  the fill a VBlank sees by that much), and a
  frame late after a stall does not catch up while the queue is above
  that, so the latency neither creeps up after stalls nor drifts with a
  device whose clock is a little off. Only when the host sleeps changes:
  the game sees the same. It is off with no device (the silent sink) and
  under a control client, which steps the game itself. At Turbo the device
  skips what it cannot play (past 139 ms); while paused it plays silence.
  Where the queue runs dry (a stall, a pause) the last frame fades out over
  64 frames (1.5 ms), and the sound fades in as long when it comes back,
  instead of cutting to zero and back (`AudioFifo_Fade`: the device's side
  only). The other jumps are crossfaded over the same 64 frames from the
  last frame the device heard (`AudioFifo_Join`): the FIFO's switch on (the
  device's own mixer's last frame fades out as the queue's first come up),
  its switch off (the device's own mixer fades in from the FIFO's last
  frame, also after a silence) and a skip past 139 ms at Turbo (also from
  digital zero at full level). A stop and a start between two calls of the
  device (the gate reads "on" both times, the FIFO was reset in between) is
  joined too: every switch counts in the gate's one atomic word, and a call
  that finds the count moved is handed over from the last frame it gave. All of
  it is the consumer's alone (the gate's ordering is unchanged), so the game
  sees the same. The
  HUD's audio line then shows the queue's own numbers: the
  fill in ms, its underruns and the frames skipped (and `MEMORIES_TRACE=frames`
  logs them with the frame times, every 120 frames, for a run nobody watches).
- A **start state** is taken and loaded at once (a short hitch), so the
  recording begins exactly as its playback will, with only what a state
  holds.
- The player's **progress** is copied into the replay: the save slots
  (`saves/`), what they keep beside them (`cards/`, `packs/`, `duelists/`,
  `decks/`, `tower/`) and the memory card images (`memcard1.mcd`,
  `memcard2.mcd`), as they are at the start.
- Each active **code mod's own folder** (`mod-data/<id>/`: the ini a mod reads at start) is copied too, unless the mod's
  manifest says `"replay_data": false`, within the caps below ("A mod's data", under Playing): so a play reads the
  recorder's configuration and looks as recorded. Which mods' data went in, and which did not and why, is on
  one `F mod-data:` line of the recording.

**Game > Record replay from boot...** is the other kind. Where Record replay
starts from the game as it is (a start state), this one restarts the game and
records from its first frame, so the file holds **no start state**: nothing of
the game's RAM, which is the disc's code and data, only what the player
pressed and their own progress. Choose it when the replay is to be shared.
It is menu-only (no key, so the Controls list does not grow), on Android too
(the control channel's `record_boot` works there as well). It asks first, as Game > Restart game
and File > Stop replay do ("Restart the game and record a replay from its
first frame? Unsaved progress is lost."; Cancel is the default): a restart
drops what is not saved; File > Play replay... asks the same once its file is
chosen.
The restart is the one that item uses (`Platform_RestartGame`); the name of
the new file is left in `replays/next-record.txt`, as Play replay leaves its
file's in `next.txt`, and the next start takes it (`Recorder_Prepare`) and
records from the first VSync, on the virtual clock from frame 0. A marker is
two lines, the time it was made and the file, and is an order only while
fresh (under 120 s, so a slow start or a scan still counts; a clock set back
by up to 10 s does not spoil it) and once removed: the leftover of a restart
that never came (the monitor could not start the game, the new process died
first), a marker of the older format and one that cannot be removed (a
read-only folder, an antivirus) are dropped with a line on stderr and never
honoured, so a later ordinary start does not record or play by itself
(`take_marker`, replay_file.c, for both markers). Both are taken at every
start, `MEMORIES_PLAY` or not, so none waits for a later one. One that was
there and was dropped is told to the player too (a notice, as the other
refusals are): they asked, and nothing happened. The markers are taken in
`Recorder_Prepare`, which `main()` calls after `Monitor_Main` returned and
before the window opens (it was `Recorder_Init`, at the game's
`ResetCallback`, before the replay's settings had to be known: the take
moved with the read, and still ends up in the game's own process, so the
Windows monitor, which never gets that far, never takes one). Every rule
above is unchanged: the 120 s freshness counts the start's whole age (a take
sooner only shortens it), a stale one is dropped with its notice, and the
sweep of what a game that did not finish left (`ReplayFile_RemoveLeftovers`,
still in `Recorder_Init`) is still told the name the take got, so it leaves
the from-boot target's own folder alone. `player_replay_test.py`
(`markers_are_taken_early`) checks the 100 s and 130 s cases and that
folder. A marker is used up a little sooner than it was: before the window
opens, so a start that dies in `Platform_Open` (or whose loading window is
closed) has consumed a Play or Record request that, taken at `Recorder_Init`, would
have waited out its 120 s for the next start. That is accepted: the player asks
again, and a request that cannot be honoured is not left to fire at a later,
unrelated launch. `Recorder_Prepare` runs on Android too (`main()` is the same
code there): its markers come from the control channel's `record_boot` (the
replay items are not in the phone's menus yet), and it reads `MEMORIES_PLAY`
when `environment.txt` sets it.
When the restart itself fails,
the request is taken back (`ReplayFile_DropNextRecord`, `ReplayFile_DropNext`)
and the player is told: the menu with a notice, the control channel by
detaching (its `ok` went out before: a restart that works never returns,
and an `err` after the `ok` would be read as the reply to the next command;
the client sees EOF either way). Under the Windows monitor the game ends
before the restart is tried (`Win32_Restart` only tells the monitor), so it
cannot take anything back: the monitor does when its `start_game` fails
(`restart_failed`, monitor.c: both markers, a line in the session log and a
message box). A restart that fails without the monitor has already dropped
`MEMORIES_CONTROL` and applied `MEMORIES_RESTART_ENV` in this game's
environment (`Platform_RestartGame`, before `execv` or `CreateProcessW`):
a client may connect again, since the listener was set up at start, but the
end-of-replay rule below reads the variable. The game that
comes up is an ordinary boot (the logos, then the title), with the player's
saves as they were when the game restarted. Stop and a restart
end it as for a recording from here. The item is off while a recording or a
replay is on.

### Packing

Stopping a recording used to pack the zip on the game's thread: 108 ms
measured (a 2.5-minute recording from here: 87 ms deflating the 7.6 MB start
state at level 6, 9 ms the recording's 8400 frames, 4 ms creating the file,
3 ms removing the folder, 3 ms the progress, 2 ms the header; a recording from
boot has no state to deflate), during which the game did not run, the sound
FIFO ran dry and the player heard a gap. Now `Recorder_Stop` (F8, the menu, a host action
that ends a recording, a restart) does only what has to be the game's: it
writes the `E` line, closes `recording.txt`, notes its length and hands the
working folder (`<file>.parts`) to a thread of its own
(`ReplayFile_PackStart`, replay_file.c; 0.6 ms measured, logged as
`record: stopped, N ms on the game's thread`). The thread reads and writes
files and nothing else: no guest memory, none of the game's clocks and no notice, so the game
sees nothing different (`MEMORIES_CLOCK=interrupt`'s signal is blocked in the
thread that starts it, so the new thread starts with it blocked). It prints
nothing to a stream either: a thread that printed a number while the process
was in `exit()` hung the Windows process (`pack_thread`).
It writes `<file>.partial` and renames it to `<file>` when the zip is whole
(on Windows over a file that is there, written through): the `.yfmreplay` is
there whole or not at all, and a failure removes the `.partial` and keeps the
folder, as before. How it went is told on the game's thread, by the same
notice as before, when the recorder takes the result (`packs_ended`, from
`Recorder_Point` and from the notice poll): the pack's own thread never
calls `notify`.

- **A new recording while a pack runs** does not collide: every recording has
  its own folder, so a new one to another name starts at once, and up to four
  packs run together (a fifth is packed on the game's thread, as it was
  before). One to the **same** file is refused ("An earlier recording to this
  file is still being packed: try again in a moment"), since the folder is
  the pack's; a name made for a new file (`ReplayFile_NewName`) skips a name
  whose pack still runs, so F8 twice in a second does not. "The same file" is
  decided by what the path names, not by how it is spelled: both are made
  absolute, with `.`/`..` and doubled slashes taken out, links followed where
  they exist, and, on Windows (and macOS), compared without case and with
  either slash (`replay_file.c`, `canonical_file`): `record C:/u/replays/a.yfmreplay`
  and then `record replays\A.yfmreplay` while the first packs is the same
  refusal, not a folder deleted under the thread.
- **Quitting or restarting while a pack runs** waits for it, bounded to 30 s:
  `atexit` (closing the window, the control channel's `quit`, the end of a
  replay) and `Recorder_BeforeRestart` (Platform_RestartGame: a restart, a
  `record_boot`, a language change, which end the process with `execv` or
  `TerminateProcess` and so would cut the thread) call
  `Recorder_FinishPacking`. A script that does `record stop` and then `quit`
  finds a whole `.yfmreplay` after the game has gone. A game that is killed
  or crashes leaves the `.partial` and the folder, never a half file.
- **The control channel's `record stop`** stays synchronous in what it
  promises: it reports `ok` only after the file is whole (it waits for the
  packs inside the command, where the game is held anyway), so a client that
  gets the `ok` can read the file. When the wait runs out (30 s: a stuck
  disk) the recording is stopped all the same and the reply is
  `err recording stopped, but the replay is still being packed: the file
  appears when the pack ends`, never an `ok` for a file that is not there; the
  pack goes on, and the quit that follows waits for it again. A failed pack is
  told as before: the notice and the log, `ok` all the same. A recording ended by a host action
  (`load`, `poke`, `jump`...) is not waited for: the file is there by the
  time the game quits, or in a moment.

- **Notices** are queued (`notice_queue.h`, eight, the menu shows one at a
  time): a failure ("Replay not saved") is never taken by the notice of the
  same poll ("Recording not started") or by the "Replay saved" of another
  pack that ended with it. When the queue is full the oldest success goes
  first, then the oldest notice; the log has every one.
- **Leftovers.** A game that is killed or crashes, an exit that gave up after
  30 s, or a restart that cut the thread leaves `<file>.partial` and
  `<file>.parts` (about 8 MB) in `replays/`. At startup (`Recorder_Init`,
  `ReplayFile_RemoveLeftovers`) those are removed, and only those: names ending
  `.yfmreplay.partial` (a plain file) or `.yfmreplay.parts` (a folder) in the
  user directory's `replays/`, never a `.yfmreplay`, never anything outside
  that folder, never a link or a folder that holds one (nothing is followed:
  on Windows `Mods_ImportRemoveTree` follows a junction, so a link anywhere
  inside leaves the whole folder alone). Not the files of the recording this
  start is about to make (the marker `next-record.txt`'s file, whose folder
  `ReplayFile_Begin` makes anew anyway), nor of a pack of this process. And
  only what has not been touched for **an hour**, by the newest file in it
  (a folder's own time says only when a name came or went): a second game on
  the same user directory may be recording (its `recording.txt` grows at
  every frame) or packing (its `.partial` grows) right now, and the time is
  long enough that a game that is paused for ten minutes is not taken for
  dead; what is left is 8 MB until the start after the hour.
- **A recording the game was closed in** (Android). The phone may kill the
  app while it is in the background, and a recording goes on there (the
  clock stops, nothing is lost) until that happens. At the next start,
  before the sweep above, `ReplayFile_Salvage` ends each `<file>.parts`
  whose `recording.txt` has no `E` line: what follows its last whole `H`
  line is cut (a line the kill tore, the inputs of a frame that never came),
  an `E` at that line's VBlank and frame is written, and it is packed into
  `<file>` on the pack thread. When the pack ends the notice says "Replay
  recovered: the game was closed while it recorded; the replay was saved up
  to there, as <file's name>." One that has its `E` line (stopped, and killed while it was
  packed) is packed as it is, and told as "Replay saved". A salvage whose
  pack fails (a full disk) is told at that start and marked (a
  `salvage-failed` file in the folder): the folder is the sweep's after. One
  whose pack is cut off (the game closed again) is tried again. One with no
  readable recording, neither an `H` nor an `E` line, or (from here) no
  `start.state` is left to the sweep, as is one with its `E` line whose
  `<file>` is there already; one with no `E` line beside a `<file>` is a
  newer recording to that name: once it is ended the older file is removed,
  and its pack takes the name. Only on Android, where the app runs one game process at a time
  (`SDLActivity` is `singleInstance`; Restart and OpenWith run no game): on
  a desktop a recording with no `E` line may be another game's under way,
  so the hour's rule alone applies there.
- **Test knobs**: `MEMORIES_REPLAY_PACK_HOLD_MS` makes every pack's thread
  sleep that long before it reads anything, and `MEMORIES_REPLAY_PACK_WAIT_MS`
  sets the bound of the waits (default 30 s); `player_replay_test.py` uses
  them so that "refused while a pack runs", "the quit waits" and "the wait runs
  out" do not depend on the speed of the zip.

What is recorded is the pad bits the game reads at every VBlank, from every
source (keyboard, controllers, the mouse's and the touch controls' buttons),
with a frame hash at every frame, and a header: the build, the OS, the
settings and the mods that were on.

The header's `F settings:` line holds **every** key, whatever the number of
them: the recorder writes it from the settings themselves (`Settings_Line`,
settings.h, a buffer as long as the line) and not through the monitor's facts
block, and `replay.json` takes it, and the mods line, with no size of their
own (`header_json` reads a line of any length and sizes its output from the
values). The crash reports' `settings` and `mods` facts are built the same
way (main.c `note_settings`); the monitor's facts block (4096 bytes for all of
them) is the one limit left there, and says so on stderr when a fact does not
fit. `player_replay_test.py` checks that the recording and `replay.json` have
every key of `settings.c`, and `replay_pack_test.c` that a header of 800
settings and 300 mods is whole.

## Playing

**File > Play replay...** picks a `.yfmreplay` and restarts the game into
it, once asked ("Restart the game and play the replay? Unsaved progress is
lost."; Cancel is the default), as the other restarts are; in a tower's duel
it is refused with the tower's notice, as they are. The window and the sound
are on; the player's pads and keys do not reach the game (the replay's do):
they are the replay's remote instead (jump back and forward, pause, the
timeline; "Jumping in a replay", "The remote" below, and File > Replay).
Pause (P), Frame step (`.`) and Turbo (Tab) work. At its end the game pauses
and says so; **File > Stop replay** goes back to the title (the game
restarts). Agents and tests play one with `MEMORIES_PLAY=file.yfmreplay`,
which ends the game at the replay's end when headless or when
`MEMORIES_CONTROL` is set (a control client gets no answer from a pause). The
menu's restart drops `MEMORIES_CONTROL`, so a menu play keeps its pause,
unless a scripted check puts the variable back through
`MEMORIES_RESTART_ENV`: then the play ends the game, as one with a client
does. The rule keys on the variable, not on an attached client: it is there
from the first frame, and the game waits for the client at start, so a
client that is late or has left does not turn the end into a pause a script
waits on. The control channel has no play command.

**A replay plays with the settings it was recorded with, never the viewer's.**
It is read early, in `Recorder_Prepare` (`main()`, before `Platform_Open`
loads the settings, applies the mods and builds the text): the recording's
`F settings:` line gives every game and picture setting (the table below),
and each is laid over the viewer's value (`Settings_Override`, settings.h).
The override is **never saved**: `settings.txt` is written from the viewer's
own values (`stored[]`), so a play, a crash in it, or a Game > Reload
settings leaves the file as it was (a reload keeps the overrides:
`Settings_Load` lays them over again). A `Settings_Set` on an overridden
setting changes the viewer's value only (what is saved, and what the setting
goes back to), not what the game sees. The replay also wins over a
`MEMORIES_<KEY>` variable for these settings, with one line on stderr
(`the replay's card_drops=3 wins over the variable MEMORIES_CARD_DROPS=5`).
The language is one of them, applied before the text is built. A replay in
a language this game has no text for plays on in English (US), as
`language.c` always did (it logs the fallback), and the player is told once, by
a notice: "This replay was recorded in <language>, which is not installed
here: it may not play as it was recorded." (A replay from a start state is
refused instead, by the state's own language check.) Choosing a language while
recording does not end the recording: it takes effect at the next launch, and
nothing in this run changes. The menu rows
of an overridden setting are dimmed with "set by the replay" while it holds,
and change nothing. The settings are the viewer's again, with no restart,
when the replay stops driving the game and the game goes on in the same
process (a host action ended it: `Recorder_HostAction`; its end came and the
game paused; its start state did not load): `release_settings` drops the
overrides, the rows light up and the picture follows. A restart (File > Stop
replay) starts from the viewer's settings.txt anyway. A replay with no
`F settings:` key for a setting (a file that predates it) leaves that setting
the viewer's. Two files are refused with a notice before anything is laid
over: one recorded on the real-time clock (`F clock: real`), whose frames
came each at its own moment, and one whose first line is a newer
`yfm-recording` format than 1.

**A replay plays with the mods it was made with, never the viewer's.** A recording writes which mods were
active when it began (below) and `Recorder_Prepare` hands that to the mod system before the mods are read
(`Mods_ReplayBegin`, `Mods_ReplayAdd`, `Mods_ReplaySetting`: mods.h). The mods the replay names are the ones that
are on, with the load order and options it had; every other installed mod is off. What the viewer has on, off or
set is not changed or saved: the replay's values are laid over the named settings
(`Settings_OverrideNamed`, settings.h) as the fixed settings' are over theirs, so `mod.<id>`, `mod.<id>.order`
and `mod.<id>.<key>` read as the replay's, a key the replay lacks under a mod it holds reads as not set (the
viewer's own is hidden: `Settings_OverrideNamedPrefix`), a mod's `set_setting` during the play changes the replay's
copy and goes nowhere, and `settings.txt` is written from the viewer's own values as ever.

- **A rule, not a list.** The registry is what the file says (ids, hashes, kinds, options); what an installed mod
  does about it is decided by `Mods_Load` as it reads each manifest (`replay_choice`, mods.c), because
  whether a mod is look-only is known only then, and the mods installed are not known before. On: a mod the
  replay names. Off: every other mod, **except** a look-only mod on a play from boot, which stays the viewer's
  (a mod of sounds only: on or off changes nothing the game computes). A file that calls a mod look-only when the
  installed one is not (a mod that gained code, or a file that lies) is on, as a mod that counts. Whatever turns
  a mod with code or data on while a replay is held (the replay, that file, a `MEMORIES_MOD_<ID>` variable), its
  `mod.<id>.` settings are the replay's: the viewer's are hidden and its `set_setting` stays in the replay's copy.
  From a start state a look-only mod is set as
  recorded too: the state's signature (`Mods_Signature`, state.c) hashes every active manifest, look-only ones
  included, and refuses any difference. (`Settings_VisitNamed`, which the signature reads, shows the replay's
  values and not the hidden ones; the files that keep the viewer's own settings, the modpacks' aside file and the
  profiles, read `Settings_VisitStoredNamed`, which never shows the replay's.)
- **A mod the device has no memory for** ([mods-window.md](mods-window.md#mods-too-big-for-the-machine)): one the
  replay names that is too big at the scan, or that memory runs out for as it is applied, is off for the play, and
  the differences say so (`mod X 1: recorded, here it is refused: ...`). A refusal during a play never restarts the
  game, which would come up without the play (the marker is taken), and writes nothing to `refused-mods.txt`, so
  the player's own starts are as they were. One during a start that records from boot restarts with
  `replays/next-record.txt` written again (`Recorder_RestartForMods`), so the recording starts with the mod left
  out at the scan; when it goes off in place instead, its cards stay in the list, and no recording is made, with
  a notice (`Recorder_ModsRefusedInPlace`, main.c). For the rest of that session no recording starts at all
  (F8, Game > Record replay, `MEMORIES_RECORD`), since its mod list would leave out cards the game holds;
  a restart (or Game > Record replay from boot...) clears it.
- **A code mod turned on or off in place** (Android, macOS: the translated game). A code mod's variables
  take their guest tokens in the order this process loaded the mods' code (`GuestRuntime_ModGlobals`,
  [macos-arm64.md](macos-arm64.md#native-allocation-boundary)); code is never unloaded. A play loads the
  replay's mods in their load order, equal ones in the order `F mod-set:` lists them, which is the order they
  went in place. A recording from here (F8, Game > Record replay, the control's `record`) is refused with "A
  code mod was turned on or off without a restart (<id>): a recording from here could not be played back.
  Restart the game first." when the code loaded is not that (`Mods_CodeAsAtStart`): a mod turned on in place
  whose load order puts it ahead of one already loaded, one turned off after its code loaded, or one turned
  off and on again after other code loaded (it went in place again, last). Its start state would be refused by the play's new process (issue #567). A mod turned on in place
  with the same load order as the others, or a later one, records as usual. A code mod still on whose object
  loaded and which then failed to start (broken) is refused with its own sentence, since a restart does the
  same: "The code mod <id> failed to start: a recording from here could not be played back. Turn it off (or
  remove it) in the Mods window and restart the game to record from here." Recording from boot restarts, so
  it is never refused. A code mod's fixed-address memory (3D Monsters' model arenas) is in the start state, and
  in the play's new process the mod takes the copy the load made when it maps it again; before, it was refused
  that memory and drew no monster, so a play from here recorded with a 3D monster on the field was out of step
  on Android ([pc-build.md](pc-build.md), "Fixed requests").
- **Mod cards' art** (`card_art_cache.c`): a record is the same bytes whether the cache is cold, warm or off, so
  it changes nothing a play sees. The pictures drawn from a card's PNG above the console's size are known from a
  card's first sight in the run; a start state carries the last 160 cards shown (`card-art-shown`) and its load
  makes them again, so a play from here draws them as its recording did, every frame. The pack finds the made
  pictures in VRAM again (`rediscover`) at the end of the first frame after the load, in the recording and in the
  play alike, and reads the PNGs that asks for in the same Service (`TexturePack_Service`): the recording's run
  had read them already, and a play in a fresh process read them one Service later, so the frame after that
  Service (the second after the load: the first is drawn before any Service, from the console's bytes in every
  run) drew the hand from the console's bytes, held in the other display buffer through the next, and the play
  said it was out of step at frame 1 (before December 2026, master too). Other palettes over the same words, which
  only the scaled picture samples, still arrive one Service later in a fresh process; the frame hashes do not see
  them. Without the chunk, a duel's hand of
  such cards differed in 372 of 373 frames of the same play. A start state saved before that chunk existed has
  none: such a card stays at the console's size until the game reads it again.
- **Which mods are look-only** (`Mods_LookOnly`, mods.c): no code, no disc data, no roster folder
  (`duelists/`, `decks/`, `drops/`, `portraits/` beside the manifest), and no top-level manifest key but metadata
  (`id`, `name`, `version`, `author`, `description`, `min_api`, `restart`, `enabled`, `legacy_setting`,
  `replay_data`, `settings`) and `audio`. Any other key makes it count: a needless "different mods" costs less than a silent
  divergence. **A texture pack and named images (`textures`, `assets`) count, and so does the HD pack**, which the
  design had as look-only: they were tested and are not. Played with and without the pack, the repo's
  x64-gate-textures duel replay has 3114 of 4580 frame hashes apart (the hashes cover the framebuffer, which
  alone would not matter). Guest RAM was found apart too, 15 bytes at 0x801E006C at 3 of 94 checkpoints (VBlanks
  5059 to 5179), and read as the game's `StoreImage` read-backs. It is attributed instead to 0x801E005C.., the sound
  driver's copy of a request's words its builder never writes, which held what host code had left on the game
  stack (`SD_COMMAND_CLEAR`, `src/game/sound.h`: the same leak made two Linux plays of one replay differ under
  ASLR). With those words cleared, guest RAM is the same with the pack, without it and with it again at all 94
  checkpoints (a state every 60 VBlanks), while 3114 frame hashes move (`player_replay_test.py`,
  `textures_do_not_reach_guest_ram`; on Linux the state at VBlank 5120 was the same before the clear too), so a
  pack counts by its frames alone (the software GPU draws its colours into VRAM; a `StoreImage` of a drawn area
  would carry them into guest RAM, and this replay has none); whether
  it should then be look-only is open. The repo has no `assets` fixture of its
  own; they go through the same load code (`TexturePack_LoadAssets`), so they count. A replay made with a pack
  is told to a friend who lacks it (`kind` `data` in `F mod-set`; `replay.py` skips only `look`). **For the
  out-of-step check (the next part):** its frame hashes cover the framebuffer and a pack moves them for the
  whole play, so when the play's texture or asset mods are not the recording's it must say so by the difference
  already told at the start and not by a hash, and compare the RAM checkpoints (replay.py's check) rather
  than the `H` lines for a replay with such a difference.
- **Mod identity** (`Mods_ReplayHash`, manager.c): the hash of what is already in memory and nothing read from disk: the
  mod's id and manifest, the lists read from it (fusions, cards), what it put on the disc
  (`Mods_DataHash`: the regions', models' and patches' own content, nothing that depends on the other mods)
  and its options as they are applied. The recording says how long that took on its
  `record: recording to` line (`the mods hashed in X ms`, then `their data copied in Y ms`, below): 0.35 ms with the repo's biggest fixture mod (3D Monsters) on, 0.17 ms with Yamyi Mods and the card pack, about 1 ms with all five shipped mods on at a cold start (Windows, 32-bit; each time the game's thread pays it once).
- **What differs is told, never asked.** `File > Play replay...` reads `replay.json` of the chosen file
  (`ReplayFile_Peek`: only that member) and, when it names a mod that counts and is not installed, or a language
  this game has no text for, adds one sentence to the question and its OK reads "Play anyway" (Cancel stays the
  default): "This replay was made with mods you don't have: yamyi-mods 1.2. It may not play as it was
  recorded." After the restart nothing is asked or refused: once the mods are loaded, each difference is one
  stderr line, `memories-pc: replay: differs: mod X: recorded 1a2b3c4d 1.2, here 5e6f7a8b 1.3` (a mod not
  installed, not working, waiting for a restart, another version, or on and not in the recording; and the build),
  and the play goes on. The start state that does not load names the first of them in its notice.
  `MEMORIES_REPLAY_STRICT=1` (scripts' gate) turns any difference into a refusal with exit status 3 (a crash
  report's `_exit(3)` is the same number; the line `replay: refused:` on stderr tells which). The refusal marks
  itself as the game's own choice (`MonitorShared` `exiting` and `error_shown`), so the crash monitor writes no
  report for it and does not call it `abort()` on Windows.
- **`MEMORIES_MODS_DIR` and a locked modpack still decide which folders are read.** The overlay decides which of
  those mods are on: a mod of the replay that is not in the folder read is "not installed here" like any
  other, and a locked pack's other mods are off for the play. The modpack's own bookkeeping (the player's
  settings it keeps aside, its first launch's writes and marker) goes to the viewer's stored settings and is not
  touched by the replay's values. A variable `MEMORIES_MOD_<ID>` still wins over the replay's choice for that mod,
  with a line on stderr; so do `MEMORIES_MOD_<ID>_<KEY>` and `MEMORIES_MODS=0` (they are the tests' and agents'
  own knobs).
- **A mod's data** (`mod-data/<id>/`, what a code mod's `open_data` reads and writes: Yamyi Mods' name colors come from its
  ini there, and are drawn into the frame). **It is in the replay.** A recording copies it, `ReplayFile_AddModData`
  (replay_file.c), for every **active code mod** (the mod set the file names), as the entries `mod-data/<id>/<name>`,
  and says what became of each mod on one header line, `F mod-data:` (also `mod_data` in `replay.json`). A play puts
  those files where the mod reads them, and nowhere else:
  - **What is copied.** The plain files right in the folder, a mod's whole folder or none of it (a part of a mod's files
    is a state it was never in): at most 16 MB a file (`REPLAY_DATA_FILE_MAX`), 16 MB in all (`REPLAY_DATA_BYTES`), 64
    files a mod and 256 in all. A hidden file (a leading dot) is a file like another and is copied. A folder inside it, a link
    and a name some system would not take (a path, a colon, a Windows device name like `nul.txt`, `COM1` or `COM` with a
    superscript digit, a trailing dot or space) are **left out and counted** (the last number of the word); no
    mod in the repo keeps a subfolder (Yamyi Mods keeps one file), and `open_data` would let one (`a/b.ini`), so a mod
    that does is told on the play's line (`N things in its folder were left out`) and plays without them.
  - **When.** A recording **from boot** keeps what each mod's folder held **as the mod's code started**
    (`ReplayFile_SnapshotModData`, called by `Mods_ReplayDataHook` in `load_library` right before `MemoriesModInit`, when
    `Recorder_Prepare` took the boot marker): in memory, until `record_from_boot` writes it, so a mod that reads its file in
    `init`, or rewrites it there, or writes its defaults when it has none, is recorded as it found it (a mod that
    started with no folder has none in the file: the play's mod writes its defaults again, the same ones). A recording
    **from here** (F8) copies what is in the folder now, unless a file the mod **read** has changed since. The game keeps, for each
    code mod (`Mods_ReplayDataReadAt`, mods.c, `note_data_open`), the files of its folder it opened for reading with the
    modification time and size each had **when the mod last opened it** (at most 64 files; more is a flag). A file it opens for
    writing leaves that list: what a mod wrote is its own, so a mod that saves its config, or writes its default file and reads
    it back (Yamyi Mods does), is not `changed`. At F8 a file the mod read that is gone, or has another time or size than the mod
    saw, marks the mod `changed` and **none of its files are copied**; a file it never read is copied as it is. This is what
    the mod holds in memory, so the copy that a play unpacks is what the recorded game ran with, or nothing. **What stays
    open:** an edit made within the same second that leaves the size as it was (the time is in whole seconds); an edit made
    while the recording runs, after the copy, to a file the mod reads again later; a file the mod opens with `"r+"` or `"a+"`
    (it reads the file, but its record is cleared like a write's, so a later change to it by someone else is not seen), and an
    edit by someone else after the mod's own write of a file it did not read again. A mod that looked for a file, found none and
    kept its defaults in memory is **caught**: the record says "not there" (size -1), and an ini the player adds before F8 marks
    the mod `changed`. None of the open windows is seen at record time; the play has not the file the mod read, and when it then
    parts from the recording, PR C's check ("Out of step", above) says so. File names are compared as the file system does (no
    case on Windows and macOS). The start state's own signature (`Mods_Signature`) does not cover mod-data, so this is the only
    check. On macOS a folder's `.DS_Store` and `._*` files are copied like any hidden file (harmless: the mod never asks for
    them, and they are in the file's size and count).
  - **`F mod-data: <id>=<status> ...`**, per mod that has a result (a mod with no folder has none, and the line is
    left out when none has): `copied/<files>/<bytes>/<hash>/<left out>` (the hash is of the names and bytes, which the
    play compares with what it unpacked), `big/<files>/<bytes>` (over a cap: nothing copied), `optout`, `changed`,
    `failed` (the copy did not work, or a file was not the size it was listed with when read at boot). A mod count past
    the game's 256 cannot be (MODS_MAX), so no mod is left out of the line for want of room. Optional, like the other mod lines: no format bump. The last release (v0.3.1-preview.2 and v0.3.0) has no
    player replays at all (`replay_file.c` came later): its `recorder.c` takes a plain recording and reads only the
    `I`, `C` and `E` lines (an `F` line is skipped), and its `replay.py` extracts the whole zip into a temp folder and
    looks at `replay.json`'s `format` and `kind`, so the new entries and fields are ignored.
  - **Opt-out.** A manifest key **`"replay_data": false`** keeps the mod's data out of every replay made with it
    (`optout`; nothing is read): for a mod whose folder is the player's own content. It is metadata: in the key list, in
    `check_keys`' booleans, in `Mods_LookOnly`'s allowed keys (it never changes look-only versus counted) and the
    editor's list. The default is to copy.
  - **Playing** (`Recorder_Prepare`, `unpack_mod_data`): while a replay plays `mod-data/` is under the replay's own folder
    (`replays/.playing/mod-data/<id>/`, `Paths_SetModDataDir`, paths.h), empty at the start, and each mod's files are
    unpacked **as its code is about to start** (`Mods_ReplayDataHook` again, so only a mod that is installed and on gets
    any, and the folder is the one the play really uses, a `fresh-<time>` fallback included): `ReplayFile_UnpackModData`
    takes only the entries named exactly `mod-data/<id>/<plain name>` of an id the file's `F mod-data:` marks `copied` and
    its mod set names. The hardened reader (`import.c`) has refused every name that leaves its folder (`..`, absolute, a
    drive, a backslash), a link, a size that lies and a bad CRC; the rest is filtered again (a subfolder, a hidden file, a
    device name, a name that another spells in other letters), more than 64 files for a mod, a file over 16 MB or
    more than the replay's 16 MB and 256 files in all refuse all of that mod's files and leave none (a limit of 0 is
    never passed to the reader, which takes it for none), and the target folder must not be there. The viewer's own
    `mod-data/` is never read or written by a play, and the copy is only read from the file: nothing is written back to
    the replay or to the player's folder, also when the play stops and the game goes on (the redirect stays until
    the restart).
  - **What the play says.** One `replay: differs: mod-data: <id> (<why>), ...` line at the start for the mods that are
    on here and whose data is not as recorded (`too big to be in the replay`, `the mod keeps it out of replays`, `it was
    changed after the mod read it`, `it could not be copied`, `N things in its folder were left out`, or `its files are not
    the recorded ones` when what was unpacked has another hash), counted by `MEMORIES_REPLAY_STRICT` like any difference
    (**a `copied` mod with `left out` above 0 counts too**: a file the play has not is a difference, and a strict gate means it);
    an unpacked mod says `the data of <id> is the replay's: N files`. If the play then parts, **the out-of-step notice adds
    the reason** ("... and the data of its mods is not all in the replay (<id> (the mod keeps it out of replays))").
    The play of a mod whose data was left out has an empty folder, its defaults, as before.
  - **Cost.** The copy is on the game's thread at the start of a recording from here (F8), like the progress copy, and
    its time is on the `record: recording to` line (`their data copied in X ms`). Measured with the 32-bit Windows game, nothing else running: Yamyi Mods' real ini (18 KB) 3 ms; a folder at the
    cap, one 16 MiB file 17-19 ms and sixteen files of 1 MiB 29-38 ms (a file costs a few ms of its own: the system
    creates and closes it). That is under the 50 ms where it would be felt, so **the copy stays on the game's thread
    and the cap is unchanged**; it was 36-39 and 50-62 ms while the hash went byte by byte (`fnv` now takes a word at
    a time). A recording from boot reads each folder as its mod starts, while the game restarts: it adds the same
    to the start, which nobody waits at.
  - `replay.py`: `play` puts a replay's `mod-data/` in the play's user folder (`out/user/mod-data`) and warns about a
    mod whose data was left out, as the game's play tells it; `--update` keeps the entries and the `F mod-data:` line
    (a plain play copies nothing, so the line is not in what it writes).
- **The Mods window cannot change mods during a play** (`Mods_ReplayHeld`): Apply says "Mods cannot change while a
  replay plays: File > Stop replay first", `Mods_SetEnabled`, `Mods_Apply`, `Mods_OptionSet` and the profile save
  refuse, as the window shows it; so do Import, Remove, the modpack export and the HD pack's Download. After the
  play has stopped with the game going on, the same refusals say "restart the game first (File > Stop replay)"
  (`Mods_ReplayOver`, `Mods_ReplayLockMessage`), which is true for as long as they hold.
- **When a play stops and the game goes on in the same process** (a host action, its end, a start state that
  does not load) the replay's mods **stay on until the game restarts**: the fixed settings go back to the viewer's
  live (`release_settings`), but unloading mods mid-run is not safe (a code mod's hooks and data, the card tables, the
  texture packs), and a settings reload would run `Mods_Load` again and say the same. The notice
  ("Replay finished", "Replay stopped") adds "The mods it turned on or off stay that way until then" (after "Anything saved now ... lost when the game restarts")
  when the replay changed any of the viewer's choices. `File > Stop replay` restarts from the viewer's
  `settings.txt`, which was never changed (`tests/pc/player_replay_test.py` forces saves during and after a play
  and compares the bytes). **Saves after such a stop are the replay's, not the player's**: the game in memory is
  the replay's, so the progress redirect (saves, memory cards, decks) and the mod-data one stay until the game
  restarts, nothing reaches the player's own files, and what is saved is lost then. The stop's log line names both
  folders and the notice says "Anything saved now goes to the replay's own copy and is lost when the game
  restarts" (`after_stop`); the Mods window's export of a modpack, Import and Remove are refused as Apply is
  (they would write the replay's order and options, or lose a change into the replay's copy).
- **mod-data is empty at every start, and then the replay's.** `ReplayFile_Open` removes the whole of `replays/.playing/` first
  (what an earlier play unpacked there goes with it), and `fresh_mod_data` removes `.playing/mod-data` again before the
  redirect is set (a folder that cannot be emptied is left and another is used, said on stderr); only then are a mod's
  files unpacked into it, as it starts. #544's sweep of leftovers takes only `.partial` files and `.parts` folders of
  `replays/` (a recording's working folder, which holds `mod-data/` too, until it is packed and removed) and never
  `.playing`. A play whose `.playing` folder cannot be removed does not start (a notice says why): what is left in it
  would be the new play's.
- **What a file says is checked against what is installed.** A file is someone's. Its option values are played
  as the recording had them: the game that was recorded ran with them (`Mods_Setting` does not check a stored
  value, and a hand-edited `settings.txt` can hold anything a code mod must cope with), so a value the manifest
  does not allow (not checked for an int that declares no range) is said on stderr
  (`replay_check_options`) and not changed. A knob a mod keeps that it does not declare is kept as the file has
  it: it is part of what a start state checks and the mod reads it by `host->setting`. All of it is bounded (at
  most 8192 named values and 1024 hidden prefixes in all, 4096 options of at most 255 characters, 256 mods, a
  header line of 1 MiB), and what the bounds leave out is counted in a `differs:` line (so `MEMORIES_REPLAY_STRICT`
  refuses it). A mod id is letters, digits, `-` and `_`, or the entry is left out; a repeated id is taken
  once; a version has its control characters shown as `?`. A mod that was removed or does not load is not installed
  (the question before the restart and the differences), and a mod that does not load is no difference on a play
  from boot when the file calls it look-only.
- **Load order is the file's.** `mod.<id>.order` is replayed, and mods of one rank load in the order of the
  recorded `F mod-set` (`Mods_ReplayPosition`, a tie-break in `Mods_Order`), not the folders' (which another machine
  or `MEMORIES_MODS_DIR` does not share); mods loaded in another order here (a `requires` or `after` of an installed
  copy) are a `differs:` line.
- **The code's fingerprint is of one target.** An object is built for each target (i386, x86_64-windows, aarch64...)
  and its fingerprint differs between them, so the `F mod-set` token of a code mod ends with `/<target>:<fingerprint>`
  and the hash before it leaves the code out; the play compares the fingerprint only when its target is the
  recording's. A replay recorded on another target is then compared by manifest, data and options, not by code.

**Out of step: the play says so, once, and goes on.** A play of a player's `.yfmreplay` compares the hash of VRAM
at each safe point with the recording's `H` line of that point (`Recorder_Point`, recorder.c). The expected hash comes
from a second read cursor on the unpacked `recording.txt`, one `H` line at a time (a long recording has millions of
them: none is kept, the cursor keeps a whole line whatever its length, as `F` lines are long). The rules are
`replay.py`'s: only the points the file has an `H` line for (a thinned file or `--update`'s output has fewer: the points
between are not looked at), the frame at the recording's last VBlank by its frame alone (a game closed while it waits
for a VBlank presents it one VBlank later; compared before the end test, so the last frame counts), and nothing is
compared after the first difference. An `H` line the play went past without reaching it is a difference too, as in
`replay.py` ("took another path"). A plain play (`MEMORIES_PLAY` of a `recording.txt`, what the agents and `replay.py` do)
is not checked: `replay.py` checks it offline, and its RAM checkpoints too.

On the first difference the player gets three things, and the play goes on (no pause, no stop: it may be one harmless
frame, a pause needs a dismissal, a stop throws the rest away):

- **One notice** in the recorder's queue ("Replay out of step": "From frame 1234 the game no longer matches the
  recording, made with another version of the game. It keeps playing, but may not show what was recorded."), with the
  reason when one is known: another build (`replay_build`), and the first mod difference the start told
  (`Mods_ReplayDifferences`).
- **A red `!` and the frame**, in the game's own font (`FONT_ART_RED`, `Hud_Draw`), at the picture's top right, for the rest
  of the play. Host-drawn, never in VRAM, so it cannot reach the hash. It is part of `Hud_OtherSignature`, so it
  repaints with the HUD off, and sits under the statistics' panel (level 1: the panel is also at the window's top
  right) and above the row of Free Duel progress ("12/157", a different row).
- **The log**, once: `memories-pc: replay: out of step at VBlank V frame F: recorded <h>, got <h>` (a recorded point the
  play never reached has no hash to give: `got nothing: the play has no such frame`), and at the end
  `replay: N frames checked: all as recorded` or `...: first difference at frame F`. A play that never began (its start
  state did not load) says `the frame hashes were not compared: no frame of the replay was played` instead. The control channel's `info` ends with
  `replay none|playing|parted <frame>` (notes/agent-control.md).

**The file's own lines.** The cursor goes one way, so the `H` lines must come in order, each point after the one before.
A line that is not (out of order, or the same point twice: a file edited by hand or made by another tool) stops the check
with one log line (`the recording's H lines are not in order`), no notice and an end line that says it stopped: such a
file cannot be said to have been parted from. `replay.py` keeps a table and does not care. A line that starts with `H` and is
no hash is skipped and told once. `MEMORIES_REPLAY_CHECK_EVERY` that is not a number (`abc`, `-1`) is told and means every
frame. The cursor is closed when the play ends and at a restart (`Recorder_BeforeRestart`): Windows refuses to remove
`replays/.playing` while it is open.

**What is compared when the mods differ.** The hash covers all of VRAM, so a texture pack or named images (`textures`,
`assets` in a manifest: they count as mods, above) that the play has and the recording had not, or the other way round,
move it for the whole play, and the difference was told at the start. Then no hash is compared and the log says why
(`the frame hashes are not compared: this game's texture packs or images are not the recording's (<ids>)`).
`replay.py` compares RAM checkpoints instead for such a play, but a `.yfmreplay` never has any (its recording's states are
not packed), so such a play is not checked at all. To know it for a mod the play does not have, a recording lists the
mods that paint over the pictures in `F mod-pictures:` (only when there is one); a file without the line (made before it) is
checked as any other, and a missing mod it does not say about is not known to be one. Any other difference (a missing
code or card mod, another build) is compared: the first `H` that differs is the notice, with that reason.

**What it costs.** `Memories_VramHash`, which settles all of VRAM, once for a point that is recorded and checked both:
what the recording paid at every frame. The end of the play logs the average (`the check cost 0.742 ms a frame on average`).
Measured on the Windows i686 build, headless (`MEMORIES_INTERNAL_SCALE`), over 7999 frames of the opening and the first
shop: 0.742 ms at 1x, 0.753 ms at 2x and 0.757 ms at 4x, and 0.762 ms at 4x with the deferred raster on as the OpenGL
picture has it (`MEMORIES_DEFERRED_RASTER=1`); over 1501 frames of a duel at 4x with it on, 0.757 ms. Not above
1 ms, so the default is every frame. `MEMORIES_REPLAY_CHECK_EVERY=N` compares only the recorded frames that are a
multiple of N (by the frame number of the `H` line, so it does not depend on where the play began; the others are not
hashed), and the end says how many were skipped; a difference found stays found: a hash that differs for one frame
only is missed unless it is a sampled one, one that stays is found at the next sampled frame. `0` turns the check off.

**A replay never writes the player's saves.** It is unpacked into the user
folder's `replays/.playing/`, and for as long as the game runs its
`progress/` copy is the player's progress (`Paths_SetProgressDir`, paths.h):
a replay that saves at the shop saves there. `MEMORIES_MEMCARD1/2` are not
used then. `tests/pc/player_replay_test.py` checks it: the player's
progress hashes the same before and after a replay that saves. Nor the
player's mods' files: the mods' `mod-data/` is redirected the same way (above),
and a mod's own settings are the replay's copy.

## A replay from someone else

- The file is read with the Mods window's hardened zip reader
  (`src/pc/mods/import.c`): no name that leaves its folder, no link,
  sizes and CRCs checked, and only the progress names above are unpacked, and a mod's `mod-data/<id>/<plain name>`
  (only for a mod the file's mod set names and its `F mod-data:` marks `copied`, as that mod starts, within the caps).
- **The start state is loaded as a save state is** (File > Load state), with
  the same checks (`state.c`: the build it was made by, its chunks), and a
  save state restores the whole game as it was, its stack included: as with
  a save state from someone else, open replays from people you trust. A
  start state that does not load (another version of the game, a damaged
  file) is not played onto a game booting from scratch: the replay stops
  with a notice.
- A replay with a control command in it (a `C` line: a `poke` into memory or
  a `jump` to a screen, which only the agents' recordings have) is refused
  and not played.

## The format

A `.yfmreplay` is the zip `tools/pc/replay.py` reads (format 1, kind
`recorded`, `replay_file.h`): `replay.json` (the header, `"player": true`,
`"progress": "progress"`), `recording.txt` (`recorder.h`'s lines, from
`start state start.state`, or `start boot`), `start.state` (not in a
recording from boot, whose `replay.json` says `"start": {"kind": "boot"}`) and
`progress/` (the save slots and the memory card images, in both kinds) and, when a code mod has data of its own,
`mod-data/<id>/<name>` (see "A mod's data"). The
game reads these things of the recording's own header, and never `replay.json`
(the two may disagree): the `yfm-recording` format number, `build`, `start`,
`F clock:`, `F settings:` and, for the mods, `F mods:`, `F mod-set:` and
`F mod-settings:`. Nothing was added to the format version: the mods' lines are
optional `F` lines and the matching optional `replay.json` fields (`header.mod_set`,
`mod_settings`, `data_signatures`, `mod_signature`), and a reader that does not know
them (an older build, `replay.py` before them) skips them:

| Line | What |
|---|---|
| `F mods: <id> ...` | as before: the ids the player had **on** (the choice, not what loaded) |
| `F mod-set: <id>=<hash>/<kind>/<version>[/<target>:<code>] ...` | every **active** mod in the order it was put in place (or `none`). `kind` is `code`, `data` or `look` (look-only); the version is `%XX`-escaped; a code mod has its object's target and fingerprint last |
| `F data-signatures: cards=<hex> packs=<hex> disc=<hex>` | what the mods changed in common (`Mods_CardSignature`, `Mods_PackSignature`, `Mods_DiscSignature`) |
| `F mod-settings: mod.<id>.order=<n> mod.<id>.<key>=<v> ...` | the active mods' load order and options as applied (declared options, and the knobs a mod keeps that it does not declare) |
| `F mod-signature: <hex>` | `Mods_Signature`, what a start state's check compares |
| `F mod-data: <id>=<status>[/...] ...` | what the recording carries of each active code mod's own folder (`mod-data/<id>/`): `copied/<files>/<bytes>/<hash>/<left out>`, `big/<files>/<bytes>`, `optout`, `changed` or `failed` (see "A mod's data" above); only when some mod has one |
| `F mod-pictures: <id> ...` | the active mods that paint over the game's pictures (`textures` or `assets` in the manifest), only when there is one: what lets a play that lacks such a mod know why its frame hashes are not the recording's (out of step, above) |
| `A <VBlank> <frame> deck-slots`, `P <VBlank> <frame> <key>=<value>` | host actions, see "Host actions in the file" |

A file without them (everything before this part) plays with its `F mods:` ids on
and the others off, no hashes, versions or options compared, and no mod data. The
recorder writes them itself, with no length limit, at the start of every
recording (`write_mod_facts`). `replay.py play
file.yfmreplay --check` plays one headless and compares its frames; it puts
the progress in the play's user folder.

## What is not in a replay (yet)

These end a recording before they happen, with a notice (the replay is kept
up to there), and stop a replay that is playing: **Load state** (F7, the
menu, the channel's `load`), **a one-shot cheat** (Give cards, Unlock duelists,
Set StarChips), **Reload settings**, **Debug > Jump to** and Restart game,
**turning a mod on or off** or changing a mod's option, and a control client's
`poke` or `jump`. Save state (F5) is fine. **The deck slots** (F6, Game > Deck
slots) and **a change to a game or picture setting**, the cheat settings
included, are in the file instead ("Host actions", below).

**Settings.** Every setting is in the recording's `F settings:` line, whole
(`Settings_Line`). A play applies the ones that change what the game computes
or reads, or what is in its RAM or VRAM, and leaves the host's to the viewer
(`Settings_InReplay`, settings.c):

| Class | Settings | A play uses |
|---|---|---|
| **G**, the game | `card_drops`, `deck_slots`, `cheat_life_points`, `cheat_show_hand`, `cheat_free_spending`, `card_browse`, `jp_buttons`, `language`, `library_all_cards`, `library_fold_variants`, `build_deck_fold_variants`, `card_passwords`, `opponent_name`, `skip_intro`, `campaign_duel_music` | the replay's |
| **P**, the picture | `aspect`, `duel_hud_edges`, `hd_text` (the guest's own objects move with the aspect, and HD text marks guest primitives) | the replay's |
| **H**, the host | the window, the sound and its volumes, `audio_interpolation`, `speed`, `fps`, the GL picture's (`internal_scale`, `pgxp`, `xbr`, `msaa`, `filter`, `crt`, colour), `original_look` (what it does to `hd_text` is in the file: notes/pc-build.md, Settings), the HUD's helpers, the updates | the viewer's |

`audio_interpolation` was listed as H on the notes' word alone. It changes the
samples the mixer writes, and the game's sound driver reads the SPU's
registers, not its output: `player_replay_test.py`
(`audio_interpolation_is_the_viewers`) records the opening of the campaign
(its music and voices) at 0 and plays it at 1, and every frame hash and the
RAM at every checkpoint are the same, so it stays H.

A change to any G or P setting while recording is a `P` line ("Host actions", below);
it used to end the recording, and before that to be lost, so that the play parted at that point.
`MEMORIES_REPLAY_SET_AT=<VBlank>:<key>=<value>[,...]` is the tests' knob: it
sets up to four at the first safe point from each VBlank of the recording
(a headless run has no menu to click), through `Settings_Set` as the menu does.
`MEMORIES_REPLAY_HOLD_AT=<frame>:<key>=<value>|record-stop[,...]` asks from `Recorder_Frame`, the frame hook ahead of the
wait for the VBlank where the menu is served (`libetc.c`), so a value really waits for the VBlanks and for the point:
the tests use it for two changes before a point, a change and its revert, and a value held when the recording stops.

## Host actions in the file: A and P lines

Two host actions are not a pad press and are in the recording as lines of their own, like the `C` lines
(`recorder.h`):

| Line | What |
|---|---|
| `A <VBlank> <frame> deck-slots` | F6, Game > Deck slots (or `MEMORIES_DECKS_AT`, the tests' F6): the list is asked for |
| `P <VBlank> <frame> <key>=<value>` | a G or P setting (`Settings_InReplay`, not the language) changed: it is the value from this point on |

**Why a point and not the click.** The menu is served inside the game's own waits (`Platform_PumpEvents`, from
`Platform_WaitVBlank`), so a click can land before or after the VBlank handler of the same wait, and a setting the
handler reads (`jp_buttons`, in `run_vblank`) would change at a VBlank the play cannot name. So a recording holds the
change until `Recorder_Point`, the end of `VSync(0)`, after the VBlanks and the frame's hash (the hash is of what the
game had before it), writes the line and makes the value there; a play makes it at the same point, from the file.
Every way a game setting is changed ends in `Settings_Set` (menu.c: the rows of the Game, Video and View menus and
the sliders, the cheats'; `MEMORIES_REPLAY_SET_AT`), and `Settings_Set` asks the recorder first
(`Settings_Hold`, settings.h: after the clamp, and with the player's choice already in what `Settings_Save`
writes, before the value or the observers change). A setting asked for twice before the point is one line, the last value;
one changed and changed back is none; the aspect's window is moved at the point (`Platform_ApplyDisplaySettings`). When
a recording ends, what it still holds is made at once, with no line. More than 32 settings at one point are applied
at once, which ends the recording as before (the observer in `recorder.c`, which also stops a play when the viewer
changes a setting the file never named). The language takes effect at the next launch and is not held or recorded;
Reload settings still ends a recording (it replaces every value from the file).

F6 is the same: `Recorder_DeckSlots` is the one entry for the host action, the menu row and `MEMORIES_DECKS_AT`. It
opens the list at once when nothing runs, at the next point (with its `A` line) while recording, and **not at all while a
replay plays**: the viewer's F6 is live input, the file's `A` lines open it, and the log says once that the viewer's
was dropped. The list opened by the game itself (the shop, Build Deck) is no host action and has no line.

In a play, a `P` line goes through `Settings_Override` (never stored, never `settings.txt`); the setting began at the
file's `F settings:` value, the PR A rule, and changes at the point. A play that is recorded at the same time
(`MEMORIES_RECORD`, `replay.py`) writes the `A` and `P` lines again, as it does the `C` lines, so `replay.py
--update` and `--check` keep them (`parse` lists them and never compares them). Only an `A deck-slots` and a `P` line for a
G or P setting other than the language are read, anything else in a stranger's file is dropped. An older build skips both
lines without a word and plays on without them, so it can part (it has no check either): the format is not bumped.

The deck slot list the **game** opens itself is not one of these: the card
shop's DECK SLOTS, Build Deck and the duel's chest open it with no host
action, so it plays from the file like everything else. While a recording or a
play runs the screen reads the pads the recorder gave the game at the last
VBlank (`Recorder_DeckScreenPad`: the same bits the `I` lines hold, a control
client's pad and the Japanese buttons layout included), and ignores the
mouse's hover and clicks; it never reads the keys, the controllers or the
mouse of whoever is watching. Esc and Android's Back, which close the list
outside one, do nothing to it then (they are no pad bits): Circle leaves it.
Outside a recording or a play it reads the
controller as before. `player_replay_test.py` records an answer to the list
in Build Deck and plays it back untouched and with the viewer pressing.

A **mod turned on or off** or **a mod's option changed** in the Mods window ends a
recording, as before (`Recorder_HostAction("Turning a mod on or off")`), and **cannot be done during a
play**: Apply is refused (above), where it used to end the play.

A play that parts from its recording is told ("Out of step", above). A replay made by
another build is played, not refused (`replay: differs: build:` on stderr; from a start
state the state's own check relocates it or refuses it by name). A mod's own stored data
(`mod-data/`) is in the replay (above): a code mod that draws something from a file there (Yamyi Mods'
name colors, from its ini) plays from the recorder's copy, unless the data was left out (`big`, the
mod's `replay_data: false`, `changed`), which the play says and the notice gives as a reason if it parts.

## Android

Replays record and play on Android as on the desktop, with the stepped
mixer (the AAudio stream pulls through `Platform_ThreadMix` and the queue,
1024 frames at a time, which widens the pacer's band to that).

- **Menu rows**, as on the desktop: Game > Record replay (Stop recording while one records) and Record replay from
  boot... (the same question), File > Play replay... and Stop replay. The Simple touch style's STATES button opens the
  File menu and MENU the Game menu, so a touch-only player reaches them with no new button. F8 (Record replay) works
  from a keyboard, or a controller button bound to it in Controls. The control channel's `record`, `record_boot` and
  `MEMORIES_PLAY` (from `environment.txt`) work. The recorder's notices ("Replay saved", "Replay out of step", "Replay
  recovered", a refusal such as "Recording not started" after a mod went off in place) are shown: the menu takes them
  where it is drawn, and a notice waiting makes the window repaint it (`Recorder_NoticeWaiting`), which on a phone
  nobody touches nothing else did. A notice that is up does not take the title's pad from a replay that records or
  plays (`Recorder_PadsInReplay`, title_menu.c): the file does not hold whether one was up, and a play from boot with
  "Replay recovered" up parted at the title (frame 803 on the A22). That held on the desktop too.
- **The app's folder is out of reach** of the system's picker and of every file manager since Android 11, so the game
  lists, sends on and takes in replays itself (`src/pc/debug/replay_list.c`, Android only, and its test
  `pc_replay_list`):
  - **File > My replays** lists the eight newest `.yfmreplay` of `replays/` and `replays/received/`, each row the
    file's date and "from boot" or "from here" (whether the zip holds a `start.state`), "received" beside a copy taken
    in. Never a file a pack is writing or about to replace (a `.parts` folder or a `.partial` beside it, or a pack of
    it under way) nor a copy not finished (written as `<name>.yfmreplay.partial`). The list is made as the File menu
    opens. A row asks: **Play**, **Share**, **Save to Downloads** (Android 10 and later), **Cancel**.
  - **"Replay saved"** names the file (the path did not fit a phone's notice) and has the same **Share** and **Save
    to Downloads**, then OK.
  - **Share** is the crash report's (android_report.c, generalized to a path, a type and a subject): `ACTION_SEND` of
    `content://org.yfmredecomp.game.reports/replays/<name>` (or `.../replays/received/<name>`), `application/zip`,
    read permission granted to the app the player picks. `ReportProvider` serves the file where it is (no copy): its
    second root is the external files folder's `replays/`, names ending in `.yfmreplay` only, with the report's name
    checks (no slash, no `..`, no leading dot); any other path is refused.
  - **Save to Downloads** copies the file into Downloads through MediaStore, 256 KB at a time, as
    `application/octet-stream` so that Downloads keeps the `.yfmreplay` name (under `application/zip` MediaStore would
    add `.zip`); below Android 10 the button is not offered, since the app asks for no storage permission.
  - **File > Play replay...** opens the system's document picker (`ACTION_OPEN_DOCUMENT`, any type, as for a mod's
    zip). The document is copied into `replays/received/<its name>.yfmreplay` (a new name when taken; the name cut to
    plain letters) on a thread of its own, with the mod import's copy (`fetch_document` in android.c, which
    `Platform_FetchModZip` uses too) and a notice with its progress and Stop: the right to read a picked document does
    not outlast the app, and a cloud drive may hand over a stream that cannot seek. A document over **64 MB**, or one
    that is not a zip, is refused during the copy.
  - Then one funnel for every way in (the picker, My replays' Play, Open with, the Mods import's hand-over),
    **before** the restart: a file `ReplayFile_Peek` cannot read is "not a replay of this game", and a from-here
    file whose start cannot load here is refused (`ReplayList_StartRefusal`, which unpacks its `start.state` and reads
    its chunks): another system's state ("This replay starts from a moment saved on Windows (32-bit), and plays only
    there. Replays recorded from boot play on every system."), and a translated state whose last region's identity is
    not this build's `MEMORIES_STATE_REGIONS_FORMAT` (#563 raised it to 3, #573 to 4 and #590 to 5, so a from-here file recorded before
    one of them no longer loads on Android or macOS): "This replay was recorded by an older version of the game: it starts from a
    moment saved during play, and such a start does not load in this version. Replays recorded from boot are not
    affected." A refused copy taken in is removed. Then the desktop's question (the missing mods' sentence included),
    and the restart through `replays/next.txt`.
  - **`replays/received/` keeps its newest eight** at each start (`ReplayList_SweepReceived`, after the salvage),
    never the file this start plays nor the one `next.txt` named, and drops a copy cut short (`.partial`).
  - **Open with**: a document whose name ends in `.yfmreplay` (OpenWith.java asks the provider for
    `OpenableColumns.DISPLAY_NAME`) writes `open-replay.txt`, which the game takes as it takes `open-with.txt` (renamed,
    read, only a `content://` URI): copied into `received/`, then the funnel above. The manifest is unchanged: its zip
    types let a `.yfmreplay` arrive only while it keeps a zip type, as the game's own Share gives it
    (`application/zip`). A file saved to Downloads (`application/octet-stream`, so MediaStore keeps the name) or
    retyped by the app that carried it is not offered the game by Open with: File > Play replay... still takes it. A replay whose
    provider gives no name reaches the Mods import, which hands a .zip holding `replay.json` and `recording.txt` at
    its top over to the replay path (`ImportJob_Replay`, `ModsWindow_SetReplayHandOver`) instead of refusing it as one
    with no mod (notes/mods-window.md, "Open with").
- **Jumps.** As on the desktop: a checkpoint every 600 VBlanks by default (64 MiB
  of budget), File > Replay, the remote and the strip, and the control channel's `seek`.
  The touch controls are the remote there, as the pad is. Tried on the A22 (2026-12-12), a duel from here and a play from boot: ahead, back to a
  checkpoint, to the end and back, and before the first checkpoint (the restart, through
  `Restart.java`) all land on the recording's frames, the rest of the play in step. A jump
  that loads takes 7 to 10 seconds there: 2.7 for the load's checks, 1.2 to apply it, the
  rest is running on. With 3D Monsters and Hand Camera on, a load parts the play at its next
  frame and the notice says so, at the same frames as on Windows ("A part at or below the
  mark").
- **A restart** (a recording from boot, a language, Apply & restart) ends a
  recording first and waits for its pack (`Recorder_BeforeRestart`), as on
  the desktop. The new process reads `environment.txt` again, so a control
  client listens on the same port after it, and an `adb forward` stays: a
  client follows it by connecting again
  (`Game.follow_restart(reconnect_only=True)` in `tools/pc/yfm_control.py`).
- **The background.** Home stops the game's clock; a recording goes on when
  the app comes back. A kill meanwhile is recovered at the next start
  (above).
- **Memory.** On arm64 a block a `src/pc` unit allocates is in every save
  state and is rolled back by a load (notes/macos-arm64.md), so the
  recorder's script and header, the pack thread's buffers and the zip
  writer's (`recorder.c`, `replay_file.c`, `import.c`) are allocated on the
  host heap (`HOST_HEAP_UNITS`, tools/pc/build_arm64.py): a play from here
  loads a start state from another session, whose tokens could meet them.
  So are the blocks of the session that only statics point at (#573): the
  window's menu layer and picture (`sdl.c`), the menus' and overlays'
  glyphs (`menu.c`, `overlay_text.c`), the settings with the replay's hold
  on them (`settings.c`) and the crash report's text (`android_report.c`);
  each mod's started settings are in a static pool (`mods.c`). Before, the
  play's hold on the settings
  came first on the guest heap, every later token moved, and the start
  state's load freed 117 live blocks (4.9 MB): the menu layer went on being
  drawn into and read by GL (a crash in `libGLES_mali.so` in 6 of 20 plays
  on the A22), and the replay's own mod settings were read from freed
  memory (a play whose viewer had other values parted from the recording).
  Now such a play's load frees nothing (no `heap:` line): on the A22, 21 of
  21 plays from here at the title as recorded with no crash, and the
  hand-camera replay recorded at turn_speed 100 plays as recorded for a
  viewer at 20. A from-here replay recorded mid-duel with 3d-monsters on
  still went out of step then, for two other reasons, both fixed since: the
  mod was refused its arena (the code mods row above), and the translated
  arm64 backend's load did not reset the mods nor send `LOAD/AFTER`, as
  the fixed backend's does (state.c), so the recording, which loads its
  own start state, went on with the mod's models and animation while the
  play began them again (frame 0). On the A22 such a replay, a monster
  in 3D on the field, now plays as recorded 3 times out of 3 (1487
  frames), and the empty field (1501) and the title (577) twice each.

## Jumping in a replay

Part 3 of #523 lets a player jump to another moment of a replay they are playing. The way is **checkpoints**: while a player's
replay plays, the game keeps its own whole state in memory every few seconds of game time, and a jump loads the nearest one
before the target and runs on to it. The checkpoints, the jump on the control channel (`seek F`), the play's files a jump puts
back (progress and mod-data), the restart for a jump before the first checkpoint of a play from boot, the jump's verification
and the player's remote (S3: the pad, File > Replay; below, "The remote") are in.

**What is taken, and when** (`src/pc/debug/replay_seek.c`, called from `Recorder_Point`):

- A checkpoint is `Memories_StateSaveToMemory` (state.h): the state a save would write, into memory, with no file, no "state saved"
  line and no ask of a tower mod, since nothing the viewer does can reach it (no hotkey loads one). It is cut into 4 KiB pages per
  chunk and a page equal to the one of the checkpoint before is kept once (state_pages.h): after ten seconds 97 to 99 % of the pages
  of a map or a duel are unchanged.
- Only while a **player's** replay plays (`player_play && playing`): not while recording, not in a plain `recording.txt` play (agents'
  `MEMORIES_PLAY` of a recording.txt), not after the play ended or was stopped by a host action. It is the last thing a point does,
  after the hash check, the `A` and `P` lines and the end test, so a state that resumes in its VSync's caller never runs a
  point's lines twice.
- Every `MEMORIES_REPLAY_CHECKPOINT_EVERY` VBlanks: by default **600** (10 s of game time) on the Windows game (i686 and x64),
  the Linux game and Android; **0, off**, on macOS arm64 (untested: a load under the arm64 heap rule has never
  run there). 0 turns them off anywhere, and with them the seek. The first is taken at the
  first point that can take one. A point that cannot (below) does not count: the next one is due again.
- A play **from here** has its start state (`start.state`, unpacked in `.playing/`) as its first checkpoint, read into the store
  at the play's first point (counted in the budget, never thinned, its pages shared with the next one's) with what the
  recorder is before that point: the next is due `every` VBlanks after it.
- After a seek that went back, none is taken until the play has passed the newest kept one by an interval: the list stays in
  the order of its VBlanks (the thinning and the seek's choice count on it), and the ground in between has its checkpoints
  already (a play that resumes from one reaches the same states again).
- **Not** taken:
  - while the STR movie streams (`LibDs_MovieStreaming`, libds's `st_active`): a state saved during the opening movie did not resume
    pixel for pixel (agent-control.md);
  - while the deck slot list is up (`DeckMenu_HoldsPads`): a host screen whose state is only partly in a state; nor while an `A`
    line has asked for it and it has not opened yet (`DeckMenu_Pending`): a state does not keep the request, so the list of a
    play put back there would never open;
  - while a script's long work is under way (`yfm.work`, `Mods_WorksUnderWay`): no state has it. One that does not end holds a due
    checkpoint back for three intervals and no longer. After the load of a jump (`Recorder_JumpLoads`; not the start state's, where both
    sides begin alike, nor of one that was held back so long that it was made with a work under way, `ReplayCheckpointInfo.works`) the works that the scripts' `reset()` began are run to their end before the first frame (`Mods_StateLoaded`,
    20,000,000 instructions at most), so an answer that was there at the checkpoint is there again (`replay_seek_test.py`,
    `a_scripts_answer_after_a_jump`);
  - after the save has failed three times in a row (a build with no state, such as macOS arm64 without the translated
    backend, or memory that does not come back): each one is left out with a line, then one more line, and no more are
    tried that play;
  - when this VSync was called from native code (`Memories_StateSaveToMemory` is -2);
  - in a play from boot, until the game's mode byte (`D_8009B26C`) is not 0, which it is not until the logos and the movie are over
    (about frame 600). A play from a start state has no logos to wait out.
- A play that has **parted** from its recording keeps taking them: a checkpoint is this play's state, matching the file or not.

**What a checkpoint holds** besides the pages of the state. What a seek will put back, captured then, so that nothing is read from
a later moment:

- the point: its VBlank (counted from the play's start), its frame (the recording's own numbering) and the presented-frame count of
  the process (a state does not carry it), and the mode byte;
- the I lines' cursor (`script_at`) and the bits the last VBlank was given (`played`, `played_fixed`);
- the A and P lines' cursor (`action_at`) and the settings the replay lays over the viewer's (`Settings_Overridden` ones, with their
  value: about fifteen);
- the out-of-step check: the second read cursor on recording.txt (its `ftell`, the lines read), the next `H` line it expects, the last
  line it passed and whether they were in order, the lines it told about, the count of frames checked and skipped, and whether it was
  on and whether the play had parted, and where;
- the tests' knobs: which `MEMORIES_REPLAY_SET_AT`, `HOLD_AT` and `SAVE_AT` entries had fired;
- the safe point the recorder last passed.

- the play's own files: a listing of its progress and mod-data folders (below, "The play's files");
- what libmcrd keeps of the memory cards outside a state: which card's "new card" the game has acknowledged.

**The budget.** `MEMORIES_REPLAY_CHECKPOINT_MB` counts the unique bytes of the pages (`StatePages_UniqueBytes`), not the images, and
the bytes of the play's files the listings keep, each file once (`ReplayFolders_Bytes`): 128 MiB
where a pointer is 32 bits (the same address space holds the picture's buffers), 256 MiB on a 64-bit desktop, 64 MiB on Android.
When a checkpoint goes over it, the older half is thinned, every second checkpoint of it, oldest first, until it holds, as one pass
at a time (each pass is the older half of what is left). The first checkpoint is never dropped, nor the newest: a budget under one
state leaves those two and a line in the log. A checkpoint the store cannot take for want of memory thins the same way, to half
what it holds, and is tried once more; then it is left out, with a line in the log, and the next one is due `every` VBlanks on. It
never crashes. The rule is a pure function (`ReplaySeek_Thin`), driven with made-up sizes by `pc_replay_seek_unit`.

Everything the store allocates is allocated in `replay_seek.c`, which is a **host-heap unit** on arm64 (`HOST_HEAP_UNITS`,
`tools/pc/build_arm64.py`): there every block a `src/pc` unit mallocs is in every save state, and a load that went back to a
checkpoint would have rolled the list of checkpoints back with it. The recorder keeps pointers to its blocks in statics only. None of
this is lent to a mod (`NOT_LENT_TO_MODS`).

**Seeing it.** One line when the play stops, only when the checkpoints are on: `replay: checkpoints: N kept of T taken (K thinned, L left
out), the first at VBlank A and the newest at VBlank B, U MiB unique of M MiB, every E VBlanks; on the game's thread X ms median, Y ms
longest`. `MEMORIES_TRACE=state` adds one line for each (`replay checkpoint N: VBlank I frame F mode M, ...`, ending with the
play's files it listed: how many, their bytes and the time; the start state's says `(the start state; ...)`). The control channel's `checkpoints` says how many are kept, their bytes and the newest one's frame
(agent-control.md). The end of the play keeps them, so that a jump back from there finds them; a host action that ended the
play, a restart of the game and its exit free them, with the buffer they were serialized in. A play that starts again starts a
new store.

**The jump** (`seek F` on the control channel, agent-control.md; `Recorder_Seek`, recorder.c). F is a frame of the replay's own
numbering, the `H` lines'. The reply is `ok frame F vblank V` where it landed, in that numbering: the first point at or after F
(the longest gap between two points is 5 VBlanks), or the end's frame for a target past the end. The steps:

1. **Refused**, with the reason in the `err`: no player's replay playing (a plain `recording.txt` play included); the play is also
   recorded (`MEMORIES_RECORD`, `replay.py --update`: the recording would have a hole); a host action stopped it, or its start state
   did not load ("play it again to jump in it"); the checkpoints are off (`EVERY=0`); the play has not begun (its start state is
   not in yet); and, in a play from here whose start state could not be kept, a target before the first checkpoint. In a play
   from boot such a target restarts the play (below, "Before the first checkpoint").
2. **The source** (`ReplaySeek_Pick`, a pure function `pc_replay_seek_unit` drives): a target ahead runs from here unless the
   newest checkpoint before it is at least an interval of VBlanks ahead (ground already visited: loading is quicker); a target
   behind loads the newest checkpoint before it. "Before" is strict: a checkpoint resumes in its VSync's caller, past its own
   point, so the first point after it is the next frame's; the start state resumes before the play's first point, so it is
   before every target. A forward jump into ground not yet played never loads, so it is exact with any mod (D5). At the end
   (paused, the game the viewer's) every target loads.
3. **The restore**, before the load, which does not return (the recorder's statics are set first, and the game resumes in the
   checkpoint's VSync caller): the play's files (below), the presented-frame base (`start_frame` = the process's presented count minus the checkpoint's
   frame: a state does not carry the count); the I lines' cursor, found again by a binary search over the pad changes
   (`ReplaySeek_FirstAfter`; the record's own cursor is the same, and a difference is said in the log and the record's kept),
   with the bits the last VBlank was given; the A and P lines' cursor; the settings overlay, laid back through
   `Settings_Override` with its observers (the sound's volumes, the picture's scale; the aspect moves the window), the ones
   the record does not hold going back to the viewer's; the test knobs' done flags; and the out-of-step check's cursors, the
   check file put back at its byte offset (it is read in binary) and opened again if the end had closed it. A jump back before
   a part clears it and checks again; the out-of-step notice is told at most once a process. The start state as source puts the
   recorder back to before the play's first point, which begins the counts again where they began. A load that is refused
   puts every static back as it was and says why; the sound queued before it is gone all the same (the run's drop comes
   before the load, which does not return), a short fade out and in where the game did not move.
4. **The run** to the target: the clock uncapped (rate -1), presenting at most at the display's refresh (the existing frame cap),
   the audio device given none of the frames the game mixes (`Platform_SetFastForward`: what it had queued is dropped,
   `AudioFifo_Drop`, and it fades out on its dry queue), checkpoints taken on the way, the out-of-step check on. The control
   channel reads nothing until it lands, as during a `step`: a second `seek` cannot come while one runs, so there is no target
   to move (D6's coalescing waits for S3's keys). A host action in the window meanwhile (F7's load, a menu row that ends
   replays, the mods window; a game setting the replay lays over does not) ends the play, and the jump with it where it is (`Recorder_HostAction`): the rate back, the
   device fed again, and the channel answered that the jump was cut short. A pause or turbo pressed in the window during the
   run is not kept: the landing puts back the rate the jump was asked at.
5. **The landing**, at the end of the first point at or after the target (after its check, its lines and its checkpoint) or at the
   end: the viewer's rate back (paused when it was asked paused: it lands paused), the device fed again (it primes and fades in),
   the pacer's grid from now (as after a pause). A load already restarted a replacement song (both backends' apply call
   `AudioReplace_StateLoaded`; the translated arm64 one, Android's and macOS's, included, for F7 too); a run from here kept
   the one that played on with the game. One line in the log says where it
   landed, how long it took, what it loaded (with the assembly, the load's checks and its apply) and how many frames it ran.
   A jump back from the end plays again: the play is on (`playing`), the overlay laid again, the check open again, the mods'
   "over" undone, and the next end is told as the first.

A jump while the clock is paused in a window (the pause's wait, `serve_paused`) waits for the pause to end, as `step` does: the
channel answers only what reads the game there.

**What a jump does not restore exactly** (D5): a jump is a state load, so a code mod gets what F7 gives it: its `register_state`
buffer back, its `reset`, the `LOAD/AFTER` event. A mod whose state that changes the picture or the game is all in its buffer, or
recomputed from the game, jumps exactly; one that keeps more (animation clocks, caches drawn into the picture) may make the
frames after a jump differ, which the out-of-step check tells. 3D Monsters keeps its monsters, where each is in its rest, and the
summons in the buffer and reads the models again inside `LOAD/AFTER`, while the game's clock is held. What it does not keep: a
fight on the field or the attack cards, which the load drops and which begins again, on the field from the duel's own camera (that
is kept); and the size the monsters have on the attack cards, measured again there (`pc_mod_jumps` covers stretches without
these, and the camera). As a script (`examples/mods/lua-3d-monsters`) only the
fight is dropped (`pc_mod_jumps_script`). Yamyi Mods keeps the names it has coloured, the colours it put in video memory for
them, and "RETURN TO TITLE?" with its answer so far (`pc_yamyi_load`). Hand Camera holds nothing of its own. The check tells,
and the notice says a jump did it (below, "Verification"). A
forward jump into ground not yet played never loads, so it is exact with any mod. Both backends do this: the translated arm64
one (Android, macOS) did not reset the mods nor send them `LOAD/AFTER` (or `SAVE/BEFORE` as it saved) before issue #567's fix.

**The play's files** (D4; `src/pc/debug/replay_folders.c`). A play writes its own folders, never the viewer's: its progress
(`replays/.playing/progress/`: the memory cards, the save slots and what is kept beside them by token) and its code mods' own data
(`.playing/mod-data/<id>/`, what `open_data` writes). A jump back past a save must find them as they were then, or the next load
screen reads the future.

- **At each checkpoint** both folders are listed (four folders deep at most, links left out) and every file is read and hashed
  (FNV-1a, 64 bits, with its size). A listing equal to the newest checkpoint's is that one (shared, a reference more); a file that
  did not change keeps the bytes the one before kept (refcounted); only the bytes of a changed or new file are new. They count in
  the budget, and a checkpoint thinned away releases its listing. A play from here lists its folders when it begins (as the game
  starts, the mods' data unpacked, before any of its code ran), which is its start state's listing. A file that cannot be read is
  listed with no bytes and never touched by a jump.
- **On a jump that loads**, before the load (the load does not return, and the game runs between its resume and the next point):
  the folders as they are now are listed, then put back as the checkpoint's listing has them (a file that is missing or not the
  same is written back, a file the listing does not have is removed; folders are left), and libmcrd's acknowledgment of each card
  goes back to the checkpoint's (`LibMcrd_ProgressChanged`: the card image itself is read from its file at every access, so there
  is no image to drop). The other owners of progress files hold nothing a jump leaves stale: the save slot menu's list and the deck
  slots' draft are in the state (they are read from the files when the menu opens or a save loads), the packs, the tower, the
  added cards and duelists read their files when a save loads. A file is written beside its place and renamed over it, so a write
  that fails part way (a full disk) leaves the file as it was. The common refusal, a jump asked where no state can load (a VSync
  from native code: "step and try again"), is asked before any file is touched (`Memories_StateAtBoundary`); a load refused after
  that (out of memory, the checks) puts the folders back as they were before the jump, from that listing, and when the folders
  could not be listed first (out of memory) a jump leaves them as they are. The log says what was done: `replay: seek: the play's files are put back as the checkpoint at frame F had
  them: W written, R removed (T ms)`. A jump that runs on (no load) touches no file: the game writes what it writes.
- **A file that cannot be put back** (Windows refuses to remove a file another holds open, and a mod may hold one from
  `open_data`; a folder in the way of a file's name) is left as it is, the others are put back, and the jump goes on: refusing it
  would leave the player unable to jump back past that point for as long as the mod holds the file. The log names the first such
  file (`..., N could not be (<path> could not be removed (<why>)): the jump goes on, and the play may part where the game reads
  one`), and the control channel's answer ends ` files_not_put_back N`. If the game reads that file the play parts, and the notice
  says it came after a jump.
- **Which shipped mods write mod-data during a play:** only yamyi-mods (its card-name colours write a default
  `card_name_color.ini` when they load their config and find none; `write_default_ini`). In the battle file's play (§3 case 9)
  it writes nothing while the play runs straight (nothing asks for its config), but after a jump's load its `reset`
  (`on_state_loaded`) establishes the config, the first time in that process, and writes the ini,
  a file the linear play never had; the next jump back removes it (case 9 on yamyi: `0 written, 1 removed`), and the play matches
  either way. That is the mod-data half's only game test; `pc_replay_seek_unit` is its full one (a changed, a new, a deleted and
  an unchanged file, one with a name that is not ASCII, a file a folder stands in the way of, and on Windows a file held open).
- **Costs** (the i686 Windows game's unit test, a cold disk cache aside): the progress folder of a play (a 128 KiB card, the slots
  and a mod's ini, five files) is listed and hashed in about 3.5 ms (3.2 ms unchanged); with 4 MiB of mod data, nine files, 8.4 ms
  (6.6 ms unchanged). Most of it is opening each file. In the game's plays (`MEMORIES_TRACE=state`, the play's files at each
  checkpoint) one or two progress files are listed in about 1 ms. A checkpoint every 10 s makes it about 0.01 to 0.03 % of the
  game's time.

**Before the first checkpoint** (D6). In a play from here the start state is checkpoint 0. In a play from boot there is no state
before the first checkpoint (about frame 820, once the game is past the logos and the movie), so a target before it **restarts the
play**: replays/next.txt names the replay with a third line `seek <frame>` (`ReplayFile_SetNextSeek`), the game restarts as File >
Play replay... does, and the new game plays the file from boot, runs uncapped to the frame and lands there as any jump does (the
log: `replay: seek: landed at frame F VBlank V in T ms: the play restarted from boot for it, then ran F frames`), at the viewer's
rate of the new game (the restart does not carry a pause: a jump asked while paused lands paused only when it needs no restart). It costs a
process start (2 to 3 s on desktop) and at most about 820 frames. The restart is not refused in a tower's duel as File > Play
replay...'s is: the play is the replay's, in its own folder, not the player's run. A marker is two lines, or three where the third is exactly
`seek <decimal>` (under 4,294,967,295); anything else is dropped as a stale one is, and next-record.txt takes no third line.
`MEMORIES_PLAY` wins over next.txt, as before, unless both name the same file: then the restarted game (which still has
`MEMORIES_PLAY` in its environment, as the tests start plays) plays it with the jump. The control channel follows the restart
(agent-control.md, `seek`): the answer is `ok restart frame F`, the client connects again to the new game, which kept
`MEMORIES_CONTROL`, and asks `seek F` once more. "To the start" (S3's key) is the same restart with no `seek` line
(`Recorder_SeekRestart(-1, ...)`). The new game is a fresh play: its files are the replay's, as File > Play replay... has them.

**Verification** (D7, the part that was built).

- **The high-water mark** is the highest frame the play has matched (`H` line by `H` line, as the check compares). A frame at or
  below it was reached once and was as recorded.
- **A part at or below the mark, after a jump,** is the jump's: what the load did not restore. The play goes on parted (the red
  mark, `info`'s `replay parted F`), the log says so and names the checkpoint loaded (`replay: seek: the play parted at frame F, at
  or below the highest frame it had matched (M): the jump caused it (it loaded the checkpoint at frame C)`, with the code mods that
  registered no state), and the notice gives D5's reason: "From frame F the game no longer matches the recording, after a jump: a
  mod (<ids of the active code mods that registered no state>) keeps something a jump cannot restore. Play the replay again from
  its start to see it exactly." With no such mod it says the jump did not resume the game exactly.
- **A part above the mark** is an ordinary one (the play is on ground it never matched); after a jump in the play the notice adds
  "after a jump", and the log names the checkpoint the last jump loaded.
- **When nothing can be verified** (`MEMORIES_REPLAY_CHECK_EVERY=0`, texture packs or images that are not the recording's, `H` lines
  out of order, a recording with none) jumps work as ever, with no mark, and the log says once, at the first jump: `replay: seek:
  the jumps are not verified (<why>)`.
- **Not built** (decided 03/12): D7's retry from the checkpoint before the one used, the dropping of a bad checkpoint, its test knob
  (`MEMORIES_REPLAY_CHECKPOINT_SPOIL`) and §3's case 7. Every load in the seek's gates resumed exactly on three builds (the i686 and
  x64 Windows games and the Linux game), nothing in the store lets a checkpoint go bad on its own (its pages are compared and
  shared, never written after they are kept), and a mod that a load cannot restore ends in the same parted notice with a retry or
  without one: the retry would only have spent a second jump to say so.

**The remote** (S3; `src/pc/debug/replay_remote.c`). While a player's replay plays, the viewer's pad is the replay's remote
(its buttons never reach the game, which plays the recording's):

| Pad | Does |
|---|---|
| Left / Right | 10 s of game time back / forward (held: again every 0.25 s) |
| L1 / R1 | 60 s back / forward |
| L2 | to the start |
| Start | pause / play, as P |
| Select | show / hide the timeline strip |
| Cross, while paused | one frame, as `.` |

- **Which pad.** The window's own devices only, as `ControlsRuntime` reads them: the keyboard and the touch pad as bound,
  and the controllers (`Platform_DevicePad`, read in the window's event pump right after the host actions). Not the mouse
  (a click bound to Cross would step a paused window), never `MEMORIES_INPUT` or a control client's `pad`, and nothing in
  a headless run. A change of the strip makes the window repaint its overlay (a paused window repaints only when told). Not while a menu, a notice or a panel has the pad.
  Game > Japanese buttons does not apply (the remote reads the controller's own bits). Pause (P), Frame step (`.`), Turbo
  (Tab), the speed menu and F8 stay as they are.
- **When.** From the play's start until it is stopped: while it plays (a press before the play's first point, or right
  after a jump to the start state, waits for that point), and at its end whenever the game is paused there (the end's own
  pause, or a later one: the game is the viewer's from the end, so while it runs on there the pad is the game's). The buttons
  the remote acted on stay out of the game while they are held (`ReplayRemote_GameMask`, which `Recorder_Pads` clears from a
  pad that is the viewer's again): a Start that unpaused the end, a Cross that stepped it, an arrow that jumped do not reach
  the game as its own presses. A play stopped by a host action or a failed restart has no remote: the pads are the game's
  again, as before. On Android too.
- **File > Replay** (on Android beside My replays): Back 10 s, Forward 10 s, To the start, Show timeline, enabled while the remote is on. They are the
  remote's presses (`ReplayRemote_Press`), not host actions: none ends the replay or cuts a running jump short.
- **Seconds are VBlanks, a jump's target is a frame.** "10 s" is 600 VBlanks of the play (60 a second), from the VBlank of the
  point the play is at. The play's clock gives the frame: its recording's `H` lines carry both the VBlank and the frame, read
  once at the first press (`Recorder_PlayClock`, kept in `replay_seek.c`, a host-heap unit), and the target is the frame of
  the first `H` line at or after that VBlank (linear between two `H` lines a file left apart). The jump then lands at the first
  point at or after that frame, as any `seek`. A recording with no `H` lines, or with them out of order, takes a frame a
  VBlank (said once in the log); `H` lines whose frame goes back while the VBlank goes on count as out of order. Clamped to
  the start and the end: Right near the end lands at the end (a recording with no end line and no `H` lines has no end to
  clamp to: the jump goes as far as asked, and `seek` stops it at the end it finds).
- **A press is not lost while the remote is on.** It is queued and applied at the next state point (`ReplayRemote_Point`,
  called at the end of VSync(0) after `Recorder_Point` and the control channel's turn, so a client's jump that landed there is
  answered before a press waiting for it starts another): a press at a VSync from native code (`Memories_StateAtBoundary`
  false) waits for the next point (the log: `frame F is not a state point: the jump waits for one`), and while paused the
  remote frame-steps to it (a pause waits inside a frame, at no state point), so the jump lands paused; a Start pressed with
  an arrow in the same moment steps too. Presses add up: a second Left before the first is applied makes one jump of 20 s
  (`(2 presses)` in the log). A press while a jump runs (any jump, the control channel's too) is not a host action and never
  cuts it short: on a run forward with no load that the remote asked, it moves the target (`its target moves to frame F`),
  otherwise it is added to the running jump's target and applied after it lands. Start while a jump runs, the channel's too,
  flips whether it lands paused (the live clock is the run's; the viewer's pause is what they asked for). The queue is in
  statics: a jump's load does not return, and a press waiting for the landing outlives it. What is queued when the play stops
  (a host action, a failed restart) is dropped, with a line in the log: the remote is off from then on.
- **To the start** (L2): a play from boot restarts from boot (`Recorder_SeekRestart(-1, ...)`, D6), as a jump before the
  first checkpoint does; a play from here jumps to frame 0 (its start state). With no control channel (a player) the new
  game has none and waits for nobody: it plays from its first frame (a jump before the first checkpoint runs uncapped to its
  frame and lands there), at the viewer's speed, playing even when the press came paused (a restart does not carry a pause).
  With `MEMORIES_CONTROL` set the channel's port is kept for the new game (`Platform_RestartKeepsControl`) and the client is
  let go: it sees the connection end and follows (`yfm_control.Game.follow_restart`, notes/agent-control.md). A restart that
  fails tells the player why (a notice, "The replay could not restart from its beginning: ...", and a log line); when the
  process could not start, the play goes on as a stopped one (S2c) and the remote is off.
- **What each refusal does** (each also logs one line, `replay: remote: <button> refused: <why>`):

| Situation | Left/L1/Right/R1 | L2 | Start/Select/Cross |
|---|---|---|---|
| checkpoints off (`MEMORIES_REPLAY_CHECKPOINT_EVERY=0`, macOS arm64's default, or off after 3 failed saves) | one notice a play ("Jumps are off in this play: ..."), then silent | works through the restart for a play from boot; a play from a state: the notice | work |
| the play is also recorded (`MEMORIES_RECORD`) | one notice a play, then silent | the same notice | work |
| a stopped play (after a host action or a failed restart) | the remote is off: the pads are the game's again, as before | off | off |
| parted (out of step) | jump as ever (a jump back before the part checks again, S2b); a refusal of the engine: one notice | works | work |
| a play from a state, target before its first checkpoint | lands at the earliest frame a jump reaches (the start state when it is kept; else the first checkpoint's next) | lands there too | work |
| at the end (finished, paused) | Left/L1 work; Right clamps to the end | works | work |

- **The timeline strip** (`replay_strip.c` its layout, hud.c's `draw_strip` its drawing, `src/pc/cards/box_art.c` its art).
  Shown for 3 s after any press of the remote or any jump (the control channel's too), while a jump runs, and for as long as
  the play is paused; Select (or File > Replay > Show timeline) hides it while it shows, even paused or while a jump runs (a
  jump's press shows it again), and keeps it shown while it does not, until Select again. Along the bottom of the game picture, host-drawn in `Hud_Draw` as the out-of-step mark is (which
  keeps its place at the top right), never in VRAM, so it cannot reach the hash; part of `Hud_OtherSignature`
  (`ReplayRemote_StripSignature`: it changes when the time does, to the second, or a fill moves a pixel).
  - **Its art is the game's own text box**: the stone-framed box the campaign's story is told in
    (`Campaign_CreatePrimaryDisplayObject`, at 0x10, 0xB0 with its 0x120 x 0x30 box), cut as short as one line of text
    allows, 38 lines: its bottom edge (its 12 drawn lines: the sheet's last 4 are clear, since the game's box reaches past
    the screen) turned over as the top (the game's own top edge is 24 lines tall), a 14-line band of its middle with the
    sides, and its bottom edge; as wide as the game's own boxes (the 2D's 320, centred in widescreen), its stone on the
    picture's last line. Over a story scene it still covers the foot of the game's own box (88 lines with its edges): any
    strip along the bottom does. A change of the picture's size or place, or of widescreen, while it shows draws it again. It is read off the player's disc the first time: its sprite sheet is the executable's display resource
    (the tail data at 0x801AC000, which every display object starts with: bank 0, record 0, eleven parts with ten-bit
    offsets and a palette step), its texels the campaign scene package's first phase (WA sector 0x1E57, 16 sectors to VRAM
    0x340, 0, page 13) and its palette the package's next sector (256 x 1 at 0x100, 0xF0); the parts are drawn as
    `DisplayObject_RenderSpriteSheet` draws them, the first on top. The plain text box (`TextBox_Create`'s dark window,
    `func_800391E4`) is an untextured shaded polygon with no cells to cut, which is why the campaign's box is the one taken
    (the stone plate of the duel's rank, stretched, is used only on a disc whose box cannot be read, said once in the
    log). `box_art.c` and `disc_art.c` (which cuts the font's digits and the plate too) are host-heap units on arm64, so a
    jump's load does not take their pictures back, nor a play from here's start state, whose guest heap is another
    session's.
  - The played part is a bar in the font's yellow ramp (the boot package's text color ramps, row 1, its entries 15 to 8 down
    the bar's six lines); during a jump a second fill at about 40 % shows where it heads (ahead of the played part, or the part
    a jump back leaves); the time is `<elapsed>/<total>` in the font's white digits (`m:ss`, `h:mm:ss` past an hour; the retail
    font has `:`, pc_font_art checks its cell), seconds of VBlanks (60 a second). No checkpoints are drawn.
  - `pc_box_art` cuts it off the real game files (skipped without them) and `pc_replay_remote_unit` checks the layout and its
    hash. A headless game draws no HUD: the strip is seen in a window only.
- **Tests** press it with `MEMORIES_REPLAY_REMOTE_AT=<frame>:<button>[,...]` (left, right, l1, r1, l2, start, select,
  cross; up to 16), at frames of the play's own numbering, in order: each at the first frame at or after its own once the one
  before it was pressed, at a later frame than that one unless both name the same frame (`12000:l1,12000:left` are pressed
  together), from `Recorder_Frame` (so a press can come while a jump runs; `1:right` after another presses at the very next
  frame). It works headless, where it is the only way to press the remote. `MEMORIES_REPLAY_REMOTE_NOT_POINT=<first>-<last>`
  (tests) has the remote take those frames' points as no state points, as a VSync called from native code is: the base
  game has none in its plays (`MEMORIES_TRACE=state`'s gaps between state points are frames that take several VBlanks), a
  code mod's loop may. A game started from replays/next.txt presses none of them: the remote's own restarts (an L2 among
  them would else restart the play for ever), and also File > Play replay..., which writes the same marker (tests start
  their plays with `MEMORIES_PLAY`). A pause headless holds
  nothing (as for a client), so Start and Cross there only say they were pressed.

**Tests.** `tests/pc/replay_seek_test.py` (CTest `pc_replay_seek`), every jump on a play without `MEMORIES_RECORD`, each landing's
hash and the frames stepped after it compared with the recording's `H` lines by the client's `hash`, and the game's own check on
through every run: §3's cases 2 and 3 (from frame 2500 back to 1200, forward over visited ground with a load and into new
ground with none), 4 (back across the save at the shop of a play from here: the play's `progress/` is as it was at the landing,
the slot the save wrote gone, the save made again, the end as recorded, the viewer's saves untouched), 5 (across an `A` line and
`P` lines, to the end as recorded), 6 from here (a jump before the first checkpoint taken loads the start state) and from boot
(the restart, followed by the client, with the crash monitor and on Windows without it: the client owns the new process, and
`quit` ends it), 8 (16 MiB over the battle file: thinned, the first and the newest kept, the jumps as recorded), 9 (the jumps
across the battle on each `mod-*` set, a gate), D7's notices (a part above the mark and one under it, after a jump; the check off
says the jumps are not verified), a jump while paused, back from the end, back before a part (it parts there again, told once),
a play from here recorded in the opening movie (no checkpoint until the movie is over), each refusal, and the hard gate across a
duel (`animated_battle_inputs` from boot with no mod, back across the battle and forward again, to the end as recorded).
`MEMORIES_REPLAY_END_PAUSE=1` (tests) pauses the end as in a window, headless or with a client, so that a client can jump back
from it. `pc_replay_seek_unit` holds the I lines' search, the source, the ordering rule and the play's files (sharing, the budget,
putting back); `pc_replay_pack` the marker's third line. `tests/pc/replay_remote_test.py` (CTest `pc_replay_remote`) is the
remote's, with no client unless said: Left, R1, L1 and Right on the battle file, each landing where the play's clock puts it
and the play then as recorded to its end; L2 with no client (the restart plays to its end, waiting for nobody), a Left before
the first checkpoint with no client (the restart lands on the jump's frame by itself), and L2 with one
(`follow_restart`; on Windows also without the crash monitor); a Right during R1's run moving its target and one during a
Left's run applied after its landing, two presses at once one jump; a press inside a state point gap waiting for the next
point; the checkpoints off and the play recorded, each told once, Start, Select and Cross working. `pc_replay_remote_unit`
holds the press names and `REMOTE_AT`'s parse, the pad's edges and repeat, the clamping and the play's clock.

Case 4's save is in the save slot menu, which the port draws over the picture: the frame hash does not see the slot list, and a
slot that is there when the menu opens asks the same questions as an empty one, so S2b's game, which put no file back, also
played that file to its end as recorded. What tells the files put back from not is the play's `progress/` at the landing, which
S2b's game left with the slot the save had written.

**Why a play with checkpoints and no seek must not change.** The serializer holds the SPU and tells every mod its `SAVE/BEFORE` event: a mod
whose handler changes its own state would change the play. The control is `MEMORIES_REPLAY_CHECKPOINT_EVERY=60` and no seek:
`all as recorded`, on a replay from boot to a duel, one from here with a save at the shop, and one recorded from boot with each code
mod of `tests/pc/replays/mod-*` on. (Those fixtures are not played themselves: they were recorded from a script, and hold a
`C 1 1 jump duel ...` line, which a player's replay never has and is refused for.) `tests/pc/replay_seek_test.py`
(CTest `pc_replay_seek`) is that gate and the budget's; `pc_replay_seek_unit` is the thinning's and the failure path's.

**Measured** (2026-12-02, i7-8700K, the i686 Windows game, headless, below-normal priority; a player's replay from boot of 19,499
frames, which is 5.4 minutes of game time, the campaign's opening and its first duel played on the ritual pads):

| | |
|---|---|
| a checkpoint on the game's thread, in a duel (214 taken) | median 3.28 ms, longest 9.98 ms |
| ...on the map (29 taken, a play from here) | median 3.30 ms, longest 4.05 ms |
| ...in the campaign's scenes (79 and 88 taken, two plays) | median 3.31 and 3.36 ms, longest 10.36 and 7.01 ms |
| ...of which the serializer | about 1.3 ms; the rest is cutting the image into pages |
| every 600 VBlanks (10 s): 30 kept | 24.9 MiB unique after the five minutes |
| every 60 VBlanks (1 s): 294 kept | 74.6 MiB unique, about 0.23 MiB a checkpoint after the first, 8 MiB |
| the game's private bytes at the end of that play (frame 19,200), every 60 | 148 MiB (its peak is the same) |
| a play from here of 8,410 frames, every 60: 140 kept | 42.2 MiB unique; at 16 MiB the older half is thinned, 88 dropped, 52 kept |

The first checkpoint of a play from boot is at frame 823 (the mode byte is 0 until then), and never in the movie. Checkpoints cost
about 0.3 % of the game's time at one a second, and 0.03 % at one every ten.

**The jump, measured** (2026-12-02, the same machine and game, headless, below-normal priority, `pc_replay_seek`; times from the
landing line, the command to the landing):

| | |
|---|---|
| back from frame 2500 to 1200 (a load of the checkpoint at 823, then 377 frames run) | 830-920 ms |
| forward over visited ground (a load, 10 frames run) | 32-42 ms |
| forward 400 frames on new ground (no load) | 0.9-2.2 s |
| across a duel: back to 6781 (a load, 30 frames run); forward to 19899 (a load, 568 frames run) | 50-160 ms; 1.3-1.6 s |
| the load itself: the pages put together; the checks; the apply | 1.1-2.6 ms; under 0.01 ms; 1.3-1.9 ms |
| the load's own copy of the image (`malloc` and `memcpy` of 8.0 MB, cold; a standalone benchmark, not the game) | 2.1 ms (i686), 1.6 ms (x64) |
| the default interval (600) over the 20,499-frame play from boot to a battle | 32 checkpoints, 26.0 MiB unique, 3.4-5.1 ms median and 9.5-11.8 ms longest |

The run goes at about 400 frames a second headless with the check on, so a jump costs about a second for each 400 frames it runs:
at most one interval (600 VBlanks) when it loads. The copy the load makes of an assembled image is not avoided: the load is about
5 to 6 ms with it (put together, copied, applied) and 3 to 4 ms without, a third of the load but a few milliseconds against the
tens or hundreds of the run; and handing the store's buffer to the load would have the backend free a block of the host's heap
with the guest's `free` on arm64 (state.h's rule that only the save, the pages and `Memories_StateImageFree` own an image's
buffer). A window's frames a second during a jump are not measured yet: it cannot be taken headless.

## Which kind to share

A start state holds the game's 2 MiB of RAM, which is the disc's code and
data as the game unpacked it (and the SPU's 512 KiB of sound RAM, among the
rest; a start state is about 7.6 MB, 1.2 MB once zipped):
a shared replay from here carries part of the game with it. The repository's
own replays (`tests/pc/replays`) start from boot for that reason, and a player
who does not want to share that records **from boot** (above): slower to
reach the moment, and the progress copy then decides everything. Record
replay (from here) stays the default.

Tests: `tests/pc/player_replay_test.py` (CTest `pc_player_replay`) records
through the control channel's `record_boot PATH` (what the menu item does after
its question), checks the package has no state file and a boot start, and
plays it back frame for frame (through `MEMORIES_PLAY`, headless: the unpack,
the scratch progress and the playback File > Play replay... shares; not the
menu item and its restart through `next.txt`, a window's clock, the audio
FIFO or the tower guards). It also checks that a leftover marker is dropped
and starts nothing, and that packing is off the game's thread: a recording that
a host action ends, whose game is told to quit at once, and ones started at
once to the same name and to another, are whole files after the exit, and the
game's thread spent a small part of the pack's time at each stop. The pack
itself (whole and at once, nothing left on a failure, the folder not touched
while it runs, other spellings of the same path, several at once (exactly
four), bounded waits, the leftovers at startup with their links and ages, the
notice queue) is `tests/pc/replay_pack_test.c` (CTest `pc_replay_pack`), with
the thread held at its start so that none of it depends on speed; its `exit`
case has an exit handler of its own, and the recorder's real one (`at_exit_end`)
is `player_replay_test.py`'s quit with packs held for 3 s. The FIFO's fades and joins, and the pacer's decision
(`AudioFifo_PaceGrid`), are `tests/pc/audio_fifo_test.c`'s (CTest
`pc_audio_fifo`). A recording's package says "from boot" by its header's
`start boot` line, not by the folder holding no state: a recording from a
state that lost its state is refused (the folder is kept), not packed as one
from boot.
