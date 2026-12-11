#pragma once

// A `LayerNet` (algebra/models/network.hpp) as programs of the field IR, one a vector it writes: for each layer
// its input's mean and variance (`Sum`, plain and centred: one value), the normed input (`At`, `at_head`, `Pick`:
// one value a channel), and the layer itself (`matvec_rows` and `Pick`: one value a row). A program reads the
// vectors the ones before it wrote by name, so a caller runs them in order, each for `count` instances (the
// instance its `FieldInputs::id`, on a device `field_id`); the weights are numbers the programs read, so another
// net of the same widths is the same code. Each program computes what `LayerNet::value` does, in its order.

#include <spatium/_export_macro.hpp>
#ifndef SPATIUM_BUILDING_MODULE
#  include <spatium/algebra/models/network.hpp>
#  include <spatium/io/field.hpp>
#  include <cstdint>
#  include <memory>
#  include <string>
#  include <vector>
#endif

SPATIUM_EXPORT namespace spatium::io::build {

// One program: the vector it writes, how many entries, and the field that computes the entry at the instance.
template<Scalar T = double>
struct LayerStage {
    std::string out;
    std::uint32_t count = 0;
    Field<T> field;
};

// The input is the vector `x`; layer l writes `mean{l}`, `var{l}`, `z{l}` and `h{l+1}`, the last of them the output.
template<Scalar T>
std::vector<LayerStage<T>> layer_stages(const LayerNet<T>& net) {
    using F = Field<T>;
    std::vector<LayerStage<T>> out;
    const auto& layers = net.layers();
    for (std::size_t l = 0; l < layers.size(); ++l) {
        const auto& L = layers[l];
        const auto n = static_cast<std::uint32_t>(L.n_in);
        const std::string x = l == 0 ? "x" : "h" + std::to_string(l), s = std::to_string(l);
        const F inv(T(1.0 / static_cast<double>(L.n_in)));
        const auto vec = [](const std::vector<T>& v) { return std::make_shared<const std::vector<T>>(v); };
        out.push_back({"mean" + s, 1, F::sum(x, n) * inv});
        out.push_back({"var" + s, 1, F::sum(x, n, "mean" + s) * inv});
        out.push_back({"z" + s, n,
                       (F::at(x) - F::at_head("mean" + s, n)) / sqrt(F::at_head("var" + s, n) + F(T(LayerNet<T>::eps))) *
                               F::pick(vec(L.gain)) + F::pick(vec(L.shift))});
        F y = *F::matvec_rows("z" + s, n, vec(L.w)) + F::pick(vec(L.bias));
        if (l + 1 < layers.size()) y = max(y, F(T{0}));
        out.push_back({"h" + std::to_string(l + 1), static_cast<std::uint32_t>(L.n_out), std::move(y)});
    }
    return out;
}

} // namespace spatium::io::build
