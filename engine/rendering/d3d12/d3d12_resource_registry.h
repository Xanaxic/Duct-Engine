#pragma once

#include "engine/rendering/d3d12/d3d12_descriptor_storage.h"
#include "engine/rendering/d3d12/d3d12_gpu_allocator.h"
#include "engine/rendering/d3d12/d3d12_pipeline.h"
#include "engine/rendering/d3d12/d3d12_root_signature.h"
#include "engine/rendering/d3d12/d3d12_shader.h"

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_shader.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <directx/d3d12.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace duct::rhi::d3d12 {

inline constexpr std::uint64_t kCopyOffsetAlignment = 512;
inline constexpr std::uint64_t kCopyRowPitchAlignment = 256;
inline constexpr std::uint64_t kPlacedResourceAlignment = 65536;

enum class RegistryRecordState : std::uint8_t {
    Free,
    Live,
    Destroyed,
    Retired,
};

struct BackendCapabilitySnapshot {
    std::uint32_t resourceBindingTier = 0;
    std::uint32_t rootSignatureVersionMajor = 1;
    std::uint32_t rootSignatureVersionMinor = 0;
    bool dxrSupported = false;
    bool inlineRayQuery = false;
    bool memoryBudgetSupported = false;
    std::string memoryBudgetDiagnostic;
    std::uint64_t copyOffsetAlignment = kCopyOffsetAlignment;
    std::uint64_t copyRowPitchAlignment = kCopyRowPitchAlignment;
    std::uint64_t placedBufferAlignment = kPlacedResourceAlignment;
    std::uint64_t placedTextureAlignment = kPlacedResourceAlignment;
    std::uint64_t backingBlockAlignment = kPlacedResourceAlignment;
    D3D12_RESOURCE_HEAP_TIER resourceHeapTier = D3D12_RESOURCE_HEAP_TIER_1;
    D3D_SHADER_MODEL shaderModel = D3D_SHADER_MODEL_5_1;
};

[[nodiscard]] constexpr bool SupportsInlineRayQuery(D3D12_RAYTRACING_TIER tier,
                                                    D3D_SHADER_MODEL model) noexcept {
    return tier >= D3D12_RAYTRACING_TIER_1_1 && model >= D3D_SHADER_MODEL_6_5;
}

struct RequiredCapabilitySet {
    std::uint32_t minResourceBindingTier = 0;
    std::uint32_t minRootSignatureVersionMajor = 1;
    std::uint32_t minRootSignatureVersionMinor = 0;
    bool requireDxr = false;
    bool requireMemoryBudget = false;
};

[[nodiscard]] auto QueryBackendCapabilities(ID3D12Device& device, const GpuAllocator& gpuAllocator)
    -> BackendCapabilitySnapshot;

[[nodiscard]] auto ValidateRequiredCapabilities(const BackendCapabilitySnapshot& capabilities,
                                                const RequiredCapabilitySet& requirements,
                                                const char* operation = nullptr) -> Result<void>;

[[nodiscard]] auto MakeRequiredDeviceCapabilities() noexcept -> RequiredCapabilitySet;

[[nodiscard]] auto ValidateRequiredDeviceCapabilities(const BackendCapabilitySnapshot& capabilities)
    -> Result<void>;

[[nodiscard]] auto MakeFeatureProfile(const BackendCapabilitySnapshot& capabilities = {}) noexcept
    -> FeatureProfile;

struct BufferRecord {
    std::uint32_t generation = 1;
    RegistryRecordState state = RegistryRecordState::Free;
    GpuFrontier retireFrontier{};
    GpuFrontier lastUseFrontier{};
    std::string debugName;
    BufferDesc desc{};
    BufferInfo info{};
    Microsoft::WRL::ComPtr<ID3D12Resource> resource{};
    std::byte* hostWriteMapping = nullptr;
    GpuAllocation allocation{};
    BackingBlockHandle backingBlock{};
    ResourceState currentState = ResourceState::Undefined;
    D3D12_RESOURCE_STATES nativeState = D3D12_RESOURCE_STATE_COMMON;
};

struct TextureRecord {
    std::uint32_t generation = 1;
    RegistryRecordState state = RegistryRecordState::Free;
    GpuFrontier retireFrontier{};
    GpuFrontier lastUseFrontier{};
    std::string debugName;
    TextureDesc desc{};
    TextureInfo info{};
    Microsoft::WRL::ComPtr<ID3D12Resource> resource{};
    GpuAllocation allocation{};
    BackingBlockHandle backingBlock{};
    ResourceState currentState = ResourceState::Undefined;
    D3D12_RESOURCE_STATES nativeState = D3D12_RESOURCE_STATE_COMMON;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtvHeap{};
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> dsvHeap{};
    D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
    D3D12_CPU_DESCRIPTOR_HANDLE dsv{};
    D3D12_CPU_DESCRIPTOR_HANDLE readOnlyDsv{};
    bool hasRtv = false;
    bool hasDsv = false;
};

struct SamplerRecord {
    std::uint32_t generation = 1;
    RegistryRecordState state = RegistryRecordState::Free;
    GpuFrontier retireFrontier{};
    std::string debugName;
    SamplerDesc desc{};
};

struct ShaderModuleRecord {
    std::uint32_t generation = 1;
    RegistryRecordState state = RegistryRecordState::Free;
    GpuFrontier retireFrontier{};
    std::string debugName;
    ShaderStage stage = ShaderStage::Vertex;
    ShaderBytecodeFormat format = ShaderBytecodeFormat::Undefined;
    ShaderModule module{};
};

struct BackingBlockRecord {
    std::uint32_t generation = 1;
    RegistryRecordState state = RegistryRecordState::Free;
    GpuFrontier retireFrontier{};
    std::string debugName;
    BackingBlockDesc desc{};
    GpuAllocation allocation{};
    std::uint32_t livePlacedResourceCount = 0;
    bool releaseRequested = false;
};

[[nodiscard]] auto ReleasePlacedBackingReference(BackingBlockRecord& backingRecord,
                                                 const char* operation) -> Result<void>;

struct BindGroupLayoutRecord {
    std::uint32_t generation = 1;
    RegistryRecordState state = RegistryRecordState::Free;
    GpuFrontier retireFrontier{};
    std::string debugName;
    std::vector<BindGroupLayoutEntry> bindings;
    std::shared_ptr<const BindGroupTablePlan> tables;
    DescriptorLayoutMode mode = DescriptorLayoutMode::Conventional;
};

struct BindGroupRecord {
    std::uint32_t generation = 1;
    RegistryRecordState state = RegistryRecordState::Free;
    GpuFrontier retireFrontier{};
    std::string debugName;
    BindGroupLayoutHandle layout{};
    GpuFrontier lastUseFrontier{};
    std::optional<std::uint32_t> indexedVersion;
    bool indexedPublished = false;
    struct DescriptorSlot {
        std::uint32_t binding = 0;
        std::uint32_t arrayElement = 0;
        BindingType type = BindingType::UniformBuffer;
        BufferHandle bufferHandle{};
        AccelerationStructureHandle accelerationStructure{};
        TextureHandle textureHandle{};
        SamplerHandle samplerHandle{};
        DescriptorAllocation view{};
        DescriptorAllocation sampler{};
        D3D12_SAMPLER_DESC samplerState{};

        bool hasView = false;
        bool hasSampler = false;
    };
    std::vector<DescriptorSlot> descriptors;
    std::vector<std::shared_ptr<SamplerDescriptorTable>> samplerTables;
};

struct PipelineLayoutRecord {
    std::uint32_t generation = 1;
    RegistryRecordState state = RegistryRecordState::Free;
    GpuFrontier retireFrontier{};
    GpuFrontier lastUseFrontier{};
    std::string debugName;
    std::vector<BindGroupLayoutHandle> bindGroupLayouts;
    std::vector<PushConstantRange> pushConstantRanges;
    RootSignature rootSignature{};
    RootSignaturePlan rootSignaturePlan{};
    core::Sha256Digest recipe;
};

struct GraphicsPipelineRecord {
    std::uint32_t generation = 2;
    RegistryRecordState state = RegistryRecordState::Free;
    GpuFrontier retireFrontier{};
    GpuFrontier lastUseFrontier{};
    std::string debugName;
    ShaderHandle vertexShader{};
    ShaderHandle fragmentShader{};
    PipelineHandle pipelineLayout{};
    Format colorAttachmentFormat = Format::Undefined;
    Format depthAttachmentFormat = Format::Undefined;
    bool depthWriteEnable = false;
    PrimitiveTopology topology = PrimitiveTopology::TriangleList;
    VertexBufferStrides vertexStrides{};
    std::uint32_t vertexSlots = 0;
    GraphicsPipeline pipeline{};
    bool prewarmed = false;
};

struct ComputePipelineRecord {
    std::uint32_t generation = 3;
    RegistryRecordState state = RegistryRecordState::Free;
    GpuFrontier retireFrontier{};
    GpuFrontier lastUseFrontier{};
    std::string debugName;
    PipelineHandle pipelineLayout{};
    Microsoft::WRL::ComPtr<ID3D12PipelineState> pipeline;
    bool prewarmed = false;
};

struct AccelerationStructureRecord {
    std::uint32_t generation = 1;
    RegistryRecordState state = RegistryRecordState::Free;
    GpuFrontier retireFrontier{};
    GpuFrontier lastUseFrontier{};
    std::string debugName;
    AccelerationStructureInfo info{};
    GpuResourceAllocation storage;
    ResourceState currentState = ResourceState::Undefined;
    D3D12_RESOURCE_STATES nativeState = D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE;
};

template <typename Handle, typename Record> class HandleRegistry {
  public:
    HandleRegistry(const char* handleKind, std::uint32_t generationSeed = 1,
                   std::uint32_t generationStep = 1)
        : handleKind_(handleKind), generationSeed_(generationSeed),
          generationStep_(generationStep) {}

    [[nodiscard]] auto Allocate(const char* debugName = nullptr,
                                std::uint32_t generationOverride = 0) -> Handle {
        std::uint32_t index = 0;
        if (!freeIndices_.empty()) {
            index = freeIndices_.back();
            freeIndices_.pop_back();
        } else {
            index = static_cast<std::uint32_t>(records_.size());
            Record record{};
            record.generation = generationSeed_;
            records_.push_back(std::move(record));
        }

        Record& record = records_[index];
        const std::uint32_t generation =
            record.generation == 0 ? generationSeed_ : record.generation;
        record = Record{};
        record.generation = generationOverride != 0 ? generationOverride : generation;
        record.state = RegistryRecordState::Live;
        record.retireFrontier = {};
        record.debugName = debugName != nullptr ? debugName : "";
        return Handle(index, record.generation);
    }

    void Destroy(Handle handle) noexcept {
        Record* record = FindMatchingRecord(handle);
        if (record == nullptr || record->state != RegistryRecordState::Live) {
            return;
        }

        record->state = RegistryRecordState::Destroyed;
        record->retireFrontier = {};
        AdvanceGeneration(*record);
        freeIndices_.push_back(handle.index);
    }

    [[nodiscard]] auto Retire(Handle handle, GpuFrontier retireFrontier,
                              const char* operation = nullptr) -> Result<void> {
        const char* context = operation != nullptr ? operation : "D3D12 registry retire";
        auto validation = ValidateLookup(handle, context);
        if (validation.IsErr()) {
            return validation;
        }
        if (retireFrontier.IsEmpty() || retireFrontier.deviceGeneration == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     std::string(context) +
                                         ": retirement requires a non-zero submitted frontier",
                                     duct::ErrorSubsystem::Rendering);
        }

        Record& record = records_[handle.index];
        record.state = RegistryRecordState::Retired;
        record.retireFrontier = retireFrontier;
        return Result<void>::Ok();
    }

    void ReleaseRetired(GpuFrontier completed) noexcept {
        for (std::uint32_t index = 0; index < records_.size(); ++index) {
            Record& record = records_[index];
            if (record.state != RegistryRecordState::Retired ||
                !Completed(completed, record.retireFrontier)) {
                continue;
            }
            record.state = RegistryRecordState::Destroyed;
            record.retireFrontier = {};
            AdvanceGeneration(record);
            freeIndices_.push_back(index);
        }
    }

    [[nodiscard]] auto Lookup(Handle handle, const char* operation)
        -> Result<std::reference_wrapper<Record>> {
        auto validation = ValidateLookup(handle, operation);
        if (validation.IsErr()) {
            return Result<std::reference_wrapper<Record>>::Err(std::move(validation).TakeError());
        }
        return Result<std::reference_wrapper<Record>>::Ok(std::ref(records_[handle.index]));
    }

    [[nodiscard]] auto Lookup(Handle handle, const char* operation) const
        -> Result<std::reference_wrapper<const Record>> {
        auto validation = ValidateLookup(handle, operation);
        if (validation.IsErr()) {
            return Result<std::reference_wrapper<const Record>>::Err(
                std::move(validation).TakeError());
        }
        return Result<std::reference_wrapper<const Record>>::Ok(std::cref(records_[handle.index]));
    }

    [[nodiscard]] auto Size() const noexcept -> std::uint32_t {
        return static_cast<std::uint32_t>(records_.size());
    }

    [[nodiscard]] auto WasReleased(Handle handle) const noexcept -> bool {
        return handle.IsValid() && handle.index < records_.size() &&
               records_[handle.index].generation != handle.generation;
    }

    template <typename Visitor> void ForEachRecord(Visitor&& visitor) {
        for (std::uint32_t index = 0; index < records_.size(); ++index) {
            visitor(index, records_[index]);
        }
    }

    template <typename Visitor> void ForEachRecord(Visitor&& visitor) const {
        for (std::uint32_t index = 0; index < records_.size(); ++index) {
            visitor(index, records_[index]);
        }
    }

  private:
    [[nodiscard]] auto FindMatchingRecord(Handle handle) noexcept -> Record* {
        if (!handle.IsValid() || handle.index >= records_.size()) {
            return nullptr;
        }
        Record& record = records_[handle.index];
        return record.generation == handle.generation ? &record : nullptr;
    }

    void AdvanceGeneration(Record& record) const noexcept {
        record.generation += generationStep_;
        if (record.generation == 0) {
            record.generation = generationSeed_;
        }
    }

    [[nodiscard]] auto ValidateLookup(Handle handle, const char* operation) const -> Result<void> {
        const char* context = operation != nullptr ? operation : "D3D12 registry lookup";
        if (!handle.IsValid()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     std::string(context) + ": invalid " + handleKind_ + " handle",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (handle.index >= records_.size()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     std::string(context) + ": stale or destroyed " + handleKind_ +
                                         " handle",
                                     duct::ErrorSubsystem::Rendering);
        }

        const Record& record = records_[handle.index];
        if (record.generation != handle.generation ||
            record.state == RegistryRecordState::Destroyed ||
            record.state == RegistryRecordState::Free) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     std::string(context) + ": stale or destroyed " + handleKind_ +
                                         " handle",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (record.state == RegistryRecordState::Retired) {
            const auto& values = record.retireFrontier.values;
            return Result<void>::Err(
                ErrorCode::InvalidData,
                std::string(context) + ": retired " + handleKind_ +
                    " handle is waiting for frontier=(" + std::to_string(values[0]) + "," +
                    std::to_string(values[1]) + "," + std::to_string(values[2]) + ")",
                duct::ErrorSubsystem::Rendering);
        }

        return Result<void>::Ok();
    }

    std::string handleKind_;
    std::uint32_t generationSeed_ = 1;
    std::uint32_t generationStep_ = 1;
    std::vector<Record> records_;
    std::vector<std::uint32_t> freeIndices_;
};

