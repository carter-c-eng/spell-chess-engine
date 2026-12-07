#include "cli.hpp"
#include "match.hpp"
#include <cstdlib>
#include <string_view>

int main(int argc, char* argv[]) {
    if (argc > 1) {
        const std::string_view arg1{argv[1]};
        if (arg1 == "--gui") {
            spell_chess::run_gui_protocol();
            return 0;
        }
        if (arg1 == "--match") {
            spell_chess::MatchConfig cfg{};
            if (argc > 2) cfg.games = std::atoi(argv[2]);
            if (argc > 3) cfg.movetime_ms = std::atoi(argv[3]);
            spell_chess::run_sprt_match(cfg);
            return 0;
        }
    }
    spell_chess::run_cli_loop();
    return 0;
}