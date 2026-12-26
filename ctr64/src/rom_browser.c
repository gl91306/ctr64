#define _GNU_SOURCE /* strcasestr */
#include "rom_browser.h"

#include <3ds.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <string.h>
#include <strings.h>

#include "boxart.h"
#include "core_host.h"
#include "dd_disk.h"
#include "home_icon.h"
#include "menu.h"
#include "netplay.h"
#include "remote.h"
#include "rom_title.h"
#include "settings.h"
#include "ui/icons_img.h"
#include "ui/ui.h"

void ctr64_time_mark(const char *what); /* main.c: timing.log */
void ctr64_time_flush(void);

#define MAX_ROMS 1000 /* the list is allocated while it is open (about 250 KB for 1000) */
#define ROW_H 34  /* row pitch: a 30-pixel card and a 4-pixel gap */
#define CARD_H 30
#define LIST_Y (UI_HEADER_H + 6)
#define OPEN_H 28 /* the selected game's card is this much taller: its buttons */
#define LIST_H (UI_H - UI_FOOTER_H - 4 - LIST_Y)

typedef struct {
    char file[128];
    char title[80];
    char tags[32];
    char id[5]; /* cartridge ID (box art) */
    unsigned long long size; /* file size, ~0 = unknown (not cached) */
} Rom;
static Rom *g_roms;
static int g_count;

/* The game list cache: <data dir>/cache/gamelist.txt holds each ROM's title, tags and cartridge ID by
 * file name and size. Opening a ROM to read its 64-byte header took ~62 ms on the SD card (the file
 * system looks the name up through the folder's entries), 19 s for a 312-game folder at every start
 * (HW 2026-12-07). The folder is listed in one pass with the sizes (FSDIR_Read) and only a new or
 * changed ROM is opened. The first line holds the version: a new version reads every header again
 * (its game catalog may name them differently). */
#define LIST_CACHE_HEAD "ctr64 game list 4 " CTR64_VERSION
static Rom *g_cache;
static int g_cache_n;

static void cache_path(const char *dir, char *out, size_t n, bool make_dir)
{
    /* <dir>/../cache/gamelist.txt (dir = <data dir>/roms) */
    snprintf(out, n, "%s", dir);
    char *slash = strrchr(out, '/');
    if (slash)
        *slash = 0;
    const size_t l = strlen(out);
    snprintf(out + l, n - l, "/cache");
    if (make_dir)
        mkdir(out, 0777);
    snprintf(out + l, n - l, "/cache/gamelist.txt");
}

static int cmp_file(const void *a, const void *b)
{
    return strcmp(((const Rom *)a)->file, ((const Rom *)b)->file);
}

/* splits off one tab-separated field (in place); NULL when the line has no more */
static char *field(char **p)
{
    if (!*p)
        return NULL;
    char *s = *p, *t = strchr(s, '\t');
    if (t) {
        *t = 0;
        *p = t + 1;
    } else {
        *p = NULL;
    }
    return s;
}

static void cache_load(const char *dir)
{
    g_cache_n = 0;
    g_cache = (Rom *)malloc(MAX_ROMS * sizeof(Rom));
    char path[300], line[400];
    cache_path(dir, path, sizeof(path), false);
    FILE *f = g_cache ? fopen(path, "r") : NULL;
    if (!f)
        return;
    if (fgets(line, sizeof(line), f) && !strncmp(line, LIST_CACHE_HEAD "\n", sizeof(LIST_CACHE_HEAD))) {
        while (g_cache_n < MAX_ROMS && fgets(line, sizeof(line), f)) {
            line[strcspn(line, "\r\n")] = 0;
            char *p = line;
            char *size = field(&p), *id = field(&p), *file = field(&p), *title = field(&p), *tags = field(&p);
            if (!tags)
                continue; /* a cut-off line */
            Rom *c = &g_cache[g_cache_n++];
            c->size = strtoull(size, NULL, 10);
            snprintf(c->id, sizeof(c->id), "%s", id);
            snprintf(c->file, sizeof(c->file), "%s", file);
            snprintf(c->title, sizeof(c->title), "%s", title);
            snprintf(c->tags, sizeof(c->tags), "%s", tags);
        }
        qsort(g_cache, (size_t)g_cache_n, sizeof(Rom), cmp_file);
    }
    fclose(f);
}

static void cache_save(const char *dir)
{
    char path[300];
    cache_path(dir, path, sizeof(path), true);
    FILE *f = fopen(path, "w");
    if (!f)
        return;
    fprintf(f, "%s\n", LIST_CACHE_HEAD);
    for (int i = 0; i < g_count; i++)
        if (g_roms[i].size != ~0ULL)
            fprintf(f, "%llu\t%s\t%s\t%s\t%s\n", g_roms[i].size, g_roms[i].id, g_roms[i].file,
                    g_roms[i].title, g_roms[i].tags);
    fclose(f);
}

static bool is_rom(const char *name);

static void add_rom(const char *name, unsigned long long size)
{
    Rom *r = &g_roms[g_count++];
    memset(r, 0, sizeof(*r));
    snprintf(r->file, sizeof(r->file), "%.127s", name);
    r->size = size;
}

