#pragma once
/* A game's own icon on the HOME Menu (GitHub #37): a tiny title with the game's name and box art
 * that opens ctr64 with the game (../forwarder/main.c). Made and installed on the console. */
#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>

/* only the installed (CIA) ctr64 can be opened by another title */
bool home_icon_supported(void);
/* the game at this path has an icon installed by ctr64 */
bool home_icon_installed(const char *rom);
/* installs it, or replaces it. art: 256x256 RGBA5551 GPU texture with a w x h picture at its top
 * left (boxart.h), or NULL: ctr64's icon. progress: called with 0-100, or NULL. false: err says why */
bool home_icon_install(const char *rom, const char *title, const u16 *art, int w, int h, void (*progress)(int),
                       char *err, size_t errsz);
bool home_icon_remove(const char *rom, char *err, size_t errsz);
