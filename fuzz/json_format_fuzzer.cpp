#include "covarray/json_format.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>

// Same contract as the text parser's harness: any input gives a result or
// an Error, never UB, a crash or an exception.
extern "C" auto LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) -> int {
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    [[maybe_unused]] const auto result = covarray::read_json_format(text);
    return 0;
}
