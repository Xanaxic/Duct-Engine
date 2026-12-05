#include "engine/rendering/d3d12/d3d12_device_internal.h"

#include "d3d12_device_util.h"
#include "engine/rendering/d3d12/d3d12_presentation_target.h"
#include "engine/rendering/d3d12/d3d12_resource_state.h"
#include "engine/rendering/d3d12/resources/d3d12_device_resource_util_internal.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/rhi/rhi_barrier_batch.h"

#include <algorithm>
#include <format>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

namespace duct::rhi::d3d12 {

namespace {

[[nodiscard]] auto BarrierStateMismatch(std::string_view kind, std::string_view name,
                                        std::uint32_t index, std::uint32_t generation,
                                        ResourceState tracked, D3D12_RESOURCE_STATES native,
                                        const ResourceBarrierDesc& barrier,
                                        D3D12_RESOURCE_STATES expectedNative) -> Result<void> {
    const std::string_view graphName = barrier.debugName ? barrier.debugName : "";
    return Result<void>::Err(
        ErrorCode::InvalidData,
        std::format("TransitionResources: {} before state does not match tracked state for "
                    "'{}' (barrier '{}', handle {}:{}, trackedState={}, trackedNative={:#x}, "
                    "before={}, beforeNative={:#x}, after={})",
                    kind, name, graphName, index, generation, ResourceStateName(tracked),
                    static_cast<unsigned>(native), ResourceStateName(barrier.before),
                    static_cast<unsigned>(expectedNative), ResourceStateName(barrier.after)),
        ErrorSubsystem::Rendering);
}

[[nodiscard]] auto ToD3D12PrimitiveTopology(PrimitiveTopology topology) noexcept
    -> D3D_PRIMITIVE_TOPOLOGY {
    switch (topology) {
    case PrimitiveTopology::TriangleList:
        return D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    case PrimitiveTopology::LineList:
        return D3D_PRIMITIVE_TOPOLOGY_LINELIST;
    }
    return D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
}

[[nodiscard]] auto StagesCoveredByRange(ShaderStageMask requested,
                                        ShaderStageMask available) noexcept -> bool {
    const auto requestedBits = static_cast<std::uint32_t>(requested);
    const auto availableBits = static_cast<std::uint32_t>(available);
    return (requestedBits & ~availableBits) == 0;
}

[[nodiscard]] auto ValidateRenderingInfo(const RenderingInfo& info) -> Result<void> {
    if (info.renderWidth == 0 || info.renderHeight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: render extent must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!info.hasColor) {
        if (!info.hasDepth) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "BeginRendering: requires a color or depth attachment",
                                     ErrorSubsystem::Rendering);
        }
        return Result<void>::Ok();
    }
    if (info.colorAttachment.format == Format::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: color attachment format is undefined",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (IsDepthFormat(info.colorAttachment.format)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: color attachment format must be a color format",
                                 duct::ErrorSubsystem::Rendering);
    }

    if (info.colorAttachment.target.kind == RenderingAttachmentTargetKind::PresentationTarget &&
        (!info.colorAttachment.target.presentationTarget.IsValid() ||
         info.colorAttachment.target.texture.IsValid())) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "BeginRendering: presentation attachment requires only a valid target handle",
            ErrorSubsystem::Rendering);
    }
    if (info.colorAttachment.target.kind == RenderingAttachmentTargetKind::Texture &&
        (!info.colorAttachment.target.texture.IsValid() ||
         info.colorAttachment.target.presentationTarget.IsValid())) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "BeginRendering: texture attachment requires only a valid texture handle",
            ErrorSubsystem::Rendering);
    }
    if (info.colorAttachment.target.kind == RenderingAttachmentTargetKind::Texture &&
        info.colorAttachment.finalState == ResourceState::Present) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: texture target finalState must not be Present",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (info.colorAttachment.finalState == ResourceState::DepthWrite ||
        info.colorAttachment.finalState == ResourceState::DepthRead) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: color attachment finalState must not be a depth "
                                 "state",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateDepthAttachment(const RenderingInfo& info,
                                           const TextureInfo& depthTextureInfo) -> Result<void> {
    if (info.depthAttachment.target.kind != RenderingAttachmentTargetKind::Texture) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: depth attachment target must be Texture",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsDepthFormat(info.depthAttachment.format)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: depth attachment format must be a depth format",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsAllowedDepthTextureUsage(depthTextureInfo.format, depthTextureInfo.usage)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: depth texture requires DepthStencilAttachment; "
                                 "only Sampled, TransferSrc and "
                                 "TransferDst may be added",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (depthTextureInfo.format != info.depthAttachment.format) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "BeginRendering: depth texture format does not match depth attachment format",
            duct::ErrorSubsystem::Rendering);
    }
    if (info.renderWidth > depthTextureInfo.width || info.renderHeight > depthTextureInfo.height) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: render extent exceeds depth texture extent",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!std::isfinite(info.depthAttachment.clearDepth)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: clearDepth must be finite",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (info.depthAttachment.clearDepth < 0.0f || info.depthAttachment.clearDepth > 1.0f) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: clearDepth must be in [0.0, 1.0]",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (info.depthAttachment.finalState != ResourceState::DepthWrite &&
        info.depthAttachment.finalState != ResourceState::DepthRead) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "BeginRendering: depth attachment finalState must be DepthWrite or DepthRead",
            duct::ErrorSubsystem::Rendering);
    }
    if (info.depthAttachment.finalState == ResourceState::DepthRead &&
        info.depthAttachment.loadOp != LoadOp::Load) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: read-only depth attachment requires Load",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (info.depthAttachment.finalState == ResourceState::DepthRead &&
        info.depthAttachment.storeOp != StoreOp::None) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: read-only depth attachment requires None storeOp",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidatePipelineAttachmentFormats(Format renderingColorFormat,
                                                     bool renderingHasDepth,
                                                     Format renderingDepthFormat,
                                                     Format pipelineColorFormat,
                                                     Format pipelineDepthFormat) -> Result<void> {
    if (renderingColorFormat != pipelineColorFormat) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "SetPipeline: pipeline color attachment format does not match active rendering",
            duct::ErrorSubsystem::Rendering);
    }
    if (renderingHasDepth) {
        if (pipelineDepthFormat == Format::Undefined) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "SetPipeline: active rendering has depth but pipeline has no depth format",
                duct::ErrorSubsystem::Rendering);
        }
        if (renderingDepthFormat != pipelineDepthFormat) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "SetPipeline: pipeline depth attachment format does not match active rendering",
                duct::ErrorSubsystem::Rendering);
        }
    } else if (pipelineDepthFormat != Format::Undefined) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "SetPipeline: pipeline declares depth but active rendering has no depth attachment",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidatePushConstantRangeCoverage(const RootSignaturePlan& plan,
                                                     ShaderStageMask stages, std::uint32_t offset,
                                                     std::span<const std::byte> data)
    -> Result<const RootConstantRange*> {
    const auto end = static_cast<std::uint64_t>(offset) + static_cast<std::uint64_t>(data.size());
    for (const RootConstantRange& range : plan.rootConstants) {
        const auto rangeEnd = static_cast<std::uint64_t>(range.offsetBytes) + range.sizeBytes;
        if (offset >= range.offsetBytes && end <= rangeEnd &&
            StagesCoveredByRange(stages, range.stages)) {
            return Result<const RootConstantRange*>::Ok(&range);
        }
    }
    return Result<const RootConstantRange*>::Err(
        ErrorCode::InvalidData,
        "PushConstants: stages/offset/size are not covered by pipeline layout ranges",
        duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] bool IsSharedRayBuildMesh(const BufferInfo& info) {
    return info.memoryUsage == MemoryUsage::GpuOnly &&
           HasAnyFlag(info.usage, BufferUsage::AccelerationStructureBuildInput) &&
           HasAnyFlag(info.usage, BufferUsage::Vertex | BufferUsage::Index);
}

} // namespace

using namespace device_detail;

auto Device::Impl::CommandList::ExpectBatchEntryStates(std::span<const ResourceBarrierDesc> states)
    -> Result<void> {
    DUCT_TRY(RequireRecording("D3D12 batch entry state"));
    const auto predict = [&](auto& recorded, auto handle, ResourceState state,
                             D3D12_RESOURCE_STATES native) {
        if (commandList_.GetType() == D3D12_COMMAND_LIST_TYPE_COMPUTE &&
            (native & D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE) != 0)
            native = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        SetRecordedState(recorded, handle, state, native);
        return native;
    };
    for (const auto& state : states) {
        D3D12_RESOURCE_STATES native;
        if (state.kind == ResourceBarrierKind::Texture) {
            DUCT_TRY_ASSIGN(native, ToD3D12TextureState(state.before));
            native = predict(recordedTextureStates_, state.texture.texture, state.before, native);
        } else {
            DUCT_TRY_ASSIGN(const auto buffer,
                            owner_.registries_.buffers.Lookup(state.buffer, "D3D12 batch entry"));
            DUCT_TRY_ASSIGN(native, ToD3D12BufferState(state.before));
            if (buffer.get().info.memoryUsage == MemoryUsage::CpuToGpu)
                native = buffer.get().nativeState;
            native = predict(recordedBufferStates_, state.buffer, state.before, native);
        }
        entryStates_.emplace_back(state, native);
    }
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::ValidateBatchEntryStates(const BatchResourceStates& prior) const
    -> Result<void> {
    const auto validate = [](const auto& states, const auto& registry, auto handle,
                             BatchResourceStates::State expected) -> Result<void> {
        const auto found = states.find(handle);
        BatchResourceStates::State actual;
        if (found != states.end()) {
            actual = found->second;
        } else {
            DUCT_TRY_ASSIGN(const auto entry, registry.Lookup(handle, "D3D12 batch entry state"));
            actual = {entry.get().currentState, entry.get().nativeState};
        }
        if (actual != expected)
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "D3D12 producer did not establish the expected entry state",
                                     ErrorSubsystem::Rendering);
        return Result<void>::Ok();
    };
    for (const auto& [state, native] : entryStates_) {
        if (state.kind == ResourceBarrierKind::Texture)
            DUCT_TRY(validate(prior.textures, owner_.registries_.textures, state.texture.texture,
                              {state.before, native}));
        else
            DUCT_TRY(validate(prior.buffers, owner_.registries_.buffers, state.buffer,
                              {state.before, native}));
    }
    return Result<void>::Ok();
}

void Device::Impl::CommandList::AccumulateBatchExitStates(BatchResourceStates& prior) const {
    for (const auto& state : recordedTextureStates_)
        prior.textures.insert_or_assign(state.handle,
                                        BatchResourceStates::State{state.state, state.native});
    for (const auto& state : recordedBufferStates_)
        prior.buffers.insert_or_assign(state.handle,
                                       BatchResourceStates::State{state.state, state.native});
}

