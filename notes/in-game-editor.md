# The in-game editor

**Game > Editor...** edits mods from inside the game, on every platform, phones included. It is to replace the desktop
FM Editor (`tools/pc/fm_editor`): the game is the best place to see what a change does, one editor that runs where the
game runs cannot fall behind it, and what it needs from Lua is what script mods can be given next.

Today it makes and changes mods that change the disc's cards. For everything else the FM Editor is still the tool, and
each opens what the other saved.

## Using it

- The first screen lists the mods in your own mods folder. Press one to open it, or name a new one and press **Create**
  (or Enter). The folder and id of "My Mod 2!" are `my-mod-2`.
- **The cards.** The disc's 722 on the left, with a search by name or number (the card whose number or whole name
  is what you type comes first; then the names that begin with it; then those with a word that does; then the rest;
  each group by card number); the one chosen on the right: name, ATK,
  DEF, level, attribute, guardian stars and type. ATK and DEF go in tens, up to 5110, which is what the disc's records
  hold. **As on the disc** takes the mod's changes to that card away.
  A Magic, Trap or Ritual card has an **Effect** too: the card of the disc it plays as, picked from those of its type.
  One that destroys an attacker (House of Adhesive Tape to Widespread Ruin) has **Stops to**: the highest ATK it stops,
  empty for what every trap of that effect stops. An equip has **Adds ATK** and **Adds DEF**, a minus too: a bonus in the
  mod's `"equips"`, changed where the file has it. A bonus by type (`"bonus_if"`) stays as the author wrote it, and goes on
  deciding for those monsters; the card says when there is one.
- **Effects, frame, text**, on the card (**Password, frame, text** on one that is no monster): a monster's effects, what the Password screen asks for the card and what it costs, the card's frame,
  its tags, its text and your notes on it, which the game does not show and **As on the disc** leaves alone. The
  password is up to eight digits (empty: none), the price 0 to 999999 starchips. Of two cards with one password the game
  gives the lower number, and the pane says so. They are the mod's `"passwords"` table, read as the game reads it: a password
  in the card's own `"cards"` entry, then `"all"`, then the card's entries there. Save writes only what you changed there; one put back to what `"all"` or the disc
  gives is taken out. The frame is one
  of the six colors, its type's, or its type's even with monster effects. The tags are words with commas between, 31 bytes
  each at most, which a card layout may give a frame of its own; `[]` clears the ones an earlier mod gave. The text's
  button opens a pane that breaks its lines as the game does, twenty
  letters each (`editor/card_text.lua`), and counts them, as the card shows eight; Enter breaks one by hand. On a phone the tabs
  give way to it while its keyboard is up.
- **Picture**, in the same pane, shows the card's two pictures: the big one of the battle and the Library, and the small
  one of the hand and the field. They are drawn from the record the game makes of them, so the crop and the colors are the
  ones a duel shows: the mod's PNG (`"art"`, `"thumbnail"`, `"art_transparent"`) or the disc's own, read from the disc
  whatever the mods and packs in play. A PNG that cannot be read says why, and the disc's stands in its place, as in the
  game. **Choose...** opens the system's file chooser for each of the two: a PNG of at most 4096 pixels a side and 32 MB, or
  on a phone any picture it can open, turned as it was taken and made a PNG of at most 2048 a side. It is copied at once to
  `images/card-<number>-<n>.png` in the mod, never over a file that is there, and the pane shows it. The one for the battle
  serves the hand too, until the small one gets its own (**Small as big** takes that away). **The disc's again** takes both
  out, and **See-through** is `"art_transparent"`. Save writes them with the card; a copy that the mod does not name after
  it, or that was chosen and not saved, is removed when the mod is saved or left. Only copies of this run are: one left by
  an app that was ended in between stays in `images/`.
- **The cards a mod adds**, beside the disc's on a card's page: **New card from it**, on the second page of a disc
  card, makes a copy of it (`"copy"` in mod.json), shown first in the list with a +. Its name, ATK, DEF, level,
  attribute, stars, type, frame, tags, text, notes and picture can be changed; what is not changed is its base's, as
  the mod has that. **Can be won** (`"drops"`) gives it in its base's place in a duel's rewards, **Opponents** deals
  it in theirs. **As its base** takes every change out but the name; **Take it out** removes it. Its key (the entry's
  `"id"`) is made from the name once and never changes: a player's save knows the card by it. It can now be put in an
  opponent's drops and deck too (Drops, Decks, **Add a card**: the mod's own stand first, with a +). mod.json has it
  as "mod-id:key:1", the identity the game knows it by; it takes its part of the 2048 and counts for the 14 cards a
  deck needs. **Take it out** refuses while the mod still names the card, in a fusion, in an equip or in a rule
  that takes a pair away, and says where. An entry
  that makes several cards, and another mod's card, stay in the file as they are, outside the sums the screen shows.
  An entry with `"count"`, `"count_setting"` or `"variant_permille"`, or whose copy is no disc card, is shown and
  kept, not edited. Left for later: its effects and password.
- An own card made by `"copy"`: the game builds it from its base as the entries before it in the file left it
  (cards.c, entries in file order); a `"replace"` of the base that comes after the copy does not reach it. The
  editor shows the copy that way: for each copy (not a variant, `"variant_permille"`, which the game makes after
  every entry) whose base has a replace later in the file, it keeps the fields the game copies (ATK, DEF, level,
  type, attribute, the two stars, frame, tags, effect, trap threshold, monster effects) as of the copy's place.
  They come only from a list really in a file: read when the mod opens, and again after every Save from the list
  the writer wrote (editor_data.c hands it back); between an edit and its Save the copy keeps them. The name and
  description are not among them (the game names an unnamed copy after its disc card).
- **Effects**, in that pane: what the monster does on the field, up to eight, in the order they resolve. **Add** makes one and
  opens it; a row pressed twice, or **Change**, opens the one it says; **Up**, **Down** and **Remove** act on the row lit. An
  effect is a list of lines (when, what it does, to whom, how much, for each of which monsters), each opened by a press; only
  what the game takes for the rest of the effect is offered (`editor/monster_effects.lua`). One that lasts while the monster
  is face up may have up to four conditions, edited the same way. With no effects, **None at all** writes an empty list, which
  takes away those of another mod. An effect of the file that the game leaves out says so, and stays as it is until it is changed. Write what
  the effects do in the card's text: the game shows only the text.
- **Starter**: what a new game begins with. **New deck** writes one down, its cards by their copies, forty in all, and its weight
  against the other decks; **New pool** draws a number of cards by their weights, and the game deals from the pools when
  together they draw forty and no deck is written. An entry the game would not deal says why; a card of another mod stays as
  it is (`"starter"`, `"starter_pools"`, `editor/starters.lua`).
