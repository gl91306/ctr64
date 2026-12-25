/* Multiplayer between consoles: lockstep, inputs only.
 *
 * Every console runs the whole game. Before each VI it reads its own controller, sends that to all
 * others for the VI `delay` from now, and waits until it has everybody's input for this VI. The game
 * then sees the same four controllers on every console (ctr64_net_keys, input_plugin_compat.c), and as
 * the emulation is deterministic (lockstep.c) the consoles stay the same without sending anything else.
 *
 * UDP, every console to every other one, one small packet per VI. A packet repeats the last
 * NET_REPEAT inputs, so a lost one costs nothing unless as many are lost in a row; a console that waits
 * keeps sending, which also repeats what the other one may be missing.
 *
 * Before the first VI: HELLO packets until everybody has heard everybody and the game, version and
 * settings agree. Player 1 is the host: its delay and its save (EEPROM, SRAM, flash, controller paks)
 * are used by all; the others never write that save to their own SD card file.
 *
 * Each packet carries a hash of the emulated machine (ctr64_lockstep_hash, statehash.c): consoles that
 * have come apart notice within a second instead of playing two different games.
 *
 * From the game list (R, rom_browser.c): one console hosts, the others join. A console that joins asks
 * every address of its own network (x.y.z.1-254) for a host with the same game, once a second, so nobody
 * types an address (3DS sockets have no broadcast). The host gives out the player numbers and, when its
 * player starts the game, everybody's addresses.
 *
 * Tests: <data dir>/netplay.txt, one "key=value" per line:
 *   player=1  players=2  delay=2  port=6401  peer2=192.168.1.20:6402
 * port defaults to 6400 + player. "role=host players=2" (starts by itself with that many) or "role=join"
 * use the search above. <data dir>/netplay.log: what happened. tools/netplay has a peer for
 * the PC and the test runs. */
#include <3ds.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "core_host.h"
#include "netplay.h"
#include "settings.h"

#define NET_MAGIC 0x3436434Eu /* "NC64" */
#define NET_VERSION 2
#define NET_MAX 4
#define NET_RING 256   /* VIs of inputs and hashes kept, a power of two */
#define NET_REPEAT 16  /* inputs per packet */
#define NET_DELAY_MAX 7 /* 2 * delay + 2 <= NET_REPEAT: what a waiting console may be missing */
#define NET_SOC_BYTES 0x100000 /* as remote.c and boxart.c */
#define SAVE_PART 1024
#define SAVE_WINDOW 8

enum { P_HELLO = 1, P_INPUT = 2, P_BYE = 3, P_SAVE_ASK = 4, P_SAVE = 5, P_JOIN = 6, P_OFFER = 7 };
#define HOST_PORT 6401

typedef struct {
    u32 magic;
    u8 version, type, player, players;
    u32 session;
} Head;

typedef struct {
    Head h;
    char rom[32];
    u32 build, settings; /* must agree */
    u32 save_crc, save_size;
    u8 delay, heard, ready, pad; /* heard: bit per player heard from; ready: the host's save is here */
} Hello;

typedef struct {
    Head h;
    s32 newest;       /* the VI of in[count - 1] */
    s32 hash_vi;
    u32 hash;
    u32 t_sent, t_echo, t_held; /* us: this clock; the last one received from you, and how long ago */
    u32 count;
    u8 load[NET_REPEAT]; /* for the same VIs: how long this console's display lists take (1/16 VI) */
    u32 in[NET_REPEAT];
} Input;

/* a console looking for a host (session: a number of its own), and the host's answer to it */
typedef struct {
    Head h;
    char rom[32];
    u32 build, settings;
} Join;

typedef struct {
    Head h; /* player: the one it becomes; players: how many are there now */
    u32 to; /* the session of the Join this answers */
    u32 session;
    u8 start, delay, bad, pad; /* start: the addresses below count; bad: 1 other version, 2 settings, 3 full */
    struct { u32 ip; u16 port, pad; } at[NET_MAX]; /* as the host sees them; its own entry is empty */
} Offer;

typedef struct {
    Head h;
    u32 from, len;
    u8 data[SAVE_PART];
} Save;

typedef union {
    Head h;
    Hello hello;
    Join join;
    Offer offer;
    Input input;
    Save save;
} Packet;

typedef struct {
    struct sockaddr_in at;
    bool known;
    s32 newest;            /* inputs are here up to this VI */
    u32 in[NET_RING];
    u8 load[NET_RING];
    s32 hash_vi[NET_RING]; /* the hashes it sent */
    u32 hash[NET_RING];
    u32 t_sent;            /* its clock in the last packet, and ours when that came */
    u64 t_got;
    u64 heard_at;          /* its last packet of any kind */
    u8 heard, ready;
    bool playing, left;
} Peer;

u32 ctr64_net_keys[NET_MAX];
int ctr64_net_players; /* 0: no netplay */

