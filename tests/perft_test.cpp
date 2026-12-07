#include "movegen.hpp"
#include <cassert>
#include <chrono>
#include <cstdint>
#include <print>

namespace {

template <bool UseSpells>
std::uint64_t perft(spell_chess::Position& pos, int depth) {
    if (depth == 0) return 1ULL;

    spell_chess::MoveList list{};
    if constexpr (UseSpells) {
        spell_chess::generate_legal_moves(pos, list);
    } else {
        spell_chess::generate_standard_legal_moves(pos, list);
    }

    if (depth == 1) return list.size();

    std::uint64_t nodes = 0;
    spell_chess::StateInfo st{};
    const std::uint64_t hash_before = pos.zobrist_key;

    for (const auto m : list) {
        pos.make_move(m, st);
        nodes += perft<UseSpells>(pos, depth - 1);
        pos.unmake_move(m, st);
        assert(pos.zobrist_key == hash_before);
    }
    return nodes;
}

void run_standard_perft(const char* name, std::string_view fen, int depth, std::uint64_t expected) {
    spell_chess::Position pos{};
    pos.set_fen(fen);

    const auto t0 = std::chrono::steady_clock::now();
    const std::uint64_t nodes = perft<false>(pos, depth);
    const auto t1 = std::chrono::steady_clock::now();

    const double secs = std::chrono::duration<double>(t1 - t0).count();
    const double mnps = (secs > 0.0) ? (static_cast<double>(nodes) / secs / 1e6) : 0.0;

    std::println("[Standard] {} (d={}): nodes={} expected={} ({:.2f} MNPS) -> {}",
                 name, depth, nodes, expected, mnps,
                 (nodes == expected ? "PASS" : "FAIL"));
    assert(nodes == expected);
}

} // namespace

int main() {
    // 1. Standard Startpos (Depth 4 = 197,281; Depth 5 = 4,865,609)
    run_standard_perft("Startpos",
                       "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
                       4, 197281ULL);

    // 2. Kiwipete (stresses en passant, castling, pins, promotions; Depth 3 = 97,862)
    run_standard_perft("Kiwipete",
                       "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
                       3, 97862ULL);

    // 3. Spell Chess Perft & Zobrist stress test from Startpos (Depth 2)
    spell_chess::Position spell_pos{};
    spell_pos.set_fen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");

    const auto t0 = std::chrono::steady_clock::now();
    const std::uint64_t spell_nodes = perft<true>(spell_pos, 2);
    const auto t1 = std::chrono::steady_clock::now();
    const double secs = std::chrono::duration<double>(t1 - t0).count();

    std::println("[SpellChess] Startpos (d=2): nodes={} in {:.4f}s (Zobrist invariant verified)",
                 spell_nodes, secs);

    return 0;
}