#include "cli.hpp"
#include <string_view>

int main(int argc, char** argv) {
    if (argc > 1 && std::string_view(argv[1]) == "--gui") {
        spell_chess::run_gui_protocol();
        return 0;
    }
    spell_chess::run_cli_loop();
    return 0;
}