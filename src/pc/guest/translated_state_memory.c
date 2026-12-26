/* Guest-token identities stay stable while ASLR moves their native storage. */
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#include "translated_state_symbols.h"
#include "translated_state_memory.h"
#include "translated_runtime.h"
#include "low_memory.h"
#include "state_io.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

/* The last region's `identity` (translated_state_memory.h). */
#define REGIONS_FORMAT MEMORIES_STATE_REGIONS_FORMAT
typedef struct SavedRegion {
    uint64_t host, length, identity;
    uint32_t guest, flags;
} SavedRegion;
typedef struct RelocationRegion {
    uint64_t host, length;
    unsigned index;
} RelocationRegion;

struct MemoriesNativeMemoryState {
    unsigned count;
    SavedRegion *saved;
    uintptr_t *current;
    const uint8_t **payload;
    uint8_t *session; /* the live block is the session's: its bytes stay */
    uint8_t *created; /* MADE for the load, or BACK: live here at another token */
    int applied;
    RelocationRegion *relocations;
};
enum { MADE = 1, BACK = 2 };
static int compare_host(const void *left, const void *right)
{
    const RelocationRegion *a = left, *b = right;
    return (a->host > b->host) - (a->host < b->host);
}

static int stored(unsigned flags)
{
    return !(flags & MEMORIES_REGION_CONSTANT) && (flags & (MEMORIES_REGION_GAME | MEMORIES_REGION_HEAP | MEMORIES_REGION_MAPPING));
}
static int owned(unsigned flags) { return flags & (MEMORIES_REGION_HEAP | MEMORIES_REGION_MAPPING); }
static void release(void *host, size_t length, unsigned flags)
{
    if (flags & MEMORIES_REGION_MAPPING) munmap(host, length);
    else free(host);
}
static const GuestRuntimeRegion *find_region(uint32_t guest)
{
    for (unsigned i = 0; i < GuestRuntime_RegionCount(); ++i) {
        const GuestRuntimeRegion *region = GuestRuntime_Region(i);
        if (region->guest == guest) return region;
    }
    return NULL;
}
/* For a refusal's message: the region registered here with a saved one's
 * identity, wherever its token is. */
static const GuestRuntimeRegion *find_identity(uint64_t identity, uint64_t length, uint32_t flags)
{
    if (!identity) return NULL;
    for (unsigned i = 0; i < GuestRuntime_RegionCount(); ++i) {
        const GuestRuntimeRegion *region = GuestRuntime_Region(i);
        if (region->identity == identity && region->length == length && region->flags == flags) return region;
    }
    return NULL;
}
/* Whether a saved region before `index` has been given the live block at `host`. */
static int given(const MemoriesNativeMemoryState *pending, unsigned index, uintptr_t host)
{
    for (unsigned i = 0; i < index; ++i)
        if (pending->current[i] == host) return 1;
    return 0;
}
/* Whether the state has the allocation itself, at whatever token. */
static int has_allocation(const MemoriesNativeMemoryState *pending, uint64_t identity)
{
    for (unsigned i = 0; i < pending->count; ++i)
        if ((pending->saved[i].flags & MEMORIES_REGION_HEAP) && pending->saved[i].identity == identity) return 1;
    return 0;
}
/* "saved region N (guest 0x..+0x.., flags 0x.., identity ..)" */
static int describe_saved(char *out, size_t size, unsigned index, const SavedRegion *saved)
{
    return snprintf(out, size, "saved region %u (guest 0x%08x+0x%llx, flags 0x%x, identity %016llx)", index,
                    saved->guest, (unsigned long long)saved->length, saved->flags,
                    (unsigned long long)saved->identity);
}
static void describe_live(char *out, size_t size, const char *what, const GuestRuntimeRegion *region)
{
    snprintf(out, size, "%s 0x%08x+0x%llx (flags 0x%x, identity %016llx)", what, region->guest,
             (unsigned long long)region->length, region->flags, (unsigned long long)region->identity);
}
/* The mods' packet area (memory.h), which only a session whose mods asked for it has, and not always of one size: a
 * load could not ask for the same one here. What is used of it is a chunk of its own (state_subsystems.c). A mod's own
 * mapping there has its flag. */
