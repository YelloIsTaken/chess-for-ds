// Playing a game on lichess.org through the Board API.
#include <nds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lichess/lichess.h"
#include "modes.h"
#include "platform.h"
#include "ui/ui.h"

typedef struct {
    char id[16];
    Game game;
    char initial_fen[100];
    char moves[MAX_GAME_PLIES * 6];   // last known server move list
    int my_color;                     // WHITE/BLACK, -1 = spectator
    char white[48], black[48];
    bool has_clock;
    int32_t wtime, btime;             // ms at time of last update
    uint32_t clock_stamp;             // now_ms() when received
    char status[24];                  // lichess status string
    char winner[8];
    bool wdraw, bdraw;
    bool got_full;
    char note[96];                    // transient message (chat, errors)
    uint16_t note_color;
    uint32_t note_until;
    int opp_gone_secs;                // -1 if not gone
} OnlineGame;

static void player_label(const Json *j, int p, char *out, size_t n)
{
    char name[32] = "";
    if (json_get_str(j, p, "name", name, sizeof(name)) ||
        json_get_str(j, p, "id", name, sizeof(name))) {
        long rating = (long)json_get_int(j, p, "rating", 0);
        char title[8] = "";
        json_get_str(j, p, "title", title, sizeof(title));
        if (rating)
            snprintf(out, n, "%s%s%s (%ld%s)", title, title[0] ? " " : "", name, rating,
                     json_get_bool(j, p, "provisional", false) ? "?" : "");
        else
            snprintf(out, n, "%s%s%s", title, title[0] ? " " : "", name);
    } else if (json_get(j, p, "aiLevel") >= 0) {
        snprintf(out, n, "Stockfish level %d", (int)json_get_int(j, p, "aiLevel", 0));
    } else {
        snprintf(out, n, "Anonymous");
    }
}

static bool game_running(const OnlineGame *og)
{
    return !strcmp(og->status, "started") || !strcmp(og->status, "created");
}

static void apply_state(OnlineGame *og, const Json *j, int st)
{
    static char moves[sizeof(og->moves)];
    if (!json_get_str(j, st, "moves", moves, sizeof(moves)))
        moves[0] = 0;
    if (strcmp(moves, og->moves) || og->game.ply == 0) {
        snprintf(og->moves, sizeof(og->moves), "%s", moves);
        if (!game_load_uci(&og->game, og->initial_fen, og->moves)) {
            snprintf(og->note, sizeof(og->note), "Could not replay the move list!");
            og->note_color = C_RED;
            og->note_until = now_ms() + 5000;
        }
    }
    og->wtime = (int32_t)json_get_int(j, st, "wtime", 0);
    og->btime = (int32_t)json_get_int(j, st, "btime", 0);
    og->clock_stamp = now_ms();
    json_get_str(j, st, "status", og->status, sizeof(og->status));
    og->winner[0] = 0;
    json_get_str(j, st, "winner", og->winner, sizeof(og->winner));
    og->wdraw = json_get_bool(j, st, "wdraw", false);
    og->bdraw = json_get_bool(j, st, "bdraw", false);
}

static void handle_line(OnlineGame *og, char *line)
{
    JTok *t = malloc(sizeof(JTok) * 1024);
    if (!t)
        return;
    Json j;
    if (json_parse(&j, line, strlen(line), t, 1024) < 0) {
        free(t);
        return;
    }
    char type[24] = "";
    json_get_str(&j, 0, "type", type, sizeof(type));
    if (!strcmp(type, "gameFull")) {
        if (!json_get_str(&j, 0, "initialFen", og->initial_fen, sizeof(og->initial_fen)))
            snprintf(og->initial_fen, sizeof(og->initial_fen), "startpos");
        player_label(&j, json_get(&j, 0, "white"), og->white, sizeof(og->white));
        player_label(&j, json_get(&j, 0, "black"), og->black, sizeof(og->black));
        char wid[32] = "", bid[32] = "";
        json_get_str(&j, 0, "white.id", wid, sizeof(wid));
        json_get_str(&j, 0, "black.id", bid, sizeof(bid));
        og->my_color = !strcmp(wid, li_user_id) ? WHITE : !strcmp(bid, li_user_id) ? BLACK : -1;
        og->has_clock = !json_is_null(&j, json_get(&j, 0, "clock")) ||
                        json_get(&j, 0, "daysPerTurn") >= 0;
        og->moves[0] = 0;
        og->game.ply = 0;
        apply_state(og, &j, json_get(&j, 0, "state"));
        og->got_full = true;
    } else if (!strcmp(type, "gameState")) {
        apply_state(og, &j, 0);
        og->opp_gone_secs = -1;
    } else if (!strcmp(type, "chatLine")) {
        char user[32] = "", text[64] = "";
        json_get_str(&j, 0, "username", user, sizeof(user));
        json_get_str(&j, 0, "text", text, sizeof(text));
        snprintf(og->note, sizeof(og->note), "%s: %s", user, text);
        og->note_color = C_DIM;
        og->note_until = now_ms() + 8000;
    } else if (!strcmp(type, "opponentGone")) {
        if (json_get_bool(&j, 0, "gone", false))
            og->opp_gone_secs = (int)json_get_int(&j, 0, "claimWinInSeconds", 0);
        else
            og->opp_gone_secs = -1;
    }
    free(t);
}

