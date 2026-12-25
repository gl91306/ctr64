/* The RDP on a second CPU core (New 3DS core 2).
 *
 * On the N64 the RDP renders frame N while the CPU runs the game logic of frame N+1. Here the
 * CPU emulation runs on the app core and GLideN64 on core 2: the core's calls into the graphics
 * plugin (display lists, VI updates) are queued to a worker thread instead of running inline.
 *
 *  - GLideN64 sees the N64 registers and RSP memory through a shadow copy (its GFX_INFO
 *    pointers are redirected here), refreshed from a snapshot taken when each call was queued,
 *    so the CPU may change the real ones meanwhile. RDRAM is shared, as on the N64 (games double
 *    buffer what the RSP and RDP read).
 *  - As on the N64, the RSP part of a display list task is done right away (audio tasks are not
 *    held up), while the RDP's "done" interrupt comes later in emulated time: the core checks
 *    from an event (rdp_core.c, ctr64_gfx_dlist_ready) and, when it is time, waits for the
 *    worker and applies what GLideN64 did to the registers (the RDP interrupt, DPC and SP
 *    status bits). Until then the CPU emulation runs on in parallel.
 *  - Every other plugin call waits for the queue to drain and runs inline, as do all calls
 *    when the option is off or core 2 is not available (Old 3DS).
 *
 * Save states, the HOME menu and shutdown drain the queue first (ctr64_gfx_drain). */
int ctr64_core1_ready(void); /* platform/ctr_jit.c */
#include <3ds.h>
#include <malloc.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "debug_crumb.h"
#include "core_host.h"
#include "api/m64p_plugin.h"
#include "device/device.h"
#include "device/r4300/interrupt.h"
#include "main/main.h"
#include "plugin/plugin.h"
#include "settings.h"

#define MI_INTR_DP 0x20

enum { R_MI, R_SP, R_DPC0, R_VI0 = R_DPC0 + 8, R_COUNT = R_VI0 + 14 };

typedef struct {
    unsigned int r[R_COUNT];
} Regs;

typedef enum { C_DLIST, C_SCREEN, C_VISTATUS, C_VIWIDTH, C_SHOWCFB, C_QUIT } Kind;

typedef struct {
    Kind kind;
    Regs in;
    u8 dmem[0x1000], imem[0x1000]; /* display lists only */
    unsigned char *dl; /* its commands (copy_list): dl_len bytes from RDRAM address dl_from */
    unsigned dl_from, dl_len, dl_cap;
    unsigned dl_nx, dl_x[3 * 128]; /* its sub-lists (copy_sublists): RDRAM from, length, offset in dl */
} Cmd;

typedef struct {
    Regs in, out;
    u64 start; /* system tick when queued */
    u64 done;  /* system tick when the worker finished it */
    unsigned cmd; /* its place in the queue (g_put) */
} DlResult;

#define QUEUE 6
#define RESULTS 8

static unsigned int *g_real[R_COUNT]; /* the core's registers */
static Regs g_shadow;                 /* what GLideN64's pointers point at */
static u8 g_shadow_dmem[0x1000] __attribute__((aligned(8)));
static u8 g_shadow_imem[0x1000] __attribute__((aligned(8)));
static unsigned char *g_real_dmem, *g_real_imem;
extern unsigned char *DMEM, *IMEM; /* GLideN64 (N64.cpp): the RSP memory the plugin uses */
static gfx_plugin_functions g_orig;

static Cmd g_queue[QUEUE];
static DlResult g_results[RESULTS];
static unsigned g_put, g_got;               /* commands queued / completed */
static unsigned g_dlists_put, g_dlists_got; /* display lists queued / completed */
static unsigned g_dlists_taken;             /* display list results consumed by the core */
static unsigned g_nodp_score = 64;          /* recent display lists without a full sync (x32); a game starts "mixing" until 64 lists with one */
bool ctr64_sync_yield;                      /* dev switch syncyield.txt (rsp_core.c update_sp_status) */
bool ctr64_gfx_forcedp;                     /* dev switch forcedp.txt (see ctr64_gfx_dlist_finish) */
/* A lost full sync the game then waits for (Donald Duck: Goin' Quackers after "New game"; the
 * picture froze, music played on): no display list for LOST_WAIT_VIS VIs after it. Then the
 * interrupt is raised late and the game's lists run inline from then on (no race left). Blast
 * Corps' intro sends two lists without a full sync on purpose and goes on with more lists, so
 * it is left alone (raising at once hung it). */
#define LOST_WAIT_VIS 30
static bool g_lost;
static unsigned g_lost_vi, g_lost_calls, g_dl_calls;
unsigned ctr64_gfx_lost_rescued; /* stats.log / core.log */
extern bool ctr64_gfx_inline_game, ctr64_gfx_infloop_seen;
extern unsigned ctr64_vi_count;
unsigned ctr64_gfx_dp_forced;               /* stats.log: lost full syncs raised anyway */
static LightLock g_lock;
/* Waits re-check their condition this often: a wakeup between cores was seen to get lost
 * (Azahar, SM64 with the audio thread: the CPU slept on with the task long done) */
#define WAKE_RECHECK_NS 250000LL
static CondVar g_changed;
static Thread g_thread;
static bool g_running;

bool ctr64_gfx_dlist_async;    /* the last display list went to the worker (read by rsp_core.c) */
unsigned ctr64_gfx_wait_ticks; /* CPU-side time spent waiting for the worker (stats) */
unsigned ctr64_gfx_wait_why[3];  /* of which: [0] a display list's RDP done, [1] queue full, [2] drains */
static int g_wait_why = 2;
unsigned ctr64_vi_count;       /* VIs queued, counted on the CPU thread (input scripts) */

/* ---- register snapshots ----------------------------------------------------------------------- */

static void snapshot(Regs *s)
{
    for (int i = 0; i < R_COUNT; i++)
        s->r[i] = g_real[i] ? *g_real[i] : 0;
}

/* GLideN64 only sets MI bits; other registers take the bits it changed */
static void apply_changes(const Regs *in, const Regs *out)
{
    if (g_real[R_MI])
        *g_real[R_MI] |= out->r[R_MI] & ~in->r[R_MI];
    for (int i = R_SP; i < R_COUNT; i++)
        if (g_real[i]) {
            const unsigned int changed = in->r[i] ^ out->r[i];
            *g_real[i] = (*g_real[i] & ~changed) | (out->r[i] & changed);
        }
}

/* ---- the worker --------------------------------------------------------------------------------- */

static void run(Kind kind)
{
    switch (kind) {
    case C_DLIST: g_orig.processDList(); break;
    case C_SCREEN: g_orig.updateScreen(); break;
    case C_VISTATUS: g_orig.viStatusChanged(); break;
    case C_VIWIDTH: g_orig.viWidthChanged(); break;
    case C_SHOWCFB: g_orig.showCFB(); break;
    case C_QUIT: break;
    }
}

const unsigned char *ctr64_dl_copy; /* the worker's display list (GLideN64 RSP.h), see copy_list */
unsigned ctr64_dl_from, ctr64_dl_len;
unsigned ctr64_dl_nx, ctr64_dl_xi; const unsigned *ctr64_dl_x; /* the copied sub-lists: from, length, offset triples */
unsigned ctr64_gfx_worker_ticks[3]; /* worker time: [0] idle, [1] display lists, [2] other calls */

static volatile bool g_abandon; /* ctr64_gfx_async_abandon */

