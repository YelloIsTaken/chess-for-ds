// lichess.org menus: quick pairing, challenges, ongoing games, puzzles.
#include <nds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "lichess/lichess.h"
#include "modes.h"
#include "net/http.h"
#include "platform.h"
#include "ui/ui.h"

#define R_GAME_START (-100)
#define R_REFRESH    (-101)

static char started_game[16];
static int menu_challenges_seen;

typedef struct {
    const char *label;
    int minutes, increment, days;
} TimeControl;

static const TimeControl PRESETS[] = {
    { "10+0  Rapid", 10, 0, 0 },
    { "10+5  Rapid", 10, 5, 0 },
    { "15+10 Rapid", 15, 10, 0 },
    { "30+0  Classical", 30, 0, 0 },
    { "30+20 Classical", 30, 20, 0 },
    { "5+3   Blitz", 5, 3, 0 },
    { "3+2   Blitz", 3, 2, 0 },
    { "1 day per move", 0, 0, 1 },
    { "3 days per move", 0, 0, 3 },
    { "7 days per move", 0, 0, 7 },
};
#define NPRESETS ((int)(sizeof(PRESETS) / sizeof(PRESETS[0])))

static void top_info(const char *headline, const char *text)
{
    gfx_clear(SCR_TOP, C_BG);
    gfx_rect(SCR_TOP, 0, 0, SCREEN_W, 16, C_PANEL);
    char who[64];
    snprintf(who, sizeof(who), "lichess.org - %s", li_username[0] ? li_username : "not signed in");
    gfx_text(SCR_TOP, &font_small, 4, 1, C_DIM, who);
    gfx_text_center(SCR_TOP, &font_big, 128, 30, C_TEXT, headline);
    int y = 70;
    if (text)
        y += gfx_text_wrap(SCR_TOP, &font_small, 10, y, 236, C_TEXT, text) + 6;
    int incoming = 0;
    for (int i = 0; i < li_num_challenges; i++)
        if (li_challenges[i].incoming)
            incoming++;
    if (incoming) {
        char buf[64];
        snprintf(buf, sizeof(buf), "%d incoming challenge%s!", incoming, incoming > 1 ? "s" : "");
        gfx_text(SCR_TOP, &font_bold, 10, y, C_YELLOW, buf);
    }
    const char *st = li_event_stream_status();
    if (st) {
        gfx_rect(SCR_TOP, 0, 176, SCREEN_W, 16, C_PANEL);
        gfx_text_clip(SCR_TOP, &font_small, 4, 177, 248, C_DIM, st);
    }
}

// Poll callback used while menus are open
static int menu_poll(void *ctx)
{
    (void)ctx;
    if (li_poll_events(started_game, sizeof(started_game)))
        return R_GAME_START;
    if (li_num_challenges != menu_challenges_seen)
        return R_REFRESH;
    static uint32_t last;
    if (now_ms() - last > 1000) {
        last = now_ms();
        return R_REFRESH; // keeps the status line fresh
    }
    return UI_CONTINUE;
}

static int li_menu(const char *title, const char *const *items, int n, int sel,
                   const char *headline, const char *text)
{
    while (1) {
        menu_challenges_seen = li_num_challenges;
        top_info(headline, text);
        int r = ui_menu(title, items, n, sel, menu_poll, NULL);
        if (r != R_REFRESH)
            return r;
    }
}

