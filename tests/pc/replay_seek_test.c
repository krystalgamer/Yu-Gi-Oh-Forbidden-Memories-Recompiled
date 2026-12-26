#define _POSIX_C_SOURCE 200809L /* mkdir and rmdir under -std=c11 on glibc */
#include "pc/compat/fs.h"
#include "pc/debug/replay_seek.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>   /* mkdir (fs.h's on Windows) */
#include <unistd.h>     /* rmdir */

/* The checkpoints of a replay in play (replay_seek.h): the thinning's order, which never drops the first or the
 * newest, the budget, the way out when the store runs out of memory, and the interval. The states are made up. */

/* The thinning with sizes made up: a checkpoint's size is the bytes it holds alone. */
typedef struct Fake {
    size_t size[64];
    unsigned char alive[64];
    size_t order[64], dropped;
} Fake;

static size_t fake_unique(void *context)
{
    Fake *fake = context;
    size_t total = 0, i;
    for (i = 0; i < 64; i++) total += fake->alive[i] ? fake->size[i] : 0;
    return total;
}

static void fake_drop(void *context, size_t slot)
{
    Fake *fake = context;
    fake->order[fake->dropped++] = slot;
}

static const ReplaySeekThinOps fake_ops = {fake_unique, fake_drop};

static void fake_make(Fake *fake, size_t count, size_t size)
{
    size_t i;
    memset(fake, 0, sizeof(*fake));
    for (i = 0; i < count; i++) {
        fake->size[i] = size;
        fake->alive[i] = 1;
    }
}

static size_t kept(const Fake *fake, size_t count)
{
    size_t i, found = 0;
    for (i = 0; i < count; i++) found += fake->alive[i] != 0;
    return found;
}

static void thinning_order(void)
{
    unsigned char alive[16];
    size_t victims[16], found, i;
    Fake fake;

    /* Twelve kept: the older half is the first six; every second, from the second one, goes: 1, 3, 5. */
    memset(alive, 1, sizeof(alive));
    found = ReplaySeek_ThinPass(alive, 12, victims);
    assert(found == 3 && victims[0] == 1 && victims[1] == 3 && victims[2] == 5);
    /* With some already gone, it is the kept ones that count: 0 1 . 3 . 5 6 7 8 9 (eight kept: the older four are
     * slots 0, 1, 3, 5, and the second and fourth of them go). */
    memset(alive, 0, sizeof(alive));
    alive[0] = alive[1] = alive[3] = alive[5] = alive[6] = alive[7] = alive[8] = alive[9] = 1;
    found = ReplaySeek_ThinPass(alive, 10, victims);
    assert(found == 2 && victims[0] == 1 && victims[1] == 5);
    /* One to three kept: no older half has a second one. Four: one. */
    for (i = 0; i <= 3; i++) {
        memset(alive, 0, sizeof(alive));
        memset(alive, 1, i);
        assert(ReplaySeek_ThinPass(alive, 8, victims) == 0);
    }
    memset(alive, 1, 4);
    found = ReplaySeek_ThinPass(alive, 4, victims);
    assert(found == 1 && victims[0] == 1);

    /* A budget that holds drops nothing. */
    fake_make(&fake, 12, 100);
    assert(ReplaySeek_Thin(fake.alive, 12, 1200, &fake_ops, &fake) == 0 && fake.dropped == 0);

    /* One over: the first drop is the oldest victim, and only it. */
    fake_make(&fake, 12, 100);
    assert(ReplaySeek_Thin(fake.alive, 12, 1100, &fake_ops, &fake) == 1);
    assert(fake.order[0] == 1 && kept(&fake, 12) == 11 && !fake.alive[1]);

    /* A pass runs to its end only as far as the budget needs, oldest first: 1, 3, 5, then the next pass on what is
     * left (0 2 4 6 7 8 9 10 11: nine kept, the older four 0 2 4 6, the second and fourth go: 2 and 6). */
    fake_make(&fake, 12, 100);
    assert(ReplaySeek_Thin(fake.alive, 12, 600, &fake_ops, &fake) == 6);
    /* The third pass: 0 4 7 8 9 10 11 has the older three, 0 4 7, and the second of them goes: 4. */
    assert(fake.order[0] == 1 && fake.order[1] == 3 && fake.order[2] == 5 && fake.order[3] == 2 && fake.order[4] == 6 &&
           fake.order[5] == 4);
    assert(fake.alive[0] && fake.alive[11]);

    /* A budget under one checkpoint: the first and the newest stay, and it ends. */
    fake_make(&fake, 20, 100);
    assert(ReplaySeek_Thin(fake.alive, 20, 50, &fake_ops, &fake) == 18);
    assert(kept(&fake, 20) == 2 && fake.alive[0] && fake.alive[19]);
    for (i = 0; i < fake.dropped; i++) assert(fake.order[i] != 0 && fake.order[i] != 19);
    /* Fewer than three can give nothing. */
    for (i = 0; i <= 2; i++) {
        fake_make(&fake, i, 100);
        assert(ReplaySeek_Thin(fake.alive, i, 0, &fake_ops, &fake) == 0 && kept(&fake, i) == i);
    }
    /* Three: the middle one goes. */
    fake_make(&fake, 3, 100);
    assert(ReplaySeek_Thin(fake.alive, 3, 0, &fake_ops, &fake) == 1 && fake.order[0] == 1);
    /* Sizes that are not equal: it stops as soon as the budget holds (the second one is the big one). */
    fake_make(&fake, 8, 10);
    fake.size[1] = 500;
    assert(ReplaySeek_Thin(fake.alive, 8, 200, &fake_ops, &fake) == 1 && fake.order[0] == 1);
}

