#include "engine/rendering/render_residency/material_texture_streaming.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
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
    const auto c = std::cos(double(transform.rotation)), s = std::sin(double(transform.rotation));
    const auto a = c * transform.scale.x * width, b = -s * transform.scale.y * width;
    const auto d = s * transform.scale.x * height, e = c * transform.scale.y * height;
    const auto determinant = std::abs(a * e - b * d);
    if (!(determinant > 0))
        return -1;
    const auto x = a * a + d * d, y = b * b + e * e, z = a * b + d * e;
    const auto largest = std::sqrt((x + y + std::hypot(x - y, 2 * z)) * .5);
    // Product of both singular values is |det T|, avoiding cancellation in sigma_min.
    const auto q = projection.pixelsPerMetre * *stretch * *metresPerUv * (largest / determinant);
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
    if (priority == TextureDemandClass::None || record.fileSource.IsNull() ||
        !record.sourceLayout || record.state != State::Resident)
        return;
    auto& logical = textures_.at(
        {.policy = {.colorSpace = record.colorSpace}, .fileSource = record.fileSource});
    auto stream = materialMipStreams_.find(&logical);
    if (stream == materialMipStreams_.end()) {
        if (record.streamingMipRange.residentBaseMip == 0)
            return;
        stream =
            materialMipStreams_
                .emplace(&logical,
                         MaterialMipStream{.tail = record.texture,
                                           .tailBytes = record.residentByteSize,
                                           .tailBase = record.streamingMipRange.residentBaseMip})
                .first;
    }
    auto& state = stream->second;
    if (state.voteFrame != frameIndex_) {
        state.vote = {};
        state.voteFrame = frameIndex_;
    }
    state.vote.Merge(priority, mip, coverage);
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
    auto candidate = std::exchange(stream.candidate, std::nullopt).value();
    if (candidate.file)
        materialTextureReader_->Close(candidate.file);
    record.streamingMipRange.requestedBaseMip = record.streamingMipRange.residentBaseMip;
    record.streamingMipRange.requestedMipCount = record.streamingMipRange.residentMipCount;
    for (auto& readiness : record.mipReadiness)
        readiness.requested = readiness.resident;
    if (device_->IsDeviceLost())
        return Result<void>::Ok();
    if (!candidate.submitted.IsValid())
        return gpu_runtime::RetireAfterCompletedWork(*gpuRuntime_, candidate.image,
                                                     "unused_mip_candidate");
    const auto token = candidate.submitted;
    DUCT_TRY(gpuRuntime_->RetireTexture(candidate.image, token));
    if (!device_->IsGpuProgressRetired(token.progress))
        retiringMipCandidates_.push_back({candidate.allocationBytes, token});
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
        auto retire = gpuRuntime_->RetireTexture(
            stream.tail, {.progress = device_->GetLastSubmittedGpuProgress()});
        if (retire.IsErr())
            Fatal("MaterialMipStreaming", std::move(retire).TakeError());
    }
    materialMipStreams_.erase(found);
}

auto Manager::PublishMaterialMips(const resource::Registry& resources,
                                  const resource::AssetRegistry& assets) -> Result<void> {
    bool changed = false;
    for (auto& [record, stream] : materialMipStreams_) {
        if (!stream.returnToTail && (!stream.candidate || !stream.candidate->ready))
            continue;
        if (!IsCurrentSource(*record, resources, assets)) {
            DUCT_TRY(CancelMipCandidate(*record, stream));
            stream.returnToTail = false;
            continue;
        }
        auto& range = record->streamingMipRange;
        const auto next = stream.returnToTail ? stream.tail : stream.candidate->image;
        const auto base = stream.returnToTail ? stream.tailBase : stream.candidate->target;
        const auto old = record->texture;
        DUCT_TRY(UpdateIndexedTexture(record->handle, next));
        record->texture = next;
        const auto& layout = *record->sourceLayout;
        const auto& top = layout.levels[base];
        record->width = top.width;
        record->height = top.height;
        record->mipLevels = layout.mipCount - base;
        record->residentByteSize = static_cast<std::size_t>(layout.fileBytes - top.fileOffset) +
                                   (next == stream.tail ? 0 : stream.tailBytes);
        range = {base, record->mipLevels, base, record->mipLevels, range.capacityLimited};
        for (std::uint32_t level = 0; level < layout.mipCount; ++level)
            record->mipReadiness[level] = {.requested = level >= base, .resident = level >= base};
        if (old != stream.tail) {
            // The latest graphics submission includes the old image's final copy-source use.
            // Runtime also protects it while an older indexed descriptor version is pinned.
            DUCT_TRY(gpuRuntime_->RetireTexture(
                old, {.progress = device_->GetLastSubmittedGpuProgress()}));
        }
        stream.candidate.reset();
        stream.returnToTail = false;
        stream.history = {};
        stream.waitingSince = 0;
        changed = true;
    }
    if (changed)
        RecomputeMetrics();
    return Result<void>::Ok();
}

