#pragma once
// A lowered field written out as GLSL: straight-line code, one statement
// per op, for a driver's compiler to allocate registers for and fold.
//
// Emitted rather than interpreted. An interpreter on a GPU keeps a register
// array the size of the whole program per lane -- far past what fits in
// registers for the dust's hundred-odd ops -- and branches on every op. The
// same program as code has neither cost, and one more thing comes free:
// the three components of a `Make` repeat the hash, the target and the
// pull, and a compiler merges repeated subexpressions where an interpreter
// could only evaluate them three times.
//
// **What it must agree with.** The POD interpreter, run in fp32 on the
// host, is the reference; the device is compared against it within a
// tolerance rather than to the bit, because a GPU compiler may reassociate
// and contract arithmetic that the host keeps in order. The definitions
// that carry real content -- Perlin noise, the instance hash, the SO(3)
// exponential, the gather's clamp -- are transcribed from the C++ ones
// line for line below, and each names what it transcribes.
//
// Not part of any module: it sits beside `field_pod.hpp`, which sits on
// `io/build.hpp`.
#include <spatium/_export_macro.hpp>
#ifndef SPATIUM_BUILDING_MODULE
#  include <spatium/io/field_pod.hpp>
#  include <bit>
#  include <cmath>
#  include <cstdint>
#  include <format>
#  include <string>
#  include <algorithm>
#  include <type_traits>
#  include <unordered_map>
#  include <vector>
#endif

SPATIUM_EXPORT namespace spatium::io::build {

// Everything a set of emitted fields reads, shared by all of them: the
// noise tables (one uint per permutation byte, so a lookup is one load)
// and the gather tables, x y z per point. The kernel binds these two
// buffers; each emitted program knows its own offsets into them.
//
// A named symbol is read from a slot, `field_symbols[k]`, whose name is
// `symbols[k]`: a number the caller sets, not one written into the code.
// A module reads slots only when it is made for a target that declares
// them: `glsl_es_module` (WebGL2, uniforms) and `glsl_vulkan_module` (Vulkan
// compute, storage buffers); a module made otherwise refuses a symbol by name.
struct GlslModule {
    std::string code;
    std::vector<std::uint32_t> perm;
    std::vector<float> points;
    std::vector<std::string> symbols;
    std::vector<float> weights;   // every Net's, back to back: `field_weights` in an ES module
    // Blocks equal to one already in the module are shared by default. A module whose weights change between runs (a net being trained) turns this off:
    // which blocks are equal then no longer decides the offsets, so the same programs emit the same code for every set of weights, and no search is paid.
    bool share_blocks = true;
    // The named vectors the module's programs read (`At`, `MatVec`), each once, and the widest a MatVec reads
    // of each. A Vulkan module binds the i-th at `vec_binding + i`, as `field_vec_i`; an ES module reads it
    // as a uniform array of that size.
    std::vector<std::string> vecs;
    std::vector<std::uint32_t> vec_sizes;
    // Each Wkv's seven vectors, as indices into `vecs`; the i-th reads `field_wkv_i`.
    std::vector<std::array<std::uint32_t, 7>> wkvs;
    // Each Sum's (vector, centre) pair as indices into `vecs`, the centre UINT32_MAX for none; the i-th reads `field_sum_i`.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> sums;
    int vec_binding = -1;
    int weights_binding = -1;
    bool slots = false;
};

// The Vulkan declarations of the i-th named vector -- its buffer, and the one function a MatVec calls on it
// when the module has a weights buffer -- written into the prelude as the name is first met: a buffer's
// declaration comes before the programs that read it.
inline std::string glsl_vec_decl(int binding, std::uint32_t i, bool with_weights) {
    std::string out = std::format("layout(std430, binding = {0}) readonly buffer FieldVec_{1} {{ float field_vec_{1}[]; }};\n", binding, i);
    if (!with_weights) return out;
    return out + std::format(R"GLSL(float field_matvec_{0}(int at, int n, int row) {{
    float s = 0.0;
    for (int j = 0; j < n; ++j) s += field_weights[at + row * n + j] * field_vec_{0}[field_vec_base + j];
    return s;
}}
// The whole layer at once: the row is this invocation's, and the matrix is stored transposed (inputs x rows), so
// the numbers a warp reads at one step of the loop are consecutive -- see kMatVecRow in io/field.hpp.
float field_matvec_rows_{0}(int at, int n, int rows) {{
    float s = 0.0;
    for (int j = 0; j < n; ++j) s += field_weights[at + j * rows + field_id] * field_vec_{0}[field_vec_base + j];
    return s;
}}
)GLSL", i);
}

