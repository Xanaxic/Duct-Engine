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

[[nodiscard]] auto BuildTextureUploadStagingData(const GpuTextureUploadLayoutInfo& layout,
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

} // namespace

struct GpuUploadBatch::Impl {
    struct PendingBuffer {
        rhi::BufferHandle dst{};
        std::uint64_t dstOffset = 0;
        std::vector<std::byte> bytes{};
        GpuResourceSubrange target{};
    };

    struct PendingTexture {
        rhi::TextureHandle dst{};
        rhi::BufferTextureCopyRegion region{};
        std::vector<std::byte> bytes{};
        GpuResourceSubrange target{};
    };

    using PendingCopy = std::variant<PendingBuffer, PendingTexture>;

    GpuUploadBatchState state = GpuUploadBatchState::Open;
    const void* ownerIdentity = nullptr;
    std::string debugName{};
    std::vector<PendingCopy> copies{};
    std::vector<GpuUploadTicket> tickets{};
};

GpuUploadBatch::GpuUploadBatch(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}

GpuUploadBatch::~GpuUploadBatch() {
    if (impl_ && impl_->state == GpuUploadBatchState::Open) {
        impl_->state = GpuUploadBatchState::Aborted;
    }
}

GpuUploadBatch::GpuUploadBatch(GpuUploadBatch&&) noexcept = default;

auto GpuUploadBatch::operator=(GpuUploadBatch&& other) noexcept -> GpuUploadBatch& {
    if (this != &other) {
        if (impl_ && impl_->state == GpuUploadBatchState::Open) {
            impl_->state = GpuUploadBatchState::Aborted;
        }
        impl_ = std::move(other.impl_);
    }
    return *this;
}

auto GpuUploadBatch::GetState() const noexcept -> GpuUploadBatchState {
    return impl_ ? impl_->state : GpuUploadBatchState::Invalid;
}

auto GpuUploadBatch::GetTickets() const noexcept -> std::span<const GpuUploadTicket> {
    return impl_ ? std::span<const GpuUploadTicket>(impl_->tickets)
                 : std::span<const GpuUploadTicket>{};
}

auto GpuRuntime::BeginUploadBatch(const char* debugName) -> Result<GpuUploadBatch> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::BeginUploadBatch");
    if (stateValidation.IsErr()) {
        return RuntimeStateError<GpuUploadBatch>(std::move(stateValidation));
    }
    auto impl = std::make_unique<GpuUploadBatch::Impl>();
    impl->ownerIdentity = state_.get();
    if (debugName != nullptr) {
        impl->debugName = debugName;
    }
    return Result<GpuUploadBatch>::Ok(GpuUploadBatch(std::move(impl)));
}

auto GpuRuntime::QueueUpload(GpuUploadBatch& batch, const GpuBufferUploadRequest& request)
    -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::QueueUpload(buffer)");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    if (!batch.impl_ || batch.impl_->ownerIdentity != state_.get()) {
        return MakeInvalidData("GpuRuntime::QueueUpload: batch belongs to another runtime");
    }
    if (batch.impl_->state != GpuUploadBatchState::Open) {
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

    GpuUploadBatch::Impl::PendingBuffer pending{
        .dst = request.dst,
        .dstOffset = request.dstOffset,
        .bytes = std::vector<std::byte>(request.data.begin(), request.data.end()),
        .target =
            GpuResourceSubrange{
                .kind = GpuUploadResourceKind::Buffer,
                .buffer = request.dst,
                .byteOffset = request.dstOffset,
                .byteSize = static_cast<std::uint64_t>(request.data.size()),
            },
    };
    batch.impl_->copies.emplace_back(std::move(pending));
    return Result<void>::Ok();
}

