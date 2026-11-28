// The Tab5's own player. Thinks on a background task so the screen stays
// responsive.
#pragma once

#include <stdint.h>
#include "chess.h"

enum class Level : uint8_t { Easy = 0, Medium = 1, Hard = 2 };

void ai_start();

// Starts thinking about the position. `hist` holds the hashes of every
// earlier position in the game (oldest first), for spotting repetitions.
// Any search already running is stopped first.
void ai_request(const Pos &p, const uint64_t *hist, int nhist, Level lvl, uint32_t id);

// True (and the move) once the request with this id has an answer.
bool ai_result(uint32_t id, Move &out);

// Stops any search in progress; its answer is thrown away.
void ai_cancel();

// Clears the transposition table (call when starting a new game).
void ai_clear_tt();
