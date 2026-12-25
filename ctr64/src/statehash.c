/* Per-VI CPU/memory differential state hash (dev switch statehash.txt).
 *
 * Lazily allocated only when sdmc:/3ds/ctr64/statehash.txt exists (0 bytes in normal play).
 * Records a compact 24-byte FNV-1a snapshot once per VI on the CPU thread so dynarec vs
 * interpreter, r32 on vs off, or threaded vs inline runs can be diffed automatically with
 * tools/trace/firstdiff.py to pinpoint the exact first diverging VI.
 *
 * If statehash.txt contains "full", hashes all of RDRAM; otherwise samples 64 bytes per
 * 4 KB page (~128 KB/VI for 8 MB RDRAM). These two and "slice" (another 1/64 of RDRAM each VI) first
 * wait for the video and audio threads, whose work on RDRAM would else be hashed half done; "regs"
 * waits for nothing and hashes no RDRAM, so it does not hide a race. Both include CP0 Count. */
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "device/device.h"
#include "device/r4300/r4300_core.h"
#include "main/main.h"

#define STH_N 16384

typedef struct {
    u32 vi;
    u32 pc;
    u32 gpr_hash;
    u32 cp0_hash;
    u32 rdram_hash;
    u32 vi_origin;
} StateHashRec;

static StateHashRec *g_ring;
static u32 g_n;
static u32 g_vi;
static int g_on = -1;
static int g_full;
static int g_slice, g_regs, g_events;
static unsigned int g_seen_game;