auto GpuRuntime::QueueUpload(GpuUploadBatch& batch, const GpuTextureUploadRequest& request)
    -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::QueueUpload(texture)");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    if (!batch.impl_ || batch.impl_->ownerIdentity != state_.get()) {
        return MakeInvalidData("GpuRuntime::QueueUpload: batch belongs to another runtime");
    }
    if (batch.impl_->state != GpuUploadBatchState::Open) {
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
    if (request.format != textureInfo.format || request.width == 0 || request.height == 0 ||
        request.mipLevel >= textureInfo.mipLevels ||
        request.arrayLayer >= textureInfo.arrayLayers || request.offsetX >= textureInfo.width ||
        request.width > textureInfo.width - request.offsetX ||
        request.offsetY >= textureInfo.height ||
        request.height > textureInfo.height - request.offsetY) {
        return MakeInvalidData("GpuRuntime::QueueUpload: texture upload region is invalid");
    }

    auto layoutResult = ValidateTextureUploadLayout(GpuTextureUploadLayoutDesc{
        .format = request.format,
        .width = request.width,
        .height = request.height,
        .rowPitch = request.rowPitch,
        .slicePitch = request.slicePitch,
    });
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    const auto layout = layoutResult.Unwrap();
    if (request.data.size() < layout.requiredBytes) {
        return MakeInvalidData("GpuRuntime::QueueUpload: texture data span is too small");
    }
    if (layout.copyRequiredBytes > state_->stagingRingCapacityBytes) {
        return Result<void>::Err(
            ErrorCode::OutOfMemory,
            "GpuRuntime::QueueUpload: one texture upload exceeds staging capacity; batch splitting "
            "is unsupported",
            duct::ErrorSubsystem::Rendering);
    }
    auto bppResult = UploadBytesPerPixel(request.format);
    if (bppResult.IsErr()) {
        return Result<void>::Err(std::move(bppResult).TakeError());
    }
    const std::uint64_t rowCopyBytes =
        static_cast<std::uint64_t>(request.width) * bppResult.Unwrap();
    auto repacked =
        BuildTextureUploadStagingData(layout, rowCopyBytes, request.height, 1, request.data);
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
    region.bufferRowLength =
        layout.copyRowPitch == rowCopyBytes
            ? 0
            : static_cast<std::uint32_t>(layout.copyRowPitch / bppResult.Unwrap());
    region.bufferImageHeight =
        layout.copySlicePitch == layout.copyRowPitch * request.height
            ? 0
            : static_cast<std::uint32_t>(layout.copySlicePitch / layout.copyRowPitch);
    region.subresource =
        rhi::TextureSubresource{.mipLevel = request.mipLevel, .arrayLayer = request.arrayLayer};
    region.offsetX = request.offsetX;
    region.offsetY = request.offsetY;
    region.width = request.width;
    region.height = request.height;
    region.depth = 1;
    batch.impl_->copies.emplace_back(GpuUploadBatch::Impl::PendingTexture{
        .dst = request.dst,
        .region = region,
        .bytes = std::move(bytes),
        .target =
            GpuResourceSubrange{
                .kind = GpuUploadResourceKind::Texture,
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

auto GpuRuntime::StageBatchUpload(const GpuUploadDesc& desc) -> Result<GpuUploadTicket> {
    auto targetValidation = ValidateUploadTarget(desc);
    if (targetValidation.IsErr()) {
        return Result<GpuUploadTicket>::Err(std::move(targetValidation).TakeError());
    }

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
    record.ticket = GpuUploadTicket{.index = index, .generation = generation};
    record.path = UploadPath::StagingCopy;
    record.state = GpuTicketState::Staged;
    record.target = desc.target;
    record.size = desc.size;
    record.debugName = desc.debugName;
    if (index == state_->uploads.size()) {
        state_->uploads.push_back(std::move(record));
    } else {
        state_->uploads[index] = std::move(record);
    }
    return Result<GpuUploadTicket>::Ok(state_->uploads[index].ticket);
}

auto GpuRuntime::MarkBatchUploadsResident(std::span<const GpuUploadTicket> tickets)
    -> Result<void> {
    std::lock_guard lock(state_->mutex);
    for (const auto ticket : tickets) {
        if (!ticket.IsValid() || ticket.index >= state_->uploads.size()) {
            return MakeInvalidDataHandle("GpuUploadTicket");
        }
        const auto& record = state_->uploads[ticket.index];
        if (!(record.ticket == ticket) || record.path != UploadPath::StagingCopy ||
            record.state != GpuTicketState::Staged || record.targetResidencyPublished) {
            return MakeInvalidData(
                "GpuRuntime::MarkBatchUploadsResident: ticket is not batch-staged");
        }
    }
    for (const auto ticket : tickets) {
        auto& record = state_->uploads[ticket.index];
        record.state = GpuTicketState::Resident;
        record.targetResidencyPublished = true;
    }
    return Result<void>::Ok();
}

auto GpuRuntime::FailBatchUploads(std::span<const GpuUploadTicket> tickets) -> Result<void> {
    std::lock_guard lock(state_->mutex);
    for (const auto ticket : tickets) {
        if (!ticket.IsValid() || ticket.index >= state_->uploads.size()) {
            return MakeInvalidDataHandle("GpuUploadTicket");
        }
        const auto& record = state_->uploads[ticket.index];
        if (!(record.ticket == ticket) || record.state != GpuTicketState::Staged ||
            record.targetResidencyPublished) {
            return MakeInvalidData("GpuRuntime::FailBatchUploads: ticket is not batch-staged");
        }
    }
    for (const auto ticket : tickets) {
        auto& record = state_->uploads[ticket.index];
        record.state = GpuTicketState::Failed;
        record.targetResidencyPublished = false;
        QueueReusableUpload(*state_, record);
    }
    return Result<void>::Ok();
}

auto GpuRuntime::SubmitUploadBatch(GpuUploadBatch& batch) -> Result<GpuUploadBatchCompletion> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::SubmitUploadBatch");
    if (stateValidation.IsErr()) {
        return RuntimeStateError<GpuUploadBatchCompletion>(std::move(stateValidation));
    }
    if (!batch.impl_ || batch.impl_->ownerIdentity != state_.get()) {
        return Result<GpuUploadBatchCompletion>::Err(
            ErrorCode::InvalidData,
            "GpuRuntime::SubmitUploadBatch: batch belongs to another runtime",
            duct::ErrorSubsystem::Rendering);
    }
    if (batch.impl_->state != GpuUploadBatchState::Open) {
        return Result<GpuUploadBatchCompletion>::Err(
            ErrorCode::InvalidData, "GpuRuntime::SubmitUploadBatch: batch is not open",
            duct::ErrorSubsystem::Rendering);
    }
    if (batch.impl_->copies.empty()) {
        batch.impl_->state = GpuUploadBatchState::Submitted;
        return Result<GpuUploadBatchCompletion>::Ok({});
    }

    const auto alignment = (std::max)(
        std::uint64_t{1}, state_->device->GetFeatureProfile().limits.bufferCopyOffsetAlignment);
    std::vector<std::uint64_t> offsets;
    offsets.reserve(batch.impl_->copies.size());
    std::uint64_t stagingSize = 0;
    std::uint64_t uploadedBytes = 0;
    for (const auto& pending : batch.impl_->copies) {
        const auto byteCount = std::visit(
            [](const auto& typed) { return static_cast<std::uint64_t>(typed.bytes.size()); },
            pending);
        if (stagingSize > (std::numeric_limits<std::uint64_t>::max)() - (alignment - 1U)) {
            batch.impl_->state = GpuUploadBatchState::Failed;
            return Result<GpuUploadBatchCompletion>::Err(
                ErrorCode::InvalidData, "GpuRuntime::SubmitUploadBatch: staging offset overflows",
                duct::ErrorSubsystem::Rendering);
        }
        const auto offset = AlignUp(stagingSize, alignment);
        if (offset > (std::numeric_limits<std::uint64_t>::max)() - byteCount ||
            uploadedBytes > (std::numeric_limits<std::uint64_t>::max)() - byteCount) {
            batch.impl_->state = GpuUploadBatchState::Failed;
            return Result<GpuUploadBatchCompletion>::Err(
                ErrorCode::InvalidData, "GpuRuntime::SubmitUploadBatch: staging size overflows",
                duct::ErrorSubsystem::Rendering);
        }
        offsets.push_back(offset);
        stagingSize = offset + byteCount;
        uploadedBytes += byteCount;
    }
    if (stagingSize > static_cast<std::uint64_t>((std::numeric_limits<std::size_t>::max)())) {
        batch.impl_->state = GpuUploadBatchState::Failed;
        return Result<GpuUploadBatchCompletion>::Err(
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
                return StageBatchUpload(GpuUploadDesc{
                    .path = UploadPath::StagingCopy,
                    .target = typed.target,
                    .size = static_cast<std::uint64_t>(typed.bytes.size()),
                    .debugName = "gpu_runtime_upload_batch",
                });
            },
            pending);
        if (ticketResult.IsErr()) {
            (void)FailBatchUploads(batch.impl_->tickets);
            batch.impl_->state = GpuUploadBatchState::Failed;
            return Result<GpuUploadBatchCompletion>::Err(std::move(ticketResult).TakeError());
        }
        batch.impl_->tickets.push_back(ticketResult.Unwrap());
    }

    auto stagingResult = state_->device->CreateBuffer(rhi::BufferDesc{
        .size = stagingSize,
        .usage = rhi::BufferUsage::TransferSrc,
        .memoryUsage = rhi::MemoryUsage::CpuToGpu,
        .debugName = batch.impl_->debugName.empty() ? "gpu_runtime_upload_batch_staging"
                                                    : batch.impl_->debugName.c_str(),
    });
    if (stagingResult.IsErr()) {
        (void)FailBatchUploads(batch.impl_->tickets);
        batch.impl_->state = GpuUploadBatchState::Failed;
        return duct::PropagateError(std::move(stagingResult).TakeError(),
                                    "GpuRuntime::SubmitUploadBatch: staging creation failed");
    }
    const auto staging = stagingResult.Unwrap();
    std::vector<rhi::BlockingCopyCommand> commands;
    commands.reserve(batch.impl_->copies.size());
    for (std::size_t index = 0; index < batch.impl_->copies.size(); ++index) {
        const auto offset = offsets[index];
        std::visit(
            [&](const auto& typed) {
                using T = std::decay_t<decltype(typed)>;
                if constexpr (std::is_same_v<T, GpuUploadBatch::Impl::PendingBuffer>) {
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
    auto writeResult = state_->device->WriteBuffer(staging, 0, stagingBytes);
    if (writeResult.IsErr()) {
        state_->device->DestroyBuffer(staging);
        (void)FailBatchUploads(batch.impl_->tickets);
        batch.impl_->state = GpuUploadBatchState::Failed;
        return duct::PropagateError(std::move(writeResult).TakeError(),
                                    "GpuRuntime::SubmitUploadBatch: staging write failed");
    }

    const auto copyStart = std::chrono::steady_clock::now();
    auto copyResult = state_->device->ExecuteBlockingCopyBatch(commands);
    const auto copyEnd = std::chrono::steady_clock::now();
    state_->device->DestroyBuffer(staging);
    if (copyResult.IsErr()) {
        (void)FailBatchUploads(batch.impl_->tickets);
        batch.impl_->state = GpuUploadBatchState::Failed;
        return duct::PropagateError(std::move(copyResult).TakeError(),
                                    "GpuRuntime::SubmitUploadBatch: copy failed");
    }

    const auto operationCount = static_cast<std::uint64_t>(commands.size());
    {
        std::lock_guard lock(state_->mutex);
        state_->uploadSubmissionDiagnostics.stagingCopyOperationCount += operationCount;
        state_->uploadSubmissionDiagnostics.stagingCopyBytes += uploadedBytes;
        ++state_->uploadSubmissionDiagnostics.blockingSubmissionCount;
        state_->uploadSubmissionDiagnostics.blockingSubmissionNanoseconds +=
            static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(copyEnd - copyStart).count());
        state_->uploadSubmissionDiagnostics.maxCopyOperationsPerSubmission = (std::max)(
            state_->uploadSubmissionDiagnostics.maxCopyOperationsPerSubmission, operationCount);
    }
    auto residentResult = MarkBatchUploadsResident(batch.impl_->tickets);
    if (residentResult.IsErr()) {
        (void)FailBatchUploads(batch.impl_->tickets);
        batch.impl_->state = GpuUploadBatchState::Failed;
        return Result<GpuUploadBatchCompletion>::Err(std::move(residentResult).TakeError());
    }
    batch.impl_->state = GpuUploadBatchState::Submitted;
    batch.impl_->copies.clear();
    return Result<GpuUploadBatchCompletion>::Ok({
        .copyOperationCount = copyResult.Unwrap().copyOperationCount,
        .uploadedBytes = uploadedBytes,
        .tickets = batch.impl_->tickets,
    });
}

auto GpuRuntime::AbortUploadBatch(GpuUploadBatch& batch) -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::AbortUploadBatch");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    if (!batch.impl_ || batch.impl_->ownerIdentity != state_.get()) {
        return MakeInvalidData("GpuRuntime::AbortUploadBatch: batch belongs to another runtime");
    }
    if (batch.impl_->state != GpuUploadBatchState::Open) {
        return MakeInvalidData("GpuRuntime::AbortUploadBatch: batch is not open");
    }
    batch.impl_->copies.clear();
    batch.impl_->state = GpuUploadBatchState::Aborted;
    return Result<void>::Ok();
}

auto GpuRuntime::ConsumeUploadBatch(GpuUploadBatch& batch) -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::ConsumeUploadBatch");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    if (!batch.impl_ || batch.impl_->ownerIdentity != state_.get()) {
        return MakeInvalidData("GpuRuntime::ConsumeUploadBatch: batch belongs to another runtime");
    }
    if (batch.impl_->state != GpuUploadBatchState::Submitted) {
        return MakeInvalidData("GpuRuntime::ConsumeUploadBatch: batch is not submitted");
    }
    std::lock_guard lock(state_->mutex);
    for (const auto ticket : batch.impl_->tickets) {
        if (!ticket.IsValid() || ticket.index >= state_->uploads.size()) {
            return MakeInvalidDataHandle("GpuUploadTicket");
        }
        const auto& record = state_->uploads[ticket.index];
        if (!(record.ticket == ticket) || record.state != GpuTicketState::Resident ||
            !record.targetResidencyPublished) {
            return MakeInvalidData(
                "GpuRuntime::ConsumeUploadBatch: ticket is not resident and published");
        }
    }
    for (const auto ticket : batch.impl_->tickets) {
        auto& record = state_->uploads[ticket.index];
        record.state = GpuTicketState::Consumed;
        QueueReusableUpload(*state_, record);
    }
    return Result<void>::Ok();
}

auto GpuRuntime::StageUpload(const GpuUploadDesc& desc) -> Result<GpuUploadTicket> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::StageUpload");
    if (stateValidation.IsErr()) {
        return RuntimeStateError<GpuUploadTicket>(std::move(stateValidation));
    }
    auto targetValidation = ValidateUploadTarget(desc);
    if (targetValidation.IsErr()) {
        return Result<GpuUploadTicket>::Err(std::move(targetValidation).TakeError());
    }

    std::lock_guard lock(state_->mutex);
    if (desc.path == UploadPath::DirectWriteDeviceLocalHostVisible && desc.target.resident) {
        if (!desc.target.lastUseProgress.IsValid()) {
            return Result<GpuUploadTicket>::Err(
                ErrorCode::InvalidData,
                "GpuUploadTicket: direct-write update requires explicit last-use progress; use "
                "StagingCopy or a per-frame/ring-buffered update path",
                duct::ErrorSubsystem::Rendering);
        }
        if (!state_->device->IsGpuProgressRetired(desc.target.lastUseProgress)) {
            return Result<GpuUploadTicket>::Err(
                ErrorCode::InvalidData,
                "GpuUploadTicket: direct-write update requires retired last-use progress; use "
                "StagingCopy or a per-frame/ring-buffered update path",
                duct::ErrorSubsystem::Rendering);
        }
    }

    std::uint64_t stagingOffset = 0;
    std::uint64_t stagingAllocatedBytes = 0;
    bool ownsStagingBytes = false;
    if (desc.path == UploadPath::StagingCopy) {
        const std::uint64_t alignment = (std::max)(state_->stagingRingAlignment, desc.alignment);
        stagingAllocatedBytes = AlignUp(desc.size, alignment);
        auto offsetResult = TryAllocateStagingRingRange(*state_, stagingAllocatedBytes, alignment);
        if (offsetResult.IsErr()) {
            return Result<GpuUploadTicket>::Err(std::move(offsetResult).TakeError());
        }
        stagingOffset = offsetResult.Unwrap();
        ownsStagingBytes = true;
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
    record.ticket = GpuUploadTicket{.index = index, .generation = generation};
    record.path = desc.path;
    record.state = GpuTicketState::Staged;
    record.target = desc.target;
    record.size = desc.size;
    record.stagingOffset = stagingOffset;
    record.stagingAllocatedBytes = stagingAllocatedBytes;
    record.ownsStagingBytes = ownsStagingBytes;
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
    if (ownsStagingBytes) {
        State::StagingRingRecord ringRecord;
        ringRecord.ticket = record.ticket;
        ringRecord.offset = stagingOffset;
        ringRecord.size = stagingAllocatedBytes;
        ringRecord.active = true;
        state_->stagingRingRecords.push_back(ringRecord);
    }
    return Result<GpuUploadTicket>::Ok(record.ticket);
}

auto GpuRuntime::StageUpload(UploadPath path, std::uint64_t size, const char* debugName)
    -> Result<GpuUploadTicket> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::StageUpload");
    if (stateValidation.IsErr()) {
        return RuntimeStateError<GpuUploadTicket>(std::move(stateValidation));
    }
    return StageUpload(GpuUploadDesc{
        .path = path,
        .target = GpuResourceSubrange{.kind = GpuUploadResourceKind::Buffer, .byteSize = size},
        .size = size,
        .debugName = debugName,
    });
}

