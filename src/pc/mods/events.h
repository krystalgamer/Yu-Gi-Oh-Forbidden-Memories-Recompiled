#ifndef MEMORIES_MOD_EVENTS_H
#define MEMORIES_MOD_EVENTS_H
#include "modapi.h"
/* The moments only scripts hear of (yfm.on, lua_yfm.c), numbered after mod_types.h's: no C mod sees these numbers, so
 * they are no part of its API. */
enum {
    MODS_EVENT_DROP = MEMORIES_EVENT_COUNT, /* a the pool a won card is rolled from, 1 to 3; result the card */
    MODS_EVENT_TURN,                        /* a the side whose turn begins */
    MODS_EVENT_COUNT
};
int Mods_Subscribe(int owner, unsigned event, int priority, MemoriesModCallback callback);
/* The same for the port's own code on the mod's behalf (its script's handlers, mods.c), which gets `context` too. */
typedef void (*ModsContextCallback)(void *context, MemoriesModEvent *event);
int Mods_SubscribeWith(int owner, unsigned event, int priority, ModsContextCallback callback, void *context);
void Mods_Unsubscribe(int owner, int token);
void Mods_ClearHooks(int owner);
int Mods_RegisterState(int owner, void *data, size_t size, unsigned version);
/* What mods share with each other (host->provide/find). */
int Mods_Provide(int owner, const char *name, void *pointer);
void *Mods_Find(const char *qualified);
int Mods_HasState(int owner);
/* The state `data` of a mod is no more; another that it registered stays. */
void Mods_DropState(int owner, const void *data);
void Mods_UnsubscribeWith(int owner, ModsContextCallback callback);
void Mods_VisitState(void (*visit)(int owner, void *data, size_t size, unsigned version, void *context), void *context);
/* A card's effect starts in two calls some frames apart (EFFECT with b 0, then 1), and a script answers once for both:
 * whether the first one was left out, 1 or 0; -1 not known (a save state from before they held it). */
void Mods_LeaveEffectOut(int left_out);
int Mods_EffectLeftOut(void);
/* That and the card, for a save state. */
void *Mods_EffectState(unsigned *size);
/* While on, a FUSION or EQUIP dispatched is a question (the fusion helper's:
 * what would these two cards make?): the before callbacks answer it, and no
 * after callback hears of it, as nothing was done. */
void Mods_Asking(int on);
/* Another number each time a subscription comes or goes or a mod's option is
 * changed: for an answer kept from the mods (fusion_helper.c). */
unsigned Mods_EventsGeneration(void);
/* Any applied mod observes or replaces this gameplay event. */
int Mods_HasSubscribers(unsigned event);
/* Subscription `index` (from 0) of any mod: 0 past the last, else 1 with its
 * mod and event (the Mods window's overlaps). */
int Mods_SubscriptionAt(int index, int *owner, unsigned *event);
#endif
