// A net of several layers, each after a layer norm, as programs of the field IR: the consumer of the IR's vector
// ops (`Sum` plain and centred, `At`, `at_head`, `Pick`, `matvec_rows`).
//
// Each claim is held against a second route: the programs, run in order, compute what `LayerNet::value` computes, to
// the bit; lowered, the plain-data interpreter computes the same to the bit, and its fp32 twin to a float's rounding
// (the device route, the same programs as GLSL, is in test_compute.cpp). The claim the programs exist for -- the
// weights are data -- is held as two nets of one shape emitting the same shader text and different weights. The case
// it must fail: a variance summed uncentred is another number.

#include <catch2/catch_test_macros.hpp>
#include <spatium/algebra/models/network.hpp>
#include <spatium/io/field.hpp>
#include <spatium/io/field_glsl.hpp>
#include <spatium/io/field_layers.hpp>
#include <spatium/io/field_pod.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <map>
#include <random>
#include <string>
#include <vector>

namespace bd = spatium::io::build;
using F = bd::Field<double>;

namespace {

// The programs run in order on the input, each entry by `entry(stage index, inputs)`; every vector, by name.
template<class T, class Entry>
std::map<std::string, std::vector<T>> run(const std::vector<bd::LayerStage<double>>& stages, const std::vector<T>& x,
                                          Entry&& entry) {
    std::map<std::string, std::vector<T>> vecs{{"x", x}};
    for (std::size_t s = 0; s < stages.size(); ++s) {
        std::vector<bd::NamedVec<T>> named;
        for (const auto& [name, v] : vecs) named.push_back({name, v.data(), v.size()});
        bd::FieldInputs<T> in;
        in.named = named.data();
        in.named_count = named.size();
        std::vector<T> out(stages[s].count);
        for (std::uint32_t i = 0; i < stages[s].count; ++i) {
            in.id = i;
            out[i] = entry(s, in);
        }
        vecs[stages[s].out] = std::move(out);
    }
    return vecs;
}

std::vector<double> input(std::size_t n, std::uint64_t seed) {
    std::mt19937_64 rng(seed);
    std::normal_distribution<double> d(0.3, 1.5);
    std::vector<double> x(n);
    for (auto& v : x) v = d(rng);
    return x;
}

}  // namespace

TEST_CASE("A layer net's programs compute what the net computes, to the bit, and so does their lowered form",
          "[field][layers]") {
    const auto net = spatium::LayerNet<>::random({5, 7, 6, 3}, 11);
    const auto stages = bd::layer_stages(net);
    REQUIRE(stages.size() == 12);
    CHECK(stages.back().out == "h3");
    std::vector<bd::PodField<double>> pods;
    std::vector<bd::PodField<float>> twins;
    for (const auto& st : stages) {
        auto p = bd::lower(st.field);
        REQUIRE(p.has_value());
        twins.push_back(bd::narrowed(*p));
        pods.push_back(std::move(*p));
    }
    double worst = 0;
    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
        const auto x = input(5, seed);
        const auto want = net.value(x);
        const auto field = run(stages, x, [&](std::size_t s, const bd::FieldInputs<double>& in) { return stages[s].field(in); });
        const auto lowered = run(stages, x, [&](std::size_t s, const bd::FieldInputs<double>& in) { return bd::interpret(pods[s], in); });
        const auto fp32 = run(stages, std::vector<float>(x.begin(), x.end()),
                              [&](std::size_t s, const bd::FieldInputs<float>& in) { return bd::interpret(twins[s], in); });
        REQUIRE(want.size() == 3);
        for (std::size_t i = 0; i < want.size(); ++i) {
            CHECK(std::bit_cast<std::uint64_t>(field.at("h3")[i]) == std::bit_cast<std::uint64_t>(want[i]));
            CHECK(std::bit_cast<std::uint64_t>(lowered.at("h3")[i]) == std::bit_cast<std::uint64_t>(want[i]));
            worst = std::max(worst, std::abs(double(fp32.at("h3")[i]) - want[i]) / (1 + std::abs(want[i])));
        }
    }
    CHECK(worst < 1e-5);
    CHECK(worst > 0);   // the twin rounds: a second route, not the same one
}

TEST_CASE("Two layer nets of one shape are one program, and a variance summed uncentred is another number",
          "[field][layers][glsl]") {
    const auto a = spatium::LayerNet<>::random({4, 8, 2}, 1), b = spatium::LayerNet<>::random({4, 8, 2}, 2);
    const auto emit = [](const spatium::LayerNet<>& n) {
        auto m = bd::glsl_vulkan_module();
        m.share_blocks = false;
        for (const auto& st : bd::layer_stages(n)) REQUIRE(bd::emit_scalar(m, st.field, "layer_" + st.out).has_value());
        return m;
    };
    const auto ma = emit(a), mb = emit(b);
    CHECK(ma.code == mb.code);
    CHECK(ma.weights != mb.weights);
    CHECK(ma.code.find("field_matvec_rows_") != std::string::npos);
    CHECK(ma.code.find("field_pick(") != std::string::npos);   // the norm's gain and shift, the layer's bias
    CHECK(ma.sums.size() == 4);   // a plain and a centred sum a layer

    // the case it must fail: the variance as a plain sum of the input reads another number
    auto stages = bd::layer_stages(a);
    const auto x = input(4, 3);
    const auto good = run(stages, x, [&](std::size_t s, const bd::FieldInputs<double>& in) { return stages[s].field(in); });
    stages[1].field = F::sum("x", 4) * F(0.25);
    const auto bad = run(stages, x, [&](std::size_t s, const bd::FieldInputs<double>& in) { return stages[s].field(in); });
    CHECK(good.at("h2") == a.value(x));
    CHECK(bad.at("var0") != good.at("var0"));
    CHECK(bad.at("h2") != a.value(x));
}
