#include "lightmap_atlas_residency.h"

#include "engine/core/error/result_macros.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_residency/render_residency_internal.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/resource/resource_types/lightmap_codec.h"

#include <algorithm>
#include <format>
#include <limits>
#include <numeric>

namespace duct::render_residency {

using detail::RetireOrFatal;

namespace {

constexpr auto kFormat = rhi::Format::R16G16B16A16_SFloat;
constexpr auto kBandBudget = 8ULL * 1024 * 1024;

auto ArrayDesc(std::uint32_t width, std::uint32_t height, std::uint32_t pages) -> rhi::TextureDesc {
    return {.width = width,
            .height = height,
            .arrayLayers = 2U * pages,
            .format = kFormat,
            .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst,
            .debugName = "lightmap_atlas_array"};
}

auto RectDesc(std::size_t surfaces) -> rhi::BufferDesc {
    return {.size = (surfaces + 1) * sizeof(math::float4),
            .usage = rhi::BufferUsage::Vertex | rhi::BufferUsage::TransferDst,
            .debugName = "lightmap_surface_rectangles"};
}

auto Describe(const resource::LightmapResourceDesc& desc, std::uint64_t bytes) -> std::string {
    return std::format("DLM0 {} x {}, {} pages / {} layers, {} bytes", desc.pageWidth,
                       desc.pageHeight, desc.pageCount, 2ULL * desc.pageCount, bytes);
}

} // namespace

auto LightmapAtlasBytes(const rhi::Device& device, std::uint32_t width, std::uint32_t height,
                        std::uint32_t pages, std::size_t surfaceCount) -> Result<std::uint64_t> {
    DUCT_TRY_ASSIGN(const auto image,
                    device.GetPlacedTextureRequirements(ArrayDesc(width, height, pages),
                                                        rhi::GpuMemoryDomain::DeviceLocal));
    DUCT_TRY_ASSIGN(const auto rects,
                    device.GetPlacedBufferRequirements(RectDesc(surfaceCount),
                                                       rhi::GpuMemoryDomain::DeviceLocal));
    if (image.requiredAllocationSize >
        std::numeric_limits<std::uint64_t>::max() - rects.requiredAllocationSize)
        return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                          "Lightmap array and rect allocation sizes overflow",
                                          ErrorSubsystem::Rendering);
    return Result<std::uint64_t>::Ok(image.requiredAllocationSize + rects.requiredAllocationSize);
}

