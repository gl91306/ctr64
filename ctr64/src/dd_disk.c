/* 64DD disk images: see dd_disk.h.
 *
 * Save file (<saves>/<disk name>.ddsave): a header, a table with one entry per 16 KB piece of the
 * disk (0: unchanged, else its slot + 1), then the slots. A changed piece is written to a free slot
 * first and the table entry after that, so switching off in between keeps the old piece. */
#define _GNU_SOURCE /* strcasestr */
#include "dd_disk.h"
#include <dirent.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <3ds.h>

void ctr64_log_line(const char *s);

enum {
    SIZE_SDK = 0x03DEC800,  /* .ndd */
    SIZE_MAME = 0x0435B0C0, /* the same disk with unused tracks kept */
    BLOCK0 = 232 * 85,      /* bytes of a block in the outermost zone */
    HEAD = 16 * BLOCK0,     /* system data and disk ID: always in memory */
    ID_AT = 14 * BLOCK0,
    PIECE = 16 * 1024,
    MAX_PIECES = (SIZE_MAME + PIECE - 1) / PIECE,
    KEEP = 48,              /* pieces kept in memory */
    SECTOR_MAX = 256,
    IPL_SIZE = 0x400000
};

typedef struct {
    char magic[8];
    uint32_t piece, size;
    char id[4];
    uint32_t reserved[3];
} SaveHead;

typedef struct {
    int piece; /* -1: free */
    bool dirty;
    u32 used;
    u8 *data;
} Slot;

int ctr64_dd_active, ctr64_dd_cart, ctr64_dd_out;
uint8_t *ctr64_dd_rom;
size_t ctr64_dd_rom_size;

static struct {
    FILE *f, *save;
    char save_path[320];
    bool keep_in_memory; /* no save file: changed pieces must stay */
    size_t size;
    u8 *head;
    int16_t *where; /* piece -> slot in memory, -1: none */
    u16 *table;     /* piece -> slot in the save file + 1 */
    u8 *taken;      /* slots of the save file in use */
    Slot *slot;
    int nslot, cap;
    u32 tick;
    u64 last_write;
    size_t at; /* of the sector the core has now */
    u8 sector[SECTOR_MAX];
    char id[4];
    u32 reads, hits, writes;
    u64 read_ticks;
} D;

bool dd_is_disk_name(const char *file)
{
    const char *dot = strrchr(file, '.');
    return dot && !strcasecmp(dot, ".ndd");
}

static long file_size(FILE *f)
{
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    return n;
}

bool dd_read_info(const char *path, DdInfo *info)
{
    memset(info, 0, sizeof(*info));
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    const long n = file_size(f);
    u8 b[232];
    bool ok = false;
    /* the disk ID is in block 14, again in 15; every sector of the block repeats it */
    for (int k = 0; k < 2 && !ok && (n == SIZE_SDK || n == SIZE_MAME); k++) {
        if (fseek(f, ID_AT + k * BLOCK0, SEEK_SET) || fread(b, 1, sizeof(b), f) != sizeof(b))
            break;
        ok = true;
        for (int i = 0; i < 4; i++)
            ok = ok && b[i] >= 0x20 && b[i] < 0x7F;
    }
    /* system data of a development disk: in block 2, region 0 */
    static const u8 dev[5] = {0, 0, 0, 0, 0x10};
    u8 s[5] = {0};
    if (!fseek(f, 2 * BLOCK0, SEEK_SET) && fread(s, 1, sizeof(s), f) == sizeof(s))
        info->development = !memcmp(s, dev, sizeof(s));
    fclose(f);
    if (ok) {
        memcpy(info->id, b, 4);
        info->version = b[4];
    }
    return ok || n == SIZE_SDK || n == SIZE_MAME;
}

