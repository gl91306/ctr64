/* Minimal libctru test shim. Not part of the 3DS build. */
#pragma once
#include <stdbool.h>
enum {
    KEY_A = 1 << 0, KEY_B = 1 << 1, KEY_X = 1 << 2, KEY_Y = 1 << 3,
    KEY_L = 1 << 4, KEY_R = 1 << 5, KEY_ZL = 1 << 6, KEY_ZR = 1 << 7,
    KEY_START = 1 << 8, KEY_DUP = 1 << 9, KEY_DDOWN = 1 << 10,
    KEY_DLEFT = 1 << 11, KEY_DRIGHT = 1 << 12
};
static inline void APT_CheckNew3DS(bool *is_new) { *is_new = true; }
