# Performance

Where the verifier's time goes, how to measure it, and what changed because
of it. Benchmark numbers for every instance and thread count live in
[bench/README.md](https://github.com/idelfonso/covarray/blob/main/bench/README.md); this page is about profiles.

All numbers here were recorded on an AMD Ryzen 9 6900HX (8 cores, 16
threads) in the dev container under WSL2. Absolute times drift by up to
~10% between sessions on this machine, so every comparison below was run
in one session, old and new binaries alternating.

## How to profile

Build with the `profile` preset (Release optimizations plus debug info and
frame pointers, so `perf` can walk the stacks):

```sh
cmake --preset profile
cmake --build --preset profile
```

Then record and render a flame graph with `scripts/flamegraph.sh`, which
needs [Brendan Gregg's FlameGraph scripts](https://github.com/brendangregg/FlameGraph)
checked out somewhere and `FLAMEGRAPH_DIR` pointing at them:

```sh
git clone https://github.com/brendangregg/FlameGraph ~/FlameGraph
FLAMEGRAPH_DIR=~/FlameGraph scripts/flamegraph.sh verify.svg -- \
    build/profile/apps/cli/covarray verify data/ipogf/t3_v2_k2000_N80.txt
```

The script records user-space cycles only (`perf record -e cycles:u
--call-graph fp --user-callchains`). That works with the default
`kernel.perf_event_paranoid = 2`, so it needs no root, and it works under
WSL2, which exposes the hardware cycle counter. Plain `perf record -g` fails
there: asking for kernel call chains needs a lower paranoid level.

For a per-instruction view of one hot function:

```sh
perf report -i perf.data --no-children --sort symbol
perf annotate -i perf.data --stdio -s '<symbol from perf report>'
```

## First profile: the bitset kernel's per-combination overhead

Workload: `covarray verify data/ipogf/t3_v2_k2000_N80.txt`, the default fast
check on all 16 threads: 1,331,334,000 t-combinations of 8 tuples each, all
covered, so every combination is checked. About 4.1 s, 133,000 samples.

![Flame graph before](images/flamegraph-verify-before.svg)

([Open the SVG](images/flamegraph-verify-before.svg) for the interactive
version: hover for percentages, click to zoom.)

Self time by function:

| Function | Self time |
| --- | ---: |
| `check_subset_fast` (kernel choice and the scan's call inlined into it) | 34.5% |
| `scan_bitset_tuples_avx2` (the bitset test itself) | 27.6% |
| `prepare_subset` | 20.1% |
| `update_prefix_tables` | 9.0% |
| worker loop (`next_combination` inlined) | 8.7% |

So only about a quarter of the time went to the actual work, testing tuples
against the cached prefix ANDs. `perf annotate` showed three avoidable
costs, all paid once per t-combination:

1. **The kernel choice divided on every combination.** `bitsets_are_cheaper`
   does two 64-bit divisions (about 16% of all samples sat on the
   instruction after the first `div`), although its answer depends only on
   the tuple count, which never changes in a uniform-level array.
2. **Calling the AVX2 scan stalled on store-to-load forwarding.** The scan
   has the AVX2 target attribute, so it can't be inlined into its caller,
   and it took the missing-tuple callback by value: the caller built the
   callback's captures on the stack with two 8-byte stores, then copied
   them with one 16-byte load. A load that spans two pending stores can't
   be forwarded from them and waits for them to reach the cache; about a
   third of `check_subset_fast`'s samples landed right after that load.
3. **`prepare_subset` reloaded vector pointers, and did unneeded work.** It
   wrote `uint8_t` levels through a `std::vector`; since a `uint8_t` store
   may alias anything, the compiler reloaded the vectors' data pointers on
   every iteration. It also computed the row kernel's place-value weights,
   which the bitset kernel never reads.

## Fixes

- The automatic kernel choice is cached per worker, keyed by tuple count:
  the divisions run once per distinct count instead of once per
  combination.
- The scan takes plain arguments that all fit in registers (bitsets, last
  column, scratch, t, a first-only flag, an output vector) and appends
  missing tuple indices to a reused vector, instead of calling a callback.
- `prepare_levels` fills only the levels and the tuple count, through local
  pointers; `prepare_weights` runs only on the row kernel's path.

![Flame graph after](images/flamegraph-verify-after.svg)

| Function | Self time after |
| --- | ---: |
| `scan_bitset_tuples_avx2` | 43.7% |
| `KernelContext::scan_bitsets` (`update_prefix_tables` inlined) | 25.3% |
| `prepare_levels` | 10.8% |
| worker loop | 10.3% |
| `check_subset_fast` | 10.0% |

The real work is now the largest share, and what's left is spread over
small costs with no single hotspot. Measured with `hyperfine`, old and new
`profile` builds alternating:

| Workload | Before | After | Speedup |
| --- | ---: | ---: | ---: |
| `t3_v2_k2000_N80`, fast, 16 threads | 4.12 s ± 0.06 | 3.88 s ± 0.06 | 1.06x |
| `t5_v2_k60_N277`, fast, 1 thread | 253.8 ms ± 2.7 | 224.2 ms ± 3.4 | 1.13x |
| `t3_v2_k226_N55`, index, 1 thread | 48.3 ms ± 1.4 | 37.1 ms ± 0.4 | 1.30x |

The gain is smaller on 16 threads than on one: with every hardware thread
busy, the cores' shared resources (the second hardware thread on each
core, memory bandwidth) cap how much a cheaper per-combination path saves.

## Next

The remaining overhead is per t-combination: stepping to the next
combination, filling its levels, checking the cached prefix tables and
dispatching to the scan. In lexicographic order, consecutive combinations
usually differ only in their last column (about 1,000 in a row for t=3,
k=2000), so a kernel that loops over the last column itself, for a fixed
prefix, would pay those costs once per prefix instead of once per
combination.
