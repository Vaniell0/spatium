// The concepts of the library, read from its headers, as a header gen_graph compiles:
//
//   graph_concepts INCLUDE_DIR OUT.hpp
//
// Every `concept` declared under INCLUDE_DIR/spatium/ (vendor/ aside) becomes a row -- its id, its C++ name, its
// header, its arity, whether it takes one type -- and the concepts that take one type an entry of the X-macro
// RSC_GRAPH_UNARY, which gen_graph evaluates on every type. `refines` edges are parsed: `A<S>` among the terms of
// B's top-level conjunction (or B's parameter constrained `A S`) means B is built from A; `A<S> || C<S>` refines
// neither. The id is the bare name unless two concepts share it, then the namespace below spatium:: is kept. A one-type
// concept also lists the members it calls on its type's objects (`members`): what a type must declare to satisfy it.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

struct Concept {
    std::string name, ns, header, body, id, cpp;
    std::vector<std::string> params;
    bool unary = false;
};

bool word(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
bool space(char c) { return std::isspace(static_cast<unsigned char>(c)); }

std::string strip(const std::string& s) {
    std::size_t a = 0, b = s.size();
    while (a < b && space(s[a])) ++a;
    while (b > a && space(s[b - 1])) --b;
    return s.substr(a, b - a);
}

// comments out (a block comment keeps its line breaks), string literals emptied
std::string strip_source(const std::string& in) {
    std::string a;
    for (std::size_t i = 0; i < in.size();) {
        if (in.compare(i, 2, "/*") == 0) {
            const std::size_t e = in.find("*/", i + 2);
            if (e == std::string::npos) { a += in.substr(i); break; }
            a.append(std::count(in.begin() + i, in.begin() + e + 2, '\n'), '\n');
            i = e + 2;
        } else a += in[i++];
    }
    std::string b;
    for (std::size_t i = 0; i < a.size();) {
        if (a.compare(i, 2, "//") == 0) while (i < a.size() && a[i] != '\n') ++i;
        else b += a[i++];
    }
    std::string c;
    for (std::size_t i = 0; i < b.size();) {
        if (b[i] == '"') {
            std::size_t j = i + 1;
            while (j < b.size() && b[j] != '"' && b[j] != '\n') {
                if (b[j] == '\\' && (j + 1 >= b.size() || b[j + 1] == '\n')) break;   // a backslash escapes no line break
                j += b[j] == '\\' ? 2 : 1;
            }
            if (j < b.size() && b[j] == '"') { c += "\"\""; i = j + 1; continue; }
        }
        c += b[i++];
    }
    return c;
}

// just past the bracket that closes the one at `start`
std::size_t balanced(const std::string& t, std::size_t start, char open, char close) {
    int depth = 0;
    for (std::size_t i = start; i < t.size(); ++i) {
        if (t[i] == open) ++depth;
        else if (t[i] == close && --depth == 0) return i + 1;
    }
    throw std::runtime_error("unbalanced");
}

std::vector<std::string> split_top(const std::string& s) {
    std::vector<std::string> parts;
    std::string cur;
    int depth = 0;
    for (char ch : s) {
        if (std::string_view("<([{").find(ch) != std::string_view::npos) ++depth;
        else if (std::string_view(">)]}").find(ch) != std::string_view::npos) --depth;
        if (ch == ',' && depth == 0) { parts.push_back(cur); cur.clear(); }
        else cur += ch;
    }
    if (!strip(cur).empty()) parts.push_back(cur);
    for (auto& p : parts) p = strip(p);
    return parts;
}

// `namespace a::inline b {` at i: the names, and the index past the brace
std::optional<std::pair<std::string, std::size_t>> namespace_at(const std::string& t, std::size_t i) {
    if (t.compare(i, 9, "namespace") != 0 || (i > 0 && word(t[i - 1]))) return {};
    std::size_t j = i + 9;
    if (j >= t.size() || !space(t[j])) return {};
    while (j < t.size() && space(t[j])) ++j;
    std::string ns;
    for (;;) {
        if (t.compare(j, 6, "inline") == 0 && j + 6 < t.size() && space(t[j + 6])) {
            j += 6;
            while (j < t.size() && space(t[j])) ++j;
        }
        const std::size_t w = j;
        while (j < t.size() && word(t[j])) ++j;
        if (j == w) return {};
        ns += t.substr(w, j - w);
        std::size_t k = j;
        while (k < t.size() && space(t[k])) ++k;
        if (t.compare(k, 2, "::") != 0) { j = k; break; }
        ns += "::";
        j = k + 2;
        while (j < t.size() && space(t[j])) ++j;
    }
    if (j >= t.size() || t[j] != '{') return {};
    return std::pair{ns, j + 1};
}

// `concept Name =` at i: the name, and the index past the `=`
std::optional<std::pair<std::string, std::size_t>> concept_at(const std::string& t, std::size_t i) {
    if (t.compare(i, 7, "concept") != 0 || (i > 0 && word(t[i - 1]))) return {};
    std::size_t j = i + 7;
    if (j >= t.size() || !space(t[j])) return {};
    while (j < t.size() && space(t[j])) ++j;
    const std::size_t w = j;
    while (j < t.size() && word(t[j])) ++j;
    if (j == w) return {};
    std::string name = t.substr(w, j - w);
    while (j < t.size() && space(t[j])) ++j;
    if (j >= t.size() || t[j] != '=') return {};
    return std::pair{name, j + 1};
}

std::vector<Concept> parse_concepts(const fs::path& root) {
    std::vector<fs::path> paths;
    for (const auto& e : fs::recursive_directory_iterator(root))
        if (e.is_regular_file() && e.path().extension() == ".hpp") paths.push_back(e.path());
    std::ranges::sort(paths);   // by path element, as the script sorted them
    std::vector<Concept> found;
    std::set<std::string> keys;
    for (const auto& path : paths) {
        const std::string rel = fs::relative(path, root).generic_string();
        if (rel.starts_with("vendor/")) continue;
        std::ifstream in(path);
        std::stringstream ss;
        ss << in.rdbuf();
        const std::string text = strip_source(ss.str());
        std::vector<std::pair<bool, std::string>> stack;   // (is a namespace, its names)
        for (std::size_t i = 0; i < text.size();) {
            if (auto ns = namespace_at(text, i)) {
                stack.emplace_back(true, ns->first);
                i = ns->second;
            } else if (text[i] == '{') {
                stack.emplace_back(false, "");
                ++i;
            } else if (text[i] == '}') {
                if (!stack.empty()) stack.pop_back();
                ++i;
            } else if (auto c = concept_at(text, i)) {
                std::string ns;
                for (const auto& [is_ns, n] : stack)
                    if (is_ns) ns += (ns.empty() ? "" : "::") + n;
                const std::size_t head = text.rfind("template", i);
                const std::size_t lt = text.find('<', head);
                const std::size_t gt = balanced(text, lt, '<', '>');
                if (!strip(text.substr(gt, i - gt)).empty())
                    throw std::runtime_error(rel + ": concept " + c->first + ": something between the template header and the name");
                std::size_t end = c->second, k = end;
                for (int depth = 0; k < text.size() && !(text[k] == ';' && depth == 0); ++k)
                    depth += std::string_view("({[").find(text[k]) != std::string_view::npos   ? 1
                             : std::string_view(")}]").find(text[k]) != std::string_view::npos ? -1
                                                                                               : 0;
                if (keys.insert(ns + "::" + c->first).second)
                    found.push_back({c->first, ns, rel, text.substr(end, k - end), "", "", split_top(text.substr(lt + 1, gt - 1 - lt - 1)), false});
                i = c->second;
            } else ++i;
        }
    }
    return found;
}

// the identifier of a template parameter declaration, and the constraint if it is `Concept T`
std::pair<std::optional<std::string>, std::optional<std::string>> param_name(std::string decl) {
    decl = strip(decl.substr(0, decl.find('=')));
    static const std::regex re(R"(^(?:(?:class|typename)\s+)?(?:([\w:]+)\s+)?(\w+)$)");
    std::smatch m;
    if (!std::regex_match(decl, m, re)) return {};
    if (!m[1].matched || m[1] == "class" || m[1] == "typename") return {m[2].str(), std::nullopt};
    return {m[2].str(), m[1].str()};
}

// expr cut at the operator `op` that is not inside any bracket
std::vector<std::string> split_at(const std::string& expr, const std::string& op) {
    std::vector<std::string> parts;
    std::string cur;
    int depth = 0;
    for (std::size_t i = 0; i < expr.size();) {
        const char ch = expr[i];
        if (std::string_view("([{").find(ch) != std::string_view::npos) ++depth;
        else if (std::string_view(")]}").find(ch) != std::string_view::npos) --depth;
        if (depth == 0 && expr.compare(i, op.size(), op) == 0) {
            parts.push_back(cur);
            cur.clear();
            i += op.size();
            continue;
        }
        cur += ch;
        ++i;
    }
    parts.push_back(cur);
    for (auto& p : parts) p = strip(p);
    return parts;
}

std::string escaped(const std::string& s) { return std::regex_replace(s, std::regex(R"([.^$|()\[\]{}*+?\\])"), R"(\$&)"); }

// the concepts applied to `pname` that the expression requires: the terms of its top-level conjunction, through
// parentheses that hold no disjunction
std::vector<std::string> conjunct_refs(std::string expr, const std::string& pname) {
    expr = strip(expr);
    if (split_at(expr, "||") != std::vector{expr}) return {};
    const std::regex applied(R"(((?:\w+::)*)(\w+)\s*<\s*)" + escaped(pname) + R"(\s*(?:,[^;]*)?>)");
    const std::regex required(R"(\brequires\s+((?:\w+::)*)(\w+)\s*<\s*)" + escaped(pname) + R"(\s*(?:,[^;]*)?>\s*;)");
    std::vector<std::string> refs;
    for (const auto& term : split_at(expr, "&&")) {
        if (term.starts_with("(") && balanced(term, 0, '(', ')') == term.size()) {
            for (auto& r : conjunct_refs(term.substr(1, term.size() - 2), pname)) refs.push_back(r);
            continue;
        }
        std::smatch m;
        if (std::regex_match(term, m, applied)) {
            refs.push_back(m[2]);
            continue;
        }
        for (std::sregex_iterator it(term.begin(), term.end(), required), e; it != e; ++it) refs.push_back((*it)[2]);
    }
    return refs;
}

std::string last_segment(const std::string& s) {
    const auto k = s.rfind("::");
    return k == std::string::npos ? s : s.substr(k + 2);
}

std::set<std::pair<std::string, std::string>> concept_graph(std::vector<Concept>& concepts) {
    std::map<std::string, std::vector<std::size_t>> by_name;
    for (std::size_t i = 0; i < concepts.size(); ++i) by_name[concepts[i].name].push_back(i);
    for (auto& c : concepts) {
        const bool dup = by_name[c.name].size() > 1;
        const std::string short_ns = c.ns.starts_with("spatium::") ? c.ns.substr(9) : "";
        c.id = dup && !short_ns.empty() ? short_ns + "::" + c.name : c.name;
        c.cpp = c.ns + "::" + c.name;
        const std::string first = c.params.empty() ? "" : c.params[0];
        const bool starts_type = std::regex_search(first, std::regex(R"(^(class|typename)\b)"));
        const bool constrained = !first.empty() && param_name(first).second.has_value();
        const bool rest_default = std::all_of(c.params.begin() + std::min<std::size_t>(1, c.params.size()), c.params.end(),
                                              [](const std::string& p) { return p.find('=') != std::string::npos; });
        c.unary = !c.params.empty() && (starts_type || constrained) && rest_default;
    }
    // several of a name: the one in the same namespace, else the nearest enclosing, else the first
    auto resolve = [&](const std::string& name, const std::string& scope) -> const Concept* {
        const auto it = by_name.find(name);
        if (it == by_name.end()) return nullptr;
        const auto& cands = it->second;
        if (cands.size() == 1) return &concepts[cands[0]];
        for (auto k : cands)
            if (concepts[k].ns == scope) return &concepts[k];
        std::vector<std::string> parts{""};
        for (std::size_t i = 0; i < scope.size();)
            if (scope.compare(i, 2, "::") == 0) parts.emplace_back(), i += 2;
            else parts.back() += scope[i++];
        while (!parts.empty()) {
            parts.pop_back();
            std::string s;
            for (std::size_t i = 0; i < parts.size(); ++i) s += (i ? "::" : "") + parts[i];
            for (auto k : cands)
                if (concepts[k].ns == s) return &concepts[k];
        }
        return &concepts[cands[0]];
    };
    std::set<std::pair<std::string, std::string>> refines;
    for (const auto& c : concepts) {
        if (c.params.empty()) continue;
        const auto [pname, constraint] = param_name(c.params[0]);
        if (!pname) continue;
        if (constraint)
            if (const Concept* t = resolve(last_segment(*constraint), c.ns); t && t != &c) refines.emplace(c.id, t->id);
        for (const auto& name : conjunct_refs(c.body, *pname))
            if (const Concept* t = resolve(name, c.ns); t && t != &c) refines.emplace(c.id, t->id);
    }
    return refines;
}

std::string quoted(const std::string& s) { return "\"" + s + "\""; }

// The members a one-type concept calls on its type's objects: every `v.name(` in its body where v is declared there as
// an object of the parameter (`const S& space` -> `space.distance(p, q)` is distance). What a type must declare itself
// to satisfy the concept, as against what it can be asked through an access point.
std::string members_of(const Concept& c) {
    if (!c.unary || c.params.empty()) return "";
    const auto [pname, constraint] = param_name(c.params[0]);
    if (!pname) return "";
    const std::regex declared("(?:const\\s+)?" + escaped(*pname) + R"(\s*&\s*(\w+))");
    std::set<std::string> objects, members;
    for (auto it = std::sregex_iterator(c.body.begin(), c.body.end(), declared); it != std::sregex_iterator(); ++it)
        objects.insert((*it)[1]);
    for (const auto& o : objects) {
        const std::regex call("\\b" + escaped(o) + R"(\s*\.\s*(\w+)\s*\()");
        for (auto it = std::sregex_iterator(c.body.begin(), c.body.end(), call); it != std::sregex_iterator(); ++it)
            members.insert((*it)[1]);
    }
    std::string out;
    for (const auto& m : members) out += (out.empty() ? "" : " ") + m;
    return out;
}

}  // namespace

