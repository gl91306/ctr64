#include "control_map.h"
#include <3ds.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"

/* Each N64 direction is an independent output. + is OR, as in the normal mappings. */
enum { A, B, Z, L, R, START, CU, CD, CL, CR, DU, DD, DL, DR, SU, SD, SL, SR, COUNT };
static const char *const targets[COUNT] = {
    "A", "B", "Z", "L", "R", "Start", "C-Up", "C-Down", "C-Left", "C-Right",
    "D-Up", "D-Down", "D-Left", "D-Right", "Stick-Up", "Stick-Down", "Stick-Left", "Stick-Right"
};
static const struct { const char *name; uint32_t key; } sources[] = {
    {"A",KEY_A}, {"B",KEY_B}, {"X",KEY_X}, {"Y",KEY_Y}, {"L",KEY_L}, {"R",KEY_R},
    {"ZL",KEY_ZL}, {"ZR",KEY_ZR}, {"START",KEY_START},
    {"D-Up",KEY_DUP}, {"D-Down",KEY_DDOWN}, {"D-Left",KEY_DLEFT}, {"D-Right",KEY_DRIGHT},
    {"CPad-Up",KEY_CPAD_UP}, {"CPad-Down",KEY_CPAD_DOWN},
    {"CPad-Left",KEY_CPAD_LEFT}, {"CPad-Right",KEY_CPAD_RIGHT},
    {"CStick-Up",KEY_CSTICK_UP}, {"CStick-Down",KEY_CSTICK_DOWN},
    {"CStick-Left",KEY_CSTICK_LEFT}, {"CStick-Right",KEY_CSTICK_RIGHT}
};
static struct Mapping { uint32_t keys; bool set; } maps[COUNT];
static bool active;
extern void ctr64_log_line(const char *line);

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) ++s;
    char *end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1])) --end;
    *end = 0;
    return s;
}

static bool parse_keys(char *s, uint32_t *keys)
{
    *keys = 0;
    if (!strcmp(s, "none")) return true;
    for (;;) {
        char *next = strchr(s, '+');
        if (next) *next++ = 0;
        s = trim(s);
        unsigned i;
        for (i = 0; i < sizeof(sources)/sizeof(sources[0]); ++i)
            if (!strcmp(s, sources[i].name)) { *keys |= sources[i].key; break; }
        if (i == sizeof(sources)/sizeof(sources[0])) return false;
        if (!next) return true;
        s = next;
    }
}

/* Parse transactionally: a typo rejects this file, preserving the earlier layer. */
static void load_file(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return;
    struct Mapping candidate[COUNT];
    memcpy(candidate, maps, sizeof(maps));
    char line[512];
    bool valid = true, any = false;
    unsigned row = 0;
    while (fgets(line, sizeof(line), f)) {
        ++row;
        if (!strchr(line, '\n') && !feof(f)) { valid = false; break; }
        char *comment = strchr(line, '#');
        if (comment) *comment = 0;
        char *key = trim(line);
        if (!*key) continue;
        char *eq = strchr(key, '=');
        if (!eq) { valid = false; break; }
        *eq++ = 0;
        key = trim(key);
        unsigned target;
        for (target = 0; target < COUNT; ++target)
            if (!strcmp(key, targets[target])) break;
        if (target == COUNT) { valid = false; break; }
        char *value = trim(eq);
        if (!strcmp(value, "default")) {
            candidate[target].keys = 0;
            candidate[target].set = false;
        } else {
            if (!parse_keys(value, &candidate[target].keys)) { valid = false; break; }
            candidate[target].set = true;
        }
        any = true;
    }
    if (ferror(f)) valid = false;
    fclose(f);
    char msg[192];
    if (valid) {
        memcpy(maps, candidate, sizeof(maps));
        active = false;
        for (unsigned i = 0; i < COUNT; ++i) active |= maps[i].set;
        snprintf(msg, sizeof(msg), "controls file: %s%s", path, any ? " loaded" : " (no overrides)");
    } else {
        snprintf(msg, sizeof(msg), "controls file: %s rejected at line %u", path, row);
    }
    ctr64_log_line(msg);
}

void control_map_load(const char *rom_id)
{
    memset(maps, 0, sizeof(maps));
    active = false;
    load_file("sdmc:/3ds/ctr64/controls.txt");
    if (rom_id && *rom_id && strcmp(rom_id, "unknown")) {
        char path[128];
        snprintf(path, sizeof(path), "sdmc:/3ds/ctr64/controls/%s.advanced.txt", rom_id);
        load_file(path);
    }
}

bool control_map_active(void) { return active; }
bool control_map_z(uint32_t held, bool normal)
{
    return maps[Z].set ? (held & maps[Z].keys) != 0 : normal;
}