// One head's WKV update and read over the i-th set of seven vectors: S, w, kk, av, v, k, r, each at
// `field_vec_base` heads into its buffer. The instance is `out[vi]` when `state` is 0, the state entry
// `S'[vi][ki]` at vi * N + ki when it is 1. The sums are the body's own, in its order.
inline std::string glsl_wkv_decl(std::uint32_t i, const std::array<std::uint32_t, 7>& v) {
    return std::format(R"GLSL(float field_wkv_{0}(int N, int state) {{
    int head = field_vec_base, id = field_id, vi = state == 0 ? id : id / N;
    float sk = 0.0;
    for (int ki = 0; ki < N; ++ki) sk += field_vec_{1}[head * N * N + vi * N + ki] * field_vec_{3}[head * N + ki];
    if (state == 1) {{
        int ki = id % N;
        return field_vec_{1}[head * N * N + vi * N + ki] * field_vec_{2}[head * N + ki]
             - sk * field_vec_{3}[head * N + ki] * field_vec_{4}[head * N + ki] + field_vec_{5}[head * N + vi] * field_vec_{6}[head * N + ki];
    }}
    float s = 0.0;
    for (int ki = 0; ki < N; ++ki)
        s += (field_vec_{1}[head * N * N + vi * N + ki] * field_vec_{2}[head * N + ki]
            - sk * field_vec_{3}[head * N + ki] * field_vec_{4}[head * N + ki] + field_vec_{5}[head * N + vi] * field_vec_{6}[head * N + ki]) * field_vec_{7}[head * N + ki];
    return s;
}}
)GLSL", i, v[0], v[1], v[2], v[3], v[4], v[5], v[6]);
}

// One reduction over the i-th (vector, centre) pair: the plain sum of the vector's `n` entries at the row, or,
// with a centre, of their squared distances from the centre's entry at the head.
inline std::string glsl_sum_decl(std::uint32_t i, std::uint32_t vec, std::uint32_t centre) {
    return std::format(R"GLSL(float field_sum_{0}(int n) {{
    int head = field_vec_base, base = head * n;
    float acc = 0.0;
    for (int j = 0; j < n; ++j) {{
        float x = field_vec_{1}[base + j]{2};
        acc += {3};
    }}
    return acc;
}}
)GLSL", i, vec, centre ? std::format(" - field_vec_{}[head]", centre) : std::string(), centre ? "x * x" : "x");
}

// The markers the declarations are inserted at: a named vector's buffer right after the first, a Wkv's
// function right before the second -- so a Wkv, met in a later program than its vectors, still follows them.
inline constexpr std::string_view glsl_vec_marker = "// field_vec_i: one named vector each, declared as its name is first read\n";
inline constexpr std::string_view glsl_wkv_marker = "\n// FieldInputs: time as the first parameter, then the instance.";


// The helpers every emitted program calls, and the input record. Binding
// numbers are the caller's: `perm_binding` and `points_binding` name the
// two storage buffers holding `GlslModule::perm` and `::points`.
inline std::string glsl_prelude(int perm_binding, int points_binding, int symbols_binding, int weights_binding, int vec_binding);

// A Vulkan module reads slots when it is made with `glsl_vulkan_module`, whose
// prelude declares the four buffers a field's data lives in: the noise and gather
// tables, `field_symbols`, and the nets' `field_weights`, unsized, so a number
// moves without a new shader. The prelude's helpers read the tables by name, so
// their bindings are always declared: a field with no tables binds a small empty
// buffer there. The kernel binds them at these numbers, its own buffers after.
inline GlslModule glsl_vulkan_module(int perm_binding = 0, int points_binding = 1, int symbols_binding = 2,
                                     int weights_binding = 3, int vec_binding = 4) {
    GlslModule m;
    m.slots = true;
    m.code = glsl_prelude(perm_binding, points_binding, symbols_binding, weights_binding, vec_binding);
    m.vec_binding = vec_binding;
    m.weights_binding = weights_binding;
    return m;
}

