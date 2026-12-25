/* The mods' link (src/pc/mods/link.c): both ends in this process, over real
 * loopback sockets, on a clock the cases move. A wire between them, a relay
 * the guest dials, can go silent or be cut as a phone's Wi-Fi does. */
#define _GNU_SOURCE
#include "pc/mods/link.h"
#include <assert.h>
#include <stdio.h>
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
static int would_block(void)
{
    int error = WSAGetLastError();
    return error == WSAEWOULDBLOCK || error == WSAENOTCONN;
}
static void pause_ms(void) /* Sleep(1) is 15 ms, the timer's own step, and there are thousands of these */
{
    LARGE_INTEGER rate, from, to;
    QueryPerformanceFrequency(&rate);
    QueryPerformanceCounter(&from);
    do {
        Sleep(0);
        QueryPerformanceCounter(&to);
    } while ((to.QuadPart - from.QuadPart) * 1000 < rate.QuadPart);
}
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
typedef int Socket;
#define NO_SOCKET (-1)
#define NO_SIGNAL MSG_NOSIGNAL
#define close_socket close
static int would_block(void) { return errno == EAGAIN || errno == EWOULDBLOCK || errno == ENOTCONN || errno == EINPROGRESS; }
static void pause_ms(void)
{
    struct timespec t = {0, 1000000};
    nanosleep(&t, NULL);
}
#endif

static uint64_t now = 1000000;
static uint64_t fake(void) { return now; }

/* --- the wire ------------------------------------------------------------ */

static Socket wire = NO_SOCKET, ends[2] = {NO_SOCKET, NO_SOCKET}; /* the guest's, the host's */
static unsigned wire_port, wire_to;
static int wire_silent;
static unsigned char carried[2][65536];
static size_t carrying[2];

static Socket quiet(Socket s)
{
#ifdef _WIN32
    u_long yes = 1;
    assert(s != NO_SOCKET && !ioctlsocket(s, FIONBIO, &yes));
#else
    assert(s != NO_SOCKET && !fcntl(s, F_SETFL, O_NONBLOCK));
#endif
    return s;
}

static struct sockaddr_in at(unsigned port)
{
    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons((unsigned short)port);
    return address;
}

static Socket call(unsigned port)
{
    struct sockaddr_in to = at(port);
    Socket s = socket(AF_INET, SOCK_STREAM, 0);
    assert(s != NO_SOCKET && !connect(s, (struct sockaddr *)&to, sizeof(to)));
    return s;
}

static void cut(void)
{
    int i;
    for (i = 0; i < 2; i++) {
        if (ends[i] != NO_SOCKET) close_socket(ends[i]);
        ends[i] = NO_SOCKET;
        carrying[i] = 0;
    }
}

static void lay_wire(unsigned to)
{
    struct sockaddr_in address = at(0);
    socklen_t length = sizeof(address);
    wire = quiet(socket(AF_INET, SOCK_STREAM, 0));
    assert(!bind(wire, (struct sockaddr *)&address, sizeof(address)) && !listen(wire, 4));
    assert(!getsockname(wire, (struct sockaddr *)&address, &length));
    wire_port = ntohs(address.sin_port);
    wire_to = to;
    wire_silent = 0;
}

static void take_wire(void)
{
    cut();
    if (wire != NO_SOCKET) close_socket(wire);
    wire = NO_SOCKET;
}

static void carry(void)
{
    Socket s;
    int i, count;
    if (wire == NO_SOCKET || wire_silent) return;
    if (ends[0] == NO_SOCKET && (s = accept(wire, NULL, NULL)) != NO_SOCKET) {
        ends[0] = quiet(s);
        ends[1] = quiet(call(wire_to));
    }
    for (i = 0; i < 2 && ends[0] != NO_SOCKET; i++) {
        count = (int)recv(ends[i], (char *)carried[i] + carrying[i], (int)(sizeof(carried[i]) - carrying[i]), 0);
        if (count > 0) carrying[i] += (size_t)count;
        else if (carrying[i] < sizeof(carried[i]) && (count == 0 || !would_block())) {
            /* One side hung up: what it said last still goes through. */
            send(ends[!i], (const char *)carried[i], (int)carrying[i], NO_SIGNAL);
            cut();
            return;
        }
        if (!carrying[i]) continue;
        count = (int)send(ends[!i], (const char *)carried[i], (int)carrying[i], NO_SIGNAL);
        if (count <= 0) continue;
        carrying[i] -= (size_t)count;
        memmove(carried[i], carried[i] + count, carrying[i]);
    }
}

