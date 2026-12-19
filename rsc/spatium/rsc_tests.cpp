// Which test cases a change needs, from the map of the lines each case executes (rsc/core/coverage.hpp `TestMap`).
//
//   git diff -U0 BASE | rsc_tests select MAP.tsv [CASES.tsv]
//
// MAP.tsv: unit<TAB>case<TAB>file<TAB>line, every library line a case executed, each case run alone on a --coverage
// build. CASES.tsv (optional): unit<TAB>case<TAB>exit<TAB>milliseconds<TAB>..., the time each case took, so the
// selection is priced against the whole suite. Prints one selected case a line as "unit<TAB>case", then on stderr the
// changed lines the map knows, how many of them some case executes, the selected cases and their time against all,
// and every changed line no case executes: what the change leaves to a search, not to the tests.
#include <rsc/core/coverage.hpp>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <string>

int main(int argc, char** argv) {
    if (argc < 3 || std::strcmp(argv[1], "select")) {
        std::fprintf(stderr, "usage: git diff -U0 BASE | rsc_tests select MAP.tsv [CASES.tsv]\n");
        return 2;
    }
    std::ifstream map_in(argv[2]);
    if (!map_in) {
        std::fprintf(stderr, "rsc_tests: cannot read %s\n", argv[2]);
        return 2;
    }
    const auto map = rsc::coverage::TestMap::read(map_in);
    const std::string diff{std::istreambuf_iterator<char>(std::cin), {}};
    const auto s = map.select(rsc::coverage::changed_lines(diff));

    std::map<std::pair<std::string, std::string>, double> ms;
    double all = 0;
    if (argc > 3) {
        std::ifstream in(argv[3]);
        for (std::string row; std::getline(in, row);) {
            std::size_t a = row.find('\t'), b = row.find('\t', a + 1), c = row.find('\t', b + 1), d = row.find('\t', c + 1);
            if (d == std::string::npos) continue;
            const double t = std::atof(row.substr(c + 1, d - c - 1).c_str());
            ms[{row.substr(0, a), row.substr(a + 1, b - a - 1)}] = t;
            all += t;
        }
    }
    double picked = 0;
    for (auto i : s.cases) {
        const auto& c = map.cases[i];
        std::printf("%s\t%s\n", c.unit.c_str(), c.name.c_str());
        if (const auto it = ms.find({c.unit, c.name}); it != ms.end()) picked += it->second;
    }
    std::fprintf(stderr, "changed lines %zu, executed by a case %zu, cases %zu of %zu", s.changed, s.executed, s.cases.size(),
                 map.cases.size());
    if (all > 0) std::fprintf(stderr, ", time %.1f s of %.1f s", picked / 1000, all / 1000);
    std::fprintf(stderr, "\n");
    for (const auto& [file, line] : s.to_nobody) std::fprintf(stderr, "to nobody\t%s:%d\n", file.c_str(), line);
    return 0;
}