static struct {
    int me, players, delay, port;
    int sock;
    u32 *soc;
    u32 session;
    s32 vi;          /* the VI about to run */
    u32 mine[NET_RING];
    u8 load[NET_RING];
    u32 hash[NET_RING];
    s32 hash_vi;     /* newest own hash */
    bool desync;
    int bad_max; /* the most hashes of 64 that differed: pictures the game copied elsewhere; 12 is a desync */
    FILE *log;
    char why[96];
    /* statistics since the last report */
    u32 vis, waits, sends, recvs, dropped;
    u64 wait_ticks, wait_max, send_ticks, recv_ticks, rtt_sum;
    u32 recv_calls, rtt_n, rtt_max, load_sum;
} N;
static Peer g_peer[NET_MAX];
static Packet g_pk;

static void nlog(const char *fmt, ...)
{
    if (!N.log)
        return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(N.log, fmt, ap);
    va_end(ap);
    fputc('\n', N.log);
    if (N.log && !ctr64_net_players) /* before the game: a hang leaves what happened so far on the SD */
        fflush(N.log);
}

static u32 now_us(void)
{
    return (u32)(svcGetSystemTick() * 1000 / (SYSCLOCK_ARM11 / 1000));
}

static u32 ticks_us(u64 t)
{
    return (u32)(t * 1000 / (SYSCLOCK_ARM11 / 1000));
}

static u32 fnv(u32 h, const void *p, size_t n)
{
    const u8 *b = (const u8 *)p;
    while (n--)
        h = (h ^ *b++) * 16777619u;
    return h;
}

/* what changes the emulated machine and may differ between two consoles */
static u32 settings_hash(void)
{
    extern int ctr64_setting_fb_copy, ctr64_setting_fb_emulation; /* as applied: off in the 64 MB layout */
    const int v[] = {ctr64_setting_fb_copy, ctr64_setting_fb_emulation, g_settings.vru_mode, g_settings.threaded_video != 0};
    extern unsigned ctr64_lockstep_rdp;
    return fnv(fnv(2166136261u, v, sizeof(v)), &ctr64_lockstep_rdp, 4);
}

static u32 build_id(void)
{
    /* the same program on both: a release by its version, whatever day which of its files was built */
#ifdef CTR64_REMOTE
    static const char id[] = CTR64_VERSION " " __DATE__;
#else
    static const char id[] = CTR64_VERSION;
#endif
    return fnv(2166136261u, id, sizeof(id));
}

const char *netplay_error(void)
{
    return N.why[0] ? N.why : NULL;
}

/* ---- packets ---- */

static void head(Head *h, int type)
{
    h->magic = NET_MAGIC;
    h->version = NET_VERSION;
    h->type = (u8)type;
    h->player = (u8)N.me;
    h->players = (u8)N.players;
    h->session = N.session;
}

static void send_to(int p, const void *d, size_t n)
{
    if (!g_peer[p].known)
        return;
    const u64 t = svcGetSystemTick();
    if (sendto(N.sock, d, n, 0, (struct sockaddr *)&g_peer[p].at, sizeof(g_peer[p].at)) != (ssize_t)n)
        N.dropped++;
    N.send_ticks += svcGetSystemTick() - t;
    N.sends++;
}

static void send_all(const void *d, size_t n)
{
    for (int p = 0; p < N.players; p++)
        if (p != N.me && !g_peer[p].left)
            send_to(p, d, n);
}

/* one packet, checked: its length, or 0 when none is waiting */
static int receive(void)
{
    for (int tries = 0; tries < 32; tries++) {
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        const u64 t = svcGetSystemTick();
        const ssize_t n = recvfrom(N.sock, &g_pk, sizeof(g_pk), 0, (struct sockaddr *)&from, &fl);
        N.recv_ticks += svcGetSystemTick() - t;
        N.recv_calls++;
        if (n <= 0)
            return 0;
        const Head *h = &g_pk.h;
        if (n < (ssize_t)sizeof(Head) || h->magic != NET_MAGIC || h->player >= N.players || h->player == N.me ||
            h->type == P_JOIN || h->type == P_OFFER) /* the search for a host: not for a game that is on */
            continue;
        Peer *p = &g_peer[h->player];
        if (p->known && from.sin_addr.s_addr != p->at.sin_addr.s_addr)
            continue; /* not the console that player is on */
        if (h->version != NET_VERSION || h->players != N.players) {
            snprintf(N.why, sizeof(N.why), "Player %d has another version of ctr64|or another number of players.", h->player + 1);
            continue;
        }
        p->at = from; /* its port may be another one than expected */
        p->known = true;
        N.recvs++;
        return (int)n;
    }
    return 0;
}