/* --- both ends ----------------------------------------------------------- */

static Link *host, *guest;

static void step(void)
{
    if (host) Link_Poll(host);
    if (guest) Link_Poll(guest);
    carry();
    pause_ms();
}

/* The clock stands: only what is on its way arrives. */
static void settle(void)
{
    int i;
    for (i = 0; i < 40; i++) step();
}

static void pass(int ms)
{
    for (; ms > 0; ms -= 250) {
        now += 250;
        step();
        step();
    }
}

/* The same, and at no moment does either side miss the other. */
static void steady(int ms)
{
    for (; ms > 0; ms -= 250) {
        pass(250);
        assert(Link_State(host) == LINK_CONNECTED && Link_State(guest) == LINK_CONNECTED);
    }
}

static void start(int wired)
{
    host = Link_New(fake);
    guest = Link_New(fake);
    assert(host && guest);
    assert(!Link_Open(host, 1, NULL, 0, "tag", "1.0") && Link_State(host) == LINK_WAITING && Link_Port(host));
    if (wired) lay_wire(Link_Port(host));
    assert(!Link_Open(guest, 0, "127.0.0.1", wired ? wire_port : Link_Port(host), "tag", "1.0"));
    assert(Link_State(guest) == LINK_WAITING && !Link_Port(guest) && Link_Send(guest, "x", 1) == -1);
    settle();
    assert(Link_State(host) == LINK_CONNECTED && Link_State(guest) == LINK_CONNECTED);
}

static void finish(void)
{
    Link_Free(guest);
    Link_Free(host);
    host = guest = NULL;
    take_wire();
}

static void expect(Link *link, const char *text)
{
    char got[64] = "";
    int size = Link_Recv(link, got, sizeof(got) - 1);
    if (size != (int)strlen(text) || strcmp(got, text)) {
        printf("expected \"%s\", got %d \"%s\"\n", text, size, got);
        assert(0);
    }
}

/* --- the cases ----------------------------------------------------------- */

static void refusals(void)
{
    Link *link = Link_New(fake);
    assert(link && Link_State(link) == LINK_CLOSED && !Link_Port(link) && !Link_Recv(link, NULL, 0));
    assert(Link_Send(link, "x", 1) == -1);
    Link_Poll(link);
    assert(Link_Open(link, 1, NULL, 70000, "tag", "1.0") == -1);
    assert(Link_Open(link, 1, NULL, 0, NULL, "1.0") == -1);
    assert(Link_Open(link, 0, "localhost", 4000, "tag", "1.0") == -1); /* a name would be looked up */
    assert(Link_Open(link, 0, "127.0.0.1", 0, "tag", "1.0") == -1);
    assert(Link_State(link) == LINK_CLOSED);
    Link_Free(link);
}

static void messages(void)
{
    static unsigned char big[LINK_MAX_MESSAGE + 1], got[LINK_MAX_MESSAGE];
    char two[2];
    int i;
    for (i = 0; i < (int)sizeof(big); i++) big[i] = (unsigned char)(i * 7);
    start(0);
    assert(!Link_Send(host, "a", 1) && !Link_Send(host, "hello", 5) && !Link_Send(host, big, LINK_MAX_MESSAGE));
    assert(!Link_Send(guest, "back", 4) && !Link_Send(guest, "cut", 3));
    assert(Link_Send(host, big, 0) == -1 && Link_Send(host, big, sizeof(big)) == -1);
    settle();
    expect(guest, "a");
    expect(guest, "hello");
    assert(Link_Recv(guest, got, sizeof(got)) == LINK_MAX_MESSAGE && !memcmp(got, big, sizeof(got)));
    assert(!Link_Recv(guest, got, sizeof(got)));
    expect(host, "back");
    assert(Link_Recv(host, two, 2) == 3 && !memcmp(two, "cu", 2) && !Link_Recv(host, two, 2));
    steady(60000); /* nobody says anything */
    finish();
}