// Waits for a gameStart event after something that should start a game.
// Shows a cancel button; returns true if a game started.
static bool wait_for_game(const char *title, const char *msg, LiStream *seek,
                          const char *challenge_id, uint32_t timeout_ms)
{
    uint32_t t0 = now_ms();
    uint32_t last_draw = 0;
    while (1) {
        if (li_poll_events(started_game, sizeof(started_game)))
            return true;
        if (seek && li_stream_state(seek) == LS_ERROR) {
            char err[200];
            snprintf(err, sizeof(err), "%s", li_stream_error(seek) ? li_stream_error(seek) : "Seek failed.");
            ui_message("Seek failed", err);
            return false;
        }
        if (challenge_id && !strcmp(li_last_declined, challenge_id)) {
            ui_message("Challenge", "Your challenge was declined.");
            return false;
        }
        if (timeout_ms && now_ms() - t0 > timeout_ms)
            return false;

        if (now_ms() - last_draw > 500) {
            last_draw = now_ms();
            uint32_t s = (now_ms() - t0) / 1000;
            char buf[256];
            snprintf(buf, sizeof(buf), "%s\n\nWaiting %lu:%02lu", msg, (unsigned long)(s / 60),
                     (unsigned long)(s % 60));
            gfx_clear(SCR_BOTTOM, C_BG);
            ui_title(SCR_BOTTOM, title);
            gfx_text_wrap(SCR_BOTTOM, &font_small, 10, 34, 236, C_TEXT, buf);
            // spinner
            int phase = (int)((now_ms() / 150) % 8);
            for (int i = 0; i < 8; i++)
                gfx_rect(SCR_BOTTOM, 98 + i * 8, 120, 6, 6, i == phase ? C_ACCENT_HI : C_PANEL_HI);
            gfx_rect(SCR_BOTTOM, 78, 152, 100, 32, C_PANEL);
            gfx_frame(SCR_BOTTOM, 78, 152, 100, 32, C_PANEL_HI);
            gfx_text_center(SCR_BOTTOM, &font_bold, 128, 160, C_TEXT, "Cancel");
            top_info(title, NULL);
        }
        ui_frame();
        if ((input.down & KEY_B) || (input.tap && input.tx >= 78 && input.tx < 178 &&
                                     input.ty >= 152 && input.ty < 184))
            return false;
    }
}

static void seek_menu(void)
{
    while (1) {
        const char *items[NPRESETS + 1];
        char rated[32];
        snprintf(rated, sizeof(rated), "Rated: %s", cfg.seek_rated ? "yes" : "no (casual)");
        items[0] = rated;
        for (int i = 0; i < NPRESETS; i++)
            items[i + 1] = PRESETS[i].label;
        int r = li_menu("Quick pairing", items, NPRESETS + 1, cfg.seek_preset + 1, "Quick pairing",
                        "Pick a time control. You'll be paired with a random opponent of "
                        "similar rating.");
        if (r == R_GAME_START) {
            online_game(started_game);
            return;
        }
        if (r < 0)
            return;
        if (r == 0) {
            cfg.seek_rated = !cfg.seek_rated;
            continue;
        }
        cfg.seek_preset = r - 1;
        settings_save();
        const TimeControl *tc = &PRESETS[r - 1];

        char form[160] = "";
        form_add(form, sizeof(form), "rated", cfg.seek_rated ? "true" : "false");
        form_add(form, sizeof(form), "variant", "standard");
        char num[16];
        if (tc->days) {
            snprintf(num, sizeof(num), "%d", tc->days);
            form_add(form, sizeof(form), "days", num);
        } else {
            snprintf(num, sizeof(num), "%d", tc->minutes);
            form_add(form, sizeof(form), "time", num);
            snprintf(num, sizeof(num), "%d", tc->increment);
            form_add(form, sizeof(form), "increment", num);
        }

        if (tc->days) {
            char err[200], *body = NULL;
            ui_status("Quick pairing", "Creating correspondence seek...");
            int st = li_api("POST", "/api/board/seek", form, &body, err, sizeof(err));
            if (st == 200)
                ui_message("Quick pairing", "Seek created. When someone accepts it the game "
                           "will show up in 'Ongoing games'.");
            else {
                if (st >= 0)
                    li_error_text(st, body, err, sizeof(err));
                ui_message("Seek failed", err);
            }
            free(body);
            continue;
        }

        LiStream *seek = li_stream_start("POST", "/api/board/seek", form, false);
        char msg[128];
        snprintf(msg, sizeof(msg), "Looking for an opponent (%s, %s)...", tc->label,
                 cfg.seek_rated ? "rated" : "casual");
        bool got = wait_for_game("Quick pairing", msg, seek, NULL, 0);
        li_stream_stop(seek); // closing the request cancels the seek
        if (got) {
            online_game(started_game);
            return;
        }
    }
}

static bool pick_opponent(char *name, size_t n)
{
    // Friends from config.ini, then the last opponent, then "type a name"
    char list[12][32];
    int count = 0;
    char friends[256];
    snprintf(friends, sizeof(friends), "%s", cfg.friends);
    char *save = NULL;
    for (char *f = strtok_r(friends, ", ", &save); f && count < 10; f = strtok_r(NULL, ", ", &save))
        snprintf(list[count++], 32, "%s", f);
    if (cfg.last_opponent[0]) {
        bool dup = false;
        for (int i = 0; i < count; i++)
            if (!strcasecmp(list[i], cfg.last_opponent))
                dup = true;
        if (!dup)
            snprintf(list[count++], 32, "%s", cfg.last_opponent);
    }
    const char *items[13];
    for (int i = 0; i < count; i++)
        items[i] = list[i];
    items[count] = "Type a username...";
    int r = li_menu("Challenge who?", items, count + 1, 0, "Challenge",
                    "Add friends=name1,name2 to config.ini to list them here.");
    if (r == R_GAME_START) {
        online_game(started_game);
        return false;
    }
    if (r < 0)
        return false;
    if (r < count) {
        snprintf(name, n, "%s", list[r]);
        return true;
    }
    name[0] = 0;
    return ui_keyboard("Username", name, (int)(n < 31 ? n : 31)) && name[0];
}

