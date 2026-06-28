#include "engine/rendering/gpu_runtime/gpu_runtime_internal.h"

namespace duct::gpu_runtime {

auto GpuRuntime::StageUpload(const GpuUploadDesc& desc) -> Result<GpuUploadTicket> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::StageUpload");
    if (stateValidation.IsErr()) {
        return RuntimeStateError<GpuUploadTicket>(stateValidation);
    }
    auto targetValidation = ValidateUploadTarget(desc);
    if (targetValidation.IsErr()) {
        return Result<GpuUploadTicket>::Err(targetValidation.GetError(),
                                            std::string(targetValidation.GetMessage()));
    }

    std::lock_guard lock(state_->mutex);
    if (desc.path == UploadPath::DirectWriteDeviceLocalHostVisible && desc.target.resident) {
        if (!desc.target.lastUseProgress.IsValid()) {
            return Result<GpuUploadTicket>::Err(
                ErrorCode::InvalidData,
                "GpuUploadTicket: direct-write update requires explicit last-use progress; use "
                "StagingCopy or a per-frame/ring-buffered update path");
        }
        if (!state_->device->IsGpuProgressRetired(desc.target.lastUseProgress)) {
            return Result<GpuUploadTicket>::Err(
                ErrorCode::InvalidData,
                "GpuUploadTicket: direct-write update requires retired last-use progress; use "
                "StagingCopy or a per-frame/ring-buffered update path");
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
            return Result<GpuUploadTicket>::Err(offsetResult.GetError(),
                                                std::string(offsetResult.GetMessage()));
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
        return RuntimeStateError<GpuUploadTicket>(stateValidation);
    }
    return StageUpload(GpuUploadDesc{
        .path = path,
        .target = GpuResourceSubrange{.kind = GpuUploadResourceKind::Buffer, .byteSize = size},
        .size = size,
        .debugName = debugName,
    });
}

auto GpuRuntime::UploadBuffer(const GpuBufferUploadRequest& request)
    -> Result<GpuUploadTicket> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::UploadBuffer");
    if (stateValidation.IsErr()) {
        return RuntimeStateError<GpuUploadTicket>(stateValidation);
    }
    if (!request.dst.IsValid()) {
        return Result<GpuUploadTicket>::Err(ErrorCode::InvalidData,
                                            "GpuRuntime::UploadBuffer: invalid buffer handle");
    }
    if (request.data.empty()) {
        return Result<GpuUploadTicket>::Err(ErrorCode::InvalidData,
                                            "GpuRuntime::UploadBuffer: data must not be empty");
    }
    if (request.dstOffset + request.data.size() < request.dstOffset) {
        return Result<GpuUploadTicket>::Err(ErrorCode::InvalidData,
                                            "GpuRuntime::UploadBuffer: offset + size overflow");
    }

    auto infoResult = state_->device->GetBufferInfo(request.dst);
    if (infoResult.IsErr()) {
        return Result<GpuUploadTicket>::Err(
            infoResult.GetError(),
            "GpuRuntime::UploadBuffer: buffer info query failed: " +
                std::string(infoResult.GetMessage()));
    }
    const auto info = infoResult.Unwrap();
    if (request.dstOffset + request.data.size() > info.size) {
        return Result<GpuUploadTicket>::Err(
            ErrorCode::InvalidData, "GpuRuntime::UploadBuffer: upload exceeds buffer size");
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
        auto writeResult = state_->device->WriteBuffer(request.dst, request.dstOffset, request.data);
        if (writeResult.IsErr()) {
            (void)FailUpload(ticket);
            return Result<GpuUploadTicket>::Err(
                writeResult.GetError(),
                "GpuRuntime::UploadBuffer: direct write failed: " +
                    std::string(writeResult.GetMessage()));
        }
        auto residentResult = MarkUploadResident(
            ticket, GpuUploadVisibilityProof{.directWriteVisible = true});
        if (residentResult.IsErr()) {
            (void)FailUpload(ticket);
            return Result<GpuUploadTicket>::Err(residentResult.GetError(),
                                                std::string(residentResult.GetMessage()));
        }
        return Result<GpuUploadTicket>::Ok(ticket);
    }

