// The types of the library's graph (gen_graph.cpp) and what is compiled about each: which concepts it satisfies,
// which quantities it provides as a member or by ADL, and, for a group, its own operations. The facts are COMPILED,
// not parsed: every unary concept of the headers (graph_concepts.cpp, RSC_GRAPH_UNARY) evaluated on every type, a
// false a false, nothing compiled to be expected to fail. The four kinds of type are four translation units
// (gen_graph_facts_<kind>.cpp), so a build compiles them side by side.
#pragma once

#include "graph_concepts.hpp"

#include <spatium/algebra/calculus.hpp>
#include <spatium/algebra/dual.hpp>
#include <spatium/algebra/groups/se3.hpp>
#include <spatium/algebra/groups/so3.hpp>
#include <spatium/core/access.hpp>
#include <spatium/core/verify.hpp>
#include <spatium/discrete/finite_set.hpp>
#include <spatium/geometry/geometry.hpp>
#include <spatium/spaces/euclidean.hpp>
#include <spatium/spaces/hyperbolic.hpp>
#include <spatium/spaces/lie_group.hpp>
#include <spatium/spaces/minkowski.hpp>
#include <spatium/spaces/product.hpp>
#include <spatium/spaces/sphere.hpp>

#include "probes.hpp"

#include <array>
#include <cstdlib>
#include <cxxabi.h>
#include <map>
#include <string>
#include <string_view>
#include <type_traits>

#if !SPATIUM_HAS_BOOST_MULTIPRECISION
#error "gen_graph needs Real50: configure with SPATIUM_BOOST=ON"
#endif

namespace rsc_probe {
// The poison pills of core/access.hpp: an unqualified call finds a user's overload by ADL and nothing else.
void exp_map() = delete;
void log_map() = delete;
void metric_at() = delete;
void distance() = delete;
void project() = delete;
void normal() = delete;

template<class S> concept IsSpace = requires {
    typename spatium::spaces::point_t<S>;
    typename spatium::spaces::tangent_t<S>;
    typename spatium::spaces::scalar_t<S>;
};
template<class S> using P = spatium::spaces::point_t<S>;
template<class S> using V = spatium::spaces::tangent_t<S>;
template<class S> using T = spatium::spaces::scalar_t<S>;

template<class G> concept IsGroup = requires { typename G::ElementType; typename G::AlgebraType; };
template<class G> concept GroupCompose = IsGroup<G> && requires(const G& g, const typename G::ElementType& a) { g.compose(a, a); };
template<class G> concept GroupInverse = IsGroup<G> && requires(const G& g, const typename G::ElementType& a) { g.inverse(a); };
template<class G> concept GroupExp = IsGroup<G> && requires(const G& g, const typename G::AlgebraType& v) { g.exp(v); };
template<class G> concept GroupLog = IsGroup<G> && requires(const G& g, const typename G::ElementType& a) { g.log(a); };

template<class S> concept MemExp = IsSpace<S> && requires(const S& s, const P<S>& p, const V<S>& v, T<S> t) { s.exp_map(p, v, t); };
template<class S> concept AdlExp = IsSpace<S> && requires(const S& s, const P<S>& p, const V<S>& v, T<S> t) { exp_map(s, p, v, t); };
template<class S> concept MemLog = IsSpace<S> && requires(const S& s, const P<S>& p, const P<S>& q) { s.log_map(p, q); };
template<class S> concept AdlLog = IsSpace<S> && requires(const S& s, const P<S>& p, const P<S>& q) { log_map(s, p, q); };
template<class S> concept MemMetric = IsSpace<S> && requires(const S& s, const P<S>& p, const V<S>& u, const V<S>& v) { s.metric_at(p, u, v); };
template<class S> concept AdlMetric = IsSpace<S> && requires(const S& s, const P<S>& p, const V<S>& u, const V<S>& v) { metric_at(s, p, u, v); };
template<class S> concept MemProject = IsSpace<S> && requires(const S& s, const P<S>& p) { s.project(p); };
template<class S> concept AdlProject = IsSpace<S> && requires(const S& s, const P<S>& p) { project(s, p); };
template<class S> concept MemNormal = IsSpace<S> && requires(const S& s, const P<S>& p) { s.normal(p); };
template<class S> concept AdlNormal = IsSpace<S> && requires(const S& s, const P<S>& p) { normal(s, p); };
template<class S> concept MemDistance = IsSpace<S> && requires(const S& s, const P<S>& p, const P<S>& q) { s.distance(p, q); };
template<class S> concept AdlDistance = IsSpace<S> && requires(const S& s, const P<S>& p, const P<S>& q) { distance(s, p, q); };
}  // namespace rsc_probe

