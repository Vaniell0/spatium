// Which CI jobs a change needs.
//
// A pull request that only edits documentation does not need the builds and the connectivity matrix, and a
// change to geometry/ does not need the matrix at all: its cells include `probes.hpp`, whose include closure
// is core/, algebra/ and spaces/. This program reads the changed paths and says, for the groups of heavy
// jobs, whether they must run:
//
//     code    every build and test job (anything that is not documentation)
//     matrix  the connectivity matrix (only what its cells read)
//     rsc     the RSC checks (rsc/core free of the library, the graph, the laws and their record)
//     extra   the builds that catch one class each and are not on every pull request: the C++23 modules
//             build, WebAssembly, the two consumers; nightly always, on a pull request for what they read
//
// Used by the `changes` job of .github/workflows/ci.yml, which prints `code=`, `matrix=`, `rsc=` and `extra=`
// lines for $GITHUB_OUTPUT. Without a usable base (a first push, a scheduled or manual run) everything runs.
// `--selftest` holds the rules to examples; CI runs it. In process, no interpreter: a driver of the build is
// not itself a build step.
//
//     git diff --name-only BASE HEAD | ci_changes
//     ci_changes --all
//     ci_changes --selftest

#include <iostream>
#include <regex>
#include <string>
#include <vector>

