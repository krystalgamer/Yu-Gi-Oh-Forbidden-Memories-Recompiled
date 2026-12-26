/* Managed callbacks are ordered by priority, then registration order. A
 * snapshot makes subscribing/unsubscribing during dispatch well-defined. */
#include "events.h"
#include "../../types.h"
#include "mods.h"
#include "hooks.h"
#include <string.h>

typedef struct {
    int owner, token, priority;
    unsigned event;
    MemoriesModCallback callback; /* or, NULL, the next with its context */
    ModsContextCallback with;
    void *context;
} Hook;
typedef struct {
    void *data;
    size_t size;
    unsigned version;
} State;
/* Input can arrive from VBlank: dispatch must never allocate. Distinct event
 * kinds have separate snapshots; same-kind recursion is explicitly bypassed. */
#define HOOK_LIMIT 4096
static Hook hooks[HOOK_LIMIT], snapshots[MODS_EVENT_COUNT][HOOK_LIMIT];
static int count, serial;
static unsigned generation;
unsigned Mods_EventsGeneration(void) { return generation; }
static volatile int mutating;
static State states[MODS_MAX];
static unsigned dispatching;
void (*Mods_ModelsForget)(void); /* mods.h */
void (*Mods_ModelsReturned)(int mod);
static int calls[MODS_MAX];
void Mods_CallBegins(int mod) { calls[mod]++; }
void Mods_CallEnds(int mod)
{
    if (calls[mod] > 0) calls[mod]--;
    if (Mods_ModelsReturned) Mods_ModelsReturned(mod);
}
int Mods_CallsUnderWay(int mod) { return mod >= 0 && mod < MODS_MAX ? calls[mod] : 0; }
void Mods_CallsForgotten(void) { memset(calls, 0, sizeof(calls)); }
#define PROVIDED_MAX 1024
static struct { int owner; char name[64]; void *pointer; } provided[PROVIDED_MAX];
static int provided_count;

