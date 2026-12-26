#ifndef MEMORIES_PC_MODELS_MODEL_HANDLES_H
#define MEMORIES_PC_MODELS_MODEL_HANDLES_H
/* Who holds which entry of a fixed pool (model_service.c's models and
 * pictures). A handle is a small number, `first` + the entry's place, and
 * belongs to the owner that took it: with another owner's number, or with a
 * handle given back, every call here answers as for no entry at all. Nothing
 * of the game is in here, so it is tested on any host
 * (tests/pc/model_handles_test.c). */

#define MODEL_HANDLES_MOST 64

typedef struct {
    int first;   /* the handle of entry 0, more than 0 */
    int count;   /* entries, MODEL_HANDLES_MOST at most */
    int each;    /* the most one owner holds */
    short holder[MODEL_HANDLES_MOST]; /* 0 free, owner + 1, or -1: not usable */
} ModelHandles;

/* The first free entry for `owner`, or the one of handle `wanted` when that
 * is not 0; returns its handle, or 0: none free, not that one, or the owner
 * has its most. */
int ModelHandles_Take(ModelHandles *pool, int owner, int wanted);
/* The entry of `handle`, or -1 when `owner` does not hold it. */
int ModelHandles_Entry(const ModelHandles *pool, int owner, int handle);
/* Gives it back; the entry it was, or -1 as above. */
int ModelHandles_Release(ModelHandles *pool, int owner, int handle);
/* Entry `entry` is never handed out from now on (its place in memory is
 * someone else's). */
void ModelHandles_Refuse(ModelHandles *pool, int entry);
/* How many `owner` holds. */
int ModelHandles_Held(const ModelHandles *pool, int owner);

#endif
