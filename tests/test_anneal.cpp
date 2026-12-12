// Annealing over a fixed set of moves (rsc/core/anneal.hpp) on parts whose energy is known by hand: dropping part i
// saves e_i of description and loses s_i of variety, so it lowers F = E - t S exactly where t < t*_i = e_i / s_i. Hot,
// Metropolis weighs a state by exp(S - E / t), so a part that holds 10 bits of variety is kept but for e^-9 of the time.
// The run must end each temperature with the parts that side of their t*, never enter a state the hard bits refuse,
// and take its span from the parts' t*.

#include <rsc/core/anneal.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <vector>

namespace {

const std::vector<double> saves = {80, 40, 20, 10}, loses = {10, 10, 10, 10};   // t* = 8, 4, 2, 1

double free_energy(const rsc::anneal::State& dropped, double t) {
    double E = 1000, S = 100;
    for (std::size_t i = 0; i < dropped.size(); ++i)
        if (dropped[i]) E -= saves[i], S -= loses[i];
    return E - t * S;
}

}  // namespace

TEST_CASE("anneal: each part ends on its side of its break-even temperature", "[rsc][anneal]") {
    rsc::anneal::Schedule s;
    s.hot = 100, s.cold = 0.01, s.levels = 5, s.sweeps = 200;   // 100, 10, 1, 0.1, 0.01
    const auto run = rsc::anneal::anneal(4, rsc::anneal::State(4, false), free_energy, [](const auto&) { return true; }, s);
    REQUIRE(run.size() == 5);
    // at t <= 0.1 every drop is taken
    CHECK(run.back().state == rsc::anneal::State(4, true));
    CHECK(run[3].state == rsc::anneal::State(4, true));
    // at t = 1 the parts with t* > 1 are dropped; the one with t* = 1 is neutral and may go either way
    CHECK(run[2].state[0]);
    CHECK(run[2].state[1]);
    CHECK(run[2].state[2]);
    // the case it must fail: a temperature far above every t* keeps them all
    CHECK(run[0].state == rsc::anneal::State(4, false));
}

TEST_CASE("anneal: a state the hard bits refuse is never entered, and the span comes from the moves", "[rsc][anneal]") {
    rsc::anneal::Schedule s;
    s.hot = 100, s.cold = 0.01, s.levels = 6, s.sweeps = 100;
    const auto legal = [](const rsc::anneal::State& x) { return !(x[0] && x[1]); };   // parts 0 and 1: one must stay
    const auto run = rsc::anneal::anneal(4, rsc::anneal::State(4, false), free_energy, legal, s);
    for (const auto& level : run) CHECK(legal(level.state));
    CHECK(run.back().state[2]);
    CHECK(run.back().state[3]);
    CHECK(run.back().state[0] != run.back().state[1]);   // cold: one of the two dropped, the other held
    CHECK(run.back().refused > 0);
    const auto span = rsc::anneal::span_of({8, 4, 2, 1, -3, 0});   // a negative or zero t* is no side to cross
    CHECK(span.hot == 16);
    CHECK(span.cold == 0.5);
}
