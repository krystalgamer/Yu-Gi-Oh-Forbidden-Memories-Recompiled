# Mods

A mod is a directory, not part of the game executable. The release ships its
own mods that way, and anyone else's mod is installed the same way: drop the
directory in, restart, apply it in **Game > Mods**. On Android, where there
is no folder to drop it in, **Import mod...** in the Mods panel takes the
mod's `.zip` through the system's file picker, and **Remove** deletes one
that is off or does not load any more ([Mod manager](mods-window.md)).

## Where mods live

| Directory | What is in it |
|---|---|
| `mods/` beside the executable | the mods the release ships (`3d-monsters`, `hand-camera`, `ai-hard-mode`, `yamyi-mods`, `drop-missing-cards`, `reward-pool-selector`) |
| a mods folder the player chose (below) | mods the player keeps wherever they like |
| `mods/` in the user directory | mods the player installed |

The three are read in that order, and on one `id` the later wins: the chosen
folder over the release's mods, the user directory's over both (so a mod
imported in the game, or an HD pack update, is never hidden by an older copy
in the chosen folder). In one folder, the first of two with an id, in the
order of their names, is kept.

The user directory is where everything the player owns lives: settings,
controls, memory cards, save states, screenshots, their mods and whatever a
mod stores. It is `Documents\My Games\YFM Re-Decomp` on Windows and
`$XDG_DATA_HOME/YFM Re-Decomp` (`~/.local/share/YFM Re-Decomp`) elsewhere; see
[`src/pc/platform/paths.h`](../src/pc/platform/paths.h). A mod in the user
directory replaces one the release ships with the same `id`.

### Your own mods folder

A player who keeps their mods in a folder of their own (a download folder, a
pack on another disk) names it in `mods-folder.txt` in the user directory:
one path, UTF-8, on the first line that says anything (a byte order mark and
a CRLF are fine; on Windows `\` and `/` both do). A path that is not
absolute is taken from the program directory, so a portable pack can say
`mods-extra`. `MEMORIES_MODS_FOLDER` names it for one run instead and wins
over the file (set to nothing, it says there is none). Mods are scanned once
at start-up, so a change applies at the next launch. In code:
`Mods_SetFolder` writes the file (an empty path removes it), `Mods_Folder`
reads it, `Mods_FolderProblem` says why a folder was not read
([`src/pc/mods/mods.h`](../src/pc/mods/mods.h)).

It is one more folder the game reads, not a replacement for the others, and
the game never writes to it. Importing a mod or the HD pack, `mod-data/<id>/`,
the settings and profiles all stay in the user directory, and **Remove** does
not delete a mod that lives in the chosen folder (delete it there). A mod in
the chosen folder shows as `folder` where the Mods window shows where a mod
came from. Its code runs, on Android too: every mod in the folder works, code
mods included, with no import and no prompt. (Shared storage is writable by any
other app that holds All files access: the same trust the game places in the
mods folder on a PC.)

A folder that is gone, is a file or cannot be read is left out, with no
notice at start-up: the reason is in the log (`mods folder: ...`) and
`Mods_FolderProblem`, for the Mods window to show, and the choice stays so
the mods come back when the folder does. The choice is refused when the
folder is one of the game's own: the release's `mods/`, `MEMORIES_MODS_DIR`, the
user directory (the game writes there: `mods/`, `downloads/`, saves) or a
folder inside one. Folders are compared after `.` and `..` are taken out and,
where the folder exists, its links are followed (`realpath`; on Windows
`GetFullPathNameW`, which does not follow a junction or a link, so a link
into the user directory is not caught there). `Mods_SetFolder` also drops double
quotes around the path (Explorer's "Copy as path") and refuses a name with a
line break, and a drive's current folder (`C:`, `C:foo`: give the full path).
If `MEMORIES_MODS_FOLDER` or `MEMORIES_MODS_DIR` is set, the choice is saved (or
cleared) all the same: `Mods_SetFolder` returns 0 and its `why` says that it is
overridden ("Saved, but ..."), for the window to show. On Windows a `\?\` or
`\.\` prefix is taken off and 8.3 short names are made long before folders
are compared.

| Variable | Effect |
|---|---|
| `MEMORIES_USER_DIR` | the user directory, instead of the platform's |
| `MEMORIES_MODS_DIR` | the only directory scanned for mods (the release's `mods/`, the chosen folder and the user directory's are then not read) |
| `MEMORIES_MODS_FOLDER` | the player's mods folder for this run, over `mods-folder.txt`; empty means none |
| `MEMORIES_MODS=0` | load no mods at all this run |
| `MEMORIES_MOD_<ID>=0/1` | settle one mod for this run; the id uppercased, everything that is not a letter or a digit an underscore (`MEMORIES_MOD_3D_MONSTERS=1`) |
| `MEMORIES_MOD_<ID>_<KEY>=n` | one of a code mod's settings for this run, over what the settings file says (`MEMORIES_MOD_3D_MONSTERS_SCALE=5000`) |
| `MEMORIES_TRACE=mods` | log what the mod system finds, loads and overrides |
| `MEMORIES_MOD_BUDGET_MB` | the memory mods may take in all, in place of what the game works out; only a whole number above 0 counts ([Mods too big for the machine](mods-window.md#mods-too-big-for-the-machine)) |
| `MEMORIES_FUSION_ROWS_MAX` | fusion rules past this many fail as if memory ran out, to test the refusal; only a whole number above 0 counts |
| `MEMORIES_ART_CACHE_MB` | how much the folder of mod cards' art (`cache/card-art` in the user directory) may hold, 512 by default; a whole number up to 1048576, 0 keeps nothing ([A card's art](mods-window.md#a-cards-art)) |

## The manifest

Every mod has a `mod.json` (UTF-8; a byte order mark, as some Windows
editors write, is fine):

```json
{
    "id": "card-tweaks",
    "name": "Card tweaks",
    "version": "1.0",
    "author": "someone",
    "description": "What it does, in a sentence.",
    "library": "card-tweaks",
    "enabled": false,
    "restart": false,
    "data": []
}
```

| Key | Meaning |
|---|---|
| `id` | the name the settings and the user directory use; the directory's name when it is left out |
| `name` | what the Mods window shows |
| `library` | the mod's code: an object file relative to its directory (a subdirectory is fine), `.o` added when the name has no `.` anywhere in it (`rules` is `rules.o`, `rules.v2` stays `rules.v2`); `build_mod.py` writes it under the same name. Linux and 32-bit Windows share one `.o`; macOS ARM64 needs a separately built `.dylib` (see [Native macOS ARM64 code mods](#native-macos-arm64-code-mods)). Leave it out for a mod that is only data |
| `enabled` | whether the mod is applied the first time the game sees it |
| `restart` | whether changing it needs a fresh process. Data overrides default to `true`, because the game reads most of what they change while it starts; code mods and `audio` default to `false` |
| `legacy_setting` | an older settings key to read the player's choice from, once |
| `replay_data` | `false` keeps the mod's `mod-data/<id>/` out of the replays made with it (default `true`: a code mod's folder is copied into the replay), below |
| `data` | what the mod changes on the disc, below |
| `assets` | images the mod replaces by name: an entry each, or the name of a directory holding them, below |
| `textures` | a directory inside the mod holding a texture pack, below |
| `cards` | cards the mod adds after the disc's 722, and changes to the disc's own cards, below |
| `audio` | songs, XA clips and sound effects the mod replaces with WAV or Ogg files, below |
| `fusions`, `equips`, `rituals`, `drops`, `decks` | changes to the duel's rule tables, below |
| `chest_overflow` | how many copies of a card the chest keeps, and the starchips each one past that is worth, below |
| `terrain_bonus` | what each terrain gives each monster type, in place of the disc's +500 and -500, below |
| `equip_bonus_default` | what an equip adds when no `equips` entry sets its bonus, below |
| `trap_thresholds` | the attack each of the six attack traps stops, below |
| `passwords` | each card's password and starchip price on the Password screen, below |
| `limits` | the numbers the game caps (ATK and DEF, life points, starchips, the chest, the records) and the cards a won duel deals (`card_drops`), below |
| `guardian_stars` | the stars' names and icons, stars 11 to 15, and what each star gets against each other, below |
| `attributes` | the six retail attribute names, and new monster attributes from the port's attribute bank, below |
| `fields` | the six retail field names, and new named fields with an optional board picture, below |
| `card_text_colors` | the color a card's name, description and guardian star are written in on its details, below |
| `palette_ramps` | the game's eight text color ramps, and ramps of the mod's own for its code to draw with, below |
| `starter` | the forty cards a new game begins with, one deck or a list of them, below |
| `packs`, `pack_shop` | card packs sold for starchips on the Password screen, and the shop's rules, below |
| `title`, `menu` | the title screen, and its two menus: their entries, buttons of the mod's own and their background, below |
| `text`, `font` | a translation of the game's text, and fonts for letters it has none of, below |
| `ai_levels` | how strong the AI plays for each duelist, by a word (`"easy"`, `"normal"`, `"hard"`), a number or single settings: [How strong each duelist plays](#how-strong-each-duelist-plays) |
| `on_for` | a key of the *other* mods' manifests, for a mod that is there to read it (`yfm.manifests`, [Script mods](#script-mods-experimental)): it is on where an enabled mod has something under that key, unless the player chose. Nothing of that is stored, and while it is so its undeclared setting `on_for_others` is 1. In a modpack, where every mod is on, the same holds if one of the pack's mods has the key. AI Hard Mode's is `"ai_levels"` |

`version`, `author` and `description` are displayed in the manager. Version
bounds in `requires` are checked before activation. API 3 also supports
`min_api`, `game`, `requires`, `after`, `conflicts`, `priority` and declarative
`settings`; see [the API 3 guide](mod-api-3.md) for schemas and examples.

Any other top-level key is a warning beside the mod in the Mods window, with
the key it most likely meant: a manifest that says `"libary"` or `"texture"`
would otherwise load a mod that does nothing, without a word
(`unknown key 'libary' (did you mean 'library'?)`). `enabled`, `restart` and `replay_data`
that are not `true` or `false` are warned about too. A warning never stops
the mod loading; the manifest keeps its warnings for the whole session,
however often the mod is applied.

Numbers must be whole (`1e3` is fine, `1.5` is an error); arrays and
objects nest at most 64 deep. A number may be hexadecimal with its `0x`
(`0x270F` is 9999), and leading zeros are decimal (`010` is 10, never
octal); the same goes for a number written as a string (`"at": "0x5D800"`).
A hand-written `mod.json` may also have comments, `// to the end of the
line` or `/* across lines */`, wherever a space may go, and a comma before
a closing `]` or `}`. None of that is plain JSON: the game and the FM
Editor read it (the editor's Save writes the file back as plain JSON,
without the comments), but other JSON tools may not. Before the release
after v0.3.0 the game refused a `mod.json` with comments, `0x` numbers or
leading zeros, and left the mod out.

Two folders in one mods directory with the same `id` do not replace each
other: the first by name is kept and says which one was left out. Across
directories the player's copy still replaces the shipped one.

### Which game a mod needs

A game that does not know a key, or a value of one, plays the mod without
it: an unknown top-level key is a warning, an unknown value inside one is at
most a note, and the rest of the mod loads. That is a half-working mod. So a
mod that uses something newer than the oldest game it should run on says so
with `min_api`, and a game whose mod API is lower refuses the whole mod,
data mods included, with a line in the Mods window: `needs a newer game: mod
API 11, this one has 10. Update the game`. A code mod's `api` (below) is
checked as well, when it starts.

| `min_api` | Game | What a mod needs it for |
|---|---|---|
| 9 or less | v0.2.0 | everything not listed below; added cards, duelists, starter pools, packs, the title's menus |
| 10 | v0.2.1-preview.1 | `card_text_colors`; a card's `monster_effects` or `trap_threshold`; an equip's `bonus_attack`/`bonus_defense`; a pack's `image_style`; an added card (`copy`) of another kind than its base (a monster made a magic card, a magic card a monster or a trap), or whose `model` or `effect` is a card's name; the `MEMORIES_EVENT_MONSTER` event |
| 11 | v0.3.0 | `assets`, `ui`, `card_layout`, `palette_ramps`; a card's `tags`, or a `frame` of `Gold`, `Green`, `Pink` or `Blue`; a monster effect's `for_each`; `{"remove": "all"}` in `fusions`; a ritual of other than three tributes, or with `tributes_from` `hand` or `both`; the title's `images`, a `scale` in `title` or `menu`; the `limits` `deck_copies`, `swords_turns`, `crush_card`, `spellbinding_circle`, `shadow_spell`, `rank_score`, `starchip_prize` and `new_game_starchips` |
| 13 | the release after v0.3.0 | the `limits` `card_drops`, a lock on the cards a won duel deals ([card drops](card-drops.md#a-mod-that-sets-it)) |
| 14 | the release after v0.3.0 | `tower`; a duelist's `tower_only`, or `unlock` `tower`; a menu item's action `tower` ([Tower mode](tower-mode.md)) |
| 15 | the release after v0.3.0 | `card_types`: renamed retail types, new monster types and their per-type icons |
| 16 | the release after v0.3.0 | mod-defined card attributes (`attributes`) |
| 17 | the release after v0.3.0 | a duelist's `bust` or `replace_bust`; a tower story's `"expression"` by name ([More duelists](more-duelists.md#bust--the-large-character)) |
| 18 | the release after v0.3.0 | the card frames' keys ([Frame styles](#frame-styles-and-the-rules-that-pick-them)): a card's `frame_style`; `card_layout`'s `default_styles`, `atk_label`, `dfd_label` and `type_label`; in a `frame_styles` entry `hand`, `hand_image`, `field_image`, `field_back_image`, `back_image`, `library_icon`, `full_bleed`, `atk_label`, `dfd_label`, `type_label`, `digits`, or a part of its own (`title`, `stars`, `attribute`, `spell`, `art`, `atk`, `def`); a `hide`, `hidden`, `show` or `color` on a card part; `digits`' own `atk` and `def` |
| 20 | the release after v0.3.0 | `fields`: renamed retail fields, new fields and their pictures; a monster effect's `"do": "change_field"` |
| 21 | the release after v0.3.0 | `models`: battle models the mod adds ([Battle models](#battle-models-monsters-the-disc-does-not-have)), a model entry's `texture_pages`, and a card's `model` naming one |
| 22 | the release after v0.3.0 | for a code mod, `packet_area` ([below](#packets-of-the-mods-own-api-22)); nothing in mod.json |
| 23 | the release after v0.3.0 | a `menu`'s `slide`; for a code mod, the mouse, the overlay's pictures and `clip` (`api` 23, [below](#code-mods)) |
| 25 | the release after v0.3.0 | a frame style's `atk_label` or `dfd_label` picture on a style that keeps retail's frame (no `image`, or `"full_bleed": false`): it replaces retail's own "ATK"/"DFD" caption; a `digits` strip on such a style, in place of retail's digits ([Frame styles](#frame-styles-and-the-rules-that-pick-them)) |
| 26 | the release after v0.3.0 | a card's `variant_permille` and `variant_label`: alternate versions of a retail card ([Variants](more-cards.md#variants-alternate-versions-of-a-card)) |
| 27 | the release after v0.3.0 | a frame style's `stars` picture, `game_frame` and `parts_over_art`, a `color` on the ATK/DFD labels and digit strips, and a card's `art_transparent` (card_layout, [Frame styles](#frame-styles-and-the-rules-that-pick-them)); a `card_layout` of `frame_styles` alone, which no longer replaces another mod's layout ([Layouts of several mods](#layouts-of-several-mods)) |
| 31 | the release after v0.3.0 | a variant of a card another entry added: its `copy` is that card's identity, `"mod-id:key"` ([Variants](more-cards.md#variants-alternate-versions-of-a-card)) |
| 32 | the release after v0.3.0 | a card's `finish`, a foil shimmer over the card in its big view ([The manifest](more-cards.md#the-manifest)) |
| 33 | the release after v0.3.0 | a frame style's own font for the card's name: `title`'s `font` and `font_size` ([Card layout](#card-layout-repositioning-or-hiding-the-big-card-display)) |
| 34 | the release after v0.3.0 | monster effects `battle_immunity` and `piercing`, and a face-up effect's `conditions` ([monster effects](monster-effects.md)) |
| 36 | the release after v0.3.0 | for a code mod, the [link between two devices](#the-link-between-two-devices-api-36); nothing in mod.json |
| 37 | the release after v0.3.0 | `text_capture(host, 2)`: text only, the keys that are not text stay the game's; and the [duel seams](#the-duels-seams-taking-over-how-a-duel-is-shown-api-37), the places a mod can take over how a duel is shown, with what they use (`Cards_ArtFile`, `CardLayout_Spec`, `FusionHelper_Step`) |
| 38 | the release after v0.3.1-preview.4 | a model entry's `glb`, with its `size`, `turn`, `follow`, `light` and `clips`: a 3D model of any size ([Models of any size](#models-of-any-size-glb)); a duelist's `cheat_unlock` ([More duelists](more-duelists.md)) |
| 39 | the release after v0.3.1-preview.4 | `ai_levels`, [how strong each duelist plays](#how-strong-each-duelist-plays), and `on_for`, a mod that is on for those with a key it reads |

The FM Editor writes `min_api` on save as the lowest one of these that has
everything the mod uses, never lowering one written higher, and its Mod
info tab says which game that is and why (`tools/pc/fm_editor/compat.py`).
External `packs` files are inspected too, without rewriting them. An unreadable
or malformed file is an error in Conflicts and leaves the compatibility
requirement explicitly incomplete until fixed.
A mod written by hand should do the same. A release that adds a mod.json
feature an older game would leave out raises `MEMORIES_MOD_API`
(`src/pc/mods/mod_types.h`), lists the feature here and in `compat.py`,
and keeps every lower `min_api` loading.
API 12 (v0.3.0 too) added no mod.json feature, only a code mod's sounds.
When tagging the first release past v0.3.0, replace the unreleased descriptions in
the table and add that tag to `compat.RELEASES`; do not assign an unchosen
release number in advance.

### While a replay plays, and what makes a mod look-only

A player's replay (`.yfmreplay`, [Replays](replays.md)) plays with the mods it was recorded with, whatever the player
has on. Two things change for a mod while one plays; neither needs anything from the mod:

- **`setting` and `set_setting` see the replay's copy.** The mod's options are the values the replay had
  (`mod.<id>.<key>`, and the load order), and a key the replay did not have reads as not set: the player's own
  values of the mod are not seen. `set_setting` changes that copy only: nothing a mod sets during a play reaches
  the player's `settings.txt`. A variable `MEMORIES_MOD_<ID>_<KEY>` is still read first, as ever.
- **`open_data` is the replay's folder.** `mod-data/<id>/` resolves under `replays/.playing/mod-data/<id>/`, which holds
  the files the recording copied from the recorder's own `mod-data/<id>/` (below), put there right before the mod's code
  starts (`MemoriesModInit`, or the first line of its script, whose `yfm.save` is the same folder), and anything the mod writes stays there: the player's own files are not seen or changed. A
  mod that reads an ini of its own, as Yamyi Mods reads its name colors, so plays with the recorder's ini; one that
  creates its default file when there is none does so there, when the recorder had none either.

**During a play, a mod's `mod-data/` is untrusted input.** The files `open_data` returns were made by whoever recorded the
replay: any bytes, as long as the file's size and CRC are right (the reader checks names, sizes and links, never what a file
says). A native mod parses them as it parses any file a stranger sends: with bounds on every line and number, no fixed
buffer for a line it has not measured (`fgets` into a buffer cuts a long line, and the rest of it is the next line), no
index from a number it has not checked, no trust in a section or a key being where the manual says. Nothing asks the
player; the replay just plays. The repo's own mod that reads its folder, Yamyi Mods' `card_name_color.ini`, was read for
this (every line is read with `fgets` into 160 bytes, numbers with `strtol` and a range, indexes against the counts they
index, names with `strncpy` into a terminated buffer) and a test plays a hostile ini of 400 000 bytes
(`player_replay_test.py`, `mod_data_hostile_ini`).

**What a replay carries of a code mod's `mod-data/<id>/`.** Every active code mod's folder is copied into the replay
when a recording begins: its plain files, the folder itself (one level: a folder inside it, a link or a
name Windows would not take, such as `nul.txt`, is left out and counted; a hidden file, `.DS_Store` on macOS included, is a
file like another and is copied), at most 16 MB a file and 16 MB, 64 files a mod and 256
files in all for the whole replay; over a cap, none of that mod's files are copied. A recording from boot keeps the
folder as it was when the mod's code started; one made at run time (F8) copies what is there, unless a file the mod **read**
(`open_data` with `"r"`) has changed since it read it (gone, or another size or time: none of the mod's files are copied), and
so has a file it looked for, did not find and kept its defaults for, if the player has added it since. A file a mod opens for
writing (`"w"`, `"a"`, or any mode with a `+`) is its own: saving a config is not a change. **Anything a mod keeps in `mod-data/`
that is the player's own** (a name, a token, content they made, anything they would not post) **is copied into every
replay they share unless the manifest says `"replay_data": false`**. Put such files outside what the replay should
carry, or set the key: the mod then has an empty folder (its defaults) in a play, and the play says so in one line
(`differs: mod-data: <id> (the mod keeps it out of replays)`) and, if it parts from the recording, in its notice. The
key is metadata like `restart`: it never changes whether a mod is look-only or counts. A mod whose files change what
is drawn or played should keep that configuration in `mod-data/` and leave the key alone: that is what lets a friend play
the replay as it was recorded.

The mods of a play are the replay's and cannot be changed from the Mods window until the game restarts.

A replay is made with some mods and played, at a friend's, with others. A mod only **changes how the game looks or
sounds** is not compared on a play from boot: it is *look-only*, when it has no code, no disc data or roster
folder (`duelists`, `decks`, `drops`, `portraits`) and no top-level key other than the metadata (`id`, `name`,
`version`, `author`, `description`, `min_api`, `restart`, `enabled`, `legacy_setting`, `replay_data`, `settings`) and `audio`.
Anything else, an unknown key included, makes the mod count: the replay then plays only with the mod on, and a
friend who lacks it is asked once before the replay plays. **A texture pack (`textures`) and named images
(`assets`) count, the HD pack with them**: the game reads some pictures back into its own memory, so a replay of
a duel made with a pack has other guest RAM without it, not only other frames (`notes/replays.md`, "Which mods are
look-only"). Keep a mod's sounds in a mod of their own when they should not be a condition of the replays made
with it.

## Data mods: no code at all

`data` is a list of entries, each naming a file on the disc by its retail
path (`"\\DATA\\CARD.MRG;1"`, as the game asks for it) or a raw sector
(`"lba"`), and either replacing it or patching bytes in it:

```json
"data": [
    { "file": "\\DATA\\CARD.MRG;1", "replace": "card.mrg" },
    { "file": "\\DATA\\WA_MRG.MRG;1",
      "patch": [ { "at": "0x5D800", "bytes": "26 25" } ] }
]
```

* `replace` names a file the mod ships. Named data files may be larger than
  the original: the port assigns a virtual disc extent and file lookup
  returns its position and exact byte size. The final sector is zero-padded;
  shorter replacements retain zero-filled sectors through the original
  allocation. Named replacements always require a restart, including when
  a manifest says `"restart": false`, because game and mod code cache file
  positions. The last replacement in startup load order wins, then patches
  apply on top. Competing replacements are reported in the Mods window,
  for named files and for raw sectors alike, and so are two mods patching
  the same bytes (the later one's bytes are the ones read; [When mods
  overlap](#when-mods-overlap)).
  Replacing a raw `lba` region needs a `sectors` count and must fit that
  allocation; an oversized raw replacement is rejected.
* The streamed files, `MASTER.XA` and `MOVIE.STR`, cannot be replaced or
  patched, by name or by `lba`: their sectors hold 2304 bytes of sound
  (MODE2 Form 2) where an override writes the 2048 of a data sector, so
  each sector would keep the tail of its old sound after the new bytes. A
  mod that tries says so in the Mods window and is not applied. Replace
  the sounds with [`audio`](#audio-songs-voices-and-sounds-from-files)
  instead; the movie's pictures cannot be replaced.
* `patch` writes `bytes` (hexadecimal, spaces optional) at `at`, an offset
  into the file, or into the sector when the entry names an `lba`. A run that
  crosses a sector boundary is fine. This is the shape the community's
  hex-editor tutorials are written in, so their offsets carry over directly
  (`modding-tutorial-gameplay-patches.md`).

Most of what the game's overlays hold is compiled into the port, so a patch
of an overlay's bytes on the disc reaches the port only where the port reads
them from memory as the console does. The campaign map's table of places,
exits, marker positions and cameras is one: it is read where the overworld
package puts it (`src/overlays/overworld/README.md`), so a patch of
`WA_MRG.MRG` at `0xFEC800 + 0x11A8` and `0x103B800 + 0x11A8` (before and after
the coup, 16 records of 66 bytes, `notes/overlays/campaign-map-records.md`)
changes the map. The FM Editor's Map tab writes those patches
([tools/pc/fm_editor](../tools/pc/fm_editor/README.md)). A save state holds the
table as it was in memory, so a state made without the map mod shows the
disc's map after loading, even with the mod on, until the game enters the map
again (`Main_RunCampaignMap` reads the overworld package each time it does).

The duel-effect bank is the other way round: it runs as native C only while
its bytes are the disc's. A disc patch that changes it is seen when the
package is read, and the delivered MIPS then runs in the interpreter, patch
included (`notes/pc-build.md`). The check happens at that read only, so a
code mod that writes into the bank's memory itself, after it is loaded, is
not seen and the native C still runs; such a mod patches the disc instead,
or sets `MEMORIES_DUEL_EFFECTS=interpreter` while it is developed. The
credits follow the same rule: the ending's 16-sector credits module at
`0x80180000` runs as native C only while its bytes are the disc's, a disc
patch of it is seen when it is read and then interpreted, and a code mod
that writes into its memory after the load is not seen; such a mod patches
the disc or sets `MEMORIES_CREDITS=interpreter`.

Named patches may address the expanded tail. They are checked against the
final selected replacement; a shorter replacement still allows patches
within the original file's byte length. Reads and raw patches at original
LBAs continue to address the original file's replacement prefix. A raw
patch crossing into the next file still affects that next file, rather than
the expanded tail. Code mods should obtain the effective LBA through
`host->disc_file_start` and use `host->disc_read` to read larger files.

Virtual allocation is bounded by the SDK's CD position format (last LBA
449849), the physical image's size, and other replacements. The port
reserves space for the largest enabled candidate for each file plus a guard
sector, so a failed mod can fall back without changing cached addresses.
Insufficient space rejects the replacement with a diagnostic; it never
silently truncates it. Save-state compatibility includes the replacement
contents and layout. Restart after changing replacement files.

Larger files do not automatically increase the game's model buffers or
change an MRG member's compiled offsets and transfer phases. Existing
record layouts continue to work; larger individual records require a loader
that requests and safely consumes their new layout. Higher-resolution PNG
textures already use texture packs, below. The implementation sequence and
remaining resource-loader work are in [the larger-file plan](larger-disc-files-plan.md).

Overrides stand in for the disc for every reader in the port: the drive
model, the bulk reads a mod makes, and the file lookup itself. Nothing on the
real disc image is touched, and removing the mod puts the game back exactly
as it was.

## Named assets: an image and the name of what it replaces

`assets` replaces one of the game's images with one of yours, named, with
nothing else to write: no directory to lay out and no `manifest.json`. The
engine already knows where every name sits on the disc, how wide it is, how
deep and which palette it is read through, so the mod only says which name
and which file:

```json
{
    "id": "my-ui",
    "name": "My UI",
    "assets": {
        "card_frames/frame_monster/column-0": {"image": "frames/monster-left.png"},
        "card_frames/frame_monster/column-1": {"image": "frames/monster-right.png"},
        "card_frames/level_star": {"image": "star.png"},
        "build_deck/cursor_bar": {"image": "cursor.png"},
        "duel/life_points_you": {"image": "life-points.png"}
    }
}
```

```
my-ui/
├── mod.json
├── star.png
├── cursor.png
├── life-points.png
└── frames/
    ├── monster-left.png
    └── monster-right.png
```

Each entry takes an `image`, a path relative to the mod's own directory (a
subdirectory is fine; a path that leaves the mod is refused), and an
optional `setting`, the key of one of the mod's `settings` that switches
that one image off, exactly as a pack entry's does.

### Or a directory, and nothing to list

`"assets"` may instead name a directory, and then the mod ships the pictures
rather than listing them: every PNG under it whose path is a name replaces
that image.

```json
{
    "id": "my-ui",
    "name": "My UI",
    "assets": "assets"
}
```

```
my-ui/
├── mod.json
└── assets/
    ├── build_deck/type_dragon.png       -> build_deck/type_dragon
    ├── card_frames/level_star.png       -> card_frames/level_star
    └── card_art/001.png               -> card_art/001
```

So `assets/build_deck/type_dragon.png` is `build_deck/type_dragon`: the path under
the directory, without `.png`. Nothing else is read, and nothing has to be
kept in step with the files — adding a picture adds the replacement, removing
it gives the image back to the disc. A file whose path is not a name is left
alone and counted in the mod's line in the Mods window, so a misspelt name is
told rather than silently ignored, and anything that is not a `.png` is
passed over. A directory that is empty, or not there yet, replaces nothing
and is not an error.

#### A directory for each part

A folder of the catalog switches with the mod's own setting of that name:
declare `attributes` and the player's switch takes `assets/attributes/...`
out, with nothing to nest.

```
my-mod/
├── mod.json                      settings: attributes, monster_type
└── assets/
    ├── attributes/light.png          switched by "attributes"
    └── monster_type/dragon.png       switched by "monster_type"
```

The name is read from the whole path either way, so a setting named after a
folder cannot change which image a file stands for.

To put several folders behind one switch, name a directory after the setting
and keep the names under it, as an entry's `"setting"` does:

```
my-ui/
├── mod.json                              settings: hd_art, hd_ui
└── assets/
    ├── hd_art/card_frames/level_star.png     switched by hd_art
    ├── hd_ui/monster_type/dragon.png         switched by hd_ui
    └── card_art/001.png                     no setting, always on
