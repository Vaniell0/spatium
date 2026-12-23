#include <catch2/catch_test_macros.hpp>
#include <spatium/algebra/noise.hpp>
#include <spatium/io/build.hpp>
#include <spatium/io/field_glsl.hpp>
#include <spatium/io/field_pod.hpp>

#include "donut_scene.hpp"

#include <bit>
#include <cmath>
#include <cstdint>
#include <algorithm>
#include <format>
#include <limits>
#include <memory>
#include <numbers>
#include <string>
#include <type_traits>
#include <vector>

using namespace spatium;
namespace bd = spatium::io::build;

namespace {

std::uint64_t bits(double x) { return std::bit_cast<std::uint64_t>(x); }

bool same(const Vec<double, 3>& a, const Vec<double, 3>& b) {
    return bits(a[0]) == bits(b[0]) && bits(a[1]) == bits(b[1]) && bits(a[2]) == bits(b[2]);
}

bool mentions(const std::string& s, const std::string& what) {
    return s.find(what) != std::string::npos;
}

} // namespace

// Lowering has exactly one way to fail, and it has to say where. A
// message that only said "not lowerable" would send whoever reads it back
// to walking the field by hand, which is the thing the report exists to
// save them.
TEST_CASE("lower() refuses a closure and names the op it found",
          "[field][pod]") {
    using F = bd::ScalarField<double>;
    using V = bd::VecField<double>;

    auto leaf = F{1.0} + F{[](double u, double) { return u; }};
    auto r = bd::lower(leaf);
    REQUIRE_FALSE(r.has_value());
    CHECK(mentions(r.error().message, "Opaque"));

    auto opaque_motion = V::opaque_of_time([](double t) { return Vec<double, 3>{t, 0.0, 0.0}; });
    auto rv = bd::lower(opaque_motion);
    REQUIRE_FALSE(rv.has_value());
    CHECK(mentions(rv.error().message, "Opaque"));

    // A factor closure is the blind spot the report once had, so it is
    // the one lowering must not share.
    auto closure_factor = scaled(V::point(), [](double t) { return 1.0 + t; });
    auto rs = bd::lower(closure_factor);
    REQUIRE_FALSE(rs.has_value());
    CHECK(mentions(rs.error().message, "Scale"));

    // And an opaque leaf that came in through the expression door is
    // named with the factor that carried it.
    auto sneaky = rotated(V::point(), F{0.0}, F{[](double t, double) { return t; }}, F{0.0});
    auto rr = bd::lower(sneaky);
    REQUIRE_FALSE(rr.has_value());
    CHECK(mentions(rr.error().message, "Rotate"));
    CHECK(mentions(rr.error().message, "factor 1"));
    CHECK(mentions(rr.error().message, "Opaque"));
}

// Every op the vocabulary has, in one field, so that an op added to `Op`
// and forgotten in the interpreter fails here by name rather than waiting
// for a scene to use it.
TEST_CASE("The interpreter covers every op, bit for bit", "[field][pod]") {
    using F = bd::ScalarField<double>;
    algebra::PerlinNoise n(5);

    auto table = std::make_shared<const std::vector<Vec<double, 3>>>(
        std::vector<Vec<double, 3>>{{1.0, 2.0, 3.0}, {-4.0, 5.5, 0.25}, {7.0, -8.0, 9.5}});
    auto f = min(F::u(), F::v()) + max(F::u(), F{0.5}) * sin(F::u()) -
             cos(F::v()) / F{3.0} + less(F::u(), F::v()) * noise(n, F::u(), F::v(), F{0.25}) +
             F::id() * F{1e-3} + F::origin(1) - F::point(2) * F::hash(7u) +
             sqrt(F::hash(11u) + F{0.5}) + gather(table, F::hash(3u) * F{3.0}, 2) +
             gather(table, F::u(), 0) + log(F::hash(5u) + F{1.0}) + exp(F::u() * F{0.1}) +
             abs(F::v() - F::u()) +
             bd::net<1, 2>(std::array<double, 7>{0.5, -0.25, 0.1, 0.0, 0.3, -0.7, 0.05}, {F::u()}) +
             pow(F::hash(5u) + F{1.0}, F::v());

    auto lowered = bd::lower(f);
    REQUIRE(lowered.has_value());
    for (auto op : {bd::Op::Log, bd::Op::Exp, bd::Op::Abs, bd::Op::Net, bd::Op::Pow}) {
        bool present = false;
        for (const auto& p : lowered->ops) present = present || p.code == static_cast<std::uint8_t>(op);
        INFO("op " << bd::op_name(op) << " is not exercised");
        CHECK(present);
    }
    for (auto op = std::uint8_t{0}; op < static_cast<std::uint8_t>(bd::Op::Opaque); ++op) {
        bool present = false;
        for (const auto& p : lowered->ops) present = present || p.code == op;
        INFO("op " << bd::op_name(static_cast<bd::Op>(op)) << " is not exercised");
        CHECK(present);
    }

    // Past both ends of the gather's table on purpose (u from -2 to 3.7
    // over three points), where the clamp is what is being tested.
    for (double u : {-2.0, -0.5, 0.0, 0.25, 1.0, 3.7})
        for (double v : {-1.0, 0.0, 0.25, 2.0, 5.5})
            for (std::uint32_t id : {0u, 1u, 41u, 1999999u}) {
                bd::FieldInputs<double> in{u, v, id, {0.1 * u, -v, 2.0}, {v, u, 0.5 * id}};
                CHECK(bits(bd::interpret(*lowered, in)) == bits(f(in)));
            }
}