static void take_input(int n)
{
    const Input *k = &g_pk.input;
    if (n < (int)(sizeof(Input) - sizeof(k->in)) || k->count > NET_REPEAT ||
        n < (int)(sizeof(Input) - sizeof(k->in) + 4 * k->count) || k->h.session != N.session)
        return;
    Peer *p = &g_peer[k->h.player];
    p->playing = true;
    p->t_sent = k->t_sent;
    p->t_got = svcGetSystemTick();
    if (k->t_echo) {
        const u32 rtt = now_us() - k->t_echo - k->t_held;
        if (rtt < 5000000) {
            N.rtt_sum += rtt;
            N.rtt_n++;
            if (rtt > N.rtt_max)
                N.rtt_max = rtt;
        }
    }
    /* only what follows on what is here already: never a hole, never a change */
    const s32 first = k->newest - (s32)k->count + 1;
    if (first <= p->newest + 1)
        for (s32 v = p->newest + 1; v <= k->newest && v < N.vi + NET_RING / 2; v++) {
            p->in[v & (NET_RING - 1)] = k->in[v - first];
            p->load[v & (NET_RING - 1)] = k->load[v - first];
            p->newest = v;
        }
    if (k->hash_vi >= 0) {
        p->hash_vi[k->hash_vi & (NET_RING - 1)] = k->hash_vi;
        p->hash[k->hash_vi & (NET_RING - 1)] = k->hash;
    }
}

static void send_input(void)
{
    static Input k;
    head(&k.h, P_INPUT);
    k.newest = N.vi + N.delay;
    k.count = k.newest + 1 < NET_REPEAT ? (u32)k.newest + 1 : NET_REPEAT;
    for (u32 i = 0; i < k.count; i++) {
        const u32 at = (u32)(k.newest - (s32)k.count + 1 + (s32)i) & (NET_RING - 1);
        k.in[i] = N.mine[at];
        k.load[i] = N.load[at];
    }
    k.hash_vi = N.hash_vi;
    k.hash = N.hash_vi >= 0 ? N.hash[N.hash_vi & (NET_RING - 1)] : 0;
    for (int p = 0; p < N.players; p++) {
        if (p == N.me || g_peer[p].left)
            continue;
        k.t_sent = now_us() | 1;
        k.t_echo = g_peer[p].t_sent;
        k.t_held = g_peer[p].t_sent ? ticks_us(svcGetSystemTick() - g_peer[p].t_got) : 0;
        send_to(p, &k, sizeof(k) - sizeof(k.in) + 4 * k.count);
    }
}

/* the host's save for a guest that asks for it */
static void serve_save(int n)
{
    if (N.me != 0 || n < (int)(sizeof(Head) + 8))
        return;
    size_t size;
    const u8 *mem = core_host_save_ram(&size);
    static Save s;
    const u32 from = g_pk.save.from;
    const int who = g_pk.h.player;
    for (u32 i = 0; mem && i < SAVE_WINDOW && from + i * SAVE_PART < size; i++) {
        head(&s.h, P_SAVE);
        s.from = from + i * SAVE_PART;
        s.len = size - s.from < SAVE_PART ? size - s.from : SAVE_PART;
        memcpy(s.data, mem + s.from, s.len);
        send_to(who, &s, sizeof(s) - SAVE_PART + s.len);
    }
}

/* ---- the start ---- */

static int g_role; /* 0 none / addresses given, 1 host, 2 join */

void netplay_choose(int role)
{
    g_role = role;
}

static void reset(void)
{
    memset(&N, 0, sizeof(N));
    memset(g_peer, 0, sizeof(g_peer));
    N.sock = -1;
    N.players = 2;
    N.delay = 2;
}

static int g_auto_start; /* tests: the host starts with this many players */
static bool g_testing;   /* netplay.txt */

bool netplay_testing(void)
{
    return g_testing;
}

static bool config(const char *data_dir)
{
    char path[300], line[128];
    snprintf(path, sizeof(path), "%s/netplay.txt", data_dir);
    FILE *f = fopen(path, "r");
    if (!f)
        return false;
    int me = 1;
    while (fgets(line, sizeof(line), f)) {
        char ip[64];
        int a, b;
        if (!strncmp(line, "role=host", 9))
            g_role = 1;
        else if (!strncmp(line, "role=join", 9))
            g_role = 2;
        else if (sscanf(line, "player=%d", &a) == 1)
            me = a;
        else if (sscanf(line, "players=%d", &a) == 1)
            N.players = a;
        else if (sscanf(line, "delay=%d", &a) == 1)
            N.delay = a;
        else if (sscanf(line, "port=%d", &a) == 1)
            N.port = a;
        else if ((b = 0, sscanf(line, "peer%d=%63[0-9.]:%d", &a, ip, &b)) >= 2 && a >= 1 && a <= NET_MAX) {
            Peer *p = &g_peer[a - 1];
            p->at.sin_family = AF_INET;
            p->at.sin_port = htons((u16)(b ? b : 6400 + a));
            p->known = inet_aton(ip, &p->at.sin_addr) != 0;
        }
    }
    fclose(f);
    N.me = me - 1;
    if (g_role)
        g_auto_start = N.players;
    if (N.players < 2 || N.players > NET_MAX || N.me < 0 || N.me >= N.players)
        return false;
    if (N.delay < 1 || N.delay > NET_DELAY_MAX)
        N.delay = 2;
    if (!N.port)
        N.port = 6400 + me;
    return true;
}