/* The game changed a list's commands before the worker was through with it. They were copied
 * (copy_list), but not the vertices and matrices: Cruis'n USA rebuilds all of it in place once the
 * RSP is done, and now and then drew a frame from half of the next one. The second time, its lists
 * become streamed ones: the RSP task ends when the worker is done reading, as on an N64. */
static unsigned g_rewritten; /* lists, this game */
static bool g_deep_copy;     /* such a game: its sub-lists are copied too (copy_sublists) */
static void list_rewritten(void)
{
    extern bool ctr64_gfx_infloop_seen;
    extern void ctr64_log_line(const char *line);
    if (++g_rewritten != 2 || __atomic_load_n(&ctr64_gfx_infloop_seen, __ATOMIC_ACQUIRE))
        return;
    __atomic_store_n(&g_deep_copy, true, __ATOMIC_RELEASE);
    __atomic_store_n(&ctr64_gfx_infloop_seen, true, __ATOMIC_RELEASE);
    ctr64_log_line("video thread: the game reuses its display list memory early; tasks end when read from now on");
}
extern bool ctr64_lockstep; /* lockstep.c */
extern unsigned ctr64_lockstep_rdp;
extern void ctr64_jitter(int who);

/* A picture the CPU paints itself, without the RDP (Namco Museum 64's menu, every frame anew, into the
 * buffer on the screen): the worker reads it from RDRAM at the VI, and by then the CPU emulation was
 * already painting the next one: the menu showed without its logo or half of its entries. So after such a
 * picture the CPU waits at the VI until the next one is read (w_update_screen). */
static unsigned g_screens_put, g_screens_got;              /* updateScreen calls: queued, begun by the worker */
static volatile unsigned g_screen_read, g_screen_cfb;      /* the last one that needs RDRAM no more; that read a picture */
static bool g_in_screen;                                   /* worker */
static void screen_read(void)
{
    LightLock_Lock(&g_lock);
    __atomic_store_n(&g_screen_read, g_screens_got, __ATOMIC_RELEASE);
    CondVar_Broadcast(&g_changed);
    LightLock_Unlock(&g_lock);
}
void ctr64_gfx_picture_read(void) /* GLideN64 RDRAMtoColorBuffer.cpp: a picture has been taken from RDRAM */
{
    if (!g_in_screen || !g_running || threadGetCurrent() != g_thread)
        return;
    __atomic_store_n(&g_screen_cfb, g_screens_got, __ATOMIC_RELEASE);
    screen_read();
}

static void worker(void *arg)
{
    (void)arg;
    extern void ctr64_vfp_runfast(int who); /* main.c: VFP RunFast, per thread */
    ctr64_vfp_runfast(1);
    extern void crash_install_thread(void); /* crash.c */
    crash_install_thread();
    for (;;) {
        LightLock_Lock(&g_lock);
        const u64 t_idle = svcGetSystemTick();
        ctr64_gcrumb = "worker: idle";
        while (g_got == g_put && !g_abandon)
            CondVar_WaitTimeout(&g_changed, &g_lock, WAKE_RECHECK_NS);
        if (g_abandon) {
            LightLock_Unlock(&g_lock);
            break;
        }
        const u64 t_run = svcGetSystemTick();
        ctr64_gfx_worker_ticks[0] += (unsigned)(t_run - t_idle);
        Cmd *c = &g_queue[g_got % QUEUE];
        LightLock_Unlock(&g_lock);
        if (c->kind == C_QUIT)
            break;

        g_shadow = c->in;
        DlResult *res = NULL;
        if (c->kind == C_DLIST) {
            memcpy(g_shadow_dmem, c->dmem, sizeof(g_shadow_dmem));
            memcpy(g_shadow_imem, c->imem, sizeof(g_shadow_imem));
            g_shadow.r[R_MI] &= ~MI_INTR_DP;
            res = &g_results[g_dlists_got % RESULTS];
            res->in = g_shadow;
        }
        static const char *const kn[] = {"worker: dlist", "worker: updateScreen", "worker: viStatus", "worker: viWidth",
                                         "worker: showCFB", "worker: quit"};
        ctr64_gcrumb = (unsigned)c->kind < 6 ? kn[c->kind] : "worker: ?";
        ctr64_dl_copy = c->dl;
        ctr64_dl_from = c->dl_from;
        ctr64_dl_len = c->kind == C_DLIST ? c->dl_len : 0;
        ctr64_dl_x = c->dl_x;
        ctr64_dl_nx = c->kind == C_DLIST && c->dl_len ? c->dl_nx : 0;
        ctr64_jitter(1);
        if (c->kind == C_SCREEN) {
            g_screens_got++;
            g_in_screen = true;
        }
        run(c->kind);
        if (g_in_screen) {
            g_in_screen = false;
            screen_read();
        }
        ctr64_dl_len = ctr64_dl_nx = 0;
        if (c->kind == C_DLIST && c->dl_len && !ctr64_lockstep && /* lockstep: ctr64_gfx_dlist_finish */
            memcmp(c->dl, (const unsigned char *)g_dev.rdram.dram + c->dl_from, c->dl_len))
            list_rewritten();
        ctr64_gfx_worker_ticks[c->kind == C_DLIST ? 1 : 2] += (unsigned)(svcGetSystemTick() - t_run);
        if (res) {
            res->out = g_shadow;
            res->done = svcGetSystemTick();
        }

        LightLock_Lock(&g_lock);
        if (res)
            g_dlists_got++;
        g_got++;
        CondVar_Broadcast(&g_changed);
        LightLock_Unlock(&g_lock);
    }
}

static void probe_main(void *arg)
{
    (void)arg;
    svcExitThread();
}

int ctr64_gfx_worker_core = -1; /* the video worker's core, or -1 (audio_async.c follows it on Old 3DS) */

static bool start_worker(void)
{
    bool new3ds = false;
    APT_CheckNew3DS(&new3ds);
    if (ctr64_sim_o3ds())
        new3ds = false;
    /* New 3DS: core 2, the app's own. Old 3DS: core 1, shared with the system, which the app
     * may use for up to its CPU time limit (raised here to 80%; the system keeps the rest). */
    int core = 2;
    if (!new3ds && !ctr64_sim_o3ds()) {
        if (!ctr64_core1_ready())
            return false;
        core = 1;
    }
    /* Old 3DS simulation (sim_profile.txt o3ds_*): core 2 stands in for the Old 3DS's core 1, so
     * the work split matches (video, and audio: audio_async.c, on the second core) */
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    LightLock_Init(&g_lock);
    CondVar_Init(&g_changed);
    g_put = g_got = g_dlists_put = g_dlists_got = g_dlists_taken = 0;
    g_screens_put = g_screens_got = g_screen_read = g_screen_cfb = 0;
    g_thread = threadCreate(worker, NULL, 256 * 1024, prio - 1, core, false);
    g_running = g_thread != NULL;
    if (!g_running && core == 2 && ctr64_core1_ready() && !ctr64_sim_o3ds()) {
        /* New 3DS whose core 2 refuses threads (C860180C; seen after many app launches, until the
         * console is switched off): core 1, shared with the compile thread, instead of none */
        extern void ctr64_log_line(const char *line);
        ctr64_log_line("video thread: core 2 refused a thread, trying core 1");
        core = 1;
        g_thread = threadCreate(worker, NULL, 256 * 1024, prio - 1, core, false);
        g_running = g_thread != NULL;
    }
    ctr64_gfx_worker_core = g_running ? core : -1;
    {   /* core.log: whether the video thread runs (Smash Remix on a New 3DS once ran without it,
         * with nothing to say why) */
        extern void ctr64_log_line(const char *line);
        struct mallinfo mi = mallinfo();
        char line[160];
        snprintf(line, sizeof(line), "video thread: %s on core %d at VI %u (priority %ld, heap free %u KB)",
                 g_running ? "started" : "COULD NOT START", core, ctr64_vi_count, (long)(prio - 1),
                 (unsigned)(mi.fordblks / 1024));
        ctr64_log_line(line);
        if (!g_running) {
            /* why: the kernel's answer for a small thread on that core, and the system's CPU time
             * limit for core 1 (a New 3DS app gets its extra cores from the system) */
            static u8 probe_stack[4096] __attribute__((aligned(8)));
            Handle h = 0;
            const Result rc = svcCreateThread(&h, probe_main, 0, (u32 *)(probe_stack + sizeof(probe_stack)),
                                              prio - 1, core);
            if (R_SUCCEEDED(rc)) {
                svcWaitSynchronization(h, U64_MAX);
                svcCloseHandle(h);
            }
            u32 limit = 0;
            const Result rl = APT_GetAppCpuTimeLimit(&limit);
            s64 cores = 0;
            svcGetSystemInfo(&cores, 26, 0); /* number of cores the kernel runs */
            snprintf(line, sizeof(line), "video thread: probe thread on core %d -> %08lX; core 1 limit %lu%% (%08lX); "
                     "cores %lld", core, (unsigned long)rc, (unsigned long)limit, (unsigned long)rl, (long long)cores);
            ctr64_log_line(line);
        }
        core_host_flush_log();
    }
    return g_running;
}

