#include "engine.h"

#include <stdlib.h>
#include <string.h>

#define INF 32000
#define MATE 30000
#define MAX_PLY 64

// --- Evaluation ------------------------------------------------------------------
// Piece-square tables (from white's point of view, a8 first), after
// Tomasz Michniewski's "Simplified Evaluation Function".

static const int VAL[7] = { 0, 100, 320, 330, 500, 900, 0 };

static const int8_t PST[7][64] = {
    { 0 },
    { // pawn
       0,  0,  0,  0,  0,  0,  0,  0,
      50, 50, 50, 50, 50, 50, 50, 50,
      10, 10, 20, 30, 30, 20, 10, 10,
       5,  5, 10, 25, 25, 10,  5,  5,
       0,  0,  0, 20, 20,  0,  0,  0,
       5, -5,-10,  0,  0,-10, -5,  5,
       5, 10, 10,-20,-20, 10, 10,  5,
       0,  0,  0,  0,  0,  0,  0,  0 },
    { // knight
     -50,-40,-30,-30,-30,-30,-40,-50,
     -40,-20,  0,  0,  0,  0,-20,-40,
     -30,  0, 10, 15, 15, 10,  0,-30,
     -30,  5, 15, 20, 20, 15,  5,-30,
     -30,  0, 15, 20, 20, 15,  0,-30,
     -30,  5, 10, 15, 15, 10,  5,-30,
     -40,-20,  0,  5,  5,  0,-20,-40,
     -50,-40,-30,-30,-30,-30,-40,-50 },
    { // bishop
     -20,-10,-10,-10,-10,-10,-10,-20,
     -10,  0,  0,  0,  0,  0,  0,-10,
     -10,  0,  5, 10, 10,  5,  0,-10,
     -10,  5,  5, 10, 10,  5,  5,-10,
     -10,  0, 10, 10, 10, 10,  0,-10,
     -10, 10, 10, 10, 10, 10, 10,-10,
     -10,  5,  0,  0,  0,  0,  5,-10,
     -20,-10,-10,-10,-10,-10,-10,-20 },
    { // rook
       0,  0,  0,  0,  0,  0,  0,  0,
       5, 10, 10, 10, 10, 10, 10,  5,
      -5,  0,  0,  0,  0,  0,  0, -5,
      -5,  0,  0,  0,  0,  0,  0, -5,
      -5,  0,  0,  0,  0,  0,  0, -5,
      -5,  0,  0,  0,  0,  0,  0, -5,
      -5,  0,  0,  0,  0,  0,  0, -5,
       0,  0,  0,  5,  5,  0,  0,  0 },
    { // queen
     -20,-10,-10, -5, -5,-10,-10,-20,
     -10,  0,  0,  0,  0,  0,  0,-10,
     -10,  0,  5,  5,  5,  5,  0,-10,
      -5,  0,  5,  5,  5,  5,  0, -5,
       0,  0,  5,  5,  5,  5,  0, -5,
     -10,  5,  5,  5,  5,  5,  0,-10,
     -10,  0,  5,  0,  0,  0,  0,-10,
     -20,-10,-10, -5, -5,-10,-10,-20 },
    { // king, middlegame
     -30,-40,-40,-50,-50,-40,-40,-30,
     -30,-40,-40,-50,-50,-40,-40,-30,
     -30,-40,-40,-50,-50,-40,-40,-30,
     -30,-40,-40,-50,-50,-40,-40,-30,
     -20,-30,-30,-40,-40,-30,-30,-20,
     -10,-20,-20,-20,-20,-20,-20,-10,
      20, 20,  0,  0,  0,  0, 20, 20,
      20, 30, 10,  0,  0, 10, 30, 20 },
};

static const int8_t KING_END[64] = {
    -50,-40,-30,-20,-20,-30,-40,-50,
    -30,-20,-10,  0,  0,-10,-20,-30,
    -30,-10, 20, 30, 30, 20,-10,-30,
    -30,-10, 30, 40, 40, 30,-10,-30,
    -30,-10, 30, 40, 40, 30,-10,-30,
    -30,-10, 20, 30, 30, 20,-10,-30,
    -30,-30,  0,  0,  0,  0,-30,-30,
    -50,-30,-30,-30,-30,-30,-30,-50,
};

