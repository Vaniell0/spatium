// The parts of the free energy F = E - t S a project is lowered along (rsc/README.md, "What drives it").
//
//   rsc_energy length PREFIX FILE.ll...   L: the instructions of the project's functions in -O0 IR, each function once
//                                         (rsc/core/ir_length.hpp), and in bits coded by opcode; PREFIX picks the
//                                         project's source files
//
// K, what the project holds, is `rsc_laws held`; S and F come next.
#include <rsc/core/ir_length.hpp>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>
#include <string>

int main(int argc, char** argv) {
    if (argc < 4 || std::strcmp(argv[1], "length")) {
        std::fprintf(stderr, "usage: rsc_energy length PREFIX FILE.ll...\n");
        return 2;
    }
    rsc::ir::Length L;
    std::set<std::string> seen;
    for (int i = 3; i < argc; ++i) {
        std::ifstream in(argv[i]);
        if (!in) {
            std::fprintf(stderr, "rsc_energy: cannot read %s\n", argv[i]);
            return 2;
        }
        rsc::ir::add_module(in, argv[2], L, seen);
    }
    std::printf("{\"functions\": %zu, \"instructions\": %zu, \"opcodes\": %zu, \"bits\": %.1f, \"files\": %zu}\n", L.functions,
                L.instructions, L.opcodes.size(), rsc::ir::bits(L), L.per_file.size());
    return 0;
}
