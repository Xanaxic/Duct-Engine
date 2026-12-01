#include "engine/rendering/render_residency/render_residency_internal.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/mesh_artifact.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace duct::render_residency {

namespace {

constexpr std::uint32_t kWarningEvictionBatchLimit = 1;
constexpr std::uint32_t kCriticalEvictionBatchLimit = 4;
constexpr log::Category kLogCategory{"RenderResidency"};

[[nodiscard]] auto EvictionBatchLimit(rhi::GpuMemoryPressureLevel level) noexcept -> std::uint32_t {
    if (level == rhi::GpuMemoryPressureLevel::Warning) {
        return kWarningEvictionBatchLimit;
    }
    if (static_cast<std::uint8_t>(level) >=
        static_cast<std::uint8_t>(rhi::GpuMemoryPressureLevel::Critical)) {
        return kCriticalEvictionBatchLimit;
    }
    return 0;
}

[[nodiscard]] auto EvictionEligible(State state, std::uint64_t lastUseFrame,
                                    std::uint64_t frameIndex) noexcept -> bool {
    return state == State::Resident && lastUseFrame < frameIndex &&
           frameIndex - lastUseFrame >= kMinimumEvictionAgeFrames;
}

} // namespace

namespace detail {

[[nodiscard]] auto AttachCleanupFailure(Error error, Result<void>&& cleanup,
                                        std::string_view cleanupContext) -> Error {
    if (cleanup.IsErr()) {
        error = std::move(error).WithRelated(std::move(cleanup).TakeError().WithContext(
            std::string(cleanupContext) + " cleanup failed"));
    }
    return error;
}

[[nodiscard]] auto AlignUniformBindingRange(const gpu_runtime::Runtime& gpuRuntime,
                                            std::uint64_t byteSize) noexcept -> std::uint64_t {
    const std::uint64_t alignment =
        gpuRuntime.GetDevice().GetFeatureProfile().limits.dynamicUniformBufferOffsetAlignment;
    if (alignment <= 1 || byteSize == 0) {
        return byteSize;
    }
    const std::uint64_t remainder = byteSize % alignment;
    return remainder == 0 ? byteSize : byteSize + (alignment - remainder);
}

[[nodiscard]] auto CombineHash(std::size_t seed, std::size_t value) noexcept -> std::size_t {
    return seed ^ (value + 0x9e3779b97f4a7c15ULL + (seed << 6U) + (seed >> 2U));
}

void RetireOrFatal(gpu_runtime::Runtime& gpuRuntime, rhi::BufferHandle handle,
                   const char* debugName) noexcept {
    auto result = gpu_runtime::RetireAfterCompletedWork(gpuRuntime, handle, debugName);
    if (result.IsErr()) {
        Fatal("RenderResidency", result.GetError().Message());
    }
}

void RetireOrFatal(gpu_runtime::Runtime& gpuRuntime, rhi::TextureHandle handle,
                   const char* debugName) noexcept {
    auto result = gpu_runtime::RetireAfterCompletedWork(gpuRuntime, handle, debugName);
    if (result.IsErr()) {
        Fatal("RenderResidency", result.GetError().Message());
    }
}

void RetireOrFatal(gpu_runtime::Runtime& gpuRuntime, rhi::SamplerHandle handle,
                   const char* debugName) noexcept {
    auto result = gpu_runtime::RetireAfterCompletedWork(gpuRuntime, handle, debugName);
    if (result.IsErr()) {
        Fatal("RenderResidency", result.GetError().Message());
    }
}

void RetireOrFatal(gpu_runtime::Runtime& gpuRuntime, rhi::BindGroupHandle handle,
                   const char* debugName) noexcept {
    auto result = gpu_runtime::RetireAfterCompletedWork(gpuRuntime, handle, debugName);
    if (result.IsErr()) {
        Fatal("RenderResidency", result.GetError().Message());
    }
}

} // namespace detail

UploadTransaction::UploadTransaction(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl)) {}

UploadTransaction::~UploadTransaction() {
    if (impl_ && impl_->owner != nullptr &&
        (impl_->state == UploadTransactionState::Open ||
         impl_->state == UploadTransactionState::Sealed)) {
        const std::size_t pendingEntryCount = impl_->rollbackActions.size();
        auto abort = impl_->owner->AbortUploadTransaction(*this);
        if (abort.IsErr()) {
            DUCT_LOG_ERROR(kLogCategory,
                           "UploadTransaction abort failed (owner=%s, pending entries=%zu): %s",
                           "RenderResidency.UploadTransaction", pendingEntryCount,
                           std::string(abort.GetError().Message()).c_str());
        }
    }
}