/* the folder's ROMs and sizes in one pass; false if the 3DS file system could not list it */
static bool list_fs(const char *dir)
{
    const char *p = !strncmp(dir, "sdmc:", 5) ? dir + 5 : dir;
    FS_Archive arch;
    Handle h;
    if (R_FAILED(FSUSER_OpenArchive(&arch, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""))))
        return false;
    if (R_FAILED(FSUSER_OpenDirectory(&h, arch, fsMakePath(PATH_ASCII, p)))) {
        FSUSER_CloseArchive(arch);
        return false;
    }
    static FS_DirectoryEntry ents[16];
    u32 n = 0;
    while (g_count < MAX_ROMS && R_SUCCEEDED(FSDIR_Read(h, &n, 16, ents)) && n) {
        for (u32 i = 0; i < n && g_count < MAX_ROMS; i++) {
            if (ents[i].attributes & FS_ATTRIBUTE_DIRECTORY)
                continue;
            char name[0x106 * 3 + 1];
            const ssize_t l = utf16_to_utf8((uint8_t *)name, ents[i].name, sizeof(name) - 1);
            if (l <= 0)
                continue;
            name[l] = 0;
            if (is_rom(name))
                add_rom(name, ents[i].fileSize);
        }
    }
    FSDIR_Close(h);
    FSUSER_CloseArchive(arch);
    return true;
}
static char g_loaded_title[80];

static bool is_rom(const char *name)
{
    /* hidden files: macOS puts a 4 KB "._<name>" next to every file it copies to a FAT card, with
     * the same ending; listed, each showed as a second, unplayable copy of the game */
    if (name[0] == '.')
        return false;
    const char *dot = strrchr(name, '.');
    if (dd_is_disk_name(name))
        return true;
    if (strcasestr(name, "64DD") && strcasestr(name, "IPL"))
        return false; /* the 64DD's startup ROM is no game */
    return dot && (!strcasecmp(dot, ".z64") || !strcasecmp(dot, ".n64") || !strcasecmp(dot, ".v64"));
}

static int cmp_roms(const void *a, const void *b)
{
    const Rom *x = (const Rom *)a, *y = (const Rom *)b;
    const int c = strcasecmp(x->title, y->title);
    return c ? c : strcasecmp(x->file, y->file);
}

/* the letter a game is filed under in the list: A-Z, anything else '#' */
static char rom_letter(int i)
{
    const char c = g_roms[i].title[0];
    if (c >= 'a' && c <= 'z')
        return (char)(c - 'a' + 'A');
    return c >= 'A' && c <= 'Z' ? c : '#';
}

/* left / right on the game list: the first game of the previous / next letter (wrapping) */
static int letter_jump(int sel, int dir)
{
    if (g_count <= 1)
        return sel;
    if (dir > 0) {
        int i = sel;
        while (i + 1 < g_count && rom_letter(i + 1) == rom_letter(sel))
            i++;
        return (i + 1) % g_count;
    }
    int i = sel;
    while (i > 0 && rom_letter(i - 1) == rom_letter(sel))
        i--; /* the start of this letter */
    i = (i + g_count - 1) % g_count; /* the last game of the previous letter */
    while (i > 0 && rom_letter(i - 1) == rom_letter(i))
        i--;
    return i;
}

static void draw_cart_icon(int x, int y, bool sel)
{
    ui_rrect(x, y, 24, 24, 7, sel ? UI_RGB(0x46, 0xC8, 0xF6) : UI_TILE_GREY,
             sel ? UI_RGB(0x14, 0x9C, 0xDC) : UI_TILE_GREY_BOT);
    ui_mask(&k_icon_cart, x + 2, y + 2, UI_WHITE);
}

static void draw_title(int i, int x, int y, int w)
{
    const char *tags = g_roms[i].tags;
    const int cy = y + CARD_H / 2;
    int tw = 0;
    if (tags[0])
        tw = ui_text_fit(x + w - 10, ui_text_y(UI_SMALL, cy), UI_SMALL, UI_TEXT_DIM, UI_RIGHT, 90, tags) + 8;
    ui_text_fit(x + 38, ui_text_y(UI_BODY, cy), UI_BODY, UI_TEXT, UI_LEFT, w - 48 - tw, g_roms[i].title);
}

static void draw_row(int i, int y)
{
    const int x = 8, w = UI_W - 8 - 14;
    ui_rrect(x, y + 1, w, CARD_H, 7, UI_SHADOW, UI_SHADOW);
    ui_rrect(x, y, w, CARD_H, 7, UI_CARD, UI_CARD_BOT);
    draw_cart_icon(x + 6, y + (CARD_H - 24) / 2, false);
    draw_title(i, x, y, w);
}

/* the buttons on the screen's frame, for touch: a tap does what the key does */
static struct { s16 x, y, w, h; u32 key; } g_btn[8];
static int g_nbtn;
static int g_btn_fixed; /* those of the bar; the selected game's come after them, with every draw of the list */

