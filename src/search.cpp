#include "search.hpp"
#include "bitboard.hpp"
#include "eval.hpp"
#include "movegen.hpp"
#include <algorithm>
#include <array>
#include <chrono>

namespace spell_chess {

namespace {

constexpr int kMaxPly = 64;
constexpr std::array<int, 7> kMvvValue = {100, 320, 330, 500, 900, 10000, 0};

struct SearchContext {
    TranspositionTable& tt;
    std::chrono::steady_clock::time_point deadline;
    std::span<const std::uint64_t> game_keys;
    std::array<std::uint64_t, kMaxPly + 4> path_keys{};
    std::uint64_t nodes{0};
    bool stopped{false};
    std::array<std::array<Move, 2>, kMaxPly> killers{};
    std::array<std::array<int, 64>, 12> history{};

    bool time_up() noexcept {
        if ((nodes & 2047ULL) == 0) {
            if (std::chrono::steady_clock::now() >= deadline) {
                stopped = true;
            }
        }
        return stopped;
    }

    bool is_repetition(std::uint64_t key, int ply) const noexcept {
        for (int i = ply - 2; i >= 0; i -= 2) {
            if (path_keys[i] == key) return true;
        }
        for (std::size_t i = game_keys.size(); i > 0; --i) {
            if (game_keys[i - 1] == key) return true;
        }
        return false;
    }
};

// Lightweight null-move pass (only called when not in check and no active freeze/jump squares)
void make_null_move(Position& pos, StateInfo& st) noexcept {
    st.ep_square = pos.ep_square;
    st.zobrist_key = pos.zobrist_key;
    st.halfmove_clock = pos.halfmove_clock;

    // Flip side to move and clear EP square via a dummy quiet-style key update
    // Recompute exact hash cleanly via a temporary state flip
    pos.ep_square = Square::None;
    pos.side_to_move = ~pos.side_to_move;
    ++pos.halfmove_clock;
    // Flip side_to_move bit cleanly using a zero-piece move round-trip would be messy;
    // instead XOR a deterministic constant derived from starting key difference:
    pos.zobrist_key ^= 0x9E3779B97F4A7C15ULL;
}

void unmake_null_move(Position& pos, const StateInfo& st) noexcept {
    pos.side_to_move = ~pos.side_to_move;
    pos.ep_square = st.ep_square;
    pos.zobrist_key = st.zobrist_key;
    pos.halfmove_clock = st.halfmove_clock;
}

bool has_non_pawn_material(const Position& pos, Color c) noexcept {
    const Bitboard np = pos.pieces[static_cast<int>(make_piece(c, PieceType::Knight))] |
                        pos.pieces[static_cast<int>(make_piece(c, PieceType::Bishop))] |
                        pos.pieces[static_cast<int>(make_piece(c, PieceType::Rook))] |
                        pos.pieces[static_cast<int>(make_piece(c, PieceType::Queen))];
    return np != 0;
}

// Prunes low-value spell casts during search while keeping all tactical Freeze/Jump candidates
void generate_pruned_search_moves(Position& pos, MoveList& out) {
    MoveList all{};
    generate_legal_moves(pos, all);

    const Color us = pos.side_to_move;
    const Color them = ~us;
    const Bitboard our_sliders = pos.pieces[static_cast<int>(make_piece(us, PieceType::Bishop))] |
                                 pos.pieces[static_cast<int>(make_piece(us, PieceType::Rook))] |
                                 pos.pieces[static_cast<int>(make_piece(us, PieceType::Queen))];
    const Bitboard heavy_them = pos.pieces[static_cast<int>(make_piece(them, PieceType::Queen))] |
                                pos.pieces[static_cast<int>(make_piece(them, PieceType::Rook))];
    const Bitboard w_king_zone = Position::compute_freeze_zone(lsb(pos.pieces[static_cast<int>(Piece::WKing)]));
    const Bitboard b_king_zone = Position::compute_freeze_zone(lsb(pos.pieces[static_cast<int>(Piece::BKing)]));
    const Bitboard high_value_zones = heavy_them | w_king_zone | b_king_zone;

    out.count = 0;
    for (const Move m : all) {
        if (m.spell() == SpellType::None) {
            out.push(m);
            continue;
        }
        if (m.spell() == SpellType::Freeze) {
            const Bitboard zone = Position::compute_freeze_zone(m.spell_sq());
            if (m.is_capture() || (zone & high_value_zones)) {
                out.push(m);
            }
        } else if (m.spell() == SpellType::Jump) {
            const Square f = m.from();
            const Bitboard f_bb = square_bb(f);
            if ((f_bb & our_sliders) != 0 || m.is_capture()) {
                out.push(m);
            }
        }
    }

    if (out.empty()) {
        out = all;
    }
}

int score_move(const Position& pos, Move m, Move tt_move, int ply, const SearchContext& ctx) noexcept {
    if (m == tt_move) return 1000000;

    int score = 0;
    const Piece attacker = pos.piece_on(m.from());
    if (m.is_capture()) {
        const Piece victim = (m.flag() == MoveFlag::EnPassant)
            ? make_piece(~pos.side_to_move, PieceType::Pawn)
            : pos.piece_on(m.to());
        score += 100000 + 10 * kMvvValue[static_cast<int>(type_of(victim))]
                        - kMvvValue[static_cast<int>(type_of(attacker))];
    } else {
        if (ply < kMaxPly) {
            if (m == ctx.killers[ply][0]) score += 90000;
            else if (m == ctx.killers[ply][1]) score += 80000;
        }
        if (attacker != Piece::None) {
            score += ctx.history[static_cast<int>(attacker)][static_cast<int>(m.to())];
        }
    }

    if (m.is_promotion()) score += 85000;
    if (m.spell() != SpellType::None) score -= 500;
    return score;
}

void sort_moves(const Position& pos, MoveList& list, Move tt_move, int ply, const SearchContext& ctx) {
    std::array<int, MoveList::kMaxMoves> scores{};
    for (std::size_t i = 0; i < list.size(); ++i) {
        scores[i] = score_move(pos, list.moves[i], tt_move, ply, ctx);
    }
    for (std::size_t i = 1; i < list.size(); ++i) {
        const Move key_m = list.moves[i];
        const int key_s = scores[i];
        std::size_t j = i;
        while (j > 0 && scores[j - 1] < key_s) {
            list.moves[j] = list.moves[j - 1];
            scores[j] = scores[j - 1];
            --j;
        }
        list.moves[j] = key_m;
        scores[j] = key_s;
    }
}

int quiescence(Position& pos, int alpha, int beta, int ply, SearchContext& ctx) {
    ++ctx.nodes;
    if (ctx.time_up()) return 0;

    if (!pos.pieces[static_cast<int>(Piece::WKing)]) {
        return (pos.side_to_move == Color::White) ? (-kMateScore + ply) : (kMateScore - ply);
    }
    if (!pos.pieces[static_cast<int>(Piece::BKing)]) {
        return (pos.side_to_move == Color::Black) ? (-kMateScore + ply) : (kMateScore - ply);
    }

    const int stand_pat = evaluate(pos);
    if (stand_pat >= beta) return beta;
    if (stand_pat > alpha) alpha = stand_pat;
    if (ply >= kMaxPly - 1) return stand_pat;

    // Delta pruning: if even capturing a Queen cannot raise alpha, skip captures
    constexpr int kDeltaMargin = 1050;
    if (stand_pat + kDeltaMargin < alpha) {
        return alpha;
    }

    MoveList list{};
    generate_standard_legal_moves(pos, list);
    sort_moves(pos, list, Move{}, ply, ctx);

    StateInfo st{};
    for (const Move m : list) {
        if (!m.is_capture() && !m.is_promotion()) continue;
        pos.make_move(m, st);
        const int score = -quiescence(pos, -beta, -alpha, ply + 1, ctx);
        pos.unmake_move(m, st);

        if (ctx.stopped) return 0;
        if (score >= beta) return beta;
        if (score > alpha) alpha = score;
    }
    return alpha;
}

int negamax(Position& pos, int depth, int alpha, int beta, int ply, bool allow_null, SearchContext& ctx) {
    ++ctx.nodes;
    if (ctx.time_up()) return 0;

    const bool w_king = pos.pieces[static_cast<int>(Piece::WKing)] != 0;
    const bool b_king = pos.pieces[static_cast<int>(Piece::BKing)] != 0;
    if (!w_king) return (pos.side_to_move == Color::White) ? (-kMateScore + ply) : (kMateScore - ply);
    if (!b_king) return (pos.side_to_move == Color::Black) ? (-kMateScore + ply) : (kMateScore - ply);

    // Draw detection (50-move rule & repetition)
    if (ply > 0) {
        if (pos.halfmove_clock >= 100 || ctx.is_repetition(pos.zobrist_key, ply)) {
            return 0;
        }
    }

    ctx.path_keys[ply] = pos.zobrist_key;
    const bool pv_node = (beta - alpha) > 1;
    const int alpha_orig = alpha;

    Move tt_move{};
    int tt_score = 0;
    if (ply > 0 && ctx.tt.probe(pos.zobrist_key, depth, alpha, beta, ply, tt_score, tt_move)) {
        return tt_score;
    }

    const bool check = in_check(pos, pos.side_to_move);
    if (check && ply < kMaxPly - 2) {
        ++depth; // Check extension
    }

    if (depth <= 0 || ply >= kMaxPly - 1) {
        return quiescence(pos, alpha, beta, ply, ctx);
    }

    // Spell-safe Null-Move Pruning (disabled when in check, PV, endgame, or active freeze/jump squares)
    if (allow_null && !pv_node && !check && depth >= 3 &&
        pos.frozen_mask == 0ULL && pos.jump_square == Square::None &&
        has_non_pawn_material(pos, pos.side_to_move)) {
        const int static_eval = evaluate(pos);
        if (static_eval >= beta) {
            StateInfo null_st{};
            make_null_move(pos, null_st);
            const int r = (depth >= 6) ? 3 : 2;
            const int null_score = -negamax(pos, depth - 1 - r, -beta, -beta + 1, ply + 1, false, ctx);
            unmake_null_move(pos, null_st);

            if (ctx.stopped) return 0;
            if (null_score >= beta) {
                return beta;
            }
        }
    }

    MoveList list{};
    if (ply == 0) {
        generate_legal_moves(pos, list);
    } else {
        generate_pruned_search_moves(pos, list);
    }

    if (list.empty()) {
        return check ? (-kMateScore + ply) : 0;
    }

    sort_moves(pos, list, tt_move, ply, ctx);

    int best_score = -kInfScore;
    Move best_move = list.moves[0];
    StateInfo st{};

    for (std::size_t i = 0; i < list.size(); ++i) {
        const Move m = list.moves[i];
        const Piece moved_piece = pos.piece_on(m.from());
        pos.make_move(m, st);

        int score = 0;
        if (i == 0) {
            score = -negamax(pos, depth - 1, -beta, -alpha, ply + 1, true, ctx);
        } else {
            // Late Move Reduction (LMR) for late quiet non-spell moves
            int reduction = 0;
            if (depth >= 3 && i >= 4 && !check && !m.is_capture() && !m.is_promotion() &&
                m.spell() == SpellType::None) {
                reduction = (depth >= 6 && i >= 10) ? 2 : 1;
            }

            if (reduction > 0) {
                score = -negamax(pos, depth - 1 - reduction, -alpha - 1, -alpha, ply + 1, true, ctx);
            } else {
                score = alpha + 1; // Trigger full-depth PVS scout below
            }

            if (!ctx.stopped && score > alpha) {
                score = -negamax(pos, depth - 1, -alpha - 1, -alpha, ply + 1, true, ctx);
                if (!ctx.stopped && score > alpha && score < beta) {
                    score = -negamax(pos, depth - 1, -beta, -alpha, ply + 1, true, ctx);
                }
            }
        }

        pos.unmake_move(m, st);
        if (ctx.stopped) return 0;

        if (score > best_score) {
            best_score = score;
            best_move = m;
        }
        if (score > alpha) {
            alpha = score;
        }
        if (alpha >= beta) {
            if (!m.is_capture() && ply < kMaxPly) {
                ctx.killers[ply][1] = ctx.killers[ply][0];
                ctx.killers[ply][0] = m;
                if (moved_piece != Piece::None) {
                    int& h = ctx.history[static_cast<int>(moved_piece)][static_cast<int>(m.to())];
                    h = std::min(h + depth * depth, 30000);
                }
            }
            break;
        }
    }

    const TTFlag flag = (best_score <= alpha_orig)
        ? TTFlag::Alpha
        : (best_score >= beta ? TTFlag::Beta : TTFlag::Exact);
    ctx.tt.store(pos.zobrist_key, depth, best_score, flag, best_move, ply);

    return best_score;
}

} // namespace

SearchResult find_best_move(Position& pos, TranspositionTable& tt, const SearchLimits& limits,
                            std::span<const std::uint64_t> game_history_keys) {
    SearchContext ctx{
        tt,
        std::chrono::steady_clock::now() + std::chrono::milliseconds(limits.movetime_ms),
        game_history_keys,
        {},
        0,
        false,
        {},
        {}
    };

    SearchResult best{};
    MoveList root_moves{};
    generate_legal_moves(pos, root_moves);
    if (root_moves.empty()) return best;
    best.best_move = root_moves.moves[0];

    for (int d = 1; d <= limits.max_depth; ++d) {
        const int score = negamax(pos, d, -kInfScore, kInfScore, 0, true, ctx);
        if (ctx.stopped && d > 1) break;

        Move tt_move{};
        int dummy = 0;
        ctx.tt.probe(pos.zobrist_key, 0, -kInfScore, kInfScore, 0, dummy, tt_move);
        if (tt_move != Move{}) {
            best.best_move = tt_move;
        }
        best.score = score;
        best.depth = d;
        best.nodes = ctx.nodes;

        if (score >= kMateScore - 64 || score <= -kMateScore + 64) break;
    }

    return best;
}

} // namespace spell_chess