template <typename Handle, typename Record>
auto Device::Impl::CommandList::GetRecordedState(
    const std::vector<RecordedResourceState<Handle>>& states, Handle handle,
    const Record& record) noexcept -> RecordedResourceState<Handle> {
    const auto it = std::ranges::find(states, handle, &RecordedResourceState<Handle>::handle);
    return it == states.end()
               ? RecordedResourceState<Handle>{handle, record.currentState, record.nativeState}
               : *it;
}

template <typename Handle>
void Device::Impl::CommandList::SetRecordedState(std::vector<RecordedResourceState<Handle>>& states,
                                                 Handle handle, ResourceState state,
                                                 D3D12_RESOURCE_STATES native) {
    const auto it = std::ranges::find(states, handle, &RecordedResourceState<Handle>::handle);
    if (it == states.end())
        states.push_back({handle, state, native});
    else
        *it = {handle, state, native};
}

void Device::Impl::CommandList::MarkSubmitted() noexcept {
    // Multiple lists can record against the committed state. A discarded list never restores
    // registry values, because only native submission publishes its state changes.
    const auto publish = [](auto& registry, const auto& states) {
        for (const auto& state : states) {
            auto record = registry.Lookup(state.handle, "Commit submitted D3D12 state");
            if (record.IsOk()) {
                record.Unwrap().get().currentState = state.state;
                record.Unwrap().get().nativeState = state.native;
            }
        }
    };
    publish(owner_.registries_.textures, recordedTextureStates_);
    publish(owner_.registries_.buffers, recordedBufferStates_);
    publish(owner_.registries_.accelerationStructures, recordedAsStates_);
    state_ = State::Submitted;
}

Device::Impl::CommandList::~CommandList() {
    // Submit has already assigned each used buffer its real progress. Aborted command lists
    // have no last use and release immediately; submitted scratch uses the normal registry retire.
    for (auto buffer : copyScratch_)
        owner_.DestroyBuffer(buffer);
}

auto Device::Impl::CommandList::RequireRecording(const char* operation) const -> Result<void> {
    if (state_ == State::Recording || state_ == State::InRendering) {
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidState,
                             std::string(operation) + ": command list not recording",
                             duct::ErrorSubsystem::Rendering);
}

auto Device::Impl::CommandList::RequireRendering(const char* operation) const -> Result<void> {
    if (state_ == State::InRendering) {
        return Result<void>::Ok();
    }
    if (state_ != State::Recording) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 std::string(operation) + ": command list not recording",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Err(ErrorCode::InvalidData,
                             std::string(operation) + " requires an active rendering pass",
                             duct::ErrorSubsystem::Rendering);
}

auto Device::Impl::CommandList::ValidateBoundGraphicsPipeline(const char* operation) const
    -> Result<void> {
    if (!hasBoundGraphicsPipeline_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) + " requires a graphics pipeline bound",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (activeHasDepth_ && activeDepthFinalState_ == ResourceState::DepthRead &&
        boundPipelineWritesDepth_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Draw: read-only depth attachment rejects depth-writing pipeline",
                                 duct::ErrorSubsystem::Rendering);
    }
    return ValidatePipelineAttachmentFormats(
        activeColorAttachmentFormat_, activeHasDepth_, activeDepthAttachmentFormat_,
        boundPipelineColorAttachmentFormat_, boundPipelineDepthAttachmentFormat_);
}

void Device::Impl::CommandList::TrackBindGroupUse(BindGroupHandle bindGroup) {
    uses_.bindGroups.Track(bindGroup, uses_.recordEpoch);
}

void Device::Impl::CommandList::TrackBufferUse(BufferHandle buffer) {
    uses_.buffers.Track(buffer, uses_.recordEpoch);
}

void Device::Impl::CommandList::TrackAccelerationStructureUse(AccelerationStructureHandle handle) {
    uses_.accelerationStructures.Track(handle, uses_.recordEpoch);
}

void Device::Impl::CommandList::TrackTextureUse(TextureHandle texture) {
    uses_.textures.Track(texture, uses_.recordEpoch);
}

void Device::Impl::CommandList::TrackPipelineLayoutUse(PipelineHandle pipelineLayout) {
    uses_.pipelineLayouts.Track(pipelineLayout, uses_.recordEpoch);
}

void Device::Impl::CommandList::TrackGraphicsPipelineUse(PipelineHandle pipeline) {
    uses_.graphicsPipelines.Track(pipeline, uses_.recordEpoch);
}

