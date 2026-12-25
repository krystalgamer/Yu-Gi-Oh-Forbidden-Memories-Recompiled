#ifndef MEMORIES_MOD_LINK_H
#define MEMORIES_MOD_LINK_H
#include <stddef.h>
#include <stdint.h>

/* The link between two copies of the game (mod API 36, host->link_*): one TCP
 * connection, for a mod that plays across two devices. By XNan; here it also
 * outlives a connection that breaks, as a phone's does.
 *
 * Messages, not a byte stream: what Link_Send takes arrives as one Link_Recv
 * of the same size, once and in order. That holds over a lost connection too:
 * each side keeps what the other has not said it got, the guest dials again,
 * and it is sent again. Nothing here waits; Link_Poll moves it along, once a
 * frame, also while the game is paused, so that a player in a menu is not
 * taken for one who left. From the game's thread only.
 *
 * It tells apart mods, their versions and sessions, so that the wrong game is
 * not joined by mistake. It is no security: nothing is encrypted, and whoever
 * can reach the port and means harm can speak it. */
#define LINK_MAX_MESSAGE 4096

enum {
    LINK_CLOSED = 0,    /* not open, or over: Link_Why */
    LINK_WAITING = 1,   /* a host nobody has joined, a guest not let in yet */
    LINK_CONNECTED = 2,
    LINK_LOST = 3       /* it was connected and is being made again: messages are taken and kept */
};

typedef struct Link Link;

/* `clock` in milliseconds, for the tests; NULL is the system's. */
Link *Link_New(uint64_t (*clock)(void));
void Link_Free(Link *link);
/* Listen on `port` (0: any free one, Link_Port), or dial the host at
 * `address`, a numeric IPv4 one: a name would have to be looked up, which can
 * take seconds. What was open is closed. The other side must have the same
 * mod in the same version. 0, or -1 when it could not start. */
int Link_Open(Link *link, int as_host, const char *address, unsigned port, const char *mod, const char *version);
int Link_State(const Link *link);
/* The port a host listens on, else 0. */
unsigned Link_Port(const Link *link);
/* What ended the last link, "" when nothing did but Link_Close. */
const char *Link_Why(const Link *link);
/* 0: it is taken, and arrives unless the link ends. -1: it is not (nobody is
 * there yet, a bad size, or too much waits for the other side already). */
int Link_Send(Link *link, const void *data, size_t size);
/* The next message, cut to `size`: its whole length, or 0 for none. What came
 * before the link ended can still be read after. */
int Link_Recv(Link *link, void *buffer, size_t size);
void Link_Poll(Link *link);
/* Says goodbye, so the other side does not wait for this one to come back. */
void Link_Close(Link *link);

#endif
