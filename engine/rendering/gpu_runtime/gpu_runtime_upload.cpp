#include "engine/core/error/result_macros.h"
#include "engine/rendering/gpu_runtime/gpu_runtime_internal.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <type_traits>
#include <variant>
#include <vector>

namespace duct::gpu_runtime {

namespace {

[[nodiscard]] auto BuildTextureUploadStagingData(const TextureUploadLayoutInfo& layout,
                                                 std::uint64_t rowCopyBytes, std::uint32_t height,
                                                 std::uint32_t depth,
                                                 std::span<const std::byte> source)
    -> Result<std::vector<std::byte>> {
    if (!layout.requiresStagingRepack) {
        return Result<std::vector<std::byte>>::Ok({});
    }
    if (layout.copyRequiredBytes >
        static_cast<std::uint64_t>((std::numeric_limits<std::size_t>::max)())) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData,
            "GpuRuntime::UploadTexture2D: staging repack size exceeds addressable memory",
            duct::ErrorSubsystem::Rendering);
    }

    std::vector<std::byte> staging(static_cast<std::size_t>(layout.copyRequiredBytes),
                                   std::byte{0});
    const auto rowBytes = static_cast<std::size_t>(rowCopyBytes);
    for (std::uint32_t slice = 0; slice < depth; ++slice) {
        for (std::uint32_t row = 0; row < height; ++row) {
            const std::uint64_t sourceOffset =
                static_cast<std::uint64_t>(slice) * layout.slicePitch +
                static_cast<std::uint64_t>(row) * layout.rowPitch;
            const std::uint64_t stagingOffset =
                static_cast<std::uint64_t>(slice) * layout.copySlicePitch +
                static_cast<std::uint64_t>(row) * layout.copyRowPitch;
            std::copy_n(source.data() + static_cast<std::size_t>(sourceOffset), rowBytes,
                        staging.data() + static_cast<std::size_t>(stagingOffset));
        }
    }
    return Result<std::vector<std::byte>>::Ok(std::move(staging));
}

// Cleanup set for a staging submission that owns exactly one ticket.
[[nodiscard]] auto SingleTicketSpan(const UploadTicket& ticket) noexcept
    -> std::span<const UploadTicket> {
    return std::span<const UploadTicket>(&ticket, 1);
}

} // namespace

// Shared staging submission for the staging-copy call sites: creates the staging buffer, writes
// the caller-prepared bytes, runs `issueCopy`, and destroys the buffer. On any failure the staged
// tickets are failed and their cleanup error is attached to the primary error. `issueCopy` returns
// the copy operation count reported by the device.
template <typename CopyFn>
auto Runtime::SubmitStagingCopy(const StagingCopyRequest& request,
                                std::span<const UploadTicket> cleanupTickets, CopyFn&& issueCopy)
    -> Result<std::uint64_t> {
    const auto failSubmission = [&](Error&& primary, std::string primaryContext) {
        return Result<std::uint64_t>::Err(
            WithFailedStagedUploads(std::move(primary).WithContext(std::move(primaryContext)),
                                    FailStagedUploads(cleanupTickets)));
    };

    const rhi::BufferDesc stagingDesc{
        .size = request.stagingSize,
        .usage = rhi::BufferUsage::TransferSrc,
        .memoryUsage = rhi::MemoryUsage::CpuToGpu,
        .debugName = request.stagingDebugName,
    };
    auto stagingResult = [&]() -> Result<rhi::BufferHandle> {
        if (state_->uploadStagingAllocationProbe)
            DUCT_TRY(state_->uploadStagingAllocationProbe(stagingDesc));
        return state_->device->CreateBuffer(stagingDesc);
    }();
    if (stagingResult.IsErr()) {
        return failSubmission(std::move(stagingResult).TakeError(), request.stagingCreateContext);
    }
    const auto staging = stagingResult.Unwrap();

    auto writeResult = state_->device->WriteBuffer(staging, 0, request.stagingBytes);
    if (writeResult.IsErr()) {
        state_->device->DestroyBuffer(staging);
        return failSubmission(std::move(writeResult).TakeError(),
                              std::string(request.operation) + ": staging write failed");
    }

    const auto copyStart = std::chrono::steady_clock::now();
    auto copyResult = issueCopy(staging);
    const auto copyEnd = std::chrono::steady_clock::now();
    state_->device->DestroyBuffer(staging);
    if (copyResult.IsErr()) {
        return failSubmission(std::move(copyResult).TakeError(),
                              std::string(request.operation) + ": copy failed");
    }
    const auto copyOperationCount = copyResult.Unwrap();
    {
        std::lock_guard lock(state_->mutex);
        state_->uploadSubmissionDiagnostics.stagingCopyOperationCount += copyOperationCount;
        state_->uploadSubmissionDiagnostics.stagingCopyBytes += request.stagingCopyBytes;
        ++state_->uploadSubmissionDiagnostics.blockingSubmissionCount;
        state_->uploadSubmissionDiagnostics.blockingSubmissionNanoseconds +=
            static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(copyEnd - copyStart).count());
        state_->uploadSubmissionDiagnostics.maxCopyOperationsPerSubmission =
            (std::max)(state_->uploadSubmissionDiagnostics.maxCopyOperationsPerSubmission,
                       copyOperationCount);
    }
    return Result<std::uint64_t>::Ok(copyOperationCount);
}