static inline u32 fnv1a_bytes(u32 h, const void *data, size_t n)
{
    const u8 *p = (const u8 *)data;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static inline u32 fnv1a_u32(u32 h, u32 v)
{
    return fnv1a_bytes(h, &v, 4);
}

int ctr64_statehash_enabled(void)
{
    extern unsigned int ctr64_game_starts; /* core_host.c */
    if (g_seen_game != ctr64_game_starts) {
        g_seen_game = ctr64_game_starts;
        g_on = -1;
        g_full = g_slice = g_regs = g_events = 0;
        g_n = 0;
        g_vi = 0;
    }
    if (g_on < 0) {
        FILE *f = fopen("sdmc:/3ds/ctr64/statehash.txt", "r");
        g_on = f != NULL;
        if (f) {
            char buf[32] = {0};
            if (fgets(buf, sizeof(buf), f)) {
                g_full = strstr(buf, "full") != NULL;
                g_slice = strstr(buf, "slice") != NULL;
                g_regs = strstr(buf, "regs") != NULL;
                g_events = strstr(buf, "events") != NULL;
            }
            fclose(f);
            if (!g_ring)
                g_ring = (StateHashRec *)calloc(STH_N, sizeof(StateHashRec));
            extern void ctr64_log_line(const char *line);
            if (g_ring)
                ctr64_log_line(g_full ? "statehash: on (full RDRAM)" : "statehash: on (strided RDRAM)");
            else {
                g_on = 0;
                ctr64_log_line("statehash: FAILED to allocate ring buffer");
            }
        } else if (g_ring) {
            free(g_ring);
            g_ring = NULL;
        }
    }
    return g_on;
}

void ctr64_statehash_vi(void)
{
    if (!ctr64_statehash_enabled() || !g_ring)
        return;
    g_vi++;
    if (!g_regs) {
        extern void ctr64_gfx_drain(void), ctr64_audio_finish(void);
        ctr64_gfx_drain();
        ctr64_audio_finish();
    }

    int64_t *regs = r4300_regs(&g_dev.r4300);
    int64_t *hi = r4300_mult_hi(&g_dev.r4300);
    int64_t *lo = r4300_mult_lo(&g_dev.r4300);
    u32 gh = 2166136261u;
    if (regs)
        gh = fnv1a_bytes(gh, regs, 32 * sizeof(int64_t));
    if (hi)
        gh = fnv1a_bytes(gh, hi, sizeof(int64_t));
    if (lo)
        gh = fnv1a_bytes(gh, lo, sizeof(int64_t));

    uint32_t *cp0_regs = r4300_cp0_regs(&g_dev.r4300.cp0);
    u32 ch = 2166136261u;
    if (cp0_regs) {
        ch = fnv1a_u32(ch, cp0_regs[CP0_STATUS_REG]);
        ch = fnv1a_u32(ch, cp0_regs[CP0_CAUSE_REG]);
        ch = fnv1a_u32(ch, cp0_regs[CP0_EPC_REG]);
        if (g_slice || g_regs)
            ch = fnv1a_u32(ch, cp0_regs[CP0_COUNT_REG]);
    }

    u32 rh = 2166136261u;
    const u8 *dram = (const u8 *)g_dev.rdram.dram;
    const size_t dram_sz = g_dev.rdram.dram_size;
    if (dram && dram_sz && !g_regs) {
        if (g_slice) {
            const size_t part = dram_sz / 64;
            const u32 *w = (const u32 *)(dram + (g_vi % 64) * part);
            for (size_t i = 0; i < part / 4; i++)
                rh = (rh ^ w[i]) * 16777619u, rh ^= rh >> 15;
        } else if (g_full) {
            rh = fnv1a_bytes(rh, dram, dram_sz);
        } else {
            for (size_t off = 0; off < dram_sz; off += 4096) {
                const size_t chunk = (dram_sz - off < 64) ? (dram_sz - off) : 64;
                rh = fnv1a_bytes(rh, dram + off, chunk);
            }
        }
    }

    uint32_t *pcp = r4300_pc(&g_dev.r4300);
    StateHashRec *r = &g_ring[g_n++ % STH_N];
    r->vi = g_vi;
    r->pc = pcp ? *pcp : 0u;
    r->gpr_hash = gh;
    r->cp0_hash = ch;
    r->rdram_hash = rh;
    r->vi_origin = g_dev.vi.regs[VI_ORIGIN_REG];
}

/* The pictures on the screen are left out of the check: they are copied back to RDRAM, and two consoles
 * (or a PC) round colours differently, or one has switched to 16-bit buffers. Known from the VI registers,
 * which both consoles agree on: the last 8 places shown. */
static struct { u32 lo, hi, vi; } g_shown[8];
static void note_shown(u32 vi)
{
    const u32 *r = g_dev.vi.regs;
    const u32 lo = r[VI_ORIGIN_REG] & 0xffffff, width = r[VI_WIDTH_REG] & 0xfff, type = r[VI_STATUS_REG] & 3;
    if (type < 2 || !width || !lo)
        return;
    const u32 rows = width >= 512 ? 480 : 240;
    int o = 0;
    for (int i = 0; i < 8; i++) {
        if (g_shown[i].vi && lo >= g_shown[i].lo && lo < g_shown[i].lo + 0x4000) { /* odd fields, small shakes */
            o = i;
            break;
        }
        if (g_shown[i].vi < g_shown[o].vi)
            o = i;
    }
    g_shown[o].lo = lo > 0x2000 ? lo - 0x2000 : 0; /* the origin is a line or more inside the picture */
    g_shown[o].hi = lo + width * rows * (type == 3 ? 4 : 2) + 0x1000;
    g_shown[o].vi = vi;
}

/* netplay.c, before each VI: the CPU's place and Count (not its registers: one the game does not use
 * any more may hold another old value, depending on when the code was compiled), and 1/64 of RDRAM when no display list or
 * audio task is under way (they write to RDRAM; whether one is, both consoles agree on) */
u32 ctr64_lockstep_hash(u32 vi)
{
    extern unsigned ctr64_gfx_pending; /* rsp_core.c */
    extern unsigned ctr64_audio_debug_pending(void);
    if (vi == 0) /* the core sets the machine up in its first frame; until then its pointers are NULL
                  * (a crash on the 3DS; Azahar reads zeros there and says nothing) */
        return 0;
    if (vi == 1)
        memset(g_shown, 0, sizeof(g_shown));
    note_shown(vi);
    const uint32_t *cp0 = r4300_cp0_regs(&g_dev.r4300.cp0);
    u32 h = 2166136261u;
    h = (h ^ *r4300_pc(&g_dev.r4300)) * 16777619u;
    h = (h ^ cp0[CP0_COUNT_REG]) * 16777619u;
    h = (h ^ cp0[CP0_EPC_REG]) * 16777619u;
    h = (h ^ g_dev.vi.regs[VI_ORIGIN_REG]) * 16777619u;
    if (!ctr64_gfx_pending && !ctr64_audio_debug_pending()) {
        const size_t part = g_dev.rdram.dram_size / 64;
        const u32 *w = (const u32 *)((const u8 *)g_dev.rdram.dram + (vi % 64) * part);
        for (size_t i = 0; i < part / 4; i += 4) {
            if (i % 1024 == 0) { /* each 4 KB page */
                const u32 at = (u32)((vi % 64) * part + i * 4);
                bool pic = false;
                for (int k = 0; k < 8 && !pic; k++)
                    pic = g_shown[k].vi && at + 4096 > g_shown[k].lo && at < g_shown[k].hi;
                if (pic) {
                    i += 1024 - 4;
                    continue;
                }
            }
            h = (h ^ w[i] ^ (w[i + 1] << 7 | w[i + 1] >> 25) ^ (w[i + 2] << 13 | w[i + 2] >> 19) ^
                 (w[i + 3] << 21 | w[i + 3] >> 11)) * 16777619u, h ^= h >> 15;
        }
    }
    return h;
}

/* "events" in statehash.txt: every event of the interrupt queue with its emulated time, the CPU's place and a
 * hash of its registers goes to evlog.bin at game close. tools/netplay/evdiff.py shows the first one two runs
 * do not share. what: 1x event added (type), 2x its count, 3x event runs (type), 4x RCP interrupt signalled */
typedef struct { u32 vi, count, pc, what, gpr; } Ev;
#define EV_N 65536
static Ev *g_ev;
static u32 g_ev_n;
void ctr64_ev(u32 what)
{
    if (!g_events)
        return;
    if (!g_ev && !(g_ev = malloc(EV_N * sizeof(Ev))))
        return;
    const uint32_t *cp0 = r4300_cp0_regs(&g_dev.r4300.cp0);
    Ev *e = &g_ev[g_ev_n++ % EV_N];
    e->vi = g_vi; e->count = cp0[CP0_COUNT_REG]; e->pc = *r4300_pc(&g_dev.r4300); e->what = what;
    e->gpr = fnv1a_bytes(2166136261u, r4300_regs(&g_dev.r4300), 32 * sizeof(int64_t));
}

static void dump_to(const char *path, int reset)
{
    if (g_ev && g_ev_n && reset) {
        FILE *ef = fopen("sdmc:/3ds/ctr64/evlog.bin", "wb");
        const u32 c = g_ev_n < EV_N ? g_ev_n : EV_N;
        for (u32 i = 0; ef && i < c; i++)
            fwrite(&g_ev[(g_ev_n - c + i) % EV_N], sizeof(Ev), 1, ef);
        if (ef)
            fclose(ef);
        g_ev_n = 0;
    }
    if (g_on != 1 || !g_ring || !g_n)
        return;
    extern void ctr64_log_line(const char *line);
    extern unsigned int ctr64_game_starts;
    FILE *f = fopen(path, "wb");
    if (!f) {
        ctr64_log_line("statehash: cannot write dump");
        return;
    }
    const u32 count = g_n < STH_N ? g_n : STH_N;
    const u32 first = g_n - count;
    const u32 hdr[3] = {count, ctr64_game_starts, (u32)g_full};
    fwrite("STH1", 1, 4, f);
    fwrite(hdr, 4, 3, f);
    for (u32 i = 0; i < count; i++)
        fwrite(&g_ring[(first + i) % STH_N], sizeof(StateHashRec), 1, f);
    fclose(f);
    char line[80];
    snprintf(line, sizeof(line), "statehash: %lu VIs written", (unsigned long)count);
    ctr64_log_line(line);
    if (reset)
        g_n = 0;
}

void ctr64_statehash_dump(void)
{
    dump_to("sdmc:/3ds/ctr64/statehash.bin", 1);
}

void ctr64_statehash_dump_pause(void)
{
    dump_to("sdmc:/3ds/ctr64/statehash_pause.bin", 0);
}
