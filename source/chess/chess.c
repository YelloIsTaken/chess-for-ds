#include "chess.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static uint64_t zob_piece[16][64];
static uint64_t zob_side;
static uint64_t zob_castle[16];
static uint64_t zob_ep[8];

static uint8_t knight_to[64][8], knight_n[64];
static uint8_t king_to[64][8], king_n[64];
static uint8_t castle_mask[64];

static const int N_DF[8] = { 1, 2, 2, 1, -1, -2, -2, -1 };
static const int N_DR[8] = { 2, 1, -1, -2, -2, -1, 1, 2 };
static const int K_DF[8] = { 1, 1, 1, 0, -1, -1, -1, 0 };
static const int K_DR[8] = { 1, 0, -1, -1, -1, 0, 1, 1 };
// rook directions first (0-3), then bishop directions (4-7)
static const int S_DF[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
static const int S_DR[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };

static uint64_t rng_state = 0x9E3779B97F4A7C15ULL;
static uint64_t rand64(void)
{
    // xorshift64*
    rng_state ^= rng_state >> 12;
    rng_state ^= rng_state << 25;
    rng_state ^= rng_state >> 27;
    return rng_state * 0x2545F4914F6CDD1DULL;
}

void chess_init(void)
{
    static bool done = false;
    if (done)
        return;
    done = true;

    for (int p = 0; p < 16; p++)
        for (int s = 0; s < 64; s++)
            zob_piece[p][s] = rand64();
    zob_side = rand64();
    for (int i = 0; i < 16; i++)
        zob_castle[i] = rand64();
    for (int i = 0; i < 8; i++)
        zob_ep[i] = rand64();

    for (int s = 0; s < 64; s++) {
        int f = FILE_OF(s), r = RANK_OF(s);
        knight_n[s] = king_n[s] = 0;
        for (int d = 0; d < 8; d++) {
            int nf = f + N_DF[d], nr = r + N_DR[d];
            if (nf >= 0 && nf < 8 && nr >= 0 && nr < 8)
                knight_to[s][knight_n[s]++] = (uint8_t)SQ(nf, nr);
            nf = f + K_DF[d];
            nr = r + K_DR[d];
            if (nf >= 0 && nf < 8 && nr >= 0 && nr < 8)
                king_to[s][king_n[s]++] = (uint8_t)SQ(nf, nr);
        }
        castle_mask[s] = 15;
    }
    castle_mask[SQ(4, 0)] = (uint8_t)~(CASTLE_WK | CASTLE_WQ) & 15;
    castle_mask[SQ(7, 0)] = (uint8_t)~CASTLE_WK & 15;
    castle_mask[SQ(0, 0)] = (uint8_t)~CASTLE_WQ & 15;
    castle_mask[SQ(4, 7)] = (uint8_t)~(CASTLE_BK | CASTLE_BQ) & 15;
    castle_mask[SQ(7, 7)] = (uint8_t)~CASTLE_BK & 15;
    castle_mask[SQ(0, 7)] = (uint8_t)~CASTLE_BQ & 15;
}

static uint64_t compute_hash(const Position *p)
{
    uint64_t h = 0;
    for (int s = 0; s < 64; s++)
        if (p->sq[s])
            h ^= zob_piece[p->sq[s]][s];
    if (p->side == BLACK)
        h ^= zob_side;
    h ^= zob_castle[p->castle];
    if (p->ep != NO_SQ)
        h ^= zob_ep[FILE_OF(p->ep)];
    return h;
}

// --- FEN ----------------------------------------------------------------------

static int piece_from_char(char c)
{
    int color = isupper((unsigned char)c) ? WHITE : BLACK;
    switch (tolower((unsigned char)c)) {
        case 'p': return PIECE(color, PAWN);
        case 'n': return PIECE(color, KNIGHT);
        case 'b': return PIECE(color, BISHOP);
        case 'r': return PIECE(color, ROOK);
        case 'q': return PIECE(color, QUEEN);
        case 'k': return PIECE(color, KING);
    }
    return -1;
}

static const char PIECE_CHARS[] = " pnbrqk";

bool pos_from_fen(Position *p, const char *fen)
{
    chess_init();
    memset(p, 0, sizeof(*p));
    p->ep = NO_SQ;
    p->fullmove = 1;
    p->king[0] = p->king[1] = NO_SQ;

    const char *c = fen;
    while (*c == ' ')
        c++;
    int rank = 7, file = 0;
    for (; *c && *c != ' '; c++) {
        if (*c == '/') {
            rank--;
            file = 0;
            if (rank < 0)
                return false;
        } else if (*c >= '1' && *c <= '8') {
            file += *c - '0';
        } else {
            int pc = piece_from_char(*c);
            if (pc < 0 || file > 7)
                return false;
            p->sq[SQ(file, rank)] = (uint8_t)pc;
            if (PTYPE(pc) == KING)
                p->king[PCOLOR(pc)] = (uint8_t)SQ(file, rank);
            file++;
        }
    }
    if (p->king[0] == NO_SQ || p->king[1] == NO_SQ)
        return false;

    while (*c == ' ')
        c++;
    p->side = (*c == 'b') ? BLACK : WHITE;
    if (*c)
        c++;
    while (*c == ' ')
        c++;
    for (; *c && *c != ' '; c++) {
        switch (*c) {
            case 'K': p->castle |= CASTLE_WK; break;
            case 'Q': p->castle |= CASTLE_WQ; break;
            case 'k': p->castle |= CASTLE_BK; break;
            case 'q': p->castle |= CASTLE_BQ; break;
        }
    }
    // Drop rights that don't match the board
    if (p->sq[SQ(4, 0)] != PIECE(WHITE, KING))
        p->castle &= (uint8_t)~(CASTLE_WK | CASTLE_WQ);
    if (p->sq[SQ(7, 0)] != PIECE(WHITE, ROOK))
        p->castle &= (uint8_t)~CASTLE_WK;
    if (p->sq[SQ(0, 0)] != PIECE(WHITE, ROOK))
        p->castle &= (uint8_t)~CASTLE_WQ;
    if (p->sq[SQ(4, 7)] != PIECE(BLACK, KING))
        p->castle &= (uint8_t)~(CASTLE_BK | CASTLE_BQ);
    if (p->sq[SQ(7, 7)] != PIECE(BLACK, ROOK))
        p->castle &= (uint8_t)~CASTLE_BK;
    if (p->sq[SQ(0, 7)] != PIECE(BLACK, ROOK))
        p->castle &= (uint8_t)~CASTLE_BQ;

    while (*c == ' ')
        c++;
    if (*c >= 'a' && *c <= 'h' && c[1] >= '1' && c[1] <= '8') {
        p->ep = (uint8_t)SQ(c[0] - 'a', c[1] - '1');
        c += 2;
    } else if (*c) {
        c++;
    }
    while (*c == ' ')
        c++;
    if (isdigit((unsigned char)*c)) {
        int hm = 0, fm = 0;
        if (sscanf(c, "%d %d", &hm, &fm) >= 1)
            p->halfmove = (uint16_t)hm;
        if (fm > 0)
            p->fullmove = (uint16_t)fm;
    }
    p->hash = compute_hash(p);
    return true;
}

void pos_to_fen(const Position *p, char *out)
{
    char *o = out;
    for (int r = 7; r >= 0; r--) {
        int empty = 0;
        for (int f = 0; f < 8; f++) {
            uint8_t pc = p->sq[SQ(f, r)];
            if (!pc) {
                empty++;
                continue;
            }
            if (empty)
                *o++ = (char)('0' + empty);
            empty = 0;
            char ch = PIECE_CHARS[PTYPE(pc)];
            *o++ = PCOLOR(pc) == WHITE ? (char)toupper((unsigned char)ch) : ch;
        }
        if (empty)
            *o++ = (char)('0' + empty);
        if (r)
            *o++ = '/';
    }
    *o++ = ' ';
    *o++ = p->side == WHITE ? 'w' : 'b';
    *o++ = ' ';
    if (!p->castle)
        *o++ = '-';
    if (p->castle & CASTLE_WK) *o++ = 'K';
    if (p->castle & CASTLE_WQ) *o++ = 'Q';
    if (p->castle & CASTLE_BK) *o++ = 'k';
    if (p->castle & CASTLE_BQ) *o++ = 'q';
    *o++ = ' ';
    if (p->ep == NO_SQ) {
        *o++ = '-';
    } else {
        *o++ = (char)('a' + FILE_OF(p->ep));
        *o++ = (char)('1' + RANK_OF(p->ep));
    }
    sprintf(o, " %d %d", p->halfmove, p->fullmove);
}

// --- Attacks ------------------------------------------------------------------

CHESS_HOT bool sq_attacked(const Position *p, int sq, int by)
{
    int f = FILE_OF(sq), r = RANK_OF(sq);

    // Pawns
    uint8_t pawn = PIECE(by, PAWN);
    if (by == WHITE) {
        if (r > 0) {
            if (f > 0 && p->sq[sq - 9] == pawn) return true;
            if (f < 7 && p->sq[sq - 7] == pawn) return true;
        }
    } else {
        if (r < 7) {
            if (f > 0 && p->sq[sq + 7] == pawn) return true;
            if (f < 7 && p->sq[sq + 9] == pawn) return true;
        }
    }

    uint8_t knight = PIECE(by, KNIGHT);
    for (int i = 0; i < knight_n[sq]; i++)
        if (p->sq[knight_to[sq][i]] == knight)
            return true;

    uint8_t king = PIECE(by, KING);
    for (int i = 0; i < king_n[sq]; i++)
        if (p->sq[king_to[sq][i]] == king)
            return true;

    uint8_t queen = PIECE(by, QUEEN);
    uint8_t rook = PIECE(by, ROOK);
    uint8_t bishop = PIECE(by, BISHOP);
    for (int d = 0; d < 8; d++) {
        uint8_t slider = d < 4 ? rook : bishop;
        int nf = f + S_DF[d], nr = r + S_DR[d];
        while (nf >= 0 && nf < 8 && nr >= 0 && nr < 8) {
            uint8_t pc = p->sq[SQ(nf, nr)];
            if (pc) {
                if (pc == slider || pc == queen)
                    return true;
                break;
            }
            nf += S_DF[d];
            nr += S_DR[d];
        }
    }
    return false;
}

CHESS_HOT bool in_check(const Position *p)
{
    return sq_attacked(p, p->king[p->side], p->side ^ 1);
}

// --- Move generation ------------------------------------------------------------

CHESS_HOT static void add_move(MoveList *ml, int from, int to, int promo, int flags)
{
    Move *m = &ml->m[ml->n++];
    m->from = (uint8_t)from;
    m->to = (uint8_t)to;
    m->promo = (uint8_t)promo;
    m->flags = (uint8_t)flags;
}

CHESS_HOT static void add_pawn_move(MoveList *ml, int from, int to, int flags, bool promo)
{
    if (promo) {
        add_move(ml, from, to, QUEEN, flags | MF_PROMO);
        add_move(ml, from, to, KNIGHT, flags | MF_PROMO);
        add_move(ml, from, to, ROOK, flags | MF_PROMO);
        add_move(ml, from, to, BISHOP, flags | MF_PROMO);
    } else {
        add_move(ml, from, to, 0, flags);
    }
}

CHESS_HOT void gen_pseudo(const Position *p, MoveList *ml, bool captures_only)
{
    ml->n = 0;
    int us = p->side, them = us ^ 1;

    for (int s = 0; s < 64; s++) {
        uint8_t pc = p->sq[s];
        if (!pc || PCOLOR(pc) != us)
            continue;
        int f = FILE_OF(s), r = RANK_OF(s);

        switch (PTYPE(pc)) {
            case PAWN: {
                int dir = us == WHITE ? 8 : -8;
                int start_rank = us == WHITE ? 1 : 6;
                int last_rank = us == WHITE ? 7 : 0;
                int to = s + dir;
                bool promo = RANK_OF(to) == last_rank;
                if (!p->sq[to]) {
                    if (!captures_only || promo)
                        add_pawn_move(ml, s, to, 0, promo);
                    if (!captures_only && r == start_rank && !p->sq[to + dir])
                        add_move(ml, s, to + dir, 0, MF_DOUBLE);
                }
                for (int df = -1; df <= 1; df += 2) {
                    if (f + df < 0 || f + df > 7)
                        continue;
                    int cs = to + df;
                    if (p->sq[cs] && PCOLOR(p->sq[cs]) == them)
                        add_pawn_move(ml, s, cs, MF_CAPTURE, promo);
                    else if (cs == p->ep)
                        add_move(ml, s, cs, 0, MF_CAPTURE | MF_EP);
                }
                break;
            }
            case KNIGHT:
            case KING: {
                const uint8_t *to_list = PTYPE(pc) == KNIGHT ? knight_to[s] : king_to[s];
                int n = PTYPE(pc) == KNIGHT ? knight_n[s] : king_n[s];
                for (int i = 0; i < n; i++) {
                    int to = to_list[i];
                    uint8_t t = p->sq[to];
                    if (!t) {
                        if (!captures_only)
                            add_move(ml, s, to, 0, 0);
                    } else if (PCOLOR(t) == them) {
                        add_move(ml, s, to, 0, MF_CAPTURE);
                    }
                }
                break;
            }
            default: {
                int d0 = PTYPE(pc) == BISHOP ? 4 : 0;
                int d1 = PTYPE(pc) == ROOK ? 4 : 8;
                for (int d = d0; d < d1; d++) {
                    int nf = f + S_DF[d], nr = r + S_DR[d];
                    while (nf >= 0 && nf < 8 && nr >= 0 && nr < 8) {
                        int to = SQ(nf, nr);
                        uint8_t t = p->sq[to];
                        if (!t) {
                            if (!captures_only)
                                add_move(ml, s, to, 0, 0);
                        } else {
                            if (PCOLOR(t) == them)
                                add_move(ml, s, to, 0, MF_CAPTURE);
                            break;
                        }
                        nf += S_DF[d];
                        nr += S_DR[d];
                    }
                }
                break;
            }
        }
    }

    if (captures_only)
        return;

    // Castling
    if (us == WHITE) {
        if ((p->castle & CASTLE_WK) && !p->sq[SQ(5, 0)] && !p->sq[SQ(6, 0)] &&
            !sq_attacked(p, SQ(4, 0), BLACK) && !sq_attacked(p, SQ(5, 0), BLACK) &&
            !sq_attacked(p, SQ(6, 0), BLACK))
            add_move(ml, SQ(4, 0), SQ(6, 0), 0, MF_CASTLE);
        if ((p->castle & CASTLE_WQ) && !p->sq[SQ(3, 0)] && !p->sq[SQ(2, 0)] &&
            !p->sq[SQ(1, 0)] && !sq_attacked(p, SQ(4, 0), BLACK) &&
            !sq_attacked(p, SQ(3, 0), BLACK) && !sq_attacked(p, SQ(2, 0), BLACK))
            add_move(ml, SQ(4, 0), SQ(2, 0), 0, MF_CASTLE);
    } else {
        if ((p->castle & CASTLE_BK) && !p->sq[SQ(5, 7)] && !p->sq[SQ(6, 7)] &&
            !sq_attacked(p, SQ(4, 7), WHITE) && !sq_attacked(p, SQ(5, 7), WHITE) &&
            !sq_attacked(p, SQ(6, 7), WHITE))
            add_move(ml, SQ(4, 7), SQ(6, 7), 0, MF_CASTLE);
        if ((p->castle & CASTLE_BQ) && !p->sq[SQ(3, 7)] && !p->sq[SQ(2, 7)] &&
            !p->sq[SQ(1, 7)] && !sq_attacked(p, SQ(4, 7), WHITE) &&
            !sq_attacked(p, SQ(3, 7), WHITE) && !sq_attacked(p, SQ(2, 7), WHITE))
            add_move(ml, SQ(4, 7), SQ(2, 7), 0, MF_CASTLE);
    }
}

void gen_legal(const Position *p, MoveList *ml)
{
    MoveList pseudo;
    gen_pseudo(p, &pseudo, false);
    ml->n = 0;
    Position tmp = *p;
    for (int i = 0; i < pseudo.n; i++) {
        Undo u;
        if (make_move(&tmp, pseudo.m[i], &u)) {
            unmake_move(&tmp, &u);
            ml->m[ml->n++] = pseudo.m[i];
        }
    }
}

// --- Make / unmake ---------------------------------------------------------------

CHESS_HOT bool make_move(Position *p, Move m, Undo *u)
{
    int us = p->side, them = us ^ 1;
    uint8_t pc = p->sq[m.from];
    int cap_sq = m.to;

    u->move = m;
    u->castle = p->castle;
    u->ep = p->ep;
    u->halfmove = p->halfmove;
    u->hash = p->hash;

    uint64_t h = p->hash;
    if (p->ep != NO_SQ)
        h ^= zob_ep[FILE_OF(p->ep)];
    h ^= zob_castle[p->castle];

    if (m.flags & MF_EP)
        cap_sq = m.to + (us == WHITE ? -8 : 8);
    u->captured = p->sq[cap_sq];
    if (u->captured) {
        h ^= zob_piece[u->captured][cap_sq];
        p->sq[cap_sq] = EMPTY;
    }

    h ^= zob_piece[pc][m.from];
    p->sq[m.from] = EMPTY;
    uint8_t placed = (m.flags & MF_PROMO) ? PIECE(us, m.promo) : pc;
    p->sq[m.to] = placed;
    h ^= zob_piece[placed][m.to];

    if (m.flags & MF_CASTLE) {
        int rank = us == WHITE ? 0 : 7;
        int rf, rt;
        if (FILE_OF(m.to) == 6) {
            rf = SQ(7, rank);
            rt = SQ(5, rank);
        } else {
            rf = SQ(0, rank);
            rt = SQ(3, rank);
        }
        uint8_t rook = p->sq[rf];
        p->sq[rf] = EMPTY;
        p->sq[rt] = rook;
        h ^= zob_piece[rook][rf] ^ zob_piece[rook][rt];
    }

    if (PTYPE(pc) == KING)
        p->king[us] = m.to;

    p->castle &= castle_mask[m.from] & castle_mask[m.to];
    h ^= zob_castle[p->castle];

    p->ep = NO_SQ;
    if (m.flags & MF_DOUBLE) {
        p->ep = (uint8_t)((m.from + m.to) / 2);
        h ^= zob_ep[FILE_OF(p->ep)];
    }

    if (PTYPE(pc) == PAWN || u->captured)
        p->halfmove = 0;
    else
        p->halfmove++;
    if (us == BLACK)
        p->fullmove++;

    p->side = (uint8_t)them;
    h ^= zob_side;
    p->hash = h;

    if (sq_attacked(p, p->king[us], them)) {
        unmake_move(p, u);
        return false;
    }
    return true;
}

CHESS_HOT void unmake_move(Position *p, const Undo *u)
{
    Move m = u->move;
    p->side ^= 1;
    int us = p->side;
    uint8_t pc = p->sq[m.to];
    if (m.flags & MF_PROMO)
        pc = PIECE(us, PAWN);
    p->sq[m.from] = pc;
    p->sq[m.to] = EMPTY;

    if (u->captured) {
        int cap_sq = m.to;
        if (m.flags & MF_EP)
            cap_sq = m.to + (us == WHITE ? -8 : 8);
        p->sq[cap_sq] = u->captured;
    }

    if (m.flags & MF_CASTLE) {
        int rank = us == WHITE ? 0 : 7;
        int rf, rt;
        if (FILE_OF(m.to) == 6) {
            rf = SQ(7, rank);
            rt = SQ(5, rank);
        } else {
            rf = SQ(0, rank);
            rt = SQ(3, rank);
        }
        p->sq[rf] = p->sq[rt];
        p->sq[rt] = EMPTY;
    }

    if (PTYPE(pc) == KING)
        p->king[us] = m.from;

    if (us == BLACK)
        p->fullmove--;
    p->castle = u->castle;
    p->ep = u->ep;
    p->halfmove = u->halfmove;
    p->hash = u->hash;
}

void make_null(Position *p, Undo *u)
{
    u->ep = p->ep;
    u->hash = p->hash;
    u->halfmove = p->halfmove;
    if (p->ep != NO_SQ)
        p->hash ^= zob_ep[FILE_OF(p->ep)];
    p->ep = NO_SQ;
    p->side ^= 1;
    p->hash ^= zob_side;
}

void unmake_null(Position *p, const Undo *u)
{
    p->side ^= 1;
    p->ep = u->ep;
    p->hash = u->hash;
    p->halfmove = u->halfmove;
}

bool move_eq(Move a, Move b)
{
    return a.from == b.from && a.to == b.to && a.promo == b.promo;
}

bool find_legal(const Position *p, int from, int to, int promo, Move *out)
{
    MoveList ml;
    gen_legal(p, &ml);
    for (int i = 0; i < ml.n; i++) {
        Move m = ml.m[i];
        if (m.from == from && m.to == to && (!(m.flags & MF_PROMO) || m.promo == promo)) {
            *out = m;
            return true;
        }
    }
    return false;
}

// --- UCI ------------------------------------------------------------------------

void move_to_uci(Move m, char *out)
{
    out[0] = (char)('a' + FILE_OF(m.from));
    out[1] = (char)('1' + RANK_OF(m.from));
    out[2] = (char)('a' + FILE_OF(m.to));
    out[3] = (char)('1' + RANK_OF(m.to));
    int n = 4;
    if (m.flags & MF_PROMO)
        out[n++] = PIECE_CHARS[m.promo];
    out[n] = 0;
}

bool move_from_uci(const Position *p, const char *s, Move *out)
{
    if (strlen(s) < 4)
        return false;
    if (s[0] < 'a' || s[0] > 'h' || s[1] < '1' || s[1] > '8' ||
        s[2] < 'a' || s[2] > 'h' || s[3] < '1' || s[3] > '8')
        return false;
    int from = SQ(s[0] - 'a', s[1] - '1');
    int to = SQ(s[2] - 'a', s[3] - '1');
    int promo = 0;
    switch (s[4]) {
        case 'q': promo = QUEEN; break;
        case 'r': promo = ROOK; break;
        case 'b': promo = BISHOP; break;
        case 'n': promo = KNIGHT; break;
    }
    // King-takes-own-rook castling notation
    uint8_t pc = p->sq[from];
    if (PTYPE(pc) == KING && p->sq[to] == PIECE(PCOLOR(pc), ROOK) && RANK_OF(from) == RANK_OF(to))
        to = SQ(FILE_OF(to) > FILE_OF(from) ? 6 : 2, RANK_OF(from));
    if (promo == 0)
        promo = QUEEN; // only used if the move turns out to be a promotion
    return find_legal(p, from, to, promo, out);
}

// --- SAN ------------------------------------------------------------------------

void move_to_san(const Position *p, Move m, char *out)
{
    char *o = out;
    uint8_t pc = p->sq[m.from];
    int type = PTYPE(pc);

    if (m.flags & MF_CASTLE) {
        strcpy(o, FILE_OF(m.to) == 6 ? "O-O" : "O-O-O");
        o += strlen(o);
    } else {
        if (type == PAWN) {
            if (m.flags & MF_CAPTURE)
                *o++ = (char)('a' + FILE_OF(m.from));
        } else {
            *o++ = (char)toupper((unsigned char)PIECE_CHARS[type]);
            MoveList ml;
            gen_legal(p, &ml);
            bool ambiguous = false, same_file = false, same_rank = false;
            for (int i = 0; i < ml.n; i++) {
                Move o2 = ml.m[i];
                if (o2.to != m.to || o2.from == m.from || PTYPE(p->sq[o2.from]) != type)
                    continue;
                ambiguous = true;
                if (FILE_OF(o2.from) == FILE_OF(m.from))
                    same_file = true;
                if (RANK_OF(o2.from) == RANK_OF(m.from))
                    same_rank = true;
            }
            if (ambiguous) {
                if (!same_file) {
                    *o++ = (char)('a' + FILE_OF(m.from));
                } else if (!same_rank) {
                    *o++ = (char)('1' + RANK_OF(m.from));
                } else {
                    *o++ = (char)('a' + FILE_OF(m.from));
                    *o++ = (char)('1' + RANK_OF(m.from));
                }
            }
        }
        if (m.flags & MF_CAPTURE)
            *o++ = 'x';
        *o++ = (char)('a' + FILE_OF(m.to));
        *o++ = (char)('1' + RANK_OF(m.to));
        if (m.flags & MF_PROMO) {
            *o++ = '=';
            *o++ = (char)toupper((unsigned char)PIECE_CHARS[m.promo]);
        }
    }

    Position tmp = *p;
    Undo u;
    if (make_move(&tmp, m, &u) && in_check(&tmp)) {
        MoveList ml;
        gen_legal(&tmp, &ml);
        *o++ = ml.n ? '+' : '#';
    }
    *o = 0;
}

bool move_from_san(const Position *p, const char *san, Move *out)
{
    char s[16];
    int n = 0;
    for (const char *c = san; *c && n < 15; c++) {
        if (*c == '+' || *c == '#' || *c == '!' || *c == '?' || *c == 'x' || *c == '-' ||
            *c == '=' || *c == ' ')
            continue;
        s[n++] = *c;
    }
    s[n] = 0;

    MoveList ml;
    gen_legal(p, &ml);

    // Castling: "O-O" -> "OO" after stripping '-'
    if (!strcmp(s, "OO") || !strcmp(s, "00") || !strcmp(s, "OOO") || !strcmp(s, "000")) {
        int file = n == 2 ? 6 : 2;
        for (int i = 0; i < ml.n; i++) {
            if ((ml.m[i].flags & MF_CASTLE) && FILE_OF(ml.m[i].to) == file) {
                *out = ml.m[i];
                return true;
            }
        }
        return false;
    }

    int type = PAWN;
    int start = 0;
    if (strchr("NBRQK", s[0]) && n > 0) {
        type = PTYPE(piece_from_char((char)tolower((unsigned char)s[0])));
        start = 1;
    }

    int promo = 0;
    if (type == PAWN && n >= 3 && strchr("NBRQnbrq", s[n - 1])) {
        promo = PTYPE(piece_from_char((char)tolower((unsigned char)s[n - 1])));
        s[--n] = 0;
    }
    if (n - start < 2)
        return false;
    char tf = s[n - 2], tr = s[n - 1];
    if (tf < 'a' || tf > 'h' || tr < '1' || tr > '8')
        return false;
    int to = SQ(tf - 'a', tr - '1');

    int dis_file = -1, dis_rank = -1;
    for (int i = start; i < n - 2; i++) {
        if (s[i] >= 'a' && s[i] <= 'h')
            dis_file = s[i] - 'a';
        else if (s[i] >= '1' && s[i] <= '8')
            dis_rank = s[i] - '1';
    }

    int found = -1;
    for (int i = 0; i < ml.n; i++) {
        Move m = ml.m[i];
        if (m.to != to || PTYPE(p->sq[m.from]) != type)
            continue;
        if (dis_file >= 0 && FILE_OF(m.from) != dis_file)
            continue;
        if (dis_rank >= 0 && RANK_OF(m.from) != dis_rank)
            continue;
        if (m.flags & MF_PROMO) {
            if (m.promo != (promo ? promo : QUEEN))
                continue;
        }
        if (found >= 0)
            return false; // ambiguous
        found = i;
    }
    if (found < 0)
        return false;
    *out = ml.m[found];
    return true;
}

bool insufficient_material(const Position *p)
{
    int knights = 0, bishops = 0, bishop_colors = 0;
    for (int s = 0; s < 64; s++) {
        int t = PTYPE(p->sq[s]);
        if (t == PAWN || t == ROOK || t == QUEEN)
            return false;
        if (t == KNIGHT)
            knights++;
        if (t == BISHOP) {
            bishops++;
            bishop_colors |= 1 << ((FILE_OF(s) + RANK_OF(s)) & 1);
        }
    }
    if (knights == 0 && bishops == 0)
        return true;
    if (knights == 1 && bishops == 0)
        return true;
    if (knights == 0 && bishop_colors != 3)
        return true;
    return false;
}

// --- Game ------------------------------------------------------------------------

void game_init(Game *g, const char *fen)
{
    if (!fen || !*fen || !strcmp(fen, "startpos") || !pos_from_fen(&g->start, fen))
        pos_from_fen(&g->start, START_FEN);
    g->pos = g->start;
    g->ply = 0;
    g->hashes[0] = g->pos.hash;
}

bool game_push(Game *g, Move m)
{
    if (g->ply >= MAX_GAME_PLIES)
        return false;
    Move legal;
    if (!find_legal(&g->pos, m.from, m.to, m.promo ? m.promo : QUEEN, &legal))
        return false;
    make_move(&g->pos, legal, &g->undo[g->ply]);
    g->moves[g->ply] = legal;
    g->ply++;
    g->hashes[g->ply] = g->pos.hash;
    return true;
}

bool game_pop(Game *g)
{
    if (g->ply == 0)
        return false;
    g->ply--;
    unmake_move(&g->pos, &g->undo[g->ply]);
    return true;
}

GameStatus game_status(const Game *g)
{
    MoveList ml;
    gen_legal(&g->pos, &ml);
    if (ml.n == 0)
        return in_check(&g->pos) ? STATUS_CHECKMATE : STATUS_STALEMATE;
    if (insufficient_material(&g->pos))
        return STATUS_INSUFFICIENT;
    if (g->pos.halfmove >= 100)
        return STATUS_FIFTY;
    int reps = 1;
    int lim = g->pos.halfmove < g->ply ? g->pos.halfmove : g->ply;
    for (int i = 2; i <= lim; i += 2)
        if (g->hashes[g->ply - i] == g->pos.hash)
            reps++;
    if (reps >= 3)
        return STATUS_REPETITION;
    return STATUS_PLAYING;
}

const char *status_text(GameStatus s)
{
    switch (s) {
        case STATUS_CHECKMATE: return "Checkmate";
        case STATUS_STALEMATE: return "Stalemate";
        case STATUS_FIFTY: return "Draw (50 moves)";
        case STATUS_REPETITION: return "Draw (repetition)";
        case STATUS_INSUFFICIENT: return "Draw (material)";
        default: return "";
    }
}

bool game_load_uci(Game *g, const char *fen, const char *moves)
{
    game_init(g, fen);
    const char *c = moves;
    char tok[8];
    while (c && *c) {
        while (*c == ' ')
            c++;
        int n = 0;
        while (*c && *c != ' ') {
            if (n < 7)
                tok[n++] = *c;
            c++;
        }
        tok[n] = 0;
        if (!n)
            break;
        Move m;
        if (!move_from_uci(&g->pos, tok, &m) || !game_push(g, m))
            return false;
    }
    return true;
}
