#pragma once

#include "rhi_handles.h"
#include "rhi_types.h"

#include "engine/core/error/result.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>

namespace duct::rhi {

// ---------------------------------------------------------------------------
// Buffer usage flags
// ---------------------------------------------------------------------------

enum class BufferUsage : std::uint32_t {
    None = 0,
    Vertex = 1 << 0,
    Index = 1 << 1,
    Uniform = 1 << 2,
    Storage = 1 << 3,
    Indirect = 1 << 4,
    TransferSrc = 1 << 5,
    TransferDst = 1 << 6,
    DeviceAddressable = 1 << 7,
    AccelerationStructureBuildInput = 1 << 8,
    AccelerationStructureScratch = 1 << 9,
};

[[nodiscard]] constexpr BufferUsage operator|(BufferUsage a, BufferUsage b) noexcept {
    return static_cast<BufferUsage>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

[[nodiscard]] constexpr BufferUsage operator&(BufferUsage a, BufferUsage b) noexcept {
    return static_cast<BufferUsage>(static_cast<std::uint32_t>(a) & static_cast<std::uint32_t>(b));
}

[[nodiscard]] constexpr BufferUsage operator~(BufferUsage v) noexcept {
    return static_cast<BufferUsage>(~static_cast<std::uint32_t>(v));
}

[[nodiscard]] constexpr bool HasAnyFlag(BufferUsage value, BufferUsage flag) noexcept {
    return (value & flag) != BufferUsage::None;
}

// ---------------------------------------------------------------------------
// Memory usage hint
// ---------------------------------------------------------------------------

enum class MemoryUsage : std::uint8_t {
    GpuOnly,  // Device-local, NOT host-visible
    CpuToGpu, // Host-visible, optimized for upload (staging)
    GpuToCpu, // Host-visible, optimized for readback
};

// ---------------------------------------------------------------------------
// GPU memory domain and RHI backing/placed-resource seam
// ---------------------------------------------------------------------------

enum class GpuMemoryDomain : std::uint8_t {
    DeviceLocal,
    DeviceLocalHostVisible,
    Upload,
    Readback,
    TransientFrame,
    BackendPrivate,
    AccelerationStructure,
    AccelerationStructureScratch,
};

enum class GpuMappingCoherency : std::uint8_t {
    NonMappable,
    PersistentMapped,
    ExplicitFlushRequired,
    ExplicitInvalidateRequired,
};

enum class GpuMemoryBudgetClass : std::uint8_t {
    Default,
    Transient,
    Streaming,
    Readback,
    BackendPrivate,
};

struct GpuVirtualAddress {
    std::uint64_t value = 0;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value != 0; }
};

enum class TextureCompressionProfile : std::uint8_t {
    Uncompressed,
    BC,
    ETC2,
    ASTC,
};

using core::TextureBlockLayout;

enum class PlacedResourceKind : std::uint32_t {
    None = 0,
    Buffer = 1 << 0,
    Texture = 1 << 1,
};

[[nodiscard]] constexpr auto operator|(PlacedResourceKind a, PlacedResourceKind b) noexcept
    -> PlacedResourceKind {
    return static_cast<PlacedResourceKind>(static_cast<std::uint32_t>(a) |
                                           static_cast<std::uint32_t>(b));
}

[[nodiscard]] constexpr auto operator&(PlacedResourceKind a, PlacedResourceKind b) noexcept
    -> PlacedResourceKind {
    return static_cast<PlacedResourceKind>(static_cast<std::uint32_t>(a) &
                                           static_cast<std::uint32_t>(b));
}

[[nodiscard]] constexpr auto HasAnyFlag(PlacedResourceKind value, PlacedResourceKind flag) noexcept
    -> bool {
    return (value & flag) != PlacedResourceKind::None;
}

[[nodiscard]] constexpr auto IsKnownPlacedResourceKindMask(PlacedResourceKind value) noexcept
    -> bool {
    constexpr std::uint32_t kKnownMask = static_cast<std::uint32_t>(PlacedResourceKind::Buffer) |
                                         static_cast<std::uint32_t>(PlacedResourceKind::Texture);
    const std::uint32_t bits = static_cast<std::uint32_t>(value);
    return bits != 0 && (bits & ~kKnownMask) == 0;
}

[[nodiscard]] constexpr auto IsSinglePlacedResourceKind(PlacedResourceKind value) noexcept -> bool {
    return value == PlacedResourceKind::Buffer || value == PlacedResourceKind::Texture;
}

enum class PlacedResourceInitialization : std::uint8_t {
    Uninitialized,
    FullOverwrite,
    Clear,
    Discard,
};

// ---------------------------------------------------------------------------
// Resource state (for barriers and Frame Graph access declarations)
// ---------------------------------------------------------------------------

enum class ResourceState : std::uint16_t {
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
    AccelerationStructureScratch,
    AccelerationStructureBuildInputRead,
};

enum class AccelerationStructureKind : std::uint8_t {
    BottomLevel,
    TopLevel,
};

enum class AccelerationStructureBuildFlags : std::uint32_t {
    None = 0,
    AllowUpdate = 1 << 0,
    AllowCompaction = 1 << 1,
    PreferFastTrace = 1 << 2,
    PreferFastBuild = 1 << 3,
    MinimizeMemory = 1 << 4,
};

[[nodiscard]] constexpr auto operator|(AccelerationStructureBuildFlags a,
                                       AccelerationStructureBuildFlags b) noexcept
    -> AccelerationStructureBuildFlags {
    return static_cast<AccelerationStructureBuildFlags>(static_cast<std::uint32_t>(a) |
                                                        static_cast<std::uint32_t>(b));
}

[[nodiscard]] constexpr auto operator&(AccelerationStructureBuildFlags a,
                                       AccelerationStructureBuildFlags b) noexcept
    -> AccelerationStructureBuildFlags {
    return static_cast<AccelerationStructureBuildFlags>(static_cast<std::uint32_t>(a) &
                                                        static_cast<std::uint32_t>(b));
}

[[nodiscard]] constexpr auto HasAnyFlag(AccelerationStructureBuildFlags value,
                                        AccelerationStructureBuildFlags flag) noexcept -> bool {
    return (value & flag) != AccelerationStructureBuildFlags::None;
}

struct AccelerationStructureDesc {
    AccelerationStructureKind kind = AccelerationStructureKind::BottomLevel;
    std::uint64_t sizeBytes = 0;
    AccelerationStructureBuildFlags buildFlags = AccelerationStructureBuildFlags::None;
    GpuMemoryDomain memoryDomain = GpuMemoryDomain::AccelerationStructure;
    const char* debugName = nullptr;
};

struct AccelerationStructureInfo {
    AccelerationStructureKind kind = AccelerationStructureKind::BottomLevel;
    std::uint64_t sizeBytes = 0;
    AccelerationStructureBuildFlags buildFlags = AccelerationStructureBuildFlags::None;
    GpuMemoryDomain memoryDomain = GpuMemoryDomain::AccelerationStructure;
};

// Build ranges are byte offsets into the existing position and index buffers.
struct AccelerationStructureTriangles {
    BufferHandle vertices{};
    std::uint64_t positionOffset = 0;
    std::uint32_t vertexCount = 0;
    std::uint32_t vertexStride = 0;
    BufferHandle indices{};
    std::uint64_t indexOffset = 0;
    std::uint32_t indexCount = 0;
};

struct AccelerationStructureInstances {
    BufferHandle buffer{};
    std::uint64_t offset = 0;
    std::uint32_t count = 0;
};

struct AccelerationStructureBuildInputs {
    AccelerationStructureKind kind = AccelerationStructureKind::BottomLevel;
    AccelerationStructureBuildFlags flags = AccelerationStructureBuildFlags::None;
    std::span<const AccelerationStructureTriangles> triangles{};
    AccelerationStructureInstances instances{};
};

struct AccelerationStructureBuildSizes {
    std::uint64_t resultBytes = 0;
    std::uint64_t scratchBytes = 0;
};

enum class AccelerationStructureInstanceFlags : std::uint8_t {
    None = 0,
    TriangleCullDisable = 1,
    TriangleFrontCounterClockwise = 2,
};

struct AccelerationStructureInstance {
    std::array<float, 12> objectToBake{}; // row-major 3x4
    std::uint32_t instanceCustomIndex = 0;
    std::uint8_t mask = 0xff;
    AccelerationStructureInstanceFlags flags = AccelerationStructureInstanceFlags::None;
    AccelerationStructureHandle blas{};
};

struct AccelerationStructureBuildDesc {
    AccelerationStructureBuildInputs inputs;
    AccelerationStructureHandle result{};
    BufferHandle scratch{};
    std::uint64_t scratchOffset = 0;
};

inline constexpr std::uint32_t kAccelerationStructureInstanceBytes = 64;
inline constexpr std::uint32_t kAccelerationStructureInstanceAlignment = 16;

enum class PlacedHeapClass : std::uint8_t {
    Unspecified,
    Buffer,
    NonAttachmentTexture,
    AttachmentTexture,
    Mixed,
};

struct BackingBlockDesc {
    std::uint64_t size = 0;
    std::uint64_t alignment = 1;
    std::uint64_t requiredResourceSize = 0;
    std::uint64_t requiredResourceAlignment = 1;
    // Backend-specific compatibility key copied from PlacedResourceRequirements. Vulkan uses
    // native memoryTypeBits; D3D12 uses a private domain/resource-family mask.
    std::uint32_t memoryTypeBits = 0;
    GpuMemoryDomain domain = GpuMemoryDomain::DeviceLocal;
    PlacedResourceKind allowedResourceKinds = PlacedResourceKind::None;
    GpuMappingCoherency mappingCoherency = GpuMappingCoherency::NonMappable;
    GpuMemoryBudgetClass budgetClass = GpuMemoryBudgetClass::Default;
    const char* debugName = nullptr;
    PlacedHeapClass heapClass = PlacedHeapClass::Unspecified;
};

struct PlacedResourceRequirements {
    PlacedResourceKind resourceKind = PlacedResourceKind::None;
    std::uint64_t requiredAllocationSize = 0;
    std::uint64_t requiredAllocationAlignment = 1;
    // Backend-specific compatibility key. Callers must round-trip it through RHI backing/placed
    // APIs and compare it exactly; it is not a portable heap or memory-type index.
    std::uint32_t memoryCompatibilityMask = 0;
    std::uint64_t backingBlockAlignment = 1;
    GpuMemoryDomain domain = GpuMemoryDomain::DeviceLocal;
    GpuMappingCoherency mappingCoherency = GpuMappingCoherency::NonMappable;
    GpuMemoryBudgetClass budgetClass = GpuMemoryBudgetClass::Default;
    PlacedHeapClass heapClass = PlacedHeapClass::Unspecified;
    bool requiresDedicatedAllocation = false;
    bool prefersDedicatedAllocation = false;
    bool requiresDeviceAddress = false;
};

// Result of Device::MergePlacedRequirements. Answers whether a group of placed resources can
// share one backing block, and if so, what merged size/alignment/compatibility simultaneously
// satisfies every member. Backend-specific memoryCompatibilityMask semantics stay inside the RHI:
// Vulkan intersects hardware memoryTypeBits (AND; empty intersection rejects the group), D3D12
// requires the synthetic domain/family key to match exactly. FrameGraph never interprets mask bits.
//
// `compatible == false` carries a rejection reason in `rejectionReason`; the merged backing fields
// are zeroed in that case. `compatible == true` carries the merged backing requirement that
// FrameGraph feeds into MakeBackingBlockDesc.
struct MergedBackingRequirement {
    bool compatible = false;
    PlacedResourceKind allowedKinds = PlacedResourceKind::None;
    std::uint64_t requiredAllocationSize = 0;      // max across members
    std::uint64_t requiredAllocationAlignment = 1; // max across members
    std::uint32_t memoryCompatibilityMask = 0;     // Common Vulkan memory types / D3D12 heap key
    std::uint64_t backingBlockAlignment = 1;       // max across members
    GpuMemoryDomain domain = GpuMemoryDomain::DeviceLocal;
    GpuMappingCoherency mappingCoherency = GpuMappingCoherency::NonMappable;
    GpuMemoryBudgetClass budgetClass = GpuMemoryBudgetClass::Default;
    std::size_t memberCount = 0;
    const char* rejectionReason = nullptr;
    PlacedHeapClass heapClass = PlacedHeapClass::Unspecified;
    // Adjacent linear and optimal resources with unordered lifetimes must not share a page.
    std::uint64_t linearOptimalGranularity = 1;
    bool requiresDedicatedAllocation = false;
};

[[nodiscard]] constexpr auto GpuMappingCoherencyForMemoryDomain(GpuMemoryDomain domain) noexcept
    -> GpuMappingCoherency {
    switch (domain) {
    case GpuMemoryDomain::DeviceLocal:
    case GpuMemoryDomain::TransientFrame:
    case GpuMemoryDomain::BackendPrivate:
    case GpuMemoryDomain::AccelerationStructure:
    case GpuMemoryDomain::AccelerationStructureScratch:
        return GpuMappingCoherency::NonMappable;
    case GpuMemoryDomain::DeviceLocalHostVisible:
    case GpuMemoryDomain::Upload:
    case GpuMemoryDomain::Readback:
        return GpuMappingCoherency::PersistentMapped;
    }
    return GpuMappingCoherency::NonMappable;
}

[[nodiscard]] constexpr auto GpuMemoryBudgetClassForMemoryDomain(GpuMemoryDomain domain) noexcept
    -> GpuMemoryBudgetClass {
    switch (domain) {
    case GpuMemoryDomain::TransientFrame:
        return GpuMemoryBudgetClass::Transient;
    case GpuMemoryDomain::Readback:
        return GpuMemoryBudgetClass::Readback;
    case GpuMemoryDomain::BackendPrivate:
    case GpuMemoryDomain::AccelerationStructure:
    case GpuMemoryDomain::AccelerationStructureScratch:
        return GpuMemoryBudgetClass::BackendPrivate;
    case GpuMemoryDomain::DeviceLocal:
    case GpuMemoryDomain::DeviceLocalHostVisible:
    case GpuMemoryDomain::Upload:
        return GpuMemoryBudgetClass::Default;
    }
    return GpuMemoryBudgetClass::Default;
}

[[nodiscard]] constexpr auto GpuMemoryDomainForMemoryUsage(MemoryUsage usage) noexcept
    -> GpuMemoryDomain {
    switch (usage) {
    case MemoryUsage::GpuOnly:
        return GpuMemoryDomain::DeviceLocal;
    case MemoryUsage::CpuToGpu:
        return GpuMemoryDomain::Upload;
    case MemoryUsage::GpuToCpu:
        return GpuMemoryDomain::Readback;
    }
    return GpuMemoryDomain::DeviceLocal;
}

[[nodiscard]] constexpr auto GpuMappingCoherencyForMemoryUsage(MemoryUsage usage) noexcept
    -> GpuMappingCoherency {
    switch (usage) {
    case MemoryUsage::GpuOnly:
    case MemoryUsage::CpuToGpu:
    case MemoryUsage::GpuToCpu:
        return GpuMappingCoherencyForMemoryDomain(GpuMemoryDomainForMemoryUsage(usage));
    }
    return GpuMappingCoherency::NonMappable;
}

[[nodiscard]] constexpr auto GpuMemoryBudgetClassForMemoryUsage(MemoryUsage usage) noexcept
    -> GpuMemoryBudgetClass {
    switch (usage) {
    case MemoryUsage::GpuOnly:
    case MemoryUsage::CpuToGpu:
    case MemoryUsage::GpuToCpu:
        return GpuMemoryBudgetClassForMemoryDomain(GpuMemoryDomainForMemoryUsage(usage));
    }
    return GpuMemoryBudgetClass::Default;
}

// ---------------------------------------------------------------------------
// Buffer descriptor
// ---------------------------------------------------------------------------

struct BufferDesc {
    std::uint64_t size = 0;
    BufferUsage usage = BufferUsage::None;
    MemoryUsage memoryUsage = MemoryUsage::GpuOnly;
    const char* debugName = nullptr;
    // Keep committed upload memory mapped behind Device::WriteBuffer.
    bool persistentHostWrite = false;
};

struct PlacedBufferDesc {
    BackingBlockHandle backingBlock{};
    std::uint64_t offset = 0;
    std::uint64_t requiredAllocationSize = 0;
    std::uint64_t requiredAllocationAlignment = 1;
    std::uint32_t memoryTypeBits = 0;
    BufferDesc buffer{};
    ResourceState initialState = ResourceState::Undefined;
    PlacedResourceInitialization initialization = PlacedResourceInitialization::Uninitialized;
    bool physicalAliasingEnabled = false;
    bool requiresDedicatedAllocation = false;
};

// ---------------------------------------------------------------------------
// Texture dimension
// ---------------------------------------------------------------------------

enum class TextureDimension : std::uint8_t {
    Texture1D,
    Texture2D,
    Texture3D,
    TextureCube,
};

// ---------------------------------------------------------------------------
// Texture usage flags
// ---------------------------------------------------------------------------

enum class TextureUsage : std::uint32_t {
    None = 0,
    Sampled = 1 << 0,
    ColorAttachment = 1 << 1,
    DepthStencilAttachment = 1 << 2,
    Storage = 1 << 3,
    TransferSrc = 1 << 4,
    TransferDst = 1 << 5,
};

[[nodiscard]] constexpr TextureUsage operator|(TextureUsage a, TextureUsage b) noexcept {
    return static_cast<TextureUsage>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

[[nodiscard]] constexpr TextureUsage operator&(TextureUsage a, TextureUsage b) noexcept {
    return static_cast<TextureUsage>(static_cast<std::uint32_t>(a) & static_cast<std::uint32_t>(b));
}

[[nodiscard]] constexpr TextureUsage operator~(TextureUsage v) noexcept {
    return static_cast<TextureUsage>(~static_cast<std::uint32_t>(v));
}

[[nodiscard]] constexpr bool HasAnyFlag(TextureUsage value, TextureUsage flag) noexcept {
    return (value & flag) != TextureUsage::None;
}

/// Depth transfers operate on the complete native depth subresource.
[[nodiscard]] constexpr auto IsAllowedDepthTextureUsage(Format format, TextureUsage usage) noexcept
    -> bool {
    const auto allowed = TextureUsage::DepthStencilAttachment | TextureUsage::Sampled |
                         TextureUsage::TransferSrc | TextureUsage::TransferDst;
    return IsDepthFormat(format) && HasAnyFlag(usage, TextureUsage::DepthStencilAttachment) &&
           (usage & ~allowed) == TextureUsage::None;
}

// ---------------------------------------------------------------------------
// Texture descriptor
// ---------------------------------------------------------------------------

// Creation-time clear-value metadata for attachment textures. This does not clear the resource.
// Backends may use it to optimize later attachment clears, so an owner that changes its
// LoadOp::Clear value must recreate the texture with matching metadata before the next clear.
struct TextureOptimizedClearValue {
    ClearColor color{};
    float depth = 1.0F;

    auto operator==(const TextureOptimizedClearValue&) const noexcept -> bool = default;
};

struct TextureDesc {
    std::uint32_t width = 1;
    std::uint32_t height = 1;
    std::uint32_t depth = 1;
    std::uint32_t mipLevels = 1;
    std::uint32_t arrayLayers = 1;
    Format format = Format::Undefined;
    TextureDimension dimension = TextureDimension::Texture2D;
    TextureUsage usage = TextureUsage::Sampled;
    std::uint32_t samples = 1;
    std::optional<TextureOptimizedClearValue> optimizedClearValue = std::nullopt;
    const char* debugName = nullptr;
};

struct PlacedTextureDesc {
    BackingBlockHandle backingBlock{};
    std::uint64_t offset = 0;
    std::uint64_t requiredAllocationSize = 0;
    std::uint64_t requiredAllocationAlignment = 1;
    std::uint32_t memoryTypeBits = 0;
    TextureDesc texture{};
    ResourceState initialState = ResourceState::Undefined;
    PlacedResourceInitialization initialization = PlacedResourceInitialization::Uninitialized;
    bool physicalAliasingEnabled = false;
    bool requiresDedicatedAllocation = false;
};

struct TextureInfo {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t depth = 0;
    std::uint32_t mipLevels = 0;
    std::uint32_t arrayLayers = 0;
    Format format = Format::Undefined;
    TextureDimension dimension = TextureDimension::Texture2D;
    TextureUsage usage = TextureUsage::None;
    std::uint32_t samples = 1;
};

[[nodiscard]] constexpr auto MaxTextureMipLevels(std::uint32_t width, std::uint32_t height,
                                                 std::uint32_t depth) noexcept -> std::uint32_t {
    std::uint32_t maxExtent = width;
    if (height > maxExtent) {
        maxExtent = height;
    }
    if (depth > maxExtent) {
        maxExtent = depth;
    }

    std::uint32_t levels = 1;
    while (maxExtent > 1) {
        maxExtent >>= 1u;
        ++levels;
    }
    return levels;
}

// ---------------------------------------------------------------------------
// Sampler types
// ---------------------------------------------------------------------------

enum class FilterMode : std::uint8_t {
    Nearest,
    Linear,
};

enum class AddressMode : std::uint8_t {
    Repeat,
    MirroredRepeat,
    ClampToEdge,
    ClampToBorder,
};

struct SamplerDesc {
    FilterMode minFilter = FilterMode::Nearest;
    FilterMode magFilter = FilterMode::Nearest;
    FilterMode mipFilter = FilterMode::Nearest;
    AddressMode addressU = AddressMode::Repeat;
    AddressMode addressV = AddressMode::Repeat;
    AddressMode addressW = AddressMode::Repeat;
    float mipLodBias = 0.0f;
    float minLod = 0.0f;
    float maxLod = 0.0f;
    float maxAnisotropy = 1.0f;
    CompareOp compareOp = CompareOp::Never;
    bool enableCompare = false;
    const char* debugName = nullptr;
};

// ---------------------------------------------------------------------------
// Buffer info (queried from device)
// ---------------------------------------------------------------------------

struct BufferInfo {
    std::uint64_t size = 0;
    BufferUsage usage = BufferUsage::None;
    MemoryUsage memoryUsage = MemoryUsage::GpuOnly;
};

// ---------------------------------------------------------------------------
// Texture subresource and buffer-to-texture copy region
// ---------------------------------------------------------------------------

struct TextureSubresource {
    std::uint32_t mipLevel = 0;
    std::uint32_t arrayLayer = 0;
};

struct BufferTextureCopyRegion {
    std::uint64_t bufferOffset = 0;
    std::uint32_t bufferRowLength = 0;   // 0 = tightly packed
    std::uint32_t bufferImageHeight = 0; // 0 = tightly packed
    TextureSubresource subresource{};
    std::uint32_t offsetX = 0;
    std::uint32_t offsetY = 0;
    std::uint32_t offsetZ = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t depth = 1;
};

struct TextureCopyRegion {
    TextureSubresource sourceSubresource{};
    TextureSubresource destinationSubresource{};
    std::uint32_t sourceOffsetX = 0;
    std::uint32_t sourceOffsetY = 0;
    std::uint32_t sourceOffsetZ = 0;
    std::uint32_t destinationOffsetX = 0;
    std::uint32_t destinationOffsetY = 0;
    std::uint32_t destinationOffsetZ = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t depth = 1;
    // Buffer-to-texture only. Zero means row pitch times the logical row count.
    std::uint64_t slicePitch = 0;
};

// ---------------------------------------------------------------------------
// Validation
// ---------------------------------------------------------------------------

[[nodiscard]] inline auto Validate(const BufferDesc& desc) -> Result<void> {
    if (desc.size == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "BufferDesc: size must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.usage == BufferUsage::None) {
        return Result<void>::Err(ErrorCode::InvalidData, "BufferDesc: usage must not be None",
                                 duct::ErrorSubsystem::Rendering);
    }
    constexpr auto kKnownUsage =
        BufferUsage::Vertex | BufferUsage::Index | BufferUsage::Uniform | BufferUsage::Storage |
        BufferUsage::Indirect | BufferUsage::TransferSrc | BufferUsage::TransferDst |
        BufferUsage::DeviceAddressable | BufferUsage::AccelerationStructureBuildInput |
        BufferUsage::AccelerationStructureScratch;
    if ((desc.usage & ~kKnownUsage) != BufferUsage::None) {
        return Result<void>::Err(ErrorCode::InvalidData, "BufferDesc: unknown usage flags",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.memoryUsage != MemoryUsage::GpuOnly && desc.memoryUsage != MemoryUsage::CpuToGpu &&
        desc.memoryUsage != MemoryUsage::GpuToCpu) {
        return Result<void>::Err(ErrorCode::InvalidData, "BufferDesc: unknown memory usage",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.persistentHostWrite && (desc.memoryUsage != MemoryUsage::CpuToGpu ||
                                     !HasAnyFlag(desc.usage, BufferUsage::TransferSrc))) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BufferDesc: persistent host writes require CpuToGpu TransferSrc",
                                 ErrorSubsystem::Rendering);
    }
    constexpr auto asUsage =
        BufferUsage::AccelerationStructureBuildInput | BufferUsage::AccelerationStructureScratch;
    if (HasAnyFlag(desc.usage, asUsage) &&
        (!HasAnyFlag(desc.usage, BufferUsage::DeviceAddressable) ||
         desc.memoryUsage == MemoryUsage::GpuToCpu ||
         (HasAnyFlag(desc.usage, BufferUsage::AccelerationStructureScratch) &&
          (desc.memoryUsage != MemoryUsage::GpuOnly ||
           HasAnyFlag(desc.usage, BufferUsage::AccelerationStructureBuildInput))))) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BufferDesc: invalid AS device address or memory usage",
                                 ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto Validate(const AccelerationStructureDesc& desc) -> Result<void> {
    if ((desc.kind != AccelerationStructureKind::BottomLevel &&
         desc.kind != AccelerationStructureKind::TopLevel) ||
        (desc.buildFlags != AccelerationStructureBuildFlags::None &&
         desc.buildFlags != AccelerationStructureBuildFlags::PreferFastTrace)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AccelerationStructureDesc: only static builds are supported",
                                 ErrorSubsystem::Rendering);
    }
    if (desc.sizeBytes == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AccelerationStructureDesc: sizeBytes must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.memoryDomain != GpuMemoryDomain::AccelerationStructure) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "AccelerationStructureDesc: memoryDomain must be AccelerationStructure",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] constexpr auto IsPowerOfTwo(std::uint64_t value) noexcept -> bool {
    return value != 0 && (value & (value - 1U)) == 0;
}

[[nodiscard]] inline auto Validate(const BackingBlockDesc& desc) -> Result<void> {
    if (desc.size == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "RhiBackingBlockDesc: size must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsPowerOfTwo(desc.alignment)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RhiBackingBlockDesc: alignment must be a power of two",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.requiredResourceSize == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RhiBackingBlockDesc: required resource size must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsPowerOfTwo(desc.requiredResourceAlignment)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RhiBackingBlockDesc: required resource alignment must be a power of two",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.memoryTypeBits == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RhiBackingBlockDesc: memoryTypeBits must not be zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsKnownPlacedResourceKindMask(desc.allowedResourceKinds)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RhiBackingBlockDesc: allowed resource kind mask is invalid",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.size > (std::numeric_limits<std::uint64_t>::max)() - desc.alignment) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RhiBackingBlockDesc: size/alignment range overflows",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.requiredResourceSize > desc.size) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RhiBackingBlockDesc: required resource size exceeds block size",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.alignment < desc.requiredResourceAlignment ||
        desc.alignment % desc.requiredResourceAlignment != 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RhiBackingBlockDesc: block alignment is incompatible with resource alignment",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto Validate(const PlacedResourceRequirements& requirements) -> Result<void> {
    if (!IsSinglePlacedResourceKind(requirements.resourceKind)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RhiPlacedResourceRequirements: resource kind must be exactly Buffer or Texture",
            duct::ErrorSubsystem::Rendering);
    }
    if (requirements.requiredAllocationSize == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RhiPlacedResourceRequirements: required allocation size must be > 0",
            duct::ErrorSubsystem::Rendering);
    }
    if (!IsPowerOfTwo(requirements.requiredAllocationAlignment)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RhiPlacedResourceRequirements: required allocation alignment must be a power of two",
            duct::ErrorSubsystem::Rendering);
    }
    if (requirements.memoryCompatibilityMask == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RhiPlacedResourceRequirements: memory compatibility mask must not be zero",
            duct::ErrorSubsystem::Rendering);
    }
    if (!IsPowerOfTwo(requirements.backingBlockAlignment)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RhiPlacedResourceRequirements: backing block alignment must be a power of two",
            duct::ErrorSubsystem::Rendering);
    }
    if (requirements.backingBlockAlignment < requirements.requiredAllocationAlignment ||
        requirements.backingBlockAlignment % requirements.requiredAllocationAlignment != 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RhiPlacedResourceRequirements: backing alignment is incompatible with allocation "
            "alignment",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

// Validate a merged backing requirement produced by Device::MergePlacedRequirements.
// Only meaningful when `compatible == true`; rejected merges (compatible == false) carry only a
// reason string and are not subject to field validation.
[[nodiscard]] inline auto Validate(const MergedBackingRequirement& merged) -> Result<void> {
    if (!merged.compatible) {
        return Result<void>::Ok();
    }
    if (!IsKnownPlacedResourceKindMask(merged.allowedKinds)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RhiMergedBackingRequirement: invalid allowed resource kinds",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (merged.requiredAllocationSize == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RhiMergedBackingRequirement: required allocation size must be > 0",
            duct::ErrorSubsystem::Rendering);
    }
    if (!IsPowerOfTwo(merged.requiredAllocationAlignment)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RhiMergedBackingRequirement: required allocation alignment must be a power of two",
            duct::ErrorSubsystem::Rendering);
    }
    if (merged.memoryCompatibilityMask == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RhiMergedBackingRequirement: memory compatibility mask must not be zero",
            duct::ErrorSubsystem::Rendering);
    }
    if (!IsPowerOfTwo(merged.backingBlockAlignment)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RhiMergedBackingRequirement: backing block alignment must be a power of two",
            duct::ErrorSubsystem::Rendering);
    }
    if (merged.backingBlockAlignment < merged.requiredAllocationAlignment ||
        merged.backingBlockAlignment % merged.requiredAllocationAlignment != 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RhiMergedBackingRequirement: backing alignment is incompatible with allocation "
            "alignment",
            duct::ErrorSubsystem::Rendering);
    }
    if (merged.memberCount == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RhiMergedBackingRequirement: member count must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    if ((merged.requiresDedicatedAllocation && merged.memberCount != 1) ||
        !IsPowerOfTwo(merged.linearOptimalGranularity) ||
        merged.backingBlockAlignment < merged.linearOptimalGranularity) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RhiMergedBackingRequirement: invalid dedicated or page contract",
                                 ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto ValidatePlacedAllocationRequirements(
    std::uint64_t requiredAllocationSize, std::uint64_t requiredAllocationAlignment,
    std::uint32_t memoryCompatibilityMask, const PlacedResourceRequirements& requirements,
    PlacedResourceKind requiredKind, const char* label) -> Result<void> {
    auto validation = Validate(requirements);
    if (validation.IsErr()) {
        return validation;
    }
    if (!HasAnyFlag(requirements.resourceKind, requiredKind)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(label) +
                                     ": queried requirements are for a different resource kind",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (requiredAllocationSize != requirements.requiredAllocationSize) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(label) +
                                     ": required allocation size does not match backend query",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (requiredAllocationAlignment != requirements.requiredAllocationAlignment) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(label) +
                                     ": required allocation alignment does not match backend query",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (memoryCompatibilityMask != requirements.memoryCompatibilityMask) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(label) +
                                     ": memory compatibility mask does not match backend query",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto MakeBackingBlockDesc(const PlacedResourceRequirements& requirements,
                                               std::uint64_t blockSize, const char* debugName)
    -> Result<BackingBlockDesc> {
    auto validation = Validate(requirements);
    if (validation.IsErr()) {
        return Result<BackingBlockDesc>::Err(std::move(validation).TakeError());
    }
    if (blockSize < requirements.requiredAllocationSize) {
        return Result<BackingBlockDesc>::Err(
            ErrorCode::InvalidData,
            "MakeRhiBackingBlockDescForPlacedResource: block size is smaller than required "
            "allocation size",
            duct::ErrorSubsystem::Rendering);
    }

    BackingBlockDesc desc{
        .size = blockSize,
        .alignment = requirements.backingBlockAlignment,
        .requiredResourceSize = requirements.requiredAllocationSize,
        .requiredResourceAlignment = requirements.requiredAllocationAlignment,
        .memoryTypeBits = requirements.memoryCompatibilityMask,
        .domain = requirements.domain,
        .allowedResourceKinds = requirements.resourceKind,
        .mappingCoherency = requirements.mappingCoherency,
        .budgetClass = requirements.budgetClass,
        .debugName = debugName,
        .heapClass = requirements.heapClass,
    };
    auto backingValidation = Validate(desc);
    if (backingValidation.IsErr()) {
        return Result<BackingBlockDesc>::Err(std::move(backingValidation).TakeError());
    }
    return Result<BackingBlockDesc>::Ok(desc);
}

[[nodiscard]] inline auto Validate(const TextureDesc& desc) -> Result<void> {
    if (desc.width == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "TextureDesc: width must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "TextureDesc: height must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.depth == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "TextureDesc: depth must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.mipLevels == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "TextureDesc: mipLevels must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.arrayLayers == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "TextureDesc: arrayLayers must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.format == Format::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TextureDesc: format must not be Undefined",
                                 duct::ErrorSubsystem::Rendering);
    }
    const auto block = FormatBlockLayout(desc.format);
    if (block.compressed &&
        (HasAnyFlag(desc.usage, TextureUsage::ColorAttachment |
                                    TextureUsage::DepthStencilAttachment | TextureUsage::Storage) ||
         desc.samples != 1 || desc.width % block.blockWidth != 0 ||
         desc.height % block.blockHeight != 0)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "BC textures require aligned top-level dimensions, one sample and sampled/copy usage",
            ErrorSubsystem::Rendering);
    }
    if (HasAnyFlag(desc.usage, TextureUsage::Storage) &&
        ((desc.dimension != TextureDimension::Texture2D &&
          desc.dimension != TextureDimension::Texture3D) ||
         desc.samples != 1 || desc.arrayLayers != 1 || IsDepthFormat(desc.format) ||
         desc.format == Format::R8G8B8A8_SRGB || desc.format == Format::B8G8R8A8_SRGB ||
         HasAnyFlag(desc.usage, TextureUsage::DepthStencilAttachment))) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string("Storage texture format ") + FormatName(desc.format) +
                                     " requires a single-layer, single-sample linear color texture",
                                 ErrorSubsystem::Rendering);
    }
    // Dimension-specific constraints
    if (desc.dimension == TextureDimension::Texture1D) {
        if (desc.height > 1) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "TextureDesc: Texture1D must have height == 1",
                                     duct::ErrorSubsystem::Rendering);
        }
        return Result<void>::Err(ErrorCode::InvalidData, "Texture1D not yet implemented",
                                 duct::ErrorSubsystem::Rendering);
    }
    constexpr auto volumeUsage = TextureUsage::Sampled | TextureUsage::Storage |
                                 TextureUsage::TransferSrc | TextureUsage::TransferDst;
    if (desc.dimension == TextureDimension::Texture3D &&
        (desc.arrayLayers != 1 || desc.samples != 1 || desc.usage == TextureUsage::None ||
         (desc.usage & ~volumeUsage) != TextureUsage::None || block.compressed ||
         IsDepthFormat(desc.format) || desc.format == Format::R8G8B8A8_SRGB ||
         desc.format == Format::B8G8R8A8_SRGB || desc.optimizedClearValue)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Texture3D requires one layer and sample, uncompressed linear color, and sampled, "
            "storage or transfer usage without an optimized clear",
            ErrorSubsystem::Rendering);
    }
    if (desc.dimension == TextureDimension::TextureCube) {
        if (desc.width != desc.height) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "TextureDesc: TextureCube requires width == height",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (desc.arrayLayers != 6) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "TextureDesc: TextureCube requires arrayLayers == 6",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (desc.depth != 1) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "TextureDesc: TextureCube requires depth == 1",
                                     duct::ErrorSubsystem::Rendering);
        }
    }
    // Texture2D: depth > 1 should be Texture3D
    if (desc.dimension == TextureDimension::Texture2D && desc.depth > 1) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "TextureDesc: Texture2D must have depth == 1 (use Texture3D for depth > 1)",
            duct::ErrorSubsystem::Rendering);
    }
    const std::uint32_t maxMipLevels = MaxTextureMipLevels(desc.width, desc.height, desc.depth);
    if (desc.mipLevels > maxMipLevels) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "TextureDesc: mipLevels exceeds the number representable by width/height/depth",
            duct::ErrorSubsystem::Rendering);
    }
    // Depth format usage constraints.
    if (IsDepthFormat(desc.format)) {
        if (!IsAllowedDepthTextureUsage(desc.format, desc.usage)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "TextureDesc: depth format requires DepthStencilAttachment; "
                                     "only Sampled, TransferSrc and "
                                     "TransferDst may be added",
                                     duct::ErrorSubsystem::Rendering);
        }
    } else {
        if (HasAnyFlag(desc.usage, TextureUsage::DepthStencilAttachment)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "TextureDesc: color format must not use DepthStencilAttachment usage",
                duct::ErrorSubsystem::Rendering);
        }
    }
    if (desc.optimizedClearValue.has_value()) {
        const auto& clearValue = *desc.optimizedClearValue;
        if (IsDepthFormat(desc.format)) {
            if (!std::isfinite(clearValue.depth) || clearValue.depth < 0.0F ||
                clearValue.depth > 1.0F) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "TextureDesc: optimized depth clear value must be finite and within [0, 1]",
                    duct::ErrorSubsystem::Rendering);
            }
        } else {
            if (!HasAnyFlag(desc.usage, TextureUsage::ColorAttachment)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "TextureDesc: optimized color clear value requires ColorAttachment usage",
                    duct::ErrorSubsystem::Rendering);
            }
            if (!std::isfinite(clearValue.color.r) || !std::isfinite(clearValue.color.g) ||
                !std::isfinite(clearValue.color.b) || !std::isfinite(clearValue.color.a)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "TextureDesc: optimized color clear value components must be finite",
                    duct::ErrorSubsystem::Rendering);
            }
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto
ValidatePlacedCommon(BackingBlockHandle backingBlock, std::uint64_t offset,
                     std::uint64_t requiredAllocationSize,
                     std::uint64_t requiredAllocationAlignment, std::uint32_t memoryTypeBits,
                     PlacedResourceInitialization initialization, bool physicalAliasingEnabled,
                     const BackingBlockDesc& backingDesc, PlacedResourceKind requiredKind,
                     const char* label) -> Result<void> {
    auto backingValidation = Validate(backingDesc);
    if (backingValidation.IsErr()) {
        return backingValidation;
    }
    if (!backingBlock.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(label) + ": backing block handle is invalid",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (requiredAllocationSize == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(label) + ": required allocation size must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsPowerOfTwo(requiredAllocationAlignment)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(label) +
                                     ": required allocation alignment must be a power of two",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (memoryTypeBits == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(label) + ": memoryTypeBits must not be zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!HasAnyFlag(backingDesc.allowedResourceKinds, requiredKind)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(label) +
                                     ": backing block does not allow this resource kind",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (backingDesc.heapClass == PlacedHeapClass::Unspecified &&
        (backingDesc.memoryTypeBits & memoryTypeBits) == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(label) +
                                     ": backing block memoryTypeBits are incompatible",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (requiredAllocationSize > backingDesc.requiredResourceSize) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(label) +
                                     ": required allocation size exceeds backing compatibility",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (requiredAllocationAlignment > backingDesc.requiredResourceAlignment ||
        backingDesc.requiredResourceAlignment % requiredAllocationAlignment != 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            std::string(label) +
                ": required allocation alignment is incompatible with backing block",
            duct::ErrorSubsystem::Rendering);
    }
    if (offset % requiredAllocationAlignment != 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(label) +
                                     ": offset must satisfy required allocation alignment",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (offset >= backingDesc.size) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(label) + ": offset exceeds backing block size",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (requiredAllocationSize > backingDesc.size - offset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(label) +
                                     ": required allocation exceeds backing block range",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (physicalAliasingEnabled && initialization == PlacedResourceInitialization::Uninitialized) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            std::string(label) +
                ": physical aliasing requires FullOverwrite, Clear, or Discard initialization",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto Validate(const PlacedBufferDesc& desc,
                                   const BackingBlockDesc& backingDesc) -> Result<void> {
    if (desc.buffer.persistentHostWrite) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "PlacedBufferDesc: persistent host writes require a committed buffer",
            ErrorSubsystem::Rendering);
    }
    auto common =
        ValidatePlacedCommon(desc.backingBlock, desc.offset, desc.requiredAllocationSize,
                             desc.requiredAllocationAlignment, desc.memoryTypeBits,
                             desc.initialization, desc.physicalAliasingEnabled, backingDesc,
                             PlacedResourceKind::Buffer, "RhiPlacedBufferDesc");
    if (common.IsErr()) {
        return common;
    }
    auto bufferValidation = Validate(desc.buffer);
    if (bufferValidation.IsErr()) {
        return bufferValidation;
    }
    if (desc.buffer.size > backingDesc.size - desc.offset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RhiPlacedBufferDesc: buffer exceeds backing block range",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.requiredAllocationSize < desc.buffer.size) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RhiPlacedBufferDesc: required allocation size is smaller than buffer size",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto Validate(const PlacedTextureDesc& desc,
                                   const BackingBlockDesc& backingDesc) -> Result<void> {
    auto common =
        ValidatePlacedCommon(desc.backingBlock, desc.offset, desc.requiredAllocationSize,
                             desc.requiredAllocationAlignment, desc.memoryTypeBits,
                             desc.initialization, desc.physicalAliasingEnabled, backingDesc,
                             PlacedResourceKind::Texture, "RhiPlacedTextureDesc");
    if (common.IsErr()) {
        return common;
    }
    return Validate(desc.texture);
}

[[nodiscard]] inline auto Validate(const SamplerDesc& desc) -> Result<void> {
    const auto knownFilter = [](FilterMode mode) {
        return mode == FilterMode::Nearest || mode == FilterMode::Linear;
    };
    const auto knownAddress = [](AddressMode mode) {
        switch (mode) {
        case AddressMode::Repeat:
        case AddressMode::MirroredRepeat:
        case AddressMode::ClampToEdge:
        case AddressMode::ClampToBorder:
            return true;
        }
        return false;
    };
    if (!knownFilter(desc.minFilter) || !knownFilter(desc.magFilter) ||
        !knownFilter(desc.mipFilter)) {
        return Result<void>::Err(ErrorCode::InvalidData, "SamplerDesc: unknown filter mode",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!knownAddress(desc.addressU) || !knownAddress(desc.addressV) ||
        !knownAddress(desc.addressW)) {
        return Result<void>::Err(ErrorCode::InvalidData, "SamplerDesc: unknown address mode",
                                 duct::ErrorSubsystem::Rendering);
    }
    switch (desc.compareOp) {
    case CompareOp::Never:
    case CompareOp::Less:
    case CompareOp::Equal:
    case CompareOp::LessOrEqual:
    case CompareOp::Greater:
    case CompareOp::NotEqual:
    case CompareOp::GreaterOrEqual:
    case CompareOp::Always:
        break;
    default:
        return Result<void>::Err(ErrorCode::InvalidData, "SamplerDesc: unknown compare operation",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!std::isfinite(desc.mipLodBias)) {
        return Result<void>::Err(ErrorCode::InvalidData, "SamplerDesc: mipLodBias must be finite",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!std::isfinite(desc.minLod) || !std::isfinite(desc.maxLod)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SamplerDesc: minLod and maxLod must be finite",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.minLod < 0.0f || desc.maxLod < 0.0f) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SamplerDesc: minLod and maxLod must be >= 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.minLod > desc.maxLod) {
        return Result<void>::Err(ErrorCode::InvalidData, "SamplerDesc: minLod must be <= maxLod",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!std::isfinite(desc.maxAnisotropy) || desc.maxAnisotropy < 1.0f) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SamplerDesc: maxAnisotropy must be finite and >= 1.0",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto Validate(const BufferTextureCopyRegion& region) -> Result<void> {
    if (region.width == 0 || region.height == 0 || region.depth == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BufferTextureCopyRegion: width/height/depth must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (region.bufferRowLength != 0 && region.bufferRowLength < region.width) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BufferTextureCopyRegion: bufferRowLength must be 0 or >= width",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (region.bufferImageHeight != 0 && region.bufferImageHeight < region.height) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "BufferTextureCopyRegion: bufferImageHeight must be 0 or >= height",
            duct::ErrorSubsystem::Rendering);
    }
    if (region.bufferOffset % 4 != 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BufferTextureCopyRegion: bufferOffset must be 4-byte aligned",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

} // namespace duct::rhi
