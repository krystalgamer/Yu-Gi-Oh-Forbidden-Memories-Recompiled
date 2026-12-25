/* Exercise the actual save-state chunk reader and mod compatibility preflight. */
#include "pc/compat/fs.h"
#include "../../src/pc/guest/state_subsystems.c"
#include "../../src/pc/guest/state_io.c"
#include <assert.h>
static unsigned test_signature = 12345, test_version = 1;
static int state_registered = 1;
static int reordered;
static unsigned payload[2] = {7, 11};
static unsigned other_payload[2] = {13, 17};
unsigned Mods_Signature(void) { return test_signature; }
int Mods_Count(void) { return 3; }
int Mods_Active(int owner) { return owner == 0 || owner == 2; }
const char *Mods_Id(int owner) { return (owner == 0) != reordered ? "alpha" : "beta"; }
void Mods_VisitState(void (*visit)(int, void *, size_t, unsigned, void *), void *context)
{
    if (state_registered) {
        visit(reordered ? 2 : 0, payload, sizeof(payload), test_version, context);
        visit(reordered ? 0 : 2, other_payload, sizeof(other_payload), test_version, context);
    }
}
/* The mods' packet area (mod_packets.c): what a load asked room for, and the answer. */
static uint32_t asked_physical, asked_size;
static int asked, room;
int Memories_ReserveModPackets(uint32_t physical, uint32_t size)
{
    asked++;
    asked_physical = physical;
    asked_size = size;
    return room;
}
/* A load asks for the packets a state holds, and is refused without room for them; a state with none asks nothing. */
static void packets_checked(void)
{
    MemoriesStateMemory sink;
    MemoriesState load;
    uint32_t physical = 0x00900000u;
    unsigned char packets[12] = {0};
    MemoriesStateField fields[] = {{&physical, sizeof(physical)}, {packets, sizeof(packets)}};
    Memories_StateMemoryOpen(&sink, NULL, 0);
    Memories_StateWrite(&sink.state, "YFMSTATE00000000", 16);
    load = (MemoriesState){1, NULL, sink.buffer, sink.used};
    assert(Memories_StateCompatiblePackets(&load) && !asked);
    Memories_StateChunk(&sink.state, "mod-packets", fields, 2);
    load = (MemoriesState){1, NULL, sink.buffer, sink.used};
    assert(!Memories_StateCompatiblePackets(&load) && asked == 1);
    assert(asked_physical == physical && asked_size == sizeof(packets));
    room = 1;
    assert(Memories_StateCompatiblePackets(&load));
    free(sink.buffer);
}
static int effect[2], effect_known = 1, taken_count;
static uint32_t pads_taken[2][2] = {{5, 0x6000}, {6, 0x10001}}, pads_loaded[2][2];
void *Mods_EffectState(unsigned *size) { *size = sizeof(effect); return effect; }
void Mods_LeaveEffectOut(int left_out) { effect_known = left_out >= 0; }
unsigned Mods_TakenPadsSave(uint32_t (*out)[2], unsigned room)
{
    assert(room >= 2);
    memcpy(out, pads_taken, sizeof(pads_taken));
    return (unsigned)taken_count;
}
void Mods_TakenPadsLoad(uint32_t (*from)[2], unsigned count)
{
    taken_count = (int)count;
    memcpy(pads_loaded, from, count * sizeof(*from));
}
/* The scripts' parts of a state: a state from before has none, which is no answer and no button. */
static void script_chunks(const char *path)
{
    for (int count = 0; count <= 2; count += 2) {
        MemoriesState state = {0, NULL, NULL, 0};
        unsigned char image[256];
        state.file = fopen(path, "wb");
        assert(state.file && fwrite("YFMSTATE00000000", 1, 16, state.file) == 16);
        effect[0] = 337, effect[1] = 1, taken_count = count;
        script_parts(&state);
        fclose(state.file);
        state.file = fopen(path, "rb");
        assert(state.file);
        state.image_size = fread(image, 1, sizeof(image), state.file);
        fclose(state.file);
        state.loading = 1, state.image = image;
        effect[0] = effect[1] = 0, taken_count = 9;
        script_parts(&state);
        assert(effect_known && effect[0] == 337 && effect[1] == 1 && taken_count == count);
        assert(!count || !memcmp(pads_loaded, pads_taken, sizeof(pads_taken)));
        state.image_size = 16, taken_count = 9;
        script_parts(&state);
        assert(!effect_known && !taken_count);
        effect_known = 1;
    }
}
int main(int argc, char **argv)
{
    const char *path;
    assert(argc == 2);
    path = argv[1];
    script_chunks(path);
    MemoriesState state = {0, NULL, NULL, 0};
    unsigned signature = test_signature;
    MemoriesStateField fields = {&signature, sizeof(signature)};
    unsigned char image[256];
    size_t length;
    state.file = fopen(path, "wb");
    assert(state.file);
    assert(fwrite("YFMSTATE00000000", 1, 16, state.file) == 16);
    Memories_StateChunk(&state, "mod-set", &fields, 1);
    Mods_VisitState(mod_state_visit, &state);
    fclose(state.file);
    state.file = fopen(path, "rb");
    assert(state.file);
    length = fread(image, 1, sizeof(image), state.file);
    fclose(state.file);
    state.loading = 1;
    state.image = image;
    state.image_size = length;
    assert(Memories_StateCompatibleMods(&state));
    payload[0] = 99;
    Mods_VisitState(mod_state_visit, &state);
    assert(payload[0] == 7);
    reordered = 1;
    payload[0] = other_payload[0] = 99;
    assert(Memories_StateCompatibleMods(&state));
    Mods_VisitState(mod_state_visit, &state);
    assert(payload[0] == 7 && other_payload[0] == 13);
    test_signature++;
    payload[0] = 99;
    assert(!Memories_StateCompatibleMods(&state));
    assert(payload[0] == 99);
    test_signature--;
    test_version++;
    assert(!Memories_StateCompatibleMods(&state));
    test_version--;
    state.image_size = length - 1;
    assert(!Memories_StateCompatibleMods(&state));
    state.image_size = 16;
    assert(!Memories_StateCompatibleMods(&state));
    state_registered = 0;
    test_signature = 2166136261u;
    assert(Memories_StateCompatibleMods(&state));
    packets_checked();
    remove(path);
    return 0;
}
