#define _POSIX_C_SOURCE 200809L
#include "scratch.h"
#include "pc/guest/state_io.h"
#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

/* Windows tmpfile() uses the drive root, which CI cannot write. Use the
 * shared Unicode-safe scratch directory and its automatic cleanup. */
static FILE *state_file(void)
{
    static char directory[SCRATCH_MAX];
    static unsigned count;
    char path[SCRATCH_MAX + 32];
    if (!*directory && !scratch_dir(directory, sizeof(directory), "memories-state")) return NULL;
    snprintf(path, sizeof(path), "%s/chunk%u.bin", directory, count++);
    return fopen(path, "w+b");
}

int main(void)
{
    uint32_t number = 0x12345678, length;
    uint8_t flags[2] = {7, 9}, image[42], zero[16] = {0};
    MemoriesStateField fields[] = {{&number, sizeof(number)}, {flags, sizeof(flags)}, {NULL, 0}};
    MemoriesState save = {0, state_file(), NULL, 0};
    MemoriesState load = {1, NULL, image, sizeof(image)};
    size_t size;
    assert(save.file);
    Memories_StateWrite(&save, zero, sizeof(zero));
    assert(!Memories_StateChunk(&save, "fixture", fields, 3));
    assert(!ferror(save.file) && ftell(save.file) == sizeof(image));
    rewind(save.file);
    assert(fread(image, 1, sizeof(image), save.file) == sizeof(image));
    fclose(save.file);
    number = 0;
    memset(flags, 0, sizeof(flags));
    assert(Memories_StateLoading(&load));
    assert(Memories_StateChunk(&load, "fixture", fields, 3));
    assert(number == 0x12345678 && flags[0] == 7 && flags[1] == 9);
    assert(Memories_StateFindChunk(&load, "fixture", &size) == image + 36 && size == 6);
    number = 42;
    load.image_size--;
    assert(!Memories_StateChunk(&load, "fixture", fields, 3) && number == 42);
    load.image_size++;
    length = 5;
    memcpy(image + 32, &length, 4);
    assert(!Memories_StateChunk(&load, "fixture", fields, 3) && number == 42);
    length = UINT32_MAX;
    memcpy(image + 32, &length, 4);
    assert(!Memories_StateFindChunk(&load, "fixture", &size));
    load.image_size = 15;
    assert(!Memories_StateFindChunk(&load, "fixture", &size));
    assert(!Memories_StateLoading(NULL));
    assert(!Memories_StateChunk(NULL, "fixture", fields, 3) && errno == EINVAL);
    fields[0].size = SIZE_MAX;
    assert(!Memories_StateChunk(&load, "fixture", fields, 3) && errno == EINVAL);
    {
        uint8_t sealed[68];
        MemoriesState writer = {0, state_file(), NULL, 0};
        MemoriesState reader = {1, NULL, sealed, sizeof(sealed)};
        MemoriesStateField field = {&number, sizeof(number)};
        assert(writer.file);
        Memories_StateWrite(&writer, zero, sizeof(zero));
        Memories_StateChunk(&writer, "payload", &field, 1);
        assert(!Memories_StateSeal(&writer));
        assert(ftell(writer.file) == sizeof(sealed));
        rewind(writer.file);
        assert(fread(sealed, 1, sizeof(sealed), writer.file) == sizeof(sealed));
        fclose(writer.file);
        assert(Memories_StateIntegrity(&reader));
        sealed[36] ^= 1;
        assert(!Memories_StateIntegrity(&reader));
        sealed[36] ^= 1;
        reader.image_size--;
        assert(!Memories_StateIntegrity(&reader));
    }
    {
        const char *tags[] = {"", "12345678901234", "123456789012345",
                              "1234567890123456", "12345678901234567890"};
        for (size_t i = 0; i < sizeof(tags) / sizeof(tags[0]); ++i) {
            uint8_t tagged[36];
            MemoriesState writer = {0, state_file(), NULL, 0};
            MemoriesState reader = {1, NULL, tagged, sizeof(tagged)};
            size_t tag_length = strlen(tags[i]);
            size_t stored = tag_length < 15 ? tag_length : 15;
            assert(writer.file);
            Memories_StateWrite(&writer, zero, sizeof(zero));
            Memories_StateChunk(&writer, tags[i], NULL, 0);
            rewind(writer.file);
            assert(fread(tagged, 1, sizeof(tagged), writer.file) == sizeof(tagged));
            fclose(writer.file);
            assert(!memcmp(tagged + 16, tags[i], stored));
            for (size_t at = stored; at < 16; ++at) assert(tagged[16 + at] == 0);
            assert(Memories_StateFindChunk(&reader, tags[i], &size) == tagged + 36);
            assert(size == 0);
        }
    }
    {
        /* The memory sink writes what the file sink does, byte for byte, the
         * seal included, through a buffer that has to grow (4 MiB). */
        size_t big = 4u << 20, i, total;
        uint8_t *payload = malloc(big), *from_file, *kept;
        MemoriesState file_sink = {0, state_file(), NULL, 0};
        MemoriesStateMemory memory_sink;
        MemoriesStateField parts[] = {{&number, sizeof(number)}, {payload, 0}, {flags, sizeof(flags)}};
        assert(payload && file_sink.file);
        for (i = 0; i < big; i++) payload[i] = (uint8_t)(i * 31 + i / 509);
        parts[1].size = big;
        Memories_StateMemoryOpen(&memory_sink, NULL, 0);

        for (i = 0; i < 2; i++) {
            MemoriesState *sink = i ? &memory_sink.state : &file_sink;
            Memories_StateWrite(sink, "YFMSTATE", 8);
            Memories_StateWrite(sink, zero, 8);
            assert(!Memories_StateChunk(sink, "first", parts, 3));
            assert(!Memories_StateChunk(sink, "second", parts + 1, 1));
            assert(!Memories_StateChunk(sink, "empty", NULL, 0));
            assert(!Memories_StateSeal(sink));
        }
        total = (size_t)ftell(file_sink.file);
        assert(!memory_sink.failed && memory_sink.used == total && memory_sink.capacity >= total);
        assert(!Memories_StateMemoryFailed(&memory_sink.state) && !Memories_StateMemoryFailed(&file_sink));
        from_file = malloc(total);
        assert(from_file);
        rewind(file_sink.file);
        assert(fread(from_file, 1, total, file_sink.file) == total);
        fclose(file_sink.file);
        assert(!memcmp(from_file, memory_sink.buffer, total));
        {
            MemoriesState reader = {1, NULL, memory_sink.buffer, memory_sink.used};
            assert(Memories_StateIntegrity(&reader));
            assert(Memories_StateFindChunk(&reader, "second", &size) && size == big);
        }
        /* A sink is reused through its buffer: the same bytes again. */
        kept = memory_sink.buffer;
        Memories_StateMemoryOpen(&memory_sink, kept, memory_sink.capacity);
        Memories_StateWrite(&memory_sink.state, "YFMSTATE", 8);
        assert(memory_sink.buffer == kept && memory_sink.used == 8 && !memcmp(kept, from_file, 8));
        /* Running out of memory: the writes after it are dropped and it says so. */
        Memories_StateWrite(&memory_sink.state, zero, SIZE_MAX - 4);   /* more than there is address space */
        assert(memory_sink.failed && Memories_StateMemoryFailed(&memory_sink.state) && memory_sink.used == 8);
        Memories_StateWrite(&memory_sink.state, zero, 8);
        assert(memory_sink.used == 8);
        assert(Memories_StateSeal(&memory_sink.state) == -1);
        {
            MemoriesStateImage image = {memory_sink.buffer, memory_sink.used, memory_sink.capacity};
            Memories_StateImageFree(&image);
            assert(!image.data && !image.size && !image.capacity);
            Memories_StateImageFree(&image);
            Memories_StateImageFree(NULL);
        }
        {
            /* a write whose end is past the address space: refused before any allocation (a real
             * one of half the address space would abort under AddressSanitizer, CI's sanitizers job) */
            MemoriesStateMemory small;
            Memories_StateMemoryOpen(&small, NULL, 0);
            Memories_StateWrite(&small.state, zero, 4);
            Memories_StateWrite(&small.state, zero, SIZE_MAX - 2);
            assert(small.failed && small.used == 4);
            free(small.buffer);
        }
        {
            /* neither a file nor a sink: refused as before */
            MemoriesState none = {0, NULL, NULL, 0};
            assert(!Memories_StateChunk(&none, "x", NULL, 0) && errno == EINVAL);
            assert(!Memories_StateMemoryFailed(&none) && !Memories_StateMemoryFailed(NULL));
        }
        free(from_file);
        free(payload);
    }
    {
        /* A chunk this build has no part for (a state saved by a game with
         * the MIPS interpreter: "mips-stack", or the translated game's
         * "arm64-mips") is passed over: the chunks after it load. */
        uint8_t old[16 + 20 + 8 + 20 + 4], stack[8] = {1, 2, 3, 4, 5, 6, 7, 8};
        uint32_t after = 0xCAFEF00Du;
        MemoriesStateField unknown = {stack, sizeof(stack)}, known = {&after, sizeof(after)};
        MemoriesState writer = {0, state_file(), NULL, 0};
        MemoriesState reader = {1, NULL, old, sizeof(old)};
        assert(writer.file);
        Memories_StateWrite(&writer, zero, sizeof(zero));
        Memories_StateChunk(&writer, "mips-stack", &unknown, 1);
        Memories_StateChunk(&writer, "after", &known, 1);
        rewind(writer.file);
        assert(fread(old, 1, sizeof(old), writer.file) == sizeof(old));
        fclose(writer.file);
        after = 0;
        assert(Memories_StateChunk(&reader, "after", &known, 1) && after == 0xCAFEF00Du);
    }
    puts("State chunks: round trip, field ordering, truncation, layout mismatch, overflow, the memory sink and unknown chunks passed");
    return 0;
}