/* a start that fails is tried again a second later, a few times per game (until then the graphics
 * run on the CPU thread, as with the setting off); reset when a game ends (ctr64_gfx_async_stop) */
static int g_start_tries;
static unsigned g_start_next_vi;

static bool threaded(void)
{
    if (!g_settings.threaded_video)
        return false;
    if (!g_running && g_start_tries < 5 && (int)(ctr64_vi_count - g_start_next_vi) >= 0) {
        g_start_tries++;
        g_start_next_vi = ctr64_vi_count + 60;
        start_worker();
    }
    return g_running;
}

volatile int ctr64_cpu_waiting; /* stall report: 10+why in wait_for, 1 in the audio wait */
void ctr64_gfx_debug(FILE *f)
{
    fprintf(f, "  gfx put %u got %u dlists put %u got %u taken %u | cpu waiting %d\n", g_put, g_got,
            g_dlists_put, g_dlists_got, g_dlists_taken, ctr64_cpu_waiting);
}

/* waits until `done` (a completion counter) reaches `target` */
static void wait_for(volatile unsigned *done, unsigned target, int why)
{
    if ((int)(__atomic_load_n(done, __ATOMIC_ACQUIRE) - target) >= 0)
        return;
    for (int s = 0; s < 64; s++) {
        if ((int)(__atomic_load_n(done, __ATOMIC_ACQUIRE) - target) >= 0)
            return;
    }
    const u64 t0 = svcGetSystemTick();
    if (why >= 0)
        ctr64_cpu_waiting = 10 + why;
    LightLock_Lock(&g_lock);
    while ((int)(__atomic_load_n(done, __ATOMIC_ACQUIRE) - target) < 0)
        CondVar_WaitTimeout(&g_changed, &g_lock, WAKE_RECHECK_NS);
    LightLock_Unlock(&g_lock);
    if (why >= 0) {
        ctr64_cpu_waiting = 0;
        const unsigned dt = (unsigned)(svcGetSystemTick() - t0);
        ctr64_gfx_wait_ticks += dt;
        ctr64_gfx_wait_why[why] += dt;
    }
}

void ctr64_gfx_drain(void)
{
    if (g_running)
        wait_for(&g_got, __atomic_load_n(&g_put, __ATOMIC_ACQUIRE), -1);
}

/* RDRAM the video thread writes to (frame and depth buffer clears: FrameBuffer.cpp). On an N64 the
 * RDP has cleared a frame buffer long before the game loads data into it. Star Fox 64 loads its
 * compressed data into the frame buffers at a scene's start; the clear of a list still on the
 * worker wiped it, the decompression ran wild over the memory and the game hung (audio thread in
 * an endless loop; every third boot in Azahar, HW 2026-11-22: 2 of 2). So a cartridge DMA into
 * such a range first waits for the lists on the worker. */
typedef struct {
    unsigned start, end;
} Range;
#define WROTE 12
static Range g_wrote[WROTE];
static unsigned g_wrote_next;
static volatile u32 g_wrote_seq; /* even = stable, odd = writer active */
unsigned ctr64_gfx_dma_waits; /* core.log */

void ctr64_gfx_wrote(unsigned start, unsigned end)
{
    __atomic_add_fetch(&g_wrote_seq, 1, __ATOMIC_ACQ_REL);
    for (int i = 0; i < WROTE; i++)
        if (start >= g_wrote[i].start && end <= g_wrote[i].end) {
            __atomic_add_fetch(&g_wrote_seq, 1, __ATOMIC_RELEASE);
            return;
        }
    /* grow the range it touches (a screen cleared in parts), else take the oldest entry */
    for (int i = 0; i < WROTE; i++) {
        Range *r = &g_wrote[i];
        if (!r->end || start > r->end || end < r->start)
            continue;
        const unsigned s = start < r->start ? start : r->start, e = end > r->end ? end : r->end;
        if (e - s > 0x100000)
            continue;
        r->start = s;
        r->end = e;
        __atomic_add_fetch(&g_wrote_seq, 1, __ATOMIC_RELEASE);
        return;
    }
    Range *r = &g_wrote[g_wrote_next++ % WROTE];
    r->start = start;
    r->end = end;
    __atomic_add_fetch(&g_wrote_seq, 1, __ATOMIC_RELEASE);
}

void ctr64_gfx_before_dma(unsigned start, unsigned len)
{
    if (!g_running || __atomic_load_n(&g_got, __ATOMIC_ACQUIRE) == g_put)
        return;
    bool hit = false;
    u32 s0, s1;
    do {
        s0 = __atomic_load_n(&g_wrote_seq, __ATOMIC_ACQUIRE);
        if (s0 & 1u) {
            hit = true; /* writer active: safer to drain */
            break;
        }
        hit = false;
        for (int i = 0; i < WROTE; i++) {
            if (g_wrote[i].end && start < g_wrote[i].end && start + len > g_wrote[i].start) {
                hit = true;
                break;
            }
        }
        s1 = __atomic_load_n(&g_wrote_seq, __ATOMIC_ACQUIRE);
    } while (s0 != s1);
    /* lockstep: the range may not be known yet (the worker has not got to its first clear), and
     * then it is chance which of the two is written last */
    if (ctr64_lockstep && len > 0x2000)
        hit = true;
    if (hit) {
        ctr64_gfx_dma_waits++;
        ctr64_gfx_drain();
    }
}

/* The commands of a display list, as the game's task describes them, copied when it is queued. The
 * game may use that memory again as soon as the RSP is done with the list, which is reported at
 * once: Cruis'n USA builds its next list in the same buffer, and the worker then read a list with
 * no frame buffer yet (it cleared RDRAM from address 0 on; the game stopped on a black screen).
 * Not for a streamed list that branches to itself, which the game goes on writing. */
#define DL_MAX 0x40000
bool ctr64_gfx_nodlcopy; /* dev switch nodlcopy.txt */
extern bool ctr64_gfx_stream; /* below */
bool ctr64_gfx_self_branch; /* GLideN64 (RSP.cpp): this game has a list that branches to itself */

