#include "cli.hpp"
#include "movegen.hpp"
#include "search.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <iostream>
#include <print>
#include <sstream>
#include <vector>

namespace spell_chess {

namespace {

char piece_to_char(Piece p) noexcept {
    constexpr std::string_view chars = "PNBRQKpnbrqk.";
    return chars[static_cast<std::size_t>(p)];
}

std::string square_to_string(Square s) {
    if (s == Square::None) return "-";
    std::string out(2, ' ');
    out[0] = static_cast<char>('a' + file_of(s));
    out[1] = static_cast<char>('1' + rank_of(s));
    return out;
}

std::string trim_lower(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char ch : sv) {
        if (!std::isspace(static_cast<unsigned char>(ch))) {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
        }
    }
    return out;
}

std::vector<std::uint64_t> extract_key_history(const std::vector<StateInfo>& history) {
    std::vector<std::uint64_t> keys;
    keys.reserve(history.size());
    for (const auto& st : history) {
        keys.push_back(st.zobrist_key);
    }
    return keys;
}

} // namespace

std::string move_to_string(Move m) {
    std::string base = square_to_string(m.from()) + square_to_string(m.to());
    if (m.is_promotion()) {
        switch (m.flag()) {
            case MoveFlag::PromoKnight:
            case MoveFlag::PromoKnightCapture: base += 'n'; break;
            case MoveFlag::PromoBishop:
            case MoveFlag::PromoBishopCapture: base += 'b'; break;
            case MoveFlag::PromoRook:
            case MoveFlag::PromoRookCapture:   base += 'r'; break;
            default:                           base += 'q'; break;
        }
    }
    if (m.spell() == SpellType::Freeze) {
        return "freeze " + square_to_string(m.spell_sq()) + " " + base;
    }
    if (m.spell() == SpellType::Jump) {
        return "jump " + square_to_string(m.spell_sq()) + " " + base;
    }
    return base;
}

void print_board(const Position& pos) {
    std::println("\n  +------------------------+");
    for (int r = 7; r >= 0; --r) {
        std::print("{} |", r + 1);
        for (int f = 0; f < 8; ++f) {
            const Square sq = static_cast<Square>(r * 8 + f);
            const char pc = piece_to_char(pos.piece_on(sq));
            const bool is_frozen = (pos.frozen_mask & square_bb(sq)) != 0;
            const bool is_jump = (pos.jump_square == sq);

            if (is_frozen && is_jump) {
                std::print("[{}]", pc);
            } else if (is_frozen) {
                std::print("*{}*", pc);
            } else if (is_jump) {
                std::print("@{}@", pc);
            } else {
                std::print(" {} ", pc);
            }
        }
        std::println("|");
    }
    std::println("  +------------------------+");
    std::println("    a  b  c  d  e  f  g  h");
    std::println("Turn: {} | Legal moves: (use 'moves' to inspect)",
                 pos.side_to_move == Color::White ? "White" : "Black");
    std::println("White Spells -> Freeze: {} (CD: {}) | Jump: {} (CD: {})",
                 pos.freeze_charges[0], pos.freeze_cooldown[0],
                 pos.jump_charges[0], pos.jump_cooldown[0]);
    std::println("Black Spells -> Freeze: {} (CD: {}) | Jump: {} (CD: {})",
                 pos.freeze_charges[1], pos.freeze_cooldown[1],
                 pos.jump_charges[1], pos.jump_cooldown[1]);
    std::println("Legend: *X* = Frozen | @X@ = Jumpable | Hash: {:#018x}\n", pos.zobrist_key);
}

std::optional<Move> parse_user_move(Position& pos, std::string_view input) {
    // Normalize tokens ("freeze e4 e2e4" -> "freezee4e2e4")
    const std::string target = trim_lower(input);
    if (target.empty()) return std::nullopt;

    MoveList legal{};
    generate_legal_moves(pos, legal);
    for (const Move m : legal) {
        if (trim_lower(move_to_string(m)) == target) {
            return m;
        }
    }
    return std::nullopt;
}