/* An image the way a state file lays it out (state_io.h): 16 bytes of header, then chunks. */
typedef struct Builder {
    uint8_t *data;
    size_t used;
} Builder;

static void put(Builder *builder, const void *bytes, size_t size)
{
    builder->data = realloc(builder->data, builder->used + size + 1);
    assert(builder->data);
    memcpy(builder->data + builder->used, bytes, size);
    builder->used += size;
}

/* A state whose one chunk is `size` bytes of `seed`: another seed shares no page with it. */
static Builder make(size_t size, uint8_t seed)
{
    Builder builder = {NULL, 0};
    uint32_t words[2] = {3, 0x1234};
    char tag[16] = "memory";
    uint32_t length = (uint32_t)size;
    size_t i;
    uint8_t *payload = malloc(size + 1);
    assert(payload);
    for (i = 0; i < size; i++) payload[i] = (uint8_t)(seed * 31 + i * 7 + i / 251);
    put(&builder, "YFMSTATE", 8);
    put(&builder, words, 8);
    put(&builder, tag, 16);
    put(&builder, &length, 4);
    put(&builder, payload, size);
    free(payload);
    return builder;
}

static long live;
static long allowed = -1;   /* allocations left before they fail; -1 for all */
static int recycle;         /* a block given back makes room for another one */
static void *counting_allocate(size_t size)
{
    void *memory;
    if (allowed == 0) return NULL;
    if (allowed > 0) allowed--;
    memory = malloc(size);
    if (memory) live++;
    return memory;
}

static void counting_release(void *memory)
{
    if (memory) live--;
    if (memory && recycle && allowed >= 0) allowed++;
    free(memory);
}

static ReplayCheckpointInfo where(unsigned index)
{
    ReplayCheckpointInfo info;
    memset(&info, 0, sizeof(info));
    info.index = index;
    info.frame = index + 1;
    info.presented = index + 5;
    info.mode = 3;
    info.time_us = 1000 + index % 7;
    return info;
}

static ReplayFolders *add_files;   /* the listing the next add hands over (the_files) */

static int add(unsigned index, uint8_t seed, size_t size)
{
    Builder state = make(size, seed);
    ReplayCheckpointInfo info = where(index);
    ReplayCursors cursors;
    int result;
    memset(&cursors, 0, sizeof(cursors));
    cursors.script_at = index;
    cursors.action_at = index / 2;
    cursors.setting_count = 1;
    cursors.settings[0].id = 3;
    cursors.settings[0].value = (int)index;
    cursors.check_offset = (long)index * 10;
    result = ReplaySeek_Add(state.data, state.used, &info, &cursors, add_files);
    add_files = NULL;
    free(state.data);
    return result;
}

/* Every kept checkpoint under VBlank `below` comes back whole: added as add(60 * i, i + 1, size). What was dropped
 * and the failed add released only their own pages. */
static void kept_whole(unsigned below, size_t size)
{
    size_t i;
    for (i = 0; i < ReplaySeek_Count(); i++) {
        const ReplayCheckpoint *checkpoint = ReplaySeek_At(i);
        Builder expected;
        uint8_t *out;
        if (checkpoint->info.index >= below) continue;
        expected = make(size, (uint8_t)(checkpoint->info.index / 60 + 1));
        out = malloc(expected.used + 8);
        assert(out && StatePages_Assemble(checkpoint->image, out, expected.used) == expected.used);
        assert(!memcmp(out, expected.data, expected.used));
        free(out);
        free(expected.data);
    }
}