UploadTransaction::UploadTransaction(UploadTransaction&&) noexcept = default;

auto UploadTransaction::operator=(UploadTransaction&& other) noexcept -> UploadTransaction& {
    if (this != &other) {
        if (impl_ && impl_->owner != nullptr &&
            (impl_->state == UploadTransactionState::Open ||
             impl_->state == UploadTransactionState::Sealed)) {
            const std::size_t pendingEntryCount = impl_->rollbackActions.size();
            auto abort = impl_->owner->AbortUploadTransaction(*this);
            if (abort.IsErr()) {
                DUCT_LOG_ERROR(kLogCategory,
                               "UploadTransaction abort failed (owner=%s, pending entries=%zu): %s",
                               "RenderResidency.UploadTransaction", pendingEntryCount,
                               std::string(abort.GetError().Message()).c_str());
            }
        }
        impl_ = std::move(other.impl_);
    }
    return *this;
}

auto UploadTransaction::GetState() const noexcept -> UploadTransactionState {
    return impl_ ? impl_->state : UploadTransactionState::Invalid;
}

auto UploadTransaction::FramePlan() const noexcept -> const gpu_runtime::FrameUploadPlan& {
    DUCT_ASSERT(impl_ && impl_->state == UploadTransactionState::Sealed,
                "Frame plan requires a sealed upload transaction");
    return impl_->framePlan;
}

auto UploadTransaction::CopyPlan() const noexcept -> const gpu_runtime::FrameUploadPlan& {
    return impl_->copyPlan;
}

auto UploadTransaction::CopyTargets() const noexcept -> std::span<const FrameQueueUpload> {
    return impl_->copyTargets;
}

auto UploadTransaction::MipCopies() const noexcept -> std::span<const MaterialMipCopy> {
    return impl_ ? std::span<const MaterialMipCopy>{impl_->overlapCopies}
                 : std::span<const MaterialMipCopy>{};
}

Manager::Manager(rhi::Device& device, gpu_runtime::Runtime& gpuRuntime,
                 rhi::BindGroupLayoutHandle environmentBindGroupLayout,
                 resource::MaterialTextureReader* materialTextureReader)
    : device_(&device), gpuRuntime_(&gpuRuntime), materialTextureReader_(materialTextureReader),
      environmentBindGroupLayout_(environmentBindGroupLayout) {}

Manager::~Manager() {
    Shutdown();
}

auto Manager::BeginUploadTransaction(std::optional<std::uint64_t> frameBudget,
                                     bool allowOversizeRow, bool queueBatches)
    -> Result<UploadTransaction> {
    if (!DeviceAvailable()) {
        return Result<UploadTransaction>::Err(
            ErrorCode::DeviceLost,
            "RenderResidency: device is not available for an upload transaction",
            duct::ErrorSubsystem::Rendering);
    }
    if (activeUploadTransactionIdentity_ != nullptr) {
        return Result<UploadTransaction>::Err(
            ErrorCode::InvalidData,
            "RenderResidency: only one upload transaction may be open at a time",
            duct::ErrorSubsystem::Rendering);
    }
    auto batch = gpuRuntime_->BeginUploadBatch("render_residency_frame_uploads");
    if (batch.IsErr()) {
        return Result<UploadTransaction>::Err(std::move(batch).TakeError());
    }
    auto impl = std::make_unique<UploadTransaction::Impl>(*this, std::move(batch).Unwrap());
    impl->frameBudget = frameBudget;
    impl->allowOversizeRow = allowOversizeRow;
    impl->queueBatches = queueBatches;
    activeUploadTransactionIdentity_ = impl.get();
    return Result<UploadTransaction>::Ok(UploadTransaction(std::move(impl)));
}