static int mod_packets(const GuestRuntimeRegion *region)
{
    return !region->flags && region->guest >= MEMORIES_GUEST_RAM + MEMORIES_MOD_PACKETS_FIRST &&
           region->guest < MEMORIES_GUEST_RAM + MEMORIES_MOD_PACKETS_LAST;
}
int Memories_NativeMemorySave(MemoriesState *state)
{
    unsigned live = GuestRuntime_RegionCount(), count = 0;
    SavedRegion *saved = calloc((size_t)live + 1, sizeof(*saved));
    MemoriesStateField *fields = calloc((size_t)live + 3, sizeof(*fields));
    size_t field_count = 2;
    if (!saved || !fields) { free(saved); free(fields); return -1; }
    for (unsigned i = 0; i < live; ++i) {
        const GuestRuntimeRegion *region = GuestRuntime_Region(i);
        if (mod_packets(region)) continue;
        saved[count++] = (SavedRegion){region->host, region->length, region->identity, region->guest, region->flags};
        if (stored(region->flags)) fields[field_count++] = (MemoriesStateField){(void *)region->host, region->length};
    }
    saved[count++] = (SavedRegion){(uintptr_t)GuestRuntime_Memory(), sizeof(MemoriesMemory), REGIONS_FORMAT, 0x80000000u, 0};
    fields[0] = (MemoriesStateField){&count, sizeof(count)};
    fields[1] = (MemoriesStateField){saved, count * sizeof(*saved)};
    Memories_StateChunk(state, "arm64-regions", fields, field_count);
    free(fields); free(saved);
    return (state->file ? ferror(state->file) != 0 : Memories_StateMemoryFailed(state)) ? -1 : 0;
}
void Memories_NativeMemoryFree(MemoriesNativeMemoryState *pending)
{
    if (!pending) return;
    if (!pending->applied && pending->created && pending->current)
        for (unsigned i = 0; i < pending->count; ++i)
            if (pending->created[i] == MADE) release((void *)pending->current[i], pending->saved[i].length, pending->saved[i].flags);
    free(pending->relocations);
    free(pending->saved); free(pending->current); free(pending->payload); free(pending->created);
    free(pending->session); free(pending);
}
MemoriesNativeMemoryState *Memories_NativeMemoryPrepare(MemoriesState *state, char *why, size_t size)
{
    size_t length = 0, at;
    unsigned count;
    const uint8_t *chunk = Memories_StateFindChunk(state, "arm64-regions", &length);
    MemoriesNativeMemoryState *pending = NULL;
    /* Which check refused, and the regions it was about: for the log
     * (stderr, logcat on Android); the player's message stays as it was. */
    char detail[512] = "", live[160];
    int used;
#define REFUSE(...) do { snprintf(detail, sizeof(detail), __VA_ARGS__); goto invalid; } while (0)
    if (!chunk || length < sizeof(count)) REFUSE("no region table");
    memcpy(&count, chunk, sizeof(count));
    if (count > (length - sizeof(count)) / sizeof(SavedRegion)) REFUSE("%u regions do not fit in the table", count);
    at = sizeof(count) + count * sizeof(SavedRegion);
    pending = calloc(1, sizeof(*pending));
    if (!pending) REFUSE("out of memory");
    pending->count = count;
    pending->saved = calloc(count ? count : 1, sizeof(*pending->saved));
    pending->current = calloc(count ? count : 1, sizeof(*pending->current));
    pending->payload = calloc(count ? count : 1, sizeof(*pending->payload));
    pending->created = calloc(count ? count : 1, 1);
    pending->session = calloc(count ? count : 1, 1);
    if (!pending->saved || !pending->current || !pending->payload || !pending->created || !pending->session) REFUSE("out of memory");
    memcpy(pending->saved, chunk + sizeof(count), count * sizeof(SavedRegion));
    if (count && pending->saved[count - 1].identity != REGIONS_FORMAT) {
        snprintf(why, size, "saved by an older build, whose allocations do not match this one's");
        Memories_NativeMemoryFree(pending);
        return NULL;
    }
    for (unsigned i = 0; i < count; ++i) {
        const SavedRegion *saved = &pending->saved[i];
        const GuestRuntimeRegion *now = find_region(saved->guest), *moved;
        if (i + 1 == count && saved->host > UINT32_MAX && saved->length <= UINT64_MAX - saved->host &&
            saved->guest == 0x80000000u && saved->length == sizeof(MemoriesMemory) && !saved->flags) {
            pending->current[i] = (uintptr_t)GuestRuntime_Memory();
            continue;
        }
        used = describe_saved(detail, sizeof(detail), i, saved);
        if (used < 0 || (size_t)used >= sizeof(detail)) used = 0;
        if (!saved->length || saved->length > UINT64_MAX - saved->host ||
            saved->guest < 0x80200000u || saved->guest >= 0xf0000000u || saved->length > 0xf0000000ull - saved->guest) {
            snprintf(detail + used, sizeof(detail) - used, ": outside the arena");
            goto invalid;
        }
        for (unsigned j = 0; j < i; ++j) {
            const SavedRegion *other = &pending->saved[j];
            if (saved->guest < other->guest + other->length && other->guest < saved->guest + saved->length) {
                snprintf(detail + used, sizeof(detail) - used, ": overlaps saved region %u in guest space", j);
                goto invalid;
            }
            if (saved->host < other->host + other->length && other->host < saved->host + saved->length) {
                snprintf(detail + used, sizeof(detail) - used, ": overlaps saved region %u in host space", j);
                goto invalid;
            }
        }
        if ((saved->flags & ~31u) ||
            (owned(saved->flags) && saved->flags != MEMORIES_REGION_HEAP && saved->flags != MEMORIES_REGION_MAPPING)) {
            snprintf(detail + used, sizeof(detail) - used, ": unknown flags");
            goto invalid;
        }
        for (unsigned j = 0; j < GuestRuntime_RegionCount(); ++j) {
            const GuestRuntimeRegion *region = GuestRuntime_Region(j);
            if (saved->guest < region->guest + region->length && region->guest < saved->guest + saved->length &&
                region->guest != saved->guest && !owned(region->flags)) {
                describe_live(live, sizeof(live), "the variable registered here at", region);
                snprintf(detail + used, sizeof(detail) - used, ": overlaps %s", live);
                goto invalid;
            }
        }
        if (!owned(saved->flags)) {
            if (!now || now->length != saved->length || now->identity != saved->identity || now->flags != saved->flags) {
                /* A variable whose token moved shows up here by its identity. */
                const GuestRuntimeRegion *same = find_identity(saved->identity, saved->length, saved->flags);
                if (same) describe_live(live, sizeof(live), "is registered here at", same);
                else snprintf(live, sizeof(live), "has no region registered here");
                used += snprintf(detail + used, sizeof(detail) - used, ": %s", live);
                if (now && (size_t)used < sizeof(detail)) {
                    describe_live(live, sizeof(live), "its token holds", now);
                    snprintf(detail + used, sizeof(detail) - used, "; %s", live);
                }
                goto invalid;
            }
            pending->current[i] = now->host;
        } else if (now && now->flags == saved->flags && now->length == saved->length &&
                   (!(saved->flags & MEMORIES_REGION_HEAP) ||
                    (saved->identity == now->identity && !given(pending, i, now->host))))
            pending->current[i] = now->host;
        else if (now && !owned(now->flags)) {
            describe_live(live, sizeof(live), "the variable registered here at", now);
            snprintf(detail + used, sizeof(detail) - used, ": its token holds %s", live);
            goto invalid;
        } else if ((saved->flags & MEMORIES_REGION_HEAP) &&
                   (moved = find_identity(saved->identity, saved->length, saved->flags)) &&
                   !given(pending, i, moved->host)) {
            /* An earlier load moved it out of another state's way. */
            pending->current[i] = moved->host;
            pending->created[i] = BACK;
        } else if (now && now->flags == saved->flags && now->length == saved->length &&
                   GuestRuntime_SameAllocation(saved->identity, now->identity) &&
                   !has_allocation(pending, now->identity) && !given(pending, i, now->host))
            pending->current[i] = now->host; /* another session's, as a block every session makes */
        moved = pending->created[i] == BACK ? find_identity(saved->identity, saved->length, saved->flags) : now;
        pending->session[i] = pending->current[i] && moved && moved->session;
        if (stored(saved->flags)) {
            if (saved->length > length - at) {
                snprintf(detail + used, sizeof(detail) - used, ": its bytes are past the table's end");
                goto invalid;
            }
            pending->payload[i] = chunk + at;
            at += saved->length;
        }
    }
    if (at != length) REFUSE("the table holds %llu bytes, its regions %llu", (unsigned long long)length,
                             (unsigned long long)at);
    if (!count || pending->saved[count - 1].guest != 0x80000000u) REFUSE("no PS1 memory record at the table's end");
    if (GuestRuntime_ReserveRegions((size_t)GuestRuntime_RegionCount() + count))
        REFUSE("the region registry cannot grow to %llu", (unsigned long long)GuestRuntime_RegionCount() + count);
    for (unsigned i = 0; i < count; ++i) {
        const SavedRegion *saved = &pending->saved[i];
        if (owned(saved->flags) && !pending->current[i]) {
            void *host = saved->flags & MEMORIES_REGION_MAPPING
                ? mmap(NULL, saved->length, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0)
                : malloc(saved->length);
            if (!host || host == MAP_FAILED) {
                used = describe_saved(detail, sizeof(detail), i, saved);
                if (used >= 0 && (size_t)used < sizeof(detail))
                    snprintf(detail + used, sizeof(detail) - used, ": out of memory");
                goto invalid;
            }
            pending->current[i] = (uintptr_t)host;
            pending->created[i] = MADE;
        }
    }
    /* Saved regions are non-overlapping, but registry order follows guest
     * tokens rather than host addresses. Build once, before applying state. */
    pending->relocations = calloc(count, sizeof(*pending->relocations));
    if (!pending->relocations) REFUSE("out of memory");
    for (unsigned i = 0; i < count; ++i)
        pending->relocations[i] = (RelocationRegion){pending->saved[i].host, pending->saved[i].length, i};
    qsort(pending->relocations, count, sizeof(*pending->relocations), compare_host);
    return pending;
#undef REFUSE
invalid:
    fprintf(stderr, "memories-pc: ARM64 state: region table refused: %s\n", detail);
    snprintf(why, size, "invalid ARM64 region layout or incompatible native allocations");
    Memories_NativeMemoryFree(pending);
    return NULL;
}
/* A live region in a saved one's way. A heap block may be held by a static,
 * of src/pc or of a code mod, which a state does not have and a load leaves
 * as it was: freed, the static went on using it (a fight's sound, which 3D
 * Monsters frees when it is told of the load: twice freed, the next malloc
 * crashed; issue #590). So it only leaves its token here, and takes another
 * once the saved blocks have theirs: its holder has its host address. It
 * stays the allocation it was, so a state that has it finds it there and takes
 * it back to its token: states loaded in turn do not pile copies up. A
 * mapping's address is fixed: that one is given back. */
