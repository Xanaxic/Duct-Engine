#include "engine/rendering/render_residency/render_residency_internal.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/render_assets/geometry/geometry_asset.h"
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
    auto rhiFormat = TextureFormatToRhi(texture.GetFormat());
    if (rhiFormat.IsErr()) {
        return Result<TextureRecord>::Err(std::move(rhiFormat).TakeError());
    }

    rhi::TextureDesc desc{};
    desc.width = texture.GetWidth();
    desc.height = texture.GetHeight();
    desc.format = rhiFormat.Unwrap();
    if (texture.GetFormat() == resource::TextureFormat::R8G8B8A8_UNorm ||
        texture.GetFormat() == resource::TextureFormat::R8G8B8A8_SRGB) {
        desc.format = policy.colorSpace == resource::MaterialColorSpace::SRGB
                          ? rhi::Format::R8G8B8A8_SRGB
                          : rhi::Format::R8G8B8A8_UNorm;
    }
    desc.mipLevels = texture.GetMipLevels();
    desc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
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
    record.resourceHandle = handle;
    record.colorSpace = policy.colorSpace;
    record.texture = std::move(textureResult).Unwrap();
    record.format = desc.format;
    record.width = texture.GetWidth();
    record.height = texture.GetHeight();
    record.mipLevels = desc.mipLevels;
    record.arrayLayers = desc.arrayLayers;
    record.residentByteSize = texture.GetData().size();
    record.compression = {.profile = block.compressed
                                         ? rhi::TextureCompressionProfile::BC
                                         : rhi::TextureCompressionProfile::Uncompressed,
                          .blockLayout = block};

    record.mipReadiness = ReadyVector(record.mipLevels);
    record.layerReadiness = ReadyVector(record.arrayLayers);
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
        if (entry.frameAsset != asset) {
            entry.frameAsset = asset;
            transaction.impl_->commitActions.emplace_back(publish);
        }
        return R::Ok(&record.get());
    }
    if (found != textures_.end() && found->second.state == State::Resident) {
        found->second.lastUseFrame = frameIndex_;
        if (found->second.frameAsset != asset)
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
    if (!deviceLost_ && gpuRuntime_ != nullptr) {
        ReleaseIndexedTexture(record.handle);
        if (record.texture.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.texture, "render_residency_texture");
        }
    }
    record = {};
}

} // namespace duct::render_residency