namespace {

// Not built, not tested: the heavy jobs have nothing to say about these.
const std::vector<std::string> DOCS_ONLY = {
    R"(^docs/(?!connectivity\.md$))",   // docs/connectivity.md is checked by the matrix itself
    R"(\.md$)",
    R"(^LICENSE$)",
    R"(^gallery/)",
    R"(\.(png|svg|mp4|gif|jpg)$)",
    R"(^scripts/(gen_roadmap|gen_capabilities|gen_consumers|gen_dependency_graph)\.py$)",
};

// What the matrix cells read: probes.hpp includes only algebra/, core/ and spaces/ (and the export macro), the
// generator (tests/connectivity/) compiles them itself, and the compiler comes from the flake.
const std::vector<std::string> MATRIX_INPUTS = {
    R"(^include/spatium/(core|algebra|spaces)/)",
    R"(^include/spatium/_export_macro\.hpp$)",
    R"(^tests/connectivity/)",
    R"(^docs/connectivity\.md$)",
    R"(^CMakeLists\.txt$)",
    R"(^cmake/)",
    R"(^flake\.(nix|lock)$)",
    R"(^\.github/workflows/)",
    R"(^scripts/ci_changes\.(py|cpp)$)",
};

// What rsc/ reads or is: the graph of the library is generated from every concept under include/ and from the
// matrix's expected levels, so any header change can change it, and so can the sampler and the pair machinery
// the finder runs routes on. A Markdown file under rsc/ changes nothing.
const std::vector<std::string> RSC_INPUTS = {
    R"(^rsc/(?!.*\.md$))",
    R"(^include/spatium/)",
    R"(^tests/connectivity/)",
    R"(^tests/symmetry/(pair|rsc_pair_support)\.hpp$)",   // what the finder's runs and the witness pairs are built on
    R"(^tests/symmetry/pairs/rsc_)",                      // the witness pairs it writes
    R"(^CMakeLists\.txt$)",
    R"(^cmake/)",
    R"(^flake\.(nix|lock)$)",
    R"(^\.github/workflows/)",
    R"(^scripts/ci_changes\.(py|cpp)$)",
};

// What the modules build, WebAssembly and the two consumers read beyond the jobs every pull request runs: the
// packaging and the public headers, the consumer project, the page's package, the presets, the flake.
const std::vector<std::string> EXTRA_INPUTS = {
    R"(^include/)",
    R"(^examples/)",
    R"(^site/wasm/)",
    R"(^web/)",
    R"(^CMakePresets\.json$)",
    R"(^CMakeLists\.txt$)",
    R"(^cmake/)",
    R"(^flake\.(nix|lock)$)",
    R"(^\.github/workflows/)",
    R"(^scripts/ci_changes\.(py|cpp)$)",
};

struct Verdict {
    bool code, matrix, rsc, extra;
};

bool any(const std::vector<std::string>& patterns, const std::string& path) {
    for (const auto& p : patterns)
        if (std::regex_search(path, std::regex(p))) return true;
    return false;
}

Verdict classify(std::vector<std::string> paths) {
    Verdict v{false, false, false, false};
    if (paths.empty()) return {true, true, true, true};   // an empty diff proves nothing: run everything
    std::vector<std::string> kept;
    for (auto& p : paths) {
        auto a = p.find_first_not_of(" \t\r\n"), b = p.find_last_not_of(" \t\r\n");
        if (a != std::string::npos) kept.push_back(p.substr(a, b - a + 1));
    }
    if (kept.empty()) return {true, true, true, true};
    for (const auto& p : kept) {
        v.code = v.code || !any(DOCS_ONLY, p);
        v.matrix = v.matrix || any(MATRIX_INPUTS, p);
        v.rsc = v.rsc || any(RSC_INPUTS, p);
        v.extra = v.extra || any(EXTRA_INPUTS, p);
    }
    // `extra` says what runs beside the jobs of every pull request: it is false where `code` is.
    v.extra = v.extra && v.code;
    return v;
}

const char* word(bool b) { return b ? "true" : "false"; }

int selftest() {
    struct Case {
        std::vector<std::string> paths;
        bool code, matrix, rsc, extra;
    };
    const std::vector<Case> cases = {
        {{"docs/ROADMAP.md"}, false, false, false, false},
        {{"docs/roadmap/tooling/x.md", "CLAUDE.md"}, false, false, false, false},
        {{"gallery/boom.png", "README.md"}, false, false, false, false},
        {{"include/spatium/geometry/polygon.hpp"}, true, false, true, true},
        {{"include/spatium/physics/mechanics/narrow_phase.hpp", "tests/symmetry/pairs.hpp"}, true, false, true, true},
        {{"include/spatium/algebra/polynomial.hpp"}, true, true, true, true},
        {{"include/spatium/spaces/spd.hpp", "docs/roadmap/x.md"}, true, true, true, true},
        {{"tests/connectivity/probes.hpp"}, true, true, true, false},
        {{"docs/connectivity.md"}, false, true, false, false},
        {{".github/workflows/ci.yml"}, true, true, true, true},
        {{"CMakeLists.txt"}, true, true, true, true},
        {{"examples/donut_demo.cpp"}, true, false, false, true},
        {{"examples/external-consumer/CMakeLists.txt"}, true, false, false, true},
        {{"web/package.json"}, true, false, false, true},
        {{"tests/test_rsc_graph.cpp"}, true, false, false, false},
        {{"rsc/README.md"}, false, false, false, false},
        {{"scripts/gen_roadmap.py"}, false, false, false, false},
        {{"tests/connectivity/gen_connectivity.cpp"}, true, true, true, false},
        {{"rsc/core/graph.hpp"}, true, false, true, false},
        {{"rsc/spatium/graph.json"}, true, false, true, false},
        {{"rsc/spatium/gen_graph.cpp", "rsc/README.md"}, true, false, true, false},
        {{"rsc/spatium/find.hpp"}, true, false, true, false},
        {{"tests/symmetry/rsc_pair_support.hpp"}, true, false, true, false},
        {{"tests/symmetry/pairs/rsc_Sphere_2_distance.cpp"}, true, false, true, false},
        {{"tests/symmetry/pairs/sphere_exp_log.cpp"}, true, false, false, false},
        {{"scripts/ci_changes.cpp"}, true, true, true, true},
        {{"  ", ""}, true, true, true, true},   // whitespace only is an empty diff
        {{}, true, true, true, true},   // no lines at all: everything runs
    };
    int bad = 0;
    for (const auto& c : cases) {
        Verdict got = classify(c.paths);
        if (got.code != c.code || got.matrix != c.matrix || got.rsc != c.rsc || got.extra != c.extra) {
            ++bad;
            std::cout << "FAIL";
            for (const auto& p : c.paths) std::cout << ' ' << p;
            std::cout << ": got (" << word(got.code) << ", " << word(got.matrix) << ", " << word(got.rsc) << ", "
                      << word(got.extra) << "), want (" << word(c.code) << ", " << word(c.matrix) << ", "
                      << word(c.rsc) << ", " << word(c.extra) << ")\n";
        }
    }
    std::cout << "ci_changes: " << (cases.size() - bad) << " of " << cases.size() << " cases hold\n";
    return bad ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--selftest") return selftest();
        if (a == "--all") {
            std::cout << "code=true\nmatrix=true\nrsc=true\nextra=true\n";
            return 0;
        }
        std::cerr << "usage: git diff --name-only BASE HEAD | ci_changes | ci_changes --all | ci_changes --selftest\n";
        return 2;
    }
    std::vector<std::string> paths;
    for (std::string line; std::getline(std::cin, line);) paths.push_back(line);
    Verdict v = classify(paths);
    std::cout << "code=" << word(v.code) << "\nmatrix=" << word(v.matrix) << "\nrsc=" << word(v.rsc)
              << "\nextra=" << word(v.extra) << "\n";
    return 0;
}