struct UploadBatch::Impl {
    struct PendingBuffer {
        rhi::BufferHandle dst{};
        std::uint64_t dstOffset = 0;
        std::vector<std::byte> bytes{};
        ResourceSubrange target{};
    };

    struct PendingTexture {
        rhi::TextureHandle dst{};
        rhi::BufferTextureCopyRegion region{};
        std::vector<std::byte> bytes{};
        ResourceSubrange target{};
    };

    using PendingCopy = std::variant<PendingBuffer, PendingTexture>;

    UploadBatchState state = UploadBatchState::Open;
    const void* ownerIdentity = nullptr;
    std::string debugName{};
    std::vector<PendingCopy> copies{};
    std::vector<UploadTicket> tickets{};
};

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

auto Runtime::QueueUpload(UploadBatch& batch, const BufferUploadRequest& request) -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::QueueUpload(buffer)");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    if (!batch.impl_ || batch.impl_->ownerIdentity != state_.get()) {
        return MakeInvalidData("GpuRuntime::QueueUpload: batch belongs to another runtime");
    }
    if (batch.impl_->state != UploadBatchState::Open) {
        return MakeInvalidData("GpuRuntime::QueueUpload: batch is not open");
    }
    if (!request.dst.IsValid() || request.data.empty()) {
        return MakeInvalidData(
            "GpuRuntime::QueueUpload: buffer handle and non-empty data are required");
    }
    if (request.data.size() > state_->stagingRingCapacityBytes) {
        return Result<void>::Err(
            ErrorCode::OutOfMemory,
            "GpuRuntime::QueueUpload: one buffer upload exceeds staging capacity; batch splitting "
            "is unsupported",
            duct::ErrorSubsystem::Rendering);
    }
    if (request.dstOffset > (std::numeric_limits<std::uint64_t>::max)() - request.data.size()) {
        return MakeInvalidData("GpuRuntime::QueueUpload: buffer range overflows");
    }
    auto infoResult = state_->device->GetBufferInfo(request.dst);
    if (infoResult.IsErr()) {
        return duct::PropagateError(std::move(infoResult).TakeError(),
                                    "GpuRuntime::QueueUpload: buffer info query failed");
    }
    const auto info = infoResult.Unwrap();
    if (info.memoryUsage != rhi::MemoryUsage::GpuOnly) {
        return MakeInvalidData(
            "GpuRuntime::QueueUpload: upload batches require GpuOnly destinations");
    }
    if (!rhi::HasAnyFlag(info.usage, rhi::BufferUsage::TransferDst)) {
        return MakeInvalidData(
            "GpuRuntime::QueueUpload: buffer destination must include TransferDst");
    }
    if (request.dstOffset + request.data.size() > info.size) {
        return MakeInvalidData("GpuRuntime::QueueUpload: upload exceeds buffer size");
    }

    UploadBatch::Impl::PendingBuffer pending{
        .dst = request.dst,
        .dstOffset = request.dstOffset,
        .bytes = std::vector<std::byte>(request.data.begin(), request.data.end()),
        .target =
            ResourceSubrange{
                .kind = UploadResourceKind::Buffer,
                .buffer = request.dst,
                .byteOffset = request.dstOffset,
                .byteSize = static_cast<std::uint64_t>(request.data.size()),
            },
    };
    batch.impl_->copies.emplace_back(std::move(pending));
    return Result<void>::Ok();
}