inline std::string glsl_prelude(int perm_binding = -1, int points_binding = -1, int symbols_binding = -1,
                                int weights_binding = -1, int vec_binding = -1) {
    std::string out;
    if (perm_binding >= 0)
        out += std::format("layout(std430, binding = {0}) readonly buffer FieldPerm   {{ uint field_perm[]; }};\n", perm_binding);
    if (points_binding >= 0)
        out += std::format("layout(std430, binding = {0}) readonly buffer FieldPoints {{ float field_points[]; }};\n", points_binding);
    if (symbols_binding >= 0)
        out += std::format("layout(std430, binding = {0}) readonly buffer FieldSymbols {{ float field_symbols[]; }};\n", symbols_binding);
    if (weights_binding >= 0)
        out += std::format(R"GLSL(layout(std430, binding = {0}) readonly buffer FieldWeights {{ float field_weights[]; }};
// TanhNet::forward, at `at` in the weights, as the ES module's field_net reads a vec4 array
float field_net(int at, int F, int H, vec3 x) {{
    int i = at + F * H + 2 * H;
    float sum = field_weights[i];
    for (int j = 0; j < H; ++j) {{
        i = at + F * H + j;
        float pre = field_weights[i];
        for (int k = 0; k < F; ++k) {{ i = at + j * F + k; pre = pre + field_weights[i] * x[k]; }}
        i = at + F * H + H + j;
        sum = sum + field_weights[i] * tanh(pre);
    }}
    return tanh(sum);
}}
)GLSL", weights_binding);
    if (weights_binding >= 0)
        out += std::format(R"GLSL(// A kernel that evaluates the field for many vectors at once sets `field_vec_base` to the first
// entry of the one it is on; 0 reads the vector at the start of the buffer.
// The instance's index: a kernel evaluating an elementwise op over channels sets it to the channel.
int field_id = 0;
int field_vec_base = 0;
// a parameter vector's entry at the instance's index
float field_pick(int at) {{ return field_weights[at + int(field_id)]; }}
// field_vec_i: one named vector each, declared as its name is first read
)GLSL");
    return out + std::format(R"GLSL(
// FieldInputs: time as the first parameter, then the instance.
struct FieldIn {{ float u; float v; uint id; vec3 origin; vec3 p; vec4 x; }};

// instance_hash / instance_unit in io/field.hpp.
uint field_instance_hash(uint id, uint salt) {{
    uint h = 2166136261u ^ salt;
    h ^= id;
    h *= 16777619u;
    h ^= h >> 13;
    h *= 0x85ebca6bu;
    h ^= h >> 16;
    return h;
}}
float field_instance_unit(uint id, uint salt) {{
    return float(field_instance_hash(id, salt) % 1000000u) / 1000000.0;
}}

// PerlinNoise::sample in algebra/noise.hpp, over a table at `base`.
//
// A kernel that defines FIELD_PERM_SHARED to the table's length reads it
// from workgroup memory instead, after field_load_perm() has copied it
// there: sixteen dependent random loads per noise sample are what a
// particle's motion spends most of its time on, and the table is 2 KB.
#ifdef FIELD_PERM_SHARED
shared uint field_perm_s[FIELD_PERM_SHARED];
int field_perm_at(uint base, int i) {{ return int(field_perm_s[base + uint(i & 511)]); }}
void field_load_perm() {{
    for (uint k = gl_LocalInvocationIndex; k < uint(FIELD_PERM_SHARED); k += gl_WorkGroupSize.x * gl_WorkGroupSize.y)
        field_perm_s[k] = field_perm[k];
    barrier();
}}
#else
int field_perm_at(uint base, int i) {{ return int(field_perm[base + uint(i & 511)]); }}
void field_load_perm() {{}}
#endif
float field_fade(float t) {{ return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }}
float field_lerp(float t, float a, float b) {{ return a + t * (b - a); }}
float field_grad(int hash, float x, float y, float z) {{
    int h = hash & 15;
    float u = h < 8 ? x : y;
    float v = h < 4 ? y : ((h == 12 || h == 14) ? x : z);
    return ((h & 1) == 0 ? u : -u) + ((h & 2) == 0 ? v : -v);
}}
float field_noise(uint base, float x, float y, float z) {{
    int X = int(floor(x)) & 255;
    int Y = int(floor(y)) & 255;
    int Z = int(floor(z)) & 255;
    x -= floor(x);
    y -= floor(y);
    z -= floor(z);
    float u = field_fade(x), v = field_fade(y), w = field_fade(z);
    int A = field_perm_at(base, X) + Y, AA = field_perm_at(base, A) + Z, AB = field_perm_at(base, A + 1) + Z;
    int B = field_perm_at(base, X + 1) + Y, BA = field_perm_at(base, B) + Z, BB = field_perm_at(base, B + 1) + Z;
    return field_lerp(w,
        field_lerp(v, field_lerp(u, field_grad(field_perm_at(base, AA), x, y, z),
                                    field_grad(field_perm_at(base, BA), x - 1.0, y, z)),
                      field_lerp(u, field_grad(field_perm_at(base, AB), x, y - 1.0, z),
                                    field_grad(field_perm_at(base, BB), x - 1.0, y - 1.0, z))),
        field_lerp(v, field_lerp(u, field_grad(field_perm_at(base, AA + 1), x, y, z - 1.0),
                                    field_grad(field_perm_at(base, BA + 1), x - 1.0, y, z - 1.0)),
                      field_lerp(u, field_grad(field_perm_at(base, AB + 1), x, y - 1.0, z - 1.0),
                                    field_grad(field_perm_at(base, BB + 1), x - 1.0, y - 1.0, z - 1.0))));
}}

// Field::gather_at in io/field.hpp: truncate a non-negative index, clamp.
float field_gather(uint start, uint extent, float index, uint k) {{
    if (extent == 0u) return 0.0;
    float lo = index < 0.0 ? 0.0 : index;
    uint at = uint(lo);
    if (at >= extent) at = extent - 1u;
    return field_points[(start + at) * 3u + k];
}}

// SO3::exp in algebra/groups/so3.hpp: Rodrigues from theta^2, with the
// Taylor branch below epsilon<float>().
mat3 field_so3_exp(vec3 w) {{
    float theta2 = dot(w, w);
    float angle = sqrt(theta2);
    // Columns of skew(w): K = [[0,-z,y],[z,0,-x],[-y,x,0]].
    mat3 K = mat3(vec3(0.0, w.z, -w.y), vec3(-w.z, 0.0, w.x), vec3(w.y, -w.x, 0.0));
    float a, b;
    if (angle < 1.1920929e-7 * 128.0) {{
        a = 1.0 - theta2 / 6.0;
        b = 0.5 - theta2 / 24.0;
    }} else {{
        a = sin(angle) / angle;
        b = (1.0 - cos(angle)) / theta2;
    }}
    return mat3(1.0) + K * a + (K * K) * b;
}}
)GLSL",
                       perm_binding, points_binding);
}