/* A game that rewrites its lists early (list_rewritten) may not wait for the RSP at all. Mario in
 * the Multiverse submits its last warning-screen list and at once builds the next frame over the
 * same pool, sub-lists included; on an N64 the RSP has read them by then. On the worker the
 * sub-list was already half rewritten: a color image at RDRAM 0, width 1, and a 320x240 fill over
 * it cleared the OS globals (osRomBase), so the game's next ROM reads had no cart address and its
 * PI manager waited forever. For such games the lists the task calls (G_DL, G_BRANCH_Z) are
 * copied as well, found by walking the commands with the segment table they set. */
#define SUB_MAX_CMDS 16384
static unsigned g_walk_seg[16]; /* segment table as the walked lists set it (CPU thread) */
typedef struct { unsigned from, end; } Span;
static unsigned walk_resolve(unsigned a) { return (g_walk_seg[(a >> 24) & 0xF] + (a & 0xFFFFFF)) & 0x7FFFF8; }
/* the lists already walked this time, by start address (a list is often called many times) */
#define SEEN 2048
static unsigned g_seen[SEEN];
static bool seen_add(unsigned a)
{
    unsigned h = (a >> 3) * 2654435761u >> 21; /* 11 bits */
    for (unsigned k = 0; k < SEEN; k++, h = (h + 1) & (SEEN - 1)) {
        if (g_seen[h] == a + 1)
            return true;
        if (!g_seen[h]) {
            g_seen[h] = a + 1;
            return false;
        }
    }
    return true; /* full: as if walked */
}
#define SPANS 128
static void span_add(Span *s, unsigned *n, unsigned from, unsigned end)
{
    for (unsigned i = 1; i < *n; i++)
        if (from <= s[i].end + 0x400 && end + 0x400 >= s[i].from) { /* close: one copy */
            if (from < s[i].from) s[i].from = from;
            if (end > s[i].end) s[i].end = end;
            return;
        }
    if (*n < SPANS + 1) {
        s[*n].from = from;
        s[*n].end = end;
        ++*n;
        return;
    }
    /* full: the nearest one grows over it */
    unsigned best = 1, gap = ~0u;
    for (unsigned i = 1; i < *n; i++) {
        const unsigned g = from > s[i].end ? from - s[i].end : s[i].from > end ? s[i].from - end : 0;
        if (g < gap) gap = g, best = i;
    }
    if (from < s[best].from) s[best].from = from;
    if (end > s[best].end) s[best].end = end;
}
static int span_cmp(const void *a, const void *b)
{
    const Span *x = a, *y = b;
    return x->from < y->from ? -1 : x->from > y->from;
}
/* GLideN64 (RSP.cpp), while the worker is idle: where a list waiting in a branch to itself goes on (the
 * places it returns to, then its own; their number, 0: a new list) and the segment table */
extern unsigned ctr64_dl_resume(unsigned *pc, unsigned *segments);
/* walks the list at [from, from + len) and what it calls; fills s[1..] (s[0] is the list itself).
 * all (a streamed list in lockstep): from where the worker will start, and on through every branch, up to
 * the end or a branch to itself */
static unsigned walk_sublists(unsigned from, unsigned len, Span *s, bool all)
{
    const u32 *ram = (const u32 *)g_dev.rdram.dram;
    unsigned n = 1, budget = SUB_MAX_CMDS, sp = 0, stack[18], half1 = 0;
    s[0].from = from;
    s[0].end = from + len;
    /* the family from the list's own commands: F3DEX2 (0xDB MOVEWORD, 0xDE DL) or F3D/F3DEX
     * (0xBC MOVEWORD, 0x06 DL); else nothing is walked */
    int ex2 = -1;
    for (unsigned a = from; a < from + len && a < from + 0x200 && ex2 < 0; a += 8) {
        const unsigned op = ram[a >> 2] >> 24;
        if (op == 0xDB || op == 0xDE || op == 0xDF || op == 0xD9 || op == 0xD7) ex2 = 1;
        else if (op == 0xBC || op == 0xB8 || op == 0xBB || op == 0xB6 || op == 0xB7) ex2 = 0;
    }
    if (ex2 < 0)
        return 1;
    const unsigned op_dl = ex2 ? 0xDE : 0x06, op_end = ex2 ? 0xDF : 0xB8, op_mw = ex2 ? 0xDB : 0xBC;
    const unsigned op_half1 = ex2 ? 0xE1 : 0xB4, op_bz = ex2 ? 0x04 : 0xB0;
    unsigned pc = from, run = from;
    bool top = true; /* in the task's own list (already copied) */
    if (all) {
        unsigned at[18];
        const unsigned k = ctr64_dl_resume(at, g_walk_seg);
        for (unsigned i = 0; i < k; i++) {
            pc = run = at[i] & 0x7FFFF8;
            top = pc >= s[0].from && pc < s[0].end;
            if (i + 1 < k)
                stack[sp++] = pc | (top ? 1u : 0u);
        }
    }
    memset(g_seen, 0, sizeof(g_seen));
    while (budget--) {
        if (pc + 8 > 0x800000 || (top && pc >= s[0].end))
            break; /* the end of the task's list (only it is under the stack) */
        const u32 w0 = ram[pc >> 2], w1 = ram[(pc >> 2) + 1];
        const unsigned op = w0 >> 24;
        unsigned target = 0;
        bool end = false, branch = false;
        if (op == op_mw) {
            const unsigned index = ex2 ? (w0 >> 16) & 0xFF : w0 & 0xFF;
            const unsigned offset = ex2 ? w0 & 0xFFFF : (w0 >> 8) & 0xFFFF;
            if (index == 6)
                g_walk_seg[(offset >> 2) & 0xF] = w1 & 0xFFFFFF;
        } else if (op == op_half1) {
            half1 = w1;
        } else if (op == op_dl) {
            target = walk_resolve(w1);
            branch = ((w0 >> 16) & 0xFF) != 0;
        } else if (op == op_bz && half1) {
            target = walk_resolve(half1);
        } else if (op == op_end) {
            end = true;
        } else if (op == (ex2 ? 0xDDu : 0xAFu)) { /* a microcode load: stop */
            end = true;
        }
        if (all && branch && target == pc) /* waits here */
            break;
        if (all && branch && target >= s[0].from && target < s[0].end && (!top || target > pc)) {
            if (!top)
                span_add(s, &n, run, pc + 8);
            pc = run = target;
            top = true;
            continue;
        }
        if (target && sp < 18 && !(target >= s[0].from && target < s[0].end) && !seen_add(target)) {
            if (!top)
                span_add(s, &n, run, pc + 8);
            if (!branch)
                stack[sp++] = (pc + 8) | (top ? 1u : 0u);
            else if (top && !all)
                break; /* the task's list goes on elsewhere: the rest as before */
            pc = run = target;
            top = false;
            continue;
        }
        if (end || branch) {
            if (!top)
                span_add(s, &n, run, pc + 8);
            if (!sp)
                break;
            const unsigned back = stack[--sp];
            pc = run = back & ~7u;
            top = back & 1;
            continue;
        }
        pc += 8;
    }
    if (!top) {
        const unsigned end = pc < 0x800000 ? pc + 8 : 0x800000;
        if (run < end)
            span_add(s, &n, run, end); /* out of budget in a sub-list: what was walked */
    }
    return n;
}

/* The length of a list whose task gives none: up to its end command or a branch away. Resident Evil 2
 * fills in 0 (the microcode does not use it), so its lists were read in place, where the game may already
 * be writing new ones. 0: no end found. */
