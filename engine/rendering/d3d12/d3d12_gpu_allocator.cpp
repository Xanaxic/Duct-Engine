#include "d3d12_gpu_allocator.h"

#include "d3d12_device_lost.h"
#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"

#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#define D3D12MA_D3D12_HEADERS_ALREADY_INCLUDED
#include <D3D12MemAlloc.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include <algorithm>
#include <cstddef>
#include <limits>
#include <string>
#include <utility>

namespace duct::rhi::d3d12 {

namespace {

constexpr std::uint32_t kPlacedResourceFamilyCount = 4;

[[nodiscard]] auto DomainIndex(GpuAllocationDomain domain) noexcept -> std::size_t {
    return static_cast<std::size_t>(domain);
}

[[nodiscard]] auto ToWideName(const char* name) -> std::wstring {
    std::wstring wide;
    for (const char* cursor = name; cursor != nullptr && *cursor != '\0'; ++cursor) {
        const unsigned char value = static_cast<unsigned char>(*cursor);
        wide.push_back(value < 0x80 ? static_cast<wchar_t>(value) : L'?');
    }
    return wide;
}

[[nodiscard]] auto D3D12MAResultToErrorCode(HRESULT result) noexcept -> ErrorCode {
    return result == E_OUTOFMEMORY ? ErrorCode::OutOfGPUMemory : ErrorCode::InvalidData;
}

[[nodiscard]] auto BuildAllocationContext(const GpuAllocationCreateInfo& createInfo)
    -> std::string {
    std::string message = std::string(ToString(createInfo.resourceKind)) +
                          " allocation: size=" + std::to_string(createInfo.size) +
                          ", domain=" + ToString(createInfo.domain);
    if (createInfo.debugName != nullptr) {
        message += ", name='";
        message += createInfo.debugName;
        message += "'";
    }
    return message;
}

[[nodiscard]] auto ToD3D12Format(Format format) noexcept -> DXGI_FORMAT {
    switch (format) {
    case Format::B8G8R8A8_UNorm:
        return DXGI_FORMAT_B8G8R8A8_UNORM;
    case Format::R8G8B8A8_UNorm:
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    case Format::B8G8R8A8_SRGB:
        return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    case Format::R8G8B8A8_SRGB:
        return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    case Format::R16G16B16A16_SFloat:
        return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case Format::R16G16_SFloat:
        return DXGI_FORMAT_R16G16_FLOAT;
    case Format::D32_SFloat:
        return DXGI_FORMAT_D32_FLOAT;
    case Format::D16_UNorm:
        return DXGI_FORMAT_D16_UNORM;
    case Format::Undefined:
        break;
    }
    return DXGI_FORMAT_UNKNOWN;
}

[[nodiscard]] auto ToD3D12TextureResourceFormat(Format format, TextureUsage usage) noexcept
    -> DXGI_FORMAT {
    if (HasAnyFlag(usage, TextureUsage::Sampled)) {
        if (format == Format::D32_SFloat) {
            return DXGI_FORMAT_R32_TYPELESS;
        }
        if (format == Format::D16_UNorm) {
            return DXGI_FORMAT_R16_TYPELESS;
        }
    }
    return ToD3D12Format(format);
}

[[nodiscard]] auto MipExtent(std::uint32_t baseExtent, std::uint32_t mipLevel) noexcept
    -> std::uint32_t {
    return std::max(1u, baseExtent >> mipLevel);
}

[[nodiscard]] auto BytesPerTexel(Format format) noexcept -> std::uint64_t {
    switch (format) {
    case Format::B8G8R8A8_UNorm:
    case Format::R8G8B8A8_UNorm:
    case Format::B8G8R8A8_SRGB:
    case Format::R8G8B8A8_SRGB:
    case Format::R16G16_SFloat:
    case Format::D32_SFloat:
        return 4;
    case Format::D16_UNorm:
        return 2;
    case Format::R16G16B16A16_SFloat:
        return 8;
    case Format::Undefined:
        break;
    }
    return 0;
}

[[nodiscard]] auto ApproxTextureBytes(const TextureDesc& desc) noexcept -> std::uint64_t {
    const std::uint64_t bytesPerTexel = BytesPerTexel(desc.format);
    if (bytesPerTexel == 0) {
        return 0;
    }

    std::uint64_t total = 0;
    for (std::uint32_t mip = 0; mip < desc.mipLevels; ++mip) {
        total += static_cast<std::uint64_t>(MipExtent(desc.width, mip)) *
                 static_cast<std::uint64_t>(MipExtent(desc.height, mip)) *
                 static_cast<std::uint64_t>(desc.depth) *
                 static_cast<std::uint64_t>(desc.arrayLayers) * bytesPerTexel;
    }
    return total * static_cast<std::uint64_t>(desc.samples);
}

[[nodiscard]] auto BufferFlags(BufferUsage usage) noexcept -> D3D12_RESOURCE_FLAGS {
    D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE;
    if (HasAnyFlag(usage, BufferUsage::Storage)) {
        flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    }
    return flags;
}

[[nodiscard]] auto TextureFlags(TextureUsage usage) noexcept -> D3D12_RESOURCE_FLAGS {
    D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE;
    if (HasAnyFlag(usage, TextureUsage::ColorAttachment)) {
        flags |= D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    }
    if (HasAnyFlag(usage, TextureUsage::DepthStencilAttachment)) {
        flags |= D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    }
    return flags;
}

[[nodiscard]] auto BackingHeapFlags(PlacedResourceKind allowedResourceKinds) noexcept
    -> D3D12_HEAP_FLAGS {
    const bool allowsBuffer = HasAnyFlag(allowedResourceKinds, PlacedResourceKind::Buffer);
    const bool allowsTexture = HasAnyFlag(allowedResourceKinds, PlacedResourceKind::Texture);
    if (allowsBuffer && !allowsTexture) {
        return D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;
    }
    return D3D12_HEAP_FLAG_NONE;
}

[[nodiscard]] auto PlacedResourceFamily(PlacedResourceKind resourceKind,
                                        const D3D12_RESOURCE_DESC& resourceDesc)
    -> Result<std::uint32_t> {
    if (resourceKind == PlacedResourceKind::Buffer) {
        if (resourceDesc.Dimension != D3D12_RESOURCE_DIMENSION_BUFFER) {
            return Result<std::uint32_t>::Err(
                ErrorCode::InvalidData,
                "D3D12 placed compatibility mask: buffer kind requires a buffer resource desc",
                duct::ErrorSubsystem::Rendering);
        }
        return Result<std::uint32_t>::Ok(0);
    }
    if (resourceKind == PlacedResourceKind::Texture) {
        if (resourceDesc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D) {
            return Result<std::uint32_t>::Err(
                ErrorCode::InvalidData,
                "D3D12 placed compatibility mask: texture kind requires a texture2D resource desc",
                duct::ErrorSubsystem::Rendering);
        }
        constexpr D3D12_RESOURCE_FLAGS kRtDsFlags =
            D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        return Result<std::uint32_t>::Ok((resourceDesc.Flags & kRtDsFlags) != 0 ? 2 : 1);
    }
    return Result<std::uint32_t>::Err(
        ErrorCode::InvalidData,
        "D3D12 placed compatibility mask: resource kind must be exactly Buffer or Texture",
        duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto IsResidencyRiskDomain(GpuAllocationDomain domain) noexcept -> bool {
    return domain == GpuAllocationDomain::DeviceLocal ||
           domain == GpuAllocationDomain::DeviceLocalHostVisible ||
           domain == GpuAllocationDomain::TransientFrame ||
           domain == GpuAllocationDomain::BackendPrivate;
}

[[nodiscard]] auto ValidateTextureDesc(const TextureDesc& desc) -> Result<void> {
    DUCT_TRY(Validate(desc));
    if (HasAnyFlag(desc.usage, TextureUsage::Storage)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 texture Storage usage is unsupported",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.samples != 1) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 texture samples must be 1 until MSAA support is wired",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.arrayLayers > std::numeric_limits<UINT16>::max()) {
        return Result<void>::Err(ErrorCode::InvalidData, "D3D12 texture arrayLayers exceeds UINT16",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.mipLevels > std::numeric_limits<UINT16>::max()) {
        return Result<void>::Err(ErrorCode::InvalidData, "D3D12 texture mipLevels exceeds UINT16",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (ToD3D12Format(desc.format) == DXGI_FORMAT_UNKNOWN) {
        return Result<void>::Err(ErrorCode::InvalidData, "D3D12 texture format is unsupported",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

} // namespace

auto ToString(GpuAllocationDomain domain) noexcept -> const char* {
    switch (domain) {
    case GpuAllocationDomain::DeviceLocal:
        return "DeviceLocal";
    case GpuAllocationDomain::DeviceLocalHostVisible:
        return "DeviceLocalHostVisible";
    case GpuAllocationDomain::Upload:
        return "Upload";
    case GpuAllocationDomain::Readback:
        return "Readback";
    case GpuAllocationDomain::TransientFrame:
        return "TransientFrame";
    case GpuAllocationDomain::BackendPrivate:
        return "BackendPrivate";
    case GpuAllocationDomain::Count:
        break;
    }
    return "Unknown";
}

auto ToString(GpuAllocationResourceKind kind) noexcept -> const char* {
    switch (kind) {
    case GpuAllocationResourceKind::Buffer:
        return "Buffer";
    case GpuAllocationResourceKind::Texture:
        return "Texture";
    case GpuAllocationResourceKind::BackendPrivate:
        return "BackendPrivate";
    }
    return "Unknown";
}

auto DomainForMemoryUsage(MemoryUsage usage) noexcept -> GpuAllocationDomain {
    switch (usage) {
    case MemoryUsage::GpuOnly:
        return GpuAllocationDomain::DeviceLocal;
    case MemoryUsage::CpuToGpu:
        return GpuAllocationDomain::Upload;
    case MemoryUsage::GpuToCpu:
        return GpuAllocationDomain::Readback;
    }
    return GpuAllocationDomain::DeviceLocal;
}

auto DomainForGpuMemoryDomain(GpuMemoryDomain domain) noexcept -> GpuAllocationDomain {
    switch (domain) {
    case GpuMemoryDomain::DeviceLocal:
    case GpuMemoryDomain::AccelerationStructure:
    case GpuMemoryDomain::AccelerationStructureScratch:
        return GpuAllocationDomain::DeviceLocal;
    case GpuMemoryDomain::DeviceLocalHostVisible:
        return GpuAllocationDomain::DeviceLocalHostVisible;
    case GpuMemoryDomain::Upload:
        return GpuAllocationDomain::Upload;
    case GpuMemoryDomain::Readback:
        return GpuAllocationDomain::Readback;
    case GpuMemoryDomain::TransientFrame:
        return GpuAllocationDomain::TransientFrame;
    case GpuMemoryDomain::BackendPrivate:
        return GpuAllocationDomain::BackendPrivate;
    }
    return GpuAllocationDomain::DeviceLocal;
}

auto RequiresGpuVirtualAddress(const BufferDesc& desc) noexcept -> bool {
    return HasAnyFlag(desc.usage, BufferUsage::DeviceAddressable);
}

auto BuildGpuAllocationPolicy(GpuAllocationDomain domain) noexcept -> GpuAllocationPolicy {
    switch (domain) {
    case GpuAllocationDomain::DeviceLocal:
    case GpuAllocationDomain::DeviceLocalHostVisible:
    case GpuAllocationDomain::TransientFrame:
    case GpuAllocationDomain::BackendPrivate:
        return GpuAllocationPolicy{
            .heapType = D3D12_HEAP_TYPE_DEFAULT,
            .cpuVisible = domain == GpuAllocationDomain::DeviceLocalHostVisible,
            .prefersDeviceLocal = true,
        };
    case GpuAllocationDomain::Upload:
        return GpuAllocationPolicy{
            .heapType = D3D12_HEAP_TYPE_UPLOAD,
            .cpuVisible = true,
            .prefersDeviceLocal = false,
        };
    case GpuAllocationDomain::Readback:
        return GpuAllocationPolicy{
            .heapType = D3D12_HEAP_TYPE_READBACK,
            .cpuVisible = true,
            .prefersDeviceLocal = false,
        };
    case GpuAllocationDomain::Count:
        break;
    }
    return {};
}

auto MakeBackingAllocationCreateInfo(const BackingBlockDesc& desc)
    -> Result<GpuAllocationCreateInfo> {
    DUCT_TRY(Validate(desc));

    return Result<GpuAllocationCreateInfo>::Ok(GpuAllocationCreateInfo{
        .size = desc.size,
        .alignment = desc.alignment,
        .domain = DomainForGpuMemoryDomain(desc.domain),
        .resourceKind = GpuAllocationResourceKind::BackendPrivate,
        .debugName = desc.debugName,
        .budgetClass = desc.budgetClass,
        .heapFlags = BackingHeapFlags(desc.allowedResourceKinds),
    });
}

auto MakeBufferAllocationCreateInfo(const BufferDesc& desc) -> Result<GpuAllocationCreateInfo> {
    DUCT_TRY(Validate(desc));

    return Result<GpuAllocationCreateInfo>::Ok(GpuAllocationCreateInfo{
        .size = desc.size,
        .alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT,
        .domain = DomainForMemoryUsage(desc.memoryUsage),
        .resourceKind = GpuAllocationResourceKind::Buffer,
        .debugName = desc.debugName,
        .budgetClass = desc.memoryUsage == MemoryUsage::GpuToCpu ? GpuMemoryBudgetClass::Readback
                                                                 : GpuMemoryBudgetClass::Default,
        .heapFlags = D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS,
    });
}

auto MakeTextureAllocationCreateInfo(const TextureDesc& desc) -> Result<GpuAllocationCreateInfo> {
    DUCT_TRY(ValidateTextureDesc(desc));

    return Result<GpuAllocationCreateInfo>::Ok(GpuAllocationCreateInfo{
        .size = ApproxTextureBytes(desc),
        .alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT,
        .domain = GpuAllocationDomain::DeviceLocal,
        .resourceKind = GpuAllocationResourceKind::Texture,
        .debugName = desc.debugName,
        .budgetClass = GpuMemoryBudgetClass::Default,
        .heapFlags = D3D12_HEAP_FLAG_NONE,
    });
}

auto MakeBufferResourceDesc(const BufferDesc& desc) -> Result<D3D12_RESOURCE_DESC> {
    DUCT_TRY(Validate(desc));

    D3D12_RESOURCE_DESC resourceDesc{};
    resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    resourceDesc.Alignment = 0;
    resourceDesc.Width = desc.size;
    resourceDesc.Height = 1;
    resourceDesc.DepthOrArraySize = 1;
    resourceDesc.MipLevels = 1;
    resourceDesc.Format = DXGI_FORMAT_UNKNOWN;
    resourceDesc.SampleDesc.Count = 1;
    resourceDesc.SampleDesc.Quality = 0;
    resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    resourceDesc.Flags = BufferFlags(desc.usage);
    return Result<D3D12_RESOURCE_DESC>::Ok(resourceDesc);
}

auto MakeTextureResourceDesc(const TextureDesc& desc) -> Result<D3D12_RESOURCE_DESC> {
    DUCT_TRY(ValidateTextureDesc(desc));

    const DXGI_FORMAT format = ToD3D12TextureResourceFormat(desc.format, desc.usage);

    D3D12_RESOURCE_DESC resourceDesc{};
    resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    resourceDesc.Alignment = 0;
    resourceDesc.Width = desc.width;
    resourceDesc.Height = desc.height;
    resourceDesc.DepthOrArraySize = static_cast<UINT16>(desc.arrayLayers);
    resourceDesc.MipLevels = static_cast<UINT16>(desc.mipLevels);
    resourceDesc.Format = format;
    resourceDesc.SampleDesc.Count = desc.samples;
    resourceDesc.SampleDesc.Quality = 0;
    resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    resourceDesc.Flags = TextureFlags(desc.usage);
    return Result<D3D12_RESOURCE_DESC>::Ok(resourceDesc);
}

auto MakeOptimizedClearValue(const TextureDesc& desc) -> Result<std::optional<D3D12_CLEAR_VALUE>> {
    DUCT_TRY(ValidateTextureDesc(desc));
    if (!desc.optimizedClearValue.has_value()) {
        return Result<std::optional<D3D12_CLEAR_VALUE>>::Ok(std::nullopt);
    }

    D3D12_CLEAR_VALUE clearValue{};
    clearValue.Format = ToD3D12Format(desc.format);
    if (IsDepthFormat(desc.format)) {
        clearValue.DepthStencil.Depth = desc.optimizedClearValue->depth;
        clearValue.DepthStencil.Stencil = 0;
    } else {
        clearValue.Color[0] = desc.optimizedClearValue->color.r;
        clearValue.Color[1] = desc.optimizedClearValue->color.g;
        clearValue.Color[2] = desc.optimizedClearValue->color.b;
        clearValue.Color[3] = desc.optimizedClearValue->color.a;
    }
    return Result<std::optional<D3D12_CLEAR_VALUE>>::Ok(clearValue);
}

auto PlacedResourceCompatibilityMask(PlacedResourceKind resourceKind, GpuMemoryDomain domain,
                                     const D3D12_RESOURCE_DESC& resourceDesc)
    -> Result<std::uint32_t> {
    auto family = PlacedResourceFamily(resourceKind, resourceDesc);
    if (family.IsErr()) {
        return Result<std::uint32_t>::Err(std::move(family).TakeError());
    }

    const auto allocationDomain = DomainForGpuMemoryDomain(domain);
    if (allocationDomain == GpuAllocationDomain::Count) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          "D3D12 placed compatibility mask: invalid memory domain",
                                          duct::ErrorSubsystem::Rendering);
    }

    const std::uint32_t bit =
        static_cast<std::uint32_t>(allocationDomain) * kPlacedResourceFamilyCount + family.Unwrap();
    if (bit >= 32) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData,
            "D3D12 placed compatibility mask: domain/family key exceeds uint32 mask capacity",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<std::uint32_t>::Ok(1u << bit);
}

void GpuAllocatorStats::RecordAllocation(GpuAllocationDomain domain, std::uint64_t size) noexcept {
    if (domain == GpuAllocationDomain::Count) {
        return;
    }
    ++liveAllocationCount;
    liveBytes += size;
    liveBytesByDomain[DomainIndex(domain)] += size;
}

void GpuAllocatorStats::RecordRelease(GpuAllocationDomain domain, std::uint64_t size) noexcept {
    if (domain == GpuAllocationDomain::Count) {
        return;
    }
    if (liveAllocationCount > 0) {
        --liveAllocationCount;
    }
    liveBytes = liveBytes >= size ? liveBytes - size : 0;
    auto& domainBytes = liveBytesByDomain[DomainIndex(domain)];
    domainBytes = domainBytes >= size ? domainBytes - size : 0;
}

void GpuAllocatorStats::RecordResidencyRiskPlacement(GpuAllocationDomain domain,
                                                     GpuAllocationResourceKind resourceKind,
                                                     const char* debugName, std::uint64_t size) {
    ++residencyRiskPlacementCount;
    placementDiagnostics.push_back(GpuPressureDiagnostic{
        .kind = GpuPressureDiagnosticKind::NonPreferredHeapPlacement,
        .severity = GpuDiagnosticSeverity::Warning,
        .pressureLevel = GpuMemoryPressureLevel::Warning,
        .owner = "RHI/D3D12",
        .handleKind = ToString(resourceKind),
        .debugName = debugName == nullptr ? std::string{} : std::string(debugName),
        .message = std::string("residency-risk placement for ") + ToString(domain),
        .bytes = size,
    });
}

auto GpuAllocatorStats::CapturePlacementDiagnostics() const -> std::vector<GpuPressureDiagnostic> {
    return placementDiagnostics;
}

auto GpuAllocatorStats::LiveBytesForDomain(GpuAllocationDomain domain) const noexcept
    -> std::uint64_t {
    if (domain == GpuAllocationDomain::Count) {
        return 0;
    }
    return liveBytesByDomain[DomainIndex(domain)];
}

GpuAllocation::GpuAllocation(D3D12MA::Allocation* allocation, std::uint64_t size,
                             std::uint64_t offset, GpuAllocationDomain domain,
                             GpuAllocationResourceKind resourceKind, std::string debugName,
                             std::uint64_t creationSerial, GpuMemoryBudgetClass budgetClass,
                             bool cpuVisible, bool committedResourceHeap)
    : allocation_(allocation), size_(size), offset_(offset), domain_(domain),
      resourceKind_(resourceKind), debugName_(std::move(debugName)),
      creationSerial_(creationSerial), budgetClass_(budgetClass), cpuVisible_(cpuVisible),
      committedResourceHeap_(committedResourceHeap) {}

GpuAllocation::~GpuAllocation() {
    DUCT_ASSERT(!IsValid(), "GpuAllocation must be released before destruction");
}

GpuAllocation::GpuAllocation(GpuAllocation&& other) noexcept
    : allocation_(other.allocation_), size_(other.size_), offset_(other.offset_),
      domain_(other.domain_), resourceKind_(other.resourceKind_),
      debugName_(std::move(other.debugName_)), creationSerial_(other.creationSerial_),
      budgetClass_(other.budgetClass_), cpuVisible_(other.cpuVisible_),
      committedResourceHeap_(other.committedResourceHeap_) {
    other.ResetNoRelease();
}

auto GpuAllocation::operator=(GpuAllocation&& other) noexcept -> GpuAllocation& {
    if (this != &other) {
        DUCT_ASSERT(!IsValid(),
                    "GpuAllocation must be released before move assignment overwrites it");
        allocation_ = other.allocation_;
        size_ = other.size_;
        offset_ = other.offset_;
        domain_ = other.domain_;
        resourceKind_ = other.resourceKind_;
        debugName_ = std::move(other.debugName_);
        creationSerial_ = other.creationSerial_;
        budgetClass_ = other.budgetClass_;
        cpuVisible_ = other.cpuVisible_;
        committedResourceHeap_ = other.committedResourceHeap_;
        other.ResetNoRelease();
    }
    return *this;
}

void GpuAllocation::ResetNoRelease() noexcept {
    allocation_ = nullptr;
    size_ = 0;
    offset_ = 0;
    domain_ = GpuAllocationDomain::DeviceLocal;
    resourceKind_ = GpuAllocationResourceKind::Buffer;
    debugName_.clear();
    creationSerial_ = 0;
    budgetClass_ = GpuMemoryBudgetClass::Default;
    cpuVisible_ = false;
    committedResourceHeap_ = false;
}

GpuAllocator::~GpuAllocator() {
    if (allocator_ == nullptr) {
        return;
    }
    if (stats_.liveAllocationCount != 0) {
        DUCT_LOG_ERROR(
            log::Category{"D3D12"}, "GpuAllocator destroyed with %u live allocations (%llu bytes)",
            stats_.liveAllocationCount, static_cast<unsigned long long>(stats_.liveBytes));
        DUCT_ASSERT(false, "GpuAllocator destroyed with live allocations");
        allocator_->Release();
        allocator_ = nullptr;
        stats_ = {};
        capabilities_ = {};
        nextCreationSerial_ = 1;
        enableDebugLabels_ = false;
        return;
    }

    auto reset = Reset();
    if (reset.IsErr()) {
        DUCT_LOG_ERROR(log::Category{"D3D12"}, "GpuAllocator reset failed during destruction: %.*s",
                       static_cast<int>(reset.GetError().Message().size()),
                       reset.GetError().Message().data());
        DUCT_ASSERT(false, "GpuAllocator reset failed during destruction");
    }
}

GpuAllocator::GpuAllocator(GpuAllocator&& other) noexcept
    : allocator_(other.allocator_), stats_(std::move(other.stats_)),
      capabilities_(other.capabilities_), nextCreationSerial_(other.nextCreationSerial_),
      enableDebugLabels_(other.enableDebugLabels_) {
    other.allocator_ = nullptr;
    other.stats_ = {};
    other.capabilities_ = {};
    other.nextCreationSerial_ = 1;
    other.enableDebugLabels_ = false;
}

auto GpuAllocator::operator=(GpuAllocator&& other) noexcept -> GpuAllocator& {
    if (this != &other) {
        if (allocator_ != nullptr) {
            if (stats_.liveAllocationCount != 0) {
                DUCT_LOG_ERROR(log::Category{"D3D12"},
                               "GpuAllocator move assignment rejected with %u live allocations "
                               "(%llu bytes)",
                               stats_.liveAllocationCount,
                               static_cast<unsigned long long>(stats_.liveBytes));
                DUCT_ASSERT(false, "GpuAllocator move assignment overwrites live allocator");
                return *this;
            }
            auto reset = Reset();
            if (reset.IsErr()) {
                DUCT_LOG_ERROR(log::Category{"D3D12"},
                               "GpuAllocator reset failed before move assignment: %.*s",
                               static_cast<int>(reset.GetError().Message().size()),
                               reset.GetError().Message().data());
                DUCT_ASSERT(false, "GpuAllocator reset failed before move assignment");
                return *this;
            }
        }

        allocator_ = other.allocator_;
        stats_ = std::move(other.stats_);
        capabilities_ = other.capabilities_;
        nextCreationSerial_ = other.nextCreationSerial_;
        enableDebugLabels_ = other.enableDebugLabels_;

        other.allocator_ = nullptr;
        other.stats_ = {};
        other.capabilities_ = {};
        other.nextCreationSerial_ = 1;
        other.enableDebugLabels_ = false;
    }
    return *this;
}

auto GpuAllocator::Init(const GpuAllocatorInitInfo& initInfo) -> Result<void> {
    if (stats_.liveAllocationCount != 0) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "GpuAllocator::Init rejected with %u live allocations",
                       stats_.liveAllocationCount);
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "GpuAllocator::Init requires all allocations to be released first",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (allocator_ != nullptr) {
        allocator_->Release();
        allocator_ = nullptr;
    }
    if (initInfo.adapter == nullptr || initInfo.device == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "GpuAllocator::Init requires IDXGIAdapter and ID3D12Device",
                                 duct::ErrorSubsystem::Rendering);
    }

    D3D12MA::ALLOCATOR_DESC allocatorDesc{};
    allocatorDesc.Flags =
        static_cast<D3D12MA::ALLOCATOR_FLAGS>(D3D12MA_RECOMMENDED_ALLOCATOR_FLAGS);
    allocatorDesc.pAdapter = initInfo.adapter;
    allocatorDesc.pDevice = initInfo.device;

    D3D12MA::Allocator* allocator = nullptr;
    const HRESULT result = D3D12MA::CreateAllocator(&allocatorDesc, &allocator);
    if (FAILED(result)) {
        return Result<void>::Err(
            MakeError("D3D12MA::CreateAllocator", result, D3D12MAResultToErrorCode(result)));
    }

    allocator_ = allocator;
    stats_ = {};
    capabilities_ = GpuAllocatorCapabilities{
        .uma = allocator_->IsUMA() == TRUE,
        .cacheCoherentUma = allocator_->IsCacheCoherentUMA() == TRUE,
        .gpuUploadHeapSupported = allocator_->IsGPUUploadHeapSupported() == TRUE,
        .cpuVisibleDeviceLocalDirectWrite = allocator_->IsGPUUploadHeapSupported() == TRUE ||
                                            allocator_->IsCacheCoherentUMA() == TRUE,
        .bufferGpuVirtualAddress = initInfo.enableGpuVirtualAddress,
    };
    nextCreationSerial_ = 1;
    enableDebugLabels_ = initInfo.enableDebugLabels;

    DUCT_LOG_INFO(log::Category{"D3D12"},
                  "D3D12MA allocator initialized (UMA=%u, cacheCoherentUMA=%u, "
                  "gpuUploadHeap=%u, directWrite=%u, gpuVA=%u)",
                  capabilities_.uma ? 1u : 0u, capabilities_.cacheCoherentUma ? 1u : 0u,
                  capabilities_.gpuUploadHeapSupported ? 1u : 0u,
                  capabilities_.cpuVisibleDeviceLocalDirectWrite ? 1u : 0u,
                  capabilities_.bufferGpuVirtualAddress ? 1u : 0u);
    return Result<void>::Ok();
}

auto GpuAllocator::Reset() -> Result<void> {
    if (stats_.liveAllocationCount != 0) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "GpuAllocator::Reset rejected with %u live allocations (%llu bytes)",
                       stats_.liveAllocationCount,
                       static_cast<unsigned long long>(stats_.liveBytes));
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "GpuAllocator::Reset requires all allocations to be released first",
            duct::ErrorSubsystem::Rendering);
    }
    if (allocator_ != nullptr) {
        allocator_->Release();
        allocator_ = nullptr;
    }
    stats_ = {};
    capabilities_ = {};
    nextCreationSerial_ = 1;
    enableDebugLabels_ = false;
    return Result<void>::Ok();
}

auto GpuAllocator::AllocateBackingBlock(const BackingBlockDesc& desc) -> Result<GpuAllocation> {
    auto createInfoResult = MakeBackingAllocationCreateInfo(desc);
    if (createInfoResult.IsErr()) {
        return Result<GpuAllocation>::Err(std::move(createInfoResult).TakeError());
    }
    if (allocator_ == nullptr) {
        return Result<GpuAllocation>::Err(
            ErrorCode::NotInitialized,
            "D3D12MA allocator is not initialized; D3D12 backing allocation requires the "
            "backend-private D3D12MA boundary",
            duct::ErrorSubsystem::Rendering);
    }

    auto createInfo = createInfoResult.Unwrap();
    if (createInfo.domain == GpuAllocationDomain::DeviceLocalHostVisible &&
        !capabilities_.cpuVisibleDeviceLocalDirectWrite) {
        return Result<GpuAllocation>::Err(
            ErrorCode::InvalidData,
            "GpuAllocator: DeviceLocalHostVisible requested but this adapter does not "
            "expose a D3D12MA-backed UMA/GPU-upload direct-write path",
            duct::ErrorSubsystem::Rendering);
    }

    const auto policy = BuildGpuAllocationPolicy(createInfo.domain);
    D3D12MA::ALLOCATION_DESC allocationDesc{};
    allocationDesc.HeapType = policy.heapType;
    allocationDesc.ExtraHeapFlags = createInfo.heapFlags;

    D3D12_RESOURCE_ALLOCATION_INFO allocationInfo{};
    allocationInfo.SizeInBytes = createInfo.size;
    allocationInfo.Alignment = createInfo.alignment;

    D3D12MA::Allocation* allocation = nullptr;
    const HRESULT result =
        allocator_->AllocateMemory(&allocationDesc, &allocationInfo, &allocation);
    if (FAILED(result)) {
        return Result<GpuAllocation>::Err(
            MakeError("D3D12MA::Allocator::AllocateMemory", result,
                      D3D12MAResultToErrorCode(result))
                .WithContext("allocating " + BuildAllocationContext(createInfo)));
    }

    if (enableDebugLabels_ && createInfo.debugName != nullptr) {
        const std::wstring name = ToWideName(createInfo.debugName);
        allocation->SetName(name.c_str());
    }

    const bool committedResourceHeap = allocation->GetHeap() == nullptr;
    if (committedResourceHeap && IsResidencyRiskDomain(createInfo.domain)) {
        stats_.RecordResidencyRiskPlacement(createInfo.domain, createInfo.resourceKind,
                                            createInfo.debugName, createInfo.size);
        DUCT_LOG_WARN(log::Category{"D3D12"},
                      "D3D12MA returned committed-resource backing for %s; residency priority is "
                      "less granular than placed heap tracking (name=%s)",
                      ToString(createInfo.domain),
                      createInfo.debugName != nullptr ? createInfo.debugName : "(unnamed)");
    }

    const std::uint64_t actualSize = allocation->GetSize();
    stats_.RecordAllocation(createInfo.domain, actualSize);
    return Result<GpuAllocation>::Ok(GpuAllocation(
        allocation, actualSize, allocation->GetOffset(), createInfo.domain, createInfo.resourceKind,
        createInfo.debugName != nullptr ? createInfo.debugName : "", nextCreationSerial_++,
        createInfo.budgetClass, policy.cpuVisible, committedResourceHeap));
}

auto GpuAllocator::CreateCommittedResource(const GpuAllocationCreateInfo& createInfo,
                                           const D3D12_RESOURCE_DESC& resourceDesc,
                                           D3D12_RESOURCE_STATES initialState,
                                           const D3D12_CLEAR_VALUE* optimizedClearValue)
    -> Result<GpuResourceAllocation> {
    if (allocator_ == nullptr) {
        return Result<GpuResourceAllocation>::Err(
            ErrorCode::NotInitialized,
            "GpuAllocator::CreateCommittedResource requires initialized D3D12MA allocator",
            duct::ErrorSubsystem::Rendering);
    }
    if (createInfo.domain == GpuAllocationDomain::DeviceLocalHostVisible &&
        !capabilities_.cpuVisibleDeviceLocalDirectWrite) {
        return Result<GpuResourceAllocation>::Err(
            ErrorCode::InvalidData,
            "GpuAllocator: DeviceLocalHostVisible requested but this adapter does not "
            "expose a D3D12MA-backed UMA/GPU-upload direct-write path",
            duct::ErrorSubsystem::Rendering);
    }

    const auto policy = BuildGpuAllocationPolicy(createInfo.domain);
    D3D12MA::ALLOCATION_DESC allocationDesc{};
    allocationDesc.HeapType = policy.heapType;
    allocationDesc.ExtraHeapFlags = createInfo.heapFlags;

    D3D12MA::Allocation* allocation = nullptr;
    Microsoft::WRL::ComPtr<ID3D12Resource> resource;
    const HRESULT result = allocator_->CreateResource(&allocationDesc, &resourceDesc, initialState,
                                                      optimizedClearValue, &allocation,
                                                      IID_PPV_ARGS(resource.GetAddressOf()));
    if (FAILED(result)) {
        return Result<GpuResourceAllocation>::Err(
            MakeError("D3D12MA::Allocator::CreateResource", result,
                      D3D12MAResultToErrorCode(result))
                .WithContext("allocating " + BuildAllocationContext(createInfo)));
    }
    if (allocation == nullptr || resource == nullptr) {
        if (allocation != nullptr) {
            allocation->Release();
        }
        return Result<GpuResourceAllocation>::Err(
            ErrorCode::InvalidData,
            "D3D12MA::Allocator::CreateResource returned success without allocation/resource",
            duct::ErrorSubsystem::Rendering);
    }

    if (enableDebugLabels_ && createInfo.debugName != nullptr) {
        const std::wstring name = ToWideName(createInfo.debugName);
        allocation->SetName(name.c_str());
        resource->SetName(name.c_str());
    }

    const bool committedResourceHeap = allocation->GetHeap() == nullptr;
    if (committedResourceHeap && IsResidencyRiskDomain(createInfo.domain)) {
        stats_.RecordResidencyRiskPlacement(createInfo.domain, createInfo.resourceKind,
                                            createInfo.debugName, allocation->GetSize());
    }

    stats_.RecordAllocation(createInfo.domain, allocation->GetSize());
    return Result<GpuResourceAllocation>::Ok(GpuResourceAllocation{
        .allocation = GpuAllocation(allocation, allocation->GetSize(), allocation->GetOffset(),
                                    createInfo.domain, createInfo.resourceKind,
                                    createInfo.debugName != nullptr ? createInfo.debugName : "",
                                    nextCreationSerial_++, createInfo.budgetClass,
                                    policy.cpuVisible, committedResourceHeap),
        .resource = std::move(resource),
    });
}

auto GpuAllocator::CreatePlacedResource(GpuAllocation& backingAllocation, std::uint64_t offset,
                                        const D3D12_RESOURCE_DESC& resourceDesc,
                                        D3D12_RESOURCE_STATES initialState,
                                        const D3D12_CLEAR_VALUE* optimizedClearValue)
    -> Result<Microsoft::WRL::ComPtr<ID3D12Resource>> {
    if (allocator_ == nullptr) {
        return Result<Microsoft::WRL::ComPtr<ID3D12Resource>>::Err(
            ErrorCode::NotInitialized,
            "GpuAllocator::CreatePlacedResource requires initialized D3D12MA allocator",
            duct::ErrorSubsystem::Rendering);
    }
    if (!backingAllocation.IsValid()) {
        return Result<Microsoft::WRL::ComPtr<ID3D12Resource>>::Err(
            ErrorCode::InvalidData,
            "GpuAllocator::CreatePlacedResource requires a live D3D12MA backing allocation",
            duct::ErrorSubsystem::Rendering);
    }
    if (backingAllocation.IsCommittedResourceHeap()) {
        return Result<Microsoft::WRL::ComPtr<ID3D12Resource>>::Err(
            ErrorCode::InvalidData,
            "GpuAllocator::CreatePlacedResource requires a D3D12MA allocation with an "
            "explicit heap; committed-resource backing cannot host placed resources",
            duct::ErrorSubsystem::Rendering);
    }

    Microsoft::WRL::ComPtr<ID3D12Resource> resource;
    const HRESULT result = allocator_->CreateAliasingResource(
        backingAllocation.allocation_, offset, &resourceDesc, initialState, optimizedClearValue,
        IID_PPV_ARGS(resource.GetAddressOf()));
    if (FAILED(result)) {
        GpuAllocationCreateInfo context{};
        context.size = backingAllocation.GetSize();
        context.alignment = 0;
        context.domain = backingAllocation.GetDomain();
        context.resourceKind = backingAllocation.GetResourceKind();
        context.debugName = backingAllocation.GetDebugName().c_str();
        return Result<Microsoft::WRL::ComPtr<ID3D12Resource>>::Err(
            MakeError("D3D12MA::Allocator::CreateAliasingResource", result,
                      D3D12MAResultToErrorCode(result))
                .WithContext("allocating " + BuildAllocationContext(context)));
    }
    if (resource == nullptr) {
        return Result<Microsoft::WRL::ComPtr<ID3D12Resource>>::Err(
            ErrorCode::InvalidData,
            "D3D12MA::Allocator::CreateAliasingResource returned success without resource",
            duct::ErrorSubsystem::Rendering);
    }

    return Result<Microsoft::WRL::ComPtr<ID3D12Resource>>::Ok(std::move(resource));
}

void GpuAllocator::Release(GpuAllocation& allocation) noexcept {
    if (!allocation.IsValid()) {
        return;
    }
    if (allocator_ == nullptr) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "GpuAllocator::Release rejected valid allocation after allocator "
                       "device was reset: serial=%llu size=%llu name=%s",
                       static_cast<unsigned long long>(allocation.creationSerial_),
                       static_cast<unsigned long long>(allocation.size_),
                       allocation.debugName_.empty() ? "(unnamed)" : allocation.debugName_.c_str());
        DUCT_ASSERT(false, "GpuAllocator::Release called after Reset");
        return;
    }