auto Runtime::QueueUpload(UploadBatch& batch, const TextureUploadRequest& request) -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::QueueUpload(texture)");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    if (!batch.impl_ || batch.impl_->ownerIdentity != state_.get()) {
        return MakeInvalidData("GpuRuntime::QueueUpload: batch belongs to another runtime");
    }
    if (batch.impl_->state != UploadBatchState::Open) {
        return MakeInvalidData("GpuRuntime::QueueUpload: batch is not open");
    }
    if (!request.dst.IsValid() || request.data.empty()) {
        return MakeInvalidData(
            "GpuRuntime::QueueUpload: texture handle and non-empty data are required");
    }

    auto textureInfoResult = state_->device->GetTextureInfo(request.dst);
    if (textureInfoResult.IsErr()) {
        return duct::PropagateError(std::move(textureInfoResult).TakeError(),
                                    "GpuRuntime::QueueUpload: texture info query failed");
    }
    const auto textureInfo = textureInfoResult.Unwrap();
    if (!rhi::HasAnyFlag(textureInfo.usage, rhi::TextureUsage::TransferDst)) {
        return MakeInvalidData(
            "GpuRuntime::QueueUpload: texture destination must include TransferDst");
    }
    const bool volume = textureInfo.dimension == rhi::TextureDimension::Texture3D;
    if (request.format != textureInfo.format || request.width == 0 || request.height == 0 ||
        request.depth == 0 ||
        (!volume && (request.destinationOffsetZ != 0 || request.depth != 1)) ||
        (volume && request.arrayLayer != 0) || request.mipLevel >= textureInfo.mipLevels ||
        request.arrayLayer >= textureInfo.arrayLayers) {
        return MakeInvalidData("GpuRuntime::QueueUpload: texture upload region is invalid");
    }

    const auto block = rhi::FormatBlockLayout(request.format);
    const auto mipWidth = (std::max)(1U, textureInfo.width >> request.mipLevel);
    const auto mipHeight = (std::max)(1U, textureInfo.height >> request.mipLevel);
    const auto mipDepth = (std::max)(1U, textureInfo.depth >> request.mipLevel);
    if (request.offsetX > mipWidth || request.width > mipWidth - request.offsetX ||
        request.offsetY > mipHeight || request.height > mipHeight - request.offsetY ||
        request.destinationOffsetZ > mipDepth ||
        request.depth > mipDepth - request.destinationOffsetZ ||
        !block.IsRegionAligned(request.offsetX, request.offsetY, request.width, request.height,
                               mipWidth, mipHeight)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Texture upload region exceeds the mip or is not block aligned",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto layoutResult = ValidateTextureUploadLayout(TextureUploadLayoutDesc{
        .format = request.format,
        .width = request.width,
        .height = request.height,
        .depth = request.depth,
        .rowPitch = request.rowPitch,
        .slicePitch = request.slicePitch,
    });
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    auto layout = layoutResult.Unwrap();
    const auto rows = block.Rows(request.height);
    const auto rowCopyBytes = block.RowBytes(request.width);
    const auto readBytes = volume ? (request.depth - 1) * layout.slicePitch +
                                        (rows - 1) * layout.rowPitch + rowCopyBytes
                                  : layout.requiredBytes;
    if (request.data.size() < readBytes) {
        return MakeInvalidData("GpuRuntime::QueueUpload: texture data span is too small");
    }
    if (layout.copyRequiredBytes > state_->stagingRingCapacityBytes) {
        return Result<void>::Err(
            ErrorCode::OutOfMemory,
            "GpuRuntime::QueueUpload: one texture upload exceeds staging capacity; batch splitting "
            "is unsupported",
            duct::ErrorSubsystem::Rendering);
    }
    auto bppResult = UploadBytesPerBlock(request.format);
    if (bppResult.IsErr()) {
        return Result<void>::Err(std::move(bppResult).TakeError());
    }
    layout.requiresStagingRepack |= request.data.size() < layout.copyRequiredBytes;
    auto repacked = BuildTextureUploadStagingData(
        layout, rowCopyBytes, static_cast<std::uint32_t>(rows), request.depth, request.data);
    if (repacked.IsErr()) {
        return Result<void>::Err(std::move(repacked).TakeError());
    }
    auto repackedBytes = std::move(repacked).Unwrap();
    std::vector<std::byte> bytes;
    if (layout.requiresStagingRepack) {
        bytes = std::move(repackedBytes);
    } else {
        bytes.assign(request.data.begin(),
                     request.data.begin() + static_cast<std::size_t>(layout.copyRequiredBytes));
    }

    rhi::BufferTextureCopyRegion region{};
    region.bufferRowLength = layout.copyRowPitch == rowCopyBytes
                                 ? 0
                                 : static_cast<std::uint32_t>(
                                       layout.copyRowPitch / bppResult.Unwrap() * block.blockWidth);
    region.bufferImageHeight =
        layout.copySlicePitch == layout.copyRowPitch * block.Rows(request.height)
            ? 0
            : static_cast<std::uint32_t>(layout.copySlicePitch / layout.copyRowPitch *
                                         block.blockHeight);
    region.subresource =
        rhi::TextureSubresource{.mipLevel = request.mipLevel, .arrayLayer = request.arrayLayer};
    region.offsetX = request.offsetX;
    region.offsetY = request.offsetY;
    region.offsetZ = request.destinationOffsetZ;
    region.width = request.width;
    region.height = request.height;
    region.depth = request.depth;
    batch.impl_->copies.emplace_back(UploadBatch::Impl::PendingTexture{
        .dst = request.dst,
        .region = region,
        .bytes = std::move(bytes),
        .target =
            ResourceSubrange{
                .kind = UploadResourceKind::Texture,
                .texture = request.dst,
                .textureDesc =
                    rhi::TextureDesc{
                        .width = textureInfo.width,
                        .height = textureInfo.height,
                        .depth = textureInfo.depth,
                        .mipLevels = textureInfo.mipLevels,
                        .arrayLayers = textureInfo.arrayLayers,
                        .format = textureInfo.format,
                        .dimension = textureInfo.dimension,
                        .usage = textureInfo.usage,
                        .samples = textureInfo.samples,
                    },
                .subresource =
                    rhi::TextureSubresource{
                        .mipLevel = request.mipLevel,
                        .arrayLayer = request.arrayLayer,
                    },
                .byteSize = layout.copyRequiredBytes,
            },
    });
    return Result<void>::Ok();
}

