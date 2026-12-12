#include "ui.h"

#include <nds.h>
#include <stdio.h>
#include <string.h>

#include "platform.h"

Input input;
static bool pen_was_down;

void input_update(void)
{
    scanKeys();
    input.down = keysDown();
    input.held = keysHeld();
    input.repeat = keysDownRepeat();
    input.tap = false;
    bool pen = input.held & KEY_TOUCH;
    if (pen && !pen_was_down) {
        touchPosition t;
        touchRead(&t);
        input.tap = true;
        input.tx = t.px;
        input.ty = t.py;
    }
    pen_was_down = pen;
}

void ui_frame(void)
{
    frame_wait();
    gfx_present();
    input_update();
}

static bool hit(int x, int y, int w, int h)
{
    return input.tap && input.tx >= x && input.tx < x + w && input.ty >= y && input.ty < y + h;
}

void ui_title(int scr, const char *title)
{
    gfx_rect(scr, 0, 0, SCREEN_W, 20, C_PANEL);
    gfx_rect(scr, 0, 20, SCREEN_W, 1, C_ACCENT);
    gfx_text_center(scr, &font_bold, SCREEN_W / 2, 3, C_TEXT, title);
}

static void button(int scr, int x, int y, int w, int h, const char *label, bool focus, bool enabled)
{
    gfx_rect(scr, x, y, w, h, focus ? C_ACCENT : C_PANEL);
    gfx_frame(scr, x, y, w, h, focus ? C_ACCENT_HI : C_PANEL_HI);
    gfx_text_center(scr, &font_bold, x + w / 2, y + (h - font_bold.h) / 2,
                    enabled ? C_TEXT : C_DIM, label);
}

// --- Menu -----------------------------------------------------------------------------

#define MENU_ROWS 5
#define MENU_Y 26
#define MENU_ROW_H 32

int ui_menu(const char *title, const char *const *items, int n, int sel,
            UiPollFn poll, void *ctx)
{
    if (sel < 0 || sel >= n)
        sel = 0;
    int scroll = 0;
    bool redraw = true;

    while (1) {
        if (sel < scroll)
            scroll = sel;
        if (sel >= scroll + MENU_ROWS)
            scroll = sel - MENU_ROWS + 1;

        if (redraw) {
            gfx_clear(SCR_BOTTOM, C_BG);
            ui_title(SCR_BOTTOM, title);
            for (int i = 0; i < MENU_ROWS && scroll + i < n; i++) {
                const char *label = items[scroll + i];
                bool enabled = label[0] != '~';
                button(SCR_BOTTOM, 16, MENU_Y + i * MENU_ROW_H, 224, MENU_ROW_H - 4,
                       enabled ? label : label + 1, scroll + i == sel, enabled);
            }
            if (scroll > 0)
                gfx_text(SCR_BOTTOM, &font_bold, 244, MENU_Y, C_DIM, "^");
            if (scroll + MENU_ROWS < n)
                gfx_text(SCR_BOTTOM, &font_bold, 244, MENU_Y + (MENU_ROWS - 1) * MENU_ROW_H + 8,
                         C_DIM, "v");
            redraw = false;
        }

        ui_frame();

        if (poll) {
            int r = poll(ctx);
            if (r != UI_CONTINUE)
                return r;
        }

        if (input.repeat & KEY_DOWN) {
            sel = (sel + 1) % n;
            redraw = true;
        }
        if (input.repeat & KEY_UP) {
            sel = (sel + n - 1) % n;
            redraw = true;
        }
        if ((input.down & KEY_A) && items[sel][0] != '~')
            return sel;
        if (input.down & KEY_B)
            return -1;
        if (input.tap) {
            for (int i = 0; i < MENU_ROWS && scroll + i < n; i++) {
                if (hit(16, MENU_Y + i * MENU_ROW_H, 224, MENU_ROW_H - 4) &&
                    items[scroll + i][0] != '~')
                    return scroll + i;
            }
            if (hit(232, MENU_Y, 24, 40) && scroll > 0) {
                sel = scroll - 1;
                redraw = true;
            }
            if (hit(232, MENU_Y + (MENU_ROWS - 1) * MENU_ROW_H, 24, 40) && scroll + MENU_ROWS < n) {
                sel = scroll + MENU_ROWS;
                redraw = true;
            }
        }
    }
}

