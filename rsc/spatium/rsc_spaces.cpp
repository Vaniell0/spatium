// rsc_spaces: the spaces a build instantiates, read off its -O0 IR (rsc/spatium/space_map.hpp). A build's own list,
// against the hand-written table of gen_graph.hpp -- which is what the step is: the table becomes a check.
//
//   rsc_spaces IR [--all]
//
// Prints one line a space: the type as the IR spells it, then the protocol operations instantiated on it. `--all` adds
// the types that carry only `exp_map`, which a scalar's exponential shares and which are therefore not counted.
// A summary line goes to stderr: the spaces and the types of the IR they were found among.
#include <rsc/spatium/space_map.hpp>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>
#include <string>
#include <vector>

int main(int argc, char** argv) try {
    bool all = false;
    std::vector<std::string> pos;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--all")) all = true;
        else pos.push_back(argv[i]);
    }
    if (pos.size() != 1) {
        std::fprintf(stderr, "usage: rsc_spaces IR [--all]\n");
        return 2;
    }
    std::ifstream in(pos[0]);
    if (!in) {
        std::fprintf(stderr, "rsc_spaces: %s: cannot read\n", pos[0].c_str());
        return 2;
    }
    const auto graph = rsc::law_map::CallGraph::read(in);
    std::set<std::string> symbols;
    for (const auto& [name, fn] : graph.fns) symbols.insert(name);
    // what the demangler refused: the count is a boundary, and it is printed so that it cannot grow unseen
    std::size_t refused = 0;
    for (const auto& s : symbols)
        if (s.rfind("_Z", 0) == 0 && rsc::law_map::demangled(s) == s) ++refused;
    const auto types = rsc::space_map::spaces_of(symbols);
    std::size_t spaces = 0, ambiguous = 0;
    for (const auto& [type, space] : types) {
        if (!space.is_space()) {
            ++ambiguous;
            if (!all) continue;
        } else ++spaces;
        std::string ops;
        for (const auto& op : space.ops) ops += (ops.empty() ? "" : ",") + op;
        std::printf("%s\t%s\n", type.c_str(), ops.c_str());
    }
    std::fprintf(stderr, "rsc_spaces: %zu spaces, %zu types with exp_map only, %zu of %zu functions not demangled, %s\n",
                 spaces, ambiguous, refused, symbols.size(), pos[0].c_str());
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "rsc_spaces: %s\n", e.what());
    return 2;
}
