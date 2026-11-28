#include "ui.h"

#include <M5Unified.h>
#include <math.h>
#include <string.h>
#include <algorithm>

#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"

#include "ai.h"
#include "chess.h"
#include "save.h"

namespace {

const char *TAG = "chess_ui";

// ---------------------------------------------------------------- colours
constexpr uint32_t BG       = 0x12161Cu;
constexpr uint32_t PANEL    = 0x1C232Cu;
constexpr uint32_t PANEL_HI = 0x2A3644u;
constexpr uint32_t LINE     = 0x34414Fu;
constexpr uint32_t TEXT     = 0xECEFF3u;
constexpr uint32_t MUTED    = 0x95A2B0u;
constexpr uint32_t ACCENT   = 0x3AA0FFu;
constexpr uint32_t GOOD     = 0x3DDC84u;
constexpr uint32_t WARN     = 0xFFB020u;
constexpr uint32_t BAD      = 0xFF5A5Au;

constexpr uint32_t SQ_LIGHT = 0xEED8B4u;
constexpr uint32_t SQ_DARK  = 0xB4875Fu;
constexpr uint32_t SQ_LIGHT_LAST = 0xF2E27Au;
constexpr uint32_t SQ_DARK_LAST  = 0xD2B84Au;
constexpr uint32_t SQ_SEL   = 0x6FB3F2u;
constexpr uint32_t SQ_CHECK = 0xE5534Bu;
constexpr uint32_t HINT     = 0x2E7DFFu;

M5Canvas cv;
int W = 1280, H = 720;
int S = 86;                 // square size
int BX = 16, BY = 16;       // board top-left
int PX = 732, PW = 532;     // side panel

Game g;
Status s_status = Status::Playing;
bool s_launcher = false;
bool s_canvas_ok = false;

int  s_sel = -1;            // selected square
Move s_legal[kMaxMoves];
int  s_nlegal = 0;

enum class Think { None, Move, Hint };
Think    s_think = Think::None;
uint32_t s_think_id = 0;
int64_t  s_think_since = 0;
Move     s_hint;
bool     s_have_hint = false;

enum class Overlay { None, NewGame, Promote };
Overlay s_overlay = Overlay::None;
Mode    s_dlg_mode = Mode::YouWhite;
Level   s_dlg_level = Level::Medium;
Move    s_promo_base;       // from/to of the pawn waiting for a promotion choice
bool    s_exit_confirm = false;

int64_t s_beep2_at = 0;
int     s_beep2_freq = 0;
int     s_beep2_ms = 0;

bool s_dirty = true;
bool s_status_dirty = false;

bool game_over() {
    return s_status != Status::Playing && s_status != Status::Check;
}

struct Rect {
    int x, y, w, h;
    bool hit(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

int64_t now_ms() { return esp_timer_get_time() / 1000; }

uint32_t blend(uint32_t a, uint32_t b, int t /* 0..255 toward b */) {
    auto ch = [&](int sh) {
        int x = (a >> sh) & 255, y = (b >> sh) & 255;
        return (uint32_t)((x + (y - x) * t / 255) & 255) << sh;
    };
    return ch(16) | ch(8) | ch(0);
}

// ---------------------------------------------------------------- text
void text(const char *s, int x, int y, const lgfx::IFont *f, uint32_t col, textdatum_t d, float size = 1.0f) {
    cv.setFont(f);
    cv.setTextSize(size);
    cv.setTextColor(col);
    cv.setTextDatum(d);
    cv.drawString(s, x, y);
    cv.setTextSize(1.0f);
}

void button(const Rect &r, const char *label, bool on = false, bool enabled = true) {
    uint32_t bg = !enabled ? PANEL : on ? ACCENT : PANEL_HI;
    cv.fillRoundRect(r.x, r.y, r.w, r.h, 12, bg);
    cv.drawRoundRect(r.x, r.y, r.w, r.h, 12, on ? ACCENT : LINE);
    text(label, r.x + r.w / 2, r.y + r.h / 2 + 1, &fonts::FreeSansBold12pt7b,
         !enabled ? 0x56616Du : on ? 0x08121Cu : TEXT, middle_center, 1.15f);
}

// ---------------------------------------------------------------- pieces
// Each piece is drawn from simple shapes on a 100 x 100 grid. The outline is
// the same shapes drawn a few pixels out in every direction, underneath.
struct Pen {
    float ox, oy, k;
    uint32_t col;
    float X(float u) const { return ox + u * k; }
    float Y(float u) const { return oy + u * k; }

    void circ(float cx, float cy, float r) const { cv.fillCircle(lroundf(X(cx)), lroundf(Y(cy)), lroundf(r * k), col); }
    void ell(float cx, float cy, float rx, float ry) const {
        cv.fillEllipse(lroundf(X(cx)), lroundf(Y(cy)), lroundf(rx * k), lroundf(ry * k), col);
    }
    void rrect(float x, float y, float w, float h, float r) const {
        cv.fillRoundRect(lroundf(X(x)), lroundf(Y(y)), lroundf(w * k), lroundf(h * k), lroundf(r * k), col);
    }
    // Even-odd scanline fill of a polygon given as x,y pairs.
    void poly(const float *pts, int n) const {
        float ymin = 1e9f, ymax = -1e9f;
        for (int i = 0; i < n; ++i) { ymin = std::min(ymin, Y(pts[i * 2 + 1])); ymax = std::max(ymax, Y(pts[i * 2 + 1])); }
        float xs[32];
        for (int y = (int)floorf(ymin); y <= (int)ceilf(ymax); ++y) {
            float sy = y + 0.5f;
            int c = 0;
            for (int i = 0; i < n && c < 32; ++i) {
                float x0 = X(pts[i * 2]), y0 = Y(pts[i * 2 + 1]);
                float x1 = X(pts[((i + 1) % n) * 2]), y1 = Y(pts[((i + 1) % n) * 2 + 1]);
                if ((y0 <= sy && y1 > sy) || (y1 <= sy && y0 > sy)) xs[c++] = x0 + (sy - y0) * (x1 - x0) / (y1 - y0);
            }
            std::sort(xs, xs + c);
            for (int i = 0; i + 1 < c; i += 2) {
                int a = lroundf(xs[i]), b = lroundf(xs[i + 1]);
                if (b > a) cv.drawFastHLine(a, y, b - a, col);
            }
        }
    }
    void line(float x0, float y0, float x1, float y1, float w) const {
        cv.drawWideLine(X(x0), Y(y0), X(x1), Y(y1), std::max(1.0f, w * k), col);
    }
};

void piece_body(int type, const Pen &p) {
    p.rrect(20, 78, 60, 14, 5);   // base, all pieces
    switch (type) {
    case PAWN: {
        static const float b[] = {32, 80, 68, 80, 62, 58, 56, 48, 44, 48, 38, 58};
        p.poly(b, 6);
        p.ell(50, 48, 15, 5);
        p.circ(50, 31, 14);
        break;
    }
    case ROOK: {
        static const float b[] = {30, 80, 70, 80, 66, 40, 34, 40};
        p.poly(b, 4);
        p.rrect(26, 28, 48, 14, 2);
        p.rrect(26, 14, 13, 18, 1);
        p.rrect(43.5f, 14, 13, 18, 1);
        p.rrect(61, 14, 13, 18, 1);
        break;
    }
    case KNIGHT: {
        static const float b[] = {28, 80, 32, 64, 44, 50, 34, 52, 24, 57, 17, 51, 21, 42, 36, 26, 40, 13,
                                  47, 21, 53, 11, 56, 22, 67, 29, 76, 45, 78, 62, 74, 80};
        p.poly(b, 16);
        break;
    }
    case BISHOP: {
        static const float b[] = {32, 80, 68, 80, 58, 58, 42, 58};
        p.poly(b, 4);
        p.ell(50, 41, 16, 21);
        p.circ(50, 15, 6);
        p.ell(50, 63, 19, 5);
        break;
    }
    case QUEEN: {
        static const float b[] = {16, 28, 30, 54, 34, 22, 44, 50, 50, 16, 56, 50, 66, 22, 70, 54, 84, 28, 72, 78, 28, 78};
        p.poly(b, 11);
        p.circ(16, 26, 6);
        p.circ(34, 20, 6);
        p.circ(50, 14, 6);
        p.circ(66, 20, 6);
        p.circ(84, 26, 6);
        p.ell(50, 70, 24, 5);
        break;
    }
    case KING: {
        static const float b[] = {28, 78, 72, 78, 81, 47, 67, 38, 55, 44, 50, 38, 45, 44, 33, 38, 19, 47};
        p.poly(b, 9);
        p.rrect(45.5f, 6, 9, 32, 2);
        p.rrect(37, 14, 26, 9, 2);
        p.ell(50, 69, 24, 5);
        break;
    }
    }
}

void piece_details(int type, const Pen &p) {
    switch (type) {
    case ROOK:   p.line(31, 44, 69, 44, 2.2f); break;
    case BISHOP: p.line(56, 30, 46, 44, 2.6f); break;
    case KNIGHT: p.circ(39, 32, 3.2f); p.line(55, 25, 70, 52, 1.8f); break;
    case QUEEN:  p.line(30, 66, 70, 66, 2.0f); break;
    case KING:   p.line(30, 64, 70, 64, 2.0f); break;
    default: break;
    }
}

void draw_piece(int8_t pc, int x, int y, int size) {
    if (!pc) return;
    const int type = piece_type(pc);
    const bool white = pc > 0;
    const uint32_t fill = white ? 0xFAF4E6u : 0x2E2F33u;
    const uint32_t edge = white ? 0x1E1E22u : 0xEDE6D6u;
    const float k = size / 100.0f;
    const float g = std::max(1.5f, size / 34.0f);    // outline thickness, pixels
    Pen p{(float)x, (float)y, k, edge};
    static const int8_t dirs[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    for (auto &d : dirs) {
        float f = (d[0] && d[1]) ? 0.72f : 1.0f;
        p.ox = x + d[0] * g * f;
        p.oy = y + d[1] * g * f;
        piece_body(type, p);
    }
    p.ox = x;
    p.oy = y;
    p.col = fill;
    piece_body(type, p);
    p.col = edge;
    piece_details(type, p);
}

// ---------------------------------------------------------------- board
// Screen column/row (0..7, top-left first) <-> board square.
int square_at(int col, int row) {
    return g.flipped ? row * 8 + (7 - col) : (7 - row) * 8 + col;
}
void square_xy(int sq, int &x, int &y) {
    int col = g.flipped ? 7 - sq_file(sq) : sq_file(sq);
    int row = g.flipped ? sq_rank(sq) : 7 - sq_rank(sq);
    x = BX + col * S;
    y = BY + row * S;
}

bool is_target(int sq) {
    for (int i = 0; i < s_nlegal; ++i)
        if (s_legal[i].from == s_sel && s_legal[i].to == sq) return true;
    return false;
}

void draw_board() {
    const Move *last = g.n ? &g.moves[g.n - 1] : nullptr;
    const Status st = s_status;
    const int check_sq = (st == Status::Check || st == Status::Checkmate) ? g.cur.ksq[g.cur.side == WHT ? 0 : 1] : -1;

    cv.fillRoundRect(BX - 8, BY - 8, 8 * S + 16, 8 * S + 16, 10, 0x3B2A1Eu);
    for (int row = 0; row < 8; ++row) {
        for (int col = 0; col < 8; ++col) {
            const int sq = square_at(col, row);
            const bool light = (sq_file(sq) + sq_rank(sq)) & 1;
            uint32_t c = light ? SQ_LIGHT : SQ_DARK;
            if (last && (sq == last->from || sq == last->to)) c = light ? SQ_LIGHT_LAST : SQ_DARK_LAST;
            if (sq == s_sel) c = blend(c, SQ_SEL, 170);
            if (sq == check_sq) c = blend(c, SQ_CHECK, 200);
            const int x = BX + col * S, y = BY + row * S;
            cv.fillRect(x, y, S, S, c);

            // Coordinates along the left and bottom edges.
            const uint32_t cc = light ? SQ_DARK : SQ_LIGHT;
            if (col == 0) {
                char r[2] = {(char)('1' + sq_rank(sq)), 0};
                text(r, x + 5, y + 4, &fonts::FreeSansBold9pt7b, cc, top_left, 1.1f);
            }
            if (row == 7) {
                char f[2] = {(char)('a' + sq_file(sq)), 0};
                text(f, x + S - 5, y + S - 3, &fonts::FreeSansBold9pt7b, cc, bottom_right, 1.1f);
            }
        }
    }

    if (s_have_hint) {
        for (int sq : {(int)s_hint.from, (int)s_hint.to}) {
            int x, y;
            square_xy(sq, x, y);
            for (int i = 0; i < 5; ++i) cv.drawRect(x + i, y + i, S - 2 * i, S - 2 * i, HINT);
        }
    }

    for (int sq = 0; sq < 64; ++sq) {
        int x, y;
        square_xy(sq, x, y);
        draw_piece(g.cur.b[sq], x + S * 6 / 100, y + S * 4 / 100, S * 88 / 100);
    }

    // Where the selected piece can go.
    if (s_sel >= 0) {
        for (int i = 0; i < s_nlegal; ++i) {
            if (s_legal[i].from != s_sel) continue;
            int x, y;
            square_xy(s_legal[i].to, x, y);
            const uint32_t mark = 0x2F6B3Au;
            if (g.cur.b[s_legal[i].to] || (s_legal[i].flags & MF_EP)) {
                for (int r = 0; r < 6; ++r) cv.drawCircle(x + S / 2, y + S / 2, S / 2 - 2 - r, mark);
            } else {
                cv.fillCircle(x + S / 2, y + S / 2, S / 7, mark);
            }
        }
    }
}

// ---------------------------------------------------------------- side panel
Rect r_undo, r_flip, r_hint, r_new, r_exit;

void layout() {
    S = (H - 32) / 8;
    BX = 16;
    BY = (H - 8 * S) / 2;
    PX = BX + 8 * S + 24;
    PW = W - PX - 16;
    const int bw = (PW - 24) / 3, bh = 60;
    const int y2 = H - 16 - bh, y1 = y2 - 12 - bh;
    r_undo = {PX, y1, bw, bh};
    r_flip = {PX + bw + 12, y1, bw, bh};
    r_hint = {PX + 2 * (bw + 12), y1, bw, bh};
    r_new = {PX, y2, 2 * bw + 12, bh};
    r_exit = {PX + 2 * (bw + 12), y2, bw, bh};
}

const char *side_name(int8_t side) { return side == WHT ? "White" : "Black"; }

const char *level_name(Level l) {
    return l == Level::Easy ? "Easy" : l == Level::Medium ? "Medium" : "Hard";
}

void draw_status() {
    const Status st = s_status;
    char line1[64], line2[80];
    uint32_t col = TEXT;
    const int8_t side = g.cur.side;
    const bool vs = g.mode != Mode::TwoPlayers;
    switch (st) {
    case Status::Checkmate: {
        const int8_t winner = -side;
        if (vs) {
            const bool you_won = (g.mode == Mode::YouWhite) == (winner == WHT);
            snprintf(line1, sizeof line1, "Checkmate - %s", you_won ? "you win!" : "Tab5 wins");
            col = you_won ? GOOD : BAD;
        } else {
            snprintf(line1, sizeof line1, "Checkmate - %s wins", side_name(winner));
            col = GOOD;
        }
        break;
    }
    case Status::Stalemate:    snprintf(line1, sizeof line1, "Draw - stalemate"); col = WARN; break;
    case Status::Draw50:       snprintf(line1, sizeof line1, "Draw - 50-move rule"); col = WARN; break;
    case Status::DrawRepeat:   snprintf(line1, sizeof line1, "Draw - repetition"); col = WARN; break;
    case Status::DrawMaterial: snprintf(line1, sizeof line1, "Draw - not enough pieces"); col = WARN; break;
    default:
        if (s_think == Think::Move) {
            int dots = (int)((now_ms() - s_think_since) / 400 % 4);
            snprintf(line1, sizeof line1, "Tab5 is thinking%.*s", dots, "...");
            col = ACCENT;
        } else if (vs) {
            snprintf(line1, sizeof line1, "Your move");
        } else {
            snprintf(line1, sizeof line1, "%s to move", side_name(side));
        }
        if (st == Status::Check && s_think != Think::Move) {
            strncat(line1, " - check!", sizeof line1 - strlen(line1) - 1);
            col = BAD;
        }
        break;
    }
    if (g.mode == Mode::TwoPlayers) snprintf(line2, sizeof line2, "Two players");
    else snprintf(line2, sizeof line2, "You play %s  vs  Tab5 (%s)", g.mode == Mode::YouWhite ? "White" : "Black",
                  level_name(g.level));

    cv.fillRoundRect(PX, 16, PW, 110, 14, PANEL);
    // A small king in the colour of the side to move.
    if (!game_over()) draw_piece(KING * side, PX + 14, 26, 64);
    text(line1, PX + 92, 56, &fonts::FreeSansBold18pt7b, col, middle_left, 1.0f);
    text(line2, PX + 92, 100, &fonts::FreeSans12pt7b, MUTED, middle_left, 1.0f);
}

void draw_moves() {
    const int y0 = 140, h = 300;
    cv.fillRoundRect(PX, y0, PW, h, 14, PANEL);
    if (g.n == 0) {
        text(g.cur.side == WHT ? "White moves first" : "Moves will be listed here", PX + PW / 2, y0 + h / 2,
             &fonts::FreeSans12pt7b, MUTED, middle_center);
        return;
    }
    const int rows = 8, cols = 2;
    const int row_h = (h - 20) / rows, col_w = (PW - 20) / cols;
    const int total = (g.n + 1) / 2;
    const int first = std::max(0, total - rows * cols);
    for (int j = first; j < total; ++j) {
        const int k = j - first;
        const int x = PX + 14 + (k / rows) * col_w, y = y0 + 10 + (k % rows) * row_h + row_h / 2;
        char num[16];
        snprintf(num, sizeof num, "%d.", j + 1);
        text(num, x + 46, y, &fonts::FreeSans12pt7b, MUTED, middle_right);
        const bool last_w = 2 * j == g.n - 1, last_b = 2 * j + 1 == g.n - 1;
        text(g.names[2 * j], x + 56, y, &fonts::FreeSansBold12pt7b, last_w ? ACCENT : TEXT, middle_left);
        if (2 * j + 1 < g.n)
            text(g.names[2 * j + 1], x + 150, y, &fonts::FreeSansBold12pt7b, last_b ? ACCENT : TEXT, middle_left);
    }
}

void draw_captured() {
    // Count actual captured pieces from the move log (accurate even after promotions)
    // and compute live board material balance.
    int cap[2][7] = {};   // cap[taker][piece_type]: 0 = White's captures, 1 = Black's
    for (int i = 0; i < g.n; ++i) {
        int8_t pc = g.captured[i];
        if (!pc) continue;
        int taker = pc < 0 ? 0 : 1;
        int t = piece_type(pc);
        if (t >= PAWN && t <= QUEEN) ++cap[taker][t];
    }
    static const int val[7] = {0, 1, 3, 3, 5, 9, 0};
    int material[2] = {0, 0};
    for (int s = 0; s < 64; ++s) {
        int8_t pc = g.cur.b[s];
        if (pc) material[pc > 0 ? 0 : 1] += val[piece_type(pc)];
    }

    const int y0 = 452, h = H - 16 - 60 - 12 - 60 - 12 - y0;
    cv.fillRoundRect(PX, y0, PW, h, 14, PANEL);
    const int sz = 40;
    for (int row = 0; row < 2; ++row) {
        const int taker = row;             // 0 = White's captures (black pieces), 1 = Black's
        const int victim = 1 - taker;
        int x = PX + 12;
        const int y = y0 + 8 + row * (h - 16) / 2;
        for (int t = QUEEN; t >= PAWN; --t) {
            for (int i = 0; i < cap[taker][t]; ++i) {
                if (x > PX + PW - 90) break;
                draw_piece((int8_t)(victim == 0 ? t : -t), x, y, sz);
                x += t == PAWN ? 22 : 30;
            }
        }
        int lead = material[taker] - material[victim];
        if (lead > 0) {
            char s[16];
            snprintf(s, sizeof s, "+%d", lead);
            text(s, PX + PW - 16, y + sz / 2, &fonts::FreeSansBold12pt7b, MUTED, middle_right);
        }
    }
}

bool can_undo_now() {
    if (g.n == 0) return false;
    if (g.mode == Mode::TwoPlayers) return true;
    // In YouBlack mode, if only White's opening move has been played (g.n == 1),
    // the player hasn't made a move yet; undoing would just make Tab5 replay immediately.
    if (g.mode == Mode::YouBlack && g.n <= 1) return false;
    return g.n >= 2 || g.human_turn() || s_think == Think::Move;
}

void draw_buttons() {
    button(r_undo, "Undo", false, can_undo_now());
    button(r_flip, "Flip board");
    const bool can_hint = !game_over() && g.human_turn() && s_think == Think::None;
    button(r_hint, s_think == Think::Hint ? "Thinking..." : "Hint", s_think == Think::Hint,
           can_hint || s_think == Think::Hint);
    button(r_new, "New game");
    const char *exit_lbl = s_exit_confirm ? "Tap again" : (s_launcher ? "Launcher" : "Power off");
    button(r_exit, exit_lbl, s_exit_confirm);
}

// ---------------------------------------------------------------- overlays
Rect r_dlg, r_m[3], r_l[3], r_start, r_cancel, r_promo[4];
const int8_t kPromoTypes[4] = {QUEEN, ROOK, BISHOP, KNIGHT};

void draw_new_game() {
    // Dim everything behind.
    for (int y = 0; y < H; y += 2) cv.drawFastHLine(0, y, W, 0x000000u);
    const int dw = 820, dh = 500;
    r_dlg = {(W - dw) / 2, (H - dh) / 2, dw, dh};
    cv.fillRoundRect(r_dlg.x, r_dlg.y, dw, dh, 18, PANEL);
    cv.drawRoundRect(r_dlg.x, r_dlg.y, dw, dh, 18, LINE);
    text("New game", r_dlg.x + 36, r_dlg.y + 44, &fonts::FreeSansBold18pt7b, TEXT, middle_left);
    text("The game you're playing now will be replaced.", r_dlg.x + 36, r_dlg.y + 88, &fonts::FreeSans12pt7b,
         MUTED, middle_left);

    const int bw = (dw - 72 - 24) / 3;
    text("You play", r_dlg.x + 36, r_dlg.y + 140, &fonts::FreeSansBold12pt7b, MUTED, middle_left);
    static const char *modes[3] = {"White", "Black", "Two players"};
    for (int i = 0; i < 3; ++i) {
        r_m[i] = {r_dlg.x + 36 + i * (bw + 12), r_dlg.y + 162, bw, 64};
        button(r_m[i], modes[i], (int)s_dlg_mode == i);
    }
    const bool vs = s_dlg_mode != Mode::TwoPlayers;
    text("Tab5 strength", r_dlg.x + 36, r_dlg.y + 258, &fonts::FreeSansBold12pt7b, vs ? MUTED : 0x56616Du, middle_left);
    static const char *levels[3] = {"Easy", "Medium", "Hard"};
    for (int i = 0; i < 3; ++i) {
        r_l[i] = {r_dlg.x + 36 + i * (bw + 12), r_dlg.y + 280, bw, 64};
        button(r_l[i], levels[i], vs && (int)s_dlg_level == i, vs);
    }
    r_cancel = {r_dlg.x + 36, r_dlg.y + dh - 100, bw, 68};
    r_start = {r_dlg.x + dw - 36 - (2 * bw + 12), r_dlg.y + dh - 100, 2 * bw + 12, 68};
    button(r_cancel, "Cancel");
    button(r_start, "Start", true);
}

void draw_promote() {
    const int8_t side = g.cur.side;
    const int bw = S + 40, dw = 4 * bw + 5 * 16, dh = bw + 100;
    const int x0 = BX + (8 * S - dw) / 2, y0 = BY + (8 * S - dh) / 2;
    cv.fillRoundRect(x0, y0, dw, dh, 18, PANEL);
    cv.drawRoundRect(x0, y0, dw, dh, 18, LINE);
    text("Promote to", x0 + dw / 2, y0 + 36, &fonts::FreeSansBold18pt7b, TEXT, middle_center);
    for (int i = 0; i < 4; ++i) {
        r_promo[i] = {x0 + 16 + i * (bw + 16), y0 + 72, bw, bw};
        cv.fillRoundRect(r_promo[i].x, r_promo[i].y, bw, bw, 12, i % 2 ? SQ_DARK : SQ_LIGHT);
        draw_piece((int8_t)(kPromoTypes[i] * side), r_promo[i].x + 12, r_promo[i].y + 10, bw - 24);
    }
}

void draw() {
    if (!s_canvas_ok) return;
    cv.fillScreen(BG);
    draw_board();
    draw_status();
    draw_moves();
    draw_captured();
    draw_buttons();
    if (s_overlay == Overlay::NewGame) draw_new_game();
    else if (s_overlay == Overlay::Promote) draw_promote();
    cv.pushSprite(&M5.Display, 0, 0);
}

void draw_status_only() {
    if (!s_canvas_ok || s_overlay != Overlay::None) { draw(); return; }
    draw_status();
    cv.pushSprite(&M5.Display, 0, 0);
}

// ---------------------------------------------------------------- game flow
void refresh_legal() {
    s_nlegal = g.cur.legal(s_legal);
    s_status = g.status();
}

void beep(int freq, int ms) { M5.Speaker.tone(freq, ms); }

void stop_thinking() {
    ai_cancel();
    s_think = Think::None;
}

void after_change() {
    s_sel = -1;
    s_have_hint = false;
    refresh_legal();
    game_save(g);
    s_dirty = true;
}

void play(const Move &m) {
    const bool capture = m.flags & MF_CAPTURE;
    if (!g.play(m)) return;
    after_change();
    if (s_status == Status::Checkmate) {
        beep(880, 120);
        s_beep2_at = now_ms() + 140;
        s_beep2_freq = 1320;
        s_beep2_ms = 220;
    } else if (s_status == Status::Check) {
        beep(1100, 70);
    } else {
        beep(capture ? 420 : 680, capture ? 60 : 35);
    }
}

void request(Think kind) {
    s_think = kind;
    s_think_since = now_ms();
    ++s_think_id;
    Level lvl = kind == Think::Hint ? Level::Medium : g.level;
    ai_request(g.cur, g.hashes, g.n, lvl, s_think_id);
    s_dirty = true;
}

void poll_ai() {
    if (s_think == Think::None) {
        if (s_overlay == Overlay::None && !g.human_turn() && !game_over()) request(Think::Move);
        return;
    }
    Move m;
    if (!ai_result(s_think_id, m)) return;
    const Think kind = s_think;
    s_think = Think::None;
    if (m.is_null()) { s_dirty = true; return; }
    if (kind == Think::Move) {
        play(m);
    } else {
        s_hint = m;
        s_have_hint = true;
        s_dirty = true;
    }
}

void do_undo() {
    if (!can_undo_now()) return;
    stop_thinking();
    if (g.mode == Mode::TwoPlayers) {
        g.undo(1);
    } else {
        // Back to the last time it was your move.
        int k = 0;
        do { ++k; } while (k < g.n && !(((g.n - k) % 2 == 0) == (g.mode == Mode::YouWhite)));
        g.undo(k);
    }
    after_change();
}

void exit_app() {
    if (!s_exit_confirm) { s_exit_confirm = true; return; }
    s_exit_confirm = false;
    stop_thinking();
    if (s_launcher) {
        const esp_partition_t *launcher =
            esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
        if (launcher && esp_ota_set_boot_partition(launcher) == ESP_OK) {
            M5.Display.setBrightness(0);
            esp_restart();
        }
        return;
    }
    M5.Display.setBrightness(0);
    M5.Power.powerOff();
    M5.Display.setBrightness(128);
}

void tap_board(int x, int y) {
    const int col = (x - BX) / S, row = (y - BY) / S;
    if (x < BX || y < BY || col > 7 || row > 7) return;
    const int sq = square_at(col, row);
    if (game_over() || !g.human_turn() || s_think == Think::Move) return;

    if (s_sel >= 0 && is_target(sq)) {
        Move pick;
        int choices = 0;
        for (int i = 0; i < s_nlegal; ++i)
            if (s_legal[i].from == s_sel && s_legal[i].to == sq) { pick = s_legal[i]; ++choices; }
        if (choices > 1) {               // a pawn reaching the last rank
            s_promo_base = pick;
            s_overlay = Overlay::Promote;
            s_dirty = true;
            return;
        }
        if (s_think == Think::Hint) stop_thinking();
        play(pick);
        return;
    }
    if (piece_side(g.cur.b[sq]) == g.cur.side && sq != s_sel) {
        s_sel = sq;
        beep(1500, 12);
    } else {
        s_sel = -1;
    }
    s_dirty = true;
}

void tap(int x, int y) {
    if (s_overlay == Overlay::NewGame) {
        for (int i = 0; i < 3; ++i) {
            if (r_m[i].hit(x, y)) s_dlg_mode = (Mode)i;
            if (r_l[i].hit(x, y) && s_dlg_mode != Mode::TwoPlayers) s_dlg_level = (Level)i;
        }
        if (r_cancel.hit(x, y) || !r_dlg.hit(x, y)) s_overlay = Overlay::None;
        if (r_start.hit(x, y)) {
            stop_thinking();
            ai_clear_tt();
            g.reset(s_dlg_mode, s_dlg_level);
            s_overlay = Overlay::None;
            after_change();
        }
        s_dirty = true;
        return;
    }
    if (s_overlay == Overlay::Promote) {
        s_overlay = Overlay::None;
        for (int i = 0; i < 4; ++i) {
            if (!r_promo[i].hit(x, y)) continue;
            for (int j = 0; j < s_nlegal; ++j) {
                const Move &m = s_legal[j];
                if (m.from == s_promo_base.from && m.to == s_promo_base.to && m.promo == kPromoTypes[i]) {
                    if (s_think == Think::Hint) stop_thinking();
                    play(m);
                    break;
                }
            }
        }
        s_dirty = true;
        return;
    }

    const bool exit_was_armed = s_exit_confirm;
    s_exit_confirm = false;
    if (x < PX - 12) { tap_board(x, y); if (exit_was_armed) s_dirty = true; return; }
    if (r_undo.hit(x, y)) do_undo();
    else if (r_flip.hit(x, y)) { g.flipped = !g.flipped; game_save(g); }
    else if (r_hint.hit(x, y)) {
        if (s_think == Think::Hint) stop_thinking();
        else if (!game_over() && g.human_turn() && s_think == Think::None) { s_sel = -1; request(Think::Hint); }
    } else if (r_new.hit(x, y)) {
        s_dlg_mode = g.mode;
        s_dlg_level = g.level;
        s_overlay = Overlay::NewGame;
    } else if (r_exit.hit(x, y)) {
        s_exit_confirm = exit_was_armed;
        exit_app();
    }
    s_dirty = true;
}

} // namespace

void ui_run(bool launcher_available) {
    s_launcher = launcher_available;

    // Landscape, as the Tab5 is usually held (same rotation as Signal Finder).
    M5.Display.setRotation(3);
    if (M5.Display.height() > M5.Display.width()) M5.Display.setRotation(0);
    W = M5.Display.width();
    H = M5.Display.height();
    layout();
    ESP_LOGI(TAG, "screen %dx%d, square %d", W, H, S);

    cv.setColorDepth(16);
    cv.setPsram(true);
    s_canvas_ok = (cv.createSprite(W, H) != nullptr);
    if (!s_canvas_ok) ESP_LOGE(TAG, "no memory for the screen buffer");
    M5.Speaker.setVolume(110);

    bool resumed = game_load(g);
    ESP_LOGI(TAG, "%s", resumed ? "resuming the saved game" : "starting a new game");
    refresh_legal();
    ai_start();

    int64_t last_anim = 0;
    for (;;) {
        M5.update();
        auto td = M5.Touch.getDetail();
        if (td.wasPressed()) tap(td.x, td.y);

        poll_ai();

        if (s_beep2_at && now_ms() >= s_beep2_at) {
            s_beep2_at = 0;
            beep(s_beep2_freq, s_beep2_ms);
        }
        if (s_think == Think::Move && now_ms() - last_anim > 400) {
            last_anim = now_ms();
            s_status_dirty = true;
        }
        if (s_dirty) {
            s_dirty = false;
            s_status_dirty = false;
            draw();
        } else if (s_status_dirty) {
            s_status_dirty = false;
            draw_status_only();
        }
        vTaskDelay(pdMS_TO_TICKS(8));
    }
}
