#pragma once

#include "position.hpp"
#include "tt.hpp"
#include <cstdint>

namespace spell_chess {

struct SearchLimits {
    int max_depth{6};
    int movetime_ms{1000};
};

struct SearchResult {
    Move best_move{};
    int score{0};
    int depth{0};
    std::uint64_t nodes{0};
};

SearchResult find_best_move(Position& pos, TranspositionTable& tt, const SearchLimits& limits);

} // namespace spell_chess