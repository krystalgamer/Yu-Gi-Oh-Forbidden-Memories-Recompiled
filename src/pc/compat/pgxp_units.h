#ifndef MEMORIES_PC_PGXP_UNITS_H
#define MEMORIES_PC_PGXP_UNITS_H
/* The game's units that copy a projected corner by hand, or leave a polygon out
 * as not facing us, say so (pgxp.h; src/pc/overrides/model_polygon_drivers.c). */
extern int Pgxp_Positions;
void Pgxp_Copied(const void *to, const void *from);
void Model_FogLeftOut(const void *table, const unsigned short *record, const void *vertices, const void *normals, const void *prim,
                      int corners, const unsigned int *color);
/* The fog drivers' block of `count` records, the packet cursor at `at`: the bytes its polygons would take there if the GPU draws
 * them (src/pc/render/gpu_model.h), or -1, the driver makes them. `prim`: its primitive in the scratchpad, `flags` its mode. */
int Model_FogBlock(int quad, int count, const void *at, const unsigned short *records, const void *vertices, const void *normals,
                   unsigned int color, const void *prim, unsigned int flags);
#endif
