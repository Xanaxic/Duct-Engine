#include "engine/core/error/result_macros.h"
#include "engine/rendering/gpu_runtime/gpu_runtime_internal.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <numeric>
#include <string>
#include <vector>

namespace duct::gpu_runtime {

namespace {

[[nodiscard]] auto ValidateBufferUpload(const BufferUploadRequest& request,
                                        const rhi::BufferInfo& info) -> Result<void> {
    if (!request.dst.IsValid() || request.data.empty())
        return MakeInvalidData("GPU upload requires a buffer and non-empty data");
    if (request.dstOffset > info.size || request.data.size() > info.size - request.dstOffset)
        return MakeInvalidData("GPU upload exceeds destination buffer size");
    if (info.memoryUsage == rhi::MemoryUsage::GpuOnly) {
        if (!rhi::HasAnyFlag(info.usage, rhi::BufferUsage::TransferDst))
            return MakeInvalidData("GPU buffer upload requires TransferDst");
        if (request.dstOffset % 4 != 0 || request.data.size() % 4 != 0)
            return MakeInvalidData("GPU buffer upload offset and size must be 4-byte aligned");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto BufferTarget(const BufferUploadRequest& request) -> ResourceSubrange {
    return {.kind = UploadResourceKind::Buffer,
            .buffer = request.dst,
            .byteOffset = request.dstOffset,
            .byteSize = request.data.size()};
}

[[nodiscard]] auto CombinedAlignment(std::initializer_list<std::uint64_t> factors)
    -> Result<std::uint64_t> {
    std::uint64_t alignment = 1;
    for (auto factor : factors) {
        factor = (std::max)(factor, std::uint64_t{1});
        const auto multiplier = factor / std::gcd(alignment, factor);
        if (alignment > (std::numeric_limits<std::uint64_t>::max)() / multiplier) {
            return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                              "GPU upload alignment overflows",
                                              ErrorSubsystem::Rendering);
        }
        alignment *= multiplier;
    }
    return Result<std::uint64_t>::Ok(alignment);
}

} // namespace

struct Runtime::StagingUpload {
    ResourceSubrange target{};
    std::span<const std::byte> source{};
    rhi::BufferTextureCopyRegion region{};
    TextureUploadLayoutInfo layout{};
    std::vector<std::byte> ownedBytes{};

    void OwnSource() {
        ownedBytes.assign(source.begin(), source.end());
        source = ownedBytes;
    }

    [[nodiscard]] auto Alignment(const State& state) const -> Result<std::uint64_t> {
        if (target.kind == UploadResourceKind::Buffer) {
            return Result<std::uint64_t>::Ok(
                (std::max)(state.stagingRingAlignment, std::uint64_t{4}));
        }
        return Result<std::uint64_t>::Ok(layout.copyOffsetAlignment);
    }
};

struct Runtime::StagingChunk {
    State& state;
    const char* operation;
    const char* target;
    std::uint64_t reservation;
    std::vector<rhi::BlockingCopyCommand> commands{};
    UploadSubmissionDiagnostics diagnostics{};
    std::optional<std::uint64_t> frameBudget;
    FrameUploadStatus status = FrameUploadStatus::Complete;
    rhi::GpuFrontier retryAfterFrontier{};

    ~StagingChunk() { ReleaseRanges(true); }

    auto Flush() -> Result<void> {
        if (commands.empty())
            return Result<void>::Ok();
        const auto start = std::chrono::steady_clock::now();
        auto copied = state.device->ExecuteBlockingCopyBatch(commands);
        if (copied.IsErr())
            return duct::PropagateError(
                std::move(copied).TakeError(),
                std::string(operation) + ": copy failed at chunk " +
                    std::to_string(diagnostics.blockingSubmissionCount + 1));
        const auto elapsed = std::chrono::steady_clock::now() - start;
        const auto& completion = copied.Unwrap();
        const auto count = completion.copyOperationCount;
        diagnostics.stagingCopyOperationCount += count;
        diagnostics.stagingCopyBytes += pendingBytes;
        ++diagnostics.blockingSubmissionCount;
        diagnostics.blockingSubmissionNanoseconds += static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count());
        diagnostics.blockingWaitNanoseconds += completion.blockingWaitNanoseconds;
        diagnostics.maxCopyOperationsPerSubmission =
            (std::max)(diagnostics.maxCopyOperationsPerSubmission, count);
        commands.clear();
        ReleaseRanges(false);
        pendingBytes = 0;
        return Result<void>::Ok();
    }

    auto Place(std::uint64_t alignment, std::uint64_t minimum, std::uint64_t desired,
               const auto& selectSize) -> Result<StagingSpan> {
        auto usable = (std::numeric_limits<std::uint64_t>::max)();
        if (frameBudget) {
            usable = *frameBudget - (std::min)(*frameBudget, pendingBytes);
            if (usable < minimum) {
                if (pendingBytes == 0 && *frameBudget != 0) {
                    usable = minimum;
                } else {
                    status = FrameUploadStatus::BudgetLimited;
                    return Result<StagingSpan>::Ok({});
                }
            }
        }
        const auto find = [&] {
            std::lock_guard lock(state.mutex);
            std::uint64_t largest = 0;
            const auto required = state.stagingRingRecords.empty() &&
                                          desired <= state.stagingRingCapacityBytes &&
                                          desired <= usable
                                      ? desired
                                      : minimum;
            auto span = FindStagingSpanLocked(state, alignment, required, largest);
            if (span.size != 0) {
                span.size = selectSize((std::min)(span.size, usable));
                ReserveStagingSpanLocked(state,
                                         State::StagingRingRecord{.offset = span.offset,
                                                                  .size = span.size,
                                                                  .reservation = reservation},
                                         span.wrapped);
            }
            return span;
        };
        auto range = find();
        if (range.size == 0 && !frameBudget && !commands.empty()) {
            DUCT_TRY(Flush());
            range = find();
        }
        if (range.size != 0) {
            if (state.uploadStagingReservationProbe) {
                auto probe = state.uploadStagingReservationProbe(target);
                if (probe.IsErr()) {
                    return Result<StagingSpan>::Err(std::move(probe).TakeError().WithContext(
                        std::string(operation) + ": staging reservation refused"));
                }
            }
            return Result<StagingSpan>::Ok(range);
        }
        std::lock_guard lock(state.mutex);
        std::uint64_t largest = 0;
        (void)FindStagingSpanLocked(state, alignment, minimum, largest);
        RecordStagingBackpressureLocked(state, minimum, largest, target);
        if (frameBudget) {
            status = FrameUploadStatus::RingBusy;
            retryAfterFrontier = ActiveStagingFrontier(state);
            return Result<StagingSpan>::Ok({});
        }
        return Result<StagingSpan>::Err(
            ErrorCode::OutOfMemory,
            StagingRingFullMessage(state.stagingRingCapacityBytes, StagingRingInFlightBytes(state),
                                   minimum, ActiveStagingFrontier(state)),
            ErrorSubsystem::Rendering);
    }

    auto Write(std::uint64_t offset, std::span<const std::byte> bytes) -> Result<void> {
        auto written = state.device->WriteBuffer(state.stagingBuffer, offset, bytes);
        if (written.IsErr())
            return duct::PropagateError(std::move(written).TakeError(),
                                        std::string(operation) + ": staging write failed");
        return Result<void>::Ok();
    }

    auto AddBuffer(const StagingUpload& upload, std::uint64_t alignment) -> Result<void> {
        auto remaining = upload.source;
        auto destination = upload.target.byteOffset;
        while (!remaining.empty()) {
            DUCT_TRY_ASSIGN(const auto span,
                            Place(alignment, 4, remaining.size(), [&](std::uint64_t available) {
                                return (std::min)(std::uint64_t{remaining.size()},
                                                  available / 4 * 4);
                            }));
            const auto size = span.size;
            if (size == 0)
                return Result<void>::Ok();
            DUCT_TRY(Write(span.offset, remaining.first(static_cast<std::size_t>(size))));
            commands.emplace_back(rhi::BlockingBufferCopy{.src = state.stagingBuffer,
                                                          .dst = upload.target.buffer,
                                                          .srcOffset = span.offset,
                                                          .dstOffset = destination,
                                                          .size = size});
            destination += size;
            remaining = remaining.subspan(static_cast<std::size_t>(size));
            pendingBytes += size;
        }
        return Result<void>::Ok();
    }