struct ResourceRegistries {
    HandleRegistry<BufferHandle, BufferRecord> buffers{"Buffer"};
    HandleRegistry<TextureHandle, TextureRecord> textures{"Texture"};
    HandleRegistry<SamplerHandle, SamplerRecord> samplers{"Sampler"};
    HandleRegistry<ShaderHandle, ShaderModuleRecord> shaderModules{"ShaderModule"};
    HandleRegistry<BackingBlockHandle, BackingBlockRecord> backingBlocks{"BackingBlock"};
    HandleRegistry<BindGroupLayoutHandle, BindGroupLayoutRecord> bindGroupLayouts{
        "BindGroupLayout"};
    HandleRegistry<BindGroupHandle, BindGroupRecord> bindGroups{"BindGroup"};
    // PipelineHandle is shared; generation residues separate layout, graphics and compute.
    HandleRegistry<PipelineHandle, PipelineLayoutRecord> pipelineLayouts{"PipelineLayout", 1, 4};
    HandleRegistry<PipelineHandle, GraphicsPipelineRecord> graphicsPipelines{"GraphicsPipeline", 2,
                                                                             4};
    HandleRegistry<PipelineHandle, ComputePipelineRecord> computePipelines{"ComputePipeline", 3, 4};
    HandleRegistry<AccelerationStructureHandle, AccelerationStructureRecord> accelerationStructures{
        "AccelerationStructure"};
};

} // namespace duct::rhi::d3d12
