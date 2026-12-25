/* The link between two copies of the game for mods (link.h).
 *
 * A frame is 12 bytes, little endian, and its payload:
 *     u8 type, u8 0, u16 length, u32 sequence, u32 ack
 * `sequence` numbers the DATA frames from 1; `ack` is the last of the other
 * side's that came. HELLO is each side's first: "YFML", u16 protocol, u16 0,
 * u64 token, then the mod's id and its version, each a u8 length and the
 * bytes. The guest's token is 0 the first time; the host answers with the
 * session's, and a guest that comes back says it. */
#define _GNU_SOURCE
#include "link.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
typedef SOCKET Socket;
#define NO_SOCKET INVALID_SOCKET
#define NO_SIGNAL 0
#define close_socket closesocket
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
typedef int Socket;
#define NO_SOCKET (-1)
#define NO_SIGNAL MSG_NOSIGNAL /* a side that left is no SIGPIPE */
#define close_socket close
#endif

enum { HELLO = 1, PING, DATA, BYE, REFUSE };
#define PROTOCOL 1
#define HEAD 12
#define NAME_MAX_ 63

/* Milliseconds. */
#define PING_AFTER 1000    /* nothing said for so long */
#define SILENCE 5000       /* nothing heard for so long: lost */
#define HANDSHAKE 5000     /* a connection's HELLO, or its connect */
#define REDIAL 1000
#define FIRST_TRY 8000     /* a guest nobody ever answered */
#define GRACE 60000        /* lost for so long: over */
#define LINGER 1000        /* a refused caller's time to read why */

typedef struct {
    Socket socket;
    unsigned char connecting, greeted, refused;
    uint64_t since, heard, spoke;
    size_t in_size, out_size;
    unsigned char in[16 * 1024], out[16 * 1024]; /* out: whole frames only, as many as fit */
} Connection;

struct Link {
    uint64_t (*clock)(void);
    int state, is_host, ack_due;
    char why[96], mod[NAME_MAX_ + 1], version[NAME_MAX_ + 1];
    struct sockaddr_in address; /* a guest's host */
    unsigned port;
    Socket listener;
    Connection peer, caller;    /* caller: a host's, that has not said its HELLO yet */
    uint64_t token;             /* the session's; 0 before anybody joined */
    uint64_t opened, lost_since, next_try;
    uint32_t sent, received;    /* the last DATA of each side */
    size_t tx_size, tx_next, rx_size;
    unsigned char tx[256 * 1024]; /* the DATA frames not acknowledged; from tx_next on not said on this connection */
    unsigned char rx[128 * 1024]; /* u16 length and bytes of each message until Link_Recv */
};

static uint64_t milliseconds(void)
{
#ifdef _WIN32
    return GetTickCount64();
#else
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u;
#endif
}

/* --- sockets ------------------------------------------------------------- */

static int would_block(void)
{
#ifdef _WIN32
    int error = WSAGetLastError();
    return error == WSAEWOULDBLOCK || error == WSAEINPROGRESS || error == WSAEINTR;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS || errno == EINTR;
#endif
}

/* A socket as all here are: it never waits, no program started from the game
 * holds it, and a small message goes at once. */
static Socket tamed(Socket socket)
{
    int yes = 1, bad;
    if (socket == NO_SOCKET) return socket;
#ifdef _WIN32
    u_long enabled = 1;
    bad = ioctlsocket(socket, FIONBIO, &enabled);
    SetHandleInformation((HANDLE)socket, HANDLE_FLAG_INHERIT, 0);
#else
    int flags = fcntl(socket, F_GETFL, 0);
    bad = flags < 0 || fcntl(socket, F_SETFL, flags | O_NONBLOCK) || fcntl(socket, F_SETFD, FD_CLOEXEC);
#endif
    if (bad) {
        close_socket(socket);
        return NO_SOCKET;
    }
    setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, (const char *)&yes, sizeof(yes));
    return socket;
}

/* A dialled socket: 1 through, 0 not yet, -1 it failed. */
static int through(Socket s)
{
    int error = 0;
    socklen_t length = sizeof(error);
#ifdef _WIN32
    fd_set writes, errors;
    struct timeval none = {0, 0};
    FD_ZERO(&writes);
    FD_ZERO(&errors);
    FD_SET(s, &writes);
    FD_SET(s, &errors);
    if (select(0, NULL, &writes, &errors, &none) <= 0) return 0;
    if (FD_ISSET(s, &errors)) return -1;
#else
    struct pollfd one = {s, POLLOUT, 0};
    if (poll(&one, 1, 0) <= 0) return 0;
#endif
    return getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&error, &length) || error ? -1 : 1;
}