auto Manager::SubmitUploadTransaction(UploadTransaction& transaction)
    -> Result<gpu_runtime::UploadBatchCompletion> {
    if (!transaction.impl_ || transaction.impl_.get() != activeUploadTransactionIdentity_ ||
        transaction.impl_->owner != this ||
        transaction.impl_->state != UploadTransactionState::Open) {
        return Result<gpu_runtime::UploadBatchCompletion>::Err(
            ErrorCode::InvalidData,
            "RenderResidency: upload transaction is not open or belongs to another manager",
            duct::ErrorSubsystem::Rendering);
    }
    auto rollback = [&]() {
        AbandonGenerationIfDeviceLost();
        for (auto it = transaction.impl_->rollbackActions.rbegin();
             it != transaction.impl_->rollbackActions.rend(); ++it) {
            (*it)();
        }
        transaction.impl_->commitActions.clear();
        transaction.impl_->rollbackActions.clear();
        RecomputeMetrics();
    };

    auto submit = gpuRuntime_->SubmitUploadBatch(transaction.impl_->batch);
    if (submit.IsErr()) {
        transaction.impl_->state = UploadTransactionState::Failed;
        rollback();
        activeUploadTransactionIdentity_ = nullptr;
        return Result<gpu_runtime::UploadBatchCompletion>::Err(std::move(submit).TakeError());
    }
    auto consume = gpuRuntime_->ConsumeUploadBatch(transaction.impl_->batch);
    if (consume.IsErr()) {
        transaction.impl_->state = UploadTransactionState::Failed;
        rollback();
        activeUploadTransactionIdentity_ = nullptr;
        return Result<gpu_runtime::UploadBatchCompletion>::Err(std::move(consume).TakeError());
    }
    for (auto& action : transaction.impl_->commitActions) {
        action();
    }
    transaction.impl_->commitActions.clear();
    transaction.impl_->rollbackActions.clear();
    transaction.impl_->state = UploadTransactionState::Submitted;
    activeUploadTransactionIdentity_ = nullptr;
    RecomputeMetrics();
    return submit;
}

auto Manager::AbortUploadTransaction(UploadTransaction& transaction) -> Result<void> {
    const bool ownsWritable =
        transaction.impl_ && transaction.impl_.get() == activeUploadTransactionIdentity_;
    const bool sealed = transaction.GetState() == UploadTransactionState::Sealed;
    if (!transaction.impl_ || transaction.impl_->owner != this ||
        !((ownsWritable && transaction.GetState() == UploadTransactionState::Open) || sealed)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RenderResidency: upload transaction is not open or belongs to another manager",
            duct::ErrorSubsystem::Rendering);
    }
    auto abort = Result<void>::Ok();
    if (sealed) {
        gpuRuntime_->CancelFrameUploads(std::move(transaction.impl_->framePlan));
        gpuRuntime_->CancelFrameUploads(std::move(transaction.impl_->copyPlan));
    } else {
        abort = gpuRuntime_->AbortUploadBatch(transaction.impl_->batch);
    }
    AbandonGenerationIfDeviceLost();
    for (auto it = transaction.impl_->rollbackActions.rbegin();
         it != transaction.impl_->rollbackActions.rend(); ++it) {
        (*it)();
    }
    transaction.impl_->commitActions.clear();
    transaction.impl_->rollbackActions.clear();
    transaction.impl_->state = UploadTransactionState::Aborted;
    if (ownsWritable)
        activeUploadTransactionIdentity_ = nullptr;
    RecomputeMetrics();
    return abort;
}

auto Manager::MeasureUploadTransaction(const UploadTransaction& transaction) const
    -> Result<std::uint64_t> {
    DUCT_TRY(ValidateUploadTransaction(&transaction));
    return gpuRuntime_->MeasureUploadBatch(transaction.impl_->batch);
}

auto Manager::PrepareFrameUploadTransaction(UploadTransaction& transaction,
                                            bool firstSceneActivation)
    -> Result<gpu_runtime::FrameUploadPreparation> {
    DUCT_TRY(ValidateUploadTransaction(&transaction));
    const auto capacity = gpuRuntime_->StagingRingCapacityBytes();
    if (firstSceneActivation) {
        DUCT_TRY_ASSIGN(const auto footprint,
                        gpuRuntime_->MeasureUploadBatch(transaction.impl_->batch));
        if (footprint > capacity) {
            // The first complete scene cannot fit in one submission. This path is reached only
            // from scene activation before an RHI frame exists, never as a ring-busy retry.
            DUCT_TRY_ASSIGN(auto completion, SubmitUploadTransaction(transaction));
            (void)completion;
            return Result<gpu_runtime::FrameUploadPreparation>::Ok({});
        }
    }
    return gpuRuntime_->PrepareFrameUploads(transaction.impl_->batch, capacity);
}

auto Manager::SealFrameUploadTransaction(UploadTransaction& transaction,
                                         gpu_runtime::FrameUploadPreparation& preparation)
    -> Result<void> {
    DUCT_TRY(ValidateUploadTransaction(&transaction));
    if (preparation.status != gpu_runtime::FrameUploadStatus::Complete ||
        transaction.impl_->batch.GetState() != gpu_runtime::UploadBatchState::Prepared) {
        return Result<void>::Err(ErrorCode::OutOfMemory,
                                 "Scene upload transaction did not fit this frame",
                                 ErrorSubsystem::Rendering);
    }
    transaction.impl_->framePlan = std::move(preparation.plan);
    auto& job = *transaction.impl_;
    if (!job.copyTargets.empty() && !job.framePlan.Copies().empty()) {
        std::vector<std::uint8_t> copyMask;
        copyMask.reserve(job.framePlan.Copies().size());
        for (const auto& command : job.framePlan.Copies()) {
            const auto* buffer = std::get_if<rhi::BlockingBufferCopy>(&command);
            copyMask.push_back(std::ranges::any_of(job.copyTargets, [&](const auto& target) {
                if (target.acquirePending)
                    return false;
                return buffer ? buffer->dst == target.buffer
                              : std::get<rhi::BlockingBufferToTextureCopy>(command).dst ==
                                    target.image;
            }));
        }
        DUCT_TRY_ASSIGN(job.copyPlan, gpuRuntime_->SplitCopyQueueUploads(job.framePlan, copyMask));
    }
    transaction.impl_->state = UploadTransactionState::Sealed;
    activeUploadTransactionIdentity_ = nullptr;
    return Result<void>::Ok();
}

