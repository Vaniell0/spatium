// The spaces a build instantiates, read off the -O0 IR's names: the library's half of "a space is what the build
// makes". Nothing here knows the list of spaces; what it knows is the space protocol -- the operations whose name only
// a space can carry -- and it reports every type the IR instantiated one of them on.
//
//   auto spaces = rsc::space_map::spaces_of(symbols);   // symbols: the IR's function names, mangled
//   spaces["spatium::Sphere<2ul, double>"].ops          // {"log_map", "metric_at", ...}
//
// Why an anchor at all: the IR holds functions, not types, so a type is visible only as an instantiated template
// argument or as the class a member belongs to. A space is named in three places, and each is read here:
//   member   TYPE::op(...)               the class before the operation
//   generic  spatium::spaces::op<T>(...) the first template argument
//   ADL      spatium::spaces::op(T, ...) the first parameter's type
// `exp_map` alone is not enough -- a scalar has an exponential too -- so a type is counted as a space only when a
// space-only operation was instantiated on it; `exp_map` is kept beside the others.
//
// Traps this reader was written against, each found by measuring (2026-12-16, tests/test_connectivity.cpp, 154 MB of
// IR): `std::distance` answers to the name `distance`, so a member candidate must not be a namespace of the standard
// library; a demangled type is spelled `> >` in one symbol and `>>` in another, so types compare canonical; a foreign
// space adapted by ADL (`third_party::Cyl`) is named by no `spatium::` prefix and is still a space.
#pragma once

#include <rsc/core/law_map.hpp>   // demangled()

#include <cctype>
#include <map>
#include <set>
#include <string>
#include <string_view>

namespace rsc::space_map {

// The names a space's protocol gives: members of the space (exp_map, log_map, metric_at, project, normal, distance)
// and the generic algorithms built on them (geodesic, midpoint, frechet_mean, verify_exp_log).
inline const std::set<std::string>& protocol() {
    static const std::set<std::string> names{"exp_map", "log_map", "metric_at", "project", "normal", "distance",
                                             "geodesic", "midpoint", "frechet_mean", "verify_exp_log"};
    return names;
}

// Every protocol name but `exp_map`: an exponential is a scalar's operation too (algebra's Dual has one), so a type
// with only `exp_map` is reported and not counted as a space.
inline const std::set<std::string>& space_only() {
    static const std::set<std::string> names{"log_map", "metric_at", "project", "normal", "distance", "geodesic",
                                             "midpoint", "frechet_mean", "verify_exp_log"};
    return names;
}

// The namespace whose free functions are the space layer's (`spaces::exp_map(T, ...)`, `spaces::geodesic<T>`).
inline const std::string& space_namespace() {
    static const std::string ns = "spatium::spaces";
    return ns;
}

// Namespaces whose functions are named like the protocol's and are not: `std::distance` is the language's.
inline bool foreign_namespace(std::string_view qualifier) {
    for (const std::string_view ns : {"std", "boost", "__gnu_cxx", "spatium::algebra", "spatium::core"})
        if (qualifier == ns || qualifier.starts_with(std::string(ns) + "::")) return true;
    return false;
}

// One spelling of a demangled type: no space before `>` or `,`, none after `,` or `<`, and `> >` as `>>`, so that the
// same type named in two symbols (a member's class and a template argument) compares equal.
inline std::string canonical(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    for (std::size_t i = 0; i < in.size(); ++i) {
        const char c = in[i];
        if (c == ' ') {
            if (!out.empty() && (out.back() == '>' || out.back() == ',' || out.back() == '<')) continue;
            std::size_t j = i;
            while (j < in.size() && in[j] == ' ') ++j;
            if (j < in.size() && (in[j] == '>' || in[j] == ',')) { i = j - 1; continue; }
        }
        out.push_back(c);
    }
    return out;
}

struct Space {
    std::string type;            // as the IR spells it, canonical: `spatium::Sphere<2ul, double>`
    std::set<std::string> ops;   // the protocol operations instantiated on it
    bool is_space() const {      // a space-only operation was instantiated on it
        for (const auto& o : ops)
            if (space_only().count(o)) return true;
        return false;
    }
};

namespace detail {

inline bool identifier_start(const std::string& s, std::size_t at) {
    return std::isalpha(static_cast<unsigned char>(s[at])) || s[at] == '_';
}

inline std::string identifier(const std::string& s, std::size_t at, std::size_t& after) {
    std::size_t e = at;
    while (e < s.size() && (std::isalnum(static_cast<unsigned char>(s[e])) || s[e] == '_')) ++e;
    after = e;
    return s.substr(at, e - at);
}

// The qualified type ending at `end`: walks back over balanced template arguments, identifiers and `::`. A space is
// part of the type only inside its template arguments, so at the top level it ends the walk -- otherwise the return
// type of a free function (`...point_type spatium::spaces::geodesic<T>`) is read as part of the qualifier.
inline std::string type_before(const std::string& s, std::size_t end) {
    std::size_t i = end;
    int depth = 0;
    while (i > 0) {
        const char c = s[i - 1];
        if (c == '>') ++depth;
        else if (c == '<') --depth;
        else if (depth == 0 && !(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == ':')) break;
        --i;
    }
    return canonical(s.substr(i, end - i));
}

// The argument list of the bracket that opens at `at`, without its brackets; `after` is what follows it.
inline std::string arguments(const std::string& s, std::size_t at, std::size_t& after, char open = '<', char close = '>') {
    int depth = 0;
    for (std::size_t k = at; k < s.size(); ++k) {
        if (s[k] == open) ++depth;
        else if (s[k] == close && --depth == 0) { after = k + 1; return s.substr(at + 1, k - at - 1); }
    }
    after = s.size();
    return {};
}

// The first argument of a list, cut at a top-level comma.
inline std::string first_argument(const std::string& args) {
    int depth = 0;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i] == '<') ++depth;
        else if (args[i] == '>') --depth;
        else if (args[i] == ',' && depth == 0) return canonical(args.substr(0, i));
    }
    return canonical(args);
}