static inline int pst_index(int sq, int color)
{
    // tables are written rank 8 first
    return color == WHITE ? (7 - RANK_OF(sq)) * 8 + FILE_OF(sq) : RANK_OF(sq) * 8 + FILE_OF(sq);
}

CHESS_HOT static int evaluate(const Position *p)
{
    int mg[2] = { 0, 0 }, eg[2] = { 0, 0 };
    int phase = 0; // 0 = endgame .. 24 = opening
    int bishops[2] = { 0, 0 };
    uint8_t pawn_files[2][8];
    memset(pawn_files, 0, sizeof(pawn_files));
    int pawn_rank_min[2][8], pawn_rank_max[2][8];

    for (int s = 0; s < 64; s++) {
        uint8_t pc = p->sq[s];
        if (!pc)
            continue;
        int t = PTYPE(pc), c = PCOLOR(pc);
        int idx = pst_index(s, c);
        if (t == KING) {
            mg[c] += PST[KING][idx];
            eg[c] += KING_END[idx];
            continue;
        }
        int v = VAL[t] + PST[t][idx];
        mg[c] += v;
        eg[c] += v;
        if (t == KNIGHT || t == BISHOP) phase += 1;
        if (t == ROOK) phase += 2;
        if (t == QUEEN) phase += 4;
        if (t == BISHOP) bishops[c]++;
        if (t == PAWN) {
            int f = FILE_OF(s), r = RANK_OF(s);
            if (!pawn_files[c][f]) {
                pawn_rank_min[c][f] = pawn_rank_max[c][f] = r;
            } else {
                if (r < pawn_rank_min[c][f]) pawn_rank_min[c][f] = r;
                if (r > pawn_rank_max[c][f]) pawn_rank_max[c][f] = r;
            }
            pawn_files[c][f]++;
        }
    }

    // Development: minor pieces still on the back rank (middlegame only)
    static const uint8_t minors_home[2][4] = { { 1, 2, 5, 6 }, { 57, 58, 61, 62 } };
    for (int c = 0; c < 2; c++) {
        for (int i = 0; i < 4; i++) {
            uint8_t pc = p->sq[minors_home[c][i]];
            if (pc && PCOLOR(pc) == c && (PTYPE(pc) == KNIGHT || PTYPE(pc) == BISHOP))
                mg[c] -= 12;
        }
        // King shelter: own pawns in front of a king on its back two ranks
        int k = p->king[c];
        int kr = RANK_OF(k), kf = FILE_OF(k);
        if ((c == WHITE && kr <= 1) || (c == BLACK && kr >= 6)) {
            int dir = c == WHITE ? 1 : -1;
            int shield = 0;
            for (int f = kf - 1; f <= kf + 1; f++) {
                if (f < 0 || f > 7)
                    continue;
                int r1 = kr + dir, r2 = kr + 2 * dir;
                if (r1 >= 0 && r1 < 8 && p->sq[SQ(f, r1)] == PIECE(c, PAWN))
                    shield += 12;
                else if (r2 >= 0 && r2 < 8 && p->sq[SQ(f, r2)] == PIECE(c, PAWN))
                    shield += 6;
                else
                    shield -= 8;
            }
            mg[c] += shield;
        }
    }

    for (int c = 0; c < 2; c++) {
        if (bishops[c] >= 2) {
            mg[c] += 30;
            eg[c] += 50;
        }
        int them = c ^ 1;
        for (int f = 0; f < 8; f++) {
            int n = pawn_files[c][f];
            if (!n)
                continue;
            if (n > 1) { // doubled
                mg[c] -= 10 * (n - 1);
                eg[c] -= 20 * (n - 1);
            }
            bool left = f > 0 && pawn_files[c][f - 1];
            bool right = f < 7 && pawn_files[c][f + 1];
            if (!left && !right) { // isolated
                mg[c] -= 10;
                eg[c] -= 15;
            }
            // passed pawn: most advanced pawn on file with no enemy pawns ahead
            int r = c == WHITE ? pawn_rank_max[c][f] : pawn_rank_min[c][f];
            bool passed = true;
            for (int ff = f - 1; ff <= f + 1 && passed; ff++) {
                if (ff < 0 || ff > 7 || !pawn_files[them][ff])
                    continue;
                if (c == WHITE && pawn_rank_max[them][ff] > r) passed = false;
                if (c == BLACK && pawn_rank_min[them][ff] < r) passed = false;
            }
            if (passed) {
                int adv = c == WHITE ? r : 7 - r; // 1..6
                mg[c] += adv * 5;
                eg[c] += adv * adv * 4;
            }
        }
    }

    if (phase > 24)
        phase = 24;
    int score_w = ((mg[WHITE] - mg[BLACK]) * phase + (eg[WHITE] - eg[BLACK]) * (24 - phase)) / 24;
    int s = p->side == WHITE ? score_w : -score_w;
    return s + 10; // tempo
}