- **Packs**: the card packs the Password screen sells. A pack has its name, description, price, how many cards it deals, its stock
  and password, and how it treats copies; its cards are in one pool by their weights, or in several by rarity, commonest first.
  A new name keeps the pack's id, by which a save counts what it bought. One the game would leave out says why.
  **Picture** chooses the PNG the shop shows it with (`"image"`), copied into the mod as a card's is, and **Its picture is
  shown** whether in a card's frame or whole (`"image_style"`); without one the shop shows a card's art. Its slots,
  unlocking, guarantees and sounds are kept, and not changed here (`"packs"`, `editor/pack_rules.lua`).
- **Tower**: the mod's tower and its floors, bottom first. The tower has its name, its button's words, when it opens, where a loss
  and leaving take the player, its card drops, and whether save states and cheats work in it; a floor its opponent, field, life
  points, rules, checkpoint, deck, and the starchips and cards of its first win. A floor without an opponent the game knows is
  left out and says so; a wrong deck, field or number is told of too. Another name starts the climbs of its players over: a
  save knows the tower by it. The music, the stories, an unlock with conditions and the duelists a win unlocks are kept, and
  not changed here (`"tower"`, `editor/tower_rules.lua`).
- In these three the mod's own cards are found first in the pickers, with a +, and may be named wherever a disc card may: in a
  starter deck or pool, in a pack, in a floor's deck and among its reward cards. The three are written whole, so the card
  goes in as its text, "mod-id:key:1" (`Project:own_text`), and is read back by it (`Project:member_card`): a bare number past
  the disc's cards is no own card. **Take it out** refuses while one of them names the card.
- **Map**: the campaign map's sixteen places. A place has what Confirm does, its four arrows (where each leads, the direction that
  takes it, when it is open by a story flag, its picture, its place on the screen and the frames of the move), the camera's
  numbers and, in the town, where the Millennium Puzzle stands. **As on the disc** puts one back. What the game would stumble on
  is said over the lines. It is written as the FM Editor writes it, patches of the disc's table in both overworld packages
  (`"data"`, `editor/map_rules.lua`), so a mod opens in both; the rest of `"data"` is kept. What it is compared with is the disc
  itself, not the map in play (`src/pc/cards/disc_map.c`). The map's pictures are the FM Editor's still.
- **Stars**: the Guardian Stars. **All of them** has the default bonus, whether the disc's two cycles are kept, and what happens at
  a summon. A star has its name and the bonus it gets attacking each of the others, typed for both ways at once or for one;
  **New star** makes 11 to 15, and the lists of a card's stars have them by their names (`"guardian_stars"`,
  `editor/star_rules.lua`).
  **Icon...** chooses a PNG for it (`"icon"`), drawn in the stars' own colours or, with **Colours: its own**, in the PNG's
  (`"palette": "own"`).
- **Values**: the game's numbers, in groups: starting life points and caps, the LP of each duelist, what a few cards do, the
  attack traps, the deck and the chest, rewards, the rank score, two players and the records. Each shows what the mod says, or
  the number it has without (`not the mod's`); one pressed is typed, within the bounds shown, and emptied, or **As the game
  has it**, it is the game's again. They are the mod's `"limits"`, `"chest_overflow"`, `"equip_bonus_default"` and
  `"trap_thresholds"`: what the editor does not know of those stays (`editor/numbers.lua`).
  A field opened and closed (Done, Escape, a press elsewhere) with nothing typed writes nothing: the file's value stays
  exactly as it is, even one the screen shows otherwise (out of its bounds, or of another type).
- **Mod**: the name, author, version and description the Mods window shows. Only the ones you change are written; an
  emptied author, version or description is taken out of `mod.json`. The folder and the id stay.
