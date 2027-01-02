# Native PC foundation

The port is not playable. Two native builds exist:

- The CMake target: portable adapters and their tests (guest-layout RAM,
  retail GPU packet collection, LIBGS ordering tables, software GTE, game RNG),
  plus the optional PSY-Z renderer probe. Builds as 64-bit or 32-bit.
- `tools/pc/build_game32.py` (shortcut: `./build-pc.sh [run|trace]`): **all 514
  resident game C units plus the main-menu and password/name-entry modules,
  linked as a 32-bit Linux executable that boots to the title screen and main
  menu in a window, and runs NEW GAME through name entry into the opening
  story scene.**
  Missing SDK/assembly routines are generated stubs that name themselves.

All 61 handwritten assembly routines (the model polygon drivers) have native
forms in `src/pc/overrides/model_polygon_drivers.c`; see the table below. Shared game sources
carry four small `#ifdef MEMORIES_PC` guards (listed below); `make match` and
`make match-overlays` still reproduce the retail hashes with them.

## Play from a checkout

On Linux and on Windows alike: put the `.bin` of your USA disc in `game/`
(any name), then run `./play.sh` or `play.bat`. The first run builds the game
and fetches what that needs into `tmp/` (about a minute on Linux, longer on
Windows); later runs rebuild what changed and start at once. `trace` and
`load [slot]` work with both.

What each needs installed: on Linux, `gcc` (with binutils) and `python3`, which
`play.sh` checks for and names the package to install; not their 32-bit
(multilib) parts, CMake or Ninja. On Windows, nothing: `play.bat` uses an
installed Python or fetches the official embeddable one into
`tmp\pc\tools\python`, and `tools/pc/fetch_tools.py` fetches llvm-mingw, CMake
and Ninja when they are not on PATH. Every download is pinned to a release and
its SHA-256.

The matching build (`make match`, which needs the MIPS toolchain) is not
needed: the retail addresses the link pins game variables to are in
`config/pc/guest_addresses.txt`, which `build_game32.py` rewrites from the
matching build's ELFs whenever they are present (commit it when it changes;
a build from the file and one from the ELFs are byte-identical). Upstream's
matching build links one `.text` section that also holds the executable's
data, so the code ends at its `text_TEXT_END` marker (0x800906E0): a name
past it is data to pin, never a function to stub. Units upstream writes only
for the MIPS build (the C polygon drivers that `asm_massage.py` rewrites) or
for another region stay out of the host inventory
(`build_config.NOT_HOST_UNITS`). A resident variable the port's native code
names is pinned whatever its name (not only a `D_8` one), never a function.
Names released SDKs lent code mods are lent for good
(`config/pc/released_exports.txt`, [modding.md](modding.md), "Later
releases"). Save states from before the sync are refused with a message
(`state.c` VERSION 4, the translated backend's STATE_VERSION 0x00040041):
the game's data moved.
The game's
executable, SLUS_014.11, is read out of the disc image
(`src/pc/platform/game_files.c`); a path on the command line still names a
separate copy.

### Folder names

Native paths, environment values and command-line arguments use UTF-8.
On Windows, `src/pc/compat/fs.h` converts file operations to the wide Windows
APIs, independent of the user's system code page. Include it (or `posix.h`)
in native units that use filenames or environment variables. Library calls
need the same care: PNGs are read from an already-open file, and FreeType
faces from memory through `compat/font.h`. There is no wide `freopen` or
`_mkdir`: close and `fopen`, and `mkdir(path, 0777)`. A unit that misses the
header still builds and runs, and only fails under such a folder (mod text
and fonts once did), so the `pc_utf8_paths` test
(`tools/pc/check_utf8_paths.py`) checks every unit in `src/pc` reaches it.

The PC test workflow runs with Unicode temporary directories and relocates
an executable into a folder containing accents, combining characters, CJK,
emoji, spaces and shell metacharacters. Its Windows check also runs
`play.bat` through the embedded-Python fallback with delayed expansion
initially enabled. Run it with `python tools/pc/test_path_layout.py --build
<cmake-build-directory>` after building the tests. Existing path-length
limits and the operating system's filename restrictions still apply.

### Build folders shared by worktrees

Worktrees share `tmp/` through a junction, and with it the default build
folders (`tmp/pc/game32`, and `tmp/pc/win32` where `package.py` builds a
release). A game object is kept while it is newer than its source and the
headers, which says nothing about whose source it was: an object another
worktree compiled is newer than every file this checkout wrote before it.
So `<build>/checkout.txt` names the checkout a folder was last built from
(written when a build ends, removed when one from another checkout starts),
and a build from any other checkout, or after one from another checkout that
was stopped, compiles everything again. What `build_game32.py` copies into
the folder (the SDK's headers and tools, the mods' data, the languages) is
copied when its bytes differ, not when it is newer. A build folder of its own
per worktree (`--build tmp/pc/game32-<name>`) still saves the full rebuilds.
Two builds into one folder at the same time are still not supported (there
is no lock): they write the same objects, and the one that ends last names
its checkout in `checkout.txt` whatever the other compiled after it started.

A compiler cache speeds up full rebuilds and other worktrees:
`MEMORIES_CC_LAUNCHER=ccache python3 tools/pc/build_game32.py` puts it in
front of the game's C compiles (its units, `stubs.c`, `mod_exports.c`,
`version.c`, `guest_branches.c`; not the mods, the compiler gate, the
assembler, the link or binutils); unset, the commands are the same as
without it. The value is split at spaces (a launcher and its options), so
name a launcher whose path has a space through `PATH` instead. For the CMake tests:
`-DCMAKE_C_COMPILER_LAUNCHER=ccache`. With ccache's `base_dir` set to a
folder above the worktrees (and `hash_dir = false`), a worktree at another
path hits the same entries. On Windows the alias renames read every game
object's undefined names with one `nm -A -u`, not one `nm` per object: a
rebuild with nothing to compile went from 268 s to 134 s (x64, on this
project's Windows machine).

### Mod objects (`tmp/pc/mod-build`)

Every build compiles the code mods in `mods/` (`build_mods` in
`tools/pc/build_game32.py`, through `tools/pc/build_mod.py`) and copies each
object into `<build>/mods/<mod>/` when the copy there differs. Worktrees share
`tmp/` through a junction, so the objects are kept by what goes into them,
never by time: `tmp/pc/mod-build/<mod>-<key>/<library>`, where the key is a
SHA-256 of the compiler and linker files (name, size, time, as ccache's
`compiler_check=mtime`), the flags with the checkout's root spelled
`<root>`, the environment variables the compiler takes include directories
or options from (`CPATH`, `C_INCLUDE_PATH`, `CCC_OVERRIDE_OPTIONS`, ...),
`build_mod.py` (line ends normalized) and each source after the
preprocessor with the file names taken out of its line markers. So every
header a source includes is in it, from wherever it comes, and two checkouts
share an object exactly when they would build the same one (it then carries
the debug paths of the checkout that built it). The object is compiled from
that preprocessed text (`-x cpp-output`), not from the sources again, so it
is made of exactly what its key was taken from even when a header is edited
while the mod builds (`tools/pc/test_mod_cache.py`, ctest `pc_mod_cache`).
It is built in a staging folder (`.<mod>-XXXX`), checked and renamed into
place, so a folder there is always a whole object that passed, with the
names it leaves undefined in `<library>.undefined`. It is checked against the game's exports
on every build, reused or not, from that list: what a game lends comes from
its own sources, which the key does not cover. A failed check removes the
copy beside the game, not the shared object.

Running the preprocessor costs a process start per source, which a virus
scanner makes slow on Windows. `tmp/pc/mod-build/.memo/<mod>-<digest>/`
holds memos (as ccache's direct mode): the key the preprocessor gave, with
the SHA-256 of every file it read. The folder is named by the settings, the
sources and the names of every file under `src/` (or the SDK's `include/`)
and the mod's directory, so a new file that would be included first also
misses; a memo whose files are all unchanged gives
the key with no process started. A memo is not written when a file it read
changed while the preprocessor ran, nor when it named a file that cannot be
found. It leads only to a key that has an object: when that object is
missing, the key is taken from the preprocessor again before building.

Since the key covers the compiler, builds with different compilers (llvm-mingw
on Windows and gcc under WSL, say) keep an object each, and either runs on
both systems; `./build-pc.sh` builds both games with one compiler and so
copies one object beside both. Each build removes staging folders a day old
(from a build that was stopped) and memo folders no build has used for 30
days; objects are a few hundred KB and stay. `tmp/pc/mod-build` can be
deleted at any time, and so can the
folders from before the key (`<mod>/`, `e1e2eded/`) and
`tmp/pc/mod-objects`, which nothing uses any more.

## 32-bit game executable (bring-up)

The user chose a 32-bit (ILP32) host build as the bring-up memory model on
2026-09-20; 64-bit is deferred.

```sh
python3 tools/pc/build_game32.py
tmp/pc/game32/memories-pc                       # exits 70 at the first stub
MEMORIES_STUB_TRACE=1 tmp/pc/game32/memories-pc # survey: stubs log and return
```

How it works:

- `src/pc/guest/image.c` maps 2 MiB at `0x80000000`, mirrors the same pages at
  `0xA0000000` and at physical `0x10000..0x200000` (hosts reserve the first
  64 KiB; 24-bit packet links use these addresses), maps the scratchpad at
  `0x9F800000`, and copies the user's PS-X EXE image to its load address.
  `0x9F800000` is the console's own second view of the scratchpad (KSEG0);
  the retail code uses `0x1F800000`, where an Android app has its Java heap.
  Game C writes a scratchpad address as `SCRATCHPAD_ADDR(0x1F8003C0)`
  (`src/types.h`): the literal itself for the console build (every unit
  preprocesses to the same tokens, so matching is unchanged), the `0x9F80xxxx`
  view natively. No game unit leaves a scratchpad variable undefined, so
  neither symbol script pins one; `build_game32.py`'s `host_address` would
  pin such a variable at the view. Every native path that takes a retail
  address translates it (`MEMORIES_SCRATCHPAD_VIEW`, `image.h`): the
  interpreter (`mips.c`) for its own loads and stores, the GTE loads and
  stores and the string routines; the GPU's address resolver (`resolve.c`),
  save states and the control channel's peek and poke. The words the
  interpreter hands to native code (arguments and results) are translated
  only where the retail view is not mapped (`Memories_ScratchpadRetailView`
  0, an Android app): which of them are pointers is not known, so an integer
  in that 1 KiB would be changed too. On the desktops, where both views
  reach the same page, they go over unchanged, as on master. `0x1F800000` is also mapped as a second
  view of the same page where the host allows it (Windows, Linux). Where it
  cannot be mapped and nothing holds it, a native access through it faults
  and takes the null-page register rebase onto `0x9F800000`, reported once
  per site. That redirect needs a fault: where something readable holds
  the range (an Android app's Java heap) an untranslated access would reach
  the holder, which is why the translation is explicit everywhere.
  `MEMORIES_TEST_HOLD_SCRATCHPAD=rw` or `none` (not in a release) holds a
  page there before the guest is mapped, read-write or with no access, and
  at exit says whether anything wrote the read-write page (smoke case
  `options-hold-scratchpad`; a Windows build has no such hook and skips
  it, as Windows maps the retail view itself). On Windows each
  view is a 64 KiB section view of which only the first page is accessible,
  so the I/O registers from `0x1F801000` still fault.
  Guest pointers are therefore host pointers, and structure layouts, packet
  words and the `ygo_types.h` size assertions hold unchanged. Linux only so
  far; Windows needs the equivalent `VirtualAlloc`/`MapViewOfFileEx` calls.
- The driver reads symbol addresses from `tmp/project-build/SLUS_014.11.elf`
  and writes a linker script pinning every data symbol that game C leaves
  undefined or tentative (`-fcommon`) to its retail address: 612 symbols.
  The pins are `HIDDEN(name = address)`: in a shared object (the Android
  build's `libmain.so`) bionic adds the load bias to a default-visibility
  absolute symbol; a hidden one is resolved at link time.
  Initialized data defined in C stays in host `.data`, which keeps function
  pointers in C tables native.
- Guest-image tables do hold MIPS function addresses (the text opcode
  handlers `D_80090F18[]`/`D_80090E64[]`, callbacks an overlay installs), and
  native code calls through them. Every unit the driver compiles (game,
  overlays, `src/pc`, the generated units, and the mods through
  `build_mod.py`) is built with `-mretpoline-external-thunk` (clang, Windows)
  or `-mindirect-branch=thunk-extern -mindirect-branch-register` (GCC,
  Linux), so each indirect call or jump loads its target into a register and
  goes through `__x86_indirect_thunk_<reg>` (`src/pc/guest/branch_thunks.c`).
  A target in guest memory (`0x80000000`, `0xA0000000`, the physical mirror)
  goes to the resolver in `image.c`: the native function of that address from
  the generated `Memories_FunctionMap`, or `Memories_MipsThunk` for an
  interpreted overlay (a KSEG1 or physical address is looked up as its KSEG0
  alias, as the console runs the same code there); one with no native
  function ends the game with a report instead of being jumped to. On
  Windows, a piece of the physical mirror that Windows holds is not guest
  RAM, and a target there is jumped to as it is. Any other target is jumped to after one
  `test`. The thunks keep every register (the target's too) and the stack as
  the caller left them. A module function that C calls by name
  (`func_8016AA6C`, name entry's entry point in the shared `0x80168000` bank,
  and 12 more) would be pinned to its guest address like the data, and a
  direct call is no indirect branch: the driver finds those names in the
  objects' pc-relative relocations and gives each a host stub instead
  (`guest_branches.c` in the build directory), which pushes the address and
  enters the same resolver (`Memories_GuestBranchDirect`), so the resident
  module's function is picked as before. A name that is also used as an
  address (whose value must stay the guest's) stops the build. This is the
  primary mechanism, and it needs nothing from the system: the game works
  without DEP. The fault of executing guest RAM (mapped without execute
  permission) is a second safety net, which works only where DEP is on; the
  game leaves the system's DEP policy as it is (see "Faults" in the Windows part). Before the
  thunks it was the only one, and a player with DEP off (Windows `AlwaysOff`)
  crashed on the title's Options: the handler at `0x80038b4c` ran its MIPS
  bytes as x86. `MEMORIES_TEST_EXEC_GUEST=1` maps guest RAM executable, as it
  is without DEP, on any machine: with it, only the thunks stand between a
  guest call and the MIPS bytes (builds that are not releases only; the smoke
  case `options-exec-guest` uses it). `pc_branch_thunks` (CTest) checks all seven
  thunks' register and stack contract. clang also turns switch jump tables
  into compare trees; GCC sends them through a thunk too.
- Undefined functions become stubs calling `Memories_Unimplemented`. Current
  link report (`tmp/pc/game32/link-report.json`): 80 SDK, 61 handwritten
  assembly, 8 renamed host-colliding names (file I/O, `exit`, `ccos`/`csin`).
  A definition under `src/pc/sdk/` or `src/pc/guest/` replaces its stub.
- `config/pc/host_symbol_renames.txt` renames game references that would
  otherwise bind to host libc with a different contract: `rand`/`srand` go to
  the exact game RNG, `setjmp`/`longjmp` to a six-word i386 version that fits
  the game's 48-byte Psy-Q `jmp_buf` at `0x800E9DC0`, and `open`/`read`/... to
  `Psx_*` so host libc internals never reach a game stub.
- GTE inline assembly: `src/psyq/inline_c.h` selects
  `src/pc/compat/inline_c_native.h` natively, backed by the software GTE in
  `src/pc/compat/gte.c` (all COP2 commands found in the retail executable:
  RTPS, RTPT, MVMVA, SQR, NCDS, NCCS, NCCT, NCLIP, AVSZ3/4, GPF, plus the
  remaining color commands). `pc_gte` holds hand-computed known answers;
  it has **not** been compared against hardware or an emulator yet.

### Guest-width pointers (G32, CALL32, PSXLONG)

Game declarations carry upstream's annotations for a native 64-bit build
(`src/port_ptr.h`, cherry-picked from memories-decomp #6623 and #6637, since
the port does not merge upstream): `T *G32 p` for a pointer the game stores
in memory (a structure member or a global pinned to a retail address),
`T *G32 *p` for a local that walks such storage, `CALL32(type, f)(args)` for
a call through a stored function pointer, and `PSXLONG` for the Psy-Q
32-bit `long`. On the console and in this 32-bit build all three expand to
what they replace, so the objects do not change. `make check-g32`
(`tools/project/check_g32.py`, run by the metadata and pc-build workflows)
rejects game code under `src/` without them; `src/pc`, the port's own host
code, is exempt. `TRANSLATED_G32` is `G32` only in the translated macOS build
and empty on Windows x64 and Android arm64, so the check does not count it as
`G32`: it fits only a global some declaration initializes, the port's own
table in native .data, and locals walking such a table. #301 put it on the pinned text command table
D_80090F18, and both 64-bit games crashed reading that table 8 bytes an entry
(fixed by #319). The check also rejects an object-like macro of `port_ptr.h`
it does not know where a declarator's name or type should be, which is how
`TRANSLATED_G32` hid D_80090F18 from it before.

### What runs (2026-09-20)

`./build-pc.sh run` opens a 960x720 window and boots from the user's disc
image: Konami logo, company screen, the intro FMV with its soundtrack, title
screen with music, main menu and the Options screen. Menu input and sound
effects work; Start skips the movie. NEW GAME runs name entry (a name, END,
YES, "Your duelist code has been recorded") and continues into the opening
story scene with its dialogue, Simon's "Run away" branch, and the 3D town map:
moving between locations and entering them works (checked: the palace, the
shrine to its right, the location below), the card shop menu, SAVE/LOAD and
BUILD DECK (both panes, moving cards, paging, leaving, and the card viewer on
Triangle: turn animation, art, name, level, attribute, type, guardian stars,
text, ATK/DEF, from either pane), and the post-LOAD menu with LIBRARY: the
722-card grid, crosshair and scrolling, the card view, and the 3D model view
(Square or Cross in the card view): the monster stands on the wireframe floor
and animates. Checked with Ryu-Kishin only; its colors have not been compared
with hardware. The Free Duel `0x80168000` module is integrated; its opponent
grid initializes from the save's unlock flags and accepts cursor input.
The duel's 3D battle presentation loads and renders both monster models, the
arena and camera sequence, then returns to the field. Per-monster MODEL
control modules are retail MIPS overlays with no C source, and by default
(2026-09-21) they run as they are; the shared WA effect bank runs as the
decomp's native C when the disc delivered the retail bytes, else as MIPS: see
[MIPS-only effects](#mips-only-effects) below. Every duel effect id and every
monster's own attack choreography therefore plays with its retail timing,
colors and particles.
Music tempo was checked by measurement: the retail `SetRCnt` (read from the
resident assembly) programs counter 2 as mode `0x248`, sysclk/8, so target
`0xE000` is 73.83 Hz; `MEMORIES_TRACE_FRAMES=1` reports 73.7-74.0 delivered
sequencer ticks/s and 59.9-60.0 VBlanks/s, and each tick runs eight sequence
steps with no other time source (`GetRCnt`'s value is discarded).
Audio has otherwise only been checked by signal level and waveform statistics from
`MEMORIES_DUMP_AUDIO`, not by ear or against hardware. Nothing here has been compared frame-by-frame against an
emulator yet; the screens were checked by eye from headless frame dumps.

The native mixer bus split was verified with `MEMORIES_TRACE_SPU=1`: title
music key-ons used only voices 0 through 19, while scripted main-menu cursor
moves keyed masks `0x100000`, `0x200000` and `0x400000` (voices 20 through
22). This agrees with `SD_VOICE_SLOT_FIRST_VOICE == 20` and the four-slot
allocator in `sound_effect_voices.c`; voice 23 is the fourth slot in the same
mask range. CD/XA remains a separate streamed input.

Input. Keyboard, mouse and controllers are all live at once and OR together
on port 1.

**Game > Controls...** opens the keyboard/controller editor: a resizable window
with a grouped binding table, the PlayStation pad picture, live input preview,
rebinding, saved profiles and explicit controller selection for either port. See [Controls](controls-menu.md). The table below lists factory defaults;
custom bindings are stored separately in `controls.txt`.

| PlayStation | Keyboard | Xbox controller | Mouse |
|---|---|---|---|
| D-pad | Arrow keys | D-pad, left stick | wheel = up/down tap |
| Cross | X | A | |
| Circle | S | B | right button |
| Square | Z | X | |
| Triangle | A | Y | middle button |
| L1 / R1 | Q / W | LB / RB | |
| L2 / R2 | E / R | LT / RT (past a third of travel) | |
| L3 / R3 | T / Y | stick clicks | |
| Start | Enter | Menu/Start | |
| Select | Right Shift | View/Back | |

**View > Japanese buttons (Circle confirms)** (`jp_buttons`,
`MEMORIES_JP_BUTTONS=1`; off by default) gives the Japanese release's layout:
Circle confirms and Cross cancels (Square confirms in both). Every button
check matched in both releases is the USA one with Cross and Circle
exchanged (the card viewer's close button is the one that is not), so the
port exchanges those two bits of the pad state the game reads, in
`run_vblank` (`libetc.c`, `platform/button_layout.h`), for both pads, and
changes no game code. It
applies from the next VBlank. What the player's keys and controllers press is
exchanged; the mouse (right button stays "back") and scripted input
(`MEMORIES_INPUT`, `MEMORIES_INPUT2`, written in the USA layout, so a
check's input means the same whatever the setting) are not. The memory card
slot menu reads the game's pad state, so it follows and its hints name the
buttons it takes. The deck slot screen (F6) reads the pad itself but
exchanges the same two bits, so it follows too, hints included. The Controls
and Mods windows read the keys and controllers themselves and keep their own
buttons. Mods: an
`INPUT` before-hook sees the controller's bits, as `host->pad` does; the
after-hook sees what the game gets ([mod API](mod-api-3.md)).

**View > Touch controls** (`touch_controls`, `MEMORIES_TOUCH_CONTROLS`: 0
Automatic, the default; 1 Show; 2 Hide) is an on-screen controller for touch
screens (phones, tablets, touch laptops) (`platform/touch_pad.c`), in one of
two styles, **View > Touch controls > Style** (`touch_style`,
`MEMORIES_TOUCH_STYLE`):

- **Game** (0, the default): a D-pad and the four face buttons at the
  middle of the left and right sides, L2/L1 and R1/R2 above them, SELECT
  and START below. It is drawn with the game's own pictures, cut off the
  disc from the boot package the game keeps in VRAM (`touch_pad_art.c`,
  `cards/disc_art.h`): the round Cross, Circle, Triangle and Square, START,
  the L1/L2/R1/R2 tabs and the boxed arrows (Left is Right's, turned
  round); SELECT is set in the game's text font. At Internal 2x and up
  the same buttons are drawn as shapes, in their colors
  (`touch_pad_large_art.c`), so they are sharp at any size; at the console's
  resolution they are the disc's pixels. A button let go is
  see-through; held, it is solid and a little smaller. **MENU**, in the
  game's font under L2/L1 (the D-pad below it), opens the menu bar's first
  menu as it is touched (`TouchPad_TakeMenu`, taken in the event pump): the
  way to the menus where the bar is hidden, as in fullscreen or on a phone.
  The D-pad and the face buttons take a touch two buttons from their
  middles.
- **Simple** (1): laid out as a handheld's: L2, L1 and SELECT down the top
  left corner and R2, R1 and START down the top right, each a frame 1.6
  buttons wide; the D-pad in the bottom left corner, its arrows in a ring
  3.2 buttons across, and the four face buttons in the bottom right, each
  ring taking a touch only inside what is drawn of it; the picture's middle
  is left clear, and on a phone the corners fall in the black bars beside
  the 4:3 picture. It is drawn in one grey scale (`touch_pad_simple_art.c`):
  frames and the face buttons' discs are dark with a light edge; the
  D-pad's arrows are solid triangles in dark discs inside a light ring; the
  face buttons' marks are outlines (triangle, circle, cross, square), with
  none of the PlayStation's colours. Everything is drawn (no picture of the
  game's), and each part is drawn whole into a layer first, so its edge,
  fill and mark fade together. L1/L2/R1/R2, SELECT and START are words in
  the game text's font (`overlay_text.h`). A column's frames take a touch
  between them by the nearer middle. **The top row**, three frames in the
  middle of the top edge, presses no pad button; each takes its tap as the
  finger lifts on it (so one brushing SPEED changes nothing, and a touch
  the system cancels, `TOUCH_FINGER_CANCEL`, taps nothing), in the event
  pump (`TouchPad_TakeMenu`, `TouchPad_TakeStates`, `TouchPad_TakeSpeed`):
  **MENU** (a cog) opens the menu bar's Game menu and **STATES** (a
  triangle pointing down) its File menu, Save state, Load state and the
  state slot (`Menu_OpenAt`); **SPEED** (two triangles and the speed, x1 to
  x4) steps Game speed through 100% to 400% a tap, back to 100% after 400%
  or from any other speed, and saves it as the menu does. A fourth,
  **EDIT** (`TouchPad_TakeCard`), opens the editor on the card on the
  screen while Game > Edit a card by clicking it is on; the Game style has
  it right of MENU ([in-game editor](in-game-editor.md)).

Either style is laid over the picture at **View > Touch controls >
Opacity** (`touch_opacity`, `MEMORIES_TOUCH_OPACITY`): 0, the default, is
the style's own (Game's 59%, as it always was; Simple's 25%); 25%, 50% or
75% from the menu, any 1-100 in the file; a button held is twice as solid.
Changing the style lets go of what the pad held. Automatic shows it once
the screen is touched (that touch presses nothing) and hides it when a key or
a controller button is pressed. Several fingers work at once; a finger that
lands on the pad stays the pad's while it slides (the D-pad goes by the angle
from its middle, so between two arrows presses both), and one that lands
elsewhere is the mouse SDL makes of it (the menu bar). It presses the button
it shows: its bits join the pad state beside the mouse's, which View >
Japanese buttons does not exchange, and a tap shorter than a frame counts
once. Hidden, it draws nothing and takes no touch. `MEMORIES_SDL_SCRIPT`'s
`tap:x:y`, `fdown:x:y` and `fup:x:y` put a finger there, which is how both
layouts and the top row were checked in a window.

**Edit touch layout** (View > Touch controls) moves and resizes the buttons
over the game, which pauses under it (its clock stops, and comes back as it
was). A finger on a button drags it, two pinch the selected one (the mouse's left
button is a finger too), and a row
placed where it covers the fewest buttons has **Done** (keep), **Cancel** (as it was when the
edit began), **Reset** (this style and orientation's own layout), **-** and
**+** (a step smaller or larger). Enter is Done, Escape or Android's Back is
Cancel, R resets, + and - resize. Each button, style and orientation keeps
one int (`TouchPad_LayoutWord`): 0 untouched, else 1 + cx (10 bits), cy (10
bits) and size (9 bits), cx and cy the middle in thousandths of the window's
width and height and the size a percent of the button's own (50 to 250). The
D-pad is one piece, and the face buttons' too (what takes a touch grows with
them); a place that another screen does not have is moved to the nearest one
on it. The words are kept as named settings,
`touch_<style>_<l|p>_<button>`, only for the ones set, read at the start and
written at Done. The edit is of one orientation: the window losing its
focus, being turned over or a menu opening ends it with Cancel.

While a menu, a notice or a bar drawn over the picture is up, the pad
steps aside (`TouchPad_Block`: it draws nothing, takes no touch and lets
go of what it held), so their rows and buttons are the finger's; it is
decided once per event pump, after all of its events, since SDL delivers a
tap as finger events and mouse events made of them. The mouse SDL makes of
a finger does not hover: its moves reach the menu only while the finger is
down (a drag), so its last place never keeps the bar shown, and a tap on
a menu's title at the top of the screen shows a hidden bar under it
(`Menu_BarItemAt`); a tap on the bar's empty part shows nothing, and the
menu does not take it (before, the bar showed for two frames and hid
again, issue #556). Where the window is always the whole screen
(`Platform_HasWindowModes` 0, an Android app) the
bar is drawn over the picture instead of pushing it down. Where the system
gives the density (Android), a button is 48 to 80 dp wide (13% of the
short side otherwise, and never above 16% of it; with Simple, nor so big
that the columns would reach the D-pad's ring: 6.4 buttons tall in all),
and SELECT, START, MENU and Simple's frames take a touch a button tall. The
save slot and deck slot menus, which the pad plays, keep between its
columns (and below Simple's top row) while it shows (`TouchPad_FreeSpan`,
`TouchPad_TopRowBottom`, `Menu_SetOverlayArea`); narrower than their one-row
layout, a slot's details go on lines under its name and the hints wrap
(`saves/flow_text.h`); the deck slot menu's messages break at spaces where
the box is narrower than them (`centred_words`, `deck_menu.c`); the text
gets smaller only when even that does not fit.

The mods' overlays (`MemoriesMod.overlay`) are drawn under the pad while it
shows: `draw_overlay` (`sdl.c`) calls `Hud_DrawMods` first, then
`TouchPadArt_Draw`, then `Hud_Draw` (which leaves the mods out that frame
and still counts their rectangle in `Hud_Bounds`) and `Menu_Draw`. A mod's
full-screen panel (a drop list on Triangle, say) used to cover the pad, so
the player could not see where to tap; the pad's touches always reached it
(`TouchPad_Finger` runs in the event pump, and mods take no touch). So,
with the pad, the order from the bottom is: picture, mods, pad, then the
HUD (frame rate, fusion helper, rank meter, Free Duel progress, title
text) with the save/deck slot menus over it, and the menu bar (over the
HUD while a menu is open or the full statistics show, under it otherwise,
as before). Without the pad (`TouchPad_Shown` 0: a desktop unless View >
Touch controls is Show, or Automatic after a touch on a touch screen) the
mods keep their place in `Hud_Draw`,
over the HUD and under the slot menus: window shots of the 32-bit build
with a full-screen test overlay at the title (`MEMORIES_WINDOW_SHOT`,
deterministic, stepped by `yfm_control.py`) are byte-identical to
origin/master's with the HUD off, and differ only in the frame-rate digits
with `MEMORIES_SHOW_HUD=1` (the mod over the box, as before). The x11
backend has no touch pad and is unchanged.

**Touch pad's free span (proposed, not done).** `TouchPad_FreeSpan(&left,
&right)` gives the columns between the pad's two sides, which the save and
deck slot menus keep to (`Menu_SetOverlayArea`). A mod has no such call,
so its panel either spans the pad (now under it, the buttons see-through
over it) or guesses. A host entry at the end of `MemoriesModHost` (a new
API number), `overlay_free_span(host, &left, &right)`, valid inside the
overlay callback and giving the whole width when the pad is hidden, would
let a mod lay out between the pad's columns. The pad showing, hiding or
moving already recomposes the overlay (`menu_dirty`), which runs every
overlay callback again, so the span read there is always current; only a
mod that keeps a layout worked out outside the callback would need to
watch it.

Esc quits (it closes an open menu first): it is the default key of Game >
Controls' **Exit game**. With **File > Confirm before quitting** on (the
default) it asks "Quit the game?" first: Quit or Keep playing, Keep playing
focused and last, so Enter and Escape stay in the game. Closing the window
(its button, Alt+F4) and File > Exit ask the same (`quit_prompt.c`); with the
setting off all three quit at once. Every shortcut below is a row of Game > Controls' **Game** list, like
Exit game: the keys named are the defaults, each can be rebound, cleared or
given a controller button too, and the File, Debug and Game menus show the
key bound now ([Controls](controls-menu.md), `host_actions.c`). F1, F2 and F4
select those state slots, F5 saves, and F7 loads; State slot 3 has no key by
default (F3 cycles the debug HUD) and is selectable from File. F6 opens the
deck slots. F11 or Alt+Enter (the main Enter or the keypad's) switches between
the window and desktop fullscreen and saves `fullscreen`; in fullscreen Esc
first returns to the window. Alt+Enter, F10 and Esc's own uses stay fixed
(the Controls window lists them under Fixed keys). The Enter pressed under
Alt stops there, so it never presses Start, and Alt is a reserved modifier
no binding can use. While a menu or a notice is open it takes the keys
first, Alt+Enter included. Fullscreen is SDL only: the X11 backend has a
fixed window (`Platform_HasWindowModes` is 0 there).

The keypad's + and - (Volume up and Volume down) raise and lower the master
volume by 5 (0-100, repeating while held), which is the Audio menu's Master
slider and the saved `master_volume`; M's mute stays on or off as it was, so
a change while muted is heard when M unmutes. There is no on-screen notice:
an open Audio menu shows the slider move, and `MEMORIES_TRACE=menu` logs each
step. Binding a keypad key to a pad button takes it off the volume, as any
move of a key between rows does. Both backends (SDL and X11). Controllers
(`platform/gamepad_evdev.c`) are read through evdev, which names controls by
meaning, so the one table covers Xbox pads on xpad, xone and xpadneo and most
other pads. `/dev/input` is rescanned about once a second while a port is
free: plugging in mid-game works, and unplugging frees the port. The first
controller shares port 1 with the keyboard; a second becomes port 2, which
otherwise reports "no pad" as before. `MEMORIES_NO_GAMEPAD=1` turns the scan
off. Checked with a virtual Xbox 360 pad made through uinput (hat, stick,
A, RT, removal); not yet with physical hardware. The account needs read access
to the pad's `/dev/input/event*` node, which desktop logins get by default.

Environment switches: `MEMORIES_DISC` (the raw MODE2/2352 image; without it
the first `.bin` of the USA disc is taken from `game/` beside the executable,
the executable's own folder, `game/` in the user directory, then `game/` in
the current directory), `MEMORIES_SCALE` (1-8, default 4, which puts the 320x240
picture on screen at 1280x960), `MEMORIES_VOLUME` (0-100, overrides the
stored volume and applies headless too), `MEMORIES_SETTINGS` (another
settings file), `MEMORIES_HEADLESS=1`,
`MEMORIES_DUMP_FRAME=N` with `MEMORIES_DUMP_PATH` and optional
`MEMORIES_DUMP_VRAM=1` (write frame N as PPM and exit),
`MEMORIES_DUMP_FRAMES=<first>:<step>:<count>` (frames first, first + step,
... as PPMs, `MEMORIES_DUMP_PATH` a printf pattern of the frame number such
as `/tmp/x/f%05d.ppm`, and exit after the last; selects the virtual clock as
`MEMORIES_DUMP_FRAME` does),
`MEMORIES_DETERMINISTIC=1` (the virtual clock for the whole run, headless
or in a window, with no frame dump needed: two runs with the same input
give the same frames; in a window the frames are shown at the game speed
and pause and frame step work, headless runs flat out; see
[Agent control](agent-control.md). `MEMORIES_HEADLESS` with
`MEMORIES_DUMP_FRAME` and `MEMORIES_SPEED=-1` still selects it too),
`MEMORIES_RECORD=path` (the pad bits of every VBlank, a frame hash at
every frame and, with `MEMORIES_RECORD_STATES=N`, a state every N VBlanks,
as text; `src/pc/debug/recorder.h`; `MEMORIES_REPLAY_PACK_HOLD_MS` and
`MEMORIES_REPLAY_PACK_WAIT_MS` are the tests' knobs for the pack thread, see
[replays](replays.md)), `MEMORIES_PLAY=path` (play such a
file back instead of the live pads, ending the game at its end; a
`.yfmreplay` is played as File > Play replay... plays it,
[replays](replays.md); either turns the virtual clock and the stepped
mixer on; replays
are made and checked with `tools/pc/replay.py`, and `python3
tools/pc/replay.py run` checks those in `tests/pc/replays/` before a PR,
like `smoke.py`: a local gate, since CI has no disc),
`MEMORIES_CONTROL=<port>` (a control channel on 127.0.0.1:<port>: the
game waits at its first frame for a client, which steps it, holds pad
buttons, reads and writes guest memory, takes pictures and save states;
it waits `MEMORIES_CONTROL_WAIT` seconds for one, 10 unset, -1 for good;
`tools/pc/yfm_control.py` is the client, the commands are in
[Agent control](agent-control.md)),
`MEMORIES_WINDOW_SHOT=N` (save the window as shown at frame N, as the
screenshot key does, into `MEMORIES_SCREENSHOT_DIR` or the user folder),
`MEMORIES_SCALE_AT=N:S` (change the internal resolution to S at frame N, as
the View menu would), `MEMORIES_RESTART_ENV="NAME=value;NAME=;..."` (the
environment a restart of the game, `Platform_RestartGame`, starts the next
one with, an empty value removing the name, so a check can drive the game
past the restart instead of replaying its `MEMORIES_INPUT`; applied by the
game itself, so on Windows only with `MEMORIES_NO_MONITOR=1`),
`MEMORIES_MODE_AT=N:M[,N:M...]` (from frame N on, the
next main mode a screen publishes becomes M, `main_modes.h`; M 0 is the
game's debug menu, reached with the options case's input; see
`notes/image-remaster.md`),
`MEMORIES_INPUT="700:0008,706:0000"` (scripted pad bits from a frame on;
`MEMORIES_INPUT2` the same for the second pad, which then counts as
connected: two-player trades and duels),
`MEMORIES_DEBUG_CHEST=N` (N of every card in the trunk),
`MEMORIES_DEBUG_DECK="723-762"` (the deck, as ids and ranges repeated to
forty) and `MEMORIES_DEBUG_STARCHIPS=N` (the balance, as Set StarChips puts
it, capped at 999999 or a mod's `limits`), all once a save is live
([More cards](more-cards.md)),
`MEMORIES_NO_AUDIO=1`, `MEMORIES_DUMP_AUDIO=path` (raw s16le stereo 44.1 kHz
instead of a device), `MEMORIES_DUMP_REVERB=path` (with the reverb on, each
frame's reverb input and output as four s16le words, and `path.txt` the mode,
depth and enable changes by frame; see [Reverb](#reverb)),
`MEMORIES_TEST_EXEC_GUEST=1` (guest RAM mapped executable, as without DEP,
to check that the branch thunks carry every guest call; see "How it works";
not in release builds),
and `MEMORIES_STUB_TRACE=1`. Traces on stderr: `MEMORIES_TRACE_SPU=1` (every
`SpuSetKeyOnWithAttr`), `MEMORIES_TRACE_INPUT=1` (scripted pad changes with
frame and VBlank numbers; script frames are presented frames, which run
behind VBlanks during loads and the movie), `MEMORIES_TRACE_FRAMES=1`
(per-frame game/present/rasterizer time and missed VBlanks) and
`MEMORIES_TRACE_DISC=1` (each sector's destination),
`MEMORIES_TRACE_MEMCARD=1` (card checks, completed commands and directory
entries), and
`MEMORIES_TRACE_MENU=1` (menu-bar clicks) and
`MEMORIES_TRACE_MODEL_MODULES=1` (MODEL bridge commands) and
`MEMORIES_TRACE_DUEL_EFFECTS=1` (WA effect requests and payloads). Without an audio device
(or headless) a silent sink still runs the SPU: the sound driver reads
voice status and envelopes, and only the mixer drains the CD/XA input (a
full ring drops the decoded sectors' samples; the disc service does not
wait for room). The sink is a thread that mixes 256 frames every 5.8 ms of
real time, except under `MEMORIES_DETERMINISTIC=1` (not on Android): there
the game thread mixes 44.1 frames at each 1 ms step of the virtual clock,
before the step's tick runs the sound driver (a step the interrupt clock's
handler takes only owes its frames, mixed at the next step on the game
thread), and writes
`MEMORIES_DUMP_AUDIO` from there, so the dump is as long as the game's
virtual time. The thread mixed as much as real time allowed while the game
ran flat out, so a voice finished its release at another game instant in
each run and the driver reused its note records in another order: two
lockstep runs differed in up to a few hundred bytes of the driver's memory.
The fraction of a frame still owed is saved in the state
(`platform-mixer`).

Key-on and key-off requests are applied by the mixer at its next 256-frame
period (5.8 ms; 1 ms when the game thread mixes), but the hardware answered
`SpuGetKeyStatus` and `SpuGetVoiceEnvelope` at once, and the sound driver
relies on that: it picks
a free SFX voice by envelope 0 and spins on status after a key-off. So both
reads answer from the request (`keyed_mask`; a pending key-on reads as full
attack), not from the mixer. Before that, two sounds keyed within one mix
period could land on the same voice and the first never played, which
showed as missing sound effects at 200% and above; `MEMORIES_TRACE=spu`
logs "replaces a key-on not yet mixed" whenever it still happens.

### Reverb

Every one of the game's 60 songs turns the SPU's reverb on: the sequence sets
its mode at tick 4 and its depth at tick 6 through NRPNs (`func_8004ACE4`;
Studio C in 41 songs, Studio B in 12, Hall in 4, Space in 3; depth controller
30-75, 23-59 %), and CC 91 or the instrument's flag routes the music voices
(0-19) to it (`func_8004ADE8`). Sound effects and CD/XA stay dry. The port
mixed none of it until the reverb unit (`src/pc/audio/spu_reverb.c`), which
is psx-spx's "SPU Reverb Formula" with its 39-tap half-rate resampling FIR.

- **LIBSPU** (`sdk/libspu.c`) keeps the retail library's state:
  `SpuSetReverbModeParam` and `SpuSetReverbModeType` as `func_80075DE0` and
  `func_80077FF0` do them. Setting a mode loads its preset and work area and
  zeroes both depths, whatever the same call asks for (so the start-up's
  "Studio A at full depth" is Studio A at depth 0); Echo and Delay take the
  delay time and feedback. The presets and work-area bases are the exe's
  `D_80093148` and `D_80093118`, copied; `pc_spu_reverb_exe` compares them
  with the disc's exe, and `pc_spu_reverb` with psx-spx's tables: all ten
  match, but mode 0, whose addresses are 0 in the exe and 1 in psx-spx's
  "Reverb off". The getters answer as before.
- **The mixer** (`audio/spu.c`) sums the voices in the reverb mask after
  their volumes into the unit, frame by frame, and adds its output to the
  music bus before the bus and master volumes. A mod's music mute drops the
  send and the tail dies away. What LIBSPU sets reaches the mixer as single
  words it takes up at its next call (the setters run in the interrupt
  handlers; on a device the mixer is another thread), and a call of any size
  carries the half-rate phase, the filters' histories and the buffer address
  on, so 1-, 44-, 45- and 256-frame calls give one stream.
- **The work area** is the unit's own, not sound RAM, and it is zeroed when a
  mode is set. That differs from the console on purpose: the game never
  clears its work area (`SPU_REV_MODE_CLEAR_WA`), and each song's sample
  bank ends at or just below its mode's work area, so on hardware a song may
  start with a moment of the last song's tail or of stale memory.
- **Save states:** the chunks `spu-reverb` (the unit, its work area and the
  staged words) and `libspu-reverb` (the library's mode, delay, feedback and
  depth), apart from `spu` and `libspu`, whose layouts are unchanged. A
  state from before them has neither; the load then resets the unit and
  sets the mode and depth the sound driver cached for the song
  (`D_8009B458` +0x844 and +0x845, `libspu_driver.c`), and says so on
  stderr. That cache is not cleared at a song change, so a state saved
  between two songs comes back with the previous song's reverb until the
  next song sets its own. That covers the desktop builds. On the translated
  arm64 builds (Android, macOS arm64) a state from before the reverb is
  refused instead ("invalid ARM64 region layout"), since the reverb adds
  native globals and the region table checks every one, as it does for any
  build that adds some. The chunk carries the whole work area, about 98 KB a
  state, even with the reverb off.
- **Audio > Reverb** (`audio_reverb`, `MEMORIES_AUDIO_REVERB`) turns it off:
  the mixer then skips the unit altogether, and the output is byte for byte
  the port's before it (`MEMORIES_DUMP_AUDIO` of a replay matches master's).
  Turned back on, it starts from silence.

Where psx-spx leaves a choice open, `spu_reverb.h` says what is done
(rounding, where values saturate, the all-pass stage's second read, which
frames run a step, the master enable). A second model, written in Python
from psx-spx's text and a statement of those choices by another agent that
never saw this C, gives the same samples for ten seconds of every mode's impulse response and for a
song's reverb input dumped with `MEMORIES_DUMP_REVERB`. Neither has been
compared with a console or an emulator recording yet, so the choices
themselves are unchecked: the two agree on the code, not on the hardware.

Measured from the impulse responses at full depth (time from the loudest
50 ms to 60 dB below it; output energy over input energy): Room 0.95 s,
-5.0 dB; Studio A 1.15 s, -0.5 dB; Studio B 1.35 s, -2.1 dB; Studio C
2.95 s, -1.4 dB; Hall 2.45 s, -3.4 dB; Space 5.1 s, +0.2 dB; Pipe 1.55 s,
+4.1 dB; Echo repeats for about 9 s and Delay is one echo at 0.7 s. The
songs' depths (23-59 %) scale that by -12.7 to -4.6 dB. The integer
rounding (floor) leaves a few modes a DC level of 1-2 LSB once the tail has
died; it is far below hearing. Cost: Spu_Mix with 16 looping voices rose
from 178 to 228 ns a frame on this PC's i686 build (+28 %); off, 190 ns
(the loop is inlined twice, with the reverb and without). Galaxy A22
(simpleperf cpu-clock, a duel with its music, 30 s, 2026-11-25):
the mixer 3.7-3.9 % of the app on master (`Spu_Mix`; audio thread
4.2-4.5 %); with the reverb 6.0 % (`Spu_Mix` 3.2, `SpuReverb_Frame` with
the step inlined into it 1.8-1.9, and `envelope` 0.6 and `decode_block`
0.4, which the loop's second copy no longer inlines; audio thread
6.5-6.6 %), about +2.2 points; off, 4.3 % (audio thread 4.9 %, one run).
No VBlank missed in any of the runs, and the audio callbacks found the
stream as often empty as on master. It is on by default on Android too.

### MIPS-only effects

Two kinds of duel code were loaded as MIPS bytes from the archives:

- the shared WA effect bank (native C since 2026-09-30, below) that every duel package copies to `0x80146000`,
  entered at `0x801462B0` with an effect id: fusion (1), battle damage (2),
  destruction (3), the magic, trap, ritual, terrain and field effects up to
  id 23;
- the per-monster MODEL control modules the loader swaps into
  `0x8013A000`/`0x8013B000` (slot A) and `0x8017A000`/`0x8017B000` (slot B)
  with each monster: a primary module (`return 2` in all but ten records,
  and the disc calls only those ten's) and a variant module holding that
  monster's attack choreography and impact particles. MODEL.MRG has 621
  records and 1,181 distinct variant modules.

Translating those one by one was the earlier plan; the default now runs the
loaded bytes through the interpreter in `src/pc/guest/mips.c` (integer MIPS I
plus COP2 through the software GTE), which bridges every call that leaves an
overlay to the native function of that address. A code-following scan of the
WA bank and all 1,181 variant modules (`tmp/`, 2026-09-21) found only
instructions the interpreter has, no GTE opcodes, and 26 SDK routines the
resident C never references (`GetTPage`, `SetPolyFT4`, `RotMatrixX`,
`gteMIMefunc`, `catan`, `GsGetLs`, ...); those are ported in
`src/pc/sdk/libgte_extra.c` from the resident assembly so they enter the
function map. Calls the other way (a native routine reaching a callback an
effect installed) go through the branch thunks (or, as the second net, the
guest-call fault handler) into the interpreter. Interpreted code runs on its
own stack mapped at `0x9FF00000`, negative like every console address, and
nests through native calls.

A bridged call forwards a0-a3 and eight stack words (sp+16 to sp+44). The
one native callee that takes more is `Model_QueueTintRequestForParts`
(0x80058838), whose part list ends at the first negative word: 140 call
sites in the variant modules, 90 of them passing parts 1 to 18 (24 words,
up to sp+92) and 10 a list read from a table (13 words). `call_native`
hands the list over where the module stored it on the guest stack
(`Model_QueueTintRequestForPartList`); before, the walk ran past the
forwarded words into the host frame: Master & Expert's attack (command 9 of
the shared variant module 0x2F0) asked for parts 1-18 and got 1-7. A scan
of MODEL, WA and SU found no other variadic callee: `printf` is handled in
`call_native` itself, and `FntPrint`, `sprintf` and
`Model_SetSlotProperties` are never called from them.
`tests/pc/mips_varargs_test.c` runs such a call through the interpreter.

Retail module code reads stack words it never wrote, as on the console,
where they hold what earlier code left at that depth. Variant module 128
(record 330, slot A; 258 in slot B) sets only the colour bytes of the two
`CVECTOR`s it hands `Model_QueueTintRequestForParts` (`0x8013B474`-`0x8013B4D4`:
`lbu` of `sp+0x3BB` and `sp+0x3C3`; `Model_QueueTintRequestForParts`
overwrites the start colour's fourth byte with the draw mode, and nothing
reads the end colour's, so neither shows); it also reads the corners of a `POLY_FT4` that only `SetPolyFT4` touched
(`sp+0x80`/`0x82`, `0x8013C0AC`) for a `ratan2`. Those are the only reads
whose values differed between the two histories below (an instrumented
interpreter, 2026-11-02). The bridge forwards eight stack words to every
native call, written or not; every callee that got an unwritten one in those
battles takes fewer parameters than that word's place, so it is not among
them. On the console the words are game RAM and a
save state holds them; the port's interpreted code runs on its own stack, and
since "Port: save states carry the interpreter's stack" a state holds it too
(chunk `mips-stack`, all 256 KiB; the translated build already kept it with
its mappings). Before, a battle started from a state looked different after
other battles in the same game: record 330's second-star battle drew other
sparks from 679 frames in after record 320's (the model oracle;
`tests/pc/replays/state-load-mips-stack`). A state from before the chunk
clears the stack. Within one game the words still hold what earlier
interpreted modules left (the console's would hold what its native code
left, which the port's native frames on the host stack cannot give).
`tests/pc/mips_stack_test.c` checks the stack the states carry is the one
the interpreter runs on.

Checked from `slot1.state`: the AI's attack (card clash, damage lettering,
burn destruction: ids 2 and 3), the player's attack committed with Square
(the 3D battle: arena, both monsters, the variant module's setup command and
70 update frames with its sparkle burst, then the return to the field) and
effect 11, with no interpreter failures. The pad word the game reads is
byte-swapped relative to the raw pad, so in `duel_scene_field_actions.c`
`0xC0` is Cross or Square: either starts an attack, Square commits the
target with the 3D presentation (`D_8009B229 = 1`), Cross without it.

**The effect bank in native C.** Upstream matched the whole North American
bank (85/85 functions, #6691), and its C is linked in as the `duel_effects`
module (`src/overlays/duel_effects/`, bank `0x80146000`, identifier word
`0x18`; `tools/pc/build_game32.py`). `Memories_DuelEffectControl`
(`src/pc/overlays/duel_effects.c`, the function map's entry for
`0x801462B0`) calls the decomp's dispatcher instead of interpreting, under
one rule: **the native C runs only for the retail bytes.** A disc delivery
that writes the bank's first word (`0x80146000`, a new copy of it) marks it
pending; the next effect call
hashes all `0x16000` bytes (SHA-256, before the bank has written its own
variables) and compares them with the image `config/slus_01411/overlays.json`
records (`baa203b9...`, the same at all seven WA_MRG copies). A mod or disc
patch that changed any byte, code or tables, gets the delivered bank
interpreted as before (`src/pc/guest/retail_image.c`). `MEMORIES_TRACE=mods`
logs each verdict (`duel_effects: retail bytes ... native C` or `changed
bytes ... interpreter`); save states carry it (chunk `retail-images`), and a
state from before the check, whose bank can no longer be hashed, gets the
interpreter until the next duel package. The bank's functions are kept out of
`Memories_FunctionMap` (`GATED_MODULES`), so nothing else can reach the native
C for a modded image. Only the NA executable runs here, so the regional
banks (French matched 85/85, Spanish 84/85, European and Japanese 80/85
upstream) are never loaded; the language packs take only text from PAL discs.

Switches: `MEMORIES_DUEL_EFFECTS=interpreter` interprets the bank even when it
is retail (the reference for comparisons); `MEMORIES_DUEL_EFFECTS=skip`
(called `native` before the bank ran as native C; `native` now means the
default) restores the bring-up behaviour
(ids 1-3 interpreted, others complete at once); `MEMORIES_FRAME_HASHES=<file>`
writes a hash of VRAM per presented frame for comparing two runs;
`MEMORIES_MODEL_MODULES=interpreter` interprets every battle model module
even one native C stands in for (the reference, as the duel effects'
switch);
`MEMORIES_MODEL_MODULES=spark` puts the resident spark burst in place of
every monster's module (it was called `native`; `native` now means the
default, as for the duel effects: the decomp's C for the shapes the gate
table ports, the interpreter for the rest; any other value is the default
too, and says so once on stderr);
an effect or module the interpreter cannot run is reported once on stderr
and falls back the same way. `MEMORIES_TRACE=model` logs every call
of a model module with the module's identifier, its slot and what ran it
(`variant slot=0 command=1 module 418 in A: native`, or `interpreter` or
`stand-in`; `slot=` is the active model, `D_8009AFA0`); with
`MEMORIES_TRACE=mods` each slot logs once, when its module's code changes,
whether it is the retail code of a native shape (`model variant module 418
in slot A: retail code, native C`) or what else (`the disc's code, interpreted
until the port has its C`, or a mod's: `the disc's code with other tables`,
`changed code`, `code no disc module has`; `model_module_class.h`).
`MEMORIES_TRACE_MIPS_PRINTF=1` prints the
modules' own `printf` format strings.

**The model modules in native C** (the gate, `src/pc/overlays/model_modules.c`).
Upstream matched every variant module (2,362 distinct images, #8531); the
port links the decomp's C for the shapes `config/pc/model_gate.csv` lists
as `native` and interprets the rest. A **shape** is a code layout: the
first word of the slot A image names one (418 is one; slot B's image of the
same code is linked at `0x8017B000` and its first word is 568), and the disc
has 324 of them, 183 on more than one image. A row has the shape, its
`backend` (`native`; `interpret`, the default of a shape not ported yet;
`keep`, a shape that must stay interpreted, with the reason in its note;
none is left), its `span`, the SHA-256 of the first `span` bytes of each
slot's image, and the images and identifiers it was written from, the
decomp's `data_start` and, for a module made of the C of two headers, the
`sources` (header numbers separated by `;`; empty: the shape's own).
`span` is where the hash stops. **By default it is the data start** (where the
decomp's layout starts the module's data): the hash then covers code and
constants only, so a mod that changes a model's tables or textures
(`MODEL.MRG` data, #398/#399) still runs the C, and one that changes the
code is interpreted. **A batch widens it** to cover any word of the slot's
data that the C divides by, takes a remainder by, or indexes with: the
interpreter survives a zero divisor (`divu` leaves lo = `0xFFFFFFFF`,
`break 7` is a no-op) where native C faults on x86 (and gives 0 on arm64),
so a mod that zeroed such a word must get the interpreter. The batch's
reviewer greps the shape's C for `/`, `%` and `[` on values derived from the
slot, and the row's note says which words the widening covers. `check --disc`
fails when the images of a row differ anywhere inside its span, and
`problems` when a span is wider than the data start with no note. The rows
are written from the disc by `tools/pc/model_gate.py update --disc` (never by
hand; only `backend`, `note`, `data_start`, `sources`, `command_table` and a
native or kept row's `span` are kept from the row), which also writes the
table the game is built with, `src/pc/overlays/model_gate_table.inc`;
`check` verifies the table, that file and the address sections against each other, and
against the disc with `--disc` (the images of a shape must agree over its
span; the report says how far beyond it they agree). Shape 418 is the
example of a widened span: its data start is `0x396C`, but
`variant418_bands.c`, `variant418_sheet.c` and `variant418_quad.c` divide by
the timing words of the attack's config entry (`+0x28..+0x3C` of the entry at
`D_8013E96C + 0xFC + cmd * 0x44`), so its span is `0x3F60`, the common prefix
of its 11 (slot A) and 12 (slot B) retail images: a mod that changes
those 1,524 bytes runs the interpreter, and one that changes anything after
them (the model's tables and textures) still runs the C.

**A table picked with `command % 100`.** Shapes 72, 104, 118 to 121, 156
and 164 pick their entry with `D_...[command % 100]`, and the hundreds digit
is another attack's number. Their retail commands reach 100 to 303, which made
the scan count 100 entries or more past what their images share, where only
the entries below 100 are ever read. The `command_table` ends in `mod100`
(after the four numbers, never with an `indexN`: the updates of an index row
compare the stored command itself), the header's `modulus` field carries it
(`MODEL_GATE_ROW` and `MODEL_PRIMARY_ROW` have the same fields), and
`ModelGate_CommandCoveredModulo` covers a setup whose `command % 100` entry is
in the table. Each row covers the entries its images share, which hold every
entry retail picks (72 has 13 and uses all but 0, 2, 3 and 11; 119 has 12 and
uses all but 5 to 7),
and every covered entry's divisors are nonzero in every image, the unused ones
too. Shape 72's entries keep its grid to 8 columns of its parts and at least
2 rows (it divides by rows - 1), so at most 72 of its 192 points and 16 of its 24
rows.

**Code the linker left behind.** Shapes 402 and 668 each have one image with
a `c` file the others lack after their data: one slot B image of 402 has
`variant552_strand`, one slot A image of 668 `variant685_rings`. Nothing in
those images reaches it from outside it, at any of its addresses (no `j` or
`jal` into it, no word holding one, no `addiu`/`ori` of one's low half after a
`lui`), so the shared C stands in for
every image: `model_gate_port.py`'s rule 7 takes the shortest layout when the
others add only such files, and checks the disc for it. 402's setup also keeps
its entry as `(T *)D_8013CD44 + command`, a form `command_sites` now counts
(`COMMAND_CAST`), so `check` holds a row to it as to `D_...[command]`.

**The primary modules in native C.** A record's primary module is `return 2`
in all but ten records (8, 116, 141, 150, 167, 320, 344, 366, 607 and 615,
models 8 to 715), and the disc calls only those ten's: the oracle's
battles over every record call no other. They are five shapes of upstream's
`spanish_model_primary` C (every region's): `copy` (first word 38 in slot A,
two records), `effect` (39, five records), `primary62` (45), `primary63`
(46) and `primary64` (47). `config/pc/model_primary_gate.csv` is their
table, with the variants' columns, and `model_primary_gate_table.inc`
(`MODEL_PRIMARY_ROW`, `MODEL_GATE_ROW`'s fields) what the game is
built with; `model_gate.py port --primary` copies their C, `update --disc`
writes their rows from the disc (`read_primary_shapes`), `check` holds them
as it holds the variants'. `model_modules.c` gates them as the variants, with
a verdict per slot of their own:
- `copy` and `effect` share their code over several records and differ in
  their data. Their spans end at their tables' last entries (`0x148`,
  `0x10C`), which every image shares.
- `effect` picks its entry with `command % 100` (and waits for the animation
  `command / 100 + 3`): its `command_table` ends in `mod100`, and
  `ModelGate_CommandCoveredModulo` covers a setup whose entry is in the table.
  The retail commands are 0, 1, 101 and 102.
- `primary62`, `primary63` and `primary64` have one image each, hashed whole
  (the textures they upload are described inside the module). Their tables
  have one entry the commands may pick: `primary63`'s second is zeros, a
  divisor of 0.

A `return 2` primary, which the disc never calls, a mod's record may: two
word compares per call give it `native_primary`, which returns 2 as it would,
and `model_module_class.c` counts it as the disc's.

**What the disc's modules are, for a mod's.** `update --disc` also writes
`config/pc/model_retail.csv` (and `write` its table,
`src/pc/overlays/model_retail_table.inc`):
- `code` rows: each shape's code in each slot, the SHA-256 of its first
  bytes. For a native row the first min(`data_start`, `span`) bytes; for
  any other row its span, the code its images share (the row's own hash);
- `primary` rows: the same for the primary shapes
  (`config/pc/model_primary_gate.csv`, below).

`check` holds the list to the table without the disc (one code row per slot
of each shape, with the row's identifier and size, and a non-native row's
own hash) and, with `--disc`, to the disc.
`src/pc/overlays/model_module_class.c` uses it to tell a module from the
disc's:
- native C;
- the disc's code of a shape the port still interprets, whatever data
  follows it (the port's to port, not the mod's);
- or a mod's MIPS:
  - the code of a native shape with other bytes between `data_start` and
    the span, which the C reads (`TABLES`);
  - other code (`CODE`);
  - a first word no disc module of the slot has (`NEW`). The mods' loader checks every module a mod brings
(`models`) or changes (`MODEL.MRG` data over a record's sectors 180 to 223),
and warns in the Mods window ([Attack code: C, not
MIPS](modding.md#attack-code-c-not-mips)). The battle's verdict log says the
same. `tests/pc/model_module_class_test.c` checks it against the disc
(`MEMORIES_DISC`): no disc record has a mod's MIPS, and one byte changed past
the span, in the tables, in the code or in the first word is told as such.

**A span may end inside a word.** The bytes right after a module's last
table can differ per record, so the word that holds a table's last bytes may
not be common to the images. The last entry ends at its stride (the C
element's sizeof), so `model_gate_scan.py` stops the span at that byte (or
past it, where a read takes more bytes than the member it starts at: the
scan keeps each table read's width) and
rounds it up to a whole word only when the images agree over the word;
`check --disc` compares the images byte by byte (`Shape.common(slot, 1)`);
and `model_modules.c` hashes `span` bytes and keeps the verdict's words
rounded up, so a module that differs only past the span in that word is
hashed again, and passes. Shape 60's command table (5 entries of `0x16` from
`0xC44`) ends at `0xCB2`, where its slot B images start to differ: its span
is `0xCB2`.

**The command is an index too, and the caller chooses it.** The setup of a
variant module is called with a word of the record `% 1000`
(`model_control.c`, `model_load_step.c`), which a MODEL.MRG mod controls, and
418's setup takes `D_8013E96C + 0xFC + command * 0x44` as its config entry
without a bound. The retail table has 18 entries (commands 0 to 17, ending
at `0x3F30`, inside the span). A native row therefore has a `command_table`
(`table:stride:count:field[:indexN]`, or `none` when its C takes no command
index; for 418 `0x3A68:0x44:18:0x1B74`): `problems` fails when the entries are
not inside the span, and `model_modules.c` sends to the interpreter a setup
whose command is `>= count` and any update whose entry (the work area's word
at `field`, which the setup left) is not one of the `count` entries. The
setup leaves it in one of two forms. **A pointer** (no fifth part):
`work->config = &D_...[command]`, and the update's word must point at an entry
of `stride` bytes from `table`. **An index** (`index8`, `index16`, `index32`):
`work->command = command`, which every update then indexes the table with
(`D_8013C800[work->command]`), so there is no pointer to check; `field` is the
offset of that member and the suffix is its type's width (take both from the
record layout of the state struct, `clang -Xclang -fdump-record-layouts`),
and the update's index, zero-extended, must be `< count`. A narrow member
truncates a setup command >= 256 that the interpreter took, but the truncated
index is accepted only when it is itself a covered entry, so the table read
stays inside the hash (so `problems` fails an index row whose `count` exceeds
what its width can name). What each form guarantees differs. A **pointer** must
equal the address of an exact entry, which a stale or foreign value almost never
does, so the work area alone decides: an attack the interpreter set up stays
with it, so does one a saved state resumes, and an update with no setup before it
(a zeroed pointer is no entry). An **index** is weaker evidence: any small
number passes, a zeroed work area reads as index 0 (so an update with no setup
before it is NOT kept from the C by the index), and the stand-in does not write
its work area the way a native setup does (the stand-in's first bytes are random
sparks, `func_8006F1B4` writes `sparks[0].vx` on its setup and on every update).
What is guaranteed for an index row is that the table read stays inside the
hashed entries; whose attack it is comes from elsewhere: `model_control.c` runs
the setup (`handler(secondary, request % 1000)`, state 7) before the first
update (state 8) of every attack, and `model_modules.c` keeps a flag per slot,
`ModelVerdict.stand_in`, set whenever the stand-in runs a call of the slot's
variant module (a setup the interpreter could not run, or an update it failed in
the middle of an attack: the stand-in writes its sparks over that work area too)
and cleared by the next setup or by a new module in the slot.
While it is set no update of that slot goes native, whatever the work area
holds, for pointer and index rows alike; writing a sentinel into the stand-in's
work area instead would not do (the stand-in overwrites it, and a byte it holds
lands below `count` once in `count/256` updates). A pointer row's word is also
cleared to 0 when the stand-in takes the setup, because the work area outlives
the flag.
The first such call of a slot's code is logged under
`MEMORIES_TRACE=mods`; the model trace shows `interpreter` for each. The
batch reviewer therefore greps the shape's C for an index taken from the
command or the work area, as well as from slot data, and sets `command_table`
by hand from the C (`count` is where the retail table ends; the gated oracle
fails a retail record whose command or entry pointer a wrong `count` or
`field` would send to the interpreter). `model_gate.py check` does the greps:
it finds each table of the slot's data that the shape's C indexes with the
command (`D_8013xxxx[command]`, `&D_8013xxxx[command]`,
`D_8013xxxx[work->command]`, `D_8013xxxx[(work)->command]`, `D_8013xxxx[command % 100]`,
`(T *)(D_8013xxxx + 0xFC) + command`, through the `#define` aliases of the
wrappers) and fails a native row whose `command_table` is `none` or does not
cover that table inside the span: `none` is only for C that never indexes with
the command. The scan (`model_gate_scan.py`) does not propose an index row (it
knows the work offset the setup keeps the command at, not the member's
width), so `check` is what catches a `none` that should be one. The gate only
matches the US disc's modules: the other regions' 418 images differ and are
interpreted. **To port a shape**, `python tools/pc/model_gate.py port <shape>...
--disc <disc>` (tools/pc/model_gate_port.py) copies its C from the `upstream`
remote (`--upstream`, default `upstream/master`), never by hand. The upstream
layout of each US module (config/slus_01411/overlays/<module>.yaml, its `c`
subsegments) names the files; the file names do not say the shape (shape 59
is french_model_variant/variant76_entry.c, 433 has two of header 450's
through a wrapper of spanish_model_variant's, 79 is variant96_entry_usa.c), so
the module's list goes to `config/pc/model_gate_sources.txt`, which
`build_config.py` compiles (a shape the list lacks falls back to
`variant<sources>_*.c`). The copies are upstream's bytes but for these
rules: (1) every file the layout names and every file it includes goes to
the same folder under `src/native_overlays` it has under `src/overlays` (not
`src/overlays`: every C file there must be a subsegment of a split, which
these modules do not have here; the folders are one level below `src/` in
both, so `../../types.h` stays right), and a header outside the overlay
folders the port lacks is copied (src/game/model_copy_slot_position.h: one
the port has stays the port's); (2) an include that reaches another overlay
folder through `src/` is written relative to `src/native_overlays`; (3) slot
B's files (`#define`s of the `0x8017Bxxx` names around an include of slot A's
C) go to `<folder>_slot1`, an include of a file beside them written
`../<folder>/`; (4) G32 on every cast `check_x64_casts.py` reports in a copied
unit (a `widened` one too, as `T *G32`); (5) a copied file that calls a
resident function its headers do not declare under that name includes
src/native_overlays/model_gate_names.h first, which includes the port's
header that declares it and, for a function the port names otherwise (the
same address in upstream's symbol files: upstream's
`ModelTexture_PackPageClutCopy` is the port's `func_80059A50`), `#define`s
upstream's name as the port's. Upstream's names of those addresses are also
in `config/pc/model_gate_names.txt`, which `build_game32.py` and
`build_arm64.py` resolve to the port's name at the address, and a name a
model module uses that no table places stops the build (it would be a
stub). Regenerating shape 418 gives the committed files byte for byte.
`port` refuses a shape whose images' layouts name different files (668: one
image has `variant685_rings.c` at `0x3520`, past its data start; 552, 402's
slot B, one with `variant552_strand.c`), and reports a unit that does not
compile against the port's headers (a member upstream renamed in
`ModelTintColor` or `ModelSlot`). It sets the row's `data_start` and
`sources`; backend, span and command_table come from the scan:
**`python tools/pc/model_gate_scan.py --disc <disc> --commands <counts.json>
--out <report.json>`** walks clang's AST of each slot A unit for every `/`,
`%` and index whose operand is not a constant and follows it back, through
locals (a loop counter takes its bound's sources), the module's functions'
parameters and the work area's fields (by byte offset, from clang's record
layouts, so `work->config` and `MODEL_VARIANT_WORD(work, 0x1B74)` are one
field), to a slot word at a fixed offset (the span covers it), a field of
the entry of a slot table the command picks (`&D_8013C31C[command]`,
`(T *)(D + K) + command`: the command table; the work field holding the
entry's address is its `field`), the command itself, or nothing of the
slot's data. Upstream does not size the tables (the data after the last
named object is one symbol to the end of the image: `D_8013E96C`, 0x1694
bytes), so `count` is the retail commands' (`max + 1` of the setup commands
a full oracle run's traces show for the shape, both slots). A site from a
slot word or entry where the retail images differ makes the row `keep`; one
the scan cannot follow is listed for review. For 418 it finds table
`0x3A68`, entry size `0x44` and field `0x1B74`, and the seven divisions of
spiral, sheet, bands and quad by the entry's timing words. Then
`update --disc` and a build, and **`python tools/pc/model_span_words.py`**,
which rewrites `config/pc/model_span_words.csv`: each word of a native row's
span past the data start and outside the command table, classed by how the
row's C uses it (`texture`, `value`, `divisor`, `index`, `bound`,
`pointer`, `shift`, `address`, `copy`, `unknown`, `unread`; the same
AST walk, followed forward from every read of the module's data). Every
class is a label: it describes what the module's own C does with the word,
and is not a proof, so no class makes C by itself (mod-migrate's report gives
each changed word its label; the word needs a port by hand or
`--accept-data`). Not even `unread` ("not read by this module's own C") is a
safety class, because modules share memory: slot 0's variant work area
starts at `0x80136000` and the primary module's image at `0x8013A000` (slot
1: `0x80176000` and `0x8017A000`), so a variant whose work record is larger
than 0x4000 bytes reaches into the primary's image. Variant 446's work
record is 0x4AC4 bytes, and its C reads work fields at +0x4724..+0x4AC4,
which are offsets the primary rows 45, 46 and 47 label `unread`; variants
433, 462 and 799 reach +0x4000..+0x430C. The walk is not sound in general;
known gaps, which affect labels only:
- a GTE out-parameter (`RotTrans`'s output after `SetRotMatrix` from the
  data) is not tagged with the matrix the data set;
- the setter rule misses a setter whose result is used, a getter that
  returns a pointer to what the game kept, and a kept value read at an
  absolute address;
- `rand` is on the pure list though `srand` can seed it from the data;
- the texture packing handed a copy of a header (a local, the work area)
  carries no pointee;
- the known-pointer filter drops the game's memory from a pointer that may
  also point into it;
- the width lock checks plain stores, not compound ones (`|=`);
- `&&` and `||` are not branches.

The labels fail closed where they can. A construct the walk does not model
(a call through a function pointer or a callback of the module's, `memcpy`,
the command plus or minus a constant, a work-area store wider than its
member or, with no record, than 16 bytes, a divisor, index, shift or address
a game function returned in a module that hands the game its data) makes
every word of the row `unknown`, the reason as the evidence, and a branch on
the data, a pointee a game call writes and a store through a pointer or a
cast read back by another name are followed conservatively. Each row's line
carries a digest of its C (its units and the files of `src/native_overlays`
they include, which declare its work-area records, line ends made `\n`),
and every line a digest of the tool (`model_span_words.py` with its list of
pure game functions, `model_gate_scan.py`, `model_gate_port.py`'s flags and
compiler, `model_gate.py`'s rows and names, and the game's headers the rows
include from outside the overlays, `src/game`, `src/psyq`, `src/types.h`,
`src/port_ptr.h`, `src/pc/overlays/model_stale_locals.h` and the forced
`src/pc/compat/pgxp_game.h`, computed from the includes, and the texture
packing's sources `src/game/model_texture_upload.c` and
`src/game/model_scene_runtime.c` (`ModelTexture_PackPageClutCopy`), since the gaps after a header are labelled
`unread` because of the fields it reads); the lines also record the check
compiler's version, reported when another one runs, not a failure.
`model_gate.py mod-migrate` gives each changed span word its label in the
report, and says the labels are stale when the row's digest, or the tool
digest, is another (notes/modding.md, "Moving a mod's attacks from MIPS to
C"). **When a row's C
changes** (an upstream sync retyping a model's C, say), `pc_model_span_words`
**warns** (on stderr, naming the rows and the tool digest) and prints the one
command that regenerates the table, `python tools/pc/model_span_words.py`: it
needs only the repository and clang as `model_gate_port.CHECK_CC` on PATH
(llvm-mingw's `i686-w64-mingw32-clang`, which `tools/pc/fetch_tools.py`
fetches; about 4 minutes), no disc, overlay build or game. A stale table does
not fail the test or a release: labels describe what a module's C does with a
word and gate nothing (no label makes C), and only Windows with clang can
regenerate them, so the warning is the whole cost until someone does. What
still fails is coverage: a native row without labels, or a span that changed
size. Linux's `CHECK_CC` is gcc, which cannot dump the AST:
regenerate on Windows. `--check` regenerates and compares (a few minutes), and
`tools/pc/test_model_span_words.py` (CTest `pc_model_span_words`) checks,
with no compiler, that the table covers every row (and warns when a digest is
not the tree's C or tool); with clang it also runs the analysis on a few rows and on made-up
modules. The check that model_gate_scan.py's own fixed-offset slot words
come out unsafe covers zero words today: every native row's span was widened
over its command table only.
`build_config.py` makes two gated modules of it (`model_variant_<shape>` and
`_slot1`, banks `0x8013B000` and `0x8017B000`, every name prefixed as for the
effect bank), and their entry is the function at the slot base + 4. These
modules have no retail ELF, so `config/pc/guest_addresses.txt` gets their
sections from the C's own names (`func_8013B004`, `D_8013E96C`: the decomp
names things by address), which `build_game32.py` writes after the ELF-derived
ones whenever it runs; the committed file has them, and
`tools/pc/test_model_gate.py` fails when it does not. At run time a slot's
verdict (native entry or none) is kept with a copy of the words it was taken
from and stands while the slot holds them: the gate costs one pass over the
span a call (about 4,060 words for 418's `0x3F60` bytes), and sees every way a
module arrives. Shape 418 was
ported first: 13 records have it (Dark Magician, Cocoon of Evolution, Faith
Bird, Ancient Jar, Lucky Trinket, Ray & Temperature, Protector of the
Throne, Millennium Shield, Magical Ghost, Hoshiningen, Takuhee, Morphing Jar
and Invader of the Throne), on the first guardian star's image for nine of
them and the second's for four (records 166, 275, 419 and 540).

**The model modules' oracle** (`tools/pc/model_oracle.py`): before native C
replaces any variant module, every MODEL.MRG record's 3D battle run two
ways, frame for frame. A record holds four variant images: one per guardian
star of the card (the "alternative": `D_800EF658`'s last byte, set by the
duel from the card's `DUEL_CARD_FLAG_USE_GUARDIAN_STAR_2`) in each slot
(stages 7-10 of the load, `func_80056D7C`: alternative 0 slot A, 0 B, 1 A,
1 B; ten sectors each from sector 180 of the record). On the disc that is
1,181 distinct images per slot (595 and 602 per alternative in slot A, 595
and 600 in slot B). The script drives one battle per alternative with the
record's monster on both sides, no duel needed: from a state saved at the
debug menu (`goto("debug")`) it pokes the two model records into
`D_800EF658`, the mode to come back to into `D_8009B269` and the animated
battle (1) into `D_8009B26C`, as the duel's phase 5 does
(`duel_scene_battle.c`), and steps until the mode byte leaves 1. Each battle
starts from that state, so none depends on what ran before it. Which slot
runs: the attacker's (A) always; the defender's (B) only when the attacker
does not win (`field_02`: 1 is the side that wins), so the default outcome
is a tie (both modules run; `--outcomes attacker,defender` adds the other
paths). Every battle runs twice, by default the build's default against
`MEMORIES_MODEL_MODULES=interpreter`, in games of their own (`--jobs`), and
the two must agree on every frame hash and every module call the trace logs
(setup commands by frame, updates by count). A battle where either run did
not call the variant module of a slot its outcome runs (A always, B unless
the attacker wins) is an error, not a match: two battles that never started
would agree on everything. Slot B's images are asked for only from battles
that run it. The report gives per record
identical or the first differing frame counted from the battle's start, the
modules that ran (identifier and slot) and those that cannot run. **What ran
each module is checked, not assumed:** the trace names the backend of every
call (`native`, `interpreter`, `stand-in`), and a default-mode side must have
run native C in exactly the slots whose disc image is a native row's code of
`config/pc/model_gate.csv` (its first `span` bytes by SHA-256), and the
interpreter in the others; a reference in `interpreter` mode that ran native C
is as much an error as a gated shape that ran interpreted, so a gate that
silently stopped matching cannot pass as "identical". The summary counts the
battle slots by backend (`backends ...: subject interpreter 65, native 65`),
and `--records gated` selects the records that have a native image
(`tools/pc/test_model_gate.py` holds the check's cases). **A code mod's own C
(mod API 29, notes/modding.md):** `--mod DIR` (repeatable) runs both sides
with that mod on, copied into each game's own mods folder (never the
build's `mods/`), and the trace widened to `model,mods`. The images the
checks use are then the disc's with the mods' `data` patches of MODEL.MRG
(the only data `--mod` reads; anything else is refused). The rows the mods
logged (`model_module ... sha256 H`) say where a default-mode side must have
run `mod:<id>`, the trace's name for a mod's C: an `OVER_DISC` row before the
disc's rows, the others after them. A mod's C anywhere else is an error.
`--no-mod-c` runs the subject with `MEMORIES_MODEL_MOD_C=0` and expects no
mod's C. `--models NAME,...` battles models of the `--mod` mods' `models`:
each fights in both slots by its model id (what D_800EF658 holds for a card
that names it: 0x8001 plus its place among the `--mod` mods' models, in the
order given), and the checks use the model file's module stages. `tools/pc/model_gate.py mod-migrate` prints the oracle command for
the mod it made C for (notes/modding.md, "Moving a mod's attacks from MIPS
to C"), and `tools/pc/test_model_migrate_all.py` runs every native shape's
C so made against the interpreter, record by record.
The tool and the oracle are also in every release's SDK, so a modder needs no
clone: `build_game32.py`'s `write_sdk` copies what `tools/pc/model_sdk.py`
computes (the Python the entry points import, the files of
`config/pc` they name, the C of every native row with its includes) to
`sdk/tools`, `sdk/config` and `sdk/include` (`model_layout.py` maps the
repository's `tools/pc`, `config/pc` and `src` to those, so the tools name
every file the repository's way and the span-word digests are the same in
both), and writes `sdk/config/model_sdk.json`: the SHA-256 of every file the
tools depend on (the headers `write_sdk` copies for every mod among them: an
altered header changes what mod-migrate copies into a mod), the number of
native rows, and whether the span-word labels were current when the SDK was
made. `model_gate.py mod-check` (no disc) holds an SDK to it: a missing or
altered file fails, and so does a file the tool would use (a row's C, a header
it includes) that the SDK was not made with; stale labels only warn. The
step is incremental: `<build>/model_sdk_inputs.json` (beside the SDK, not in
it) holds the size and time of each checkout file it read and of the folders
that could hold another, and a build in which none changed does nothing but
compare them (a few thousand stats; about 20 s of closure and digests
otherwise). Stale labels never stop a build or
a release (`pc_model_span_words` warns too): `write_sdk` and `package.py` print
a WARNING, the stamp says so, and the SDK's report calls the labels stale; they
describe and gate nothing, and only Windows with clang regenerates them. A file a tool starts to name
is shipped by the next build, and `test_model_sdk.py` fails when one of the
tool's entry points needs something an unpacked SDK lacks (the C every native
row includes, a module the tool imports). `model_gate.py check`, `update`,
`write` and `port` need the repository and refuse in an SDK.
`tools/pc/test_model_mod_c.py` (disc-gated) patches a shape-54
record from the disc, builds the port's own C for it into a mod and checks
the three cases: the mod's C, the data without it (interpreted and warned),
and `MEMORIES_MODEL_MOD_C=0`. Coverage:
the script steps a VBlank at a time while the two models load and peeks
each slot's 0x5000 bytes once its transfer has landed (the slot's load step,
`field_E14`, past 0) and before step 9, the first that can call the module;
it hashes them against the disc's image for that record, alternative and
slot. An image counts when its slot held the disc's bytes, hashed before its
module's first call, and its module was called there on both sides, and
every distinct image of the records asked for must count. Hashing after the
battle is not enough: record 40's second-star modules (762 in slot A, 859
in B) write six bytes at +0x1FFC inside their own image. The primary
modules are reported too: 10 of the 605 distinct ones in slot A (604 in B)
are called in these battles, the ten that are not `return 2`, and the trace
names their backend as the variants', which the oracle holds to
`config/pc/model_primary_gate.csv` in the same way. The VRAM hash covers the frame being drawn, so
it differs a frame before the screen does: `--shots N` pictures the first
differing frame, the one before and the one after.

Checked on Windows (i7-8700K, 6 cores): all 621 records, both
alternatives, tie, the default against `interpreter` (on master the same
code, so this is the determinism check at scale): 1,242 of 1,242 battles
identical, 1,181 of 1,181 distinct images covered in each slot, in 40 min
with `--jobs 11` (a battle is 1,053 to 2,544 frames, 1,559 on average,
about 7 s alone; 1.2 s a battle and side with eleven games at once). It catches a difference where
it is: a build whose default skipped the 200th update of module 418 in slot
A (that call at frame +836 of record 34's battle) was reported "first
differing frame +838" for that battle only, and its pictures differ from
+839 on (the stand-in: +639, its first update at +637). With shape 418
linked as native C (the gate above): all 621 records, both alternatives, tie,
the default against `interpreter`: 1,242 of 1,242 identical in 41 min with
`--jobs 11`, 1,181 of 1,181 images covered in each slot, native C in the 26
battle slots that hold shape 418's code and the interpreter in the other
2,458 (the 13 records, all three outcomes, 78 battles: 78 identical, native in
65 slots, on the 32-bit and the 64-bit Windows game). **Battles are only comparable with
the same history:** the interpreter's stack (`0x9FF00000`, mips.c) is not in
save states, and a module that reads a stack word it never wrote sees what
the battle before left there. With `--reverse-reference` (the reference
runs the battles in the opposite order) record 330's second-star battle
differed at +679 (a few sparks) whenever record 320's second-star battle
came just before it, and was identical with the interpreter's stack zeroed
before each outermost call (a diagnostic build). The sweep's two sides run
the same battles in the same order, so they compare alike; native C for such
a module would read the host's stack instead, and differ.

**A shape's C can read a local before writing it too** (the scan does not
see it): shape 84's (`variant101_entry.c`) first particle loop tests
`flags[i]` before `RotTransPersN` fills it, so it takes what the earlier
call left on the stack. The plain sweep showed it only because record 130's
second-star battle came out a pixel apart at +716; another battle's garbage
can happen to agree. **`--poison 0x00` and `--poison 0xFF`** make it
systematic: the subject (a build with test hooks) fills 32 KiB of its stack
below `run_module`'s frame with the byte before each native module call
(`MEMORIES_MODEL_STACK_POISON`), so such a read takes the byte, and for one
byte or the other differs from the interpreter. Every batch runs both over
`--records gated`; a shape that differs under either is `keep` with the
read in its note, until its C writes what it reads or rule 6 (below) keeps
the local.
Shape 783 (`variant783_entry.c`) was the second: the spray loop sorts a box
at `screen[0]`, which only the particle branches' `RotTransPersN` fills, so
the plain sweep differed in five battles (records 252, 279, 350, 577, 590, a
pixel in the white flash). Shape 169 (`variant169_entry.c`) was the third:
the `ratan2` that aims the trail reads `vertices[0].vy/.vz`, which only the
waiting branch fills, so records 197 and 550 differed from frame +696 on
(under both poison bytes too).

**When the read takes the slot's own previous call, the port keeps the
local.** Shape 169 is native: what its retail stack slot holds at that read
is what the same function wrote there on the slot's previous call (the
waiting branch's part position, or a moving frame's). Rule 6 of
`model_gate_port.py` (`STALE_LOCALS`) replaces the local with per-slot
storage, `gModelVariant169Vertices[Model_GetActiveSlotIndex() & 1]`
(`src/pc/overlays/model_stale_locals.h`), and with it records 197 and 550
match the interpreter, plain and under both poison bytes. The storage is a
game unit's (`src/pc/game/zzz_model_stale_locals.c`, after
`zz_tower_storage.c` so no variable moves), so it is in every save state as
the game stack is. It is zero at boot, and is not cleared at setup, which
retail does not do to its stack either. Both retail images of each slot
wait 65 frames (`delay`) before the trail moves, so the first read takes
this attack's position; a mod's row with `delay` 0 reads the slot's
previous attack's instead, where retail read whatever its stack held. The
rule is a model of these battles, not of the stack: retail's two slots run
their modules at one stack depth, so storage per slot matches it only
because in 197 and 550 the two slots' 169 animations do not run at the same
time. `check`
fails a native row whose C lacks the rule, so a copy without it cannot
pass for native. Shapes 89, 137 and 163 take the rule for a struct: they
submit `quad` in frames that do not write its colour, so the packet carries
the colour of the last frame that did, and `quad` becomes a pointer to
per-slot storage. Shape 102's dome cap reads `depths[109]` and `flags[109]`,
one past the 109 points its `RotTransPersN` writes: per-slot storage nothing
writes stays zero, and with it record 380 matches under both poison bytes.
These four are one battle each (records 121, 328, 380, 435), all matched by
the oracle; in each, the frames that write `quad`'s colour come before those
that read it stale, so the zero at boot is never read. As for 169, storage
per slot is a model of these battles: a mod's row that runs one of these
shapes in both slots at once keeps each slot's colour, where retail's shared
stack depth would show the other slot's. A file may take more than one
local, and `check` reads the files a native unit includes as well as the
unit (shape 772's unit is a wrapper of image31368_entry.c, the French header
789's body). Shape 831's halo reads `points`, which only the gathering frames
write. Shape 769 and image31368_entry.c submit `quad` after the burst
without writing its UVs, which every frame before the burst writes, and
their spray reads `screen[0]`, which only the gathering frames and the
burst's first frames (while `burst_level` is not zero) write. Records 301,
189 and 113, one battle each, match with the rule under both poison bytes.
Shape 84's `flags` and shape 783's `quad` and `screen` take the rule too:
783 has 769's two reads (one path submits `quad` without its UVs, and the
spray reads `screen[0]`), and with the rule records 130 (84) and 252, 279,
350, 577 and 590 (783) match the interpreter, plain and under both poison
bytes. Shape 448's fan never names its `col[6][16]`: it reaches it as
`(s32)&rot + 240..331`, where the MIPS frame keeps it, so native C would write
over its own frame. A rule may also rewrite such uses (a fourth field): `col`
takes storage per slot, `(s32)&rot` becomes `((s32)col - 240)`, and the
storage's 32-bit address is what the casts need. Shape 128 reads what no call of its own writes, which on the PS1 is whatever
other code left at that depth (the other slot's module, a palette pass): no
value is the retail one. Its `quad` takes storage per slot that nothing
writes, so the `ratan2` reads a defined zero (as 102's), which is what the
interpreter read there too once no other module ran interpreted; its tint
colours are declared zero, their fourth bytes unused (above). The oracle's
poison passes show no host stack is read; they do not show the value is the
PS1's, which none is. Its table is picked with `command % 100` (4 entries).
`test_model_gate.py` fails, in CI, when a shape of the disc, variant or
primary, is not native.

**A frame past a page calls the Windows stack probe.** Shape 439's C
(`variant456_sprays.c`, about 12 KB of arrays) makes the Windows compilers
call the toolchain's probe before the frame is used: `__alloca` on i686,
`___chkstk_ms` on x86-64 (Linux, Android and macOS probe inline or not at
all). The probe is not a guest name, so build_game32.py's `STACK_PROBES`
keeps it out of the pinned names and the stubs and the link takes it from
the toolchain's runtime (the exe's `___chkstk`). It touches each page of
the frame in turn, and the game stack (state.c, 8 MiB at
`MEMORIES_GAME_STACK_BASE`) is mapped and committed at start, its guard
page at the far end, so a frame of a few pages costs a few touches.

**A module's `printf` format string is covered by the span.** The
interpreter only logs a module's format string (`mips.c`, `LOG_MIPS_PRINTF`);
native C calls the host's `printf` with it, so a mod that changed the string
past the span could make it read or write anywhere (`%s`, `%n`).
`model_gate.py check --disc` therefore finds each `printf(D_8013xxxx, ...)`
of a native shape's C and fails when the string, through its NUL, is not
inside the span; 643's and 672's spans are widened by 24 bytes over theirs
(their data start was the string's first byte).

### Credits

The ending's credits (`Main_RunCredits` phase 2, `func_800507D0`) load 16
SU sectors from `0x4C7` into `0x80180000`, where the main-menu overlay is
otherwise linked natively, and call the loaded MIPS directly
(`func_801807B0`, `func_80181C4C`, ...). `Memories_MipsInOverlay` therefore
counts `0x80180000-0x80188000` as interpreted whenever no native module is
resident in that bank (the bank's identifier word decides), and the
outermost interpreted frame starts 64 bytes below the stack's top because
the module stores its arguments at `sp+0` on entry. The module's external
calls are `LoadImage2`, `IsIdleGPU`, `GsSortPoly`, `strlen` and
`Krom2RawAdd2`; the retail string routines are bridged by address in
`call_native` next to `memset`, and `Krom2RawAdd`/`Krom2RawAdd2`
(`sdk/libapi_krom.c`) stand in for the BIOS kanji ROM the port has no copy
of: each Shift-JIS character is rendered once with FreeType from the face
fontconfig names for Japanese (Noto Sans CJK here) into the ROM's 16x15,
30-byte, one-bit pattern, which the module reads through the returned host
address. Checked from a state at the ending's last dialogue, mashing Cross
(`MEMORIES_INPUT`) at 400%: names and the wireframe monsters through
"Created by Konami Computer Entertainment Japan" with no interpreter failure.

Since 2026-09-30 the module runs as native C when the delivered bytes are the
retail module: upstream matched it 6/6 (#6692), and `src/overlays/credits` is
linked in as a gated module (identifier `0x10`, bank `0x80180000`, symbols
prefixed `credits__`). The function map sends its three entries
(`0x801807B0` set-up, `0x80180A24` update, `0x80181C4C` a group of lines) to
`src/pc/overlays/credits.c`, which applies the duel-effect bank's rule (see
[MIPS-only effects](#mips-only-effects)): SHA-256 of the `0x8000` bytes at the
first call after a delivery of the module's first sector against
`f125a2a6...`, native C if equal, the interpreter above otherwise. Only a new
first sector starts a new check because the credits then stream 20 more
sectors into the module's tail (`0x80185CD4-0x8018FCD4`) while they run. `MEMORIES_CREDITS=interpreter` forces the
interpreter. Gated modules are kept out of the module registry, so the
interpreter still owns `0x80180000-0x80188000` whenever it runs a modded image.

The retail game never leaves the credits: `Main_RunCredits` runs the scene in
its last phase, after the save and the secret number, and drops the answer of
`Model_IsCreditsPresentationComplete`, so the screen stays on the last credit
until the console is reset. The port resets it three seconds after the
presentation is complete (`platform/credits.c`, `Platform_RestartGame`):
the game starts again with the logos, as the console would; the game's code
is unchanged. (It was a setting, `return_after_credits`, on by default,
until the Game menu was trimmed; the key is ignored now.) It used to publish
the main menu's mode instead, which still happens if the restart fails. That
went back to the title with the credits' VRAM in place: the presentation
uploads over palettes the boot uploads once (y 240-248 from x 512, y 248
from x 0, x 480-511 from y 256), and the Build Deck trunk before a Free
Duel came out green. Game > Restart game in the credits restarts the game
too (see "Back to the title screen"). Checked by entering the ending with
`MEMORIES_MODE_AT=1000:15`, declining the save and letting it end (the
presentation is complete at frame 7308 with the options-case input): the
game boots again and a loaded save's Build Deck trunk before a Free Duel is
blue, as without the credits.

### Where the player's files go

Nothing the player owns lives beside the game any more. `platform/paths.c`
resolves one user directory -- `Documents\My Games\YFM Re-Decomp` on Windows,
`$XDG_DATA_HOME/YFM Re-Decomp` (`~/.local/share/YFM Re-Decomp`) elsewhere,
`MEMORIES_USER_DIR` instead of either -- and everything the port writes goes
under it:

| File | What it is |
|---|---|
| `settings.txt` | the settings (`MEMORIES_SETTINGS` names another file) |
| `controls.txt` | the control bindings (`MEMORIES_CONTROLS`) |
| `saves/slot01.sav` ... `slot10.sav` | the game saves, one per slot (see "Saves" below) |
| `memcard1.mcd`, `memcard2.mcd` | memory cards of older builds, only read now (`MEMORIES_MEMCARD1/2`) |
| `saves/*.mcr`, `*.mcd`, `*.gme`, `*.mcs`, ... | memory card files to import, renamed `*.imported` once imported (see "Saves") |
| `states/slot1.state` ... | save states (`MEMORIES_STATE_DIR`) |
| `screenshots/` | F12 and **File > Screenshot** (`MEMORIES_SCREENSHOT_DIR`) |
| `exports/`, `imports/`, `backups/` | the saves transfer: an exported progress file, an import staged for the next start, and the progress an import replaced (**File > Export saves...** and **Import saves...**, "Moving your progress to another phone or PC" below) |
| `mods/` | mods the player installed (`notes/modding.md`) |
| `mods-folder.txt` | the path of a mods folder the player chose, read but never written to (`MEMORIES_MODS_FOLDER` names another for one run; `notes/modding.md`, "Your own mods folder") |
| `mod-data/<id>/` | whatever a mod stores, the only place one may write |

Portable mode: when a file named `portable.txt` sits beside the executable
(its contents are ignored), the user directory is `user/` beside the
executable instead, with the same layout -- settings, controls, saves,
states, screenshots, the player's mods and mod data all go there, and the
port says so on stderr. It is a folder of its own because `mods/` beside the
executable is the release's. `MEMORIES_USER_DIR` still wins over it, and
`MEMORIES_SETTINGS`, `MEMORIES_CONTROLS`, `MEMORIES_STATE_DIR` and
`MEMORIES_SCREENSHOT_DIR` still name their own places. The folder must be
writable (not under `Program Files`); if `user/` cannot be made the port
falls back to `./saves` as for any user directory. Without the file nothing
changes.

The program directory (the release's `mods/`, `languages/`, the build's
`buildid` and `symbols/` for save states, `game/`) is the executable's
folder; `MEMORIES_PROGRAM_DIR` names another, for a process that is not the
port's own executable (an Android app, which unpacks those files).

What an older build left in `./saves` is carried over on the first launch
that finds the destination missing (`Paths_MigrateLegacySaves`), so an
existing card, settings and bindings survive the move. The game's own files
(the disc image, `mods/` as shipped) stay where the release put them and are
only read.

When a write there fails, the player is told where and why, never only that
it failed (`Paths_WriteError`, `paths.h`): the full path as Explorer shows it
and the system's own reason (FormatMessage, in the user's language, on
Windows; strerror elsewhere), e.g. `Could not save settings to
C:\Users\...\Documents\My Games\YFM Re-Decomp\settings.txt: Access is
denied.` When Windows denies access inside Documents, one sentence follows:
an antivirus's "ransomware protection" or Windows' "Controlled folder access"
may be blocking the Documents folder; allow `memories-pc.exe` there (Avast's
Ransomware Shield did this to a player of v0.1.3-preview.1: every setting
reverted at the next launch, with nothing saying why). Where it is said:

- settings (`Settings_Save`, `Settings_LastError`): the Mods window's status
  line (it grows to more lines for it), Game > Language's notice, and for
  every other save (menu items, sliders, hotkeys, a moved window, which do
  not look at the result) a "Settings not saved" notice, once until the
  reason changes or a save succeeds (`Settings_TakeNewError`, `menu.c`);
- game saves: the save slot menu's message, with the path and reason under
  it (`SaveSlots_LastError`); deck slots, the mods' card and duelist records
  and memory card images on stderr;
- save states (F5), screenshots (F12) and a mod profile: a notice, or the
  Mods window's status; Controls: its window's status; Help > System info
  when `system-info.txt` cannot be written; the ROM location
  (`disc-path.txt`): the setup error.

Nothing about where files go changes. The crash reports' facts (and Help >
System info) carry `user dir: <folder>; writable: not tried yet` until the
game writes something there, then the last write's outcome: `writable: yes`
or `writable: no: <reason>` (`Paths_WatchUserDir`; failures are seen in
`Paths_WriteError`, successes said with `Paths_WriteDone` by the settings,
save slots, states, screenshots and System info). Nothing is written only to
find out: a test file made and removed at every start would raise Controlled
folder access's notification on every launch and looks like ransomware to
antivirus heuristics. Help > System info opens `system-info.txt` before it
reads the facts, so what it shows answers the question when nothing had been
saved yet.

### Moving your progress to another phone or PC

A player's progress is a handful of files in the user directory, which on a
phone sits under `Android/data/<package>/files` -- a folder no file manager
opens since Android 11. So the game moves it itself: **File > Export
saves...** writes the saved progress as one file, and **File > Import
saves...** takes one back. (`src/pc/saves/save_transfer.c` and its test
`pc_save_transfer`.)

The progress is what `paths.h` lists (`Paths_ProgressName`): the save slots
`saves/slotNN.sav`, what they keep beside them (`cards/`, `packs/`,
`duelists/`, `decks/`, `tower/`, one file per save or per slot token), the
memory cards `memcard1.mcd` and `memcard2.mcd`, and each mod's
`mod-data/<id>/` folder, which may hold progress of its own. Nothing else
travels: not the settings, the controls, the save states, the screenshots,
the disc image, the cache, or the mods themselves.

The file is a `.yfmsaves` zip: `saves.txt`, a manifest (the format number,
the mods applied, and each file's SHA-256 and size), and the files under
`progress/`. A file may come from anywhere, so an import checks all of it
before it touches anything: the hardened zip reader of the mods import (no
name that leaves its folder, no link, sizes and CRCs), at most 2000 entries,
64 MB unpacked and 16 MB a file, only the progress names (a mod-data id of
letters, digits, `_` and `-`), and every checksum as the manifest says. A
damaged slot travels as it is, as the slot menu shows it. The files are
unpacked into `imports/staged/`, the question says which saves they are, and
`imports/pending.txt` is written when the player agrees; nothing of the
progress is changed yet.

The next start applies it, before anything reads the saves: every progress
name (the import's or not) moves to `backups/<stamp>/`, each staged one
moves into place, and the marker goes last. It only rolls forward, so a
crash or a power cut anywhere leaves either the old set (backed up) or the
new one, never a mix: on the next start, a name still staged is the old one
(backed up), and one no longer staged is in place already (never backed up
again). A move the system refuses for rights (a folder another app made) is
retried after `Paths_RenewFolder`, as a save's is. When the first move of all
fails nothing was changed, and the import is dropped; when a later one does,
the game starts, a notice says so, and the next start goes on. The three newest backup
folders are kept, as are the three newest files in `exports/`.

Only what is saved goes into an export: progress since the last save is not
in the file, and the question says so. An import replaces the progress at
the next start, so the game restarts when the player agrees. The notice after
it says where the old progress is, and which of the file's mods are not on
here (their cards are missing until they are).

On Android an export is offered with **Share** (the system's share sheet,
`ReportProvider` serving `exports/` only -- never `backups/` or `imports/`)
and **Save to Downloads**; an import opens the system's document picker, and
the file is copied into `imports/` on a thread of its own before it is read.
On a desktop both are the system's file dialogs.

### Settings: the stored value and the one the game sees (`platform/settings.c`)

`stored[]` is what `settings.txt` holds, the player's; `values[]` is what
`Settings_Get` says. They are the same except where something is laid over the
stored value without being the player's choice: a `MEMORIES_<KEY>` variable
(it sets `values[]` at every `Settings_Load`, and never what is saved) and a
replay's value (`Settings_Override`, settings.h; `notes/replays.md`, Playing).
The override layer is a table (`overridden[]`, `override_value[]`) that
`Settings_Load` applies last, so a Game > Reload settings keeps it, and that
may be filled **before** the first load: a replay is read in
`Recorder_Prepare`, which `main()` calls before `Platform_Open` loads the
settings (nothing before it loads them, or keeps a value: `GameFiles_Setup`,
the Windows monitor, `Paths` and the loading screen read none; the monitor
returns from `Monitor_Main` before `Recorder_Prepare` runs). While a setting is
overridden:

- `Settings_Get` gives the replay's value, and `Settings_Line` (the settings
  fact, a recording's `F settings:`) too;
- `Settings_Set` stores the player's value (`stored[]`, and `base[]`, what the
  setting goes back to) and changes nothing the game sees, and no observer is
  told;
- `Settings_Save` writes `stored[]`: the overrides are never saved;
- an environment variable loses to it, with a line on stderr, once;
- `Settings_DropOverrides` ends it all, and tells the observers of each value
  that changed: the replay stopped driving the game and the game goes on in
  this process (`release_settings`, recorder.c).

A recording can **hold** a change of a setting (`Settings_Hold`, settings.h): `Settings_Set` clamps the value, puts
it in `stored[]` (the player's choice is saved at once), and asks the recorder, which for a game or picture setting
(`Settings_InReplay`, not the language) keeps it until its next safe point and answers 1; then `values[]`
and the observers do not change until the recorder calls `Settings_SetNow` there (`notes/replays.md`, "Host actions in
the file"). So `Settings_Get` reads the old value until the recording's next safe point after a click (a frame, or longer while the game is paused); the menu's rows and steps read `Settings_GetPending` instead, which gives the held value while one waits (a row ticks at once, a second click undoes it, two slider steps are two); nothing
else about how settings apply changes. A play never holds (its settings are overridden, whose `Settings_Set` never
asks), and a play's `P` lines go through `Settings_Override`.

**Original console look** (Video, `original_look`, `MEMORIES_ORIGINAL_LOOK`, off at first) shows the game as the console
did whatever the player has turned up: while it is on, `Settings_Get` gives `internal_scale` 1 (the software GPU's picture,
with its dithering) and 0 for `gpu_models`, `msaa`, `xbr`, `hd_text` and `pgxp` (`console_look[]`, settings.c). Aspect,
CRT, colour, filtering, texture packs and mods are the player's as ever; a pack is drawn at 1x too, at the console's
detail. A mod's own scene (`notes/gpu-scenes.md`) is not, so the game's field is seen in its place. Like an override it is a layer and not a change:

- `stored[]` keeps the player's values, so a save writes them, and they are back when it is turned off, at any moment.
  `Settings_Set` on one of the six changes only what is stored (no observer is told) until then;
- turning it on or off tells the observers of the switch and then of each of the six that changed, as six clicks would;
- a replay's value stays over it (HD text is the only one of the six a replay carries), and so does a variable's: a
  setting whose `MEMORIES_<KEY>` was set at the last `Settings_Load` is left alone by the switch until the next one,
  even once the player has changed it in the menu, where its row stays live;
- a C mod that sets one of the six from what `Settings_Get` gives (a toggle) starts from the console's value, not
  the player's;
- it is the host's, not a replay's (`Settings_InReplay`), but HD text is in a replay: while recording, what the switch
  does to it is held and written as a `P` line like a click on HD text, and `Settings_SetNow` does not store it, since it
  is not the player's choice;
- the menu dims what it holds with "set by Original console look" (`look_holds`, menu.c; `Settings_LookHolds`), and a
  row whose whole submenu it holds (Resolution, Anti-aliasing, Precise geometry), and Fast HD pack drawing with the resolution. "set by the replay" comes first.

`tests/pc/settings_test.c` has the orders of switching, saving, loading, variable, replay and hold;
`tools/pc/test_original_look.py` plays a duel and a 3D battle with it on, off, and switched in the middle;
`player_replay_test.py` records and plays with it on and off.

Only the port sets an override (`Settings_Override` and `Settings_DropOverrides` are in
`NOT_LENT_TO_MODS`, tools/pc/build_config.py). `Settings_InReplay` says which
settings a replay carries (the game's and the picture's, not the host's: the
table is in `notes/replays.md`, What is not in a replay). The menu dims the row
of an overridden setting with "set by the replay" (`item_locked`, menu.c),
computed at each draw, so the rows come back when the overrides go.

### Window and menu bar

Two window backends exist under `src/pc/platform`, chosen at build time
(`tools/pc/build_game32.py --backend sdl|x11`, or `MEMORIES_BACKEND`; SDL by
default: SDL 3.4.16, the release the Windows build ships, built as a 32-bit
static library by `tools/pc/build_linux_sysroot.py`). Both share the menu (`menu.c`), the interrupt clock and the
scripted input (`platform_common.c`).

**SDL3/OpenGL** (`sdl.c`, the default) is the portable one: window, keyboard,
mouse, controllers (`SDL_Gamepad`, so any pad SDL knows, hot-plugged, two
ports) and audio (`SDL_AudioStream`, 256-frame periods) through the one
library that exists for Linux, Windows and macOS. An explicit OpenGL presenter
is preferred, with SDL_Render as a fallback when a GL context is unavailable.
The picture is a 320x240 streaming texture the GPU scales with nearest filtering, and the menu is a
transparent ARGB texture blended over it, uploaded only where it changed; so
the CPU never scales a frame. Window layout, the menu/HUD and pointer input
use SDL logical coordinates; SDL scales the complete composition to the
physical render target on high-DPI displays. SDL selects the native desktop
backend, avoiding XWayland cursor and DPI mismatches on Wayland; set
`SDL_VIDEODRIVER` only to override that choice for diagnostics. On this
machine (renderer `opengl` under X11)
the present path is about 0.25 ms a frame, down from 1.6 ms for the software
scaling below. Signals are blocked while SDL creates threads so the SIGALRM
clock stays on the main thread; Windows will still need the clock replaced
(`platform_common.c`). `MEMORIES_SDL_SCRIPT="200:click:20:13,260:move:60:69,
420:key:escape"` pushes pointer and key events at presented frames for
tests: synthetic X input does not reach SDL correctly (XI2, and XTest is
refused by this compositor), so the menu was verified that way. For a mod
that steers with the mouse (mod API 23), `rel:dx:dy` moves it by dx, dy over
the middle of the picture and `mdown:left` / `mup:left` (`right`, `middle`)
hold a button; key names (`w`, `a`, `d`, `e`, `q`, `f`, `v`, `space`,
`lshift` and the rest) match whole, so `f` is F and not F10. With
`SDL_VIDEODRIVER=offscreen` the window is never shown, and the events and
`shot` work the same.

**X11** (`x11.c`, `audio_alsa.c`, `gamepad_evdev.c`) is the Linux-only
fallback with no dependency beyond Xlib: it is plain Xlib. The frame it shows is one ARGB32 buffer the port
composes in software: the 320x240 picture scaled by an integer (Video menu,
`MEMORIES_SCALE`, 1-8) under a 26-pixel menu bar. The buffer lives in MIT-SHM
memory the X server reads directly (`XShmPutImage`), so a frame costs a
request rather than a copy of the whole picture down the socket, and the
menu's own activity (hover, an open menu, a slider drag) repaints and shows
only the rectangle the menu covers (`Menu_Bounds`), never a frame. With
`MEMORIES_TRACE_FRAMES=1` on this machine the whole present path, scaling
included, is about 1.6 ms a frame at 4x with no missed VBlanks.
`MEMORIES_NO_SHM=1` forces the `XPutImage` path.

Menu text (both backends) is FreeType through fontconfig's `sans-serif` face at 13 px, cached
once as coverage bitmaps and blended into the frame; a machine without a face
falls back to a built-in 5x7 font at double size. Host UI text (menus, notices, Mods, Controls,
HUD) is UTF-8: ASCII is rendered at start, any other character the first time it is drawn, and
one the face lacks (or a byte that is not UTF-8) shows as "?"; code that cuts such text to fit
uses `Menu_TextBack`/`Menu_TextFit`/`Menu_TextTrim` (menu.h) so no character is split. The bar is dark with an
accent highlight; menus have hover rows, separators, shortcut hints, check
and radio marks, and a shadow. Keyboard: F10 opens the first menu, arrows
move, Enter activates, Esc closes (with no menu open it is Exit game, asking first).

| Menu | Items |
|---|---|
| File | Save/load state, slots 1-4, screenshot, reload settings, confirm before quitting, exit |
| Audio | Master/music/SFX sliders, mute and focus-loss mute, Gaussian (console) or cubic (sharper) voice interpolation (`audio_interpolation`), Reverb (`audio_reverb`, see [Reverb](#reverb)), Campaign music in Free Duel (`campaign_duel_music`: a duel from the Free Duel grid plays the opponent's campaign song, [notes/bgm-frontend-commands.md](bgm-frontend-commands.md#the-campaigns-duel-song-by-opponent)) |
| Video | Window scale and Menu size submenus, window mode, scaling/aspect/filter/VSync choices |
| View | Fusion helper (`fusion_helper`, [notes/fusion-helper.md](fusion-helper.md)), Card passwords, Library: show every card, Free Duel progress (see [View > Free Duel progress](#view--free-duel-progress)); Duel rank submenu: Off, Rank, Rank and score (`rank_meter` 0/1/2, see [Duel rank](#duel-rank)); Opponent's name for COM; Japanese buttons |
| Game | Editor... and Edit this card ([in-game editor](in-game-editor.md)), Game speed, Frame rate and Cheats submenus (see [Cheats](#cheats)), Card drops, Deck slots, card browsing, Edit a card by clicking it (`card_click_edit`, off by default: [in-game editor](in-game-editor.md#a-click-on-the-card)), Skip the intro movie (`skip_intro`, as a mod's: the title at once, and no intro when it is left alone), Restart game |
| Mods | opens the mods window, which lists every mod found in `mods/` beside the executable, in the player's mods folder if they chose one, and in the user directory (`notes/modding.md`) |
| Debug | HUD levels, pause/step, frame and VRAM dumps |
| Trace | Live frames, disc, SPU, input and state log-channel switches |

`MEMORIES_TRACE_MENU=1` logs menu clicks and keys. The menu never reaches the pad:
a click on the bar or in an open menu, and the wheel there, are the menu's.
Menu changes from events (hover, clicks, keys, resizes) mark the menu dirty
and it is repainted once with the next game frame, or at most 120 times a
second while paused; a 1000 Hz mouse sweeping the bar used to present a
frame per motion event. Events are pumped before a frame is composed, so the
frame shows the input and menu state of that moment. The overlay is only
recomposed when the menu is dirty or the HUD's text changes (`Hud_Signature`;
the full-statistics level changes every frame), and a dropdown's shadow
blends only the strips outside the box: composing every frame with twelve
alpha passes over a 4K dropdown made the game crawl whenever a menu was
open. `MEMORIES_TRACE=window` reports compositions per 120 frames.
A row with a triangle opens a submenu beside it (one level: `ITEM_SUBMENU`,
`submenus[]`), on hover, click, Enter or Right; Left or Esc closes it.
A submenu that would run off the bottom of the window moves up, and a menu
still taller than the window (a small window; a phone's finger-sized rows)
is cut to it and scrolls: arrow bands at its ends move it a row, the wheel
or a drag scrolls it, and the arrow keys keep the lit row in view. A press
on a row of such a menu acts when it comes up without having dragged, so a
finger can scroll it without choosing what it lands on; a slider's row
takes the pointer at once. One geometry (`drop_box` in `menu.c`) serves the
drawing, the hit-testing and the dirty rectangle. Menus that fit are drawn
and behave as before.

The menu draws at a size multiple (`menu_scale`, `MEMORIES_MENU_SCALE`, View >
Menu size): bar, rows, marks, font and the HUD all scale together, and the
window is sized for the bar it gets. Automatic (0) follows the window height
(`Menu_AutoScale`): 1 below 1200 rows (including a 4x window), 2 at 1200 rows
and above (including a 4K display). This is one step smaller than the original
automatic size, with a minimum of 1; explicit 1x–4x choices are unchanged.
`MEMORIES_SDL_SCRIPT` accepts `frame:shot` to save the composed
window, which is how the menus are checked, `frame:key:alt+<name>` to
send a key with Left Alt held (`alt+return` is Alt+Enter; `kp_plus` and
`kp_minus` are the keypad's + and -, `f5` saves a state), and
`frame:keydown:<name>` / `frame:keyup:<name>` (or `down` / `up`) to hold a
key across frames (a `key` is pressed and released in one pump, before the
game reads the pad; `s` is Circle and `x` Cross by default), which is how
Japanese buttons was checked through the keyboard; `f8` is one of the names.

### Loading screen (`platform/loading.c`, `Platform_ShowLoading` in `sdl.c`)

A big mod makes the start take long (More Cards 1.61: about 13 s on Windows,
minutes on a phone), and until now the window stayed empty all that time.
When the start-up has taken more than half a second (`LOADING_DELAY_US`) the
window shows a dark screen with one line of what is happening ("Cards 432 of
1588", "Fusions 2000 of 9000", "Reading mods 1 of 4") and, when the total is
known, a progress bar; a start under half a second shows nothing, not a frame,
so it is as before. There is no setting; `MEMORIES_LOADING_DELAY_MS=<ms>`
(0: from the first step) replaces the half second to look at the screen on a
quick start.

- **Two-phase load.** `Menu_LoadSettings` is two halves now,
  `Menu_LoadSettingsWithoutMods` and `Menu_LoadMods` (`Mods_Load`: scan,
  `Mods_CheckManifest`, `apply_overrides`, `activate`). `Platform_Open` (sdl.c)
  does the first, opens the window and the renderer, then `Menu_PrepareFont`
  (the font the screen needs, which `Menu_Init` then keeps), `Loading_Begin`,
  `Menu_LoadMods` and `Menu_Init`. Without a window (headless) it reads the
  mods at once, in the old order; the settings reload (`ACT_RELOAD_SETTINGS`)
  and the x11 backend call `Menu_LoadSettings`, both halves. What reads mod
  state was checked: `Menu_Init` (language items read language packs and the
  disc, not mods), `Menu_SetHdPicture`, `GlPicture_Init` (the texture packs
  are mapped by generation, as for a live change) and `create_window` do not.
  `Mods_SetPointer`, `Mods_SetMouse` and `Mods_SetOverlaySink` are set before
  the mods are read now instead of after; a mod reaches them only once the
  game runs.
- **Steps.** `Loading_Step(what, done, total)` is called from the loops the
  start-up already runs on the main thread, before the game's own stack:
  `scan` (per manifest, before and after the parse, since one huge `mod.json`
  has no loop inside to step from: the label stays while it parses and the
  events are pumped on both sides), the apply loops of `Mods_Load` ("Checking
  mods", "Preparing mods", "Starting mods"), `Cards_Build` (per card entry,
  with a total counted first, then Duelists, Tables, Stars, Packs, Tower), the
  duelist, portrait, drop and deck folders, the fusion and equip lists. With
  nothing due it is a clock read (the Windows one reads the counter's
  frequency once). `loading.c` only decides when to draw (`LoadingPace_Due`:
  nothing before the delay, never within 50 ms of the last draw, a new `what`
  at once past that, the same one at most every 100 ms); the drawing is the
  sink's, so `tests/pc/loading_test.c` runs it with a fake clock. A stage
  label skipped for the 50 ms floor is not drawn later by itself, and a stage
  with no step inside (`Text_Build`) shows only its label.
- **Before the delay.** A manifest over 1 MB is one blocking parse with no
  loop to step from, so `read_manifest` calls `Loading_Show` ("Reading mod
  <folder>") before it: drawn at once, whatever the delay (50 ms floor
  only), and the delay is over from then on. Nothing else uses it, or a quick
  start would flash the screen. The window's mode (`apply_display_settings`:
  a phone's immersive fullscreen, a desktop's fullscreen or borderless) is
  applied before the screen's first draw, so it is not drawn in bars and then
  moves; the screen takes the window's size each time it draws. That call
  comes before `Menu_Init` and the one after it stays: it is idempotent, so a
  fullscreen or borderless desktop (and always Android) runs it twice.
- **Drawing.** `Platform_ShowLoading` draws into a picture of a fixed size
  (960x540 pixels for a 16:9 window, the same area in the window's shape
  otherwise), in the Mods window's colors and the menu font, stretched to the
  window by a texture of its own: desktop GL (the same quad as `show`) or the
  SDL renderer (Android's OpenGL ES). It does not touch the picture, the
  overlay or the layout, none of which exist before the first frame;
  `Platform_EndLoading` frees it and the game's first frame replaces it.
  On Android the window's surface comes a moment after the window, and again
  after the immersive-mode change, and a frame presented before that never
  reaches the display, so the first draw first pumps events until the window
  is shown and its size has held for three checks (15 ms apart), at most
  500 ms, then presents the first frame twice. Not while the app is in the
  background (nothing is drawn then, and no wait). The first draw logs one
  line, `memories-pc: loading screen: first draw, WxH (window WxH): "<line>"`,
  once per start, to tell from a log that the screen was up.
  Headless runs never begin it; the x11 backend's `Platform_ShowLoading`
  answers -1.
- **Events.** Each draw calls `SDL_PumpEvents`, which keeps Windows from
  calling the window not responding and Android from waiting on input, and
  leaves the events queued for the game's own pump. `app_event` (the watcher
  that sees every event) notes the close button, `SDL_EVENT_QUIT` and a
  phone's Back, and a render device reset, while the screen is watching.
  A quit leaves by the game's own exit (`quit_while_loading` in `main.c`:
  the exiting flag, `Platform_StopTimers`, `Mods_Shutdown`, `exit`) without
  the quit question, nothing being lost yet. After a reset the screen's
  texture is dropped, not destroyed, and made again on the next draw; the
  event stays queued for the game's pump (`reset_renderer`). While the app is
  in the background nothing is drawn. `Platform_EndLoading`, when a draw
  happened, drops the key, text, mouse (not the device events), finger,
  joystick and gamepad input of the wait so a tap or a stick's drift is not
  replayed into the first frame; window, quit, device and background events
  stay. A Back pressed after the last draw and before `Loading_Finish` is
  dropped with the keys, so it has to be pressed again.
- **Windows.** The window now exists while the mods are read, where before it
  did not. Events are pumped only when a step draws, so a long stretch with no
  step in it (one huge HD pack, a slow code mod's init) can still make Windows
  call the window not responding after about five seconds.
- **Names.** `Loading_Begin`, `Loading_Step`, `Loading_Show`,
  `Loading_Finish`, `Loading_SetQuit`, `Platform_ShowLoading` and
  `Platform_EndLoading` are port globals, so a code mod
  can bind them like every other.

### Screenshots

**F12** (and File > Screenshot) saves the source picture, **Shift+F12** the
composed window (menu and HUD included), as `<yyyy-mm-dd-hhmmss>-<frame>.bmp`
in `MEMORIES_SCREENSHOT_DIR` or the user folder's `screenshots/`. The
picture is the frame at the internal scale (320x240 at 1x, 640x480 at 2x,
1280x960 at 4x; the widened picture in widescreen), before the filter, the
colour settings and the menu. At 1x and on the software GPU the frame is in
`picture_pixels`, which F12 saves as it was presented. With the OpenGL pass
(`gl_picture.c`, internal scale 2x and up) the picture lives only in GPU
textures and `picture_pixels` is never filled, so F12 read it black at 2x
and 4x until `Platform_Screenshot` read the shown area back from the texture
(`GlPicture_ReadShown`, the picture's or the widescreen target's) when the
key is pressed. Nothing is read per frame: each present only notes which
texture and area it showed (`pass_shown`). Shift+F12 is taken by the next
`show()` from the back buffer before the swap, so it was always right at
every scale. `tests/pc/screenshot_scales_runtime.py` drives the game in a
window at 1x, 2x and 4x (the OpenGL pass and `MEMORIES_GL_PICTURE=0`) and in
widescreen at 2x, presses F12 and the script's `shot` at one frame, and
checks each file against the control channel's own picture of that frame
(size, not black, 40x30 thumbnail within a few levels).

### Rewind (removed)

Rewind (hold F8, `rewind=1`) was taken out on 2026-09-28. It wrote the
whole 7.5 MB save state to memory every 10 presented frames and XOR-encoded
it into a ring, about 2 ms on the game's thread each time; at 200% speed a
frame has 8.3 ms, and those frames were the ones that ran over (a duel at
4x with 3D Monsters showed 104-118 frames/s instead of 120). `SET_REWIND`
stays in settings.h, retired, so mods keep their setting numbers; a
`rewind=` line left in `settings.txt` does nothing (it is kept in the file as
an unknown line). `serialize` still writes the stack chunk last.

### States in memory (replay seek, #523 part 3)

A replay's seek (notes/replays.md) takes save states into memory, not files:
`Memories_StateSaveToMemory` and `Memories_StateLoadFromMemory` (state.h)
run the same `serialize` and `apply` as `save` and `load`, with the same
checks, through a memory sink in `Memories_StateWrite` (state_io.c). Only at
a state point (-2 otherwise), and a tower mod's ban is not asked: no hotkey
reaches these. `state_pages.c` cuts each image into 4 KiB pages per chunk;
a page equal to the one at the same place of the image before is kept once
(refcounted), and an image is put back together into one buffer to load. An
allocation that fails drops that image and says so; nothing crashes. The
control channel's `savemem` and `loadmem` (notes/agent-control.md) are the
way in for agents and tests.

Measured on 2026-12-02 (i7-8700K, headless, below-normal priority; medians
of 8 saves and 9 loads; the places reached with `yfm_control`):

| | title | map | duel | 3D battle |
|---|---|---|---|---|
| serialize, i686 / x64 (ms) | 0.88 / 0.75 | 1.42 / 0.67 | 1.29 / 0.64 | 1.08 / 0.75 |
| apply with its checks, i686 / x64 (ms) | 1.69 / 1.14 | 2.36 / 1.18 | 2.56 / 1.05 | 1.73 / 1.13 |
| cut into pages, i686 / x64 (ms) | 2.57 / 0.92 | 3.58 / 0.86 | 2.87 / 0.81 | 2.65 / 0.97 |
| pages unchanged after 5 s / 10 s | 83% / 83% | 98% / 99% | 98% / 97% | 90% / 90% |
| new bytes after 10 s | 1.34 MB | 43 KB | 186 KB | 740 KB |
| uncapped fps, i686 / x64 | 3057 / 3351 | 344 / 416 | 821 / 900 | 814 / 922 |

- **Size:** 8,001,033 bytes raw on Windows i686 (1,985 pages) and
  8,009,153 on x64 (1,987 pages); the title's image is 32 bytes longer.
  The A22 (arm64) is not measured yet: that comes with the Android PR.
- **Gaps between state points:** the longest is 5 VBlanks, in the opening
  (VBlank 623). Measured by stepping one VBlank at a time and saving at each
  stop (opening 900 stops, deck build screen 500, duel 900, animated 3D
  battle 900: 5, 1, 1 and 2 VBlanks at most) and with `MEMORIES_TRACE=state`
  over the full-duel, first-duel, build-deck-add, credits, dark-hole and
  menus replays (5 at most). A seek runs at most that far past a checkpoint
  before it can stop; the checkpoint interval, not the gaps, sizes it.
- **Memory, 32-bit:** with the x64-data-mods fixture's mods in a duel the
  game holds 147 MB private. Eight images saved one after another took
  8.4 MB (the first 8.03 MB, then 50-58 KB each): 174 MB private after a
  load, with 1,270 MB as the largest free block of the address space. A
  128 MiB budget, extrapolated, puts it near 300 MB: it fits.
- **What it means for a seek:** a checkpoint costs about 3.5-5 ms on the
  game's thread on i686 (serialize and cut) and under 2 ms on x64; one every
  10 s of play is under 0.1% of the time. Sharing pays: on the map and in a
  duel a checkpoint 10 s on adds 40-190 KB, not 8 MB.

### Cheats

**Game > Cheats** (`src/pc/debug/cheats.c`). Every row is off, or at the
console's value, until the player picks it; nothing changes on screen before.

The rows that change the save (Give, Unlock and Set StarChips) do nothing
until a game is started or loaded, and say **Load a save first** instead
(`Cheats_SaveLoaded`: the save workspace holds a deck, the same test as
Deck slots and `MEMORIES_DEBUG_CHEST`). Before that the workspace is scratch,
and on a new game it becomes the save when the name entry closes.
Give also covers the cards mods added (their trunk is kept beside the save,
[More cards](more-cards.md)). It refuses while Build Deck, or its screen
before a duel, is open, and says **Leave Build Deck first**
(`Cheats_ChestOnScreen`): that screen lists its own copy of the chest and
writes it back over the save as it closes, so cards given meanwhile were
neither listed nor kept. `MEMORIES_DEBUG_CHEST` waits for the same. The settings
rows (LP, free spending, the CPU's hand) change nothing in the save and work
at any time. Starting LP is 1 to 65535 (`cheat_life_points`,
`MEMORIES_CHEAT_LIFE_POINTS`; the menu offers 1000, 4000, 8000 and 9999); at
the console's 8000 a mod's `limits` decide the start instead, and any other
value comes first. Set StarChips and `MEMORIES_DEBUG_STARCHIPS` stop at the
game's 999999, or at a mod's `limits` (notes/gameplay-tables.md).

### Back to the title screen

**Game > Restart game...** is the player's way back to the title without
closing the program, like a console's soft reset. It first asks "Restart the
game? Unsaved progress is lost." with Yes and No. No is focused and last, so
Enter and Escape both keep playing; the game keeps running behind the
question. Every notice also answers a controller: the D-pad moves the focus,
Cross presses the focused button and Circle the last one (the other way round
with View > Japanese buttons), and while one is up the game gets no pad input,
getting it back once everything is released (`Menu_NoticePad`,
`ControlsRuntime_Hold`). Yes makes the same request as Debug > Jump to > Title Screen
(`TitleJump_Confirm` in `title_jump.c`), and both items are enabled and
dimmed together. A Yes given after the game reached the title by itself is
dropped. It does not boot the game again (logos and intro): that would mean
resetting the whole guest (RAM, VRAM, SPU, disc) under the running C code,
while the title is what a player restarting wants.

The credits are the exception: from them both items restart the program
(`Platform_RestartGame`, the language change's restart), and the game boots
again. Retail never leaves the credits but by a reset, and their
presentation takes over what only the boot before `Main_Init`'s `setjmp`
sets up. Its first step moves the music buffer into its own area
(`SD_SetMusicTrackBuffer(D_80010034)`, `model_intro_controller.c`) and only
its last step moves it back, so a jump during the credits left the sound
driver's VAB header (`D_8009B458` + 0x4A8, the buffer + 0x50) in memory
that the next screens load over. The first duel's music then read a program
table out of it: a player's Free Duel after Restart game in the credits
crashed in `func_8004ADE8` reading 0x80549544, and the minidump holds the
header pointer 0x80185D24, `D_80010034` (0x80185CD4) + 0x50. The
presentation also uploads over resident VRAM palettes, the Build Deck
trunk's among them (green instead of blue), which only the boot puts there.
A restart keeps the settings file and the saves; what is not saved is lost,
as with a reset, and the credits come after their save.

Debug > Jump to > Title Screen leaves whatever is running for the title, the
way the retail game leaves a campaign loss. `Main_RunGameOver` fades the
music and the screen out, asks for the title menu (`D_8009B268 = 1`,
`D_8009B26D = 0`, mode 8), and longjmps to the point `Main_Init` set up after
the boot sequence. From there it resets the frontend runtime, loads the
main-menu package and runs the title again. The platform's `title_jump.c`
dispatches that sequence through `src/pc/overrides/title_jump.c`, after
`DebugMenu_Exit`'s `DisplayObject_Reset` and `func_80035A64`, with the
disc left idle first. That way, no transfer the old screen asked for lands on
the title's package. While the save slot menu is open, the request waits
for it to close, so the menu is never left drawn over the title.

Debug > Jump to's other items (Debug Menu, Free Duel, Build Deck, Library,
Password, Map, Options, Credits) and the control channel's `jump` take the
same way out, then the title gives way at once to the game's own debug
menu, whose entry for the screen is taken as Cross would take it; a duel
(channel only: it needs an opponent and a deck) is armed as the Free Duel
screen arms one. See [Agent control](agent-control.md), step 6.

The request is only taken between two mode runners. A `MEMORIES_PC` hook in
`Main_Loop` polls after each frame. That is the one point where no runner is
half way through a step, and where no nested frame loop is on the stack
(a fade, a disc wait).
The item is off while the title's own loop (`Main_RunFrontendLoop`) runs,
before `Main_Loop` starts and after every return, including a normal game
over or debug-menu exit. It is also disabled during the jump's disc wait and
fade, so another click cannot reset the following game. At the title, a
request would otherwise wait for the next screen. Progress not saved is
lost, as with a reset.

Save states carry the item's enabled state and discard pending UI requests
on load. `pc_title_jump` tests title entry, save-menu deferral, repeated
requests during a jump, state restoration and Restart game's Yes and No.

`MEMORIES_TITLE_AT=N[,N...]` makes the request at presented frames N, for
checks. Requests scheduled while the item is disabled are consumed and
ignored at that frame. Checked headless: the jump works from a campaign duel,
and so do two jumps, each followed by New Game played to the duel again. It also works from
eleven screens reached with `MEMORIES_MODE_AT` from the options case: debug
menu, campaign, Library, map, Free Duel, Build Deck, name entry, Password,
Options, game over and Trade. After each one, the title and then the main
menu on Start come back pixel-identical. In the credits, a request made while
their save slot menu was open waited, and the jump (now the restart) came
once Cross had saved to a slot. The restart from the credits was checked
headless with the options-case input, `MEMORIES_MODE_AT=1000:15`, the save
declined, `MEMORIES_TITLE_AT=2000` in the credits scene and
`MEMORIES_RESTART_ENV` driving the new game: Load, Free Duel, Simon Muran,
the Build Deck trunk and the duel. Before, the trunk was green and the duel
crashed as the player's did (`func_8004ADE8` reading 0x80549544, with and
without the player's mods); after, the restarted game's frames at the trunk
and in the duel are byte-identical to a fresh launch's, and so are they
after the credits' own end. By mouse (`MEMORIES_SDL_SCRIPT`), the item jumps from a duel and
is disabled at the title. Restart game was checked the same way in a
campaign conversation reached with the `duel-hand-camera` smoke input: No
closed the question and the game went on, Yes brought the title back with
the item dimmed there. 2P Duel setup forced by `MEMORIES_MODE_AT` stops
presenting frames right after the switch, with or without this change.
Reached from the menu with no saves, it stays in the title's loop.

### Deck slots

Game > Deck slots (F6) keeps up to ten decks beside a save. Switching to one
takes one step, for example between a farming deck and the campaign deck.
The game has one deck: the forty ids at the start of the save state. Its
trunk counts only the cards outside that deck, and Build Deck moves a card
from one to the other. Using a kept deck therefore puts the current forty
back in the trunk and takes the kept forty out (`src/pc/saves/deck_slots.c`).
It is refused, with the reason, in three cases:

- a kept card is in neither the trunk nor the deck ("Missing 3 x Mystical
  Elf");
- a returned card would take the trunk past the 250 a byte of it holds. The
  game's own return to a full trunk drops the card;
- the slot is not forty cards this game has, at most three of each.

One slot is **active**: the one holding the save's forty cards. It is not
written anywhere; each time the decks are read, the active slot is the one
whose deck the save has (the one the screen last made active, if it still
does). A deck in no slot takes the first empty one.

The decks are a draft kept with the save. Using a deck, making one or
clearing one changes the draft, and so does leaving Build Deck: the active
slot takes the deck Build Deck wrote, when it is forty cards (the not-ready
way out can leave fewer, and then the slot stays as it was). The file is
written only when the game is saved through the save slot menu, and read
again when a save is loaded (`SaveMenu_SaveCount`, `SaveMenu_LoadCount`).
So the decks go with the save: a game left unsaved loses its deck changes
with the rest. A save state holds the draft (the `deck-slots` chunk); a
state from before it reads the file. A restored draft is written on the next
game save even if it was clean in the snapshot, since the file may have
changed afterwards. Loading a state also closes any old deck picker.
The screen shows "saved with the game"
while the draft differs from the file.

The screen (`deck_menu.c`) is drawn in the overlay like the save slot menu.
It is read from the pad, or the keys mapped to it: Cross uses a deck (on an
empty slot, it makes a new one, a copy of the current deck), Triangle clears
a slot other than the active one, Circle or Esc closes. While it is open,
the game gets no buttons, and it gets them back once the button that closed
the screen is released, so the game never takes that press as its own.

Build Deck opens with it. `Main_RunBuildDeckMenu` asks
`DeckMenu_BuildDeckEntry` before it copies the deck (`func_800323F8`):
while the list is up, the mode is not set up yet (0x40 clear), so Build Deck
has no copy yet. An incomplete deck bypasses the picker so it can be repaired. Cross picks the deck to edit, which becomes the active one,
and Build Deck is then set up from the save. Circle goes back where Build
Deck was entered from (`D_8009B269`), as its own way out does. As Build Deck
leaves, `DeckMenu_BuildDeckLeft` puts the deck it wrote in the active slot.

The chest a campaign duel opens first (`Main_RunDuel`'s step 0, the same
Build Deck screen) takes F6 the same way: it is left through step 4, whose
confirm there has no EXIT, so a short deck cannot reach the duel; then
`DeckMenu_DuelChestLeft` sends the duel back to step 0, where
`DeckMenu_DuelChestEntry` shows the list (Circle keeps the deck) before the
chest again. The duel's own way in is unchanged: the list shows only after
that F6.

In Build Deck, waiting on a pane, F6 (or the menu item) goes back to the
list: Build Deck is left the way Circle leaves it (step 4,
`func_800339D0`, which writes the deck back) and entered again to the list
instead of returning. With fewer than forty cards, that step asks first, as
the game does. Its BUILD DECK goes back to editing and drops the list. The
shop's EXIT leaves with the deck short, and then the game itself refuses the
campaign ("YOU MUST PREPARE A DECK..."). The list is not shown for a deck
short of forty: Build Deck opens straight on it to be finished, since no
deck can be used in its place. Nothing here makes a deck short of forty:
slots hold forty cards, and a deck is used only when it checks out.

The screen opens with a game loaded, on screens that keep no copy of the
deck:

- the main menu with Campaign. It runs in the title's own loop until the
  player first leaves it, so `Main_RunFrontendLoop` polls there too. The
  title's menu, or a save left in the workspace by a jump to the title, does
  not count: the entry byte `gMain_bMenuID` is 5 or more only on the loaded
  one;
- the campaign map;
- a card shop's menu (Save / Build Deck / Return to Title / Leave Shop)
  while it waits for a choice: the only way to Build Deck in the present,
  which has no map (`Script_OpSavePrompt`, scene-script command 13);
- Free Duel's opponent select;
- Build Deck, as it is entered, and from a pane (above).

Changes are made where `Main_Loop` or that loop is between two steps.
Elsewhere, the screen says where it opens. The setting `deck_slots`
(Game > Use deck slots) turns all of it off: Build Deck, the shop's menu and
the file are then the game's alone.

The card shop's own menu also offers it: DECK SLOTS under BUILD DECK.
`Script_OpSavePrompt` asks `DeckMenu_ShopMenu` as it makes the menu (a row
taller) and hands the choice to the screen; the rest of its code keeps
numbering its four entries (`DeckMenu_ShopChoice`). The menu's text,
string 0x11, is the retail listing with the line added, compiled as a
mod's text is (`Text_CompileOwn`) so its `{choose}` jumps land. The game
keeps four entries' worth of enabled bits (`Text_HandleChoiceCommand`), so
wherever it sets the menu's choices up (after its text, the memory card and
the title confirm) `DeckMenu_ShopRestore` moves the cursor and enables all
five entries. It does not reuse a nested prompt's enabled mask. The
`deck-shop` save-state chunk keeps whether the menu has the extra entry
and rebases pointers into its compiled text before restoring game memory,
so loading a shop state also works in a fresh process. With the setting off the menu is the game's. A
translation's string 0x11 gets the entry too, in the translation's words
(string `FE10`, [translations](translation.md#the-ports-own-strings)), when
its menu is four plain lines and the five fit the box's 44 letters (79 with
a PAL language on, whose text entries are the PAL game's 800,
[translations](translation.md#the-official-languages)); else it
keeps the translation's four. Checked on a save in the tournament's
shop: the setting off is pixel-identical to master (the menu, and the cursor
on LEAVE SHOP); DECK SLOTS opens the screen, and Circle brings the menu back
with the cursor on it; LEAVE SHOP has its normal highlight and leaves;
RETURN TO TITLE's No returns to it; SAVE cancelled, then LEAVE SHOP;
BUILD DECK opens.

The slots are kept in `decks/<duelist code>.txt` in the user folder, one
file per game, as text. Each line is `slot: forty cards`, a retail id or, for
a card a mod adds, its identity, because those ids change with the mods
applied. A line that does not read as forty cards leaves its slot empty, and
the log says so. Card names come from the game's own text lookup and glyph
table.

`MEMORIES_DECKS_AT=N[,N...]` opens it at frames, for checks. `tests/pc/deck_slots_test.c`
covers the rules and the file. These were checked by driving the pad on a
save loaded through the save slot menu:

- a deck kept in slot 1 and another used from slot 2. The saved game then
  holds slot 2's deck, and each of the 722 trunk counts is exactly what the
  swap should leave;
- the missing-card refusal with the card's name, and an invalid slot;
- the screen on Free Duel's opponent select;
- F6 and the menu item, which are off on the title's menu and with the
  setting off, and Esc closing the screen without quitting;
- Build Deck from the main menu: the list first, slot 2 picked, Build Deck
  set up with its deck; left, the decks file unchanged until SAVE;
- an empty slot picked (a copy), left, then SAVE and Overwrite: the file
  gains the slot; the same without SAVE: the file is unchanged;
- the active deck picked, a trunk card swapped for a deck card in Build
  Deck, left, SAVE: the active slot has the swap;
- a new slot left unsaved, F5, then a new session loading that state and
  saving: the file gains the slot (the draft came with the state);
- Build Deck from the card shop: Circle on the list goes back to the shop,
  a deck picked opens Build Deck, which returns to the shop;
- the setting off: Build Deck from the main menu and from the shop
  pixel-identical to master.

### Language (Game > Language)

Game > Language puts the game's own European translations in the US game:
English (US), the default, English (Europe), Français, Deutsch, Italiano and
Español. Their text ships with the port, one listing a language in
`languages/` (`en-eu.txt`, `fr.txt`, `de.txt`, `it.txt`, `es.txt`), which
the build copies beside the program and the release packs; no PAL disc is
needed. The packs are the port's own reading of the PAL discs, written by
`tools/pc/export_languages.py` (below); they are the one exception to
"nothing of the game in the repository", text only, as the team agreed.
The port reads `languages/<name>.txt` beside the program, else in the
current directory. When a pack is not there, a PAL disc is read instead:
any `.bin`, or the `.bin` a `.cue` names, in `game/languages` or
`game/pal` beside the US disc (also beside the program or in the current
directory), found by what it is, never by its name (SYSTEM.CNF's
SLES-03947 to 03951 and the language pack's three file ids in WA_MRG);
each language from its own country's disc first. `MEMORIES_LANGUAGES_DIR`
names one folder to look in for both packs and discs, instead of all
those. A language with neither is greyed in the menu and named in the log
(`MEMORIES_TRACE=menu`).

The choice is the `language` setting (0-5, `MEMORIES_LANGUAGE`), saved at
once and taken up at the next launch, as a translation mod is: the menu
offers Restart now, Later or Cancel. A mod's translation stands over it
string by string. What the text is and how it is read and spaced is in
notes/translation.md, "The official languages" (src/pc/text/language.c,
pal_text.c; the spacing hook in text_box_build_step.c).

**The packs.** `python3 tools/pc/export_languages.py --discs game/pal`
writes them again from the five PAL discs, with a built game (it runs the
game with `MEMORIES_EXPORT_LANGUAGES=<folder>`, which writes each
language's listing from the first source that has it and exits, so the
packs are byte for byte what the disc source gives). `--check` compares
instead of writing: `--discs game/pal --check` says the committed packs are
what the discs give, and `--discs languages --check` that the port reads
the packs back unchanged. They are UTF-8 with LF line ends
(`.gitattributes`); a carriage return an editor adds is dropped on reading.

Tested: CTest `pc_pal_text` (a made-up pack); both `--check`s; with only
the packs beside the program (`MEMORIES_LANGUAGES_DIR` on an empty folder
for the discs' side, and the default run, whose log names
`languages/es.txt`), Spanish, French and German in the game: the name
entry, Simon's talk and his choice, the duel's hand, the Library's card
view, RESULTS (whose pages stay English in phase 1) and the card drops'
list (`11 CARTAS MÁS`, `PÁGINA 1 DE 2`, `NUEVA`, the accented capitals of
the small letters); HD text (the Forbidden Memories HD mod's setting, at
Internal 2x) against it off, with Spanish in the Library's card view: the
smooth letters, `ú` among them. In a window: every language enabled with the packs,
all greyed with an empty `MEMORIES_LANGUAGES_DIR`; choosing Español and
Restart now started the game again in Spanish from the pack. The six
smoke cases are unchanged with English (US).

### Present pass (Video > Color)

The OpenGL presenter can draw the game picture through one fragment program
(`src/pc/render/present_pass.c`), under the menu and the HUD, which are not
filtered. The program runs where the picture's quad is drawn in `show()`
(`sdl.c`), both for the OpenGL picture and for the one the CPU uploads, so
it works at every internal resolution and in widescreen. The effects are
settings that are off at their defaults:

- Brightness, Contrast, Saturation and Gamma (percent, 100 leaves the
  picture alone). They are applied in that order in the shader: gamma,
  contrast about mid grey, brightness, then saturation against Rec. 601
  luma. The sliders are in Video > Color, with Reset.
- CRT scanlines (Video > Effects, `crt`). There is one scanline per line of
  the console's picture: 240, the source height over its nearest multiple
  of 240, so the lines match at every internal resolution. Each line is
  darkened towards its edges, and an aperture grille is drawn over window
  pixels, with the lost brightness given back.
- Reduce flashes (Video > Effects, `reduce_flashes`). The picture's average
  brightness may rise by at most 2.0 a second (black to white is 1.0). A
  frame that brightens faster is darkened as a whole to that rise, and
  darkening is never held back. Small moving things barely change the
  average, and the game's own fades are slower than the limit. The rate is
  timed in real time, so it holds at every speed. Without framebuffer
  objects, only this effect is unavailable.
- Sharp bilinear (Video > Filtering, `filter=2`; Nearest is 0, Smooth 1).
  Each texel is drawn as a flat block of whole window pixels. Only the
  window pixel a texel's edge falls inside blends the two neighbouring
  texels. So an uneven scale, such as 4:3 at 4.5x on 1080 lines, shows
  texels of equal width without bilinear's blur. At a whole scale every
  window pixel samples its texel's centre, so it is identical to Nearest.
  At a scale ending in .5 some edges fall exactly on a pixel's centre, and
  rounding decides whether that column blends or not. xBR takes precedence
  over it.
- xBR pixel smoothing (Video > Effects, `xbr`). The picture is read through
  xBR level 2 (written from its published rules, in the same program). A
  texel's corner is cut along a 45, 30 or 60 degree edge found in its
  neighbours and filled with the nearer neighbour's color. The cut is
  antialiased over one window pixel, so it works at any window size.
  - At internal resolution 1x it works on the finished picture's texels,
    and replaces Smooth and Sharp bilinear filtering while it is on.
  - At 2x and up (the OpenGL picture) it works on the textures instead, in
    `gl_picture.c`: each textured primitive's texels go through the same
    rules as it is drawn, so sprites, fonts and 3D textures are smoothed
    at the internal resolution, over whatever lies under them, and the
    picture is not smoothed again (Filtering still applies to it).
    Transparent texels count as one color
    far from all others, so a sprite's outline rounds too, and where a
    corner is filled with transparency nothing is drawn. A primitive only
    sees its own rectangle of texture (the edge repeats past it), so a
    picture made of several rectangles shows no seams. HD text and texture
    pack images are left as they are. A texel like the four beside it is
    drawn after five reads, so at 4x the duel's replay time stays within
    its noise (about 2 to 3.5 ms here, on or off). The neighbourhood is
    kept as 25 words and each color made from its word where it is read,
    the outer 16 fetched one by one: a phone's GPU (Adreno 660) keeps an
    array of 25 colors filled in a loop in memory, and the Free Duel screen
    at 4x took 120 ms a frame (7.5 frames a second, 27 at 2x). Now 44 at 4x
    with 2x anti-aliasing and 60 at 2x, the picture the same pixel for
    pixel (on the phone, and on NVIDIA against the base build). Named
    variables instead of any array ran faster still but that driver then
    read some texels as transparent (black corners).

While every effect is at its default, the pass is not used, and the picture
is drawn by the fixed-function quad exactly as before. The SDL_Render
fallback (no OpenGL) has no pass: there Video > Color, CRT scanlines,
Reduce flashes and Sharp bilinear are dimmed with the reason beside them
("needs desktop OpenGL", "needs OpenGL ES 3": `Menu_SetPresentPass`).

**On OpenGL ES 3 (Android, below)** the same programs run in the context
SDL's renderer draws in: `es_show_filtered` (`sdl.c`) flushes the renderer,
clears the window and draws the picture into it through the pass, and the
renderer then draws the menu over it. No texture or copy is added, and with
every effect off nothing of it runs. The source is `es_shown`, or at
Internal 1x the software GPU's pixels in a texture of its own, red and blue
exchanged by its swizzle. A sampler object sets the filter, since SDL
remembers the one it set on its texture. `present_pass.c` picks the profile
when it starts (`PresentPass_InitCore`, `PresentPass_InitEs`): GLSL 1.20 and
fixed function, 1.50 on macOS, 3.00 ES; the last two share a vertex buffer.
The flash level is kept in `GL_RGB10_A2` there, the most bits ES 3.0 can
draw into. xBR is not part of it: over the whole screen it took the A22 to
21 frames a second, so at 1x its row says "needs Internal 2x", as before.
Checked (2026-12-12), `MEMORIES_GLES=1` against desktop GL on Mesa, at 1x, 2x
and 4x: at most 24 pixels of 691,200 differ by more than 2 levels; the same
after `MEMORIES_TEST_GL_RESET`; over the full-duel replay the biggest rise
in brightness is 0.42, and 0.26 with Reduce flashes, on both. On the A22
every effect holds 60 frames a second at Internal 4x.

On a phone (2400x1080) with Integer scaling, Internal 4x
shows the 1280x960 picture pixel for pixel, so Filtering has nothing to
filter there; at 1x and 2x, or with Fit to window, Smooth shows.

### Speed, frame rate and vsync

Three independent controls (`platform.h`, `platform_common.c`):

- **Game speed** (`speed`, `MEMORIES_SPEED`, Game menu, 25-400 or -1) scales
  the game clock: VBlanks, disc timing and SFX run that much faster, so 200%
  is 119.88 game frames a second. Music sequencing runs on real time and
  keeps its tempo. Tab holds 400% while pressed; P pauses; `.` steps a frame.
  Uncapped (-1) fires a VBlank whenever the game waits for one.
- **Frame rate** (`fps`, `MEMORIES_FPS`, Game menu) is how many of those game frames
  reach the window: 0 (default) follows the display's refresh rate, -1 shows
  every game frame, or a number. Presentation is paced on a fixed grid apart
  from the game clock, so a cap of 60 at 400% shows every fourth frame and
  the game never waits for the window. Frames that are not shown still poll
  input and the menu.
- **VSync** (`vsync`) blocks the present on the display. That may only pace
  the game while game frames come no faster than the display refreshes;
  above that (200% on a 60 Hz display, or uncapped) the backend presents
  unsynced and the frame-rate cap alone limits presents. At 100% on a 60 Hz
  display the swap paces the game: the game's VBlank comes when a swap that
  waited for the display returns, and the next a refresh later (less a 64th,
  so a driver that queues swaps fills its queue and starts to wait), and a
  cap at the refresh or above drops nothing. It used to come a refresh less
  1.5 ms after every swap, which added whatever the game and the present
  took past 1.5 ms to every frame: 45 fps with widescreen, the CRT pass and
  a model mod on an older PC.

`VSync(0)` presents, then waits for the next VBlank after entry. It must
not return at once because a VBlank passed since the previous call:
`Graphics_SyncFrame` resets the game's own VBlank counter to -1 just before
calling, and `Input_UpdatePads` takes a counter still at -1 as a lag frame
and publishes every press a second time on the next frame. A catch-up
variant was tried and doubled inputs at 300%. A frame that overruns its
VBlank therefore costs a whole slot, as on the console; 200% and 400% hold
their rates because presents are cheap on the accelerated path (below).

The counter must equal exactly 0 at `Input_UpdatePads`, and a value above 0
doubles presses as well (retail defers that frame's pressed and repeat bits
and publishes them again on the next frame: one tap of Down moved the title
menu's cursor two places, with keyboard, gamepad or wheel alike). On the
console exactly one VBlank callback runs between that reset and the return
of `VSync(0)`: VBlanks a slow frame runs past interrupt it while it computes
and draws, so `Graphics_SyncFrame` counts them (`D_8009B0D8 = 2`) before the
reset. The cooperative clock used to take them only at `VSync(0)`'s entry,
after the reset, and several at once after a present or a host hiccup longer
than two VBlank periods. Two service points restore the console's order: `DrawSync` runs
what the clock owes (`Platform_ServiceClock`), which `Graphics_SyncFrame`
calls just before its read, and `VSync(0)` holds the clock to one VBlank
until it returns (`Platform_LimitVBlanks`); the rest wait for the next
service point. Neither steps time, so deterministic runs are unchanged. When
the host cannot keep up, a frame now shows the overrun the console's way
(the next frame advances two VBlanks' worth, `D_8009B0D8 = 2`) instead of
catching up with extra frames; 400% on a loaded machine keeps 240 VBlanks a
second at fewer game frames.

The HUD (F3) shows game frames a second and shown frames a second; with
`MEMORIES_TRACE=frames` the same appears every 120 frames with the clock
rate, VBlank rate and sequencer rate, and the spread of the time between
two `VSync(0)` returns (`frame interval`); every 600 VBlanks how late they
came against when they were due (`VBlank lateness`).

`the scripts took N us of the last frame` comes for a frame in which the mods' Lua alone (hooks, events, callbacks and
`yfm.work`) took over 8 ms, and `spike at frame` for one whose game or present took over 20: a stall with the second and
without the first is not a script's.

Where a frame's time goes, from the same channel (Debug > Trace > Frames
turns it on while the game runs; on Android the lines go to `adb logcat -s
memories`), every 120 frames: `game ... present ...` (libetc.c: the game's
code with the software GPU, which rasterizes every primitive into the
console's VRAM at 1x whatever the internal resolution, against
`Memories_PresentDisplay`); `draws:` (the software GPU's share of the
game's time, per `DrawOTag`); `OpenGL picture: ... per replay` (the CPU
side of the OpenGL picture's replay) with what it costs the GPU and what
goes up to it (`uploads per replay`: VRAM whole where it has to, the
texture pack's two maps whenever they changed); and `present phases`
(sdl.c: the events and menu, the picture's copy into the window's texture,
and the swap, which waits while the GPU is behind or, with vsync, for the
display; and the texture pack's PNGs read on the main thread, which the
frame they are read in waits for); and `interpreter:` (mips.c: the share
of the game's time spent interpreting MIPS, mostly the battle models'
control modules: calls, instructions and microseconds a frame and the
worst frame's, the instructions by where they ran, slot A's and slot B's
modules, other overlay code, the credits, and the modules that took the
most, by their identifier word; outermost runs only). A long swap is the
GPU (the internal resolution, anti-aliasing, widescreen); a long game is
the CPU, which the internal resolution does not change. A 3D battle on
Windows x64 interprets one call a frame, some 10,000 instructions, about
0.1 ms (Dark Magician's variant module).

**Software OpenGL on Wayland.** The 32-bit build on an NVIDIA Wayland
desktop gets Mesa's `llvmpipe` through EGL (there is no 32-bit NVIDIA EGL
Wayland path), and a software renderer takes 6 ms and more to present a
frame, which alone breaks 200%. `Platform_Open` therefore retries with the
`x11` (XWayland) driver when the GL renderer is software, where the NVIDIA
driver presents in about 0.2 ms. `SDL_VIDEODRIVER` pins a driver and skips
the retry; `MEMORIES_TRACE=window` logs the renderer, the refresh rate and
every vsync change. XWayland reports no refresh rate, so the rate the
Wayland driver reported before the retry is kept. The pointer over an XWayland
window is Xlib's core font cursor (tiny, unthemed) unless the 32-bit Xcursor
library is installed: Xlib loads `libXcursor.so.1` itself to substitute the
desktop theme at the size KDE publishes for Xwayland (`xrdb -query`:
`Xcursor.size`). On Arch that is `lib32-libxcursor`; without it there is no
fix from inside the game short of drawing its own pointer.

### Cooperative clock

The cooperative clock is the default (since 2026-09-24, after a 29-minute
session played on Windows with it and no problem). It runs the game with no
interrupt at all. `MEMORIES_CLOCK=interrupt` brings back the old clock, a
timer that interrupts the game as the console's VBlank would. The sampling
profiler takes its samples from that timer, so `MEMORIES_PROFILE` without
`MEMORIES_CLOCK` chooses it too, and the log says so. The console's interrupt
work (the VBlank callback, the sequencer's root counter, disc delivery,
MDEC, memory card) is run on the main thread where the game calls in to
wait or to read the time: every `VSync`, `Platform_WaitVBlank` (which sleeps
between services and runs what is due; see "The wait's sleeps" below) and
`Platform_PollTime`. The game's
interrupt code therefore never runs in the middle of anything, which is what
the SIGALRM holds and, on Windows, the suspend-and-redirect clock thread and
its repairs exist for; in this mode that thread only watches for stalls.
It is the model the deterministic runs (the smoke fixtures) have always used,
with real time instead of synthetic steps.

The watching thread (`Win32_StartWatch`) has no 1 ms timer: it waits on its
stop event for 100 ms at a time, checks the heartbeat and goes back to
sleep, at `THREAD_PRIORITY_HIGHEST`, which is above the main thread's and
so still runs while the main thread spins. Until 2026-10-11 it kept the
interrupt clock's 1 ms high-resolution timer at `TIME_CRITICAL` and only
skipped the tick, waking about 700 times a second for nothing. Measured in a
duel on Windows (60 s of real-time VBlanks through `tools/pc/yfm_control.py`,
two to five runs of each; thread figures from `NtQuerySystemInformation`):

| build | watch thread before | after | process context switches/s, before / after |
|---|---|---|---|
| 32-bit | 695-698 wakeups/s, 3.4-5.0 ms CPU/s, priority 15 | 10.0/s, under 0.3 ms CPU/s | 1254-1322 / 505-747 |
| 64-bit | 694-698 wakeups/s, 2.5-6.4 ms CPU/s, priority 15 | 9.9-10.0/s, under 0.3 ms CPU/s | 1171-1292 / 539-810 |

A stall is still reported about 5 s after the last VSync
(`MEMORIES_CRASH_TEST=hang` and `spin`, both builds, `hang-<pid>.txt` and
`.dmp`): 5.06-5.11 s against 4.99-5.01 s before, at most about two
periods (0.2 s) later.
Frame pacing does not depend on that timer: `Platform_WaitVBlank`'s 0.5 ms
`nanosleep` returns at once with winpthreads (it sleeps whole milliseconds,
rounded down), so the main thread polls the time; and an armed 1 ms
high-resolution timer does not change what a `nanosleep` sleeps (checked in
a test program: 2 ms sleeps took 15.7 ms with or without one). VBlanks
stayed at 59.94 a second and the sequencer's mean lateness at 52-175 us
either way (the worst single values are the busy machine's).
`MEMORIES_CLOCK=interrupt` keeps the 1 ms timer at `TIME_CRITICAL` (its
thread at about 2600 context switches a second, as before, suspending the
main thread on each wakeup).

Why it holds: every loop in which the game waits for something its interrupt
code sets goes through one of those calls (`Main_AdvanceFrame`, the VBlank
waits; `File_WaitForTransfers` calls `Main_AdvanceFrame` each turn). In a
deterministic run the fallback timer reports any second the game spins
without a wait, with the address (`clock: the game spun a second without a
wait`; checked to fire with `MEMORIES_CRASH_TEST=spin`); it never fired
through boot, the movie, title, menu, options, the story, both duel cases,
and the debug menu, Library, campaign map, Free Duel, Build Deck, name
entry, password, game over, trade and credits entered with
`MEMORIES_MODE_AT`.

Measured on Windows at 100% (`MEMORIES_TRACE=frames` reports the
sequencer's lateness against when each tick was due, every 1000 ticks, and
each stretch of more than 20 ms between two `VSync` calls):

| run | clock | sequencer lateness, mean / worst | ticks later than 5 ms | clock repairs |
|---|---|---|---|---|
| 3D duel case, first | interrupt | 818 us / 135.6 ms | 18 | 293 deferred ticks |
| 3D duel case, first | cooperative | 75 us / 4.1 ms | 0 | none |
| 3D duel case, second | interrupt | 724 us / 4.5 ms | 0 | 288 deferred ticks |
| 3D duel case, second | cooperative | 74 us / 4.5 ms | 0 | none |
| options case | interrupt | 740 us / 1.7 ms | 0 | 10 deferred ticks |
| options case | cooperative | 27 us / 4.0 ms | 0 | none |

VBlanks ran at 59.9-60.0 a second and the sequencer at 73.4-74.0 in both.
The options case ends on the same frame, pixel for pixel, with either clock;
the duel cases do not, with either clock, from one real-time run to the
next: the deck is shuffled from time-dependent state, so the scripted
presses meet a different hand (checked on the hand camera case: three
clocks, three hands).

**The wait's sleeps.** Between two services `Platform_WaitVBlank` sleeps.
On Linux, macOS and Android that is `nanosleep` for 0.5 ms (a little more
with the kernel's timer slack). On Windows `nanosleep` is winpthreads',
which counts whole milliseconds: 0.5 ms came out as 0 ms and returned at
once without even yielding, so until 2026-10-11 the main thread polled the
clock flat out, a whole core (about 980 ms of CPU a second in a duel, 32-
and 64-bit alike), and a 1-5 ms `nanosleep` sleeps to the 15.6 ms system
tick, 10-15 ms late. The Windows wait now naps with a high-resolution
waitable timer (`Win32_Sleep`; Windows 10 1803 and later, else
`timeBeginPeriod(1)` and `Sleep`). It asks for at most 0.5 ms, as on Linux,
since the disc's plain reads (2 sectors a service), its completions and
the MDEC move a piece at each service; Windows' 0.5 ms timer tick makes
that about 1 ms. A high-resolution timer wakes 0.3-0.6 ms after the time
asked, about 1 ms at worst, so the wait does not sleep in the last
`Win32_SleepMargin` (1 ms; 3 ms on the fallback, where `Sleep(1)` took
1.0-2.7 ms) before the next VBlank or the sequencer's next tick (`Platform_SetTickDue`, from libetc's
`run_tick`), and polls through it as before. The virtual clock's pacing in
a window uses the same sleeps. The interrupt clock still polls.

Measured in a real-time duel (`MEMORIES_TRACE=frames`, the control client
stepping 3600 VBlanks; five interleaved 60 s runs of each, medians; the
machine runs Process Lasso, which lowered the polling builds to below
normal priority in every run):

| build | main thread CPU | process CPU | VBlanks/s | sequencer lateness, mean / worst | VBlank lateness, mean / worst | frame interval deviation | menus to duel |
|---|---|---|---|---|---|---|---|
| 32-bit, polling | 978 ms/s | 102% of a core | 59.94 | 91 us / 8.4 ms | 4 us / 3.8 ms | 184 us | 17.3 s |
| 32-bit, sleeping | 208 ms/s | 24% | 59.94 | 105 us / 4.3 ms | 25 us / 7.7 ms | 179 us | 17.2 s |
| 64-bit, polling | 968 ms/s | 101% | 59.94 | 89 us / 23 ms | 47 us / 43 ms | 396 us | 17.2 s |
| 64-bit, sleeping | 187 ms/s | 23% | 59.94 | 83 us / 3.7 ms | 11 us / 2.0 ms | 101 us | 17.2 s |

The worst cases on both sides are the machine's stalls (a present or a
game frame of 50-450 ms, in the log as `spike`); in the quietest runs a
sleeping build's worst VBlank was under 1 ms. The sound is mixed on SDL's
audio thread, apart from the wait; the HUD's underrun count came out the
same in a 60 s duel run of each build (one about every 2 s, with polling
and with sleeping, 32- and 64-bit; that counter was "the stream is empty at
a callback", which is the normal state, and it now counts late callbacks,
so the figure means nothing), and so did the audio queue (2.8-3 ms).
Loads did not slow: the control client's jumps to Library, Build Deck, the
map, the title and a duel, and the duel's deal, took the same VBlanks with
either wait (377, 184, 184, 2, 132 and 688, within a frame or ten), two
real-time runs of each build.

Not yet: Linux has only been compiled with it (its stall reports come from
the crash monitor process, since no tick runs); the sampling profiler
(`MEMORIES_PROFILE`) takes its samples from the interrupt and gets none;
save states made in one mode have not been loaded in the other. Removing the
interrupt clock is a later step, once this has been played on both systems.

### Mods > Hand camera

On by default (`mod.hand-camera=0` in `settings.txt` in the user directory
turns it off; older files' `hand_camera=0` is still read). While
the hand is up (duel scene state 4, the human's hand actions), where the
console ignores the shoulder buttons, L1 and R1 turn the camera around the
mat and L3 and R3 (T and Y, or the stick clicks) zoom it in and out; L2 and
R2 stay the game's own top-down look at the opponent's field: `mods/hand-camera/main.lua` moves the
view state's own heading and distance (`D_800F2848.angle`, 20 units of a
0x1000 turn a frame; `field_00`, 6 units a frame between 200 and 1400, the
duel's own view being 600 away) and re-applies `ViewState_ApplyOrbit`, which
the game itself only does while one of its own camera tweens runs (the first
version moved the heading alone and only the 3D Monsters turned); the mat,
the card sprites and the monsters all follow. The view stays where it is put:
nothing eases it back on release and nothing resets it when the hand closes,
because every camera move the game makes from there (placing a card, the turn
switch, an attack) is a tween from the current view to an absolute target,
so the game's own moves carry the camera back smoothly. Checked from
`slot1.state` (2026-09-21) with `MEMORIES_INPUT="60:0400,150:0000,210:0002,
270:0000,280:0004,320:0000"`: turned at 120, still turned at 200, zoomed in
at 260, out again at 330.

### Mods > 3D Monsters

A window of extras the console could not run, one directory each under
`mods/` (`notes/modding.md`). 3D Monsters and Hand Camera start on. The first is **3D Monsters**: every face-up monster on the duel
field stands on its card as the model the battle presentation uses, animating
on the spot, the near side turned to face the opponent. Ticking it in
**Game > Mods** takes effect on the next frame and is kept in `settings.txt`
in the user directory as `mod.3d-monsters` (`MEMORIES_MOD_3D_MONSTERS=1` sets
it for one run).

Since its version 2.0 the mod is a Lua script, `mods/3d-monsters/main.lua`
over `yfm.model` (`notes/modding.md`, `notes/model-service.md`). It was C
until then, and what follows was written and measured with that one. In a
duel played with both, the script's VRAM was the same at every VBlank for
each setting, but from where a monster put down with its second star or in
defense strikes ("The attack", below), or one changes its position: the C
mod had another model for a monster in defense, and loading it took a VBlank.

What it costs the console, and why the port does not pay it: a monster's
`MODEL.MRG` record is 276 sectors -- 96 of them model data, a quarter of the
machine's RAM -- and its textures are a 256x256 block of VRAM, and the duel is
already using both. So each monster here gets

- a private 256 KiB arena, mapped at `0x90000000` upwards, outside guest RAM
  and still at a negative address, because model code tells a pointer from a
  small number by its sign;
- a private texture bank in the software GPU: VRAM-shaped memory that a
  primitive selects through bits 11-14 of its texture-page word, which the
  hardware ignores and retail always leaves zero (`SoftGpu_Bank`,
  `src/pc/render/soft_gpu.h`). Nothing else in VRAM moves, and a bank holds
  the palettes at their own coordinates too, so the model's own primitives
  need no other change.

Loading is synchronous and beside the game's streaming
(`Memories_DiscReadSectors` reads the whole record in one call, about 1 ms),
so a monster appears without the duel's own transfers noticing. The record's
seventeen phases are replayed exactly as `func_80056D7C` programs them, into
the arena instead of the two fixed duel arenas; the phases that upload to VRAM
upload for real, because the setup's palette phase reads them back through the
GPU, and the duel's pixels are put back afterwards. `func_80056828` then runs
the game's own eleven setup phases. The slot is flagged `0x80`, which is what
the game itself uses for a quiet load: no sequence bank, no voice block, and
the three control-module command words left at -1, so no per-monster module is
ever called.

Drawing is `func_800540B4` and `func_800556E8`, the pair the Library's card
model view drives, with the slot placed by `func_8005A4C4` at the card's own
field coordinates (`D_800908A0`). It is sorted into the game's own model
ordering table before the frame is sent, so the game's layering applies:
monsters stand over the field and under the hand and the interface. Two
measurements make them stand right:

- **where the body is.** A duel model is built around the point between the
  two duellists, so its parts sit some 250 units up the field from the origin
  `func_8005A4C4` places and about 200 above it. Walking the parts' world
  matrices once gives the offset, and the feet land on the card.
- **how big it is.** A model's parts say where its joints are, not how far its
  skin reaches -- Korogashi is one big ball around a single joint -- so the
  monster is sorted into a scratch table that is never drawn and its packets
  are read for the height they cover. Drawing it at the square root of that
  against a middling monster keeps the order, a dragon still towering over
  Sangan, while bringing a sevenfold range down to about two and a half.
  That root, and every other sum the mod draws from, is taken in whole
  numbers (`isqrt`). The Linux and Windows objects do their floating point
  on the x87 (`build_mod.py` builds them `-mno-sse`), which keeps a product
  to 64 bits where the macOS dylib rounds it to 53: with `double`, 150
  times a battle-card share of 0.7 was 104 there and 105 here, and
  `duel-3d-monsters-attack` came out a different frame on each.

Which way a monster faces is fixed to the side that owns its zone: the
player's monsters face up the mat, the opponent's face down it, as the
battle presentation stands its two slots. It is not fixed to whose turn it
is, which was the first version's mistake: the turn switch
(`DuelScene_UpdateTurnSwitch`) swings the camera a half turn round the mat
over 48 frames and flips `D_8009B1D5`, the acting side, a third of the way
through, so choosing by that snapped every monster round mid-swing and left
the player's showing their backs for the opponent's turn. The monsters ride
round with their cards because they are placed in field coordinates and the
pass draws through the duel's own `GsRVIEW2`. Each also floats `LIFT_PIXELS`
(8) above its card, so the card shows beneath it.

Two more things the field taught it: the cards sort at a sixteenth of their
distance and a model's primitives at a quarter of theirs, so a monster is
sorted at its own scale into a table of its own (the other frame's packet
area), and that run of packets goes into the game's table whole, at a
quarter of its nearest entry and three entries nearer, which draws it on the
card rather than under it. The first version quartered the GTE's Z factors
instead, which put four of a model's depths in one entry; parts sharing an
entry draw in the order they were sorted, so a skirt's inside or a limb
showed through the body and flickered as the animation moved it, which the
internal resolution made plain; and the duel flies
its camera down to eye level for the zone picker, using a card and the
guardian-star presentation, where a monster standing on a card has nothing to
stand on, so the pass runs only while the camera is above the mat (pitch below
512 of a 4096-unit turn).

Switches: `MEMORIES_MOD_3D_MONSTERS=0/1`, and the mod's settings (the
`mod.3d-monsters.<key>` lines in the settings file, or
`MEMORIES_MOD_3D_MONSTERS_<KEY>` for one run): `SCALE` (4096 = as
measured), `PIXELS`, `DEPTH`, `PITCH`, `LIFT` (field units above the card, 2
per pixel from the duel's view), `BATTLE`, `BATTLE_PIXELS` and `BATTLE_DIM`
(the attack cards, above), and `TEST=<card id>`, which stands a
different monster in all ten zones; that is how the cache, the arenas and the
banks were measured together. `MEMORIES_TRACE=mods` logs it.

Checked from the duel in `tmp/pc/states/slot1.state`: the monster loads in
about 1 ms and animates, ten of them at once keep the frame rate, the duel's
own graphics are unchanged with the mod on or off, the menu item takes effect
live and persists, and picking up a card, choosing a zone, the guardian star
and the return to the field all behave as they did. The turn switch was
watched frame by frame with `tmp/pc/mods/turn/cap.sh` (plays the first hand
card from slot 1, ends the turn with Start, dumps the frames it is given and
tiles them): the monster keeps its facing through the swing and ends facing
the camera on the opponent's turn.

**Fading a model.** The console's semi-transparency cannot fade a
textured model: it only blends texels whose own semi-transparency bit is set,
and only by fixed amounts. So both renderers take one more unused field, for
a polygon that samples a texture bank (which retail never does): the upper
half of its third texture-coordinate word, `SOFT_GPU_FADE | amount`
(`soft_gpu.h`), mixes the polygon with what is under it by `amount`/255, in
the software GPU's two plotters and in the OpenGL picture's shader through the
same blend function its semi-transparency uses. The mod writes that half on
every polygon it stamps with a bank, zero when it does not fade, so nothing
a model's own code leaves there can fade it. An older game ignores the field
and the monsters simply vanish at the end.

**On the attack cards.** When one monster attacks another without going to
the arena, the battle presentation (`DuelScene_UpdateBattle`) lays the two
cards side by side, big, over the faded field. With the `battle` setting on
(off by default) each monster stands on its card there too, the attacker on
the left turned right and the defender turned left, both a little towards
the camera, and the cards are drawn darker under them. The pass projects
through a camera of its own, looking straight at the cards, and fits each
monster to its card from its packets: into a box 150 pixels wide and
`battle_pixels` (160) high, whichever it meets first, so a dragon's wings
count as much as its height. The box grows and shrinks with the monster's
size on the field (the square root of it against a middling monster, from
70% to 160%), so Blue-Eyes stands taller than Mystical Elf, and no monster
is taller than the space between the card's foot and the top of the screen.
The first version capped every monster at the middling size, which drew
Blue-Eyes no bigger than an elf. It is placed by its outline, middle over
the card's middle and lowest point on a line across the card's print, not by its body,
which put winged and armed monsters off to one side.
`MEMORIES_MOD_3D_MONSTERS_BATTLE_TEST=<card>` (undeclared, like `test`)
puts that card and the next on the two cards, for measuring. Three things it has to
respect:

- the big cards are sprites in ordering table 1, the interface's, and once
  the field has faded out the model table is not drawn at all
  (`Fade_StartOutKeepOverlayAndHideSecondaryTables`), so each monster goes
  into table 1, two entries nearer than its card: over the picture and the
  print, under the hit flash, the glow and the damage numbers;
- the battle sets its projection up once and draws those numbers and glows
  through it for the rest of the presentation, so the pass puts the GTE
  registers and the world-screen matrices back as it found them (without
  that the numbers were never seen);
- the dimming is the card's own color word, which the presentation's last
  step turns down to fade the cards out: everything printed on the card goes
  darker with it (`battle_dim`, 50%), the fade starts from there, and the
  color goes back to retail's whenever the pass lets go of a card that is
  still up.

Each stands 8 pixels back from the middle of its card, away from the
other. The monsters appear once the cards have faded in, the loser's goes
as its card starts to burn (the card stays dimmed until the game releases
it, or it lit up for the frames before the flames covered it), when the attack is over the monsters fade out over 16 frames while
the surviving cards light up to their full color again, and only then does
the game's own fade take the cards away (the pass sets each card's color to
what the step will take 8 off the next frame, which holds the cards up that
long), and none appear when the attack goes on to the 3D arena
(the cards are up only a few frames before the fade there). Checked with the
opponent's first attack and the player's quick and arena attacks after the
`duel-3d-monsters` smoke input, frame by frame against the same frames with
`MEMORIES_MOD_3D_MONSTERS_BATTLE=0`.

**The attack.** The setting `attack` is a choice: off (the default), on the
attack cards (the 1 the setting stored when it was a bool on or off), on the
field, or both (one bit each). On the attack cards, with `battle` on, the
two monsters fight on the big cards instead of standing there. The
fight uses the rows of animation the 3D arena plays, which every model
carries: the attack row is `field_DFE + 3` (row 3 for the Guardian Star the card
was put down with being its first, 4 for its second, whatever its position; the C mod took 3 for attack
position and 4 for defense), and
the reactions are 5 (withstands the blow), 6 (hit) and 8 (guards). The arena's
controller (`func_8004EB00`, mode 15) starts the defender's reaction from the
attacker's control module. For a monster with no module, which is how the mod
loads every one, `func_800559D4` starts it at the attack row's midpoint, and
so does the mod. When the battle reaches step 7, before any damage number, the
mod starts the attack and holds the battle there. A hook on
`DuelScene_UpdateBattle` skips its update until the last blow lands (and at
most 1,200 frames, and as many times more as `attack_speed` is under 200%: at
25% that is 9,600). Then the game shows its flash, numbers and flames as
ever, over the reactions. The case comes from the exchange step 3 already
resolved (`D_8009B1B0[side]`, -1 for a card destroyed and 1 for one hit
that stays):

- the defender is destroyed: it is hit (6);
- its defence holds: it guards (8);
- the attacker is the weaker: the defender withstands the blow (5), strikes
  back with its own attack row as soon as that row ends (the arena waits for
  the attacker's whole row), and the attacker is hit;
- a tie: both are hit;
- no defender: the attack alone.

A trap that negates the attack skips step 7, and nothing is played. A monster
that is hit holds the row's last frame until its card burns. Any other row
ends back at rest (`Model_ControlSlotAnimation(0, 0, 0)`, then
`func_800597C8(0, 1, 0)`).

The arena's rows carry a monster across a wide floor, and a small monster
stands on its card several times enlarged (Shadow Specter at 5.7 times), so
the first version threw the defender off the screen with its recoil. Every
frame the mod takes the mean world translation of the model's parts against
the same mean at rest. It keeps 35% of the shift (`attack_drift`, not
declared) and no more than half a card's width of it, and takes the rest off
the placement. The attacker still lunges at the other card (Man-eating Plant's
head reaches the skull), and the one hit recoils by its own.

The two monsters are cache entries of their own while `attack` is on (tag
`side + 1`), so the rows never reach the monsters on the field, and they are
dropped when the presentation ends. `attack_speed` (default 200%) scales the
slot's speed byte while a row plays. The arena plays rows at 8 units a VBlank,
the same as here, so 100% is the arena's own pace: its blows land 1.3 to 4.5
seconds in, and a counter-attack up to 10. The particles and sounds of the
arena's attacks are not there: they come from each monster's MIPS control
module and its sound bank, which the mod does not load.
`MEMORIES_MOD_3D_MONSTERS_ATTACK_TEST=1..4` (not declared) forces the
destroyed, guarded, counter or tie case for any exchange, which only changes
what is shown. Checked frame by frame on the quick battle of the
`animated_battle_inputs` timeline with its last Square turned into Cross
(Man-eating Plant against Shadow Specter in defence, held 76 frames at 200%),
on every case with `BATTLE_TEST` pairs, and against the previous build:
`attack` off, and the arena attack, give the same frames. The smoke case
`duel-3d-monsters-attack` is that battle at the bite (frame 20164).

**The attack on the field.** With `attack` on the field (or both), the two
fight on the field first, before the big cards come up, and need no `battle`.
The quick battle lifts both field cards in its first call: their records
lose `DUEL_CARD_FLAG_OCCUPIED`, and each card's display object becomes
`D_800E9EF0[side]`, its `field_6A` the record. Through step 1 the cards fly
up to the screen while the game's own camera comes back from overhead (pitch
1022) to the view the duel is played from (600 away, pitch 256), with the
panels gone. Step 1 ends by setting `D_8009B174` to 2 (frame 20045 of the
timeline), and the next call makes the big cards. The same hook holds the
battle at that call (`D_8009B174 == 2` exactly), so nothing of the game's
camera or interface has to be touched, while:

- the cards in the air are hidden (`DISPLAY_OBJECT_FLAG_RENDERABLE`, which
  step 2 clears itself a little later), and both monsters grow on their own
  zones (`D_800908A0`) over 12 frames, turned to face each other, a face-down
  one shown;
- the duel camera comes in over 24 frames, to 60% of its distance
  (`fight_zoom`), aimed between the attacker, wherever it is, and the
  defender, 48 units over the mat, and swung 60% of the way to seeing the two
  side on (`fight_turn`; the camera looks along `(cos angle, sin angle)` on the
  mat in `ViewState_ApplyOrbit`). The game re-applies the orbit only while one
  of its own camera moves runs, and the last one ended with step 1. The mat is
  drawn before the mod's pass, so each new camera is set for the next frame;
- the attacker glides over 20 frames from its zone to where it strikes from.
  The arena stands both models on one point facing each other, each body its
  own way from it (the 1:1 body offset `raw_z`), and an attack row is made to
  reach across that gap, so the attacker stops as far from the defender as the
  two bodies would be in the arena at its own scale (`fight_reach` percent of
  it; Man-eating Plant against Shadow Specter: 208 units, so it crosses 75
  of the 283 between their zones). While a monster plays an attack row all of its body's shift shows,
  up to that gap; any other row keeps 35% of it, at most 35 units;
- the blows are the attack cards', from the outcome worked out ahead: it is
  only stored at step 3, but it is `func_8001EFD4`'s (above 0 destroyed, 0
  guarded, -1 a tie, below that a counter, or guarded when the defender is in
  defence), which only reads;
- once the last blow has landed and its row has ended, the attacker glides
  home unless it was destroyed, and the camera goes back the same way; the
  battle is let go when both monsters' rows are over (back at rest, or a
  destroyed one stopped on its hit row).

The hit row stops itself a step short of its end (`func_800556E8` calls
`func_80059700(index, 0)` for row 6, which sets `field_E16` to 0x23), so a
row that has stopped counts as over. The two are cache entries of their own
(tag `side + 3`), dropped when the big cards' pass takes over or the battle
ends; anything that lets go early (the limit, a setting changed,
the mod turned off) puts the camera back and ends the damage numbers, and
none is shown after it: the game's own effects of the battle work in the same
buffer as a number, and two at once ended the game. A loaded state keeps its own camera.
Both on the field and on the cards plays the fight twice. Checked frame by
frame on the same timeline for every case with `attack_test`: the fight takes
270 frames there (355 for the counter). The smoke case
`duel-3d-monsters-attack-field` is the bite on the field (frame 20155).

**On the field alone.** With `attack` on the field and not both, the big
cards never come up: the fight ends the battle itself.

- Each blow shows what the card it struck would have shown, as it lands.
  Step 3's `D_8009B1B0` and `D_8009B1A4` are worked out ahead from the same
  `func_8001EFD4` result. A side left untouched shows nothing; any other gets
  step 8's damage effect (request id 2: `field_12` the number, `field_1A`
  its size by thousands, at most 2) and its sound (0x10 plus the size, 0xD
  plus it on the attacker's side). One struck for nothing gets the flash
  alone, as the effect itself does with 0.
- A direct attack's number is step 9's in its plain form: size 0-2, not the
  burst of 3-5.
- The effect adds its color to whatever is under it, so over a pale monster
  the digits all but vanished. Each number goes above the head of the monster
  it is for, against the dark behind the fight; a direct attack's goes over
  the middle of the screen, above the attacker. The head is the top of the
  outline its packets covered when it was last drawn (`packet_height`), and
  the number is kept whole on the 320-pixel screen.
- A destroyed monster goes over 16 frames once its hit row has stopped: the
  summon run backwards, with the burning card's sound (0x1B). Until it has
  gone, the camera stays in and the attacker stays where it struck. While the
  camera goes back, both turn to the way their zones face.
- The battle is let go once every number has run (its request no longer
  `DUEL_EFFECT_REQUEST_FLAG_ACTIVE`) and every destroyed monster has gone.
  At the next call, still at step 2, the hook ends it:
  - Step 3 runs as the game's own, with `D_8009B174 = 3 | 0x80` so its
    fade-out counts as begun and the field stays up. It takes the life points
    (`Mods_DamageLife`) and counts the ranks. Like step 3, this waits out any
    screen fade (`D_800E9ECE[0]` bit 7), or no life points would be taken.
  - What step 11 does first follows: each card that was not destroyed goes
    back on its zone (`func_80024D34`, the saved 0xA00 flags, 0x4000 on the
    attacker, the saved modifiers, `Duel_ApplyCardObjectFlags`), and its
    summon is marked done, so its monster stands at once where the fighter
    stood.
  - The two lifted cards are released, the panels slide back to 0xC and
    0x118 (`func_8001ED20`) and count to the new life points, and the scene
    goes to state 5.
  - A destroyed card's record stays empty, as after its card burns.

Checked on the timeline with each real outcome, forced by a test mod at step
1 that changes the cards' modifiers and positions. Destroyed with 2300
damage, counter (-1700 to the player), tie, guarded with 1400 to the player,
guarded for nothing and a direct attack for 800 all end on the field with
the life points step 3 takes. The smoke case
`duel-3d-monsters-attack-field-end` is the turn after the battle (frame
20400): the attacker back on its zone, face up.

**The attacker's effects.** With `effects` on (the default), the field fight
plays the attacker's own control module, the per-monster MIPS overlay the
arena runs for its beams, flashes and particles. The defender's module
(slot B) is not loaded: its code is linked for 0x8017A000, where the duel
keeps its equip and fusion tables.

- **Loading the module.** Each cached monster keeps its record's three
  command words (sector 275, +0x110). These are the two stances' variant
  commands and the primary's; the quiet load leaves the slot's own copies at
  -1. Its stance's variant and its primary are already in its arena. When
  its stance's command is not negative, the fight:
  - copies the primary to 0x8013A000 and the variant to 0x8013B000, keeping
    what was there and putting it back when the fight is over (a loaded state
    keeps its own);
  - clears the attacker's contexts in its arena;
  - puts the arena's effect sheet into the attacker's soft-GPU bank: SU.MRG
    stage 0 record (sector 0x88), palette sector 83 to (0x200,0xF4), 32
    sectors of texels from (0x380,0). In VRAM the duel's card thumbnails sit
    there.
- **Running it.** The module runs through `func_800559D4(0)` inside
  `sort_monster`'s scratch window, right after the attacker's model, so its
  packets are chained and stamped with the attacker's bank. For the call it
  is told the arena's world:
  - **Time.** A module adds `Model_GetFrameStep` (`D_8009AFA3`, the VBlanks
    the frame took) on each frame its animation index moves. That is 2 in
    the 30 fps arena and 1 on the 60 fps field, where its clock ran at half
    speed. Blue-Eyes, which charges from 80 to 316, fires at 324-360 and
    fades at 500-520 (its command-0 table at module +0x38A4), never fired
    within its 270-frame attack row. It is handed 2.
  - **Space.** A module works at the arena's scale, around slot 0's arena
    pose. It aims at the other slot's body center (`field_DD0`, through
    `Model_CopySlotU16Values`) and draws camera-facing billboards with
    view-space sizes (`GsGetLs`, then `ReadRotMatrix`, `RotMatrix`,
    `ScaleMatrix`, `SetRotMatrix`). So for the call:
    - the attacker stands at the arena pose (`func_8005A4C4(slot, 0, 0, 0,
      0)`, scale 1);
    - both body centers go through the inverse of its field root matrix T
      (`field_D18`: rotation times its scale s, then its position);
    - `GsWSMATRIX` (`D_800FE148`, which the port's `GsGetLs` reads too) is
      WS T scaled by 1/s. That keeps the field's screen positions at the
      arena's depth, so a billboard comes out s times its arena size, as the
      monster does. With WS T alone the billboards came out at arena size,
      seven times too big for a monster drawn at 552/4096.
  - **Camera.** Its camera requests are refused (`D_8009B07B`/`D_8009B07C`).
  - **Reactions.** The reactions it would start in slot 1 go with the copy
    of the defender put there for the call. For a direct attack, the copy's
    body center is the empty zone across.
- **Timing.** The module's answer times the fight:
  - its first 4, 3 or 1 lands the attacker's blow (or the end of the attack
    row, if it never says);
  - until it answers 2, or has run 900 frames, the attacker stays where it
    struck, the camera stays in and the battle is held.
  - Blue-Eyes lands 165 frames into the module and is over at 336. Man-eating
    Plant lands at 74 and is over at 118.
- **The counter.** A defender that strikes back does it as before.

Checked on the timeline with 60 attackers (`battle_test` 1, 75, and every
twelfth card from 3 to 699). Each of the 52 monsters has a module; each
lands its blow 21 to 266 frames in and is over by frame 397, and every
battle ends. The 8 cards that are not monsters fight no fight. The smoke
case `duel-3d-monsters-attack-effects` is Blue-Eyes' White Lightning
mid-beam (frame 20320). The two field fight cases set `effects` off, so
their frames are as before.

**The fighters' sounds.** With `sounds` on (the default; it does nothing
unless `attack` is), both fights play the sounds the arena plays
(unpacked in the script, a part each frame).
- **Where they are.** Each MODEL.MRG record carries its monster's own:
  - sector 224, the sequence bank: up to 32 driver sound ids, each with a
    note record (volume, timer, pitch, sample address);
  - sectors 225-274, the ADPCM samples;
  - sector 275, starting with the slot's 64 `sound_entries` (row, bank
    index, time; 0x8000 for an XA clip off the disc), which the quiet load
    copies too.
- **How the arena plays them.** `func_8005106C` plays an entry when the
  slot is in its row and the row's time passes the entry's:
  `SD_SEPlay(0x4000 | index)`, which `field_044C` turns into the bank's
  driver id. `func_800482B0` and `func_8004803C` give that id a voice at
  the note's volume and pitch, and the voice is keyed off after the note's
  timer. An id still sounding takes its own voice again (`mode` 0x10), so
  an entry repeated every two frames restarts, it does not pile up. The
  voices' envelope (attack, decay and sustain all at rate 0, sustain rising)
  keeps them at full level.
- **Why not there.** The bank goes to 0x801A8000, where the duel keeps the
  opponent's AI script. Registering it (`SD_LoadSequenceBankPair`) first
  drops every id the duel registered (`func_8004763C`). The samples go to
  SPU RAM 0xD810 and up, over the duel's own sounds; in the duel all but 39
  KB of SPU RAM is taken (0x3D000-0x40000 and 0x79400-0x80000 are free in
  the quick battle), and a monster's samples take 80 to 100 KB.
- **So the host plays them** (API 12, `sound_add`/`sound_play`). When a
  fight begins, the mod reads each fighter's bank and samples again, and
  decodes each note its entries name:
  - the SPU's ADPCM from the note's address to the block that ends the
    sample;
  - at the note's pitch against the voices' sample note 0x3C00, through
    libspu's own integer note-to-pitch (`0x2400` is 0x400, 11,025 Hz);
  - cut at the note's timer (`timer << 2` VBlanks) with a 5 ms fade.

  Then each frame it plays the entries of the row a fighter is in that the
  row's time (`field_E06`) passed since the last frame, at twice the note's
  volume (the voice's `(volume * 0xFF) >> 1` against 0x3FFF), and only in
  rows the fight started: the attack and the reactions, not the rest the
  monsters stand in. An XA entry, a voice clip off the disc, is the
  game's own to play, as in the arena: `func_80045334` readies it on the
  row's first frame and `SD_SEPlay(0x8000 | id)` starts it at its time
  (Shadow Specter's counter-attack cries 0x800D). The sounds are let go
  when the fight ends.

For Man-eating Plant against Shadow Specter (the quick battle), the fight
rows name five of the plant's sounds and four of the specter's; the bite
plays three, at 992, 1120 and 1184, the last as the blow lands. Reading
takes under 0.1 ms; decoding and converting, on macOS, 2 and 4 ms, as the
fight begins. The smoke cases run without sound, so their frames are as
before.

### Images from the disc

`python tools/pc/extract_images.py [family ...]` writes the game's images
from `game/DATA/*.MRG` as PNG under `tmp/pc/images/`, named by where they
come from, with `manifest.json` giving each one's provenance (archive, byte
offset, size in VRAM words and rows, depth, palette offset): the identity a
texture pack goes by, with names as aliases on top. The archives hold no
image files, so the tool replays the game's own loaders, one family at a
time; so far `cards`, the 722 cards' artwork from `func_800289BC` (WA
sector `(n-1)*7 + 722`, seven sectors: the 102x96 8-bit picture, its
256-entry palette, the name strip under it and the strip beside it), 2,166
files, and `portraits`, the 48x48 dialogue portraits through their 64-entry
palettes (the campaign's 25 and Free Duel's 40, `0x980`-byte records).
`--names cards.tsv` (card_number, name) puts the card's name in the file
name. `sheets` replays every screen loader that streams its images through
the GPU path (`file_transfer_runtime.c`: a sector is a 64x16-word tile,
sixteen stack into a 64-word column of 256 rows, contiguous in the archive,
the next column 64 words to the right): the main menu (`SU.MRG`), the boot
UI and the title, the story dialogue UI, the campaign, Free Duel, name
entry, password, options, game over, the duel results and rewards, the
Library, the seven duel terrains, the campaign map's strip and the 65
display-effect records of the duel. A sheet is one PNG per column and per
way the game reads it, depth and palette (`notes/mrg-files.md` for the
loaders; the readings come from the draw code and from dumps, `--variants
<assets.txt>` adds a dump's). `scenes` is the story's pictures
(`ScriptImage_RequestTransfer`: 33-, 81- and 113-sector records from WA
sector `0x21D5`, the card shop among them). Records laid out alike (the
terrains, a mode's story pictures) share the readings a dump shows for one
of them, and entries whose pixels come out identical (the duel-hand block
in all seven terrains and the Library) share one file. `--assets
<assets.txt>` extracts whatever a texture-dump run drew (below), under
`assets/`, named by archive, offset, size, depth and palette, skipping
what a sheet covers: the way to cover what no family describes yet. Every
dump so far (title, main menu, options, the story, both duel cases) comes
out pixel-identical to the sheets' crops, and a pack of the sheets as they
are draws the same frame as no pack at 1x, 2x, in software and in GL. A
mod with `"textures"` in its manifest replaces the images at draw time
from such a directory (`notes/modding.md`, "Texture packs"). Not yet: the
monster textures (`MODEL.MRG`). The campaign map's own pictures (the
terrain model's textures, uploaded from its 134-sector block) have no
extractor family and a dump's `assets.txt` leaves them out: their palettes
reach VRAM from memory with the semi-transparency bit set on every entry but
the first, and an asset wants every entry traced. A pack replaces them all
the same, since its palette rule keys on the first entry; the FM Editor's
Map tab writes such entries (`tools/pc/fm_editor/map_art.py`).

### Texture dump (what is on screen)

`MEMORIES_DUMP_TEXTURES=<directory>` writes every texture the software GPU
draws as a PNG named by its hash (`src/pc/render/texture_dump.c`), a
discovery tool: what a screen is made of, at what size and depth, through
which palette. A texture is the rectangle of texels one textured primitive
covers, decoded through its palette, so a sprite comes out at its own size
and colors and the same one drawn again is the same file; the hash covers
the texel indices and the palette entries, so a palette swap is another
image. `textures.txt` in the directory lists each hash with its size, depth,
page and palette coordinates. Dumping costs a hash per primitive, so it is
for a capture session, not play; a duel dumps about 1,900 images. The hash
is not what a texture pack goes by: images are named by where they come
from on the disc (the archives stream raw VRAM blocks, `notes/mrg-files.md`;
the loader call sites are the asset table), the way a decompiled port can
and an emulator cannot. So the same run also traces provenance: the disc
layer reports every copy of sector data into game memory
(`TextureDump_Delivered`), an upload looks its pixels up in those and tags
each VRAM word with its disc byte offset, moves carry the tags, fills and
drawing clear them, and a primitive whose texels and palette are all tagged
adds a line to `assets.txt`: offset, row layout (a stride, or each row's
offset when the streamer laid the blocks side by side), size, depth,
palette offset, the pixel crop within the first word, and the hash of the
PNG it was drawn as. `extract_images.py --assets <dir>/assets.txt` then
writes those images from the archives, and every one comes out identical
to the PNG the game drew (76 of 76 through the title and main menu), which
is the proof of the provenance. `MEMORIES_DUMP_TEXTURES_FROM=<frame>` starts
both lists over at that frame, so a dump holds everything one screen draws,
also what an earlier screen drew first (the duel's digits after the Build
Deck's). A state load restores VRAM without
deliveries, so it clears the tags: the textures traced after it are the
ones loaded after it.

### Internal resolution

Video > Resolution > Console resolution / Internal 2x, 4x, 8x (the `internal_scale`
setting, `MEMORIES_INTERNAL_SCALE=N`, 1, 2, 4 or 8; a new install starts at 2x,
"What a new install starts at" below) shows a picture of the
whole of VRAM at N x N pixels per VRAM word in 24-bit color instead of
VRAM. VRAM itself stays exactly what the console's would be: the game reads
it back and states hold it, and the 1x frame the smoke fixtures hash is
byte-identical at any scale. No dithering in the picture; the mask bits
are VRAM's; a texture pack's image is sampled at its own resolution there,
VRAM's own texels otherwise. One exception: when a card burns after a
battle, `DuelCard_CaptureRoundedTexture` reads the card back from the screen
(StoreImage), marks it semi-transparent, rounds its corners and loads it at
320,256, where the burn draws it from. VRAM only has that copy at the
console's resolution, so the burn showed the card without its pack image or
HD text. The function now also calls `Memories_PictureCapture` (under
`MEMORIES_PC`): the OpenGL picture copies that part of its scaled picture
when the record reaches it, and 16-bit texels in the rect take their color
from the copy while their word still decides transparency and
semi-transparency. A load, copy or fill over the rect, a resync or a new
scale drops the copy. The software picture and 1x keep VRAM's texels there.
A story scene's image change is the same case: `Script_OpShowImage`
copies the displayed 320x160 frame (MoveImage) to 448,256 and a sprite draws
that snapshot while the screen fades to the next image. It now calls
`Memories_PictureCapture` for the copy, so the snapshot takes its pixels from
the scaled picture (with xBR or HD text on, the detail the picture had)
instead of from VRAM's 1x copy. In the first-duel replay at 4x that is the
fade of frames 1322-1342 only; the steady frames of the scene are drawn
straight and were never affected. Only one capture holds at a time: the
card's area (320,256, 0x8C by 0xC4) and this one share x 448-460, and a load
or move over either drops the other, as the later one is what VRAM holds. A
card burn and a script scene are not on screen together. It is the only
display-to-texture MoveImage that needs one: the others in the game copy
texture to texture (the model animations, texture tints) or shuffle the
movie's frame to 0,256, and a capture for each of them would evict this one.

#### What a new install starts at

Internal 2x, since the GPU then does the drawing. On a Galaxy A22 a duel's
frame takes 12.7 ms at 1x and 9.5 at 2x; ten 3D monsters run at 30 frames a
second at 1x and 60 at 2x; five 3D battles at 30 at both, 23 to 24 ms
against 29, with short dips in two attacks at 2x.

And Precise geometry at *Textures and positions*
([below](#precise-geometry-pgxp)), which that picture allows: textures do
not bend and corners do not wobble. On the A22 at 2x a duel's frame takes 11.2 ms
with it for 10.2, one with ten 3D monsters 13.3 for 12.6, and a whole 3D battle
misses 16 VBlanks for 11. Not on macOS, where it has not been tried, as the
models on the GPU have not. At 1x it does nothing and
costs nothing (`Pgxp_Active`), so a new install that has to start there keeps it for
the day a higher resolution is picked. The picture's plain programs for it are made
with the first picture, while 2x is on trial (below), and so are those of the models the GPU
draws (`models_ready`), though no model is there yet: the A22's driver links them for about a second the first
time after an install, which used to stop the duel at its first 3D monster.

Neither is the setting's default, which stay 1 and Off (`settings.c`): whoever has the
game already keeps what they had, also without a saved value. `Settings_FirstStart`
is the first thing `main` does, before the crash monitor's process or anything
else writes a file. Only where the user directory has nothing that a start of the
game leaves (`played_before`, `settings.c`: `settings.txt`, `reports/`, `cache/`,
save slots and the like) does it write a `settings.txt`: `internal_scale=2`, `pgxp=2` and
`new_install=1`. Every release makes `reports/` there at every start, also one that ends at the
disc's dialog (a checkout keeps its reports in `tmp/pc` and leaves `cache/`, once past the
dialog), so a player who never changed a setting, and has no settings file for
it, is told from a new one. A memory card in `saves/` or a mod put there by hand before
the first start is no sign of one. A settings file without the keys is 1x and Off, and so is a
game whose settings file is named (`MEMORIES_SETTINGS`, as the tests do) or a
headless one: nothing is written for them. A folder that cannot be looked at is
left alone.

With the first window (the first start may end at the disc's dialog, and the mark stays),
`Menu_FirstPicture` saves 1x instead, and takes the mark away, where there is
no picture pass (no OpenGL 3 or OpenGL ES 3, the x11 backend), since the software
GPU drawing 2x costs far more, or where the CPU draws the OpenGL (llvmpipe, a
virtual machine: `software_gl_renderer`, by the renderer's name). So it does when the pass stops in that run (a lost
context that does not come back) or cannot make the 2x picture, and then without
the notice other refusals give: the player chose nothing.

A driver could also crash or hang at 2x, at every start and with no way to the menu.
So the mark becomes `new_install=2` in the file before the pass first draws at 2x,
and goes once 120 such pictures were shown, about two seconds. A start that finds
2 goes to 1x, and turns Precise geometry and the 3D models on the GPU off: their programs may be what the driver
died of, and 2x picked later would make them again with no trial. A run that ends for a reason of its own meanwhile (an exit, a
restart, the app left for another on a phone) puts it back to 1, and the next one tries
again. What cannot be told from a crash is the process ended from outside with
the game in front in those two seconds (a task manager, the power): that costs 2x and those two, which the player
can still pick. A driver that crashes only later is not caught.

A resolution picked in the menu, the same one too, is the player's: all this ends,
and a refusal is told as ever.

##### Anti-aliasing, on Android

There a new install also has 4x anti-aliasing: `msaa=4` and `new_install_msaa=1` in that first `settings.txt`. On the A22 at 2x
ten 3D monsters take 14.0 ms a frame with it for 13.3, the campaign map 15.6 for 15.8, and two 3D attacks miss nothing either way
("Anti-aliasing on a phone", below). A desktop and macOS stay Off, and so does whoever has the game already, by the rules above.
It is the game's own choice for as long as that mark is there, over as many runs as it takes, and the game takes it back, at most
once (nothing turns it on again but the player), when:

- **The samples are not in the GPU's tiles** (`GlPicture_SamplesWay`): no extension, a driver that failed its trial, a framebuffer
  that is not complete. Renderbuffers cost a phone two thirds of its frames. Off, saved, told in the log alone; one picture may
  have been drawn with them. A player who picks it in the menu gets renderbuffers, as ever.
- **2x cannot be had**: nobody saw how this phone draws the samples, should the player pick 2x one day.
- **The last run ended in the first pictures of 2x.** The driver's trial, and the programs that draw with samples, are made for the
  first of those 120 pictures, so they fall within them.
- **A run ended while it drew with it**, at any later time. The mark is 2 from a run's first picture until `Menu_PauseTrial`
  (an exit, a restart, the app in the background, each a save of the settings), so a start that finds 2 follows a run that
  a driver, a bug of ours, a mod or the power ended with the game in front. Which of them is not known; it goes Off in the log
  alone, and 2x, Precise geometry and the models stay. `adb shell am force-stop` with the game in front is such an end too.
- **The phone does not keep its pace**, below: Off, saved, and one notice, in English, French, German, Italian or Spanish by
  Game > Language, that says where to turn it on again.

The mark goes when the player picks anything under Video > Anti-aliasing (what is picked stays, also the same value), when
the file has another `msaa` than 4, or once it has proved itself. A Resolution picked is another load, not a choice of the samples:
the watch goes on, its proof counted anew. At Internal 1x and under Original console look nothing is drawn with them and nothing is
watched; back from there all goes on.

**The watch** (`picture_guard.c`, decisions alone; `menu.c` has the marks, `sdl.c` and `libetc.c` the times). What it looks at, and why:

- The host's time from one `VSync(0)`'s return to the next, against the VBlanks the game wants the frame to take
  (`gGraphics_bSyncVBlankTarget` + 1: 1, or 2 in the 3D battles and the card viewers). Not "VBlanks missed": that counts a frame of 30 ms on a
  screen of 60 as none, and a battle's VBlanks stand still while its models run (`Platform_ClockHold`), so the A22's logs have battles at 27
  frames a second with 0 missed. Not game + present, which has the wait of a 30 fps screen in it.
- Of the picture's replay, copy and swap, the time in which the game's thread did not run (`CLOCK_THREAD_CPUTIME_ID`): waiting for the GPU,
  wherever the driver does it. That tells anti-aliasing from a CPU that is too slow, a mod's script, a load, the CPU duelist, who thinks until his
  frame is over, all of which also make frames late. The A22's logs have a swap of 2.0 to 2.8 ms in time, the same in a battle at 27 for the CPU's
  sake, and 5.5 to 25 where the GPU holds the frames up. Where the thread's time cannot be had (Windows), all of the picture's time counts.
- Two seconds are a window. It is *behind* when it took 5 % more than its frames should have (17.5 ms for 16.7, where Fast HD pack drawing
  turns itself on too, and sooner: 4 seconds). A frame counts for twice its time at most, so a stall is one late frame. Behind with 4 ms or
  more of waiting in its late frames, on average, it is *slow*; behind with less, it says nothing. The late ones alone, since a driver may let
  ten frames pass and then wait for them all, as Zink does.
- Ten slow windows of one mode of the game, 20 seconds, turn it off. A good window of that mode takes one back, so a phone hot for
  some seconds, or one bad scene, does not; a duel in time takes nothing from battles that are not.
- Not looked at: the first 5 seconds of a run or after the app comes back, 2 after another mode, 1 after a menu, a notice, a panel. Nor what is not
  shown from the OpenGL picture with samples (the logos, the movie, the title), another speed than 100 % or frame rate than the display's,
  a display under 59 Hz, a recording, a replay of any kind, a control client, `MEMORIES_MSAA` or `MEMORIES_INTERNAL_SCALE`.
- It is proved by 900 good windows, half an hour, in duels, battles and on the map, the last minute of them in 3D battles, the heaviest: a player who
  sees none is watched on. A slow window takes 30 back. `new_install_msaa_good` keeps the count between runs, as of the last time the run was left.

What it misses: the wait is what the GPU takes beyond the CPU, so a GPU less than 4 ms behind a CPU that is late itself is not blamed (a CPU
of 16 ms a frame and a GPU of 19, 53 frames a second, or 20 and 23, 43). Off could win back no more than those 4 ms there, and a lower line
would come near the waits a swap has of its own. A mode slow for less than half of its time is left as well, and a driver that spins instead
of sleeping while it waits reads as the CPU. What it blames wrongly, for a harmless Off: a phone's GPU too slow for 2x alone, a system that holds the game to 30, and with VSync on a
CPU, since a late frame's swap waits for the display as well.
On the A22 (December 2026) late frames waited 0.2 to 2.2 ms in a duel with ten monsters, on the map, also when hot and 8 % behind, and with 14 ms more
of computing a picture; 16 ms with 14 ms more of waiting, which turned it off after ten windows. The resolution is left alone: at 1x the CPU draws, and the A22 is slower
for it. The watch reads a clock twelve times a frame (two of them, before and after the replay, the copy and the swap; eight on a desktop), and
none once the mark is gone.

From Android 7 on SDL tells of the background when the activity stops, not when it pauses. On the A22 the list of recent apps does that: the file had the mark
back at 1 within 0.6 s of its key, before anything in it can be swiped away.

`MEMORIES_TRACE=frames` has a line for each window ("anti-aliasing's watch: mode 5, 120 frames, 2 late, 0.1% behind, a late one
waited 900 us: in time; slow windows 0, good ones 12"). For tests, `MEMORIES_TEST_PHONE=1` has a desktop build start as Android's, and
`MEMORIES_TEST_SLOW_PICTURE=<us>[,cpu][,held][,<from>-<to>]` makes each picture take that much longer, waiting or on the CPU,
between two presented frames; on a phone it goes in `environment.txt`. On the virtual clock, where nothing takes time, the watch
is told that the picture took so long, and looks at a control client's game as well, unless `held`.

A replay carries no resolution, so old ones play as recorded. Deleting the user
directory, or a portable copy with no `user/` yet, is a new install;
deleting `settings.txt` alone is not, and gives 1x and Off. `tests/pc/first_start_test.c` has the
cases and `tests/pc/picture_guard_test.c` the watch's, on phones made of numbers; `tools/pc/test_first_start.py` starts the game in them
(`--gles`, with Mesa's Zink, for the phone's).

A line is the console's one-pixel line made N
times thicker, one quad covering each picture pixel once (`line_quad` in
both renderers), so a semi-transparent line blends once per pixel as on the
console. Drawing it as an N x N block per picture step blended the Library's
grid up to N times, too bright, and at 4x cost the OpenGL replay about
880,000 vertices a frame (1200 frames of the Library took 30 s, now 2.3 s).

Two renderers draw it. With the SDL backend on OpenGL 3.0 or later
(`gl_picture.c`; OpenGL ES 3.0 on Android, "OpenGL ES 3" below) the
software GPU only records what it does to VRAM (every
GP0 batch, every transfer, `SoftGpuRecorder` in `soft_gpu.h`) and the
record is replayed at present into a framebuffer: VRAM is an integer
texture the fragment shader decodes (4, 8 and 16 bits per texel through
the palette) as the software GPU samples it, a mod's texture banks are an
array texture uploaded where a replay finds them changed ("Texture banks on
the GPU" below), and a pack's
images are textures of their own with the pack's word-to-entry maps beside
them. Opaque pixels and blending modes 0, 1 and 3 share one draw (the
color comes out pre-multiplied, the destination's factor in alpha); mode
2 draws its opaque texels, then its semi-transparent ones subtracted.
What a primitive draws is not sampled by a later one of the same frame
(the game never renders to a texture); across frames VRAM is uploaded
whole after a replay that left it with other words than the texture's. A duel with 3D Monsters replays in 1.5-2.5 ms a
frame at 2x and 2.5-4 ms at 4x on the development machine.

**Texture banks on the GPU** (`sync_banks`, `src/pc/render/bank_marks.h`).
Mods write a bank through a plain pointer, so only comparing it with a copy
tells whether it changed. Each flush compares only what its primitives
sample: per triangle, the rows and 64-word columns its texel bounds reach in
its page (wrapped at 256 texels, then through the texture window) and its
palette row. HD text marks its 256 palette words, texture xBR the whole page
(it reads neighbours). The box around what changed goes up; a layer never
uploaded (first use, a lost context, the array made again with more layers)
goes up whole. What no primitive samples may stay old in the copy and in the
texture, which hold the same words, until one does. `MEMORIES_TRACE=frames`
logs the bytes compared and uploaded. `pc_bank_marks` checks it against the
shader's own reads over random primitives; a new way to sample a bank in the
fragment shader needs its words marked in `mark_banks`.

A run of consecutive uploads in a record (`apply_loads`; a 3D battle sends
some 235 of them, models and palettes, as it starts, up to 68 in one replay)
is applied in two passes, every upload into VRAM's texture first and then
each one's copy into the picture and the widescreen targets, in the record's
order; one upload and one copy at a time, each upload changed the texture a
copy queued just before it still reads. On a Samsung A22 (Mali, OpenGL ES)
that cost 1.5-2 ms an upload (timers around them, one run at 2x; 0.3 ms in
two passes; a desktop GPU takes 8 us an upload, no stall): the worst frame at
the start of a battle took 106-153 ms at 2x and 102-172 ms at 4x (three runs
of two battles each, median 135 and 159 ms; the game's own frame log, mods
off, no pack), and 38-43 ms at 2x and 58-69 ms at 4x with two passes (median
40 and 68 ms). The likely cause is the driver waiting for the queued copy, or
copying the texture; it was not looked at. At 4x the entry still has a frame
of about 60-70 ms. The picture is the same: the copy shader reads only its
own word of VRAM's texture, so where two loads overlap the later one's words
are in the picture either way. Checked on the desktop with the whole scaled
picture hashed after every replay: three battles at 2x and at 4x, a synthetic
record of overlapping, edge-clipped, odd-sized and empty loads, widescreen,
the HD pack with HD text and a state load inside a battle came out the same
before and after (with anti-aliasing, 2x to 8x, the hash of the picture
differs in a few frames from run to run, as much between two runs of the
same build as between the two builds; where that comes from was not found).
The attack effect's frame inside the battle (200 ms and more on the phone,
growing with the scale) is another cost and is not changed by this.

Without that (the X11 backend, `MEMORIES_GL_PICTURE=0`, an older GL) the
software GPU draws every primitive a second time into the picture
(`soft_gpu.c`, `picture_*`), the picture's pass before the word's so both
see the same mask bits; uploads, fills and moves keep it in step; a state
load redraws it from VRAM. That costs about 9 ms a frame at 2x and 30 ms
at 4x in the same duel. It is the OpenGL pass's oracle: `MEMORIES_DUMP_FRAME`
with `MEMORIES_DUMP_PICTURE=1` writes the picture (from either renderer)
instead of the frame, and `MEMORIES_DETERMINISTIC=1` makes a windowed run
as deterministic as a headless one, so the two can be
compared on one frame of the same build; the title, the main menu, a 2D
duel frame and a 3D one come out identical pixel for pixel at 2x and 4x
(three edge pixels differ on the 3D monster). The X11 backend shows VRAM
as before (`Platform_PresentPicture` returns 0).

Widescreen draws the game's full-screen drawing areas into wider targets
(`soft_gpu.c`, `SoftGpu_WideMargin`). Each target is its area widened by a
margin on each side. Every primitive drawn to the area is drawn a second
time into the target, shifted right by the margin: polygons and lines are
unclipped at the sides, sprites keep the 4:3 clip. Transfers into the area
are copied into the target's centre. VRAM itself is never widened.

The software GPU keeps the 1x targets. At 2x and up the OpenGL pass draws
its own at the scale (`gl_picture.c`, "widescreen"). The window then shows
those, so the software GPU keeps its targets' bookkeeping (which areas have
one, whether anything was drawn) but no longer draws the primitives into
them a second time (`SoftGpu_WideRastered`): widescreen's software drawing
takes what 4:3's does (3D Monsters duel, 2x and 4x: about 2.4 ms per frame
instead of 4.5 ms), and the window is identical. A 1x frame dump then reads
the OpenGL target; if the backend has no room for one, the window shows the
4:3 picture between black sides. Changing the scale makes the targets again
from VRAM. Its targets follow the
software GPU's rule and are laid out the same way. Each is a texture of
the widened area alone. Its primitives go through the same runs as the
picture's, in the same order, drawn with the viewport moved. Since each
primitive is gathered for the picture and then for its target, the runs
alternate between the two; `flush_runs` draws the picture's runs first and
then each target's, each in its own order and with neighbours in one state
joined (`group_runs`). Nothing in one flush reads the picture or a target
back, so the picture is the same, and the 3D Monsters duel takes 17-22
draws and 2-4 framebuffer switches a frame instead of about 400 of each
(4x, NVIDIA: 1.6-1.9 ms per replay instead of 5-6.7 ms). Before this,
the software GPU drew the scaled targets on the CPU next to the OpenGL
pass. Unthrottled, the 3D Monsters duel case to its frame now takes 40 s
instead of 128 s at 2x, and 41 s instead of 350 s at 4x. Against the
software picture, the widened duel comes out identical save 3 edge pixels
at 2x and 20 scattered ones at 4x (4:3 has 3 and 14: polygon edges and
texture rounding), and the main menu save the corner below.
After a resync (an overflowed record, a state load) a target's sides stay
black until the next frame draws them.

A target made in the middle of a frame starts from what is already there:
the software GPU seeds its scaled centre from VRAM's 1x words, the OpenGL
pass copies the scaled picture, which still holds what was drawn there at
the scale (in this frame or an earlier one). So a corner the frame does not
draw again shows at 1x in the software picture and at the scale here: two
texels of the main menu's top row. Whatever the game draws every frame
comes out the same. As in the software GPU, a target's sides are made
black when it is shown with nothing drawn into it since it was last shown
(a movie, a still loaded into VRAM).

Video > Anti-aliasing (`msaa`, `MEMORIES_MSAA`: 0 off, 2, 4 or 8 samples)
draws the OpenGL picture and widescreen's targets into multisampled
renderbuffers, which smooths the edges of polygons: the 3D monsters, the
duel table, the cards laid on it. Sprites and textures are drawn as before.
Each buffer is resolved into its texture wherever the texture is read: a
move's source, a target's centre, and after a replay the area that is shown
or dumped, and no more of it. A GPU cannot copy into a multisampled buffer,
so the pass draws what it copies in as a quad; a fill is made in a
widescreen target as it is in the picture. On a phone there are no such
buffers ("Anti-aliasing on a phone", below).

Without anti-aliasing a polygon's vertices move half a picture pixel
right and down, so GL, which tests pixel centres, draws the pixels whose
corners the software pass tests. With it, a pixel is drawn as much as its
area is covered, and that move left half of every pixel along an edge on a
word boundary uncovered: a dark column at x 192 of the duel's stone bar,
where the left half's rectangles meet its mirrored right half, a quad (and
a line along the quad's top and right). Into a multisampled buffer the
vertices stay where they are and the fragment shader takes the attributes
half a pixel up and left, at the pixel's corner, the same values
(gl_picture.c, triangle()). In the bar the picture is then identical to
anti-aliasing off, but for the field's slanted edges at its corners.

The buffers cover all of VRAM at the scale. With 8 samples that is about
256 MB of video memory at 4x and 1 GB at 8x. Where the driver has no room,
it says so once, and the picture is drawn without until the setting or the
scale changes. (With the allocation made to fail, the duel comes out
identical to off, in 4:3 and widescreen.) A driver with fewer samples
gives what it has, and says so.

Turning anti-aliasing on or off mid-game carries the picture over. After
a switch, the duel case's frame is identical to one run with the new
setting from the start. The widescreen targets are made again, so their
sides are black for a frame, as after a resync. With anti-aliasing off,
the picture is identical to before. In widescreen the centre of a target
is identical to the 4:3 picture, with it on or off.

It changes nothing at 1x, and nothing in the software picture.

#### Anti-aliasing on a phone

A phone's GPU draws the picture tile by tile, in fast memory of its own. A
multisampled renderbuffer lives outside it: every sample of the area drawn is
read in and written out in each pass, and read once more to be resolved. On a
Galaxy A22 (Mali-G52) a duel with ten monsters at 4x fell from 60 to about 21
frames a second with 2 samples. What is done about it, and what that phone gave (29 December 2026, no pack,
Precise geometry at "Textures and positions", game and present a frame):

| | no anti-aliasing | as it was | now |
|---|---|---|---|
| ten monsters, 4:3, 4x, 2 samples | 13.8 ms | 46.5 | 14.0 to 14.2 |
| the same with 4 samples | 13.8 | - | 14.0 |
| ten monsters, widescreen, 4x, 2 samples | 14.0 | 42.0 | 13.8 |

A 3D battle runs at 30. VBlanks missed over the whole of one, by the way its subtractive primitives were drawn (below):

| | no anti-aliasing | without the plain programs | two passes as they come | framebuffer fetch | two passes put together |
|---|---|---|---|---|---|
| card 37, 2x, 4 samples | 0 | 360 | 249 | 0 | 0, 0 |
| card 272, 2x, 4 samples | 0 | - | 119 | 5 | 0, 0 |
| card 37, 4x, 2 samples | 77 | 370 to 601 | 304, 318 | 96, 224 | 96 |
| card 272, 4x, 2 samples | 188 | 291, cut off early | 224, 369 | 355 | 186 |

Fetch draws edges wrong with anti-aliasing, so it is not used; the last column (`gl_join.inc`) is what is. The attack's pictures there were
the two passes' to the pixel, 16.1 million of them. At 4x the battles are at the GPU's limit without anti-aliasing too, 21 to 25 frames a second in their
slowest seconds, and one run differs from the next, so nothing here promises 60.

- **Only what is shown is resolved.** OpenGL ES's presenter named the picture by
  `GlPicture_Texture`, which resolves all of VRAM: 16.8 Msamples a frame at 4x
  with 2 samples, and 2.5 of them are the shown area. `GlPicture_CopyInto`
  takes 0 for the picture and resolves the pixels it copies. The desktop
  has done so since `GlPicture_ShownTexture`.
- **A frame's fills are part of its pass** (`fills_late`). A frame begins with two fills of its
  drawing area. Made as they came, each went to VRAM's texture, the picture and the
  widescreen target, and each change of target ended a pass: two a frame in 4:3, six in
  widescreen. They wait for the next flush: VRAM's come first, and a target's as the first
  thing of its own pass, without those a later one covers. That is one pass a frame, and two in
  widescreen; a 3D battle has one more, for the few words it moves each frame. A widescreen target is
  cleared whole, so it need not be read back. `MEMORIES_GL_LATE_FILLS=0` makes them as they come;
  the pictures are the same bytes. On OpenGL ES only, since December 2026 without anti-aliasing too. VRAM's are mostly
  left out now ("What a replay costs on a still screen"). With anti-aliasing on the A22 the time was the same with six passes as with two.
- **The plain programs draw polygons and models too** ("Plain primitives", below). Without them card 37's attack fell to 11.5
  frames a second at 4x with 2 samples, for 23.7 without anti-aliasing, and widescreen's ten monsters took 26 ms.
- **Widescreen's fills** no longer resolve the picture to copy it: with 2 samples
  at 4x two resolves and two quads a frame, 4.9 Msamples each way.
- **The samples stay in the tiles** with `GL_EXT_multisampled_render_to_texture`,
  where the driver has it (Mali, Adreno and PowerVR do). The framebuffer has the
  picture's texture itself, attached with a number of samples
  (`make_tiled`): the GPU keeps them for one pass and writes out one resolved
  pixel. No renderbuffer is made (64 MB less at 4x with 2 samples), nothing is
  resolved by a blit, and turning it on or off in play has nothing to copy. A
  scene's depth buffer takes its samples the same way, as the extension
  asks for both or neither, and as many: the driver may round the player's 2 up to
  4 for the one and not for the other (Mesa's Zink does), so both are asked for the
  number it gave a depth buffer. Without the extension, or when a framebuffer
  made so is not complete, with a depth buffer or without, renderbuffers are
  used as before and the log says so. The desktop never asks for it.

**The driver is tried** (`samples_try`). Some have the extension, call the framebuffer complete and draw wrong: ANGLE and Skia
have lists of them (Adreno 4xx and 5xx with an early Android, Vivante). So before the first
framebuffer of so many samples in a context, a picture of 32 x 32 is drawn into one of its kind and read back
through its texture, as the game's is: an edge, which must have pixels between its two colours; a second pass, which
must keep the first; two triangles with an edge in common, which must show no seam; a depth buffer, which must hide; a
subtraction. A wrong pixel or an OpenGL error, and renderbuffers are used until the next context. The log has "2x anti-aliasing: the
driver was tried in N us: the samples stay in the tiles", or what was wrong. `MEMORIES_GL_SAMPLES_CHECK` makes it fail, for tests:
`refuse`, `error`, `wrong`, `seam`, `depth`. It cannot see a driver that goes wrong only at the picture's size or in
a longer pass; nor one that ends the game. A new install's own 4x is guarded against that last ("What a new install starts at"), a
setting the player turns on is not: the game would end again at each
start. Then `msaa=0` in the settings file, or `MEMORIES_GL_TILE_MSAA=0` in `environment.txt` for renderbuffers; a player who can reach neither has the
app's data to clear in Android's settings, saves and all, so they should be copied out first. No such driver is known to us.

What it changes in the picture: when a pass ends, the samples of each pixel
become alike, its resolved colour. The extension's text lets a driver do that at
a bind, a read, a copy or a flush, or not. Whatever covers whole pixels
(sprites, text, fills, copies) is the same. Along a slanted edge:

- a polygon drawn again over itself in a later pass, with nothing drawn under
  it in between, covers its edge pixels a little more each time (half, then three
  quarters);
- where two polygons share an edge and a pass ends between them, a quarter of what
  lies under them shows along it: a seam. The game draws a frame's 3D in one list,
  so this takes a flush in the list's middle, with another framebuffer in between or
  whatever else makes a driver end its pass there. `MEMORIES_TRACE=frames` counts both ("a
  list half drawn gone on with N times, M of them in another pass"). In a duel, a battle, the map and the Library there
  was none, but for a few in widescreen as one screen follows another. A C mod's `GsSortMesh` would do it at every mesh in
  widescreen, where each goes to the picture and then to the target; nothing of ours calls it.
  Made to end its pass before each run (a plant), the arena and the map showed
  such seams, thin dark lines up to 60 levels off, so they would be seen here.

A scene's depths are not to be relied on after their pass at all, so if a
pass ends in the middle of a list and something is still to be tested, they are drawn
again (`scene_go_on`; "depths drawn again" in the log).

`MEMORIES_GL_TILE_MSAA`, for OpenGL ES: `0` renderbuffers, resolved only where
shown; `old` those with all of VRAM resolved for each frame, as it was; `drop` the
samples and the depths thrown away whenever a pass ends, the most a driver
may do, for tests. At the start the log says "anti-aliasing, if on, is in the tiles" or "in
renderbuffers", and with the trace, every 120 replays, which it was, and the
passes.

To try it without a phone: Mesa's llvmpipe does not have the extension. Its
Zink over lavapipe does (`LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=zink MEMORIES_GLES=1`,
seen with 26.2.4), and it keeps the samples over a bind but loses them at a read, so
`drop` reads one pixel as each pass begins. Zink only plays at having tiles: it is three times slower with the extension than with
renderbuffers, and says nothing about a phone's speed.
With `drop` the pictures were byte for byte those of renderbuffers on a duel's field with
ten monsters, seen across and from above, the map, the Library, three battles and .glb scenes: with
2 and 4 samples, at 2x and 4x, with `pgxp` 2, widescreen, HD text and xBR. That is what Zink's
resolve gives; a phone's may round otherwise.
`tools/pc/test_gpu_scenes.py --gles --set msaa=4 --env MEMORIES_GL_TILE_MSAA=drop` with Zink's two
variables tries scenes this way.

One fault that no test here would see: models drawn by programs made for the other setting, in the replay in which anti-aliasing is
turned on or off. Their textures would be half a picture's pixel off, for that frame.

#### Internal 8x

Video > Resolution offers Internal 8x on the desktop builds (Windows, Linux,
macOS) with "needs a strong graphics card" beside it; the Android menu does
not list it, as OpenGL ES refuses it (below). The picture covers all of
VRAM, 8192x4096 RGBA: 128 MiB, and its scratch copy another 128 MiB, so the
colour targets alone are 256 MiB and 8 samples of anti-aliasing add 1 GB.
The texture is 8192 pixels on a side, so `GL_MAX_TEXTURE_SIZE` must be at
least that (most cards give 16384; one that gives exactly 8192 fits).
`internal_scale` 8 (the setting or `MEMORIES_INTERNAL_SCALE=8`) was always
accepted; the menu now offers it.

The row is for the OpenGL picture pass. With no pass (the X11 backend,
`MEMORIES_GL_PICTURE=0`, a GL older than 3.0) the software GPU would draw
every primitive 64 times, far too slow to play, so the row is dimmed with
"needs OpenGL 3" (as HD text is) instead of offering it with a hint that
does not fit. It is dimmed, not hidden, so the menu keeps its shape and says
what is missing; a saved or scripted 8 still works there, slowly, as before.

When the picture cannot be made, the game does not stop and does not show a
black frame: a texture the driver cannot allocate (a GL error, an
incomplete framebuffer), a size past `GL_MAX_TEXTURE_SIZE`, or OpenGL ES's
4x limit makes the pass say so on standard error ("OpenGL picture: no room
for the 8x picture"), free what it made and report the scale and why
(`GlPicture_TakeRefusedScale`: `MEMORIES_REFUSED_ROOM`, `_SIZE` or `_ES`).
The presenter then calls `Memories_ScaleRefused(8, why)`, which caps the
internal resolution at the next scale down, 4x, for the rest of the session
(`Memories_SetInternalScale` applies the cap to the setting, the Video menu
and `MEMORIES_SCALE_AT` alike; the cap is the highest scale that works), and
the frame in flight is shown from VRAM, as when the scales differ. A
software picture that cannot allocate 8x falls back the same way (`_ROOM`).
If 4x is refused too (a GL failure there, or no room for the software
picture) the cap goes to 2x, and so on down to the console's resolution.

The menu follows the cap (`Menu_ScaleRefused`). Every refused scale, and
every one above it, is dimmed in Video > Resolution with the reason beside
it: "no room on this graphics card" (`_ROOM`), "too large for this graphics
card" (`_SIZE`, past `GL_MAX_TEXTURE_SIZE`) or "not with OpenGL ES" (`_ES`,
on a desktop with `MEMORIES_GLES=1`). The row that is checked is the scale
that runs, 4x after a refused 8x, while the saved setting stays as it was.
One notice, "Internal resolution lowered", says what was refused and what
runs instead ("This graphics card has no room for Internal 8x, so the game
runs at Internal 4x for now. Your setting stays, and the next start tries
again."), shown when no other notice is up; if 4x is refused before the
notice is shown, it says "could not make Internal 8x or 4x".

The saved `internal_scale` stays 8: nothing depends on it being the scale in
force (the duel code clamps it, the menu shows the scale that runs), the
next start tries again, which is right after a driver update or with another
program closed, and a failure that may have been temporary does not cost the
player their choice. A start with the card still too small shows the notice
again; picking 4x in the menu ends it.

Anti-aliasing is the extra, not the scale: a multisampled buffer that does
not fit (a GL error, or a size beyond `GL_MAX_RENDERBUFFER_SIZE`) is dropped,
as it always was ("no room for 8x anti-aliasing at this resolution" on
standard error, drawn without until the setting or the scale changes), at
the same scale; only the colour targets failing drops the scale. So 8x with
8 samples on a card with room for 8x alone gives 8x without anti-aliasing,
not 4x. The samples the driver allows for the setting are kept
(`samples_given`), so a lower scale, made again by a refused 8x or by the
menu, tries them again: after an 8x that had to go without, 4x has its
anti-aliasing back. A widescreen target that cannot be made shows the 4:3
picture between black sides, as before.

`MEMORIES_GL_FAIL_8X=1` makes the 8x targets fail as an out-of-memory
driver's would (after they are allocated, so the clean-up runs), and
`MEMORIES_GL_FAIL_8X=msaa` only the 8x multisampled buffer, and
`MEMORIES_GL_FAIL_SCALE=4` (2, 4 or 8) the picture at that scale and above, so
that a refused 8x is followed by a refused 4x, to see the fallback, the
anti-aliasing coming back and the cascade without a weak card. They need the
OpenGL picture pass, so a window: the headless runs (`MEMORIES_HEADLESS`) use
the software picture.

### Settling VRAM before it is read

At 2x and above with the OpenGL picture, the GPU draws the picture the
window shows, yet the software GPU still rasters every primitive into VRAM
at 1x, which nothing shows: on the Windows PC that raster is 75-88% of the
game thread's time in a duel (phones not measured yet). The way out is a
raster that keeps a frame's primitives back in the two 320x240 drawing
areas and draws them only when something reads what they would have
drawn, or drops them when the game's clear covers the area two frames
later. That needs every reader of rastered words to say what it reads
first. `soft_gpu.h` has it:

- `SoftGpu_Settle(x, y, w, h)`: what has been drawn in the rectangle
  (wrapping as transfers do) is in VRAM when it returns.
  `SoftGpu_SettleTexture(depth, page_x, page_y, clut_x, clut_y)` settles a
  primitive's page (64, 128 or 256 words wide by depth, 256 rows) and, below
  16 bits, its palette row.
- `SoftGpu_Vram()` settles all of VRAM, so a reader that says nothing (a
  code mod: it is lent to mods) is safe. `SoftGpu_VramRaw()` settles nothing,
  for a reader that settled its own rectangle.
- `SoftGpu_VramRaw` and `SoftGpu_SettleObserver` are the port's own: not
  lent to code mods (`NOT_LENT_TO_MODS` in `tools/pc/build_config.py`, used
  by both export tables, so enforced at build time only: see the mod's VRAM
  binding below) and declared only outside `MEMORIES_MOD`, so the SDK's
  `soft_gpu.h` does not offer them and no release pins them.
- Settling calls `SoftGpu_SettleObserver` (tests) and rasters what the
  deferred raster holds there (below, "The deferred raster"). With that off,
  the default, the raster is immediate and nothing a frame draws or a run
  hashes changes. A new scale or recorder settles all of VRAM before
  anything changes.

Readers that settle, by what they read:

- All of VRAM: `SoftGpu_Vram()` (dumps and shots, `displayed_picture` after
  its flush; `Memories_VramHash`, the replays' and `hash`'s; the pack's
  rediscovery after a state load, `texture_pack.c` `rediscover`), save
  states (`SoftGpu_StateData(0)`), `SoftGpu_PictureFromVram` (scale changes,
  state loads), a new scale or recorder (`resync_recorder` relies on its
  two callers having settled), `resync` in `gl_picture.c` (also on an
  overflow of the record), and the software picture (`SoftGpu_Picture`,
  when it is drawn here).
- The display area: the 1x present, `Memories_ShowStill` and widescreen's
  4:3 fallback, through `display_words` in `libgpu.c` (a 24-bit row is half
  as many words again); the x11 backend's screenshot and window redraw,
  which read the last presented frame again later (`last_words` in
  `x11.c`). The SDL backend copies the frame as it is presented. Headless
  (`MEMORIES_HEADLESS`) `display_words` settles nothing: neither backend's
  `Platform_Present` reads a word without a window.
- A rectangle: `SoftGpu_Store` (StoreImage), a move's source (not the 2x1
  move onto itself without the mask that the game makes every frame), the
  destination of a load or move while the mask bit is checked, a capture's
  source, a widened target and its picture while the software GPU rasters
  them (`SoftGpu_WideFrame`, `SoftGpu_WideFrameView`, `SoftGpu_WidePicture`;
  with a recorder at 2x and above the target's words are not shown and
  nothing is settled), with the texture dump on, a primitive's texture
  before `TextureDump_Primitive` reads it through its `source` pointer, and
  the life-point panel's palette, which `name_over_panel` reads at 1x (the
  panel is always rastered at once, which settles it already, and the
  game's palettes there lie outside the drawing areas; settled all the
  same, so no reader goes without).
- Host lookups a primitive makes, each its own rectangle: `hd_text.c`
  (`HdText_Cell` the font's page; the card title's words in
  `HdText_TitleUploaded` and `HdText_TitleCard`; the life-point panel's page
  in `HdText_NameBox`; the primitive's texture in `HdText_Hud` and
  `HdText_FieldWord`, only once the sprite is found to be the panel, a label
  or a digit sheet (`gl_picture.c` asks them for every textured sprite and
  quad, and a settle of a page that reaches into a buffer would raster held
  work for nothing), another label's page in `read_label`, each palette
  entry in `color`), `glyphs.c` (`read_cell`'s cell, `copy_palettes`' rows),
  `star_icons.c` (the stars' palette and page), `card_layout_art.c`
  (`CardLayoutArt_TitleCell`'s source page), `battle_models.c` (`textures`,
  the three rectangles it copies into the slot's bank) and `menu_letters.c`
  (each sprite's texture).

`upload_vram` in `gl_picture.c` reads VRAM raw on purpose: settling at
every replay would raster both drawing areas every frame. So the OpenGL
copy of VRAM misses what the deferred raster holds when it is taken, and
gets it back as patches ("The deferred raster", "At 2x and above with the
OpenGL picture"): a move out of a drawing area (`apply_move` copies
inside the copy) and a primitive sampling one read it, and their CPU
counterparts settle what they read, which makes the patch. The raster
checks each textured primitive's texels against the held areas as it
comes (`texture_rects`), so a primitive sampling held work is seen.

The checks, and how far they go:

- `pc_soft_gpu_settle` (`tests/pc/soft_gpu_settle_test.c`) covers the
  readers inside `soft_gpu.c`: its observer stands in for a raster that
  holds words back and writes them at the first settle that crosses them,
  so a reader that reads before it settles, or never settles, reads the
  old words. Each settle in `soft_gpu.c` taken out alone fails it (checked
  one by one when it was written), with the texture dump off and on; a new
  scale and a new recorder must settle before the scale or recorder
  changes. It checks that drawing, fills, unmasked loads, banks and a
  recorder's widened targets settle nothing.
- `pc_vram_readers` (`tools/pc/check_vram_readers.py`, which tests itself
  on each bypass first) reads `src/`, `mods/` and `examples/` (`.c`, `.h`,
  `.inc`): a function that calls `SoftGpu_VramRaw()` must be listed and,
  unless it says why not, settle in its own body; `SoftGpu_VramRaw` named in
  a macro or taken as a function pointer fails, as does writing through
  either pointer; `resync` must settle before it uploads; a function that
  calls `SoftGpu_StateData` (whose index 0 is VRAM, settled as it is handed
  out but writable) must be listed with why its use is safe (the save
  state's, which reads or writes it whole in the same call), and
  `SoftGpu_StateData` named in a macro, taken as a function pointer or
  called in an initializer outside a function fails as `SoftGpu_VramRaw`
  does (its self-test has each of these, and a listed user that passes;
  each rule taken out alone fails its own case). It cannot tell
  whether a rectangle is the right one, or whether a listed reader settles
  before it reads (only that it settles); it does not see a settled
  pointer kept and read after later drawing (the x11 backend's last frame
  was one, fixed by hand), a pointer handed to another function
  (`Platform_Present`), or `soft_gpu.c` itself.
- Frame hashes (`Memories_VramHash`, the replays) settle all of VRAM, so
  hashes that match prove nothing once work is kept back: they would match
  however late the settle. The deferred raster's poison mode
  (`MEMORIES_DEFERRED_POISON=1`) fills held work with magenta until a
  settle, so a reader that does not settle shows the poison in a frame dump
  or, if what it read goes back into VRAM or the game, in a hash.

What the change that keeps work back had to get right (see "The deferred
raster" for how it does):

- The game clock's tick (`MEMORIES_CLOCK=interrupt`, SIGALRM) can call a
  LoadImage or StoreImage while a batch is being rastered (see
  `vram_pixel` in `soft_gpu.c`): a real settle must not re-enter a raster
  in progress, or must run with the tick held.
- The widened targets follow VRAM (`wide_mirror`) and need nothing of their
  own only if work is kept back while a recorder draws the picture at 2x and
  above, where the software GPU does not raster them (`wide_rastered`).
  Keeping work back without a recorder at 2x and above (at 1x, with or
  without one) has
  to hold the targets' second pass too; the first version keeps nothing back
  in an area that has a target.

What changes what a primitive draws without going through `load_words`,
`move_words` or `fill_words` (which a kept-back raster sees), with the
lines of the commit that added settling:

| Writer | Where | What a kept-back raster must do |
|---|---|---|
| The raster itself, `plot` (and `name_over_panel` through it) | `soft_gpu.c:706` | it is the raster; `plot` also clears the pack's tags and shadow cells it draws over (`:720`), which must happen as the primitive comes |
| A state load through `SoftGpu_StateData(0)`'s pointer | `state_subsystems.c:221`, then `SoftGpu_PictureFromVram` at `:227` | drop what is kept back (StateData settles first) |
| Texture banks through `SoftGpu_Bank()`'s pointer (sampled, never drawn into) | `src/pc/models/model_service.c` (`keep_textures`, `ModelService_Picture`, `ModelService_Effect`, `solid_palettes`); `glyphs.c:996`, `:1020`, `:1077` (and `copy_palettes`, every call); `card_layout_art.c:185`, `:312`, `:487`, `:550`, `:696`; `battle_models.c:180` (copies VRAM in every call); `attribute_icons.c:123`; `duel_ui.c:322`; `type_icons.c:110`; `star_icons.c:165` (palettes copied every call) | a held primitive reads the bank's frozen copy, compared with the bank as each primitive that reads it is held (the writers rewrite the same bytes every frame, unseen: "Banks and the pack's shadow" below) |
| The pack's shadow cells and tags | `texture_pack.c:1343` `paint` (every cell, the between-frames repaints at `:2821` and `:2828` included), `:1627` `tag_block`, `:2847` (unload); `texture_dump.c:356`, `:398`, `:450` (with each transfer), `:505` (a state load's tags) | the same, with the shadow's frozen copy (no hook in any writer) |
| State taken when the list is flushed | `SoftGpu_PanelName`/`SoftGpu_PanelCut` (`libgpu.c` `flush_drawing`), `SoftGpu_PictureOnlyFrame` (`soft_gpu.c:1200`), `SoftGpu_PictureOnlyClut` (`:1176`), `SoftGpu_SetPrecise` (`:1444`) | keep the value each primitive came with |
| Code mods | `SoftGpu_StateData` and `SoftGpu_Vram` are lent to mods, and a mod may keep VRAM's pointer and write through it whenever; `SoftGpu_Bank` is lent too (the bank row above covers it) | raster at once while a loaded mod imports `SoftGpu_StateData` or `SoftGpu_Vram` (mods must just work); a mod's bank writes are met by the bank's frozen copy |

Measured with the target load (an HD pack, HD text, a translation and every
code mod in `mods/`), headless at 1x on an instrumented build (not in the
tree) that simulates the kept-back raster beside the real one: a raster
that rasters bank and shadow primitives at once skips almost no duel field
or menu frame (the pack's shadow is sampled in every duel frame, a texture
bank in 78%), while one that also keeps them back skips 99.6-99.9% (an
upper bound: banks were taken as changed only when their bytes changed,
compared at the end of each frame). Copying the texels a move overwrites
matters only in a 3D battle whose background animates its texture with a
move every frame (`func_8004E9A0.c`, the background record's kinds 1 and
4): 12% of its frames skipped without the copies, all with them; the 3D
battle samples neither banks nor the shadow.

### The deferred raster

The deferred raster keeps back what is drawn into a full-screen drawing
area until something reads it, and drops it when the game clears the area
first. `MEMORIES_DEFERRED_RASTER` (read once, at the first `ResetGraph`):
unset, it is on while the OpenGL picture draws at internal 2x and above
(`SOFT_GPU_DEFERRED_AUTO`), where nothing shows VRAM's words and the CPU's
raster at 1x is drawn only for what reads it back; `0` turns it off;
any other value turns it on at every scale (1x included, where a window
shows the words every frame: for tests and measurement). Android takes the
same default: its OpenGL ES picture at 2x and 4x holds, and
`MEMORIES_DEFERRED_RASTER=0` in `environment.txt` (the player's folder,
read at start) turns it off. `SoftGpu_SetDeferred(mode, poison)` in
`soft_gpu.h` is the switch, which settles everything when it changes.

What is held, and how:

- A polygon, sprite or line whose drawing area is at least 256x192 words
  (the game's two 320x240 buffers) is copied, words and all, into that
  area's queue, with the drawing state (`GpuState`, the save state's
  struct) it is rastered with; equal states are stored once. Two areas can
  hold at once; a third rasters the older one.
- What the primitive does as it comes is still done then: the state it
  leaves (its palette, page, blend, depth: later primitives and
  `SoftGpu_StateData(1)` see it), `TextureDump_Prepare` and
  `TextureDump_Primitive`, the recorder's copy of the batch and its PGXP
  vertices, the picture-only checks. A queued primitive is rastered later
  by the same `polygon`, `rectangle` or `lines` with `replaying` set, which
  skips all of that, samples what it sampled as it came (VRAM, even if a
  bank of its number has been made since, or its bank's frozen copy; the
  shadow's frozen cells if it took from the shadow: "Banks and the pack's
  shadow" below), and clears no provenance tags (it was held only if they
  were clear, below).
- It is rastered at the first settle that crosses its area (any
  `SoftGpu_Settle`, and so every reader in "Settling VRAM before it is
  read"), in the order it came, area by area; or dropped when a fill covers
  the whole area, which overwrites every word whatever the mask (the game's
  clear, two frames after it drew there).
- A write rasters it first: a load, a move's destination (not the game's
  2x1 move onto itself, which writes nothing), a fill that does not cover
  the area, a primitive rastered at once, into its area or into the texels
  or palette row it samples, unless every word the write would write is
  already there (the game uploads the same texels and palettes frame after
  frame; checked under the mask state, only for what is sampled, never for
  a held area itself). A load, move or fill into the texels or palette row
  it samples (not into its area) keeps the words it overwrites in the
  area's undo log instead, while the log has room ("Writes into what held
  work samples" below). Each area keeps 48 such rectangles; past that a new
  one is merged into the one it grows least, as long as that does not
  reach into an area held now or before (the buffers); failing that the
  two that grow least are merged to make room (a menu's strips below the
  buffers fill the 48, then a glyph from the right half comes); else any
  write rasters the area.
- What a primitive samples is the part of its page its texture
  coordinates span, not the whole page (`texture_rects`): the game keeps
  textures in pages that reach into the drawing areas' rows (a 256-row page
  at y 0 covers both buffers), and whole pages made a duel field's
  textured primitives look as if they read the buffers. A polygon samples
  within its vertices' least and greatest u and v (`polygon_uv`: each
  pixel's are a mix of them, and the raster's 2^-8 bias outweighs its
  steps' rounding); a sprite from u, v to u + w - 1, v + h - 1; all of the
  page's width or height if that runs past 255 (it wraps) or the texture
  window folds it. No margin: a texel past them would reach row 239 from
  the game's strips at 240 and tie the two buffers together. A sliver whose
  texture spreads so fast across it that the raster's 32-bit steps could
  overflow (range x 4 x width x height >= 768 x twice its area) takes the
  whole page; the check found no sliver that reads outside its range, so
  this is caution, not a case seen. An 8-bit palette from x 768 on runs
  past VRAM's edge into the first buffer's columns (the game's at 896 hold
  128 colours): it counts up to the greatest index the texels it reads
  hold, found by reading them as the primitive comes (they are then not
  held, or it would be rastered at once, which reads the whole palette).
- So that areas can be rastered one by one, held areas never overlap and
  none samples another: before an area starts a queue, the areas that meet
  it or sample it are rastered.

Rastered at once instead (after what it draws over and what it reads has
been rastered), with the cause counted (`SoftGpuDeferredStats.now`):

- it samples a texture bank (`SoftGpu_Bank`) or the texture pack's shadow
  (`TextureDump_Prepare` said 1) and that source's frozen copy could not be
  made: no memory for it, or the clock's tick is running ("Banks and the
  pack's shadow" below: otherwise it is held);
- the texels it samples or its palette lie in a held area or in its own;
- its area's provenance tags or shadow cells are not all clear
  (`TextureDump_Clean`, checked again whenever `TextureDump_TouchCount`
  moves), so drawing would clear some;
- it is the life-point panel's page while the opponent's name is drawn over
  it at 1x (`SoftGpu_PanelName`, which the host answers as the panel comes);
- a loaded code mod bound `SoftGpu_Vram` or `SoftGpu_StateData`
  (`Mods_VramUsers` counts it in `Mods_Lookup`, which `resolve` and
  `host->symbol` both use, and any object the system's loader loaded,
  whose bindings are not seen; never down again, as code stays linked).
  The software GPU is told as each binding is made (`Mods_VramUsersChanged`,
  which the first `ResetGraph` points at `SoftGpu_SetModVramUsers`, telling
  it of the bindings made before; `flush_drawing` tells it again), so what
  is held is rastered before the mod can keep VRAM's pointer or call
  `SoftGpu_Gp0` itself; told only at the next non-empty flush, it could see
  held or poisoned words until then (`pc_mods` checks the call). The hook
  is not lent to mods, but only at build time: `NOT_LENT_TO_MODS`
  (`tools/pc/build_config.py`) keeps it out of the export table (the 32-bit
  table has no `Mods_` names at all; the arm64 one would have lent this one),
  and the official mod build (`build_mod_arm64.py`) rejects an import that
  `exports.txt` lacks. Nothing checks at run time: a macOS dylib built by
  hand could still bind it, as it could `SoftGpu_HoldClock` and
  `SoftGpu_SetDeferred` already, and a mod that set it would keep the
  software GPU from hearing of its VRAM binding;
- a scaled picture is drawn here (the software picture at 2x and above),
  or a recorder draws it at 2x and above that keeps no copy of VRAM the
  patches can reach (`patch` NULL, or its copy not taken yet since it was
  set: below), or the switch is AUTO below 2x;
- (these two are not counted: while either holds, `holding()` is false and
  a batch neither holds the clock nor calls `hold`, so then drawing costs
  and times what it does with the switch off;)
- the area has a widescreen target the software GPU rasters (its second
  pass is not held; with a recorder at 2x and above the recorder draws the
  targets, and the area holds as any other);
- an area's queue passed 4M words, or memory ran out;
- a primitive was rastered at once into its area, for one of the reasons
  above but the last two, since the area's last whole clear: until the
  next, the area holds nothing (`given_up`). When banks and the shadow went
  at once, a duel frame with a texture pack or a mod's bank could not be
  held whole, and holding the rest only to raster it at the next such
  primitive cost 20% more raster time than not holding at all (the copies,
  and the palette scan of `texture_rects`).
- the area met the panel, or a bank or the shadow with no frozen copy made
  for it, in its last cycle (clear to clear; the game's second clear
  right after the first ends none): it is still given up after that clear
  (`again`), until a cycle that meets none, after which it holds again.
  When banks and the shadow went at once, a duel frame with the pack and
  the mods met one nearly every time (about 14 primitives in), so with
  `given_up` alone each held those 14 only to raster them at the first such
  primitive: 4% more raster time on the duel field than not holding
  (measured below). A cycle given up for the other reasons (a texture in
  held work, tags) is not carried over.

The rules that need no rectangles (the area's size, `holding()`, the
panel, given up) come first; a polygon's span
(`polygon_uv`), `texture_rects` and its palette scan are taken only for a
primitive that passes them (or, rastered at once while work is held, for
the texels it reads), so none of them costs anything with the switch off
or in an area given up. That the switch off costs nothing is measured, not
only read from the code (below). A bank's or the shadow's frozen copy is
made last, for a primitive every other rule has let hold, so one rastered
at once never allocates a copy it would not read.

The game clock's tick (`MEMORIES_CLOCK=interrupt`) is held off, not let in:
`SoftGpu_HoldClock`, which `platform_common.c` sets when it starts the
interrupt clock (NULL with the cooperative clock, the default), blocks
SIGALRM (on Windows, `Memories_SigProcMask`, which the clock thread obeys)
through each `SoftGpu_Gp0` while work can be held (`holding()`: the switch
on, no mod's VRAM, no software scaled picture, no recorder at 2x and above
without its copy, not AUTO below 2x) or is
held, through every load, store, move, fill and settle while anything is held, and through every
change of `given_up` (a clear changes it with nothing held, and a fill from
the tick in the middle of a removal would leave the count at -1 and the
next addition writing outside it), and puts the mask back
as it found it; `soft_gpu.c` counts the nesting, so only the outermost call
blocks. A tick then never finds a queue half made or half rastered, or
`gpu` swapped for a held primitive's state. Re-entering instead was turned
down: a tick that settled in the middle of an append would leave the queue
with entries of a frame already drawn. With deferral off nothing is held
and the clock is never held; nor with it on while `holding()` is false
(the cases above). At 2x and above the OpenGL picture also takes its copy
with the tick held off (below).

#### Banks and the pack's shadow (frozen copies)

A primitive that samples a texture bank or the HD pack's shadow is held
too. Their writers (the table above: the 3D Monsters mod and the port's own
bank users through `SoftGpu_Bank`'s pointer, the pack's `paint`, transfers'
`TextureDump_Loaded`/`Moved`/`Cleared`, the pack's unload) write unseen, at
any time, and most write the same bytes again every frame, so neither a
hook in each writer nor a write count can say when what a held primitive
reads has changed. Instead each source (`frozen[0]` the shadow's cells,
`frozen[b]` bank b) has a VRAM-shaped frozen copy, and held work reads
only that:

- a held entry records the bank it sampled as it came (0 for VRAM; a
  sprite's comes from E1, which is not in `GpuState`) and whether it took
  from the shadow; `settle_area` sets `texture_source` (and `set_page`
  inside a replayed polygon) to the bank's copy, and the sampler's cells
  (`Sampler.cells`) to the shadow's copy;
- as a primitive that reads a source is held (`frozen_sync`, with the clock
  held), the words it reads are compared with the copy: its texel
  rectangle (`texel_rect`, wrapping past x 1023, the whole page on an axis
  the window folds or that wraps), for a bank below 16 bits also its
  palette row in the bank (16 or 256 words, wrapping), for the shadow the
  four cells of each of those words. If no held area reads that source
  they are just copied; if they are the same, nothing happens (a rewrite
  of the same bytes is no change); if they changed, every held area that
  reads the source (`HeldArea.sources`) is rastered first, from the copy
  as it still is, counted as `why[WRITE]`, and then the copy takes them;
- so the copy changes only while no held work reads it, and whatever
  settles a held area, whenever (a reader, the tick, a state, a scale, the
  OpenGL replay's lookups), it reads what its primitives read as they
  came. Nothing in the writers changes, and nothing a mod does through its
  bank pointer can break it;
- a bank's rectangles found or made the same are remembered for the rest
  of the `SoftGpu_Gp0` batch (`verified`, 16 of them), and one within them
  is not compared again. A duel frame is one batch, and the 3D Monsters
  model reads the same 8-bit page (128x256 words) and palette rows from its
  bank in hundreds of polygons: compared each time, that was 3.5 MB a frame
  and made the duel field with every mod 28% slower than not holding. It is
  exact because nothing writes a bank inside a batch: the writers are the
  game's and mods' code, which runs between batches; the clock's tick is
  held off through any batch that can hold; and what a batch calls back
  (the recorder, the pack's and the dump's hooks) writes no bank. The
  panel's name (at 1x) forgets what was remembered, as the host may answer
  it through code that writes a bank (a fixed case: its callback changes
  the texels a held sprite read, and a second sprite in the same batch
  must draw the new ones). It is forgotten too whenever a copy is made,
  freed or poisoned. The shadow is not remembered: the pack's prepare
  paints it inside the batch;
- a bank's primitive reads no VRAM word (its palette is the bank's), so
  VRAM's rules (`texture_rects`, the held-area meet, `add_sampled`, the
  immediate path's `before_read`) are not applied to it: a bank's texture
  coordinates often lie inside a drawing area. A shadow primitive keeps
  all of them (it reads the word's semi-transparency bit, and the word
  itself where no cell replaces it) besides its cells;
- the copies (a bank 1 MB, the shadow 4 MB) are made in `hold` the first
  time a primitive that reads the source is held, never in the clock's
  tick: with `MEMORIES_CLOCK=interrupt` a `LoadImage` from the game's
  interrupt code flushes the pending batch there (`flush_drawing`), inside
  the SIGALRM handler (on Windows, the redirected main thread), where
  nothing may be allocated. `platform_common.c` counts `on_tick`'s run of
  the interrupt code and lends it as `SoftGpu_InTick`, set with
  `SoftGpu_HoldClock` and, like it, not lent to mods. In the tick, or with
  no memory, the primitive goes at once (`NOW_BANK`, `NOW_SHADOW`) and
  `again` applies; a primitive whose copy exists holds from the tick too.
  A settle, the tick's too, only reads the copies. They are freed when the
  switch goes off. What `hold` still allocates in such a tick is the
  queues' own growth, as before banks were held: `grow`'s reallocs of an
  area's words, entries and states when they need more room, and with
  poison the area's `before` copy in `held_area`. Where the tick is a
  signal handler (Linux, macOS) that is a realloc inside it, which
  deadlocks if the tick came while the main thread was inside malloc; on
  Windows the tick never interrupts the C runtime, so it cannot come there. Only the interrupt clock (not
  the default, and not in the 64-bit Windows build) and a tick-level
  `LoadImage` flushing a batch that holds reach it. With poison, a copy is magenta when
  it is made (or the poison switched on) wherever it has not taken words
  yet, so a replay that read what was never frozen would show. Once only:
  refilled each time no held work read it, every rectangle not compared
  since would differ at the next hold and settle the readers, and a poison
  run held far less long than AUTO (the first duel at 2x with the pack:
  183688 rastered against 27160);
- nothing new is lent to mods and no shared struct grows
  (`SoftGpuDeferredStats` counts a change as `why[WRITE]`).

Measured (Windows, headless, internal 2x with the OpenGL picture, the HD
pack, HD text, a translation and every code mod in `mods/`; CPU raster
time a frame = draws plus settles outside them, each frame's best of 3
interleaved runs; a scratch build, not in the tree; the PC was in use, the
off runs' A/A spread is given):

| Scenario | Off | AUTO | A/A |
|---|---|---|---|
| Duel field | 1.68 ms | 0.40 ms (-76%) | -11% |
| 3D battle | 2.81 ms | 0.86 ms (-69%) | +1% |
| Menus | 1.42 ms | 0.12 ms (-91%) | +9% |
| All | 2.05 ms | 0.52 ms (-75%) | -5% |

Measured again after the copies were made only for what holds and never
in the tick (the same load and method), at 2x and at internal 4x:

| Scenario | 2x off | 2x AUTO | 2x A/A | 4x off | 4x AUTO | 4x A/A |
|---|---|---|---|---|---|---|
| Duel field | 1.35 ms | 0.32 ms (-77%) | -15% | 1.27 ms | 0.31 ms (-76%) | -5% |
| 3D battle | 2.28 ms | 0.67 ms (-70%) | -21% | 2.09 ms | 0.67 ms (-68%) | +1% |
| Menus | 0.87 ms | 0.09 ms (-90%) | +31% | 0.83 ms | 0.10 ms (-88%) | -22% |
| All | 1.62 ms | 0.40 ms (-75%) | -14% | 1.50 ms | 0.40 ms (-74%) | -3% |

The software GPU rasters VRAM at the console's size whatever the internal
scale (the OpenGL picture draws the scaled one), so 4x saves what 2x does.

Before this, AUTO held nothing on the duel field with that load (0 held
a frame, the same raster time as off); now 423 primitives a frame are held
and 98% of field frames hold all their full-screen work. Without the
batch's remembered bank rectangles the field was 28% slower than off. The
copies cost about 15-30 MB (the game's private memory in a full duel,
AUTO against off).

#### Writes into what held work samples (undo logs)

Some 3D battles animate their background with a `MoveImage` outside any
draw batch every frame (`func_8004E9A0`, switching on byte 0xA0 of the
battle record `D_80091008[D_800F5678[0] * 0xB2]`): kind 1, the Normal
terrain's (where a duel starts: all 39 opponents of Debug > Jump to's
duels do; a field card changes it), moves one
of three 16x64 strips to 704,448; kind 4, the Sea's (the Umi card), 32x24
words to 544,360. Three frames in four the words are the same (the
`write_same` check above); every fourth they change, and the texels belong
to what both held buffers sample, so that one move rastered both: whole
frames of primitives that their clears would have dropped two frames
later, about 80% of the CPU raster left in those battles.

Such a write now keeps the old words instead (`undo_save`): a load, a move
or a fill that would change texels a held area samples saves the words it
overwrites there, cut to the area's sampled rectangles (pieces that do not
wrap), at the end of that area's log, oldest first, and the area stays
held. Both areas sample the strip, so each saves its own copy.

- At the area's settle (`settle_area`) each entry's words are swapped
  with VRAM's, last entry first, so every texel holds the words it had
  before the first saved write to it; the queue is rastered; then every
  entry is swapped back, first entry first. A swap is its own inverse, so
  VRAM and the saved words come back exactly, however the entries overlap
  (a texel written twice, three loads of the same words). The entries are
  sampled texels, which lie outside every held area, so the swaps touch
  neither the area being rastered nor the other one, and nothing else
  reads VRAM in between: the clock is held, a replay calls nobody back,
  and a patch for the OpenGL copy is made from the area's own words, which
  the replay drew from the words swapped in.
- What makes that the words the held work sampled as it came: every
  other writer of those texels still rasters the area first (a primitive
  rastered at once, a write with no room in the log, a write while the
  area keeps no rectangles, `sampled_all`), and a primitive held into the
  area after a write that samples any texel the log saved
  (`undo_meets`) rasters the area first too (counted as `why[WRITE]`): it
  needs the new words, the held work the old. A primitive held after the
  write that reads only other texels needs nothing: whatever is written
  there after it is saved in turn.
- Outside a settle VRAM holds the new words, as it would rastered at once:
  readers of all of it (a state, `SoftGpu_Vram`, the frame hash, a dump)
  settle first, which swaps and swaps back, and `SoftGpu_VramRaw`'s readers
  see the words as written. A settle, a drop by a clear (the common path:
  the log goes with the area), a reset and the switch forget the log.
- Bounded: 32 entries and 64K words (128 KB) an area. Past either the
  write rasters the area, as before. The buffers are made as the switch
  goes on (`SoftGpu_SetDeferred`, the main thread) and freed when it goes
  off with the clock held from the settle to the last free (a tick landing
  between them could hold a primitive or save a write into a buffer about
  to be freed), never where a write is saved: a `LoadImage` from the clock's tick
  saves into the buffer already there, and without one (no memory) the
  write rasters as before. Banks and the shadow's cells are not VRAM and
  keep their frozen copies; a shadow primitive's words are saved like any
  other, its cells come from the frozen copy at the settle.
- `SoftGpu_UndoSaves` counts the writes saved (one an area a write),
  apart from `SoftGpuDeferredStats`, which does not grow; it is not lent to
  mods (`NOT_LENT_TO_MODS`). The frame trace's deferred line prints it.
  With `MEMORIES_DEFERRED_RASTER=0` nothing is held, nothing saved and no
  buffer made.

Measured (Windows, headless, the OpenGL picture, the HD pack, HD text, a
translation and every code mod in `mods/`; CPU raster time a 3D battle
frame, the game's mode 1 = draws plus settles outside them, each frame's
best of 3 interleaved runs; four Square battles against Simon Muran, on
the Normal terrain and with Umi played first; a scratch build, not in the
tree; the PC was in use):

| Battles | Scale | Off | Before (the frozen copies) | Undo logs |
|---|---|---|---|---|
| Normal (kind 1) | 2x | 1.94 ms | 1.08 ms | 0.16 ms (-86%) |
| Sea (kind 4) | 2x | 2.00 ms | 0.94 ms | 0.17 ms (-82%) |
| Normal (kind 1) | 4x | 1.91 ms | 1.05 ms | 0.15 ms (-85%) |
| Sea (kind 4) | 4x | 1.98 ms | 0.92 ms | 0.17 ms (-82%) |

Per battle frame, before and after: settles by a write 0.49 and 0.40 ->
0, patches to the OpenGL copy 0.24 and 0.20 -> 0, and held work dropped
by its clear half of it (325 of 650 primitives, 372 of 626) -> all of it;
0.49 and 0.39 undo saves. What is left is the primitives' front end and
`hold`'s bookkeeping, at or below the 0.26 ms the investigation measured
by skipping the settle outright. The other terrains' records (Forest,
which the full duel plays, kind 6; Wasteland 3; Mountain 5; Sogen 0;
Yami 2) move nothing, and their battles gain nothing.

Checks and tools:

- `pc_soft_gpu_deferred` (`tests/pc/soft_gpu_deferred_test.c`): 600
  random frames (one in five busy, a few hundred primitives; three in four
  calm, sampling and writing only right of the buffers, a page or 8-bit
  palette that would wrap past x 1023 into the first buffer's columns
  taken from rows below them), three seeds, played immediate, deferred and deferred with
  poison; two 320x240 areas cleared in turn (now and then one at 0,256),
  polygons, sprites and lines sampling VRAM pages, the other area, a bank
  and the "pack's" pages, between loads, moves (the 2x1 self-move too),
  fills, stores, the same texels uploaded again (one word changed now and
  then, under any mask state), settles, tags and shadow cells painted,
  save states, a mod
  binding VRAM and a scale change; a `TextureDump_Prepare` that loads and
  stores in the middle of a batch, as the tick can. Every store, settled
  rectangle, state, a present of the area just drawn (one frame in four)
  and the final VRAM, tags, shadow and drawing state must match, the clock
  hook must be called balanced and never nested, nothing may be held while
  the mod binds VRAM, and each immediate cause but the panel's,
  `OTHER`'s, `BANK`'s and `SHADOW`'s must have occurred (the last two must
  not: their copies are always made here; a fixed case where the
  allocator is wrapped makes them fail). Calm frames sample bank 3 and the
  shadow's page too, polygons fade, E1 words name bank 3, and bank 3's
  texels and palette rows and the shadow's cells are written between
  batches, and the shadow's also by the prepare stand-in inside a batch (as
  the pack paints), the same words mostly and changed now and then; bank
  primitives' pages (calm frames' too) and the bank's writes lie anywhere
  in it, as they read no VRAM word. Fixed cases for the frozen copies: a sprite from
  bank 3 (named by E1) and one from the shadow, held, then the same words
  written again (nothing rastered, by the counters), changed (the held
  ones rastered first), changed again; a polygon naming bank 17 with a
  fade whose palette entry changes after it is held; 8-bit sprites whose
  bank palette at x 960 wraps to x 36, changed between two; a bank's
  texels at coordinates inside the drawing area (held, its pixels the
  bank's, changed between two sprites, as rastered at once); the panel's
  name rewriting a bank's texels inside a batch between two held sprites
  of another area (pixels as rastered at once); a bank's change read by
  held work in both areas, both rastered first (the second area's pixels
  the old words); at 2x, a bank
  sprite held across a take, the bank changed, the patch made from the
  copy and the other area reading it; the tick stand-in (`SoftGpu_InTick`)
  flushing a bank and a shadow sprite, held from it while the copy exists
  and rastered at once with nothing allocated when it would be made there;
  and, with the allocator wrapped, no memory for a copy: rastered at once,
  the area given up past the game's two clears, still with no copy made
  for what goes at once, and held again after the next. `OTHER` has two fixed cases of its own:
  widescreen on at 1x (a sprite and a quad into a full-screen area are
  rastered at once, VRAM and the widened picture equal the immediate run's,
  and with widescreen off the same two are held) and 2.2 million two-word
  dots, which pass the 4M-word queue limit once (the first dot is in VRAM
  before any settle, the end equals the immediate run's); they fail with
  the `SoftGpu_WideMargin` arm of `hold` or the re-settle at the limit
  taken out. A fixed case checks that with a mod's VRAM
  or at 2x a batch holds nothing, counts nothing and never holds the clock,
  and the `again` case that a clear of an area given up, with nothing held,
  holds the clock. Each of these taken out alone fails it:
  the load's, the move destination's and the immediate primitive's settles,
  the sampled-rectangle check, the snapshot of the state, the settle before
  a new area, the drop only on a whole cover, the poison's restore, holding
  bank primitives, clearing tags in a replay and the clean check (a fixed
  case each: tags painted over held work, and tags painted in the area
  before a primitive; the random frames alone catch neither), and a
  sampled rectangle one word wide, without its palette or without a
  sprite's wrap (a fixed case: a sprite past u 255 reading the other,
  held, area), an upload taken as unchanged when it is not, or when it
  sets the mask bit (a fixed case: zeros uploaded again under E6's mask
  bit while a held sprite reads them; the random frames as they are now
  do not meet it), a merged rectangle not grown (a fixed case: 60 sprites
  reading 60 texels, the last one uploaded anew), two merged to make room
  and not grown (a fixed case: 48 strip texels and one from the right half,
  each strip texel uploaded anew in a run of its own), a rectangle taken as
  within another when it is not, an 8-bit palette counted short or not
  past VRAM's edge (a fixed case: index 140 of a palette at 896, read at
  12,100 and uploaded anew), or a polygon's range short by a texel (a
  fixed case: 900 mirrored quads, turned ones and slivers, every texel of their page
  outside their range, and their greatest u's column and v's row, uploaded
  anew while they are held), or the settle before a new area (a fixed
  case: an area holds a sprite reading words of the other area, which then
  starts holding over them with no clear first and is settled first; the
  random frames clear first, which settles the reader, so only this case
  catches it). A fixed case checks `again`: an area that met the panel
  holds nothing after its next clear (made twice), nor after the one after
  a cycle with the panel, and holds again after a cycle without, or after
  one given up for its own texture (a bank before banks were held). Calm frames come four or five at a time
  (two cycles of each area or so), or with `again` too few held areas
  would be dropped for the test's own check; four or five so that a busy
  stretch starts on either area, and the test requires that each area's
  held work was still held when a busy frame's load, move, fill, store,
  settle, tags or state came (`SoftGpuDeferredStats.queued` says what each
  queue holds). Before, the stretches came four at a time and so always
  began on the first area, and calm frames' textures past x 1023 and 8-bit
  palettes wrapped into it and gave it up every cycle: the first area held
  no calm queue while a busy frame ran, which is where the x wrap, the
  8-bit palettes at x 768 on and the 2x1 self-move land; held primitives
  rose from 15-18 thousand a seed to 24-29 thousand. (Not
  checking a primitive's texture against its own area is not caught, and
  needs not be: the queue rasters in order, so a held primitive that reads
  its own area reads what the ones before it drew.) Of the 27 removals a
  scratch mutation script (not in the repo) makes, on this test: 15 fail
  the random frames' equality (two of them, holding bank primitives and
  the clean check, fail their cause counts first, and the equality
  without those); 10 only a fixed case (the settle before a new area,
  `again` three ways, the batch's clock gate, the clock around a clear of
  `given_up`, forgetting `given_up` at a state load, clearing tags in a
  replay, the mask bit's upload, an 8-bit palette counted only to VRAM's
  edge); one, `queued` left empty, only the count of held work busy frames
  met; and one, the own-area check above, nothing.
- The undo logs (same test): the random frames move a battle background's
  strip over the same 16x64 texels after each frame (now and then twice,
  at another place), and must have saved more writes than frames and still
  settled some by a write. Thirty-seven fixed cases (`soft_gpu_deferred_test
  fixed` runs only them), each played at once, kept back and with poison,
  all of VRAM and every store compared, and each checking its undo saves and
  settles by a write (the later ones also the settles by a slot given up, a
  primitive at once and all of VRAM): one load; three loads of
  the same texels with three different words; a load, a move and a fill
  over parts of each other, then loads under the mask; a load then the
  clear (a sprite after the clear reads the new words); sprites held after
  a load, one reading other texels (held with the log) and one reading
  saved ones (the area rastered first); a load and a move from the tick
  stand-in, nothing allocated; a full log by entries (the 33rd write) and by
  words; `SoftGpu_VramRaw` (the new words), a state and `SoftGpu_Vram` with
  a log outstanding; the shadow's sprite with its cells repainted and with
  them the same; both areas saving the same write; a bank's sprite (nothing
  saved); a 4-bit palette entry; 49 wrapping texel rectangles
  (`sampled_all`: the write rasters); a write wider than what is sampled
  (only that saved); writes wrapping past x 1023 and y 511 (a load, a fill
  and a move, each in two pieces); a textured polygon reading saved texels;
  partly overlapping sampled rectangles and writes whose pieces overlap; a
  write in two pieces whose second does not fit; an 8-bit palette reaching
  past x 1023; a texture window; one write that settles the other area while
  this one saves, and one with the other's log full; a primitive rastered
  at once over saved texels; a slot given up with a log; moves whose source
  and destination overlap, and one from saved texels; each switch with a log
  outstanding (copy reach, a mod's VRAM, `SetDeferred` on to on and on to off,
  the scale, a reset); the queue at `HELD_WORDS_MAX` with a log outstanding
  (two poly-lines of 3.5M and 0.7M words); and a tick landing as
  `SetDeferred` settles. Two copy cases at 2x make the patch after a held
  sprite's replay with the words swapped in, read back through the model
  copy, at copy reach 0 and 1. A scratch script (not in the repo) makes 25
  mutations: 20 of the undo code (the swap orders, no swap in or back, the
  oldest entry skipped, no settle first, the settle first on one entry,
  without the palette or on the other area, the log kept across a clear or
  reset for both areas, one sampled rectangle, `sampled_all` unchecked, the
  duplicate check taken as meeting, a full log taking the write, the caps
  off by one or ignored, the buffer made in the tick, a wrapped piece one
  word short, the rows not cut), the review's three (a wrapped piece
  unsaved, the settle-first check skipped for polygons, the duplicate check
  dropping any piece that meets one, which is the partial-meeting mutation
  again) and the two clock holds (`SetDeferred`, the counter's read): all 25
  fail the fixed cases alone, none needs the random frames.
- The same test's copy runs (2x): two seeds of the random frames at 2x
  with a model of the OpenGL picture's recorder and copy of VRAM (loads,
  moves and fills cut at VRAM's edges as `gl_picture.c` cuts them,
  primitives that only sample), replayed at the end of three frames in
  four, with settles of its own in the middle of a replay (the host
  lookups), widescreen on two frames in three, picture-only frames and
  palettes, the scale to 4x and back; played off, AUTO and AUTO with
  poison. Every word of the copy a textured primitive or a move reads in
  the drawing areas, and everything the 1x runs compare, must match, and
  held work must have outlived takes of the copy and made patches (about
  150 areas and 100 patches a seed). Fixed cases: a take between two
  sprites at one place (the patch is the first: rastered only up to the
  take), a fill that covers an area only by wrapping past x 1023, a
  replay's own settle after its last draw (its patch must not come back),
  a picture-only sprite reading held work the copy missed, a frame and a
  palette made picture-only while work is held, and what lets work be held
  (AUTO at 1x, a recorder without `patch`, one before its first take,
  widescreen). Each of these taken out alone fails it (a scratch mutation
  script, not in the repo, PR 3's list): the patch, rastering only up to
  the take, the take's marks, forgetting the patches at a take, the
  wrapped fill, `picture_only_reads` (both callers, and each), the
  picture-only checks while replaying (both, and each), `copy_on()` in
  `holding()` (refused, or unconditional), AUTO at 1x, the widescreen
  refusal, forgetting the copy at a new recorder, and `patch` in
  `copy_on()`.
- `MEMORIES_DEFERRED_POISON=1`: an area's words become magenta (0x7c1f) as
  its queue begins, and come back (then the queue is rastered) at the
  settle. A reader that does not settle sees magenta; frame hashes and
  dumps settle all of VRAM and cannot catch one. Debug only.
- `MEMORIES_TRACE=frames` logs, beside `draws:`, a `deferred:` line per 120
  DrawOTags: primitives held, dropped, rastered and rastered at once, areas
  cleared and settled, and the settles' time, in the draws (a batch's) and
  outside them (a reader's).

- `MEMORIES_FRAME_HASHES_EVERY=<n>` hashes every n-th frame only. Every
  hash (and every checkpoint a recording writes, one a frame) settles all
  of VRAM, so a run hashed every frame never drops anything; a sparse one
  does, and still sees in its hashes what a wrong drop or a late raster
  left.

The gate (a scratch script, not in the repo): every replay, headless at
1x on this Windows PC, played by one build five ways: with the switch off
and on while recording (a checkpoint a frame) with per-frame hashes, and
off, on and on with poison without recording, hashed every 7th frame. Each
run's checkpoints and hashes against those of the run with it off, never
against the stored ones. On the Windows build of this change, all 16 replays
(the three scripted state loads included) matched in all four comparisons;
hashed every 7th frame, the 13 recorded ones kept back 0.06-5.6 million
primitives each and dropped 68-71% of them (full duel: 3.4 of 4.8
million; at most 6 frames in 7 can drop), so the drops and the late
rasters were in what was hashed. (The scripted ones' logs are not
collected; their hashes matched.) Without `again` the replays with a
mod's bank held more only to raster it (3D Monsters 0.83 million instead
of 0.57, the x64 data mods 0.12 instead of 0.06, dropping as many).

The same with the target load (the HD pack, HD text and a scratch folder of
mods, a translation and every code mod among them), on a full duel's
session hashed every 7th frame: with it off twice, on, and on with poison,
the 2114 hashes were the same in all four (held 3.4 million primitives,
dropped 2.4 million; with `again`). A run on the interrupt clock
(`MEMORIES_CLOCK=interrupt`, with poison) finished the menus session with
work held and dropped (0.86 million held); its hashes cannot be compared.

Measured headless at 1x, on this Windows PC only (scratch scripts, not in
the repo, and a scratch build with a per-frame log keyed by the game's
main mode, as step A's;
sessions: Blue-Eyes 3D battles, full duel, menus, first duel; no
recording, hashes or shots, which would settle), the same frames with the
switch off and on, each session three times off and three times on,
interleaved, on this Windows PC while it was in use. "Dropped" is the
share of areas whose held work ended dropped, never rastered, out of all
that held any (one run); raster time is the draws (SoftGpu_Gp0) with it
off against the draws plus settles outside them with it on, per frame,
each frame's least of its three runs (the PC's own spikes, up to 80 ms a
frame, otherwise decide a few per cent either way: by their means two
runs with the switch off differed by up to 10% on the duel field, and by
far more on the campaign's few frames):

| Scenario | Bare: dropped | Bare: raster off -> on | With pack and mods: dropped | Pack and mods: raster off -> on |
|---|---|---|---|---|
| Duel field | 99.5% | 0.89 -> 0.05 ms (-95%) | 53 of 73 areas | 1.10 -> 1.10 ms (-0.5%) |
| 3D battle | 73.8% | 1.75 -> 0.59 ms (-66%) | 73.7% | 1.83 -> 0.60 ms (-67%) |
| Menus | 99.1% | 0.71 -> 0.05 ms (-94%) | 99.5% | 0.77 -> 0.58 ms (-25%) |
| Campaign | 99.8% | 1.17 -> 0.03 ms (-97%) | 98.3% | 1.25 -> 0.27 ms (-78%) |
| All | 91.4% | 1.16 -> 0.21 ms (-82%) | 80.4% | 1.29 -> 0.77 ms (-41%) |

The build before (no `again`, every primitive's rectangles taken first),
measured the same way: pack and mods, duel field 1.14 -> 1.18 ms (+4.2%), 3D battle -67%,
menus -27%, campaign -80%, all -39%; bare as above. The duel field then
held about 14 primitives a frame and rastered them at its first bank or
shadow primitive, nearly every frame (0.3% of its areas dropped); now it
holds in 73 cycles of 17463 frames, and its time with the switch on is
its time with it off. Menus and the campaign drop as much work as before
(18.3 thousand and 432 thousand primitives) and hold far less in vain.

With the switch off (`MEMORIES_DEFERRED_RASTER` unset), measured on
`59ad1683e1` against the change it builds on (`07623c60e4`, settling), headless at 1x on this
Windows PC only: three interleaved runs of each build, the duel field and
the 3D battle, bare and with the pack and the mods. The draws'
(`SoftGpu_Gp0`) time per frame differs by -4.2% to +1.5% between the two
builds, within the noise (two runs of the same build differ by up to
5% either way), and the frame hashes of five runs (about 40 thousand
frames) are identical between them. The off path has changed since only
where it tests `holding()` instead of the switch, in a clear that
looks at `given_up` only when something is in it (never, off), in the
`forget_given_up()` calls (a reset, a state load, a new scale, a new
recorder, the switch, a mod's first VRAM binding), and in the per-binding
hook call (`Mods_VramUsersChanged`): the last two return at once with the
switch off, and none of the changes was measured on its own.

- Bare, what still rasters is the 3D battle's palette move
  (`func_8004E9A0.c`), which writes texels its held model samples every
  frame (26% of its areas; step A's "+4", copying the old texels, would
  keep them), and a few reads.
- With the pack and the mods a duel frame always has primitives that
  sample the pack's shadow or a mod's bank (4.3 million bank and 0.8
  million shadow primitives over 17463 frames), so nearly nothing can be
  dropped; `given_up` and `again` make it cost what not holding costs
  (without `given_up` it cost 20% more, with it alone 4%). No loaded mod
  bound `SoftGpu_Vram` or `SoftGpu_StateData` (the build measured counted
  such primitives as `OTHER`: there were none). Menus
  sample the shadow too; the 3D battle samples neither, and saves as much
  as bare.
- This is the headless share, which stands in for the OpenGL picture at 2x
  and above, where nothing shows VRAM. A window at 1x presents (and so
  settles) the buffer just drawn every frame and saves nothing.

#### At 2x and above with the OpenGL picture

There the CPU's raster at 1x is drawn only for what reads VRAM back (the
picture is the GPU's), which is why AUTO holds there and only there. What
it takes:

- The OpenGL copy of VRAM. `gl_picture.c` draws its primitives into the
  scaled picture only; its copy of VRAM (`vram_texture`, which they sample
  and `apply_move` copies inside) is VRAM whole and raw after each
  replay (`upload_vram`, which takes it only where the record has not made it
  so already), then changed by the record's loads, moves and
  fills. So it misses what is held when it is taken. `upload_vram` calls
  `SoftGpu_CopyTaken` right after it reads VRAM, which notes for each held
  area how many primitives it held then (`HeldArea.copied`). When such an
  area is settled, those are rastered first and the area's words kept as a
  patch (the area as the copy should have had it), then the rest. The
  recorder takes the patches (`SoftGpu_CopyPatches`, its `patch` callback,
  which writes the copy only, never the picture) at the start of its next
  replay, before anything in the record, and at every `flush_runs`, before
  it draws and before the transfer that flushes it, whether it drew
  anything or not (the replay's own host lookups, `HdText_Hud` and the
  others, settle too, also for a primitive that then draws nothing). Why
  this is exact, and why not an `OP_LOAD` in the record: a
  patch is the area as it was at the last take, which is what the copy
  holds with the switch off from the replay's start until the first write
  into the area in the record; and every write or read of the area in the
  record has a CPU counterpart (a load, move, fill or primitive) that
  settles it first (or drops it, for a whole clear), so the patch exists
  before the replay reaches it, and an area is patched at most once a take
  (its next queue starts after it). In the record, a patch would land
  after its reader: `SoftGpu_Gp0` records a batch whole before rastering
  it, and loads, moves and fills are recorded before they settle. A
  patch the recorder has not taken when it takes the copy again is
  forgotten (the copy then has those words, rastered further). The tick is
  held off from the copy's read to `SoftGpu_CopyTaken`. A settle can come
  from the tick (its LoadImage, StoreImage, MoveImage or ClearImage), so a
  patch is made without allocating: the patches share one buffer of VRAM's
  size, made on the main thread at the recorder's first take, when nothing
  can be held yet; it is always enough (the areas held at a take never
  overlap and lie in VRAM, one patch an area), and without it no copy is
  kept, so nothing is held. `tools/pc/check_vram_readers.py` checks the
  calls' places in `upload_vram`, `GlPicture_Replay` and `flush_runs`
  (`COPY_KEEPING`).
- The clock and the record: while work can be held or is, a transfer from
  outside a batch (`SoftGpu_Load`, `Move`, `Fill`) and a batch
  (`SoftGpu_Gp0`) hold the tick off from their record to the end of the
  transfer, so record and transfer are one. Otherwise a tick in between
  records its own transfer after this one but makes it first; with held
  work that could drop an area the copy missed (a tick's clear) before a
  move out of it that the record still replays first, from the copy's
  stale words. With nothing held and nothing holdable the path is as
  before (a tick there reorders both alike).
- Only a recorder with `patch` that has taken its copy since it was set,
  naming itself (`SoftGpu_CopyTaken(&recorder)`), lets work be held
  (`copy_on()`); so a test's recorder, a mod's or the OpenGL picture
  before its first replay hold nothing. `SoftGpu_SetRecorder` is lent to
  mods, and a mod's recorder, made with an older header, ends before
  `patch`: it is never read that far (`copy_on()` checks `copy_kept`
  first, and only the recorder that names itself is marked;
  `SoftGpu_CopyTaken`, `SoftGpu_CopyPatches` and `SoftGpu_SetCopyReach`
  are not lent), and a translated build resolves a recorder only as far
  as `capture`. A new recorder or a new scale forgets the copy and its
  patches (`forget_copy`): nothing is held until the copy is taken again.
- A fill that covers a held area only by wrapping past VRAM's edge settles
  it instead of dropping it while the copy misses it (`fill_reaches`):
  `apply_fill` cuts a fill at the edge, so the copy keeps the old words
  there.
- Picture-only primitives (`SoftGpu_PictureOnlyClut`,
  `SoftGpu_PictureOnlyFrame`) are drawn by the recorder alone and never
  held; what they sample is settled as they come (`picture_only_reads`),
  so the copy gets it. A held primitive was not picture-only as it came,
  so it is rastered whatever the two say when it is settled (the checks
  are false while replaying).
- Widescreen: with a recorder at 2x and above the recorder draws the
  targets and the software GPU's are neither rastered nor shown
  (`SoftGpu_WideFrame` settles nothing then), so an area with a target
  holds as any other; `wt->drawn` is counted as a primitive comes.
- PGXP is the recorder's alone (the raster never reads `precise`); a
  capture settles its source as it comes; the life-point panel's name is a
  1x matter (`panel_page`); a new scale or recorder, a state load and a
  resync settle everything first. A lost OpenGL ES context
  (`GlPicture_Lost`) keeps the recorder and asks for a resync, which
  settles everything and takes the copy whole again.
- The replay's host lookups (`HdText_*` in `gl_picture.c`) read VRAM at
  replay time and settle what they read, which rasters a held area they
  cross for nothing but correctness.
- Reads the OpenGL pass makes beyond the texels the coordinates span, so
  beyond what the raster settles of a primitive (`texture_rects`):
  - Texture xBR (`texture_xbr`) does not clamp its centre texel `e` to the
    primitive's `bounds` (clamping it changed xBR pictures), and clamps the
    neighbours only to the span of `bounds` and `e`, so it reads as far as
    `e` leaves `bounds`. Without anti-aliasing a fragment's centre lies in
    the primitive, so its coordinates lie within the vertices'; `back`
    moves them on by less than 2 texels and the 1/256 does not carry
    `floor()` further: `e` is at most one texel past the last u and v,
    never before the first. With anti-aliasing a pixel's centre can lie
    outside the primitive and the corner step adds half a pixel, both as
    many texels as a pixel spans: no bound short of the page, which
    `texel_word` wraps. `gl_picture.c` tells the software GPU that reach at
    each replay, before the patches (`SoftGpu_SetCopyReach`: 0 with xBR
    off, 1 with it, `SOFT_GPU_REACH_PAGE` with xBR and anti-aliasing), and
    `texel_rect` takes it in while the copy is kept: one more u and v, or
    all of the page on an axis that would wrap. A change settles
    everything (what is held was let hold under the old reach). With xBR
    off (the default) nothing changes.
  - HD text (flag 16) reads its palette at whatever index its atlas holds
    under the pixel, 0 to 255, a neighbouring glyph's or label's too where
    the pixel's centre lies past its own; the raster settled only the
    entries the console's texels index (16 for a 4-bit glyph). Each HD
    text primitive settles its palette row whole (`ink_palette`, 256
    entries, wrapping as `word_at` does) as the replay gathers it, so
    `flush_runs` hands the patch over before it draws (`HdText_Hud` and
    `HdText_FieldWord` already settled theirs).

The gate at 2x and 4x (scratch scripts, not in the repo; a scratch build
with a window that is never shown and a per-frame hash of the scaled
picture read back from the GPU, which settles nothing): one build, each
scenario played three ways, `MEMORIES_DEFERRED_RASTER=0`, unset (AUTO) and
unset with poison, with every frame presented (`fps` -1), no recording
(its checkpoint a frame settles all of VRAM), and a picture and a VRAM hash
every 30 VBlanks. Every frame's picture hash, every picture and every VRAM
hash matched in all of them: menus, the story's first duel, a full duel
(field and 3D battles) and a duel field with a state saved and loaded
twice, each at 2x and 4x, bare and with the HD pack and HD text; the menus
and the full duel at 2x with every mod of the target load (picture-only
frames and palettes, banks); the menus and the first duel at 2x with
texture xBR; widescreen (`aspect` 2, its widened picture hashed) on the
full duel bare and the menus with the pack at 2x; the first duel with
the scale changed from 2x to 4x in the middle (`MEMORIES_SCALE_AT`); the
menus at 2x with the texture dump on (`MEMORIES_DUMP_TEXTURES`, its 2082
files the same too).
Each AUTO run held and dropped work and made patches (the
full duel at 2x, bare: 4.8 million primitives held, 4.2 million dropped,
1302 patches over 14677 frames; with the pack 3.5 million held, 3.0
dropped, 757 patches). With poison on the interrupt clock
(`MEMORIES_CLOCK=interrupt`) the menus and the full duel at 2x finished
holding as much, and their pictures matched the default clock's. Found on
the way, not the deferred raster's: the HD pack's automatic fast drawing
(`fast_wanted`) turns on from frame times, so a slower run (one with the
switch off at 4x) drew differently from frame 11642; the gate pins it
off (`hd_fast` 0). With xBR and 4x anti-aliasing together two runs with
the switch off differ from each other. At 1x the gate of "The deferred
raster" (every replay, headless) also ran with the variable unset, which
is AUTO and must hold nothing there: its checkpoints and every frame's
hash matched the run with it off in all 16 replays, as did the runs with
it on and with poison.

After the review's fixes (the reach, the HD palette rows, the clock, the
patches at every flush) the gate ran again on one scratch build of them:
the menus, the first duel and the full duel at 2x and 4x, bare and with
the pack; the full duel at 2x with the target load; texture xBR alone
(no anti-aliasing) on the menus, the first duel and the full duel at 2x;
and the interrupt clock with AUTO and with poison on the menus and the
full duel at 2x and 4x, against the default clock's run with the switch
off. Every frame's picture hash, every picture and every VRAM hash
matched, and with xBR off the deferred raster's counts (held, dropped,
rastered, settles by cause, patches) were the same as before the fixes
to the primitive, so the measurements below still hold. The full duel's
patches (1302 at 2x bare, 734 of them in its 3D battles) are the gate's
own doing: its VRAM hash every 30 VBlanks settles everything. Played
without those (the sessions' own pictures only), its battles make none,
as nothing the game does there reaches held work. So a duel with 3D
battles that do (Blue-Eyes White Dragon against Simon Muran, four
attacks; the model's palette move every frame settles held work, 3053
times) was played three ways at 2x bare without the periodic hashes:
1527 patches inside its battles, and every frame's picture the same in
all three (14100 frames). With xBR the full duel
holds as much (4.71 against 4.77 million primitives) and drops less (3.87
against 4.22 million): what xBR reads one texel further settles more.
With xBR and 4x anti-aliasing (the whole page, AUTO only: that picture
differs from run to run with the switch off too) it still holds 4.67
million and drops 3.73. On
the duel field with the pack or the target load nothing is held: the
area is given up at 99.9% of the frames (152 and 330 primitives a frame
rastered at once, no settles), not held and settled each frame.

Measured on this Windows PC as at 1x (above: three interleaved runs a
session with the switch off and AUTO, the per-frame least of the three,
raster time the draws plus settles outside them), with the window never
shown and every frame presented, on the gate's scratch build:

| Scenario | 2x bare | 2x pack and mods | 4x bare | 4x pack and mods |
|---|---|---|---|---|
| Duel field | 0.94 -> 0.05 ms (-94%) | 1.16 -> 1.18 ms (+1%) | 0.93 -> 0.05 ms (-95%) | 1.15 -> 1.16 ms (+0.4%) |
| 3D battle | 1.82 -> 0.61 ms (-67%) | 1.91 -> 0.63 ms (-67%) | 1.79 -> 0.60 ms (-67%) | 1.89 -> 0.61 ms (-68%) |
| Menus | 0.74 -> 0.05 ms (-93%) | 0.80 -> 0.61 ms (-24%) | 0.73 -> 0.05 ms (-93%) | 0.80 -> 0.61 ms (-24%) |
| All | 1.23 -> 0.25 ms (-80%) | 1.38 -> 0.86 ms (-38%) | 1.21 -> 0.24 ms (-80%) | 1.36 -> 0.85 ms (-38%) |

Two runs with the switch off differed by 2-6% on the duel field (the 2x
runs overlapped a long build here; the 4x pack runs were made again on a
quieter PC). The duel field with the pack is the shadow's and the banks'
(left, below): it holds as at 1x, given up nearly every frame.

On the Samsung A22 (a debug APK of this branch, mods off, the game's own
frame trace; at 4x three runs each way, interleaved, a 10 s duel-field
window and two 8 s windows of 3D battles; at 2x two runs each way): on
the duel field the raster (draws and settles outside them) went from 5.3
to 0.44 ms a frame at 2x and 4x, and the game's work a frame from 6.7 to
2.4 ms; the present grew from 5.6 to 7.1 ms (the replay from 2.5 to 3.6
ms, with no patches there, so the same GPU work), so the two together
went from 12.3 to 9.5 ms at a steady 60 frames a second. Why the present
grew (simpleperf on a profileable build of the same APK, and per-thread
scheduler counters): the replay, the present and the game's own code run
the same instruction counts both ways but take 35-40% longer with AUTO,
because with the raster gone the lighter game thread is kept on the
phone's small Cortex-A55 cores (its run time on the big A75 cores falls
from 50-57% to 8-10%, the small cluster at about 1.3 GHz). About 0.7 ms of
the replay's 1.0 ms rise is that, measured; the other 0.35 ms is inferred
from the thread's run-queue wait rising as much, not measured. AUTO's own
new code (`SoftGpu_CopyTaken`, `SoftGpu_CopyPatches`, the upload's
`sigprocmask` pair) costs about 0.02 ms a frame. The CPU time the threads used (`/proc`, 4x, three interleaved
runs each way) says the same: the game's thread (which also replays)
14.2 -> 11.7 ms a frame on the duel field, the whole app 22.9 -> 17.6. In
3D battles little is saved: the raster went from 6.5 and 8.0 ms to 4.5
and 5.5 (the background's palette move rasters what is held, settles
caused by a write), the game's thread's CPU time 28.1 -> 27.0 and 44.9 ->
41.5 ms a frame, the whole app's 42.6 -> 43.4 and 71.9 -> 66.8, at 29 and
23 frames a second either way (the first battle runs at its own 30 a
second, the second below it with the switch off too). The battles'
frame rates differ by no more than runs with the switch off differ from
each other: in new interleaved windows of the first battle, 26.98 off
against 26.92 AUTO at 4x and 28.83 against 28.98 at 2x; the second
battle's window was not run again. With the
virtual clock (`MEMORIES_DETERMINISTIC=1`), three pictures of a duel taken
over the control channel were the same with the switch off (twice), AUTO
and AUTO with poison, at 2x and 4x, and at 2x with the OpenGL ES context
lost and made again before them (`MEMORIES_TEST_GL_RESET`), off, AUTO
and poison.

Left then, and done since (above, "The deferred raster"): what samples the
pack's shadow or a bank is held too, from a frozen copy, and a write over
texels that held work samples goes into the undo log. So the battles' palette
move rasters nothing any more, and the A22's battle figures here are of before
that. And 3D models are a marker each, one held primitive or a few, not one a
polygon (`notes/gpu-models.md`): mods', the monsters, and the campaign map, the
arena and the duel's board.

What is left:

- The walk itself. Each primitive of the list is parsed, its state and texels
  noted and its words copied, to be dropped by the next clear. On the A22 it was
  0.5 ms a frame on the duel's field, 0.6 to 0.7 on the map, 0.9 on the password
  screen and 0.9 to 1.1 in an attack, before the models of the game's own were
  markers. On the map they were 1,070 primitives held a frame and are 49.
  Beyond that it could go only by keeping whole lists.
- The queues are safe from the clock's tick (held off), not from another
  thread: nothing but the game thread may call the software GPU.
- The cost of holding where little is dropped (the copies, the palette
  scan of an 8-bit palette at x 768 on) has been measured on this PC only;
  on a phone `given_up` matters more, and the scan may want a cache. `again`
  is only for a panel, or a bank or the shadow that got no frozen copy (no
  memory for it).
- `given_up` is forgotten whenever the switch changes, at a reset
  (`SoftGpu_Reset`), a state load or a new scale (`SoftGpu_PictureFromVram`),
  a new recorder and a mod's first VRAM binding: what was given up belongs
  to frames before them. It only decides what holding costs, never what is
  drawn (a fixed case checks that the next primitive holds after a state
  load and after a reset).
- Mods: a mod that binds `SoftGpu_Vram` or `SoftGpu_StateData` turns
  holding off for the rest of the run (`Mods_VramUsers` never goes down).

#### What a replay costs on a still screen

A Galaxy A22 took 3.3 to 3.7 ms for a replay on every flat screen at 2x, 3.6 with nothing drawn at all (December 2026). Of 2.6 ms
of the thread's own time simpleperf gave 0.3 to the flush, primitives and all, and 0.4 to `upload_vram`; by elimination the rest was in
the frame's two fills, as naming programs and textures is all else there is. Those fills were four passes: a frame begins with two of its drawing area, the
same twice, and each went to VRAM's texture and then to the picture. And then all of VRAM went up into a texture that the
passes just queued still wrote and read. What was not needed is left out:

- **A fill that VRAM's texture has already** (`vram_fill`, `blanks`). What is drawn goes into the picture, never into that texture, so
  the area stays as the last clear left it, and the next one with the same colour changes nothing. The last four fills are remembered as
  rectangles of one word, and forgotten when a load, a move, a patch or another fill writes in one.
- **All of VRAM after a replay** (`upload_vram`) unless VRAM has words that the record does not give the texture.
  `SoftGpu_CopyApart` says so, from flags set by what writes VRAM: a primitive rastered into it (a settle's too), a transfer past an
  edge, with mask bits or onto a part of itself, a tick in the middle of another, a mod that has the pointer. Nothing is compared:
  reading two megabytes costs a phone what copying one does. Nor is only what changed sent: a part of a texture that queued draws
  still read has to wait for them or be copied whole by the driver (tried before: 3.4 ms became some 10). `SoftGpu_CopyTaken` is
  called all the same, so what is held and patched is as before. A replay with a resync in it, or with something recorded
  since it began, uploads as ever.
- **A move that would change nothing** (`known_moves`). A 3D battle moves one of three strips of its ground's texels onto the same
  place in every frame and changes the strip each eight or ten VBlanks; a move is three copies between textures and a quad. It is left out
  while nothing was written or drawn at either place since it was made. The game's move of two words onto themselves, once a
  frame, no longer ends a flush.
- **Fills wait for the flush** (`fills_late`, below) on all of OpenGL ES, not with anti-aliasing alone: one clear for two, and in widescreen
  no copy of the picture into its target for each.
- The record is not copied before it is read: the two arenas change places.

What it saves on the phone is not measured yet. Mesa's software driver on OpenGL ES at 2x, where drawing is the CPU's too, January 2027, a replay
against one with `MEMORIES_GL_VRAM_COPY=always`: Options 1.8 ms for 35.0 (the thread's own time 0.6 for 1.6), the duel 3.8 for 35.3, the map 18.8 for
46.3, a 3D battle 39 for 84, where 90 of 120 moves are left out. Most of it is waiting: an upload into a texture that queued draws read
waits for them there.

`MEMORIES_GL_VRAM_COPY=always` makes every fill and move and uploads after every replay, to compare. With `MEMORIES_TRACE=frames` the line
"OpenGL picture's parts" splits a replay's time every 120 of them: `start` (programs, settings, patches), `reading` the record, `fills`, `loads`, `moves`,
`textures and state` of a flush, `vertices` going up, `draws`, `VRAM`, `end`. The thread's own time follows: what is missing from the sum was
spent waiting. Then how many uploads, fills and moves were made and left out.

**Zink makes copies too early** (`texture_written`, `early_copies`). Mesa's OpenGL over Vulkan, which nouveau's users on Linux have, puts a copy
into a texture before draws that were asked for first and sample it, if nothing else wrote that texture since the last flush. The fill of each
frame was such a write and hid it; without it a 3D battle's torches had the next frame's flame in half of the pictures (148 of 300; Mesa 26.2.4,
OpenGL over lavapipe). The calls are in order and no texture is sampled while it is drawn into or copied from, so the order is OpenGL's to keep; with `ZINK_DEBUG=noreorder`
the same calls give 300 right pictures. Where the renderer's name has "zink", draws that are queued are sent off with `glFlush` before
VRAM's texture, a scratch copy or the capture is written. `MEMORIES_GL_EARLY_COPIES=0` or `1` says it for any driver, to compare.

`tools/pc/test_gl_vram.py` plays ten screens each way: the pictures and VRAM's hashes have to be the same, and a game
with test hooks reads the texture back after every replay without an upload (`MEMORIES_GL_VRAM_CHECK=1`) and compares it with VRAM. With `--each N` it compares the picture of every replay, hashed by the game
(`MEMORIES_GL_PICTURE_HASHES=1`, test hooks too): a picture or a hash of VRAM asked for from outside settles what is held, which has VRAM uploaded
and hides such a fault.
`pc_soft_gpu_deferred` does the same with random transfers and primitives, and `test_gl_join.py` with random lists
in which fills and moves come again.

### OpenGL ES 3 (Android)

On Android the picture pass runs on OpenGL ES 3.0 or later, so internal
2x and 4x are drawn by the GPU (the software picture costs a phone far more
than a desktop) and HD text, HD numbers and labels, the opponent's name and
PGXP are there. `gl_picture.c` uses nothing past ES 3.0 (integer textures
and framebuffers, `texelFetch`, array textures, multisampled
renderbuffers, blits). Its shaders are one source: on ES (`GL_VERSION`
starting "OpenGL ES ") `es_source` replaces the `#version 130` line with
`#version 300 es` and high precision for float, int and the samplers, and
drops `noperspective`, which GLSL ES does not have. Every vertex's w is 1,
so the perspective-correct interpolation ES does instead is the same up to
rounding. The desktop strings are untouched.

There is no context of the game's own there. SDL's renderer (opengles2)
presents, as it did, but `create_window` asks for an ES 3.0 context
(`SDL_WINDOW_OPENGL` and the context attributes before
`SDL_CreateRenderer(window, "opengles2")`), and the pass draws in that
context between the renderer's batches. `es_enter` flushes the renderer
(`SDL_FlushRenderer`, which also makes SDL set its own state again) and
makes the context current; `es_leave` puts back what SDL sets once and
relies on: the framebuffer it draws into and its pixel alignments of 1. The
pass's frame reaches the window through a texture of SDL's own, the size of
the shown area: `GlPicture_CopyInto` blits the picture's area (or the
widened picture) into it, and the renderer draws it with the menu over it.
SDL owns that texture and the pass only draws into it, so either side can
make its textures again without the other. (Wrapping the pass's own
texture as an SDL texture does not work: SDL's `GLES2_CreateTexture`
specifies the storage of a texture it is handed, which wipes it.) A
repaint of the menu over a still frame shows the same texture again.
`use_gl` stays 0 on this path: the desktop presenter is not used, and the
effects of `present_pass.c` are drawn in the renderer's context ("Present
pass" above). A device without
ES 3 (or a failed context) gets the renderer SDL picks and the software
picture, as before, and Video > HD text says "needs OpenGL ES 3".

Limits on ES: internal resolution up to 4x (8x is refused: 128 MiB per
picture texture; the menu does not list it, and a saved or scripted 8 falls
back to 4x with the notice, "Internal 8x" above), anti-aliasing up to 4
samples (8x is given as 4x). The
GL version, renderer, GLSL version and any shader compile log go to
standard error, which the app forwards to logcat (`adb logcat -s
memories`: "OpenGL picture: OpenGL ES 3.2 ... on Adreno ..., OpenGL ES
GLSL ES 3.20", then "OpenGL picture pass on").

**Subtractive blending with framebuffer fetch (Mali).** A subtractive
(mode 2) primitive is a run of its own, drawn twice (its opaque texels,
then its semi-transparent ones with `GL_FUNC_REVERSE_SUBTRACT`), and the
normal stretch after it is another run. A 3D battle's attack effect
(about 31 frames) draws about 400 subtractive triangles a frame, one at a
time between normal ones: one flush of about 890 runs and 1,360
`glDrawArrays`, against 35 runs before the effect. On a Samsung Galaxy A22
(Mali-G52, OpenGL ES 3.2) at 2x that flush took 42 ms of CPU a frame and
about 180 ms on the effect's first frame, 27 to 44 VBlanks missed around
it over the runs measured; the same state and uniform calls without the
draws took 1.6 ms, so the time is in the draw calls (likely the driver's
cost per draw; a desktop NVIDIA driver makes the same calls in 0.2 ms).
Where the driver lists `GL_ARM_shader_framebuffer_fetch`, the pass also
builds `fetch_program`: the fragment shader with `FRAMEBUFFER_FETCH`, in
which a semi-transparent texel of mode 2 reads the pixel under it
(`gl_LastFragColorARM`) and writes `max(dst - src, 0)` with alpha 0, which
the blend (one, source alpha) passes through as it is: the subtracting
pass's equation, in the same draw. Reading the picture costs the GPU, so it
is used where the draws cost more: in a flush with at least 128
subtractive runs for one target (`FETCH_MIN_RUNS`; counted per target, the
picture or a widescreen target, since in widescreen a primitive is drawn
into both: the map's flushes have 128 to 188 subtractive runs in all
there, 64 to 94 for one target), `fetch_join` joins each stretch of
runs of one state from its first subtractive run to its last into one run
drawn with `fetch_program` (`fetch_use` switches programs per run); the
runs around them, and every other flush, are drawn as before. On the A22
(OpenGL ES, mods off, no pack), a subtractive primitive is in most of the
game (the PC's count, 2x: the boot, the menus' fades with 30 subtractive
runs a flush, the campaign map with 64 to 94 in every flush, Free Duel,
the duel, 3D battles, the credits), and at 4x the map fell from 46.7 to
35.3 frames a second when every flush with one used `fetch_program`, 43.8
when only the span between its subtractive runs did; the steady 3D battle
(a median of 8 a flush over two whole battles) kept 30 frames a second
with the GPU busier. The attack effect has about 460 in its flush.
Not used with anti-aliasing. The shader is given one color for a pixel whose samples differ, and what it writes
goes to all of them, so an edge drawn before is lost under it. On the A22, from the same saved states with and without it, card
37's attack was the same picture; in five of 14 of card 272's, a fighter under thick smoke, some 2,000 pixels a picture differed by up to 65
levels: dark lines along the inner edges of the model's triangles, and a jagged outline. The two passes subtract from
each sample, as they do in renderbuffers. Mesa's EXT extension runs once a sample and gives the two passes' picture,
so no test on a PC shows this; `test_gpu_models.py` asks that no flush was drawn with it.

**Two passes put together** (`gl_join.inc`) is what anti-aliasing on OpenGL ES has instead. What makes the two passes slow is not the
pixels but the draws: a frame of card 272's attack has over a thousand, each with its program, uniforms and
blending. Yet the opaque texels of a subtractive primitive blend as a normal one's do, and primitives that do
not lie over each other have no order. So a flush's plain triangles are put in layers, normal and subtracting in turn, and each layer
is one draw by one program (`PLAIN_JOIN`); from one to the next only the blending equation changes. A triangle goes into the
first layer of its kind that is not under one drawn before it in the same place, by a grid of cells of 4 x 4 words. In the
last windows of 120 frames of these battles 454 draws a frame became 118 (card 272) and 248 became 79 (card 37), 908 became 240 in
widescreen. And a palette without an opaque colour, which all but a few of these have, needs no first pass: 3.6 cycles a pixel for 7.0
(`malioc`). For that the renderer keeps a copy of VRAM's words (`mirror`) while there are such primitives, a megabyte copied a
frame. The pictures are the two passes' over both whole battles, in 4:3 and widescreen, and without anti-aliasing: the same bytes, but that
an untextured primitive between subtractive ones is the plain program's in a layer and the picture's own by itself, so that a value is 1 level
off now and then (3 pixels in 40 pictures). Only the part of a triangle inside the drawing area counts for the grid. Whatever the
plain programs cannot draw ends a stretch and is drawn as before.

A flush needs 128 subtractive runs for one target, as for framebuffer fetch: the layers cost the CPU, too. The campaign map has 64 to 94, and with
layers took the A22 17.0 ms a frame at 2x with 4 samples, for 15.6 as they come (15.8 without anti-aliasing): it lost its 60 frames a second.

Without anti-aliasing framebuffer fetch stays: on the A22 card 272's battle at 4x missed 63 VBlanks and then 180 with layers, for 188 and 190
with fetch, no steady gain; and with texture xBR or a pack's image a flush is not put in layers, which fetch joins all the same.

`tools/pc/test_gl_join.py` tries it, and the late fills: the built game (no release's) draws random lists of every kind of primitive, blending, palette,
area, load, move and fill, by two passes and by layers, and compares the pictures; and it has to find six faults put in on purpose, a grid that does not
keep the order and a palette misread among them (`gl_join_fuzz.inc`, `MEMORIES_TEST_HOOKS`). It has Mesa draw on one thread: with several,
llvmpipe now and then reads old words of VRAM after a move, and the same list drawn twice is not the same.

`MEMORIES_GL_FETCH` has a word for each way, to compare: `0` two passes as they come; `join`, also without anti-aliasing;
`sample`, fetch with the shader run once a sample (`FETCH_PER_SAMPLE_ARM`): right by construction, as the plain program takes its attributes at the
pixel's corner whichever sample it is run for, and 18.5 cycles a pixel with 4 samples; `pixel`, fetch as without anti-aliasing, with its wrong edges.
Fetch is not used, either, where the extension is missing (desktop
GL, GPUs without it), where its program does not build (once: "no
framebuffer fetch" in the log), or with `MEMORIES_GL_FETCH=0` (the
subtractive primitives then draw in two passes as before). "framebuffer
fetch on" in the log says it is available; with `MEMORIES_TRACE=frames`,
"N flushes drawn with framebuffer fetch" counts them every 120 replays.
The first start after an install compiles one more program (and since December 2026 two plain ones,
[below](#plain-primitives), not timed): 337 ms on the
A22 against 6 without; later starts take 5 to 13 ms (the driver keeps
it). `GL_EXT_shader_framebuffer_fetch` (Adreno, PowerVR) is not used: it
has not been tried on a device (`MEMORIES_GL_FETCH=ext` takes it, for the test).
Measured on the A22 (22 November 2026, mods off, no pack, three runs a
side, `MEMORIES_GL_FETCH=0` against the default on the same APK, the
game's 120-frame trace windows): in the attack effect at 2x, 38.5 VBlanks
missed (27 to 40.5) and a worst frame of 101 to 255 ms became 0 missed and
at most 13 ms; at 4x 45.5 (24 to 47.5) became 37.5 (37 to 38) and the worst
frame 134 to 252 ms became 47 to 53 ms, the effect still GPU-bound (about
26 frames a second, the GPU at 80% against 69%). The duel field, the map and
the steady 3D battle drew no flush with it and kept their frame rates (the
map at 4x 46.5 against 46.6 frames a second). The picture is the same:
lockstep frame dumps (`MEMORIES_DETERMINISTIC=1`, `MEMORIES_DUMP_PICTURE=1`)
of the effect against the two passes, and the scaled picture of every
replay on the desktop (which never takes this path) against the build
before it.

**A lost context.** Android may lose the GL context while the app is in
the background; SDL then makes a new one and sends
`SDL_EVENT_RENDER_DEVICE_RESET`. SDL's GLES2 renderer cannot go on (its
context is the lost one), so `reset_renderer` forgets the pass's GL names
(`GlPicture_Lost`, nothing deleted: they went with the lost context), destroys and makes the renderer again,
starts the pass in the new context and lets the next frame make the
textures again; the pass's first replay draws the picture again from VRAM
(as a resync does). Where the pass does not start again, or its frame
cannot be copied into the renderer's texture, `GlPicture_Stop` takes its
recorder out of the software GPU, which draws the scaled picture again
from VRAM, as on a device without ES 3, and deletes every GL name the
pass holds (at 4x with anti-aliasing the picture and its copies are
hundreds of MiB); a `GlPicture_Init` that fails half way deletes what it
made. A pass given up stays off for the session: a reset starts the pass
again only when it was on. The reset is handled inside a present (the
pump in `begin_present`), which may be copying the software GPU's
picture, and the recorder's return (`SoftGpu_SetRecorder`) frees that
picture (before 2026-10-09 a failed copy followed by a reset read the
freed picture there and crashed).
`MEMORIES_TEST_GL_RESET=<frame>` sends that event at a frame, with nothing
lost, to try the path anywhere; `<frame>fail` also keeps the pass from
starting again. `MEMORIES_TEST_GL_COPY_FAIL=<frame>` makes that frame's
copy fail, as when SDL cannot make its texture.

On ES the pass needs a vertex array of its own (`glGenVertexArrays`, core
in ES 3.0): SDL's renderer draws with the one there is, and the pass's
attribute changes would turn off SDL's. Without it the pass does not
start. `es_source` converts GLSL 1.30 alone and refuses a shader whose
first line is not `#version 130`.

**The mods' overlays by the GPU** (`src/pc/render/overlay_gl.c`). `mods.c`
hands the calls of a pass (fills, pictures, text drawn once into a picture)
to a sink as the mods make them, which keeps the pictures as textures and the
calls as quads; the window draws the quads with each frame. A mod may paint
its buffer again between two calls, or free it. Text's pictures go after 60
passes without being drawn, and past 16 MB the oldest of those that the last
pass did not draw: what is on the screen stays, however much it is. A line
wider than 1,024 pixels is in pieces, cut out of one drawing of it. Textures
let go of (32, 4 MB) serve for the next picture of their size. Measured where
text changes every frame (32-bit, Mesa on the CPU, whose textures count): 190 MB
against the canvas's 152 in a 640x506 window, 227 against 169 at 2400x1080 with
eight long lines, 331 against 210 for a long list at 3840x2160. Desktop OpenGL uses the fixed
pipeline; macOS's core profile and OpenGL ES 3 one small program, whose
vertices are sent once for each pass that changed. On ES the sink is set
when the renderer's context is there (`es_open`) and again after a reset; its
`begin` and `end`, between which it makes textures, go through `es_enter` and
`es_leave`, and so does the drawing. It leaves no program, vertex array,
buffer or texture bound (SDL's renderer draws from memory in vertex array 0).
The program is made with the window, and 16 pixels are drawn with it and read
back: with a wrong sample, or no program, the CPU's canvas draws the overlays
as before, and stderr says so. A picture that cannot be a texture
(`GL_MAX_TEXTURE_SIZE`, or no memory) sends them to the canvas for the rest of
the session.

- The place among the port's own: on the canvas the overlays go over the
  closed menu bar, the statistics, the fusion helper and the rank, and under
  the touch pad, the open menus and the questions. On ES and in the core
  profile the quads go over the whole canvas while none of the latter is on
  it (`quads_over`), else under it. Two differences are left: with a menu open,
  or with the full statistics while the bar shows, the statistics and the
  helpers show over an overlay that lies on them. The fixed pipeline's quads
  always go under the canvas, as they did, but after a picture that no texture
  holds, when the canvas draws the overlays there too.
- The canvas's colors are straight, its alpha beside them (`MenuCanvas.alpha`),
  and the window weighs them by it. Until 2027-01-01 `mods.c` mixed what is half
  clear with the clear canvas's black first, so it was weighed twice: a colored
  fill at half showed a quarter of its color on the CPU's way, half on desktop
  OpenGL. Now `blend_pixel` counts what is under by its own alpha, and the two
  ways differ by a level or two of rounding (`mods_overlay_test.c` holds the
  canvas against the same calls drawn onto the picture). What is under a fill
  or a picture is looked at 32 pixels at a time (`blend_span`): clear, opaque,
  or one alpha all over each have a plain loop of 16-bit products; only where it
  differs from pixel to pixel is there a division for each. Over half clear that
  takes 1.3 times as long as the old sums, over clear 0.7 times.
- `MEMORIES_OVERLAY_CPU=1` keeps the canvas, to compare.
  `MEMORIES_TEST_OVERLAY_GL=program`, `=sample` or `=picture` fails that step.
  `MEMORIES_TEST_ES_STATE=1` composes with no context current and says when
  something SDL's renderer relies on was left changed.
  `MEMORIES_TRACE=window` says which of the two draws; `frames` has, every
  120 frames, the CPU's time for the quads beside `compose`, and of the last
  frame the quads, the draws and how many times over they cover the window:
  that much is blended every frame, of an overlay that stands still too, which
  the canvas had blended once. One draw takes the quads that follow each other
  with one picture and one clip.
- Tests: `tools/pc/test_overlay_gl.py --gles` (the three ways in contexts of
  their own, without the game: the same picture, nothing left bound) and
  `tools/pc/test_mod_overlays.py --gles` (the game's window with a script mod,
  against desktop OpenGL and the canvas; menu open, an effect on, the context
  lost, each refusal). macOS itself was not run: its profile is the core one of
  the first test, on Mesa.

**On a desktop: `MEMORIES_GLES=1`** takes the same path in a desktop
window, to test it where frame dumps and the desktop renderer can be
compared on one machine. On Windows the ES context must be the driver's
own (`WGL_EXT_create_context_es2_profile`): where the driver has none, or
one older than 3.0, SDL would fall back to an EGL library found on the
search path (ANGLE's copy from any other program), so the window first
makes its desktop context, checks the profile as SDL does (the WGL
extension and `GL_ARB_ES3_compatibility` or later), and stays on desktop
GL if it is missing. Off Windows it is GLX's ES profile or the system's
EGL (Mesa).

Checked (2026-10-05), `MEMORIES_GLES=1` against desktop GL on the same
build, frame dumps of the scaled picture (`MEMORIES_DETERMINISTIC=1`,
`MEMORIES_DUMP_PICTURE=1`):

- Mesa 21.2.6's llvmpipe (32-bit Linux build, Xvfb; OpenGL ES 3.2 against
  3.1): the title and the first duel's frame (mods off) at 2x and 4x, and
  at 2x with HD text, the opponent's name, PGXP and 4x anti-aliasing on,
  that duel with and without the 3D Monsters mod: identical pixel for
  pixel. Dropping `noperspective` changed no pixel there. The window (the
  desktop presenter against the renderer's copy) is identical at the
  title, also after `MEMORIES_TEST_GL_RESET`.
- The NVIDIA driver (RTX 3080, its WGL ES 3.2 profile), 32-bit and x64:
  title, Options, name entry, a story scene, the first duel (hand, field,
  the 3D field, the 3D Monsters mod on), the map, Library, Free Duel, the
  credits, a fusion result and Spellbinding, in 4:3 and widescreen, and
  with HD text, the opponent's name, PGXP, anti-aliasing and xBR on:
  identical between this build on desktop GL, through the ES path and the
  base build, apart from a clock shown on one screen and anti-aliasing's
  one-unit noise that two runs of the base also show. With the present
  pass's effects on (desktop GL only) the base and this build agree. A widened picture was compared in the window
  (`MEMORIES_WINDOW_SHOT`, `MEMORIES_ASPECT=2`, half speed so that every
  frame is presented) as well: the title, the main menu, Options and the
  duel at 2x and 4x. Forced resets (`MEMORIES_TEST_GL_RESET`) leave the
  picture as without one; with `<frame>fail` the dumps equal those of the
  software picture (`MEMORIES_GL_PICTURE=0`).
- The Android emulator (api35x64, SwiftShader, OpenGL ES 3.0) runs the
  pass at 2x and 4x with HD text and carries on after the app goes to the
  background and back (the context was kept there); a phone (Adreno 660)
  plays at 4x with HD text.

### HD text

Video > HD text (`hd_text`, `MEMORIES_HD_TEXT=1`, off by default) sets the
text's letters in a font at the internal resolution instead of drawing the
retail 8x12 and 16x16 cells texel by texel (`src/pc/text/hd_text.c`). It is
a change to the OpenGL picture above, so it shows at internal 2x and up,
in widescreen too. The software picture (`MEMORIES_GL_PICTURE=0`) and 1x
are as before.

Drawn smaller than its picture is (a card shrunk by a mod, a panel scaled
down), a pixel spans several of the glyph picture's texels. The shader then
averages the texels the pixel covers, as many as it spans each way (up to
6), through the glyph's palette, and mixes the pixel over what is under it
as much as they cover it (`cover`, as the texture packs' partly clear
pixels are). Taking one texel instead, as it did, dropped the thin strokes
of a card's title and tore the letters. At its own size or larger a pixel
spans one texel and the result is as before.

A card's title is set again at the size it shows instead. A plate drawn
whole, upright and at its exact place (a card scaled flat, see `card_precise`)
at less than 95% of its picture's size is asked for with `HdText_TitleSized`
(the plate's width and height in pixels of the picture): `CardArt_TitleSized`
sets the name, Times at the plate's height, in one of the atlas's title
places, cached by card, name and size (an animation that shrinks a card draws
a new size a frame; a place holds the plate at the factor, so nothing larger
is drawn there). The vertices carry the texel (`Vertex.su`, `sv`: one plate
texel steps `step_u`, `step_v` atlas texels, which are fractional), so the
shader needs no change and a pixel of the picture is one atlas pixel. What
cannot be read at a size is not helped: at internal 2x a plate at 25% is
48 x 7 pixels, 2 pixels a letter.

The retail font is anti-aliased in its indices, which the text palettes run
from black up to the text's color. The dark outline is the lowest index
(1, and 2-3 in the large font). Above it, an index is how bright the texel
is, and the letters are shaded brightest at the top of the cell. An HD
letter is made the same way at N pixels per texel:

- the character is set in the font glyphs.c sets added letters in (a mod's
  `font`, else the system's sans-serif);
- the retail font is measured once from its letters and digits: its
  baseline, x-height, capital, ascender and descender lines, its stem and
  bar weights, its outline and each row's shading. A texel at 70% of its
  row's brightest counts as fully covered, because the large font is shaded
  across its strokes as well as down;
- a letter or digit is set to those lines, so every small letter is the
  same height, and so is every capital; anything else takes its cell's
  height. Across, it stands where its cell's letter does, as wide as it
  (at most a quarter wider than the font's proportions; a bare stem like
  an l keeps them);
- stems and bars are thickened or thinned to the retail weights. Where the
  font's I is a bare stem and the retail one has serifs, it gets serifs,
  so it is not taken for an l. With a PAL language (Game > Language), the
  i and l and the letters made of them (í, ì, î, ï) get the serifs their
  cells have (`serif.c`; notes/translation.md, "Widths"): the font's stem
  (its dotless i's, or the l's) stands where the cell's stem is, at the
  font's proportions, and gets a foot across its last rows and a serif
  left of its top, which stops a texel short of a mark over it. Those
  cells are in texture bank 15, which a texture pack does not reach, so a
  pack that replaces the font leaves the i and l the port's then;
- each pixel's coverage goes onto the run from the outline's index to the
  row's shading (half-way from its average stroke to its brightest, so the
  color is the cell's), and the outline's index goes in a band a texel
  wide round it.

The shader samples the HD indices in place of the cell's, and the glyph's
palette does the rest. So colors, fades, flashes, semi-transparency and
the order the game draws in are the game's, including turned and leaning
letters and the letters translations add (texture bank 15).

func_80035E20 marks its glyph primitives with bit 15 of the texture-page
word, which the hardware leaves unused (bits 11-14 are the bank). Only
marked primitives are drawn this way. The mark changes nothing else: the
smoke cases give the same hashes with `hd_text=1`.

Glyphs that are not letters, digits or ASCII punctuation (the card-type
icons, the arrows) keep their texels. So does any letter no font sets. The
pictures are made the first time a letter is drawn, and made again if its
cell changes; the atlas holds 896 (its last four rows of cells are the
titles').

Card titles go the same way. The plate on a card (the 96x14 4-bit strip
func_800289BC uploads under the art) is set anew from the card's name as it
reads now: the base cards', a mod's added cards' and a translation's alike
(`Cards_NameUtf8`). It is the port's own plate renderer (`src/pc/cards/art.c`,
the one that makes the plates of added cards: Times at 13 pixels, the
baseline under row 11, squeezed past 90 columns) at N times the size, and
its coverage goes onto the plate's inks, 1 the darkest to 7 the faintest.
The card view subtracts those inks from the frame, so through the plate's
palette the letters come out dark with smooth edges on every frame color.
func_800289BC notes where each plate went (`HdText_TitleUploaded`); a 4-bit
primitive sampling those words while they still hold the plate (the flat
strip, or a piece of the turning card) samples the picture instead. Twenty
titles are kept, the least recently drawn made over. So no pack needs to
carry names, and a card a mod adds reads like the rest.

### Plain primitives

Most of what the game draws is a texel of 4 or 8 bits through its palette
and nothing else: no texture window, pack image, HD text or xBR. The picture's program can do all of those, and to
have the code there costs each pixel: it takes all 64 registers, with which
a Mali runs half its threads, and a plain texel's path through it is 6.8
cycles besides its branches (`malioc`, Mali-G52). `gl_picture.c` draws the
plain triangles with programs that hold that path alone (`plain_programs`:
one for VRAM, one for a texture bank, with its fade): 3.0 cycles, 26
registers, all the threads. The 3D models the GPU draws have one more of the
kind (`model_plain`, `gl_models.inc`), tried on a sample triangle as the first
model is drawn: a driver that gets it wrong draws them with the picture's own,
and the log says so. With anti-aliasing a polygon takes its attributes half a pixel up and left
(above), so all of these are then made with `PLAIN_CORNER`, which does that; turning it on or off in play
makes them again. By derivatives, as the picture's program has it, that costs a Mali-G52 1.5 to 1.8 cycles more; by
`interpolateAtOffset` (`GL_OES_shader_multisample_interpolation`), used where OpenGL ES has it, a plain pixel
costs 0 to 0.3 more: 3.3 cycles for VRAM's, 3.7 for a model's with depths, 3.5 for a subtractive pass
(`malioc`). On Mesa the first gives the picture's program's bytes over the whole battle of card 37. The
second rounds a little otherwise, so 11 pixels of a million, at a texel's boundary, have the texel beside
it: by up to 231 levels, one by one, and not to be seen. Once in the 300 pictures of card 272's battle it was 60 in a
row, by 8 to 17 levels: smoke square to the screen, with a texel's boundary right on a row of pixels. `MEMORIES_GL_OFFSET=0` has the first everywhere. Opaque and semi-transparent (modes 0, 1 and 3)
are drawn together; subtractive ones have programs of their own (below);
untextured and 16-bit primitives, and all
that is named above, are drawn by the picture's program as before, in the
same order. There is no setting: the sums are the same ones, in the same
order, and the picture is the same but for rare roundings of 1 or 2 levels,
where a color interpolated across a polygon falls on a whole number (13
pixels in the 7,107 pictures of the 3D Monsters replay on Mesa; none of
30.6 million on a Samsung A22). On that phone (Mali-G52) at 4x, without a
texture pack, a duel with ten 3D monsters takes 13.1 ms a frame and kept 60
frames a second in each of nine starts. With the picture's program five of
eight starts gave 58 to 59 (14 to 16 ms) and three 37 to 40 (25 to 27 ms), for
a reason not known: two of these with a warmer battery, one not.
`MEMORIES_GL_PLAIN=0` draws everything with the picture's program, to
compare; `MEMORIES_TRACE=frames` says how many triangles were plain.

With Precise geometry on, a triangle with its depths ([below](#precise-geometry-pgxp))
is as plain as another but for a division: its texels come over w and are
divided by 1 / w at each pixel, as the picture's program does. For these there
are the same programs once more, with `PLAIN_DEPTH`, made with the first picture
that has the setting on: 3.2 and 3.5 cycles (VRAM, bank) for 3.0 and 3.2, 3.8 for 3.5 of a model's,
all the threads. w itself stays 1, so that a color is still interpolated across
the screen, on ES too. A triangle without depths has a 1 there, which changes
nothing, so where plain triangles with depths and without follow each other
in a run all are drawn by the program with them (`kinds_join`): the draw calls
are those of the setting Off. Cut between the two, a duel's 9.0 a frame would
be 10.5, and its longest list's 311 would be 468. A big card's own pieces have
depths with the setting Off too, and stay the picture's program's then: Off
draws what it did, as it did. If a program does not build, what it would have
drawn is the picture's program's again. On Mesa, over a 3D battle, 17 of 282
million pixels differ from the picture's program's, by 1 or 2 levels.

Subtractive primitives (mode 2) are few triangles but large ones, and most of the
pixels of a 3D battle's heaviest seconds. In 56 battles, with every pixel weighed by
`malioc`'s longest path (the picture's program 8.4 cycles a texel with its tests counted, the
plain ones 3.0 to 3.5), the worst two seconds of an attack or of the loser's death
spent this much of their pixels' cost on them:

| worst two seconds, at 2x | overdraw | in framebuffer fetch's runs | subtractive, in two passes | texture window (the arena) | untextured | plain already |
|---|---|---|---|---|---|---|
| card 37's attack | 6.4 | 0 | 74% | 8% | 2% | 17% |
| card 272's attack | 7.3 | 69% | 18% | 7% | 2% | 4% |
| the loser's death (Blue-Eyes; much alike for others) | 5.3 | 80% | 0 | 10% | 3% | 8% |
| most other attacks | 3 to 10 | 0 | 0 | 12 to 30% | 2 to 5% | 70 to 90% |

At 4x it is four times the pixels and the same shares. So there are two more programs of
the kind, for texels of VRAM (`plain_subtractive`), without depths or with them, as the
setting is when the first picture is drawn:

- `PLAIN_PASS`, for a subtractive run drawn in two passes: 3.0 cycles a pass, 3.3 with depths.
- The plain program with `FRAMEBUFFER_FETCH`, for the runs [framebuffer fetch](#opengl-es-3-android) joins.
  Such a run has hundreds of subtractive triangles between plain and untextured ones,
  so this program draws all three, and draws a run whole or not at all (`plain_whole`): there
  is no draw call more. In the battles counted every such run could be drawn whole. 3.2
  cycles for a plain texel, about 4 for a subtractive one, 1 untextured.

They are programs apart because the same code in the others would cost every
plain pixel 0.2 to 0.5 cycles. By these figures the pixels of card 37's attack
cost 45% less, the death's 39%. That is an estimate. Timed on the A22
(28 December 2026, no mods or pack, Precise geometry at "Textures and positions", two runs a side, whole battles
of a card against itself, VBlanks missed, master against this): at 2x card 272's 186 and 185 became 0 and 0,
card 37's 0 and 16 became 0 and 0, both at a steady 30 frames a second (the slowest two seconds were 17); at 4x card 37's 287 and 412
became 76 and 80, card 272's 263 and 189 became 189 and 211, its slowest two seconds 11 frames a second and then
17 to 21. So 4x is still held back by the GPU there. The arena's
texture window and untextured primitives stay with the picture's program: 4 to 6% and 1 to 3% to win in those seconds.
On Mesa 15 of 475 million pixels differ over the battle of card 37 in two
passes, and 14 of 466 million over 272's with framebuffer fetch, by 1 or 2 levels.

With `--set msaa=4` the test has the programs by derivatives and allows no more than without; with `--offset`, too, those of a phone,
and 40 pixels of a million over a scene, or a row of them in one picture.
`tools/pc/test_gpu_models.py` plays its scenes with `MEMORIES_GL_PLAIN=0` too
and allows the plain programs that much; `--set pgxp=1` tries those with depths.
The 2 levels are what Mesa gives, which rounds the two programs' divisions alike.
A driver that does not would pick the next texel in a few pixels (3 to 10 a scene,
by up to 43 levels, when one program was made to multiply by the reciprocal): the
test fails there, and nobody sees it. Its scenes do not reach a scale changed
in play, a lost context, or a texture window, 16-bit texels, a burning card or a
big card's own pieces with depths.
With that setting its `attack-14` is not the same with the models drawn by the GPU
as with polygons, and was not before there were such programs: in 39 of 125
frames, up to 150 pixels of the model. The test says so and lets that much pass
(`KNOWN`), no more.
Its last scenes are the battles of cards 37 and 272, the plain programs against the
picture's own. With `--gles` they try framebuffer fetch by `GL_EXT_shader_framebuffer_fetch`,
which Mesa has and not ARM's: `MEMORIES_GL_FETCH=ext` takes it, for the test only.
They may differ in 40 pixels of a million by those 2 levels, not 10: the effects lie in
seven layers and more, and each can round (6 pixels of a frame, with master's plain programs too).
A texture window, a bank or 16-bit texels in a subtractive run or one of framebuffer fetch's is in none of the scenes.
A duel with HD text comes after them: its letters are drawn by the picture's program right after subtractive
primitives, about the only place where a wrong program left in use would show.

### Fast HD pack drawing

Video > Fast HD pack drawing (`hd_fast`, `MEMORIES_HD_FAST`: 0 Off, 1 On,
2 Automatic, the default) draws a texture pack's images with a shorter
program at internal 2x and up (`gl_picture.c`, `lean_program`).
Automatic turns it on once the game falls behind on the GPU's account
while a pack is drawn: two windows of 120 frames running in which the
game's work and the present take more than 17.5 ms a frame together, the
present the longer, a pack drawn in half the frames, and no frame held
past 40 ms (a screen reading its pack's images). It stays on while the
setting and the internal resolution stay. A machine that holds 60 never
sees it: the Samsung A22 turns it on at 4x with the HD pack, not at 2x.

With a pack, nearly all a screen draws can be pack images (the duel field: 2.6 of 2.7 Mpx a frame at
4x), and the picture's program spends about ten cycles a pixel on each,
finding the texel's entry and place in the pack's maps; on a Samsung A22
(Mali-G52) a duel ran at 47 fps at 4x with the Forbidden Memories HD pack,
60 without it.

A primitive that samples one entry's image within the words the entry
covers, without perspective, semi-transparency or HD text, has its image
pixel on a straight line of its texel coordinate, so the shorter program
reads the image once from the interpolated texel, with the same clamp and
the same sums (about 1.9 cycles a pixel); the half-pixel moves the
picture's program makes at each pixel are made once per triangle instead.
Anything else draws as before, in the same order. With it on the A22
holds 60 fps at 4x. It is nearly the same picture, not the same: the
texel coordinate moved once rounds a little differently from one moved at
each pixel, so now and then a pixel on a texel's edge takes its
neighbour (15 of the 1,228,800 pixels of the duel field at 4x on the A22,
2 of 1,262,080 on Windows). Off, the picture is exactly as before.

### HD numbers and labels

HD numbers and labels come with HD text (the same item; they had one of
their own, `hd_hud`, until v0.1.2). They do for the duel's numbers and
labels what HD text does for the text. They are sprites from sheets of their own, not the font's cells, so
HD text never reached them. It works in the OpenGL picture at 2x and up; 1x
and the software picture never change.

- **Digits.** Covered: the life points, the deck counts, the hand's and
  field's ATK and DEF (8x8, 8-bit, beside the duel's terrain at (896, 256)),
  the field cards' 12x16 numbers and a second set of small ones, and the
  menus' 8x8 digits (the deck builder's list and the card bar, at (704, 0)).
  - Each sheet is measured from its own ten digits: the outline (the index
    next to nothing), the fill (the commonest inside), the ramp of indices
    between them, their feet, heads and stroke weight.
  - A digit is then set in the text's font like an HD glyph and colored
    through the ramp, so the game's palettes still decide the colors (the
    inactive side's dimming too).
  - A color off the way from outline to fill, like the purple the duel's
    digits have in a few corners, is left out.
- **Labels.**
  - The life-point panel's LP, COM and YOU are set anew in the font, over
    the panel's own texels made larger, in the box's colors. Only where
    the retail panel is (a hash of its words); a mod's own panel is left as
    it is.
  - The card kinds (Magic, Equip, Trap, Ritual), in the hand and on the
    card bar, are set in the plates' serif face (Times) with their outline.
  - The FIELD box's word (with its shadow) and the terrains' names. A name
    the game draws in two sprites (MEAD + OW) is set whole and cut where
    the sprites meet.
  - The card view's ATK and DFD and its digits are set in the plates' serif
    face, in the plates' subtracted inks.
  - The labels' rectangles are those #47's HD pack recipe lists.
- **Texture packs come first.** A sprite a pack paints is drawn from the
  pack, so an HD pack's art for these is never overridden: with a pack that
  covers them the picture is the same, pixel for pixel, with this on or off.

The pictures share HD text's atlas (four rows of cells above the titles).

### Opponent's name for COM

View > Opponent's name for COM (`opponent_name`, `MEMORIES_OPPONENT_NAME=1`,
off by default) shows the opponent's name in the life-point panel's COM
box, in the OpenGL picture at 2x and up and at the console's resolution. A
pack can't do this, because the panel is one texture for every opponent.
At 1x the software GPU draws the same box right after the panel sprite
(`name_over_panel` in `soft_gpu.c`, through the `SoftGpu_PanelName` hook
that `libgpu.c` sets while the option is on): its palette indices, made
at 1x (`HdText_NamePixels`), through the panel's CLUT, so the inactive
side's dimming applies and whatever the game draws over the panel stays
over it. With the option off nothing is drawn.

Video > HD text is dimmed when it could not show: "needs OpenGL 3" when
the picture pass is off (no OpenGL 3, the SDL renderer fallback,
`MEMORIES_GL_PICTURE=0`, the X11 backend; on Android "needs OpenGL ES 3",
a phone without it) and "needs Internal 2x" at
console resolution (`Menu_SetHdPicture`, `menu.c`). The opponent's name
works at 1x with or without OpenGL, so its View item is dimmed only at 2x
and up without the picture pass ("needs OpenGL 3 or 1x").

- The name comes from the opponent id (`gDuel_bOpponentID`, 1-39) through
  `Tables_DuelistShortName`. A name of up to 11 letters is shown whole.
  Longer ones show the part that tells the duelist apart, a High Mage or a
  Guardian with the title shortened: Weevil, Mai, Keith, Soldier,
  H.M. Secmeton, H.M. Anubisius, Mountain, H.M. Atenza, H.M. Martis,
  H.M. Kepura, Labyrinth, G. Sebek, G. Neku, Master K. A translation can
  give its own (strings `FE41`-`FE67`, or its names for the duelists:
  `Text_OpponentName`, notes/translation.md).
- The box is COM's, made from the panel's own texels: its left end, then its
  rows' border and background, as long as the name needs, growing leftwards
  from where it meets the panel. The name is set in the text's font in COM's
  colors, through the panel's palette, so the inactive side's dimming still
  applies.
- It is drawn over the panel whatever drew the panel: the retail panel, HD
  numbers and labels, or a texture pack's image.
- A 2P duel (no opponent id) and a panel other than the retail one keep COM.
- YOU's box shows the name the player gave at name entry (the save's,
  `SaveSlots_StateName`), made the same way; You when the save has none.
- The result screens name the sides too (the player over YOU's column,
  the opponent over COM's). They call the dialogue bank's YOU and COM
  labels by their place, which `Text_Retarget` points at the names. Their
  small font has no full stop and odd digits, so there the name is the
  panel's when it is letters only and at most 9 of them, else its longest
  word of letters (G. Sebek: Sebek, Teana 2nd: Teana, Simon Muran: Simon).
  A copy of the result strings steps less before COM, so the name ends
  where COM did. The player's name is YOU's box's when it is letters,
  digits, spaces and `:` alone, else You (the font has no `. ! ? $ & * %
  @` and draws `- / +` in the blue of its own dots); the copy steps less
  before each YOU (more for a name shorter than three), so it ends where
  YOU did, over its numbers. `WINNER ···` names the winner
  (`gDuel_bWinnerSide`): the player's name, or the opponent's when the
  computer won, ending where the game's YOU or COM would; a name that
  cannot stay You, or the game's own COM. 2P duels keep 1P and 2P.
  A translation with result strings of its own (`40`-`45`: the pt-BR mod
  has them, the shipped languages do not) gets the same, by the same
  rules, in `unit_results_copy` and `unit_results_target`: its calls are
  indices of the unit's targets (`listing.h`), so a call is for a side when
  it lands on the translation's string `3E`, `3F` or `3D`, the label
  `L050E`, `L051C` or `L0504` somewhere, or the game's own place. The
  columns move by the width of its word, not by three (VOCÊ is four: the
  letters of the string a 1P duel takes, following `{f8 17}` and `{f8 18}`),
  in a copy of the span of its data from the first of `40`-`45` to the next
  string (`TextUnit.results_from`/`results_to`, up to 16 KB; the unit's
  `controls` and `target_calls` find the `{f8 02 NN}` before a call without
  taking the second byte of an added letter, F1 F8, for a step). A name that
  cannot be shown (a letter the small font has no plain one of, no room
  before COM, a player with no name of their own, a step that cannot move)
  leaves the translation's own word, not You or COM. The steps before a
  side's calls move together or not at all. With the setting off these
  functions are still called but answer as before (the same string, the same
  jump), so the screen is the translation's, pixel for pixel. A span past
  16 KB is said once in the log and the Mods window, and shows no names. No
  shipped language redefines `40`-`45` (only the pt-BR mod does), so the
  shipped languages are unchanged by construction.

Not covered yet: the sword and shield icons (pictures, not lettering).

### View > Free Duel progress

View > Free Duel progress (`free_duel_progress`, `MEMORIES_FREE_DUEL_PROGRESS=1`,
off by default) shows `owned/obtainable` right of the FREE DUEL title for
the opponent under the grid cursor: `12/157` for Duel Master K, in the
game's own 8x12 text font, white, and yellow (the game's own yellow text
ramp) once every card is owned. The host draws it over the picture as it
draws the fusion helper (`src/pc/cards/free_duel_progress_view.c`, from
`Hud_Draw`), laid on the game picture in its own pixels, so it keeps its
place in widescreen and at any internal resolution and is as sharp as the
game's text. With the option off nothing is drawn and the disc is not read;
a window capture of the grid with the cursor on an opponent is identical to
master's.

- **The font** comes off the player's disc the first time the count is
  drawn (`src/pc/cards/font_art.c`), never from the console's VRAM, and
  nothing of the game is kept in the repository. It is the boot package,
  WA sector `0x1690` (`Main_RunBootSequence`, `Main_LoadBootPackageStage`):
  not a TIM but raw VRAM words, one sector a 64 x 16 block placed down a
  column from 0x280, 0 (`File_StepActiveTransfer`), so the font's page is
  its first 16 sectors; the text color ramps are the first 0x100 bytes of
  its sector 50, a 16 x 8 `LoadImage` at 0x280, 0xE8, one row a color in
  the order of `gText_abColorSlots`' values (0 white, 1 yellow, 2 blue, 3
  green, 4 grey, 5 orange, 6 red). The glyphs are 4-bit 8 x 12 cells where
  `func_80035E20` finds them (`retail_cell` in `glyphs.c`): '0' at 120, 0,
  '1'-'9' from 0, 12, '/' at 112, 0. `src/pc/cards/disc_art.c` unpacks the
  package into a private VRAM the way the loader does, cuts the glyphs and
  draws them (each window pixel takes the texel under it). If the disc
  cannot give them nothing is drawn and the log says so once.
- **The shared module** `disc_art.c`/`disc_art.h` is added, byte for byte
  the same, by View > Duel rank too (for the result screen's pictures), so
  each change stands alone and whichever lands second merges it unchanged.
  A change to one copy belongs in the other.

- **Obtainable** is every card with a weight in any of the opponent's three
  drop pools (S/A-POW, B/C/D, S/A-TEC). The disc's rows are read once, as
  the yamyi-mods Library panel reads them (WA_MRG `0xE9B000 + 0x1800 * (id -
  1)`, three sectors an opponent, rows 1-3 of four 1460-byte rows), and each
  goes through `Tables_PoolFor`, the call the drop roll makes: a mod's
  `"drops"` counts, Drop missing cards included (Simon Muran 58 -> 61). The
  deck pool is not counted. Checked against the rows read with Python:
  Simon Muran 58, Teana 28, Seto 102, Duel Master K 157. The rows and the
  mods' tables are fixed for a session (data mods and `Tables_Build` are
  applied at startup), so each opponent's cards are worked out once, the
  first time the cursor rests on it.
- **Owned** is how many of those the deck and trunk hold now
  (`Cards_ChestSlot` and `gDuel_awPlayerDeck`, as `owned()` in `drops.c`
  counts). The game keeps no record of who gave a card, so this is the
  collection, not where it came from.
- The cell is the pending one the pad moves (`gFreeDuel_bTargetColumn/Row`),
  so the count changes as soon as the cursor starts to glide. Its index is
  the opponent's id (`func_80024DC8`); Build Deck (cell 0) and empty cells
  show nothing. It also shows nothing while the screen's text box is up or
  it is leaving (`gFreeDuel_bScreenFlags` 0x20/0x40), during a fade, and
  while `Main_InitFreeDuelMenu` is still loading the module: until
  `FreeDuel_Init` runs, the module's state is the last screen's.

`pc_free_duel_progress` (`tests/pc/free_duel_progress_test.c`) counts over a
made-up WA_MRG with the real `tables.c`: the union of the three pools, a
zero weight and the deck pool left out, deck and trunk counted once per
card, a mod's added and removed cards (a mod card among them), an edit of
`all`, and a disc without the file. `pc_font_art` (`tests/pc/font_art_test.c`)
reads the real `game/DATA/WA_MRG.MRG` (skipped without it), checks the
glyphs against the hand decode above in all seven colors and draws counts
through `FontArt_Draw`; `MEMORIES_FONT_ART_SHEET=<file.ppm>` saves them.
Not done: a frame on the portraits of opponents whose cards are all owned.

### Duel rank

View > Duel rank (`rank_meter` in `settings.txt`, `MEMORIES_RANK_METER`,
0 by default) shows, during a duel against the computer, the rank the duel
would end with: **Rank** (1) the letter and axis, S-POW to S-TEC, and
**Rank and score** (2) also the score, 0-99 as the rank uses it (below 50
is TEC). It is drawn with the result screen's own pictures, right of the
FIELD box and as tall as it: the stone plate with the rank letter on it (D
blue, C green, B yellow, A red, S magenta, the colors the result screen
gives them) and the POW or TEC badge behind the letter's top left; the
score follows in the cards' ATK/DEF digits. Off, nothing is drawn, nothing
is computed and the disc is not read: `update()` returns before reading
anything.

- **The sum** is `Rank_Score` (`src/pc/cards/rank.c`): 50, the ending's
  adjustment, and `Duel_CalcRankScoreChange` of the ten counters in the
  player's side record (`D_800E9FF0[0]`), in the order and with the reads of
  `Duel_CalcRankScore`. That matching function is left as it is (it also
  fills the result display and the statistics pages); `Rank_Score` writes
  nothing. Before calling the game's lookup it checks that the walk ends
  inside the ten rows of `gDuel_awRankScoreChange`, so a table that is not
  loaded cannot hang it (the plate is then hidden). The table comes with the
  opponent's block and stays unchanged for the whole duel (checked each
  frame over three duels).
- **The letter** is `Rank_Grade`, `DuelScene_UpdateResultRewards`'s rule:
  below 50 is TEC and mirrored as 99 - score (from 0), 100 and up count as
  99, and (score - 50) / 10 is the tier.
- **The ending** is only known at the end: until then the record's
  adjustment is 0 and the plate counts the +2 of an LP win. A deck-out win
  (-40) or Exodia (+40) moves the final rank from what was shown.
- **When:** the player on side 0 against a CPU opponent (`D_8009B360 < 0`,
  `gDuel_bOpponentID >= 0`), scene phases 2 to 11 except 6 (the used card
  shown across the screen), and not while the card viewer, a card effect
  or the quit dialog is up. It follows the FIELD box sprite (`D_8009B214`)
  and is hidden while the box is not all on screen: the box slides off for
  battles and some camera views, and for the outro.
- **The pictures** come off the player's disc the first time the rank is
  drawn (`src/pc/cards/rank_art.c`), never from the console's VRAM, so they
  are there before any result screen has been seen, and nothing of the
  game is kept in the repository. They are not TIM files: the packages are
  raw VRAM words, one sector a 64 x 16 block placed down a column and on to
  the next 64 words every 256 rows (`File_StepActiveTransfer`), with the
  palettes as separate `LoadImage` rectangles. `src/pc/cards/disc_art.c`
  unpacks them into a private VRAM the way the loaders do and cuts sprites
  from it:
  - the result screen's package, WA sector `0x1DAB`
    (`FILE_WA_DUEL_RESULTS_START_SECTOR`; `func_80020BE4`): 32 sectors of
    image to VRAM 0, 256, the palette sector (+32) to 0, 248 (256 x 4), and
    the display resource (+33, `D_801AF000`). The pieces are what that
    resource's sprite sheets say for the two objects `func_800218F0` makes,
    indices 0, 5, `is_tec_rank` and 0, 6, `rank_tier`, walked as
    `DisplayObject_UpdateCommandStream` and drawn as
    `DisplayObject_RenderSpriteSheet` does (the objects set flag 0x20, so
    the sheet's own palette step is added). That gives, on page 0, 256 in
    4-bit color: the badge 24 x 24 at 184, 312 (POW, palette 112, 248) or
    184, 288 (TEC, 96, 248), the plate 56 x 48 at 128, 288 (16, 248), and
    the letter 40 x 40 at 0/40/80, 128/168 with a palette for each (S 144
    ... D 208). `pc_rank_art` checks each against this hand decode.
  - the card digits from a terrain package, WA sector `0x16C6`
    (`Duel_LoadPackageStage`, all seven are the same here): 64 sectors of
    image to 0x300, 0x100 and four of palette to 0x100, 0xF0 (256 x 16);
    `Duel_DrawCardFrame` draws them from page 0x1E, v 0x58, 8 x 8 in
    8-bit color, palette 0x100, 0xF1.
  If the disc cannot give them the rank is not drawn and the log says so
  once; there is no fallback to other lettering.
- **Drawing** is the host overlay, like the fusion helper's (`hud.c`,
  `Hud_Signature`), laid on the game picture in its own pixels: the plate at
  half size (28 x 24, the box's height), the letter at 24 x 24, the badge at
  12 x 12, the digits 8 x 8. Each window pixel takes the texel under it when
  a piece is enlarged, so it is as sharp as the game's own 2D at any window
  size, internal resolution or in widescreen, and the average of the texels
  it covers when shrunk (a 1x window). Nothing goes through the GPU or the
  present pass. With Video > xBR texture filtering on, the game's own 2D is
  smoothed and these pieces are not.
- **The shared module** `disc_art.c`/`disc_art.h` is added, byte for byte
  the same, by View > Free Duel progress too (for the game's text font), so
  each change stands alone and whichever lands second merges it unchanged.
  A change to one copy belongs in the other.
- **Check:** when the result screen opens, with the option on, the log gets
  `memories-pc: duel rank: ours N, the game's N (winner side 0, same rank)`:
  the same sum with the adjustment the duel ended with, against
  `side_scores[0]` and the game's own rank. `pc_rank`
  (`tests/pc/rank_test.c`) links the unchanged `duel_result_runtime.c` and
  compares both sides over 20,000 random records and tables, including the
  retail rows. `pc_rank_art` (`tests/pc/rank_art_test.c`) reads the real
  `game/DATA/WA_MRG.MRG` (skipped without it) and draws the ten ranks
  through `RankArt_Draw`; `MEMORIES_RANK_ART_SHEET=<file.ppm>` saves them.

### Library: show every card

View > Library: show every card (`library_all_cards`,
`MEMORIES_LIBRARY_ALL_CARDS=1`, off by default) makes the Library show every
card the player has never seen. Each one has its art, name, stats, Guardian
Stars and text. Nothing is given and nothing is saved, and it lasts only
while the Library is open.

The Library works out what it shows once, as it opens (`func_8002BFCC`).
It first marks every trunk and deck card as seen (`Library_MarkOwnedCards`,
unchanged). It then fills one byte per card in its screen state at
`D_800EA1E8`: 0x80 for a seen card, plus 1 when the player owns none. On
the port the seen test was already `Cards_Seen` inside a `MEMORIES_PC`
block. One `else if` under that block, still in PC-only code, gives a card
that fails the test the same byte a seen card nobody owns gets
(`Cards_LibraryPlaceholder`, `src/pc/cards/cards.c`). The grid, the name
line and the card view read only that byte, so they show the card as seen.
The seen flags (`0x120 + id`, `Cards_MarkSeen`), the trunk and the rest of
the save are never written. The heading's "seen/total" still counts only the
cards really seen. With the option off, the added branch never runs and the
Library is the retail one. Matched code is untouched: the retail
`Campaign_TestStoryFlag` arm is as it was.

Checked in a window (`MEMORIES_DETERMINISTIC=1`, `MEMORIES_SDL_SCRIPT`
clicking View at x 242, y 13 and the item at x 310, y 70). The route was a
New Game (the duel-hand-camera case's input up to the name),
`MEMORIES_MODE_AT=1940:4,3000:0` to open the Library in place of the story
and, once it closes, the debug menu. There, TITLE with the value 10 opens the
loaded menu on SAVE, and the game is saved to slot 1.

- Option off, the Library showed 35/722 (the starter deck). Option on,
  every cell was filled, the heading still read 35/722, and card 001's view
  (Blue-eyes White Dragon, never seen) showed art, stats, stars and text.
- The two saves, one from each run, are identical over `[0, 0xF00)`: the
  header, both state copies, the deck, the trunk and the seen flags. They
  differ only in the 4 bytes of the slot token at 0xF08, which is drawn
  afresh on every save (`save_slots.h`).
- In the second run the option was then switched off and the Library
  opened again from the loaded menu. It showed the same 35 cards as the
  first run.

The option is read when the Library opens: switching it while the Library
is open takes effect the next time it opens.
### Library: variants in one entry

View > Library: variants in one entry (`library_fold_variants`,
`MEMORIES_LIBRARY_FOLD_VARIANTS=0`, on by default) gives a retail card and its
[variants](more-cards.md#variants-alternate-versions-of-a-card) one cell of the
Library's grid. Without a mod that has variants nothing differs: the setting
is read, no cell is folded, and every number the Library uses is the one it
had.

`Cards_LibraryBegin` (`src/pc/cards/cards.c`) works out the cells as the
Library opens: every card but the variants, in card order. A cell is then a
card by `Cards_LibraryEntry(cell)`, and the grid's rows follow
`Cards_LibraryEntryCount()` in place of the card count
(`src/game/library.c`). The grid's cursor (`Library_GetGridCursorCardId`),
its drawing (`Library_DrawCardGrid`), the panels past the disc's and the
heading's total ask the same two functions, each in a `MEMORIES_PC` block; the
retail branches are as they were. With the variants folded and no other card
added, the grid is the retail one.

What a save keeps stays by card (owned, seen); the entry is a view of it. In
`func_8002BFCC` an entry is seen once its card or any variant is, owned once
any is, and counted once in the heading's "seen". In its card view
(`func_8002ACA4`), L3 and R3 (the stick clicks: L1/R1 and L2/R2 scroll the lists) step through the entry: the card, then each
variant seen (every one while View > Library: show every card is on). The new
card's picture, frame, stars and text are made again as the view makes them
and set where the opening's slide leaves a card (state 1's end), and the
view's own fade (state 3) shows them; a small line under the card says which
(`Cards_LibraryVariantNote`, "L3 < 2/3 Rainbow foil > R3", a string of its own,
`LIBRARY_VARIANT_TEXT_ID`). The entry's own card stays the one the cell, the
record and the closing slide use. The 3D model view is not stepped.

### Build Deck: variants in one row

View > Build Deck: variants in one row (`build_deck_fold_variants`,
`MEMORIES_BUILD_DECK_FOLD_VARIANTS`, on by default) gives the chest one row for
a card and its variants (notes/more-cards.md, Variants), as the Library has one
entry. It changes nothing while no mod adds a variant, and the save is by
card as ever: the chest's counts and the deck's cards.
`src/pc/cards/build_deck_fold.c` keeps, per Build Deck workspace, which card of
an entry the row shows (the card itself at first); everything else is in
`MEMORIES_PC` blocks of the Build Deck's own code:

- the chest's rows are built in `func_800323F8`: a variant's row has no flag
  (not shown), the card's row has the entry's (`on` for any copy in the chest,
  `held` for a copy only in the deck, none otherwise) and takes the latest
  drop's rank of the entry, so the sorts see one card;
- `BuildDeck_GetActiveCardID` (the viewer, the add) and the row's name box
  (`CardList_CreateSlotTextBox`: the name, the type icon, the Guardian Stars)
  answer for the card on show; `func_80031874` draws its number, its ATK and
  DEF, its own count and, dim above it, the whole entry's copies in the chest
  when they are more; the deck's count is the entry's, red at the limit, which
  the entry shares (`Cards_FamilyCopies`);
- L3 and R3 step through the cards of the entry the player has (L1/R1 and
  L2/R2 are the list's pages); the deck pane stays one row a card, and a card
  returned from the deck is the one the chest's row shows; they step the
  card viewer (Triangle) too (`card_browse.c`), keeping the row in step;
- a row of a variant with a `variant_label` names it with the label in front,
  "Manga: Dark Magician": `Cards_RowNames` is set while
  `CardList_CreateSlotTextBox` makes the row's text box and the name command
  asks `Cards_RowNameText`, so the card viewer and the rest of the game keep
  the plain name. The deck's and the trade's rows do the same. A row shows
  sixteen letters (the row's text stops there), so the active pane's cursor
  row scrolls a longer name, as an electronic sign does (any card, not only
  variants): `Cards_RowScroll` is called each frame from the pane's input,
  waits (`ROW_PAUSE_START`), moves a letter every `ROW_STEP` frames, waits at
  the end and starts again, and each step makes the page's text boxes again
  with the name's window from that letter. Its place in the scroll (the card,
  the letter, the frames waited) is in a save state (chunk `row-scroll`,
  `Cards_RowScrollState`): a state saved while a name scrolled loads with the
  same letter, where before it started over, and an older state without the
  chunk loads with the scroll reset. The folded chest's row shows a picked
  variant of an entry (build_deck_fold.c), which only L3/R3 change and the game
  does not know: its picks are kept too (chunk `deck-fold`, with each
  workspace's guest address and the next slot, since a slot follows the order
  the game asks in), so a load shows the card that was on screen; without the
  chunk a row shows the entry's head;
- `BuildDeck_ReturnCardToChest` and `BuildDeck_TakeCardFromChest` set the
  entry's row again after every move.
### Card finishes (foil)

A card's `finish` (`glossy` or `royal`, notes/more-cards.md; `Cards_Finish`) puts
a shimmer over the card in its big view. `src/pc/cards/card_foil.c` makes it as
a list of gouraud quads (`CardFoil_Quads`: pure, the same quads for the same
ticks, tested in `tests/pc/card_foil_test.c`), and `CardPreview_DrawDetailPanel` (the card's
drawing, in its `MEMORIES_PC` blocks) submits them as `POLY_G4` packets of the
projected case 4 with the additive semi-transparency rate (the packet attribute
`0x50000000`, `0x04000000` more when the card turns in 3D). Nothing is drawn
from a texture. They are submitted first among the card's pieces: the packet
submitted last is drawn first, so the foil ends up over them all. The clock is
`Platform_VBlankCount`, the card's colour word's red scales it (a card that
fades out takes its foil with it), and the card's box and picture's window are
the frame layout's and art's when a full-bleed style gives them, else retail's
(140x192, and 102x96 at 19,50).

- glossy: a 6x6 rainbow grid over the picture, and every 270 VBlanks two glints
  (arms going right-then-down and down-then-right) run from the top-left corner
  round the card's edge to the bottom-right, with another pair round the
  picture's edge: a narrow bright band over a soft wide one, with a fading tail;
- royal: a 6x8 grid of colours turning round the card's middle, and, for 170 of
  every 260 VBlanks, the shards (a jittered 5x7 grid cut in triangles) that a
  band running to the bottom-right lights in rainbow colours.

The game's 32-bit build has no stack probe (the `_alloca` stub is an
`outside_resident_image` one), so a game function's frame must stay under a page:
the quads are a static buffer.

### Card passwords (View)

View > Card passwords (`card_passwords`, `MEMORIES_CARD_PASSWORDS=1`, off by
default) shows the card's eight-digit password in the card view: the viewer
the duel, Build Deck (deck and trunk) and Trade share, and the Library's
card page. The digits go on the second Guardian Star's row, flush right; a
magic, trap, ritual or equip card has the same row at the bottom of its
empty middle panel. Leading zeros stay (Right Leg of the Forbidden One is
08124921). The 24 cards the Password screen cannot give (`N/A` in
`notes/card-catalog.csv`) show nothing; the ones that cost 999999
starchips show theirs.

- **The table** is the Password screen's (`src/overlays/password/shop.h`):
  `Password_LoadPackageStage` reads the package from sector
  `FILE_WA_PASSWORD_START_SECTOR` of `WA_MRG.MRG`, 64 + 4 sectors of
  pictures and then 3 to `0x801A8000`, one record per card id from 0: the
  price and the password, eight BCD digits, as little-endian words (Blue-eyes
  is `3F 42 0F 00 39 11 63 89`: 999999 and 89631139; no password is
  `0xFFFFFFFE`). `Cards_Password(id)` (the shared policy in `src/game/card_password.c`,
  backed by `src/pc/cards/password_data.c`) reads
  those 3 sectors from the disc once, the first time it is asked, checks
  every value is BCD or `0xFFFFFFFE`, and logs card 1's and how many have
  none (89631139 and 24 on the retail disc). A mod card can have one with
  `"password"` ([More cards](more-cards.md)), and a mod's `passwords`
  ([gameplay tables](gameplay-tables.md#passwords-and-prices-on-the-password-screen))
  changes any card's, for both the viewer and Password shop. Added cards
  can be purchased at a default price of 999999 starchips or the price set
  in `passwords`; they allow repeat purchases. Code mods can hook the shared
  `Cards_Password` and `Cards_PasswordPrice` policies so the display and shop
  stay consistent.
- **The drawing** is the game's text. The viewer's text box is laid out by
  string 3 (a monster) or 4 (the rest), whose `{f8 00 40}` inserts the
  card's text 80 pixels down in both. Once the face is up, the box is made
  again in place, on its channel, with its position and settings, from a
  copy of that layout (a translation's, through `Text_LookupString`) with
  the digits before `{f8 00 40}`: up 24 to the star row, to x 96, the
  digits, down 24. `Text_Resolve` gives that copy for string 0xFFFE
  (`CardPassword_Text`). HD text and a mod's fonts draw it like the rest,
  and the card's own text is where it was: dumps with the option on and off
  differ only in the digits' rectangle.
- **When:** at the end of the game's two functions. Under `MEMORIES_PC`
  `DuelEffect_UpdateCardViewerState` and `Main_RunLibraryMenu` run the matched
  code and then `CardPassword_AfterViewer` and `CardPassword_AfterLibrary`,
  which look at its state. Not through the handler tables: a translated build
  (Android arm64, macOS) keeps a table that is pinned to a retail address as the
  retail image has it, so a port function written there never ran on those.
  Until this was found neither the passwords nor the longer texts were seen on
  a phone. `tools/project/check_g32.py` now refuses such a table. The viewer shows the digits once `0x20` (face up) is set in
  its flags and neither `0x40` (slides) nor `0x10` (closing); the Library
  on its card page's resting step 5 (not the 3D model, step 4, nor the way
  back, 6). Either way only once the game's box has all its text and every
  letter has settled (`TEXT_BOX_FLAG_DONE`, no `DuelEffect_HasActiveEntry`):
  the Library types its text in, and a box made again at once would skip
  the last letters' appearance. The box goes back to the retail layout on the frame Circle is
  read, so the closing's first picture is the retail one: in a
  deterministic duel dump the flip's last frame is identical with the option
  on and off, the next shows the digits, and the first closing frame is
  identical again. The same holds in the Library.
- Nothing is kept that a loaded state could contradict: which layout the
  box has is its string id, and the retail one comes from the card's type.
  Off, nothing is made and nothing changes.
- The box's channel has a slice of the text entries (255, 160, 160 or 45;
  with a PAL language 280, 220, 220 or 80).
  If the card's text and the digits do not fit together, the retail box is
  made again and that card shows no password: in the duel the viewer's box
  is on a 160-entry channel, where Right Leg, Left Leg and Right Arm of the
  Forbidden One (17-19, eight lines of text) do not fit; in Build Deck and
  the Library (255) they do.

Checked in a window (deterministic, 1x and 2x with HD text): Dancing Elf
59983499 in a duel, Blue-eyes 89631139, Right Leg 08124921, Tenderness,
Eternal Rest (a magic card) and Super War-lion (none) in the Library, and
Blue-eyes and Mushroom Man in Build Deck's trunk and deck. Trade shares the
viewer and was not reached.

### Card texts longer than their view

`src/pc/cards/card_text.c` ([for modders](more-cards.md#longer-texts)).

- **The lines.** `Text_ExpandSelectedCardInfo` gives the text box the card's
  text; the port puts `CardText_Page` between. A text of up to eight lines is
  passed on as it is. Of a longer one it gives a copy of the lines on view,
  counted as the box breaks them, with the color code in force before them. A
  text with any other code (the disc's German limbs of Exodia) is left alone.
- **Turning.** The box is made again in place, as View > Card passwords does
  (`CardText_Remake`, which that uses). The viewer's buttons are read in
  `CardBrowse_Poll`, the Library's in step 5 of `Library_UpdateCardView`.
- **Dragging** (`src/pc/platform/text_drag.c`). While the text takes buttons it
  says where its box is and how many lines there are each way. A press of the
  left button there, or of a finger that no touch button has, is the drag's
  until it is lifted: every 12 rows of the picture it moves are one short press
  of Up or Down among the wheel's bits, so a recording holds presses. It stops
  at the text's ends, so it never turns a list under the viewer. The first
  finger on the screen only, as SDL makes a mouse of that one.
- **The arrows** are two sprites of the game's own sheet (the picture a
  dialogue waits with, tpage 0xB, without the button under it), the box's
  `prompt_object` and `aux_object`. The first line on view and how many there
  are is in their `field_2C`, so a save state has it and the port keeps nothing.
- `MEMORIES_TRACE=duel_effects` logs the lines on view each time they change.
- **A box with fewer entries** than its lines have letters (the duel's 160) is
  made again with a line less until the last letter finds its place.
- Checked: `pc_card_text`, `pc_text_drag`, and `tests/pc/card_text_scroll_e2e.py` in the running
  game, where texts that fit are also held against a build of master, picture
  by picture.

### Precise geometry (PGXP)

Precise geometry (PGXP) has a Video menu option, *Off*/*Textures*/*Textures
and positions* (`MENU_ITEM_PGXP`, `menu.c`), disabled where it cannot draw: below Internal
2x, or without the OpenGL picture pass. A new install starts at the last
([above](#what-a-new-install-starts-at)); the setting's own default is Off. It affects the OpenGL picture only,
at 2x and up.

- **Affine textures** (`pgxp=1`, *Textures*). The GTE keeps no depth with a
  vertex, so textures on 3D polygons bend. Textured polygons are drawn in
  perspective, at the console's whole-pixel vertices.
- **Rounded vertices** (`pgxp=2`, *Textures and positions*). The GTE's
  perspective transform rounds each vertex to a whole console pixel, which
  makes 3D polygons wobble as they move. Polygons are also drawn at the
  vertices' precise positions ("Steady corners", below).

**How it works** (`src/pc/compat/pgxp.c`):

1. `rtp()` in `gte.c` works each vertex's position out from the view
   position before the shift and the division in full, not from the GTE's
   rounded quotient. It keeps it with its depth beside the vertex's SXY
   FIFO entry (`Memories_GtePrecise`); anything else writing the entry
   drops it. A vertex whose precise position does not round near its screen
   word (clamped off the screen, say) has none.
2. Drawing that is ours or the game's C carries it to the packet, keyed by
   the packet word's physical address (`Pgxp_StoreAt`):
   - the HMD polygon drivers (`model_polygon_drivers.c`, the map) tag each
     vertex word they write, and the pre-pass tags its results for them;
   - the game units' `gte_stsxy` stores go through `Memories_GteStore`
     (`Pgxp_Stored`), and their `addPrim` (redefined in `pgxp_game.h`,
     which `build_game32.py` puts before every game unit and no mod
     includes) tags the words of the primitive that hold those vertices
     (`Pgxp_AddPrim`). This is how the duel's models get there
     (`func_80033DB0`, `func_80034830`).
   A vertex stored with no precise value is tagged as such and stays
   rounded.
3. Every other road (`GsSortPoly`, the scratchpad, the interpreter) falls
   back to the word's value, as in DuckStation's vertex cache: `rtp()` also
   records each vertex keyed by its screen word (x | y << 16), and a word
   two vertices of one frame round to with different precise values is not
   matched.
4. `DrawOTag` collects every word of the frame with its address
   (`Memories_GpuCollectAt`) and looks each up by address, then by value.
   Projections up to that point are the frame's, while the actual drawing
   happens later, after the next frame has begun projecting.
5. The matches go with the batch to the OpenGL pass (`SoftGpu_SetPrecise`,
   the recorder's `precise`, arena op `OP_PRECISE`). There `polygon()`
   places each vertex at its precise position. Below level 2, and for one
   found by its value at any level, `DrawOTag` puts the word's own
   whole-pixel position there first, so only the depth is new.
6. A textured triangle whose three vertices all have their depths
   interpolates uv / w and 1 / w and divides back per pixel (flag 32). Every
   other triangle takes the path it took before, so with PGXP off the
   picture is identical.

**Effects:**

- The software GPU, VRAM and the game see nothing of it. The smoke cases
  give their hashes with `pgxp=1`, and nothing changes at 1x.
- In the 3D Monsters duel about 300 of a frame's 1,400 words are precise
  vertices, which is most of the 3D, nearly all of them by address. The
  rest is 2D drawn without the GTE. `MEMORIES_TRACE=frames` logs the counts
  (by address, by value). The main menu and Options come out identical
  with PGXP on: their 2D is not projected.

**Steady corners** (`pgxp=2`). What opens gaps when corners leave the whole
pixels, and what is done about it:

- *Parts of a model do not meet at almost the same place.* In the monsters
  looked at (the model service's, ten at a time, and five battles) corners of
  two parts are either the very same place, taken from one result of the
  pre-pass or by the same sum, or well apart: none lay between 0 and 0.1 units
  of each other. So nothing is joined, and no word is compared with another.
- *The game leaves out polygons that are nearly edge-on.* Its facing test
  (NCLIP) works on the whole pixels, where a thin polygon is flat or turned
  away though it faces us. On the console its neighbours close over it, their
  corners being the same whole pixels; at the exact places there is a gap where
  it should be. Ten monsters on the field have about 850 such polygons a
  frame, and nearly all gaps came of them. The drivers look at the exact places
  too (`left_out` in `model_polygon_drivers.c`, `Model_FogLeftOut` for the
  game's fog drivers in `sorted_entry_render.c`), and hand such a polygon to the
  picture alone: a `PgxpEdge` (`pgxp_edges.c`), with its words, its exact
  corners and what headed its table entry at that moment. `DrawOTag` finds its
  place in the list as it is collected (`Memories_GpuNode`), and the OpenGL
  picture draws it there (`OP_EDGES`, `edge_draw`). No packet, table entry or
  GTE register is another for it (`Memories_GteHold`). The model service moves
  and chains its edges with its packets (`Pgxp_EdgesFlat`). The other way round,
  a model's polygon that only the whole pixels turn to us is not drawn in the
  picture (its corners' depths are stored below 0). A bent quad is, when either
  half faces us.
- *A triangle flat in whole pixels* has no pixels on the console; at exact
  places it is drawn if it has any area there (`triangle()`).
- *Equal words are not equal corners.* A polygon stands at its exact places only
  if the game's code stored all its corners in it, or at the same places of
  what it is a copy of (`laid_out` in `pgxp.c` goes by the addresses);
  otherwise it stays at whole pixels, with its depths. One place that copies
  corners by hand says so (`Pgxp_Copied`, the ring round a battle's arena).

The places are in 1/256 of a console pixel and come of whole-number sums
(`Pgxp_Exactly`), which the shader of the models drawn by the GPU does too: a
model is the same whoever draws it.

What stays at whole pixels: lines (the wires at a duel's start, the Library's
globe), sprites placed on a projected point, polygons an effect builds from
corners it projected into a list of its own, and what a mod's C code sorts by
itself, unless it gives the places (`Pgxp_Stored`, as in every release). The fog
drivers' polygons (the duel's field, the map) that only whole pixels turn to us
are still drawn, as thin as they are.

Known and left:

- Which end of its texels a polygon leaves out hangs on its whole-pixel corners
  (`texel_left_out`), for these too, where that can turn round: a few pixels a
  picture are a texel off, none seen in a wrong colour.
- One in a table's entry 0 with nothing else in it would be drawn after the whole
  list, over the 2D. It takes a polygon at depth 0; none was seen.
- When a pose of the GPU's has to be given back to the drivers in the middle
  (`undo` in `gpu_model.c`), the edges found so far are lost: gaps for a frame.
- The first frame after a state is loaded has none of the edges of its own: they
  are in no state. Those that waited are dropped (`Pgxp_StateLoaded`).
- The new globals make Android and macOS on arm64 refuse states saved by an
  older build, as every build that adds some does.

Tests: `pc_pgxp`, `pc_gpu_model` (the drivers' edges word for word against their
two-sided twins, and against a pose's), `pc_fog_edges` (against the game's own
fog drivers), `pc_model_service`; with a disc `tools/pc/test_steady_corners.py`,
and `tools/pc/test_gpu_models.py --set pgxp=2`, which has every tint, blend and
fade and models parted by their attack's effects. In its attack-14 some pictures
differ at 1 and 2, with or without positions: the effect's streaks have no
corners by address, and which depth is found by a word hangs on what else the
GTE projected; with that look-up off all are the same.

**The big card (`card_precise`).** The game's big card (`func_800291E0`: the
inspect view, and what a mod draws with it, such as Mulligan's hand) drawn
scaled used to have every piece rounded to whole console pixels, so a card at
0.4 had digits of uneven height, a frame border of uneven width and a clipped
DFD label. While it is drawn scaled and flat (no turn about x or y; at full
size nothing differs), `func_80028B08` and its frame plate
(`DisplayObject_RenderSpriteSheet`) call `Pgxp_CardBegin`/`Pgxp_CardEnd`
(`card_precise.h`): projections are tracked as with PGXP on, only between the
two, the vertex words stored meanwhile are marked kept (`Pgxp_FindAt` returns
2), and `DrawOTag` hands those on at their exact positions with the `pgxp`
setting at any level, which is also how they are found without it. The pieces
are not divided into sub-quads (`ProjectionOut.f4` 0): a flat quad has one
depth, and the sub-quads' corners rounded again. `gl_picture.c` then takes an
exact quad's texels as the whole `w` x `h` (a sprite's last column and row, as a
rectangle does) when it asks for its HD label, digit or title picture; it was
one texel short. GL at 2x and up only; `card_precise` (default 1) turns it off. Not while the
game runs a card effect: the ritual summon grows the big card from nothing,
and leaving out the division changed what the software GPU rasters into VRAM.
A mod that draws a scaled flat card outside an effect still does.

A card quad the scope kept (`PgxpVertex.kept`, which `DrawOTag` sets for the
words `Pgxp_FindAt` says 2 for, and the vertex's `kept` in `gl_picture.c`) is
drawn as a whole: its far texel edges go one on (a float uv, `Vertex.su`),
and the console's rule of the texels it leaves out does not apply (it took
the first row of a quad shrunk to a pixel a texel, the top of a DFD label).
Shrunk, a texture pack's image for a sprite (a pack that paints the ATK, DFD
and digits) used to be read one pixel a pixel and clumped; for these quads the
shader (bit 8 of the fade word, `GlVertex.unused`) averages the image's pixels
a pixel covers, up to 6 each way, inside the sprite's own texels and weighted
by alpha. Other pack textures (the board far away, a model) keep the single
read, and at its own size or larger a card reads as before.

**The big card's quads whole (`src/pc/render/whole_quad.{h,c}`).** The big card
that turns, and its back on the Password screen, have each quad cut in 64 by
`DivideFT4` (`DisplayObject.subdivisions` 3), as the console draws textures
without perspective: 385 polygons for six quads. The OpenGL picture has
perspective and draws the six. Always, at Internal 2x and up; no setting.

- The pieces are made as ever, in the game's packets and its table: the game's
  memory, the work area, the GTE and a save state are word for word what they
  were. `DivideFT4` says beside it what it cut (`WholeQuad_Add`): the pieces'
  words, the quad's own and its four corners, projected from the GTE's matrix
  (`Pgxp_Place`). The pieces themselves are not tracked by `pgxp.c` then.
- As `DrawOTag` copies the list out, a marker (command 0, 0xD4, how many words
  follow) and the quad come before the pieces (`WholeQuad_Node`), if these are
  still what they were and lead one to the other; else they are pieces. So a
  marker is only ever in the copy, never in memory.
- `gl_picture.c` draws the quad as the polygon it is and passes over the pieces.
  `soft_gpu.c` holds marker, quad and pieces as one primitive (the deferred
  raster), and rasters the pieces if something reads VRAM.
- With Precise geometry on *Textures and positions* the corners stand where they
  exactly are, else on the console's pixels. The texture is in perspective at
  every level, "Off" too: the pieces were there for that. The card's edges are straight,
  where each piece's corner used to be rounded. But its back is several quads, and with Precise geometry on *Off* or
  *Textures* their corners are still at whole pixels: a few dark pinholes stay along its lower seam
  as it turns, fewer than with the pieces. A pixel of the card can show the texel beside
  the one it did, on a card that lies still too: a piece's texel coordinates
  were rounded down at each cut.
- A texture pack's image under some of a quad's pieces and not under others: a
  polygon has one image, so that quad is drawn in 64, in perspective all the same
  (`whole_parts`).
- Pieces still: 1x, the software picture, another recorder than ours, a quad of which
  the game left pieces out, one over 1,023 by 511 pixels, while a card burns away
  (`SoftGpu_SetFadeRegions`).
- `MEMORIES_WHOLE_QUADS=0` draws the pieces, to compare with. `MEMORIES_TRACE=frames` counts the quads
  ("whole quads over 120 DrawOTags").

The new globals make Android and macOS on arm64 refuse states saved by an older
build, as every build that adds some does.

Tests: `pc_whole_quad` (made up quads through the port's `DivideFT4`: memory, GTE,
list and VRAM with and without, a packet between two pieces), and with a disc `tools/pc/test_whole_quads.py`.

### Deterministic PC checks

`make check-pc` rebuilds the native game and portable C tests, runs every
`pc_*` CTest, then boots the game headless once per case in
`tests/pc/smoke/`. It compares PPM hashes for the title at frame 900, the
main menu after one cursor move (4:3 and widescreen), Options, and the first
campaign duel with both code mods on (a 3D Monsters model standing on a
face-up card at frame 6760; the field turned by the hand camera's L1 at 6560).
Options is played again with guest RAM executable (`options-exec-guest`,
`MEMORIES_TEST_EXEC_GUEST=1`, as a machine without DEP): the same frame, so
the branch thunks carried every guest call. A case's `environment` sets
variables for it alone, and its `expect_output` must appear in the game's
output. That variable is read only by builds that are not releases
(`MEMORIES_TEST_HOOKS`, which `build_game32.py` defines without
`--release`): the runner skips the case, saying so, for an executable that
does not contain the variable's name, such as the release `package.py` smokes.
Each run works in a folder of its own, `tmp/pc/smoke/run-XXXXXXXX` (printed
at the start), removed when every case passes and kept with the differing
image when one fails: worktrees share `tmp/` through a junction, and two runs
at once used to overwrite each other's `tmp/pc/smoke/<case>.ppm`. After an
intentional rendering change, inspect those images and update the fixtures
with `python3 tools/pc/smoke.py --record`; immediately run the normal command
twice before committing new hashes.

The smoke runner clears other `MEMORIES_*` switches (except a caller-supplied
`MEMORIES_DISC`) and gives each case its own settings file and a new user
folder (`<case>.user` in the run's folder, so the player's memory cards take no part),
no gamepad and no audio device. A case's `settings` fill that file
(`"aspect": 2`, `"mod.3d-monsters": 1`). It still requires the private disc
image and the native build prerequisites described above. Each boot gets
120 s; `MEMORIES_SMOKE_TIMEOUT=<seconds>` raises it where the headless game
runs slower.

A run that is headless, uncapped (`MEMORIES_SPEED=-1`) and dumps a frame is
deterministic: the same input gives the same frame on Linux, on the Windows
build (under Wine), and with the machine under load. Its game time moves only
where the game waits: `Platform_WaitVBlank` steps it 1 ms at a time to the next
VBlank, and a VSync that only reads the count steps it 1 ms (movie playback
polls that way). The host timer steps it only after a second without a wait,
so a spinning loop cannot hang. Driven by the host timer, as it used to be, a
frame that took longer to compute got more ticks, so more disc sectors, and the
Linux and Windows builds dealt different hands in the first duel. It is also
fast: frame 1100 in about 3 s on Linux.

Tests that need files make them with `scratch_dir()` (`tests/pc/scratch.h`):
`memories-<kind>-p<pid>-XXXXXX` in TMPDIR/TEMP, removed at exit and on a
failed `assert` (and on SIGINT/SIGTERM off Windows). What a test cannot remove
itself (killed by a timeout, or a file it still holds open, which Windows will
not delete: the disc image, the log) is removed by the next `scratch_dir()` of
the same kind and by `pc_scratch_sweep`, a CTest cleanup fixture every test
requires, so it runs after them even under `-R`; it lists what it removed.
The sweep takes only a kind listed in `scratch_kinds()` (a new kind goes
there) whose process has exited (a PID that does not fit or cannot be queried
counts as alive), and the untagged `memories-<kind>-XXXXXX` of older builds
once they are a day old. It never goes through a link: a symbolic link or
junction is unlinked, or left if that fails (a read-only junction), and never
entered; `pc_scratch_rules` checks all of this on decoys, junctions included.
Off Windows it only sweeps entries the current user owns. PIDs are only
meaningful on one host, and the checks and the removal are not atomic: use a
temporary folder of your own (the default TEMP on Windows, a private TMPDIR
rather than a shared /tmp elsewhere), and do not share one between
containers, or between Wine and Windows, while tests run. The disc
test's 1 GB capacity image is sparse on NTFS as it is on Linux. The game
itself makes nothing in the temporary folder.

### AI thinking time

The opponent's interpreter (`AiScript_Run`) yields to the next frame once
`VSync(1)` reports 240 lines. On the console a heavy decision therefore spans
several frames. Natively it rarely spans more than one, and in a deterministic
run the 1 ms step per `VSync(1)` makes the interpreter yield after about 17
commands. The decision would change only if other code drew from `rand()` in
those frames, between two of the AI's own draws.

`MEMORIES_AI_TRACE=<file>` logs every frame, every `VSync(1)` made by
`AiScript_Run` (the command's script offset and the opponent id) and the
caller of every `rand()`. `MEMORIES_AI_YIELD=N` makes every Nth of those
queries report a full frame, so the interpreter yields there as a slow machine
would. `python3 tools/pc/ai_trace_check.py <traces> --listing <dir>` groups
the trace into decisions and lists the `rand()` callers. It also lists the
ones that drew while a decision was in progress. With `--listing` (the output
of upstream's
`ai_script_disasm.py`, from
[krystalgamer/memories-decomp#6006](https://github.com/krystalgamer/memories-decomp/pull/6006)),
it checks every logged offset against the disassembly.

Measured on 2026-09-24: 16 deterministic sessions of 60,000 frames of the
`duel-hand-camera` case, driven by random button presses. They covered 943
decisions against Simon Muran and Teana and 156,234 commands. Four sessions
left the interpreter alone. Nine forced a yield after every command (up to
281 frames per decision), three of them with the code mods off. Three forced
one after every eighth command. Results:

- No code but the AI's own `AiScript_JumpRandom` drew from `rand()` while a
  decision was in progress. The AI's rolls are the same consecutive draws
  whatever the frame count, so a faster machine does not change them.
- The other duel-time callers (`DuelScene_UpdateBattle`'s shake, the result
  screen, the shuffle) run between decisions, for a fixed number of frames.
- Every logged offset is an instruction start of the disassembly: 489 of the
  hand script's 1314 and 296 of the field script's 795 were reached.

### Save states

F1, F2 and F4 pick those slots (shown in the File menu), while slot 3 is
available from File; **F5 saves and F7 loads**. Slots
are `states/slot<N>.state` in the user directory (`MEMORIES_STATE_DIR` moves them), about
4 MiB each. `./build-pc.sh load [slot]` or `MEMORIES_LOAD_STATE=<slot or
path>` starts from a state: the process boots for 30 frames so every
subsystem is initialized, then resumes the state (under a second).
`MEMORIES_SAVE_STATE="<frame>:<path>"` saves from a script, for headless work.
On this machine `slot1.state` is the "Run away / Keep listening" choice at the
end of the opening scene and `slot2.state` is the town map with the cursor on
the palace. Both were regenerated after the game-source guards below, which
moved code; older copies no longer resume.

**States survive a rebuild of the native side**, which is the point: reach a
stub, implement it, rebuild, load. Checked by shifting every native address
with a rebuild and loading an older state: the frame 420 frames later was
bit-identical. How (details in `src/pc/guest/state.h`):

- A state is only taken or resumed at a `VSync(0)` called from game code.
  `VSync` is a small assembly entry (`guest/state_i386.S`) that records the
  caller's callee-saved registers and return-address slot; resuming is
  returning from that call.
- The build collects every game object's code and variables into
  `game_text/rodata/data/bss` (and the `ovl_<module>_*` sections) and links
  them at fixed addresses (`FIXED_SECTIONS` in `tools/pc/build_game32.py`);
  the game runs on a stack mapped at `0xB0000000` on every system (Linux
  used `0x70000000` up to v0.2.0; an Android app has ART's boot image
  there). Return addresses and pointers inside a state therefore mean the
  same in the next build. A `system` chunk names the system whose build
  made the state (the code's layout is that compiler's), and a state from
  another system is refused; states from before the chunk tell by their
  stack, and an old Linux state (stack at `0x70000000`) is refused with its
  own message. No format version bump: a Windows state from v0.2.0 still
  loads (its stack was already there) with v0.2.0's `symbols/<build id>.txt`
  beside the new executable, as any state from another build needs, and an
  older Linux one is refused.
- Stored: guest RAM, scratchpad, those sections, the game stack above the
  call, and one self-described chunk per native subsystem (`*_State`
  functions: soft GPU, SPU, LIBSPU, LIBDS including buffered movie frames,
  LIBETC, LIBGPU, LIBGTE, MDEC, VBlank count), and the game's random seed
  (chunk `rng`: `rand` is the native `Memories_Rand`, whose seed sits in no
  game section; without it a state loaded in a running game dealt other
  cards, shuffles and CPU choices than the game that saved it: the same
  pack bought twice from one state, loaded in place in between, dealt
  other cards; a state without the chunk loads as before, with the seed
  left as it is), and the mods' own rand seed (chunk `mod-rng`, the one
  sequence `mod_libc.c` gives every mod), the cards whose art went out last
  (chunk `card-art-shown`), the Build Deck cursor row's scroll (chunk
  `row-scroll`, cards.h), the folded chest's picks (`deck-fold`,
  build_deck_fold.h) and the letters a text box has still to type, when the
  text is the port's own (`text-streams`, text_state.h: the Library types a
  card's text a letter at a time, and the address of the next one means
  nothing in another run). A chunk whose layout changed is
  reported and skipped, leaving that subsystem as it is. Nothing native is
  stored by address; timers, the disc file, the window and the audio device
  belong to the process. The exception is text the port compiles (a
  language, a translation mod, the shop's menu): the game's text boxes keep
  pointers into it in guest RAM, so it lives at a fixed address, `0x9C000000`
  (`translation.c`, `arena_take`), laid out in compile order, and the same
  language and mods lay it out the same at every launch. On the heap it
  moved with anything that changed the heap (the length of a folder name),
  and a state saved in a dialogue crashed in `TextBox_BuildStep` on some
  loads (FR→FR 3/10, pt-BR 3/10); 10/10 now. States saved before that with
  a language or translation on keep the old heap addresses and may still
  crash; English (US) states never held any.
- **A loaded state goes on frame for frame as the game that saved it**
  (`tools/pc/test_state_resume.py`: a second process loads the state and
  plays the same input; 2000 frames on the campaign map, twice, and through
  the opening movie, identical). Three things were missing until then:
  - the clock's phase, in chunks of their own so that older states keep
    loading the old ones: `platform-clock` (how far off the next VBlank is),
    `libetc-clock` (the sound driver's next tick from the last clock tick)
    and `libds-clock` (a stream's next sector). Kept as distances, since
    the clock's microseconds are the process's. Under the virtual clock a
    frame gets the 1 ms ticks up to the next VBlank, 16 or 17 as the phase
    falls, and each reads disc sectors: with the loading process's phase a
    file on the campaign map finished loading a frame apart and the map
    parted from the saving game some 180 or 350 frames on, depending on
    where it was saved, in the same process as in a new one;
  - the end of the `VSync(0)` the state resumes in (`LibEtc_StateResumed`):
    states are taken before `last_vsync` moves on to the VBlank just waited
    for, so after a load `VSync(1)` reported a frame already spent, and a
    CPU duelist thinking when the state was taken (`AiScript_Run` thinks
    until `VSync(1)` reaches 240 lines) stopped after one step and played a
    frame late (the replay `state-load-cpu`). `VSync(0)` also returns the
    fields that passed, not one;
  - on Windows, the game's small-data variables: `section(".sdata")` and
    `(".sbss")` in the sources (the movie's decode slot `D_8009B066` and 90
    others) stayed in the host's own sections, outside `game_data`, so no
    state held them; a state loaded in the opening movie decoded into the
    wrong one of its two buffers from then on. `build_game32.py` now puts
    them in `game_data` after everything else (`$n`), where no variable
    moves, and a variables chunk shorter than the section (a state from
    before) restores the part it has. These variables are therefore not at
    their retail addresses (nor on Linux: the game's `game_data`/`game_bss`
    are not the guest RAM); the control channel finds them by name
    (`peek @gGraphics_sViewportX`), see notes/agent-control.md. The other way round, an older build says the
    game's variables "do not match this build" and leaves them out: the
    state loads, but play does not go on as saved. Issue #229 was the same
    gap in Build Deck: its two panes lie side by side and the screen slides
    between them by `gGraphics_sViewportX` (`.sbss`), so a state saved in
    the Chest and loaded after going over to the Deck brought back the
    Chest's pane and cursor but left the view on the Deck: the picture
    stood still while the Chest's cursor moved off the screen, until the
    next slide between the panes. Reproduced on v0.2.0 (F5, Right, F7) and
    on the commit before the fix; `tests/pc/state_load_build_deck_e2e.py`
    checks it on the Build Deck screen of the main menu and the one before
    a duel (frame hashes and pictures after the load, against a load made
    at once; a local gate, as it needs the disc). Small-data variables are
    not at their retail addresses in the Windows build, so `yfm_control`'s
    `peek` by those names reads the wrong bytes there.
  Not reproduced bit for bit: the SPU mixer's state (`spu`, `libspu`) and the
  sound driver's work area, which the mixer thread updates in real time (as
  between any two runs).
- **A state loads only in the language it was made in** (Game > Language),
  **and only with the same compiled text at the same place.** The
  `language` chunk (32 bytes, `LanguageChunk` in `state.c`) holds the
  language's code (`en-us`, `fr`...), a version (1), and the text's layout
  as `Text_Layout` gives it after `Text_Build`: the region's address (0
  when the text stayed on the heap), the bytes the startup text takes, and
  a CRC-32 of it unit by unit (the shop's menu, compiled later from that
  text, is left out). Another language, other text (a pack, a mod's `.txt`
  or the port's own words edited, none of which the `mod-set` signature
  covers: 23 letters added to one pt-BR string made a state reopen on
  another line) or text that was on the heap is refused. A later version
  appends to the chunk. No chunk is English (US); the language is not in
  the `mod-set` signature, which would refuse every state saved before it.
  A state with no layout (no chunk, or a chunk of the code alone: 16
  bytes, version 0, from the build just before the layout) loads only
  while no text is compiled now (English US with no translation mod), so
  English states from older versions load as before. With text compiled
  it is refused: a 0.1.2 state made with a translation mod points into
  that version's heap, and French, Spanish and Italian version-0 states
  from a build whose PAL text differed reopened on the wrong lines.
- **A refused load says why on screen**: every refusal in `load()` (other
  language or text, other mods, another build, another system, not a state,
  no such slot) goes to stderr and to a notice over the picture
  (`Menu_ShowNotice`, "Save state not loaded"); F7 used to do nothing
  visible on Windows.
- Game data words the linker relocated (pointers to native functions) are
  taken from the running build when the game never changed them; the file
  keeps the startup image of that data to tell.
- **States are carried between builds by relocation.** A change to game
  sources moves game code, and *any* rebuild can move native routines the
  game holds pointers to (the town map keeps the addresses of the HMD drivers
  `GsU_*` in its model data; a state taken there broke as soon as `libgs.c`
  grew). Every build files all of its functions and the game objects'
  variables in `tmp/pc/game32/symbols/<build id>.txt`, the id being the
  table's hash (written into the executable after the link, `stamp_build_id`,
  and to `tmp/pc/game32/buildid`; beside it, `<build id>.vars.txt` names the variables the build
  defines (game, module and native) and pins, and where, for the control
  channel's `peek @NAME`, notes/agent-control.md; it is shipped with the
  build); the state header carries the id (format version 3; version 1
  carried the game-source fingerprint, version 2 the build id of a game
  compiled without the indirect-branch thunks).
  A state from another build is
  rewritten by name when loaded: function starts wherever callbacks live
  (guest RAM, game variables, the callback part of the LIBDS/LIBETC/MDEC
  chunks, the arenas of a mod's bigger battle models) and any address inside a function on the stack. The load is refused,
  with the reason, if a function that was running has changed size, if a game
  variable moved, or if either symbol table is missing (keep the `symbols/`
  directory; a table for a lost build can be regenerated by building those
  sources with `--build <other dir>`). First use: the three states saved
  before the pointer-sign fix below load in the fixed build (about 425
  addresses moved each). A new native static that the game depends on still
  needs a field in its subsystem's `*_State`.
- **A state of a fight with a mod's bigger model ended a game of another build** (until
  2026-12-30; `tools/pc/test_state_builds.py`, `fight`). The model's parsed data keeps
  its drivers' addresses in every primitive, and it lies in the slots' arenas, a chunk
  of its own (`mod-arenas`), which the carrying over left as it was. Now the drivers
  in it (`Model_*`, `GsU_*`) move, by whole words. No other function does: of a megabyte
  of corners, normals and texels a few words are like the address of one (ten in a model
  of 13,000 polygons), and a corner's number would become another.
- **Two ways a sound state ended the game when it was loaded** (2026-12-29,
  `tools/pc/test_state_builds.py`). The runtime took its build id from the
  `buildid` file, which is of the build made last in the folder: an executable
  kept beside a newer one had its own states "carried over" to the newer one's
  addresses (map and 3D battle: `GsU_*`, `Model_Draw*`), and the first frame
  drawn ended it, with that build's names in the crash trace too. The
  executable now knows its own id, and goes by the file only without one. And
  a state truly of another build had the links of the frame's ordering tables
  moved where they looked like a function: the port's code is at 0x08000000 on
  Linux, so a link of eight words to 0x0C9E10 is the address 0x080C9E10. The
  packets of the frame are left alone now (`Memories_StateFramePackets`).
  Elsewhere in guest RAM a word is still taken for a function by its value
  alone.
- **States from before the indirect-branch thunks are refused** ("made by an
  older version of the game; save states don't carry over across this
  update", on screen). The thunk flags changed the code of every game
  function (a call through a pointer became a call to a thunk, clang's
  switch tables compare trees), so the return addresses on a saved stack
  point into code that is no longer there. The relocation above could not
  see it: PE symbols carry no sizes (a function runs to the next symbol), a
  function whose extent stayed the same passed for unchanged, and a state
  from the build before resumed a byte off, in the middle of an instruction
  (`Graphics_SyncFrame`'s call to `VSync` returns at `+0xd2` now, not
  `+0xd1`). Such states carry format version 1 or 2; this build writes 3.
  Memory card saves are not affected.

### Saves

The port does not use memory cards for saving. Every load and save the game
asks for goes through `MemCardDialog_Request` / `MemCardDialog_Poll`
(`src/game/mem_card.c`); under `MEMORIES_PC` those hand the
request to the save slot menu (`src/pc/saves/save_menu.c`) instead of the
card dialog. The menu is drawn in the overlay (`debug/hud.c` calls
`SaveMenu_Draw`), is driven by the game pad (Cross picks, Circle backs out,
Up/Down move, Left/Right in the overwrite prompt), and returns the outcome
the card dialog would have (1 done, 2 failed, 3 cancelled), so every caller
is unchanged. What it covers:

| Dialog step | Caller | Slot menu |
|---|---|---|
| `0` load | title LOAD | pick a slot with a save; empty and damaged slots cannot be picked |
| `1` load, unprompted | 2P DUEL and TRADE, once per player | "Player 1/2: choose a save"; player 2 cannot pick player 1's slot |
| `2` save | SAVE in the main menu, the campaign's save prompt, the completion save after the credits | pick any slot; an occupied one asks "Overwrite it?", defaulting to Overwrite only when it holds the game being saved as it was last loaded or saved (same duelist, the previous sequence number) and to Cancel otherwise, with a line saying it is another duelist's, an earlier save of this game or further along |
| `4` trade write-back | TRADE | no menu: writes both traded saves back to the slots they were loaded from, after checking the duelist code as the card dialog did |

The side effects the card dialog kept on success are kept too:
`gSaveDataSequence` goes up after a save and `D_8009B3D4` is cleared after a
save or a prompted load.

A slot file (`src/pc/saves/save_slots.c`) is exactly the 8 KiB block the
game writes to a card: the 0x200-byte "SC" header with icon and title, the
0x680-byte state and its duplicate, zeros after. A slot can therefore be put
back onto a card image with any memory card manager. In the padding after
the duplicate (0xF00) the port keeps a token, `YFMSLOT\1` and a number drawn
afresh at each save; what the save holds of the cards mods add
(`cards/<duelist>.txt`, notes/more-cards.md) is filed under that token, so
two slots of one duelist never share it. A slot is written to
`slotNN.sav.partial`, flushed to the disk and renamed over the old file, so
a failed write or a power cut keeps the previous save (on Windows the
rename writes through, and is retried for a second while another program,
a cloud sync say, holds the file). The list is read from the files again
before a pick, so a list brought back by a save state cannot save over a
slot without asking. When the first copy fails `SaveData_ValidateIntegrity`
the duplicate is used; when both fail the slot shows as damaged. The menu
lists the player name, starchips, cards owned (chest plus deck), wins and
losses, and the file's modification time.

A `saves` folder (or a file in it) that the app cannot write is mended
without the player doing anything. Android is where it shows ("Could not save
to slot 1 ... slot01.sav: Permission denied" after saves were copied into
`Android/data/<package>/files/saves` with a file manager, MTP or a backup tool
that left them owned by someone else). Only a refusal (`EACCES`/`EPERM`) from making the `.partial` or from
the rename is mended, never a short write or a full disk. Windows mends
nothing: a refusal there is a read-only file, or a program (an antivirus, a
cloud sync) holding it, which removing the `.partial` cannot help either, so
the write is only tried again and the player's folder stays where it is.
A `saves` that is a link (a desktop's synced folder) is never renewed. A `.partial` that
cannot be written is removed (it is never a save) and the write tried again.
Otherwise `Paths_RenewFolder` copies every readable file of `saves` (on the disk, with
its date) into `saves.renewing`, moves the old folder to `saves.unwritable`
(`-2`, `-3` .. when taken) and puts the copy in its place: the app owns
`files/`, so it may move a folder there whoever owns that folder, and that
needs no right on the folder itself. The old folder is never deleted or
changed, so every old save is still there. What cannot be copied (a file the
app cannot read, or the whole folder when it cannot be opened, as below) stays
only in the old folder and is named in the log. A copy the disk itself
refuses (full, failing) stops the renewal and moves nothing, so the new folder
never misses a save the player has. The slot is then written once
more in the new folder; when even that fails no further folder is made in that
run. A renewal cut short between its two moves (the app killed, the power cut)
leaves no `saves` and a whole copy as `saves.renewing`: the next look at a
slot puts that copy in place (`Paths_RenewFolderFinish`) instead of making an
empty folder. The message of a refusal names the call that failed:
`slotNN.sav.partial` when the file could not be made, `slotNN.sav` when it
could not be replaced; a renewal that failed says why in the log
(`could not be renewed: <reason>`). Tests: `pc_save_slots` (POSIX only,
skipped as root: one that cannot be renewed, a `saves` folder at mode 0555 and
one at 0000, and a read-only `.partial` elsewhere; then, as root too, a renewal
cut short between its moves). Reproduced on an x86_64 Android 15 emulator (FUSE, the lower file system's owners
are real): files and folders put into `files/saves` as root (what `adb push`
as root, or a file manager that is not the app, leaves: owner 0, group
`ext_data_rw`, folder 0770 or 0755) are not the app's. With 0770 the app cannot
even read them ("Cannot read" on every slot, "Could not save to slot 1 ...
slot01.sav: Permission denied" on a save, and the disc in such a `game/`
folder is not found either); with 0755 and 0644 it reads them and cannot write.
The files/ folder itself is made the app's own by the system when the app asks
for it, so the renewal works. An Android phone on sdcardfs (the A22, Android
13) shows every file in `Android/data/<package>` as the app's own, whatever
put it there, and does not show this.

Trade write-back checks both destination duelists before writing either
slot. It updates both copies in each slot together, preserving the valid
copy's progress outside the traded card data. Each slot replacement is
atomic, and when the second write fails the first slot is put back as it
was, so the trade happens to both saves or to neither.

**Deleting a save** (issue #581): in the Save game list, Triangle on a slot asks
"Delete this save?", with No chosen. The slot marked (current) is refused, as
it is the game in play, and an empty one only buzzes; a damaged one can go.
The file is not erased: it is renamed to `saves/deleted/slotNN-<n>.sav`, `n`
going up with every delete, and the 10 newest are kept, so a save deleted by
mistake is put back by copying it to `saves/slotNN.sav`. What is kept
under its token (`packs/`, `tower/`, its part of `cards/`) stays as long as the
copy does (`SaveSlots_ProgressTokens`); a new save has a new token and reads
none of it. An export of the saves takes `saves/deleted` along, and a
replay deletes only its own copies, as it plays on folders of its own.

The first time the saves are used, the save on each old memory card image
(`memcard1.mcd`, `memcard2.mcd`) is copied into slot 1 and 2, never over a
slot that is already there. `saves/.cards-imported` marks that done; a card
that could not be read is tried again at the next load or save.

The first time the `saves` folder is created, the game's save
(`BASLUS-01411-YUGIOH`) on `memcard1.mcd` and `memcard2.mcd` is copied into
slots 1 and 2. The card images are only read. `pc_save_slots` tests the slot
files and the import. `pc_save_menu` covers save/load/cancel, overwrite
and delete defaults, pair selection, trade validation and backup consistency. The
menu's own state is a save-state chunk (`save-menu`), so a state taken with
the menu open resumes in it; each poll supplies the current build's
integrity callback, including after loading a state in a fresh process.

**Saves from an emulator or a PS1 memory card** (issue #299): a memory card
file put in the `saves` folder is imported each time the slot menu opens
(`SaveSlots_ImportFolder`, called from the menu's `start`). Taken by
extension, in any case: raw card images `.mcr` `.mcd` `.mc` `.srm` `.mem`
`.ddf` `.vm1` (ePSXe, PCSX, mednafen, DuckStation, RetroArch, PCSX2), and
`.gme` (DexDrive), `.vgs`, `.vmp` (PSP), and the single saves `.mcs` `.psx`
`.ps1` `.mcb` `.psv` (MemcardRex, Action Replay, PS3). The format is not
parsed: each keeps the game's one 8 KiB block whole after a header of its
own, so `SaveSlots_FindSave` looks for a block that opens with `SC` and
holds a copy that passes `SaveData_ValidateIntegrity` and has a deck (an
all-zero state passes the check, and other games' blocks may hold zeros
there). Each save found goes into the first empty slot through
`SaveSlots_WriteFile`, as the game's own save would, so loading it is the
ordinary slot load with the game's check. A save already in a slot (the
same state, byte for byte) is not copied again. When every save in a file
is in a slot the file is renamed `<name>.imported` (`<name>.2.imported`
...), so it is imported once; with no empty slot it stays and the menu says
how many did not fit. The menu shows one message for the lot ("Imported the
save in epsxe000.mcr into slot 2.", "No save of this game found in
blank.mcd.", ...), Cross closes it. Emulator save states (`.sstate`,
`.ss0`...) are not memory cards and are not read. Only the USA release's
saves were checked; another region's loads if it passes the same check.
**File > Import saves...** takes such a file too (`SaveSlots_ImportCard`), from
anywhere and under any name, and only reads it: the way in on a phone, whose
`saves` folder no file manager opens. It fills empty slots at once, with no
restart; not while the list of saves is open or a replay records or plays.
`pc_save_slots` tests the finder on each container shape and the folder
import; `pc_save_menu` the menu's message and load. Checked in game
(Linux, and the Windows build under Wine): a 128 KiB `.mcr` with another
game's save in block 1 and the game's in block 2, a `.gme`, a `.mcs` and a
`.psv` each, put in a fresh user folder; LOAD on the title imported it to
slot 1 and loaded it with the save's deck, 711 kinds of cards and 25
starchips.

Checked on Linux and under Wine: LOAD on the title imports the card's save
and loads it, SAVE writes an empty slot at once and asks before overwriting
slot 1, and an overwrite replaces the file on the Windows build.

### Memory cards

Nothing on the normal paths reaches LIBMCRD any more (see "Saves" above).
`sdk/libmcrd.c` implements LIBMCRD over standard 128 KiB raw card images
(`.mcd`/`.mcr`, the format emulators use, so saves can be exchanged with them).
Slot 1 is `memcard1.mcd` in the user directory, created formatted when
missing; slot 2 is `memcard2.mcd` beside it and exists only if the file does; `MEMORIES_MEMCARD1/2`
name other files. The image is re-read on every command and written through a
temporary file. Commands complete after the time the hardware would take
(about one 128-byte frame per VBlank), so the game's "accessing memory card"
messages stay up. The first `MemCardAccept` of a card reports `McErrNewCard`,
as after an insertion. Checked: SAVE at the card shop writes
`BASLUS-01411-YUGIOH` (one block, valid "SC" header, icon and title,
directory checksums), a second SAVE asks to overwrite, and LOAD from the title
menu returns to the shop. The low-level `_card_*`/`InitCARD` path in
`mem_card_driver.c` is still stubbed; nothing reached so far uses it.

Native pieces (all under `src/pc/`):

| Area | File | Notes |
|---|---|---|
| GPU | `render/soft_gpu.c` | Software rasterizer: flat/Gouraud/textured polygons, sprites, lines, fills, VRAM transfers, 4/8/15-bit textures, texture window, four blend modes, mask bits, dithering. `pc_soft_gpu` checks the fill rule, CLUT path, clipping and wraparound. Replaces PSY-Z for the 32-bit build (no 32-bit SDL installed here) |
| Models for mods | `src/pc/models/model_service.c` | The battle's models loaded and drawn for mods, 3D Monsters' among them (`notes/model-service.md`) |
| Models on the GPU | `src/pc/render/gpu_model.c`, `gl_models.inc` | Those models drawn by the GPU at Internal 2x and up, the polygons kept for whoever reads VRAM (`notes/gpu-models.md`) |
| A mod's own scenes | `src/pc/models/glb.c`, `src/pc/render/gpu_scene.c`, `gl_scene.inc` | A mod's .glb file, checked and drawn by the GPU with a depth for every pixel, in the field's place (`notes/gpu-scenes.md`) |
| The big card's quads | `src/pc/render/whole_quad.c` | The quads that `DivideFT4` cuts in pieces, for the picture to draw whole |
| Mods | `src/pc/mods/mods.c`, `mods/3d-monsters/main.lua` | The mod system (`notes/modding.md`) and **3D Monsters**, described above: the duel field's face-up monsters as animated models, on their own arenas and software-GPU texture banks. On by default; nothing in it runs while it is off |
| Guardian Stars | `cards/stars.c`, `cards/star_icons.c`, `cards/stars_duel.c` | A mod's `guardian_stars` (`notes/modding.md`): the matchup table `Duel_CalcGuardianStarMatchup` asks first (nothing decided without a mod, so the disc's arithmetic runs), the names Text_Resolve gives at `0x8318`-`0x8326`, stars 11-15, the summon choice and one-star cards, and the icons, made from the mod's PNGs in software-GPU texture bank 14 (3D Monsters uses 1-12, the added glyphs 15) and drawn by func_80035E20 for the icon entries func_80037DA4 marks, and by the battle's star effect (0xE) through `Memories_DuelEffectControl` |
| Menu bar | `platform/menu_x11.c` | **File > Exit**, **Audio > Volume** and **Mods**, one checked item per extra (a 0-100 slider: drag it, click the track, or use the wheel over it). Drawn with plain Xlib, since the port has no toolkit; the window is `Menu_Height()` (22 px) taller than the picture and the picture sits below it. Labels use an X core font, falling back to a small built-in glyph table because a server started under Wayland often has no core fonts. The volume is kept in `settings.txt` in the user directory (see `MEMORIES_SETTINGS`) and applied through `Spu_SetOutputVolume`, which is the port's own control and deliberately outside save states. While a menu is open it owns every mouse event, including the wheel: otherwise the wheel stepped the game's cursor behind the menu and played its sound |
| Window/input | `platform/x11.c` | Plain Xlib. The 59.94 Hz VBlank is a `SIGALRM` tick on the main thread, standing in for the interrupt, so the game's busy-waits on VBlank counters work unchanged. Game units are built `-O0` so those non-volatile polls are not hoisted. The frame and the menu bar are composed in an offscreen pixmap and reach the window in one `XCopyArea`: an open menu hangs over the picture, so drawing both straight to the window made the menu flash once a frame |
| LIBETC/pads | `sdk/libetc.c` | Callbacks, `VSync` (presents, then waits), critical sections that defer the tick, BIOS pad buffers |
| LIBGPU | `sdk/libgpu.c` | Environments, `DrawOTag` through `Memories_GpuCollect`, image transfers. `DrawOTag` snapshots the list and it is rasterized at `DrawSync` or before the next VRAM access, where the hardware would have finished it. Drawing inside `DrawOTag` put ~8 ms between `VSync` and `Input_UpdatePads`; whenever a second VBlank got in there the pad code published each press twice (two cursor steps, two sounds). `DrawSync` also runs what the cooperative clock owes, so a frame's overrun is counted before `Graphics_SyncFrame` reads the game's VBlank counter (see "VSync(0)" under the clock) |
| LIBGS | `sdk/libgs.c` | Ported from the resident assembly against the library's guest globals (`GsDRAWENV` `0x800FE048`, `GsDISPENV` `0x800FE0A8`, ...): graph init, display-buffer swap, OT clear/sort, `GsSortSprite`/`FastSprite`/`FlipSprite`/`Poly`/`BoxFill` |
| LIBDS/LIBCD | `sdk/libds.c` | ISO9660 lookup and sector delivery from the disc image on the VBlank tick (8 sectors per tick; faster than hardware). Resolved LBAs equal `disc_layout.json`. XA "play" only advances the head |
| SPU | `audio/spu.c`, `sdk/libspu.c`, `platform/audio_alsa.c` | 24 ADPCM voices, hardware ADSR, pitch, volumes, Gaussian interpolation, CD/XA input, mixed on an ALSA thread at 44.1 kHz. The menu's output volume is a separate gain the mixer walks to its target over about 36 ms, because stepping it mid-waveform is an audible click and dragging the slider made a burst of them. The reverb is psx-spx's (see [Reverb](#reverb)); no noise, sweeps or pitch modulation. Key on/off cross threads as atomic bit sets (a key-off after a still-pending key-on is applied after it); no locks where a signal handler runs. `SpuSetVoiceAttr` follows the decompiled library (`tmp/port-research/psyz/decomp/src/libspu/sr_sv.c`): pitch, then sample note, then note, so a note overrides a pitch in the same call, with the library's integer note-to-pitch; ADSR modes are written only with their rates. The sound-effect voice sends mask `0xFFFF` with pitch `0x1000` and note `0x2400` against sample note `0x3C00`; applying the pitch last played every effect two octaves high. `pc_spu_mix` (`tests/pc/spu_mix_test.c`; `test_native.py` on macOS) holds the mixer to two SHA-256 digests over ten minutes of a seeded register schedule: each call's output, envelopes and key status, and every 16th call's `spu` chunk; the second pass restarts from a state, then saves, scrambles, loads and saves again mid-stream and requires the same bytes. The digests are the same on GCC and Clang, x86-64, i386 and arm64; spu.c is built with `-fwrapv` there as in the game, whose master-volume product wraps when two dozen loud voices overflow it |
| Modules | `guest/modules.c`, `MODULES` in `tools/pc/build_game32.py` | Modules built for the shared `0x80168000` bank are all linked in. Clashing symbols become `<module>__<name>`, their variables move to `ovl_<module>_data/bss` and are restored from a startup copy when the module's first sector lands on the bank (`CdGetSector` reports loader writes), and guest-address calls are resolved against the identifier word at the start of the loaded image. Data the module's C leaves undefined is pinned to the guest addresses the loader fills. Linked so far: `password` (`0x15`, also name entry) |
| Interrupts | `sdk/libetc.c`, `platform/x11.c` | A 1 kHz `SIGALRM` drives VBlank (59.94 Hz), root counter 2 (the sequencer: `SetRCnt` without the system-clock flag selects sysclk/8, so `0xE000` is 73.8 Hz), disc delivery and MDEC completion. Critical sections defer them |
| XA/STR/MDEC | `sdk/libds.c`, `sdk/libpress.c` | XA ADPCM sectors decode into the SPU's CD input; streaming reads run at the drive's real rate (75/150 sectors per second). `St*` assembles STR frames in host slots; `DecDCTvlc2` emits genuine MDEC run-level words (bitstream v2), and the software MDEC fills each `DecDCTout` strip and then runs the game's callback. Floating-point IDCT; 15- and 24-bit output; 24-bit display mode is presented |
| LIBGTE | `sdk/libgte.c` | Register setters, and ports of the resident routines: `rsin`/`rcos` and the matrix builders read the library's own tables from the resident image (`0x80094938` quarter sine, `0x80095638` sin/cos pairs, `0x800951A8` square roots); `RotMatrix`, `RotMatrix_gte`, `RotMatrixZYX_gte`, `RotMatrixYXZ_gte` (each keeps the retail rounding: some negate before the shift, the GTE ones after), `MulMatrix`/`MulMatrix2`/`ApplyMatrixLV` issued as the same MVMVA commands, `TransposeMatrix`, `SquareRoot0`, `ratan2` (table at `0x80099638`), `RotAverage3/4`, `RotAverageNclip3/4` and `_nom`, `AverageZ3`, `NormalClip`, `RotTrans`, `RotTransSV`, `RotTransPersN`, `RotColorDpq`, `NormalColorCol`, and `DivideFT4` with its recursive subdivider and packet emitter (`RCpolyFT4A`, `func_80089910`) over the caller's `DIVPOLYGON4` work area: the card viewer draws the large card with it. The earlier `RotMatrix` was the Z-Y-X formula under the wrong name |
| LIBGS units | `sdk/libgs_unit.c` | The HMD path the town map uses: `GsMapUnit`, `GsMapCoordUnit`, `GsScanUnit`, `GsSortUnit` (primitive drivers are function pointers the game installs), the library's null and image-upload drivers, `GsGetLwUnit`/`GsGetLsUnit`/`GsGetLwsUnit` with their per-frame coordinate cache, `GsMulCoord2/3`, `GsSetRefView2`, `GsSetLightMatrix`, `GsSetFlatLight`, `GsLinkAnim`, `GsScanAnim`; `GsSortLine`/`GsSortGLine` are in `libgs.c`. `tests`: a scratch harness checked that the reference point lands on the view axis at the right distance and `ApplyMatrixLV` against 64-bit math; not yet a CTest |
| Model drivers | `overrides/model_polygon_drivers.c` | The 61 hand-written GTE routines at `0x800612C0`-`0x8006ADE8` are HMD primitive drivers, and one algorithm under switches: triangle/quad x flat/Gouraud, back-face culled (`0x0020xxxx`) or both-sided (`0x0030xxxx`), plain or tiled (`0x02xx`: each polygon wrapped in its texture-window word and a reset), a second bank that forces semi-transparency, a shared-vertex bank (`0x012x/0x013x`) fed by a pre-calculation pass at `0x80067220`, and twelve outline drivers. Record layouts, the lighting modes of `D_8009AFE4`, the color cache and the translucent second pass are described at the top of the file. Read in full for each shape and by diff for each variant; the outline drivers and most variants have not been seen running yet |
| Null page | `guest/image.c` | Retail code dereferences null pointers that land in kernel RAM on the console (`CardList_CreateSlotTextBox` clears a flag through `box->field_28` one call before that object is created; it made BUILD DECK fault). A faulting access below 64 KiB is redirected: the handler decodes the instruction's base register, points it at a mapping of guest RAM's first 64 KiB, single-steps (trap flag) and restores the register. Each site is reported once on stderr, which makes these bugs visible instead of fatal |
| Guest calls | `guest/branch_thunks.c`, `guest/image.c` | Every unit's indirect calls and jumps go through `__x86_indirect_thunk_<reg>`; a MIPS address stored in the data image resolves to the native function via the generated `Memories_FunctionMap` (or to the MIPS interpreter). Guest RAM is also non-executable, so a call that escaped the thunks faults and the handler redirects it the same way where DEP is on |
| Overrides | `overlays/boot_check.c`, `sdk/deferred.c` | The boot package's console-modification check has no source and is passed. `GsSetFlatLight` and the debug font log once and do nothing |

A native definition with a game function's name replaces it (the driver
weakens the game's symbol). Sources that still use address-based names
(`func_800434F4`) are aliased to the renamed C definition, as the PS1 link
does. `src/overlays/main_menu` is linked in because its load address
(`0x80180000`) is private.

Software GTE fix found through the map camera: MVMVA and the light-color
stage take IR1-IR3 as input and write them row by row; the inputs are now
latched first (`pc_gte` has the regression case). Before it, every
`ApplyMatrixLV` translation and every lit color was wrong in rows 2 and 3.

Pointer-sign tests: retail tells a callback from a small number by the sign,
every console address being negative. `func_80041F90`
(`display_object_projection_checks.c`) did `if (cb < 0) cb(obj, otz)` on
`DisplayObject.field_10`; host code addresses are positive, so the callback
that swaps a card to its back texture never ran and the card viewer showed the
blank front frame through the first half of its turn. Under `MEMORIES_PC` the
test is `(u32)cb >= 0x10000`. A scan for sign and top-bit tests next to
indirect calls found only this one; tests on data pointers may still exist.

Calls that rely on MIPS argument registers passing through: the matching
sources write three calls without arguments because retail leaves the
caller's `$a0`-`$a3` in place (`func_80056250` -> `func_8004CB0C`,
`func_80023D08` -> `func_8002348C`, `FreeDuel_UpdateSparkle` ->
`DisplayObject_ReleaseIfPresent`; the last confirmed from the matched
disassembly). Under `MEMORIES_PC` they pass the arguments; `make match` and
`make match-overlays` still reproduce the retail hashes. A scan for calls
with empty parentheses to functions defined with parameters found only these.

The overworld module references six resident addresses that fall inside
functions (`func_800158C8`, ...): its `alternate_*` code was linked against
another build of the executable and is dead in retail. They stay stubs.

Symbols identified while porting are recorded with their evidence in
`notes/pc-port-symbol-evidence.csv`, in the schema of
`notes/semantic-symbol-map.csv`. It is a staging file: the main map is
enforced by `tools/project/apply_semantic_names.py --check` and applying it
renames sources, so rows move there (and get applied, followed by `make
match`) as a separate step. Add a row whenever a port establishes what an
address is; say what was read and what was observed working, not just the
name.

Shared-source guards added for the host compiler (GCC 16):
`src/game/main.h` / `graphics_frame_buffer.h` (an
array of incomplete type is declared after the layout instead),
`src/psyq/stdarg.h` (compiler builtins), `src/psyq/inline_c.h` (native GTE
macros). The build also defines `_LANGUAGE_C`/`LANGUAGE_C`, which the MIPS
front end predefined, and uses `-fpermissive` for GCC 2.8.1-era pointer
conversions.

## Sharing a build

```sh
python3 tools/pc/package.py        # dist/yfm-redecomp-<date>-<commit>-{windows.zip,windows-x64.zip,linux.tar.gz}
```

Builds all four (Windows and Linux, 32-bit and 64-bit), smoke tests each,
and packs each as a folder a player unpacks
and runs: the executable, the shipped mods, the mod SDK, this build's symbol
table, an empty `game/` for their own `.bin`, and `tools/pc/release/README.txt`.
Nothing from the disc goes in. A missing disc image is reported in a message
box naming the folder to put it in. Crash and hang reports, minidumps and
menu frame dumps go to `reports/` in the user directory when the game is not
run from a checkout (`Crash_ReportDir`; `tmp/pc` in one).

The 64-bit Windows archive carries each code mod's x86_64-windows object
in place of the 32-bit one, and the same mod SDK ("Mod SDK M1" below). Where its compiler is missing (x86_64-w64-mingw32-clang 21
or later), `package.py` with no arguments skips it with a message and packs
the other two; `package.py windows-x64` stops instead.

Every archive's SDK carries the export list of each mod target
(`sdk/exports.i386.txt`, `exports.x86_64-windows.txt`, `exports.aarch64.txt`,
and `exports.txt`, the i386 one under its old name, in the 32-bit ones), so
its `build_mod.py` checks every object it builds. A game build writes only
its own target's list, with `<build>/source` (the commit, and a digest of
uncommitted changes); `package.py` builds every system it packs before it
packs any, and takes each other target's list from that target's build in
`tmp/pc` (`win32` or `game32`, `win64`, `android-arm64-v8a`) or from a
folder `--exports-from` names, only when its `source` is this build's. It
stops, naming what to build, when one is missing (before building
anything) or from another tree (after the builds). So before packing, build
the Android game once per commit (`build_game32.py --target
android-arm64-v8a --release`); where the 64-bit Windows game is skipped,
its list must come from a build of the same tree too. The release workflow builds the arm64
game in its `android` job and the 64-bit Windows game in `sdk-exports-x64`,
and hands their lists to the `package` jobs. `test_package.py` refuses an
archive whose SDK lacks one, or whose lists differ from another archive's
packed with it.

### Crash reports

The executable runs the game as its own child and stays as its monitor
(`src/pc/debug/monitor.c`), so whatever ends or freezes the game, a report
is written: `crash-<pid>.txt` or `hang-<pid>.txt` in `Crash_ReportDir`,
with a message box naming it (not when headless or scripted;
`MEMORIES_CRASH_DIALOG=0/1` decides). The two share a block of memory the
game writes and the monitor reads, so what the game knew survives however
it ended: facts (build and commit, OS or Wine version, CPU, memory, GPU and
driver, SDL video and audio drivers, every setting but the retired ones, the
applied mods, the user folder and whether it can be written to, with the
reason when not), the
runtime module last loaded, the frame and VBlank counts, and the last 128
lines of the log. The mods, state, memory card and duel model channels are
kept there even when not traced (`Log_Wanted`). The game's console output
passes through the monitor into `last-session.log` (the run before in
`previous-session.log`) and its last 200 lines into the report. The home
folder is written `~` in the monitor's part of a report.

Help > System info for bug reports shows the same facts with the build's
version (all but the settings line), puts them all on the clipboard (the X11
backend has none) and writes them to `system-info.txt` in the user folder,
for a report that has no crash behind it (`Monitor_Facts`, `menu.c`).

- A crash the game's handlers see (`crash.c`) is reported by them first,
  in the same file; the monitor adds its section after it. What they cannot
  see is the monitor's alone: a fail-fast, the out-of-memory killer, a
  stack Windows could not deliver an exception on, an unexplained exit.
  On Linux it adds `coredumpctl info` (a stack per thread) when
  systemd-coredump kept the core.
- A freeze: no VSync for `MEMORIES_WATCHDOG` + 1 seconds (5 + 1 by
  default; 30 before the first frame; never while paused, in a message
  box, or quitting). The monitor lists every thread with its registers and
  frames, taken from outside (ptrace and `/proc` on Linux, where the
  game's own watchdog in the tick handler cannot see a freeze of the tick
  itself; `GetThreadContext` on Windows) and writes a minidump on
  Windows. If frames come again the report says so; if the player closes
  the game, that too.
- Errors the game cannot go on from (an unimplemented routine, a bad
  ordering table, a MIPS overlay failure, a lost disc image) go through
  `Crash_ReportFatal` to `crash-<pid>.txt` before the exit. Windows gets
  `abort()` and the C runtime's invalid-parameter handler (logged and
  ignored, as MinGW's own did) too, and the exception code for the exit
  status of a crash.
- `MEMORIES_NO_MONITOR=1`, or a debugger, runs the game alone. On Windows a
  restart (mods window) is the monitor starting the game again; on Linux
  `execv` keeps the same process.

`MEMORIES_CRASH_TEST=<kind>@<frame>` fails on purpose
(`src/pc/debug/crash_test.c`: segv, thread, overflow, abort, fatal, kill,
hang, spin, deadlock, tickhang, slow, restart, null; and present, the segv
write inside the next present, which `crash_check.py` does not run), and
`tools/pc/crash_check.py [--windows]` runs every kind headless and checks
its report; all 13 pass on Linux and under Wine. Not yet seen on real
Windows: the message box, the minidump's size (Wine's is small), and the
job that ends the game with the monitor.

Every Linux build, the everyday one included, is the one that ships. A
program built against this machine's libraries would ask for its glibc (2.43
on Arch), so `build_game32.py` builds against Debian 11's i386 libraries, which
`tools/pc/build_linux_sysroot.py` fetches into `tmp/pc/linux-sysroot` (no root,
no container; each package is checked against the archive's SHA-256), with
SDL3 built against them into `tmp/pc/sdl-m32-portable`. Debian's 32-bit
start-up objects and libgcc are linked by name (`startfiles()`/`endfiles()`,
`-nostartfiles`), so the host's multilib files are never used or needed. The
executable asks for glibc 2.29 at most, links FreeType, fontconfig and libpng in, and needs only libc and the
32-bit GL driver from the system (and a 32-bit PulseAudio or ALSA library for
sound; SDL loads those at run time). Its SDL has X11 but not Wayland (Debian
11's is too old); it runs through XWayland, which is also the path that reaches
the real GPU (llvmpipe otherwise). The smoke frames match the old host build.

Only this build's symbol table ships, so a save state from an earlier release
will not carry over to a later one unless that release's table is added to
`symbols/` as well.

## Windows

The same driver builds `tmp/pc/game32/memories-pc.exe` on Windows 10/11 with
the SDL backend. Status (2026-09-22, Windows 11, i686 on x64): headless and
in the SDL/OpenGL window at 59.94 fps, with the menu bar, through the Konami
logo, movie, title, main menu, name entry and the opening story into the
deck (CHEST) screen. Audio output and the rest of the game are not checked
yet on Windows.

`play.bat` is the way in ("Play from a checkout" above). By hand, from any
shell with Python 3:

```sh
python tools/pc/build_game32.py       # fetches llvm-mingw, CMake, Ninja and the libraries the first time
tmp/pc/game32/memories-pc.exe
```

### From Linux

`./build-pc.sh` builds the Windows executable as well as the Linux one, so
every change is compiled for both (`MEMORIES_SKIP_WINDOWS=1` skips it). The
first run of `tools/pc/build_win32_deps.py` fetches the pinned llvm-mingw
release for Linux into `tmp/pc/llvm-mingw` (the same toolchain as on
Windows) and builds the libraries with it; `build_game32.py --target windows`
then writes `tmp/pc/win32/memories-pc.exe`, its mods and `SDL3.dll`,
beside the Linux build rather than over it. The Windows units are compiled
with `-gcodeview` and lld writes `memories-pc.pdb` beside the executable
(the release zip ships it): Visual Studio, WinDbg and profilers such as
Superluminal read symbols from a PDB, not from DWARF. Needs cmake, ninja and Wine to
run it:

```sh
./build-pc.sh run-windows               # play it under Wine (prefix tmp/pc/wine-prefix)
python3 tools/pc/smoke.py --windows     # the smoke frames, under Wine
```

The smoke frames under Wine match the Linux hashes. Wine is not Windows: it
presents through SDL's Direct3D renderer (its 32-bit OpenGL is not there),
and its clock reads leave the executable, which is how the tick came to be
serviced from `Platform_VSyncHeartbeat` (a `VSync(-1)` poll, as the movie's
wait for sectors, otherwise took ticks only by chance: 3.5 frames/s). Check
anything timing- or driver-sensitive on Windows itself. `SDL3.dll` is copied
beside the executable. Everything Windows-specific is behind `_WIN32`; the
Linux build is unchanged.

For play-testing, `tools/pc/run_debug_windows.bat` runs the game with
problem reporting on. It keeps a rolling state every 30 s
(`MEMORIES_AUTOSAVE=<seconds>`, slots `auto1`..`auto3` in
`tmp/pc/debug/states` through `MEMORIES_AUTOSAVE_DIR`; F5 states stay in the
user directory), traces in `tmp/pc/debug/trace.log` and the console in
`tmp/pc/debug/console.txt`. `tmp/pc/hang-*.txt` / `crash-*.txt` hold named
backtraces (see "Crash reports"): PE symbols have no sizes, so the build
sizes each function up to the next symbol, and addresses in a DLL are named
by module. The game's own hang watchdog runs on the clock thread
(`Win32_SetStallReporter`), so it also reports a main thread stuck in a
driver or a lock, which the tick cannot reach; a pause counts as alive.

What differs from Linux, and why:

- **Clock.** No signals: `platform/win32.c` runs a 1 kHz timer thread that
  suspends the main thread and, if it is executing code of the executable
  and does not hold SIGALRM, redirects it through an assembly trampoline
  that saves every register and the FPU/SSE state, runs the tick and returns
  to the interrupted instruction. Code outside the executable (C runtime,
  SDL, drivers) is never interrupted; a tick missed there is taken by
  `Win32_ServiceInterrupt` from `Platform_WaitVBlank`. `pc/compat/signal.h`
  maps `sigprocmask`/`pthread_sigmask` on SIGALRM to that hold flag. That
  is the interrupt clock (`MEMORIES_CLOCK=interrupt`); with the default,
  cooperative one the thread only watches for stalls, ten times a second
  ("Cooperative clock").
- **Faults.** A vectored exception handler in `image.c` does what the
  SIGSEGV/SIGTRAP handlers do (guest-call redirect, low-address fixup); the
  guest-call redirect is the second net behind the branch thunks, since it
  needs DEP. The game works without DEP; where DEP is on it is a second
  safety net. A 32-bit process follows the system's DEP policy (only 64-bit
  processes always have DEP), so under `OptIn`, the default, `--nxcompat`
  turns it on. The game does not call `SetProcessDEPPolicy` for `OptOut`
  with the game excepted: a program switching its own DEP policy is what
  virus scanners' heuristics look for (0.1.4 was flagged), and the thunks
  make it unnecessary;
  32-bit processes on 64-bit Windows can report the single step as
  `STATUS_WX86_SINGLE_STEP`. Fatal exceptions raised in the executable are
  reported by `crash.c` through `Win32_SetCrashReporter`.
- **Physical RAM mirror.** Windows already occupies `0x10000..0x200000` when
  the program starts (process parameters, locale tables, the WoW64 stack),
  so the mirror cannot be mapped; `Memories_Resolve` returns the
  `0x80000000` alias for physical RAM addresses, and the fault handler sends
  any other access there through guest RAM (each site reported once).
- **Stacks.** The game stack is at `0xB0000000`, as on every system (32-bit
  Windows loads system DLLs around `0x70000000`; the mods keep `0x90000000`). `state.c` switches stacks with
  `Memories_ContextSwitch` (`state_i386.S`; Android uses it too, since bionic
  has no ucontext functions, while Linux keeps `swapcontext`) and moves the
  TEB's stack bounds,
  `DeallocationStack` and exception chain with it, as fibers do. A guard
  page 64 KiB above the game stack's bottom, below `DeallocationStack` so
  that Windows and Wine take it for a plain guard page and not stack growth,
  turns an overflow into a report; running off the end left no stack to
  deliver the exception on, and the process just ended. A context is the
  stack pointer of a suspended switch, with the registers kept on that
  stack; unlike a ucontext, it is gone once that stack is used again. So a
  state load enters the game through a switch too (`apply`, `resume_game`),
  which takes the service context again each time: resuming the startup
  one after `apply` had run over it crashed every second load of a session
  (EBP 0 at `Memories_StateRunGame`).
- **Icon.** The window and the taskbar show the game's memory card icon,
  the one its saves carry (Yugi, frame 0 of three), decoded from the save
  header template `gSaveData_aHeaderTemplate` of the game being played
  (`src/pc/platform/save_icon.c`) and pixel-doubled to 32, 48 and 64. On
  Windows the executable carries it too: `build_game32.py` (`exe_icon`)
  makes `icon.ico` from `game/SLUS_014.11` and links it in as a resource
  through windres. Nothing of the game's is in the repository; without the
  game files or windres, the executable has no icon.
- **Link (lld, PE).** C symbols carry a leading underscore; `asm("name")`
  labels are renamed to match. No GNU linker script: pins are absolute
  symbols from `guest_symbols.s`, and the game units' COMMON symbols for
  pinned names are turned into references, since lld would prefer the
  COMMON. Section renames edit the COFF headers (`rename_coff_sections`) and
  `__start_`/`__stop_` come from `$a`/`$z` marker sections. Overrides win by
  link order (`--allow-multiple-definition`, native objects first); any
  other duplicate definition is still an error. PE cannot place sections at
  chosen addresses, so the fixed game sections are not there: save states
  work within one build but are not carried across rebuilds.
- **No empty gated-module sections (header space).** lld reserves a section
  header for every output section it has before it drops the empty ones,
  and `llvm-strip` (package.py `strip`) shrinks SizeOfHeaders to the
  sections left without moving any. clang writes an empty `.data` and `.bss`
  into every COFF object, and renamed to `ovl_<module>_*` with their `$a`/`$z`
  markers each became an output section. About 17 model shapes (two modules
  each) are enough to push the headers past a page; #475 brought 20, and
  master's 238 modules (2026-11-15) made 0x5200 bytes of headers, .text went
  to 0x6000, and the stripped exe had a hole after its 0x400 bytes of
  headers, which Windows will not load ("not a valid Win32 application",
  error 193; the PE format wants sections adjacent). So a gated module's
  empty sections are not made `ovl_*` ones
  (`rename_coff_sections(..., empty=False)`): one without variables, as
  every model module is, has no `ovl_*` sections or markers (and
  `Memories_Modules` lists no gated module). Its sources are game units too,
  so their empty `.data`/`.bss` then become `game_data$m`/`game_bss$m` with
  the rest, empty parts of game_data and game_bss that add no section.
  Every Windows link, 32- and 64-bit, fails unless its sections are adjacent
  from the headers on and its headers fit in one page (`tools/pc/pe_layout.py`
  `link_layout_problems`), so no strip can open a hole; `package.py` checks
  the stripped exe again (`pe_layout_gaps`), and `test_package.py` checks the
  archives' exes the same way.
- **Bitfield layout.** MinGW compilers lay bitfields out as MSVC does by
  default, where fields of different declared types do not share a unit:
  `GsOT_TAG` (`unsigned p:24; unsigned char num:8`) became 8 bytes and every
  LIBGS ordering table was walked with the wrong stride, so semi-transparent
  and shaded primitives were overwritten or lost (the title's lower
  gradient, the yellow selection bar). The build passes `-mno-ms-bitfields`
  to game and native units, and `libgte_extra.c` asserts the size.
- **Clock races.** Besides the fault race above, a redirect made while an
  exception is being delivered can be dropped by Windows; the tick then never
  runs. It is released wherever it shows: by the exception handler, which
  sees the redirect still marked while the registers it got are not at the
  tick's entry; by the clock thread, when the main thread's stack pointer is
  back above the slot it pushed; and by `Win32_ServiceInterrupt`, since a
  wait on the main thread is not the tick. Before this, the game froze in
  `Platform_WaitVBlank` after a few minutes of duelling. The game stack runs
  with an empty SEH chain, so the crash reporter also takes any fatal
  exception raised while the chain is empty, in a DLL too; a stack overflow
  is reported from a thread of its own, the faulting one having too little
  stack left. Crash and hang reports come with a minidump (`tmp/pc/*.dmp`,
  `lldb -c` reads it). Other threads' unhandled exceptions go through
  `SetUnhandledExceptionFilter`, and every exception nothing claimed is
  logged once per address.
- **Low accesses without a trap.** A plain 32-bit `mov` to or from a low
  address is carried out by the fault handler through guest RAM
  (`emulate_low_mov`) instead of rebase and single step: WoW64 mishandled
  the trap for `movl 0x4c(%eax),%eax` (destination = base register) in
  `func_800540B4` under the 3D Monsters mod, and the process died in the
  exception dispatcher.
- **Mods.** A code mod is the same ELF object on Windows as on Linux, loaded
  by the game's own loader (`notes/modding.md`), so there is no DLL and no
  export table. `mods.c` reads a replacement file into memory instead of
  mapping it. Both mods load under Wine; they have not been run in a duel
  on Windows yet.
- **Tests.** On MinGW every CMake test links `-static`: otherwise a 32-bit
  test loads whichever `libwinpthread-1.dll` PATH finds first, often a
  64-bit one, and fails to start with 0xc000007b. Run them with a native
  Windows `ctest`; an MSYS one mangles the test paths.
- **rename.** Windows' `rename` does not replace an existing file; states,
  settings, controls and memory cards save through `MoveFileEx`
  (`pc/compat/posix.h`).
- **Narrow returns.** clang leaves the upper bits of a `char`/`short` return
  undefined, which GCC happens to fill. Two matching definitions are read
  wider by callers (`Ai_GetHandSize`, `MemCard_FindLoadedEntry`; an IR
  comparison of declared and defined return types over all game units found
  only these), and `src/pc/overrides/narrow_returns.c` returns full words for
  both. Before it, the opponent's turn in a duel ran off guest RAM.
- **Libraries.** fontconfig is replaced by fonts from `%WINDIR%\Fonts`
  (`Win32_FontPath`), iconv by code page 932, and the few POSIX calls by
  `pc/compat/posix.h` and `pc/compat/mman.h`.

### 64-bit Windows (milestones X1-X3)

```sh
python tools/pc/build_win32_deps.py --arch x86_64   # once; build_game32.py does it too
python tools/pc/build_game32.py --target windows-x64  # tmp/pc/win64/memories-pc.exe
```

A native x86-64 executable from the same sources, with the guest at its
fixed addresses and 32-bit guest pointers. It boots through the logos and the movie
to the title, the main menu and Options, and the smoke fixtures `title`,
`main-menu-cursor`, `main-menu-widescreen` and `options` give the 32-bit
hashes (PGXP and HD off, as the fixtures run). What makes it work:

- **Guest pointers stay 4 bytes.** The game's stored pointers are clang's
  `__ptr32 __uptr` through `G32` (`src/port_ptr.h`, "Guest-width pointers"
  above), with `-fms-extensions`; `CALL32` casts before a call through one.
  Casts that make a pointer from a signed int or walk a guest table carry
  `G32` as well; `python tools/pc/check_x64_casts.py` finds the ones that
  do not (two minutes; `--fix` edits them). It also reports `(T *)(i +
  sizeof(x))` with a signed 32-bit `i` ("widened"): the sum is 64-bit
  unsigned, so it is not a signed cast, but `i` is sign-extended into it.
  It found two, fixed by hand with the offset kept 32 bits wide. The bolt
  effect's vertex step (`func_8014FABC`, `bolt_vertices.c`) took its buffer,
  guest RAM at 0x80103800, out to 0xFFFFFFFF801xxxxx: this build crashed as
  Dark Hole (effect 17) or Spellbinding Circle (effect 13) resolved (the
  `dark-hole` and `spellbinding` replays; v0.2.0 shipped no 64-bit build).
  Build Deck's `BuildDeck_AddCard` did it to its record, which is port data
  in the image: harmless at 0x40000000, but arm64's game library is at
  0xC0000000, and there the first card added to the deck crashed the game
  (the `build-deck-add` replay keeps the path in step on both widths).
- **Toolchain.** `x86_64-w64-mingw32-clang`, clang 21 or later: the build
  first runs `tools/pc/x64_compiler_gate.c`, which refuses clang 12's
  silent miscompile of `__ptr32` function-pointer arrays. `-fno-jump-tables`.
  `src/pc/compat/ptr32.h` is included first into every unit: mingw's
  `_mingw.h` defines `__ptr32` as nothing, and Psy-Q's `size_t` must be
  the host's.
- **Everything the game can reach is below 4 GB.** The image is linked at
  0x40000000 without ASLR (`--disable-dynamicbase
  --disable-high-entropy-va`): native function addresses go into 4-byte
  guest slots, and game code reaches the pinned variables RIP-relative
  within 2 GB. Guest RAM, its mirrors, the scratchpad, the game stack
  (0xB0000000) and the arenas keep their 32-bit addresses. The game stops
  with a message if Windows ever loads it above 4 GB. The regions mapped
  after guest RAM (arenas, the interpreter's and the game's stacks) are
  reserved right after it: a 64-bit GL driver and audio also load below
  4 GB, and once took the game stack's range. `MEMORIES_X64_MAP_REPORT=1`
  prints the image base; 320 headless launches all mapped, and windowed runs
  with GL and audio give the fixture frames (2026-09-30).
- **Host memory the game is handed is low too.** A block the port
  allocates and gives the game, or that native code returns to it as a
  pointer, comes from `Memories_LowAlloc`/`Memories_LowFree`
  (`src/pc/guest/low_memory.h`): a first-fit allocator over 16 MiB at the
  fixed address `0x9E000000` (after the compiled text's region at
  `0x9C000000`, below the interpreter's stack at `0x9FF00000`), held from
  `Memories_GuestMap` like the other regions and mapped on first use. Its
  users: the kanji ROM glyphs `Krom2RawAdd2` returns to the credits, the
  compiled text when its own region cannot be had or is full (on 32-bit it
  stays on the heap as before), and a mod's card names and texts, guardian
  star names and duelist names. On 32-bit the two are `malloc` and `free`.
  New code that hands the game a host block uses them; host-only memory
  stays on the heap.
- **Arch code.** One branch thunk (`__x86_indirect_thunk_r11`, the only
  one clang's x86-64 retpoline uses), `state_x86_64.S` (VSync entry and
  the game-stack switch, TEB bounds through `%gs`), `setjmp_x86_64.S`
  (the Win64 state does not fit the game's 48-byte `jmp_buf`: it goes in a
  host slot keyed by the buffer), and the fault handler's `Rip`/REX decoding
  for the null-page fix-up, which also takes clang's load through a G32
  pointer, `disp32(,%reg)` with no base register. A fatal fault in the
  game's code, or a call to where nothing is (a non-canonical target faults
  as a #GP in the branch thunk, reported at `0xFFFFFFFF`), is noted on
  stderr ("fault at rip ... (r11 ...)", r11 being where a call through the
  thunk went). x86-64 code keeps no frame chain, so the 64-bit crash and
  hang reports list the callers from the unwind tables, named as on 32-bit
  (`Win32_UnwindCallers` in win32.c), with whole 64-bit addresses and a
  `RIP RSP RBP` registers line; their `executable` fact says
  `64-bit (x86-64)`.
- **What G32 on declarations does not cover.** A local that receives a
  guest table whole (`func_8004EB00` copies four model handlers from
  `D_800114E8` as one 16-byte block) is `T (*G32 name[N])(...)`, called
  through `CALL32`; the port's own `extern` declarations of pinned guest
  globals (`libgs.c`'s `D_800E9D98`) carry G32 as the game's headers do; a
  guest struct the port reads through a cast (`GsDrawOt`'s GsOT tag) reads
  `T *G32`. `check_x64_casts.py` scans `src/pc/sdk` and `src/pc/platform`
  for the last kind as well as the game.
- **Truncation check.** `MEMORIES_X64_HIGH_HEAP=1` reserves every free range
  below 4 GB and fills the process heap's low segments, so host memory comes
  from above 4 GB; a host pointer stored into a guest slot then faults, and
  is reported as "truncated host pointer". The title, the menus and a duel
  run with it clean.

**X2 (2026-10-03): the game plays as on 32-bit.** Replays recorded on the
32-bit build with every mod off (`tests/pc/replays`: `python
tools/pc/replay.py run tests/pc/replays --executable
tmp/pc/win64/memories-pc.exe`) play on the 64-bit build with every frame
hash the same, plainly and with `MEMORIES_X64_HIGH_HEAP=1` (the same command
with `--env MEMORIES_X64_HIGH_HEAP=1`: a replay's game never sees the
caller's own MEMORIES_* variables): boot to the first story duel; a whole duel
against Simon Muran with a fusion, Raigeki, Forest, Red Medicine and 3D
battles (each attacker's MODEL variant module run by the MIPS interpreter,
`MEMORIES_TRACE=model`) through the result to Free Duel, also with
`MEMORIES_DUEL_EFFECTS=interpreter`; the credits from the save prompt to the
end of the roll, also with `MEMORIES_CREDITS=interpreter`; the title menu,
Options, Build Deck, the Library, Password, the map and Free Duel. On the
way, `func_80051350` (the 3D camera's nearness test) stopped reading two
locals through pointers that only the console's stack frame lines up: both
port builds had read other words there, and a credits scene's camera
drifted.

**X3 (2026-10-03): states, the crash monitor, data mods, a package.**

- **Save states.** The 64-bit game saves and loads its own states: the
  32-bit format, with an entry of nine 64-bit registers and xmm6-xmm15
  (Win64 keeps them across a call), and a `jump-slots` chunk for the host
  slot that holds the game's `jmp_buf` (on 32-bit it lies in guest RAM).
  A state saved, then loaded in a new process and played with the same
  presses, draws the same 2000 frames on the campaign map (twice) and in
  the opening movie (`tools/pc/test_state_resume.py --executable
  tmp/pc/win64/memories-pc.exe`), as on 32-bit; the replays
  `state-load-rng` and `state-load-cpu` pass on 64-bit. The VSync a loaded
  state resumes in returns what it returned in the game that saved it
  (`resume_value`) on both widths.
- **No state crosses the widths.** A state holds the game's native stack
  (the frames of `run_game`, `Main_Init`, `Main_Loop`, `Main_AdvanceFrame`,
  `Graphics_SyncFrame` and, during a fade or a load, more: compiled for one
  width), the game objects' variables as one build lays them out
  (`game_dat` is 0x2B44 bytes at 0x023A3000 on 32-bit and 0x3144 at
  0x421A5000 on 64-bit, in the builds of 2026-10-03) and its subsystems' native fields. Either game
  refuses the other's states by name ("saved by the 32-bit game, and this
  one is 64-bit"), told by the size of the `entry` chunk (20 bytes on
  32-bit). Carrying a state across needs a format without native frames
  or layouts: a milestone of its own. (The game's own saves,
  `saves/slotNN.sav`, are the game's data; that the other width loads them
  is expected but not yet checked.) The width check comes before the mods check, so
  the mods refusal ("uses different mods...") is only ever between two
  states of one width, whose code mods are the same.
- **Mods.** At X3 the 64-bit build carried the data mods only
  (`build_mods(code=False)`, `MEMORIES_NO_CODE_MODS`; code mods came with
  M1 below). The data mod loader is the 32-bit one, and what
  was run on 64-bit draws as there: cards and a texture pack (the gate
  replay below), a booster pack (state-load-rng's test mod), and the
  baseline release's data examples load without a note (`check_mod_abi`
  below). Fusions and the other tables, guardian stars, duelists, limits,
  audio, translations and disc patches load the same way but have no
  64-bit frame check yet; star and duelist names come from the low memory
  region (X2), which no mod has exercised there.
  A replay recorded on 32-bit with two data mods on (the card-pack example
  with its two cards in the deck, and a texture pack of the screens'
  sheets with every color turned, made from the disc at play time) plays
  on 64-bit with all 1145 frame hashes the same, also with
  `MEMORIES_X64_HIGH_HEAP=1`: `tests/pc/replays/x64-data-mods`, whose
  `mods.py` makes the two mods in the play's folder (`tools/pc/replay.py`
  gives the game `MEMORIES_MODS_DIR`).
- **Crash monitor.** On, as on 32-bit: the second copy of the game with the
  shared block. A thread's callers come from the unwind tables through
  dbghelp's `StackWalk64` on the game's process. `crash_check.py --windows
  --executable tmp/pc/win64/memories-pc.exe`: all 13 kinds end in their
  reports.
- **Package.** `python tools/pc/package.py windows-x64` makes
  `dist/yfm-redecomp-<version>-windows-x64.zip` (its folder
  `yfm-redecomp-<version>-x64`) beside the 32-bit `-windows.zip` (the
  default now packs all three); since M1 below it carries the code mods'
  x86_64-windows objects and the SDK, and `test_package.py` checks the
  x86-64 executable and that each archive's mods have their own target's
  objects.

### Shipping the 64-bit Windows game

The release workflow now builds it beside the 32-bit one
(`.github/workflows/pc-release.yml`, `notes/pc-release.md`):

- **The package job** has a third matrix entry, `windows-x64`, on
  `windows-2022`. It packs `-windows-x64.zip` through `package.py
  windows-x64` (the same `--skip-smoke` as the others: a runner has no
  disc), with a cache of its own for `tmp/pc/tools` (llvm-mingw, where
  `fetch_tools` puts it) and `tmp/pc/win64-deps` (the same downloads built
  for x86_64). Its SDK takes the Windows guest pass (`sdk-guest-ir`) and the
  x86_64-windows export list from `sdk-exports-x64`'s artifact
  (`tmp/sdk-exports/win64`). The FM Editor is built in the 32-bit Windows
  entry only (it is one program for both games), and VirusTotal runs in
  both, on each archive's own `memories-pc.exe`: same file name, another
  program. Each job uploads only its own archive
  (`yfm-redecomp-*-<system>.zip`), the editor's going with the 32-bit
  Windows one.
- **The 64-bit export job** (`sdk-exports-x64`) builds the game and then
  runs the checks of it that need no disc: `check_x64_casts.py`,
  `check_layouts.py --target x86_64-windows`, `test_object_loader.py
  --target windows-x64` and `test_mods_lifecycle.py --target windows-x64`.
  The PC workflow (`pc-build.yml`, `core-windows`) runs the two loader
  tests too, with `build_win32_deps.py --arch x86_64` for their libraries.
- **The draft release** takes every `yfm-redecomp-*` artifact
  (`download-artifact` with a pattern and `merge-multiple`), so
  `-windows-x64.zip` is attached beside `-windows.zip` with no change there.
- **The two archives' top folders differ** (`yfm-redecomp-<version>` and
  `-x64`), so unpacking one does not touch the other's folder. Copying one
  into the other's mixes them (the files of the same name from the copy,
  the rest from both), but a code mod's objects, named per width, just sit
  side by side; what fails is the exe with the other width's `SDL3.dll`
  (`0xc000007b`). Keep each in its own folder.

### 64-bit Linux

```sh
python3 tools/pc/build_game32.py --target linux-x64   # tmp/pc/linux64/memories-pc
python3 tools/pc/smoke.py --linux-x64                 # its pictures, mod loader and mods; needs a disc
```

The same model as the 64-bit Windows game: 4-byte stored pointers through
`G32`, guest memory at the PlayStation's addresses, the x86-64 assembly (which
has a System V half for this target) and the cooperative clock only. It needs
clang 21 or later (GCC has no `__ptr32`; the build checks the compiler first)
with `llvm-objcopy` and its siblings: the ones on PATH, or the official LLVM
21.1.8 archive, 2 GB, fetched the first time.
Its libraries are Debian 11's amd64 ones, fetched the first time into
`tmp/pc/linux64-sysroot` with SDL3 built against them
(`build_linux_sysroot.py --arch amd64`), as the 32-bit game's are. So it runs on
other people's Linux: it asks only for glibc 2.29 or later and the system's
`libGL.so.1`, and for no 32-bit library. Releases carry it as
`-linux-x64.tar.gz` (`package.py linux-x64`).

**Wrong pointer types are errors** under `src/pc` (not in the decompiled
game) in the Linux x64, Android arm64 and macOS builds:
`-Werror=incompatible-pointer-types -Werror=int-conversion`
(`pointer_checked` in `build_config.py`). `unsigned *` for `size_t *` is
harmless on 32 bits and writes past the variable on 64. llvm-mingw's clang
(23) refuses it by default, clang 21 only warns, and `-w` silences the
`-Werror=` as well, so these units are built without `-w`.

What differs from 64-bit Windows:

- **Addresses.** The game's sections are at the 32-bit Linux game's fixed
  addresses (0x01000000 and up) and the port's from 0x08000000. Code is
  compiled `-fpie` and linked `-no-pie`: RIP-relative addresses reach guest
  RAM at 0x80000000 from there, where the signed 32-bit ones of `-fno-pie` do
  not (the link fails with "relocation truncated"). Code mods are compiled the
  same way, for the same reason.
- **Faults.** A null-pointer access of the game is moved to kernel RAM by
  changing the register and running the one instruction with the trap flag
  (`on_fault`, `on_step64` in `image.c`); the view of low RAM it goes to is
  mapped with `MAP_32BIT`, since the address must fit a 4-byte pointer.
- **Save states** name their system "Linux x64": they hold x86-64 stack
  frames, so a 32-bit state does not load here, nor the other way round.
- **Code mods** are `<library>.x86_64-linux.o`, built by
  `build_mod.py` with the others. A code mod made before this target has no
  such object: it stays off, with the reason beside it in Game > Mods. Data
  mods and Lua scripts work as they are.

**Mod SDK M1 (2026-10-05): code mods on 64-bit Windows.** A code mod is an
object per target (`notes/modding.md`, "Code mods"): `build_mod.py` builds
`<library>.o` (i386, unchanged), `<library>.x86_64-windows.o` and
`<library>.aarch64.o`, and this game loads the second.

- **Loader.** `object_loader.c` reads ELF64 x86-64 relocatables (RELA;
  64, PC32, PLT32, 32, 32S, PC64 and GOTPCREL(X)), with a veneer
  (`jmp *[rip]`) for a call to a host function out of reach, the C
  runtime's DLL far above 4 GB, and a GOT entry per symbol. An object must
  carry `.memories.abi` naming `x86_64-windows`: x86-64 objects of the
  Windows and the Linux ABI look alike. The i386 path and its hash are as
  they were.
- **Where mods go.** Below 4 GB with bit 30 set, so that a mod's function
  fits a 4-byte guest slot and takes the branch thunks' fast path, as the
  game's own: `image.c` holds 128 MiB from the first 64 KiB after the
  executable's image (`Memories_ModCodeRange`; 0x42390000 in the build
  of 2026-10-05), and each image takes its piece through `compat/mman.h`'s `mmap`.
- **Hooks** are the same 6 + 2 bytes: `jmp *[rip+disp32]` to the slot in
  the image (every game unit already had the padding). `mod_libc.c` lends
  `___chkstk_ms` and `__x86_indirect_thunk_r11` there; the mods' rand seed
  is a `uint32_t` (the `mod-rng` chunk's 4 bytes).
- **map_fixed** goes through `compat/mman.h`'s `mmap`: the plain
  `VirtualAlloc` over the range `Memories_GuestMap` holds for the mod arenas
  (0x90000000) failed, so 3D Monsters had no arenas there.
- **The shipped mods** had declared `D_800E9D90`, `D_800E9D98` and
  `D_800E9DB0` themselves without `G32` (3D Monsters, Hand Camera, Yamyi
  Mods): built for x86-64 they would have read 8-byte entries out of
  4-byte tables. They include the game's headers now, and
  `src/pc/mods/prelude64.h`, force-included into every 64-bit unit, makes
  such a declaration a compile error.
- **Gate.** One replay per shipped mod, each alone, recorded on 32-bit
  (`tests/pc/replays/mod-3d-monsters`, `-3d-monsters-card-art`,
  `-hand-camera`, `-ai-hard-mode`, `-yamyi-mods`), plays frame for frame
  on this build, also with `MEMORIES_X64_HIGH_HEAP=1`; no float
  difference between the i386 mods' x87 code and the x86-64 build's SSE
  showed. The Yamyi Mods drop panel is drawn by the host over the picture,
  which the frame hashes do not cover.
- **Crashes.** A fault in a mod's code is named in the report as on
  32-bit (`crasher:crasher_fault_here+0x0`, a scratch mod faulting in its
  frame hook, with the game's callers below it). Mod code has no unwind
  tables, so above a mod function that keeps a frame of its own the
  callers may be lost: M3.
- **Not yet:** a host pointer a mod stores into a guest slot is cut to 32
  bits without a warning (`malloc` may be above 4 GB; the shipped mods pass
  the replays with `MEMORIES_X64_HIGH_HEAP=1`): M3.

Still off in the 64-bit build: the interrupt clock (the cooperative one is
the default anyway); a state from the other width.

**Mod SDK M2 (2026-10-09): code mods on arm64 (Android).** The arm64 game
loads each code mod's `<library>.aarch64.o`.

- **Loader.** `object_loader.c` takes AArch64 RELA relocations (ABS64/32,
  PREL64/32, ADR_PREL_LO21, ADR_PREL_PG_HI21(_NC), ADD_ABS_LO12_NC,
  LDST8-128_ABS_LO12_NC, CALL26/JUMP26, CONDBR19, TSTBR14 and the GOT
  pair), with a veneer (`ldr x16, 8; br x16`) for a branch to a host
  function beyond 128 MB (bionic) and a cache flush once the code is in
  place. clang's weak `__llvm_slsblr_thunk_xN` copies are bound to the
  game's own; `mod_libc.c` lends them. Mod code goes in the 64 MiB after
  the game's reservation (0xC4000000 with `libgame.so` at 0xC0000000:
  below 4 GB, bit 30 set).
- **Hooks.** Game units get `-fpatchable-function-entry=4,3`: the three
  nops before an entry become `adrp x16, slot; ldr x16, [x16, :lo12:slot];
  br x16`, the entry toggles between `nop` and `b .-12`, each write
  followed by cache maintenance. Where the system refuses to make the text
  writable (EACCES, an app's SELinux execmod), it is copied once into
  anonymous memory moved over the same range (`mremap`) and patched there;
  stderr (logcat) says which (`memories-pc: hooks: ...`). In that case the
  range is no longer file-backed: a system tombstone names no `libgame.so`
  for frames there.
  `MEMORIES_TEST_ANON_TEXT=1`, read only by builds that are not releases
  (`MEMORIES_TEST_HOOKS`), takes the first write in place as refused, so
  the copy is tried where the write would be allowed;
  `test_mods_lifecycle.py --target android-arm64` runs the hooks test on
  the adb device both ways.
- **Pages.** An AArch64 kernel may run 4, 16 or 64 KiB pages (Android 15
  phones can run 16 KiB ones). The loader lays an aarch64 image out on the
  system's page, 16 KiB at least, so the code's `mprotect` covers the code
  alone and an image (and its hash in save states) is the same on 4 KiB
  and 16 KiB phones; the hooks take the page for `mprotect` and the
  anonymous copy from `sysconf(_SC_PAGESIZE)`. The x86 targets keep 4 KiB.
  A game whose mod range could not be held loads no code mod (rather than
  one somewhere it may not be reachable from a 4-byte slot), and a failed
  anonymous copy is unmapped and not tried again.
- **ptr32.** Every mod unit goes through `ptr32_stores.py`, as the game's
  (NDK r29's clang still has the narrow-store bug; AI Hard Mode had one
  such write).
- **In the app.** Mods are turned on and off in the Mods panel (Game >
  Mods drawn inside the window). Each
  code mod that starts says so on stderr (`memories-pc: mods: ID loaded
  its code`).
- **Gate (emulator `api35x64`, arm64 code through libndk_translation).**
  The five per-mod replays play frame for frame through `device_run.py`,
  with the text patched in place and in the anonymous copy, as do the
  mods-off replays; in the app (the four code mods set on in
  `settings.txt`), 3D models, the hand camera, the CPU's turns
  with AI Hard Mode and Yamyi Mods on, and no SELinux denial but liblog's
  `/dev/pmsg0` getattr (there with mods off too). The emulator checks
  neither a real core's instruction cache nor a phone vendor's policy: the
  phone check is the release gate.

## Android

**Status (2026-10-04):** the app is **arm64-v8a** ("Android arm64" below:
the target, its memory layout and the phone tests). Since 2026-10-16 its
game is the translated build, with no fixed host address ("The app's game
is the translated one" there); the loader and save-state text below is the
fixed game's (`--android-memory fixed`, and `android-x86`). `android-x86`, the
target M1-M4 were made on with the emulator images, still builds as a
development check of the shared code, but no APK is made for it and it is
neither run nor shipped. The 32-bit ARM target (`armeabi-v7a`, M2) was
removed, and with it the 32-bit-kernel and 32-bit-userspace limits below;
`--target android-armeabi-v7a` is refused. What follows is the record of
M1-M4: the shared pieces (loader, disc picker, touch controls, lifecycle,
dimmed rows, APK packaging) are the arm64 app's too.

Milestone M1 (2026-09-28): the same code as Windows and Linux, built for
Android x86 (32-bit), boots on the API 30 x86 emulator through the intro
(Konami logo, the opening movie) to the title screen, and on to the main menu
and New Game's name entry. Milestone M2 (2026-09-29), 32-bit ARM, is not kept
(Status above). Milestone M3 (2026-09-29): playable. The disc image comes in through the
system's file picker, touch controls are drawn with the game's own button
pictures, taps shorter than a frame count, the app pauses in the
background, Back asks before quitting, save states survive a relaunch (the
game is loaded at its link address), and the desktop-only menu rows are
dimmed. M4 (2026-09-29) was started and then paused: **the Android port
waits for the 64-bit (relocatable guest) work**, and picks up from the state
in "M4, where it stopped" below. Android TV is out of scope. The design and
the probe behind it are in
`tmp/research/android_feasibility.md` (not in the repository); this section
is what exists.

**Supported (M1-M4, 32-bit):** a 64-bit kernel that ran 32-bit apps; not
the arm64 app's limit, which needs a 64-bit kernel and runs on arm64-only
phones too ("Android arm64").

### Build, install, run

Needs the Android SDK with the NDK (r29 tested), a platform (android-35;
`package_android.py` stops below android-34, as the manifest's
`configChanges` names `grammaticalGender`) and build-tools (35), a JDK (17
or later: `javac`, `keytool`), cmake and ninja.
Nothing else: no Gradle, no Android Studio.

```sh
export ANDROID_SDK_ROOT=/path/to/sdk          # the NDK: newest under sdk/ndk, or ANDROID_NDK_ROOT
python3 tools/pc/build_game32.py --target android-x86
# -> tmp/pc/android-x86/libgame.so, libmain.so and tmp/pc/android-x86/memories-x86.apk
adb install -r tmp/pc/android-x86/memories-x86.apk
```

- `tools/pc/build_android_deps.py <abi>` (run by the build the first time)
  builds SDL3 (shared), libpng and FreeType (static) with the NDK from the
  same pinned archives as the Linux and Windows builds, into
  `tmp/pc/android-deps/<abi>`, and keeps SDL's Java shell (`org.libsdl.app`)
  from the same SDL release. zlib is the system's. libpng has its NEON row
  filters and palette expansion on arm64-v8a; `<abi>/.complete` names how
  the folder was built, and one built otherwise (before 30 October 2026,
  without NEON) is built again.
- `build_game32.py --target android-<abi>` compiles every unit with NDK clang
  for the ABI at API 24, `-fPIC`, and links the game as the shared object
  `libgame.so` (`-Bsymbolic`, `--no-undefined`; pins `HIDDEN`, no fixed
  sections, as on Windows) at a fixed base, `0x08000000` (`--image-base`;
  the build checks that its load span fits the `0x04000000` the loader
  reserves; it was `0x02000000` until the image outgrew it). `libmain.so`, the library SDL's Java shell loads, is only a
  loader (`src/pc/platform/android_loader.c`): it reserves that range and
  loads `libgame.so` into it with
  `android_dlopen_ext(ANDROID_DLEXT_RESERVED_ADDRESS)`, so the load bias is
  0 on every launch, then runs `Memories_AndroidMain` (android.c); when the
  port's `main` returns, the process ends with it. If the range cannot be
  had, the game loads where the system puts it and keeps save states for
  that launch only. `tools/pc/package_android.py` then compiles SDL's Java
  and the port's own (`src/pc/platform/android/*.java`) with `javac` against the SDK's `android.jar`, dexes it with `d8`, links
  the manifest with `aapt2`, adds `lib/<abi>/libmain.so`, `libgame.so` and
  `libSDL3.so` and the build's `buildid`, `commit` and symbol table as
  assets (`assets/build/`), and aligns and signs the APK (`zipalign`,
  `apksigner`) with a debug key it creates under
  `tmp/pc/android-deps/debug.keystore` (never in the repository), or, with
  `MEMORIES_ANDROID_KEYSTORE` and its password set, with that release key.
  It prints the signer's certificate (DN, SHA-256) and verifies the APK
  (`apksigner verify`).
  The variables, the release key (held by Unchiga, in the repository's
  secrets; releases are signed only by CI) and `package.py android-arm64`
  (`dist/yfm-redecomp-<version>-android-arm64.apk`, release key only) are
  in [PC release](pc-release.md), "Android signing". `versionCode` and
  `versionName` come from the build's version (pc-release.md, "Version":
  `v0.3.0-preview.1` is 30041, `0.3.0-preview.1`). The release APK does not
  install over a debug-signed one (`INSTALL_FAILED_UPDATE_INCOMPATIBLE`):
  uninstall the test app once first, which deletes its files (disc copy,
  saves). The
  package is `org.yfmredecomp.game`; the activity is SDL's own
  `SDLActivity`. Our own Java is each `src/pc/platform/android/*.java`,
  compiled with SDL's.
- **Icon.** `src/pc/platform/android/res`, which `aapt2` compiles into the APK.
  `tools/pc/android/make_icon.py <picture>` makes its files from one square
  picture, whose subject has to stay in the middle 60 percent: Android 8 and
  later show the middle two thirds, cut to the phone's shape.
  The app's is Simon Muran's portrait from the HD pack (Unchiga, X@nder), made
  with `--portrait portraits-01-simon-muran.png`, which cuts the frame off.
- `--target android-armeabi-v7a` is refused: 32-bit ARM was removed.

**The disc image.** On the first run the game finds no image and shows its
welcome box; "Choose disc image..." opens the system's document picker
(the Storage Access Framework), so the image can be anywhere the phone
reaches (Downloads, an SD card, a cloud drive), with no adb and no root.
Any document is offered (the system knows no type for a `.bin`); the chosen
one is checked where it is (`SLUS_014.11` on a raw image, as `game_files.c`
checks) before anything is copied, and a file that is not the disc gets the
desktop's "Unable to use this ROM" and the welcome box again. Another
region's disc is named in that refusal ("This is the European disc (English,
SLES-03947). The game needs the USA disc, SLUS-01411."), by the executable in
its ISO root (`GameFiles_OtherRegion`). A good image
is copied into the app's external files folder, `game/rpg-yfm.bin` under
`/sdcard/Android/data/org.yfmredecomp.game/files/`, since the right to read
a picked document does not outlast the app, and is remembered as on the
desktop. A box shows the check and then the copy, "Copying the disc image
into the game's folder: N of 493 MB" over a bar (`DiscPicker.progress`,
every 8 MB), where the screen used to stay black and silent for the whole
copy. Only raw `.bin` images: `game_files.c` reads nothing else (no `.cue`,
`.iso` or `.chd`). The Android TV images have no document picker (the
intent resolves to a stub that returns at once, and the welcome box comes
back): there the image has to be put in place by other means.

The picker is our own activity, `DiscPicker.java`
(`org.yfmredecomp.game.DiscPicker`), not SDL's file dialog. SDL's keeps what
it waits for in statics of the game's process (`SDLActivity.mFileDialogState`
and the native callback): when the system ended that process while the
picker was in front, which a phone short of memory does (the game's process
is then a background one, `oom_score_adj` 700 on the emulator), the
player's choice came back to a new process that did not wait for it, and
was dropped without a word: the welcome again, as if nothing had been
chosen. `DiscPicker` runs in a task of its own (SDLActivity is
`singleInstance`; its own `taskAffinity`, so that starting it afresh with
`FLAG_ACTIVITY_CLEAR_TASK` clears only its task; kept out of the recent
apps), asks for the document with `ACTION_OPEN_DOCUMENT`, takes a lasting
read right (`takePersistableUriPermission`) and writes the answer to
`disc-pick.txt` in the internal files folder before it ends: "chosen",
"cancelled" or "failed" and the pick's id (the Intent's `id` extra), then
the URI or the reason. The system keeps an activity's pending result across
the end of its process and gives it to the activity it makes again, so the
answer is written either way. `DiscPicker` ended without an answer (its
task closed, a free-form window shut, a newer picker clearing it) answers
"cancelled" from `onDestroy`: where the game's activity never left the
screen (a free-form window, split screen), nothing else would tell the game
the picker is gone, and it waited on a black screen.
`Platform_SelectDisc` waits for the answer to its own pick (an answer under
another id, from a picker a newer one cleared, is dropped) while the game's
activity is away (SDL's event pump holds the thread while it is in the
background), and reads an answer that is there when it starts: one the last
process did not live to read, taken up at once, without the welcome, if it
is at most 15 minutes old (an older one is a choice made long ago, not
taken unasked). The game's activity back in front without an answer (the
player came back from the recent apps or the launcher instead) is the
picker given up, and the welcome comes again; SDL gives
`SDL_EVENT_DID_ENTER_BACKGROUND`/`FOREGROUND` to an event watch only
(`SDL_AddEventWatch`), never to the queue, so a loop that polls for them
never sees them. Backing out of the picker is not an error; a picker that
gave back no document says so in a box (a plain sentence; the exception
goes to the log), and every answer is in the log (`disc picker: result
...` from the activity, `no disc image chosen`, `the picker gave no
document`, `an answer to an earlier pick`).
The copy goes through `game/rpg-yfm.bin.tmp`, removed at the start and
again before the copy if a copy cut short left one (it no longer counts
against the free-space check), and is renamed only when it is whole: the
document's length when its provider gives one, else at least the length the
image's own volume descriptor gives (its sectors times 2352). The lasting
read right is given back after the copy, whichever way it went; one a copy
cut short left (the process ended during it) goes at the next start, where
every lasting read right but that of the answer being taken up is given
back (`DiscPicker.releaseAll`), and a start that finds the copy in place
drops a leftover answer and gives back them all.

The game's message boxes on Android (this welcome, the error boxes of
`Platform_ShowError` and the start-up report's) are the system's own alert,
`MessageBox.java` through `Android_ShowMessageBox` (android.c), not SDL's.
SDL's box (`SDLActivity.messageboxCreateAndShow`) puts the buttons under the
message with nothing to scroll, so a message taller than the screen pushes
them out of the dialog: in landscape with the system's font size turned up,
the welcome showed its text and no button to press. The alert scrolls the
message and keeps its buttons on a bar under it. The button the return key
presses (with none, the first other one) goes on the right, the escape key's
beside it, a third at the far left;
a box with more than three buttons, or a build without the class, gets SDL's.
`android_loader.c`'s box (the game library would not load) stays SDL's: it
comes before this game's code is there.

The external files folder has to be there before the game starts:
`Memories_AndroidMain` makes it, asking Java's `getExternalFilesDir` again
(through JNI: `SDL_GetAndroidExternalStoragePath` keeps its first answer)
for up to 10 s while it cannot (while the shared storage is not mounted
Java gives no folder, `adb shell sm unmount "emulated;0"` shows it; just as
it mounts, Java may give the folder while mkdir here says "File exists" and
stat may not see it yet). Under scoped storage (Android 11 on) the app
cannot make its `Android/data/<package>` folder itself: the system makes
it, and puts its owner right, when Java asks (a folder a file manager made
there first, even with no access for the app, is the app's after the first
ask on Android 15); when it cannot, Java gives no folder, as while the
storage is not mounted. Otherwise it says "The game could not use its storage
folder", what a player can try (restart the phone, delete a leftover
`Android/data/org.yfmredecomp.game`, clear the app's storage, reinstall;
the message says that deleting the folder and reinstalling remove the saves),
and what is there of the folder (each of `files`, the package folder and
`Android/data`: there with its owner and mode, or stat's reason; the
Android version and the app's user), and quits, unless the internal
`environment.txt` names a `MEMORIES_USER_DIR` (testing).
Android has no fallback folder (the desktop's `./saves`, which on Android is
no folder the app can write): the disc image and the saves would be split
between two places. A copy of the picked image that cannot make `game/`
says so too, with mkdir's reason, and the welcome box comes back.

Testing aids: `environment.txt`, `NAME=value` per line, in the external
files folder (or, for a debuggable build, the internal one, which `run-as`
reaches on an image without root) sets environment variables before the
port starts (the app has no environment of its own): `MEMORIES_TRACE`,
`MEMORIES_INPUT` (scripted pad), `MEMORIES_DUMP_FRAME`, and so on. In a
build without `--release` (test hooks), `MEMORIES_TEST_HOLD_GUEST=1` holds
guest RAM's first 2 MiB (0x80000000) before the game maps it, as a phone's
Java runtime does, and `MEMORIES_TEST_OLD_KERNEL=1` makes the fixed game's
own mappings behave as on a kernel before 4.17 ("Android arm64", "The app's
game is the translated one" and "Kernels before 4.17"); both are off unless
set. The
game's load address and load bias are logged at start (`adb logcat -s
memories`); with bias 0 a crash's addresses are the build's own, for
`llvm-symbolizer --obj=libgame.so` (the translated arm64 game is linked at
0: its offset from the logged load address). On an emulator image with root the disc
can also be pushed straight into the game folder:

```sh
adb root
F=/data/media/0/Android/data/org.yfmredecomp.game/files
adb shell mkdir -p $F/game && adb push rpg-yfm.bin $F/game/
adb shell chown -R "$(adb shell stat -c %U $F)":ext_data_rw $F/game
adb shell chcon -R "$(adb shell ls -dZ $F/reports | cut -d' ' -f1)" $F/game   # the app's SELinux categories
```

(without the `chcon` the file keeps `storage_file` and the app is denied).
On an image without root, a debuggable build's `run-as` can copy it into
the program directory's `game/` (`files/program/game/` in the internal
files folder), which `game_files.c` searches first.
Screenshots of the device, never the host: `adb exec-out screencap -p`.

### A mods folder on the phone's storage

The Mods panel's **Mods folder...** (mods_window.c, [Mods window](mods-window.md))
lets the player point the game at a folder such as `Download/MyMods`, one more
folder it reads ([Mods](modding.md#your-own-mods-folder)). The game reads mods
with plain file calls (`fopen`, `opendir`, the object loader's `fread` into
anonymous memory), so on Android it needs a path and the right to read it:

- **The path.** SDL has no folder dialog on Android (`SDL_ShowOpenFolderDialog`
  is unsupported there), so `ModsFolderPicker.java` asks for
  `ACTION_OPEN_DOCUMENT_TREE` (opening in Download) and turns the tree URI of
  the external storage provider into a path: `primary:Download/MyMods` is
  `/storage/emulated/0/Download/MyMods`, `home:` is Documents, and
  `1234-ABCD:Mods` is `/storage/1234-ABCD/Mods` (an SD card; a USB drive's
  16-digit id is `/storage/<id>` too; neither tried on a device). The path is
  canonical and must stay inside its volume: `primary:../../data` is refused.
  Any other provider (a cloud drive, another app's files) has no path: the
  picker says so, in the panel. No lasting URI right is taken; only the
  path is kept, in `mods-folder.txt` like on the desktop. Android 11 and later
  will not hand back `Download` itself or the storage root: the player picks a
  folder inside it.
- **The right.** `MANAGE_EXTERNAL_STORAGE` ("All files access", Android 11 and
  later; `READ_EXTERNAL_STORAGE` with `maxSdkVersion` 29 before, asked as a
  runtime permission, not tried on a device), both in the manifest
  (`package_android.py`). On Android 10 (API 29) that permission covers media
  files only, and the folder's `.json` and `.mod` are not media: the manifest
  keeps the old storage model there with `android:requestLegacyExternalStorage`
  (honoured on API 29 only; Android 11 and later ignore it). The panel calls the
  right "Storage" before Android 11 (`Platform_ModsFolderRight`). It is asked for only after a folder is chosen and
  saved (`Mods_SetFolder` accepts a folder that cannot be read yet), and only
  after the panel says why in a sentence and the player taps Allow;
  `ModsFolderAccess.java` then opens `ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION`
  for the app, else the list of apps, and answers "granted" or "refused" when
  the player comes back. The app's details page is not tried: it opens on every
  device and has no switch, so a phone without the two pages (an Android TV,
  some Go and Fire OS builds) would only loop. Those two are looked for before
  the question is even offered (`ModsFolderAccess.canAsk`, with a `<queries>`
  entry for both actions, which Android 11 needs to let the app see them):
  without them the panel says "This device cannot give the game All files access.
  Use Import mod... instead." and asks nothing. Refused, the folder stays
  chosen and the panel says how to allow it (`Mods_FolderProblem` is a fact
  about the launch, so the panel composes this text itself; on the A22, Android
  13, a folder of Download that the game may not read lists as empty rather
  than failing, so the launch log has no reason to give). `Platform_ModsFolderAccess`
  (`ModsFolderAccess.has`, through JNI) is what the panel asks to know whether
  to say it, whenever it opens with a folder chosen; an allowance given in
  Settings later is a restart too. What the start could read is noted when the
  mods are scanned (`ModsWindow_SetFolderAccess` in `Platform_Open`, not at the
  panel's first showing), and the right is looked for again whenever the app
  comes back to the front (`SDL_EVENT_DID_ENTER_FOREGROUND`: some makers' Settings
  answer the request at once, and the player gives the right behind it) and about
  twice a second while the panel shows a folder it cannot read.
- **The answers** reach C as DiscPicker's do: a record file in the internal
  files folder, `mods-folder.txt` (`ModsFolderBase.java`), one request id per
  question, read by `take_pick` and polled with the panel's ticks
  (`Platform_PickedModsFolder`, `Platform_AskedModsFolderAccess`).
  `MEMORIES_PICK_FOLDER=<path>` stands in for the picker (and counts access as
  held) in scripted runs. When the system ends the game's process while the
  picker is in front, the answer waits in the record: the next start takes a
  fresh folder from it before the mods are scanned
  (`Platform_TakePendingModsFolder`, as the disc setup takes its pick), and drops
  anything else. A path that does not fit the panel's buffer is no answer.
- **Code mods** in the chosen folder run their code on Android as on the desktop
  and as imported mods do: a player puts every mod in one folder and they all
  work, with no import step. The object loader reads the file with `fopen` into
  memory and maps the code from anonymous memory (`mprotect`), so a noexec mount
  of shared storage does not matter. The trade-off: shared storage is writable
  by any other app that holds All files access, which is the same trust the
  desktop game places in its mods folder. `pc_mods_folder_code` checks that the
  loader is asked for the object.
- **Google Play** restricts `MANAGE_EXTERNAL_STORAGE` to file managers and
  similar apps, so a store build has to drop the permission and the Mods
  folder... button; the sideloaded APK keeps both.
- Reading `Download/...` goes through the system's file provider, not the app's
  own `Android/data` folder; the first launches with a large pack there should
  be timed before they are promised to be as fast.

### Crash reports on Android

A crash writes its report as on Linux (`crash.c`, in the process: there is
no monitor), `crash-<pid>.txt` (or `hang-<pid>.txt` where a freeze
watchdog runs, which it does not on Android by default) in
`reports/` of the external files folder, which no file manager opens since
Android 11. So the next launch offers it (`android_report.c`, from the end
of `sdl.c`'s `Platform_Open`) in the game's own notice: **Share** (the
system's share sheet, the report attached: Discord, a chat app, e-mail),
**Save to Downloads** (MediaStore, Android 10 and later: before that,
writing there needs a storage permission the app does not ask for, so the
button is not offered and only Share is), **Don't ask again** and **Not
now** (nothing: it is offered again next launch; Back presses it, the
last button). Share, Save and Don't ask again retire every
report in the folder at that moment (`report_folder.c`): `crash-<pid>.txt`
becomes `crash-<pid>.txt.sent`, which is no longer offered; the newest ten
retired ones are kept and older ones removed; a report with the running
game's pid is left, unless it is the one offered (a pid used again). No
time is compared: a report is offered until
it is retired, even one written while the clock was behind (only the
newest report is offered at a time; the others go with it). If a report
cannot be renamed, the player is told it may be offered again (after Don't
ask again: if the offer is turned back on). Share
counts once the share sheet opens, whether or not an app is then picked.
"Report saved" names the file as Downloads has it (MediaStore adds
" (1)" when the name is taken). Don't ask again also sets
**Help > Offer crash reports at start** (`offer_crash_reports`,
`MEMORIES_OFFER_CRASH_REPORTS`: 1, the default, offers; 0 does not) to 0:
that Help row, on Android only, is the way back, since `settings.txt` is
in the folder the player cannot reach. Turned back on, it offers the
newest report not retired: one written while it was off, or one still there
when it was turned off in the menu (retired ones stay retired). The folder
logic has a host test, `pc_report_folder`. Headless, scripted and
agent-driven runs (`MEMORIES_HEADLESS`, `MEMORIES_INPUT`,
`MEMORIES_SDL_SCRIPT`, `MEMORIES_CONTROL`) are never asked. The desktops
have none of it.

What goes out, `yfm-redecomp-crash-<date>-<time>.txt`: the app's version
(or "development build"), the build id and commit, the device's maker and
model, the Android version and API level, the memory free now, then the
game's report with the player's own paths taken out: the user folder
becomes `<app folder>` (the "user dir" fact, log lines naming a file in
it), a `content://` URI (the disc image the player picked, whose URI names
their folders and file) becomes `content://<removed>`, and "started" loses
its time zone. The report's own facts stay (settings, mods, GPU, CPU, the
start time without its zone). Nothing of the saves, the settings file or
the disc. The authority `org.yfmredecomp.game.reports` is spelled in the
manifest, `ReportProvider.java` and `android_report.c`;
`package_android.py` stops if one differs.

Share hands the file to the chosen app through a Java class of the port's
own, `org.yfmredecomp.game.ReportProvider`
(`src/pc/platform/android/ReportProvider.java`, compiled with SDL's by
`package_android.py`): a read-only content provider, not exported, that
serves the one copy in the cache folder's `shared/` to the app the share's
Intent grants it to (`FLAG_GRANT_READ_URI_PERMISSION`), with its name and
size. The Java calls (MediaStore, the Intent) are made through JNI on the
thread's own stack (`Memories_OnHostStack`).

To try it: `MEMORIES_CRASH_TEST=segv@600` in `environment.txt` (above),
launch, let it crash, remove the line, launch again; `adb shell ls
/sdcard/Download` after Save.

### How it differs (and what is shared)

- `src/pc/platform/android.c` is the whole platform layer:
  `Memories_AndroidMain` (called by the loader) sets the player's folder
  (`MEMORIES_USER_DIR` = the external files folder), forwards stdout/stderr
  to logcat, reads `environment.txt`, unpacks the build's files into the
  internal files folder's `program/` and names it the program directory
  (`MEMORIES_PROGRAM_DIR`, `paths.h`: save states and crash reports read
  `buildid` and `symbols/` there; the symbol tables of earlier builds stay,
  so a state from an earlier APK is carried over by name), turns off the
  crash monitor (it re-executes the program) and the update check, restarts
  the game through a small activity of its own (`Platform_RestartGame`,
  below), asks SDL for landscape, a fullscreen (immersive) window
  and Back for the game, and runs the port's `main`. Once the window is
  made, the system bars' backgrounds go transparent
  (`Android_ClearSystemBars`, `SystemBars.java`): the activity's theme,
  `Theme.NoTitleBar.Fullscreen`, has the window paint the hidden status
  bar's background in black, and a device that keeps its inset (an AYN
  Thor, Android 13) showed a 55 px strip over the picture and the menu bar
  (issue #466). It has the disc picker
  (`Platform_SelectDisc`) and says what a failed guest mapping means
  (`Platform_GuestMemoryHelp`: the step that failed, from
  `Memories_GuestMapError` in `image.c`, such as the address range that
  was taken; "This Android is 32-bit" only in a 32-bit game, android-x86,
  on a 32-bit kernel). `Platform_HasDesktopGL` answers 0: the
  window takes the SDL renderer path (opengles2), in an OpenGL ES 3.0
  context with the OpenGL picture pass in it where the device has ES 3,
  else showing the software GPU's picture ("OpenGL ES 3 (Android)"). It
  also stands in for `bzero` and, below API 30,
  `memfd_create` (the system call), with the ashmem device where the kernel
  has no memfd.
- `src/pc/compat/android/`: `android_compat.h`, force-included in every
  native unit (below-API fallbacks, no system headers), and a header-only
  `fontconfig/fontconfig.h` answering the port's few fontconfig calls with
  `/system/fonts`. `src/pc/render/gl_desktop_none.c` completes the link:
  desktop GL's fixed function does not exist in GLES and is never reached
  there.
- In the SDL backend (`sdl.c`), under `SDL_PLATFORM_ANDROID`: Back closes
  a menu or answers a notice as Esc does, closes the deck slot screen, and
  otherwise asks "Quit the game?" with Quit, Menu (opens the first menu: the
  way to the menus with a controller in hand) and Keep playing
  (`QuitPrompt_Back`); the window's size and mode and the update check
  are dimmed (`Menu_SetPlatformItems`), Mods and Controls open as panels
  inside the window (below), `Platform_HasWindowModes`
  answers 0 (F11, Alt+Enter and Esc keep the whole screen). Sizes come from
  the display's density (SDL's content scale, densityDpi / 160), not the
  window: Automatic menu size is the density rounded (13 px text at 1 dp,
  about the system's 14 sp), the bar, the rows and a notice's buttons are at
  least 48 dp tall (`Menu_SetTouchTarget`), and the touch controls 48 to 80
  dp. The bar is hidden, as in a desktop's fullscreen, and drawn over the
  picture when it shows (where the window is always the whole screen,
  `bar_overlays`), so the picture and the touch controls never move: MENU on
  the touch controls opens it (Simple's opens its Game menu, and STATES its
  File menu), as do a tap on a menu's title at the top of the screen and
  Back's Menu. The mouse SDL makes of a finger does not hover: before, its
  last place (0,0 at start, the top after a tap on the bar) kept the bar
  shown for good, and its move to a tap opened the menu that the press then
  closed. Everything else there is the desktop's.
- Shared changes this needed, one commit each: the game stack at
  `0xB0000000` on every system; the scratchpad at `0x9F800000`
  (`SCRATCHPAD_ADDR`, "How it works" above); `HIDDEN` pins; the asm stack
  switch for Android (bionic has no ucontext) and its 16-byte-aligned entry
  frames; position-independent paths in the i386 assembly; the desktop-GL
  capability (M1); the ARM pieces (M2); and for M3: a key tapped between
  two pad updates still reaches the game (`controls_runtime.c`; `adb shell
  input keyevent` sends down and up in one millisecond); `MEMORIES_PROGRAM_DIR`;
  the clock stopping while an app is in the background (SDL's application
  events, which reach only event watchers); touch controls (View > Touch
  controls); `Platform_GuestMemoryHelp`; `Menu_SetPlatformItems`.

### Mods and Controls as panels inside the window

An app has one window, so Game > Mods and Game > Controls... draw the same
modules as the desktop's second windows (`mods_window.c`,
`controls_window.c`) into the game's window instead: one module, two hosts.
`panel.c` (`panel.h`) is the second host, platform-independent and
display-free; `sdl.c` uses it where `Platform_OpenMods`/`OpenControls` would
open a window and `panel_overlay()` says so (always on Android;
`MEMORIES_PANELS=overlay` tries it on a desktop). The in-game editor
([in-game editor](in-game-editor.md)) is a panel everywhere. The desktop's windows are
untouched: with a mouse every path is the old one, pixel for pixel.

- **What shows.** The panel covers the window, opaque, drawn into the
  overlay canvas the menu bar uses (`draw_overlay`), so neither the picture
  nor the bar, the HUD or the touch controls show while it is up. Its
  contents keep within the safe area across (a landscape phone's cutout;
  `SDL_GetWindowSafeArea`), the whole height down (the system bars are
  hidden over the game); the rest is filled with the panel's background.
- **Sizes by density.** With a finger (`Menu_TouchTarget`, 48 dp) both
  modules keep the menu's unit (the density rounded, 13 px text at 1 dp)
  instead of shrinking to fit, and every row and button is at least 48 dp
  tall. Mods drops its title and keyboard hints (the counts go to the
  footer's message line) and, where the list and the details do not fit side
  by side (every phone; the 2208x1768 tablet at 420 dpi), shows them as two
  pages: the list, and a mod's page (Back, name, load order, Enabled, the
  three tabs) that a tap on its row opens; the settings' count and Restore
  defaults scroll with the settings there. Controls is one page between a
  fixed header (Keyboard/Controller, Player 1/2) and a fixed footer (Clear,
  Rebind, Cancel, Apply, OK over a message line): the device, the pad
  picture, both lists at full length, the fixed keys and Restore defaults.
- **A finger is not a mouse.** `panel.c` holds a press until it is a tap
  (the module gets the press and the release where the finger went down,
  then a leave, so no hover stays) or a drag (8 dp of movement: what it
  went down on scrolls, `ModsWindow_Drag`/`ControlsWindow_Drag`: Mods' list
  by rows, its details by the pixel, Controls' page or its device list). A
  press on what follows the finger (an int setting's slider, a scrollbar:
  `ModsWindow_Grabs`) goes to the module at once; a scrollbar takes a press
  up to 8 units beside it with a finger (3 with a desktop's mouse), one test
  (`bar_hit`) for both, so a press held for the bar never opens the row
  under it. A mouse is passed on as in the window; on the Controls page,
  whose lists are at full length, its wheel scrolls the page a row a notch,
  as a drag does.
- **Keys and typing.** Esc, and a phone's Back, are the window's Esc: a
  capture, a dialog, the device list, a mod's page close first, then the
  panel (asking about unsaved changes as the window does); a desktop's close
  button under `MEMORIES_PANELS=overlay` does the same
  (`Panel_RequestClose`), and the next press reaches the quit prompt, which
  would otherwise ask unseen under the panel. A hardware
  keyboard drives both as on the desktop. While Mods' search or profile
  field has the focus (`Panel_TextFocus`) the system's on-screen keyboard
  shows (`SDL_StartTextInput`; a second tap on the field shows it again) and
  its Enter ends the typing. Rebinding takes a key or a controller's button
  as the window does: select a binding, tap Rebind, press it (a second tap
  on a binding also starts listening).
- **The game pauses** while a panel shows (`Platform_SetClockRate(0)`, the
  speed it had back when it closes, unless the app is in the background or
  paused by then): the picture is covered and the panel has the input, so a
  running game could only go on unseen. Neither the keyboard's nor a
  controller's bindings reach the game while it shows
  (`ControlsRuntime_Block`, for both panels): no hotkey such as Turbo,
  Pause, Exit or a save state acts behind it. The desktop's windows leave
  the game running beside them, as before.
- **Coming back** (Home and back, or another activity in front, such as a
  system file picker): the panel's still picture is repainted for a second,
  since the window's surface returns a moment after
  `SDL_EVENT_DID_ENTER_FOREGROUND` (before, the screen stayed black until
  the next touch). Desktops never set that deadline.
- **The footer's message** beside Close and Apply: one of two to four lines
  (a refusal, a code mod's note) raises the footer's top, and the list and
  the details end above it, instead of being cut.
- **Import mod...** In the Mods panel's footer, left of Close: the
  system's file picker (SDL's file dialog, as for the disc; any document),
  and the chosen `.zip`'s mods go into `mods/` and into the list, off, with
  no restart ([Mod manager](mods-window.md): the layouts it takes, Replace,
  a code mod staying off, what it refuses). `Platform_PickModZip`
  returns at once and the answer comes on the Java thread; the panel asks
  for it once per pump (`Panel_Tick`, `ModsWindow_Tick`,
  `Platform_PickedModZip`), and then the document is copied into the mods
  folder (`mods/.incoming.zip`, `Platform_FetchModZip`) through
  `SDL_IOFromFile` before it is read, so a provider's stream that cannot
  seek works too. The copy, the reading and the unpacking run on the import's
  thread (`src/pc/mods/import_job.c`), never the game's: SDL attaches that
  thread to Java by itself (`Android_JNI_GetEnv`), the panel shows the share
  and Import mod... is Stop meanwhile. `MEMORIES_IMPORT_ZIP=<file>` in `environment.txt` takes that file
  instead of the picker. The picker puts the app in the background; coming
  back is as above (the panel repainted for a second).
- **Open with** A mod's `.zip` opened with, or shared to, the game from a
  browser, Discord or a file manager goes to the same import as Import
  mod...: `OpenWith.java` (an exported translucent activity in its own
  process, `:open`, with the `VIEW` and `SEND` filters for the zip types in
  `tools/pc/package_android.py`; `content://` URIs only) writes the URI to
  `open-with.txt` and brings `SDLActivity` forward; `open_with` in `sdl.c`
  opens the Mods panel on it when nothing else of the game's is up, and the
  panel asks before importing ([Mod manager](mods-window.md)).
- **Remove** In the Mods panel's footer, left of Import mod... (on a phone,
  on the selected mod's page): deletes the selected mod's folder from
  `mods/` after a question, for a mod that is off or does not load (the
  app's files folder cannot be opened by the player to do it by hand). Not
  a mod in use this launch, nor one that came with the game; the folder must
  be a plain `<mods>/<name>`, never a link ([Mod
  manager](mods-window.md)). Nothing in it is Android-specific code:
  `ModsWindow_SetImport` is what turns the button on.
- **Moving your saves** File > Export saves... and Import saves... ("Moving
  your progress to another phone or PC" above): an export is offered with
  Share and Save to Downloads; an import's document is copied into
  `imports/` on a thread of its own, checked, and applied by a restart.
- **HD pack...** In the Mods panel's top bar, left of Save: downloads the
  latest release's HD pack (`yfm-redecomp-hd-mod-<tag>.zip`) from GitHub and
  installs it through the importer, off, as an import ([Mod
  manager](mods-window.md): the question first, the checks, the errors).
  `Platform_HdNet` (android.c) is the network: `HdDownload.java`, called
  through JNI only on the job's own threads (`hd_pack.c`), which SDL
  attaches to the VM; `HdDownload` comes through the activity's class
  loader, since `FindClass` on a thread native code attached sees only the
  system's classes, and every JNI call is checked before the next (a
  pending exception would end the app when the thread detaches). The
  question to GitHub's API is one `HttpURLConnection` GET; the pack goes
  through the system's `DownloadManager`, since on API 35 the app's own
  sockets were destroyed three seconds after Home ("Destroyed live tcp
  sockets for uids=...", and the app frozen) and an in-process download
  ended with every switch away; the system's goes on, shows its
  notification while it runs and waits for the network. The game thread
  makes no JNI call for it. The manifest asks for
  `android.permission.INTERNET`, which Android grants at install without a
  prompt; nothing is contacted until the button is tapped.
  `MEMORIES_HD_TEST_SHA256=<hex>` in `environment.txt` (a development build
  only) makes a download need that SHA-256, to see the damaged-download
  path.
- **Apply & restart.** A change that needs a restart (a load order, a mod
  or setting that says so) restarts the app for real: `Platform_RestartGame`
  in `android.c` starts `Restart.java`'s activity (`org.yfmredecomp.game.Restart`,
  `android:process=":restart"`, translucent, no history) through JNI on the
  thread's own stack, while the game is in the foreground (so Android lets
  it start); that activity ends the game's process (its id is the Intent's
  `pid`), waits until it is gone (the game's activity is `singleInstance`: a
  live one would only be brought back), launches the game as the launcher
  does and ends its own process. Gone means no `/proc/<pid>` and no longer
  in `ActivityManager.getRunningAppProcesses()` (the system's own record,
  which can trail the process's end); where neither ever showed it, a fixed
  half second; five seconds at most. The wait runs on a thread of its own
  (the main thread would be an ANR), the launch back on the main thread
  while the translucent activity still shows; it takes configuration
  changes itself, so a rotation during the wait does not recreate it. Nothing is half applied: the Mods window has
  saved the mods, their order and settings (`Mods_Apply`, `Settings_Save`)
  before it asks for the restart, and the new process reads them as any
  start does. If the activity cannot start, or this process is not ended
  within 10 s, the restart reports failure and the window says "Restart
  failed; relaunch the game to finish applying them", as on a desktop. The
  same restart serves Game > Language's Restart now and the end of the
  credits, which fell back to the title before.
- **Testing.** `tests/pc/panels_preview.c` (`tools/pc/preview_panels.sh`)
  draws both windows at UI scale 1 and 2 (the pictures to compare between
  commits: they must not change) and, with `PREVIEW_TOUCH=1`, both panels on
  six phones and tablets (2400x1080 at 440 dpi, 1280x720 at 320, 3200x1440
  at 560, 2560x1600 at 320, 2048x1536 at 320, 2208x1768 at 420), tapping
  and dragging through them by `Panel_Pointer`. In the app,
  `MEMORIES_TRACE=window` logs where the panel's widgets are each time that
  changes ("panel widgets: apply=2144,902 ..."), for `adb shell input tap`.
  `tests/pc/android_panels/panel-test` is a data mod for the phone: enabled
  it writes PANEL TEST on the title, and its setting (a restart) changes the
  name entry's prompt.
- **Checked** (2026-10-06, arm64 APK on the api35x64 emulator, SwiftShader,
  `wm size`/`wm density` for each of the six screens above): Mods opened
  from the Game menu, Drop missing cards switched on by its [x], the search
  typed through the on-screen keyboard, the panel-test mod enabled, its
  setting changed, its load order raised, the settings dragged, Apply &
  restart: a new process each time (pids logged), `63 pool edits` (Drop
  missing cards) and the panel-test text in the log, PANEL TEST on the title,
  "Input your PANEL NAME!" at the name entry, the four choices in
  `settings.txt`, the panel shown again with both mods Active, Back closing
  it. Controls: Up rebound to J by a tap on its row, Rebind and a key, saved
  in `controls.txt`. The emulator's own keyboard counts as a keyboard to
  SDL, which then shows no on-screen keyboard (`SDL_HINT_ENABLE_SCREEN_KEYBOARD`
  "auto"); `SDL_ENABLE_SCREEN_KEYBOARD=1` in `environment.txt` shows it
  there. A phone without a keyboard shows it. The desktop's Mods and Controls
  windows are unchanged: PrintWindow captures of both, 32- and 64-bit
  Windows builds before and after, are the same pixels.
- **Checked again** after the rebase on master's GLES3 renderer and release
  versioning (2026-10-09, debug-signed arm64 APK, versionCode 20141, on an
  API 35 x86_64 emulator with `hw.keyboard=no`, SwiftShader): Mods from the
  Game menu with no Open mods folder in its footer; the search typed on the
  system's keyboard, which the field opened by itself and Enter closed; the
  panel-test mod switched on, Apply, then Apply & restart: the game's process
  ended and a new one started through `:restart` (exit 0), PANEL TEST on the
  title, the mod Active after it; Controls: Up rebound to J (Rebind, then a
  key within the listening time), the page dragged, OK, `bind 0 8 key.j` in
  `controls.txt` and J shown again after a relaunch, Back closing the panel; a code mod
  (AI Hard Mode) said "has code, which the game cannot run on Android yet";
  Game > Language > Français, Restart now: a new process, `language=2`;
  after hiding the system keyboard, a drag in the list did not bring it
  back and a tap on the search field did;
  both panels within the safe area with the tall cutout emulated (safe area
  132,66 2066x926) and at 1280x720 (320 dpi) and 800x480 (240 dpi). A
  density or overlay change while the game runs ends the process with a
  SIGABRT in `hwuiTask` as SDL tears the activity down; the same happens with
  master's APK. The desktop windows are pixel-identical to master's (32- and
  64-bit, PrintWindow), except the mod's folder path, which names the
  checkout.

### What works on the emulator (API 30 x86)

- Boot, intro logos, the opening movie (MDEC), title, main menu, New Game to
  the name entry, Options; the menu bar draws and is tapped. Sound through
  SDL (AAudio).
- **Input:** the touch controls (View > Touch controls, several fingers at
  once), a keyboard (a hardware one, or `adb shell input keyevent`: a tap
  counts once), and SDL's gamepads. The emulators' own keyboards show up as
  gamepads too (on the TV image "qwerty2" and "virtual-search"); they press
  nothing and take nothing from the keyboard.
- **Lifecycle:** to the background (Home), the game clock stops (SDL holds
  its event loop and the audio); back, it resumes where it was with no rush
  to catch up (the VBlank count is the same before and after 30 s away),
  and the picture comes back. Rotation is landscape only. Back asks "Quit
  the game?" (a second Back keeps playing); Quit ends the process, and the
  next launch starts afresh.
- **Configuration changes:** the activity takes every change the manifest
  can name itself (`CONFIG_CHANGES` in `package_android.py`: density, font
  scale and weight, colour mode, grammatical gender, touchscreen, SIM
  country and network, besides the orientation, size, locale, keyboard and
  UI mode ones), so the system does not destroy and re-create it. A
  re-created activity ends the game (SDL's `onDestroy` sends a quit; the
  game, at its fixed addresses, cannot start over in the same process), and
  the way it ended aborted ("FORTIFY: pthread_mutex_lock called on a
  destroyed mutex" in `hwuiTask0/1`): Display size in the system settings
  (`adb shell wm density 300`) closed the running game that way. A density
  change keeps the window's pixels, so SDL sends no resize and its content
  scale stays the starting one: `Android_Density` (`android.c`, the
  activity's `getDisplayMetrics().densityDpi` through JNI, read again at
  most once a second from `sdl.c`'s pump, on the thread's own stack) gives
  the sizes instead, and a change lays the menu, its touch targets and the
  touch controls out again (the touch controls are 13% of the screen's
  short side within 48 to 80 dp, so on a 1080-pixel-high screen they change
  only where that range moves past 140 pixels: below 279 dpi or above
  468). What the manifest cannot name (an overlay that changes the
  app's resources, as `cmd overlay enable
  com.android.internal.display.cutout.emulation.corner` does) still
  re-creates the activity, and the game ends as on Quit.
- **Ending the process:** the game ends with `exit()` on its own thread
  (Quit, in `libetc.c`'s VSync; the quit SDL sends when the system destroys
  the activity; a problem the game reports). There, `exit()` ran every
  handler in the process, the system libraries' static destructors among
  them, while the activity's HWUI threads still ran, and every Quit aborted
  ("FORTIFY: pthread_mutex_lock called on a destroyed mutex" in
  `hwuiTask0/1`, SIGABRT, recorded by the system as a crash). `libgame.so`
  is linked with `--wrap=exit`: the game's `exit()` is `__wrap_exit`
  (`android.c`), which runs only the library's own `atexit` handlers (the
  debug tools' files), flushes stdio, lets the log pipe drain into logcat
  and ends the process with `_exit` and the game's status;
  `Memories_AndroidMain` ends with `exit(main(...))`, so a return from
  `main` goes the same way. An `exit()` from outside the game (Java's
  `System.exit`) reaches `end_process` as the first `atexit` handler
  `Memories_AndroidMain` registers (after the handlers of libraries loaded
  later, and with status 0: a handler is not told it); the loader's start-up
  failures `_exit(1)`. The headless runner calls `main` and keeps the system's
  `exit()`. Nothing of the player's is written at exit (memory cards, save
  states, deck slots and settings are written and renamed into place when
  they change). When the system re-creates the activity (a change the
  manifest cannot take, such as `cmd overlay enable
  com.android.internal.display.cutout.emulation.corner`), the game quits
  the same clean way, the app closes, and the next launch starts afresh.
- **Rotation:** Video > Screen rotation (`screen_rotation`,
  `MEMORIES_SCREEN_ROTATION`). "Turn with the phone" (0, the default) turns
  the picture over when the phone is turned over, whether the system's
  auto-rotate is on or off, as most landscape games do; "Follow auto-rotate"
  (1) turns it only while auto-rotate is on. SDL asks for the activity's
  orientation when it makes the window: the `LandscapeLeft LandscapeRight`
  hint gives `USER_LANDSCAPE` (11), which honours the rotation lock, and SDL
  gives `SENSOR_LANDSCAPE` (6) only without a hint and for a window that
  cannot be resized, which the port's can. So `Android_ApplyScreenRotation`
  (android.c) asks the activity again over JNI
  (`setRequestedOrientation`) after the window is made and when the setting
  changes (sdl.c, `apply_display_settings`); SDL asks again only when a
  window is made or made resizable. Turning over by half a circle is no
  configuration change: the activity, the game and the surface's size stay
  (emulator, auto-rotate locked: the accelerometer to either landscape
  turns the display between rotations 1 and 3, the same process and a
  2280x1080 surface throughout, and a tap in the turned picture lands where
  it is drawn). Before this, a Xiaomi 11T Pro with auto-rotate off stayed
  upside down when turned over.
- **Save states:** `libgame.so` sits at `0x08000000` with load bias 0 on
  every launch; F5 on the Options screen, the app force-stopped and started
  again, F7 at the title brings the Options screen back, live.
- The app process's layout: `0x1F800000` is taken (ART's heap), the port
  says so once and uses `0x9F800000`; guest RAM, its mirrors, the game stack
  and the interpreter stack map where they do on the desktop.
- Presents take 20-40 ms at 2280x1080 with the emulator's host GPU
  (`-gpu host`), 40-80 ms with SwiftShader; the game clock keeps time and
  presents drop frames.
- **Portrait after the file picker (API 35 x86_64 emulator; system side,
  not fixed):** the picker (DocumentsUI) follows the device, whether it
  is the mod import's (`SDL_ShowOpenFileDialog`, in the game's task:
  `dumpsys activity activities` shows both in the same task) or the first
  run's disc (in `DiscPicker`'s own task, `A=...game.disc`, above the
  game's). On a device held upright it is portrait, and closing it
  rotates the display back to landscape in a shell transition
  (likely played by SystemUI's WindowManagerShell). In one emulator boot
  that had a SystemUI ANR, two returns left the display in portrait:
  `dumpsys window` had `DisplayRotation mRotation=1` while the display's
  configuration stayed `ROTATION_0`, with `USER_LANDSCAPE` as the app's
  orientation (the game's request is right) and
  `mTopFullscreenOpaqueWindowState` still naming the closed picker. The
  game's landscape picture was shown cropped in the portrait display, so
  the game itself saw no change (in the frozen runs below, SDL only reports
  a 2280x1080 surface). Home and back to the game recovers it, likely
  because the launcher's portrait is a real rotation change and the way
  back to landscape is then delivered; a second landscape request
  presumably does not, as `mRotation` already holds the landscape
  rotation. Redrawing the panel steadily (tried on the mod import branch)
  did not help. Not reproduced otherwise: 25 cancels and a pick of the
  disc picker, and 47 picks or cancels of the mod import (10 of them after
  a natural SystemUI ANR), all came back landscape. Freezing SystemUI
  (`kill -STOP`) across a return only holds the picker on screen in
  portrait while it is frozen (top window the picker, app orientation
  unspecified), landscape again within 6 s of `kill -CONT`; the sighting's
  state (the game in front, `mRotation=1` not applied) was not produced.
  An app-side recovery would have to ask for portrait and then landscape
  again when the display's real rotation (the `DisplayManager` display,
  not the activity's, which follows the activity's own configuration)
  stays 0 or 180 under a landscape request, focused, for a few seconds;
  it was not added, as it could not be tested.

### M4, where it stopped

Paused on 2026-09-29 until the 64-bit (relocatable guest) work is done.

- **Done:** the history of the Android branches is folded for review (the
  mod SDK's `signal_context.h` fix is part of the M2 commit that added the
  header). The APK carries what the desktop games have beside them: the
  shipped mods (`mods/`, their objects checked against the Android build's
  own export table) and the language packs (`languages/`), as assets under
  `build/files/` listed in `build/files.txt` (`package_android.py`);
  `android.c` unpacks them into the program directory with the rest of the
  build's files, removing an earlier build's `mods/` and `languages/` first.
  Checked on the API 30 x86 emulator: 15 files unpacked
  (`program/mods/<mod>/`, `program/languages/*.txt`).
- **Found:** the i386 mod objects are the same code for Android x86: the
  objects built for the Android build differ from the Windows build's only
  in their debugging information (source paths); stripped of it they are
  byte-identical. Every record under `src/` has the same layout for
  `i686-linux-android` as for `i386-pc-linux-gnu` (`check_layouts.py` with
  the Android triple in place of the Windows one: 667 headers, 0 differ), so
  one `.o` serves Linux, Windows and Android x86. The player's mods folder
  is `mods/` in the external files folder (the user directory); on Android
  11 and later `adb shell` without root cannot list
  `/sdcard/Android/data/<package>`, so tests there need root (the M3
  `chcon` recipe above) or a debuggable build's `run-as`.
- **Not started / half-done:**
  - Applying mods in the app: done (Mods and Controls as panels, above);
    data mods checked on the arm64 build in the emulator: Drop missing
    cards and the panel-test mod applied after a real restart. Code mods
    run on arm64 (Mod SDK M2 above) and are turned on and off in the same
    panel; a code mod with no AArch64 object stays off, and the panel says
    why beside it.
  - A mod `.zip` through the system's file picker: not started (the Mods
    panel's footer has room left of Close for its button).
  - The menu bar hiding in play: done on feat/android-arm64 (the mouse SDL
    makes of a touch kept it shown; see "How it differs").

### Not yet

- **Mods:** see "M4, where it stopped" (code mods). Game > Mods and
  Controls... are panels inside the window (above).
- **Restart:** done through `Restart.java` (above); the crash monitor,
  which re-executes the program, stays off.
- No update check. Internal 2x and 4x, HD text and PGXP are drawn by the GPU
  on OpenGL ES 3 ("OpenGL ES 3 (Android)"); a phone without ES 3 keeps the
  software picture, which is slow above 1x.
- Android TV: out of scope (no document picker there; M3's notes on the TV
  image stay as test findings).

### Next milestones

| M | Goal |
|---|---|
| M2 | Done, then removed (2026-10-04): the app is arm64-v8a |
| M3 | Done: disc import through the file picker, the input latch, touch controls with the game's art, lifecycle (background, Back, landscape), the fixed-base loader (save states, crash symbols), desktop-only menu rows dimmed, the 32-bit-kernel message; since, Mods/Controls as panels inside the window and a real restart. Left: performance (internal scale above 1), the disc on Android TV |
| M4 | Paused (above), waits for M6's 64-bit work. Mods on Android: content-only mods first; then per-ABI objects for code mods (bundled mods built by `build_game32.py`, third-party ones by the SDK's `build_mod.py` per target), ARM relocations in the object loader, `__aeabi_*` helpers, hook trampolines for armv7 |
| M5 | Release: signing, CI for both ABIs, emulator smoke; before it, a duel played on a real arm64 phone that runs 32-bit apps (the TV translator mishandles the fault paths) |
| M6 | The relocatable guest / 64-bit everywhere: closes both gaps left, arm64-only phones (no 32-bit apps) and 32-bit kernels (3 GB, the top taken), since the guest then needs no fixed addresses; Windows and Linux move with it |

## Launch the local graphics preview

```sh
./launch-pc-preview.sh
```

The installed Linux executable is `tmp/pc-preview/memories-pc-preview` (about
4.7 MiB stripped). Both entrypoints open a persistent preview window with the
texture test and a port-in-progress label. Close the window to exit. The game
does not boot from this executable. No game assets are required by the preview.

Rebuild/install it after configuring the optional PSY-Z build below:

```sh
cmake --build tmp/pc-psyz --target memories-pc-preview
cmake --install tmp/pc-psyz --prefix "$PWD/tmp/pc-preview" --strip
```

`./launch-pc-preview.sh --frames 3` was tested successfully with the local
Vulkan window backend. `--help` lists preview/capture options; `--headless`
performs the render checks and exits without entering the presentation loop.
This binary targets the local Linux x86-64 environment, not Windows or an
arbitrary older Linux distribution.

## Build without assets or an SDK

From the repository root, with CMake 3.21+, a C11 compiler and optionally Python:

```sh
cmake -S . -B tmp/pc -DCMAKE_BUILD_TYPE=Debug
cmake --build tmp/pc --config Debug
ctest --test-dir tmp/pc -C Debug --output-on-failure
cmake --build tmp/pc --target pc_audit
```

The audit writes `tmp/pc/port-audit.json`. It inventories all 61 resident ASM
targets, the five configured overlay modules, SDK references and source hazards.
Initial results: 1,071 scanned C/header files, 215 distinct resident SDK symbols,
120 scratchpad-literal lines, and 192 address-to-32-bit-cast candidates. This is
a lexical review aid, not a complete call graph, data-flow analysis or proof that
all executable overlay packages have been found.

For GCC/Clang sanitizers, configure a separate build with
`-DMEMORIES_SANITIZERS=ON`. The core test covers original game RNG integration,
overflow, signed comparison boundaries, guest address aliases, scratchpad ranges,
endianness, alignment and invalid/overflowing spans. Release builds retain checks.
The new GitHub workflow defines Linux and Windows core builds and Linux sanitizer
checks; remote workflow execution has not been observed in this workspace.

Guest storage is currently used by adapter tests only. It does not yet supply
the game's linker globals, relocations or overlay data, and cannot execute guest
code. Unsupported RAM mirrors, BIOS and MMIO accesses are rejected explicitly.

## Host compile census

```sh
python3 tools/pc/host_census.py
```

This syntax-checks all 546 game/overlay C units with the host GCC and writes
`tmp/pc/host-census.json`. First result on 2026-09-20: **465 pass as ILP32 (`-m32`),
80 pass as LP64**; with the guards and flags above, **546 / 546 pass as ILP32**
(83 as LP64). Nearly all LP64 failures are the size/offset assertions in
`src/ygo_types.h` firing on pointer-bearing structures. The 81 ILP32 failures
come from a few headers: the incomplete `GraphicsFrameBuffer` array declaration
(54 errors), `jmp_buf`, `struct DIRENTRY`, and `DisplayObject_*` pointer-type
mismatches. It is a front-end check only; it says nothing about linking,
fixed addresses, linker-placed globals or behavior.

## Optional pinned PSY-Z probe

```sh
git clone https://github.com/Xeeynamo/psyz.git tmp/port-research/psyz
git -C tmp/port-research/psyz checkout e2d3a84eb4432c0a80b193eb844edc2bdde90c62
git -C tmp/port-research/psyz submodule update --init --depth 1 external/SDL
cmake -S . -B tmp/pc-psyz \
  -DMEMORIES_PSYZ_ROOT="$PWD/tmp/port-research/psyz" \
  -DCMAKE_BUILD_TYPE=Debug
cmake --build tmp/pc-psyz --config Debug
ctest --test-dir tmp/pc-psyz -C Debug --output-on-failure
```

If that checkout already exists, skip cloning. On PowerShell pass an absolute
Windows path for `MEMORIES_PSYZ_ROOT` and use one line for the configure command.
The SDK needs a C++ compiler and SDL platform build dependencies. CMake refuses
an incorrect SDK revision or a missing SDL checkout. It does not fetch or build
the original proprietary SDK. The SDL commit recorded by this PSY-Z revision is
`147a8ee32dbf9ac02f3794964490687b6bbda1bc`.

The probe checks GTE signed triangle area and native ordering-table pointers.
It does not render a frame or boot the game. It must call `ResetGraph` to install
the SDK's native callbacks before using `ClearOTagR`. PSY-Z logs its unimplemented
`ResetCallback` during initialization; this remains a known integration gap.
See [SDK evaluation](pc-sdk-evaluation.md) for the remaining coverage gaps.

## Retail GPU packet render test

After building the optional SDK targets:

```sh
tmp/pc-psyz/memories_render_smoke tmp/pc-psyz/retail-packets.ppm
```

On this Linux machine it also passes without a window:

```sh
SDL_VIDEODRIVER=offscreen tmp/pc-psyz/memories_render_smoke tmp/pc-psyz/retail-packets.ppm
```

For multi-configuration generators use the configuration subdirectory, e.g.
`tmp/pc-psyz/Debug/memories_render_smoke.exe`. The optional argument writes a PPM
of the checked 320x240 VRAM region. It is captured before the queue stress test.
Configure `-DMEMORIES_RENDER_TESTS=ON` to register the render executable in CTest;
the default tests do not require a graphics driver.

The test submits original-width DMA packet links with draw-state commands, a
16bpp sprite, a 4bpp palette-indexed sprite, and terminal NOPs. All 76,800 pixels
are checked against a synthetic expected RGB555 image, excluding the mask bit.
It then submits 18,003 words, exceeding PSY-Z's 16K queue, and checks the final
draw arrived. A malformed stream must fail without partially changing the image.
The render log is `tmp/render-smoke.log`. Offscreen Vulkan reports that swapchain
presentation is unavailable; GPU rendering and VRAM readback still pass. Window
presentation, retail visual fidelity, transparency and all primitive variants
have not been validated by this test.

Packet traversal also has asset-independent sanitizer tests covering empty
entries, split commands, cyclic/unaligned/out-of-range links, insufficient buffer
space, terminal payloads and unsupported/truncated commands. See
[frontend contracts](pc-frontend-contracts.md) for the recovered LIBGS/LIBDS and
frame-service requirements.

## Reference inputs and build

The user's BIN/CUE in `/home/codyj/Documents/YFM` were read without modification.
An ignored local BIN copy, canonical CUE, executable and seven DATA files are
under `game/`; all ten tracked hashes pass `make verify-inputs`.

This machine's default Python 3.14 and GCC 16 do not directly build the pinned
reference toolchain: the Python lock requires 3.10, and binutils 2.42 uses a
`static_assert` identifier that conflicts with GCC's default C23 dialect.
The local workaround uses a standalone Python 3.10.21 under
`tools/environments/bootstrap-python` and `CFLAGS='-O2 -std=gnu17'` when building
binutils. These are local toolchain selections, not changes to the game's
reference compiler profiles. The pinned prebuilt MIPS GCC 2.8.1 installs normally.

Validation completed on Linux x86-64:

- `make verify-inputs`: all ten tracked hashes pass.
- `make -j8 match`: resident executable matches SHA-256
  `84a54ed74f3d0edd6d81380839f7e4ef5bfb21ecea18be9a062bd6bfa5a45c88`.
- `make -j8 match-overlays`: all five configured modules match.
- Core and packet CTests with address/undefined-behavior sanitizers: pass.
- Optional SDK build and CTest: core, packets and PSY-Z probe pass.
- Offscreen Vulkan render smoke: full texture readback, queue stress and atomic
  malformed-stream rejection pass.
- Audit spot checks: comment/string masking, manifest counts, and known SDK/
  scratchpad sites pass.

Reference logs are under `tmp/reference-match.log` and
`tmp/reference-overlays.log`; these generated files are ignored. Windows CI is
configured but has not been run here. No native game boot, retail-frame fidelity,
audio, or assembly-replacement equivalence claim is made by these checks.

## Android arm64 (A1/A2, 2026-10-03)

### The app's game is the translated one (2026-10-16)

`build_game32.py --target android-arm64-v8a` (the release workflow's
Android job too) builds the **translated** game, the macOS memory model:
`tools/pc/build_arm64.py --target android-arm64-translated` compiles every
unit with the NDK's clang to IR, runs the guest pass
(`tools/pc/llvm/guest_ir.cpp`, `llvm_guest.py`) and links `libgame.so` at 0
(`-Wl,--build-id=sha1`, no `--image-base`); `build_android_translated` in
`build_game32.py` then links the loader, copies the data mods and the
language packs, builds the code mods through the same pass
(`build_mod.py --target aarch64-translated`) with the SDK beside them,
writes the identity files, and packs the APK as for the fixed game. Guest addresses are
translated, not mapped, so the app needs no fixed host address at all: a
phone whose Java runtime holds 0x80000000 (the large object space below)
or 0xC0000000 starts the game all the same.

- **The loader** (`android_loader.c`, built with
  `-DMEMORIES_ANDROID_TRANSLATED`) is a plain `dlopen` of `libgame.so`,
  wherever the system puts it, with no reservation; a library that will
  not load still ends in the system's box with the device line. The
  start-up report of #350 (`Platform_GuestMemoryHelp`,
  `Android_OfferStartupReport`) stays for any other start failure.
- **Fixed requests** (`compat/mman.h`): in any `MEMORIES_TRANSLATED` build
  (macOS, Android) `mmap` with `MAP_FIXED_NOREPLACE` is
  `Memories_TranslatedMmap` (`translated_mman.c`): host memory anywhere,
  registered with the runtime at the guest address asked for. The text
  arena (0x9C000000), low memory (0x9E000000) and the interpreter stack
  (0x9FF00000) go that way, as on macOS; before, on Android they were raw
  fixed mappings that the runtime did not know, so a held range broke the
  translations and the interpreter stack. Linux's own flag value is kept.
  Such a mapping is in a state (`MEMORIES_REGION_MAPPING`), and a load in a
  process that had not mapped it makes it there; the code mod that held it
  (3D Monsters' model arenas, 0x90000000 up) has no variables in the state
  and maps it again after its reset. The load offers each mapping it made
  that way (`GuestRuntime_OfferMapping`), and the first fixed request of
  the same address and length, readable and writable, takes it
  (`GuestRuntime_ClaimMapping`) with the state's bytes in it, as a load in
  the process that made it leaves them, so a play from here sees what its
  recording saw.
  The offer goes with the mapping's region (an unmap, or a later load
  that frees it), and a second request or another length is refused, so
  a clash still fails with `EEXIST`. Before, the
  mod got `EEXIST` and drew no monster ("no arena at 0x90000000"), and a
  play from here recorded with a 3D monster on the field was out of step
  on Android (issue #567).
- **Unlowered units** (`build_arm64.py` `UNLOWERED`: `audio/spu.c`), in
  both arm64 translated builds, Android and macOS. The guest pass lowers
  every access of a port unit through `GuestRuntime_ResolveData`, which a
  hot loop pays for: `Spu_Mix`, the audio thread's mixer, took 7.6% of the
  app's cycles on a Galaxy A22's duel field and 20% in a 3D battle. An
  `ORDINARY` unit skips the pass, but its globals then get no guest token,
  which moves every token handed out after them: the region table a state
  records (`translated_state_memory.c`) no longer matches, so every state
  saved before would be refused, and its functions leave the signatures
  mods are built against. An unlowered unit goes through the pass with
  `"lower": false` (`guest_ir.cpp` `keepUnlowered`): the code is left as
  compiled (Clang's -O0 `optnone`/`noinline` dropped, so it is optimized
  at O2 like an ordinary unit; a `noinline` of the source's own cannot be
  told from -O0's and goes too) and its globals are registered exactly as
  a lowered unit's (same globals, order, sizes, identities and flags).
  The pass refuses what it would have lowered, since the code would use it
  raw: a guest-width pointer, a guest address (a pinned symbol, in the code
  or a global's initializer), a pointer narrowed to 32 bits or less
  (`ptrtoint`, or `trunc` of one), a pointer made from a runtime integer
  (`inttoptr`), an indirect call, and hooks. `build_arm64.py` stops when
  an entry does not exist, is not one of the target's native units or is
  also ordinary. The rest of the contract is that every pointer such a
  unit is handed is a host one. For `spu.c`: `Spu_Mix`'s output (SDL's
  `feed` buffer, the silent thread's), `Spu_CdWrite`'s frames (LIBDS's
  static XA buffer), `Spu_GetAdsr`'s two halves (LIBSPU's locals) and
  `Spu_State`'s state are all host memory; LIBSPU's `SpuWrite` copies into
  `Spu_Ram` by its host address; `Spu_Mix` reaches SDL's thread as a
  function pointer (`Platform_StartAudio`), a host address that
  `GuestRuntime_ResolveFunction` passes through as before. **For mods**:
  the exported `Spu_*` functions now take host pointers only, as an
  ordinary unit's functions already do, so on Android and macOS a code mod
  that hands `Spu_GetAdsr` or `Spu_CdWrite` a pointer into guest RAM
  crashes (a mod's own variables and buffers are host memory and are fine).
  A golden test of the mixer's output, which this change keeps bit for bit,
  is proposed separately. Galaxy A22 (simpleperf, cpu-cycles, three runs
  before and two after, 2026-11-17): `Spu_Mix` 78-79 to 28 Mcycles/s on
  the duel field (about 2.8x less; 7.6% to 2.9% of the app) and 155-160 to
  50 Mcycles/s in a 3D battle (about 3.1x; 19.5-20.3% to 7.4%); the whole
  app 1.03 to 0.98 Gcycles/s on the field and 0.78-0.80 to 0.68 in the
  battle. A state saved by the build before loads in the build after
  ("carried over by its symbol table"), and the two builds' states record
  the same 11,485 non-heap regions.
- **Save states** name the game by its GNU build ID (`translated_state_backend.c`,
  `dl_iterate_phdr`) and are relocated to where it is loaded, so they carry
  from one launch to the next; `check_load_bias` (`android.c`, which kept a
  fixed game's states for one launch when it loaded elsewhere) is not
  built. The log says `libgame.so at <address> (translated)`: a crash
  address is symbolized as its offset from that. **Across builds** (an app
  update, 2026-10-17): `symbols/<id>.txt` is version 2
  (`tools/pc/translated_symbols.py`): every function, data object and
  section start of `libgame.so` (linked at 0) by offset, statics qualified
  by their unit (`duel.c:put`), with a hash of each one's content and of
  the gap after it (dynamically relocated words and the instruction fields
  that depend on placement left out). Crash reports add the load address
  (`debug/symbols.c`, an ordinary unit, so its table is never in a state).
  Every state carries its build's table (`arm64-symbols`). A state of
  another build is either carried right or refused
  (`translated_state_symbols.c`): a function's start goes to the function
  of that name; a return address inside a function only on the native
  stack and only when the function's content is the same; the start or
  inside of a data object, or the gap after it (string pools), only when
  its content (and the gap's) is the same; a name that is not unique,
  aliases that split, code padding and veneers, and anything past the old
  image are refused. The pre-load check classifies exactly the words
  apply() relocates (the stack, the saved registers and the saved
  `jmp_buf`s by the stack's rule), with the old image's size, and the load is refused,
  with how many addresses changed, before anything is applied; PS1 RAM
  (`memory`) is copied as it is and not scanned, as the same build's loads
  never relocated it. A state of the fixed-memory game (v0.3.0) is
  refused: "this state uses another architecture or state format". The
  desktop games' tables (`state.c`) still number repeated statics by link
  order (`put#2`), so a callback stored to one unit's static could be
  carried to another unit's after the link order changes; the fix there
  would be the same qualification by unit (STT_FILE on ELF, the COFF
  `.file` records on Windows) in `write_build_identity`.
- **Code mods** (2026-10-16, [modding.md, "Android code
  mods"](modding.md#android-code-mods-aarch64-translated)) are
  `<library>.aarch64-translated.o`: each unit of the mod through the guest
  pass as the game's are, `-O2 -fPIC`, and a registration pair
  (`MemoriesModRegisterGlobals`/`MemoriesModUnregisterGlobals`) that
  `object_loader.c` calls before `MemoriesModInit` and on free. The loader
  maps the image anywhere above 4 GB (`TRANSLATED_OBJECTS`): the code
  reaches the game through GOT entries and veneers. `build_arm64.py` writes
  what a mod is translated with beside the export table:
  `mod_translation.json` (the aliases, the C library's runtime wrappers,
  the pinned guest addresses, the pointer-free math the C library lends)
  and `mod_signatures.json`; the SDK carries both with
  `exports.aarch64-translated.txt`, and so do the desktop SDKs
  (`package.py`, the release workflow's `sdk-exports-aarch64-translated`
  artifact). A `.aarch64.o` of the fixed game stays off with "was built
  for the fixed-memory Android game: rebuild this mod", whether it has its
  own name or the new one (the `.memories.abi` tag). The APK carries no
  code mod any more: those that ship became scripts.
- **Toolchain.** The pass is built against LLVM 21.1.8, the version of
  `macos_toolchain.json`. On Linux (CI) `llvm_guest.py` fetches the official
  `LLVM-21.1.8-Linux-X64.tar.xz` (`linux_toolchain.json`, SHA-256 checked)
  and unpacks only `llvm-config`, the headers, the static libraries and
  `lld` (about 620 MB of 2 GB; the `parts` of `linux_toolchain.json`) into
  `tmp/pc/llvm-linux`; the system's `g++` compiles the pass (zlib1g-dev,
  libzstd-dev and libxml2-dev for `--system-libs`). The archive's static
  libraries are ThinLTO bitcode, not objects, which GNU ld cannot read
  ("file format not recognized"), so the link is the archive's own `lld`
  (`-B<llvm>/bin -fuse-ld=lld`), which compiles them with LLVM 21. On
  Windows there is no official archive with the libraries:
  `MEMORIES_GUEST_LLVM` names a local LLVM 21.1.8 build or install folder
  (one whose `llvm-config` finds its headers under `include/` and its
  libraries under `lib/`) and `MEMORIES_GUEST_CXX` the C++ compiler
  (llvm-mingw's `clang++`, linked `-static`). The NDK's clang emits the IR.
- **The SDK's guest pass** (2026-10-17). A mod's clang writes the IR the pass
  reads and compiles the IR it writes, and LLVM reads the IR of its own
  version or older, so the pass an SDK ships is built against the LLVM of
  the SDK's own clang (llvm-mingw 20260922: clang 23.1.2 -> LLVM 23), where the
  game stays translated with LLVM 21 (`llvm_guest.py`, untouched): the game
  and a mod meet through `mod_translation.json`/`mod_signatures.json`, not a
  compiler version. Only a clang of the pass's own LLVM both has its IR read
  by the pass and reads the pass's (an older one reads a newer IR by luck, a
  newer one is refused by the pass), so that is what `build_mod.py` demands
  (`MEMORIES_MOD_ALLOW_OTHER_CLANG=1` lets an older one through, warning).
  `tools/pc/build_sdk_guest_ir.py` builds it, pinned by
  `tools/pc/sdk_llvm.json` (version, URL and SHA-256 per system; `--pin` fills
  the digests from the release's published ones): on Linux from the official
  release archive (headers, `llvm-config` and the static libraries unpacked
  as `llvm_guest.py` does; the build stops saying what is missing if the
  archive lacks them) with the system's `c++`, `-static`; on Windows from the
  official source release, whose three libraries it needs (`LLVMCore`,
  `LLVMIRReader`, `LLVMSupport`) are built with the SDK's llvm-mingw (the
  official Windows archive is built for the MSVC C++ ABI, which llvm-mingw
  cannot link), `-static` too. It runs the result (`--llvm-major`, then the
  three operations on a unit) and reads its imports (only the system's DLLs
  on Windows, no NEEDED entry on Linux) before it counts. Like `memories-pc.exe`
  (notes/pc-release.md, "VirusTotal") it ships without symbols, on Windows
  with version information (`windres`, the game's fields) and the PE
  checksum `package.py` fills in; `test_package.py` holds it to the same
  checks, and the release's VirusTotal step scans it too. `memories-guest-ir
  --llvm-major` is what `build_mod.py` holds the modder's clang against; a
  pass that cannot be started at all (a quarantined file) is named as that,
  not taken for an older one. `package.py --guest-ir` puts it in each SDK
  (`sdk/tools/memories-guest-ir[.exe]`; `test_package.py` requires it), and
  the release workflow's `sdk-guest-ir` job builds one per system. The
  `package` job then builds `examples/mods/quiet-sounds` for Android from the packed
  SDK with llvm-mingw alone (`check_sdk_mod.py`), and uploads the IR clang
  and the pass wrote (`sdk-mod-ir-<system>`); the `android` job uploads the
  same mod's through the game's own LLVM 21 pass (`sdk-mod-ir-llvm21`), to
  diff.
- **The fixed game** is still built with `--android-memory fixed` (or
  `MEMORIES_ANDROID_MEMORY=fixed`), for comparison and for the aarch64
  code mods; everything below about 0xC0000000 and the guest ranges is
  about it.
- **Test build hooks.** `build_arm64.py` adds `MEMORIES_TEST_HOOKS` to an
  Android build without `--release`, as `build_game32.py` does.
  `MEMORIES_TEST_HOLD_GUEST=1` in `environment.txt` holds 2 MiB of host
  memory at 0x80000000 named as ART's large object space in both games: the
  fixed one stops with "The game cannot start" ("Android's Java runtime
  already uses memory this game needs (0x80000000-0x801FFFFF)", failed
  step "the addresses from 0x80000000 to 0x801FFFFF could not be had
  (something else in this process already holds them)", with or without
  `MEMORIES_TEST_OLD_KERNEL=1`; v0.3.0 said "(File exists)" on the phones of
  #372), the translated one starts. In the translated
  game the value can list several addresses, 2 MiB held at each:
  `0x80000000,0x9C000000,0x9E000000,0x9FF00000` also holds the text arena,
  low memory and the interpreter stack, which it then takes elsewhere
  (the fixed requests above) without a word in the log. An entry
  `START-END` holds that whole range (each free 2 MiB of it when part is
  taken already, as on the emulator): `0x762fd000-0x962fd000` is the large
  object space of #372 (Retroid Pocket Nova, Android 13, where v0.3.0
  stopped with "cannot map guest memory at 0x80000000: File exists"), which
  the translated game starts past, with its code mods (2026-10-16). The device
  runner's `MEMORIES_RUNNER_HOLD_LOW` (`tools/pc/android/runner.c`) holds
  0x7C000000-0x9C000000 the same way.
- **Speed:** on the x86_64 emulator, which runs arm64 code through a
  translator, no speed figure means anything: the first-duel recording
  (5241 VBlanks) played in the app in 131 s and 214 s translated (two runs)
  and 186 s fixed (2026-10-16). A phone's per-frame timing is still to be
  measured.

`--target android-arm64-v8a --android-memory fixed` builds libgame.so with G32
pointers (`WIDE` in build_game32.py: the windows-x64 flags), clang's
`-mharden-sls=blr` thunks in AArch64 form (`branch_thunks.c`; the build
checks that no `br`/`blr` escapes them), `setjmp_aarch64.S` and
`state_aarch64.S`, and the AArch64 fault handler in `image.c` (a low or
retail-scratchpad access runs once from a stub page mapped within a `b`'s
reach of the faulting code, with the addressing register moved up by
0x80000000; no free register exists at an arbitrary load, so the return is
a direct branch).

Host function addresses reach the game's 4-byte slots, so the game library
is linked at 0xC0000000 (`ANDROID_GAME_BASE` on arm64) and the loader
(`android_loader.c`, `ANDROID_DLEXT_RESERVED_ADDRESS`) puts it there, in a
range it asks for with `MAP_FIXED_NOREPLACE` (a plain address is only a
hint, which the kernel passed over on the phone). That base is below 4 GB
(slots are zero-extended: G32 is `__uptr`), has bit 30 set (the thunks'
fast path), and lies outside every guest range the port tests. It is above
the guest because ART fills a 64-bit app process's low 4 GB from the
bottom up. On a Xiaomi 11T Pro (Android 14, `dalvik.vm.heapsize` 512m) the
app process held:

- the heap at 0x02000000-0x22000000;
- a free list at 0x42000000;
- the JIT caches at 0x62000000-0x6A000000;
- the boot image and its spaces at 0x6FCFC000-0x76000000;
- nothing from there to 4 GB, apart from a sentinel page at 0xEBAD6000.

A bigger heap moves all of it up. The first base, 0x60000000, ran as a
plain process but not in the app: the JIT caches took it. When the range
is taken, the loader logs every mapping in it ("occupied by"). The image
is about 35 MiB, most of it `.bss`, inside a 64 MiB reservation. No
trampoline table. A function of another library (libc, SDL) whose address the
game stored would not fit; none is known, and the plain-process runs below
are where it would show (a fault at a truncated address).

**The guest's own ranges have the same limit:** guest RAM at 0x80000000
(and its mirror at 0xA0000000), the scratchpad view at 0x9F800000 and the
game stack at 0xB0000000 must be free. The game then stops; it does not run
elsewhere.

**Where ART's concurrent copying collector runs, its large object space
holds guest RAM (v0.3.0, a Redmi Note 8 Pro with Android 10, 2026-10-11).**
The heap is laid out once, in the zygote, and every app process inherits
it. On arm64 ART places its low-4-GB mappings itself (`MemMap`'s low 4 GB
allocator, a first-fit scan from a random start below 1 GB that goes on
up to 4 GB) and its large object space is one free-list reservation of
`dalvik.vm.heapsize` bytes, made after the heap proper (AOSP
`runtime/gc/heap.cc`, `heap.h`'s `kDefaultLargeObjectSpaceType`, the same
from Android 7 to 14). With the concurrent copying collector (the default
from Android 8; Android 7's CMS has the same two-capacity layout) the
region space is reserved at twice the heap size from 0x12C00000, so with
the usual `heapsize` of 512m (`phone-xhdpi-*-dalvik-heap.mk`) it ends
near 0x52C00000, the 484 MiB or less left before the boot image
(0x70000000 with up to 16 MiB of random shift either way) cannot take
512 MiB, and the large object space goes right after the boot image and
the non-moving space, over 0x80000000 and 0x90000000, on every start of
such a phone (a heap size of about 450m or less fits below, and where it
then goes depends on the scan's random start). AOSP's own arm64 sample of
an app's maps (`system/libprocinfo/testdata/maps`) shows that resulting
layout, though from a smaller region space (0x12C00000-0x2AC00000): the
512 MiB large object space at 0x77B8B000-0x97B8B000, after the
non-moving space, and the JIT caches after it to 0x9BB8B000. The Xiaomi 11T Pro above has
ART code from android-16 on (an updated ART module), which starts the heap
at 0x02000000 instead of 0x12C00000: its layout is exactly the concurrent
copying collector's at that base (a region space of twice 512m to
0x42000000 in the zygote, clamped to twice the 256m growth limit in the
app, which leaves 0x22000000-0x42000000 a hole), so the large object space
fits below the boot image (0x42000000) and the game runs. Whether that
phone uses the userfaultfd collector is not shown; it would fit too. So the
phones in question are the ones whose ART is older than android-16's and
runs the concurrent copying or CMS collector, with a heap size of about
450m or more (the JIT caches, 128 MiB in an app from Android 11, can take
the range from about 450m; the large object space always does from about
503m; 512m is the usual value): Android 7 to 11 (the ART module never
updates there), and 12 to 15 without ART module updates (no Play system
updates, e.g. HarmonyOS) or where the module runs concurrent copying
because the kernel lacks the userfaultfd features. The x86_64 emulator does not show it
(x86_64 ART maps with `MAP_32BIT` and a map-per-object large object
space), so the layout is known from ART's source and that sample, and is
to be confirmed by a player's report (below). Nothing in the app comes
before the zygote's heap, and the game's addresses are linked in: the
ways out are a game process that is not the zygote's child (a native
process for the game, with the picture and input carried to the app) or
a guest that is not at fixed addresses. The app now ships the second (the
translated game, at the top of this section).

**Kernels before 4.17 do not know `MAP_FIXED_NOREPLACE`** (Android 7-10
phones: 3.18, 4.4, 4.9, 4.14) and take the address as a hint: a free range
is given as asked, a taken one goes wherever the kernel puts it (in a
64-bit app top-down from below the stack, far above 4 GB, so never onto
another fixed range). Every fixed mapping that must not replace anything
(the guest's ranges and views, the stacks, the low memory region, the
text arena, mod arenas and images, the loader's reservation; not the code
mod loader's map over its own held range, nor the kernel probe) goes
through `Memories_MapFixed` (`compat/mman.h`), which undoes such a mapping and
answers EEXIST as a newer kernel does; it never checks the range and then
maps with `MAP_FIXED`, since ART's own threads map below 4 GB in between.
On such a kernel the message read "the system placed them elsewhere";
the occupant was the same. `Memories_KernelRefusesTakenRange` (`image.c`)
probes which kernel this is, for the report.

**What the player sees.** When guest memory cannot be mapped, the app
shows "The game cannot start" in the system's message box: who holds the
range (Android's Java runtime when the holder is a `dalvik-` mapping),
the range, the phone's model, Android and kernel versions, the heap size
and the first holder, short enough to fit with its buttons in landscape
(the box does not scroll). Share and Save to Downloads hand out a
start-up report (`Android_OfferStartupReport`, `android_report.c`; the
same ReportProvider and MediaStore paths as the crash report, the box
coming back after each so the process that serves the file stays):
the app's version, the device, the failed step, the kernel and whether
it knows `MAP_FIXED_NOREPLACE`, `dalvik.vm.heapsize`, `heapgrowthlimit`
and `ro.dalvik.vm.enable_uffd_gc`, the holders, and every mapping of the
process below 4 GB. The loader's own refusal (0xC0000000 taken) puts the
device and the first two holders in its message the same way. In a test
build, `MEMORIES_TEST_HOLD_GUEST=1` (or an address) holds 2 MiB at
0x80000000 named as ART's large object space, and
`MEMORIES_TEST_OLD_KERNEL=1` drops the flag from the game's own fixed
mappings as a kernel before 4.17 does (both through `environment.txt` in
the app; the loader runs before that file is read and is built without
test hooks, so its reservation keeps the flag). A scripted or headless
run gets no box with buttons: the message goes to the error box (and the
log) with "send a screenshot" instead. On Linux -m32 the replays
first-duel, mod-3d-monsters and mod-hand-camera match with
`--env MEMORIES_TEST_OLD_KERNEL=1`.

**The retail scratchpad is never used in the app.** 0x1F800000 lies inside
ART's heap there (the port says "0x1f800000 is taken here; the scratchpad
is reached at 0x9f800000"), where an access would not fault but reach the
Java heap. Every native path translates a retail scratchpad address to the
view at 0x9F800000 ("How it works" above), the words the interpreter hands
to native code included, since the retail view is not mapped there
(`Memories_ScratchpadRetailView` 0). `MEMORIES_TEST_HOLD_SCRATCHPAD` holds
the page as ART does, in a test build (Linux or Android). A code mod (loaded
on arm64 since Mod SDK M2, above) is held to the same rule: one that wrote
a retail scratchpad address of its own would reach that heap; the shipped
ones write none.

**SDL's calls into Java run on the thread's own stack.** SDL reaches Java
(JNI) for events and joysticks (`Android_JNI_PollInputDevices`, every 3 s
from the event pump), the window's mode, the cursor, the clipboard,
message boxes, URLs and audio devices, and ART refuses a call from a
native stack it does not know: below the thread's stack end it throws
`StackOverflowError` or skips the method, and with CheckJNI the next call
aborts. The game stack at 0xB0000000 is such a stack. So every platform
entry point the game thread calls that may get there runs through
`Memories_OnHostStack` (`state.c`): on the game stack,
`Memories_CallOnStack` (`state_aarch64.S`) runs it below the frame of the
process side waiting in `Memories_ContextSwitch`, which is the thread's
own stack. They are the presents, which pump the events and apply the
display settings every frame (`Platform_Present`,
`Platform_PresentPicture`, `Platform_PresentWidePicture`),
`Platform_Frame`, `Platform_PumpEvents` (a frame that is not shown),
`Platform_StartAudio` (`SpuInit`), `Platform_ShowError`,
`Platform_OpenUrl`, `Platform_OpenFolder`, `Platform_CopyText` and the
second windows (`sdl.c`'s `HERE`). Only `sdl.c` and `android.c` call SDL
functions that may reach Java (`gl_picture.c` and `present_pass.c` call
`SDL_GL_GetProcAddress` and `SDL_GetTicksNS`, which do not);
`platform/jni_guard.h`, included last in both, checks each
SDL call that may reach Java against the game stack and logs one that
runs there ("... which may call Java, ran on the game stack"), so a new
path that misses the wrapper shows in logcat (arm64 only: the x86
development build has no stack switch, so the check would flag every call). `MEMORIES_TEST_JAVA=<frame>`
(or `<frame>box`, with a message box) makes such calls at that frame in
`Platform_Frame` and in the present's pump, and logs the stack they ran on
and how many guarded calls ran on the game stack so far; `<frame>guard`
also calls the guard once on the game stack (no Java call), to show it
logs and counts. The emulator does
not show the refusal (its translator runs Java on a stack of its own), so
a phone is the real check. A crash inside such a call keeps the game's
callers in its report: `Memories_CallOnStack` leaves its frame record on
the game stack, and `crash.c`'s walk follows the chain down to it once
(`MEMORIES_CRASH_TEST=present` faults inside the next present). These
calls use the SDL thread's own stack, about 1 MiB for a Java thread;
`MEMORIES_TEST_HOST_STACK=1` paints up to 512 KiB below the switch point
at the first switch and logs every 1000 frames how deep they went.

Three things differ from windows-x64 beyond the pointer width:

- **`long` is 8 bytes (LP64).** The Psy-Q `long` is `PSXLONG` (`int` here)
  in the psyq headers and in the SDK stand-ins, and each stand-in unit
  includes the psyq header it implements (`libgte.c`, `libgs.c`,
  `libmcrd.c`, `libetc.c`, `libpress.c`; `libapi_krom.c` through
  `pc/sdk/krom.h`), so a definition that disagrees with the game's
  declaration does not compile. `_Static_assert`s pin the records they
  touch (MATRIX, VECTOR, SVECTOR, GsSPRITE, GsOT, DIRENTRY).
- **A workaround for an LLVM AArch64 bug: stores through `__ptr32`
  pointers lose their width.** Affected: NDK r29's clang 21 (21.0.0,
  r563880c) and upstream clang 22.1.8; x86-64 is not (the windows-x64 build
  needs no workaround), and loads are selected correctly. `p->u16 |= x`
  through a G32 pointer became `ldrh w8, [x9]; orr; str w8, [x9]`, at -O2 a
  plain `p->u8 = v` a 4-byte `str`, and a 6-byte structure copy ended in a
  4-byte store, overwriting what follows (it cleared DisplayObject.field_0A
  beside the flags, which relinked the display lists: the duel drew cards on
  the wrong side of the field and the portraits out of place, while the
  game's state stayed in step). The front end's IR is right, so on arm64
  every game and port C unit (all that `compile_unit` builds; the generated
  stubs, `guest_branches.c` and `mod_exports.c` hold no G32 store) is
  compiled to IR first and `tools/pc/ptr32_stores.py` sends
  each store and memcpy/memmove/memset through a G32 pointer via an
  addrspacecast to an ordinary pointer, then the IR is compiled; it fails
  the build if such a write is left. Reported upstream, with a minimal
  repro: [llvm/llvm-project#228782](https://github.com/llvm/llvm-project/issues/228782).

  Retiring it: every arm64 build first compiles a canary
  (`ptr32_stores.CANARY`: `p->u16 |= 1` at -O0, `p->u8 = v` at -O2, through
  a G32 pointer, without the pass) and prints either `ptr32: compiler bug
  still present (...): pass needed` or `ptr32: the compiler keeps store
  widths through __ptr32: the pass can be retired`. With a new NDK, build
  with `MEMORIES_PTR32_PASS=0`: while the bug is present the build stops
  ("MEMORIES_PTR32_PASS=0 refused"); once the canary is clean it builds
  without the pass, and if first-duel, full-duel, credits and menus all
  play as recorded on arm64, drop the IR step from `compile_unit`, the
  canary and `ptr32_stores.py`.
- **No fused multiply-add.** clang contracts `a*b+c` into AArch64's
  `fmadd` by default and x86 has none without `-mfma`, so float code
  (LIBPRESS's IDCT holds 83 of them) rounded differently from the other
  builds: the menus replay had two VRAM pixels off in 36 of its 1039
  frames. arm64 builds with `-ffp-contract=off`.

Off the phone, the x86_64 emulator image (`api35x64`, Google APIs, which
runs arm64 code through `libndk_translation`) runs `device_run.py` the same
way (`ANDROID_SERIAL=emulator-5554`) and reproduced the phone's replay
divergence exactly; a process there ends with SIGSEGV (exit 139) after the
game exits, which replay.py reports as a failure even when every frame
matches.

Build and test (Git Bash, `ANDROID_SDK_ROOT=D:/Android/sdk`):

```sh
python tools/pc/build_android_deps.py arm64-v8a          # SDL3, libpng, FreeType (once)
python tools/pc/build_game32.py --target android-arm64-v8a --build tmp/pc/android-arm64-v8a
python tools/pc/android/device_check.py                   # the phone's ABIs, page size
python tools/pc/android/device_run.py setup tmp/pc/android-arm64-v8a   # runner, libs, disc
python tools/pc/replay.py play tests/pc/replays/first-duel --check \
    --executable tmp/pc/android-arm64-v8a/device.cmd      # plain process, headless
adb install -r tmp/pc/android-arm64-v8a/memories-arm64-v8a.apk   # Xiaomi asks on the phone
```

qemu-aarch64 (WSL, 4.2) is not the test bed: the Android build is a
bionic shared library, which needs the phone's linker and libc; the phone
over adb is a real kernel (PROT_EXEC honoured, the guest-call fault path
testable) and runs at full speed.