static void hang_up(Connection *c)
{
    if (c->socket != NO_SOCKET) close_socket(c->socket);
    memset(c, 0, offsetof(Connection, in));
    c->socket = NO_SOCKET;
}

static void take_up(Connection *c, Socket socket, uint64_t now)
{
    hang_up(c);
    c->socket = socket;
    c->since = c->heard = c->spoke = now;
}

/* --- frames -------------------------------------------------------------- */

static void put(unsigned char *to, uint64_t value, int bytes)
{
    while (bytes--) {
        *to++ = (unsigned char)value;
        value >>= 8;
    }
}

static uint64_t get(const unsigned char *from, int bytes)
{
    uint64_t value = 0;
    while (bytes--) value = value << 8 | from[bytes];
    return value;
}

/* 1 when the frame went into `out`, 0 when it has no room for all of it. */
static int say(Link *l, Connection *c, int type, uint32_t sequence, const void *payload, size_t size)
{
    unsigned char *to = c->out + c->out_size;
    if (sizeof(c->out) - c->out_size < HEAD + size) return 0;
    put(to, (unsigned)type, 2);
    put(to + 2, size, 2);
    put(to + 4, sequence, 4);
    put(to + 8, l->received, 4);
    if (size) memcpy(to + HEAD, payload, size);
    c->out_size += HEAD + size;
    c->spoke = l->clock();
    return 1;
}

static void say_hello(Link *l, Connection *c)
{
    unsigned char text[16 + 2 * (1 + NAME_MAX_)];
    const size_t mod = strlen(l->mod), version = strlen(l->version);
    memcpy(text, "YFML", 4);
    put(text + 4, PROTOCOL, 4);
    put(text + 8, l->token, 8);
    text[16] = (unsigned char)mod;
    memcpy(text + 17, l->mod, mod);
    text[17 + mod] = (unsigned char)version;
    memcpy(text + 18 + mod, l->version, version);
    say(l, c, HELLO, 0, text, 18 + mod + version);
}

/* Why this HELLO is not of the same game, or NULL. */
static const char *stranger(const Link *l, const unsigned char *text, size_t size)
{
    size_t mod, version;
    if (size < 8 || memcmp(text, "YFML", 4)) return "not this game";
    if (get(text + 4, 2) != PROTOCOL) return "another version of the game";
    if (size < 18 || size < 18 + (mod = text[16]) || size != 18 + mod + (version = text[17 + mod])) return "not this game";
    if (mod != strlen(l->mod) || memcmp(text + 17, l->mod, mod)) return "another mod";
    if (version != strlen(l->version) || memcmp(text + 18 + mod, l->version, version)) return "another version of the mod";
    return NULL;
}

/* --- the session --------------------------------------------------------- */

static void over(Link *l, const char *why)
{
    hang_up(&l->peer);
    hang_up(&l->caller);
    if (l->listener != NO_SOCKET) close_socket(l->listener);
    l->listener = NO_SOCKET;
    l->state = LINK_CLOSED;
    l->tx_size = l->tx_next = 0;
    snprintf(l->why, sizeof(l->why), "%s", why);
}

/* A connection that broke. The session goes on without it. */
static void broken(Link *l, Connection *c, uint64_t now)
{
    hang_up(c);
    if (c != &l->peer) return;
    l->next_try = now + REDIAL;
    if (l->state != LINK_CONNECTED) return;
    l->state = LINK_LOST;
    l->lost_since = now;
}

/* The other side has everything up to `ack`. 0 when it cannot. */
static int acknowledged(Link *l, uint32_t ack)
{
    size_t at = 0;
    if (ack > l->sent) return 0;
    while (at < l->tx_size && get(l->tx + at + 4, 4) <= ack) at += HEAD + get(l->tx + at + 2, 2);
    l->tx_size -= at;
    memmove(l->tx, l->tx + at, l->tx_size);
    l->tx_next = l->tx_next > at ? l->tx_next - at : 0;
    return 1;
}