/* Out of the Wi-Fi's reach: no word and no goodbye. */
static void silence(void)
{
    start(1);
    wire_silent = 1;
    assert(!Link_Send(host, "h1", 2) && !Link_Send(guest, "g1", 2));
    pass(4000);
    assert(Link_State(host) == LINK_CONNECTED && Link_State(guest) == LINK_CONNECTED);
    pass(2000);
    assert(Link_State(host) == LINK_LOST && Link_State(guest) == LINK_LOST);
    assert(!Link_Send(host, "h2", 2) && !Link_Send(guest, "g2", 2));
    pass(20000);
    cut();
    wire_silent = 0;
    pass(12000);
    assert(Link_State(host) == LINK_CONNECTED && Link_State(guest) == LINK_CONNECTED);
    expect(host, "g1");
    expect(host, "g2");
    expect(host, "");
    expect(guest, "h1");
    expect(guest, "h2");
    expect(guest, "");
    finish();
}

/* The connection cut again and again while both talk. */
static void cuts(void)
{
    int sent[2] = {0, 0}, got[2] = {0, 0}, round, i, size;
    static unsigned char out[1000], in[LINK_MAX_MESSAGE];
    start(1);
    for (round = 0; round < 4000 && (got[0] < 400 || got[1] < 400); round++) {
        for (i = 0; i < 2; i++) {
            Link *link = i ? guest : host;
            if (sent[i] < 400 && round % 2) {
                memset(out, sent[i], sizeof(out));
                out[0] = (unsigned char)(sent[i] >> 8);
                if (!Link_Send(link, out, sizeof(out) - (size_t)(sent[i] % 7))) sent[i]++;
            }
            while ((size = Link_Recv(link, in, sizeof(in))) > 0) {
                assert(size == (int)sizeof(out) - got[i] % 7 && in[0] == got[i] >> 8 && in[1] == (got[i] & 255));
                got[i]++;
            }
        }
        if (round % 90 == 89 && round < 900) cut();
        now += 20;
        step();
    }
    assert(got[0] == 400 && got[1] == 400);
    finish();
}

static void lost(void)
{
    Link *gone;
    start(1);
    gone = guest;
    guest = NULL; /* its game is not running */
    assert(!Link_Send(gone, "last", 4));
    cut();
    pass(1000);
    assert(Link_State(host) == LINK_LOST);
    pass(58000);
    assert(Link_State(host) == LINK_LOST && Link_Port(host));
    pass(3000);
    assert(Link_State(host) == LINK_CLOSED && !strcmp(Link_Why(host), "the other side did not come back"));
    /* Back too late: the host plays with somebody new. */
    wire_to = 0;
    assert(!Link_Open(host, 1, NULL, 0, "tag", "1.0"));
    wire_to = Link_Port(host);
    guest = gone;
    pass(12000);
    assert(Link_State(guest) == LINK_CLOSED && !strcmp(Link_Why(guest), "that game is over"));
    assert(Link_State(host) == LINK_WAITING);
    finish();
}

static void goodbye(void)
{
    start(0);
    assert(!Link_Send(guest, "last", 4));
    Link_Close(guest);
    assert(Link_State(guest) == LINK_CLOSED && !*Link_Why(guest));
    settle();
    assert(Link_State(host) == LINK_CLOSED && !strcmp(Link_Why(host), "the other side left"));
    expect(host, "last");
    finish();
}

