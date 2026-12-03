#include "editor_asset_thumbnails.h"

#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/product/editor_texture_thumbnail.h"
#include "editor_product_ui_host.h"
#include "editor_thumbnail_preview.h"
#include "editor_thumbnail_render_pass.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <unordered_map>

namespace duct::editor {
namespace {
constexpr log::Category kLogCategory{"AssetThumbnails"};
// Fallback for a persistently incomplete preview, never a substitute for OutputContent.
constexpr std::uint32_t kIncompletePreviewFrameLimit = 120;
auto PreviewKey(core::AssetId asset, std::span<const ThumbnailDependency> dependencies)
    -> std::string {
    std::vector<core::ArtifactId> artifacts;
    for (const auto& dependency : dependencies)
        artifacts.push_back(dependency.artifact);
    return ForwardThumbnailKey(asset, artifacts);
}
auto Align(std::uint64_t value, std::uint64_t alignment) -> std::uint64_t {
    return (value + alignment - 1) / alignment * alignment;
}
} // namespace

struct AssetThumbnails::Impl {
    struct Entry {
        std::string key;
        std::filesystem::path source;
        std::filesystem::path cache;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        bool unavailable = false;
        core::AssetId asset{};
        bool texture = true;
        bool environment = false;
        std::vector<ThumbnailDependency> dependencies{};
    };
    struct Work {
        std::string id;
        std::string key;
        std::uint64_t epoch = 0;
        std::atomic_bool cancelled{false};
        std::optional<Result<TextureThumbnailLoad>> result;
    };
    struct Job {
        jobs::JobCounter counter;
        std::shared_ptr<Work> work;
        bool collected = false;
    };
    struct Upload {
        std::size_t cell;
        std::uint64_t offset;
    };
    struct PreviewItem {
        std::string id;
        std::string key;
        std::uint32_t incompleteFrames = 0;
        std::optional<std::size_t> cell{};
        bool recorded = false;
        bool finished = false;
    };
    render_runtime::Instance* runtime = nullptr;
    ThumbnailPreview preview;
    ThumbnailRenderPass renderPass;
    std::optional<PreviewItem> current;
    struct PreviewWork {
        std::string id;
        std::string key;
        std::uint64_t epoch = 0;
        std::atomic_bool cancelled{false};
        io::VFS files;
        resource::AssetRegistry assets;
        std::shared_ptr<const ProjectAssetSnapshot> project;
        std::optional<Result<PreparedThumbnail>> result;
    };
    std::shared_ptr<PreviewWork> previewWork;
    jobs::JobCounter previewCounter;
    rhi::Device* device = nullptr;
    jobs::JobSystem* jobs = nullptr;
    rhi::TextureHandle atlas;
    rhi::SamplerHandle sampler;
    ui_runtime::UiTextureHandle uiTexture;
    std::vector<rhi::BufferHandle> staging;
    std::uint32_t pitch = 0;
    std::uint64_t cellBytes = 0;
    std::shared_ptr<const ProjectAssetSnapshot> project;
    std::uint64_t epoch = 0;
    ThumbnailSlots slots;
    std::unordered_map<std::string, Entry> entries;
    std::vector<std::string> visible;
    std::array<Job, kThumbnailUploadsPerFrame> work{};
    std::vector<Upload> uploads;
    bool uploadsRecorded = false;