/* before the game is loaded: lockstep must be on from its first VI */
bool netplay_wanted(const char *data_dir)
{
    extern bool ctr64_lockstep;
    ctr64_net_players = 0;
    reset();
    g_auto_start = 0;
    g_testing = config(data_dir);
    if (!g_testing && !g_role)
        return false;
    if (g_role) {
        N.me = g_role == 1 ? 0 : 1;
        N.port = g_role == 1 ? HOST_PORT : 0; /* 0: any free one */
    }
    ctr64_lockstep = true;
    return true;
}

static bool open_socket(void)
{
    N.soc = (u32 *)memalign(0x1000, NET_SOC_BYTES);
    if (!N.soc)
        return false;
    const Result r = socInit(N.soc, NET_SOC_BYTES);
    if (R_FAILED(r)) {
        nlog("socInit %08lx", (unsigned long)r);
        free(N.soc);
        N.soc = NULL;
        return false;
    }
    N.sock = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in me;
    memset(&me, 0, sizeof(me));
    me.sin_family = AF_INET;
    me.sin_addr.s_addr = INADDR_ANY;
    /* a guest takes any free port, but the 3DS refuses to bind port 0 (EINVAL; Azahar picks one) */
    const bool any = !N.port;
    int bound = -1;
    for (int k = 0; k < 40 && N.sock >= 0 && bound < 0; k++) {
        if (any)
            N.port = 6410 + (int)(((u32)(svcGetSystemTick() >> 8) + (u32)k * 7) % 280);
        me.sin_port = htons((u16)N.port);
        bound = bind(N.sock, (struct sockaddr *)&me, sizeof(me));
        if (!any)
            break;
    }
    if (bound < 0) {
        nlog("socket %d, bind errno %d", N.sock, errno);
        return false;
    }
    fcntl(N.sock, F_SETFL, fcntl(N.sock, F_GETFL, 0) | O_NONBLOCK);
    struct in_addr a;
    a.s_addr = (u32)gethostid();
    nlog("player %d of %d at %s:%d", N.me + 1, N.players, inet_ntoa(a), N.port);
    return true;
}

static void fill_join(Join *j)
{
    memset(j, 0, sizeof(*j));
    head(&j->h, P_JOIN);
    snprintf(j->rom, sizeof(j->rom), "%s", core_host_rom_id());
    j->build = build_id();
    j->settings = settings_hash();
}

/* One packet for the lobby: from anybody, so none of receive()'s checks. Its length or 0 */
static int lobby_receive(struct sockaddr_in *from)
{
    socklen_t fl = sizeof(*from);
    const ssize_t n = recvfrom(N.sock, &g_pk, sizeof(g_pk), 0, (struct sockaddr *)from, &fl);
    return n >= (ssize_t)sizeof(Head) && g_pk.h.magic == NET_MAGIC && g_pk.h.version == NET_VERSION ? (int)n : 0;
}

/* The host: collects the consoles that ask, until its player starts the game */
static bool lobby_host(NetLobby ui)
{
    u32 who[NET_MAX] = {0}; /* the guests' own session numbers */
    u64 seen[NET_MAX] = {0}, t_ui = 0;
    int n = 1;
    bool start = false;
    u64 t_start = 0;
    N.session = (u32)svcGetSystemTick() | 1;
    for (;;) {
        struct sockaddr_in from;
        while (lobby_receive(&from)) {
            if (g_pk.h.type != P_JOIN)
                continue;
            const Join j = g_pk.join;
            if (strncmp(j.rom, core_host_rom_id(), sizeof(j.rom) - 1))
                continue; /* looks for another game */
            int k = 1;
            while (k < n && who[k] != j.h.session)
                k++;
            Offer o;
            memset(&o, 0, sizeof(o));
            o.bad = j.build != build_id() ? 1 : j.settings != settings_hash() ? 2 : k == n && (n == NET_MAX || start) ? 3 : 0;
            if (!o.bad) {
                if (k == n) {
                    n++;
                    nlog("player %d joins from %s:%d", k + 1, inet_ntoa(from.sin_addr), ntohs(from.sin_port));
                }
                who[k] = j.h.session;
                g_peer[k].at = from;
                g_peer[k].known = true;
                seen[k] = svcGetSystemTick();
            }
            N.players = n;
            head(&o.h, P_OFFER);
            o.h.player = (u8)k;
            o.to = j.h.session;
            o.session = N.session;
            o.delay = (u8)N.delay;
            o.start = start && !o.bad;
            for (int p = 1; p < n; p++) {
                o.at[p].ip = g_peer[p].at.sin_addr.s_addr;
                o.at[p].port = g_peer[p].at.sin_port;
            }
            sendto(N.sock, &o, sizeof(o), 0, (struct sockaddr *)&from, sizeof(from));
        }
        const u64 t = svcGetSystemTick();
        /* a guest that has gone: the ones after it move up (they are told with the next answer) */
        for (int k = 1; k < n && !start; k++)
            if (t - seen[k] > 4ull * SYSCLOCK_ARM11) {
                for (int p = k; p + 1 < n; p++) {
                    who[p] = who[p + 1];
                    seen[p] = seen[p + 1];
                    g_peer[p] = g_peer[p + 1];
                }
                memset(&g_peer[--n], 0, sizeof(g_peer[0]));
            }
        N.players = n;
        if (start) { /* the guests ask on until they have seen the start; then the HELLOs take over */
            if (t - t_start > 3ull * SYSCLOCK_ARM11 / 2)
                return true;
        } else if (t - t_ui > SYSCLOCK_ARM11 / 60) {
            t_ui = t;
            const int r = ui ? ui(NET_LOBBY_HOST, n) : 0;
            if (r < 0)
                return false;
            if (n > 1 && (r > 0 || (g_auto_start && n >= g_auto_start))) {
                start = true;
                t_start = t;
            }
        }
        svcSleepThread(1000000);
    }
}