auto UploadLightmapAtlas(rhi::Device& device, gpu_runtime::Runtime& gpu,
                         const resource::LightmapResourceDesc& desc,
                         gpu_runtime::UploadBatch* fallbackBatch) -> Result<LightmapAtlasRecord> {
    using R = Result<LightmapAtlasRecord>;
    if (!desc.surfaces.empty()) {
        if (fallbackBatch != nullptr)
            return R::Err(ErrorCode::InvalidData, "Only the zero lightmap fallback can be batched",
                          ErrorSubsystem::Rendering);
        DUCT_TRY(resource::ValidateLightmapLayout(desc));
    } else if (desc.pageWidth != 1 || desc.pageHeight != 1 || desc.pageCount != 1 ||
               desc.planes.ByteCount() != 16) {
        return R::Err(ErrorCode::InvalidData,
                      "A lightmap atlas without surfaces must be the zero fallback",
                      ErrorSubsystem::Rendering);
    }
    const auto& limits = device.GetFeatureProfile().limits;
    const auto payloadBytes = desc.planes.ByteCount();
    if (desc.pageWidth > limits.maxTexture2DDimension ||
        desc.pageHeight > limits.maxTexture2DDimension ||
        2ULL * desc.pageCount > limits.maxTexture2DArrayLayers)
        return R::Err(ErrorCode::InvalidData,
                      std::format("{} exceeds device dimension {} or array layer limit {}",
                                  Describe(desc, payloadBytes), limits.maxTexture2DDimension,
                                  limits.maxTexture2DArrayLayers),
                      ErrorSubsystem::Rendering);
    const auto texture = ArrayDesc(desc.pageWidth, desc.pageHeight, desc.pageCount);
    DUCT_TRY_ASSIGN(const auto footprint,
                    LightmapAtlasBytes(device, desc.pageWidth, desc.pageHeight, desc.pageCount,
                                       desc.surfaces.size()));
    const auto budget = device.CaptureMemoryBudget();
    std::optional<std::uint64_t> available;
    for (const auto& heap : budget.heaps) {
        if (!heap.budgetSupported || heap.domain != rhi::GpuMemoryDomain::DeviceLocal)
            continue;
        const auto free = heap.budgetBytes - std::min(heap.budgetBytes, heap.usageBytes);
        available = std::max(available.value_or(0), free);
    }
    const auto rectCount = desc.surfaces.size() + 1;
    if (available && footprint > *available)
        return R::Err(ErrorCode::OutOfGPUMemory,
                      std::format("{} including rects requires more than {} device-local bytes",
                                  Describe(desc, footprint), *available),
                      ErrorSubsystem::Rendering);

    LightmapAtlasRecord record{};
    record.defaultSlot = static_cast<std::uint32_t>(desc.surfaces.size());
    record.bytes = footprint;
    DUCT_TRY_ASSIGN(record.atlas, gpu.CreateTexture(texture), Describe(desc, footprint));

    auto upload = [&]() -> Result<void> {
        const auto row = std::uint64_t{desc.pageWidth} * resource::kLightmapTexelBytes;
        const auto rows = static_cast<std::uint32_t>(std::min<std::uint64_t>(
            desc.pageHeight, std::max<std::uint64_t>(1, kBandBudget / row)));
        std::vector<std::byte> band(row * rows);
        for (std::uint32_t layer = 0; layer < texture.arrayLayers; ++layer) {
            for (std::uint32_t y = 0; y < desc.pageHeight;) {
                const auto count = std::min(rows, desc.pageHeight - y);
                const auto data = std::span{band}.first(row * count);
                DUCT_TRY(desc.ReadPlaneRows(layer / 2, layer % 2, y, count, data, row));
                const gpu_runtime::TextureUploadRequest request{.dst = record.atlas,
                                                                .arrayLayer = layer,
                                                                .offsetY = y,
                                                                .width = texture.width,
                                                                .height = count,
                                                                .rowPitch = row,
                                                                .format = kFormat,
                                                                .data = data};
                if (fallbackBatch != nullptr) {
                    DUCT_TRY(gpu.QueueUpload(*fallbackBatch, request));
                } else {
                    DUCT_TRY_ASSIGN(const auto ticket, gpu.UploadTexture2D(request));
                    DUCT_TRY(gpu.ConsumeUpload(ticket));
                }
                y += count;
            }
        }
        std::vector<math::float4> rects;
        rects.reserve(rectCount);
        for (const auto& surface : desc.surfaces)
            rects.push_back(surface.uvScaleBias);
        rects.push_back({});
        DUCT_TRY_ASSIGN(record.rectangles, gpu.CreateBuffer(RectDesc(desc.surfaces.size())));
        const gpu_runtime::BufferUploadRequest request{.dst = record.rectangles,
                                                       .data = std::as_bytes(std::span{rects})};
        if (fallbackBatch != nullptr)
            return gpu.QueueUpload(*fallbackBatch, request);
        DUCT_TRY_ASSIGN(const auto ticket, gpu.UploadBuffer(request));
        return gpu.ConsumeUpload(ticket);
    }();
    if (upload.IsErr()) {
        auto error = std::move(upload).TakeError().WithContext(Describe(desc, payloadBytes));
        const auto keep = [&](Result<void> cleaned) {
            if (cleaned.IsErr())
                error = std::move(error).WithRelated(std::move(cleaned).TakeError());
        };
        if (record.rectangles.IsValid())
            keep(gpu_runtime::RetireAfterCompletedWork(gpu, record.rectangles, texture.debugName));
        keep(gpu_runtime::RetireAfterCompletedWork(gpu, record.atlas, texture.debugName));
        return R::Err(std::move(error));
    }
    return R::Ok(record);
}

