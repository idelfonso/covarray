#pragma once

// A `LogSink` that forwards covarray's records to an spdlog logger.
//
// Header-only, and the only covarray header that includes spdlog: the
// library itself never depends on it. Link `covarray::spdlog_sink`
// (built with -DCOVARRAY_WITH_SPDLOG=ON) to get spdlog on the include
// path, or include this from a project that already uses spdlog.
//
//   auto logger = spdlog::stderr_color_mt("covarray");
//   covarray::set_log_sink(std::make_shared<covarray::SpdlogSink>(logger),
//                          covarray::LogLevel::debug);
//
// spdlog loggers are thread-safe (the `_mt` sinks), as `LogSink::write`
// requires; with an `_st` sink the program must not log from several
// threads, which the parallel verifiers do.

#include "covarray/log.hpp"

#include <spdlog/logger.h>

#include <memory>
#include <utility>

namespace covarray {

class SpdlogSink final : public LogSink {
  public:
    explicit SpdlogSink(std::shared_ptr<spdlog::logger> logger) : logger_(std::move(logger)) {}

    auto write(const LogRecord& record) -> void override {
        // spdlog keeps the file and function names as plain pointers, which
        // is fine: `source_location`'s strings have static storage.
        const spdlog::source_loc location{
            record.location.file_name(), static_cast<int>(record.location.line()),
            record.location.function_name()
        };
        logger_->log(
            location, to_spdlog_level(record.level), "{}: {}", record.category, record.message
        );
    }

    [[nodiscard]] auto logger() const noexcept -> const std::shared_ptr<spdlog::logger>& {
        return logger_;
    }

    [[nodiscard]] static constexpr auto to_spdlog_level(LogLevel level) noexcept
        -> spdlog::level::level_enum {
        switch (level) {
        case LogLevel::trace:
            return spdlog::level::trace;
        case LogLevel::debug:
            return spdlog::level::debug;
        case LogLevel::info:
            return spdlog::level::info;
        case LogLevel::warn:
            return spdlog::level::warn;
        case LogLevel::error:
            return spdlog::level::err;
        case LogLevel::off:
            break;
        }
        return spdlog::level::off;
    }

  private:
    std::shared_ptr<spdlog::logger> logger_;
};

} // namespace covarray
