#include "engine/rendering/d3d12/d3d12_resource_registry.h"

#include "engine/rendering/d3d12/d3d12_gpu_allocator.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <directx/d3d12.h>

#ifdef GetMessage
#undef GetMessage
#endif

namespace duct::rhi::d3d12 {

namespace {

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

[[nodiscard]] auto RootSignatureVersionLess(const BackendCapabilitySnapshot& capabilities,
                                            const RequiredCapabilitySet& requirements) -> bool {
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

auto QueryBackendCapabilities(ID3D12Device& device, const GpuAllocator& gpuAllocator)
    -> BackendCapabilitySnapshot {
    BackendCapabilitySnapshot snapshot{};

    D3D12_FEATURE_DATA_D3D12_OPTIONS options{};
    if (SUCCEEDED(
            device.CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options)))) {
        snapshot.resourceBindingTier = static_cast<std::uint32_t>(options.ResourceBindingTier);
        snapshot.resourceHeapTier = options.ResourceHeapTier;
    }

    D3D12_FEATURE_DATA_ROOT_SIGNATURE rootSignature{};
    rootSignature.HighestVersion = D3D_ROOT_SIGNATURE_VERSION_1_1;
    if (FAILED(device.CheckFeatureSupport(D3D12_FEATURE_ROOT_SIGNATURE, &rootSignature,
                                          sizeof(rootSignature)))) {
        rootSignature.HighestVersion = D3D_ROOT_SIGNATURE_VERSION_1_0;
    }
    // D3D12 root signature versions queried here are 1.0 and 1.1; both have major version 1.
    snapshot.rootSignatureVersionMajor = 1;
    snapshot.rootSignatureVersionMinor = RootSignatureVersionMinor(rootSignature.HighestVersion);

    for (const auto requested : {D3D_SHADER_MODEL_6_5, D3D_SHADER_MODEL_6_0}) {
        D3D12_FEATURE_DATA_SHADER_MODEL model{requested};
        if (SUCCEEDED(
                device.CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &model, sizeof(model)))) {
            snapshot.shaderModel = model.HighestShaderModel;
            break;
        }
    }
    D3D12_FEATURE_DATA_D3D12_OPTIONS5 options5{};
    if (SUCCEEDED(device.CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &options5,
                                             sizeof(options5)))) {
        snapshot.dxrSupported = options5.RaytracingTier != D3D12_RAYTRACING_TIER_NOT_SUPPORTED;
        snapshot.inlineRayQuery =
            snapshot.dxrSupported &&
            SupportsInlineRayQuery(options5.RaytracingTier, snapshot.shaderModel);
    }

    snapshot.memoryBudgetSupported = gpuAllocator.SupportsBudgetQueries();
    if (!snapshot.memoryBudgetSupported)
        snapshot.memoryBudgetDiagnostic = "IDXGIAdapter3 is unavailable";
    snapshot.copyOffsetAlignment = D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT;
    snapshot.copyRowPitchAlignment = D3D12_TEXTURE_DATA_PITCH_ALIGNMENT;
    snapshot.placedBufferAlignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
    snapshot.placedTextureAlignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
    snapshot.backingBlockAlignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;

    return snapshot;
}

auto ValidateRequiredCapabilities(const BackendCapabilitySnapshot& capabilities,
                                  const RequiredCapabilitySet& requirements, const char* operation)
    -> Result<void> {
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

auto MakeRequiredDeviceCapabilities() noexcept -> RequiredCapabilitySet {
    RequiredCapabilitySet requirements{};
    requirements.minRootSignatureVersionMajor = 1;
    requirements.minRootSignatureVersionMinor = 1;
    return requirements;
}

auto ValidateRequiredDeviceCapabilities(const BackendCapabilitySnapshot& capabilities)
    -> Result<void> {
    return ValidateRequiredCapabilities(capabilities, MakeRequiredDeviceCapabilities(),
                                        "Device::Create");
}

auto MakeFeatureProfile(const BackendCapabilitySnapshot& capabilities) noexcept -> FeatureProfile {
    return FeatureProfile{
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
        .supportsTextureCompression = true,
        .supportsDefragRelocation = false,
        .supportsMemoryBudget = capabilities.memoryBudgetSupported,
        .supportsWireframeFill = true,
        .limits =
            DeviceLimits{
                .maxTexture2DDimension = D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION,
                .maxTexture2DArrayLayers = D3D12_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION,
                .maxTexture3DDimension = D3D12_REQ_TEXTURE3D_U_V_OR_W_DIMENSION,
                .maxStorageBufferRange = (1ULL << 27) * 16ULL,
                .nonCoherentAtomSize = 1,
                .dynamicUniformBufferOffsetAlignment =
                    D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT,
                .dynamicStorageBufferOffsetAlignment = 1,
                .bufferCopyOffsetAlignment = capabilities.copyOffsetAlignment,
                .bufferCopyRowPitchAlignment = capabilities.copyRowPitchAlignment,
                .textureUploadOffsetAlignment = D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT,
                .textureUploadRowPitchAlignment = D3D12_TEXTURE_DATA_PITCH_ALIGNMENT,
                .placedBufferAlignment = capabilities.placedBufferAlignment,
                .placedTextureAlignment = capabilities.placedTextureAlignment,
                .backingBlockAlignment = capabilities.backingBlockAlignment,
                // D3D12 requires feature level >= 11_0; every supported level guarantees 16x.
                .maxSamplerAnisotropy = static_cast<float>(D3D12_REQ_MAXANISOTROPY),
                .maxSamplerLodBias = D3D12_MIP_LOD_BIAS_MAX,
                .maxFragmentSamplers = capabilities.resourceBindingTier >= 2 ? 2048U : 16U,
                .maxFragmentSampledImages = capabilities.resourceBindingTier >= 2 ? 1000000U : 128U,
            },
    };
}

auto ReleasePlacedBackingReference(BackingBlockRecord& backingRecord, const char* operation)
    -> Result<void> {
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