static void result_line(const OnlineGame *og, char *out, size_t n)
{
    const char *s = og->status;
    const char *who = !strcmp(og->winner, "white") ? "White" : !strcmp(og->winner, "black") ? "Black" : NULL;
    bool i_won = who && og->my_color >= 0 &&
                 ((og->my_color == WHITE) == !strcmp(og->winner, "white"));
    const char *reason = s;
    if (!strcmp(s, "mate")) reason = "checkmate";
    else if (!strcmp(s, "resign")) reason = "resignation";
    else if (!strcmp(s, "outoftime")) reason = "time out";
    else if (!strcmp(s, "timeout")) reason = "opponent left";
    else if (!strcmp(s, "noStart")) reason = "game not started";
    if (!strcmp(s, "aborted"))
        snprintf(out, n, "Game aborted");
    else if (who)
        snprintf(out, n, "%s by %s%s", og->my_color >= 0 ? (i_won ? "You won" : "You lost") : who,
                 reason, og->my_color >= 0 ? "" : " wins");
    else
        snprintf(out, n, "Draw (%s)", !strcmp(s, "draw") ? "agreed" : reason);
}

static int32_t clock_now(const OnlineGame *og, int color)
{
    int32_t t = color == WHITE ? og->wtime : og->btime;
    // Clocks run only once both sides have moved
    if (game_running(og) && og->game.ply >= 2 && og->game.pos.side == color)
        t -= (int32_t)(now_ms() - og->clock_stamp);
    return t;
}

static bool post(const char *path, char *err, size_t errlen)
{
    char *body = NULL;
    int status = li_api("POST", path, NULL, &body, err, errlen);
    bool ok = status == 200;
    if (status >= 0 && !ok)
        li_error_text(status, body, err, errlen);
    free(body);
    return ok;
}

