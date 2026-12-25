/* See home_icon.h. The CIA is the template of ../forwarder/build.py with the ROM's path, the name, the
 * pictures and a title ID of its own written in, and its hashes made again (the signatures stay
 * wrong, as with every homebrew title). */
#include "home_icon.h"
#include "ui/ui.h"

#include <mbedtls/sha256.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <zlib.h>

#define LIST_FILE "sdmc:/3ds/ctr64/home_icons.txt" /* "<title ID> <ROM path>" per icon */
#define PATH_ROOM 400
#define TEMPLATE_ID 0x000400000A000000ULL
/* unique IDs 0xA0000-0xBFFFF: no retail game is there */
#define TITLE_OF(n) (0x0004000000000000ULL | (u64)(0xA0000u + ((n) & 0x1FFFFu)) << 8)

void ctr64_file_made(const char *path); /* devfiles.c */
static FILE *list_open(void);
extern const u32 home_icon_template[]; /* data/forwarder.bin (home_icon_data.S) */
enum { T_MAGIC, T_SIZE, T_PATH, T_ICON, T_ICON2, T_LZ, T_TEX, T_TEX2, T_PACKED, T_WORDS };

bool home_icon_supported(void) { return !envIsHomebrew(); }

/* ---- which game has which title ---------------------------------------------------------- */

static bool parse_line(char *line, u64 *id, char **path)
{
    line[strcspn(line, "\r\n")] = 0;
    char *end;
    *id = strtoull(line, &end, 16);
    if (*end != ' ' || !end[1])
        return false;
    *path = end + 1;
    return true;
}

/* the title of this game, 0 if none is noted */
static u64 title_for(const char *rom)
{
    FILE *f = list_open();
    char line[PATH_ROOM + 32];
    u64 id, found = 0;
    char *path;
    while (f && !found && fgets(line, sizeof(line), f))
        if (parse_line(line, &id, &path) && !strcmp(path, rom))
            found = id;
    if (f)
        fclose(f);
    return found;
}

/* the list; after a power-off between note_title's remove and rename it is still the .tmp file */
static FILE *list_open(void)
{
    FILE *f = fopen(LIST_FILE, "r");
    if (!f && rename(LIST_FILE ".tmp", LIST_FILE) == 0) {
        ctr64_file_made(LIST_FILE);
        f = fopen(LIST_FILE, "r");
    }
    return f;
}

/* notes the title of a game (0: forgets it) */
static bool note_title(const char *rom, u64 title)
{
    FILE *in = list_open(), *out = fopen(LIST_FILE ".tmp", "w");
    if (!out) {
        if (in)
            fclose(in);
        return false;
    }
    char line[PATH_ROOM + 32];
    u64 id;
    char *path;
    while (in && fgets(line, sizeof(line), in))
        if (parse_line(line, &id, &path) && strcmp(path, rom) != 0)
            fprintf(out, "%016llx %s\n", id, path);
    if (in)
        fclose(in);
    if (title)
        fprintf(out, "%016llx %s\n", title, rom);
    const bool ok = !ferror(out);
    if (fclose(out) || !ok) {
        remove(LIST_FILE ".tmp");
        return false;
    }
    remove(LIST_FILE);
    if (rename(LIST_FILE ".tmp", LIST_FILE) != 0)
        return false;
    ctr64_file_made(LIST_FILE);
    return true;
}

static bool title_exists(u64 id)
{
    AM_TitleEntry e;
    return R_SUCCEEDED(AM_GetTitleInfo(MEDIATYPE_SD, 1, &id, &e));
}

/* The version for the title's next installation. The HOME Menu shows the icon it has cached until the
 * version changes, also after the title was deleted and made again: so it follows the clock (one step is
 * 68 minutes), and is higher than the installed one in any case. */
static u16 next_version(u64 id)
{
    AM_TitleEntry e;
    const u32 now = (u32)(((u64)time(NULL) >> 12) & 0x7FFF) + 1;
    const u32 min = R_SUCCEEDED(AM_GetTitleInfo(MEDIATYPE_SD, 1, &id, &e)) ? e.version + 1u : 1;
    const u32 v = now > min ? now : min;
    return (u16)(v > 0xFFFF ? 0xFFFF : v);
}