// ── The types ────────────────────────────────────────────────────
// The spaces of the connectivity matrix: M(id, cell, C++ spelling). A spelling is checked against the cell's own
// `make<double>()` by a static_assert, so the table cannot lie about it; a type with no short spelling has none.
#define RSC_GRAPH_MATRIX(M) \
    M("Euclidean<3>", E3, spatium::Euclidean<3>) \
    M("Sphere<2>", S2, spatium::Sphere<2>) \
    M("Hyperbolic<2>", H2, spatium::Hyperbolic<2>) \
    M("S2xE1", S2xE1, spatium::ProductSpace<spatium::Sphere<2>, spatium::Euclidean<1>>) \
    M("SPD<2>", SPDLogE, spatium::SPD<2>) \
    M("SPDAffineInvariant<2>", SPDAff, spatium::SPDAffineInvariant<2>) \
    M("TorusChart", TorusChart, spatium::ParametricSurface<double>) \
    M("SphereLevelSet", SphereLevelSet, spatium::ImplicitSurface<double>) \
    M("CylinderADL", CylinderADL, third_party::Cyl<double>) \
    M("S2xH2", S2xH2, ) \
    M("H2xE3", H2xE3, ) \
    M("S2xS2", S2xS2, ) \
    M("SPDLogExS2", SPDLogExS2, ) \
    M("SPDAffxS2", SPDAffxS2, ) \
    M("CylxE3", CylxE3, ) \
    M("S2Derived", S2Derived, ) \
    M("H2Derived", H2Derived, ) \
    M("H2DerivedxS2", H2DerivedxS2, ) \
    M("Euclidean<1>", E1, spatium::Euclidean<1>) \
    M("Euclidean<4>", E4, spatium::Euclidean<4>) \
    M("Euclidean<8>", E8, spatium::Euclidean<8>) \
    M("Sphere<1>", S1, spatium::Sphere<1>) \
    M("Sphere<3>", S3, spatium::Sphere<3>) \
    M("Sphere<4>", S4, spatium::Sphere<4>) \
    M("Sphere<7>", S7, spatium::Sphere<7>) \
    M("Hyperbolic<1>", H1, spatium::Hyperbolic<1>) \
    M("Hyperbolic<4>", H4, spatium::Hyperbolic<4>) \
    M("Hyperbolic<8>", H8, spatium::Hyperbolic<8>) \
    M("TorusTyped", TorusTyped, ) \
    M("SphereLevelSetTyped", SphereLevelSetTyped, )

// The factors of the products of the matrix, by cell, checked against the type: F(product, first, second).
#define RSC_GRAPH_FACTORS(F) \
    F(S2xE1, S2, E1) F(S2xH2, S2, H2) F(H2xE3, H2, E3) F(S2xS2, S2, S2) F(SPDLogExS2, SPDLogE, S2) \
    F(SPDAffxS2, SPDAff, S2) F(CylxE3, CylinderADL, E3) F(H2DerivedxS2, H2Derived, S2)

// The types that are not cells of the matrix: O(id, C++ type).
#define RSC_GRAPH_OTHER(O) \
    O("Minkowski<4>", spatium::Minkowski<4>) \
    O("Line<3>", spatium::geometry::Line<3>) \
    O("Ray<3>", spatium::geometry::Ray<3>) \
    O("Segment<3>", spatium::geometry::Segment<3>) \
    O("Hyperplane<3>", spatium::geometry::Hyperplane<3>) \
    O("Triangle<3>", spatium::geometry::Triangle<3>) \
    O("Polygon<3>", spatium::geometry::Polygon<3>) \
    O("Circle<3>", spatium::geometry::Circle<3>) \
    O("Disk<3>", spatium::geometry::Disk<3>) \
    O("Box<3>", spatium::geometry::Box<3>) \
    O("Simplex<3,2>", spatium::geometry::Simplex<3, 2>) \
    O("Quadric<double>", spatium::geometry::Quadric<double>) \
    O("SO3", spatium::algebra::SO3<>) \
    O("SE3", spatium::algebra::SE3<>) \
    O("LieGroupManifold<SO3>", spatium::LieGroupManifold<spatium::algebra::SO3<>>) \
    O("LieGroupManifold<SE3>", spatium::LieGroupManifold<spatium::algebra::SE3<>>) \
    O("FiniteSet<int>", spatium::discrete::FiniteSet<int>)

// A Lie group manifold from its group, checked against the type: G(manifold id, group id, group C++ type).
#define RSC_GRAPH_GROUPS(G) \
    G("LieGroupManifold<SO3>", "SO3", spatium::algebra::SO3<>) \
    G("LieGroupManifold<SE3>", "SE3", spatium::algebra::SE3<>)

// The scalars: S(id, C++ type).
#define RSC_GRAPH_SCALARS(S) S("double", double) S("float", float) S("Real50", spatium::Real50) S("Dual<double>", spatium::Dual<double>)

// The scalars a matrix space is lifted to: L(suffix, C++ type, the scalar node).
#define RSC_GRAPH_LIFTS(L) L("Real50", spatium::Real50, "Real50") L("Dual", spatium::Dual<double>, "Dual<double>")

