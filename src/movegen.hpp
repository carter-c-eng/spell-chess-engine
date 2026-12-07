#pragma once

#include "position.hpp"
#include <array>
#include <cassert>
#include <cstddef>

namespace spell_chess {

// Stack-allocated move list (zero heap allocations during search/perft)
struct MoveList {
    static constexpr std::size_t kMaxMoves = 8192;
    std::array<Move, kMaxMoves> moves{};
    std::size_t count{0};

    void push(Move m) noexcept {
        assert(count < kMaxMoves);
        moves[count++] = m;
    }
    auto begin() const noexcept { return moves.begin(); }
    auto end() const noexcept { return moves.begin() + count; }
    std::size_t size() const noexcept { return count; }
    bool empty() const noexcept { return count == 0; }
};

// Returns true if square `sq` is attacked by `attacker` color,
// respecting `frozen_mask` (frozen pieces cannot attack/give check) and `jump_sq`.
bool is_square_attacked(const Position& pos, Square sq, Color attacker) noexcept;

// Returns true if `side`'s king is currently in check
bool in_check(const Position& pos, Color side) noexcept;

// Generates all strictly legal moves (standard moves + spell+move combinations)
void generate_legal_moves(Position& pos, MoveList& list);

// Generates strictly legal standard chess moves only (no new spells cast; useful for standard perft validation)
void generate_standard_legal_moves(Position& pos, MoveList& list);

} // namespace spell_chess