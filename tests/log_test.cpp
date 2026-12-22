#include "covarray/log.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <cstddef>
#include <format>
#include <memory>
#include <mutex>
#include <source_location>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace covarray {

namespace {

struct CapturedRecord {
    LogLevel level;
    std::string category;
    std::string message;
    std::string file;
    unsigned line;
};

// Copies every record it receives (the views in `LogRecord` don't outlive
// `write`), under a mutex, since `write` can be called concurrently.
class CapturingSink final : public LogSink {
  public:
    auto write(const LogRecord& record) -> void override {
        const std::scoped_lock lock(mutex_);
        records_.push_back(
            CapturedRecord{
                .level = record.level,
                .category = std::string(record.category),
                .message = std::string(record.message),
                .file = record.location.file_name(),
                .line = record.location.line(),
            }
        );
    }

    [[nodiscard]] auto records() const -> std::vector<CapturedRecord> {
        const std::scoped_lock lock(mutex_);
        return records_;
    }

  private:
    mutable std::mutex mutex_;
    std::vector<CapturedRecord> records_;
};

// Counts how often it's formatted, to check that disabled log calls never
// format their arguments.
struct CountsFormatting {
    std::atomic<int>* count;
};

} // namespace

} // namespace covarray

template <> struct std::formatter<covarray::CountsFormatting> : std::formatter<std::string_view> {
    auto format(const covarray::CountsFormatting& value, std::format_context& context) const {
        value.count->fetch_add(1);
        return std::formatter<std::string_view>::format("counted", context);
    }
};

namespace covarray {

namespace {

// The sink is process-wide, so every test starts and ends without one.
class Log : public ::testing::Test {
  protected:
    void SetUp() override {
        set_log_sink(nullptr);
    }
    void TearDown() override {
        set_log_sink(nullptr);
    }
};

TEST_F(Log, NothingIsWrittenWithoutASink) {
    EXPECT_EQ(log_level(), LogLevel::off);
    std::atomic<int> formatted{0};
    log_error("test", "{}", CountsFormatting{&formatted});
    EXPECT_EQ(formatted.load(), 0);
}

TEST_F(Log, WritesRecordsAtOrAboveTheLevel) {
    auto sink = std::make_shared<CapturingSink>();
    set_log_sink(sink, LogLevel::info);
    log_debug("test", "hidden");
    log_info("test", "shown {}", 1);
    log_warn("test", "shown {}", 2);
    log_error("test", "shown {}", 3);

    const auto records = sink->records();
    ASSERT_EQ(records.size(), 3U);
    EXPECT_EQ(records[0].level, LogLevel::info);
    EXPECT_EQ(records[0].message, "shown 1");
    EXPECT_EQ(records[1].level, LogLevel::warn);
    EXPECT_EQ(records[2].level, LogLevel::error);
    EXPECT_EQ(records[2].category, "test");
}

TEST_F(Log, DisabledCallsNeverFormatTheirArguments) {
    auto sink = std::make_shared<CapturingSink>();
    set_log_sink(sink, LogLevel::warn);
    std::atomic<int> formatted{0};
    log_info("test", "{}", CountsFormatting{&formatted});
    EXPECT_EQ(formatted.load(), 0);
    log_warn("test", "{}", CountsFormatting{&formatted});
    EXPECT_EQ(formatted.load(), 1);
}

TEST_F(Log, RecordsTheCallSite) {
    auto sink = std::make_shared<CapturingSink>();
    set_log_sink(sink, LogLevel::trace);
    const auto expected = std::source_location::current();
    log_trace("test", "here"); // must stay on the line right after `expected`

    const auto records = sink->records();
    ASSERT_EQ(records.size(), 1U);
    EXPECT_EQ(records[0].file, expected.file_name());
    EXPECT_EQ(records[0].line, expected.line() + 1);
}

TEST_F(Log, SetLogLevelChangesTheThreshold) {
    auto sink = std::make_shared<CapturingSink>();
    set_log_sink(sink, LogLevel::error);
    log_info("test", "hidden");
    set_log_level(LogLevel::debug);
    EXPECT_EQ(log_level(), LogLevel::debug);
    log_info("test", "shown");
    set_log_level(LogLevel::off);
    log_error("test", "hidden");

    const auto records = sink->records();
    ASSERT_EQ(records.size(), 1U);
    EXPECT_EQ(records[0].message, "shown");
}

TEST_F(Log, SetLogLevelWithoutASinkKeepsLoggingOff) {
    set_log_level(LogLevel::trace);
    EXPECT_EQ(log_level(), LogLevel::off);
}

TEST_F(Log, ClearingTheSinkStopsLogging) {
    auto sink = std::make_shared<CapturingSink>();
    set_log_sink(sink, LogLevel::trace);
    set_log_sink(nullptr);
    log_error("test", "hidden");
    EXPECT_TRUE(sink->records().empty());
}

TEST_F(Log, ConcurrentLoggingWritesEveryRecord) {
    auto sink = std::make_shared<CapturingSink>();
    set_log_sink(sink, LogLevel::info);
    constexpr int threads = 8;
    constexpr int per_thread = 500;
    {
        std::vector<std::jthread> workers;
        workers.reserve(threads);
        for (int t = 0; t < threads; ++t) {
            workers.emplace_back([t] -> void {
                for (int i = 0; i < per_thread; ++i) {
                    log_info("test", "{} {}", t, i);
                }
            });
        }
    }
    EXPECT_EQ(sink->records().size(), static_cast<std::size_t>(threads * per_thread));
}

TEST_F(Log, ReplacingTheSinkWhileOtherThreadsLogIsSafe) {
    // Run under TSan: swapping sinks must not race with writers.
    std::atomic<bool> stop{false};
    std::jthread writer([&stop] -> void {
        while (!stop.load()) {
            log_info("test", "tick");
        }
    });
    for (int i = 0; i < 200; ++i) {
        set_log_sink(std::make_shared<CapturingSink>(), LogLevel::info);
    }
    set_log_sink(nullptr);
    stop.store(true);
}

TEST(LogLevelText, RoundTripsEveryLevel) {
    for (const auto level : {
             LogLevel::trace,
             LogLevel::debug,
             LogLevel::info,
             LogLevel::warn,
             LogLevel::error,
             LogLevel::off,
         }) {
        EXPECT_EQ(parse_log_level(to_string(level)), level);
    }
}

TEST(LogLevelText, RejectsUnknownNames) {
    EXPECT_FALSE(parse_log_level("warning").has_value());
    EXPECT_FALSE(parse_log_level("INFO").has_value());
    EXPECT_FALSE(parse_log_level("").has_value());
}

TEST(LogFormat, FormatsLevelCategoryMessageAndLocation) {
    const auto location = std::source_location::current();
    const auto text = format_log_record(
        LogRecord{
            .level = LogLevel::warn,
            .category = "verify",
            .message = "hi",
            .location = location,
        }
    );
    EXPECT_EQ(text, std::format("[warn] verify: hi (log_test.cpp:{})", location.line()));
}

TEST(LogConfig, DefaultBuildCompilesEveryLevelIn) {
    // COVARRAY_LOG_MIN_LEVEL defaults to trace.
    EXPECT_EQ(compiled_min_log_level, LogLevel::trace);
}

} // namespace

} // namespace covarray