- The first mod you open starts on the card the game showed behind the editor, and the bar says so ("Kuriboh is on the
  screen: open or name a mod to change it.").
- **The pickers** (a fusion's three cards, an equip's monster, a ritual's tributes and result, a drop's card, a pack's,
  a starter's, the tower's): the search field has the focus as the picker opens, so on a phone its keyboard comes up at
  once. Enter takes the first card found, as a tap on its row would; with nothing found the search keeps the focus, and
  its text. Escape (Back on a phone) first leaves the field, then closes the picker, and never clears a card picked
  before: **Take out** or **As on the disc** is how a pick is put back. On a phone, while the keyboard is up, the
  picker takes the window (no tabs, no bar) so that its search and rows stay above the keyboard; the field left, it is
  drawn where it was. When the system hides the keyboard by itself (a phone's first Back), the field is left as one
  Escape leaves it: `sdl.c` polls `SDL_TextInputActive` for the field it started the keyboard for, and hands the editor
  a `keyboard` event. Hiding the keyboard with the phone's own button (not Back) is not seen by SDL, so the field keeps
  its focus and the picker keeps the window until a tap on the search brings the keyboard back, or Back leaves the field.
- **The drops**, under the Drops button: the opponents on the left, changed ones marked; on the right one of their pools
  (S/A-POW, B/C/D or S/A-TEC) as the mod makes it, its cards by weight with their chance in percent of 2048, followed
  by ", shared by N" when N cards take it: the mod's own cards won (or dealt) in that card's place have their even part
  of it. A row of the mod's own card has the chance of its own weight alone, without its part of its base's. A card's
  weight is typed in the field, **Add a card** searches the mod's own cards and the disc's 722 for one (type, Enter
  takes the first found, then type its weight and Enter again), **Take out** removes the chosen card and
  **As on the disc** puts the pool back as the disc has it.
  The cards the mod adds, changes or takes out come first and say so; a weight given to one taken out brings it back.
- **The fusions**, under the Fusions button: the disc's fusion table with the mod's rules over it (this mod's:
  another installed mod's rules are not shown, as on Drops), as one list (card A + card B, and what it makes,
  "never" for a forbidden pair, "mod" for a pair the mod changed), with a search by card name or number. Above it,
  a new rule: **First card**, **Second card** and **Result card** open a picker (a search, the mod's own cards first
  with a +, then the disc's cards it finds), and **Add fusion** sets the pair. A card the mod adds can be a material
  and the result; in mod.json it is "mod-id:key:1". A copy also makes its base's fusions in the game, and the screen
  says so for an own card: a rule that names the copy itself comes before one that names its base, so
  {"with": [own, X], "result": null} forbids one. The fusions a copy has from its base are not listed: the screen only
  says it has them. For a pair with one of the mod's own cards, **Take out** forbids it ("result": null; the row stays
  and says "never"), and **As its base** (the button's name there) deletes the mod's rule, so that the copy makes its
  base's fusions again. **As on the disc** puts a disc pair back as the disc has it; a pair taken out that the disc
  does not fuse leaves the list, and nothing is chosen any more. Save writes the pairs changed on the screen, when
  that is not what the file makes of them already, and no other.
- **The rituals**, under the Rituals button: the disc's ritual table with the mod's rules over it, as one list
  (the ritual card and what it summons, "taken away" for a ritual the mod removes, "mod" for one it changed), with
  a search by card name or number. Pick one: below, its three tributes (**Tribute 1-3**) and its **Result** open a
  picker, **Take out** takes the ritual away (`"result": null`), **As on the disc** puts the file's rules back to
  what the disc has. A tribute with conditions (`{"type": "Dragon"}`) is shown as it reads ("Dragon, max level
  4"), kept as it is, and left read-only: the line under the list says "edit conditions in mod.json".
  The mod's own cards are there too, with a +: an own Ritual card first in the list, and any own card first in the
  pickers, as a tribute or as the result; in mod.json it is "mod-id:key:1". An own Ritual card with no rule of its own
  shows what the card it plays as makes, and the screen says so; a change gives it a rule of its own, and **As its
  base** (the button's name there) deletes that rule. In the game a copy also counts as its base when it is a tribute,
  but a rule that names the copy takes only the copy.
- **Save** writes the mod. When the mod is on and only cards' numbers (ATK, DEF, level, attribute, guardian stars), names,
  texts and pictures, the opponents' decks and drops, `"packs"`, `"pack_shop"`, `"passwords"`, `"tower"`, `"guardian_stars"`, `"data"` patches inside the campaign map's two location tables, the duel's screen (`"ui"`) and the duelists' faces changed, the running game takes them at once, on the screen that is up too, and the bar says so. When `"packs"` or `"pack_shop"` changes, `PackShop_Refresh` keeps the player's progress by pack identity and updates the open shop list (unless a pack is being opened). For the campaign map, `Mods_ReapplyMapPatches` makes the mod's patches again, as a start would leave them, and `Map_Refresh` reads the open map's table again once no move between places is running. Of `"duelists"`, a `"portrait"` may change, and an entry that is only a face (`"replace"`, with or without a `"portrait"`) come and go: `Duelists_PortraitsRefresh` takes them as a start would, the Free Duel screen draws its page again, and a face that would take a duelist from an entry with more than a face, or give it back, waits for the next start. Any other
  change waits for the next start, and the bar says why. When another mod sets the same card, the bar gives the ATK and
  DEF the game shows, or the name it calls the card by (which is also another one when the game has no letter of it).
  **Play it** saves, turns the mod on and restarts the game with it.
  - `yfm.project.apply` reads the mod.json again (`Mods_RereadCards`) and runs the card build's passes again over the
    numeric tables, the names, the texts, the name plates and the pictures only (`Cards_Refresh`): effects and identities
    stay as the start made them. A name or a text whose letters changed gets a new block, and the old one is never
    freed: the paused game may be reading it.
  - A picture (`"art"`, `"thumbnail"`, `"art_transparent"`, `"field_art"`, `"title"`) is told by its path, size and times:
    one painted over in the same file is a new one at the next Save, and one that is as it was is not read again. The
    art cache has room for 1024 new ones in a run; past that a Save waits for the next start.
  - A deck counts from the next duel, one already dealt stays; drops count from the next reward, of the duel being played
    too. `Mods_RereadCards` lets `"drops"` and `"decks"` differ and keeps the new manifest for them (`Mods_LiveManifest`;
    the start's stays, as its strings are held in many places), and `Tables_RefreshPools` reads the pools again in a
    start's order, the mods' folders and the player's included. `tests/pc/tables_test.c` compares them with a fresh read.
  - `Cards_RefreshCheck` refuses whatever that cannot follow. An entry with only a disc card's number under "replace",
    those five numbers, a name, a text and pictures may come, go or move, except for a card another entry replaces and
    for a piece of Exodia: at a start such an entry also clears what the other one gave the card, or its Exodia rules.
  - In a duel the cards of the hand and the field take the new numbers and keep their bonuses; one an effect gave other
    base numbers keeps those. A save state made before such a Save does not load after it. A list sorted by ATK, DEF or
    name is not sorted again until it is opened again. An applied Save ends a recording, and is refused while a replay
    plays.
  - The screen that is up is drawn again by the game itself, in its next frame (`Cards_OnScreenPoll`, from `Main_Loop`):
    the big card's plate and pictures, the card viewer's and the Library's text, Build Deck's rows, the line under the
    grid or the hand. With the viewer open over a duel, the line under the hand follows when the viewer closes. So do
    the small pictures of the two decks, which a duel copies when it begins: those of the changed cards are made again.
  - `tests/pc/cards_refresh_test.c` compares the tables with those of a fresh start, in two processes, after one Save and
    after a second one that takes the first back.
- What a screen costs: the game ends an editor script past 20,000,000 Lua instructions in one call, or past 64 MB
  (`editor_window.c`), and the work not saved goes with it. The disc's fusion table has 25,146 pairs, so the fusions
  are kept as a ground (the disc's table and the file's rules, made once) with the screen's edits over it, and an edit
  changes its pairs only; the equips keep what each card is (`equip_fact`). Check 57 of `editor_screens_test.lua`
  counts every draw and press of every tab on a disc of the real size and holds each under 3,000,000.
- **The decks**, under the Decks button: the same screen as the drops, with the deck alone (the pool the game deals an
  opponent's 40 cards from). Its cards are shown by weight with their chance; a weight edit or **Add a card** writes
  the opponent's `"decks"` entry. A deck of fewer than 14 different cards is warned of ("The game keeps the old deck
  under 14 cards."): the game refuses such a pool whole and keeps the old deck, so the edit is not stopped, but it
  changes nothing in play. A **fixed** deck (`{"fixed": true, "Kuriboh": 40}`, the whole 40 cards written down) and a
  deck given as a file (`"decks": "my-decks.json"`) are shown read-only: the fixed deck's own cards and copies, with
  "a fixed deck: edit it in mod.json" (a file's is not read at all). A fixed deck the game does not use (its copies
  are not 40, or `"fixed"` is not true) is not shown as the deck: the weighted deck the game really deals is, with a
  line saying why the fixed one is not used. Its entry is kept as written until that deck is edited: a duelist has one
  entry, and it is then the weighted one.
- The entries of `"drops"` and `"decks"` are read in the file's order, as the game reads them (so an "all" entry
  written after a duelist's applies after it), and so are the pools of one opponent's object (a "pow" and an
  "S/A-POW" are one pool, applied one after the other). Lua's table does not keep that order: `yfm.project.read`
  puts it in the table's metatable (`__order`, a list of the names, memory kept for the life of the table, and
  `__again`, the later values of a name the file has twice, which the game applies too), and `editor/project.lua`
  reads it.
- An edited pool is written once. `editor/project.lua` is the only place that decides whose an entry is, from the
  file alone (never from the mods that are on): Save hands C the exact names of the opponent's own entries (`own`)
  and of the others' that reach it (`also`: "all"), and C (`mod_project.c`) looks for those texts and no others. The
  pool goes in the opponent's last own entry, or a new one under the stock name, is taken out of its other ones, and
  that entry goes after every "all". So what is written is worked out from the disc's pool with the "all" entries
  applied, not from the disc's alone.
- **Save** can fail (the folder is not writable, the body refused): the bar says what happened ("Not saved: ...")
  and the editor keeps the mod as it is, with the change still unsaved.
- The game is paused while the editor is open. Escape (Back on a phone) goes back one step, and asks first when
  something is not saved.

Saving changes only what this editor knows of a mod: those fields of its `"replace"` entries, the pools the Drops
screen changed, the fusion rules the Fusions screen changed, and the ritual rules the Rituals screen changed.
A change to a disc's card goes before its copies in `"cards"`, as the game makes a copy from its base as the entries
before it left it; one in an older file that stands after its copy is left there.
Every other key, entry and file of the mod stays as it was. Comments in a `mod.json` written by hand are lost, as with the FM Editor.

## The Duel screen group

Values, **Duel screen**, edits the duel's screen: `mod.json`'s `"ui"."duel"`, as the game reads it
(`src/pc/platform/ui_config.c`, `UiConfig_Read`). It is the LP halves (`lp_opponent`, `lp_player`), the
FIELD box's name (`field`), the card bar (`card_bar`) and its parts (name, ATK, DEF, the type's icon, the
stars, a magic card's word), and the two cursors (`hand_cursor`, `field_cursor`). Each has what the game
gives it: where it sits (`x`, `y`), its size (`scale`), its colour (`tint`; the LP halves' digits too), a
yes/no `"hide"`, and the LP halves' own word in place of COM or YOU (`label`). The card bar itself takes no
`x`, `y` or `scale`: its parts move about on it, the bar's name's letters apart or together too
(`spacing`).

- What it writes is the `"ui"` member of the mod, whole, with every other key of it kept as the file has
  it (`src/pc/mods/mod_project.c` `ModProject_Members`, written by `ModProject_Merge`); a key changed is
  written where the file has it, and one the file has not goes at the end.
- Bounds: `x` -400 to 400, `y` -300 to 300, `scale` 25 to 400, `spacing` -3 to 2. The LP halves stop at
  161 and the FIELD box at 130, not 400: the game slides them off the screen sideways at the duel's end,
  and `UiConfig_ScaleMax` keeps them no larger than still leaves the screen where they slide to (their
  reach at 161 is 64, at 130 36). 161 is the LP halves' size without a picture of their own; with an
  `"image"` the game allows up to 201, which this group does not set yet. The cursors do not slide, so they
  take the most, 400. `pc_ui_config`
  (`tests/pc/ui_config_test.c`) and `pc_editor_screens` (58e) check the same numbers, so changing one side
  alone fails a test.
- Colours are written `"#RRGGBB"`, and shown so: a number in a file (`16744448`) is read as its colour
  (`#FF8000`), and what is no colour at all (a table, a word of other letters) is shown as the game's
  white. What is typed is written only when it is six hex digits, with or without the `#`.
- The LP halves' word is 15 bytes at most (`UI_LABEL` is 16, with the 0), cut between two letters, never
  inside one (`Numbers.label`); empty is the game's own, COM or YOU.
- A file's value is shown as the game takes it: a size past the editor's bound as the file has it (with a
  picture the game allows more), an `x`, `y` or `spacing` out of its range as the game's own, because
  `ui_config.c`'s `int_member` refuses it.
- A yes/no row opens no text field, so a phone shows no keyboard for it. A colour or a word the file has is
  selected when its field gets the focus (opened, pressed or reached by Tab), so typing replaces it.
- Pictures are not in this group yet: `"image"`, `"width"` and `"height"` are kept as the file has them,
  and changed in `mod.json`.

## The Fusions tab

What it does, and what it writes:

- It shows the disc's fusion table (what the game answers a pair with) with the mod's `"fusions"` rules applied over
  it, in the order the game applies them (`src/pc/cards/tables.c` `read_fusions`): `{"with": [A, B], "result": C}`
  sets the pair (a `null` result forbids it), `{"remove": C}` takes every recipe of C away, `{"remove": "all"}` the
  whole table.
- A remove only takes the disc's answer away, as in the game: `Duel_CheckFusion` asks the mods' table first
  (`Tables_Fusion`) and filters the disc's result only when no mod rule matched (`Tables_FilterFusion`,
  `src/game/duel_scene.c`). So a pair a mod's own `{"with": ...}` sets keeps fusing under a `{"remove": C}` of its
  result, and the screen shows it still fusing, marked "mod". The line above the list says what it shows: the disc's
  fusions with this mod's rules, not another installed mod's (as on the Drops screen).
- A `{"with": [A, B]}` with no `"result"` member is a rule the game notes and drops (`read_fusion`): the disc's
  answer stands, the editor does not show it, and Save keeps it in the file exactly as it is -- it is never rewritten
  as `"result": null`, which is what forbids the pair.
- **Take out** on a disc pair writes `{"with": [A, B], "result": null}` for that pair (it forbids the pair, not the
  result); **As on the disc** takes that rule back.
- The disc's table is read as `Duel_CheckFusion` reads it (`src/pc/cards/disc_fusions.c`): a pair is kept under the
  smaller card, and the first record naming it wins, even when that record's result is no card -- a later record is
  never reached.
- Save writes what the mod's table differs from the disc's by: the pairs whose result changed as
  `{"with": [A, B], "result": C}` (or without a result, forbidden), and each result whose every recipe was taken away
  as its own `{"remove": C}` (several are written, one per result). A rule of the file's that still fuses is kept as
  it is, even under a remove of its result.
- Kept untouched, as the file has them: `{"remove": "all"}` (the screen shows the mod's rows only, and does not write
  it again), the `"setting"` entry, and the file-name tables the editor does not show (a rule naming a file the editor
  cannot read stays in the file as it is).
- Limits: `DISC_FUSION_LIST_MAX` (262144 rows, `src/pc/cards/disc_fusions.h`) is the most the disc's table can be;
  the disc has 25,146 rows. `yfm.cards.fusions` allocates for the rows the disc has, not for the limit. A rule the editor
  cannot read (a card not on the disc, a malformed `"with"`) is left in the file and not shown.

## The Equips tab

What it does, and what it writes:

- It shows the disc's equip table with the mod's `"equips"` entries applied over it, as the game does: on the left
  the equip cards (`yfm.cards.equips`, `src/pc/cards/disc_equips.c`, plus any card the mod's entries name), each with
  how many monsters it fits, and a search by monster name or number; on the right the monsters the chosen equip fits,
  each pair a mod entry decided marked "mod" (a disc pair the mod says nothing of is not). The mod's own cards come
  too, first in the list with a +. **Add a monster** opens a picker (a search, the mod's own cards first
  with a +, then the disc's cards it finds), **Take it out** stops the chosen equip fitting the chosen monster,
  and **As on the disc** takes the mod's change to that pair back.
- The mod's own cards can be the equip and the monster that takes it: in mod.json they are "mod-id:key:1", in
  `"card"`, `"add"` and `"remove"`. In the game a copy of an equip fits what its base fits, and a copy of a monster
  takes what its base takes; a rule that names the copy says otherwise. The screen says so for an own equip.
- The rule order is `Tables_Equip`'s (`src/pc/cards/tables.c`): each entry is one order, and within it a card rule is
  surer than a type rule, and a type rule than `"replace"`; the latest entry that says anything about a pair decides.
  An entry's `"add"` rules are read before its `"remove"` ones, as `read_equips` reads them. `"replace": true` makes an
  equip fit every monster.
- The disc's table is read as `Duel_CheckEquip` reads it: `{u16 equip, u16 count, u16 monsters[count]}` records until
  an equip of 0, the first record of an equip winning (a later one is never reached), monsters past the disc's cards
  dropped.
- Other mods' rules are not shown: the tab is this mod's table over the disc's, not every installed mod's (as on Drops
  and Fusions).
- Save never rewrites or removes an entry the file has: they stay as they are, byte for byte. The screen's changes go
  into one own entry per equip card, `{"card": E, "add": [monsters], "remove": [monsters]}`, placed after every
  other entry of that card: a later entry wins (`Tables_Equip`), so it is the one that decides.
- That entry is the card's old own entry -- the last entry of the card with exactly `"card"`, `"add"` and `"remove"`,
  written by an earlier Save or by hand -- with the screen's changes merged into it. A pair wanted to fit goes in
  `"add"`, one wanted not to fit in `"remove"` (an entry's adds are read before its removes, so a remove is how a pair
  another entry added is taken out). Pairs the other entries and the disc already answer as wanted are dropped. When
  nothing is left, the own entry is removed.
- An entry counts as the editor's own (so Save replaces it, and its pairs are the ones the screen merges into) only
  when it is exactly what the editor writes: its members are `"card"`, `"add"` and `"remove"`, each once, its card is
  a plain card number (not a name or a string), and each of the two lists holds plain card numbers only. And no
  later entry may speak for the card: not one of the card itself, nor of its base id or of the card it plays as
  (`Tables_Equip` reads a rule for all of them), whatever that entry is -- gated, unreadable, with unknown keys --
  since the game takes the latest entry that says anything. Anything else stays as the file has it.
- A card the mod turns into an equip counts as an equip card too (`Cards_Type`, not the disc's type): its entry is
  read as an equip's, as the game reads it, and the tab lists it.
- A rule under one of the mod's settings (`"setting"`, with no `"value"` or a number one the mod declares in its
  `mod.json`) is a gate: the game applies it only while the setting has its value, which the editor cannot read, so
  it is not shown as an answer, and the equip it comes after is noted ("Another rule takes over while ... is set").
- The mod's own types count: a `"card_types"` name of a monster type id is read as a type, in a target and as a
  card's type, as the game knows it (`Cards_TypeNamed`).
- A card's `"effect"` (the card it plays as, `Cards_EffectId`) is kept apart from the card's fields: the tab reads
  it for the equip's rules and base table, but the Cards tab's "As on the disc" and its changed mark ignore it,
  since the Cards tab edits none of it.
- Save writes the own entries in an order that makes the screen's answers hold: an equip that plays as another
  edited one comes after it, so its entry is the later and wins.
- A Save writes nothing for a card that is no Equip any more (its type changed on the Cards tab), and the tab
  shows nothing of it then, but the change is kept: giving the type back brings it back. What a Save leaves is
  the file's entries as they were, less the own entries it replaced, plus one own entry per equip card with a
  change (none for a card that is no Equip).
- Kept byte for byte, as the file has them: every entry of `"equips"` that is not the editor's own (a type entry, one
  with a `"setting"`, a bare bonus entry, a hand-written add, one naming a card the editor cannot place), an
  `"equips"` given as a file name, a second `"equips"` member, and every other key of `mod.json`.

Proved end to end on the built game (offscreen window, the editor driven by `MEMORIES_SDL_SCRIPT`): the script made a
mod, opened Equips, picked Legendary Sword (301), took out Swamp Battleguard (12) and added Kuriboh (58) through the
picker, and saved. `mod.json`:

```
{
    "id": "my-mod",
    "name": "My Mod",
    "version": "1.0",
    "cards": [],
    "equips": [{"card": 301, "add": [58], "remove": [12]}]
}
```

Then a duel through the control channel with that mod and without it, the monster on the field and the equip in hand,
played on it, its ATK and DEF read before and after (`gone` is the equip taking the monster off the field, which is
what the game does when the pairing is refused; `-` is the monster never found):

```
equip 301 (Legendary Sword) played on:
   58 Kuriboh              without it  : ATK 300 -> gone  DEF 200 -> gone  (equip modifier +0)
   58 Kuriboh              with the mod: ATK 300 -> 800  DEF 200 -> 700  (equip modifier +500)
   12 Swamp Battleguard    without it  : ATK 1800 -> 2300  DEF 1500 -> 2000  (equip modifier +500)
   12 Swamp Battleguard    with the mod: ATK 1800 -> gone  DEF 1500 -> gone  (equip modifier +0)
```

With the mod the added pairing raises ATK by the disc's +500 and the taken-out one does not; without it, the reverse.

## The Rituals tab

What it does, and what it writes:

- It shows the disc's ritual table (what the game summons for a ritual card) with the mod's `"rituals"` entries
  applied over it, in the order the game applies them (`src/pc/cards/tables.c` `read_rituals`): each entry is
  `{"card": R}` and a body -- `"tributes"` (one to five cards or condition objects), `"tributes_from"`
  (`"field"`, `"hand"` or `"both"`), `"result"` (a card, or `null` to take the ritual away), or `"setting"`/`"value"`
  to switch it. The game reads the entries from the end, so the latest one of a ritual card wins (`Tables_Ritual`):
  the screen shows the latest one not under a setting, marked "mod" when it is the mod's.
- The disc's table is read as `Duel_CheckRitual` reads it (`src/pc/cards/disc_rituals.c`): five halfwords a record
  (ritual, three tributes, result) until a ritual id of 0, every record kept. The disc's own table lookup is the
  first record of a ritual, while the duel answers with the last one -- so a ritual the disc has twice is shown as
  its first record, as the table has it.
- **Result** writes every tribute and the result back with the new one (`"tributes": [...], "result": C`); a tribute
  picked replaces that place of the list, and the others are kept as they were (a condition object too).
- **Take out** writes `{"card": R, "result": null}` (the game notes it removed), and nothing else of the body: the
  game reads the result first. Once the file has that entry, a second Take out writes nothing new -- what the file
  already says is not written again.
- The file's entries stay as they are, and Save writes one own entry per ritual after the others, with no
  `"setting"` or `"value"`: the recipe the screen shows, as the old own entry and the screen merged it. A rule with
  nothing left is no write at all: the own entry it replaces is simply removed, not written as a take-out.
  **As on the disc** writes the disc's recipe as that own entry. On a ritual only the mod has it lets go of it: the
  row goes, and nothing is written when no other entry answers the card; when an older entry still answers it, the
  own entry is a take-out (`"result": null`) after the entries the file keeps, and the row shows as removed.
- **What counts as the own entry** (the entry the editor wrote, which a Save replaces or removes) is decided by
  `editor/project.lua` alone, and it hands its real 1-based place in the file's `"rituals"` list to the C writer as
  `own_at` (0 for none): `src/pc/mods/mod_project.c` leaves out exactly that item and keeps every other entry byte
  for byte. An entry is the own one only if all of these hold:
  - its keys, duplicates included (the `__order` the file's metatable keeps), are exactly `card` and `result` (a
    null: a take-out), or exactly `card`, `tributes` and `result` with an optional `tributes_from`;
  - `card` is a whole number 1 to 722; `result` is a null or a whole number 1 to 722;
  - `tributes` is a list of one to five items, each a whole number 1 to 722 or a requirement object the game
    reads; `tributes_from` is `"field"`, `"hand"` or `"both"`;
  - and it is the **last** entry of its card in the file, counting every entry, including ones the editor cannot
    read, ones the game drops and gated ones.

  Anything else -- a name, a string number, a mod's card, `false`, a `"setting"`, a duplicated key -- is
  hand-written: it stays as it is, and the screen's change goes into a new own entry at the end. A save with
  nothing left to say removes the own entry and writes nothing in its place (not `{"card": C}`, which the game
  drops with a warning).
- After a Save the Lua state is rebuilt from the list the Save wrote (the file's entries less `own_at`, plus the
  new ones) and read again as opening the mod reads it: the same real places, own marks, dropped warnings and
  notes as a re-opened mod, so a dropped entry still in the file keeps its warning.
- A row with no recipe at all (a card only an entry under a mod setting has, and no disc ritual) still
  takes a tribute: the screen starts from an empty recipe. A tribute place past the next free one is
  disabled (a ritual with one tribute: Tribute 2 works, Tribute 3 not). A recipe with a tribute but no
  result (or a result but no tribute) is not saved: the tab says "Not saved yet: it needs a result" (or
  "a tribute"), it stays unsaved, and Save keeps it on the screen until both are there.
- A condition tribute is read and shown but not edited (`{"type": "Dragon"}` is "Dragon"; the keys are
  `card, type, fusion_group, min_attack, min_defense, max_attack, max_defense, min_level, max_level,
  defense_gt_attack`, the ones the game reads). Save writes it back exactly as the file had it.
- A `"result"` that is `false` (a JSON boolean, told from a `null` by the entry's `__null` set,
  `src/pc/platform/editor_data.c` `push_json`) or an entry with tributes and no `"result"` at all is not used by the
  game (it drops the entry, `src/pc/cards/tables.c` `read_rituals`): the tab shows the disc's recipe for that ritual
  with the note "this rule is not used by the game: <why>", and Save keeps the entry byte for byte.
- A rule under a mod setting (`"setting"`/`"value"`) is not the ritual's answer shown: the game applies it only
  while its setting is on, which the editor cannot read. The row shows the answer before it, and when the rule under
  the setting comes after it, the note "Another rule takes over while <setting> is set". A ritual with only that
  rule gets a row of its own, with the disc's recipe if the disc has one (or no answer), and the note.
  Whether an entry is under a setting is read as the game reads it (`src/pc/mods/mods.c` `entry_used`): its
  `"setting"` is a non-empty string naming a setting the mod declares in its own `mod.json` (`"settings"`, each
  with its `"key"`), and its `"value"` is absent or a number. Anything else -- an empty or no `"setting"`, one the
  mod does not declare, a `"value"` that is not a number -- is warned of by the game and the entry is **used**, so
  it is an ordinary entry for the screen.
- Kept byte for byte, as the file has them: an entry the editor cannot read (a card not on the disc, a tribute
  key the editor does not know, more than five tributes), the entries under a setting, and every other key of the mod.
- The line above the list says what it shows: the disc's rituals with this mod's rules, not another installed
  mod's (as on the Drops screen).
- **What it cannot edit**, and why: a ritual card is *locked* when the mod gives it another card's effect
  (`"effect"` in its card entry: the game answers it with that card's ritual, `Duel_CheckRitual`), or when any of
  its `"rituals"` entries, gated or not, names a card the editor cannot resolve (a card of another mod, by a
  string id or a number past the disc's: the game may know it when that mod is on). Its row shows no recipe to
  edit: the note "Plays by another card's ritual (effect): edit it in mod.json" or "An entry names a card this
  editor does not know: edit it in mod.json", and Change, Take out and As on the disc are disabled. Save writes
  nothing and removes nothing for it: all its entries stay byte for byte, an old own entry included. The ritual
  keeps working in the game; it is edited in `mod.json`. (Over-locking is safe: an entry the editor cannot read
  may still be the game's answer.)
- What a card that plays by another's ritual shows, one of the mod's own or a disc card with an `"effect"`, is what
  `Duel_CheckRitual` does: with no entry and no disc recipe of its own it is the ritual of the card its effect names,
  that card's last entry in the mod or else its recipe on the disc, and one step only (never what that card plays as).
  A copy takes its base's effect (`cards.c`), so a copy of a Ritual card is not locked for it: it can have a rule of
  its own.

## The Duelists tab

What it does, and what it writes:

- An opponent's **face** is on the Decks screen, where EDIT on the Free Duel screen opens: **Face...** shows the PNG its
  entry's `"portrait"` names, as the grid has it (48 by 48, 64 colours), and chooses another. A stock duelist no entry of
  the mod replaces gets one that is only a face (`{"replace": "Jono", "portrait": ...}`), which goes again with **Take
  out**. A face given by its place alone (`portraits/<id>.png`) is not seen here. A Save shows it at once.
- How strong an opponent's **AI** plays is on the Decks screen too, beside the face, for the stock opponents and the mod's own, and on a
  duelist's row in this tab: a word from Beginner to Expert, a number from 0 to 100, **Original** for the disc's AI, or not said. It is the
  mod's [`"ai_levels"`](../mods/ai-hard-mode/README.md#a-strength-for-each-duelist-ai_levels), a whole member Save writes with the
  rest of it as the file has it: single settings (`"deck_window"`) stay under the level and are named, `"all"` and names of no one
  are kept, and of several entries for one opponent the one that counts is left. On the Decks screen the list shows everybody's level
  while the pane is open, and the next opponent is one press away. It counts from the AI's next decision, with no restart: a Save
  is told to AI Hard Mode, and the first level of all turns that mod on, unless the player turned it off in Game > Mods. An own
  duelist without an `"id"`, or one the game refuses, has no button; one taken out here takes its entry along, and one
  given another name keeps its level: an entry written under the shown name goes under the id, or the stock name it replaces.
- It shows the mod's `"duelists"` list as the game reads it (`src/pc/free_duel/duelists.c` `read_one_duelist`,
  `Duelists_Name`): the entries in order, each with the identity the game knows it by (its `"id"`, or its place
  for one without), the name it shows (its own, else its base's), and whether it copies or replaces a stock
  duelist. An entry the game refuses is marked "refused" with the game's reason (an id already taken, a copy of no
  stock duelist, a replace of none, an id over 63 letters); one with a slot or other keys shows them as badges
  ("Kept as they are: unlock, ai"). The line under the list says what it cannot promise: slots depend on the
  other mods, and `duelists/<id>.json` is not read here.
- An entry is an IDENTITY edited in place: its name is the only member the screen changes (`"name"` set, or taken
  away), and a Save writes the entry back with every other key and its order as the file had it. **Add a duelist**
  makes a new entry (a copy or, of a stock duelist's id, a replacement) with an id of its own; **Remove** takes one
  away -- an entry of the file is left out of the list Save writes, an added one is dropped whole.
- What it keeps: every entry it did not edit, byte for byte, a non-object one and one the game refuses too; every
  other key of `mod.json`.
- The deck and the drops of a duelist it adds are in the Decks and Drops tabs, after the stock opponents, by the name
  the game shows. They start as its base's, and an edit is written under its identity, `"<mod>:<id>"`, so one without
  an `"id"` is not listed. When `mod.json` has drops (or a deck) under its shown name, or under a number past the stock
  ones, its drops (or its deck) are only shown: with other mods on, that name or place may be another duelist's. A replacement's pools are its stock
  duelist's, which answers to its new name, its old one and its identity.
- Names decide whose an entry of `"drops"` or `"decks"` is, so adding, renaming or removing a duelist can give a pool
  other entries. One with a change not saved yet would no longer be what the screen showed: the tab then says no, and
  to save first.
- It is locked (nothing is read, nothing is written) when `"duelists"` names a file (`"duelists": "d.json"`) or is
  not a list (an object, a list with a hole): the note says to edit the duelists in `mod.json`. A Save that cannot
  apply the edits to such a member fails with a reason rather than writing the old member back.
- Limits: an id is under 64 letters, and a name under 32 bytes -- what the game shows of a name is 31 letters
  (`DUELIST_NAME_MAX`), and a name of 32 bytes or more is refused by the field, the project and the C writer
  (`collect_duelists` in `src/pc/platform/editor_data.c`), the screen saying "A name is under 32 bytes". An added
  entry removed before Save is dropped whole, its id free again.

## The plan

Each step ends with the FM Editor still working and able to open what this one saves.

1. **Cards**: the disc's cards, as above. Done.
2. **Touch a card to edit it**: from a screen of the game that shows a card, the editor opens on that card. Its first
   part is done: the editor reads the card on screen (the viewer's, the Library's, Build Deck's, the duel's cursor) as
   it opens and starts the first mod on it. The second too: with Game > Edit a card by clicking it, a click or a tap
   on the big card of the card viewer or of the Library, or on a card of the hand in a duel, opens the editor on it.
   Left: the field's cards, which are drawn in 3D.
3. **Drops**: the opponents' pools. The proof is our own `mods/drop-missing-cards`, made again with this editor alone.
   Done: Drops is a second screen, `editor/drops.lua` (`yfm.pools` in `editor_data.h`).
4. **Fusions, equips, rituals and the opponents' decks**, then the duelists. Done: `editor/fusions.lua`,
   `editor/equips.lua`, `editor/rituals.lua` and `editor/duelists.lua`, below; the decks are `editor/drops.lua` with
   `kind = "decks"` (the deck is one pool, weighted or fixed, shown and saved as the drops are), and a duelist the mod
   adds has its deck and drops there too. Of a duelist, its name is what the tab edits: its other keys (a portrait, an
   unlock, its AI) are kept as the file has them.
5. **New cards and pictures**. A card's pictures are shown and chosen (Cards, **Picture**). New cards are made;
   naming them in drops, decks, fusions, equips, rituals, packs, the starter decks and the tower is done.
6. **The map**, edited on the map.
7. **The desktop editor goes** once every screen of it has its place here. Its checks and its importer of modded discs
   stay as command line tools, and as the tests' second opinion on what this editor writes.

Until then the FM Editor gets fixes, not new screens. What this editor needs of Lua that is safe for any mod (buttons,
lists, fields) is to be offered to script mods once it has settled here.

## Edit this card

F9 (Controls > Game), Game > Edit this card, and the EDIT button of the touch controls open the editor on the card on
the screen, without its list of mods, and Close goes straight back to the game. EDIT shows while Game > Edit a card by
clicking it is on, right of MENU, or in the top row of the Simple style (below it in a narrow window). A layout the
player made before keeps its places, and EDIT moves like the others (View > Touch controls > Edit touch layout).

A card a mod adds opens in that mod, on that card (`yfm.cards.on_screen_own`, its identity). A card of the disc opens in
the player's mod that is on, has cards already and was changed last (`yfm.project.list`). With none, or a card of a mod
that is not in the player's folder, the list of mods shows, as Game > Editor... does.

Once a duel is won, the first page of its results (SPOILS) names the card won: that is the card on the screen then, and
a Save draws the page again with its new name. The other pages show no card, so EDIT opens the opponent there.

The Password screen's card is the one on the screen while its box asks for the exchange. A Save counts there at once, its
password and price too (the mods' `"passwords"`, `Tables_RefreshPasswords`): the box asks again with the new price.

In the duel's 3D battle it is the monster that attacks. A Save there shows once the duel is back: the battle's result is
settled before it begins.

On the tower's screen the tower's mod opens on the **Tower** tab, on the floor to be fought next (`Tower_OnScreen`). A
Save of the tower counts at once (`Tower_Refresh`), and its box is made again. It waits for the next start when the tower
comes or goes, or has another name (a climb is kept under it), another label or other pictures, or while its story is told or a
floor's duel fought.

With no card on screen but an opponent, the same mod opens on the Decks screen, on that opponent: the Free Duel screen's
duelist under its cursor, or a duel's opponent when no card is under the cursor (`yfm.cards.on_screen_duelist`). The
Duelists tab chooses that duelist's row when the mod replaces it. A duelist a mod adds opens in that mod, on it
(`yfm.cards.on_screen_duelist_own`); one without an id of its own shows the list of mods.
On the card pack shop, the mod that owns the pack on the screen opens on the **Packs** tab with that pack chosen
(`yfm.cards.on_screen_pack`).
On the campaign map, the same mod opens on the **Map** tab with the place under the cursor chosen (`yfm.cards.on_screen_place`).

## A click on the card

Game > Edit a card by clicking it (off by default, so that a tap meant for nothing opens nothing) makes the left button
or a finger, down and up on the big card of the card viewer or of the Library, or on a card of the player's hand or of
the field in a duel, open the editor as Game > Editor... does. `card_click` in `src/pc/platform/sdl.c` is the last to see the event: the menu, a panel, the touch controls and a mod that has the
mouse take theirs first, and it does nothing while a mod asks where the pointer is (`host->pointer`) or a replay plays.
`Cards_OnScreenAt` (`src/pc/cards/cards_on_screen.c`) says which card is there, from the place its object has in the
game's picture, once it is still and until it closes: the Library's grows and turns on its way in and out.
The hand's count while it is up and waits for the player, and the editor opens on the one clicked, not on the one under
the game's cursor (`Cards_SetClicked`). The field's count, of both sides, while it is seen from above and its cursor is
free; a face-down card of the other side does not, as the player cannot know it.
When no card is at that place, `DuelUi_ElementAt` (`src/pc/cards/duel_ui.c`) checks the duel's LP panel halves and FIELD
box, opening the editor on **Values** ("Duel screen") at that element (`EditorData_SetClickedUi`).

## How it is built

The editor is a panel (`src/pc/platform/panel.h`), as the Mods window is on a phone: it has the pointer, a finger, the
keys and the on-screen keyboard, and the game stands still behind it. Its screens are the program's own Lua scripts:

| File | What it is |
|---|---|
| `editor/main.lua` | the functions the game calls, the bar at the top, the questions |
| `editor/mods.lua`, `editor/cards.lua`, `editor/drops.lua`, `editor/fusions.lua`, `editor/equips.lua`, `editor/rituals.lua`, `editor/duelists.lua` | the screens (Decks is `drops.lua` with `kind = "decks"`) |
| `editor/project.lua` | one mod being edited: the disc's cards with its changes over them |
| `editor/added_cards.lua` | the cards a mod adds: a copy of a disc card, the fields kept, and what is locked |
| `editor/effects.lua`, `editor/monster_effects.lua` | a monster's effects: the panes, and the rules they follow |
| `editor/starter.lua`, `editor/starters.lua` | the starter decks and pools: the screen, and their rules |
| `editor/packs.lua`, `editor/pack_rules.lua` | the card packs: the screen, and their rules |
| `editor/tower.lua`, `editor/tower_rules.lua` | the tower: the screen, and its rules |
| `editor/map.lua`, `editor/map_rules.lua` | the campaign map: the screen, and its rules |
| `editor/stars.lua`, `editor/star_rules.lua` | the Guardian Stars: the screen, and their rules |
| `editor/level_pane.lua`, `editor/level_rules.lua` | how strong the AI plays for an opponent: the pane, and its rules |
| `editor/picture_pane.lua` | the pane that chooses a picture: a pack's, a duelist's face, a star's icon |
| `editor/values.lua`, `editor/numbers.lua` | the game's numbers: the screen, and where each is in `mod.json` |
| `editor/widgets.lua` | buttons, lists and text fields |
| `editor/names.lua` | the disc's names of types, attributes and stars |
| `src/pc/platform/editor_window.c` | runs the scripts in a Lua state of their own |
| `src/pc/platform/editor_ui.c` | `yfm.ui`: what they draw with |
| `src/pc/platform/editor_data.c` | `yfm.cards` and `yfm.project`: the disc's cards, and the player's mods |
| `src/pc/mods/mod_project.c`, `json_write.c` | a mod.json with some cards changed, laid out as the FM Editor does |
| `src/pc/cards/picture_import.c` | a picture chosen, copied into the mod and checked, and taken out again when it is not kept |
| `src/pc/platform/android/PictureFile.java` | a phone's picture (JPEG, WebP, HEIC) made a PNG |
| `src/pc/cards/disc_card.c`, `card_picture.c` | a card's art record from the disc itself, and a record as pixels (`yfm.ui.picture`) |
| `src/pc/cards/disc_fusions.c`, `disc_rituals.c` | the disc's own fusion and ritual tables, as the game reads them |

The scripts are read each time the editor opens, so a change to one shows the next time, with no build. A build copies
them to `editor/` beside the game (in the APK and the macOS app too). A script's error is shown on the panel with its
file and line, and a Close button; the game goes on.

`yfm.ui`, `yfm.cards` and `yfm.project` are given to these scripts only (`MemoriesLua_Extend`): a mod's script cannot
read or write another mod. They themselves can write one file, `mods/<folder>/mod.json` in the player's folder, through
`ModProject_Merge`, which takes only the card fields it knows, and copy the pictures chosen into
`mods/<folder>/images/` (`picture_import.c`), which are the only files they can remove.

## Checked

- `pc_editor_widgets`, `pc_editor_project` and `pc_editor_screens` (which presses and types as a player does) run the Lua that needs no game (`tests/pc/lua_script_test.c`);
  `pc_json_write` and `pc_mod_project` check the file it writes; `pc_lua_runtime` the calls with arguments.
- `pc_editor_ui` draws with the real `yfm.ui.picture` on a canvas of its own: the two pictures, twice their size, under the
  clip, the PNGs kept and dropped, and the paths refused. `pc_disc_card` and `pc_card_picture` are the two readers under it.
- `pc_picture_import` copies pictures from readers that fail, never end or give a byte at a time, and sees that nothing is
  written over, left behind or removed that was not its own. `MEMORIES_PICK_PICTURE=<file>` answers the file chooser.
- `pc_editor_save` is Save end to end: the real `editor/project.lua` reads a mod.json, a pool is changed, and the
  save goes through the real C writer (`yfm.project.save`, `src/pc/platform/editor_data.c`) and `ModProject_Merge`.
- `pc_editor_added` tests `editor/added_cards.lua`'s rules on their own (`tests/pc/editor_added_test.lua`), with 300
  random rounds; the end to end case of a mod's own cards is in `pc_editor_save` (copied, changed, kept, removed).
- `pc_editor_pools_save` is the same for random files of drops and decks: 150 mods, each edited and saved three
  times. Its random files have the mod's own cards too. The test has its own reading of the file and of the game's rules,
  and the screen, the saved file opened again and that reading must agree on every pool. To run others:
  `memories_editor_pools_save_test editor/ tests/pc/editor_pools_save_test.lua <mods> <first seed>`.
- In the game, a script of input (`MEMORIES_SDL_SCRIPT`, where `+300:` is 300 ms after the event before it, since a
  paused game's frames stand still) opens the editor, makes a mod, changes a card, saves and restarts with it. The
  Decks screen was checked the same way: its edit of Simon Muran's deck was saved, and a duel then dealt him the
  cards of the mod.json written (a weighted pool of 21 cards, Kuriboh 3 of them, against 20 without the mod).
- The Fusions tab was proved end to end: the same script added Kuriboh (58) + Dark Hole (336) = Blue-eyes White Dragon
  (1) through the pickers and saved `"fusions": [{"with": [58, 336], "result": 1}]`; a duel with that mod, the two cards
  in hand, fused them into card 1 on the field, where without the mod the fusion made nothing.
- The Rituals tab was proved end to end: the script opened it, picked ritual 675 (Blue-eyes Ultimate Dragon),
  changed its result to Mystical Elf (2) through the picker and saved
  `"rituals": [{"card": 675, "tributes": [1, 1, 1], "result": 2}]`; a duel with that mod, three Blue-eyes on the
  field and 675 in hand, summoned `2 (Mystical Elf)`, where without the mod it summoned `380 (Blue-eyes Ultimate
  Dragon)`. The tabs are Cards, Drops, Decks, Fusions, Equips, Rituals, Duelists (308-376 at 640 wide).
- Taking one out was proved too: the screen took out Jellyfish (71) + Yamatano Dragon Scroll (122), which the disc
  fuses into Spike Seadra (448), and saved `"fusions": [{"with": [71, 122], "result": null}]`; the duel with those two
  in hand and the mod on fused nothing (Yamatano Dragon Scroll stayed on the field), and without the mod made 448.
- The bar draws its buttons from the right: with Back rightmost, the Save is the leftmost (298-403 at 640 wide). A
  script of clicks that takes the rightmost for the Save presses Back instead, and the editor asks whether to save.