static void the_store(void)
{
    unsigned taken, thinned, skipped, frame, index, i;
    const ReplayCheckpoint *first;
    size_t before;

    ReplaySeek_Configure("60", "2");
    assert(ReplaySeek_Every() == 60 && ReplaySeek_Budget() == 2u * 1024 * 1024);

    /* The interval: due at once, and `every` VBlanks after the last one kept or left out. */
    assert(ReplaySeek_Due(0));
    assert(add(100, 1, 600000) == 0);
    assert(!ReplaySeek_Due(100) && !ReplaySeek_Due(159) && ReplaySeek_Due(160) && ReplaySeek_Due(5000));
    assert(!ReplaySeek_Due(7) && !ReplaySeek_Due(99));   /* a seek that went back: none until the play is past the newest */
    assert(ReplaySeek_Count() == 1);
    first = ReplaySeek_At(0);
    assert(first && first->info.index == 100 && first->info.frame == 101 && first->info.presented == 105 && !first->bad);
    assert(first->cursors.script_at == 100 && first->cursors.action_at == 50 && first->cursors.settings[0].value == 100);
    assert(first->cursors.check_offset == 1000);
    assert(ReplaySeek_At(1) == NULL);
    assert(ReplaySeek_Newest(&frame, &index) && frame == 101 && index == 100);

    /* Eight more, each sharing nothing: 600 KB each, a 2 MiB budget. Thinning holds it; the first stays; the
     * newest is the last added. */
    for (i = 1; i <= 8; i++) {
        assert(add(100 + 60 * i, (uint8_t)(i + 1), 600000) == 0);
        assert(ReplaySeek_UniqueBytes() <= ReplaySeek_Budget());
        assert(ReplaySeek_At(0)->info.index == 100);
        assert(ReplaySeek_Newest(&frame, &index) && index == 100 + 60 * i);
    }
    ReplaySeek_Counts(&taken, &thinned, &skipped);
    assert(taken == 9 && thinned > 0 && skipped == 0 && ReplaySeek_Count() == taken - thinned);
    assert(ReplaySeek_Count() >= 2);
    /* What is kept is in order, and each record is its own (the cursors went with it). */
    for (i = 1; i < ReplaySeek_Count(); i++) {
        assert(ReplaySeek_At(i)->info.index > ReplaySeek_At(i - 1)->info.index);
        assert(ReplaySeek_At(i)->cursors.script_at == ReplaySeek_At(i)->info.index);
    }
    /* Their pages are what the store holds, and the images come back whole. */
    {
        const ReplayCheckpoint *last = ReplaySeek_At(ReplaySeek_Count() - 1);
        Builder expected = make(600000, 9);
        uint8_t *out = malloc(expected.used + 8);
        assert(out && StatePages_Assemble(last->image, out, expected.used) == expected.used);
        assert(!memcmp(out, expected.data, expected.used));
        free(out);
        free(expected.data);
    }
    ReplaySeek_Report();

    /* A budget under one state: the first and the newest are all that stay, and nothing fails. */
    ReplaySeek_Free();
    assert(ReplaySeek_Count() == 0 && ReplaySeek_UniqueBytes() == 0 && ReplaySeek_Due(0));
    ReplaySeek_Configure("60", "1");
    for (i = 0; i < 6; i++) assert(add(60 * i, (uint8_t)(i + 1), 700000) == 0);
    assert(ReplaySeek_Count() == 2 && ReplaySeek_At(0)->info.index == 0 && ReplaySeek_At(1)->info.index == 300);
    assert(ReplaySeek_UniqueBytes() > ReplaySeek_Budget());   /* told once, on stderr */
    ReplaySeek_Free();

    /* Out of memory. Four kept, then the store's allocations all fail: the checkpoint is left out, what was kept
     * stays whole (the first and the newest among them), and the next one, with memory again, is kept. */
    ReplaySeek_Configure("60", "64");
    StatePages_SetAllocator(counting_allocate, counting_release);
    for (i = 0; i < 4; i++) assert(add(60 * i, (uint8_t)(i + 1), 100000) == 0);
    before = ReplaySeek_UniqueBytes();
    allowed = 0;
    assert(add(240, 50, 100000) == -1);
    allowed = -1;
    ReplaySeek_Counts(&taken, &thinned, &skipped);
    assert(taken == 4 && skipped == 1);
    assert(ReplaySeek_Count() + thinned == 4 && ReplaySeek_At(0)->info.index == 0 && ReplaySeek_At(ReplaySeek_Count() - 1)->info.index == 180);
    assert(ReplaySeek_UniqueBytes() <= before);
    kept_whole(240, 100000);
    assert(!ReplaySeek_Due(240) && ReplaySeek_Due(300));   /* the next is `every` on from the one left out */
    assert(add(300, 60, 100000) == 0 && ReplaySeek_Newest(&frame, &index) && index == 300);
    assert(ReplaySeek_At(ReplaySeek_Count() - 1)->info.index == 300);
    ReplaySeek_Free();

    /* Memory runs out partway through a checkpoint and comes back as the older half is thinned (each block given back
     * makes room for one): the retry keeps it, and nothing is left out. */
    recycle = 1;
    for (i = 0; i < 6; i++) assert(add(60 * i, (uint8_t)(i + 1), 100000) == 0);
    allowed = 3;
    assert(add(360, 70, 100000) == 0);
    allowed = -1;
    recycle = 0;
    ReplaySeek_Counts(&taken, &thinned, &skipped);
    assert(taken == 7 && skipped == 0 && thinned > 0 && ReplaySeek_Count() == taken - thinned);
    assert(ReplaySeek_At(0)->info.index == 0 && ReplaySeek_At(ReplaySeek_Count() - 1)->info.index == 360);
    kept_whole(360, 100000);
    {
        /* And the one the retry kept. */
        Builder expected = make(100000, 70);
        uint8_t *out = malloc(expected.used + 8);
        assert(out && StatePages_Assemble(ReplaySeek_At(ReplaySeek_Count() - 1)->image, out, expected.used) == expected.used);
        assert(!memcmp(out, expected.data, expected.used));
        free(out);
        free(expected.data);
    }
    ReplaySeek_Free();
    assert(live == 0);   /* the allocator saw every block go */
    StatePages_SetAllocator(NULL, NULL);

    /* A free makes a new store: the counts start again. */
    ReplaySeek_Configure("60", "2");
    assert(add(0, 1, 50000) == 0 && ReplaySeek_Count() == 1);
    ReplaySeek_Counts(&taken, &thinned, &skipped);
    assert(taken == 1 && thinned == 0 && skipped == 0);
    ReplaySeek_Free();
    ReplaySeek_Free();   /* twice is nothing */
}

