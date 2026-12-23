#include "covarray/covarray.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "args.hpp"
#include "commands.hpp"
#include "file_format.hpp"

namespace covarray::cli {

namespace {

// A file under the system temp directory, written in the constructor and
// removed in the destructor, so each test gets its own real file on disk
// without leaking it afterward. The name includes the test's own address
// so concurrent tests never collide.
class TempFile {
  public:
    TempFile(std::string_view extension, std::string_view content) {
        path_ = std::filesystem::temp_directory_path() /
                std::format("covarray_cli_test_{}.{}", static_cast<const void*>(this), extension);
        std::ofstream file(path_, std::ios::binary);
        file << content;
    }

    ~TempFile() {
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
    }

    TempFile(const TempFile&) = delete;
    TempFile(TempFile&&) = delete;
    auto operator=(const TempFile&) -> TempFile& = delete;
    auto operator=(TempFile&&) -> TempFile& = delete;

    [[nodiscard]] auto path() const -> std::string {
        return path_.string();
    }

  private:
    std::filesystem::path path_;
};

constexpr std::string_view fully_covered_text = "4 3 2^3 2\n0 0 0\n0 1 1\n1 0 1\n1 1 0\n";
constexpr std::string_view truncated_text = "3 3 2^3 2\n0 0 0\n0 1 1\n1 0 1\n";

} // namespace

TEST(CliFileFormat, DispatchesByExtension) {
    const TempFile txt("txt", fully_covered_text);
    const TempFile csv("csv", "4,3,2^3,2\n0,0,0\n0,1,1\n1,0,1\n1,1,0\n");
    const TempFile json(
        "json", R"({"n":4,"k":3,"t":2,"levels":[2,2,2],"rows":[[0,0,0],[0,1,1],[1,0,1],[1,1,0]]})"
    );

    for (const auto& path : {txt.path(), csv.path(), json.path()}) {
        const auto parsed = read_covering_array_file(path);
        ASSERT_TRUE(parsed.has_value()) << path;
        EXPECT_EQ(parsed->array.rows(), 4);
        EXPECT_EQ(parsed->spec.columns(), 3);
        EXPECT_EQ(parsed->spec.strength(), 2);
    }
}

TEST(CliFileFormat, RejectsAnUnrecognizedExtension) {
    const TempFile file("weird", "anything");
    const auto parsed = read_covering_array_file(file.path());
    ASSERT_FALSE(parsed.has_value());
    EXPECT_NE(parsed.error().find("unrecognized file extension"), std::string::npos);
}

TEST(CliFileFormat, RejectsAnUnreadableFile) {
    const auto parsed = read_covering_array_file("/nonexistent/path/does_not_exist.txt");
    ASSERT_FALSE(parsed.has_value());
    EXPECT_NE(parsed.error().find("cannot read file"), std::string::npos);
}

TEST(CliFileFormat, SurfacesTheUnderlyingReaderMessageOnMalformedContent) {
    const TempFile file("txt", "not a valid parameter line\n");
    const auto parsed = read_covering_array_file(file.path());
    ASSERT_FALSE(parsed.has_value());
    EXPECT_FALSE(parsed.error().empty());
}

TEST(CliCommands, VerifyDefaultsToTheFastCheck) {
    const TempFile covered("txt", fully_covered_text);
    const auto covered_result = run_verify(covered.path(), VerifyOptions{});
    EXPECT_EQ(covered_result.code, ExitCode::success);
    EXPECT_NE(covered_result.message.find("fully covering (fast check)"), std::string::npos);

    const TempFile truncated("txt", truncated_text);
    const auto truncated_result = run_verify(truncated.path(), VerifyOptions{});
    EXPECT_EQ(truncated_result.code, ExitCode::not_covering);
    EXPECT_NE(truncated_result.message.find("not covering (fast check)"), std::string::npos);
}

// `index` and `reference` both enumerate every missing tuple, and must
// print the same report for the same file.
class CliFullEnumeration : public ::testing::TestWithParam<VerifyMethod> {};

TEST_P(CliFullEnumeration, VerifyReportsFullCoverage) {
    const TempFile file("txt", fully_covered_text);
    VerifyOptions options;
    options.method = GetParam();
    const auto result = run_verify(file.path(), options);
    EXPECT_EQ(result.code, ExitCode::success);
    EXPECT_NE(result.message.find("100.0000%"), std::string::npos);
    EXPECT_NE(result.message.find("fully covering"), std::string::npos);
    EXPECT_EQ(result.message.find("fast check"), std::string::npos);
}

TEST_P(CliFullEnumeration, VerifyReportsMissingTuplesForATruncatedArray) {
    const TempFile file("txt", truncated_text);
    VerifyOptions options;
    options.method = GetParam();
    const auto result = run_verify(file.path(), options);
    EXPECT_EQ(result.code, ExitCode::not_covering);
    EXPECT_NE(result.message.find("75.0000%"), std::string::npos);
    EXPECT_NE(result.message.find("missing 3 tuple(s)"), std::string::npos);
}

INSTANTIATE_TEST_SUITE_P(
    IndexAndReference, CliFullEnumeration,
    ::testing::Values(VerifyMethod::index, VerifyMethod::reference),
    [](const ::testing::TestParamInfo<VerifyMethod>& param_info) -> std::string {
        return param_info.param == VerifyMethod::index ? "Index" : "Reference";
    }
);

TEST(CliCommands, VerifyGivesTheSameAnswerForEveryThreadCount) {
    for (const auto text : {fully_covered_text, truncated_text}) {
        const TempFile file("txt", text);
        for (const auto method : {VerifyMethod::fast, VerifyMethod::index}) {
            VerifyOptions single;
            single.method = method;
            single.threads = 1;
            const auto expected = run_verify(file.path(), single);
            for (const unsigned threads : {0U, 2U, 8U}) {
                VerifyOptions options = single;
                options.threads = threads;
                const auto result = run_verify(file.path(), options);
                EXPECT_EQ(result.code, expected.code);
                // The full report is deterministic; so is the fast check's
                // output on a covering array. On a non-covering one, the
                // fast check reports whichever missing tuple a thread found
                // first, so only its verdict is compared.
                if (method == VerifyMethod::index || expected.code == ExitCode::success) {
                    EXPECT_EQ(result.message, expected.message);
                } else {
                    EXPECT_NE(result.message.find("not covering (fast check)"), std::string::npos);
                }
            }
        }
    }
}

TEST(CliCommands, EffectiveThreadCountCapsAtTheHardwareThreadCount) {
    EXPECT_EQ(effective_thread_count(100000, 16), 16U);
    EXPECT_EQ(effective_thread_count(16, 16), 16U);
    EXPECT_EQ(effective_thread_count(4, 16), 4U);
    EXPECT_EQ(effective_thread_count(1, 16), 1U);
    // 0 already means "one per hardware thread".
    EXPECT_EQ(effective_thread_count(0, 16), 0U);
    // Unknown hardware thread count: nothing to cap against.
    EXPECT_EQ(effective_thread_count(100000, 0), 100000U);
    // A one-thread machine turns any -j into the sequential path.
    EXPECT_EQ(effective_thread_count(8, 1), 1U);
}

TEST(CliCommands, IndexAndReferencePrintTheSameReport) {
    for (const auto text : {fully_covered_text, truncated_text}) {
        const TempFile file("txt", text);
        VerifyOptions index_options;
        index_options.method = VerifyMethod::index;
        VerifyOptions reference_options;
        reference_options.method = VerifyMethod::reference;
        const auto index = run_verify(file.path(), index_options);
        const auto reference = run_verify(file.path(), reference_options);
        EXPECT_EQ(index.code, reference.code);
        EXPECT_EQ(index.message, reference.message);
    }
}

TEST(CliCommands, VerifyStrengthOverrideChecksADifferentStrengthThanTheFile) {
    const TempFile file("txt", fully_covered_text);
    // The file declares t=2 (fully covering); overridden to t=3, the same
    // 4 rows can cover at most 4 of the 8 possible triples.
    VerifyOptions options;
    options.strength = 3U;
    options.method = VerifyMethod::index;
    const auto result = run_verify(file.path(), options);
    EXPECT_EQ(result.code, ExitCode::not_covering);
    EXPECT_NE(result.message.find("t=3"), std::string::npos);
    EXPECT_NE(result.message.find("50.0000%"), std::string::npos);
}

TEST(CliCommands, VerifyRejectsAStrengthOverrideThatExceedsColumnCount) {
    const TempFile file("txt", fully_covered_text);
    VerifyOptions options;
    options.strength = 99U;
    const auto result = run_verify(file.path(), options);
    EXPECT_EQ(result.code, ExitCode::usage_error);
    EXPECT_NE(result.message.find("error:"), std::string::npos);
}

TEST(CliCommands, VerifyReportsAFileErrorForAMissingFile) {
    const auto result = run_verify("/nonexistent/path/does_not_exist.txt", VerifyOptions{});
    EXPECT_EQ(result.code, ExitCode::file_error);
}

TEST(CliCommands, VerifyFastReportsFullCoverage) {
    const TempFile file("txt", fully_covered_text);
    VerifyOptions options;
    options.method = VerifyMethod::fast;
    const auto result = run_verify(file.path(), options);
    EXPECT_EQ(result.code, ExitCode::success);
    EXPECT_NE(result.message.find("fully covering (fast check)"), std::string::npos);
}

TEST(CliCommands, VerifyFastReportsOnlyTheFirstMissingTupleForATruncatedArray) {
    const TempFile file("txt", truncated_text);
    VerifyOptions options;
    options.method = VerifyMethod::fast;
    const auto result = run_verify(file.path(), options);
    EXPECT_EQ(result.code, ExitCode::not_covering);
    EXPECT_NE(result.message.find("not covering (fast check)"), std::string::npos);
    EXPECT_NE(result.message.find("missing values"), std::string::npos);
    // Only one tuple is ever reported in fast mode, unlike the "missing N
    // tuple(s)" summary the full enumeration prints.
    EXPECT_EQ(result.message.find("tuple(s)"), std::string::npos);
}

TEST(CliCommands, VerifyWritesEveryMissingTupleToTheRequestedFile) {
    const TempFile file("txt", truncated_text);
    const auto report_path =
        std::filesystem::temp_directory_path() /
        std::format("covarray_cli_test_report_{}.txt", static_cast<const void*>(&file));
    VerifyOptions options;
    options.missing_tuples_path = report_path.string();
    const auto result = run_verify(file.path(), options);
    EXPECT_EQ(result.code, ExitCode::not_covering);
    EXPECT_NE(result.message.find(report_path.string()), std::string::npos);

    std::ifstream report(report_path);
    ASSERT_TRUE(report.is_open());
    const std::string contents(
        (std::istreambuf_iterator<char>(report)), std::istreambuf_iterator<char>()
    );
    EXPECT_NE(contents.find("missing=3"), std::string::npos);
    EXPECT_NE(contents.find("combination_rank"), std::string::npos);

    std::error_code ignored;
    std::filesystem::remove(report_path, ignored);
}

TEST(CliCommands, VerifyWritesMissingTuplesWithTheReferenceVerifier) {
    const TempFile file("txt", truncated_text);
    const auto report_path =
        std::filesystem::temp_directory_path() /
        std::format("covarray_cli_test_report_{}.txt", static_cast<const void*>(&file));
    VerifyOptions options;
    options.method = VerifyMethod::reference;
    options.missing_tuples_path = report_path.string();
    const auto result = run_verify(file.path(), options);
    EXPECT_EQ(result.code, ExitCode::not_covering);

    std::ifstream report(report_path);
    ASSERT_TRUE(report.is_open());
    const std::string contents(
        (std::istreambuf_iterator<char>(report)), std::istreambuf_iterator<char>()
    );
    EXPECT_NE(contents.find("missing=3"), std::string::npos);

    report.close();
    std::error_code ignored;
    std::filesystem::remove(report_path, ignored);
}

TEST(CliCommands, VerifyRejectsAnArrayTooLargeToVerify) {
    std::string row = "0";
    for (int column = 1; column < 64; ++column) {
        row += " 0";
    }
    const TempFile file("txt", "1 64 2^64 64\n" + row + "\n");
    for (const auto method : {VerifyMethod::fast, VerifyMethod::index, VerifyMethod::reference}) {
        VerifyOptions options;
        options.method = method;
        const auto result = run_verify(file.path(), options);
        EXPECT_EQ(result.code, ExitCode::usage_error);
        EXPECT_NE(result.message.find("too many"), std::string::npos);
    }
}

TEST(CliCommands, VerifyRejectsCombiningFastWithMissingTuplesOutput) {
    const TempFile file("txt", fully_covered_text);
    VerifyOptions options;
    options.method = VerifyMethod::fast;
    options.missing_tuples_path = "ignored.txt";
    const auto result = run_verify(file.path(), options);
    EXPECT_EQ(result.code, ExitCode::usage_error);
    EXPECT_NE(result.message.find("--fast"), std::string::npos);
    EXPECT_NE(result.message.find("--missing-tuples"), std::string::npos);
}

TEST(CliCommands, InfoReportsRowsAndSpec) {
    const TempFile file("txt", fully_covered_text);
    const auto result = run_info(file.path());
    EXPECT_EQ(result.code, ExitCode::success);
    EXPECT_NE(result.message.find("N=4"), std::string::npos);
    EXPECT_NE(result.message.find("k=3 t=2 levels=[2,2,2]"), std::string::npos);
}

TEST(CliCommands, InfoReportsAFileErrorForAMissingFile) {
    const auto result = run_info("/nonexistent/path/does_not_exist.txt");
    EXPECT_EQ(result.code, ExitCode::file_error);
}

TEST(CliArgs, NoArgumentsIsAUsageError) {
    const auto outcome = parse_args({});
    EXPECT_EQ(outcome.status, ParseStatus::usage_error);
    EXPECT_FALSE(outcome.args.has_value());
}

TEST(CliArgs, TopLevelHelpFlagPrintsHelpWithoutRequiringASubcommand) {
    for (const std::string flag : {"-h", "--help"}) {
        const auto outcome = parse_args({flag});
        EXPECT_EQ(outcome.status, ParseStatus::help);
        EXPECT_NE(outcome.text.find("Usage:\n  covarray verify <file>"), std::string::npos);
    }
}

TEST(CliArgs, TopLevelUsageListsEverySubcommandOption) {
    // With no arguments too: that's a usage error, but prints the same text.
    for (const auto& outcome : {parse_args({"--help"}), parse_args({})}) {
        for (const std::string_view option : {
                 "-t,--strength N",
                 "--fast",
                 "--index",
                 "--reference",
                 "-j,--threads N",
                 "-o,--missing-tuples FILE",
                 "--log-level LEVEL",
                 "covarray info <file>",
                 "--version",
             }) {
            EXPECT_NE(outcome.text.find(option), std::string::npos) << option;
        }
    }
}

TEST(CliArgs, SubcommandHelpStartsWithItsSynopsis) {
    EXPECT_TRUE(parse_args({"verify", "--help"})
                    .text.starts_with("Usage: covarray verify <file> [-t,--strength N]"));
    EXPECT_TRUE(parse_args({"info", "--help"})
                    .text.starts_with("Usage: covarray info <file> [--log-level LEVEL]\n"));
}

TEST(CliArgs, VersionFlagPrintsTheLibraryVersion) {
    const auto outcome = parse_args({"--version"});
    EXPECT_EQ(outcome.status, ParseStatus::help);
    EXPECT_EQ(outcome.text, std::format("covarray {}\n", covarray::version_string));
    EXPECT_FALSE(outcome.args.has_value());
}

TEST(CliArgs, VersionFlagRejectsExtraArguments) {
    const auto outcome = parse_args({"--version", "verify"});
    EXPECT_EQ(outcome.status, ParseStatus::usage_error);
    EXPECT_NE(outcome.text.find("unexpected extra argument 'verify'"), std::string::npos);
}

TEST(CliArgs, TopLevelHelpListsTheVersionFlag) {
    const auto outcome = parse_args({"--help"});
    EXPECT_NE(outcome.text.find("--version"), std::string::npos);
}

TEST(CliArgs, BothSubcommandsParseTheLogLevel) {
    for (const std::string subcommand : {"verify", "info"}) {
        const auto outcome = parse_args({subcommand, "array.txt", "--log-level", "debug"});
        ASSERT_EQ(outcome.status, ParseStatus::run) << subcommand;
        EXPECT_EQ(outcome.args->log_level, LogLevel::debug) << subcommand;
    }
}

TEST(CliArgs, LogLevelIsUnsetByDefault) {
    const auto outcome = parse_args({"verify", "array.txt"});
    ASSERT_EQ(outcome.status, ParseStatus::run);
    EXPECT_FALSE(outcome.args->log_level.has_value());
}

TEST(CliArgs, RejectsAnUnknownLogLevel) {
    const auto outcome = parse_args({"verify", "array.txt", "--log-level", "loud"});
    EXPECT_EQ(outcome.status, ParseStatus::usage_error);
    EXPECT_NE(outcome.text.find("got 'loud'"), std::string::npos);
}

TEST(CliArgs, RejectsALogLevelFlagWithoutAValue) {
    const auto outcome = parse_args({"info", "array.txt", "--log-level"});
    EXPECT_EQ(outcome.status, ParseStatus::usage_error);
    EXPECT_NE(outcome.text.find("--log-level requires a value"), std::string::npos);
}

TEST(CliArgs, SubcommandHelpListsTheLogLevelOption) {
    for (const std::string subcommand : {"verify", "info"}) {
        const auto outcome = parse_args({subcommand, "--help"});
        EXPECT_NE(outcome.text.find("--log-level LEVEL"), std::string::npos) << subcommand;
    }
}

TEST(CliArgs, UnrecognizedSubcommandIsAUsageError) {
    const auto outcome = parse_args({"bogus"});
    EXPECT_EQ(outcome.status, ParseStatus::usage_error);
    EXPECT_NE(outcome.text.find("unrecognized subcommand 'bogus'"), std::string::npos);
}

TEST(CliArgs, VerifyParsesTheFileAndStrengthOption) {
    for (const std::string flag : {"-t", "--strength"}) {
        const auto outcome = parse_args({"verify", "array.txt", flag, "3"});
        ASSERT_EQ(outcome.status, ParseStatus::run);
        ASSERT_TRUE(outcome.args.has_value());
        EXPECT_EQ(outcome.args->command, Subcommand::verify);
        EXPECT_EQ(outcome.args->file, "array.txt");
        ASSERT_TRUE(outcome.args->strength.has_value());
        EXPECT_EQ(*outcome.args->strength, 3U);
    }
}

TEST(CliArgs, VerifyWithoutStrengthLeavesItUnset) {
    const auto outcome = parse_args({"verify", "array.txt"});
    ASSERT_EQ(outcome.status, ParseStatus::run);
    ASSERT_TRUE(outcome.args.has_value());
    EXPECT_FALSE(outcome.args->strength.has_value());
}

TEST(CliArgs, VerifyWithoutAFileIsAUsageError) {
    const auto outcome = parse_args({"verify"});
    EXPECT_EQ(outcome.status, ParseStatus::usage_error);
}

TEST(CliArgs, VerifyRejectsANonIntegerStrength) {
    const auto outcome = parse_args({"verify", "array.txt", "-t", "abc"});
    EXPECT_EQ(outcome.status, ParseStatus::usage_error);
    EXPECT_NE(outcome.text.find("'abc'"), std::string::npos);
}

TEST(CliArgs, VerifyRejectsAStrengthFlagMissingItsValue) {
    const auto outcome = parse_args({"verify", "array.txt", "-t"});
    EXPECT_EQ(outcome.status, ParseStatus::usage_error);
}

TEST(CliArgs, VerifyRejectsAnUnrecognizedOption) {
    const auto outcome = parse_args({"verify", "array.txt", "--bogus"});
    EXPECT_EQ(outcome.status, ParseStatus::usage_error);
}

TEST(CliArgs, VerifyRejectsAnExtraPositionalArgument) {
    const auto outcome = parse_args({"verify", "array.txt", "extra.txt"});
    EXPECT_EQ(outcome.status, ParseStatus::usage_error);
}

TEST(CliArgs, VerifyHelpFlagPrintsHelpInsteadOfParsing) {
    const auto outcome = parse_args({"verify", "--help"});
    EXPECT_EQ(outcome.status, ParseStatus::help);
    EXPECT_NE(outcome.text.find("covarray verify"), std::string::npos);
    // `exit_code.hpp` promises the exit-code contract is in --help.
    EXPECT_NE(outcome.text.find("Exit codes:"), std::string::npos);
}

TEST(CliArgs, VerifyParsesEachMethodFlag) {
    const std::vector<std::pair<std::string, VerifyMethod>> cases{
        {"--fast", VerifyMethod::fast},
        {"--index", VerifyMethod::index},
        {"--reference", VerifyMethod::reference},
    };
    for (const auto& [flag, method] : cases) {
        const auto outcome = parse_args({"verify", "array.txt", flag});
        ASSERT_EQ(outcome.status, ParseStatus::run) << flag;
        ASSERT_TRUE(outcome.args.has_value()) << flag;
        EXPECT_EQ(outcome.args->method, method) << flag;
    }
}

TEST(CliArgs, VerifyWithoutAMethodFlagLeavesItUnset) {
    const auto outcome = parse_args({"verify", "array.txt"});
    ASSERT_EQ(outcome.status, ParseStatus::run);
    ASSERT_TRUE(outcome.args.has_value());
    EXPECT_FALSE(outcome.args->method.has_value());
}

TEST(CliArgs, VerifyRejectsTwoDifferentMethodFlags) {
    const auto outcome = parse_args({"verify", "array.txt", "--index", "--reference"});
    EXPECT_EQ(outcome.status, ParseStatus::usage_error);
    EXPECT_NE(outcome.text.find("--index"), std::string::npos);
    EXPECT_NE(outcome.text.find("--reference"), std::string::npos);
}

TEST(CliArgs, VerifyParsesTheThreadsOption) {
    for (const std::string flag : {"-j", "--threads"}) {
        const auto outcome = parse_args({"verify", "array.txt", flag, "4"});
        ASSERT_EQ(outcome.status, ParseStatus::run) << flag;
        EXPECT_EQ(outcome.args->threads, 4U) << flag;
    }
    const auto unset = parse_args({"verify", "array.txt"});
    ASSERT_EQ(unset.status, ParseStatus::run);
    EXPECT_FALSE(unset.args->threads.has_value());
}

TEST(CliArgs, VerifyRejectsABadThreadsValue) {
    EXPECT_EQ(parse_args({"verify", "array.txt", "-j", "four"}).status, ParseStatus::usage_error);
    EXPECT_EQ(parse_args({"verify", "array.txt", "-j", "-1"}).status, ParseStatus::usage_error);
    EXPECT_EQ(parse_args({"verify", "array.txt", "-j"}).status, ParseStatus::usage_error);
    EXPECT_EQ(parse_args({"info", "array.txt", "-j", "2"}).status, ParseStatus::usage_error);
}

TEST(CliArgs, VerifyAcceptsTheSameMethodFlagTwice) {
    const auto outcome = parse_args({"verify", "array.txt", "--index", "--index"});
    ASSERT_EQ(outcome.status, ParseStatus::run);
    EXPECT_EQ(outcome.args->method, VerifyMethod::index);
}

TEST(CliArgs, VerifyParsesTheMissingTuplesOption) {
    for (const std::string flag : {"-o", "--missing-tuples"}) {
        const auto outcome = parse_args({"verify", "array.txt", flag, "report.txt"});
        ASSERT_EQ(outcome.status, ParseStatus::run);
        ASSERT_TRUE(outcome.args.has_value());
        ASSERT_TRUE(outcome.args->missing_tuples_path.has_value());
        EXPECT_EQ(*outcome.args->missing_tuples_path, "report.txt");
    }
}

TEST(CliArgs, VerifyRejectsAMissingTuplesFlagWithoutAValue) {
    const auto outcome = parse_args({"verify", "array.txt", "-o"});
    EXPECT_EQ(outcome.status, ParseStatus::usage_error);
}

TEST(CliArgs, InfoDoesNotAcceptTheFastFlagOrMissingTuplesOption) {
    EXPECT_EQ(parse_args({"info", "array.txt", "--fast"}).status, ParseStatus::usage_error);
    EXPECT_EQ(parse_args({"info", "array.txt", "--index"}).status, ParseStatus::usage_error);
    EXPECT_EQ(parse_args({"info", "array.txt", "--reference"}).status, ParseStatus::usage_error);
    EXPECT_EQ(
        parse_args({"info", "array.txt", "-o", "report.txt"}).status, ParseStatus::usage_error
    );
}

TEST(CliArgs, InfoParsesTheFile) {
    const auto outcome = parse_args({"info", "array.txt"});
    ASSERT_EQ(outcome.status, ParseStatus::run);
    ASSERT_TRUE(outcome.args.has_value());
    EXPECT_EQ(outcome.args->command, Subcommand::info);
    EXPECT_EQ(outcome.args->file, "array.txt");
}

TEST(CliArgs, InfoDoesNotAcceptAStrengthOption) {
    const auto outcome = parse_args({"info", "array.txt", "-t", "3"});
    EXPECT_EQ(outcome.status, ParseStatus::usage_error);
}

TEST(CliArgs, InfoHelpFlagPrintsHelpInsteadOfParsing) {
    const auto outcome = parse_args({"info", "--help"});
    EXPECT_EQ(outcome.status, ParseStatus::help);
    EXPECT_NE(outcome.text.find("covarray info"), std::string::npos);
}

} // namespace covarray::cli