static void stranger(const char *mod, const char *version, const char *why)
{
    Link *playing = guest;
    guest = Link_New(fake);
    assert(guest && !Link_Open(guest, 0, "127.0.0.1", Link_Port(host), mod, version));
    settle();
    if (Link_State(guest) != LINK_CLOSED || strcmp(Link_Why(guest), why)) {
        printf("expected \"%s\", got state %d \"%s\"\n", why, Link_State(guest), Link_Why(guest));
        assert(0);
    }
    Link_Free(guest);
    guest = playing;
    pass(1500); /* the caller's place is free again */
    assert(!Link_Send(guest, why, strlen(why)));
    settle();
    expect(host, why);
}

static void strangers(void)
{
    char junk[100], word[4] = "";
    /* A frame of a session, an ack of everything, from one who never said HELLO. */
    const unsigned char ping[12] = {2, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0};
    Socket raw;
    start(0);
    stranger("tag", "1.0", "somebody else is playing");
    stranger("other", "1.0", "another mod");
    stranger("tag", "2.0", "another version of the mod");
    raw = call(Link_Port(host));
    memset(junk, 0xFF, sizeof(junk));
    assert(send(raw, junk, sizeof(junk), NO_SIGNAL) == (int)sizeof(junk));
    settle();
    assert(recv(raw, word, sizeof(word), 0) <= 0); /* it was hung up on */
    close_socket(raw);
    raw = call(Link_Port(host));
    assert(!Link_Send(host, "kept", 4));
    assert(send(raw, (const char *)ping, sizeof(ping), NO_SIGNAL) == (int)sizeof(ping));
    settle();
    expect(guest, "kept");
    close_socket(raw);
    raw = call(Link_Port(host)); /* and one that says nothing keeps nobody out for long */
    pass(6000);
    stranger("other", "1.0", "another mod");
    close_socket(raw);
    assert(Link_State(host) == LINK_CONNECTED && Link_State(guest) == LINK_CONNECTED);
    finish();
}

static void nobody(void)
{
    unsigned port;
    host = Link_New(fake);
    assert(host && !Link_Open(host, 1, NULL, 0, "tag", "1.0"));
    port = Link_Port(host);
    Link_Close(host);
    assert(!Link_Port(host));
    guest = Link_New(fake);
    assert(guest && !Link_Open(guest, 0, "127.0.0.1", port, "tag", "1.0"));
    pass(5000);
    assert(Link_State(guest) == LINK_WAITING);
    /* A host that opens a little late is still found. */
    assert(!Link_Open(host, 1, NULL, port, "tag", "1.0"));
    pass(2000);
    assert(Link_State(guest) == LINK_CONNECTED);
    Link_Close(host);
    assert(!Link_Open(guest, 0, "127.0.0.1", port, "tag", "1.0"));
    pass(9000);
    assert(Link_State(guest) == LINK_CLOSED && !strcmp(Link_Why(guest), "nobody answers"));
    finish();
}

/* A mod that does not read: the other waits, and neither is taken for gone. */
static void slow(void)
{
    static unsigned char message[LINK_MAX_MESSAGE];
    int sent = 0, got = 0, refused = 0, i;
    start(0);
    for (i = 0; i < 400; i++) {
        memset(message, sent, sizeof(message));
        if (!Link_Send(guest, message, sizeof(message))) sent++;
        else refused++;
        Link_Poll(host);
        Link_Poll(guest);
    }
    assert(sent > 64 && refused);
    steady(20000);
    for (i = 0; i < 4000 && got < sent; i++) {
        while (Link_Recv(host, message, sizeof(message)) == LINK_MAX_MESSAGE) {
            assert(message[0] == (unsigned char)got && message[LINK_MAX_MESSAGE - 1] == (unsigned char)got);
            got++;
        }
        step();
    }
    assert(got == sent);
    finish();
}

int main(void)
{
#ifdef _WIN32
    WSADATA started;
    assert(!WSAStartup(MAKEWORD(2, 2), &started));
#endif
    refusals();
    messages();
    silence();
    cuts();
    lost();
    goodbye();
    strangers();
    nobody();
    slow();
    puts("link_test: ok");
    return 0;
}
