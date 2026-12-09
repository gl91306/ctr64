#include "settings.h"
#include "core_host.h"

#include <3ds.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

Settings g_settings;

const char *const k_input_names[IN_COUNT] = {"A", "B", "Z", "L", "R", "Start", "C-Up", "C-Down", "C-Left", "C-Right"};

const uint32_t k_map_keys[] = {0,     KEY_A,  KEY_B,     KEY_X,     KEY_Y,     KEY_L,      KEY_R,
                               KEY_ZL, KEY_ZR, KEY_START, KEY_DUP, KEY_DDOWN, KEY_DLEFT, KEY_DRIGHT};
const char *const k_map_key_names[] = {"none", "A",  "B",     "X",       "Y",         "L",         "R",
                                       "ZL",   "ZR", "START", "D-Up",    "D-Down",    "D-Left",    "D-Right"};
const int k_map_key_count = sizeof(k_map_keys) / sizeof(k_map_keys[0]);

void settings_defaults(Settings *s)
{
    memset(s, 0, sizeof(*s));
    s->volume = 100;
    s->audio = true;
    s->vru_mode = VRU_AUTO;
    s->frameskip = FRAMESKIP_AUTO; /* only skips drawing while emulation is behind */
    s->speed_limit = true;
    s->threaded_video = true;
    s->threaded_audio = true; /* New 3DS only (audio_async.c) */
    s->debug_info = false;
    s->profiler = 0;
    s->remember_blocks = true;
    /* shorter stalls for ~2-7% more CPU work in gameplay (and an extra load per N64 memory access
     * in the code it makes): off since the background precompile on core 1 (2026-11-08), CPU
     * emulation being what holds most games below full speed on a New 3DS */
    s->fast_compile = false;
    s->fb_copy = FB_COPY_GAME;
    s->fb_emulation = true;
    s->anti_aliasing = false;
    s->wide_mode = true;
    s->aspect = ASPECT_43;
    s->border = BORDER_ART;
    s->stick_range = 100;
    s->swap_dpad = false;
    s->swap_cstick = false;
    s->map[IN_A] = KEY_A;
    s->map[IN_B] = KEY_B;
    s->map[IN_Z] = KEY_L;
    s->map[IN_L] = KEY_ZL;
    s->map[IN_R] = KEY_R;
    s->map[IN_START] = KEY_START;
    s->map[IN_CUP] = KEY_X;
    s->map[IN_CLEFT] = KEY_Y;
    s->map[IN_CDOWN] = 0; /* the C-stick gives all four on a New 3DS */
    s->map[IN_CRIGHT] = 0;
    bool new3ds = false;
    APT_CheckNew3DS(&new3ds);
    if (!new3ds) {
        /* no C-stick, ZL or ZR: the C buttons on the D-pad (which then is not the N64 D-pad,
         * rarely used by games), N64 L on X */
        s->map[IN_L] = KEY_X;
        s->map[IN_CUP] = KEY_DUP;
        s->map[IN_CDOWN] = KEY_DDOWN;
        s->map[IN_CLEFT] = KEY_DLEFT;
        s->map[IN_CRIGHT] = KEY_DRIGHT;
    }
}

/* read by GLideN64's Config_LoadConfig (custom/GLideN64/mupenplus/Config_mupenplus.cpp) */
int ctr64_setting_fb_copy = FB_COPY_GAME;
int ctr64_setting_fb_emulation = 1;
int ctr64_setting_aa = 0, ctr64_setting_aspect = ASPECT_43;
void ctr64_apply_fb_copy(int mode); /* GLideN64: the running game's copy mode */

bool ctr64_legacy_layout(void)
{
    return ctr64_app_mem_size() <= 64u * 1024 * 1024;
}

