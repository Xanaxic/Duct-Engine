#include "reflection_cube_encoder.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/shader_system/shader_types.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstring>
#include <limits>
#include <utility>

namespace duct::render_runtime {
namespace {
constexpr std::uint32_t kBlockBytes = 16;
constexpr std::uint32_t kBlockWidth = 4;
constexpr std::uint32_t kGroupWidth = 8;
constexpr std::uint32_t kThreadsPerGroup = kGroupWidth * kGroupWidth;
struct EncodeParameters {
    std::uint32_t width, height, firstBlock, blockCount, outputOffset, groupsWide;
};
static_assert(sizeof(EncodeParameters) == 24);
static_assert(offsetof(EncodeParameters, firstBlock) == 8);
static_assert(offsetof(EncodeParameters, outputOffset) == 16);
static_assert(offsetof(EncodeParameters, groupsWide) == 20);
auto BlockCount(std::uint32_t extent) -> std::uint64_t {
    const auto blocks = (static_cast<std::uint64_t>(extent) + kBlockWidth - 1) / kBlockWidth;
    return blocks * blocks;
}
} // namespace

ReflectionCubeEncoder::ReflectionCubeEncoder(gpu_runtime::Runtime& gpu) : gpu_(gpu) {}
ReflectionCubeEncoder::~ReflectionCubeEncoder() {
    auto closed = Shutdown();
    if (closed.IsErr())
        Fatal("ReflectionCubeEncoder", closed.GetError());
}

auto ReflectionCubeEncoder::Create(gpu_runtime::Runtime& gpu, const shader::Package& package)
    -> Result<std::unique_ptr<ReflectionCubeEncoder>> {
    auto result = std::make_unique<ReflectionCubeEncoder>(gpu);
    auto& device = gpu.GetDevice();
    DUCT_TRY(shader::ValidatePackageForBackend(package, device.GetBackend()));
    DUCT_TRY_ASSIGN(result->shader_,
                    device.CreateShaderModule({.format = package.bytecode.format,
                                               .stage = rhi::ShaderStage::Compute,
                                               .bytecode = package.bytecode.bytes,
                                               .entryPoint = "main",
                                               .debugName = "reflection_cube_encode"}));
    const std::array entries{
        rhi::BindGroupLayoutEntry{.binding = 0,
                                  .type = rhi::BindingType::StorageBuffer,
                                  .stages = rhi::ShaderStageMask::Compute},
        rhi::BindGroupLayoutEntry{.binding = 1,
                                  .type = rhi::BindingType::CombinedImageSampler,
                                  .stages = rhi::ShaderStageMask::Compute}};
    DUCT_TRY_ASSIGN(result->groupLayout_, device.CreateBindGroupLayout({.bindings = entries}));
    const rhi::PushConstantRange push{.stages = rhi::ShaderStageMask::Compute,
                                      .size = sizeof(EncodeParameters)};
    DUCT_TRY_ASSIGN(result->layout_, device.CreatePipelineLayout(
                                         {.bindGroupLayouts = std::span{&result->groupLayout_, 1},
                                          .pushConstantRanges = std::span{&push, 1}}));
    DUCT_TRY_ASSIGN(result->pipeline_,
                    device.CreateComputePipeline({.computeShader = result->shader_,
                                                  .pipelineLayout = result->layout_,
                                                  .debugName = "reflection_cube_encode"}));
    DUCT_TRY_ASSIGN(result->sampler_, gpu.AcquireSampler({}));
    return Result<std::unique_ptr<ReflectionCubeEncoder>>::Ok(std::move(result));
}

auto ReflectionCubeEncoder::Start(std::span<const resource::ReflectionProbeData> sources)
    -> Result<void> {
    return StartSources(sources, {});
}
auto ReflectionCubeEncoder::StartGpu(std::span<const GpuReflectionProbe> sources) -> Result<void> {
    std::vector<resource::ReflectionProbeData> metadata;
    std::vector<rhi::TextureHandle> images;
    for (const auto& source : sources) {
        if (!source.metadata || source.metadata->probeId.IsNull() ||
            !std::has_single_bit(source.metadata->size) ||
            source.metadata->mipLevels !=
                static_cast<std::uint32_t>(std::bit_width(source.metadata->size)) ||
            source.images.size() != 6ULL * source.metadata->mipLevels)
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "GPU reflection metadata requires an identity and complete face/mip chains",
                ErrorSubsystem::Rendering);
        const auto& desc = *source.metadata;
        DUCT_TRY(resource::ValidateReflectionProbeVolume(desc.capturePosition, desc.boxMin,
                                                         desc.boxMax, desc.blendDistance));
        for (std::size_t i = 0; i < source.images.size(); ++i) {
            DUCT_TRY_ASSIGN(auto info, gpu_.GetDevice().GetTextureInfo(source.images[i]));
            const auto extent = std::max(1U, desc.size >> (i % desc.mipLevels));
            if (info.width != extent || info.height != extent || info.mipLevels != 1 ||
                info.arrayLayers != 1 || info.dimension != rhi::TextureDimension::Texture2D ||
                info.format != rhi::Format::R16G16B16A16_SFloat ||
                !rhi::HasAnyFlag(info.usage, rhi::TextureUsage::Sampled))
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "GPU reflection image does not match its face/mip metadata",
                    ErrorSubsystem::Rendering);
        }
        metadata.push_back(source.metadata);
        images.insert(images.end(), source.images.begin(), source.images.end());
    }
    return StartSources(metadata, images);
}
auto ReflectionCubeEncoder::StartSources(std::span<const resource::ReflectionProbeData> sources,
                                         std::span<const rhi::TextureHandle> gpuImages)
    -> Result<void> {
    if (!IsRetired() || planned_ || ticket_.IsValid() || !results_.empty())
        return Result<void>::Err(ErrorCode::InvalidState, "Reflection encoding is still active",
                                 ErrorSubsystem::Rendering);
    if (sources.empty())
        return Result<void>::Err(ErrorCode::InvalidData, "Reflection encoding requires input",
                                 ErrorSubsystem::Rendering);
    std::uint64_t totalBytes = 0;
    for (const auto& source : sources) {
        if (gpuImages.empty())
            DUCT_TRY(resource::ValidateReflectionProbe(*source));
        if (source->format != resource::TextureFormat::R16G16B16A16_SFloat)
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Reflection encoder requires FP16 input",
                                     ErrorSubsystem::Rendering);
        for (std::uint32_t face = 0; face < 6; ++face)
            for (std::uint32_t mip = 0; mip < source->mipLevels; ++mip) {
                const auto extent = std::max(1U, source->size >> mip);
                const auto blocks = BlockCount(extent);
                if (blocks > std::numeric_limits<std::uint32_t>::max())
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Reflection image block offset exceeds uint32",
                                             ErrorSubsystem::Rendering);
                totalBytes += blocks * kBlockBytes;
            }
    }
    blockCapacityBytes_ = std::min(
        {totalBytes, gpu_.ReadbackQueueCapacityBytes() / kBlockBytes * kBlockBytes,
         static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max()) * kBlockBytes});
    if (blockCapacityBytes_ == 0)
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Reflection encoding requires at least one 16-byte BC6H block",
                                 ErrorSubsystem::Rendering);
    cancelled_ = false;
    blocksUsed_ = false;
    nextImage_ = 0;
    nextBlock_ = 0;
    assembling_.clear();
    sources_.assign(sources.begin(), sources.end());
    DUCT_TRY_ASSIGN(blocks_, gpu_.CreateBuffer({.size = blockCapacityBytes_,
                                                .usage = rhi::BufferUsage::Storage |
                                                         rhi::BufferUsage::TransferSrc,
                                                .memoryUsage = rhi::MemoryUsage::GpuOnly,
                                                .debugName = "reflection_bc6h_blocks"}));
    std::optional<gpu_runtime::UploadBatch> upload;
    if (gpuImages.empty()) {
        DUCT_TRY_ASSIGN(auto opened, gpu_.BeginUploadBatch("reflection_encoding_input"));
        upload.emplace(std::move(opened));
    }
    std::size_t gpuIndex = 0;
    for (const auto& source : sources_) {
        auto& output = assembling_.emplace_back();
        output.probeId = source->probeId;
        output.capturePosition = source->capturePosition;
        output.boxMin = source->boxMin;
        output.boxMax = source->boxMax;
        output.priority = source->priority;
        output.blendDistance = source->blendDistance;
        output.size = source->size;
        output.mipLevels = source->mipLevels;
        output.sourceScene = source->sourceScene;
        output.sourceSceneRevision = source->sourceSceneRevision;
        output.sourceAssets = source->sourceAssets;
        output.format = resource::TextureFormat::BC6H_UFloat;
        std::size_t offset = 0;
        for (std::uint32_t face = 0; face < 6; ++face)
            for (std::uint32_t mip = 0; mip < source->mipLevels; ++mip) {
                const auto extent = std::max(1U, source->size >> mip);
                const auto bytes = static_cast<std::size_t>(extent) * extent * 8;
                auto& image = images_.emplace_back();
                image.extent = extent;
                image.probe = assembling_.size() - 1;
                image.byteOffset = output.pixels.size();
                output.pixels.resize(output.pixels.size() + BlockCount(extent) * kBlockBytes);
                if (!gpuImages.empty()) {
                    image.texture = gpuImages[gpuIndex++];
                    image.owned = false;
                } else {
                    DUCT_TRY_ASSIGN(image.texture,
                                    gpu_.CreateTexture({.width = extent,
                                                        .height = extent,
                                                        .format = rhi::Format::R16G16B16A16_SFloat,
                                                        .usage = rhi::TextureUsage::Sampled |
                                                                 rhi::TextureUsage::TransferDst,
                                                        .debugName = "reflection_encoding_fp16"}));
                    DUCT_TRY(gpu_.QueueUpload(
                        *upload, {.dst = image.texture,
                                  .width = extent,
                                  .height = extent,
                                  .format = rhi::Format::R16G16B16A16_SFloat,
                                  .data = std::span(source->pixels).subspan(offset, bytes),
                                  .debugName = "reflection_encoding_fp16"}));
                }
                offset += bytes;
                DUCT_TRY_ASSIGN(
                    image.group,
                    gpu_.AllocateBindGroup({.layout = groupLayout_,
                                            .kind = gpu_runtime::DescriptorKind::StorageBuffer,
                                            .debugName = "reflection_encoder_image"}));
                const std::array writes{
                    rhi::BindGroupWrite{.bindGroup = image.group,
                                        .binding = 0,
                                        .type = rhi::BindingType::StorageBuffer,
                                        .buffer = {.buffer = blocks_,
                                                   .range = blockCapacityBytes_,
                                                   .stride = kBlockBytes}},
                    rhi::BindGroupWrite{.bindGroup = image.group,
                                        .binding = 1,
                                        .type = rhi::BindingType::CombinedImageSampler,
                                        .image = {.texture = image.texture, .sampler = sampler_}}};
                DUCT_TRY(gpu_.UpdateBindGroup(writes));
            }
    }
    if (upload) {
        DUCT_TRY_ASSIGN(auto completed, gpu_.SubmitUploadBatch(*upload));
        (void)completed;
        return gpu_.ConsumeUploadBatch(*upload);
    }
    return Result<void>::Ok();
}