namespace detail {

// A float literal GLSL reads back as the same float: nine significant
// digits round-trip any fp32, and a bare integer needs its point.
inline std::string glsl_float(double v) {
    const float f = static_cast<float>(v);
    if (std::isinf(f)) return f > 0 ? "(1.0/0.0)" : "(-1.0/0.0)";
    if (std::isnan(f)) return "(0.0/0.0)";
    std::string s = std::format("{:.9g}", f);
    if (s.find_first_of(".eE") == std::string::npos) s += ".0";
    return s;
}

// The offsets a program's own table and point indices shift by once its
// data is appended to the module, and the module's slot for each of its
// own.
struct GlslBases {
    std::uint32_t perm = 0;
    std::uint32_t points = 0;   // in points, not floats
    std::uint32_t weights = 0;
    std::vector<std::uint32_t> symbols;
    std::vector<std::uint32_t> vecs;   // a program's vector index -> the module's
    std::vector<std::uint32_t> wkvs;   // a program's Wkv index -> the module's
    std::vector<std::uint32_t> sums;   // a program's Sum -> the module's
    std::vector<std::string> vec_values;   // a program's vector index -> an expression it is read as; empty: the buffer
};

inline Result<GlslBases> append_data(GlslModule& m, const PodField<double>& data) {
    const auto& tables = data.tables;
    const auto& points = data.points;
    if (!data.symbols.empty() && !m.slots)
        return std::unexpected(Error(ErrorCode::InvalidArgument,
            std::format("emit: the field reads the symbol '{}', and this target binds no slot to read it "
                        "from; bind it to a number first", data.symbols.front())));
    if (!data.weights.empty() && !m.slots)
        return std::unexpected(Error(ErrorCode::InvalidArgument,
            "emit: the field holds a Net, and this target binds no buffer to read its weights from"));
    GlslBases out;
    out.vecs.resize(data.vecs.size());
    for (std::uint32_t i = 0; i < data.vecs.size(); ++i) {
        auto at = std::ranges::find(m.vecs, data.vecs[i]);
        if (at == m.vecs.end()) {
            at = m.vecs.insert(m.vecs.end(), data.vecs[i]);
            m.vec_sizes.push_back(0);
            if (m.vec_binding >= 0) {
                const auto marker = m.code.find(glsl_vec_marker);
                if (marker == std::string::npos)
                    return std::unexpected(Error(ErrorCode::InvalidArgument,
                        "emit: the module's prelude has no place to declare a named vector; it was not made by glsl_prelude"));
                m.code.insert(marker + glsl_vec_marker.size(),
                              glsl_vec_decl(m.vec_binding + static_cast<int>(m.vecs.size()) - 1,
                                            static_cast<std::uint32_t>(m.vecs.size()) - 1, m.weights_binding >= 0));
            }
        }
        out.vecs[i] = static_cast<std::uint32_t>(at - m.vecs.begin());
    }
    for (const auto& n : data.ops)
        if (static_cast<Op>(n.code) == Op::Sum) {
            const std::pair mine{out.vecs[n.vec], n.vec2 ? out.vecs[n.vec2 - 1] : UINT32_MAX};
            auto at = std::ranges::find(m.sums, mine);
            if (at == m.sums.end()) {
                at = m.sums.insert(m.sums.end(), mine);
                if (m.vec_binding >= 0) {
                    const auto marker = m.code.find(glsl_wkv_marker);
                    if (marker == std::string::npos)
                        return std::unexpected(Error(ErrorCode::InvalidArgument,
                            "emit: the module's prelude has no place to declare a Sum; it was not made by glsl_prelude"));
                    m.code.insert(marker + 1, glsl_sum_decl(static_cast<std::uint32_t>(m.sums.size()) - 1, mine.first,
                                                            mine.second == UINT32_MAX ? 0 : mine.second));
                }
            }
            out.sums.push_back(static_cast<std::uint32_t>(at - m.sums.begin()));
        }
    for (const auto& n : data.ops)
        if (static_cast<Op>(n.code) == Op::MatVec)
            m.vec_sizes[out.vecs[n.vec]] = std::max(m.vec_sizes[out.vecs[n.vec]], n.extent);
    for (const auto& seven : data.wkvs) {
        std::array<std::uint32_t, 7> mine{};
        for (int q = 0; q < 7; ++q) mine[q] = out.vecs[seven[q]];
        auto at = std::ranges::find(m.wkvs, mine);
        if (at == m.wkvs.end()) {
            at = m.wkvs.insert(m.wkvs.end(), mine);
            if (m.vec_binding >= 0) {
                const auto marker = m.code.find(glsl_wkv_marker);
                if (marker == std::string::npos)
                    return std::unexpected(Error(ErrorCode::InvalidArgument,
                        "emit: the module's prelude has no place to declare a Wkv; it was not made by glsl_prelude"));
                m.code.insert(marker + 1,
                              glsl_wkv_decl(static_cast<std::uint32_t>(m.wkvs.size()) - 1, mine));
            }
        }
        out.wkvs.push_back(static_cast<std::uint32_t>(at - m.wkvs.begin()));
    }
    // A block already in the module is reused whole, so two programs that
    // gather from one table name the same offsets -- and a gather in a
    // motion and the same gather in its colour become one value in a scope.
    auto find_block = [](const auto& hay, const auto& needle, std::size_t stride) -> std::ptrdiff_t {
        if (needle.empty()) return 0;
        for (std::size_t at = 0; at + needle.size() <= hay.size(); at += stride) {
            bool same = true;
            for (std::size_t k = 0; k < needle.size() && same; ++k) {
                // Floats by bit pattern: 0.0 and -0.0 are equal and not the
                // same table entry.
                if constexpr (std::is_same_v<std::remove_cvref_t<decltype(needle[k])>, float>)
                    same = std::bit_cast<std::uint32_t>(hay[at + k]) ==
                           std::bit_cast<std::uint32_t>(needle[k]);
                else
                    same = hay[at + k] == needle[k];
            }
            if (same) return static_cast<std::ptrdiff_t>(at);
        }
        return -1;
    };
    std::vector<std::uint32_t> perm(tables.begin(), tables.end());
    std::vector<float> pts;
    for (auto x : points) pts.push_back(static_cast<float>(x));
    GlslBases b;
    b.vecs = std::move(out.vecs);
    b.wkvs = std::move(out.wkvs);
    b.sums = std::move(out.sums);
    auto pa = m.share_blocks ? find_block(m.perm, perm, kNoiseTableBytes) : std::ptrdiff_t(-1);
    if (pa < 0) { pa = static_cast<std::ptrdiff_t>(m.perm.size()); m.perm.insert(m.perm.end(), perm.begin(), perm.end()); }
    auto qa = m.share_blocks ? find_block(m.points, pts, 3) : std::ptrdiff_t(-1);
    if (qa < 0) { qa = static_cast<std::ptrdiff_t>(m.points.size()); m.points.insert(m.points.end(), pts.begin(), pts.end()); }
    std::vector<float> ws;
    for (auto x : data.weights) ws.push_back(static_cast<float>(x));
    auto wa = m.share_blocks ? find_block(m.weights, ws, 1) : std::ptrdiff_t(-1);
    if (wa < 0) { wa = static_cast<std::ptrdiff_t>(m.weights.size()); m.weights.insert(m.weights.end(), ws.begin(), ws.end()); }
    b.weights = static_cast<std::uint32_t>(wa);
    b.perm = static_cast<std::uint32_t>(pa);
    b.points = static_cast<std::uint32_t>(qa / 3);
    for (const auto& name : data.symbols) {
        const auto at = std::ranges::find(m.symbols, name);
        b.symbols.push_back(static_cast<std::uint32_t>(at - m.symbols.begin()));
        if (at == m.symbols.end()) m.symbols.push_back(name);
    }
    return b;
}

}  // namespace detail

