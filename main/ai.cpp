#include "ai.h"

#include <string.h>
#include <algorithm>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

namespace {

const char *TAG = "chess_ai";

constexpr int INF = 32000;
constexpr int MATE = 30000;
constexpr int MATE_TH = MATE - 500;
constexpr int kMaxPly = 48;
constexpr int kMaxHist = 1200;

const int VAL[7] = {0, 100, 320, 330, 500, 900, 0};

// Piece-square tables, from White's side, a8 first (as you'd see the board).
const int8_t PST_P[64] = {
     0,  0,  0,  0,  0,  0,  0,  0,
    50, 50, 50, 50, 50, 50, 50, 50,
    10, 10, 20, 30, 30, 20, 10, 10,
     5,  5, 10, 25, 25, 10,  5,  5,
     0,  0,  0, 20, 20,  0,  0,  0,
     5, -5,-10,  0,  0,-10, -5,  5,
     5, 10, 10,-20,-20, 10, 10,  5,
     0,  0,  0,  0,  0,  0,  0,  0};
const int8_t PST_N[64] = {
   -50,-40,-30,-30,-30,-30,-40,-50,
   -40,-20,  0,  0,  0,  0,-20,-40,
   -30,  0, 10, 15, 15, 10,  0,-30,
   -30,  5, 15, 20, 20, 15,  5,-30,
   -30,  0, 15, 20, 20, 15,  0,-30,
   -30,  5, 10, 15, 15, 10,  5,-30,
   -40,-20,  0,  5,  5,  0,-20,-40,
   -50,-40,-30,-30,-30,-30,-40,-50};
const int8_t PST_B[64] = {
   -20,-10,-10,-10,-10,-10,-10,-20,
   -10,  0,  0,  0,  0,  0,  0,-10,
   -10,  0,  5, 10, 10,  5,  0,-10,
   -10,  5,  5, 10, 10,  5,  5,-10,
   -10,  0, 10, 10, 10, 10,  0,-10,
   -10, 10, 10, 10, 10, 10, 10,-10,
   -10,  5,  0,  0,  0,  0,  5,-10,
   -20,-10,-10,-10,-10,-10,-10,-20};
const int8_t PST_R[64] = {
     0,  0,  0,  0,  0,  0,  0,  0,
     5, 10, 10, 10, 10, 10, 10,  5,
    -5,  0,  0,  0,  0,  0,  0, -5,
    -5,  0,  0,  0,  0,  0,  0, -5,
    -5,  0,  0,  0,  0,  0,  0, -5,
    -5,  0,  0,  0,  0,  0,  0, -5,
    -5,  0,  0,  0,  0,  0,  0, -5,
     0,  0,  0,  5,  5,  0,  0,  0};
const int8_t PST_Q[64] = {
   -20,-10,-10, -5, -5,-10,-10,-20,
   -10,  0,  0,  0,  0,  0,  0,-10,
   -10,  0,  5,  5,  5,  5,  0,-10,
    -5,  0,  5,  5,  5,  5,  0, -5,
     0,  0,  5,  5,  5,  5,  0, -5,
   -10,  5,  5,  5,  5,  5,  0,-10,
   -10,  0,  5,  0,  0,  0,  0,-10,
   -20,-10,-10, -5, -5,-10,-10,-20};
const int8_t PST_K_MID[64] = {
   -30,-40,-40,-50,-50,-40,-40,-30,
   -30,-40,-40,-50,-50,-40,-40,-30,
   -30,-40,-40,-50,-50,-40,-40,-30,
   -30,-40,-40,-50,-50,-40,-40,-30,
   -20,-30,-30,-40,-40,-30,-30,-20,
   -10,-20,-20,-20,-20,-20,-20,-10,
    20, 20,  0,  0,  0,  0, 20, 20,
    20, 30, 10,  0,  0, 10, 30, 20};
const int8_t PST_K_END[64] = {
   -50,-40,-30,-20,-20,-30,-40,-50,
   -30,-20,-10,  0,  0,-10,-20,-30,
   -30,-10, 20, 30, 30, 20,-10,-30,
   -30,-10, 30, 40, 40, 30,-10,-30,
   -30,-10, 30, 40, 40, 30,-10,-30,
   -30,-10, 20, 30, 30, 20,-10,-30,
   -30,-30,  0,  0,  0,  0,-30,-30,
   -50,-30,-30,-30,-30,-30,-30,-50};
const int8_t *const PST[7] = {nullptr, PST_P, PST_N, PST_B, PST_R, PST_Q, nullptr};

struct TTE {
    uint64_t key;
    uint16_t move;
    int16_t  score;
    int8_t   depth;
    uint8_t  flag;      // 0 = empty, 1 = exact, 2 = lower bound, 3 = upper bound
};
constexpr uint32_t kTTSize = 1u << 18;   // 4 MB in PSRAM

struct Search {
    Pos      pos;
    uint64_t hist[kMaxHist + kMaxPly];
    int      nhist = 0;
    TTE     *tt = nullptr;
    Move     killers[kMaxPly][2];
    int      history[64][64];
    // Per-ply move/score scratch buffers live in PSRAM here instead of the
    // FreeRTOS task stack (saves ~100 KB of stack across deep search/qsearch).
    Move     ply_moves[kMaxPly][kMaxMoves];
    int      ply_scores[kMaxPly][kMaxMoves];
    uint32_t nodes = 0;
    int64_t  deadline = 0;
    bool     can_stop = false;
    volatile bool stop = false;
    volatile bool cancel = false;

