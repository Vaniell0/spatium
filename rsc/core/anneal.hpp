// SPDX-License-Identifier: BUSL-1.1
// Annealing over a fixed set of moves, no model: a state is which of n parts are switched (a part kept or dropped, a
// variant taken or not), a move switches one, and it is taken with Metropolis's rule at a temperature t --
// always when it lowers F, else with probability exp(-dF / t) -- where F(state, t) is the free energy E - t S of
// rsc/README.md, "What drives it". A state the hard bits refuse (`legal`) is never entered. The temperatures run from
// hot to cold geometrically; at each, every part is proposed `sweeps` times in a drawn order. What each temperature
// ends in is kept, so the run reads as a phase diagram: which parts are held at which t.
//
// The temperatures are derived, not picked: `span_of` takes the break-even temperatures t* = dE / dS of the single
// moves from the start (rsc/core/judge.hpp `Move`), and the schedule runs from above the largest to below the smallest,
// so every single move changes sides once on the way down. Knows nothing of any library.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <numeric>
#include <random>
#include <vector>

namespace rsc::anneal {

using State = std::vector<bool>;

struct Schedule {
    double hot = 1, cold = 1e-3;
    int levels = 24;
    int sweeps = 20;
    std::uint64_t seed = 1;
};

struct Level {
    double t = 0;
    State state;
    double F = 0;
    std::size_t proposed = 0, taken = 0, refused = 0;   // refused: proposals the hard bits would not enter
};

// The hottest and the coldest temperature from the single moves' break-even temperatures (the finite positive ones):
// twice the largest and half the smallest, so each move is on both sides of its t* somewhere in the run.
inline Schedule span_of(std::vector<double> tau_star, Schedule s = {}) {
    std::erase_if(tau_star, [](double t) { return !(t > 0) || !std::isfinite(t); });
    if (tau_star.empty()) return s;
    const auto [lo, hi] = std::minmax_element(tau_star.begin(), tau_star.end());
    s.hot = 2 * *hi;
    s.cold = *lo / 2;
    return s;
}

inline std::vector<Level> anneal(std::size_t n, State start, const std::function<double(const State&, double)>& free_energy,
                                 const std::function<bool(const State&)>& legal, const Schedule& s) {
    std::vector<Level> out;
    std::mt19937_64 rng(s.seed);
    std::uniform_real_distribution<double> u(0, 1);
    std::vector<std::size_t> order(n);
    std::iota(order.begin(), order.end(), 0);
    State state = std::move(start);
    for (int k = 0; k < s.levels; ++k) {
        const double t = s.levels > 1 ? s.hot * std::pow(s.cold / s.hot, double(k) / (s.levels - 1)) : s.hot;
        Level level{t, {}, 0, 0, 0, 0};
        double f = free_energy(state, t);
        for (int sweep = 0; sweep < s.sweeps; ++sweep) {
            std::shuffle(order.begin(), order.end(), rng);
            for (const auto i : order) {
                ++level.proposed;
                state[i] = !state[i];
                if (!legal(state)) {
                    state[i] = !state[i];
                    ++level.refused;
                    continue;
                }
                const double g = free_energy(state, t), d = g - f;
                if (d <= 0 || u(rng) < std::exp(-d / t)) {
                    f = g;
                    ++level.taken;
                } else {
                    state[i] = !state[i];
                }
            }
        }
        level.state = state;
        level.F = f;
        out.push_back(std::move(level));
    }
    return out;
}

}  // namespace rsc::anneal
