#pragma once

#include "d3d12_descriptor_storage.h"
#include "d3d12_gpu_allocator.h"
#include "d3d12_pipeline.h"
#include "d3d12_root_signature.h"
#include "d3d12_shader.h"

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
#include <d3d12.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace duct::rhi::d3d12 {

inline constexpr std::uint64_t kD3D12CopyOffsetAlignment = 512;
inline constexpr std::uint64_t kD3D12CopyRowPitchAlignment = 256;
inline constexpr std::uint64_t kD3D12PlacedResourceAlignment = 65536;

enum class D3D12RegistryRecordState : std::uint8_t {
    Free,
    Live,
    Destroyed,
    Retired,
};

struct D3D12BackendCapabilitySnapshot {
    std::uint32_t resourceBindingTier = 0;
    std::uint32_t rootSignatureVersionMajor = 1;
    std::uint32_t rootSignatureVersionMinor = 0;
    bool dxrSupported = false;
    bool memoryBudgetSupported = false;
    std::string memoryBudgetDiagnostic;
    std::uint64_t copyOffsetAlignment = kD3D12CopyOffsetAlignment;
    std::uint64_t copyRowPitchAlignment = kD3D12CopyRowPitchAlignment;
    std::uint64_t placedBufferAlignment = kD3D12PlacedResourceAlignment;
    std::uint64_t placedTextureAlignment = kD3D12PlacedResourceAlignment;
    std::uint64_t backingBlockAlignment = kD3D12PlacedResourceAlignment;
};

struct D3D12RequiredCapabilitySet {
    std::uint32_t minResourceBindingTier = 0;
    std::uint32_t minRootSignatureVersionMajor = 1;
    std::uint32_t minRootSignatureVersionMinor = 0;
    bool requireDxr = false;
    bool requireMemoryBudget = false;
};

[[nodiscard]] auto QueryD3D12BackendCapabilities(ID3D12Device& device,
                                                 const D3D12GpuAllocator& gpuAllocator)
    -> D3D12BackendCapabilitySnapshot;

[[nodiscard]] auto
ValidateD3D12RequiredCapabilities(const D3D12BackendCapabilitySnapshot& capabilities,
                                  const D3D12RequiredCapabilitySet& requirements,
                                  const char* operation = nullptr) -> Result<void>;

[[nodiscard]] auto MakeD3D12DeviceCreateRequiredCapabilities() noexcept
    -> D3D12RequiredCapabilitySet;

[[nodiscard]] auto
ValidateD3D12DeviceCreateRequiredCapabilities(const D3D12BackendCapabilitySnapshot& capabilities)
    -> Result<void>;

[[nodiscard]] auto
MakeD3D12FeatureProfile(const D3D12BackendCapabilitySnapshot& capabilities = {}) noexcept
    -> RHIFeatureProfile;

struct D3D12BufferRecord {
    std::uint32_t generation = 1;
    D3D12RegistryRecordState state = D3D12RegistryRecordState::Free;
    GpuProgressValue retireProgress{};
    GpuProgressValue lastUseProgress{};
    std::string debugName;
    BufferDesc desc{};
    BufferInfo info{};
    Microsoft::WRL::ComPtr<ID3D12Resource> resource{};
    D3D12GpuAllocation allocation{};
    RhiBackingBlockHandle backingBlock{};
    ResourceState currentState = ResourceState::Undefined;
    D3D12_RESOURCE_STATES nativeState = D3D12_RESOURCE_STATE_COMMON;
};

