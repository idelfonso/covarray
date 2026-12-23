#include "commands.hpp"

#include "covarray/verify.hpp"
#include "covarray/verify_report.hpp"

#include <algorithm>
#include <cstdint>
#include <expected>
#include <format>
#include <fstream>
#include <thread>
#include <utility>
#include <vector>

#include "file_format.hpp"
#include "spec_formatter.hpp"

namespace covarray::cli {

namespace {

constexpr std::size_t max_missing_tuples_shown = 5;

[[nodiscard]] auto format_missing_tuple(const MissingTuple& tuple) -> std::string {
    std::string columns;
    std::string values;
    for (std::size_t i = 0; i < tuple.columns.size(); ++i) {
        columns +=
            (i == 0) ? std::format("{}", tuple.columns[i]) : std::format(",{}", tuple.columns[i]);
        values +=
            (i == 0) ? std::format("{}", tuple.values[i]) : std::format(",{}", tuple.values[i]);
    }
    return std::format("columns {} missing values {}", columns, values);
}

} // namespace

auto effective_thread_count(unsigned requested, unsigned hardware_threads) noexcept -> unsigned {
    if (hardware_threads == 0) {
        return requested;
    }
    return std::min(requested, hardware_threads);
}

auto run_verify(const std::string& path, const VerifyOptions& options) -> CommandResult {
    const auto method = options.method.value_or(
        options.missing_tuples_path.has_value() ? VerifyMethod::index : VerifyMethod::fast
    );
    if (method == VerifyMethod::fast && options.missing_tuples_path.has_value()) {
        return {
            .code = ExitCode::usage_error,
            .message = "error: --fast and --missing-tuples cannot be combined (fast "
                       "verification stops at the first missing tuple it finds)\n",
        };
    }

    auto parsed = read_covering_array_file(path);
    if (!parsed.has_value()) {
        return {
            .code = ExitCode::file_error,
            .message = std::format("error: {}\n", parsed.error()),
        };
    }

    std::expected<Spec, Error> spec = parsed->spec;
    if (options.strength.has_value()) {
        spec = Spec::create(
            *options.strength,
            std::vector<std::uint8_t>(parsed->spec.levels().begin(), parsed->spec.levels().end()),
            std::vector<ForbiddenTuple>(
                parsed->spec.forbidden_tuples().begin(), parsed->spec.forbidden_tuples().end()
            ),
            std::vector<std::vector<std::uint8_t>>(
                parsed->spec.seed_rows().begin(), parsed->spec.seed_rows().end()
            )
        );
    }
    if (!spec.has_value()) {
        return {
            .code = ExitCode::usage_error,
            .message = std::format("error: {}\n", spec.error().message),
        };
    }

    const auto threads =
        effective_thread_count(options.threads, std::thread::hardware_concurrency());

    const auto cannot_verify = [](const Error& error) -> CommandResult {
        return {
            .code = ExitCode::usage_error,
            .message = std::format("error: {}\n", error.message),
        };
    };

    if (method == VerifyMethod::fast) {
        const auto result = threads == 1 ? verify_fast(parsed->array, *spec)
                                         : verify_fast_parallel(parsed->array, *spec, threads);
        if (!result.has_value()) {
            return cannot_verify(result.error());
        }
        std::string message = std::format("{}\n", *spec);
        const auto& missing = result->first_missing;
        if (!missing.has_value()) {
            message += "fully covering (fast check)\n";
            return {.code = ExitCode::success, .message = std::move(message)};
        }
        message += std::format(
            "not covering (fast check); found missing: {}\n", format_missing_tuple(*missing)
        );
        return {.code = ExitCode::not_covering, .message = std::move(message)};
    }

    const auto verified = [&] -> std::expected<VerificationResult, Error> {
        if (method == VerifyMethod::reference) {
            return verify_reference(parsed->array, *spec);
        }
        if (threads == 1) {
            return verify_index(parsed->array, *spec);
        }
        return verify_index_parallel(parsed->array, *spec, threads);
    }();
    if (!verified.has_value()) {
        return cannot_verify(verified.error());
    }
    const auto& result = *verified;
    std::string message = std::format(
        "{}\ncoverage: {:.4f}% ({}/{} tuples)\n", *spec, result.coverage_percent(),
        result.covered_tuples(), result.total_tuples
    );

    if (options.missing_tuples_path.has_value()) {
        std::ofstream report_file(*options.missing_tuples_path, std::ios::binary);
        if (!report_file) {
            return {
                .code = ExitCode::file_error,
                .message = std::format(
                    "error: cannot write missing-tuples report to '{}'\n",
                    *options.missing_tuples_path
                ),
            };
        }
        report_file << write_verification_report(parsed->array, *spec, result);
        message += std::format("missing tuples written to '{}'\n", *options.missing_tuples_path);
    }

    if (result.missing.empty()) {
        message += "fully covering\n";
        return {.code = ExitCode::success, .message = std::move(message)};
    }

    message += std::format(
        "missing {} tuple(s), showing up to {}:\n", result.missing.size(), max_missing_tuples_shown
    );
    const auto shown = std::min(result.missing.size(), max_missing_tuples_shown);
    for (std::size_t i = 0; i < shown; ++i) {
        message += "  " + format_missing_tuple(result.missing[i]) + "\n";
    }
    return {.code = ExitCode::not_covering, .message = std::move(message)};
}

auto run_info(const std::string& path) -> CommandResult {
    auto parsed = read_covering_array_file(path);
    if (!parsed.has_value()) {
        return {
            .code = ExitCode::file_error,
            .message = std::format("error: {}\n", parsed.error()),
        };
    }
    return {
        .code = ExitCode::success,
        .message = std::format("N={}\n{}\n", parsed->array.rows(), parsed->spec),
    };
}

} // namespace covarray::cli
