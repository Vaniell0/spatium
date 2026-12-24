// SPDX-License-Identifier: BUSL-1.1
// The code -> law map, the half every project shares: the call graph of a -O0 IR with debug information, and what a
// change of lines reaches through it. No inlining at -O0, so a call in the text is a call in the program. The
// project's half is the table that says which function carries which operation of its signature (as rsc-sqlite's
// law_map.py reads the FuncDef rows); rsc/spatium/rsc_laws.cpp derives its own from the IR's names.
//
//   CallGraph g = CallGraph::read(ir_text);
//   g.file_of(name), g.lines_of(name): where a function is defined, the lines its body names
//   g.closure(roots): every function reached from the roots by calls
//   g.reaching(targets): every function from which a target is reached
//   g.hit(files -> lines): the functions whose body names a changed line of their own file
//
// A function's address taken counts as a call (over-approximating calls through pointers); a line the preprocessor
// wrote into a function from another file counts as that function's (over-approximating reach, the safe side).
#pragma once

#include <cctype>
#include <cstdlib>
#include <cxxabi.h>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace rsc::law_map {

namespace detail {

inline bool demangled_into(const std::string& mangled, std::string& out) {
    int status = 0;
    char* d = abi::__cxa_demangle(mangled.c_str(), nullptr, nullptr, &status);
    if (status != 0 || d == nullptr) return false;
    out = d;
    std::free(d);
    return true;
}

// A complete function spelling: it ends with `)`, once the cv- and ref-qualifiers are taken off (`... const`,
// `... noexcept`).
inline bool complete_function(std::string s) {
    for (bool cut = true; cut;) {
        cut = false;
        for (const char* tail : {" const", " volatile", " &&", " &", " noexcept"}) {
            const std::string t = tail;
            if (s.size() > t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0) {
                s.resize(s.size() - t.size());
                cut = true;
            }
        }
    }
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return !s.empty() && s.back() == ')';
}

}  // namespace detail

// A symbol's name as the compiler prints it; the symbol itself when it is not mangled. Two names of one type are equal
// only demangled: the mangled spelling of a compound type depends on the substitutions its enclosing symbol has already
// made (`laws::Impl<connectivity::Prod<S2, H2>>` spells `connectivity` as `S1_`, a `typeid(...).name()` of the same type
// as `S_`), so a type's own mangled name is not a substring of the symbol's.
//
// A constrained function is mangled with its `requires` clause after the parameter list (`Q...E`), and GCC's demangler
// refuses that whole symbol where LLVM's reads it: measured on tests/test_connectivity.cpp's IR (2026-12-16), 2371 of
// 16437 names, and the constrained members of a template are the case that matters -- `ProductSpace<...>::log_map` is
// one. The clause is cut and the rest demangled when what comes back is a complete function spelling; 1171 of the 2371
// are recovered this way. What is left (an `auto` template parameter, `Tk`, and a template parameter object, `Q_`) is
// read as the mangled name: the type it names is spelled by other symbols of the same instantiation.
inline std::string demangled(const std::string& name) {
    std::string out;
    if (detail::demangled_into(name, out)) return out;
    if (!name.empty() && name.back() == 'E')
        for (std::size_t at = name.find('Q'); at != std::string::npos; at = name.find('Q', at + 1))
            if (detail::demangled_into(name.substr(0, at), out) && detail::complete_function(out)) return out;
    return name;
}

struct Function {
    std::string name;             // the IR's symbol (mangled when the source was C++)
    std::string file;             // directory/filename of its definition, "" when the IR has no debug line for it
    int line = 0;                 // where it is defined
    std::set<int> lines;          // every line its body names
    std::set<std::string> calls;  // the symbols its body names, defined ones only
};

class CallGraph {
public:
    std::map<std::string, Function> fns;