auto Device::Impl::CommandList::Begin() -> Result<void> {
    if (state_ != State::Initial) {
        return Result<void>::Err(ErrorCode::InvalidState, "Command list already begun",
                                 duct::ErrorSubsystem::Rendering);
    }

    activeColorAttachmentFormat_ = Format::Undefined;
    activeDepthAttachmentFormat_ = Format::Undefined;
    activeHasDepth_ = false;
    activeExternalTransitions_ = false;
    activeColorTarget_ = {};
    activeDepthTarget_ = {};
    activeColorFinalState_ = ResourceState::Present;
    activeDepthFinalState_ = ResourceState::DepthWrite;
    hasBoundGraphicsPipeline_ = false;
    boundPipeline_.Reset();
    boundPipelineLayout_.Reset();
    boundPipelineColorAttachmentFormat_ = Format::Undefined;
    boundPipelineDepthAttachmentFormat_ = Format::Undefined;
    boundPipelineWritesDepth_ = false;
    requiredVertexSlots_ = 0;
    boundVertexSlots_ = 0;
    hasBoundIndexBuffer_ = false;
    uses_.Begin();
    computeLayout_.Reset();
    state_ = State::Recording;
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::End() -> Result<void> {
    if (state_ == State::InRendering) {
        return Result<void>::Err(ErrorCode::InvalidState, "Must call EndRendering before End",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (state_ != State::Recording) {
        return Result<void>::Err(ErrorCode::InvalidState, "Command list not recording",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (presentation_) {
        auto closed = owner_.frameExecutor_.CloseCurrentCommandList();
        if (closed.IsErr()) {
            state_ = State::CloseFailed;
            return closed;
        }
    } else {
        const auto hr = commandList_.Close();
        if (FAILED(hr)) {
            state_ = State::CloseFailed;
            return Result<void>::Err(MakeError(owner_.deviceLostTracker_, "Close D3D12 queue list",
                                               hr, owner_.device_.Get()));
        }
    }
    state_ = State::Executable;
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::BeginRendering(const RenderingInfo& info) -> Result<void> {
    if (commandList_.GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT ||
        (!presentation_ && info.hasColor &&
         info.colorAttachment.target.kind == RenderingAttachmentTargetKind::PresentationTarget))
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Operation requires a compatible GPU command list",
                                 ErrorSubsystem::Rendering);
    if (state_ != State::Recording) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 state_ == State::InRendering ? "Already in rendering pass"
                                                              : "Command list not recording",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto validation = ValidateRenderingInfo(info);
    if (validation.IsErr()) {
        return validation;
    }

    ID3D12Resource* colorResource = nullptr;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
    D3D12_RESOURCE_STATES colorFinalNative = D3D12_RESOURCE_STATE_PRESENT;
    TextureRecord* colorTextureRecord = nullptr;

    if (info.hasColor) {
        if (info.colorAttachment.target.kind == RenderingAttachmentTargetKind::PresentationTarget) {
            auto targetRecord = owner_.ResolveActivePresentationTarget(
                info.colorAttachment.target.presentationTarget, "BeginRendering");
            if (targetRecord.IsErr()) {
                return Result<void>::Err(std::move(targetRecord).TakeError());
            }
            const PresentationTarget* target = targetRecord.Unwrap().target;
            if (info.colorAttachment.finalState != ResourceState::Present) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "BeginRendering: presentation target must end in Present",
                                         duct::ErrorSubsystem::Rendering);
            }
            if (info.colorAttachment.format != target->GetFormat()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "BeginRendering: presentation target format does not match attachment format",
                    ErrorSubsystem::Rendering);
            }
            if (info.renderWidth > target->GetWidth() || info.renderHeight > target->GetHeight()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "BeginRendering: render extent exceeds presentation extent",
                    duct::ErrorSubsystem::Rendering);
            }
            colorResource = target->GetCurrentBackBuffer();
            if (colorResource == nullptr) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "BeginRendering: presentation back buffer is not available",
                    duct::ErrorSubsystem::Rendering);
            }
            rtv = target->GetCurrentRtv();
            if (rtv.ptr == 0) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "BeginRendering: presentation target RTV is unavailable",
                                         duct::ErrorSubsystem::Rendering);
            }
        } else {
            auto textureResult = owner_.registries_.textures.Lookup(
                info.colorAttachment.target.texture, "BeginRendering color texture");
            if (textureResult.IsErr()) {
                return duct::PropagateError(std::move(textureResult).TakeError(), "BeginRendering");
            }
            TextureRecord& texture = textureResult.Unwrap().get();
            if (!HasAnyFlag(texture.info.usage, TextureUsage::ColorAttachment)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "BeginRendering: texture target must have ColorAttachment usage",
                    duct::ErrorSubsystem::Rendering);
            }
            if (texture.info.format != info.colorAttachment.format) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "BeginRendering: texture target format does not match attachment format",
                    duct::ErrorSubsystem::Rendering);
            }
            if (info.renderWidth > texture.info.width || info.renderHeight > texture.info.height) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "BeginRendering: render extent exceeds texture extent",
                                         duct::ErrorSubsystem::Rendering);
            }
            if (!texture.hasRtv) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "BeginRendering: texture target has no D3D12 RTV owner",
                                         duct::ErrorSubsystem::Rendering);
            }
            auto finalNative = ToD3D12TextureState(info.colorAttachment.finalState);
            if (finalNative.IsErr()) {
                return duct::PropagateError(std::move(finalNative).TakeError(), "BeginRendering");
            }
            colorFinalNative = finalNative.Unwrap();
            colorResource = texture.resource.Get();
            rtv = texture.rtv;
            colorTextureRecord = &texture;
            TrackTextureUse(info.colorAttachment.target.texture);
        }
    }

    D3D12_CPU_DESCRIPTOR_HANDLE dsv{};
    D3D12_CPU_DESCRIPTOR_HANDLE* dsvPtr = nullptr;
    TextureRecord* depthTextureRecord = nullptr;
    D3D12_RESOURCE_STATES depthRenderingNative = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    D3D12_RESOURCE_STATES depthFinalNative = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    if (info.hasDepth) {
        auto depthResult = owner_.registries_.textures.Lookup(info.depthAttachment.target.texture,
                                                              "BeginRendering depth texture");
        if (depthResult.IsErr()) {
            return duct::PropagateError(std::move(depthResult).TakeError(), "BeginRendering");
        }
        TextureRecord& depthTexture = depthResult.Unwrap().get();
        auto depthValidation = ValidateDepthAttachment(info, depthTexture.info);
        if (depthValidation.IsErr()) {
            return depthValidation;
        }
        if (!depthTexture.hasDsv) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "BeginRendering: depth texture has no D3D12 DSV owner",
                                     duct::ErrorSubsystem::Rendering);
        }
        auto finalNative = ToD3D12TextureState(info.depthAttachment.finalState);
        if (finalNative.IsErr()) {
            return duct::PropagateError(std::move(finalNative).TakeError(), "BeginRendering");
        }
        depthFinalNative = finalNative.Unwrap();
        depthRenderingNative = info.depthAttachment.finalState == ResourceState::DepthRead
                                   ? D3D12_RESOURCE_STATE_DEPTH_READ
                                   : D3D12_RESOURCE_STATE_DEPTH_WRITE;
        dsv = info.depthAttachment.finalState == ResourceState::DepthRead ? depthTexture.readOnlyDsv
                                                                          : depthTexture.dsv;
        dsvPtr = &dsv;
        depthTextureRecord = &depthTexture;
        TrackTextureUse(info.depthAttachment.target.texture);
    }

    std::vector<D3D12_RESOURCE_BARRIER> barriers;
    if (info.transitionPolicy == RenderingTransitionPolicy::Automatic) {
        if (info.hasColor) {
            if (info.colorAttachment.target.kind ==
                RenderingAttachmentTargetKind::PresentationTarget) {
                AddTransitionBarrier(barriers, colorResource, D3D12_RESOURCE_STATE_PRESENT,
                                     D3D12_RESOURCE_STATE_RENDER_TARGET);
            } else {
                AddTransitionBarrier(barriers, colorResource,
                                     GetRecordedState(recordedTextureStates_,
                                                      info.colorAttachment.target.texture,
                                                      *colorTextureRecord)
                                         .native,
                                     D3D12_RESOURCE_STATE_RENDER_TARGET);
            }
        }
        if (depthTextureRecord != nullptr) {
            AddTransitionBarrier(barriers, depthTextureRecord->resource.Get(),
                                 GetRecordedState(recordedTextureStates_,
                                                  info.depthAttachment.target.texture,
                                                  *depthTextureRecord)
                                     .native,
                                 depthRenderingNative);
        }
    }
    if (!barriers.empty()) {
        commandList_.ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
    }

    // D3D12's legacy render-target API has no load-op parameter. Explicitly discard attachment
    // contents after entering the renderable state so LoadOp::DontCare has the same observable
    // contract as Vulkan dynamic rendering and so CREATE_NOT_ZEROED resources become valid inputs
    // to a subsequent full render-pass overwrite.
    if (info.hasColor && info.colorAttachment.loadOp == LoadOp::DontCare) {
        commandList_.DiscardResource(colorResource, nullptr);
    }
    if (depthTextureRecord != nullptr && info.depthAttachment.loadOp == LoadOp::DontCare) {
        commandList_.DiscardResource(depthTextureRecord->resource.Get(), nullptr);
    }

    if (info.transitionPolicy == RenderingTransitionPolicy::Automatic) {
        if (colorTextureRecord != nullptr) {
            SetRecordedState(recordedTextureStates_, info.colorAttachment.target.texture,
                             ResourceState::ColorAttachment, D3D12_RESOURCE_STATE_RENDER_TARGET);
        }
        if (depthTextureRecord != nullptr) {
            SetRecordedState(recordedTextureStates_, info.depthAttachment.target.texture,
                             info.depthAttachment.finalState, depthRenderingNative);
        }
    }

    commandList_.OMSetRenderTargets(info.hasColor ? 1 : 0, info.hasColor ? &rtv : nullptr, FALSE,
                                    dsvPtr);
    if (info.hasColor && info.colorAttachment.loadOp == LoadOp::Clear) {
        const std::array<float, 4> clearColor{
            info.colorAttachment.clearColor.r,
            info.colorAttachment.clearColor.g,
            info.colorAttachment.clearColor.b,
            info.colorAttachment.clearColor.a,
        };
        commandList_.ClearRenderTargetView(rtv, clearColor.data(), 0, nullptr);
    }
    if (info.hasDepth && info.depthAttachment.loadOp == LoadOp::Clear) {
        commandList_.ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH,
                                           info.depthAttachment.clearDepth, 0, 0, nullptr);
    }

    activeColorAttachmentFormat_ = info.hasColor ? info.colorAttachment.format : Format::Undefined;
    activeDepthAttachmentFormat_ = info.hasDepth ? info.depthAttachment.format : Format::Undefined;
    activeHasDepth_ = info.hasDepth;
    activeExternalTransitions_ = info.transitionPolicy == RenderingTransitionPolicy::External;
    activeColorTarget_ = info.colorAttachment.target;
    activeDepthTarget_ = info.depthAttachment.target;
    activeColorFinalState_ = info.colorAttachment.finalState;
    activeDepthFinalState_ = info.depthAttachment.finalState;
    state_ = State::InRendering;
    (void)colorFinalNative;
    (void)depthFinalNative;
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::EndRendering() -> Result<void> {
    if (state_ != State::InRendering) {
        return Result<void>::Err(ErrorCode::InvalidState, "Not in rendering pass",
                                 duct::ErrorSubsystem::Rendering);
    }

    std::vector<D3D12_RESOURCE_BARRIER> barriers;
    if (!activeExternalTransitions_) {
        if (activeColorAttachmentFormat_ != Format::Undefined) {
            if (activeColorTarget_.kind == RenderingAttachmentTargetKind::PresentationTarget) {
                auto targetRecord = owner_.ResolveActivePresentationTarget(
                    activeColorTarget_.presentationTarget, "EndRendering");
                if (targetRecord.IsErr()) {
                    return Result<void>::Err(std::move(targetRecord).TakeError());
                }
                ID3D12Resource* backBuffer = targetRecord.Unwrap().target->GetCurrentBackBuffer();
                DUCT_ASSERT(backBuffer != nullptr,
                            "Active D3D12 presentation target must retain its back buffer");
                AddTransitionBarrier(barriers, backBuffer, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                     D3D12_RESOURCE_STATE_PRESENT);
            } else {
                auto colorRecordResult = owner_.registries_.textures.Lookup(
                    activeColorTarget_.texture, "EndRendering color texture");
                if (colorRecordResult.IsErr()) {
                    return duct::PropagateError(std::move(colorRecordResult).TakeError(),
                                                "EndRendering");
                }
                TextureRecord& colorRecord = colorRecordResult.Unwrap().get();
                auto finalNative = ToD3D12TextureState(activeColorFinalState_);
                if (finalNative.IsErr()) {
                    return duct::PropagateError(std::move(finalNative).TakeError(), "EndRendering");
                }
                AddTransitionBarrier(barriers, colorRecord.resource.Get(),
                                     GetRecordedState(recordedTextureStates_,
                                                      activeColorTarget_.texture, colorRecord)
                                         .native,
                                     finalNative.Unwrap());
                SetRecordedState(recordedTextureStates_, activeColorTarget_.texture,
                                 activeColorFinalState_, finalNative.Unwrap());
            }
        }
        if (activeHasDepth_) {
            auto depthRecordResult = owner_.registries_.textures.Lookup(
                activeDepthTarget_.texture, "EndRendering depth texture");
            if (depthRecordResult.IsErr()) {
                return duct::PropagateError(std::move(depthRecordResult).TakeError(),
                                            "EndRendering");
            }
            TextureRecord& depthRecord = depthRecordResult.Unwrap().get();
            auto finalNative = ToD3D12TextureState(activeDepthFinalState_);
            if (finalNative.IsErr()) {
                return duct::PropagateError(std::move(finalNative).TakeError(), "EndRendering");
            }
            AddTransitionBarrier(
                barriers, depthRecord.resource.Get(),
                GetRecordedState(recordedTextureStates_, activeDepthTarget_.texture, depthRecord)
                    .native,
                finalNative.Unwrap());
            SetRecordedState(recordedTextureStates_, activeDepthTarget_.texture,
                             activeDepthFinalState_, finalNative.Unwrap());
        }
    }
    if (!barriers.empty()) {
        commandList_.ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
    }

    activeColorAttachmentFormat_ = Format::Undefined;
    activeDepthAttachmentFormat_ = Format::Undefined;
    activeHasDepth_ = false;
    activeExternalTransitions_ = false;
    activeColorTarget_ = {};
    activeDepthTarget_ = {};
    activeColorFinalState_ = ResourceState::Present;
    activeDepthFinalState_ = ResourceState::DepthWrite;
    state_ = State::Recording;
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::BuildAccelerationStructure(
    const AccelerationStructureBuildDesc& desc) -> Result<void> {
    if (state_ != State::Recording) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "D3D12 AS build must record outside rendering",
                                 ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(const auto inputs, owner_.MakeDxrBuildInputs(desc.inputs));
    DUCT_TRY_ASSIGN(const auto sizes, owner_.DxrBuildSizes(inputs));
    DUCT_TRY_ASSIGN(const auto output,
                    owner_.registries_.accelerationStructures.Lookup(desc.result, "DXR result"));
    DUCT_TRY_ASSIGN(const auto scratch,
                    owner_.registries_.buffers.Lookup(desc.scratch, "DXR scratch"));
    const auto& result = output.get();
    const auto& work = scratch.get();
    const auto scratchAddress = work.resource->GetGPUVirtualAddress() + desc.scratchOffset;
    if (result.info.kind != desc.inputs.kind || result.info.buildFlags != desc.inputs.flags ||
        result.info.sizeBytes < sizes.resultBytes ||
        GetRecordedState(recordedAsStates_, desc.result, result).state !=
            ResourceState::AccelerationStructureBuild ||
        GetRecordedState(recordedBufferStates_, desc.scratch, work).state !=
            ResourceState::AccelerationStructureScratch ||
        !HasAnyFlag(work.info.usage, BufferUsage::AccelerationStructureScratch) ||
        desc.scratchOffset > work.info.size ||
        sizes.scratchBytes > work.info.size - desc.scratchOffset ||
        scratchAddress %
                owner_.featureProfile_.limits.minAccelerationStructureScratchOffsetAlignment !=
            0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 AS result or scratch state, range, or kind is invalid",
                                 ErrorSubsystem::Rendering);
    }
    const auto useInput = [&](BufferHandle handle) -> Result<void> {
        DUCT_TRY_ASSIGN(const auto buffer, owner_.registries_.buffers.Lookup(handle, "DXR input"));
        const auto& input = buffer.get();
        const auto state = GetRecordedState(recordedBufferStates_, handle, input);
        const bool promotedMeshRead =
            IsSharedRayBuildMesh(input.info) && state.native == D3D12_RESOURCE_STATE_COMMON &&
            state.state == ResourceState::AccelerationStructureBuildInputRead;
        if (!promotedMeshRead &&
            (state.native & D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE) == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "D3D12 AS input is not shader readable",
                                     ErrorSubsystem::Rendering);
        }
        TrackBufferUse(handle);
        return Result<void>::Ok();
    };
    if (desc.inputs.kind == AccelerationStructureKind::TopLevel) {
        if (desc.inputs.instances.count != 0)
            DUCT_TRY(useInput(desc.inputs.instances.buffer));
    } else {
        for (const auto& geometry : desc.inputs.triangles) {
            DUCT_TRY(useInput(geometry.vertices));
            DUCT_TRY(useInput(geometry.indices));
        }
    }
    const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC build{
        .DestAccelerationStructureData = result.storage.resource->GetGPUVirtualAddress(),
        .Inputs = inputs.Native(),
        .ScratchAccelerationStructureData = scratchAddress,
    };
    commandList_.BuildRaytracingAccelerationStructure(&build, 0, nullptr);
    TrackBufferUse(desc.scratch);
    TrackAccelerationStructureUse(desc.result);
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::TransitionResources(std::span<const ResourceBarrierDesc> barriers)
    -> Result<void> {
    const auto type = commandList_.GetType();
    if (type == D3D12_COMMAND_LIST_TYPE_COPY && !barriers.empty())
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "COPY transitions use COMMON promotion/decay",
                                 ErrorSubsystem::Rendering);
    const auto lower = [type](Result<D3D12_RESOURCE_STATES> state) {
        if (state.IsOk() && type == D3D12_COMMAND_LIST_TYPE_COMPUTE &&
            (state.Unwrap() & D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE) != 0)
            return Result<D3D12_RESOURCE_STATES>::Ok(
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        return state;
    };
    if (std::ranges::any_of(barriers, [](const auto& barrier) {
            return barrier.releaseQueue != barrier.acquireQueue;
        }))
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 queue copy handoffs use COMMON state",
                                 ErrorSubsystem::Rendering);
    auto recording = RequireRecording("TransitionResources");
    if (recording.IsErr()) {
        return recording;
    }
    if (state_ == State::InRendering) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransitionResources: cannot transition inside rendering pass",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto validation = ValidateResourceBarrierBatch(barriers);
    if (validation.IsErr()) {
        return validation;
    }

    struct TextureUpdate {
        TextureHandle handle{};
        ResourceState state = ResourceState::Undefined;
        D3D12_RESOURCE_STATES nativeState = D3D12_RESOURCE_STATE_COMMON;
    };
    struct BufferUpdate {
        BufferHandle handle{};
        ResourceState state = ResourceState::Undefined;
        D3D12_RESOURCE_STATES nativeState = D3D12_RESOURCE_STATE_COMMON;
    };

    struct AsUpdate {
        AccelerationStructureHandle handle;
        ResourceState state;
    };
    std::vector<AsUpdate> asUpdates;
    std::vector<D3D12_RESOURCE_BARRIER> nativeBarriers;
    nativeBarriers.reserve(barriers.size());
    std::vector<std::pair<std::size_t, ID3D12Resource*>> colorDiscards;
    std::vector<BarrierBatchKey> batchKeys;
    batchKeys.reserve(barriers.size());
    auto noteBarrier = [&](BarrierBatchKind kind, ID3D12Resource* resource) {
        batchKeys.push_back(BarrierBatchKey{
            .kind = kind,
            .handle = reinterpret_cast<std::uintptr_t>(resource),
        });
    };
    auto appendTransition = [&](ID3D12Resource* resource, BarrierBatchKind kind,
                                D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
        const auto count = nativeBarriers.size();
        AddTransitionBarrier(nativeBarriers, resource, before, after);
        if (nativeBarriers.size() != count) {
            noteBarrier(kind, resource);
        }
    };
    std::vector<TextureUpdate> textureUpdates;
    std::vector<BufferUpdate> bufferUpdates;

    auto latestTextureState = [&](TextureHandle handle, const TextureRecord& record) {
        for (auto it = textureUpdates.rbegin(); it != textureUpdates.rend(); ++it) {
            if (it->handle == handle) {
                return std::pair<ResourceState, D3D12_RESOURCE_STATES>{it->state, it->nativeState};
            }
        }
        const auto state = GetRecordedState(recordedTextureStates_, handle, record);
        return std::pair{state.state, state.native};
    };
    auto latestBufferState = [&](BufferHandle handle, const BufferRecord& record) {
        for (auto it = bufferUpdates.rbegin(); it != bufferUpdates.rend(); ++it) {
            if (it->handle == handle) {
                return std::pair<ResourceState, D3D12_RESOURCE_STATES>{it->state, it->nativeState};
            }
        }
        const auto state = GetRecordedState(recordedBufferStates_, handle, record);
        return std::pair{state.state, state.native};
    };

    for (const ResourceBarrierDesc& barrier : barriers) {
        switch (barrier.kind) {
        case ResourceBarrierKind::Texture: {
            auto beforeNative = lower(ToD3D12TextureState(barrier.before));
            if (beforeNative.IsErr()) {
                return duct::PropagateError(std::move(beforeNative).TakeError(),
                                            "TransitionResources");
            }
            auto afterNative = lower(ToD3D12TextureState(barrier.after));
            if (afterNative.IsErr()) {
                return duct::PropagateError(std::move(afterNative).TakeError(),
                                            "TransitionResources");
            }
            ID3D12Resource* resource = nullptr;
            auto sourceState = beforeNative.Unwrap();
            if (barrier.texture.kind == RenderingAttachmentTargetKind::PresentationTarget) {
                if (!presentation_)
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Operation requires a compatible GPU command list",
                                             ErrorSubsystem::Rendering);

                if (barrier.textureRange.baseMipLevel != 0 ||
                    barrier.textureRange.mipLevelCount != 0 ||
                    barrier.textureRange.baseArrayLayer != 0 ||
                    barrier.textureRange.arrayLayerCount != 0) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "TransitionResources: presentation barrier must not specify a texture "
                        "range",
                        duct::ErrorSubsystem::Rendering);
                }
                auto targetRecord = owner_.ResolveActivePresentationTarget(
                    barrier.texture.presentationTarget, "TransitionResources");
                if (targetRecord.IsErr()) {
                    return Result<void>::Err(std::move(targetRecord).TakeError());
                }
                resource = targetRecord.Unwrap().target->GetCurrentBackBuffer();
                if (resource == nullptr) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "TransitionResources: presentation back buffer is not available",
                        duct::ErrorSubsystem::Rendering);
                }
            } else {
                auto textureResult = owner_.registries_.textures.Lookup(
                    barrier.texture.texture, "TransitionResources texture");
                if (textureResult.IsErr()) {
                    return duct::PropagateError(std::move(textureResult).TakeError(),
                                                "TransitionResources");
                }
                TextureRecord& texture = textureResult.Unwrap().get();
                auto rangeValidation = ValidateTextureBarrierRange(
                    barrier.textureRange, texture.info, "TransitionResources");
                if (rangeValidation.IsErr()) {
                    return rangeValidation;
                }
                const auto [trackedState, trackedNative] =
                    latestTextureState(barrier.texture.texture, texture);
                if (trackedState != barrier.before || trackedNative != beforeNative.Unwrap()) {
                    const auto handle = barrier.texture.texture;
                    return BarrierStateMismatch("texture", texture.debugName, handle.index,
                                                handle.generation, trackedState, trackedNative,
                                                barrier, beforeNative.Unwrap());
                }
                resource = texture.resource.Get();
                if (texture.backingBlock.IsValid() && barrier.before == ResourceState::Undefined &&
                    barrier.after == ResourceState::ShaderWrite &&
                    HasAnyFlag(texture.desc.usage, TextureUsage::ColorAttachment)) {
                    // A placed RTV needs metadata initialization even when its first write is UAV.
                    appendTransition(resource, BarrierBatchKind::Image, sourceState,
                                     D3D12_RESOURCE_STATE_RENDER_TARGET);
                    colorDiscards.emplace_back(nativeBarriers.size(), resource);
                    sourceState = D3D12_RESOURCE_STATE_RENDER_TARGET;
                }
                TrackTextureUse(barrier.texture.texture);
                textureUpdates.push_back(TextureUpdate{
                    .handle = barrier.texture.texture,
                    .state = barrier.after,
                    .nativeState = afterNative.Unwrap(),
                });
            }
            if (barrier.before == barrier.after && barrier.after == ResourceState::ShaderWrite) {
                D3D12_RESOURCE_BARRIER uav{};
                uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                uav.UAV.pResource = resource;
                nativeBarriers.push_back(uav);
                noteBarrier(BarrierBatchKind::Image, resource);
            } else {
                appendTransition(resource, BarrierBatchKind::Image, sourceState,
                                 afterNative.Unwrap());
            }
            break;
        }
        case ResourceBarrierKind::Buffer: {
            auto beforeNative = lower(ToD3D12BufferState(barrier.before));
            if (beforeNative.IsErr()) {
                return duct::PropagateError(std::move(beforeNative).TakeError(),
                                            "TransitionResources");
            }
            auto afterNative = lower(ToD3D12BufferState(barrier.after));
            if (afterNative.IsErr()) {
                return duct::PropagateError(std::move(afterNative).TakeError(),
                                            "TransitionResources");
            }
            auto bufferResult =
                owner_.registries_.buffers.Lookup(barrier.buffer, "TransitionResources buffer");
            if (bufferResult.IsErr()) {
                return duct::PropagateError(std::move(bufferResult).TakeError(),
                                            "TransitionResources");
            }
            BufferRecord& buffer = bufferResult.Unwrap().get();
            if (buffer.info.memoryUsage == MemoryUsage::CpuToGpu &&
                barrier.after == ResourceState::AccelerationStructureBuildInputRead) {
                beforeNative = Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_GENERIC_READ);
                afterNative = Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_GENERIC_READ);
            }
            TrackBufferUse(barrier.buffer);
            const auto [trackedState, trackedNative] = latestBufferState(barrier.buffer, buffer);
            if (IsSharedRayBuildMesh(buffer.info) && trackedNative == D3D12_RESOURCE_STATE_COMMON &&
                (barrier.before == ResourceState::Common ||
                 barrier.before == ResourceState::AccelerationStructureBuildInputRead) &&
                (barrier.after == ResourceState::Common ||
                 barrier.after == ResourceState::AccelerationStructureBuildInputRead)) {
                // The resident mesh has no writes in this frame. IA and DXR both implicitly
                // promote a COMMON buffer to compatible reads; the accumulated read bits decay
                // on submission completion. A native transition from COMMON after IA has read
                // the buffer would instead name the wrong before state.
                beforeNative = Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_COMMON);
                afterNative = Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_COMMON);
            }
            if (trackedState != barrier.before || trackedNative != beforeNative.Unwrap()) {
                return BarrierStateMismatch("buffer", buffer.debugName, barrier.buffer.index,
                                            barrier.buffer.generation, trackedState, trackedNative,
                                            barrier, beforeNative.Unwrap());
            }
            if ((barrier.before == barrier.after && barrier.after == ResourceState::ShaderWrite) ||
                (barrier.before == barrier.after &&
                 barrier.after == ResourceState::AccelerationStructureScratch)) {
                D3D12_RESOURCE_BARRIER uav{};
                uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                uav.UAV.pResource = buffer.resource.Get();
                nativeBarriers.push_back(uav);
                noteBarrier(BarrierBatchKind::Buffer, buffer.resource.Get());
            } else {
                appendTransition(buffer.resource.Get(), BarrierBatchKind::Buffer,
                                 beforeNative.Unwrap(), afterNative.Unwrap());
            }
            bufferUpdates.push_back(BufferUpdate{
                .handle = barrier.buffer,
                .state = barrier.after,
                .nativeState = afterNative.Unwrap(),
            });
            break;
        }
        case ResourceBarrierKind::AccelerationStructure: {
            DUCT_TRY_ASSIGN(auto lookup, owner_.registries_.accelerationStructures.Lookup(
                                             barrier.accelerationStructure, "Transition AS"));
            auto& record = lookup.get();
            auto tracked =
                GetRecordedState(recordedAsStates_, barrier.accelerationStructure, record).state;
            for (auto it = asUpdates.rbegin(); it != asUpdates.rend(); ++it) {
                if (it->handle == barrier.accelerationStructure) {
                    tracked = it->state;
                    break;
                }
            }
            if (tracked != barrier.before) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 AS barrier before state does not match recorded state",
                    ErrorSubsystem::Rendering);
            }
            if (barrier.before != ResourceState::Undefined) {
                auto* resource = record.storage.resource.Get();
                D3D12_RESOURCE_BARRIER uav{};
                uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                uav.UAV.pResource = resource;
                nativeBarriers.push_back(uav);
                noteBarrier(BarrierBatchKind::Buffer, resource);
            }
            asUpdates.push_back({barrier.accelerationStructure, barrier.after});
            break;
        }
        case ResourceBarrierKind::Aliasing: {
            // D3D12_RESOURCE_BARRIER_TYPE_ALIASING declares a memory-reuse hazard between two
            // placed resources sharing one heap range. pResourceBefore may be nullptr when the
            // slot is fresh. This barrier does NOT update tracked resource state — the
            // after-resource's state is established by a subsequent TransitionResources call or
            // by the initialization policy (Discard/Clear/FullOverwrite).
            const auto& a = barrier.aliasing;
            ID3D12Resource* resourceBefore = nullptr;
            if (a.before.IsValid()) {
                if (a.before.kind == AliasedResourceKind::Texture) {
                    auto beforeResult = owner_.registries_.textures.Lookup(
                        a.before.texture, "TransitionResources aliasing before texture");
                    if (beforeResult.IsErr()) {
                        return duct::PropagateError(std::move(beforeResult).TakeError(),
                                                    "TransitionResources");
                    }
                    resourceBefore = beforeResult.Unwrap().get().resource.Get();
                } else if (a.before.kind == AliasedResourceKind::Buffer) {
                    auto beforeResult = owner_.registries_.buffers.Lookup(
                        a.before.buffer, "TransitionResources aliasing before buffer");
                    if (beforeResult.IsErr()) {
                        return duct::PropagateError(std::move(beforeResult).TakeError(),
                                                    "TransitionResources");
                    }
                    resourceBefore = beforeResult.Unwrap().get().resource.Get();
                }
            }

            ID3D12Resource* resourceAfter = nullptr;
            if (a.after.kind == AliasedResourceKind::Texture) {
                auto afterResult = owner_.registries_.textures.Lookup(
                    a.after.texture, "TransitionResources aliasing after texture");
                if (afterResult.IsErr()) {
                    return duct::PropagateError(std::move(afterResult).TakeError(),
                                                "TransitionResources");
                }
                resourceAfter = afterResult.Unwrap().get().resource.Get();
            } else if (a.after.kind == AliasedResourceKind::Buffer) {
                auto afterResult = owner_.registries_.buffers.Lookup(
                    a.after.buffer, "TransitionResources aliasing after buffer");
                if (afterResult.IsErr()) {
                    return duct::PropagateError(std::move(afterResult).TakeError(),
                                                "TransitionResources");
                }
                resourceAfter = afterResult.Unwrap().get().resource.Get();
            }

            D3D12_RESOURCE_BARRIER aliasingBarrier{};
            aliasingBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_ALIASING;
            aliasingBarrier.Aliasing.pResourceBefore = resourceBefore;
            aliasingBarrier.Aliasing.pResourceAfter = resourceAfter;
            nativeBarriers.push_back(aliasingBarrier);
            const auto afterKind = a.after.kind == AliasedResourceKind::Buffer
                                       ? BarrierBatchKind::Buffer
                                       : BarrierBatchKind::Image;
            noteBarrier(afterKind, resourceAfter);
            break;
        }
        }
    }

    DUCT_ASSERT(batchKeys.size() == nativeBarriers.size(),
                "D3D12 barrier batch keys must match native barriers");
    const auto emit = [&](std::size_t first, std::size_t end) {
        for (const auto segment :
             BarrierBatchSegments(std::span{batchKeys}.subspan(first, end - first))) {
            const auto count = static_cast<UINT>(segment.second - segment.first);
            commandList_.ResourceBarrier(count, nativeBarriers.data() + first + segment.first);
        }
    };
    std::size_t first = 0;
    for (const auto& [index, resource] : colorDiscards) {
        emit(first, index);
        commandList_.DiscardResource(resource, nullptr);
        first = index;
    }
    emit(first, nativeBarriers.size());
    for (const TextureUpdate& update : textureUpdates) {
        SetRecordedState(recordedTextureStates_, update.handle, update.state, update.nativeState);
    }
    for (const BufferUpdate& update : bufferUpdates) {
        SetRecordedState(recordedBufferStates_, update.handle, update.state, update.nativeState);
    }
    for (const auto& update : asUpdates) {
        SetRecordedState(recordedAsStates_, update.handle, update.state,
                         D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
        TrackAccelerationStructureUse(update.handle);
    }
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::CopyBufferToTexture(BufferHandle src, std::uint64_t srcOffset,
                                                    std::uint32_t srcRowPitchBytes,
                                                    TextureHandle dst,
                                                    const TextureCopyRegion& dstRegion)
    -> Result<void> {
    if (state_ != State::Recording) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: must record outside a rendering pass",
                                 ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(auto source, owner_.registries_.buffers.Lookup(src, "CopyBufferToTexture src"));
    DUCT_TRY_ASSIGN(auto destination,
                    owner_.registries_.textures.Lookup(dst, "CopyBufferToTexture dst"));
    const auto& limits = owner_.featureProfile_.limits;
    DUCT_TRY(ValidateBufferTextureUpload(
                 source.get().info, srcOffset, srcRowPitchBytes, destination.get().info, dstRegion,
                 limits.textureUploadOffsetAlignment, limits.textureUploadRowPitchAlignment)
                 .Map([](auto) {}));
    const bool copyQueue = commandList_.GetType() == D3D12_COMMAND_LIST_TYPE_COPY;
    const auto target = copyQueue ? ResourceState::Common : ResourceState::CopyDst;
    const auto srcState = copyQueue ? ResourceState::Common : ResourceState::CopySrc;
    if (GetRecordedState(recordedTextureStates_, dst, destination.get()).state != target ||
        (source.get().info.memoryUsage != MemoryUsage::CpuToGpu &&
         GetRecordedState(recordedBufferStates_, src, source.get()).state != srcState)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: source/destination require CopySrc/CopyDst",
                                 ErrorSubsystem::Rendering);
    }
    D3D12_TEXTURE_COPY_LOCATION sourceLocation{};
    sourceLocation.pResource = source.get().resource.Get();
    sourceLocation.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    sourceLocation.PlacedFootprint.Offset = srcOffset;
    const auto block = FormatBlockLayout(destination.get().info.format);
    sourceLocation.PlacedFootprint.Footprint = {
        destination.get().resource->GetDesc().Format,
        static_cast<UINT>(block.RowBytes(dstRegion.width) / block.bytesPerBlock) * block.blockWidth,
        static_cast<UINT>(block.Rows(dstRegion.height)) * block.blockHeight, 1, srcRowPitchBytes};
    const bool volume = destination.get().info.dimension == TextureDimension::Texture3D;
    if (volume) {
        DUCT_TRY_ASSIGN(sourceLocation.PlacedFootprint,
                        BuildVolumeCopyFootprint(destination.get().info.format, dstRegion.width,
                                                 dstRegion.height, dstRegion.depth,
                                                 srcRowPitchBytes, dstRegion.slicePitch, srcOffset,
                                                 source.get().info.size));
    }
    D3D12_TEXTURE_COPY_LOCATION destinationLocation{};
    destinationLocation.pResource = destination.get().resource.Get();
    destinationLocation.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    destinationLocation.SubresourceIndex =
        SubresourceIndex(destination.get().desc, dstRegion.destinationSubresource);
    const D3D12_BOX box{0, 0, 0, dstRegion.width, dstRegion.height, dstRegion.depth};
    commandList_.CopyTextureRegion(&destinationLocation, dstRegion.destinationOffsetX,
                                   dstRegion.destinationOffsetY, dstRegion.destinationOffsetZ,
                                   &sourceLocation, volume ? &box : nullptr);
    TrackBufferUse(src);
    TrackTextureUse(dst);
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::CopyTextureToBuffer(TextureHandle src, BufferHandle dst,
                                                    std::uint32_t rowPitch) -> Result<void> {
    if (state_ != State::Recording)
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "CopyTextureToBuffer: must record outside rendering",
                                 ErrorSubsystem::Rendering);
    DUCT_TRY_ASSIGN(auto source,
                    owner_.registries_.textures.Lookup(src, "CopyTextureToBuffer src"));
    DUCT_TRY_ASSIGN(auto destination,
                    owner_.registries_.buffers.Lookup(dst, "CopyTextureToBuffer dst"));
    if (IsDepthFormat(source.get().info.format) &&
        commandList_.GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT)
        return Result<void>::Err(ErrorCode::InvalidData, "Depth readback requires Graphics",
                                 ErrorSubsystem::Rendering);
    DUCT_TRY(ValidateTextureReadback(source.get().info, destination.get().info, rowPitch,
                                     owner_.featureProfile_.limits.bufferCopyRowPitchAlignment)
                 .Map([](auto) {}));
    if (GetRecordedState(recordedTextureStates_, src, source.get()).state !=
            ResourceState::CopySrc ||
        GetRecordedState(recordedBufferStates_, dst, destination.get()).state !=
            ResourceState::CopyDst)
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "CopyTextureToBuffer: resources require CopySrc/CopyDst",
                                 ErrorSubsystem::Rendering);
    D3D12_TEXTURE_COPY_LOCATION from{};
    from.pResource = source.get().resource.Get();
    from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_TEXTURE_COPY_LOCATION to{};
    to.pResource = destination.get().resource.Get();
    to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    if (IsDepthFormat(source.get().info.format)) {
        to.PlacedFootprint = device_detail::DepthReadbackFootprint(*owner_.device_.Get(),
                                                                   *from.pResource, 0, 0, rowPitch);
    } else {
        const auto nativeDesc = from.pResource->GetDesc();
        to.PlacedFootprint.Footprint = {nativeDesc.Format, source.get().info.width,
                                        source.get().info.height, 1, rowPitch};
    }
    commandList_.CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    TrackTextureUse(src);
    TrackBufferUse(dst);
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::CopyTextureRegion(const RenderingAttachmentTarget& source,
                                                  TextureHandle destination,
                                                  const TextureCopyRegion& region) -> Result<void> {
    const bool copyQueue = commandList_.GetType() == D3D12_COMMAND_LIST_TYPE_COPY;
    auto recording = RequireRecording("CopyTextureRegion");
    if (recording.IsErr()) {
        return recording;
    }
    auto validation = ValidateTextureCopyRegion(source, destination, region);
    if (validation.IsErr()) {
        return validation;
    }

    auto destinationResult =
        owner_.registries_.textures.Lookup(destination, "CopyTextureRegion destination");
    if (destinationResult.IsErr()) {
        return Result<void>::Err(std::move(destinationResult).TakeError());
    }
    TextureRecord& destinationRecord = destinationResult.Unwrap().get();
    if (!HasAnyFlag(destinationRecord.info.usage, TextureUsage::TransferDst) ||
        GetRecordedState(recordedTextureStates_, destination, destinationRecord).state !=
            (copyQueue ? ResourceState::Common : ResourceState::CopyDst)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureRegion: destination requires TransferDst usage and CopyDst state",
            duct::ErrorSubsystem::Rendering);
    }

    ID3D12Resource* sourceResource = nullptr;
    TextureInfo sourceInfo{};
    TextureRecord* sourceRecord = nullptr;
    if (source.kind == RenderingAttachmentTargetKind::PresentationTarget) {
        if (!presentation_)
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Operation requires a compatible GPU command list",
                                     ErrorSubsystem::Rendering);

        auto targetRecord =
            owner_.ResolveActivePresentationTarget(source.presentationTarget, "CopyTextureRegion");
        if (targetRecord.IsErr()) {
            return Result<void>::Err(std::move(targetRecord).TakeError());
        }
        const auto presentationRecord = targetRecord.Unwrap();
        const PresentationTarget* target = presentationRecord.target;
        sourceResource = target->GetCurrentBackBuffer();
        if (!target->IsInitialized() || sourceResource == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "CopyTextureRegion: presentation image is unavailable",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (!presentationRecord.transferSource) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "CopyTextureRegion: presentation target was not created for transfer source use",
                ErrorSubsystem::Rendering);
        }
        sourceInfo = TextureInfo{
            .width = target->GetWidth(),
            .height = target->GetHeight(),
            .depth = 1,
            .mipLevels = 1,
            .arrayLayers = 1,
            .format = target->GetFormat(),
            .dimension = TextureDimension::Texture2D,
            .usage = TextureUsage::TransferSrc,
            .samples = 1,
        };
    } else {
        auto sourceResult =
            owner_.registries_.textures.Lookup(source.texture, "CopyTextureRegion source");
        if (sourceResult.IsErr()) {
            return Result<void>::Err(std::move(sourceResult).TakeError());
        }
        sourceRecord = &sourceResult.Unwrap().get();
        sourceResource = sourceRecord->resource.Get();
        sourceInfo = sourceRecord->info;
        if (!HasAnyFlag(sourceInfo.usage, TextureUsage::TransferSrc) ||
            GetRecordedState(recordedTextureStates_, source.texture, *sourceRecord).state !=
                (copyQueue ? ResourceState::Common : ResourceState::CopySrc)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "CopyTextureRegion: source requires TransferSrc usage and CopySrc state",
                duct::ErrorSubsystem::Rendering);
        }
    }

    if (sourceInfo.format != destinationRecord.info.format || sourceInfo.samples != 1 ||
        destinationRecord.info.samples != 1 ||
        sourceInfo.dimension != TextureDimension::Texture2D ||
        destinationRecord.info.dimension != TextureDimension::Texture2D) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureRegion: textures must be matching single-sample 2D formats",
            duct::ErrorSubsystem::Rendering);
    }
    const bool invalidSubresource =
        region.sourceSubresource.mipLevel >= sourceInfo.mipLevels ||
        region.sourceSubresource.arrayLayer >= sourceInfo.arrayLayers ||
        region.destinationSubresource.mipLevel >= destinationRecord.info.mipLevels ||
        region.destinationSubresource.arrayLayer >= destinationRecord.info.arrayLayers;
    if (invalidSubresource) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureRegion: subresource is out of range",
                                 duct::ErrorSubsystem::Rendering);
    }
    const auto sourceWidth = MipExtent(sourceInfo.width, region.sourceSubresource.mipLevel);
    const auto sourceHeight = MipExtent(sourceInfo.height, region.sourceSubresource.mipLevel);
    const auto destinationWidth =
        MipExtent(destinationRecord.info.width, region.destinationSubresource.mipLevel);
    const auto destinationHeight =
        MipExtent(destinationRecord.info.height, region.destinationSubresource.mipLevel);
    const bool outOfBounds = region.sourceOffsetX > sourceWidth ||
                             region.width > sourceWidth - region.sourceOffsetX ||
                             region.sourceOffsetY > sourceHeight ||
                             region.height > sourceHeight - region.sourceOffsetY ||
                             region.destinationOffsetX > destinationWidth ||
                             region.width > destinationWidth - region.destinationOffsetX ||
                             region.destinationOffsetY > destinationHeight ||
                             region.height > destinationHeight - region.destinationOffsetY;
    if (IsDepthFormat(sourceInfo.format) &&
        (commandList_.GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT || state_ != State::Recording ||
         region.width != sourceWidth || region.height != sourceHeight ||
         region.width != destinationWidth || region.height != destinationHeight))
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Depth copies require whole matching subresources on Graphics outside rendering",
            ErrorSubsystem::Rendering);
    if (outOfBounds || region.depth != 1 || region.sourceOffsetZ != 0 ||
        region.destinationOffsetZ != 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureRegion: region exceeds a 2D texture subresource",
                                 duct::ErrorSubsystem::Rendering);
    }

    const auto block = FormatBlockLayout(sourceInfo.format);
    if (!block.IsRegionAligned(region.sourceOffsetX, region.sourceOffsetY, region.width,
                               region.height, sourceWidth, sourceHeight) ||
        !block.IsRegionAligned(region.destinationOffsetX, region.destinationOffsetY, region.width,
                               region.height, destinationWidth, destinationHeight)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureRegion: region is not block aligned or at the mip edge",
            duct::ErrorSubsystem::Rendering);
    }

    D3D12_TEXTURE_COPY_LOCATION sourceLocation{};
    sourceLocation.pResource = sourceResource;
    sourceLocation.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    sourceLocation.SubresourceIndex =
        source.kind == RenderingAttachmentTargetKind::PresentationTarget
            ? 0
            : SubresourceIndex(sourceRecord->desc, region.sourceSubresource);
    D3D12_TEXTURE_COPY_LOCATION destinationLocation{};
    destinationLocation.pResource = destinationRecord.resource.Get();
    destinationLocation.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    destinationLocation.SubresourceIndex =
        SubresourceIndex(destinationRecord.desc, region.destinationSubresource);
    // D3D12 copy boxes use physical block extents, not the logical tail-mip dimensions.
    const auto copyWidth =
        static_cast<UINT>(block.RowBytes(region.width) / block.bytesPerBlock) * block.blockWidth;
    const auto copyHeight = static_cast<UINT>(block.Rows(region.height)) * block.blockHeight;
    const D3D12_BOX sourceBox{
        .left = region.sourceOffsetX,
        .top = region.sourceOffsetY,
        .front = 0,
        .right = region.sourceOffsetX + copyWidth,
        .bottom = region.sourceOffsetY + copyHeight,
        .back = 1,
    };
    // A full BC tail mip is a whole subresource, not a logical 1x1/2x2 source box.
    const bool fullSource = region.sourceOffsetX == 0 && region.sourceOffsetY == 0 &&
                            region.width == sourceWidth && region.height == sourceHeight;
    commandList_.CopyTextureRegion(&destinationLocation, region.destinationOffsetX,
                                   region.destinationOffsetY, 0, &sourceLocation,
                                   fullSource ? nullptr : &sourceBox);
    TrackTextureUse(destination);
    if (source.kind == RenderingAttachmentTargetKind::Texture) {
        TrackTextureUse(source.texture);
    }
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::SetComputePipeline(PipelineHandle pipeline) -> Result<void> {
    if (commandList_.GetType() == D3D12_COMMAND_LIST_TYPE_COPY)
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Operation requires a compatible GPU command list",
                                 ErrorSubsystem::Rendering);
    DUCT_TRY(RequireRecording("SetComputePipeline"));
    if (state_ != State::Recording) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "SetComputePipeline: must record outside rendering",
                                 ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(auto record,
                    owner_.registries_.computePipelines.Lookup(pipeline, "SetComputePipeline"));
    DUCT_TRY_ASSIGN(auto layout, owner_.registries_.pipelineLayouts.Lookup(
                                     record.get().pipelineLayout, "SetComputePipeline layout"));
    commandList_.SetComputeRootSignature(layout.get().rootSignature.Native());
    commandList_.SetPipelineState(record.get().pipeline.Get());
    owner_.pipelineLibrary_.ObserveBind(record.get().prewarmed);
    computeLayout_ = record.get().pipelineLayout;
    hasBoundGraphicsPipeline_ = false;
    uses_.computePipelines.Track(pipeline, uses_.recordEpoch);
    TrackPipelineLayoutUse(computeLayout_);
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::Dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z)
    -> Result<void> {
    if (state_ != State::Recording || !computeLayout_.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Dispatch: requires a compute pipeline outside rendering",
                                 ErrorSubsystem::Rendering);
    }
    if (x == 0 || y == 0 || z == 0 || x > 65535 || y > 65535 || z > 65535) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Dispatch: group counts must be in [1,65535]",
                                 ErrorSubsystem::Rendering);
    }
    commandList_.Dispatch(x, y, z);
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::CopyBufferRegion(BufferHandle src, std::uint64_t srcOffset,
                                                 BufferHandle dst, std::uint64_t dstOffset,
                                                 std::uint64_t size) -> Result<void> {
    if (state_ != State::Recording) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "CopyBufferRegion: must record outside rendering",
                                 ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(auto source, owner_.registries_.buffers.Lookup(src, "CopyBufferRegion src"));
    DUCT_TRY_ASSIGN(auto destination,
                    owner_.registries_.buffers.Lookup(dst, "CopyBufferRegion dst"));
    DUCT_TRY(ValidateBufferRegionCopy(src, source.get().info, srcOffset, dst,
                                      destination.get().info, dstOffset, size));
    if (commandList_.GetType() == D3D12_COMMAND_LIST_TYPE_COPY) {
        const auto& read = source.get();
        const auto& write = destination.get();
        if (src == dst ||
            (read.info.memoryUsage != MemoryUsage::CpuToGpu &&
             GetRecordedState(recordedBufferStates_, src, read).native !=
                 D3D12_RESOURCE_STATE_COMMON) ||
            (write.info.memoryUsage != MemoryUsage::GpuToCpu &&
             GetRecordedState(recordedBufferStates_, dst, write).native !=
                 D3D12_RESOURCE_STATE_COMMON))
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "COPY buffers require COMMON or fixed host heaps",
                                     ErrorSubsystem::Rendering);
        commandList_.CopyBufferRegion(write.resource.Get(), dstOffset, read.resource.Get(),
                                      srcOffset, size);
        TrackBufferUse(src);
        TrackBufferUse(dst);
        return Result<void>::Ok();
    }
    const auto sourceNative = GetRecordedState(recordedBufferStates_, src, source.get()).native;
    if (src == dst) {
        const auto originalState = sourceNative;
        if ((originalState & D3D12_RESOURCE_STATE_COPY_SOURCE) == 0 &&
            originalState != D3D12_RESOURCE_STATE_COPY_DEST) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "CopyBufferRegion: self-copy requires CopySrc or CopyDst state",
                ErrorSubsystem::Rendering);
        }
        // Allocating a registry entry can relocate its records; keep only the live native object
        // across allocation. The external buffer's state is restored before returning.
        auto* buffer = source.get().resource.Get();
        DUCT_TRY_ASSIGN(
            auto scratch,
            owner_.CreateBuffer({.size = size,
                                 .usage = BufferUsage::TransferSrc | BufferUsage::TransferDst,
                                 .memoryUsage = MemoryUsage::GpuOnly,
                                 .debugName = "buffer_region_copy_scratch"}));
        copyScratch_.push_back(scratch);
        auto& scratchRecord =
            owner_.registries_.buffers.Lookup(scratch, "CopyBufferRegion scratch").Unwrap().get();
        auto* staging = scratchRecord.resource.Get();
        std::vector<D3D12_RESOURCE_BARRIER> barriers;
        AddTransitionBarrier(barriers, buffer, originalState, D3D12_RESOURCE_STATE_COPY_SOURCE);
        AddTransitionBarrier(barriers, staging, scratchRecord.nativeState,
                             D3D12_RESOURCE_STATE_COPY_DEST);
        commandList_.ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
        commandList_.CopyBufferRegion(staging, 0, buffer, srcOffset, size);
        barriers.clear();
        AddTransitionBarrier(barriers, staging, D3D12_RESOURCE_STATE_COPY_DEST,
                             D3D12_RESOURCE_STATE_COPY_SOURCE);
        AddTransitionBarrier(barriers, buffer, D3D12_RESOURCE_STATE_COPY_SOURCE,
                             D3D12_RESOURCE_STATE_COPY_DEST);
        commandList_.ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
        commandList_.CopyBufferRegion(buffer, dstOffset, staging, 0, size);
        barriers.clear();
        AddTransitionBarrier(barriers, buffer, D3D12_RESOURCE_STATE_COPY_DEST, originalState);
        if (!barriers.empty())
            commandList_.ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
        SetRecordedState(recordedBufferStates_, scratch, ResourceState::CopySrc,
                         D3D12_RESOURCE_STATE_COPY_SOURCE);
        TrackBufferUse(src);
        TrackBufferUse(scratch);
        return Result<void>::Ok();
    }
    if ((sourceNative & D3D12_RESOURCE_STATE_COPY_SOURCE) == 0 ||
        GetRecordedState(recordedBufferStates_, dst, destination.get()).native !=
            D3D12_RESOURCE_STATE_COPY_DEST) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "CopyBufferRegion: resources must be in CopySrc/CopyDst states",
                                 ErrorSubsystem::Rendering);
    }
    commandList_.CopyBufferRegion(destination.get().resource.Get(), dstOffset,
                                  source.get().resource.Get(), srcOffset, size);
    TrackBufferUse(src);
    TrackBufferUse(dst);
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::SetPipeline(PipelineHandle pipeline) -> Result<void> {
    auto recording = RequireRecording("SetPipeline");
    if (recording.IsErr()) {
        return recording;
    }

    auto pipelineResult =
        owner_.registries_.graphicsPipelines.Lookup(pipeline, "SetPipeline graphics pipeline");
    if (pipelineResult.IsErr()) {
        return Result<void>::Err(std::move(pipelineResult).TakeError());
    }
    GraphicsPipelineRecord& pipelineRecord = pipelineResult.Unwrap().get();
    auto layoutResult = owner_.registries_.pipelineLayouts.Lookup(pipelineRecord.pipelineLayout,
                                                                  "SetPipeline pipeline layout");
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    PipelineLayoutRecord& layoutRecord = layoutResult.Unwrap().get();
    if (!pipelineRecord.pipeline.IsValid() || !layoutRecord.rootSignature.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetPipeline: D3D12 pipeline or root signature is not live",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (state_ == State::InRendering) {
        if (activeHasDepth_ && activeDepthFinalState_ == ResourceState::DepthRead &&
            pipelineRecord.depthWriteEnable) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "SetPipeline: read-only depth rejects depth-writing pipeline",
                                     duct::ErrorSubsystem::Rendering);
        }
        auto compatibility = ValidatePipelineAttachmentFormats(
            activeColorAttachmentFormat_, activeHasDepth_, activeDepthAttachmentFormat_,
            pipelineRecord.colorAttachmentFormat, pipelineRecord.depthAttachmentFormat);
        if (compatibility.IsErr()) {
            return compatibility;
        }
    }
    const D3D_PRIMITIVE_TOPOLOGY topology = ToD3D12PrimitiveTopology(pipelineRecord.topology);
    if (topology == D3D_PRIMITIVE_TOPOLOGY_UNDEFINED) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetPipeline: primitive topology is unsupported",
                                 duct::ErrorSubsystem::Rendering);
    }

    if (boundPipelineLayout_ != pipelineRecord.pipelineLayout)
        commandList_.SetGraphicsRootSignature(layoutRecord.rootSignature.Native());
    commandList_.SetPipelineState(pipelineRecord.pipeline.Native());
    owner_.pipelineLibrary_.ObserveBind(pipelineRecord.prewarmed);
    commandList_.IASetPrimitiveTopology(topology);
    TrackGraphicsPipelineUse(pipeline);
    TrackPipelineLayoutUse(pipelineRecord.pipelineLayout);
    computeLayout_.Reset();
    hasBoundGraphicsPipeline_ = true;
    boundPipeline_ = pipeline;
    boundPipelineLayout_ = pipelineRecord.pipelineLayout;
    boundPipelineColorAttachmentFormat_ = pipelineRecord.colorAttachmentFormat;
    boundPipelineDepthAttachmentFormat_ = pipelineRecord.depthAttachmentFormat;
    boundPipelineWritesDepth_ = pipelineRecord.depthWriteEnable;
    vertexStrides_ = pipelineRecord.vertexStrides;
    requiredVertexSlots_ = pipelineRecord.vertexSlots;
    boundVertexSlots_ = 0;
    hasBoundIndexBuffer_ = false;
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::SetViewport(const Viewport& viewport) -> Result<void> {
    auto recording = RequireRecording("SetViewport");
    if (recording.IsErr()) {
        return recording;
    }
    DUCT_TRY(rhi::Validate(viewport));

    D3D12_VIEWPORT native{};
    native.TopLeftX = viewport.x;
    native.TopLeftY = viewport.y;
    native.Width = viewport.width;
    native.Height = viewport.height;
    native.MinDepth = viewport.minDepth;
    native.MaxDepth = viewport.maxDepth;
    commandList_.RSSetViewports(1, &native);
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::SetScissor(const ScissorRect& rect) -> Result<void> {
    auto recording = RequireRecording("SetScissor");
    if (recording.IsErr()) {
        return recording;
    }
    const auto right = static_cast<std::int64_t>(rect.x) + rect.width;
    const auto bottom = static_cast<std::int64_t>(rect.y) + rect.height;
    if (right > (std::numeric_limits<LONG>::max)() || bottom > (std::numeric_limits<LONG>::max)()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetScissor: rectangle exceeds D3D12 LONG range",
                                 duct::ErrorSubsystem::Rendering);
    }
    D3D12_RECT native{};
    native.left = static_cast<LONG>(rect.x);
    native.top = static_cast<LONG>(rect.y);
    native.right = static_cast<LONG>(right);
    native.bottom = static_cast<LONG>(bottom);
    commandList_.RSSetScissorRects(1, &native);
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::SetVertexBufferAt(std::uint32_t slot, BufferHandle buffer,
                                                  std::uint64_t offset) -> Result<void> {
    auto recording = RequireRecording("SetVertexBuffer");
    if (recording.IsErr()) {
        return recording;
    }
    if (!hasBoundGraphicsPipeline_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetVertexBuffer requires a graphics pipeline bound",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (slot >= kVertexBufferSlots || vertexStrides_[slot] == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "SetVertexBufferAt: bound pipeline has no layout for the requested slot",
            duct::ErrorSubsystem::Rendering);
    }
    auto bufferResult = owner_.registries_.buffers.Lookup(buffer, "SetVertexBuffer");
    if (bufferResult.IsErr()) {
        return Result<void>::Err(std::move(bufferResult).TakeError());
    }
    BufferRecord& record = bufferResult.Unwrap().get();
    if (!HasAnyFlag(record.info.usage, BufferUsage::Vertex)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetVertexBuffer: buffer must have Vertex usage",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (record.info.memoryUsage == MemoryUsage::GpuToCpu) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetVertexBuffer: readback buffers cannot be vertex buffers",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (offset >= record.info.size) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetVertexBuffer: offset exceeds buffer size",
                                 duct::ErrorSubsystem::Rendering);
    }
    const std::uint64_t byteSize = record.info.size - offset;
    if (byteSize < vertexStrides_[slot] || byteSize > (std::numeric_limits<UINT>::max)()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetVertexBufferAt: view is below stride or exceeds UINT range",
                                 duct::ErrorSubsystem::Rendering);
    }
    D3D12_VERTEX_BUFFER_VIEW view{};
    view.BufferLocation = record.resource->GetGPUVirtualAddress() + offset;
    view.SizeInBytes = static_cast<UINT>(byteSize);
    view.StrideInBytes = vertexStrides_[slot];
    commandList_.IASetVertexBuffers(slot, 1, &view);
    TrackBufferUse(buffer);
    boundVertexSlots_ |= 1U << slot;
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::SetIndexBuffer(BufferHandle buffer, std::uint64_t offset)
    -> Result<void> {
    auto recording = RequireRecording("SetIndexBuffer");
    if (recording.IsErr()) {
        return recording;
    }
    auto indexValidation = ValidateIndexBufferBinding(buffer, offset);
    if (indexValidation.IsErr()) {
        return indexValidation;
    }
    auto bufferResult = owner_.registries_.buffers.Lookup(buffer, "SetIndexBuffer");
    if (bufferResult.IsErr()) {
        return Result<void>::Err(std::move(bufferResult).TakeError());
    }
    BufferRecord& record = bufferResult.Unwrap().get();
    if (!HasAnyFlag(record.info.usage, BufferUsage::Index)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetIndexBuffer: buffer must have Index usage",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (record.info.memoryUsage == MemoryUsage::GpuToCpu) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetIndexBuffer: readback buffers cannot be index buffers",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (offset >= record.info.size) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetIndexBuffer: offset exceeds buffer size",
                                 duct::ErrorSubsystem::Rendering);
    }
    const std::uint64_t byteSize = record.info.size - offset;
    if (byteSize > (std::numeric_limits<UINT>::max)()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetIndexBuffer: D3D12 view size exceeds UINT range",
                                 duct::ErrorSubsystem::Rendering);
    }
    D3D12_INDEX_BUFFER_VIEW view{};
    view.BufferLocation = record.resource->GetGPUVirtualAddress() + offset;
    view.SizeInBytes = static_cast<UINT>(byteSize);
    view.Format = DXGI_FORMAT_R32_UINT;
    commandList_.IASetIndexBuffer(&view);
    TrackBufferUse(buffer);
    hasBoundIndexBuffer_ = true;
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::SetBindGroup(std::uint32_t groupIndex,
                                             PipelineHandle pipelineLayout,
                                             BindGroupHandle bindGroup) -> Result<void> {
    return BindGroup(groupIndex, pipelineLayout, bindGroup, false);
}