// --- Dialogs -------------------------------------------------------------------------

static void dialog_body(const char *title, const char *msg)
{
    gfx_clear(SCR_BOTTOM, C_BG);
    ui_title(SCR_BOTTOM, title);
    gfx_text_wrap(SCR_BOTTOM, &font_small, 10, 30, 236, C_TEXT, msg);
}

void ui_status(const char *title, const char *msg)
{
    dialog_body(title, msg);
    gfx_present();
}

void ui_message(const char *title, const char *msg)
{
    dialog_body(title, msg);
    button(SCR_BOTTOM, 78, 152, 100, 32, "OK", true, true);
    while (1) {
        ui_frame();
        if ((input.down & (KEY_A | KEY_B | KEY_START)) || hit(78, 152, 100, 32))
            return;
    }
}

bool ui_confirm(const char *title, const char *msg)
{
    int sel = 1;
    while (1) {
        dialog_body(title, msg);
        button(SCR_BOTTOM, 20, 152, 100, 32, "Yes", sel == 0, true);
        button(SCR_BOTTOM, 136, 152, 100, 32, "No", sel == 1, true);
        ui_frame();
        if (input.down & (KEY_LEFT | KEY_RIGHT))
            sel ^= 1;
        if (input.down & KEY_A)
            return sel == 0;
        if (input.down & KEY_B)
            return false;
        if (hit(20, 152, 100, 32))
            return true;
        if (hit(136, 152, 100, 32))
            return false;
    }
}

// --- Keyboard ----------------------------------------------------------------------------

static const char *const KB_ROWS[2][4] = {
    { "1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm_.@" },
    { "1234567890", "QWERTYUIOP", "ASDFGHJKL-", "ZXCVBNM_.@" },
};
#define KB_X 3
#define KB_Y 58
#define KB_KEY 25

