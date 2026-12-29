# AI Hard Mode

An optional script mod for SLUS_01411 (`main.lua`), the same file on every
system. Enable **AI Hard Mode** in the Mods window. It ships disabled so
installing an updated game does not silently change existing duels. Before
version 2.0 it was in C; the script makes the same decisions.

The default configuration improves decisions while retaining each opponent's
original deck-access limit and hidden-card knowledge. All options are in the
Mods window and apply to subsequent decisions.

## Options

| Setting | Behavior |
|---|---|
| Plan hand plays | Score single cards, field upgrades, fusion chains and useful spell plays. Off uses the original hand script. |
| Weigh monster effects | Count a monster's own effects when planning. Damage is worth 4 a Life Point, and a lethal amount wins the plan; a heal is worth the loss it prevents on the next turn, and one that makes the AI survive a lethal turn is worth the duel; a kill is worth the monster, plus what its draw step keeps costing; a boost is worth the attacks it turns; a draw-step effect counts every turn the monster survives; a flip counts at half, since it may never be attacked; a losing attack is still made when the attacker's "when destroyed" effect wins the duel; an attack that takes lethal "combat" damage first is never made. A face-down player card never gives the AI its effects, and a count it cannot know is worth half. Off plans as if no monster had effects. |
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
20,000. It takes the same frames in every run of the same duel.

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
effects identified by `Cards_EffectId`. Arbitrary replacement effects, damage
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
that is meant to decide otherwise). The i386 adapter fixture checks real guest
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
