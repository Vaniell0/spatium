#pragma once

#include <spatium/_export_macro.hpp>
#ifndef SPATIUM_BUILDING_MODULE
#  include <spatium/core/concepts.hpp>
#  include <spatium/core/error.hpp>
#  include <spatium/algebra/vector.hpp>
#  include <spatium/algebra/matrix.hpp>
#  include <spatium/algebra/groups/so3.hpp>
#  include <spatium/algebra/noise.hpp>
#  include <bit>
#  include <cassert>
#  include <algorithm>
#  include <array>
#  include <atomic>
#  include <cmath>
#  include <cstddef>
#  include <cstdint>
#  include <cstring>
#  include <format>
#  include <functional>
#  include <limits>
#  include <map>
#  include <memory>
#  include <mutex>
#  include <string>
#  include <type_traits>
#  include <typeindex>
#  include <unordered_map>
#  include <utility>
#  include <vector>
#endif

// A Field is an expression over (u, v) in which an opaque callable is a
// *leaf*, not an alternative to the expression.
//
// The distinction is the whole design. Under "a field is either a tree or
// a callable", a user picks a representation where they declare the field
// and silently forfeits caching, lowering and hoisting for the entire
// field. Under "a tree whose leaves may be opaque", composing a
// structural field with an opaque one keeps the outer structure and loses
// exactly one leaf. "Is this lowerable" is then *derived* by looking for
// opaque leaves, never declared and never kept in sync by hand.
//
// ── Representation: a flat pool in topological order ─────────────
//
// A Field is logically a tree. It is represented as a vector of tagged
// ops with children stored before their parents, the root last.
//
// Merging equal ops on append (see "Merging equal ops" below) is a
// consequence of the layout, not the reason for it. The reason is that a
// topologically ordered array evaluates in ONE LINEAR PASS: a loop over indices where each op reads
// children already computed. No recursion, no explicit stack, no
// branching on depth. That is the shape a GPU can run, and the shape a
// linked tree cannot provide without first being flattened -- so building
// the linked form would mean writing the flattening anyway.
//
// **APPEND-ONLY. Inserting into the middle is forbidden.** Topological
// order is an obligation this type owes its own evaluator, not a property
// it gets for free. It holds today for a structural reason: a node can
// only name indices that already exist, and larger indices do not exist
// yet. An operation that inserted in the middle would renumber nothing
// and break it *silently* -- the first evaluation would read an
// uncomputed child and return whatever was in the scratch slot. Every
// builder below therefore appends, and the invariant is asserted per
// appended node in Debug rather than trusted -- O(1) where it can break,
// not an O(n) re-derivation afterwards that it still holds.
//
// **A Field owns its pool. This is a value type.** Copying copies the
// ops; `+=` appends into this field's own vector and cannot be observed
// by any other field, the same way `std::string::operator+=` cannot.
// `c = a + b` leaves `a` and `b` untouched, which is why it must copy and
// is therefore O(n) -- and why `+=` exists as the linear way to build a
// field term by term.
//
// The price of that, stated so nobody has to discover it: **copying a
// Field copies its pool.** `f1 = f2` is O(ops), like `std::string`
// without COW, not a pointer bump. Fields are small (single digits of
// ops in every use so far) so this is cheap, but it is linear rather than
// free, and passing one to something that stores a
// `std::function<T(T,T)>` -- `offset_surface`, for instance -- makes a
// copy there too. The node keeps the Field, so structure stays visible to
// the report and to lowering; it is the evaluation path that wraps.
//
// Saying that precisely matters, because the obvious phrase for what the
// builders do -- "append, never mutate" -- is borrowed from a *shared*
// pool design (ROADMAP's, where a Field is a range into a pool other
// fields also index) and would be describing a guarantee this code does
// not need and does not give. Here append-only protects exactly one
// thing: **topological order**, because a node can only name indices that
// already exist. It protects nothing about aliasing, since there is no
// aliasing to protect. If Field ever becomes (shared_ptr<Pool>, range) --
// which is what substitution f(g) across many fields would want -- then
// the aliasing guarantee has to be added *and* proved, not inherited from
// this sentence.
//
// **Known boundary: this leaks under interactive editing.** Append-never-
// mutate means superseded ops stay. For a trace built once and rendered
// many times that is free; for a live-reloaded scene it grows without
// bound, and this pool is the first thing that would have to change.
// Named here so it is not rediscovered as a bug.
//
// ── Merging equal ops ────────────────────────────────────────────
//
// Appending an op first looks for one with the same code, the same
// children and the same immediates, and names that one instead of adding
// a copy. A field built as `(u * 3 + a) * sin(v) + (u * 5 + b) * sin(v)`
// holds `u`, `v` and `sin(v)` once. Order and append-only are unchanged:
// a merged op is an *earlier* index, so a child still precedes its parent
// and nothing is inserted anywhere.
//
// What is compared is the op's whole meaning, or the op is not merged:
//   - a `Const` by bit pattern, so `-0.0` and `0.0` stay two ops and so do
//     two NaNs with different payloads; for a scalar other than float and
//     double (no portable bit pattern) a `Const` is never merged;
//   - a `Noise` by its 512-byte table and a `Gather` by every point of its
//     table, never by the address of the shared_ptr alone;
//   - an `Opaque` leaf is NEVER merged. A callable cannot be compared, and
//     two closures of one type may capture different state. A parent of two
//     different leaves differs in its children, so it is not merged either.
// The root stays the last op: the parent that an append or a unary
// builder adds is always pushed, never looked up.
//
// Appending another field (`+=`, the binary operators, `noise`) renumbers
// its ops through a table, since a merged op lands at an index that is not
// "old index plus the old size".
//
// The lookup is a flat open-addressing table of op indices inside the
// Field. It is built lazily, on the first append that needs it, and
// brought up to date by scanning only the ops it has not seen, so a
// Field that is only evaluated or copied pays one `std::vector<uint32_t>`
// copy for it (a fraction of the ops it indexes) and a Field built by
// `+=` pays O(1) per op. A node-based map would cost an allocation per op
// on every copy.
//
// `reachable_from_root()` drops ops nothing reads. The builders cannot
// leave one, but a pool assembled elsewhere can, and lowering calls it so
// that a dead op never reaches a device.
//
// ── Content identity ─────────────────────────────────────────────
//
// `content_id(i)` names what op `i` COMPUTES, Merkle style: a hash of its
// code, its immediates and the ids of its children, never of where it sits
// in the pool. Two fields built separately, or built in a different order,
// or with dead ops left in, give the same id to the same expression, and
// changing one leaf changes the id of that leaf and of every op above it
// and of nothing else. `content_id()` is the root's. Ids are cached per
// Field in a flat vector brought up to date by scanning only the ops it
// has not seen (the lookup index above works the same way), and dropped
// wherever ops are edited in place (`index_reset()`).
//
// A hash match is only a CANDIDATE. `same_value(a, b)` answers "equal"
// only after comparing the two fields' canonical descriptions word for
// word: a collision can therefore make two different fields look the same
// to the hash and never to `same_value`. The other direction is allowed to
// err: a field that cannot be described exactly (an `Opaque` leaf the
// library cannot tell from another, a scalar type with no portable bit
// pattern) is reported as different from everything, including itself
// rebuilt, because a false "changed" costs a recomputation and a false
// "unchanged" is a wrong picture.
//
// What an `Opaque` leaf is identified by:
//   - a capturing callable gets a serial number at construction, carried
//     by every copy of the field, so a copy is equal to the original and a
//     freshly written callable is different from both;
//   - a stateless one (an empty closure type) is identified by its type,
//     since two instances of one empty type cannot differ.
// `Noise` is identified by its whole 512-byte table and `Gather` by every
// point of its table, never by an address.
//
// Not thread-safe to call concurrently on ONE field (the cache is filled
// in lazily); evaluation, which never touches it, stays so.
//
// **RTTI is required**, and not newly so: `Trace` already stores the
// exact analytic form in a `std::any`, which cannot exist without it.
// `typeid(F)` on an opaque leaf adds no requirement that the DSL did not
// already have. Spatium does not build with `-fno-rtti` and does not
// pretend to.

