#pragma once

#include "types.hpp"
#include <array>

namespace spell_chess {

inline constexpr Bitboard kFileABB = 0x0101010101010101ULL;
inline constexpr Bitboard kFileBBB = kFileABB << 1;
inline constexpr Bitboard kFileGBB = kFileABB << 6;
inline constexpr Bitboard kFileHBB = kFileABB << 7;

inline constexpr Bitboard kRank1BB = 0x00000000000000FFULL;
inline constexpr Bitboard kRank2BB = kRank1BB << 8;
inline constexpr Bitboard kRank7BB = kRank1BB << 48;
inline constexpr Bitboard kRank8BB = kRank1BB << 56;

// Precomputed compile-time leaper attack tables
inline constexpr std::array<std::array<Bitboard, 64>, 2> kPawnAttacks = []() {
    std::array<std::array<Bitboard, 64>, 2> tbl{};
    for (int sq = 0; sq < 64; ++sq) {
        const Bitboard b = 1ULL << sq;
        tbl[0][sq] = ((b << 7) & ~kFileHBB) | ((b << 9) & ~kFileABB); // White
        tbl[1][sq] = ((b >> 9) & ~kFileHBB) | ((b >> 7) & ~kFileABB); // Black
    }
    return tbl;
}();

inline constexpr std::array<Bitboard, 64> kKnightAttacks = []() {
    std::array<Bitboard, 64> tbl{};
    for (int sq = 0; sq < 64; ++sq) {
        const Bitboard b = 1ULL << sq;
        Bitboard att = 0ULL;
        att |= (b << 17) & ~kFileABB;
        att |= (b << 15) & ~kFileHBB;
        att |= (b << 10) & ~(kFileABB | kFileBBB);
        att |= (b << 6)  & ~(kFileGBB | kFileHBB);
        att |= (b >> 17) & ~kFileHBB;
        att |= (b >> 15) & ~kFileABB;
        att |= (b >> 10) & ~(kFileGBB | kFileHBB);
        att |= (b >> 6)  & ~(kFileABB | kFileBBB);
        tbl[sq] = att;
    }
    return tbl;
}();

inline constexpr std::array<Bitboard, 64> kKingAttacks = []() {
    std::array<Bitboard, 64> tbl{};
    for (int sq = 0; sq < 64; ++sq) {
        const Bitboard b = 1ULL << sq;
        Bitboard att = ((b << 1) & ~kFileABB) | ((b >> 1) & ~kFileHBB);
        const Bitboard row = b | att;
        att |= (row << 8) | (row >> 8);
        tbl[sq] = att;
    }
    return tbl;
}();

// Sliding attacks (pass jump_sq = Square::None for standard chess, or active jump square for Spell Chess)
Bitboard bishop_attacks(Square sq, Bitboard occ, Square jump_sq = Square::None) noexcept;
Bitboard rook_attacks(Square sq, Bitboard occ, Square jump_sq = Square::None) noexcept;

inline Bitboard queen_attacks(Square sq, Bitboard occ, Square jump_sq = Square::None) noexcept {
    return bishop_attacks(sq, occ, jump_sq) | rook_attacks(sq, occ, jump_sq);
}

} // namespace spell_chess