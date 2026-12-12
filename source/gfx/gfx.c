#include "gfx.h"

#include <nds.h>
#include <stdlib.h>
#include <string.h>

#include "chess/chess.h"

Surface screens[2];

void gfx_init(void)
{
    // Bottom (touch) screen: main engine. Top screen: sub engine.
    lcdMainOnBottom();
    videoSetMode(MODE_5_2D);
    videoSetModeSub(MODE_5_2D);
    vramSetBankA(VRAM_A_MAIN_BG_0x06000000);
    vramSetBankC(VRAM_C_SUB_BG_0x06200000);
    bgInit(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
    bgInitSub(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);

    for (int i = 0; i < 2; i++) {
        screens[i].px = memalign(32, SCREEN_W * SCREEN_H * 2);
        gfx_clear(i, C_BG);
    }
}

void gfx_present(void)
{
    // Bottom buffer goes to the main engine, top buffer to the sub engine
    static uint16_t *const vram[2] = { BG_GFX_SUB, BG_GFX };
    for (int i = 0; i < 2; i++) {
        if (!screens[i].dirty)
            continue;
        DC_FlushRange(screens[i].px, SCREEN_W * SCREEN_H * 2);
        dmaCopyWords(3, screens[i].px, vram[i], SCREEN_W * SCREEN_H * 2);
        screens[i].dirty = false;
    }
}

uint16_t gfx_blend(uint16_t a, uint16_t b, int t)
{
    int ar = a & 31, ag = (a >> 5) & 31, ab = (a >> 10) & 31;
    int br = b & 31, bg = (b >> 5) & 31, bb = (b >> 10) & 31;
    int r = ar + (((br - ar) * t) >> 4);
    int g = ag + (((bg - ag) * t) >> 4);
    int bl = ab + (((bb - ab) * t) >> 4);
    return (uint16_t)(0x8000 | (bl << 10) | (g << 5) | r);
}

void gfx_clear(int scr, uint16_t c)
{
    uint32_t v = c | ((uint32_t)c << 16);
    uint32_t *p = (uint32_t *)screens[scr].px;
    for (int i = 0; i < SCREEN_W * SCREEN_H / 2; i++)
        p[i] = v;
    screens[scr].dirty = true;
}

void gfx_rect(int scr, int x, int y, int w, int h, uint16_t c)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCREEN_W) w = SCREEN_W - x;
    if (y + h > SCREEN_H) h = SCREEN_H - y;
    if (w <= 0 || h <= 0)
        return;
    uint16_t *row = screens[scr].px + y * SCREEN_W + x;
    for (int j = 0; j < h; j++, row += SCREEN_W)
        for (int i = 0; i < w; i++)
            row[i] = c;
    screens[scr].dirty = true;
}

void gfx_frame(int scr, int x, int y, int w, int h, uint16_t c)
{
    gfx_rect(scr, x, y, w, 1, c);
    gfx_rect(scr, x, y + h - 1, w, 1, c);
    gfx_rect(scr, x, y, 1, h, c);
    gfx_rect(scr, x + w - 1, y, 1, h, c);
}

void gfx_rect_blend(int scr, int x, int y, int w, int h, uint16_t c, int alpha16)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCREEN_W) w = SCREEN_W - x;
    if (y + h > SCREEN_H) h = SCREEN_H - y;
    if (w <= 0 || h <= 0)
        return;
    uint16_t *row = screens[scr].px + y * SCREEN_W + x;
    for (int j = 0; j < h; j++, row += SCREEN_W)
        for (int i = 0; i < w; i++)
            row[i] = gfx_blend(row[i], c, alpha16);
    screens[scr].dirty = true;
}

