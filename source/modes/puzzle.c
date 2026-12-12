// lichess puzzles: the daily puzzle or a stream of new ones.
#include <nds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lichess/lichess.h"
#include "modes.h"
#include "platform.h"
#include "ui/ui.h"

#define MAX_SOLUTION 32

typedef struct {
    char id[16];
    int rating;
    char themes[96];
    Game game;
    int start_ply;              // ply where the puzzle starts
    Move solution[MAX_SOLUTION];
    int nsol;
    int step;                   // next solution index
    int player;                 // color the user plays
} Puzzle;

static bool load_puzzle(Puzzle *pz, bool daily, char *err, size_t errlen)
{
    char *body = NULL;
    int st = li_api("GET", daily ? "/api/puzzle/daily" : "/api/puzzle/next", NULL, &body, err, errlen);
    if (st != 200) {
        if (st >= 0)
            li_error_text(st, body, err, errlen);
        free(body);
        return false;
    }
    bool ok = false;
    JTok *t = malloc(sizeof(JTok) * 1024);
    Json j;
    static char pgn[4096];
    if (!t || !body || json_parse(&j, body, strlen(body), t, 1024) < 0) {
        snprintf(err, errlen, "Could not read the puzzle.");
        goto done;
    }
    memset(pz, 0, sizeof(*pz));
    json_get_str(&j, 0, "puzzle.id", pz->id, sizeof(pz->id));
    pz->rating = (int)json_get_int(&j, 0, "puzzle.rating", 0);
    int themes = json_get(&j, 0, "puzzle.themes");
    for (int i = 0; themes >= 0 && i < j.t[themes].size && i < 3; i++) {
        char th[32];
        json_str(&j, json_child(&j, themes, i), th, sizeof(th));
        size_t l = strlen(pz->themes);
        snprintf(pz->themes + l, sizeof(pz->themes) - l, "%s%s", l ? ", " : "", th);
    }
    if (!json_get_str(&j, 0, "game.pgn", pgn, sizeof(pgn))) {
        snprintf(err, errlen, "Puzzle has no moves.");
        goto done;
    }

    // Replay the game's SAN moves
    game_init(&pz->game, NULL);
    char *save = NULL;
    for (char *tok = strtok_r(pgn, " ", &save); tok; tok = strtok_r(NULL, " ", &save)) {
        if (strchr(tok, '.')) // tolerate "1." move numbers
            continue;
        Move m;
        if (!move_from_san(&pz->game.pos, tok, &m) || !game_push(&pz->game, m)) {
            snprintf(err, errlen, "Bad move in puzzle: %s", tok);
            goto done;
        }
    }
    if (pz->game.ply == 0) {
        snprintf(err, errlen, "Puzzle has no moves.");
        goto done;
    }
    pz->start_ply = pz->game.ply;
    pz->player = pz->game.pos.side;

    // Solution (UCI), validated by replaying it
    int sol = json_get(&j, 0, "puzzle.solution");
    static Game tmp;
    tmp = pz->game;
    for (int i = 0; sol >= 0 && i < j.t[sol].size && i < MAX_SOLUTION; i++) {
        char uci[8];
        json_str(&j, json_child(&j, sol, i), uci, sizeof(uci));
        Move m;
        if (!move_from_uci(&tmp.pos, uci, &m) || !game_push(&tmp, m)) {
            snprintf(err, errlen, "Bad solution move: %s", uci);
            goto done;
        }
        pz->solution[pz->nsol++] = m;
    }
    ok = pz->nsol > 0;
    if (!ok)
        snprintf(err, errlen, "Puzzle has no solution.");
done:
    free(t);
    free(body);
    return ok;
}

