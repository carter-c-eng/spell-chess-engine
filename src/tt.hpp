#pragma once

#include "types.hpp"
#include <cstddef>
#include <cstdint>
#include <vector>

namespace spell_chess {

enum class TTFlag : std::uint8_t {
    None  = 0,
    Exact = 1,
    Alpha = 2, // Upper bound (failed low)
    Beta  = 3  // Lower bound (failed high)
};

struct alignas(16) TTEntry {
    std::uint64_t key{0};
    Move best_move{};
    std::int16_t score{0};
    std::int8_t depth{0};
    TTFlag flag{TTFlag::None};
};

class TranspositionTable {
public:
    explicit TranspositionTable(std::size_t mb = 64);

    void clear() noexcept;
    void store(std::uint64_t key, int depth, int score, TTFlag flag, Move best_move, int ply) noexcept;
    bool probe(std::uint64_t key, int depth, int alpha, int beta, int ply,
               int& out_score, Move& out_move) const noexcept;

private:
    std::vector<TTEntry> table_;
    std::size_t mask_{0};
};

} // namespace spell_chess