static int subscribe(int owner, unsigned event, int priority, MemoriesModCallback callback, ModsContextCallback with,
                     void *context)
{
    int i;
    Hook hook;
    if (owner < 0 || owner >= Mods_Count() || (!callback && !with) || event >= MODS_EVENT_COUNT || serial == 0x7fffffff)
        return 0;
    if (count == HOOK_LIMIT)
        return 0;
    mutating = 1;
    hook.owner = owner;
    hook.event = event;
    hook.priority = priority;
    hook.callback = callback;
    hook.with = with;
    hook.context = context;
    hook.token = ++serial;
    for (i = count; i > 0 && hooks[i - 1].priority < priority; i--)
        hooks[i] = hooks[i - 1];
    hooks[i] = hook;
    count++;
    generation++;
    __asm__ volatile("" ::: "memory");
    mutating = 0;
    return hook.token;
}
int Mods_Subscribe(int owner, unsigned event, int priority, MemoriesModCallback callback)
{
    if (event >= MEMORIES_EVENT_COUNT) return 0; /* a script's only (events.h) */
    return subscribe(owner, event, priority, callback, NULL, NULL);
}
int Mods_SubscribeWith(int owner, unsigned event, int priority, ModsContextCallback callback, void *context)
{
    return subscribe(owner, event, priority, NULL, callback, context);
}
void Mods_Unsubscribe(int owner, int token)
{
    int i;
    for (i = 0; i < count; i++)
        if (hooks[i].owner == owner && hooks[i].token == token) {
            mutating = 1;
            generation++;
            memmove(hooks + i, hooks + i + 1, (size_t)(--count - i) * sizeof(*hooks));
            __asm__ volatile("" ::: "memory");
            mutating = 0;
            return;
        }
}
void Mods_ClearHooks(int owner)
{
    int i;
    for (i = count - 1; i >= 0; i--)
        if (hooks[i].owner == owner)
            Mods_Unsubscribe(owner, hooks[i].token);
    Hooks_Clear(owner);
    memset(&states[owner], 0, sizeof(states[owner]));
    for (i = provided_count - 1; i >= 0; i--)
        if (provided[i].owner == owner)
            provided[i] = provided[--provided_count];
}
int Mods_Provide(int owner, const char *name, void *pointer)
{
    int i;
    if (owner < 0 || owner >= Mods_Count() || !Mods_SettingKeyValid(name) || strlen(name) >= sizeof(provided[0].name))
        return 0;
    for (i = 0; i < provided_count; i++)
        if (provided[i].owner == owner && !strcmp(provided[i].name, name)) {
            provided[i].pointer = pointer;
            return 1;
        }
    if (provided_count == PROVIDED_MAX)
        return 0;
    provided[provided_count].owner = owner;
    strcpy(provided[provided_count].name, name);
    provided[provided_count++].pointer = pointer;
    return 1;
}
void *Mods_Find(const char *qualified)
{
    const char *colon = qualified ? strchr(qualified, ':') : NULL;
    int i;
    if (!colon)
        return NULL;
    for (i = 0; i < provided_count; i++) {
        const char *id = Mods_Id(provided[i].owner);
        if (strlen(id) == (size_t)(colon - qualified) && !strncmp(id, qualified, (size_t)(colon - qualified)) &&
            !strcmp(provided[i].name, colon + 1))
            return provided[i].pointer;
    }
    return NULL;
}
int Mods_RegisterState(int owner, void *data, size_t size, unsigned version)
{
    if (owner < 0 || owner >= Mods_Count() || !data || !size || size > (1u << 20))
        return 0;
    states[owner].data = data;
    states[owner].size = size;
    states[owner].version = version;
    return 1;
}
int Mods_HasState(int owner)
{
    return owner >= 0 && owner < MODS_MAX && states[owner].data != NULL;
}
void Mods_DropState(int owner, const void *data)
{
    if (data && states[owner].data == data) memset(&states[owner], 0, sizeof(states[owner]));
}
void Mods_UnsubscribeWith(int owner, ModsContextCallback callback)
{
    int i;
    for (i = count - 1; i >= 0; i--)
        if (hooks[i].owner == owner && hooks[i].with == callback) Mods_Unsubscribe(owner, hooks[i].token);
}
void Mods_VisitState(void (*visit)(int, void *, size_t, unsigned, void *), void *context)
{
    int i;
    for (i = 0; i < Mods_Count(); i++)
        if (Mods_Active(i) && states[i].data)
            visit(i, states[i].data, states[i].size, states[i].version, context);
}
static int asking;
void Mods_Asking(int on) { asking = on; }
static struct { int card, left_out; } effect; /* the card as the game gave it: a mod may have made it another since */
void Mods_LeaveEffectOut(int left_out) { effect.left_out = left_out; }
int Mods_EffectLeftOut(void) { return effect.left_out; }
void *Mods_EffectState(unsigned *size) { *size = sizeof(effect); return &effect; }

/* The start of a card's effect: 1 when it is the second call of one whose first a script left out, done with then. */
static int effect_starts(MemoriesModEvent *event)
{
    const int left_out = effect.left_out;
    if (event->type != MEMORIES_EVENT_EFFECT || event->phase != MEMORIES_BEFORE || event->c) return 0;
    if (!event->b) effect.card = event->a, effect.left_out = 0;
    else if (left_out >= 0) effect.left_out = 0; /* not known: the scripts are asked, and look at it */
    return event->b && left_out > 0 && effect.card == event->a;
}

void Mods_Dispatch(MemoriesModEvent *event)
{
    Hook *snapshot;
    int i, n = count;
    unsigned bit;
    if (event && event->type == MEMORIES_EVENT_SETTINGS)
        generation++; /* a mod may answer otherwise with its option changed */
    if (event && effect_starts(event)) {
        event->handled = 1;
        return;
    }
    if (!event || event->type >= MODS_EVENT_COUNT || !n || mutating)
        return;
    if (asking && event->phase == MEMORIES_AFTER &&
        (event->type == MEMORIES_EVENT_FUSION || event->type == MEMORIES_EVENT_EQUIP))
        return; /* nothing was done: a question has no after */
    bit = 1u << event->type;
    if (dispatching & bit)
        return; /* Calling the original from a replacement cannot recurse. */
    snapshot = snapshots[event->type];
    memcpy(snapshot, hooks, (size_t)n * sizeof(*snapshot));
    dispatching |= bit;
    for (i = 0; i < n; i++)
        if (snapshot[i].event == event->type && Mods_Active(snapshot[i].owner)) {
            int j;
            MemoriesModEvent before = *event;
            for (j = 0; j < count; j++)
                if (hooks[j].token == snapshot[i].token)
                    break;
            if (j == count)
                continue;
            Mods_CallBegins(snapshot[i].owner);
            if (snapshot[i].callback) snapshot[i].callback(event);
            else snapshot[i].with(snapshot[i].context, event);
            Mods_CallEnds(snapshot[i].owner);
            event->type = before.type;
            event->phase = before.phase;
            if (before.phase == MEMORIES_AFTER)
                *event = before; /* after hooks observe */
            if (event->handled && event->phase == MEMORIES_BEFORE)
                break; /* first replacement wins */
        }
    dispatching &= ~bit;
}
int Mods_Notify(unsigned type, int a, int b, int c)
{
    MemoriesModEvent event = {type, MEMORIES_BEFORE, a, b, c, 0, 0};
    Mods_Dispatch(&event);
    return event.handled;
}