```

The whole path is tried as a name first, so a directory that is also a
folder of the catalog (`assets/card_art/...`) keeps meaning that folder; only
when the rest of the path is a name as well does the first part count as a
setting. A player turning the part off in the Mods window takes those
pictures out without a restart, exactly as a pack's entries go.

The two forms do the same thing and a mod picks one: the object when it wants
a `setting` on one image or its files laid out its own way, the directory
when it would rather just drop pictures in and switch them by folder. The FM Editor reads both, and writes
into the directory a mod already ships rather than converting it. A name the catalog does
not hold is an error naming it, not a silent no-op, so a typo is found when
the mod is applied rather than looked for on screen.

Everything the next section says about a pack's images holds for these:
any size, resampled at the console's resolution and sampled at its own at
Internal 2x and up, the palette rule, the alpha rule, and the load order
when two mods replace the same image. A mod may carry both `assets` and
`textures`; its own `assets` are applied over its own pack, and a mod later
in the load order still wins over both.

### The names

`docs/asset-catalog.json` is the catalog: every name with the geometry the
engine reads it by and a line saying what it is. `tools/pc/asset_catalog.py`
generates it, and `src/pc/render/asset_catalog.inc` beside it, from the same
layouts `tools/pc/extract_images.py` extracts by, so the two can never
disagree about where an image lives; `make check-asset-catalog` verifies the
tracked pair is current.

The folders are the parts a mod thinks in, not the shapes the disc keeps
them in: a card's picture, its thumbnail and its name plate share one record
on the disc but are three things to replace, so they are three folders.

| Folder | What it holds |
|---|---|
| `card_art/NNN` | the picture on a card |
| `thumbnails/NNN` | the small picture in the duel hand and on the field |
| `nameplate/NNN` | the card's name, written |
| `card_frames/...` | the card panel: the six frames, the card back, the level star, the ten ATK/DEF digits and the five words |
| `attributes/...` | the eight attribute balls |
| `star_guardians/...` | the ten Guardian Star symbols |
| `monster_type/...` | all twenty-four monster type icons, `dragon` to `equip` |
| `build_deck/...` | the Build Deck and Trade screens: the ATK and DEF marks, the count digits in six colors, the eight sort icons, the CHEST and ORDER boxes and the cursor bar |
| `duel/...` | the duel's HUD: the FIELD box, both life points panels and the turn arrows |
| `UI/...` | the sprites nearly every screen draws from one shared sheet: the pad glyphs, the arrows, the starchip, the DECK box, the 1P/2P badges |

Every name is one picture: a sprite cropped to its own rectangle of the
sheet it sits in, read through the one palette it is drawn with. The
screens' sheets themselves are not named, nor the duellists' portraits or
the story's scenes -- a column of a sheet is a slab many sprites share, and
each of its palettes is the key to a different set of them, so there is no
one picture to replace. A mod that wants those uses a texture pack, which
can address any words at all (below). The crop is per texel, so repainting
`monster_type/zombie` leaves the icon beside it in the same word alone, and
a sprite can be replaced without touching the screen around it.

A sprite is named for what it is, not for where it sits: the monster type
icons are `monster_type/dragon` to `monster_type/equip`, the Guardian
Stars `star_guardians/mars` to `star_guardians/venus` in the game's own
numbering, the sort icons `build_deck/sort_card_number`, `sort_attack` and the
rest by the order each one sorts the list into. A few are numbered because
nothing else would be honest: the turn arrow's eight frames
(`duel/turn_arrow-00`) are one picture's animation, and `build_deck/panel-NN`
is the Build Deck screen's furniture, which has no names of its own beyond
`build_deck/chest_box` and `build_deck/order_box`.

One name can stand for several readings of the same picture. Every
`card_frames` name covers all ten card UI packages the disc repeats — the Build
Deck screen's, the Library's, the Password screen's and one per duel terrain
— so a single `card_frames/level_star` repaints the star everywhere it is drawn.
The count the Mods window reports for such a mod is the images it replaced,
which is larger than the entries it wrote.

The images the names stand for are the game's own, so a mod ships painted
images or a way to make them from the player's disc, never the originals.

## Texture packs: images by origin

A mod may carry a `textures` directory: PNGs named by where their images
come from on the disc, with a `manifest.json` describing each one, exactly
what `tools/pc/extract_images.py` writes (`notes/pc-build.md`, "Images from
the disc"). Extract the family you want to repaint (`cards`, `portraits`,
`sheets` for the screens, `scenes` for the story's pictures, or `--assets`
for what a capture drew), paint over the PNGs, and point a manifest at the
directory:

```json
{
    "id": "hd-portraits",
    "name": "HD portraits",
    "textures": "images"
}
```

While the mod is applied, every upload the game makes from the disc is
traced to its bytes (`src/pc/render/texture_dump.c`), and the words an image
of the pack covers get its pixels in a shadow of VRAM; a primitive that
samples them through the palette the image was extracted with takes them
from the shadow instead (`texture_pack.c`). A pack image may be any size:
at the console's resolution it is resampled to the texture's own size, and
at an internal resolution (View > Internal 2x, 4x; `notes/pc-build.md`) it
is sampled at its own, so a bigger image shows its detail there. The
palette rule is what keeps a sprite the game draws through several
palettes (a selection bar, a greyed icon) looking right: only the palette
the image was made for is replaced. A pack may carry the same words
several times, one entry per palette (the `sheets` family writes a screen's
sheet once per way the game reads it), and the entry whose palette the
primitive uses is the one drawn; at the console's resolution only the first
of them shows, the scaled picture shows all. The packs of every enabled
mod add up. The extracted images themselves are the game's, so a pack
ships painted images or a way to make them from the player's own disc,
never the originals. The FM Editor's Art tab
([tools/pc/fm_editor](../tools/pc/fm_editor/README.md)) writes such a pack
for card pictures and thumbnails, a PNG at a time, and its Map tab for the
campaign map's sprites (the marker, the arrows, the name panel) and the
textures of its terrain.

A pack image does not need the extracted image's shape either: it is
stretched to the texture's width and rows (the crop's width, below), so a
4x image of a 102x96 card art is 408x384, and a wider or taller one is
squeezed to fit rather than cropped. With the OpenGL renderer an image
wider or taller than the driver's largest texture (`GL_MAX_TEXTURE_SIZE`,
16384 or 32768 on most) is averaged down to that size, with a line on the
console, rather than drawn black.

A pack's PNG is read when the game first uploads the words it covers, or
first draws them through its palette, and is given to them before the next
frame, as it always was. The reading itself happens on one thread per core
but one (3 to 8; `MEMORIES_PACK_THREADS=<n>` sets it, 2 to 16), side by
side, and the main thread waits only for what that frame asked for; when
an image is given to the first entry of some words (the head), the other
entries of the same words (their other palettes) are read ahead, before the
game draws them, since a screen typically draws its sheets through those
palettes later, all at once. Entries naming the same PNG with the same
size and crop share one read. A read ahead is not used until the game asks
for it, so nothing drawn changes, only when the frame has to wait. What is
read ahead and not yet used is kept up to 192 MB (96 MB on Android, 48 MB in
a 32-bit build); `MEMORIES_PACK_READ_AHEAD=<megabytes>` sets that, 0 reads
nothing ahead.
Every image the game has used stays in memory while the pack is applied:
4 MB for a 1024x1024 PNG. With the Forbidden Memories HD pack at Internal 4x
(the mod-3d-monsters replay, Windows), entering the Build Deck held one frame
213 ms and a duel's first frame 120 ms when the PNGs were read one after
another on the main thread (413-523 ms on a Snapdragon 888 phone); read
this way the longest wait is 22 ms, for the Build Deck's own sheets, which
come up the frame they are wanted, and every wait of the replay adds up
to 124 ms instead of 609. A sheet drawn through many palettes is the
costly case: each palette is its own PNG of the whole sheet, decoded and
kept whole.

In the scaled picture (Internal 2x and up) a pixel's alpha is how much it
covers: below 8 it is transparent, and anything less than opaque is mixed
over what lies beneath (after the game's own blending), so letters and
outlines can have smooth edges. At the console's resolution a pixel with
alpha below half is transparent and every other pixel is drawn, black
included; there a replaced texel keeps the
game's semi-transparency bit, as on the PS1, so opaque black is the word
0x8000 where the game's texel has that bit and the darkest red, 0x0001,
where it has not (0x0000 is the PS1's transparent color).

When two enabled packs replace the same image read the same way (the same
archive offset, size, depth and palette), the one later in the mods' load
order is drawn: the higher `priority` number, or the player's Order in the
Mods window, or the one that names the other in `after`. That holds however
the packs were applied, on Linux and on Windows alike, and the Mods window
lists each such image ([When mods overlap](#when-mods-overlap)). Entries of different
sizes at one offset are not the same image; which one a texel comes from
follows their size, not the packs.

### The pack's manifest.json

`manifest.json` is an array with one object per image. The texture pack
loader (`src/pc/render/texture_pack.c`) reads these keys:

| Key | Meaning |
|---|---|
| `file` | the PNG, relative to the pack's directory; `..` and absolute paths are refused |
| `archive` | the archive on the disc the offsets are relative to, as the extractor names it (`WA_MRG.MRG`, looked up as `\DATA\WA_MRG.MRG;1`) |
| `offset` | the image's first byte in the archive |
| `words` | its width in 16-bit VRAM words (1 to 1024) |
| `rows` | its height (1 to 512) |
| `bpp` | 4, 8 or 16: how the game reads the words |
| `clut_offset` | the palette's first byte in the archive; only used when `clut_entries` is not 0 |
| `clut_entries` | the palette's size (16, 256), or 0 for a 16-bit image without one |
| `stride` | words from one row to the next in the archive (default `words`) |
| `row_offsets` | instead of a stride, each row's byte offset from `offset`: a list of exactly `rows` numbers, or `null` |
| `crop_left` | the first texel of each row the image covers (default 0) |
| `width` | how many texels from there it covers (default: the rest of the row) |
| `setting` | the key of one of the mod's declared `settings`: the entry is used only while that setting is not 0 (below) |

The extractor also writes `alias` (what the image is), `height` (the rows
again), and `sheet` and `column` (where a sheet's column stands, for
`upscale_pack.py`); the game does not read them. Numbers are whole numbers,
as everywhere in a manifest.

A pack can come in parts the player switches on and off. Declare a `bool`
setting per part in `mod.json` and give each entry of a part its key:

```json
"settings": [
    {"key": "card_art", "label": "Card art", "type": "bool", "default": 1},
    {"key": "portraits", "label": "Free Duel portraits", "type": "bool", "default": 1,
     "description": "The opponents' pictures on the Free Duel screen."}
]
```

An entry with `"setting": "portraits"` is used only while that setting is
on; an entry without `setting` always is. The settings show in the Mods
window like any mod's, and changing one loads the packs again at once, with
no restart (unless the setting or the mod says `"restart": true`). A pack
with every part off is applied with no images. A `setting` the mod does not
declare is reported with the pack's other problems, and its entry used.

An entry the loader cannot use is left out and counted, and the Mods window
shows one line for the pack, for example `2 images could not be read
(first: cards/001.png); 1 image is outside the pack (first: ../x.png)`: a
file that is missing, a path outside the pack, measures out of
range, a `row_offsets` list whose length is not `rows` (the image is then
read with the stride), an entry without `file` or `archive`, a `setting` the
mod does not declare (the image is still used), or more than 65535 images in
all. Loading does not open the images (thousands of opens held the frame
for seconds on a cold disc), only checks that each is there. PNGs are
decoded the first time the game needs them; a file that is not a PNG, or
fails to decode, is reported on the console then (`cannot be read`) and the
original texture stays.

`tools/pc/upscale_pack.py` makes a pack of upscaled images from an extracted
set with Upscayl's command-line binary (Real-ESRGAN on the GPU): the same
files and manifest, enlarged (`--scale 4` by default, one to one with
Internal 4x; `--scale 25 --passes 2` is the Upscayl window's "5x, twice"),
with `mod.json` written beside them and, with `--zip`, the mod folder in a
zip that unpacks into a `mods` directory (the user directory's, for anyone
who downloads it). Several extracted sets make one pack (`--images` again
for each); entries whose pictures are identical share one file and one
upscale. A screen the `sheets` family knows but no dump has shown yet gets
its sheets at a guessed reading; to be sure of one, play it once with
`MEMORIES_DUMP_TEXTURES=<dir>` from a cold boot and pass
`--variants <dir>/assets.txt` to the extractor: every depth and palette the
run read a sheet with becomes a PNG of it. `--assets <dir>/assets.txt`
instead writes what such a run drew, as it cut it, for whatever no family
covers. Keep the scale in proportion: the game holds a pack's images in
memory at full size, and a 128x256 sheet at 4x is 2 MB. `--cuts
<dir>/assets.txt` makes the upscale treat each piece the game cuts from a
sheet (a box's slices, the field's tiles, glyphs) as its own picture, so
no line shows where pieces meet.

The first attempt at a full HD pack, the problems it met and why its
result was not published are in `notes/image-remaster.md`: read it before
making another.

## Cards: more than the disc has

A mod may add cards with a `cards` list, no code needed. Each new card is a
copy of a retail card, which lends it its 3D model, fusions and effect; its
name, picture, text, stats, type, level, attribute and guardian stars can be
its own:

```json
"cards": [
    { "copy": "Kuriboh", "name": "Dingus Shmingus", "art": "images/dingus.png",
      "description": "A round and cheerful fellow who has never once been on time.",
      "level": 7, "attribute": "Fire", "stars": ["Moon", "Venus"], "attack": 2500 },
    { "copy": "Kuriboh", "count": 100, "name": "Kuriboh {n}" }
]
```

The cards take the ids after 722, in the mods' load order, and work
in the Library, Build Deck, duels, rewards, trades and saves.
An `art` PNG bigger than the card's 102x96 picture (408x384 is 4x) is also
drawn at its own resolution when the internal resolution is above 1x, with
no texture pack needed.
[More cards](more-cards.md) has every key, how a new card is won, where what
the save holds of them is kept, and how the port does it. Like data
overrides, a mod with cards needs a restart.

An entry with `replace` instead of `copy` changes a card of the disc in
place: the same keys, without `count`, and no new id.

```json
"cards": [
    { "replace": 1, "name": "Bulbasaur", "art": "images/bulbasaur.png",
      "description": "A strange seed was planted on its back at birth.",
      "type": "Plant", "attribute": "Earth", "attack": 1180, "defense": 1150 }
]
```

The name plate on the card's picture is set from the new name, as for an
added card, unless the entry has a `title` PNG.

A monster's `monster_effects` make it do something on the field: on summon,
on flip, at its owner's draw, before a battle, when destroyed or while face
up, a magic card's effect, a boost, healing or damage, which `for_each`
makes once per face-up monster counted ("+300 for each Dragon on your
field") ([Monster effects](more-cards.md#monster-effects)). A `description` may
hold icons and colors ([Card text codes](more-cards.md#card-text-codes)).

## Battle models: monsters the disc does not have

The disc has one battle model for each of its 621 monsters: a record of
`MODEL.MRG` that holds the model, its textures, its attack choreography and
its voice. A mod may add more with `models`, without giving up any of the
disc's, and a card names one with `model`:

```json
"min_api": 21,
"models": [
    { "name": "pikachu", "file": "models/pikachu.mrg", "base": "Mystical Elf" }
],
"cards": [
    { "copy": "Kuriboh", "name": "Pikachu", "model": "pikachu" }
]
```

The card then fights as that model in the battle presentation, stands as it
on the field with 3D Monsters on, and turns in the Library's model view. A
replaced card of the disc may take one too (`"replace": 1, "model":
"pikachu"`).

* `name` is what a card's `model` says. A model's name comes before a card's
  of the same name; two mods with a model of one name: the later one in the
  load order wins.
* `file` is one record, in the disc's own layout (below): at most 276
  sectors, 565,248 bytes. A shorter file reads as zeros to the end of the
  record; a longer one is refused, and the mod with it.
* `base` (optional) is a monster of the disc the model stands in for where
  the game looks a model up as a card: the battle's opening and the attack's
  sound treat a Spellcaster base differently, and a card made a monster
  without `stars` takes the base's guardian stars (the Sun and the Moon
  without one). A model without a `base` is looked up as Blue-eyes White
  Dragon (card 1).

A mod may add as many models as it likes: up to 32,767 in all, past which a
model id no longer fits (`CARDS_MODEL_MOD_FIRST`, `src/pc/cards/cards.h`).
Nothing of the disc moves for them: a model's record stays in its mod's
file and is read from there when it is wanted, by the battle (into a window
of two records past the disc's end, one for each battle slot, which the
drive reads as it reads `MODEL.MRG`) and by 3D Monsters. A mod that replaces
`MODEL.MRG` whole (`data`) leaves them alone. A model whose file is gone or
has changed since the game started fights as its `base` (as Blue-eyes
without one), and 3D Monsters stands the base, until the next launch.

A model that is broken does the same: the port looks each over the first time it is wanted (`src/pc/models/model_check.c`), and the
log and the Mods window say what is wrong. It is refused for what would have the game read or write past the model, or never come back: its places,
polygons, animation rows, bank of sounds and work area have to lie where the game can follow them. What is only odd, such as polygons on a texture page that is not the
model's or a kind of primitive that the game does not know, is taken as it is, with a line in the log (`MEMORIES_LOG=mods`). Neither an attack's own code nor the metadata is
looked at.

A 3D battle waits for its models: for row 6 (the fall) of the one that loses, for the attack's row and for its code to say that it is over. Where one of
those never comes, a battle with a mod's model that has been in one step for about a minute goes on to the fade-out that ends every battle, and the log says in which.
(The player may also leave any 3D battle with Circle.) The duel worked out the blow before the battle began, so its result is the same.
A model with very many polygons is drawn from the mods' own memory when the frame's 140,000 bytes might not hold it.

Like data overrides, a mod with models needs a restart. Models take their
places in the order the mods load, so a model's place is not fixed from one
set of mods to the next: cards name models, never their places.

### The record

A record is read in seventeen stages (`func_80056D7C`,
[high-memory load addresses](high-memory-load-addresses.md#model-record-phase-map)):

| sectors | what |
|---:|---|
| 96 | the model and its animations, loaded where the slot's model data goes |
| 48 | texture pixels, 64x16 a sector, into the slot's 256-pixel-wide VRAM column |
| 2 + 1 | the palettes (256x8) and one more VRAM row |
| 16 | stance 0's own texture pixels; then 1 sector and 16 for stance 1 |
| 10 x 4 | the variant control module for slot 0 and slot 1, stance 0 and stance 1 |
| 2 x 2 | the primary control module for slot 0 and slot 1 |
| 1 | the slot's sound sequence bank |
| 50 | the voice: ADPCM samples |
| 1 | metadata |

The control modules are MIPS code built for their slot's addresses
(`0x8013A000`/`0x8013B000`, `0x8017A000`/`0x8017B000`). The port runs the
disc's as the decomp's C (but for a few variant shapes still being ported),
and anything else in its interpreter
(`src/pc/guest/mips.c`), which is going away ([Attack code: C, not
MIPS](#attack-code-c-not-mips)). A disc record is a starting point. Card C's (a monster: cards 301-350, 651-700 and 721 have
none) is record number C - 1, from which take 50 when C - 1 is 350 or more,
another 50 when it is 700 or more and another 1 when it is 721 or more; the
record is the 276 sectors from `MODEL.MRG`'s start plus 276 times that number.

A record holds as much as the disc's models take: 192 KiB of model data,
the texture column of one slot, eight palettes. The disc's models use
nearly all of the model data already (Dark Magician 110 KiB, the biggest
all 192 KiB with its work area).

### Bigger models

A model may have more model data than a record holds: its `file` is then
the model data, in whole sectors, followed by the record's other 180
sectors (from the 48 texture sectors on, as the table above lists them). A
file longer than 276 sectors is taken as one: 277 to 692 sectors, so 97 to
512 sectors (1 MiB) of model data, its first word the data's size as in a
record. Nothing else of the manifest changes.

```text
record (276 sectors):  [ model data, 96 ][ the other stages, 180 ]
bigger model:          [ model data, up to 512 ][ the other stages, 180 ]
```

The battle parses the model data in an arena of its slot's own past the
console's RAM, and draws the model into a room of its slot's own as well
(`src/pc/cards/battle_models.h`), against any opponent, besides the frame's
shared 137 KiB.

**A bigger model may have 13,000 shaded triangles**, or as many other polygons
as take no more than 520,000 bytes of GPU packets a frame:

| polygon | bytes | the most of them alone |
|---|---:|---:|
| flat triangle | 32 | 16,250 |
| shaded triangle | 40 | 13,000 |
| flat quad | 40 | 13,000 |
| shaded quad | 52 | 10,000 |

(8 more for one with a texture window.) The limit is the same on every machine
and with every setting, so a model that loads for you loads for everyone. Up to
v0.3.1-preview.4 it was 107,519 bytes, about 2,600 polygons. The disc's models
take 29 KiB for most and 62 KiB for the biggest. Its limits are the game's own
besides: 58 animated parts, 60 units, 65,535 normals, and 1 MiB of model data,
in which triangles that share their corners take the least room. A model past any
of them fights as its `base`; the Mods window says why beside the mod the first
time the model is wanted, and so does the log (`MEMORIES_TRACE=mods`). The
palettes are a record's.

What it costs, on a server's processor with other work beside it, in the battle's
own time a frame (a battle has 33 ms for each):

| polygons | Internal 1x | 2x, 3D models on the GPU off | 2x, on |
|---:|---:|---:|---:|
| 822 (Dark Magician) | 8 ms | 4 | 2 |
| 5,000 | 12 | 9 | 5 |
| 13,000 | 24 | 21 | 7 |
| two of 13,000 | 30 | 42 | 13 |

Those are medians. A fight's slowest frames come as its monsters fade in, each polygon
drawn twice: on the same server, busier, the worst of a whole fight at 2x were 30 ms with
the 822 polygons, 129 with 13,000 and 155 with two of them, on (44, 124 and 197, off).

So a model of many polygons is for players whose picture draws it by the GPU; at 1x,
and with that off, a weak machine will show it slowly.

The two rooms are the first 2 MiB of the mods' packet area (`host->packet_area`),
set aside when a mod with a bigger model is loaded: other mods then share 6 MiB
of it, not 8, until the game is started again, also when that model is refused
later or its mod is turned off.

#### Texture pages of its own

A bigger model may also bring more texture than a record's: `"texture_pages":
N` (0 to 8) in its `models` entry, and N pages after the record's other 180
sectors, 16 sectors each (a page is 64 by 256 halfwords of VRAM, the rows
one after another). A model with pages has 96 sectors of model data at
least, so a record-sized model with pages is a bigger model with 96.

```text
with pages:   [ model data ][ the other stages, 180 ][ page, 16 ] ... N pages
```

A polygon names its texture page as the model authors it, and the game moves
it to the slot's place: a record's polygons use pages 10 to 13 of the lower
row (the record's 48 + 16 texture sectors). A model's own pages are, in
order, 14 and 15 of the lower row, then 10 to 15 of the upper row: with all 8,
12 pages against a record's 4, three times the texture. A polygon on a page
reads that page and, at 8 bits, the next one too (an 8-bit page is 128
halfwords across), at 16 bits the next three; a page below 10 cannot be
moved, so a polygon there, or on a page the model does not bring, or whose
page word has any of bits 10-14 set (the texture bank, which the game puts
there itself), is refused by the check and the model fights as its `base`. The upper row's last 16
lines hold the slot's palettes, which the game tints as it draws: leave
them unused in an upper page. A picture or palette the model data carries
(a type-2 unit) must lie in the slot's own block (a picture at x 640 to 895
as authored, which the game moves to the slot's 256 columns, and y 256 to
511; a palette in rows 248 to 255 once moved) or it is not uploaded, and
refused. The check holds every bigger model to these pages and blocks,
with texture pages of its own or without.

The slot then draws from a texture bank of its own (17 for slot 0, 18 for
slot 1; `src/pc/render/soft_gpu.h`): the record's block and palettes as the
game leaves them in VRAM, copied in each frame the slot draws, and the
pages. The OpenGL picture then uploads that bank again on a frame whose
palettes changed (a megabyte).

3D Monsters stands a bigger model's `base` on the field: the field's ten
monsters share the frame's packets, and a bigger model there is a follow-up.
A save state taken with a bigger model in a battle slot carries its arena
(3 MiB more for the two slots, written once a bigger model is added), and one taken in
a battle the room that such a model draws into, whatever its polygons: 2 MiB with one in
slot 0, 1 MiB with one in slot 1 alone. It loads in a later version of the
game as any state does.

### Attack code: C, not MIPS

**The MIPS interpreter is going away.** A record's control modules (the
table above: four variant modules and two primaries) are PlayStation code.
The port runs the disc's modules as the decomp's C, compiled into the
game: the variant modules (the attacks), but for a few shapes still being
ported, and the primaries (`return 2`, or one of the five shapes of the ten
records that have code). After that, what the interpreter runs is a mod's
own: a module the mod changed or brought.
A later version then removes the interpreter. After that, a battle using such a module falls back to the
stand-in's sparks instead of the attack the mod wrote. No version is set
for it yet, and the warning below appears for as long as a mod needs the
interpreter.

**What the game says.** When a mod is applied, the game reads every
control module it brings or changes:
- a model's file (`models`);
- the records of `MODEL.MRG` that its `data` replaces or patches where a
  record keeps its modules (sectors 180 to 223).

It compares each with the disc's modules (`config/pc/model_gate.csv` and
`config/pc/model_retail.csv`) and with the rows code mods registered for
their own C ([below](#your-own-c-for-a-module-api-29)). This runs once
every mod has started, and again whenever a mod is applied or removed, so a
model pack and the code mod with C for its models count together in any
order. A mod with modules the interpreter would run shows one warning in
the Mods window, under its status, such as `3 attack modules in model
pikachu, MODEL.MRG card 1, 40 are MIPS code, which runs on an interpreter
that a later version removes`; the line also says how many a code mod's C
runs (`4 attack modules run native C from mod pikachu-c`, not a warning).
`MEMORIES_TRACE=mods` logs each of those modules and what it is:
- `the disc's code with other tables, interpreted, bytes 0xB10-0xB60`: the
  code is the disc's, and the mod changed the data the decomp's C reads
  there (the tables it indexes by the attack, or divides by). Data past
  the second offset is the record's own, and the C reads it from wherever
  the mod put it.
- `changed code, interpreted`: the code of a disc module, changed.
- `code no disc module has, interpreted`: a first word no disc module of
  that slot has.
- `native C from mod <id>`: a code mod's row covers it (not a warning).

The records are read as the game will read them, with every applied mod's
changes, so a mod that patches a record another mod changed is told of
that record's modules too. The battle logs the same for the module
in each slot when it first runs.
It also logs an attack whose command (a word of the record) picks an entry
past the ones the disc's table has: the interpreter runs that attack even
with the disc's code, and loading does not see it.

**What does not warn.**
- A module that is the disc's, unchanged.
- A module with the disc's code of a shape the port still interprets,
  whatever data follows that code: it is the port's to finish, not the
  mod's.
- A module changed only past its span. The decomp's C runs it, reading
  the mod's data.
- A module with no entry (its second word 0, as in a model file shorter
  than a record). The stand-in runs it, as before.
- A module an applied code mod's row covers: that mod's C runs it.

**What to do with a warning.**
- **Tables:** keep the disc's values in the bytes the log names, and put
  your own data past them, if the attack allows it.
- **Code:** give the game C for the module: [Your own C for a module (API
  29)](#your-own-c-for-a-module-api-29). `model_gate.py mod-migrate` starts
  you from the port's C for the disc's shape your module comes from, and
  makes all of it for a module whose changes the C reads anyway ([Moving a
  mod's attacks from MIPS to C](#moving-a-mods-attacks-from-mips-to-c)).

#### Your own C for a module (API 29)

A code mod can give the game native C for a model's control module. The
game then runs that C, not the module's MIPS, wherever the module's bytes
hash to the row the mod registered. The C replaces the interpreter for that
module, so the warning above goes away.

**The row.** In `MemoriesModInit`, fill a `MemoriesModelModule`
(`src/pc/mods/modapi.h`) and pass it to `host->model_module`:
- `size`: `sizeof(MemoriesModelModule)`;
- `kind`: `MEMORIES_MODEL_VARIANT` (the attack, 0x5000 bytes) or
  `MEMORIES_MODEL_PRIMARY` (0x1000 bytes);
- `slot`: `MEMORIES_MODEL_SLOT_A`, `_B`, or `_BOTH`;
- `identifier`: the module's first word;
- `span`: how many bytes from the slot base the hash covers, from 8 up to the
  module's size;
- `sha256`: the SHA-256 of those bytes, as 64 hex digits;
- `entry`: your C, `int32_t entry(uint8_t *context, int32_t command)`. It is
  called as the module would be: `context` is the work area the game hands
  the module, and `command` is >= 0 for a setup and < 0 for an update. It
  returns what the module returns.

The host function returns a token for `model_module_remove`, or 0 when it
refuses the row. The mod's status then says why: a `sha256` that is not 64
hex digits, a span past the module, a bound outside the span, no entry.
The game takes a copy of the row, so you need not keep the struct.

**Which calls it takes.** With no flags the C takes every call to the
module. With `MEMORIES_MODEL_BOUND` it takes only the commands a table
covers, as the disc's rows do (`config/pc/model_gate.csv`, `command_table`):
- `entries`, `table`, `stride`: a setup's command (taken `% modulus` when
  `modulus` is not 0) must be below `entries`;
- `field`, `index_width`: an update's entry, read at `field` of the work
  area, must name one of those entries. With `index_width` 0 it is a pointer
  to one of the `entries` entries of `stride` bytes at `table` (an offset
  from the slot base). With 1, 2 or 4 it is the command itself, stored in
  that many bytes. This side of the bound only matters for an attack your
  C did not set up (one set up before your mod was on, or by the port).
  `field` lies in the work area the module is handed: below 0x1000 for a
  primary, 0x5000 for a variant (the disc's reach 0x4A64), and is aligned
  to what is stored there (4 bytes for a pointer, as MIPS's `sw` stores it).

Any other call does not run this C: it gets the port's own handling of the
module (today the interpreter; the sparks stand-in once the interpreter is
removed). An attack your C set up finishes on your C: its updates run your C
whatever `field` holds, even if the mod is turned off before its last
update. An attack something else set up finishes on what set it up, even if
your mod is turned on during it. A loaded state ends that claim: the
state's attack was not set up here, so its updates go by the bound and,
past it, to the module's own code. That is why a module's own MIPS must be
safe to run (below).

**Disc first.** For each slot, the game looks in this order:
1. rows flagged `MEMORIES_MODEL_OVER_DISC`;
2. the disc's own rows (and a primary that is `return 2`, which the game
   answers itself);
3. the other mods' rows;
4. the port's own handling of the module (today the interpreter; the sparks
   stand-in once the interpreter is removed).

Unknown `flags` bits are refused, as are more than 16,384 rows registered
by all mods together (`MODEL_ROWS_MAX`; a `SLOT_BOTH` row counts twice).

So a row whose bytes are the disc's own (a record copied and left
unchanged in its span) keeps the oracle-checked C of the port. With
`OVER_DISC` the row goes first, and `MEMORIES_TRACE=mods` logs that it
"stands over the disc's C for shape N". Among mods, the one applied last
wins.

**Both slots.** The two slots hold different images: slot B's code is
relocated to 0x8017xxxx. You can register one row per slot, each with its
own entry, identifier and hash, as the port does with its slot B wrapper
(`src/native_overlays/model_variant_slot1`). Or you can register one entry
for both with `MEMORIES_MODEL_SLOT_BOTH`. That C finds its slot with
`host->model_module_base(host)`, which returns 0x8013A000, 0x8013B000,
0x8017A000 or 0x8017B000 inside an entry and 0 outside one. Its data is then
`(T *)(uintptr_t)(base + offset)`. Both slots' images must then hash the same
over the span.

**The record's data.** Past its code, a module's image holds the record's
tables, which the C reads where the game loaded them. The rules for each
kind of data:
- **A name of the module's range** (`D_8013A000` to `D_8013FFFF`,
  `D_8017A000` to `D_8017FFFF`), declared `extern`: the 32-bit and 64-bit
  Windows and Linux games bind it to that address, and `build_mod.py` pins
  it to that address for the Android and macOS games
  (`aarch64-translated`, `macos`), as their own data is. A name of the
  range your C defines (in any of its units) stays your C's own on every
  game.
- **`func_` names in those ranges** are never bound: that is MIPS code.
- **A `const` copy** in your C is only right for bytes inside the hashed
  span, which the hash keeps equal to the image.
- **A pointer row's table** must be the image's (`extern`, or found from
  `model_module_base`). The bound compares the work area's pointer with the
  slot base plus `table`.

**The game's functions.** Your C calls the game's functions by the names
they are exported under (`exports.txt` beside the SDK). In a mod, `rand` and
`srand` are the mods' own random numbers (`mod_libc.c`). The game's, which
a module's MIPS calls, are `Memories_Rand` and `Memories_Srand`. The
libgte functions `ccos` and `csin` are exported as `Psx_ccos` and
`Psx_csin`. Frames match the interpreter's only with the game's. Build the
port's C unoptimized, as the game does (`-O0 -fwrapv`): `#pragma clang
optimize off` before it (GCC: `#pragma GCC optimize ("O0")`), since
`build_mod.py` compiles a mod at `-O2`. The decomp's C keeps some of the
MIPS code's behaviour that only `-O0` keeps too: shape 109 writes a fourth
entry of a three-entry local array, which lands in the next local as on the
PS1 at `-O0`, and at `-O2` draws other frames (or, with `-fwrapv`, crashes).
`tests/pc/mod_fixtures/model_c54` builds the port's own C for shape 54 into
a mod this way, with a prefix header.

**A module that is only C.** The game still needs the module in the record.
It needs your identifier at +0 and a nonzero word at +4: for a module whose
word at +4 is 0 the game runs the sparks stand-in and never looks at a
mod's row. What follows is what the game runs with the mod off (today
the interpreter; once it is removed, the sparks stand-in). Make it MIPS
that is safe to run:
- **A variant** must end its attack: return 0 from the setup, 3 from an
  update to start the defender's dying animation, then 2. A variant that
  only returns 2 (`jr ra; li v0, 2`) never ends its attack, and the battle
  waits for ever. `tests/pc/mod_fixtures/model_both.c` gives the smallest
  such module (56 bytes: the identifier and 13 instructions) and C that does
  the same.
- **A primary** can be `0x03E00008 0x24020002` (`jr ra; li v0, 2`). The game
  answers such a primary itself, before any mod row without `OVER_DISC`, so
  its row needs that flag. No game code reads the first word as anything
but an identifier. Pick one no disc module has, at or above 0x10000, so
the logs tell yours apart.

**Checking it.**
- `MEMORIES_TRACE=model` names the C that ran each call `mod:<id>`.
- `MEMORIES_TRACE=mods` logs each row a mod registers
  (`<id>: model_module variant slot A identifier N span S sha256 H`) and
  each module the battle takes (`native C from mod <id>`).
- `MEMORIES_MODEL_MOD_C=0` leaves every mod's rows out, so the disc's C and
  the port's own handling run as without the mods' C. Use it to tell your C from
  your data.
- `tools/pc/model_oracle.py --mod <your mod's folder>` runs battles with
  your mod against the interpreter, frame for frame. It checks that
  `mod:<id>` ran where your rows cover the record (notes/pc-build.md).

**Versions.** Set `"min_api": 29` in `mod.json` and check
`host->api >= 29` before calling these entries. If the models are in a data
mod and the C is in a code mod, the data mod `requires` the code mod, so
the C is there whenever the models are.

#### Moving a mod's attacks from MIPS to C

`tools/pc/model_gate.py mod-migrate` does most of the above for a mod whose
models come from the disc's. It needs the disc (the game's own image: the tool
reads the modules your mod changes against it) and the port's C it starts from
(`src/native_overlays`), which **every release's SDK carries**: `sdk/tools/`
has the tool and `sdk/include/native_overlays/` that C (the decomp's own
source, no disc data), with its tables in `sdk/config/`. So you need no clone
of this repository: in the commands below, `tools/pc/` is the SDK's `tools/`
(`python sdk/tools/model_gate.py mod-migrate ...`, `sdk/tools/build_mod.py`,
`sdk/tools/model_oracle.py`; the report prints the commands as they are for
the tool you ran). The tables, the hashes of the rows and the C are those of
the game build the SDK came with, which is why the tool comes in the SDK and
not on its own: use the SDK of the release you play with.
`python sdk/tools/model_gate.py mod-check` says without a disc that all of
it is there. The compiler is the one `build_mod.py` uses: the llvm-mingw the
one-click build fetched into `sdk/toolchain` (`build-mod.bat --setup` or
`build-mod.sh --setup` fetches it and stops), else what is on your PATH. On
Windows with no Python of your own, the one-click build's is
`sdk\toolchain\python-<version>\python.exe`, and runs these tools too. The
oracle (step 4) runs the game beside the SDK, the release's `memories-pc`.
Four steps, here for a mod in `mods/my-mod`:

1. **Make the C.**

   ```
   python tools/pc/model_gate.py mod-migrate mods/my-mod --disc game/rpg-yfm.bin
   ```

   It reads every control module your mod brings or changes: those of its
   `models` files and of the `MODEL.MRG` records its `data` replaces or
   patches (sectors 180 to 223), the same ones the Mods window warns about.
   For each it prints what the module is, as the game classifies it, and
   what it did:
   - **The disc's tables changed** (`the disc's code with other tables`):
     the disc's shape with that first word is the source. Its C reads the
     tables from the record, so it runs your bytes as it is, with one limit.
     The hash of a disc row covers some data past the code on purpose
     (`config/pc/model_gate.csv`'s note says which): the command table, and
     words the C may divide by or index with, which native C cannot survive
     as the interpreter does (a zero divisor stops the game; a larger count
     writes past the C's arrays). Inside that span the tool makes C only
     where the row's own checks still hold: the command table's entries,
     when each is one of the disc's own entries for the shape (reordered or
     repeated: the attack picks an entry, and every value it reads is one
     the disc has). The span is one run of bytes, so it also covers words
     between those that the C does not divide by or index with.
     A change to any other word there gets `port by hand`: the tool does
     not check those words. The report names each changed word with its
     symbol and a label, from `config/pc/model_span_words.csv`
     (`tools/pc/model_span_words.py` works it out from the C), saying what
     the module's own C does with it: `unread` (not read by this module's
     own C), `texture` (a `GsIMAGE` header handed to the page and CLUT
     packing), `value` (computed with), what it may reach (`divisor`,
     `index`, `bound`, `pointer`, `shift`, `address`, `copy`), or `unknown`
     (the walk does not follow this module's C). A label is a description,
     not a proof that the C draws what the interpreter draws: even `unread`
     is only this module's view, and another module's C may read the bytes.
     When the row's C, or the analysis and the headers it reads, changed
     since the table was made (digests, checked by CTest
     `pc_model_span_words`, which only warns, and when a release is packed,
     which warns and goes on), the report says the labels are stale; an SDK's
     labels are checked against the tree it was made from, so its report says
     so only when they were already stale then or a file of the SDK was
     changed. Your
     next step is one of two: port the module by hand, or run mod-migrate
     with `--accept-data`, which makes the C anyway, at your own risk, and
     warns that the words were not checked. Then run the
     oracle, as the next step describes (`model_oracle.py --mod ...
     --records` or `--models`), and check that the C and the MIPS draw
     alike. Data past the span is the
     record's own, and the C reads whatever you put there.
   - **A const the port's C keeps its own copy of changed** (in `changed
     code`, the bytes of a `const` such as `D_8013BAE4`, a scale vector):
     the C it makes defines that const with your bytes.
   - **The code changed**: the report names the functions with bytes of
     their own (`func_8013B2A0 (4 bytes at 0x2A4-0x2A7)`) and makes no C:
     the C would be the disc's, not yours. Port those functions by hand,
     starting from the shape's C (`src/native_overlays/...` in a checkout,
     `sdk/include/native_overlays/...` in an SDK: the report names it as the
     tree you ran it from does), and register them as [above](#your-own-c-for-a-module-api-29).
   - **The disc's module, or one without entry:** nothing to do.
   - **A first word no disc module has:** no source; port it by hand.

   It exits with 1 when any module needs porting by hand.
2. **What it wrote, beside your `mod.json`:**
   - `model_c/<prefix>/`: the shape's files from `src/native_overlays`
     (`sdk/include/native_overlays` in an SDK; slot A's C, slot B's wrapper, their headers), with their includes made
     relative to the copy. `<prefix>` names the module copy, such as
     `mm_v54a` for shape 54 in slot A.
   - `<prefix>.h`: everything the module's C defines, under the prefix, so
     two shapes in one mod do not clash. It also holds the game's functions
     under the names a mod gets them by (`rand` as `Memories_Rand`), and
     prototypes the Android build needs.
   - `<prefix>_<n>.c`: one unit for each C file of the module. Its first
     lines name `memories-build: game-flags`, for which `build_mod.py`
     compiles it with the game's own flags for the port's C, `-O0 -fwrapv
     -fno-strict-aliasing`, not a mod's `-O2` (and, should another builder
     miss the marker, `#pragma clang optimize off` or GCC's `optimize`
     with the same three). The decomp's C keeps some of the MIPS code's
     frame: shape 109 writes a fourth entry of a three-entry local array,
     which lands in the next local only at `-O0`. C you port by hand from
     the port's C needs the same: put that marker in the first lines of
     your unit.
   - `<prefix>_data.c`: the module's own storage for the locals the
     disc's code reads before it writes them (rule 6), and the consts with
     your bytes. This storage is your mod's, never the port's.
   - `model_rows.c`: one `MemoriesModelModule` row for each module, with
     its first word, the shape's span, the SHA-256 of your bytes and the
     shape's command bound, and a `MemoriesModInit` that registers them. If
     your mod has its own `MemoriesModInit`, it gets
     `MemoriesModelRows_Register(host)` instead (declared in `model_rows.h`):
     call it from yours once `host->api >= 29`.
   - For a mod that replaces `MODEL.MRG` or raw sectors of it (not
     `patch`), the report gives no oracle command: `model_oracle.py` reads
     only patches.
   - `model_c/migrate.json`: the report, for tools.

   `mod.json` gains `"library"` and `"min_api": 29` when it lacks them. Run
   it again after any change to your modules: it removes what it wrote
   before (every file that starts with its `Written by` line). The files are
   yours to read, but edit only your own: the next run writes them again.
3. **Build it.**

   ```
   python tools/pc/build_mod.py mods/my-mod --target i386
   ```

   Without `--target`, and with clang (the one-click build's, or
   llvm-mingw), it builds the 64-bit Windows and Android objects too; with
   GCC it builds the i386 object only. **From an SDK the report prints
   `python sdk/tools/build_mod.py mods/my-mod` with no `--target`:** the
   oracle runs the game beside the SDK, which may be the 64-bit Windows one
   (it loads the `x86_64-windows` object and registers nothing from an i386
   one), so build every target. In a checkout the oracle runs the 32-bit game
   it builds, and the report names `--target i386`.
4. **Check it against the interpreter.** The report ends with the command
   for your mod. For records of `MODEL.MRG` it is like:

   ```
   python tools/pc/model_oracle.py --disc game/rpg-yfm.bin --mod mods/my-mod --records 83
   ```

   and for a model of your `models`:

   ```
   python tools/pc/model_oracle.py --disc game/rpg-yfm.bin --mod mods/my-mod --models pikachu
   ```

   Every battle must be identical, and the trace must name your C
   (`mod:my-mod`) in the slots your rows cover (the oracle checks both). A
   model fights by its model id, as a card that names it would.

`tools/pc/test_model_migrate.py` runs these commands on mods it makes from
the disc: a table, a table word it refuses, a raw replacement, a const,
code and a model.

`python tools/pc/model_gate.py mod-row mods/my-mod/models/pikachu.mrg --disc
game/rpg-yfm.bin` makes the same analysis for one model file (or a
record's 44 module sectors) without writing any C: each stage's verdict,
and the row of each module `mod-migrate` would make C for. It exits with 1
when one is to port by hand; `--force` prints that one's row too. A bigger
model's texture pages come from its `models` entry when its mod's
`mod.json` names the file, else `--texture-pages N`.

## Audio: songs, voices and sounds from files

A mod may replace the game's music, its XA streams (the recorded voices and
jingles on the disc) and its sound effects with ordinary WAV or Ogg Vorbis
files, from `mod.json` alone:

```json
"audio": {
    "music": { "0x000": "title.ogg",
               "0x010": { "file": "menu.wav", "loop": true, "loop_start": 44100 } },
    "xa":    { "0x8020": "fanfare.ogg" },
    "sfx":   { "0x007": { "file": "click.wav", "volume": 80 } }
}
```

