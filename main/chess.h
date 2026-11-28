// Chess rules: board, legal moves, check / mate / draw, and move names.
//
// Squares are 0..63, a1 = 0, b1 = 1 ... h8 = 63. Pieces are signed:
// positive = White, negative = Black, 0 = empty.
#pragma once

#include <stdint.h>
#include <stddef.h>

enum : int8_t { EMPTY = 0, PAWN = 1, KNIGHT, BISHOP, ROOK, QUEEN, KING };
constexpr int8_t WHT = 1, BLK = -1;

enum : uint8_t { MF_CAPTURE = 1, MF_EP = 2, MF_CASTLE = 4, MF_DOUBLE = 8 };

struct Move {
    uint8_t from = 0, to = 0;
    uint8_t promo = 0;      // piece type to promote to, 0 if none
    uint8_t flags = 0;
    bool operator==(const Move &o) const { return from == o.from && to == o.to && promo == o.promo; }
    bool is_null() const { return from == 0 && to == 0; }
    uint16_t pack() const { return (uint16_t)(from | (to << 6) | ((promo & 7) << 12)); }
};

struct Undo {
    int8_t   captured;
    uint8_t  castle;
    int8_t   ep;
    uint8_t  half;
    uint64_t hash;
};

constexpr int kMaxMoves = 256;

struct Pos {
    int8_t   b[64];
    int8_t   side;        // WHT or BLK to move
    uint8_t  castle;      // 1 = White O-O, 2 = White O-O-O, 4 = Black O-O, 8 = Black O-O-O
    int8_t   ep;          // en-passant target square, -1 if none
    uint8_t  half;        // half-moves since the last capture or pawn move
    uint16_t full;        // move number
    uint8_t  ksq[2];      // king squares [0] = White, [1] = Black
    uint64_t hash;

    void start();
    bool attacked(int sq, int8_t by) const;
    bool in_check() const { return attacked(ksq[side == WHT ? 0 : 1], -side); }

    // Pseudo-legal moves (may leave the king in check). Returns the count.
    int gen(Move *out, bool captures_only = false) const;
    // Legal moves only.
    int legal(Move *out) const;

    void make(const Move &m, Undo &u);
    void unmake(const Move &m, const Undo &u);
    // Makes the move and returns true if it was legal; otherwise undoes it.
    bool make_legal(const Move &m, Undo &u);

    uint64_t compute_hash() const;
};

inline int sq_file(int s) { return s & 7; }
inline int sq_rank(int s) { return s >> 3; }
inline int8_t piece_type(int8_t p) { return p < 0 ? -p : p; }
inline int8_t piece_side(int8_t p) { return p > 0 ? WHT : p < 0 ? BLK : 0; }

// Finds the legal move matching a packed move. False if it isn't legal here.
bool find_legal(const Pos &p, uint16_t packed, Move &out);

// Standard algebraic name, e.g. "Nf3", "exd5", "O-O", "e8=Q#".
void move_name(const Pos &p, const Move &m, char *out, size_t len);

bool insufficient_material(const Pos &p);