    void CancelJobs() {
        if (previewWork)
            previewWork->cancelled.store(true);
        for (auto& job : work)
            if (job.work)
                job.work->cancelled.store(true);
    }
};

AssetThumbnails::AssetThumbnails() : impl_(std::make_unique<Impl>()) {}
AssetThumbnails::~AssetThumbnails() = default;

auto AssetThumbnails::Initialize(rhi::Device& device, ProductUiHost& host, jobs::JobSystem& jobs,
                                 std::uint32_t frameSlots, const shader::Library& shaders,
                                 render_runtime::Instance& runtime) -> Result<void> {
    if (impl_->uiTexture.IsValid())
        return Result<void>::Ok();
    impl_->device = &device;
    impl_->jobs = &jobs;
    impl_->runtime = &runtime;
    auto initialize = [&]() -> Result<void> {
        const auto& limits = device.GetFeatureProfile().limits;
        impl_->pitch = static_cast<std::uint32_t>(
            Align(kThumbnailExtent * 4, limits.textureUploadRowPitchAlignment));
        impl_->cellBytes = Align(static_cast<std::uint64_t>(impl_->pitch) * kThumbnailExtent,
                                 limits.textureUploadOffsetAlignment);
        DUCT_TRY_ASSIGN(impl_->atlas,
                        device.CreateTexture({.width = kThumbnailAtlasExtent,
                                              .height = kThumbnailAtlasExtent,
                                              .format = rhi::Format::R8G8B8A8_SRGB,
                                              .usage = rhi::TextureUsage::Sampled |
                                                       rhi::TextureUsage::TransferDst |
                                                       rhi::TextureUsage::ColorAttachment,
                                              .debugName = "editor_thumbnail_atlas"}));
        // Setup-only initialization: the helper completes before staging destruction and leaves
        // a Sampled texture in ShaderRead on both backends. Frame uploads never call this helper.
        const auto initialPitch =
            Align(kThumbnailAtlasExtent * 4, limits.bufferCopyRowPitchAlignment);
        std::vector<std::byte> zeros(
            static_cast<std::size_t>(initialPitch * kThumbnailAtlasExtent));
        DUCT_TRY_ASSIGN(auto initialStaging,
                        device.CreateBuffer({.size = zeros.size(),
                                             .usage = rhi::BufferUsage::TransferSrc,
                                             .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                             .debugName = "editor_thumbnail_initialize"}));
        auto initialized = device.WriteBuffer(initialStaging, 0, zeros).AndThen([&] {
            return device.CopyBufferToTexture(
                initialStaging, impl_->atlas,
                {.bufferRowLength = static_cast<std::uint32_t>(initialPitch / 4),
                 .width = kThumbnailAtlasExtent,
                 .height = kThumbnailAtlasExtent});
        });
        device.DestroyBuffer(initialStaging);
        DUCT_TRY(initialized);
        DUCT_TRY_ASSIGN(impl_->sampler,
                        device.CreateSampler({.minFilter = rhi::FilterMode::Linear,
                                              .magFilter = rhi::FilterMode::Linear,
                                              .mipFilter = rhi::FilterMode::Nearest,
                                              .addressU = rhi::AddressMode::ClampToEdge,
                                              .addressV = rhi::AddressMode::ClampToEdge,
                                              .debugName = "editor_thumbnail_sampler"}));
        for (std::uint32_t i = 0; i < frameSlots; ++i) {
            DUCT_TRY_ASSIGN(auto buffer, device.CreateBuffer(
                                             {.size = impl_->cellBytes * kThumbnailUploadsPerFrame,
                                              .usage = rhi::BufferUsage::TransferSrc,
                                              .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                              .debugName = "editor_thumbnail_staging"}));
            impl_->staging.push_back(buffer);
        }
        DUCT_TRY(impl_->renderPass.Initialize(device, shaders, frameSlots));
        DUCT_TRY(RegisterUiTexture(host));
        return Result<void>::Ok();
    }();
    if (initialize.IsErr()) {
        auto error = std::move(initialize).TakeError();
        auto cleanup = ShutdownAfterDrain(host, device.IsDeviceLost());
        if (cleanup.IsErr())
            error = std::move(error).WithRelated(std::move(cleanup).TakeError());
        return Result<void>::Err(std::move(error));
    }
    return Result<void>::Ok();
}

auto AssetThumbnails::RegisterUiTexture(ProductUiHost& host) -> Result<void> {
    if (!impl_->atlas.IsValid())
        return Result<void>::Ok();
    impl_->uiTexture = {};
    DUCT_TRY_ASSIGN(impl_->uiTexture, host.RegisterTexture(ui_runtime::TextureRole::ThumbnailCache,
                                                           impl_->atlas, impl_->sampler));
    return Result<void>::Ok();
}

auto AssetThumbnails::Prepare(const std::shared_ptr<const ProjectAssetSnapshot>& project)
    -> Result<void> {
    if (impl_->project == project)
        return Result<void>::Ok();
    impl_->CancelJobs();
    if (!impl_->project || !project || impl_->project->projectId != project->projectId ||
        impl_->project->sessionEpoch != project->sessionEpoch) {
        impl_->CancelJobs();
        ++impl_->epoch;
        impl_->slots.Reset(impl_->epoch);
        impl_->entries.clear();
        impl_->preview.Clear();
        impl_->current.reset();
    }
    std::unordered_map<std::string, Impl::Entry> entries;
    if (project) {
        for (const auto& asset : project->catalog.assets) {
            if (!asset.assetId || !asset.artifact ||
                asset.presence != asset_database::AssetSourcePresence::Present ||
                asset.artifactState != asset_database::AssetArtifactState::Recorded ||
                (asset.artifact->typeName !=
                     resource::Traits<resource::TextureResource>::GetTypeName() &&
                 asset.artifact->kind != duct::resource::asset_kind_ids::kMesh &&
                 asset.artifact->kind != duct::resource::asset_kind_ids::kMaterial &&
                 asset.artifact->kind != duct::resource::asset_kind_ids::kEnvironmentMap))
                continue;
            const auto& artifact = *asset.artifact;
            const auto id = "asset:" + core::FormatGuid(*asset.assetId);
            const bool environment = artifact.kind == resource::asset_kind_ids::kEnvironmentMap;
            const bool texture =
                environment ||
                artifact.typeName == resource::Traits<resource::TextureResource>::GetTypeName();
            std::vector<ThumbnailDependency> dependencies{{*asset.assetId, artifact.artifactId}};
            if (!texture) {
                if (const auto previous = impl_->entries.find(id);
                    previous != impl_->entries.end()) {
                    dependencies = previous->second.dependencies;
                    for (auto& dependency : dependencies) {
                        const auto found =
                            std::ranges::find_if(project->catalog.assets, [&](const auto& value) {
                                return value.assetId == dependency.asset;
                            });
                        dependency.artifact =
                            found != project->catalog.assets.end() && found->artifact
                                ? found->artifact->artifactId
                                : core::ArtifactId{};
                    }
                }
            }
            const auto key = texture
                                 ? TextureThumbnailKey(*asset.assetId, artifact.sourceContentHash,
                                                       artifact.artifactId)
                                 : PreviewKey(*asset.assetId, dependencies);
            DUCT_TRY_ASSIGN(auto outputPath, io::PathFromUtf8(artifact.latestOutputPath));
            auto entry = Impl::Entry{key, project->catalog.projectRoot / outputPath,
                                     project->catalog.projectRoot / ".duct/thumbnails" /
                                         core::FormatGuid(*asset.assetId) / (key + ".ducttex")};
            entry.asset = *asset.assetId;
            entry.texture = texture;
            entry.environment = environment;
            entry.dependencies = std::move(dependencies);
            if (!texture)
                entry.width = entry.height = kThumbnailExtent;
            if (auto previous = impl_->entries.find(id);
                previous != impl_->entries.end() && previous->second.key == key) {
                entry.width = previous->second.width;
                entry.height = previous->second.height;
            }
            entries.emplace(id, std::move(entry));
        }
    }
    for (const auto& [id, old] : impl_->entries) {
        const auto next = entries.find(id);
        if (next == entries.end() || next->second.key != old.key)
            impl_->slots.Remove(old.key);
    }
    impl_->entries = std::move(entries);
    impl_->project = project;
    for (auto& job : impl_->work)
        if (job.work) {
            const auto entry = impl_->entries.find(job.work->id);
            if (entry == impl_->entries.end() || entry->second.key != job.work->key)
                job.work->cancelled.store(true);
        }
    return Result<void>::Ok();
}

auto AssetThumbnails::Lookup(std::string_view browserId) const -> asset_browser::Thumbnail {
    const auto entry = impl_->entries.find(std::string(browserId));
    if (entry == impl_->entries.end() || entry->second.unavailable)
        return {};
    const auto cell = impl_->slots.Find(entry->second.key);
    if (!cell)
        return {.state = asset_browser::ThumbnailState::Pending};
    const auto x = static_cast<float>(*cell % 16 * kThumbnailExtent);
    const auto y = static_cast<float>(*cell / 16 * kThumbnailExtent);
    const auto& value = entry->second;
    return {.texture = impl_->uiTexture,
            .uv = {(x + 0.5F) / kThumbnailAtlasExtent, (y + 0.5F) / kThumbnailAtlasExtent,
                   (x + float(value.width) - 0.5F) / kThumbnailAtlasExtent,
                   (y + float(value.height) - 0.5F) / kThumbnailAtlasExtent},
            .aspectRatio = float(value.width) / float(value.height),
            .state = asset_browser::ThumbnailState::Ready};
}

auto AssetThumbnails::ObserveVisible(std::span<const std::string> browserIds) -> Result<void> {
    impl_->visible.assign(browserIds.begin(), browserIds.end());
    if (impl_->previewWork &&
        std::ranges::find(browserIds, impl_->previewWork->id) == browserIds.end())
        impl_->previewWork->cancelled.store(true);
    std::vector<std::string> keys;
    for (const auto& id : browserIds) {
        if (auto entry = impl_->entries.find(id); entry != impl_->entries.end())
            keys.push_back(entry->second.key);
    }
    impl_->slots.SetVisible(keys);
    for (auto& job : impl_->work) {
        if (!job.work || job.collected || !impl_->jobs->IsComplete(job.counter))
            continue;
        auto waited = impl_->jobs->Wait(job.counter);
        if (waited.IsErr()) {
            const auto entry = impl_->entries.find(job.work->id);
            if (entry != impl_->entries.end())
                entry->second.unavailable = true;
            job = {};
            return waited;
        }
        job.collected = true;
        auto& work = *job.work;
        if (work.cancelled.load() || work.epoch != impl_->epoch ||
            std::find(browserIds.begin(), browserIds.end(), work.id) == browserIds.end()) {
            job = {};
            continue;
        }
        if (work.result->IsErr()) {
            impl_->entries.at(work.id).unavailable = true;
            log::WriteErrorAt(
                log::Level::Warn, kLogCategory, __FILE__, __LINE__,
                Error{work.result->GetError()}.WithContext("Thumbnail unavailable for " + work.id));
            job = {};
        } else {
            DUCT_LOG_INFO(kLogCategory, "Thumbnail %s: %s",
                          work.result->Unwrap().cacheHit ? "disk cache hit" : "generated",
                          work.id.c_str());
        }
    }
    for (const auto& id : browserIds) {
        const auto entry = impl_->entries.find(id);
        if (entry == impl_->entries.end() || entry->second.unavailable || !entry->second.texture ||
            impl_->slots.Find(entry->second.key))
            continue;
        if (std::any_of(impl_->work.begin(), impl_->work.end(), [&](const auto& job) {
                return job.work && job.work->key == entry->second.key &&
                       !job.work->cancelled.load();
            }))
            continue;
        const auto free = std::find_if(impl_->work.begin(), impl_->work.end(),
                                       [](const auto& job) { return !job.work; });
        if (free == impl_->work.end())
            break;
        auto work = std::make_shared<Impl::Work>();
        work->id = id;
        work->key = entry->second.key;
        work->epoch = impl_->epoch;
        const auto source = entry->second.source;
        const auto cache = entry->second.cache;
        const bool environment = entry->second.environment;
        DUCT_TRY_ASSIGN(
            auto counter,
            impl_->jobs->Submit({.body = [work, source, cache, environment](jobs::JobContext&) {
                work->result.emplace(
                    LoadTextureThumbnail(source, cache, work->cancelled, environment));
            }}));
        *free = {counter, std::move(work), false};
    }
    return Result<void>::Ok();
}

auto AssetThumbnails::PreparePreview(resource::Registry& resources, resource::AssetRegistry& assets,
                                     render::FrameKind kind, rhi::ClearColor clear)
    -> Result<std::optional<render_runtime::ViewRequest>> {
    if (impl_->current) {
        const auto entry = impl_->entries.find(impl_->current->id);
        if (impl_->current->finished || entry == impl_->entries.end() ||
            entry->second.key != impl_->current->key ||
            std::ranges::find(impl_->visible, impl_->current->id) == impl_->visible.end()) {
            impl_->preview.Clear();
            impl_->current.reset();
        }
    }
    if (impl_->previewWork && impl_->jobs->IsComplete(impl_->previewCounter)) {
        auto work = std::move(impl_->previewWork);
        DUCT_TRY(impl_->jobs->Wait(impl_->previewCounter));
        const auto found = impl_->entries.find(work->id);
        if (!work->cancelled.load() && work->epoch == impl_->epoch &&
            work->project == impl_->project && found != impl_->entries.end() &&
            found->second.key == work->key &&
            std::ranges::find(impl_->visible, work->id) != impl_->visible.end()) {
            auto& entry = found->second;
            auto loaded = std::move(*work->result);
            if (loaded.IsOk()) {
                auto content = std::move(loaded).Unwrap();
                auto dependencies = std::move(content.dependencies);
                DUCT_TRY(impl_->preview.Initialize(*impl_->runtime));
                auto adopted = impl_->preview.Adopt(std::move(content), resources);
                if (adopted.IsOk()) {
                    entry.dependencies = std::move(dependencies);
                    const auto key = PreviewKey(entry.asset, entry.dependencies);
                    if (entry.key != key)
                        impl_->slots.Remove(entry.key);
                    entry.key = key;
                    impl_->current = Impl::PreviewItem{.id = work->id, .key = key};
                    std::vector<std::string> keys;
                    for (const auto& visible : impl_->visible)
                        if (const auto value = impl_->entries.find(visible);
                            value != impl_->entries.end())
                            keys.push_back(value->second.key);
                    impl_->slots.SetVisible(keys);
                } else {
                    entry.unavailable = true;
                    log::WriteErrorAt(log::Level::Warn, kLogCategory, __FILE__, __LINE__,
                                      Error{adopted.GetError()}.WithContext(
                                          "Thumbnail adoption unavailable for " + work->id));
                }
            } else {
                entry.unavailable = true;
                log::WriteErrorAt(log::Level::Warn, kLogCategory, __FILE__, __LINE__,
                                  Error{loaded.GetError()}.WithContext(
                                      "Thumbnail preview unavailable for " + work->id));
            }
        }
    }
    if (!impl_->current && !impl_->previewWork && impl_->project) {
        for (const auto& id : impl_->visible) {
            const auto found = impl_->entries.find(id);
            if (found == impl_->entries.end())
                continue;
            const auto& entry = found->second;
            if (entry.texture || entry.unavailable || impl_->slots.Find(entry.key))
                continue;
            auto work = std::make_shared<Impl::PreviewWork>();
            work->id = id;
            work->key = entry.key;
            work->epoch = impl_->epoch;
            work->project = impl_->project;
            work->files = resources.GetVFS().Clone();
            work->assets = assets;
            const auto asset = entry.asset;
            DUCT_TRY_ASSIGN(impl_->previewCounter,
                            impl_->jobs->Submit({.body = [work, asset](jobs::JobContext&) {
                                // Move on this thread to establish the worker's independent
                                // ownership.
                                io::VFS files(std::move(work->files));
                                resource::Registry local(files);
                                work->result.emplace(PrepareThumbnail(asset, work->project->catalog,
                                                                      local, work->assets,
                                                                      work->cancelled));
                            }}));
            impl_->previewWork = std::move(work);
            break;
        }
    }
    if (!impl_->current)
        return Result<std::optional<render_runtime::ViewRequest>>::Ok(std::nullopt);
    return Result<std::optional<render_runtime::ViewRequest>>::Ok(
        impl_->preview.Request(kind, clear));
}

auto AssetThumbnails::BuildFrameGraph(frame_graph::Builder& builder,
                                      rhi::FrameResourceContext frame)
    -> Result<frame_graph::ResourceHandle> {
    impl_->uploads.clear();
    impl_->uploadsRecorded = false;
    for (auto& job : impl_->work) {
        if (!job.work || !job.collected)
            continue;
        auto& work = *job.work;
        if (work.cancelled.load() || work.epoch != impl_->epoch ||
            std::find(impl_->visible.begin(), impl_->visible.end(), work.id) ==
                impl_->visible.end()) {
            job = {};
            continue;
        }
        const auto cell = impl_->slots.Reserve(work.key, work.epoch);
        if (!cell)
            continue;
        const auto& texture = work.result->Unwrap().texture;
        auto& entry = impl_->entries.at(work.id);
        entry.width = texture.GetWidth();
        entry.height = texture.GetHeight();
        std::vector<std::byte> bytes(static_cast<std::size_t>(impl_->cellBytes));
        constexpr std::size_t kPixelBytes = 4;
        const auto rowBytes = entry.width * kPixelBytes;
        const auto pixels = texture.GetData();
        for (std::uint32_t y = 0; y < entry.height; ++y) {
            auto* row = bytes.data() + y * impl_->pitch;
            std::memcpy(row, pixels.data() + y * rowBytes, rowBytes);
            // Extend the edge so linear sampling cannot pull in a neighboring atlas cell.
            for (auto x = entry.width; x < kThumbnailExtent; ++x) {
                std::memcpy(row + x * kPixelBytes, row + rowBytes - kPixelBytes, kPixelBytes);
            }
        }
        const auto* lastRow = bytes.data() + (entry.height - 1) * impl_->pitch;
        for (auto y = entry.height; y < kThumbnailExtent; ++y) {
            std::memcpy(bytes.data() + y * impl_->pitch, lastRow, kThumbnailExtent * kPixelBytes);
        }
        const auto offset = impl_->uploads.size() * impl_->cellBytes;
        auto write = impl_->device->WriteBuffer(impl_->staging.at(frame.frameSlot), offset, bytes);
        if (write.IsErr()) {
            impl_->slots.Discard(*cell);
            return Result<frame_graph::ResourceHandle>::Err(std::move(write).TakeError());
        }
        impl_->uploads.push_back({*cell, offset});
        job = {};
    }
    const auto atlas = builder.ImportTexture(
        "editor.thumbnail_atlas", impl_->atlas,
        {.width = kThumbnailAtlasExtent,
         .height = kThumbnailAtlasExtent,
         .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst |
                  rhi::TextureUsage::ColorAttachment,
         .format = rhi::Format::R8G8B8A8_SRGB,
         .initialState = rhi::ResourceState::ShaderRead,
         .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
         .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
         .outputKind = frame_graph::FrameOutputKind::Offscreen,
         .outputPolicy = frame_graph::FrameOutputPolicy::SameFrame});
    if (!impl_->uploads.empty()) {
        const auto buffer = builder.ImportBuffer(
            "editor.thumbnail_staging", impl_->staging.at(frame.frameSlot),
            {.sizeBytes = impl_->cellBytes * kThumbnailUploadsPerFrame,
             .usage = rhi::BufferUsage::TransferSrc,
             .memoryUsage = rhi::MemoryUsage::CpuToGpu,
             .initialState = rhi::ResourceState::CopySrc,
             .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
             .lifetime = frame_graph::FrameResourceLifetime::ImportedCurrentFrame,
             .frameSerial = frame.frameSerial,
             .frameSlot = frame.frameSlot});
        DUCT_TRY(builder.BeginPass(
            "editor_thumbnail_upload", frame_graph::PassType::Copy,
            [this, atlas, buffer](frame_graph::ExecuteContext& context) -> Result<void> {
                DUCT_TRY_ASSIGN(auto texture, context.ResolveTexture(
                                                  atlas, frame_graph::FrameAccessIntent::Write));
                DUCT_TRY_ASSIGN(auto source, context.ResolveBuffer(
                                                 buffer, frame_graph::FrameAccessIntent::Read));
                for (const auto& upload : impl_->uploads) {
                    DUCT_TRY(context.commandList.CopyBufferToTexture(
                        source, upload.offset, impl_->pitch, texture,
                        {.destinationOffsetX =
                             static_cast<std::uint32_t>(upload.cell % 16) * kThumbnailExtent,
                         .destinationOffsetY =
                             static_cast<std::uint32_t>(upload.cell / 16) * kThumbnailExtent,
                         .width = kThumbnailExtent,
                         .height = kThumbnailExtent}));
                }
                impl_->uploadsRecorded = true;
                return Result<void>::Ok();
            },
            {.owner = profiler::Owner::Editor, .displayName = "Thumbnail upload"}));
        DUCT_TRY(builder.Read(buffer, rhi::ResourceState::CopySrc,
                              frame_graph::FrameAccessStage::Transfer,
                              frame_graph::FrameQueueIntent::Graphics));
        DUCT_TRY(builder.Write(atlas, rhi::ResourceState::CopyDst,
                               frame_graph::FrameAccessStage::Transfer,
                               frame_graph::FrameQueueIntent::Graphics));
    }
    if (impl_->current && !impl_->current->finished) {
        auto& current = *impl_->current;
        current.recorded = false;
        DUCT_TRY_ASSIGN(auto report,
                        impl_->runtime->GetOutputContent(ThumbnailPreview::OutputId()));
        if (report && report->completeness == render::OutputCompleteness::Complete) {
            const auto output =
                impl_->runtime->GetPublishedDisplayColor(ThumbnailPreview::OutputId());
            const auto persistent =
                impl_->runtime->GetPersistentOutput(ThumbnailPreview::OutputId());
            if (!output || !persistent)
                return Result<frame_graph::ResourceHandle>::Err(
                    ErrorCode::InvalidState, "Complete thumbnail output has no display binding",
                    ErrorSubsystem::Editor);
            current.cell = impl_->slots.Reserve(current.key, impl_->epoch);
            if (current.cell)
                DUCT_TRY(impl_->renderPass.Build(builder, output->texture.resource,
                                                 persistent->texture, atlas, frame, *current.cell,
                                                 current.recorded, kThumbnailAtlasExtent));
        } else if (report && report->completeness == render::OutputCompleteness::Failed) {
            impl_->entries.at(current.id).unavailable = true;
            current.finished = true;
            if (report->failure)
                log::WriteErrorAt(log::Level::Warn, kLogCategory, __FILE__, __LINE__,
                                  Error{*report->failure}.WithContext(
                                      "Thumbnail preview failed for " + current.id));
            else
                DUCT_LOG_WARN(kLogCategory, "Thumbnail preview failed: %s", current.id.c_str());
        } else if (++current.incompleteFrames >= kIncompletePreviewFrameLimit) {
            impl_->entries.at(current.id).unavailable = true;
            current.finished = true;
            DUCT_LOG_WARN(kLogCategory, "Thumbnail preview remained incomplete for %u frames: %s",
                          kIncompletePreviewFrameLimit, current.id.c_str());
        }
    }
    return Result<frame_graph::ResourceHandle>::Ok(atlas);
}

void AssetThumbnails::ConfirmSubmission() {
    for (const auto& upload : impl_->uploads) {
        if (impl_->uploadsRecorded)
            impl_->slots.Confirm(upload.cell);
        else
            impl_->slots.Discard(upload.cell);
    }
    impl_->uploadsRecorded = false;
    impl_->uploads.clear();
    if (impl_->current && impl_->current->cell) {
        if (impl_->current->recorded) {
            impl_->slots.Confirm(*impl_->current->cell);
            impl_->current->finished = true;
        } else
            impl_->slots.Discard(*impl_->current->cell);
        impl_->current->cell.reset();
    }
}
void AssetThumbnails::AbortFrame() {
    for (const auto& upload : impl_->uploads)
        impl_->slots.Discard(upload.cell);
    impl_->uploads.clear();
    impl_->uploadsRecorded = false;
    if (impl_->current && impl_->current->cell) {
        impl_->slots.Discard(*impl_->current->cell);
        impl_->current->cell.reset();
        impl_->current->recorded = false;
    }
}
auto AssetThumbnails::ShutdownAfterDrain(ProductUiHost& host, bool deviceLost) -> Result<void> {
    impl_->CancelJobs();
    if (impl_->previewWork) {
        DUCT_TRY(impl_->jobs->Wait(impl_->previewCounter));
        impl_->previewWork.reset();
    }
    if (impl_->runtime)
        DUCT_TRY(impl_->preview.Shutdown(*impl_->runtime));
    impl_->renderPass.ShutdownAfterDrain(deviceLost);
    impl_->CancelJobs();
    for (auto& job : impl_->work)
        if (job.work) {
            if (!job.collected)
                DUCT_TRY(impl_->jobs->Wait(job.counter));
            job = {};
        }
    if (impl_->uiTexture.IsValid() && !deviceLost)
        DUCT_TRY(host.RequestUnregisterTexture(impl_->uiTexture));
    if (impl_->device && !deviceLost) {
        for (auto buffer : impl_->staging)
            impl_->device->DestroyBuffer(buffer);
        if (impl_->sampler.IsValid())
            impl_->device->DestroySampler(impl_->sampler);
        if (impl_->atlas.IsValid())
            impl_->device->DestroyTexture(impl_->atlas);
    }
    impl_ = std::make_unique<Impl>();
    return Result<void>::Ok();
}

} // namespace duct::editor
