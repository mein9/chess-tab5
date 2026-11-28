// PC test for the chess rules (main/chess.cpp). Counts every legal move
// sequence to a fixed depth from well-known positions and compares with the
// published counts; also checks that make/unmake and the position hash stay
// consistent, and that move names come out right.
//
// Build and run (g++):  g++ -O2 -std=c++17 -I../main perft.cpp ../main/chess.cpp -o perft && ./perft

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "chess.h"

static int failures = 0;

static bool load_fen(Pos &p, const char *fen) {
    p.start();
    memset(p.b, 0, sizeof p.b);
    int rank = 7, file = 0;
    const char *c = fen;
    for (; *c && *c != ' '; ++c) {
        if (*c == '/') { --rank; file = 0; continue; }
        if (*c >= '1' && *c <= '8') { file += *c - '0'; continue; }
        const char *pcs = "PNBRQK";
        const char *f = strchr(pcs, *c >= 'a' ? *c - 32 : *c);
        if (!f) return false;
        int8_t t = (int8_t)(f - pcs + 1);
        int sq = rank * 8 + file++;
        p.b[sq] = *c >= 'a' ? -t : t;
        if (t == KING) p.ksq[*c >= 'a' ? 1 : 0] = (uint8_t)sq;
    }
    ++c;
    p.side = *c == 'w' ? WHT : BLK;
    c += 2;
    p.castle = 0;
    for (; *c && *c != ' '; ++c) {
        if (*c == 'K') p.castle |= 1;
        if (*c == 'Q') p.castle |= 2;
        if (*c == 'k') p.castle |= 4;
        if (*c == 'q') p.castle |= 8;
    }
    ++c;
    p.ep = -1;
    if (*c != '-') { p.ep = (int8_t)((c[1] - '1') * 8 + (c[0] - 'a')); c += 2; } else ++c;
    p.half = 0;
    p.full = 1;
    if (*c == ' ') { p.half = (uint8_t)atoi(c + 1); }
    p.hash = p.compute_hash();
    return true;
}

static uint64_t perft(Pos &p, int depth) {
    Move ms[kMaxMoves];
    int n = p.gen(ms);
    uint64_t total = 0;
    for (int i = 0; i < n; ++i) {
        Pos before = p;
        Undo u;
        if (!p.make_legal(ms[i], u)) {
            if (memcmp(&before, &p, sizeof p) != 0) { printf("  illegal move not undone\n"); ++failures; exit(1); }
            continue;
        }
        if (p.hash != p.compute_hash()) {
            printf("  hash mismatch after %d->%d\n", ms[i].from, ms[i].to);
            ++failures;
            exit(1);
        }
        total += depth <= 1 ? 1 : perft(p, depth - 1);
        p.unmake(ms[i], u);
        if (memcmp(before.b, p.b, 64) || before.side != p.side || before.castle != p.castle || before.ep != p.ep ||
            before.half != p.half || before.full != p.full || before.hash != p.hash ||
            memcmp(before.ksq, p.ksq, 2)) {
            printf("  unmake didn't restore the position after %d->%d\n", ms[i].from, ms[i].to);
            ++failures;
            exit(1);
        }
    }
    return total;
}

struct Case { const char *name, *fen; int depth; uint64_t expect[6]; };

static void check_name(const char *fen, const char *uci, const char *expect) {
    Pos p;
    load_fen(p, fen);
    int from = (uci[1] - '1') * 8 + (uci[0] - 'a'), to = (uci[3] - '1') * 8 + (uci[2] - 'a');
    int promo = 0;
    if (uci[4]) promo = (int)(strchr(" pnbrqk", uci[4]) - " pnbrqk");
    Move ms[kMaxMoves];
    int n = p.legal(ms);
    for (int i = 0; i < n; ++i) {
        if (ms[i].from == from && ms[i].to == to && ms[i].promo == promo) {
            char name[16];
            move_name(p, ms[i], name, sizeof name);
            bool ok = strcmp(name, expect) == 0;
            printf("  name %-6s -> %-8s %s\n", uci, name, ok ? "ok" : "WRONG");
            if (!ok) ++failures;
            return;
        }
    }
    printf("  name %s: move not found as legal  WRONG\n", uci);
    ++failures;
}

int main() {
    const Case cases[] = {
        {"start", "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", 5, {20, 400, 8902, 197281, 4865609}},
        {"kiwipete", "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", 4,
         {48, 2039, 97862, 4085603}},
        {"pos3", "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1", 5, {14, 191, 2812, 43238, 674624}},
        {"pos4", "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1", 4, {6, 264, 9467, 422333}},
        {"pos5", "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8", 4, {44, 1486, 62379, 2103487}},
        {"pos6", "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10", 4,
         {46, 2079, 89890, 3894594}},
    };
    for (const Case &c : cases) {
        Pos p;
        load_fen(p, c.fen);
        printf("%s\n", c.name);
        for (int d = 1; d <= c.depth; ++d) {
            uint64_t got = perft(p, d);
            bool ok = got == c.expect[d - 1];
            printf("  depth %d: %llu %s\n", d, (unsigned long long)got, ok ? "ok" : "WRONG");
            if (!ok) { printf("    expected %llu\n", (unsigned long long)c.expect[d - 1]); ++failures; }
        }
    }

    printf("move names\n");
    const char *start = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
    check_name(start, "g1f3", "Nf3");
    check_name(start, "e2e4", "e4");
    check_name("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1", "e1g1", "O-O");
    check_name("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1", "e1c1", "O-O-O");
    check_name("4k3/8/8/8/8/8/4K3/R6R w - - 0 1", "a1d1", "Rad1");
    check_name("4k3/8/8/8/8/8/4K3/R6R w - - 0 1", "h1f1", "Rhf1");
    check_name("4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1", "e5d6", "exd6");
    check_name("6k1/4P3/8/8/8/8/8/4K3 w - - 0 1", "e7e8q", "e8=Q+");
    check_name("6k1/5ppp/8/8/8/8/8/R3K3 w Q - 0 1", "a1a8", "Ra8#");
    check_name("rnbqkbnr/pppp1ppp/8/4p3/6P1/5P2/PPPPP2P/RNBQKBNR b KQkq - 0 2", "d8h4", "Qh4#");
    check_name("4k3/8/8/8/8/2N3N1/8/4K3 w - - 0 1", "c3e4", "Nce4");
    check_name("4k3/8/8/8/1N6/8/1N6/4K3 w - - 0 1", "b2d3", "N2d3");

    printf("\n%s\n", failures ? "SOME CHECKS FAILED" : "ALL CHECKS PASSED");
    return failures ? 1 : 0;
}
