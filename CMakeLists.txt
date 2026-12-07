cmake_minimum_required(VERSION 3.20)
project(spell_chess_engine VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Engine core library (add new .cpp files here as you build Phase 1)
add_library(engine_core
    src/position.cpp
    src/bitboard.cpp
    src/movegen.cpp
    src/eval.cpp
    src/nnue.cpp
    src/tt.cpp
    src/search.cpp
    src/match.cpp
    src/datagen.cpp
    src/cli.cpp
)   
target_include_directories(engine_core PUBLIC src)
target_compile_options(engine_core PRIVATE
    -Wall -Wextra -Wpedantic
    $<$<CONFIG:Release>:-O3 -march=native>
)

# Main CLI / UCI engine executable
add_executable(spell_chess src/main.cpp)
target_link_libraries(spell_chess PRIVATE engine_core)

# Perft & test runner executable
add_executable(perft_test tests/perft_test.cpp)
target_link_libraries(perft_test PRIVATE engine_core)

# Playable Pygame GUI target (builds spell_chess first, never runs during default build)
add_custom_target(play_gui
    COMMAND ${CMAKE_SOURCE_DIR}/gui/.venv/bin/python ${CMAKE_SOURCE_DIR}/gui/play_gui.py $<TARGET_FILE:spell_chess>
    DEPENDS spell_chess
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    USES_TERMINAL
    SOURCES gui/play_gui.py
)