/* 0: not one for this disk; Japan's last one (v1.2) is best: the disks sold are Japanese */
static int ipl_rank(const char *path, bool development)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    u8 h[64] = {0}, b[64];
    const bool size = file_size(f) == IPL_SIZE;
    const bool read = fread(h, 1, sizeof(h), f) == sizeof(h);
    fclose(f);
    const int x = h[0] == 0x80 ? 0 : h[0] == 0x27 ? 1 : h[0] == 0x40 ? 3 : -1; /* byte order of the file */
    if (!size || !read || x < 0)
        return 0;
    for (int i = 0; i < 64; i++)
        b[i] = h[i ^ x];
    if (memcmp(b + 0x20, "64DD ", 5))
        return 0;
    const bool tool = !memcmp(b + 0x3B, "NDX", 3);
    if (tool != development)
        return 0;
    return memcmp(b + 0x3B, "NDDJ", 4) ? 1 : 2 + b[0x3F]; /* the US prototype comes last */
}

static int ipl_in(const char *dir, bool development, int best, char *out, size_t n)
{
    DIR *d = opendir(dir);
    if (!d)
        return best;
    struct dirent *e;
    while ((e = readdir(d))) {
        const char *dot = strrchr(e->d_name, '.');
        if (e->d_name[0] == '.' || !dot)
            continue;
        if (strcasecmp(dot, ".z64") && strcasecmp(dot, ".n64") && strcasecmp(dot, ".v64") && strcasecmp(dot, ".bin") &&
            strcasecmp(dot, ".rom"))
            continue;
        if (!strcasestr(e->d_name, "IPL") && !strcasestr(e->d_name, "64DD"))
            continue; /* in the games' folder not every ROM is opened */
        char path[400];
        snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        const int r = ipl_rank(path, development);
        if (r > best) {
            best = r;
            snprintf(out, n, "%s", path);
        }
    }
    closedir(d);
    return best;
}

bool dd_find_ipl(const char *data_dir, const char *disk_path, const DdInfo *info, char *out, size_t n)
{
    char dir[400];
    snprintf(dir, sizeof(dir), "%s/system", data_dir);
    int best = ipl_in(dir, info->development, 0, out, n);
    snprintf(dir, sizeof(dir), "%s", disk_path);
    char *slash = strrchr(dir, '/');
    if (slash) {
        *slash = 0;
        best = ipl_in(dir, info->development, best, out, n);
    }
    return best > 0;
}

bool dd_find_cart(const char *disk_path, const DdInfo *info, char *out, size_t n)
{
    static const struct {
        const char *disk, *cart, *name; /* start of the codes; a word in the cartridge's file name */
    } k_carts[] = {{"EFZ", "CFZ", "zero"}, {"DEZ", "CDZ", "dezaemon"}};
    int k = 0;
    while (k < 2 && strncmp(info->id, k_carts[k].disk, 3))
        k++;
    if (k == 2)
        return false;
    char dir[400];
    snprintf(dir, sizeof(dir), "%s", disk_path);
    char *slash = strrchr(dir, '/');
    if (!slash)
        return false;
    *slash = 0;
    DIR *d = opendir(dir);
    if (!d)
        return false;
    struct dirent *e;
    int best = 0;
    while ((e = readdir(d))) {
        const char *dot = strrchr(e->d_name, '.');
        if (e->d_name[0] == '.' || !dot || !strcasestr(e->d_name, k_carts[k].name) ||
            (strcasecmp(dot, ".z64") && strcasecmp(dot, ".n64") && strcasecmp(dot, ".v64")))
            continue;
        char path[400];
        u8 h[64];
        snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        FILE *f = fopen(path, "rb");
        if (!f)
            continue;
        const bool read = fread(h, 1, sizeof(h), f) == sizeof(h);
        fclose(f);
        const int x = h[0] == 0x80 ? 0 : h[0] == 0x37 ? 1 : 3;
        const char id[4] = {(char)h[0x3B ^ x], (char)h[0x3C ^ x], (char)h[0x3D ^ x], (char)h[0x3E ^ x]};
        if (!read || memcmp(id, k_carts[k].cart, 3))
            continue;
        const int r = id[3] == info->id[3] ? 2 : 1; /* the disk's own region */
        if (r > best) {
            best = r;
            snprintf(out, n, "%s", path);
        }
    }
    closedir(d);
    return best > 0;
}

