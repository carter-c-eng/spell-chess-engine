#include "movegen.hpp"
#include "bitboard.hpp"

namespace spell_chess {

bool is_square_attacked(const Position& pos, Square sq, Color attacker) noexcept {
    const int att_idx = static_cast<int>(attacker);
    const Bitboard unfrozen = ~pos.frozen_mask;

    // 1. Pawns (reverse lookup: a pawn of `attacker` on `sq` as if `~attacker` attacks `sq`)
    const Bitboard pawns = pos.pieces[static_cast<int>(make_piece(attacker, PieceType::Pawn))] & unfrozen;
    if (kPawnAttacks[static_cast<int>(~attacker)][static_cast<int>(sq)] & pawns) return true;

    // 2. Knights
    const Bitboard knights = pos.pieces[static_cast<int>(make_piece(attacker, PieceType::Knight))] & unfrozen;
    if (kKnightAttacks[static_cast<int>(sq)] & knights) return true;

    // 3. King (Note: in Spell Chess, a frozen king still controls adjacent squares so kings cannot touch)
    const Bitboard kings = pos.pieces[static_cast<int>(make_piece(attacker, PieceType::King))];
    if (kKingAttacks[static_cast<int>(sq)] & kings) return true;

    // 4. Diagonal sliders (Bishops + Queens)
    const Bitboard diag_sliders = (pos.pieces[static_cast<int>(make_piece(attacker, PieceType::Bishop))] |
                                   pos.pieces[static_cast<int>(make_piece(attacker, PieceType::Queen))]) & unfrozen;
    if (bishop_attacks(sq, pos.all_occupancy, pos.jump_square) & diag_sliders) return true;

    // 5. Orthogonal sliders (Rooks + Queens)
    const Bitboard ortho_sliders = (pos.pieces[static_cast<int>(make_piece(attacker, PieceType::Rook))] |
                                    pos.pieces[static_cast<int>(make_piece(attacker, PieceType::Queen))]) & unfrozen;
    if (rook_attacks(sq, pos.all_occupancy, pos.jump_square) & ortho_sliders) return true;

    (void)att_idx;
    return false;
}

bool in_check(const Position& pos, Color side) noexcept {
    const Bitboard king_bb = pos.pieces[static_cast<int>(make_piece(side, PieceType::King))];
    if (!king_bb) return false;
    return is_square_attacked(pos, lsb(king_bb), ~side);
}

namespace {

void append_pawn_promotions(MoveList& list, Square from, Square to, bool is_cap,
                            SpellType spell, Square spell_sq) {
    if (is_cap) {
        list.push(Move::make(from, to, MoveFlag::PromoQueenCapture, spell, spell_sq));
        list.push(Move::make(from, to, MoveFlag::PromoRookCapture, spell, spell_sq));
        list.push(Move::make(from, to, MoveFlag::PromoBishopCapture, spell, spell_sq));
        list.push(Move::make(from, to, MoveFlag::PromoKnightCapture, spell, spell_sq));
    } else {
        list.push(Move::make(from, to, MoveFlag::PromoQueen, spell, spell_sq));
        list.push(Move::make(from, to, MoveFlag::PromoRook, spell, spell_sq));
        list.push(Move::make(from, to, MoveFlag::PromoBishop, spell, spell_sq));
        list.push(Move::make(from, to, MoveFlag::PromoKnight, spell, spell_sq));
    }
}

void generate_pseudo_moves_with_spell(const Position& pos, MoveList& list,
                                      SpellType spell, Square spell_sq,
                                      Square effective_jump_sq) {
    const Color us = pos.side_to_move;
    const Color them = ~us;
    const int us_idx = static_cast<int>(us);
    const Bitboard us_occ = pos.occupancy[us_idx];
    const Bitboard them_occ = pos.occupancy[static_cast<int>(them)];
    const Bitboard occ = pos.all_occupancy;
    const Bitboard empty = ~occ;
    const Bitboard active_freeze = pos.frozen_mask |
        (spell == SpellType::Freeze ? Position::compute_freeze_zone(spell_sq) : 0ULL);
    const Bitboard movable = ~active_freeze;

    // 1. Pawns
    Bitboard pawns = pos.pieces[static_cast<int>(make_piece(us, PieceType::Pawn))] & movable;
    const Bitboard promo_rank = (us == Color::White) ? kRank7BB : kRank2BB;
    const Bitboard start_rank = (us == Color::White) ? kRank2BB : kRank7BB;
    const int push_dir = (us == Color::White) ? 8 : -8;

    while (pawns) {
        const Square from = pop_lsb(pawns);
        const Bitboard from_bb = square_bb(from);
        const bool is_promo = (from_bb & promo_rank) != 0;

        // Single push
        const Square to1 = static_cast<Square>(static_cast<int>(from) + push_dir);
        if (square_bb(to1) & empty) {
            if (is_promo) {
                append_pawn_promotions(list, from, to1, false, spell, spell_sq);
            } else {
                list.push(Move::make(from, to1, MoveFlag::Quiet, spell, spell_sq));
                // Double push
                if (from_bb & start_rank) {
                    const Square to2 = static_cast<Square>(static_cast<int>(from) + 2 * push_dir);
                    if (square_bb(to2) & empty) {
                        list.push(Move::make(from, to2, MoveFlag::DoublePawnPush, spell, spell_sq));
                    }
                }
            }
        }

        // Captures
        Bitboard caps = kPawnAttacks[us_idx][static_cast<int>(from)] & them_occ;
        while (caps) {
            const Square to = pop_lsb(caps);
            if (is_promo) {
                append_pawn_promotions(list, from, to, true, spell, spell_sq);
            } else {
                list.push(Move::make(from, to, MoveFlag::Capture, spell, spell_sq));
            }
        }

        // En Passant
        if (pos.ep_square != Square::None &&
            (kPawnAttacks[us_idx][static_cast<int>(from)] & square_bb(pos.ep_square))) {
            list.push(Move::make(from, pos.ep_square, MoveFlag::EnPassant, spell, spell_sq));
        }
    }

    // 2. Knights
    Bitboard knights = pos.pieces[static_cast<int>(make_piece(us, PieceType::Knight))] & movable;
    while (knights) {
        const Square from = pop_lsb(knights);
        Bitboard att = kKnightAttacks[static_cast<int>(from)] & ~us_occ;
        while (att) {
            const Square to = pop_lsb(att);
            const MoveFlag flag = (square_bb(to) & them_occ) ? MoveFlag::Capture : MoveFlag::Quiet;
            list.push(Move::make(from, to, flag, spell, spell_sq));
        }
    }

    // 3. Bishops
    Bitboard bishops = pos.pieces[static_cast<int>(make_piece(us, PieceType::Bishop))] & movable;
    while (bishops) {
        const Square from = pop_lsb(bishops);
        Bitboard att = bishop_attacks(from, occ, effective_jump_sq) & ~us_occ;
        while (att) {
            const Square to = pop_lsb(att);
            const MoveFlag flag = (square_bb(to) & them_occ) ? MoveFlag::Capture : MoveFlag::Quiet;
            list.push(Move::make(from, to, flag, spell, spell_sq));
        }
    }

    // 4. Rooks
    Bitboard rooks = pos.pieces[static_cast<int>(make_piece(us, PieceType::Rook))] & movable;
    while (rooks) {
        const Square from = pop_lsb(rooks);
        Bitboard att = rook_attacks(from, occ, effective_jump_sq) & ~us_occ;
        while (att) {
            const Square to = pop_lsb(att);
            const MoveFlag flag = (square_bb(to) & them_occ) ? MoveFlag::Capture : MoveFlag::Quiet;
            list.push(Move::make(from, to, flag, spell, spell_sq));
        }
    }

    // 5. Queens
    Bitboard queens = pos.pieces[static_cast<int>(make_piece(us, PieceType::Queen))] & movable;
    while (queens) {
        const Square from = pop_lsb(queens);
        Bitboard att = queen_attacks(from, occ, effective_jump_sq) & ~us_occ;
        while (att) {
            const Square to = pop_lsb(att);
            const MoveFlag flag = (square_bb(to) & them_occ) ? MoveFlag::Capture : MoveFlag::Quiet;
            list.push(Move::make(from, to, flag, spell, spell_sq));
        }
    }

    // 6. King & Castling
    Bitboard kings = pos.pieces[static_cast<int>(make_piece(us, PieceType::King))] & movable;
    if (kings) {
        const Square from = lsb(kings);
        Bitboard att = kKingAttacks[static_cast<int>(from)] & ~us_occ;
        while (att) {
            const Square to = pop_lsb(att);
            const MoveFlag flag = (square_bb(to) & them_occ) ? MoveFlag::Capture : MoveFlag::Quiet;
            list.push(Move::make(from, to, flag, spell, spell_sq));
        }

        // Castling (neither king nor rook can be frozen, path must be empty, king cannot castle out of/through check)
        if (us == Color::White && from == Square::E1) {
            if ((pos.castling_rights & 1) && !(occ & (square_bb(Square::F1) | square_bb(Square::G1))) &&
                !(active_freeze & square_bb(Square::H1)) &&
                !is_square_attacked(pos, Square::E1, them) &&
                !is_square_attacked(pos, Square::F1, them)) {
                list.push(Move::make(Square::E1, Square::G1, MoveFlag::KingCastle, spell, spell_sq));
            }
            if ((pos.castling_rights & 2) &&
                !(occ & (square_bb(Square::D1) | square_bb(Square::C1) | square_bb(Square::B1))) &&
                !(active_freeze & square_bb(Square::A1)) &&
                !is_square_attacked(pos, Square::E1, them) &&
                !is_square_attacked(pos, Square::D1, them)) {
                list.push(Move::make(Square::E1, Square::C1, MoveFlag::QueenCastle, spell, spell_sq));
            }
        } else if (us == Color::Black && from == Square::E8) {
            if ((pos.castling_rights & 4) && !(occ & (square_bb(Square::F8) | square_bb(Square::G8))) &&
                !(active_freeze & square_bb(Square::H8)) &&
                !is_square_attacked(pos, Square::E8, them) &&
                !is_square_attacked(pos, Square::F8, them)) {
                list.push(Move::make(Square::E8, Square::G8, MoveFlag::KingCastle, spell, spell_sq));
            }
            if ((pos.castling_rights & 8) &&
                !(occ & (square_bb(Square::D8) | square_bb(Square::C8) | square_bb(Square::B8))) &&
                !(active_freeze & square_bb(Square::A8)) &&
                !is_square_attacked(pos, Square::E8, them) &&
                !is_square_attacked(pos, Square::D8, them)) {
                list.push(Move::make(Square::E8, Square::C8, MoveFlag::QueenCastle, spell, spell_sq));
            }
        }
    }
}

void filter_legal_moves(Position& pos, const MoveList& pseudo, MoveList& legal) {
    const Color us = pos.side_to_move;
    StateInfo st{};
    for (const Move m : pseudo) {
        pos.make_move(m, st);
        const bool illegal = in_check(pos, us);
        pos.unmake_move(m, st);
        if (!illegal) {
            legal.push(m);
        }
    }
}

} // namespace

void generate_standard_legal_moves(Position& pos, MoveList& list) {
    list.count = 0;
    if (!pos.pieces[static_cast<int>(Piece::WKing)] || !pos.pieces[static_cast<int>(Piece::BKing)]) {
        return;
    }
    MoveList pseudo{};
    generate_pseudo_moves_with_spell(pos, pseudo, SpellType::None, Square::None, pos.jump_square);
    filter_legal_moves(pos, pseudo, list);
}

void generate_legal_moves(Position& pos, MoveList& list) {
    list.count = 0;
    if (!pos.pieces[static_cast<int>(Piece::WKing)] || !pos.pieces[static_cast<int>(Piece::BKing)]) {
        return;
    }
    MoveList pseudo{};

    // 1. No spell cast this turn
    generate_pseudo_moves_with_spell(pos, pseudo, SpellType::None, Square::None, pos.jump_square);

    const int us_idx = static_cast<int>(pos.side_to_move);
    const Bitboard them_occ = pos.occupancy[static_cast<int>(~pos.side_to_move)];

    // 2. Freeze spell (if charges > 0 and cooldown == 0)
    if (pos.freeze_charges[us_idx] > 0 && pos.freeze_cooldown[us_idx] == 0) {
        for (int sq = 0; sq < 64; ++sq) {
            const Square target = static_cast<Square>(sq);
            const Bitboard zone = Position::compute_freeze_zone(target);
            // Only cast Freeze on zones that actually freeze at least one enemy piece
            if (zone & them_occ) {
                generate_pseudo_moves_with_spell(pos, pseudo, SpellType::Freeze, target, pos.jump_square);
            }
        }
    }

    // 3. Jump spell (if charges > 0 and cooldown == 0)
    if (pos.jump_charges[us_idx] > 0 && pos.jump_cooldown[us_idx] == 0) {
        Bitboard occ = pos.all_occupancy;
        while (occ) {
            const Square target = pop_lsb(occ);
            generate_pseudo_moves_with_spell(pos, pseudo, SpellType::Jump, target, target);
        }
    }

    filter_legal_moves(pos, pseudo, list);
}

} // namespace spell_chess