// --- Transposition table -----------------------------------------------------------

enum { TT_EXACT = 0, TT_LOWER = 1, TT_UPPER = 2 };

typedef struct {
    uint32_t key;
    int16_t score;
    uint16_t move;  // from | to << 6 | promo << 12
    int8_t depth;
    uint8_t flag;
    uint16_t age;
} TTEntry;

static TTEntry *tt;
static uint32_t tt_mask;
static uint16_t tt_age;

bool engine_init(void)
{
    if (tt)
        return true;
    for (uint32_t n = 1 << 16; n >= 1 << 10; n >>= 1) {
        tt = calloc(n, sizeof(TTEntry));
        if (tt) {
            tt_mask = n - 1;
            return true;
        }
    }
    return false;
}

void engine_new_game(void)
{
    if (tt)
        memset(tt, 0, (tt_mask + 1) * sizeof(TTEntry));
}

static inline uint16_t pack_move(Move m)
{
    return (uint16_t)(m.from | (m.to << 6) | (m.promo << 12));
}

// --- Search ------------------------------------------------------------------------

typedef struct {
    Position pos;
    const EngineParams *params;
    uint32_t start_ms, soft_ms, hard_ms;
    uint32_t nodes;
    bool stop;
    Move killers[MAX_PLY][2];
    int history[2][64][64];
    uint64_t path[MAX_GAME_PLIES + MAX_PLY + 1];
    int path_len;
} Search;

CHESS_HOT static void check_time(Search *s)
{
    if (s->params->yield)
        s->params->yield();
    if (s->params->abort && *s->params->abort)
        s->stop = true;
    if (s->params->now_ms() - s->start_ms >= s->hard_ms)
        s->stop = true;
}

CHESS_HOT static bool is_repetition(const Search *s)
{
    const Position *p = &s->pos;
    int lim = p->halfmove;
    for (int i = s->path_len - 3; i >= 0 && s->path_len - 1 - i <= lim; i -= 2)
        if (s->path[i] == p->hash)
            return true;
    return false;
}

CHESS_HOT static int score_move(const Search *s, Move m, uint16_t tt_move, int ply)
{
    if (pack_move(m) == tt_move)
        return 1000000;
    if (m.flags & MF_CAPTURE) {
        int victim = (m.flags & MF_EP) ? PAWN : PTYPE(s->pos.sq[m.to]);
        int attacker = PTYPE(s->pos.sq[m.from]);
        return 100000 + VAL[victim] * 10 - VAL[attacker] / 10;
    }
    if (m.flags & MF_PROMO)
        return 90000 + VAL[m.promo];
    if (ply < MAX_PLY) {
        if (move_eq(m, s->killers[ply][0])) return 80000;
        if (move_eq(m, s->killers[ply][1])) return 79000;
    }
    return s->history[s->pos.side][m.from][m.to];
}

CHESS_HOT static void pick(MoveList *ml, int *scores, int i)
{
    int best = i;
    for (int j = i + 1; j < ml->n; j++)
        if (scores[j] > scores[best])
            best = j;
    if (best != i) {
        Move tm = ml->m[i];
        ml->m[i] = ml->m[best];
        ml->m[best] = tm;
        int ts = scores[i];
        scores[i] = scores[best];
        scores[best] = ts;
    }
}

