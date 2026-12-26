/* The checkpoints of a player's replay in play (replay_seek.h). */
#define _POSIX_C_SOURCE 200809L /* clock_gettime, under -std=c11 on glibc (log.c does the same) */
#include "pc/compat/fs.h"   /* the start state's path is UTF-8 (ReplaySeek_AddStart) */
#include "replay_seek.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MIB (1024u * 1024u)

static unsigned every;                    /* VBlanks between two checkpoints; 0: none */
static size_t budget_bytes;               /* 0: the default (default_budget) */

static StatePages *store;
static ReplayCheckpoint *list;
static unsigned char *alive;              /* the thinning's flags, as long as the list: no allocation when memory has run out */
static size_t count, room;
static int holding;                 /* one is due and held back (ReplaySeek_Held), */
static unsigned held_from;          /* ...since this VBlank */
static int have_last;                     /* a checkpoint was kept, or left out, at last_index */
static unsigned last_index;
static unsigned taken, thinned, skipped;
static int over_told, reported;
static unsigned *times;                   /* what each checkpoint took on the game's thread, for the report */
static size_t times_count, times_room;
static uint8_t *assembled;                /* a checkpoint put together whole for a load (ReplaySeek_Image) */
static size_t assembled_room;

static size_t default_budget(void)
{
#ifdef __ANDROID__
    return (size_t)64 * MIB;
#else
    return sizeof(void *) == 4 ? (size_t)128 * MIB : (size_t)256 * MIB;
#endif
}

static int number(const char *text, unsigned long maximum, unsigned long *value)
{
    char *end;
    if (!text || !*text) return 1;
    if (*text == '-' || *text == '+') return -1;
    *value = strtoul(text, &end, 10);
    if (*end || *value > maximum) return -1;
    return 0;
}

void ReplaySeek_Configure(const char *every_text, const char *megabytes_text)
{
    unsigned long value;
    int bad;
    every = REPLAY_SEEK_EVERY_DEFAULT;
    budget_bytes = 0;
    bad = number(every_text, 1000000ul, &value);
    if (bad < 0) {
        every = 0;
        fprintf(stderr, "memories-pc: replay: MEMORIES_REPLAY_CHECKPOINT_EVERY=%.20s is not a number (0 to 1000000 VBlanks): "
                        "no checkpoints\n", every_text);
    } else if (!bad) {
        every = (unsigned)value;
    }
    /* Up to 1 TiB of megabytes would not fit a 32-bit size_t: the most a build can count is what size_t holds. */
    bad = number(megabytes_text, (size_t)-1 / MIB < 1000000ul ? (size_t)-1 / MIB : 1000000ul, &value);
    if (bad < 0 || (!bad && !value)) {
        fprintf(stderr, "memories-pc: replay: MEMORIES_REPLAY_CHECKPOINT_MB=%.20s is not a number of megabytes (1 to %lu): %lu "
                        "MiB\n", megabytes_text, (unsigned long)((size_t)-1 / MIB < 1000000ul ? (size_t)-1 / MIB : 1000000ul),
                (unsigned long)(default_budget() / MIB));
    } else if (!bad) {
        budget_bytes = (size_t)value * MIB;
    }
}

unsigned ReplaySeek_Every(void) { return every; }
size_t ReplaySeek_Budget(void) { return budget_bytes ? budget_bytes : default_budget(); }

int ReplaySeek_Due(unsigned index)
{
    if (!every) return 0;
    if (!have_last) return 1;
    /* A seek went back: the newest stays the newest until the play is past it (an append here would put a checkpoint
     * after newer ones). */
    if (index < last_index) return 0;
    return index - last_index >= every;
}

int ReplaySeek_Held(unsigned index, int works)
{
    if (!works) return holding = 0;
    if (!holding) holding = 1, held_from = index;
    return index - held_from < REPLAY_SEEK_HOLDS * every;
}

/* The thinning. */

size_t ReplaySeek_ThinPass(const unsigned char *alive, size_t total, size_t *victims)
{
    size_t live = 0, position = 0, found = 0, slot;
    for (slot = 0; slot < total; slot++) live += alive[slot] != 0;
    for (slot = 0; slot < total && position < live / 2; slot++) {
        if (!alive[slot]) continue;
        if (position & 1) victims[found++] = slot;
        position++;
    }
    return found;
}