auto GpuRuntime::UploadBuffer(const GpuBufferUploadRequest& request) -> Result<GpuUploadTicket> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::UploadBuffer");
    if (stateValidation.IsErr()) {
        return RuntimeStateError<GpuUploadTicket>(std::move(stateValidation));
    }
    if (!request.dst.IsValid()) {
        return Result<GpuUploadTicket>::Err(ErrorCode::InvalidData,
                                            "GpuRuntime::UploadBuffer: invalid buffer handle",
                                            duct::ErrorSubsystem::Rendering);
    }
    if (request.data.empty()) {
        return Result<GpuUploadTicket>::Err(ErrorCode::InvalidData,
                                            "GpuRuntime::UploadBuffer: data must not be empty",
                                            duct::ErrorSubsystem::Rendering);
    }
    if (request.dstOffset + request.data.size() < request.dstOffset) {
        return Result<GpuUploadTicket>::Err(ErrorCode::InvalidData,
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
        return Result<GpuUploadTicket>::Err(ErrorCode::InvalidData,
                                            "GpuRuntime::UploadBuffer: upload exceeds buffer size",
                                            duct::ErrorSubsystem::Rendering);
    }

    const auto uploadSize = static_cast<std::uint64_t>(request.data.size());
    const GpuResourceSubrange target{
        .kind = GpuUploadResourceKind::Buffer,
        .buffer = request.dst,
        .byteOffset = request.dstOffset,
        .byteSize = uploadSize,
    };

    if (info.memoryUsage == rhi::MemoryUsage::CpuToGpu) {
        auto ticketResult = StageUpload(GpuUploadDesc{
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
            (void)FailUpload(ticket);
            return duct::PropagateError(std::move(writeResult).TakeError(),
                                        "GpuRuntime::UploadBuffer: direct write failed");
        }
        auto residentResult =
            MarkUploadResident(ticket, GpuUploadVisibilityProof{.directWriteVisible = true});
        if (residentResult.IsErr()) {
            (void)FailUpload(ticket);
            return Result<GpuUploadTicket>::Err(std::move(residentResult).TakeError());
        }
        {
            std::lock_guard lock(state_->mutex);
            ++state_->uploadSubmissionDiagnostics.directWriteOperationCount;
            state_->uploadSubmissionDiagnostics.directWriteBytes += uploadSize;
        }
        return Result<GpuUploadTicket>::Ok(ticket);
    }

    if (info.memoryUsage != rhi::MemoryUsage::GpuOnly) {
        return Result<GpuUploadTicket>::Err(
            ErrorCode::InvalidData,
            "GpuRuntime::UploadBuffer: destination memory usage is not uploadable",
            duct::ErrorSubsystem::Rendering);
    }

    auto ticketResult = StageUpload(GpuUploadDesc{
        .path = UploadPath::StagingCopy,
        .target = target,
        .size = uploadSize,
        .debugName = request.debugName,
    });
    if (ticketResult.IsErr()) {
        return ticketResult;
    }
    const auto ticket = ticketResult.Unwrap();

    rhi::BufferDesc stagingDesc{};
    stagingDesc.size = uploadSize;
    stagingDesc.usage = rhi::BufferUsage::TransferSrc;
    stagingDesc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
    stagingDesc.debugName = "gpu_runtime_buffer_upload_staging";
    auto stagingResult = state_->device->CreateBuffer(stagingDesc);
    if (stagingResult.IsErr()) {
        (void)FailUpload(ticket);
        return duct::PropagateError(std::move(stagingResult).TakeError(),
                                    "GpuRuntime::UploadBuffer: staging buffer creation failed");
    }
    const auto staging = stagingResult.Unwrap();

    auto writeResult = state_->device->WriteBuffer(staging, 0, request.data);
    if (writeResult.IsErr()) {
        state_->device->DestroyBuffer(staging);
        (void)FailUpload(ticket);
        return duct::PropagateError(std::move(writeResult).TakeError(),
                                    "GpuRuntime::UploadBuffer: staging write failed");
    }

    const auto copyStart = std::chrono::steady_clock::now();
    auto copyResult =
        state_->device->CopyBuffer(staging, request.dst, 0, request.dstOffset, uploadSize);
    const auto copyEnd = std::chrono::steady_clock::now();
    state_->device->DestroyBuffer(staging);
    if (copyResult.IsErr()) {
        (void)FailUpload(ticket);
        return duct::PropagateError(std::move(copyResult).TakeError(),
                                    "GpuRuntime::UploadBuffer: copy failed");
    }
    {
        std::lock_guard lock(state_->mutex);
        ++state_->uploadSubmissionDiagnostics.stagingCopyOperationCount;
        state_->uploadSubmissionDiagnostics.stagingCopyBytes += uploadSize;
        ++state_->uploadSubmissionDiagnostics.blockingSubmissionCount;
        state_->uploadSubmissionDiagnostics.blockingSubmissionNanoseconds +=
            static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(copyEnd - copyStart).count());
        state_->uploadSubmissionDiagnostics.maxCopyOperationsPerSubmission = (std::max)(
            state_->uploadSubmissionDiagnostics.maxCopyOperationsPerSubmission, std::uint64_t{1});
    }

    auto residentResult =
        MarkUploadResident(ticket, GpuUploadVisibilityProof{.synchronousCopyComplete = true});
    if (residentResult.IsErr()) {
        (void)FailUpload(ticket);
        return Result<GpuUploadTicket>::Err(std::move(residentResult).TakeError());
    }
    return Result<GpuUploadTicket>::Ok(ticket);
}

