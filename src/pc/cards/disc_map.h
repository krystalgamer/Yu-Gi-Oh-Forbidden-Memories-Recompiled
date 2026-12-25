#ifndef MEMORIES_PC_CARDS_DISC_MAP_H
#define MEMORIES_PC_CARDS_DISC_MAP_H
/* The disc's own campaign map, whatever the mods of this run change: the
 * table of sixteen places (src/overlays/overworld/location_table.c) as each
 * of the two overworld packages of WA_MRG has it, before and after the coup.
 * A mod changes it by "data" patches over these bytes, and the one being
 * edited may be on: read from the disc image itself (disc.h
 * Memories_DiscReadOriginal), not as the game reads it. */
#define DISC_MAP_WA_PATH "\\DATA\\WA_MRG.MRG;1"
#define DISC_MAP_PACKAGES 2
#define DISC_MAP_BEFORE 8153     /* the package's first sector, before the coup */
#define DISC_MAP_AFTER 8311      /* and after it */
#define DISC_MAP_IDENTIFIER 0x14 /* the overworld module's first word */
#define DISC_MAP_TABLE 0x11A8    /* the table in the package */
#define DISC_MAP_BYTES (16 * 66) /* sixteen records */

/* The table of package `which` (0 before, 1 after), DISC_MAP_BYTES bytes, or
 * NULL when the disc cannot be read or is another: both packages are the
 * overworld module's, or none is given. Read once, kept until DiscMap_Reset. */
const unsigned char *DiscMap_Table(int which);
void DiscMap_Reset(void);
#endif
