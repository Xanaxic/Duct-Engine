#include "reflection_bake_gpu_images.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <utility>

namespace duct::render_runtime {
namespace {
using namespace rhi;
namespace fg = frame_graph;
constexpr auto kUsage =
    TextureUsage::Sampled | TextureUsage::TransferSrc | TextureUsage::TransferDst;
auto Align(std::uint64_t value, std::uint64_t alignment) -> std::uint64_t {
    alignment = std::max<std::uint64_t>(1, alignment);
    return (value + alignment - 1) / alignment * alignment;
}
} // namespace
struct ReflectionBakeGpuImages::Impl {
    explicit Impl(gpu_runtime::Runtime& runtime) : gpu(runtime) {}
    gpu_runtime::Runtime& gpu;
    struct Probe {
        resource::ReflectionProbeData metadata;
        std::vector<TextureHandle> images;
    };
    std::vector<std::vector<Probe>> tiers;
    std::vector<resource::ReflectionProbeResourceDesc> exporting;
    struct Image {
        TextureHandle texture;
        std::size_t probe = 0, offset = 0;
        std::uint32_t extent = 0;
        fg::ResourceHandle imported = fg::kInvalidResourceHandle;
    };
    std::vector<Image> images;
    std::size_t next = 0;
    std::uint32_t nextRow = 0;
    struct Readback {
        TextureHandle scratch{};
        BufferHandle buffer{};
        gpu_runtime::ReadbackTicket ticket{};
        FrameResourceContext frame{};
        GpuRetirementToken rollback{};
        std::optional<GpuRetirementToken> submitted;
        std::size_t image = 0;
        std::uint32_t row = 0, rows = 0, pitch = 0;
        bool recorded = false;
    };
    std::vector<std::shared_ptr<Readback>> pending, planned;
    std::vector<resource::ReflectionProbeData> results;
    bool requested = false, cancelled = false, untrackable = false;
    FrameResourceContext lastFrame{};
    std::optional<GpuRetirementToken> lastUse;
};
ReflectionBakeGpuImages::ReflectionBakeGpuImages(gpu_runtime::Runtime& gpu)
    : impl_(std::make_unique<Impl>(gpu)) {}
ReflectionBakeGpuImages::~ReflectionBakeGpuImages() {
    auto closed = Shutdown();
    if (closed.IsErr())
        Fatal("ReflectionBakeGpuImages", closed.GetError());
}
auto ReflectionBakeGpuImages::Create(
    gpu_runtime::Runtime& gpu, std::span<const resource::ReflectionProbeResourceDesc> metadata,
    std::uint32_t size, std::uint32_t tiers) -> Result<std::unique_ptr<ReflectionBakeGpuImages>> {
    if (metadata.empty() || !std::has_single_bit(size) || tiers == 0)
        return Result<std::unique_ptr<ReflectionBakeGpuImages>>::Err(
            ErrorCode::InvalidData,
            "Reflection images require probes, complete mip chains and quality tiers",
            ErrorSubsystem::Rendering);
    auto result = std::unique_ptr<ReflectionBakeGpuImages>(new ReflectionBakeGpuImages(gpu));
    for (std::uint32_t tier = 0; tier < tiers; ++tier) {
        auto& output = result->impl_->tiers.emplace_back();
        for (const auto& input : metadata) {
            DUCT_TRY(resource::ValidateReflectionProbeVolume(input.capturePosition, input.boxMin,
                                                             input.boxMax, input.blendDistance));
            auto& probe = output.emplace_back();
            auto desc = std::make_shared<resource::ReflectionProbeResourceDesc>(input);
            desc->size = size;
            desc->mipLevels = static_cast<std::uint32_t>(std::bit_width(size));
            desc->pixels.clear();
            desc->format = resource::TextureFormat::R16G16B16A16_SFloat;
            probe.metadata = desc;
            for (std::uint32_t face = 0; face < 6; ++face)
                for (std::uint32_t mip = 0; mip < desc->mipLevels; ++mip) {
                    const auto extent = size >> mip;
                    DUCT_TRY_ASSIGN(
                        auto image,
                        gpu.CreateTexture({.width = extent,
                                           .height = extent,
                                           .format = Format::R16G16B16A16_SFloat,
                                           .usage = kUsage,
                                           .debugName = "reflection_bake_filtered_face"}));
                    probe.images.push_back(image);
                }
        }
    }
    return Result<std::unique_ptr<ReflectionBakeGpuImages>>::Ok(std::move(result));
}
auto ReflectionBakeGpuImages::Targets(std::uint32_t tier, std::size_t probe) const
    -> std::span<const TextureHandle> {
    return impl_->tiers[tier][probe].images;
}
auto ReflectionBakeGpuImages::Sources(std::uint32_t tier) const -> std::vector<GpuReflectionProbe> {
    std::vector<GpuReflectionProbe> sources;
    for (const auto& probe : impl_->tiers[tier])
        sources.push_back({probe.metadata, probe.images});
    return sources;
}
auto ReflectionBakeGpuImages::RequestExport(std::uint32_t tier) -> Result<void> {
    auto& p = *impl_;
    if (p.requested || !p.results.empty())
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Reflection preview export is already active",
                                 ErrorSubsystem::Rendering);
    p.images.clear();
    p.exporting.clear();
    p.next = 0;
    p.nextRow = 0;
    p.requested = true;
    for (std::size_t i = 0; i < p.tiers[tier].size(); ++i) {
        const auto& source = p.tiers[tier][i];
        p.exporting.push_back(*source.metadata);
        auto& desc = p.exporting.back();
        std::size_t offset = 0;
        for (std::size_t image = 0; image < source.images.size(); ++image) {
            const auto extent = desc.size >> (image % desc.mipLevels);
            p.images.push_back(
                {.texture = source.images[image], .probe = i, .offset = offset, .extent = extent});
            offset += static_cast<std::size_t>(extent) * extent * 8;
        }
        desc.pixels.resize(offset);
    }
    return Result<void>::Ok();
}
auto ReflectionBakeGpuImages::AppendExport(fg::Graph& graph, FrameResourceContext frame,
                                           GpuRetirementToken rollback) -> Result<void> {
    auto& p = *impl_;
    if (p.cancelled || !p.requested || !p.planned.empty())
        return Result<void>::Ok();
    auto& b = graph.GetBuilder();
    const auto budget = p.gpu.ReadbackQueueCapacityBytes();
    auto used = p.gpu.CaptureLedgerSnapshot().readbackQueueInFlightBytes;
    const auto alignment = p.gpu.GetDevice().GetFeatureProfile().limits.bufferCopyRowPitchAlignment;
    while (p.next < p.images.size()) {
        auto& image = p.images[p.next];
        const auto pitch = static_cast<std::uint32_t>(Align(image.extent * 8ULL, alignment));
        if (pitch > budget)
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Reflection readback budget cannot hold one image row",
                                     ErrorSubsystem::Rendering);
        if (used > budget || budget - used < pitch)
            break;
        const auto rows = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(image.extent - p.nextRow, (budget - used) / pitch));
        auto record = std::make_shared<Impl::Readback>();
        record->frame = frame;
        record->rollback = rollback;
        record->image = p.next;
        record->row = p.nextRow;
        record->rows = rows;
        record->pitch = pitch;
        DUCT_TRY_ASSIGN(record->buffer,
                        p.gpu.CreateBuffer({.size = static_cast<std::uint64_t>(rows) * pitch,
                                            .usage = BufferUsage::TransferDst,
                                            .memoryUsage = MemoryUsage::GpuToCpu,
                                            .debugName = "reflection_preview_export"}));
        p.pending.push_back(record);
        p.planned.push_back(record);
        DUCT_TRY_ASSIGN(record->ticket,
                        p.gpu.EnqueueReadback({.size = static_cast<std::uint64_t>(rows) * pitch,
                                               .debugName = "reflection_preview_export",
                                               .buffer = record->buffer}));
        if (image.imported == fg::kInvalidResourceHandle)
            image.imported =
                b.ImportTexture("Reflection filtered face", image.texture,
                                {.width = image.extent,
                                 .height = image.extent,
                                 .usage = kUsage,
                                 .format = Format::R16G16B16A16_SFloat,
                                 .initialState = ResourceState::ShaderRead,
                                 .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                                 .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                                 .outputKind = fg::FrameOutputKind::Offscreen,
                                 .outputPolicy = fg::FrameOutputPolicy::SameFrame});
        const auto source = image.imported;
        auto readImage = source;
        auto readTexture = image.texture;
        const auto name =
            "reflection_preview_export/" + std::to_string(p.next) + "/" + std::to_string(p.nextRow);
        if (rows != image.extent) {
            DUCT_TRY_ASSIGN(
                record->scratch,
                p.gpu.CreateTexture({.width = image.extent,
                                     .height = rows,
                                     .format = Format::R16G16B16A16_SFloat,
                                     .usage = TextureUsage::TransferDst | TextureUsage::TransferSrc,
                                     .debugName = "reflection_preview_rows"}));
            readTexture = record->scratch;
            readImage =
                b.ImportTexture("Reflection export rows", readTexture,
                                {.width = image.extent,
                                 .height = rows,
                                 .usage = TextureUsage::TransferDst | TextureUsage::TransferSrc,
                                 .format = Format::R16G16B16A16_SFloat,
                                 .initialState = p.gpu.GetDevice().GetBackend() == Backend::D3D12
                                                     ? ResourceState::Common
                                                     : ResourceState::Undefined,
                                 .discardContentsBeforeFirstWrite =
                                     p.gpu.GetDevice().GetBackend() == Backend::Vulkan,
                                 .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                                 .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                                 .outputKind = fg::FrameOutputKind::Offscreen,
                                 .outputPolicy = fg::FrameOutputPolicy::SameFrame});
            DUCT_TRY(b.BeginPass(
                name + "/rows", fg::PassType::Copy,
                [record, texture = image.texture, extent = image.extent](fg::ExecuteContext& c) {
                    return c.commandList.CopyTextureRegion(
                        {.kind = RenderingAttachmentTargetKind::Texture, .texture = texture},
                        record->scratch,
                        {.sourceOffsetY = record->row, .width = extent, .height = record->rows});
                },
                {.hasSideEffects = true}));
            DUCT_TRY(b.Read(source, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                            fg::FrameQueueIntent::Graphics));
            DUCT_TRY(b.Write(readImage, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                             fg::FrameQueueIntent::Graphics));
        }
        const auto buffer =
            b.ImportBuffer("Reflection preview readback", record->buffer,
                           {.sizeBytes = static_cast<std::uint64_t>(pitch) * rows,
                            .usage = BufferUsage::TransferDst,
                            .memoryUsage = MemoryUsage::GpuToCpu,
                            .initialState = ResourceState::CopyDst,
                            .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                            .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
        DUCT_TRY(b.BeginPass(name, fg::PassType::Copy,
                             [record, readTexture](fg::ExecuteContext& c) -> Result<void> {
                                 DUCT_TRY(c.commandList.CopyTextureToBuffer(
                                     readTexture, record->buffer, record->pitch));
                                 record->recorded = true;
                                 return Result<void>::Ok();
                             },
                             {.hasSideEffects = true}));
        DUCT_TRY(b.Read(readImage, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                        fg::FrameQueueIntent::Graphics));
        DUCT_TRY(b.Write(buffer, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                         fg::FrameQueueIntent::Graphics));
        DUCT_TRY(b.BeginPass(name + "/ready", fg::PassType::Compute,
                             [](fg::ExecuteContext&) { return Result<void>::Ok(); },
                             {.hasSideEffects = true}));
        DUCT_TRY(b.Read(source, ResourceState::ShaderRead, fg::FrameAccessStage::ComputeShader,
                        fg::FrameQueueIntent::Graphics));
        used += static_cast<std::uint64_t>(pitch) * rows;
        p.nextRow += rows;
        if (p.nextRow == image.extent) {
            ++p.next;
            p.nextRow = 0;
        }
    }
    return Result<void>::Ok();
}
auto ReflectionBakeGpuImages::FinishFrame(FrameResourceContext frame,
                                          std::optional<GpuRetirementToken> submitted)
    -> Result<void> {
    auto& p = *impl_;
    if (submitted && !p.planned.empty())
        MarkUsed(frame, *submitted);
    for (auto it = p.planned.begin(); it != p.planned.end();) {
        const auto record = *it;
        if (submitted) {
            DUCT_TRY(p.gpu.SubmitReadback(record->ticket, *submitted));
            record->submitted = submitted;
            if (!record->recorded)
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Submitted reflection preview did not record its copy",
                                         ErrorSubsystem::Rendering);
        } else {
            if (record->ticket.IsValid())
                DUCT_TRY(p.gpu.AbortReadback(record->ticket));
            DUCT_TRY(p.gpu.RetireBuffer(record->buffer, record->rollback));
            record->buffer.Reset();
            if (record->scratch.IsValid()) {
                DUCT_TRY(p.gpu.RetireTexture(record->scratch, record->rollback));
                record->scratch.Reset();
            }
            if (!p.cancelled &&
                (record->image < p.next || (record->image == p.next && record->row < p.nextRow))) {
                p.next = record->image;
                p.nextRow = record->row;
            }
            std::erase(p.pending, record);
        }
        it = p.planned.erase(it);
    }
    for (auto& image : p.images)
        image.imported = fg::kInvalidResourceHandle;
    return Result<void>::Ok();
}
void ReflectionBakeGpuImages::MarkUsed(FrameResourceContext frame,
                                       GpuRetirementToken submitted) noexcept {
    impl_->lastUse = submitted;
    impl_->lastFrame = frame;
}
auto ReflectionBakeGpuImages::Poll() -> Result<void> {
    auto& p = *impl_;
    if (p.gpu.GetDevice().IsDeviceLost())
        return Result<void>::Err(ErrorCode::DeviceLost, "Reflection bake images device lost",
                                 ErrorSubsystem::Rendering);
    for (auto it = p.pending.begin(); it != p.pending.end();) {
        const auto record = *it;
        if (!record->submitted ||
            !p.gpu.GetDevice().IsGpuProgressRetired(record->submitted->progress)) {
            ++it;
            continue;
        }
        DUCT_TRY_ASSIGN(auto state, p.gpu.GetReadbackState(record->ticket));
        if (state != gpu_runtime::TicketState::Ready)
            DUCT_TRY(p.gpu.MarkReadbackReady(record->ticket));
        if (p.cancelled)
            DUCT_TRY(p.gpu.ConsumeReadback(record->ticket));
        else {
            std::vector<std::byte> bytes(static_cast<std::uint64_t>(record->pitch) * record->rows);
            DUCT_TRY(p.gpu.ReadReadback(record->ticket, bytes));
            const auto& image = p.images[record->image];
            auto& output = p.exporting[image.probe].pixels;
            for (std::uint32_t y = 0; y < record->rows; ++y)
                std::memcpy(output.data() + image.offset +
                                static_cast<std::uint64_t>(record->row + y) * image.extent * 8,
                            bytes.data() + static_cast<std::uint64_t>(y) * record->pitch,
                            image.extent * 8);
        }
        record->ticket = {};
        DUCT_TRY(p.gpu.RetireBuffer(record->buffer, *record->submitted));
        record->buffer.Reset();
        if (record->scratch.IsValid()) {
            DUCT_TRY(p.gpu.RetireTexture(record->scratch, *record->submitted));
            record->scratch.Reset();
        }
        it = p.pending.erase(it);
    }
    if (p.requested && !p.cancelled && p.next == p.images.size() && p.pending.empty()) {
        for (auto& desc : p.exporting) {
            DUCT_TRY(resource::ValidateReflectionProbe(desc));
            p.results.push_back(
                std::make_shared<const resource::ReflectionProbeResourceDesc>(std::move(desc)));
        }
        p.exporting.clear();
        p.requested = false;
    }
    return Result<void>::Ok();
}
auto ReflectionBakeGpuImages::TakeExport() -> std::vector<resource::ReflectionProbeData> {
    return std::exchange(impl_->results, {});
}
void ReflectionBakeGpuImages::Cancel() noexcept {
    impl_->cancelled = true;
}
void ReflectionBakeGpuImages::NotifyUntrackableSubmission() noexcept {
    impl_->untrackable = true;
    Cancel();
}
auto ReflectionBakeGpuImages::Shutdown() -> Result<void> {
    auto& p = *impl_;
    p.cancelled = true;
    auto& device = p.gpu.GetDevice();
    if (device.IsDeviceLost()) {
        for (auto& r : p.pending)
            if (r->ticket.IsValid())
                DUCT_TRY(p.gpu.AbortReadback(r->ticket));
        p.pending.clear();
        p.planned.clear();
        return Result<void>::Ok();
    }
    if (p.untrackable)
        device.WaitIdle();
    for (const auto& record : p.pending)
        if (record->submitted && !device.IsGpuProgressRetired(record->submitted->progress))
            DUCT_TRY(device.WaitForFrameCompletion(record->frame));
    if (p.lastUse && !device.IsGpuProgressRetired(p.lastUse->progress))
        DUCT_TRY(device.WaitForFrameCompletion(p.lastFrame));
    DUCT_TRY(Poll());
    DUCT_TRY(FinishFrame({}, std::nullopt));
    auto proof = p.lastUse;
    if (!proof) {
        DUCT_TRY_ASSIGN(proof, device.IssueCompletedRetirementToken(
                                   GpuQueueClass::Graphics, "reflection_bake_images_shutdown"));
    }
    const auto token = *proof;
    for (auto& tier : p.tiers)
        for (auto& probe : tier)
            for (auto& image : probe.images)
                if (image.IsValid()) {
                    DUCT_TRY(p.gpu.RetireTexture(image, token));
                    image.Reset();
                }
    return Result<void>::Ok();
}
} // namespace duct::render_runtime
