#pragma once

namespace spell_chess {

struct MatchConfig {
    int games{40};
    int movetime_ms{100};
    int max_depth{8};
    double elo0{0.0};
    double elo1{15.0};
};

void run_sprt_match(const MatchConfig& cfg);

} // namespace spell_chess