/* The ordering rule (s2b-notes.md: an append after a backward load would put a checkpoint after newer ones): after a
 * seek went back, none is due until the play is `every` past the newest kept, and what is then added is in order. */
static void the_order_after_a_seek_back(void)
{
    unsigned frame, index, i;
    ReplaySeek_Configure("60", "64");
    for (i = 0; i < 5; i++) assert(add(60 * i, (uint8_t)(i + 1), 50000) == 0);   /* 0 60 120 180 240 */
    /* Back to the one at 60: the play passes 61..299 again, which have their checkpoints already. */
    for (i = 61; i < 300; i++) assert(!ReplaySeek_Due(i));
    assert(ReplaySeek_Due(300));
    assert(add(300, 9, 50000) == 0 && ReplaySeek_Count() == 6);
    for (i = 1; i < ReplaySeek_Count(); i++) assert(ReplaySeek_At(i)->info.index > ReplaySeek_At(i - 1)->info.index);
    assert(ReplaySeek_Newest(&frame, &index) && index == 300);
    /* A checkpoint left out moves the newest the same way. */
    {
        ReplayCheckpointInfo info = where(360);
        ReplaySeek_LeftOut(&info, "a test");
    }
    assert(!ReplaySeek_Due(330) && !ReplaySeek_Due(419) && ReplaySeek_Due(420));
    ReplaySeek_Free();
}

/* The I lines' cursor after a seek: the first event whose VBlank is after the checkpoint's. */
typedef struct {
    uint32_t index;
    uint16_t bits[2], fixed[2];
    uint8_t pad2;
} Event;   /* recorder.c's PadEvent */

static void the_search(void)
{
    Event events[7];
    const unsigned at[7] = {3, 5, 5, 9, 20, 21, 400};
    size_t i;
    unsigned index;
    memset(events, 0, sizeof(events));
    for (i = 0; i < 7; i++) events[i].index = at[i];
    for (index = 0; index < 500; index++) {
        size_t expected = 0;
        while (expected < 7 && events[expected].index <= index) expected++;   /* Recorder_Pads' own walk */
        assert(ReplaySeek_FirstAfter(events, 7, sizeof(Event), index) == expected);
    }
    assert(ReplaySeek_FirstAfter(events, 0, sizeof(Event), 10) == 0);
    assert(ReplaySeek_FirstAfter(events, 1, sizeof(Event), 2) == 0 && ReplaySeek_FirstAfter(events, 1, sizeof(Event), 3) == 1);
}