// A run of straight-line code in which an expression is written once and
// named, however many times it is asked for: value numbering, keyed by the
// expression's text with its operands already replaced by the names of
// their values. Two equal subtrees therefore produce equal text and one
// variable -- across the three components of a Make, across a motion and
// its colour, across everything emitted into one scope. That is what the
// flat IR's cheap structural identity was for, and it is also where the
// dust's cost was: each component computed the hash, the target and the
// pull again.
struct GlslScope {
    std::string body;
    std::unordered_map<std::string, std::string> named;
    int next = 0;

    // The name of `expr`'s value, emitting it on first use.
    std::string value(const std::string& type, const std::string& expr) {
        const std::string key = type + '|' + expr;
        if (auto it = named.find(key); it != named.end()) return it->second;
        std::string name = std::format("c{}", next++);
        body += std::format("    {} {} = {};\n", type, name, expr);
        named.emplace(key, name);
        return name;
    }
    void line(const std::string& text) { body += "    " + text + "\n"; }
};

// Where an emitted program reads its inputs from: `rec` for time, instance
// and origin, and `point` for the point, which is the one input a colour
// and a motion evaluated for the same instance do not share.
struct GlslInputs {
    std::string rec = "in_";
    std::string point = "in_.p";
};

// One scalar program into `sc`; returns the name of its value.
inline std::string emit_scalar_into(GlslScope& sc, const PodOp<double>* ops, std::uint32_t count,
                                    const detail::GlslBases& b, const GlslInputs& in) {
    std::vector<std::string> v(count);
    std::size_t sum_i = 0;   // the i-th Sum of a program reads the i-th of its `sums`
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto& n = ops[i];
        const auto& A = n.a < i ? v[n.a] : v[0];
        const auto& B = n.b < i ? v[n.b] : v[0];
        const auto& C = n.c < i ? v[n.c] : v[0];
        std::string e;
        switch (static_cast<Op>(n.code)) {
            // Literals are not named: they are free to repeat, and inline
            // they let the compiler fold.
            case Op::Const:  v[i] = detail::glsl_float(n.value); continue;
            case Op::U:      e = in.rec + ".u"; break;
            case Op::V:      e = in.rec + ".v"; break;
            case Op::Add:    e = std::format("{} + {}", A, B); break;
            case Op::Sub:    e = std::format("{} - {}", A, B); break;
            case Op::Mul:    e = std::format("{} * {}", A, B); break;
            case Op::Div:    e = std::format("{} / {}", A, B); break;
            case Op::Min:    e = std::format("min({}, {})", A, B); break;
            case Op::Max:    e = std::format("max({}, {})", A, B); break;
            case Op::Sin:    e = std::format("sin({})", A); break;
            case Op::Cos:    e = std::format("cos({})", A); break;
            case Op::Less:   e = std::format("({} < {} ? 1.0 : 0.0)", A, B); break;
            case Op::Pow:    e = std::format("pow({}, {})", A, B); break;
            case Op::Noise:
                e = std::format("field_noise({}u, {}, {}, {})",
                                b.perm + n.table * static_cast<std::uint32_t>(kNoiseTableBytes), A, B, C);
                break;
            case Op::Id:     e = "float(" + in.rec + ".id)"; break;
            case Op::Origin: e = std::format("{}.origin[{}]", in.rec, n.k); break;
            case Op::Point:  e = std::format("{}[{}]", in.point, n.k); break;
            case Op::Hash:   e = std::format("field_instance_unit({}.id, {}u)", in.rec, n.k); break;
            case Op::Sqrt:   e = std::format("sqrt({})", A); break;
            case Op::Log:    e = std::format("log({})", A); break;
            case Op::Exp:    e = std::format("exp({})", A); break;
            case Op::Abs:    e = std::format("abs({})", A); break;
            case Op::Gather:
                e = std::format("field_gather({}u, {}u, {}, {}u)", b.points + n.table, n.extent, A, n.k);
                break;
            case Op::Opaque: v[i] = "0.0"; continue;   // unreachable: lower() refuses it
            case Op::Coord:  e = std::format("{}.x[{}]", in.rec, n.k); break;
            case Op::Symbol: e = std::format("field_symbols[{}]", b.symbols[n.k]); break;
            case Op::MatVec:
                e = n.k == kMatVecRow
                        ? std::format("field_matvec_rows_{}({}, {}, {})", b.vecs[n.vec], b.weights + n.table, n.extent, n.rows)
                        : std::format("field_matvec_{}({}, {}, {})", b.vecs[n.vec], b.weights + n.table, n.extent, n.k);
                break;
            case Op::At:
                if (!b.vec_values.empty() && !b.vec_values[n.vec].empty()) { e = b.vec_values[n.vec]; break; }
                e = n.k ? std::format("field_vec_{}[(field_vec_base + field_id) / {}]", b.vecs[n.vec], n.extent)
                        : std::format("field_vec_{}[field_vec_base + field_id]", b.vecs[n.vec]);
                break;
            case Op::Wkv:  e = std::format("field_wkv_{}({}, {})", b.wkvs[n.wkv], n.extent, n.k); break;
            case Op::Sum:  e = std::format("field_sum_{}({})", b.sums[sum_i++], n.extent); break;
            case Op::Pick: e = std::format("field_pick({})", b.weights + n.table); break;
            case Op::Net:
                e = std::format("field_net({}, {}, {}, vec3({}, {}, {}))", b.weights + n.table, n.extent, n.k, A, B, C);
                break;
        }
        v[i] = sc.value("float", e);
    }
    return v[count - 1];
}

