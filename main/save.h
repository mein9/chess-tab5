// The game in progress, and keeping it in flash so it carries on after a
// restart, a power-off, or a trip to the Launcher.
#pragma once

#include <stdint.h>
#include "chess.h"
#include "ai.h"

enum class Mode : uint8_t { YouWhite = 0, YouBlack = 1, TwoPlayers = 2 };

enum class Status : uint8_t { Playing, Check, Checkmate, Stalemate, Draw50, DrawRepeat, DrawMaterial };

constexpr int kMaxGame = 1000;   // half-moves kept

struct Game {
    Pos      cur;
    int      n = 0;                       // half-moves played
    Move     moves[kMaxGame];
    int8_t   captured[kMaxGame];          // signed piece captured on ply i (0 if quiet)
    uint64_t hashes[kMaxGame + 1];        // hashes[i] = position before move i; hashes[n] = now
    char     names[kMaxGame][10];         // "Nf3", "O-O", "Qh4xe1#" ...
    Mode     mode = Mode::YouWhite;
    Level    level = Level::Medium;
    bool     flipped = false;             // Black at the bottom

    void reset(Mode m, Level l);
    bool play(const Move &m);             // false if the game is full
    void undo(int plies);
    Status status() const;
    bool   over() const;
    bool   human_turn() const;
};

// Loads the saved game. False (and a fresh game) if there isn't one.
bool game_load(Game &g);
void game_save(const Game &g);