    if (info.memoryUsage != rhi::MemoryUsage::GpuOnly) {
        return Result<GpuUploadTicket>::Err(
            ErrorCode::InvalidData,
            "GpuRuntime::UploadBuffer: destination memory usage is not uploadable");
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
        return Result<GpuUploadTicket>::Err(
            stagingResult.GetError(),
            "GpuRuntime::UploadBuffer: staging buffer creation failed: " +
                std::string(stagingResult.GetMessage()));
    }
    const auto staging = stagingResult.Unwrap();

    auto writeResult = state_->device->WriteBuffer(staging, 0, request.data);
    if (writeResult.IsErr()) {
        state_->device->DestroyBuffer(staging);
        (void)FailUpload(ticket);
        return Result<GpuUploadTicket>::Err(
            writeResult.GetError(),
            "GpuRuntime::UploadBuffer: staging write failed: " +
                std::string(writeResult.GetMessage()));
    }

    auto copyResult = state_->device->CopyBuffer(staging, request.dst, 0, request.dstOffset,
                                                 uploadSize);
    state_->device->DestroyBuffer(staging);
    if (copyResult.IsErr()) {
        (void)FailUpload(ticket);
        return Result<GpuUploadTicket>::Err(copyResult.GetError(),
                                            "GpuRuntime::UploadBuffer: copy failed: " +
                                                std::string(copyResult.GetMessage()));
    }

    auto tokenResult =
        state_->device->IssueCompletedGpuRetirementToken(rhi::GpuQueueClass::Copy,
                                                         request.debugName);
    if (tokenResult.IsErr()) {
        (void)FailUpload(ticket);
        return Result<GpuUploadTicket>::Err(tokenResult.GetError(),
                                            std::string(tokenResult.GetMessage()));
    }
    auto submitResult = AdvanceUploadSubmittedByRenderOwner(ticket, tokenResult.Unwrap());
    if (submitResult.IsErr()) {
        (void)FailUpload(ticket);
        return Result<GpuUploadTicket>::Err(submitResult.GetError(),
                                            std::string(submitResult.GetMessage()));
    }
    auto residentResult =
        MarkUploadResident(ticket, GpuUploadVisibilityProof{.gpuRetirementComplete = true});
    if (residentResult.IsErr()) {
        (void)FailUpload(ticket);
        return Result<GpuUploadTicket>::Err(residentResult.GetError(),
                                            std::string(residentResult.GetMessage()));
    }
    return Result<GpuUploadTicket>::Ok(ticket);
}

