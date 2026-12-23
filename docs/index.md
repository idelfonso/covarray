# covarray

A C++23 library and command-line tool for checking covering arrays: for
an array of N rows and k columns, whether every t columns, crossed with
every value tuple their levels allow, are covered by some row.

```{toctree}
:maxdepth: 2
:caption: Using covarray

quickstart
api
```

```{toctree}
:maxdepth: 1
:caption: Design

design/core-types
design/ca-file-format
design/ca-binary-format
design/logging
performance
```

```{toctree}
:maxdepth: 1
:caption: Decisions

adr/0001-monorepo
adr/0002-toolchain-and-dependency-policy
adr/0003-errors-as-values
```