    // Reads `-O0 -g -S -emit-llvm` text. Two passes over it: the defines, then the metadata that names their files.
    static CallGraph read(std::istream& in) {
        CallGraph g;
        std::ostringstream all;
        all << in.rdbuf();
        const std::string text = all.str();
        std::map<std::string, std::string> dbg_of;          // symbol -> the !dbg label of its define
        std::map<std::string, std::set<std::string>> raw;   // symbol -> every symbol its body names
        std::string cur;
        std::istringstream lines(text);
        for (std::string l; std::getline(lines, l);) {
            if (l.rfind("define ", 0) == 0) {
                const auto a = l.find('@'), b = l.find('(', a);
                if (a == std::string::npos || b == std::string::npos) continue;
                cur = l.substr(a + 1, b - a - 1);
                g.fns[cur].name = cur;
                if (const auto d = l.find("!dbg !"); d != std::string::npos) dbg_of[cur] = label(l, d + 6);
                continue;
            }
            if (cur.empty()) continue;
            if (l.rfind("}", 0) == 0) { cur.clear(); continue; }
            for (std::size_t at = 0; (at = l.find('@', at)) != std::string::npos;) {
                std::size_t e = at + 1;
                while (e < l.size() && (std::isalnum(static_cast<unsigned char>(l[e])) || l[e] == '_' || l[e] == '.' || l[e] == '$')) ++e;
                if (e > at + 1) raw[cur].insert(l.substr(at + 1, e - at - 1));
                at = e;
            }
        }
        std::map<std::string, std::pair<std::string, int>> where;   // !dbg label -> (file label, line)
        std::map<std::string, std::string> files;                    // file label -> path
        for (std::size_t at = 0; (at = text.find("!DIFile(filename: ", at)) != std::string::npos;) {
            const std::size_t eq = text.rfind('\n', at) + 2, sp = text.find(' ', eq);   // the label at the entry's start: "!23886 = ..."
            const std::string key = text.substr(eq, sp - eq);
            files[key] = join(field(text, at, "filename: "), field(text, at, "directory: "));
            at += 18;
        }
        for (std::size_t at = 0; (at = text.find("!DISubprogram(", at)) != std::string::npos;) {
            const std::size_t eq = text.rfind('\n', at) + 2, sp = text.find(' ', eq);   // the label at the entry's start: "!23886 = ..."
            const std::string key = text.substr(eq, sp - eq);
            const std::string file = label(text, text.find("file: !", at) + 7);
            where[key] = {file, number(text, at, "line: ")};
            at += 14;
        }
        // The lines a function's body names: an instruction's !dbg is a DILocation, whose scope is the function's
        // DISubprogram through lexical blocks and file scopes. Every location is resolved to its subprogram, once.
        std::map<std::string, std::pair<int, std::string>> location;   // !dbg label -> (line, scope label)
        std::map<std::string, std::string> parent;                     // a scope's label -> the scope it is in
        for (std::size_t at = 0; (at = text.find("\n!", at)) != std::string::npos;) {
            const std::size_t eq = at + 2, sp = text.find(' ', eq), eol = text.find('\n', eq);
            const std::string key = text.substr(eq, sp - eq), entry = text.substr(eq, eol - eq);
            if (entry.find("!DILocation(") != std::string::npos) location[key] = {number(entry, 0, "line: "), label(entry, entry.find("scope: !") + 8)};
            else if (entry.find("scope: !") != std::string::npos) parent[key] = label(entry, entry.find("scope: !") + 8);
            at = eol;
        }
        std::map<std::string, std::set<int>> lines_of;   // a subprogram's label -> the lines its locations name
        for (const auto& [loc, ls] : location) {
            std::string scope = ls.second;
            for (int hops = 0; hops < 64 && !scope.empty() && !where.count(scope) && parent.count(scope); ++hops) scope = parent[scope];
            if (where.count(scope)) lines_of[scope].insert(ls.first);
        }
        for (auto& [name, f] : g.fns) {
            for (const auto& r : raw[name]) if (g.fns.count(r)) f.calls.insert(r);
            const auto d = dbg_of.find(name);
            if (d == dbg_of.end()) continue;
            const auto w = where.find(d->second);
            if (w == where.end()) continue;
            const auto fl = files.find(w->second.first);
            f.file = fl == files.end() ? w->second.first : fl->second;
            f.line = w->second.second;
            if (const auto ls = lines_of.find(d->second); ls != lines_of.end()) f.lines = ls->second;
        }
        return g;
    }