    auto WriteTexture(const StagingUpload& upload, std::uint64_t offset, std::uint64_t srcOffset,
                      std::uint64_t rows, std::uint64_t depth, std::uint64_t rowBytes)
        -> Result<void> {
        const auto& layout = upload.layout;
        const auto tail = (rows - 1) * layout.rowPitch + rowBytes;
        const auto targetSlice = rows * layout.copyRowPitch;
        if (layout.rowPitch == layout.copyRowPitch &&
            (depth == 1 || layout.slicePitch == targetSlice)) {
            const auto size = (depth - 1) * layout.slicePitch + tail;
            return Write(offset, upload.source.subspan(static_cast<std::size_t>(srcOffset),
                                                       static_cast<std::size_t>(size)));
        }
        for (std::uint64_t z = 0; z < depth; ++z) {
            auto source = srcOffset + z * layout.slicePitch;
            auto destination = offset + z * targetSlice;
            if (layout.rowPitch == layout.copyRowPitch) {
                DUCT_TRY(Write(destination, upload.source.subspan(static_cast<std::size_t>(source),
                                                                  static_cast<std::size_t>(tail))));
                continue;
            }
            for (std::uint64_t row = 0; row < rows; ++row) {
                DUCT_TRY(
                    Write(destination, upload.source.subspan(static_cast<std::size_t>(source),
                                                             static_cast<std::size_t>(rowBytes))));
                source += layout.rowPitch;
                destination += layout.copyRowPitch;
            }
        }
        return Result<void>::Ok();
    }

    auto AddTexture(const StagingUpload& upload, std::uint64_t alignment) -> Result<void> {
        const auto block = rhi::FormatBlockLayout(upload.target.textureDesc.format);
        const auto& layout = upload.layout;
        const auto rows = block.Rows(upload.region.height);
        const auto rowBytes = block.RowBytes(upload.region.width);
        std::uint64_t row = 0;
        std::uint32_t slice = 0;
        while (slice < upload.region.depth) {
            const auto desired =
                layout.copySlicePitch * (upload.region.depth - slice) - row * layout.copyRowPitch;
            // Keep consecutive complete slices together. If even one slice cannot fit,
            // stream its block rows, including a partial block only at the original mip edge.
            std::uint32_t depth = 0;
            std::uint64_t bandRows = 0;
            DUCT_TRY_ASSIGN(
                const auto span,
                Place(alignment, layout.copyRowPitch, desired, [&](std::uint64_t available) {
                    depth = row == 0 && available >= layout.copySlicePitch
                                ? static_cast<std::uint32_t>(
                                      (std::min)(std::uint64_t{upload.region.depth - slice},
                                                 available / layout.copySlicePitch))
                                : 1U;
                    bandRows =
                        depth > 1 ? rows : (std::min)(rows - row, available / layout.copyRowPitch);
                    return bandRows * layout.copyRowPitch * depth;
                }));
            if (span.size == 0)
                return Result<void>::Ok();
            const auto y = row * block.blockHeight;
            auto region = upload.region;
            region.bufferOffset = span.offset;
            region.offsetY += static_cast<std::uint32_t>(y);
            region.offsetZ += slice;
            region.height = static_cast<std::uint32_t>(
                (std::min)(std::uint64_t{upload.region.height} - y, bandRows * block.blockHeight));
            region.depth = depth;
            DUCT_TRY(WriteTexture(upload, span.offset,
                                  slice * layout.slicePitch + row * layout.rowPitch, bandRows,
                                  depth, rowBytes));
            commands.emplace_back(rhi::BlockingBufferToTextureCopy{
                .src = state.stagingBuffer, .dst = upload.target.texture, .region = region});
            pendingBytes += span.size;
            row += bandRows;
            if (row == rows) {
                row = 0;
                slice += depth;
            }
        }
        return Result<void>::Ok();
    }

  private:
    void ReleaseRanges(bool rollback) noexcept {
        // A lost device may still own the submitted memory. Device teardown releases it.
        if (reservation == 0 || state.device->IsDeviceLost())
            return;
        std::lock_guard lock(state.mutex);
        ReleaseStagingReservationLocked(state, reservation, rollback);
    }

    std::uint64_t pendingBytes = 0;

  public:
    [[nodiscard]] auto FootprintBytes() const noexcept -> std::uint64_t { return pendingBytes; }

    StagingChunk(State& stateIn, const char* operationIn, const char* targetIn,
                 std::optional<std::uint64_t> frameBudgetIn = std::nullopt)
        : state(stateIn), operation(operationIn), target(targetIn),
          reservation(state.nextStagingReservation++), frameBudget(frameBudgetIn) {}
};

struct UploadBatch::Impl {
    UploadBatchState state = UploadBatchState::Open;
    const void* ownerIdentity = nullptr;
    std::string debugName{};
    std::vector<Runtime::StagingUpload> copies{};
    std::vector<UploadTicket> tickets{};
    std::uint64_t footprintBytes = 0;

    auto Append(Runtime::StagingUpload upload, const Runtime::State& runtime) -> Result<void> {
        DUCT_TRY_ASSIGN(const auto alignment, upload.Alignment(runtime));
        const auto padding = (alignment - footprintBytes % alignment) % alignment;
        const auto remaining = (std::numeric_limits<std::uint64_t>::max)() - footprintBytes;
        if (padding > remaining || upload.target.byteSize > remaining - padding)
            return Result<void>::Err(ErrorCode::InvalidData, "Upload footprint overflows",
                                     ErrorSubsystem::Rendering);
        const auto end = footprintBytes + padding + upload.target.byteSize;
        upload.OwnSource();
        copies.emplace_back(std::move(upload));
        footprintBytes = end;
        return Result<void>::Ok();
    }

    void ClearCopies() noexcept {
        copies.clear();
        footprintBytes = 0;
    }
};

struct FrameUploadPlan::Impl {
    std::weak_ptr<Runtime::State> owner;
    rhi::BufferHandle source;
    std::uint64_t reservation = 0;
    std::uint64_t footprint = 0;
    std::vector<rhi::BlockingCopyCommand> copies;
    rhi::GpuQueueClass queue = rhi::GpuQueueClass::Graphics;
    bool encoded = false;

    ~Impl() {
        if (const auto state = owner.lock();
            state && reservation != 0 && !state->device->IsDeviceLost()) {
            std::lock_guard lock(state->mutex);
            ReleaseStagingReservationLocked(*state, reservation, true);
        }
    }
};

FrameUploadPlan::FrameUploadPlan() noexcept = default;
FrameUploadPlan::~FrameUploadPlan() = default;
FrameUploadPlan::FrameUploadPlan(FrameUploadPlan&&) noexcept = default;
auto FrameUploadPlan::operator=(FrameUploadPlan&&) noexcept -> FrameUploadPlan& = default;

auto FrameUploadPlan::SourceBuffer() const noexcept -> rhi::BufferHandle {
    return impl_ ? impl_->source : rhi::BufferHandle{};
}

auto FrameUploadPlan::Copies() const noexcept -> std::span<const rhi::BlockingCopyCommand> {
    return impl_ ? std::span<const rhi::BlockingCopyCommand>(impl_->copies)
                 : std::span<const rhi::BlockingCopyCommand>{};
}

UploadBatch::UploadBatch(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}

UploadBatch::~UploadBatch() {
    if (impl_ && impl_->state == UploadBatchState::Open) {
        impl_->state = UploadBatchState::Aborted;
    }
}

UploadBatch::UploadBatch(UploadBatch&&) noexcept = default;

auto UploadBatch::operator=(UploadBatch&& other) noexcept -> UploadBatch& {
    if (this != &other) {
        if (impl_ && impl_->state == UploadBatchState::Open) {
            impl_->state = UploadBatchState::Aborted;
        }
        impl_ = std::move(other.impl_);
    }
    return *this;
}

auto UploadBatch::GetState() const noexcept -> UploadBatchState {
    return impl_ ? impl_->state : UploadBatchState::Invalid;
}

auto UploadBatch::GetTickets() const noexcept -> std::span<const UploadTicket> {
    return impl_ ? std::span<const UploadTicket>(impl_->tickets) : std::span<const UploadTicket>{};
}

auto Runtime::BeginUploadBatch(const char* debugName) -> Result<UploadBatch> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::BeginUploadBatch");
    if (stateValidation.IsErr()) {
        return StateError<UploadBatch>(std::move(stateValidation));
    }
    auto impl = std::make_unique<UploadBatch::Impl>();
    impl->ownerIdentity = state_.get();
    if (debugName != nullptr) {
        impl->debugName = debugName;
    }
    return Result<UploadBatch>::Ok(UploadBatch(std::move(impl)));
}