    int eval() const {
        int mg = 0, eg = 0, phase = 0, bishops[2] = {0, 0};
        for (int s = 0; s < 64; ++s) {
            int8_t p = pos.b[s];
            if (!p) continue;
            int t = piece_type(p);
            int idx = p > 0 ? (7 - sq_rank(s)) * 8 + sq_file(s) : sq_rank(s) * 8 + sq_file(s);
            int sign = p > 0 ? 1 : -1;
            if (t == KING) {
                mg += sign * PST_K_MID[idx];
                eg += sign * PST_K_END[idx];
                continue;
            }
            int v = VAL[t] + PST[t][idx];
            mg += sign * v;
            eg += sign * v;
            if (t == KNIGHT || t == BISHOP) phase += 1;
            else if (t == ROOK) phase += 2;
            else if (t == QUEEN) phase += 4;
            if (t == BISHOP) ++bishops[p > 0 ? 0 : 1];
        }
        if (phase > 24) phase = 24;
        int score = (mg * phase + eg * (24 - phase)) / 24;
        if (bishops[0] >= 2) score += 30;
        if (bishops[1] >= 2) score -= 30;
        return score * pos.side;
    }

    bool time_up() {
        if (cancel) return true;
        return can_stop && esp_timer_get_time() > deadline;
    }

    bool repeated() const {
        for (int i = nhist - 2; i >= 0 && i >= nhist - pos.half; i -= 2)
            if (hist[i] == pos.hash) return true;
        return false;
    }

    int score_move(const Move &m, const Move &ttm, int ply) const {
        if (m == ttm) return 1000000;
        if (m.flags & MF_CAPTURE) {
            int victim = (m.flags & MF_EP) ? (int)PAWN : (int)piece_type(pos.b[m.to]);
            return 100000 + VAL[victim] * 10 - VAL[piece_type(pos.b[m.from])] / 10;
        }
        if (m.promo) return 90000 + m.promo;
        if (ply < kMaxPly) {
            if (m == killers[ply][0]) return 80000;
            if (m == killers[ply][1]) return 70000;
        }
        return history[m.from][m.to];
    }

    static void pick(Move *ms, int *sc, int n, int i) {
        int best = i;
        for (int j = i + 1; j < n; ++j)
            if (sc[j] > sc[best]) best = j;
        if (best != i) { std::swap(ms[i], ms[best]); std::swap(sc[i], sc[best]); }
    }

