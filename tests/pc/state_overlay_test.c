/* The mods' overlay after a state load, on the translated arm64 build.
 *
 * The window draws again only what differs from the calls that drew its
 * canvas last (Mods_OverlayChanges). There mods.c's blocks are on the guest
 * heap, which a state has. A load put the saved bytes back into that list,
 * while its length (a static) and the canvas (sdl.c, the host heap) stayed as
 * they were: calls of the loaded screen passed for drawn, and the old panel's
 * title stayed above the new one's rows. And another session's state, whose
 * blocks are known by their place and size, put one picture's pixels, or its
 * kept stretch, into another's.
 *
 * A script draws one of a few panels, as a card list's mod does. Panels are
 * shown, states saved and loaded, one of them another process's that showed
 * its pictures in another order, and the canvas is always the panel's own
 * picture, drawn whole. */
#define main original_mods_test
#include "mods_test.c"
#undef main
#include "pc/guest/state_io.h"
#include "pc/guest/translated_runtime.h"
#include "pc/guest/translated_state_memory.h"
#include "pc/platform/menu.h"
#include <png.h>
#include <sys/wait.h>

enum { W = 220, H = 150, MOST = 8, PANELS = 9, SLOTS = 3, PICTURES = 3 };

static uint32_t window[W * H], wanted[PANELS][W * H];
static MenuCanvas canvas = {window, W, W, H, 1};
static int in_part, loads;

/* No symbol table, so states stay same-build (translated_state_symbols.c). */
int Memories_SymbolTablePath(char *out, size_t size)
{
    if (out && size) out[0] = 0;
    return -1;
}

static int width(const char *text, int scale) { return (int)strlen(text) * 6 * scale; }

/* The same wherever it is drawn: a frame drawn in part has a view of the canvas. */
static void letters(MenuCanvas *into, int x, int middle, const char *text, uint32_t rgb, int scale)
{
    for (int row = middle - 5 * scale; row < middle + 5 * scale; row++)
        for (int column = x; column < x + width(text, scale); column++)
            if (row >= 0 && row < into->height && column >= 0 && column < into->width && (row - middle + column - x + text[0]) % 3)
                into->pixels[row * into->stride + column] = 0xFF000000u | rgb;
}

static void draw_whole(void)
{
    int x, y, w, h;
    memset(window, 0, sizeof(window));
    Mods_DrawOverlay(&canvas, 1, letters, width, &x, &y, &w, &h);
}

/* A frame, as sdl.c's compose_mods_changes and compose_menu make it. */
static void compose(void)
{
    int rects[4 * MOST], count = Mods_OverlayChanges(&canvas, 1, letters, width, rects, MOST);
    for (int i = 0; i < count; i++)
        for (int row = 0; row < rects[4 * i + 3]; row++)
            memset(window + (rects[4 * i + 1] + row) * W + rects[4 * i], 0, (size_t)rects[4 * i + 2] * 4);
    if (count < 0 || !Mods_RedrawOverlayIn(&canvas, 1, letters, width, rects, count)) draw_whole();
    else in_part += count > 0;
}

static void choose(int panel) { Mods_DamageLife(1, 8000, panel, 0); }

static void check(int panel, const char *what, int step)
{
    for (int i = 0; i < W * H; i++) {
        if (window[i] == wanted[panel][i]) continue;
        fprintf(stderr, "step %d, %s: panel %d at %d,%d is %08x, drawn whole %08x\n", step, what, panel, i % W, i / W,
                window[i], wanted[panel][i]);
        exit(1);
    }
}

static struct { uint8_t *image; long size; int panel; } slots[SLOTS];

static void write_state(FILE *file)
{
    MemoriesState state = {0, file, NULL, 0};
    uint8_t header[16] = {0};
    assert(file);
    Memories_StateWrite(&state, header, sizeof(header));
    assert(!Memories_NativeMemorySave(&state));
}

static void read_state(int slot, int panel, FILE *file)
{
    assert(file && !fseek(file, 0, SEEK_END));
    free(slots[slot].image);
    slots[slot].size = ftell(file);
    slots[slot].image = malloc((size_t)slots[slot].size);
    slots[slot].panel = panel;
    assert(slots[slot].image);
    rewind(file);
    assert(fread(slots[slot].image, 1, (size_t)slots[slot].size, file) == (size_t)slots[slot].size);
}

static void save(int slot, int panel)
{
    FILE *file = tmpfile();
    write_state(file);
    read_state(slot, panel, file);
    fclose(file);
}

/* As translated_state_backend.c's apply(): the blocks, then the mods are told. */
static int load(int slot)
{
    MemoriesState state = {1, NULL, slots[slot].image, (size_t)slots[slot].size};
    char why[160];
    MemoriesNativeMemoryState *pending = Memories_NativeMemoryPrepare(&state, why, sizeof(why));
    assert(pending && !Memories_NativeMemoryApply(pending));
    Memories_NativeMemoryRestorePayloads(pending, 0x100000000ull, 0x100000000ull, 0x1000);
    Memories_NativeMemoryFree(pending);
    Mods_Reset();
    choose(slots[slot].panel);
    loads++;
    return slots[slot].panel;
}

static unsigned rng = 20261225u;
static int below(int n)
{
    rng = rng * 1103515245u + 12345u;
    return (int)((rng >> 8) % (unsigned)n);
}

