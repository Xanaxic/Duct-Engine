#include "engine/core/error/assert.h"

#include <gtest/gtest.h>

TEST(Assert, VerifyFalseReportsButKeepsExecutionAlive) {
    DUCT_ASSERT(true, "assert true should not fail");

    int progress = 0;
    DUCT_VERIFY(true, "verify true should pass");
    progress = 1;

    // DUCT_VERIFY should report warning but keep execution alive.
    DUCT_VERIFY(false, "verify false should not abort");
    progress = 2;

    EXPECT_EQ(progress, 2);
}
