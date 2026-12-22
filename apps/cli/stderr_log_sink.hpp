#pragma once

#include "covarray/log.hpp"

#include <cstdio>
#include <mutex>
#include <print>

namespace covarray::cli {

// What `--log-level` installs: one line per record on stderr, in
// `format_log_record`'s format. Records can arrive from several verifier
// threads at once; the mutex keeps their lines from interleaving.
class StderrLogSink final : public LogSink {
  public:
    auto write(const LogRecord& record) -> void override {
        const auto line = format_log_record(record);
        const std::scoped_lock lock(mutex_);
        std::println(stderr, "{}", line);
    }

  private:
    std::mutex mutex_;
};

} // namespace covarray::cli