    allocation.allocation_->Release();
    stats_.RecordRelease(allocation.domain_, allocation.size_);
    allocation.ResetNoRelease();
}

void GpuAllocator::Release(GpuResourceAllocation& allocation) noexcept {
    allocation.resource.Reset();
    Release(allocation.allocation);
}

auto GpuAllocator::SampleBudget() const -> GpuBudgetSnapshot {
    GpuBudgetSnapshot snapshot{};
    if (allocator_ == nullptr) {
        snapshot.diagnostic =
            "GpuAllocator budget sampling requires an initialized D3D12MA allocator";
        return snapshot;
    }

    D3D12MA::Budget localBudget{};
    D3D12MA::Budget nonLocalBudget{};
    allocator_->GetBudget(&localBudget, &nonLocalBudget);
    snapshot.supported = true;
    snapshot.localUsage = localBudget.UsageBytes;
    snapshot.localBudget = localBudget.BudgetBytes;
    snapshot.nonLocalUsage = nonLocalBudget.UsageBytes;
    snapshot.nonLocalBudget = nonLocalBudget.BudgetBytes;
    return snapshot;
}

auto BuildMemoryBudgetSnapshot(const GpuBudgetSnapshot& budget) -> GpuMemoryBudgetSnapshot {
    if (!budget.supported) {
        return MakeUnsupportedMemoryBudgetSnapshot(
            "D3D12", budget.diagnostic.empty() ? "D3D12MA budget sampling is unavailable"
                                               : budget.diagnostic);
    }

    GpuMemoryBudgetSnapshot snapshot;
    snapshot.heaps.push_back(GpuMemoryHeapBudget{
        .domain = GpuMemoryDomain::DeviceLocal,
        .budgetClass = GpuMemoryBudgetClass::Default,
        .usageBytes = budget.localUsage,
        .budgetBytes = budget.localBudget,
        .budgetSupported = true,
        .debugName = "D3D12MA local memory",
    });
    // The non-local segment aggregates system memory that backs upload/readback heaps rather
    // than one public allocation domain, so it is reported as a backend-private bucket.
    snapshot.heaps.push_back(GpuMemoryHeapBudget{
        .domain = GpuMemoryDomain::BackendPrivate,
        .budgetClass = GpuMemoryBudgetClass::BackendPrivate,
        .usageBytes = budget.nonLocalUsage,
        .budgetBytes = budget.nonLocalBudget,
        .budgetSupported = true,
        .debugName = "D3D12MA non-local memory",
    });
    FinalizeBudgetSnapshot(snapshot);
    return snapshot;
}

} // namespace duct::rhi::d3d12