CHESS_HOT static int qsearch(Search *s, int alpha, int beta, int ply)
{
    if ((++s->nodes & 1023) == 0)
        check_time(s);
    if (s->stop)
        return 0;

    int stand = evaluate(&s->pos);
    if (ply >= MAX_PLY - 1)
        return stand;
    if (stand >= beta)
        return stand;
    if (stand > alpha)
        alpha = stand;

    MoveList ml;
    gen_pseudo(&s->pos, &ml, true);
    int scores[MAX_MOVES];
    for (int i = 0; i < ml.n; i++)
        scores[i] = score_move(s, ml.m[i], 0, MAX_PLY);
    for (int i = 0; i < ml.n; i++) {
        pick(&ml, scores, i);
        Move m = ml.m[i];
        // delta pruning
        int gain = (m.flags & MF_EP) ? VAL[PAWN] : VAL[PTYPE(s->pos.sq[m.to])];
        if (m.flags & MF_PROMO)
            gain += VAL[QUEEN];
        if (stand + gain + 200 < alpha)
            continue;
        Undo u;
        if (!make_move(&s->pos, m, &u))
            continue;
        int score = -qsearch(s, -beta, -alpha, ply + 1);
        unmake_move(&s->pos, &u);
        if (s->stop)
            return 0;
        if (score >= beta)
            return score;
        if (score > alpha)
            alpha = score;
    }
    return alpha;
}

CHESS_HOT static bool has_pieces(const Position *p)
{
    for (int sq = 0; sq < 64; sq++) {
        uint8_t pc = p->sq[sq];
        if (pc && PCOLOR(pc) == p->side && PTYPE(pc) != PAWN && PTYPE(pc) != KING)
            return true;
    }
    return false;
}

CHESS_HOT static int search(Search *s, int depth, int alpha, int beta, int ply, bool allow_null)
{
    if ((++s->nodes & 1023) == 0)
        check_time(s);
    if (s->stop)
        return 0;

    Position *p = &s->pos;
    if (ply > 0) {
        if (p->halfmove >= 100 || is_repetition(s))
            return 0;
        // mate distance pruning
        int ma = -MATE + ply, mb = MATE - ply - 1;
        if (alpha < ma) alpha = ma;
        if (beta > mb) beta = mb;
        if (alpha >= beta)
            return alpha;
    }
    if (ply >= MAX_PLY - 1)
        return evaluate(p);

    bool check = in_check(p);
    if (check)
        depth++;
    if (depth <= 0)
        return qsearch(s, alpha, beta, ply);

    // Transposition table probe
    TTEntry *te = &tt[p->hash & tt_mask];
    uint32_t key = (uint32_t)(p->hash >> 32);
    uint16_t tt_move = 0;
    if (te->key == key) {
        tt_move = te->move;
        if (ply > 0 && te->depth >= depth) {
            int sc = te->score;
            if (sc > MATE - MAX_PLY) sc -= ply;
            else if (sc < -MATE + MAX_PLY) sc += ply;
            if (te->flag == TT_EXACT ||
                (te->flag == TT_LOWER && sc >= beta) ||
                (te->flag == TT_UPPER && sc <= alpha))
                return sc;
        }
    }

    bool pv = beta - alpha > 1;
    // Null move pruning
    if (allow_null && !pv && !check && depth >= 3 && has_pieces(p) && evaluate(p) >= beta) {
        Undo u;
        make_null(p, &u);
        s->path[s->path_len++] = p->hash;
        int score = -search(s, depth - 3, -beta, -beta + 1, ply + 1, false);
        s->path_len--;
        unmake_null(p, &u);
        if (s->stop)
            return 0;
        if (score >= beta)
            return beta;
    }

    MoveList ml;
    gen_pseudo(p, &ml, false);
    int scores[MAX_MOVES];
    for (int i = 0; i < ml.n; i++)
        scores[i] = score_move(s, ml.m[i], tt_move, ply);

    int best = -INF, legal = 0, orig_alpha = alpha;
    Move best_move = { 0, 0, 0, 0 };
    for (int i = 0; i < ml.n; i++) {
        pick(&ml, scores, i);
        Move m = ml.m[i];
        Undo u;
        if (!make_move(p, m, &u))
            continue;
        legal++;
        s->path[s->path_len++] = p->hash;

        int score;
        bool quiet = !(m.flags & (MF_CAPTURE | MF_PROMO));
        if (legal == 1) {
            score = -search(s, depth - 1, -beta, -alpha, ply + 1, true);
        } else {
            int r = 0;
            if (depth >= 3 && legal > 3 && quiet && !check && !in_check(p))
                r = legal > 8 ? 2 : 1;
            score = -search(s, depth - 1 - r, -alpha - 1, -alpha, ply + 1, true);
            if (score > alpha && (r || pv))
                score = -search(s, depth - 1, -beta, -alpha, ply + 1, true);
        }

        s->path_len--;
        unmake_move(p, &u);
        if (s->stop)
            return 0;

        if (score > best) {
            best = score;
            best_move = m;
        }
        if (score > alpha) {
            alpha = score;
            if (score >= beta) {
                if (quiet && ply < MAX_PLY) {
                    if (!move_eq(m, s->killers[ply][0])) {
                        s->killers[ply][1] = s->killers[ply][0];
                        s->killers[ply][0] = m;
                    }
                    int *h = &s->history[p->side][m.from][m.to];
                    *h += depth * depth;
                    if (*h > 70000)
                        for (int a = 0; a < 2; a++)
                            for (int b = 0; b < 64; b++)
                                for (int c = 0; c < 64; c++)
                                    s->history[a][b][c] /= 2;
                }
                break;
            }
        }
    }

    if (!legal)
        return check ? -MATE + ply : 0;

    int stored = best;
    if (stored > MATE - MAX_PLY) stored += ply;
    else if (stored < -MATE + MAX_PLY) stored -= ply;
    if (te->key != key || depth >= te->depth || te->age != tt_age) {
        te->key = key;
        te->score = (int16_t)stored;
        te->move = pack_move(best_move);
        te->depth = (int8_t)depth;
        te->age = tt_age;
        te->flag = best >= beta ? TT_LOWER : (best > orig_alpha ? TT_EXACT : TT_UPPER);
    }
    return best;
}