auto GpuRuntime::UploadTexture2D(const GpuTextureUploadRequest& request)
    -> Result<GpuUploadTicket> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::UploadTexture2D");
    if (stateValidation.IsErr()) {
        return RuntimeStateError<GpuUploadTicket>(std::move(stateValidation));
    }
    if (!request.dst.IsValid()) {
        return Result<GpuUploadTicket>::Err(ErrorCode::InvalidData,
                                            "GpuRuntime::UploadTexture2D: invalid texture handle",
                                            duct::ErrorSubsystem::Rendering);
    }
    if (request.data.empty()) {
        return Result<GpuUploadTicket>::Err(ErrorCode::InvalidData,
                                            "GpuRuntime::UploadTexture2D: data must not be empty",
                                            duct::ErrorSubsystem::Rendering);
    }

    auto textureInfoResult = state_->device->GetTextureInfo(request.dst);
    if (textureInfoResult.IsErr()) {
        return duct::PropagateError(std::move(textureInfoResult).TakeError(),
                                    "GpuRuntime::UploadTexture2D: texture info query failed");
    }
    const auto textureInfo = textureInfoResult.Unwrap();
    if (request.format != textureInfo.format) {
        return Result<GpuUploadTicket>::Err(ErrorCode::InvalidData,
                                            "GpuRuntime::UploadTexture2D: source format mismatch",
                                            duct::ErrorSubsystem::Rendering);
    }
    if (request.width == 0 || request.height == 0 ||
        request.offsetX + request.width > textureInfo.width ||
        request.offsetY + request.height > textureInfo.height ||
        request.mipLevel >= textureInfo.mipLevels ||
        request.arrayLayer >= textureInfo.arrayLayers) {
        return Result<GpuUploadTicket>::Err(ErrorCode::InvalidData,
                                            "GpuRuntime::UploadTexture2D: upload region is invalid",
                                            duct::ErrorSubsystem::Rendering);
    }

    auto layoutResult = ValidateTextureUploadLayout(GpuTextureUploadLayoutDesc{
        .format = request.format,
        .width = request.width,
        .height = request.height,
        .rowPitch = request.rowPitch,
        .slicePitch = request.slicePitch,
    });
    if (layoutResult.IsErr()) {
        return Result<GpuUploadTicket>::Err(std::move(layoutResult).TakeError());
    }
    const auto layout = layoutResult.Unwrap();
    if (request.data.size() < layout.requiredBytes) {
        return Result<GpuUploadTicket>::Err(ErrorCode::InvalidData,
                                            "GpuRuntime::UploadTexture2D: data span is too small",
                                            duct::ErrorSubsystem::Rendering);
    }

    const GpuResourceSubrange target{
        .kind = GpuUploadResourceKind::Texture,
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

    auto ticketResult = StageUpload(GpuUploadDesc{
        .path = UploadPath::StagingCopy,
        .target = target,
        .size = layout.copyRequiredBytes,
        .debugName = request.debugName,
    });
    if (ticketResult.IsErr()) {
        return ticketResult;
    }
    const auto ticket = ticketResult.Unwrap();

    rhi::BufferDesc stagingDesc{};
    stagingDesc.size = layout.copyRequiredBytes;
    stagingDesc.usage = rhi::BufferUsage::TransferSrc;
    stagingDesc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
    stagingDesc.debugName = "gpu_runtime_texture_upload_staging";
    auto stagingResult = state_->device->CreateBuffer(stagingDesc);
    if (stagingResult.IsErr()) {
        (void)FailUpload(ticket);
        return duct::PropagateError(std::move(stagingResult).TakeError(),
                                    "GpuRuntime::UploadTexture2D: staging buffer creation failed");
    }
    const auto staging = stagingResult.Unwrap();

    auto bppResult = UploadBytesPerPixel(request.format);
    if (bppResult.IsErr()) {
        state_->device->DestroyBuffer(staging);
        (void)FailUpload(ticket);
        return Result<GpuUploadTicket>::Err(std::move(bppResult).TakeError());
    }
    const std::uint32_t bytesPerPixel = bppResult.Unwrap();
    const std::uint64_t rowCopyBytes = static_cast<std::uint64_t>(request.width) * bytesPerPixel;
    auto repacked =
        BuildTextureUploadStagingData(layout, rowCopyBytes, request.height, 1, request.data);
    if (repacked.IsErr()) {
        state_->device->DestroyBuffer(staging);
        (void)FailUpload(ticket);
        return Result<GpuUploadTicket>::Err(std::move(repacked).TakeError());
    }
    auto repackedBytes = std::move(repacked).Unwrap();
    const auto stagingBytes =
        layout.requiresStagingRepack
            ? std::span<const std::byte>(repackedBytes)
            : request.data.first(static_cast<std::size_t>(layout.copyRequiredBytes));
    auto writeResult = state_->device->WriteBuffer(staging, 0, stagingBytes);
    if (writeResult.IsErr()) {
        state_->device->DestroyBuffer(staging);
        (void)FailUpload(ticket);
        return duct::PropagateError(std::move(writeResult).TakeError(),
                                    "GpuRuntime::UploadTexture2D: staging write failed");
    }

    rhi::BufferTextureCopyRegion region{};
    region.bufferOffset = 0;
    region.bufferRowLength = layout.copyRowPitch == rowCopyBytes
                                 ? 0
                                 : static_cast<std::uint32_t>(layout.copyRowPitch / bytesPerPixel);
    region.bufferImageHeight =
        layout.copySlicePitch == layout.copyRowPitch * request.height
            ? 0
            : static_cast<std::uint32_t>(layout.copySlicePitch / layout.copyRowPitch);
    region.subresource =
        rhi::TextureSubresource{.mipLevel = request.mipLevel, .arrayLayer = request.arrayLayer};
    region.offsetX = request.offsetX;
    region.offsetY = request.offsetY;
    region.offsetZ = 0;
    region.width = request.width;
    region.height = request.height;
    region.depth = 1;

    const auto copyStart = std::chrono::steady_clock::now();
    auto copyResult = state_->device->CopyBufferToTexture(staging, request.dst, region);
    const auto copyEnd = std::chrono::steady_clock::now();
    state_->device->DestroyBuffer(staging);
    if (copyResult.IsErr()) {
        (void)FailUpload(ticket);
        return duct::PropagateError(std::move(copyResult).TakeError(),
                                    "GpuRuntime::UploadTexture2D: copy failed");
    }
    {
        std::lock_guard lock(state_->mutex);
        ++state_->uploadSubmissionDiagnostics.stagingCopyOperationCount;
        state_->uploadSubmissionDiagnostics.stagingCopyBytes += layout.copyRequiredBytes;
        ++state_->uploadSubmissionDiagnostics.blockingSubmissionCount;
        state_->uploadSubmissionDiagnostics.blockingSubmissionNanoseconds +=
            static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(copyEnd - copyStart).count());
        state_->uploadSubmissionDiagnostics.maxCopyOperationsPerSubmission = (std::max)(
            state_->uploadSubmissionDiagnostics.maxCopyOperationsPerSubmission, std::uint64_t{1});
    }

    auto residentResult =
        MarkUploadResident(ticket, GpuUploadVisibilityProof{.synchronousCopyComplete = true});
    if (residentResult.IsErr()) {
        (void)FailUpload(ticket);
        return Result<GpuUploadTicket>::Err(std::move(residentResult).TakeError());
    }
    return Result<GpuUploadTicket>::Ok(ticket);
}

