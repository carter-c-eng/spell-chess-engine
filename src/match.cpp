#include "match.hpp"
#include "eval.hpp"
#include "movegen.hpp"
#include "position.hpp"
#include "search.hpp"
#include "tt.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <print>
#include <string_view>
#include <vector>

namespace spell_chess {

namespace {

// Diverse opening book FENs (standard + asymmetric tactical setups)
constexpr std::array<std::string_view, 10> kOpeningBook = {
    "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
    "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq - 0 1",
    "rnbqkbnr/pppppppp/8/8/3P4/8/PPP1PPPP/RNBQKBNR b KQkq - 0 1",
    "rnbqkbnr/pppp1ppp/8/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R b KQkq - 1 2",
    "rnbqkbnr/pp1ppppp/8/2p5/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 0 2",
    "rnbqkbnr/pppp1ppp/4p3/8/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 0 2",
    "rnbqkb1r/pppppppp/5n2/8/3P4/8/PPP1PPPP/RNBQKBNR w KQkq - 1 2",
    "r1bqkbnr/pppp1ppp/2n5/4p3/2B1P3/5N2/PPPP1PPP/RNBQK2R b KQkq - 3 3",
    "rnbqkb1r/pp2pppp/2p2n2/3p4/2PP4/2N5/PP2PPPP/R1BQKBNR w KQkq - 0 4",
    "r1bqk2r/pppp1ppp/2n2n2/2b1p3/2B1P3/3P1N2/PPP2PPP/RNBQK2R w KQkq - 4 5"
};

enum class GameOutcome {
    WhiteWin,
    BlackWin,
    Draw
};

GameOutcome play_single_game(std::string_view start_fen,
                             TranspositionTable& tt_white, const SearchLimits& lim_white,
                             TranspositionTable& tt_black, const SearchLimits& lim_black) {
    Position pos{};
    pos.set_fen(start_fen);

    std::vector<std::uint64_t> key_history;
    key_history.reserve(256);

    StateInfo st{};
    for (int ply = 0; ply < 240; ++ply) {
        const bool w_king = pos.pieces[static_cast<int>(Piece::WKing)] != 0;
        const bool b_king = pos.pieces[static_cast<int>(Piece::BKing)] != 0;
        if (!w_king) return GameOutcome::BlackWin;
        if (!b_king) return GameOutcome::WhiteWin;

        if (pos.halfmove_clock >= 100) return GameOutcome::Draw;

        int rep_count = 0;
        for (const std::uint64_t k : key_history) {
            if (k == pos.zobrist_key && ++rep_count >= 2) {
                return GameOutcome::Draw;
            }
        }

        MoveList legal{};
        generate_legal_moves(pos, legal);
        if (legal.empty()) {
            if (in_check(pos, pos.side_to_move)) {
                return (pos.side_to_move == Color::White) ? GameOutcome::BlackWin : GameOutcome::WhiteWin;
            }
            return GameOutcome::Draw;
        }

        const bool is_w = (pos.side_to_move == Color::White);
        const SearchResult res = find_best_move(
            pos,
            is_w ? tt_white : tt_black,
            is_w ? lim_white : lim_black,
            key_history
        );

        const Move chosen = (res.best_move != Move{}) ? res.best_move : legal.moves[0];
        key_history.push_back(pos.zobrist_key);
        pos.make_move(chosen, st);
    }

    return GameOutcome::Draw;
}

double compute_sprt_llr(int wins, int losses, int draws, double elo0, double elo1) {
    const double n = static_cast<double>(wins + losses + draws);
    if (n < 1.0) return 0.0;

    const double w = std::max(0.5, static_cast<double>(wins)) / n;
    const double l = std::max(0.5, static_cast<double>(losses)) / n;
    const double d = std::max(0.5, static_cast<double>(draws)) / n;

    auto elo_to_score = [](double elo) {
        return 1.0 / (1.0 + std::pow(10.0, -elo / 400.0));
    };

    const double s0 = elo_to_score(elo0);
    const double s1 = elo_to_score(elo1);

    // Trinomial-to-logistic approximation
    const double p0_w = std::clamp(s0 - 0.5 * d, 0.001, 0.999);
    const double p0_l = std::clamp(1.0 - s0 - 0.5 * d, 0.001, 0.999);
    const double p1_w = std::clamp(s1 - 0.5 * d, 0.001, 0.999);
    const double p1_l = std::clamp(1.0 - s1 - 0.5 * d, 0.001, 0.999);

    return n * (w * std::log(p1_w / p0_w) + l * std::log(p1_l / p0_l));
}

} // namespace

void run_sprt_match(const MatchConfig& cfg) {
    // Candidate (Phase 3 deeper search) vs Baseline (Depth-3 limited search)
    const SearchLimits cand_limits{cfg.max_depth, cfg.movetime_ms};
    const SearchLimits base_limits{3, cfg.movetime_ms};

    TranspositionTable tt_cand(32);
    TranspositionTable tt_base(32);

    // Alpha = 0.05, Beta = 0.05 bounds -> [-2.944, +2.944]
    constexpr double kLowerBound = -2.944438979;
    constexpr double kUpperBound =  2.944438979;

    int wins = 0;
    int losses = 0;
    int draws = 0;

    std::println("=== Spell Chess Self-Play SPRT Gauntlet ===");
    std::println("Candidate (max_depth={}, {}ms) vs Baseline (max_depth=3, {}ms)",
                 cfg.max_depth, cfg.movetime_ms, cfg.movetime_ms);
    std::println("SPRT H0: {:.1f} Elo | H1: +{:.1f} Elo | Bounds: [{:.2f}, +{:.2f}]\n",
                 cfg.elo0, cfg.elo1, kLowerBound, kUpperBound);

    for (int g = 0; g < cfg.games; ++g) {
        const std::string_view fen = kOpeningBook[(g / 2) % kOpeningBook.size()];
        const bool cand_is_white = (g % 2 == 0);

        tt_cand.clear();
        tt_base.clear();

        const GameOutcome out = cand_is_white
            ? play_single_game(fen, tt_cand, cand_limits, tt_base, base_limits)
            : play_single_game(fen, tt_base, base_limits, tt_cand, cand_limits);

        if (out == GameOutcome::Draw) {
            ++draws;
        } else if ((out == GameOutcome::WhiteWin && cand_is_white) ||
                   (out == GameOutcome::BlackWin && !cand_is_white)) {
            ++wins;
        } else {
            ++losses;
        }

        const int total = wins + losses + draws;
        const double score = (wins + 0.5 * draws) / total;
        const double clamped = std::clamp(score, 0.01, 0.99);
        const double elo_diff = -400.0 * std::log10(1.0 / clamped - 1.0);
        const double llr = compute_sprt_llr(wins, losses, draws, cfg.elo0, cfg.elo1);

        std::println("Game {:>3}/{}: W={} L={} D={} | Score: {:.1f}% | Elo: {:+.1f} | LLR: {:+.2f}",
                     total, cfg.games, wins, losses, draws, score * 100.0, elo_diff, llr);

        if (llr >= kUpperBound) {
            std::println("\nSPRT RESULT: H1 ACCEPTED (Candidate PASSED +{:.1f} Elo threshold!)", cfg.elo1);
            return;
        }
        if (llr <= kLowerBound) {
            std::println("\nSPRT RESULT: H0 ACCEPTED (Candidate FAILED SPRT test.)");
            return;
        }
    }

    std::println("\nSPRT FINISHED ({} games played without hitting bound).", wins + losses + draws);
}

} // namespace spell_chess