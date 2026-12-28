#ifndef MEMORIES_PC_PGXP_UNITS_H
#define MEMORIES_PC_PGXP_UNITS_H
/* The game's units that copy a projected corner by hand, or leave a polygon out
 * as not facing us, say so (pgxp.h; src/pc/overrides/model_polygon_drivers.c). */
extern int Pgxp_Positions;
void Pgxp_Copied(const void *to, const void *from);
void Model_FogLeftOut(const void *table, const unsigned short *record, const void *vertices, const void *normals, const void *prim,
                      int corners, const unsigned int *color);
#endif