auto Runtime::ValidateOpenUploadBatch(const UploadBatch& batch, const char* operation) const
    -> Result<void> {
    DUCT_TRY(ValidateRuntimeState(state_, operation));
    if (!batch.impl_ || batch.impl_->ownerIdentity != state_.get())
        return MakeInvalidData("Upload batch belongs to another runtime");
    if (batch.impl_->state != UploadBatchState::Open)
        return MakeInvalidData("Upload batch is not open");
    return Result<void>::Ok();
}

auto Runtime::QueueUpload(UploadBatch& batch, const BufferUploadRequest& request) -> Result<void> {
    DUCT_TRY(ValidateOpenUploadBatch(batch, "GpuRuntime::QueueUpload(buffer)"));
    if (!request.dst.IsValid() || request.data.empty())
        return MakeInvalidData("GpuRuntime::QueueUpload: buffer and non-empty data are required");
    DUCT_TRY_ASSIGN(const auto info, state_->device->GetBufferInfo(request.dst),
                    "GpuRuntime::QueueUpload: buffer info query failed");
    if (info.memoryUsage != rhi::MemoryUsage::GpuOnly)
        return MakeInvalidData(
            "GpuRuntime::QueueUpload: upload batches require GpuOnly destinations");
    DUCT_TRY(ValidateBufferUpload(request, info));
    StagingUpload upload{.target = BufferTarget(request), .source = request.data};
    return batch.impl_->Append(std::move(upload), *state_);
}

auto Runtime::QueueUpload(UploadBatch& batch, const TextureUploadRequest& request) -> Result<void> {
    DUCT_TRY(ValidateOpenUploadBatch(batch, "GpuRuntime::QueueUpload(texture)"));
    DUCT_TRY_ASSIGN(auto upload, PrepareTextureUpload(request, true));
    return batch.impl_->Append(std::move(upload), *state_);
}

auto Runtime::PrepareTextureUpload(const TextureUploadRequest& request, bool allowVolume) const
    -> Result<StagingUpload> {
    const auto invalid = [](const char* detail) {
        return Result<StagingUpload>::Err(ErrorCode::InvalidData, detail,
                                          ErrorSubsystem::Rendering);
    };
    if (!request.dst.IsValid() || request.data.empty())
        return invalid("Texture upload requires a texture and non-empty data");
    DUCT_TRY_ASSIGN(const auto info, state_->device->GetTextureInfo(request.dst),
                    "Texture upload destination info query failed");
    const auto block = rhi::FormatBlockLayout(request.format);
    const bool volume = info.dimension == rhi::TextureDimension::Texture3D;
    if (volume && !allowVolume)
        return invalid("GpuRuntime::UploadTexture2D: use a batch for Texture3D");
    if (!rhi::HasAnyFlag(info.usage, rhi::TextureUsage::TransferDst) || info.samples != 1 ||
        request.format != info.format || request.width == 0 || request.height == 0 ||
        request.depth == 0 ||
        (!volume && (request.destinationOffsetZ != 0 || request.depth != 1)) ||
        (volume && (block.compressed || request.arrayLayer != 0)) ||
        request.mipLevel >= info.mipLevels || request.arrayLayer >= info.arrayLayers)
        return invalid("Texture upload destination usage, format or region is invalid");
    const auto mipWidth = (std::max)(1U, info.width >> request.mipLevel);
    const auto mipHeight = (std::max)(1U, info.height >> request.mipLevel);
    const auto mipDepth = (std::max)(1U, info.depth >> request.mipLevel);
    if (request.offsetX > mipWidth || request.width > mipWidth - request.offsetX ||
        request.offsetY > mipHeight || request.height > mipHeight - request.offsetY ||
        request.destinationOffsetZ > mipDepth ||
        request.depth > mipDepth - request.destinationOffsetZ ||
        !block.IsRegionAligned(request.offsetX, request.offsetY, request.width, request.height,
                               mipWidth, mipHeight))
        return invalid("Texture upload region exceeds the mip or is not block aligned");

    DUCT_TRY_ASSIGN(const auto layout,
                    ValidateTextureUploadLayout({.format = request.format,
                                                 .width = request.width,
                                                 .height = request.height,
                                                 .depth = request.depth,
                                                 .rowPitch = request.rowPitch,
                                                 .slicePitch = request.slicePitch}));
    const auto rowBytes = block.RowBytes(request.width);
    const auto rows = block.Rows(request.height);
    const auto readBytes =
        volume ? (request.depth - 1) * layout.slicePitch + (rows - 1) * layout.rowPitch + rowBytes
               : layout.requiredBytes;
    if (request.data.size() < readBytes)
        return invalid("Texture upload data span is too small");
    if (layout.copyRowPitch > state_->stagingRingCapacityBytes)
        return Result<StagingUpload>::Err(
            ErrorCode::OutOfMemory, "One aligned texture block row exceeds upload staging capacity",
            ErrorSubsystem::Rendering);
    if (layout.copyRowPitch >
        static_cast<std::uint64_t>((std::numeric_limits<std::int32_t>::max)()))
        return invalid("Texture upload aligned row pitch exceeds the RHI copy range");
    const auto rowLength = layout.copyRowPitch / block.bytesPerBlock * block.blockWidth;
    if (rowLength > (std::numeric_limits<std::uint32_t>::max)())
        return invalid("Texture upload buffer row length exceeds the RHI copy range");
    return Result<StagingUpload>::Ok(
        {.target = {.kind = UploadResourceKind::Texture,
                    .texture = request.dst,
                    .textureDesc = {.width = info.width,
                                    .height = info.height,
                                    .depth = info.depth,
                                    .mipLevels = info.mipLevels,
                                    .arrayLayers = info.arrayLayers,
                                    .format = info.format,
                                    .dimension = info.dimension,
                                    .usage = info.usage,
                                    .samples = info.samples},
                    .subresource = {.mipLevel = request.mipLevel, .arrayLayer = request.arrayLayer},
                    .byteSize = layout.copyRequiredBytes},
         .source = request.data.first(static_cast<std::size_t>(readBytes)),
         .region = {.bufferRowLength = layout.copyRowPitch == rowBytes
                                           ? 0U
                                           : static_cast<std::uint32_t>(rowLength),
                    .subresource = {.mipLevel = request.mipLevel, .arrayLayer = request.arrayLayer},
                    .offsetX = request.offsetX,
                    .offsetY = request.offsetY,
                    .offsetZ = request.destinationOffsetZ,
                    .width = request.width,
                    .height = request.height,
                    .depth = request.depth},
         .layout = layout});
}

auto Runtime::StageBlockingUpload(const UploadDesc& desc) -> Result<UploadTicket> {
    DUCT_TRY(ValidateUploadTarget(desc));

    std::lock_guard lock(state_->mutex);
    std::uint32_t index = 0;
    std::uint32_t generation = 1;
    if (!state_->freeUploadIndices.empty()) {
        index = state_->freeUploadIndices.back();
        state_->freeUploadIndices.pop_back();
        generation = state_->uploads[index].ticket.generation + 1;
    } else {
        index = static_cast<std::uint32_t>(state_->uploads.size());
    }
    State::UploadRecord record;
    record.ticket = UploadTicket{.index = index, .generation = generation};
    record.path = UploadPath::StagingCopy;
    record.state = TicketState::Staged;
    record.target = desc.target;
    record.size = desc.size;
    record.debugName = desc.debugName;
    if (index == state_->uploads.size()) {
        state_->uploads.push_back(std::move(record));
    } else {
        state_->uploads[index] = std::move(record);
    }
    return Result<UploadTicket>::Ok(state_->uploads[index].ticket);
}

auto Runtime::PublishBlockingUploads(std::span<const UploadTicket> tickets) -> Result<void> {
    std::lock_guard lock(state_->mutex);
    return ValidateAndApplyUploadTicketsLocked(
        *state_, tickets, "GpuRuntime::PublishBlockingUploads: ticket is not batch-staged",
        [](const auto& record) {
            return record.path == UploadPath::StagingCopy && record.state == TicketState::Staged &&
                   !record.targetResidencyPublished;
        },
        [](auto& /*state*/, auto& record) {
            record.state = TicketState::Resident;
            record.targetResidencyPublished = true;
        });
}

auto Runtime::FailStagedUploads(std::span<const UploadTicket> tickets) -> Result<void> {
    std::lock_guard lock(state_->mutex);
    return ValidateAndApplyUploadTicketsLocked(
        *state_, tickets, "GpuRuntime::FailStagedUploads: ticket is not staged and unpublished",
        [](const auto& record) {
            return record.state == TicketState::Staged && !record.targetResidencyPublished;
        },
        [](auto& state, auto& record) { FailUploadRecordLocked(state, record); });
}

