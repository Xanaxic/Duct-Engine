#include "engine/core/core.h"
#include "engine/platform/platform.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <gtest/gtest.h>
#include <string_view>

TEST(Smoke, LinkedModulesExposeVersionAndBackendNames) {
    EXPECT_EQ(std::string_view(duct::core::VersionString()), "0.1.0");
    EXPECT_EQ(std::string_view(duct::platform::BackendName()), "SDL3");
    EXPECT_EQ(std::string_view(duct::rhi::BackendName(duct::rhi::Backend::Vulkan)), "Vulkan");
}
