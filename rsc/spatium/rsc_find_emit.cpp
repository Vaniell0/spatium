// The routes of the typed graph as C++, for the build to compile (find.hpp):
//
//   rsc_find_emit GRAPH OUT_DIR COUNT
//
// writes OUT_DIR/rsc_find_shard_<k>.cpp for k < COUNT, the types of the finder's targets spread over them, each file
// a function that runs its types' routes against their references. A file is written only when it changes, so a graph
// that moves one type compiles one shard again.
#include <rsc/spatium/find.hpp>

#include <cstdio>
#include <exception>
#include <fstream>
#include <sstream>

int main(int argc, char** argv) try {
    if (argc != 4) {
        std::fprintf(stderr, "usage: rsc_find_emit GRAPH OUT_DIR COUNT\n");
        return 2;
    }
    const auto g = rsc_find::View::load(argv[1]);
    const auto [targets, skipped] = rsc_find::targets_of(g, rsc_find::listing(g));
    const auto sources = rsc_find::shard_sources(g, targets, std::stoul(argv[3]));
    for (std::size_t k = 0; k < sources.size(); ++k) {
        const std::string path = std::string(argv[2]) + "/rsc_find_shard_" + std::to_string(k) + ".cpp";
        std::ifstream in(path);
        std::stringstream was;
        was << in.rdbuf();
        if (was.str() != sources[k]) std::ofstream(path) << sources[k];
    }
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "rsc_find_emit: %s\n", e.what());
    return 2;
}