int Mods_RollDrop(int pool, int (*roll)(int), int (*valid)(int))
{
    MemoriesModEvent event = {MODS_EVENT_DROP, MEMORIES_BEFORE, pool + 1, 0, 0, 0, 0};
    Mods_Dispatch(&event);
    if (event.a < 1 || event.a > 3) event.a = pool + 1;
    if (!event.handled || !valid(event.result)) event.result = roll(event.a - 1);
    event.phase = MEMORIES_AFTER;
    Mods_Dispatch(&event);
    return event.result;
}
void Mods_TurnBegan(int side)
{
    MemoriesModEvent event = {MODS_EVENT_TURN, MEMORIES_BEFORE, side, 0, 0, 0, 0};
    Mods_Dispatch(&event);
    event.phase = MEMORIES_AFTER;
    Mods_Dispatch(&event);
}

int Mods_DamageLife(int side, int life, int damage, int kind)
{
    MemoriesModEvent event = {MEMORIES_EVENT_DAMAGE, MEMORIES_BEFORE, side, damage, kind, life, 0};
    Mods_Dispatch(&event);
    if (!event.handled) {
        int amount = event.b < 0 ? 0 : event.b;
        event.result = amount > life ? 0 : life - amount;
    }
    if (event.result < 0)
        event.result = 0;
    /* Life points are an unsigned halfword on the PC (LP16, types.h). */
    if (event.result > 65535)
        event.result = 65535;
    event.phase = MEMORIES_AFTER;
    Mods_Dispatch(&event);
    return event.result;
}

/* End-of-duel StarChip award (DuelScene_UpdateResultRewards). Before hooks may edit a or
 * handle to skip; after sees result as the amount actually credited. */
int Mods_AwardStarchips(unsigned *balance, int prize)
{
    MemoriesModEvent event = {MEMORIES_EVENT_STARCHIP, MEMORIES_BEFORE, prize, 0, 0, 0, 0};
    unsigned before;

    if (!balance)
        return 0;
    before = *balance;
    Mods_Dispatch(&event);
    if (!event.handled) {
        unsigned long long total;

        if (event.a < 0)
            event.a = 0;
        total = (unsigned long long)*balance + (unsigned long long)event.a;
        /* 999999, or a mod's "limits" (pc/cards/tables.h). A prize never
           takes starchips away: a balance a mod let past the cap, played
           without it (or with a lower one), stays, as the chest's count does. */
        unsigned long long cap = (unsigned long long)Mods_Limit("starchips", 999999);
        if (cap < *balance)
            cap = *balance;
        *balance = total > cap ? (unsigned)cap : (unsigned)total;
    }
    event.result = (int)(*balance - before);
    event.phase = MEMORIES_AFTER;
    Mods_Dispatch(&event);
    return (int)*balance;
}

int Mods_SubscriptionAt(int index, int *owner, unsigned *event)
{
    if (index < 0 || index >= count) return 0;
    *owner = hooks[index].owner;
    *event = hooks[index].event;
    return 1;
}
int Mods_HasSubscribers(unsigned event)
{
    int i;
    for (i = 0; i < count; i++)
        if (hooks[i].event == event && Mods_Active(hooks[i].owner)) return 1;
    return 0;
}
