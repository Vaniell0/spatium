// SPDX-License-Identifier: BUSL-1.1
// One meaning derived twice inside a function, found in its IR: a length clamped before a buffer is filled with it,
// and the length as it was, unclamped, handed on with the same buffer -- to a hash, a lookup, a printer, which then
// read past what the buffer holds. The value the source read (a field of the disk, a header) and the value the buffer
// holds are two quantities under one name; this finds where they are mixed.
//
// Reads LLVM IR text in SSA form: `clang -O0 -Xclang -disable-O0-optnone -g -emit-llvm -S`, then `opt -passes=mem2reg`
// (locals out of memory, calls kept as calls). A clamp is a phi or a select of a value v and a bound b that some
// comparison in the function sets against each other, or llvm.umin / smin of the two; casts follow the value they
// cast. Only a clamp to a constant N counts, beside a buffer of N or N + 1 elements (an array the function allocates or
// indexes as [N x i8]): the clamp says what that buffer holds. A pointer is known by its base: a getelementptr follows
// the pointer it starts from. A call is reported when an argument is a value v that has such a clamp, passed as v,
// beside a pointer to that buffer, which another call of the function was given together with the clamp. A clamp to
// a bound that is not the buffer's size (a printer's precision) is another meaning and is not reported. Knows nothing
// of any library.
#pragma once

#include <cstddef>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rsc::ir_clamp {

struct Finding {
    std::string function;
    std::string callee;   // the call that is handed the unclamped value
    int line = 0;         // its source line, 0 without debug records
    std::string value;    // the unclamped value, as the IR names it
    std::string filled;   // a call handed the clamp with the same buffer
    int filled_line = 0;
};

namespace detail {

// the arguments of a call: the text inside the parentheses after @callee, split on the commas at depth 0
inline std::vector<std::string> arguments(std::string_view line, std::size_t open) {
    std::vector<std::string> out;
    int depth = 0;
    std::string cur;
    for (std::size_t i = open + 1; i < line.size(); ++i) {
        const char c = line[i];
        if (c == '(' || c == '[' || c == '{' || c == '<') ++depth;
        if (c == ')' || c == ']' || c == '}' || c == '>') {
            if (depth == 0) { out.push_back(cur); break; }
            --depth;
        }
        if (c == ',' && depth == 0) { out.push_back(cur); cur.clear(); continue; }
        cur += c;
    }
    return out;
}

// the last word of an argument: its value (`%88`, `255`)
inline std::string value_of(const std::string& arg) {
    const auto end = arg.find_last_not_of(' ');
    if (end == std::string::npos) return {};
    const auto start = arg.find_last_of(' ', end);
    return arg.substr(start == std::string::npos ? 0 : start + 1, end - (start == std::string::npos ? 0 : start + 1) + 1);
}

}  // namespace detail