bool ui_keyboard(const char *title, char *buf, int maxlen)
{
    int shift = 0;
    int cx = 0, cy = 0; // keypad cursor (row 4 = special keys)
    int len = (int)strlen(buf);

    while (1) {
        gfx_clear(SCR_BOTTOM, C_BG);
        ui_title(SCR_BOTTOM, title);
        gfx_rect(SCR_BOTTOM, 8, 28, 240, 22, C_WHITE);
        gfx_text_clip(SCR_BOTTOM, &font_bold, 12, 32, 232, C_BLACK, buf);
        int cur_x = 12 + gfx_text_w(&font_bold, buf);
        if (cur_x < 246)
            gfx_rect(SCR_BOTTOM, cur_x, 31, 1, 16, C_BLACK);

        for (int r = 0; r < 4; r++) {
            for (int c = 0; c < 10; c++) {
                char label[2] = { KB_ROWS[shift][r][c], 0 };
                bool focus = cy == r && cx == c;
                button(SCR_BOTTOM, KB_X + c * KB_KEY, KB_Y + r * KB_KEY, KB_KEY - 1, KB_KEY - 1,
                       label, focus, true);
            }
        }
        int sy = KB_Y + 4 * KB_KEY + 2;
        button(SCR_BOTTOM, 3, sy, 60, 28, "Shift", cy == 4 && cx == 0, true);
        button(SCR_BOTTOM, 66, sy, 60, 28, "Del", cy == 4 && cx == 1, true);
        button(SCR_BOTTOM, 129, sy, 60, 28, "Cancel", cy == 4 && cx == 2, true);
        button(SCR_BOTTOM, 192, sy, 60, 28, "OK", cy == 4 && cx == 3, true);

        ui_frame();

        int action = -1; // 0..39 = key, 100+ = special
        if (input.repeat & KEY_RIGHT) cx = (cx + 1) % (cy == 4 ? 4 : 10);
        if (input.repeat & KEY_LEFT) cx = (cx + (cy == 4 ? 3 : 9)) % (cy == 4 ? 4 : 10);
        if (input.repeat & KEY_DOWN) { cy = (cy + 1) % 5; if (cy == 4) cx = cx * 4 / 10; }
        if (input.repeat & KEY_UP) { cy = (cy + 4) % 5; if (cy == 3) cx = cx * 10 / 4; }
        if (input.down & KEY_A)
            action = cy == 4 ? 100 + cx : cy * 10 + cx;
        if (input.down & KEY_B)
            action = 101;
        if (input.down & KEY_START)
            action = 103;
        if (input.down & (KEY_L | KEY_R))
            action = 100;
        if (input.tap) {
            for (int r = 0; r < 4; r++)
                for (int c = 0; c < 10; c++)
                    if (hit(KB_X + c * KB_KEY, KB_Y + r * KB_KEY, KB_KEY - 1, KB_KEY - 1))
                        action = r * 10 + c;
            for (int i = 0; i < 4; i++)
                if (hit(3 + i * 63, sy, 60, 28))
                    action = 100 + i;
        }

        if (action >= 0 && action < 40) {
            if (len < maxlen - 1) {
                buf[len++] = KB_ROWS[shift][action / 10][action % 10];
                buf[len] = 0;
            }
        } else if (action == 100) {
            shift ^= 1;
        } else if (action == 101) {
            if (len > 0)
                buf[--len] = 0;
        } else if (action == 102) {
            return false;
        } else if (action == 103) {
            return true;
        }
    }
}

// --- Side panel ----------------------------------------------------------------------------

static void panel_geom(int n, int i, int *y, int *h)
{
    int bh = n > 0 ? (SCREEN_H - 4) / n : 0;
    if (bh > 40)
        bh = 40;
    *y = 2 + i * bh;
    *h = bh - 3;
}

void panel_draw(const char *const *labels, int n)
{
    gfx_rect(SCR_BOTTOM, PANEL_X, 0, PANEL_W, SCREEN_H, C_BG);
    for (int i = 0; i < n; i++) {
        if (!labels[i])
            continue;
        int y, h;
        panel_geom(n, i, &y, &h);
        bool enabled = labels[i][0] != '~';
        button(SCR_BOTTOM, PANEL_X + 3, y, PANEL_W - 5, h, enabled ? labels[i] : labels[i] + 1,
               false, enabled);
    }
}

int panel_hit(const char *const *labels, int n)
{
    static const uint32_t keys[4] = { KEY_START, KEY_X, KEY_Y, KEY_SELECT };
    for (int i = 0; i < n && i < 4; i++)
        if ((input.down & keys[i]) && labels[i] && labels[i][0] != '~')
            return i;
    if (!input.tap)
        return -1;
    for (int i = 0; i < n; i++) {
        if (!labels[i] || labels[i][0] == '~')
            continue;
        int y, h;
        panel_geom(n, i, &y, &h);
        if (hit(PANEL_X + 3, y, PANEL_W - 5, h))
            return i;
    }
    return -1;
}

// --- Board ------------------------------------------------------------------------------------

void board_reset(BoardView *bv)
{
    bool flipped = bv->flipped;
    memset(bv, 0, sizeof(*bv));
    bv->flipped = flipped;
    bv->sel = -1;
    bv->hint_from = bv->hint_to = -1;
    bv->cursor = SQ(4, 1);
}

static void sq_to_xy(const BoardView *bv, int sq, int *x, int *y)
{
    int f = FILE_OF(sq), r = RANK_OF(sq);
    if (bv->flipped) {
        f = 7 - f;
        r = 7 - r;
    }
    *x = f * SQ_PX;
    *y = (7 - r) * SQ_PX;
}