typedef struct Displaced {
    struct { void *host; size_t length; uint64_t identity; int session; } *blocks;
    unsigned count, capacity, lost, unmapped;
    unsigned long long bytes;
    uint32_t lowest;
} Displaced;
static void displace(Displaced *out, const GuestRuntimeRegion *region)
{
    void *old = (void *)region->host;
    size_t length = region->length;
    uint64_t identity = region->identity;
    unsigned flags = region->flags;
    int session = region->session;
    if (!out->bytes || region->guest < out->lowest) out->lowest = region->guest;
    out->bytes += length;
    GuestRuntime_UnregisterData(old);
    if (flags & MEMORIES_REGION_MAPPING) {
        release(old, length, flags);
        ++out->unmapped;
        return;
    }
    if (out->count == out->capacity) {
        unsigned capacity = out->capacity ? out->capacity * 2 : 64;
        void *grown = realloc(out->blocks, capacity * sizeof(*out->blocks));
        if (!grown) { ++out->lost; return; } /* without a token, and still its holder's */
        out->blocks = grown;
        out->capacity = capacity;
    }
    out->blocks[out->count].host = old;
    out->blocks[out->count].identity = identity;
    out->blocks[out->count].session = session;
    out->blocks[out->count++].length = length;
}
int Memories_NativeMemoryApply(MemoriesNativeMemoryState *pending)
{
    /* Preflight reserved all replacements and registry capacity. */
    unsigned kept = 0, placed = 0;
    Displaced displaced = {0};
    for (unsigned i = 0; i < pending->count; ++i)
        if (pending->created[i] == BACK) GuestRuntime_UnregisterData((void *)pending->current[i]);
    for (unsigned j = 0; j < GuestRuntime_RegionCount();) {
        const GuestRuntimeRegion *region = GuestRuntime_Region(j);
        int remove = 0;
        for (unsigned i = 0; i < pending->count; ++i) {
            const SavedRegion *saved = &pending->saved[i];
            if (owned(saved->flags) &&
                saved->guest < region->guest + region->length && region->guest < saved->guest + saved->length &&
                region->host != pending->current[i]) { remove = 1; break; }
        }
        if (remove) displace(&displaced, region);
        else ++j;
    }
    for (unsigned i = 0; i < pending->count; ++i) {
        const SavedRegion *saved = &pending->saved[i];
        const GuestRuntimeRegion *now = find_region(saved->guest);
        if (!owned(saved->flags) || (now && now->host == pending->current[i])) {
            kept += owned(saved->flags) != 0;
            continue;
        }
        if (now) displace(&displaced, now);
        int failed = saved->flags & MEMORIES_REGION_MAPPING
            ? GuestRuntime_RegisterMapping((void *)pending->current[i], saved->length, saved->guest)
            : GuestRuntime_RegisterAllocationAt((void *)pending->current[i], saved->length, saved->guest,
                                                saved->identity);
        if (failed) { free(displaced.blocks); return -1; }
        if (pending->session[i]) GuestRuntime_SessionBlock((void *)pending->current[i]);
        /* A mapping this process had not made: its maker asks again
         * (GuestRuntime_OfferMapping, issue #567). */
        if (pending->created[i] == MADE && (saved->flags & MEMORIES_REGION_MAPPING))
            GuestRuntime_OfferMapping(saved->guest, saved->length);
        ++placed;
    }
    for (unsigned i = 0; i < displaced.count; ++i)
        if (GuestRuntime_RegisterMoved(displaced.blocks[i].host, displaced.blocks[i].length,
                                       displaced.blocks[i].identity)) ++displaced.lost;
        else if (displaced.blocks[i].session) GuestRuntime_SessionBlock(displaced.blocks[i].host);
    free(displaced.blocks);
    GuestRuntime_StateLoaded();
    if (displaced.bytes)
        fprintf(stderr, "memories-pc: ARM64 state: heap: %u saved blocks kept in place, %u put back; %u live blocks "
                "moved out of their way and %u mappings unmapped (%llu bytes in all, the lowest at 0x%08x)%s\n", kept,
                placed, displaced.count, displaced.unmapped, displaced.bytes, displaced.lowest,
                displaced.lost ? "; some have no token now" : "");
    pending->applied = 1;
    return 0;
}
/* One native word of a saved state, where it belongs now: an address in
 * the old image (classified by the OLD image's size) moves with the image,
 * or for another build's state by the two symbol tables
 * (translated_state_symbols.c), whose answer is certain or a refusal; an
 * address in a saved region moves with that region. The pre-load check
 * (Memories_NativeSymbolsScan over the same words with the same `stack`)
 * has refused every state with a word that cannot be carried, so one here
 * is a broken invariant, not a guess to make. */
