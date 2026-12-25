#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Multiplayer between consoles (netplay.c) */
typedef enum { NET_OK, NET_LOST, NET_DESYNC } NetResult;

extern int ctr64_net_players; /* 0: no netplay */

/* netplay.txt is there: turns lockstep on. Before core_host_load() */
bool netplay_wanted(const char *data_dir);
/* the game list's choice for the next game: 0 alone, 1 host, 2 join */
void netplay_choose(int role);
/* called about 60 times a second while the players come together (count: players here so far, for JOIN 0
 * while no host has been found). < 0: give up, > 0 (HOST): start the game */
typedef enum { NET_LOBBY_HOST, NET_LOBBY_JOIN, NET_LOBBY_START } NetStage;
typedef int (*NetLobby)(NetStage stage, int count);
/* after core_host_load(), before the first VI: waits for the other players */
bool netplay_begin(const char *data_dir, NetLobby ui);
void netplay_wait_ui(bool (*fn)(bool waiting));
/* each frame of the pause menu */
void netplay_idle(void);
/* before each VI: exchanges the inputs */
NetResult netplay_vi(void);
void netplay_end(void);
/* netplay.txt chose this game: a test, nobody reads messages */
bool netplay_testing(void);
/* why it did not start or stopped, two lines with "|" between them, or NULL */
const char *netplay_error(void);
