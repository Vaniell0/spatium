// The laws of the hypercomplex algebras (hyper_laws.hpp), as a command:
//
//   hyper_laws [max size]                 discover: print the laws as JSON, progress on stderr
//   hyper_laws check [space ...]          laws on stdin (id, lhs, rel, rhs in prefix form, tab-separated),
//                                         evaluated on those spaces alone (complex quaternion octonion dual; none: all)
//   hyper_laws hold FILE [space ...]      the laws FILE recorded, again; fails on any change of where one holds
#include "hyper_laws.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>

int main(int argc, char** argv) try {
    using namespace rsc::hyper;
    World w;
    if (argc > 2 && !std::strcmp(argv[1], "hold")) {
        spaces(w, std::vector<std::string>(argv + 3, argv + argc));
        atoms(w, false);
        Reader read(w, OPS);
        return rsc::laws::hold(w, argv[2], [&](const std::string& side) { return read(side); });
    }
    if (argc > 1 && !std::strcmp(argv[1], "check")) {
        spaces(w, std::vector<std::string>(argv + 2, argv + argc));
        atoms(w, false);
        Reader read(w, OPS);
        return rsc::laws::check(w, [&](const std::string& side) { return read(side); });
    }
    int max_size = 4;
    if (argc > 1) max_size = std::atoi(argv[1]);
    spaces(w);
    atoms(w, true);
    for (int size = 2; size <= max_size; ++size) {
        w.add(level(w, size));
        std::fprintf(stderr, "size %d: %zu terms kept, %zu merged\n", size, w.pool.size(), w.ghosts.size());
    }
    return rsc::laws::report(w, K, max_size);
} catch (const std::exception& e) {
    std::fprintf(stderr, "hyper_laws: %s\n", e.what());
    return 2;
}
