// What a run reaches (rsc/core/coverage.hpp): the trace-pc keeper keeps a body only for points no body before it
// reached and adds nothing from a body that crashes, hangs or fails; gcov's JSON read per file, cut to some functions;
// a change's lines against the lines a check ran, so a check that ran none of them says "unchecked", not "clean".

#include <rsc/core/coverage.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <sstream>

namespace cov = rsc::coverage;

namespace {
// stand-ins for the points an instrumented build reports: addresses of distinct objects
char point[8];
int reach(std::initializer_list<int> at) {
    for (int i : at) cov::hit(&point[i]);
    return 0;
}
}  // namespace

TEST_CASE("coverage: the keeper keeps a body by the points it reaches first", "[rsc][coverage]") {
    cov::Keeper k;
    CHECK(k.run([] { return reach({0, 1}); }).fresh == 2);
    CHECK(k.points() == 2);
    const auto again = k.run([] { return reach({1, 0, 1}); });
    CHECK(again.ran == cov::Ran::Ok);
    CHECK_FALSE(again.kept());   // nothing new
    CHECK(k.run([] { return reach({1, 2}); }).fresh == 1);
    // the cases it must fail: what a crash, a hang or a failure reached is not kept, and the run goes on
    CHECK(k.run([] { reach({3}); std::abort(); return 0; }).ran == cov::Ran::Crashed);
    CHECK(k.run([] { reach({4}); for (;;) pause(); return 0; }, 1).ran == cov::Ran::Hung);
    CHECK(k.run([] { return reach({5}) + 7; }).ran == cov::Ran::Failed);
    CHECK(k.points() == 3);
    CHECK(k.run([] { return reach({3, 4, 5}); }).fresh == 3);
    // a point outside a run is not counted
    cov::hit(&point[6]);
    CHECK(k.points() == 6);
    // a recording opened by the caller lists what is new to the keeper; the parent admits it
    std::vector<std::uintptr_t> fresh;
    {
        const auto r = k.record(fresh);
        reach({0, 6, 7});
    }
    cov::hit(&point[5]);
    CHECK(fresh.size() == 2);
}

namespace {
// two documents, as `gcov --json-format --stdout` writes one per object; the second has a header's code beside
const char* gcov_out =
    R"({"format_version":"2","files":[{"file":"crypto/hash.c","functions":[{"name":"hash_a","start_line":1,"end_line":4},)"
    R"({"name":"hash_b","start_line":6,"end_line":9}],"lines":[{"line_number":2,"count":3},{"line_number":3,"count":0},)"
    R"({"line_number":7,"count":0},{"line_number":8,"count":1}]}]})"
    "\n"
    R"({"format_version":"2","files":[{"file":"common/utils.c","functions":[{"name":"rand_u32","start_line":10,"end_line":12},)"
    R"({"name":"parse_size","start_line":20,"end_line":30}],"lines":[{"line_number":11,"count":1},{"line_number":21,"count":5},)"
    R"({"line_number":22,"count":0}]}]})"
    "\n";
}  // namespace

TEST_CASE("coverage: gcov JSON read per file, cut to the functions asked", "[rsc][coverage]") {
    const auto all = cov::read_gcov(gcov_out);
    REQUIRE(all.size() == 2);
    CHECK(all.at("crypto/hash.c").executable == std::set<int>{2, 3, 7, 8});
    CHECK(all.at("crypto/hash.c").executed == std::set<int>{2, 8});
    CHECK(all.at("common/utils.c").executed == std::set<int>{11, 21});
    const auto cut = cov::read_gcov(gcov_out, {{"common/utils.c", {"rand_"}}});
    CHECK(cut.at("common/utils.c").executable == std::set<int>{11});
    CHECK(cut.at("crypto/hash.c").executable.size() == 4);   // a file not named is read whole
    CHECK_THROWS(cov::read_gcov("{not json\n"));
    // lines as points: a breaker steered by gcov keeps an input by the same rule as one steered by trace-pc
    cov::Keeper k;
    CHECK(k.admit(cov::Ran::Ok, cov::points_of(all)).fresh == 4);
    CHECK(k.admit(cov::Ran::Ok, cov::points_of(cut)).fresh == 0);
    CHECK(k.admit(cov::Ran::Crashed, std::vector<std::uintptr_t>{cov::point_of("x.c", 1)}).fresh == 0);
    CHECK(k.points() == 4);
}