static u32 btn_at(int x, int y)
{
    for (int i = 0; i < g_nbtn; i++)
        if (ui_hit(x, y, g_btn[i].x, g_btn[i].y, g_btn[i].w, g_btn[i].h))
            return g_btn[i].key;
    return 0;
}

static void btn_add(int x, int y, int w, int h, u32 key)
{
    if (g_nbtn < 8) {
        g_btn[g_nbtn].x = x, g_btn[g_nbtn].y = y, g_btn[g_nbtn].w = w, g_btn[g_nbtn].h = h;
        g_btn[g_nbtn++].key = key;
    }
}

/* SELECT / START as a small key; the width */
static int keycap(int x, int cy, const char *name, UiCol c)
{
    const int w = ui_text_width(UI_SMALL, name) + 10;
    ui_rrect_line(x, cy - 7, w, 14, 7, 1.3f, c, 26);
    ui_text(x + 5, ui_text_y(UI_SMALL, cy), UI_SMALL, c, UI_LEFT, name);
    return w;
}

static int key_width(const char *glyph, const char *cap)
{
    return glyph ? ui_text_width(UI_BODY, glyph) : ui_text_width(UI_SMALL, cap) + 10;
}

/* key and label in one line, centre cy */
static void item(int x, int cy, const char *glyph, const char *cap, const char *label, UiCol c)
{
    if (glyph)
        x += ui_text(x, ui_text_y(UI_BODY, cy), UI_BODY, c, UI_LEFT, glyph);
    else
        x += keycap(x, cy, cap, c);
    ui_text(x + 4, ui_text_y(UI_SMALL, cy), UI_SMALL, c, UI_LEFT, label);
}

static int item_width(const char *glyph, const char *cap, const char *label)
{
    return key_width(glyph, cap) + 4 + ui_text_width(UI_SMALL, label);
}

typedef struct { const char *glyph, *cap, *label; u32 key; } Item;

/* the selected game with its own actions under the title */
static void draw_open_row(int i, int y)
{
    const int x = 8, w = UI_W - 8 - 14, h = CARD_H + OPEN_H;
    ui_rrect(x, y, w, h, 7, UI_SEL_FILL, UI_SEL_FILL_BOT);
    ui_rrect_line(x - 1, y - 1, w + 2, h + 2, 8, 2.5f, UI_SEL, 32);
    draw_cart_icon(x + 6, y + 3, true);
    draw_title(i, x, y, w);
    const Item a[] = {{UI_GLYPH_A, NULL, "Start", KEY_A}, {UI_GLYPH_R, NULL, "Play together", KEY_R}, {NULL, "SELECT", "Add icon", KEY_SELECT}};
    const int by = y + CARD_H + 1, bh = OPEN_H - 6;
    int sum = 0;
    for (int k = 0; k < 3; k++)
        sum += item_width(a[k].glyph, a[k].cap, a[k].label);
    const int pad = (w - 12 - 2 * 5 - sum) / 6;
    for (int k = 0, bx = x + 6; k < 3; k++) {
        const int iw = item_width(a[k].glyph, a[k].cap, a[k].label), bw = iw + 2 * pad;
        const bool main = k == 0;
        const UiCol quiet = ui_is_dark() ? UI_RGB(0x30, 0x68, 0x86) : UI_CARD;
        ui_rrect(bx, by, bw, bh, bh / 2, main ? UI_RGB(0x46, 0xC8, 0xF6) : quiet, main ? UI_RGB(0x14, 0x9C, 0xDC) : quiet);
        item(bx + pad, by + bh / 2, a[k].glyph, a[k].cap, a[k].label, main ? UI_WHITE : UI_TEXT);
        const int y0 = by - 2 < LIST_Y ? LIST_Y : by - 2, y1 = by + bh + 2 > LIST_Y + LIST_H ? LIST_Y + LIST_H : by + bh + 2;
        if (y1 > y0) /* the part in view */
            btn_add(bx - 2, y0, bw + 5, y1 - y0, a[k].key);
        bx += bw + 5;
    }
}

static void draw_list(int sel, int scroll)
{
    ui_clip(0, LIST_Y - 4, UI_W, LIST_H + 8);
    ui_background(LIST_Y - 4, LIST_H + 8);
    if (!g_count) {
        ui_noclip();
        ui_rrect(20, 70, UI_W - 40, 80, 10, UI_CARD, UI_CARD_BOT);
        ui_text(UI_W / 2, 86, UI_BODY, UI_TEXT, UI_CENTER, "No games found.");
        ui_text(UI_W / 2, 108, UI_SMALL, UI_TEXT_DIM, UI_CENTER, "Copy .z64 / .n64 / .v64 / .ndd files to");
        ui_text(UI_W / 2, 124, UI_SMALL, UI_TEXT_DIM, UI_CENTER, "sdmc:/3ds/ctr64/roms");
        return;
    }
    ui_clip(0, LIST_Y - 3, UI_W, LIST_H + 6);
    g_nbtn = g_btn_fixed;
    const int first = scroll > OPEN_H ? (scroll - OPEN_H) / ROW_H : 0;
    for (int i = first; i < g_count; i++) {
        const int y = LIST_Y + i * ROW_H + (i > sel ? OPEN_H : 0) - scroll;
        if (y > LIST_Y + LIST_H)
            break;
        if (i == sel)
            draw_open_row(i, y);
        else
            draw_row(i, y);
    }
    ui_noclip();
    /* scroll bar */
    const int content = g_count * ROW_H + OPEN_H;
    if (content > LIST_H) {
        const int bx = UI_W - 9, bh = LIST_H * LIST_H / content;
        const int by = LIST_Y + (LIST_H - bh) * scroll / (content - LIST_H);
        ui_rrect(bx, LIST_Y, 4, LIST_H, 2, UI_TRACK, UI_TRACK);
        ui_rrect(bx, by, 4, bh, 2, UI_THUMB, UI_THUMB);
    }
}