void settings_publish(void)
{
    const bool legacy_layout = ctr64_legacy_layout();
    ctr64_setting_fb_copy = legacy_layout ? 0 : g_settings.fb_copy;
    ctr64_setting_fb_emulation = legacy_layout ? 0 : g_settings.fb_emulation;
    ctr64_setting_aa = legacy_layout ? 0 : g_settings.anti_aliasing;
    ctr64_setting_aspect = g_settings.bottom_game ? ASPECT_43 : g_settings.aspect;
    ctr64_apply_fb_copy(ctr64_setting_fb_copy);
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* "L+ZL": the 3DS buttons of one N64 input, joined by '+' */
static uint32_t keys_by_name(const char *v)
{
    uint32_t k = 0;
    char buf[64];
    snprintf(buf, sizeof(buf), "%s", v);
    for (char *t = strtok(buf, "+"); t; t = strtok(NULL, "+"))
        for (int i = 1; i < k_map_key_count; i++)
            if (!strcmp(t, k_map_key_names[i]))
                k |= k_map_keys[i];
    return k;
}

void settings_keys_name(uint32_t k, char *out, int size)
{
    int n = 0;
    out[0] = 0;
    for (int i = 1; i < k_map_key_count && n < size; i++)
        if (k & k_map_keys[i])
            n += snprintf(out + n, size - n, "%s%s", n ? "+" : "", k_map_key_names[i]);
    if (!out[0])
        snprintf(out, size, "none");
}

/* the controls part of the settings (per-game files hold only these) */
typedef struct {
    uint32_t map[IN_COUNT];
    int stick_range;
    bool swap_dpad;
    bool swap_cstick;
} Controls;
static Controls g_shared_ctrl;    /* settings.txt's controls while a game's own are in use */
static bool g_game_ctrl;          /* the running game has its own controls file */
static char g_game_ctrl_path[96];

static void ctrl_get(Controls *c, const Settings *s)
{
    memcpy(c->map, s->map, sizeof(c->map));
    c->stick_range = s->stick_range;
    c->swap_dpad = s->swap_dpad;
    c->swap_cstick = s->swap_cstick;
}

static void ctrl_put(Settings *s, const Controls *c)
{
    memcpy(s->map, c->map, sizeof(c->map));
    s->stick_range = c->stick_range;
    s->swap_dpad = c->swap_dpad;
    s->swap_cstick = c->swap_cstick;
}

/* one key=value of the controls; false: not a controls key */
static bool ctrl_parse(Settings *s, const char *k, const char *v)
{
    if (!strcmp(k, "stick_range")) {
        s->stick_range = clampi(atoi(v), 50, 300);
        return true;
    }
    if (!strcmp(k, "swap_dpad")) {
        s->swap_dpad = atoi(v) != 0;
        if (s->swap_dpad) s->swap_cstick = false;
        return true;
    }
    if (!strcmp(k, "swap_cstick")) {
        bool n3ds = false;
        APT_CheckNew3DS(&n3ds);
        s->swap_cstick = n3ds && atoi(v) != 0;
        if (s->swap_cstick) s->swap_dpad = false;
        return true;
    }
    if (!strncmp(k, "map_", 4)) {
        for (int i = 0; i < IN_COUNT; i++)
            if (!strcmp(k + 4, k_input_names[i]))
                s->map[i] = keys_by_name(v);
        return true;
    }
    return false;
}

static void ctrl_write(FILE *f, const Controls *c)
{
    fprintf(f, "stick_range=%d\nswap_dpad=%d\nswap_cstick=%d\n",
            c->stick_range, c->swap_dpad, c->swap_cstick);
    for (int i = 0; i < IN_COUNT; i++) {
        char n[64];
        settings_keys_name(c->map[i], n, sizeof(n));
        fprintf(f, "map_%s=%s\n", k_input_names[i], n);
    }
}

static bool game_ctrl_save(void)
{
    if (!g_game_ctrl_path[0])
        return false;
    mkdir("sdmc:/3ds/ctr64/controls", 0777);
    FILE *f = fopen(g_game_ctrl_path, "w");
    if (!f)
        return false;
    Controls c;
    ctrl_get(&c, &g_settings);
    ctrl_write(f, &c);
    return fclose(f) == 0;
}

void settings_game_controls_load(const char *rom_id)
{
    g_game_ctrl = false;
    g_game_ctrl_path[0] = 0;
    if (!rom_id || !rom_id[0] || !strcmp(rom_id, "unknown"))
        return;
    snprintf(g_game_ctrl_path, sizeof(g_game_ctrl_path), "sdmc:/3ds/ctr64/controls/%s.txt", rom_id);
    FILE *f = fopen(g_game_ctrl_path, "r");
    if (!f)
        return;
    ctrl_get(&g_shared_ctrl, &g_settings);
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = 0;
        ctrl_parse(&g_settings, line, eq + 1);
    }
    fclose(f);
    g_game_ctrl = true;
}