auto ReflectionCubeEncoder::AppendCommands(frame_graph::Graph& graph,
                                           rhi::FrameResourceContext frame,
                                           rhi::GpuRetirementToken rollback) -> Result<void> {
    if (IsRetired() || planned_ || submitted_ || cancelled_)
        return Result<void>::Ok();
    if (!rollback.IsValid() || !gpu_.GetDevice().IsGpuProgressRetired(rollback.progress))
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Reflection encoding requires rollback proof",
                                 ErrorSubsystem::Rendering);
    const auto budget = gpu_.ReadbackQueueCapacityBytes();
    const auto used = gpu_.CaptureLedgerSnapshot().readbackQueueInFlightBytes;
    if (used >= budget)
        return Result<void>::Ok();
    const auto availableBlocks = std::min(blockCapacityBytes_, budget - used) / kBlockBytes;
    if (availableBlocks == 0)
        return Result<void>::Ok();
    ranges_.clear();
    std::uint32_t outputOffset = 0;
    for (auto image = nextImage_; image < images_.size() && outputOffset < availableBlocks;
         ++image) {
        const auto first = image == nextImage_ ? nextBlock_ : 0;
        const auto count = static_cast<std::uint32_t>(
            std::min(BlockCount(images_[image].extent) - first, availableBlocks - outputOffset));
        ranges_.push_back({image, first, count, outputOffset});
        outputOffset += count;
    }
    chunkBytes_ = static_cast<std::uint64_t>(outputOffset) * kBlockBytes;
    planned_ = true;
    recorded_ = false;
    rollback_ = rollback;
    frame_ = frame;
    DUCT_TRY_ASSIGN(readback_, gpu_.CreateBuffer({.size = chunkBytes_,
                                                  .usage = rhi::BufferUsage::TransferDst,
                                                  .memoryUsage = rhi::MemoryUsage::GpuToCpu,
                                                  .debugName = "reflection_bc6h_readback"}));
    DUCT_TRY_ASSIGN(ticket_, gpu_.EnqueueReadback({.size = chunkBytes_,
                                                   .debugName = "reflection_bc6h_readback",
                                                   .buffer = readback_}));
    auto& builder = graph.GetBuilder();
    const auto blocks = builder.ImportBuffer(
        "Reflection BC6H blocks", blocks_,
        {.sizeBytes = blockCapacityBytes_,
         .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::TransferSrc,
         .initialState = blocksUsed_ ? rhi::ResourceState::CopySrc : rhi::ResourceState::Common,
         .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
         .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
         .finalState = rhi::ResourceState::CopySrc});
    const auto readback = builder.ImportBuffer(
        "Reflection BC6H readback", readback_,
        {.sizeBytes = chunkBytes_,
         .usage = rhi::BufferUsage::TransferDst,
         .memoryUsage = rhi::MemoryUsage::GpuToCpu,
         .initialState = rhi::ResourceState::CopyDst,
         .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
         .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent});
    for (const auto& range : ranges_) {
        const auto& image = images_[range.image];
        const auto input = builder.ImportTexture(
            "Reflection encoding FP16", image.texture,
            {.width = image.extent,
             .height = image.extent,
             .usage = image.owned ? rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst
                                  : rhi::TextureUsage::Sampled,
             .format = rhi::Format::R16G16B16A16_SFloat,
             .initialState = rhi::ResourceState::ShaderRead,
             .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
             .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
             .outputKind = frame_graph::FrameOutputKind::Offscreen,
             .outputPolicy = frame_graph::FrameOutputPolicy::SameFrame});
        // Each dispatch is a graph pass: the graph owns the shared output's UAV ordering.
        DUCT_TRY(builder.BeginPass(
            "reflection_cube_encode/" + std::to_string(range.image) + "/" +
                std::to_string(range.firstBlock),
            frame_graph::PassType::Compute,
            [this, image, range](frame_graph::ExecuteContext& context) -> Result<void> {
                DUCT_TRY(context.commandList.SetComputePipeline(pipeline_));
                DUCT_TRY(context.commandList.SetComputeBindGroup(0, layout_, image.group));
                const auto groups = range.blockCount / kThreadsPerGroup +
                                    (range.blockCount % kThreadsPerGroup != 0);
                const auto blocksWide = (image.extent + kBlockWidth - 1) / kBlockWidth;
                const auto groupsWide =
                    std::min((blocksWide + kGroupWidth - 1) / kGroupWidth, groups);
                const EncodeParameters parameters{image.extent,       image.extent,
                                                  range.firstBlock,   range.blockCount,
                                                  range.outputOffset, groupsWide};
                DUCT_TRY(
                    context.commandList.PushConstants(layout_, rhi::ShaderStageMask::Compute, 0,
                                                      std::as_bytes(std::span{&parameters, 1})));
                return context.commandList.Dispatch(groupsWide,
                                                    (groups + groupsWide - 1) / groupsWide, 1);
            },
            {.hasSideEffects = true}));
        DUCT_TRY(builder.Write(blocks, rhi::ResourceState::ShaderWrite,
                               frame_graph::FrameAccessStage::ComputeShader,
                               frame_graph::FrameQueueIntent::Graphics));
        DUCT_TRY(builder.Read(input, rhi::ResourceState::ShaderRead,
                              frame_graph::FrameAccessStage::ComputeShader,
                              frame_graph::FrameQueueIntent::Graphics));
    }
    DUCT_TRY(builder.BeginPass("reflection_bc6h_readback", frame_graph::PassType::Copy,
                               [this](frame_graph::ExecuteContext& context) -> Result<void> {
                                   DUCT_TRY(context.commandList.CopyBufferRegion(
                                       blocks_, 0, readback_, 0, chunkBytes_));
                                   recorded_ = true;
                                   return Result<void>::Ok();
                               },
                               {.hasSideEffects = true}));
    DUCT_TRY(builder.Read(blocks, rhi::ResourceState::CopySrc,
                          frame_graph::FrameAccessStage::Transfer,
                          frame_graph::FrameQueueIntent::Graphics));
    return builder.Write(readback, rhi::ResourceState::CopyDst,
                         frame_graph::FrameAccessStage::Transfer,
                         frame_graph::FrameQueueIntent::Graphics);
}