/* Both have said HELLO: what the other lacks is said again. */
static void joined(Link *l, Connection *c)
{
    c->greeted = 1;
    l->tx_next = 0;
    l->ack_due = 0;
    l->state = LINK_CONNECTED;
}

static uint64_t new_token(const Link *l)
{
    static uint64_t count;
    uint64_t x = l->clock() ^ (uint64_t)(uintptr_t)l << 20 ^ (uint64_t)l->port << 48;
    x += ++count * 0x9E3779B97F4A7C15ull;
    x = (x ^ x >> 30) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ x >> 27) * 0x94D049BB133111EBull;
    x ^= x >> 31;
    return x ? x : 1;
}

static void refuse(Link *l, Connection *c, const char *why)
{
    say(l, c, REFUSE, 0, why, strlen(why));
    c->refused = 1;
    c->since = l->clock();
}

enum { TAKEN, LATER, GONE, ADOPTED };

static int hello(Link *l, Connection *c, const unsigned char *text, size_t size, uint32_t ack, uint64_t now)
{
    const char *why = stranger(l, text, size);
    const uint64_t token = why ? 0 : get(text + 8, 8);
    if (c == &l->caller) {
        if (!why && token != l->token) why = l->token ? "somebody else is playing" : "that game is over";
        if (why) {
            refuse(l, c, why);
            return GONE;
        }
        if (!acknowledged(l, ack)) {
            broken(l, c, now);
            return GONE;
        }
        if (!l->token) l->token = new_token(l);
        say_hello(l, c);
        return ADOPTED;
    }
    if (l->is_host || c->greeted || why || !token || (l->token && token != l->token) || !acknowledged(l, ack)) {
        broken(l, c, now);
        return GONE;
    }
    l->token = token;
    joined(l, c);
    return TAKEN;
}

static int data(Link *l, Connection *c, const unsigned char *bytes, size_t size, uint32_t sequence, uint64_t now)
{
    if (!size || sequence != l->received + 1) { /* HELLO's ack said which is next */
        broken(l, c, now);
        return GONE;
    }
    if (sizeof(l->rx) - l->rx_size < 2 + size) return LATER;
    put(l->rx + l->rx_size, size, 2);
    memcpy(l->rx + l->rx_size + 2, bytes, size);
    l->rx_size += 2 + size;
    l->received = sequence;
    l->ack_due = 1;
    return TAKEN;
}

static int handle(Link *l, Connection *c, const unsigned char *frame, size_t size, uint64_t now)
{
    const unsigned char *payload = frame + HEAD;
    const uint32_t sequence = (uint32_t)get(frame + 4, 4), ack = (uint32_t)get(frame + 8, 4);
    char why[64];
    size_t i;
    if (frame[0] == HELLO) return hello(l, c, payload, size, ack, now);
    if (frame[0] == REFUSE && c == &l->peer && !l->is_host && !c->greeted) {
        for (i = 0; i < size && i < sizeof(why) - 1; i++) why[i] = (char)(payload[i] >= ' ' && payload[i] < 127 ? payload[i] : '?');
        why[i] = '\0';
        over(l, why);
        return GONE;
    }
    if (c->greeted && acknowledged(l, ack)) {
        if (frame[0] == DATA) return data(l, c, payload, size, sequence, now);
        if (frame[0] == PING) return TAKEN;
        if (frame[0] == BYE) {
            over(l, "the other side left");
            return GONE;
        }
    }
    broken(l, c, now);
    return GONE;
}

static void frames(Link *l, Connection *c, uint64_t now)
{
    size_t at = 0, size;
    int done = TAKEN;
    while (done == TAKEN && c->in_size - at >= HEAD) {
        size = (size_t)get(c->in + at + 2, 2);
        if (size > LINK_MAX_MESSAGE) {
            broken(l, c, now);
            return;
        }
        if (c->in_size - at < HEAD + size) break;
        done = handle(l, c, c->in + at, size, now);
        if (done == GONE) return;
        if (done != LATER) at += HEAD + size;
    }
    c->in_size -= at;
    memmove(c->in, c->in + at, c->in_size);
    if (done == LATER) c->heard = now; /* it is this side that does not read */
    if (done != ADOPTED) return;
    hang_up(&l->peer);
    l->peer = *c;
    c->socket = NO_SOCKET; /* the peer's now */
    hang_up(c);
    joined(l, &l->peer);
    frames(l, &l->peer, now);
}

