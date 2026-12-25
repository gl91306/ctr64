#pragma once
#include "netplay.h"

/* The screens of a multiplayer game (netplay_ui.c) */
int netplay_ui_lobby(NetStage stage, int count); /* a NetLobby */
bool netplay_ui_wait(bool waiting);              /* for netplay_wait_ui() */
void netplay_ui_error(void);