static u8 *g_ipl;

bool dd_load_ipl(const char *ipl_path)
{
    FILE *f = fopen(ipl_path, "rb");
    u8 *p = f ? malloc(IPL_SIZE) : NULL;
    const bool ok = p && fread(p, 1, IPL_SIZE, f) == IPL_SIZE;
    if (f)
        fclose(f);
    if (!ok) {
        free(p);
        return false;
    }
    const int x = p[0] == 0x80 ? 3 : p[0] == 0x27 ? 2 : 0; /* to 32-bit words in memory order */
    for (size_t i = 0; x && i < IPL_SIZE; i += 4) {
        const u8 w[4] = {p[i], p[i + 1], p[i + 2], p[i + 3]};
        for (int k = 0; k < 4; k++)
            p[i + k] = w[k ^ x];
    }
    free(g_ipl);
    g_ipl = p;
    ctr64_dd_cart = 1;
    ctr64_dd_rom = p;
    ctr64_dd_rom_size = IPL_SIZE;
    return true;
}

/* ---- save file ---------------------------------------------------------------------------- */

static int pieces(void)
{
    return (int)((D.size + PIECE - 1) / PIECE);
}

static long slot_at(int slot)
{
    return (long)(sizeof(SaveHead) + MAX_PIECES * sizeof(u16) + (size_t)slot * PIECE);
}

static void save_open(void)
{
    SaveHead h;
    D.save = fopen(D.save_path, "r+b");
    if (!D.save)
        return;
    if (fread(&h, 1, sizeof(h), D.save) != sizeof(h) || memcmp(h.magic, "CTR64DD1", 8) || h.piece != PIECE ||
        h.size != D.size || memcmp(h.id, D.id, 4) ||
        fread(D.table, sizeof(u16), MAX_PIECES, D.save) != (size_t)MAX_PIECES) {
        ctr64_log_line("64DD: the save file does not belong to this disk, kept as .bad");
        fclose(D.save);
        D.save = NULL;
        memset(D.table, 0, MAX_PIECES * sizeof(u16));
        char bad[330];
        snprintf(bad, sizeof(bad), "%s.bad", D.save_path);
        remove(bad);
        rename(D.save_path, bad);
        return;
    }
    const long have = (file_size(D.save) - slot_at(0)) / PIECE;
    for (int i = 0; i < pieces(); i++)
        if (D.table[i]) {
            if (D.table[i] > have || D.table[i] > MAX_PIECES)
                D.table[i] = 0;
            else
                D.taken[D.table[i] - 1] = 1;
        }
}

static bool save_create(void)
{
    SaveHead h = {.piece = PIECE, .size = D.size};
    memcpy(h.magic, "CTR64DD1", 8);
    memcpy(h.id, D.id, 4);
    D.save = fopen(D.save_path, "w+b");
    return D.save && fwrite(&h, 1, sizeof(h), D.save) == sizeof(h) &&
           fwrite(D.table, sizeof(u16), MAX_PIECES, D.save) == (size_t)MAX_PIECES && !fflush(D.save);
}

static bool save_piece(Slot *s)
{
    if (!D.save && !save_create()) {
        if (D.save)
            fclose(D.save);
        D.save = NULL;
        return false;
    }
    int k = 0;
    while (k < MAX_PIECES && D.taken[k])
        k++;
    const int old = D.table[s->piece] - 1;
    if (k == MAX_PIECES)
        k = old;
    if (k < 0 || fseek(D.save, slot_at(k), SEEK_SET) || fwrite(s->data, 1, PIECE, D.save) != PIECE || fflush(D.save))
        return false;
    const u16 v = (u16)(k + 1);
    if (fseek(D.save, (long)(sizeof(SaveHead) + (size_t)s->piece * sizeof(u16)), SEEK_SET) ||
        fwrite(&v, 1, sizeof(v), D.save) != sizeof(v) || fflush(D.save))
        return false;
    D.table[s->piece] = v;
    D.taken[k] = 1;
    if (old >= 0 && old != k)
        D.taken[old] = 0;
    s->dirty = false;
    D.writes++;
    return true;
}