// One lowered point field into `sc`; returns the name of its value.
// `point_expr` is what the Point op reads -- the input point, or `vec3(0.0)`
// for a placement's translation.
inline std::string emit_vector_into(GlslScope& sc, const PodVecField<double>& pod, const detail::GlslBases& b,
                                    const GlslInputs& in, const std::string& point_expr) {
    auto factor = [&](const PodRange& r) {
        return emit_scalar_into(sc, pod.scalars.ops.data() + r.begin, r.count, b, in);
    };
    std::vector<std::string> v(pod.ops.size());
    for (std::size_t i = 0; i < pod.ops.size(); ++i) {
        const auto& n = pod.ops[i];
        std::string e;
        switch (static_cast<VecOp>(n.code)) {
            case VecOp::Point:  v[i] = point_expr; continue;
            case VecOp::Const:
                v[i] = std::format("vec3({}, {}, {})", detail::glsl_float(n.value[0]),
                                   detail::glsl_float(n.value[1]), detail::glsl_float(n.value[2]));
                continue;
            case VecOp::Add:    e = std::format("{} + {}", v[n.a], v[n.b]); break;
            case VecOp::Sub:    e = std::format("{} - {}", v[n.a], v[n.b]); break;
            case VecOp::Scale:  e = std::format("{} * {}", v[n.a], factor(n.factor[0])); break;
            case VecOp::Rotate: {
                const auto x = factor(n.factor[0]), y = factor(n.factor[1]), z = factor(n.factor[2]);
                const auto rot = sc.value("mat3", std::format("field_so3_exp(vec3({}, {}, {}))", x, y, z));
                e = std::format("{} * {}", rot, v[n.a]);
                break;
            }
            case VecOp::Make: {
                const auto x = factor(n.factor[0]), y = factor(n.factor[1]), z = factor(n.factor[2]);
                e = std::format("vec3({}, {}, {})", x, y, z);
                break;
            }
            case VecOp::Opaque: v[i] = "vec3(0.0)"; continue;   // unreachable
        }
        v[i] = sc.value("vec3", e);
    }
    return v[pod.ops.size() - 1];
}

