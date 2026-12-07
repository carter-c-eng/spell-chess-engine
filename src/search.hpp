#pragma once

#include "position.hpp"
#include "tt.hpp"
#include <cstdint>
#include <span>

namespace spell_chess {

struct SearchLimits {
    int max_depth{8};
    int movetime_ms{1000};
};

struct SearchResult {
    Move best_move{};
    int score{0};
    int depth{0};
    std::uint64_t nodes{0};
};

SearchResult find_best_move(Position& pos, TranspositionTable& tt, const SearchLimits& limits,
                            std::span<const std::uint64_t> game_history_keys = {});

} // namespace spell_chess