static unsigned list_length(unsigned from)
{
    const u32 *ram = (const u32 *)g_dev.rdram.dram;
    for (unsigned a = from; a + 8 <= 0x800000 && a < from + DL_MAX; a += 8) {
        const u32 w0 = ram[a >> 2];
        const unsigned op = w0 >> 24;
        if (op == 0xDF || op == 0xB8 || ((op == 0xDE || op == 0x06) && ((w0 >> 16) & 0xFF) == 1))
            return a + 8 - from;
    }
    return 0;
}

static void copy_list(Cmd *c)
{
    const unsigned from = *(unsigned *)(c->dmem + 0xFF0) & 0xFFFFF8;
    unsigned len = (*(unsigned *)(c->dmem + 0xFF4) + 7) & ~7u;
    if (!len)
        len = list_length(from);
    c->dl_len = 0;
    c->dl_nx = 0;
    const bool all = ctr64_lockstep && ctr64_gfx_stream;
    const bool deep = all || (g_deep_copy && !ctr64_gfx_self_branch);
    if (ctr64_gfx_nodlcopy || (ctr64_gfx_stream && !deep) || !len || len > DL_MAX || from + len > 0x800000)
        return;
    if (deep) {
        static Span s[SPANS + 1];
        const unsigned n = walk_sublists(from, len, s, all);
        qsort(s + 1, n - 1, sizeof(Span), span_cmp); /* RSP.h looks them up by address */
        unsigned total = len;
        for (unsigned i = 1; i < n; i++)
            total += s[i].end - s[i].from;
        if (total > DL_MAX)
            total = len, c->dl_nx = 0;
        else {
            unsigned off = len;
            for (unsigned i = 1; i < n; i++) {
                c->dl_x[3 * c->dl_nx] = s[i].from;
                c->dl_x[3 * c->dl_nx + 1] = s[i].end - s[i].from;
                c->dl_x[3 * c->dl_nx + 2] = off;
                off += s[i].end - s[i].from;
                c->dl_nx++;
            }
        }
        if (c->dl_cap < total) {
            const unsigned cap = (total + 0x3FFF) & ~0x3FFFu;
            unsigned char *p = realloc(c->dl, cap);
            if (!p) {
                c->dl_nx = 0;
                return;
            }
            c->dl = p;
            c->dl_cap = cap;
        }
        for (unsigned i = 0; i < c->dl_nx; i++)
            memcpy(c->dl + c->dl_x[3 * i + 2], (const unsigned char *)g_dev.rdram.dram + c->dl_x[3 * i], c->dl_x[3 * i + 1]);
    }
    if (c->dl_cap < len) {
        const unsigned cap = (len + 0x3FFF) & ~0x3FFFu;
        unsigned char *p = realloc(c->dl, cap);
        if (!p)
            return; /* read in place, as without the copy */
        c->dl = p;
        c->dl_cap = cap;
    }
    memcpy(c->dl, (const unsigned char *)g_dev.rdram.dram + from, len);
    c->dl_from = from;
    c->dl_len = len;
}

static void enqueue(Kind kind)
{
    /* wait for a free slot (and for a free display list result) */
    wait_for(&g_got, g_put - (QUEUE - 1), 1);
    if (kind == C_DLIST) {
        wait_for(&g_dlists_got, g_dlists_put - (RESULTS - 1), 1);
        /* Ensure we never overwrite an unconsumed result slot when Core 2 outruns Core 0. */
        if (g_dlists_put - g_dlists_taken >= RESULTS) {
            extern bool ctr64_gfx_dlist_finish(void);
            (void)ctr64_gfx_dlist_finish();
        }
    }
    Cmd *c = &g_queue[g_put % QUEUE];
    c->kind = kind;
    snapshot(&c->in);
    if (kind == C_DLIST) {
        memcpy(c->dmem, g_real_dmem, sizeof(c->dmem));
        memcpy(c->imem, g_real_imem, sizeof(c->imem));
        copy_list(c);
        g_results[g_dlists_put % RESULTS].start = svcGetSystemTick();
        g_results[g_dlists_put % RESULTS].cmd = g_put;
        g_dlists_put++;
    }
    LightLock_Lock(&g_lock);
    g_put++;
    CondVar_Broadcast(&g_changed);
    LightLock_Unlock(&g_lock);
}

/* inline call with the shadow registers (option off, or a call that must not be deferred) */
static void run_inline(Kind kind, void (*fn)(void))
{
    ctr64_gfx_drain();
    Regs in;
    snapshot(&in);
    g_shadow = in;
    /* the worker is idle (drained): the plugin works on the real RSP memory, no copies (Gauntlet
     * Legends restarts its self-looping display list ~30000 times a second; 16 KB of copies each
     * time cost more than the rest of the call) */
    DMEM = g_real_dmem;
    IMEM = g_real_imem;
    if (fn)
        fn();
    else
        run(kind);
    DMEM = g_shadow_dmem;
    IMEM = g_shadow_imem;
    apply_changes(&in, &g_shadow);
}

/* ---- the core's side ---------------------------------------------------------------------------- */

/* How long this console's display lists take from queued to drawn, in 1/16 VI: the longest of late.
 * The consoles of a multiplayer game tell each other, and the longest is what a list takes in emulated
 * time on all of them (netplay.c, ctr64_lockstep_rdp). */
static unsigned g_list_ticks;
static void list_took(u32 ticks)
{
    g_list_ticks -= g_list_ticks / 32;
    if (ticks > g_list_ticks)
        g_list_ticks = ticks;
}

unsigned ctr64_gfx_list_load(void)
{
    return g_list_ticks / (SYSCLOCK_ARM11 / 960);
}

/* the oldest queued display list: waits for it and applies its register changes; returns whether
 * it raised the RDP interrupt */
bool ctr64_gfx_dlist_finish(void)
{
    if (g_dlists_taken == g_dlists_put)
        return false;
    g_wait_why = 0;
    wait_for(&g_dlists_got, g_dlists_taken + 1, 0);
    const DlResult *res = &g_results[g_dlists_taken % RESULTS];
    g_dlists_taken++;
    list_took((u32)(res->done - res->start));
    if (ctr64_lockstep && g_put - res->cmd <= QUEUE) {
        /* list_rewritten here, at a moment both consoles agree on; its command may be overwritten by
         * now (many VI calls since), which is the same on both */
        const Cmd *c = &g_queue[res->cmd % QUEUE];
        if (c->dl_len && memcmp(c->dl, (const unsigned char *)g_dev.rdram.dram + c->dl_from, c->dl_len))
            list_rewritten();
    }
    apply_changes(&res->in, &res->out);
    bool dp = (res->out.r[R_MI] & MI_INTR_DP) != 0;
    if (dp && g_real[R_MI])
        *g_real[R_MI] &= ~MI_INTR_DP; /* the core raises it as an event (rdp_core.c) */
    /* A lost full sync: the game may reuse a display list's memory as soon as its RSP task is
     * done, before the worker has read it. Rayman 2 once rewrote a list that way (threaded only):
     * its full sync was gone, no RDP interrupt came and the game waited forever (the forum's
     * "freezes after ~5 minutes"; music plays on). Holding the task end until the worker has
     * read the list halved the game's frame rate. So a list without a full sync raises the
     * interrupt anyway while such lists are rare (a score: +32 per list without, -1 per list
     * with; Rayman 2 loses about 1 in 400, sometimes two close together). A game whose lists
     * mix keeps the score high after its first two and is left alone. */
    if (dp) {
        if (g_nodp_score)
            g_nodp_score--;
    } else {
        /* raising it anyway (the rule above) hung Blast Corps' intro on HW 2026-11-18: it sends
         * two lists without a full sync there. Rayman 2's lists run inline since (RSP.cpp), so
         * only counted now (stats.log); dev switch forcedp.txt: the old rule */
        if (g_nodp_score < 64) {
            dp = ctr64_gfx_forcedp;
            ctr64_gfx_dp_forced++;
            /* watched from the VI (w_update_screen): if the game sends no further display list,
             * it is waiting for that lost interrupt */
            g_lost = !dp && !ctr64_gfx_inline_game;
            g_lost_vi = ctr64_vi_count;
            g_lost_calls = g_dl_calls;
        }
        if (g_nodp_score < 4096)
            g_nodp_score += 32;
    }
    return dp;
}

