#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace spell_chess {

// Exact 64-byte cache-line-aligned binary record for Bullet / PyTorch NNUE training:
// - 6 bitboards (48B): [white_occ, pawns, knights, diag_sliders (B|Q), ortho_sliders (R|Q), kings]
// - 1 bitboard  (8B):  frozen_mask
// - 8B scalars:        score (2B), result (1B), side_to_move (1B), jump_square (1B),
//                      freeze_charges packed (1B), jump_charges packed (1B), cooldowns packed (1B)
struct alignas(64) TrainingRecord {
    std::array<std::uint64_t, 6> boards{}; // [white_occ, pawns, knights, B|Q, R|Q, kings]
    std::uint64_t frozen_mask{0};          // Active frozen squares mask
    std::int16_t score{0};                 // White-relative search score (cp), clamped [-10000, 10000]
    std::uint8_t result{1};                // White-relative outcome: 2 = Win (1.0), 1 = Draw (0.5), 0 = Loss (0.0)
    std::uint8_t side_to_move{0};          // 0 = White, 1 = Black
    std::uint8_t jump_square{64};          // 0..63 or 64 (None)
    std::uint8_t freeze_charges{0x44};     // Low nibble: White (0..4), High nibble: Black (0..4)
    std::uint8_t jump_charges{0x22};       // Low nibble: White (0..2), High nibble: Black (0..2)
    std::uint8_t cooldowns{0};             // Bits [0..1]: W freeze CD, [2..3]: W jump CD, [4..5]: B freeze CD, [6..7]: B jump CD
};

static_assert(sizeof(TrainingRecord) == 64, "TrainingRecord must be exactly 64 bytes");

struct DatagenConfig {
    std::uint64_t target_positions{50000};
    int threads{4};
    int search_depth{4};
    int movetime_ms{10};
    std::string output_path{"data/gen0_train.bin"};
};

void run_datagen(const DatagenConfig& cfg);

} // namespace spell_chess