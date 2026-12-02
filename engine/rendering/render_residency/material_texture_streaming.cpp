#include "engine/rendering/render_residency/material_texture_streaming.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/rendering/gpu_runtime/gpu_runtime_retirement.h"
#include "engine/rendering/render_residency/render_residency_internal.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <tuple>

namespace duct::render_residency {

auto ProjectMaterialBounds(const MaterialTextureView& view, const math::AABB& worldBounds)
    -> MaterialTextureProjection {
    const auto& clip = view.clipFromWorld;
    double minimumW = std::numeric_limits<double>::infinity();
    double maximumX = 0, maximumY = 0, minimumX = minimumW, minimumY = minimumW;
    std::array<double, 3> derivativeX{}, derivativeY{};
    for (unsigned corner = 0; corner < 8; ++corner) {
        const auto point =
            clip * math::float4{corner & 1 ? worldBounds.max.x : worldBounds.min.x,
                                corner & 2 ? worldBounds.max.y : worldBounds.min.y,
                                corner & 4 ? worldBounds.max.z : worldBounds.min.z, 1};
        if (!(point.w > 0) || !(point.z > 0))
            return {std::numeric_limits<double>::infinity(), 1};
        minimumW = (std::min)(minimumW, double(point.w));
        const auto x = double(point.x) / point.w;
        const auto y = double(point.y) / point.w;
        minimumX = (std::min)(minimumX, x);
        maximumX = corner == 0 ? x : (std::max)(maximumX, x);
        minimumY = (std::min)(minimumY, y);
        maximumY = corner == 0 ? y : (std::max)(maximumY, y);
        for (unsigned axis = 0; axis < 3; ++axis) {
            // The quotient-rule numerator is affine, so its absolute maximum is at a corner.
            derivativeX[axis] =
                (std::max)(derivativeX[axis], std::abs(double(clip.m[axis][0]) * point.w -
                                                       double(clip.m[axis][3]) * point.x));
            derivativeY[axis] =
                (std::max)(derivativeY[axis], std::abs(double(clip.m[axis][1]) * point.w -
                                                       double(clip.m[axis][3]) * point.y));
        }
    }
    double square = 0;
    for (unsigned axis = 0; axis < 3; ++axis) {
        const auto x = derivativeX[axis] * view.extent.width * .5 / (minimumW * minimumW);
        const auto y = derivativeY[axis] * view.extent.height * .5 / (minimumW * minimumW);
        square += x * x + y * y;
    }
    const auto span = [](double lo, double hi) {
        return (std::max)(0., (std::min)(hi, 1.) - (std::max)(lo, -1.)) * .5;
    };
    return {std::sqrt(square), span(minimumX, maximumX) * span(minimumY, maximumY)};
}

auto MaterialWorldStretch(const math::float4x4& m) -> std::optional<double> {
    const auto a = [&](unsigned col, unsigned row) { return double(m.m[col][row]); };
    const auto det = a(0, 0) * (a(1, 1) * a(2, 2) - a(1, 2) * a(2, 1)) +
                     a(1, 0) * (a(0, 2) * a(2, 1) - a(0, 1) * a(2, 2)) +
                     a(2, 0) * (a(0, 1) * a(1, 2) - a(0, 2) * a(1, 1));
    if (!std::isfinite(det) || det == 0)
        return std::nullopt;
    double one = 0, infinity = 0;
    for (unsigned col = 0; col < 3; ++col) {
        double column = 0, row = 0;
        for (unsigned i = 0; i < 3; ++i) {
            column += std::abs(a(col, i));
            row += std::abs(a(i, col));
        }
        one = (std::max)(one, column);
        infinity = (std::max)(infinity, row);
    }
    return std::sqrt(one * infinity);
}

auto EstimateMaterialMip(const MaterialTextureProjection& projection, std::optional<double> stretch,
                         std::optional<double> metresPerUv,
                         const resource::TextureSampling& sampling, std::uint32_t width,
                         std::uint32_t height) -> double {
    using Filter = resource::TextureMinFilter;
    if (!stretch || !metresPerUv || sampling.sampler.minFilter == Filter::Nearest ||
        sampling.sampler.minFilter == Filter::Linear)
        return -1;
    const auto& transform = sampling.transform;
    double inverseMinSingular;
    if (transform.rotation == 0 && transform.scale.x == 1 && transform.scale.y == 1) {
        const auto shorter = (std::min)(width, height);
        if (shorter == 0)
            return -1;
        inverseMinSingular = 1.0 / shorter;
    } else {
        const auto c = std::cos(double(transform.rotation)),
                   s = std::sin(double(transform.rotation));
        const auto a = c * transform.scale.x * width, b = -s * transform.scale.y * width;
        const auto d = s * transform.scale.x * height, e = c * transform.scale.y * height;
        const auto determinant = std::abs(a * e - b * d);
        if (!(determinant > 0))
            return -1;
        const auto x = a * a + d * d, y = b * b + e * e, z = a * b + d * e;
        const auto largest = std::sqrt((x + y + std::hypot(x - y, 2 * z)) * .5);
        // Product of both singular values is |det T|, avoiding cancellation in sigma_min.
        inverseMinSingular = largest / determinant;
    }
    const auto q = projection.pixelsPerMetre * *stretch * *metresPerUv * inverseMinSingular;
    return std::isfinite(q) ? -std::log2((std::max)(q, 1e-12)) - .5 : -1;
}

void MaterialMipDemand::Merge(TextureDemandClass incoming, double level, double area) noexcept {
    if (incoming == TextureDemandClass::None)
        return;
    if (priority == TextureDemandClass::None || level < mip) {
        mip = level;
        priority = incoming;
        coverage = area;
    } else if (level == mip) {
        priority = (std::max)(priority, incoming);
        coverage = (std::max)(coverage, area);
    }
}

void MaterialMipHistory::Observe(MaterialMipDemand demand, std::uint32_t activeBase) noexcept {
    constexpr std::uint8_t finerFrames = 3, coarserFrames = 60;
    finer = demand.priority != TextureDemandClass::None && demand.mip < activeBase - .25
                ? (std::min)(std::uint8_t(finer + 1), finerFrames)
                : 0;
    coarser = demand.priority == TextureDemandClass::None || demand.mip >= activeBase + 1.5
                  ? (std::min)(std::uint8_t(coarser + 1), coarserFrames)
                  : 0;
}

auto MaterialMipHistory::Target(MaterialMipDemand demand, std::uint32_t activeBase,
                                std::uint32_t tailBase) const noexcept -> std::uint32_t {
    const auto wanted =
        demand.priority == TextureDemandClass::None
            ? tailBase
            : static_cast<std::uint32_t>(std::clamp(std::floor(demand.mip), 0., double(tailBase)));
    if ((wanted < activeBase && finer == 3) || (wanted > activeBase && coarser == 60))
        return wanted;
    return activeBase;
}

namespace {

constexpr rhi::TextureUsage kStreamingUsage =
    rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst | rhi::TextureUsage::TransferSrc;
constexpr log::Category kLog{"MaterialMipStreaming"};

auto IsCurrentSource(const TextureRecord& record, const resource::Registry& resources,
                     const resource::AssetRegistry& assets) -> bool {
    const auto source = resources.Get(record.fileSource);
    if (source.IsErr())
        return false;
    const auto current = assets.GetRegisteredArtifact(record.frameAsset);
    return current.IsOk() && current.Unwrap() == source.Unwrap().get().Artifact();
}

} // namespace

void Manager::OfferMaterialMip(const TextureRecord& record, TextureDemandClass priority, double mip,
                               double coverage) {
    auto* observation = record.materialMipObservation;
    if (priority == TextureDemandClass::None || observation == nullptr)
        return;
    if (observation->frame != frameIndex_)
        *observation = {.demand = {}, .frame = frameIndex_};
    observation->demand.Merge(priority, mip, coverage);
}

void Manager::ResetMaterialMipObservation() noexcept {
    for (auto& [record, stream] : materialMipStreams_) {
        stream.history = {};
        stream.waitingSince = 0;
    }
}

auto Manager::CancelMipCandidate(TextureRecord& record, MaterialMipStream& stream) -> Result<void> {
    if (!stream.candidate)
        return Result<void>::Ok();
    const auto& candidate = *stream.candidate;
    if (!device_->IsDeviceLost()) {
        if (candidate.recording)
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Cannot cancel a mip image referenced by an unsettled recording",
                ErrorSubsystem::Rendering);
        auto token = candidate.submitted;
        if (!token.IsValid()) {
            DUCT_TRY_ASSIGN(token, gpu_runtime::UnusedResourceRetirementToken(
                                       *device_, "unused_mip_candidate"));
        }
        DUCT_TRY(gpuRuntime_->RetireTexture(candidate.image, token));
        if (!candidate.submitted.IsValid())
            gpuRuntime_->CollectRetired();
        retiringMipImages_.push_back(
            {candidate.image, candidate.allocationBytes, true,
             streamingBudget_.available &&
                 streamingBudget_.pressure >= rhi::GpuMemoryPressureLevel::Critical});
    }
    if (candidate.file)
        materialTextureReader_->Close(candidate.file);
    record.streamingMipRange.requestedBaseMip = record.streamingMipRange.residentBaseMip;
    record.streamingMipRange.requestedMipCount = record.streamingMipRange.residentMipCount;
    for (auto& readiness : record.mipReadiness)
        readiness.requested = readiness.resident;
    stream.candidate.reset();
    return Result<void>::Ok();
}

