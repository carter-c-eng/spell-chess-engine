#pragma once

#include <cstddef>
#include "types.hpp"
#include <array>
#include <cstdint>
#include <string_view>

namespace spell_chess {

struct StateInfo {
    std::uint8_t castling_rights{0};
    Square ep_square{Square::None};
    int halfmove_clock{0};
    Piece captured_piece{Piece::None};
    std::uint64_t zobrist_key{0};

    // Previous turn's spell state so unmake_move() restores everything in O(1)
    std::array<std::uint8_t, 2> freeze_cooldown{0, 0};
    std::array<std::uint8_t, 2> jump_cooldown{0, 0};
    Bitboard frozen_mask{0ULL};
    Square jump_square{Square::None};
};

struct Position {
    std::array<Bitboard, 12> pieces{};
    std::array<Bitboard, 2> occupancy{};
    Bitboard all_occupancy{0ULL};
    std::array<Piece, 64> mailbox{};

    Color side_to_move{Color::White};
    std::uint8_t castling_rights{0};
    Square ep_square{Square::None};
    int halfmove_clock{0};
    int fullmove_number{1};
    std::uint64_t zobrist_key{0};

    // Spell Chess resources & active effects
    std::array<std::uint8_t, 2> freeze_charges{kInitialFreezeCharges, kInitialFreezeCharges};
    std::array<std::uint8_t, 2> jump_charges{kInitialJumpCharges, kInitialJumpCharges};
    std::array<std::uint8_t, 2> freeze_cooldown{0, 0};
    std::array<std::uint8_t, 2> jump_cooldown{0, 0};
    Bitboard frozen_mask{0ULL};     // 3x3 bitboard of squares frozen for the side to move
    Square jump_square{Square::None}; // Occupied square currently jumpable

    void set_fen(std::string_view fen);
    void make_move(Move m, StateInfo& st);
    void unmake_move(Move m, const StateInfo& st);
    Piece piece_on(Square s) const noexcept { return mailbox[static_cast<std::size_t>(s)]; }
    static Bitboard compute_freeze_zone(Square center) noexcept;
};

} // namespace spell_chess