auto Manager::AdvanceMipCandidate(TextureRecord& record, MaterialMipStream& stream,
                                  UploadTransaction& transaction,
                                  const resource::MaterialTextureSource& source) -> Result<void> {
    auto& candidate = stream.candidate.value();
    auto& frame = *transaction.impl_;
    const auto& layout = *record.sourceLayout;
    const auto active = record.streamingMipRange.residentBaseMip;
    auto host = candidate.hostCursor;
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
                        DUCT_TRY_ASSIGN(host,
                                        gpuRuntime_->QueueUploadPrefix(frame.batch, copies, host,
                                                                       *frame.frameBudget, false));
                    }
                }
            }
        }
    }

    auto copyMip = candidate.copyMip, copyRow = candidate.copyRow;
    for (; copyMip < layout.mipCount;) {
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
    if (host.offset == candidate.hostCursor.offset && !host.complete &&
        copyMip == candidate.copyMip && copyRow == candidate.copyRow)
        return Result<void>::Ok();
    stream.lastWorkFrame = frameIndex_;
    frame.submittedActions.emplace_back(
        [this, &candidate, &layout, host, copyMip, copyRow, active](rhi::GpuRetirementToken token) {
            candidate.submitted = token;
            candidate.copyMip = copyMip;
            candidate.copyRow = copyRow;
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
            candidate.ready = candidate.hostMip >= active && copyMip == layout.mipCount;
        });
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
    if (std::ranges::any_of(retiringMipCandidates_, [&](const auto& retired) {
            return device_->IsGpuProgressRetired(retired.token.progress);
        })) {
        gpuRuntime_->CollectRetired();
        std::erase_if(retiringMipCandidates_, [&](const auto& retired) {
            return device_->IsGpuProgressRetired(retired.token.progress);
        });
    }
    std::uint64_t usedBytes = 0;
    auto count = retiringMipCandidates_.size();
    for (const auto& retired : retiringMipCandidates_)
        usedBytes += retired.bytes;

    struct Request {
        TextureRecord* record;
        MaterialMipStream* stream;
        MaterialMipDemand demand;
        std::uint32_t target;
    };
    std::vector<Request> requests;
    for (auto& [record, stream] : materialMipStreams_) {
        const auto demand = stream.voteFrame == frameIndex_ ? stream.vote : MaterialMipDemand{};
        const auto active = record->streamingMipRange.residentBaseMip;
        const auto target = stream.history.Target(demand, active, stream.tailBase);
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
            DUCT_TRY(CancelMipCandidate(record, stream));
            continue;
        }
        const auto active = record.streamingMipRange.residentBaseMip;
        if (!stream.candidate) {
            if (request.target == stream.tailBase && request.target > active) {
                frame.submittedActions.emplace_back(
                    [&stream](rhi::GpuRetirementToken) { stream.returnToTail = true; });
                continue;
            }
            if (count >= kMaterialMipCandidateCount || stream.failedTarget == request.target)
                continue;
            const auto budget = gpuRuntime_->GetLocalVramBudget();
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
            if (bytes > kMaterialMipCandidateBudget - usedBytes ||
                (budget.available && bytes > budget.growthHeadroomBytes))
                continue;
            DUCT_TRY_ASSIGN(const auto image, gpuRuntime_->CreateTexture(desc));
            stream.candidate = MaterialMipCandidate{.image = image,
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
            stream.failedTarget = stream.candidate->wantedTarget;
            DUCT_LOG_ERROR_OBJECT(kLog, error);
            DUCT_TRY(CancelMipCandidate(record, stream));
        }
    }
    return Result<void>::Ok();
}

} // namespace duct::render_residency