auto Manager::SubmitCopyUploads(UploadTransaction& transaction, rhi::QueuePoint point)
    -> Result<void> {
    auto& job = *transaction.impl_;
    DUCT_ASSERT(job.state == UploadTransactionState::Sealed &&
                    point.queue == rhi::GpuQueueClass::Copy,
                "Copy receipt belongs to the sealed transfer reservation");
    if (!job.copyPlan.Copies().empty())
        DUCT_TRY(gpuRuntime_->SubmitFrameUploads(std::move(job.copyPlan),
                                                 {.frontier = rhi::FrontierAt(point)}));
    for (auto& action : job.copyActions)
        action(point);
    job.copyActions.clear();
    return Result<void>::Ok();
}

auto Manager::SubmitFrameUploadTransaction(UploadTransaction& transaction,
                                           rhi::GpuRetirementToken token) -> Result<void> {
    if (transaction.GetState() != UploadTransactionState::Sealed ||
        transaction.impl_->owner != this) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Frame upload transaction is not sealed by this manager",
                                 ErrorSubsystem::Rendering);
    }
    auto& job = *transaction.impl_;
    if (!job.framePlan.Copies().empty())
        DUCT_TRY(gpuRuntime_->SubmitFrameUploads(std::move(job.framePlan), token));
    for (auto& action : job.submittedActions)
        action(token);
    job.submittedActions.clear();
    if (!job.commitActions.empty()) {
        for (auto& action : job.commitActions)
            action();
        job.commitActions.clear();
        RecomputeMetrics();
    }
    job.rollbackActions.clear();
    job.state = UploadTransactionState::Submitted;
    return Result<void>::Ok();
}

auto Manager::DeviceAvailable() const noexcept -> bool {
    return device_ != nullptr && gpuRuntime_ != nullptr && !deviceLost_ && !shutdown_;
}

void Manager::AbandonGenerationIfDeviceLost() noexcept {
    if (deviceLost_) {
        return;
    }
    if (device_ != nullptr && device_->IsDeviceLost()) {
        InvalidateForDeviceLost();
    }
}

auto Manager::ValidateUploadTransaction(const UploadTransaction* transaction) const
    -> Result<void> {
    if (transaction == nullptr) {
        if (activeUploadTransactionIdentity_ != nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "RenderResidency: residency requests must join the active upload transaction",
                duct::ErrorSubsystem::Rendering);
        }
        return Result<void>::Ok();
    }
    if (!transaction->impl_ || transaction->impl_.get() != activeUploadTransactionIdentity_ ||
        transaction->impl_->owner != this ||
        transaction->impl_->state != UploadTransactionState::Open) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RenderResidency: upload transaction is not open or belongs to another manager",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

void Manager::InvalidateForDeviceLost() noexcept {
    if (deviceLost_) {
        return;
    }
    deviceLost_ = true;
    ++metrics_.cumulative.deviceLostInvalidationCount;
    std::size_t abandonedRecordCount =
        meshes_.size() + textures_.size() + explicitTextures_.size() + materials_.size() +
        explicitMaterials_.size() + environments_.size() + reflectionProbes_.size() +
        irradianceVolumes_.size() + lightmaps_.size();
    if (inertEnvironmentCreated_) {
        ++abandonedRecordCount;
    }
    DUCT_LOG_ERROR(kLogCategory, "device lost: abandoning %zu residency records",
                   abandonedRecordCount);
    for (auto& [key, record] : meshes_) {
        (void)key;
        record.state = State::DeviceLost;
    }
    for (auto& [key, record] : textures_) {
        (void)key;
        record.state = State::DeviceLost;
    }
    for (auto& [key, record] : explicitTextures_) {
        (void)key;
        record.state = State::DeviceLost;
    }
    for (auto& [key, record] : materials_) {
        (void)key;
        record.state = State::DeviceLost;
    }
    for (auto& [key, record] : explicitMaterials_) {
        (void)key;
        record.state = State::DeviceLost;
    }
    for (auto& [key, record] : environments_) {
        (void)key;
        record.state = State::DeviceLost;
    }
    for (auto& [key, record] : reflectionProbes_)
        record.state = State::DeviceLost;
    for (auto& [key, record] : irradianceVolumes_)
        record.state = State::DeviceLost;
    AbandonLightmapsForDeviceLost();
    if (inertEnvironmentCreated_) {
        inertEnvironment_.state = State::DeviceLost;
    }
}