int main(int argc, char** argv) try {
    if (argc != 3) {
        std::fprintf(stderr, "usage: graph_concepts INCLUDE_DIR OUT.hpp\n");
        return 2;
    }
    auto concepts = parse_concepts(fs::path(argv[1]) / "spatium");
    const auto refines = concept_graph(concepts);
    std::ranges::stable_sort(concepts, {}, &Concept::id);
    std::set<std::string> headers;
    for (const auto& c : concepts)
        if (c.unary) headers.insert(c.header);
    std::ostringstream o;
    o << "#pragma once\n// Generated by graph_concepts from include/spatium/ -- do not edit.\n";
    o << "#include <spatium/core/precision.hpp>\n";
    for (const auto& h : headers) o << "#include <spatium/" << h << ">\n";
    o << "\n#define RSC_GRAPH_UNARY(C)";
    for (const auto& c : concepts)
        if (c.unary) o << " \\\n    C(" << quoted(c.id) << ", " << c.cpp << ")";
    o << "\n\nnamespace rsc_graph {\nstruct ConceptRow { const char *id, *cpp, *header; int arity; bool unary; const char* members; };\n"
      << "inline constexpr ConceptRow concept_rows[] = {\n";
    for (const auto& c : concepts)
        o << "    {" << quoted(c.id) << ", " << quoted(c.cpp) << ", " << quoted(c.header) << ", " << c.params.size() << ", "
          << (c.unary ? "true" : "false") << ", " << quoted(members_of(c)) << "},\n";
    o << "};\nstruct RefineRow { const char *from, *to; };\ninline constexpr RefineRow refine_rows[] = {\n";
    for (const auto& [a, b] : refines) o << "    {" << quoted(a) << ", " << quoted(b) << "},\n";
    o << "};\n}  // namespace rsc_graph\n";
    // written only when it changes, so the facts are not compiled again for nothing
    std::ifstream old(argv[2]);
    std::stringstream was;
    was << old.rdbuf();
    if (was.str() != o.str()) std::ofstream(argv[2]) << o.str();
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "graph_concepts: %s\n", e.what());
    return 2;
}