static int xy_to_sq(const BoardView *bv, int x, int y)
{
    if (x < 0 || y < 0 || x >= 8 * SQ_PX || y >= 8 * SQ_PX)
        return -1;
    int f = x / SQ_PX, r = 7 - y / SQ_PX;
    if (bv->flipped) {
        f = 7 - f;
        r = 7 - r;
    }
    return SQ(f, r);
}

void board_draw(BoardView *bv, const Position *p)
{
    int check_sq = in_check(p) ? p->king[p->side] : -1;
    for (int sq = 0; sq < 64; sq++) {
        int x, y;
        sq_to_xy(bv, sq, &x, &y);
        bool light = (FILE_OF(sq) + RANK_OF(sq)) & 1;
        uint16_t c = light ? C_LIGHT_SQ : C_DARK_SQ;
        if (bv->has_last && (sq == bv->last.from || sq == bv->last.to))
            c = gfx_blend(c, RGB(205, 210, 106), 10);
        if (sq == bv->sel)
            c = gfx_blend(c, RGB(20, 85, 30), 9);
        if (sq == bv->hint_from || sq == bv->hint_to)
            c = gfx_blend(c, RGB(40, 120, 230), 8);
        gfx_rect(SCR_BOTTOM, x, y, SQ_PX, SQ_PX, c);
        if (sq == check_sq) {
            // red glow
            gfx_rect_blend(SCR_BOTTOM, x + 2, y + 2, SQ_PX - 4, SQ_PX - 4, C_RED, 8);
            gfx_rect_blend(SCR_BOTTOM, x + 5, y + 5, SQ_PX - 10, SQ_PX - 10, C_RED, 8);
        }
        if (p->sq[sq])
            gfx_piece(SCR_BOTTOM, x, y, p->sq[sq]);
    }
    // Legal move markers
    if (bv->sel >= 0) {
        for (int i = 0; i < bv->targets.n; i++) {
            int x, y;
            sq_to_xy(bv, bv->targets.m[i].to, &x, &y);
            if (p->sq[bv->targets.m[i].to]) {
                gfx_frame(SCR_BOTTOM, x, y, SQ_PX, SQ_PX, RGB(20, 85, 30));
                gfx_frame(SCR_BOTTOM, x + 1, y + 1, SQ_PX - 2, SQ_PX - 2, RGB(20, 85, 30));
            } else {
                gfx_rect_blend(SCR_BOTTOM, x + 9, y + 9, 6, 6, RGB(20, 85, 30), 10);
                gfx_rect_blend(SCR_BOTTOM, x + 10, y + 8, 4, 8, RGB(20, 85, 30), 6);
                gfx_rect_blend(SCR_BOTTOM, x + 8, y + 10, 8, 4, RGB(20, 85, 30), 6);
            }
        }
    }
    if (bv->cursor_on) {
        int x, y;
        sq_to_xy(bv, bv->cursor, &x, &y);
        gfx_frame(SCR_BOTTOM, x, y, SQ_PX, SQ_PX, RGB(40, 120, 230));
        gfx_frame(SCR_BOTTOM, x + 1, y + 1, SQ_PX - 2, SQ_PX - 2, RGB(40, 120, 230));
    }
}

static void select_sq(BoardView *bv, const Position *p, int sq)
{
    bv->sel = sq;
    bv->targets.n = 0;
    MoveList ml;
    gen_legal(p, &ml);
    for (int i = 0; i < ml.n; i++)
        if (ml.m[i].from == sq)
            bv->targets.m[bv->targets.n++] = ml.m[i];
}