/* When the RDP of a threaded display list is done in emulated time. The core checks every 1/16
 * VI (ctr64_gfx_dlist_step) from the start of the task:
 *  - the worker is done: complete;
 *  - below full speed (the speed limiter's verdict): emulate on, the more overlap the better;
 *  - else, while emulation is behind real time since the start (the CPU is busy, really
 *    overlapping the worker): emulate on; once it is ahead (the game idles, waiting for the
 *    frame, so emulated time races): wait for the worker, so emulated time does not outrun the
 *    real rendering time and the game paces its frames as with a real RDP;
 *  - after 2 VIs: wait in any case.
 *  - but a game at ctr64_gfx_defer_fps or less (OoT, MM: 3 VIs per frame; MK64: 2) emulates on to the VI's end even
 *    then: the speed limiter's wait at the VI end overlaps the worker. Waiting mid-VI made OoT's
 *    VIs 33 + 2 + 2 + 13 ms instead of 16.7 each, frames shown 33-58 ms apart instead of 50
 *    (hardware, 2026-11-10); a frame needs the RDP done only ~3 VIs later. Games at 30-60 fps
 *    keep the wait (a later "done" could cost them a frame). Dev switch nodefer.txt: off.
 * <data dir>/gfxdelay.txt (quarter VIs, ctr64_gfx_delay_q4) fixes the delay instead. */
unsigned ctr64_gfx_delay_q4; /* 0 = adaptive */
bool ctr64_gfx_nodefer;      /* dev switch nodefer.txt */
/* A finished display list is "done" no earlier in emulated time than the real time the worker
 * took (queued -> finished, in count cycles at full speed). Before, a finished worker meant done at
 * once: below full speed little emulated time passes per real millisecond, so the RDP looked
 * faster than it is and games that pick their frame rate from it chose a higher one, which slowed
 * emulation further (Conker HW: 30 instead of 20 fps where rendering takes 36 ms a frame, 65%
 * instead of ~100% speed). At full speed emulated time keeps up and nothing changes. Dev switch
 * rdpearly.txt: the old rule. */
bool ctr64_gfx_rdp_early;
unsigned ctr64_gfx_cap_vi = 2; /* "after 2 VIs: wait in any case"; dev switch rdpcap.txt (VIs) */
static bool g_slow_game;     /* <= ctr64_gfx_defer_fps game frames/s over the last 30 VIs (w_update_screen) */
/* 30: also 30 fps games (MK64's races, HW test 2: the CPU waited 13.4 ms per frame mid-VI for the RDP
 * while the worker idled 12.6 ms; 23% of frames shown 10-20 or 45-55 ms apart instead of 33).
 * Dev switch deferfps.txt (a number) overrides, e.g. 24 = the rule of HW test 2. */
unsigned ctr64_gfx_defer_fps = 30;
#define CTR64_DEFER_LISTS 4 /* most display lists per game frame for the wait to the VI end */

static unsigned vi_count_cycles(void)
{
    return g_dev.vi.delay ? g_dev.vi.delay : 780000;
}

/* Scripted tests (determ.txt: a VI number): until then the RDP is done 1/2 VI and an audio task 1/8
 * VI (audio_async.c) after the start in emulated time, however fast this console is, so the same
 * inputs go the same way through a game's menus every time. Real timing from then on. */
unsigned ctr64_determ_until;
bool ctr64_determ(void)
{
    return ctr64_lockstep || ctr64_vi_count < ctr64_determ_until;
}

unsigned ctr64_gfx_dlist_step(void)
{
    return ctr64_gfx_delay_q4 ? vi_count_cycles() * ctr64_gfx_delay_q4 / 4 : vi_count_cycles() / 16;
}

/* The game has polled memory in a wait loop since the list started: wait for the worker, below full
 * speed and in a slow game too? Choro Q 64 2 waits for its count of unfinished display lists to reach
 * 0, while its VI callback sends the next one; with the RDP done up to 2 VIs late the next was always
 * sent first and the count never reached 0 (black screen after the pak check, threaded video only).
 * But most games poll for every frame, and below full speed the late "done" is what lets them drop
 * frames instead of slowing down (Space Invaders, HW: 60 VI/s; waiting for each list 38). So: only
 * when it costs next to nothing (the last list took less than 2 ms), and for 3 VIs every 2 seconds,
 * so that a game stuck like that with longer lists goes on. */
static bool spin_wait(void)
{
    extern volatile unsigned ctr64_cpu_spun; /* new_dynarec.c, cleared at the list's start (rsp_core.c) */
    if (!ctr64_cpu_spun)
        return false;
    const DlResult *last = &g_results[(g_dlists_taken - 1) % RESULTS];
    return last->done - last->start < SYSCLOCK_ARM11 / 500 || ctr64_vi_count % 120 < 3;
}

/* `elapsed`: emulated count cycles since the newest pending display list started */
bool ctr64_gfx_dlist_ready(unsigned elapsed)
{
    if (ctr64_gfx_delay_q4 || g_dlists_taken == g_dlists_put)
        return true;
    const unsigned vi = vi_count_cycles();
    if (ctr64_determ())
        return elapsed >= vi / 16 * ctr64_lockstep_rdp;
    if (g_dlists_got != g_dlists_taken) {
        if (ctr64_gfx_rdp_early || elapsed >= ctr64_gfx_cap_vi * vi)
            return true;
        __sync_synchronize(); /* the result's ticks were written before g_dlists_got */
        const DlResult *r = &g_results[g_dlists_taken % RESULTS];
        const u64 took = (r->done - r->start) * (u64)vi * 60 / SYSCLOCK_ARM11;
        return elapsed >= took;
    }
    if (elapsed >= ctr64_gfx_cap_vi * vi)
        return true;
    if (spin_wait())
        return true;
    extern volatile bool ctr64_speed_behind;
    if (ctr64_speed_behind)
        return false;
    /* real time since the start, in count cycles at the N64's rate (VIs at 60 Hz) */
    const u64 real = (svcGetSystemTick() - g_results[g_dlists_taken % RESULTS].start) * (u64)vi * 60 / SYSCLOCK_ARM11;
    if (elapsed < real)
        return false;
    if (g_slow_game && !ctr64_gfx_nodefer) {
        extern uint32_t ctr64_gfx_start_count; /* rsp_core.c */
        const unsigned int *vi_at = get_event(&g_dev.r4300.cp0.q, VI_INT);
        if (vi_at && (int32_t)(*vi_at - (ctr64_gfx_start_count + elapsed)) > 0)
            return false; /* on to the VI's end, where the speed limiter waits anyway */
    }
    return true;
}

