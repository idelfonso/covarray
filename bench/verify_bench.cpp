// Verification benchmarks on fixed instances.
//
// Every instance is covering, which is the worst case for the fail-fast
// verifiers (no early exit across t-subsets: every one must be checked)
// and the common case in practice (most arrays people verify are meant to
// be covering). Each instance is benchmarked with:
//
// - `verify_fast` and `verify_index`, sequential;
// - `verify_fast_parallel` and `verify_index_parallel` with the automatic
//   thread count (`threads:auto`), and at 1, 2, 4, ... threads up to
//   `std::thread::hardware_concurrency()` (thread scaling);
// - each per-subset kernel forced (`-rows`, `-bitsets`, `-bitsets-scalar`),
//   on one thread and on every hardware thread.
//
// Wall-clock time (`UseRealTime`) is what's reported, since the parallel
// verifiers' work happens on pool threads the main thread's CPU time
// wouldn't see. `subsets/s` is t-subsets checked per second.
//
// Run from the `bench` preset; see bench/README.md.

#include "covarray/combinatorics.hpp"
#include "covarray/covering_array.hpp"
#include "covarray/detail/verify_kernel.hpp"
#include "covarray/spec.hpp"
#include "covarray/text_format.hpp"
#include "covarray/verify.hpp"

#include <benchmark/benchmark.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using covarray::CoveringArray;
using covarray::Spec;

struct Instance {
    std::string name;
    CoveringArray array;
    Spec spec;
};

[[nodiscard]] auto load_ipogf(const std::string& stem) -> std::optional<Instance> {
    const auto path = std::format("{}/{}.txt", COVARRAY_BENCH_DATA_DIR, stem);
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::fprintf(stderr, "covarray_bench: cannot read %s\n", path.c_str());
        return std::nullopt;
    }
    const std::string text(
        (std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>()
    );
    auto parsed = covarray::read_text_format(text);
    if (!parsed.has_value()) {
        std::fprintf(
            stderr, "covarray_bench: cannot parse %s: %s\n", path.c_str(),
            parsed.error().message.c_str()
        );
        return std::nullopt;
    }
    return Instance{
        .name = stem, .array = std::move(parsed->array), .spec = std::move(parsed->spec)
    };
}

// Uniformly random rows, from a fixed seed, so it's the same array on
// every run. Draws use `rng() % v` rather than
// `std::uniform_int_distribution`, whose output isn't specified by the
// standard and differs between standard libraries; mt19937_64's is. `rows`
// is chosen so that every tuple is covered (checked in `main`).
[[nodiscard]] auto make_random(unsigned t, std::uint8_t v, std::size_t columns, std::size_t rows)
    -> Instance {
    std::mt19937_64 rng(20261222);
    CoveringArray array(rows, columns);
    for (std::size_t r = 0; r < rows; ++r) {
        for (std::size_t c = 0; c < columns; ++c) {
            array[r, c] = static_cast<std::uint8_t>(rng() % v);
        }
    }
    auto spec = Spec::create(t, std::vector<std::uint8_t>(columns, v));
    return Instance{
        .name = std::format("random_t{}_v{}_k{}_N{}", t, v, columns, rows),
        .array = std::move(array),
        .spec = std::move(*spec),
    };
}

// The orthogonal array OA(p^t; t, k, p) for a prime p and k <= p: one row
// per polynomial of degree < t over GF(p) (its coefficients), one column
// per evaluation point. Any t columns form an invertible Vandermonde
// system, so every t-tuple appears in exactly one row: the fewest rows
// possible, and the hardest case for the bitset kernel, whose per-tuple
// search for a covering row then scans half the row bitsets on average.
[[nodiscard]] auto make_orthogonal_array(unsigned t, std::uint8_t p, std::size_t columns)
    -> Instance {
    std::size_t rows = 1;
    for (unsigned i = 0; i < t; ++i) {
        rows *= p;
    }
    CoveringArray array(rows, columns);
    for (std::size_t r = 0; r < rows; ++r) {
        for (std::size_t x = 0; x < columns; ++x) {
            // Horner's rule on the base-p digits of r, most significant first.
            std::size_t value = 0;
            std::size_t digits = r;
            std::size_t divisor = rows / p;
            for (unsigned i = 0; i < t; ++i) {
                value = ((value * x) + (digits / divisor)) % p;
                digits %= divisor;
                divisor = std::max<std::size_t>(divisor / p, 1);
            }
            array[r, x] = static_cast<std::uint8_t>(value);
        }
    }
    auto spec = Spec::create(t, std::vector<std::uint8_t>(columns, p));
    return Instance{
        .name = std::format("oa_t{}_v{}_k{}_N{}", t, p, columns, rows),
        .array = std::move(array),
        .spec = std::move(*spec),
    };
}

[[nodiscard]] auto subset_count(const Instance& instance) -> std::uint64_t {
    return covarray::binomial(instance.array.columns(), instance.spec.strength());
}

[[nodiscard]] auto thread_counts() -> std::vector<unsigned> {
    const unsigned hardware = std::max(1U, std::thread::hardware_concurrency());
    std::vector<unsigned> counts;
    for (unsigned threads = 1; threads < hardware; threads *= 2) {
        counts.push_back(threads);
    }
    counts.push_back(hardware);
    return counts;
}

