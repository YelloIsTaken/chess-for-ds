// Host-side tests: perft, SAN, UCI and game status.
// Build: make -C tests && ./tests/test_chess
#include <stdio.h>
#include <string.h>
#include "../source/chess/chess.h"

static int failures = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static unsigned long long perft(Position *p, int depth)
{
    if (depth == 0) return 1;
    MoveList ml;
    gen_pseudo(p, &ml, false);
    unsigned long long n = 0;
    for (int i = 0; i < ml.n; i++) {
        Undo u;
        if (!make_move(p, ml.m[i], &u)) continue;
        n += perft(p, depth - 1);
        unmake_move(p, &u);
    }
    return n;
}

static void test_perft(const char *fen, int depth, unsigned long long expect)
{
    Position p;
    CHECK(pos_from_fen(&p, fen));
    uint64_t h = p.hash;
    unsigned long long n = perft(&p, depth);
    printf("perft %d = %llu (expect %llu) %s\n", depth, n, expect, n == expect ? "ok" : "FAIL");
    if (n != expect) failures++;
    CHECK(p.hash == h);
}

int main(void)
{
    chess_init();
    test_perft(START_FEN, 4, 197281);
    test_perft("r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", 3, 97862);
    test_perft("8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1", 5, 674624);
    test_perft("r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1", 4, 422333);
    test_perft("rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8", 3, 62379);

    // FEN round trip
    Position p; char fen[128];
    pos_from_fen(&p, "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1");
    pos_to_fen(&p, fen);
    CHECK(!strcmp(fen, "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1"));

    // SAN round trip on every legal move of a tricky position
    pos_from_fen(&p, "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 b kq - 0 1");
    MoveList ml; gen_legal(&p, &ml);
    for (int i = 0; i < ml.n; i++) {
        char san[16]; Move back;
        move_to_san(&p, ml.m[i], san);
        CHECK(move_from_san(&p, san, &back) && move_eq(back, ml.m[i]));
    }
    // SAN specifics
    Game g; game_init(&g, NULL);
    const char *line[] = { "e4", "e5", "Nf3", "Nc6", "Bb5", "a6", "Ba4", "Nf6", "O-O", "Be7" };
    for (int i = 0; i < 10; i++) { Move m; CHECK(move_from_san(&g.pos, line[i], &m)); CHECK(game_push(&g, m)); }
    pos_to_fen(&g.pos, fen);
    CHECK(!strcmp(fen, "r1bqk2r/1pppbppp/p1n2n2/4p3/B3P3/5N2/PPPP1PPP/RNBQ1RK1 w kq - 4 6"));

    // Disambiguation
    pos_from_fen(&p, "4k3/8/8/8/8/8/4K3/R6R w - - 0 1");
    Move m; char san[16];
    CHECK(move_from_uci(&p, "a1d1", &m)); move_to_san(&p, m, san); CHECK(!strcmp(san, "Rad1"));
    pos_from_fen(&p, "4k3/8/8/8/R7/8/8/R3K3 w - - 0 1");
    CHECK(move_from_uci(&p, "a1a2", &m)); move_to_san(&p, m, san); CHECK(!strcmp(san, "R1a2"));
    // Promotion + mate
    pos_from_fen(&p, "k7/4P3/1K6/8/8/8/8/8 w - - 0 1");
    CHECK(move_from_san(&p, "e8=Q+", &m)); move_to_san(&p, m, san); CHECK(!strcmp(san, "e8=Q#"));
    CHECK(move_from_uci(&p, "e7e8n", &m) && m.promo == KNIGHT);
    // King-takes-rook castling
    pos_from_fen(&p, "r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1");
    CHECK(move_from_uci(&p, "e1h1", &m) && (m.flags & MF_CASTLE) && m.to == SQ(6, 0));

    // Game status
    CHECK(game_load_uci(&g, NULL, "f2f3 e7e5 g2g4 d8h4"));
    CHECK(game_status(&g) == STATUS_CHECKMATE);
    CHECK(game_load_uci(&g, NULL, "g1f3 g8f6 f3g1 f6g8 g1f3 g8f6 f3g1 f6g8"));
    CHECK(game_status(&g) == STATUS_REPETITION);
    game_init(&g, "7k/5Q2/6K1/8/8/8/8/8 b - - 0 1");
    CHECK(game_status(&g) == STATUS_STALEMATE);
    game_init(&g, "8/8/4k3/8/8/2B5/4K3/8 w - - 0 1");
    CHECK(game_status(&g) == STATUS_INSUFFICIENT);

    printf("%s (%d failures)\n", failures ? "FAILED" : "chess: all ok", failures);
    return failures != 0;
}
