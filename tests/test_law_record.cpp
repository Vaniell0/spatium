// A recorded set of laws held again (rsc/core/law_engine.hpp `changes`): what counts as a change of where a law
// holds or is defined, on spaces whose values are set by hand -- a law of every space that still holds is none, a law
// that starts holding on a space is a gain, one that stops is a regression, a law of every space that a space can no
// longer ask is a regression too, a law made to hold on fewer tuples is no gain; a space the record lacks is refused.

#include <rsc/core/law_engine.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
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
    // `defined`: on how many of the four tuples both terms have a value (the first ones)
    Fixed(std::string n, double a, double b, bool defined = true, int tuples = 4) {
        name = std::move(n);
        for (double v : {a, b}) {
            rsc::laws::Rows r;
            for (int t = 0; t < 4; ++t) r.at.push_back(defined && t < tuples ? std::vector<double>{v} : std::vector<double>{});
            r.count = defined ? tuples : 0;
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
    // a law of every space that C can no longer ask is a change, as is one recorded on A alone: silence is no pass
    CHECK(changes_on(make(Fixed("C", 0, 0, false)), everywhere) == std::vector<std::string>{"C: a = b is no longer defined"});
    CHECK(changes_on(make(Fixed("A", 0, 0, false)), on_a) == std::vector<std::string>{"A: a = b is no longer defined"});
    // a space the record has no column for is refused
    CHECK_THROWS_AS(changes_on(make(Fixed("Z", 1, 1)), everywhere), std::runtime_error);
}

TEST_CASE("law record: a law made to hold by leaving out the tuples where it failed is no gain", "[rsc][laws]") {
    // recorded: holds on A, fails on B, both sides with a value on all four tuples of each
    rsc::laws::Recorded law{"a", "=", "b", "a", "b", "100", "110"};
    law.common = {4, 4, 0};
    // B now equal on two tuples and undefined on the other two: it holds on what is left, which is no gain
    CHECK(changes_on(make(Fixed("B", 2, 2, true, 2)), law) == std::vector<std::string>{"B: a = b holds on fewer tuples"});
    // equal on all four is the gain; A on fewer tuples is a change too
    CHECK(changes_on(make(Fixed("B", 2, 2)), law) == std::vector<std::string>{"B: a = b failed, now holds"});
    CHECK(changes_on(make(Fixed("A", 1, 1, true, 2)), law) == std::vector<std::string>{"A: a = b holds on fewer tuples"});
    // a record without counts (an older one) is read as before
    law.common.clear();
    CHECK(changes_on(make(Fixed("B", 2, 2, true, 2)), law) == std::vector<std::string>{"B: a = b failed, now holds"});
}

TEST_CASE("law record: what a world holds is counted cell by cell, whatever the record keeps", "[rsc][laws]") {
    // three terms: x, y, z; on A all three equal, on B only x = y; z undefined on C
    struct Three final : rsc::laws::Space<Sig> {
        Three(std::string n, double x, double y, double z, bool z_defined = true) {
            name = std::move(n);
            for (double v : {x, y, z}) {
                rsc::laws::Rows r;
                const bool def = v != z || z_defined;
                r.at.assign(4, def ? std::vector<double>{v} : std::vector<double>{});
                r.count = def ? 4 : 0;
                pool.push_back(r);
            }
        }
        void stage(const std::vector<rsc::laws::Term<Sig>>&) override {}
        void accept(std::size_t) override {}
        void clear_stage() override {}
    };
    auto world = [](double bz) {
        rsc::laws::World<Sig> w;
        for (int i = 0; i < 3; ++i) w.pool.push_back(rsc::laws::Term<Sig>{Op::Var, -1, -1, -1, 0, Sort::S});
        w.spaces.push_back(std::make_unique<Three>("A", 1, 1, 1));
        w.spaces.push_back(std::make_unique<Three>("B", 2, 2, bz));
        return w;
    };
    // A holds x=y, x=z, y=z; B holds x=y only
    const auto h = rsc::laws::held(world(5));
    CHECK(h.per_space == std::vector<std::size_t>{3, 1});
    CHECK(h.total == 4);
    // x = z follows from x = y and y = z on A: it is held, though a record would keep two of the three
    CHECK(rsc::laws::observed(world(5)).size() == 3);
    // the case it must fail: with B's z apart from x and y, B holds two cells fewer than with all three equal
    CHECK(rsc::laws::held(world(2)).total == 6);
    CHECK(rsc::laws::held(world(5)).total < rsc::laws::held(world(2)).total);
    // y equals x wherever both are defined, so an engine keeps x and merges y into it: the world holds what it held,
    // y's pairs with z included -- a merge is a law found, never capability lost
    struct Two final : rsc::laws::Space<Sig> {
        Two(std::string n, double x, double z) {
            name = std::move(n);
            for (double v : {x, z}) {
                rsc::laws::Rows r;
                r.at.assign(4, std::vector<double>{v});
                r.count = 4;
                pool.push_back(r);
            }
        }
        void stage(const std::vector<rsc::laws::Term<Sig>>&) override {}
        void accept(std::size_t) override {}
        void clear_stage() override {}
    };
    rsc::laws::World<Sig> merged;
    for (int i = 0; i < 2; ++i) merged.pool.push_back(rsc::laws::Term<Sig>{Op::Var, -1, -1, -1, 0, Sort::S});
    merged.ghosts.emplace_back(rsc::laws::Term<Sig>{Op::Var, -1, -1, -1, 0, Sort::S}, 0);
    merged.spaces.push_back(std::make_unique<Two>("A", 1, 1));
    merged.spaces.push_back(std::make_unique<Two>("B", 2, 5));
    CHECK(rsc::laws::held(merged).per_space == h.per_space);
}

namespace {
struct OrderedSig {
    using Op = ::Op;
    using Sort = ::Sort;
    static bool is_var(Op) { return true; }
    static bool is_const(Op) { return false; }
    static bool is_mul(Op) { return false; }
    static bool is_add(Op) { return false; }
    static bool ordered(Sort) { return true; }
    static bool interesting(const rsc::laws::Term<OrderedSig>&) { return true; }
};
}  // namespace

TEST_CASE("law record: what one space holds does not depend on another", "[rsc][laws]") {
    struct Two final : rsc::laws::Space<OrderedSig> {
        Two(std::string n, double x, double y) {
            name = std::move(n);
            for (double v : {x, y}) {
                rsc::laws::Rows r;
                const bool def = !std::isnan(v);
                r.at.assign(4, def ? std::vector<double>{v} : std::vector<double>{});
                r.count = def ? 4 : 0;
                pool.push_back(r);
            }
        }
        void stage(const std::vector<rsc::laws::Term<OrderedSig>>&) override {}
        void accept(std::size_t) override {}
        void clear_stage() override {}
    };
    auto world = [](double by) {
        rsc::laws::World<OrderedSig> w;
        for (int i = 0; i < 2; ++i) w.pool.push_back(rsc::laws::Term<OrderedSig>{Op::Var, -1, -1, -1, 0, Sort::S});
        w.spaces.push_back(std::make_unique<Two>("A", 1, 1));
        w.spaces.push_back(std::make_unique<Two>("B", 1, by));
        return w;
    };
    // x = y on A either way, two facts (x <= y, y <= x); on B equal, then strictly ordered: one fact fewer, on B only
    CHECK(rsc::laws::held(world(1)).per_space == std::vector<std::size_t>{2, 2});
    CHECK(rsc::laws::held(world(2)).per_space == std::vector<std::size_t>{2, 1});
    // the case it must fail: B holds nothing of a pair whose side it cannot compute
    CHECK(rsc::laws::held(world(std::nan(""))).per_space == std::vector<std::size_t>{2, 0});
}

TEST_CASE("law record: a space breaking what its neighbours keep is a task, a class of half is not", "[rsc][laws]") {
    rsc::laws::Record r;
    r.spaces = {"A", "B", "C", "D", "E", "F", "G", "H", "I", "J"};
    auto law = [](std::string lhs, std::string rhs, std::string hold, std::string defined) {
        return rsc::laws::Recorded{lhs, "=", rhs, "", "", hold, defined, 4};
    };
    r.laws = {law("d(q,p)", "d(p,q)", "all", "all"),
              law("q", "exp(p,log(p,q))", "1111111110", "1111111111"),   // nine of ten: J is a suspect
              law("u", "log(p,exp(p,u))", "1111100000", "1111111111")};  // half: a class, not a defect
    const auto check = [](const std::string& s) { return "hold " + s; };
    auto tasks = rsc::laws::tasks_of(r, {}, 0.8, check, "discover");
    REQUIRE(tasks.size() == 1);
    CHECK(tasks[0].space == "J");
    CHECK(tasks[0].claim == "q = exp(p,log(p,q))");
    CHECK(tasks[0].check == "hold J");
    // looked at and found no defect: still a task, with its reason
    CHECK(rsc::laws::tasks_of(r, {{"J", "q = exp(p,log(p,q))", "local"}}, 0.8, check, "discover")[0].triaged == "local");
    // the case it must fail: a law of half the spaces draws a class and no task
    r.laws.erase(r.laws.begin(), r.laws.begin() + 2);
    CHECK(rsc::laws::tasks_of(r, {}, 0.8, check, "discover").empty());
    // arithmetic a tangent lacks is a task too
    r.missing = {{"B", "unary minus on a tangent"}};
    tasks = rsc::laws::tasks_of(r, {}, 0.8, check, "discover");
    REQUIRE(tasks.size() == 1);
    CHECK(tasks[0].kind == "missing operation");
    CHECK(rsc::json::dump(rsc::laws::tasks_json(tasks), 1) ==
          "[\n {\n  \"kind\": \"missing operation\",\n  \"space\": \"B\",\n  \"claim\": \"unary minus on a tangent\",\n"
          "  \"check\": \"discover\"\n }\n]");
}

TEST_CASE("law record: written back as the records were first written", "[rsc][laws]") {
    // ", " and ": " within a line, an element a line, ASCII only, an integral number without a point
    const auto v = rsc::json::parse(R"({"a": [1, 2.5, "é😀"], "b": {}, "c": [], "d": null})");
    REQUIRE(v);
    CHECK(rsc::json::dump(*v, 1) == "{\n \"a\": [\n  1,\n  2.5,\n  \"\\u00e9\\ud83d\\ude00\"\n ],\n \"b\": {},\n \"c\": [],\n \"d\": null\n}");
}