bool settings_game_controls_active(void)
{
    return g_game_ctrl;
}

bool settings_game_controls_set(bool on)
{
    if (on == g_game_ctrl)
        return true;
    if (on) {
        if (!g_game_ctrl_path[0])
            return false;
        Controls cur;
        ctrl_get(&cur, &g_settings);
        g_shared_ctrl = cur; /* the shared controls stay as they are now */
        g_game_ctrl = true;
        if (!game_ctrl_save()) {
            g_game_ctrl = false;
            return false;
        }
        return true;
    }
    remove(g_game_ctrl_path);
    ctrl_put(&g_settings, &g_shared_ctrl);
    g_game_ctrl = false;
    return true;
}

/* Only in-game options belong to a ROM. The game-list appearance and the
 * existing shared/per-ROM controller mappings keep their own storage. */
#define GAME_FIELDS(X) \
    X(volume, volume, 0, 100) \
    X(audio, audio, 0, 1) \
    X(vru_mode, vru_mode, 0, VRU_COUNT - 1) \
    X(frameskip, frameskip, 0, FRAMESKIP_AUTO) \
    X(speed_limit, speed_limit, 0, 1) \
    X(threaded_video, threaded_video, 0, 1) \
    X(threaded_audio, threaded_audio, 0, 1) \
    X(debug_info, debug_info, 0, 1) \
    X(profiler, profiler, 0, 2) \
    X(remember_blocks, remember_blocks, 0, 1) \
    X(fast_compile, fast_compile, 0, 1) \
    X(fb_copy, fb_copy, FB_COPY_GAME, FB_COPY_ASYNC) \
    X(fb_emulation, fb_emulation, 0, 1) \
    X(anti_aliasing, anti_aliasing, 0, 1) \
    X(wide_mode, wide_mode, 0, 1) \
    X(screen_filter, screen_filter, 0, FILTER_COUNT - 1) \
    X(scanlines, scanlines, 0, SCANLINES_COUNT - 1) \
    X(scanline_dir, scanline_dir, 0, SCANDIR_COUNT - 1) \
    X(bottom_game, bottom_game, 0, 1) \
    X(aspect, aspect, 0, ASPECT_COUNT - 1) \
    X(borders, border, 0, BORDER_COUNT - 1) \
    X(bottom_screen, bottom_screen, 0, BOTTOM_COUNT - 1)

#define FIELD_INDEX(key, member, lo, hi) GAME_##key,
enum { GAME_FIELDS(FIELD_INDEX) GAME_FIELD_COUNT };
#undef FIELD_INDEX
_Static_assert(GAME_FIELD_COUNT <= 32, "game field mask overflow");
#define GAME_BIT(key) (UINT32_C(1) << GAME_##key)

static Settings g_game_shared; /* unmodified global defaults for this session */
static Settings g_game_saved;  /* effective settings at the last load/save */
static uint32_t g_game_mask;
static char g_game_dir[512];
static char g_game_path[512];
static bool g_game_session;

static void game_fields_copy(Settings *dst, const Settings *src)
{
#define COPY(key, member, lo, hi) dst->member = src->member;
    GAME_FIELDS(COPY)
#undef COPY
}

