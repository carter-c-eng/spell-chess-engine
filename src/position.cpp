#include "position.hpp"
#include <cctype>
#include <charconv>

namespace spell_chess {

namespace {

// Compile-time SplitMix64 PRNG for deterministic Zobrist keys
constexpr std::uint64_t splitmix64(std::uint64_t& seed) noexcept {
    std::uint64_t z = (seed += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

struct ZobristTables {
    std::uint64_t piece_sq[12][64]{};
    std::uint64_t side_to_move{};
    std::uint64_t castling[16]{};
    std::uint64_t ep_file[8]{};
    std::uint64_t freeze_charges[2][8]{};
    std::uint64_t jump_charges[2][4]{};
    std::uint64_t freeze_cd[2][4]{};
    std::uint64_t jump_cd[2][4]{};
    std::uint64_t frozen_sq[64]{};
    std::uint64_t jump_sq[65]{};

    constexpr ZobristTables() noexcept {
        std::uint64_t seed = 0x5EED12349876CAFEULL;
        for (int p = 0; p < 12; ++p)
            for (int sq = 0; sq < 64; ++sq)
                piece_sq[p][sq] = splitmix64(seed);
        side_to_move = splitmix64(seed);
        for (int i = 0; i < 16; ++i) castling[i] = splitmix64(seed);
        for (int i = 0; i < 8; ++i) ep_file[i] = splitmix64(seed);
        for (int c = 0; c < 2; ++c) {
            for (int i = 0; i < 8; ++i) freeze_charges[c][i] = splitmix64(seed);
            for (int i = 0; i < 4; ++i) jump_charges[c][i] = splitmix64(seed);
            for (int i = 0; i < 4; ++i) freeze_cd[c][i] = splitmix64(seed);
            for (int i = 0; i < 4; ++i) jump_cd[c][i] = splitmix64(seed);
        }
        for (int sq = 0; sq < 64; ++sq) frozen_sq[sq] = splitmix64(seed);
        for (int sq = 0; sq < 65; ++sq) jump_sq[sq] = splitmix64(seed);
    }
};

inline constexpr ZobristTables kZobrist{};

// Castling rights mask updates when a piece moves from or to a square
constexpr std::array<std::uint8_t, 64> kCastleMask = []() {
    std::array<std::uint8_t, 64> m{};
    m.fill(15);
    m[static_cast<int>(Square::A1)] &= ~2; // White Q
    m[static_cast<int>(Square::E1)] &= ~3; // White K+Q
    m[static_cast<int>(Square::H1)] &= ~1; // White K
    m[static_cast<int>(Square::A8)] &= ~8; // Black q
    m[static_cast<int>(Square::E8)] &= ~12; // Black k+q
    m[static_cast<int>(Square::H8)] &= ~4; // Black k
    return m;
}();

Piece char_to_piece(char ch) noexcept {
    switch (ch) {
        case 'P': return Piece::WPawn;   case 'N': return Piece::WKnight;
        case 'B': return Piece::WBishop; case 'R': return Piece::WRook;
        case 'Q': return Piece::WQueen;  case 'K': return Piece::WKing;
        case 'p': return Piece::BPawn;   case 'n': return Piece::BKnight;
        case 'b': return Piece::BBishop; case 'r': return Piece::BRook;
        case 'q': return Piece::BQueen;  case 'k': return Piece::BKing;
        default:  return Piece::None;
    }
}

Piece promo_piece(Color c, MoveFlag f) noexcept {
    switch (f) {
        case MoveFlag::PromoKnight:
        case MoveFlag::PromoKnightCapture: return make_piece(c, PieceType::Knight);
        case MoveFlag::PromoBishop:
        case MoveFlag::PromoBishopCapture: return make_piece(c, PieceType::Bishop);
        case MoveFlag::PromoRook:
        case MoveFlag::PromoRookCapture:   return make_piece(c, PieceType::Rook);
        default:                           return make_piece(c, PieceType::Queen);
    }
}

std::uint64_t compute_full_hash(const Position& pos) noexcept {
    std::uint64_t h = 0;
    for (int sq = 0; sq < 64; ++sq) {
        const Piece p = pos.mailbox[sq];
        if (p != Piece::None)
            h ^= kZobrist.piece_sq[static_cast<int>(p)][sq];
    }
    if (pos.side_to_move == Color::Black) h ^= kZobrist.side_to_move;
    h ^= kZobrist.castling[pos.castling_rights];
    if (pos.ep_square != Square::None) h ^= kZobrist.ep_file[file_of(pos.ep_square)];

    for (int c = 0; c < 2; ++c) {
        h ^= kZobrist.freeze_charges[c][pos.freeze_charges[c]];
        h ^= kZobrist.jump_charges[c][pos.jump_charges[c]];
        h ^= kZobrist.freeze_cd[c][pos.freeze_cooldown[c]];
        h ^= kZobrist.jump_cd[c][pos.jump_cooldown[c]];
    }
    Bitboard fm = pos.frozen_mask;
    while (fm) {
        const Square s = pop_lsb(fm);
        h ^= kZobrist.frozen_sq[static_cast<int>(s)];
    }
    h ^= kZobrist.jump_sq[static_cast<int>(pos.jump_square)];
    return h;
}

} // namespace

Bitboard Position::compute_freeze_zone(Square center) noexcept {
    if (center == Square::None) return 0ULL;
    const int cf = file_of(center);
    const int cr = rank_of(center);
    Bitboard mask = 0ULL;
    for (int dr = -1; dr <= 1; ++dr) {
        for (int df = -1; df <= 1; ++df) {
            const int r = cr + dr;
            const int f = cf + df;
            if (r >= 0 && r < 8 && f >= 0 && f < 8) {
                mask |= (1ULL << (r * 8 + f));
            }
        }
    }
    return mask;
}

void Position::set_fen(std::string_view fen) {
    pieces.fill(0ULL);
    occupancy.fill(0ULL);
    all_occupancy = 0ULL;
    mailbox.fill(Piece::None);
    castling_rights = 0;
    ep_square = Square::None;
    halfmove_clock = 0;
    fullmove_number = 1;

    freeze_charges = {kInitialFreezeCharges, kInitialFreezeCharges};
    jump_charges = {kInitialJumpCharges, kInitialJumpCharges};
    freeze_cooldown = {0, 0};
    jump_cooldown = {0, 0};
    frozen_mask = 0ULL;
    jump_square = Square::None;

    std::size_t idx = 0;
    int rank = 7;
    int file = 0;

    // 1. Piece placement
    while (idx < fen.size() && fen[idx] != ' ') {
        const char ch = fen[idx++];
        if (ch == '/') {
            --rank;
            file = 0;
        } else if (ch >= '1' && ch <= '8') {
            file += (ch - '0');
        } else {
            const Piece p = char_to_piece(ch);
            if (p != Piece::None) {
                const int sq = rank * 8 + file;
                const Bitboard bb = 1ULL << sq;
                pieces[static_cast<int>(p)] |= bb;
                occupancy[static_cast<int>(color_of(p))] |= bb;
                all_occupancy |= bb;
                mailbox[sq] = p;
                ++file;
            }
        }
    }

    // 2. Side to move
    if (++idx < fen.size()) {
        side_to_move = (fen[idx] == 'b') ? Color::Black : Color::White;
        idx += 2;
    }

    // 3. Castling rights
    while (idx < fen.size() && fen[idx] != ' ') {
        switch (fen[idx++]) {
            case 'K': castling_rights |= 1; break;
            case 'Q': castling_rights |= 2; break;
            case 'k': castling_rights |= 4; break;
            case 'q': castling_rights |= 8; break;
            default: break;
        }
    }

    // 4. En passant square
    if (++idx < fen.size() && fen[idx] != '-') {
        const int f = fen[idx] - 'a';
        const int r = fen[idx + 1] - '1';
        ep_square = static_cast<Square>(r * 8 + f);
        idx += 3;
    } else {
        idx += 2;
    }

    // 5. Halfmove clock & fullmove number
    if (idx < fen.size()) {
        auto res = std::from_chars(fen.data() + idx, fen.data() + fen.size(), halfmove_clock);
        if (res.ptr < fen.data() + fen.size()) {
            std::from_chars(res.ptr + 1, fen.data() + fen.size(), fullmove_number);
        }
    }

    zobrist_key = compute_full_hash(*this);
}

void Position::make_move(Move m, StateInfo& st) {
    // Save reversible state
    st.castling_rights = castling_rights;
    st.ep_square = ep_square;
    st.halfmove_clock = halfmove_clock;
    st.captured_piece = Piece::None;
    st.zobrist_key = zobrist_key;
    st.freeze_cooldown = freeze_cooldown;
    st.jump_cooldown = jump_cooldown;
    st.frozen_mask = frozen_mask;
    st.jump_square = jump_square;

    const Color us = side_to_move;
    const Color them = ~us;
    const int us_idx = static_cast<int>(us);

    const Square from = m.from();
    const Square to = m.to();
    const MoveFlag flag = m.flag();
    const Piece moving_piece = mailbox[static_cast<int>(from)];

    // Helper lambdas to update bitboards + mailbox + Zobrist atomically
    auto remove_piece = [&](Piece p, Square s) {
        const Bitboard bb = square_bb(s);
        pieces[static_cast<int>(p)] ^= bb;
        occupancy[static_cast<int>(color_of(p))] ^= bb;
        all_occupancy ^= bb;
        mailbox[static_cast<int>(s)] = Piece::None;
        zobrist_key ^= kZobrist.piece_sq[static_cast<int>(p)][static_cast<int>(s)];
    };

    auto put_piece = [&](Piece p, Square s) {
        const Bitboard bb = square_bb(s);
        pieces[static_cast<int>(p)] ^= bb;
        occupancy[static_cast<int>(color_of(p))] ^= bb;
        all_occupancy ^= bb;
        mailbox[static_cast<int>(s)] = p;
        zobrist_key ^= kZobrist.piece_sq[static_cast<int>(p)][static_cast<int>(s)];
    };

    // Clear old EP hash
    if (ep_square != Square::None) {
        zobrist_key ^= kZobrist.ep_file[file_of(ep_square)];
        ep_square = Square::None;
    }

    // 1. Handle captures
    if (flag == MoveFlag::EnPassant) {
        const Square cap_sq = static_cast<Square>(static_cast<int>(to) + (us == Color::White ? -8 : 8));
        st.captured_piece = mailbox[static_cast<int>(cap_sq)];
        remove_piece(st.captured_piece, cap_sq);
    } else if (m.is_capture()) {
        st.captured_piece = mailbox[static_cast<int>(to)];
        remove_piece(st.captured_piece, to);
    }

    // 2. Move the piece (and handle promotions / castling rooks)
    remove_piece(moving_piece, from);
    if (m.is_promotion()) {
        put_piece(promo_piece(us, flag), to);
    } else {
        put_piece(moving_piece, to);
    }

    if (flag == MoveFlag::DoublePawnPush) {
        ep_square = static_cast<Square>(static_cast<int>(from) + (us == Color::White ? 8 : -8));
        zobrist_key ^= kZobrist.ep_file[file_of(ep_square)];
    } else if (flag == MoveFlag::KingCastle) {
        const Square r_from = (us == Color::White) ? Square::H1 : Square::H8;
        const Square r_to   = (us == Color::White) ? Square::F1 : Square::F8;
        const Piece rook = make_piece(us, PieceType::Rook);
        remove_piece(rook, r_from);
        put_piece(rook, r_to);
    } else if (flag == MoveFlag::QueenCastle) {
        const Square r_from = (us == Color::White) ? Square::A1 : Square::A8;
        const Square r_to   = (us == Color::White) ? Square::D1 : Square::D8;
        const Piece rook = make_piece(us, PieceType::Rook);
        remove_piece(rook, r_from);
        put_piece(rook, r_to);
    }

    // 3. Update castling rights & halfmove clock
    zobrist_key ^= kZobrist.castling[castling_rights];
    castling_rights &= kCastleMask[static_cast<int>(from)] & kCastleMask[static_cast<int>(to)];
    zobrist_key ^= kZobrist.castling[castling_rights];

    if (type_of(moving_piece) == PieceType::Pawn || m.is_capture()) {
        halfmove_clock = 0;
    } else {
        ++halfmove_clock;
    }
    if (us == Color::Black) ++fullmove_number;

    // 4. Transition Spell Chess effects for the upcoming turn
    // Previous freeze zone and jump square expire after the turn completes
    Bitboard old_fm = frozen_mask;
    while (old_fm) {
        zobrist_key ^= kZobrist.frozen_sq[static_cast<int>(pop_lsb(old_fm))];
    }
    frozen_mask = 0ULL;

    zobrist_key ^= kZobrist.jump_sq[static_cast<int>(jump_square)];
    jump_square = Square::None;

    // Tick down active side's cooldowns at the end of their turn
    zobrist_key ^= kZobrist.freeze_cd[us_idx][freeze_cooldown[us_idx]];
    zobrist_key ^= kZobrist.jump_cd[us_idx][jump_cooldown[us_idx]];
    if (freeze_cooldown[us_idx] > 0) --freeze_cooldown[us_idx];
    if (jump_cooldown[us_idx] > 0) --jump_cooldown[us_idx];

    // Apply any spell cast on this turn
    if (m.spell() == SpellType::Freeze) {
        zobrist_key ^= kZobrist.freeze_charges[us_idx][freeze_charges[us_idx]];
        --freeze_charges[us_idx];
        zobrist_key ^= kZobrist.freeze_charges[us_idx][freeze_charges[us_idx]];

        freeze_cooldown[us_idx] = kSpellCooldownTurns;
        frozen_mask = compute_freeze_zone(m.spell_sq());
        Bitboard new_fm = frozen_mask;
        while (new_fm) {
            zobrist_key ^= kZobrist.frozen_sq[static_cast<int>(pop_lsb(new_fm))];
        }
    } else if (m.spell() == SpellType::Jump) {
        zobrist_key ^= kZobrist.jump_charges[us_idx][jump_charges[us_idx]];
        --jump_charges[us_idx];
        zobrist_key ^= kZobrist.jump_charges[us_idx][jump_charges[us_idx]];

        jump_cooldown[us_idx] = kSpellCooldownTurns;
        // Track destination if the piece on spell_sq moved during this turn
        jump_square = (m.spell_sq() == from) ? to : m.spell_sq();
    }

    zobrist_key ^= kZobrist.freeze_cd[us_idx][freeze_cooldown[us_idx]];
    zobrist_key ^= kZobrist.jump_cd[us_idx][jump_cooldown[us_idx]];
    zobrist_key ^= kZobrist.jump_sq[static_cast<int>(jump_square)];

    // 5. Flip side to move
    side_to_move = them;
    zobrist_key ^= kZobrist.side_to_move;
}

void Position::unmake_move(Move m, const StateInfo& st) {
    side_to_move = ~side_to_move;
    const Color us = side_to_move;
    const int us_idx = static_cast<int>(us);

    if (us == Color::Black) --fullmove_number;

    const Square from = m.from();
    const Square to = m.to();
    const MoveFlag flag = m.flag();

    auto remove_piece = [&](Piece p, Square s) {
        const Bitboard bb = square_bb(s);
        pieces[static_cast<int>(p)] ^= bb;
        occupancy[static_cast<int>(color_of(p))] ^= bb;
        all_occupancy ^= bb;
        mailbox[static_cast<int>(s)] = Piece::None;
    };

    auto put_piece = [&](Piece p, Square s) {
        const Bitboard bb = square_bb(s);
        pieces[static_cast<int>(p)] ^= bb;
        occupancy[static_cast<int>(color_of(p))] ^= bb;
        all_occupancy ^= bb;
        mailbox[static_cast<int>(s)] = p;
    };

    // Undo castling rook movement
    if (flag == MoveFlag::KingCastle) {
        const Square r_from = (us == Color::White) ? Square::H1 : Square::H8;
        const Square r_to   = (us == Color::White) ? Square::F1 : Square::F8;
        const Piece rook = make_piece(us, PieceType::Rook);
        remove_piece(rook, r_to);
        put_piece(rook, r_from);
    } else if (flag == MoveFlag::QueenCastle) {
        const Square r_from = (us == Color::White) ? Square::A1 : Square::A8;
        const Square r_to   = (us == Color::White) ? Square::D1 : Square::D8;
        const Piece rook = make_piece(us, PieceType::Rook);
        remove_piece(rook, r_to);
        put_piece(rook, r_from);
    }

    // Move piece back from 'to' to 'from' (reverting promotion if needed)
    const Piece moved_piece = mailbox[static_cast<int>(to)];
    remove_piece(moved_piece, to);
    const Piece orig_piece = m.is_promotion() ? make_piece(us, PieceType::Pawn) : moved_piece;
    put_piece(orig_piece, from);

    // Restore captured piece
    if (flag == MoveFlag::EnPassant) {
        const Square cap_sq = static_cast<Square>(static_cast<int>(to) + (us == Color::White ? -8 : 8));
        put_piece(st.captured_piece, cap_sq);
    } else if (st.captured_piece != Piece::None) {
        put_piece(st.captured_piece, to);
    }

    // Refund spell charge if a spell was cast on this ply
    if (m.spell() == SpellType::Freeze) ++freeze_charges[us_idx];
    else if (m.spell() == SpellType::Jump) ++jump_charges[us_idx];

    // Restore saved StateInfo fields in O(1)
    castling_rights = st.castling_rights;
    ep_square = st.ep_square;
    halfmove_clock = st.halfmove_clock;
    zobrist_key = st.zobrist_key;
    freeze_cooldown = st.freeze_cooldown;
    jump_cooldown = st.jump_cooldown;
    frozen_mask = st.frozen_mask;
    jump_square = st.jump_square;
}

} // namespace spell_chess