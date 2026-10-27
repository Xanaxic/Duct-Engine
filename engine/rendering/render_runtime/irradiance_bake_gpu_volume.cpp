#include "irradiance_bake_gpu_volume.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/render_core/render_indirect_lighting.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace duct::render_runtime {
namespace {
namespace fg = frame_graph;
using namespace rhi;
constexpr auto kImageUsage =
    TextureUsage::Sampled | TextureUsage::TransferSrc | TextureUsage::TransferDst;
constexpr auto kBufferUsage = BufferUsage::TransferSrc | BufferUsage::TransferDst;
auto Align(std::uint64_t value, std::uint64_t alignment) -> std::uint64_t {
    alignment = std::max<std::uint64_t>(1, alignment);
    return (value + alignment - 1) / alignment * alignment;
}
} // namespace
struct IrradianceBakeGpuVolume::Impl {
    explicit Impl(gpu_runtime::Runtime& gpu) : gpu(gpu) {}
    gpu_runtime::Runtime& gpu;
    std::vector<resource::IrradianceVolumeResourceDesc> metadata;
    scene_renderer::GpuIrradianceVolume view;
    struct Image {
        TextureHandle texture{};
        std::uint32_t width = 0, height = 0, pitch = 0, bytesPerPixel = 0;
        std::uint64_t offset = 0;
        Format format = Format::R16G16B16A16_SFloat;
        fg::ResourceHandle imported = fg::kInvalidResourceHandle;
    };
    std::array<Image, 3> images;
    BufferHandle storage{}, readback{};
    SamplerHandle sampler{};
    std::uint64_t byteCount = 0;
    fg::ResourceHandle importedStorage = fg::kInvalidResourceHandle;
    std::shared_ptr<IrradianceBakeGpuVolume> geometrySource;
    std::shared_ptr<IrradianceBakeGpuVolume> copySource;
    bool geometryOnly = false, initialized = false, prepared = false, active = false,
         bufferUsed = false;
    bool exportRequested = false, exportPlanned = false, cancelled = false, untrackable = false;
    gpu_runtime::ReadbackTicket ticket{};
    FrameResourceContext lastFrame{}, exportFrame{};
    std::optional<GpuRetirementToken> lastUse, exportSubmission, initializedSubmission;
    GpuRetirementToken rollback{};
    std::vector<resource::IrradianceVolumeData> exported;
    std::vector<std::byte> exportBytes;
    std::uint64_t exportOffset = 0, exportChunkSize = 0;
    bool exportRecorded = false;

    auto Allocate(std::span<const resource::IrradianceVolumeResourceDesc> descriptions, bool seed)
        -> Result<void>;
    void ReleaseCompletedCopySource();
    auto ImportStorage(fg::Graph& graph) -> fg::ResourceHandle;
    auto ImportImage(fg::Graph& graph, std::uint32_t i) -> fg::ResourceHandle;
};
void IrradianceBakeGpuVolume::Impl::ReleaseCompletedCopySource() {
    if (!initializedSubmission ||
        !gpu.GetDevice().IsGpuProgressRetired(initializedSubmission->progress))
        return;
    if (copySource)
        copySource->impl_->ReleaseCompletedCopySource();
    copySource.reset();
    initializedSubmission.reset();
}
IrradianceBakeGpuVolume::IrradianceBakeGpuVolume(gpu_runtime::Runtime& gpu)
    : impl_(std::make_unique<Impl>(gpu)) {}
