#pragma once

#include "position.hpp"
#include <optional>
#include <string>
#include <string_view>

namespace spell_chess {

void print_board(const Position& pos);
std::string move_to_string(Move m);
std::optional<Move> parse_user_move(Position& pos, std::string_view input);

void run_cli_loop();
void run_gui_protocol();

} // namespace spell_chess