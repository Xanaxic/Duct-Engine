#include "d3d12_gpu_allocator.h"

#include "d3d12_device_lost.h"
#include "engine/core/error/assert.h"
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

constexpr std::uint32_t kD3D12PlacedResourceFamilyCount = 4;

[[nodiscard]] auto DomainIndex(D3D12GpuAllocationDomain domain) noexcept -> std::size_t {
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

[[nodiscard]] auto BuildAllocationContext(const D3D12GpuAllocationCreateInfo& createInfo)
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

[[nodiscard]] auto BackingHeapFlags(RhiPlacedResourceKind allowedResourceKinds) noexcept
    -> D3D12_HEAP_FLAGS {
    const bool allowsBuffer = HasAnyFlag(allowedResourceKinds, RhiPlacedResourceKind::Buffer);
    const bool allowsTexture = HasAnyFlag(allowedResourceKinds, RhiPlacedResourceKind::Texture);
    if (allowsBuffer && !allowsTexture) {
        return D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;
    }
    return D3D12_HEAP_FLAG_NONE;
}

[[nodiscard]] auto D3D12PlacedResourceFamily(RhiPlacedResourceKind resourceKind,
                                             const D3D12_RESOURCE_DESC& resourceDesc)
    -> Result<std::uint32_t> {
    if (resourceKind == RhiPlacedResourceKind::Buffer) {
        if (resourceDesc.Dimension != D3D12_RESOURCE_DIMENSION_BUFFER) {
            return Result<std::uint32_t>::Err(
                ErrorCode::InvalidData,
                "D3D12 placed compatibility mask: buffer kind requires a buffer resource desc",
                duct::ErrorSubsystem::Rendering);
        }
        return Result<std::uint32_t>::Ok(0);
    }
    if (resourceKind == RhiPlacedResourceKind::Texture) {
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

[[nodiscard]] auto IsResidencyRiskDomain(D3D12GpuAllocationDomain domain) noexcept -> bool {
    return domain == D3D12GpuAllocationDomain::DeviceLocal ||
           domain == D3D12GpuAllocationDomain::DeviceLocalHostVisible ||
           domain == D3D12GpuAllocationDomain::TransientFrame ||
           domain == D3D12GpuAllocationDomain::BackendPrivate;
}

[[nodiscard]] auto ValidateD3D12TextureDesc(const TextureDesc& desc) -> Result<void> {
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<void>::Err(std::move(validation).TakeError());
    }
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

auto ToString(D3D12GpuAllocationDomain domain) noexcept -> const char* {
    switch (domain) {
    case D3D12GpuAllocationDomain::DeviceLocal:
        return "DeviceLocal";
    case D3D12GpuAllocationDomain::DeviceLocalHostVisible:
        return "DeviceLocalHostVisible";
    case D3D12GpuAllocationDomain::Upload:
        return "Upload";
    case D3D12GpuAllocationDomain::Readback:
        return "Readback";
    case D3D12GpuAllocationDomain::TransientFrame:
        return "TransientFrame";
    case D3D12GpuAllocationDomain::BackendPrivate:
        return "BackendPrivate";
    case D3D12GpuAllocationDomain::Count:
        break;
    }
    return "Unknown";
}

auto ToString(D3D12GpuAllocationResourceKind kind) noexcept -> const char* {
    switch (kind) {
    case D3D12GpuAllocationResourceKind::Buffer:
        return "Buffer";
    case D3D12GpuAllocationResourceKind::Texture:
        return "Texture";
    case D3D12GpuAllocationResourceKind::BackendPrivate:
        return "BackendPrivate";
    }
    return "Unknown";
}

auto DomainForMemoryUsage(MemoryUsage usage) noexcept -> D3D12GpuAllocationDomain {
    switch (usage) {
    case MemoryUsage::GpuOnly:
        return D3D12GpuAllocationDomain::DeviceLocal;
    case MemoryUsage::CpuToGpu:
        return D3D12GpuAllocationDomain::Upload;
    case MemoryUsage::GpuToCpu:
        return D3D12GpuAllocationDomain::Readback;
    }
    return D3D12GpuAllocationDomain::DeviceLocal;
}

auto DomainForGpuMemoryDomain(GpuMemoryDomain domain) noexcept -> D3D12GpuAllocationDomain {
    switch (domain) {
    case GpuMemoryDomain::DeviceLocal:
    case GpuMemoryDomain::AccelerationStructure:
    case GpuMemoryDomain::AccelerationStructureScratch:
        return D3D12GpuAllocationDomain::DeviceLocal;
    case GpuMemoryDomain::DeviceLocalHostVisible:
        return D3D12GpuAllocationDomain::DeviceLocalHostVisible;
    case GpuMemoryDomain::Upload:
        return D3D12GpuAllocationDomain::Upload;
    case GpuMemoryDomain::Readback:
        return D3D12GpuAllocationDomain::Readback;
    case GpuMemoryDomain::TransientFrame:
        return D3D12GpuAllocationDomain::TransientFrame;
    case GpuMemoryDomain::BackendPrivate:
        return D3D12GpuAllocationDomain::BackendPrivate;
    }
    return D3D12GpuAllocationDomain::DeviceLocal;
}

auto RequiresD3D12GpuVirtualAddress(const BufferDesc& desc) noexcept -> bool {
    return HasAnyFlag(desc.usage, BufferUsage::DeviceAddressable);
}

auto BuildD3D12GpuAllocationPolicy(D3D12GpuAllocationDomain domain) noexcept
    -> D3D12GpuAllocationPolicy {
    switch (domain) {
    case D3D12GpuAllocationDomain::DeviceLocal:
    case D3D12GpuAllocationDomain::DeviceLocalHostVisible:
    case D3D12GpuAllocationDomain::TransientFrame:
    case D3D12GpuAllocationDomain::BackendPrivate:
        return D3D12GpuAllocationPolicy{
            .heapType = D3D12_HEAP_TYPE_DEFAULT,
            .cpuVisible = domain == D3D12GpuAllocationDomain::DeviceLocalHostVisible,
            .prefersDeviceLocal = true,
        };
    case D3D12GpuAllocationDomain::Upload:
        return D3D12GpuAllocationPolicy{
            .heapType = D3D12_HEAP_TYPE_UPLOAD,
            .cpuVisible = true,
            .prefersDeviceLocal = false,
        };
    case D3D12GpuAllocationDomain::Readback:
        return D3D12GpuAllocationPolicy{
            .heapType = D3D12_HEAP_TYPE_READBACK,
            .cpuVisible = true,
            .prefersDeviceLocal = false,
        };
    case D3D12GpuAllocationDomain::Count:
        break;
    }
    return {};
}

auto MakeD3D12BackingAllocationCreateInfo(const RhiBackingBlockDesc& desc)
    -> Result<D3D12GpuAllocationCreateInfo> {
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<D3D12GpuAllocationCreateInfo>::Err(std::move(validation).TakeError());
    }

    return Result<D3D12GpuAllocationCreateInfo>::Ok(D3D12GpuAllocationCreateInfo{
        .size = desc.size,
        .alignment = desc.alignment,
        .domain = DomainForGpuMemoryDomain(desc.domain),
        .resourceKind = D3D12GpuAllocationResourceKind::BackendPrivate,
        .debugName = desc.debugName,
        .budgetClass = desc.budgetClass,
        .heapFlags = BackingHeapFlags(desc.allowedResourceKinds),
    });
}

auto MakeD3D12BufferAllocationCreateInfo(const BufferDesc& desc)
    -> Result<D3D12GpuAllocationCreateInfo> {
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<D3D12GpuAllocationCreateInfo>::Err(std::move(validation).TakeError());
    }

    return Result<D3D12GpuAllocationCreateInfo>::Ok(D3D12GpuAllocationCreateInfo{
        .size = desc.size,
        .alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT,
        .domain = DomainForMemoryUsage(desc.memoryUsage),
        .resourceKind = D3D12GpuAllocationResourceKind::Buffer,
        .debugName = desc.debugName,
        .budgetClass = desc.memoryUsage == MemoryUsage::GpuToCpu ? GpuMemoryBudgetClass::Readback
                                                                 : GpuMemoryBudgetClass::Default,
        .heapFlags = D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS,
    });
}

auto MakeD3D12TextureAllocationCreateInfo(const TextureDesc& desc)
    -> Result<D3D12GpuAllocationCreateInfo> {
    auto validation = ValidateD3D12TextureDesc(desc);
    if (validation.IsErr()) {
        return Result<D3D12GpuAllocationCreateInfo>::Err(std::move(validation).TakeError());
    }

    return Result<D3D12GpuAllocationCreateInfo>::Ok(D3D12GpuAllocationCreateInfo{
        .size = ApproxTextureBytes(desc),
        .alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT,
        .domain = D3D12GpuAllocationDomain::DeviceLocal,
        .resourceKind = D3D12GpuAllocationResourceKind::Texture,
        .debugName = desc.debugName,
        .budgetClass = GpuMemoryBudgetClass::Default,
        .heapFlags = D3D12_HEAP_FLAG_NONE,
    });
}

auto MakeD3D12BufferResourceDesc(const BufferDesc& desc) -> Result<D3D12_RESOURCE_DESC> {
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<D3D12_RESOURCE_DESC>::Err(std::move(validation).TakeError());
    }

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

auto MakeD3D12TextureResourceDesc(const TextureDesc& desc) -> Result<D3D12_RESOURCE_DESC> {
    auto validation = ValidateD3D12TextureDesc(desc);
    if (validation.IsErr()) {
        return Result<D3D12_RESOURCE_DESC>::Err(std::move(validation).TakeError());
    }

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

auto MakeD3D12OptimizedClearValue(const TextureDesc& desc)
    -> Result<std::optional<D3D12_CLEAR_VALUE>> {
    auto validation = ValidateD3D12TextureDesc(desc);
    if (validation.IsErr()) {
        return Result<std::optional<D3D12_CLEAR_VALUE>>::Err(std::move(validation).TakeError());
    }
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

auto D3D12PlacedResourceCompatibilityMask(RhiPlacedResourceKind resourceKind,
                                          GpuMemoryDomain domain,
                                          const D3D12_RESOURCE_DESC& resourceDesc)
    -> Result<std::uint32_t> {
    auto family = D3D12PlacedResourceFamily(resourceKind, resourceDesc);
    if (family.IsErr()) {
        return Result<std::uint32_t>::Err(std::move(family).TakeError());
    }

    const auto allocationDomain = DomainForGpuMemoryDomain(domain);
    if (allocationDomain == D3D12GpuAllocationDomain::Count) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          "D3D12 placed compatibility mask: invalid memory domain",
                                          duct::ErrorSubsystem::Rendering);
    }

    const std::uint32_t bit =
        static_cast<std::uint32_t>(allocationDomain) * kD3D12PlacedResourceFamilyCount +
        family.Unwrap();
    if (bit >= 32) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData,
            "D3D12 placed compatibility mask: domain/family key exceeds uint32 mask capacity",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<std::uint32_t>::Ok(1u << bit);
}

void D3D12GpuAllocatorStats::RecordAllocation(D3D12GpuAllocationDomain domain,
                                              std::uint64_t size) noexcept {
    if (domain == D3D12GpuAllocationDomain::Count) {
        return;
    }
    ++liveAllocationCount;
    liveBytes += size;
    liveBytesByDomain[DomainIndex(domain)] += size;
}

void D3D12GpuAllocatorStats::RecordRelease(D3D12GpuAllocationDomain domain,
                                           std::uint64_t size) noexcept {
    if (domain == D3D12GpuAllocationDomain::Count) {
        return;
    }
    if (liveAllocationCount > 0) {
        --liveAllocationCount;
    }
    liveBytes = liveBytes >= size ? liveBytes - size : 0;
    auto& domainBytes = liveBytesByDomain[DomainIndex(domain)];
    domainBytes = domainBytes >= size ? domainBytes - size : 0;
}

void D3D12GpuAllocatorStats::RecordResidencyRiskPlacement(
    D3D12GpuAllocationDomain domain, D3D12GpuAllocationResourceKind resourceKind,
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

auto D3D12GpuAllocatorStats::CapturePlacementDiagnostics() const
    -> std::vector<GpuPressureDiagnostic> {
    return placementDiagnostics;
}

auto D3D12GpuAllocatorStats::LiveBytesForDomain(D3D12GpuAllocationDomain domain) const noexcept
    -> std::uint64_t {
    if (domain == D3D12GpuAllocationDomain::Count) {
        return 0;
    }
    return liveBytesByDomain[DomainIndex(domain)];
}

D3D12GpuAllocation::D3D12GpuAllocation(D3D12MA::Allocation* allocation, std::uint64_t size,
                                       std::uint64_t offset, D3D12GpuAllocationDomain domain,
                                       D3D12GpuAllocationResourceKind resourceKind,
                                       std::string debugName, std::uint64_t creationSerial,
                                       GpuMemoryBudgetClass budgetClass, bool cpuVisible,
                                       bool committedResourceHeap)
    : allocation_(allocation), size_(size), offset_(offset), domain_(domain),
      resourceKind_(resourceKind), debugName_(std::move(debugName)),
      creationSerial_(creationSerial), budgetClass_(budgetClass), cpuVisible_(cpuVisible),
      committedResourceHeap_(committedResourceHeap) {}

D3D12GpuAllocation::~D3D12GpuAllocation() {
    DUCT_ASSERT(!IsValid(), "D3D12GpuAllocation must be released before destruction");
}

D3D12GpuAllocation::D3D12GpuAllocation(D3D12GpuAllocation&& other) noexcept
    : allocation_(other.allocation_), size_(other.size_), offset_(other.offset_),
      domain_(other.domain_), resourceKind_(other.resourceKind_),
      debugName_(std::move(other.debugName_)), creationSerial_(other.creationSerial_),
      budgetClass_(other.budgetClass_), cpuVisible_(other.cpuVisible_),
      committedResourceHeap_(other.committedResourceHeap_) {
    other.ResetNoRelease();
}

auto D3D12GpuAllocation::operator=(D3D12GpuAllocation&& other) noexcept -> D3D12GpuAllocation& {
    if (this != &other) {
        DUCT_ASSERT(!IsValid(),
                    "D3D12GpuAllocation must be released before move assignment overwrites it");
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

void D3D12GpuAllocation::ResetNoRelease() noexcept {
    allocation_ = nullptr;
    size_ = 0;
    offset_ = 0;
    domain_ = D3D12GpuAllocationDomain::DeviceLocal;
    resourceKind_ = D3D12GpuAllocationResourceKind::Buffer;
    debugName_.clear();
    creationSerial_ = 0;
    budgetClass_ = GpuMemoryBudgetClass::Default;
    cpuVisible_ = false;
    committedResourceHeap_ = false;
}

D3D12GpuAllocator::~D3D12GpuAllocator() {
    if (allocator_ == nullptr) {
        return;
    }
    if (stats_.liveAllocationCount != 0) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "D3D12GpuAllocator destroyed with %u live allocations (%llu bytes)",
                       stats_.liveAllocationCount,
                       static_cast<unsigned long long>(stats_.liveBytes));
        DUCT_ASSERT(false, "D3D12GpuAllocator destroyed with live allocations");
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
        DUCT_LOG_ERROR(
            log::Category{"D3D12"}, "D3D12GpuAllocator reset failed during destruction: %.*s",
            static_cast<int>(reset.GetError().Message().size()), reset.GetError().Message().data());
        DUCT_ASSERT(false, "D3D12GpuAllocator reset failed during destruction");
    }
}

D3D12GpuAllocator::D3D12GpuAllocator(D3D12GpuAllocator&& other) noexcept
    : allocator_(other.allocator_), stats_(std::move(other.stats_)),
      capabilities_(other.capabilities_), nextCreationSerial_(other.nextCreationSerial_),
      enableDebugLabels_(other.enableDebugLabels_) {
    other.allocator_ = nullptr;
    other.stats_ = {};
    other.capabilities_ = {};
    other.nextCreationSerial_ = 1;
    other.enableDebugLabels_ = false;
}

auto D3D12GpuAllocator::operator=(D3D12GpuAllocator&& other) noexcept -> D3D12GpuAllocator& {
    if (this != &other) {
        if (allocator_ != nullptr) {
            if (stats_.liveAllocationCount != 0) {
                DUCT_LOG_ERROR(
                    log::Category{"D3D12"},
                    "D3D12GpuAllocator move assignment rejected with %u live allocations "
                    "(%llu bytes)",
                    stats_.liveAllocationCount, static_cast<unsigned long long>(stats_.liveBytes));
                DUCT_ASSERT(false, "D3D12GpuAllocator move assignment overwrites live allocator");
                return *this;
            }
            auto reset = Reset();
            if (reset.IsErr()) {
                DUCT_LOG_ERROR(log::Category{"D3D12"},
                               "D3D12GpuAllocator reset failed before move assignment: %.*s",
                               static_cast<int>(reset.GetError().Message().size()),
                               reset.GetError().Message().data());
                DUCT_ASSERT(false, "D3D12GpuAllocator reset failed before move assignment");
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

auto D3D12GpuAllocator::Init(const D3D12GpuAllocatorInitInfo& initInfo) -> Result<void> {
    if (stats_.liveAllocationCount != 0) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "D3D12GpuAllocator::Init rejected with %u live allocations",
                       stats_.liveAllocationCount);
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "D3D12GpuAllocator::Init requires all allocations to be released first",
            duct::ErrorSubsystem::Rendering);
    }
    if (allocator_ != nullptr) {
        allocator_->Release();
        allocator_ = nullptr;
    }
    if (initInfo.adapter == nullptr || initInfo.device == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12GpuAllocator::Init requires IDXGIAdapter and ID3D12Device",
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
            MakeD3D12Error("D3D12MA::CreateAllocator", result, D3D12MAResultToErrorCode(result)));
    }

    allocator_ = allocator;
    stats_ = {};
    capabilities_ = D3D12GpuAllocatorCapabilities{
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

auto D3D12GpuAllocator::Reset() -> Result<void> {
    if (stats_.liveAllocationCount != 0) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "D3D12GpuAllocator::Reset rejected with %u live allocations (%llu bytes)",
                       stats_.liveAllocationCount,
                       static_cast<unsigned long long>(stats_.liveBytes));
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "D3D12GpuAllocator::Reset requires all allocations to be released first",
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

auto D3D12GpuAllocator::AllocateBackingBlock(const RhiBackingBlockDesc& desc)
    -> Result<D3D12GpuAllocation> {
    auto createInfoResult = MakeD3D12BackingAllocationCreateInfo(desc);
    if (createInfoResult.IsErr()) {
        return Result<D3D12GpuAllocation>::Err(std::move(createInfoResult).TakeError());
    }
    if (allocator_ == nullptr) {
        return Result<D3D12GpuAllocation>::Err(
            ErrorCode::NotInitialized,
            "D3D12MA allocator is not initialized; D3D12 backing allocation requires the "
            "backend-private D3D12MA boundary",
            duct::ErrorSubsystem::Rendering);
    }

    auto createInfo = createInfoResult.Unwrap();
    if (createInfo.domain == D3D12GpuAllocationDomain::DeviceLocalHostVisible &&
        !capabilities_.cpuVisibleDeviceLocalDirectWrite) {
        return Result<D3D12GpuAllocation>::Err(
            ErrorCode::InvalidData,
            "D3D12GpuAllocator: DeviceLocalHostVisible requested but this adapter does not "
            "expose a D3D12MA-backed UMA/GPU-upload direct-write path",
            duct::ErrorSubsystem::Rendering);
    }

    const auto policy = BuildD3D12GpuAllocationPolicy(createInfo.domain);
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
        return Result<D3D12GpuAllocation>::Err(
            MakeD3D12Error("D3D12MA::Allocator::AllocateMemory", result,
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
    return Result<D3D12GpuAllocation>::Ok(D3D12GpuAllocation(
        allocation, actualSize, allocation->GetOffset(), createInfo.domain, createInfo.resourceKind,
        createInfo.debugName != nullptr ? createInfo.debugName : "", nextCreationSerial_++,
        createInfo.budgetClass, policy.cpuVisible, committedResourceHeap));
}

auto D3D12GpuAllocator::CreateCommittedResource(const D3D12GpuAllocationCreateInfo& createInfo,
                                                const D3D12_RESOURCE_DESC& resourceDesc,
                                                D3D12_RESOURCE_STATES initialState,
                                                const D3D12_CLEAR_VALUE* optimizedClearValue)
    -> Result<D3D12GpuResourceAllocation> {
    if (allocator_ == nullptr) {
        return Result<D3D12GpuResourceAllocation>::Err(
            ErrorCode::NotInitialized,
            "D3D12GpuAllocator::CreateCommittedResource requires initialized D3D12MA allocator",
            duct::ErrorSubsystem::Rendering);
    }
    if (createInfo.domain == D3D12GpuAllocationDomain::DeviceLocalHostVisible &&
        !capabilities_.cpuVisibleDeviceLocalDirectWrite) {
        return Result<D3D12GpuResourceAllocation>::Err(
            ErrorCode::InvalidData,
            "D3D12GpuAllocator: DeviceLocalHostVisible requested but this adapter does not "
            "expose a D3D12MA-backed UMA/GPU-upload direct-write path",
            duct::ErrorSubsystem::Rendering);
    }

    const auto policy = BuildD3D12GpuAllocationPolicy(createInfo.domain);
    D3D12MA::ALLOCATION_DESC allocationDesc{};
    allocationDesc.HeapType = policy.heapType;
    allocationDesc.ExtraHeapFlags = createInfo.heapFlags;

    D3D12MA::Allocation* allocation = nullptr;
    Microsoft::WRL::ComPtr<ID3D12Resource> resource;
    const HRESULT result = allocator_->CreateResource(&allocationDesc, &resourceDesc, initialState,
                                                      optimizedClearValue, &allocation,
                                                      IID_PPV_ARGS(resource.GetAddressOf()));
    if (FAILED(result)) {
        return Result<D3D12GpuResourceAllocation>::Err(
            MakeD3D12Error("D3D12MA::Allocator::CreateResource", result,
                           D3D12MAResultToErrorCode(result))
                .WithContext("allocating " + BuildAllocationContext(createInfo)));
    }
    if (allocation == nullptr || resource == nullptr) {
        if (allocation != nullptr) {
            allocation->Release();
        }
        return Result<D3D12GpuResourceAllocation>::Err(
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
    return Result<D3D12GpuResourceAllocation>::Ok(D3D12GpuResourceAllocation{
        .allocation = D3D12GpuAllocation(
            allocation, allocation->GetSize(), allocation->GetOffset(), createInfo.domain,
            createInfo.resourceKind, createInfo.debugName != nullptr ? createInfo.debugName : "",
            nextCreationSerial_++, createInfo.budgetClass, policy.cpuVisible,
            committedResourceHeap),
        .resource = std::move(resource),
    });
}

auto D3D12GpuAllocator::CreatePlacedResource(D3D12GpuAllocation& backingAllocation,
                                             std::uint64_t offset,
                                             const D3D12_RESOURCE_DESC& resourceDesc,
                                             D3D12_RESOURCE_STATES initialState,
                                             const D3D12_CLEAR_VALUE* optimizedClearValue)
    -> Result<Microsoft::WRL::ComPtr<ID3D12Resource>> {
    if (allocator_ == nullptr) {
        return Result<Microsoft::WRL::ComPtr<ID3D12Resource>>::Err(
            ErrorCode::NotInitialized,
            "D3D12GpuAllocator::CreatePlacedResource requires initialized D3D12MA allocator",
            duct::ErrorSubsystem::Rendering);
    }
    if (!backingAllocation.IsValid()) {
        return Result<Microsoft::WRL::ComPtr<ID3D12Resource>>::Err(
            ErrorCode::InvalidData,
            "D3D12GpuAllocator::CreatePlacedResource requires a live D3D12MA backing allocation",
            duct::ErrorSubsystem::Rendering);
    }
    if (backingAllocation.IsCommittedResourceHeap()) {
        return Result<Microsoft::WRL::ComPtr<ID3D12Resource>>::Err(
            ErrorCode::InvalidData,
            "D3D12GpuAllocator::CreatePlacedResource requires a D3D12MA allocation with an "
            "explicit heap; committed-resource backing cannot host placed resources",
            duct::ErrorSubsystem::Rendering);
    }

    Microsoft::WRL::ComPtr<ID3D12Resource> resource;
    const HRESULT result = allocator_->CreateAliasingResource(
        backingAllocation.allocation_, offset, &resourceDesc, initialState, optimizedClearValue,
        IID_PPV_ARGS(resource.GetAddressOf()));
    if (FAILED(result)) {
        D3D12GpuAllocationCreateInfo context{};
        context.size = backingAllocation.GetSize();
        context.alignment = 0;
        context.domain = backingAllocation.GetDomain();
        context.resourceKind = backingAllocation.GetResourceKind();
        context.debugName = backingAllocation.GetDebugName().c_str();
        return Result<Microsoft::WRL::ComPtr<ID3D12Resource>>::Err(
            MakeD3D12Error("D3D12MA::Allocator::CreateAliasingResource", result,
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

void D3D12GpuAllocator::Release(D3D12GpuAllocation& allocation) noexcept {
    if (!allocation.IsValid()) {
        return;
    }
    if (allocator_ == nullptr) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "D3D12GpuAllocator::Release rejected valid allocation after allocator "
                       "device was reset: serial=%llu size=%llu name=%s",
                       static_cast<unsigned long long>(allocation.creationSerial_),
                       static_cast<unsigned long long>(allocation.size_),
                       allocation.debugName_.empty() ? "(unnamed)" : allocation.debugName_.c_str());
        DUCT_ASSERT(false, "D3D12GpuAllocator::Release called after Reset");
        return;
    }

    allocation.allocation_->Release();
    stats_.RecordRelease(allocation.domain_, allocation.size_);
    allocation.ResetNoRelease();
}

void D3D12GpuAllocator::Release(D3D12GpuResourceAllocation& allocation) noexcept {
    allocation.resource.Reset();
    Release(allocation.allocation);
}

auto D3D12GpuAllocator::SampleBudget() const -> D3D12GpuBudgetSnapshot {
    D3D12GpuBudgetSnapshot snapshot{};
    if (allocator_ == nullptr) {
        snapshot.diagnostic =
            "D3D12GpuAllocator budget sampling requires an initialized D3D12MA allocator";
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

} // namespace duct::rhi::d3d12
