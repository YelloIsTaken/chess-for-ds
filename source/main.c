// ChessDS - chess for Nintendo DS / DSi with lichess.org online play.
#include <nds.h>
#include <stdio.h>
#include <string.h>

#include "chess/chess.h"
#include "chess/engine.h"
#include "config.h"
#include "lichess/lichess.h"
#include "modes/modes.h"
#include "net/conn.h"
#include "platform.h"
#include "ui/ui.h"

#define VERSION "1.0"

void progress_msg(const char *msg)
{
    ui_status("Please wait", msg);
}

bool ensure_wifi(char *err, size_t errlen)
{
    if (wifi_is_connected())
        return true;
    if (!wifi_connect(cfg.ssid, cfg.password, progress_msg, err, errlen))
        return false;
    return tls_init(cfg.ignore_cert_dates, err, errlen);
}

static void draw_title_screen(void)
{
    gfx_clear(SCR_TOP, C_BG);
    // A small decorative board strip
    for (int i = 0; i < 10; i++)
        gfx_rect(SCR_TOP, 8 + i * 24, 120, 24, 24, (i & 1) ? C_DARK_SQ : C_LIGHT_SQ);
    static const int pieces[] = { ROOK, KNIGHT, BISHOP, QUEEN, KING, BISHOP, KNIGHT, ROOK, PAWN, PAWN };
    for (int i = 0; i < 10; i++)
        gfx_piece(SCR_TOP, 8 + i * 24, 120, PIECE(i & 1, pieces[i]));
    gfx_text_center(SCR_TOP, &font_big, 128, 34, C_TEXT, "ChessDS");
    gfx_text_center(SCR_TOP, &font_small, 128, 72, C_DIM, "Chess with lichess.org online play");

    char line[96];
    if (!fs_available())
        snprintf(line, sizeof(line), "No SD card: online play unavailable");
    else if (!cfg.file_found)
        snprintf(line, sizeof(line), "No /chessds/config.ini - see Help");
    else if (!cfg.token[0])
        snprintf(line, sizeof(line), "config.ini has no lichess token");
    else if (li_is_started())
        snprintf(line, sizeof(line), "Signed in as %s", li_username);
    else
        snprintf(line, sizeof(line), "lichess token found");
    gfx_text_center(SCR_TOP, &font_small, 128, 156, C_DIM, line);
    snprintf(line, sizeof(line), "v" VERSION " - %s mode", is_dsi() ? "DSi" : "DS");
    gfx_text_center(SCR_TOP, &font_small, 128, 176, C_PANEL_HI, line);
}

void help_screen(void)
{
    static const char *pages[] = {
        "CONTROLS\n"
        "Tap a piece, then tap where it should go. Or use the D-pad to move the "
        "cursor and A to pick up / drop. B cancels.\n"
        "Side buttons: START = first, X = second, Y = third, SELECT = fourth.",

        "LICHESS SETUP (1/2)\n"
        "1. On a computer, open lichess.org/account/oauth/token\n"
        "2. Create a token with: board:play, challenge:read, challenge:write, "
        "puzzle:read, puzzle:write\n"
        "3. Create /chessds/config.ini on the SD card containing:\n"
        "   token=lip_yourtoken",

        "LICHESS SETUP (2/2)\n"
        "WiFi: the saved connections in the console settings are used (on DSi "
        "the WPA2 slots 4-6 work). Or add to config.ini:\n"
        "   ssid=MyNetwork\n   password=secret\n"
        "Friends to challenge:  friends=alice,bob",

        "NOTES\n"
        "The DSi clock must be roughly right for HTTPS certificate checks; if "
        "it's unset, add ignore_cert_dates=1.\n"
        "Lichess only allows Board API games at some speeds; if a time control "
        "is refused the error from lichess is shown.",
    };
    const int n = sizeof(pages) / sizeof(pages[0]);
    int page = 0;
    while (1) {
        gfx_clear(SCR_BOTTOM, C_BG);
        ui_title(SCR_BOTTOM, "Help");
        gfx_text_wrap(SCR_BOTTOM, &font_small, 8, 28, 240, C_TEXT, pages[page]);
        char foot[48];
        snprintf(foot, sizeof(foot), "< page %d/%d >   B: back", page + 1, n);
        gfx_text_center(SCR_BOTTOM, &font_small, 128, 176, C_DIM, foot);
        ui_frame();
        if (input.down & (KEY_B | KEY_START))
            return;
        if ((input.down & (KEY_RIGHT | KEY_A | KEY_R)) || (input.tap && input.tx >= 128))
            page = (page + 1) % n;
        else if ((input.down & (KEY_LEFT | KEY_L)) || (input.tap && input.tx < 128))
            page = (page + n - 1) % n;
    }
}

static int app_main(void *arg)
{
    (void)arg;
    int sel = 0;
    while (1) {
        draw_title_screen();
        const char *items[] = { "Play vs Computer", "Two Players", "lichess.org", "Help" };
        int r = ui_menu("ChessDS", items, 4, sel, NULL, NULL);
        if (r < 0)
            continue;
        sel = r;
        switch (r) {
            case 0: play_vs_cpu(); break;
            case 1: play_local(); break;
            case 2:
                if (!fs_available())
                    ui_message("lichess.org", "The SD card could not be read, so the token in "
                               "/chessds/config.ini is not available.");
                else
                    lichess_menu();
                break;
            case 3: help_screen(); break;
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    defaultExceptionHandler();
    platform_init();
    gfx_init();
    chess_init();
    engine_init();
    keysSetRepeat(20, 6);

    ui_status("ChessDS", "Loading...");
    config_load();

    // Run the app in a thread with a big stack in main RAM (main()'s stack
    // lives in the small DTCM).
    if (cothread_create(app_main, NULL, 256 * 1024, COTHREAD_DETACHED) < 0) {
        ui_status("ChessDS", "Out of memory.");
        while (1)
            cothread_yield_irq(IRQ_VBLANK);
    }
    while (1) {
        cothread_yield_irq(IRQ_VBLANK);
        platform_lid_check();
    }
    return 0;
}
