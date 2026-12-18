/* The images meshes are textured from (gl_mesh.h): kept on the CPU side, as
 * premultiplied RGBA bytes, until the OpenGL replay makes a texture of one. */
#include "gl_mesh.h"
#include <stdlib.h>
#include <string.h>

#define MAX_IMAGES 1024

typedef struct {
    uint8_t *pixels; /* premultiplied R, G, B, A; NULL: free or empty */
    int width, height;
    unsigned generation;
    int used;        /* handed out */
} Image;

static Image images[MAX_IMAGES];
static unsigned high; /* one past the highest handle handed out */

unsigned GlMesh_ImageNew(void)
{
    unsigned i;
    for (i = 1; i < MAX_IMAGES; i++) {
        if (!images[i].used) {
            images[i].used = 1;
            images[i].generation++;
            if (i >= high) high = i + 1;
            return i;
        }
    }
    return 0;
}

int GlMesh_ImageSet(unsigned image, const uint32_t *argb, int width, int height)
{
    Image *it;
    size_t count, i;
    uint8_t *pixels;
    if (!image || image >= MAX_IMAGES || !images[image].used || !argb || width <= 0 || height <= 0) return 0;
    it = &images[image];
    count = (size_t)width * (size_t)height;
    pixels = malloc(count * 4);
    if (!pixels) return 0;
    for (i = 0; i < count; i++) {
        uint32_t q = argb[i];
        unsigned a = q >> 24, r = q >> 16 & 255, g = q >> 8 & 255, b = q & 255;
        pixels[i * 4 + 0] = (uint8_t)((r * a + 127) / 255);
        pixels[i * 4 + 1] = (uint8_t)((g * a + 127) / 255);
        pixels[i * 4 + 2] = (uint8_t)((b * a + 127) / 255);
        pixels[i * 4 + 3] = (uint8_t)a;
    }
    free(it->pixels);
    it->pixels = pixels;
    it->width = width;
    it->height = height;
    it->generation++;
    return 1;
}

void GlMesh_ImageFree(unsigned image)
{
    Image *it;
    if (!image || image >= MAX_IMAGES || !images[image].used) return;
    it = &images[image];
    free(it->pixels);
    it->pixels = NULL;
    it->width = it->height = 0;
    it->used = 0;
    it->generation++; /* the replay sees the change and drops its texture */
}

const uint8_t *GlMesh_ImagePixels(unsigned image, int *width, int *height, unsigned *generation)
{
    if (image >= MAX_IMAGES) return NULL;
    if (generation) *generation = images[image].generation;
    if (width) *width = images[image].width;
    if (height) *height = images[image].height;
    return images[image].pixels;
}

unsigned GlMesh_ImageCount(void) { return high; }