auto GpuRuntime::AdvanceUploadSubmittedFromWorker(GpuUploadTicket /*ticket*/,
                                                  rhi::GpuRetirementToken /*token*/)
    -> Result<void> {
    auto stateValidation =
        ValidateRuntimeState(state_, "GpuRuntime::AdvanceUploadSubmittedFromWorker");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    return Result<void>::Err(ErrorCode::InvalidData,
                             "GpuUploadTicket: Submitted advancement is render-owner-only",
                             duct::ErrorSubsystem::Rendering);
}

auto GpuRuntime::AdvanceUploadSubmittedByRenderOwner(GpuUploadTicket ticket,
                                                     rhi::GpuRetirementToken token)
    -> Result<void> {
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
    if (!(record.ticket == ticket) || record.state != GpuTicketState::Staged) {
        return MakeInvalidData("GpuUploadTicket: upload must be Staged before submit");
    }

    record.retireToken = token;
    record.state = GpuTicketState::Submitted;
    for (auto& ringRecord : state_->stagingRingRecords) {
        if (ringRecord.active && ringRecord.ticket == ticket) {
            ringRecord.retireToken = token;
            ringRecord.submitted = true;
            break;
        }
    }
    return Result<void>::Ok();
}

auto GpuRuntime::MarkUploadResident(GpuUploadTicket ticket, const GpuUploadVisibilityProof& proof)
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
        record.state == GpuTicketState::Staged) {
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
        record.state = GpuTicketState::Resident;
        record.targetResidencyPublished = true;
        return Result<void>::Ok();
    }
    if (record.path == UploadPath::StagingCopy && record.state == GpuTicketState::Staged) {
        if (!proof.synchronousCopyComplete) {
            return MakeInvalidData(
                "GpuUploadTicket: staging upload requires synchronous copy completion or GPU "
                "retirement proof");
        }
        record.state = GpuTicketState::Resident;
        record.targetResidencyPublished = true;
        for (auto& ringRecord : state_->stagingRingRecords) {
            if (ringRecord.active && ringRecord.ticket == ticket) {
                ringRecord.active = false;
                break;
            }
        }
        return Result<void>::Ok();
    }
    if (record.state != GpuTicketState::Submitted &&
        record.state != GpuTicketState::WaitingForGpu) {
        return MakeInvalidData("GpuUploadTicket: upload is not waiting for GPU progress");
    }
    if (!state_->device->IsGpuProgressRetired(record.retireToken.progress)) {
        if (record.state == GpuTicketState::Submitted) {
            record.state = GpuTicketState::WaitingForGpu;
        }
        return MakeInvalidData("GpuUploadTicket: upload is not retired by GPU progress");
    }
    if (!proof.gpuRetirementComplete) {
        return MakeInvalidData("GpuUploadTicket: staging upload requires retired GPU proof");
    }

    record.state = GpuTicketState::Resident;
    record.targetResidencyPublished = true;
    for (auto& ringRecord : state_->stagingRingRecords) {
        if (ringRecord.active && ringRecord.ticket == ticket) {
            ringRecord.active = false;
            break;
        }
    }
    return Result<void>::Ok();
}