/* The source of a seek (ReplaySeek_Pick). Checkpoints every 600 VBlanks, a frame every two VBlanks. */
static void the_source(void)
{
    ReplayCheckpoint list[5];
    size_t slot = 99, i;
    memset(list, 0, sizeof(list));
    for (i = 0; i < 5; i++) {
        list[i].info.index = 700 + 600 * (unsigned)i;   /* 700 1300 1900 2500 3100 */
        list[i].info.frame = list[i].info.index / 2;   /* 350 650 950 1250 1550 */
    }
    /* Back: the newest that resumes before the target, which is strictly before it (a checkpoint resumes past its point). */
    assert(ReplaySeek_Pick(list, 5, 600, 1000, 1600, 3200, &slot) == REPLAY_SEEK_LOAD && slot == 2);
    assert(ReplaySeek_Pick(list, 5, 600, 950, 1600, 3200, &slot) == REPLAY_SEEK_LOAD && slot == 1);
    assert(ReplaySeek_Pick(list, 5, 600, 951, 1600, 3200, &slot) == REPLAY_SEEK_LOAD && slot == 2);
    /* Back before the first, from boot: none. */
    assert(ReplaySeek_Pick(list, 5, 600, 350, 1600, 3200, &slot) == REPLAY_SEEK_NONE);
    assert(ReplaySeek_Pick(list, 5, 600, 10, 1600, 3200, &slot) == REPLAY_SEEK_NONE);
    assert(ReplaySeek_Pick(list, 0, 600, 10, 1600, 3200, &slot) == REPLAY_SEEK_NONE);
    /* Here: land at once. */
    assert(ReplaySeek_Pick(list, 5, 600, 700, 700, 1400, &slot) == REPLAY_SEEK_HERE);
    /* Ahead, past every checkpoint: run. */
    assert(ReplaySeek_Pick(list, 5, 600, 2000, 1600, 3200, &slot) == REPLAY_SEEK_HERE);
    /* Ahead over visited ground (after a seek back to frame 400, VBlank 800): a checkpoint one interval or more ahead loads. */
    assert(ReplaySeek_Pick(list, 5, 600, 1500, 400, 800, &slot) == REPLAY_SEEK_LOAD && slot == 3);
    /* ...one less than an interval ahead does not: running is as quick. */
    assert(ReplaySeek_Pick(list, 5, 600, 700, 400, 800, &slot) == REPLAY_SEEK_HERE);
    assert(ReplaySeek_Pick(list, 5, 600, 1000, 400, 1400, &slot) == REPLAY_SEEK_HERE);   /* the one at 1900 is 500 ahead */
    assert(ReplaySeek_Pick(list, 5, 600, 1000, 400, 700, &slot) == REPLAY_SEEK_LOAD && slot == 2);
    /* A bad checkpoint is never chosen: the one before it is. */
    list[2].bad = 1;
    assert(ReplaySeek_Pick(list, 5, 600, 1000, 1600, 3200, &slot) == REPLAY_SEEK_LOAD && slot == 1);
    list[2].bad = 0;
    /* A play from here: the start state, first, resumes before frame 0, so every target has a source. */
    list[0].info.start = 1;
    list[0].info.index = list[0].info.frame = 0;
    assert(ReplaySeek_Pick(list, 5, 600, 0, 1600, 3200, &slot) == REPLAY_SEEK_LOAD && slot == 0);
    assert(ReplaySeek_Pick(list, 5, 600, 300, 1600, 3200, &slot) == REPLAY_SEEK_LOAD && slot == 0);
    assert(ReplaySeek_Pick(list, 5, 600, 651, 1600, 3200, &slot) == REPLAY_SEEK_LOAD && slot == 1);
    /* ...and forward from frame 0 it is never "ahead". */
    assert(ReplaySeek_Pick(list, 1, 600, 300, 0, 0, &slot) == REPLAY_SEEK_HERE);
}

/* The start state as the first checkpoint: read from its file, kept with the start flag, never thinned, and due counts
 * from it. A file that cannot be read keeps nothing. */
static void the_start_state(void)
{
    const char *path = "replay_seek_test.start.\xc3\xa9tat-\xe6\x9d\xb1.state";   /* UTF-8 (fs.h opens it on Windows too) */
    Builder state = make(300000, 77);
    ReplayCheckpointInfo info;
    ReplayCursors cursors;
    FILE *file = fopen(path, "wb");
    const uint8_t *data;
    size_t size;
    unsigned i;
    assert(file && fwrite(state.data, 1, state.used, file) == state.used && !fclose(file));
    memset(&info, 0, sizeof(info));
    memset(&cursors, 0, sizeof(cursors));
    cursors.check_offset = 42;
    ReplaySeek_Configure("60", "1");
    assert(ReplaySeek_AddStart("no such file.state", &info, &cursors, NULL) == -1 && ReplaySeek_Count() == 0);
    assert(ReplaySeek_AddStart(path, &info, &cursors, NULL) == 0 && ReplaySeek_Count() == 1);
    assert(ReplaySeek_At(0)->info.start && ReplaySeek_At(0)->cursors.check_offset == 42);
    assert(!ReplaySeek_Due(0) && !ReplaySeek_Due(59) && ReplaySeek_Due(60));
    for (i = 1; i <= 6; i++) assert(add(60 * i, (uint8_t)(i + 1), 300000) == 0);   /* over the budget: thinned */
    assert(ReplaySeek_At(0)->info.start && ReplaySeek_Count() == 3 && ReplaySeek_At(2)->info.index == 360);   /* 3 x 300 KB under 1 MiB */
    assert(ReplaySeek_Image(0, &data, &size, NULL) == 0 && size == state.used && !memcmp(data, state.data, size));
    {
        Builder newest = make(300000, 7);   /* add(360, 7, ...) */
        assert(ReplaySeek_Image(2, &data, &size, &i) == 0 && size == newest.used && !memcmp(data, newest.data, size));
        free(newest.data);
    }
    assert(ReplaySeek_Image(3, &data, &size, NULL) == -1);
    ReplaySeek_Free();
    free(state.data);
    remove(path);
}