IrradianceBakeGpuVolume::~IrradianceBakeGpuVolume() {
    auto closed = Shutdown();
    if (closed.IsErr())
        Fatal("IrradianceBakeGpuVolume", closed.GetError());
}
auto IrradianceBakeGpuVolume::Create(gpu_runtime::Runtime& gpu,
                                     const resource::IrradianceVolumeResourceDesc& seed,
                                     std::shared_ptr<IrradianceBakeGpuVolume> geometry)
    -> Result<std::shared_ptr<IrradianceBakeGpuVolume>> {
    return Create(gpu, std::span{&seed, 1}, std::move(geometry));
}
auto IrradianceBakeGpuVolume::Create(gpu_runtime::Runtime& gpu,
                                     std::span<const resource::IrradianceVolumeResourceDesc> seeds,
                                     std::shared_ptr<IrradianceBakeGpuVolume> geometry)
    -> Result<std::shared_ptr<IrradianceBakeGpuVolume>> {
    if (seeds.empty() || seeds.size() > render::kIrradianceVolumeSlots)
        return Result<std::shared_ptr<IrradianceBakeGpuVolume>>::Err(
            ErrorCode::InvalidData, "Irradiance set exceeds the supported volume count",
            ErrorSubsystem::Rendering);
    for (const auto& seed : seeds)
        DUCT_TRY(resource::ValidateIrradianceVolume(seed));
    auto result = std::shared_ptr<IrradianceBakeGpuVolume>(new IrradianceBakeGpuVolume(gpu));
    result->impl_->geometrySource = geometry;
    result->impl_->copySource = std::move(geometry);
    result->impl_->geometryOnly = true;
    DUCT_TRY(result->impl_->Allocate(seeds, true));
    if (result->impl_->geometrySource)
        result->impl_->view.images[1] = result->impl_->geometrySource->View().images[1];
    return Result<std::shared_ptr<IrradianceBakeGpuVolume>>::Ok(std::move(result));
}
auto IrradianceBakeGpuVolume::Clone(std::shared_ptr<IrradianceBakeGpuVolume> source)
    -> Result<std::shared_ptr<IrradianceBakeGpuVolume>> {
    auto result =
        std::shared_ptr<IrradianceBakeGpuVolume>(new IrradianceBakeGpuVolume(source->impl_->gpu));
    DUCT_TRY(result->impl_->Allocate(source->impl_->metadata, false));
    result->impl_->copySource = std::move(source);
    return Result<std::shared_ptr<IrradianceBakeGpuVolume>>::Ok(std::move(result));
}
auto IrradianceBakeGpuVolume::Impl::Allocate(
    std::span<const resource::IrradianceVolumeResourceDesc> descriptions, bool seed)
    -> Result<void> {
    for (const auto& desc : descriptions)
        metadata.push_back({.volumeId = desc.volumeId,
                            .grid = desc.grid,
                            .maxDistance = desc.maxDistance,
                            .sourceScene = desc.sourceScene,
                            .sourceSceneRevision = desc.sourceSceneRevision,
                            .sourceAssets = desc.sourceAssets});
    view.layout = render_assets::MakeIrradianceSetLayout(descriptions);
    std::array<std::uint32_t, 3> widths{}, heights{};
    for (std::uint32_t i = 0; i < 3; ++i) {
        widths[i] = view.layout.dimensions[i][0];
        heights[i] = view.layout.dimensions[i][1];
    }
    const auto& limits = gpu.GetDevice().GetFeatureProfile().limits;
    const auto uploadCapacity = gpu.CaptureLedgerSnapshot().stagingRingCapacityBytes;
    DUCT_TRY_ASSIGN(sampler, gpu.AcquireSampler({.minFilter = FilterMode::Linear,
                                                 .magFilter = FilterMode::Linear,
                                                 .mipFilter = FilterMode::Linear,
                                                 .addressU = AddressMode::ClampToEdge,
                                                 .addressV = AddressMode::ClampToEdge,
                                                 .addressW = AddressMode::ClampToEdge}));
    std::vector<std::byte> initial;
    for (std::uint32_t i = 0; i < 3; ++i) {
        auto& image = images[i];
        image.width = widths[i];
        image.height = heights[i];
        image.bytesPerPixel = i == 1 ? 4 : 8;
        image.format = i == 1 ? Format::R16G16_SFloat : Format::R16G16B16A16_SFloat;
        image.pitch = static_cast<std::uint32_t>(
            Align(image.width * image.bytesPerPixel, limits.bufferCopyRowPitchAlignment));
        image.offset = Align(byteCount, limits.bufferCopyOffsetAlignment);
        byteCount = image.offset + static_cast<std::uint64_t>(image.pitch) * image.height;
        DUCT_TRY_ASSIGN(image.texture, gpu.CreateTexture({.width = image.width,
                                                          .height = image.height,
                                                          .format = image.format,
                                                          .usage = kImageUsage,
                                                          .debugName = "irradiance_bake_atlas"}));
        view.images[i] = {.texture = image.texture, .sampler = sampler};
    }
    if (seed) {
        initial.resize(byteCount);
        for (std::size_t region = 0; region < descriptions.size(); ++region) {
            const auto& desc = descriptions[region];
            const auto energy = resource::MakeIrradianceAtlasLayout(
                static_cast<std::uint32_t>(desc.grid.ProbeCount()));
            const auto geometry = resource::MakeIrradianceGeometryLayout(desc.grid);
            const std::array w{energy.columns * 8, geometry.columns * 16, geometry.columns};
            const std::array h{energy.rows * 8, geometry.rows * 24, geometry.rows};
            const std::array<std::span<const std::byte>, 3> data{desc.irradiance, desc.geometry,
                                                                 desc.probeData};
            for (std::uint32_t i = 0; i < 3; ++i) {
                const auto& image = images[i];
                const auto base = view.layout.regions[region].rowOffsets[i];
                const auto rowBytes = w[i] * image.bytesPerPixel;
                // A member row is narrower than the packed atlas; staging still applies the
                // backend's row-pitch alignment (256 bytes on D3D12).
                const auto uploadPitch = Align(rowBytes, limits.bufferCopyRowPitchAlignment);
                const auto rowsPerUpload = static_cast<std::uint32_t>(uploadCapacity / uploadPitch);
                if (rowsPerUpload == 0)
                    return Result<void>::Err(ErrorCode::OutOfMemory,
                                             "Irradiance seed row exceeds upload capacity",
                                             ErrorSubsystem::Rendering);
                for (std::uint32_t row = 0; row < h[i];) {
                    const auto rows = std::min(rowsPerUpload, h[i] - row);
                    DUCT_TRY_ASSIGN(
                        auto uploaded,
                        gpu.UploadTexture2D({.dst = image.texture,
                                             .offsetY = base + row,
                                             .width = w[i],
                                             .height = rows,
                                             .format = image.format,
                                             .data = data[i].subspan(std::size_t(row) * rowBytes,
                                                                     std::size_t(rows) * rowBytes),
                                             .debugName = "irradiance_bake_seed"}));
                    DUCT_TRY(gpu.ConsumeUpload(uploaded));
                    row += rows;
                }
                for (std::uint32_t y = 0; y < h[i]; ++y)
                    std::memcpy(initial.data() + image.offset +
                                    static_cast<std::uint64_t>(base + y) * image.pitch,
                                data[i].data() + static_cast<std::uint64_t>(y) * rowBytes,
                                rowBytes);
            }
        }
    }
    DUCT_TRY_ASSIGN(storage, gpu.CreateBuffer({.size = byteCount,
                                               .usage = kBufferUsage,
                                               .memoryUsage = MemoryUsage::GpuOnly,
                                               .debugName = "irradiance_bake_atlas_mirror"}));
    if (seed) {
        // The legal atlas/mirror can exceed the staging ring. Consume bounded chunks rather
        // than imposing a smaller probe limit or growing the shared upload budget.
        for (std::uint64_t offset = 0; offset < byteCount;) {
            const auto count = std::min(uploadCapacity, byteCount - offset);
            DUCT_TRY_ASSIGN(auto uploaded,
                            gpu.UploadBuffer({.dst = storage,
                                              .dstOffset = offset,
                                              .data = std::span{initial}.subspan(offset, count),
                                              .debugName = "irradiance_bake_seed_mirror"}));
            DUCT_TRY(gpu.ConsumeUpload(uploaded));
            offset += count;
        }
        initialized = !copySource;
    }
    return Result<void>::Ok();
}
auto IrradianceBakeGpuVolume::View() const noexcept -> const scene_renderer::GpuIrradianceVolume& {
    return impl_->view;
}
auto IrradianceBakeGpuVolume::Impl::ImportStorage(fg::Graph& graph) -> fg::ResourceHandle {
    if (importedStorage == fg::kInvalidResourceHandle)
        importedStorage = graph.GetBuilder().ImportBuffer(
            "Irradiance round mirror", storage,
            {.sizeBytes = byteCount,
             .usage = kBufferUsage,
             .initialState = bufferUsed ? ResourceState::CopySrc : ResourceState::Common,
             .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
             .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
             .finalState = ResourceState::CopySrc});
    active = true;
    return importedStorage;
}
auto IrradianceBakeGpuVolume::Impl::ImportImage(fg::Graph& graph, std::uint32_t i)
    -> fg::ResourceHandle {
    auto& image = images[i];
    if (image.imported == fg::kInvalidResourceHandle)
        image.imported = graph.GetBuilder().ImportTexture(
            "Irradiance round atlas", image.texture,
            {.width = image.width,
             .height = image.height,
             .usage = kImageUsage,
             .format = image.format,
             .initialState =
                 initialized || geometryOnly
                     ? ResourceState::ShaderRead
                     : (gpu.GetDevice().GetBackend() == Backend::D3D12 ? ResourceState::Common
                                                                       : ResourceState::Undefined),
             .discardContentsBeforeFirstWrite =
                 !initialized && !geometryOnly && gpu.GetDevice().GetBackend() == Backend::Vulkan,
             .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
             .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
             .outputKind = fg::FrameOutputKind::Offscreen,
             .outputPolicy = fg::FrameOutputPolicy::SameFrame,
             .finalShaderReadStages = view.shaderReadStages});
    active = true;
    return image.imported;
}
auto IrradianceBakeGpuVolume::AppendPrepare(fg::Graph& graph) -> Result<void> {
    auto& p = *impl_;
    p.ReleaseCompletedCopySource();
    if (p.initialized || p.prepared)
        return Result<void>::Ok();
    p.prepared = true;
    auto& b = graph.GetBuilder();
    const auto target = p.ImportStorage(graph);
    if (p.copySource) {
        DUCT_TRY(p.copySource->AppendPrepare(graph));
        const auto source = p.copySource->impl_->ImportStorage(graph);
        DUCT_TRY(b.BeginPass(
            "irradiance_round_clone/" + std::to_string(p.storage.index), fg::PassType::Copy,
            [&p](fg::ExecuteContext& c) {
                const auto& image = p.images[1];
                return c.commandList.CopyBufferRegion(
                    p.copySource->impl_->storage, p.geometryOnly ? image.offset : 0, p.storage,
                    p.geometryOnly ? image.offset : 0,
                    p.geometryOnly ? static_cast<std::uint64_t>(image.pitch) * image.height
                                   : p.byteCount);
            },
            {.hasSideEffects = true}));
        DUCT_TRY(b.Read(source, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                        fg::FrameQueueIntent::Graphics));
        DUCT_TRY(b.Write(target, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                         fg::FrameQueueIntent::Graphics));
    }
    for (std::uint32_t i = 0; i < 3; ++i) {
        if (p.geometryOnly && i != 1)
            continue;
        const auto image = p.ImportImage(graph, i);
        DUCT_TRY(b.BeginPass("irradiance_round_initialize/" + std::to_string(p.storage.index) +
                                 "/" + std::to_string(i),
                             fg::PassType::Copy,
                             [&p, i](fg::ExecuteContext& c) {
                                 const auto& v = p.images[i];
                                 return c.commandList.CopyBufferToTexture(
                                     p.storage, v.offset, v.pitch, v.texture,
                                     {.width = v.width, .height = v.height});
                             },
                             {.hasSideEffects = true}));
        DUCT_TRY(b.Read(target, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                        fg::FrameQueueIntent::Graphics));
        DUCT_TRY(b.Write(image, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                         fg::FrameQueueIntent::Graphics));
    }
    return Result<void>::Ok();
}
auto IrradianceBakeGpuVolume::Tiles(fg::Graph& graph, std::uint32_t skyIndex)
    -> std::array<LightingBakeGpuTile, 3> {
    auto& p = *impl_;
    std::size_t regionIndex = 0;
    while (regionIndex < p.view.layout.regions.size() &&
           skyIndex >= p.view.layout.regions[regionIndex].grid.SkyProbeCount()) {
        skyIndex -= p.view.layout.regions[regionIndex].grid.SkyProbeCount();
        ++regionIndex;
    }
    DUCT_ASSERT(regionIndex < p.view.layout.regions.size(),
                "Probe must belong to the complete set");
    const auto& region = p.view.layout.regions[regionIndex];
    const auto energy =
        resource::MakeIrradianceAtlasLayout(static_cast<std::uint32_t>(region.grid.ProbeCount()));
    const auto geometry = resource::MakeIrradianceGeometryLayout(region.grid);
    const auto index = region.grid.IrradianceIndex(skyIndex).value_or(0);
    const std::array columns{energy.columns, geometry.columns, geometry.columns};
    const std::array indices{index, skyIndex, skyIndex};
    const std::array widths{8U, 16U, 1U}, heights{8U, 24U, 1U};
    std::array<LightingBakeGpuTile, 3> result;
    for (std::uint32_t i = 0; i < 3; ++i) {
        const auto& v = p.images[i];
        const auto x = indices[i] % columns[i] * widths[i],
                   y = region.rowOffsets[i] + indices[i] / columns[i] * heights[i];
        result[i] = {.texture = v.texture,
                     .width = v.width,
                     .height = v.height,
                     .x = x,
                     .y = y,
                     .image = p.ImportImage(graph, i),
                     .mirror = p.storage,
                     .storage = p.ImportStorage(graph),
                     .offset =
                         v.offset + static_cast<std::uint64_t>(y) * v.pitch + x * v.bytesPerPixel,
                     .rowPitch = v.pitch};
    }
    return result;
}
void IrradianceBakeGpuVolume::RequestExport() noexcept {
    impl_->exportRequested = true;
}
auto IrradianceBakeGpuVolume::AppendExport(fg::Graph& graph, FrameResourceContext frame,
                                           GpuRetirementToken rollback) -> Result<void> {
    auto& p = *impl_;
    if (!p.exportRequested || p.ticket.IsValid() || !p.exported.empty() || p.cancelled)
        return Result<void>::Ok();
    p.exportChunkSize =
        std::min(p.byteCount - p.exportOffset, p.gpu.ReadbackQueueCapacityBytes() / 4 * 4);
    if (p.exportChunkSize == 0)
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Irradiance export requires at least four readback bytes",
                                 ErrorSubsystem::Rendering);
    p.exportRecorded = false;
    p.exportPlanned = true;
    p.exportFrame = frame;
    p.rollback = rollback;
    DUCT_TRY_ASSIGN(p.readback, p.gpu.CreateBuffer({.size = p.exportChunkSize,
                                                    .usage = BufferUsage::TransferDst,
                                                    .memoryUsage = MemoryUsage::GpuToCpu,
                                                    .debugName = "irradiance_tier_export"}));
    DUCT_TRY_ASSIGN(p.ticket, p.gpu.EnqueueReadback({.size = p.exportChunkSize,
                                                     .debugName = "irradiance_tier_export",
                                                     .buffer = p.readback}));
    auto& b = graph.GetBuilder();
    const auto source = p.ImportStorage(graph);
    const auto target =
        b.ImportBuffer("Irradiance tier export", p.readback,
                       {.sizeBytes = p.exportChunkSize,
                        .usage = BufferUsage::TransferDst,
                        .memoryUsage = MemoryUsage::GpuToCpu,
                        .initialState = ResourceState::CopyDst,
                        .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                        .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
    DUCT_TRY(b.BeginPass("irradiance_tier_export", fg::PassType::Copy,
                         [&p](fg::ExecuteContext& c) -> Result<void> {
                             DUCT_TRY(c.commandList.CopyBufferRegion(
                                 p.storage, p.exportOffset, p.readback, 0, p.exportChunkSize));
                             p.exportRecorded = true;
                             return Result<void>::Ok();
                         },
                         {.hasSideEffects = true}));
    DUCT_TRY(b.Read(source, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                    fg::FrameQueueIntent::Graphics));
    return b.Write(target, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                   fg::FrameQueueIntent::Graphics);
}
void IrradianceBakeGpuVolume::MarkUsed(FrameResourceContext frame,
                                       GpuRetirementToken submitted) noexcept {
    impl_->lastFrame = frame;
    impl_->lastUse = submitted;
    if (impl_->geometrySource)
        impl_->geometrySource->MarkUsed(frame, submitted);
}
auto IrradianceBakeGpuVolume::FinishFrame(FrameResourceContext frame,
                                          std::optional<GpuRetirementToken> submitted)
    -> Result<void> {
    auto& p = *impl_;
    if (p.active && submitted) {
        MarkUsed(frame, *submitted);
        if (p.importedStorage != fg::kInvalidResourceHandle)
            p.bufferUsed = true;
    }
    if (p.prepared && submitted) {
        p.initialized = true;
        p.initializedSubmission = submitted;
    }
    if (p.copySource && p.prepared)
        DUCT_TRY(p.copySource->FinishFrame(frame, submitted));
    if (p.exportPlanned) {
        if (submitted) {
            DUCT_TRY(p.gpu.SubmitReadback(p.ticket, *submitted));
            p.exportSubmission = submitted;
            if (!p.exportRecorded)
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Submitted irradiance export did not record its copy",
                                         ErrorSubsystem::Rendering);
        } else {
            if (p.ticket.IsValid())
                DUCT_TRY(p.gpu.AbortReadback(p.ticket));
            p.ticket = {};
            if (p.readback.IsValid())
                DUCT_TRY(p.gpu.RetireBuffer(p.readback, p.rollback));
            p.readback.Reset();
        }
    }
    p.importedStorage = fg::kInvalidResourceHandle;
    for (auto& v : p.images)
        v.imported = fg::kInvalidResourceHandle;
    p.prepared = p.active = p.exportPlanned = false;
    return Result<void>::Ok();
}
auto IrradianceBakeGpuVolume::Poll() -> Result<void> {
    auto& p = *impl_;
    if (p.gpu.GetDevice().IsDeviceLost())
        return Result<void>::Err(ErrorCode::DeviceLost, "Irradiance GPU volume device lost",
                                 ErrorSubsystem::Rendering);
    p.ReleaseCompletedCopySource();
    if (p.exportSubmission &&
        p.gpu.GetDevice().IsGpuProgressRetired(p.exportSubmission->progress)) {
        if (!p.cancelled && p.exportBytes.empty())
            p.exportBytes.resize(p.byteCount);
        auto read = p.gpu.FinishReadback(
            p.ticket, p.readback, *p.exportSubmission,
            p.cancelled ? std::span<std::byte>{}
                        : std::span{p.exportBytes}.subspan(p.exportOffset, p.exportChunkSize));
        if (!p.readback.IsValid())
            p.exportSubmission.reset();
        DUCT_TRY(std::move(read));
        if (!p.cancelled) {
            p.exportOffset += p.exportChunkSize;
            if (p.exportOffset == p.byteCount) {
                for (std::size_t region = 0; region < p.metadata.size(); ++region) {
                    auto desc = p.metadata[region];
                    const auto energy = resource::MakeIrradianceAtlasLayout(
                        static_cast<std::uint32_t>(desc.grid.ProbeCount()));
                    const auto geometry = resource::MakeIrradianceGeometryLayout(desc.grid);
                    const std::array widths{energy.columns * 8, geometry.columns * 16,
                                            geometry.columns};
                    const std::array heights{energy.rows * 8, geometry.rows * 24, geometry.rows};
                    const std::array outputs{&desc.irradiance, &desc.geometry, &desc.probeData};
                    for (std::uint32_t i = 0; i < 3; ++i) {
                        const auto& v = p.images[i];
                        auto& output = *outputs[i];
                        const auto rowBytes = widths[i] * v.bytesPerPixel;
                        output.resize(std::uint64_t(rowBytes) * heights[i]);
                        for (std::uint32_t y = 0; y < heights[i]; ++y)
                            std::memcpy(
                                output.data() + std::uint64_t(y) * rowBytes,
                                p.exportBytes.data() + v.offset +
                                    std::uint64_t(p.view.layout.regions[region].rowOffsets[i] + y) *
                                        v.pitch,
                                rowBytes);
                    }
                    DUCT_TRY(resource::ValidateIrradianceVolume(desc));
                    p.exported.push_back(
                        std::make_shared<const resource::IrradianceVolumeContent>(std::move(desc)));
                }
                p.exportBytes = std::vector<std::byte>{};
            }
        }
    }
    return Result<void>::Ok();
}
auto IrradianceBakeGpuVolume::TakeExports() -> std::vector<resource::IrradianceVolumeData> {
    return std::exchange(impl_->exported, {});
}
auto IrradianceBakeGpuVolume::TakeExport() -> resource::IrradianceVolumeData {
    DUCT_ASSERT(impl_->exported.size() <= 1, "Use the complete set export for multiple volumes");
    if (impl_->exported.empty())
        return {};
    auto data = impl_->exported.front();
    impl_->exported.clear();
    return data;
}
void IrradianceBakeGpuVolume::Cancel() noexcept {
    impl_->cancelled = true;
}
void IrradianceBakeGpuVolume::NotifyUntrackableSubmission() noexcept {
    impl_->untrackable = true;
    Cancel();
}
auto IrradianceBakeGpuVolume::Shutdown() -> Result<void> {
    auto& p = *impl_;
    p.cancelled = true;
    auto& device = p.gpu.GetDevice();
    if (device.IsDeviceLost()) {
        if (p.ticket.IsValid())
            DUCT_TRY(p.gpu.AbortReadback(p.ticket));
        p.ticket = {};
        return Result<void>::Ok();
    }
    if (p.untrackable)
        device.WaitIdle();
    if (p.lastUse && !device.IsGpuProgressRetired(p.lastUse->progress))
        DUCT_TRY(device.WaitForFrameCompletion(p.lastFrame));
    DUCT_TRY(Poll());
    DUCT_TRY(FinishFrame({}, std::nullopt));
    auto proof = p.lastUse;
    if (!proof) {
        DUCT_TRY_ASSIGN(proof, device.IssueCompletedRetirementToken(
                                   GpuQueueClass::Graphics, "irradiance_gpu_volume_shutdown"));
    }
    const auto token = *proof;
    for (auto& v : p.images)
        if (v.texture.IsValid()) {
            DUCT_TRY(p.gpu.RetireTexture(v.texture, token));
            v.texture.Reset();
        }
    for (auto* v : {&p.storage, &p.readback})
        if (v->IsValid()) {
            DUCT_TRY(p.gpu.RetireBuffer(*v, token));
            v->Reset();
        }
    if (p.sampler.IsValid()) {
        DUCT_TRY(p.gpu.ReleaseSampler(p.sampler, token));
        p.sampler.Reset();
    }
    p.copySource.reset();
    p.geometrySource.reset();
    return Result<void>::Ok();
}
} // namespace duct::render_runtime