/* A guest: asks around until a host answers, then goes on asking it until the game starts */
static bool lobby_join(NetLobby ui)
{
    const u32 mine = (u32)svcGetSystemTick() | 1;
    const u32 own = ntohl((u32)gethostid());
    struct sockaddr_in host;
    bool found = false;
    u64 t_ask = 0, t_seen = 0, t_ui = 0;
    int next = 1, players = 0;
    N.session = mine;
    for (;;) {
        const u64 t = svcGetSystemTick();
        Join j;
        if (found) {
            if (t - t_ask > SYSCLOCK_ARM11 / 5) {
                t_ask = t;
                N.session = mine;
                fill_join(&j);
                sendto(N.sock, &j, sizeof(j), 0, (struct sockaddr *)&host, sizeof(host));
            }
            if (t - t_seen > 5ull * SYSCLOCK_ARM11) {
                found = false;
                players = 0;
            }
        } else if (t - t_ask > SYSCLOCK_ARM11 / 60) { /* a few addresses at a time: all of them in about a second */
            t_ask = t;
            fill_join(&j);
            for (int k = 0; k < 5; k++) {
                struct sockaddr_in a;
                memset(&a, 0, sizeof(a));
                a.sin_family = AF_INET;
                a.sin_port = htons(HOST_PORT);
                a.sin_addr.s_addr = htonl((own & 0xFFFFFF00u) | (u32)next);
                sendto(N.sock, &j, sizeof(j), 0, (struct sockaddr *)&a, sizeof(a));
                next = next == 254 ? 1 : next + 1;
            }
        }
        struct sockaddr_in from;
        int n;
        while ((n = lobby_receive(&from))) {
            const Offer *o = &g_pk.offer;
            if (g_pk.h.type != P_OFFER || n < (int)sizeof(Offer) || o->to != mine)
                continue;
            if (o->bad) {
                snprintf(N.why, sizeof(N.why), "%s", o->bad == 1 ? "The host has another version of ctr64."
                                                    : o->bad == 2 ? "The host has other frame buffer settings.|(Settings: Video)"
                                                                  : "That game is full or has already started.");
                return false;
            }
            if (!found)
                nlog("host found at %s:%d", inet_ntoa(from.sin_addr), ntohs(from.sin_port));
            found = true;
            host = from;
            t_seen = svcGetSystemTick();
            players = o->h.players;
            if (o->start && o->h.player > 0 && o->h.player < NET_MAX && players <= NET_MAX) {
                N.me = o->h.player;
                N.players = players;
                N.session = o->session;
                N.delay = o->delay;
                for (int p = 1; p < players; p++) {
                    if (p == N.me)
                        continue;
                    g_peer[p].at.sin_family = AF_INET;
                    g_peer[p].at.sin_addr.s_addr = o->at[p].ip;
                    g_peer[p].at.sin_port = o->at[p].port;
                    g_peer[p].known = true;
                }
                g_peer[0].at = from;
                g_peer[0].known = true;
                return true;
            }
        }
        if (t - t_ui > SYSCLOCK_ARM11 / 60) {
            t_ui = t;
            if (ui && ui(NET_LOBBY_JOIN, players) < 0)
                return false;
        }
        svcSleepThread(1000000);
    }
}

/* waits for everybody (at most 30 s once the players are known). false: netplay_error(), or NULL when
 * the player gave up */
