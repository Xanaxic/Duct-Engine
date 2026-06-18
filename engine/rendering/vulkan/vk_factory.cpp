#include "vk_factory.h"

#include "vk_device.h"
#include "vk_instance.h"
#include "vk_physical_device.h"

#include "engine/platform/vulkan_surface.h"

#include <vulkan/vulkan.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace duct::rhi {

namespace {

[[nodiscard]] auto CreateAdapterEnumerationInstance() -> Result<vulkan::VulkanInstance> {
    const std::vector<const char*> extensions;
    return vulkan::VulkanInstance::Create("Duct Engine Adapter Enumeration", false, false,
                                          extensions);
}

[[nodiscard]] auto CreatePresentationQueryInstance(const platform::Window& window)
    -> Result<vulkan::VulkanInstance> {
    const auto extensions = platform::GetRequiredVulkanInstanceExtensions(window);
    return vulkan::VulkanInstance::Create("Duct Engine Presentation Query", false, false,
                                          extensions);
}

} // namespace

auto CreateVulkanDevice(const RHIConfig& config, const AdapterInfo& adapter,
                        const platform::Window& window) -> Result<std::unique_ptr<RHIDevice>> {
    auto deviceResult = vulkan::VulkanDevice::Create(config, adapter, window);
    if (deviceResult.IsErr()) {
        return Result<std::unique_ptr<RHIDevice>>::Err(deviceResult.GetError(),
                                                       std::string(deviceResult.GetMessage()));
    }

    std::unique_ptr<vulkan::VulkanDevice> vulkanDevice = std::move(deviceResult).Unwrap();
    return Result<std::unique_ptr<RHIDevice>>::Ok(std::move(vulkanDevice));
}

auto EnumerateVulkanAdapters() -> Result<std::vector<AdapterInfo>> {
    auto instanceResult = CreateAdapterEnumerationInstance();
    if (instanceResult.IsErr()) {
        return Result<std::vector<AdapterInfo>>::Err(instanceResult.GetError(),
                                                     std::string(instanceResult.GetMessage()));
    }

    auto instance = std::move(instanceResult).Unwrap();
    return vulkan::EnumeratePhysicalDeviceAdapters(instance.Get());
}

auto VulkanAdapterSupportsPresentation(const AdapterInfo& adapter, const platform::Window& window)
    -> Result<bool> {
    auto instanceResult = CreatePresentationQueryInstance(window);
    if (instanceResult.IsErr()) {
        return Result<bool>::Err(instanceResult.GetError(),
                                 std::string(instanceResult.GetMessage()));
    }

    auto instance = std::move(instanceResult).Unwrap();
    auto surfaceResult = platform::CreateVulkanSurface(instance.Get(), window);
    if (surfaceResult.IsErr()) {
        return Result<bool>::Err(surfaceResult.GetError(),
                                 std::string(surfaceResult.GetMessage()));
    }

    const VkSurfaceKHR surface = surfaceResult.Unwrap();
    auto supportResult = vulkan::PhysicalDeviceSupportsPresentation(instance.Get(), surface,
                                                                    adapter);
    vkDestroySurfaceKHR(instance.Get(), surface, nullptr);
    return supportResult;
}

} // namespace duct::rhi
