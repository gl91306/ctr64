#pragma once

#include <stdbool.h>
#include <stddef.h>

typedef enum { ROM_BROWSER_QUIT, ROM_BROWSER_PICKED, ROM_BROWSER_GPU_TEST, ROM_BROWSER_REMOTE } RomBrowserResult;

/* Bottom-screen ROM picker. Lists .z64/.n64/.v64 files in `dir`; SELECT runs the GPU test. */
RomBrowserResult rom_browser_pick(const char *dir, char *out, size_t outsz);

/* the bottom screen while a game loads */
void rom_browser_loading(const char *path);
/* progress 0..100 of the first read of a streamed game, on the loading card */
void rom_browser_loading_progress(int pct);
/* a card with up to three buttons (A, Y, B; NULL: not there) over the screen, and the key of the one
 * pressed since the last call, once a frame (outside_b: B also for a tap beside the card) */
void rom_browser_card(const char *title, const char *line1, const char *line2, const char *a, const char *y, const char *b);
unsigned long rom_browser_card_key(bool outside_b);
/* leaving a game: what it saved goes to the card; asks to make room when that fails */
void rom_browser_check_saves(void);
/* the display name of the game shown by rom_browser_loading (NULL before) */
const char *rom_browser_title(void);
/* the game could not be started: an error screen; true = back to the game list, false = quit */
bool rom_browser_error(const char *path);