// Promotion chooser drawn over the board. Returns piece type or 0 if cancelled.
static int pick_promotion(BoardView *bv, const Position *p, int to)
{
    static const int types[4] = { QUEEN, ROOK, BISHOP, KNIGHT };
    int sel = 0;
    int color = p->side;
    while (1) {
        board_draw(bv, p);
        gfx_rect_blend(SCR_BOTTOM, 0, 0, 8 * SQ_PX, 8 * SQ_PX, C_BLACK, 9);
        int x0 = 8 * SQ_PX / 2 - 2 * 40 + 4;
        int y0 = 80;
        gfx_text_center(SCR_BOTTOM, &font_bold, 96, 56, C_WHITE, "Promote to");
        for (int i = 0; i < 4; i++) {
            int x = x0 + i * 40;
            gfx_rect(SCR_BOTTOM, x, y0, 34, 34, i == sel ? C_ACCENT : C_LIGHT_SQ);
            gfx_piece(SCR_BOTTOM, x + 5, y0 + 5, PIECE(color, types[i]));
        }
        ui_frame();
        if (input.repeat & KEY_RIGHT) sel = (sel + 1) & 3;
        if (input.repeat & KEY_LEFT) sel = (sel + 3) & 3;
        if (input.down & KEY_A) return types[sel];
        if (input.down & KEY_B) return 0;
        if (input.tap) {
            for (int i = 0; i < 4; i++)
                if (hit(x0 + i * 40, y0, 34, 34))
                    return types[i];
            return 0;
        }
    }
    (void)to;
}

static bool try_move_to(BoardView *bv, const Position *p, int sq, Move *out)
{
    for (int i = 0; i < bv->targets.n; i++) {
        Move m = bv->targets.m[i];
        if (m.to != sq)
            continue;
        if (m.flags & MF_PROMO) {
            int promo = pick_promotion(bv, p, sq);
            if (!promo)
                return false;
            m.promo = (uint8_t)promo;
        }
        *out = m;
        bv->sel = -1;
        bv->targets.n = 0;
        return true;
    }
    return false;
}

static bool click_sq(BoardView *bv, const Position *p, bool can_move, int sq, Move *out)
{
    if (sq < 0)
        return false;
    if (bv->sel >= 0 && can_move && try_move_to(bv, p, sq, out))
        return true;
    uint8_t pc = p->sq[sq];
    if (pc && PCOLOR(pc) == p->side && sq != bv->sel && can_move)
        select_sq(bv, p, sq);
    else
        bv->sel = -1;
    return false;
}

bool board_input(BoardView *bv, const Position *p, bool can_move, Move *out)
{
    if (!can_move && bv->sel >= 0)
        bv->sel = -1;

    // Keypad cursor
    int dx = 0, dy = 0;
    if (input.repeat & KEY_LEFT) dx = -1;
    if (input.repeat & KEY_RIGHT) dx = 1;
    if (input.repeat & KEY_UP) dy = 1;
    if (input.repeat & KEY_DOWN) dy = -1;
    if (dx || dy) {
        if (!bv->cursor_on) {
            bv->cursor_on = true;
        } else {
            if (bv->flipped) {
                dx = -dx;
                dy = -dy;
            }
            int f = FILE_OF(bv->cursor) + dx, r = RANK_OF(bv->cursor) + dy;
            if (f >= 0 && f < 8 && r >= 0 && r < 8)
                bv->cursor = SQ(f, r);
        }
    }
    if (input.down & KEY_A) {
        bv->cursor_on = true;
        return click_sq(bv, p, can_move, bv->cursor, out);
    }
    if (input.down & KEY_B)
        bv->sel = -1;

    if (input.tap) {
        int sq = xy_to_sq(bv, input.tx, input.ty);
        if (sq >= 0) {
            bv->cursor_on = false;
            bv->cursor = sq;
            return click_sq(bv, p, can_move, sq, out);
        }
    }
    return false;
}

// --- Info panel (top screen) -------------------------------------------------------------------