/* the bar holds what concerns the list and ctr64; what concerns the selected game is on its card */
static void draw_frame(void)
{
    const Item a[] = {{UI_GLYPH_X, NULL, "Settings", KEY_X}, {UI_GLYPH_Y, NULL, ui_is_dark() ? "Light" : "Dark", KEY_Y},
                      {UI_GLYPH_L, NULL, "Random", KEY_L}, {NULL, "START", "Quit", KEY_START}};
    const int n = 4, top = UI_H - UI_FOOTER_H;
    char right[32];
    snprintf(right, sizeof(right), g_count == 1 ? "1 game" : "%d games", g_count);
    ui_header("ctr64 " CTR64_VERSION, right);
    ui_footer_begin();
    int w[4], room = UI_W - 20;
    for (int i = 0; i < n; i++)
        room -= w[i] = item_width(a[i].glyph, a[i].cap, a[i].label);
    g_nbtn = 0;
    for (int i = 0, x = 10; i < n; i++) {
        item(x, UI_H - UI_FOOTER_H / 2, a[i].glyph, a[i].cap, a[i].label, UI_WHITE);
        btn_add(x - 8, top, w[i] + 16, UI_FOOTER_H, a[i].key);
        x += w[i] + room / (n - 1);
    }
    g_btn_fixed = g_nbtn;
}

static RomBrowserResult pick(const char *dir, char *out, size_t outsz);

RomBrowserResult rom_browser_pick(const char *dir, char *out, size_t outsz)
{
    /* a missing roms folder (a CIA installed without the release zip's 3ds folder): it and the
     * folders above it are made, for the "No games found" card */
    {
        char path[256];
        snprintf(path, sizeof(path), "%s", dir);
        for (char *q = strchr(path, '/'); q; q = strchr(q + 1, '/')) {
            if (q > path && q[-1] == ':')
                continue; /* "sdmc:/" */
            *q = 0;
            mkdir(path, 0777);
            *q = '/';
        }
        mkdir(path, 0777);
    }
    g_roms = (Rom *)malloc(MAX_ROMS * sizeof(Rom));
    if (!g_roms)
        return ROM_BROWSER_QUIT;
    const RomBrowserResult r = pick(dir, out, outsz);
    free(g_roms);
    g_roms = NULL;
    return r;
}

/* ---- the selected game on the HOME Menu (SELECT) -------------------------------------------- */

static struct {
    int n, x[3], y, w, h;     /* buttons */
    u32 key[3];
    int cx, cy, cw, ch;       /* the card */
    UiTouch touch;
} g_card;

void rom_browser_card(const char *title, const char *line1, const char *line2, const char *a, const char *y, const char *b)
{
    const int x = 22, w = UI_W - 44, h = 124, top = (UI_H - h) / 2 - 4;
    ui_rrect(x, top + 2, w, h, 12, UI_RGB(0, 0, 0), UI_RGB(0, 0, 0));
    ui_rrect(x, top, w, h, 12, UI_CARD, UI_CARD_BOT);
    ui_text_fit(UI_W / 2, ui_text_y(UI_TITLE, top + 22), UI_TITLE, UI_TEXT, UI_CENTER, w - 24, title);
    if (line1)
        ui_text_fit(UI_W / 2, ui_text_y(UI_SMALL, top + 48), UI_SMALL, UI_TEXT_DIM, UI_CENTER, w - 20, line1);
    if (line2)
        ui_text_fit(UI_W / 2, ui_text_y(UI_SMALL, top + 64), UI_SMALL, UI_TEXT_DIM, UI_CENTER, w - 20, line2);
    const struct { const char *glyph, *label; u32 key; } bt[3] = {
        {UI_GLYPH_B, b, KEY_B}, {UI_GLYPH_Y, y, KEY_Y}, {UI_GLYPH_A, a, KEY_A}};
    int n = 0, *bx = g_card.x;
    for (int i = 0; i < 3; i++)
        n += bt[i].label != NULL;
    const int bh = 28, by = top + h - bh - 12, bw = n ? (w - 32 - (n - 1) * 8) / n : 0;
    n = 0;
    for (int i = 0; i < 3; i++) {
        if (!bt[i].label)
            continue;
        bx[n] = x + 16 + n * (bw + 8);
        g_card.key[n] = bt[i].key;
        const bool main = bt[i].key == KEY_A;
        ui_rrect(bx[n], by + 1, bw, bh, 14, main ? UI_RGB(0x14, 0x9C, 0xDC) : UI_SHADOW, main ? UI_RGB(0x14, 0x9C, 0xDC) : UI_SHADOW);
        ui_rrect(bx[n], by, bw, bh, 14, main ? UI_RGB(0x46, 0xC8, 0xF6) : UI_BG_TOP, main ? UI_RGB(0x1E, 0xA6, 0xE4) : UI_BG_BOT);
        ui_textf(bx[n] + bw / 2, ui_text_y(UI_BODY, by + bh / 2), UI_BODY, main ? UI_WHITE : UI_TEXT, UI_CENTER, "%s %s",
                 bt[i].glyph, bt[i].label);
        n++;
    }
    ui_present();
    g_card.n = n;
    g_card.y = by - 4;
    g_card.w = bw;
    g_card.h = bh + 8;
    g_card.cx = x, g_card.cy = top, g_card.cw = w, g_card.ch = h;
    g_card.touch = (UiTouch){0};
}

