#pragma once

#include "pica.h"

/* Every GPU address is expressed as an offset from this physical base (start of VRAM),
 * which covers VRAM and the FCRAM linear heap. */
#define PICA_BUFFER_BASE_PADDR 0x18000000u

/* libctru's GPUCMD_Add, inline: the same words in the same order. The library's version saves ten
 * registers and goes through a chunk loop for every call, and a draw makes about 35 calls of one
 * word each. Blocks over 256 words (never on the draw path) and a full buffer go to the library. */
static inline __attribute__((always_inline)) void pica_cmd_one(u32 header, u32 v)
{
    const u32 o = gpuCmdBufOffset;
    if (__builtin_expect(!gpuCmdBuf || o + 2 > gpuCmdBufSize, 0)) {
        GPUCMD_Add(header, &v, 1);
        return;
    }
    u32 *const p = gpuCmdBuf + o;
    p[0] = v;
    p[1] = header;
    gpuCmdBufOffset = o + 2;
}
static inline void pica_cmd_many(u32 header, const u32 *v, u32 n)
{
    const u32 o = gpuCmdBufOffset;
    if (__builtin_expect(!v || n < 2 || n > 256 || !gpuCmdBuf || o + n + 2 > gpuCmdBufSize, 0)) {
        GPUCMD_Add(header, v, n);
        return;
    }
    u32 *p = gpuCmdBuf + o;
    p[0] = v[0];
    p[1] = header | ((n - 1) << 20);
    p += 2;
    for (u32 i = 1; i < n; i++)
        *p++ = v[i];
    if ((n - 1) & 1)
        *p++ = 0; /* commands are 8-byte aligned */
    gpuCmdBufOffset = (u32)(p - gpuCmdBuf);
}
#undef GPUCMD_AddMaskedWrite
#undef GPUCMD_AddMaskedWrites
#undef GPUCMD_AddMaskedIncrementalWrites
#define GPUCMD_AddMaskedWrite(reg, mask, val) pica_cmd_one(GPUCMD_HEADER(0, (mask), (reg)), (val))
#define GPUCMD_AddMaskedWrites(reg, mask, vals, num) pica_cmd_many(GPUCMD_HEADER(0, (mask), (reg)), (vals), (num))
#define GPUCMD_AddMaskedIncrementalWrites(reg, mask, vals, num) \
    pica_cmd_many(GPUCMD_HEADER(1, (mask), (reg)), (vals), (num))

/* Marks all shadowed state stale; called at the start of each frame so a frame never
 * depends on what the previous one (or another process, after a suspend) left behind. */
void pica_state_reset(void);
/* Emits FRAMEBUFFER_FLUSH/INVALIDATE if anything was drawn since the last flush. */
void pica_state_flush_framebuffer(void);
/* Emits any pending uniform/attribute state; called right before a draw trigger. */
void pica_state_prepare_draw(void);

/* DEV (switch gpucheck.txt): logs to gpucheck.log GPU work that the hardware may hang on while
 * Azahar accepts it (sizes, alignment, empty ranges); at most 300 lines */
extern int pica_gpucheck;
void pica_check(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#define PICA_CHECK(cond, ...) do { if (pica_gpucheck && (cond)) pica_check(__VA_ARGS__); } while (0)