auto GpuRuntime::GetUploadState(GpuUploadTicket ticket) const -> Result<GpuTicketState> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::GetUploadState");
    if (stateValidation.IsErr()) {
        return RuntimeStateError<GpuTicketState>(std::move(stateValidation));
    }
    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->uploads.size()) {
        return Result<GpuTicketState>::Err(ErrorCode::InvalidData,
                                           "GpuUploadTicket: stale or invalid handle",
                                           duct::ErrorSubsystem::Rendering);
    }
    const auto& record = state_->uploads[ticket.index];
    if (!(record.ticket == ticket)) {
        return Result<GpuTicketState>::Err(ErrorCode::InvalidData,
                                           "GpuUploadTicket: stale or invalid handle",
                                           duct::ErrorSubsystem::Rendering);
    }
    return Result<GpuTicketState>::Ok(record.state);
}

auto GpuRuntime::GetUploadInfo(GpuUploadTicket ticket) const -> Result<GpuUploadTicketInfo> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::GetUploadInfo");
    if (stateValidation.IsErr()) {
        return RuntimeStateError<GpuUploadTicketInfo>(std::move(stateValidation));
    }
    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->uploads.size()) {
        return Result<GpuUploadTicketInfo>::Err(ErrorCode::InvalidData,
                                                "GpuUploadTicket: stale or invalid handle",
                                                duct::ErrorSubsystem::Rendering);
    }
    const auto& record = state_->uploads[ticket.index];
    if (!(record.ticket == ticket)) {
        return Result<GpuUploadTicketInfo>::Err(ErrorCode::InvalidData,
                                                "GpuUploadTicket: stale or invalid handle",
                                                duct::ErrorSubsystem::Rendering);
    }
    return Result<GpuUploadTicketInfo>::Ok(GpuUploadTicketInfo{
        .ticket = record.ticket,
        .path = record.path,
        .state = record.state,
        .target = record.target,
        .size = record.size,
        .stagingOffset = record.stagingOffset,
        .stagingAllocatedBytes = record.stagingAllocatedBytes,
        .flushRequired = record.flushRequired,
        .flushOffset = record.flushOffset,
        .flushSize = record.flushSize,
        .targetResidencyPublished = record.targetResidencyPublished,
        .ownershipTransfer = record.ownershipTransfer,
    });
}