// --- Opening book ------------------------------------------------------------------
// Short main lines; the engine picks a random continuation while in book.
static const char *const BOOK[] = {
    "e2e4 e7e5 g1f3 b8c6 f1b5 a7a6 b5a4 g8f6 e1g1 f8e7",
    "e2e4 e7e5 g1f3 b8c6 f1c4 f8c5 c2c3 g8f6 d2d3 d7d6",
    "e2e4 e7e5 g1f3 b8c6 f1c4 g8f6 d2d3 f8c5 c2c3 d7d6",
    "e2e4 e7e5 g1f3 b8c6 d2d4 e5d4 f3d4 g8f6 d4c6 b7c6",
    "e2e4 e7e5 g1f3 g8f6 f3e5 d7d6 e5f3 f6e4 d2d4 d6d5",
    "e2e4 e7e5 b1c3 g8f6 g1f3 b8c6 f1b5 f8b4 e1g1 e8g8",
    "e2e4 c7c5 g1f3 d7d6 d2d4 c5d4 f3d4 g8f6 b1c3 a7a6",
    "e2e4 c7c5 g1f3 b8c6 d2d4 c5d4 f3d4 g8f6 b1c3 e7e5",
    "e2e4 c7c5 g1f3 e7e6 d2d4 c5d4 f3d4 b8c6 b1c3 d8c7",
    "e2e4 c7c5 b1c3 b8c6 g2g3 g7g6 f1g2 f8g7 d2d3 d7d6",
    "e2e4 e7e6 d2d4 d7d5 b1c3 g8f6 c1g5 f8e7 e4e5 f6d7",
    "e2e4 e7e6 d2d4 d7d5 e4e5 c7c5 c2c3 b8c6 g1f3 d8b6",
    "e2e4 c7c6 d2d4 d7d5 b1c3 d5e4 c3e4 c8f5 e4g3 f5g6",
    "e2e4 c7c6 d2d4 d7d5 e4e5 c8f5 g1f3 e7e6 f1e2 c6c5",
    "e2e4 d7d5 e4d5 d8d5 b1c3 d5a5 d2d4 g8f6 g1f3 c8f5",
    "e2e4 g7g6 d2d4 f8g7 b1c3 d7d6 g1f3 g8f6 f1e2 e8g8",
    "d2d4 d7d5 c2c4 e7e6 b1c3 g8f6 c1g5 f8e7 e2e3 e8g8",
    "d2d4 d7d5 c2c4 c7c6 g1f3 g8f6 b1c3 d5c4 a2a4 c8f5",
    "d2d4 d7d5 c2c4 d5c4 g1f3 g8f6 e2e3 e7e6 f1c4 c7c5",
    "d2d4 g8f6 c2c4 e7e6 g1f3 b7b6 g2g3 c8b7 f1g2 f8e7",
    "d2d4 g8f6 c2c4 e7e6 b1c3 f8b4 e2e3 e8g8 f1d3 d7d5",
    "d2d4 g8f6 c2c4 g7g6 b1c3 f8g7 e2e4 d7d6 g1f3 e8g8",
    "d2d4 g8f6 c2c4 g7g6 b1c3 d7d5 c4d5 f6d5 e2e4 d5c3",
    "d2d4 d7d5 g1f3 g8f6 c1f4 e7e6 e2e3 c7c5 c2c3 b8c6",
    "c2c4 e7e5 b1c3 g8f6 g1f3 b8c6 g2g3 d7d5 c4d5 f6d5",
    "c2c4 g8f6 b1c3 e7e6 e2e4 d7d5 e4e5 d5d4 e5f6 d4c3",
    "g1f3 d7d5 g2g3 g8f6 f1g2 e7e6 e1g1 f8e7 d2d3 e8g8",
    "g1f3 g8f6 c2c4 g7g6 b1c3 f8g7 e2e4 d7d6 d2d4 e8g8",
};