void format_clock(int32_t ms, char *out)
{
    if (ms == NO_CLOCK) {
        out[0] = 0;
        return;
    }
    if (ms < 0)
        ms = 0;
    int32_t s = ms / 1000;
    if (s >= 2 * 86400)
        sprintf(out, "%ldd", (long)(s / 86400));
    else if (s >= 3600)
        sprintf(out, "%ld:%02ld:%02ld", (long)(s / 3600), (long)(s / 60 % 60), (long)(s % 60));
    else if (ms < 10000)
        sprintf(out, "%ld.%ld", (long)s, (long)(ms / 100 % 10));
    else
        sprintf(out, "%ld:%02ld", (long)(s / 60), (long)(s % 60));
}

static void player_row(int y, const char *name, int32_t ms, bool active)
{
    gfx_rect(SCR_TOP, 0, y, SCREEN_W, 32, active ? C_PANEL_HI : C_PANEL);
    if (active)
        gfx_rect(SCR_TOP, 0, y, 3, 32, C_ACCENT);
    gfx_text_clip(SCR_TOP, &font_bold, 8, y + 9, 140, C_TEXT, name);
    if (ms != NO_CLOCK) {
        char buf[16];
        format_clock(ms, buf);
        uint16_t col = (ms < 20000 && active) ? C_RED : C_TEXT;
        int w = gfx_text_w(&font_big, buf);
        gfx_rect(SCR_TOP, SCREEN_W - w - 12, y + 1, w + 10, 30,
                 active ? C_BG : gfx_blend(C_BG, C_PANEL, 8));
        gfx_text(SCR_TOP, &font_big, SCREEN_W - w - 7, y + 2, col, buf);
    }
}

void info_draw(const InfoPanel *ip, const Game *g)
{
    gfx_clear(SCR_TOP, C_BG);
    gfx_rect(SCR_TOP, 0, 0, SCREEN_W, 16, C_PANEL);
    gfx_text(SCR_TOP, &font_small, 4, 1, C_DIM, ip->title);

    player_row(18, ip->top_name, ip->top_ms, ip->top_active);
    player_row(142, ip->bottom_name, ip->bottom_ms, ip->bottom_active);

    // Move list: two columns, newest at the bottom
    const int lines_per_col = 6, y0 = 54;
    int nfull = (g->ply + 1) / 2;
    int first = nfull - lines_per_col * 2;
    if (first < 0)
        first = 0;
    // Replay from the start position to produce SAN
    Position p = g->start;
    int start_side = p.side;
    int start_no = p.fullmove;
    for (int i = 0; i < g->ply; i++) {
        int idx = (i + (start_side == BLACK ? 1 : 0)) / 2; // move pair index
        if (idx >= first) {
            // SAN generation is slow-ish on a DS: cache it per ply
            static char san_cache[MAX_GAME_PLIES][10];
            static uint64_t san_key[MAX_GAME_PLIES];
            const Move mv = g->moves[i];
            uint64_t key = p.hash ^ ((uint64_t)(mv.from | (mv.to << 6) | (mv.promo << 12)) << 40) ^ 1;
            if (san_key[i] != key) {
                move_to_san(&p, mv, san_cache[i]);
                san_key[i] = key;
            }
            const char *san = san_cache[i];
            int slot = idx - first;
            int col = slot / lines_per_col, row = slot % lines_per_col;
            int x = 6 + col * 126, y = y0 + row * 14;
            bool white_move = p.side == WHITE;
            if (white_move || i == 0) {
                char num[8];
                sprintf(num, "%d.", start_no + idx);
                gfx_text(SCR_TOP, &font_small, x, y, C_DIM, num);
            }
            gfx_text(SCR_TOP, &font_small, x + (white_move ? 28 : 77), y,
                     i == g->ply - 1 ? C_YELLOW : C_TEXT, san);
        }
        Undo u;
        make_move(&p, g->moves[i], &u);
    }

    if (ip->status[0]) {
        gfx_rect(SCR_TOP, 0, 176, SCREEN_W, 16, C_PANEL);
        gfx_text_clip(SCR_TOP, &font_small, 4, 177, 248, ip->status_color ? ip->status_color : C_TEXT,
                      ip->status);
    }
}
