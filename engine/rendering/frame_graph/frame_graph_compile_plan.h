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
    const char* debugName = nullptr;
    ImportedResourceOwnership importedOwnership = ImportedResourceOwnership::Unknown;
    FrameResourceLifetime lifetime = FrameResourceLifetime::Transient;
    std::uint64_t frameSerial = 0;
    std::uint32_t frameSlot = kInvalidFrameSlot;
};

using FrameBufferDesc = FrameGraphBufferDesc;

enum class FrameGraphResourceKind : std::uint8_t {
    ImportedBackbuffer,
    ImportedTexture,
    TransientTexture,
    ImportedBuffer,
    TransientBuffer,
};

enum class FrameGraphUseKind : std::uint8_t {
    Read,
    Write,
    ColorAttachment,
    DepthAttachment,
};

struct FrameGraphResourceUse {
    ResourceHandle resource = kInvalidResourceHandle;
    rhi::ResourceState state = rhi::ResourceState::Undefined;
    FrameGraphUseKind kind = FrameGraphUseKind::Read;
    FrameAccessIntent intent = FrameAccessIntent::Read;
    FrameAccessStage stage = FrameAccessStage::Unknown;
    FrameQueueIntent queue = FrameQueueIntent::Unknown;
    rhi::LoadOp loadOp = rhi::LoadOp::DontCare;
    rhi::StoreOp storeOp = rhi::StoreOp::DontCare;
};

struct FrameGraphPassRecord {
    std::uint32_t passIndex = kInvalidPassIndex;
    std::uint32_t declarationIndex = kInvalidPassIndex;
    std::string name;
    PassType type = PassType::Graphics;
    std::vector<FrameGraphResourceUse> uses;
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
};

struct FrameGraphCompilePlan {
    std::vector<FrameGraphPassRecord> passes;
    std::vector<FrameGraphResourceRecord> resources;
    std::vector<std::string> diagnostics;
    std::vector<FrameGraphValidationError> validationErrors;
};

[[nodiscard]] auto BuildFrameGraphCompilePlan(const FrameGraphBuilder& builder)
    -> Result<FrameGraphCompilePlan>;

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
