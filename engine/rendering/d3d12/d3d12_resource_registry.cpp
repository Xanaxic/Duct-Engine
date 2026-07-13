#include "d3d12_resource_registry.h"

#include "d3d12_gpu_allocator.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d12.h>

#ifdef GetMessage
#undef GetMessage
#endif

namespace duct::rhi::d3d12 {

namespace {

[[nodiscard]] auto RootSignatureVersionMajor(D3D_ROOT_SIGNATURE_VERSION version) noexcept
    -> std::uint32_t {
    switch (version) {
    case D3D_ROOT_SIGNATURE_VERSION_1_1:
        return 1;
    case D3D_ROOT_SIGNATURE_VERSION_1_0:
    default:
        return 1;
    }
}

[[nodiscard]] auto RootSignatureVersionMinor(D3D_ROOT_SIGNATURE_VERSION version) noexcept
    -> std::uint32_t {
    switch (version) {
    case D3D_ROOT_SIGNATURE_VERSION_1_1:
        return 1;
    case D3D_ROOT_SIGNATURE_VERSION_1_0:
    default:
        return 0;
    }
}

[[nodiscard]] auto RootSignatureVersionLess(const D3D12BackendCapabilitySnapshot& capabilities,
                                            const D3D12RequiredCapabilitySet& requirements)
    -> bool {
    if (capabilities.rootSignatureVersionMajor != requirements.minRootSignatureVersionMajor) {
        return capabilities.rootSignatureVersionMajor < requirements.minRootSignatureVersionMajor;
    }
    return capabilities.rootSignatureVersionMinor < requirements.minRootSignatureVersionMinor;
}

[[nodiscard]] auto RootSignatureVersionString(std::uint32_t major, std::uint32_t minor)
    -> std::string {
    return std::to_string(major) + "." + std::to_string(minor);
}

} // namespace

auto QueryD3D12BackendCapabilities(ID3D12Device& device, const D3D12GpuAllocator& gpuAllocator)
    -> D3D12BackendCapabilitySnapshot {
    D3D12BackendCapabilitySnapshot snapshot{};

    D3D12_FEATURE_DATA_D3D12_OPTIONS options{};
    if (SUCCEEDED(
            device.CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options)))) {
        snapshot.resourceBindingTier = static_cast<std::uint32_t>(options.ResourceBindingTier);
    }

    D3D12_FEATURE_DATA_ROOT_SIGNATURE rootSignature{};
    rootSignature.HighestVersion = D3D_ROOT_SIGNATURE_VERSION_1_1;
    if (FAILED(device.CheckFeatureSupport(D3D12_FEATURE_ROOT_SIGNATURE, &rootSignature,
                                          sizeof(rootSignature)))) {
        rootSignature.HighestVersion = D3D_ROOT_SIGNATURE_VERSION_1_0;
    }
    snapshot.rootSignatureVersionMajor = RootSignatureVersionMajor(rootSignature.HighestVersion);
    snapshot.rootSignatureVersionMinor = RootSignatureVersionMinor(rootSignature.HighestVersion);

    D3D12_FEATURE_DATA_D3D12_OPTIONS5 options5{};
    if (SUCCEEDED(device.CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &options5,
                                             sizeof(options5)))) {
        snapshot.dxrSupported = options5.RaytracingTier != D3D12_RAYTRACING_TIER_NOT_SUPPORTED;
    }

    const D3D12GpuBudgetSnapshot budget = gpuAllocator.SampleBudget();
    snapshot.memoryBudgetSupported = budget.supported;
    snapshot.memoryBudgetDiagnostic = budget.diagnostic;
    snapshot.copyOffsetAlignment = D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT;
    snapshot.copyRowPitchAlignment = D3D12_TEXTURE_DATA_PITCH_ALIGNMENT;
    snapshot.placedBufferAlignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
    snapshot.placedTextureAlignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
    snapshot.backingBlockAlignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;

    return snapshot;
}