struct D3D12TextureRecord {
    std::uint32_t generation = 1;
    D3D12RegistryRecordState state = D3D12RegistryRecordState::Free;
    GpuProgressValue retireProgress{};
    GpuProgressValue lastUseProgress{};
    std::string debugName;
    TextureDesc desc{};
    TextureInfo info{};
    Microsoft::WRL::ComPtr<ID3D12Resource> resource{};
    D3D12GpuAllocation allocation{};
    RhiBackingBlockHandle backingBlock{};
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

struct D3D12SamplerRecord {
    std::uint32_t generation = 1;
    D3D12RegistryRecordState state = D3D12RegistryRecordState::Free;
    GpuProgressValue retireProgress{};
    std::string debugName;
    SamplerDesc desc{};
};

struct D3D12ShaderModuleRecord {
    std::uint32_t generation = 1;
    D3D12RegistryRecordState state = D3D12RegistryRecordState::Free;
    GpuProgressValue retireProgress{};
    std::string debugName;
    ShaderStage stage = ShaderStage::Vertex;
    ShaderBytecodeFormat format = ShaderBytecodeFormat::Undefined;
    D3D12ShaderModule module{};
};

struct D3D12BackingBlockRecord {
    std::uint32_t generation = 1;
    D3D12RegistryRecordState state = D3D12RegistryRecordState::Free;
    GpuProgressValue retireProgress{};
    std::string debugName;
    RhiBackingBlockDesc desc{};
    D3D12GpuAllocation allocation{};
    std::uint32_t livePlacedResourceCount = 0;
    bool releaseRequested = false;
};

[[nodiscard]] auto
ReleaseD3D12PlacedResourceBackingReference(D3D12BackingBlockRecord& backingRecord,
                                           const char* operation) -> Result<void>;

struct D3D12BindGroupLayoutRecord {
    std::uint32_t generation = 1;
    D3D12RegistryRecordState state = D3D12RegistryRecordState::Free;
    GpuProgressValue retireProgress{};
    std::string debugName;
    std::vector<BindGroupLayoutEntry> bindings;
};

struct D3D12BindGroupRecord {
    std::uint32_t generation = 1;
    D3D12RegistryRecordState state = D3D12RegistryRecordState::Free;
    GpuProgressValue retireProgress{};
    std::string debugName;
    BindGroupLayoutHandle layout{};
    GpuProgressValue lastUseProgress{};
    struct DescriptorSlot {
        std::uint32_t binding = 0;
        BindingType type = BindingType::UniformBuffer;
        BufferHandle bufferHandle{};
        TextureHandle textureHandle{};
        SamplerHandle samplerHandle{};
        D3D12DescriptorAllocation view{};
        D3D12DescriptorAllocation sampler{};
        bool hasView = false;
        bool hasSampler = false;
    };
    std::vector<DescriptorSlot> descriptors;
};

struct D3D12PipelineLayoutRecord {
    std::uint32_t generation = 1;
    D3D12RegistryRecordState state = D3D12RegistryRecordState::Free;
    GpuProgressValue retireProgress{};
    GpuProgressValue lastUseProgress{};
    std::string debugName;
    std::vector<BindGroupLayoutHandle> bindGroupLayouts;
    std::vector<PushConstantRange> pushConstantRanges;
    D3D12RootSignature rootSignature{};
    D3D12RootSignaturePlan rootSignaturePlan{};
};

struct D3D12GraphicsPipelineRecord {
    std::uint32_t generation = 2;
    D3D12RegistryRecordState state = D3D12RegistryRecordState::Free;
    GpuProgressValue retireProgress{};
    GpuProgressValue lastUseProgress{};
    std::string debugName;
    ShaderHandle vertexShader{};
    ShaderHandle fragmentShader{};
    PipelineHandle pipelineLayout{};
    Format colorAttachmentFormat = Format::Undefined;
    Format depthAttachmentFormat = Format::Undefined;
    bool depthWriteEnable = false;
    PrimitiveTopology topology = PrimitiveTopology::TriangleList;
    std::uint32_t vertexStride = 0;
    D3D12GraphicsPipeline pipeline{};
};

struct D3D12AccelerationStructureRecord {
    std::uint32_t generation = 1;
    D3D12RegistryRecordState state = D3D12RegistryRecordState::Free;
    GpuProgressValue retireProgress{};
    std::string debugName;
    AccelerationStructureDesc desc{};
    AccelerationStructureInfo info{};
};

template <typename Handle, typename Record> class D3D12HandleRegistry {
  public:
    D3D12HandleRegistry(const char* handleKind, std::uint32_t generationSeed = 1,
                        std::uint32_t generationStep = 1)
        : handleKind_(handleKind), generationSeed_(generationSeed),
          generationStep_(generationStep) {}

    [[nodiscard]] auto Allocate(const char* debugName = nullptr) -> Handle {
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
        record.generation = generation;
        record.state = D3D12RegistryRecordState::Live;
        record.retireProgress = {};
        record.debugName = debugName != nullptr ? debugName : "";
        return Handle(index, record.generation);
    }

    void Destroy(Handle handle) noexcept {
        Record* record = FindMatchingRecord(handle);
        if (record == nullptr || record->state != D3D12RegistryRecordState::Live) {
            return;
        }

        record->state = D3D12RegistryRecordState::Destroyed;
        record->retireProgress = {};
        AdvanceGeneration(*record);
        freeIndices_.push_back(handle.index);
    }

    [[nodiscard]] auto Retire(Handle handle, GpuProgressValue retireProgress,
                              const char* operation = nullptr) -> Result<void> {
        const char* context = operation != nullptr ? operation : "D3D12 registry retire";
        auto validation = ValidateLookup(handle, context);
        if (validation.IsErr()) {
            return validation;
        }
        if (retireProgress.value == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     std::string(context) + ": retire progress must be non-zero",
                                     duct::ErrorSubsystem::Rendering);
        }

        Record& record = records_[handle.index];
        record.state = D3D12RegistryRecordState::Retired;
        record.retireProgress = retireProgress;
        return Result<void>::Ok();
    }

