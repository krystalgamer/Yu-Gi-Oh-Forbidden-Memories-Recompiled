#include "../../types.h"
#include "module_header.h"

/* The credits package word: PAL builds it into the model_intro images. */
#ifdef MEMORIES_PC
/* The PC build reads it in the module's retail image (pinned by name): a gated module keeps no data of its own. */
extern u32 D_80180000;
#elif defined(VERSION_EUROPE)
u32 D_80180000 = 0x34;
#else
u32 D_80180000 = 0x10;
#endif