void Manager::DestroyMaterialMipStream(TextureRecord& record) noexcept {
    auto found = materialMipStreams_.find(&record);
    if (found == materialMipStreams_.end())
        return;
    auto& stream = found->second;
    auto cancelled = CancelMipCandidate(record, stream);
    if (cancelled.IsErr() && !device_->IsDeviceLost())
        Fatal("MaterialMipStreaming", std::move(cancelled).TakeError());
    if (stream.tail != record.texture && !device_->IsDeviceLost()) {
        auto retire =
            gpuRuntime_->RetireTexture(stream.tail, device_->LastSubmittedRetirementToken());
        if (retire.IsErr())
            Fatal("MaterialMipStreaming", std::move(retire).TakeError());
    }
    record.materialMipObservation = nullptr;
    materialMipStreams_.erase(found);
}

auto Manager::PublishMaterialMips(const resource::Registry& resources,
                                  const resource::AssetRegistry& assets) -> Result<void> {
    bool changed = false;
    for (auto& [record, stream] : materialMipStreams_) {
        if (!stream.returnToTail && (!stream.candidate || !stream.candidate->ready))
            continue;
        if (!IsCurrentSource(*record, resources, assets)) {
            if (stream.candidate) {
                DUCT_TRY(CancelMipCandidate(*record, stream));
                ++metrics_.materialStreaming.discardedGenerationCount;
            }
            stream.returnToTail = false;
            continue;
        }
        if (!streamingBudget_.available ||
            (!stream.returnToTail &&
             streamingBudget_.pressure != rhi::GpuMemoryPressureLevel::Normal))
            continue;
        DUCT_TRY(PublishMaterialMip(*record, stream, stream.returnToTail));
        changed = true;
    }
    if (changed) {
        RecomputeMetrics();
        CacheMaterialStreamingUsage();
    }
    return Result<void>::Ok();
}

