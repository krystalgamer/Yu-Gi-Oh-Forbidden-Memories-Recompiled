/* The watch over the anti-aliasing a new install on a phone starts with (picture_guard.h), against a phone made of numbers:
 * what the game and the picture cost the CPU, what the picture costs the GPU, and a VBlank every 16.7 ms. The numbers of the
 * Galaxy A22 are those of notes/pc-build.md and of its logs. No clock is read. */
#include "pc/platform/picture_guard.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { BATTLE = 1, STORY = 2, DUEL = 3, LIBRARY = 4, MAP = 5, MENU = 8 };

typedef struct {
    int mode;
    unsigned vblanks;       /* 2 on a screen of 30 frames a second */
    unsigned game, replay;  /* the CPU's time of a frame, us */
    unsigned gpu;           /* the GPU's */
} Screen;

/* A Galaxy A22 at Internal 2x: 2.3 ms of a swap is its own. */
#define SWAP 2300
static const Screen a22_duel = {DUEL, 1, 6000, 3600, 9000}, a22_ten = {DUEL, 1, 7000, 4700, 12500}, a22_map = {MAP, 1, 8000, 5400, 10000},
                    a22_battle = {BATTLE, 2, 9000, 7600, 20000};

static PictureGuard guard;
static double now, due;     /* us; when the frame ends at the earliest */
static double seconds;      /* since the guard began */
static int failed;

static void begin(unsigned good)
{
    PictureGuard_Begin(&guard, good);
    now = due = seconds = 0;
}

/* One frame, `stall` us longer (`waiting`: for the GPU). What the guard says. */
static int frame(const Screen *s, unsigned stall, int waiting)
{
    const double cpu = s->game + s->replay + SWAP, began = now;
    double took = cpu > s->gpu ? cpu : s->gpu, waited = took - s->game - s->replay;
    PictureGuardFrame f;
    took += stall;
    if (waiting) waited += stall;
    due += s->vblanks * (double)PICTURE_GUARD_VBLANK;
    now += took;
    if (now < due) now = due;
    else if (now > due + 4.0 * PICTURE_GUARD_VBLANK) due = now;     /* the clock drops what it owes past that */
    f.mode = s->mode;
    f.vblanks = s->vblanks;
    f.interval_us = (unsigned)(now - began);
    f.waited_us = (unsigned)waited;
    seconds += (now - began) / 1e6;
    return PictureGuard_Frame(&guard, &f);
}

/* `for_seconds` of a screen; ends when the guard has decided. */
static int play(const Screen *s, double for_seconds)
{
    const double until = seconds + for_seconds;
    int said = PICTURE_GUARD_ON;
    while (seconds < until && said == PICTURE_GUARD_ON) said = frame(s, 0, 0);
    return said;
}

static Screen slower(const Screen *s, double cpu, double gpu)
{
    Screen out = *s;
    out.game = (unsigned)(s->game * cpu);
    out.replay = (unsigned)(s->replay * cpu);
    out.gpu = (unsigned)(s->gpu * gpu);
    return out;
}

static void check(const char *what, int said, int wanted)
{
    static const char *const words[] = {"goes on", "proved", "off"};
    if (said == wanted) return;
    fprintf(stderr, "picture_guard_test: %s: %s, not %s (after %.0f s)\n", what, words[said], words[wanted], seconds);
    failed = 1;
}

static void check_true(const char *what, int is)
{
    if (is) return;
    fprintf(stderr, "picture_guard_test: %s (after %.1f s, %u good windows)\n", what, seconds, guard.good);
    failed = 1;
}

static void a_start(void)
{
    check_true("a fresh mark keeps it", !PictureGuard_Refuses(1, 0, 1, 0) && !PictureGuard_Refuses(1, 0, 1, 1));
    check_true("a run that died with it", PictureGuard_Refuses(2, 0, 1, 0) != NULL);
    check_true("a run that died in the first pictures", PictureGuard_Refuses(1, 1, 1, 0) != NULL);
    check_true("no OpenGL picture", PictureGuard_Refuses(1, 0, 0, 0) != NULL);
    check_true("renderbuffers", PictureGuard_Refuses(1, 0, 1, -1) != NULL);
}