    int qsearch(int alpha, int beta, int ply) {
        if ((++nodes & 1023) == 0 && time_up()) stop = true;
        if (stop) return 0;
        const bool chk = pos.in_check();
        int best = -INF;
        if (!chk) {
            best = eval();
            if (best >= beta) return best;
            if (best > alpha) alpha = best;
        }
        if (ply >= kMaxPly - 1) return chk ? eval() : best;

        Move *ms = ply_moves[ply];
        int  *sc = ply_scores[ply];
        // When in check, search all evasions; standing pat while in check misses mates.
        int n = pos.gen(ms, !chk);
        Move none;
        for (int i = 0; i < n; ++i) sc[i] = score_move(ms[i], none, kMaxPly);
        int legal = 0;
        for (int i = 0; i < n; ++i) {
            pick(ms, sc, n, i);
            Undo u;
            if (!pos.make_legal(ms[i], u)) continue;
            ++legal;
            int s = -qsearch(-beta, -alpha, ply + 1);
            pos.unmake(ms[i], u);
            if (stop) return 0;
            if (s > best) best = s;
            if (s > alpha) alpha = s;
            if (alpha >= beta) break;
        }
        if (chk && legal == 0) return -MATE + ply;
        return best;
    }

    int search(int depth, int alpha, int beta, int ply) {
        if ((++nodes & 1023) == 0 && time_up()) stop = true;
        if (stop) return 0;
        if (ply > 0 && (pos.half >= 100 || repeated() || insufficient_material(pos))) return 0;
        if (ply >= kMaxPly - 2) return eval();

        const bool chk = pos.in_check();
        if (chk) ++depth;
        if (depth <= 0) return qsearch(alpha, beta, ply);

        TTE *ep = tt ? &tt[pos.hash & (kTTSize - 1)] : nullptr;
        Move ttm;
        if (ep && ep->flag != 0 && ep->key == pos.hash) {
            Move tm;
            tm.from = ep->move & 63;
            tm.to = (ep->move >> 6) & 63;
            tm.promo = (ep->move >> 12) & 7;
            ttm = tm;
            if (ply > 0 && ep->depth >= depth) {
                int s = ep->score;
                if (s > MATE_TH) s -= ply;
                else if (s < -MATE_TH) s += ply;
                if (ep->flag == 1) return s;
                if (ep->flag == 2 && s >= beta) return s;
                if (ep->flag == 3 && s <= alpha) return s;
            }
        }

        Move *ms = ply_moves[ply];
        int  *sc = ply_scores[ply];
        int n = pos.gen(ms);
        for (int i = 0; i < n; ++i) sc[i] = score_move(ms[i], ttm, ply);

        const int orig_alpha = alpha;
        int best = -INF, legal = 0;
        Move bestm;
        for (int i = 0; i < n; ++i) {
            pick(ms, sc, n, i);
            const Move &m = ms[i];
            const bool push_hist = nhist < kMaxHist + kMaxPly - 1;
            if (push_hist) hist[nhist] = pos.hash;
            Undo u;
            if (!pos.make_legal(m, u)) continue;
            if (push_hist) ++nhist;
            ++legal;
            const bool quiet = !(m.flags & MF_CAPTURE) && !m.promo;
            int s;
            if (legal == 1) {
                s = -search(depth - 1, -beta, -alpha, ply + 1);
            } else {
                if (depth >= 3 && legal > 4 && quiet && !chk && !pos.in_check())
                    s = -search(depth - 2, -alpha - 1, -alpha, ply + 1);
                else
                    s = alpha + 1;
                if (s > alpha) s = -search(depth - 1, -alpha - 1, -alpha, ply + 1);
                if (s > alpha && s < beta) s = -search(depth - 1, -beta, -alpha, ply + 1);
            }
            if (push_hist) --nhist;
            pos.unmake(m, u);
            if (stop) return 0;
            if (s > best) { best = s; bestm = m; }
            if (s > alpha) {
                alpha = s;
                if (alpha >= beta) {
                    if (quiet && ply < kMaxPly) {
                        if (!(killers[ply][0] == m)) { killers[ply][1] = killers[ply][0]; killers[ply][0] = m; }
                        history[m.from][m.to] += depth * depth;
                        if (history[m.from][m.to] > 60000) for (auto &r : history) for (auto &v : r) v /= 2;
                    }
                    break;
                }
            }
        }
        if (legal == 0) return chk ? -MATE + ply : 0;

        if (ep) {
            int st = best;
            if (st > MATE_TH) st += ply;
            else if (st < -MATE_TH) st -= ply;
            ep->key = pos.hash;
            ep->move = bestm.pack();
            ep->score = (int16_t)st;
            ep->depth = (int8_t)(depth > 127 ? 127 : depth);
            ep->flag = best <= orig_alpha ? 3 : best >= beta ? 2 : 1;
        }
        return best;
    }

