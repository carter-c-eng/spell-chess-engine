#include "datagen.hpp"
#include "eval.hpp"
#include "movegen.hpp"
#include "position.hpp"
#include "search.hpp"
#include "tt.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <print>
#include <random>
#include <thread>
#include <vector>

namespace spell_chess {

namespace {

TrainingRecord pack_position(const Position& pos, int white_rel_score, int /*ply*/) noexcept {
    TrainingRecord rec{};

    const Bitboard wp = pos.pieces[static_cast<int>(Piece::WPawn)];
    const Bitboard wn = pos.pieces[static_cast<int>(Piece::WKnight)];
    const Bitboard wb = pos.pieces[static_cast<int>(Piece::WBishop)];
    const Bitboard wr = pos.pieces[static_cast<int>(Piece::WRook)];
    const Bitboard wq = pos.pieces[static_cast<int>(Piece::WQueen)];
    const Bitboard wk = pos.pieces[static_cast<int>(Piece::WKing)];

    const Bitboard bp = pos.pieces[static_cast<int>(Piece::BPawn)];
    const Bitboard bn = pos.pieces[static_cast<int>(Piece::BKnight)];
    const Bitboard bb = pos.pieces[static_cast<int>(Piece::BBishop)];
    const Bitboard br = pos.pieces[static_cast<int>(Piece::BRook)];
    const Bitboard bq = pos.pieces[static_cast<int>(Piece::BQueen)];
    const Bitboard bk = pos.pieces[static_cast<int>(Piece::BKing)];

    rec.boards[0] = wp | wn | wb | wr | wq | wk; // white_occ
    rec.boards[1] = wp | bp;                     // pawns
    rec.boards[2] = wn | bn;                     // knights
    rec.boards[3] = wb | bb | wq | bq;           // diagonal sliders (B | Q)
    rec.boards[4] = wr | br | wq | bq;           // orthogonal sliders (R | Q)
    rec.boards[5] = wk | bk;                     // kings

    rec.frozen_mask = pos.frozen_mask;
    rec.score = static_cast<std::int16_t>(std::clamp(white_rel_score, -10000, 10000));
    rec.side_to_move = (pos.side_to_move == Color::White) ? 0 : 1;
    rec.jump_square = (pos.jump_square == Square::None) ? 64 : static_cast<std::uint8_t>(pos.jump_square);

    rec.freeze_charges = static_cast<std::uint8_t>((pos.freeze_charges[0] & 0x0F) |
                                                   ((pos.freeze_charges[1] & 0x0F) << 4));
    rec.jump_charges   = static_cast<std::uint8_t>((pos.jump_charges[0] & 0x0F) |
                                                   ((pos.jump_charges[1] & 0x0F) << 4));
    rec.cooldowns      = static_cast<std::uint8_t>((pos.freeze_cooldown[0] & 0x03) |
                                                   ((pos.jump_cooldown[0] & 0x03) << 2) |
                                                   ((pos.freeze_cooldown[1] & 0x03) << 4) |
                                                   ((pos.jump_cooldown[1] & 0x03) << 6));
    return rec;
}

void worker_loop(int worker_id,
                 const DatagenConfig& cfg,
                 std::atomic<std::uint64_t>& total_saved,
                 std::atomic<std::uint64_t>& total_games,
                 std::ofstream& out_file,
                 std::mutex& file_mutex) {
    std::mt19937_64 rng(0x9E3779B97F4A7C15ULL ^ (static_cast<std::uint64_t>(worker_id + 1) * 0xBF58476D1CE4E5B9ULL));
    TranspositionTable tt(16); // 16 MB per worker thread

    constexpr std::size_t kFlushBatch = 4096; // 256 KB RAM buffer per worker
    std::vector<TrainingRecord> write_buffer;
    write_buffer.reserve(kFlushBatch);

    std::vector<TrainingRecord> game_records;
    game_records.reserve(160);

    std::vector<std::uint64_t> key_history;
    key_history.reserve(256);

    const SearchLimits limits{cfg.search_depth, cfg.movetime_ms};

    while (total_saved.load(std::memory_order_relaxed) < cfg.target_positions) {
        Position pos{};
        pos.set_fen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
        tt.clear();
        game_records.clear();
        key_history.clear();

        // Play 6..8 random opening plies (preferring standard moves) for position diversity
        const int random_plies = 6 + static_cast<int>(rng() % 3);
        StateInfo st{};
        bool aborted_opening = false;
        for (int r = 0; r < random_plies; ++r) {
            MoveList opening_moves{};
            generate_standard_legal_moves(pos, opening_moves);
            if (opening_moves.empty()) {
                generate_legal_moves(pos, opening_moves);
            }
            if (opening_moves.empty()) {
                aborted_opening = true;
                break;
            }
            const Move rm = opening_moves.moves[rng() % opening_moves.size()];
            key_history.push_back(pos.zobrist_key);
            pos.make_move(rm, st);
        }
        if (aborted_opening) continue;

        std::uint8_t outcome = 1; // Default Draw
        int adjudicate_high = 0;
        int adjudicate_low = 0;

        for (int ply = random_plies; ply < 220; ++ply) {
            const bool w_king = pos.pieces[static_cast<int>(Piece::WKing)] != 0;
            const bool b_king = pos.pieces[static_cast<int>(Piece::BKing)] != 0;
            if (!w_king) { outcome = 0; break; }
            if (!b_king) { outcome = 2; break; }

            if (pos.halfmove_clock >= 100) { outcome = 1; break; }

            int rep_count = 0;
            for (const std::uint64_t k : key_history) {
                if (k == pos.zobrist_key && ++rep_count >= 2) {
                    break;
                }
            }
            if (rep_count >= 2) { outcome = 1; break; }

            MoveList legal{};
            generate_legal_moves(pos, legal);
            if (legal.empty()) {
                if (in_check(pos, pos.side_to_move)) {
                    outcome = (pos.side_to_move == Color::White) ? 0 : 2;
                } else {
                    outcome = 1;
                }
                break;
            }

            const SearchResult res = find_best_move(pos, tt, limits, key_history);
            const Move chosen = (res.best_move != Move{}) ? res.best_move : legal.moves[0];
            const int white_score = (pos.side_to_move == Color::White) ? res.score : -res.score;

            // Win/Loss adjudication after 4 consecutive extreme scores to speed up self-play
            if (white_score >= 1200) {
                if (++adjudicate_high >= 4) { outcome = 2; break; }
            } else {
                adjudicate_high = 0;
            }
            if (white_score <= -1200) {
                if (++adjudicate_low >= 4) { outcome = 0; break; }
            } else {
                adjudicate_low = 0;
            }

            // Filter: record only non-check positions where the best move is quiet (non-capture/non-promo)
            if (ply >= 8 && !in_check(pos, pos.side_to_move) &&
                !chosen.is_capture() && !chosen.is_promotion() &&
                std::abs(white_score) < kMateScore - 256) {
                game_records.push_back(pack_position(pos, white_score, ply));
            }

            key_history.push_back(pos.zobrist_key);
            pos.make_move(chosen, st);
        }

        // Backfill final game outcome onto all recorded positions from this game
        for (auto& rec : game_records) {
            rec.result = outcome;
            write_buffer.push_back(rec);
        }

        total_games.fetch_add(1, std::memory_order_relaxed);
        const std::uint64_t prev = total_saved.fetch_add(game_records.size(), std::memory_order_relaxed);

        if (write_buffer.size() >= kFlushBatch || prev + game_records.size() >= cfg.target_positions) {
            std::lock_guard<std::mutex> lock(file_mutex);
            out_file.write(reinterpret_cast<const char*>(write_buffer.data()),
                           static_cast<std::streamsize>(write_buffer.size() * sizeof(TrainingRecord)));
            write_buffer.clear();
        }
    }

    if (!write_buffer.empty()) {
        std::lock_guard<std::mutex> lock(file_mutex);
        out_file.write(reinterpret_cast<const char*>(write_buffer.data()),
                       static_cast<std::streamsize>(write_buffer.size() * sizeof(TrainingRecord)));
    }
}

} // namespace

void run_datagen(const DatagenConfig& cfg) {
    const std::filesystem::path out_path{cfg.output_path};
    if (out_path.has_parent_path()) {
        std::filesystem::create_directories(out_path.parent_path());
    }

    std::ofstream out_file(out_path, std::ios::binary | std::ios::trunc);
    if (!out_file) {
        std::println("ERROR: Could not open output file: {}", cfg.output_path);
        return;
    }

    const int num_threads = std::clamp(cfg.threads, 1, 16);
    std::println("=== Spell Chess Self-Play Datagen (64-Byte Binary Records) ===");
    std::println("Target positions: {} | Threads: {} | Depth: {} ({}ms) | Output: {}\n",
                 cfg.target_positions, num_threads, cfg.search_depth, cfg.movetime_ms, cfg.output_path);

    std::atomic<std::uint64_t> total_saved{0};
    std::atomic<std::uint64_t> total_games{0};
    std::mutex file_mutex;

    const auto t0 = std::chrono::steady_clock::now();

    std::vector<std::thread> workers;
    workers.reserve(num_threads);
    for (int i = 0; i < num_threads; ++i) {
        workers.emplace_back(worker_loop, i, std::cref(cfg),
                             std::ref(total_saved), std::ref(total_games),
                             std::ref(out_file), std::ref(file_mutex));
    }

    while (total_saved.load(std::memory_order_relaxed) < cfg.target_positions) {
        std::this_thread::sleep_for(std::chrono::seconds(2));
        const std::uint64_t saved = total_saved.load(std::memory_order_relaxed);
        const std::uint64_t games = total_games.load(std::memory_order_relaxed);
        const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        const double pos_per_sec = (elapsed > 0.0) ? (saved / elapsed) : 0.0;
        std::println("Progress: {:>8} / {} positions ({:>5} games) | {:.0f} pos/sec | {:.1f}s",
                     saved, cfg.target_positions, games, pos_per_sec, elapsed);
    }

    for (auto& w : workers) {
        w.join();
    }
    out_file.flush();

    const double total_sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const std::uint64_t final_count = total_saved.load();
    std::println("\nDatagen Complete: {} positions written ({:.2f} MB) in {:.1f}s ({:.0f} pos/sec).",
                 final_count,
                 (final_count * sizeof(TrainingRecord)) / (1024.0 * 1024.0),
                 total_sec,
                 final_count / std::max(0.001, total_sec));
}

} // namespace spell_chess