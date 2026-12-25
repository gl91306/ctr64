#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

uint32_t ctr64_app_mem_size(void);
bool ctr64_sim_o3ds(void);

/* Hosts the statically linked Mupen64Plus-Next core through its libretro API. */

bool core_host_init(const char *data_dir); /* e.g. "sdmc:/3ds/ctr64" */
bool core_host_load(const char *rom_path); /* a ROM or a 64DD disk (.ndd) */
/* 64DD: the disk in the drive (NULL: none), and another one in its place. The game first sees the
 * drive empty for a second. false: the old disk stays in */
const char *core_host_disk_path(void);
bool core_host_change_disk(const char *path);
/* why the last state load was refused, or NULL */
const char *core_host_state_error(void);
/* why the last load failed, for the player: two lines with "|" between them, or NULL */
const char *core_host_load_error(void);
void core_host_run_frame(void);            /* emulates until the next VI */
void core_host_unload(void);
void core_host_shutdown(void);

double core_host_fps(void);
unsigned core_host_sample_rate(void);

/* save state slots: <data dir>/states/<ROM name>.state<slot> (same format as the Windows build) */
bool core_host_save_state(int slot);
void core_host_state_path(int slot, char *out, size_t n); /* states/<rom>.state<slot> */
void core_host_rb_save(void);
/* writes out core.log (it is buffered: menu, suspend, exit) */
void core_host_flush_log(void);
void core_host_rb_tick(void);
bool core_host_load_state(int slot);
bool core_host_state_exists(int slot);
void core_host_reset(void);
const char *core_host_rom_name(void);
unsigned core_host_menu_input(void); /* menu edges retained during controller polling */
void core_host_block_input(bool blocked); /* the game sees no buttons while the menu is open */

/* the loaded ROM's id (header CRCs + country), "" before a load: names per-game files */
const char *core_host_rom_id(void);

/* the game's save (EEPROM, SRAM, flash, controller paks) in memory. netplay.c: a guest plays with the
 * host's, which must not be written over its own save file (_borrowed) */
unsigned char *core_host_save_ram(size_t *size);
void core_host_save_ram_borrowed(void);
/* writes what the game has saved and is not on the card yet; false: it could not (card full) */
bool core_host_write_saves(void);