namespace rsc_graph {

constexpr bool among(std::string_view x, std::initializer_list<std::string_view> set) {
    for (auto s : set)
        if (s == x) return true;
    return false;
}

// What the matrix ran (tests/connectivity/gen_connectivity.cpp): a dimension is a property of a space, so the families at other
// dimensions run over a native, a reference and a derivative-carrying scalar; the typed surfaces are held against
// long double instead of Real50. Checked against the cells of tests/connectivity/expected.hpp by gen_graph.
constexpr bool ran(std::string_view cell, std::string_view scalar) {
    if (among(cell, {"E1", "E4", "E8", "S1", "S3", "S4", "S7", "H1", "H4", "H8"})) return among(scalar, {"double", "Real50", "Dual"});
    if (among(cell, {"TorusTyped", "SphereLevelSetTyped"})) return among(scalar, {"double", "float", "long double", "Dual"});
    return true;
}

// A space is lifted to a scalar where the matrix ran it there, and not where running it costs minutes. The three
// derived spaces over Real50 are the matrix's heavy set (expected.hpp's CONNECTIVITY_CELLS_HEAVY: a shooting of
// geodesic flows, one to ten minutes a cell). The two erased surfaces are excluded for the finder: measured
// 2026-12-16, with TorusChart@Real50 and SphereLevelSet@Real50 as nodes, `rsc_find --all` took 14 min 5 s against 8 s
// without them -- the lift edges make the finder run every route over Real50, and each call integrates a geodesic
// flow. The build does instantiate both (their cells are not heavy: the matrix grades them L3 over Real50), so their
// absence is a cost the graph records, not a fact about the build. A product is lifted only with its factors, or its
// components edges would name nodes that are not there.
constexpr bool lifted_alone(std::string_view cell, std::string_view suffix) {
    if (suffix == "Real50")
        return !among(cell, {"S2Derived", "H2Derived", "H2DerivedxS2", "TorusChart", "SphereLevelSet"}) && ran(cell, "Real50");
    return ran(cell, "Dual");
}

struct Factors { std::string_view product, first, second; };
inline constexpr Factors factor_rows[] = {
#define RSC_F(p, a, b) {#p, #a, #b},
    RSC_GRAPH_FACTORS(RSC_F)
#undef RSC_F
};

constexpr bool lifted(std::string_view cell, std::string_view suffix) {
    for (const auto& f : factor_rows)
        if (f.product == cell) return lifted_alone(cell, suffix) && lifted_alone(f.first, suffix) && lifted_alone(f.second, suffix);
    return lifted_alone(cell, suffix);
}

// ── The facts ────────────────────────────────────────────────────

inline constexpr std::size_t unary_count = 0
#define RSC_COUNT(id, ...) +1
    RSC_GRAPH_UNARY(RSC_COUNT)
#undef RSC_COUNT
    ;
inline constexpr const char* unary_ids[] = {
#define RSC_ID(id, ...) id,
    RSC_GRAPH_UNARY(RSC_ID)
#undef RSC_ID
};

// the quantities a type provides itself, and a group's own operations
inline constexpr std::array<const char*, 6> provided{"exp_map", "log_map", "metric", "project", "normal", "distance"};
inline constexpr std::array<const char*, 4> group_ops{"compose", "inverse", "lie_exp", "lie_log"};

struct Facts {
    std::array<bool, unary_count> sat{};
    std::array<bool, 6> member{}, adl{};   // by `provided`
    std::array<bool, 4> group{};           // by `group_ops`
    std::string spelled;                   // the type as the compiler prints it, the form the build's IR can be compared to
};

// A type's name as the compiler prints it: `typeid(T)` through the same demangler the IR's symbols go through, so that
// a node of the graph and a type of the build are one string (`spatium::Sphere<2ul, double>`).
template<class T>
std::string spelled() {
    int status = 0;
    char* d = abi::__cxa_demangle(typeid(T).name(), nullptr, nullptr, &status);
    std::string out = status == 0 && d ? d : typeid(T).name();
    std::free(d);
    return out;
}

template<class Self> Facts facts_of() {
    using namespace rsc_probe;
    Facts f;
    std::size_t k = 0;
#define RSC_SAT(id, ...) f.sat[k++] = __VA_ARGS__<Self>;
    RSC_GRAPH_UNARY(RSC_SAT)
#undef RSC_SAT
    f.member = {MemExp<Self>, MemLog<Self>, MemMetric<Self>, MemProject<Self>, MemNormal<Self>, MemDistance<Self>};
    f.adl = {AdlExp<Self>, AdlLog<Self>, AdlMetric<Self>, AdlProject<Self>, AdlNormal<Self>, AdlDistance<Self>};
    f.group = {GroupCompose<Self>, GroupInverse<Self>, GroupExp<Self>, GroupLog<Self>};
    f.spelled = spelled<Self>();
    return f;
}

using FactsById = std::map<std::string, Facts>;
void facts_matrix(FactsById&);
void facts_other(FactsById&);
void facts_real50(FactsById&);
void facts_dual(FactsById&);

}  // namespace rsc_graph
