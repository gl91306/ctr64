#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* 64DD disks (.ndd). The image (62 MB) stays on the SD card and is read in pieces; what the game
 * writes goes to a save file of its own, the image is never changed. The core reads and writes
 * sectors through the ctr64_dd_* functions (device/dd/disk.c, dd_controller.c, main/main.c). */

typedef struct {
    char id[5];   /* game code, e.g. "DMPJ" */
    int version;
    bool development; /* starts only with the Tool IPL of development drives */
} DdInfo;

bool dd_is_disk_name(const char *file);
/* the game code of a disk image; false if it is not one */
bool dd_read_info(const char *path, DdInfo *info);
/* the startup ROM (IPL) this disk needs: the best one in <data_dir>/system, then in the disk's folder */
bool dd_find_ipl(const char *data_dir, const char *disk_path, const DdInfo *info, char *out, size_t n);

/* the cartridge a disk needs in the console as well (F-Zero X Expansion Kit, Dezaemon DD), from the disk's
 * folder; false if the disk needs none or it is not there */
bool dd_find_cart(const char *disk_path, const DdInfo *info, char *out, size_t n);
/* a cartridge is in: the IPL goes to memory of its own */
bool dd_load_ipl(const char *ipl_path);

/* save_path NULL: a test run, writes are kept in memory only */
bool dd_open(const char *path, const char *save_path);
/* another disk in place of the open one (the IPL and a cartridge stay); false: the old one is kept,
 * because the new one did not open or the old one's changes could not be saved */
bool dd_swap(const char *path, const char *save_path);
/* writes changed pieces to the save file; idle_only: not while the game is still writing */
bool dd_flush(bool idle_only); /* false: some could not be written */
void dd_close(void);
/* a line for the log: pieces read, kept and written */
void dd_stats(char *out, size_t n);

/* for the core */
extern int ctr64_dd_active;      /* a disk is in the drive */
extern int ctr64_dd_out;         /* ... but it is being changed: the drive reports no disk */
extern int ctr64_dd_cart;        /* a cartridge is plugged in as well */
extern uint8_t *ctr64_dd_rom;    /* IPL, in the core's byte order (32-bit words swapped) */
extern size_t ctr64_dd_rom_size;
uint8_t *ctr64_dd_head(const void *unused);
size_t ctr64_dd_size(const void *unused);
/* device/dd/dd_controller.c, main/main.c: the disk is taken out (0) or the open one goes in (1) */
void ctr64_dd_media(int in);
int ctr64_dd_check(void); /* the core can read the open disk's system data */
uint8_t *ctr64_dd_sector(size_t offset);
void ctr64_dd_commit(size_t length);
