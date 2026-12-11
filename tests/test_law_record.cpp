// A recorded set of laws held again (rsc/core/law_engine.hpp `changes`): what counts as a change of where a law
// holds or is defined, on spaces whose values are set by hand -- a law of every space that still holds is none, a law
// that starts holding on a space is a gain, one that stops is a regression, and a law of every space that a space can
// no longer ask is none; a space the record does not have is refused.

#include <rsc/core/law_engine.hpp>

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <stdexcept>

namespace {

enum class Op { Var };
enum class Sort { S };
struct Sig {
    using Op = ::Op;
    using Sort = ::Sort;
    static bool is_var(Op) { return true; }
    static bool is_const(Op) { return false; }
    static bool is_mul(Op) { return false; }
    static bool is_add(Op) { return false; }
    static bool ordered(Sort) { return false; }
    static bool interesting(const rsc::laws::Term<Sig>&) { return true; }
};

// A space where term 0 is the value `a` and term 1 the value `b` on four tuples; NaN-free unless undefined.
struct Fixed final : rsc::laws::Space<Sig> {
    Fixed(std::string n, double a, double b, bool defined = true) {
        name = std::move(n);
        for (double v : {a, b}) {
            rsc::laws::Rows r;
            r.at.assign(4, defined ? std::vector<double>{v} : std::vector<double>{});
            r.count = defined ? 4 : 0;
            pool.push_back(r);
        }
    }
    void stage(const std::vector<rsc::laws::Term<Sig>>&) override {}
    void accept(std::size_t) override {}
    void clear_stage() override {}
};

std::vector<std::string> changes_on(std::vector<std::unique_ptr<rsc::laws::Space<Sig>>> spaces, const rsc::laws::Recorded& law) {
    rsc::laws::World<Sig> w;
    w.spaces = std::move(spaces);
    const rsc::laws::Record rec{{"A", "B", "C"}, {law}};
    return rsc::laws::changes(w, rec, [](const std::string& side) { return side == "a" ? 0 : 1; });
}

template<class... S> std::vector<std::unique_ptr<rsc::laws::Space<Sig>>> make(S... s) {
    std::vector<std::unique_ptr<rsc::laws::Space<Sig>>> v;
    (v.push_back(std::make_unique<Fixed>(std::move(s))), ...);
    return v;
}

}  // namespace

TEST_CASE("law record: what a change of a recorded law is", "[rsc][laws]") {
    const rsc::laws::Recorded everywhere{"a", "=", "b", "a", "b", "all", "all"};
    const rsc::laws::Recorded on_a{"a", "=", "b", "a", "b", "100", "111"};
    // still holding where recorded: no change
    CHECK(changes_on(make(Fixed("A", 1, 1), Fixed("B", 2, 2)), everywhere).empty());
    CHECK(changes_on(make(Fixed("A", 1, 1), Fixed("C", 1, 3)), on_a).empty());
    // starting to hold on B is a gain, stopping on A a regression
    CHECK(changes_on(make(Fixed("B", 2, 2)), on_a) == std::vector<std::string>{"B: a = b failed, now holds"});
    CHECK(changes_on(make(Fixed("A", 1, 2)), on_a) == std::vector<std::string>{"A: a = b held, now fails"});
    CHECK(changes_on(make(Fixed("C", 1, 2)), everywhere) == std::vector<std::string>{"C: a = b held, now fails"});
    // a law of every space that C can no longer ask is no change; one recorded on A alone is
    CHECK(changes_on(make(Fixed("C", 0, 0, false)), everywhere).empty());
    CHECK(changes_on(make(Fixed("A", 0, 0, false)), on_a) == std::vector<std::string>{"A: a = b held, now fails"});
    // a space the record has no column for is refused
    CHECK_THROWS_AS(changes_on(make(Fixed("Z", 1, 1)), everywhere), std::runtime_error);
}