void Manager::Shutdown() noexcept {
    if (shutdown_) {
        return;
    }
    AbandonGenerationIfDeviceLost();
    pendingMeshes_.clear();
    for (auto& [key, job] : pendingTextures_) {
        (void)key;
        ClosePendingTextureRead(job);
    }
    pendingTextures_.clear();
    frameMeshes_.clear();
    for (auto& versions : frameTextures_)
        versions.clear();
    lastShutdownDestroyOrder_.clear();
    lastShutdownDestroyOrder_.push_back(DestroyKind::Environment);
    for (auto& [key, record] : environments_) {
        (void)key;
        DestroyEnvironmentRecord(record);
    }
    environments_.clear();
    for (auto& [key, record] : reflectionProbes_)
        DestroyReflectionProbeRecord(record);
    reflectionProbes_.clear();
    for (auto& [key, record] : irradianceVolumes_)
        DestroyIrradianceVolumeRecord(record);
    irradianceVolumes_.clear();
    if (inertEnvironmentCreated_) {
        DestroyEnvironmentRecord(inertEnvironment_);
        inertEnvironmentCreated_ = false;
    }

    lastShutdownDestroyOrder_.push_back(DestroyKind::Material);
    for (auto& [key, record] : materials_) {
        (void)key;
        DestroyMaterialRecord(record);
    }
    materials_.clear();
    for (auto& [key, record] : explicitMaterials_) {
        (void)key;
        DestroyMaterialRecord(record);
    }
    explicitMaterials_.clear();

    lastShutdownDestroyOrder_.push_back(DestroyKind::Mesh);
    for (auto& [key, record] : meshes_) {
        (void)key;
        DestroyMeshRecord(record);
    }
    meshes_.clear();

    lastShutdownDestroyOrder_.push_back(DestroyKind::Texture);
    for (auto& [key, record] : lightmaps_) {
        (void)key;
        DestroyLightmapRecord(record);
    }
    lightmaps_.clear();
    if (lightmapFallback_) {
        DestroyLightmapRecord(*lightmapFallback_);
        lightmapFallback_.reset();
    }
    for (auto& [key, record] : textures_) {
        (void)key;
        DestroyTextureRecord(record);
    }
    textures_.clear();
    for (auto& [key, record] : explicitTextures_) {
        (void)key;
        DestroyTextureRecord(record);
    }
    explicitTextures_.clear();

    RecomputeMetrics();
    shutdown_ = true;
}

void Manager::RecomputeMetrics() noexcept {
    metrics_.current = {};
    metrics_.appliedFrameIndex = frameIndex_;

    for (const auto& [key, record] : meshes_) {
        (void)key;
        if (record.state == State::Resident) {
            ++metrics_.current.meshCount;
            metrics_.current.meshBytes += record.residentByteSize;
        }
    }
    for (const auto& [key, record] : lightmaps_) {
        (void)key;
        if (record.state == State::Resident) {
            ++metrics_.current.textureCount;
            metrics_.current.textureBytes += record.bytes;
        }
    }
    for (const auto& [key, record] : textures_) {
        (void)key;
        if (record.state == State::Resident) {
            ++metrics_.current.textureCount;
            metrics_.current.textureBytes += record.residentByteSize;
        }
    }
    for (const auto& [key, record] : explicitTextures_) {
        (void)key;
        if (record.state == State::Resident) {
            ++metrics_.current.textureCount;
            metrics_.current.textureBytes += record.residentByteSize;
        }
    }
    for (const auto& [key, record] : materials_) {
        (void)key;
        if (record.state == State::Resident) {
            ++metrics_.current.materialCount;
            metrics_.current.materialBytes += record.residentByteSize;
        }
    }
    for (const auto& [key, record] : explicitMaterials_) {
        (void)key;
        if (record.state == State::Resident) {
            ++metrics_.current.materialCount;
            metrics_.current.materialBytes += record.residentByteSize;
        }
    }
    for (const auto& [key, record] : environments_) {
        (void)key;
        if (record.state == State::Resident) {
            ++metrics_.current.environmentCount;
            metrics_.current.environmentBytes += record.residentByteSize;
        }
    }
    for (const auto& [key, record] : reflectionProbes_) {
        if (record.state == State::Resident) {
            ++metrics_.current.environmentCount;
            metrics_.current.environmentBytes += record.residentByteSize;
        }
    }
    for (const auto& [key, record] : irradianceVolumes_)
        if (record.state == State::Resident) {
            ++metrics_.current.environmentCount;
            metrics_.current.environmentBytes += record.residentByteSize;
        }
    if (inertEnvironmentCreated_ && inertEnvironment_.state == State::Resident) {
        ++metrics_.current.environmentCount;
        metrics_.current.environmentBytes += inertEnvironment_.residentByteSize;
    }
    metrics_.current.residentBytes = metrics_.current.meshBytes + metrics_.current.textureBytes +
                                     metrics_.current.materialBytes +
                                     metrics_.current.environmentBytes;
    metrics_.current.uploadBytes = metrics_.current.residentBytes;
    CacheMaterialStreamingUsage();
}