auto Manager::PublishMaterialMip(TextureRecord& record, MaterialMipStream& stream, bool useTail)
    -> Result<void> {
    auto& range = record.streamingMipRange;
    const auto next = useTail ? stream.tail : stream.candidate->image;
    const auto base = useTail ? stream.tailBase : stream.candidate->target;
    const auto old = record.texture;
    const auto previousBase = range.residentBaseMip;
    DUCT_TRY(UpdateIndexedTexture(record.handle, next));
    record.texture = next;
    const auto& layout = *record.sourceLayout;
    const auto& top = layout.levels[base];
    record.width = top.width;
    record.height = top.height;
    record.mipLevels = layout.mipCount - base;
    record.residentByteSize = static_cast<std::size_t>(layout.fileBytes - top.fileOffset) +
                              (next == stream.tail ? 0 : stream.tailBytes);
    range = {base, record.mipLevels, base, record.mipLevels, range.capacityLimited};
    for (std::uint32_t level = 0; level < layout.mipCount; ++level)
        record.mipReadiness[level] = {.requested = level >= base, .resident = level >= base};
    if (old != stream.tail) {
        // The graphics frontier includes the texture's last overlap-copy source use.
        DUCT_TRY(gpuRuntime_->RetireTexture(old, device_->LastSubmittedRetirementToken()));
        retiringMipImages_.push_back(
            {old, stream.activeAllocationBytes, false, stream.pressureReturn});
    }
    stream.activeAllocationBytes = useTail ? 0 : stream.candidate->allocationBytes;
    auto& diagnostics = metrics_.materialStreaming;
    diagnostics.upgradeCount += base < previousBase;
    diagnostics.downgradeCount += base > previousBase;
    stream.candidate.reset();
    stream.returnToTail = false;
    stream.pressureReturn = false;
    stream.history = {};
    stream.waitingSince = 0;
    return Result<void>::Ok();
}