// The names a placement leaves in its scope: `p -> R s p + tr`.
struct GlslPlacement {
    std::string translation, rotation, scale;
};

// `VecField::placement_at`, into `sc`. Translation is the motion at the
// point's origin; the linear part is the Scale and Rotate factors along
// the one path that reaches the point, innermost first, as
// `linear_on_path` composes them. The factors are the same values the
// translation's evaluation already named, so they cost nothing twice.
inline Result<GlslPlacement> emit_placement_into(GlslScope& sc, GlslModule& m,
                                                 const VecField<double>& f, const GlslInputs& in) {
    if (!f.is_placement())
        return std::unexpected(Error(ErrorCode::InvalidArgument,
            "emit_placement: the motion is a deformation, and a deformation has no placement"));
    auto pod = lower(f);
    if (!pod) return std::unexpected(std::move(pod.error()));
    const auto bases = detail::append_data(m, pod->scalars);
    if (!bases) return std::unexpected(bases.error());
    const auto& b = *bases;

    GlslPlacement out;
    out.translation = emit_vector_into(sc, *pod, b, in, "vec3(0.0)");
    auto factor = [&](const PodRange& r) {
        return emit_scalar_into(sc, pod->scalars.ops.data() + r.begin, r.count, b, in);
    };

    std::string R = "mat3(1.0)", s = "1.0";
    auto walk = [&](auto&& self, std::size_t i) -> void {
        const auto& n = f.op(i);
        const auto& p = pod->ops[i];
        switch (n.op) {
            case VecOp::Point: return;
            case VecOp::Scale:
                self(self, n.a);
                s = sc.value("float", std::format("{} * {}", s, factor(p.factor[0])));
                return;
            case VecOp::Rotate: {
                self(self, n.a);
                const auto x = factor(p.factor[0]), y = factor(p.factor[1]), z = factor(p.factor[2]);
                const auto rot = sc.value("mat3", std::format("field_so3_exp(vec3({}, {}, {}))", x, y, z));
                R = sc.value("mat3", std::format("{} * {}", rot, R));
                return;
            }
            case VecOp::Add:
            case VecOp::Sub:
                if (f.reads_point(n.a)) { self(self, n.a); return; }
                if (f.reads_point(n.b)) {
                    self(self, n.b);
                    if (n.op == VecOp::Sub) s = sc.value("float", "-" + s);
                    return;
                }
                s = "0.0";   // the point does not appear
                return;
            default:
                s = "0.0";
                return;
        }
    };
    walk(walk, f.size() - 1);
    out.rotation = R;
    out.scale = s;
    return out;
}

// `float <name>(FieldIn in_)` for a scalar field.
inline Result<void> emit_scalar(GlslModule& m, const Field<double>& f, const std::string& name) {
    auto pod = lower(f);
    if (!pod) return std::unexpected(std::move(pod.error()));
    const auto b = detail::append_data(m, *pod);
    if (!b) return std::unexpected(b.error());
    GlslScope sc;
    const auto r = emit_scalar_into(sc, pod->ops.data(), static_cast<std::uint32_t>(pod->ops.size()), *b, {});
    m.code += std::format("float {}(FieldIn in_) {{\n{}    return {};\n}}\n", name, sc.body, r);
    return {};
}

// `float <name>(FieldIn in_, float a, float b, ...)` for a scalar field whose named vectors are arguments: the
// program's k-th vector is read as `values[k]` (an empty string leaves it to the buffer), the parameters named as
// the non-empty entries in order. A caller that chains programs in one kernel hands the first's result to the
// second as a value, and nothing goes through a buffer between them. The function's value equals `emit_scalar`'s.
inline Result<void> emit_value(GlslModule& m, const Field<double>& f, const std::string& name, std::span<const std::string> values) {
    auto pod = lower(f);
    if (!pod) return std::unexpected(std::move(pod.error()));
    const auto b = detail::append_data(m, *pod);
    if (!b) return std::unexpected(b.error());
    if (values.size() != pod->vecs.size())
        return std::unexpected(Error(ErrorCode::InvalidArgument,
            std::format("emit_value: {} reads {} vectors, {} values were given", name, pod->vecs.size(), values.size())));
    detail::GlslBases bases = *b;
    bases.vec_values.assign(values.begin(), values.end());
    std::string params, args;
    std::size_t k = 0;
    for (const auto& v : values)
        if (!v.empty()) { params += std::format(", float a{}", k); ++k; }
    GlslScope sc;
    const auto r = emit_scalar_into(sc, pod->ops.data(), static_cast<std::uint32_t>(pod->ops.size()), bases, {});
    m.code += std::format("float {}(FieldIn in_{}) {{\n{}    return {};\n}}\n", name, params, sc.body, r);
    return {};
}

// `vec3 <name>(FieldIn in_)` for a point field: `in_.u` is time and `in_.p`
// the point, as `VecField::inputs_of` has them.
inline Result<void> emit_vector(GlslModule& m, const VecField<double>& f, const std::string& name) {
    auto pod = lower(f);
    if (!pod) return std::unexpected(std::move(pod.error()));
    const auto b = detail::append_data(m, pod->scalars);
    if (!b) return std::unexpected(b.error());
    GlslScope sc;
    const auto r = emit_vector_into(sc, *pod, *b, {}, "in_.p");
    m.code += std::format("vec3 {}(FieldIn in_) {{\n{}    return {};\n}}\n", name, sc.body, r);
    return {};
}