void gfx_piece(int scr, int x, int y, int piece)
{
    int type = PTYPE(piece);
    if (type < PAWN || type > KING)
        return;
    bool white = PCOLOR(piece) == WHITE;
    int base = (type - 1) * PIECE_PX * PIECE_PX;
    const uint8_t *bm = piece_bitmaps + base;
    const uint16_t fill = white ? RGB(250, 250, 250) : RGB(40, 40, 40);
    const uint16_t line = white ? RGB(10, 10, 10) : RGB(40, 40, 40);
    const uint16_t detail = RGB(175, 175, 175);

    for (int j = 0; j < PIECE_PX; j++) {
        int py = y + j;
        if (py < 0 || py >= SCREEN_H)
            continue;
        uint16_t *row = screens[scr].px + py * SCREEN_W;
        for (int i = 0; i < PIECE_PX; i++) {
            int px = x + i;
            if (px < 0 || px >= SCREEN_W)
                continue;
            int idx = j * PIECE_PX + i;
            uint8_t v = bm[idx];
            int f = v >> 4, l = v & 15;
            if (!f && !l)
                continue;
            uint16_t c = row[px];
            if (white) {
                c = gfx_blend(c, fill, f + (f >> 3));
                c = gfx_blend(c, line, l + (l >> 3));
            } else {
                int a = f > l ? f : l;
                c = gfx_blend(c, fill, a + (a >> 3));
                int di = base + idx;
                int d = (piece_detail[di >> 1] >> ((di & 1) * 4)) & 15;
                if (d)
                    c = gfx_blend(c, detail, d + (d >> 3));
            }
            row[px] = c;
        }
    }
    screens[scr].dirty = true;
}

static void draw_glyph(int scr, const Font *f, int x, int y, uint16_t col, int ch)
{
    if (ch < f->first || ch > f->last)
        ch = '?';
    int bpr = (f->w + 1) / 2;
    const uint8_t *g = f->data + (ch - f->first) * bpr * f->h;
    for (int j = 0; j < f->h; j++) {
        int py = y + j;
        if (py < 0 || py >= SCREEN_H)
            continue;
        uint16_t *row = screens[scr].px + py * SCREEN_W;
        for (int i = 0; i < f->w; i++) {
            int px = x + i;
            if (px < 0 || px >= SCREEN_W)
                continue;
            int a = (g[j * bpr + (i >> 1)] >> ((i & 1) * 4)) & 15;
            if (a)
                row[px] = gfx_blend(row[px], col, a + (a >> 3));
        }
    }
}

int gfx_text(int scr, const Font *f, int x, int y, uint16_t c, const char *s)
{
    for (; *s; s++) {
        if ((unsigned char)*s >= 0x80)
            continue; // skip UTF-8 bytes we can't draw
        draw_glyph(scr, f, x, y, c, (unsigned char)*s);
        x += f->w;
    }
    screens[scr].dirty = true;
    return x;
}

int gfx_text_w(const Font *f, const char *s)
{
    int n = 0;
    for (; *s; s++)
        if ((unsigned char)*s < 0x80)
            n++;
    return n * f->w;
}

void gfx_text_center(int scr, const Font *f, int cx, int y, uint16_t c, const char *s)
{
    gfx_text(scr, f, cx - gfx_text_w(f, s) / 2, y, c, s);
}

void gfx_text_clip(int scr, const Font *f, int x, int y, int max_w, uint16_t c, const char *s)
{
    int max_chars = max_w / f->w;
    int len = (int)strlen(s);
    if (len <= max_chars) {
        gfx_text(scr, f, x, y, c, s);
        return;
    }
    char buf[64];
    int n = max_chars - 2;
    if (n < 0)
        n = 0;
    if (n > 60)
        n = 60;
    memcpy(buf, s, (size_t)n);
    buf[n] = 0;
    strcat(buf, "..");
    gfx_text(scr, f, x, y, c, buf);
}

int gfx_text_wrap(int scr, const Font *f, int x, int y, int w, uint16_t c, const char *s)
{
    int max_chars = w / f->w;
    int y0 = y;
    char line[64];
    if (max_chars > 63)
        max_chars = 63;
    while (*s) {
        // explicit newline
        int n = 0, last_space = -1;
        while (s[n] && s[n] != '\n' && n < max_chars) {
            if (s[n] == ' ')
                last_space = n;
            n++;
        }
        int take = n;
        if (s[n] && s[n] != '\n' && last_space > 0)
            take = last_space;
        memcpy(line, s, (size_t)take);
        line[take] = 0;
        gfx_text(scr, f, x, y, c, line);
        y += f->h;
        s += take;
        while (*s == ' ')
            s++;
        if (*s == '\n')
            s++;
    }
    return y - y0;
}
