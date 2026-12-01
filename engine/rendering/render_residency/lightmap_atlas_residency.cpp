#include "lightmap_atlas_residency.h"

#include "engine/core/error/result_macros.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_residency/render_residency_internal.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/resource/resource_types/lightmap_codec.h"

#include <algorithm>
#include <format>
#include <limits>
#include <optional>
#include <vector>

namespace duct::render_residency {

struct LightmapCursor {
    std::uint32_t nextLayer = 0, nextRow = 0;
    std::size_t nextRectangle = 0;
    bool rectanglesUploaded = false;
};

struct LightmapAtlasUpload {
    resource::LightmapResourceDesc source;
    std::vector<math::float4> rects;
    LightmapCursor cursor;
    const void* transaction = nullptr;
    bool finishesInTransaction = false;
};

LightmapAtlasRecord::LightmapAtlasRecord() = default;
LightmapAtlasRecord::~LightmapAtlasRecord() = default;
LightmapAtlasRecord::LightmapAtlasRecord(LightmapAtlasRecord&&) noexcept = default;
auto LightmapAtlasRecord::operator=(LightmapAtlasRecord&&) noexcept
    -> LightmapAtlasRecord& = default;

namespace {

constexpr auto kFormat = rhi::Format::R16G16B16A16_SFloat;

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

namespace {

auto RetireAtlas(rhi::Device& device, gpu_runtime::Runtime& gpu, LightmapAtlasRecord& record)
    -> Result<void> {
    record.upload.reset();
    if (device.IsDeviceLost())
        return Result<void>::Ok();
    const rhi::GpuRetirementToken token{.progress = device.GetLastSubmittedGpuProgress()};
    std::optional<Error> error;
    const auto keep = [&](Result<void> retired) {
        if (retired.IsErr()) {
            auto cause = std::move(retired).TakeError();
            error = error ? std::move(*error).WithRelated(std::move(cause)) : std::move(cause);
        }
    };
    if (record.rectangles.IsValid())
        keep(token.IsValid() ? gpu.RetireBuffer(record.rectangles, token)
                             : gpu_runtime::RetireAfterCompletedWork(
                                   gpu, record.rectangles, "lightmap_surface_rectangles"));
    if (record.atlas.IsValid())
        keep(token.IsValid() ? gpu.RetireTexture(record.atlas, token)
                             : gpu_runtime::RetireAfterCompletedWork(gpu, record.atlas,
                                                                     "lightmap_atlas_array"));
    return error ? Result<void>::Err(std::move(*error)) : Result<void>::Ok();
}

auto CreateAtlas(rhi::Device& device, gpu_runtime::Runtime& gpu,
                 const resource::LightmapResourceDesc& desc) -> Result<LightmapAtlasRecord> {
    using R = Result<LightmapAtlasRecord>;
    if (!desc.surfaces.empty()) {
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
    std::optional<std::uint64_t> available;
    for (const auto& heap : device.CaptureMemoryBudget().heaps) {
        if (!heap.budgetSupported || (heap.domain != rhi::GpuMemoryDomain::DeviceLocal &&
                                      heap.domain != rhi::GpuMemoryDomain::DeviceLocalHostVisible))
            continue;
        const auto free = heap.budgetBytes - std::min(heap.budgetBytes, heap.usageBytes);
        available = std::max(available.value_or(0), free);
    }
    if (available && footprint > *available)
        return R::Err(ErrorCode::OutOfGPUMemory,
                      std::format("{} including rects requires more than {} device-local bytes",
                                  Describe(desc, footprint), *available),
                      ErrorSubsystem::Rendering);

    LightmapAtlasRecord record;
    DUCT_TRY_ASSIGN(record.atlas, gpu.CreateTexture(texture), Describe(desc, footprint));
    auto rectangles = gpu.CreateBuffer(RectDesc(desc.surfaces.size()));
    if (rectangles.IsErr()) {
        return R::Err(detail::AttachCleanupFailure(std::move(rectangles).TakeError(),
                                                   RetireAtlas(device, gpu, record),
                                                   "Retire incomplete lightmap atlas"));
    }
    record.rectangles = rectangles.Unwrap();
    record.defaultSlot = static_cast<std::uint32_t>(desc.surfaces.size());
    record.bytes = footprint;
    record.state = State::Uploading;
    record.upload = std::make_unique<LightmapAtlasUpload>();
    auto& pending = *record.upload;
    pending.source = {.pageWidth = desc.pageWidth,
                      .pageHeight = desc.pageHeight,
                      .pageCount = desc.pageCount,
                      .planes = desc.planes};
    pending.rects.reserve(desc.surfaces.size() + 1);
    for (const auto& surface : desc.surfaces)
        pending.rects.push_back(surface.uvScaleBias);
    pending.rects.push_back({});
    return R::Ok(std::move(record));
}

auto QueueLightmapStep(gpu_runtime::Runtime& gpu, gpu_runtime::UploadBatch& batch,
                       const LightmapAtlasRecord& record, std::uint64_t budgetBytes,
                       std::optional<bool> frameAllowsOversizeRow = std::nullopt)
    -> Result<LightmapCursor> {
    const auto& pending = *record.upload;
    const auto& source = pending.source;
    auto next = pending.cursor;
    if (budgetBytes == 0)
        return Result<LightmapCursor>::Ok(next);
    const auto rowBytes = std::uint64_t{source.pageWidth} * resource::kLightmapTexelBytes;
    const auto layerCount = 2U * source.pageCount;
    DUCT_TRY_ASSIGN(const auto layout,
                    gpu.ValidateTextureUploadLayout(
                        {.format = kFormat, .width = source.pageWidth, .height = 1}));
    const auto accountFootprint = frameAllowsOversizeRow.has_value();
    std::uint64_t used = 0;
    if (accountFootprint) {
        DUCT_TRY_ASSIGN(used, gpu.MeasureUploadBatch(batch));
    }
    const auto available = [&] {
        const auto alignment = accountFootprint ? layout.copyOffsetAlignment : 1;
        const auto padding = (alignment - used % alignment) % alignment;
        return used < budgetBytes && padding < budgetBytes - used ? budgetBytes - used - padding
                                                                  : 0;
    };
    const auto packedRow = accountFootprint ? layout.copyRowPitch : rowBytes;
    const auto allowOversizeRow = frameAllowsOversizeRow.value_or(true);
    std::vector<std::byte> band;
    while (next.nextLayer < layerCount) {
        auto rows = available() / packedRow;
        if (rows == 0 && used == 0 && allowOversizeRow)
            rows = 1;
        if (rows == 0)
            break;
        const auto count = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(source.pageHeight - next.nextRow, rows));
        band.resize(rowBytes * count);
        DUCT_TRY(source.ReadPlaneRows(next.nextLayer / 2, next.nextLayer % 2, next.nextRow, count,
                                      band, rowBytes));
        DUCT_TRY(
            gpu.QueueUpload(batch, gpu_runtime::TextureUploadRequest{.dst = record.atlas,
                                                                     .arrayLayer = next.nextLayer,
                                                                     .offsetY = next.nextRow,
                                                                     .width = source.pageWidth,
                                                                     .height = count,
                                                                     .rowPitch = rowBytes,
                                                                     .format = kFormat,
                                                                     .data = band}));
        if (accountFootprint) {
            DUCT_TRY_ASSIGN(used, gpu.MeasureUploadBatch(batch));
        } else {
            used += rowBytes * count;
        }
        next.nextRow += count;
        if (next.nextRow == source.pageHeight) {
            next.nextRow = 0;
            ++next.nextLayer;
        }
    }
    if (next.nextLayer == layerCount) {
        const auto remaining = pending.rects.size() - next.nextRectangle;
        const auto capacity = accountFootprint ? available() / sizeof(math::float4) : remaining;
        const auto count = std::min<std::uint64_t>(
            remaining, capacity == 0 && used == 0 && allowOversizeRow ? 1 : capacity);
        if (count != 0) {
            DUCT_TRY(
                gpu.QueueUpload(batch, gpu_runtime::BufferUploadRequest{
                                           .dst = record.rectangles,
                                           .dstOffset = next.nextRectangle * sizeof(math::float4),
                                           .data = std::as_bytes(std::span{pending.rects}.subspan(
                                               next.nextRectangle, count))}));
            next.nextRectangle += count;
        }
        next.rectanglesUploaded = next.nextRectangle == pending.rects.size();
    }
    return Result<LightmapCursor>::Ok(next);
}

void CommitLightmapStep(LightmapAtlasRecord& record, LightmapCursor next) {
    record.hasSubmittedImageData = next.nextLayer != 0 || next.nextRow != 0;
    if (next.rectanglesUploaded) {
        record.state = State::Resident;
        record.upload.reset();
    } else {
        record.upload->cursor = next;
        record.upload->transaction = nullptr;
    }
}

} // namespace

auto UploadLightmapAtlas(rhi::Device& device, gpu_runtime::Runtime& gpu,
                         const resource::LightmapResourceDesc& desc,
                         gpu_runtime::UploadBatch* fallbackBatch) -> Result<LightmapAtlasRecord> {
    using R = Result<LightmapAtlasRecord>;
    if (fallbackBatch && !desc.surfaces.empty())
        return R::Err(ErrorCode::InvalidData, "Only the zero lightmap fallback can be batched",
                      ErrorSubsystem::Rendering);
    DUCT_TRY_ASSIGN(auto record, CreateAtlas(device, gpu, desc));
    auto uploaded = [&]() -> Result<void> {
        if (fallbackBatch) {
            DUCT_TRY_ASSIGN(const auto next, QueueLightmapStep(gpu, *fallbackBatch, record,
                                                               kLightmapUploadFrameBudgetBytes));
            CommitLightmapStep(record, next);
            return Result<void>::Ok();
        }
        while (record.upload) {
            DUCT_TRY_ASSIGN(auto batch, gpu.BeginUploadBatch("lightmap_atlas_upload"));
            DUCT_TRY_ASSIGN(const auto next,
                            QueueLightmapStep(gpu, batch, record, kLightmapUploadFrameBudgetBytes));
            DUCT_TRY_ASSIGN([[maybe_unused]] const auto completion, gpu.SubmitUploadBatch(batch));
            DUCT_TRY(gpu.ConsumeUploadBatch(batch));
            CommitLightmapStep(record, next);
        }
        return Result<void>::Ok();
    }();
    if (uploaded.IsErr())
        return R::Err(detail::AttachCleanupFailure(std::move(uploaded).TakeError(),
                                                   RetireAtlas(device, gpu, record),
                                                   "Retire incomplete lightmap atlas"));
    return R::Ok(std::move(record));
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

auto Manager::GetLightmap(LightmapHandle handle) const -> const LightmapAtlasRecord* {
    const auto existing = lightmaps_.find(handle);
    return existing == lightmaps_.end() ? nullptr : &existing->second;
}

auto Manager::HasSubmittedUploadImage(rhi::TextureHandle texture) const noexcept -> bool {
    return std::ranges::any_of(materialMipStreams_,
                               [&](const auto& entry) {
                                   const auto& candidate = entry.second.candidate;
                                   return candidate && candidate->image == texture &&
                                          candidate->submitted.IsValid();
                               }) ||
           std::ranges::any_of(pendingTextures_,
                               [&](const auto& entry) {
                                   const auto& pending = entry.second;
                                   return pending.image == texture &&
                                          (pending.hasSubmittedImageData ||
                                           pending.cursor.copy != 0 || pending.cursor.offset != 0);
                               }) ||
           std::ranges::any_of(lightmaps_, [&](const auto& entry) {
               return entry.second.atlas == texture && entry.second.hasSubmittedImageData;
           });
}

auto Manager::RequiresUploadBufferRestore(rhi::BufferHandle buffer) const noexcept -> bool {
    return std::ranges::any_of(pendingMeshes_,
                               [&](const auto& entry) {
                                   return entry.second.vertexBuffer == buffer ||
                                          entry.second.indexBuffer == buffer;
                               }) ||
           std::ranges::any_of(
               lightmaps_, [&](const auto& entry) { return entry.second.rectangles == buffer; });
}

auto Manager::AdvanceLightmapUpload(LightmapHandle handle,
                                    const resource::LightmapResource& lightmap,
                                    UploadTransaction* transaction, std::uint64_t budgetBytes,
                                    std::optional<bool> frameAllowsOversizeRow)
    -> Result<const LightmapAtlasRecord*> {
    using R = Result<const LightmapAtlasRecord*>;
    AbandonGenerationIfDeviceLost();
    if (!DeviceAvailable())
        return R::Err(ErrorCode::DeviceLost, "Cannot prepare lightmap atlas without a live device",
                      ErrorSubsystem::Rendering);
    DUCT_TRY(ValidateUploadTransaction(transaction));
    auto existing = lightmaps_.find(handle);
    if (existing != lightmaps_.end() && existing->second.state == State::Resident) {
        existing->second.lastUseFrame = frameIndex_;
        return R::Ok(&existing->second);
    }
    if (existing != lightmaps_.end() && existing->second.state == State::Failed)
        return R::Err(ErrorCode::InvalidState, "Abort the failed lightmap upload transaction",
                      ErrorSubsystem::Rendering);
    if (!transaction) {
        DUCT_TRY_ASSIGN(auto local, BeginUploadTransaction());
        DUCT_TRY_ASSIGN(
            const auto* complete,
            AdvanceLightmapUpload(handle, lightmap, &local, budgetBytes, frameAllowsOversizeRow));
        DUCT_TRY_ASSIGN([[maybe_unused]] const auto completion, SubmitUploadTransaction(local));
        return R::Ok(complete);
    }
    if (budgetBytes == 0)
        return R::Ok(nullptr);
    const bool created = existing == lightmaps_.end();
    if (created) {
        DUCT_TRY_ASSIGN(auto record, CreateAtlas(*device_, *gpuRuntime_, lightmap.GetDesc()));
        existing = lightmaps_.emplace(handle, std::move(record)).first;
    }
    auto& record = existing->second;
    auto& pending = *record.upload;
    auto* const step = transaction->impl_.get();
    if (pending.transaction == step)
        return R::Ok(pending.finishesInTransaction ? &record : nullptr);

    step->rollbackActions.emplace_back([this, step, handle, created] {
        const auto entry = lightmaps_.find(handle);
        if (entry == lightmaps_.end())
            return;
        if (created || entry->second.state == State::Failed ||
            step->state == UploadTransactionState::Failed) {
            DestroyLightmapRecord(entry->second);
            lightmaps_.erase(entry);
        } else if (entry->second.upload) {
            // Only a commit advances the authoritative cursor.
            entry->second.upload->transaction = nullptr;
        }
    });
    auto queued =
        QueueLightmapStep(*gpuRuntime_, step->batch, record, budgetBytes, frameAllowsOversizeRow);
    if (queued.IsErr()) {
        // A later band can fail after earlier copies have been queued. The transaction's
        // rollback owns their destination until the batch has been discarded.
        record.state = State::Failed;
        record.upload.reset();
        return R::Err(std::move(queued).TakeError());
    }
    const auto next = queued.Unwrap();
    pending.transaction = step;
    pending.finishesInTransaction = next.rectanglesUploaded;
    step->commitActions.emplace_back([this, handle, next] {
        auto& entry = lightmaps_.at(handle);
        entry.lastUseFrame = frameIndex_;
        CommitLightmapStep(entry, next);
    });
    return R::Ok(next.rectanglesUploaded ? &record : nullptr);
}

void Manager::AbandonLightmapsForDeviceLost() noexcept {
    for (auto& [key, record] : lightmaps_) {
        record.state = State::DeviceLost;
        record.upload.reset();
    }
}

void Manager::DestroyLightmapRecord(LightmapAtlasRecord& record) noexcept {
    AbandonGenerationIfDeviceLost();
    if (!deviceLost_ && gpuRuntime_ != nullptr) {
        const auto retired = RetireAtlas(*device_, *gpuRuntime_, record);
        if (retired.IsErr())
            Fatal("render_residency", retired.GetError());
    }
    record = {};
}

} // namespace duct::render_residency