auto ReflectionCubeEncoder::FinishFrame(std::optional<rhi::GpuRetirementToken> submitted)
    -> Result<void> {
    if (!planned_)
        return Result<void>::Ok();
    if (submitted) {
        submitted_ = lastUse_ = submitted;
        DUCT_TRY(gpu_.SubmitReadback(ticket_, *submitted));
        planned_ = false;
        if (!recorded_)
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Submitted reflection encode was not recorded",
                                     ErrorSubsystem::Rendering);
        blocksUsed_ = true;
    } else {
        if (ticket_.IsValid()) {
            DUCT_TRY(gpu_.AbortReadback(ticket_));
            ticket_ = {};
        }
        DUCT_TRY(Retire(rollback_));
        assembling_.clear();
        planned_ = false;
    }
    return Result<void>::Ok();
}

auto ReflectionCubeEncoder::Poll() -> Result<void> {
    if (cancelled_) {
        results_.clear();
        assembling_.clear();
        if (IsRetired())
            sources_.clear();
    }
    if (gpu_.GetDevice().IsDeviceLost())
        return Result<void>::Err(ErrorCode::DeviceLost, "Reflection encoder device lost",
                                 ErrorSubsystem::Rendering);
    if (submitted_ && gpu_.GetDevice().IsGpuProgressRetired(submitted_->progress)) {
        auto completion = Result<void>::Ok();
        if (ticket_.IsValid()) {
            std::vector<std::byte> bytes;
            if (!cancelled_)
                bytes.resize(chunkBytes_);
            completion = gpu_.FinishReadback(ticket_, readback_, *submitted_, bytes);
            if (completion.IsOk() && !cancelled_) {
                for (const auto& range : ranges_) {
                    const auto& image = images_[range.image];
                    auto& output = assembling_[image.probe].pixels;
                    std::memcpy(output.data() + image.byteOffset +
                                    static_cast<std::size_t>(range.firstBlock) * kBlockBytes,
                                bytes.data() +
                                    static_cast<std::size_t>(range.outputOffset) * kBlockBytes,
                                static_cast<std::size_t>(range.blockCount) * kBlockBytes);
                }
                const auto& last = ranges_.back();
                nextImage_ = last.image;
                nextBlock_ = last.firstBlock + last.blockCount;
                if (nextBlock_ == BlockCount(images_[nextImage_].extent)) {
                    ++nextImage_;
                    nextBlock_ = 0;
                }
            }
        }
        if (completion.IsErr() && ticket_.IsValid())
            return completion; // No consumption: keep the submitted ownership for cleanup/retry.
        const auto token = *submitted_;
        const bool complete = nextImage_ == images_.size();
        if (completion.IsOk() && !cancelled_ && complete)
            for (const auto& desc : assembling_) {
                completion = resource::ValidateReflectionProbe(desc);
                if (completion.IsErr())
                    break;
            }
        if (cancelled_ || completion.IsErr() || complete) {
            if (completion.IsErr())
                cancelled_ = true;
            auto retired = Retire(token);
            if (retired.IsErr()) {
                cancelled_ = true;
                if (completion.IsErr())
                    return Result<void>::Err(std::move(completion)
                                                 .TakeError()
                                                 .WithRelated(std::move(retired).TakeError()));
                return retired;
            }
            if (!cancelled_)
                for (auto& desc : assembling_)
                    results_.push_back(
                        std::make_shared<const resource::ReflectionProbeResourceDesc>(
                            std::move(desc)));
            assembling_.clear();
        }
        ranges_.clear();
        submitted_.reset();
        return completion;
    } else if (cancelled_ && !planned_ && !submitted_ && !IsRetired()) {
        DUCT_TRY_ASSIGN(auto token, gpu_.GetDevice().IssueCompletedRetirementToken(
                                        rhi::GpuQueueClass::Graphics, "reflection_encode_cancel"));
        DUCT_TRY(Retire(token));
    }
    return Result<void>::Ok();
}