void Manager::CollectMaterialMipReleases() {
    if (retiringMipImages_.empty())
        return;
    gpuRuntime_->CollectRetired();
    std::erase_if(retiringMipImages_, [&](const auto& image) {
        if (!device_->IsTextureReleased(image.handle))
            return false;
        metrics_.materialStreaming.releasedAllocationEstimate += image.bytes;
        if (image.relievesPressure)
            confirmedReliefBytes_ += image.bytes;
        return true;
    });
}

void Manager::CacheMaterialStreamingUsage() noexcept {
    auto& m = metrics_.materialStreaming;
    m.streamCount = m.tailOnlyCount = m.partialCount = m.fullCount = 0;
    m.upgradeInFlight = m.downgradePending = m.capacityLimitedCount = 0;
    m.activePayloadBytes = m.pinnedTailBytes = m.targetPayloadBytes = 0;
    m.candidateAllocationEstimate = m.retiringAllocationEstimate = 0;
    m.scheduledReliefBytes = 0;
    m.confirmedReliefBytes = confirmedReliefBytes_;
    if (materialTextureReader_) {
        const auto io = materialTextureReader_->Metrics();
        m.ioReservedBytes = io.reservedBytes;
        m.diskBytesRead = io.bytesRead;
    }
    for (const auto& [record, stream] : materialMipStreams_) {
        ++m.streamCount;
        const auto& range = record->streamingMipRange;
        m.tailOnlyCount += range.residentBaseMip == stream.tailBase;
        m.fullCount += range.residentBaseMip == 0;
        m.partialCount += range.residentBaseMip > 0 && range.residentBaseMip < stream.tailBase;
        m.capacityLimitedCount += range.capacityLimited;
        m.pinnedTailBytes += record->texture == stream.tail ? 0 : stream.tailBytes;
        const auto& layout = *record->sourceLayout;
        m.activePayloadBytes += layout.fileBytes - layout.levels[range.residentBaseMip].fileOffset;
        m.targetPayloadBytes += layout.fileBytes - layout.levels[range.requestedBaseMip].fileOffset;
        if (stream.candidate) {
            m.candidateAllocationEstimate += stream.candidate->allocationBytes;
            m.upgradeInFlight += stream.candidate->target < range.residentBaseMip;
        }
        m.downgradePending +=
            stream.returnToTail ||
            (stream.candidate && stream.candidate->target > range.residentBaseMip);
    }
    for (const auto& image : retiringMipImages_) {
        m.retiringAllocationEstimate += image.bytes;
        if (image.relievesPressure)
            m.scheduledReliefBytes += image.bytes;
    }
}