static void phones(void)
{
    Screen s;
    int i, said;
    const Screen *const all[] = {&a22_duel, &a22_ten, &a22_map, &a22_battle};
    for (i = 0; i < 4; i++) {
        begin(0);
        check("the A22 as it is", play(all[i], 600), PICTURE_GUARD_ON);
        /* A CPU that is too slow, with or without anti-aliasing: the map first. */
        s = slower(all[i], 1.5, 1);
        begin(0);
        check("a CPU half as slow again", play(&s, 600), PICTURE_GUARD_ON);
        s = slower(all[i], 1, 2);
        begin(0);
        said = play(&s, 60);
        check("a GPU of half the speed", said, PICTURE_GUARD_OFF);
        check_true("it took 10 windows after the first seconds, no more than half a minute", seconds > 24.9 && seconds < 31);
    }
    s = slower(&a22_map, 1.2, 1);
    begin(0);
    check("the map on a CPU a fifth slower", play(&s, 600), PICTURE_GUARD_ON);
    check_true("...where it is behind", guard.good == 0 && guard.score[MAP] == 0);
    /* The A22 with renderbuffers, 46.5 ms; one that takes a fifth of a second. */
    s = slower(&a22_ten, 1, 46.5 / 12.5);
    begin(0);
    check("renderbuffers' pace", play(&s, 60), PICTURE_GUARD_OFF);
    s.gpu = 200000;
    begin(0);
    check("five frames a second", play(&s, 60), PICTURE_GUARD_OFF);
    /* Both too slow: in doubt, off. */
    s = slower(&a22_ten, 1.6, 2.2);
    begin(0);
    check("neither keeps up", play(&s, 60), PICTURE_GUARD_OFF);
    /* A tenth over, and a hundredth, which nobody sees. */
    s = a22_ten;
    s.gpu = 18400;
    begin(0);
    check("54 frames a second", play(&s, 60), PICTURE_GUARD_OFF);
    s.gpu = 16900;
    begin(0);
    check("59 frames a second", play(&s, 600), PICTURE_GUARD_ON);
    /* The CPU duelist thinks until its frame is over, and the picture comes on top. */
    s = a22_duel;
    s.game = 15200;
    begin(0);
    check("a duelist that thinks for a minute", play(&s, 60), PICTURE_GUARD_ON);
}

/* A battle at the game's own 30 frames a second, whose GPU has 33 ms. */
static void battles(void)
{
    Screen s = a22_battle;
    s.gpu = 31000;
    begin(0);
    check("a battle that uses its two VBlanks", play(&s, 600), PICTURE_GUARD_ON);
    check_true("...in time", guard.good > 200);
    s.gpu = 40000;
    begin(0);
    check("a battle at 25", play(&s, 60), PICTURE_GUARD_OFF);
}

