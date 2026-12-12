// Chess rules: board representation, legal move generation, FEN, SAN, UCI.
// Plain C99 with no DS dependencies, so it can be unit-tested on a PC.
#ifndef CHESS_H
#define CHESS_H

#include <stdbool.h>
#include <stdint.h>

// Hot functions go into the DS's fast instruction memory (ITCM)
#if defined(__NDS__) && defined(ARM9)
#define CHESS_HOT __attribute__((section(".itcm.text.chess"), noinline))
#else
#define CHESS_HOT
#endif

enum { EMPTY = 0, PAWN = 1, KNIGHT, BISHOP, ROOK, QUEEN, KING };
enum { WHITE = 0, BLACK = 1 };

#define PIECE(color, type) ((uint8_t)((type) | ((color) << 3)))
#define PTYPE(p)  ((p) & 7)
#define PCOLOR(p) ((p) >> 3)

#define SQ(file, rank) ((rank) * 8 + (file))
#define FILE_OF(sq) ((sq) & 7)
#define RANK_OF(sq) ((sq) >> 3)
#define NO_SQ 64

// Castling rights
#define CASTLE_WK 1
#define CASTLE_WQ 2
#define CASTLE_BK 4
#define CASTLE_BQ 8

// Move flags
#define MF_CAPTURE 1
#define MF_EP      2
#define MF_CASTLE  4
#define MF_DOUBLE  8
#define MF_PROMO   16

typedef struct {
    uint8_t from, to, promo, flags;
} Move;

typedef struct {
    uint8_t sq[64];
    uint8_t side;     // side to move
    uint8_t castle;   // CASTLE_* bits
    uint8_t ep;       // en passant target square or NO_SQ
    uint8_t king[2];
    uint16_t halfmove;
    uint16_t fullmove;
    uint64_t hash;
} Position;

typedef struct {
    Move move;
    uint8_t captured;
    uint8_t castle;
    uint8_t ep;
    uint16_t halfmove;
    uint64_t hash;
} Undo;

#define MAX_MOVES 256

typedef struct {
    Move m[MAX_MOVES];
    int n;
} MoveList;

typedef enum {
    STATUS_PLAYING = 0,
    STATUS_CHECKMATE,
    STATUS_STALEMATE,
    STATUS_FIFTY,
    STATUS_REPETITION,
    STATUS_INSUFFICIENT,
} GameStatus;

#define START_FEN "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"

void chess_init(void); // builds hash keys; call once

bool pos_from_fen(Position *p, const char *fen);
void pos_to_fen(const Position *p, char *out); // out >= 100 bytes

bool sq_attacked(const Position *p, int sq, int by_color);
bool in_check(const Position *p);

void gen_pseudo(const Position *p, MoveList *ml, bool captures_only);
void gen_legal(const Position *p, MoveList *ml);

// make_move does not check legality; returns false (and leaves the position
// unchanged) if the move leaves the mover's king in check.
bool make_move(Position *p, Move m, Undo *u);
void unmake_move(Position *p, const Undo *u);

void make_null(Position *p, Undo *u);
void unmake_null(Position *p, const Undo *u);

bool move_eq(Move a, Move b);
bool find_legal(const Position *p, int from, int to, int promo, Move *out);

// UCI: "e2e4", "e7e8q". Castling also accepted as king-takes-rook ("e1h1").
void move_to_uci(Move m, char *out); // out >= 6 bytes
bool move_from_uci(const Position *p, const char *uci, Move *out);

// SAN: "Nf3", "exd5", "O-O", "e8=Q+"
void move_to_san(const Position *p, Move m, char *out); // out >= 10 bytes
bool move_from_san(const Position *p, const char *san, Move *out);

bool insufficient_material(const Position *p);

// --- Game: a position plus move history -----------------------------------

#define MAX_GAME_PLIES 1024

typedef struct {
    Position start;
    Position pos;
    int ply;
    Move moves[MAX_GAME_PLIES];
    uint64_t hashes[MAX_GAME_PLIES + 1];
    Undo undo[MAX_GAME_PLIES];
} Game;

void game_init(Game *g, const char *fen); // NULL = start position
bool game_push(Game *g, Move m);          // false if illegal or full
bool game_pop(Game *g);
GameStatus game_status(const Game *g);
const char *status_text(GameStatus s);
// Rebuild g from a start fen plus a space separated UCI move list.
bool game_load_uci(Game *g, const char *fen, const char *moves);

#endif