auto Manager::ApplyMemoryPressure(const gpu_runtime::LocalVramBudget& budget,
                                  std::uint64_t frameIndex) -> Result<EvictionOutcome> {
    using Level = rhi::GpuMemoryPressureLevel;
    using Wait = render::MaterialStreamingWait;
    auto& m = metrics_.materialStreaming;
    const bool freshBudget = budget.revision != streamingBudget_.revision;
    if (freshBudget) {
        confirmedReliefBytes_ = 0;
        if (budget.available && budget.pressure == Level::Normal)
            normalBudgetRevisions_ =
                std::min(std::uint8_t{2}, std::uint8_t(normalBudgetRevisions_ + 1));
    }
    if (!budget.available || budget.pressure != Level::Normal)
        normalBudgetRevisions_ = 0;
    streamingBudget_ = budget;
    m.budgetRevision = budget.revision;
    m.pressure = budget.pressure;
    m.budgetAvailable = budget.available;
    m.candidateCapBytes = kMaterialMipCandidateBudget;
    m.waiting = !budget.available                  ? Wait::BudgetUnavailable
                : budget.pressure == Level::Normal ? Wait::None
                                                   : Wait::Pressure;
    if (!DeviceAvailable())
        return Result<EvictionOutcome>::Ok({});
    CollectMaterialMipReleases();
    m.headroomBytes = gpuRuntime_->RemainingTransientGrowth(budget.revision).value_or(0);
    if (freshBudget && normalBudgetRevisions_ == 2)
        for (auto& [record, stream] : materialMipStreams_)
            stream.pressureFloorBase = 0;

    // Advance the age clock even when no whole-record eviction is admitted.
    DUCT_TRY(ApplyMemoryPressure(Level::Normal, frameIndex).Map([](auto) {}));
    if (!budget.available || budget.pressure == Level::Normal) {
        CacheMaterialStreamingUsage();
        return Result<EvictionOutcome>::Ok({});
    }

    const bool emergency = budget.pressure >= Level::Critical;
    const auto warning = static_cast<std::uint64_t>(static_cast<double>(budget.budgetBytes) *
                                                    rhi::GpuMemoryBudgetThresholds{}.warningRatio);
    const auto targetUsage = warning == 0 ? 0 : warning - 1;
    const auto required = budget.usageBytes - std::min(budget.usageBytes, targetUsage);
    std::vector<std::pair<TextureRecord*, MaterialMipStream*>> eligible;
    for (auto& [record, stream] : materialMipStreams_) {
        if (emergency)
            DUCT_TRY(CancelMipCandidate(*record, stream));
        stream.history = {};
        if (record->texture != stream.tail)
            eligible.emplace_back(record, &stream);
    }
    std::uint64_t relief = confirmedReliefBytes_;
    for (const auto& image : retiringMipImages_)
        if (image.relievesPressure)
            relief += image.bytes;
    std::ranges::sort(eligible, [](const auto& a, const auto& b) {
        if (a.second->observation.frame != b.second->observation.frame)
            return a.second->observation.frame < b.second->observation.frame;
        if (a.second->observation.demand.coverage != b.second->observation.demand.coverage)
            return a.second->observation.demand.coverage < b.second->observation.demand.coverage;
        if (a.second->activeAllocationBytes != b.second->activeAllocationBytes)
            return a.second->activeAllocationBytes > b.second->activeAllocationBytes;
        return a.first->handle.index < b.first->handle.index;
    });
    std::size_t downgraded = 0;
    for (const auto& [record, stream] : eligible) {
        if (relief >= required || downgraded == (emergency ? 4U : 1U))
            break;
        DUCT_TRY(CancelMipCandidate(*record, *stream));
        stream->pressureReturn = true;
        stream->pressureFloorBase = stream->tailBase;
        relief += stream->activeAllocationBytes;
        DUCT_TRY(PublishMaterialMip(*record, *stream, true));
        ++downgraded;
    }
    if (downgraded)
        RecomputeMetrics();
    CacheMaterialStreamingUsage();
    if (relief < required && downgraded == eligible.size())
        return ApplyMemoryPressure(budget.pressure, frameIndex);
    return Result<EvictionOutcome>::Ok({});
}

