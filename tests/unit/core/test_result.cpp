#include "engine/core/error/result.h"

#include <gtest/gtest.h>

#include <string_view>

TEST(Result, StoresOkValue) {
    auto okResult = duct::Result<int>::Ok(42);

    ASSERT_TRUE(okResult.IsOk());
    EXPECT_FALSE(okResult.IsErr());
    EXPECT_EQ(okResult.Unwrap(), 42);
    EXPECT_EQ(okResult.UnwrapOr(7), 42);
}

TEST(Result, DoesNotCallFallbackForOkValue) {
    auto okResult = duct::Result<int>::Ok(42);
    bool fallbackCalled = false;

    const int fallbackValue = okResult.UnwrapOrElse([&fallbackCalled]() {
        fallbackCalled = true;
        return 9;
    });

    EXPECT_EQ(fallbackValue, 42);
    EXPECT_FALSE(fallbackCalled);
}

TEST(Result, StoresErrorCodeAndMessage) {
    auto errorResult = duct::Result<int>::Err(duct::ErrorCode::OutOfMemory, "out of memory");

    ASSERT_TRUE(errorResult.IsErr());
    EXPECT_FALSE(errorResult.IsOk());
    EXPECT_EQ(errorResult.GetError(), duct::ErrorCode::OutOfMemory);
    EXPECT_EQ(errorResult.GetMessage(), std::string_view("out of memory"));
    EXPECT_EQ(errorResult.UnwrapOr(5), 5);
}

TEST(Result, CallsFallbackForErrorValue) {
    auto errorResult = duct::Result<int>::Err(duct::ErrorCode::OutOfMemory, "out of memory");
    bool fallbackCalled = false;

    const int fallbackValue = errorResult.UnwrapOrElse([&fallbackCalled]() {
        fallbackCalled = true;
        return 11;
    });

    EXPECT_EQ(fallbackValue, 11);
    EXPECT_TRUE(fallbackCalled);
}

TEST(ResultVoid, StoresOkState) {
    auto okVoid = duct::Result<void>::Ok();

    ASSERT_TRUE(okVoid.IsOk());
    okVoid.Unwrap();
}

TEST(ResultVoid, StoresErrorCodeAndMessage) {
    auto errorVoid = duct::Result<void>::Err(duct::ErrorCode::FileNotFound, "missing");

    ASSERT_TRUE(errorVoid.IsErr());
    EXPECT_EQ(errorVoid.GetError(), duct::ErrorCode::FileNotFound);
    EXPECT_EQ(errorVoid.GetMessage(), std::string_view("missing"));
}
