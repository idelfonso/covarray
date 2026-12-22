# Logging

covarray is a library first, so its logging follows one rule: it never
forces a logging backend, or any output at all, on the program using it.

## Interface

`include/covarray/log.hpp`:

- `LogLevel`: `trace`, `debug`, `info`, `warn`, `error`, plus `off` as a
  threshold only.
- `LogRecord`: level, category (the subsystem, e.g. `verify`), message, and
  the call site's `std::source_location`. Its views live only for the
  duration of `LogSink::write`.
- `LogSink`: one virtual `write(const LogRecord&)`. It must be thread-safe,
  since the parallel verifiers log from worker threads, and should not
  throw.
- `set_log_sink(sink, level)` installs the process-wide sink;
  `set_log_level` changes its threshold; `nullptr` turns logging off.
- `log_trace` ... `log_error(category, format, args...)` format with
  `std::format`, checked at compile time, and capture the caller's
  `source_location` through the format-string argument, so call sites
  need no macros.

## Cost when off

- **No sink (the default):** a log call is one relaxed atomic load and a
  compare. The message is never formatted, and no lock is taken.
- **Below the level:** the same, against the sink's level.
- **Below the compile-time minimum** (`COVARRAY_LOG_MIN_LEVEL`, default
  `trace`): the call compiles to nothing. The value is generated into
  `covarray/log_config.hpp` rather than passed as a compile definition, so
  the library and every program built against that build of it agree.

Enabled records format their message, take a mutex only long enough to copy
the sink's `shared_ptr`, and call `write` outside the lock. A sink replaced
while another thread is writing stays alive until that write finishes.

Library code logs outside hot loops only. The verifiers log, at `debug`,
each verification's plan (size, thread count, chunk count, kernel) and its
result with the elapsed time.

## Why process-wide

The verifiers' signatures don't take an options struct yet, and threading
a sink through every call would change every public signature for a
facility that is off almost all the time. The planned `solve(spec,
options)` entry point will carry a per-call sink in its options, which
will take precedence over the process-wide one.

## Sinks

- **None** by default.
- **CLI:** `--log-level LEVEL` on `verify` and `info` installs a stderr sink
  that writes `format_log_record`'s `[level] category: message (file:line)`.
  Normal output stays on stdout, unchanged.
- **spdlog:** `include/covarray/spdlog_sink.hpp`, a header-only
  `SpdlogSink` that forwards records, with their source location, to an
  `spdlog::logger`. It's the only header that includes spdlog, so the
  library itself never links it. `-DCOVARRAY_WITH_SPDLOG=ON` (with the
  vcpkg `spdlog` feature; both on in the `dev` preset) adds the
  `covarray::spdlog_sink` target and its tests.
- **Python** (planned): records buffered and forwarded to Python's
  `logging`.
