/* Video event trace (development, tools/trace/PLAN.md). With sdmc:/3ds/ctr64/vtrace.txt the video
 * path records its events into a ring buffer: VI decisions, presents, color images, fills, display
 * lists. At game close the last VTRACE_N events go to sdmc:/3ds/ctr64/vtrace.bin; tools/trace/
 * vtrace.py prints them. One run shows what the video path did, instead of a switch bisect. */
#include <stdio.h>
#include <string.h>
#include <3ds.h>

#define VTRACE_N 16384
typedef struct { u32 type, vi, a, b, c, d; } VEvent;
static VEvent g_ring[VTRACE_N];
static u32 g_n;
int ctr64_vtrace_on = -1; /* -1: not looked at yet */
static u32 g_vi;

int ctr64_vtrace_enabled(void)
{
    /* looked at again for every game: the app stays up between remote runs */
    extern unsigned int ctr64_game_starts; /* core_host.c */
    static unsigned int seen_game;
    if (seen_game != ctr64_game_starts) {
        seen_game = ctr64_game_starts;
        ctr64_vtrace_on = -1;
        g_n = 0;
        g_vi = 0;
    }
    if (ctr64_vtrace_on < 0) {
        FILE *f = fopen("sdmc:/3ds/ctr64/vtrace.txt", "r");
        ctr64_vtrace_on = f != NULL;
        if (f) {
            fclose(f);
            extern void ctr64_log_line(const char *line);
            ctr64_log_line("vtrace: on (vtrace.txt)");
            /* Type 13 = SESSION marker so stale vtrace_pause.bin files are immediately caught. */
            VEvent *e = &g_ring[g_n++ % VTRACE_N];
            e->type = 13;
            e->vi = g_vi;
            e->a = ctr64_game_starts;
            e->b = g_vi;
            e->c = 0;
            e->d = 0;
        }
    }
    return ctr64_vtrace_on;
}

void ctr64_vtrace(u32 type, u32 a, u32 b, u32 c, u32 d)
{
    if (!ctr64_vtrace_enabled())
        return;
    if (type == 1)
        g_vi++;
    VEvent *e = &g_ring[g_n++ % VTRACE_N];
    e->type = type;
    e->vi = g_vi;
    e->a = a;
    e->b = b;
    e->c = c;
    e->d = d;
}

static void dump_to(const char *path, int reset)
{
    if (ctr64_vtrace_on != 1 || !g_n)
        return;
    extern void ctr64_log_line(const char *line);
    FILE *f = fopen(path, "wb");
    if (!f) {
        ctr64_log_line("vtrace: cannot write vtrace.bin");
        return;
    }
    const u32 count = g_n < VTRACE_N ? g_n : VTRACE_N;
    const u32 first = g_n - count;
    fwrite("VTR1", 1, 4, f);
    fwrite(&count, 4, 1, f);
    for (u32 i = 0; i < count; i++)
        fwrite(&g_ring[(first + i) % VTRACE_N], sizeof(VEvent), 1, f);
    fclose(f);
    {
        char line[64];
        snprintf(line, sizeof(line), "vtrace: %lu events written", (unsigned long)count);
        ctr64_log_line(line);
    }
    if (reset)
        g_n = 0;
}

/* game close: sdmc:/3ds/ctr64/vtrace.bin */
void ctr64_vtrace_dump(void)
{
    dump_to("sdmc:/3ds/ctr64/vtrace.bin", 1);
}

/* the pause menu opened (menu.c): the events up to that moment, kept apart from the dump at game close */
void ctr64_vtrace_dump_pause(void)
{
    dump_to("sdmc:/3ds/ctr64/vtrace_pause.bin", 0);
}
