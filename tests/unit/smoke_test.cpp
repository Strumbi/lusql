#include <gtest/gtest.h>

#include "lusql/version.h"

TEST(Smoke, VersionIsNotEmpty) {
    EXPECT_FALSE(lusql::version().empty());
}

TEST(Smoke, VersionMatchesProject) {
    EXPECT_EQ(lusql::version(), "0.1.0");
}