bool netplay_begin(const char *data_dir, NetLobby ui)
{
    char path[300];
    snprintf(path, sizeof(path), "%s/netplay.log", data_dir);
    N.log = fopen(path, "w");
    N.why[0] = 0;
    N.hash_vi = -1;
    if (!open_socket()) {
        snprintf(N.why, sizeof(N.why), "The network could not be started.|Is Wi-Fi on?");
        netplay_end();
        return false;
    }
    if (g_role && !(g_role == 1 ? lobby_host(ui) : lobby_join(ui))) {
        netplay_end();
        return false;
    }
    nlog("player %d of %d", N.me + 1, N.players);
    for (int p = 0; p < NET_MAX; p++) {
        g_peer[p].newest = -1;
        for (int i = 0; i < NET_RING; i++)
            g_peer[p].hash_vi[i] = -1;
    }
    size_t save_size = 0;
    u8 *save = core_host_save_ram(&save_size);
    u32 want_crc = 0;
    u8 *got_part = NULL; /* guest: which parts of the host's save are here */
    const u32 parts = (u32)((save_size + SAVE_PART - 1) / SAVE_PART);
    /* before the first byte of the host's save comes in: also when the start then fails or is cancelled,
     * a guest's own save file must stay as it is */
    if (N.me != 0)
        core_host_save_ram_borrowed();
    if (N.me == 0 && !g_role)
        N.session = (u32)svcGetSystemTick() | 1;
    bool ready = N.me == 0;
    const u8 all = (u8)((1u << N.players) - 1);
    const u64 t0 = svcGetSystemTick();
    u64 t_hello = 0, t_ask = 0;
    bool ok = false;
    for (;;) {
        const u64 t = svcGetSystemTick();
        u8 heard = (u8)(1u << N.me);
        bool everybody = ready, playing = false;
        for (int p = 0; p < N.players; p++) {
            if (p == N.me)
                continue;
            if (g_peer[p].heard)
                heard |= (u8)(1u << p);
            playing |= g_peer[p].playing;
            everybody &= g_peer[p].playing || (g_peer[p].heard == all && g_peer[p].ready);
        }
        if (t - t_hello > SYSCLOCK_ARM11 / 10) {
            t_hello = t;
            Hello h;
            memset(&h, 0, sizeof(h));
            head(&h.h, P_HELLO);
            snprintf(h.rom, sizeof(h.rom), "%s", core_host_rom_id());
            h.build = build_id();
            h.settings = settings_hash();
            h.save_crc = fnv(2166136261u, save, save_size);
            h.save_size = (u32)save_size;
            h.delay = (u8)N.delay;
            h.heard = heard;
            h.ready = ready;
            send_all(&h, sizeof(h));
            if (ui && ui(NET_LOBBY_START, __builtin_popcount(heard)) < 0)
                break;
            if (t - t0 > 30ull * SYSCLOCK_ARM11) {
                snprintf(N.why, sizeof(N.why), "The other players did not answer.|Same Wi-Fi network?");
                break;
            }
            /* sent once more after everybody was ready, so that the last one hears it too; whoever
             * misses it takes the first input packet as the sign */
            if (everybody) {
                ok = true;
                break;
            }
        }
        if (playing && everybody) {
            ok = true;
            break;
        }
        /* a guest without the host's save asks for the first part missing */
        if (!ready && want_crc && save && t - t_ask > SYSCLOCK_ARM11 / 25) {
            u32 k = 0;
            while (k < parts && got_part[k])
                k++;
            if (k == parts) {
                ready = fnv(2166136261u, save, save_size) == want_crc;
                nlog("save from player 1: %s", ready ? "ok" : "damaged, again");
                if (!ready)
                    memset(got_part, 0, parts);
            } else {
                t_ask = t;
                Save s;
                head(&s.h, P_SAVE_ASK);
                s.from = k * SAVE_PART;
                s.len = 0;
                send_to(0, &s, sizeof(Head) + 8);
            }
        }
        const int n = receive();
        if (!n) {
            svcSleepThread(1000000);
            if (N.why[0])
                break;
            continue;
        }
        Peer *p = &g_peer[g_pk.h.player];
        if (g_pk.h.type == P_HELLO && n >= (int)sizeof(Hello)) {
            const Hello *h = &g_pk.hello;
            const char *bad = strncmp(h->rom, core_host_rom_id(), sizeof(h->rom) - 1) ? "another game"
                              : h->build != build_id()       ? "another version of ctr64"
                              : h->settings != settings_hash() ? "other video settings"
                              : h->save_size != save_size    ? "another save size"
                                                             : NULL;
            if (bad) {
                snprintf(N.why, sizeof(N.why), "Player %d has %s.", h->h.player + 1, bad);
                break;
            }
            if (h->h.player == 0) {
                N.session = h->h.session;
                N.delay = h->delay;
                if (!ready && !want_crc) {
                    if (h->save_crc == fnv(2166136261u, save, save_size))
                        ready = true;
                    else if ((got_part = calloc(parts, 1)))
                        want_crc = h->save_crc;
                }
            }
            if (h->h.player == 0 || h->h.session == N.session) {
                if (!p->heard)
                    nlog("player %d answers from %s:%d", h->h.player + 1, inet_ntoa(p->at.sin_addr), ntohs(p->at.sin_port));
                p->heard = h->heard | (u8)(1u << h->h.player);
                p->ready = h->ready;
            }
        } else if (g_pk.h.type == P_INPUT) {
            take_input(n);
        } else if (g_pk.h.type == P_SAVE_ASK) {
            serve_save(n);
        } else if (g_pk.h.type == P_SAVE && got_part && n >= (int)(sizeof(Save) - SAVE_PART)) {
            const Save *s = &g_pk.save;
            if (s->len <= SAVE_PART && s->from < save_size && s->len <= save_size - s->from &&
                n >= (int)(sizeof(Save) - SAVE_PART + s->len) && !(s->from % SAVE_PART)) {
                memcpy(save + s->from, s->data, s->len);
                got_part[s->from / SAVE_PART] = 1;
                if (s->from / SAVE_PART % SAVE_WINDOW == SAVE_WINDOW - 1)
                    t_ask = 0; /* the window is through: the next one at once */
            }
        }
    }
    free(got_part);
    if (!ok) {
        nlog("not started: %s", N.why);
        netplay_end();
        return false;
    }
    ctr64_net_players = N.players;
    nlog("started after %lu ms, delay %d, session %08lx, save %08lx", (unsigned long)(ticks_us(svcGetSystemTick() - t0) / 1000),
         N.delay, (unsigned long)N.session, (unsigned long)fnv(2166136261u, save, save_size));
    if (N.log)
        fflush(N.log);
    return true;
}

