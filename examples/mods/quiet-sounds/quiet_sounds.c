/* A code mod that reaches into the game: it puts a function of its own in
 * the place of one of the game's (host->hook), calls the original, and reads
 * a variable of the game's. The names and their headers are the
 * decompilation's (sdk/include). Every sound effect of the menus and the duel
 * is played by SD_SEPlay; here its volume is a percent of what it was. */
#include "types.h"
#include "game/main_services.h"
#include "game/sound.h"
#include "pc/mods/modapi.h"

/* What draws the duel's field. While a duel is on, the game calls it once a
 * frame, as the last of its four services. */
extern void Duel_DrawFieldCards(void);

static const MemoriesModHost *host;
static void (*play_original)(s32 id, s32 volume, s32 pan);

static void play(s32 id, s32 volume, s32 pan)
{
    int in_duel = gMain_apFrameServiceCallbacks[3] == Duel_DrawFieldCards;
    int percent = in_duel ? host->setting(host, "duel", 100) : host->setting(host, "elsewhere", 50);
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    play_original(id, volume * percent / 100, pan);
    host->log(host, "sound %d, %s, volume %d of %d", (int)id, in_duel ? "in a duel" : "elsewhere",
              (int)(volume * percent / 100), (int)volume);
}

int MemoriesModInit(const MemoriesModHost *from, MemoriesMod *mod)
{
    if (from->api < 4) return 0; /* host->hook */
    host = from;
    mod->api = 4;
    return host->hook(host, (void *)SD_SEPlay, (void *)play, (void **)&play_original) != 0;
}