auto Device::Impl::CommandList::SetComputeBindGroup(std::uint32_t groupIndex,
                                                    PipelineHandle pipelineLayout,
                                                    BindGroupHandle bindGroup) -> Result<void> {
    return BindGroup(groupIndex, pipelineLayout, bindGroup, true);
}

auto Device::Impl::CommandList::BindGroup(std::uint32_t groupIndex, PipelineHandle pipelineLayout,
                                          BindGroupHandle bindGroup, bool compute) -> Result<void> {
    auto recording = RequireRecording("SetBindGroup");
    if (recording.IsErr()) {
        return recording;
    }
    auto layoutResult =
        owner_.registries_.pipelineLayouts.Lookup(pipelineLayout, "SetBindGroup pipeline layout");
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    PipelineLayoutRecord& layout = layoutResult.Unwrap().get();
    if (groupIndex >= layout.bindGroupLayouts.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetBindGroup: group index is outside pipeline layout",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto bindGroupResult = owner_.registries_.bindGroups.Lookup(bindGroup, "SetBindGroup");
    if (bindGroupResult.IsErr()) {
        return Result<void>::Err(std::move(bindGroupResult).TakeError());
    }
    BindGroupRecord& group = bindGroupResult.Unwrap().get();
    if (group.layout != layout.bindGroupLayouts[groupIndex]) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetBindGroup: bind group layout does not match pipeline slot",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!layout.rootSignature.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetBindGroup: pipeline layout root signature is not live",
                                 duct::ErrorSubsystem::Rendering);
    }
    if ((compute && (state_ != State::Recording || pipelineLayout != computeLayout_)) ||
        (!compute && hasBoundGraphicsPipeline_ && pipelineLayout != boundPipelineLayout_)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            compute ? "SetBindGroup: pipeline layout does not match the bound compute pipeline"
                    : "SetBindGroup: pipeline layout does not match the bound graphics pipeline",
            duct::ErrorSubsystem::Rendering);
    }

    ID3D12DescriptorHeap* heaps[] = {
        owner_.descriptorStorage_.ViewHeap(),
        owner_.descriptorStorage_.SamplerHeap(),
    };
    commandList_.SetDescriptorHeaps(2, heaps);
    if (compute) {
        commandList_.SetComputeRootSignature(layout.rootSignature.Native());
    } else {
        commandList_.SetGraphicsRootSignature(layout.rootSignature.Native());
    }
    TrackPipelineLayoutUse(pipelineLayout);

    for (const auto& rootTable : layout.rootSignaturePlan.tables) {
        if (rootTable.groupIndex != groupIndex)
            continue;
        const auto& table = (*rootTable.group)[rootTable.groupTableIndex];
        if (group.indexedVersion) {
            const auto& records = group.descriptors.front();
            if (!group.indexedPublished) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Indexed material version has not been published",
                                         ErrorSubsystem::Rendering);
            }
            const auto heapKind =
                table.sampler ? DescriptorHeapKind::Sampler : DescriptorHeapKind::View;
            const auto gpu =
                owner_.descriptorStorage_.IndexedDescriptor(heapKind, *group.indexedVersion).gpu;
            if (compute)
                commandList_.SetComputeRootDescriptorTable(rootTable.rootParameterIndex, gpu);
            else
                commandList_.SetGraphicsRootDescriptorTable(rootTable.rootParameterIndex, gpu);
            TrackBufferUse(records.bufferHandle);
            continue;
        }
        const auto& bases = table.bindingSlotBases;
        for (std::size_t i = 0; i < table.bindings.size(); ++i) {
            const auto& binding = table.bindings[i];
            for (std::uint32_t element = 0; element < binding.count; ++element) {
                const auto index = bases[i] + element;
                if (index >= group.descriptors.size() ||
                    group.descriptors[index].binding != binding.binding ||
                    group.descriptors[index].arrayElement != element) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "SetBindGroup: root table descriptor is missing",
                                             ErrorSubsystem::Rendering);
                }
                const auto* slot = &group.descriptors[index];
                if (table.sampler) {
                    if (!slot->hasSampler || !slot->samplerHandle.IsValid())
                        return Result<void>::Err(
                            ErrorCode::InvalidData,
                            "SetBindGroup: sampler element has not been written",
                            ErrorSubsystem::Rendering);
                    continue;
                }
                if (binding.type == BindingType::AccelerationStructure) {
                    DUCT_TRY_ASSIGN(const auto as,
                                    owner_.registries_.accelerationStructures.Lookup(
                                        slot->accelerationStructure, "SetBindGroup TLAS"));
                    if (GetRecordedState(recordedAsStates_, slot->accelerationStructure, as.get())
                            .state != ResourceState::AccelerationStructureRead) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "SetBindGroup: TLAS is not readable",
                                                 ErrorSubsystem::Rendering);
                    }
                    TrackAccelerationStructureUse(slot->accelerationStructure);
                    continue;
                }
                const bool texture = binding.type == BindingType::CombinedImageSampler ||
                                     binding.type == BindingType::SampledTexture ||
                                     binding.type == BindingType::StorageTexture;
                if (texture ? !slot->textureHandle.IsValid() : !slot->bufferHandle.IsValid()) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "SetBindGroup: descriptor element has not been written",
                        ErrorSubsystem::Rendering);
                }
                if (texture)
                    TrackTextureUse(slot->textureHandle);
                else
                    TrackBufferUse(slot->bufferHandle);
            }
        }
        const auto& first = group.descriptors[bases.front()];
        const auto gpu = table.sampler ? first.sampler.gpu : first.view.gpu;
        if (compute)
            commandList_.SetComputeRootDescriptorTable(rootTable.rootParameterIndex, gpu);
        else
            commandList_.SetGraphicsRootDescriptorTable(rootTable.rootParameterIndex, gpu);
    }
    TrackBindGroupUse(bindGroup);
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::Draw(std::uint32_t vertexCount, std::uint32_t instanceCount,
                                     std::uint32_t firstVertex, std::uint32_t firstInstance)
    -> Result<void> {
    auto rendering = RequireRendering("Draw");
    if (rendering.IsErr()) {
        return rendering;
    }
    if (vertexCount == 0 || instanceCount == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Draw: vertexCount and instanceCount must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto pipelineValidation = ValidateBoundGraphicsPipeline("Draw");
    if (pipelineValidation.IsErr()) {
        return pipelineValidation;
    }
    if ((boundVertexSlots_ & requiredVertexSlots_) != requiredVertexSlots_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Draw: vertex buffer must be bound for this pipeline",
                                 duct::ErrorSubsystem::Rendering);
    }
    commandList_.DrawInstanced(vertexCount, instanceCount, firstVertex, firstInstance);
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::DrawIndexed(std::uint32_t indexCount, std::uint32_t instanceCount,
                                            std::uint32_t firstIndex, std::int32_t vertexOffset,
                                            std::uint32_t firstInstance) -> Result<void> {
    auto rendering = RequireRendering("DrawIndexed");
    if (rendering.IsErr()) {
        return rendering;
    }
    auto validation = ValidateDrawIndexedArgs(indexCount, instanceCount);
    if (validation.IsErr()) {
        return validation;
    }
    auto pipelineValidation = ValidateBoundGraphicsPipeline("DrawIndexed");
    if (pipelineValidation.IsErr()) {
        return pipelineValidation;
    }
    if ((boundVertexSlots_ & requiredVertexSlots_) != requiredVertexSlots_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DrawIndexed: vertex buffer must be bound for this pipeline",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!hasBoundIndexBuffer_) {
        return Result<void>::Err(ErrorCode::InvalidData, "DrawIndexed: index buffer must be bound",
                                 duct::ErrorSubsystem::Rendering);
    }
    commandList_.DrawIndexedInstanced(indexCount, instanceCount, firstIndex, vertexOffset,
                                      firstInstance);
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::PushConstants(PipelineHandle pipelineLayout, ShaderStageMask stages,
                                              std::uint32_t offset, std::span<const std::byte> data)
    -> Result<void> {
    auto recording = RequireRecording("PushConstants");
    if (recording.IsErr()) {
        return recording;
    }
    auto validation = ValidatePushConstantsArgs(pipelineLayout, stages, offset, data,
                                                owner_.featureProfile_.maxPushConstantBytes);
    if (validation.IsErr()) {
        return validation;
    }
    auto layoutResult =
        owner_.registries_.pipelineLayouts.Lookup(pipelineLayout, "PushConstants pipeline layout");
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    PipelineLayoutRecord& layout = layoutResult.Unwrap().get();
    if ((stages == ShaderStageMask::Compute &&
         (state_ != State::Recording || pipelineLayout != computeLayout_)) ||
        (stages != ShaderStageMask::Compute && hasBoundGraphicsPipeline_ &&
         pipelineLayout != boundPipelineLayout_)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PushConstants: pipeline layout does not match the bound pipeline",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto coverage =
        ValidatePushConstantRangeCoverage(layout.rootSignaturePlan, stages, offset, data);
    if (coverage.IsErr()) {
        return Result<void>::Err(std::move(coverage).TakeError());
    }
    const RootConstantRange* range = coverage.Unwrap();
    const std::uint32_t dwordOffset = (offset - range->offsetBytes) / 4;
    const std::uint32_t dwordCount = static_cast<std::uint32_t>(data.size() / 4);
    if (stages == ShaderStageMask::Compute) {
        commandList_.SetComputeRootSignature(layout.rootSignature.Native());
        commandList_.SetComputeRoot32BitConstants(range->rootParameterIndex, dwordCount,
                                                  data.data(), dwordOffset);
    } else {
        commandList_.SetGraphicsRootSignature(layout.rootSignature.Native());
        commandList_.SetGraphicsRoot32BitConstants(range->rootParameterIndex, dwordCount,
                                                   data.data(), dwordOffset);
    }
    TrackPipelineLayoutUse(pipelineLayout);
    return Result<void>::Ok();
}

} // namespace duct::rhi::d3d12