unsigned long rom_browser_card_key(bool outside_b)
{
    UiTouch *t = &g_card.touch;
    u32 down, held, up;
    ui_scan(&down, &held, &up);
    ui_touch_update(t, down, held, up);
    for (int i = 0; i < g_card.n; i++)
        if ((down & g_card.key[i]) || (t->tap && ui_hit(t->x, t->y, g_card.x[i], g_card.y, g_card.w, g_card.h)))
            return g_card.key[i];
    if (outside_b && ((down & (KEY_B | KEY_SELECT)) || (t->tap && !ui_hit(t->x, t->y, g_card.cx, g_card.cy, g_card.cw, g_card.ch))))
        return KEY_B;
    return 0;
}

void rom_browser_check_saves(void)
{
    extern volatile u32 ctr64_heartbeat; /* main.c watchdog */
    while (!core_host_write_saves() && !remote_active() && aptMainLoop()) {
        menu_screen_suspend(true); /* the backlight may be off */
        ui_background(0, UI_H);
        ui_header(rom_browser_title() ? rom_browser_title() : "ctr64", NULL);
        rom_browser_card("Your save could not be written", "Is the SD card full? The progress since the", "last save is lost if you leave now.",
                         "Try again", NULL, "Leave");
        u32 k = 0;
        while (!k && aptMainLoop()) {
            ctr64_heartbeat++;
            gspWaitForVBlank();
            k = rom_browser_card_key(false);
        }
        if (k != KEY_A)
            break;
    }
}

/* the card over the game list; the key of the button chosen (KEY_B: also a tap outside) */
static u32 icon_card(const char *title, const char *line1, const char *line2, const char *a, const char *y, const char *b)
{
    rom_browser_card(title, line1, line2, a, y, b);
    while (g_card.n && aptMainLoop()) {
        gspWaitForVBlank();
        boxart_frame();
        const u32 k = rom_browser_card_key(true);
        if (k)
            return k;
    }
    return KEY_B;
}

/* the selected game with other consoles: 1 host, 2 join, 0 not (netplay_choose) */
static int together_dialog(int sel)
{
    const char *title = g_roms[sel].title;
    ui_blend_fill(0, 0, UI_W, UI_H, UI_RGB(0, 0, 0), ui_is_dark() ? 16 : 12);
    if (dd_is_disk_name(g_roms[sel].file)) {
        icon_card(title, "64DD games cannot be played together yet.", NULL, "OK", NULL, NULL);
        return 0;
    }
    const u32 k = icon_card(title, "Play together: 2 to 4 consoles on one Wi-Fi,", "each with this game. One hosts, the others join.",
                            "Host", "Join", "Cancel");
    return k == KEY_A ? 1 : k == KEY_Y ? 2 : 0;
}

/* a bar on the "Installing..." card, where the buttons are otherwise */
static void icon_progress(int pct)
{
    const int x = 44, y = UI_H / 2 + 26, w = UI_W - 88, h = 8, k = w * (pct > 100 ? 100 : pct) / 100;
    ui_rrect(x, y, w, h, 4, UI_TRACK, UI_TRACK);
    if (k > 0)
        ui_rrect(x, y, k < h ? h : k, h, 4, UI_SEL, UI_SEL);
    ui_present();
    static bool dumped; /* UI tests, as in rom_browser_loading_progress */
    if (!dumped && pct >= 50) {
        dumped = true;
        FILE *t = fopen("sdmc:/3ds/ctr64/uiscript.txt", "r");
        if (t) {
            fclose(t);
            ui_dump("sdmc:/3ds/ctr64/ui_install.tga");
        }
    }
}