/* A display list that branches to itself (GLideN64 RSP.infloop: the RSP spins until the CPU
 * patches the list, then goes on) must run on the CPU thread: the game watches the SP status for
 * it at once, and the worker's answer comes too late (Gauntlet Legends: black screen, waiting
 * for an RDP that never finished). After the first one the game's display lists run inline. */
bool ctr64_gfx_infloop_seen; /* set by GLideN64 (RSP.cpp), cleared at game start */

/* Stream mode: such a game's display lists go to the worker after all, but the RSP task stays
 * open ("locked", as on an N64 where the RSP spins in the branch) until the worker is done with
 * the part up to the branch; then the core either ends the task or watches the branch and sends
 * the next part once the CPU has rewritten it (rsp_core.c). The CPU emulation runs on meanwhile:
 * Gauntlet Legends inline spent ~20 of its 40 ms per VI in GLideN64 (HW). Dev switch
 * nostream.txt: inline as before. */
bool ctr64_gfx_stream;   /* the last display list went to the worker in stream mode */
bool ctr64_gfx_nostream; /* dev switch */
bool ctr64_gfx_inline_game; /* set by GLideN64 (RSP.cpp) for a game whose lists must stay inline (Rayman 2) */
unsigned ctr64_gfx_stream_parts; /* stats.log */

static bool stream_wait(unsigned elapsed)
{
    const unsigned vi = vi_count_cycles();
    if (ctr64_determ())
        return elapsed >= vi / 16 * ctr64_lockstep_rdp;
    if (elapsed >= ctr64_gfx_cap_vi * vi)
        return true;
    if (spin_wait())
        return true;
    extern volatile bool ctr64_speed_behind;
    if (ctr64_speed_behind)
        return false;
    /* emulation ahead of real time since the part was queued: the game idles; wait */
    const u64 real = (svcGetSystemTick() - g_results[g_dlists_taken % RESULTS].start) * (u64)vi * 60 / SYSCLOCK_ARM11;
    return elapsed >= real;
}

/* the streamed part: 0 = the worker is still on it, 1 = it stopped at a branch to itself, 2 = the
 * list ended; *dp: it raised the RDP interrupt (the caller raises it in the core) */
int ctr64_gfx_stream_poll(unsigned elapsed, bool *dp)
{
    *dp = false;
    if (g_dlists_taken == g_dlists_put)
        return 2; /* nothing queued (cannot happen) */
    if (ctr64_determ() && !stream_wait(elapsed))
        return 0;
    if (g_dlists_got == g_dlists_taken) {
        if (!stream_wait(elapsed))
            return 0;
        g_wait_why = 0;
        wait_for(&g_dlists_got, g_dlists_taken + 1, 0);
    }
    __sync_synchronize(); /* the result was written before g_dlists_got */
    const DlResult *res = &g_results[g_dlists_taken % RESULTS];
    g_dlists_taken++;
    list_took((u32)(res->done - res->start));
    Regs out = res->out;
    const unsigned sp = out.r[R_SP];
    out.r[R_SP] = res->in.r[R_SP]; /* the SP status is the core's (task done or not) */
    *dp = (out.r[R_MI] & MI_INTR_DP) != 0;
    out.r[R_MI] &= ~MI_INTR_DP;
    apply_changes(&res->in, &out);
    return (sp & 0x1 /* SP_STATUS_HALT */) ? 2 : 1;
}

/* A microcode not seen yet: its first display list runs inline, so that GLideN64 can say (RSP.cpp,
 * ctr64_gfx_inline_game) that its lists must all stay inline. Boss Game Studios' (World Driver
 * Championship) waits in the middle of a list for signals from the CPU and answers with its own:
 * its first list on the worker already left the game waiting forever (black screen). */
#define UCODES 16
static unsigned g_ucodes[UCODES], g_nucodes;
static bool new_ucode(void)
{
    const unsigned uc = g_real_dmem ? *(unsigned *)(g_real_dmem + 0xFD0) : 0;
    for (unsigned i = 0; i < g_nucodes; i++)
        if (g_ucodes[i] == uc)
            return false;
    if (g_nucodes < UCODES)
        g_ucodes[g_nucodes++] = uc;
    else
        return false;
    return true;
}

static void w_process_dlist(void)
{
    g_dl_calls++;
    if (ctr64_lockstep && g_running) /* the flags below come from the lists before this one */
        wait_for(&g_dlists_got, g_dlists_put, 0);
    ctr64_gfx_stream = false;
    if (g_running && !ctr64_gfx_infloop_seen && new_ucode()) {
        extern unsigned ctr64_gfx_pending; /* rsp_core.c */
        if (g_dlists_taken == g_dlists_put && !ctr64_gfx_pending) {
            ctr64_gfx_dlist_async = false;
            run_inline(C_DLIST, NULL);
            return;
        }
        g_nucodes--; /* lists in flight: the next one */
    }
    /* in lockstep from a copy of all it reads (copy_list): the CPU rewrites the list meanwhile, so what the
     * worker found at a branch depended on real time (Gauntlet Legends: two consoles went apart) */
    if (ctr64_gfx_infloop_seen && !ctr64_gfx_nostream && !ctr64_gfx_inline_game && threaded()) {
        extern unsigned ctr64_gfx_pending; /* rsp_core.c */
        if (g_dlists_taken == g_dlists_put && !ctr64_gfx_pending) {
            ctr64_gfx_dlist_async = false;
            ctr64_gfx_stream = true;
            ctr64_gfx_stream_parts++;
            enqueue(C_DLIST);
            /* open until the worker says otherwise (the HLE set these before the call) */
            if (g_real[R_SP])
                *g_real[R_SP] &= ~(0x200u | 0x2u | 0x1u); /* TASKDONE, BROKE, HALT */
            return;
        }
    }
    ctr64_gfx_dlist_async = threaded() && !ctr64_gfx_infloop_seen;
    if (ctr64_gfx_dlist_async)
        enqueue(C_DLIST);
    else
        run_inline(C_DLIST, NULL);
}

unsigned ctr64_vi_frames; /* VIs whose origin changed (g_slow_game) */
/* The game's new frames for the profiler and stats.log: like ctr64_vi_frames, but an interlaced
 * picture (VI status serrate bit) moves the origin by one line every field within the same frame
 * (Ogre Battle 64, FIFA 99: +1 / +2 lines of one buffer, each VI), so such a step is not a new frame. */