auto Runtime::EnsureStagingBuffer() -> Result<void> {
    if (std::this_thread::get_id() != state_->ownerThread)
        return Result<void>::Err(ErrorCode::InvalidState, "GPU staging requires the render owner",
                                 ErrorSubsystem::Rendering);
    if (state_->stagingBuffer.IsValid())
        return Result<void>::Ok();
    const rhi::BufferDesc desc{.size = state_->stagingRingCapacityBytes,
                               .usage = rhi::BufferUsage::TransferSrc,
                               .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                               .debugName = "gpu_runtime_staging_ring",
                               .persistentHostWrite = true};
    if (state_->uploadStagingAllocationProbe)
        DUCT_TRY(state_->uploadStagingAllocationProbe(desc));
    DUCT_TRY_ASSIGN(const auto buffer, state_->device->CreateBuffer(desc));
    std::lock_guard lock(state_->mutex);
    state_->stagingBuffer = buffer;
    state_->stagingDiagnostics.physicalBytes = desc.size;
    ++state_->stagingDiagnostics.creationCount;
    return Result<void>::Ok();
}

auto Runtime::MeasureUploadBatch(const UploadBatch& batch) const -> Result<std::uint64_t> {
    DUCT_TRY(ValidateOpenUploadBatch(batch, "GpuRuntime::MeasureUploadBatch"));
    return Result<std::uint64_t>::Ok(batch.impl_->footprintBytes);
}

auto Runtime::StagingRingCapacityBytes() const noexcept -> std::uint64_t {
    assert(state_);
    return state_->stagingRingCapacityBytes;
}

auto Runtime::AvailableFrameUploadBytes() -> std::uint64_t {
    {
        std::lock_guard lock(state_->mutex);
        if (state_->stagingRingRecords.empty())
            return state_->stagingRingCapacityBytes;
    }
    CollectRetired();
    std::lock_guard lock(state_->mutex);
    if (state_->stagingRingRecords.empty())
        return state_->stagingRingCapacityBytes;
    const auto alignment = (std::max)(state_->stagingRingAlignment, std::uint64_t{4});
    std::uint64_t largest = 0;
    (void)FindStagingSpanLocked(*state_, alignment, state_->stagingRingCapacityBytes, largest);
    return largest;
}

auto Runtime::QueueUploadPrefix(UploadBatch& frame, std::span<const UploadSource> source,
                                UploadBatchCursor cursor, std::uint64_t budgetBytes,
                                bool allowOversizeRow) -> Result<UploadBatchCursor> {
    DUCT_TRY(ValidateOpenUploadBatch(frame, "GpuRuntime::MeasureUploadBatch"));
    const auto& bytes = frame.impl_->footprintBytes;
    while (cursor.copy < source.size()) {
        auto prepare = [&]() -> Result<StagingUpload> {
            if (const auto* buffer = std::get_if<BufferUploadRequest>(&source[cursor.copy])) {
                DUCT_TRY_ASSIGN(const auto info, state_->device->GetBufferInfo(buffer->dst));
                DUCT_TRY(ValidateBufferUpload(*buffer, info));
                return Result<StagingUpload>::Ok(
                    {.target = BufferTarget(*buffer), .source = buffer->data});
            }
            return PrepareTextureUpload(std::get<TextureUploadRequest>(source[cursor.copy]), true);
        };
        DUCT_TRY_ASSIGN(const auto upload, prepare());
        DUCT_TRY_ASSIGN(const auto alignment, upload.Alignment(*state_));
        const auto padding = (alignment - bytes % alignment) % alignment;
        const auto isBuffer = upload.target.kind == UploadResourceKind::Buffer;
        const auto unit = isBuffer ? std::uint64_t{4} : upload.layout.copyRowPitch;
        auto available = bytes < budgetBytes && padding < budgetBytes - bytes
                             ? budgetBytes - bytes - padding
                             : 0;
        if (!isBuffer && bytes == 0 && budgetBytes != 0 && allowOversizeRow)
            available = (std::max)(available, unit);
        available = (std::min)(available, state_->stagingRingCapacityBytes);
        if (available < unit)
            return Result<UploadBatchCursor>::Ok(cursor);

        if (isBuffer) {
            const auto data = upload.source.subspan(static_cast<std::size_t>(cursor.offset));
            const auto count = (std::min)(available / unit * unit, std::uint64_t{data.size()});
            DUCT_TRY(QueueUpload(
                frame, BufferUploadRequest{.dst = upload.target.buffer,
                                           .dstOffset = upload.target.byteOffset + cursor.offset,
                                           .data = data.first(count)}));
            cursor.offset += count;
            if (count != data.size())
                return Result<UploadBatchCursor>::Ok(cursor);
            ++cursor.copy;
            cursor.offset = 0;
            continue;
        }

        const auto block = rhi::FormatBlockLayout(upload.target.textureDesc.format);
        const auto rows = block.Rows(upload.region.height);
        const auto row = cursor.offset % rows;
        const auto slice = cursor.offset / rows;
        const auto bandRows = (std::min)(available / unit, rows - row);
        const auto y = row * block.blockHeight;
        const auto sourceOffset = slice * upload.layout.slicePitch + row * upload.layout.rowPitch;
        // QueueUpload owns only this admitted band; the original resource stays with its owner.
        DUCT_TRY(QueueUpload(
            frame,
            TextureUploadRequest{
                .dst = upload.target.texture,
                .mipLevel = upload.region.subresource.mipLevel,
                .arrayLayer = upload.region.subresource.arrayLayer,
                .offsetX = upload.region.offsetX,
                .offsetY = upload.region.offsetY + static_cast<std::uint32_t>(y),
                .destinationOffsetZ = upload.region.offsetZ + static_cast<std::uint32_t>(slice),
                .width = upload.region.width,
                .height =
                    static_cast<std::uint32_t>((std::min)(std::uint64_t{upload.region.height} - y,
                                                          bandRows * block.blockHeight)),
                .rowPitch = upload.layout.rowPitch,
                .format = upload.target.textureDesc.format,
                .data = upload.source.subspan(sourceOffset)}));
        cursor.offset += bandRows;
        if (cursor.offset == rows * upload.region.depth) {
            ++cursor.copy;
            cursor.offset = 0;
        }
    }
    cursor.complete = true;
    return Result<UploadBatchCursor>::Ok(cursor);
}

auto Runtime::PrepareFrameUploads(UploadBatch& batch, std::uint64_t budgetBytes)
    -> Result<FrameUploadPreparation> {
    DUCT_TRY(ValidateOpenUploadBatch(batch, "GpuRuntime::PrepareFrameUploads"));
    auto& pending = *batch.impl_;
    if (pending.copies.empty()) {
        pending.state = UploadBatchState::Prepared;
        return Result<FrameUploadPreparation>::Ok({});
    }
    if (state_->stagingRingCapacityBytes < 4) {
        return Result<FrameUploadPreparation>::Err(ErrorCode::OutOfMemory,
                                                   "Upload staging cannot hold a 4-byte copy unit",
                                                   ErrorSubsystem::Rendering);
    }
    if (budgetBytes == 0) {
        return Result<FrameUploadPreparation>::Ok({.status = FrameUploadStatus::BudgetLimited});
    }
    DUCT_TRY(EnsureStagingBuffer());
    CollectRetired();
    StagingChunk chunk{*state_, "GpuRuntime::PrepareFrameUploads", pending.debugName.c_str(),
                       budgetBytes};
    for (const auto& upload : pending.copies) {
        DUCT_TRY_ASSIGN(const auto alignment, upload.Alignment(*state_));
        if (upload.target.kind == UploadResourceKind::Buffer) {
            DUCT_TRY(chunk.AddBuffer(upload, alignment));
        } else {
            DUCT_TRY(chunk.AddTexture(upload, alignment));
        }
        if (chunk.status != FrameUploadStatus::Complete)
            break;
    }
    FrameUploadPreparation prepared{
        .status = chunk.status,
        .footprintBytes = chunk.FootprintBytes(),
        .retryAfterFrontier = chunk.retryAfterFrontier,
    };
    if (!chunk.commands.empty()) {
        auto plan = std::make_unique<FrameUploadPlan::Impl>();
        plan->owner = state_;
        plan->source = state_->stagingBuffer;
        plan->footprint = prepared.footprintBytes;
        plan->copies = std::move(chunk.commands);
        plan->reservation = std::exchange(chunk.reservation, 0);
        prepared.plan.impl_ = std::move(plan);
    }
    if (prepared.status == FrameUploadStatus::Complete) {
        pending.ClearCopies();
        pending.state = UploadBatchState::Prepared;
    }
    return Result<FrameUploadPreparation>::Ok(std::move(prepared));
}