static void challenge_friend(void)
{
    char name[32];
    if (!pick_opponent(name, sizeof(name)))
        return;

    int preset = cfg.seek_preset;
    int color = 0; // random
    bool rated = false;
    static const char *colors[] = { "random", "white", "black" };
    while (1) {
        char l0[48], l1[32], l2[32];
        snprintf(l0, sizeof(l0), "Time: %s", PRESETS[preset].label);
        snprintf(l1, sizeof(l1), "My color: %s", colors[color]);
        snprintf(l2, sizeof(l2), "Rated: %s", rated ? "yes" : "no");
        const char *items[] = { l0, l1, l2, "Send challenge" };
        char text[96];
        snprintf(text, sizeof(text), "Challenge %s. Tap an option to change it.", name);
        int r = li_menu("Challenge", items, 4, 3, "Challenge", text);
        if (r == R_GAME_START) {
            online_game(started_game);
            return;
        }
        if (r < 0)
            return;
        if (r == 0) preset = (preset + 1) % NPRESETS;
        if (r == 1) color = (color + 1) % 3;
        if (r == 2) rated = !rated;
        if (r == 3)
            break;
    }

    const TimeControl *tc = &PRESETS[preset];
    char form[200] = "", num[16];
    form_add(form, sizeof(form), "rated", rated ? "true" : "false");
    form_add(form, sizeof(form), "color", colors[color]);
    form_add(form, sizeof(form), "variant", "standard");
    if (tc->days) {
        snprintf(num, sizeof(num), "%d", tc->days);
        form_add(form, sizeof(form), "days", num);
    } else {
        snprintf(num, sizeof(num), "%d", tc->minutes * 60);
        form_add(form, sizeof(form), "clock.limit", num);
        snprintf(num, sizeof(num), "%d", tc->increment);
        form_add(form, sizeof(form), "clock.increment", num);
    }
    char path[80];
    snprintf(path, sizeof(path), "/api/challenge/%s", name);
    ui_status("Challenge", "Sending challenge...");
    char err[200], *body = NULL;
    int st = li_api("POST", path, form, &body, err, sizeof(err));
    if (st != 200) {
        if (st >= 0)
            li_error_text(st, body, err, sizeof(err));
        free(body);
        ui_message("Challenge failed", err);
        return;
    }
    snprintf(cfg.last_opponent, sizeof(cfg.last_opponent), "%s", name);
    settings_save();

    char id[16] = "";
    JTok t[256];
    Json j;
    if (body && json_parse(&j, body, strlen(body), t, 256) > 0) {
        if (!json_get_str(&j, 0, "challenge.id", id, sizeof(id)))
            json_get_str(&j, 0, "id", id, sizeof(id));
    }
    free(body);
    li_last_declined[0] = 0;

    char msg[96];
    snprintf(msg, sizeof(msg), "Challenge sent to %s (%s). Waiting for them to accept...", name, tc->label);
    if (wait_for_game("Challenge", msg, NULL, id, 0)) {
        online_game(started_game);
        return;
    }
    if (id[0] && strcmp(li_last_declined, id)) {
        snprintf(path, sizeof(path), "/api/challenge/%s/cancel", id);
        li_api("POST", path, NULL, NULL, err, sizeof(err));
    }
}