unsigned ctr64_game_frames;
static void w_update_screen(void)
{
    static uint32_t last_origin;
    ctr64_vi_count++;
    extern void ctr64_pc_snap_tick(void); /* new_dynarec.c: the translated code on its way to the SD card */
    ctr64_pc_snap_tick();
    {
        extern void ctr64_statehash_vi(void); /* statehash.c: dev switch statehash.txt */
        ctr64_statehash_vi();
    }
    const uint32_t origin = g_dev.vi.regs[VI_ORIGIN_REG];
    if (origin != last_origin) {
        const uint32_t status = g_dev.vi.regs[VI_STATUS_REG];
        const uint32_t line = g_dev.vi.regs[VI_WIDTH_REG] * ((status & 3) == 3 ? 4 : 2);
        const uint32_t step = origin > last_origin ? origin - last_origin : last_origin - origin;
        if (!(status & 0x40) || step != line)
            ctr64_game_frames++;
        last_origin = origin;
        ctr64_vi_frames++;
    }
    {
        /* only a game that sends a few display lists per frame waits for the VI's end: each list's
         * "done" then comes at a VI end at the earliest. Mario Party 2's 4-player practice (split
         * screen) sends ~34 lists a frame, done one per VI: 5 frames a second instead of 15 (HW). */
        static unsigned win_vi, win_frames, win_calls;
        if (ctr64_vi_count - win_vi >= 30) {
            const unsigned frames = ctr64_vi_frames - win_frames;
            g_slow_game = frames * 60 <= (ctr64_vi_count - win_vi) * ctr64_gfx_defer_fps &&
                          g_dl_calls - win_calls <= CTR64_DEFER_LISTS * (frames ? frames : 1);
            win_vi = ctr64_vi_count;
            win_frames = ctr64_vi_frames;
            win_calls = g_dl_calls;
        }
    }
    if (g_lost) {
        if (g_dl_calls != g_lost_calls)
            g_lost = false; /* the game went on */
        else if (ctr64_vi_count - g_lost_vi >= LOST_WAIT_VIS) {
            g_lost = false;
            ctr64_gfx_lost_rescued++;
            ctr64_gfx_infloop_seen = ctr64_gfx_inline_game = true;
            signal_rcp_interrupt(&g_dev.mi, MI_INTR_DP);
            extern void ctr64_log_line(const char *line);
            ctr64_log_line("video thread: lost full sync, the game waited for it; raised it, display lists inline from now");
        }
    }
    if (threaded() && !ctr64_gfx_inline_game) {
        enqueue(C_SCREEN);
        g_screens_put++;
        /* not behind a display list: that would hold up a game that draws with the RDP */
        if (g_screens_put - __atomic_load_n(&g_screen_cfb, __ATOMIC_ACQUIRE) <= 4 && g_dlists_got == g_dlists_put)
            wait_for(&g_screen_read, g_screens_put, 1);
    } else
        run_inline(C_SCREEN, NULL);
}

static void w_vi_status(void)
{
    if (threaded() && !ctr64_gfx_inline_game)
        enqueue(C_VISTATUS);
    else
        run_inline(C_VISTATUS, NULL);
}

static void w_vi_width(void)
{
    if (threaded() && !ctr64_gfx_inline_game)
        enqueue(C_VIWIDTH);
    else
        run_inline(C_VIWIDTH, NULL);
}

static void w_show_cfb(void)
{
    if (threaded() && !ctr64_gfx_inline_game)
        enqueue(C_SHOWCFB);
    else
        run_inline(C_SHOWCFB, NULL);
}

/* calls that always run inline, after the queue */
static void w_process_rdp_list(void) { run_inline(C_QUIT, g_orig.processRDPList); }
static void w_change_window(void) { ctr64_gfx_drain(); g_orig.changeWindow(); }
static void w_rom_closed(void) { ctr64_gfx_drain(); g_orig.romClosed(); }
static int w_rom_open(void) { ctr64_gfx_drain(); memset((void *)g_wrote, 0, sizeof(g_wrote)); ctr64_gfx_infloop_seen = false; ctr64_gfx_inline_game = false; g_nucodes = 0; g_rewritten = 0; g_deep_copy = ctr64_gfx_self_branch = false; memset(g_walk_seg, 0, sizeof(g_walk_seg)); g_nodp_score = 64; g_lost = false; return g_orig.romOpen(); }
static void w_move_screen(int x, int y) { ctr64_gfx_drain(); g_orig.moveScreen(x, y); }
static void w_read_screen(void *d, int *w, int *h, int f) { ctr64_gfx_drain(); g_orig.readScreen(d, w, h, f); }
static void w_resize(int w, int h) { ctr64_gfx_drain(); g_orig.resizeVideoOutput(w, h); }
static void w_fb_read(unsigned int a) { ctr64_gfx_drain(); g_orig.fBRead(a); }
static void w_fb_write(unsigned int a, unsigned int s) { ctr64_gfx_drain(); g_orig.fBWrite(a, s); }
static void w_fb_info(void *p) { ctr64_gfx_drain(); g_orig.fBGetFrameBufferInfo(p); }

/* plugin.c (plugin_start_gfx): redirects GLideN64's register pointers to the shadow and wraps
 * the plugin calls */
void ctr64_gfx_async_install(gfx_plugin_functions *gfx, GFX_INFO *info)
{
    unsigned int **const ptrs[R_COUNT] = {
        &info->MI_INTR_REG,      &info->SP_STATUS_REG,   &info->DPC_START_REG,   &info->DPC_END_REG,
        &info->DPC_CURRENT_REG,  &info->DPC_STATUS_REG,  &info->DPC_CLOCK_REG,   &info->DPC_BUFBUSY_REG,
        &info->DPC_PIPEBUSY_REG, &info->DPC_TMEM_REG,    &info->VI_STATUS_REG,   &info->VI_ORIGIN_REG,
        &info->VI_WIDTH_REG,     &info->VI_INTR_REG,     &info->VI_V_CURRENT_LINE_REG, &info->VI_TIMING_REG,
        &info->VI_V_SYNC_REG,    &info->VI_H_SYNC_REG,   &info->VI_LEAP_REG,     &info->VI_H_START_REG,
        &info->VI_V_START_REG,   &info->VI_V_BURST_REG,  &info->VI_X_SCALE_REG,  &info->VI_Y_SCALE_REG,
    };
    _Static_assert(sizeof(ptrs) / sizeof(ptrs[0]) == R_COUNT, "register list");
    ctr64_gfx_drain();
    for (int i = 0; i < R_COUNT; i++) {
        g_real[i] = *ptrs[i];
        *ptrs[i] = &g_shadow.r[i];
    }
    g_real_dmem = info->DMEM;
    g_real_imem = info->IMEM;
    info->DMEM = g_shadow_dmem;
    info->IMEM = g_shadow_imem;

    if (gfx->processDList != w_process_dlist)
        g_orig = *gfx;
    gfx->processDList = w_process_dlist;
    gfx->updateScreen = w_update_screen;
    gfx->viStatusChanged = w_vi_status;
    gfx->viWidthChanged = w_vi_width;
    gfx->showCFB = w_show_cfb;
    if (g_orig.processRDPList) gfx->processRDPList = w_process_rdp_list;
    if (g_orig.changeWindow) gfx->changeWindow = w_change_window;
    if (g_orig.romClosed) gfx->romClosed = w_rom_closed;
    if (g_orig.romOpen) gfx->romOpen = w_rom_open;
    if (g_orig.moveScreen) gfx->moveScreen = w_move_screen;
    if (g_orig.readScreen) gfx->readScreen = w_read_screen;
    if (g_orig.resizeVideoOutput) gfx->resizeVideoOutput = w_resize;
    if (g_orig.fBRead) gfx->fBRead = w_fb_read;
    if (g_orig.fBWrite) gfx->fBWrite = w_fb_write;
    if (g_orig.fBGetFrameBufferInfo) gfx->fBGetFrameBufferInfo = w_fb_info;
}

/* the program ends on an error (crash.c): the worker stops after what it is doing, queued work is
 * dropped; waits at most 2 s */
void ctr64_gfx_async_abandon(void)
{
    if (!g_running || threadGetCurrent() == g_thread)
        return;
    g_abandon = true;
    threadJoin(g_thread, 2000000000LL);
}

/* frontend shutdown: stops the worker */
void ctr64_gfx_async_stop(void)
{
    g_start_tries = 0;
    g_start_next_vi = 0;
    if (!g_running)
        return;
    ctr64_gfx_drain();
    enqueue(C_QUIT);
    threadJoin(g_thread, U64_MAX);
    threadFree(g_thread);
    g_running = false;
}