static void hear(Link *l, Connection *c, uint64_t now)
{
    const Socket s = c->socket;
    int ended = 0, count;
    if (s == NO_SOCKET || c->connecting) return;
    while (!ended && c->in_size < sizeof(c->in)) {
        count = (int)recv(s, (char *)c->in + c->in_size, (int)(sizeof(c->in) - c->in_size), 0);
        if (count < 0 && would_block()) break;
        if (count <= 0) ended = 1;
        else {
            c->in_size += (size_t)count;
            c->heard = now;
            if (c->refused) c->in_size = 0;
        }
    }
    if (!c->refused) frames(l, c, now);
    /* What came before the end was still read. The connection may be the peer's by now. */
    if (ended && l->peer.socket == s) broken(l, &l->peer, now);
    else if (ended && l->caller.socket == s) hang_up(&l->caller);
}

static void speak(Link *l, Connection *c, uint64_t now)
{
    int count;
    while (c->socket != NO_SOCKET && !c->connecting && c->out_size) {
        count = (int)send(c->socket, (const char *)c->out, (int)c->out_size, NO_SIGNAL);
        if (count < 0 && would_block()) return;
        if (count <= 0) {
            broken(l, c, now);
            return;
        }
        c->out_size -= (size_t)count;
        memmove(c->out, c->out + count, c->out_size);
    }
}

/* The messages this connection has not said yet, as many as fit. */
static void queue(Link *l)
{
    const unsigned char *next;
    size_t size;
    while (l->tx_next < l->tx_size) {
        next = l->tx + l->tx_next;
        size = (size_t)get(next + 2, 2);
        if (!say(l, &l->peer, DATA, (uint32_t)get(next + 4, 4), next + HEAD, size)) return;
        l->tx_next += HEAD + size;
        l->ack_due = 0; /* it went along */
    }
}

static void dial(Link *l, uint64_t now)
{
    Socket s = tamed(socket(AF_INET, SOCK_STREAM, 0));
    l->next_try = now + REDIAL;
    if (s == NO_SOCKET) return;
    if (connect(s, (struct sockaddr *)&l->address, sizeof(l->address)) && !would_block()) {
        close_socket(s);
        return;
    }
    take_up(&l->peer, s, now);
    l->peer.connecting = 1;
}

void Link_Poll(Link *l)
{
    const uint64_t now = l->clock();
    Connection *peer = &l->peer, *caller = &l->caller;
    Socket s;
    int done;
    if (l->state == LINK_CLOSED) return;
    if (l->is_host) {
        if (caller->socket == NO_SOCKET && (s = tamed(accept(l->listener, NULL, NULL))) != NO_SOCKET) take_up(caller, s, now);
    } else if (peer->socket == NO_SOCKET) {
        if (now >= l->next_try) dial(l, now);
    } else if (peer->connecting && (done = through(peer->socket)) != 0) {
        if (done < 0) broken(l, peer, now);
        else {
            peer->connecting = 0;
            say_hello(l, peer);
        }
    }
    hear(l, caller, now);
    hear(l, peer, now);
    if (l->state == LINK_CLOSED) return;

    /* The times, after everything that had come was read: a game that was itself asleep hears first. */
    if (caller->socket != NO_SOCKET && now - caller->since >= (caller->refused ? LINGER : HANDSHAKE)) hang_up(caller);
    if (peer->socket != NO_SOCKET && (peer->greeted ? now - peer->heard >= SILENCE : now - peer->since >= HANDSHAKE))
        broken(l, peer, now);
    if (l->state == LINK_LOST && now - l->lost_since >= GRACE) {
        over(l, "the other side did not come back");
        return;
    }
    if (l->state == LINK_WAITING && !l->is_host && now - l->opened >= FIRST_TRY) {
        over(l, "nobody answers");
        return;
    }

    if (peer->greeted) {
        queue(l);
        if ((l->ack_due || now - peer->spoke >= PING_AFTER) && say(l, peer, PING, 0, NULL, 0)) l->ack_due = 0;
    }
    speak(l, caller, now);
    speak(l, peer, now);
}

/* --- what a mod calls ---------------------------------------------------- */

Link *Link_New(uint64_t (*clock)(void))
{
    Link *l = calloc(1, sizeof(*l));
    if (!l) return NULL;
    l->clock = clock ? clock : milliseconds;
    l->listener = l->peer.socket = l->caller.socket = NO_SOCKET;
    return l;
}