static void the_knobs(void)
{
    ReplaySeek_Configure(NULL, NULL);
    assert(ReplaySeek_Every() == REPLAY_SEEK_EVERY_DEFAULT && ReplaySeek_Due(0) == (REPLAY_SEEK_EVERY_DEFAULT != 0));
#if defined(_WIN32) || defined(__linux__) || defined(__ANDROID__)
    assert(REPLAY_SEEK_EVERY_DEFAULT == 600);
#else
    assert(REPLAY_SEEK_EVERY_DEFAULT == 0);
#endif
    assert(ReplaySeek_Budget() == (sizeof(void *) == 4 ? 128u : 256u) * 1024u * 1024u);
    ReplaySeek_Configure("", "");
    assert(ReplaySeek_Every() == REPLAY_SEEK_EVERY_DEFAULT);
    ReplaySeek_Configure("600", "16");
    assert(ReplaySeek_Every() == 600 && ReplaySeek_Budget() == 16u * 1024 * 1024);
    ReplaySeek_Configure("abc", "0");
    assert(ReplaySeek_Every() == 0 && ReplaySeek_Budget() == (sizeof(void *) == 4 ? 128u : 256u) * 1024u * 1024u);
    ReplaySeek_Configure("-5", "-1");
    assert(ReplaySeek_Every() == 0 && ReplaySeek_Budget() >= 128u * 1024 * 1024);
    ReplaySeek_Configure("2000000", "99999999999999");
    assert(ReplaySeek_Every() == 0);
    ReplaySeek_Configure("0", "3");
    assert(ReplaySeek_Every() == 0 && !ReplaySeek_Due(0) && ReplaySeek_Budget() == 3u * 1024 * 1024);
    ReplaySeek_Configure(NULL, NULL);
}

/* --- the play's files (replay_folders.h, D4) ------------------------------------------------------------------- */

static void folder_put(const char *root, const char *name, const void *bytes, size_t size)
{
    char path[1300];
    FILE *file;
    size_t at;
    snprintf(path, sizeof(path), "%s/%s", root, name);
    for (at = strlen(root) + 1; path[at]; at++) {   /* the folders between */
        if (path[at] != '/') continue;
        path[at] = '\0';
        mkdir(path, 0777);
        path[at] = '/';
    }
    file = fopen(path, "wb");
    assert(file && (!size || fwrite(bytes, 1, size, file) == size) && !fclose(file));
}

static void folder_text(const char *root, const char *name, const char *text) { folder_put(root, name, text, strlen(text)); }

/* The file's bytes are `text`; NULL: no such file. */
static int folder_holds(const char *root, const char *name, const char *text)
{
    char path[1300], got[256];
    FILE *file;
    size_t size;
    snprintf(path, sizeof(path), "%s/%s", root, name);
    file = fopen(path, "rb");
    if (!file) return text == NULL;
    size = fread(got, 1, sizeof(got), file);
    fclose(file);
    return text && size == strlen(text) && !memcmp(got, text, size);
}

static int remove_file(const char *path, const char *name, void *context)
{
    (void)name, (void)context;
    remove(path);
    return 0;
}

static int remove_folder(const char *path, const char *name, void *context)
{
    (void)name;
    ReplayFolders_Each(path, remove_file, remove_folder, context);
    rmdir(path);
    return 0;
}

static void remove_tree(const char *path)
{
    ReplayFolders_Each(path, remove_file, remove_folder, NULL);
    rmdir(path);
}

static double folder_ms(unsigned us) { return us / 1000.0; }

/* A listing of two roots (the progress, a mod's data), shared when nothing changed, a file's bytes shared when it did not;
 * put back over a changed, a new, a deleted and an unchanged file, one with a name that is not ASCII; a file that cannot be
 * put back (a folder in the way; on Windows a file another holds open) is counted and the others are put back all the same;
 * the store counts the listings in its budget and thins with them; and what a listing costs with a few MB of mod data. */