auto GpuRuntime::UploadTexture2D(const GpuTextureUploadRequest& request)
    -> Result<GpuUploadTicket> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::UploadTexture2D");
    if (stateValidation.IsErr()) {
        return RuntimeStateError<GpuUploadTicket>(stateValidation);
    }
    if (!request.dst.IsValid()) {
        return Result<GpuUploadTicket>::Err(ErrorCode::InvalidData,
                                            "GpuRuntime::UploadTexture2D: invalid texture handle");
    }
    if (request.data.empty()) {
        return Result<GpuUploadTicket>::Err(ErrorCode::InvalidData,
                                            "GpuRuntime::UploadTexture2D: data must not be empty");
    }

    auto textureInfoResult = state_->device->GetTextureInfo(request.dst);
    if (textureInfoResult.IsErr()) {
        return Result<GpuUploadTicket>::Err(
            textureInfoResult.GetError(),
            "GpuRuntime::UploadTexture2D: texture info query failed: " +
                std::string(textureInfoResult.GetMessage()));
    }
    const auto textureInfo = textureInfoResult.Unwrap();
    if (request.format != textureInfo.format) {
        return Result<GpuUploadTicket>::Err(
            ErrorCode::InvalidData, "GpuRuntime::UploadTexture2D: source format mismatch");
    }
    if (request.width == 0 || request.height == 0 ||
        request.offsetX + request.width > textureInfo.width ||
        request.offsetY + request.height > textureInfo.height ||
        request.mipLevel >= textureInfo.mipLevels || request.arrayLayer >= textureInfo.arrayLayers) {
        return Result<GpuUploadTicket>::Err(
            ErrorCode::InvalidData, "GpuRuntime::UploadTexture2D: upload region is invalid");
    }

    auto layoutResult = ValidateTextureUploadLayout(GpuTextureUploadLayoutDesc{
        .format = request.format,
        .width = request.width,
        .height = request.height,
        .rowPitch = request.rowPitch,
        .slicePitch = request.slicePitch,
    });
    if (layoutResult.IsErr()) {
        return Result<GpuUploadTicket>::Err(layoutResult.GetError(),
                                            std::string(layoutResult.GetMessage()));
    }
    const auto layout = layoutResult.Unwrap();
    if (request.data.size() < layout.requiredBytes) {
        return Result<GpuUploadTicket>::Err(
            ErrorCode::InvalidData, "GpuRuntime::UploadTexture2D: data span is too small");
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
        .byteSize = layout.requiredBytes,
    };

    auto ticketResult = StageUpload(GpuUploadDesc{
        .path = UploadPath::StagingCopy,
        .target = target,
        .size = layout.requiredBytes,
        .debugName = request.debugName,
    });
    if (ticketResult.IsErr()) {
        return ticketResult;
    }
    const auto ticket = ticketResult.Unwrap();

    rhi::BufferDesc stagingDesc{};
    stagingDesc.size = layout.requiredBytes;
    stagingDesc.usage = rhi::BufferUsage::TransferSrc;
    stagingDesc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
    stagingDesc.debugName = "gpu_runtime_texture_upload_staging";
    auto stagingResult = state_->device->CreateBuffer(stagingDesc);
    if (stagingResult.IsErr()) {
        (void)FailUpload(ticket);
        return Result<GpuUploadTicket>::Err(
            stagingResult.GetError(),
            "GpuRuntime::UploadTexture2D: staging buffer creation failed: " +
                std::string(stagingResult.GetMessage()));
    }
    const auto staging = stagingResult.Unwrap();

    auto writeResult = state_->device->WriteBuffer(
        staging, 0, request.data.first(static_cast<std::size_t>(layout.requiredBytes)));
    if (writeResult.IsErr()) {
        state_->device->DestroyBuffer(staging);
        (void)FailUpload(ticket);
        return Result<GpuUploadTicket>::Err(
            writeResult.GetError(),
            "GpuRuntime::UploadTexture2D: staging write failed: " +
                std::string(writeResult.GetMessage()));
    }

    auto bppResult = UploadBytesPerPixel(request.format);
    if (bppResult.IsErr()) {
        state_->device->DestroyBuffer(staging);
        (void)FailUpload(ticket);
        return Result<GpuUploadTicket>::Err(bppResult.GetError(),
                                            std::string(bppResult.GetMessage()));
    }
    const std::uint32_t bytesPerPixel = bppResult.Unwrap();
    rhi::BufferTextureCopyRegion region{};
    region.bufferOffset = 0;
    region.bufferRowLength =
        layout.rowPitch == static_cast<std::uint64_t>(request.width) * bytesPerPixel
            ? 0
            : static_cast<std::uint32_t>(layout.rowPitch / bytesPerPixel);
    region.bufferImageHeight =
        layout.slicePitch == layout.rowPitch * request.height
            ? 0
            : static_cast<std::uint32_t>(layout.slicePitch / layout.rowPitch);
    region.subresource =
        rhi::TextureSubresource{.mipLevel = request.mipLevel, .arrayLayer = request.arrayLayer};
    region.offsetX = request.offsetX;
    region.offsetY = request.offsetY;
    region.offsetZ = 0;
    region.width = request.width;
    region.height = request.height;
    region.depth = 1;

    auto copyResult = state_->device->CopyBufferToTexture(staging, request.dst, region);
    state_->device->DestroyBuffer(staging);
    if (copyResult.IsErr()) {
        (void)FailUpload(ticket);
        return Result<GpuUploadTicket>::Err(copyResult.GetError(),
                                            "GpuRuntime::UploadTexture2D: copy failed: " +
                                                std::string(copyResult.GetMessage()));
    }

    auto tokenResult =
        state_->device->IssueCompletedGpuRetirementToken(rhi::GpuQueueClass::Copy,
                                                         request.debugName);
    if (tokenResult.IsErr()) {
        (void)FailUpload(ticket);
        return Result<GpuUploadTicket>::Err(tokenResult.GetError(),
                                            std::string(tokenResult.GetMessage()));
    }
    auto submitResult = AdvanceUploadSubmittedByRenderOwner(ticket, tokenResult.Unwrap());
    if (submitResult.IsErr()) {
        (void)FailUpload(ticket);
        return Result<GpuUploadTicket>::Err(submitResult.GetError(),
                                            std::string(submitResult.GetMessage()));
    }
    auto residentResult =
        MarkUploadResident(ticket, GpuUploadVisibilityProof{.gpuRetirementComplete = true});
    if (residentResult.IsErr()) {
        (void)FailUpload(ticket);
        return Result<GpuUploadTicket>::Err(residentResult.GetError(),
                                            std::string(residentResult.GetMessage()));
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
                             "GpuUploadTicket: Submitted advancement is render-owner-only");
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
            return MakeInvalidData("GpuUploadTicket: direct-write upload requires visibility proof");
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
        return RuntimeStateError<GpuTicketState>(stateValidation);
    }
    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->uploads.size()) {
        return Result<GpuTicketState>::Err(ErrorCode::InvalidData,
                                           "GpuUploadTicket: stale or invalid handle");
    }
    const auto& record = state_->uploads[ticket.index];
    if (!(record.ticket == ticket)) {
        return Result<GpuTicketState>::Err(ErrorCode::InvalidData,
                                           "GpuUploadTicket: stale or invalid handle");
    }
    return Result<GpuTicketState>::Ok(record.state);
}

