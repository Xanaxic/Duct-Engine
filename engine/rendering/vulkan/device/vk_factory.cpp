#include "engine/rendering/vulkan/vk_factory.h"

#include "engine/rendering/vulkan/vk_device.h"
#include "engine/rendering/vulkan/vk_physical_device.h"
#include "vk_instance.h"

#include "engine/core/error/result_macros.h"
#include "engine/platform/vulkan_surface.h"

#include <vulkan/vulkan.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace duct::rhi {

namespace {

[[nodiscard]] auto CreateAdapterEnumerationInstance() -> Result<vulkan::Instance> {
    const std::vector<const char*> extensions;
    return vulkan::Instance::Create("Duct Engine Adapter Enumeration", ValidationPolicy::Disabled,
                                    false, extensions);
}

[[nodiscard]] auto CreatePresentationQueryInstance(const platform::Window& window)
    -> Result<vulkan::Instance> {
    const auto extensions = platform::GetRequiredVulkanInstanceExtensions(window);
    return vulkan::Instance::Create("Duct Engine Presentation Query", ValidationPolicy::Disabled,
                                    false, extensions);
}

} // namespace

auto CreateVulkanDevice(const Config& config, const AdapterInfo& adapter,
                        const platform::Window& window) -> Result<DeviceCreateResult> {
    auto deviceResult = vulkan::Device::Create(config, adapter, window);
    if (deviceResult.IsErr()) {
        return Result<DeviceCreateResult>::Err(std::move(deviceResult).TakeError());
    }
    return Result<DeviceCreateResult>::Ok(std::move(deviceResult).Unwrap());
}

auto EnumerateVulkanAdapters() -> Result<std::vector<AdapterInfo>> {
    DUCT_TRY_ASSIGN(auto instance, CreateAdapterEnumerationInstance());
    return vulkan::EnumeratePhysicalDeviceAdapters(instance.Get());
}

auto VulkanAdapterSupportsPresentation(const AdapterInfo& adapter, const platform::Window& window)
    -> Result<bool> {
    DUCT_TRY_ASSIGN(auto instance, CreatePresentationQueryInstance(window));
    auto surfaceResult = platform::CreateVulkanSurface(instance.Get(), window);
    if (surfaceResult.IsErr()) {
        return Result<bool>::Err(std::move(surfaceResult).TakeError());
    }

    const VkSurfaceKHR surface = surfaceResult.Unwrap();
    auto supportResult =
        vulkan::PhysicalDeviceSupportsPresentation(instance.Get(), surface, adapter);
    vkDestroySurfaceKHR(instance.Get(), surface, nullptr);
    return supportResult;
}

} // namespace duct::rhi
