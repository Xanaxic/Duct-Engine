#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace duct::frame_graph {

class FrameGraphBuilder;

enum class PassType : std::uint8_t {
    Graphics,
    Compute,
    Copy,
};

using ResourceHandle = std::uint32_t;
using FrameResourceId = ResourceHandle;
constexpr ResourceHandle kInvalidResourceHandle = 0xFFFFFFFF;
constexpr std::uint32_t kInvalidPassIndex = 0xFFFFFFFF;
constexpr std::uint32_t kInvalidFrameSlot = 0xFFFFFFFF;
constexpr std::uint32_t kInvalidResourceIndex = 0xFFFFFFFF;

enum class FrameAccessIntent : std::uint8_t {
    Read,
    Write,
};

enum class FrameAccessStage : std::uint8_t {
    Unknown,
    VertexShader,
    FragmentShader,
    ComputeShader,
    ColorAttachment,
    DepthStencilAttachment,
    Transfer,
};

enum class FrameQueueIntent : std::uint8_t {
    Unknown,
    Graphics,
    Compute,
    Copy,
};

enum class ImportedResourceOwnership : std::uint8_t {
    Unknown,
    Swapchain,
    ExternalOwner,
};

enum class FrameResourceLifetime : std::uint8_t {
    Transient,
    ImportedPersistent,
    ImportedCurrentFrame,
    HistoryPersistent,
    Scratch,
};

enum class FrameOutputKind : std::uint8_t {
    None,
    Swapchain,
    Viewport,
    Offscreen,
    Capture,
};

enum class FrameOutputPolicy : std::uint8_t {
    None,
    DirectPresent,
    SameFrame,
    OneFrameLatencyViewport,
};

enum class FrameGraphValidationErrorCode : std::uint8_t {
    UndeclaredResource,
    ConflictingDeclaration,
    InvalidImportedOwnership,
    InvalidExtent,
    InvalidOutputPolicy,
    StaleOutput,
    MissingAccessIntent,
    ReadBeforeWrite,
    MissingFinalState,
    QueueHazard,
    InvalidScratchLifetime,
};

struct FrameGraphValidationError {
    FrameGraphValidationErrorCode code = FrameGraphValidationErrorCode::UndeclaredResource;
    ResourceHandle resource = kInvalidResourceHandle;
    std::string passName;
    std::string message;
};

struct FrameGraphTextureDesc {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    rhi::Format format = rhi::Format::Undefined;
    rhi::ResourceState initialState = rhi::ResourceState::Undefined;
    const char* debugName = nullptr;
    ImportedResourceOwnership importedOwnership = ImportedResourceOwnership::Unknown;
    FrameResourceLifetime lifetime = FrameResourceLifetime::Transient;
    FrameOutputKind outputKind = FrameOutputKind::None;
    FrameOutputPolicy outputPolicy = FrameOutputPolicy::None;
    std::uint64_t frameSerial = 0;
    std::uint32_t frameSlot = kInvalidFrameSlot;
    std::uint64_t extentSerial = 0;
    std::uint64_t lastProducedFrameSerial = 0;
    std::uint64_t lastProducedExtentSerial = 0;
};

using FrameTextureDesc = FrameGraphTextureDesc;

struct FrameGraphBufferDesc {
    std::uint64_t sizeBytes = 0;
    rhi::BufferUsage usage = rhi::BufferUsage::None;
    rhi::MemoryUsage memoryUsage = rhi::MemoryUsage::GpuOnly;
    rhi::ResourceState initialState = rhi::ResourceState::Undefined;
    const char* debugName = nullptr;
    ImportedResourceOwnership importedOwnership = ImportedResourceOwnership::Unknown;
    FrameResourceLifetime lifetime = FrameResourceLifetime::Transient;
    std::uint64_t frameSerial = 0;
    std::uint32_t frameSlot = kInvalidFrameSlot;
};

using FrameBufferDesc = FrameGraphBufferDesc;

struct AccelerationStructureResourceDesc {
    std::uint64_t sizeBytes = 0;
    const char* debugName = nullptr;
};

struct ScratchBufferLifetime {
    std::uint64_t sizeBytes = 0;
    const char* debugName = nullptr;
};

enum class FrameGraphResourceKind : std::uint8_t {
    ImportedBackbuffer,
    ImportedTexture,
    TransientTexture,
    ImportedBuffer,
    TransientBuffer,
    HistoryTexture,
    HistoryBuffer,
    AccelerationStructure,
    ScratchBuffer,
};