static void challenges_menu(void)
{
    while (1) {
        LiChallenge list[LI_MAX_CHALLENGES];
        int n = 0;
        for (int i = 0; i < li_num_challenges; i++)
            if (li_challenges[i].incoming)
                list[n++] = li_challenges[i];
        char labels[LI_MAX_CHALLENGES][64];
        const char *items[LI_MAX_CHALLENGES + 1];
        for (int i = 0; i < n; i++) {
            snprintf(labels[i], 64, "%s%s %d %s%s", list[i].standard ? "" : "~", list[i].name,
                     list[i].rating, list[i].tc, list[i].rated ? " R" : "");
            items[i] = labels[i];
        }
        if (n == 0)
            items[n++] = "~No incoming challenges";
        int r = li_menu("Incoming challenges", items, n, 0, "Challenges",
                        "Tap a challenge to accept or decline it. Only standard chess is "
                        "supported.");
        if (r == R_GAME_START) {
            online_game(started_game);
            return;
        }
        if (r < 0)
            return;
        LiChallenge ch = list[r];
        const char *acts[] = { "Accept", "Decline", "Back" };
        char head[64];
        snprintf(head, sizeof(head), "%s (%d)", ch.name, ch.rating);
        char text[96];
        snprintf(text, sizeof(text), "%s, %s, challenger plays %s.", ch.tc, ch.rated ? "rated" : "casual",
                 ch.color);
        int a = li_menu("Challenge", acts, 3, 0, head, text);
        if (a == R_GAME_START) {
            online_game(started_game);
            return;
        }
        if (a != 0 && a != 1)
            continue;
        char path[80], err[200], *body = NULL;
        snprintf(path, sizeof(path), "/api/challenge/%s/%s", ch.id, a == 0 ? "accept" : "decline");
        ui_status("Challenge", a == 0 ? "Accepting..." : "Declining...");
        int st = li_api("POST", path, NULL, &body, err, sizeof(err));
        if (st != 200) {
            if (st >= 0)
                li_error_text(st, body, err, sizeof(err));
            free(body);
            ui_message("Error", err);
            continue;
        }
        free(body);
        for (int i = 0; i < li_num_challenges; i++)
            if (!strcmp(li_challenges[i].id, ch.id)) {
                memmove(&li_challenges[i], &li_challenges[i + 1],
                        sizeof(LiChallenge) * (size_t)(li_num_challenges - i - 1));
                li_num_challenges--;
                break;
            }
        if (a == 0) {
            if (wait_for_game("Challenge", "Starting game...", NULL, NULL, 10000)) {
                online_game(started_game);
                return;
            }
            // The event may have been missed; the game id equals the challenge id
            online_game(ch.id);
            return;
        }
    }
}

static void ongoing_menu(void)
{
    while (1) {
        ui_status("Ongoing games", "Loading...");
        LiOngoing games[16];
        char err[200];
        int n = li_get_ongoing(games, 16, err, sizeof(err));
        if (n < 0) {
            ui_message("Error", err);
            return;
        }
        char labels[16][64];
        const char *items[16];
        for (int i = 0; i < n; i++) {
            snprintf(labels[i], 64, "%s%s - %s", games[i].my_turn ? "* " : "", games[i].opponent,
                     games[i].speed);
            items[i] = labels[i];
        }
        if (n == 0) {
            items[0] = "~No ongoing games";
            n = 1;
        }
        int r = li_menu("Ongoing games", items, n, 0, "Ongoing games",
                        "* = your turn. Only standard chess games are listed.");
        if (r == R_GAME_START) {
            online_game(started_game);
            continue;
        }
        if (r < 0)
            return;
        online_game(games[r].id);
    }
}

void lichess_menu(void)
{
    if (!li_is_started()) {
        char err[256];
        if (!ensure_wifi(err, sizeof(err))) {
            ui_message("WiFi", err);
            return;
        }
        if (!li_start(cfg.token, progress_msg, err, sizeof(err))) {
            ui_message("lichess.org", err);
            return;
        }
    }

    int sel = 0;
    while (1) {
        char chal[40];
        int incoming = 0;
        for (int i = 0; i < li_num_challenges; i++)
            if (li_challenges[i].incoming)
                incoming++;
        snprintf(chal, sizeof(chal), "Incoming challenges (%d)", incoming);
        const char *items[] = { "Quick pairing", "Challenge a friend", chal, "Ongoing games",
                                "Daily puzzle", "Puzzle training", "Sign out" };
        char hello[64];
        snprintf(hello, sizeof(hello), "Signed in as %s.", li_username);
        int r = li_menu("lichess.org", items, 7, sel, "lichess", hello);
        if (r == R_GAME_START) {
            online_game(started_game);
            continue;
        }
        if (r < 0)
            return; // stay signed in; streams keep running
        sel = r;
        switch (r) {
            case 0: seek_menu(); break;
            case 1: challenge_friend(); break;
            case 2: challenges_menu(); break;
            case 3: ongoing_menu(); break;
            case 4: puzzle_mode(true); break;
            case 5: puzzle_mode(false); break;
            case 6:
                li_stop();
                return;
        }
    }
}
