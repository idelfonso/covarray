#pragma once

// Library logging: a small sink interface, so covarray never forces a
// logging backend on the program using it. Nothing is logged until a
// program installs a sink (`set_log_sink`); until then, and for any record
// below the current level, a log call costs one relaxed atomic load and
// never formats its message. Calls below the compile-time minimum level
// (`compiled_min_log_level`, from the COVARRAY_LOG_MIN_LEVEL CMake option)
// compile to nothing at all.
//
// See docs/design/logging.md.

#include "covarray/log_config.hpp"

#include <concepts>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace covarray {

/// In increasing severity. `off` is only a threshold ("log nothing"), never
/// the level of a record.
enum class LogLevel : std::uint8_t { trace, debug, info, warn, error, off };

/// "trace", "debug", "info", "warn", "error" or "off".
[[nodiscard]] auto to_string(LogLevel level) noexcept -> std::string_view;

/// The inverse of `to_string`; `nullopt` for anything else.
[[nodiscard]] auto parse_log_level(std::string_view text) noexcept -> std::optional<LogLevel>;

/// One log record, as a sink receives it. The views are only valid during
/// `LogSink::write`: a sink that keeps a record must copy them.
struct LogRecord {
    LogLevel level;
    std::string_view category; // the subsystem, e.g. "verify"
    std::string_view message;
    std::source_location location; // the log call's site
};

/// Where records go. `write` can be called from several threads at once
/// (the parallel verifiers log from worker threads), so implementations
/// must be thread-safe. It should not throw: an exception from `write`
/// propagates out of the log call, into library code that isn't written
/// to expect one.
class LogSink {
  public:
    LogSink() = default;
    LogSink(const LogSink&) = delete;
    auto operator=(const LogSink&) -> LogSink& = delete;
    LogSink(LogSink&&) = delete;
    auto operator=(LogSink&&) -> LogSink& = delete;
    virtual ~LogSink() = default;

    virtual auto write(const LogRecord& record) -> void = 0;
};

/// Installs `sink` as the process-wide sink, receiving every record at
/// `level` or above; `nullptr` (the default before any call) turns logging
/// off. Thread-safe, and safe to call while other threads are logging: a
/// record already being written finishes on the sink it started with,
/// which the call keeps alive until then.
auto set_log_sink(std::shared_ptr<LogSink> sink, LogLevel level = LogLevel::info) -> void;

/// Changes the level of the current sink (no effect without one).
auto set_log_level(LogLevel level) noexcept -> void;

/// The level records must reach to be written: `LogLevel::off` when no sink
/// is installed.
[[nodiscard]] auto log_level() noexcept -> LogLevel;

/// "[level] category: message (file:line)", without a trailing newline,
/// where `file` is the source file's name without its directory: a
/// plain-text rendering for simple sinks (the CLI's, for one).
[[nodiscard]] auto format_log_record(const LogRecord& record) -> std::string;

namespace detail {

[[nodiscard]] auto log_enabled(LogLevel level) noexcept -> bool;

auto log_write(
    LogLevel level, std::string_view category, std::string_view message,
    const std::source_location& location
) -> void;

/// A format string together with the call site that used it. Taking the
/// location as a defaulted constructor argument, not a defaulted function
/// argument, is what lets the log functions below be variadic and still
/// capture their caller's location: the default is evaluated where the
/// format string is converted, i.e. at the call site. The constructor is
/// consteval, like `std::format_string`'s, so format strings are still
/// checked against their arguments at compile time.
template <typename... Args> struct LogFormat {
    template <typename S>
        requires std::convertible_to<const S&, std::string_view>
    consteval LogFormat( // NOLINT(cppcoreguidelines-explicit-constructor): converts at call sites
        const S& text, std::source_location location_ = std::source_location::current()
    )
        : format(text), location(location_) {}

    std::format_string<Args...> format;
    std::source_location location;
};

/// `type_identity_t` keeps `Args` from being deduced from the format
/// string: they're deduced from the arguments alone.
template <typename... Args> using LogFormatFor = LogFormat<std::type_identity_t<Args>...>;

template <LogLevel Level, typename... Args>
auto log(std::string_view category, LogFormatFor<Args...> format, Args&&... args) -> void {
    if constexpr (Level >= compiled_min_log_level) {
        if (log_enabled(Level)) {
            log_write(
                Level, category, std::format(format.format, std::forward<Args>(args)...),
                format.location
            );
        }
    }
}

} // namespace detail

/// `log_info("verify", "checked {} t-combinations", count)`: formats with
/// `std::format` (checked at compile time) and records the call site.
template <typename... Args>
auto log_trace(std::string_view category, detail::LogFormatFor<Args...> format, Args&&... args)
    -> void {
    detail::log<LogLevel::trace>(category, format, std::forward<Args>(args)...);
}

template <typename... Args>
auto log_debug(std::string_view category, detail::LogFormatFor<Args...> format, Args&&... args)
    -> void {
    detail::log<LogLevel::debug>(category, format, std::forward<Args>(args)...);
}

template <typename... Args>
auto log_info(std::string_view category, detail::LogFormatFor<Args...> format, Args&&... args)
    -> void {
    detail::log<LogLevel::info>(category, format, std::forward<Args>(args)...);
}

template <typename... Args>
auto log_warn(std::string_view category, detail::LogFormatFor<Args...> format, Args&&... args)
    -> void {
    detail::log<LogLevel::warn>(category, format, std::forward<Args>(args)...);
}

template <typename... Args>
auto log_error(std::string_view category, detail::LogFormatFor<Args...> format, Args&&... args)
    -> void {
    detail::log<LogLevel::error>(category, format, std::forward<Args>(args)...);
}

} // namespace covarray