    // Every function reached from the roots by calls, the roots among them.
    std::set<std::string> closure(const std::set<std::string>& roots) const {
        std::set<std::string> seen;
        std::vector<std::string> todo(roots.begin(), roots.end());
        while (!todo.empty()) {
            const std::string f = todo.back();
            todo.pop_back();
            if (!seen.insert(f).second) continue;
            const auto it = fns.find(f);
            if (it != fns.end()) todo.insert(todo.end(), it->second.calls.begin(), it->second.calls.end());
        }
        return seen;
    }

    // Every function from which one of the targets is reached, the targets among them.
    std::set<std::string> reaching(const std::set<std::string>& targets) const {
        std::map<std::string, std::set<std::string>> callers;
        for (const auto& [name, f] : fns)
            for (const auto& c : f.calls) callers[c].insert(name);
        std::set<std::string> seen;
        std::vector<std::string> todo(targets.begin(), targets.end());
        while (!todo.empty()) {
            const std::string f = todo.back();
            todo.pop_back();
            if (!seen.insert(f).second) continue;
            const auto it = callers.find(f);
            if (it != callers.end()) todo.insert(todo.end(), it->second.begin(), it->second.end());
        }
        return seen;
    }

    // The functions whose file ends with one of the changed files and whose body names one of its changed lines.
    // A path ends with a file when it is that file or ends with "/" + it.
    std::set<std::string> hit(const std::map<std::string, std::set<int>>& changed) const {
        std::set<std::string> out;
        for (const auto& [name, f] : fns)
            for (const auto& [file, lines] : changed) {
                if (!ends_with(f.file, file)) continue;
                for (int l : lines)
                    if (f.lines.count(l)) { out.insert(name); break; }
            }
        return out;
    }

    // The functions defined under a path (their file contains it).
    std::set<std::string> under(const std::string& path) const {
        std::set<std::string> out;
        for (const auto& [name, f] : fns)
            if (!path.empty() && f.file.find(path) != std::string::npos) out.insert(name);
        return out;
    }

private:
    static std::string label(const std::string& l, std::size_t at) {
        std::size_t e = at + 1;
        while (e < l.size() && std::isdigit(static_cast<unsigned char>(l[e]))) ++e;
        return l.substr(at, e - at);
    }
    // The quoted value of `key` after `at`, "" when the key is not there before the next metadata entry.
    static std::string field(const std::string& t, std::size_t at, const char* key) {
        const std::size_t k = t.find(key, at);
        if (k == std::string::npos) return {};
        const std::size_t end = t.find("\n!", k);
        if (end != std::string::npos && end < k) return {};
        std::size_t q = k + std::string(key).size();
        if (q >= t.size() || t[q] != '"') return {};
        const std::size_t e = t.find('"', q + 1);
        return t.substr(q + 1, e - q - 1);
    }
    static int number(const std::string& t, std::size_t at, const char* key) {
        const std::size_t k = t.find(key, at);
        if (k == std::string::npos) return 0;
        int n = 0;
        for (std::size_t e = k + std::string(key).size(); e < t.size() && std::isdigit(static_cast<unsigned char>(t[e])); ++e) n = n * 10 + (t[e] - '0');
        return n;
    }
    static std::string join(const std::string& filename, const std::string& directory) {
        if (filename.empty() || filename[0] == '/' || directory.empty()) return filename;
        return directory + "/" + filename;
    }
    static bool ends_with(const std::string& path, const std::string& file) {
        if (file.empty()) return false;
        if (path.size() < file.size()) return false;
        const std::size_t at = path.size() - file.size();
        return path.compare(at, file.size(), file) == 0 && (at == 0 || path[at - 1] == '/');
    }
};

}  // namespace rsc::law_map
