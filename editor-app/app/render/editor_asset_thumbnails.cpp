#include "editor_asset_thumbnails.h"

#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/product/editor_texture_thumbnail.h"
#include "editor_product_ui_host.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/log/log.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <unordered_map>

namespace duct::editor {
namespace {
constexpr log::Category kLogCategory{"AssetThumbnails"};
auto Align(std::uint64_t value, std::uint64_t alignment) -> std::uint64_t {
    return (value + alignment - 1) / alignment * alignment;
}
struct CpuTimeScope {
    std::uint64_t& total;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    ~CpuTimeScope() {
        total += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                std::chrono::steady_clock::now() - start)
                                                .count());
    }
};
} // namespace

struct AssetThumbnails::Impl {
    struct Entry {
        std::string key;
        std::filesystem::path source;
        std::filesystem::path cache;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        bool unavailable = false;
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
    std::uint64_t cpuNs = 0;
    std::uint64_t frames = 0;
    std::chrono::steady_clock::time_point lastReport = std::chrono::steady_clock::now();

    void CancelJobs() {
        for (auto& job : work)
            if (job.work)
                job.work->cancelled.store(true);
    }
};

AssetThumbnails::AssetThumbnails() : impl_(std::make_unique<Impl>()) {}
AssetThumbnails::~AssetThumbnails() = default;

auto AssetThumbnails::Initialize(rhi::Device& device, ProductUiHost& host, jobs::JobSystem& jobs,
                                 std::uint32_t frameSlots) -> Result<void> {
    if (impl_->uiTexture.IsValid())
        return Result<void>::Ok();
    impl_->device = &device;
    impl_->jobs = &jobs;
    auto initialize = [&]() -> Result<void> {
        const auto& limits = device.GetFeatureProfile().limits;
        impl_->pitch = static_cast<std::uint32_t>(
            Align(kThumbnailExtent * 4, limits.textureUploadRowPitchAlignment));
        impl_->cellBytes = Align(static_cast<std::uint64_t>(impl_->pitch) * kThumbnailExtent,
                                 limits.textureUploadOffsetAlignment);
        DUCT_TRY_ASSIGN(impl_->atlas,
                        device.CreateTexture(
                            {.width = kThumbnailAtlasExtent,
                             .height = kThumbnailAtlasExtent,
                             .format = rhi::Format::R8G8B8A8_SRGB,
                             .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst,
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
    const CpuTimeScope measured{impl_->cpuNs};
    if (impl_->project == project)
        return Result<void>::Ok();
    if (!impl_->project || !project || impl_->project->projectId != project->projectId ||
        impl_->project->sessionEpoch != project->sessionEpoch) {
        impl_->CancelJobs();
        ++impl_->epoch;
        impl_->slots.Reset(impl_->epoch);
        impl_->entries.clear();
    }
    std::unordered_map<std::string, Impl::Entry> entries;
    if (project) {
        for (const auto& asset : project->catalog.assets) {
            if (!asset.assetId || !asset.artifact ||
                asset.presence != asset_database::AssetSourcePresence::Present ||
                asset.artifactState != asset_database::AssetArtifactState::Recorded ||
                asset.artifact->format != "ducttex.v1")
                continue;
            const auto& artifact = *asset.artifact;
            const auto id = "asset:" + core::FormatGuid(*asset.assetId);
            const auto key = TextureThumbnailKey(*asset.assetId, artifact.sourceContentHash,
                                                 artifact.artifactId);
            DUCT_TRY_ASSIGN(auto outputPath, io::PathFromUtf8(artifact.latestOutputPath));
            auto entry = Impl::Entry{key, project->catalog.projectRoot / outputPath,
                                     project->catalog.projectRoot / ".duct/thumbnails" /
                                         core::FormatGuid(*asset.assetId) / (key + ".ducttex")};
            if (auto previous = impl_->entries.find(id);
                previous != impl_->entries.end() && previous->second.key == key) {
                entry.width = previous->second.width;
                entry.height = previous->second.height;
                entry.unavailable = previous->second.unavailable;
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
    const CpuTimeScope measured{impl_->cpuNs};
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
    const CpuTimeScope measured{impl_->cpuNs};
    impl_->visible.assign(browserIds.begin(), browserIds.end());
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
            DUCT_LOG_WARN(kLogCategory, "Thumbnail unavailable: %s",
                          std::string(work.result->GetError().Message()).c_str());
            job = {};
        } else {
            DUCT_LOG_INFO(kLogCategory, "Thumbnail %s: %s",
                          work.result->Unwrap().cacheHit ? "disk cache hit" : "generated",
                          work.id.c_str());
        }
    }
    for (const auto& id : browserIds) {
        const auto entry = impl_->entries.find(id);
        if (entry == impl_->entries.end() || entry->second.unavailable ||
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
        DUCT_TRY_ASSIGN(
            auto counter, impl_->jobs->Submit({.body = [work, source, cache](jobs::JobContext&) {
                work->result.emplace(LoadTextureThumbnail(source, cache, work->cancelled));
            }}));
        *free = {counter, std::move(work), false};
    }
    return Result<void>::Ok();
}

auto AssetThumbnails::BuildFrameGraph(frame_graph::Builder& builder,
                                      rhi::FrameResourceContext frame)
    -> Result<frame_graph::ResourceHandle> {
    const CpuTimeScope measured{impl_->cpuNs};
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
        for (std::uint32_t y = 0; y < kThumbnailExtent; ++y) {
            for (std::uint32_t x = 0; x < kThumbnailExtent; ++x) {
                const auto pixel =
                    (static_cast<std::size_t>(std::min(y, entry.height - 1)) * entry.width +
                     std::min(x, entry.width - 1)) *
                    4;
                std::memcpy(bytes.data() + y * impl_->pitch + x * 4,
                            texture.GetData().data() + pixel, 4);
            }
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
         .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst,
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
                const CpuTimeScope measured{impl_->cpuNs};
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
            }));
        DUCT_TRY(builder.Read(buffer, rhi::ResourceState::CopySrc,
                              frame_graph::FrameAccessStage::Transfer,
                              frame_graph::FrameQueueIntent::Graphics));
        DUCT_TRY(builder.Write(atlas, rhi::ResourceState::CopyDst,
                               frame_graph::FrameAccessStage::Transfer,
                               frame_graph::FrameQueueIntent::Graphics));
    }
    return Result<frame_graph::ResourceHandle>::Ok(atlas);
}

void AssetThumbnails::ConfirmSubmission() {
    ++impl_->frames;
    if (std::chrono::steady_clock::now() - impl_->lastReport >= std::chrono::seconds(1)) {
        DUCT_LOG_INFO(kLogCategory, "Thumbnail CPU mean %.3f us/frame (%llu frames)",
                      double(impl_->cpuNs) / double(impl_->frames) / 1000.0,
                      static_cast<unsigned long long>(impl_->frames));
        impl_->cpuNs = 0;
        impl_->frames = 0;
        impl_->lastReport = std::chrono::steady_clock::now();
    }

    for (const auto& upload : impl_->uploads) {
        if (impl_->uploadsRecorded)
            impl_->slots.Confirm(upload.cell);
        else
            impl_->slots.Discard(upload.cell);
    }
    impl_->uploadsRecorded = false;
    impl_->uploads.clear();
}
void AssetThumbnails::AbortFrame() {
    for (const auto& upload : impl_->uploads)
        impl_->slots.Discard(upload.cell);
    impl_->uploads.clear();
    impl_->uploadsRecorded = false;
}
auto AssetThumbnails::ShutdownAfterDrain(ProductUiHost& host, bool deviceLost) -> Result<void> {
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