/* Strict numeric parsing prevents a damaged override from replacing a valid default. */
static uint32_t game_field_parse(Settings *s, const char *k, const char *v, bool strict)
{
    char *end;
    errno = 0;
    const long n = strtol(v, &end, 10);
#define PARSE(key, member, lo, hi) \
    if (!strcmp(k, #key)) { \
        if (strict && (end == v || *end || errno == ERANGE || n < (lo) || n > (hi))) return 0; \
        s->member = (lo) == 0 && (hi) == 1 ? n != 0 : n < (lo) ? (lo) : n > (hi) ? (hi) : n; \
        return GAME_BIT(key); \
    }
    GAME_FIELDS(PARSE)
#undef PARSE
    return 0;
}

static bool remove_if_present(const char *path)
{
    return remove(path) == 0 || errno == ENOENT;
}

/* ctrulib's FAT rename need not replace an existing name. Preserve the old
 * complete file on that path until the new one is safely installed. */
static bool profile_replace(const char *tmp, const char *path)
{
    if (rename(tmp, path) == 0)
        return true;
    char bak[sizeof(g_game_path) + 4];
    snprintf(bak, sizeof(bak), "%s.bak", path);
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || !remove_if_present(bak) || rename(path, bak) != 0)
        return false;
    if (rename(tmp, path) != 0) {
        rename(bak, path); /* the reader can recover .bak if the SD is removed here */
        return false;
    }
    remove(bak);
    return true;
}

bool settings_last_game_load(const char *path, char *rom, size_t size)
{
    if (!size)
        return false;
    rom[0] = 0;
    char bak[sizeof(g_game_path) + 4];
    FILE *f = fopen(path, "rb");
    if (!f) {
        int n = snprintf(bak, sizeof(bak), "%s.bak", path);
        if (n > 0 && (size_t)n < sizeof(bak))
            f = fopen(bak, "rb");
    }
    if (!f)
        return false;
    size_t n = fread(rom, 1, size, f);
    bool ok = n > 0 && n < size && feof(f) && !ferror(f) && !memchr(rom, 0, n);
    fclose(f);
    rom[ok ? n : 0] = 0;
    return ok;
}

bool settings_last_game_save(const char *path, const char *rom)
{
    char old[512];
    size_t len = strlen(rom);
    if (!len || len >= sizeof(old))
        return false;
    if (settings_last_game_load(path, old, sizeof(old)) && !strcmp(old, rom))
        return true; /* no SD write when restarting the same ROM */
    char tmp[sizeof(g_game_path) + 4];
    int n = snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (n <= 0 || (size_t)n >= sizeof(tmp) || strlen(path) >= sizeof(g_game_path))
        return false;
    FILE *f = fopen(tmp, "wb");
    if (!f)
        return false;
    bool ok = fwrite(rom, 1, len, f) == len;
    if (fclose(f) != 0)
        ok = false;
    if (!ok || !profile_replace(tmp, path)) {
        remove(tmp);
        return false;
    }
    return true;
}

static void game_profile_read(void)
{
    FILE *f = fopen(g_game_path, "r");
    if (!f && errno == ENOENT) {
        char bak[sizeof(g_game_path) + 4];
        snprintf(bak, sizeof(bak), "%s.bak", g_game_path);
        f = fopen(bak, "r");
    }
    if (!f)
        return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        size_t n = strcspn(line, "\r\n");
        if (!line[n] && !feof(f)) {
            int c;
            while ((c = fgetc(f)) != '\n' && c != EOF) {}
            continue;
        }
        line[n] = 0;
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = 0;
        g_game_mask |= game_field_parse(&g_settings, line, eq + 1, true);
    }
    fclose(f);
}