auto Runtime::StageBatchUpload(const UploadDesc& desc) -> Result<UploadTicket> {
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

auto Runtime::MarkBatchUploadsResident(std::span<const UploadTicket> tickets) -> Result<void> {
    std::lock_guard lock(state_->mutex);
    return ValidateAndApplyUploadTicketsLocked(
        *state_, tickets, "GpuRuntime::MarkBatchUploadsResident: ticket is not batch-staged",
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

auto Runtime::SubmitUploadBatch(UploadBatch& batch) -> Result<UploadBatchCompletion> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::SubmitUploadBatch");
    if (stateValidation.IsErr()) {
        return StateError<UploadBatchCompletion>(std::move(stateValidation));
    }
    if (!batch.impl_ || batch.impl_->ownerIdentity != state_.get()) {
        return Result<UploadBatchCompletion>::Err(
            ErrorCode::InvalidData,
            "GpuRuntime::SubmitUploadBatch: batch belongs to another runtime",
            duct::ErrorSubsystem::Rendering);
    }
    if (batch.impl_->state != UploadBatchState::Open) {
        return Result<UploadBatchCompletion>::Err(
            ErrorCode::InvalidData, "GpuRuntime::SubmitUploadBatch: batch is not open",
            duct::ErrorSubsystem::Rendering);
    }
    if (batch.impl_->copies.empty()) {
        batch.impl_->state = UploadBatchState::Submitted;
        return Result<UploadBatchCompletion>::Ok({});
    }

    const auto bufferAlignment =
        (std::max)(std::uint64_t{1},
                   state_->device->GetFeatureProfile().limits.bufferCopyOffsetAlignment);
    std::vector<std::uint64_t> offsets;
    offsets.reserve(batch.impl_->copies.size());
    std::uint64_t stagingSize = 0;
    std::uint64_t uploadedBytes = 0;
    for (const auto& pending : batch.impl_->copies) {
        auto alignment = bufferAlignment;
        if (const auto* texture = std::get_if<UploadBatch::Impl::PendingTexture>(&pending)) {
            // QueueUpload validated the format; a texture offset must also align to its storage
            // block size.
            const auto texelBytes =
                UploadBytesPerBlock(texture->target.textureDesc.format).Unwrap();
            alignment = (std::max)(alignment, static_cast<std::uint64_t>(texelBytes));
        }
        const auto byteCount = std::visit(
            [](const auto& typed) { return static_cast<std::uint64_t>(typed.bytes.size()); },
            pending);
        if (stagingSize > (std::numeric_limits<std::uint64_t>::max)() - (alignment - 1U)) {
            batch.impl_->state = UploadBatchState::Failed;
            return Result<UploadBatchCompletion>::Err(
                ErrorCode::InvalidData, "GpuRuntime::SubmitUploadBatch: staging offset overflows",
                duct::ErrorSubsystem::Rendering);
        }
        const auto offset = AlignUp(stagingSize, alignment);
        if (offset > (std::numeric_limits<std::uint64_t>::max)() - byteCount ||
            uploadedBytes > (std::numeric_limits<std::uint64_t>::max)() - byteCount) {
            batch.impl_->state = UploadBatchState::Failed;
            return Result<UploadBatchCompletion>::Err(
                ErrorCode::InvalidData, "GpuRuntime::SubmitUploadBatch: staging size overflows",
                duct::ErrorSubsystem::Rendering);
        }
        offsets.push_back(offset);
        stagingSize = offset + byteCount;
        uploadedBytes += byteCount;
    }
    if (stagingSize > static_cast<std::uint64_t>((std::numeric_limits<std::size_t>::max)())) {
        batch.impl_->state = UploadBatchState::Failed;
        return Result<UploadBatchCompletion>::Err(
            ErrorCode::InvalidData,
            "GpuRuntime::SubmitUploadBatch: staging data exceeds addressable memory",
            duct::ErrorSubsystem::Rendering);
    }

    std::vector<std::byte> stagingBytes(static_cast<std::size_t>(stagingSize), std::byte{0});
    for (std::size_t index = 0; index < batch.impl_->copies.size(); ++index) {
        const auto offset = offsets[index];
        std::visit(
            [&](const auto& typed) {
                std::copy(typed.bytes.begin(), typed.bytes.end(),
                          stagingBytes.begin() + static_cast<std::size_t>(offset));
            },
            batch.impl_->copies[index]);
    }

    batch.impl_->tickets.reserve(batch.impl_->copies.size());
    for (const auto& pending : batch.impl_->copies) {
        auto ticketResult = std::visit(
            [&](const auto& typed) {
                return StageBatchUpload(UploadDesc{
                    .path = UploadPath::StagingCopy,
                    .target = typed.target,
                    .size = static_cast<std::uint64_t>(typed.bytes.size()),
                    .debugName = "gpu_runtime_upload_batch",
                });
            },
            pending);
        if (ticketResult.IsErr()) {
            auto cleanup = FailStagedUploads(batch.impl_->tickets);
            batch.impl_->state = UploadBatchState::Failed;
            return Result<UploadBatchCompletion>::Err(
                WithFailedStagedUploads(std::move(ticketResult).TakeError(), std::move(cleanup)));
        }
        batch.impl_->tickets.push_back(ticketResult.Unwrap());
    }

    auto copyResult = SubmitStagingCopy(
        StagingCopyRequest{
            .operation = "GpuRuntime::SubmitUploadBatch",
            .stagingCreateContext = "GpuRuntime::SubmitUploadBatch: staging creation failed",
            .stagingDebugName = batch.impl_->debugName.empty() ? "gpu_runtime_upload_batch_staging"
                                                               : batch.impl_->debugName.c_str(),
            .stagingSize = stagingSize,
            .stagingCopyBytes = uploadedBytes,
            .stagingBytes = stagingBytes,
        },
        batch.impl_->tickets,
        [this, &batch, &offsets](rhi::BufferHandle staging) -> Result<std::uint64_t> {
            std::vector<rhi::BlockingCopyCommand> commands;
            commands.reserve(batch.impl_->copies.size());
            for (std::size_t index = 0; index < batch.impl_->copies.size(); ++index) {
                const auto offset = offsets[index];
                std::visit(
                    [&](const auto& typed) {
                        using T = std::decay_t<decltype(typed)>;
                        if constexpr (std::is_same_v<T, UploadBatch::Impl::PendingBuffer>) {
                            commands.emplace_back(rhi::BlockingBufferCopy{
                                .src = staging,
                                .dst = typed.dst,
                                .srcOffset = offset,
                                .dstOffset = typed.dstOffset,
                                .size = static_cast<std::uint64_t>(typed.bytes.size()),
                            });
                        } else {
                            auto region = typed.region;
                            region.bufferOffset = offset;
                            commands.emplace_back(rhi::BlockingBufferToTextureCopy{
                                .src = staging,
                                .dst = typed.dst,
                                .region = region,
                            });
                        }
                    },
                    batch.impl_->copies[index]);
            }
            auto result = state_->device->ExecuteBlockingCopyBatch(commands);
            if (result.IsErr()) {
                return Result<std::uint64_t>::Err(std::move(result).TakeError());
            }
            return Result<std::uint64_t>::Ok(result.Unwrap().copyOperationCount);
        });
    if (copyResult.IsErr()) {
        batch.impl_->state = UploadBatchState::Failed;
        return Result<UploadBatchCompletion>::Err(std::move(copyResult).TakeError());
    }

    auto residentResult = MarkBatchUploadsResident(batch.impl_->tickets);
    if (residentResult.IsErr()) {
        auto cleanup = FailStagedUploads(batch.impl_->tickets);
        batch.impl_->state = UploadBatchState::Failed;
        return Result<UploadBatchCompletion>::Err(
            WithFailedStagedUploads(std::move(residentResult).TakeError(), std::move(cleanup)));
    }
    batch.impl_->state = UploadBatchState::Submitted;
    batch.impl_->copies.clear();
    return Result<UploadBatchCompletion>::Ok({
        .copyOperationCount = copyResult.Unwrap(),
        .uploadedBytes = uploadedBytes,
        .tickets = batch.impl_->tickets,
    });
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
    batch.impl_->copies.clear();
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
        if (!desc.target.lastUseProgress.IsValid()) {
            return Result<UploadTicket>::Err(
                ErrorCode::InvalidData,
                "GpuUploadTicket: direct-write update requires explicit last-use progress; use "
                "StagingCopy or a per-frame/ring-buffered update path",
                duct::ErrorSubsystem::Rendering);
        }
        if (!state_->device->IsGpuProgressRetired(desc.target.lastUseProgress)) {
            return Result<UploadTicket>::Err(
                ErrorCode::InvalidData,
                "GpuUploadTicket: direct-write update requires retired last-use progress; use "
                "StagingCopy or a per-frame/ring-buffered update path",
                duct::ErrorSubsystem::Rendering);
        }
    }

    const bool usesStagingRing = desc.path == UploadPath::StagingCopy;
    std::uint64_t stagingOffset = 0;
    std::uint64_t stagingAllocatedBytes = 0;
    if (usesStagingRing) {
        const std::uint64_t alignment = (std::max)(state_->stagingRingAlignment, desc.alignment);
        stagingAllocatedBytes = AlignUp(desc.size, alignment);
        auto offsetResult = TryAllocateStagingRingRange(*state_, stagingAllocatedBytes, alignment);
        if (offsetResult.IsErr()) {
            return Result<UploadTicket>::Err(std::move(offsetResult).TakeError());
        }
        stagingOffset = offsetResult.Unwrap();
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
        ringRecord.offset = stagingOffset;
        ringRecord.size = stagingAllocatedBytes;
        state_->stagingRingRecords.push_back(ringRecord);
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
    if (request.dstOffset + request.data.size() < request.dstOffset) {
        return Result<UploadTicket>::Err(ErrorCode::InvalidData,
                                         "GpuRuntime::UploadBuffer: offset + size overflow",
                                         duct::ErrorSubsystem::Rendering);
    }

    auto infoResult = state_->device->GetBufferInfo(request.dst);
    if (infoResult.IsErr()) {
        return duct::PropagateError(std::move(infoResult).TakeError(),
                                    "GpuRuntime::UploadBuffer: buffer info query failed");
    }
    const auto info = infoResult.Unwrap();
    if (request.dstOffset + request.data.size() > info.size) {
        return Result<UploadTicket>::Err(ErrorCode::InvalidData,
                                         "GpuRuntime::UploadBuffer: upload exceeds buffer size",
                                         duct::ErrorSubsystem::Rendering);
    }

    const auto uploadSize = static_cast<std::uint64_t>(request.data.size());
    const ResourceSubrange target{
        .kind = UploadResourceKind::Buffer,
        .buffer = request.dst,
        .byteOffset = request.dstOffset,
        .byteSize = uploadSize,
    };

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
            auto cleanup = FailStagedUploads(SingleTicketSpan(ticket));
            return Result<UploadTicket>::Err(WithFailedStagedUploads(
                std::move(writeResult)
                    .TakeError()
                    .WithContext("GpuRuntime::UploadBuffer: direct write failed"),
                std::move(cleanup)));
        }
        auto residentResult =
            MarkUploadResident(ticket, UploadVisibilityProof{.directWriteVisible = true});
        if (residentResult.IsErr()) {
            auto cleanup = FailStagedUploads(SingleTicketSpan(ticket));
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

    auto ticketResult = StageUpload(UploadDesc{
        .path = UploadPath::StagingCopy,
        .target = target,
        .size = uploadSize,
        .debugName = request.debugName,
    });
    if (ticketResult.IsErr()) {
        return ticketResult;
    }
    const auto ticket = ticketResult.Unwrap();

    auto copyResult = SubmitStagingCopy(
        StagingCopyRequest{
            .operation = "GpuRuntime::UploadBuffer",
            .stagingCreateContext = "GpuRuntime::UploadBuffer: staging buffer creation failed",
            .stagingDebugName = "gpu_runtime_buffer_upload_staging",
            .stagingSize = uploadSize,
            .stagingCopyBytes = uploadSize,
            .stagingBytes = request.data,
        },
        SingleTicketSpan(ticket),
        [this, dst = request.dst, dstOffset = request.dstOffset,
         uploadSize](rhi::BufferHandle staging) -> Result<std::uint64_t> {
            auto result = state_->device->CopyBuffer(staging, dst, 0, dstOffset, uploadSize);
            if (result.IsErr()) {
                return Result<std::uint64_t>::Err(std::move(result).TakeError());
            }
            return Result<std::uint64_t>::Ok(1);
        });
    if (copyResult.IsErr()) {
        return Result<UploadTicket>::Err(std::move(copyResult).TakeError());
    }

    auto residentResult =
        MarkUploadResident(ticket, UploadVisibilityProof{.synchronousCopyComplete = true});
    if (residentResult.IsErr()) {
        auto cleanup = FailStagedUploads(SingleTicketSpan(ticket));
        return Result<UploadTicket>::Err(
            WithFailedStagedUploads(std::move(residentResult).TakeError(), std::move(cleanup)));
    }
    return Result<UploadTicket>::Ok(ticket);
}

auto Runtime::UploadTexture2D(const TextureUploadRequest& request) -> Result<UploadTicket> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::UploadTexture2D");
    if (stateValidation.IsErr()) {
        return StateError<UploadTicket>(std::move(stateValidation));
    }
    if (!request.dst.IsValid()) {
        return Result<UploadTicket>::Err(ErrorCode::InvalidData,
                                         "GpuRuntime::UploadTexture2D: invalid texture handle",
                                         duct::ErrorSubsystem::Rendering);
    }
    if (request.data.empty()) {
        return Result<UploadTicket>::Err(ErrorCode::InvalidData,
                                         "GpuRuntime::UploadTexture2D: data must not be empty",
                                         duct::ErrorSubsystem::Rendering);
    }

    auto textureInfoResult = state_->device->GetTextureInfo(request.dst);
    if (textureInfoResult.IsErr()) {
        return duct::PropagateError(std::move(textureInfoResult).TakeError(),
                                    "GpuRuntime::UploadTexture2D: texture info query failed");
    }
    const auto textureInfo = textureInfoResult.Unwrap();
    if (textureInfo.dimension == rhi::TextureDimension::Texture3D ||
        request.destinationOffsetZ != 0 || request.depth != 1) {
        return Result<UploadTicket>::Err(ErrorCode::InvalidData,
                                         "GpuRuntime::UploadTexture2D: use a batch for Texture3D",
                                         ErrorSubsystem::Rendering);
    }
    if (request.format != textureInfo.format) {
        return Result<UploadTicket>::Err(ErrorCode::InvalidData,
                                         "GpuRuntime::UploadTexture2D: source format mismatch",
                                         duct::ErrorSubsystem::Rendering);
    }
    if (request.width == 0 || request.height == 0 || request.mipLevel >= textureInfo.mipLevels ||
        request.arrayLayer >= textureInfo.arrayLayers) {
        return Result<UploadTicket>::Err(ErrorCode::InvalidData,
                                         "GpuRuntime::UploadTexture2D: upload region is invalid",
                                         duct::ErrorSubsystem::Rendering);
    }

    const auto block = rhi::FormatBlockLayout(request.format);
    const auto mipWidth = (std::max)(1U, textureInfo.width >> request.mipLevel);
    const auto mipHeight = (std::max)(1U, textureInfo.height >> request.mipLevel);
    if (request.offsetX > mipWidth || request.width > mipWidth - request.offsetX ||
        request.offsetY > mipHeight || request.height > mipHeight - request.offsetY ||
        !block.IsRegionAligned(request.offsetX, request.offsetY, request.width, request.height,
                               mipWidth, mipHeight)) {
        return Result<UploadTicket>::Err(
            ErrorCode::InvalidData, "Texture upload region exceeds the mip or is not block aligned",
            duct::ErrorSubsystem::Rendering);
    }

    auto layoutResult = ValidateTextureUploadLayout(TextureUploadLayoutDesc{
        .format = request.format,
        .width = request.width,
        .height = request.height,
        .rowPitch = request.rowPitch,
        .slicePitch = request.slicePitch,
    });
    if (layoutResult.IsErr()) {
        return Result<UploadTicket>::Err(std::move(layoutResult).TakeError());
    }
    const auto layout = layoutResult.Unwrap();
    if (request.data.size() < layout.requiredBytes) {
        return Result<UploadTicket>::Err(ErrorCode::InvalidData,
                                         "GpuRuntime::UploadTexture2D: data span is too small",
                                         duct::ErrorSubsystem::Rendering);
    }

    const ResourceSubrange target{
        .kind = UploadResourceKind::Texture,
        .texture = request.dst,
        .textureDesc =
            rhi::TextureDesc{
                .width = textureInfo.width,
                .height = textureInfo.height,
                .depth = textureInfo.depth,
                .mipLevels = textureInfo.mipLevels,
                .arrayLayers = textureInfo.arrayLayers,
                .format = textureInfo.format,
                .dimension = textureInfo.dimension,
                .usage = textureInfo.usage,
                .samples = textureInfo.samples,
            },
        .subresource =
            rhi::TextureSubresource{.mipLevel = request.mipLevel, .arrayLayer = request.arrayLayer},
        .byteSize = layout.copyRequiredBytes,
    };

    auto ticketResult = StageUpload(UploadDesc{
        .path = UploadPath::StagingCopy,
        .target = target,
        .size = layout.copyRequiredBytes,
        .debugName = request.debugName,
    });
    if (ticketResult.IsErr()) {
        return ticketResult;
    }
    const auto ticket = ticketResult.Unwrap();

    auto bppResult = UploadBytesPerBlock(request.format);
    if (bppResult.IsErr()) {
        auto cleanup = FailStagedUploads(SingleTicketSpan(ticket));
        return Result<UploadTicket>::Err(
            WithFailedStagedUploads(std::move(bppResult).TakeError(), std::move(cleanup)));
    }
    const std::uint32_t bytesPerBlock = bppResult.Unwrap();
    const std::uint64_t rowCopyBytes = block.RowBytes(request.width);
    auto repacked = BuildTextureUploadStagingData(
        layout, rowCopyBytes, static_cast<std::uint32_t>(block.Rows(request.height)), 1,
        request.data);
    if (repacked.IsErr()) {
        auto cleanup = FailStagedUploads(SingleTicketSpan(ticket));
        return Result<UploadTicket>::Err(
            WithFailedStagedUploads(std::move(repacked).TakeError(), std::move(cleanup)));
    }
    auto repackedBytes = std::move(repacked).Unwrap();
    std::vector<std::byte> repackedStorage;
    std::span<const std::byte> stagingBytes;
    if (layout.requiresStagingRepack) {
        repackedStorage = std::move(repackedBytes);
        stagingBytes = repackedStorage;
    } else {
        stagingBytes = request.data.first(static_cast<std::size_t>(layout.copyRequiredBytes));
    }

    rhi::BufferTextureCopyRegion region{};
    region.bufferOffset = 0;
    region.bufferRowLength =
        layout.copyRowPitch == rowCopyBytes
            ? 0
            : static_cast<std::uint32_t>(layout.copyRowPitch / bytesPerBlock * block.blockWidth);
    region.bufferImageHeight =
        layout.copySlicePitch == layout.copyRowPitch * block.Rows(request.height)
            ? 0
            : static_cast<std::uint32_t>(layout.copySlicePitch / layout.copyRowPitch *
                                         block.blockHeight);
    region.subresource =
        rhi::TextureSubresource{.mipLevel = request.mipLevel, .arrayLayer = request.arrayLayer};
    region.offsetX = request.offsetX;
    region.offsetY = request.offsetY;
    region.offsetZ = 0;
    region.width = request.width;
    region.height = request.height;
    region.depth = 1;

    auto copyResult = SubmitStagingCopy(
        StagingCopyRequest{
            .operation = "GpuRuntime::UploadTexture2D",
            .stagingCreateContext = "GpuRuntime::UploadTexture2D: staging buffer creation failed",
            .stagingDebugName = "gpu_runtime_texture_upload_staging",
            .stagingSize = layout.copyRequiredBytes,
            .stagingCopyBytes = layout.copyRequiredBytes,
            .stagingBytes = stagingBytes,
        },
        SingleTicketSpan(ticket),
        [this, dst = request.dst, region](rhi::BufferHandle staging) -> Result<std::uint64_t> {
            auto result = state_->device->CopyBufferToTexture(staging, dst, region);
            if (result.IsErr()) {
                return Result<std::uint64_t>::Err(std::move(result).TakeError());
            }
            return Result<std::uint64_t>::Ok(1);
        });
    if (copyResult.IsErr()) {
        return Result<UploadTicket>::Err(std::move(copyResult).TakeError());
    }

    auto residentResult =
        MarkUploadResident(ticket, UploadVisibilityProof{.synchronousCopyComplete = true});
    if (residentResult.IsErr()) {
        auto cleanup = FailStagedUploads(SingleTicketSpan(ticket));
        return Result<UploadTicket>::Err(
            WithFailedStagedUploads(std::move(residentResult).TakeError(), std::move(cleanup)));
    }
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
    if (!token.IsValid()) {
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
    if (!state_->device->IsGpuProgressRetired(record.retireToken.progress)) {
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
    const std::uint64_t rowAlignment =
        limits.bufferCopyRowPitchAlignment == 0 ? 1 : limits.bufferCopyRowPitchAlignment;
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
    return Result<TextureUploadLayoutInfo>::Ok(TextureUploadLayoutInfo{
        .rowPitch = rowPitch,
        .slicePitch = slicePitch,
        .requiredBytes = slicePitch * desc.depth,
        .copyRowPitch = copyRowPitch,
        .copySlicePitch = copySlicePitch,
        .copyRequiredBytes = copySlicePitch * desc.depth,
        .requiresStagingRepack = rowPitch != copyRowPitch || slicePitch != copySlicePitch,
    });
}

} // namespace duct::gpu_runtime
