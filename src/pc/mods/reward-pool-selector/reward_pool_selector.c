
#include "types.h"
#include "pc/mods/modapi.h"
#include "game/duel_rewards.h"

#define PAD_SELECT  0x0001u
#define PAD_RIGHT   0x0020u
#define PAD_LEFT    0x0080u
#define PAD_CIRCLE  0x2000u
#define PAD_CROSS   0x4000u

#define POOL_POW 0
#define POOL_B   1
#define POOL_TEC 2

#define SELECTOR_KEYS \
    (PAD_SELECT | PAD_LEFT | PAD_RIGHT | PAD_CROSS | PAD_CIRCLE)

static const MemoriesModHost *g_host;

static s32 (*g_original_select_drop)(s32 pool_index);

static int g_hook_token;
static int g_input_token;

static volatile int g_selected_pool;
static volatile int g_selector_open;
static volatile unsigned g_overlay_version;
static volatile int g_save_pending;

static unsigned g_previous_pad;

static const char *pool_name(int pool)
{
    switch (pool) {
    case POOL_POW: return "S/A-POW";
    case POOL_B:   return "B/C/D";
    default:       return "S/A-TEC";
    }
}

static s32 selector_select_drop(s32 pool_index)
{
    if (g_original_select_drop == 0)
        return 0;

    return g_original_select_drop(
        g_selected_pool >= POOL_POW && g_selected_pool <= POOL_TEC
            ? g_selected_pool
            : pool_index
    );
}

static void selector_input(MemoriesModEvent *event)
{
    unsigned bits;
    unsigned pressed;
    int was_open;

    if (event->phase != MEMORIES_BEFORE || event->a != 0)
        return;

    bits = (unsigned)event->b & 0xffffu;
    pressed = bits & ~g_previous_pad;
    g_previous_pad = bits;

    was_open = g_selector_open;

    if (pressed & PAD_SELECT) {
        g_selector_open = !g_selector_open;
        g_overlay_version++;
    }

    if (g_selector_open) {
        if (pressed & PAD_LEFT) {
            g_selected_pool =
                (g_selected_pool + 2) % 3;
            g_save_pending = 1;
            g_overlay_version++;
        }

        if (pressed & PAD_RIGHT) {
            g_selected_pool =
                (g_selected_pool + 1) % 3;
            g_save_pending = 1;
            g_overlay_version++;
        }

        if (pressed & (PAD_CROSS | PAD_CIRCLE)) {
            g_selector_open = 0;
            g_overlay_version++;
        }
    }

    if (was_open || g_selector_open || (pressed & PAD_SELECT)) {
        event->result = (int)(bits & ~SELECTOR_KEYS);
        event->handled = 1;
    }
}

static void selector_frame(void)
{
    if (g_save_pending) {
        g_save_pending = 0;
        g_host->set_setting(
            g_host, "pool", g_selected_pool
        );
    }
}

static unsigned selector_overlay_signature(void)
{
    return g_overlay_version;
}

static void selector_overlay(void)
{
    int width, height, scale;
    int x, y, panel_width;
    int i;

    if (!g_selector_open)
        return;

    g_host->overlay_size(
        g_host, &width, &height, &scale
    );

    panel_width = 230 * scale;
    x = (width - panel_width) / 2;
    y = height / 2 - 48 * scale;

    g_host->fill(
        g_host, x, y, panel_width, 96 * scale,
        0x101820, 225
    );

    g_host->draw_text(
        g_host, x + 12 * scale, y + 17 * scale,
        "REWARD POOL", 0xffffff, scale
    );

    for (i = 0; i < 3; i++) {
        g_host->draw_text(
            g_host,
            x + 18 * scale,
            y + (42 + i * 19) * scale,
            pool_name(i),
            i == g_selected_pool ? 0xffff40 : 0xffffff,
            scale
        );
    }

    g_host->draw_text(
        g_host, x + 12 * scale, y + 88 * scale,
        "LEFT/RIGHT: SELECT   X/O: CONFIRM",
        0xb0c0d0, scale
    );
}

static void selector_shutdown(void)
{
    if (g_input_token)
        g_host->unsubscribe(g_host, g_input_token);

    if (g_hook_token)
        g_host->unhook(g_host, g_hook_token);
}

int MemoriesModInit(
    const MemoriesModHost *from,
    MemoriesMod *mod
)
{
    if (from == 0 || from->api < 4)
        return 0;

    g_host = from;

    g_selected_pool = from->setting(
        from, "pool", POOL_POW
    );

    if (g_selected_pool < POOL_POW ||
        g_selected_pool > POOL_TEC)
        g_selected_pool = POOL_POW;

    g_selector_open = 0;
    g_previous_pad = 0;
    g_overlay_version = 1;
    g_save_pending = 0;

    g_original_select_drop = 0;

    g_hook_token = from->hook(
        from,
        (void *)Duel_SelectCardDrop,
        (void *)selector_select_drop,
        (void **)&g_original_select_drop
    );

    if (!g_hook_token)
        return 0;

    g_input_token = from->subscribe(
        from, MEMORIES_EVENT_INPUT, 0, selector_input
    );

    if (!g_input_token)
        return 0;

    mod->api = 4;
    mod->name = "Reward Pool Selector";
    mod->frame = selector_frame;
    mod->overlay = selector_overlay;
    mod->overlay_signature = selector_overlay_signature;
    mod->shutdown = selector_shutdown;

    return 1;
}