Each key is an id, in hexadecimal with `0x` or in decimal (`"0x2D0"` and
`"720"` are the same id; a bare `2D0` is refused). Each value is a file name
relative to the mod's directory, or an object:

| Key | Meaning |
|---|---|
| `file` | the WAV or Ogg Vorbis file, inside the mod (`..` and absolute paths are refused) |
| `loop` | play again from `loop_start` when the end is reached; `true` by default for music, `false` for `xa` and `sfx` |
| `loop_start` | where the loop starts, in sample frames at 44.1 kHz (44100 is one second in), whatever the file's own rate |
| `loop_end` | where the loop ends (API 35), in the same frames: a looping sound that reaches it jumps back to `loop_start` instead of playing to the file's end. 0 (the default), or a frame at or past the file's end or at or before `loop_start`, is the file's end. A mod that needs it on an older game checks `host->api >= 35` (an older game ignores the key and plays to the file's end) |
| `volume` | percent of the file's own level, 0-400, default 100 |

A mod with only `audio` applies and removes live in **Game > Mods**, with no
restart; a song that is playing when the mod is applied or removed switches
at once. When several applied mods replace the same id, the one applied last
wins, as data overrides do (load order: `priority`, `after`, `requires`, then
discovery order); the Mods window warns about each id two mods replace.

### Finding the ids

Play with `MEMORIES_TRACE=mods` and the log names every id as it starts:

```
audio: music 0x0 starts
audio: sfx 0x7 plays (replaced by audio-replace)
audio: music 0x0 stops
audio: music 0x10 starts
audio: xa 0x8020 starts
```

Songs known so far: `0x000` is the title screen and both its menus, `0x010`
name entry after NEW GAME (`NameEntry_Init`).
A sound effect the game starts every frame is logged every 60th time.
A save state's load starts the loaded game's song again from its top, on
every platform, and logs it as a start.

* **music** is the sound driver's song number, `SD_BGMPlay(0x2D0)` is song
  `0x2D0` (the number is a song package times 16 plus a track in it). A
  replaced song's own sequence keeps running with its voices silenced, so
  everything the game times on it is unchanged; the file starts when the
  sequence does and stops when it stops, is reset, or reaches its end. The
  game's fades and its music volume apply, and so does the port's
  **Music** volume.
* **xa** ids are `0x8xxx`, `0x9xxx` or `0xAxxx`, as the game asks for them
  (the duel's `0x8020`-`0x8022`, for instance). The disc still reads the
  original clip at its own pace and its sound is dropped, because the game
  waits for the clip, not for the file: **the original clip's length decides
  when the game carries on**. A longer file keeps playing over what follows
  until the game stops XA playback or starts another clip; a shorter one
  leaves silence. Match the original's length where it matters. XA
  replacements go through the game's CD volume and fades and the port's
  **Stream** volume. An XA clip a song plays through (`SD_BGMPlay` of an XA
  id) is an `xa` entry too.
* **sfx** ids are the sound bank's, the number the trace prints. A replaced
  effect takes no SPU voice; it plays once with the game's volume and pan
  for it (and `loop: true` repeats it until every effect is keyed off, which
  most looped effects are not built for). The port's **SFX** volume applies.

### Formats and limits

* WAV: PCM 8, 16, 24 or 32-bit, or 32/64-bit float, including
  `WAVE_FORMAT_EXTENSIBLE`; any sample rate and up to 32 channels.
* More than two channels fold to stereo as a downmix does: the front pair
  as they are, a centre on both sides and surround, back and height
  channels on their own side, each at -3 dB, the LFE left out, and the sum
  scaled so that nothing clips. The speakers are a WAV's channel mask when
  it has one, else the usual order for the count (`L R C LFE Ls Rs`, then
  the sides for 7.1), and Vorbis's own order for Ogg files (`L C R Ls Rs
  LFE`). Channels past a known layout count as centres.
* Ogg Vorbis, decoded by [stb_vorbis](../src/pc/third_party/README.md)
  (public domain). Opus, MP3 and FLAC are not read.
* Files are decoded when the mod is applied, resampled to 44.1 kHz stereo
  (linearly) and kept in memory: about 10 MB a minute. A clip is at most 12
  minutes (an Ogg file's length is read from its last page, so a longer one
  is refused before it is decoded) and a file at most 256 MB. The 32-bit game has little room to
  spare, so prefer Ogg files for the mod and keep long songs few.
* A file that will not decode is skipped, with the reason beside the mod in
  the Mods window (and on stderr); the rest of the mod still applies.
* At most eight replaced effects sound at once; a ninth takes the oldest's
  place.
* Save states do not hold replacement sounds. Loading one starts the loaded
  game's song replacement from its top; an XA clip or effect that was playing
  is not resumed.

The same mod plays the same on Linux and Windows and with every audio
output (SDL, ALSA, the headless dump). `examples/mods/audio-replace` is a
worked example: run its `make_tone.py`, copy the directory into the user
mods folder and apply it. To check a replacement without speakers:

```sh
MEMORIES_MOD_AUDIO_REPLACE=1 MEMORIES_TRACE=mods MEMORIES_HEADLESS=1 \
MEMORIES_DUMP_AUDIO=out.raw MEMORIES_DUMP_FRAME=1500 MEMORIES_DUMP_PATH=out.ppm \
MEMORIES_INPUT="700:0008,706:0000" tmp/pc/game32/memories-pc
```

`out.raw` is s16le stereo at 44.1 kHz. How it is done:
[`src/pc/audio/replace.h`](../src/pc/audio/replace.h).
## The title screen

A mod may change the title screen with a `"title"` object: its song, the
intro before it, its background, its pictures -- the logo, PUSH START
BUTTON and the copyright line, moved, colored or replaced with the mod's
own -- which menu entries it offers, and lines of text of the mod's own.

```json
"title": {
    "music": "0x010",
    "skip_intro": true,
    "idle_seconds": 0,
    "background": {"image": "art/background.png", "dim": 64},
    "logo": {"image": "art/logo.png"},
    "prompt": {"image": "art/press-start.png", "y": -4},
    "copyright": {"tint": "#FFD060"},
    "entries": {"duel": {"hide": true}, "trade": {"hide": true},
                "options": {"tint": "#FF8080"}},
    "text": [{"text": "My mod 1.2", "x": 316, "y": 232, "align": "right"},
             {"text": "Press START", "y": 12, "show": "press_start", "color": "#FFE040"}]
}
```

Nothing on the title is text: the logo, PUSH START BUTTON, the copyright
line and every menu entry are pictures from `SU.MRG`. The background and
the three pictures take an `"image"` of the mod's own (below); the menu
entries' words are changed by a texture pack of the `sheets/menu` images
(above). Places are in the game's 320 x 240 picture, which grows with the
window and stays centred in widescreen.

| Key | Meaning |
|---|---|
| `music` | the song the title plays (retail `0x000`); an `audio` entry replaces a song's sound, this picks another song |
| `skip_intro` | `true`: go past the intro movie to the title at start-up and after a title jump |
| `press_start` | `false`: open on the menu, without PUSH START BUTTON |
| `idle_seconds` | seconds at PUSH START BUTTON before the intro plays again, `0` never (retail a little under a minute) |
| `background` | `image` (a PNG drawn over the whole screen instead of the hieroglyph wall), `picture` and `shade` (`false` leaves out the wall, or the mod's image, and the dark-to-light shade over it), `tint` (the wall's color, `#FFFFFF` as it is), `color` (a solid color under them, seen where they are left out or see-through), `dim` (how far the menu darkens the screen, `0` to `128`, retail `128`), `fade` (frames, `0` to `60`: as a menu opens or closes the screen goes down to black over that many and comes back up on the other background, the menu's items over it; `0`, retail, none), `frames`, `wide_frames` and `frame_time` (an animated background, [below](#animated-backgrounds)), `wide` and `wide_image` (widescreen, [below](#widescreen)) |
| `logo`, `copyright`, `prompt` | the three pictures: the logo, the (c) 1996 line and PUSH START BUTTON. `image` a PNG drawn instead, `width` and `height` its size, `x`, `y` move one from its place (`wide_x`, `wide_y` in widescreen), `tint` colors it, `hide` leaves it out (hiding `prompt` is `"press_start": false`), `show` when: `always`, `press_start` (not while a menu is up) or, for the logo and the copyright line, `menu` (only while one is) |
| `entries` | the menu entries by name: `new_game`, `load`, `duel`, `trade`, `options` before a game is loaded; `campaign`, `free_duel`, `build_deck`, `library`, `password`, `save` after (or their numbers, 0 to 10). Each may have `hide`, `x` (moved from the middle), `y` (its place) and `tint`, and all the keys of [the menus](#the-titles-menus)' items |
| `spacing` | how far apart the entries stand (retail 32) |
| `text` | lines drawn over the title, each `{"text", "x", "y", "align", "color", "size", "show"}`: `x` and `y` its place (default 160, 220, `y` the line's middle; `wide_x`, `wide_y` in widescreen), `align` `left`, `center` or `right` of `x`, `size` 1 to 8 (1 about the game's own letters), `show` `always`, `press_start` or `menu`; at most 16 |
| `images` | pictures of the mod's own over the title, each `{"image", "x", "y", "width", "height", "tint", "show"}`: `x` and `y` its middle (default 160, 120; `wide_x`, `wide_y` in widescreen), its size as the pictures' below (at most 320 x 240), `tint` its colors, `show` as a line's; at most 8. They go over the background, the logo and the copyright line, and under the menu's dimming, PUSH START BUTTON and the menus; the first given lowest |

A hidden entry is left out of its menu and the cursor steps over it; the
others close up, `spacing` apart around the middle of the retail menu,
unless given their own `y`. A menu with every entry hidden shows them all.
Hiding `load` hides the way to the second menu too, since loading a save is
what opens it. The tints multiply the picture's colors, so `#FFFFFF` leaves
one as it is and a color can only darken what is there; on PUSH START
BUTTON the tint goes over its pulse.

Every applied mod's `title` is read in load order each time the title
opens, a later mod's value winning key by key and the `text` lines and
`images` of all of them shown, so applying or removing a mod shows the next time the title
opens, with no restart. A key the title does not know, a color that is not
`#RRGGBB` or an entry that does not exist is noted beside the mod in the
Mods window. How it is done: [`src/pc/platform/title_screen.c`](../src/pc/platform/title_screen.c),
the pictures in `title_images.c`; the manifest is read by `title_config.c`,
checked by `tests/pc/title_config_test.c`. A code mod that wants more hooks the game's
own functions (`MainMenu_InitFrontendMenu`, `MainMenu_UpdateFrontendMenu`,
`MainMenu_DrawFrontendBackground`, API 4).

### The title's pictures

An `image` is a PNG in the mod, named relative to its directory. The
background's is stretched over the whole 320 x 240 screen, so draw it at
that shape: 1280 x 960 is four times the console's size. A picture's is
drawn with its middle where the game's picture has its middle (the logo's
at 162, 90, PUSH START BUTTON's at 160, 185, the copyright line's at 163,
207), moved by `x` and `y`. Its size is `width` by `height`, or one of them
and the PNG's shape; without either, the PNG's own size divided by the
smallest whole number that makes it fit -- 320 x 240 for the logo, 320 x
120 for the other two. That guess is right for a picture drawn at the
console's size, or one as wide as the screen at any multiple of it; for
anything else, say the size: a PUSH START BUTTON drawn at 4x, 800 x 64,
wants `"width": 200`. A see-through part of the PNG shows what is under
it.

At the console's resolution the picture is made into the game's own kind
of texture, 256 colors with anything under half covered clear, at the size
it is drawn; at an internal resolution above it (View > Internal 2x, 4x)
the PNG itself is drawn, at its own resolution and with soft edges, as a
mod card's art is. It is drawn where the game draws its own, so the menu
still goes over the logo and dims it, and PUSH START BUTTON still pulses
(its color is the game's pulse times its `tint`) and goes when START is
pressed. A PNG that cannot be read is noted beside the mod, and the game's
own picture shows. The pictures take VRAM the intro movie uses and the
title does not, uploaded again each time the title opens.

### Animated backgrounds

A background's `frames` are pictures drawn in turn in place of its
`image`, each for `frame_time` of the game's frames (default 8, at least 1;
the title runs at 60 a second), round and round; `wide_frames` the same
for widescreen's `wide_image`. They are either

- **one PNG with the frames one under another** (a sheet): as many as its
  height holds of pictures the background's shape at its width -- 320 x 240
  each for `frames`, 428 x 240 for `wide_frames`, or any multiple of that --
  at most 64; or
- **a list of PNGs**, one a frame, at most 12.

All of an animation's frames share one palette, so what stays still in
them stays the same color from frame to frame; a sheet of 255 colors or
fewer keeps exactly its own. A 4:3 background with an `image` but no
`frames` of its own, while the widescreen one has `wide_frames`, is animated
with the middle 320 of those: one sheet, drawn at 428 x 240, serves both.
The frames are made when the title opens and kept in memory (made again
only when they change), and the one due is put in VRAM over the last, so an
animation takes no more VRAM than a still picture and leaves the items
theirs. Keep the `image` (and `wide_image`): a game without `frames` shows
it still, and notes the key it does not know.

```json
"menu": {"background": {"image": "art/bg/still.png", "wide_image": "art/bg/still-wide.png",
                        "wide_frames": "art/bg/frames.png", "frame_time": 5, "fade": 12}}
```

Pixel art wants drawing at the console's size, 320 x 240 (428 x 240 for
widescreen): above 1x the game draws such a picture with square pixels, as
it does its own, and the PNGs stay small. A larger sheet or PNG is drawn at
its own resolution above 1x, frame by frame, as a still one is.

### Widescreen

With View > Aspect at 16:9 the picture is 4/3 as wide: 54 of the game's
pixels more on either side of its 320, from x -54 to 374. By default the
title and its menus stay the game's 4:3 between black sides. A mod that
wants the room says so:

```json
"title": {"background": {"wide": true}},
"menu": {
    "background": {"image": "art/menu.png", "wide_image": "art/menu-wide.png"},
    "buttons": [{"id": "credits", "label": "CREDITS", "x": 0, "wide_x": 150}]
}
```

- **`wide`** on a `background` fills the sides: the game's hieroglyph wall
  tiles on into them, and the shade, the solid color and the menu's
  dimming widen with it. A 4:3 `image` is never stretched: it stays in the
  middle with the background's `color` (or black) beside it.
- **`wide_image`** is the background's picture for widescreen, drawn over
  the whole 428 x 240 (draw it at 1712 x 960, four times that); giving one
  turns `wide` on. The menus' background without one of its own uses the
  title's, unless it has a 4:3 `image` of its own.
- **`wide_x`, `wide_y`** are a second place, used instead of `x` and `y`
  while widescreen is on: on the menus' items (an offset from the middle and
  a middle, as `x` and `y` are), the logo, copyright and PUSH START BUTTON,
  and the `text` lines. What is left out keeps its 4:3 place (an item
  without `wide_y` its stacked one), so a mod can move only what it wants.

Items drawn by the port (a `label` or an `image`) can go right into the
sides. The game's own entries are sprites, which the widened picture clips
to the middle 320, so move an entry into the sides by giving it a picture
or a label. Turning widescreen on or off with the menu up moves the items
at once; the logo, copyright and PUSH START BUTTON, when the title opens
next.

## The title's menus

The two menus on the title -- the first, after PUSH START BUTTON (NEW GAME,
LOAD, 2P DUEL, TRADE, OPTION), and the second, once a game is loaded
(CAMPAIGN to SAVE) -- take a `"menu"` object: buttons of the mod's own, the
game's entries changed, the order of both, and a background of their own.

```json
"menu": {
    "background": {"image": "art/menu.png", "shade": false, "dim": 0},
    "entries": {"trade": {"hide": true},
                "options": {"label": "SETTINGS"},
                "new_game": {"image": "art/new.png", "selected_image": "art/new-on.png"}},
    "buttons": [
        {"id": "credits", "label": "CREDITS", "notice": {"title": "Credits", "text": "Made by me."}},
        {"id": "gallery", "image": "art/gallery.png", "selected_image": "art/gallery-on.png",
         "action": "event", "value": 1},
        {"id": "quick", "menu": "second", "label": "QUICK DUEL", "action": "free_duel"}
    ],
    "order": {"first": ["new_game", "load", "credits", "gallery", "duel", "options"]}
}
```

| Key | Meaning |
|---|---|
| `buttons` | buttons the mod adds, at most 16 in all: each an `id` of its own (letters, digits, `_`, `-`), `menu` `first` (the default) or `second`, and the item keys below. A button is known to others as `"<mod id>:<id>"`: a later mod changes or hides one with that as its `id` |
| `entries` | the game's entries by name, as the title's `entries`, with the item keys below |
| `order` | the items top to bottom, as the cursor goes: `{"first": [...], "second": [...]}`, or a list alone for the first. A name is an entry's, a button's id (the mod's own) or `"<mod id>:<id>"`; the items it leaves out follow in the game's order, then the buttons as the mods made them. A later mod's list replaces an earlier one's |
| `spacing` | how far apart the items stand at their size 100 (retail 32; the same as the title's `spacing`) |
| `scale` | every item's size in percent, 25 to 400, but those with a `scale` of their own (100 as the game has it) |
| `background` | the background while a menu is up, as the title's `background` (`image`, `picture`, `shade`, `tint`, `color`, `dim`); what it leaves out is the title's |

Each item -- button or entry -- may have:

| Key | Meaning |
|---|---|
| `label` | its words, drawn on a frame in the entries' own look: dark in an olive rim, and red and orange with green letters while the cursor is on it. At most 31 letters, in the serif the card names are set in (Times; the system's sans without it) |
| `image`, `selected_image` | a PNG drawn instead, and another while the cursor is on it. Without `selected_image` the one picture is drawn darker while the cursor is elsewhere. Sized as the title's pictures are: `width` and `height`, one of them and the PNG's shape, or the PNG's own size divided by the smallest whole number that brings it to 32 rows or fewer -- so a picture drawn at 4 times the entries' 28 rows comes out their size. At most 256 x 64 |
| `action` | what choosing it does: an entry's name (what that entry does), `back`, `notice`, `quit`, `debug_menu`, `event`, `none` or `tower`. An entry does its own unless given one; a button without one does nothing, or shows its `notice` |
| `notice` | the words of a `notice` action's box: text, or `{"title", "text"}` |
| `value` | a number handed to a code mod with `event` |
| `hide`, `x`, `y`, `tint` | as the title's entries: left out, moved from the middle (160), its middle's place, its colors multiplied |
| `wide_x`, `wide_y` | its `x` and `y` in widescreen, [above](#widescreen) |
| `scale` | its size in percent, 25 to 400, about its middle: the menu's `scale` without one. Words, frame and the cursor's look alike; a picture at that much of its size above |

The actions:

| Action | What it does |
|---|---|
| `new_game`, `options` | leaves the title for that, from either menu |
| `load`, `duel`, `trade` | the game's own dialog for it, in the first menu only |
| `campaign`, `free_duel`, `build_deck`, `library`, `password`, `save` | need a game loaded: in the second menu only |
| `back` | the first menu back to PUSH START BUTTON (a buzz when the title has none), the second back to the first, as Circle does |
| `notice` | a box over the picture with the item's `notice` and OK |
| `quit` | asks, then quits the game |
| `debug_menu` | the game's own debug menu |
| `event` | nothing but a code mod's `MEMORIES_EVENT_MENU` (below); a buzz when no mod takes it |
| `none` | a buzz |
| `tower` | the [tower](tower-mode.md) of the mod that has one, in the second menu only; dimmed and a buzz while its `unlock` does not hold. The tower's mod gets a button for it of its own, `"<mod>:tower"` |

An action a menu cannot take -- `campaign` in the first, say -- is noted
beside the mod and does nothing. The items drawn by the port (the ones
with a `label` or an `image`) slide in and out as the game's entries do,
from alternate sides, leaving the same afterimages; the game's own entries
are the game's sprites still, and a texture pack of `sheets/menu` changes
their words. Places are in the game's 320 x 240, as on the title. The shown
items stand `spacing` apart around the middle of the retail menu, closer
together when they would not fit between y 16 and 204; a `y` of the mod's
own stands. Each takes room as its size: two items' middles are `spacing`
times the half of each one's `scale` apart (32 between two at 100, 48
between two at 150, 40 between one at 100 and one at 150), so bigger
buttons push the others apart rather than run into them -- until the menu
would not fit, when all stand closer alike: kept between y 2 and 218 as
the game's 28-row entries are, the top one's middle half of 28 rows at
its size below y 2 (16 at 100) and the bottom one's as far above 218.
Fresh from PUSH START BUTTON the first menu opens on its top row; back
from a screen a choice opened, on the item it was chosen from.

A label's frame is made once as a PNG four times its size (more for one
drawn bigger: four times its size drawn), under the user directory's
`cache/menu-labels/`, and like an `image` is drawn at the console's
resolution as the game's own kind of texture and above it (View > Internal
2x, 4x) from the PNG itself. A `scale` other than 100 draws an item at
that size: a picture or a label made at it (at most 256 x 64 texels at the
console's resolution, stretched past that), and an entry of the game's own
by the port from the game's sprites -- the one it has while the cursor is
on it too -- each stretched about the entry's middle, with its afterimages.
A `scale` out of 25 to 400 is noted beside the mod and left out. The items' pictures share the
VRAM the title's pictures leave: about a dozen items with two pictures
each, more when the title has no background or logo picture of the mod's
own; one that finds no room is noted beside the mod.

### Widescreen

With View > Aspect at 16:9 the picture is 4/3 as wide: 54 of the game's
pixels more on either side of its 320, from x -54 to 374. By default the
title and its menus stay the game's 4:3 between black sides. A mod that
wants the room says so:

```json
"title": {"background": {"wide": true}},
"menu": {
    "background": {"image": "art/menu.png", "wide_image": "art/menu-wide.png"},
    "buttons": [{"id": "credits", "label": "CREDITS", "x": 0, "wide_x": 150}]
}
```

- **`wide`** on a `background` fills the sides: the game's hieroglyph wall
  tiles on into them, and the shade, the solid color and the menu's
  dimming widen with it. A 4:3 `image` is never stretched: it stays in the
  middle with the background's `color` (or black) beside it.
- **`wide_image`** is the background's picture for widescreen, drawn over
  the whole 428 x 240 (draw it at 1712 x 960, four times that); giving one
  turns `wide` on. The menus' background without one of its own uses the
  title's, unless it has a 4:3 `image` of its own.
- **`wide_x`, `wide_y`** are a second place, used instead of `x` and `y`
  while widescreen is on: on the menus' items (an offset from the middle and
  a middle, as `x` and `y` are), the logo, copyright and PUSH START BUTTON,
  and the `text` lines. What is left out keeps its 4:3 place (an item
  without `wide_y` its stacked one), so a mod can move only what it wants.

Items drawn by the port (a `label` or an `image`) can go right into the
sides. The game's own entries are sprites, which the widened picture clips
to the middle 320, so move an entry into the sides by giving it a picture
or a label. Turning widescreen on or off with the menu up moves the items
at once; the logo, copyright and PUSH START BUTTON, when the title opens
next.

A code mod takes a choice with `MEMORIES_EVENT_MENU` (API 9, [the API 3
guide](mod-api-3.md)): `a` the item (0 to 10 the entries, as
`MainMenuSelection`; 11 on the buttons, `host->menu_item(host, a)` names
it, `"my-mod:gallery"`), `b` the menu, `c` its `value`. Before, it may
handle it instead of the item's action, and set `result` to a choice the
title then slides out with and returns -- one of the game's, or a number of
the mod's own that its `MEMORIES_EVENT_SCENE` hook acts on (with `a` that
number); unhandled, a number the game does not know opens the debug menu.
The title comes back to the menu the choice was made in, on its item.