/* Three of one size, clear in part. */
static void pictures(void)
{
    for (int n = 0; n < PICTURES; n++) {
        uint32_t pixels[16 * 16];
        char path[1024];
        png_image image;
        for (int i = 0; i < 16 * 16; i++)
            pixels[i] = (i / 16 + i % 16 + n * 5) % 12 < 4 ? 0 : 0xFF000000u | 0xC0u << 8 * n | (uint32_t)i;
        memset(&image, 0, sizeof(image));
        image.version = PNG_IMAGE_VERSION;
        image.width = image.height = 16;
        image.format = PNG_FORMAT_BGRA;
        snprintf(path, sizeof(path), "%s/mods/panels/p%d.png", root, n);
        assert(png_image_write_to_file(&image, path, 0, pixels, 0, NULL));
    }
}

/* The session begins, each panel drawn whole once: from the last to the first `backwards`. */
static void begin(int backwards)
{
    MemoriesMemory *memory = calloc(1, sizeof(*memory));
    assert(memory && !GuestRuntime_Bind(memory));
    Settings_Load();
    Mods_Load();
    assert(Mods_Active(0) && !Mods_Failed(0));
    for (int n = 0; n < PANELS; n++) {
        const int panel = backwards ? PANELS - 1 - n : n;
        choose(panel);
        draw_whole();
        memcpy(wanted[panel], window, sizeof(window));
    }
    assert(!Mods_Failed(0));
}

int main(void)
{
    char path[1024];
    int panel, step, status;
    pid_t other;
    FILE *file;
    assert(scratch_dir(root, sizeof(root), "memories-state-overlay"));
    make_dir("mods");
    make_dir("mods/panels");
    write_text("mods/panels/mod.json", "{\"id\":\"panels\",\"script\":\"main.lua\",\"enabled\":true}");
    /* 0: none; 1: a title and a line under it; from 2 on, a title and rows. */
    write_text("mods/panels/main.lua",
               "local panel = 0\n"
               "yfm.on('damage', function(e) panel = e.amount end)\n"
               "local loaded = {}\n"
               "local function picture(n)\n"
               "  loaded[n] = loaded[n] or assert(yfm.draw.load('p' .. n .. '.png'))\n"
               "  return loaded[n]\n"
               "end\n"
               "function overlay()\n"
               "  if panel == 0 then return end\n"
               "  local fill, text, rows = yfm.draw.fill, yfm.draw.text, panel - 1\n"
               "  local w, h = 70 + panel * 14, 38 + rows * 12\n"
               "  fill(6, 6, w, h, 0x102030)\n"
               "  fill(6, 6, w, 18, 0x203040)\n"
               "  fill(6, 6, 1, h, 0x708090)\n"
               "  text(10, 15, 'CARD ' .. panel, 0xFFFFFF, 1)\n"
               "  fill(7, 24, w - 2, 1, 0x506070)\n"
               "  for i = 1, rows do text(10, 20 + i * 12, 'row ' .. i * panel, 0xC0C0C0, 1) end\n"
               "  text(10, 34 + rows * 12, rows == 0 and 'none' or 'more', 0x808080, 1)\n"
               "  yfm.draw.picture(picture(panel % 3), 150, 90, 44, 37)\n"
               "end\n");
    snprintf(path, sizeof(path), "%s/mods", root);
    setenv("MEMORIES_MODS_DIR", path, 1);
    snprintf(path, sizeof(path), "%s/settings.txt", root);
    setenv("MEMORIES_SETTINGS", path, 1);
    pictures();
    snprintf(path, sizeof(path), "%s/other.state", root);
    other = fork();
    assert(other >= 0);
    if (!other) {
        begin(1);
        choose(2);
        draw_whole();
        write_state(file = fopen(path, "wb"));
        _exit(fclose(file) != 0);
    }
    assert(waitpid(other, &status, 0) == other && WIFEXITED(status) && !WEXITSTATUS(status));
    begin(0);
    for (panel = 1; panel < PANELS; panel++) assert(memcmp(wanted[panel], wanted[panel - 1], sizeof(window)));

    /* The other process's, as this one's first load: its pictures stay their own. */
    read_state(0, 2, file = fopen(path, "rb"));
    fclose(file);
    load(0);
    for (panel = 0; panel < PANELS; panel++) {
        choose(panel);
        compose();
        check(panel, "another session's state loaded", panel);
    }

    /* As it was seen: saved over a panel with rows, loaded over one without. */
    choose(panel = 5);
    draw_whole();
    save(0, panel);
    choose(1);
    draw_whole();
    panel = load(0);
    compose();
    check(panel, "loaded", -1);

    for (int slot = 0; slot < SLOTS; slot++) save(slot, panel);
    for (step = 0; step < 3000; step++) {
        const char *what = "shown";
        switch (below(8)) {
        case 0: save(below(SLOTS), panel); what = "saved"; break;
        case 1: panel = load(below(SLOTS)); what = "loaded"; break;
        case 2: draw_whole(); what = "whole"; break; /* the menu changed */
        default: choose(panel = below(PANELS)); break;
        }
        compose();
        check(panel, what, step);
    }
    printf("state overlay: %d loads, %d frames drawn in part, each as drawn whole\n", loads, in_part);
    assert(loads > 200 && in_part > 1000);
    Mods_Shutdown();
    return 0;
}
