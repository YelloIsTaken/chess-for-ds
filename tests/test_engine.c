// Host-side engine tests: finds mates, avoids blunders, respects time.
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "../source/chess/engine.h"

static uint32_t now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

static int failures;

static void expect_best(const char *fen, int level, const char *want)
{
    Game g;
    game_init(&g, fen);
    EngineParams ep = { level, now, NULL, NULL, 12345 };
    EngineResult r;
    uint32_t t0 = now();
    engine_search(&g, &ep, &r);
    char uci[8];
    move_to_uci(r.best, uci);
    int ok = !strcmp(uci, want);
    printf("L%d %-60s -> %s (want %s) depth %d score %d nodes %u %ums %s\n", level, fen, uci, want,
           r.depth, r.score, r.nodes, now() - t0, ok ? "ok" : "FAIL");
    if (!ok) failures++;
}

int main(void)
{
    chess_init();
    if (!engine_init()) return 1;
    expect_best("6k1/5ppp/8/8/8/8/5PPP/3R2K1 w - - 0 1", 3, "d1d8");                 // back rank mate
    expect_best("r1bqkb1r/pppp1ppp/2n2n2/4p2Q/2B1P3/8/PPPP1PPP/RNB1K1NR w KQkq - 4 4", 4, "h5f7"); // scholar
    expect_best("6k1/5ppp/8/8/8/8/q4PPP/1R4K1 w - - 0 1", 5, "b1b8");                // mate beats grabbing
    expect_best("4k3/8/8/8/8/8/3q4/R3K3 w Q - 0 1", 5, "e1d2");                      // take hanging queen
    expect_best("2r3k1/5ppp/8/8/8/8/5PPP/2Q3K1 b - - 0 1", 6, "c8c1");               // win queen
    // Book: every continuation from the start must be legal and in book for a while
    for (uint32_t seed = 0; seed < 200; seed++) {
        Game b; game_init(&b, NULL);
        Move m;
        while (engine_book_move(&b, seed * 2654435761u + (uint32_t)b.ply, &m))
            if (!game_push(&b, m)) { printf("FAIL book move illegal\n"); failures++; break; }
        if (b.ply < 4) { printf("FAIL book too short (%d)\n", b.ply); failures++; break; }
    }
    // A quick self-play game at a mid level to make sure nothing breaks
    Game g; game_init(&g, NULL);
    EngineParams ep = { 4, now, NULL, NULL, 7 };
    for (int i = 0; i < 80; i++) {
        if (game_status(&g) != STATUS_PLAYING) break;
        EngineResult r;
        if (!engine_search(&g, &ep, &r)) break;
        ep.seed = ep.seed * 1103515245 + 12345;
        if (!game_push(&g, r.best)) { printf("FAIL illegal engine move\n"); failures++; break; }
    }
    char fen[128]; pos_to_fen(&g.pos, fen);
    printf("self-play after %d plies: %s (%s)\n", g.ply, fen, status_text(game_status(&g)));
    printf("%s (%d failures)\n", failures ? "FAILED" : "engine: all ok", failures);
    return failures != 0;
}