inline std::vector<Finding> raw_after_clamp(std::string_view text) {
    static const std::regex def(R"(^define [^@]*@("[^"]+"|[\w.$]+)\()");
    static const std::regex assign(R"(^\s+(%[\w.]+) = (.*)$)");
    static const std::regex cast(R"(^(zext|sext|trunc|bitcast) \S+ (%[\w.]+) to )");
    static const std::regex gep(R"(^getelementptr (?:inbounds )?(?:nuw )?(?:nusw )?([^,]+), ptr (%[\w.]+))");
    static const std::regex array(R"(^\[(\d+) x i\d+\])");
    static const std::regex allocated(R"(^alloca (\[\d+ x i\d+\]))");
    static const std::regex icmp(R"(^icmp \w+ \S+ (%[\w.]+|-?\d+), (%[\w.]+|-?\d+))");
    static const std::regex phi2(R"(^phi \S+ \[ (%[\w.]+|-?\d+), %[\w.]+ \], \[ (%[\w.]+|-?\d+), %[\w.]+ \](?:,|$))");
    static const std::regex select(R"(^select i1 %[\w.]+, \S+ (%[\w.]+|-?\d+), \S+ (%[\w.]+|-?\d+))");
    static const std::regex minmax(R"(@llvm\.[us]min\.\w+\(\S+ (?:noundef )?(%[\w.]+|-?\d+), \S+ (?:noundef )?(%[\w.]+|-?\d+)\))");
    static const std::regex callee(R"(call [^@]*@("[^"]+"|[\w.$]+)\()");
    static const std::regex dbg(R"(!dbg !(\d+))");
    static const std::regex loc(R"(^!(\d+) = !DILocation\(line: (\d+))");

    // source lines of the debug records, read first: they follow the functions
    std::map<std::string, int> lines;
    {
        std::istringstream in{std::string(text)};
        std::smatch m;
        for (std::string l; std::getline(in, l);)
            if (l.size() > 1 && l[0] == '!' && std::regex_search(l, m, loc)) lines[m[1]] = std::stoi(m[2]);
    }
    const auto line_of = [&](const std::string& l) {
        std::smatch m;
        if (!std::regex_search(l, m, dbg)) return 0;
        const auto it = lines.find(m[1]);
        return it == lines.end() ? 0 : it->second;
    };

    struct Call { std::string callee; int line; std::vector<std::string> ptrs, ints; };
    std::vector<Finding> out;
    std::string fn;
    std::map<std::string, std::string> origin, base, clamp_of;   // clamp_of: a clamp -> the origin it clamps
    std::map<std::string, long> bound_of, size_of;              // a clamp's constant bound; a buffer base's elements
    std::set<std::pair<std::string, std::string>> compared;
    std::vector<std::pair<std::string, std::pair<std::string, std::string>>> candidates;   // clamp, (a, b)
    std::vector<Call> calls;
    const auto org = [&](const std::string& v) { auto it = origin.find(v); return it == origin.end() ? v : it->second; };
    const auto bas = [&](const std::string& v) { auto it = base.find(v); return it == base.end() ? v : it->second; };

    const auto finish = [&] {
        // a clamp is a candidate whose two sides some comparison sets against each other
        for (const auto& [c, ab] : candidates) {
            const auto a = org(ab.first), b = org(ab.second);
            if (a == b) continue;
            const bool ab_cmp = compared.count({a, b}) || compared.count({b, a});
            if (!ab_cmp) continue;
            // the clamped one is the side that is a value, the bound a constant
            if (a[0] == '%' && b[0] != '%') clamp_of[c] = a, bound_of[c] = std::stol(b);
            else if (b[0] == '%' && a[0] != '%') clamp_of[c] = b, bound_of[c] = std::stol(a);
        }
        const auto clamped = [&](const std::string& v) -> std::string {
            auto it = clamp_of.find(org(v));
            return it == clamp_of.end() ? std::string() : it->second;
        };
        // the buffer the clamp is to: one of N or N + 1 elements, N the bound
        const auto fits = [&](const std::string& p, const std::string& c) {
            const auto s = size_of.find(bas(p));
            const auto b = bound_of.find(org(c));
            return s != size_of.end() && b != bound_of.end() && (s->second == b->second || s->second == b->second + 1);
        };
        std::set<std::string> clamped_origins;
        for (const auto& [c, v] : clamp_of) clamped_origins.insert(v);
        // (buffer base, origin) -> the first call that filled or read that buffer with the clamp of origin
        std::map<std::pair<std::string, std::string>, const Call*> with_clamp;
        for (const auto& c : calls)
            for (const auto& i : c.ints)
                if (const auto v = clamped(i); !v.empty())
                    for (const auto& p : c.ptrs)
                        if (fits(p, i)) with_clamp.try_emplace({bas(p), v}, &c);
        for (const auto& c : calls)
            for (const auto& i : c.ints) {
                const auto v = org(i);
                if (!clamped(i).empty() || !clamped_origins.count(v)) continue;
                for (const auto& p : c.ptrs)
                    if (const auto it = with_clamp.find({bas(p), v}); it != with_clamp.end()) {
                        out.push_back({fn, c.callee, c.line, i, it->second->callee, it->second->line});
                        break;
                    }
            }
        origin.clear(), base.clear(), clamp_of.clear(), bound_of.clear(), size_of.clear(), compared.clear(), candidates.clear(), calls.clear();
    };

    std::istringstream in{std::string(text)};
    std::smatch m;
    bool inside = false;
    for (std::string l; std::getline(in, l);) {
        if (!inside) {
            if (std::regex_search(l, m, def)) {
                fn = m[1];
                if (fn.front() == '"') fn = fn.substr(1, fn.size() - 2);
                inside = true;
            }
            continue;
        }
        if (l == "}") { finish(); inside = false; continue; }
        std::string lhs, rhs;
        if (std::regex_search(l, m, assign)) lhs = m[1], rhs = m[2];
        else rhs = l.substr(l.find_first_not_of(' ') == std::string::npos ? 0 : l.find_first_not_of(' '));
        std::smatch r;
        if (!lhs.empty() && std::regex_search(rhs, r, cast)) origin[lhs] = org(r[2]), base[lhs] = bas(r[2]);
        else if (!lhs.empty() && std::regex_search(rhs, r, gep)) {
            base[lhs] = bas(r[2]);
            const std::string t = r[1];
            if (std::smatch a; std::regex_search(t, a, array)) size_of[bas(r[2])] = std::stol(a[1]);
        } else if (!lhs.empty() && std::regex_search(rhs, r, allocated)) {
            const std::string t = r[1];
            if (std::smatch a; std::regex_search(t, a, array)) size_of[lhs] = std::stol(a[1]);
        }
        else if (!lhs.empty() && std::regex_search(rhs, r, icmp)) compared.insert({org(r[1]), org(r[2])});
        else if (!lhs.empty() && std::regex_search(rhs, r, phi2)) candidates.push_back({lhs, {r[1], r[2]}});
        else if (!lhs.empty() && std::regex_search(rhs, r, select)) candidates.push_back({lhs, {r[1], r[2]}});
        else if (!lhs.empty() && std::regex_search(rhs, r, minmax)) {
            candidates.push_back({lhs, {r[1], r[2]}});
            compared.insert({org(r[1]), org(r[2])});   // the intrinsic is its own comparison
        }
        if (std::regex_search(rhs, r, callee) && rhs.find("@llvm.") == std::string::npos) {
            Call c{r[1], line_of(l), {}, {}};
            if (c.callee.front() == '"') c.callee = c.callee.substr(1, c.callee.size() - 2);
            const auto open = rhs.find('(', std::size_t(r.position(0) + r.length(0) - 1));
            for (const auto& a : detail::arguments(rhs, open)) {
                const auto v = detail::value_of(a);
                if (v.empty() || v[0] != '%') continue;
                const auto t = a.substr(a.find_first_not_of(' '));
                (t.rfind("ptr", 0) == 0 ? c.ptrs : c.ints).push_back(v);
            }
            calls.push_back(std::move(c));
        }
    }
    return out;
}

}  // namespace rsc::ir_clamp