// The type of a parameter: `const X&` -> `X`, `X*` -> `X`, a reference to a reference as spelled.
inline std::string parameter_type(std::string p) {
    for (;;) {
        const std::size_t b = p.find_first_not_of(' ');
        if (b == std::string::npos) return {};
        p = p.substr(b);
        if (p.starts_with("const ")) { p = p.substr(6); continue; }
        break;
    }
    while (!p.empty() && (p.back() == '&' || p.back() == '*' || p.back() == ' ')) p.pop_back();
    return canonical(p);
}

// A namespace is `spatium::spaces` or ends with it: a project's own wrapper (`x::spatium::spaces`) still counts.
inline bool in_space_namespace(const std::string& qualifier) {
    return qualifier == space_namespace() || qualifier.ends_with("::" + space_namespace());
}

}  // namespace detail

// Every type the symbols instantiated a protocol operation on, with the operations it carries.
inline std::map<std::string, Space> spaces_of(const std::set<std::string>& symbols) {
    std::map<std::string, Space> out;
    const auto& ops = protocol();
    const auto add = [&out](const std::string& type, const std::string& op) {
        if (type.empty() || type.find("::") == std::string::npos) return;
        out[type].type = type;
        out[type].ops.insert(op);
    };
    for (const auto& symbol : symbols) {
        const std::string name = rsc::law_map::demangled(symbol);
        if (name.find('(') == std::string::npos) continue;
        for (std::size_t at = 0; at + 2 < name.size(); ++at) {
            if (name[at] != ':' || name[at + 1] != ':') continue;
            if (!detail::identifier_start(name, at + 2)) continue;
            std::size_t after = 0;
            const std::string op = detail::identifier(name, at + 2, after);
            if (!ops.count(op)) continue;
            const std::string qualifier = detail::type_before(name, at);
            if (after < name.size() && name[after] == '<') {   // a generic algorithm: its first argument is the space
                if (!detail::in_space_namespace(qualifier)) continue;
                std::size_t past = 0;
                const std::string args = detail::arguments(name, after, past);
                add(detail::first_argument(args), op);
                continue;
            }
            if (after >= name.size() || name[after] != '(') continue;
            if (qualifier.empty()) continue;
            if (detail::in_space_namespace(qualifier)) {   // ADL: the space is the first parameter
                std::size_t past = 0;
                const std::string params = detail::arguments(name, after, past, '(', ')');
                add(detail::parameter_type(detail::first_argument(params)), op);
                continue;
            }
            if (foreign_namespace(qualifier)) continue;    // `std::distance` is the language's, not a space's
            add(qualifier, op);                           // a member: the class before the operation
        }
    }
    return out;
}

}  // namespace rsc::space_map