static void home_icon_dialog(const char *dir, int sel)
{
    const char *title = g_roms[sel].title;
    char rom[400], err[96] = "";
    snprintf(rom, sizeof(rom), "%s/%s", dir, g_roms[sel].file);
    ui_blend_fill(0, 0, UI_W, UI_H, UI_RGB(0, 0, 0), ui_is_dark() ? 16 : 12);
    if (!home_icon_supported()) {
        icon_card(title, "Games can be put on the HOME Menu only", "with ctr64 installed as a CIA.", "OK", NULL, NULL);
        return;
    }
    const bool there = home_icon_installed(rom);
    const u32 k = there ? icon_card(title, "This game is on the HOME Menu.", "Update: its name and box art again.", "Update",
                                    "Remove", "Cancel")
                        : icon_card(title, "Put this game on the HOME Menu?", "Its icon starts the game directly.", "Add",
                                    NULL, "Cancel");
    if (k == KEY_B)
        return;
    if (k == KEY_Y) {
        icon_card(title, "Removing...", NULL, NULL, NULL, NULL);
        if (home_icon_remove(rom, err, sizeof(err)))
            icon_card(title, "Removed from the HOME Menu.", NULL, "OK", NULL, NULL);
        else
            icon_card(title, err, NULL, "OK", NULL, NULL);
        return;
    }
    icon_card(title, "Installing...", NULL, NULL, NULL, NULL);
    icon_progress(0);
    u16 *tex = malloc(256 * 256 * 2);
    int w = 0, h = 0;
    const bool art = tex && boxart_picture(sel, tex, &w, &h);
    if (home_icon_install(rom, title, art ? tex : NULL, w, h, icon_progress, err, sizeof(err)))
        icon_card(title, "It is on the HOME Menu now.", "Keep the game's file where it is.", "OK", NULL, NULL);
    else
        icon_card(title, err, NULL, "OK", NULL, NULL);
    free(tex);
}

