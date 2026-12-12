// Offline play: against the built-in engine, or two players on one console.
#include <nds.h>
#include <stdio.h>
#include <string.h>

#include "chess/engine.h"
#include "config.h"
#include "modes.h"
#include "platform.h"
#include "ui/ui.h"

// --- Engine thread ------------------------------------------------------------------

static struct {
    Game game;          // copy of the position to search
    EngineParams params;
    EngineResult result;
    volatile bool busy;
    volatile bool done;
    volatile bool abort;
    bool ok;
} eng;

static void engine_yield(void)
{
    cothread_yield();
}

static int engine_thread(void *arg)
{
    (void)arg;
    eng.ok = engine_search(&eng.game, &eng.params, &eng.result);
    eng.done = true;
    eng.busy = false;
    return 0;
}

static bool engine_start(const Game *g, int level)
{
    if (eng.busy)
        return false;
    eng.game = *g;
    eng.params.level = level;
    eng.params.now_ms = now_ms;
    eng.params.yield = engine_yield;
    eng.params.abort = &eng.abort;
    eng.params.seed = random_u32();
    eng.abort = false;
    eng.done = false;
    eng.busy = true;
    if (cothread_create(engine_thread, NULL, 160 * 1024, COTHREAD_DETACHED) < 0) {
        eng.busy = false;
        return false;
    }
    return true;
}

static void engine_stop(void)
{
    eng.abort = true;
    while (eng.busy)
        frame_wait();
    eng.done = false;
}

// --- Shared drawing ----------------------------------------------------------------------

static void set_last(BoardView *bv, const Game *g)
{
    bv->has_last = g->ply > 0;
    if (g->ply > 0)
        bv->last = g->moves[g->ply - 1];
    bv->hint_from = bv->hint_to = -1;
    bv->sel = -1;
}

static void result_text(const Game *g, GameStatus st, char *out, size_t n)
{
    if (st == STATUS_CHECKMATE)
        snprintf(out, n, "Checkmate - %s wins", g->pos.side == WHITE ? "Black" : "White");
    else
        snprintf(out, n, "%s", status_text(st));
}

// --- vs CPU ------------------------------------------------------------------------------

static bool cpu_setup(int *user_color)
{
    int sel = 2;
    while (1) {
        char l1[48], l2[32];
        snprintf(l1, sizeof(l1), "Level: %s", engine_level_name(cfg.cpu_level));
        static const char *colors[] = { "White", "Black", "Random" };
        snprintf(l2, sizeof(l2), "You play: %s", colors[cfg.cpu_color]);
        const char *items[] = { l1, l2, "Start game", "Back" };

        gfx_clear(SCR_TOP, C_BG);
        gfx_text_center(SCR_TOP, &font_big, 128, 50, C_TEXT, "vs Computer");
        gfx_text_wrap(SCR_TOP, &font_small, 16, 100, 224, C_DIM,
                      "Tap Level / Color to change them. Levels 1-4 make deliberate "
                      "mistakes; 5-8 think longer and play their best.");

        int r = ui_menu("Play vs Computer", items, 4, sel, NULL, NULL);
        if (r < 0 || r == 3)
            return false;
        sel = r;
        if (r == 0)
            cfg.cpu_level = cfg.cpu_level % ENGINE_LEVELS + 1;
        else if (r == 1)
            cfg.cpu_color = (cfg.cpu_color + 1) % 3;
        else {
            settings_save();
            *user_color = cfg.cpu_color == 2 ? (int)(random_u32() & 1) : cfg.cpu_color;
            return true;
        }
    }
}

