#include "engine/core/core.h"
#include "engine/core/error/result.h"
#include "engine/platform/platform.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <cassert>
#include <string>
#include <string_view>

int main() {
    assert(std::string_view(duct::core::VersionString()) == "0.1.0");
    assert(std::string_view(duct::platform::BackendName()) == "SDL3");
    assert(std::string_view(duct::rhi::BackendName()) == "Vulkan");

    auto okResult = duct::Result<int>::Ok(42);
    assert(okResult.IsOk());
    assert(okResult.Unwrap() == 42);

    auto errorResult = duct::Result<std::string>::Err(duct::ErrorCode::Unknown, "expected");
    assert(errorResult.IsErr());
    assert(errorResult.GetError().message == "expected");

    return 0;
}
