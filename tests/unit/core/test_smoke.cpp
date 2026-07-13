#include "engine/core/core.h"
#include "engine/core/error/result.h"
#include "engine/platform/platform.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <gtest/gtest.h>
#include <string>
#include <string_view>

TEST(Smoke, MigratedCases) {
    EXPECT_TRUE(std::string_view(duct::core::VersionString()) == "0.1.0");
    EXPECT_TRUE(std::string_view(duct::platform::BackendName()) == "SDL3");
    EXPECT_TRUE(std::string_view(duct::rhi::BackendName(duct::rhi::Backend::Vulkan)) == "Vulkan");
    auto okResult = duct::Result<int>::Ok(42);
    ASSERT_TRUE(okResult.IsOk());
    EXPECT_TRUE(okResult.Unwrap() == 42);
    auto errorResult = duct::Result<std::string>::Err(duct::ErrorCode::InvalidData, "expected",
                                                      duct::ErrorSubsystem::Core);
    EXPECT_TRUE(errorResult.IsErr());
    EXPECT_TRUE(errorResult.GetError().Message() == "expected");
}
