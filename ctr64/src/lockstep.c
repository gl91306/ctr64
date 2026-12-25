/* Lockstep: every emulated decision depends on emulated time only, never on how fast this console or
 * its threads are, so that two consoles given the same inputs compute the same thing (netplay.c).
 * What it changes: the RDP of a display list is done ctr64_lockstep_rdp/16 VI after its start
 * (gfx_async.c), an audio task 1/8 VI, on whatever thread it ran (audio_async.c, rsp_core.c), and
 * what the video worker finds out about a game is looked at at fixed moments.
 *
 * Development switches in the data folder:
 *   netdeterm.txt  "1", or the RDP time in 1/16 VI: lockstep mode without a network
 *   jitter.txt     "<seed> <max us>": random delays in the threads. Azahar's clock is emulated, so two
 *                  runs there are the same anyway; only with these does a comparison of their state
 *                  hashes (statehash.txt, tools/netplay/determ.py) prove anything. */
#include <3ds.h>
#include <stdbool.h>
#include <stdio.h>

bool ctr64_lockstep;
unsigned ctr64_lockstep_rdp = 14; /* multiplayer: agreed on for each VI (netplay.c) */

static unsigned g_jitter_us;
static u32 g_seed[3];

void ctr64_jitter(int who) /* 0 CPU (before each VI), 1 video worker, 2 audio thread */
{
    if (!g_jitter_us)
        return;
    g_seed[who] = g_seed[who] * 1664525u + 1013904223u;
    const u32 r = g_seed[who] >> 8;
    if (r & 1) /* half of the time none */
        svcSleepThread((s64)(1 + (r >> 1) % g_jitter_us) * 1000);
}

void ctr64_lockstep_init(const char *data_dir)
{
    extern void ctr64_log_line(const char *line);
    char path[300], line[120];
    unsigned a = 0, b = 0;
    ctr64_lockstep = false;
    ctr64_lockstep_rdp = 14;
    g_jitter_us = 0;
    snprintf(path, sizeof(path), "%s/netdeterm.txt", data_dir);
    FILE *f = fopen(path, "r");
    if (f) {
        ctr64_lockstep = true;
        if (fscanf(f, "%u", &a) == 1 && a > 1 && a <= 32)
            ctr64_lockstep_rdp = a;
        fclose(f);
        snprintf(line, sizeof(line), "lockstep: on, RDP done after %u/16 VI", ctr64_lockstep_rdp);
        ctr64_log_line(line);
    }
    snprintf(path, sizeof(path), "%s/jitter.txt", data_dir);
    f = fopen(path, "r");
    if (f) {
        a = b = 0;
        if (fscanf(f, "%u %u", &a, &b) == 2)
            g_jitter_us = b;
        fclose(f);
        for (int i = 0; i < 3; i++)
            g_seed[i] = a * 2654435761u + (u32)i * 40503u;
        snprintf(line, sizeof(line), "jitter: seed %u, up to %u us", a, g_jitter_us);
        ctr64_log_line(line);
    }
}
