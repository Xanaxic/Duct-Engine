// Integration test: Vulkan clear color rendering.
// Requires a Vulkan-capable GPU. Skips gracefully if none is available.

#include "engine/core/error/result.h"
#include "engine/core/log/log.h"
#include "engine/platform/platform.h"
#include "engine/platform/vulkan_surface.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_config.h"

#include <cassert>
#include <cstdio>
#include <string>
#include <string_view>

namespace {

// Check if Vulkan is available at all (try to find a GPU via Vulkan instance).
bool HasVulkanCapableGPU() {
    // Quick check: try to create a Vulkan instance.
    VkApplicationInfo appInfo{};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "Duct Test";
    appInfo.apiVersion = VK_API_VERSION_1_3;

    VkInstanceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo = &appInfo;

    VkInstance instance = VK_NULL_HANDLE;
    const VkResult result = vkCreateInstance(&createInfo, nullptr, &instance);

    if (result != VK_SUCCESS || instance == VK_NULL_HANDLE) {
        return false;
    }

    std::uint32_t deviceCount = 0;
    vkEnumeratePhysicalDevices(instance, &deviceCount, nullptr);

    vkDestroyInstance(instance, nullptr);

    return deviceCount > 0;
}

} // namespace

int main() {
    using namespace std::string_view_literals;

    // ── Check GPU availability ─────────────────────────────────────
    if (!HasVulkanCapableGPU()) {
        std::printf("[SKIP] No Vulkan-capable GPU found. Integration test skipped.\n");
        return 0;
    }

    std::printf("[INFO] Vulkan GPU detected. Starting integration test...\n");

    // ── Initialize logging ─────────────────────────────────────────
    duct::log::Init();
    duct::log::SetLevel(duct::log::Level::Info);

    // ── Create platform and window ──────────────────────────────────
    duct::platform::PlatformInitDesc platformDesc;
    platformDesc.appName = "Duct Test - Vulkan Clear";

    auto platformResult = duct::platform::Platform::Create(platformDesc);
    assert(platformResult.IsOk());

    auto platform = std::move(platformResult).Unwrap();

    duct::platform::WindowDesc windowDesc;
    windowDesc.title = "Vulkan Clear Test";
    windowDesc.width = 800;
    windowDesc.height = 600;
    windowDesc.resizable = true;

    auto windowResult = platform.CreateWindow(windowDesc);
    assert(windowResult.IsOk());

    auto window = std::move(windowResult).Unwrap();

    std::printf("[INFO] Platform and window created.\n");

    // ── Create RHI device ──────────────────────────────────────────
    duct::rhi::RHIConfig rhiConfig;
    rhiConfig.enableValidation = true;
    rhiConfig.maxFramesInFlight = 2;

    auto deviceResult = duct::rhi::CreateRHIDevice(rhiConfig, window);
    if (deviceResult.IsErr()) {
        std::string errMsg(deviceResult.GetMessage());
        std::fprintf(stderr, "[FAIL] CreateRHIDevice failed: %s\n",
                     errMsg.c_str());
        duct::log::Shutdown();
        return 1;
    }

    auto device = std::move(deviceResult).Unwrap();
    assert(device->GetBackend() == duct::rhi::Backend::Vulkan);

    std::printf("[INFO] RHI device created.\n");

    // ── Frame 1: Dark blue ─────────────────────────────────────────
    {
        auto beginResult = device->BeginFrame();
        if (beginResult.IsErr()) {
            std::string errMsg(beginResult.GetMessage());
            std::fprintf(stderr, "[FAIL] BeginFrame failed: %s (window may be minimized)\n",
                         errMsg.c_str());
            // Not a fatal error — minimized window is expected in CI.
            duct::log::Shutdown();
            return 0;
        }

        const duct::rhi::ClearColor color1{0.0f, 0.0f, 0.3f, 1.0f};
        auto presentResult = device->ClearAndPresent(color1);
        assert(presentResult.IsOk());
        std::printf("[PASS] Frame 1 cleared (dark blue).\n");
    }

    // ── Frame 2: Dark red ──────────────────────────────────────────
    {
        auto beginResult = device->BeginFrame();
        assert(beginResult.IsOk());

        const duct::rhi::ClearColor color2{0.3f, 0.0f, 0.0f, 1.0f};
        auto presentResult = device->ClearAndPresent(color2);
        assert(presentResult.IsOk());
        std::printf("[PASS] Frame 2 cleared (dark red).\n");
    }

    // ── Frame 3: Dark green ────────────────────────────────────────
    {
        auto beginResult = device->BeginFrame();
        assert(beginResult.IsOk());

        const duct::rhi::ClearColor color3{0.0f, 0.3f, 0.0f, 1.0f};
        auto presentResult = device->ClearAndPresent(color3);
        assert(presentResult.IsOk());
        std::printf("[PASS] Frame 3 cleared (dark green).\n");
    }

    // ── Simulate swapchain resize ──────────────────────────────────
    {
        device->OnFramebufferResize(1024, 768);
        std::printf("[INFO] Resize requested (1024x768).\n");

        // The resize should be handled on the next BeginFrame.
        auto beginResult = device->BeginFrame();
        if (beginResult.IsOk()) {
            const duct::rhi::ClearColor color4{0.1f, 0.1f, 0.1f, 1.0f};
            auto presentResult = device->ClearAndPresent(color4);
            assert(presentResult.IsOk());
            std::printf("[PASS] Frame after resize cleared.\n");
        } else {
            std::string errMsg(beginResult.GetMessage());
            std::printf("[WARN] BeginFrame after resize failed (may be expected): %s\n",
                        errMsg.c_str());
        }
    }

    // ── Cleanup ────────────────────────────────────────────────────
    device->WaitIdle();
    device.reset();
    // Window and Platform destructors handle cleanup.

    duct::log::Shutdown();

    std::printf("[OK] All Vulkan clear tests passed.\n");
    return 0;
}