auto Runtime::SplitCopyQueueUploads(FrameUploadPlan& source,
                                    std::span<const std::uint8_t> onCopyQueue)
    -> Result<FrameUploadPlan> {
    auto* original = source.impl_.get();
    if (!original || original->owner.lock() != state_ || original->encoded ||
        original->queue != rhi::GpuQueueClass::Graphics ||
        onCopyQueue.size() != original->copies.size())
        return Result<FrameUploadPlan>::Err(
            ErrorCode::InvalidData, "Copy partition requires one unsealed frame upload plan",
            ErrorSubsystem::Rendering);
    FrameUploadPlan split;
    if (std::ranges::none_of(onCopyQueue, [](auto selected) { return selected != 0; }))
        return Result<FrameUploadPlan>::Ok(std::move(split));

    auto next = std::make_unique<FrameUploadPlan::Impl>();
    next->owner = state_;
    next->source = original->source;
    next->queue = rhi::GpuQueueClass::Copy;
    std::vector<rhi::BlockingCopyCommand> graphics;
    std::vector<std::uint64_t> offsets;
    for (std::size_t i = 0; i < onCopyQueue.size(); ++i) {
        const auto& command = original->copies[i];
        if (!onCopyQueue[i]) {
            graphics.push_back(command);
            continue;
        }
        next->copies.push_back(command);
        if (const auto* buffer = std::get_if<rhi::BlockingBufferCopy>(&command))
            offsets.push_back(buffer->srcOffset);
        else
            offsets.push_back(
                std::get<rhi::BlockingBufferToTextureCopy>(command).region.bufferOffset);
    }
    std::ranges::sort(offsets);
    {
        std::lock_guard lock(state_->mutex);
        const auto matches = [&](const auto& span) {
            return span.reservation == original->reservation && !span.submitted &&
                   std::ranges::binary_search(offsets, span.offset);
        };
        if (static_cast<std::size_t>(std::ranges::count_if(state_->stagingRingRecords, matches)) !=
            offsets.size())
            return Result<FrameUploadPlan>::Err(ErrorCode::InvalidState,
                                                "Copy queue partition lost a staging span",
                                                ErrorSubsystem::Rendering);
        next->reservation = state_->nextStagingReservation++;
        for (auto& span : state_->stagingRingRecords) {
            if (matches(span)) {
                span.reservation = next->reservation;
                next->footprint += span.size;
            }
        }
    }
    original->copies = std::move(graphics);
    original->footprint -= next->footprint;
    if (original->copies.empty()) {
        original->reservation = 0;
        source.impl_.reset();
    }
    split.impl_ = std::move(next);
    return Result<FrameUploadPlan>::Ok(std::move(split));
}

auto Runtime::EncodeFrameUploads(const FrameUploadPlan& plan, rhi::CommandList& commands,
                                 rhi::GpuQueueClass queue) -> Result<void> {
    auto* work = plan.impl_.get();
    if (work == nullptr || work->owner.lock() != state_ || work->queue != queue) {
        return MakeInvalidData("Frame upload plan does not belong to the runtime");
    }
    for (const auto& copy : work->copies) {
        if (const auto* buffer = std::get_if<rhi::BlockingBufferCopy>(&copy)) {
            DUCT_TRY(commands.CopyBufferRegion(buffer->src, buffer->srcOffset, buffer->dst,
                                               buffer->dstOffset, buffer->size));
            continue;
        }
        const auto& image = std::get<rhi::BlockingBufferToTextureCopy>(copy);
        const auto& region = image.region;
        DUCT_TRY_ASSIGN(const auto info, state_->device->GetTextureInfo(image.dst));
        const auto rowLength = region.bufferRowLength != 0 ? region.bufferRowLength : region.width;
        const auto rowBytes = rhi::FormatBlockLayout(info.format).RowBytes(rowLength);
        DUCT_TRY(commands.CopyBufferToTexture(image.src, region.bufferOffset,
                                              static_cast<std::uint32_t>(rowBytes), image.dst,
                                              {.destinationSubresource = region.subresource,
                                               .destinationOffsetX = region.offsetX,
                                               .destinationOffsetY = region.offsetY,
                                               .destinationOffsetZ = region.offsetZ,
                                               .width = region.width,
                                               .height = region.height,
                                               .depth = region.depth}));
    }
    work->encoded = true;
    return Result<void>::Ok();
}

auto Runtime::SubmitFrameUploads(FrameUploadPlan&& plan, rhi::GpuRetirementToken token)
    -> Result<void> {
    auto* work = plan.impl_.get();
    if (work == nullptr || work->owner.lock() != state_) {
        return MakeInvalidData("Frame upload plan does not belong to the runtime");
    }
    if (!work->encoded || !token.IsValid() ||
        token.frontier.values[rhi::QueueIndex(work->queue)] == 0 ||
        !rhi::Completed(state_->device->GetLastSubmittedFrontier(), token.frontier)) {
        return MakeInvalidData(
            "Frame upload settlement requires a tracked submission of encoded copies");
    }
    std::lock_guard lock(state_->mutex);
    std::uint64_t footprint = 0;
    for (const auto& range : state_->stagingRingRecords) {
        if (range.reservation == work->reservation && !range.submitted)
            footprint += range.size;
    }
    if (footprint != work->footprint) {
        return MakeInvalidData("Frame upload reservation is incomplete");
    }
    for (auto& range : state_->stagingRingRecords) {
        if (range.reservation == work->reservation) {
            range.retireToken = token;
            range.submitted = true;
        }
    }
    auto& diagnostics = state_->uploadSubmissionDiagnostics;
    if (state_->lastFrameUploadFrontier != token.frontier) {
        ++diagnostics.frameUploadSubmissionCount;
        state_->lastFrameUploadFrontier = token.frontier;
    }
    diagnostics.frameCopyOperationCount += work->copies.size();
    diagnostics.frameCopyBytes += footprint;
    diagnostics.stagingCopyOperationCount += work->copies.size();
    diagnostics.stagingCopyBytes += footprint;
    work->reservation = 0;
    plan.impl_.reset();
    return Result<void>::Ok();
}

void Runtime::CancelFrameUploads(FrameUploadPlan&& plan) noexcept {
    if (plan.impl_ && plan.impl_->owner.lock() == state_)
        plan.impl_.reset();
}

auto Runtime::SubmitStagingUploads(std::span<const StagingUpload> uploads,
                                   std::span<const UploadTicket> tickets, const char* operation,
                                   const char* stagingName) -> Result<UploadBatchCompletion> {
    const auto fail = [&](Error error, std::string context) {
        return Result<UploadBatchCompletion>::Err(WithFailedStagedUploads(
            std::move(error).WithContext(std::move(context)), FailStagedUploads(tickets)));
    };
    if (std::this_thread::get_id() != state_->ownerThread)
        return fail(Error{ErrorCode::InvalidState, "Blocking upload requires the render owner",
                          ErrorSubsystem::Rendering},
                    operation);

    const auto limit = state_->stagingRingCapacityBytes;
    std::uint64_t bytes = 0;
    for (const auto& upload : uploads) {
        const auto size = upload.target.byteSize;
        if (size > (std::numeric_limits<std::uint64_t>::max)() - bytes)
            return fail(Error{ErrorCode::InvalidData, "Upload byte count overflows",
                              ErrorSubsystem::Rendering},
                        operation);
        bytes += size;
        const auto minimum =
            upload.target.kind == UploadResourceKind::Buffer ? 4U : upload.layout.copyRowPitch;
        if (minimum > limit)
            return fail(Error{ErrorCode::OutOfMemory,
                              "Upload staging cannot hold one copy unit: required=" +
                                  std::to_string(minimum) + " capacity=" + std::to_string(limit),
                              ErrorSubsystem::Rendering},
                        operation);
    }
    auto staging = EnsureStagingBuffer();
    if (staging.IsErr())
        return fail(std::move(staging).TakeError(),
                    std::string(operation) + ": staging creation failed");
    StagingChunk chunk{*state_, operation, stagingName};
    auto submitted = [&]() -> Result<void> {
        for (const auto& upload : uploads) {
            DUCT_TRY_ASSIGN(const auto aligned, upload.Alignment(*state_));
            if (upload.target.kind == UploadResourceKind::Buffer) {
                DUCT_TRY(chunk.AddBuffer(upload, aligned));
            } else {
                DUCT_TRY(chunk.AddTexture(upload, aligned));
            }
        }
        return chunk.Flush();
    }();
    const auto& completed = chunk.diagnostics;
    {
        std::lock_guard lock(state_->mutex);
        auto& diagnostics = state_->uploadSubmissionDiagnostics;
        diagnostics.stagingCopyOperationCount += completed.stagingCopyOperationCount;
        diagnostics.stagingCopyBytes += completed.stagingCopyBytes;
        diagnostics.blockingSubmissionCount += completed.blockingSubmissionCount;
        diagnostics.blockingSubmissionNanoseconds += completed.blockingSubmissionNanoseconds;
        diagnostics.blockingWaitNanoseconds += completed.blockingWaitNanoseconds;
        diagnostics.maxCopyOperationsPerSubmission =
            (std::max)(diagnostics.maxCopyOperationsPerSubmission,
                       completed.maxCopyOperationsPerSubmission);
    }
    if (submitted.IsErr())
        return Result<UploadBatchCompletion>::Err(
            WithFailedStagedUploads(std::move(submitted).TakeError(), FailStagedUploads(tickets)));
    auto resident = PublishBlockingUploads(tickets);
    if (resident.IsErr())
        return fail(std::move(resident).TakeError(), operation);
    return Result<UploadBatchCompletion>::Ok(
        {.copyOperationCount = completed.stagingCopyOperationCount, .uploadedBytes = bytes});
}

