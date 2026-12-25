/* The screens of a multiplayer game (netplay.c): the players come together, the others hold the game
 * up, it could not start or has ended. The choice between hosting and joining is rom_browser.c's (R). */
#include <3ds.h>
#include <stdio.h>
#include <string.h>

#include "menu.h"
#include "netplay.h"
#include "netplay_ui.h"
#include "remote.h"
#include "rom_browser.h"
#include "ui/ui.h"

extern volatile u32 ctr64_heartbeat; /* main.c watchdog */

/* redraws only when something changes: one number for all the card shows */
static int g_shown = -1;

static void screen(void)
{
    const char *title = rom_browser_title();
    ui_background(0, UI_H);
    ui_header(title ? title : "ctr64", NULL);
}

int netplay_ui_lobby(NetStage stage, int count)
{
    ctr64_heartbeat++;
    if (!aptMainLoop())
        return -1;
    const int now = (int)stage * 16 + count;
    if (now != g_shown) {
        g_shown = now;
        char line[64];
        snprintf(line, sizeof(line), "%d players are here.", count);
        screen();
        if (stage == NET_LOBBY_HOST)
            rom_browser_card("Play together", count > 1 ? line : "Waiting for others to join...",
                             "The others press R on this game, then Join.", count > 1 ? "Start" : NULL, NULL, "Cancel");
        else if (stage == NET_LOBBY_JOIN)
            rom_browser_card("Play together", count ? line : "Looking for a host...",
                             count ? "The host starts the game." : "Same game, same Wi-Fi network", NULL, NULL, "Cancel");
        else
            rom_browser_card("Play together", "Connecting...", NULL, NULL, NULL, "Cancel");
    }
    const u32 k = rom_browser_card_key(false);
    if (k)
        g_shown = -1;
    return k == KEY_B ? -1 : k == KEY_A ? 1 : 0;
}

/* The others hold the game up. B and A are in use by the game, so leaving takes SELECT first */
bool netplay_ui_wait(bool waiting)
{
    static bool on, asking;
    ctr64_heartbeat++;
    if (!waiting) {
        on = false;
        asking = false;
        menu_running_redraw();
        return true;
    }
    if (!aptMainLoop())
        return false;
    if (!on) {
        on = true;
        g_shown = -1;
        menu_screen_suspend(true); /* the backlight may be off */
    }
    if (g_shown != 1000 + asking) {
        g_shown = 1000 + asking;
        screen();
        if (asking) {
            rom_browser_card("Leave the game?", "It ends for the others, too.", NULL, "Leave", NULL, "Stay");
        } else {
            rom_browser_card("Waiting...", "Another player has paused the game", "or the connection is slow.", NULL, NULL, NULL);
            ui_footer_begin();
            ui_footer_button(8, NULL, "SELECT  Leave the game", false);
            ui_present();
        }
    }
    if (asking) {
        const u32 k = rom_browser_card_key(false);
        if (k == KEY_A) {
            on = asking = false;
            return false;
        }
        if (k)
            asking = false;
        return true;
    }
    u32 down, held, up;
    ui_scan(&down, &held, &up);
    touchPosition tp;
    hidTouchRead(&tp);
    if ((down & KEY_SELECT) || ((down & KEY_TOUCH) && ui_screen() == GFX_BOTTOM && tp.py >= UI_H - UI_FOOTER_H))
        asking = true;
    return true;
}

/* why it did not start, or ended; until the player has read it */
void netplay_ui_error(void)
{
    const char *why = netplay_error();
    if (!why || remote_active() || netplay_testing())
        return;
    char line[80];
    snprintf(line, sizeof(line), "%.*s", (int)strcspn(why, "|"), why);
    menu_screen_suspend(true);
    screen();
    rom_browser_card("Play together", line, strchr(why, '|') ? strchr(why, '|') + 1 : NULL, "Game list", NULL, NULL);
    while (aptMainLoop()) {
        ctr64_heartbeat++;
        gspWaitForVBlank();
        if (rom_browser_card_key(false))
            break;
    }
}