static RomBrowserResult pick(const char *dir, char *out, size_t outsz)
{
    int sel = 0, scroll = 0;
    g_count = 0;
    if (!list_fs(dir)) {
        DIR *d = opendir(dir);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d)) && g_count < MAX_ROMS)
                if (is_rom(e->d_name))
                    add_rom(e->d_name, ~0ULL);
            closedir(d);
        }
    }
    ctr64_time_mark("game list: folder read");
    cache_load(dir);
    int opened = 0;
    for (int i = 0; i < g_count; i++) {
        Rom *r = &g_roms[i];
        const Rom *c = g_cache_n && r->size != ~0ULL ?
            (const Rom *)bsearch(r, g_cache, (size_t)g_cache_n, sizeof(Rom), cmp_file) : NULL;
        if (c && c->size == r->size) {
            memcpy(r->title, c->title, sizeof(r->title));
            memcpy(r->tags, c->tags, sizeof(r->tags));
            memcpy(r->id, c->id, sizeof(r->id));
            continue;
        }
        char path[400];
        snprintf(path, sizeof(path), "%s/%s", dir, r->file);
        rom_title_read_id(path, r->title, sizeof(r->title), r->tags, sizeof(r->tags), r->id);
        opened++;
    }
    /* saved when a ROM was read, or one was removed */
    if (opened || g_cache_n != g_count)
        cache_save(dir);
    free(g_cache);
    g_cache = NULL;
    {
        char m[64];
        snprintf(m, sizeof(m), "game list: ROM headers read (%d of %d)", opened, g_count);
        ctr64_time_mark(m);
    }
    qsort(g_roms, g_count, sizeof(g_roms[0]), cmp_roms);
    /* the top screen: box art of the selected game */
    boxart_begin();
    for (int i = 0; i < g_count; i++) {
        char path[400];
        snprintf(path, sizeof(path), "%s/%s", dir, g_roms[i].file);
        boxart_add(path, g_roms[i].title, g_roms[i].id, strstr(g_roms[i].tags, "hack") != NULL);
    }
    ctr64_time_mark("game list: sorted");
    boxart_start();
    ctr64_time_mark("game list: box art ready");

    consoleClear();
    ui_init();
    ui_background(0, UI_H);
    draw_frame();
    UiTouch touch = {0};
    hidSetRepeatParameters(18, 5);
    ctr64_time_mark("game list shown");
    ctr64_time_flush();
    const int max_scroll = g_count * ROW_H + OPEN_H > LIST_H ? g_count * ROW_H + OPEN_H - LIST_H : 0;

    netplay_choose(0);
    bool r_alone = false; /* R pressed without L / SELECT (those are remote mode) */
    bool l_alone = false;
    for (bool redraw = true; aptMainLoop(); gspWaitForVBlank()) {
        u32 down, held, up;
        ui_scan(&down, &held, &up);
        const u32 rep = hidKeysDownRepeat() | (down & (KEY_DUP | KEY_DDOWN));
        ui_touch_update(&touch, down, held, up);
        boxart_frame();
        const u32 tapped = touch.tap ? btn_at(touch.x, touch.y) : 0; /* a button on the screen: as its key */
        if (tapped)
            touch.tap = false;
        down |= tapped & (KEY_A | KEY_START | KEY_X | KEY_Y | KEY_SELECT);
        if (down & KEY_START) {
            boxart_end();
            return ROM_BROWSER_QUIT;
        }
#ifdef CTR64_REMOTE
        if (remote_list_poll("sdmc:/3ds/ctr64", (down | held | up) != 0)) {
            boxart_end();
            return ROM_BROWSER_REMOTE;
        }
        if ((held & (KEY_L | KEY_R)) == (KEY_L | KEY_R) && (down & KEY_SELECT)) {
            boxart_end();
            return ROM_BROWSER_REMOTE;
        }
#endif
        if (down & KEY_X) { /* the settings, without starting a game */
            menu_settings(SETTINGS_PATH);
            ui_set_dark(g_settings.dark_mode);
            ui_background(0, UI_H);
            draw_frame();
            boxart_redraw();
            hidSetRepeatParameters(18, 5);
            touch = (UiTouch){0};
            redraw = true;
        }
        if (down & KEY_Y) { /* dark mode on / off (also in Settings: Video) */
            g_settings.dark_mode = !g_settings.dark_mode;
            ui_set_dark(g_settings.dark_mode);
            settings_save(SETTINGS_PATH);
            ui_background(0, UI_H);
            draw_frame();
            boxart_redraw();
            redraw = true;
        }
        if (g_count && (down & KEY_SELECT) && !(held & (KEY_L | KEY_R))) { /* its icon on the HOME Menu */
            home_icon_dialog(dir, sel);
            ui_background(0, UI_H);
            draw_frame();
            touch = (UiTouch){0};
            redraw = true;
            down = 0;
        }
        if (down & KEY_R)
            r_alone = true;
        if (held & (KEY_L | KEY_SELECT))
            r_alone = false;
        if (down & KEY_L)
            l_alone = true;
        if (held & (KEY_R | KEY_SELECT))
            l_alone = false;
        if (g_count > 1 && (tapped == KEY_L || ((up & KEY_L) && l_alone))) { /* a random game, never the selected one: A starts it */
            sel = (sel + 1 + (int)(svcGetSystemTick() % (u64)(g_count - 1))) % g_count;
            scroll = sel * ROW_H - (LIST_H - CARD_H - OPEN_H) / 2;
            scroll = scroll < 0 ? 0 : scroll > max_scroll ? max_scroll : scroll;
            boxart_select(sel, 0);
            redraw = true;
        }
        if (g_count && (tapped == KEY_R || ((up & KEY_R) && r_alone))) {
            const int role = together_dialog(sel);
            if (role) {
                netplay_choose(role);
                snprintf(out, outsz, "%s/%s", dir, g_roms[sel].file);
                boxart_end();
                return ROM_BROWSER_PICKED;
            }
            ui_background(0, UI_H);
            draw_frame();
            touch = (UiTouch){0};
            redraw = true;
            down = 0;
        }
        if (g_count && (down & KEY_A)) {
            snprintf(out, outsz, "%s/%s", dir, g_roms[sel].file);
            boxart_end();
            return ROM_BROWSER_PICKED;
        }
        if (g_count && (rep & (KEY_DDOWN | KEY_DUP | KEY_CPAD_DOWN | KEY_CPAD_UP | KEY_DLEFT | KEY_DRIGHT |
                               KEY_CPAD_LEFT | KEY_CPAD_RIGHT))) {
            /* D-pad left / right: by letter. The Circle Pad moves one game whichever way it is
             * pushed (right/down next, left/up previous): a letter jump from a sideways push felt
             * unexpected. */
            int direction = 0;
            if (rep & (KEY_DLEFT | KEY_DRIGHT))
                sel = letter_jump(sel, (rep & KEY_DRIGHT) ? 1 : -1);
            else {
                direction = (rep & (KEY_DDOWN | KEY_CPAD_DOWN | KEY_CPAD_RIGHT)) ? 1 : -1;
                sel = (sel + direction + g_count) % g_count;
            }
            if (sel * ROW_H < scroll)
                scroll = sel * ROW_H;
            if (sel * ROW_H + CARD_H + OPEN_H > scroll + LIST_H)
                scroll = sel * ROW_H + CARD_H + OPEN_H - LIST_H;
            boxart_select(sel, direction);
            redraw = true;
        }
        if (touch.dragging && touch.dy && max_scroll) {
            scroll -= touch.dy;
            scroll = scroll < 0 ? 0 : scroll > max_scroll ? max_scroll : scroll;
            redraw = true;
        }
        if (touch.tap && g_count) {
            if (ui_hit(touch.x, touch.y, 0, LIST_Y, UI_W, LIST_H)) {
                int at = touch.y - LIST_Y + scroll;
                if (at >= sel * ROW_H + CARD_H) /* beside the open card's buttons: nothing; below it: the games there */
                    at = at < sel * ROW_H + CARD_H + OPEN_H ? sel * ROW_H + CARD_H : at - OPEN_H;
                const int i = at / ROW_H, in_row = at % ROW_H;
                if (i < g_count && in_row < CARD_H) {
                    if (i == sel) { /* a second tap on the selected game starts it */
                        snprintf(out, outsz, "%s/%s", dir, g_roms[sel].file);
                        boxart_end();
                        return ROM_BROWSER_PICKED;
                    }
                    sel = i;
                    if (sel * ROW_H < scroll) /* the opened card in full */
                        scroll = sel * ROW_H;
                    if (sel * ROW_H + CARD_H + OPEN_H > scroll + LIST_H)
                        scroll = sel * ROW_H + CARD_H + OPEN_H - LIST_H;
                    boxart_select(sel, 0);
                    redraw = true;
                }
            }
        }
        if (!redraw)
            continue;
        redraw = false;
        draw_list(sel, scroll);
        ui_present();
    }
    boxart_end();
    return ROM_BROWSER_QUIT;
}

