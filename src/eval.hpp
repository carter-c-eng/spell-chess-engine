#pragma once

#include "position.hpp"

namespace spell_chess {

inline constexpr int kInfScore  = 30000;
inline constexpr int kMateScore = 29000;

// Returns static evaluation in centipawns from `pos.side_to_move`'s perspective
int evaluate(const Position& pos) noexcept;

} // namespace spell_chess