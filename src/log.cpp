#include "covarray/log.hpp"

#include <atomic>
#include <format>
#include <mutex>
#include <utility>

namespace covarray {

namespace {

// The sink and its level. `effective_level` is what `log_enabled` reads on
// every log call, so it's an atomic of its own, read with relaxed ordering:
// it only decides whether to bother formatting, and `log_write` takes the
// mutex before touching the sink itself. It is `off` whenever there's no
// sink, so a program that never installs one never takes the mutex.
struct LogState {
    std::mutex mutex;
    std::shared_ptr<LogSink> sink;
    LogLevel level = LogLevel::info;
    std::atomic<LogLevel> effective_level{LogLevel::off};
};

// A function-local static, not a namespace-scope one, so logging from
// another translation unit's static initializer can't see it unconstructed.
auto state() -> LogState& {
    static LogState instance;
    return instance;
}

} // namespace

auto to_string(LogLevel level) noexcept -> std::string_view {
    switch (level) {
    case LogLevel::trace:
        return "trace";
    case LogLevel::debug:
        return "debug";
    case LogLevel::info:
        return "info";
    case LogLevel::warn:
        return "warn";
    case LogLevel::error:
        return "error";
    case LogLevel::off:
        return "off";
    }
    return "unknown";
}

auto parse_log_level(std::string_view text) noexcept -> std::optional<LogLevel> {
    for (const auto level : {
             LogLevel::trace,
             LogLevel::debug,
             LogLevel::info,
             LogLevel::warn,
             LogLevel::error,
             LogLevel::off,
         }) {
        if (text == to_string(level)) {
            return level;
        }
    }
    return std::nullopt;
}

auto set_log_sink(std::shared_ptr<LogSink> sink, LogLevel level) -> void {
    auto& s = state();
    std::shared_ptr<LogSink> previous;
    {
        const std::scoped_lock lock(s.mutex);
        previous = std::exchange(s.sink, std::move(sink));
        s.level = level;
        s.effective_level.store(s.sink ? level : LogLevel::off, std::memory_order_relaxed);
    }
    // `previous` is released here, outside the lock: if this was its last
    // owner, its destructor runs without blocking other loggers.
}

auto set_log_level(LogLevel level) noexcept -> void {
    auto& s = state();
    const std::scoped_lock lock(s.mutex);
    s.level = level;
    s.effective_level.store(s.sink ? level : LogLevel::off, std::memory_order_relaxed);
}

auto log_level() noexcept -> LogLevel {
    return state().effective_level.load(std::memory_order_relaxed);
}

auto format_log_record(const LogRecord& record) -> std::string {
    // Just the file's name: `source_location::file_name()` is the path the
    // compiler was given, usually absolute, which says more about the
    // machine that built covarray than about where the call is.
    std::string_view file = record.location.file_name();
    if (const auto slash = file.find_last_of("/\\"); slash != std::string_view::npos) {
        file.remove_prefix(slash + 1);
    }
    return std::format(
        "[{}] {}: {} ({}:{})", to_string(record.level), record.category, record.message, file,
        record.location.line()
    );
}

namespace detail {

auto log_enabled(LogLevel level) noexcept -> bool {
    return level >= state().effective_level.load(std::memory_order_relaxed);
}

auto log_write(
    LogLevel level, std::string_view category, std::string_view message,
    const std::source_location& location
) -> void {
    auto& s = state();
    std::shared_ptr<LogSink> sink;
    {
        const std::scoped_lock lock(s.mutex);
        // Checked again under the lock: the level or sink may have changed
        // since `log_enabled` said yes.
        if (!s.sink || level < s.level) {
            return;
        }
        sink = s.sink;
    }
    // Written outside the lock, so a slow sink doesn't serialize every
    // logging thread on this mutex as well as on its own.
    sink->write(
        LogRecord{.level = level, .category = category, .message = message, .location = location}
    );
}

} // namespace detail

} // namespace covarray
