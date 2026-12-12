// UI toolkit: input, menus, dialogs, on-screen keyboard, board view and the
// top screen info panel.
#ifndef UI_H
#define UI_H

#include <stdbool.h>
#include <stdint.h>

#include "chess/chess.h"
#include "gfx/gfx.h"

// --- Input ---------------------------------------------------------------------
typedef struct {
    uint32_t down, held, repeat;
    bool tap;      // pen touched the screen this frame
    int tx, ty;    // tap position
} Input;

extern Input input;
void input_update(void);   // call once per frame

// One frame: present graphics, wait for VBlank, read input.
void ui_frame(void);

// --- Dialogs ---------------------------------------------------------------------
// Called every frame while a dialog is open. Return UI_CONTINUE to keep the
// dialog open, or any other value to close it and make the dialog return it.
#define UI_CONTINUE (-1000)
typedef int (*UiPollFn)(void *ctx);

// Vertical list of big buttons. Returns the index chosen, -1 if B/Back was
// pressed, or a value returned by poll.
int ui_menu(const char *title, const char *const *items, int n, int sel,
            UiPollFn poll, void *ctx);

void ui_message(const char *title, const char *msg);
bool ui_confirm(const char *title, const char *msg);
// Draw a "please wait" screen right now (used before blocking operations)
void ui_status(const char *title, const char *msg);
// Returns false if cancelled. allowed: string of allowed characters or NULL.
bool ui_keyboard(const char *title, char *buf, int maxlen);

// Draws a title bar on the bottom screen
void ui_title(int scr, const char *title);

// --- Side panel buttons (right of the board) ---------------------------------------
#define PANEL_X 192
#define PANEL_W 64
#define MAX_PANEL_BUTTONS 6
// Draws buttons; labels may be NULL (hidden) or start with '~' (disabled).
void panel_draw(const char *const *labels, int n);
// Returns index of a button pressed this frame or -1. START/X/Y/SELECT map to
// buttons 0/1/2/3.
int panel_hit(const char *const *labels, int n);

// --- Board ---------------------------------------------------------------------------
#define SQ_PX 24

typedef struct {
    bool flipped;
    int sel;            // selected square or -1
    int cursor;         // keypad cursor square
    bool cursor_on;
    bool has_last;
    Move last;
    int hint_from;      // -1 = none
    int hint_to;
    MoveList targets;   // legal moves from sel
} BoardView;

void board_reset(BoardView *bv);
void board_draw(BoardView *bv, const Position *p);
// Handles taps and keypad. If can_move and the user completes a legal move,
// returns true and stores it in *out (promotion piece picked by the user).
bool board_input(BoardView *bv, const Position *p, bool can_move, Move *out);

// --- Top screen info panel -------------------------------------------------------------
#define NO_CLOCK INT32_MIN

typedef struct {
    char title[40];
    char top_name[48];
    char bottom_name[48];
    int32_t top_ms, bottom_ms;  // NO_CLOCK to hide
    bool top_active, bottom_active;
    char status[128];
    uint16_t status_color;
} InfoPanel;

void info_draw(const InfoPanel *ip, const Game *g);
void format_clock(int32_t ms, char *out);

#endif
