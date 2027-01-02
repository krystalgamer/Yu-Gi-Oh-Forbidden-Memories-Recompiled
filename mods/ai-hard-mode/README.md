# AI Hard Mode

An optional script mod for SLUS_01411 (`main.lua`), the same file on every
system. Enable **AI Hard Mode** in the Mods window. It ships disabled so
installing an updated game does not silently change existing duels. Before
version 2.0 it was in C; the script makes the same decisions.

The default configuration improves decisions while retaining each opponent's
original deck-access limit and hidden-card knowledge. All options are in the
Mods window and apply to subsequent decisions.

Another mod may give each of its duelists [a strength of its own](#a-strength-for-each-duelist-ai_levels),
and then turns this one on for them.

## Options

| Setting | Behavior |
|---|---|
| Levels given by mods | On (default): a duelist that a mod gave a strength plays with it. A setting below that you changed from its default counts for every duelist all the same. Off: no mod's levels. |
| Duelists without a level | Automatic (default): the settings below if you turned AI Hard Mode on, the original AI if it is only on because of a mod's levels. The duelists that mods add are no exception, as they were before version 2.1. The other two choices say it outright. |
| Plan hand plays | Score single cards, field upgrades, fusion chains and useful spell plays. Off uses the original hand script. |
| Weigh monster effects | Count a monster's own effects when planning. Damage is worth 4 a Life Point, and a lethal amount wins the plan; a heal is worth the loss it prevents on the next turn, and one that makes the AI survive a lethal turn is worth the duel; a kill is worth the monster, plus what its draw step keeps costing; a boost is worth the attacks it turns; a draw-step effect counts every turn the monster survives; a flip counts at half, since it may never be attacked; a losing attack is still made when the attacker's "when destroyed" effect wins the duel; an attack that takes lethal "combat" damage first is never made. A face-down player card never gives the AI its effects, and a count it cannot know is worth half. Off plans as if no monster had effects. |
| Weigh replaced spells and traps | A spell or trap whose effect a mod replaced (`"card_effects_mode": "replace"` and no `"ai_effect"`) is worth what the effects in its list are: damage and healing for either side, destruction and boosts by type (a mod's own among them), attribute and `for_each`, a disc card's effect, a change of field; what it costs the AI counts too, as its own monsters under a Dark Hole. A spell worth something is played, before the attacks if it makes them better; one that costs the AI more than it gives stays set. A trap is only ever set, before one that is worth less. With an effect in the list that is not one of these the card is left set, as with the option off. |
| Search fusion chains | Include fusion and equip chains in planned hand plays. Requires Plan hand plays. |
| Choose guardian stars | Compare both stars for new monster plays, including when using the original hand script. Each star is scored by the plan it leads to: holding in the safer stance, or winning a fight (what that removes and deals) and staying in attack through the opponent's turn. A star that only helps an attack the monster will not make does not decide, so a monster that will defend takes the star that holds. |
| Plan attack sequences | Search attack orders, preserving stronger attackers when an economical attacker suffices. An attack costs what the attacker risks left in attack position through the opponent's turn (against what it can see and one more 1800 ATK monster), so a wall does not trade its defense for a few points; a direct attack for 0 is never made. Avoids futile 0-damage attacks into battle-immune monsters, counts piercing damage against defense targets, and chains attackers when needed to break N-hit battle immunity (`first_attacked`, `destroyed_after_2_attacks`, `destroyed_after_3_attacks`). Check winning sequences before fixed wall-card defense. |
| Situational defense | Compare the predicted damage and loss in attack versus defense, counting its own battle immunity and the enemies' piercing damage; when they are equal (nothing visible can hurt it, or Swords of Revealing Light holds the opponent through its next turn) a monster with more DEF than ATK takes defense. A wall (at least twice as much DEF as ATK, or one of the original script's twenty walls, such as Millennium Shield) attacks only in a planned sequence that wins the duel, or while Swords of Revealing Light holds the opponent through its next turn: no fight and no free direct damage otherwise, since left in attack it is the opponent's free hit. Its guardian star is chosen the same way, for holding, not for a fight it will not make. Off retains the original wall/position policy in the original order: a back-row card first, then its walls to defense before any attack, and, with attack planning on and no attack worth making, every other unused monster but the original eight goes to defense. |
| Smarter spell timing | Evaluate burn, healing, removal, equips, terrain, Swords, reveal, Stop Defense and available rituals. An equip, Stop Defense, Shadow Spell or Spellbinding Circle that makes the attacks better is played before them; the last two are weighed by the fights and threats their cuts change (two levels and one level, or what a mod's `limits` set), and Swords of Revealing Light by the threat it stops, a losing next turn above all, so it is kept while nothing threatens. An equip does not go first on a turn the attacks already win. Unknown effects stay set. |
| Use effective stats | Use current field modifiers and project terrain onto candidate monsters. A monster effect's "before combat" boosts count in the battles they would come in: a monster's own in its stats, those on the monster it battles in that attack or threat (a hidden enemy's only with its other stats, by an opponent that sees hidden cards). Off scores field cards using their printed stats. |
| Allow equal-power trades | Include equal-ATK trades when the sequence is valuable. A trade that takes the last monster, when it could have held, also counts the direct attack it opens the field to. |
| Chip persistent shields | Chip away at persistent multi-hit shields (`copy` or `duel` reset) across turns if the attacker takes zero recoil damage, even if it cannot be completely destroyed in the current turn. Enabled by default. Turn-reset shields (`turn`) are only attacked if enough attacks are available to break them in the current turn. |
| Preserve valuable hand cards | When using upcoming deck cards, exchange the least valuable unselected held card instead of the first slot. |
| Deck access | Original opponent limits, five-card hand only, or a custom window of 5–20 cards. The window includes the actual hand. |
| Hidden-card knowledge | Original opponent knowledge, no hidden stats, or knowledge of hidden stats for every opponent. |
| Maximum hand materials | 2–5 hand cards in a planned combination, optionally with an existing field monster. |
| Search budget | Caps fusion probes and attack-search nodes. Default 6,000; maximum 20,000. Small spell comparisons use separately bounded searches of at most 128 nodes each. |
| Face-down attack risk | A heuristic willingness setting, not a random-roll percentage. Zero avoids blind attacks. A face-down monster in attack position is attacked only by a monster with at least 3,000 ATK less 20 per point (2,000 by default), and the attack costs what the attacker risks left in attack position. Only what the player sees counts: the card's position, never its hidden stats. |
| Attack face-down defenders | On (default): a face-down monster in defense can be attacked by weaker monsters too, since a failed attack costs the difference in LP, not the attacker. The attack is weighed as the removal of an 1800 DEF card, as likely as the attacker's ATK covers twice that (scaled by the risk setting), less the LP it may lose and what it risks left in attack position; the attacker needs no more than 1,000 ATK below the attack-position threshold, so a lower risk setting still means fewer such attacks. Off: a face-down defender is treated like a face-down monster in attack position. |
| Material preservation | Penalty per hand card spent; higher values prefer shorter combinations. |
| Longest thought | The frames the opponent thinks at most; then it plays the best it has found. 0 (default): as long as it takes. A mod's levels have 120, two seconds at 60 frames a second. They are counted as whole frames of work: where it only has a part of each, by the next setting or because another mod's script has long work too, it thinks for more of them and gets as far. |
| Thinking in a frame | How much of a frame's work for scripts it uses, 100% by default. Less makes each frame shorter on a slow phone and the thought longer, at 50% about twice as long; the answer is the same. |
| Log AI decisions | Logs opponent, phase, selection, utility score and main search-node count on the `mods` channel. |

Hand planning and field planning are independent. With a field subsystem
disabled, the retail script supplies that part of the decision. Turning all
tactics off is not an exact retail replay unless guardian selection, hand
preservation, and information overrides are also returned to their original
settings. Disabling the whole mod removes its hooks.

The planner is deterministic for the same board and options. It does not
draw from the game's RNG. The retail fallback still uses its original RNG.

It thinks a part of each frame, so that a phone keeps its frames, and the
opponent waits until it has decided. Of 391 decisions with all kinds of
settings half took one frame more than in C and nine of ten at most 15. The
longest are hands with many fusions to try: 110 frames, under two seconds, with
20 cards to choose from and the default search budget, 284 with a budget of
20,000. It takes the same frames in every run of the same duel: what it does in
a frame is counted, never timed. `"expert"`, with five cards in a fusion, would
take up to 138 frames, and a level's thought ends at 120.

## A strength for each duelist (`ai_levels`)

For mod makers. A mod says in its `mod.json` how strong its duelists play, with a word each:

```json
{
    "id": "shadow-duelists",
    "name": "Shadow Duelists",
    "min_api": 39,
    "ai_levels": {
        "Simon Muran": "easy",
        "Teana": "normal",
        "dark-simon": "hard"
    }
}
```

That is all: the player turns on nothing. AI Hard Mode comes with the game and goes on by itself for the duelists named
there, in Free Duel, the campaign and the tower alike, and every other duelist keeps the disc's AI.

A duelist is named as in `decks` and `drops`: one of the disc's by its name (`"Seto 2nd"`) or number, one of the mod's own by
its id (`duelists/dark-simon.json` is `"dark-simon"`), another mod's by its identity (`"shadow-duelists:dark-simon"`), and
`"all"` for each one that is not named. After a change to the file the game has to restart; the in-game editor (**Game > Editor...**,
Decks, **AI strength...**) writes the same entries, and they count at once.

### The words, and the numbers between them

| Word | Number | Cards it sees | Fuses | Also |
|---|---|---|---|---|
| `"original"` | | as on the disc | as on the disc | the disc's own AI, also when the player has AI Hard Mode on |
| `"beginner"` | 0 | its hand, 5 | no | plays its best single card, attacks and defends sensibly; weaker than the disc's AI |
| `"easy"` | 15 | 7 | 2 cards from the hand | counts the field and equips, attacks set monsters; a little stronger than the disc's AI |
| `"normal"` | 45 | 11 | 3 cards | chooses guardian stars, takes even trades, weighs monster effects and replaced spells |
| `"hard"` | 70 | 15 | 4 cards | wears shields down over the turns, keeps its good hand cards when it takes one from the deck |
| `"expert"` | 100 | 20 | 5 cards | sees the player's face-down cards |

A number from 0 to 100 is a level too, and goes between the words: `"Simon Muran": 10, "Teana": 18, "Jono": 26`. Each step
adds something and takes nothing away, and no two of the big things (one more card seen, one more in a fusion, seeing hidden
cards) come at the same number, so a list whose numbers rise a little at a time has no sudden jump:

| From | It gains |
|---|---|
| 5 | Use effective stats |
| 7, 14, 20, 27, 34, 40, 47, 54, 60, 67, 74, 80, 87, 94, 100 | one more card seen, from 5 to 20 |
| 10 | Attack face-down defenders |
| 15 | fusions, with 2 cards from the hand |
| 28, 33 | Choose guardian stars, Allow equal-power trades |
| 38, 62, 88 | 3, 4 and 5 cards in a fusion |
| 43 | Weigh monster effects, Weigh replaced spells and traps |
| 55, 68 | Chip persistent shields, Preserve valuable hand cards |
| 95 | See hidden stats |

How big the steps are, measured in the game with the AI on both sides, one deck for the two (dealt from eight opponents' pools)
and each pair from both seats, 16 duels a line:

| | wins |
|---|---|
| `"easy"` against `"beginner"` | 16 |
| `"normal"` against `"easy"` | 10 |
| `"hard"` against `"normal"` | 12 |
| `"expert"` against `"hard"` | 11 |
| `"easy"` against `"original"` | 12 |

The disc's AI stands between `"beginner"` and `"easy"`, so an opponent who is to be easier than on the disc wants a number below
10, and every word from `"easy"` up makes one harder than on the disc.

Nothing of a level comes from the disc's table of the duelist, so two duelists with the same number play alike. What is left
to tell them apart is the deck, which weighs as much as the level: a weak deck at `"expert"` loses to a strong one at
`"easy"`. Raise one at a time.

### Single settings

An object takes a level and settings that go over it, by the keys of this mod's `mod.json`:

```json
"ai_levels": {
    "Heishin": {"level": "normal", "hidden_cards": "all", "deck_window": 15},
    "Teana": {"fusion_search": false}
}
```

Without a `"level"` the rest is this mod's defaults. Yes and no are `true` and `false`, `deck_access` is `"original"`, `"hand"`
or `"custom"`, `hidden_cards` is `"original"`, `"none"` or `"all"`, and the others are whole numbers: `deck_window` 5 to 20
(alone it means `"deck_access": "custom"`), `fusion_materials` 2 to 5, `search_budget` 128 to 20000, `blind_risk` 0 to 100,
`material_cost` 0 to 1000, `think_frames` 0 to 600 (0: no end), `think_share` 10 to 100.

### Who has the last word

1. The player. AI Hard Mode turned off in Game > Mods is off, whatever a mod says; a setting there that is not at its default
   counts for every duelist; and **Levels given by mods** off is the end of all of them.
2. A single setting of the duelist's entry, then its level.
   `"original"` keeps the disc's AI for that duelist, also where the player turned AI Hard Mode on for everybody.
3. An entry for the duelist before `"all"`, and of several mods the later in the load order.

A duelist that no mod gives a level plays with the player's settings where the player turned AI Hard Mode on, one of the disc's
or one that a mod adds, and with the disc's AI where it is only on for a mod's levels.

A name or a word that is wrong is in the Mods window beside the mod that wrote it, and the rest still counts.

### In a modpack

A pack has all its mods on, and that is the pack's doing and not the player's: in one with both AI Hard Mode and a mod with
`ai_levels`, the levels decide who plays with it, as outside a pack, and every other duelist keeps the disc's AI. Put AI Hard
Mode in the pack too: a pack is read alone, and without it its levels do nothing.

- **To have it play for every duelist,** set **Duelists without a level** to **The settings below** before you export the pack.
  Its `modpack.json` then has `"settings": {"others": 1}` for `ai-hard-mode`, which you can also write there by hand. Or give
  them all a level: `"ai_levels": {"all": "normal", "Heishin": "expert"}` in one of its mods.
- A pack with AI Hard Mode and no mod with `ai_levels` plays with it for everybody, as it always has.
- The other settings go into the pack as they are at the export, and one that is not at its default counts for every duelist.
  Leave at their defaults those that the levels are to decide.
- In a pack that is not locked the player may turn AI Hard Mode off, or off and on again, which is then their own word: on for
  everybody.

### Worked example: a ladder of five, in the Free Duel and as a tower

Three duelists of the disc and two new ones. `ladder/mod.json`:

```json
{
    "id": "ladder",
    "name": "The Ladder",
    "min_api": 39,
    "enabled": true,
    "duelists": [
        {"id": "squire", "copy": "Villager 1", "name": "The Squire"},
        {"id": "warden", "copy": "Seto", "name": "The Warden"}
    ],
    "ai_levels": {
        "squire": 5,
        "Simon Muran": 20,
        "Teana": 40,
        "Jono": 60,
        "warden": {"level": 80, "blind_risk": 70}
    },
    "tower": {
        "name": "The Ladder",
        "floors": [
            {"duelist": "ladder:squire", "checkpoint": true},
            {"duelist": "Simon Muran"},
            {"duelist": "Teana", "checkpoint": true},
            {"duelist": "Jono"},
            {"duelist": "ladder:warden"}
        ]
    }
}
```

A floor names a mod's own duelist by its identity, and takes its level. For the same duelist to be stronger on a later floor, make a copy of them for that floor
(`"tower_only": true` keeps it out of the Free Duel) and give the copy its own level.

To see what each opponent does, add `"trace": true` to its entry and start the game with `MEMORIES_TRACE=mods`; each decision
is a line in the log:

```
ai-hard-mode: opponent=1 phase=hand result=1 card=13 target=1 defense=0 score=2100 nodes=34 level=20
```

`card` is the place it plays from: 11 to 15 the hand, from 16 on the deck's next cards.

## Behavior and limits

The mod fills the existing twelve-byte AI selection record. The normal game
executes card placement, fusions, effects, position changes and battle, then
requests another decision. It does not grant extra actions or create cards.
Deck access selects existing upcoming cards and swaps displaced hand cards
back into those deck positions. Windows are clamped to real available cards;
stale snapshot tails are cleared before the original scripts can search them.

Hidden opponents are redacted before metadata lookup in the new planner.
It knows an unknown card occupies a slot, but receives no card ID, stats,
type or guardian star. The original scripts' visibility-aware searches are
also hooked so information settings apply when a subsystem uses retail logic.
Blind attacks use a fixed risk heuristic and are not treated as guaranteed
removals leading to a winning sequence.

Attack search considers every legal root candidate and up to three promising
continuations per state, to at most five attacks. Fusion search uses iterative
material limits and a probe budget. These are bounded heuristics, not an
exhaustive solver or a search across future turns. Hand scoring also values
immediate matchups and survival; it does not run a full attack search for
every fusion candidate. No win-rate improvement has yet been measured.

Card definitions, fusion recipes, equip compatibility, and face-up
`battle_immunity` / `piercing` monster effects use the running game's rules,
including table/card mods. A monster's other effects (summon, flip, draw,
combat, destroyed, destroy_opponent; heal, damage, destroy, boost, magic,
change field) are weighed by the planner as above when **Weigh monster
effects** is on; a "magic" entry is weighed only when the card's retail
effect is one the spell planner knows. Spell/trap effect evaluation models the retail
effects identified by `Cards_EffectId`, and those of a replacement's `card_effects`
list (**Weigh replaced spells and traps**). What a code mod or a script does, damage
multipliers and stateful fusion/equip callbacks cannot be fully predicted.
Compatibility callbacks may be queried repeatedly during planning and should
not mutate game state merely because a hypothetical pairing was queried.
Equip estimates use the retail +500 / Megamorph +1000 bonuses.

Nothing of a decision is in a save state. It is made from the current VM
phase and board, so a state loaded in the middle of one, or the mod turned off
there, has it asked again. The script's hooks go with it. It does not alter the
opponent parameter table or bytecode.

## Checks

```sh
python3 tools/pc/test_ai_hard_mode.py --target both
python3 tools/pc/smoke_ai_hard_mode.py --target both
python3 tools/pc/smoke_ai_hard_mode.py --target both --retail-tactics
```

The tests run the script itself, in the port's own script runtime. What the
planner has to decide is the `pc_ai_hard_mode` CTest, and `pc_ai_hard_lua`
holds 500 decisions on random boards to those that the C made
(`tests/pc/ai_hard_decisions.txt`; `--write` makes the file anew after a change
that is meant to decide otherwise). `pc_ai_hard_levels` has the levels, whom they
are for and the replaced spells and traps, and `tests/pc/ai_levels_runtime.py` the
same in the game. The i386 adapter fixture checks real guest
layouts, hand/deck exchanges, hidden-data redaction,
remaining-deck bounds, Swords ownership (and the opponent's last locked turn)
and retail fallback without rendering.
The runtime smoke requires built Linux/Windows packages and local disc data;
it checks completed AI turns and a selection from the upcoming deck. Windows
checks use Wine when run on Linux. Add `--sanitize` to the fixture runner for
Linux address/undefined sanitizer coverage.

For runtime diagnosis, enable Log AI decisions and launch with
`MEMORIES_TRACE=mods` and optionally `MEMORIES_LOG=<path>`.

See [the research](../../notes/ai-hard-mode-research.md) for the retail turn
flow, all 39 opponent profiles and known limitations of the original AI.
