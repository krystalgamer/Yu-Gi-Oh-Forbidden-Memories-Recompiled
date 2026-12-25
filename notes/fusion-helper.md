# Fusion helper

Turn on **View > Fusion helper**. It is off by default; the setting is saved,
and `MEMORIES_FUSION_HELPER=1` also enables it.

The panel names the best card the hand can make (by ATK), with its ATK/DEF,
and numbers the cards to pick for it. The line is white with no picks or
one of its materials picked; green when the picks make it now; red when
they make anything else (including two of three materials that fuse into
something in between) or when a first pick is not a material. Numbers stay
on the remaining cards while the card can still be made. From two picks on,
a **Result** line under it shows what going ahead now gives. Equal results
use fewer cards, then DEF, then leftmost pick order.

**Onto the field.** The hand may also be played onto a monster of the
player's own field: placement puts that monster in work slot 0 and the picks
after it in their order (`duel_scene.c`, the confirm that fills
`gDisplayObject_apWorkSlots`), so it is the first material. For each monster
zone (row 2 of the side's block of `gDuel_abFieldGridCardRecordIndices`,
whose bytes are the record of each zone's card) the helper runs `Fusion_PlanOnto`,
whose lines start with that monster and whose slots are the hand's alone.
Only lines with no failed step count: a failed pair of monsters keeps the
incoming card, which would cost the monster on the field. The best such line
is always shown under the hand's, `Field (blue): <card> ATK DEF onto
<monster>`, whichever gives more ATK, since the strongest is not always the
play that makes sense (an equip onto the field next to a fusion in the hand).
Each line has its own badges and colour: the same small dark badges, the
hand's (`Hand:`) numbered in white, the field's (`Fusion_TowardOnto`) in light
blue just under them, green or red from the first pick, since one pick onto the
monster is already a fusion. `Result in hand` and `Result onto
<monster>` show what the picks make in each place.

**What goes with the card being chosen.** The card being chosen is what the
picks make so far, or with no pick the card under the hand's cursor
(`hand_cursor_slot` of the side's hand record, which is played alone if
confirmed). Every other hand card that does something after it
(`Fusion_Fits`: a fusion, or an equip either way round) gets a thin glow
just outside its picture that breathes slowly, as the 3D Monsters mod's
field glow does (90 frames a breath, never fully off, `Platform_VBlankCount`):
its light yellow for a fusion, light green for an equip. The monsters of the
field that the same cards go onto with no failed step (`Fusion_PlanOnto`'s
own line for them) are named in the panel, `Fits onto: <monster>, ...`, in
the same yellow, leaving out the monster the field's line already names. The
field is drawn in 3D behind the hand, mostly hidden by it, so the panel
names them instead. The panel shows at most four rows (`FUSION_HELPER_ROWS`:
the hand's line, the field's, and what the picks make in each place), and
"Fits onto" comes last, only while there is room: more rows would shrink the
font until the panel covers the FIELD box. The glow and "Fits onto" have a
cache of their own, under the search's answer and the cursor, so a move of
the cursor redoes them alone and not every `Fusion_Plan` and
`Fusion_PlanOnto`.

The helper follows the human-controlled hand, including the second player in
local two-player duels. It hides during other phases, card inspection and
quit dialogs. It searches all ordered subsets of the five hand slots; two
copies of a card remain separate materials. It never plays cards for you.

Text is rasterized in window pixels through FreeType, independently of the
internal game resolution, and uses translation/mod fonts. The see-through
panel sits in the empty strip above the FIELD box, left-aligned
with it, so it never covers the zones or the hand. Pick-order badges sit in
each hand card's top-right corner (the game's selection tags use the
top-left) and follow the actual hand objects. This works
with the SDL/OpenGL and SDL fallback presenters and the legacy X11 backend.
Small windows clip long names with an ellipsis. No additional assets needed.

## Rules and mods

The preview and gameplay share `CardRules_Fusion` and `CardRules_Equip` in
`src/game/duel_scene.c`. Queries read the current disc tables, manifest
fusion/equip rules and card definitions, including cards beyond id 722,
base-card inheritance, removals and load-order overrides. Retail's odd-count
fusion table behaviour (including accidental fusions) is preserved.

The planner models fusion before equip, either equip order, accumulated
bonuses, loss of those bonuses when a new fusion monster is created, and the
monster surviving an incompatible spell/trap. Megamorph's 1000-point bonus
uses its actual id 657, as native placement does; copies get 500 unless the
game's placement code is changed too. Zero printed stats receive bonuses.
ATK/DEF include terrain and existing card modifiers, clamped to 0–9999.
Guardian-star matchup bonuses and later spell/trap effects are not predicted.

The search asks `CardRules_Equip` twice for each step, a few hundred steps
for a five-card hand. Two things keep it cheap with a big mod:
- The mods' equip rules are indexed by equip card (`Tables_Equip`). A
  question reads only that card's rules, and none for a card that is not an
  equip. Before, it read every rule.
- The answer is kept while what the search reads is the same (`look` in
  `fusion_helper.c`): the hand's cards and the picks, the ATK and DEF caps,
  the field and its terrain bonuses (every card type, a mod's too), the
  tower floor's rules, and the mods' tables (`Tables_Generation`). It used to run three searches for every frame shown,
  twice.

Measured with More Cards 1.7 (10,056 equip rules) on a Helio G80 phone at
Game speed 400%, with a hand of four of its biggest equips (1,627 rules
each) and a monster:
- before: 15 game frames a second, about 60 ms a frame in the helper;
- with the index only: 48;
- with both: about 145.
With the helper off the hand ran at about 105 frames a second.

Looking at the hand must not change the duel. With no code mod on the rules
the search reads the tables and no mod is asked. When one subscribes to the
`FUSION` or `EQUIP` event, or hooks `Duel_CheckFusion` or `Duel_CheckEquip`,
the search asks these two functions, as the duel does when a card is placed,
so the helper shows what that mod makes or forbids. A hook on
`CardRules_Fusion` or `CardRules_Equip`, where both ways lead, is asked too.
The CPU's search (`ai_script.c`) and AI Hard Mode's ask them the same way.
While the helper asks:

- an event's "before" callbacks answer and its "after" ones are not called
  (`Mods_Asking`): nothing was fused;
- the random numbers an answer draws, the game's and the mods' own, are put
  back.

What it cannot put back is a mod's own memory. **A mod must only answer in a
"before" callback or such a hook, and count in "after"**: the CPU's search asks
hundreds of times for one hand. The answers are kept until the hand, the
picks, the field, or the mods' hooks, subscriptions or options change.

With a hook on `Duel_CalcCardStats` the ATK and DEF shown, and by which the
best card is chosen, are the mod's: the hand's first card lends its record for
the question, with the card asked about in it, and has it back as it was. The
answer is the card's in the hand: what a mod gives it only on the field is not
predicted, as the game's own effects are not.

Only a hook on `DuelScene_UpdateCardPlacement`, the whole screen that places a
card, is no question the helper can ask. With one it shows its answer and adds
whose code may change it: **Twin-headed Thunder Dragon ATK 2800 DEF 2100 (Some
Mod may change it)**, or after **No fusions in hand**. Up to v0.3.1-preview.4
the helper turned itself off for any of these. Data/table/card mods need no
extra integration.

This ports the in-duel assistant concept and pick-order behaviour from the
static recomp's `psx_fusion_assist.c` / `psx_fusion_overlay.c`. The standalone
fusion database editor is a separate feature and is not included here.

## Verification

`pc_fusion` tests the planner, selected prefixes, duplicates, failed
combinations, both rankings, equip order/stacking/reset, terrain and clamps.
`pc_fusion_rules` exercises packed table bytes (including odd groups), added
cards and rule overrides, compares all 320,400 unordered pairs over its
800-card fixture through gameplay and preview, and checks that preview emits
no gameplay events. Run them with:

```sh
cmake -S . -B tmp/tests -DMEMORIES_SANITIZERS=ON
cmake --build tmp/tests -j
ctest --test-dir tmp/tests --output-on-failure
```

With the user's disc in `game/` and the Linux SDL game built,
`python3 tools/pc/test_fusion_helper.py` runs a real duel, picks and summons
both a retail fusion and an added mod card, checks visibility and unchanged
card/RNG state, and saves window screenshots under
`tmp/pc/fusion-helper-smoke/`. It uses SDL's offscreen driver by default.