auto Manager::Metrics() const noexcept -> const render::ResidencyMetrics& {
    return metrics_;
}

auto Manager::MaterialBindings() const noexcept -> render::MaterialBindingCounts {
    auto result = render::MaterialBindingCounts{
        .activeMaterialRows = metrics_.current.materialCount,
        .activeMaterialTextureSlots = indexedTextures_.size(),
        .activeBaseSamplerPairs = indexedSamplers_.size(),
    };
    if (!deviceLost_ && gpuRuntime_) {
        const auto [buffers, groups] = gpuRuntime_->CountNamedBindings(
            "render_residency_material_ubo", "render_residency_material_bind_group");
        result.livePerMaterialUbos = buffers;
        result.livePerMaterialBindGroups = groups;
    }
    return result;
}

auto Manager::ReleaseUnloadedResources(const resource::Registry& resources,
                                       const resource::AssetRegistry* assets) -> std::uint32_t {
    AbandonGenerationIfDeviceLost();
    if (!DeviceAvailable() || activeUploadTransactionIdentity_ != nullptr) {
        return 0;
    }
    if (resources.GetUnloadedCount() == observedUnloadedCount_ && !deferredUnloadedCleanup_) {
        return 0;
    }
    observedUnloadedCount_ = resources.GetUnloadedCount();
    deferredUnloadedCleanup_ = false;
    const auto hasReplacement = [&]<typename T>(core::AssetId asset, resource::Handle<T>) {
        if (!assets || asset.IsNull())
            return false;
        if constexpr (std::is_same_v<T, resource::MeshResource>) {
            const auto artifact = assets->GetRegisteredArtifact(asset);
            if (artifact.IsOk() && !artifact.Unwrap().IsNull() &&
                resources.FindLoaded<T>(resource::MeshArtifactKey(artifact.Unwrap())).IsOk())
                return true;
        }
        const auto path = assets->GetPath(asset);
        return path.IsOk() && resources.FindLoaded<T>(path.Unwrap()).IsOk();
    };

    std::vector<TextureHandle> unloadedTextures;
    for (const auto& [key, record] : textures_) {
        const bool valid = record.fileSource.IsNull() ? resources.IsValid(record.resourceHandle)
                                                      : resources.IsValid(record.fileSource);
        if (!valid) {
            auto& versions =
                frameTextures_[key.policy.colorSpace == resource::MaterialColorSpace::SRGB];
            const auto published = versions.find(record.frameAsset);
            if (published != versions.end() && published->second == key) {
                if (record.lastUseFrame == frameIndex_ && assets &&
                    resource::FindMaterialTexture(resources, *assets, record.frameAsset).IsOk()) {
                    deferredUnloadedCleanup_ = true;
                    continue;
                }
                versions.erase(published);
            }
            if (auto pending = pendingTextures_.find(key); pending != pendingTextures_.end()) {
                ClosePendingTextureRead(pending->second);
                pendingTextures_.erase(pending);
            }
            unloadedTextures.push_back(record.handle);
        }
    }
    const auto usesUnloadedTexture = [&](TextureHandle handle) {
        return std::find(unloadedTextures.begin(), unloadedTextures.end(), handle) !=
               unloadedTextures.end();
    };

    std::uint32_t released = 0;
    const auto eraseMatching = [&](auto& map, auto&& shouldRelease, auto destroy) {
        for (auto it = map.begin(); it != map.end();) {
            if (!shouldRelease(it->second)) {
                ++it;
                continue;
            }
            (this->*destroy)(it->second);
            it = map.erase(it);
            ++metrics_.cumulative.unloadedResourceReleases;
            ++released;
        }
    };
    eraseMatching(
        materials_,
        [&](const MaterialRecord& record) {
            return !resources.IsValid(record.resourceHandle) ||
                   usesUnloadedTexture(record.albedoTexture) ||
                   usesUnloadedTexture(record.normalTexture) ||
                   usesUnloadedTexture(record.metallicRoughnessTexture) ||
                   usesUnloadedTexture(record.emissiveTexture) ||
                   usesUnloadedTexture(record.occlusionTexture);
        },
        &Manager::DestroyMaterialRecord);
    eraseMatching(
        meshes_,
        [&](const MeshRecord& record) {
            if (resources.IsValid(record.resourceHandle))
                return false;
            if (record.rayBuildMesh.use_count() > 1) {
                deferredUnloadedCleanup_ = true;
                return false;
            }
            const auto published = frameMeshes_.find(record.frameAsset);
            if (published != frameMeshes_.end() && published->second == record.resourceHandle) {
                if (record.lastUseFrame == frameIndex_ &&
                    hasReplacement(record.frameAsset, record.resourceHandle)) {
                    deferredUnloadedCleanup_ = true;
                    return false;
                }
                frameMeshes_.erase(published);
            }
            pendingMeshes_.erase(record.resourceHandle);
            return true;
        },
        &Manager::DestroyMeshRecord);
    for (auto it = lightmaps_.begin(); it != lightmaps_.end();) {
        if (resources.IsValid(it->first)) {
            ++it;
            continue;
        }
        DestroyLightmapRecord(it->second);
        it = lightmaps_.erase(it);
        ++metrics_.cumulative.unloadedResourceReleases;
        ++released;
    }
    eraseMatching(
        textures_, [&](const TextureRecord& record) { return usesUnloadedTexture(record.handle); },
        &Manager::DestroyTextureRecord);
    eraseMatching(
        reflectionProbes_,
        [&](const ReflectionProbeRecord& record) {
            return !resources.IsValid(record.resourceHandle);
        },
        &Manager::DestroyReflectionProbeRecord);
    eraseMatching(
        irradianceVolumes_,
        [&](const IrradianceVolumeRecord& record) {
            return std::ranges::any_of(record.resourceHandles,
                                       [&](auto handle) { return !resources.IsValid(handle); });
        },
        &Manager::DestroyIrradianceVolumeRecord);
    if (released > 0) {
        RecomputeMetrics();
        DUCT_LOG_INFO(kLogCategory, "Released %u residency record(s) for unloaded CPU resources",
                      released);
    }
    return released;
}

