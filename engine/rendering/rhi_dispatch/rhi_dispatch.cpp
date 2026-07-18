#include "engine/rendering/rhi/rhi_device.h"
#if defined(DUCT_RHI_D3D12_ADAPTER_QUERY_ENABLED)
#include "engine/rendering/d3d12/d3d12_factory.h"
#endif
#include "engine/rendering/vulkan/vk_factory.h"

#include <string>
#include <utility>
#include <vector>

namespace duct::rhi {

namespace {

#if !defined(DUCT_RHI_D3D12_ADAPTER_QUERY_ENABLED) || !defined(DUCT_RHI_D3D12_PRESENT_READY)
[[nodiscard]] auto D3D12UnavailableMessage() noexcept -> const char* {
#if defined(DUCT_RHI_D3D12_DISABLED)
    return "D3D12 backend is disabled in this build";
#elif defined(DUCT_RHI_D3D12_ADAPTER_QUERY_ENABLED)
    return "D3D12 backend is not present-ready in this build";
#else
    return "D3D12 backend is not implemented in this build";
#endif
}
#endif

} // namespace

auto EnumerateAdapters(Backend backend) -> Result<std::vector<AdapterInfo>> {
    switch (backend) {
    case Backend::Vulkan:
        return EnumerateVulkanAdapters();
    case Backend::D3D12:
#if defined(DUCT_RHI_D3D12_ADAPTER_QUERY_ENABLED)
        return EnumerateD3D12Adapters();
#else
        return Result<std::vector<AdapterInfo>>::Err(
            ErrorCode::BackendFailure, D3D12UnavailableMessage(), duct::ErrorSubsystem::Rendering);
#endif
    }
    return Result<std::vector<AdapterInfo>>::Err(ErrorCode::InvalidData,
                                                 "EnumerateAdapters: unknown backend",
                                                 duct::ErrorSubsystem::Rendering);
}

auto AdapterSupportsPresentation(const AdapterInfo& adapter, const platform::Window& window)
    -> Result<bool> {
    switch (adapter.backend) {
    case Backend::Vulkan:
        return VulkanAdapterSupportsPresentation(adapter, window);
    case Backend::D3D12:
#if defined(DUCT_RHI_D3D12_ADAPTER_QUERY_ENABLED)
        return D3D12AdapterSupportsPresentation(adapter, window);
#else
        return Result<bool>::Err(ErrorCode::BackendFailure, D3D12UnavailableMessage(),
                                 duct::ErrorSubsystem::Rendering);
#endif
    }
    return Result<bool>::Err(ErrorCode::InvalidData, "AdapterSupportsPresentation: unknown backend",
                             duct::ErrorSubsystem::Rendering);
}

auto CreateRHIDevice(const RHIConfig& config, const AdapterInfo& adapter,
                     const platform::Window& window) -> Result<std::unique_ptr<RHIDevice>> {
    switch (adapter.backend) {
    case Backend::Vulkan:
        return CreateVulkanDevice(config, adapter, window);
    case Backend::D3D12:
#if defined(DUCT_RHI_D3D12_PRESENT_READY)
        return CreateD3D12Device(config, adapter, window);
#else
        return Result<std::unique_ptr<RHIDevice>>::Err(
            ErrorCode::BackendFailure, D3D12UnavailableMessage(), duct::ErrorSubsystem::Rendering);
#endif
    }
    return Result<std::unique_ptr<RHIDevice>>::Err(ErrorCode::InvalidData,
                                                   "CreateRHIDevice: unknown backend",
                                                   duct::ErrorSubsystem::Rendering);
}

auto CreateRHIDevice(const RHIConfig& config, const platform::Window& window)
    -> Result<std::unique_ptr<RHIDevice>> {
    auto adaptersResult = EnumerateAdapters(config.preferredBackend);
    if (adaptersResult.IsErr()) {
        return Result<std::unique_ptr<RHIDevice>>::Err(std::move(adaptersResult).TakeError());
    }

    const auto& adapters = adaptersResult.Unwrap();
    std::vector<AdapterInfo> presentCapableAdapters;
    presentCapableAdapters.reserve(adapters.size());
    for (const AdapterInfo& adapter : adapters) {
        if (!adapter.supportsRequiredFeatures) {
            continue;
        }

        auto presentResult = AdapterSupportsPresentation(adapter, window);
        if (presentResult.IsErr()) {
            return Result<std::unique_ptr<RHIDevice>>::Err(std::move(presentResult).TakeError());
        }
        if (presentResult.Unwrap()) {
            presentCapableAdapters.push_back(adapter);
        }
    }

    auto selectedAdapter = SelectDefaultAdapter(presentCapableAdapters);
    if (selectedAdapter.IsErr()) {
        return Result<std::unique_ptr<RHIDevice>>::Err(
            std::move(selectedAdapter).TakeError().Code(),
            "CreateRHIDevice: no adapter supports the required features and presentation",
            duct::ErrorSubsystem::Rendering);
    }

    return CreateRHIDevice(config, selectedAdapter.Unwrap(), window);
}

} // namespace duct::rhi
