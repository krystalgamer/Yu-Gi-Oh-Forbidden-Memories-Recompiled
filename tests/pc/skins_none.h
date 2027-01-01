#include "pc/models/skins.h"
/* The last model with a .glb that a mod declared, and how many there were. */
typedef struct SkinsAsked {
    int model, mod, count;
    SkinWish wish;
    char path[1024], clips[1024];
    struct {
        SkinWish wish;
        char path[1024], clips[1024];
    } first;
} SkinsAsked;
extern SkinsAsked skins_asked;
/* What Skins_Of answers. */
extern struct SkinsTold {
    int count;
    unsigned triangles;
    const char *why;
} skins_told;
