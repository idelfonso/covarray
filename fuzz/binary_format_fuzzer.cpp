#include "covarray/binary_format.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string_view>

// Same contract as the text parser's harness: any input gives a result or
// an Error, never UB/a crash. The binary format also has exactly one
// spelling per array, so a file that loads must be written back unchanged.
extern "C" auto LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) -> int {
    const std::string_view bytes(reinterpret_cast<const char*>(data), size);
    const auto result = covarray::read_binary_format(bytes);
    if (result && covarray::write_binary_format(result->array, result->spec) != bytes) {
        std::abort();
    }
    return 0;
}
