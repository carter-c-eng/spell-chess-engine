#include "nnue.hpp"
#include <algorithm>
#include <bit>
#include <cstring>
#include <fstream>
#include <print>

namespace spell_chess {

namespace {

NNUEWeights g_weights{};

// Maps internal Piece enum (WPawn..BKing) to training feature index (0..11)
constexpr int piece_to_feature_idx(Piece p) noexcept {
    switch (p) {
        case Piece::WPawn:   return 0;
        case Piece::WKnight: return 1;
        case Piece::WBishop: return 2;
        case Piece::WRook:   return 3;
        case Piece::WQueen:  return 4;
        case Piece::WKing:   return 5;
        case Piece::BPawn:   return 6;
        case Piece::BKnight: return 7;
        case Piece::BBishop: return 8;
        case Piece::BRook:   return 9;
        case Piece::BQueen:  return 10;
        case Piece::BKing:   return 11;
        default:             return -1;
    }
}

inline void add_feature(std::int16_t* __restrict acc, const std::int16_t* __restrict col) noexcept {
    for (std::uint32_t i = 0; i < NNUEWeights::kHiddenSize; ++i) {
        acc[i] = static_cast<std::int16_t>(acc[i] + col[i]);
    }
}

} // namespace

bool load_nnue(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }

    char magic[4]{};
    std::uint32_t num_features = 0;
    std::uint32_t hidden_size = 0;
    std::uint32_t qa = 0;
    std::uint32_t qb = 0;
    std::uint32_t scale = 0;

    in.read(magic, 4);
    in.read(reinterpret_cast<char*>(&num_features), sizeof(num_features));
    in.read(reinterpret_cast<char*>(&hidden_size), sizeof(hidden_size));
    in.read(reinterpret_cast<char*>(&qa), sizeof(qa));
    in.read(reinterpret_cast<char*>(&qb), sizeof(qb));
    in.read(reinterpret_cast<char*>(&scale), sizeof(scale));

    if (!in || std::memcmp(magic, "SNN1", 4) != 0 ||
        num_features != NNUEWeights::kNumFeatures ||
        hidden_size != NNUEWeights::kHiddenSize ||
        qa == 0 || qb == 0) {
        std::println("ERROR: Invalid or incompatible NNUE file header: {}", path);
        return false;
    }

    NNUEWeights next{};
    next.qa = qa;
    next.qb = qb;
    next.scale = scale;
    next.ft_weights.resize(NNUEWeights::kNumFeatures * NNUEWeights::kHiddenSize);

    in.read(reinterpret_cast<char*>(next.ft_weights.data()),
            static_cast<std::streamsize>(next.ft_weights.size() * sizeof(std::int16_t)));
    in.read(reinterpret_cast<char*>(next.ft_bias.data()),
            static_cast<std::streamsize>(next.ft_bias.size() * sizeof(std::int16_t)));
    in.read(reinterpret_cast<char*>(next.out_weights.data()),
            static_cast<std::streamsize>(next.out_weights.size() * sizeof(std::int16_t)));
    in.read(reinterpret_cast<char*>(&next.out_bias), sizeof(next.out_bias));

    if (!in) {
        std::println("ERROR: Truncated NNUE weight payload: {}", path);
        return false;
    }

    next.loaded = true;
    g_weights = std::move(next);
    return true;
}

bool is_nnue_loaded() noexcept {
    return g_weights.loaded;
}

int evaluate_nnue(const Position& pos) noexcept {
    alignas(64) std::array<std::int16_t, NNUEWeights::kHiddenSize> w_acc = g_weights.ft_bias;
    alignas(64) std::array<std::int16_t, NNUEWeights::kHiddenSize> b_acc = g_weights.ft_bias;

    const std::int16_t* weights = g_weights.ft_weights.data();
    constexpr std::uint32_t H = NNUEWeights::kHiddenSize;

    // 1. Piece-Square features (0..767)
    for (int p_enum = 0; p_enum < 12; ++p_enum) {
        const Piece p = static_cast<Piece>(p_enum);
        const int p_idx = piece_to_feature_idx(p);
        if (p_idx < 0) continue;

        const int b_p_idx = (p_idx < 6) ? (p_idx + 6) : (p_idx - 6);
        Bitboard bb = pos.pieces[p_enum];
        while (bb) {
            const int sq = std::countr_zero(bb);
            bb &= bb - 1;

            const std::uint32_t w_feat = static_cast<std::uint32_t>(p_idx * 64 + sq);
            const std::uint32_t b_feat = static_cast<std::uint32_t>(b_p_idx * 64 + (sq ^ 56));
            add_feature(w_acc.data(), weights + w_feat * H);
            add_feature(b_acc.data(), weights + b_feat * H);
        }
    }

    // 2. Frozen-Square features (768..831)
    Bitboard frozen = pos.frozen_mask;
    while (frozen) {
        const int sq = std::countr_zero(frozen);
        frozen &= frozen - 1;

        const std::uint32_t w_feat = static_cast<std::uint32_t>(768 + sq);
        const std::uint32_t b_feat = static_cast<std::uint32_t>(768 + (sq ^ 56));
        add_feature(w_acc.data(), weights + w_feat * H);
        add_feature(b_acc.data(), weights + b_feat * H);
    }

    // 3. Spell Charge Availability features (832..835)
    if (pos.freeze_charges[0] > 0) {
        add_feature(w_acc.data(), weights + 832 * H);
        add_feature(b_acc.data(), weights + 834 * H);
    }
    if (pos.jump_charges[0] > 0) {
        add_feature(w_acc.data(), weights + 833 * H);
        add_feature(b_acc.data(), weights + 835 * H);
    }
    if (pos.freeze_charges[1] > 0) {
        add_feature(w_acc.data(), weights + 834 * H);
        add_feature(b_acc.data(), weights + 832 * H);
    }
    if (pos.jump_charges[1] > 0) {
        add_feature(w_acc.data(), weights + 835 * H);
        add_feature(b_acc.data(), weights + 833 * H);
    }

    // Select [us, them] perspective accumulators
    const auto& us_acc = (pos.side_to_move == Color::White) ? w_acc : b_acc;
    const auto& them_acc = (pos.side_to_move == Color::White) ? b_acc : w_acc;

    const std::int32_t qa = static_cast<std::int32_t>(g_weights.qa);
    const std::int16_t* out_w = g_weights.out_weights.data();

    // Output layer with Squared Clipped ReLU (SCReLU)
    std::int64_t sum = 0;
    for (std::uint32_t i = 0; i < H; ++i) {
        const std::int32_t v = std::clamp<std::int32_t>(us_acc[i], 0, qa);
        sum += static_cast<std::int64_t>(v * v) * static_cast<std::int64_t>(out_w[i]);
    }
    for (std::uint32_t i = 0; i < H; ++i) {
        const std::int32_t v = std::clamp<std::int32_t>(them_acc[i], 0, qa);
        sum += static_cast<std::int64_t>(v * v) * static_cast<std::int64_t>(out_w[H + i]);
    }

    // Divide by QA once to bring squared activation back to QA scale, then add out_bias (scaled by QA * QB)
    const std::int64_t scaled = (sum / qa) + static_cast<std::int64_t>(g_weights.out_bias);
    const std::int64_t denom = static_cast<std::int64_t>(g_weights.qa) * static_cast<std::int64_t>(g_weights.qb);
    return static_cast<int>((scaled * static_cast<std::int64_t>(g_weights.scale)) / denom);
}

} // namespace spell_chess