auto Manager::GetLightmapFallback(UploadTransaction* transaction)
    -> Result<std::reference_wrapper<const LightmapAtlasRecord>> {
    if (!DeviceAvailable())
        return Result<std::reference_wrapper<const LightmapAtlasRecord>>::Err(
            ErrorCode::DeviceLost, "Cannot prepare lightmap fallback without a live device",
            ErrorSubsystem::Rendering);
    DUCT_TRY(ValidateUploadTransaction(transaction));
    if (!lightmapFallback_) {
        DUCT_TRY_ASSIGN(lightmapFallback_,
                        UploadLightmapAtlas(*device_, *gpuRuntime_,
                                            {.pageWidth = 1,
                                             .pageHeight = 1,
                                             .planes = resource::LightmapPlaneSource::FromMemory(
                                                 std::vector<std::byte>(16))},
                                            transaction ? &transaction->impl_->batch : nullptr));
        // Only the owning transaction can see the queued fallback before it commits.
        if (transaction != nullptr) {
            transaction->impl_->rollbackActions.emplace_back([this] {
                if (lightmapFallback_) {
                    DestroyLightmapRecord(*lightmapFallback_);
                    lightmapFallback_.reset();
                }
            });
        }
    }
    return Result<std::reference_wrapper<const LightmapAtlasRecord>>::Ok(
        std::cref(*lightmapFallback_));
}

auto Manager::GetOrUploadLightmap(LightmapHandle handle, const resource::LightmapResource& lightmap)
    -> Result<std::reference_wrapper<const LightmapAtlasRecord>> {
    if (!DeviceAvailable())
        return Result<std::reference_wrapper<const LightmapAtlasRecord>>::Err(
            ErrorCode::DeviceLost, "Cannot prepare lightmap atlas without a live device",
            ErrorSubsystem::Rendering);
    const auto existing = lightmaps_.find(handle);
    if (existing != lightmaps_.end())
        return Result<std::reference_wrapper<const LightmapAtlasRecord>>::Ok(
            std::cref(existing->second));
    DUCT_TRY_ASSIGN(auto uploaded, UploadLightmapAtlas(*device_, *gpuRuntime_, lightmap.GetDesc()));
    const auto inserted = lightmaps_.emplace(handle, std::move(uploaded)).first;
    RecomputeMetrics();
    return Result<std::reference_wrapper<const LightmapAtlasRecord>>::Ok(
        std::cref(inserted->second));
}

void Manager::DestroyLightmapRecord(LightmapAtlasRecord& record) noexcept {
    AbandonGenerationIfDeviceLost();
    if (!deviceLost_ && gpuRuntime_ != nullptr) {
        const rhi::GpuRetirementToken token{.progress = device_->GetLastSubmittedGpuProgress()};
        if (token.IsValid()) {
            const auto retireRectangles = gpuRuntime_->RetireBuffer(record.rectangles, token);
            if (retireRectangles.IsErr())
                Fatal("render_residency", retireRectangles.GetError());
            const auto retireAtlas = gpuRuntime_->RetireTexture(record.atlas, token);
            if (retireAtlas.IsErr())
                Fatal("render_residency", retireAtlas.GetError());
        } else {
            // All uploads to an atlas are blocking. With no submitted frame it has no GPU readers.
            RetireOrFatal(*gpuRuntime_, record.rectangles, "lightmap_surface_rectangles");
            RetireOrFatal(*gpuRuntime_, record.atlas, "lightmap_atlas_array");
        }
    }
    record = {};
}

} // namespace duct::render_residency
