#include "cli.hpp"
#include "datagen.hpp"
#include "match.hpp"
#include "nnue.hpp"
#include <cstdlib>
#include <filesystem>
#include <string_view>

int main(int argc, char* argv[]) {
    if (std::filesystem::exists("weights/spell_gen1.nnue")) {
        spell_chess::load_nnue("weights/spell_gen1.nnue");
    }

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
        if (arg1 == "--datagen") {
            spell_chess::DatagenConfig cfg{};
            if (argc > 2) cfg.target_positions = std::strtoull(argv[2], nullptr, 10);
            if (argc > 3) cfg.threads = std::atoi(argv[3]);
            if (argc > 4) cfg.output_path = argv[4];
            spell_chess::run_datagen(cfg);
            return 0;
        }
    }
    spell_chess::run_cli_loop();
    return 0;
}