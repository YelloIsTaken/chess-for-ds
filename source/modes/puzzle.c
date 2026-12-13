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

// --- Puzzle source ----------------------------------------------------------------
// /api/puzzle/next keeps serving the same puzzle until a result is recorded, so
// puzzles are fetched in batches (GET /api/puzzle/batch/mix) and every result
// is sent back (POST /api/puzzle/batch/mix, needs the puzzle:write scope).
// Recently seen ids are also kept on the SD card so nothing repeats even when
// results can't be sent.

#define QUEUE_MAX 12
#define SEEN_MAX 300
#define SEEN_FILE "/chessds/puzzles_seen.txt"

static char *queue[QUEUE_MAX];  // raw JSON of each queued {"game":..,"puzzle":..}
static int queue_len;
static char seen[SEEN_MAX][16];
static int seen_len, seen_pos;
static bool seen_loaded;
static bool can_report = true;  // false once lichess refused a result (no scope)

static void seen_load(void)
{
    if (seen_loaded)
        return;
    seen_loaded = true;
    size_t len = 0;
    char *data = file_read_all(SEEN_FILE, &len);
    if (!data)
        return;
    char *save = NULL;
    for (char *id = strtok_r(data, "\r\n", &save); id; id = strtok_r(NULL, "\r\n", &save)) {
        snprintf(seen[seen_pos], sizeof(seen[0]), "%s", id);
        seen_pos = (seen_pos + 1) % SEEN_MAX;
        if (seen_len < SEEN_MAX)
            seen_len++;
    }
    free(data);
}

static bool seen_has(const char *id)
{
    for (int i = 0; i < seen_len; i++)
        if (!strcmp(seen[i], id))
            return true;
    return false;
}

static void seen_add(const char *id)
{
    if (!id[0] || seen_has(id))
        return;
    snprintf(seen[seen_pos], sizeof(seen[0]), "%s", id);
    seen_pos = (seen_pos + 1) % SEEN_MAX;
    if (seen_len < SEEN_MAX)
        seen_len++;
    // Oldest first, so the ring order survives a reload
    char *out = malloc((size_t)seen_len * sizeof(seen[0]) + 1);
    if (!out)
        return;
    size_t n = 0;
    for (int i = 0; i < seen_len; i++) {
        int k = (seen_pos - seen_len + i + SEEN_MAX) % SEEN_MAX;
        n += (size_t)sprintf(out + n, "%s\n", seen[k]);
    }
    file_write_all(SEEN_FILE, out, n);
    free(out);
}

// Queues the puzzles of a batch response that haven't been seen yet.
static void queue_batch(const char *body)
{
    if (!body)
        return;
    JTok *t = malloc(sizeof(JTok) * 6000);
    Json j;
    if (!t || json_parse(&j, body, strlen(body), t, 6000) < 0) {
        free(t);
        return;
    }
    int arr = json_get(&j, 0, "puzzles");
    for (int i = 0; arr >= 0 && i < j.t[arr].size && queue_len < QUEUE_MAX; i++) {
        int el = json_child(&j, arr, i);
        char id[16];
        if (!json_get_str(&j, el, "puzzle.id", id, sizeof(id)) || seen_has(id))
            continue;
        bool dup = false;
        for (int q = 0; q < queue_len; q++)
            if (strstr(queue[q], id))
                dup = true;
        if (dup)
            continue;
        int len = j.t[el].end - j.t[el].start;
        char *raw = malloc((size_t)len + 1);
        if (!raw)
            break;
        memcpy(raw, body + j.t[el].start, (size_t)len);
        raw[len] = 0;
        queue[queue_len++] = raw;
    }
    free(t);
}

static void report_result(const char *id, bool win)
{
    seen_add(id);
    if (!can_report || !id[0])
        return;
    char json[96], err[100];
    snprintf(json, sizeof(json), "{\"solutions\":[{\"id\":\"%s\",\"win\":%s,\"rated\":true}]}",
             id, win ? "true" : "false");
    char *body = NULL;
    int st = li_api_ct("POST", "/api/puzzle/batch/mix?nb=8", "application/json", json, &body,
                       err, sizeof(err));
    if (st == 200)
        queue_batch(body); // the reply carries fresh puzzles
    else if (st == 401 || st == 403)
        can_report = false;
    free(body);
}

static bool parse_puzzle(Puzzle *pz, const char *src, char *err, size_t errlen)
{
    bool ok = false;
    JTok *t = malloc(sizeof(JTok) * 1024);
    Json j;
    static char pgn[4096];
    if (!t || !src || json_parse(&j, src, strlen(src), t, 1024) < 0) {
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
    return ok;
}

static bool load_puzzle(Puzzle *pz, bool daily, char *err, size_t errlen)
{
    seen_load();
    char *body = NULL;
    if (!daily && queue_len == 0) {
        int st = li_api("GET", "/api/puzzle/batch/mix?nb=8", NULL, &body, err, errlen);
        if (st == 200)
            queue_batch(body);
        free(body);
        body = NULL;
    }
    if (!daily && queue_len > 0) {
        char *raw = queue[0];
        memmove(queue, queue + 1, (size_t)(--queue_len) * sizeof(queue[0]));
        bool ok = parse_puzzle(pz, raw, err, errlen);
        free(raw);
        return ok;
    }
    int st = li_api("GET", daily ? "/api/puzzle/daily" : "/api/puzzle/next", NULL, &body, err, errlen);
    if (st != 200) {
        if (st >= 0)
            li_error_text(st, body, err, errlen);
        free(body);
        return false;
    }
    bool ok = parse_puzzle(pz, body, err, errlen);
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
    bool failed = false, reported = false;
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
                if (pz.step >= pz.nsol || mate) {
                    state = SOLVED;
                    if (!reported)
                        report_result(pz.id, !failed);
                    reported = true;
                }
                else
                    reply_at = now_ms() + 500;
            } else {
                state = WRONG;
                failed = true;
                wrong_until = now_ms() + 1200;
            }
            redraw = true;
        }
        if (bv.sel != sel_before || bv.cursor != cur_before || bv.cursor_on != cur_on_before)
            redraw = true;

        switch (panel_hit(labels, 5)) {
            case 0:
                if (!reported) {
                    if (failed)
                        report_result(pz.id, false);
                    else
                        seen_add(pz.id); // skipped
                }
                return;
            case 1:
                if (state == PLAYING && !reply_at && pz.step < pz.nsol) {
                    failed = true; // a hinted puzzle doesn't count as solved
                    // First tap shows the piece, second the destination
                    if (bv.hint_from == pz.solution[pz.step].from)
                        bv.hint_to = pz.solution[pz.step].to;
                    else
                        bv.hint_from = pz.solution[pz.step].from;
                }
                redraw = true;
                break;
            case 2:
                if (state != PLAYING || reply_at)
                    break;
                if (!reported)
                    report_result(pz.id, false);
                reported = true;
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
                if (!reported) {
                    if (failed)
                        report_result(pz.id, false);
                    else
                        seen_add(pz.id);
                }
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
                failed = reported = false;
                reply_at = 0;
                redraw = true;
                break;
        }
    }
}