bool dd_flush(bool idle_only)
{
    if (!ctr64_dd_active || D.keep_in_memory || (idle_only && osGetTime() - D.last_write < 500))
        return true;
    bool ok = true;
    for (int i = 0; i < D.nslot; i++)
        if (D.slot[i].dirty)
            ok = save_piece(&D.slot[i]) && ok;
    static bool told;
    if (!ok && !told) {
        told = true;
        ctr64_log_line("64DD: FAILED to write the save file");
    }
    return ok;
}

/* ---- pieces ------------------------------------------------------------------------------- */

static Slot *piece_get(int p)
{
    D.tick++;
    if (D.where[p] >= 0) {
        Slot *s = &D.slot[D.where[p]];
        s->used = D.tick;
        D.hits++;
        return s;
    }
    Slot *s = NULL;
    if (D.nslot >= KEEP) {
        for (int i = 0; i < D.nslot; i++) /* the one not used for longest, unchanged ones first */
            if (!(D.slot[i].dirty && D.keep_in_memory) &&
                (!s || (s->dirty && !D.slot[i].dirty) || (s->dirty == D.slot[i].dirty && D.slot[i].used < s->used)))
                s = &D.slot[i];
        if (s && s->dirty && !save_piece(s))
            s = NULL;
    }
    if (!s) {
        if (D.nslot == D.cap) {
            const int cap = D.cap ? D.cap * 2 : KEEP;
            Slot *n = realloc(D.slot, (size_t)cap * sizeof(*n));
            if (!n)
                return NULL;
            D.slot = n;
            D.cap = cap;
        }
        u8 *data = malloc(PIECE);
        if (!data)
            return NULL;
        s = &D.slot[D.nslot];
        *s = (Slot){.piece = -1, .data = data};
        D.nslot++;
    }
    if (s->piece >= 0)
        D.where[s->piece] = -1;
    s->piece = -1;
    s->dirty = false;
    FILE *f = D.table[p] ? D.save : D.f;
    const long at = D.table[p] ? slot_at(D.table[p] - 1) : (long)p * PIECE;
    const size_t left = D.size - (size_t)p * PIECE; /* the image's last piece is short */
    const size_t want = D.table[p] || left > PIECE ? PIECE : left;
    memset(s->data, 0, PIECE);
    const u64 t0 = svcGetSystemTick();
    bool ok = false;
    for (int tries = 0; tries < 3 && !ok; tries++)
        ok = !fseek(f, at, SEEK_SET) && fread(s->data, 1, want, f) == want;
    if (!ok) { /* never kept: a write to it would save the hole over the disk's data */
        ctr64_log_line("64DD: a read from the SD card failed");
        return NULL;
    }
    D.read_ticks += svcGetSystemTick() - t0;
    D.reads++;
    s->piece = p;
    s->used = D.tick;
    D.where[p] = (int16_t)(s - D.slot);
    return s;
}

uint8_t *ctr64_dd_head(const void *unused)
{
    (void)unused;
    return D.head;
}

size_t ctr64_dd_size(const void *unused)
{
    (void)unused;
    return D.size;
}

uint8_t *ctr64_dd_sector(size_t offset)
{
    if (!ctr64_dd_active || ctr64_dd_out || offset >= D.size)
        return NULL;
    D.at = offset;
    const size_t len = D.size - offset < SECTOR_MAX ? D.size - offset : SECTOR_MAX; /* the last sectors are short */
    for (size_t done = 0; done < len;) {
        const size_t a = offset + done, in = a % PIECE;
        const size_t n = PIECE - in < len - done ? PIECE - in : len - done;
        const Slot *s = piece_get((int)(a / PIECE));
        if (!s)
            return NULL;
        memcpy(D.sector + done, s->data + in, n);
        done += n;
    }
    return D.sector;
}