static void the_files(void)
{
    static const char root[] = "replay_seek_test.folders-\xc3\xa9t\xc3\xa9";   /* UTF-8: fs.h opens it on Windows too */
    static const char accented[] = "mod-a/\xc3\xb1" "and\xc3\xba \xe6\x9d\xb1.txt";
    static unsigned char card[131072], big[1 << 20];
    char progress[300], data[300], path[600];
    const char *roots[REPLAY_FOLDERS_ROOTS];
    ReplayFolders *first, *again, *changed;
    ReplayFoldersPut put;
    size_t total, i;
    unsigned us;
    remove_tree(root);
    assert(!mkdir(root, 0777));
    snprintf(progress, sizeof(progress), "%s/progress", root);
    snprintf(data, sizeof(data), "%s/mod-data", root);
    roots[0] = progress;
    roots[1] = data;
    assert(!mkdir(progress, 0777) && !mkdir(data, 0777));
    for (i = 0; i < sizeof(card); i++) card[i] = (unsigned char)(i * 7 + i / 300);
    folder_put(progress, "memcard1.mcd", card, sizeof(card));
    folder_text(progress, "saves/slot01.sav", "slot one");
    folder_text(progress, "decks/DEADBEEF.txt", "deck");
    folder_text(data, "mod-a/config.ini", "a=1");
    folder_text(data, accented, "accents");
    total = sizeof(card) + 8 + 4 + 3 + 7;

    first = ReplayFolders_Take(roots, NULL, &us);
    assert(first && ReplayFolders_Files(first) == 5 && ReplayFolders_Size(first) == total && ReplayFolders_Bytes() == total);
    again = ReplayFolders_Take(roots, first, NULL);
    assert(again == first && ReplayFolders_Bytes() == total);   /* nothing changed: the same listing */
    ReplayFolders_Release(again);

    /* A changed file, a new one, a deleted one, an unchanged one (the card), the accented one changed. */
    folder_text(progress, "saves/slot01.sav", "slot one, saved again");
    folder_text(progress, "saves/slot02.sav", "slot two");
    snprintf(path, sizeof(path), "%s/decks/DEADBEEF.txt", progress);
    assert(!remove(path));
    folder_text(data, accented, "other letters");
    changed = ReplayFolders_Take(roots, first, NULL);
    assert(changed && changed != first && ReplayFolders_Files(changed) == 5);
    assert(ReplayFolders_Bytes() == total + 21 + 8 + 13);   /* the card and config.ini are kept once */

    assert(ReplayFolders_Restore(first, roots, &put) == 0);
    assert(put.written == 3 && put.removed == 1 && put.failed == 0 && !put.first_failure[0]);
    assert(folder_holds(progress, "saves/slot01.sav", "slot one") && folder_holds(progress, "saves/slot02.sav", NULL));
    assert(folder_holds(progress, "decks/DEADBEEF.txt", "deck") && folder_holds(data, accented, "accents"));
    assert(folder_holds(data, "mod-a/config.ini", "a=1"));
    again = ReplayFolders_Take(roots, first, NULL);
    assert(again == first);   /* the folders are the listing's again */
    ReplayFolders_Release(again);
    /* And forward to the later listing: put back the other way. */
    assert(ReplayFolders_Restore(changed, roots, &put) == 0 && put.written == 3 && put.removed == 1);
    assert(folder_holds(progress, "saves/slot02.sav", "slot two") && folder_holds(progress, "decks/DEADBEEF.txt", NULL));
    ReplayFolders_Release(changed);
    assert(ReplayFolders_Bytes() == total);

    /* A folder in the way of a file the listing has: that one fails, the others are put back. */
    snprintf(path, sizeof(path), "%s/saves/slot01.sav", progress);
    assert(!remove(path) && !mkdir(path, 0777));
    assert(ReplayFolders_Restore(first, roots, &put) == -1);
    assert(put.failed == 1 && strstr(put.first_failure, "slot01.sav") && put.removed == 1 && put.written == 2);
    assert(folder_holds(progress, "decks/DEADBEEF.txt", "deck") && folder_holds(data, accented, "accents"));
    assert(!rmdir(path));
    assert(ReplayFolders_Restore(first, roots, &put) == 0 && put.written == 1 && folder_holds(progress, "saves/slot01.sav", "slot one"));
#ifdef _WIN32
    {
        /* A file another holds open (a mod's open_data): Windows refuses to remove it. Counted, left, the rest put back. */
        FILE *held;
        folder_text(progress, "saves/slot03.sav", "held");
        folder_text(progress, "saves/slot01.sav", "changed");
        snprintf(path, sizeof(path), "%s/saves/slot03.sav", progress);
        held = fopen(path, "rb");
        assert(held);
        assert(ReplayFolders_Restore(first, roots, &put) == -1 && put.failed == 1 && strstr(put.first_failure, "slot03.sav"));
        assert(folder_holds(progress, "saves/slot01.sav", "slot one") && folder_holds(progress, "saves/slot03.sav", "held"));
        fclose(held);
        assert(ReplayFolders_Restore(first, roots, &put) == 0 && put.removed == 1);
    }
#endif

    /* The store: a checkpoint's listing is counted in the budget, and the thinning drops it with the checkpoint. Three
     * checkpoints of a small state with 700 KB of files each, all different, in a 1 MiB budget: the first and the newest stay. */
    ReplaySeek_Configure("60", "1");
    for (i = 0; i < 3; i++) {
        memset(big, (int)(i + 1), 700000);
        folder_put(data, "mod-b/big.bin", big, 700000);
        add_files = ReplayFolders_Take(roots, ReplaySeek_Count() ? ReplaySeek_At(ReplaySeek_Count() - 1)->files : NULL, NULL);
        assert(add_files && add((unsigned)(60 * i), (uint8_t)(i + 1), 2000) == 0);
        assert(ReplaySeek_At(ReplaySeek_Count() - 1)->files);
    }
    assert(ReplaySeek_Count() == 2 && ReplaySeek_At(0)->info.index == 0 && ReplaySeek_At(1)->info.index == 120);
    assert(ReplaySeek_UniqueBytes() >= ReplayFolders_Bytes() && ReplayFolders_Bytes() >= 2 * 700000u);
    ReplaySeek_Free();
    assert(ReplayFolders_Bytes() == total && ReplaySeek_UniqueBytes() == total);   /* `first` alone is left */
    ReplayFolders_Release(first);
    assert(ReplayFolders_Bytes() == 0);

    /* The cost: a progress folder (the card, a few slots), then mod data of a few MB (four files of 1 MiB), each listed anew
     * and then again unchanged (shared). On stdout, for the notes. */
    snprintf(path, sizeof(path), "%s/mod-b/big.bin", data);
    remove(path);
    {
        unsigned anew, unchanged;
        first = ReplayFolders_Take(roots, NULL, &anew);
        again = ReplayFolders_Take(roots, first, &unchanged);
        assert(again == first);
        printf("Replay seek: the play's files: a progress folder and a mod's ini, %u files, %lu bytes, listed and hashed in %.3f ms "
               "anew, %.3f ms unchanged\n", ReplayFolders_Files(first), (unsigned long)ReplayFolders_Size(first), folder_ms(anew),
               folder_ms(unchanged));
        ReplayFolders_Release(again);
        ReplayFolders_Release(first);
    }
    for (i = 0; i < 4; i++) {
        char name[64];
        memset(big, (int)(i * 31 + 5), sizeof(big));
        snprintf(name, sizeof(name), "mod-c/part%u.bin", (unsigned)i);
        folder_put(data, name, big, sizeof(big));
    }
    {
        unsigned anew, unchanged;
        first = ReplayFolders_Take(roots, NULL, &anew);
        again = ReplayFolders_Take(roots, first, &unchanged);
        assert(again == first);
        printf("Replay seek: with 4 MiB of mod data: %u files, %lu bytes, listed and hashed in %.3f ms anew, %.3f ms unchanged\n",
               ReplayFolders_Files(first), (unsigned long)ReplayFolders_Size(first), folder_ms(anew), folder_ms(unchanged));
        ReplayFolders_Release(again);
        ReplayFolders_Release(first);
    }
    assert(ReplayFolders_Bytes() == 0);
    remove_tree(root);
}