auto ReflectionCubeEncoder::TakeResults() -> std::vector<resource::ReflectionProbeData> {
    return std::exchange(results_, {});
}

auto ReflectionCubeEncoder::Retire(rhi::GpuRetirementToken token) -> Result<void> {
    for (auto& image : images_) {
        if (image.group.IsValid()) {
            DUCT_TRY(gpu_.RetireBindGroup(image.group, token));
            image.group.Reset();
        }
        if (image.owned && image.texture.IsValid()) {
            DUCT_TRY(gpu_.RetireTexture(image.texture, token));
            image.texture.Reset();
        }
    }
    images_.clear();
    for (auto* buffer : {&blocks_, &readback_})
        if (buffer->IsValid()) {
            DUCT_TRY(gpu_.RetireBuffer(*buffer, token));
            buffer->Reset();
        }
    sources_.clear();
    ranges_.clear();
    return Result<void>::Ok();
}

auto ReflectionCubeEncoder::Shutdown() -> Result<void> {
    cancelled_ = true;
    auto& device = gpu_.GetDevice();
    if (!device.IsDeviceLost()) {
        if (untrackable_)
            device.WaitIdle();
        if (submitted_)
            DUCT_TRY(device.WaitForFrameCompletion(frame_));
        DUCT_TRY(Poll());
        if (planned_)
            DUCT_TRY(FinishFrame(std::nullopt));
        auto proof = lastUse_;
        if (!proof && rollback_.IsValid())
            proof = rollback_;
        if (!proof) {
            DUCT_TRY_ASSIGN(
                proof, device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics,
                                                            "reflection_encoder_unused_shutdown"));
        }
        const auto token = *proof;
        DUCT_TRY(Retire(token));
        if (sampler_.IsValid()) {
            DUCT_TRY(gpu_.ReleaseSampler(sampler_, token));
            sampler_.Reset();
        }
        if (pipeline_.IsValid())
            device.DestroyComputePipeline(pipeline_);
        if (layout_.IsValid())
            device.DestroyPipelineLayout(layout_);
        if (groupLayout_.IsValid())
            device.DestroyBindGroupLayout(groupLayout_);
        if (shader_.IsValid())
            device.DestroyShaderModule(shader_);
    }
    pipeline_.Reset();
    layout_.Reset();
    groupLayout_.Reset();
    shader_.Reset();
    results_.clear();
    return Result<void>::Ok();
}
} // namespace duct::render_runtime
