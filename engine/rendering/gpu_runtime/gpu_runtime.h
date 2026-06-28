#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <cstdint>
#include <memory>

namespace duct::gpu_runtime {

enum class GpuAllocationResourceKind : std::uint8_t {
    Unknown,
    StagingChunk,
    ReadbackChunk,
    PlacedTransientBuffer,
    PlacedTransientTexture,
    AccelerationStructure,
    AccelerationStructureScratch,
    TiledTexture,
    VirtualTexture,
};

enum class GpuAllocationUsage : std::uint32_t {
    None = 0,
    ShaderRead = 1 << 0,
    ShaderWrite = 1 << 1,
    TransferSrc = 1 << 2,
    TransferDst = 1 << 3,
    Staging = 1 << 4,
    Readback = 1 << 5,
    DeviceAddressable = 1 << 6,
    AccelerationStructureInput = 1 << 7,
    AccelerationStructureScratch = 1 << 8,
    AccelerationStructureOutput = 1 << 9,
    TransientAliasable = 1 << 10,
};

[[nodiscard]] constexpr auto operator|(GpuAllocationUsage a, GpuAllocationUsage b) noexcept
    -> GpuAllocationUsage {
    return static_cast<GpuAllocationUsage>(static_cast<std::uint32_t>(a) |
                                           static_cast<std::uint32_t>(b));
}

[[nodiscard]] constexpr auto operator&(GpuAllocationUsage a, GpuAllocationUsage b) noexcept
    -> GpuAllocationUsage {
    return static_cast<GpuAllocationUsage>(static_cast<std::uint32_t>(a) &
                                           static_cast<std::uint32_t>(b));
}

[[nodiscard]] constexpr auto HasAnyFlag(GpuAllocationUsage value, GpuAllocationUsage flag) noexcept
    -> bool {
    return (value & flag) != GpuAllocationUsage::None;
}

enum class DescriptorScope : std::uint8_t {
    Global,
    Frame,
    Transient,
};

enum class DescriptorKind : std::uint8_t {
    UniformBuffer,
    StorageBuffer,
    SampledTexture,
    StorageTexture,
    Sampler,
};

enum class BindlessResourceKind : std::uint8_t {
    SampledTexture,
    StorageTexture,
    Buffer,
    Sampler,
};

enum class UploadPath : std::uint8_t {
    StagingCopy,
    DirectWriteDeviceLocalHostVisible,
};

enum class GpuTicketState : std::uint8_t {
    Staged,
    Submitted,
    WaitingForGpu,
    Resident,
    Ready,
    Consumed,
    Failed,
};

enum class GpuMemoryPressureLevel : std::uint8_t {
    Normal,
    Warning,
    Critical,
    OutOfBudget,
};

struct GpuAllocationHandle {
    static constexpr std::uint32_t kInvalidIndex = 0xFFFFFFFF;

    std::uint32_t index = kInvalidIndex;
    std::uint32_t generation = 0;
    GpuAllocationResourceKind kind = GpuAllocationResourceKind::Unknown;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return index != kInvalidIndex; }
    explicit operator bool() const noexcept { return IsValid(); }
    [[nodiscard]] auto operator==(const GpuAllocationHandle& other) const noexcept -> bool {
        return index == other.index && generation == other.generation && kind == other.kind;
    }
};

struct DescriptorAllocation {
    static constexpr std::uint32_t kInvalidIndex = 0xFFFFFFFF;

    std::uint32_t index = kInvalidIndex;
    std::uint32_t generation = 0;
    DescriptorScope scope = DescriptorScope::Global;
    DescriptorKind kind = DescriptorKind::UniformBuffer;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return index != kInvalidIndex; }
    explicit operator bool() const noexcept { return IsValid(); }
    [[nodiscard]] auto operator==(const DescriptorAllocation& other) const noexcept -> bool {
        return index == other.index && generation == other.generation && scope == other.scope &&
               kind == other.kind;
    }
};

struct BindlessSlotHandle {
    static constexpr std::uint32_t kInvalidIndex = 0xFFFFFFFF;

