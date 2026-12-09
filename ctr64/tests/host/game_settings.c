/* Run via ctr64/tests/host/test-game-settings.sh, without a 3DS SDK or ROMs. */
#include "settings.h"
#include <3ds.h>
#include <assert.h>
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static const char *const rr = "sdmc:/3ds/ctr64/roms/Ridge Racer 64.z64";
static const char *const mk = "sdmc:/3ds/ctr64/roms/Mario Kart 64.z64";
static const char *const other = "sdmc:/3ds/ctr64/roms/hacks/Mario Kart 64.z64";
static const char *const profile_dir = "sdmc:/3ds/ctr64/game-settings";
static const char *const controls = "sdmc:/3ds/ctr64/controls/ABCD.txt";
static int copy_mode, mem_mib = 80;
extern int ctr64_setting_fb_emulation, ctr64_setting_aspect;

unsigned ctr64_app_mem_size(void) { return (unsigned)mem_mib << 20; }
void ctr64_apply_fb_copy(int mode) { copy_mode = mode; }

static void put(const char *path, const char *contents)
{
    FILE *f = fopen(path, "w");
    assert(f && fputs(contents, f) >= 0 && fclose(f) == 0);
}

static void get(const char *path, char *out, size_t max)
{
    FILE *f = fopen(path, "r");
    assert(f);
    size_t n = fread(out, 1, max - 1, f);
    assert(!ferror(f) && feof(f));
    out[n] = 0;
    assert(fclose(f) == 0);
}

static void load(const char *rom, int expected_copy, bool expected_emu)
{
    settings_load_game(SETTINGS_PATH, rom);
    settings_publish();
    assert(g_settings.fb_copy == expected_copy && g_settings.fb_emulation == expected_emu);
    assert(copy_mode == expected_copy && ctr64_setting_fb_emulation == expected_emu);
}

