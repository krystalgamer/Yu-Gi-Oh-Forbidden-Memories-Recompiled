#ifndef MEMORIES_PC_LUA_VIEW_H
#define MEMORIES_PC_LUA_VIEW_H

/* What a script reads of the game: yfm.cards and yfm.duel (lua_yfm.c). The game's side is src/pc/cards/lua_view.c; mods.c only
 * hands it on, as it links in tests that have neither cards nor a duel. */

/* `kind` is "monster", "magic", "trap", "ritual" or "equip". */
typedef struct MemoriesLuaCard {
    char name[96];
    int attack, defense, level, type, attribute, stars[2];
    const char *kind;
} MemoriesLuaCard;

/* `id` 0: no card in the place. ATK and DEF as the duel counts them now, with equips, the field and effects. */
typedef struct MemoriesLuaDuelCard {
    int id, attack, defense, face_down, defending, used;
} MemoriesLuaDuelCard;

typedef struct MemoriesLuaDuelSide {
    int life, deck; /* cards left to draw */
    MemoriesLuaDuelCard hand[5], monsters[5], spells[5];
} MemoriesLuaDuelSide;

typedef struct MemoriesLuaDuel {
    int turn, field, opponent; /* a duelist's number, 0 for a second player */
    MemoriesLuaDuelSide sides[2]; /* the player's, the opponent's */
} MemoriesLuaDuel;

typedef struct MemoriesLuaDuelist {
    char name[96];
    int base, wins, losses; /* `base` the disc's one it is made from */
    int sight; /* whether its AI may read the player's face-down cards */
} MemoriesLuaDuelist;

/* What a script may do to a duel (yfm.act); `side` whose it is, or whose life; `place` 0 to 4 in the monster zones. */
enum { MEMORIES_ACT_HEAL, MEMORIES_ACT_DAMAGE, MEMORIES_ACT_BOOST, MEMORIES_ACT_DESTROY, MEMORIES_ACT_MAGIC, MEMORIES_ACT_FIELD };
typedef struct MemoriesLuaAct {
    int what, side, place, number, defense; /* the amount, the ATK, the card or the field; a boost's DEF */
} MemoriesLuaAct;

typedef struct MemoriesLuaView {
    int (*card_count)(void);
    int (*card)(int id, MemoriesLuaCard *out);  /* 0: there is no such card */
    int (*card_find)(const char *name);         /* -1: none */
    int (*duel)(MemoriesLuaDuel *out);          /* 0: no duel is on */
    int (*duelist_count)(void);
    int (*duelist)(int id, MemoriesLuaDuelist *out); /* 0: there is no such duelist */
    int (*duelist_find)(const char *name);           /* below 1: none */
    int (*act)(const MemoriesLuaAct *act);      /* 1 taken, 0 not now, -1 no such card or field */
    int (*side)(void);                          /* whose card's effect is starting */
    /* The weights of card 1 to card *count in a duelist's pool: 0 the deck's, 1 to 3 the drops'. NULL for no such duelist.
     * Good until the next call. */
    const unsigned short *(*pool)(int duelist, int pool, int *count);
} MemoriesLuaView;

/* NULL until the cards are there (they are built after the scripts are read); mods.c. */
void MemoriesLuaView_Set(const MemoriesLuaView *view);
/* The game's own; src/pc/cards/lua_view.c. */
void MemoriesLuaView_Install(void);

#endif
