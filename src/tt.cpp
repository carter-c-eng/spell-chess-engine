#include "tt.hpp"
#include "eval.hpp"
#include <algorithm>
#include <bit>

namespace spell_chess {

namespace {

int score_to_tt(int score, int ply) noexcept {
    if (score >= kMateScore - 256) return score + ply;
    if (score <= -kMateScore + 256) return score - ply;
    return score;
}

int score_from_tt(int score, int ply) noexcept {
    if (score >= kMateScore - 256) return score - ply;
    if (score <= -kMateScore + 256) return score + ply;
    return score;
}

} // namespace

TranspositionTable::TranspositionTable(std::size_t mb) {
    const std::size_t bytes = mb * 1024ULL * 1024ULL;
    const std::size_t raw_entries = std::max<std::size_t>(1024, bytes / sizeof(TTEntry));
    const std::size_t count = std::bit_floor(raw_entries);
    table_.resize(count);
    mask_ = count - 1;
}

void TranspositionTable::clear() noexcept {
    std::fill(table_.begin(), table_.end(), TTEntry{});
}

void TranspositionTable::store(std::uint64_t key, int depth, int score, TTFlag flag,
                               Move best_move, int ply) noexcept {
    TTEntry& entry = table_[key & mask_];
    if (entry.flag == TTFlag::None || entry.key != key || depth >= entry.depth || flag == TTFlag::Exact) {
        entry.key = key;
        entry.depth = static_cast<std::int8_t>(depth);
        entry.score = static_cast<std::int16_t>(score_to_tt(score, ply));
        entry.flag = flag;
        if (best_move != Move{}) {
            entry.best_move = best_move;
        }
    }
}

bool TranspositionTable::probe(std::uint64_t key, int depth, int alpha, int beta, int ply,
                               int& out_score, Move& out_move) const noexcept {
    const TTEntry& entry = table_[key & mask_];
    if (entry.flag == TTFlag::None || entry.key != key) {
        return false;
    }
    out_move = entry.best_move;
    if (entry.depth >= depth) {
        const int s = score_from_tt(entry.score, ply);
        if (entry.flag == TTFlag::Exact) {
            out_score = s;
            return true;
        }
        if (entry.flag == TTFlag::Alpha && s <= alpha) {
            out_score = alpha;
            return true;
        }
        if (entry.flag == TTFlag::Beta && s >= beta) {
            out_score = beta;
            return true;
        }
    }
    return false;
}

} // namespace spell_chess