    std::uint32_t index = kInvalidIndex;
    std::uint32_t generation = 0;
    BindlessResourceKind kind = BindlessResourceKind::SampledTexture;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return index != kInvalidIndex; }
    explicit operator bool() const noexcept { return IsValid(); }
    [[nodiscard]] auto operator==(const BindlessSlotHandle& other) const noexcept -> bool {
        return index == other.index && generation == other.generation && kind == other.kind;
    }
};

struct GpuUploadTicket {
    static constexpr std::uint32_t kInvalidIndex = 0xFFFFFFFF;

    std::uint32_t index = kInvalidIndex;
    std::uint32_t generation = 0;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return index != kInvalidIndex; }
    explicit operator bool() const noexcept { return IsValid(); }
    [[nodiscard]] auto operator==(const GpuUploadTicket& other) const noexcept -> bool {
        return index == other.index && generation == other.generation;
    }
};

struct GpuReadbackTicket {
    static constexpr std::uint32_t kInvalidIndex = 0xFFFFFFFF;

    std::uint32_t index = kInvalidIndex;
    std::uint32_t generation = 0;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return index != kInvalidIndex; }
    explicit operator bool() const noexcept { return IsValid(); }
    [[nodiscard]] auto operator==(const GpuReadbackTicket& other) const noexcept -> bool {
        return index == other.index && generation == other.generation;
    }
};

struct DescriptorWriteToken {
    DescriptorAllocation allocation{};
    std::uint32_t writeGeneration = 0;
};

struct GpuAllocationDesc {
    std::uint64_t size = 0;
    std::uint64_t alignment = 1;
    rhi::GpuMemoryDomain domain = rhi::GpuMemoryDomain::DeviceLocal;
    GpuAllocationUsage usage = GpuAllocationUsage::None;
    GpuAllocationResourceKind resourceKind = GpuAllocationResourceKind::Unknown;
    rhi::GpuMemoryBudgetClass budgetClass = rhi::GpuMemoryBudgetClass::Default;
    rhi::RhiBackingBlockHandle backingBlock{};
    std::uint64_t backingOffset = 0;
    const char* debugName = nullptr;
};

struct DescriptorSlotDesc {
    DescriptorScope scope = DescriptorScope::Global;
    DescriptorKind kind = DescriptorKind::UniformBuffer;
    const char* debugName = nullptr;
};

struct BindlessSlotDesc {
    BindlessResourceKind kind = BindlessResourceKind::SampledTexture;
    const char* debugName = nullptr;
};

struct DescriptorPoolCapacities {
    std::uint32_t global = 1024;
    std::uint32_t frame = 1024;
    std::uint32_t transient = 1024;
};

struct BindlessTableCapacities {
    std::uint32_t sampledTextures = 1024;
    std::uint32_t storageTextures = 1024;
    std::uint32_t buffers = 1024;
    std::uint32_t samplers = 1024;
};

struct GpuRuntimeLedgerSnapshot {
    std::uint32_t runtimeAllocationCount = 0;
    std::uint32_t committedRhiResourceMirrorCount = 0;
    std::uint64_t liveRuntimeAllocationBytes = 0;
    std::uint32_t descriptorLiveCount = 0;
    std::uint32_t descriptorRetiredCount = 0;
    DescriptorPoolCapacities descriptorCapacities{};
    DescriptorPoolCapacities descriptorHighWaterMarks{};
    std::uint32_t bindlessLiveCount = 0;
    std::uint32_t bindlessRetiredCount = 0;
    BindlessTableCapacities bindlessCapacities{};
    BindlessTableCapacities bindlessHighWaterMarks{};
    std::uint32_t uploadTicketCount = 0;
    std::uint32_t readbackTicketCount = 0;
    GpuMemoryPressureLevel pressureLevel = GpuMemoryPressureLevel::Normal;
};

