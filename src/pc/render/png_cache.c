/* PNG files for card drawing (png_cache.h), decoded on a worker thread: a layout mod's frame (a 900 x 1300 picture
 * takes tens of milliseconds to decode) or a variant's art is asked for the first time the frame a styled card is
 * drawn, and the game must not wait for it. They are kept in a small table, the least recently used let go (only the
 * main thread lets one go or reads one). */
#include "png_cache.h"
#include <png.h>
#include <pthread.h>
#include "pc/compat/signal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pc/compat/fs.h"   /* file names are UTF-8 on every platform */

typedef struct {
    char path[1024];
    uint32_t *argb;
    int w, h;
    unsigned used;
    int state; /* 0 free, 1 asked for (the worker has it), 2 ready, 3 failed */
} PngKept;
enum { PNG_KEPT = 24 };
static PngKept png_kept[PNG_KEPT];
static unsigned png_clock;
static pthread_mutex_t png_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t png_wake = PTHREAD_COND_INITIALIZER;
static int png_started;

int PngCache_Load(const char *path, uint32_t **argb, int *w, int *h)
{
    png_image image;
    FILE *file;
    unsigned char *rgba;
    size_t n, count;
    memset(&image, 0, sizeof(image));
    image.version = PNG_IMAGE_VERSION;
    file = fopen(path, "rb");
    if (!file) return 0;
    if (!png_image_begin_read_from_stdio(&image, file)) {
        fclose(file);
        return 0;
    }
    image.format = PNG_FORMAT_RGBA;
    rgba = (unsigned char *)malloc(PNG_IMAGE_SIZE(image));
    if (!rgba || !png_image_finish_read(&image, NULL, rgba, 0, NULL)) {
        free(rgba);
        fclose(file);
        png_image_free(&image);
        return 0;
    }
    fclose(file);
    count = (size_t)image.width * (size_t)image.height;
    *argb = (uint32_t *)malloc(count * sizeof(uint32_t));
    if (!*argb) {
        free(rgba);
        png_image_free(&image);
        return 0;
    }
    for (n = 0; n < count; n++) (*argb)[n] = (uint32_t)rgba[n * 4 + 3] << 24 | (uint32_t)rgba[n * 4] << 16 | (uint32_t)rgba[n * 4 + 1] << 8 | rgba[n * 4 + 2];
    *w = (int)image.width;
    *h = (int)image.height;
    free(rgba);
    png_image_free(&image);
    return 1;
}

static void *png_worker(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&png_lock);
    for (;;) {
        int i, slot = -1;
        char path[1024];
        uint32_t *argb = NULL;
        int w = 0, h = 0, ok;
        for (i = 0; i < PNG_KEPT; i++)
            if (png_kept[i].state == 1) {
                slot = i;
                break;
            }
        if (slot < 0) {
            pthread_cond_wait(&png_wake, &png_lock);
            continue;
        }
        snprintf(path, sizeof(path), "%s", png_kept[slot].path);
        pthread_mutex_unlock(&png_lock);
        ok = PngCache_Load(path, &argb, &w, &h);
        pthread_mutex_lock(&png_lock);
        if (!strcmp(png_kept[slot].path, path) && png_kept[slot].state == 1) { /* still the one asked for (the table is the main thread's to change: it never lets go of an entry being decoded) */
            png_kept[slot].argb = ok ? argb : NULL;
            png_kept[slot].w = w;
            png_kept[slot].h = h;
            png_kept[slot].state = ok ? 2 : 3;
        } else {
            free(argb);
        }
    }
    return NULL;
}

const uint32_t *PngCache_Get(const char *path, int *w, int *h, int *pending)
{
    int i, slot = -1;
    if (!path || !*path || strlen(path) >= sizeof(png_kept[0].path)) return NULL; /* cut, it would never be found again */
    png_clock++;
    pthread_mutex_lock(&png_lock);
    for (i = 0; i < PNG_KEPT; i++)
        if (png_kept[i].state && !strcmp(png_kept[i].path, path)) {
            const int state = png_kept[i].state;
            png_kept[i].used = png_clock;
            pthread_mutex_unlock(&png_lock);
            if (state == 1) *pending = 1;
            if (state != 2) return NULL;
            *w = png_kept[i].w;
            *h = png_kept[i].h;
            return png_kept[i].argb;
        }
    for (i = 0; i < PNG_KEPT; i++) {
        if (!png_kept[i].state) {
            slot = i;
            break;
        }
        if (slot < 0 || png_kept[i].used < png_kept[slot].used) slot = i;
    }
    /* Only the oldest goes (the pixels of the others are promised still); while it is being decoded, none does. */
    if (png_kept[slot].state == 1) {
        pthread_mutex_unlock(&png_lock);
        *pending = 1;
        return NULL;
    }
    free(png_kept[slot].argb);
    png_kept[slot].argb = NULL;
    snprintf(png_kept[slot].path, sizeof(png_kept[slot].path), "%s", path);
    png_kept[slot].used = png_clock;
    png_kept[slot].state = 1;
    if (!png_started) {
        pthread_t thread;
        sigset_t all, previous;
        /* The timer signal is the game's interrupt and must stay on the main thread (texture_pack.c). */
        sigfillset(&all);
        pthread_sigmask(SIG_BLOCK, &all, &previous);
        png_started = pthread_create(&thread, NULL, png_worker, NULL) == 0;
        pthread_sigmask(SIG_SETMASK, &previous, NULL);
        if (png_started) pthread_detach(thread);
    }
    pthread_cond_signal(&png_wake);
    pthread_mutex_unlock(&png_lock);
    if (!png_started) { /* no thread: decoded here */
        uint32_t *argb = NULL;
        int dw = 0, dh = 0;
        if (PngCache_Load(path, &argb, &dw, &dh)) {
            png_kept[slot].argb = argb;
            png_kept[slot].w = *w = dw;
            png_kept[slot].h = *h = dh;
            png_kept[slot].state = 2;
            return argb;
        }
        png_kept[slot].state = 3;
        return NULL;
    }
    *pending = 1;
    return NULL;
}
