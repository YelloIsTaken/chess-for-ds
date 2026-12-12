// Small alpha-beta chess engine with difficulty levels.
#ifndef ENGINE_H
#define ENGINE_H

#include <stdbool.h>
#include <stdint.h>

#include "chess.h"

#define ENGINE_LEVELS 8

typedef struct {
    int level;                  // 1 (weakest) .. ENGINE_LEVELS
    uint32_t (*now_ms)(void);   // clock source
    void (*yield)(void);        // called periodically (may be NULL)
    volatile bool *abort;       // set to true to stop early (may be NULL)
    uint32_t seed;              // randomness for move choice at low levels
} EngineParams;

typedef struct {
    Move best;
    int score;      // centipawns from side to move's view
    int depth;
    uint32_t nodes;
} EngineResult;

bool engine_init(void); // allocates the transposition table
void engine_new_game(void);
// Returns false if there is no legal move.
bool engine_search(const Game *g, const EngineParams *params, EngineResult *res);
const char *engine_level_name(int level);
// Picks a random opening book move if the game is still in book.
bool engine_book_move(const Game *g, uint32_t seed, Move *out);

#endif