/* One that is due waits while a script's work is under way, for three intervals from its first point and not from an earlier
 * one's: not from before another was taken or left out, a jump was loaded or a play was over. */
static void the_works_hold(void)
{
    ReplaySeek_Configure("60", "64");
    for (int way = 0; way < 4; way++) {
        ReplayCheckpointInfo info = where(300);
        const uint8_t *data;
        size_t size;
        assert(add(100, 1, 50000) == 0);
        assert(!ReplaySeek_Held(160, 0) && ReplaySeek_Held(161, 2) && ReplaySeek_Held(300, 1));
        assert(ReplaySeek_Held(340, 1) && !ReplaySeek_Held(341, 1) && !ReplaySeek_Held(342, 1)); /* until it is taken */
        if (way == 0) assert(!ReplaySeek_Held(343, 0));
        if (way == 1) assert(add(343, 2, 50000) == 0);
        if (way == 2) ReplaySeek_LeftOut(&info, "a test");
        if (way == 3) assert(!ReplaySeek_Image(0, &data, &size, NULL) && size >= 50000);
        assert(ReplaySeek_Held(400, 1) && ReplaySeek_Held(579, 1) && !ReplaySeek_Held(580, 1));
        ReplaySeek_Free();
        assert(ReplaySeek_Held(700, 1)); /* another play */
        assert(!ReplaySeek_Held(701, 0));
    }
}

int main(void)
{
    the_works_hold();
    thinning_order();
    the_knobs();
    the_store();
    the_order_after_a_seek_back();
    the_search();
    the_source();
    the_start_state();
    the_files();
    puts("Replay seek: thinning order, the first and newest kept, the budget, running out of memory, the interval, the order "
         "after a seek back, the I lines' search, the source of a seek and the start state passed");
    return 0;
}
