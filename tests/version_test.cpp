#include "covarray/covarray.hpp"

#include <gtest/gtest.h>

#include <format>
#include <string>

namespace covarray {

namespace {

TEST(Version, LibraryVersionMatchesTheHeaders) {
    EXPECT_EQ(std::string(version()), std::string(version_string));
}

TEST(Version, StringIsMajorMinorPatch) {
    EXPECT_EQ(
        std::string(version_string),
        std::format("{}.{}.{}", version_major, version_minor, version_patch)
    );
}

} // namespace

} // namespace covarray