// `void <name>_place(FieldIn in_, out vec3 tr, out mat3 R, out float s)`.
inline Result<void> emit_placement(GlslModule& m, const VecField<double>& f, const std::string& name) {
    GlslScope sc;
    auto pl = emit_placement_into(sc, m, f, {});
    if (!pl) return std::unexpected(std::move(pl.error()));
    m.code += std::format(
        "void {}_place(FieldIn in_, out vec3 tr, out mat3 R, out float s) {{\n{}"
        "    tr = {};\n    R = {};\n    s = {};\n}}\n",
        name, sc.body, pl->translation, pl->rotation, pl->scale);
    return {};
}

// ── WebGL2: GLSL ES 3.00 ─────────────────────────────────────────
//
// A field for a fragment shader in a browser: fp32 at highp, its symbols
// read from a uniform array, so a slider sets a uniform and the shader is
// not compiled again. WebGL2 has no storage buffers, so of the vocabulary
// a WebGL2 field takes what needs none: the arithmetic, the elementary
// functions, the two inputs and the symbols. Noise and a gather read
// tables, and the instance, its origin, the point and a coordinate are
// inputs a plot has none of; each is refused by name until a consumer
// brings them (as textures, and as inputs).

inline GlslModule glsl_es_module() {
    GlslModule m;
    m.slots = true;
    return m;
}

// `float <name>(FieldIn in_)` for a scalar field, in a module from `glsl_es_module`.
inline Result<void> emit_scalar_es(GlslModule& m, const Field<double>& f, const std::string& name) {
    const Field<double> reached = f.reachable_from_root();
    for (std::size_t i = 0; i < reached.size(); ++i)
        switch (reached.op(i).op) {
            case Op::Noise: case Op::Gather: case Op::Id: case Op::Origin: case Op::Point: case Op::Hash: case Op::Coord:
                return std::unexpected(Error(ErrorCode::InvalidArgument,
                    std::format("emit_scalar_es: op {} is {}, which a WebGL2 field does not take yet", i, op_name(reached.op(i).op))));
            default: break;
        }
    return emit_scalar(m, f, name);
}

// What an ES module's code reads, written once the module is whole: the
// input record, as many slots as it names (one at least, since GLSL has no
// empty array), and its nets' weights, four to a vec4 since a uniform
// array of floats takes a whole register an element, with the one function
// every Net calls -- `TanhNet::forward`, at `at` in the weights.
inline std::string glsl_es_prelude(const GlslModule& m) {
    std::string out = std::format("struct FieldIn {{ float u; float v; }};\nuniform float field_symbols[{}];\n",
                                  std::max<std::size_t>(m.symbols.size(), 1));
    for (std::size_t i = 0; i < m.vecs.size(); ++i)
        out += std::format("uniform float field_vec_{}[{}];\n", i, std::max<std::uint32_t>(m.vec_sizes[i], 1));
    for (std::size_t i = 0; i < m.wkvs.size(); ++i) out += glsl_wkv_decl(static_cast<std::uint32_t>(i), m.wkvs[i]);
    for (std::size_t i = 0; i < m.sums.size(); ++i)
        out += glsl_sum_decl(static_cast<std::uint32_t>(i), m.sums[i].first, m.sums[i].second == UINT32_MAX ? 0 : m.sums[i].second);
    for (std::size_t i = 0; i < m.vecs.size(); ++i)
        out += std::format("float field_matvec_{0}(int at, int n, int row) {{ float s = 0.0;\n"
                           "    for (int j = 0; j < n; ++j) s += field_weights[at + row * n + j] * field_vec_{0}[field_vec_base + j];\n"
                           "    return s; }}\n", i);
    if (m.weights.empty()) return out;
    return out + std::format(R"GLSL(uniform vec4 field_weights[{}];
float field_net(int at, int F, int H, vec3 x) {{
    int i = at + F * H + 2 * H;
    float sum = field_weights[i >> 2][i & 3];
    for (int j = 0; j < H; ++j) {{
        i = at + F * H + j;
        float pre = field_weights[i >> 2][i & 3];
        for (int k = 0; k < F; ++k) {{ i = at + j * F + k; pre = pre + field_weights[i >> 2][i & 3] * x[k]; }}
        i = at + F * H + H + j;
        sum = sum + field_weights[i >> 2][i & 3] * tanh(pre);
    }}
    return tanh(sum);
}}
// a parameter's entry at the index, the weights read as the nets' are
float field_pick(int at) {{ int i = at + int(field_id); return field_weights[i >> 2][i & 3]; }}
)GLSL", (m.weights.size() + 3) / 4);
}

// The weights an ES module's `field_weights` holds, padded to whole vec4s: what a page sets
// with uniform4fv, and sets again, alone, when the nets are trained further.
inline std::vector<float> glsl_es_weights(const GlslModule& m) {
    std::vector<float> w = m.weights;
    w.resize((w.size() + 3) / 4 * 4, 0.0f);
    return w;
}

}  // namespace spatium::io::build