void Link_Free(Link *l)
{
    if (!l) return;
    Link_Close(l);
    free(l);
}

void Link_Close(Link *l)
{
    const uint64_t now = l->clock();
    char rest[1024];
    int i;
    if (l->state == LINK_CONNECTED) {
        for (i = 0; i < 64 && l->peer.socket != NO_SOCKET && l->tx_next < l->tx_size; i++) {
            queue(l);
            speak(l, &l->peer, now);
        }
        /* Not after a message that did not fit: BYE says all of them came. */
        if (l->peer.socket != NO_SOCKET && l->tx_next == l->tx_size) {
            say(l, &l->peer, BYE, 0, NULL, 0);
            speak(l, &l->peer, now);
        }
        /* Unread bytes would make this close a reset, which takes back what was just said. */
        for (i = 0; i < 64 && l->peer.socket != NO_SOCKET && recv(l->peer.socket, rest, sizeof(rest), 0) > 0; i++) {}
    }
    over(l, "");
    l->rx_size = 0;
    l->port = 0;
}

static int listen_on(Link *l, unsigned port)
{
    struct sockaddr_in address;
    socklen_t length = sizeof(address);
    int yes = 1;
    l->listener = tamed(socket(AF_INET, SOCK_STREAM, 0));
    if (l->listener == NO_SOCKET) return -1;
#ifdef _WIN32
    /* (Windows' SO_REUSEADDR would let another program take the port.) */
    setsockopt(l->listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&yes, sizeof(yes));
#else
    setsockopt(l->listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
#endif
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons((unsigned short)port);
    if (bind(l->listener, (struct sockaddr *)&address, sizeof(address)) || listen(l->listener, 2) ||
        getsockname(l->listener, (struct sockaddr *)&address, &length))
        return -1;
    l->port = ntohs(address.sin_port);
    return 0;
}

int Link_Open(Link *l, int as_host, const char *address, unsigned port, const char *mod, const char *version)
{
#ifdef _WIN32
    static int ready;
    WSADATA started;
    if (!ready && WSAStartup(MAKEWORD(2, 2), &started)) return -1;
    ready = 1;
#endif
    Link_Close(l);
    if (port > 65535 || !mod || !*mod) return -1;
    snprintf(l->mod, sizeof(l->mod), "%s", mod);
    snprintf(l->version, sizeof(l->version), "%s", version ? version : "");
    l->is_host = as_host != 0;
    l->token = 0;
    l->sent = l->received = 0;
    l->ack_due = 0;
    l->opened = l->next_try = l->clock();
    if (l->is_host) {
        if (listen_on(l, port)) {
            over(l, "the port is not free");
            return -1;
        }
    } else {
        memset(&l->address, 0, sizeof(l->address));
        l->address.sin_family = AF_INET;
        l->address.sin_port = htons((unsigned short)port);
        if (!port || !address || inet_pton(AF_INET, address, &l->address.sin_addr) != 1) return -1;
    }
    l->state = LINK_WAITING;
    return 0;
}

int Link_State(const Link *l) { return l->state; }

unsigned Link_Port(const Link *l) { return l->state != LINK_CLOSED && l->is_host ? l->port : 0; }

const char *Link_Why(const Link *l) { return l->why; }

int Link_Send(Link *l, const void *bytes, size_t size)
{
    unsigned char *to = l->tx + l->tx_size;
    if (l->state != LINK_CONNECTED && l->state != LINK_LOST) return -1;
    if (!bytes || !size || size > LINK_MAX_MESSAGE || sizeof(l->tx) - l->tx_size < HEAD + size) return -1;
    memset(to, 0, HEAD);
    put(to + 2, size, 2);
    put(to + 4, ++l->sent, 4);
    memcpy(to + HEAD, bytes, size);
    l->tx_size += HEAD + size;
    return 0;
}

int Link_Recv(Link *l, void *buffer, size_t size)
{
    size_t length;
    if (!l->rx_size) return 0;
    length = (size_t)get(l->rx, 2);
    if (buffer) memcpy(buffer, l->rx + 2, length < size ? length : size);
    l->rx_size -= 2 + length;
    memmove(l->rx, l->rx + 2 + length, l->rx_size);
    return (int)length;
}