// A vector made of three scalar fields lowers and interprets like a
// Rotate's three factors do -- in component order, from one shared pool.
TEST_CASE("A Make of three scalar fields interprets bit for bit", "[field][pod]") {
    using F = bd::ScalarField<double>;
    using V = bd::VecField<double>;
    auto m = V::make(F::hash(1u) * F::origin(0), F::t() + F::hash(2u), F::point(1) * F{2.0}) +
             V::point();
    CHECK(m.is_structural());
    CHECK_FALSE(m.is_placement());   // one component reads the point

    auto pod = bd::lower(m);
    REQUIRE(pod.has_value());
    for (double t : {-1.0, 0.0, 0.7, 3.2})
        for (std::uint32_t id : {0u, 5u, 123456u}) {
            bd::MotionEnv<double> env{{0.3, -1.2, 2.0}, t, {0.5, 0.25, -0.75}, id};
            CHECK(same(bd::interpret(*pod, env), m(env)));
        }

    // Without the point it is a translation per instance, and stays a
    // placement -- which is what lets a particle cloud built from it
    // instance.
    auto moved = V::point() + V::make(F::hash(1u), F::hash(2u), F::t());
    CHECK(moved.is_placement());
}

// The test `docs/gpu-abi-design.md` calls the first step, run over the
// real scene rather than a sample of it: every field on every node the
// report walks, lowered and interpreted beside `eval_into`, compared on
// the bits.
//
// No tolerance, deliberately. A tolerance would pass an interpreter that
// computed `a * b * c` as `a * (b * c)`, and a reordering is exactly what
// an export introduces without anything else noticing. A mismatch here is
// a finding -- it names an op whose meaning is not what the interpreter
// thinks -- not noise to be absorbed.
TEST_CASE("Every structural field in the donut scene interprets bit for bit",
          "[field][pod][donut]") {
    auto boom = donut::load_boom_points(SPATIUM_SOURCE_DIR "/examples/data/boom_points.txt");
    REQUIRE_FALSE(boom.empty());

    bd::Trace<double> scene;
    donut::build_scene(scene, 11000, 35200, boom);

    // Inputs for the scalar fields, which on this scene are all surface
    // thicknesses over (u, v): past both ends of the domain on purpose,
    // where a clamp is the only thing doing any work.
    std::vector<double> us, vs;
    for (int i = 0; i < 48; ++i) us.push_back(-1.0 + 8.5 * i / 47.0);
    for (int j = 0; j < 24; ++j) vs.push_back(-1.0 + 5.5 * j / 23.0);

    // Times for the point fields, dense across the build-up and exact at
    // every edge the scene's factors switch on -- the cube's step and one
    // ulp either side of it included.
    std::vector<double> ts;
    for (int k = 0; k < 64; ++k) ts.push_back(-1.0 + 6.0 * k / 63.0);
    for (double t : {0.12, std::nextafter(0.12, 0.0), std::nextafter(0.12, 1.0),
                     donut::T_EXPLODE, donut::T_HOLD, donut::T_DISSOLVE,
                     donut::T_DONUT_START, donut::T_DONUT_END})
        ts.push_back(t);
    const std::vector<Vec<double, 3>> points{
        {0.0, 0.0, 0.0}, {1.0, -2.0, 0.5}, {-0.3, 0.7, 2.2}, {3.0, 3.0, -1.0}};
    const std::vector<Vec<double, 3>> origins{{0.0, 0.0, 0.0}, {0.0006, -0.0003, 0.0007}};

    std::size_t fields = 0, lowered = 0, evaluations = 0, mismatches = 0;
    std::vector<std::string> refused;

    auto scalar = [&](const bd::ScalarField<double>& f, std::size_t node) {
        ++fields;
        auto pod = bd::lower(f);
        CHECK(pod.has_value() == f.is_structural());
        if (!pod) { refused.push_back(std::format("node {}: {}", node, pod.error().message)); return; }
        ++lowered;
        for (double u : us)
            for (double v : vs) {
                ++evaluations;
                if (bits(bd::interpret(*pod, u, v)) != bits(f(u, v))) ++mismatches;
            }
    };

    auto point = [&](const bd::PointField<double>& f, std::size_t node) {
        ++fields;
        auto pod = bd::lower(f);
        CHECK(pod.has_value() == f.is_structural());
        if (!pod) { refused.push_back(std::format("node {}: {}", node, pod.error().message)); return; }
        ++lowered;
        for (double t : ts)
            for (const auto& p : points)
                for (const auto& o : origins)
                    for (std::uint32_t id : {0u, 1u, 35199u}) {
                        bd::MotionEnv<double> env{p, t, o, id};
                        ++evaluations;
                        if (!same(bd::interpret(*pod, env), f(env))) ++mismatches;
                    }
    };

    // The same slots `field_report()` walks, in the same order. A slot
    // added there and not here would make the count below disagree, which
    // is the point of comparing them.
    for (std::size_t i = 0; i < scene.size(); ++i) {
        const auto& n = scene.node(i);
        if (n.kind == bd::Kind::Offset) scalar(n.thickness, i);
        point(n.transform, i);
        point(n.color_fn, i);
        point(n.emissive_fn, i);
    }

    const auto report = bd::field_report(scene);
    for (const auto& why : refused) UNSCOPED_INFO(why);
    INFO(lowered << " of " << fields << " fields lowered, " << evaluations
                 << " evaluations, " << mismatches << " mismatches");

    CHECK(fields == report.fields);
    CHECK(lowered == report.structural_fields);
    CHECK(refused.size() == report.opaque_fields);
    CHECK(evaluations > 0);
    CHECK(mismatches == 0);
}