void puzzle_mode(bool daily)
{
    static Puzzle pz;
    char err[200];
    ui_status("Puzzle", "Loading puzzle...");
    if (!load_puzzle(&pz, daily, err, sizeof(err))) {
        ui_message("Puzzle", err);
        return;
    }

    BoardView bv;
    bv.flipped = pz.player == BLACK;
    board_reset(&bv);
    bv.has_last = true;
    bv.last = pz.game.moves[pz.game.ply - 1];

    enum { PLAYING, WRONG, SOLVED, SHOWN } state = PLAYING;
    uint32_t reply_at = 0;      // when to play the opponent's reply
    uint32_t wrong_until = 0;
    bool redraw = true;
    const char *labels[] = { "Back", "Hint", "Show", "Flip", "Next" };

    while (1) {
        uint32_t now = now_ms();
        if (reply_at && now >= reply_at) {
            reply_at = 0;
            if (pz.step < pz.nsol) {
                game_push(&pz.game, pz.solution[pz.step++]);
                bv.has_last = true;
                bv.last = pz.game.moves[pz.game.ply - 1];
                if (state == SHOWN && pz.step < pz.nsol)
                    reply_at = now + 700;
            }
            redraw = true;
        }
        if (state == WRONG && now >= wrong_until) {
            // Take back the wrong move
            game_pop(&pz.game);
            bv.has_last = pz.game.ply > 0;
            if (bv.has_last)
                bv.last = pz.game.moves[pz.game.ply - 1];
            state = PLAYING;
            redraw = true;
        }

        if (redraw) {
            InfoPanel ip;
            memset(&ip, 0, sizeof(ip));
            snprintf(ip.title, sizeof(ip.title), "%s puzzle #%s", daily ? "Daily" : "lichess", pz.id);
            snprintf(ip.top_name, sizeof(ip.top_name), "Rating %d", pz.rating);
            snprintf(ip.bottom_name, sizeof(ip.bottom_name), "%s", pz.themes);
            ip.top_ms = ip.bottom_ms = NO_CLOCK;
            switch (state) {
                case PLAYING:
                    snprintf(ip.status, sizeof(ip.status), "Find the best move for %s!",
                             pz.player == WHITE ? "white" : "black");
                    break;
                case WRONG:
                    snprintf(ip.status, sizeof(ip.status), "That's not the move. Try again.");
                    ip.status_color = C_RED;
                    break;
                case SOLVED:
                    snprintf(ip.status, sizeof(ip.status), "Solved! Tap Next for another puzzle.");
                    ip.status_color = C_ACCENT_HI;
                    break;
                case SHOWN:
                    snprintf(ip.status, sizeof(ip.status), "Solution shown.");
                    ip.status_color = C_YELLOW;
                    break;
            }
            info_draw(&ip, &pz.game);
            board_draw(&bv, &pz.game.pos);
            labels[1] = state == PLAYING && !reply_at ? "Hint" : "~Hint";
            labels[2] = state == PLAYING && !reply_at ? "Show" : "~Show";
            panel_draw(labels, 5);
            redraw = false;
        }

        ui_frame();

        Move m;
        bool can_move = state == PLAYING && !reply_at && pz.game.pos.side == pz.player &&
                        pz.step < pz.nsol;
        int sel_before = bv.sel, cur_before = bv.cursor;
        bool cur_on_before = bv.cursor_on;
        if (board_input(&bv, &pz.game.pos, can_move, &m)) {
            Move want = pz.solution[pz.step];
            game_push(&pz.game, m);
            bv.has_last = true;
            bv.last = m;
            bv.hint_from = bv.hint_to = -1;
            // lichess accepts any mating move as correct
            bool mate = game_status(&pz.game) == STATUS_CHECKMATE;
            if (move_eq(m, want) || mate) {
                pz.step++;
                if (pz.step >= pz.nsol || mate)
                    state = SOLVED;
                else
                    reply_at = now_ms() + 500;
            } else {
                state = WRONG;
                wrong_until = now_ms() + 1200;
            }
            redraw = true;
        }
        if (bv.sel != sel_before || bv.cursor != cur_before || bv.cursor_on != cur_on_before)
            redraw = true;

        switch (panel_hit(labels, 5)) {
            case 0:
                return;
            case 1:
                if (pz.step < pz.nsol) {
                    // First tap shows the piece, second the destination
                    if (bv.hint_from == pz.solution[pz.step].from)
                        bv.hint_to = pz.solution[pz.step].to;
                    else
                        bv.hint_from = pz.solution[pz.step].from;
                }
                redraw = true;
                break;
            case 2:
                state = SHOWN;
                reply_at = now_ms() + 100;
                bv.hint_from = bv.hint_to = -1;
                redraw = true;
                break;
            case 3:
                bv.flipped = !bv.flipped;
                redraw = true;
                break;
            case 4:
                ui_status("Puzzle", "Loading puzzle...");
                if (!load_puzzle(&pz, false, err, sizeof(err))) {
                    ui_message("Puzzle", err);
                    return;
                }
                daily = false;
                bv.flipped = pz.player == BLACK;
                board_reset(&bv);
                bv.has_last = true;
                bv.last = pz.game.moves[pz.game.ply - 1];
                state = PLAYING;
                reply_at = 0;
                redraw = true;
                break;
        }
    }
}