TEST_CASE("coverage: a change's lines against the lines a check ran", "[rsc][coverage]") {
    const char* diff =
        "diff --git a/crypto/hash.c b/crypto/hash.c\n"
        "--- a/crypto/hash.c\n+++ b/crypto/hash.c\n"
        "@@ -2 +2 @@ int hash_a\n-old\n+new\n"
        "@@ -7,0 +7,2 @@\n+a\n+b\n"
        "diff --git a/README b/README\n--- a/README\n+++ b/README\n@@ -1 +1 @@\n-x\n+y\n"
        "diff --git a/gone.c b/gone.c\n--- a/gone.c\n+++ /dev/null\n@@ -1,3 +0,0 @@\n-a\n-b\n-c\n";
    const auto ch = cov::changed_lines(diff);
    CHECK(ch.at("crypto/hash.c") == std::set<int>{2, 7, 8});
    CHECK(ch.at("README") == std::set<int>{1});
    CHECK_FALSE(ch.count("gone.c"));
    const auto measured = cov::read_gcov(gcov_out);
    // line 2 ran, 7 did not, 8 ran; README is not measured, so it neither checks nor unchecks
    const auto r = cov::reach(ch, measured);
    CHECK(r.changed == 3);
    CHECK(r.ran == 2);
    CHECK(r.verdict() == cov::Checked::Partly);
    REQUIRE(r.unchecked.size() == 1);
    CHECK(r.unchecked[0] == std::pair<std::string, int>{"crypto/hash.c", 7});
    // the case it must fail: a change only to code the check never runs is unchecked, not clean
    CHECK(cov::reach({{"crypto/hash.c", {3, 7}}}, measured).verdict() == cov::Checked::No);
    CHECK(cov::reach({{"crypto/hash.c", {2, 8}}}, measured).verdict() == cov::Checked::Yes);
    // gcov's path from the build directory matches git's from the root
    CHECK(cov::reach({{"src/crypto/hash.c", {2}}}, measured).verdict() == cov::Checked::Yes);
    CHECK(cov::reach({{"src/xcrypto/hash.c", {2}}}, measured).verdict() == cov::Checked::Nothing);
    // a hunk that only removes lines names the two lines it fell between, which a check must run (line 2 ran, 3 did
    // not), also where the same file gains lines elsewhere
    CHECK(cov::changed_lines("+++ b/crypto/hash.c\n@@ -3,2 +2,0 @@\n-a\n-b\n").at("crypto/hash.c") == std::set<int>{2, 3});
    CHECK(cov::changed_lines("+++ b/crypto/hash.c\n@@ -3,2 +2,0 @@\n-a\n-b\n@@ -9,0 +8 @@\n+c\n").at("crypto/hash.c") ==
          std::set<int>{2, 3, 8});
    CHECK(cov::reach(cov::changed_lines("+++ b/crypto/hash.c\n@@ -3,2 +2,0 @@\n-a\n-b\n"), measured).verdict() ==
          cov::Checked::Partly);
    CHECK(cov::reach({{"README", {1}}}, measured).verdict() == cov::Checked::Nothing);
}

