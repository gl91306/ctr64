/* Per-VI CPU/memory differential state hash (dev switch statehash.txt).
 *
 * Lazily allocated only when sdmc:/3ds/ctr64/statehash.txt exists (0 bytes in normal play).
 * Records a compact 24-byte FNV-1a snapshot once per VI on the CPU thread so dynarec vs
 * interpreter, r32 on vs off, or threaded vs inline runs can be diffed automatically with
 * tools/trace/firstdiff.py to pinpoint the exact first diverging VI.
 *
 * If statehash.txt contains "full", hashes all of RDRAM; otherwise samples 64 bytes per
 * 4 KB page (~128 KB/VI for 8 MB RDRAM). */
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
        g_full = 0;
        g_n = 0;
        g_vi = 0;
    }
    if (g_on < 0) {
        FILE *f = fopen("sdmc:/3ds/ctr64/statehash.txt", "r");
        g_on = f != NULL;
        if (f) {
            char buf[32] = {0};
            if (fgets(buf, sizeof(buf), f) && strstr(buf, "full"))
                g_full = 1;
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
    }

    u32 rh = 2166136261u;
    const u8 *dram = (const u8 *)g_dev.rdram.dram;
    const size_t dram_sz = g_dev.rdram.dram_size;
    if (dram && dram_sz) {
        if (g_full) {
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

static void dump_to(const char *path, int reset)
{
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