template <typename Verify>
auto register_verifier(const std::string& name, const Instance& instance, Verify verify)
    -> benchmark::Benchmark* {
    return benchmark::RegisterBenchmark(
               name,
               [&instance, verify](benchmark::State& state) {
                   for (auto _ : state) {
                       auto result = verify(instance);
                       benchmark::DoNotOptimize(result);
                   }
                   state.counters["subsets/s"] = benchmark::Counter(
                       static_cast<double>(subset_count(instance)),
                       benchmark::Counter::kIsIterationInvariantRate
                   );
               }
    )
        ->Unit(benchmark::kMillisecond)
        ->UseRealTime();
}

auto register_instance(const Instance& instance) -> void {
    const auto& name = instance.name;
    register_verifier(std::format("fast/{}/sequential", name), instance, [](const Instance& i) {
        return covarray::verify_fast(i.array, i.spec).value();
    });
    register_verifier(std::format("index/{}/sequential", name), instance, [](const Instance& i) {
        return covarray::verify_index(i.array, i.spec).value();
    });
    // `threads == 0`: the automatic choice, which uses fewer threads (or
    // none) when the array is too small for all of them to pay off.
    register_verifier(std::format("fast/{}/threads:auto", name), instance, [](const Instance& i) {
        return covarray::verify_fast_parallel(i.array, i.spec, 0).value();
    });
    register_verifier(std::format("index/{}/threads:auto", name), instance, [](const Instance& i) {
        return covarray::verify_index_parallel(i.array, i.spec, 0).value();
    });
    // Each kernel forced, sequential and on every hardware thread, to
    // compare them on the same instance (`fast/` and `index/` above use
    // the automatic per-subset choice).
    const unsigned hardware = std::max(1U, std::thread::hardware_concurrency());
    for (const auto& [label, kernel] :
         {std::pair{"rows", covarray::detail::SubsetKernel::rows},
          std::pair{"bitsets", covarray::detail::SubsetKernel::bitsets},
          std::pair{"bitsets-scalar", covarray::detail::SubsetKernel::bitsets_scalar}}) {
        for (const auto threads : {1U, hardware}) {
            register_verifier(
                std::format("fast-{}/{}/threads:{}", label, name, threads), instance,
                [threads, kernel](const Instance& i) {
                    return covarray::detail::verify_fast_with(i.array, i.spec, threads, kernel)
                        .value();
                }
            );
            register_verifier(
                std::format("index-{}/{}/threads:{}", label, name, threads), instance,
                [threads, kernel](const Instance& i) {
                    return covarray::detail::verify_index_with(i.array, i.spec, threads, kernel)
                        .value();
                }
            );
        }
    }
    for (const auto threads : thread_counts()) {
        register_verifier(
            std::format("fast/{}/threads:{}", name, threads), instance,
            [threads](const Instance& i) {
                return covarray::verify_fast_parallel(i.array, i.spec, threads).value();
            }
        );
        register_verifier(
            std::format("index/{}/threads:{}", name, threads), instance,
            [threads](const Instance& i) {
                return covarray::verify_index_parallel(i.array, i.spec, threads).value();
            }
        );
    }
}

} // namespace

auto main(int argc, char** argv) -> int {
    // The first three have the most t-subsets (0.9M to 5.5M); the other two
    // IPOG-F arrays exercise exactly one full 64-bit word of tuples (2^6),
    // and v=3.
    std::vector<Instance> instances;
    for (const auto* stem :
         {"t4_v2_k70_N111", "t3_v2_k226_N55", "t5_v2_k60_N277", "t6_v2_k15_N276",
          "t3_v3_k23_N95"}) {
        auto instance = load_ipogf(stem);
        if (!instance.has_value()) {
            return 1;
        }
        instances.push_back(std::move(*instance));
    }
    // v=3, t=4: 81 tuples per subset (more than one 64-bit word), which
    // none of the IPOG-F files provides.
    instances.push_back(make_random(4, 3, 24, 1500));
    // Many tuples per subset with few copies of each: where the row
    // kernel should beat the bitset kernel (the automatic choice's other
    // side).
    instances.push_back(make_random(3, 6, 20, 4000));
    instances.push_back(make_random(2, 16, 40, 5000));
    // Every tuple exactly once (see `make_orthogonal_array`).
    instances.push_back(make_orthogonal_array(3, 7, 7));
    instances.push_back(make_orthogonal_array(3, 13, 13));
    instances.push_back(make_orthogonal_array(3, 23, 23));
    instances.push_back(make_orthogonal_array(2, 61, 61));

    // Fail loudly rather than benchmark the wrong thing: the suite's
    // numbers only mean "cost of verifying a covering array" if they are.
    for (const auto& instance : instances) {
        if (!covarray::verify_fast_parallel(instance.array, instance.spec).value().is_covering()) {
            std::fprintf(stderr, "covarray_bench: %s is not covering\n", instance.name.c_str());
            return 1;
        }
    }

    benchmark::AddCustomContext(
        "hardware_concurrency", std::to_string(std::thread::hardware_concurrency())
    );
    // `instances` outlives every benchmark: they run inside
    // `RunSpecifiedBenchmarks`, below, and capture by reference.
    for (const auto& instance : instances) {
        register_instance(instance);
    }

    benchmark::Initialize(&argc, argv);
    if (benchmark::ReportUnrecognizedArguments(argc, argv)) {
        return 1;
    }
    benchmark::RunSpecifiedBenchmarks();
    benchmark::Shutdown();
    return 0;
}