/* ---- each VI ---- */

static void check_hashes(void)
{
    if (N.desync)
        return;
    /* the hashes of the last VIs both sides have. A few that differ may be an old register value on the
     * game's stack; consoles that have come apart never agree again */
    for (int p = 0; p < N.players; p++) {
        if (p == N.me)
            continue;
        int bad = 0;
        for (s32 v = N.hash_vi; v >= 0 && v > N.hash_vi - 64; v--) {
            const int i = v & (NET_RING - 1);
            if (g_peer[p].hash_vi[i] != v || g_peer[p].hash[i] == N.hash[i])
                continue;
            if (++bad > N.bad_max)
                N.bad_max = bad;
            if (bad == 12) {
                N.desync = true;
                nlog("DESYNC with player %d, seen at VI %ld: hash of VI %ld is %08lx here, %08lx there", p + 1, (long)N.vi,
                     (long)v, (unsigned long)N.hash[i], (unsigned long)g_peer[p].hash[i]);
                return;
            }
        }
    }
}

static void report(void)
{
    if (N.vis)
        nlog("most differing hashes: %d of 64", N.bad_max);
    if (N.vis)
        nlog("VI %ld: %lu waits, avg %lu us/VI, longest %lu us; send %lu us, receive %lu us a call (%lu calls); round trip avg "
             "%lu us, max %lu us; %lu sent, %lu received, %lu not sent; lists %lu/16 VI",
             (long)N.vi, (unsigned long)N.waits, (unsigned long)(ticks_us(N.wait_ticks) / N.vis), (unsigned long)ticks_us(N.wait_max),
             (unsigned long)(N.sends ? ticks_us(N.send_ticks) / N.sends : 0),
             (unsigned long)(N.recv_calls ? ticks_us(N.recv_ticks) / N.recv_calls : 0), (unsigned long)N.recv_calls,
             (unsigned long)(N.rtt_n ? (u32)(N.rtt_sum / N.rtt_n) : 0), (unsigned long)N.rtt_max, (unsigned long)N.sends,
             (unsigned long)N.recvs, (unsigned long)N.dropped, (unsigned long)(N.load_sum / N.vis));
    N.vis = N.waits = N.sends = N.recvs = N.dropped = N.recv_calls = N.rtt_n = N.rtt_max = N.load_sum = 0;
    N.wait_ticks = N.wait_max = N.send_ticks = N.recv_ticks = N.rtt_sum = 0;
}

static bool have_all(void)
{
    if (N.vi < N.delay)
        return true; /* nobody has pressed anything yet */
    for (int p = 0; p < N.players; p++)
        if (p != N.me && !g_peer[p].left && g_peer[p].newest < N.vi)
            return false;
    return true;
}

static bool (*g_wait_ui)(bool waiting);

/* everything that has arrived */
static void take_all(void)
{
    int n;
    while ((n = receive())) {
        g_peer[g_pk.h.player].heard_at = svcGetSystemTick();
        if (g_pk.h.type == P_INPUT)
            take_input(n);
        else if (g_pk.h.type == P_BYE && g_pk.h.session == N.session && !g_peer[g_pk.h.player].left) {
            g_peer[g_pk.h.player].left = true;
            snprintf(N.why, sizeof(N.why), "Player %d has left the game.", g_pk.h.player + 1);
        }
    }
}

/* called about 60 times a second while the others hold the game up for more than a second (false: the
 * player leaves), and once with false when it goes on */
void netplay_wait_ui(bool (*fn)(bool waiting))
{
    g_wait_ui = fn;
}

/* the pause menu is open (called each of its frames): the others wait, and must hear from us */
void netplay_idle(void)
{
    static u64 last;
    const u64 t = svcGetSystemTick();
    if (!ctr64_net_players || t - last < SYSCLOCK_ARM11 / 10)
        return;
    last = t;
    if (N.vi > 0) {
        N.vi--; /* as it was sent last */
        send_input();
        N.vi++;
    }
    take_all();
}

#define LOAD_MIN 12
#define LOAD_MAX 30 /* 2 VIs is where the core stops waiting without lockstep, too */
static unsigned clamp_load(unsigned l)
{
    l += 2;
    return l < LOAD_MIN ? LOAD_MIN : l > LOAD_MAX ? LOAD_MAX : l;
}