size_t ReplaySeek_Thin(unsigned char *alive, size_t total, size_t budget, const ReplaySeekThinOps *ops, void *context)
{
    size_t dropped = 0;
    size_t *victims = malloc((total ? total : 1) * sizeof(*victims));
    while (ops->unique(context) > budget) {
        size_t found = victims ? ReplaySeek_ThinPass(alive, total, victims) : 0, i, live = 0, slot;
        if (!found) {
            /* The older half has no second checkpoint (three or four are kept, or no room for the list of a pass):
             * the second one goes, the first and the newest stay. */
            for (slot = 0; slot < total; slot++) live += alive[slot] != 0;
            if (live < 3) break;
            for (slot = 0, i = 0; slot < total; slot++) {
                if (!alive[slot]) continue;
                if (i++ == 1) break;
            }
            if (!victims) {
                alive[slot] = 0;
                ops->drop(context, slot);
                dropped++;
                continue;
            }
            victims[0] = slot;
            found = 1;
        }
        for (i = 0; i < found && ops->unique(context) > budget; i++) {
            alive[victims[i]] = 0;
            ops->drop(context, victims[i]);
            dropped++;
        }
    }
    free(victims);
    return dropped;
}

/* What the budget counts: the pages, and the bytes of the play's files the checkpoints keep (each file once). */
static size_t store_unique(void *context)
{
    (void)context;
    return (store ? StatePages_UniqueBytes(store) : 0) + ReplayFolders_Bytes();
}

static void store_drop(void *context, size_t slot)
{
    (void)context;
    StatePages_Release(store, list[slot].image);
    list[slot].image = NULL;
    ReplayFolders_Release(list[slot].files);
    list[slot].files = NULL;
}

/* Thin the kept checkpoints to `limit` unique bytes, and close the gaps in the list. How many were dropped: 0 when
 * fewer than three are kept (the first and the newest stay) or the list was never grown. */
static size_t thin_store(size_t limit)
{
    static const ReplaySeekThinOps ops = {store_unique, store_drop};
    size_t dropped, slot, kept = 0;
    if (count < 3 || !alive) return 0;
    memset(alive, 1, count);
    dropped = ReplaySeek_Thin(alive, count, limit, &ops, NULL);
    for (slot = 0; slot < count; slot++) {
        if (!alive[slot]) continue;
        if (kept != slot) list[kept] = list[slot];
        kept++;
    }
    count = kept;
    thinned += (unsigned)dropped;
    return dropped;
}

/* Room in the list (and its flags) for one more. 0 when it cannot grow. */
static int grow_list(void)
{
    const size_t wanted = room ? room * 2 : 64;
    ReplayCheckpoint *grown;
    unsigned char *flags;
    if (count < room) return 1;
    if (!(grown = realloc(list, wanted * sizeof(*list)))) return 0;
    list = grown;
    if (!(flags = realloc(alive, wanted))) return 0;   /* the list is longer, the room is not yet: tried again next time */
    alive = flags;
    room = wanted;
    return 1;
}

static void note_time(unsigned time_us)
{
    if (times_count == times_room) {
        size_t wanted = times_room ? times_room * 2 : 64;
        unsigned *grown = realloc(times, wanted * sizeof(*times));
        if (!grown) return;
        times = grown;
        times_room = wanted;
    }
    times[times_count++] = time_us;
}

static unsigned long long microseconds(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (unsigned long long)now.tv_sec * 1000000ull + (unsigned long long)now.tv_nsec / 1000u;
}

void ReplaySeek_LeftOut(const ReplayCheckpointInfo *info, const char *why)
{
    have_last = 1;
    last_index = info->index;
    holding = 0;
    skipped++;
    fprintf(stderr, "memories-pc: replay: the checkpoint at VBlank %u frame %u was left out: %s (%llu kept, %llu unique bytes)\n",
            info->index, info->frame, why, (unsigned long long)count, (unsigned long long)ReplaySeek_UniqueBytes());
}