void play_vs_cpu(void)
{
    int user;
    if (!cpu_setup(&user))
        return;

    static Game g;
    game_init(&g, NULL);
    engine_init();
    engine_new_game();
    BoardView bv;
    bv.flipped = user == BLACK;
    board_reset(&bv);

    bool hint_pending = false;
    bool redraw = true;
    char engine_info[64] = "";
    const char *labels[] = { "Quit", "Undo", "Flip", "Hint" };

    while (1) {
        GameStatus st = game_status(&g);
        bool over = st != STATUS_PLAYING;

        if (!over && g.pos.side != user && !eng.busy && !eng.done) {
            engine_start(&g, cfg.cpu_level);
            redraw = true;
        }
        if (eng.done) {
            eng.done = false;
            if (hint_pending) {
                hint_pending = false;
                if (eng.ok) {
                    bv.hint_from = eng.result.best.from;
                    bv.hint_to = eng.result.best.to;
                }
            } else if (eng.ok && g.pos.side != user) {
                char san[12];
                move_to_san(&g.pos, eng.result.best, san);
                snprintf(engine_info, sizeof(engine_info), "CPU: %s  (depth %d, %luk nodes)",
                         san, eng.result.depth, (unsigned long)(eng.result.nodes / 1000));
                game_push(&g, eng.result.best);
                set_last(&bv, &g);
            }
            redraw = true;
        }

        if (redraw) {
            InfoPanel ip;
            memset(&ip, 0, sizeof(ip));
            snprintf(ip.title, sizeof(ip.title), "vs Computer - level %d", cfg.cpu_level);
            char cpu_name[32];
            snprintf(cpu_name, sizeof(cpu_name), "Computer (L%d)", cfg.cpu_level);
            bool top_is_white = bv.flipped;
            snprintf(ip.top_name, sizeof(ip.top_name), "%s", (top_is_white ? WHITE : BLACK) == user ? "You" : cpu_name);
            snprintf(ip.bottom_name, sizeof(ip.bottom_name), "%s", (top_is_white ? BLACK : WHITE) == user ? "You" : cpu_name);
            ip.top_ms = ip.bottom_ms = NO_CLOCK;
            ip.top_active = !over && g.pos.side == (top_is_white ? WHITE : BLACK);
            ip.bottom_active = !over && !ip.top_active;
            if (over) {
                result_text(&g, st, ip.status, sizeof(ip.status));
                ip.status_color = C_YELLOW;
            } else if (g.pos.side != user) {
                snprintf(ip.status, sizeof(ip.status), "Computer is thinking...");
            } else if (hint_pending) {
                snprintf(ip.status, sizeof(ip.status), "Looking for a hint...");
            } else if (in_check(&g.pos)) {
                snprintf(ip.status, sizeof(ip.status), "Check! Your move");
            } else {
                snprintf(ip.status, sizeof(ip.status), "%s", engine_info[0] ? engine_info : "Your move");
            }
            info_draw(&ip, &g);
            board_draw(&bv, &g.pos);
            labels[1] = g.ply > 0 ? "Undo" : "~Undo";
            labels[3] = (!over && g.pos.side == user && !eng.busy) ? "Hint" : "~Hint";
            panel_draw(labels, 4);
            redraw = false;
        }

        ui_frame();

        Move m;
        bool my_turn = !over && g.pos.side == user && !eng.busy;
        int sel_before = bv.sel, cur_before = bv.cursor;
        bool cur_on_before = bv.cursor_on;
        if (board_input(&bv, &g.pos, my_turn, &m)) {
            game_push(&g, m);
            set_last(&bv, &g);
            redraw = true;
        }
        if (bv.sel != sel_before || bv.cursor != cur_before || bv.cursor_on != cur_on_before)
            redraw = true;

        int b = panel_hit(labels, 4);
        if (b == 0) {
            if (g.ply == 0 || over || ui_confirm("Quit", "Leave this game?")) {
                engine_stop();
                return;
            }
            redraw = true;
        } else if (b == 1) {
            engine_stop();
            hint_pending = false;
            game_pop(&g);
            while (g.ply > 0 && g.pos.side != user)
                game_pop(&g);
            set_last(&bv, &g);
            redraw = true;
        } else if (b == 2) {
            bv.flipped = !bv.flipped;
            redraw = true;
        } else if (b == 3) {
            hint_pending = true;
            engine_start(&g, 6);
            redraw = true;
        }
    }
}

// --- Two players -----------------------------------------------------------------------------

void play_local(void)
{
    static Game g;
    game_init(&g, NULL);
    BoardView bv;
    bv.flipped = false;
    board_reset(&bv);
    bool auto_flip = false;
    bool redraw = true;
    const char *labels[] = { "Quit", "Undo", "Flip", "Auto" };

    while (1) {
        GameStatus st = game_status(&g);
        bool over = st != STATUS_PLAYING;
        if (redraw) {
            InfoPanel ip;
            memset(&ip, 0, sizeof(ip));
            snprintf(ip.title, sizeof(ip.title), "Two players%s", auto_flip ? " - auto flip" : "");
            snprintf(ip.top_name, sizeof(ip.top_name), "%s", bv.flipped ? "White" : "Black");
            snprintf(ip.bottom_name, sizeof(ip.bottom_name), "%s", bv.flipped ? "Black" : "White");
            ip.top_ms = ip.bottom_ms = NO_CLOCK;
            int top_color = bv.flipped ? WHITE : BLACK;
            ip.top_active = !over && g.pos.side == top_color;
            ip.bottom_active = !over && !ip.top_active;
            if (over) {
                result_text(&g, st, ip.status, sizeof(ip.status));
                ip.status_color = C_YELLOW;
            } else {
                snprintf(ip.status, sizeof(ip.status), "%s%s to move", in_check(&g.pos) ? "Check! " : "",
                         g.pos.side == WHITE ? "White" : "Black");
            }
            info_draw(&ip, &g);
            board_draw(&bv, &g.pos);
            labels[1] = g.ply > 0 ? "Undo" : "~Undo";
            labels[3] = auto_flip ? "Auto:on" : "Auto:off";
            panel_draw(labels, 4);
            redraw = false;
        }

        ui_frame();

        Move m;
        int sel_before = bv.sel, cur_before = bv.cursor;
        bool cur_on_before = bv.cursor_on;
        if (board_input(&bv, &g.pos, !over, &m)) {
            game_push(&g, m);
            set_last(&bv, &g);
            if (auto_flip)
                bv.flipped = g.pos.side == BLACK;
            redraw = true;
        }
        if (bv.sel != sel_before || bv.cursor != cur_before || bv.cursor_on != cur_on_before)
            redraw = true;

        switch (panel_hit(labels, 4)) {
            case 0:
                if (g.ply == 0 || over || ui_confirm("Quit", "Leave this game?"))
                    return;
                redraw = true;
                break;
            case 1:
                game_pop(&g);
                set_last(&bv, &g);
                if (auto_flip)
                    bv.flipped = g.pos.side == BLACK;
                redraw = true;
                break;
            case 2:
                bv.flipped = !bv.flipped;
                redraw = true;
                break;
            case 3:
                auto_flip = !auto_flip;
                if (auto_flip)
                    bv.flipped = g.pos.side == BLACK;
                redraw = true;
                break;
        }
    }
}