static void loading_card(const char *label, const char *title)
{
    ui_rrect(20, 78, UI_W - 40, 74, 10, UI_SHADOW, UI_SHADOW);
    ui_rrect(20, 77, UI_W - 40, 74, 10, UI_CARD, UI_CARD_BOT);
    ui_text(UI_W / 2, ui_text_y(UI_SMALL, 96), UI_SMALL, UI_TEXT_DIM, UI_CENTER, label);
    ui_text_fit(UI_W / 2, ui_text_y(UI_TITLE, 120), UI_TITLE, UI_TEXT, UI_CENTER, UI_W - 60, title);
}

void rom_browser_loading(const char *path)
{
    char tags[32];
    rom_title_read(path, g_loaded_title, sizeof(g_loaded_title), tags, sizeof(tags));
    const char *title = g_loaded_title;
    ui_init();
    consoleClear();
    ui_background(0, UI_H);
    ui_header("ctr64", NULL);
    loading_card("Loading", title);
    ui_present();
}

/* First start of a streamed game: the whole file is read once (its MD5); a bar on the loading card */
void rom_browser_loading_progress(int pct)
{
    const int x = 44, y = 138, w = UI_W - 88, h = 6;
    ui_background(70, 90);
    loading_card("First start: reading the game", g_loaded_title);
    ui_rrect(x, y, w, h, 3, UI_TRACK, UI_TRACK);
    if (pct > 0)
        ui_rrect(x, y, w * (pct > 100 ? 100 : pct) / 100 < h ? h : w * (pct > 100 ? 100 : pct) / 100, h, 3, UI_SEL, UI_SEL);
    ui_present();
    /* UI tests (uiscript.txt): a picture of the bar half way */
    static bool dumped;
    if (!dumped && pct >= 50) {
        dumped = true;
        FILE *t = fopen("sdmc:/3ds/ctr64/uiscript.txt", "r");
        if (t) {
            fclose(t);
            ui_dump("sdmc:/3ds/ctr64/ui_progress.tga");
        }
    }
}

/* The game could not be started (unreadable file, not an N64 ROM, or too large for the memory
 * of this console). true: back to the game list (A), false: exit (START). */
bool rom_browser_error(const char *path)
{
    if (!g_loaded_title[0]) {
        char tags[32];
        rom_title_read(path, g_loaded_title, sizeof(g_loaded_title), tags, sizeof(tags));
    }
    ui_init();
    consoleClear();
    ui_background(0, UI_H);
    ui_header("ctr64", NULL);
    ui_rrect(16, 58, UI_W - 32, 112, 10, UI_SHADOW, UI_SHADOW);
    ui_rrect(16, 57, UI_W - 32, 112, 10, UI_CARD, UI_CARD_BOT);
    ui_text(UI_W / 2, ui_text_y(UI_SMALL, 76), UI_SMALL, UI_TEXT_DIM, UI_CENTER, "Could not start");
    ui_text_fit(UI_W / 2, ui_text_y(UI_TITLE, 100), UI_TITLE, UI_TEXT, UI_CENTER, UI_W - 56, g_loaded_title);
    const char *why = core_host_load_error(); /* two lines, "|" between them */
    if (!why)
        why = "The file could not be read, is not an N64 ROM,|or does not fit in memory.";
    char line1[80];
    snprintf(line1, sizeof(line1), "%.*s", (int)strcspn(why, "|"), why);
    ui_text(UI_W / 2, ui_text_y(UI_SMALL, 128), UI_SMALL, UI_TEXT_DIM, UI_CENTER, line1);
    if (strchr(why, '|'))
        ui_text(UI_W / 2, ui_text_y(UI_SMALL, 146), UI_SMALL, UI_TEXT_DIM, UI_CENTER, strchr(why, '|') + 1);
    ui_footer_begin();
    ui_footer_button(8, UI_GLYPH_A, "Game list", false);
    ui_footer_button(UI_W - 8, NULL, "START  Quit", true);
    ui_present();
    while (aptMainLoop()) {
        u32 down, held, up;
        ui_scan(&down, &held, &up);
        if (down & KEY_A)
            return true;
        if (down & KEY_START)
            return false;
        gspWaitForVBlank();
    }
    return false;
}

const char *rom_browser_title(void)
{
    return g_loaded_title[0] ? g_loaded_title : NULL;
}
