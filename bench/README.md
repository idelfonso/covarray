# bench

Google Benchmark suite for the verifiers (`verify_bench.cpp`).

## Running

The suite has its own preset, which turns on vcpkg's `bench` manifest
feature (the only thing that installs Google Benchmark) and builds just
the library and this directory, in Release:

```bash
cmake --preset bench
cmake --build --preset bench
build/bench/bench/covarray_bench
```

Useful flags:

```bash
build/bench/bench/covarray_bench --benchmark_filter='fast/t5'           # one verifier, one instance
build/bench/bench/covarray_bench --benchmark_repetitions=5              # mean/median/stddev
build/bench/bench/covarray_bench --benchmark_out=bench/results/NAME.json --benchmark_out_format=json
```

A full run takes a few minutes on the machine below.

## What it measures

Twelve fixed instances, all covering (the worst case for the fail-fast
verifiers, since no t-subset can be skipped, and the common case in
practice):

| Instance | t-subsets | Tuples per subset |
| --- | --- | --- |
| `t4_v2_k70_N111` (IPOG-F) | 916,895 | 16 |
| `t3_v2_k226_N55` (IPOG-F) | 1,898,400 | 8 |
| `t5_v2_k60_N277` (IPOG-F) | 5,461,512 | 32 |
| `t6_v2_k15_N276` (IPOG-F) | 5,005 | 64 (one full word) |
| `t3_v3_k23_N95` (IPOG-F) | 1,771 | 27 |
| `random_t4_v3_k24_N1500` (fixed seed) | 10,626 | 81 (more than one word) |
| `random_t3_v6_k20_N4000` (fixed seed) | 1,140 | 216 |
| `random_t2_v16_k40_N5000` (fixed seed) | 780 | 256 |
| `oa_t3_v7_k7_N343` (orthogonal array) | 35 | 343 |
| `oa_t3_v13_k13_N2197` (orthogonal array) | 286 | 2,197 |
| `oa_t3_v23_k23_N12167` (orthogonal array) | 1,771 | 12,167 |
| `oa_t2_v61_k61_N3721` (orthogonal array) | 1,830 | 3,721 |

The random instances have many rows per tuple; the orthogonal arrays
have exactly one row per tuple, the fewest possible. Those two shapes are
the two sides of the per-subset kernel choice (see "Kernels" below).

Each instance runs `verify_fast` and `verify_index` sequentially, and
`verify_fast_parallel`/`verify_index_parallel` with the automatic thread
count (`threads:auto`) and at 1, 2, 4, ... threads up to the hardware
thread count, all with the automatic kernel choice. `fast-rows/`,
`fast-bitsets/`, `index-rows/` and `index-bitsets/` force one kernel
(through `covarray/detail/verify_kernel.hpp`), on one thread and on every
hardware thread; `fast-bitsets-scalar/` and `index-bitsets-scalar/` are the
bitset kernel without AVX2 (added after the results below were recorded). Times are wall clock; `subsets/s` is t-subsets checked
per second.

## Results

JSON from full runs, each with Google Benchmark's machine context:

- `results/verify-baseline.json`: the first parallel verifier.
- `results/verify-scratch-buffers.json`: after making the per-subset
  kernels allocation-free (per-worker scratch buffers, a single-register
  bitset for subsets with at most 64 tuples, precomputed rank weights).
- `results/verify-first-found.json`: after `verify_fast_parallel` started
  stopping every worker at the first failure any of them finds (instead of
  keeping the lowest-ranked one), and `threads == 0` started using fewer
  threads for small arrays. Every instance here is covering, so the first
  change can't show up in these numbers: it only saves work on
  non-covering arrays. The large instances came out 5-10% slower than
  in the previous file, but `index`, whose code didn't change, slowed down
  by the same amount, so that's the machine drifting between runs (WSL2),
  not the change. Compare files recorded in the same session.
- `results/verify-bitsets.json`: after adding the bitset kernel and the
  per-subset choice between it and the row kernel (see "Kernels"), and
  the instances from `random_t3_v6_k20_N4000` on.

All four were recorded on an AMD Ryzen 9 6900HX (8 cores, 16 threads) in the
dev container under WSL2. Selected numbers (ms):

| Benchmark | Baseline | Scratch buffers | Speedup |
| --- | ---: | ---: | ---: |
| `fast/t5_v2_k60_N277/sequential` | 5337 | 2097 | 2.55x |
| `fast/t5_v2_k60_N277/threads:16` | 625 | 290 | 2.15x |
| `index/t5_v2_k60_N277/sequential` | 10227 | 4621 | 2.21x |
| `index/t5_v2_k60_N277/threads:16` | 1306 | 685 | 1.91x |
| `fast/t3_v2_k226_N55/sequential` | 309 | 111 | 2.79x |
| `fast/t3_v2_k226_N55/threads:16` | 40 | 17 | 2.27x |
| `fast/random_t4_v3_k24_N1500/sequential` | 29 | 20 | 1.43x |

Thread scaling for `fast/t5_v2_k60_N277` after the scratch-buffer change
is 2097 ms (sequential), 1076 (2 threads), 641 (4), 375 (8) and 290 (16):
near-linear up to the 8 physical cores, then about 1.3x more from the
second hardware thread per core. On the smallest instances (a few
thousand subsets, ~1 ms of work) 16 threads is slower than 4, because
starting the pool for each call costs more than the work saved. That's
what `threads:auto` addresses: on `t3_v3_k23_N95`, `fast` takes 0.28 ms
(it runs sequentially) against 1.58 ms on 16 threads, and on
`t6_v2_k15_N276` 1.31 ms against 1.64 ms, while the large instances still
get every thread.

## Kernels

Each t-subset is checked by one of two kernels (`verify_index` in
`include/covarray/verify.hpp` describes both): a row scan, costing about
N*t per subset, or per-(column, value) row bitsets, costing about one
short bitset test per tuple, with the ANDs over a subset's first t-1
columns reused across consecutive subsets. Measured in
`results/verify-bitsets.json` (ms, row kernel forced vs. the automatic
choice, which uses bitsets on all of these):

| Benchmark | Rows only | Automatic | Speedup |
| --- | ---: | ---: | ---: |
| `fast/t5_v2_k60_N277/sequential` | 2119 | 275 | 7.70x |
| `fast/t5_v2_k60_N277/threads:16` | 318 | 57 | 5.55x |
| `index/t5_v2_k60_N277/sequential` | 5015 | 325 | 15.4x |
| `index/t5_v2_k60_N277/threads:16` | 779 | 62 | 12.6x |
| `fast/t3_v2_k226_N55/threads:16` | 19 | 8.9 | 2.13x |
| `fast/random_t4_v3_k24_N1500/sequential` | 20.5 | 1.65 | 12.4x |

("Rows only" is `verify-first-found.json`, which had only the row
kernel; the forced `fast-rows/` entries in `verify-bitsets.json` agree
with it to within a few percent.)

The bitsets lose when each tuple appears in only a few rows, because a
tuple's test then scans far down the bitsets for its covering row. On
the orthogonal arrays (one row per tuple), forcing bitsets on one
thread costs 521 ms against 97 ms for rows at t=3, v=23, and 48 ms
against 27 ms at t=2, v=61; at t=3, v=7 bitsets still win (0.020 ms vs
0.054). The automatic choice (`bitsets_are_cheaper` in `src/verify.cpp`)
estimates both costs from the tuple count, the row count and t, and
picks the faster kernel on every instance in the suite.
