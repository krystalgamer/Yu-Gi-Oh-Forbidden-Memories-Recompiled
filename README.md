# Yu-Gi-Oh! Forbidden Memories Recompiled

**Yu-Gi-Oh! Forbidden Memories** (PS1, USA) rebuilt from its decompiled source as a
native PC game for Windows and Linux, with a macOS ARM64 source build. Bring your own disc image; no game data is
included but the text of the European translations (below).

This is not a static recompilation: the game code was decompiled
by hand and AI that matches the original byte for byte, then ported to PC.

![Your field at 4x resolution with 3D Monsters](docs/screenshots/field.jpg)

## Features

- Up to 4x internal resolution, widescreen and HD text, or the console's own look with one switch (**Video > Original console look**)
- **3D Monsters**: face-up monsters stand on the field as their battle models
- Optional **Forbidden Memories HD** pack: redrawn cards, frames and portraits
- Mods: framework for new cards past the original 722, fusions, textures, music, gameplay tables
- **Game > Editor...**: change cards from inside the game, on a phone too ([in-game editor](notes/in-game-editor.md))
- **FM Editor**: make mods without writing JSON: cards, art, fusions, duelists, decks, packs, the title screen and more ([guide](tools/pc/fm_editor/README.md))
- Save slots, fusion helper, card drop rates, rebindable controls
- **Game > Language**: the European releases' own English, French, German, Italian and Spanish

![HD Free Duel portraits](docs/screenshots/portraits.jpg)

## Play