auto ValidateD3D12RequiredCapabilities(const D3D12BackendCapabilitySnapshot& capabilities,
                                       const D3D12RequiredCapabilitySet& requirements,
                                       const char* operation) -> Result<void> {
    const std::string context =
        operation != nullptr ? operation : "D3D12 required capability validation";
    if (capabilities.resourceBindingTier < requirements.minResourceBindingTier) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 context + ": D3D12 resource binding tier " +
                                     std::to_string(capabilities.resourceBindingTier) +
                                     " is below required tier " +
                                     std::to_string(requirements.minResourceBindingTier),
                                 duct::ErrorSubsystem::Rendering);
    }
    if (RootSignatureVersionLess(capabilities, requirements)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            context + ": D3D12 root signature version " +
                RootSignatureVersionString(capabilities.rootSignatureVersionMajor,
                                           capabilities.rootSignatureVersionMinor) +
                " is below required version " +
                RootSignatureVersionString(requirements.minRootSignatureVersionMajor,
                                           requirements.minRootSignatureVersionMinor),
            duct::ErrorSubsystem::Rendering);
    }
    if (requirements.requireDxr && !capabilities.dxrSupported) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            context + ": D3D12 DXR support is required but the adapter does not expose it",
            duct::ErrorSubsystem::Rendering);
    }
    if (requirements.requireMemoryBudget && !capabilities.memoryBudgetSupported) {
        std::string message = context + ": D3D12 memory budget support is required but unavailable";
        if (!capabilities.memoryBudgetDiagnostic.empty()) {
            message += ": " + capabilities.memoryBudgetDiagnostic;
        }
        return Result<void>::Err(ErrorCode::InvalidData, std::move(message),
                                 duct::ErrorSubsystem::Rendering);
    }

    return Result<void>::Ok();
}

auto MakeD3D12DeviceCreateRequiredCapabilities() noexcept -> D3D12RequiredCapabilitySet {
    D3D12RequiredCapabilitySet requirements{};
    requirements.minRootSignatureVersionMajor = 1;
    requirements.minRootSignatureVersionMinor = 1;
    return requirements;
}

auto ValidateD3D12DeviceCreateRequiredCapabilities(
    const D3D12BackendCapabilitySnapshot& capabilities) -> Result<void> {
    return ValidateD3D12RequiredCapabilities(
        capabilities, MakeD3D12DeviceCreateRequiredCapabilities(), "D3D12Device::Create");
}

auto MakeD3D12FeatureProfile(const D3D12BackendCapabilitySnapshot& capabilities) noexcept
    -> RHIFeatureProfile {
    return RHIFeatureProfile{
        .backend = Backend::D3D12,
        .maxPushConstantBytes = 128,
        .maxBindGroups = 8,
        .supportsSeparateTextureSampler = false,
        .supportsCombinedImageSampler = true,
        .supportsDedicatedCopyQueue = false,
        .supportsBindless = false,
        .supportsDeviceLocalHostVisibleMemory = false,
        .supportsBufferDeviceAddress = false,
        .supportsAccelerationStructures = capabilities.dxrSupported,
        .supportsSparseTiledResources = false,
        .supportsTextureCompression = false,
        .supportsDefragRelocation = false,
        .supportsMemoryBudget = capabilities.memoryBudgetSupported,
        .limits =
            RHIDeviceLimits{
                .nonCoherentAtomSize = 1,
                .dynamicUniformBufferOffsetAlignment =
                    D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT,
                .dynamicStorageBufferOffsetAlignment = 1,
                .bufferCopyOffsetAlignment = capabilities.copyOffsetAlignment,
                .bufferCopyRowPitchAlignment = capabilities.copyRowPitchAlignment,
                .placedBufferAlignment = capabilities.placedBufferAlignment,
                .placedTextureAlignment = capabilities.placedTextureAlignment,
                .backingBlockAlignment = capabilities.backingBlockAlignment,
            },
    };
}

auto ReleaseD3D12PlacedResourceBackingReference(D3D12BackingBlockRecord& backingRecord,
                                                const char* operation) -> Result<void> {
    const std::string context =
        operation != nullptr ? operation : "D3D12 placed resource backing release";
    if (backingRecord.livePlacedResourceCount == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 context +
                                     ": backing block livePlacedResourceCount is already zero",
                                 duct::ErrorSubsystem::Rendering);
    }

    --backingRecord.livePlacedResourceCount;
    return Result<void>::Ok();
}

} // namespace duct::rhi::d3d12