auto Runtime::SubmitUploadBatch(UploadBatch& batch) -> Result<UploadBatchCompletion> {
    DUCT_TRY(ValidateOpenUploadBatch(batch, "GpuRuntime::SubmitUploadBatch"));
    auto& pending = *batch.impl_;
    if (pending.copies.empty()) {
        pending.state = UploadBatchState::Submitted;
        return Result<UploadBatchCompletion>::Ok({});
    }

    pending.tickets.reserve(pending.copies.size());
    for (const auto& upload : pending.copies) {
        auto ticket = StageBlockingUpload({.path = UploadPath::StagingCopy,
                                           .target = upload.target,
                                           .size = upload.target.byteSize,
                                           .debugName = "gpu_runtime_upload_batch"});
        if (ticket.IsErr()) {
            auto cleanup = FailStagedUploads(pending.tickets);
            pending.ClearCopies();
            pending.state = UploadBatchState::Failed;
            return Result<UploadBatchCompletion>::Err(
                WithFailedStagedUploads(std::move(ticket).TakeError(), std::move(cleanup)));
        }
        pending.tickets.push_back(ticket.Unwrap());
    }

    auto result = SubmitStagingUploads(
        pending.copies, pending.tickets, "GpuRuntime::SubmitUploadBatch",
        pending.debugName.empty() ? "gpu_runtime_upload_batch_staging" : pending.debugName.c_str());
    pending.state = result.IsOk() ? UploadBatchState::Submitted : UploadBatchState::Failed;
    pending.ClearCopies();
    if (result.IsOk())
        result.Unwrap().tickets = pending.tickets;
    return result;
}

auto Runtime::AbortUploadBatch(UploadBatch& batch) -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::AbortUploadBatch");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    if (!batch.impl_ || batch.impl_->ownerIdentity != state_.get()) {
        return MakeInvalidData("GpuRuntime::AbortUploadBatch: batch belongs to another runtime");
    }
    if (batch.impl_->state != UploadBatchState::Open) {
        return MakeInvalidData("GpuRuntime::AbortUploadBatch: batch is not open");
    }
    batch.impl_->ClearCopies();
    batch.impl_->state = UploadBatchState::Aborted;
    return Result<void>::Ok();
}

auto Runtime::ConsumeUploadBatch(UploadBatch& batch) -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::ConsumeUploadBatch");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    if (!batch.impl_ || batch.impl_->ownerIdentity != state_.get()) {
        return MakeInvalidData("GpuRuntime::ConsumeUploadBatch: batch belongs to another runtime");
    }
    if (batch.impl_->state != UploadBatchState::Submitted) {
        return MakeInvalidData("GpuRuntime::ConsumeUploadBatch: batch is not submitted");
    }
    std::lock_guard lock(state_->mutex);
    return ValidateAndApplyUploadTicketsLocked(
        *state_, batch.impl_->tickets,
        "GpuRuntime::ConsumeUploadBatch: ticket is not resident and published",
        [](const auto& record) {
            return record.state == TicketState::Resident && record.targetResidencyPublished;
        },
        [](auto& state, auto& record) {
            record.state = TicketState::Consumed;
            QueueReusableUpload(state, record);
        });
}

auto Runtime::StageUpload(const UploadDesc& desc) -> Result<UploadTicket> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::StageUpload");
    if (stateValidation.IsErr()) {
        return StateError<UploadTicket>(std::move(stateValidation));
    }
    DUCT_TRY(ValidateUploadTarget(desc));

    std::lock_guard lock(state_->mutex);
    if (desc.path == UploadPath::DirectWriteDeviceLocalHostVisible && desc.target.resident) {
        if (desc.target.lastUse.IsEmpty() ||
            desc.target.lastUse.deviceGeneration != state_->device->QueueDeviceGeneration()) {
            return Result<UploadTicket>::Err(
                ErrorCode::InvalidData,
                "GpuUploadTicket: direct-write update requires explicit last-use progress; use "
                "StagingCopy or a per-frame/ring-buffered update path",
                duct::ErrorSubsystem::Rendering);
        }
        if (!state_->device->IsFrontierRetired(desc.target.lastUse)) {
            return Result<UploadTicket>::Err(
                ErrorCode::InvalidData,
                "GpuUploadTicket: direct-write update requires retired last-use progress; use "
                "StagingCopy or a per-frame/ring-buffered update path",
                duct::ErrorSubsystem::Rendering);
        }
    }

    const bool usesStagingRing = desc.path == UploadPath::StagingCopy;
    StagingSpan stagingSpan;
    std::uint64_t stagingAllocatedBytes = 0;
    if (usesStagingRing) {
        const std::uint64_t alignment = (std::max)(state_->stagingRingAlignment, desc.alignment);
        const auto padding = (alignment - desc.size % alignment) % alignment;
        const auto cap = state_->stagingRingCapacityBytes;
        if (desc.size > cap || padding > cap - desc.size) {
            return Result<UploadTicket>::Err(ErrorCode::OutOfMemory,
                                             "Aligned upload reservation exceeds staging capacity",
                                             ErrorSubsystem::Rendering);
        }
        stagingAllocatedBytes = desc.size + padding;
        std::uint64_t largest = 0;
        stagingSpan = FindStagingSpanLocked(*state_, alignment, stagingAllocatedBytes, largest);
        if (stagingSpan.size == 0) {
            RecordStagingBackpressureLocked(*state_, stagingAllocatedBytes, largest,
                                            desc.debugName);
            return Result<UploadTicket>::Err(
                ErrorCode::OutOfMemory,
                StagingRingFullMessage(cap, StagingRingInFlightBytes(*state_),
                                       stagingAllocatedBytes, ActiveStagingFrontier(*state_)),
                ErrorSubsystem::Rendering);
        }
    }

    std::uint32_t index = 0;
    std::uint32_t generation = 1;
    if (!state_->freeUploadIndices.empty()) {
        index = state_->freeUploadIndices.back();
        state_->freeUploadIndices.pop_back();
        generation = state_->uploads[index].ticket.generation + 1;
    } else {
        index = static_cast<std::uint32_t>(state_->uploads.size());
    }
    State::UploadRecord record;
    record.ticket = UploadTicket{.index = index, .generation = generation};
    record.path = desc.path;
    record.state = TicketState::Staged;
    record.target = desc.target;
    record.size = desc.size;
    record.ownershipTransfer = desc.ownershipTransfer;
    record.debugName = desc.debugName;

    if (desc.path == UploadPath::DirectWriteDeviceLocalHostVisible &&
        desc.mappingCoherency == rhi::GpuMappingCoherency::ExplicitFlushRequired) {
        const auto [flushOffset, flushSize] =
            ComputeVisibilityRange(desc.target.byteOffset, desc.size,
                                   state_->device->GetFeatureProfile().limits.nonCoherentAtomSize);
        record.flushRequired = true;
        record.flushOffset = flushOffset;
        record.flushSize = flushSize;
    }

    if (index < state_->uploads.size()) {
        state_->uploads[index] = record;
    } else {
        state_->uploads.push_back(record);
    }
    if (usesStagingRing) {
        State::StagingRingRecord ringRecord;
        ringRecord.ticket = record.ticket;
        ringRecord.offset = stagingSpan.offset;
        ringRecord.size = stagingAllocatedBytes;
        ReserveStagingSpanLocked(*state_, ringRecord, stagingSpan.wrapped);
    }
    return Result<UploadTicket>::Ok(record.ticket);
}

