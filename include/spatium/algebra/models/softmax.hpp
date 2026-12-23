#pragma once

#include <spatium/_export_macro.hpp>
#ifndef SPATIUM_BUILDING_MODULE
#  include <spatium/core/concepts.hpp>
#  include <array>
#  include <cassert>
#  include <cmath>
#  include <cstddef>
#  include <ranges>
#  include <span>
#endif

SPATIUM_EXPORT namespace spatium::inline algebra {

// ── From scores, not probabilities ─────────────────────────────────
//
// A model gives scores (logits); its distribution is softmax(s), p_i = exp(s_i) / sum_j exp(s_j). Taking the
// probabilities first loses what the scores say where a chance is tiny (statistics/information.hpp takes
// probabilities), and exp overflows past s ~ 709, so these work on the scores with the largest taken out:
//
//   log_sum_exp(s)                  log sum exp(s_i) as {top, log_total}: top the largest score, log_total the log
//                                   of sum exp(s_i - top), each term at most 1; over any range, walked twice, so
//                                   scores computed on the fly need no buffer (LinearSoftmax's are)
//   cross_entropy_of_scores(s, y)   -log p_y = log_sum_exp(s) - s_y, and its gradient at the scores, p - e_y, into
//                                   `grad` when one is given; computed in the scalar of `grad` (a float score is
//                                   read as a double)

template <class T> struct LogSumExp {
    T top, log_total;
    T value() const { return top + log_total; }
};

template <std::ranges::forward_range R, class T = std::remove_cvref_t<std::ranges::range_value_t<R>>>
LogSumExp<T> log_sum_exp(R&& scores) {
    using std::exp;
    using std::log;
    auto it = std::ranges::begin(scores);
    T top = T(*it);
    for (++it; it != std::ranges::end(scores); ++it)
        if (const T s = T(*it); s > top)
            top = s;
    T total{0};
    for (const auto& s : scores)
        total = total + exp(T(s) - top);
    return {top, log(total)};
}

template <class T, class S> T cross_entropy_of_scores(std::span<const S> s, std::size_t y, std::span<T> grad = {}) {
    using std::exp;
    const T lse = log_sum_exp(s | std::views::transform([](const S& x) { return T(x); })).value();
    if (!grad.empty()) {
        assert(grad.size() == s.size());
        for (std::size_t c = 0; c < s.size(); ++c)
            grad[c] = exp(T(s[c]) - lse) - (c == y ? T{1} : T{0});
    }
    return lse - T(s[y]);
}

// ── A softmax over a linear score ─────────────────────────────────
//
// A list of candidates, each a row of K numbers, and one weight per column: the score of a row
// is weight . row, and the chance of a candidate is exp(score / temperature) normalised over
// the list. The model is the function and its gradient, nothing more; how the weights move is
// the step rule's (algebra/analysis/optimize.hpp), and what a row is made of is the caller's
// (a move's, in discrete/move_features.hpp).
//
// Nothing here allocates. `distribution` writes into a buffer the caller gives; `sample`,
// `cross_entropy` and `gradient` walk the list twice, once for the largest score and the sum,
// once for each candidate's chance, so they need no buffer at all.
//
// Templated on the scalar like the rest of algebra/, so the gradient written here can be held
// against `Dual` carried through `cross_entropy`. The highest score is `choose`, which is what
// `Chooser` asks.

template <std::size_t K, Scalar T = double> class LinearSoftmax {
  public:
    using Row = std::array<T, K>;
    using Weights = std::array<T, K>;

    LinearSoftmax() = default;
    explicit LinearSoftmax(const Weights& w) : weights_(w) {}

    T score(const Row& x) const {
        T s{0};
        for (std::size_t i = 0; i < K; ++i)
            s = s + weights_[i] * x[i];
        return s;
    }

    // The chance of each candidate, written into `out` (one per candidate). At temperature 1 it
    // is the learned distribution; a large one is uniform, a small one the best candidate.
    void distribution(std::span<const Row> list, std::span<T> out, T temperature = T{1}) const {
        assert(out.size() == list.size());
        const Normaliser n = normaliser(list, temperature);
        for (std::size_t i = 0; i < list.size(); ++i)
            out[i] = n.chance(score(list[i]));
    }

    // The candidate a uniform draw `u` in [0, 1) lands on in the distribution.
    std::size_t sample(std::span<const Row> list, T u, T temperature = T{1}) const {
        const Normaliser n = normaliser(list, temperature);
        T acc{0};
        for (std::size_t i = 0; i < list.size(); ++i)
            if (u < (acc = acc + n.chance(score(list[i]))))
                return i;
        return list.size() - 1;
    }

    // The highest score, the first of equals.
    std::size_t choose(std::span<const Row> list) const {
        std::size_t best = 0;
        T top = score(list[0]);
        for (std::size_t i = 1; i < list.size(); ++i)
            if (const T s = score(list[i]); s > top)
                top = s, best = i;
        return best;
    }

    // -sum_i target[i] log p[i]: how surprised the model is by the target distribution. At a
    // temperature, p is the distribution at that temperature: distilling a teacher is this with
    // the teacher's distribution at the same temperature as the target, and T^2 times it is the
    // usual scale (the gradient below is then T times the difference of the two distributions).
    T cross_entropy(std::span<const Row> list, std::span<const T> target, T temperature = T{1}) const {
        const Normaliser n = normaliser(list, temperature);
        T loss{0};
        for (std::size_t i = 0; i < list.size(); ++i)
            if (target[i] != T{0})
                loss = loss - target[i] * n.log_chance(score(list[i]));
        return loss;
    }
    // The same for one candidate chosen: -log p[chosen].
    T cross_entropy(std::span<const Row> list, std::size_t chosen) const {
        return -normaliser(list, T{1}).log_chance(score(list[chosen]));
    }

    // The gradient of the cross-entropy in the weights: sum_i (p[i] - target[i]) row[i] /
    // temperature.
    Weights gradient(std::span<const Row> list, std::span<const T> target, T temperature = T{1}) const {
        const Normaliser n = normaliser(list, temperature);
        Weights g{};
        for (std::size_t i = 0; i < list.size(); ++i) {
            const T pull = (n.chance(score(list[i])) - target[i]) / temperature;
            for (std::size_t j = 0; j < K; ++j)
                g[j] = g[j] + pull * list[i][j];
        }
        return g;
    }
    // The same for one candidate chosen.
    Weights gradient(std::span<const Row> list, std::size_t chosen) const {
        const Normaliser n = normaliser(list, T{1});
        Weights g{};
        for (std::size_t i = 0; i < list.size(); ++i) {
            const T pull = n.chance(score(list[i])) - (i == chosen ? T{1} : T{0});
            for (std::size_t j = 0; j < K; ++j)
                g[j] = g[j] + pull * list[i][j];
        }
        return g;
    }

    const Weights& weights() const { return weights_; }
    Weights& weights() { return weights_; }

  private:
    // exp(s / temperature - top) / total, with top the largest scaled score: no exponent overflows.
    struct Normaliser {
        T temperature, top, log_total;
        T log_chance(T s) const { return s / temperature - top - log_total; }
        T chance(T s) const {
            using std::exp;
            return exp(log_chance(s));
        }
    };

    Normaliser normaliser(std::span<const Row> list, T temperature) const {
        const LogSumExp<T> lse = log_sum_exp(list | std::views::transform([&](const Row& x) { return score(x) / temperature; }));
        return {temperature, lse.top, lse.log_total};
    }

    Weights weights_{};
};

static_assert(Chooser<LinearSoftmax<4>, std::span<const std::array<double, 4>>>);

} // namespace spatium::algebra
