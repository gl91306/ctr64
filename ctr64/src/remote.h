#ifndef CTR64_REMOTE_H
#define CTR64_REMOTE_H
/* remote test mode (development, remote.c): <data dir>/remote.txt turns it on. Only in builds
 * configured with -DCTR64_REMOTE=ON; release builds get the stubs below (no network server). */
#include <stdbool.h>
#include <stddef.h>

#define REMOTE_PORT 5050

typedef enum { REMOTE_QUIT, REMOTE_RUN, REMOTE_RELAUNCH } RemoteAction;

#ifdef CTR64_REMOTE

bool remote_wanted(const char *data_dir);
/* serves the PC until it asks for a run (rom filled in), a restart or the game list */
RemoteAction remote_serve(const char *data_dir, char *rom, size_t cap);
/* this process is running a remote test: ctr64 restarts into remote mode when it ends */
bool remote_active(void);
/* a remote test has crashed or hangs: writes hang.txt and starts the console again, into ctr64 */
void ctr64_remote_reboot(const char *why);
void ctr64_remote_note(const char *why); /* only the line in hang.txt */
void ctr64_remote_dying(void); /* ctr64 is ending after a crash: the guard steps in after 15 s */
void remote_guard_start(void); /* does that when nothing has moved for 90 s */
void remote_guard_stop(void);

/* The game list listens too while remote.txt exists: the PC can bring ctr64 back into remote mode (the
 * REMOTE command) when nobody has pressed anything for 20 s. Call once per frame; true: enter it. */
bool remote_list_poll(const char *data_dir, bool input);
void remote_list_close(void); /* before a game starts */
/* the cover download needs the network service for itself (another thread) */
void remote_list_yield(bool on);

/* In-game listener (remote runs only, while the pause menu is open): the PC can fetch files, save
 * a state and take a screenshot of both screens at the moment the player paused. */
void remote_pause_begin(void);
int remote_pause_poll(void); /* once per menu frame; serves a connection until it closes; 1: ENDGAME (back to the game list) */
void remote_pause_end(void);
#else
static inline bool remote_wanted(const char *data_dir) { (void)data_dir; return false; }
static inline RemoteAction remote_serve(const char *data_dir, char *rom, size_t cap)
{
    (void)data_dir; (void)rom; (void)cap;
    return REMOTE_QUIT;
}
static inline bool remote_active(void) { return false; }
static inline void ctr64_remote_reboot(const char *why) { (void)why; }
static inline void ctr64_remote_note(const char *why) { (void)why; }
static inline void remote_guard_start(void) {}
static inline void remote_guard_stop(void) {}
static inline bool remote_list_poll(const char *data_dir, bool input) { (void)data_dir; (void)input; return false; }
static inline void remote_list_close(void) {}
static inline void remote_list_yield(bool on) { (void)on; }
static inline void remote_pause_begin(void) {}
static inline int remote_pause_poll(void) { return 0; }
static inline void remote_pause_end(void) {}
#endif
#endif
