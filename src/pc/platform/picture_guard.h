#ifndef MEMORIES_PC_PICTURE_GUARD_H
#define MEMORIES_PC_PICTURE_GUARD_H
/* The anti-aliasing a new install on a phone starts with (settings.h, SETTINGS_MSAA_MARK), while it is the game's own
 * choice: whether it may stay, and whether the phone keeps its pace with it. Decisions alone, from the numbers they are
 * given: menu.c has the marks, the save and the notice, sdl.c and libetc.c the times. notes/pc-build.md, "What a new
 * install starts at", says why each number is what it is. */

/* A VBlank at 59.94 Hz, in microseconds. */
#define PICTURE_GUARD_VBLANK 16683
/* Times not looked at: after the start and the app's return from the background, after another screen, and after
 * something that is not play (a menu, a notice, another speed). */
#define PICTURE_GUARD_SETTLE_START 5000000
#define PICTURE_GUARD_SETTLE_SCREEN 2000000
#define PICTURE_GUARD_SETTLE_OTHER 1000000
/* What proves it: windows of two seconds in time, half an hour, the last minute of them in 3D battles. */
#define PICTURE_GUARD_PROOF 900
#define PICTURE_GUARD_PROOF_BATTLE 30

enum { PICTURE_GUARD_ON, PICTURE_GUARD_PROVED, PICTURE_GUARD_OFF };
enum { PICTURE_GUARD_NO_WINDOW, PICTURE_GUARD_GOOD, PICTURE_GUARD_CPU, PICTURE_GUARD_SLOW };

typedef struct {
    int mode;               /* the game's mode (game/main_modes.h), the flags left out */
    unsigned interval_us;   /* from the last frame's end to this one's, the wait for the VBlank in it */
    unsigned vblanks;       /* how many it should take: 1, or 2 on the game's screens of 30 frames a second */
    unsigned waited_us;     /* of the picture's replay, copy and swap, the time in which this thread did not run */
} PictureGuardFrame;

typedef struct {
    unsigned good;          /* windows in time so far, over all runs */
    int score[32];          /* a mode's slow windows, less its good ones */
    int mode;               /* the last frame's, -1 for none */
    long long settle_us;    /* to leave out yet */
    long long time_us, due_us, over_us, waited_us;   /* the window so far */
    unsigned frames, late;
    int window;             /* what the last frame ended: PICTURE_GUARD_GOOD and so on */
    unsigned window_frames, window_late, window_over, window_waited;   /* its frames, the late ones, its thousandths behind, a late one's wait */
} PictureGuard;

/* Whether a start keeps the anti-aliasing. `mark` is the settings file's: 1, or 2 when the last run ended while it drew
 * with it; `tried_2x`: the last run ended in a new install's first pictures; `picture`: there is an OpenGL picture;
 * `way`: GlPicture_SamplesWay. Why not, or NULL. */
const char *PictureGuard_Refuses(int mark, int tried_2x, int picture, int way);
void PictureGuard_Begin(PictureGuard *guard, unsigned good);
/* Something that is not play was up, or will be: the window so far is dropped, and at least `us` more. */
void PictureGuard_Leave(PictureGuard *guard, unsigned us);
/* A frame of play drawn with the samples: PICTURE_GUARD_ON, _PROVED or _OFF. */
int PictureGuard_Frame(PictureGuard *guard, const PictureGuardFrame *frame);
#endif