int ReplaySeek_Add(const uint8_t *data, size_t size, const ReplayCheckpointInfo *info, const ReplayCursors *cursors,
                   ReplayFolders *files)
{
    StateImage *image = NULL;
    const unsigned long long began = microseconds();
    have_last = 1;     /* kept or left out, the next is due `every` VBlanks on */
    last_index = info->index;
    holding = 0;
    if (!store) store = StatePages_Create();
    /* Room in the list first: when it cannot grow, thinning to half makes some, as it does for the pages below. */
    if (store && (grow_list() || thin_store(store_unique(NULL) / 2))) {
        image = StatePages_Add(store, data, size, count ? list[count - 1].image : NULL);
        if (!image && thin_store(store_unique(NULL) / 2)) {
            image = StatePages_Add(store, data, size, count ? list[count - 1].image : NULL);
        }
    }
    if (!image) {
        ReplayFolders_Release(files);
        ReplaySeek_LeftOut(info, "out of memory");
        return -1;
    }
    list[count].info = *info;
    list[count].image = image;
    list[count].bad = 0;
    list[count].cursors = *cursors;
    list[count].files = files;
    count++;
    taken++;
    if (ReplaySeek_UniqueBytes() > ReplaySeek_Budget()) {
        thin_store(ReplaySeek_Budget());
        if (ReplaySeek_UniqueBytes() > ReplaySeek_Budget() && !over_told) {
            over_told = 1;
            fprintf(stderr, "memories-pc: replay: the checkpoints hold %llu bytes, over their budget of %llu: %s\n",
                    (unsigned long long)ReplaySeek_UniqueBytes(), (unsigned long long)ReplaySeek_Budget(),
                    count < 2 ? "the only one is kept" : "the first and the newest are kept");
        }
    }
    list[count - 1].info.time_us += (unsigned)(microseconds() - began);
    note_time(list[count - 1].info.time_us);
    return 0;
}

int ReplaySeek_AddStart(const char *path, const ReplayCheckpointInfo *info, const ReplayCursors *cursors, ReplayFolders *files)
{
    FILE *file = path && *path ? fopen(path, "rb") : NULL;
    uint8_t *data = NULL;
    long length = -1;
    int result = -1;
    ReplayCheckpointInfo start = *info;
    if (file && !fseek(file, 0, SEEK_END) && (length = ftell(file)) >= 16 && !fseek(file, 0, SEEK_SET) &&
        (data = malloc((size_t)length)) != NULL && fread(data, 1, (size_t)length, file) == (size_t)length) {
        start.start = 1;
        result = ReplaySeek_Add(data, (size_t)length, &start, cursors, files);
    } else {
        ReplayFolders_Release(files);
        fprintf(stderr, "memories-pc: replay: the start state %s could not be read for the checkpoints: a jump back before the "
                        "first checkpoint is refused\n", path ? path : "(none)");
    }
    if (file) fclose(file);
    free(data);
    return result;
}

size_t ReplaySeek_FirstAfter(const void *events, size_t total, size_t stride, unsigned index)
{
    const unsigned char *bytes = events;
    size_t low = 0, high = total;
    while (low < high) {
        const size_t middle = low + (high - low) / 2;
        uint32_t at;
        memcpy(&at, bytes + middle * stride, sizeof(at));
        if (at <= index) low = middle + 1;
        else high = middle;
    }
    return low;
}

int ReplaySeek_Pick(const ReplayCheckpoint *checkpoints, size_t total, unsigned interval, unsigned target, unsigned frame,
                    unsigned index, size_t *slot)
{
    size_t i, best = total;
    for (i = total; i-- > 0;) {
        if (checkpoints[i].bad) continue;
        if (checkpoints[i].info.start || checkpoints[i].info.frame < target) {
            best = i;
            break;
        }
    }
    if (target >= frame) {
        /* Ahead (or here): a load only when it skips at least one interval of running. */
        if (best < total && !checkpoints[best].info.start && checkpoints[best].info.index >= index &&
            checkpoints[best].info.index - index >= interval && checkpoints[best].info.frame > frame) {
            *slot = best;
            return REPLAY_SEEK_LOAD;
        }
        return REPLAY_SEEK_HERE;
    }
    if (best == total) return REPLAY_SEEK_NONE;
    *slot = best;
    return REPLAY_SEEK_LOAD;
}

int ReplaySeek_Source(unsigned target, unsigned frame, unsigned index, size_t *slot)
{
    return ReplaySeek_Pick(list, count, every, target, frame, index, slot);
}

