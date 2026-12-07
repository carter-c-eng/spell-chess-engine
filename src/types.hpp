#pragma once

#include <bit>
#include <cstdint>

namespace spell_chess {

using Bitboard = std::uint64_t;

enum class Color : std::uint8_t { White = 0, Black = 1 };

constexpr Color operator~(Color c) noexcept {
    return static_cast<Color>(static_cast<std::uint8_t>(c) ^ 1);
}

enum class PieceType : std::uint8_t {
    Pawn = 0, Knight, Bishop, Rook, Queen, King, None
};

enum class Piece : std::uint8_t {
    WPawn = 0, WKnight, WBishop, WRook, WQueen, WKing,
    BPawn = 6, BKnight, BBishop, BRook, BQueen, BKing,
    None = 12
};

constexpr Piece make_piece(Color c, PieceType pt) noexcept {
    return static_cast<Piece>(static_cast<std::uint8_t>(c) * 6 + static_cast<std::uint8_t>(pt));
}

constexpr Color color_of(Piece p) noexcept {
    return static_cast<Color>(static_cast<std::uint8_t>(p) / 6);
}

constexpr PieceType type_of(Piece p) noexcept {
    return static_cast<PieceType>(static_cast<std::uint8_t>(p) % 6);
}

enum class Square : std::uint8_t {
    A1 = 0, B1, C1, D1, E1, F1, G1, H1,
    A2, B2, C2, D2, E2, F2, G2, H2,
    A3, B3, C3, D3, E3, F3, G3, H3,
    A4, B4, C4, D4, E4, F4, G4, H4,
    A5, B5, C5, D5, E5, F5, G5, H5,
    A6, B6, C6, D6, E6, F6, G6, H6,
    A7, B7, C7, D7, E7, F7, G7, H7,
    A8, B8, C8, D8, E8, F8, G8, H8,
    None = 64
};

constexpr Bitboard square_bb(Square s) noexcept {
    return 1ULL << static_cast<std::uint8_t>(s);
}

constexpr int file_of(Square s) noexcept { return static_cast<int>(s) & 7; }
constexpr int rank_of(Square s) noexcept { return static_cast<int>(s) >> 3; }

// C++20/23 hardware bitboard intrinsics (compiles to TZCNT / POPCNT / BLSR)
constexpr Square lsb(Bitboard b) noexcept {
    return static_cast<Square>(std::countr_zero(b));
}

constexpr Square pop_lsb(Bitboard& b) noexcept {
    const Square s = lsb(b);
    b &= b - 1;
    return s;
}

constexpr int popcount(Bitboard b) noexcept {
    return std::popcount(b);
}

enum class MoveFlag : std::uint8_t {
    Quiet = 0,
    DoublePawnPush = 1,
    KingCastle = 2,
    QueenCastle = 3,
    Capture = 4,
    EnPassant = 5,
    PromoKnight = 8,
    PromoBishop = 9,
    PromoRook = 10,
    PromoQueen = 11,
    PromoKnightCapture = 12,
    PromoBishopCapture = 13,
    PromoRookCapture = 14,
    PromoQueenCapture = 15
};

enum class SpellType : std::uint8_t {
    None = 0,
    Freeze = 1,
    Jump = 2
};

// Packed 32-bit Move layout:
// Bits  0..5  : from square (0..63)
// Bits  6..11 : to square (0..63)
// Bits 12..15 : MoveFlag (4 bits)
// Bits 16..17 : SpellType (0 = None, 1 = Freeze, 2 = Jump)
// Bits 18..24 : Spell target square (0..63, or 64 = None)
struct Move {
    std::uint32_t raw{0};

    constexpr Move() noexcept = default;
    constexpr explicit Move(std::uint32_t r) noexcept : raw(r) {}

    static constexpr Move make(Square from, Square to,
                               MoveFlag flag = MoveFlag::Quiet,
                               SpellType spell = SpellType::None,
                               Square spell_sq = Square::None) noexcept {
        return Move{
            (static_cast<std::uint32_t>(from) & 0x3Fu) |
            ((static_cast<std::uint32_t>(to) & 0x3Fu) << 6) |
            ((static_cast<std::uint32_t>(flag) & 0x0Fu) << 12) |
            ((static_cast<std::uint32_t>(spell) & 0x03u) << 16) |
            ((static_cast<std::uint32_t>(spell_sq) & 0x7Fu) << 18)
        };
    }

    constexpr Square from() const noexcept { return static_cast<Square>(raw & 0x3Fu); }
    constexpr Square to() const noexcept { return static_cast<Square>((raw >> 6) & 0x3Fu); }
    constexpr MoveFlag flag() const noexcept { return static_cast<MoveFlag>((raw >> 12) & 0x0Fu); }
    constexpr SpellType spell() const noexcept { return static_cast<SpellType>((raw >> 16) & 0x03u); }
    constexpr Square spell_sq() const noexcept { return static_cast<Square>((raw >> 18) & 0x7Fu); }

    constexpr bool is_capture() const noexcept { return (static_cast<std::uint8_t>(flag()) & 4u) != 0; }
    constexpr bool is_promotion() const noexcept { return (static_cast<std::uint8_t>(flag()) & 8u) != 0; }
    constexpr bool operator==(const Move&) const noexcept = default;
};
inline constexpr int kInitialFreezeCharges = 4; // Chess.com standard is 5; set to 4 per your spec
inline constexpr int kInitialJumpCharges   = 2;
inline constexpr int kSpellCooldownTurns   = 3;
} // namespace spell_chess