static bool game_profile_save(void)
{
    uint32_t mask = g_game_mask;
    bool changed = false;
#define DIFF(key, member, lo, hi) \
    if (g_settings.member != g_game_saved.member) { \
        changed = true; \
        if (g_settings.member == g_game_shared.member) mask &= ~GAME_BIT(key); \
        else mask |= GAME_BIT(key); \
    }
    GAME_FIELDS(DIFF)
#undef DIFF
    if (!changed)
        return true;
    if (!g_game_path[0] || (mkdir(g_game_dir, 0777) != 0 && errno != EEXIST))
        return false;

    /* Write an empty profile when the last override is cleared, so an old
     * recovery file can never resurrect the removed overrides. */
    char tmp[sizeof(g_game_path) + 4];
    snprintf(tmp, sizeof(tmp), "%s.tmp", g_game_path);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return false;
#define WRITE(key, member, lo, hi) \
    if (mask & GAME_BIT(key)) fprintf(f, #key "=%d\n", (int)g_settings.member);
    GAME_FIELDS(WRITE)
#undef WRITE
    bool ok = !ferror(f);
    ok = fclose(f) == 0 && ok;
    if (!ok || !profile_replace(tmp, g_game_path)) {
        remove(tmp);
        return false;
    }
    g_game_mask = mask;
    game_fields_copy(&g_game_saved, &g_settings);
    return true;
}

bool settings_game_reset(void)
{
    if (!g_game_path[0])
        return false;
    char bak[sizeof(g_game_path) + 4];
    snprintf(bak, sizeof(bak), "%s.bak", g_game_path);
    if (!remove_if_present(bak) || !remove_if_present(g_game_path))
        return false;
    g_game_mask = 0;
    game_fields_copy(&g_settings, &g_game_shared);
    game_fields_copy(&g_game_saved, &g_settings);
    return true;
}

void settings_load_game(const char *path, const char *rom_path)
{
    settings_load(path);
    g_game_session = true;
    g_game_shared = g_settings;
    /* Full ROM path is available before retro_load_game. Hash it rather than
     * trusting a title or header CRC shared by several ROM hacks/revisions. */
    uint64_t hash = UINT64_C(14695981039346656037);
    for (const unsigned char *p = (const unsigned char *)rom_path; *p; ++p)
        hash = (hash ^ *p) * UINT64_C(1099511628211);
    const char *slash = strrchr(path, '/');
    int root = slash ? (int)(slash - path) : 1;
    int n = snprintf(g_game_dir, sizeof(g_game_dir), "%.*s/game-settings", root, slash ? path : ".");
    if (n > 0 && (size_t)n < sizeof(g_game_dir)) {
        n = snprintf(g_game_path, sizeof(g_game_path), "%s/%016" PRIx64 ".txt", g_game_dir, hash);
        if (n > 0 && (size_t)n < sizeof(g_game_path))
            game_profile_read();
        else
            g_game_path[0] = 0;
    }
    g_game_saved = g_settings;
}

void settings_load(const char *path)
{
    settings_defaults(&g_settings);
    g_game_ctrl = false;
    g_game_session = false;
    g_game_mask = 0;
    g_game_path[0] = 0;
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = 0;
        const char *k = line, *v = eq + 1;
        Settings *s = &g_settings;
        if (game_field_parse(s, k, v, false)) continue;
        if (!strcmp(k, "vertical_carousel"))
            s->vertical_carousel = atoi(v) != 0;
        else if (!strcmp(k, "dark_mode"))
            s->dark_mode = atoi(v) != 0;
        else
            ctrl_parse(s, k, v);
    }
    fclose(f);
}

bool settings_save(const char *path)
{
    if (g_game_session && !game_profile_save())
        return false;
    /* Keep game options and the game's own controls out of settings.txt. */
    Settings shared = g_settings;
    if (g_game_session)
        game_fields_copy(&shared, &g_game_shared);
    if (g_game_ctrl) {
        if (!game_ctrl_save())
            return false;
        ctrl_put(&shared, &g_shared_ctrl);
    }
    if (g_game_session && !memcmp(&shared, &g_game_shared, sizeof(shared)))
        return true;
    FILE *f = fopen(path, "w");
    if (!f)
        return false;
#define WRITE(key, member, lo, hi) fprintf(f, #key "=%d\n", (int)shared.member);
    GAME_FIELDS(WRITE)
#undef WRITE
    fprintf(f, "dark_mode=%d\nvertical_carousel=%d\n", shared.dark_mode, shared.vertical_carousel);
    Controls c;
    ctrl_get(&c, &shared);
    ctrl_write(f, &c);
    bool ok = !ferror(f);
    ok = fclose(f) == 0 && ok;
    if (ok && g_game_session) g_game_shared = shared;
    return ok;
}