    // Scores every root move at a fixed depth, then picks one of the good
    // ones at random. Used for the easy level, so it plays like a beginner.
    Move pick_loosely(int depth, int margin) {
        Move ms[kMaxMoves];
        int n = pos.legal(ms);
        int sc[kMaxMoves];
        int best = -INF, done = 0;
        for (int i = 0; i < n; ++i) {
            Undo u;
            hist[nhist++] = pos.hash;
            pos.make(ms[i], u);
            sc[i] = -search(depth - 1, -INF, INF, 1);
            pos.unmake(ms[i], u);
            --nhist;
            if (stop) break;
            best = std::max(best, sc[i]);
            ++done;
        }
        if (n == 0) return Move{};
        if (done == 0) return ms[esp_random() % n];
        n = done;     // ran out of time: choose among the moves looked at
        Move ok[kMaxMoves];
        int k = 0;
        for (int i = 0; i < n; ++i)
            if (sc[i] >= best - margin || sc[i] > MATE_TH) ok[k++] = ms[i];
        // Always take a mate in one if there is one.
        for (int i = 0; i < n; ++i)
            if (sc[i] > MATE_TH) return ms[i];
        return ok[esp_random() % k];
    }

    Move think(Level lvl) {
        memset(killers, 0, sizeof killers);
        memset(history, 0, sizeof history);
        nodes = 0;
        stop = false;
        can_stop = false;

        if (lvl == Level::Easy) {
            deadline = esp_timer_get_time() + 2000000;
            can_stop = true;
            return pick_loosely(2, 140);
        }

        const int max_depth = lvl == Level::Medium ? 4 : 64;
        const int64_t budget = lvl == Level::Medium ? 1500000 : 4000000;
        const int64_t t0 = esp_timer_get_time();
        deadline = t0 + budget;

        Move root[kMaxMoves];
        int n = pos.legal(root);
        if (n == 0) return Move{};
        if (n == 1) return root[0];
        // Start with captures first, roughly.
        int rs[kMaxMoves];
        Move none;
        for (int i = 0; i < n; ++i) rs[i] = score_move(root[i], none, 0);
        for (int i = 0; i < n; ++i) pick(root, rs, n, i);

        Move best_move = root[0];
        for (int depth = 1; depth <= max_depth; ++depth) {
            can_stop = depth > 1;
            int alpha = -INF, beta = INF;
            Move iter_best = root[0];
            int iter_score = -INF;
            int idx_best = 0;
            for (int i = 0; i < n; ++i) {
                Undo u;
                hist[nhist++] = pos.hash;
                pos.make(root[i], u);
                int s;
                if (i == 0) s = -search(depth - 1, -beta, -alpha, 1);
                else {
                    s = -search(depth - 1, -alpha - 1, -alpha, 1);
                    if (s > alpha && !stop) s = -search(depth - 1, -beta, -alpha, 1);
                }
                pos.unmake(root[i], u);
                --nhist;
                if (stop) break;
                if (s > iter_score) { iter_score = s; iter_best = root[i]; idx_best = i; }
                if (s > alpha) alpha = s;
            }
            if (stop) {
                // The first move searched (last depth's best) was finished and
                // something better turned up: that's still worth playing.
                if (iter_score > -INF && !(iter_best == root[0])) best_move = iter_best;
                break;
            }
            best_move = iter_best;
            // Best move first for the next, deeper pass.
            Move bm = root[idx_best];
            memmove(&root[1], &root[0], idx_best * sizeof(Move));
            root[0] = bm;
            ESP_LOGI(TAG, "depth %d score %d nodes %lu", depth, iter_score, (unsigned long)nodes);
            if (iter_score > MATE_TH || iter_score < -MATE_TH) break;
            // Not enough time left for another, deeper pass.
            if (esp_timer_get_time() - t0 > budget / 2) break;
        }
        return best_move;
    }
};

Search *s_search = nullptr;
SemaphoreHandle_t s_go = nullptr;
bool s_ready = false;
volatile bool s_busy = false;
volatile uint32_t s_req_id = 0, s_done_id = 0;
Level s_level = Level::Medium;
Move s_result;

void ai_task(void *) {
    for (;;) {
        xSemaphoreTake(s_go, portMAX_DELAY);
        Move m = s_search->think(s_level);
        if (!s_search->cancel) {
            s_result = m;
            __sync_synchronize();
            s_done_id = s_req_id;
        }
        __sync_synchronize();
        s_busy = false;
    }
}

} // namespace