int ReplaySeek_Image(size_t slot, const uint8_t **data, size_t *size, unsigned *assemble_us)
{
    const unsigned long long began = microseconds();
    size_t got;
    if (slot >= count || !list[slot].image) return -1;
    got = StatePages_AssembleInto(list[slot].image, &assembled, &assembled_room);
    if (assemble_us) *assemble_us = (unsigned)(microseconds() - began);
    if (!got) return -1;
    *data = assembled;
    *size = got;
    holding = 0; /* it is to be loaded: what is under way there is another matter */
    return 0;
}

size_t ReplaySeek_Count(void) { return count; }
size_t ReplaySeek_UniqueBytes(void) { return store_unique(NULL); }

int ReplaySeek_Newest(unsigned *frame, unsigned *index)
{
    if (!count) return 0;
    if (frame) *frame = list[count - 1].info.frame;
    if (index) *index = list[count - 1].info.index;
    return 1;
}

const ReplayCheckpoint *ReplaySeek_At(size_t i) { return i < count ? &list[i] : NULL; }

void ReplaySeek_Counts(unsigned *taken_out, unsigned *thinned_out, unsigned *skipped_out)
{
    if (taken_out) *taken_out = taken;
    if (thinned_out) *thinned_out = thinned;
    if (skipped_out) *skipped_out = skipped;
}

static int compare_times(const void *a, const void *b)
{
    const unsigned x = *(const unsigned *)a, y = *(const unsigned *)b;
    return x < y ? -1 : x > y;
}

void ReplaySeek_Report(void)
{
    unsigned median = 0, longest = 0;
    if (!every || reported || !(taken || skipped)) return;
    reported = 1;
    if (times_count) {
        qsort(times, times_count, sizeof(*times), compare_times);
        median = times[times_count / 2];
        longest = times[times_count - 1];
    }
    fprintf(stderr, "memories-pc: replay: checkpoints: %llu kept of %u taken (%u thinned, %u left out), the first at VBlank %u and the "
                    "newest at VBlank %u, %.1f MiB unique of %.0f MiB, every %u VBlanks; on the game's thread %.2f ms median, "
                    "%.2f ms longest\n", (unsigned long long)count, taken, thinned, skipped, count ? list[0].info.index : 0u,
            count ? list[count - 1].info.index : 0u, (double)ReplaySeek_UniqueBytes() / MIB, (double)ReplaySeek_Budget() / MIB,
            every, median / 1000.0, longest / 1000.0);
}

void ReplaySeek_Free(void)
{
    size_t slot;
    for (slot = 0; slot < count; slot++) {
        StatePages_Release(store, list[slot].image);
        ReplayFolders_Release(list[slot].files);
    }
    StatePages_Destroy(store);
    free(list);
    free(alive);
    free(times);
    free(assembled);
    assembled = NULL;
    assembled_room = 0;
    store = NULL;
    list = NULL;
    alive = NULL;
    times = NULL;
    count = room = times_count = times_room = 0;
    have_last = over_told = reported = 0;
    last_index = taken = thinned = skipped = 0;
    holding = 0;
}

/* The play's clock (replay_seek.h): grown by half again each time, so the H lines of an hour of play (about 216,000) are a
 * few dozen reallocations. */
static uint32_t (*clock_pairs)[2];
static unsigned clock_count, clock_room;

int ReplaySeek_ClockAdd(uint32_t vblank, uint32_t frame)
{
    if (clock_count == clock_room) {
        unsigned grown = clock_room ? clock_room + clock_room / 2 : 4096u;
        uint32_t (*more)[2] = grown > clock_room ? realloc(clock_pairs, (size_t)grown * sizeof(*clock_pairs)) : NULL;
        if (!more) {
            ReplaySeek_ClockFree();
            return -1;
        }
        clock_pairs = more;
        clock_room = grown;
    }
    clock_pairs[clock_count][0] = vblank;
    clock_pairs[clock_count][1] = frame;
    clock_count++;
    return 0;
}

const uint32_t (*ReplaySeek_Clock(unsigned *count_out))[2]
{
    *count_out = clock_count;
    return clock_count ? (const uint32_t (*)[2])clock_pairs : NULL;
}

void ReplaySeek_ClockFree(void)
{
    free(clock_pairs);
    clock_pairs = NULL;
    clock_count = clock_room = 0;
}