// A kernel op is what its caller defines: here the dot product of two vectors on the row, read on the host,
// lowered, at fp32 and as GLSL, merged like any other op, and NaN in an arithmetic it gives no function for.
TEST_CASE("A kernel op computes what its caller defines, on the host, lowered, at fp32 and in GLSL", "[field][pod][glsl]") {
    using F = bd::ScalarField<double>;
    auto def = std::make_shared<bd::KernelDef>();
    def->name = "dot";
    def->vecs = {"a", "b"};
    auto dot = []<class T>(const bd::KernelArgs<T>& x) {
        if (x.sizes[0] < (x.row + 1) * x.n || x.sizes[1] < (x.row + 1) * x.n) return T(std::numeric_limits<double>::quiet_NaN());
        T s{};
        for (std::uint32_t j = 0; j < x.n; ++j) s = s + x.vecs[0][x.row * x.n + j] * x.vecs[1][x.row * x.n + j];
        return s;
    };
    def->host = dot;
    def->host_f = dot;
    def->glsl = "    float s = 0.0;\n"
                "    for (int j = 0; j < n; ++j) s += {0}[field_vec_base * n + j] * {1}[field_vec_base * n + j];\n"
                "    return s;\n";
    const auto one = F::kernel(def, 3);
    REQUIRE(one.has_value());
    const F f = *one * F{2.0};

    const std::vector<double> a{1, 2, 3, 4, 5, 6}, b{0.5, -1, 2, 3, -2, 0.25};
    const bd::NamedVec<double> named[2] = {{"a", a.data(), a.size()}, {"b", b.data(), b.size()}};
    bd::FieldInputs<double> in;
    in.named = named;
    in.named_count = 2;
    in.vec_row = 1;
    const double expected = 2.0 * (4 * 3 + 5 * -2 + 6 * 0.25);
    CHECK(f(in) == expected);

    const auto pod = bd::lower(f);
    REQUIRE(pod.has_value());
    CHECK(bits(bd::interpret(*pod, in)) == bits(expected));

    const std::vector<float> af(a.begin(), a.end()), bf(b.begin(), b.end());
    const bd::NamedVec<float> named_f[2] = {{"a", af.data(), af.size()}, {"b", bf.data(), bf.size()}};
    bd::FieldInputs<float> in_f;
    in_f.named = named_f;
    in_f.named_count = 2;
    in_f.vec_row = 1;
    CHECK(std::abs(bd::interpret(bd::converted<float>(*pod), in_f) - static_cast<float>(expected)) < 1e-5f);

    const F twice = *one + *one;
    CHECK(std::ranges::count_if(twice.ops(), [](const auto& n) { return n.op == bd::Op::Kernel; }) == 1);

    auto no_float = std::make_shared<bd::KernelDef>(*def);
    no_float->host_f = nullptr;
    const auto pod_nf = bd::lower(*F::kernel(no_float, 3));
    REQUIRE(pod_nf.has_value());
    CHECK(std::isnan(bd::interpret(bd::converted<float>(*pod_nf), in_f)));

    auto m = bd::glsl_vulkan_module();
    REQUIRE(bd::emit_scalar(m, f, "g").has_value());
    CHECK(m.code.find("float field_kernel_0(int n, int k)") != std::string::npos);
    CHECK(m.code.find("field_vec_0[field_vec_base * n + j] * field_vec_1[field_vec_base * n + j]") != std::string::npos);
    CHECK(m.code.find("field_kernel_0(3, 0)") != std::string::npos);
}