void ai_start() {
    s_search = (Search *)heap_caps_calloc(1, sizeof(Search), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_search) s_search = (Search *)calloc(1, sizeof(Search));
    if (!s_search) {
        ESP_LOGE(TAG, "failed to allocate AI search state");
        return;
    }
    s_search->tt = (TTE *)heap_caps_calloc(kTTSize, sizeof(TTE), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_search->tt) ESP_LOGW(TAG, "running AI without transposition table (no PSRAM)");
    s_go = xSemaphoreCreateBinary();
    if (!s_go) {
        ESP_LOGE(TAG, "failed to create AI semaphore");
        return;
    }
    // Move/score buffers live in PSRAM, so 32 KB is ample with plenty of headroom.
    if (xTaskCreatePinnedToCore(ai_task, "ai", 32 * 1024, nullptr, 3, nullptr, 1) == pdPASS ||
        xTaskCreatePinnedToCore(ai_task, "ai", 16 * 1024, nullptr, 3, nullptr, 1) == pdPASS) {
        s_ready = true;
    } else {
        ESP_LOGE(TAG, "failed to start AI task");
    }
}

void ai_cancel() {
    if (!s_ready || !s_busy) return;
    s_search->cancel = true;
    while (s_busy) vTaskDelay(1);
}

void ai_clear_tt() {
    if (!s_search || !s_search->tt) return;
    ai_cancel();
    memset(s_search->tt, 0, kTTSize * sizeof(TTE));
}

void ai_request(const Pos &p, const uint64_t *hist, int nhist, Level lvl, uint32_t id) {
    if (!s_ready) return;
    ai_cancel();
    if (nhist > kMaxHist) { hist += nhist - kMaxHist; nhist = kMaxHist; }
    s_search->pos = p;
    memcpy(s_search->hist, hist, nhist * sizeof(uint64_t));
    s_search->nhist = nhist;
    s_search->cancel = false;
    s_level = lvl;
    s_req_id = id;
    s_busy = true;
    __sync_synchronize();
    xSemaphoreGive(s_go);
}

bool ai_result(uint32_t id, Move &out) {
    if (s_done_id != id) return false;
    __sync_synchronize();
    out = s_result;
    return true;
}