bool engine_book_move(const Game *g, uint32_t seed, Move *out)
{
    char start[100];
    pos_to_fen(&g->start, start);
    if (strncmp(start, START_FEN, strlen(START_FEN) - 4) || g->ply >= 10)
        return false;
    // Current move list as UCI
    char played[64] = "";
    for (int i = 0; i < g->ply; i++) {
        char u[8];
        move_to_uci(g->moves[i], u);
        strcat(played, u);
        strcat(played, " ");
    }
    size_t plen = strlen(played);
    const char *cands[sizeof(BOOK) / sizeof(BOOK[0])];
    int n = 0;
    for (unsigned i = 0; i < sizeof(BOOK) / sizeof(BOOK[0]); i++) {
        if (strncmp(BOOK[i], played, plen) || strlen(BOOK[i]) < plen + 4)
            continue;
        const char *next = BOOK[i] + plen;
        bool dup = false;
        for (int k = 0; k < n; k++)
            if (!strncmp(cands[k], next, 4))
                dup = true;
        if (!dup)
            cands[n++] = next;
    }
    if (!n)
        return false;
    char u[6];
    memcpy(u, cands[seed % (uint32_t)n], 4);
    u[4] = 0;
    return move_from_uci(&g->pos, u, out);
}

// --- Levels ---------------------------------------------------------------------------

typedef struct {
    int max_depth;
    uint32_t time_ms;
    int margin;     // pick randomly among root moves within this many cp of best
    const char *name;
} Level;

static const Level LEVELS[ENGINE_LEVELS] = {
    { 1,   300, 300, "1 - Beginner" },
    { 2,   500, 150, "2 - Novice" },
    { 3,   800,  80, "3 - Casual" },
    { 4,  1200,  40, "4 - Club" },
    { 5,  2000,  20, "5 - Strong" },
    { 64, 3000,  10, "6 - Expert" },
    { 64, 5000,   0, "7 - Master" },
    { 64, 9000,   0, "8 - Max" },
};

const char *engine_level_name(int level)
{
    if (level < 1) level = 1;
    if (level > ENGINE_LEVELS) level = ENGINE_LEVELS;
    return LEVELS[level - 1].name;
}