void run_cli_loop() {
    Position pos{};
    pos.set_fen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");

    std::vector<StateInfo> history;
    std::vector<Move> move_history;
    history.reserve(512);

    bool auto_reply = true; // Bot plays Black automatically via Alpha-Beta search

    std::println("=== Spell Chess Engine CLI (Phase 3 Search Mode) ===");
    std::println("Commands:");
    std::println("  <move>              e.g. 'e2e4', 'e7e8q', 'freeze e4 e2e4', 'jump d2 d1h5'");
    std::println("  bot on/off          Toggle automatic engine reply (currently ON for Black)");
    std::println("  undo                Undo last ply");
    std::println("  moves               Show sample legal moves & total count");
    std::println("  fen <fen_string>    Load custom FEN position");
    std::println("  quit                Exit\n");

    print_board(pos);

    TranspositionTable tt(64);
    std::string line;
    while (true) {
        const bool w_king_alive = pos.pieces[static_cast<int>(Piece::WKing)] != 0;
        const bool b_king_alive = pos.pieces[static_cast<int>(Piece::BKing)] != 0;
        if (!w_king_alive || !b_king_alive) {
            std::println("KING CAPTURED! {} wins!", w_king_alive ? "White" : "Black");
            break;
        }

        MoveList legal{};
        generate_legal_moves(pos, legal);

        if (legal.empty()) {
            if (in_check(pos, pos.side_to_move)) {
                std::println("CHECKMATE! {} wins!",
                             pos.side_to_move == Color::White ? "Black" : "White");
            } else {
                std::println("STALEMATE! Draw.");
            }
            break;
        }

        // Bot turn (Alpha-Beta + TT + LMR + Spell-Safe NMP + Repetition Detection)
        if (auto_reply && pos.side_to_move == Color::Black) {
            const auto key_history = extract_key_history(history);
            const SearchResult res = find_best_move(pos, tt, SearchLimits{7, 800}, key_history);
            const Move bot_move = res.best_move;
            std::println("Bot plays: {} (depth {}, eval {:+.2f}, {} nodes)",
                         move_to_string(bot_move), res.depth, res.score / 100.0, res.nodes);
            history.emplace_back();
            pos.make_move(bot_move, history.back());
            move_history.push_back(bot_move);
            print_board(pos);
            continue;
        }

        std::print("{} > ", pos.side_to_move == Color::White ? "White" : "Black");
        if (!std::getline(std::cin, line)) break;

        std::istringstream iss(line);
        std::string cmd;
        iss >> cmd;
        if (cmd.empty()) continue;

        if (cmd == "quit" || cmd == "exit") {
            break;
        } else if (cmd == "board" || cmd == "d") {
            print_board(pos);
        } else if (cmd == "moves") {
            std::println("Total legal moves: {}", legal.size());
            const std::size_t preview = std::min<std::size_t>(legal.size(), 25);
            for (std::size_t i = 0; i < preview; ++i) {
                std::print("{}  ", move_to_string(legal.moves[i]));
                if ((i + 1) % 5 == 0) std::println("");
            }
            std::println("\n");
        } else if (cmd == "bot") {
            std::string arg;
            iss >> arg;
            auto_reply = (arg == "on");
            std::println("Auto bot reply: {}", auto_reply ? "ON" : "OFF");
        } else if (cmd == "undo") {
            if (!move_history.empty()) {
                pos.unmake_move(move_history.back(), history.back());
                move_history.pop_back();
                history.pop_back();
                print_board(pos);
            } else {
                std::println("Nothing to undo.");
            }
        } else if (cmd == "fen") {
            std::string rest;
            std::getline(iss, rest);
            if (!rest.empty() && rest[0] == ' ') rest.erase(0, 1);
            pos.set_fen(rest);
            history.clear();
            move_history.clear();
            tt.clear();
            print_board(pos);
        } else {
            auto parsed = parse_user_move(pos, line);
            if (parsed) {
                history.emplace_back();
                pos.make_move(*parsed, history.back());
                move_history.push_back(*parsed);
                print_board(pos);
            } else {
                std::println("Illegal or unrecognized move: '{}'. Type 'moves' to see valid syntax.", line);
            }
        }
    }
}

void run_gui_protocol() {
    Position pos{};
    pos.set_fen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
    std::vector<StateInfo> history;
    std::vector<Move> move_history;

    TranspositionTable tt(64);

    auto send_state = [&]() {
        std::string board_str(64, '.');
        for (int sq = 0; sq < 64; ++sq) {
            board_str[sq] = piece_to_char(pos.piece_on(static_cast<Square>(sq)));
        }
        MoveList legal{};
        generate_legal_moves(pos, legal);

        const bool w_king_alive = pos.pieces[static_cast<int>(Piece::WKing)] != 0;
        const bool b_king_alive = pos.pieces[static_cast<int>(Piece::BKing)] != 0;
        const char* status = (!w_king_alive || !b_king_alive)
            ? "king_capture"
            : (legal.empty()
                ? (in_check(pos, pos.side_to_move) ? "checkmate" : "stalemate")
                : "ongoing");

        std::println("STATE|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}",
                     board_str,
                     pos.side_to_move == Color::White ? 'w' : 'b',
                     pos.frozen_mask,
                     static_cast<int>(pos.jump_square),
                     pos.freeze_charges[0], pos.freeze_cooldown[0],
                     pos.jump_charges[0], pos.jump_cooldown[0],
                     pos.freeze_charges[1], pos.freeze_cooldown[1]);
        std::println("SPELLS_B|{}|{}|{}",
                     pos.jump_charges[1], pos.jump_cooldown[1], status);
        std::print("LEGAL");
        for (const Move m : legal) {
            std::print("|{}", move_to_string(m));
        }
        std::println("");
        std::fflush(stdout);
    };

    send_state();
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line == "quit") break;
        if (line == "reset") {
            pos.set_fen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
            history.clear();
            move_history.clear();
            tt.clear();
            send_state();
        } else if (line == "undo") {
            if (!move_history.empty()) {
                pos.unmake_move(move_history.back(), history.back());
                move_history.pop_back();
                history.pop_back();
            }
            send_state();
        } else if (line == "bot") {
            const auto key_history = extract_key_history(history);
            const SearchResult res = find_best_move(pos, tt, SearchLimits{7, 800}, key_history);
            if (res.best_move != Move{}) {
                history.emplace_back();
                pos.make_move(res.best_move, history.back());
                move_history.push_back(res.best_move);
            }
            send_state();
        } else {
            auto parsed = parse_user_move(pos, line);
            if (parsed) {
                history.emplace_back();
                pos.make_move(*parsed, history.back());
                move_history.push_back(*parsed);
            }
            send_state();
        }
    }
}

} // namespace spell_chess