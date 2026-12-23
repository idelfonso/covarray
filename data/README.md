# data

Sample covering arrays used as fixtures for exercising the CLI and verifier
against real-world files.

## ipogf

Thirty-six covering arrays downloaded from NIST's public IPOG-F results
repository (https://math.nist.gov/coveringarrays/ipof/ipof-results.html),
with 3 to 2,000 columns and 4 to 809 rows, across several strengths
(t=2..6) and alphabet sizes (v=2..4). Files are named
`t<t>_v<v>_k<k>_N<N>.txt`.

Six of them are the largest array NIST lists for each strength t=2..6
with v=2, and for t=2 with v=3 (the last row of each
`tables/table.<t>.<v>.html`, downloaded as
`cas/t=<t>/v=<v>/ca.<t>.<v>^<k>.txt.zip`):

| File | t-subsets | `verify` time |
| --- | ---: | ---: |
| `t2_v2_k2000_N21.txt` | 1,999,000 | 0.011 s |
| `t3_v2_k2000_N80.txt` | 1,331,334,000 | 3.9 s |
| `t4_v2_k909_N226.txt` | 28,260,118,251 | 112 s |
| `t5_v2_k191_N412.txt` | 2,009,402,703 | 12.3 s |
| `t6_v2_k86_N809.txt` | 470,155,077 | 5.8 s |
| `t2_v3_k2000_N46.txt` | 1,999,000 | 0.013 s |

The largest v=3 arrays for t=3..6 (690 KB to 1.2 MB each) are left out:
they exceed the repository's 500 KB file-size limit (the
`check-added-large-files` pre-commit hook). They can be downloaded from
the same tables.

They're meant for timing the verifiers on realistically large inputs.
All six are covering. The times are for `covarray verify <file>` (the
default fast check, on every hardware thread, including reading the
file), measured once on an AMD Ryzen 9 6900HX (8 cores, 16 threads)
under WSL2. The bench/ suite doesn't load these files, so that a full
benchmark run stays short.

The only changes from NIST's own files are the first line, rewritten from
NIST's own row-count-only header to this project's `N k <level-spec> t`
parameter line (see `docs/design/ca-file-format.md`) so these files load
directly via `read_covering_array_file`, and trailing spaces at the ends
of lines, which were removed. The data values themselves, including
NIST's `-` wildcard cells, are untouched.

## colbourn_tables

Best-known upper bounds on covering array sizes, taken from Charles
Colbourn's covering array tables, retrieved through the Wayback Machine
snapshot of 2020-11-27 (`20201127133425`). Each file's second line gives
the table page it came from, in the form
`http://www.public.asu.edu/~ccolbou/src/tabby/<t>-<v>-ca.html`.
There is one file per strength and order, `ca_t<t>_v<v>.txt`, for strengths
t=2..6 and orders v=2..25: 120 files in all.

These are tables of sizes, not covering arrays, so they cannot be loaded with
`read_covering_array_file`. Each file starts with two `#` comment lines (the
table's title and its source URL), followed by a tab-separated header and
data rows:

```
k	N	source
4	9	orthogonal array
5	11	Derive from strength 3
7	12	simulated annealing (Cohen)
```

Each row says that a CA(N; t, k, v) is known, where `k` is the largest number
of columns reached with `N` rows, and `source` names the construction that
achieves it. So `N` is an upper bound on CAN(t, k', v) for every k' up to
that row's `k`. Rows are sorted by increasing `k` (and `N`), and run up to
k=20000 for t=2 and k=10000 for the other strengths.