// A point field whose components each sum a different vector: every component's Sum names its own reduction,
// not the first one the module declared.
TEST_CASE("Each component of a point field calls the reduction of its own vector", "[field][pod][glsl]") {
    using F = bd::ScalarField<double>;
    using V = bd::VecField<double>;
    auto m = bd::glsl_vulkan_module();
    REQUIRE(bd::emit_vector(m, V::make(F::sum("a", 2), F::sum("b", 2), F{0.0}), "w").has_value());
    const auto body = m.code.substr(m.code.find("vec3 w(FieldIn in_)"));
    CHECK(body.find("field_sum_0(") != std::string::npos);
    CHECK(body.find("field_sum_1(") != std::string::npos);
}

// An instance past a layer's rows has no row to read: NaN in both interpreters, as At and Pick read past their vectors.
TEST_CASE("A layer read past its rows is NaN in the field and in its lowered form", "[field][pod]") {
    using F = bd::ScalarField<double>;
    const auto w = std::make_shared<const std::vector<double>>(std::vector<double>{1.0, 2.0, 3.0, 4.0, 5.0, 6.0});
    const F layer = *F::matvec_rows("x", 2, w);   // three rows of two
    const auto pod = bd::lower(layer);
    REQUIRE(pod.has_value());
    const std::vector<double> x{0.5, -1.0};
    const bd::NamedVec<double> named[] = {{"x", x.data(), x.size()}};
    bd::FieldInputs<double> in;
    in.named = named;
    in.named_count = 1;
    in.id = 2;
    CHECK(layer(in) == 5.0 * 0.5 - 6.0);
    CHECK(bd::interpret(*pod, in) == layer(in));
    in.id = 3;
    CHECK(std::isnan(layer(in)));
    CHECK(std::isnan(bd::interpret(*pod, in)));
}

// A centred Sum whose centre is the module's first vector: index 0 is a vector like any other, not "no centre".
TEST_CASE("A Sum centred on the module's first vector is emitted centred", "[field][pod][glsl]") {
    using F = bd::ScalarField<double>;
    auto m = bd::glsl_vulkan_module();
    REQUIRE(bd::emit_scalar(m, F::at("c"), "first").has_value());
    REQUIRE(bd::emit_scalar(m, F::sum("x", 3, "c"), "spread").has_value());
    REQUIRE(m.vecs.size() == 2);
    CHECK(m.vecs[0] == "c");
    CHECK(m.code.find("float x = field_vec_1[base + j] - field_vec_0[head];") != std::string::npos);
    CHECK(m.code.find("acc += x * x;") != std::string::npos);
}