    void ReleaseRetired(GpuProgressValue completedProgress) noexcept {
        for (std::uint32_t index = 0; index < records_.size(); ++index) {
            Record& record = records_[index];
            if (record.state != D3D12RegistryRecordState::Retired ||
                record.retireProgress > completedProgress) {
                continue;
            }
            record.state = D3D12RegistryRecordState::Destroyed;
            record.retireProgress = {};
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
        const std::string context = operation != nullptr ? operation : "D3D12 registry lookup";
        if (!handle.IsValid()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     context + ": invalid " + handleKind_ + " handle",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (handle.index >= records_.size()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     context + ": stale or destroyed " + handleKind_ + " handle",
                                     duct::ErrorSubsystem::Rendering);
        }

        const Record& record = records_[handle.index];
        if (record.generation != handle.generation ||
            record.state == D3D12RegistryRecordState::Destroyed ||
            record.state == D3D12RegistryRecordState::Free) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     context + ": stale or destroyed " + handleKind_ + " handle",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (record.state == D3D12RegistryRecordState::Retired) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     context + ": retired " + handleKind_ +
                                         " handle is waiting for GPU progress=" +
                                         std::to_string(record.retireProgress.value),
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

struct D3D12ResourceRegistries {
    D3D12HandleRegistry<BufferHandle, D3D12BufferRecord> buffers{"Buffer"};
    D3D12HandleRegistry<TextureHandle, D3D12TextureRecord> textures{"Texture"};
    D3D12HandleRegistry<SamplerHandle, D3D12SamplerRecord> samplers{"Sampler"};
    D3D12HandleRegistry<ShaderHandle, D3D12ShaderModuleRecord> shaderModules{"ShaderModule"};
    D3D12HandleRegistry<RhiBackingBlockHandle, D3D12BackingBlockRecord> backingBlocks{
        "BackingBlock"};
    D3D12HandleRegistry<BindGroupLayoutHandle, D3D12BindGroupLayoutRecord> bindGroupLayouts{
        "BindGroupLayout"};
    D3D12HandleRegistry<BindGroupHandle, D3D12BindGroupRecord> bindGroups{"BindGroup"};
    D3D12HandleRegistry<PipelineHandle, D3D12PipelineLayoutRecord> pipelineLayouts{"PipelineLayout",
                                                                                   1, 2};
    D3D12HandleRegistry<PipelineHandle, D3D12GraphicsPipelineRecord> graphicsPipelines{
        "GraphicsPipeline", 2, 2};
    D3D12HandleRegistry<AccelerationStructureHandle, D3D12AccelerationStructureRecord>
        accelerationStructures{"AccelerationStructure"};
};

} // namespace duct::rhi::d3d12
