#include "covarray/log.hpp"
#include "covarray/spdlog_sink.hpp"

#include <gtest/gtest.h>
#include <spdlog/logger.h>
#include <spdlog/sinks/ostream_sink.h>

#include <memory>
#include <sstream>
#include <string>

namespace covarray {

namespace {

TEST(SpdlogSink, ForwardsRecordsWithTheirLevelAndCategory) {
    std::ostringstream out;
    auto ostream_sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(out);
    auto logger = std::make_shared<spdlog::logger>("covarray", ostream_sink);
    logger->set_pattern("%l|%v|%s");
    logger->set_level(spdlog::level::trace);

    set_log_sink(std::make_shared<SpdlogSink>(logger), LogLevel::debug);
    log_trace("verify", "hidden");
    log_debug("verify", "checked {} combinations", 42);
    log_error("io", "bad file");
    set_log_sink(nullptr);
    logger->flush();

    const auto text = out.str();
    EXPECT_EQ(text.find("hidden"), std::string::npos);
    EXPECT_NE(
        text.find("debug|verify: checked 42 combinations|spdlog_sink_test.cpp"), std::string::npos
    );
    EXPECT_NE(text.find("error|io: bad file|spdlog_sink_test.cpp"), std::string::npos);
}

TEST(SpdlogSink, MapsEveryLevel) {
    EXPECT_EQ(SpdlogSink::to_spdlog_level(LogLevel::trace), spdlog::level::trace);
    EXPECT_EQ(SpdlogSink::to_spdlog_level(LogLevel::debug), spdlog::level::debug);
    EXPECT_EQ(SpdlogSink::to_spdlog_level(LogLevel::info), spdlog::level::info);
    EXPECT_EQ(SpdlogSink::to_spdlog_level(LogLevel::warn), spdlog::level::warn);
    EXPECT_EQ(SpdlogSink::to_spdlog_level(LogLevel::error), spdlog::level::err);
    EXPECT_EQ(SpdlogSink::to_spdlog_level(LogLevel::off), spdlog::level::off);
}

} // namespace

} // namespace covarray
