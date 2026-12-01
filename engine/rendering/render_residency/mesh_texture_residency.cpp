#include "engine/rendering/render_residency/render_residency_internal.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/render_assets/geometry/geometry_asset.h"
#include "engine/rendering/rhi/rhi_copy.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::render_residency {

using detail::AttachCleanupFailure;
using detail::CombineHash;
using detail::PackEnvironmentLut;
using detail::ReadyVector;
using detail::RetireOrFatal;
using detail::TextureFormatToRhi;

namespace detail {

[[nodiscard]] auto TextureFormatToRhi(resource::TextureFormat format) -> Result<rhi::Format> {
    switch (format) {
    case resource::TextureFormat::R8G8B8A8_UNorm:
        return Result<rhi::Format>::Ok(rhi::Format::R8G8B8A8_UNorm);
    case resource::TextureFormat::R8G8B8A8_SRGB:
        return Result<rhi::Format>::Ok(rhi::Format::R8G8B8A8_SRGB);
    case resource::TextureFormat::R16G16B16A16_SFloat:
        return Result<rhi::Format>::Ok(rhi::Format::R16G16B16A16_SFloat);
    case resource::TextureFormat::R16G16_SFloat:
        return Result<rhi::Format>::Ok(rhi::Format::R16G16_SFloat);
    case resource::TextureFormat::BC1_UNorm:
        return Result<rhi::Format>::Ok(rhi::Format::BC1_UNorm);
    case resource::TextureFormat::BC1_SRGB:
        return Result<rhi::Format>::Ok(rhi::Format::BC1_SRGB);
    case resource::TextureFormat::BC3_UNorm:
        return Result<rhi::Format>::Ok(rhi::Format::BC3_UNorm);
    case resource::TextureFormat::BC3_SRGB:
        return Result<rhi::Format>::Ok(rhi::Format::BC3_SRGB);
    case resource::TextureFormat::BC5_UNorm:
        return Result<rhi::Format>::Ok(rhi::Format::BC5_UNorm);
    case resource::TextureFormat::BC7_UNorm:
        return Result<rhi::Format>::Ok(rhi::Format::BC7_UNorm);
    case resource::TextureFormat::BC7_SRGB:
        return Result<rhi::Format>::Ok(rhi::Format::BC7_SRGB);
    case resource::TextureFormat::BC6H_UFloat:
        return Result<rhi::Format>::Ok(rhi::Format::BC6H_UFloat);
    case resource::TextureFormat::Unknown:
        break;
    }
    return Result<rhi::Format>::Err(ErrorCode::InvalidData,
                                    "RenderResidency: unsupported texture format",
                                    duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto ReadyVector(std::uint32_t count) -> std::vector<TextureSubresourceReadiness> {
    std::vector<TextureSubresourceReadiness> readiness;
    readiness.resize(count);
    for (auto& item : readiness) {
        item.requested = true;
        item.resident = true;
    }
    return readiness;
}

} // namespace detail

auto Manager::TextureKeyHash::operator()(const TextureKey& key) const noexcept -> std::size_t {
    std::size_t hash = resource::Handle<resource::TextureResource>::Hash{}(key.resource);
    if (!key.fileSource.IsNull())
        hash = CombineHash(
            hash, resource::Handle<resource::MaterialTextureSource>::Hash{}(key.fileSource));
    hash = CombineHash(hash, static_cast<std::size_t>(key.policy.colorSpace));
    return CombineHash(hash, key.policy.packEnvironmentLut);
}

auto Manager::NextTextureHandle() noexcept -> TextureHandle {
    return TextureHandle{.index = nextTextureHandleIndex_++, .generation = 1};
}

auto Manager::GetOrUploadMesh(resource::Handle<resource::MeshResource> handle,
                              const resource::MeshResource& mesh, UploadTransaction* transaction)
    -> Result<std::reference_wrapper<const MeshRecord>> {
    if (!DeviceAvailable()) {
        return Result<std::reference_wrapper<const MeshRecord>>::Err(
            ErrorCode::DeviceLost, "RenderResidency: device is not available for mesh residency",
            duct::ErrorSubsystem::Rendering);
    }
    auto transactionValidation = ValidateUploadTransaction(transaction);
    if (transactionValidation.IsErr()) {
        return Result<std::reference_wrapper<const MeshRecord>>::Err(
            std::move(transactionValidation).TakeError());
    }
    auto it = meshes_.find(handle);
    if (it != meshes_.end()) {
        it->second.lastUseFrame = frameIndex_;
        return Result<std::reference_wrapper<const MeshRecord>>::Ok(std::cref(it->second));
    }

    auto record = CreateMeshRecord(handle, mesh,
                                   transaction != nullptr ? &transaction->impl_->batch : nullptr);
    if (record.IsErr()) {
        ++metrics_.cumulative.failedRequests;
        return Result<std::reference_wrapper<const MeshRecord>>::Err(std::move(record).TakeError());
    }
    auto [emplacedIt, emplaced] = meshes_.emplace(handle, std::move(record).Unwrap());
    (void)emplaced;
    if (transaction != nullptr) {
        RegisterTransactionEntryActions(*transaction, meshes_, handle, &Manager::DestroyMeshRecord);
    }
    RecomputeMetrics();
    return Result<std::reference_wrapper<const MeshRecord>>::Ok(std::cref(emplacedIt->second));
}

namespace {
auto MeshRecordFromBuffers(resource::Handle<resource::MeshResource> handle,
                           gpu_upload::MeshBuffers buffers, State state, std::uint64_t frame)
    -> MeshRecord {
    MeshRecord record;
    record.state = state;
    record.lastUseFrame = frame;
    record.resourceHandle = handle;
    record.vertexBuffer = buffers.vertexBuffer;
    record.indexBuffer = buffers.indexBuffer;
    record.vertexCount = buffers.vertexCount;
    record.indexCount = buffers.indexCount;
    record.residentByteSize = buffers.residentByteSize;
    record.subMeshes = std::move(buffers.subMeshes);
    record.bounds = buffers.boundingBox;
    buffers.vertexBuffer.Reset();
    buffers.indexBuffer.Reset();

    return record;
}
} // namespace

auto Manager::CreateMeshRecord(MeshKey handle, const resource::MeshResource& mesh,
                               gpu_runtime::UploadBatch* batch) -> Result<MeshRecord> {
    DUCT_TRY(render_assets::geometry::ValidateGeometryBackendCompatibility(mesh));
    DUCT_TRY_ASSIGN(auto buffers, gpu_upload::UploadMeshBuffers(*gpuRuntime_, mesh, batch));
    return Result<MeshRecord>::Ok(
        MeshRecordFromBuffers(handle, std::move(buffers),
                              batch == nullptr ? State::Resident : State::Uploading, frameIndex_));
}

auto Manager::AcquireRayBuildMesh(resource::Handle<resource::MeshResource> handle,
                                  const resource::MeshResource& mesh)
    -> Result<render::RayBuildMeshLease> {
    DUCT_TRY_ASSIGN(const auto resident, GetOrUploadMesh(handle, mesh));
    auto& record = meshes_.at(handle);
    if (resident.get().state != State::Resident) {
        return Result<render::RayBuildMeshLease>::Err(ErrorCode::InvalidState,
                                                      "Ray build mesh upload has not committed",
                                                      ErrorSubsystem::Rendering);
    }
    if (!record.rayBuildMesh) {
        record.rayBuildMesh = std::make_shared<const render::RayBuildMesh>(
            render::RayBuildMesh{.vertices = record.vertexBuffer,
                                 .indices = record.indexBuffer,
                                 .vertexCount = record.vertexCount,
                                 .vertexStride = sizeof(resource::StaticMeshVertex),
                                 .positionOffset = offsetof(resource::StaticMeshVertex, position)});
    }
    return Result<render::RayBuildMeshLease>::Ok(record.rayBuildMesh);
}

auto Manager::AllocateTextureRecord(resource::Handle<resource::TextureResource> handle,
                                    const resource::TextureResource& texture,
                                    std::string_view debugName, TexturePolicy policy, State state)
    -> Result<TextureRecord> {
    DUCT_TRY_ASSIGN(auto record, AllocateTextureImage(texture.GetFormat(), texture.GetWidth(),
                                                      texture.GetHeight(), texture.GetMipLevels(),
                                                      texture.GetData().size(), false, debugName,
                                                      policy, state));
    record.resourceHandle = handle;
    record.mipReadiness = ReadyVector(record.mipLevels);
    record.layerReadiness = ReadyVector(record.arrayLayers);
    return Result<TextureRecord>::Ok(std::move(record));
}

auto Manager::AllocateTextureImage(resource::TextureFormat sourceFormat, std::uint32_t width,
                                   std::uint32_t height, std::uint32_t mipLevels, std::size_t bytes,
                                   bool transferSrc, std::string_view debugName,
                                   TexturePolicy policy, State state) -> Result<TextureRecord> {
    auto rhiFormat = TextureFormatToRhi(sourceFormat);
    if (rhiFormat.IsErr()) {
        return Result<TextureRecord>::Err(std::move(rhiFormat).TakeError());
    }

    rhi::TextureDesc desc{};
    desc.width = width;
    desc.height = height;
    desc.format = rhiFormat.Unwrap();
    if (sourceFormat == resource::TextureFormat::R8G8B8A8_UNorm ||
        sourceFormat == resource::TextureFormat::R8G8B8A8_SRGB) {
        desc.format = policy.colorSpace == resource::MaterialColorSpace::SRGB
                          ? rhi::Format::R8G8B8A8_SRGB
                          : rhi::Format::R8G8B8A8_UNorm;
    }
    desc.mipLevels = mipLevels;
    desc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    if (transferSrc)
        desc.usage = desc.usage | rhi::TextureUsage::TransferSrc;
    const std::string debugNameStorage{debugName};
    desc.debugName = debugNameStorage.c_str();

    const auto block = rhi::FormatBlockLayout(desc.format);
    if (block.compressed) {
        DUCT_TRY(rhi::ValidateTextureFormatSupport(
            desc, device_->QueryTextureFormatSupport(desc.format), true));
    }
    auto textureResult = gpuRuntime_->CreateTexture(desc);
    if (textureResult.IsErr()) {
        return Result<TextureRecord>::Err(std::move(textureResult).TakeError());
    }

    TextureRecord record;
    record.handle = NextTextureHandle();
    record.state = state;
    record.colorSpace = policy.colorSpace;
    record.texture = std::move(textureResult).Unwrap();
    record.format = desc.format;
    record.width = width;
    record.height = height;
    record.mipLevels = desc.mipLevels;
    record.arrayLayers = desc.arrayLayers;
    record.residentByteSize = bytes;
    record.compression = {.profile = block.compressed
                                         ? rhi::TextureCompressionProfile::BC
                                         : rhi::TextureCompressionProfile::Uncompressed,
                          .blockLayout = block};

    return Result<TextureRecord>::Ok(std::move(record));
}

namespace {
auto TextureMipUpload(const TextureRecord& record, const resource::TextureResource& texture,
                      std::uint32_t level) -> gpu_runtime::TextureUploadRequest {
    return {.dst = record.texture,
            .mipLevel = level,
            .width = (std::max)(texture.GetWidth() >> level, 1U),
            .height = (std::max)(texture.GetHeight() >> level, 1U),
            .format = record.format,
            .data = texture.GetMipData(level)};
}
} // namespace

auto Manager::CreateTextureRecord(resource::Handle<resource::TextureResource> handle,
                                  const resource::TextureResource& texture,
                                  std::string_view debugName, TexturePolicy policy,
                                  gpu_runtime::UploadBatch* batch) -> Result<TextureRecord> {
    DUCT_TRY_ASSIGN(auto record,
                    AllocateTextureRecord(handle, texture, debugName, policy,
                                          batch == nullptr ? State::Resident : State::Uploading));
    for (std::uint32_t level = 0; level < record.mipLevels; ++level) {
        const auto upload = TextureMipUpload(record, texture, level);
        auto uploaded = batch != nullptr
                            ? gpuRuntime_->QueueUpload(*batch, upload)
                            : gpuRuntime_->UploadTexture2D(upload).AndThen([&](auto token) {
                                  return gpuRuntime_->ConsumeUpload(std::move(token));
                              });
        if (uploaded.IsErr()) {
            auto retired = gpu_runtime::RetireAfterCompletedWork(*gpuRuntime_, record.texture,
                                                                 "render_residency_texture_error");
            return Result<TextureRecord>::Err(
                AttachCleanupFailure(std::move(uploaded).TakeError(), std::move(retired),
                                     "render_residency_texture_error"));
        }
    }
    return Result<TextureRecord>::Ok(std::move(record));
}

auto Manager::GetOrUploadTexture(resource::Handle<resource::TextureResource> handle,
                                 const resource::TextureResource& texture, TexturePolicy policy,
                                 UploadTransaction* transaction)
    -> Result<std::reference_wrapper<const TextureRecord>> {
    if (!DeviceAvailable()) {
        return Result<std::reference_wrapper<const TextureRecord>>::Err(
            ErrorCode::DeviceLost, "RenderResidency: device is not available for texture residency",
            duct::ErrorSubsystem::Rendering);
    }
    auto transactionValidation = ValidateUploadTransaction(transaction);
    if (transactionValidation.IsErr()) {
        return Result<std::reference_wrapper<const TextureRecord>>::Err(
            std::move(transactionValidation).TakeError());
    }
    const TextureKey key{.resource = handle, .policy = policy};
    auto it = textures_.find(key);
    if (it != textures_.end()) {
        it->second.lastUseFrame = frameIndex_;
        return Result<std::reference_wrapper<const TextureRecord>>::Ok(std::cref(it->second));
    }

    auto* batch = transaction != nullptr ? &transaction->impl_->batch : nullptr;
    auto record = [&]() -> Result<TextureRecord> {
        if (!policy.packEnvironmentLut)
            return CreateTextureRecord(handle, texture, "render_residency_texture", policy, batch);
        DUCT_TRY_ASSIGN(auto atlas,
                        PackEnvironmentLut(
                            &texture, device_->GetFeatureProfile().limits.maxTexture2DDimension));
        return CreateTextureRecord(handle, atlas, "render_residency_environment_lut", policy,
                                   batch);
    }();
    if (record.IsErr()) {
        ++metrics_.cumulative.failedRequests;
        return Result<std::reference_wrapper<const TextureRecord>>::Err(
            std::move(record).TakeError());
    }
    auto value = std::move(record).Unwrap();
    value.lastUseFrame = frameIndex_;
    auto [emplacedIt, emplaced] = textures_.emplace(key, std::move(value));
    (void)emplaced;
    if (transaction != nullptr) {
        RegisterTransactionEntryActions(*transaction, textures_, key,
                                        &Manager::DestroyTextureRecord);
    }
    RecomputeMetrics();
    return Result<std::reference_wrapper<const TextureRecord>>::Ok(std::cref(emplacedIt->second));
}

auto Manager::CreateExplicitTextureEntry(const resource::TextureResource& texture,
                                         std::string_view policyKey, TexturePolicy policy,
                                         UploadTransaction* transaction)
    -> Result<std::reference_wrapper<const TextureRecord>> {
    if (!DeviceAvailable()) {
        return Result<std::reference_wrapper<const TextureRecord>>::Err(
            ErrorCode::DeviceLost,
            "RenderResidency: device is not available for explicit texture residency",
            duct::ErrorSubsystem::Rendering);
    }
    auto transactionValidation = ValidateUploadTransaction(transaction);
    if (transactionValidation.IsErr()) {
        return Result<std::reference_wrapper<const TextureRecord>>::Err(
            std::move(transactionValidation).TakeError());
    }
    if (policyKey.empty()) {
        return Result<std::reference_wrapper<const TextureRecord>>::Err(
            ErrorCode::InvalidData,
            "RenderResidency: explicit texture policy key must not be empty",
            duct::ErrorSubsystem::Rendering);
    }
    const std::string key{policyKey};
    auto existing = explicitTextures_.find(key);
    if (existing != explicitTextures_.end()) {
        existing->second.lastUseFrame = frameIndex_;
        return Result<std::reference_wrapper<const TextureRecord>>::Ok(std::cref(existing->second));
    }

    auto record = CreateTextureRecord({}, texture, policyKey, policy,
                                      transaction ? &transaction->impl_->batch : nullptr);
    if (record.IsErr()) {
        ++metrics_.cumulative.failedRequests;
        return Result<std::reference_wrapper<const TextureRecord>>::Err(
            std::move(record).TakeError());
    }
    auto value = std::move(record).Unwrap();
    value.explicitPolicyKey = key;
    value.lastUseFrame = frameIndex_;
    auto [emplacedIt, emplaced] = explicitTextures_.emplace(key, std::move(value));
    (void)emplaced;
    if (transaction != nullptr) {
        RegisterTransactionEntryActions(*transaction, explicitTextures_, key,
                                        &Manager::DestroyTextureRecord);
    }
    RecomputeMetrics();
    return Result<std::reference_wrapper<const TextureRecord>>::Ok(std::cref(emplacedIt->second));
}

template <typename PendingMap, typename Key>
auto Manager::AppendPendingFrameUpload(UploadTransaction& transaction, PendingMap& jobs, Key key,
                                       std::span<const gpu_runtime::UploadSource> source,
                                       auto complete) -> Result<bool> {
    auto& job = jobs.at(key);
    auto& frame = *transaction.impl_;
    if (job.transaction == &frame)
        return Result<bool>::Ok(job.completesInFrame);
    DUCT_ASSERT(job.transaction == nullptr, "The preceding upload frame must be settled first");
    DUCT_TRY_ASSIGN(const auto next,
                    gpuRuntime_->QueueUploadPrefix(frame.batch, source, job.cursor,
                                                   *frame.frameBudget, frame.allowOversizeRow));
    const auto topology = device_->GetQueueTopology();
    const auto dedicated = topology.Resolve(rhi::GpuQueueClass::Copy) == rhi::GpuQueueClass::Copy;
    const bool coldMesh =
        job.vertexBuffer.IsValid() && job.cursor.copy == 0 && job.cursor.offset == 0 &&
        !job.cursor.complete &&
        (source.size() == 2 &&
         (std::get<gpu_runtime::BufferUploadRequest>(source[0]).data.size() +
                  std::get<gpu_runtime::BufferUploadRequest>(source[1]).data.size() >=
              64U * 1024U ||
          !next.complete));
    const bool coldImage =
        job.image.IsValid() && job.cursor.copy == 0 && job.cursor.offset == 0 &&
        !job.cursor.complete &&
        (!next.complete ||
         (source.size() > 1 &&
          std::get<gpu_runtime::TextureUploadRequest>(source.front()).data.size() >= 64U * 1024U));
    bool canCopyImage = false;
    if (frame.queueBatches && dedicated && coldImage) {
        canCopyImage = frame.CanStreamImagesOnCopy(*device_);
        // On coarser families only admit a complete, aligned upload. A partial upload must
        // stay on Graphics; subsequent frames can split at different row boundaries.
        if (!canCopyImage && next.complete) {
            DUCT_TRY_ASSIGN(const auto image, device_->GetTextureInfo(job.image));
            const auto grain = topology.channels[rhi::QueueIndex(rhi::GpuQueueClass::Copy)]
                                   .imageTransferGranularity;
            canCopyImage = std::ranges::all_of(source, [&](const auto& request) {
                const auto& copy = std::get<gpu_runtime::TextureUploadRequest>(request);
                return rhi::FitsImageTransferGranularity(
                    image,
                    {.destinationSubresource = {copy.mipLevel, copy.arrayLayer},
                     .destinationOffsetX = copy.offsetX,
                     .destinationOffsetY = copy.offsetY,
                     .destinationOffsetZ = copy.destinationOffsetZ,
                     .width = copy.width,
                     .height = copy.height,
                     .depth = copy.depth},
                    grain);
            });
        }
    }
    const bool gotWork = next.copy != job.cursor.copy || next.offset != job.cursor.offset;
    if (frame.queueBatches && dedicated && (coldMesh || canCopyImage || job.lastCopy.value != 0) &&
        (gotWork || job.acquirePending)) {
        const auto registerBuffer = [&](rhi::BufferHandle buffer, rhi::ResourceState state) {
            frame.copyTargets.push_back(
                {.buffer = buffer,
                 .priorCopy = job.lastCopy,
                 .acquireState = next.complete ? state : rhi::ResourceState::Undefined,
                 .acquirePending = job.acquirePending});
        };
        if (job.image.IsValid()) {
            frame.copyTargets.push_back({.image = job.image,
                                         .priorCopy = job.lastCopy,
                                         .acquireState = next.complete
                                                             ? rhi::ResourceState::ShaderRead
                                                             : rhi::ResourceState::Undefined,
                                         .acquirePending = job.acquirePending});
        } else {
            registerBuffer(job.vertexBuffer, rhi::ResourceState::VertexBuffer);
            registerBuffer(job.indexBuffer, rhi::ResourceState::IndexBuffer);
        }
        if (gotWork) {
            frame.copyActions.emplace_back([&jobs, key, next](rhi::QueuePoint point) {
                auto& pending = jobs.at(key);
                pending.cursor = next;
                pending.lastCopy = point;
                pending.acquirePending = next.complete;
            });
        }
    }
    job.transaction = &frame;
    job.completesInFrame = next.complete;
    frame.rollbackActions.emplace_back([&jobs, key] {
        auto& pending = jobs.at(key);
        pending.transaction = nullptr;
        pending.completesInFrame = false;
    });
    frame.commitActions.emplace_back([&jobs, key, next, complete] {
        if (next.complete) {
            complete();
            jobs.erase(key);
        } else {
            auto& pending = jobs.at(key);
            pending.cursor = next;
            pending.transaction = nullptr;
        }
    });
    return Result<bool>::Ok(next.complete);
}

auto Manager::PrepareFrameMesh(core::AssetId asset, MeshKey handle,
                               const resource::MeshResource& mesh, UploadTransaction& transaction)
    -> Result<const MeshRecord*> {
    DUCT_TRY(ValidateUploadTransaction(&transaction));
    using R = Result<const MeshRecord*>;
    const auto publish = [this, asset, handle] {
        auto& record = meshes_.at(handle);
        record.state = State::Resident;
        record.frameAsset = asset;
        if (!asset.IsNull())
            frameMeshes_.insert_or_assign(asset, handle);
    };
    auto found = meshes_.find(handle);
    if (!transaction.impl_->frameBudget) {
        DUCT_TRY_ASSIGN(const auto record, GetOrUploadMesh(handle, mesh, &transaction));
        auto& entry = meshes_.at(handle);
        if (entry.frameAsset != asset) {
            entry.frameAsset = asset;
            transaction.impl_->commitActions.emplace_back(publish);
        }
        return R::Ok(&record.get());
    }
    if (found != meshes_.end() && found->second.state == State::Resident) {
        found->second.lastUseFrame = frameIndex_;
        if (found->second.frameAsset != asset)
            publish();
        return R::Ok(&found->second);
    }
    const auto previous = [&]() -> R {
        const auto published = frameMeshes_.find(asset);
        if (published != frameMeshes_.end()) {
            const auto record = meshes_.find(published->second);
            if (record != meshes_.end()) {
                record->second.lastUseFrame = frameIndex_;
                return R::Ok(&record->second);
            }
        }
        return R::Ok(nullptr);
    };
    if (found == meshes_.end()) {
        DUCT_TRY_ASSIGN(const auto used, MeasureUploadTransaction(transaction));
        if (used >= *transaction.impl_->frameBudget)
            return previous();
        DUCT_TRY(render_assets::geometry::ValidateGeometryBackendCompatibility(mesh));
        DUCT_TRY_ASSIGN(auto buffers, gpu_upload::AllocateMeshBuffers(*gpuRuntime_, mesh));
        auto record =
            MeshRecordFromBuffers(handle, std::move(buffers), State::Uploading, frameIndex_);
        pendingMeshes_.emplace(handle, PendingFrameUpload{.vertexBuffer = record.vertexBuffer,
                                                          .indexBuffer = record.indexBuffer});
        found = meshes_.emplace(handle, std::move(record)).first;
    }
    const std::array<gpu_runtime::UploadSource, 2> source{
        gpu_runtime::BufferUploadRequest{.dst = found->second.vertexBuffer,
                                         .data = mesh.GetStaticVertexBytes()},
        gpu_runtime::BufferUploadRequest{.dst = found->second.indexBuffer,
                                         .data = std::as_bytes(mesh.GetIndices())}};
    DUCT_TRY_ASSIGN(const bool ready,
                    AppendPendingFrameUpload(transaction, pendingMeshes_, handle, source, publish));
    // A replacement scheduled for publication can still be rolled back with this frame.
    auto retained = previous();
    if (ready) {
        found->second.lastUseFrame = frameIndex_;
        return R::Ok(&found->second);
    }
    return retained;
}

auto Manager::PrepareFrameTexture(core::AssetId asset,
                                  resource::Handle<resource::TextureResource> handle,
                                  const resource::TextureResource& texture, TexturePolicy policy,
                                  UploadTransaction& transaction) -> Result<const TextureRecord*> {
    DUCT_TRY(ValidateUploadTransaction(&transaction));
    DUCT_ASSERT(!policy.packEnvironmentLut,
                "Material texture uploads use their original mip chain");
    using R = Result<const TextureRecord*>;
    const TextureKey key{.resource = handle, .policy = policy};
    const auto publish = [this, asset, key] {
        auto& record = textures_.at(key);
        record.state = State::Resident;
        record.frameAsset = asset;
        if (!asset.IsNull())
            frameTextures_[key.policy.colorSpace == resource::MaterialColorSpace::SRGB]
                .insert_or_assign(asset, key);
    };
    auto found = textures_.find(key);
    if (!transaction.impl_->frameBudget) {
        DUCT_TRY_ASSIGN(const auto record,
                        GetOrUploadTexture(handle, texture, policy, &transaction));
        auto& entry = textures_.at(key);
        if (!asset.IsNull() && entry.frameAsset != asset) {
            entry.frameAsset = asset;
            transaction.impl_->commitActions.emplace_back(publish);
        }
        return R::Ok(&record.get());
    }
    if (found != textures_.end() && found->second.state == State::Resident) {
        found->second.lastUseFrame = frameIndex_;
        if (!asset.IsNull() && found->second.frameAsset != asset)
            publish();
        return R::Ok(&found->second);
    }
    const auto previous = [&]() -> R {
        auto& versions = frameTextures_[policy.colorSpace == resource::MaterialColorSpace::SRGB];
        const auto published = versions.find(asset);
        if (published != versions.end()) {
            const auto record = textures_.find(published->second);
            if (record != textures_.end()) {
                record->second.lastUseFrame = frameIndex_;
                return R::Ok(&record->second);
            }
        }
        return R::Ok(nullptr);
    };
    if (found == textures_.end()) {
        DUCT_TRY_ASSIGN(const auto used, MeasureUploadTransaction(transaction));
        if (used >= *transaction.impl_->frameBudget)
            return previous();
        DUCT_TRY_ASSIGN(auto record,
                        AllocateTextureRecord(handle, texture, "render_residency_texture", policy,
                                              State::Uploading));
        pendingTextures_.emplace(key, PendingFrameUpload{.image = record.texture});
        found = textures_.emplace(key, std::move(record)).first;
    }
    auto& job = pendingTextures_.at(key);
    if (job.transaction == transaction.impl_.get())
        return job.completesInFrame ? R::Ok(&found->second) : previous();
    std::vector<gpu_runtime::UploadSource> source;
    source.reserve(texture.GetMipLevels());
    for (std::uint32_t mip = 0; mip < texture.GetMipLevels(); ++mip)
        source.emplace_back(TextureMipUpload(found->second, texture, mip));
    DUCT_TRY_ASSIGN(const bool ready,
                    AppendPendingFrameUpload(transaction, pendingTextures_, key, source, publish));
    auto retained = previous();
    if (ready) {
        found->second.lastUseFrame = frameIndex_;
        return R::Ok(&found->second);
    }
    return retained;
}

void Manager::ClosePendingTextureRead(PendingFrameUpload& upload) noexcept {
    if (upload.file != 0) {
        materialTextureReader_->Close(upload.file);
        upload.file = 0;
    }
}

auto Manager::PrepareFrameTexture(resource::Handle<resource::MaterialTextureSource> handle,
                                  const resource::MaterialTextureSource& source,
                                  TexturePolicy policy, UploadTransaction& transaction)
    -> Result<const TextureRecord*> {
    DUCT_TRY(ValidateUploadTransaction(&transaction));
    using R = Result<const TextureRecord*>;
    auto& frame = *transaction.impl_;
    if (materialTextureReader_ == nullptr || !frame.frameBudget)
        return R::Err(ErrorCode::NotInitialized,
                      "File-backed material textures require a frame upload reader",
                      ErrorSubsystem::Rendering);
    const auto asset = source.Asset();
    const TextureKey key{.policy = policy, .fileSource = handle};
    auto& versions = frameTextures_[policy.colorSpace == resource::MaterialColorSpace::SRGB];
    auto found = textures_.find(key);
    if (found == textures_.end())
        found = textures_
                    .emplace(key, TextureRecord{.handle = NextTextureHandle(),
                                                .frameAsset = asset,
                                                .state = State::Uploading,
                                                .fileSource = handle})
                    .first;
    auto& record = found->second;
    record.lastUseFrame = frameIndex_;
    if (record.state == State::Resident)
        return R::Ok(&record);
    const auto previous = [&]() -> R {
        const auto version = versions.find(asset);
        if (version != versions.end()) {
            const auto ready = textures_.find(version->second);
            if (ready != textures_.end()) {
                ready->second.lastUseFrame = frameIndex_;
                return R::Ok(&ready->second);
            }
        }
        return R::Ok(nullptr);
    };
    auto& job = pendingTextures_[key];
    if (job.transaction == &frame)
        return job.completesInFrame ? R::Ok(&record) : previous();
    const auto publishTail = [this, key] {
        auto& pending = pendingTextures_.at(key);
        auto& texture = textures_.at(key);
        auto& range = texture.streamingMipRange;
        range.residentBaseMip = range.requestedBaseMip;
        range.residentMipCount = range.requestedMipCount;
        for (auto& mip : std::span(texture.mipReadiness).subspan(range.residentBaseMip))
            mip.resident = true;
        texture.layerReadiness[0].resident = true;
        texture.state = State::Resident;
        if (range.residentBaseMip != 0) {
            const auto [stream, inserted] = materialMipStreams_.try_emplace(
                &texture, MaterialMipStream{.tail = texture.texture,
                                            .tailBytes = texture.residentByteSize,
                                            .tailBase = range.residentBaseMip});
            DUCT_ASSERT(inserted, "Only initial Tail publication creates a material mip stream");
            texture.materialMipObservation = &stream->second.observation;
        }
        frameTextures_[key.policy.colorSpace == resource::MaterialColorSpace::SRGB]
            .insert_or_assign(texture.frameAsset, key);
        ClosePendingTextureRead(pending);
        pendingTextures_.erase(key);
    };
    if (job.acquirePending) {
        frame.copyTargets.push_back({.image = job.image,
                                     .priorCopy = job.lastCopy,
                                     .acquireState = rhi::ResourceState::ShaderRead,
                                     .acquirePending = true});
        job.transaction = &frame;
        job.completesInFrame = true;
        frame.rollbackActions.emplace_back([this, key] {
            auto& pending = pendingTextures_.at(key);
            pending.transaction = nullptr;
            pending.completesInFrame = false;
        });
        frame.commitActions.emplace_back(publishTail);
        return R::Ok(&record);
    }
    if (job.file == 0) {
        DUCT_TRY_ASSIGN(const auto file, materialTextureReader_->TryOpen(handle, source.File()));
        if (file)
            job.file = *file;
        return previous();
    }
    if (!record.sourceLayout) {
        DUCT_TRY_ASSIGN(const auto* layout, materialTextureReader_->PollLayout(job.file));
        if (layout == nullptr)
            return previous();
        const auto tail = std::ranges::find_if(layout->levels, [](const auto& mip) {
            return (std::max)(mip.width, mip.height) <= 128;
        });
        const auto base = tail == layout->levels.end()
                              ? 0U
                              : static_cast<std::uint32_t>(tail - layout->levels.begin());
        const auto& top = layout->levels[base];
        const auto bytes = layout->fileBytes - top.fileOffset;
        if (bytes > (std::numeric_limits<std::size_t>::max)())
            return R::Err(ErrorCode::InvalidData, "Material image exceeds addressable byte size",
                          ErrorSubsystem::Rendering);
        DUCT_TRY_ASSIGN(auto image, AllocateTextureImage(layout->format, top.width, top.height,
                                                         layout->mipCount - base,
                                                         static_cast<std::size_t>(bytes), base != 0,
                                                         "render_residency_material_texture",
                                                         policy, State::Uploading));
        image.fileSource = handle;
        image.frameAsset = asset;
        image.lastUseFrame = frameIndex_;
        image.sourceLayout = *layout;
        image.streamingMipRange = {.requestedBaseMip = base, .requestedMipCount = image.mipLevels};
        image.mipReadiness.resize(layout->mipCount);
        for (auto& mip : std::span(image.mipReadiness).subspan(base))
            mip.requested = true;
        image.layerReadiness = {{.requested = true}};
        record = std::move(image);
        job.nextMip = base;
        job.image = record.texture;
    }
    const auto& level = record.sourceLayout->levels[job.nextMip];
    if (job.bandRows == 0) {
        const auto rows = static_cast<std::uint32_t>(
            (std::min)(std::uint64_t{level.blockRows - job.nextRow},
                       (std::max)(std::uint64_t{1},
                                  std::uint64_t{2U * 1024 * 1024} / level.tightRowBytes)));
        DUCT_TRY_ASSIGN(const bool submitted, materialTextureReader_->TryRead(
                                                  job.file, {job.nextMip, job.nextRow, rows}));
        if (submitted)
            job.bandRows = rows;
        return previous();
    }
    DUCT_TRY_ASSIGN(const auto band, materialTextureReader_->PollBand(job.file));
    if (band.empty())
        return previous();
    const auto block = record.compression.blockLayout.blockHeight;
    const auto y = job.nextRow * block;
    const std::array<gpu_runtime::UploadSource, 1> rows{gpu_runtime::TextureUploadRequest{
        .dst = record.texture,
        .mipLevel = job.nextMip - record.streamingMipRange.requestedBaseMip,
        .offsetY = y,
        .width = level.width,
        .height = (std::min)(level.height - y, job.bandRows * block),
        .rowPitch = level.tightRowBytes,
        .format = record.format,
        .data = band,
    }};
    DUCT_TRY_ASSIGN(const auto before, gpuRuntime_->MeasureUploadBatch(frame.batch));
    DUCT_TRY_ASSIGN(const auto next,
                    gpuRuntime_->QueueUploadPrefix(frame.batch, rows, job.cursor,
                                                   *frame.frameBudget, frame.allowOversizeRow));
    if (!next.complete && next.offset == job.cursor.offset)
        return previous();
    const bool lastBand = job.nextMip + 1 == record.sourceLayout->mipCount &&
                          job.nextRow + job.bandRows == level.blockRows;
    job.completesInFrame = next.complete && lastBand;
    job.transaction = &frame;
    frame.rollbackActions.emplace_back([this, key] {
        auto& pending = pendingTextures_.at(key);
        pending.transaction = nullptr;
        pending.completesInFrame = false;
    });
    DUCT_TRY_ASSIGN(const auto after, gpuRuntime_->MeasureUploadBatch(frame.batch));
    const auto commitCursor = [this, key, next, footprint = after - before] {
        metrics_.materialStreaming.ringFootprintBytes += footprint;
        auto& pending = pendingTextures_.at(key);
        const auto& texture = textures_.at(key);
        pending.cursor = next;
        pending.hasSubmittedImageData = true;
        if (!next.complete)
            return;
        materialTextureReader_->ReleaseBand(pending.file);
        pending.nextRow += pending.bandRows;
        if (pending.nextRow == texture.sourceLayout->levels[pending.nextMip].blockRows) {
            ++pending.nextMip;
            pending.nextRow = 0;
        }
        pending.bandRows = 0;
        pending.cursor = {};
    };
    const bool dedicated = frame.CanStreamImagesOnCopy(*device_) &&
                           (!job.hasSubmittedImageData || job.lastCopy.value != 0);
    if (dedicated) {
        frame.copyTargets.push_back({.image = job.image,
                                     .priorCopy = job.lastCopy,
                                     .acquireState = job.completesInFrame
                                                         ? rhi::ResourceState::ShaderRead
                                                         : rhi::ResourceState::Undefined});
        frame.copyActions.emplace_back([this, key, commitCursor](rhi::QueuePoint point) {
            commitCursor();
            auto& pending = pendingTextures_.at(key);
            pending.lastCopy = point;
            pending.acquirePending = pending.completesInFrame;
        });
    }
    frame.commitActions.emplace_back([this, key, dedicated, commitCursor, publishTail] {
        if (!dedicated)
            commitCursor();
        auto& pending = pendingTextures_.at(key);
        pending.transaction = nullptr;
        if (pending.completesInFrame)
            publishTail();
    });
    return job.completesInFrame ? R::Ok(&record) : previous();
}

auto Manager::GetMesh(resource::Handle<resource::MeshResource> handle) const -> const MeshRecord* {
    auto it = meshes_.find(handle);
    return it == meshes_.end() ? nullptr : &it->second;
}

auto Manager::GetTexture(resource::Handle<resource::TextureResource> handle,
                         TexturePolicy policy) const -> const TextureRecord* {
    auto it = textures_.find(TextureKey{.resource = handle, .policy = policy});
    return it == textures_.end() ? nullptr : &it->second;
}

auto Manager::RetireMeshRecord(const MeshRecord& record, rhi::GpuRetirementToken token)
    -> Result<void> {
    const std::array buffers{record.vertexBuffer, record.indexBuffer == record.vertexBuffer
                                                      ? rhi::BufferHandle{}
                                                      : record.indexBuffer};
    return gpuRuntime_->RetireResidency({.buffers = buffers}, token);
}

void Manager::DestroyMeshRecord(MeshRecord& record) noexcept {
    AbandonGenerationIfDeviceLost();
    if (!deviceLost_ && gpuRuntime_ != nullptr) {
        if (record.vertexBuffer.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.vertexBuffer, "render_residency_mesh_vertex");
        }
        if (record.indexBuffer.IsValid() && record.indexBuffer != record.vertexBuffer) {
            RetireOrFatal(*gpuRuntime_, record.indexBuffer, "render_residency_mesh_index");
        }
    }
    record = {};
}

void Manager::DestroyTextureRecord(TextureRecord& record) noexcept {
    AbandonGenerationIfDeviceLost();
    DestroyMaterialMipStream(record);
    if (!deviceLost_ && gpuRuntime_ != nullptr) {
        ReleaseIndexedTexture(record.handle);
        if (record.texture.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.texture, "render_residency_texture");
        }
    }
    record = {};
}

} // namespace duct::render_residency
