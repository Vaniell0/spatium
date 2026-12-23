#pragma once
// A MetricField written out as GLSL with its derivatives, and the geodesic
// step built on it, for a compute shader to trace rays through the same
// spacetime the host does.
//
// Each of the ten entries and its four partials d g / d x^k is a field --
// the derivative written by io/field_derivative.hpp's rules, the same the
// library differentiates every field by -- and all fifty are emitted by the
// one GLSL emitter (io/field_glsl.hpp) into one scope, so a value two of
// them share (Kerr's Sigma, sin and cos of theta) is computed once. Then the
// Christoffel symbols (GLSL's own inverse(mat4)), the geodesic equation and
// one RK4 step, transcribed from geodesic.hpp.
//
// The specification on the host is geodesic.hpp itself run in float --
// MetricField evaluates on Dual<float> as it does on Dual<double> -- so a
// device result is checked against the same arithmetic at the same
// precision, and both against double.
//
// Not part of any module: a header of strings, like render/gpu/gpu_trace_glsl.hpp.

#include <spatium/io/field.hpp>
#include <spatium/io/field_derivative.hpp>
#include <spatium/io/field_glsl.hpp>
#include <spatium/io/field_pod.hpp>
#include <spatium/physics/relativity/metric_field.hpp>
#include <format>
#include <string>

namespace spatium::physics::relativity {

// `void <name>(vec4 x, out float g[10], out vec4 dg[10])`: the ten entries
// in MetricField::kEntries order, and dg[e][k] = d g_e / d x^k.
inline std::string emit_metric_glsl(const MetricField<double>& metric, const std::string& name) {
    namespace bd = io::build;
    bd::GlslScope sc;
    const bd::GlslInputs in{"m_", "m_.x"};   // a metric reads the point of spacetime only
    const auto emit = [&](const bd::Field<double>& f) {
        const auto pod = bd::lower(f);   // a metric's ops all lower: MetricField::make refused the rest
        return bd::emit_scalar_into(sc, pod->ops.data(), static_cast<std::uint32_t>(pod->ops.size()), {}, in);
    };
    std::string out;
    for (std::size_t e = 0; e < 10; ++e) {
        const auto& g = metric.fields()[e];
        std::array<std::string, 4> d;
        for (std::uint32_t k = 0; k < 4; ++k) d[k] = emit(bd::derivative_in_coord(g, k)->simplified());   // every metric op has a rule
        out += std::format("    g[{}] = {};\n    dg[{}] = vec4({}, {}, {}, {});\n", e, emit(g), e, d[0], d[1], d[2], d[3]);
    }
    return std::format("struct MetricIn_ {{ vec4 x; }};\nvoid {}(vec4 x, out float g[10], out vec4 dg[10]) {{\n    MetricIn_ m_ = MetricIn_(x);\n{}{}}}\n",
                       name, sc.body, out);
}

// The geodesic equation and one RK4 step, over a metric function emitted by
// emit_metric_glsl() under `metric_name`. Defines
//   void geodesic_rhs(vec4 x, vec4 u, out vec4 dx, out vec4 du)
//   void geodesic_step(inout vec4 x, inout vec4 u, float dl)
inline std::string geodesic_glsl(const std::string& metric_name) {
    return std::format(R"GLSL(
// Entry index of (i, j) in MetricField::kEntries.
int metric_entry(int i, int j) {{
    int a = min(i, j), b = max(i, j);
    return a == 0 ? b : (a == 1 ? 3 + b : (a == 2 ? 5 + b : 9));
}}

void geodesic_rhs(vec4 x, vec4 u, out vec4 dx, out vec4 du) {{
    float g[10]; vec4 dg[10];
    {0}(x, g, dg);
    mat4 gm;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) gm[i][j] = g[metric_entry(i, j)];
    mat4 gi = inverse(gm);
    // Gamma^l_{{mn}} u^m u^n = 1/2 g^{{ls}} (2 d_m g_{{sn}} - d_s g_{{mn}}) u^m u^n
    vec4 w;   // w_s = (2 d_m g_{{sn}} - d_s g_{{mn}}) u^m u^n
    for (int s = 0; s < 4; ++s) {{
        float acc = 0.0;
        for (int m = 0; m < 4; ++m)
            for (int n = 0; n < 4; ++n)
                acc += (2.0 * dg[metric_entry(s, n)][m] - dg[metric_entry(m, n)][s]) * u[m] * u[n];
        w[s] = acc;
    }}
    dx = u;
    du = -0.5 * (gi * w);
}}

void geodesic_step(inout vec4 x, inout vec4 u, float dl) {{
    vec4 k1x, k1u, k2x, k2u, k3x, k3u, k4x, k4u;
    geodesic_rhs(x, u, k1x, k1u);
    geodesic_rhs(x + 0.5 * dl * k1x, u + 0.5 * dl * k1u, k2x, k2u);
    geodesic_rhs(x + 0.5 * dl * k2x, u + 0.5 * dl * k2u, k3x, k3u);
    geodesic_rhs(x + dl * k3x, u + dl * k3u, k4x, k4u);
    x += dl / 6.0 * (k1x + 2.0 * k2x + 2.0 * k3x + k4x);
    u += dl / 6.0 * (k1u + 2.0 * k2u + 2.0 * k3u + k4u);
}}
)GLSL", metric_name);
}

} // namespace spatium::physics::relativity