enum class FrameGraphUseKind : std::uint8_t {
    Read,
    Write,
    ColorAttachment,
    DepthAttachment,
    DepthReadAttachment,
    AccelerationStructureBuild,
    AccelerationStructureUpdate,
    AccelerationStructureRead,
};

enum class FrameResourceState : std::uint16_t {
    Undefined,
    Common,
    Present,
    CopySrc,
    CopyDst,
    VertexBuffer,
    IndexBuffer,
    UniformBuffer,
    ShaderRead,
    ShaderWrite,
    ColorAttachment,
    DepthWrite,
    DepthRead,
    ResolveSrc,
    ResolveDst,
    AccelerationStructureBuild,
    AccelerationStructureRead,
    Scratch,
};

struct HistoryResourceDesc {
    bool initialized = false;
    FrameResourceState initialState = FrameResourceState::Common;
    std::uint64_t lastProducedFrameSerial = 0;
    std::uint64_t lastProducedExtentSerial = 0;
};

struct FrameGraphResourceUse {
    ResourceHandle resource = kInvalidResourceHandle;
    FrameResourceState state = FrameResourceState::Undefined;
    FrameGraphUseKind kind = FrameGraphUseKind::Read;
    FrameAccessIntent intent = FrameAccessIntent::Read;
    FrameAccessStage stage = FrameAccessStage::Unknown;
    FrameQueueIntent queue = FrameQueueIntent::Unknown;
    rhi::LoadOp loadOp = rhi::LoadOp::DontCare;
    rhi::StoreOp storeOp = rhi::StoreOp::DontCare;
    ResourceHandle scratch = kInvalidResourceHandle;
};

enum class FrameGraphPassCullReason : std::uint8_t {
    NotCulled,
    UsedOutput,
    ImportedOutput,
    PresentOutput,
    ExplicitSideEffect,
    UnusedOutputs,
};

struct FrameGraphPassCullingDiagnostic {
    std::uint32_t passIndex = kInvalidPassIndex;
    FrameGraphPassCullReason reason = FrameGraphPassCullReason::NotCulled;
    std::string message;
};

struct FrameGraphPassRecord {
    std::uint32_t passIndex = kInvalidPassIndex;
    std::uint32_t declarationIndex = kInvalidPassIndex;
    std::string name;
    PassType type = PassType::Graphics;
    bool hasSideEffects = false;
    bool culled = false;
    std::vector<FrameGraphResourceUse> uses;
};

struct FrameGraphResourceLifetimeInterval {
    std::uint32_t firstUsePassIndex = kInvalidPassIndex;
    std::uint32_t lastUsePassIndex = kInvalidPassIndex;
};

struct FrameGraphResourceRecord {
    ResourceHandle handle = kInvalidResourceHandle;
    FrameGraphResourceKind kind = FrameGraphResourceKind::TransientTexture;
    std::string name;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    rhi::Format format = rhi::Format::Undefined;
    rhi::TextureHandle texture{};
    rhi::BufferHandle buffer{};
    std::uint64_t sizeBytes = 0;
    rhi::BufferUsage bufferUsage = rhi::BufferUsage::None;
    rhi::MemoryUsage memoryUsage = rhi::MemoryUsage::GpuOnly;
    ImportedResourceOwnership importedOwnership = ImportedResourceOwnership::Unknown;
    FrameResourceLifetime lifetime = FrameResourceLifetime::Transient;
    FrameOutputKind outputKind = FrameOutputKind::None;
    FrameOutputPolicy outputPolicy = FrameOutputPolicy::None;
    std::uint64_t frameSerial = 0;
    std::uint32_t frameSlot = kInvalidFrameSlot;
    std::uint64_t extentSerial = 0;
    std::uint64_t lastProducedFrameSerial = 0;
    std::uint64_t lastProducedExtentSerial = 0;
    std::uint32_t firstWriterPassIndex = kInvalidPassIndex;
    std::uint32_t lastReaderPassIndex = kInvalidPassIndex;
    FrameResourceState initialState = FrameResourceState::Undefined;
    FrameResourceState finalState = FrameResourceState::Undefined;
    FrameGraphResourceLifetimeInterval lifetimeInterval{};
    ResourceHandle scratchFor = kInvalidResourceHandle;
    bool historyInitialized = false;
    std::uint64_t historyLastProducedFrameSerial = 0;
    std::uint64_t historyLastProducedExtentSerial = 0;
};