// A WebGL2 fragment has no instance and no named vector to read, so a field that reads one is refused by name,
// as a noise or a gather is, rather than written into a shader that does not compile.
TEST_CASE("A WebGL2 field refuses the ops that read a named vector or the instance", "[field][pod][glsl]") {
    using F = bd::ScalarField<double>;
    const auto w = std::make_shared<const std::vector<double>>(std::vector<double>{1.0, 2.0, 3.0, 4.0});
    auto layer = F::matvec("x", 2, 0, w);
    REQUIRE(layer.has_value());
    for (const F& f : {F::sum("x", 2), F::at("x"), F::pick(w), *layer}) {
        auto m = bd::glsl_es_module();
        CHECK_FALSE(bd::emit_scalar_es(m, f, "g").has_value());
    }
}

// The prelude reads a table only where it declares the buffer the table lives in: as the instance kernels call it,
// and as the module a scene's fields are emitted into.
TEST_CASE("A GLSL prelude reads only the buffers it declares", "[field][pod][glsl]") {
    for (const std::string& p : {bd::glsl_prelude(0, 1), bd::glsl_prelude(2, 3), bd::glsl_vulkan_module().code}) {
        CHECK((p.find("field_perm[") == std::string::npos || p.find("buffer FieldPerm") != std::string::npos));
        CHECK((p.find("field_points[") == std::string::npos || p.find("buffer FieldPoints") != std::string::npos));
        CHECK((p.find("field_weights[") == std::string::npos || p.find("buffer FieldWeights") != std::string::npos));
        CHECK((p.find("field_symbols[") == std::string::npos || p.find("buffer FieldSymbols") != std::string::npos));
    }
}

// The GLSL emitter refuses what lowering refuses, and a deformation has no
// placement to emit. What it produces is compiled and checked on a device
// by `donut_live --dust-check`; here only the refusals and the data it
// carries, which need no GPU.
TEST_CASE("GLSL emission refuses a closure and a deformation, and carries the tables",
          "[field][pod][glsl]") {
    using F = bd::ScalarField<double>;
    using V = bd::VecField<double>;
    bd::GlslModule m;
    CHECK_FALSE(bd::emit_vector(m, V::opaque_of_time([](double t) { return Vec<double, 3>{t, 0, 0}; }),
                                "a").has_value());
    CHECK_FALSE(bd::emit_placement(m, V::make(F::point(0), F{0.0}, F{0.0}) + V::point(), "b")
                    .has_value());

    algebra::PerlinNoise n(3);
    auto table = std::make_shared<const std::vector<Vec<double, 3>>>(
        std::vector<Vec<double, 3>>{{1.0, 2.0, 3.0}, {4.0, 5.0, 6.0}});
    auto motion = V::point() + V::make(noise(n, F::hash(1u), F::t(), F{0.0}),
                                       gather(table, F::hash(2u) * F{2.0}, 1), F{0.0});
    REQUIRE(motion.is_placement());
    REQUIRE(bd::emit_placement(m, motion, "c").has_value());
    CHECK(m.perm.size() == 512);
    CHECK(m.points.size() == 6);
    CHECK(m.code.find("void c_place(") != std::string::npos);
    CHECK(m.code.find("field_noise(0u") != std::string::npos);
}

TEST_CASE("Log, Exp and Abs lower to GLSL's own log, exp and abs", "[field][pod][glsl]") {
    using F = bd::ScalarField<double>;
    bd::GlslModule m;
    REQUIRE(bd::emit_scalar(m, log(F::u() + F{1.0}) * exp(F::v()) + abs(F::v() - F{0.5}), "le").has_value());
    CHECK(m.code.find("log(") != std::string::npos);
    CHECK(m.code.find("exp(") != std::string::npos);
    CHECK(m.code.find("abs(") != std::string::npos);
    // and the interpreter agrees with the field, bit for bit, where log is defined
    const auto f = log(F::u() + F{1.0}) * exp(F::v()) + abs(F::v() - F{0.5});
    const auto pod = bd::lower(f);
    REQUIRE(pod.has_value());
    for (double u : {0.0, 0.5, 3.0})
        for (double v : {-2.0, 0.0, 1.5})
            CHECK(bits(bd::interpret(*pod, u, v)) == bits(f(u, v)));
}
