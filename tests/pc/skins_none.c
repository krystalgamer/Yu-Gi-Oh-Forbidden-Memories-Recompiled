/* For the tests of what has mods in it and no picture: no model has a skin (src/pc/models/skins.h). What a manifest asks for is
 * kept, for a test to look at. */
#include "skins_none.h"
#include <stdio.h>
#include <string.h>

SkinsAsked skins_asked;
struct SkinsTold skins_told = {0, 0, ""};

int Skins_Declare(int model, int mod, const char *path, const SkinWish *wish, const char *clips, char *why, int why_size)
{
    skins_asked.model = model;
    skins_asked.mod = mod;
    skins_asked.count++;
    skins_asked.wish = *wish;
    snprintf(skins_asked.path, sizeof(skins_asked.path), "%s", path);
    snprintf(skins_asked.clips, sizeof(skins_asked.clips), "%s", clips);
    if (skins_asked.count == 1) {
        skins_asked.first.wish = *wish;
        memcpy(skins_asked.first.path, skins_asked.path, sizeof(skins_asked.path));
        memcpy(skins_asked.first.clips, skins_asked.clips, sizeof(skins_asked.clips));
    }
    snprintf(why, (size_t)why_size, "%s", strstr(path, "broken") ? "it is no .glb file (glTF Binary)" : "");
    return !why[0];
}
void Skins_Move(int from, int to) { (void)from; (void)to; }
int Skins_Has(int model) { (void)model; return 0; }
int Skins_Fitted(int model) { (void)model; return 1; }
void Skins_FitBody(int model) { (void)model; }
void Skins_Ready(int model) { (void)model; }
void Skins_Place(const SkinBody *body, int index) { (void)body; (void)index; }
int Skins_Of(int mod, uint32_t *triangles, char *why, int why_size)
{
    (void)mod;
    *triangles = skins_told.triangles;
    snprintf(why, (size_t)why_size, "%s", skins_told.why);
    return skins_told.count;
}