Download the latest build from [Releases](https://github.com/Unchiga/Yu-Gi-Oh-Forbidden-Memories-Recompiled/releases),
extract it and run `memories-pc.exe` (Windows) or `./memories-pc` (Linux; take the
`-linux-x64` archive, which needs no 32-bit libraries). On first
launch, pick your USA disc's `.bin`. The game can tell you when a newer release is out
(**Help > Check for updates at start** turns it off; see [Updates](notes/updates.md)).

### Bring your save from an emulator

Your save from the original game (an emulator's memory card, or a PS1 card copied to a PC)
loads in the port. Copy the memory card file (`.mcr`, `.mcd`, `.srm`, `.gme`, `.mcs`, `.psv`,
...; DuckStation keeps its cards in its `memcards` folder, ePSXe in `memcards`) into the
port's `saves` folder: `Documents\My Games\YFM Re-Decomp\saves` on Windows,
`~/.local/share/YFM Re-Decomp/saves` on Linux. Then pick **LOAD** on the title screen: the
save is copied into an empty slot (the card file is renamed `.imported`) and you can load it.
On a phone, use **File > Import saves...** and choose the memory card file; it works on a PC too.
Emulator save states are not memory cards and cannot be imported; save in game first.

### HD pack

1. From the same release, download `yfm-redecomp-hd-mod-<version>.zip`.
2. Close the game and extract the zip into the game folder, the one with `memories-pc.exe`
   or `memories-pc`. You should end up with `mods/assets-hd` beside the other mods.
3. Start the game. The pack is on by default: press **F10** for the menu bar and open
   **Game > Mods** to check it, or to turn it or any of its parts off.
4. A new install starts at Internal 2x. For the best look, pick **Video > Resolution > Internal 4x** and turn on **Video > HD text**.

**From source:** put the `.bin` in `game/` and run `play.bat` or `./play.sh`. The first
run builds everything (Linux needs `gcc` and `python3`). See [PC build](notes/pc-build.md).

On Apple Silicon, `./play.sh` builds and runs the macOS target using Python 3,
Xcode command-line tools, and verified dependencies installed under `tmp/`.
See [macOS build](notes/macos-build.md) and the [ARM64 runtime guide](notes/macos-arm64.md).
Native save states use F5/F7 and have build and platform compatibility limits;
see [save-state compatibility](notes/macos-arm64.md#save-state-use-and-compatibility). Code mods
need a macOS ARM64 build; existing i386 code-mod binaries cannot be loaded.
See [macOS code mods](notes/modding.md#native-macos-arm64-code-mods).

**Languages:** `languages/*.txt` is the text of the five European releases, read off the
PAL discs by the port itself. With the discs in `game/pal`, `python3 tools/pc/export_languages.py`
writes them again, and `--check` compares them ([Translations](notes/translation.md),
"The official languages"). They are the only game data in the repository: text, no pictures.

## Decompilation

A byte-matching decompilation of the seven PlayStation releases of
**Yu-Gi-Oh! Forbidden Memories**. Every change must rebuild each retail
executable and overlay exactly.

> [!IMPORTANT]
> No game data or proprietary Psy-Q tools are included. Place legally obtained
> copies beneath `game/` (ignored by Git); see [setup](notes/setup.md).

### Supported discs

Single-track BIN images, as catalogued by Redump:

| Version | Serial | BIN CRC32 | BIN SHA-256 |
|---|---|---|---|
| North American | `SLUS-01411` | `73e4c771` | `6e22494a45bf50fa2d239cd3819a57163a5f9b91e0365babc3e101509b5c3a7c` |
| Japanese | `SLPM-86398` | `4e518766` | `d7258b02b563c46b3eb6795004ad484abe7d0eba46202f916a08821c7c85505e` |
| European | `SLES-03947` | `bf9bfdd1` | `0c8e0a04ffdeaff65b9eb1965d3eecace2782f628ba86e8deb28ea0ebc934f22` |
| French | `SLES-03948` | `e3002118` | `9ef0d0ba5e42b838bd8312ecfe4071b09c44bc08ee896f6b76f913a41fe4b835` |
| German | `SLES-03949` | `c243c4f8` | `6285a80fccca6145ef865aa3db55b472d200d6ba0a11bf0528e869d6bf8e279c` |
| Italian | `SLES-03950` | `260df093` | `8bc2ef9ffee44ab9aae85b67b41337f3b1f50d87598f11a3f60e5dfaf7109d73` |
| Spanish | `SLES-03951` | `1b25094c` | `9a83440569ff080b408ab89db6d44444d0ec55dc853b1fd47fb523bd2647e13d` |

### Project status

<details>
<summary>Progress</summary>

<!-- BEGIN GENERATED PROGRESS -->

| Version | Main exe | credits | duel_effects | exodia | free_duel | main_menu | options | overworld | password | MODEL |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| North American (`SLUS-01411`) | 1,195/1,195 | 6/6 | 85/85 | 7/7 | 9/9 | 31/31 | in main | 30/30 | 27/27 | 5,911/5,911 |
| Japanese (`SLPM-86398`) | 1,196/1,196 | 6/6 | 85/85 | 7/7 | 9/9 | 31/31 | in main | 30/30 | 27/27 | 5,911/5,911 |
| European (`SLES-03947`) | 1,201/1,201 | 5/5 | 85/85 | 7/7 | 9/9 | 31/31 | 16/16 | 30/30 | 54/54\* | 5,911/5,911 |
| French (`SLES-03948`) | 1,201/1,201 | 5/5 | 85/85 | 7/7 | 9/9 | 155/155 | 16/16 | 30/30 | 54/54\* | 5,911/5,911 |
| German (`SLES-03949`) | 1,201/1,201 | 5/5 | 85/85 | 7/7 | 9/9 | 155/155 | 16/16 | 30/30 | 54/54\* | 5,911/5,911 |
| Italian (`SLES-03950`) | 1,201/1,201 | 5/5 | 85/85 | 7/7 | 9/9 | 155/155 | 16/16 | 30/30 | 54/54\* | 5,911/5,911 |
| Spanish (`SLES-03951`) | 1,201/1,201 | 5/5 | 85/85 | 7/7 | 9/9 | 155/155 | 16/16 | 30/30 | 54/54\* | 5,911/5,911 |

_Matched C functions / inventoried functions. Main exe counts game-owned code (Psy-Q SDK assembly is kept as-is); MODEL sums every other MODEL.MRG image once per disc location. Generated by `make progress` from `config/*/functions.csv` and `config/*/overlays/*_functions.csv`._

\* Every version stores the combined name-entry/password module twice, once for the name-entry package and once for the password package. The PAL releases register both copies; North America and Japan register only the password copy.

<!-- END GENERATED PROGRESS -->

</details>

### Quick start

Place each version's executable and `DATA` archives under `game/` at the paths
listed in its `config/<serial>/files.sha256`, e.g. `game/SLUS_014.11` and
`game/DATA/*.MRG` for North America, or `game/japanese/SLPM_863.98` and
`game/japanese/DATA/*.MRG` for Japan. For North America, `make disc-files`
extracts the `DATA` files from `game/rpg-yfm.bin`/`.cue`.

```sh
make tools                                   # pinned Python env, binutils, GCC 2.8.1 and MASPSX
make compiler-272-prebuilt compiler-280-prebuilt   # GCC 2.7.2 CDK and 2.8.0, used by MODEL overlays
make compiler-272-cygnus                     # Cygnus GCC 2.7.2 from source, used by the safechk module (safecheck2003)
make verify-inputs                           # check the North American inputs
MAKEFLAGS=-j"$(nproc)" make match            # rebuild SLUS-01411 and compare byte-for-byte
MAKEFLAGS=-j"$(nproc)" make match-overlays   # extract, rebuild and compare its overlays
```

Other versions use `verify-<region>-inputs`, `<region>-match` and
`<region>-match-overlays` with `japanese`, `european`, `french`, `german`,
`italian` or `spanish`. For edit loops, seed the cache after a clean match and
use `make match-incremental` (see [build](notes/build.md#incremental-edit-builds)).
`make audit` runs the full repository check. Lower `-j` on memory-constrained
systems.

### Repository layout

| Path | Contents |
|---|---|
| `src/game/` | Matching C for the main executables, with per-version wrappers in `japanese/`, `european/`, `french/`, `german/`, `italian/`, `spanish/` |
| `src/overlays/` | Matching C for the runtime overlays, one directory per module family |
| `src/psyq/` | Psy-Q SDK declarations |
| `src/types.h` | Fixed-width integer types shared by every C file |
| `config/<serial>/` | Per-version function inventories, matching manifests, symbols, split and overlay configuration; the named compiler profiles are in `config/slus_01411/compiler_profiles.json` |
| `tools/project/` | Build, split, matching, inventory and report scripts (with tests) |
| `tools/bootstrap/` | Pinned toolchain and Python environment installers |
| `tools/trace/`, `tools/ida/` | Emulator trace scripts and IDA symbol import/export |
| `notes/` | Research and detailed documentation |
| `game/` | Retail inputs (ignored) |
| `tmp/` | Generated split output, builds, extracted overlays and reports (ignored) |

Run all commands from the repository root.

### Decompilation docs

- [Setup](notes/setup.md), [build](notes/build.md) and [toolchain](notes/toolchain.md)
- [Psy-Q runtime and SDK](notes/psyq.md)
- [Runtime overlays](notes/overlays/README.md) and [French matching](notes/french-matching.md)
- [Decompilation plan](notes/decompilation-plan.md) and [semantic naming](notes/semantic-naming-pass.md)

## Docs

[Modding](notes/modding.md) · [In-game editor](notes/in-game-editor.md) · [FM Editor](tools/pc/fm_editor/README.md) · [More cards](notes/more-cards.md) · [Fusion helper](notes/fusion-helper.md) ·
[Card drops](notes/card-drops.md) · [Card packs](notes/card-packs.md) · [Translations](notes/translation.md) · [Updates](notes/updates.md) · [Setup](notes/setup.md) · [Build](notes/build.md) ·
[Releases](notes/pc-release.md)

## Community

Join the [Discord](https://discord.gg/7DbsjUtsEQ) to follow development, ask questions
and report issues.

## License

The PC port (`src/pc/`, `tools/pc/`, `tests/pc/`, `mods/`, `examples/` and the build
and play scripts) is [MIT](LICENSE): keep the copyright notice and please link back
here. The decompilation builds on [memories-decomp](https://github.com/krystalgamer/memories-decomp)
by its authors. Yu-Gi-Oh! and Forbidden Memories belong to Konami.
