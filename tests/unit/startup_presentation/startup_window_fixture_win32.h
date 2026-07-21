#pragma once

#if defined(DUCT_PLATFORM_WINDOWS)

#include <gtest/gtest.h>

namespace duct::startup_presentation::test {

class StartupWindowWin32Fixture : public ::testing::Test {
  protected:
    static void SetUpTestSuite();
    static void TearDownTestSuite();
};

} // namespace duct::startup_presentation::test

#endif