auto Manager::AdvanceMipCandidate(TextureRecord& record, MaterialMipStream& stream,
                                  UploadTransaction& transaction,
                                  const resource::MaterialTextureSource& source) -> Result<void> {
    auto& candidate = stream.candidate.value();
    if (candidate.recording)
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Mip image already has an unsettled recording",
                                 ErrorSubsystem::Rendering);
    auto& frame = *transaction.impl_;
    const auto& layout = *record.sourceLayout;
    const auto active = record.streamingMipRange.residentBaseMip;
    const bool useCopy = !candidate.graphicsOwned &&
                         (candidate.hostMip < active || candidate.acquirePending) &&
                         frame.CanStreamImagesOnCopy(*device_);
    auto host = candidate.hostCursor;
    std::uint64_t hostFootprint = 0;
    const auto overlapBefore = frame.overlapBytes;
    if (candidate.hostMip < active) {
        if (!candidate.file) {
            DUCT_TRY_ASSIGN(const auto file,
                            materialTextureReader_->TryOpen(record.fileSource, source.File()));
            candidate.file = file.value_or(0);
        }
        if (candidate.file) {
            DUCT_TRY_ASSIGN(const auto* opened, materialTextureReader_->PollLayout(candidate.file));
            if (opened) {
                if (opened->fileBytes != layout.fileBytes || opened->format != layout.format ||
                    opened->width != layout.width || opened->height != layout.height ||
                    opened->mipCount != layout.mipCount)
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Published DTEX changed during mip streaming",
                                             ErrorSubsystem::Resource);
                const auto& mip = layout.levels[candidate.hostMip];
                if (!candidate.bandRows) {
                    const auto rows = static_cast<std::uint32_t>(
                        (std::min)(std::uint64_t{mip.blockRows - candidate.hostRow},
                                   (std::max)(std::uint64_t{1}, std::uint64_t{2U * 1024 * 1024} /
                                                                    mip.tightRowBytes)));
                    DUCT_TRY_ASSIGN(
                        const auto admitted,
                        materialTextureReader_->TryRead(
                            candidate.file, {candidate.hostMip, candidate.hostRow, rows}));
                    if (admitted)
                        candidate.bandRows = rows;
                } else {
                    DUCT_TRY_ASSIGN(const auto band,
                                    materialTextureReader_->PollBand(candidate.file));
                    if (!band.empty()) {
                        const auto blockHeight = record.compression.blockLayout.blockHeight;
                        const auto y = candidate.hostRow * blockHeight;
                        const std::array<gpu_runtime::UploadSource, 1> copies{
                            gpu_runtime::TextureUploadRequest{
                                .dst = candidate.image,
                                .mipLevel = candidate.hostMip - candidate.target,
                                .offsetY = y,
                                .width = mip.width,
                                .height =
                                    (std::min)(mip.height - y, candidate.bandRows * blockHeight),
                                .rowPitch = mip.tightRowBytes,
                                .format = record.format,
                                .data = band}};
                        DUCT_TRY_ASSIGN(const auto before,
                                        gpuRuntime_->MeasureUploadBatch(frame.batch));
                        DUCT_TRY_ASSIGN(host,
                                        gpuRuntime_->QueueUploadPrefix(frame.batch, copies, host,
                                                                       *frame.frameBudget, false));
                        DUCT_TRY_ASSIGN(const auto after,
                                        gpuRuntime_->MeasureUploadBatch(frame.batch));
                        hostFootprint = after - before;
                    }
                }
            }
        }
    }

    const bool hostProgress = host.complete || host.offset != candidate.hostCursor.offset;
    const bool finishedHost =
        host.complete && candidate.hostMip + 1 == active &&
        candidate.hostRow + candidate.bandRows == layout.levels[candidate.hostMip].blockRows;
    const auto commitHost = [this, &candidate, &layout, host, active, hostFootprint] {
        metrics_.materialStreaming.ringFootprintBytes += hostFootprint;
        candidate.hostCursor = host;
        if (host.complete) {
            materialTextureReader_->ReleaseBand(candidate.file);
            candidate.hostRow += std::exchange(candidate.bandRows, 0);
            if (candidate.hostRow == layout.levels[candidate.hostMip].blockRows) {
                ++candidate.hostMip;
                candidate.hostRow = 0;
            }
            candidate.hostCursor = {};
            if (candidate.hostMip == active)
                materialTextureReader_->Close(std::exchange(candidate.file, 0));
        }
    };
    if (useCopy && (hostProgress || candidate.acquirePending)) {
        frame.copyTargets.push_back({
            .image = candidate.image,
            .priorCopy = candidate.lastCopy,
            .acquireState = finishedHost || candidate.acquirePending
                                ? rhi::ResourceState::CopyDst
                                : rhi::ResourceState::Undefined,
            .acquirePending = candidate.acquirePending,
        });
        if (hostProgress) {
            frame.copyActions.emplace_back(
                [&candidate, commitHost, finishedHost](rhi::QueuePoint point) {
                    commitHost();
                    candidate.submitted.Include({.frontier = rhi::FrontierAt(point)});
                    candidate.lastCopy = point;
                    candidate.acquirePending = finishedHost;
                });
        }
    }

    auto copyMip = candidate.copyMip, copyRow = candidate.copyRow;
    const bool acquireThisFrame = useCopy && (finishedHost || candidate.acquirePending);
    for (; (!useCopy || acquireThisFrame) && copyMip < layout.mipCount;) {
        const auto& mip = layout.levels[copyMip];
        const auto rows = static_cast<std::uint32_t>(
            (std::min)(std::uint64_t{mip.blockRows - copyRow},
                       (kMaterialMipCopyBudget - frame.overlapBytes) / mip.tightRowBytes));
        if (!rows)
            break;
        const auto blockHeight = record.compression.blockLayout.blockHeight;
        const auto y = copyRow * blockHeight;
        frame.overlapCopies.push_back(
            {.source = record.texture,
             .destination = candidate.image,
             .region = {.sourceSubresource = {copyMip - active, 0},
                        .destinationSubresource = {copyMip - candidate.target, 0},
                        .sourceOffsetY = y,
                        .destinationOffsetY = y,
                        .width = mip.width,
                        .height = (std::min)(mip.height - y, rows * blockHeight),
                        .depth = 1}});
        frame.overlapBytes += rows * mip.tightRowBytes;
        copyRow += rows;
        if (copyRow == mip.blockRows) {
            ++copyMip;
            copyRow = 0;
        }
    }
    const bool overlapProgress = copyMip != candidate.copyMip || copyRow != candidate.copyRow;
    if (!hostProgress && !overlapProgress && !acquireThisFrame)
        return Result<void>::Ok();
    candidate.recording = true;
    const auto settled = [&candidate] { candidate.recording = false; };
    frame.commitActions.push_back(settled);
    frame.rollbackActions.push_back(settled);
    stream.lastWorkFrame = frameIndex_;
    if ((!useCopy && hostProgress) || overlapProgress || acquireThisFrame) {
        frame.submittedActions.emplace_back(
            [this, &candidate, hostProgress, commitHost, useCopy, acquireThisFrame, copyMip,
             copyRow, active, levelCount = layout.mipCount,
             overlapBytes = frame.overlapBytes - overlapBefore](rhi::GpuRetirementToken token) {
                if (!useCopy && hostProgress)
                    commitHost();
                metrics_.materialStreaming.gpuOverlapCopyBytes += overlapBytes;
                candidate.submitted.Include(token);
                candidate.copyMip = copyMip;
                candidate.copyRow = copyRow;
                if (acquireThisFrame) {
                    candidate.acquirePending = false;
                    candidate.graphicsOwned = true;
                }
                // The non-dedicated path can start Graphics overlap before the first host band.
                if (!useCopy && (overlapBytes != 0 || hostProgress))
                    candidate.graphicsOwned = true;
                candidate.ready = candidate.hostMip >= active && copyMip == levelCount;
            });
    }
    return Result<void>::Ok();
}

