// The laws of the distributions sized at run time (rsc/spatium/categorical_laws.hpp): the closed forms of
// spaces/categorical.hpp enumerated by rsc/core/law_engine.hpp in double, float and Interval. What is held here is the
// identities the forms must keep on every lane -- the coefficient of a distribution with itself, the symmetry of
// Hellinger, the coefficient and Hellinger summing to one, a softmax blind to a common shift and summing to one -- and
// two that must fail on every lane where they are defined, so the verdict is not one that passes anything.

#include <rsc/spatium/categorical_laws.hpp>

#include <catch2/catch_test_macros.hpp>

#include <stdexcept>

using namespace rsc::categorical;

namespace {

rsc::laws::Verdict judge(World& w, const std::string& lhs, const std::string& rel, const std::string& rhs) {
    Reader read(w, OPS);
    const int a = read(lhs), b = read(rhs);
    return rsc::laws::verdict(w, a, rel, b);
}

}  // namespace

TEST_CASE("categorical laws: the identities hold on every lane", "[categorical][laws]") {
    World w;
    lanes(w);
    atoms(w, false);
    for (auto [lhs, rhs] : {std::pair{"(bc p p)", "1"},
                            {"(h2 p q)", "(h2 q p)"},
                            {"(sadd (bc p q) (h2 p q))", "1"},
                            {"(softmax (vadd x 1v))", "(softmax x)"},
                            {"(dot (softmax x) 1v)", "1"}}) {
        INFO(lhs << " = " << rhs);
        const auto v = judge(w, lhs, "=", rhs);
        CHECK(v.defined == "111");
        CHECK(v.hold == "111");
    }
}

TEST_CASE("categorical laws: what is false fails wherever it is defined", "[categorical][laws]") {
    World w;
    lanes(w);
    atoms(w, false);
    for (auto [lhs, rhs] : {std::pair{"(bc p q)", "1"}, {"(softmax (vadd x y))", "(softmax x)"}}) {
        INFO(lhs << " = " << rhs);
        const auto v = judge(w, lhs, "=", rhs);
        CHECK(v.defined == "111");
        CHECK(v.hold == "000");
    }
}

TEST_CASE("categorical laws: discovery merges what the forms make equal", "[categorical][laws]") {
    World w;
    discover(w, 4);
    // a merged term is a law of every lane: Hellinger's arguments swapped is no new term
    bool swapped = false;
    for (const auto& [t, kept] : w.ghosts)
        if (t.sexp == "(h2 q p)" && w.pool[std::size_t(kept)].sexp == "(h2 p q)") swapped = true;
    CHECK(swapped);
    // the interval lane judges by its enclosures, the others by the tolerance
    CHECK(w.spaces[2]->pool.back().rad.size() == std::size_t(K));
    CHECK(w.spaces[0]->pool.back().rad.empty());
}

TEST_CASE("categorical laws: a law is read on the lanes asked, and a bad one refused", "[categorical][laws]") {
    World w;
    lanes(w, true, {"interval"});
    atoms(w, false);
    CHECK(judge(w, "(bc p p)", "=", "1").hold == "1");
    Reader read(w, OPS);
    CHECK_THROWS_AS(read("(kl p q)"), std::runtime_error);
    CHECK_THROWS_AS(read("(bc p)"), std::runtime_error);
    CHECK_THROWS_AS(read("(bc p q"), std::runtime_error);
    CHECK_THROWS_AS(read("z"), std::runtime_error);
    World other;
    CHECK_THROWS_AS(lanes(other, true, {"half"}), std::invalid_argument);
}
