# API reference

Every public declaration lives in namespace `covarray`. Functions that can
fail return `std::expected<T, covarray::Error>` rather than throwing
([ADR-003](adr/0003-errors-as-values.md)).

## Covering arrays and specs

```{doxygenclass} covarray::CoveringArray
```

```{doxygenclass} covarray::Spec
```

```{doxygenstruct} covarray::ParsedCoveringArray
```

## Verification

```{doxygenfile} verify.hpp
```

```{doxygenfile} verify_report.hpp
```

## File formats

```{doxygenfile} text_format.hpp
```

```{doxygenfile} csv_format.hpp
```

```{doxygenfile} json_format.hpp
```

```{doxygenfile} binary_format.hpp
```

## Errors

```{doxygenfile} error.hpp
```

## Combinatorics

```{doxygenfile} combinatorics.hpp
```

## Threads

```{doxygenclass} covarray::ThreadPool
```

```{doxygentypedef} covarray::Task
```

## Logging

```{doxygenfile} log.hpp
```

```{doxygenclass} covarray::SpdlogSink
```

## Version

```{doxygenfile} covarray.hpp
```