int main(void)
{
    assert(mkdir("sdmc:", 0700) == 0);
    assert(mkdir("sdmc:/3ds", 0700) == 0);
    assert(mkdir("sdmc:/3ds/ctr64", 0700) == 0);
    assert(mkdir("sdmc:/3ds/ctr64/controls", 0700) == 0);
    put(controls, "stick_range=125\nmap_A=B\n");
    const char *const global = "fb_copy=-1\nfb_emulation=1\nvolume=80\nstick_range=140\naspect=2\n";
    char buf[1024];
    put(SETTINGS_PATH, global);

    assert(!settings_last_game_load(LAST_GAME_PATH, buf, sizeof(buf)) && !buf[0]);
    assert(settings_last_game_save(LAST_GAME_PATH, rr));
    assert(settings_last_game_load(LAST_GAME_PATH, buf, sizeof(buf)) && !strcmp(buf, rr));
    assert(settings_last_game_save(LAST_GAME_PATH, rr)); /* idempotent */
    assert(settings_last_game_save(LAST_GAME_PATH, other));
    assert(settings_last_game_load(LAST_GAME_PATH, buf, sizeof(buf)) && !strcmp(buf, other));
    assert(!settings_last_game_load(LAST_GAME_PATH, buf, 8) && !buf[0]);
    assert(rename(LAST_GAME_PATH, LAST_GAME_PATH ".bak") == 0);
    assert(settings_last_game_load(LAST_GAME_PATH, buf, sizeof(buf)) && !strcmp(buf, other));
    assert(settings_last_game_save(LAST_GAME_PATH, mk));
    assert(settings_last_game_load(LAST_GAME_PATH, buf, sizeof(buf)) && !strcmp(buf, mk));
    FILE *corrupt = fopen(LAST_GAME_PATH, "wb");
    assert(corrupt && fwrite("bad\0path", 1, 8, corrupt) == 8 && fclose(corrupt) == 0);
    assert(!settings_last_game_load(LAST_GAME_PATH, buf, sizeof(buf)) && !buf[0]);
    assert(!settings_last_game_save(LAST_GAME_PATH, ""));
    assert(settings_last_game_save(LAST_GAME_PATH, rr));
    get(SETTINGS_PATH, buf, sizeof(buf));
    assert(!strcmp(buf, global));

    load(rr, FB_COPY_GAME, true);
    /* Choosing Sync changes this game, not the default or its existing controls. */
    settings_game_controls_load("ABCD");
    assert(g_settings.map[IN_A] == KEY_B && g_settings.stick_range == 125);
    g_settings.fb_copy = 1;
    g_settings.volume = 70;
    settings_publish();
    assert(copy_mode == 1 && ctr64_setting_fb_emulation == 1);
    assert(settings_save(SETTINGS_PATH));
    get(SETTINGS_PATH, buf, sizeof(buf));
    assert(!strcmp(global, buf));

    load(mk, FB_COPY_GAME, true);
    g_settings.fb_copy = 0;
    assert(settings_save(SETTINGS_PATH));
    load(rr, 1, true);
    assert(g_settings.volume == 70);
    load(mk, 0, true);
    assert(g_settings.volume == 80);
    load(other, FB_COPY_GAME, true); /* same basename, distinct path */

    settings_load(SETTINGS_PATH);
    g_settings.fb_emulation = false;
    g_settings.volume = 60;
    assert(settings_save(SETTINGS_PATH));
    load(rr, 1, false);
    assert(g_settings.volume == 70);
    load(mk, 0, false);
    assert(g_settings.volume == 60);
    /* fb_emulation and copy are different overrides; turning this on is saved independently. */
    g_settings.fb_emulation = true;
    g_settings.fb_copy = FB_COPY_GAME;
    assert(settings_save(SETTINGS_PATH));
    load(mk, FB_COPY_GAME, true);
    load(rr, 1, false);

    settings_game_controls_load("ABCD");
    assert(settings_game_reset());
    assert(g_settings.map[IN_A] == KEY_B && g_settings.stick_range == 125);
    assert(settings_save(SETTINGS_PATH));
    load(rr, FB_COPY_GAME, false);
    assert(g_settings.volume == 60 && g_settings.stick_range == 140);

    /* Corrupt / out-of-range profile keys are ignored. Simulate interrupted FAT replacement. */
    DIR *d = opendir(profile_dir);
    assert(d);
    struct dirent *ent;
    char path[512] = "", backup[516];
    while ((ent = readdir(d)) != NULL)
        if (strstr(ent->d_name, ".txt"))
            assert(snprintf(path, sizeof(path), "%s/%s", profile_dir, ent->d_name) < (int)sizeof(path));
    closedir(d);
    assert(path[0]);
    assert(snprintf(backup, sizeof(backup), "%s.bak", path) < (int)sizeof(backup));
    assert(rename(path, backup) == 0);
    load(mk, FB_COPY_GAME, true);
    put(path, "fb_copy=not-a-mode\nfb_emulation=8\nvolume=20\n"
              "stick_range=50\nmap_A=ZL\ndark_mode=1\n");
    load(mk, FB_COPY_GAME, false);
    assert(g_settings.volume == 20 && g_settings.stick_range == 140 && !g_settings.dark_mode);

    /* 64 MB hardware guard stays in effect without changing the saved preference. */
    g_settings.fb_copy = 2;
    g_settings.fb_emulation = true;
    mem_mib = 64;
    settings_publish();
    assert(copy_mode == 0 && ctr64_setting_fb_emulation == 0);
    assert(g_settings.fb_copy == 2 && g_settings.fb_emulation);
    assert(settings_save(SETTINGS_PATH));
    mem_mib = 80;
    load(mk, 2, true);

    /* Effective 4:3 on bottom screen must not overwrite the saved top-screen aspect. */
    g_settings.bottom_game = true;
    settings_publish();
    assert(ctr64_setting_aspect == ASPECT_43 && g_settings.aspect == ASPECT_WIDE);
    assert(settings_save(SETTINGS_PATH));
    load(mk, 2, true);
    assert(g_settings.bottom_game && g_settings.aspect == ASPECT_WIDE);
    assert(settings_game_reset());
    load(mk, FB_COPY_GAME, false);
    assert(!g_settings.bottom_game && g_settings.aspect == ASPECT_WIDE);
    puts("per-game settings: isolation, relaunch, defaults, controls, recovery, memory guard and last-game persistence passed");
    return 0;
}
