// The program tests/gdb/print_test.cmake debugs: builds a small covering
// array and a spec, then calls `inspect`, where gdb stops and prints them.

#include <covarray/covering_array.hpp>
#include <covarray/spec.hpp>

#include <cstdint>
#include <cstdlib>

namespace {

// Where gdb stops, with both arguments in scope. Does nothing: out of
// line (and the program is built with -O0) so that the breakpoint and the
// arguments survive.
[[gnu::noinline]] auto inspect(
    [[maybe_unused]] const covarray::CoveringArray& array,
    [[maybe_unused]] const covarray::Spec& spec
) -> void {}

} // namespace

auto main() -> int {
    // 12 rows, so the default covarray-max-rows (10) cuts the listing.
    covarray::CoveringArray array(12, 3);
    for (std::size_t row = 0; row < array.rows(); ++row) {
        for (std::size_t column = 0; column < array.columns(); ++column) {
            array[row, column] = static_cast<std::uint8_t>((row >> column) & 1U);
        }
    }
    const auto spec = covarray::Spec::create(2, {3, 2, 2});
    if (!spec) {
        return EXIT_FAILURE;
    }
    inspect(array, *spec);
    return EXIT_SUCCESS;
}