struct FrameGraphBarrier {
    ResourceHandle resource = kInvalidResourceHandle;
    std::uint32_t beforePassIndex = kInvalidPassIndex;
    FrameResourceState srcState = FrameResourceState::Undefined;
    FrameResourceState dstState = FrameResourceState::Undefined;
    FrameQueueIntent srcQueue = FrameQueueIntent::Unknown;
    FrameQueueIntent dstQueue = FrameQueueIntent::Unknown;
    std::string reason;
};

struct FrameGraphQueueSyncPoint {
    ResourceHandle resource = kInvalidResourceHandle;
    std::uint32_t beforePassIndex = kInvalidPassIndex;
    FrameQueueIntent srcQueue = FrameQueueIntent::Unknown;
    FrameQueueIntent dstQueue = FrameQueueIntent::Unknown;
};

struct FrameGraphQueuePlan {
    std::vector<FrameGraphQueueSyncPoint> syncPoints;
};

struct FrameGraphExecutionPlan {
    std::vector<std::uint32_t> passes;
};

struct FrameGraphTransientAllocation {
    ResourceHandle resource = kInvalidResourceHandle;
    std::uint32_t allocationIndex = 0;
    FrameGraphResourceLifetimeInterval lifetimeInterval{};
    bool aliasesPhysicalMemory = false;
};

struct FrameGraphAliasPlan {
    bool physicalAliasingEnabled = false;
    std::string policy;
    std::vector<FrameGraphTransientAllocation> allocations;
};

struct AccelerationStructureBarrier {
    ResourceHandle resource = kInvalidResourceHandle;
    ResourceHandle scratch = kInvalidResourceHandle;
    std::uint32_t buildPassIndex = kInvalidPassIndex;
    std::uint32_t readPassIndex = kInvalidPassIndex;
};

struct FrameGraphDebugDump {
    std::string text;
};

struct FrameGraphCompilePlan {
    std::vector<FrameGraphPassRecord> passes;
    std::vector<FrameGraphResourceRecord> resources;
    std::vector<std::uint32_t> resourceIndexByHandle;
    FrameGraphExecutionPlan execution;
    FrameGraphQueuePlan queuePlan;
    FrameGraphAliasPlan aliasPlan;
    std::vector<FrameGraphBarrier> barriers;
    std::vector<AccelerationStructureBarrier> accelerationStructureBarriers;
    std::vector<FrameGraphPassCullingDiagnostic> culling;
    FrameGraphDebugDump debugDump;
    std::vector<std::string> diagnostics;
    std::vector<FrameGraphValidationError> validationErrors;
};

[[nodiscard]] auto ToFrameResourceState(rhi::ResourceState state) noexcept -> FrameResourceState;
[[nodiscard]] auto ToRhiResourceState(FrameResourceState state) noexcept -> rhi::ResourceState;
[[nodiscard]] auto BuildFrameGraphDebugDump(const FrameGraphCompilePlan& plan,
                                            const std::string& failureReason = {})
    -> FrameGraphDebugDump;

[[nodiscard]] auto BuildFrameGraphCompilePlan(const FrameGraphBuilder& builder)
    -> Result<FrameGraphCompilePlan>;
[[nodiscard]] auto FindResourceRecord(FrameGraphCompilePlan& plan, ResourceHandle resource)
    -> FrameGraphResourceRecord*;
[[nodiscard]] auto FindResourceRecord(const FrameGraphCompilePlan& plan, ResourceHandle resource)
    -> const FrameGraphResourceRecord*;

[[nodiscard]] auto GetReads(const FrameGraphPassRecord& pass) -> std::vector<FrameGraphResourceUse>;
[[nodiscard]] auto GetWrites(const FrameGraphPassRecord& pass)
    -> std::vector<FrameGraphResourceUse>;
[[nodiscard]] auto GetColorAttachments(const FrameGraphPassRecord& pass)
    -> std::vector<FrameGraphResourceUse>;
[[nodiscard]] auto GetDepthAttachments(const FrameGraphPassRecord& pass)
    -> std::vector<FrameGraphResourceUse>;
[[nodiscard]] auto FindFirstUse(const FrameGraphCompilePlan& plan, ResourceHandle resource)
    -> const FrameGraphResourceUse*;
[[nodiscard]] auto FindLastUse(const FrameGraphCompilePlan& plan, ResourceHandle resource)
    -> const FrameGraphResourceUse*;

} // namespace duct::frame_graph
