// The dense factorizations' choice of path: with Eigen3 compiled in, float, double and long double
// at or beyond dense_eigen_from go through Eigen and give what Jacobi gives; below it, for every
// other Scalar, and in a build without Eigen, the native path is the one taken.
#include <spatium/algebra/eigen_decomp.hpp>
#include <spatium/algebra/svd.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <random>

using namespace spatium;

namespace {

template<std::size_t N>
Matrix<double, N, N> random_symmetric(unsigned seed) {
    std::mt19937 rng(seed);
    std::normal_distribution<double> nd(0.0, 1.0);
    Matrix<double, N, N> S{};
    for (std::size_t r = 0; r < N; ++r)
        for (std::size_t c = 0; c <= r; ++c) S(r, c) = S(c, r) = nd(rng);
    return S;
}

template<std::size_t M, std::size_t N>
Matrix<double, M, N> random_matrix(unsigned seed) {
    std::mt19937 rng(seed);
    std::normal_distribution<double> nd(0.0, 1.0);
    Matrix<double, M, N> A{};
    for (auto& x : A.data) x = nd(rng);
    return A;
}

template<class T, std::size_t R, std::size_t C>
double fro(const Matrix<T, R, C>& m) {
    double s = 0;
    for (const auto& x : m.data) s += double(x) * double(x);
    return std::sqrt(s);
}

template<std::size_t M, std::size_t N>
void check_svd(const Matrix<double, M, N>& A) {
    constexpr std::size_t K = (M < N) ? M : N;
    const auto r = svd(A);                           // Eigen
    for (std::size_t k = 0; k + 1 < K; ++k)
        CHECK(r.singular_values[k] >= r.singular_values[k + 1]);
    for (std::size_t k = 0; k < K; ++k) {
        CHECK(r.singular_values[k] >= 0.0);
        CHECK(r.U.col(k).norm() == Catch::Approx(1.0).margin(1e-12));
        CHECK(r.V.col(k).norm() == Catch::Approx(1.0).margin(1e-12));
    }
    for (std::size_t i = 0; i + 1 < K; ++i) {
        CHECK(std::abs(r.U.col(i).dot(r.U.col(i + 1))) < 1e-12);
        CHECK(std::abs(r.V.col(i).dot(r.V.col(i + 1))) < 1e-12);
    }
    CHECK(fro(reconstruct(r) - A) < 1e-12);
}

} // namespace

TEST_CASE("the dense paths choose by Scalar and size", "[dense][eigen_decomp][svd]") {
#if defined(SPATIUM_HAS_EIGEN) && SPATIUM_HAS_EIGEN
    const bool has = true;
#else
    const bool has = false;
#endif
    // never for the small sizes the geometry uses
    STATIC_REQUIRE_FALSE(dense_uses_eigen<double, 3>);
    STATIC_REQUIRE_FALSE(dense_uses_eigen<double, 4>);
    STATIC_REQUIRE_FALSE(dense_uses_eigen<double, dense_eigen_from - 1>);
    // never for a Scalar that is not plain floating point
    STATIC_REQUIRE_FALSE(dense_uses_eigen<int, 8>);
    // from the threshold, only when Eigen is compiled in
    STATIC_REQUIRE(dense_uses_eigen<double, dense_eigen_from> == has);
    STATIC_REQUIRE(dense_uses_eigen<float, 16> == has);
    STATIC_REQUIRE(dense_uses_eigen<long double, 96> == has);
    CHECK(dense_eigen_from == 8);
}

#if defined(SPATIUM_HAS_EIGEN) && SPATIUM_HAS_EIGEN
template<std::size_t N>
void check_eig() {
    for (unsigned seed = 1; seed <= 5; ++seed) {
        const auto S = random_symmetric<N>(seed);
        const auto a = eigen_decompose(S);            // Eigen
        const auto b = eigen_decompose_jacobi(S);     // native
        for (std::size_t i = 0; i + 1 < N; ++i) CHECK(a.values[static_cast<std::size_t>(i)] <= a.values[static_cast<std::size_t>(i) + 1]);
        for (std::size_t i = 0; i < N; ++i) CHECK(a.values[static_cast<std::size_t>(i)] == Catch::Approx(b.values[static_cast<std::size_t>(i)]).margin(1e-12));
        CHECK(fro(a.vectors.transpose() * a.vectors - Matrix<double, N, N>::identity()) < 1e-12);
        Matrix<double, N, N> D{};
        for (std::size_t i = 0; i < N; ++i) D(i, i) = a.values[static_cast<std::size_t>(i)];
        // reconstructed in the native Matrix, so the residual measures only the answer
        CHECK(fro(a.vectors * D * a.vectors.transpose() - S) < 1e-12);
    }
}

template<std::size_t N>
void check_svd_sizes() {
    for (unsigned seed = 1; seed <= 3; ++seed) {
        check_svd(random_matrix<N, N>(seed));
        check_svd(random_matrix<N, N / 2>(seed + 100));
        check_svd(random_matrix<N / 2, N>(seed + 200));
    }
    // an ill-conditioned matrix: the normal equations square the condition number, Jacobi does not
    auto A = random_matrix<N, N>(7);
    for (std::size_t i = 2; i < N; ++i) A(i, i) *= 1e-9;      // condition about 1e9, squared 1e18
    check_svd(A);
}

// What the Eigen path is for, as a case the native one must fail: the normal equations square the condition
// number, so they lose the small singular values. A = Q1 diag(sigma) Q2^T with sigma known, from 1 down to
// 1e-9 (Q1, Q2 orthogonal, the eigenvectors of two symmetric matrices): the native path's smallest singular
// value is wrong in its leading digits, the Eigen path's right to about 1e-7 of itself. (Neither the matrix
// rebuilt nor ||A v - sigma u|| shows it: the native path's u is A v / sigma.)
TEST_CASE("the normal-equation SVD loses the small singular values the Eigen path keeps", "[dense][svd]") {
    constexpr std::size_t N = 12;
    const auto q1 = eigen_decompose_jacobi(random_symmetric<N>(3)).vectors, q2 = eigen_decompose_jacobi(random_symmetric<N>(4)).vectors;
    Matrix<double, N, N> D{};
    for (std::size_t i = 0; i < N; ++i) D(i, i) = std::pow(10.0, -9.0 * double(i) / double(N - 1));
    const Matrix<double, N, N> A = q1 * D * q2.transpose();
    const double want = D(N - 1, N - 1);
    const double dense = std::abs(svd(A).singular_values[N - 1] - want) / want;
    const double normal = std::abs(svd_normal(A).singular_values[N - 1] - want) / want;
    INFO("smallest singular value " << want << ", relative error: Eigen " << dense << ", normal equations " << normal);
    CHECK(dense < 1e-6);
    CHECK(normal > 1e-2);
}

TEST_CASE("the Eigen path of the dense factorizations", "[dense][eigen_decomp][svd]") {
    check_eig<8>();
    check_eig<9>();
    check_eig<16>();
    check_svd_sizes<8>();
    check_svd_sizes<12>();
}
#endif