static int strength(unsigned target, uint32_t held, int cx, int cy, int sx, int sy)
{
    const uint32_t analog = KEY_CPAD_UP|KEY_CPAD_DOWN|KEY_CPAD_LEFT|KEY_CPAD_RIGHT|
                            KEY_CSTICK_UP|KEY_CSTICK_DOWN|KEY_CSTICK_LEFT|KEY_CSTICK_RIGHT;
    uint32_t keys = maps[target].keys;
    int best = (held & keys & ~analog) ? 32767 : 0;
    const struct { uint32_t key; int value, full; } axes[] = {
        {KEY_CPAD_UP,cy,150}, {KEY_CPAD_DOWN,-cy,150},
        {KEY_CPAD_LEFT,-cx,150}, {KEY_CPAD_RIGHT,cx,150},
        {KEY_CSTICK_UP,sy,140}, {KEY_CSTICK_DOWN,-sy,140},
        {KEY_CSTICK_LEFT,-sx,140}, {KEY_CSTICK_RIGHT,sx,140}
    };
    for (unsigned i = 0; i < sizeof(axes)/sizeof(axes[0]); ++i) {
        if (!(keys & axes[i].key) || axes[i].value <= 0) continue;
        int v = axes[i].value * 32767 / axes[i].full;
        if (v > best) best = v;
    }
    return best; /* apply range before clamping, matching the normal stick path */
}

static int axis(unsigned neg, unsigned pos, int normal, uint32_t held,
                int cx, int cy, int sx, int sy, int range, bool analog)
{
    if (!maps[neg].set && !maps[pos].set) return normal;
    int values[2] = { normal < 0 ? -normal : 0, normal > 0 ? normal : 0 };
    unsigned targets2[2] = { neg, pos };
    for (unsigned i = 0; i < 2; ++i) {
        unsigned t = targets2[i];
        if (!maps[t].set) continue;
        if (analog) {
            int64_t v = (int64_t)strength(t,held,cx,cy,sx,sy) * range / 100;
            values[i] = v > 32767 ? 32767 : (int)v;
        } else values[i] = (held & maps[t].keys) ? 32767 : 0;
    }
    return values[1] - values[0]; /* opposing directions cancel */
}

int16_t control_map_state(unsigned device, unsigned index, unsigned id, int16_t normal,
                          uint32_t held, int cx, int cy, int sx, int sy, int range)
{
    if ((device & RETRO_DEVICE_MASK) == RETRO_DEVICE_JOYPAD) {
        static const unsigned ids[] = {
            RETRO_DEVICE_ID_JOYPAD_B, RETRO_DEVICE_ID_JOYPAD_Y, RETRO_DEVICE_ID_JOYPAD_L2,
            RETRO_DEVICE_ID_JOYPAD_L, RETRO_DEVICE_ID_JOYPAD_R, RETRO_DEVICE_ID_JOYPAD_START,
            RETRO_DEVICE_ID_JOYPAD_UP, RETRO_DEVICE_ID_JOYPAD_DOWN,
            RETRO_DEVICE_ID_JOYPAD_LEFT, RETRO_DEVICE_ID_JOYPAD_RIGHT
        };
        static const unsigned targets2[] = { A,B,Z,L,R,START,DU,DD,DL,DR };
        uint16_t mask = (uint16_t)normal;
        for (unsigned i = 0; i < sizeof(ids)/sizeof(ids[0]); ++i) {
            unsigned t = targets2[i];
            if (!maps[t].set) continue;
            const bool pressed = (held & maps[t].keys) != 0;
            if (id == ids[i]) return pressed;
            if (id == RETRO_DEVICE_ID_JOYPAD_MASK) {
                mask &= ~(1u << ids[i]);
                if (pressed) mask |= 1u << ids[i];
            }
        }
        return (int16_t)mask;
    }
    if ((device & RETRO_DEVICE_MASK) != RETRO_DEVICE_ANALOG || id > RETRO_DEVICE_ID_ANALOG_Y)
        return normal;
    if (index == RETRO_DEVICE_INDEX_ANALOG_LEFT)
        return id == RETRO_DEVICE_ID_ANALOG_X ? axis(SL,SR,normal,held,cx,cy,sx,sy,range,true)
                                             : axis(SU,SD,normal,held,cx,cy,sx,sy,range,true);
    if (index == RETRO_DEVICE_INDEX_ANALOG_RIGHT)
        return id == RETRO_DEVICE_ID_ANALOG_X ? axis(CL,CR,normal,held,cx,cy,sx,sy,100,false)
                                             : axis(CU,CD,normal,held,cx,cy,sx,sy,100,false);
    return normal;
}