void ctr64_dd_commit(size_t length)
{
    if (length > SECTOR_MAX)
        length = SECTOR_MAX;
    for (size_t done = 0; done < length;) {
        const size_t a = D.at + done, in = a % PIECE;
        const size_t n = PIECE - in < length - done ? PIECE - in : length - done;
        Slot *s = piece_get((int)(a / PIECE));
        if (!s)
            return;
        if (memcmp(s->data + in, D.sector + done, n)) {
            memcpy(s->data + in, D.sector + done, n);
            s->dirty = true;
        }
        if (a < HEAD)
            memcpy(D.head + a, D.sector + done, a + n > HEAD ? HEAD - a : n);
        done += n;
    }
    D.last_write = osGetTime();
}

static void disk_free(void)
{
    for (int i = 0; i < D.nslot; i++)
        free(D.slot[i].data);
    free(D.slot);
    free(D.head);
    free(D.where);
    free(D.table);
    free(D.taken);
    if (D.save)
        fclose(D.save);
    if (D.f)
        fclose(D.f);
    memset(&D, 0, sizeof(D));
}

/* into an empty D */
static bool disk_open(const char *path, const char *save_path)
{
    DdInfo info;
    if (!dd_read_info(path, &info) || !(D.f = fopen(path, "rb")))
        return false;
    setvbuf(D.f, NULL, _IONBF, 0);
    D.size = (size_t)file_size(D.f);
    memcpy(D.id, info.id, 4);
    D.head = malloc(HEAD);
    D.where = malloc(MAX_PIECES * sizeof(*D.where));
    D.table = calloc(MAX_PIECES, sizeof(*D.table));
    D.taken = calloc(MAX_PIECES, 1);
    if (!D.head || !D.where || !D.table || !D.taken || fread(D.head, 1, HEAD, D.f) != HEAD)
        return false;
    memset(D.where, 0xFF, MAX_PIECES * sizeof(*D.where));
    D.keep_in_memory = save_path == NULL;
    if (save_path) {
        snprintf(D.save_path, sizeof(D.save_path), "%s", save_path);
        save_open();
    }
    return true;
}

void dd_close(void)
{
    if (!ctr64_dd_active && !D.f)
        return;
    dd_flush(false);
    disk_free();
    ctr64_dd_active = ctr64_dd_cart = ctr64_dd_out = 0;
    free(g_ipl);
    g_ipl = NULL;
    ctr64_dd_rom = NULL; /* without a cartridge it was the core's */
    ctr64_dd_rom_size = 0;
}

bool dd_open(const char *path, const char *save_path)
{
    dd_close();
    if (!disk_open(path, save_path)) {
        disk_free();
        return false;
    }
    ctr64_dd_active = 1;
    return true;
}

bool dd_swap(const char *path, const char *save_path)
{
    if (!ctr64_dd_active)
        return false;
    dd_flush(false);
    for (int i = 0; i < D.nslot; i++)
        if (D.slot[i].dirty && !D.keep_in_memory)
            return false; /* not written: the disk stays */
    const __typeof__(D) old = D;
    memset(&D, 0, sizeof(D));
    if (!disk_open(path, save_path)) {
        disk_free();
        D = old;
        return false;
    }
    const __typeof__(D) now = D;
    D = old;
    disk_free();
    D = now;
    return true;
}

void dd_stats(char *out, size_t n)
{
    int dirty = 0;
    for (int i = 0; i < D.nslot; i++)
        dirty += D.slot[i].dirty;
    snprintf(out, n, "64DD: %lu pieces read in %lu ms, %lu written, %d changed in memory", (unsigned long)D.reads,
             (unsigned long)(D.read_ticks / CPU_TICKS_PER_MSEC),
             (unsigned long)D.writes, dirty);
}