static uint64_t relocate_word(MemoriesNativeMemoryState *pending, uint64_t word, uintptr_t old_image,
                              uintptr_t new_image, size_t old_size, int stack)
{
    if (word >= old_image && word - old_image < old_size) {
        uint64_t mapped = word - old_image;
        if (Memories_NativeSymbolsActive() && Memories_NativeSymbolsMap(word - old_image, stack, &mapped)) {
            fprintf(stderr, "memories-pc: ARM64 state: offset 0x%llx passed the pre-load check and cannot be "
                    "carried\n", (unsigned long long)(word - old_image));
            abort();
        }
        return new_image + mapped;
    }
    if (pending->count && word >= pending->relocations[0].host) {
        /* Upper bound selects the owning region at a shared endpoint.
         * In a gap, the preceding region may own a one-past iterator.
         * Pixels/PS1 words outside these ranges need no fixup. */
        unsigned low = 0, high = pending->count;
        const RelocationRegion *last = &pending->relocations[high - 1];
        if (word <= last->host + last->length) {
            while (low < high) {
                unsigned mid = low + (high - low) / 2;
                if (pending->relocations[mid].host <= word) low = mid + 1;
                else high = mid;
            }
            const RelocationRegion *region = &pending->relocations[low - 1];
            if (word - region->host <= region->length)
                return pending->current[region->index] + (word - region->host);
        }
    }
    return word;
}
void Memories_NativeMemoryRelocate(MemoriesNativeMemoryState *pending, void *data, size_t size,
                                  uintptr_t old_image, uintptr_t new_image, size_t old_size, int stack)
{
    uint8_t *bytes = data;
    /* Scan full native words only. PS1 addresses and integers stay 32 bits. */
    for (size_t offset = 0; offset <= size && size - offset >= sizeof(uint64_t); offset += sizeof(uint64_t)) {
        uint64_t word, relocated;
        memcpy(&word, bytes + offset, sizeof(word));
        relocated = relocate_word(pending, word, old_image, new_image, old_size, stack);
        if (word != relocated) memcpy(bytes + offset, &relocated, sizeof(relocated));
    }
}
/* The low memory region (low_memory.h): the mods' names and texts. */
static int low_memory(const SavedRegion *saved)
{
#ifdef MEMORIES_LOW_MEMORY
    return (saved->flags & MEMORIES_REGION_MAPPING) && saved->guest == MEMORIES_LOW_MEMORY_BASE;
#else
    (void)saved;
    return 0;
#endif
}
/* Whether region `i`'s saved bytes go into its live block: a block of the session's and the low memory region keep theirs. */
static int restored(const MemoriesNativeMemoryState *pending, unsigned i)
{
    return pending->payload[i] && !pending->session[i] && !low_memory(&pending->saved[i]);
}
size_t Memories_NativeMemoryUncarried(MemoriesNativeMemoryState *pending, uintptr_t old_image)
{
    size_t missing = 0;
    for (unsigned i = 0; i < pending->count; ++i)
        if (restored(pending, i))
            missing += Memories_NativeSymbolsScan(pending->payload[i], pending->saved[i].length, old_image, 0, 1);
    return missing;
}
/* Copy only guest game globals and managed heap payloads. Subsystems keep
 * explicit serializers; OS objects in native globals are never copied. The low
 * memory region stays this run's: what points into it is the port's (a card's
 * name, the region's own list of free blocks), is not in the state either, and
 * a run that changed a card's name (the in-game editor) laid the region out in
 * another way. A text box that was reading there has its letters in the state
 * (text_state.h). */
