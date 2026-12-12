// 16-bit bitmap drawing on both screens, double buffered in main RAM.
#ifndef GFX_H
#define GFX_H

#include <stdbool.h>
#include <stdint.h>

#include "assets.h"

#define SCREEN_W 256
#define SCREEN_H 192

#define RGB(r, g, b) ((uint16_t)(0x8000 | (((b) >> 3) << 10) | (((g) >> 3) << 5) | ((r) >> 3)))

enum { SCR_TOP = 0, SCR_BOTTOM = 1 };

typedef struct {
    uint16_t *px;
    bool dirty;
} Surface;

extern Surface screens[2];

// Palette
#define C_BG        RGB(38, 36, 33)
#define C_PANEL     RGB(58, 55, 51)
#define C_PANEL_HI  RGB(85, 80, 74)
#define C_TEXT      RGB(235, 235, 230)
#define C_DIM       RGB(160, 155, 148)
#define C_ACCENT    RGB(98, 153, 36)
#define C_ACCENT_HI RGB(128, 190, 60)
#define C_RED       RGB(204, 51, 51)
#define C_YELLOW    RGB(240, 200, 60)
#define C_LIGHT_SQ  RGB(240, 217, 181)
#define C_DARK_SQ   RGB(181, 136, 99)
#define C_WHITE     RGB(255, 255, 255)
#define C_BLACK     RGB(0, 0, 0)

void gfx_init(void);
void gfx_present(void); // copy dirty buffers to VRAM (call after VBlank)

void gfx_clear(int scr, uint16_t c);
void gfx_rect(int scr, int x, int y, int w, int h, uint16_t c);
void gfx_frame(int scr, int x, int y, int w, int h, uint16_t c); // outline
void gfx_rect_blend(int scr, int x, int y, int w, int h, uint16_t c, int alpha16);
uint16_t gfx_blend(uint16_t a, uint16_t b, int alpha16); // 0 = a, 16 = b

// piece: PIECE(color, type)
void gfx_piece(int scr, int x, int y, int piece);

int gfx_text(int scr, const Font *f, int x, int y, uint16_t c, const char *s);
int gfx_text_w(const Font *f, const char *s);
void gfx_text_center(int scr, const Font *f, int cx, int y, uint16_t c, const char *s);
// Draw text clipped to max_w pixels (adds "..." if cut)
void gfx_text_clip(int scr, const Font *f, int x, int y, int max_w, uint16_t c, const char *s);
// Word-wrapped text in a box; returns height used
int gfx_text_wrap(int scr, const Font *f, int x, int y, int w, uint16_t c, const char *s);

#endif
