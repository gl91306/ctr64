/* The title behind a game's icon on the HOME Menu (../src/home_icon.c makes one per game from this
 * template): it tells ctr64 which game to start, the way the menu's "Restart" does (relaunch.txt,
 * ../src/main.c), and opens it. */
#include <3ds.h>
#include <stdio.h>
#include <sys/stat.h>
#include <time.h>

#define CTR64_TITLE 0x000400000F764000ULL

/* replaced in each copy: the marker (build.py looks for it) and room for the ROM's path */
#define ROM_MARK "CTR64-ROM-PATH:"
__attribute__((used)) const char g_rom[400] = ROM_MARK;

static void message(const char *text)
{
    gfxInitDefault();
    consoleInit(GFX_BOTTOM, NULL);
    printf("\n\n %s\n\n Press START to go back.\n", text);
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START)
            break;
        gspWaitForVBlank();
    }
    gfxExit();
}

int main(void)
{
    const char *volatile p = g_rom; /* read at run time: the compiler must not use the text above */
    u64 id = CTR64_TITLE;
    AM_TitleEntry e;
    Result r = amInit();
    if (R_SUCCEEDED(r)) {
        r = AM_GetTitleInfo(MEDIATYPE_SD, 1, &id, &e);
        amExit();
        if (R_FAILED(r)) {
            message("ctr64 is not installed on this 3DS.");
            return 0;
        }
    }
    mkdir("sdmc:/3ds", 0777);
    mkdir("sdmc:/3ds/ctr64", 0777);
    FILE *f = fopen("sdmc:/3ds/ctr64/relaunch.txt", "w");
    if (!f) {
        message("The SD card cannot be written.");
        return 0;
    }
    fprintf(f, "%lld %s\n", (long long)time(NULL), p);
    fclose(f);
    aptSetChainloader(CTR64_TITLE, MEDIATYPE_SD);
    return 0;
}