static void moments(void)
{
    Screen hot = slower(&a22_ten, 1, 2), slow_battle = a22_battle;
    int i, at, said = PICTURE_GUARD_ON;
    /* A driver that lets eleven frames pass and then waits a second for them all. */
    begin(0);
    for (i = 0; i < 60 * 120 && said == PICTURE_GUARD_ON; i++) said = frame(&a22_duel, i % 12 ? 0 : 1000000, 1);
    check("a second of waiting every twelve frames", said, PICTURE_GUARD_OFF);
    begin(0);
    for (said = i = 0; i < 60 * 120 && said == PICTURE_GUARD_ON; i++) said = frame(&a22_duel, i % 19 ? 0 : 100000, 1);
    check("a tenth of one every nineteen", said, PICTURE_GUARD_OFF);
    begin(0);
    for (said = i = 0; i < 60 * 120 && said == PICTURE_GUARD_ON; i++) said = frame(&a22_duel, i % 12 ? 0 : 1000000, 0);
    check("a second of a script's every twelve frames", said, PICTURE_GUARD_ON);
    said = PICTURE_GUARD_ON;
    /* One long frame every two seconds: loading, a shader, a save, a mod; also when it is the GPU's. */
    begin(0);
    for (i = 0; i < 60 * 600 && said == PICTURE_GUARD_ON; i++) said = frame(&a22_ten, i % 120 ? 0 : 400000, i & 1);
    check("a hitch every two seconds", said, PICTURE_GUARD_ON);
    check_true("...is one late frame, and its window in time", guard.good > 200);
    /* The first seconds: every other frame builds a shader. */
    begin(0);
    for (i = 0; i < 120; i++) frame(&a22_ten, i & 1 ? 0 : 60000, 1);
    check("shaders built at the start", play(&a22_ten, 60), PICTURE_GUARD_ON);
    check_true("...count for nothing", guard.score[DUEL] == 0);
    /* A phone hot for a moment, now and then. */
    begin(0);
    for (i = 0; i < 20 && said == PICTURE_GUARD_ON; i++) {
        said = play(&hot, 14);
        if (said == PICTURE_GUARD_ON) said = play(&a22_ten, 30);
    }
    check("14 slow seconds in 44", said, PICTURE_GUARD_ON);
    /* But hot for longer than it is not. */
    begin(0);
    for (i = 0; i < 20 && said == PICTURE_GUARD_ON; i++) {
        said = play(&hot, 8);
        if (said == PICTURE_GUARD_ON) said = play(&a22_ten, 3);
    }
    check("8 slow seconds in 11", said, PICTURE_GUARD_OFF);
    said = PICTURE_GUARD_ON;
    /* Slow in the battles alone, each too short to say it: they add up, whatever the duel between them does. */
    slow_battle.gpu = 45000;
    begin(0);
    for (i = 0; i < 6 && said == PICTURE_GUARD_ON; i++) {
        said = play(&slow_battle, 9);
        if (said == PICTURE_GUARD_ON) said = play(&a22_duel, 60);
    }
    check("battles that are slow, a duel that is not", said, PICTURE_GUARD_OFF);
    /* Screens that change before anything can be said, and what is not play (the caller leaves). */
    begin(0);
    said = PICTURE_GUARD_ON;
    for (i = 0; i < 300 && said == PICTURE_GUARD_ON; i++) {
        hot.mode = i & 1 ? DUEL : MENU;
        said = play(&hot, 1.5);
    }
    check("another screen every 1.5 seconds", said, PICTURE_GUARD_ON);
    hot.mode = DUEL;
    begin(0);
    said = PICTURE_GUARD_ON;
    for (i = 0; i < 300 && said == PICTURE_GUARD_ON; i++) {
        PictureGuard_Leave(&guard, PICTURE_GUARD_SETTLE_OTHER);
        for (at = 0; at < 60 && said == PICTURE_GUARD_ON; at++) said = frame(&hot, 0, 0);
    }
    check("a menu opened every 2 seconds", said, PICTURE_GUARD_ON);
    begin(0);
    play(&a22_duel, 20);
    PictureGuard_Leave(&guard, PICTURE_GUARD_SETTLE_START);
    PictureGuard_Leave(&guard, PICTURE_GUARD_SETTLE_OTHER);
    i = (int)guard.good;
    play(&hot, 4.5);
    check_true("the seconds after the app's return are not looked at", guard.score[DUEL] == 0 && (int)guard.good == i);
}

static void proof(void)
{
    Screen menu = a22_duel;
    int i;
    begin(0);
    menu.mode = MENU;
    check("the menus prove nothing", play(&menu, 7200), PICTURE_GUARD_ON);
    menu.mode = LIBRARY;
    check("nor the Library", play(&menu, 7200), PICTURE_GUARD_ON);
    check_true("...nothing at all", guard.good == 0);
    check("nor duels alone", play(&a22_duel, 7200), PICTURE_GUARD_ON);
    check_true("...which get as far as they can", guard.good == PICTURE_GUARD_PROOF - PICTURE_GUARD_PROOF_BATTLE);
    check("a minute of battles does", play(&a22_battle, 70), PICTURE_GUARD_PROVED);
    begin(0);
    check("half an hour of the map and duels, less a minute", play(&a22_map, 1680), PICTURE_GUARD_ON);
    begin(PICTURE_GUARD_PROOF - 2); /* from another run */
    check("another run's proof goes on", play(&a22_battle, 12), PICTURE_GUARD_PROVED);
    /* A slow window takes a minute of it back. */
    begin(500);
    {
        Screen slow = slower(&a22_ten, 1, 2);
        play(&slow, 9.5);
    }
    check_true("two slow windows", guard.score[DUEL] == 2 && guard.good == 440);
    begin(10);
    for (i = 0; i < 2; i++) {
        Screen slow = slower(&a22_ten, 1, 2);
        play(&slow, 8);
    }
    check_true("...no less than none", guard.good == 0);
}

int main(void)
{
    a_start();
    phones();
    battles();
    moments();
    proof();
    if (failed) return 1;
    puts("picture_guard_test: passed");
    return 0;
}