auto GpuRuntime::ConsumeUpload(GpuUploadTicket ticket) -> Result<void> {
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
    if (record.state != GpuTicketState::Resident) {
        return MakeInvalidData("GpuUploadTicket: upload must be Resident before consume");
    }
    record.state = GpuTicketState::Consumed;
    QueueReusableUpload(*state_, record);
    return Result<void>::Ok();
}

auto GpuRuntime::FailUpload(GpuUploadTicket ticket) -> Result<void> {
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
    if (record.state == GpuTicketState::Resident || record.targetResidencyPublished) {
        return MakeInvalidData("GpuUploadTicket: resident upload cannot be failed");
    }
    record.state = GpuTicketState::Failed;
    record.targetResidencyPublished = false;
    for (auto& ringRecord : state_->stagingRingRecords) {
        if (ringRecord.active && ringRecord.ticket == ticket) {
            if (!ringRecord.submitted || !ringRecord.retireToken.IsValid()) {
                ringRecord.active = false;
            }
            break;
        }
    }
    QueueReusableUpload(*state_, record);
    return Result<void>::Ok();
}

auto GpuRuntime::ValidateTextureUploadLayout(const GpuTextureUploadLayoutDesc& desc) const
    -> Result<GpuTextureUploadLayoutInfo> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::ValidateTextureUploadLayout");
    if (stateValidation.IsErr()) {
        return RuntimeStateError<GpuTextureUploadLayoutInfo>(std::move(stateValidation));
    }
    if (desc.width == 0 || desc.height == 0 || desc.depth == 0) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: width/height/depth must be > 0",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.blockCompressed) {
        if (desc.blockWidth == 0 || desc.blockHeight == 0 || desc.bytesPerBlock == 0) {
            return Result<GpuTextureUploadLayoutInfo>::Err(
                ErrorCode::InvalidData,
                "GpuTextureUploadLayout: block-compressed metadata is incomplete",
                duct::ErrorSubsystem::Rendering);
        }
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData,
            "GpuTextureUploadLayout: block-compressed uploads are unsupported",
            duct::ErrorSubsystem::Rendering);
    }

    auto bppResult = UploadBytesPerPixel(desc.format);
    if (bppResult.IsErr()) {
        return Result<GpuTextureUploadLayoutInfo>::Err(std::move(bppResult).TakeError());
    }
    const std::uint64_t bytesPerPixel = bppResult.Unwrap();
    if (desc.width > (std::numeric_limits<std::uint64_t>::max)() / bytesPerPixel) {
        return Result<GpuTextureUploadLayoutInfo>::Err(ErrorCode::InvalidData,
                                                       "GpuTextureUploadLayout: row pitch overflow",
                                                       duct::ErrorSubsystem::Rendering);
    }

    const auto& limits = state_->device->GetFeatureProfile().limits;
    const std::uint64_t tightRowPitch = static_cast<std::uint64_t>(desc.width) * bytesPerPixel;
    const std::uint64_t rowPitch = desc.rowPitch == 0 ? tightRowPitch : desc.rowPitch;
    if (rowPitch < tightRowPitch) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: rowPitch is smaller than tight row",
            duct::ErrorSubsystem::Rendering);
    }
    if (rowPitch > (std::numeric_limits<std::uint64_t>::max)() / desc.height) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: slice pitch overflow",
            duct::ErrorSubsystem::Rendering);
    }
    const std::uint64_t minSlicePitch = rowPitch * desc.height;
    const std::uint64_t slicePitch = desc.slicePitch == 0 ? minSlicePitch : desc.slicePitch;
    if (slicePitch < minSlicePitch) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: slicePitch is smaller than rows",
            duct::ErrorSubsystem::Rendering);
    }
    if (slicePitch > (std::numeric_limits<std::uint64_t>::max)() / desc.depth) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: required size overflow",
            duct::ErrorSubsystem::Rendering);
    }
    const std::uint64_t rowAlignment =
        limits.bufferCopyRowPitchAlignment == 0 ? 1 : limits.bufferCopyRowPitchAlignment;
    if (rowAlignment > 1 &&
        tightRowPitch > (std::numeric_limits<std::uint64_t>::max)() - (rowAlignment - 1U)) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: copy row pitch overflow",
            duct::ErrorSubsystem::Rendering);
    }
    const std::uint64_t copyRowPitch = AlignUp(tightRowPitch, rowAlignment);
    if (copyRowPitch > (std::numeric_limits<std::uint64_t>::max)() / desc.height) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: copy slice pitch overflow",
            duct::ErrorSubsystem::Rendering);
    }
    const std::uint64_t copySlicePitch = copyRowPitch * desc.height;
    if (copySlicePitch > (std::numeric_limits<std::uint64_t>::max)() / desc.depth) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: copy required size overflow",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<GpuTextureUploadLayoutInfo>::Ok(GpuTextureUploadLayoutInfo{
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