struct GpuRuntimeCreateDesc {
    rhi::RHIDevice* device = nullptr;
    const char* debugName = nullptr;
    DescriptorPoolCapacities descriptorPools{};
    BindlessTableCapacities bindlessTables{};
    GpuMemoryPressureLevel deterministicPressureLevel = GpuMemoryPressureLevel::Normal;
};

class GpuRuntime {
  public:
    GpuRuntime() noexcept = default;
    GpuRuntime(GpuRuntime&&) noexcept = default;
    auto operator=(GpuRuntime&&) noexcept -> GpuRuntime& = default;
    GpuRuntime(const GpuRuntime&) = delete;
    auto operator=(const GpuRuntime&) -> GpuRuntime& = delete;

    [[nodiscard]] static auto Create(const GpuRuntimeCreateDesc& desc) -> Result<GpuRuntime>;

    [[nodiscard]] auto GetDevice() const noexcept -> rhi::RHIDevice&;
    [[nodiscard]] auto DebugName() const noexcept -> const char*;

    [[nodiscard]] auto TrackAllocation(const GpuAllocationDesc& desc)
        -> Result<GpuAllocationHandle>;
    [[nodiscard]] auto ReleaseAllocation(GpuAllocationHandle handle) -> Result<void>;

    [[nodiscard]] auto AllocateDescriptor(const DescriptorSlotDesc& desc)
        -> Result<DescriptorAllocation>;
    [[nodiscard]] auto BeginDescriptorWrite(DescriptorAllocation allocation)
        -> Result<DescriptorWriteToken>;
    [[nodiscard]] auto CommitDescriptorWrite(DescriptorWriteToken token) -> Result<void>;
    [[nodiscard]] auto RetireDescriptor(DescriptorAllocation allocation,
                                        rhi::GpuRetirementToken token) -> Result<void>;

    [[nodiscard]] auto AllocateBindlessSlot(const BindlessSlotDesc& desc)
        -> Result<BindlessSlotHandle>;
    [[nodiscard]] auto UpdateBindlessSlot(BindlessSlotHandle handle) -> Result<void>;
    [[nodiscard]] auto FreeBindlessSlot(BindlessSlotHandle handle, rhi::GpuRetirementToken token)
        -> Result<void>;

    [[nodiscard]] auto AcquireSampler(const rhi::SamplerDesc& desc) -> Result<rhi::SamplerHandle>;
    [[nodiscard]] auto ReleaseSampler(rhi::SamplerHandle handle, rhi::GpuRetirementToken token)
        -> Result<void>;

    [[nodiscard]] auto StageUpload(UploadPath path, std::uint64_t size, const char* debugName)
        -> Result<GpuUploadTicket>;
    [[nodiscard]] auto AdvanceUploadSubmittedFromWorker(GpuUploadTicket ticket,
                                                        rhi::GpuRetirementToken token)
        -> Result<void>;
    [[nodiscard]] auto AdvanceUploadSubmittedByRenderOwner(GpuUploadTicket ticket,
                                                           rhi::GpuRetirementToken token)
        -> Result<void>;
    [[nodiscard]] auto MarkUploadResident(GpuUploadTicket ticket) -> Result<void>;
    [[nodiscard]] auto GetUploadState(GpuUploadTicket ticket) const -> Result<GpuTicketState>;

    [[nodiscard]] auto EnqueueReadback(std::uint64_t size, const char* debugName)
        -> Result<GpuReadbackTicket>;
    [[nodiscard]] auto SubmitReadback(GpuReadbackTicket ticket, rhi::GpuRetirementToken token)
        -> Result<void>;
    [[nodiscard]] auto MarkReadbackReady(GpuReadbackTicket ticket) -> Result<void>;
    [[nodiscard]] auto ConsumeReadback(GpuReadbackTicket ticket) -> Result<void>;

    void CollectRetired();

    [[nodiscard]] auto CaptureLedgerSnapshot() const -> GpuRuntimeLedgerSnapshot;

  private:
    struct State;

    explicit GpuRuntime(const GpuRuntimeCreateDesc& desc);

    std::shared_ptr<State> state_;
};

} // namespace duct::gpu_runtime