auto Runtime::StageUpload(UploadPath path, std::uint64_t size, const char* debugName)
    -> Result<UploadTicket> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::StageUpload");
    if (stateValidation.IsErr()) {
        return StateError<UploadTicket>(std::move(stateValidation));
    }
    return StageUpload(UploadDesc{
        .path = path,
        .target = ResourceSubrange{.kind = UploadResourceKind::Buffer, .byteSize = size},
        .size = size,
        .debugName = debugName,
    });
}

auto Runtime::UploadBuffer(const BufferUploadRequest& request) -> Result<UploadTicket> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::UploadBuffer");
    if (stateValidation.IsErr()) {
        return StateError<UploadTicket>(std::move(stateValidation));
    }
    if (!request.dst.IsValid()) {
        return Result<UploadTicket>::Err(ErrorCode::InvalidData,
                                         "GpuRuntime::UploadBuffer: invalid buffer handle",
                                         duct::ErrorSubsystem::Rendering);
    }
    if (request.data.empty()) {
        return Result<UploadTicket>::Err(ErrorCode::InvalidData,
                                         "GpuRuntime::UploadBuffer: data must not be empty",
                                         duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(const auto info, state_->device->GetBufferInfo(request.dst),
                    "GpuRuntime::UploadBuffer: buffer info query failed");
    DUCT_TRY(ValidateBufferUpload(request, info));
    const auto target = BufferTarget(request);
    const auto uploadSize = target.byteSize;

    if (info.memoryUsage == rhi::MemoryUsage::CpuToGpu) {
        auto ticketResult = StageUpload(UploadDesc{
            .path = UploadPath::DirectWriteDeviceLocalHostVisible,
            .target = target,
            .size = uploadSize,
            .debugName = request.debugName,
        });
        if (ticketResult.IsErr()) {
            return ticketResult;
        }
        const auto ticket = ticketResult.Unwrap();
        auto writeResult =
            state_->device->WriteBuffer(request.dst, request.dstOffset, request.data);
        if (writeResult.IsErr()) {
            auto cleanup = FailStagedUploads(std::span{&ticket, 1});
            return Result<UploadTicket>::Err(WithFailedStagedUploads(
                std::move(writeResult)
                    .TakeError()
                    .WithContext("GpuRuntime::UploadBuffer: direct write failed"),
                std::move(cleanup)));
        }
        auto residentResult =
            MarkUploadResident(ticket, UploadVisibilityProof{.directWriteVisible = true});
        if (residentResult.IsErr()) {
            auto cleanup = FailStagedUploads(std::span{&ticket, 1});
            return Result<UploadTicket>::Err(
                WithFailedStagedUploads(std::move(residentResult).TakeError(), std::move(cleanup)));
        }
        {
            std::lock_guard lock(state_->mutex);
            ++state_->uploadSubmissionDiagnostics.directWriteOperationCount;
            state_->uploadSubmissionDiagnostics.directWriteBytes += uploadSize;
        }
        return Result<UploadTicket>::Ok(ticket);
    }

    if (info.memoryUsage != rhi::MemoryUsage::GpuOnly) {
        return Result<UploadTicket>::Err(
            ErrorCode::InvalidData,
            "GpuRuntime::UploadBuffer: destination memory usage is not uploadable",
            duct::ErrorSubsystem::Rendering);
    }

    const StagingUpload upload{.target = target, .source = request.data};
    return UploadStaged(upload, request.debugName, "GpuRuntime::UploadBuffer",
                        "gpu_runtime_buffer_upload_staging");
}

auto Runtime::UploadTexture2D(const TextureUploadRequest& request) -> Result<UploadTicket> {
    DUCT_TRY(ValidateRuntimeState(state_, "GpuRuntime::UploadTexture2D"));
    DUCT_TRY_ASSIGN(const auto upload, PrepareTextureUpload(request, false));
    return UploadStaged(upload, request.debugName, "GpuRuntime::UploadTexture2D",
                        "gpu_runtime_texture_upload_staging");
}

auto Runtime::UploadStaged(const StagingUpload& upload, const char* debugName,
                           const char* operation, const char* stagingName) -> Result<UploadTicket> {
    DUCT_TRY_ASSIGN(const auto ticket, StageBlockingUpload({.path = UploadPath::StagingCopy,
                                                            .target = upload.target,
                                                            .size = upload.target.byteSize,
                                                            .debugName = debugName}));
    DUCT_TRY(
        SubmitStagingUploads(std::span{&upload, 1}, std::span{&ticket, 1}, operation, stagingName)
            .Map([](auto) {}));
    return Result<UploadTicket>::Ok(ticket);
}

auto Runtime::AdvanceUploadSubmittedFromWorker(UploadTicket /*ticket*/,
                                               rhi::GpuRetirementToken /*token*/) -> Result<void> {
    auto stateValidation =
        ValidateRuntimeState(state_, "GpuRuntime::AdvanceUploadSubmittedFromWorker");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    return Result<void>::Err(ErrorCode::InvalidData,
                             "GpuUploadTicket: Submitted advancement is render-owner-only",
                             duct::ErrorSubsystem::Rendering);
}

auto Runtime::AdvanceUploadSubmittedByRenderOwner(UploadTicket ticket,
                                                  rhi::GpuRetirementToken token) -> Result<void> {
    auto stateValidation =
        ValidateRuntimeState(state_, "GpuRuntime::AdvanceUploadSubmittedByRenderOwner");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    if (!token.IsValid() ||
        token.frontier.deviceGeneration != state_->device->QueueDeviceGeneration()) {
        return MakeInvalidData("GpuUploadTicket: retirement token must be valid");
    }

    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->uploads.size()) {
        return MakeInvalidDataHandle("GpuUploadTicket");
    }
    auto& record = state_->uploads[ticket.index];
    if (!(record.ticket == ticket) || record.state != TicketState::Staged) {
        return MakeInvalidData("GpuUploadTicket: upload must be Staged before submit");
    }

    record.retireToken = token;
    record.state = TicketState::Submitted;
    const auto ringRecord = FindStagingRingRecordLocked(*state_, ticket);
    if (ringRecord != state_->stagingRingRecords.end()) {
        ringRecord->retireToken = token;
        ringRecord->submitted = true;
    }
    return Result<void>::Ok();
}

auto Runtime::MarkUploadResident(UploadTicket ticket, const UploadVisibilityProof& proof)
    -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::MarkUploadResident");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->uploads.size()) {
        return MakeInvalidDataHandle("GpuUploadTicket");
    }
    auto& record = state_->uploads[ticket.index];
    if (!(record.ticket == ticket)) {
        return MakeInvalidDataHandle("GpuUploadTicket");
    }
    if (record.path == UploadPath::DirectWriteDeviceLocalHostVisible &&
        record.state == TicketState::Staged) {
        if (!proof.directWriteVisible) {
            return MakeInvalidData(
                "GpuUploadTicket: direct-write upload requires visibility proof");
        }
        if (record.flushRequired) {
            const std::uint64_t proofEnd = proof.flushOffset + proof.flushSize;
            const std::uint64_t requiredEnd = record.flushOffset + record.flushSize;
            if (!proof.nonCoherentRangeFlushed || proofEnd < proof.flushOffset ||
                proof.flushOffset > record.flushOffset || proofEnd < requiredEnd) {
                return MakeInvalidData(
                    "GpuUploadTicket: direct-write flush proof does not cover required range");
            }
        }
        record.state = TicketState::Resident;
        record.targetResidencyPublished = true;
        return Result<void>::Ok();
    }
    if (record.path == UploadPath::StagingCopy && record.state == TicketState::Staged) {
        if (!proof.synchronousCopyComplete) {
            return MakeInvalidData(
                "GpuUploadTicket: staging upload requires synchronous copy completion or GPU "
                "retirement proof");
        }
        record.state = TicketState::Resident;
        record.targetResidencyPublished = true;
        ReleaseStagingRingRecordLocked(*state_, ticket);
        return Result<void>::Ok();
    }
    if (record.state != TicketState::Submitted && record.state != TicketState::WaitingForGpu) {
        return MakeInvalidData("GpuUploadTicket: upload is not waiting for GPU progress");
    }
    if (!state_->device->IsFrontierRetired(record.retireToken.frontier)) {
        if (record.state == TicketState::Submitted) {
            record.state = TicketState::WaitingForGpu;
        }
        return MakeInvalidData("GpuUploadTicket: upload is not retired by GPU progress");
    }
    if (!proof.gpuRetirementComplete) {
        return MakeInvalidData("GpuUploadTicket: staging upload requires retired GPU proof");
    }

    record.state = TicketState::Resident;
    record.targetResidencyPublished = true;
    ReleaseStagingRingRecordLocked(*state_, ticket);
    return Result<void>::Ok();
}

