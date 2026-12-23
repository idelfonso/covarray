// A minimal covarray consumer, shared by the examples in this directory:
// reads a covering array in the text format and checks it.
//
//   CA(4; 2, 3, 2): 4 rows, 3 binary columns, strength 2.

#include <covarray/covarray.hpp>
#include <covarray/text_format.hpp>
#include <covarray/verify.hpp>

#include <cstdio>

namespace {

constexpr const char* example_array = R"(4 3 2^3 2
0 0 0
0 1 1
1 0 1
1 1 0
)";

} // namespace

auto main() -> int {
    std::printf("covarray %s\n", covarray::version());
    const auto parsed = covarray::read_text_format(example_array);
    if (!parsed) {
        std::printf("parse error: %s\n", parsed.error().message.c_str());
        return 1;
    }
    const auto result = covarray::verify_fast(parsed->array, parsed->spec);
    if (!result) {
        std::printf("cannot verify: %s\n", result.error().message.c_str());
        return 1;
    }
    std::printf("covering: %s\n", result->is_covering() ? "yes" : "no");
    return result->is_covering() ? 0 : 1;
}
