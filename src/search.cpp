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
    std::uint64_t nodes{0};
    bool stopped{false};
    std::array<std::array<Move, 2>, kMaxPly> killers{};

    bool time_up() noexcept {
        if ((nodes & 2047ULL) == 0) {
            if (std::chrono::steady_clock::now() >= deadline) {
                stopped = true;
            }
        }
        return stopped;
    }
};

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

    // Fallback: if pruning removed everything in a rare zugzwang/check position, keep full legal list
    if (out.empty()) {
        out = all;
    }
}

int score_move(const Position& pos, Move m, Move tt_move, int ply, const SearchContext& ctx) noexcept {
    if (m == tt_move) return 1000000;

    int score = 0;
    if (m.is_capture()) {
        const Piece victim = (m.flag() == MoveFlag::EnPassant)
            ? make_piece(~pos.side_to_move, PieceType::Pawn)
            : pos.piece_on(m.to());
        const Piece attacker = pos.piece_on(m.from());
        score += 100000 + 10 * kMvvValue[static_cast<int>(type_of(victim))]
                        - kMvvValue[static_cast<int>(type_of(attacker))];
    } else {
        if (ply < kMaxPly) {
            if (m == ctx.killers[ply][0]) score += 90000;
            else if (m == ctx.killers[ply][1]) score += 80000;
        }
    }

    if (m.is_promotion()) score += 85000;
    if (m.spell() != SpellType::None) score -= 500; // Prefer non-spell moves unless tactical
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

int negamax(Position& pos, int depth, int alpha, int beta, int ply, SearchContext& ctx) {
    ++ctx.nodes;
    if (ctx.time_up()) return 0;

    const bool w_king = pos.pieces[static_cast<int>(Piece::WKing)] != 0;
    const bool b_king = pos.pieces[static_cast<int>(Piece::BKing)] != 0;
    if (!w_king) return (pos.side_to_move == Color::White) ? (-kMateScore + ply) : (kMateScore - ply);
    if (!b_king) return (pos.side_to_move == Color::Black) ? (-kMateScore + ply) : (kMateScore - ply);

    const int alpha_orig = alpha;
    Move tt_move{};
    int tt_score = 0;
    if (ply > 0 && ctx.tt.probe(pos.zobrist_key, depth, alpha, beta, ply, tt_score, tt_move)) {
        return tt_score;
    }

    if (depth <= 0 || ply >= kMaxPly - 1) {
        return quiescence(pos, alpha, beta, ply, ctx);
    }

    MoveList list{};
    if (ply == 0) {
        generate_legal_moves(pos, list);
    } else {
        generate_pruned_search_moves(pos, list);
    }

    if (list.empty()) {
        return in_check(pos, pos.side_to_move) ? (-kMateScore + ply) : 0;
    }

    sort_moves(pos, list, tt_move, ply, ctx);

    int best_score = -kInfScore;
    Move best_move = list.moves[0];
    StateInfo st{};

    for (std::size_t i = 0; i < list.size(); ++i) {
        const Move m = list.moves[i];
        pos.make_move(m, st);

        int score = 0;
        if (i == 0) {
            score = -negamax(pos, depth - 1, -beta, -alpha, ply + 1, ctx);
        } else {
            // Principal Variation Search (null-window scout first)
            score = -negamax(pos, depth - 1, -alpha - 1, -alpha, ply + 1, ctx);
            if (!ctx.stopped && score > alpha && score < beta) {
                score = -negamax(pos, depth - 1, -beta, -alpha, ply + 1, ctx);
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

SearchResult find_best_move(Position& pos, TranspositionTable& tt, const SearchLimits& limits) {
    SearchContext ctx{
        tt,
        std::chrono::steady_clock::now() + std::chrono::milliseconds(limits.movetime_ms),
        0,
        false,
        {}
    };

    SearchResult best{};
    MoveList root_moves{};
    generate_legal_moves(pos, root_moves);
    if (root_moves.empty()) return best;
    best.best_move = root_moves.moves[0];

    for (int d = 1; d <= limits.max_depth; ++d) {
        const int score = negamax(pos, d, -kInfScore, kInfScore, 0, ctx);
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