static Search search_state; // large: keep off the stack

bool engine_search(const Game *g, const EngineParams *params, EngineResult *res)
{
    int level = params->level;
    if (level < 1) level = 1;
    if (level > ENGINE_LEVELS) level = ENGINE_LEVELS;
    const Level *L = &LEVELS[level - 1];

    Search *s = &search_state;
    memset(s, 0, sizeof(*s));
    s->pos = g->pos;
    s->params = params;
    s->start_ms = params->now_ms();
    s->hard_ms = L->time_ms;
    s->soft_ms = L->time_ms / 2;
    tt_age++;

    // History of the game for repetition detection
    int from = g->ply - g->pos.halfmove;
    if (from < 0)
        from = 0;
    for (int i = from; i <= g->ply; i++)
        s->path[s->path_len++] = g->hashes[i];

    MoveList root;
    gen_legal(&s->pos, &root);
    if (root.n == 0)
        return false;

    if (engine_book_move(g, params->seed >> 3, &res->best)) {
        res->score = 0;
        res->depth = 0;
        res->nodes = 0;
        return true;
    }

    uint32_t rng = params->seed | 1;
    res->best = root.m[0];
    res->score = 0;
    res->depth = 0;
    if (root.n == 1) {
        res->nodes = 0;
        return true;
    }

    int root_scores[MAX_MOVES];
    int final_scores[MAX_MOVES];
    Move final_moves[MAX_MOVES];
    int final_n = 0;

    for (int depth = 1; depth <= L->max_depth; depth++) {
        int alpha = -INF, best = -INF;
        for (int i = 0; i < root.n; i++)
            root_scores[i] = -INF;
        for (int i = 0; i < root.n; i++) {
            Move m = root.m[i];
            Undo u;
            make_move(&s->pos, m, &u);
            s->path[s->path_len++] = s->pos.hash;
            int score;
            // With a margin we need real scores for all moves near the best,
            // so search them with a window lowered by the margin.
            int a = L->margin ? (alpha == -INF ? -INF : alpha - L->margin) : alpha;
            if (i == 0 || L->margin) {
                score = -search(s, depth - 1, -INF, -a, 1, true);
            } else {
                score = -search(s, depth - 1, -alpha - 1, -alpha, 1, true);
                if (score > alpha && !s->stop)
                    score = -search(s, depth - 1, -INF, -alpha, 1, true);
            }
            s->path_len--;
            unmake_move(&s->pos, &u);
            if (s->stop)
                break;
            root_scores[i] = score;
            if (score > best) {
                best = score;
                if (score > alpha)
                    alpha = score;
            }
        }
        if (s->stop && depth > 1)
            break; // keep previous iteration's results

        // Sort root moves by score (stable insertion sort) for next iteration
        for (int i = 1; i < root.n; i++) {
            Move m = root.m[i];
            int sc = root_scores[i];
            int j = i - 1;
            while (j >= 0 && root_scores[j] < sc) {
                root.m[j + 1] = root.m[j];
                root_scores[j + 1] = root_scores[j];
                j--;
            }
            root.m[j + 1] = m;
            root_scores[j + 1] = sc;
        }
        final_n = root.n;
        memcpy(final_moves, root.m, sizeof(Move) * root.n);
        memcpy(final_scores, root_scores, sizeof(int) * root.n);
        res->depth = depth;

        if (s->stop)
            break;
        if (best > MATE - MAX_PLY || best < -MATE + MAX_PLY)
            break; // mate found
        if (params->now_ms() - s->start_ms >= s->soft_ms)
            break;
    }

    if (final_n == 0) {
        res->best = root.m[0];
        res->nodes = s->nodes;
        return true;
    }

    // Choose among moves within the margin (never throw away a found mate)
    int best = final_scores[0];
    int candidates = 1;
    if (L->margin && best < MATE - MAX_PLY) {
        while (candidates < final_n && final_scores[candidates] >= best - L->margin)
            candidates++;
    }
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    int pick_i = (int)(rng % (uint32_t)candidates);
    res->best = final_moves[pick_i];
    res->score = final_scores[pick_i];
    res->nodes = s->nodes;
    return true;
}