auto Runtime::GetUploadState(UploadTicket ticket) const -> Result<TicketState> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::GetUploadState");
    if (stateValidation.IsErr()) {
        return StateError<TicketState>(std::move(stateValidation));
    }
    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->uploads.size()) {
        return Result<TicketState>::Err(ErrorCode::InvalidData,
                                        "GpuUploadTicket: stale or invalid handle",
                                        duct::ErrorSubsystem::Rendering);
    }
    const auto& record = state_->uploads[ticket.index];
    if (!(record.ticket == ticket)) {
        return Result<TicketState>::Err(ErrorCode::InvalidData,
                                        "GpuUploadTicket: stale or invalid handle",
                                        duct::ErrorSubsystem::Rendering);
    }
    return Result<TicketState>::Ok(record.state);
}

auto Runtime::GetUploadInfo(UploadTicket ticket) const -> Result<UploadTicketInfo> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::GetUploadInfo");
    if (stateValidation.IsErr()) {
        return StateError<UploadTicketInfo>(std::move(stateValidation));
    }
    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->uploads.size()) {
        return Result<UploadTicketInfo>::Err(ErrorCode::InvalidData,
                                             "GpuUploadTicket: stale or invalid handle",
                                             duct::ErrorSubsystem::Rendering);
    }
    const auto& record = state_->uploads[ticket.index];
    if (!(record.ticket == ticket)) {
        return Result<UploadTicketInfo>::Err(ErrorCode::InvalidData,
                                             "GpuUploadTicket: stale or invalid handle",
                                             duct::ErrorSubsystem::Rendering);
    }
    std::uint64_t stagingOffset = 0;
    std::uint64_t stagingAllocatedBytes = 0;
    const auto ringRecord = FindStagingRingRecordLocked(*state_, ticket);
    if (ringRecord != state_->stagingRingRecords.end()) {
        stagingOffset = ringRecord->offset;
        stagingAllocatedBytes = ringRecord->size;
    }
    return Result<UploadTicketInfo>::Ok(UploadTicketInfo{
        .ticket = record.ticket,
        .path = record.path,
        .state = record.state,
        .target = record.target,
        .size = record.size,
        .stagingOffset = stagingOffset,
        .stagingAllocatedBytes = stagingAllocatedBytes,
        .flushRequired = record.flushRequired,
        .flushOffset = record.flushOffset,
        .flushSize = record.flushSize,
        .targetResidencyPublished = record.targetResidencyPublished,
        .ownershipTransfer = record.ownershipTransfer,
    });
}

auto Runtime::ConsumeUpload(UploadTicket ticket) -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::ConsumeUpload");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->uploads.size()) {
        return MakeInvalidDataHandle("GpuUploadTicket");
    }
    auto& record = state_->uploads[ticket.index];
    if (!(record.ticket == ticket)) {
        return MakeInvalidDataHandle("GpuUploadTicket");
    }
    if (record.state != TicketState::Resident) {
        return MakeInvalidData("GpuUploadTicket: upload must be Resident before consume");
    }
    record.state = TicketState::Consumed;
    QueueReusableUpload(*state_, record);
    return Result<void>::Ok();
}

auto Runtime::FailUpload(UploadTicket ticket) -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::FailUpload");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->uploads.size()) {
        return MakeInvalidDataHandle("GpuUploadTicket");
    }
    auto& record = state_->uploads[ticket.index];
    if (!(record.ticket == ticket)) {
        return MakeInvalidDataHandle("GpuUploadTicket");
    }
    if (record.state == TicketState::Resident || record.targetResidencyPublished) {
        return MakeInvalidData("GpuUploadTicket: resident upload cannot be failed");
    }
    FailUploadRecordLocked(*state_, record);
    return Result<void>::Ok();
}

auto Runtime::ValidateTextureUploadLayout(const TextureUploadLayoutDesc& desc) const
    -> Result<TextureUploadLayoutInfo> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::ValidateTextureUploadLayout");
    if (stateValidation.IsErr()) {
        return StateError<TextureUploadLayoutInfo>(std::move(stateValidation));
    }
    if (desc.width == 0 || desc.height == 0 || desc.depth == 0) {
        return Result<TextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: width/height/depth must be > 0",
            duct::ErrorSubsystem::Rendering);
    }
    const auto block = rhi::FormatBlockLayout(desc.format);
    if ((desc.blockCompressed && !block.compressed) ||
        (desc.blockWidth != 0 && desc.blockWidth != block.blockWidth) ||
        (desc.blockHeight != 0 && desc.blockHeight != block.blockHeight) ||
        (desc.bytesPerBlock != 0 && desc.bytesPerBlock != block.bytesPerBlock)) {
        return Result<TextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData,
            "GpuTextureUploadLayout: block-compressed metadata disagrees with the format",
            duct::ErrorSubsystem::Rendering);
    }
    auto bppResult = UploadBytesPerBlock(desc.format);
    if (bppResult.IsErr()) {
        return Result<TextureUploadLayoutInfo>::Err(std::move(bppResult).TakeError());
    }
    const std::uint64_t bytesPerBlock = bppResult.Unwrap();
    if (desc.width > (std::numeric_limits<std::uint64_t>::max)() / bytesPerBlock) {
        return Result<TextureUploadLayoutInfo>::Err(ErrorCode::InvalidData,
                                                    "GpuTextureUploadLayout: row pitch overflow",
                                                    duct::ErrorSubsystem::Rendering);
    }

    const auto& limits = state_->device->GetFeatureProfile().limits;
    const std::uint64_t tightRowPitch = block.RowBytes(desc.width);
    const std::uint64_t rowPitch = desc.rowPitch == 0 ? tightRowPitch : desc.rowPitch;
    if (rowPitch < tightRowPitch) {
        return Result<TextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: rowPitch is smaller than tight row",
            duct::ErrorSubsystem::Rendering);
    }
    if (rowPitch > (std::numeric_limits<std::uint64_t>::max)() / block.Rows(desc.height)) {
        return Result<TextureUploadLayoutInfo>::Err(ErrorCode::InvalidData,
                                                    "GpuTextureUploadLayout: slice pitch overflow",
                                                    duct::ErrorSubsystem::Rendering);
    }
    const std::uint64_t minSlicePitch = rowPitch * block.Rows(desc.height);
    const std::uint64_t slicePitch = desc.slicePitch == 0 ? minSlicePitch : desc.slicePitch;
    if (slicePitch < minSlicePitch) {
        return Result<TextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: slicePitch is smaller than rows",
            duct::ErrorSubsystem::Rendering);
    }
    if (slicePitch > (std::numeric_limits<std::uint64_t>::max)() / desc.depth) {
        return Result<TextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: required size overflow",
            duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(const auto rowAlignment,
                    CombinedAlignment({bytesPerBlock, limits.textureUploadRowPitchAlignment,
                                       limits.bufferCopyRowPitchAlignment}));
    if (rowAlignment > 1 &&
        tightRowPitch > (std::numeric_limits<std::uint64_t>::max)() - (rowAlignment - 1U)) {
        return Result<TextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: copy row pitch overflow",
            duct::ErrorSubsystem::Rendering);
    }
    const std::uint64_t copyRowPitch = AlignUp(tightRowPitch, rowAlignment);
    if (copyRowPitch > (std::numeric_limits<std::uint64_t>::max)() / block.Rows(desc.height)) {
        return Result<TextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: copy slice pitch overflow",
            duct::ErrorSubsystem::Rendering);
    }
    const std::uint64_t copySlicePitch = copyRowPitch * block.Rows(desc.height);
    if (copySlicePitch > (std::numeric_limits<std::uint64_t>::max)() / desc.depth) {
        return Result<TextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: copy required size overflow",
            duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(
        const auto copyOffsetAlignment,
        CombinedAlignment({state_->stagingRingAlignment, 4, bytesPerBlock,
                           limits.textureUploadOffsetAlignment, limits.bufferCopyOffsetAlignment}));
    return Result<TextureUploadLayoutInfo>::Ok(TextureUploadLayoutInfo{
        .rowPitch = rowPitch,
        .slicePitch = slicePitch,
        .requiredBytes = slicePitch * desc.depth,
        .copyRowPitch = copyRowPitch,
        .copySlicePitch = copySlicePitch,
        .copyRequiredBytes = copySlicePitch * desc.depth,
        .copyOffsetAlignment = copyOffsetAlignment,
        .requiresStagingRepack = rowPitch != copyRowPitch || slicePitch != copySlicePitch,
    });
}

} // namespace duct::gpu_runtime