/* before core_host_run_frame(): NET_OK, or why the game cannot go on (netplay_error()) */
NetResult netplay_vi(void)
{
    extern u32 ctr64_net_local_keys(void);  /* input_plugin_compat.c */
    extern u32 ctr64_lockstep_hash(u32 vi); /* statehash.c */
    extern unsigned ctr64_gfx_list_load(void), ctr64_lockstep_rdp; /* gfx_async.c, lockstep.c */
    if (!ctr64_net_players)
        return NET_OK;
    const int i = N.vi & (NET_RING - 1);
    if (N.vi == 0)
        for (int v = 0; v < N.delay; v++)
            N.mine[v] = N.load[v] = 0;
    N.hash[i] = ctr64_lockstep_hash((u32)N.vi);
    N.hash_vi = N.vi;
    N.mine[(N.vi + N.delay) & (NET_RING - 1)] = ctr64_net_local_keys();
    N.load[(N.vi + N.delay) & (NET_RING - 1)] = (u8)clamp_load(ctr64_gfx_list_load());
    send_input();

    const u64 t0 = svcGetSystemTick();
    u64 t_send = t0, t_ui = t0;
    for (int p = 0; p < N.players; p++)
        g_peer[p].heard_at = t0;
    bool waited = false;
    for (;;) {
        take_all();
        if (N.why[0])
            break;
        if (have_all())
            break;
        waited = true;
        const u64 t = svcGetSystemTick();
        if (t - t_send > SYSCLOCK_ARM11 / 100) { /* the other one may be waiting for what got lost */
            t_send = t;
            send_input();
        }
        /* not a word from one whose input is missing (a player in the menu keeps sending). Each on its own:
         * the others, waiting too, are still heard */
        for (int p = 0; p < N.players; p++)
            if (p != N.me && !g_peer[p].left && g_peer[p].newest < N.vi && t - g_peer[p].heard_at > 10ull * SYSCLOCK_ARM11)
                snprintf(N.why, sizeof(N.why), "The connection was lost.");
        if (N.why[0])
            break;
        if (t - t0 > SYSCLOCK_ARM11 && t - t_ui > SYSCLOCK_ARM11 / 60) {
            t_ui = t;
            if (g_wait_ui && !g_wait_ui(true)) {
                nlog("VI %ld: left while waiting", (long)N.vi);
                return NET_LOST;
            }
        }
        svcSleepThread(300000);
    }
    const u64 dt = svcGetSystemTick() - t0;
    if (t_ui != t0 && g_wait_ui)
        g_wait_ui(false);
    N.vis++;
    if (waited) {
        N.waits++;
        N.wait_ticks += dt;
        if (dt > N.wait_max)
            N.wait_max = dt;
    }
    if (N.why[0]) {
        nlog("VI %ld: %s", (long)N.vi, N.why);
        return NET_LOST;
    }
    for (int p = 0; p < NET_MAX; p++)
        ctr64_net_keys[p] = p >= N.players || N.vi < N.delay ? 0 : p == N.me ? N.mine[i] : g_peer[p].in[i];
    /* a display list takes as long as on the slowest console: shorter and that one's CPU waits for its
     * video thread (Wave Race 54 instead of 60 VI/s at 1/2 VI), longer and games may drop frames */
    unsigned load = N.vi < N.delay ? LOAD_MIN : N.load[i];
    for (int p = 0; N.vi >= N.delay && p < N.players; p++)
        if (p != N.me && g_peer[p].load[i] > load)
            load = g_peer[p].load[i];
    ctr64_lockstep_rdp = load; /* clamped by its sender */
    N.load_sum += ctr64_lockstep_rdp;
    const bool was = N.desync;
    check_hashes();
    N.vi++;
    if (N.vi % 600 == 0)
        report();
    if (N.desync && !was) {
        snprintf(N.why, sizeof(N.why), "The consoles have come apart.|This game does not work in multiplayer yet.");
        if (N.log)
            fflush(N.log);
        if (!g_testing)
            return NET_LOST;
        N.why[0] = 0; /* a test goes on, to see what else happens */
        return NET_DESYNC;
    }
    return NET_OK;
}

void netplay_end(void)
{
    if (N.sock >= 0 && ctr64_net_players) {
        Head h;
        head(&h, P_BYE);
        /* the others may still need the last inputs: they come with it */
        for (int k = 0; k < 3; k++) {
            if (N.vi > 0) {
                N.vi--; /* the last one sent */
                send_input();
                N.vi++;
            }
        }
        svcSleepThread(200000000);
        for (int k = 0; k < 3; k++)
            send_all(&h, sizeof(h));
        report();
        nlog("ended at VI %ld%s", (long)N.vi, N.desync ? ", after a desync" : ", no desync");
    }
    ctr64_net_players = 0;
    if (N.sock >= 0)
        close(N.sock);
    N.sock = -1;
    if (N.soc) {
        socExit();
        free(N.soc);
        N.soc = NULL;
    }
    if (N.log)
        fclose(N.log);
    N.log = NULL;
}