auto Manager::ApplyMemoryPressure(const rhi::GpuMemoryBudgetSnapshot& snapshot,
                                  std::uint64_t frameIndex) -> Result<EvictionOutcome> {
    auto pressure = rhi::GpuMemoryPressureLevel::Normal;
    for (const auto& heap : snapshot.heaps) {
        if (heap.domain == rhi::GpuMemoryDomain::DeviceLocal && heap.budgetSupported &&
            heap.budgetBytes != 0) {
            pressure = rhi::MaxPressure(
                pressure, rhi::EvaluateGpuMemoryPressure(heap.usageBytes, heap.budgetBytes));
        }
    }
    return ApplyMemoryPressure(pressure, frameIndex);
}

auto Manager::ApplyMemoryPressure(rhi::GpuMemoryPressureLevel pressure, std::uint64_t frameIndex)
    -> Result<EvictionOutcome> {
    EvictionOutcome outcome;
    AbandonGenerationIfDeviceLost();
    if (!DeviceAvailable()) {
        return Result<EvictionOutcome>::Ok(outcome);
    }
    if (frameIndex > frameIndex_) {
        frameIndex_ = frameIndex;
        metrics_.appliedFrameIndex = frameIndex_;
    }

    std::uint32_t remaining = EvictionBatchLimit(pressure);
    if (remaining == 0 || activeUploadTransactionIdentity_ != nullptr ||
        gpuRuntime_->HasRecordingIndexedReaders()) {
        return Result<EvictionOutcome>::Ok(outcome);
    }

    std::optional<rhi::GpuRetirementToken> frontier;
    auto evictOldest = [&](auto& map, auto retire, auto&& additionallyEligible) -> Result<void> {
        if (remaining == 0)
            return Result<void>::Ok();
        std::vector<typename std::decay_t<decltype(map)>::iterator> candidates;
        for (auto it = map.begin(); it != map.end(); ++it) {
            const auto& record = it->second;
            if (EvictionEligible(record.state, record.lastUseFrame, frameIndex_) &&
                additionallyEligible(record)) {
                candidates.push_back(it);
            }
        }
        std::sort(candidates.begin(), candidates.end(), [](const auto& lhs, const auto& rhs) {
            return lhs->second.lastUseFrame < rhs->second.lastUseFrame;
        });
        for (auto it : candidates) {
            if (remaining == 0 || !DeviceAvailable()) {
                break;
            }
            if (!frontier) {
                frontier.emplace(device_->LastSubmittedRetirementToken());
            }
            if (!frontier->IsValid()) {
                remaining = 0;
                break;
            }
            DUCT_TRY((this->*retire)(it->second, *frontier));
            outcome.evictedBytes += it->second.residentByteSize;
            metrics_.cumulative.evictedBytes += it->second.residentByteSize;
            ++metrics_.cumulative.evictionsPerformed;
            ++outcome.evictionsPerformed;
            --remaining;
            map.erase(it);
            RecomputeMetrics();
        }
        return Result<void>::Ok();
    };

    // Textures are evicted last, matching the Shutdown dependency chain: materials release their
    // texture references first, environments release shared BRDF LUT references, and the texture
    // phase judges eligibility against the materials and environments that survive this tick.
    // Explicit policy-keyed texture entries (the fallback textures in current product paths) and
    // the inert environment live outside these cache maps and are hard-pinned.
    DUCT_TRY(evictOldest(materials_, &Manager::RetireMaterialRecord,
                         [](const MaterialRecord&) { return true; }));
    DUCT_TRY(evictOldest(explicitMaterials_, &Manager::RetireMaterialRecord,
                         [](const MaterialRecord&) { return true; }));
    DUCT_TRY(evictOldest(environments_, &Manager::RetireEnvironmentRecord,
                         [](const EnvironmentRecord& record) { return !record.inert; }));
    DUCT_TRY(evictOldest(irradianceVolumes_, &Manager::RetireIrradianceVolumeRecord,
                         [](const auto&) { return true; }));
    DUCT_TRY(evictOldest(reflectionProbes_, &Manager::RetireReflectionProbeRecord,
                         [](const ReflectionProbeRecord&) { return true; }));
    DUCT_TRY(evictOldest(meshes_, &Manager::RetireMeshRecord, [](const MeshRecord& record) {
        return record.rayBuildMesh.use_count() <= 1;
    }));

    std::vector<TextureHandle> referencedTextures;
    auto collectReferencedTextures = [&referencedTextures](const MaterialRecord& record) {
        referencedTextures.push_back(record.albedoTexture);
        referencedTextures.push_back(record.normalTexture);
        referencedTextures.push_back(record.metallicRoughnessTexture);
        referencedTextures.push_back(record.emissiveTexture);
        referencedTextures.push_back(record.occlusionTexture);
    };
    for (const auto& [key, record] : materials_) {
        (void)key;
        collectReferencedTextures(record);
    }
    for (const auto& [key, record] : explicitMaterials_) {
        (void)key;
        collectReferencedTextures(record);
    }

    std::vector<rhi::TextureHandle> sharedBrdfLuts;
    for (const auto& [key, record] : environments_) {
        (void)key;
        if (record.brdfLut.texture.IsValid()) {
            sharedBrdfLuts.push_back(record.brdfLut.texture);
        }
    }
    if (inertEnvironmentCreated_ && inertEnvironment_.brdfLut.texture.IsValid()) {
        sharedBrdfLuts.push_back(inertEnvironment_.brdfLut.texture);
    }

    DUCT_TRY(
        evictOldest(textures_, &Manager::RetireTextureRecord, [&](const TextureRecord& record) {
            if (record.sourceLayout) {
                const auto& source = *record.sourceLayout;
                const auto& last = source.levels.back();
                if ((std::max)(source.width, source.height) > 128 &&
                    (std::max)(last.width, last.height) <= 128)
                    return false; // The file lease pins its tail; pressure adapts quality
                                  // separately.
            }
            if (std::find(referencedTextures.begin(), referencedTextures.end(), record.handle) !=
                referencedTextures.end()) {
                return false;
            }
            return std::find(sharedBrdfLuts.begin(), sharedBrdfLuts.end(), record.texture) ==
                   sharedBrdfLuts.end();
        }));

    if (outcome.evictionsPerformed > 0) {
        DUCT_LOG_INFO(kLogCategory,
                      "render residency evicted %u records (%llu bytes) under memory pressure at "
                      "frame %llu",
                      outcome.evictionsPerformed,
                      static_cast<unsigned long long>(outcome.evictedBytes),
                      static_cast<unsigned long long>(frameIndex_));
    }
    return Result<EvictionOutcome>::Ok(outcome);
}

auto Manager::LastShutdownDestroyOrder() const noexcept -> const std::vector<DestroyKind>& {
    return lastShutdownDestroyOrder_;
}

} // namespace duct::render_residency
