#include "bitboard.hpp"
#include <bit>

namespace spell_chess {

namespace {

enum Dir : int { North = 0, South, East, West, NorthEast, NorthWest, SouthEast, SouthWest };

struct RayTable {
    std::array<std::array<Bitboard, 64>, 8> rays{};

    constexpr RayTable() noexcept {
        constexpr int dr[8] = { 1, -1,  0,  0,  1,  1, -1, -1 };
        constexpr int df[8] = { 0,  0,  1, -1,  1, -1,  1, -1 };

        for (int sq = 0; sq < 64; ++sq) {
            const int r0 = sq >> 3;
            const int f0 = sq & 7;
            for (int d = 0; d < 8; ++d) {
                Bitboard mask = 0ULL;
                int r = r0 + dr[d];
                int f = f0 + df[d];
                while (r >= 0 && r < 8 && f >= 0 && f < 8) {
                    mask |= (1ULL << (r * 8 + f));
                    r += dr[d];
                    f += df[d];
                }
                rays[d][sq] = mask;
            }
        }
    }
};

inline constexpr RayTable kRays{};

template <Dir D>
constexpr Bitboard pos_ray_attacks(int sq, Bitboard occ) noexcept {
    Bitboard attacks = kRays.rays[D][sq];
    const Bitboard blockers = attacks & occ;
    if (blockers) {
        const int blocker_sq = std::countr_zero(blockers);
        attacks ^= kRays.rays[D][blocker_sq];
    }
    return attacks;
}

template <Dir D>
constexpr Bitboard neg_ray_attacks(int sq, Bitboard occ) noexcept {
    Bitboard attacks = kRays.rays[D][sq];
    const Bitboard blockers = attacks & occ;
    if (blockers) {
        const int blocker_sq = 63 - std::countl_zero(blockers);
        attacks ^= kRays.rays[D][blocker_sq];
    }
    return attacks;
}

} // namespace

Bitboard bishop_attacks(Square sq, Bitboard occ, Square jump_sq) noexcept {
    if (jump_sq != Square::None) {
        occ &= ~square_bb(jump_sq); // Sliders pass right through the active Jump square
    }
    const int s = static_cast<int>(sq);
    return pos_ray_attacks<NorthEast>(s, occ) |
           pos_ray_attacks<NorthWest>(s, occ) |
           neg_ray_attacks<SouthEast>(s, occ) |
           neg_ray_attacks<SouthWest>(s, occ);
}

Bitboard rook_attacks(Square sq, Bitboard occ, Square jump_sq) noexcept {
    if (jump_sq != Square::None) {
        occ &= ~square_bb(jump_sq);
    }
    const int s = static_cast<int>(sq);
    return pos_ray_attacks<North>(s, occ) |
           pos_ray_attacks<East>(s, occ) |
           neg_ray_attacks<South>(s, occ) |
           neg_ray_attacks<West>(s, occ);
}

} // namespace spell_chess