The menus' entries slide in and out the game's way: 16 ticks, easing
off as they arrive, with afterimages behind them. A mod's `menu` may say
`"slide": "smooth"` for a 24-tick slide eased at both ends, without
afterimages, every entry and button starting and ending past the screen's
edge (widescreen's too); `"slide": "game"` is the game's again (API 23).

Every applied mod's `menu` is read with its `title`, each time the title
opens. How it is done: [`src/pc/platform/title_menu.c`](../src/pc/platform/title_menu.c)
(the cursor, the actions, the slides), the pictures in `title_images.c`,
the labels in `menu_label.c`; the manifest is read by `title_config.c` and
checked by `tests/pc/title_config_test.c`.

## Card layout: repositioning or hiding the big-card display

A mod may change where the elements of the "big card" display -- the card
viewer, and every other screen that shows one full card -- sit, or leave
some of them out, with a `"card_layout"` object, no code needed:

```json
"card_layout": {
    "frame_styles": {
        "gold":   {"image": "anime_frame_monster.png", "hand_image": "anime_hand_monster.png", "library_icon": "anime_library_monster.png", "hand_color": "gold"},
        "green":  {"image": "anime_frame_magic.png",   "hand_color": "green"},
        "pink":   {"image": "anime_frame_trap.png",    "hand_color": "pink"},
        "orange": {"image": "anime_frame_orange.png",  "hand_color": "orange"}
    },
    "default_styles": {
        "kinds": {"monster": "gold", "magic": "green", "equip": "green", "ritual": "green", "trap": "pink"}
    },
    "default_style": "gold",
    "art": {"x": 3, "y": 3, "width": 134, "height": 139},
    "attribute": {"x": 114, "y": 149},
    "atk": {"x": 38, "y": 179},
    "def": {"x": 102, "y": 179},
    "stars": {"x": 59, "y": 153},
    "spell": {
        "art": {"x": 3, "y": 3, "width": 134, "height": 139},
        "icon": {"x": 62, "y": 163}
    }
}
```

`attribute`/`spell`'s `icon` give a position but no `width`/`height`: those
frames cut no hole for them, so they draw at native size. Leave `attribute`
out entirely, though, and it inherits retail's title-plate spot -- now
covered by full-bleed's bigger art -- so it ends up hidden; giving it a
position in the stat band keeps it clear of `art`'s own rect.

A full-bleed style may retain the card's ordinary, localized name with
`"title": {"x": 12, "y": 14}` inside that `frame_styles` entry. Its
coordinates are from the frame's top-left; without this object, full-bleed
frames leave the retail name sprite out. The name is **white** there unless
the object has a `color`, so each style picks the one its frame needs:

```json
"frame_styles": {
  "xyz":     { "image": "xyz.png",     "title": {"x": 12, "y": 14} },
  "synchro": { "image": "synchro.png", "title": {"x": 12, "y": 14, "color": {"r": 0, "g": 0, "b": 0}} }
}
```

A `color`'s channels go from 0 to **128**, not 255: 128 is the whole of it
(`{"r": 128, "g": 64, "b": 0}` is orange), and black is three zeros. The
FM Editor's Frames page has a color box that writes it. `atk`, `def`,
`stars`, `attribute`, `spell`'s `icon`, `atk_label` and `dfd_label` take a
`color` too; theirs multiplies the picture's own, so it darkens or tints it.
On the game's own frame the name is the game's black one, which no color
lightens.

The same object takes a `font`, a TrueType or OpenType file in the mod's
folder, for the names of the cards the style draws, and a `font_size` from 6
to 20 (13 when left out, the height of the game's own):

```json
"title": {"x": 12, "y": 14, "font": "frames/my-font.ttf", "font_size": 12}
```

A name too long for the plate is squeezed into it, as the game's are, and a
letter the font lacks comes from the usual one. A card whose entry gives a
`title` PNG keeps it. Ship only a font whose license lets you.

Any movable card part can be left out with `"hide": true`: `title`, `art`,
`attribute` (or a spell style's `spell.icon`), `stars`, `atk` and `def`
(their numeric values), or `atk_label` and `dfd_label` (their captions).
For example, `"atk": {"hide": true}` leaves the ATK caption but hides its
value, while `"atk_label": {"hide": true}` does the reverse. `"hidden":
true` and `"show": false` are accepted aliases. Put the flag in a frame
style to affect only that style, or at the top level to affect every style
that does not supply its own part.
The large card frame itself is not hideable: `full_bleed` replaces the retail
plate with the style's frame image, while a fallback style keeps the retail
plate.

`atk`/`def`/`stars`/`attribute` (and `spell`'s `icon`) also move a card drawn
in a *fallback* style (`full_bleed` off, retail's own frame and title plate
still on screen) -- a mod can nudge where the stock stat boxes sit without
opting into a whole custom frame image. Only `width`/`height` on `art` and
`attribute` (the stretch into a full-bleed frame's own cutout) stay
full-bleed-only: a fallback style has no custom art there to stretch into.

Each of those four keys also takes a `"color"`, `{"r", "g", "b"}` (0-255,
128 is retail's own color, unchanged -- the GPU's own neutral vertex-color
multiply): a filter over whatever the element already draws, not an
independent paint over it, so it still dims and fades with the rest of the
card. `"atk": {"x": 38, "y": 179, "color": {"r": 255, "g": 96, "b": 96}}`
reddens just the ATK number, retail position and all.

A tint on the *game's own* ATK/DEF numbers cannot give them a color: they are
drawn by subtraction, so they can only darken what is behind them (a darker
tint makes them fainter, and a strong red turns them cyan on a light card).
Numbers drawn from a `digits` strip, and the `atk_label`/`dfd_label` pictures,
are ordinary pictures: their `color` multiplies the picture, so a picture of
white ink takes any color (`#000000` is black ink). `atk`'s and `def`'s
`color` tints the strip's digits, `atk_label`'s and `dfd_label`'s their word.

`digits` (optional) replaces the ATK/DFD numbers with the mod's own while the
layout is on: `{"image": "digits.png", "width": 10, "height": 12, "step": 10}`.
Put it inside a `frame_styles` entry to use that image only for cards wearing
that style; a top-level `card_layout.digits` remains the shared fallback for
styles without one.
Each frame style may also supply static stat captions independently:
`"atk_label": {"image": "atk.png", "x": 12, "y": 171, "width": 18,
"height": 8}` and `"dfd_label": {...}`. These are ordinary transparent
PNGs, drawn before the dynamic number glyphs. Their `x`/`y` are offsets from
the card's top-left; `width`/`height` (16x8 if left out) are their on-card
size. They are style-only, so no label can leak onto another frame style.
On a style with a frame `image` of its own the label is drawn over that
frame. On a style that keeps retail's frame (no `image`, or `"full_bleed":
false`) it takes the place of retail's own "ATK"/"DFD" caption, which is then
not drawn under it: retail's caption is a sprite of its own, not part of the
frame, so this is how a mod that keeps the stock frame renames "DFD" to "HP".
Give it the `x`/`y`/`width`/`height` of where it should sit. Retail's
lettering is 21 pixels wide: ATK's at `x` 72 from row `y` 159 (7 high), DFD's
at `x` 72 from row 174 (6 high). (The two sprites are 24x12 cells at `x` 71,
`y` 157 and 168, overlapping by a row; it is the lettering a picture has to
cover.) The FM Editor starts a new picture in a box around it, 21x8 at `y` 158
for ATK and 173 for DFD; a label with no `x`/`y` lands at 0, 0, the card's
corner, and the editor previews it there. A label left out keeps retail's
caption, and `"hide": true` removes it. A style's `"full_bleed"` is read as
a number too (0 is `false`). As for
every other `card_layout` key, none of this shows while the mod's `full_bleed`
setting is off. Retail greys its caption with the attack screen's dimmed stat;
a picture is never greyed (a tint can only darken, where retail's grey is
lighter than its ink), on a style's own frame as on retail's. A mod that
wants a dimmed caption draws the number, which has a greyed strip
(`digits`), but not the word. A mod that uses it needs mod API 25: a game of API 24 would
draw retail's caption and not the picture.
A non-monster card (magic, trap, ritual or equip) also carries retail's own
"[Normal Magic Card]"/"[Trap Card]"/"[Ritual Magic Card]"/"[Equip Magic
Card]" caption; `type_label` replaces or hides it, one entry a kind:
`"type_label": {"trap": {"image": "trap.png", "x": 12, "y": 35, "width": 56,
"height": 16}, "equip": {"hide": true}}`. `magic`/`ritual` follow the same
shape. Unlike `atk_label`/`dfd_label` this one still has an effect with no
`image` of its own: `"type_label": {"ritual": {"hide": true}}` on its own
silences retail's own built-in caption, useful even for a position-only
layout with no replacement frame image at all.
The image is a strip of 5 x 4 cells of 40 x 48 texels: digit d in column
`d % 5` and row `d / 5`, and the same ten greyed two rows further down
(200 x 192 texels; the PNG can be any size, read in proportion, and
should have power-of-two sides such as 256 x 256 so OpenGL draws it at Internal 2x
and up; `tools/pc/card_digits.py` draws one from a font). The greyed ones
are the stat the attack screen dims, which keeps the card's own box and the
mod's font. `width`/`height` are one digit's size on the card, `step` the
distance between two digits' left edges (default `width`). Each number is
centred on its own `digits.atk`/`digits.def` point: `"digits": { ...,
"atk": {"x": 108, "y": 169}, "def": {"x": 108, "y": 184} }`.
Older style/layout-level `atk`/`def` entries remain a fallback. Left out,
the retail digits are drawn.
A style that keeps retail's frame (no `image`, or `"full_bleed": false`) can
use a strip too: it is drawn in place of retail's digits, centred on the box
they fill, 24x13 from the row's top-left corner. On such a style `atk`/`def`'s
`x`/`y` is that corner, as for retail's own digits (97, 157 for ATK and 97,
171 for DFD when left out), not a centre. A card that no style claims (no
`default_style` and no rule for it) keeps retail's digits, the layout's
shared strip included. A strip changes only the numbers:
retail's "ATK"/"DFD" caption stays, unless `atk_label`/`dfd_label` replaces
it. A game of mod API 24 or older draws a strip only on a full-bleed frame
(retail's digits on retail's), so a mod that uses it needs mod API 25.
`hd_assets_pack.py` copies `tools/pc/hd_recipes/anime_digits.png` in for the HD
mod (`--digit-font <ttf>` draws a new one).

`stars`'s `x`/`y` is the row's *centre*, like `atk`/`def`'s box centre
above, not retail's right-anchored first-star position: a card can carry
up to 12 stars at a fixed 9px each, and `func_80028B08.c` centres however
many a card has around this point so a wide row never runs past the frame.

A style's `stars` takes an `"image"` too (a PNG, any size, drawn square; only
while the layout is on): the stars are then that picture instead of the game's
round star, `"width"` and `"height"` card units each (9 and 9, at most 32), a
row going left from the first by `"step"` units (the width left out), in the
part's `"color"`, which multiplies the picture (white ink takes any color):
`"stars": {"image": "star.png", "x": 130, "y": 30, "color": {"r": 255, "g": 176, "b": 32}}`.

Retail draws a small frame with a title plate, the card's picture at its
own fixed size, and ATK/DEF stacked under a separate plaque. A mod's own
`full_bleed` setting (a `bool` the mod declares, as every setting is)
answers whether the frame and title plate stay on screen: while it is on,
both are left out and `art`/`attribute`'s `width`/`height` stretch the
picture into the custom frame's own cutout instead of drawing it at its own
size, and `atk`/`def`'s point becomes each box's own *centre* rather than
retail's stacked top-left anchor. `full_bleed` off keeps retail's frame,
title plate and corner-anchored stat boxes, but every element still moves
and tints to the place and color given -- the two are independent: a mod
can recolor or nudge the stock boxes without a custom frame image, or go
full custom without moving a single box from where retail already put it.
Any key left out -- the whole object included -- keeps retail's own place
and color; a mod that only sets `full_bleed` and gives no positions gets
retail's own layout with nothing hidden, which is a no-op, not a
half-finished look. The description box is always shown -- its own
backdrop panel is on screen either way, so there is nothing to gain by
leaving its text out.

Until the player changes it, `full_bleed` is what the mod's `settings` entry
declares as its `"default"`: the box the Mods window shows ticked is the
value the game draws with, from the very first launch. A mod that wants its
frame on at once declares `"default": 1`; one that offers it as an extra
declares `"default": 0`. (Every setting the game itself reads from a
manifest -- a `setting` on a pack image, a text file or a `frame_for` rule,
`count_setting` -- is read this way. A setting declared without a `"default"`
has none to read, and the game's own fallback stands: a `count_setting` card
keeps its `count`. A code mod's `host->setting` is not read this way: it
answers with the fallback the mod passes, which a code mod should keep in step
with its own declared default.) A `card_layout` in a mod that declares no
`full_bleed` setting has no switch, and stays off: the game never turns a
mod's presentation on for it. The FM Editor adds the setting, on by default,
when its Frames page makes the layout's first frame style.

For `art` specifically, once an `art` object is present, its omitted fields
use retail's art rectangle (`x: 19`, `y: 50`, `width: 102`, `height: 96`).
This makes a position-only override such as `"art": {"y": 84}` valid: it
keeps the retail size and X position while moving the picture down. Leave
the whole `art` object out to keep the unmodified retail art draw path.

The rectangle may be bigger than the card, or start before its top-left corner
(`"art": {"x": -5, "y": 0, "width": 150, "height": 205}`): what is past the
card's edges (its `width` x `height`, 140 x 196 as the frame's own) is cut off,
so a full art card's picture can run past its frame. The picture is always
stretched whole into the rectangle: a card's own `art` PNG is cut to the
picture's 102:96 shape when it is read, so a picture of another shape (a tall
one for a full art card) is squeezed to that shape in the PNG, and the
rectangle gives it its own shape back.

A card's own `art` PNG may have transparent parts (a cut-out figure on a clear
background) when the card says `"art_transparent": true`: a pixel under half
alpha is then see-through, so the frame behind the picture shows there; the
card's `thumbnail` (the small picture the hand shows) and the larger copies of
both keep it too. (Left out, a picture is drawn over black, as always.)

The picture is drawn over the card's name, stars, element and ATK/DEF, which
a layout like the HD pack's relies on (it covers the game's own "[Trap Card]"
captions with it). A frame style with `"parts_over_art": true` draws the
picture under them instead (and still over the frame), so a picture that runs
past its window does not hide them.

A full-bleed style with no `image` has no frame at all (the game's own is
left out, the card is the picture and its parts). `"game_frame": true` keeps
the game's own frame behind it: the card's colour (monster, magic, trap...),
its name bar and stat boxes, under a picture and parts the style places where
it likes (a full art card's). On that frame the card's name, its
ATK and DFD words and its numbers are the game's own, where the game puts them
(`title`, `atk_label`, `dfd_label` and `digits`' `atk`/`def` left out), and a
part the style gives is the style's, as in any full bleed.

### Frame styles and the rules that pick them

A card is drawn in a frame **style**: a picture and the color its small card
wears in the hand, together, so the card view and the hand can never
disagree. Three keys say it:

- `frame_styles`: name -> `{"image", "hand_image", "field_image", "field_back_image", "back_image",
  "library_icon", "hand_color", "hand", "width", "height", "full_bleed"}`.
  `image` is relative to the mod's directory, as a `title` mod's pictures
  are, drawn as one textured quad behind everything else, at `width`/`height`
  (140x196 with neither given). A frame may be smaller, but its dimensions
  are capped at 140x196 so it cannot cover the Library name bar or Deck
  Builder information panel. `hand_color` (the older spelling
  `hand_colour` is still read; `hand_color` wins when a style has both)
  is one of the disc's six frame
  colors, `gold`, `green`, `pink`, `blue`, `purple` or `orange` (the colors
  its palette rows have: a monster is gold, magic and equip green, a trap
  pink, a ritual blue; purple and orange the disc never uses). Name a style
  as you like; a style named for a color (`gold`, ...) is also what a card
  whose own `frame` (a cards mod's, [Frame color](more-cards.md#frame-color))
  is that color wears.
  `hand_image`, when present, is a PNG reduced to the 52x60 sprite for that
  style's flat duel-hand and flat field-card frame. Its artwork is drawn under the game's own card
  art, stats and markers. `field_image` independently replaces the face-up
  3D field-card frame (the same 52x60 size); without it, that card keeps its
  retail image. `field_back_image` (52x60) replaces the face-down back in the
  hand and on the field. A hand card that is raised, flipped or played turns
  and scales with the game's own projection, and so do these two pictures
  and the `hand` overlays below. `back_image` is the card back the card
  viewer shows: the side the card opens on, until it has turned to its
  front (only the back -- the front stays the style's `image`, or retail's
  plate without one or with `full_bleed` off). The picture is reduced to
  the style's `width`/`height` (the frame box above, so 140x196 at most),
  and the viewer keeps retail's own 144x200 card back on screen -- its
  size, slide and turn -- with each part of it showing the same part of the
  picture.
  Without those images, the corresponding retail card back is drawn.
  Its optional `hand` object independently places the overlays on that same
  52x60 card: `art`, `atk`, `def`, `atk_label` and `dfd_label`. Each accepts
  `x`, `y`, `width`, `height` and `hide` just like the larger card-viewer
  elements. Coordinates are kept within -128 to 128 and dimensions within
  1 to 128, so malformed JSON cannot wrap the duel renderer's geometry.
  Five-digit values draw five cells across; keep `x + 5 * width` inside the
  52-pixel card when the row must not extend past its edge. `atk_label` and `dfd_label` are the hand's sword and shield
  markers, not the literal `ATK`/`DFD` text used by the big card. Leave the
  whole object out to keep the retail hand draw path exactly as it is.

  ```json
  "hand": {
    "art":       {"x": 6,  "y": 6,  "width": 40, "height": 32},
    "atk_label": {"x": 5,  "y": 40, "width": 8,  "height": 8},
    "atk":       {"x": 14, "y": 40, "width": 8,  "height": 8},
    "dfd_label": {"x": 5,  "y": 48, "width": 8,  "height": 8},
    "def":       {"x": 14, "y": 48, "width": 8,  "height": 8}
  }
  ```
  `library_icon` is a PNG reduced to the Library grid's 12x14
  cell; without it, the grid uses the style's `hand_color` palette row.
  Up to 64 different icons show at once, and 16 different `hand_image`s, 32
  `field_image`s and 32 `field_back_image`s.
  `full_bleed` defaults on for a style with an `image`; set it to `false`
  for a palette-only fallback style, so cards that do not select a custom
  image keep the retail full-card frame.
- A card entry's `"frame_style"` may name any style directly. It is the
  strongest choice; the full order is explicit card style, printed type,
  kind, a style named for the card's six-color `"frame"`, the first
  `frame_for` rule that applies, `default_style`, then retail. This lets a
  cards mod opt into a new frame without using a tag as an implementation
  detail. `null` clears an inherited named style. The style may be one of
  another mod's layout ([Layouts of several mods](#layouts-of-several-mods)).
- `frame_for`: a list of rules, the first that applies to a card wins. A rule
  says `"style"` and, to limit it, any of `"class"` (what the card is, below),
  `"tag"` (one of the card's [`tags`](more-cards.md#tags)) and `"setting"` (a
  `bool` the mod declares: the rule counts only while it is on, which is how a
  player gets a sub-option in the Mods window). A rule that names none applies
  to every card. Released layouts (Forbidden Memories HD) use these rules;
  `default_styles` below wins over them.
- `default_styles`: defaults for cards that have no explicit card style. Its optional
  `kinds` object assigns a style to `monster`, `effect_monster`, `magic`
  (also accepted as `spell`), `equip`, `ritual` (also `ritual_spell`) or
  `trap`. `monster` includes ordinary and effect monsters unless the latter
  has its more-specific `effect_monster` entry. Its optional `types` object
  assigns a style by the card's printed type: `Dragon`, `Zombie`,
  `Spellcaster`, `Magic`, `Trap`, `Ritual`, `Equip`, and every other type the
  card editor accepts. A type default wins over a kind default because it is
  more specific.

  ```json
  "default_styles": {
    "kinds": {"monster": "normal", "magic": "spell", "trap": "trap"},
    "types": {"Dragon": "xyz", "Zombie": "undead", "Equip": "equip"}
  }
  ```

- `default_style`: the style of a card no more-specific assignment picks. It
  is the final mod fallback after `default_styles`; omit it to keep retail.

The class of a card is worked out by the engine from its type and its
`monster_effects`, never written by a mod: `monster`, `effect_monster`,
`spell`, `equip`, `ritual_spell` or `trap`. It also decides the layout, not
the style: a spell, equip, ritual spell or trap has no ATK, DEF or level, and
reads `spell`'s `art` and `icon` below; a monster of any style keeps its ATK
and DEF.

Forbidden Memories HD follows the anime: a ritual spell is **green**, in the card
view and in the hand. Give the build a ritual picture (`--anime-frame-ritual`)
and assign its `blue` style through `default_styles.kinds.ritual`. A mod that
adds god monsters can assign its named style directly in that card's entry:

```json
"frame_styles": { "god": {"image": "god_frame.png", "hand_color": "purple"} },
"cards": [ {"replace": 1, "frame_style": "god"} ]
```

An older layout with a `frame` per kind (`monster`, `magic`, `trap`, `ritual`,
`purple`, `orange`) and no `frame_styles` is read as before: the card's kind is
its own frame color, else its class's, a kind with no picture falls back to
`monster`'s, and a ritual spell with no ritual picture of its own (or magic's)
wears magic's. With no frame at all, nothing is drawn where the retail frame
was, which is a deliberate, supported look (a mod may want the art and stats
floating with no backing). The PNG is stretched to the texture's own
resolution regardless of its native size, the same rule a `title` mod's
`image` follows.

Whatever size the source art is, it lands on a fixed 177x254 texture
(`src/pc/cards/card_layout_art.c`'s `FRAME_W`/`FRAME_H`, the largest size
POLY_GT4's own UV coordinates can address) -- 919x1319, the size
`tools/pc/hd_recipes/anime_frame_*.png` are drawn at, is already a ~27x
reduction in area by the time it's on screen. That's a plain box-filter
average, which is lossless of whatever contrast is actually there (not a
quantizer bug -- checked by reimplementing the exact algorithm and by
running a bold checkerboard through the same pipeline, which stayed
perfectly crisp), but low-amplitude texture -- fine marbling, a soft
gradient a few pixels wide -- is exactly what that average erases first,
no matter how good it looks at full size. Draw frame art bolder than
looks necessary up close; `anime_frame_*.png` needed a contrast pass
(HSV-space unsharp mask plus a touch of marbling) after the first version
read as a flat color once actually in the game.

Magic, trap, ritual and equip cards have no level, ATK or DEF to draw --
`art`/`atk`/`def`/`stars` keep the monster layout, and `CARD_LAYOUT_ART`/`CARD_LAYOUT_
ATTRIBUTE` instead answer from `spell`'s `art`/`icon` for those four classes:
a different place for the same elements, not different ones --
func_80028B08.c still draws retail's own art/attribute textures there,
unchanged, just stretched into `spell`'s box instead of `art`'s/
`attribute`'s. A style's own `art` places the picture on these cards as well
(the FM Editor writes `art` in every style), unless the style has a `spell`
`art`; only the layout's shared `art` is the monsters' alone. Retail's elemental-attribute texture is not meaningful for
a non-monster card, so what actually shows in `icon`'s box today is
whatever that read happens to be -- a mod wanting something deliberate
there (a card-kind badge, say) has nowhere resident to read one from yet;
a Build Deck badge sheet and a duel-resident word texture were both tried
and backed out (wrong VRAM residency and wrong shape, respectively).

The shared keys of a `card_layout` are read from one mod at a time -- the last
applied one that declares more than `frame_styles`, the same "a later mod
wins" rule other singular keys follow -- so two whole layouts together are the
last one's, not a merge of both. Frame styles do combine
([Layouts of several mods](#layouts-of-several-mods)).
Forbidden Memories HD carries this as its own `full_bleed` setting, no code
of its own needed: `tools/pc/hd_assets_pack.py`'s `--anime-frame-<kind>`
flags default to `tools/pc/hd_recipes/anime_frame_<kind>.png` if present,
so a normal build picks this up with nothing extra to pass. `--anime-frame-<kind>
none` gives a kind no picture even where `hd_recipes` has one (effect monsters
then wear the monster frame). A model for writing another: a pure data mod, no
`library`, with one `full_bleed` setting, frame styles and rules, and the
positions above.

### Layouts of several mods

Every applied mod's `frame_styles` is read, and a style is drawn by the mod
that declared it: its pictures are in that mod's folder, its own parts
(`art`, `atk`, `stars`, ...) place the card's elements, and it is on while
**that mod's** `full_bleed` setting is: off until the player turns it on, or
on from the start when the mod's `settings` entry for `full_bleed` has
`"default": 1`. (A mod whose `card_layout` holds only `frame_styles`, below,
and that declares no `full_bleed` setting has its styles always on: only the
cards that name one, or whose `frame` color is a style's name (below), are
drawn in it.) The shared keys (`frame_for`,
`default_style`, `default_styles`, the layout's own `art`, `atk`, `def`,
`stars`, `attribute`, `spell`, `digits` and `type_label`, and the older
per-kind `frame`) come from one layout, as above.

A `card_layout` with **nothing but `frame_styles`** adds styles and takes none
of that away from the layout before it. A cards mod that brings its own
frames is written that way: its cards name its styles with `frame_style`, and
everything else keeps the frames and positions of the player's other layout
(Forbidden Memories HD's anime frames, or retail's). Put every part a style
needs inside the style (`art`, `atk`, `def`, `stars`, `attribute`, `title`):
with no shared layout of its own, what it leaves out is retail's place.

How a card finds its style:

- A card's own `frame_style` is looked up in the mod that declared the card
  (the one its identity names), then in the newest mod that has it. The style
  is used while its owner's `full_bleed` is on; off, the card is drawn as any
  other card of the player's frames (so a card made as a copy wears what its
  original does). A name no layout has is noted in the Mods window and the card keeps
  retail's frame.
- Every other card is picked by the shared layout's rules, as before. The rules
  look a name up in the shared layout's own styles first, then the others'. A
  style named for the card's `frame` color may be any layout's, a mod's of
  styles alone too: a cards mod's `"frame": "gold"` card wears the `gold` of
  such a mod while that mod is on, even with the HD pack off.
- A name two mods declare is taken from the newer one, with a note, unless the
  shared layout's own rules or the declaring mod named it: prefix the styles
  of a cards mod (`foil-rainbow`) so they cannot meet another mod's `gold`.

**Known limitation**: the frame image itself does not render in the duel's
own card viewer (opened from the hand) -- `CardLayout_DrawFrame` submits
through a raw depth value that bypasses this codebase's usual depth-sorting,
so it silently draws at the wrong depth there. Everything else (art, stats,
attribute, description) renders correctly in every viewer; only the
decorative backdrop is affected, and only in that one screen.

How it is done: the three retail call sites each ask one place
(`src/pc/cards/card_layout.c`'s `CardLayout_Get`/`CardLayout_FullBleed`/
`CardLayout_IsSpell`) for an element's place instead of carrying a mod's
logic themselves -- `src/game/card_preview.c` (`CardLayout_*`: title, stats, stars,
attribute, art, frame), `src/game/duel_effect_states.c` (`DuelEffect_UpdateCardViewerState`: the description box,
always left visible today) and `src/game/card_preview.c`'s
`func_800291E0` (the frame's own list membership). Each of the first two
call `CardLayout_SetCard` with the card it is about to draw before asking
for anything else -- its frame kind is `Cards_FrameColor` if a mod gave the
card one (whatever its real type), else bucketed from `Cards_Type` (equip
takes magic's), monster with no card named yet. None of those three change
at all with no `card_layout` mod applied -- `CardLayout_Get` answers with
retail's own constants, byte for byte. The frame texture is decoded once
into a VRAM bank by `src/pc/cards/card_layout_art.c`, the same shape
`src/pc/cards/star_icons.c` and `src/pc/text/glyphs.c` use for theirs,
re-decoding whenever `CardLayout_FramePath` answers a different file --
which a kind change already does.

**What a reload refreshes.** The pictures are kept by path, and a path says
nothing of the file behind it. Turning a mod off and on again in the Mods
window (Apply each time: an Apply that changes nothing is not a reload)
drops everything `card_layout_art.c` kept of them -- the decoded frames, the
hand/field/back/Library/caption sprites, the digit strip and the texture
pack's decoded PNGs it kept unused, spares of earlier styles included
(`TexturePack_BankImagesForgetSpare`) -- and the next draw reads the files
again (`CardLayoutArt_Clear`, which every cell function runs by itself when
`Mods_Changes` has moved). Turning *any* mod on or off counts, not only a
`card_layout` one, and resets these caches once; the next hand or duel after
it decodes the styles on screen again, a one-time hitch. So editing `frames/*.png` in place and switching
the mod off and on shows the new pictures with no restart; editing them
while the mod stays on shows them at the next launch or reload, and with no
`card_layout` mod nothing is ever dropped. The card viewer's `back_image`
keeps one HD sprite at a time, so going from a style with a small back to one
with a larger back and returning shows each style's own picture over its
whole box. The manifest key itself is checked by
`tests/pc/card_layout_test.c`; the pictures' lifetime by
`tests/pc/card_layout_art_test.c`.

## The duel's pictures

A mod may move, size, color, hide or replace the duel's pictures with a
`"ui"` object: each half of the life-point panel with its digits, the FIELD
box, the card bar and the two cursors, and rearrange what the card bar
shows -- the card's name, its ATK and DEF, its icons. The FM Editor's UI
tab draws them from your disc and drags them about.

```json
"ui": {
    "duel": {
        "lp_opponent": {"y": 24, "tint": "#FF9090", "digits": "#FFE040", "label": "RIVAL"},
        "lp_player": {"y": -28, "scale": 120, "image": "art/lp.png"},
        "field": {"y": 40, "scale": 110, "tint": "#80C0FF"},
        "card_bar": {"tint": "#C0C0FF",
                     "name": {"x": 40, "tint": "#FFE040", "spacing": 1},
                     "atk": {"x": 55}, "def": {"x": 55},
                     "type": {"x": -237}, "stars": {"x": -237}, "kind": {"x": -237}},
        "hand_cursor": {"tint": "#FFFF40", "scale": 150},
        "field_cursor": {"hide": true}
    }
}
```

| Picture | What it is |
|---|---|
| `lp_opponent` | the panel's top half: LP, COM and the opponent's life points and deck count; up and down only, at most 161 % (201 % drawn from an `image`) |
| `lp_player` | its bottom half: YOU and the player's; the same |
| `field` | the FIELD box, with the terrain's name; up and down only, at most 130 % |
| `card_bar` | the strip under the hand; the hand's cards slide in and out with it, so it stays where the game has it, at its size: only its colors, a picture of its own or none. What it shows are its parts, below |
| `hand_cursor` | the red arrow under the card the cursor is on |
| `field_cursor` | the frame round the zone a card is going to |

| Key | Meaning |
|---|---|
| `x`, `y` | moved by so many of the game's pixels, -400 to 400 across (the cursors only), -300 to 300 down |
| `scale` | its size in percent, 25 to 400, about its middle (100 as it is; less for the panel's halves and the box, below) |
| `tint` | its colors multiplied, `#RRGGBB` (`#FFFFFF` as they are; a color can only darken what is there) |
| `hide` | `true`: not drawn |
| `image` | a PNG in the mod drawn instead, over the picture's place (moved and sized with it), `width` and `height` its size in the game's pixels instead of the picture's |
| `digits` | the LP halves: the color of their digits, over the game's (lit on that side's turn, dimmed on the other's) |
| `label` | the LP halves: words in place of COM or YOU, at most 15 letters, set in the font the card names are (with View > Opponent's name for COM the opponent's name shows there; a label wins) |

### The card bar's parts

What the card bar shows is not part of its picture: the game writes it over
the bar as one line of text (the card's name, the sword and ATK, the shield
and DEF, the icons), each time the cursor moves. Its parts are keys of
`card_bar`, each moved, colored or hidden on its own:

| Part | What it is, where the game puts it |
|---|---|
| `name` | the card's name, 8 x 12 letters from (16, 212); a monster's at most 24 letters, another card's 28 |
| `atk` | the sword and the ATK digits, from (211, 210) |
| `def` | the shield and the DEF digits, a row down |
| `type` | the icon of the card's type (Dragon, Spellcaster, Magic...), at (253, 210) |
| `stars` | a monster's two guardian stars at (271, 210) and (289, 210); on the field, the one it has on at (279, 210), and only that for an opponent's face-down monster |
| `kind` | a magic, trap, equip or ritual card's word, at (271, 210) |

Each takes `x` and `y` (moved by so many of the game's pixels), `tint`,
`hide`, and the name `spacing`: pixels added between its letters, -3 to 2
(each letter's place counts the spaces before it). A part stays on the
bar's dark panel, the same under the hand and on the bar's higher look
(over the hand, while a card is placed, a target chosen or the field
looked at from the hand; its words 87 higher): under the hand from x 14 to
306 and y 208 to 228, the name at its longest (28 letters, spread by its
`spacing`). The letters' cells are dark, so off the panel they would show
as dark boxes; a part moved further is drawn at the nearest place on it,
noted. The parts move as the bar does when it slides in and out. What is
left where the game has it: the Swords of Revealing Light line and the
GUARDIAN STAR words the bar shows over the field when a card is aimed at,
and the bar's own place and size. The parts can overlap: a long name runs
into what is moved where it reaches (the editor says so). The bar's own
`tint`, `hide` and `image` are its picture's only; its parts are drawn over
whichever it is.

View > Duel HUD at the 16:9 edges (`duel_hud_edges`, off) does the same for the
life-point panel and the FIELD box with View > Aspect 16:9: they sit at the
right and left edges of the wider picture, as far out as a mod's `x` would put
them, read when a duel starts. (The widescreen renderer clips sprites to the
4:3 frame and lets polygons run past it, so a piece that reaches over an edge is
drawn as a quad.)

Everything is done as the game draws the pictures, never to the game's own
objects, so its slides, the turn's colors and the cursors' moves go on as
they do. The game hides the panel and the FIELD box by sliding them off the
side of the screen (the panel right, the box left, for each battle and the
duel's end, and for Exodia a shorter way), so those move up and down only:
moved so, a half or the box slides with the game's, pixel for pixel, and is
off the screen when the game's is. An `x` for them is left out, and a size
that would still reach onto the screen where the game slides them to is
brought down to the most that does not (an LP half reaches 8 further with
a fifth digit, LP over 9999; a picture by its own `width`), both noted. A
piece of a sized one goes off the edge as the game's own would, where it is
drawn. The
digits and the label go with their half; the label is not drawn over a
half's `image`,
which has words of its own if it wants them, and the digits are. A moved
picture keeps its place among the others: the panel is still under the hand.
The pictures are drawn as the game draws them at the console's resolution;
above it (View > Internal 2x, 4x) a sized picture is not blurred, and the
mod's PNG is drawn at up to four times the size it takes (as many times as
fit in 1536 x 256 texels), as a texture of its own (the software GPU's
texture bank 14: nothing of the duel's VRAM is used). A PNG with no more
detail than the size it takes is drawn at that size.

Every applied mod's `ui` is read when a duel starts, a later mod's value
winning key by key. A key the game does not know, a value out of range or
a PNG it cannot read is noted beside the mod in the Mods window. How it is
done: [`src/pc/cards/duel_ui.c`](../src/pc/cards/duel_ui.c) (the card bar's
parts as its text is laid out, `DuelUi_TagEntry`, and drawn, `DuelUi_BarEntry`),
read by `src/pc/platform/ui_config.c`, checked by `tests/pc/ui_config_test.c`;
in a duel by `tests/pc/editor_cardbar_runtime.py`.

## Rules: fusions, equips, rituals, drops, decks and more

A mod may change what fuses into what, what an equip card may equip, what a
ritual needs and makes, what each opponent drops and what its deck is dealt
from, with no code and naming cards by name:

```json
"fusions": [ {"with": ["Kuriboh", "Mystical Elf"], "result": "Celtic Guardian"},
             {"with": ["Baby Dragon", "Time Wizard"], "result": null} ],
"equips":  [ {"card": "Legendary Sword", "add": ["Dragon"]} ],
"rituals": [ {"card": "Black Luster Ritual", "tributes": ["Gaia the Fierce Knight"],
              "tributes_from": "hand", "result": "Black Luster Soldier"} ],
"drops":   { "Simon Muran": {"pow": {"Blue-eyes White Dragon": 20}} },
"decks":   { "Heishin": {"Dark Magician": 60, "Kuriboh": 0} }
```

Weights are out of 2048, as the game's are, and the pools are always brought
back to 2048. A deck may be fixed instead, its forty cards counted out by
copies with no limit of three (`{"fixed": true, "Kuriboh": 4, ...}`).
`"chest_overflow": {"limit": 3, "starchips": 3}` keeps 3 copies of a card in
the chest and makes each card past them worth 3 starchips instead of lost.
`"terrain_bonus": {"Forest": {"Beast": 300, "Fairy": -200}}` sets, in points,
what a terrain gives a monster type.
New fields can be named here as well; see [Fields](#fields-names-pictures-and-bonuses).
A ritual takes one to five tributes, from the field (as on the disc), the
hand (`"tributes_from": "hand"`) or both (`"both"`).
An equip entry's `"bonus": 800` and `"bonus_if": {"Dragon": 1000, "Light": 700}`
set what it adds, in place of the disc's +500 (`"bonus_attack"` and
`"bonus_defense"` set ATK and DEF apart), and a top-level
`"equip_bonus_default": 700` what every other equip adds.
`"trap_thresholds": {"House of Adhesive Tape": 800}` sets, in points of ATK,
the attack each attack trap springs on.
`"passwords": {"Blue-eyes White Dragon": {"password": "00000001", "starchips": 100}}`
sets what the Password screen takes for a card and what it costs;
`"all": {"password": "card number", "starchips_percent": 10}` does every card.
`"limits": {"stats": 30000, "life_points": 16000}` raises the ATK and DEF cap
and the life points a duel starts with, and `"limits": {"card_drops": 5}`
makes every won duel deal 5 cards whatever the player set in Game > Card
drops ([card drops](card-drops.md#a-mod-that-sets-it)); `limits` also sets how far healing
goes, each side's and each duelist's LP, the two-player LP choice, the most
starchips, the chest and the Free Duel record, up to what the game keeps
them in (65535 for ATK, DEF and LP: the game's headers declare those fields
unsigned on the PC, so a code mod built against them reads them right), and
the duel's numbers take a fifth
digit where they need one. These are the rules a community mod
such as The Wicked Gods changes in its code; with them it plays close to its
own rules without C. The Wicked Gods also makes a monster's attribute count on
a terrain and lets monsters be equips: those need a code mod or the port
itself. Several mods' edits of the same opponent add up rather than
replace each other. A fusion, equip or ritual entry with `"setting"` is
read only while that setting of the mod is on, so the player can switch
groups of rules in the Mods window. [Gameplay tables](gameplay-tables.md) has every key, the
opponents' names, and how the rules combine. Like cards, they need a restart.

The [FM Editor](../tools/pc/fm_editor/README.md) (`python tools/pc/fm_editor`)
reads these tables and the cards out of the player's own game files and
writes a mod folder whose `mod.json` holds only what was changed.

### Models of any size (.glb)

A monster made in Blender, or for any other game, with its own skeleton, animations and images, as large as the player's machine can draw:

```json
"min_api": 38,
"models": [
    { "name": "dragon", "glb": "models/dragon.glb", "base": "Baby Dragon" }
],
"cards": [
    { "copy": "Baby Dragon", "name": "Marsh Dragon", "model": "dragon" }
]
```

That is all of it. The card fights as that dragon in the 3D battle, stands on the field with 3D Monsters, turns in the Library, and a script loads it by its
name. `examples/mods/own-monster` is a whole one, with the program that makes its file.

**The body and its skin.** The game goes on with a monster of its own, the *body*: the `base`'s from the disc, or the mod's, if the entry has a `file` too (a
[record](#the-record) or a [bigger model](#bigger-models)). The body is what is loaded, moved and saved. The .glb is drawn in its place by the graphics
processor, where that can be done. So:

- the attack's beams and sounds, the camera and the length of every step of the fight are the body's: choose a `base` that attacks as yours should;
- a save state and a replay are the same whether the player sees the .glb or the body, and no larger;
- **where it cannot be shown the player sees the body**: at Internal resolution 1x, with Video > 3D models on the GPU off, with the original console look,
  without OpenGL 3 (or OpenGL ES 3), or when there is no memory for it. Game > Mods says so beside the mod, and why. A `file` with a simpler model of your own
  makes that yours as well. Video's settings may be changed in the middle of a fight.

**Animations** are found by their names, in Blender the actions'. Write them small or large, and with what you like after the word (`Attack_01`):

| the monster | clip | without it |
|---|---|---|
| appears: before each 3D battle, and now and then in the Library | `appear`, `enter`, `entrance` or `spawn` | rests |
| rests | `rest`, `idle` or `stand` | the only clip there is; else it stands still |
| attacks, put down with the card's first Guardian Star | `attack1` or `attack` | rests |
| attacks, with the second | `attack2` or `attack` | rests |
| is struck, and stands | `hit`, `hurt` or `damage` | rests |
| guards | `guard`, `block` or `defend` | `hit` |
| falls | `defeat`, `fall`, `death` or `die` | rests |
| has won, and now and then in the Library | `win`, `victory`, `cheer` or `taunt` | rests |

All of the disc's monsters have a step for each of these, so each is seen: the entrance is the first thing that a 3D battle shows of your monster, for some two seconds.

`"clips": {"rest": "Walk", "attack": "Bite", "defeat": "Collapse"}` in the entry names others (`appear`, `rest`, `attack1`, `attack2`,
`attack` for both, `hit`, `guard`, `defeat`, `win`; and `row9`, which no monster of the disc has), in any language. The rest goes round at its own speed. Every other clip is made as long as
the body's step, so that the blow lands when the game says so: a clip much longer than that looks hurried, which its `base` decides (most attacks take one to three seconds). From one to the next the bones take six frames.

**Size and place.** It is made as large as the body, whatever the file's units: as high as what is seen of the body at rest, and no broader, unless it would be
less than half as high then. Its lowest point at rest is where the body's lowest is, so over a body that hovers it hovers too, and the file's middle is under the body's. In front is Blender's front view (towards -Y).

| key | |
|---|---|
| `size` | percent of that size; 150 is half as large again |
| `turn` | degrees to turn it by, when it was made looking another way |
| `follow` | `false`: it stays where it stands. Else it goes where the body's attack carries it over the floor, so make your clips in place |
| `light` | `false`: the colours as they are in the file, for light that is painted on |

**From Blender**, step by step:

1. One armature, its meshes bound to it (Object > Parent > Armature Deform); a horn or a sword may hang on a bone as an object of its own. Look
   from the front (numpad 1): the monster should look at you. Its middle and its feet at the origin are not needed, but keep it near.
2. An action for each clip, named as in the table: `Rest`, `Attack1`, `Attack2`, `Hit`, `Guard`, `Defeat`. Animate it in place. Begin and end the
   attack near the pose of the rest; let `Defeat` end lying, as the monster fades out there.
3. In the Action Editor press *Stash* or *Push Down* for every action but the last: an action that is neither the active one nor stashed is not exported.
4. Materials: the Principled BSDF with an image in *Base Color*. Images have to be PNG: open a JPEG in the Image Editor and save it as a PNG (Image > Save As), and use that.
   For cut-out hair or wings connect the image's *Alpha* as well. Switch *Backface Culling* off for what is seen from both sides.
5. File > Export > glTF 2.0: *Format* **glTF Binary (.glb)**; Transform **+Y Up** on; Data > Mesh > **Apply Modifiers** on (a mirror or a subdivision is
   not in the file without it); Material > *Images* **Automatic**; *Compression* **off**; Animation on, *Animation mode* **Actions**. The rest as it comes.
6. Put the file into your mod's folder, write the `models` entry, start the game and open Game > Mods: the mod's page has the count of triangles. The log
   has which clip was found for what. In 3D battles and in the Library you see it at once; nothing has to be built.

Any size will do, metres or centimetres; `size` in the entry makes it larger or smaller than the body.

**The editors and the one-click builder.** There is nothing to build: a .glb is read as it is, so the [one-click builder](#one-click-build-a-mod-with-nothing-installed)
is for the C of a code mod only, and leaves the file and the entry alone. Neither the in-game editor nor the FM editor has a page for `models` yet: write the
entry into mod.json by hand. Both keep it, and a card's `model`, when they save the mod, and the FM editor says that such a mod needs API 38.

**What is taken** of the file is what a [scene](#3d-models) takes (search for "What is taken" there: PNG images only, no compression), and besides:
armatures, up to four bones for each vertex, and objects that hang on a bone or are moved by a clip, 1,024 of both together; clips of place, rotation and
scale, stepped, linear or curved. Shape keys are left out. The log names what is, with the bones and which clip is for what.

**How much it may have** is for you to judge: 50,000 triangles, 200,000, more. The game counts them for the player in Game > Mods and refuses none for being
many; the reader's limits are the scene's, against broken files. On one phone, a Samsung Galaxy A22 (a slow one, of 2021), a 3D battle kept the game's 30 frames
a second at Internal 2x with 14,000, 50,000 and 200,000 triangles: over 33 seconds 0, 1 and 2 frames came late, and none with the disc's monster. At Internal
4x some 40 came late, with the .glb and without it. What it costs is the graphics processor's: the rest of the game has the same work
for 200 triangles and for 200,000. Memory is some 40 bytes a vertex and 4 a pixel of its images, in the game and again in the graphics memory; the monsters that were
shown last are kept, up to 2 GB of them (448 MB in a 32-bit game) and a sixth of the machine's memory (a twelfth on a phone, where the graphics memory is the same), and
one that does not fit shows its body until it is loaded again.

**Reading it takes time**, on the game's own thread, as its model is loaded: before a 3D battle that is hardly seen, but on the field with 3D Monsters, or as a script loads it, the game
stands still for so long. On a busy server 200,000 triangles took 0.45 to 0.7 seconds, with four images of 2048 x 2048 0.9 to 1.2, with sixteen 1.8. Once read it stays while there is room.

What a texture pack or a bank of your own (`texture_pages`) paints is the body's. An attack that makes parts of the body glow, or turns it to stone, leaves the .glb as it is.

## Card Types: names and new monster types

`card_types` is the type registry. It works like Guardian Stars: it gives a
stable numeric field a human name, so cards and rule tables may use the name.
Existing IDs retain their game behaviour; a mod may rename any of them. The
type bank has IDs `24` through `255` for new monster types. Every new type is
stored beside the disc's five-bit field; untouched original routines receive
the Dragon monster encoding as a safe compatibility value, while framework
rules and the custom-type renderers use the banked identity. The port-owned
terrain, equip, ritual, fusion and monster-effect paths use the banked type.
An original routine that reads the packed retail field directly still treats a
custom type as Dragon; mods that need to change one of those retail-only
effects must provide its rule or hook.

```json
"card_types": {
    "types": [
        {"id": 0, "name": "Wyrm"},
        {"id": 20, "name": "Spell"},
        {"id": 24, "name": "Cyberse", "icon": "icons/cyberse.png"}
    ]
},
"cards": [
    {"copy": "Blue-Eyes White Dragon", "id": "codec-dragon", "name": "Codec Dragon", "type": "Cyberse"}
],
"terrain_bonus": {"Forest": {"Cyberse": 300}}
```

`id` is `0` through `23` to rename a retail type, or `24` through `255` to
declare a new one. IDs `20` Magic, `21` Trap, `22` Ritual and `23` Equip keep
their mechanics even when renamed. A new ID is always a monster: it can be
used for a card's `type`, terrain bonuses, equip targets and bonuses, ritual
requirements, and monster-effect filters just like the twenty retail monster
types (all but `255`, which a monster effect's `type` filter cannot name). It gets the ordinary monster frame. An optional `icon` is a relative
PNG path inside the mod; it draws only for that custom type in the card
viewer, deck/list, trade and duel interfaces. It is placed in a dedicated
sprite bank, so it never replaces `assets/monster_type/dragon.png` or the
icon of any retail Dragon. Its own palette is used, and its PNG supplies the
HD image where HD rendering is active.

Type IDs are stored in the loaded card tables, so changing an existing ID's name does
not convert cards. Later active mods replace an earlier name for the same ID.
A card or rule may use either its numeric ID or its currently declared name;
the original retail spelling remains an alias after a retail type is renamed,
so existing rule mods keep working.
Names are case- and punctuation-insensitive and must be unique across retail
and custom types; a colliding declaration is rejected. The game warns when a
display name drops unsupported glyphs; manifests still refer to the original
UTF-8 name.
Use `card_types` and set `"min_api": 15`.

## Attributes: names and new attributes

Cards keep their attribute in four bits. The game uses `Light`, `Dark`,
`Earth`, `Water`, `Fire` and `Wind` (ids 0 through 5); ids 6 and 7 are
reserved by its magic/trap presentation. A mod can rename the retail six and
declare new monster attributes, ids 8 through 255. The names can then be
used everywhere a card attribute is accepted: cards, an equip's `bonus_if`,
and a monster effect's attribute filter.

```json
"attributes": {
    "attributes": [
        {"id": 0, "name": "Radiant"},
        {"id": 8, "name": "Metal", "icon": "icons/metal.png"},
        {"id": 9, "name": "Void"}
    ]
},
"cards": [
    {"replace": "Blue-eyes White Dragon", "attribute": "Metal"}
]
```

Later mods replace a name for the same id. Attribute ids are deliberately
fixed in a mod: cards and rule tables keep the nibble, so changing an id's
meaning changes every card that uses it. Names need at least one letter or
number and cannot normalize to a numeric attribute id (so `8-` is not a
valid name). Every declared attribute may
also give `icon` a PNG to draw it from the attribute texture bank. Custom
attribute icons always use the PNG's palette and scale through the texture
pack at the game's internal resolution. Give it a numeric id in hand-written
mods when sharing with older tools that do not yet know its name.
Use `attributes` and set `"min_api": 16`.

## Fields: names, pictures and bonuses

`fields` is the duel-field registry. The board's initial `Normal` field,
and the retail fields `Forest`,
`Wasteland`, `Mountain`, `Sogen`/`Meadow`, `Umi`/`Sea` and `Yami`/`Dark`.
Each new entry receives the next free field id (7 through 255); `replace`
names `Normal` or one of the retail fields when the entry changes its board.
`Normal` is an image-only replacement, not a field spell or a terrain-bonus
target. A field name can
then be used wherever a field is accepted, including a tower floor and
`terrain_bonus`. `image` is one PNG relative to the mod folder. The engine
cuts its 256x254 board layout into the five floor strips, exactly as the FM
Editor does, so no texture-pack manifest is needed.

Added fields live in the field bank: their 7--255 rule ids are independent
of the six retail board uploads. This means any number of custom fields may
reuse the renderer's retail slots without one mod's picture replacing another
one. When a card changes to a custom field, its own banked picture is selected
immediately; disabling every such mod leaves the retail renderer and models
unchanged.

The centre band is 46 pixels high. By default the board uses the retail
repeated/mirrored centre half: the same picture is drawn in full on each half,
flipped left-right on the half nearest the camera, so it folds at the seam
between them. Set `"mirror": false` on an added field to read its one centre
picture once across the whole strip instead: the picture's top half stretches
over the far half of the strip and its bottom half over the near half,
right way round, continuing past the seam rather than folding there. No
second image or manifest entry is needed.

A monster effect with `"do": "change_field"` uses the same animated
field-spell sequence as a retail Field Spell. The field-bank image is selected
first, then the game's swirl, sound and delayed board swap run normally.

```json
"fields": {
    "fields": [
        {"replace": "Forest", "name": "Grove", "image": "fields/grove.png"},
        {"name": "Volcano", "image": "fields/volcano.png", "mirror": false}
    ]
},
"terrain_bonus": {"Volcano": {"Dragon": 500, "Aqua": -300}}
```

Later active mods may replace a field's name and image; the original retail
names remain aliases after a rename. Names compare without case or
punctuation and must be unique. Use `fields` and set `"min_api": 20`.

## Guardian Stars: names, icons, new stars and matchups

The disc has ten stars in two cycles (Mars, Jupiter, Saturn, Uranus, Pluto,
Neptune; Mercury, Sun, Moon, Venus), each strong against the next in its
cycle. A mod may rename them, redraw their icons, add stars 11 to 15 and say
what every star gets against every other, which makes Pokémon types,
Digimon's Vaccine, Virus and Data, a pantheon or anything else:

```json
"guardian_stars": {
    "stars": [
        {"id": 11, "name": "Fire", "icon": "icons/fire.png", "beats": ["Grass"]},
        {"id": 12, "name": {"en-us": "Water", "fr": "Eau"}, "icon": "icons/water.png", "beats": ["Fire"]},
        {"id": 13, "name": "Grass", "icon": "icons/grass.png", "palette": "own", "beats": ["Water"]},
        {"id": 1, "name": "Ares"}
    ],
    "matchups": [ {"attacker": "Water", "defender": "Fire", "bonus": 1000} ],
    "default_bonus": 500,
    "replace": false,
    "choice": "ask"
}
```

What a matchup is. For each ORDERED pair, the attacker's star and the
defender's, the game has one signed number: what `Duel_CalcGuardianStarMatchup`
returns, the disc's +500, -500 or 0. The battle adds it to the attacker's
side of the comparison (capped at the ATK/DEF cap, a mod's
[`limits`](gameplay-tables.md), 9999 without one; there is no lower clamp),
as the disc adds its 500 ([the game](research/the-game.md), §5.8). So
"super-effective" is a pair at +1000, "neutral" 0, and "immune" is 0 too:
nothing here invents a battle rule the game does not have. The pair
backwards is its own entry, so a matchup may be one-sided.

| Key | Meaning |
|---|---|
| `matchups` | pairs: `attacker` and `defender` (a star's number or any of its names), `bonus` (points, -32767 to 32767; the default bonus when left out), `"mirror": true` to set the reverse pair to the opposite as well |
| `default_bonus` | what the disc's two cycles give instead of 500 (both signs), and what `beats` and a matchup with no `bonus` give |
| `replace` | `true`: every pair starts at 0, the disc's cycles gone |
| `stars` | declares a star: `id` 1 to 15, `name` (a string, or one per language: `en-us`, `en-eu`, `fr`, `de`, `it`, `es`, and `default`), `icon` (a PNG in the mod), `palette` (`game`, the default: the disc's stars' own 16 colors, as the game draws them; `own`: the PNG's, up to 15), and `beats` (stars it is strong against: +default for it, -default for them) |
| `choice` | at a summon: `ask` (the disc's SELECT A GUARDIAN STAR box), `first` (no box: the first star), `best` (no box: the star that does better against the opponent's face-up monsters, what it gains attacking them less what they gain attacking it; the first on a tie or with none) |

A minimal mod is one matchup; everything left out is the disc's. Where two
mods set the same pair the later one wins. Stars 11 to 15 are neutral against
every star until something says otherwise. A new star without a `name` is
"Star 11" (a translation's `[8322]` stands over that, since the names bank
has star N's name at `0x8317 + N`), and without an `icon` a plain disc in
the stars' colors. A card names them in its `stars` as it names the disc's
(`"stars": ["Fire", "Sun"]`, or `[11, 8]`).

One star. A card whose second star is none (`"stars": ["Fire", 0]`) or the
same as its first has only that one: there is no choice when it is summoned,
even with `ask`, and the card view shows one star. A first star of none with
a second (`[0, "Sun"]`) is the same one-star card, `["Sun", 0]`: the duel
reads the first star unless the second is chosen, so the game puts it first.
None is `0`, `null`, `"none"` or the FM Editor's `"(none)"` (a star a mod
names "None" is that star instead).

No star. A monster with both none (`"stars": [0, 0]`) has no star at all:
no SELECT A GUARDIAN STAR box at a summon, no star bonus given or taken (it
meets every star at 0 both ways, the AI's sums too), and nothing where a star
would be drawn: the field bar and the lists show no icon and no name, the
card view (the duel's, the Library's) lays it out as it does a magic card,
with no GUARDIAN STAR heading, and its battles have no star effect. This is decided for star 0
only once a mod has made such a monster, since the disc's arithmetic gives
star 0 a bonus against some stars (+500 against Mars, -500 against Pluto)
and nothing of the disc has it on a monster. A `replace` entry that turns a
magic, trap, ritual or equip card into a monster and says no `stars` still
takes its model's (or the Sun and the Moon); one that says `[0, 0]` has none.
No card of the disc is any of these, so without a mod nothing changes. A
`stars` that is not a list of two, or names no star, is noted in the Mods
window and left out, and the card keeps the stars it had.

The on-screen modifier climbs to the pair's own value, by 16 an update as on
the disc up to 512 and faster past it, so it never takes longer than the
disc's 32 updates; the yellow and red label goes by the sign, as before.

Icons are made at the console's size (16x16, 4 bits) in a texture bank of the
port's (`src/pc/cards/star_icons.c`) and drawn wherever the game draws a
star: the SELECT A GUARDIAN STAR box, the card view, the field bar, the
lists and the battle's star effect. The disc's ten are in the boot sheet
(`sheets/boot/a-c1-4-pb60500.png` from `tools/pc/extract_images.py`), so a
texture pack can also repaint them there at any resolution, one entry a
star: `"archive": "WA_MRG.MRG"`, `"offset"` `0xB51840 + ((N-1) % 8) * 8 +
((N-1) / 8) * 0x800` for star N, `"words": 4`, `"rows": 16`, `"stride": 64`,
`"bpp": 4`, `"clut_offset": 0xB60500`, `"clut_entries": 16` (the stars have
that palette to themselves, so nothing else changes). A mod's `icon` is not
drawn above the console's resolution yet: texture packs follow what the game
uploads to VRAM, and the bank the icons are made in has no such shadow.

The Mods window notes a star no card has, a card whose star no mod declares,
a declared star with no matchup, and a bonus past the stat cap. The
[FM Editor](../tools/pc/fm_editor/README.md)'s Guardian Stars tab edits all of
it, with the grid, and sets many cards' stars by attribute or type.

Limits. The stars are 4-bit fields of every card's stat word
(`gDuel_adwCardStats`, bits 18-21 and 22-25), so 15 is the most there can
be; more would need a wider card record in every table that holds one.
Every place that turns a star into a bonus, a name or an icon reads it from
that word by the card's id (`Duel_CalcGuardianStarBonus`,
`func_80023144`, `func_80037DA4`, and the AI's `func_80027DF8`), with the
record's flag `0x200` choosing the second: a future card effect that changes
a monster's star in a duel ("Terastalization") would give the duel record a
star of its own (it has three spare bytes, `pad_19`) and have those reads
take it first.

## Duelists: more than the disc has

The Free Duel grid holds forty because the disc lays out forty. A mod may add
its own past that, replace one of the disc's, and give each a deck, drop pools,
a portrait, an AI and conditions for when it appears — as files in four folders
beside the manifest, with no code at all.

```
shadow-duelists/
├── mod.json                     switches the mod on; nothing about duelists
├── duelists/dark-simon.json     who it is
├── decks/dark-simon.json        what it plays
├── drops/dark-simon.json        what you win from it
└── portraits/dark-simon.png     its face
```

The filename is the duelist's id, and anything missing falls back to the
duelist it copies. The same folders are read from the player's own directory,
so a character can be added without touching a mod.

[More duelists](more-duelists.md) has every property, what each folder holds,
how weights, unlocks, the AI row and the rank score work, and the disc layouts
the whole thing rests on.

### How strong each duelist plays

```json
"ai_levels": {
    "Simon Muran": "easy",
    "shadow-duelists:dark-simon": "hard",
    "Heishin": {"level": "normal", "hidden_cards": "all"}
}
```

`"beginner"`, `"easy"`, `"normal"`, `"hard"` and `"expert"`, a number from 0 to 100 for the steps between them, `"original"`
for the disc's own AI, or single settings of AI Hard Mode. The mod works by itself: AI Hard Mode, which comes with the game,
goes on for the duelists named and leaves the others as they are (with a player who turned it on, everybody plays by it, the
duelists that mods add too, but for an `"original"`), in Free Duel, the campaign and the tower, and what the
player set in Game > Mods goes over it. [AI Hard Mode's README](../mods/ai-hard-mode/README.md#a-strength-for-each-duelist-ai_levels)
has what each step adds, every setting and an example of a ladder of five opponents. The in-game editor sets it on an opponent's page (Decks, **AI strength...**).

## The tower: a run of duels

A mod's `"tower"` puts one more button in the title's second menu: a run of
duels, its floors, each an opponent with a field, a deck, starting LP and
rules of its own (no fusions, no equips, held by the game's own checks for the
player and the CPU alike), a reward, and lines of story told as the campaign
tells its own: in its stone-framed box over a scene picture, with up to two of
its large characters on top (the disc's, or PNGs of the mod's). It opens always, after the save has
seen the ending, or on the duelists' unlock conditions; a loss goes back to
the last checkpoint or to the first floor; a save keeps the climb. A duelist a
mod adds may be the tower's alone (`"tower_only"`), let out into Free Duel by a
won floor, and any duelist's `unlock` may ask for a floor won (`"tower"`).

```json
"tower": {
    "name": "The Shadow Tower",
    "unlock": "after_ending",
    "floors": [
        {"duelist": "Simon Muran", "checkpoint": true, "reward": {"cards": ["Kuriboh"]},
         "before": {"scene": "throne room", "lines": ["Show me what you have learned."]}},
        {"duelist": "Seto", "field": "Dark", "no_fusions": true, "life_points": {"opponent": 4000}}
    ]
}
```

A mod with a tower asks for `"min_api": 14`. [Tower mode](tower-mode.md) has
every key, the scenes and characters a story may use, what the player sees,
where the progress is kept and how the screen is drawn.

## Starter decks: what a new game begins with

A mod may write down the forty cards a new game starts with, in place of the
seven weighted pools the disc draws them from. `starter` is one deck, or a
list of them, and one is picked for each new game:

```json
"starter": [
    { "name": "Spellbinder", "weight": 3, "Mystical Elf": 3, "Time Wizard": 3, "Yami": 3 },
    { "name": "Stone Wall", "Battle Warrior": 3, "Hard Armor": 3 }
]
```

A deck is its cards and their copies, adding up to forty, with cards named as
`decks` and `drops` name them. `"name"` is the deck's own, for the Mods window
and the log; `"weight"` is how often it is the deck picked, against every other
offered deck (1 without one, and 0 for a deck kept in the manifest but never
picked). The decks of every applied mod add up.

Writing the cards down, rather than weighting a pool, is what lets a starting
deck hold a card a mod added: the disc's pools are a fixed 722 weights whose
generator reads only the first 720, so no weight can name one. The copies are
the deck, so the three-copy limit does not apply here any more than it does to
a fixed opponent deck — but a deck Build Deck would refuse to take back, with
more than three copies of a card or more than one Exodia piece, says so in the
Mods window and is dealt as written. A deck that is not forty cards is left
out. [The starter deck](starter-deck.md) has the rest, including what it costs
the game's random numbers; `examples/mods/starter-deck` is a working one.

A mod may weight pools of its own instead, with `starter_pools`: a list of
pools, each drawing its own number of cards from its own weights, whose draws
add up to the forty a deck holds.

```json
"starter_pools": [
    {"name": "Weak monsters", "draws": 16, "cards": {"Mystical Elf": 100, "Baby Dragon": 60}},
    {"draws": 24, "cards": {"Dark Magician": 1}}
]
```

They are the disc's seven rows made a mod's to write, and they lift what the
disc's cannot do: a pool here names cards as the rest of a manifest does, so a
card a mod added may be weighted like any other. A written `starter` deck
still wins -- the game asks for one first, then for these, and reads the
disc's rows only when neither is offered. A draw that keeps finding a card
already held three times is retried a bounded number of times, so a pool of
three cards or fewer cannot hang a new game.

## Card packs: booster packs for starchips

A mod may sell packs of cards. The smallest is one line of a list:

```json
"packs": [
    {"name": "Dragons", "price": 50, "cards": ["Blue-eyes White Dragon", "Baby Dragon", "Koumori Dragon"]}
]
```

The Password screen then says △PACKS beside ✕OK ○END; △ opens the packs, ←/→
go through them, ✕ buys one and the big card turns each card over, in the
game's own card, boxes, letters and sounds. The starchips count down as a
password's price does, and the cards go into the chest before the first turns
over. Every option has a default: tiers with odds, a rule per slot, a
guarantee, a pity count, no repeats in a pack, a limit on copies held (and
whether a pack with nothing left for the player is still sold), a stock,
unlock conditions, a secret password, cards from the chest as part of
the price, an image of the pack's own (as the card's art, or with
`"image_style": "full"` the whole picture where the card is drawn), the
reveal and the sounds; and
`pack_shop` sets whether the screen sells passwords, packs or both, several
shops, and whether a save can reroll a pack. The packs of every applied mod
add up; they need a restart, like the tables.

[Card packs](card-packs.md) has every key, how a pack is dealt (always four of
the game's random numbers a card), and what the save keeps.

## Translations

A mod may put the game's text in another language: dialogue, menus, card
names and texts, types and duelists, accented letters included.
`tools/pc/text_listing.py extract` writes the text out of the player's disc
as an editable UTF-8 listing; the mod ships the translated file:

```json
{ "id": "spanish", "name": "Español", "text": "text.txt" }
```

[Translations](translation.md) describes the listing, its codes, the
letters the port draws and how a font is added. Like cards, a translation
needs a restart.

A `text` or `font` entry may be `{"file": "names.txt", "setting": "card_names"}`
instead of a name, which lets the player switch that file off, as a pack
entry's `setting` does (above): it is read only while the mod's declared
setting of that key is not 0. With `"value": N` as well it is read only
while the setting is exactly N, which gives each choice of a `choice`
setting a file of its own ([Translations](translation.md) has an example).
The text is built once, as the game starts,
so a mod with `text` or `font` asks for a restart on its own, and so does a
change to any of its settings (the setting may still say `"restart": true`,
which shows "Requires a restart" beside it). A `setting` the mod does not
declare is noted beside the mod and the file read.

## Card text colors

Every mod may give card-detail text its own one of the game's eight color
ramps. Put `card_text_colors` at the top level of `mod.json`; it needs no
library, setting, or extra file. `cards` is a list of rules. `card` accepts a
card number, its displayed name, or an added card identity. Each of `name`,
`description`, and `guardian_star` is optional, so a rule can color any one
or all three parts. Colors are ramp numbers 0 through 7: white, yellow,
blue, green, grey, orange, red, and the unused eighth ramp respectively.

```json
"card_text_colors": {
  "cards": [
    {"card": "Blue-Eyes White Dragon", "name": 2, "description": 0, "guardian_star": 1},
    {"card": "my-cards:dragon:1", "name": 6}
  ],
  "guardian_stars": [
    {"star": "Mars", "color": 5}
  ]
}
```

`guardian_stars` is optional. It colors that star wherever it appears; a
card's own `guardian_star` rule takes precedence. When two enabled mods set
the same card part or guardian star, the later mod in load order wins. The
rules are read when cards are built, so changing them requires a restart.

Yamyi Mods has an optional **Rarity card-name colors** setting for compatibility
with its older `card_name_color.ini` system. It is off by default. When enabled,
that INI may name or define color slots and assign colors by rarity tier or
per-card override; those colors are applied after `card_text_colors` and
therefore override the manifest color for the card name only. Description and
guardian-star colors continue to use `card_text_colors`.

## When mods overlap

Two enabled mods may change the same thing. Nothing stops that, and nothing
is refused: the game reads every mod in load order and each key decides what
happens, usually the later mod winning. The Mods window says where it
happens. Its **Compatibility** tab lists, by kind and with counts,
everything the selected mod changes that another enabled mod changes too,
one line each: what it is, which mods, and how it comes out. The first four
lines of a kind show; **and N more** shows the rest (up to 200 at a time). The
header counts the overlaps between all enabled mods. A line is in the warning
color when only one mod's change is used, and dim when the changes add up,
agree, or follow an order the winning mod asked for:

```
Fusion 'Kuriboh' + 'Mystical Elf' (Alpha, Beta, Gamma): Gamma wins (later in load order)
Simon Muran's POW drops (Alpha, Beta): both apply and add up (each edits the pool as the mods before left it)
Card 'Blue-eyes White Dragon' (Alpha, Beta): the later mod's description is used; the rest combines
menu.spacing (Beta, Gamma): Gamma wins (it loads after Beta on purpose: after/requires)
```

Load order is the one in the window, before Apply: enabling, disabling or
moving a mod's **Load order**, or changing a setting that switches an entry
on or off, shows the new outcome at once. (What applies live, without a
restart -- sounds, code hooks, data a mod says needs no restart -- goes in
after the mods already in place until the game restarts, whatever the
order says; the restart puts it right.) The list is worked out when the
enabled mods, their order, their settings or the code mods' hooks change,
not every frame, so dozens of mods with thousands of entries each cost
nothing while the window is open (two mods of every pair of 400 cards'
fusions, 79,800 overlaps, take about a tenth of a second).
`MEMORIES_TRACE=mods` writes every line to the log (`overlap: warning: Cards:
...`), for the mods applied at startup and again whenever the window's set
changes.

What counts as the same thing, and how each comes out, as each key's reader
decides it:

| Kind | The same thing | How it comes out |
|---|---|---|
| `data` | a disc file, by name as the disc's lookup takes it (letter case counts; leading backslashes and the `;1` aside), or raw sectors, which meet where their runs of sectors do (raw sectors and a file by name never meet, though the game reads a raw replacement over that file's sectors: the window does not know where the disc's files lie) | replacements: the later is read; patches: the later's bytes where two patch the same bytes, else both apply; a patch over another mod's replacement is written into it, at the disc's offsets (a warning) |
| `audio` | a `music`, `xa` or `sfx` id | the later is heard; two files are never the same sound, whatever their names, each being its mod's own |
| `textures`, `assets` | an image read the same way: archive, offset, size, stride (none for one read row by row, `row_offsets`), depth and palette (an entry the loader leaves out, or whose part is switched off, is not counted); a named asset and a pack entry over the same reading are the same image | the later is drawn; one line per image |
| `cards` | one of the disc's 722 a `replace` names (an added card's identity cannot be replaced) | the later in load order; the line names whose keys are used and whose are dropped. Its stats, stars, frame, model and effect go over the earlier's; its name, text, password, art, plate (`title`), field art and fusion groups too, and when it leaves one out the earlier's is dropped all the same: every replace of a card starts those from the disc; notes add up |
| `fusions` | a pair, in either order | the later's result; `remove`s add up |
| `equips` | an equip card, and its copies (a rule for the card is one for each copy of it, as the game matches the card or its base) | for each monster, the latest entry that says something about it decides (a card before a type before `"replace"` within an entry), so a later rule for a type, or a plain `bonus`, goes over an earlier rule for a card of it, or an earlier `bonus_if`; entries about other monsters add up |
| `equip_bonus_default` | | the later |
| `rituals` | a ritual card | the later's recipe (its tributes, where they come from, and its result) |
| `drops`, `decks` | an opponent's pool, named by name, number, `"all"` (every opponent another mod names) or, in a mod's `drops/` and `decks/` folders, by a duelist of the mod's own (whom it replaces, and the line names him as the mod did, or itself); a pool that is not an object of cards is left out, as the game leaves it | edits add up, each on the pool as the mods before left it; a later `"replace": true` empties it first, and an earlier `"all"` with `"replace": true` empties every pool, so it meets a later mod's edit of any one; a fixed deck (exactly 40 cards) wins over every weighted edit, the later fixed deck over an earlier |
| `starter` | | the decks add up |
| `starter_pools` | every mod's pools, and any mod's written `starter` deck beside them (one the game would deal: forty cards it knows, a `weight` above 0) | the pools add up, and are dealt from only when their `draws` together make the 40 cards of a deck; at any other total they are dropped and the disc's starter decks are used (a warning, even for one mod's pools, when two mods or more are listed; the mod itself also carries a note, with one mod or many); a written deck in any mod wins over every mod's pools (a warning naming whose) |
| `passwords` | a card's password, or its price (`starchips` and `starchips_percent` are two different prices); `"all"` reaches every card another mod names | the later; added cards can be sold too, at a default price of 999999 until a price rule changes it |
| `packs`, `pack_shop` | the shop's rules; a shop by id (a pack is its mod's own, `<mod id>:<id>`); a password the Password screen takes, a pack's or a card's (`passwords`) | the rules are the later mod's, every rule it leaves out back at its default; a shop's name and unlock are the later's, the packs of both in it; of packs with one password, the first in the packs' list (by `order`, else as declared) is sold, and a card with it goes before them all (of several cards, the lowest number) |
| `guardian_stars` | an ordered pair of stars (from `matchups`, `beats`, `mirror`, and `default_bonus` for the disc's cycles; a star named as the mods read so far, its own `stars` first, have named it, as the game reads them); a star's name, icon or palette; `choice` | the later; a later `"replace": true` sets every pair an earlier mod set to 0, and so does the first declaration of a star 11-15 for that star's pairs |
| `limits`, `chest_overflow` | each key, where `stats` is `attack` and `defense`, a life-point start (a number, or `start`) is both `player` and `opponent`, a duelist's own LP is a side (written as a number, it is the opponent's side, as the game reads it; `"all"` is a duelist of its own, which a named one goes over), and `chest_overflow` is the chest and its starchips, 250 and 0 for what it leaves out (one the game leaves out, a `limit` past 1-255 or `starchips` past 0-999999, is no claim) | the later; different duelists add up |
| `terrain_bonus` | a terrain and a monster type | the later; a later `"replace": true` clears the earlier |
| `trap_thresholds` | one of the six attack traps (or a copy of one) | the later |
| `ai_levels` | a duelist | the later, whole; one named goes over any `"all"`. (Not listed in the Compatibility tab) |
| duelists (`duelists/` folder and `"duelists"` list) | a duelist a valid `replace` names; a Free Duel `slot` (40-127, with a `copy`) | the later has the duelist; the earlier keeps the slot, the later takes the next free one |
| `text` | a string id of the listings (an item may name several, `[8001 8002]`) | the later's words |
| `font` | | the fonts add up |
| `title`, `menu` | each key, where the title's and the menus' `spacing` and `entries` are one setting (an entry by its name or its number); a menu button by `"<mod id>:<id>"` | the later; the title's `text` lines add up; a mod loading after another changes its button on purpose, one loading before it is left out (a warning) |
| code hooks | a game function two mods hook (`host->hook`) | the mod applied last is called first; the others run only if it calls its `original` |
| events | an event two mods subscribe to (`host->subscribe`) | all are called, by priority; a before-hook that handles it stops the rest |

Every key is read as the type its reader takes, a list or an object; a
manifest with anything else there (a list where an object belongs) is
read as the game reads it: that key as nothing, the rest as it is.

Information, not a warning:

* **They agree.** Two mods setting the same value (the same fusion result,
  the same threshold, the same words for a string) change nothing between
  them.
* **They add up.** Pool edits, `remove`s, starter decks, starter pools whose
  draws make forty, fonts, title text lines, and two card `replace`s that
  only set different stats.
* **On purpose.** When the winner lists every other mod of the line in its
  `after` or `requires`, it is layered over them by design, and the line says
  so instead of warning. A mod made to go over another should say so with
  `after` (or `requires`, when it needs it).

An entry a mod's setting switches off (`"setting"`, as on a text file, a
pack's image or a fusion, equip or ritual entry) is not counted while it is
off. A code mod's hooks and events are known once its code has run in this
session. A mod's own `settings` never meet another's: each is kept as
`mod.<id>.<key>`. An image whose PNG is missing still counts (the loader
leaves it out), and data a code mod changes by writing memory cannot be
seen. A name or text longer than a line has room for is cut short.

The [FM Editor](../tools/pc/fm_editor/README.md)'s Conflicts tab checks the
mod being edited against the other mods installed beside the game and in the
player's mods folder (or a folder chosen there), with the same lines:
`tools/pc/fm_editor/overlaps.py` is the Python twin of
`src/pc/mods/overlap.c`, and both are tested against the mods in
`tests/pc/mod_overlaps` (and the sets of `starter-pools` there), line for
line and in order (`pc_mods_overlap`, `test_overlaps.py`).

## Code mods

A code mod is **an object file per target**, built from the same sources
by `build_mod.py`:

| Target | File | Game |
|---|---|---|
| `i386` | `<library>.o` | the 32-bit Linux and Windows games |
| `x86_64-windows` | `<library>.x86_64-windows.o` | the 64-bit Windows game (`-windows-x64.zip`) |
| `x86_64-linux` | `<library>.x86_64-linux.o` | the 64-bit Linux game (`-linux-x64.tar.gz`) |
| `aarch64-translated` | `<library>.aarch64-translated.o` | the Android app (the translated arm64 game; see [Android code mods](#android-code-mods-aarch64-translated)) |
| `aarch64` | `<library>.aarch64.o` | the fixed-memory arm64 Android game (v0.3.0 and before; now only `build_game32.py --android-memory fixed`); built only with `--target aarch64` |
| `macos` | `<library>.dylib` | the macOS ARM64 game; built only with `--target macos` (see [Native macOS ARM64 code mods](#native-macos-arm64-code-mods)) |

The `i386` object runs on both 32-bit games: both are 32-bit x86 code with
the same calling convention, so the machine code is the same, and the game
reads the file with its own loader
([`src/pc/mods/object_loader.c`](../src/pc/mods/object_loader.c)) rather than
the system's, so the container is the same too. The 64-bit Windows game
and the 64-bit Linux game each read an x86-64 object of their own with the
same loader (ELF64; the calling conventions differ); one that has only the
32-bit object stays off there with "needs a 64-bit build of this mod" in the Mods window; the Android app
reads its `aarch64-translated` object the same way, and one without it
stays off with "needs an Android build of this mod" (or, when the mod has
only the old `.aarch64.o` of the fixed-memory game, "was built for the
fixed-memory Android game: rebuild this mod"). The notes end with how to
make the missing object: rebuild the mod with `build_mod.py`
([Building one](#building-one)), or with nothing installed, the SDK's
`build-mod.bat` ([One click](#one-click-build-a-mod-with-nothing-installed)). A mod ships
whichever objects it has beside its `mod.json`; `"library": "card-tweaks"`
(or `"card-tweaks.o"`) names all of them, and `"libraries": {"x86_64-windows":
"other.o"}` names one target's file outright. Mod authors supporting every
platform ship every file.

The mod exports one function, described in
[`src/pc/mods/modapi.h`](../src/pc/mods/modapi.h):

```c
#include "pc/mods/modapi.h"

static const MemoriesModHost *host;

static void draw_frame(void) { /* once a frame, while the mod is applied */ }

int MemoriesModInit(const MemoriesModHost *from, MemoriesMod *mod)
{
    host = from;
    mod->api = MEMORIES_MOD_API;
    mod->frame = draw_frame;
    return 1;   /* 0 refuses the load */
}
```

The legacy hooks are `frame` (after the game has queued its own drawing, which is
where an extra pass can draw over the finished picture), `applied` (the
player applied or removed the mod), `reset` (a save state was loaded, so
anything cached from the old game is stale; a jump in a replay is a state load
too, so it gets `reset`, its `register_state` buffer back and the `LOAD/AFTER`
event, [replays.md](replays.md#jumping-in-a-replay); and before that load the
mod's own `open_data` folder of the play is put back as it was at the checkpoint:
a file it wrote since is written back or removed, so a mod that reads its file
again after `reset` reads what it read then) and `shutdown`. Inside `LOAD/AFTER`
the game's clock stands still: a mod can load there what it had in the saved
game (3D Monsters' models) without taking a frame of it. One that waits for a
VBlank there gets it, and the clock goes on from then.

The host table is what a mod is given: `log`/`log_enabled`, `open_asset` (a
file the mod ships), `open_data` (the mod's own file in the user directory,
the only place it may write), `setting`/`set_setting` (whole numbers kept in
the player's settings file as `mod.<id>.<key>`, and read from
`MEMORIES_MOD_<ID>_<KEY>` first when that is set; a key is letters, digits,
`_` and `-`, and `order` is the manager's), `disc_file_start`/
`disc_read`, `pad`, and from mod API 2 `now_us` (a clock) and `map_fixed`
(memory at an address the mod chooses, as model arenas of its own need). API 4 adds `hook`/`unhook`/`symbol`, below; API 5 adds `duelist_id`, which resolves an added duelist's identity to the id it has this run as `card_id` does for a card. API 7 adds `card_notes` and `card_tag`, a card's [notes](more-cards.md#notes-on-a-card) and the `<tag: value>` tags in them. API 8 adds `limit`, the numbers the game caps and its other values as the mods' `limits` set them ([Gameplay tables](gameplay-tables.md#values-atk-def-lp-starchips-and-more)): `host->limit(host, "attack")` is 9999 without such a mod, `host->limit(host, "deck_copies")` 3. API 9 adds `menu_item`, the name of an item of the title's menus, and the event `MEMORIES_EVENT_MENU` ([The title's menus](#the-titles-menus)). API 10 adds the event `MEMORIES_EVENT_MONSTER`: a monster summoned, flipped, at its owner's draw, in a battle, destroyed or destroying the monster it battled, for every monster, with `handled` to skip a card's own `monster_effects` ([Monster effects](more-cards.md#monster-effects)). API 11 adds no entry or event; it marks the mod.json features a game of API 10 leaves out ([Which game a mod needs](#which-game-a-mod-needs)). API 12 adds `sound_add`, `sound_play` and `sound_free`, sounds of the mod's own: `sound_add` copies signed 16-bit PCM at any rate and channel count and returns a handle, and `sound_play(host, sound, volume, pan)` plays it once on the channels the audio replacement mixes the game's replaced sound effects on ([Audio](#audio-songs-voices-and-sounds-from-files)), under the player's sound-effect volume, restarting it if it is still playing, as a game sound effect takes its own voice again. Both work only while the mod is applied, not from `MemoriesModInit`: the host frees a mod's sounds when it is turned off, so a mod adds them when it needs them, or in `applied(1)`. 3D Monsters, as a C mod, played its fighters' arena sounds this way. API 14 adds no entry or event either; it marks the [tower](tower-mode.md)'s mod.json features, API 17 a duelist's [bust](more-duelists.md#bust--the-large-character), and API 18 the [card frames](#frame-styles-and-the-rules-that-pick-them)'s keys. API 23 adds the mouse, for a mod that steers with it: `mouse(host, &dx, &dy, &buttons)` gives the motion gathered since the last call, in window pixels, and the buttons held (bit 0 left, 1 right, 2 middle), over the picture only and nothing while a menu is open; `capture_mouse(host, 1)` hides the pointer and holds it in the window so the motion never stops at an edge, and while it is captured the mouse's buttons do nothing in the game itself (the right and middle buttons are otherwise Circle and Triangle). The capture lets go by itself while a menu, a notice or one of the port's windows has the mouse or the window loses focus, comes back after, and ends with `capture_mouse(host, 0)` or the mod being turned off. `capture_mouse(host, 1)` also takes Escape from the port, and `capture_mouse(host, 2)` takes only Escape and leaves the pointer free, for a pause screen where the player has the menu bar and their mouse: while a mod has Escape, pressing it (or whatever key or button the player gave Exit game in Game > Controls) in the game's window, with no menu, notice or port panel up, does not ask to quit; `mouse` sets `MEMORIES_MOUSE_ESCAPE` (0x100) in the buttons once for that press, on the claiming mod's next call. Under 1 the pointer is let go at that press, so the mod can switch to 2 for its pause screen and back to 1 to play on. Escape still leaves fullscreen and closes an open menu first, File > Exit still quits, and `capture_mouse(host, 0)` or the mod being turned off gives Escape back. API 23 also adds `overlay_picture(host, &x, &y, &w, &h, &game_width)`, where the game's picture is on the overlay's canvas and how many game pixels it is across (320, or 426 widened), so an overlay can put something over a point of the game's own picture; `overlay_size` is the whole window, menu bar included. And `draw_text_alpha`, `draw_text` blended in at an alpha (0-255), for text that should not hide what is under it. And `hide_hud(host, mask)`, for a mod that draws a battle of its own over the duel: while the mod is applied the parts of the port's HUD in `mask` are not drawn, `MEMORIES_HUD_FUSION_HELPER` (1) the fusion helper and `MEMORIES_HUD_RANK` (2) the duel rank meter, and `MEMORIES_HUD_FREE_DUEL_PROGRESS` (4) View > Free Duel progress's count over the Free Duel screen. `hide_hud(host, 0)` shows them again, and they come back when the mod is turned off. The player's settings stay as they are. With several mods, a part any of them hides is hidden. And pictures on the overlay: `load_image(host, "path.png", &w, &h)` reads a PNG under the mod's directory into `w` x `h` 0xAARRGGBB pixels (NULL when it cannot; `free_image` frees them), and `draw_image(host, pixels, w, h, x, y, dw, dh, alpha)` stretches such pixels, or any the mod made itself, smoothly over `dw` x `dh` at (`x`, `y`), blended by their own alpha times `alpha`. And `clip(host, x, y, w, h)`, which keeps the overlay's drawing inside a rectangle of the canvas until it is called again with no size or the callback returns (a list scrolling inside its panel). And for speed: `alloc_image(host, w, h)` gives a clear picture of the mod's own to draw into (freed with `free_image`); the host keeps what it made of a picture from `alloc_image` or `load_image` and does not compare its pixels again each time it is drawn, so after writing into one again the mod calls `image_changed(host, pixels)` (a picture made any other way is compared pixel by pixel on every draw). `prefetch_image(host, "path.png")` reads a PNG on another thread so the `load_image` that asks for it soon returns at once. `picture_only_frame(host)`, called from the frame callback, has this frame's full-screen drawing shown only in the GPU's raised-resolution picture and not also rastered by the CPU into VRAM, for a scene nothing reads back from the frame buffer; it lapses when the frame is shown. The frame dumps take the mods' overlays too with `MEMORIES_DUMP_OVERLAY=1`. API 24 adds the mouse as a pointer, for a mod that points with it where API 23's `mouse` steers: `pointer(host, &x, &y, &buttons)` returns 1 with the pointer's place in the game's picture coordinates (320x240; in widescreen x runs from -53 to 372, the 4:3 picture centred in the wider frame, as `rank_art.c` maps them) and the buttons held (bit 0 left, 1 right, 2 middle), whatever else they do in the game (right is Circle and middle Triangle as before; left is still the menu bar's). It returns 0 when the window has no focus, the pointer is a touch's, outside the picture or on the menu bar, or a menu, a notice or a port window has it, or the mod has `capture_mouse(host, 1)`; either pointer may be NULL. And `wheel(host)` returns (and clears) the notches turned since the last call, positive away from the player, with `take_wheel(host, 1)` making the wheel the mod's: until `take_wheel(host, 0)`, the mod being turned off or another mod taking it, notches are kept for it and are no longer D-pad Up or Down presses. Without it each notch is such a press, which a mod cannot tell from the keyboard, and nothing is kept. The control channel's `pointer` and `wheel` commands stand in for the mouse in tests ([Agent control](agent-control.md)). The X11 backend answers no pointer and no notches for now. API 25 adds no entry or event: it marks a frame style's `atk_label`/`dfd_label` picture or `digits` strip on a style that keeps retail's frame ([card frames](#frame-styles-and-the-rules-that-pick-them)). API 26 adds none either: it marks a card's `variant_permille` and `variant_label` ([Variants](more-cards.md#variants-alternate-versions-of-a-card)). API 28 adds typed text, for a mod with a text field of its own (a password, a name): `text_capture(host, 1)` makes the keyboard the mod's until `text_capture(host, 0)`, the mod being turned off or another mod taking it, and `text_key(host)` returns the next key kept, in the order it was typed: 32 to 126 a printable ASCII character (what the player's keyboard layout and input method make of the keys, so the number pad's and the number row's digits are both '0' to '9'; Ctrl+V, Command+V or Shift+Insert gives the clipboard's printable ASCII as if it were typed), `MEMORIES_KEY_BACKSPACE` (8), `MEMORIES_KEY_ENTER` (13) or `MEMORIES_KEY_ESCAPE` (27), 0 when none is waiting. While a mod has it no key does anything in the game (Enter is not Start, Escape asks nothing), keys held when it begins end as they were pressed, and nothing is kept while a menu, a notice or a port window has the keyboard. The pad is not touched. The control channel's `key N` command stands in for the keyboard in tests ([Agent control](agent-control.md)). API 30 adds `draw_text_px(host, x, middle, text, rgb, px, alpha)` and `text_width_px(host, text, px)`, overlay text at any size: `draw_text` and `text_width` take a whole-number `scale` (the menu font at 13 pixels times it, so 13, 26, 39...), these take the size itself in canvas pixels (4 to 512; anything else is held to that), drawn as `draw_text_alpha` draws (`x`, the vertical `middle` of the line, an 0xRRGGBB color, an `alpha` of 0 to 255) and, like it, only in the overlay callback and inside `clip`. The glyphs are rendered at that size, not magnified, and spaced by their own advances, so a text can be fitted to a box exactly (`text_width_px` to measure it). A mod that wants it on a game without it checks `host->api >= 30` and keeps `draw_text`. API 30 also covers text and pictures a mod makes itself for the game's own picture (not the overlay), so they are layered with the game, fade with it and sit under its pop-ups: the port exports `Menu_TextBitmap(text, px, &pixels, &width, &height, &middle_row)`, which renders a string with the menu font at `px` pixels (4 to 512) into white-on-transparent straight-alpha 0xAARRGGBB pixels (`Menu_TextBitmapFree` frees them; `middle_row` is the row of the line's vertical middle, what `draw_text_px`'s `middle` is), and `TexturePack_BankImageFromRgba(id, rgba, width, height)`, which makes a bank sprite image from memory instead of a PNG file, to be named as the `file` of `TexturePack_AddBankSpriteCrop` (the same id is the same picture, so an id has to change with its pixels). A mod looks them up with `host->symbol` (NULL on a game without them). The recipe: write the picture's texels at the console's size (16 bits, 0 transparent) into a free texture bank (`SoftGpu_Bank`, soft_gpu.h lists which are taken), register the same picture at its full size as that rectangle's high-resolution version (`TexturePack_AddBankSpriteCrop`, depth 2), and each frame sort a textured polygon that samples it into a game ordering table (`GsSortPoly`; lower depths are nearer). Above 1x the renderers sample the high-resolution picture a texel to a pixel, so make it exactly the polygon's size in device pixels (its size in game pixels times the internal scale) and put any fraction of a game pixel into the picture's own padding: a picture of another size has texels repeated or skipped, and the polygon itself can only be at whole game pixels. API 35 adds no entry or event: it marks the audio table's `loop_end` ([Audio](#audio-songs-voices-and-sounds-from-files)).
A mod that uses an entry newer than API 1 should refuse to start when
`host->api` is older.

API 3 adds managed gameplay events, named configuration profiles and registered
save-state buffers. The [API 3 guide](mod-api-3.md) describes damage, reward,
fusion, effect, AI, input and scene hooks, their ordering/cancellation rules,
and stable card identities. The [manager](mods-window.md) exposes descriptions,
settings, compatibility and staged batch changes.

### Replacing or wrapping a game function (API 4)

Every function of the game can be taken over by a mod, not only the ones
with an event. `host->hook` names the game function directly and gives the
replacement, which has the same signature:

```c
extern void DuelScene_UpdateResultRewards(void);   /* the duel's result screen */
static void *original;   /* static: the host keeps it up to date */

static void my_result_screen(void)
{
    /* ... before ... */
    ((void (*)(void))original)();   /* the game's own, or the mod hooked before this one */
    /* ... after: change or observe what it did ... */
}

int MemoriesModInit(const MemoriesModHost *from, MemoriesMod *mod)
{
    if (from->api < 4) return 0;
    host = from;
    mod->api = 4;
    return host->hook(host, (void *)DuelScene_UpdateResultRewards, (void *)my_result_screen, &original) != 0;
}
```

While the mod is applied every call, from anywhere in the game, goes to the
replacement; `original` leads to what it displaced, so calling it wraps the
function and not calling it replaces it. Several mods may hook one
function: the one applied last is called first, and each one's `original`
leads to the one before. Removing a mod in the Mods window takes its hooks
out at once, and a function nobody hooks is the game's again, byte for
byte. `hook` returns 0 for anything that is not a game function (the port's
own code, the C library, a function of another mod), except the
[duel seams](#the-duels-seams-taking-over-how-a-duel-is-shown-api-37), which are
port functions built to be hooked. `host->unhook` removes
one hook, and `host->symbol("name")` looks a name up at run time, for a mod
that can do without it.

A mod must not call a game function that **returns a structure by value**
(`CardLayout_HandGet`, `CardLayout_Get`, `CardLayout_Part`): the structure comes
back through a hidden pointer the mod's compiler and the game's handle
differently, and the stack and the locals after the call are wrong (a mod that
called `CardLayout_HandGet` drew a card as a spell). Its pointer version,
`void CardLayout_HandPlace(int card_id, int element, int *out)` (five ints:
visible, x, y, width, height), is the one to call.

**A card on the other side.** A mod may put a card of the player's deck on
the rival's side, or take one of the rival's over. It stays that card when the
game sets it up again: after a 3D battle, in a move, a fusion or a ritual, in
the rival's hand. A call of the mod's own to `Duel_SetupCardRecord(record,
number)` or `Duel_SetupFieldCardFromDeck(record, number)` has to say which deck
it means. On the rival's side (records 15 to 29) a plain number below 40 is
counted from the rival's deck, as the game's draw counts: their
`deck_draw_cursor` is their next card. A card's place in both decks
(`deck_index`: 0 to 39 the player's, 40 to 79 the rival's) is given with
`DUEL_HELD_DECK_NUMBER(record, number)`, and from a script as `number | 0x100`.
Without it a player's card there turns into one of the rival's. Versions up to
0.3.1-preview.4 do not know the mark: they would read past the decks.

How it works: every game unit is compiled with
`-fpatchable-function-entry=8,6`, which leaves six bytes of `nop` before
each function and two at its entry. A hook turns the six into an indirect
jump through a pointer the host keeps and the two into a short jump back to
it; see [`src/pc/mods/hooks.c`](../src/pc/mods/hooks.c). The game runs the
same with no mod hooking anything (the smoke screenshots are unchanged).

### Sharing with other mods, drawing, saves (API 4)

* **Sharing.** `host->provide(host, "name", pointer)` offers a function or
  data to other mods; another mod gets it with
  `host->find(host, "<providing mod's id>:name")`, NULL when no loaded mod
  offers it. A mod that lists the provider under `requires` is initialized
  after it, so `find` works in its `MemoriesModInit`.
* **Drawing over the picture.** Set `mod->overlay` (and
  `mod->overlay_signature`, a number that changes whenever what you draw
  does; without it the overlay is drawn every frame). Inside it,
  `host->overlay_size` gives the window's size in pixels and the scale the
  port draws its own menus at, `host->draw_text` writes ASCII text (its `y`
  is the line's middle), `host->text_width` measures it and `host->fill`
  blends a rectangle in. It is drawn at the window's resolution over the
  game picture, under the port's save menu, and only while the mod is
  applied. While the on-screen touch controls show (a phone, or View >
  Touch controls), it is drawn under them too, so a full-screen panel
  never hides where to tap; then the port's HUD (frame rate, fusion
  helper, rank meter) and the menu bar are over it as well. With no touch
  controls nothing else changes, but where the GPU draws the overlays
  with desktop OpenGL (Linux, Windows): there they are under the port's HUD
  and menu bar always, and `host->hide_hud` takes the HUD's parts away.
  The pad's buttons stay see-through, and
  a mod has no way yet to ask where they are (see "Touch pad's free span"
  in [PC build](pc-build.md)).
  When the signature changes, the window draws the overlay again only
  where its drawing changed: it calls `overlay` once just to list what it
  draws, compares that with the last time, and calls it again to draw in
  the rectangles that differ, which is all it clears and sends to the
  screen. A cursor that moves over a full-screen panel then costs the
  window the cursor's corner of it, not the window. So an overlay draws
  from the mod's state, the same thing however many times it is called in
  a frame, and changes none of that state as it draws (time a movement by
  the clock, as `now_us` gives it, or by the game's frames, not by the
  calls); one that draws something else the second time is drawn whole
  again, which is only slower. A picture drawn with `draw_image` is known
  by its pixels, so new pixels in the same buffer are seen as a change.
* **Save slots.** The events `MEMORIES_EVENT_SLOT_SAVE` and
  `MEMORIES_EVENT_SLOT_LOAD` (after only) say that the running game was
  saved to, or loaded from, slot `a` (from 0); `b` is the slot's token and
  `c` the save's sequence number. A token is drawn afresh at every save, so
  a mod that keeps something per save names its file after it
  (`open_data`), and each slot has its own.
* **More of the C library**: `strcpy`, `strcat`, `strncat`, `atoi`, `labs`,
  `strtod`, `bsearch`, `tan`, `asin`, `acos`, `atan`, `exp`, `log`, `log10`,
  `tanf`, `expf`, `logf`, `<ctype.h>` (ASCII, in the header) and `rand`/
  `srand`, which give the same numbers on Linux and Windows and leave the
  game's own random numbers (and so its duels) alone.

### Packets of the mod's own (API 22)

Every polygon a mod sorts (`GsSortPoly` and the like) is written into the
game's frame packet buffer, 140 KB a frame (`GRAPHICS_PACKET_BUFFER_SIZE`),
after the game's own and every other mod's; running past its end breaks the
next frame. A mod that draws a lot can ask for room of its own instead:

* **`packet_area(host, bytes)`** (check `host->api >= 22`): `bytes` of this
  frame's share of the mods' packet area, 8 MiB past guest RAM that all mods
  share (6 while a mod with a bigger battle model is on; 1 MiB, and none on Android and macOS, in the games up to
  v0.3.1-preview.4). NULL when it is used up this frame, or where there is no
  room for one: then draw into the game's buffer as before. Either way the
  Mods window says so beside the mod, once until it is turned off. The packets
  link into the ordering tables like any other, so they sort with the cards
  and the field as before. Sort into the area by pointing the packet cursor
  at it, and put the cursor back after:

  ```c
  extern u32 D_800FE240;               /* the frame's packet cursor */
  void *area = host->api >= 22 ? host->packet_area(host, need) : NULL;
  u32 saved = D_800FE240;
  if (area) D_800FE240 = (u32)(uintptr_t)area;
  /* ... GsSortPoly(...) as usual, at most `need` bytes ... */
  if (area) D_800FE240 = saved;  /* the game's buffer goes on where it was */
  ```

  Ask again every frame: the area is free again once the frame's list has
  been drawn (`DrawOTag`), or the game has gone on to the next frame without
  drawing it (a movie, a screen with the ordering tables off).

  Room is not speed: a Galaxy A22 kept 60 frames a second in a duel with 2,600
  textured triangles more, small ones over much of the picture at the console's
  resolution, about 30 with 10,000 and 20 with 20,000.

### The duel's seams: taking over how a duel is shown (API 37)

A hook (above) replaces a whole game function, and most of what a duel shows
happens inside a few very large step functions (`duel_scene.c`), where there is
no function to hook. So the game calls small functions of its own, **seams**, at
the places where a mod may take over: how a field card is drawn, how an attack,
a magic or trap card, a fusion is shown, and two rules. Each one is in
[`src/pc/duel_view/duel_seams.c`](../src/pc/duel_view/duel_seams.c), does nothing
or gives the answer the game would have (its default is in the table below), and
the game plays exactly as before while no mod hooks it. A mod hooks them as it
hooks any function, finding each by name, so a game without them (before API 37)
gives NULL and the mod can do without or refuse to load:

```c
static void *orig_active;   /* static: the host keeps it up to date */
static int my_attack_active(void) { return my_animation_running(); }

void *seam = host->api >= 37 ? host->symbol(host, "AttackAnim_Active") : NULL;
if (seam) host->hook(host, seam, (void *)my_attack_active, &orig_active);
```

What a mod can do with them: show attacks, magic and trap cards, fusions and
cards destroyed in a way of its own (an animation, a different camera, a card
that burns, a damage number), draw the cards on the board and the flat cards
itself (any look, any resolution, a model standing on the card), and change
two rules (magic cards used from the hand on the field, traps that can only
be Set). The seams say *when* and *what the game must wait for*; the mod draws
with the game's own calls (`GsSortPoly`), and finds a card's art file and
layout with `Cards_ArtFile` and `CardLayout_Spec`.

**Who owns a seam.** Hooks chain (the one applied last is called first, its
`original` leads to the one before), but the seams of a group are one
protocol, not independent calls: `AttackAnim_Active` says "my animation is
running, wait", `AttackAnim_Impact` "the lunge has landed", `AttackAnim_Keep`
"leave the card on the field". Two mods hooking the same group would answer
for the same attack and the game would move on while one of them is still
showing it, or both would draw the same card. So while a mod is on, **it owns
every group it hooks**, and only one mod at a time should take a group over;
the host logs an overlap warning when two hook one function. A group works as a whole, so hook the seams the
group needs together, and when your mod is **not** taking part in this
attack, card or fusion, call `original` and return what it returns, so another
mod (or the game) answers. The rules, `DuelRules_MagicOnField` and
`DuelRules_TrapSetOnly`, are one yes or no each and can be shared: chain them
and answer 1 if either mod wants it. Hooks are made while the mod is applied
and go when it is removed.

The defaults, by group (an argument in brackets):

| Seam | Default | What it is for |
|---|---|---|
| **The step and drawing** | | |
| `DuelView_Tick()` | | Called at the start of every duel step, even while the step is held: the mod's timelines go on a frame. |
| `DuelView_Busy()` | 0 | While it returns nonzero the duel's rules wait (the step returns), until the mod's animation lets them go on. |
| `DuelView_DrawEntities(table)` | | After the field cards are drawn, with their ordering table: draw what the mod shows on its own. |
| `DuelView_FogShift()` | 0 | Added to the fog's near and far distance (the fade moves with a camera that is further away). |
| **Cards on the board** | | |
| `DuelView_FieldCard(record, matrix, quad, table, pri)` | 0 | A field card is being drawn; return nonzero when the mod drew it, and the game does not. |
| `DuelView_ShadowFade(record)` | 256 | The fraction (out of 256) of the card's ground shadow: a card that lands can bring it in. |
| `DuelView_FlatCard(object, ot, x, y, stock)` | 0 | The same for the flat (2D) cards, the hand and the panels; `stock` is the game's own drawing to call for a card the mod leaves alone. |
| `DuelCard_PositionTurn(object)` | 0 | Nonzero: the mod turns a card between attack and defense its own way. |
| `DuelView_BattleMove(object)` | | A card of a battle begins to move to its place. |
| **A battle** (`AttackAnim_*`) | | |
| `Begin(attacker, target)` | | A battle begins (the record numbers; target -1 for a direct attack). |
| `Active()` | 0 | Nonzero while the mod shows the battle: the game then does not stand the cards up, fade to black, flash, show its star shine or draw the slash of its effect. |
| `Impact()` | 1 | 0 holds the damage until the mod's strike has landed. |
| `Keep(index)`, `ReleaseKept()` | 0 | `Keep` nonzero leaves the board card on the field for the battle, moved by the mod; `ReleaseKept` gives the cards back as the game puts its own back. |
| `Survivor(index)` | 0 | Nonzero: the mod shows what happens to this card, so the game does not put it away itself. |
| `Returning()`, `TrayStays()`, `HideGhosts()` | 0 | Hold the step while a card goes back; keep the card's tray; hide what the mod keeps of the battle's cards. |
| `FadeStep(step)`, `ViewFrames(frames)`, `SkipReplay()` | step, frames, 0 | Change how fast the game's fades and its view move go, and skip its replay of the view. |
| `DamageBegin(who, amount)`, `Numbering()` | , 0 | The game works the damage out; `Numbering` nonzero keeps the step waiting while the mod's damage number shows. |
| `BurnBegin(who)`, `BurnDue(who)`, `Burning()` | , , 0 | A destroyed card burns away on its zone; `Burning` nonzero holds the step until it is gone. |
| `EffectPos(who, &x, &y)`, `Effect2Scale()` | 0, 4096 | Where the game's damage effect goes (nonzero with x, y set), and its size (4096 is its own). |
| `LifeCounts(side)`, `SetLifeHud(side, x, y, placed)` | 1, | `LifeCounts` 0 holds the life points' count until the mod's number reaches them; `SetLifeHud` tells where the life points are drawn. |
| `ForceDirectStep()`, `TestDamage(damage)` | 0, damage | Test aids. |
| **A magic or trap card, and a card destroyed by an effect** (`CardUse_*`) | | |
| `Custom()`, `Pending(object)` | 0, | The mod shows the use on the card's zone; `Pending` names the card whose question is waiting. |
| `Begin(index)`, `Active()`, `Held()`, `HideVanilla()` | , 0, 1, | A magic card is being used from the hand: `Held` 0 keeps the game's hold going while the mod's own presentation is not over; `HideVanilla` hides the game's big card. |
| `FieldArm(index)`, `OnField()`, `FieldBegin(index)`, `FieldHeld(ticks)`, `FieldGone()`, `FieldEnd()` | 0, 0, , 1, , | A magic card put on a zone face up and used there (see `DuelRules_MagicOnField`): the mod shows the card being activated while the game's effect plays, then the card goes. |
| `BumpToZone(object)` | 0 | A magic card that survives a bump is used on the zone the player chose. |
| `FieldLiftBegin(index, flags)` | | A field monster the computer picks for a fusion: its face stays over its zone for the animation. |
| `BeginTrap(index)`, `TrapHeld()`, `TrapRemoved(x, y, z)`, `TrapDone()`, `KeepsCamera()` | , 1, 0, , 0 | A sprung trap: the mod shows its card on the zone to the end of the effect. |
| `EffectBurn(index)`, `BoardBurn(index)`, `KeepObject(record)` | 0 | A card destroyed by an effect: nonzero means the mod burns it away on its zone instead of the game's effect, and `KeepObject` keeps the card's object until it is gone. |
| `GhostHide()`, `GhostShow()`, `HoleShow()`, `HoleHide()`, `HoleStays()`, `HoleDone()`, `HoleOver()` | , , , , 0, , 0 | Dark Hole. `GhostHide` and `HoleShow` are called before every step of the duel scene, `GhostShow` and `HoleHide` after it, so a mod can show what it keeps of destroyed cards and of the hole only while the game's own step runs or does not; `HoleStays` nonzero keeps the cards in place instead of sucking them into the hole, and `HoleDone` and `HoleOver` tell when the hole's picture is over. |
| `DuelView_EffectLog(id)`, `CardInfo_Announce(id, side, record)` | | An effect starts; a card's effect resolves (a card's information can be shown). |
| **A fusion** (`FusionAnim_*`) | | |
| `Fast()`, `Quiet()` | 0 | The mod shows the chain as one animation: the game's pairs go by quickly, and silently with `Quiet`. |
| `StageX()`, `StageY()` | 64, 82 | Where the result's card waits. |
| `StatsFrom(value)`, `StatsTo(value)` | | An equip's stat before and after. |
| `Effect()` | 0 | Nonzero replaces the game's fusion and equip effects with the mod's. |
| `DuelView_FusionPlanTrusted()` | 1 or 0 | Not a seam: 1 when no mod's code changes which cards fuse or equip, so a mod can show a chain before it happens. |
| **Rules** | | |
| `DuelRules_MagicOnField()`, `DuelRules_TrapSetOnly()` | 0 | Magic cards used from the hand go to a zone of the back row, face up, and are used there; traps can only be Set. `TrapSetOnly` binds the player's controls only: the computer's cards are played as its script chooses. |
| **The computer's turn** | | |
| `DuelPhases_AiFieldResult(result)`, `DuelPhases_AiHandResult(result)` | result | Plain game functions, hooked as any: they see every action the computer's script chose, whichever mod made it. 2 is one action (the selection record `gAi_Selection`, bytes 9, 10 and 11: the card, its target and the defense flag), 3 ends the turn, 0 waits a frame; the hand's result is nonzero when the card is chosen. The mod may change the record or the result before the game carries it out. |

The exact use is in `duel_scene.c`, where each seam is called with a comment.

**Android and macOS.** The seams of `duel_seams.c` are port code, which the
translated ARM64 builds compile without hooks: there `host->hook` returns 0 for
them, so a mod built on them must check what it returns. The two
`DuelPhases_Ai*` functions are the game's own and can be hooked everywhere.
### One click: build a mod with nothing installed

No Python and no compiler? The release's `sdk` folder has a script that
fetches what it needs once and builds every object your mod needs, the
Android one included.

**Windows.** 64-bit Windows 10 version 1803 (April 2018) or newer, or 11.
Unpack the release and open its `sdk` folder. Drag your mod's
folder (the one with `mod.json` and the `.c` files) onto `build-mod.bat`.
Or double-click `build-mod.bat`, drag the folder into the window when it
asks, and press Enter. When it ends, its last lines say which objects
(`<library>.o`, `<library>.x86_64-windows.o`, `<library>.x86_64-linux.o`,
`<library>.aarch64-translated.o`) were built, next to your mod's files and
ready to play or to send, and which were not, and why. The window waits for a
key when it was opened by a double-click. A release downloaded with a browser
carries its mark of coming from the internet, and Windows SmartScreen may ask
once when you start `build-mod.bat` ("More info", then "Run anyway"); the
zip's *Properties*, *Unblock* before unpacking avoids the question. Windows 11
for ARM runs the x64 downloads through its own emulation (not tested). If the
folder you unpacked into has accents or another alphabet in its path, or a very
long one, move it to something like `C:\yfm-sdk`: `tar` cannot unpack there.

**Linux.** `sdk/build-mod.sh my-mod`. It needs `python3` (3.8 or newer),
`curl` or `wget`, and `tar` with `xz`, on x86-64 with glibc 2.34 or newer and
the libstdc++ of GCC 11 or newer (Ubuntu 22.04, Debian 12, Fedora 35 or
newer): llvm-mingw's Linux build is made on Ubuntu 22.04 and its `clang`
asks for exactly that (read from the version names in the program, not run
on older systems). On Debian 11 or Ubuntu 20.04 the script says that `clang`
does not start; use a clang 23 of your own through `MEMORIES_SDK_TOOLCHAIN`.

**The first run downloads, once.** The files go into `sdk/toolchain/` beside
the script, and nothing is installed or changed anywhere else on the
computer (no registry, no PATH). Delete the folder to remove them; the next
run fetches them again. After the first run it works offline.

| What | Size | From | Windows | Linux |
|---|---|---|---|---|
| llvm-mingw 20260922 (clang, `ld.lld`, `llvm-objcopy`: the toolchain the game is built with) | 191 MB Windows (750 MB unpacked), 84 MB Linux (630 MB unpacked) | github.com/mstorsjo/llvm-mingw | yes | yes |
| Python 3.14.8, the embeddable package | 13 MB | python.org | yes | no (your `python3`) |

Each download is checked against a SHA-256 written in the script itself
(and in `sdk/toolchain-pins.json`, which says the same) before it is unpacked,
and unpacked with the programs Windows and Linux come with (`curl`, `tar` and
`certutil` on Windows; `curl`, `tar` and `sha256sum` on Linux). The scripts
are plain text. They run no PowerShell, decode nothing and download one file
for each tool; the antivirus program that dislikes an unsigned `clang.exe`
or `python.exe` after the download is the one to tell that you trust it
(both are the projects' own releases, and the hash proves it).

**If the hash is wrong** the script says `the SHA-256 of the download is
wrong`, prints both hashes and the address, deletes the file and unpacks
nothing. Run it again: a download cut short or changed on the way shows up
like this. If it repeats, do not use the file; download it from the address
in a browser and put it in `sdk/toolchain/downloads/` (the next run checks it
and uses it), or use your own tools (below), and tell us. Offline, the same
folder is where a file copied from another computer goes. Some company
proxies and firewalls inspect HTTPS and either change the file (the hash
catches that) or make `curl` stop at its certificate or revocation checks
before a byte arrives: the script only accepts `https` addresses and does
not switch those checks off, so the answer there is the browser download, or
asking whoever runs the network.

**Your own tools** (nothing is downloaded for what you name):

| Variable | Meaning |
|---|---|
| `MEMORIES_SDK_PYTHON` | the Python to run `build_mod.py` with (any 3.8 or newer) |
| `MEMORIES_SDK_TOOLCHAIN` | a folder with `clang`, `ld.lld` and `llvm-objcopy` in it, or in its `bin` (a llvm-mingw you unpacked yourself) |
| `MEMORIES_SDK_NOPAUSE` | `1`: do not wait for a key at the end (a script that starts the `.bat`, or a terminal that runs it through `cmd /c`, would wait too) |

A clang from your Linux distribution (`sudo apt install clang lld llvm`)
builds the `i386` and `x86_64` objects but not the Android one:
the SDK's guest pass is built against LLVM 23 and the clang that writes the
IR must be of the same LLVM major ([Android code
mods](#android-code-mods-aarch64-translated)). The script's own download is
llvm-mingw's clang 23, which does it.

Anything after the folder goes to `build_mod.py`
(`build-mod.bat my-mod --target i386`; `--out` keeps the objects elsewhere),
and `build-mod.bat --setup` only fetches the tools, then stops. Running
`build_mod.py` yourself, as below, is the same build.

*For the SDK's maintainers.* The pins are in `tools/pc/sdk/toolchain-pins.json`
and written again in the two scripts (a batch file cannot read JSON);
`test_sdk_launchers.py` keeps them the same and `test_build_mod_toolchain.py`
keeps them the toolchain the game is built with (`fetch_tools.py`,
`build_win32_deps.py`). The Windows Python is the embeddable package, which
starts in isolated mode (`python3xx._pth`): the script's folder is not on
`sys.path`, so `build_mod.py` puts its own folder there before it imports
its siblings, and the launcher leaves the `._pth` as it came. `package.py`
ships the three files in every desktop SDK (`test_package.py` requires
them), and the release workflow's `sdk-one-click` job runs each launcher on
the packed SDK on a clean runner with only the operating system on PATH
(`tools/pc/check_one_click.py` checks what came out); `build-mod.bat` also
goes to VirusTotal with the shipped programs
([pc-release.md](pc-release.md#virustotal)).

### Building one

```sh
python3 tools/pc/build_mod.py my-mod            # my-mod/<library>.o, .x86_64-windows.o, .x86_64-linux.o, .aarch64-translated.o
python3 tools/pc/build_mod.py my-mod --target i386   # one target only
python3 tools/pc/build_mod.py my-mod --target aarch64-translated   # the Android app's only
```

`build_mod.py` compiles every `.c` in the directory and merges them into one
object per target. Beside a released game the same script is
`sdk/tools/build_mod.py`, and it builds against `sdk/include` there. The
release's `sdk/` also carries `extract_images.py` and `upscale_pack.py` in
`sdk/tools`, the example mods in `sdk/examples/mods`, and this note with
`mod-api-3.md` and `more-cards.md` in `sdk/notes`. The tool that moves a
mod's attacks from MIPS to C (`model_gate.py`, `model_oracle.py` and what they
import, in `sdk/tools`, with their tables in `sdk/config` and the port's C in
`sdk/include/native_overlays`) is there too: [Moving a mod's attacks from MIPS
to C](#moving-a-mods-attacks-from-mips-to-c).

What it needs:

| Targets | Tools |
|---|---|
| `i386`, `x86_64-windows`, `x86_64-linux` | clang, with `ld.lld` beside it or on PATH, and `llvm-objcopy` (beside clang, beside the file a `clang` link points to, or on PATH) |
| `aarch64-translated` | the same, with a clang **of the same LLVM as the guest pass**, `memories-guest-ir`, which a release's SDK carries (built for llvm-mingw's clang 23: [Android code mods](#android-code-mods-aarch64-translated)); left out with what is missing when not named |
| `i386` only | the above, or on Linux gcc with 32-bit support |

The simplest way to have the i386 and x86_64 objects is the
toolchain the game itself is built with, [llvm-mingw 20260922](https://github.com/mstorsjo/llvm-mingw/releases/tag/20260922):
on Windows `llvm-mingw-20260922-ucrt-x86_64.zip` (its clang builds the Linux
object format too; it is clang 23, which the guest pass in the SDK is built
for, so it also builds the Android object: [Android code
mods](#android-code-mods-aarch64-translated)), on Linux x86-64
`llvm-mingw-20260922-ucrt-ubuntu-22.04-x86_64.tar.xz`. Unpack it and put its
`bin` folder on PATH, or set `MEMORIES_MOD_CC` to its `clang`. On Linux the
distribution's packages do as well: `clang`, `lld` and `llvm` (which has
`llvm-objcopy`), e.g. `sudo apt install clang lld llvm`. The 64-bit games
are built with clang 21 or later (clang 12 miscompiles their 4-byte
pointers, and the versions between are not verified), so prefer a clang
that new for the 64-bit objects.

With clang, lld and llvm-objcopy it builds all three ELF targets unless
`--target` names some. Without one of them it builds the `i386` object
alone (with gcc, or a clang that has lld), then says which of the three is
missing, that only the 32-bit object was built, and where to get
llvm-mingw; with none at all it builds nothing and says the same. A 64-bit
target named with `--target` without them builds nothing. `./build-pc.sh` builds
every directory under `mods/` this way, once, and copies the same file into
both games' `mods/` directories. The script keeps what it builds in
`tmp/pc/mod-build` (beside `sdk/`, or in the repository), under a key of the
compiler, the flags and the sources with every header they include, and
builds again only when one of those changed; the folder can be deleted at
any time.

A mod reaches the game directly. Its undefined names are bound when it is
loaded, against a table compiled into the game (`mod_exports.c`, generated
by `tools/pc/build_game32.py`; beside a game, its SDK's
`exports.<target>.txt`, one for each target, so every object the SDK's
`build_mod.py` builds is checked, not only the one for the game beside it).
The table holds every game function and
variable, every guest variable pinned to its retail address, and the
port's own globals. That is what made something like 3D Monsters possible
in C: it borrows the model loader, the software GPU's texture banks and the duel's
ordering table. `build_mod.py` checks the names against the game builds it
can see and says which are missing, rather than leaving it to the game.

### What a mod is built without, and why

A mod is built with **no system headers at all**. glibc and the Windows C
runtime disagree about `FILE`, `errno`, `stdin` and more, so a mod built
against either would only work on one system. Instead:

* the compiler supplies `stddef.h`, `stdint.h`, `stdarg.h`, `stdbool.h`,
  `limits.h` and `float.h`;
* the SDK's own `stdio.h`, `stdlib.h`, `string.h` and `math.h`
  ([`src/pc/mods/sdk`](../src/pc/mods/sdk)) declare exactly the C library
  the game lends a mod (`src/pc/mods/mod_libc.c`): memory and string
  functions, `snprintf`/`vsnprintf`, `malloc` and friends, `strtol`,
  `qsort`, the usual maths, and `fread`/`fwrite`/`fseek`/`ftell`/`fgets`/
  `fclose` for the files the host opens. There is no `fopen`, `getenv`,
  `printf`, `time` or `exit`: files come from `open_asset`/`open_data`,
  knobs from `setting`, the time from `now_us`, and output goes to `log`.

The compiler flags close the gaps between the two ABIs, and each one is
covered by a test (`tools/pc/test_object_loader.py`):

| Flag | Why |
|---|---|
| `-fno-pic -fno-common` | plain relocations only; the loader has no GOT and no COMMON symbols |
| `-fno-stack-protector` | the canary is read from Linux thread storage (`%gs`), which Windows does not have |
| `-march=i686 -mno-sse` | x87 floating point, like the game's own code |
| `-mstackrealign` | Windows only promises a 4-byte-aligned stack on the way in, and the Linux game (SSE2) needs 16 on the way out |
| `-fstack-clash-protection` | a frame over 4 KiB touches each page, as Windows' stack guard page requires |
| `-ffreestanding -nostdinc` | no system C library, as above |
| `-mretpoline-external-thunk` (clang), `-mindirect-branch=thunk-extern -mindirect-branch-register` (GCC) | every indirect call goes through the game's `__x86_indirect_thunk_*`, which the C library list lends, so a call through a function pointer read from a game table (a MIPS address) reaches the native function without DEP, as in the game's own code. See below the table |

That table is the `i386` target's. The 64-bit ones need clang (llvm-mingw's
on Windows builds all three) and keep the game's guest structures as they
are: their stored pointers stay 4 bytes (`G32`, `src/port_ptr.h`, with
`-fms-extensions`). So, for `x86_64-windows`, `x86_64-linux` and `aarch64`:

* `src/pc/mods/prelude64.h` is included first. It also declares the guest
  tables mods reach most (`D_800E9D90` to `D_800E9D9C`, the frame's ordering
  tables, and `D_800E9DB0`, its service callbacks) as the game does, with
  `G32`: a mod that declares one itself without it, which would read 8-byte
  entries out of a table of 4-byte ones, does not compile ("redeclaration
  of 'D_800E9D90' with a different type"). Include the game's header
  (`game/ordering_tables.h`, `game/main_services.h`) instead, and index
  `D_800E9D90` rather than declaring `D_800E9D98` as an array.
* A pointer cast to a 32-bit integer, an integer cast to a pointer, a
  mismatched pointer type and an int-pointer conversion are errors: on 64
  bits each loses half an address. A host address a mod hands the game must
  be below 4 GB (`map_fixed` memory is; the mod's own code and data are).
* The Psy-Q `long` is 32 bits: spell it `PSXLONG` where the game's headers
  do (`RotTransPers`' results, say), as `long` is 64 bits on arm64.
* `x86_64-windows` is the Windows x64 calling convention in an ELF64 object
  (`--target=x86_64-w64-windows-gnu-elf -mno-ms-bitfields`); `x86_64-linux`
  the System V one, in RIP-relative code (`-fpie`); `aarch64` is
  the Android game's (`aarch64-linux-android24`, `-mharden-sls=blr`,
  `-ffp-contract=off`), each unit through `tools/pc/ptr32_stores.py` as the
  game's are. Each object carries a `.memories.abi` section naming its
  target, which the loader checks.

The thunk flags came with the change that lets the game run without DEP
(Windows' Data Execution Prevention). Two consequences for mods:

- A mod built with an earlier SDK has no thunks: it still loads and runs,
  but a call it makes through a function pointer that holds a MIPS address
  (one read from a game table) reaches the native function only where DEP is
  on, through the game's fault handler. With DEP off, that call runs the
  MIPS bytes and crashes. Rebuild the mod with the current SDK to lift this.
  Calls to the mod API and to game functions by name are not affected.
- A mod built with the current SDK needs `__x86_indirect_thunk_*` from the
  game, so it loads only in a game from that change on; an earlier game
  refuses it in the Mods window.

The loader refuses anything it does not handle, with the reason in the Mods
window: position-independent code, relocations other than plain absolute
and relative ones, COMMON symbols, thread-local storage, constructors and
destructors (do that work in `MemoriesModInit`), and a name the game does
not provide. A crash inside a mod names the function it was in
(`my-mod:draw_frame+0x40`).

### Later releases

A code mod built against one release keeps working in the later ones,
without being rebuilt. Every name that release's `sdk/exports.txt` lists
(`sdk/exports.<target>.txt` for each target, since the 64-bit ones)
stays exported, with the type its SDK declared. Every structure those
names reach keeps its layout, and every enumerator (`SET_PGXP`,
`MENU_ITEM_OPPONENT_NAME`) keeps its value. New settings, menu items and
fields go at the end, and retired ones keep their place. Each pull request
is checked against the releases in `tools/pc/mod_compat.txt`, and those
releases' own mods are run in each new release before it goes out
([pc-release.md](pc-release.md)). A mod that uses something newer sets
`min_api`, and checks `host->api` as `modapi.h` describes.

When the decomp renames or folds a name a release lent (the sync with
upstream, #520, did so for about 1,400), the old name stays lent:
`config/pc/released_exports.txt` lists each one, made by retail address,
as an alias of the symbol now at that address or pinned there. The build
fails if an alias's symbol is gone, and `check_mod_abi.py` holds an alias
to its symbol's declaration. Names still lent by their own name that no
header declares any more are declared in `pc/mods/released_names.h`. New
mods use the current names.

## What a mod may and may not do

The host table has no network call in it, and no way to name a file outside
the mod's own directory and its data directory: relative paths only, and
`..`, absolute paths and drive letters are refused (`Paths_Contained`). Data
overrides only reach the disc image through the port's own reader and never
write to it.

A code mod, though, is native code in the game's process: nothing stops one
from reaching past the host table, since the whole game image is in reach
by design. The confinement above is what the mod system offers, not a
sandbox around the process, so installing a code mod is trusting its
author, as with any plugin. A data-only mod carries no code and is safe to
install on that ground alone. The Mods window shows every mod it found, and
the reason beside any that failed to load.

## The mods the release ships

| Mod | What it is |
|---|---|
| `mods/3d-monsters` | face-up monsters on the duel field stand on their cards, either as animated models (`notes/pc-build.md`) or, its `style` setting turned to "Card art", as an enlarged, glowing cutout of the card's own art instead |
| `mods/hand-camera` | L1/R1 turn and L3/R3 zoom the duel camera while the hand is up |
| `mods/ai-hard-mode` | optional stronger opponent decisions |
| `mods/yamyi-mods` | return-to-title confirmation and Library drop odds, with independent switches |
| `mods/drop-missing-cards` | off by default: gives the 82 cards no duelist drops a duelist to win them from, as the old static recomp's option did; a data-only `drops` table |
| `mods/reward-pool-selector` | off by default: a won duel's cards come from the opponent's pool the player picks, whatever the rank ([card drops](card-drops.md#mods)) |

Each is a [script](#script-mods-experimental), one `main.lua` that is the same on every system, but for
`drop-missing-cards`, which is data. All five were C before their version 2.0. They are the worked examples of a script that
reaches deep into the game: Hand Camera is 25 lines, 3D Monsters the big one (read `sdk/examples/mods/lua-companion` first).
A mod in C goes on working as before; `sdk/examples/mods/quiet-sounds` is the example of one that calls the game's functions,
takes the place of one and reads a variable, and `gameplay-rules` of one that goes by the game's events.

**Over an older install.** The ids and the settings are the same, so what a player chose goes on
(`mod.<id>...`, and the older `3d_monsters` and `hand_camera`), and so do the files a player edits
(`mod-data/yamyi-mods/card_name_color.ini`). An object (`3d-monsters.o`) left beside the new `mod.json` is not
read: the manifest names no `library`. A copy of a C mod in the player's own mods folder wins over the shipped
script, as any mod there does, and runs if it has the object of that game (without one the mod is off, with the
reason in Game > Mods): delete that copy to get the script.

- **Save states.** A state is of one set of mods. One made with any of the five C mods on is refused with the
  message for other mods, and the game goes on, whether the script is on or off; one made with all of them off loads while
  they are off. 3D Monsters and Hand Camera come turned on, so a state of a player who changed nothing is refused once; the
  other three matter only to who turned them on. In-game saves have nothing to do with it.
- **Replays.** One with a start state (from here) does not begin, for the same reason. One from boot says that the mod
  differs, and plays. Made with Hand Camera, Yamyi Mods or Reward Pool Selector it is as recorded. With 3D Monsters it may go out
  of step (which it tells, and plays on) from where a monster with its second star or in defense strikes, or one changes its
  position: the C mod had another model for a monster in defense, and loaded it then. With AI Hard Mode it goes out of step at
  the opponent's first decision, which takes a frame or more longer. With the C mod in the player's own folder all of them play.

3D Monsters' knobs
are its declared settings `style`, `scale`, `pixels`, `lift`, `pitch`, `depth`,
`battle`, `battle_pixels`, `battle_dim`, `attack`, `attack_speed`, `glow`, `glow_r`, `glow_g`, `glow_b`,
`glow_reach` and `glow_period`, in
the Mods window (`MEMORIES_MOD_3D_MONSTERS_SCALE=5000` for one run; they were
`MEMORIES_MODS_SCALE` and so on before it became one object for both systems).
`style` picks the presentation (0 the original 3D models, 1 Card art).
`pixels`, `lift`, `pitch` and `depth` are shared on purpose -- both styles
fit and place their own cutout or model by the same target height, lift,
field-pitch threshold and depth offset, so one setting means the same thing
either way. Everything else belongs to one
style alone: `scale`, `battle`, `battle_pixels`, `battle_dim`, `attack`, `attack_speed` and `effects` are 3D
models only (down to their own labels saying so in the manifest); `glow` and
the rest are Card art only, the same way. One more, `test`, is read but not
declared, so the window does not show it: `MEMORIES_MOD_3D_MONSTERS_TEST=<card>` stands a
different monster in every zone from that card on, for measuring the cache
and the arenas. `attack_test` (1-4, forcing the attack's destroyed, guarded,
counter or tie case), `attack_drift` (the percent of a monster's shift the
attack keeps), and, for the attack on the field, `fight_zoom` (the percent of
the camera's distance it comes in to), `fight_turn` (the percent of the way to
a side-on view it swings) and `fight_reach` (the percent of the arena's gap
the attacker strikes from) are read the same way. `attack` is a choice (off,
the attack cards, the field, both); the 1 it stored as a bool is the cards.
On the field alone ends the battle on the field, with no attack cards
(notes/pc-build.md, "On the field alone").

**A mod with a "style"-like choice setting** (more than one whole presentation,
picked by one setting, the way 3D Monsters' two styles are): a setting or a
whole piece of behaviour that belongs to one style alone must have no effect
in the other, not just be unlikely to matter there -- the settings window has
no way to hide a setting only some styles use, so this cannot be enforced by
the window; it has to be true of the code itself, checked at the one place
that reads the style, not left to whichever function happens to read the
setting. 3D Monsters got this wrong once during review: `battle` (the attack-
card presentation) kept running under Card art, since it has no card-art
equivalent and so seemed harmless to leave alone, but the two models it stood
still showed while everything else on the field had switched to cutouts.
Fixed by moving the style check ahead of it (now in the script's `frame`), so a style-
exclusive function is never even called under the other style, the same way
Card art's own drawing is never reached under 3D models. Where a setting is
genuinely the same thing under either style (3D Monsters' `pixels`, `lift`,
`pitch` and `depth`), share it rather than adding a second copy -- but where
it belongs to one style, its label says so (`"(3D models)"`, `"(Card art)"`)
even though the window shows it regardless, since that is the only signal a
player has that it does nothing under the other choice.

Building `style` surfaced a Mods window bug, since fixed for every mod's
`choice` settings, not just this one: `adjust()` (`mods_window.c`) clamped a
`choice` at its first and last option the way a plain `int` clamps at its
`min`/`max`, so pressing the same arrow again at either end did nothing --
confusing for a two-option choice especially, since one arrow would appear to
stop working entirely and the player had to know to press the other one. A
`choice` is a closed, named set the way a `key` setting's pad buttons are, not
a range with a meaningful limit, so it now wraps around instead, the same way
`key` already did.

## Testing a mod

* `MEMORIES_TRACE=mods` logs discovery, loads, overrides and whatever the mod
  logs itself.
* `MEMORIES_HEADLESS=1 MEMORIES_DUMP_FRAME=N MEMORIES_DUMP_PATH=out.ppm`
  renders one frame without a window.
* `tests/pc/mods_test.c` (ctest `pc_mods`) covers discovery, manifests, the
  settings keys, the names a mod binds to and what data overrides do to a
  sector;
* `tools/pc/test_object_loader.py` (ctest `pc_object_loader` for Linux,
  `smoke.py --windows` for Windows) loads and runs one object on both
  systems and feeds the loader broken and damaged ones;
* `tools/pc/check_mod_exports.py` (run by `smoke.py`) holds each game's
  table of names against its link;
  `tests/pc/json_test.c` (`pc_json`) covers the manifest reader;
* `tests/pc/audio_replace_test.c` (`pc_audio_replace`) covers WAV and Ogg
  decoding, resampling, the `audio` object, which mod wins an id and what
  the mixer plays for the sound driver's calls.

### Yamyi Mods

Apply **Yamyi Mods** in **Game > Mods**. Its settings separately enable
return-to-title confirmation and Library drop odds.
The panel can hide its rarity-score column, choose a sort order, list up to
20 duelists and change position. It only describes cards visible in the Library.
Rows are reduced to fit the window; enlarge a very small window to see the panel.
Scores and odds respect other mods' drop-table edits and added cards.
When sorting by score, each duelist's best scoring rank is shown; other sorts
use its highest drop weight. A weight of `w/2048` is the chance per win at that rank.

The first display of a card in the Library, or the start of a game with the colors on, creates `mod-data/yamyi-mods/card_name_color.ini`
in the player's directory. Its rarity tiers and duelist/rank multipliers give
the panel's score; restart after editing it. Lower scores mean rarer cards; an
explicit zero multiplier is respected. By default, card-name colors come from
`card_text_colors` declarations (above), in this or any other mod. Turn on
**Rarity card-name colors** to also read the INI's color slots, tiers and
card overrides; while enabled, its assigned rarity color temporarily
overrides the manifest color for the card name only. Description and guardian
star colors still come from `card_text_colors`. The package is disabled by
default and does not alter actual drops or duel rules.

These features originate in yamyi's PRs #68, #70 and #77. Their overlapping
Library panels are combined into one panel here; do not also install the old
`menu-back-confirm`, `card-name-color` or `drop-odds` packages.

## Native macOS ARM64 code mods

The macOS port loads an ARM64 `.dylib` compiled with guest-memory
translation; Linux and 32-bit Windows retain the shared i386 ELF `.o`. In a source checkout, build the macOS game first,
then run:

```sh
python3 tools/pc/build_mod.py /path/to/mod --target macos
```

This preserves the existing `.o` and produces `<library>.dylib` alongside it.
A manifest with `"library": "life-points"` selects `life-points.dylib` on
macOS and `life-points.o` on Linux/Windows. Copy the whole mod folder into
`~/Library/Application Support/YFM Re-Decomp/mods/` on macOS and apply it in
the Mods menu.

The compiler uses the same structured LLVM guest-memory translation as the
game. Mods should include the game's annotated headers (`G32`, `PSXLONG`)
for guest records; a plain LP64 recompile is insufficient. Imported function
ABIs are checked against the current build's `mod_signatures.json`; missing
imports are rejected. Constructors/destructors, TLS and machine assembly
are unsupported. Initialize through `MemoriesModInit` and release through
`shutdown` instead.

ARM64 hooks use typed wrappers around translated game routines, including
native game overrides. They preserve the original call signature and chain
in mod order without patching executable memory. Variadic functions,
`returns_twice` routines and ordinary host helpers are not hook targets.
Existing x86 objects do not run on ARM64; other source mods still need
compilation and individual validation. The optional `test_arm64_life_points.py` runner checks separate
player/opponent LP, campaign/free-duel scope, both sound timings, sound
disabled and fresh-process save-state replay against a supplied source mod.

## Android code mods (aarch64-translated)

The Android app's game is the translated one (since 2026-10, [pc-build.md,
"Android arm64"](pc-build.md#android-arm64)): guest memory has no fixed host
address, so a mod's code goes through the same guest pass as the game's
own, as on macOS, and comes out as an ELF object the game's own loader
reads (`<library>.aarch64-translated.o`; an Android app cannot load a
library from the mods folder). `build_mod.py` builds it by default with
the other two objects, or alone:

```sh
python3 tools/pc/build_mod.py my-mod --target aarch64-translated
```

Each `.c` goes to LLVM IR at `-O0` with the translated game's flags
(`--target=aarch64-linux-android24`, `MEMORIES_TRANSLATED`, `-fwrapv`,
`-ffp-contract=off`, freestanding, the SDK's C library), its names are
renamed as the game's are (the game's aliases, `rand`/`srand` to the mods'
own generator, the C library calls that take pointers to the runtime's
wrappers), the game functions it calls are checked against the game's
`mod_signatures.json`, and the guest pass translates it with the game's
pinned data (`mod_translation.json`) and a registration routine for the
mod's globals. The units are compiled at `-O2 -fPIC` and merged with
`MemoriesModRegisterGlobals` and `MemoriesModUnregisterGlobals`, which the
loader calls before `MemoriesModInit` and when it frees the mod. The C
library lends the pointer-free math directly; everything else comes from
the game's export table. That is every function the SDK's headers declare
(`tools/pc/test_mod_libc_lent.py` fails when one is not lent): the string,
number-parsing, `snprintf`, `qsort`/`bsearch` and `fread`/`fwrite`/`fseek`/
`ftell`/`fgets`/`fclose` calls go to the runtime's guest-pointer wrappers
(`src/pc/guest/translated_libc.c`, `HOST_LIBC` in `tools/pc/guest_build.py`),
which check every span a mod hands them, and `malloc` and friends to its
allocator. The same list serves the macOS ARM64 mods. The game's own
units are renamed to the same wrappers (`HOST_LIBC`), so a pointer into
native storage is used where it is (a string is not scanned, a file or an
array is not copied) and only a guest pointer is checked and resolved. On
Android and macOS (LP64) `strtol` and `strtoul` return 64-bit values and
`atoi` saturates at `INT_MIN`/`INT_MAX`; a `long` is 32 bits on Windows, so
a mod must not depend on a value past 2^31 from them. A function added to
the SDK needs its wrapper there in the same change.

What it needs, besides `ld.lld` and `llvm-objcopy`:

* **A clang of the same LLVM as the guest pass.** The clang writes the IR the
  pass reads and compiles the IR the pass writes back, and LLVM reads the IR
  of its own version or an older one, never a newer: the pass cannot read a
  newer clang's IR, and an older clang cannot be counted on to read the
  pass's. Only the same LLVM does both. A release's SDK carries a pass built
  against LLVM 23, the LLVM of its toolchain's clang (llvm-mingw 20260922):
  that clang, and no other, goes with it (the Android NDK r29's clang 21 does
  not, nor does a distribution's 18). A pass built from a source checkout is
  built against the game's own LLVM 21.1.8 and wants a clang 21: the NDK's
  (`build_mod.py` takes it when `ANDROID_NDK_ROOT` or `ANDROID_NDK_HOME` names
  one), not llvm-mingw's 23. `MEMORIES_MOD_CC` names the compiler outright.
  `memories-guest-ir --llvm-major` prints which LLVM a pass is built against.
  At your own risk, `MEMORIES_MOD_ALLOW_OTHER_CLANG=1` also takes an older
  clang (never a newer), with a warning, for a modder who knows their clang
  reads what the pass writes; the pass's own LLVM is still preferred. Apple's
  clang numbers its versions its own way, so `build_mod.py` cannot compare
  it: it tries it, and if the IR does not parse it says so and points to
  Homebrew's LLVM clang.
* **The guest pass**, `memories-guest-ir`. Every release's SDK carries it in
  its `tools` folder (`memories-guest-ir.exe` in the Windows SDK), where
  `build_mod.py` looks: a Windows modder needs the SDK and its llvm-mingw
  (the toolchain above) and nothing to build. The game itself is still
  translated with LLVM 21; the game and a mod meet through the game's
  tables (below), not through a compiler version. In a source checkout it
  is built with `python tools/pc/llvm_guest.py`, which prints the file's
  path (it fetches the official LLVM 21.1.8 release on Linux and macOS; on
  Windows `MEMORIES_GUEST_LLVM` names an LLVM 21.1.8 build and
  `MEMORIES_GUEST_CXX` its C++ compiler); `MEMORIES_GUEST_IR` names any
  pass. In a checkout, `--target aarch64-translated` builds it when LLVM 21
  is already there; no mod build downloads anything.
* **The game's tables**: `mod_translation.json` and `mod_signatures.json`
  with the export list, from the Android game build
  (`tmp/pc/android-arm64-v8a`, or `--game`) or the SDK, which carries them
  in every release.

Without one of them, a build that does not name the target leaves the
Android object out and says which is missing; one that names it stops
there. A mod made for the fixed-memory Android game (`.aarch64.o`) is
refused by the app with "was built for the fixed-memory Android game:
rebuild this mod", also when renamed: the object's `.memories.abi` tag
names its target.

A mod that stores the address of one of its own functions in a 4-byte
game slot (a callback table, a field of a game record) is not refused at
load: the game stops when the store runs, with "unregistered native pointer
cannot fit guest storage", as on macOS. Its functions are host code above
4 GB, and only the game's own have guest addresses. Replace or wrap a game
function through the hooks API instead ([Replacing or wrapping a game
function](#replacing-or-wrapping-a-game-function-api-4)), and keep the
mod's own callbacks in the mod's own (8-byte) pointers. The rules of [Native macOS ARM64 code
mods](#native-macos-arm64-code-mods) hold here too: the game's annotated
headers for guest records, no constructors, TLS or assembly. The loader
puts the object above 4 GB, where no host address passes for a guest one.

## Script mods (experimental)

A mod can bring a Lua script instead of (or beside) a compiled object: one
text file, the same on every platform, Android included. It is marked
experimental -- the API is the first version of it and may still change.

```json
{ "id": "lua-hello", "script": "main.lua" }
```

`script` is a file inside the mod, as `library` is; a mod with only a script
needs no `library` at all. The game opens it in a sandbox with no file system,
no clock and no bytecode: `io`, `os`, `package`, `debug`, `require`,
`dofile`, `loadfile`, `string.dump` and `math.random` are absent, `load` takes
text only, and a compiled chunk is refused by name. What it gets is the base
functions left after those, `string` (without `dump`), `table`, `math`
(without `random` and `randomseed`), `utf8` and `coroutine`. The script
reaches the host only through `yfm`:

| | |
|---|---|
| `yfm.version`, `yfm.api`, `yfm.id` | the Lua API's version (6, below), the game's C mod API, the mod's id |
| `yfm.log(fmt, ...)`, `yfm.log_enabled()` | a line in the log (`MEMORIES_LOG=mods`), as a C mod's `host->log`; the format is `string.format`'s |
| `yfm.setting(key[, default])`, `yfm.set_setting(key, n)` | the mod's settings: what the player chose, else the `"default"` the `mod.json` declares for it (what the Mods window shows), else the script's own `default`, else 0. A C mod's `host->setting` passes over the declared one |
| `yfm.save.read(name)`, `yfm.save.write(name, text)` | a file in the mod's own `mod-data/<id>/` folder, as `host->open_data` allows |
| `yfm.input.pad([port])`, `.take(buttons[, port])` | the buttons held, `host->pad`; and buttons kept from the game, below |
| `yfm.input.pointer()`, `.mouse()`, `.wheel()`, `.key()` | the mouse and the keyboard, below |
| `yfm.draw.size()`, `.text(x, middle, text[, color[, scale]])`, `.text_width(text[, scale])`, `.fill(x, y, w, h[, color[, alpha]])` | the overlay, as `host->overlay_size` and friends (only inside `overlay()`) |
| `yfm.on(event, fn[, priority])`, `yfm.after(event, fn[, priority])` | take part in the game's rules, below; each returns a function that takes the handler away |
| `yfm.state` | a table the script keeps in save states, below |
| `yfm.work(fn[, done])` | runs `fn` over the next frames, however long it takes, below |
| `yfm.left()` | the instructions left to the callback or handler running now, to the thousand; in a work, to its share of this frame |
| `yfm.worked()` | the instructions that the script's works have run so far, all together: what to go by for one that is to end in time (below) |
| `yfm.cards`, `yfm.duel()` | the cards, and the duel as it is now, below |
| `yfm.act` | what a script may do to the duel, below |
| `yfm.model` | 3D models, on the field or the screen, below |
| `yfm.duelists.count()`, `.get(id)`, `.find(name)`, `.drops(id, pool)`, `.deck(id)` | the duelists of this run, a mod's among them, below |
| `yfm.manifests(key)` | what the applied mods have under a top-level key of their `mod.json`: a list in load order of `{id = the mod's, value = ...}`, objects and lists as tables (lists from 1), `null` left out. Any key, the port's or one of the mods' own agreeing (an unknown one has a warning in the Mods window); the lists of `cards` and `fusions` come empty, as they are read a part at a time. See `on_for` in [The manifest](#the-manifest) |
| `yfm.note(text[, id])` | a line beside this mod in the Mods window, or beside the mod `id`: for a mistake in what it says under a key that this one reads |
| `yfm.limit(name)` | a number the game counts with this run, after every mod's `limits`, by the names `host->limit` takes: `yfm.limit("attack")` is 9999 without a mod. Another name is an error |
| `yfm.menu_open()` | which menu of the port's is up: `"bar"` (the menu bar's), `"window"` (the Mods, Controls or editor window), `"notice"`, `"save"` (the save slots) or `"decks"` (the deck slots); of several, the one the player is in; `false` for none. A second result is `false` where that is the menu bar with none of its menus down, which a phone shows over the picture, and `true` else: `local menu, down = yfm.menu_open()`. For what a script shows, not for the rules: a replay has other menus open |
| `yfm.hud.hide(...)` | parts of the port's HUD not shown from now on: `"fusion_helper"`, `"rank"`, `"free_duel_progress"`. `hide()` shows them all again, and so does the script's end |
| `yfm.share(name, value)`, `yfm.shared("mod-id:name")` | values between scripts, below |
| `yfm.files.read(name)` | the whole of a file in the mod's folder, as text; `nil` without one. Nothing can be written there: `yfm.save` is for that |
| `yfm.disc.read(path, offset, size)` | bytes of a file on the player's disc (`"DATA/MODEL.MRG"`), up to 1 MiB at a time and fewer at its end; `nil` past it or with no such file. `string.unpack` takes them apart |
| `yfm.game` | the game's own functions and variables, for a mod that asks for them, below |
| `yfm.random([low[, high]])` | the mods' random sequence, the one C mods get and a save state carries |

The functions `init()`, `frame()`, `overlay()`, `reset()` and `stop()` are called if the
script defines them, where a C mod's callbacks are: `init` when the mod is
applied, `frame` once a frame, `overlay` when the overlay is drawn (maybe more
than once a frame: count in `frame`, only draw there),
`reset` after a save state loads, with the game's clock held: what it loads takes no time of the game (the script's own values are not in the
state but for `yfm.state`, below: rebuild what depends on the game there), and
`stop` once, as the mod is turned off or the player quits the game, with all of `yfm` still there: the
place to write a file, or to put back what `yfm.game` changed. It is not called after an error ended the
script, nor when the game crashes. What the script took from `yfm` needs no `stop`: it goes back by itself. Each of these functions has a budget of
instructions (200,000; 20,000,000 for the script's top level), after which it
is stopped: an endless loop ends the script with an error, it does not hang
the game. The budget is one count for the whole call, shared by every
coroutine (making one costs 1,000), and catching the error with `pcall` does
not give another. What takes more is for `yfm.work`, below. A metatable with `__gc` is refused. What a
C function does is not counted (in a `yfm.work` it is, but for this one): `string.find` with a pattern that backtracks
over a long text can take long. An error ends the script: the reason is
beside the mod in the Mods window, and the rest of the mod and the game go
on. A script gets 8 MiB of memory at most
(`MEMORIES_LUA_MEMORY_MB` overrides it), kept inside the mods' memory budget.

`examples/mods/lua-hello` is the smallest one: a line of text, a frame count.

A script that needs something of a later version asks for it, `if yfm.version >= 3 then`:

| `yfm.version` | what came with it |
|---|---|
| 2 | `yfm.on`, `yfm.after`, `yfm.state`, `yfm.cards`, `yfm.duel`, `yfm.game`, `yfm.left` and the rest of this section |
| 3 | `stop()`; what `yfm.on` and `yfm.after` return; the event `"effect"`; `yfm.menu_open`, `yfm.limit`, `yfm.share`, `yfm.shared`, `yfm.hud.hide`, `yfm.input.take`, `yfm.cards.notes`, `yfm.cards.tag`, `yfm.duelists.drops`, `yfm.duelists.deck`, `yfm.draw.image`, `yfm.draw.menu_height`, `yfm.sound.new`, `yfm.game.copy`; `yfm.game.call` of `LoadImage`, `StoreImage`, `DrawSync` and `GsSortPoly`; `yfm.setting` gives the declared default |
| 4 | `yfm.work`, `yfm.model` |
| 5 | `yfm.model` with .glb files, `yfm.model.shown` |
| 6 | `yfm.manifests`, `yfm.note`, `yfm.worked`, `sight` in `yfm.duelists.get`; `Cards_CardEffects`, `Cards_CardEffectsEx`, `Cards_CardEffectsReplace` and `Cards_Type` for `yfm.game.call` |

### Changing the rules from a script

`yfm.on(event, fn)` calls `fn(e)` as the game is about to do something. `e` has what is known of it, and `fn` may change
the field marked * or **return** the outcome itself, which then stands; returning nothing leaves it to the game and to the
other mods. `yfm.after(event, fn)` calls it when it is done, to look only.

```lua
-- Battle damage is doubled for the opponent.
yfm.on("damage", function(e)
    if e.side == 1 and e.kind == "battle" then e.amount = e.amount * 2 end
end)
```

| event | `e` | what `fn` may return | `yfm.after` adds |
|---|---|---|---|
| `"damage"` | `side` (0 the player, 1 the opponent), `amount` *, `kind` (`"battle"` or `"effect"`), `life` before it | the life points left | `life`, what is left |
| `"fusion"` | `first`, `second`: the cards | the card they make, `false` for none | `made` |
| `"equip"` | `equip`, `monster` | `true` or `false`: whether it may be equipped | `fits` |
| `"reward"` | `card` *: the card won | `false` for no card | |
| `"starchip"` | `prize` * | `false` for none | `given` |
| `"monster"` | `card`, `side`, `zone` (1 to 5, `nil` elsewhere), `what`: `"summon"`, `"flip"`, `"draw"`, `"combat"`, `"destroyed"`, `"destroy_opponent"` | `false`: its own effects are skipped this time | |
| `"drop"` | `pool` *: 1 (S/A-POW), 2 (B/C/D) or 3 (S/A-TEC), once for each card a won duel gives | a card's number, to give that one | `card` |
| `"turn"` | `side`, whose turn begins; the first turn too | nothing | |
| `"menu"` | `item`: the name of the title's item that was chosen, `nil` for one without, `menu` (0 the first, 1 the second), `value`, the item's own | `false`: its action is not done; or a choice's number, for the title to leave with | |
| `"effect"` | `card`: the magic card whose effect begins, `side`, whose it is | `false`: it does nothing, and is used up | |
| `"scene"` | `choice` *: where the title is left for, `from` | nothing: the title is gone by then, so to stay in it answer `"menu"` | |
| `"option"` | `key`, `value`: a setting of this mod's that the player changed | only with `yfm.after` | |
| `"saved"`, `"loaded"` | `slot`, `token`: a number of that save's own, for files kept beside it | only with `yfm.after` | |

All but `"drop"` and `"turn"` are the C mods' events too ([API 3 guide](mod-api-3.md)) and take turns with them: the highest `priority` (0 if none is
given) first, and the first that returns an outcome has the last word. `"fusion"` is also asked when nothing is fused, as
the CPU looks for one: answer in `yfm.on`, count in `yfm.after`. `e` is the same table at the next call: copy out of it
what is to be kept. A handler has a callback's budget; one that fails ends the script, and what it was asked about goes on
as if it had not been.

`"effect"` comes once for each card's effect, as it begins; `yfm.after` too, and not for one that was left out. The effects
that a monster's `magic`, `destroy` and `change_field` and those of `yfm.act` play are cards' effects as well: `card` is the disc's card that does it.

`yfm.on` and `yfm.after` return a function that takes that handler away, from inside it too:

```lua
local off
off = yfm.on("damage", function(e) -- the first damage of all is none
    e.amount = 0
    off()
end)
```

`examples/mods/lua-rules` is `gameplay-rules`, the C example beside it, as a script. `mods/reward-pool-selector` is the
smallest one that ships: the Reward Pool Selector, in four lines.

### Buttons of the title, the mouse and the keyboard

A button that the mod's `menu` adds ([The title's menus](#the-titles-menus)) with the action `"event"` does what the script says:

```lua
yfm.on("menu", function(e)
    if e.item == "my-mod:gallery" then open = true return false end
end)
```

| | |
|---|---|
| `yfm.input.pointer()` | `x`, `y` in the game's picture (320 by 240; in widescreen `x` goes from -53 to 372) and the buttons held as bits (1 left, 2 right, 4 middle); `nil` when the mouse is not on it |
| `yfm.input.mouse()` | how far it moved since the last call, right and down, in the window's pixels, and the buttons |
| `yfm.input.capture(mode)` | 1 holds the mouse in the window and takes Escape, 2 takes Escape alone, 0 gives them back; an Escape is 256 in the buttons of `mouse()`, once |
| `yfm.input.wheel(true)`, `yfm.input.wheel()` | takes the wheel (`false` gives it back); the notches since the last call, up positive |
| `yfm.input.take(buttons[, port])` | these buttons of the pad (the bits of `yfm.input.pad()`; pad 0 without `port`) do not reach the game from the next frame on, while `yfm.input.pad()` still has them; `take(0)` gives them back. A button that is still held then is a press to the game: wait until it is let go. Not in `overlay()` |
| `yfm.input.typing(true)`, `yfm.input.key()` | takes the keyboard (`false` gives it back); the next key typed: a character, `"backspace"`, `"enter"`, `"escape"`, or `nil` |

One mod at a time has the mouse, the wheel or the keyboard; the buttons that several scripts take are all taken. What a
script took goes back to the player when it ends, with an error too, or its mod is turned off. The save slot menu gets every
button all the same, or the player could not leave it. The buttons taken go with a save state and with a replay, so the game
gets the same ones when it is played again, whatever the script went by. They are taken last: a button that a C mod
presses for the player is kept from the game too.

### Pictures and sounds of the mod's own

```lua
local badge, w, h = yfm.draw.load("badge.png")
local cheer = yfm.sound.load("cheer.ogg")

function overlay()
    if badge and yfm.duel() then yfm.draw.picture(badge, 20, 20, w * 2, h * 2) end
end

yfm.after("fusion", function(e)
    if cheer and e.made > 0 then yfm.sound.play(cheer) end
end)
```

| call | what it does |
|---|---|
| `yfm.draw.load(file)` | a PNG of the mod's folder: the picture, its width and its height |
| `yfm.draw.image(w, h, pixels)` | a picture made by the script, as `load` gives one: `pixels` is a text of `w * h * 4` bytes, R, G, B and A of each pixel, row by row from the top (`string.char`, `string.pack`) |
| `yfm.draw.image(w, h, pixels, picture)` | new pixels for one the script has, of the same size; in `frame()` or an event, not in `overlay()` |
| `yfm.draw.picture(picture, x, y[, w, h[, alpha]])` | draws it, in `overlay()` only: at its own size, or stretched to `w` x `h`; `alpha` 0 to 255 |
| `yfm.draw.clip(x, y, w, h)` | what is drawn next stays inside; `clip()` ends it |
| `yfm.draw.text_px(x, middle, text, px[, color[, alpha]])`, `.text_width_px(text, px)` | text at any size, in the window's pixels (4 to 512), `alpha` 0 to 255; and how wide it is |
| `yfm.draw.menu_height()` | how much of the window's top the port's menu bar covers, in the window's pixels, on a phone too; 0 while there is none, and outside `overlay()`. What is drawn from there down is not under it |
| `yfm.draw.area()` | where the game's picture is in the window: `x`, `y`, `w`, `h`, and how many of the game's pixels it is across (320, or 426 widened), to put something over a point of it |
| `yfm.sound.load(file)` | a WAV or Ogg Vorbis file of the mod's folder: the sound |
| `yfm.sound.new(rate, channels, samples)` | a sound made by the script, as `load` gives one: `rate` samples a second (1,000 to 192,000), 1 or 2 `channels`, `samples` a text of signed 16-bit numbers, the low byte first (`string.pack("<i2", n)`), left and right by turns with 2 |
| `yfm.sound.play(sound[, volume[, pan]])` | plays it once, `volume` 0 to 255 and `pan` -128 (left) to 128 (right): whether it does. One still playing starts again |
| `yfm.draw.free(picture)`, `yfm.sound.free(sound)` | lets go of one that is not needed any more |

A `load`, `image` or `new` that finds no file or no room gives `nil` and why; wrong arguments are an error. Load at the top of the script, not in `overlay()` or `frame()`: the file is read there and then.
All scripts together have 256 pictures and 256 sounds, of 128 MiB in all, four bytes a pixel and 176 KB a second of sound, and
a script's go with it when it ends or its mod is turned off.

What a script makes itself has to fit its 8 MiB while it is text: a picture of 640 x 640 or half a minute of sound at 22,050
does, put together from rows with `table.concat` (which holds the rows and the whole at once), and 960 x 960 in one piece. The
finished picture or sound is outside the 8 MiB. Its bytes count as instructions, one for 16: a callback can give
new pixels to 512 x 512 three times, so make big ones at the top of the script.

### 3D models

A script draws the battle's 3D models, the disc's and those of any mod's `models`, on the duel's field or flat on the screen:

```lua
yfm.state = {}

function frame()
    if not yfm.model.field() then return end
    local dragon = yfm.state.dragon
    if dragon == nil or dragon and not yfm.model.has(dragon) then -- not loaded yet, or not back after a save state
        dragon = yfm.model.load(1) or false -- card 1's; false: there is none to be had, and it is not asked for each frame
        yfm.state.dragon = dragon
    end
    if dragon then
        yfm.model.draw(dragon, { stand = true, x = 0, z = 0, scale = 1200 })
    end
end

yfm.after("damage", function(e)
    local dragon = yfm.state.dragon
    if dragon and yfm.model.has(dragon) and e.side == 1 then yfm.model.play(dragon, "attack", 100, true) end
end)
```

`examples/mods/lua-companion` is this with settings. Models are loaded and played in `frame()` and in events, once the game
is up (not at the top level nor in `init()`), and drawn and measured in `frame()` only; `overlay()` has nothing of `yfm.model`. A script has 12 models and 24
pictures at once, all the mods together 24 and 48.

| | |
|---|---|
| `yfm.model.load(card[, star])` | the model of a card, by its number; of a mod's [`models`](#battle-models-monsters-the-disc-does-not-have), by its name; or of a file of the script's own mod, `"models/dragon.mrg"`, below: a number, or `nil` and why. A name is looked for among the mod's own `models`, then its files, then the other mods' `models` (the later mod's of two); `"mod-id:dragon"` is that mod's. `star` is 1 (without it) or 2: which of its two Guardian Stars the card was put down with. Each star has an attack of its own; standing in defense changes nothing. Of a card on the field, `flags & 0x200 ~= 0` is star 2 (`flags` is the `"u16"` at 0x16 of its record in `gDuel_aCardRecords`; in a battle read `gDuel_awSavedRecordFlags`, the attacker's and the defender's). `"attack"` and `"defense"` are other words for 1 and 2. It takes some milliseconds, and counts as 12,000 instructions: one a frame is best |
| `yfm.model.free(model)` | lets go of a model, or of a picture (below) |
| `yfm.model.has(model)` | whether the script has a model, or a picture, of that number: after a load one may not have come back |
| `yfm.model.field()` | whether the duel's field is what the game shows, seen across or from above: when a model on it makes sense |
| `yfm.model.draw(model[, where])` | draws it in this frame: the pixels it covers, `left`, `top`, `right`, `bottom`, and the depth of its nearest part; `nil` when nothing of it was seen, the frame had no room for it, or the game draws nothing now |
| `yfm.model.bounds(model[, where])` | the same numbers, and nothing drawn |
| `yfm.model.play(model, row[, percent[, once]])` | plays a row of its animation from the start at `percent` of its own speed (100 without it, 0 holds it): `false` when it has no such row. `once` goes back to rest after it, else it repeats |
| `yfm.model.seek(model, row, frame)`, `.speed(model, percent)`, `.frames(model, row)` | to a frame of a row at once (the start of it: a fraction is cut), `false` when there is none; another speed; how many frames a row has, 0 for none |
| `yfm.model.at(model)` | `row`, `position` and `length` in frames, with fractions, whether it `stopped` at an end, and which row is its attack |
| `yfm.model.project(view, x, y, z)` | where a point is on the screen, `x` and `y`, and its depth, in the unit that `depth` below is given in. `nil` while the game has no camera for that view |
| `yfm.model.body(model[, yaw])`, `.parts(model[, where])` | the middle of its parts, `x`, `y`, `z`, and its feet, from its origin at size 4096; and a list of `{x, y, z}`, where each part is |
| `yfm.model.settle(model)` | before drawing or measuring it a second time in a frame, below |
| `yfm.model.sounds(model)`, `.record(model, first, sectors)` | the sounds of its rows, a list of `{row, note, when, voice}` (`when` as `position` above); and bytes of the record it came from ([The record](#the-record)), whose bank and samples they are; a call counts as 128 instructions a sector, but as 35,000 for a model of a mod's, whose file is read whole each time |

Rows are 1 to 9, some of them empty in some models: 1 or `"rest"`, `"attack"` for its star's own (3 or 4), 5 to 8 the
reactions to a blow. A row moves on once a frame, and only in frames that draw the model, however many times they do.

`where` is a table, and every field may be left out:

| field | |
|---|---|
| `view` | `"field"`: the camera of the duel's field. `"screen"`: looking straight at the picture, 0, 0 its middle, 4 units a pixel at `z` 0 |
| `x`, `y`, `z` | the place, `y` growing down: on the field the middle of the mat is 0, 0, 0 and the player's edge is towards lower `z` |
| `stand` | `true`: the place is under its body, at its feet. Without it the place is the model's origin, which is not in its body: a duel model is built around the point between the two duelists |
| `yaw` | how far it is turned, 4096 a whole turn |
| `scale`, `height` | 4096 is the size of the 3D battle; `height` is the share of it upright, also of 4096 |
| `tint`, `blend`, `fade` | `0xRRGGBB`, `0x808080` as it is; `"half"`, `"add"`, `"subtract"` or `"quarter"` over what is behind; 0 whole to 255 gone |
| `leave_out` | `true`: in a frame crowded with polygons it is left out, as 3D Monsters does with its own; without it the port finds room elsewhere |
| `depth`, `nearer`, `table` | the entry of the drawing order it all goes to (lower is nearer), else its own; so many entries nearer than its own; `"scene"`, or `"face"` for among the interface: the hand, the names and the bars cover all of `"scene"`, so a model in front of them says `table = "face"` |

Numbers are cut towards 0. A name that is no field is an error, so a misspelt one is found.
Every depth is in the same unit, an entry of the drawing order: what `project` or `draw` gives can be handed on as it is.

Depths, `position`, `length` and `when` may have a fraction, and `"%d"` is an error for 1.25: write `"%.2f"`, or `math.floor(when)` for the whole frame.

`stand` measures the body once, the first time it is asked for: do that while the model rests. `body` and `parts` tell where the
parts were *last drawn or measured*. Drawing takes the parts a step along, so a second `draw` or `bounds` of the same model in one
frame is a little off the first; `yfm.model.settle(model)` between them puts the parts back. It is also for after a `play` or a `seek` of a model
that was already drawn or measured in the frame.

What a script draws leaves the game's own 3D as it was. `yfm.model.keep_view(true)`
is for 3D Monsters, whose monsters always left it otherwise: what the game draws later in the frame
finds the geometry set for the script's view. It counts from the next frame on once something was drawn in this one; other scripts have no use for it.

**Many models.** The rest of `yfm.model` can be used in a [work](#long-work), and loading is what one is for: `load` counts there as it does elsewhere, so
two or three models come in a frame, and the frames in between go on.

```lua
yfm.state = { monsters = {} } -- [card] = its model
local asked

function frame()
    local monsters = yfm.state.monsters
    if not asked and yfm.model.field() then
        asked = true
        yfm.work(function()
            for _, card in ipairs({ 1, 35, 58 }) do
                if not monsters[card] or not yfm.model.has(monsters[card]) then monsters[card] = yfm.model.load(card) end
            end
        end)
    end
    -- and draw those that are there
end

function reset() asked = false end -- the work is over; what it had loaded is back
```

Put each number into `yfm.state` at once, as here, not in `done`: a save state made in the middle has the models that are loaded by then, but not
the work, and a number that only the work knew is lost while its model keeps its place.

**A model from a file.** The file is one [record](#the-record), of at most 276 sectors, and needs no entry in mod.json: a name of the mod's own `models` that is the
same comes first. It is looked over before the game sees it, and `load` says what is wrong with one that is broken. All of `yfm.model` works on it
but `effect`, which is `false`: an attack's code in a file cannot be looked over. Its name has up to 63 letters. A file that changes while the game runs has to be loaded again; one in a save state is read again after the load, and if it is
gone or broken by then its model is not there (`has`). A replay does not know the file: played with another one it may part from what was
recorded. The log (`MEMORIES_LOG=mods`) has the hash of each that is loaded.

A name whose model cannot be had (broken, changed since the start, or [bigger than a record](#bigger-models), which only a battle draws) is `nil` and why; the battle and a card's
number take its base then.

A [`.glb` model](#models-of-any-size-glb) of a mod's `models` is loaded by its name as any other, and everything here is for it too: the places, the
bounds and the parts it tells are its body's.

**A scene of your own.** A `.glb` file in the mod's folder, as Blender exports one (File > Export > glTF 2.0, format *glTF Binary*), takes the place
of the duel's field:

```lua
local umi
function frame()
    if yfm.model.field() then
        umi = umi or assert(yfm.model.load("umi.glb"))
        yfm.model.draw(umi)
    end
end
```

`examples/mods/lua-scene` is this with an island and its sky. The GPU draws it with a depth for every pixel, so the game's 3D stands *in* it: a monster, a
card or a shadow behind a column is hidden by it. Measured on a Samsung Galaxy A22 at Internal 4x with ten monsters on the field, scenes
of 16,000, 65,000 and 108,000 triangles took 13.3 to 13.4 ms a frame against 13.1 without one: 60 frames a second in all. With 2x anti-aliasing that phone makes
22.6 with a scene and 21.4 without.

- **Size and place.** A metre is 100 units of the field. The middle of the mat is Blender's origin, the ground the cards stand on is height 0, and what is in
  front in Blender (towards -Y) is on the player's side. The cards stand within 1.5 metres to each side and 2 up and down the field.
- **What is taken.** Meshes with the place, turn and size of their objects; vertex colours; of a material its base colour (a colour, a PNG image, or both), its
  alpha (opaque, cut out, or blended), whether both sides are seen ("Backface Culling" off), "unlit", and how the image is repeated, moved and smoothed.
- **What is left out**, and named by `load` and in the log: animations, armatures (the mesh stands as it was modelled; a [monster](#models-of-any-size-glb) has both), shape keys, lines and points, and
  all other textures (normal, metal, roughness, light), and triangle strips and fans, which Blender does not write.
- **What is refused**, with the reason: images that are not PNG (a JPEG has to be saved as a PNG in Blender, Image > Save As), files outside the .glb,
  compression (Draco: leave *Compression* off).
- **How much.** As much as a machine can hold: the reader's own limits, against a broken file, are 4,000,000 triangles, 8,000,000 vertices and 256 MB (an
  object counts as often as it is shown); 64 images of 2048 x 2048 at most, 256 MB of them, 4 bytes a pixel (a larger one, up to 4096, is halved). A script
  has 8 files at once, all the mods 16. What a phone can draw is the numbers above, and less with more on the screen.
- **Loading** reads the images there and then: some tens of milliseconds, more on a phone. Do it once, not each frame.

| | |
|---|---|
| `yfm.model.load("umi.glb")` | its number, and what of it is left out, if anything; or `nil` and why. A file that the script has already is not read again: it is the same number |
| `yfm.model.draw(scene[, where])` | puts it into this frame: `true`, or `false` when the game does not show such a field now. Eight a frame, of all the mods |
| `yfm.model.shown()` | whether the picture shows such files as it is now; else `false` and why. For what a script shows, not for the rules: it is another in the next player's game, or in a replay. `false` as well when the phone or the card has no memory for it at this resolution: the depth buffer is as large as the whole picture |
| `yfm.model.free(scene)` | lets go of the file, for the whole script: there is one of each, however often it was loaded. `load` reads it again (and so takes a file that has changed) |
| `yfm.model.has(scene)` | whether the script has it. The other functions of `yfm.model` are not for a .glb file |

`where`, all of which may be left out:

| field | |
|---|---|
| `x`, `y`, `z`, `yaw`, `scale`, `height`, `tint`, `fade`, `view` | as a model's above; `scale` 4096 is the file's own size, up to 16 times that |
| `over` | `true`: the game's field stays, and the scene stands over it: for a statue, or trees around the board. Keep it above the board's top |
| `sky` | what is behind it: `0xRRGGBB`, or `{above, horizon}`. Black without it |
| `edge` | how much of the scene fades into the horizon at its rim, 0 to 100 percent of the way there. Without it 25 for one that is wide and flat, a landscape, and 0 for any other: a scene with a sky of its own in the file says `edge = 0` if its rim is dark |
| `light` | `false`: the colours as they are in the file, for light that is painted on. Else there is light from above |
| `behind` | `true`: a backdrop. It is drawn first, everything of the game's and every other scene over it, and it hides nothing |
| `table`, `depth` | the entry of the drawing order it goes to, as a model's: what is farther in that order is drawn before it. Without it the scene is before all of the 3D scene, or in `view = "screen"` in front of it. Not together with `sky` or `behind` |

It follows the game: it comes up and darkens with the field. What blends in it (water, glass) hides nothing: a monster behind it is drawn over it. What `fade`
makes thin does hide what is behind. The lines of the zones are the game's field's: when the player picks a zone from above, only the cursor tells
where it is, so draw some on your ground.

**Where it is not shown.** Scenes are in the OpenGL picture only, at Internal 2x and up, with Video > 3D models on the GPU on (off on macOS at first). Else the
player sees the game's own field, with nothing for the script to do; one that wants something else there asks `shown()` and draws a model of a
[record](#the-record). The game itself never knows: what it computes, a save state and a replay are the same whether it is shown or not.

**Save states.** A file's number is always the same, so it may be in a `local`, as above, or in `yfm.state`. Loading a state takes no file away from the script.
One that the script had when the state was made and does not have now, let go since or in a new run, is read again. A file that the state did not have stays until the script needs its place: once the script has 8, or
the memory for the mods' files is full (1 GB, 384 MB in a 32-bit game), the one drawn longest ago makes room, but never one that was drawn or loaded since that load. So a script that keeps a number of its own
beside `yfm.state` asks `has`, or calls `load` again, which costs nothing for a file that is there.

**From C.** `ModelService_LoadScene(owner, bytes, size, why, sizeof(why))`, `ModelService_ScenePose(&pose)`, `ModelService_DrawScene(owner, scene, &pose)`,
`ModelService_SceneShown(why, sizeof(why))` and `ModelService_Free`, in `pc/models/model_service.h`, with the owner that `ModelService_Owner("mod-id")` gives.
`MEMORIES_MOD_API` has no number for them: a game from before them does not load a mod that calls them, and its status names the function that is missing.

**Pictures among them.** A flat picture is drawn with the models, behind and before them by its depth:

| | |
|---|---|
| `yfm.model.picture(w, h, texels, colors)` | one of `w` x `h` (up to 256 x 224): `texels` a text with a byte for each, row by row; `colors` 256 of two bytes, the low one first, as the PlayStation has them (five bits each of red, green and blue from the lowest; 0 is clear; the highest bit for a color that blends) |
| `yfm.model.card_picture(card)` | a card's art: the picture, its width and its height |
| `yfm.model.quad(picture, where)` | draws it over a rectangle of the screen: `left`, `top`, `right`, `bottom` (past the screen's edges, too) and `depth` (as `project` and `draw` tell it) have to be there, `tint`, `blend`, `fade` and `table` as above. Of two at one depth the later is behind |

**An attack's effects.** The beams and flashes of the model's own attack:

| | |
|---|---|
| `yfm.model.effect(model, target)`, `yfm.model.effect(model, x, z)` | from now on they play around it as it is drawn, aimed at another model of the script's or at a place of the field: whether they do (one model of all the mods has them at a time, some have none). Start them, then `play` the `"attack"` row |
| `yfm.model.effect_state(model)` | `{started, hit, done, frames}`: `hit` once the blow has landed; `nil` when it has none on |
| `yfm.model.effect_end()` | ends them; some attacks change the light of the field meanwhile, which is put back. An attack may never come to `done` out of the battle it was made for: end it after so many frames |

**Save states.** A script with a `yfm.state` has its models in the save state: after a load they are back before `reset()` runs, under the
numbers they had, in the row and the place they were in, and what it loaded since is gone. So keep the numbers in `yfm.state`, as above. A script
without one goes on with the models it has now. Effects are over after a load, and pictures belong to the run, as those of `yfm.draw` do (keep their numbers in a `local`, not in `yfm.state`): the script has them still
after a load, and makes them again in a new one. Calling anything with the number of a model that is not there is an error.

### Reading the cards and the duel

```lua
local function strongest(side) -- the monster with the most ATK that the player can see
    local best
    local monsters = yfm.duel().sides[side].monsters
    for place = 1, 5 do
        local card = monsters[place]
        if card and not card.face_down and (not best or card.attack > best.attack) then best = card end
    end
    return best
end

function overlay()
    local card = yfm.duel() and strongest(1)
    if card then yfm.draw.text(20, 90, yfm.cards.get(card.id).name .. " " .. card.attack, 0xFFFF00, 2) end
end
```

- `yfm.duelists.get(id)` is a duelist: `id`, `name`, `base` (the disc's one it is made from, itself for one of those), `sight`
  (whether its AI reads the player's face-down cards, by its `"ai"` or its base's), and `wins`
  and `losses` against them in the save being played. `nil` when there is none.
- `yfm.duelists.drops(id, pool)` is what a win against them can give, from pool 1 (S/A-POW), 2 (B/C/D) or 3 (S/A-TEC), and
  `yfm.duelists.deck(id)` what their deck is dealt from: a table with the weight of each card in it, by its number, of 2,048 in all, with
  every mod's `drops` and `decks`. `yfm.duelists.drops(1, 2)[9]` of 40 is a chance of 40 in 2,048, `nil` is none. What comes after the draw is not in it: a card's
  variants, the event `"drop"`. Nor is a deck that a mod or a tower's floor fixes card by card: that one is dealt as it is
  written, and not from the pool.
- `yfm.duel()` is `nil` when no duel is on, else `turn` (the side whose turn it is), `opponent` (the duelist's number, `nil` against
  a second player), `field` (the field's number, 0 for none)
  and `sides`: `sides[0]` the player and `sides[1]` the opponent, as in the events. A side has `life`, `deck` (the cards
  left to draw), and `hand`, `monsters` and `spells`, whose places are 1 to 5 (an event's `zone`); an empty place is `nil`.
- A card there has `id`, `face_down` and `used` (this turn). In the hand and among the monsters it has `attack` and `defense`
  as the duel counts them at that moment, with equips, the field and effects, and a monster has `defending`.
- `yfm.cards.get(id)` is a card as this run has it, a mod's among them: `id`, `name`, `kind` (`"monster"`, `"magic"`, `"trap"`,
  `"ritual"` or `"equip"`), and for a monster `attack`, `defense`, `level`, `type`, `attribute` (the numbers `mod.json` uses) and
  `stars`, one or two Guardian Stars. `nil` when there is no such card. `yfm.cards.count()` is the last number there is,
  and `yfm.cards.find(name)` the number that a name means in `mod.json`, or `nil`.
- `yfm.cards.notes(id)` is the text of a card's `notes` ([Notes on a card](more-cards.md#notes-on-a-card)), `nil` without any, and `yfm.cards.tag(id, key)` what a tag
  in them says: `"300"` for `<burn: 300>` and the key `"burn"`, `""` for a `<burn>` alone, `nil` without the tag. So a card pack can say what
  its cards do and a script do it.

These are copies: a change to them changes nothing in the game. They hold everything, the opponent's hand and the face-down
cards too, as for a C mod: a script that shows them to the player looks at `face_down` first. The cards are built after the
scripts are read, so at a script's top level and in `init()` these end it with an error: read them in `frame()` or an event.

### Acting on the duel

```lua
-- Each time the opponent's turn begins, their first monster loses 200 ATK and they lose 100 LP.
yfm.on("turn", function(e)
    if e.side ~= 1 then return end
    if yfm.duel().sides[1].monsters[1] then yfm.act.boost(1, 1, -200, 0) end
    yfm.act.damage(1, 100)
end)
```

| | |
|---|---|
| `yfm.act.heal(side, amount)` | life points up, to what the duel began with, as the recovery cards do |
| `yfm.act.damage(side, amount)` | life points down, as the damage cards do; `"damage"` handlers hear of it, its `kind` `"effect"` |
| `yfm.act.boost(side, zone, attack[, defense])` | the monster in that zone (1 to 5) goes up, or down below 0, for as long as it stays, as an equip does; without `defense` both by the same |
| `yfm.act.destroy(side, zone)` | that monster is destroyed; its `destroyed` effects count |
| `yfm.act.magic(side, card)` | what a magic card of the disc does, as that side would play it: those a monster's `magic` effect may name ([Monster effects](more-cards.md#monster-effects)) |
| `yfm.act.field(side, field)` | changes the field: 1 to 6 the game's, or a mod's own |

`side` is 0 for the player and 1 for the opponent. Nothing changes inside the call: what is asked for waits until the
field has settled, after the monsters' own effects, then is done and shown by the game one at a time, while the duel waits. So
`yfm.duel()` still gives the old values just after. The call returns `true` when it is taken and `false` when it is not: no
duel, no monster there, or 16 waiting already. A monster that is gone by then is passed over. What waits is in a save
state. A wrong argument ends the script, as everywhere.

### Sharing values between scripts

```lua
-- in the script of "my-rules"
yfm.share("burn", { amount = 300, cards = { 9, 17 } })

-- in another mod's, in frame() or an event
local burn = yfm.shared("my-rules:burn")
if burn then yfm.log("burns %d", burn.amount) end
```

`yfm.share(name, value)` lends a value under a name (letters, digits, `_` and `-`, up to 63): a number, a text, `true`, `false`, or a table of those, up to 64 KiB
and 16 deep; no functions. `yfm.shared` gives a copy, or `nil` when there is none: a later change to the table is
not seen until it is shared again. `yfm.share(name, nil)` takes it back, and all that a script shared goes when it ends or
its mod is turned off. A script has 64 names. Ask each time and not at the top of the script, where the other mod's may not have
run yet. Shared values are in no save state: share again in `reset()` what depends on the game.

### Reaching into the game

What the events and tables above do not cover, a script can take from the game itself, by the names of the decompilation, as
a native mod does and with no compiler. It has to ask for it in its `mod.json`, and the player is told:

```json
"script": "main.lua",
"script_game": true
```

```lua
-- Every monster has 500 ATK more, for both sides.
yfm.game.hook("Duel_CalcCardStats", function(original, card)
    local stats = original(card) -- DEF in the high half, ATK in the low one
    return (stats & 0xFFFF0000) | math.min((stats & 0xFFFF) + 500, 9999)
end)
```

| call | what it does |
|---|---|
| `hook(name, fn)` | `fn(original, ...)` runs in the function's place, with its arguments and a function that calls the original; what it returns is the result. Hooks chain with other mods' |
| `call(name, ...)` | calls the function: the result, or `nil` when it has none |
| `read(at, type[, offset])`, `write(at, type, offset, value)` | a number at a variable's name, or at a pointer that a call or a read gave, `offset` bytes further. `type`: `"s8"`, `"u8"`, `"s16"`, `"u16"`, `"s32"`, `"u32"`, `"pointer"`, `"function"` (as the game's structures keep them), `"written"` (a pointer that a function wrote through a parameter) |
| `buffer(bytes)` | memory of the script's own, zeros, for a function that writes through a pointer: its address. 64 KiB for all scripts, given back when the script ends; no save state has it |
| `copy(address, text[, offset])` | the text's bytes into one of the script's own buffers: an address in it, `offset` bytes further. All of them or, where they do not fit, none and an error |
| `address(name)` | where it is: the same number that `read`, a call or a hook gives as a pointer to that place, so the two can be compared and subtracted |

The functions are those of `src/pc/mods/script_functions.inc`, about 1,300, with what each takes, and a few of the port's that
read cards, monster effects and tables, work out angles as the game does (`rsin`, `rcos`, `ratan2`, 4096 a whole turn), say which card's model a card stands as
(`Cards_ModelId`, once the cards are there: cards with the same number look the same) or whether the editor changed cards (`Cards_Refreshes`,
another number each time), or draw
(`LoadImage`, `StoreImage`, `DrawSync`, `GsSortPoly`: to call, not to replace); the names, structures and
offsets are in `src/game`. The same script runs on every system. This is **experimental**, and it is less than a promise:

- A wrong pointer or value can stop the game, as in a native mod. An error in the script itself ends the script with its
  reason, and the function it had replaced goes on as the game's.
- A function keeps its old name when the decompilation renames it, but what it does, its arguments and the structures are the
  game's and may change. The events have no such risk: use one where there is one.
- A function that the game calls from its VBlank stays the original there, and so does one called from inside its own hook.
- `call` gives `GsSortPoly` and the three `Graphics_Submit...Packet` a place of their own for what they make (the mods' packet
  area, 8 MiB a frame for all mods, 6 with a bigger battle model), so a script does not fill the 140,000 bytes the game has for its frame. With no room left
  it gives `nil` and why. The functions that draw whole things, `Model_DrawSlot`, `Duel_RenderFieldCard3D` and the
  `DisplayObject_Render...`, do write there, and nobody looks at the end: a few more cards are fine, a hundred stop the game.
- Those four, `LoadImage`, `StoreImage` and `DrawSync` are an error in `overlay()`, which may run twice for a frame, or not at
  all while a replay plays. `LoadImage` and `StoreImage` are held to the size of the `buffer` they are given.
- A script may replace 128 functions in all, together with the other scripts, and a hook has a callback's budget.

The scripts that ship are the examples (`mods/` beside the game). `hand-camera` is the shortest. `ai-hard-mode` was 1,500 lines of
C and decides the same (`tests/pc/ai_hard_lua_test.c`): it puts hooks on the CPU's own script, reads the duel's structures, and
thinks in a `yfm.work`. `yamyi-mods`, 2,300 lines of C, is 800: it draws a box with the game's own font and primitives, puts
pictures and palettes in its video memory, keeps a file that the player edits, and shows a table over the Library, the same
pixels as the C mod's. The biggest is 3D Monsters, 1,200 lines that were 3,000 of C, with `yfm.model`, the battle held by a hook, and sounds unpacked from the disc a part each frame.
It is long: read `lua-companion` first.

### Long work

What takes more than a callback's 200,000 instructions goes over several frames by itself:

```lua
local beats -- [card] = how many of the others its ATK is above

local function count_beaten() -- a plain loop: 722 times 722 comparisons
    local attack, found = {}, {}
    for id = 1, yfm.cards.count() do
        local card = yfm.cards.get(id)
        attack[id] = card and card.attack or -1
    end
    for id = 1, #attack do
        local n = 0
        for other = 1, #attack do
            if attack[id] > attack[other] then n = n + 1 end
        end
        found[id] = n
    end
    return found
end

function reset() -- after a save state, and as the script starts
    beats = nil
    yfm.work(count_beaten, function(found) beats = found end)
end
reset()
```

`yfm.work(fn, done)` returns at once. From the end of that frame on, `fn` runs a part in each, stopped between any two instructions and
going on there in the next; at its end `done` is called with what it returned (`done` may be left out). An error in either ends
the script. What `yfm.work` returns is a function that ends the work, from inside it too. A work also ends when its script does or its mod is
turned off. `done` is not called in any of these. 16 can be under way in a script.

- **How long it takes.** The works of all scripts have 25,000 instructions a frame together, in equal parts, also for one that waits; 1,500,000 a
  second for one alone at 60 frames a second. A frame is one that the game draws: none pass in a movie. The parts are counted, never timed: the same work takes the same number of frames on every machine and
  every time, which is what a replay needs. A `coroutine.yield()` in `fn` leaves the rest of the frame out.
  How much a frame gives depends on the other scripts: measure a part of it against `yfm.left()` as the frame's part begins, and an end by what
  `yfm.worked()` has grown by, not by frames.
- **`fn` is cut anywhere, `done` never is.** The game goes on between two parts: the duel may be over in the next line. So read
  what depends on the moment at the start, or before; keep what is half done in locals; and change things in `done`,
  `yfm.state` too, which is an ordinary callback with 200,000 instructions of its own. `fn` can use the rest of `yfm`, and what
  it changes there stands at once. It draws nothing: `yfm.draw` is for `overlay()`, and packets and what `yfm.model` draws or measures (`draw`, `bounds`, `body`, `parts`, `project`, `quad`) for `frame()`. Nor can it, or `done`, draw or wait for a frame of the
  game's own (`Main_AdvanceFrame`, `Fade_Wait`..., `Main_Run`...: `src/pc/mods/script_frames.inc`): one is being drawn just then, as
  in `frame()`, so that is an error. Others wait only while something is still being read, and then stop the game there. `yfm.work` in `overlay()` is an error.
- **Save states.** A work is in none. When one is loaded every work ends, with no `done`, and then `reset()` is called: begin there
  again what is still wanted, as above. A replay recorded from here begins the same way on both sides, so the answer comes in the
  same frame of it, in another run of the game too. For that `reset()` must also forget an answer that the state does not have:
  the game may be another one, where it came earlier or not at all. To go on without the wait, put the answer in
  `yfm.state` (in `done`) and begin the work only where it is not there.
- **Jumps inside a replay.** A jump back loads a checkpoint, which the recording did not do. No checkpoint is made while a work is
  under way, and what `reset()` begins after such a load is run to its end before the first frame: an answer that was there is
  there again. That is right for one that is the same whenever it is worked out, from the cards or a file. One that is asked for in `frame()` ("if there
  is none, ask") and not in `reset()` comes late after a jump. One that depends on
  the duel as it was when it was asked for belongs in `yfm.state`. Works that never leave a moment without one hold the
  checkpoints back for a while only, and after a jump to one of those they just begin again. Where an answer still differs, that play is out of step from the jump to
  its end; the recording is whole.
- **What counts.** In a work an instruction is a step of Lua, as in a callback, and what takes long by itself counts for more, so that a frame
  stays short: a new table 15, a new function 10, `string.format` 25, a number made into text 6 (40 with decimals), `string.find` one for each two
  places it looks at, `table.insert` at the front one for each it moves, `table.move` and `table.concat` two for each element, a long text one for 64 bytes, and one for 16 of the bytes that `yfm` reads,
  shares or makes pictures and sounds of. `table.sort` and `string.gsub` with a function run in Lua: 5,000 numbers are sorted in 36 frames.
  On a slow phone (a Galaxy A22) a work makes a frame 2 to 4 ms longer. A table that grows past some 16,000 elements is the exception: now and then
  one frame of up to 40 ms.
- **What cannot be stopped.** `table.sort`, `string.gsub`, `pcall`, iterators, metamethods and the coroutines that `fn` makes itself are all cut
  like the rest. Not so a function that `tostring` (`__tostring`), `load` or one of the game's calls reaches: there the work goes on past its part,
  for up to 200,000 instructions more at a time, and the frames after it make up for that. A longer stay ends the script, with that reason.
- **An answer wanted now** cannot wait for a work: `yfm.on` and `hook` are asked and answered in one call. Where the game itself asks
  again later, begin the work at the first question, say "not yet" until `done` has come, then answer (the CPU's script does:
  `AiScript_Run` may return 0). Otherwise have it ready: begin when what it depends on changes, and answer from the last one.

Counted instructions are the same everywhere as long as what the script does is. Tables that forget (`__mode`), `pairs` over tables or
functions as keys, and the text of a table's address are not: keep them out of a work. Nor is the place where memory runs out: do not catch that and go
on. The order of `pairs` goes by what was put in and taken out before, so build a table that a work walks in the work, or in `reset()`, and do not take text keys out of it and put them back. A `<close>`
variable of a work that is ended, or lost to a load, is not closed.

### What a script remembers in a save state

A script that counts or remembers something about the duel has to forget it again when the player loads an earlier save
state, and when a replay jumps back. What it puts in `yfm.state` does that by itself:

```lua
yfm.state = { hits = 0 } -- declared at the top of the script, with what it starts as

yfm.after("damage", function(e)
    if e.side == 1 then yfm.state.hits = yfm.state.hits + 1 end
end)
```

It is a plain table: numbers, texts, `true` and `false`, and tables of those, up to 64 KiB in all and 16 deep. A function,
or a table that holds itself, cannot be kept: the script ends with the reason, and the state is saved without the table.
After a load `yfm.state` is a new table, there before `reset()` is called, so read it from `yfm` each time rather than keep
it in a variable; a state without one (its script had ended) gives the table as it was declared. It is no save file: it
goes with save states and replays only, and `yfm.save` is for what lasts from one start to the next. A mod whose C library
registers a state of its own has no `yfm.state`.

A replay needs the script to do the same each time. `pairs` goes through text and number keys in the same order in every
run, but that order may be another after a load, and tables or functions used as keys have none to rely on: where the order
changes what happens in the duel, use a list and `ipairs`.

### From C to a script

A mod already written in C need not be written again: `mod_to_lua.py` turns it into a script mod, which every system runs, Android
included.

```sh
python3 sdk/tools/mod_to_lua.py my-mod            # my-mod-lua/ beside it: main.lua, mod.json, the mod's other files
python3 sdk/tools/mod_to_lua.py my-mod --out there --force --report left.txt
```

(`tools/pc/mod_to_lua.py` in the repository.) It needs what `build_mod.py` needs, Python and a clang, and finds the one that
`build-mod.bat` or `build-mod.sh` fetched. The mod's own folder is only read, and no file that is there, the report included, is written over
without `--force`. A mod that has a `"script"` beside its C is refused: a mod has one script, so convert a copy without it and join the two by hand. The new mod keeps the mod's id, and so the
player's settings and its files: have one of the two in the `mods` folder, or give the script another id.

The tool does what is mechanical and says what it did and what is left:

```
yamyi-mods: 1059 of 1068 lines of statements were translated; 8 places left for you to do
That does not say that the script does what the C does. Compare the two in the game, as below, before you give the script to anybody.

To do (each a todo( in main.lua, where the script ends if it gets there):
  card_name_color.c:545: Cards_NameText is no function that a script can call; yfm.cards.get(id).name
  card_name_color.c:1051: Tables_PoolFor is no function that a script can call; yfm.duelists.drops(id, pool) and .deck(id) give ...

To know:
  menu_back_confirm.c:537: the setting tint_title is 1 in C until the player changes it, and 5 in mod.json, which the Mods window
  shows: the new mod.json says 1, as the C did
```

**A script has to be compared with its C, also where "nothing is known to be left".** The tool holds itself to a lot, and three readers still
found C, each time, that it translated into something else without a word. So let the game tell: build the C mod, record a replay with it (Game >
Record replay from boot...) in which you use all that the mod does, and run

```sh
python3 sdk/tools/mod_compare.py my-mod my-mod-lua --replay my.yfmreplay
```

It opens three games with a folder of their own, your settings and saves untouched: with the C mod, with the script, and with neither. All get the
replay's buttons, frame by frame. What has to be the same in the first two:

- the picture of every frame, and what the mod draws over it (looked at once in 60 frames);
- each line that the mod logs;
- the mod's own files, by their names in `mod-data/<id>/` (the two mods may have different ids), every 240 frames and when the games have ended;
- all of the game's memory but for the buffers it draws from, every 240 frames.

A script has other tables after a load, and something may still point at the old ones. So a state is saved and loaded at once every 240 frames, and when the replay is over
both go back to states of up to six moments earlier in it, and on from each for three seconds with the buttons of then. The first frame that
differs is named, with the screen it was in, the two pictures and the frame at which a state was last loaded; of a file, its name and first differing byte. The third game says in how many
frames the mod showed at all: where it did nothing, nothing was compared. Without `--replay` the games go through a duel and some screens with buttons at random, and now and then back
to a state of some seconds ago: that is quick, and reaches less. `--setting key=value` sets one of the mod's options in both, and
`--headless` does without the windows, and without what is drawn in them. A replay that begins at a save state is refused, as that state is the C mod's own.
A file that the C mod keeps open is looked at when the games are over, since a script writes a file as it closes it.
Work that you spread over frames in the script (below) is ready some frames later than C's, so there the two pictures part at that place: log what was decided, and
hold those lines against each other by hand.

Each place to do is in `main.lua` as the C it was, in a comment, and a `todo("card_name_color.c:545: ...")`. A script that gets to one ends there with that
text beside the mod in the Mods window; it never goes on as if nothing were missing. Replace the `todo` with what the text suggests.
The tool has a list of the C it knows: a statement, a type, an attribute or a builtin that is not on it is a place to do, not a guess.
And it looks at its own work: a call or an assignment of the C that the Lua does not do, and a function that Lua would not load, are places to do too.

What it writes is meant to be edited: the names, the comments, the order and the names of the `#define`s are the C's, and at the top
there are only the helpers that the mod needs (`s16()`, `div()`, `hook()`...). These are C's rules in Lua, and stay where a number could
break them: a result is cut to its type's bits (`& 0xFF`, `s32()`), `/` drops what is left over (`div`, `math.fmod`), 0 is not false
(`~= 0`), an array starts at 0. Where the tool can tell that a number stays small it leaves them out.

| in C | in the script |
|---|---|
| the mod's structures and arrays | tables, with the same field names; copied where C copies |
| a pointer into the middle of an array | `ptr(array, place)`: its `of` and `at` |
| the game's variables and structures | `game.read` and `game.write`, with the offsets by name at the top |
| a variable whose address goes to the game | memory of the script's own, `game.buffer`: 64 KiB for all scripts, given back when they end |
| `host->hook` | `hook()`, which gives the original as C has it |
| the port's 3D models (`ModelService_...`, `Cards_ModelId`) | `yfm.model` |
| `host->register_state` | `yfm.state`; where the C keeps pointers into it, `reset()` puts what a load brings into the table they are to |
| `host->subscribe` | `yfm.on` and `yfm.after` |
| `mod->frame`, `->overlay`, `->reset` | the script's functions of those names; `applied(1)` is in `init()`, `applied(0)` and `shutdown()` in `stop()` |

What no translation can give, so look at it yourself:

- A script's callback or hook has 200,000 instructions. C that reads all the cards at once, or searches for a while, has to be spread over
  frames: `yfm.work(fn, done)`, as in `mods/ai-hard-mode`, or a coroutine that yields when `yfm.left()` runs low, as in `mods/yamyi-mods`. The tool
  warns of loops whose turns it knows, and changes nothing there: what may happen between two parts is the mod's to say. It cannot tell for the others.
- Where the game itself calls a function from inside its own replacement it gets its own, where a C mod's replacement would run again. (A call that the mod makes there is the
  replacement again, as in C.)
- 3D models: a script's drawing is one pass a frame. Its models are in its save states by themselves where it has a `yfm.state`: a mod that
  uses `ModelService_Save` and `_Restore` can drop them, and one that does not loads its models again after a load, as in C.
- Turning a mod off and on: a C mod's variables keep what they had, as its library stays loaded, and a script begins again.
- What is registered as state should have no pointers in it (`modapi.h` says so for C as well). A function there ends the script as the player saves a state, and a pointer to
  something else in the state is to a copy after a load; the report names the field. Keep a number instead.
- A text that changes and goes to a function of the game's, or is read as bytes, is copied into one of eight buffers for that line of the C, used in turn.
- `srand` is left out: `yfm.random` goes by the game's own seed, which replays need. An event's number outside of what a script may give (damage below 0) is held to it.
- `fread` and `fwrite` take whole numbers: arrays and single fields, also on into the fields behind. A whole structure at once is a place to do: `string.pack`, or field by field in C.
- Not converted: `goto` into another block, `bsearch`, unions in Lua, arrays whose size is worked out as they are made, a call of an address that the game keeps, the link between two
  devices, a clock, model modules in C.
- A signed number past its 32 bits is undefined in C. The script wraps it as the processors do. `long` and `size_t` have 64 bits, as in the 64-bit
  games, and the report names the lines where that shows. The 32-bit game's C reckons floats with more digits than a script's.

## Palette ramps

`palette_ramps` turns one RGB value into the game's 16-entry text brightness
ramp: the transparent entry stays transparent and the dark glyph outline
stays opaque. Put it at the top level of `mod.json`; it needs no library.
Each value is `"#RRGGBB"` or `[red, green, blue]`, 0 to 255 each.

```json
"palette_ramps": {
  "0": "#FFFFFF",
  "rare": "#54C8FF",
  "legendary": [255, 184, 56]
}
```

A key from `0` to `7` replaces that one of the game's eight text ramps (the
ones `card_text_colors` numbers: white, yellow, blue, green, grey, orange,
red, and the unused eighth). That changes every text drawn in it, menus and
dialogue as well as cards: `"0"` recolors all white text. When two enabled
mods set the same ramp, the later mod in load order wins. Yamyi Mods' rarity
colors write the ramps their INI defines too, after `palette_ramps`, and put
the disc's back when turned off.

Any other key is a named ramp, up to 256 in all, named with the declaring
mod's ID in front (`"your-mod:rare"`, 63 letters at most). The game keeps it
but puts it nowhere: no part of VRAM stays free on every screen, so code that
draws a 4-bit texture with it uploads it to a place it knows is unused on its
own screen, and uses the CLUT word that returns:

```c
#include "pc/mods/palette_ramps.h"
prim->clut = PaletteRamps_Load("your-mod:rare", 992, 400);   /* 0: not declared */
```

`x` is a multiple of 16 below 1024 and `y` below 512. Load it again whenever
the screen may have overwritten that place. `PaletteRamps_Ramp(name, ramp)`
gives the 16 BGR555 entries instead, for code that puts them somewhere itself.

The ramps are made as the game starts, from the disc's white ramp, so turning
a mod with `palette_ramps` on or off, or changing them, takes a restart.

## The link between two devices (API 36)

Mod API 36 gives a mod one TCP link to another copy of the game, for a mod that
plays together over a network (a shared duel, a co-op mode). XNan made it for a
two-player mod. The game does the sockets; the mod says what is sent, and when.

`host->link_open(host, as_host, address, port)` starts it and returns 0, or -1
when it cannot. It does not block:

- as host (`as_host` 1), the game listens on `port` (0 picks any free port;
  `link_port` tells which) and one guest may join;
- as guest (`as_host` 0), the game joins the host at `address`, a numeric IPv4
  address, and `port`. After 8 seconds without an answer the link is closed.

Both sides must run the same mod in the same version (`id` and `version` of
`mod.json`); another is refused. The link is the mod's that opened it: another
mod's calls find it closed, and its `link_open` gives -1 meanwhile.

| `link_state` | |
|---|---|
| 0 `LINK_CLOSED` | not open, or over; `link_why` says why |
| 1 `LINK_WAITING` | nobody has joined yet, or the host has not let this side in yet |
| 2 `LINK_CONNECTED` | |
| 3 `LINK_LOST` | nothing was heard for 5 seconds, or the connection broke; the game makes it again |

A phone loses its connection easily: the Wi-Fi drops, the player answers a call.
The game then dials again for a minute. **No message is lost or doubled by it**:
each side keeps what the other has not said it got, and sends that again. So a
mod can go on through `LINK_LOST`, and best says on the screen that it waits.
After the minute the link is closed. A game that was closed and started again
cannot come back into the session; the mod opens a new link.

Messages are whole: `link_send(host, data, size)` returns 0 when the message is
taken, -1 when it is not (then send it again later), and each
`link_recv(host, buffer, size)` returns the length of one whole message, or 0
when there is none yet. A message is up to 4096 bytes (`LINK_MAX_MESSAGE`).
Up to 256 KiB wait for a side that does not read. `link_close` ends the link and
tells the other side.

A replay does not hold what the other side said: a recording ends when a link
opens, and `link_open` gives -1 while a replay plays. A save state does not hold
the link either: a mod that lets its player load one has to tell the other side.

There is no encryption and no authentication: the link is for a trusted network,
or a private one over a VPN.

## Old header paths still work

The game's headers were merged and renamed over time, so a header a released SDK had (v0.1.2 to v0.3.1-preview.3) may no longer exist here under that name. The SDK keeps every old path as a small compatibility header: it includes the header that declares what the old one declared, so `#include "game/duel_rewards.h"` still compiles even where `Duel_SelectCardDrop` now lives in `game/duel_scene.h`.

What it does not bring back: a renamed struct member, or a type that changed shape, so a source that names one still has to change; and the 9 old headers whose names no current header declares are empty (they compile, and declare nothing). Move a mod to the current header when you touch it: the old paths are there so that old sources keep building, not to be used by new code.
