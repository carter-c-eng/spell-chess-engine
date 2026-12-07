#include "eval.hpp"
#include "bitboard.hpp"
#include <array>

namespace spell_chess {

namespace {

constexpr std::array<int, 6> kPieceValue = {
    100, // Pawn
    320, // Knight
    330, // Bishop
    500, // Rook
    900, // Queen
    0    // King
};

// Spell resource values (centipawns): prevents wasting spells for tiny positional gains
constexpr int kFreezeChargeValue = 135;
constexpr int kJumpChargeValue   = 110;
constexpr int kCooldownPenalty   = 20;

// PeSTO-style simplified Piece-Square Tables (from White's perspective, A1 = 0 .. H8 = 63)
constexpr std::array<int, 64> kPawnPST = {
      0,   0,   0,   0,   0,   0,   0,   0,
      5,  10,  10, -20, -20,  10,  10,   5,
      5,  -5, -10,   0,   0, -10,  -5,   5,
      0,   0,   0,  20,  20,   0,   0,   0,
      5,   5,  10,  25,  25,  10,   5,   5,
     10,  10,  20,  30,  30,  20,  10,  10,
     50,  50,  50,  50,  50,  50,  50,  50,
      0,   0,   0,   0,   0,   0,   0,   0
};

constexpr std::array<int, 64> kKnightPST = {
    -50, -40, -30, -30, -30, -30, -40, -50,
    -40, -20,   0,   5,   5,   0, -20, -40,
    -30,   5,  10,  15,  15,  10,   5, -30,
    -30,   0,  15,  20,  20,  15,   0, -30,
    -30,   5,  15,  20,  20,  15,   5, -30,
    -30,   0,  10,  15,  15,  10,   0, -30,
    -40, -20,   0,   0,   0,   0, -20, -40,
    -50, -40, -30, -30, -30, -30, -40, -50
};

constexpr std::array<int, 64> kBishopPST = {
    -20, -10, -10, -10, -10, -10, -10, -20,
    -10,   5,   0,   0,   0,   0,   5, -10,
    -10,  10,  10,  10,  10,  10,  10, -10,
    -10,   0,  10,  10,  10,  10,   0, -10,
    -10,   5,   5,  10,  10,   5,   5, -10,
    -10,   0,   5,  10,  10,   5,   0, -10,
    -10,   0,   0,   0,   0,   0,   0, -10,
    -20, -10, -10, -10, -10, -10, -10, -20
};

constexpr std::array<int, 64> kRookPST = {
      0,   0,   0,   5,   5,   0,   0,   0,
     -5,   0,   0,   0,   0,   0,   0,  -5,
     -5,   0,   0,   0,   0,   0,   0,  -5,
     -5,   0,   0,   0,   0,   0,   0,  -5,
     -5,   0,   0,   0,   0,   0,   0,  -5,
     -5,   0,   0,   0,   0,   0,   0,  -5,
      5,  10,  10,  10,  10,  10,  10,   5,
      0,   0,   0,   0,   0,   0,   0,   0
};

constexpr std::array<int, 64> kQueenPST = {
    -20, -10, -10,  -5,  -5, -10, -10, -20,
    -10,   0,   5,   0,   0,   0,   0, -10,
    -10,   5,   5,   5,   5,   5,   0, -10,
      0,   0,   5,   5,   5,   5,   0,  -5,
     -5,   0,   5,   5,   5,   5,   0,  -5,
    -10,   0,   5,   5,   5,   5,   0, -10,
    -10,   0,   0,   0,   0,   0,   0, -10,
    -20, -10, -10,  -5,  -5, -10, -10, -20
};

constexpr std::array<int, 64> kKingMidPST = {
     20,  30,  10,   0,   0,  10,  30,  20,
     20,  20,   0,   0,   0,   0,  20,  20,
    -10, -20, -20, -20, -20, -20, -20, -10,
    -20, -30, -30, -40, -40, -30, -30, -20,
    -30, -40, -40, -50, -50, -40, -40, -30,
    -30, -40, -40, -50, -50, -40, -40, -30,
    -30, -40, -40, -50, -50, -40, -40, -30,
    -30, -40, -40, -50, -50, -40, -40, -30
};

constexpr int pst_bonus(PieceType pt, int sq, Color c) noexcept {
    const int idx = (c == Color::White) ? sq : (sq ^ 56);
    switch (pt) {
        case PieceType::Pawn:   return kPawnPST[idx];
        case PieceType::Knight: return kKnightPST[idx];
        case PieceType::Bishop: return kBishopPST[idx];
        case PieceType::Rook:   return kRookPST[idx];
        case PieceType::Queen:  return kQueenPST[idx];
        case PieceType::King:   return kKingMidPST[idx];
        default:                return 0;
    }
}

} // namespace

int evaluate(const Position& pos) noexcept {
    // Immediate terminal check if a king was captured
    if (!pos.pieces[static_cast<int>(Piece::WKing)]) {
        return (pos.side_to_move == Color::White) ? -kMateScore : kMateScore;
    }
    if (!pos.pieces[static_cast<int>(Piece::BKing)]) {
        return (pos.side_to_move == Color::Black) ? -kMateScore : kMateScore;
    }

    int white_score = 0;
    int black_score = 0;

    for (int pt_i = 0; pt_i < 6; ++pt_i) {
        const auto pt = static_cast<PieceType>(pt_i);
        const int base_val = kPieceValue[pt_i];

        Bitboard w_bb = pos.pieces[static_cast<int>(make_piece(Color::White, pt))];
        while (w_bb) {
            const int sq = static_cast<int>(pop_lsb(w_bb));
            white_score += base_val + pst_bonus(pt, sq, Color::White);
        }

        Bitboard b_bb = pos.pieces[static_cast<int>(make_piece(Color::Black, pt))];
        while (b_bb) {
            const int sq = static_cast<int>(pop_lsb(b_bb));
            black_score += base_val + pst_bonus(pt, sq, Color::Black);
        }
    }

    // Spell inventory & cooldown valuation
    white_score += pos.freeze_charges[0] * kFreezeChargeValue + pos.jump_charges[0] * kJumpChargeValue;
    black_score += pos.freeze_charges[1] * kFreezeChargeValue + pos.jump_charges[1] * kJumpChargeValue;

    if (pos.freeze_cooldown[0] > 0) white_score -= kCooldownPenalty;
    if (pos.jump_cooldown[0] > 0)   white_score -= kCooldownPenalty;
    if (pos.freeze_cooldown[1] > 0) black_score -= kCooldownPenalty;
    if (pos.jump_cooldown[1] > 0)   black_score -= kCooldownPenalty;

    const int net = white_score - black_score;
    return (pos.side_to_move == Color::White) ? net : -net;
}

} // namespace spell_chess