void online_game(const char *game_id)
{
    static OnlineGame og;
    memset(&og, 0, sizeof(og));
    snprintf(og.id, sizeof(og.id), "%s", game_id);
    snprintf(og.initial_fen, sizeof(og.initial_fen), "startpos");
    game_init(&og.game, NULL);
    og.opp_gone_secs = -1;
    og.my_color = -1;

    char path[96];
    snprintf(path, sizeof(path), "/api/board/game/stream/%s", og.id);
    LiStream *stream = li_stream_start("GET", path, NULL, true);
    if (!stream) {
        ui_message("Error", "Out of memory.");
        return;
    }

    BoardView bv;
    bv.flipped = false;
    board_reset(&bv);
    int shown_ply = -1;
    bool redraw = true;
    uint32_t last_clock_draw = 0;
    bool flip_set = false;

    while (1) {
        char *line;
        while ((line = li_stream_pop(stream)) != NULL) {
            handle_line(&og, line);
            free(line);
            redraw = true;
        }
        if (og.got_full && !flip_set) {
            bv.flipped = og.my_color == BLACK;
            flip_set = true;
        }
        if (og.game.ply != shown_ply) {
            bv.has_last = og.game.ply > 0;
            if (bv.has_last)
                bv.last = og.game.moves[og.game.ply - 1];
            bv.sel = -1;
            shown_ply = og.game.ply;
            redraw = true;
        }
        // Event stream: other games starting, challenges arriving
        char other[16];
        li_poll_events(other, sizeof(other));

        bool running = og.got_full && game_running(&og);
        bool my_turn = running && og.my_color == og.game.pos.side;
        bool opp_offers = running && og.my_color >= 0 && (og.my_color == WHITE ? og.bdraw : og.wdraw);
        bool i_offer = running && og.my_color >= 0 && (og.my_color == WHITE ? og.wdraw : og.bdraw);

        const char *labels[5];
        int nlabels;
        if (running && og.my_color >= 0) {
            labels[0] = "Leave";
            labels[1] = og.game.ply < 2 ? "Abort" : "Resign";
            labels[2] = opp_offers ? "Accept" : (i_offer ? "~Offered" : "Draw");
            labels[3] = "Flip";
            labels[4] = opp_offers ? "Decline" : (og.opp_gone_secs == 0 ? "Claim" : NULL);
            nlabels = 5;
        } else {
            labels[0] = "Back";
            labels[1] = "Flip";
            nlabels = 2;
        }

        if (og.has_clock && running) {
            // Tenths are shown under 10 s, so refresh faster then
            int32_t t = clock_now(&og, og.game.pos.side);
            if (now_ms() - last_clock_draw > (t < 10000 ? 100u : 250u))
                redraw = true;
        }

        if (redraw) {
            InfoPanel ip;
            memset(&ip, 0, sizeof(ip));
            snprintf(ip.title, sizeof(ip.title), "lichess.org/%s", og.id);
            int top = bv.flipped ? WHITE : BLACK;
            snprintf(ip.top_name, sizeof(ip.top_name), "%s", top == WHITE ? og.white : og.black);
            snprintf(ip.bottom_name, sizeof(ip.bottom_name), "%s", top == WHITE ? og.black : og.white);
            ip.top_ms = og.has_clock ? clock_now(&og, top) : NO_CLOCK;
            ip.bottom_ms = og.has_clock ? clock_now(&og, top ^ 1) : NO_CLOCK;
            ip.top_active = running && og.game.pos.side == top;
            ip.bottom_active = running && !ip.top_active;

            if (!og.got_full) {
                const char *e = li_stream_error(stream);
                snprintf(ip.status, sizeof(ip.status), "%s", e ? e : "Loading game...");
                ip.status_color = e ? C_RED : 0;
            } else if (og.note[0] && now_ms() < og.note_until) {
                snprintf(ip.status, sizeof(ip.status), "%s", og.note);
                ip.status_color = og.note_color;
            } else if (!running) {
                result_line(&og, ip.status, sizeof(ip.status));
                ip.status_color = C_YELLOW;
            } else if (og.opp_gone_secs >= 0) {
                if (og.opp_gone_secs > 0)
                    snprintf(ip.status, sizeof(ip.status), "Opponent left. Claim win in %ds",
                             og.opp_gone_secs);
                else
                    snprintf(ip.status, sizeof(ip.status), "Opponent left. You can claim the win.");
                ip.status_color = C_YELLOW;
            } else if (opp_offers) {
                snprintf(ip.status, sizeof(ip.status), "Your opponent offers a draw");
                ip.status_color = C_YELLOW;
            } else if (li_stream_state(stream) != LS_OPEN) {
                snprintf(ip.status, sizeof(ip.status), "Reconnecting...");
                ip.status_color = C_RED;
            } else if (my_turn) {
                snprintf(ip.status, sizeof(ip.status), "%sYour move", in_check(&og.game.pos) ? "Check! " : "");
            } else if (og.my_color >= 0) {
                snprintf(ip.status, sizeof(ip.status), "Waiting for opponent...");
            }
            info_draw(&ip, &og.game);
            board_draw(&bv, &og.game.pos);
            panel_draw(labels, nlabels);
            redraw = false;
            last_clock_draw = now_ms();
        }

        ui_frame();

        Move m;
        int sel_before = bv.sel, cur_before = bv.cursor;
        bool cur_on_before = bv.cursor_on;
        if (board_input(&bv, &og.game.pos, my_turn, &m)) {
            // Show the move right away, then send it
            char uci[8];
            move_to_uci(m, uci);
            game_push(&og.game, m);
            shown_ply = -1;
            board_draw(&bv, &og.game.pos);
            gfx_present();
            char p[96], err[160];
            snprintf(p, sizeof(p), "/api/board/game/%s/move/%s", og.id, uci);
            if (!post(p, err, sizeof(err))) {
                snprintf(og.note, sizeof(og.note), "Move failed: %s", err);
                og.note_color = C_RED;
                og.note_until = now_ms() + 6000;
                game_load_uci(&og.game, og.initial_fen, og.moves); // back to server state
            }
            redraw = true;
        }
        if (bv.sel != sel_before || bv.cursor != cur_before || bv.cursor_on != cur_on_before)
            redraw = true;

        int b = panel_hit(labels, nlabels);
        if (b < 0)
            continue;
        redraw = true;
        char p[96], err[160];
        const char *label = labels[b];
        if (!strcmp(label, "Leave") || !strcmp(label, "Back")) {
            if (!running || ui_confirm("Leave game", "The game keeps running on lichess "
                                       "and your clock keeps ticking. You can come back "
                                       "from 'Ongoing games'. Leave?")) {
                li_stream_stop(stream);
                return;
            }
            continue;
        }
        if (!strcmp(label, "Flip")) {
            bv.flipped = !bv.flipped;
            continue;
        }
        p[0] = 0;
        if (!strcmp(label, "Resign")) {
            if (ui_confirm("Resign", "Resign this game?"))
                snprintf(p, sizeof(p), "/api/board/game/%s/resign", og.id);
        } else if (!strcmp(label, "Abort")) {
            if (ui_confirm("Abort", "Abort this game?"))
                snprintf(p, sizeof(p), "/api/board/game/%s/abort", og.id);
        } else if (!strcmp(label, "Draw")) {
            if (ui_confirm("Draw", "Offer a draw?"))
                snprintf(p, sizeof(p), "/api/board/game/%s/draw/yes", og.id);
        } else if (!strcmp(label, "Accept")) {
            snprintf(p, sizeof(p), "/api/board/game/%s/draw/yes", og.id);
        } else if (!strcmp(label, "Decline")) {
            snprintf(p, sizeof(p), "/api/board/game/%s/draw/no", og.id);
        } else if (!strcmp(label, "Claim")) {
            snprintf(p, sizeof(p), "/api/board/game/%s/claim-victory", og.id);
        }
        if (p[0] && !post(p, err, sizeof(err))) {
            snprintf(og.note, sizeof(og.note), "%s", err);
            og.note_color = C_RED;
            og.note_until = now_ms() + 6000;
        }
    }
}
