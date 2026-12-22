// rsc/core/mutate.hpp: the mutants of chosen lines, made on the text.
#include <rsc/core/mutate.hpp>

#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>

namespace mu = rsc::mutate;

TEST_CASE("mutate: one change a mutant, on the asked lines only", "[rsc][mutate]") {
    const std::string src =
        "#include <x> // a < b\n"                       // 1: a directive
        "int f(int a, int b) {\n"                         // 2
        "    if (a < b && b >= 2) return a + 1;\n"        // 3
        "    const char* s = \"a < b\"; // c < d\n"       // 4: a string and a comment
        "    /* a < b\n"                                  // 5: a block comment opens
        "       a < b */ return a * b - 0;\n"             // 6: closes, then code
        "}\n";
    std::set<std::string> seen;
    for (const auto& m : mu::of_lines(src, {1, 3, 4, 6})) seen.insert(std::to_string(m.line) + ":" + m.from + "->" + m.to);
    // line 4: the declarator of char* reads as a product (a stillborn mutant); its string and comment are untouched
    CHECK(seen == std::set<std::string>{"3:<-><=", "3:&&->||", "3:>=->>", "3:2->3", "3:+->-", "3:1->0", "4:*->/",
                                        "6:*->/", "6:-->+", "6:0->1"});
    // each mutant's text differs from the source in that one place
    for (const auto& m : mu::of_lines(src, {3})) {
        CHECK(m.text.size() == src.size() + m.to.size() - m.from.size());
        CHECK(m.text != src);
    }
}

TEST_CASE("mutate: operators that are not a comparison or a binary operation are left alone", "[rsc][mutate]") {
    const std::string src = "x = -y; p->q; i++; v <<= 2; std::vector<int> w; a = b * c; z = 1.5f;\n";
    std::set<std::string> seen;
    for (const auto& m : mu::of_lines(src, {1})) seen.insert(m.from + "->" + m.to);
    // the unary minus, ->, ++, <<= and a template argument list's < are not touched;
    // the product and the literals are
    CHECK(seen.count("*->/"));
    CHECK(seen.count("1.5f->3.0f"));
    CHECK(seen.count("2->3"));
    CHECK_FALSE(seen.count("-->+"));
    CHECK_FALSE(seen.count("<-><="));
}

TEST_CASE("mutate: template argument lists, raw strings across lines and a zero", "[rsc][mutate]") {
    const std::string src =
        "r[k] = s(static_cast<int>(k)); Matrix<T, M, N> A; if (k < K && n > 0.0) q = a<b;\n"   // 1
        "const char* glsl = R\"(\n"                                                          // 2: a raw string opens
        "  if (a < b) x = y * 2;\n"                                                         // 3: inside it
        ")\"; int z = a < b;\n";                                                             // 4: closes, then code
    std::set<std::string> seen;
    for (const auto& m : mu::of_lines(src, {1, 3, 4})) seen.insert(std::to_string(m.line) + ":" + m.from + "->" + m.to);
    // line 1: the brackets of static_cast<int> and Matrix<T, M, N> are left; the spaced comparisons and a<b (no
    // closing >) are mutated, and 0.0 becomes 1.0, not itself
    CHECK(seen == std::set<std::string>{"1:<-><=", "1:&&->||", "1:>->>=", "1:0.0->1.0", "4:<-><="});
}