void Memories_NativeMemoryRestorePayloads(MemoriesNativeMemoryState *pending,
                                         uintptr_t old_image, uintptr_t new_image, size_t old_size)
{
    for (unsigned i = 0; i < pending->count; ++i) {
        if (!restored(pending, i)) continue;
        void *host = (void *)pending->current[i];
        memcpy(host, pending->payload[i], pending->saved[i].length);
        Memories_NativeMemoryRelocate(pending, host, pending->saved[i].length, old_image, new_image, old_size, 0);
    }
}
void Memories_NativeMemoryRemapGuests(MemoriesNativeMemoryState *pending, uint32_t from, uint32_t to, uint32_t size)
{
    if (!pending || !size) return;
    for (unsigned i = 0; i < pending->count; ++i) {
        if (!restored(pending, i)) continue;
        for (size_t at = 0; at + sizeof(uint32_t) <= pending->saved[i].length; at += sizeof(uint32_t)) {
            uint32_t word;
            memcpy(&word, pending->payload[i] + at, sizeof(word));
            if (word >= from && word - from <= size) {
                word = to + (word - from);
                memcpy((uint8_t *)pending->payload[i] + at, &word, sizeof(word));
                memcpy((uint8_t *)pending->current[i] + at, &word, sizeof(word));
            }
        }
    }
}
