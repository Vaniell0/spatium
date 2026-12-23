// The laws of the distributions sized at run time (categorical_laws.hpp), as a command:
//
//   categorical_laws [max size] [--no-enclosure]      discover: print the laws as JSON, progress on stderr
//   categorical_laws check [lane ...]                 laws on stdin (id, lhs, rel, rhs in prefix form, tab-separated),
//                                                     evaluated on those lanes alone (double float interval; none: all)
//   categorical_laws hold FILE [lane ...]            the laws FILE recorded, again; fails on any change of where one holds
#include "categorical_laws.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>

int main(int argc, char** argv) try {
    using namespace rsc::categorical;
    World w;
    if (argc > 2 && !std::strcmp(argv[1], "hold")) {
        lanes(w, true, std::vector<std::string>(argv + 3, argv + argc));
        atoms(w, false);
        Reader read(w, OPS);
        return rsc::laws::hold(w, argv[2], [&](const std::string& side) { return read(side); });
    }
    if (argc > 1 && !std::strcmp(argv[1], "check")) {
        lanes(w, true, std::vector<std::string>(argv + 2, argv + argc));
        atoms(w, false);
        Reader read(w, OPS);
        return rsc::laws::check(w, [&](const std::string& side) { return read(side); });
    }
    int max_size = 5;
    bool enclosure = true;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--no-enclosure")) enclosure = false;
        else max_size = std::atoi(argv[i]);
    }
    lanes(w, enclosure);
    atoms(w, true);
    for (int size = 2; size <= max_size; ++size) {
        w.add(level(w, size));
        std::fprintf(stderr, "size %d: %zu terms kept, %zu merged\n", size, w.pool.size(), w.ghosts.size());
    }
    return rsc::laws::report(w, K, max_size);
} catch (const std::exception& e) {
    std::fprintf(stderr, "categorical_laws: %s\n", e.what());
    return 2;
}
