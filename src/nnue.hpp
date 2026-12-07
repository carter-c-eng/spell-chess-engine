#pragma once

#include "position.hpp"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace spell_chess {

struct NNUEWeights {
    static constexpr std::uint32_t kNumFeatures = 836;
    static constexpr std::uint32_t kHiddenSize = 256;

    std::uint32_t qa{255};
    std::uint32_t qb{64};
    std::uint32_t scale{400};

    std::vector<std::int16_t> ft_weights; // [836 * 256]
    alignas(64) std::array<std::int16_t, kHiddenSize> ft_bias{};
    alignas(64) std::array<std::int16_t, kHiddenSize * 2> out_weights{};
    std::int32_t out_bias{0};
    bool loaded{false};
};

// Loads a quantized "SNN1" .nnue file into global engine weights. Returns true on success.
bool load_nnue(const std::string& path);

// Returns true if NNUE weights are currently loaded in memory.
bool is_nnue_loaded() noexcept;

// Evaluates the position from side-to-move's perspective in centipawns using quantized SCReLU.
int evaluate_nnue(const Position& pos) noexcept;

} // namespace spell_chess