auto Manager::AdvanceMaterialMips(UploadTransaction& transaction,
                                  const resource::Registry& resources,
                                  const resource::AssetRegistry& assets) -> Result<void> {
    if (materialMipStreams_.empty())
        return Result<void>::Ok();
    DUCT_TRY(ValidateUploadTransaction(&transaction));
    auto& frame = *transaction.impl_;
    if (!frame.frameBudget)
        return Result<void>::Ok();
    using Wait = render::MaterialStreamingWait;
    using Level = rhi::GpuMemoryPressureLevel;
    if (!streamingBudget_.available || streamingBudget_.pressure != Level::Normal)
        return Result<void>::Ok();
    auto& diagnostics = metrics_.materialStreaming;
    std::uint64_t usedBytes = 0;
    std::size_t count = 0;
    for (const auto& retired : retiringMipImages_) {
        if (retired.candidate) {
            usedBytes += retired.bytes;
            ++count;
        }
    }

    struct Request {
        TextureRecord* record;
        MaterialMipStream* stream;
        MaterialMipDemand demand;
        std::uint32_t target;
    };
    std::vector<Request> requests;
    for (auto& [record, stream] : materialMipStreams_) {
        const auto demand = stream.observation.frame == frameIndex_ ? stream.observation.demand
                                                                    : MaterialMipDemand{};
        const auto active = record->streamingMipRange.residentBaseMip;
        const auto target = std::max(stream.pressureFloorBase,
                                     stream.history.Target(demand, active, stream.tailBase));
        auto history = stream.history;
        history.Observe(demand, active);
        if (history.finer != stream.history.finer || history.coarser != stream.history.coarser)
            frame.submittedActions.emplace_back(
                [&stream, history](rhi::GpuRetirementToken) { stream.history = history; });
        if (stream.candidate) {
            usedBytes += stream.candidate->allocationBytes;
            ++count;
        }
        if (target == active && !stream.candidate) {
            stream.waitingSince = 0;
            continue;
        }
        if (!stream.waitingSince)
            stream.waitingSince = frameIndex_;
        requests.push_back({record, &stream, demand, target});
    }
    std::ranges::sort(requests, [](const Request& a, const Request& b) {
        if (a.demand.priority != b.demand.priority)
            return a.demand.priority > b.demand.priority;
        if (a.stream->lastWorkFrame != b.stream->lastWorkFrame)
            return a.stream->lastWorkFrame < b.stream->lastWorkFrame;
        if (a.stream->waitingSince != b.stream->waitingSince)
            return a.stream->waitingSince < b.stream->waitingSince;
        if (a.demand.coverage != b.demand.coverage)
            return a.demand.coverage > b.demand.coverage;
        return std::tie(a.record->frameAsset.hi, a.record->frameAsset.lo, a.record->colorSpace) <
               std::tie(b.record->frameAsset.hi, b.record->frameAsset.lo, b.record->colorSpace);
    });

    for (const auto& request : requests) {
        auto& record = *request.record;
        auto& stream = *request.stream;
        if (!IsCurrentSource(record, resources, assets)) {
            if (stream.candidate) {
                DUCT_TRY(CancelMipCandidate(record, stream));
                ++diagnostics.discardedGenerationCount;
            }
            continue;
        }
        const auto active = record.streamingMipRange.residentBaseMip;
        if (!stream.candidate) {
            if (request.target == stream.tailBase && request.target > active) {
                frame.submittedActions.emplace_back(
                    [&stream](rhi::GpuRetirementToken) { stream.returnToTail = true; });
                continue;
            }
            if (count >= kMaterialMipCandidateCount) {
                diagnostics.waiting = Wait::Candidates;
                continue;
            }
            if (stream.failedTarget == request.target) {
                diagnostics.waiting = Wait::SourceBackoff;
                continue;
            }
            if (!streamingBudget_.available) {
                diagnostics.waiting = Wait::BudgetUnavailable;
                continue;
            }
            if (stream.deniedAllocationRevision == streamingBudget_.revision) {
                diagnostics.waiting = Wait::Headroom;
                continue;
            }
            auto target = request.target;
            std::uint64_t bytes = 0;
            rhi::TextureDesc desc;
            for (; target != active && target < stream.tailBase; ++target) {
                const auto& mip = record.sourceLayout->levels[target];
                desc = {.width = mip.width,
                        .height = mip.height,
                        .mipLevels = record.sourceLayout->mipCount - target,
                        .format = record.format,
                        .usage = kStreamingUsage,
                        .debugName = "material_mip_candidate"};
                DUCT_TRY_ASSIGN(
                    const auto requirements,
                    device_->GetPlacedTextureRequirements(desc, rhi::GpuMemoryDomain::DeviceLocal));
                bytes = requirements.requiredAllocationSize;
                if (bytes <= kMaterialMipCandidateBudget)
                    break;
                record.streamingMipRange.capacityLimited = true;
            }
            if (target == active || target == stream.tailBase) {
                if (request.target < active && record.streamingMipRange.capacityLimited)
                    stream.failedTarget = request.target;
                continue;
            }
            if (bytes > kMaterialMipCandidateBudget - usedBytes) {
                diagnostics.waiting = Wait::Candidates;
                continue;
            }
            const auto reserve =
                std::max(std::uint64_t{32U << 20}, streamingBudget_.budgetBytes / 20);
            auto created = gpuRuntime_->TryCreateBudgetedTexture(desc, streamingBudget_.revision,
                                                                 bytes, reserve);
            if (created.IsErr()) {
                auto error = std::move(created).TakeError();
                if (error.Code() != ErrorCode::OutOfGPUMemory)
                    return Result<void>::Err(std::move(error));
                DUCT_TRY_ASSIGN(const auto source, resources.Get(record.fileSource));
                diagnostics.lastFailure = render::MaterialStreamingMetrics::Failure{
                    record.frameAsset, source.get().Artifact(), target, 0, error.Code()};
                diagnostics.waiting = Wait::Headroom;
                stream.deniedAllocationRevision = streamingBudget_.revision;
                DUCT_LOG_ERROR_OBJECT(kLog, error);
                continue;
            }
            const auto image = created.Unwrap();
            if (!image) {
                diagnostics.waiting = Wait::Headroom;
                continue;
            }
            stream.candidate = MaterialMipCandidate{.image = *image,
                                                    .allocationBytes = bytes,
                                                    .target = target,
                                                    .wantedTarget = request.target,
                                                    .hostMip = target,
                                                    .copyMip = (std::max)(target, active)};
            record.streamingMipRange.requestedBaseMip = target;
            record.streamingMipRange.requestedMipCount = desc.mipLevels;
            for (std::uint32_t i = 0; i < record.sourceLayout->mipCount; ++i)
                record.mipReadiness[i].requested = i >= target;
            ++count;
            usedBytes += bytes;
        }
        DUCT_TRY_ASSIGN(const auto source, resources.Get(record.fileSource));
        auto advanced = AdvanceMipCandidate(record, stream, transaction, source.get());
        if (advanced.IsErr()) {
            auto error = std::move(advanced).TakeError();
            if (error.Subsystem() != ErrorSubsystem::Resource)
                return Result<void>::Err(std::move(error));
            diagnostics.lastFailure = render::MaterialStreamingMetrics::Failure{
                record.frameAsset, source.get().Artifact(), stream.candidate->hostMip,
                stream.candidate->hostRow, error.Code()};
            const auto failedTarget = stream.candidate->wantedTarget;
            DUCT_LOG_ERROR_OBJECT(kLog, error);
            DUCT_TRY(CancelMipCandidate(record, stream));
            stream.failedTarget = failedTarget;
        }
    }
    CacheMaterialStreamingUsage();
    return Result<void>::Ok();
}

} // namespace duct::render_residency