SPATIUM_EXPORT namespace spatium::io::build {

namespace detail {

// The one mixing step identities are built from.
inline std::uint64_t id_mix(std::uint64_t h, std::uint64_t x) {
    h = (h ^ x) * 0x9e3779b97f4a7c15ull;
    return h ^ (h >> 32);
}

// Ids are masked on the way out. All ones, so a no-op, except in a test
// that wants every id to collide and checks that equality is still decided
// by comparing descriptions (tests/test_content_identity.cpp). Set it
// before building the fields it should apply to: ids cached earlier keep
// the mask they were made under.
inline std::atomic<std::uint64_t> id_mask{~std::uint64_t{0}};
inline std::uint64_t id_finish(std::uint64_t h) { return h & id_mask.load(std::memory_order_relaxed); }

// A callable that has to be told apart from every other. Below 2^63.
inline std::uint64_t fresh_serial() {
    static std::atomic<std::uint64_t> next{0};
    return ++next;
}

// A closure type, as a small integer that is exact (no hash to collide):
// the same type always gets the same number. Tagged with the top bit so it
// is never a `fresh_serial`.
inline std::uint64_t type_serial(const std::type_index& t) {
    static std::mutex m;
    static std::unordered_map<std::type_index, std::uint64_t> seen;
    const std::lock_guard lock(m);
    return seen.try_emplace(t, seen.size() + 1).first->second | (std::uint64_t{1} << 63);
}

// What an opaque leaf is identified by; see "Content identity".
inline std::uint64_t opaque_identity(const std::type_index& t, bool stateless) {
    return stateless ? type_serial(t) : fresh_serial();
}

template<class T>
inline constexpr bool bit_comparable = std::is_same_v<T, float> || std::is_same_v<T, double>;

template<class T>
std::uint64_t scalar_bits(const T& x) {
    if constexpr (std::is_same_v<T, float>) return std::bit_cast<std::uint32_t>(x);
    else if constexpr (std::is_same_v<T, double>) return std::bit_cast<std::uint64_t>(x);
    else return 0;
}

// `std::move_only_function` where the standard library has it, and where it does not -- libc++,
// so WebAssembly through Emscripten and clang hosts built against it -- an owner of the same
// shape: a callable held by `unique_ptr`, moved and never copied, called const. Only what the
// motion slots below use: construction from a callable, emptiness, the call.
#if defined(__cpp_lib_move_only_function)
template<class Signature>
using move_only_function = std::move_only_function<Signature>;
#else
template<class Signature>
class move_only_function;

template<class R, class... Args>
class move_only_function<R(Args...) const> {
    struct Base {
        virtual ~Base() = default;
        virtual R call(Args... args) const = 0;
    };
    template<class F>
    struct Held final : Base {
        F f;
        explicit Held(F&& g) : f(std::move(g)) {}
        explicit Held(const F& g) : f(g) {}
        R call(Args... args) const override { return std::invoke(f, std::forward<Args>(args)...); }
    };
    std::unique_ptr<Base> held_;

public:
    move_only_function() noexcept = default;
    move_only_function(std::nullptr_t) noexcept {}
    template<class F>
        requires(!std::same_as<std::remove_cvref_t<F>, move_only_function> &&
                 std::is_invocable_r_v<R, const std::decay_t<F>&, Args...>)
    move_only_function(F&& f) : held_(std::make_unique<Held<std::decay_t<F>>>(std::forward<F>(f))) {}
    move_only_function(move_only_function&&) noexcept = default;
    move_only_function& operator=(move_only_function&&) noexcept = default;
    move_only_function& operator=(std::nullptr_t) noexcept {
        held_.reset();
        return *this;
    }
    explicit operator bool() const noexcept { return static_cast<bool>(held_); }
    R operator()(Args... args) const { return held_->call(std::forward<Args>(args)...); }
};
#endif

}  // namespace detail

enum class Op : std::uint8_t {
    Const,   // a literal; `value`
    U,       // the first parameter
    V,       // the second parameter
    Add, Sub, Mul, Div,

    // Min and Max, and they earn their place rather than rounding out a
    // set. Without them the vocabulary cannot clamp, and without a clamp
    // it cannot write a smoothstep -- which is what twenty of the donut's
    // twenty-four motion factors are. The arithmetic half of a smoothstep
    // (`e * e * (3 - 2 * e)`) was always expressible; `std::clamp` in
    // front of it was the entire reason those factors had to be closures.
    //
    // They are also the right kind of addition: total on every input,
    // needing no branch a consumer has to model, and a single native
    // instruction on every target an export would aim at.
    Min, Max,

    // The rest were each found by reading a leaf that could not be written
    // without them, not by filling out a list. See `docs/gpu-abi-design.md`
    // for the vocabulary they were checked against.
    //
    // Sin and Cos, because the icing's drip is noise sampled around the
    // ring at (cos u, sin u) -- a circle, so that the field closes on
    // itself where u wraps. One child each.
    Sin, Cos,

    // 1 where the first child is less than the second, 0 otherwise.
    //
    // This is the decision about booleans the cube's hard step was waiting
    // on, and the decision is to not have them: a comparison yields a
    // scalar that is exactly 0 or exactly 1, the way GLSL's `step` does,
    // so the IR keeps one value type and a select is a multiply. The
    // cube's `time < 0.12 ? 1.0 : 0.0` is then `less(t, 0.12)`, the same
    // two values bit for bit.
    Less,

    // Perlin noise of three children, from the table carried in `noise`.
    // Every field on the donut's surfaces is built on it, and a noise
    // table is data -- 512 bytes fixed by a seed -- so it does not need to
    // be a closure to be carried along.
    Noise,

    // Inputs that are not a surface parameter, for fields evaluated per
    // *instance*: which instance (`Id`), where it started (`Origin`, one
    // component, `k`), and the point being coloured (`Point`, `k`). A
    // field evaluated over (u, v) reads them as zero.
    //
    // They exist because the donut's dust is a million particles sharing
    // one field, and every one of its four remaining closures began by
    // telling the particles apart -- which, without these, only a closure
    // could do.
    Id, Origin, Point,

    // A number in [0, 1) that is fixed per instance and per `salt` (in
    // `k`): the instance index through FNV and an avalanche, reduced mod
    // 10^6. Integer arithmetic only, so a host in fp64 and a device in fp32
    // hash the same integers to the same bits before either converts.
    Hash,

    // One child. For the distance a colour fades over.
    Sqrt,

    // Component `k` of the point at `floor(child)` in `table`, the index
    // clamped into range. The dust's targets are points on the BOOM
    // letterforms, a fixed table like a noise permutation is; a gather is
    // how a field reads one without a closure holding the table.
    Gather,

    Opaque,  // a callable leaf -- the escape hatch, kept first-class

    // Coordinate `k` of a point of spacetime, 0..3: the input a metric
    // reads, so a metric is a field like any other -- lowered, compiled,
    // and differentiated through the same pool. Appended after Opaque
    // rather than beside the other inputs, because an op's number is its
    // code in lowered data and inserting would renumber what is saved.
    Coord,

    // One child each, appended for the same reason. The natural logarithm, because a deflection
    // of light diverges like -log(b / b_c - 1) at the critical impact parameter and a synthesis
    // over + - * / sqrt can only chase it with ever narrower pieces; the exponential, because a
    // tanh is 1 - 2 / (exp(2 x) + 1) and a net of tanh units is otherwise not a field.
    Log, Exp,

    // A named number, `name`, that the field does not fix: the radius of a surface written
    // x^2 + y^2 + z^2 = r^2, the mass of a black hole, the parameter of a question. A field with
    // one is a family of fields, and `bind` picks a member -- a number, or another field (a
    // question binds its unknown to `U` and its parameter to `V`). Unbound, it evaluates to NaN
    // and does not lower: what it means is not yet decided, and no plain-data form can say so.
    Symbol,

    // One row of a dense layer, sum_j W[row][j] x[j]: the row in `k`, the input count in `n_in`,
    // the whole matrix in `weights` (row-major, rows * n_in numbers) and the input vector's name
    // in `name`. The op reads two pieces of data, not two children: the weights are numbers the op
    // reads, for the reason Net's are, and the vector is a named input a caller sets on the
    // evaluation (FieldInputs::vec), as a symbol's value is set by `bind`. Lowered, the matrix is a
    // buffer and the vector another, so a layer trained further, or applied to another input, is
    // the same program. Written as scalar ops it would be rows * n_in symbol reads, each a load
    // from a buffer: measured on an integrated GPU at 0.35 ms and a 37 000-line shader for one
    // 96 x 96 layer (a probe outside this repository). Its derivative in a symbol is zero;
    // the transpose of a layer is the caller's to write, as another MatVec over the transposed
    // matrix.
    MatVec,

    // Two reads at the instance's index, `id`: `At` the vector's entry `vec[id]` (the vector named in
    // `name`, as a MatVec's), `Pick` the parameter vector's entry `weights[id]`. Together with MatVec
    // they are how an elementwise op over channels is written as one scalar field: a kernel sets
    // the instance to the channel (`FieldInputs::id`, `gl_GlobalInvocationID` on a device), the
    // weights are data, and the op is one load. Zero children; their derivative in a symbol is zero.
    At, Pick,

    // An operation over named vectors that the IR does not know, described by its caller (`KernelDef`):
    // the vectors it reads, its value on the host, and the body of the GLSL function a device calls. One
    // invocation evaluates it for one entry, at the instance and the row it is given. Two numbers parametrise
    // it, `n_in` and `k`, which the caller's functions read as they define. Zero children; its derivative in
    // a symbol is zero. What a model computes that is no field of the library's own lives here, outside it.
    Kernel,

    // A reduction over the named vector: the sum of its `n_in` entries at the row (`field_vec_base`), or, with
    // `name2` set, of their squared distances from the second vector's entry at the head -- the mean and the
    // variance a layer norm takes, each as one field, the sums in the body's own order. The instance is not
    // read and the row is a head: one invocation a head writes one value, and a per-channel op reads it with
    // `Field::at_head`. Zero children.
    Sum,

    // One child: its size, |x|. A calculator's question writes it as often as a square root, and
    // with only min and max it read max(x, -x) on the page; it is total, and one instruction on
    // every target.
    Abs,

    // A net of one hidden tanh layer over three children, tanh(c + sum_j v_j tanh(b_j + w_j . x)),
    // as `TanhNet<F, H>` computes it (algebra/models/network.hpp), with its weights in its order
    // in `weights`, H in `k`, and F -- one to three, the children past it unread -- from how many
    // weights there are. The weights are numbers the op reads, not constants written into the
    // field: lowered, they are a buffer (in WebGL2, a uniform array), so a net trained further is
    // new numbers for the same program, and a shader is not compiled again. Written out as scalar
    // ops it would be the other way round. Nothing folds it, for the same reason.
    Net,

    // a^b for any b, std::pow: where b is not a whole number it has a value for a > 0 only
    // (a^0 is 1 everywhere). A whole power from 1 to 64 typed as such stays a product, x * x,
    // which is exact and was the language's only power; this is the rest of them -- x^p, x^0.5,
    // x^-1 -- which the reader refused before.
    Pow,
};

// The FNV-and-avalanche hash `Op::Hash` is defined by, spelled once so the
// field, a POD interpreter and any shader written against it cannot drift.
inline std::uint32_t instance_hash(std::uint32_t id, std::uint32_t salt) {
    std::uint32_t h = 2166136261u ^ salt;
    h ^= id;
    h *= 16777619u;
    h ^= h >> 13;
    h *= 0x85ebca6bu;
    h ^= h >> 16;
    return h;
}

template<Scalar T>
inline T instance_unit(std::uint32_t id, std::uint32_t salt) {
    return static_cast<T>(instance_hash(id, salt) % 1000000u) / static_cast<T>(1000000);
}

inline const char* op_name(Op o) {
    switch (o) {
        case Op::Const:  return "Const";
        case Op::U:      return "U";
        case Op::V:      return "V";
        case Op::Add:    return "Add";
        case Op::Sub:    return "Sub";
        case Op::Mul:    return "Mul";
        case Op::Div:    return "Div";
        case Op::Min:    return "Min";
        case Op::Max:    return "Max";
        case Op::Sin:    return "Sin";
        case Op::Cos:    return "Cos";
        case Op::Less:   return "Less";
        case Op::Noise:  return "Noise";
        case Op::Id:     return "Id";
        case Op::Origin: return "Origin";
        case Op::Point:  return "Point";
        case Op::Hash:   return "Hash";
        case Op::Sqrt:   return "Sqrt";
        case Op::Gather: return "Gather";
        case Op::Opaque: return "Opaque";
        case Op::Coord:  return "Coord";
        case Op::Log:    return "Log";
        case Op::Exp:    return "Exp";
        case Op::Symbol: return "Symbol";
        case Op::MatVec: return "MatVec";
        case Op::At:     return "At";
        case Op::Pick:   return "Pick";
        case Op::Kernel: return "Kernel";
        case Op::Sum:    return "Sum";
        case Op::Abs:    return "Abs";
        case Op::Net:    return "Net";
        case Op::Pow:    return "Pow";
    }
    return "?";
}

inline bool is_binary(Op o) {
    return o == Op::Add || o == Op::Sub || o == Op::Mul || o == Op::Div ||
           o == Op::Min || o == Op::Max || o == Op::Less || o == Op::Pow;
}

// How many children an op reads, named once for the three places that
// shift indices, check order and lower -- each of which would otherwise
// have to learn separately that Sin has one child and Noise three.
inline std::uint32_t arity(Op o) {
    if (o == Op::Sin || o == Op::Cos || o == Op::Sqrt || o == Op::Gather || o == Op::Log || o == Op::Exp ||
        o == Op::Abs) return 1;
    if (o == Op::Noise || o == Op::Net) return 3;
    return is_binary(o) ? 2 : 0;
}

// What a kernel's host function is handed: the numbers of each vector it names, in its order, with their
// sizes, the instance, the row the vectors are on, and its two parameters.
template<Scalar T>
struct KernelArgs {
    const T* const* vecs = nullptr;
    const std::size_t* sizes = nullptr;
    std::size_t count = 0;
    std::uint32_t id = 0;
    std::size_t row = 0;
    std::uint32_t n = 0, k = 0;
};

// A kernel op's meaning; see Op::Kernel. Identified by `name` and `vecs`: two definitions with one name and
// one list of vectors are taken to compute the same thing. `host` gives its value in double, `host_f` in
// float (the fp32 twin of a device); an arithmetic it has no function for reads NaN. `glsl` is the body of
// `float <fn>(int n, int k)`, where `{0}`, `{1}`, ... stand for the vectors in `vecs` order and
// `field_id` and `field_vec_base` are in scope.
inline constexpr std::size_t kMaxKernelVecs = 16;
struct KernelDef {
    std::string name;
    std::vector<std::string> vecs;
    std::function<double(const KernelArgs<double>&)> host;
    std::function<float(const KernelArgs<float>&)> host_f;
    std::string glsl;
};

template<Scalar T = double>
struct FieldOp {
    Op op = Op::Const;

    T value{};                          // Const
    std::uint32_t a = 0, b = 0, c = 0;  // child indices, all < this index

    // Noise: the table. Shared rather than held by value because a Field
    // copies its ops whenever it is composed, and 512 bytes per copy is
    // what the capture accounting below exists to catch. Never mutated
    // after construction, so sharing it is not aliasing anything.
    std::shared_ptr<const algebra::PerlinNoise> noise;

    // An integer immediate: the component for Origin, Point and Gather, the
    // salt for Hash. Separate from the child indices so that an op with no
    // children never has a number in a slot that means "child".
    std::uint32_t k = 0;

    // MatVec: its input count, `n_in`. Zero for every other op.
    std::uint32_t n_in = 0;

    // Gather: the table. Shared for the reason `noise` is.
    std::shared_ptr<const std::vector<Vec<T, 3>>> table;

    // Net: its weights, in `TanhNet`'s order. MatVec: its whole matrix, row-major. Shared for the reason `noise` is.
    std::shared_ptr<const std::vector<T>> weights;
    // Kernel: its definition; see Op::Kernel. Shared for the reason `noise` is.
    std::shared_ptr<const KernelDef> kernel;

    // Opaque leaf. The callable itself, plus what can be known about it
    // without asking the user for a name.
    std::function<T(T, T)> fn;

    // `typeid` of the closure type. Compiler-generated, so it costs the
    // user nothing and opens no door to registering function *names*:
    // identical for every instance of one lambda (including 19 800
    // instances of a lambda written once inside a loop), different for
    // two lambdas written separately. std::move_only_function has no
    // target_type(), which is why identity is captured here at
    // construction rather than asked of the erased callable later.
    std::type_index type = std::type_index(typeid(void));

    // sizeof the closure, so a heavy capture is visible rather than
    // mysterious. A lambda capturing a 512-byte PerlinNoise *by value*
    // costs 9.67 MB across 19 800 fields; one capturing it by reference
    // costs 8 bytes. The report prints the total so the difference shows
    // up as a number instead of as memory pressure nobody can source.
    std::size_t payload = 0;

    // Stateless closures are interchangeable between instances, which is
    // what makes deduplication by type alone sound for them and unsound
    // for capturing ones. Decided here, not asked of the user.
    bool stateless = false;

    // What tells this leaf from every other (see "Content identity"); 0 for
    // an op that is not an opaque leaf. Copied with the op, so every copy
    // of a field keeps the identity of its leaves.
    std::uint64_t serial = 0;

    // Symbol: the name. MatVec, At: the name of the vector it reads. Empty for every other op, so it costs a copy of
    // an empty string.
    std::string name;
    // Sum: the vector whose first entry is the centre; empty for an uncentred sum.
    std::string name2;
};

// What a field can read. A surface field reads (u, v) and nothing else;
// a field evaluated per instance -- a motion factor, a colour -- also has
// an instance, the point it started from and the point being coloured.
// One record rather than a growing argument list, for the reason
// `MotionEnv` is one.
// A named vector an evaluation hands the field; see FieldInputs::named.
template<Scalar T = double>
struct NamedVec {
    std::string_view name;
    const T* data = nullptr;
    std::size_t size = 0;
};

template<Scalar T = double>
struct FieldInputs {
    T u{}, v{};
    std::uint32_t id = 0;
    Vec<T, 3> origin{};
    Vec<T, 3> p{};
    Vec<T, 4> x{};   // a point of spacetime, for a metric; see Op::Coord
    // The vectors the root reads by name (`At`, `MatVec`): `named_count` records, each a name and its numbers.
    // A name that is not among them reads NaN, as an unbound symbol does.
    const NamedVec<T>* named = nullptr;
    std::size_t named_count = 0;

    // The one vector a root reads by no name in particular: the first program built this way took a
    // single vector, and its checks still pass one. A named one wins.
    const T* vec = nullptr;
    std::size_t vec_size = 0;
    // Which row of a scan the vectors are on: a kernel or a Sum reads it as the head, as `field_vec_base` on a device.
    std::size_t vec_row = 0;

    // The numbers of the vector called `name`, and how many there are; (nullptr, 0) when there is none.
    constexpr std::pair<const T*, std::size_t> vector(std::string_view name) const {
        for (std::size_t i = 0; i < named_count; ++i)
            if (name == named[i].name) return {named[i].data, named[i].size};
        return {vec, vec_size};
    }
};

// A kernel op's value at an evaluation: its vectors looked up by name, its host function for this arithmetic.
// An arithmetic it has no function for, and a vector the evaluation lacks, read NaN, as an unbound symbol does.
template<Scalar T>
T run_kernel(const KernelDef& def, const FieldInputs<T>& in, std::uint32_t n, std::uint32_t k) {
    const T nan = T(std::numeric_limits<double>::quiet_NaN());
    if constexpr (std::is_same_v<T, double> || std::is_same_v<T, float>) {
        const auto& fn = [&]() -> const auto& {
            if constexpr (std::is_same_v<T, double>) return def.host; else return def.host_f;
        }();
        if (!fn || def.vecs.size() > kMaxKernelVecs) return nan;
        std::array<const T*, kMaxKernelVecs> v{};
        std::array<std::size_t, kMaxKernelVecs> size{};
        for (std::size_t q = 0; q < def.vecs.size(); ++q) {
            std::tie(v[q], size[q]) = in.vector(def.vecs[q]);
            if (!v[q]) return nan;
        }
        return fn(KernelArgs<T>{v.data(), size.data(), def.vecs.size(), in.id, in.vec_row, n, k});
    } else {
        return nan;
    }
}


// Reaches into a Field's pool so a test can assemble one the public
// builders cannot: with an op nothing reads, or with equal ops left in.
// Declared here, defined only where it is used.
template<Scalar T>
struct FieldPoolAccess;

// `Op::MatVec`'s `k` when the row is the caller's: a layer as one op, the row the instance's index
// (`FieldInputs::id`, `field_id` in a module), so a kernel of a layer is one function whatever its width.
// `matvec` writes one row and a program is one function a row; this form is the one a kernel wants, because
// the code a shader carries is its price on a device whose instruction cache is small.
inline constexpr std::uint32_t kMatVecRow = 0xFFFFFFFFu;

template<Scalar T = double>
class Field {
    friend struct FieldPoolAccess<T>;
public:
    Field() { push_const(T{0}); }
    Field(T constant) { push_const(constant); }   // NOLINT: implicit on purpose

    static Field u() { Field f; f.ops_.clear(); f.push(Op::U); return f; }
    static Field v() { Field f; f.ops_.clear(); f.push(Op::V); return f; }

    // The same slot as `u()`, named for what a motion factor binds it to.
    //
    // `scaled` and `rotated` read the first parameter as time, and that is
    // a convention rather than something a reader can derive -- so a call
    // site that says `t()` states it where the reader meets it, instead of
    // relying on them having read the overload. `docs/gpu-abi-design.md`
    // wrote this spelling down before the overloads existed, which is a
    // decent sign it is the one people reach for.
    static Field t() { return u(); }

    // ── One clock ─────────────────────────────────────────────────
    //
    // A motion's time is the first parameter (`t()` above), filled from
    // MotionEnv::t; a metric's time is coordinate 0 of the spacetime point
    // (`coord(0)`). Two clocks, and a trajectory written in one could not
    // be read by the other: a black hole moving along a path is a metric
    // whose terms depend on where the hole is *at the time of the event*,
    // which is a motion field evaluated at coordinate 0.
    //
    // This is the same field with its time read as coordinate 0, so a
    // motion written in the scene's ordinary vocabulary enters a metric
    // unchanged. It refuses a field that reads anything a point of
    // spacetime does not have -- the second surface parameter, an
    // instance, an opaque leaf -- and names the op, since substituting
    // those would change what the field means rather than when it is read.
    Result<Field> in_spacetime() const {
        Field f = *this;
        for (std::size_t i = 0; i < f.ops_.size(); ++i) {
            auto& n = f.ops_[i];
            switch (n.op) {
                case Op::U: n.op = Op::Coord; n.k = 0; break;
                case Op::V: case Op::Id: case Op::Origin: case Op::Point: case Op::Hash:
                case Op::Gather: case Op::Opaque:
                    return std::unexpected(Error(ErrorCode::InvalidArgument,
                        "in_spacetime: op " + std::to_string(i) + " is " + op_name(n.op) +
                        ", which a point of spacetime has no value for"));
                default: break;
            }
        }
        f.index_reset();   // ops changed code in place (and so did their ids)
        return f;
    }

    // Per-instance inputs; see Op::Id, Op::Origin, Op::Point.
    static Field id() { Field f; f.ops_.clear(); f.push(Op::Id); return f; }
    static Field origin(std::uint32_t k) { return input(Op::Origin, k); }
    static Field point(std::uint32_t k) {
        Field f = input(Op::Point, k);
        f.reads_point_ = true;
        return f;
    }

    // A fixed number in [0, 1) per instance; `salt` picks an independent
    // one. See Op::Hash.
    static Field hash(std::uint32_t salt) { return input(Op::Hash, salt); }

    // Coordinate k of the spacetime point a metric is evaluated at.
    static Field coord(std::uint32_t k) { return input(Op::Coord, k); }

    // A named number left open; see Op::Symbol. Two symbols of one name are one op.
    static Field symbol(std::string name) {
        Field f;
        f.ops_.clear();
        f.push(Op::Symbol);
        f.ops_.back().name = std::move(name);
        return f;
    }

    // One row of a dense layer over the named vector; see Op::MatVec. `weights` holds the whole
    // matrix, row-major, rows * n_in numbers.
    static Result<Field> matvec(std::string vec, std::uint32_t n_in, std::uint32_t row,
                                std::shared_ptr<const std::vector<T>> weights) {
        if (!weights || n_in == 0 || weights->size() % n_in != 0 || row >= weights->size() / n_in)
            return std::unexpected(Error(ErrorCode::InvalidArgument, std::format(
                "matvec: row {} of a matrix with {} weights and {} inputs; the weights are rows x inputs, row-major",
                row, weights ? weights->size() : 0, n_in)));
        Field f;
        f.ops_.clear();
        f.push(Op::MatVec);
        f.ops_.back().k = row;
        f.ops_.back().n_in = n_in;
        f.ops_.back().name = std::move(vec);
        f.ops_.back().weights = std::move(weights);
        return f;
    }

    // The whole layer, one row a caller: the row is the instance's index, so one program of C channels is one
    // function and not C of them (see kMatVecRow). `weights` holds the matrix as `matvec`'s does; it is stored
    // transposed, inputs x rows, because a warp reads one weight a row at one step of the loop and the rows of a
    // thread's step are then consecutive numbers -- measured 0.135 against 0.017 ms a 96 x 96 layer on 64 rows
    // (a shape probe outside this repository).
    static Result<Field> matvec_rows(std::string vec, std::uint32_t n_in,
                                     std::shared_ptr<const std::vector<T>> weights) {
        if (!weights || n_in == 0 || weights->size() % n_in != 0)
            return std::unexpected(Error(ErrorCode::InvalidArgument, std::format(
                "matvec_rows: {} weights and {} inputs; the weights are rows x inputs, row-major",
                weights ? weights->size() : 0, n_in)));
        const std::size_t rows = weights->size() / n_in;
        auto t = std::make_shared<std::vector<T>>(weights->size());
        for (std::size_t r = 0; r < rows; ++r)
            for (std::size_t c = 0; c < n_in; ++c) (*t)[c * rows + r] = (*weights)[r * n_in + c];
        Field f;
        f.ops_.clear();
        f.push(Op::MatVec);
        f.ops_.back().k = kMatVecRow;
        f.ops_.back().n_in = n_in;
        f.ops_.back().name = std::move(vec);
        f.ops_.back().weights = std::move(t);
        return f;
    }

    // The vector's entry at the instance's index; see Op::At.
    static Field at(std::string vec) {
        Field f;
        f.ops_.clear();
        f.push(Op::At);
        f.ops_.back().name = std::move(vec);
        return f;
    }

    // The vector's entry for the head of a per-channel op: the row `vec_row` and the instance `id` place a
    // channel of N a head, and the value read is the head's -- what a `Sum` over that head wrote: `(vec_row + id) / n_in`.
    static Field at_head(std::string vec, std::uint32_t n_in) {
        Field f = at(std::move(vec));
        f.ops_[0].k = 1;
        f.ops_[0].n_in = n_in;
        return f;
    }

    // A parameter vector's entry at the instance's index; see Op::Pick.
    static Field pick(std::shared_ptr<const std::vector<T>> weights) {
        Field f;
        f.ops_.clear();
        f.push(Op::Pick);
        f.ops_.back().weights = std::move(weights);
        return f;
    }

    // A kernel op with its two parameters; see Op::Kernel.
    static Result<Field> kernel(std::shared_ptr<const KernelDef> def, std::uint32_t n_in, std::uint32_t k = 0) {
        if (!def || def->name.empty() || def->vecs.size() > kMaxKernelVecs)
            return std::unexpected(Error(ErrorCode::InvalidArgument, std::format(
                "kernel: a definition needs a name and at most {} vectors", kMaxKernelVecs)));
        Field f;
        f.ops_.clear();
        f.push(Op::Kernel);
        f.ops_.back().k = k;
        f.ops_.back().n_in = n_in;
        f.ops_.back().kernel = std::move(def);
        return f;
    }

    // A reduction over the vector called `vec`; see Op::Sum. With `centre` the sum of squared distances from
    // the first entry of the vector called `centre`, without it the plain sum.
    static Field sum(std::string vec, std::uint32_t n_in, std::string centre = {}) {
        Field f;
        f.ops_.clear();
        f.push(Op::Sum);
        f.ops_.back().name = std::move(vec);
        f.ops_.back().name2 = std::move(centre);
        f.ops_.back().n_in = n_in;
        return f;
    }

    // The names of the symbols the root reads, sorted, each once. Derived from the ops, never
    // declared, like `is_structural()`; empty means the field is one field, not a family.
    std::vector<std::string> free_symbols() const {
        std::vector<std::string> names;
        if (std::ranges::none_of(ops_, [](const FieldOp<T>& n) { return n.op == Op::Symbol; })) return names;
        for (const auto& n : reachable_from_root().ops_)
            if (n.op == Op::Symbol) names.push_back(n.name);
        std::ranges::sort(names);
        names.erase(std::unique(names.begin(), names.end()), names.end());
        return names;
    }

    // This field with every symbol `name` replaced by `value`, rebuilt by appending so the
    // order holds and equal ops merge (binding x to u in x * u gives u * u with u once). A
    // name the field does not read changes nothing.
    // ── Rewrites that change no value ─────────────────────────────
    //
    // The same field with the rewrites that give the same bits on every input, and only those:
    // an op whose children are all constants becomes the constant it evaluates to (evaluated
    // here by the evaluator itself, so the bits are the ones evaluation would produce), x * 1,
    // 1 * x and x / 1 become x, x - 0 and x + (-0) become x. One pass in order: a child is
    // rewritten before its parent reads it, so 2 * 2 * u folds to 4 * u. Every rule removes ops
    // and none adds one; x + x as 2 * x would read better and cost an op, so it is left alone.
    //
    // What is NOT rewritten, because a value somewhere would change: x * 0 (NaN and infinity
    // times 0 are NaN), x - x (infinity minus itself), x / x, x + 0 (-0 + 0 is +0), and any
    // reassociation or distribution, which rounds differently. A symbol bound to a number is
    // where this pays: r * r with r bound to 0.5 is one constant rather than three ops.
    Field simplified() const {
        Field out;
        out.ops_.clear();
        out.consing_ = consing_;
        const auto place = [&out](const FieldOp<T>& n, std::uint32_t a, std::uint32_t b, std::uint32_t c) {
            const Key key{&n, a, b, c};
            return out.consing_ ? out.intern(key) : out.push_copy(key);
        };
        const auto constant = [&](T value) {
            FieldOp<T> n{};
            n.op = Op::Const;
            n.value = value;
            return place(n, 0, 0, 0);
        };
        const auto is_const = [&out](std::uint32_t j) { return out.ops_[j].op == Op::Const; };
        const auto is = [&](std::uint32_t j, T x) { return is_const(j) && same_number(out.ops_[j].value, x); };
        std::vector<std::uint32_t> at(ops_.size());
        for (std::size_t i = 0; i < ops_.size(); ++i) {
            const auto& n = ops_[i];
            const auto k = arity(n.op);
            const std::uint32_t a = k > 0 ? at[n.a] : n.a, b = k > 1 ? at[n.b] : n.b, c = k > 2 ? at[n.c] : n.c;
            const bool foldable = k > 0 && n.op != Op::Noise && n.op != Op::Gather && n.op != Op::Net &&
                                  is_const(a) && (k < 2 || is_const(b));
            if (foldable) {
                FieldOp<T> x{}, y{}, op = n;
                x.op = Op::Const;
                x.value = out.ops_[a].value;
                y.op = Op::Const;
                y.value = k > 1 ? out.ops_[b].value : T{0};
                op.a = 0;
                op.b = 1;
                at[i] = constant(adopt({x, y, op})(T{0}, T{0}));
                continue;
            }
            if constexpr (kBitComparable) {
                if ((n.op == Op::Mul || n.op == Op::Div) && is(b, T{1})) { at[i] = a; continue; }
                if (n.op == Op::Mul && is(a, T{1})) { at[i] = b; continue; }
                if (n.op == Op::Sub && is(b, T{0})) { at[i] = a; continue; }
                if (n.op == Op::Add && is(b, -T{0})) { at[i] = a; continue; }
                if (n.op == Op::Add && is(a, -T{0})) { at[i] = b; continue; }
            }
            at[i] = place(n, a, b, c);
            out.structural_ = out.structural_ && n.op != Op::Opaque;
            out.reads_point_ = out.reads_point_ || n.op == Op::Point;
        }
        if (at.back() + 1 != out.ops_.size()) {
            FieldOp<T> root = out.ops_[at.back()];
            out.ops_.push_back(std::move(root));
        }
        return out.reachable_from_root();
    }

    Field bind(const std::string& name, const Field& value) const {
        Field out;
        out.ops_.clear();
        out.consing_ = consing_;
        std::vector<std::uint32_t> at(ops_.size());
        for (std::size_t i = 0; i < ops_.size(); ++i) {
            const auto& n = ops_[i];
            if (n.op == Op::Symbol && n.name == name) {
                at[i] = out.append_operand(value);
                continue;
            }
            const auto k = arity(n.op);
            const Key key{&n, k > 0 ? at[n.a] : n.a, k > 1 ? at[n.b] : n.b, k > 2 ? at[n.c] : n.c};
            at[i] = out.consing_ ? out.intern(key) : out.push_copy(key);
            out.structural_ = out.structural_ && n.op != Op::Opaque;
            out.reads_point_ = out.reads_point_ || n.op == Op::Point;
        }
        // The root has to stay last: a symbol at the root bound to a field already present, or
        // a parent merged into an earlier op, would otherwise leave a later op in its place.
        if (at.back() + 1 != out.ops_.size()) {
            FieldOp<T> root = out.ops_[at.back()];
            out.ops_.push_back(std::move(root));
        }
        return out;
    }

    // The escape hatch, and deliberately as ordinary to write as the
    // structural builders. An IR whose hatch is second-class becomes a
    // language you have to learn.
    template<typename F>
        requires std::is_invocable_r_v<T, const F&, T, T>
    static Field opaque(F fn) {
        Field f;
        f.ops_.clear();
        FieldOp<T> n{};
        n.op        = Op::Opaque;
        n.type      = std::type_index(typeid(F));
        n.payload   = sizeof(F);
        n.stateless = std::is_empty_v<F>;
        n.serial    = detail::opaque_identity(n.type, n.stateless);
        n.fn        = std::move(fn);
        f.ops_.push_back(std::move(n));
        f.structural_ = false;
        return f;
    }

    // Any callable becomes an opaque leaf. Implicit on purpose: every
    // place that used to take a std::function still reads the same, and
    // what makes the opacity visible is the report, not a spelling the
    // user has to remember. `Field::opaque` stays for when saying it
    // explicitly is clearer.
    template<typename F>
        requires std::is_invocable_r_v<T, const F&, T, T> &&
                 (!std::is_same_v<std::remove_cvref_t<F>, Field>) &&
                 (!std::is_convertible_v<F, T>)
    Field(F fn) : Field(opaque(std::move(fn))) {}   // NOLINT: implicit on purpose

    // ── Evaluation: one pass, children already computed ──────────

    T operator()(T u, T v) const { return (*this)(FieldInputs<T>{u, v}); }

    T operator()(const FieldInputs<T>& in) const {
        constexpr std::size_t kInline = 32;
        if (ops_.size() <= kInline) {
            T scratch[kInline];
            return eval_into(scratch, in);
        }
        std::vector<T> scratch(ops_.size());
        return eval_into(scratch.data(), in);
    }

    // Whether any op reads the point being coloured or moved. Derived like
    // `is_structural()`: a factor that reads it varies per vertex, and a
    // motion scaled by such a factor is a deformation however it is spelled.
    bool reads_point() const { return reads_point_; }

    // Whether the value the root computes can depend on the first input --
    // the scene time, for a motion or a colour field, which are handed `t`
    // as `u`. Derived from the ops the root reaches, never declared: `U`
    // reads it, and so does an opaque leaf, which is handed both inputs and
    // cannot be asked what it does with them. `Coord` is counted too (a
    // metric's time is its coordinate 0). A field for which this is false
    // computes one value at every time.
    bool reads_time() const {
        std::vector<char> live(ops_.size(), 0);
        live[ops_.size() - 1] = 1;
        for (std::size_t i = ops_.size(); i-- > 0;) {
            if (!live[i]) continue;
            const auto& n = ops_[i];
            if (n.op == Op::U || n.op == Op::Opaque || n.op == Op::Coord) return true;
            const auto k = arity(n.op);
            if (k > 0) live[n.a] = 1;
            if (k > 1) live[n.b] = 1;
            if (k > 2) live[n.c] = 1;
        }
        return false;
    }

    // Derived by construction, never declared: a field is structural iff
    // no op in it is opaque. Cached rather than walked, because this is a
    // method someone will call inside a loop over vertices, where an O(ops)
    // walk per vertex is a different cost from an O(fields) report per
    // frame.
    bool is_structural() const { return structural_; }

    std::size_t size() const { return ops_.size(); }
    const FieldOp<T>& op(std::size_t i) const { return ops_[i]; }
    const std::vector<FieldOp<T>>& ops() const { return ops_; }

    // The same field with only the ops the root reads, in the same order,
    // children renumbered. It evaluates to the same bits; what it drops is
    // work nothing asked for. `lower()` calls it, so a dead op is never
    // emitted to a device. The result's `is_structural()` and
    // `reads_point()` are those of the ops kept.
    Field reachable_from_root() const {
        const std::size_t n = ops_.size();
        std::vector<char> live(n, 0);
        live[n - 1] = 1;
        for (std::size_t i = n; i-- > 0;) {
            if (!live[i]) continue;
            const auto k = arity(ops_[i].op);
            if (k > 0) live[ops_[i].a] = 1;
            if (k > 1) live[ops_[i].b] = 1;
            if (k > 2) live[ops_[i].c] = 1;
        }
        std::vector<std::uint32_t> at(n, 0);
        Field out;
        out.ops_.clear();
        out.consing_ = consing_;
        for (std::size_t i = 0; i < n; ++i) {
            if (!live[i]) continue;
            FieldOp<T> c = ops_[i];
            const auto k = arity(c.op);
            if (k > 0) c.a = at[c.a];
            if (k > 1) c.b = at[c.b];
            if (k > 2) c.c = at[c.c];
            at[i] = static_cast<std::uint32_t>(out.ops_.size());
            out.structural_ = out.structural_ && c.op != Op::Opaque;
            out.reads_point_ = out.reads_point_ || c.op == Op::Point;
            out.ops_.push_back(std::move(c));
        }
        return out;
    }

    // What op `i` computes, as a field of its own: the ops it reads, in the same order. A rewrite
    // that works op by op (a derivative) reads each op's operands as fields this way.
    Field subfield(std::size_t i) const {
        Field f = *this;
        f.ops_.resize(i + 1);
        f.index_reset();
        return f.reachable_from_root();
    }

    // A copy that appends without looking for equal ops, so a test can
    // build the same expression both ways and compare the results. Fields
    // composed from it stay unmerged (the left operand decides); it is the
    // reference the merging is checked against, not something a scene needs.
    Field without_consing() const {
        Field f = *this;
        f.consing_ = false;
        return f;
    }

    // ── Composition: append, never mutate ────────────────────────

    // Taken by value: an rvalue operand is moved in and appended to, an
    // lvalue is copied because the original has to survive the
    // expression. That copy is not a defect to optimise away -- `c = a + b`
    // leaving `a` unchanged is what the operator means -- but it does make
    // `acc = acc + term` quadratic in a loop, which is why the
    // accumulating form below exists and is the one to reach for.
    friend Field operator+(Field x, const Field& y) { x.append(Op::Add, y); return x; }
    friend Field operator-(Field x, const Field& y) { x.append(Op::Sub, y); return x; }
    friend Field operator*(Field x, const Field& y) { x.append(Op::Mul, y); return x; }
    friend Field operator/(Field x, const Field& y) { x.append(Op::Div, y); return x; }

    // Hidden friends, like the operators above, so they are found by ADL
    // on a Field and do not sit in the enclosing namespace waiting to be
    // confused with `std::min`.
    friend Field min(Field x, const Field& y) { x.append(Op::Min, y); return x; }
    friend Field max(Field x, const Field& y) { x.append(Op::Max, y); return x; }

    // Written once here rather than at each call site, because `min(max(x,
    // lo), hi)` is the kind of thing that is spelled backwards eventually.
    // Not a new op: it lowers to the two above, so a consumer that knows
    // Min and Max needs to learn nothing to read a clamp.
    friend Field clamp(Field x, const Field& lo, const Field& hi) {
        return min(max(std::move(x), lo), hi);
    }

    // The smoothstep the scene's motion factors are made of, as one
    // expression: `e = clamp(x, 0, 1)`, then `e * e * (3 - 2 * e)`.
    //
    // It lives here rather than in a demo because it is the shape a growth
    // curve takes every time, and because a factor written by hand each
    // time is a factor that becomes a lambda the moment it gets long.
    friend Field smoothstep(Field x) {
        Field e = clamp(std::move(x), Field{T{0}}, Field{T{1}});
        return e * e * (Field{T{3}} - Field{T{2}} * e);
    }

    friend Field sin(Field x) { x.push_unary(Op::Sin); return x; }
    friend Field cos(Field x) { x.push_unary(Op::Cos); return x; }

    // `less(a, b)` is 1 where a < b and 0 elsewhere -- a scalar, not a
    // boolean, so the result composes with everything else here by
    // multiplication. See Op::Less for why there is no boolean type.
    friend Field less(Field x, const Field& y) { x.append(Op::Less, y); return x; }
    friend Field pow(Field x, const Field& y) { x.append(Op::Pow, y); return x; }

    friend Field sqrt(Field x) { x.push_unary(Op::Sqrt); return x; }
    friend Field log(Field x) { x.push_unary(Op::Log); return x; }
    friend Field exp(Field x) { x.push_unary(Op::Exp); return x; }
    friend Field abs(Field x) { x.push_unary(Op::Abs); return x; }

    // Component `k` of `table[floor(index)]`. The table is shared, not
    // copied into every field that gathers from it.
    friend Field gather(std::shared_ptr<const std::vector<Vec<T, 3>>> table, Field index,
                        std::uint32_t k) {
        index.push_unary(Op::Gather);
        index.ops_.back().table = std::move(table);
        index.ops_.back().k = k;
        return index;
    }

    // Noise over three fields. The table is copied once into shared
    // storage here, so the caller's PerlinNoise can go out of scope and
    // every later copy of this field costs a reference count, not 512
    // bytes.
    friend Field noise(const algebra::PerlinNoise& n, Field x, const Field& y, const Field& z) {
        const auto xr = static_cast<std::uint32_t>(x.ops_.size() - 1);
        const auto yr = x.append_operand(y);
        const auto zr = x.append_operand(z);
        FieldOp<T> parent{};
        parent.op    = Op::Noise;
        parent.a     = xr;
        parent.b     = yr;
        parent.c     = zr;
        parent.noise = std::make_shared<const algebra::PerlinNoise>(n);
        x.ops_.push_back(std::move(parent));
        return x;
    }

    // The same from weights known only at run time (a net read from JSON), refused when their
    // count is not F H + 2 H + 1 for the inputs given.
    static Result<Field> net_of(std::vector<T> weights, std::size_t hidden, const std::vector<Field>& inputs) {
        const std::size_t F = inputs.size();
        if (F < 1 || F > 3 || hidden < 1 || weights.size() != F * hidden + 2 * hidden + 1)
            return std::unexpected(Error(ErrorCode::InvalidArgument, std::format(
                "net: {} inputs through {} units take {} weights, and {} were given; a net reads one to three inputs",
                F, hidden, F * hidden + 2 * hidden + 1, weights.size())));
        Field x = inputs[0];
        const auto xr = static_cast<std::uint32_t>(x.ops_.size() - 1);
        const auto yr = F > 1 ? x.append_operand(inputs[1]) : xr;
        const auto zr = F > 2 ? x.append_operand(inputs[2]) : xr;
        FieldOp<T> parent{};
        parent.op = Op::Net;
        parent.a = xr;
        parent.b = yr;
        parent.c = zr;
        parent.k = static_cast<std::uint32_t>(hidden);
        parent.weights = std::make_shared<const std::vector<T>>(std::move(weights));
        x.ops_.push_back(std::move(parent));
        return x;
    }

    // What a Net op computes, in `TanhNet::forward`'s order to the bit; public so an interpreter
    // of the lowered form shares it. `w` holds F H + 2 H + 1 weights.
    static T net_at(const T* w, std::size_t F, std::size_t H, const T (&x)[3]) {
        using std::tanh;
        T sum = w[F * H + 2 * H];
        for (std::size_t j = 0; j < H; ++j) {
            T pre = w[F * H + j];
            for (std::size_t k = 0; k < F; ++k)
                pre = pre + w[j * F + k] * x[k];
            sum = sum + w[F * H + H + j] * tanh(pre);
        }
        return tanh(sum);
    }
    static std::size_t net_inputs(std::size_t weight_count, std::size_t H) { return (weight_count - 1 - 2 * H) / H; }

    // The accumulating form. Appends into this field's own pool, so
    // building a field term by term is linear rather than quadratic:
    // nothing else can observe this pool mid-expression, so appending to
    // it is not mutation of anything anyone holds.
    Field& operator+=(const Field& y) { append(Op::Add, y); return *this; }
    Field& operator-=(const Field& y) { append(Op::Sub, y); return *this; }
    Field& operator*=(const Field& y) { append(Op::Mul, y); return *this; }
    Field& operator/=(const Field& y) { append(Op::Div, y); return *this; }

    // Kept public so a test can assert the invariant independently of the
    // per-append assert that maintains it -- a check nothing executes
    // reads exactly like a check that passes.
    bool topologically_ordered() const {
        for (std::size_t i = 0; i < ops_.size(); ++i) {
            const auto& n = ops_[i];
            const auto k = arity(n.op);
            if ((k > 0 && n.a >= i) || (k > 1 && n.b >= i) || (k > 2 && n.c >= i))
                return false;
        }
        return true;
    }
    // ── Content identity; see the section of that name above ─────

    // The id of op `i`: what it computes, independent of its position.
    std::uint64_t content_id(std::size_t i) const {
        ids_sync();
        return ids_[i];
    }
    // The root's, which names the whole field.
    std::uint64_t content_id() const { return content_id(ops_.size() - 1); }

    // The exact description of what the root computes, appended to `out`:
    // the distinct ops it reads in a fixed order (children first, a, b, c)
    // with children renumbered, so it depends neither on the pool's layout
    // nor on whether equal ops were merged, and preceded by its own length
    // so it can sit inside a longer key. Two fields have equal descriptions
    // exactly when they are the same expression. Returns false, leaving
    // `out` as it was, when no exact description exists.
    bool canonical_key(std::vector<std::uint64_t>& out) const {
        if constexpr (!detail::bit_comparable<T>) {
            return false;
        } else {
            constexpr std::uint32_t none = ~std::uint32_t{0};
            std::vector<std::uint64_t> words;
            std::vector<std::uint32_t> num(ops_.size(), none);
            std::map<std::vector<std::uint64_t>, std::uint32_t> seen;   // record -> number
            std::vector<std::pair<std::uint32_t, std::uint8_t>> stack;
            stack.emplace_back(static_cast<std::uint32_t>(ops_.size() - 1), 0);
            while (!stack.empty()) {
                const auto [i, stage] = stack.back();
                if (num[i] != none) { stack.pop_back(); continue; }
                const FieldOp<T>& n = ops_[i];
                const auto k = arity(n.op);
                if (stage < k) {
                    ++stack.back().second;
                    const std::uint32_t child = stage == 0 ? n.a : stage == 1 ? n.b : n.c;
                    if (num[child] == none) stack.emplace_back(child, 0);
                    continue;
                }
                std::vector<std::uint64_t> rec{static_cast<std::uint64_t>(n.op), n.k};
                if (k > 0) rec.push_back(num[n.a]);
                if (k > 1) rec.push_back(num[n.b]);
                if (k > 2) rec.push_back(num[n.c]);
                switch (n.op) {
                    case Op::Const:
                        rec.push_back(bits_of(n.value));
                        break;
                    case Op::Noise:
                        if (!n.noise) return false;
                        for (auto byte : n.noise->permutation()) rec.push_back(byte);
                        break;
                    case Op::Gather:
                        if (!n.table) return false;
                        rec.push_back(n.table->size());
                        for (const auto& p : *n.table)
                            for (std::size_t j = 0; j < 3; ++j) rec.push_back(bits_of(p[j]));
                        break;
                    case Op::Net:
                        if (!n.weights) return false;
                        rec.push_back(n.weights->size());
                        for (const auto& w : *n.weights) rec.push_back(bits_of(w));
                        break;
                    case Op::Opaque:
                        if (n.serial == 0) return false;
                        rec.push_back(n.serial);
                        break;
                    case Op::Sum:
                        rec.push_back(n.n_in);
                        for (const auto& name : {n.name, n.name2}) {
                            rec.push_back(name.size());
                            for (unsigned char ch : name) rec.push_back(ch);
                        }
                        break;
                    case Op::Kernel:
                        if (!n.kernel) return false;
                        rec.push_back(n.n_in);
                        rec.push_back(n.k);
                        rec.push_back(n.kernel->vecs.size());
                        for (const auto* name : kernel_names(n)) {
                            rec.push_back(name->size());
                            for (unsigned char ch : *name) rec.push_back(ch);
                        }
                        break;
                    case Op::At:
                        rec.push_back(n.k);
                        rec.push_back(n.n_in);
                        rec.push_back(n.name.size());
                        for (unsigned char ch : n.name) rec.push_back(ch);
                        break;
                    case Op::Pick:
                        if (!n.weights) return false;
                        rec.push_back(n.weights->size());
                        for (const auto& w : *n.weights) rec.push_back(bits_of(w));
                        break;
                    case Op::MatVec:
                        if (!n.weights) return false;
                        rec.push_back(n.n_in);
                        rec.push_back(n.weights->size());
                        for (const auto& w : *n.weights) rec.push_back(bits_of(w));
                        rec.push_back(n.name.size());
                        for (unsigned char ch : n.name) rec.push_back(ch);
                        break;
                    case Op::Symbol:
                        rec.push_back(n.name.size());
                        for (unsigned char ch : n.name) rec.push_back(ch);
                        break;
                    default: break;
                }
                // An op equal to one already numbered is that one, so the
                // description does not depend on whether equal ops were
                // merged when the field was built.
                const auto [it, fresh] = seen.try_emplace(std::move(rec), static_cast<std::uint32_t>(seen.size()));
                if (fresh) words.insert(words.end(), it->first.begin(), it->first.end());
                num[i] = it->second;
                stack.pop_back();
            }
            out.push_back(words.size());
            out.insert(out.end(), words.begin(), words.end());
            return true;
        }
    }

private:
    std::vector<FieldOp<T>> ops_;
    bool structural_ = true;
    bool reads_point_ = false;
    bool consing_ = true;

    // The lookup behind "Merging equal ops": open addressing over op
    // indices (stored +1, 0 is empty), covering ops_[0, indexed_). Ops are
    // only ever appended, so catching up is a scan of the tail.
    std::vector<std::uint32_t> index_;
    std::size_t indexed_ = 0, index_used_ = 0;

    // `content_id` of ops_[0, ids_.size()), filled in on demand. Ops are
    // only ever appended, and an op's id reads only its children's, so
    // catching up is a scan of the tail.
    mutable std::vector<std::uint64_t> ids_;

    void ids_sync() const {
        ids_.reserve(ops_.size());
        for (std::size_t i = ids_.size(); i < ops_.size(); ++i) ids_.push_back(id_of(ops_[i]));
    }

    std::uint64_t id_of(const FieldOp<T>& n) const {
        const auto k = arity(n.op);
        std::uint64_t h = detail::id_mix(0x6a09e667f3bcc908ull, static_cast<std::uint64_t>(n.op));
        if (k > 0) h = detail::id_mix(h, ids_[n.a]);
        if (k > 1) h = detail::id_mix(h, ids_[n.b]);
        if (k > 2) h = detail::id_mix(h, ids_[n.c]);
        h = detail::id_mix(h, n.k);
        switch (n.op) {
            case Op::Const:
                h = detail::id_mix(h, bits_of(n.value));
                break;
            case Op::Noise:
                if (n.noise)
                    for (auto byte : n.noise->permutation()) h = detail::id_mix(h, byte);
                break;
            case Op::Gather:
                if (n.table) {
                    h = detail::id_mix(h, n.table->size());
                    for (const auto& p : *n.table)
                        for (std::size_t j = 0; j < 3; ++j) h = detail::id_mix(h, bits_of(p[j]));
                }
                break;
            case Op::Net:
                if (n.weights) {
                    h = detail::id_mix(h, n.weights->size());
                    for (const auto& w : *n.weights) h = detail::id_mix(h, bits_of(w));
                }
                break;
            case Op::Opaque:
                h = detail::id_mix(h, n.serial);
                break;
            case Op::Sum:
                h = detail::id_mix(h, n.n_in);
                for (const auto& name : {n.name, n.name2})
                    for (unsigned char ch : name) h = detail::id_mix(h, ch);
                break;
            case Op::Kernel:
                h = detail::id_mix(h, n.n_in);
                h = detail::id_mix(h, n.k);
                for (const auto* name : kernel_names(n)) {
                    h = detail::id_mix(h, name->size());
                    for (unsigned char ch : *name) h = detail::id_mix(h, ch);
                }
                break;
            case Op::At:
                h = detail::id_mix(h, n.k);
                h = detail::id_mix(h, n.n_in);
                for (unsigned char ch : n.name) h = detail::id_mix(h, ch);
                break;
            case Op::Pick:
                if (n.weights)
                    for (const auto& w : *n.weights) h = detail::id_mix(h, bits_of(w));
                break;
            case Op::MatVec:
                h = detail::id_mix(h, n.n_in);
                if (n.weights) {
                    h = detail::id_mix(h, n.weights->size());
                    for (const auto& w : *n.weights) h = detail::id_mix(h, bits_of(w));
                }
                break;
            case Op::Symbol:
                h = detail::id_mix(h, n.name.size());
                for (unsigned char ch : n.name) h = detail::id_mix(h, ch);
                break;
            default: break;
        }
        return detail::id_finish(h);
    }

    void index_reset() {
        index_.clear();
        indexed_ = 0;
        index_used_ = 0;
        ids_.clear();
    }

    // An op with the children it will have once appended; `src` supplies
    // everything else.
    struct Key {
        const FieldOp<T>* src;
        std::uint32_t a, b, c;
    };

    static constexpr bool kBitComparable =
        std::is_same_v<T, float> || std::is_same_v<T, double>;

    static std::uint64_t bits_of(const T& x) {
        if constexpr (std::is_same_v<T, float>) return std::bit_cast<std::uint32_t>(x);
        else if constexpr (std::is_same_v<T, double>) return std::bit_cast<std::uint64_t>(x);
        else return 0;
    }

    static bool same_number(const T& x, const T& y) {
        if constexpr (kBitComparable) return bits_of(x) == bits_of(y);
        else return x == y;
    }

    static bool indexable(const FieldOp<T>& n) {
        switch (n.op) {
            case Op::Opaque: return false;
            case Op::Const:  return kBitComparable;
            case Op::Noise:  return n.noise != nullptr;
            case Op::Gather: return n.table != nullptr;
            case Op::Net:    return kBitComparable && n.weights != nullptr;
            default:         return true;
        }
    }

    static std::uint64_t mix(std::uint64_t h, std::uint64_t x) {
        h = (h ^ x) * 0x9e3779b97f4a7c15ull;
        return h ^ (h >> 32);
    }

    static std::uint64_t hash_of(const Key& key) {
        const FieldOp<T>& n = *key.src;
        const auto k = arity(n.op);
        std::uint64_t h = mix(0x51ed270b0b0b0b0bull, static_cast<std::uint64_t>(n.op));
        if (k > 0) h = mix(h, key.a);
        if (k > 1) h = mix(h, key.b);
        if (k > 2) h = mix(h, key.c);
        h = mix(h, n.k);
        if (n.op == Op::Const) h = mix(h, bits_of(n.value));
        if (n.op == Op::Symbol)
            for (unsigned char ch : n.name) h = mix(h, ch);
        if (n.op == Op::Sum) {
            h = mix(h, n.n_in);
            for (const auto& name : {n.name, n.name2}) for (unsigned char ch : name) h = mix(h, ch);
        }
        if (n.op == Op::Kernel) {
            h = mix(h, n.n_in);
            h = mix(h, n.k);
            for (const auto* name : kernel_names(n)) { h = mix(h, name->size()); for (unsigned char ch : *name) h = mix(h, ch); }
        }
        if (n.op == Op::At) { h = mix(h, n.k); h = mix(h, n.n_in); for (unsigned char ch : n.name) h = mix(h, ch); }
        if (n.op == Op::Pick) {
            h = mix(h, n.weights->size());
            for (const auto& w : *n.weights) h = mix(h, bits_of(w));
        }
        if (n.op == Op::MatVec) {
            h = mix(h, n.n_in);
            h = mix(h, n.weights->size());
            for (const auto& w : *n.weights) h = mix(h, bits_of(w));
            for (unsigned char ch : n.name) h = mix(h, ch);
        }
        if (n.op == Op::Noise) {
            std::uint64_t w[4];
            std::memcpy(w, n.noise->permutation().data(), sizeof w);
            for (auto x : w) h = mix(h, x);
        }
        if (n.op == Op::Gather) {
            h = mix(h, n.table->size());
            if (!n.table->empty())
                for (std::size_t j = 0; j < 3; ++j) h = mix(h, bits_of((*n.table)[0][j]));
        }
        if (n.op == Op::Net) {
            h = mix(h, n.weights->size());
            for (const auto& w : *n.weights) h = mix(h, bits_of(w));
        }
        return h;
    }

    static bool equal_to(const Key& key, const FieldOp<T>& e) {
        const FieldOp<T>& n = *key.src;
        if (n.op != e.op || n.k != e.k) return false;
        const auto k = arity(n.op);
        if ((k > 0 && key.a != e.a) || (k > 1 && key.b != e.b) || (k > 2 && key.c != e.c))
            return false;
        switch (n.op) {
            case Op::Const:
                return same_number(n.value, e.value);
            case Op::Symbol:
                return n.name == e.name;
            case Op::At:
                return n.name == e.name && n.k == e.k && n.n_in == e.n_in;
            case Op::Kernel:
                return n.n_in == e.n_in && n.k == e.k && n.kernel && e.kernel &&
                       n.kernel->name == e.kernel->name && n.kernel->vecs == e.kernel->vecs;
            case Op::Sum:
                return n.n_in == e.n_in && n.name == e.name && n.name2 == e.name2;
            case Op::Pick: {
                if (!n.weights || !e.weights) return n.weights == e.weights;
                if (n.weights->size() != e.weights->size()) return false;
                for (std::size_t i = 0; i < n.weights->size(); ++i)
                    if (!same_number((*n.weights)[i], (*e.weights)[i])) return false;
                return true;
            }
            case Op::MatVec: {
                if (n.name != e.name || n.n_in != e.n_in || n.k != e.k || !n.weights || !e.weights) return false;
                if (n.weights == e.weights) return true;
                if (n.weights->size() != e.weights->size()) return false;
                for (std::size_t i = 0; i < n.weights->size(); ++i)
                    if (!same_number((*n.weights)[i], (*e.weights)[i])) return false;
                return true;
            }
            case Op::Noise:
                return n.noise == e.noise || n.noise->permutation() == e.noise->permutation();
            case Op::Gather: {
                if (n.table == e.table) return true;
                if (n.table->size() != e.table->size()) return false;
                for (std::size_t i = 0; i < n.table->size(); ++i)
                    for (std::size_t j = 0; j < 3; ++j)
                        if (!same_number((*n.table)[i][j], (*e.table)[i][j])) return false;
                return true;
            }
            case Op::Net: {
                if (n.weights == e.weights) return true;
                if (n.weights->size() != e.weights->size()) return false;
                for (std::size_t i = 0; i < n.weights->size(); ++i)
                    if (!same_number((*n.weights)[i], (*e.weights)[i])) return false;
                return true;
            }
            default:
                return true;
        }
    }

    static Key key_of(const FieldOp<T>& n) { return Key{&n, n.a, n.b, n.c}; }

    void index_place(std::uint64_t h, std::size_t i) {
        const std::size_t mask = index_.size() - 1;
        std::size_t pos = h & mask;
        while (index_[pos] != 0) pos = (pos + 1) & mask;
        index_[pos] = static_cast<std::uint32_t>(i + 1);
        ++index_used_;
    }

    void index_grow() {
        index_.assign(std::max<std::size_t>(16, index_.size() * 2), 0);
        index_used_ = 0;
        for (std::size_t j = 0; j < indexed_; ++j)
            if (indexable(ops_[j])) index_place(hash_of(key_of(ops_[j])), j);
    }

    void index_sync() {
        for (; indexed_ < ops_.size(); ++indexed_) {
            if (!indexable(ops_[indexed_])) continue;
            if ((index_used_ + 1) * 2 > index_.size()) index_grow();
            index_place(hash_of(key_of(ops_[indexed_])), indexed_);
        }
    }

    // The index of an op equal to `key`'s, appending a copy if there is
    // none. Opaque (and anything else not `indexable`) is always appended.
    std::uint32_t intern(const Key& key) {
        if (indexable(*key.src)) {
            index_sync();
            if (!index_.empty()) {
                const std::size_t mask = index_.size() - 1;
                for (std::size_t pos = hash_of(key) & mask; index_[pos] != 0; pos = (pos + 1) & mask)
                    if (equal_to(key, ops_[index_[pos] - 1])) return index_[pos] - 1;
            }
        }
        FieldOp<T> c = *key.src;
        c.a = key.a;
        c.b = key.b;
        c.c = key.c;
        ops_.push_back(std::move(c));
        return static_cast<std::uint32_t>(ops_.size() - 1);
    }

    // A pool assembled by hand, for FieldPoolAccess.
    static Field adopt(std::vector<FieldOp<T>> ops) {
        Field f;
        f.ops_ = std::move(ops);
        for (const auto& n : f.ops_) {
            f.structural_ = f.structural_ && n.op != Op::Opaque;
            f.reads_point_ = f.reads_point_ || n.op == Op::Point;
        }
        return f;
    }

    static Field input(Op o, std::uint32_t k) {
        Field f;
        f.ops_.clear();
        f.push(o);
        f.ops_.back().k = k;
        return f;
    }

    void push_const(T value) {
        FieldOp<T> n{};
        n.op = Op::Const;
        n.value = value;
        ops_.push_back(std::move(n));
    }

    void push(Op o) {
        FieldOp<T> n{};
        n.op = o;
        ops_.push_back(std::move(n));
    }

    T eval_into(T* s, const FieldInputs<T>& in) const {
        for (std::size_t i = 0; i < ops_.size(); ++i) {
            const auto& n = ops_[i];
            switch (n.op) {
                case Op::Const:  s[i] = n.value; break;
                case Op::U:      s[i] = in.u; break;
                case Op::V:      s[i] = in.v; break;
                case Op::Add:    s[i] = s[n.a] + s[n.b]; break;
                case Op::Sub:    s[i] = s[n.a] - s[n.b]; break;
                case Op::Mul:    s[i] = s[n.a] * s[n.b]; break;
                case Op::Div:    s[i] = s[n.a] / s[n.b]; break;
                // ADL-friendly like the rest of the library's math, so a
                // Field over a user scalar picks up that type's own min.
                case Op::Min:    { using std::min; s[i] = min(s[n.a], s[n.b]); break; }
                case Op::Max:    { using std::max; s[i] = max(s[n.a], s[n.b]); break; }
                case Op::Sin:    { using std::sin; s[i] = sin(s[n.a]); break; }
                case Op::Cos:    { using std::cos; s[i] = cos(s[n.a]); break; }
                case Op::Less:   s[i] = s[n.a] < s[n.b] ? T{1} : T{0}; break;
                case Op::Pow:    { using std::pow; s[i] = pow(s[n.a], s[n.b]); break; }
                case Op::Noise:  s[i] = (*n.noise)(s[n.a], s[n.b], s[n.c]); break;
                case Op::Id:     s[i] = static_cast<T>(in.id); break;
                case Op::Origin: s[i] = in.origin[n.k]; break;
                case Op::Point:  s[i] = in.p[n.k]; break;
                case Op::Hash:   s[i] = instance_unit<T>(in.id, n.k); break;
                case Op::Sqrt:   { using std::sqrt; s[i] = sqrt(s[n.a]); break; }
                case Op::Gather: s[i] = gather_at(*n.table, s[n.a], n.k); break;
                case Op::Log:    { using std::log; s[i] = log(s[n.a]); break; }
                case Op::Exp:    { using std::exp; s[i] = exp(s[n.a]); break; }
                case Op::Opaque: s[i] = n.fn(in.u, in.v); break;
                case Op::Coord:  s[i] = in.x[n.k]; break;
                case Op::At: {
                    const auto [v, size] = in.vector(n.name);
                    const std::size_t at = n.k ? (in.vec_row + in.id) / n.n_in : in.id;   // a head's value, or the instance's entry
                    s[i] = v && at < size ? v[at] : unbound();
                    break;
                }
                case Op::Pick: s[i] = n.weights && in.id < n.weights->size() ? (*n.weights)[in.id] : unbound(); break;
                case Op::Sum: {
                    const auto [x, size] = in.vector(n.name);
                    const auto [c, csize] = in.vector(n.name2);
                    const std::size_t base = in.vec_row * n.n_in;
                    const bool centred = !n.name2.empty();
                    if (!x || base + n.n_in > size || (centred && (!c || in.vec_row >= csize))) { s[i] = unbound(); break; }
                    const T m = centred ? c[in.vec_row] : T{};
                    T acc{};
                    for (std::uint32_t j = 0; j < n.n_in; ++j) acc = acc + (centred ? (x[base + j] - m) * (x[base + j] - m) : x[base + j]);
                    s[i] = acc;
                    break;
                }
                case Op::Kernel: s[i] = n.kernel ? run_kernel(*n.kernel, in, n.n_in, n.k) : unbound(); break;
                case Op::MatVec: {
                    const auto [v, size] = in.vector(n.name);
                    if (!v || size < n.n_in) { s[i] = unbound(); break; }
                    T acc{};
                    const auto& w = *n.weights;
                    if (n.k == kMatVecRow) {   // the row is the instance's, and the matrix is stored transposed
                        const std::size_t rows = w.size() / n.n_in, row = in.id;
                        if (row >= rows) { s[i] = unbound(); break; }   // past the rows, as At past its vector
                        for (std::uint32_t j = 0; j < n.n_in; ++j) acc = acc + w[std::size_t(j) * rows + row] * v[j];
                    } else {
                        for (std::uint32_t j = 0; j < n.n_in; ++j) acc = acc + w[std::size_t(n.k) * n.n_in + j] * v[j];
                    }
                    s[i] = acc;
                    break;
                }
                case Op::Symbol: s[i] = unbound(); break;
                case Op::Abs:    { using std::abs; s[i] = abs(s[n.a]); break; }
                case Op::Net: {
                    const T x[3] = {s[n.a], s[n.b], s[n.c]};
                    s[i] = net_at(n.weights->data(), net_inputs(n.weights->size(), n.k), n.k, x);
                    break;
                }
            }
        }
        return s[ops_.size() - 1];
    }

    // A kernel op's identity in names: its own, then its vectors', in order.
    static std::vector<const std::string*> kernel_names(const FieldOp<T>& n) {
        std::vector<const std::string*> out;
        if (!n.kernel) return out;
        out.push_back(&n.kernel->name);
        for (const auto& v : n.kernel->vecs) out.push_back(&v);
        return out;
    }

    static T unbound() {
        if constexpr (std::numeric_limits<T>::has_quiet_NaN) return std::numeric_limits<T>::quiet_NaN();
        else return T(std::numeric_limits<double>::quiet_NaN());
    }

    // `intern` without the lookup, for a field built without merging.
    std::uint32_t push_copy(const Key& key) {
        FieldOp<T> c = *key.src;
        c.a = key.a;
        c.b = key.b;
        c.c = key.c;
        ops_.push_back(std::move(c));
        return static_cast<std::uint32_t>(ops_.size() - 1);
    }

public:
    // The gather's arithmetic, public so an interpreter of the lowered form
    // shares the rounding rather than repeating it: truncation toward zero
    // is `static_cast` to an unsigned index, which for a non-negative index
    // is a floor, then clamped into the table.
    static T gather_at(const std::vector<Vec<T, 3>>& table, T index, std::uint32_t k) {
        if (table.empty()) return T{0};
        const T lo = index < T{0} ? T{0} : index;
        auto i = static_cast<std::size_t>(lo);
        if (i >= table.size()) i = table.size() - 1;
        return table[i][k];
    }

private:

    // Append y's ops, with their child indices shifted, then the parent
    // naming both roots. This is the whole of composition: the parent can
    // only name indices that already exist, so topological order holds by
    // construction rather than being repaired afterwards.
    //
    // The order check is per node and O(1), not a walk of the array. That
    // is both cheaper and a stronger statement: it verifies that the
    // operation which is supposed to preserve the invariant actually does,
    // at the moment it could break it, rather than re-deriving afterwards
    // that the invariant still holds. The O(ops) version it replaced cost
    // 21% of the build time of a 4 000-term field -- measured, not guessed,
    // and the other 79% was the copying that `operator+=` now avoids.
    void append(Op o, const Field& y) {
        const auto x_root = static_cast<std::uint32_t>(ops_.size() - 1);
        const auto y_root = append_operand(y);

        FieldOp<T> parent{};
        parent.op = o;
        parent.a  = x_root;
        parent.b  = y_root;
        assert(parent.a < ops_.size() && parent.b < ops_.size() &&
               "Field: a child must precede its parent");
        ops_.push_back(std::move(parent));
    }

    // One child, which is always the current root -- so there is nothing
    // to shift and nothing that could land out of order.
    void push_unary(Op o) {
        FieldOp<T> n{};
        n.op = o;
        n.a  = static_cast<std::uint32_t>(ops_.size() - 1);
        ops_.push_back(std::move(n));
    }

    // y's ops, shifted, and the index its root landed at. The half of
    // `append` that does not know how many operands the parent will have,
    // split out so a three-child op appends two of them the same way.
    std::uint32_t append_operand(const Field& y) {
        // `x += x`: the loop below appends to the pool it reads from.
        if (&y == this) {
            const Field copy = y;
            return append_operand(copy);
        }

        // Reserve only past the current capacity, and then geometrically.
        // A bare `reserve(size() + k)` on every append reallocates every
        // time -- it asks for exactly what is needed, which defeats the
        // vector's own doubling and turns a linear accumulation into a
        // quadratic one. Measured: the accumulating form stayed quadratic
        // (12.5 s for 19 800 terms) until this line was written this way.
        const std::size_t need = ops_.size() + y.ops_.size() + 1;
        if (need > ops_.capacity())
            ops_.reserve(std::max(need, ops_.capacity() * 2));

        if (consing_) {
            // `at[j]` is where y's op j landed: a new index, or the index of
            // an equal op already here.
            std::vector<std::uint32_t> at(y.ops_.size());
            for (std::size_t j = 0; j < y.ops_.size(); ++j) {
                const auto& n = y.ops_[j];
                const auto k = arity(n.op);
                at[j] = intern(Key{&n, k > 0 ? at[n.a] : n.a, k > 1 ? at[n.b] : n.b,
                                   k > 2 ? at[n.c] : n.c});
                assert((k < 1 || at[n.a] < at[j]) && (k < 2 || at[n.b] < at[j]) &&
                       (k < 3 || at[n.c] < at[j]) && "Field: a child must precede its parent");
            }
            structural_ = structural_ && y.structural_;
            reads_point_ = reads_point_ || y.reads_point_;
            return at.back();
        }

        const auto shift = static_cast<std::uint32_t>(ops_.size());
        for (const auto& n : y.ops_) {
            FieldOp<T> c = n;
            const auto k = arity(c.op);
            if (k > 0) c.a += shift;
            if (k > 1) c.b += shift;
            if (k > 2) c.c += shift;
            assert((k < 1 || c.a < ops_.size()) && (k < 2 || c.b < ops_.size()) &&
                   (k < 3 || c.c < ops_.size()) &&
                   "Field: a child must precede its parent");
            ops_.push_back(std::move(c));
        }

        structural_ = structural_ && y.structural_;
        reads_point_ = reads_point_ || y.reads_point_;
        return static_cast<std::uint32_t>(ops_.size() - 1);
    }

};

// A net of one hidden tanh layer of H units over F inputs (one to three), from the weights a
// `TanhNet<F, H>` holds (`net.weights()`, in its order), so the field computes what the net does.
// Their count is fixed at compile time: the array is the net's own type.
template<std::size_t F, std::size_t H, Scalar T>
Field<T> net(const std::array<T, F * H + 2 * H + 1>& weights, const std::array<Field<T>, F>& inputs) {
    static_assert(F >= 1 && F <= 3 && H >= 1, "a Net op reads one to three inputs through at least one unit");
    return *Field<T>::net_of(std::vector<T>(weights.begin(), weights.end()), H,
                             std::vector<Field<T>>(inputs.begin(), inputs.end()));
}

// Whether two fields are the same function. Candidates are the fields with
// one `content_id`; the answer is yes only when their descriptions agree
// word for word, so an id collision is a "no", never a wrong "yes". A field
// with no exact description (see `canonical_key`) is equal to nothing.
template<Scalar T>
bool same_value(const Field<T>& a, const Field<T>& b) {
    if (a.content_id() != b.content_id()) return false;
    std::vector<std::uint64_t> ka, kb;
    return a.canonical_key(ka) && b.canonical_key(kb) && ka == kb;
}

// ── What a field report has to say ───────────────────────────────
//
// Three rules, each of which exists because of a specific way this went
// wrong or could go wrong.
//
// 1. **Separate the units.** An earlier version of this struct counted
//    fields and leaves in the same tally, so `fields=5, recognized=4,
//    structural=1` read as three alternatives that happened to add up.
//    They are not alternatives and they do not add up in general: a
//    field can be non-structural and still hold several opaque leaves,
//    and then nothing sums. Fields and leaves are now separate groups,
//    each with an identity that must hold, and `check()` asserts both.
//
// 2. **Count `unknown` separately and print it even when zero.** A tally
//    reading "39 600 fields, 1 distinct type" cannot be told apart from
//    "all 39 600 fell into one unknown bucket" -- the same shape of
//    defect as a NaN root reporting itself as real, which
//    `conventions.md` names. Zero unknowns is information; a missing
//    line is not.
//
// 3. **Give `payload_bytes` its comparison.** A number with no threshold
//    is a number with no answer: the reader cannot tell whether 1 544 B
//    is fine and 9.67 MB is not. The threshold is not arbitrary and not
//    a size -- it is the cache. `benchmarks/bench_trace.cpp:84` measured
//    19 800 closures each capturing a 512-byte PerlinNoise by value as
//    "~9.7 MB of identical tables against a 12 MB L3", costing ~3% of
//    frame time. So the comparison to make is against L3, and
//    `payload_verdict()` below states it rather than leaving the reader
//    to know it.

struct FieldStats {
    // Fields examined. structural_fields + opaque_fields == fields.
    std::size_t fields = 0;
    std::size_t structural_fields = 0;  // no opaque leaf anywhere in it
    std::size_t opaque_fields = 0;      // at least one opaque leaf

    // Leaves found. recognized_leaves + unknown_leaves == opaque_leaves.
    std::size_t opaque_leaves = 0;
    std::size_t recognized_leaves = 0;  // closure type known
    std::size_t unknown_leaves = 0;     // could not be classified

    std::size_t distinct_types = 0;
    std::size_t payload_bytes = 0;      // captured state in opaque leaves

    // The two identities, checkable. They are the reason the groups are
    // split: if either fails, the report is describing something other
    // than what it says.
    bool consistent() const {
        return structural_fields + opaque_fields == fields &&
               recognized_leaves + unknown_leaves == opaque_leaves;
    }
};

// Typical L3 on the machine bench_trace.cpp was measured on. Not a
// portable fact, which is why it is named rather than hidden in a
// comparison -- a reader on different hardware should substitute theirs.
inline constexpr std::size_t kReferenceL3Bytes = 12u * 1024 * 1024;

// The comparison a bare byte count cannot make for itself.
inline const char* payload_verdict(std::size_t payload_bytes) {
    if (payload_bytes * 4 >= kReferenceL3Bytes)
        return "comparable to L3 -- captures are evicting the scene; capture by reference or share";
    if (payload_bytes * 32 >= kReferenceL3Bytes)
        return "a visible fraction of L3 -- worth looking at what is captured by value";
    return "small against L3";
}

// The leaf half of a field's accounting, on its own. Split out because a
// factor written as an expression has leaves to report -- it may itself
// hold an opaque one -- but is not a field in its own right: it is part of
// the motion it scales, and counting it separately would make `fields`
// grow when a scene is rewritten more structurally, which is backwards.
template<Scalar T>
void accumulate_leaves(FieldStats& stats, const Field<T>& f,
                       std::vector<std::type_index>& seen) {
    for (std::size_t i = 0; i < f.size(); ++i) {
        const auto& n = f.op(i);
        if (n.op != Op::Opaque) continue;
        ++stats.opaque_leaves;
        if (n.type == std::type_index(typeid(void))) {
            ++stats.unknown_leaves;
            continue;
        }
        ++stats.recognized_leaves;
        stats.payload_bytes += n.payload;
        if (std::find(seen.begin(), seen.end(), n.type) == seen.end())
            seen.push_back(n.type);
    }
}

template<Scalar T>
void accumulate(FieldStats& stats, const Field<T>& f,
                std::vector<std::type_index>& seen) {
    ++stats.fields;
    if (f.is_structural()) ++stats.structural_fields;
    else                   ++stats.opaque_fields;

    accumulate_leaves(stats, f, seen);
    stats.distinct_types = seen.size();
}

// ── A field over points, and the environment it reads ────────────
//
// The same design as Field one dimension up: a flat pool, children before
// parents, an opaque callable as a leaf rather than as an alternative to
// the expression.
//
// What differs is the input, and that difference is the point. A motion
// today is a function of a point and a time, and writing `(p, t)` into
// every signature would mean that giving an object its own clock, or
// letting a solver write its pose, changes every signature and every call
// site in every scene anyone has written. So the input is a **named
// environment**. Today it carries exactly what it carried before and
// behaves identically; tomorrow a field is added to this struct and
// nothing else moves.
//
// That is the cheapest possible hedge against questions that are open on
// purpose -- where mutable state lives, whether a timer is a function or
// a state, whether physics bodies live in the trace or beside it. None of
// them has a consumer yet, so none is being answered here. This costs
// nothing and stops the answers from being expensive.
template<Scalar T = double>
struct MotionEnv {
    Vec<T, 3> p{};   // the point being moved
    T t{};           // scene time

    // Where this *instance* sits at rest -- one value per object, not one
    // per vertex, and that difference is the whole reason it can be here
    // at all.
    //
    // A motion that tells instances apart has to read something that
    // differs between them. Before this the only such thing was `p`, and
    // reading `p` makes a motion a deformation: the affine test refuses
    // it, correctly, because a term that varies per vertex cannot be a
    // shared transform. So a `Scatter` had one motion for all its
    // instances and they all flew the same way.
    //
    // An origin varies per object and is constant across an object's
    // vertices, so a field reading it stays affine in the point and stays
    // instanceable. The particle's trajectory comes from where it
    // started; its shape does not move.
    //
    // This is also what a plain radial burst needs, which is less obvious.
    // A placement is `b + R*s*p` applied to every vertex, and a scattered
    // vertex is `seat + F*local` -- so one scalar `s` scales the distance
    // flown *and* the speck, and expanding the cloud inflates every fleck
    // with it. `seat` and `local` arrive already summed into `p`;
    // separating them is exactly this field.
    Vec<T, 3> origin{};

    // Which instance this is, counting a Scatter's sites in order: the
    // integer a per-instance quantity is hashed from.
    //
    // The origin used to be that input, hashed through the bit patterns of
    // its coordinates, and it cannot be on a GPU that has no fp64: the bits
    // being hashed do not exist there, so the device would give every
    // particle different parameters from the host. An index is the same
    // integer on both. A node that is its own object is instance 0.
    std::uint32_t id = 0;
};

enum class VecOp : std::uint8_t {
    Point,     // the environment's p
    Const,     // a literal vector
    Add, Sub,
    Scale,     // child a, times a scalar read from the environment
    Rotate,    // child a, turned by a rotation read from the environment
    // A vector made of three scalar fields, one per component, held in
    // `factor_fields`. The way a scalar expression -- a hash, a gathered
    // target, a noise -- becomes a position or a colour without a closure.
    Make,
    Opaque,    // a callable leaf; `reads_point` says whether it uses p
};

inline const char* vec_op_name(VecOp o) {
    switch (o) {
        case VecOp::Point:  return "Point";
        case VecOp::Const:  return "Const";
        case VecOp::Add:    return "Add";
        case VecOp::Sub:    return "Sub";
        case VecOp::Scale:  return "Scale";
        case VecOp::Rotate: return "Rotate";
        case VecOp::Make:   return "Make";
        case VecOp::Opaque: return "Opaque";
    }
    return "?";
}

inline bool is_binary(VecOp o) { return o == VecOp::Add || o == VecOp::Sub; }

// One child, named once rather than spelled out at each of the four
// places that shift indices, test affinity or walk a path. Adding a
// second unary op is then one entry here instead of four edits that must
// agree.
inline bool is_unary(VecOp o) { return o == VecOp::Scale || o == VecOp::Rotate; }

template<Scalar T = double>
struct VecFieldOp {
    VecOp op = VecOp::Point;
    Vec<T, 3> value{};
    std::uint32_t a = 0, b = 0;

    // move_only_function, not std::function, and deliberately not the
    // same choice the scalar field makes. A motion hook is allowed to own
    // move-only state -- tests/test_build_dsl.cpp has one owning a
    // unique_ptr -- and that capability was added on purpose in PR #26.
    // A thickness cannot make the same choice, because it flows into
    // ParametricSurface's ParamFn, which is a std::function.
    //
    // This costs copyability: a VecField is move-only, so a TraceNode and
    // a Trace are too, so cook() consumes a trace rather than copying it.
    // That is the status quo and it is fine. What it does NOT cost is the
    // report: identity is captured as typeid(F) at construction, below, so
    // a motion is classifiable whether or not the erasure that holds it
    // can be asked. The report's blind spot was never move_only_function's
    // missing target_type() -- it was that the type did not belong to us.
    detail::move_only_function<Vec<T, 3>(const MotionEnv<T>&) const> fn;

    // The scalar a Scale multiplies by. Read from the environment, never
    // from the point -- a Scale whose factor depended on the point would
    // be a deformation again.
    detail::move_only_function<T(const MotionEnv<T>&) const> scale_fn;

    // The rotation a Rotate turns by, under exactly the same rule: read
    // from the environment, never from the point. A rotation that varied
    // per vertex would bend the object rather than orient it.
    //
    // Stored as the matrix rather than as an axis-angle vector, because
    // this is the form both consumers want -- evaluation multiplies a
    // point by it, and a placement hands it to a ray test that needs the
    // transpose. Callers who think in axis-angle get the `rotated()`
    // overload that exponentiates through SO3, so nothing is lost at the
    // authoring end and no exp() runs per vertex.
    detail::move_only_function<Matrix<T, 3, 3>(const MotionEnv<T>&) const> rot_fn;

    // The same factor, written as an expression instead of as a closure --
    // empty when the caller passed a callable, which is what the two
    // erasures above have always held.
    //
    // One entry for a Scale (the scalar), three for a Rotate (the
    // axis-angle components, in order). The closures above are still the
    // evaluation path even when this is populated: they are then thin
    // wrappers around these, so nothing in eval, in `is_placement()` or in
    // `placement_at()` has to learn a second way to read a factor. What
    // this buys is not speed but *readability by the library* -- a factor
    // in here can be inspected, exported and rewritten, and a factor in a
    // closure cannot be any of the three.
    //
    // Twenty of the donut's twenty-four factors are one stateless
    // `smoothstep` of time. They were opaque for want of somewhere to
    // write them down, not for want of structure.
    std::vector<Field<T>> factor_fields;

    // **The distinction that decides whether a motion can be instanced**,
    // and it is not "structural versus opaque". A leaf may be as opaque as
    // it likes -- the donut's particle position is Perlin noise and always
    // will be -- as long as it does not read the *point*.
    //
    // Cost is per vertex. A term that ignores p is evaluated once per
    // object per frame; a term that reads p is evaluated once per vertex.
    // So a motion of the form A(t) + p * s(t), with A and s opaque but
    // p-blind, still places a shared geometry with a transform: A and s
    // are 19 800 evaluations, not 19 800 x 8. Requiring A and s to be
    // *structural* would have meant making PerlinNoise an expression,
    // which is both enormous and unnecessary.
    //
    // Defaults to true, because assuming a leaf ignores p when it does not
    // would silently collapse a deformation onto one shape. Saying it
    // ignores p is a promise the author makes, via `opaque_of_time`.
    bool reads_point = true;
    std::type_index type = std::type_index(typeid(void));
    std::size_t payload = 0;
    bool stateless = false;

    // Tells a closure from every other one, as `FieldOp::serial` does for a
    // scalar leaf: set on an Opaque leaf and on a Scale or Rotate that
    // holds a callable instead of an expression, 0 otherwise.
    std::uint64_t serial = 0;
};

template<Scalar T = double>
class VecField {
public:
    // Default is the identity motion, structurally: not an opaque lambda
    // that happens to return its argument, but a Point node a reader can
    // see is the identity.
    VecField() { push(VecOp::Point); }

    static VecField point() { return VecField{}; }

    // What a factor or a component field reads, from a motion's
    // environment: time as the first parameter under the convention the
    // factors have always used, then the instance, its origin and the point.
    static FieldInputs<T> inputs_of(const MotionEnv<T>& e) {
        return FieldInputs<T>{e.t, T{0}, e.id, e.origin, e.p};
    }

    // A vector from three scalar fields. Structural exactly when all three
    // are, and reading the point exactly when one of them does -- which is
    // what decides whether a motion built from it can still be a placement.
    static VecField make(Field<T> x, Field<T> y, Field<T> z) {
        VecField f;
        f.ops_.clear();
        VecFieldOp<T> n{};
        n.op = VecOp::Make;
        const bool structural = x.is_structural() && y.is_structural() && z.is_structural();
        n.factor_fields.push_back(std::move(x));
        n.factor_fields.push_back(std::move(y));
        n.factor_fields.push_back(std::move(z));
        f.ops_.push_back(std::move(n));
        f.structural_ = structural;
        return f;
    }

    static VecField constant(const Vec<T, 3>& v) {
        VecField f;
        f.ops_.clear();
        VecFieldOp<T> n{};
        n.op = VecOp::Const;
        n.value = v;
        f.ops_.push_back(std::move(n));
        return f;
    }

    // A pure translation, structurally -- the case that matters most,
    // because a translation is an isometry and so a node carrying one
    // could in principle keep its exact analytic form instead of dropping
    // it. Recognising that is what an opaque callable can never support
    // and this representation can; the check itself is the next step, not
    // this one.
    static VecField translation(const Vec<T, 3>& by) {
        return point() + constant(by);
    }

    // An opaque leaf reading where this instance started, and the time.
    //
    // Same promise as `opaque_of_time` and kept the same way: the callable
    // is handed an origin and a `t` and has no route to the point, so the
    // *signature* enforces what a comment could only ask for. That is what
    // lets `reads_point` stay false and the motion stay a placement while
    // every instance still flies its own way.
    template<typename F>
        requires std::is_invocable_r_v<Vec<T, 3>, const F&, const Vec<T, 3>&, T>
    static VecField opaque_per_instance(F fn) {
        VecField f;
        f.ops_.clear();
        VecFieldOp<T> n{};
        n.op          = VecOp::Opaque;
        n.type        = std::type_index(typeid(F));
        n.payload     = sizeof(F);
        n.stateless   = std::is_empty_v<F>;
        n.serial      = detail::opaque_identity(n.type, n.stateless);
        n.reads_point = false;
        n.fn = [fn = std::move(fn)](const MotionEnv<T>& e) { return fn(e.origin, e.t); };
        f.ops_.push_back(std::move(n));
        f.structural_ = false;
        return f;
    }

    // An opaque leaf that promises not to read the point. The promise is
    // the whole content of this factory -- the callable takes an
    // environment and cannot reach a point through it, so the signature
    // enforces what the comment on `reads_point` describes.
    template<typename F>
        requires std::is_invocable_r_v<Vec<T, 3>, const F&, T>
    static VecField opaque_of_time(F fn) {
        VecField f;
        f.ops_.clear();
        VecFieldOp<T> n{};
        n.op          = VecOp::Opaque;
        n.type        = std::type_index(typeid(F));
        n.payload     = sizeof(F);
        n.stateless   = std::is_empty_v<F>;
        n.serial      = detail::opaque_identity(n.type, n.stateless);
        n.reads_point = false;
        n.fn = [fn = std::move(fn)](const MotionEnv<T>& e) { return fn(e.t); };
        f.ops_.push_back(std::move(n));
        f.structural_ = false;
        return f;
    }

    // A Scale or a Rotate carries its factor as a closure, and that
    // closure is every bit as opaque as a leaf built by `make_opaque`.
    // It has to be recorded as such, in the same three fields, or the
    // report cannot see it.
    //
    // It could not, and said so in our favour. `accumulate` only looks at
    // nodes whose op is `Opaque`, and these are `Scale` and `Rotate`, so
    // twenty-four closures in the donut scene were invisible to both the
    // report and `is_structural()` -- which kept answering "structural"
    // for a field with a lambda inside it. The printed figure was 66 of
    // 73 fields structural, reading as "nearly all of it"; the truth was
    // under half. A measurement that is wrong towards "everything is
    // fine" is the one that never gets questioned, and this one is the
    // instrument the export question is measured with.
    template<typename F>
    static void note_factor(VecFieldOp<T>& n) {
        n.type      = std::type_index(typeid(F));
        n.payload   = sizeof(F);
        n.stateless = std::is_empty_v<F>;
        n.serial    = detail::opaque_identity(n.type, n.stateless);
    }

    // `field * s(t)`. The factor reads time, never the point: a factor
    // that varied per vertex would make this a deformation again, which
    // is the thing the whole distinction exists to keep out.
    //
    // Consumes the field rather than copying it, because a pool of
    // move-only leaves cannot be copied -- the same reason `operator+`
    // takes its left operand by value.
    // A factor that varies per instance: same rule as the motion itself,
    // reading the origin rather than the point, so a scale can differ
    // between instances without becoming a deformation.
    template<typename S>
        requires (!std::is_invocable_r_v<T, const S&, T>) &&
                 std::is_invocable_r_v<T, const S&, const Vec<T, 3>&, T>
    friend VecField scaled(VecField x, S s) {
        VecFieldOp<T> n{};
        n.op       = VecOp::Scale;
        n.a        = static_cast<std::uint32_t>(x.ops_.size() - 1);
        n.scale_fn = [s = std::move(s)](const MotionEnv<T>& e) { return s(e.origin, e.t); };
        note_factor<S>(n);
        assert(n.a < x.ops_.size() && "VecField: a child must precede its parent");
        x.ops_.push_back(std::move(n));
        x.structural_ = false;
        return x;
    }

    template<typename S>
        requires std::is_invocable_r_v<T, const S&, T>
    friend VecField scaled(VecField x, S s) {
        VecFieldOp<T> n{};
        n.op       = VecOp::Scale;
        n.a        = static_cast<std::uint32_t>(x.ops_.size() - 1);
        n.scale_fn = [s = std::move(s)](const MotionEnv<T>& e) { return s(e.t); };
        note_factor<S>(n);
        assert(n.a < x.ops_.size() && "VecField: a child must precede its parent");
        x.ops_.push_back(std::move(n));
        x.structural_ = false;
        return x;
    }

    // The same factor, written as an expression rather than as a callable,
    // and the overload that makes a growing object structural.
    //
    // It exists because the two above cannot be fixed by writing a scene
    // more carefully. With only callable factors, any scene that grows or
    // spins holds a closure *by construction*, so "the scene exports" is
    // not a claim that is currently false -- it is one that cannot become
    // true. That is the difference between a gap and a locked door.
    //
    // **The convention, and it is a choice rather than a consequence: the
    // factor reads time as the field's first parameter, and its second is
    // zero.** `Field` names its inputs "first" and "second" instead of u
    // and v exactly so they can be bound to something that is not a
    // surface domain, and this is that something. The second is zero and
    // not also t, so that nothing reads as meaningful by accident.
    //
    // A factor that must differ between instances stays a callable, and
    // that is not a temporary shortfall: the only such factor in the donut
    // scene picks its axis through an integer hash and a modulo, which
    // Add/Sub/Mul/Div/Const cannot express and which would therefore stay
    // an opaque leaf under any widening of this signature.
    friend VecField scaled(VecField x, Field<T> s) {
        VecFieldOp<T> n{};
        n.op = VecOp::Scale;
        n.a  = static_cast<std::uint32_t>(x.ops_.size() - 1);

        const bool structural = s.is_structural();
        n.factor_fields.push_back(s);
        n.scale_fn = [s = std::move(s)](const MotionEnv<T>& e) { return s(inputs_of(e)); };

        // No note_factor here, deliberately. The identity of a factor that
        // has an expression behind it *is* the expression, and the report
        // reads it out of `factor_fields` rather than out of a typeid.
        assert(n.a < x.ops_.size() && "VecField: a child must precede its parent");
        x.ops_.push_back(std::move(n));

        // Structural unless the expression itself holds an opaque leaf --
        // which it can, since any (u, v) callable converts to a Field. So
        // this overload does not promise structurality, it *propagates* it.
        if (!structural) x.structural_ = false;
        return x;
    }

    // `R(t) * field`. The companion to `scaled`, and the op that turns a
    // placement from "somewhere else" into "somewhere else, facing
    // somewhere else" -- without it every instance of a shared geometry
    // is not merely in the same pose but in the *same orientation*, which
    // is invisible on a sphere and impossible to miss on anything with a
    // side.
    //
    // Two overloads, because the two ways of saying a rotation are both
    // natural and neither should have to be converted by hand. This one
    // takes the matrix; the next takes an axis-angle vector and
    // exponentiates it through SO3, which is what a constant orientation
    // (`[o](T) { return o; }`) and a spin (`[w](T t) { return w * t; }`)
    // both want to write.
    // Per-instance turns, for the same reason `scaled` has them: a
    // scatter has one motion field, so anything that must differ between
    // its instances has to read the origin. Without this every flake in a
    // cloud tumbles in lockstep.
    template<typename R>
        requires (!std::is_invocable_r_v<Matrix<T, 3, 3>, const R&, T>) &&
                 (!std::is_invocable_r_v<Vec<T, 3>, const R&, T>) &&
                 std::is_invocable_r_v<Vec<T, 3>, const R&, const Vec<T, 3>&, T>
    friend VecField rotated(VecField x, R r) {
        // Recorded after the fact so the report names the type the caller
        // actually wrote, not the axis-angle wrapper put around it here.
        auto f = rotated(std::move(x), [r = std::move(r)](const Vec<T, 3>& o, T t) {
            return algebra::SO3<T>{}.exp(r(o, t));
        });
        note_factor<R>(f.ops_.back());
        return f;
    }

    template<typename R>
        requires (!std::is_invocable_r_v<Matrix<T, 3, 3>, const R&, T>) &&
                 std::is_invocable_r_v<Matrix<T, 3, 3>, const R&, const Vec<T, 3>&, T>
    friend VecField rotated(VecField x, R r) {
        VecFieldOp<T> n{};
        n.op     = VecOp::Rotate;
        n.a      = static_cast<std::uint32_t>(x.ops_.size() - 1);
        n.rot_fn = [r = std::move(r)](const MotionEnv<T>& e) { return r(e.origin, e.t); };
        note_factor<R>(n);
        assert(n.a < x.ops_.size() && "VecField: a child must precede its parent");
        x.ops_.push_back(std::move(n));
        x.structural_ = false;
        return x;
    }

    template<typename R>
        requires std::is_invocable_r_v<Matrix<T, 3, 3>, const R&, T>
    friend VecField rotated(VecField x, R r) {
        VecFieldOp<T> n{};
        n.op     = VecOp::Rotate;
        n.a      = static_cast<std::uint32_t>(x.ops_.size() - 1);
        n.rot_fn = [r = std::move(r)](const MotionEnv<T>& e) { return r(e.t); };
        note_factor<R>(n);
        assert(n.a < x.ops_.size() && "VecField: a child must precede its parent");
        x.ops_.push_back(std::move(n));
        x.structural_ = false;
        return x;
    }

    template<typename R>
        requires (!std::is_invocable_r_v<Matrix<T, 3, 3>, const R&, T>) &&
                 std::is_invocable_r_v<Vec<T, 3>, const R&, T>
    friend VecField rotated(VecField x, R r) {
        auto f = rotated(std::move(x), [r = std::move(r)](T t) {
            return algebra::SO3<T>{}.exp(r(t));
        });
        note_factor<R>(f.ops_.back());
        return f;
    }

    // The turn as an expression: the axis-angle vector, one field per
    // component, under the same convention as `scaled` -- time is the
    // first parameter and the second is zero.
    //
    // Three fields rather than one vector-valued field because `Field` is
    // scalar-valued and `VecField` is the wrong shape here: a VecField
    // reads a point, and a factor that read the point would be a
    // deformation, which is the one thing this whole distinction exists to
    // keep out. Three scalars cannot express that mistake.
    //
    // Exponentiated through SO3 exactly as the callable axis-angle
    // overload above does, so a constant orientation is
    // `rotated(f, 0, 0, yaw)` and a spin is `rotated(f, 0, 0, w *
    // Field<T>::u())` -- both structural, neither needing a lambda.
    friend VecField rotated(VecField x, Field<T> ax, Field<T> ay, Field<T> az) {
        VecFieldOp<T> n{};
        n.op = VecOp::Rotate;
        n.a  = static_cast<std::uint32_t>(x.ops_.size() - 1);

        const bool structural =
            ax.is_structural() && ay.is_structural() && az.is_structural();
        n.factor_fields.push_back(ax);
        n.factor_fields.push_back(ay);
        n.factor_fields.push_back(az);
        n.rot_fn = [ax = std::move(ax), ay = std::move(ay), az = std::move(az)](
                       const MotionEnv<T>& e) {
            const auto in = inputs_of(e);
            return algebra::SO3<T>{}.exp(Vec<T, 3>{ax(in), ay(in), az(in)});
        };

        assert(n.a < x.ops_.size() && "VecField: a child must precede its parent");
        x.ops_.push_back(std::move(n));
        if (!structural) x.structural_ = false;
        return x;
    }

    // A callable leaf. Accepts either shape: a function of the whole
    // environment, or the historical (p, t) -- the latter wrapped, so
    // every scene written against the old signature still compiles while
    // new code can read whatever the environment grows.
    template<typename F>
        requires std::is_invocable_r_v<Vec<T, 3>, const F&, const MotionEnv<T>&>
    static VecField opaque(F fn) {
        return make_opaque<F>(std::move(fn));
    }

    template<typename F>
        requires (!std::is_invocable_r_v<Vec<T, 3>, const F&, const MotionEnv<T>&>) &&
                 std::is_invocable_r_v<Vec<T, 3>, const F&, const Vec<T, 3>&, T>
    static VecField opaque(F fn) {
        return make_opaque<F>(
            [fn = std::move(fn)](const MotionEnv<T>& e) { return fn(e.p, e.t); },
            sizeof(F), std::type_index(typeid(F)), std::is_empty_v<F>);
    }

    template<typename F>
        requires (!std::is_same_v<std::remove_cvref_t<F>, VecField>) &&
                 (std::is_invocable_r_v<Vec<T, 3>, const F&, const MotionEnv<T>&> ||
                  std::is_invocable_r_v<Vec<T, 3>, const F&, const Vec<T, 3>&, T>)
    VecField(F fn) : VecField(opaque(std::move(fn))) {}   // NOLINT: implicit on purpose

    Vec<T, 3> operator()(const MotionEnv<T>& env) const {
        constexpr std::size_t kInline = 32;
        if (ops_.size() <= kInline) {
            Vec<T, 3> scratch[kInline];
            return eval_into(scratch, env);
        }
        std::vector<Vec<T, 3>> scratch(ops_.size());
        return eval_into(scratch.data(), env);
    }

    // The historical call shape, kept so call sites read unchanged.
    Vec<T, 3> operator()(const Vec<T, 3>& p, T t) const {
        return (*this)(MotionEnv<T>{p, t});
    }

    bool is_structural() const { return structural_; }
    bool is_identity() const {
        return ops_.size() == 1 && ops_[0].op == VecOp::Point;
    }

    // ── Placement: what makes a motion instanceable ──────────────
    //
    // Does this op's value depend on the point being moved? Derived by
    // walking, not declared -- the same call as `is_structural()`, and for
    // the same reason: a flag kept in sync by hand goes stale.
    bool reads_point(std::size_t i) const {
        const auto& n = ops_[i];
        switch (n.op) {
            case VecOp::Point:  return true;
            case VecOp::Const:  return false;
            case VecOp::Opaque: return n.reads_point;
            case VecOp::Make:   return factor_reads_point(n);
            case VecOp::Scale:
            case VecOp::Rotate: return reads_point(n.a) || factor_reads_point(n);
            case VecOp::Add:
            case VecOp::Sub:    return reads_point(n.a) || reads_point(n.b);
        }
        return true;
    }

    // Whether this op's value can depend on the scene time, derived by
    // walking like `reads_point`. A leaf that is a callable is handed `t`
    // and cannot be asked what it does with it, so it counts as reading
    // it; so does a Scale or Rotate whose factor is a callable
    // (`factor_fields` empty) -- only a factor written as fields can be
    // seen not to read time.
    bool reads_time(std::size_t i) const {
        const auto& n = ops_[i];
        switch (n.op) {
            case VecOp::Point:  return false;
            case VecOp::Const:  return false;
            case VecOp::Opaque: return true;
            case VecOp::Make:   return factor_reads_time(n);
            case VecOp::Scale:
            case VecOp::Rotate: return reads_time(n.a) || factor_reads_time(n);
            case VecOp::Add:
            case VecOp::Sub:    return reads_time(n.a) || reads_time(n.b);
        }
        return true;
    }
    bool reads_time() const { return reads_time(ops_.size() - 1); }

    // ── Named symbols in a motion's factors; see Op::Symbol ──────
    //
    // A motion reads a symbol only through a factor written as a field, so these are the factors'
    // symbols: named, sorted, each once; and bound, each factor rebound and the closure that
    // evaluates it rebuilt from the bound field, so the evaluation path and the factor a reader
    // sees stay one. Taken by rvalue: a VecField is move-only.
    std::vector<std::string> free_symbols() const {
        std::vector<std::string> names;
        for (const auto& n : ops_)
            for (const auto& g : n.factor_fields)
                for (auto& name : g.free_symbols()) names.push_back(std::move(name));
        std::ranges::sort(names);
        names.erase(std::unique(names.begin(), names.end()), names.end());
        return names;
    }

    VecField bind(const std::string& name, const Field<T>& value) && {
        for (auto& n : ops_) {
            bool touched = false;
            for (auto& g : n.factor_fields) {
                const auto open = g.free_symbols();
                if (std::ranges::find(open, name) == open.end()) continue;
                g = g.bind(name, value);
                touched = true;
            }
            if (!touched) continue;
            if (n.op == VecOp::Scale && n.factor_fields.size() == 1)
                n.scale_fn = [s = n.factor_fields[0]](const MotionEnv<T>& e) { return s(inputs_of(e)); };
            if (n.op == VecOp::Rotate && n.factor_fields.size() == 3)
                n.rot_fn = [ax = n.factor_fields[0], ay = n.factor_fields[1], az = n.factor_fields[2]](
                               const MotionEnv<T>& e) {
                    const auto in = inputs_of(e);
                    return algebra::SO3<T>{}.exp(Vec<T, 3>{ax(in), ay(in), az(in)});
                };
            structural_ = structural_ && value.is_structural();
        }
        return std::move(*this);
    }

    static bool factor_reads_time(const VecFieldOp<T>& n) {
        if (n.factor_fields.empty()) return true;
        for (const auto& g : n.factor_fields)
            if (g.reads_time()) return true;
        return false;
    }

    // A factor written as an expression can now read the point, and one
    // that does varies per vertex -- so a Scale by it is a deformation.
    // A closure factor cannot reach the point at all: its signatures take
    // an origin and a time.
    static bool factor_reads_point(const VecFieldOp<T>& n) {
        for (const auto& g : n.factor_fields)
            if (g.reads_point()) return true;
        return false;
    }

    // A *placement* is a motion that is affine in the point: it moves the
    // whole object without changing its shape, so N instances can share
    // one geometry and differ only by a transform. Anything else is a
    // deformation, and instances that deform differently have nothing to
    // share.
    //
    // The test is structural and cheap: exactly one path through the
    // expression reaches the Point, and along it the Point is either bare
    // or under Scale factors -- never under an Opaque that reads it, and
    // never on both sides of one operator. Everything else in the tree may
    // be as opaque as it likes, because it does not touch the point and so
    // is evaluated once per object rather than once per vertex.
    bool is_placement() const { return affine_in_point(ops_.size() - 1); }

    // The transform this placement is, at one moment: `p -> R*s*p + b`.
    //
    // Translation is the whole motion evaluated with the point at the
    // origin, and that definition needed no change when rotation arrived,
    // which is worth saying because the obvious worry is the opposite. A
    // translation introduced *below* a rotation on the path is itself
    // rotated, and evaluating at p = 0 already reports where the origin
    // ends up -- through every rotation on the way out. Only the linear
    // part had to learn anything new.
    //
    // Rotation and scale are the product of the Rotate and Scale factors
    // along the path to the Point. Order matters for the matrices and does
    // not for the scalars, and the two separate cleanly for exactly that
    // reason: R1*s1*R2*s2 == (R1*R2)*(s1*s2), because a scalar commutes
    // with everything. So the pair stays a pair rather than collapsing
    // into one general 3x3 -- and that is not a saving, it is the
    // contract: an orthonormal R and a uniform s are what let a ray test
    // transform into local space without rescaling `t` or fixing up a
    // normal. A general linear map would lose both.
    struct Placement {
        Vec<T, 3> translation{};
        Matrix<T, 3, 3> rotation = Matrix<T, 3, 3>::identity();
        T scale = T{1};
    };

    Placement placement_at(const MotionEnv<T>& env) const {
        assert(is_placement() && "placement_at: this motion is a deformation");
        MotionEnv<T> at_origin = env;
        at_origin.p = Vec<T, 3>{};
        auto [rotation, scale] = linear_on_path(ops_.size() - 1, env);
        return Placement{(*this)(at_origin), rotation, scale};
    }

    // "Is there a motion here" -- what `if (node.transform)` meant when
    // the slot was an erased function that could be empty. A VecField is
    // never empty: the default *is* the identity, and saying so
    // structurally is the improvement. So the question becomes whether it
    // is anything other than the identity, and it is answered by looking
    // at one op rather than by a null check.
    explicit operator bool() const { return !is_identity(); }

    std::size_t size() const { return ops_.size(); }
    const VecFieldOp<T>& op(std::size_t i) const { return ops_[i]; }

    // Both operands are consumed. A pool of move-only leaves cannot be
    // copied, so `c = a + b` leaving `a` and `b` usable is not available
    // here -- unlike the scalar Field, whose leaves are copyable. This is
    // the price of letting a motion hook own move-only state, and it is
    // stated rather than discovered: composition takes rvalues.
    friend VecField operator+(VecField x, VecField y) { x.append(VecOp::Add, y); return x; }
    friend VecField operator-(VecField x, VecField y) { x.append(VecOp::Sub, y); return x; }
    VecField& operator+=(VecField y) { append(VecOp::Add, y); return *this; }
    VecField& operator-=(VecField y) { append(VecOp::Sub, y); return *this; }

    bool topologically_ordered() const {
        for (std::size_t i = 0; i < ops_.size(); ++i) {
            if (!is_binary(ops_[i].op)) continue;
            if (ops_[i].a >= i || ops_[i].b >= i) return false;
        }
        return true;
    }

    // ── Content identity, as for Field ───────────────────────────
    //
    // An id names what the root computes: its op, its children, and for a
    // Scale, a Rotate or a Make the ids of the scalar fields it is made of.
    // A callable in place of an expression is identified as an opaque leaf
    // of a `Field` is (a serial, or its type when it is stateless).
    std::uint64_t content_id(std::size_t i) const {
        ids_sync();
        return ids_[i];
    }
    std::uint64_t content_id() const { return content_id(ops_.size() - 1); }

    // The exact description of the motion, appended to `out`; see
    // `Field::canonical_key`. False when some part has none.
    bool canonical_key(std::vector<std::uint64_t>& out) const {
        if constexpr (!detail::bit_comparable<T>) {
            return false;
        } else {
            constexpr std::uint32_t none = ~std::uint32_t{0};
            std::vector<std::uint64_t> words;
            std::vector<std::uint32_t> num(ops_.size(), none);
            std::map<std::vector<std::uint64_t>, std::uint32_t> seen;   // record -> number
            std::vector<std::pair<std::uint32_t, std::uint8_t>> stack;
            stack.emplace_back(static_cast<std::uint32_t>(ops_.size() - 1), 0);
            while (!stack.empty()) {
                const auto [i, stage] = stack.back();
                if (num[i] != none) { stack.pop_back(); continue; }
                const VecFieldOp<T>& n = ops_[i];
                const std::uint8_t kids = is_binary(n.op) ? 2 : is_unary(n.op) ? 1 : 0;
                if (stage < kids) {
                    ++stack.back().second;
                    const std::uint32_t child = stage == 0 ? n.a : n.b;
                    if (num[child] == none) stack.emplace_back(child, 0);
                    continue;
                }
                std::vector<std::uint64_t> rec{static_cast<std::uint64_t>(n.op)};
                if (kids > 0) rec.push_back(num[n.a]);
                if (kids > 1) rec.push_back(num[n.b]);
                switch (n.op) {
                    case VecOp::Const:
                        for (std::size_t j = 0; j < 3; ++j) rec.push_back(detail::scalar_bits(n.value[j]));
                        break;
                    case VecOp::Opaque:
                        if (n.serial == 0) return false;
                        rec.push_back(n.serial);
                        rec.push_back(n.reads_point);
                        break;
                    case VecOp::Scale:
                    case VecOp::Rotate:
                    case VecOp::Make:
                        rec.push_back(n.factor_fields.size());
                        if (n.factor_fields.empty()) {
                            if (n.serial == 0) return false;
                            rec.push_back(n.serial);
                        }
                        for (const auto& g : n.factor_fields)
                            if (!g.canonical_key(rec)) return false;
                        break;
                    default: break;
                }
                const auto [it, fresh] = seen.try_emplace(std::move(rec), static_cast<std::uint32_t>(seen.size()));
                if (fresh) words.insert(words.end(), it->first.begin(), it->first.end());
                num[i] = it->second;
                stack.pop_back();
            }
            out.push_back(words.size());
            out.insert(out.end(), words.begin(), words.end());
            return true;
        }
    }

private:
    std::vector<VecFieldOp<T>> ops_;
    bool structural_ = true;

    // `content_id` of ops_[0, ids_.size()); see Field.
    mutable std::vector<std::uint64_t> ids_;

    void ids_sync() const {
        ids_.reserve(ops_.size());
        for (std::size_t i = ids_.size(); i < ops_.size(); ++i) ids_.push_back(id_of(ops_[i]));
    }

    std::uint64_t id_of(const VecFieldOp<T>& n) const {
        std::uint64_t h = detail::id_mix(0xbb67ae8584caa73bull, static_cast<std::uint64_t>(n.op));
        if (is_binary(n.op) || is_unary(n.op)) h = detail::id_mix(h, ids_[n.a]);
        if (is_binary(n.op)) h = detail::id_mix(h, ids_[n.b]);
        switch (n.op) {
            case VecOp::Const:
                for (std::size_t j = 0; j < 3; ++j) h = detail::id_mix(h, detail::scalar_bits(n.value[j]));
                break;
            case VecOp::Opaque:
                h = detail::id_mix(detail::id_mix(h, n.serial), n.reads_point);
                break;
            case VecOp::Scale:
            case VecOp::Rotate:
            case VecOp::Make:
                h = detail::id_mix(h, n.factor_fields.size());
                if (n.factor_fields.empty()) h = detail::id_mix(h, n.serial);
                for (const auto& g : n.factor_fields) h = detail::id_mix(h, g.content_id());
                break;
            default: break;
        }
        return detail::id_finish(h);
    }

    // Affine in the point: the Point is reached along exactly one branch,
    // through Add/Sub/Scale only. An Opaque that reads the point fails
    // here even though it might in truth be affine -- we cannot ask a
    // closure what it does, which is the whole reason the structural form
    // exists.
    bool affine_in_point(std::size_t i) const {
        const auto& n = ops_[i];
        switch (n.op) {
            case VecOp::Point:  return true;
            case VecOp::Const:  return true;
            case VecOp::Opaque: return !n.reads_point;
            case VecOp::Make:   return !factor_reads_point(n);
            case VecOp::Scale:
            case VecOp::Rotate: return !factor_reads_point(n) && affine_in_point(n.a);
            case VecOp::Add:
            case VecOp::Sub:
                // Both sides affine, and at most one of them touching the
                // point: p + p would be affine arithmetically but is not a
                // rigid placement of one geometry.
                if (!affine_in_point(n.a) || !affine_in_point(n.b)) return false;
                return !(reads_point(n.a) && reads_point(n.b));
        }
        return false;
    }

    // The linear part of the placement, walked along the one path that
    // reaches the Point. Returns the pair rather than a single matrix so
    // that the orthonormal factor and the uniform factor stay
    // distinguishable at the far end -- see `Placement` for why that
    // distinction is the contract and not an optimization.
    //
    // A `Sub` whose point-bearing side is the right one contributes -1 to
    // the *scale*, not to the rotation: a negated uniform scale is a
    // reflection and has no place in SO(3), while as a scale it is the
    // behaviour that was already there and already correct -- a ray test
    // dividing origin and direction by the same negative number still
    // describes the same points.
    struct Linear {
        Matrix<T, 3, 3> rotation = Matrix<T, 3, 3>::identity();
        T scale = T{1};
    };

    Linear linear_on_path(std::size_t i, const MotionEnv<T>& env) const {
        const auto& n = ops_[i];
        switch (n.op) {
            case VecOp::Point:  return Linear{};
            case VecOp::Scale: {
                auto below = linear_on_path(n.a, env);
                below.scale *= n.scale_fn(env);
                return below;
            }
            case VecOp::Rotate: {
                auto below = linear_on_path(n.a, env);
                below.rotation = n.rot_fn(env) * below.rotation;
                return below;
            }
            case VecOp::Add:
            case VecOp::Sub: {
                if (reads_point(n.a)) return linear_on_path(n.a, env);
                if (reads_point(n.b)) {
                    auto below = linear_on_path(n.b, env);
                    if (n.op == VecOp::Sub) below.scale = -below.scale;
                    return below;
                }
                // The point does not appear: the shape collapses.
                return Linear{Matrix<T, 3, 3>::identity(), T{0}};
            }
            default: return Linear{Matrix<T, 3, 3>::identity(), T{0}};
        }
    }

    void push(VecOp o) {
        VecFieldOp<T> n{};
        n.op = o;
        ops_.push_back(std::move(n));
    }

    template<typename F, typename Fn>
    static VecField make_opaque(Fn fn, std::size_t payload, std::type_index type, bool stateless) {
        VecField f;
        f.ops_.clear();
        VecFieldOp<T> n{};
        n.op = VecOp::Opaque;
        n.type = type;
        n.payload = payload;
        n.stateless = stateless;
        n.serial = detail::opaque_identity(type, stateless);
        n.fn = std::move(fn);
        f.ops_.push_back(std::move(n));
        f.structural_ = false;
        return f;
    }

    template<typename F>
    static VecField make_opaque(F fn) {
        return make_opaque<F>(std::move(fn), sizeof(F),
                              std::type_index(typeid(F)), std::is_empty_v<F>);
    }

    Vec<T, 3> eval_into(Vec<T, 3>* s, const MotionEnv<T>& env) const {
        for (std::size_t i = 0; i < ops_.size(); ++i) {
            const auto& n = ops_[i];
            switch (n.op) {
                case VecOp::Point:  s[i] = env.p; break;
                case VecOp::Const:  s[i] = n.value; break;
                case VecOp::Add:    s[i] = Vec<T, 3>{s[n.a] + s[n.b]}; break;
                case VecOp::Sub:    s[i] = Vec<T, 3>{s[n.a] - s[n.b]}; break;
                case VecOp::Scale:  s[i] = Vec<T, 3>{s[n.a] * n.scale_fn(env)}; break;
                case VecOp::Rotate: s[i] = Vec<T, 3>{n.rot_fn(env) * s[n.a]}; break;
                case VecOp::Make: {
                    const auto in = inputs_of(env);
                    s[i] = Vec<T, 3>{n.factor_fields[0](in), n.factor_fields[1](in),
                                     n.factor_fields[2](in)};
                    break;
                }
                case VecOp::Opaque: s[i] = n.fn(env); break;
            }
        }
        return s[ops_.size() - 1];
    }

    // Same rule and the same reason as Field::append -- see there for why
    // reserving exactly what is needed on every append is quadratic.
    void append(VecOp o, VecField& y) {
        const auto shift  = static_cast<std::uint32_t>(ops_.size());
        const auto x_root = shift - 1;
        const std::size_t need = ops_.size() + y.ops_.size() + 1;
        if (need > ops_.capacity())
            ops_.reserve(std::max(need, ops_.capacity() * 2));

        for (auto& n : y.ops_) {
            VecFieldOp<T> c = std::move(n);
            if (is_binary(c.op) || is_unary(c.op)) {
                c.a += shift;
                if (is_binary(c.op)) c.b += shift;
            }
            assert((!(is_binary(c.op) || is_unary(c.op)) ||
                    (c.a < ops_.size() && (!is_binary(c.op) || c.b < ops_.size()))) &&
                   "VecField: a child must precede its parent");
            ops_.push_back(std::move(c));
        }

        VecFieldOp<T> parent{};
        parent.op = o;
        parent.a  = x_root;
        parent.b  = static_cast<std::uint32_t>(ops_.size() - 1);
        assert(parent.a < ops_.size() && parent.b < ops_.size() &&
               "VecField: a child must precede its parent");
        ops_.push_back(std::move(parent));

        structural_ = structural_ && y.structural_;
    }
};

// A point field counts into the same report. Before this existed, a
// motion slot could not be classified at all -- std::move_only_function
// has no target_type() -- so a report covering only thicknesses would say
// "unknown = 0" while every motion in the scene sat in a slot it could
// not see. An honest zero and an invisible population are exactly the two
// states a single number cannot distinguish.
// The motion counterpart of `same_value(Field, Field)`: equal ids, then
// equal descriptions.
template<Scalar T>
bool same_value(const VecField<T>& a, const VecField<T>& b) {
    if (a.content_id() != b.content_id()) return false;
    std::vector<std::uint64_t> ka, kb;
    return a.canonical_key(ka) && b.canonical_key(kb) && ka == kb;
}

template<Scalar T>
void accumulate(FieldStats& stats, const VecField<T>& f,
                std::vector<std::type_index>& seen) {
    ++stats.fields;
    if (f.is_structural()) ++stats.structural_fields;
    else                   ++stats.opaque_fields;

    for (std::size_t i = 0; i < f.size(); ++i) {
        const auto& n = f.op(i);
        // A Scale's or a Rotate's factor is a closure too. Counting only
        // `Opaque` was the blind spot that let a field with a lambda in
        // it report as structural.
        const bool factor = (n.op == VecOp::Scale  && n.scale_fn) ||
                            (n.op == VecOp::Rotate && n.rot_fn) ||
                            n.op == VecOp::Make;

        // A factor with an expression behind it is not a leaf, and the
        // closure holding it is a wrapper rather than a subject. Report
        // what the expression itself contains -- usually nothing, which is
        // the entire point of writing it as an expression, but not always:
        // any (u, v) callable converts to a Field, so an opaque leaf can
        // still arrive this way and must still be counted.
        if (factor && !n.factor_fields.empty()) {
            for (const auto& g : n.factor_fields) accumulate_leaves(stats, g, seen);
            continue;
        }

        if (n.op != VecOp::Opaque && !factor) continue;
        ++stats.opaque_leaves;
        if (n.type == std::type_index(typeid(void))) { ++stats.unknown_leaves; continue; }
        ++stats.recognized_leaves;
        stats.payload_bytes += n.payload;
        if (std::find(seen.begin(), seen.end(), n.type) == seen.end())
            seen.push_back(n.type);
    }
    stats.distinct_types = seen.size();
}

} // namespace spatium::io::build
