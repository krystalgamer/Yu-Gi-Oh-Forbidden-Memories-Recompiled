#include "../../types.h"
#include "module_header.h"

#ifdef MEMORIES_PC
/* The PC build reads it in the module's retail image (pinned by name): a gated module keeps no data of its own. */
extern u32 D_80146000;
#elif defined(VERSION_EUROPE)
u32 D_80146000 = 0x0B;
#else
u32 D_80146000 = 0x18;
#endif
