#ifndef MEMORIES_PC_EDITOR_DATA_H
#define MEMORIES_PC_EDITOR_DATA_H
/* `yfm.cards`, `yfm.project` and `yfm.pools`: the game's data and the mods the
 * player edits, for the in-game editor's scripts only (editor_window.h).
 *
 *   yfm.cards.count                 the disc's cards: 722
 *   yfm.cards.disc(id)              {id, name, attack, defense, level, type, attribute, star1, star2} as the disc has
 *                                   it, whatever mods this run has; types, attributes and stars are numbers
 *   yfm.cards.on_screen             the card the game shows as the editor opens (1 to 722, a mod's card by its
 *                                   base), or nil for none (cards_on_screen.h)
 *   yfm.cards.on_screen_own         the card's own identity, when the screen holds a mod's card: its id above
 *                                   CARD_COUNT with one (cards.h Cards_Identity); nil else (cards_on_screen.h
 *                                   Cards_OnScreenId)
 *   yfm.cards.on_screen_duelist     the duelist the game shows as the editor opens (1 up: an opponent), or nil for
 *                                   none: the Free Duel screen's duelist under its cursor, or a duel's opponent, when
 *                                   no card is on screen (cards_on_screen.h Cards_OnScreenDuelist)
 *   yfm.cards.on_screen_duelist_own "mod-id:id" of the duelist on screen when a mod added it and gave it an id
 *                                   (duelists.h Duelists_OwnIdentity), or nil: the editor knows such a duelist
 *                                   by that, not by the game's number, which the installed mods settle
 *   yfm.cards.on_screen_place       the campaign map's place under the cursor (1 to 16, i.e. place + 1), or nil
 *                                   for none: when no element, pack, card or duelist is on screen
 *                                   (cards_on_screen.h Cards_OnScreenPlace)
 *   yfm.cards.edit_now              true when Platform_EditCard opened the editor, nil else (a one-shot flag)
 *   yfm.cards.game(card)            {attack =, defense =, level =} as the running game holds them, read from its
 *                                   own tables: `card` a disc card id (1..722) or a card identity
 *                                   (Cards_FindIdentity); nil when there is no such card
 *   yfm.cards.fusions(limit)        the disc's fusion rules, one {low, high, result} a pair, a pair's first record
 *                                   winning (disc_fusions.h)
 *   yfm.cards.equips(limit)          the disc's equip pairs, one {equip, monster}, an equip's first record being
 *                                   the one the game reads (disc_equips.h)
 *   yfm.project.list()              the mods in the player's own mods folder: {{id =, name =, folder =, on =, changed =, cards =}, ...}
 *                                   on: whether the mod with that id is active in this run (Mods_Count, Mods_Id, Mods_Active)
 *                                   changed: the mod.json's st_mtime (integer; 0 when stat fails)
 *                                   cards: whether it has any "cards"
 *   yfm.project.id_used(id)         whether a mod of this run, the player's or the game's own, has that id
 *   yfm.project.read(folder)        a mod's mod.json as tables and values, or nil and why
 *   yfm.project.save(folder, name, cards, drops, fusions, equips, rituals, duelists, info, passwords,
 *                    members, added, own)
 *                                   writes the cards into the mod's mod.json (mod_project.h), making the mod when there
 *                                   is none (`name` is then needed; nil keeps the one it has): `cards` is {[id] = {field = value}}, all the fields the mod is to have
 *                                   for each card named. `drops` (or nil) is {[opponent] = {pow = edit, bcd = edit, tec = edit}}:
 *                                   a pool's {[card id] = weight, replace = true|nil}, and an empty table takes the pool
 *                                   away. `fusions` (or nil) is {{with = {A, B}, result = C or nil}, {remove = C}, ...},
 *                                   `equips` (or nil) {{card = E, add = {cards}, remove = {cards}}, ...}, an entry with
 *                                   neither add nor remove taking the file's entry for E away. true, or nil and why.
 *                                   A second value on success: the written mod.json as yfm.project.read gives it
 *                                   (its "cards" is the list the writer wrote), or nil when it could not be read
 *                                   back -- the Save is done all the same
 *
 *   yfm.pools.count                 the disc's 39 opponents
 *   yfm.pools.names                 their disc names by id (1 to 39), as mods write them: "Simon Muran"
 *   yfm.pools.disc(opponent, pool)  the disc's pool ("pow", "bcd", "tec" or "deck") as {[card id] = weight}, no
 *                                   zeros, whatever mods this run has; nil when the disc cannot give it
 *
 *   yfm.project.play(folder)        turns the mod on and restarts the game with it. Does not return when it does; nil and
 *                                   why when it cannot
 *   yfm.project.apply(folder)       after a Save: shows the mod's changed card numbers in the running game, on
 *                                   the screen that is open too (cards_on_screen.h); true, or nil and why
 *
 * A folder is one name under the player's mods folder: letters, digits, "-"
 * and "_". Nothing outside it is ever read or written. */
#include "pc/third_party/lua/lua.h"

/* A lua_CFunction (MemoriesLua_Extend). */
int EditorData_Install(lua_State *L);
int EditorData_TakeEditNow(void);
void EditorData_SetEditNow(int on);
void EditorData_SetClickedUi(int element);
#endif