TEST_CASE("coverage: a line of the new side is read by the numbers of the old one", "[rsc][coverage]") {
    // three lines added after 3; 10-11 rewritten as one; 20-21 removed
    const auto h = cov::hunks("+++ b/a.hpp\n@@ -3,0 +4,3 @@\n+a\n+b\n+c\n@@ -10,2 +13 @@\n-d\n-e\n+f\n@@ -20,2 +21,0 @@\n-g\n-h\n").at("a.hpp");
    CHECK(cov::before(h, 2) == std::set<int>{2});
    CHECK(cov::before(h, 5) == std::set<int>{3, 4});      // added: the lines it came between
    CHECK(cov::before(h, 7) == std::set<int>{4});         // untouched, moved by three
    CHECK(cov::before(h, 13) == std::set<int>{10, 11});   // rewritten: all it replaced
    CHECK(cov::before(h, 14) == std::set<int>{12});
    CHECK(cov::before(h, 21) == std::set<int>{19, 20, 21});   // beside a removal: itself and what was removed
    CHECK(cov::before(h, 22) == std::set<int>{20, 21, 22});
    CHECK(cov::before(h, 23) == std::set<int>{23});
    // a line added at the top of a file
    CHECK(cov::before(cov::hunks("+++ b/a.hpp\n@@ -0,0 +1 @@\n+a\n").at("a.hpp"), 1) == std::set<int>{1});
    CHECK(cov::hunks("--- a/a.hpp\n+++ /dev/null\n@@ -1,3 +0,0 @@\n").empty());
}

TEST_CASE("coverage: a change selects the test cases that execute its lines", "[rsc][coverage]") {
    std::istringstream rows(
        "test_a\tsum of two\t/src/include/lib/add.hpp\t10\n"
        "test_a\tsum of two\t/src/include/lib/add.hpp\t11\n"
        "test_a\tsum of none\t/src/include/lib/add.hpp\t10\n"
        "test_b\tproduct\t/src/include/lib/mul.hpp\t5\n"
        "test_b\tproduct\t/src/include/lib/add.hpp\t11\n");
    const auto map = cov::TestMap::read(rows);
    REQUIRE(map.cases.size() == 3);
    const auto names = [&](const cov::TestMap::Selection& s) {
        std::set<std::string> n;
        for (auto i : s.cases) n.insert(map.cases[i].unit + "/" + map.cases[i].name);
        return n;
    };
    // a line two cases execute selects both, git's path from the root matched to the map's absolute one
    const auto s = map.select({{"include/lib/add.hpp", {11}}}, {});
    CHECK(names(s) == std::set<std::string>{"test_a/sum of two", "test_b/product"});
    CHECK(s.executed == 1);
    // the case it must fail: a changed line no case executes selects nothing and is named, not taken as checked
    const auto none = map.select({{"include/lib/add.hpp", {12}}}, {});
    CHECK(none.cases.empty());
    REQUIRE(none.to_nobody.size() == 1);
    CHECK(none.to_nobody[0] == std::pair<std::string, int>{"include/lib/add.hpp", 12});
    // the map is numbered by the tree it was built on: with five lines added above, line 16 is the map's 11, and the
    // case it must fail is reading it as 16, which no case executes
    const auto since = cov::hunks("+++ b/include/lib/add.hpp\n@@ -2,0 +3,5 @@\n");
    CHECK(names(map.select({{"include/lib/add.hpp", {16}}}, since)) == std::set<std::string>{"test_a/sum of two", "test_b/product"});
    CHECK(map.select({{"include/lib/add.hpp", {16}}}, {}).cases.empty());
    // a file the map does not know (a README, a file no test compiles) is neither selected nor counted
    CHECK(map.select({{"README", {1}}}, {}).changed == 0);
    // with the file's executable lines known, a comment line is not a line left to nobody
    std::map<std::string, cov::Lines> exec{{"/src/include/lib/add.hpp", {{10, 11}, {10, 11, 13}}}};
    CHECK(map.select({{"include/lib/add.hpp", {12}}}, {}, exec).to_nobody.empty());
    CHECK(map.select({{"include/lib/add.hpp", {13}}}, {}, exec).to_nobody.size() == 1);
}
