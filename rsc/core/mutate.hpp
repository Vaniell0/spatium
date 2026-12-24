// SPDX-License-Identifier: BUSL-1.1
// Mutants of chosen lines of a source file, made on its text: one small change a mutant -- a comparison turned
// (< and <=, > and >=, == and !=), a logical connective swapped (&& and ||), a binary arithmetic operator swapped (+ and
// -, * and /), an integer literal moved by one (and 1 to 0), a floating literal doubled (and 0 to 1). What a change is worth to its
// tests is how many mutants of the lines it wrote they kill: a test that executes a line and kills none of its mutants
// does not check that line. Comments, string and character literals (raw ones across lines) and the angle brackets of
// template argument lists are never touched; a mutant that still does not compile is the caller's to count as
// stillborn. Knows nothing of a library.
//
//   auto ms = rsc::mutate::of_lines(text, {12, 13});   // each with its line, column, what it replaced and the new text
#pragma once

#include <cctype>
#include <cstddef>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

namespace rsc::mutate {

struct Mutant {
    int line = 0;           // 1-based
    std::size_t col = 0;    // 0-based, in the line
    std::string from, to;   // the token replaced and its replacement
    std::string text;       // the whole file with the one change
};

namespace detail {

inline bool ident(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// The column ranges of a line that are code: not in a comment or a string or character literal. `block` carries an
// open /* */ comment from line to line, `raw` the closing `)delim"` of an open raw string (a shader's source, say).
inline std::vector<bool> code_mask(const std::string& l, bool& block, std::string& raw) {
    std::vector<bool> code(l.size(), false);
    for (std::size_t i = 0; i < l.size();) {
        if (!raw.empty()) {
            const auto e = l.find(raw, i);
            if (e == std::string::npos) return code;
            i = e + raw.size(), raw.clear();
            continue;
        }
        if (block) {
            const auto e = l.find("*/", i);
            if (e == std::string::npos) return code;
            block = false, i = e + 2;
            continue;
        }
        if (l.compare(i, 2, "//") == 0) return code;
        if (l.compare(i, 2, "/*") == 0) { block = true, i += 2; continue; }
        if (l[i] == '"' && i > 0 && l[i - 1] == 'R' && (i == 1 || !ident(l[i - 2]) || l[i - 2] == '8' || l[i - 2] == 'u' ||
                                                         l[i - 2] == 'U' || l[i - 2] == 'L')) {
            const auto open = l.find('(', i);
            if (open == std::string::npos) return code;
            raw = ")" + l.substr(i + 1, open - i - 1) + "\"";
            i = open + 1;
            continue;
        }
        if (l[i] == '"' || l[i] == '\'') {
            const char q = l[i];
            for (++i; i < l.size() && l[i] != q; ++i)
                if (l[i] == '\\') ++i;
            ++i;
            continue;
        }
        code[i++] = true;
    }
    return code;
}

// The columns of a line's template argument lists' angle brackets: a `<` written right after a name with a matching
// `>` on the line, everything between them a type or a constant -- names, numbers, `::`, `,`, `*`, `&`, spaces, and
// nested lists. `static_cast<int>(k)` and `Matrix<T, M, N>` are not comparisons; `k < K` (spaced, as comparisons are
// written here) is not taken for one, nor `a<b && c>d`, whose `&&` no type holds.
inline std::set<std::size_t> template_brackets(const std::string& l, const std::vector<bool>& code) {
    std::set<std::size_t> out;
    for (std::size_t i = 1; i < l.size(); ++i) {
        if (l[i] != '<' || !code[i] || !ident(l[i - 1]) || (i + 1 < l.size() && (l[i + 1] == '<' || l[i + 1] == '='))) continue;
        int depth = 0;
        std::vector<std::size_t> seen;
        for (std::size_t j = i; j < l.size() && code[j]; ++j) {
            const char c = l[j];
            if (c == '<') ++depth, seen.push_back(j);
            else if (c == '>') {
                seen.push_back(j);
                if (--depth == 0) { out.insert(seen.begin(), seen.end()); break; }
            } else if (c == '&' && j + 1 < l.size() && l[j + 1] == '&') break;
            else if (!(ident(c) || c == ':' || c == ',' || c == '*' || c == '&' || c == ' ' || c == '.')) break;
        }
    }
    return out;
}

}  // namespace detail

inline std::vector<Mutant> of_lines(const std::string& text, const std::set<int>& lines) {
    std::vector<Mutant> out;
    std::vector<std::size_t> starts{0};
    for (std::size_t i = 0; i < text.size(); ++i)
        if (text[i] == '\n') starts.push_back(i + 1);
    bool block = false;
    std::string raw;
    for (int n = 1; n <= int(starts.size()); ++n) {
        const std::size_t b = starts[std::size_t(n - 1)];
        const std::size_t e = n < int(starts.size()) ? starts[std::size_t(n)] - 1 : text.size();
        const std::string l = text.substr(b, e - b);
        const auto code = detail::code_mask(l, block, raw);
        const auto brackets = detail::template_brackets(l, code);
        const auto first = l.find_first_not_of(" \t");
        if (!lines.count(n) || first == std::string::npos || l[first] == '#') continue;   // not asked, blank, or a directive
        const auto add = [&](std::size_t at, std::size_t len, const std::string& to) {
            Mutant m{n, at, l.substr(at, len), to, text};
            m.text.replace(b + at, len, to);
            out.push_back(std::move(m));
        };
        // the last significant character before a column: an operand ends there when it is a name, a number, ) or ]
        const auto operand_before = [&](std::size_t at) {
            for (std::size_t k = at; k-- > 0;)
                if (code[k] && !std::isspace(static_cast<unsigned char>(l[k]))) return detail::ident(l[k]) || l[k] == ')' || l[k] == ']';
            return false;
        };
        static const char* swaps[][2] = {{"<=", "<"}, {">=", ">"}, {"==", "!="}, {"!=", "=="}, {"&&", "||"}, {"||", "&&"}};
        static const char* skip[] = {"<<=", ">>=", "->*", "<<", ">>", "->", "++", "--", "+=", "-=", "*=", "/=", "::", "<=>"};
        for (std::size_t i = 0; i < l.size();) {
            if (!code[i]) { ++i; continue; }
            if (std::isdigit(static_cast<unsigned char>(l[i])) && (i == 0 || !detail::ident(l[i - 1]))) {   // a literal
                std::size_t j = i;
                while (j < l.size() && (detail::ident(l[j]) || l[j] == '.' || l[j] == '\'' ||
                                        ((l[j] == '+' || l[j] == '-') && (l[j - 1] == 'e' || l[j - 1] == 'E'))))
                    ++j;
                const std::string lit = l.substr(i, j - i);
                const bool hex = lit.size() > 1 && (lit[1] == 'x' || lit[1] == 'X');
                const bool floating = !hex && lit.find_first_of(".eE") != std::string::npos;
                std::size_t digits = 0;
                while (digits < lit.size() && (std::isdigit(static_cast<unsigned char>(lit[digits])) || lit[digits] == '.' ||
                                               lit[digits] == 'e' || lit[digits] == 'E' ||
                                               ((lit[digits] == '+' || lit[digits] == '-') && digits && (lit[digits - 1] == 'e' || lit[digits - 1] == 'E'))))
                    ++digits;
                const std::string suffix = lit.substr(digits);
                if (!hex && lit.find('\'') == std::string::npos) {
                    if (floating) {
                        char buf[64];
                        std::snprintf(buf, sizeof buf, "%.17g", std::stod(lit.substr(0, digits)) == 0 ? 1.0 : 2 * std::stod(lit.substr(0, digits)));
                        std::string v = buf;
                        if (v.find_first_of(".eE") == std::string::npos) v += ".0";
                        add(i, j - i, v + suffix);
                    } else if (digits == lit.size() || suffix.find_first_not_of("uUlLzZ") == std::string::npos) {
                        const unsigned long long v = std::stoull(lit.substr(0, digits));
                        add(i, j - i, std::to_string(v == 1 ? 0 : v + 1) + suffix);
                    }
                }
                i = j;
                continue;
            }
            if (detail::ident(l[i])) {
                while (i < l.size() && detail::ident(l[i])) ++i;
                continue;
            }
            bool skipped = false;
            for (const char* s : skip)
                if (l.compare(i, std::char_traits<char>::length(s), s) == 0) { i += std::char_traits<char>::length(s), skipped = true; break; }
            if (skipped) continue;
            bool swapped = false;
            for (const auto& s : swaps)
                if (l.compare(i, 2, s[0]) == 0) { add(i, 2, s[1]), i += 2, swapped = true; break; }
            if (swapped) continue;
            const char c = l[i];
            if ((c == '<' || c == '>') && operand_before(i) && !brackets.count(i)) add(i, 1, c == '<' ? "<=" : ">=");
            else if ((c == '+' || c == '-' || c == '*' || c == '/') && operand_before(i))
                add(i, 1, c == '+' ? "-" : c == '-' ? "+" : c == '*' ? "/" : "*");
            ++i;
        }
    }
    return out;
}

}  // namespace rsc::mutate