auto GpuRuntime::GetUploadInfo(GpuUploadTicket ticket) const -> Result<GpuUploadTicketInfo> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::GetUploadInfo");
    if (stateValidation.IsErr()) {
        return RuntimeStateError<GpuUploadTicketInfo>(stateValidation);
    }
    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->uploads.size()) {
        return Result<GpuUploadTicketInfo>::Err(ErrorCode::InvalidData,
                                                "GpuUploadTicket: stale or invalid handle");
    }
    const auto& record = state_->uploads[ticket.index];
    if (!(record.ticket == ticket)) {
        return Result<GpuUploadTicketInfo>::Err(ErrorCode::InvalidData,
                                                "GpuUploadTicket: stale or invalid handle");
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
        return RuntimeStateError<GpuTextureUploadLayoutInfo>(stateValidation);
    }
    if (desc.width == 0 || desc.height == 0 || desc.depth == 0) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: width/height/depth must be > 0");
    }
    if (desc.blockCompressed) {
        if (desc.blockWidth == 0 || desc.blockHeight == 0 || desc.bytesPerBlock == 0) {
            return Result<GpuTextureUploadLayoutInfo>::Err(
                ErrorCode::InvalidData,
                "GpuTextureUploadLayout: block-compressed metadata is incomplete");
        }
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData,
            "GpuTextureUploadLayout: block-compressed uploads are unsupported in RF-10.6");
    }

    auto bppResult = UploadBytesPerPixel(desc.format);
    if (bppResult.IsErr()) {
        return Result<GpuTextureUploadLayoutInfo>::Err(bppResult.GetError(),
                                                       std::string(bppResult.GetMessage()));
    }
    const std::uint64_t bytesPerPixel = bppResult.Unwrap();
    if (desc.width > (std::numeric_limits<std::uint64_t>::max)() / bytesPerPixel) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: row pitch overflow");
    }

    const auto& limits = state_->device->GetFeatureProfile().limits;
    const std::uint64_t tightRowPitch = static_cast<std::uint64_t>(desc.width) * bytesPerPixel;
    const std::uint64_t rowPitch = desc.rowPitch == 0 ? tightRowPitch : desc.rowPitch;
    if (rowPitch < tightRowPitch) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: rowPitch is smaller than tight row");
    }
    if (rowPitch % limits.bufferCopyRowPitchAlignment != 0) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData,
            "GpuTextureUploadLayout: rowPitch violates RHI buffer copy row alignment");
    }
    if (rowPitch > (std::numeric_limits<std::uint64_t>::max)() / desc.height) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: slice pitch overflow");
    }
    const std::uint64_t tightSlicePitch = rowPitch * desc.height;
    const std::uint64_t slicePitch = desc.slicePitch == 0 ? tightSlicePitch : desc.slicePitch;
    if (slicePitch < tightSlicePitch) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: slicePitch is smaller than rows");
    }
    if (slicePitch > (std::numeric_limits<std::uint64_t>::max)() / desc.depth) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: required size overflow");
    }
    return Result<GpuTextureUploadLayoutInfo>::Ok(GpuTextureUploadLayoutInfo{
        .rowPitch = rowPitch,
        .slicePitch = slicePitch,
        .requiredBytes = slicePitch * desc.depth,
    });
}

} // namespace duct::gpu_runtime
