#include "save.h"

#include <string.h>

#include "esp_log.h"
#include "nvs.h"

namespace {

const char *TAG = "chess_save";
const char *kNs = "chess5";      // NVS namespace (the NVS partition is shared with the Launcher)

constexpr uint32_t kMagic = 0x31534843;   // "CHS1"

struct Header {
    uint32_t magic;
    uint8_t  mode, level, flipped, reserved;
    uint16_t n;
};

} // namespace

void Game::reset(Mode m, Level l) {
    cur.start();
    n = 0;
    hashes[0] = cur.hash;
    mode = m;
    level = l;
    flipped = m == Mode::YouBlack;
}

bool Game::play(const Move &m) {
    if (n >= kMaxGame) return false;
    move_name(cur, m, names[n], sizeof names[n]);
    Undo u;
    cur.make(m, u);
    captured[n] = u.captured;
    moves[n++] = m;
    hashes[n] = cur.hash;
    return true;
}

void Game::undo(int plies) {
    int keep = n - plies;
    if (keep < 0) keep = 0;
    cur.start();
    n = 0;
    hashes[0] = cur.hash;
    for (int i = 0; i < keep; ++i) {
        Move m = moves[i];
        play(m);
    }
}

Status Game::status() const {
    Move ms[kMaxMoves];
    const bool chk = cur.in_check();
    if (cur.legal(ms) == 0) return chk ? Status::Checkmate : Status::Stalemate;
    if (cur.half >= 100) return Status::Draw50;
    if (insufficient_material(cur)) return Status::DrawMaterial;
    int seen = 1;
    for (int i = n - 2; i >= 0 && i >= n - cur.half; i -= 2)
        if (hashes[i] == cur.hash) ++seen;
    if (seen >= 3) return Status::DrawRepeat;
    return chk ? Status::Check : Status::Playing;
}

bool Game::over() const {
    Status s = status();
    return s != Status::Playing && s != Status::Check;
}

bool Game::human_turn() const {
    switch (mode) {
        case Mode::YouWhite: return cur.side == WHT;
        case Mode::YouBlack: return cur.side == BLK;
        default: return true;
    }
}

bool game_load(Game &g) {
    g.reset(Mode::YouWhite, Level::Medium);
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return false;
    static uint8_t buf[sizeof(Header) + kMaxGame * 2];
    size_t len = sizeof buf;
    esp_err_t err = nvs_get_blob(h, "game", buf, &len);
    nvs_close(h);
    if (err != ESP_OK || len < sizeof(Header)) return false;
    Header hd;
    memcpy(&hd, buf, sizeof hd);
    if (hd.magic != kMagic || hd.mode > 2 || hd.level > 2 || hd.n > kMaxGame ||
        len < sizeof(Header) + hd.n * 2u) return false;

    g.reset((Mode)hd.mode, (Level)hd.level);
    g.flipped = hd.flipped != 0;
    const uint8_t *mv = buf + sizeof(Header);
    for (int i = 0; i < hd.n; ++i) {
        uint16_t packed = (uint16_t)(mv[i * 2] | (mv[i * 2 + 1] << 8));
        Move m;
        if (!find_legal(g.cur, packed, m)) {
            ESP_LOGW(TAG, "saved move %d isn't legal; game kept up to there", i + 1);
            break;
        }
        g.play(m);
    }
    ESP_LOGI(TAG, "loaded a game of %d half-moves", g.n);
    return true;
}

void game_save(const Game &g) {
    static uint8_t buf[sizeof(Header) + kMaxGame * 2];
    Header hd = {kMagic, (uint8_t)g.mode, (uint8_t)g.level, (uint8_t)(g.flipped ? 1 : 0), 0, (uint16_t)g.n};
    memcpy(buf, &hd, sizeof hd);
    uint8_t *mv = buf + sizeof(Header);
    for (int i = 0; i < g.n; ++i) {
        uint16_t p = g.moves[i].pack();
        mv[i * 2] = (uint8_t)p;
        mv[i * 2 + 1] = (uint8_t)(p >> 8);
    }
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGW(TAG, "can't open flash storage; game not saved");
        return;
    }
    esp_err_t err = nvs_set_blob(h, "game", buf, sizeof(Header) + g.n * 2);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) ESP_LOGW(TAG, "saving failed: %s", esp_err_to_name(err));
}
