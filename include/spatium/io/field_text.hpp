#pragma once

#include <spatium/_export_macro.hpp>
#ifndef SPATIUM_BUILDING_MODULE
#  include <spatium/io/field.hpp>
#  include <spatium/io/field_parse.hpp>
#  include <algorithm>
#  include <array>
#  include <cctype>
#  include <cmath>
#  include <cstdint>
#  include <format>
#  include <limits>
#  include <numbers>
#  include <string>
#  include <string_view>
#  include <vector>
#endif

SPATIUM_EXPORT namespace spatium::io::build {

// ── A field as text, and as LaTeX ─────────────────────────────────
//
// What a person reads of a field: its ops written out in the usual notation, the inputs under
// names the caller gives (u and v by default), a symbol under its own name, a constant in the
// shortest digits that read back to the same double. A synthesised answer is a field, and this
// is how it is read in code (`to_text`) and on a page (`to_latex`, which a page renders as it
// is). Both are one walk over the ops the root reads; they differ only in how each op is
// spelled. Parentheses go where precedence needs them and nowhere else, so u / (v * 2) keeps
// its parentheses and u + v * 2 has none; the text is read back by `parse` (field_parse.hpp)
// left to right, so in it u + (v + 1) keeps them too, while LaTeX, read as mathematics, drops them. The text is the field as built, not simplified, with
// one exception that changes no value: a factor of exactly 1 is left out, since x * 1 is x to the
// last bit for every x. A product of an op with itself is written as a power (x^2, x^3: the same op read
// again, which `parse` reads back into the same products). A field with an opaque leaf has no text and says why.

namespace detail {

enum class TextStyle { Plain, Latex };

// How tightly an expression binds, for deciding parentheses: a sum, a product, a power, then an
// atom (a name, a number, a call). A negative number binds like a sum, so x * (-2) keeps its
// parentheses.
enum class Binding { Sum = 1, Product = 2, Power = 3, Atom = 4 };

struct Spelled {
    std::string text;
    Binding binds = Binding::Atom;
    bool one = false;        // the constant 1 exactly, which a product leaves out
    bool negative = false;   // a negative constant, or in LaTeX a term led by a minus: a sum writes it as a subtraction
    bool fraction = false;   // a LaTeX \frac, which a power's base puts in parentheses
    bool minus = false;      // in text, -a: the reader binds it tighter than a product, so a product's left factor needs no parentheses
    // a product of one op with itself, k times, multiplied left to right: written base^k
    std::uint32_t base = std::numeric_limits<std::uint32_t>::max();
    int power = 1;
};

inline std::string grouped(const Spelled& e, Binding need, TextStyle style) {
    if (e.binds >= need) return e.text;
    return style == TextStyle::Latex ? "\\left(" + e.text + "\\right)" : "(" + e.text + ")";
}

inline std::string number_text(double x, TextStyle style) {
    // the double nearest pi is written as its name, which parse reads back to the same bits
    if (std::abs(x) == std::numbers::pi) {
        const char* name = style == TextStyle::Plain ? "pi" : "\\pi";
        return std::signbit(x) ? std::string("-") + name : std::string(name);
    }
    if (style == TextStyle::Plain) return std::format("{}", x);
    if (std::isnan(x)) return "\\mathrm{NaN}";
    if (std::isinf(x)) return x > 0 ? "\\infty" : "-\\infty";
    // on a page a double shows at most 15 digits, the ones it holds of a decimal it was given or
    // computed: 1.4142135623730951 as 1.4142135623731, 0.30000000000000004 as 0.3; -0 as 0
    if (x == 0) return "0";
    std::string s = std::format("{:.15g}", x);
    const auto e = s.find('e');
    if (e == std::string::npos) return s;
    // 1.8e-05 is 1.8 * 10^{-5}: no '+', no leading zeros, and no mantissa of exactly 1
    std::string exponent = s.substr(e + 1);
    std::string sign;
    if (!exponent.empty() && (exponent[0] == '+' || exponent[0] == '-')) {
        if (exponent[0] == '-') sign = "-";
        exponent.erase(0, 1);
    }
    exponent.erase(0, std::min(exponent.find_first_not_of('0'), exponent.size() - 1));
    const std::string mantissa = s.substr(0, e);
    const std::string power = std::format("10^{{{}{}}}", sign, exponent);
    if (mantissa == "1") return power;
    if (mantissa == "-1") return "-" + power;
    return std::format("{} \\cdot {}", mantissa, power);
}

// A name in LaTeX: a Greek letter by its command, one letter as it is, a longer name upright,
// and what follows the first '_' as a subscript (r_0 is r with subscript 0).
inline std::string name_latex(std::string_view name) {
    static constexpr std::array<std::string_view, 30> greek{
        "alpha", "beta", "gamma", "delta", "epsilon", "zeta", "eta", "theta", "iota", "kappa",
        "lambda", "mu", "nu", "xi", "pi", "rho", "sigma", "tau", "upsilon", "phi", "chi", "psi",
        "omega", "Gamma", "Delta", "Theta", "Lambda", "Sigma", "Phi", "Omega"};
    const auto bar = name.find('_');
    const std::string_view stem = name.substr(0, bar);
    std::string out;
    if (std::ranges::find(greek, stem) != greek.end()) out = std::format("\\{}", stem);
    else if (stem.size() == 1) out = std::string(stem);
    else out = std::format("\\mathrm{{{}}}", stem);
    if (bar != std::string_view::npos) out += std::format("_{{{}}}", name.substr(bar + 1));
    return out;
}

inline bool juxtaposes(const Spelled& left, std::string_view right) {
    const bool number = !left.text.empty() && !left.negative &&
                        left.text.find_first_not_of("0123456789.") == std::string::npos;
    if (!(number || left.fraction) || right.empty()) return false;
    if (right.starts_with("\\frac") || right.starts_with("\\left[")) return false;
    const char c = right.front();
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '\\';
}

inline Spelled spell_op(const FieldOp<double>& n, const std::vector<Spelled>& at, const std::string& u,
                        const std::string& v, TextStyle style) {
    const bool tex = style == TextStyle::Latex;
    // The text is read back by `parse`, left to right, so a + (b + c) keeps its parentheses there:
    // floating-point addition does not reassociate. A page reads LaTeX as mathematics, where it does.
    const Binding right_of_sum = tex ? Binding::Sum : Binding::Product;
    const Binding right_of_product = tex ? Binding::Product : Binding::Power;
    const auto arg = [&](std::uint32_t i) -> const Spelled& { return at[i]; };
    const auto call = [&](std::string_view plain, std::string_view latex, const std::string& inside) {
        return tex ? std::format("{}\\left({}\\right)", latex, inside) : std::format("{}({})", plain, inside);
    };
    // a function of the language, as its row of the table writes it: name(a, b) in text, its LaTeX on a page
    if (const Function* fn = function_of_op(n.op)) {
        const std::string a = arg(n.a).text, b = fn->arity > 1 ? arg(n.b).text : std::string();
        if (tex) return {std::vformat(fn->latex, std::make_format_args(a, b))};
        return {std::string(fn->name) + "(" + a + (fn->arity > 1 ? ", " + b : std::string()) + ")"};
    }
    switch (n.op) {
        case Op::Const: {
            const Binding b = std::signbit(n.value) ? Binding::Sum : Binding::Atom;
            return {number_text(n.value, style), b, n.value == 1.0, std::signbit(n.value) && !std::isnan(n.value)};
        }
        case Op::U:      return {tex ? name_latex(u) : u};
        case Op::V:      return {tex ? name_latex(v) : v};
        case Op::Symbol: return {tex ? name_latex(n.name) : n.name};
        case Op::MatVec: {
            const std::string row = n.k == kMatVecRow ? std::string("\\mathrm{id}") : std::to_string(n.k);
            return {tex ? std::format("W_{{{}}}\\cdot {}", row, name_latex(n.name)) : std::format("W[{}].{}", row, n.name)};
        }
        case Op::At:   return {tex ? std::format("{}_{{\\mathrm{{id}}}}", name_latex(n.name)) : std::format("{}[id]", n.name)};
        case Op::Pick: return {tex ? std::string("p_{\\mathrm{id}}") : std::string("p[id]")};
        case Op::Kernel: return {n.kernel ? n.kernel->name : std::string("kernel")};
        case Op::Sum:  return {n.name2.empty() ? std::format("\\sum_{{}} {}", n.name) : std::format("\\sum_{{}} ({} - \\bar{{}})^2", n.name, n.name)};
        case Op::Add: {
            // a + (-c) is a - c to the last bit, and reads as one
            const auto& b = arg(n.b);
            if (b.negative) return {arg(n.a).text + " - " + b.text.substr(1), Binding::Sum};
            return {arg(n.a).text + " + " + grouped(b, right_of_sum, style), Binding::Sum};
        }
        case Op::Sub:
            return {arg(n.a).text + " - " + grouped(arg(n.b), Binding::Product, style), Binding::Sum};
        case Op::Mul: {
            if (arg(n.a).one) return arg(n.b);
            if (arg(n.b).one) return arg(n.a);
            // x * x is one op read twice in the pool, and x * x * x the same op once more on the
            // right: written x^2 and x^3, which parse reads back into the same products. A square
            // of a square stays (x^2)^2, since x^4 would be read as x * x * x * x, another order.
            const std::uint32_t base = n.a == n.b ? n.a : (arg(n.a).base == n.b ? n.b : arg(n.a).base);
            if (n.a == n.b || arg(n.a).base == n.b) {
                const int k = n.a == n.b ? 2 : arg(n.a).power + 1;
                const Spelled& b = arg(base);
                // a fraction, or a base that has a superscript of its own (x^{1}, a coordinate), is put in
                // parentheses in LaTeX, where x^{1}^{2} is not a formula
                const bool raised = tex && (b.fraction || b.text.find('^') != std::string::npos);
                const std::string under = raised ? "\\left(" + b.text + "\\right)" : grouped(b, Binding::Atom, style);
                Spelled out{tex ? std::format("{}^{{{}}}", under, k) : std::format("{}^{}", under, k), Binding::Power};
                out.base = base;
                out.power = k;
                return out;
            }
            // on a page -1 * a is -a, as the reader took it from what was typed; a sum writes
            // b + (-a) as b - a, and a product puts no parentheses around a negative left factor
            if (tex && arg(n.a).negative && arg(n.a).text == "-1") {
                Spelled out{"-" + grouped(arg(n.b), Binding::Product, style), Binding::Sum};
                out.negative = true;
                return out;
            }
            // in text too: -a, which `parse` reads back as the same -1 * a; a power or an atom
            // follows the minus bare and anything looser in parentheses, as the reader binds it.
            // Not a number, which after a minus would be read as one negative number instead
            if (!tex && arg(n.a).negative && arg(n.a).text == "-1" &&
                !(arg(n.b).text.size() && std::isdigit(static_cast<unsigned char>(arg(n.b).text.front()))))
            {
                Spelled out{"-" + grouped(arg(n.b), Binding::Power, style), Binding::Sum};
                out.minus = true;
                return out;
            }
            const std::string right = grouped(arg(n.b), right_of_product, style);
            // on a page a number or a fraction before a name is written next to it, 2x and \frac{1}{6} p,
            // as a person writes them; two numbers, a number in powers of ten, and a fraction or an
            // Iverson bracket on the right keep the dot
            if (tex && juxtaposes(arg(n.a), right)) return {arg(n.a).text + (arg(n.a).fraction ? " " : "") + right, Binding::Product};
            if (tex && arg(n.a).negative) {
                // a product that starts with a minus is negative as a whole: a sum subtracts it
                // and a factor or a base puts it in parentheses, as a negative number
                Spelled out{arg(n.a).text + " \\cdot " + right, Binding::Sum};
                out.negative = true;
                return out;
            }
            const std::string left = !tex && arg(n.a).minus ? arg(n.a).text : grouped(arg(n.a), Binding::Product, style);
            return {left + (tex ? " \\cdot " : " * ") + right, Binding::Product};
        }
        case Op::Div:
            if (tex) {
                // a minus that leads the top or the bottom stands in front of the fraction, once
                const Spelled &top = arg(n.a), &bottom = arg(n.b);
                const bool up = top.negative && top.text.starts_with('-'), down = bottom.negative && bottom.text.starts_with('-');
                Spelled out{std::format("{}\\frac{{{}}}{{{}}}", up != down ? "-" : "", up ? top.text.substr(1) : top.text,
                                        down ? bottom.text.substr(1) : bottom.text)};
                if (up != down) out.binds = Binding::Sum, out.negative = true;
                out.fraction = true;
                return out;
            }
            return {grouped(arg(n.a), Binding::Product, style) + " / " + grouped(arg(n.b), Binding::Power, style),
                    Binding::Product};
        case Op::Min: case Op::Max: case Op::Sin: case Op::Cos: case Op::Log: case Op::Exp: case Op::Sqrt: case Op::Abs:
        case Op::Less: break;   // the table's, above
        case Op::Pow: {
            // a^b; in text an exponent that is a whole number from 1 to 64 keeps its parentheses,
            // since x^2 bare is read back as the product x * x, another op
            const Spelled& b = arg(n.b);
            const bool whole = !b.text.empty() && b.text.find_first_not_of("0123456789") == std::string::npos &&
                               b.text.size() <= 2 && std::stoi(b.text) >= 1 && std::stoi(b.text) <= 64;
            if (tex) {
                const Spelled& a = arg(n.a);
                const bool raised = a.fraction || a.text.find('^') != std::string::npos || a.binds != Binding::Atom;
                Spelled out{std::format("{}^{{{}}}", raised ? "\\left(" + a.text + "\\right)" : a.text, b.text), Binding::Power};
                return out;
            }
            return {grouped(arg(n.a), Binding::Atom, style) + "^" + (whole ? "(" + b.text + ")" : grouped(b, Binding::Atom, style)),
                    Binding::Power};
        }
        case Op::Noise:
            return {call("noise", "\\operatorname{noise}",
                         arg(n.a).text + ", " + arg(n.b).text + ", " + arg(n.c).text)};
        case Op::Gather:
            return {tex ? std::format("\\operatorname{{gather}}_{{{}}}\\left({}\\right)", n.k, arg(n.a).text)
                        : std::format("gather[{}]({})", n.k, arg(n.a).text)};
        case Op::Coord:  return {tex ? std::format("x^{{{}}}", n.k) : std::format("x[{}]", n.k)};
        case Op::Origin: return {tex ? std::format("o_{{{}}}", n.k) : std::format("origin[{}]", n.k)};
        case Op::Point:  return {tex ? std::format("p_{{{}}}", n.k) : std::format("point[{}]", n.k)};
        case Op::Hash:   return {tex ? std::format("h_{{{}}}", n.k) : std::format("hash[{}]", n.k)};
        case Op::Id:     return {tex ? std::string("\\mathrm{id}") : std::string("id")};
        case Op::Net: {
            // its weights are data and are not written; its inputs and its width are
            const std::size_t F = Field<double>::net_inputs(n.weights->size(), n.k);
            std::string inside = arg(n.a).text;
            if (F > 1) inside += ", " + arg(n.b).text;
            if (F > 2) inside += ", " + arg(n.c).text;
            return {tex ? std::format("\\operatorname{{net}}_{{{}}}\\left({}\\right)", n.k, inside)
                        : std::format("net[{}]({})", n.k, inside)};
        }
        case Op::Opaque: break;   // refused before the walk
    }
    return {"?"};
}

inline Result<std::string> spell(const Field<double>& whole, const std::string& u, const std::string& v,
                                 TextStyle style) {
    const Field<double> f = whole.reachable_from_root();
    std::vector<Spelled> at(f.size());
    for (std::size_t i = 0; i < f.size(); ++i) {
        const auto& n = f.op(i);
        if (n.op == Op::Opaque)
            return std::unexpected(Error(ErrorCode::InvalidArgument,
                std::format("to_text: op {} is Opaque -- a closure has no notation", i)));
        at[i] = spell_op(n, at, u, v, style);
    }
    return at.back().text;
}

} // namespace detail

inline Result<std::string> to_text(const Field<double>& f, std::string u = "u", std::string v = "v") {
    return detail::spell(f, u, v, detail::TextStyle::Plain);
}

inline Result<std::string> to_latex(const Field<double>& f, std::string u = "u", std::string v = "v") {
    return detail::spell(f, u, v, detail::TextStyle::Latex);
}

} // namespace spatium::io::build
