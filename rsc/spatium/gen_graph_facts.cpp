// The facts of one kind of type (gen_graph.hpp), RSC_FACTS_KIND: 0 the matrix's spaces, 1 the other types and the
// scalars, 2 the matrix's spaces over Real50, 3 over Dual. The tables' checks are static_asserts here.
#include "gen_graph.hpp"

namespace rsc_graph {

namespace {
// the matrix's space of `Cell` over `Scalar`; only what a branch keeps is instantiated
template<class Cell, class Scalar> Facts lift_facts() { return facts_of<decltype(Cell::template make<Scalar>())>(); }
}  // namespace

#if RSC_FACTS_KIND == 0
void facts_matrix(FactsById& out) {
#define RSC_M(ID, CELL, ...) \
    __VA_OPT__(static_assert(std::is_same_v<decltype(connectivity::CELL::make<double>()), __VA_ARGS__>, \
                             "the type table disagrees with the matrix cell");) \
    out[ID] = facts_of<decltype(connectivity::CELL::make<double>())>();
    RSC_GRAPH_MATRIX(RSC_M)
#undef RSC_M
#define RSC_F(p, a, b) \
    static_assert(std::is_same_v<std::remove_cvref_t<decltype(std::declval<decltype(connectivity::p::make<double>())&>().space1)>, \
                                 std::remove_cvref_t<decltype(connectivity::a::make<double>())>>, "the factor table disagrees with the type"); \
    static_assert(std::is_same_v<std::remove_cvref_t<decltype(std::declval<decltype(connectivity::p::make<double>())&>().space2)>, \
                                 std::remove_cvref_t<decltype(connectivity::b::make<double>())>>, "the factor table disagrees with the type");
    RSC_GRAPH_FACTORS(RSC_F)
#undef RSC_F
}
#elif RSC_FACTS_KIND == 1
void facts_other(FactsById& out) {
#define RSC_O(ID, ...) out[ID] = facts_of<__VA_ARGS__>();
    RSC_GRAPH_OTHER(RSC_O)
    RSC_GRAPH_SCALARS(RSC_O)
#undef RSC_O
#define RSC_G(manifold, group_id, ...) \
    static_assert(std::is_same_v<std::remove_cvref_t<decltype(std::declval<spatium::LieGroupManifold<__VA_ARGS__>&>().group)>, __VA_ARGS__>, \
                  "the group table disagrees with the type");
    RSC_GRAPH_GROUPS(RSC_G)
#undef RSC_G
}
#else
#if RSC_FACTS_KIND == 2
#define RSC_SUFFIX "Real50"
#define RSC_SCALAR spatium::Real50
void facts_real50(FactsById& out) {
#else
#define RSC_SUFFIX "Dual"
#define RSC_SCALAR spatium::Dual<double>
void facts_dual(FactsById& out) {
#endif
#define RSC_L(ID, CELL, ...) \
    if constexpr (lifted(#CELL, RSC_SUFFIX)) out[std::string(ID) + "@" RSC_SUFFIX] = lift_facts<connectivity::CELL, RSC_SCALAR>();
    RSC_GRAPH_MATRIX(RSC_L)
#undef RSC_L
}
#endif

}  // namespace rsc_graph
