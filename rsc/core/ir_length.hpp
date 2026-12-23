// SPDX-License-Identifier: BUSL-1.1
// The length of a project's description, read off the LLVM IR of its functions rather than its text: comments, names
// and formatting are not in it. A module compiled at -O0 with debug information (`-O0 -g -S -emit-llvm`) is read as text;
// every function it defines whose source file (its DISubprogram's DIFile) lies under a prefix is the project's, and its
// length is the instructions in its body -- not the labels, not the debug records. A function is counted once by its
// symbol, so the same template instantiated in two modules is one function; two bodies under two names are two.
// Knows nothing of any library: the prefix says whose functions are counted.
//
// In bits, the length is a code length: each instruction coded by its opcode under the frequencies of the opcodes the
// project's functions use, the cross-entropy of a model of order zero, N H(opcodes) -- what a model of the code that
// knows nothing but those frequencies needs, so that a description is in the unit the entropy of its routes is.
#pragma once

#include <cmath>
#include <cstddef>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace rsc::ir {

struct Length {
    std::size_t functions = 0, instructions = 0;
    std::map<std::string, std::size_t> per_file;   // instructions by source file
    std::map<std::string, std::size_t> opcodes;    // instructions by opcode
    std::map<std::string, std::size_t> per_function;   // instructions by symbol
    std::map<std::string, std::set<std::string>> calls;   // symbol -> the symbols its body calls
};

// The instructions coded by opcode under their own frequencies: N H, in bits.
inline double bits(const Length& l) {
    double b = 0;
    for (const auto& [op, n] : l.opcodes) b -= double(n) * std::log2(double(n) / double(l.instructions));
    return b;
}

namespace detail {
inline std::string_view field(std::string_view line, std::string_view key) {
    const auto at = line.find(key);
    if (at == std::string_view::npos) return {};
    auto rest = line.substr(at + key.size());
    if (rest.starts_with('"')) {
        const auto end = rest.find('"', 1);
        return rest.substr(1, end - 1);
    }
    const auto end = rest.find_first_of(",)");
    return rest.substr(0, end);
}
// an instruction line of a body: indented, not a debug record, not a call of a debug intrinsic
inline bool instruction(std::string_view line) {
    if (!line.starts_with("  ")) return false;
    const auto text = line.substr(line.find_first_not_of(' '));
    if (text.empty() || text.starts_with(';') || text.starts_with("#dbg_")) return false;
    return text.find("@llvm.dbg.") == std::string_view::npos;
}
// the opcode of an instruction line: the word after `%x = `, past the markers of a call (`tail`, `musttail`, `notail`)
inline std::string opcode(std::string_view line) {
    auto text = line.substr(line.find_first_not_of(' '));
    if (text.starts_with('%')) {
        const auto eq = text.find(" = ");
        if (eq != std::string_view::npos) text = text.substr(eq + 3);
    }
    for (;;) {
        const auto word = text.substr(0, text.find(' '));
        if (word != "tail" && word != "musttail" && word != "notail") return std::string(word);
        text = text.substr(word.size() + 1);
    }
}
}  // namespace detail

// Adds the functions of one module's IR text that `seen` does not hold yet.
inline void add_module(std::istream& in, std::string_view prefix, Length& out, std::set<std::string>& seen) {
    struct Body { std::string symbol, dbg; std::size_t count; std::map<std::string, std::size_t> ops; std::set<std::string> callees; };
    std::vector<Body> bodies;
    std::map<std::string, std::string> subprogram_file, file_path;   // !N -> !F, !F -> path
    std::string line;
    Body* open = nullptr;
    while (std::getline(in, line)) {
        if (open) {
            if (line == "}") open = nullptr;
            else if (detail::instruction(line)) {
                ++open->count;
                const std::string op = detail::opcode(line);
                ++open->ops[op];
                if (op == "call" || op == "invoke")
                    if (const auto at = line.find(" @"); at != std::string::npos)
                        open->callees.insert(line.substr(at + 2, line.find('(', at) - at - 2));
            }
            continue;
        }
        if (line.starts_with("define ")) {
            const auto at = line.find(" @");
            const auto end = line.find('(', at);
            const auto dbg = line.rfind("!dbg !");
            bodies.push_back({line.substr(at + 2, end - at - 2), dbg == std::string::npos ? "" : line.substr(dbg + 5, line.find(' ', dbg + 5) - dbg - 5), 0, {}, {}});
            if (line.ends_with("{")) open = &bodies.back();
            continue;
        }
        if (line.starts_with("!") && line.find("DISubprogram(") != std::string::npos) {
            subprogram_file[line.substr(0, line.find(' '))] = std::string(detail::field(line, "file: "));
        } else if (line.starts_with("!") && line.find("!DIFile(") != std::string::npos) {
            const std::string dir(detail::field(line, "directory: ")), name(detail::field(line, "filename: "));
            file_path[line.substr(0, line.find(' '))] = name.starts_with('/') ? name : dir + "/" + name;
        }
    }
    for (const auto& b : bodies) {
        const auto sp = subprogram_file.find(b.dbg);
        if (sp == subprogram_file.end()) continue;
        const auto path = file_path.find(sp->second);
        if (path == file_path.end() || path->second.find(prefix) == std::string::npos) continue;
        if (!seen.insert(b.symbol).second) continue;
        ++out.functions;
        out.instructions += b.count;
        out.per_file[path->second] += b.count;
        out.per_function[b.symbol] = b.count;
        out.calls[b.symbol] = b.callees;
        for (const auto& [op, n] : b.ops) out.opcodes[op] += n;
    }
}

inline Length length_of(std::string_view text, std::string_view prefix) {
    Length out;
    std::set<std::string> seen;
    std::istringstream in{std::string(text)};
    add_module(in, prefix, out, seen);
    return out;
}

}  // namespace rsc::ir