bool home_icon_installed(const char *rom)
{
    const u64 id = title_for(rom);
    if (!id || R_FAILED(amInit()))
        return false;
    const bool yes = title_exists(id); /* the user may have deleted it in System Settings */
    amExit();
    return yes;
}

/* a title ID that nothing on this console has yet (am is open) */
static u64 new_title(const char *rom)
{
    u32 h = 2166136261u;
    for (const char *p = rom; *p; p++)
        h = (h ^ (u8)*p) * 16777619u;
    h ^= h >> 17;
    for (int i = 0; i < 64; i++, h += 0x9E37u) {
        const u64 id = TITLE_OF(h);
        if (id != TEMPLATE_ID && !title_exists(id))
            return id;
    }
    return 0;
}

/* ---- pictures ----------------------------------------------------------------------------- */

static u32 tiled(u32 x, u32 y, u32 w)
{
    const u32 m = (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3;
    return ((y >> 3) * (w >> 3) + (x >> 3)) * 64 + m;
}

/* the mean colour of the art under one pixel of a dw x dh copy: r, g, b 0..255; returns alpha 0..255 */
static int sample(const u16 *art, int w, int h, int dw, int dh, int x, int y, int rgb[3])
{
    int x0 = x * w / dw, x1 = (x + 1) * w / dw, y0 = y * h / dh, y1 = (y + 1) * h / dh;
    if (x1 <= x0)
        x1 = x0 + 1;
    if (y1 <= y0)
        y1 = y0 + 1;
    int n = 0, a = 0, r = 0, g = 0, b = 0;
    for (int j = y0; j < y1; j++)
        for (int i = x0; i < x1; i++, n++) {
            const u16 p = art[tiled((u32)i, (u32)j, 256)];
            if (p & 1) {
                a++;
                r += p >> 11;
                g += (p >> 6) & 31;
                b += (p >> 1) & 31;
            }
        }
    if (a) {
        rgb[0] = r * 255 / (31 * a);
        rgb[1] = g * 255 / (31 * a);
        rgb[2] = b * 255 / (31 * a);
    }
    return a * 255 / n;
}

typedef struct { int x, y, w, h; } Box;
typedef struct { u8 *data; u32 w, base; bool lz; } Tex; /* RGB565, tiled; lz: at base in the banner's LZ11 data */

/* the places for the picture and the name (../forwarder/build.py, banner3d.py) */
static const Box k_screen = {0, 0, 160, 120}, k_label = {148, 188, 56, 34}, k_name = {64, 4, 150, 44};
/* the badge covers the window's bottom right corner (its box goes past the window, so only its top left
 * is round); the picture is the window's upper part, art_h high */
typedef struct { Box window, badge; int r, badge_r, art_h; } Icon;
static const Icon k_icon48 = {{4, 4, 40, 40}, {30, 32, 20, 18}, 0, 4, 31};
static const Icon k_icon24 = {{2, 2, 20, 20}, {14, 15, 12, 11}, 0, 2, 15};

static void put_pixel(const Tex *t, int x, int y, const int c[3])
{
    const u16 v = (u16)((c[0] >> 3) << 11 | (c[1] >> 2) << 5 | c[2] >> 3);
    const u32 at = t->base + tiled((u32)x, (u32)y, t->w) * 2;
    for (u32 k = 0; k < 2; k++) /* the LZ11 data is literals only: a flag byte before every 8 */
        t->data[t->lz ? 4 + (at + k) + (at + k) / 8 + 1 : at + k] = (u8)(v >> (8 * k));
}

/* the art in a box: all of it when a side or more than a tenth would be lost, over a dark copy that
 * fills the box; else it fills the box itself */
static void put_art(const Tex *t, Box b, const u16 *art, int w, int h)
{
    int cw = b.w, ch = (b.w * h + w / 2) / w; /* fills the box */
    if (ch < b.h) {
        ch = b.h;
        cw = (b.h * w + h / 2) / h;
    }
    int dw = b.w, dh = (b.w * h + w / 2) / w; /* fits in it */
    if (dh > b.h) {
        dh = b.h;
        dw = (b.h * w + h / 2) / h;
    }
    dw = dw < 1 ? 1 : dw;
    dh = dh < 1 ? 1 : dh;
    const bool fill = cw * 10 <= b.w * 11 && ch * 10 <= b.h * 11;
    const int ox = (b.w - dw) / 2, oy = (b.h - dh) / 2;
    for (int y = 0; y < b.h; y++)
        for (int x = 0; x < b.w; x++) {
            int c[3] = {0, 0, 0};
            const bool in = !fill && x >= ox && x < ox + dw && y >= oy && y < oy + dh;
            const int a = in ? sample(art, w, h, dw, dh, x - ox, y - oy, c)
                             : sample(art, w, h, cw, ch, x + (cw - b.w) / 2, y + (ch - b.h) / 2, c);
            for (int k = 0; k < 3; k++)
                c[k] = c[k] * a / 255 * (in || fill ? 8 : 3) / 8;
            put_pixel(t, b.x + x, b.y + y, c);
        }
}

/* x, y is in a box with round corners */
static bool in_round(Box b, int r, int x, int y)
{
    x -= b.x;
    y -= b.y;
    if (x < 0 || y < 0 || x >= b.w || y >= b.h)
        return false;
    const int dx = x < r ? 2 * (r - x) - 1 : x >= b.w - r ? 2 * (x - b.w + r) + 1 : 0;
    const int dy = y < r ? 2 * (r - y) - 1 : y >= b.h - r ? 2 * (y - b.h + r) + 1 : 0;
    return dx * dx + dy * dy <= 4 * r * r;
}

/* the art fills its part of the icon's window: what is too much is cut off on both sides */
static void put_icon(const Tex *t, const Icon *i, const u16 *art, int w, int h)
{
    const Box b = {i->window.x, i->window.y, i->window.w, i->art_h};
    int cw = b.w, ch = (b.w * h + w / 2) / w;
    if (ch < b.h) {
        ch = b.h;
        cw = (b.h * w + h / 2) / h;
    }
    for (int y = b.y; y < b.y + b.h; y++)
        for (int x = b.x; x < b.x + b.w; x++) {
            if (!in_round(i->window, i->r, x, y) || in_round(i->badge, i->badge_r, x, y))
                continue;
            int c[3] = {0, 0, 0};
            const int a = sample(art, w, h, cw, ch, x - b.x + (cw - b.w) / 2, y - b.y + (ch - b.h) / 2, c);
            for (int k = 0; k < 3; k++)
                c[k] = c[k] * a / 255;
            put_pixel(t, x, y, c);
        }
}

/* splits a name at a space so that the first part is as long as fits; returns the rest */
static const char *break_line(const char *s, int size, int max_w, char *line, size_t n)
{
    size_t cut = 0;
    for (size_t i = 0;; i++) {
        if (s[i] && s[i] != ' ')
            continue;
        if (i < n) {
            memcpy(line, s, i);
            line[i] = 0;
        }
        if (cut && (i >= n || ui_text_width(size, line) > max_w))
            break;
        cut = i;
        if (!s[i] || i >= n)
            break;
    }
    cut = cut < n ? cut : n - 1;
    memcpy(line, s, cut);
    line[cut] = 0;
    s += cut;
    return *s == ' ' ? s + 1 : s;
}

/* the game's name on the banner's plate: as large as fits, in the console's own font */
static void put_name(const Tex *t, const char *name)
{
    char line[3][100];
    static const struct { int size, most, height; } k_ways[] = {
        {UI_TITLE, 2, 21}, {UI_BODY, 2, 19}, {UI_BODY, 3, 15}, {UI_SMALL, 3, 14}};
    int size = 0, lh = 0, lines = 0;
    for (unsigned i = 0; i < sizeof(k_ways) / sizeof(k_ways[0]); i++) {
        size = k_ways[i].size;
        lh = k_ways[i].height;
        const char *rest = name;
        for (lines = 0; *rest && lines < k_ways[i].most; lines++)
            rest = break_line(rest, size, k_name.w, line[lines], sizeof(line[0]));
        bool fits = !*rest;
        for (int j = 0; j < lines; j++)
            fits = fits && ui_text_width(size, line[j]) <= k_name.w;
        if (fits)
            break;
    }
    const int top = k_name.y + (k_name.h - lines * lh) / 2;
    static u8 mask[150 * 21];
    for (int i = 0; i < lines; i++) {
        if (!ui_text_mask(size, line[i], k_name.w, mask, k_name.w, lh))
            continue;
        for (int y = 0; y < lh; y++)
            for (int x = 0; x < k_name.w; x++) {
                const int v = 250 - mask[y * k_name.w + x] * 210 / 255;
                put_pixel(t, k_name.x + x, top + i * lh + y, (const int[3]){v, v, v});
            }
    }
}

/* the name, in every language of the SMDH */
static void set_name(u8 *smdh, const char *title)
{
    u16 name[128] = {0};
    const ssize_t n = utf8_to_utf16(name, (const u8 *)title, 127);
    name[n < 0 ? 0 : n > 127 ? 127 : n] = 0;
    for (int l = 0; l < 16; l++) {
        u8 *t = smdh + 8 + l * 0x200;
        memset(t, 0, 0x180);
        memcpy(t, name, 63 * 2);
        memcpy(t + 0x80, name, 127 * 2);
    }
}

/* ---- the CIA ------------------------------------------------------------------------------ */

static u32 rd32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static void sha(const u8 *p, size_t n, u8 *out) { mbedtls_sha256_ret(p, n, out, 0); }

static void put_id(u8 *p, u32 n, u64 id, bool big_endian)
{
    u8 from[8], to[8];
    for (int i = 0; i < 8; i++) {
        const int s = big_endian ? 56 - i * 8 : i * 8;
        from[i] = (u8)(TEMPLATE_ID >> s);
        to[i] = (u8)(id >> s);
    }
    for (u32 i = 0; i + 8 <= n; i += 4)
        if (!memcmp(p + i, from, 8))
            memcpy(p + i, to, 8);
}

static bool finish_cia(u8 *cia, u32 size, u64 id, u16 version)
{
#define UP64(n) (((n) + 63u) & ~63u)
    const u32 tik = UP64(UP64(rd32(cia)) + rd32(cia + 8)), tmd = UP64(tik + rd32(cia + 12));
    const u32 ncch = UP64(tmd + rd32(cia + 16));
    if (ncch + 0xA00 > size || memcmp(cia + ncch + 0x100, "NCCH", 4))
        return false;
    put_id(cia + tik, rd32(cia + 12), id, true);
    put_id(cia + tmd, rd32(cia + 16), id, true);
    cia[tik + 0x1E6] = cia[tmd + 0x1DC] = (u8)(version >> 8);
    cia[tik + 0x1E7] = cia[tmd + 0x1DD] = (u8)version;
    put_id(cia + ncch, 0xA00, id, false); /* the header, the extended header and its access copy */

    u8 *n = cia + ncch;
    sha(n + 0x200, 0x400, n + 0x160);
    const u32 exefs = rd32(n + 0x1A0) * 0x200, hashed = rd32(n + 0x1A8) * 0x200;
    if (ncch + exefs + hashed > size)
        return false;
    u8 *x = n + exefs;
    for (int i = 0; i < 8; i++) {
        const u32 off = rd32(x + i * 16 + 8), len = rd32(x + i * 16 + 12);
        if (len && ncch + exefs + 0x200 + off + len <= size)
            sha(x + 0x200 + off, len, x + 0x1E0 - i * 0x20);
    }
    sha(x, hashed, n + 0x1C0);

    /* TMD: the content's hash, its chunk record's, the info records' */
    u8 *t = cia + tmd + 0x140, *info = t + 0xC4, *chunk = info + 64 * 0x24;
    const u64 clen = (u64)rd32(cia + 24) | (u64)rd32(cia + 28) << 32;
    if (ncch + clen > size)
        return false;
    sha(n, (size_t)clen, chunk + 16);
    sha(chunk, 0x30, info + 4);
    sha(info, 64 * 0x24, t + 0xA4);
    return true;
}

static u8 *make_cia(const char *rom, const char *title, const u16 *art, int w, int h, u64 id, u32 *size)
{
    const u32 *T = home_icon_template;
    if (T[T_MAGIC] != 0x47343643 || strlen(rom) >= PATH_ROOM)
        return NULL;
    u8 *cia = malloc(T[T_SIZE]);
    uLongf n = T[T_SIZE];
    if (!cia || uncompress(cia, &n, (const Bytef *)(T + T_WORDS), T[T_PACKED]) != Z_OK || n != T[T_SIZE]) {
        free(cia);
        return NULL;
    }
    *size = T[T_SIZE];
    memset(cia + T[T_PATH], 0, PATH_ROOM);
    strcpy((char *)cia + T[T_PATH], rom);
    u8 *smdh = cia + T[T_ICON];
    set_name(smdh, title);
    if (art) {
        const Tex icon24 = {smdh + 0x2040, 24, 0, false}, icon48 = {smdh + 0x24C0, 48, 0, false};
        const Tex scene = {cia + T[T_LZ], 256, T[T_TEX], true};
        put_icon(&icon24, &k_icon24, art, w, h);
        put_icon(&icon48, &k_icon48, art, w, h);
        put_art(&scene, k_screen, art, w, h);
        put_art(&scene, k_label, art, w, h);
    }
    const Tex plate = {cia + T[T_LZ], 256, T[T_TEX2], true};
    put_name(&plate, title);
    memcpy(cia + T[T_ICON2], smdh, 0x36C0);
    if (!finish_cia(cia, *size, id, next_version(id))) {
        free(cia);
        return NULL;
    }
    return cia;
}

/* the bar: the title is made (to 10), written (to 90), then checked and filed by the system */
static Result install(const u8 *cia, u32 size, void (*progress)(int))
{
    Handle h = 0;
    Result r = AM_StartCiaInstall(MEDIATYPE_SD, &h);
    if (R_FAILED(r))
        return r;
    for (u32 off = 0; off < size && R_SUCCEEDED(r);) {
        const u32 k = size - off > 0x8000 ? 0x8000 : size - off;
        u32 written = 0;
        r = FSFILE_Write(h, &written, off, cia + off, k, 0);
        off += k;
        if (progress)
            progress(10 + 80 * off / size);
    }
    if (R_FAILED(r)) {
        AM_CancelCIAInstall(h);
        return r;
    }
    return AM_FinishCiaInstall(h);
}

bool home_icon_install(const char *rom, const char *title, const u16 *art, int w, int h, void (*progress)(int),
                       char *err, size_t errsz)
{
    Result r = amInit();
    if (R_FAILED(r)) {
        snprintf(err, errsz, "The title manager did not answer (%08lX).", r);
        return false;
    }
    bool ok = false;
    u64 id = title_for(rom);
    const bool fresh = !id || !title_exists(id);
    if (fresh)
        id = new_title(rom);
    u32 size = 0;
    u8 *cia = id ? make_cia(rom, title, art, w, h, id, &size) : NULL;
    if (!cia) {
        snprintf(err, errsz, strlen(rom) >= PATH_ROOM ? "The game's file name is too long." : "Not enough memory.");
    } else if (!note_title(rom, id)) { /* first: an icon ctr64 does not know could not be removed here */
        snprintf(err, errsz, "The SD card cannot be written.");
    } else {
        if (progress)
            progress(10);
        r = install(cia, size, progress);
        ok = R_SUCCEEDED(r);
        if (ok && progress)
            progress(100);
        if (!ok) {
            snprintf(err, errsz, "It could not be installed (%08lX).", r);
            if (fresh)
                note_title(rom, 0);
        }
    }
    free(cia);
    amExit();
    return ok;
}

bool home_icon_remove(const char *rom, char *err, size_t errsz)
{
    const u64 id = title_for(rom);
    /* only a title in this file's own range, whatever the list says */
    if (!id || id != TITLE_OF((u32)(id >> 8) - 0xA0000u)) {
        snprintf(err, errsz, "No icon is noted for this game.");
        return false;
    }
    Result r = amInit();
    if (R_SUCCEEDED(r)) {
        r = title_exists(id) ? AM_DeleteAppTitle(MEDIATYPE_SD, id) : 0;
        amExit();
    }
    if (R_FAILED(r)) {
        snprintf(err, errsz, "It could not be removed (%08lX).", r);
        return false;
    }
    note_title(rom, 0);
    return true;
}
