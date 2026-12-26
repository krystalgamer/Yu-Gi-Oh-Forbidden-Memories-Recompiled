/* The mod system for state_overlay_test.c, its blocks on the guest heap and
 * the session's, as the translated arm64 build has them (SESSION_HEAP_UNITS,
 * tools/pc/build_arm64.py). */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include <stddef.h>
#include <stdlib.h>
#include <sys/mman.h>
#ifndef MAP_FIXED_NOREPLACE /* Darwin has none; compat/mman.h gives the translated build one */
#define MAP_FIXED_NOREPLACE 0x40000000
#endif
void *GuestRuntime_session_malloc(size_t length);
void *GuestRuntime_session_calloc(size_t count, size_t length);
void *GuestRuntime_session_realloc(void *pointer, size_t length);
void GuestRuntime_free(void *pointer);
#define malloc GuestRuntime_session_malloc
#define calloc GuestRuntime_session_calloc
#define realloc GuestRuntime_session_realloc
#define free GuestRuntime_free
#undef _POSIX_C_SOURCE
#undef _DEFAULT_SOURCE
#include "pc/mods/mods.c"
