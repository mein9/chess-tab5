#include "chess.h"

#include <string.h>
#include <stdio.h>

namespace {

uint64_t Z[12][64], ZSIDE, ZCASTLE[16], ZEP[8];
bool z_ready = false;

void z_init() {
    if (z_ready) return;
    uint64_t s = 0x9E3779B97F4A7C15ull;
    auto rnd = [&]() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; };
    for (auto &row : Z) for (auto &v : row) v = rnd();
    ZSIDE = rnd();
    for (auto &v : ZCASTLE) v = rnd();
    for (auto &v : ZEP) v = rnd();
    z_ready = true;
}

inline uint64_t zp(int8_t p, int sq) { return Z[p > 0 ? p - 1 : 5 - p][sq]; }

// Castling rights kept after a move from / to each square.
uint8_t castle_mask(int sq) {
    switch (sq) {
        case 0:  return (uint8_t)~2;
        case 4:  return (uint8_t)~3;
        case 7:  return (uint8_t)~1;
        case 56: return (uint8_t)~8;
        case 60: return (uint8_t)~12;
        case 63: return (uint8_t)~4;
        default: return 0xFF;
    }
}

const int8_t KN[8][2] = {{1, 2}, {2, 1}, {2, -1}, {1, -2}, {-1, -2}, {-2, -1}, {-2, 1}, {-1, 2}};
const int8_t KG[8][2] = {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}};
const int8_t DIAG[4][2] = {{1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
const int8_t ORTH[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

inline bool on_board(int f, int r) { return f >= 0 && f < 8 && r >= 0 && r < 8; }

} // namespace

void Pos::start() {
    z_init();
    static const int8_t back[8] = {ROOK, KNIGHT, BISHOP, QUEEN, KING, BISHOP, KNIGHT, ROOK};
    memset(b, 0, sizeof b);
    for (int f = 0; f < 8; ++f) {
        b[f] = back[f];
        b[8 + f] = PAWN;
        b[48 + f] = -PAWN;
        b[56 + f] = -back[f];
    }
    side = WHT;
    castle = 15;
    ep = -1;
    half = 0;
    full = 1;
    ksq[0] = 4;
    ksq[1] = 60;
    hash = compute_hash();
}

uint64_t Pos::compute_hash() const {
    z_init();
    uint64_t h = 0;
    for (int s = 0; s < 64; ++s)
        if (b[s]) h ^= zp(b[s], s);
    if (side == BLK) h ^= ZSIDE;
    h ^= ZCASTLE[castle & 15];
    if (ep >= 0) h ^= ZEP[sq_file(ep)];
    return h;
}

bool Pos::attacked(int sq, int8_t by) const {
    const int f = sq_file(sq), r = sq_rank(sq);
    // Pawns
    int pr = r - by;
    if (pr >= 0 && pr < 8) {
        if (f > 0 && b[pr * 8 + f - 1] == PAWN * by) return true;
        if (f < 7 && b[pr * 8 + f + 1] == PAWN * by) return true;
    }
    for (auto &d : KN) {
        int nf = f + d[0], nr = r + d[1];
        if (on_board(nf, nr) && b[nr * 8 + nf] == KNIGHT * by) return true;
    }
    for (auto &d : KG) {
        int nf = f + d[0], nr = r + d[1];
        if (on_board(nf, nr) && b[nr * 8 + nf] == KING * by) return true;
    }
    for (auto &d : DIAG) {
        int nf = f + d[0], nr = r + d[1];
        while (on_board(nf, nr)) {
            int8_t p = b[nr * 8 + nf];
            if (p) {
                if (p == BISHOP * by || p == QUEEN * by) return true;
                break;
            }
            nf += d[0];
            nr += d[1];
        }
    }
    for (auto &d : ORTH) {
        int nf = f + d[0], nr = r + d[1];
        while (on_board(nf, nr)) {
            int8_t p = b[nr * 8 + nf];
            if (p) {
                if (p == ROOK * by || p == QUEEN * by) return true;
                break;
            }
            nf += d[0];
            nr += d[1];
        }
    }
    return false;
}

int Pos::gen(Move *out, bool captures_only) const {
    int n = 0;
    auto add = [&](int from, int to, uint8_t flags, uint8_t promo = 0) {
        if (n < kMaxMoves) out[n++] = Move{(uint8_t)from, (uint8_t)to, promo, flags};
    };
    auto add_pawn = [&](int from, int to, uint8_t flags) {
        int tr = sq_rank(to);
        if (tr == 7 || tr == 0) {
            add(from, to, flags, QUEEN);
            if (!captures_only) {
                add(from, to, flags, KNIGHT);
                add(from, to, flags, ROOK);
                add(from, to, flags, BISHOP);
            }
        } else {
            add(from, to, flags);
        }
    };

    for (int s = 0; s < 64; ++s) {
        const int8_t p = b[s];
        if (piece_side(p) != side) continue;
        const int f = sq_file(s), r = sq_rank(s);
        switch (piece_type(p)) {
        case PAWN: {
            const int dir = 8 * side;
            const int to = s + dir;
            if (to < 0 || to > 63) break;
            const bool promotes = sq_rank(to) == 7 || sq_rank(to) == 0;
            if (b[to] == 0 && (!captures_only || promotes)) {
                add_pawn(s, to, 0);
                const int start_rank = side == WHT ? 1 : 6;
                if (!captures_only && r == start_rank && b[to + dir] == 0) add(s, to + dir, MF_DOUBLE);
            }
            for (int df = -1; df <= 1; df += 2) {
                int nf = f + df;
                if (nf < 0 || nf > 7) continue;
                int t = to + df;
                if (piece_side(b[t]) == -side) add_pawn(s, t, MF_CAPTURE);
                else if (t == ep) add(s, t, MF_CAPTURE | MF_EP);
            }
            break;
        }
        case KNIGHT:
            for (auto &d : KN) {
                int nf = f + d[0], nr = r + d[1];
                if (!on_board(nf, nr)) continue;
                int t = nr * 8 + nf;
                int8_t q = b[t];
                if (piece_side(q) == side) continue;
                if (q) add(s, t, MF_CAPTURE);
                else if (!captures_only) add(s, t, 0);
            }
            break;
        case KING:
            for (auto &d : KG) {
                int nf = f + d[0], nr = r + d[1];
                if (!on_board(nf, nr)) continue;
                int t = nr * 8 + nf;
                int8_t q = b[t];
                if (piece_side(q) == side) continue;
                if (q) add(s, t, MF_CAPTURE);
                else if (!captures_only) add(s, t, 0);
            }
            if (!captures_only) {
                const int home = side == WHT ? 4 : 60;
                const uint8_t ks = side == WHT ? 1 : 4, qs = side == WHT ? 2 : 8;
                if (s == home && (castle & (ks | qs)) && !attacked(home, -side)) {
                    if ((castle & ks) && b[home + 1] == 0 && b[home + 2] == 0 && b[home + 3] == ROOK * side &&
                        !attacked(home + 1, -side) && !attacked(home + 2, -side))
                        add(s, home + 2, MF_CASTLE);
                    if ((castle & qs) && b[home - 1] == 0 && b[home - 2] == 0 && b[home - 3] == 0 &&
                        b[home - 4] == ROOK * side && !attacked(home - 1, -side) && !attacked(home - 2, -side))
                        add(s, home - 2, MF_CASTLE);
                }
            }
            break;
        default: {
            const int t = piece_type(p);
            for (int dset = 0; dset < 2; ++dset) {
                if (dset == 0 && t == ROOK) continue;
                if (dset == 1 && t == BISHOP) continue;
                const int8_t (*dirs)[2] = dset == 0 ? DIAG : ORTH;
                for (int i = 0; i < 4; ++i) {
                    int nf = f + dirs[i][0], nr = r + dirs[i][1];
                    while (on_board(nf, nr)) {
                        int to = nr * 8 + nf;
                        int8_t q = b[to];
                        if (q) {
                            if (piece_side(q) != side) add(s, to, MF_CAPTURE);
                            break;
                        }
                        if (!captures_only) add(s, to, 0);
                        nf += dirs[i][0];
                        nr += dirs[i][1];
                    }
                }
            }
            break;
        }
        }
    }
    return n;
}

void Pos::make(const Move &m, Undo &u) {
    u.captured = b[m.to];
    u.castle = castle;
    u.ep = ep;
    u.half = half;
    u.hash = hash;

    const int8_t piece = b[m.from];
    hash ^= zp(piece, m.from);
    if (m.flags & MF_EP) {
        int cs = m.to - 8 * side;
        u.captured = b[cs];
        hash ^= zp(b[cs], cs);
        b[cs] = 0;
    } else if (b[m.to]) {
        hash ^= zp(b[m.to], m.to);
    }
    b[m.from] = 0;
    const int8_t np = m.promo ? (int8_t)(m.promo * side) : piece;
    b[m.to] = np;
    hash ^= zp(np, m.to);

    if (m.flags & MF_CASTLE) {
        int rf, rt;
        if (m.to > m.from) { rf = m.from + 3; rt = m.from + 1; }
        else { rf = m.from - 4; rt = m.from - 1; }
        int8_t rook = b[rf];
        b[rf] = 0;
        b[rt] = rook;
        hash ^= zp(rook, rf) ^ zp(rook, rt);
    }
    if (piece_type(piece) == KING) ksq[side == WHT ? 0 : 1] = m.to;

    hash ^= ZCASTLE[castle];
    castle &= castle_mask(m.from) & castle_mask(m.to);
    hash ^= ZCASTLE[castle];

    if (ep >= 0) hash ^= ZEP[sq_file(ep)];
    ep = (m.flags & MF_DOUBLE) ? (int8_t)(m.from + 8 * side) : (int8_t)-1;
    if (ep >= 0) hash ^= ZEP[sq_file(ep)];

    half = (piece_type(piece) == PAWN || u.captured) ? 0 : (uint8_t)(half < 255 ? half + 1 : 255);
    if (side == BLK) ++full;
    side = -side;
    hash ^= ZSIDE;
}

void Pos::unmake(const Move &m, const Undo &u) {
    side = -side;
    if (side == BLK) --full;
    const int8_t moved = m.promo ? (int8_t)(PAWN * side) : b[m.to];
    b[m.from] = moved;
    if (m.flags & MF_EP) {
        b[m.to] = 0;
        b[m.to - 8 * side] = u.captured;
    } else {
        b[m.to] = u.captured;
    }
    if (m.flags & MF_CASTLE) {
        int rf, rt;
        if (m.to > m.from) { rf = m.from + 3; rt = m.from + 1; }
        else { rf = m.from - 4; rt = m.from - 1; }
        b[rf] = b[rt];
        b[rt] = 0;
    }
    if (piece_type(moved) == KING) ksq[side == WHT ? 0 : 1] = m.from;
    castle = u.castle;
    ep = u.ep;
    half = u.half;
    hash = u.hash;
}

bool Pos::make_legal(const Move &m, Undo &u) {
    make(m, u);
    const int8_t mover = -side;
    if (attacked(ksq[mover == WHT ? 0 : 1], side)) {
        unmake(m, u);
        return false;
    }
    return true;
}

int Pos::legal(Move *out) const {
    Move all[kMaxMoves];
    int n = gen(all);
    int k = 0;
    Pos tmp = *this;
    for (int i = 0; i < n; ++i) {
        Undo u;
        if (tmp.make_legal(all[i], u)) {
            out[k++] = all[i];
            tmp.unmake(all[i], u);
        }
    }
    return k;
}

bool find_legal(const Pos &p, uint16_t packed, Move &out) {
    Move ms[kMaxMoves];
    int n = p.legal(ms);
    for (int i = 0; i < n; ++i)
        if (ms[i].pack() == packed) { out = ms[i]; return true; }
    return false;
}

void move_name(const Pos &p, const Move &m, char *out, size_t len) {
    char s[16];
    int k = 0;
    const int pt = piece_type(p.b[m.from]);
    if (m.flags & MF_CASTLE) {
        k = snprintf(s, sizeof s, "%s", m.to > m.from ? "O-O" : "O-O-O");
    } else {
        if (pt != PAWN) {
            s[k++] = "  NBRQK"[pt];
            Move ms[kMaxMoves];
            int n = p.legal(ms);
            bool other = false, same_file = false, same_rank = false;
            for (int i = 0; i < n; ++i) {
                if (ms[i].to != m.to || ms[i].from == m.from || piece_type(p.b[ms[i].from]) != pt) continue;
                other = true;
                if (sq_file(ms[i].from) == sq_file(m.from)) same_file = true;
                if (sq_rank(ms[i].from) == sq_rank(m.from)) same_rank = true;
            }
            if (other) {
                if (!same_file) s[k++] = (char)('a' + sq_file(m.from));
                else if (!same_rank) s[k++] = (char)('1' + sq_rank(m.from));
                else { s[k++] = (char)('a' + sq_file(m.from)); s[k++] = (char)('1' + sq_rank(m.from)); }
            }
        } else if (m.flags & MF_CAPTURE) {
            s[k++] = (char)('a' + sq_file(m.from));
        }
        if (m.flags & MF_CAPTURE) s[k++] = 'x';
        s[k++] = (char)('a' + sq_file(m.to));
        s[k++] = (char)('1' + sq_rank(m.to));
        if (m.promo) { s[k++] = '='; s[k++] = "  NBRQK"[m.promo]; }
        s[k] = 0;
    }
    Pos after = p;
    Undo u;
    after.make(m, u);
    if (after.in_check()) {
        Move ms[kMaxMoves];
        s[k++] = after.legal(ms) == 0 ? '#' : '+';
        s[k] = 0;
    }
    snprintf(out, len, "%s", s);
}

bool insufficient_material(const Pos &p) {
    int minors = 0, bishops_sq_color[2] = {0, 0}, others = 0, bishops = 0;
    for (int s = 0; s < 64; ++s) {
        int t = piece_type(p.b[s]);
        if (t == 0 || t == KING) continue;
        if (t == KNIGHT) ++minors;
        else if (t == BISHOP) { ++minors; ++bishops; ++bishops_sq_color[(sq_file(s) + sq_rank(s)) & 1]; }
        else ++others;
    }
    if (others) return false;
    if (minors <= 1) return true;
    // Only bishops, all on the same colour of square.
    return bishops == minors && (bishops_sq_color[0] == 0 || bishops_sq_color[1] == 0);
}
