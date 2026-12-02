#include "engine/rendering/render_residency/render_residency_manager.h"

#include "engine/core/error/error_code.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/vfs.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_assets/environment/irradiance_volume_layout.h"
#include "engine/rendering/render_assets/material/standard_pbr_material.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "tests/shared/irradiance_volume_fixture.h"
#include "tests/shared/rendering/mock_rhi_device.h"
#include "tests/shared/temp_dir.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <gtest/gtest.h>
#include <memory>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using duct::ErrorCode;
using duct::gpu_runtime::MaterialRowHandle;
using duct::render_residency::EnvironmentPolicy;
using duct::render_residency::Manager;
using duct::render_residency::State;
using duct::render_residency::UploadTransaction;
using duct::render_residency::UploadTransactionState;
using duct::resource::EnvironmentResource;
using duct::resource::Handle;
using duct::resource::MaterialResource;
using duct::resource::MeshResource;
using duct::resource::StaticMeshVertex;
using duct::resource::TextureResource;
using duct::rhi::GpuMemoryBudgetSnapshot;
using duct::rhi::GpuMemoryHeapBudget;
using duct::rhi::GpuMemoryPressureLevel;
using duct::tests::rendering::MockDevice;

constexpr std::size_t kMaterialResidentBytesPerEntry = 272;

[[nodiscard]] auto MakeTriangleMesh() -> MeshResource {
    return MeshResource(
        std::vector<StaticMeshVertex>{
            {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        },
        std::vector<std::uint32_t>{0, 1, 2},
        std::vector<MeshResource::SubMesh>{{.indexOffset = 0, .indexCount = 3, .materialSlot = 7}});
}

[[nodiscard]] auto
MakeTexture(std::uint32_t width, std::uint32_t height,
            duct::resource::TextureFormat format = duct::resource::TextureFormat::R8G8B8A8_UNorm)
    -> TextureResource {
    const std::size_t bytesPerPixel =
        format == duct::resource::TextureFormat::R16G16B16A16_SFloat ? 8U : 4U;
    std::vector<std::byte> pixels(static_cast<std::size_t>(width) * height * bytesPerPixel,
                                  std::byte{0x7f});
    return TextureResource(width, height, format, std::move(pixels));
}

[[nodiscard]] auto MipChainTexelCount(std::uint32_t size, std::uint32_t mipLevels) -> std::size_t {
    std::size_t total = 0;
    for (std::uint32_t mip = 0; mip < mipLevels; ++mip) {
        const std::uint32_t extent = std::max(1U, size >> mip);
        total += static_cast<std::size_t>(extent) * extent;
    }
    return total;
}

[[nodiscard]] auto CubeBytes(std::uint32_t size, std::uint32_t mipLevels, std::byte fill)
    -> std::vector<std::byte> {
    return std::vector<std::byte>(6U * MipChainTexelCount(size, mipLevels) * 8U, fill);
}

[[nodiscard]] auto MakeEnvironment() -> EnvironmentResource {
    duct::resource::EnvironmentResourceDesc desc;
    desc.envCubemapSize = 2;
    desc.envCubemapMipLevels = 2;
    desc.irradianceSize = 1;
    desc.prefilterSize = 2;
    desc.prefilterMipLevels = 2;
    desc.maxPrefilterLod = 1.0F;
    desc.envCubemapPixels = CubeBytes(2, 2, std::byte{0x11});
    desc.irradiancePixels = CubeBytes(1, 1, std::byte{0x22});
    desc.prefilterPixels = CubeBytes(2, 2, std::byte{0x33});
    auto result = duct::resource::CreateEnvironmentResource(std::move(desc));
    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
    return std::move(result).Unwrap();
}

struct ResidencyHarness {
    MockDevice device;
    std::unique_ptr<duct::gpu_runtime::Runtime> gpuRuntime;
    std::unique_ptr<Manager> manager;
    std::uint64_t samplerInspectionSerial = 0;
    GpuMemoryBudgetSnapshot budgetSample{
        .heaps = {{.domain = duct::rhi::GpuMemoryDomain::DeviceLocal,
                   .budgetBytes = 2ULL << 30,
                   .budgetSupported = true}}};

    explicit ResidencyHarness(
        std::uint64_t stagingCapacity = duct::gpu_runtime::CreateDesc{}.stagingRingCapacityBytes,
        duct::resource::MaterialTextureReader* reader = nullptr) {
        device.SetPrimaryPresentationTarget(64, 64, duct::rhi::Format::R8G8B8A8_UNorm);
        device.EnableIndexedMaterials();
        duct::gpu_runtime::CreateDesc desc{.device = &device,
                                           .stagingRingCapacityBytes = stagingCapacity};
        if (reader)
            desc.budgetProvider = [this] { return budgetSample; };
        auto runtimeResult = duct::gpu_runtime::Runtime::Create(desc);
        EXPECT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
        gpuRuntime =
            std::make_unique<duct::gpu_runtime::Runtime>(std::move(runtimeResult).Unwrap());
        auto environmentLayout = Manager::CreateEnvironmentBindGroupLayout(device);
        manager =
            std::make_unique<Manager>(device, *gpuRuntime, environmentLayout.Unwrap(), reader);
    }

    void EstablishCompletedFrame() {
        const duct::rhi::GpuProgressValue progress{device.GetLastSubmittedGpuProgress().value + 1};
        device.MarkSubmittedGpuProgressForTest(progress);
        device.MarkCompletedGpuProgressForTest(progress);
    }

    auto MaterialSampler(const duct::render_residency::MaterialRecord& record, std::size_t slot)
        -> duct::rhi::SamplerHandle {
        auto lease = gpuRuntime->PrepareIndexedVersion(
            {.frameSlot = 0,
             .framesInFlight = device.GetFeatureProfile().limits.indexedTableVersions,
             .frameSerial = ++samplerInspectionSerial});
        if (!lease.IsOk()) {
            ADD_FAILURE() << lease.GetError().Message();
            return {};
        }
        const auto& writes = device.GetBindGroupWrites(lease.Unwrap().Group());
        const auto selected = std::ranges::find_if(writes, [&](const auto& write) {
            return write.type == duct::rhi::BindingType::Sampler &&
                   write.arrayElement == record.indexedSamplers[slot].index;
        });
        EXPECT_NE(selected, writes.end());
        const auto sampler =
            selected == writes.end() ? duct::rhi::SamplerHandle{} : selected->sampler.sampler;
        gpuRuntime->CancelIndexedVersion(std::move(lease).Unwrap());
        return sampler;
    }
};

auto MakeLightmap(const std::shared_ptr<std::vector<std::byte>>& pixels)
    -> duct::resource::LightmapResource {
    using namespace duct::resource;
    return LightmapResource{LightmapResourceDesc{
        .pageWidth = 16,
        .pageHeight = 4,
        .pageCount = 2,
        .surfaces =
            {{.entity = {1, 1}, .mesh = {1, 2}, .artifact = {1, 3}, .uvScaleBias = {1, 1, 0, 0}}},
        .planes = LightmapPlaneSource::FromView(*pixels, pixels)}};
}

TEST(RenderResidencyLightmap, DistinctRowBandsCommitOnceAndKeepTheirSourceUntilResident) {
    using namespace duct;
    ResidencyHarness h;
    auto pixels = std::make_shared<std::vector<std::byte>>(2048);
    constexpr std::size_t bandBytes = 256;
    for (std::size_t i = 0; i < pixels->size(); ++i)
        (*pixels)[i] = std::byte{static_cast<unsigned char>(1 + i / bandBytes)};
    auto lightmap = MakeLightmap(pixels);
    const auto refs = pixels.use_count();
    const Handle<resource::LightmapResource> handle{1, 1};
    auto abortFirst = h.manager->BeginUploadTransaction();
    ASSERT_TRUE(abortFirst.IsOk());
    auto abortedNew =
        h.manager->AdvanceLightmapUpload(handle, lightmap, &abortFirst.Unwrap(), bandBytes);
    ASSERT_TRUE(abortedNew.IsOk());
    EXPECT_EQ(abortedNew.Unwrap(), nullptr);
    ASSERT_TRUE(h.manager->AbortUploadTransaction(abortFirst.Unwrap()).IsOk());
    EXPECT_EQ(h.manager->GetLightmap(handle), nullptr);
    EXPECT_EQ(pixels.use_count(), refs);

    for (std::size_t step = 0; step < 8; ++step) {
        SCOPED_TRACE(step);
        auto started = h.manager->BeginUploadTransaction();
        ASSERT_TRUE(started.IsOk());
        auto transaction = std::move(started).Unwrap();
        const auto advance = [&] {
            return h.manager->AdvanceLightmapUpload(handle, lightmap, &transaction, bandBytes);
        };
        const auto next = advance(), duplicate = advance();
        ASSERT_TRUE(next.IsOk()) << next.GetError().Message();
        ASSERT_TRUE(duplicate.IsOk()) << duplicate.GetError().Message();
        EXPECT_EQ(next.Unwrap(), duplicate.Unwrap());
        EXPECT_EQ(next.Unwrap() != nullptr, step == 7);
        const auto* record = h.manager->GetLightmap(handle);
        ASSERT_NE(record, nullptr);
        EXPECT_EQ(record->state, State::Uploading);
        EXPECT_EQ(h.manager->Metrics().current.textureCount, 0U);
        EXPECT_EQ(h.manager->Metrics().current.textureBytes, 0U);
        EXPECT_EQ(pixels.use_count(), refs + 1);

        if (step == 1) {
            ASSERT_TRUE(h.manager->AbortUploadTransaction(transaction).IsOk());
            EXPECT_EQ(h.manager->GetLightmap(handle), record);
            started = h.manager->BeginUploadTransaction();
            ASSERT_TRUE(started.IsOk());
            transaction = std::move(started).Unwrap();
            const auto resumed = advance();
            ASSERT_TRUE(resumed.IsOk()) << resumed.GetError().Message();
        }
        const auto before = h.gpuRuntime->CaptureUploadSubmissionDiagnostics();
        const auto committed = h.manager->SubmitUploadTransaction(transaction);
        ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
        EXPECT_EQ(committed.Unwrap().uploadedBytes, bandBytes + (step == 7 ? 32U : 0U));
        const auto after = h.gpuRuntime->CaptureUploadSubmissionDiagnostics();
        EXPECT_EQ(after.blockingSubmissionCount - before.blockingSubmissionCount, 1U);
    }
    const auto* ready = h.manager->GetLightmap(handle);
    ASSERT_NE(ready, nullptr);
    EXPECT_EQ(ready->state, State::Resident);
    EXPECT_EQ(pixels.use_count(), refs);
    EXPECT_EQ(h.manager->Metrics().current.textureCount, 1U);
    EXPECT_EQ(h.manager->Metrics().current.textureBytes, ready->bytes);
    EXPECT_TRUE(std::ranges::equal(h.device.GetTextureStorage(ready->atlas), *pixels));
}

TEST(RenderResidencyLightmap, FailedSubmissionDiscardsPartiallyUploadedAtlas) {
    using namespace duct;
    ResidencyHarness h;
    auto pixels = std::make_shared<std::vector<std::byte>>(2048);
    auto lightmap = MakeLightmap(pixels);
    const auto refs = pixels.use_count();
    const Handle<resource::LightmapResource> handle{1, 1};
    const auto partial = h.manager->AdvanceLightmapUpload(handle, lightmap, nullptr, 1);
    ASSERT_TRUE(partial.IsOk()) << partial.GetError().Message();
    EXPECT_EQ(partial.Unwrap(), nullptr);
    const auto* record = h.manager->GetLightmap(handle);
    ASSERT_NE(record, nullptr);
    const auto image = record->atlas;
    const auto rects = record->rectangles;
    auto started = h.manager->BeginUploadTransaction();
    ASSERT_TRUE(started.IsOk());
    ASSERT_TRUE(h.manager->AdvanceLightmapUpload(handle, lightmap, &started.Unwrap(), 128).IsOk());
    h.device.SetFailNextCopyBatch(true);
    const auto failed = h.manager->SubmitUploadTransaction(started.Unwrap());
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(h.manager->GetLightmap(handle), nullptr);
    EXPECT_EQ(pixels.use_count(), refs);
    h.gpuRuntime->CollectRetired();
    EXPECT_TRUE(h.device.GetTextureDestroyed(image.index));
    EXPECT_TRUE(h.device.GetBufferDestroyed(rects.index));
    const auto retry = h.manager->AdvanceLightmapUpload(handle, lightmap);
    ASSERT_TRUE(retry.IsOk()) << retry.GetError().Message();
    ASSERT_NE(retry.Unwrap(), nullptr);
    EXPECT_NE(retry.Unwrap()->atlas, image);
}

TEST(RenderResidencyLightmap, FrameBudgetCommitsRowsAndRectanglesOnlyOnSubmission) {
    using namespace duct;
    ResidencyHarness h;
    auto pixels = std::make_shared<std::vector<std::byte>>(2048);
    auto lightmap = MakeLightmap(pixels);
    const Handle<resource::LightmapResource> handle{1, 1};
    const auto layout =
        h.gpuRuntime
            ->ValidateTextureUploadLayout(
                {.format = rhi::Format::R16G16B16A16_SFloat, .width = 16, .height = 1})
            .Unwrap();
    const auto budget = 2 * layout.copyRowPitch;
    constexpr unsigned kImageSteps = 8;
    for (unsigned step = 0; step <= kImageSteps; ++step) {
        SCOPED_TRACE(step);
        const bool rectangles = step == kImageSteps;
        for (unsigned attempt = 0; attempt < (step == 1 || rectangles ? 2U : 1U); ++attempt) {
            auto upload = h.manager->BeginUploadTransaction().Unwrap();
            const auto next =
                h.manager->AdvanceLightmapUpload(handle, lightmap, &upload, budget, true);
            ASSERT_TRUE(next.IsOk()) << next.GetError().Message();
            EXPECT_EQ(next.Unwrap() != nullptr, rectangles);
            const auto* record = h.manager->GetLightmap(handle);
            ASSERT_NE(record, nullptr);
            EXPECT_EQ(record->state, State::Uploading);
            // Two views request the same mounted handle in one transaction. Both see the
            // same completion decision; the frame plan below must still contain just one copy.
            const auto repeated =
                h.manager->AdvanceLightmapUpload(handle, lightmap, &upload, budget, true);
            ASSERT_TRUE(repeated.IsOk());
            EXPECT_EQ(repeated.Unwrap(), next.Unwrap());
            const auto measure = h.manager->MeasureUploadTransaction(upload);
            ASSERT_TRUE(measure.IsOk()) << measure.GetError().Message();
            EXPECT_EQ(measure.Unwrap(), rectangles ? 32U : budget);
            auto prepared = h.manager->PrepareFrameUploadTransaction(upload, false);
            ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
            ASSERT_TRUE(h.manager->SealFrameUploadTransaction(upload, prepared.Unwrap()).IsOk());
            ASSERT_EQ(upload.FramePlan().Copies().size(), 1U);
            if (rectangles) {
                const auto* copy =
                    std::get_if<rhi::BlockingBufferCopy>(&upload.FramePlan().Copies().front());
                ASSERT_NE(copy, nullptr);
                EXPECT_EQ(copy->dst, record->rectangles);
                EXPECT_EQ(copy->size, 32U);
            } else {
                const auto* copy = std::get_if<rhi::BlockingBufferToTextureCopy>(
                    &upload.FramePlan().Copies().front());
                ASSERT_NE(copy, nullptr);
                EXPECT_EQ(copy->dst, record->atlas);
                EXPECT_EQ(copy->region.subresource.arrayLayer, step / 2);
                EXPECT_EQ(copy->region.offsetY, step % 2 * 2);
                EXPECT_EQ(copy->region.height, 2U);
            }
            tests::rendering::MockCommandList commands;
            ASSERT_TRUE(h.gpuRuntime->EncodeFrameUploads(upload.FramePlan(), commands).IsOk());
            if ((step == 1 || rectangles) && attempt == 0) {
                ASSERT_TRUE(h.manager->AbortUploadTransaction(upload).IsOk());
                EXPECT_EQ(h.manager->GetLightmap(handle), record);
                EXPECT_EQ(record->state, State::Uploading);
                continue;
            }
            const auto serial = step + 1;
            const rhi::GpuProgressValue progress{serial};
            h.device.MarkSubmittedGpuProgressForTest(progress);
            ASSERT_TRUE(h.manager
                            ->SubmitFrameUploadTransaction(
                                upload, h.device.GraphicsRetirementToken(progress, serial))
                            .IsOk());
            h.device.MarkCompletedGpuProgressForTest(progress);
            h.gpuRuntime->CollectRetired();
        }
    }
    EXPECT_EQ(h.manager->GetLightmap(handle)->state, State::Resident);
    const auto diag = h.gpuRuntime->CaptureUploadSubmissionDiagnostics();
    EXPECT_EQ(diag.blockingSubmissionCount, 0U);
    EXPECT_EQ(diag.blockingWaitNanoseconds, 0U);
}

TEST(MaterialMipDemand, UsesPerSubmeshUvSetAndConservativeProjection) {
    using namespace duct;
    using namespace duct::render_residency;
    std::vector<StaticMeshVertex> vertices(4);
    vertices[0].position = {0, 0, 0};
    vertices[1].position = {2, 0, 0};
    vertices[2].position = {0, 1, 0};
    vertices[1].texCoord0 = {1, 0};
    vertices[2].texCoord0 = {0, 1};
    vertices[1].texCoord1 = {.25F, 0};
    vertices[2].texCoord1 = {0, .25F};
    vertices[3].position = {0, 2, 0}; // zero-area face is ignored even with degenerate UVs
    const MeshResource mesh(vertices, {0, 1, 2, 0, 2, 3, 0, 1, 3},
                            std::vector<MeshResource::SubMesh>{{0, 6, 0}, {6, 3, 1}});
    ASSERT_EQ(mesh.UvDensity(0, 0), 2);
    ASSERT_EQ(mesh.UvDensity(0, 1), 8);
    EXPECT_FALSE(mesh.UvDensity(1, 1));
    EXPECT_EQ(EstimateMaterialMip({100, 1}, 1, mesh.UvDensity(1, 1), {}, 1024, 1024), -1);

    const auto perspective = math::float4x4::TryPerspective(1.F, 1.F, .1F, 100.F).Unwrap();
    const MaterialTextureView view{perspective, {800, 800}, TextureDemandClass::MainView};
    const auto centred = ProjectMaterialBounds(view, {{-.2F, -.2F, -5}, {.2F, .2F, -4}});
    const auto offAxis = ProjectMaterialBounds(view, {{2, -.2F, -5}, {2.4F, .2F, -4}});
    EXPECT_GT(offAxis.pixelsPerMetre, centred.pixelsPerMetre);
    const auto near = ProjectMaterialBounds(view, {{-.2F, -.2F, -.2F}, {.2F, .2F, -.05F}});
    EXPECT_EQ(EstimateMaterialMip(near, 1, 2, {}, 1024, 1024), -1);
    const auto ortho = math::float4x4::Ortho(-4, 4, -4, 4, .1F, 100.F);
    const MaterialTextureView orthoView{ortho, {800, 800}, TextureDemandClass::MainView};
    EXPECT_DOUBLE_EQ(
        ProjectMaterialBounds(orthoView, {{-.2F, -.2F, -5}, {.2F, .2F, -4}}).pixelsPerMetre,
        ProjectMaterialBounds(orthoView, {{-.2F, -.2F, -20}, {.2F, .2F, -19}}).pixelsPerMetre);

    resource::TextureSampling tiled;
    tiled.transform.scale = {4, 4};
    const auto base = EstimateMaterialMip(centred, 1, 2, {}, 1024, 1024);
    EXPECT_DOUBLE_EQ(EstimateMaterialMip(centred, 1, 2, {}, 1024, 512), base - 1);
    EXPECT_DOUBLE_EQ(EstimateMaterialMip(centred, 1, 2, {}, 512, 1024), base - 1);
    EXPECT_EQ(EstimateMaterialMip(centred, 1, 2, {}, 512, 0), -1);
    EXPECT_NEAR(EstimateMaterialMip(centred, 1, 2, tiled, 1024, 1024) - base, 2, 1e-10);
    EXPECT_NEAR(EstimateMaterialMip(centred, 2, 2, {}, 1024, 1024) - base, -1, 1e-10);
    tiled.sampler.minFilter = resource::TextureMinFilter::Linear;
    EXPECT_EQ(EstimateMaterialMip(centred, 1, 2, tiled, 1024, 1024), -1);
}

TEST(MaterialMipDemand, MergesVisibleViewsAndRequiresConsecutiveHysteresis) {
    using namespace duct::render_residency;
    MaterialMipDemand vote;
    vote.Merge(TextureDemandClass::MainView, 4, .8);
    vote.Merge(TextureDemandClass::None, -1, 1);
    vote.Merge(TextureDemandClass::MainView, 1.9, .3);
    vote.Merge(TextureDemandClass::MaterialPreview, 3, .1);
    EXPECT_DOUBLE_EQ(vote.mip, 1.9);
    EXPECT_EQ(vote.priority, TextureDemandClass::MainView);

    MaterialMipHistory history;
    history.Observe({TextureDemandClass::MainView, 3.8}, 4);
    EXPECT_EQ(history.finer, 0U);
    for (unsigned frame = 1; frame <= 3; ++frame) {
        history.Observe(vote, 4);
        EXPECT_EQ(history.Target(vote, 4, 4), frame == 3 ? 1U : 4U);
    }
    history = {}; // camera change retains the selected image but resets the observation window
    EXPECT_EQ(history.Target(vote, 4, 4), 4U);
    const MaterialMipDemand borderline{TextureDemandClass::MainView, 2.49};
    history.Observe(borderline, 1);
    EXPECT_EQ(history.coarser, 0U);
    const MaterialMipDemand far{TextureDemandClass::MainView, 2.51};
    for (unsigned frame = 1; frame <= 60; ++frame) {
        history.Observe(far, 1);
        EXPECT_EQ(history.Target(far, 1, 4), frame == 60 ? 2U : 1U);
    }
    EXPECT_EQ(history.Target({}, 1, 4), 4U);
}

TEST(RenderResidencyManager, FileTailUsesSourceMipNumbersAndReplaysAnAbortedBand) {
    using namespace duct;
    using namespace duct::resource;
    class MemoryReader final : public MaterialTextureReader {
      public:
        std::istringstream input;
        TextureFileLayout layout;
        std::vector<MaterialTextureBand> requests;
        std::vector<std::byte> data;
        bool closed = false;
        bool failNextBand = false;

        auto TryOpen(Handle<MaterialTextureSource>, std::filesystem::path)
            -> Result<std::optional<FileId>> override {
            return Result<std::optional<FileId>>::Ok(1);
        }
        auto PollLayout(FileId) -> Result<const TextureFileLayout*> override {
            return Result<const TextureFileLayout*>::Ok(&layout);
        }
        auto TryRead(FileId, MaterialTextureBand band) -> Result<bool> override {
            requests.push_back(band);
            data.resize(layout.levels.at(band.mip).tightRowBytes * band.rowCount);
            return ReadTextureMipRows(input, layout, band.mip, band.firstRow, band.rowCount, data)
                .Map([] { return true; });
        }
        auto PollBand(FileId) -> Result<std::span<const std::byte>> override {
            if (std::exchange(failNextBand, false))
                return Result<std::span<const std::byte>>::Err(ErrorCode::InvalidData,
                                                               "Material source band was truncated",
                                                               ErrorSubsystem::Resource);
            return Result<std::span<const std::byte>>::Ok(data);
        }
        void ReleaseBand(FileId) noexcept override { data.clear(); }
        void Close(FileId) noexcept override {
            // A closed file no longer owns its completed band.
            data.clear();
            closed = true;
        }
        void Stop() noexcept override {}
    } reader;
    const TextureResource image(256, 256, TextureFormat::R8G8B8A8_UNorm,
                                std::vector<std::byte>(4 * MipChainTexelCount(256, 3)), 3);
    auto file = WriteTextureToBytes(image).Unwrap();
    reader.input.str(std::string(reinterpret_cast<const char*>(file.data()), file.size()));
    reader.layout = ReadTextureFileLayout(reader.input, file.size()).Unwrap();
    auto scratch = tests::TempDir::Create("material_mip_residency");
    ASSERT_TRUE(scratch.IsOk());
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scratch.Unwrap().Path() / "map.ducttex", file).IsOk());
    io::VFS vfs;
    ASSERT_TRUE(vfs.Mount({"/streaming", scratch.Unwrap().Path()}).IsOk());
    Registry resources(vfs);
    AssetRegistry assets;
    constexpr core::AssetId asset{1, 2};
    ASSERT_TRUE(assets
                    .RegisterAsset(asset, "/streaming/map.ducttex",
                                   Traits<TextureResource>::GetTypeHash(), {3, 4})
                    .IsOk());
    const auto leased = AcquireMaterialTexture(resources, assets, asset);
    ASSERT_TRUE(leased.IsOk());
    const auto handle = std::get<Handle<MaterialTextureSource>>(leased.Unwrap());
    const auto& source = resources.Get(handle).Unwrap().get();
    ResidencyHarness h(32 * 1024, &reader);
    constexpr auto budget = 16U * 1024;
    bool aborted = false;
    bool submitted = false;
    std::uint64_t serial = 0;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> offsets;
    const render_residency::TextureRecord* complete = nullptr;
    for (unsigned round = 0; round < 20 && !complete; ++round) {
        auto upload = h.manager->BeginUploadTransaction(budget).Unwrap();
        const auto current = h.manager->PrepareFrameTexture(
            handle, source, {.colorSpace = MaterialColorSpace::SRGB}, upload);
        ASSERT_TRUE(current.IsOk()) << current.GetError().Message();
        complete = current.Unwrap();
        if (complete) {
            EXPECT_EQ(complete->streamingMipRange.residentMipCount, 0U);
            EXPECT_EQ(complete->streamingMipRange.requestedBaseMip, 1U);
        }
        auto prepared = h.manager->PrepareFrameUploadTransaction(upload, false);
        ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
        ASSERT_TRUE(h.manager->SealFrameUploadTransaction(upload, prepared.Unwrap()).IsOk());
        const auto copies = upload.FramePlan().Copies();
        if (!copies.empty()) {
            const auto& copy = std::get<rhi::BlockingBufferToTextureCopy>(copies.front());
            EXPECT_EQ(h.manager->HasSubmittedUploadImage(copy.dst), submitted)
                << "Each subsequent band imports the image in ShaderRead, even after a mip ends";
            offsets.emplace_back(copy.region.subresource.mipLevel, copy.region.offsetY);
            tests::rendering::MockCommandList commands;
            ASSERT_TRUE(h.gpuRuntime->EncodeFrameUploads(upload.FramePlan(), commands).IsOk());
            if (!aborted) {
                aborted = true;
                ASSERT_TRUE(h.manager->AbortUploadTransaction(upload).IsOk());
                continue;
            }
        }
        const auto progress = rhi::GpuProgressValue{++serial};
        h.device.MarkSubmittedGpuProgressForTest(progress);
        ASSERT_TRUE(h.manager
                        ->SubmitFrameUploadTransaction(
                            upload, h.device.GraphicsRetirementToken(progress, serial))
                        .IsOk());
        submitted |= !copies.empty();
        h.device.MarkCompletedGpuProgressForTest(progress);
        h.gpuRuntime->CollectRetired();
    }
    ASSERT_NE(complete, nullptr);
    ASSERT_GE(offsets.size(), 2U);
    EXPECT_EQ(offsets[0], offsets[1]);
    EXPECT_EQ(offsets.front(), (std::pair{0U, 0U}));
    EXPECT_EQ(offsets.back().first, 1U);
    ASSERT_EQ(reader.requests.size(), 2U);
    EXPECT_EQ(reader.requests[0].mip, 1U);
    EXPECT_EQ(reader.requests[1].mip, 2U);
    EXPECT_TRUE(reader.closed);
    EXPECT_TRUE(reader.data.empty());
    EXPECT_EQ(complete->state, State::Resident);
    EXPECT_EQ(complete->sourceLayout->width, 256U);
    EXPECT_EQ(complete->width, 128U);
    EXPECT_EQ(complete->streamingMipRange.residentMipCount, 2U);
    EXPECT_FALSE(complete->mipReadiness[0].resident);
    EXPECT_TRUE(complete->mipReadiness[1].resident);
    EXPECT_EQ(h.gpuRuntime->CaptureUploadSubmissionDiagnostics().blockingSubmissionCount, 0U);

    using namespace render_residency;
    const auto tail = complete->texture;
    const auto logical = complete->handle;
    const auto table = h.gpuRuntime->EnsureIndexedMaterialTable(MaterialRowHandle::kStride,
                                                                MaterialRowHandle::kCapacity);
    ASSERT_TRUE(table.IsOk()) << FormatError(table.GetError());
    const auto materialHandle =
        resources.RegisterLoaded<MaterialResource>("/streaming/material", MaterialResource{});
    ASSERT_TRUE(materialHandle.IsOk());
    const auto& material = resources.Get(materialHandle.Unwrap()).Unwrap().get();
    const auto fallback = [&](MaterialTextureSlot slot, const char* name) {
        namespace pbr = render_assets::material;
        auto image = pbr::MakeStandardPBRFallbackTexture(slot).Unwrap();
        return h.manager->CreateExplicitTextureEntry(
            image, name, {.colorSpace = pbr::ExpectedStandardPBRTextureColorSpace(slot).Unwrap()});
    };
    const auto normal = fallback(MaterialTextureSlot::Normal, "streaming test normal");
    const auto data = fallback(MaterialTextureSlot::MetallicRoughness, "streaming test data");
    ASSERT_TRUE(normal.IsOk());
    ASSERT_TRUE(data.IsOk());
    const auto binding = [&] {
        return h.manager->GetOrUploadMaterial(materialHandle.Unwrap(), material, *complete,
                                              normal.Unwrap().get(), data.Unwrap().get(), *complete,
                                              data.Unwrap().get());
    };
    const auto originalMaterial = binding();
    ASSERT_TRUE(originalMaterial.IsOk()) << FormatError(originalMaterial.GetError());
    const auto row = originalMaterial.Unwrap().get().indexedRow;
    const auto samplers = originalMaterial.Unwrap().get().indexedSamplers;
    const auto version = [&](std::uint32_t bank) {
        return h.gpuRuntime->PrepareIndexedVersion(
            {.frameSlot = bank, .framesInFlight = 2, .frameSerial = ++serial});
    };
    auto oldVersion = version(0);
    ASSERT_TRUE(oldVersion.IsOk()) << FormatError(oldVersion.GetError());
    const auto slotFor = [&](rhi::BindGroupHandle group, rhi::TextureHandle image) {
        const auto& writes = h.device.GetBindGroupWrites(group);
        const auto found = std::ranges::find_if(writes, [&](const auto& write) {
            return write.type == rhi::BindingType::SampledTexture &&
                   write.sampledTexture.texture == image;
        });
        EXPECT_NE(found, writes.end());
        return found == writes.end() ? ~0U : found->arrayElement;
    };
    const auto textureSlot = slotFor(oldVersion.Unwrap().Group(), tail);
    ASSERT_NE(textureSlot, ~0U);
    const auto beforeStreaming = h.gpuRuntime->CaptureUploadSubmissionDiagnostics();
    const auto tick = [&](std::optional<double> visibleMip, bool shouldAbort,
                          bool completeSubmission = true) {
        ASSERT_TRUE(
            h.manager->ApplyMemoryPressure(h.gpuRuntime->GetLocalVramBudget(), ++serial).IsOk());
        ASSERT_TRUE(h.manager->PublishMaterialMips(resources, assets).IsOk());
        auto transaction =
            h.manager
                ->BeginUploadTransaction(
                    (std::min)(std::uint64_t{budget}, h.gpuRuntime->AvailableFrameUploadBytes()))
                .Unwrap();
        if (visibleMip)
            h.manager->OfferMaterialMip(*complete, TextureDemandClass::MainView, *visibleMip, 1);
        auto advancement = h.manager->AdvanceMaterialMips(transaction, resources, assets);
        ASSERT_TRUE(advancement.IsOk()) << FormatError(advancement.GetError());
        auto prepared = h.manager->PrepareFrameUploadTransaction(transaction, false);
        ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
        ASSERT_TRUE(h.manager->SealFrameUploadTransaction(transaction, prepared.Unwrap()).IsOk());
        if (!transaction.FramePlan().Copies().empty()) {
            tests::rendering::MockCommandList commands;
            ASSERT_TRUE(h.gpuRuntime->EncodeFrameUploads(transaction.FramePlan(), commands).IsOk());
        }
        if (shouldAbort) {
            const auto copies = transaction.MipCopies();
            ASSERT_EQ(copies.size(), 2U);
            EXPECT_EQ(copies.front().source, tail);
            EXPECT_EQ(copies.front().region.sourceSubresource.mipLevel, 0U);
            EXPECT_EQ(copies.front().region.destinationSubresource.mipLevel, 1U);
            ASSERT_TRUE(h.manager->AbortUploadTransaction(transaction).IsOk());
            return;
        }
        const rhi::GpuProgressValue progress{serial};
        h.device.MarkSubmittedGpuProgressForTest(progress);
        ASSERT_TRUE(h.manager
                        ->SubmitFrameUploadTransaction(
                            transaction, h.device.GraphicsRetirementToken(progress, serial))
                        .IsOk());
        if (completeSubmission) {
            h.device.MarkCompletedGpuProgressForTest(progress);
            h.gpuRuntime->CollectRetired();
        }
    };
    for (unsigned observation = 0; observation < 3; ++observation) {
        ASSERT_NO_FATAL_FAILURE(tick(-1, false));
        ASSERT_EQ(complete->texture, tail);
        EXPECT_EQ(complete->streamingMipRange.requestedBaseMip, 1U);
    }
    ASSERT_NO_FATAL_FAILURE(tick(-1, true));
    EXPECT_EQ(complete->texture, tail);
    EXPECT_FALSE(complete->mipReadiness[0].resident);
    {
        // A native submission from other frame work owns the entire ring. The ready source
        // band remains borrowed and must replay at its original row after that token retires.
        constexpr auto ringBytes = 32U * 1024;
        const auto buffer =
            h.gpuRuntime->CreateBuffer({.size = ringBytes, .usage = rhi::BufferUsage::TransferDst})
                .Unwrap();
        const std::vector<std::byte> unrelated(ringBytes);
        auto batch = h.gpuRuntime->BeginUploadBatch("material mip ring contention").Unwrap();
        ASSERT_TRUE(h.gpuRuntime
                        ->QueueUpload(batch, gpu_runtime::BufferUploadRequest{.dst = buffer,
                                                                              .data = unrelated})
                        .IsOk());
        auto obstruction = h.gpuRuntime->PrepareFrameUploads(batch, ringBytes).Unwrap();
        ASSERT_EQ(obstruction.status, gpu_runtime::FrameUploadStatus::Complete);
        tests::rendering::MockCommandList commands;
        ASSERT_TRUE(h.gpuRuntime->EncodeFrameUploads(obstruction.plan, commands).IsOk());
        const rhi::GpuProgressValue pending{++serial};
        h.device.MarkSubmittedGpuProgressForTest(pending);
        ASSERT_TRUE(h.gpuRuntime
                        ->SubmitFrameUploads(std::move(obstruction.plan),
                                             h.device.GraphicsRetirementToken(pending, serial))
                        .IsOk());
        ASSERT_EQ(h.gpuRuntime->AvailableFrameUploadBytes(), 0U);
        const auto beforeBusy = h.gpuRuntime->CaptureUploadSubmissionDiagnostics().frameCopyBytes;
        ASSERT_NO_FATAL_FAILURE(tick(-1, false, false));
        EXPECT_EQ(h.gpuRuntime->CaptureUploadSubmissionDiagnostics().frameCopyBytes, beforeBusy);
        EXPECT_EQ(complete->texture, tail);
        EXPECT_FALSE(reader.data.empty());
        h.device.MarkCompletedGpuProgressForTest(rhi::GpuProgressValue{serial});
        h.gpuRuntime->CollectRetired();
        ASSERT_TRUE(
            gpu_runtime::RetireAfterCompletedWork(*h.gpuRuntime, buffer, "busy ring").IsOk());
    }
    for (unsigned frame = 0; frame < 40 && complete->texture == tail; ++frame)
        ASSERT_NO_FATAL_FAILURE(tick(-1, false));
    ASSERT_NE(complete->texture, tail);
    EXPECT_EQ(complete->handle, logical);
    EXPECT_EQ(complete->width, 256U);
    EXPECT_EQ(complete->streamingMipRange.residentBaseMip, 0U);
    ASSERT_EQ(reader.requests.size(), 3U);
    EXPECT_EQ(reader.requests.back().mip, 0U); // neither overlapping mip was reread
    const auto upgraded = complete->texture;
    const auto updatedMaterial = binding();
    ASSERT_TRUE(updatedMaterial.IsOk()) << FormatError(updatedMaterial.GetError());
    EXPECT_EQ(updatedMaterial.Unwrap().get().indexedRow, row);
    EXPECT_EQ(updatedMaterial.Unwrap().get().indexedSamplers, samplers);
    EXPECT_EQ(updatedMaterial.Unwrap().get().indexedImages[0], upgraded);
    auto newVersion = version(1);
    ASSERT_TRUE(newVersion.IsOk()) << FormatError(newVersion.GetError());
    EXPECT_EQ(slotFor(newVersion.Unwrap().Group(), upgraded), textureSlot);
    EXPECT_EQ(slotFor(oldVersion.Unwrap().Group(), tail), textureSlot);
    for (unsigned frame = 0; frame < 60; ++frame)
        ASSERT_NO_FATAL_FAILURE(tick(std::nullopt, false));
    EXPECT_EQ(complete->texture, upgraded);
    ASSERT_NO_FATAL_FAILURE(tick(std::nullopt, false));
    ASSERT_NO_FATAL_FAILURE(tick(std::nullopt, false));
    EXPECT_EQ(complete->texture, tail);
    EXPECT_EQ(complete->handle, logical);
    EXPECT_TRUE(h.device.GetTextureInfo(upgraded).IsOk()); // old descriptor version still pinned
    h.gpuRuntime->CancelIndexedVersion(std::move(newVersion).Unwrap());
    h.gpuRuntime->CancelIndexedVersion(std::move(oldVersion).Unwrap());
    h.gpuRuntime->CollectRetired();
    EXPECT_FALSE(h.device.GetTextureInfo(upgraded).IsOk());
    EXPECT_EQ(reader.requests.size(), 3U);
    EXPECT_EQ(h.gpuRuntime->CaptureUploadSubmissionDiagnostics().blockingSubmissionCount,
              beforeStreaming.blockingSubmissionCount);

    // A cut discards observations, without replacing the texture that is already visible.
    ASSERT_NO_FATAL_FAILURE(tick(-1, false));
    ASSERT_NO_FATAL_FAILURE(tick(-1, false));
    h.manager->ResetMaterialMipObservation();
    for (unsigned frame = 0; frame < 3; ++frame) {
        ASSERT_NO_FATAL_FAILURE(tick(-1, false));
        EXPECT_EQ(complete->streamingMipRange.requestedBaseMip, 1U);
    }
    ASSERT_NO_FATAL_FAILURE(tick(-1, false, false)); // overlap submitted; host band still pending
    EXPECT_EQ(complete->streamingMipRange.requestedBaseMip, 0U);
    EXPECT_EQ(complete->texture, tail);
    reader.failNextBand = true;
    ASSERT_NO_FATAL_FAILURE(tick(-1, false));
    EXPECT_FALSE(reader.failNextBand);
    EXPECT_EQ(complete->texture, tail);
    EXPECT_EQ(complete->streamingMipRange.requestedBaseMip, 1U);
    ASSERT_EQ(reader.requests.size(), 4U);

    // Replacing the artifact retires this generation, including any retained source band.
    ASSERT_TRUE(assets.Unregister(asset).IsOk());
    ASSERT_TRUE(assets
                    .RegisterAsset(asset, "/streaming/map.ducttex",
                                   Traits<TextureResource>::GetTypeHash(), {5, 6})
                    .IsOk());
    const auto replacement = AcquireMaterialTexture(resources, assets, asset);
    ASSERT_TRUE(replacement.IsOk());
    const auto newHandle = std::get<Handle<MaterialTextureSource>>(replacement.Unwrap());
    EXPECT_NE(newHandle, handle);
    ASSERT_NO_FATAL_FAILURE(tick(-1, false));
    EXPECT_EQ(complete->texture, tail);
    EXPECT_EQ(reader.requests.size(), 4U);
    ASSERT_TRUE(resources.Unload(handle).IsOk());
    ASSERT_TRUE(resources.Unload(newHandle).IsOk());
}

auto MakeMipBandReader() {
    using namespace duct;
    using namespace duct::resource;
    class GeneratedBands final : public MaterialTextureReader {
      public:
        TextureFileLayout layout{8192, 4096, TextureFormat::R8G8B8A8_UNorm, 14, 28, {}};
        std::array<std::vector<std::byte>, 3> bands;
        std::uint32_t sharpBands = 0;
        std::uint32_t closes = 0;
        std::uint32_t tailBase = 6;

        GeneratedBands() {
            for (std::uint32_t mip = 0; mip < layout.mipCount; ++mip) {
                const auto w = (std::max)(1U, layout.width >> mip);
                const auto h = (std::max)(1U, layout.height >> mip);
                const auto pitch = std::uint64_t{w} * 4;
                layout.levels.push_back({w, h, layout.fileBytes, pitch, h, pitch * h});
                layout.fileBytes += pitch * h;
            }
        }
        auto TryOpen(Handle<MaterialTextureSource>, std::filesystem::path path)
            -> Result<std::optional<FileId>> override {
            return Result<std::optional<FileId>>::Ok(
                static_cast<FileId>(path.string().front() - '0'));
        }
        auto PollLayout(FileId) -> Result<const TextureFileLayout*> override {
            return Result<const TextureFileLayout*>::Ok(&layout);
        }
        auto TryRead(FileId file, MaterialTextureBand band) -> Result<bool> override {
            EXPECT_LE(band.rowCount * layout.levels[band.mip].tightRowBytes, 2U << 20);
            sharpBands += band.mip < tailBase;
            bands.at(file - 1).resize(band.rowCount * layout.levels[band.mip].tightRowBytes);
            return Result<bool>::Ok(true);
        }
        auto PollBand(FileId file) -> Result<std::span<const std::byte>> override {
            return Result<std::span<const std::byte>>::Ok(bands.at(file - 1));
        }
        void ReleaseBand(FileId file) noexcept override { bands[file - 1].clear(); }
        void Close(FileId file) noexcept override {
            ++closes;
            ReleaseBand(file);
        }
        void Stop() noexcept override {}
    };
    return GeneratedBands{};
}

TEST(RenderResidencyManager, UnsubmittedMipCancellationKeepsItsOwnerUntilRetirementIsAccepted) {
    using namespace duct;
    using namespace duct::resource;
    using namespace render_residency;
    for (const bool completedBeforeCopy : {false, true}) {
        SCOPED_TRACE(completedBeforeCopy);
        auto reader = MakeMipBandReader();
        constexpr auto bytes = 8U << 20;
        ResidencyHarness h(2U * bytes, &reader);
        io::VFS vfs;
        Registry resources(vfs);
        AssetRegistry assets;
        constexpr core::AssetId asset{1, 1};
        constexpr core::ArtifactId artifact{5, 6};
        constexpr auto path = "/candidate/1";
        ASSERT_TRUE(
            assets.RegisterAsset(asset, path, Traits<TextureResource>::GetTypeHash(), artifact)
                .IsOk());
        const auto handle =
            resources
                .RegisterLoaded(path,
                                MaterialTextureSource(asset, artifact, std::filesystem::path("1")))
                .Unwrap();
        const auto& source = resources.Get(handle).Unwrap().get();
        const auto budget = h.gpuRuntime->GetLocalVramBudget();
        auto pressure = budget;
        pressure.pressure = rhi::GpuMemoryPressureLevel::Critical;
        const TextureRecord* record = nullptr;
        rhi::TextureHandle image;
        std::uint64_t frame = 0;
        while (!image.IsValid() && frame < 32) {
            ++frame;
            ASSERT_TRUE(h.manager->ApplyMemoryPressure(budget, frame).IsOk());
            ASSERT_TRUE(h.manager->PublishMaterialMips(resources, assets).IsOk());
            auto upload = h.manager->BeginUploadTransaction(bytes).Unwrap();
            record = h.manager->PrepareFrameTexture(handle, source, {}, upload).Unwrap();
            if (record)
                h.manager->OfferMaterialMip(*record, TextureDemandClass::MainView, 1, 1);
            ASSERT_TRUE(h.manager->AdvanceMaterialMips(upload, resources, assets).IsOk());
            auto prepared = h.manager->PrepareFrameUploadTransaction(upload, false).Unwrap();
            ASSERT_TRUE(h.manager->SealFrameUploadTransaction(upload, prepared).IsOk());
            if (!upload.MipCopies().empty()) {
                image = upload.MipCopies().front().destination;
                auto unsafe = h.manager->ApplyMemoryPressure(pressure, frame);
                ASSERT_TRUE(unsafe.IsErr());
                EXPECT_EQ(unsafe.GetError().Code(), ErrorCode::InvalidState);
                ASSERT_TRUE(h.manager->AbortUploadTransaction(upload).IsOk());
                break;
            }
            tests::rendering::MockCommandList commands;
            if (!upload.FramePlan().Copies().empty())
                ASSERT_TRUE(h.gpuRuntime->EncodeFrameUploads(upload.FramePlan(), commands).IsOk());
            h.device.MarkSubmittedGpuProgressForTest({frame});
            ASSERT_TRUE(h.manager
                            ->SubmitFrameUploadTransaction(
                                upload, h.device.GraphicsRetirementToken({frame}))
                            .IsOk());
            h.device.MarkCompletedGpuProgressForTest({frame});
            h.gpuRuntime->CollectRetired();
        }
        ASSERT_TRUE(image.IsValid());
        ASSERT_NE(record, nullptr);
        const auto wanted = record->streamingMipRange.requestedBaseMip;
        const auto resident = record->streamingMipRange.residentBaseMip;
        ASSERT_LT(wanted, resident);
        const auto closes = reader.closes;
        h.device.MarkCompletedGpuProgressForTest({});
        h.device.MarkSubmittedGpuProgressForTest({});
        h.device.SetFailNextCompletedToken(true);
        auto failed = h.manager->ApplyMemoryPressure(pressure, ++frame);
        ASSERT_TRUE(failed.IsErr());
        EXPECT_EQ(failed.GetError().Code(), ErrorCode::BackendFailure);
        EXPECT_EQ(reader.closes, closes);
        EXPECT_EQ(record->streamingMipRange.requestedBaseMip, wanted);
        EXPECT_TRUE(record->mipReadiness[wanted].requested);
        EXPECT_TRUE(h.device.GetTextureInfo(image).IsOk());

        // A submitted, unrelated copy. A completed Graphics point, if present, is already enough.
        h.device.MarkSubmittedGpuProgressForTest({1});
        h.device.MarkCompletedGpuProgressForTest({completedBeforeCopy ? 1U : 0U});
        h.device.MarkSubmittedCopyForTest(7);
        h.device.SetFailNextCompletedToken(true);
        const auto waits = h.device.GetWaitIdleCount();
        auto retry = h.manager->ApplyMemoryPressure(pressure, ++frame);
        ASSERT_TRUE(retry.IsOk()) << FormatError(retry.GetError());
        EXPECT_EQ(waits, h.device.GetWaitIdleCount());
        EXPECT_EQ(reader.closes, closes + 1);
        EXPECT_EQ(record->streamingMipRange.requestedBaseMip, resident);
        EXPECT_FALSE(record->mipReadiness[wanted].requested);
        EXPECT_EQ(h.device.GetTextureInfo(image).IsErr(), completedBeforeCopy);
        h.device.SetFailNextCompletedToken(false);
        h.device.MarkCompletedGpuProgressForTest({1});
        h.device.MarkCompletedCopyForTest(7);
        h.gpuRuntime->CollectRetired();
        EXPECT_TRUE(h.device.GetTextureInfo(image).IsErr());
    }
}

TEST(RenderResidencyManager, CandidateCapacityAndGpuCopyBudgetAreSharedAcrossTextures) {
    using namespace duct;
    using namespace duct::resource;
    using namespace render_residency;
    auto reader = MakeMipBandReader();
    constexpr auto budget = 8U << 20;
    ResidencyHarness h(2U * budget, &reader);
    io::VFS vfs;
    Registry resources(vfs);
    AssetRegistry assets;
    constexpr core::ArtifactId artifact{5, 6};
    std::array<Handle<MaterialTextureSource>, 3> handles;
    std::array<const TextureRecord*, 3> records{};
    for (std::uint32_t i = 0; i < handles.size(); ++i) {
        const auto name = std::to_string(i + 1);
        const auto path = "/candidate/" + name;
        const core::AssetId asset{1, i + 1};
        ASSERT_TRUE(
            assets.RegisterAsset(asset, path, Traits<TextureResource>::GetTypeHash(), artifact)
                .IsOk());
        handles[i] = resources
                         .RegisterLoaded(path, MaterialTextureSource(asset, artifact,
                                                                     std::filesystem::path(name)))
                         .Unwrap();
    }
    std::uint64_t serial = 0;
    std::uint64_t highestOverlap = 0;
    const auto tick = [&](std::size_t voters, double mip, bool retire = true) {
        ASSERT_TRUE(
            h.manager->ApplyMemoryPressure(h.gpuRuntime->GetLocalVramBudget(), ++serial).IsOk());
        ASSERT_TRUE(h.manager->PublishMaterialMips(resources, assets).IsOk());
        auto upload = h.manager->BeginUploadTransaction(budget).Unwrap();
        for (std::size_t i = 0; i < handles.size(); ++i) {
            const auto& source = resources.Get(handles[i]).Unwrap().get();
            auto prepared = h.manager->PrepareFrameTexture(handles[i], source, {}, upload);
            ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
            records[i] = prepared.Unwrap();
            if (i < voters && records[i])
                h.manager->OfferMaterialMip(*records[i], TextureDemandClass::MainView, mip,
                                            1. - .1 * i);
        }
        const auto advanced = h.manager->AdvanceMaterialMips(upload, resources, assets);
        ASSERT_TRUE(advanced.IsOk()) << FormatError(advanced.GetError());
        std::uint64_t overlap = 0;
        for (const auto& copy : upload.MipCopies())
            overlap += std::uint64_t{copy.region.width} * copy.region.height * 4;
        EXPECT_LE(overlap, budget);
        highestOverlap = (std::max)(highestOverlap, overlap);
        auto prepared = h.manager->PrepareFrameUploadTransaction(upload, false);
        ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
        ASSERT_TRUE(h.manager->SealFrameUploadTransaction(upload, prepared.Unwrap()).IsOk());
        const auto before = h.gpuRuntime->CaptureUploadSubmissionDiagnostics().frameCopyBytes;
        if (!upload.FramePlan().Copies().empty()) {
            tests::rendering::MockCommandList commands;
            ASSERT_TRUE(h.gpuRuntime->EncodeFrameUploads(upload.FramePlan(), commands).IsOk());
        }
        const rhi::GpuProgressValue progress{serial};
        h.device.MarkSubmittedGpuProgressForTest(progress);
        ASSERT_TRUE(h.manager
                        ->SubmitFrameUploadTransaction(
                            upload, h.device.GraphicsRetirementToken(progress, serial))
                        .IsOk());
        EXPECT_LE(h.gpuRuntime->CaptureUploadSubmissionDiagnostics().frameCopyBytes - before,
                  budget);
        if (retire) {
            h.device.MarkCompletedGpuProgressForTest(progress);
            h.gpuRuntime->CollectRetired();
        }
    };
    for (unsigned frame = 0; frame < 28 && !records.back(); ++frame)
        ASSERT_NO_FATAL_FAILURE(tick(0, 0));
    for (const auto* record : records) {
        ASSERT_NE(record, nullptr);
        ASSERT_EQ(record->streamingMipRange.residentBaseMip, reader.tailBase);
    }
    for (unsigned frame = 0; frame < 4; ++frame)
        ASSERT_NO_FATAL_FAILURE(tick(3, -1));
    for (unsigned i = 0; i < 2; ++i) {
        EXPECT_TRUE(records[i]->streamingMipRange.capacityLimited);
        EXPECT_EQ(records[i]->streamingMipRange.requestedBaseMip, 1U);
        EXPECT_EQ(records[i]->streamingMipRange.residentBaseMip, reader.tailBase);
    }
    EXPECT_EQ(records[2]->streamingMipRange.requestedBaseMip, reader.tailBase);
    for (unsigned frame = 0; frame < 120 && records[1]->streamingMipRange.residentBaseMip != 1;
         ++frame)
        ASSERT_NO_FATAL_FAILURE(tick(2, 1.15));
    ASSERT_EQ(records[0]->streamingMipRange.residentBaseMip, 1U);
    ASSERT_EQ(records[1]->streamingMipRange.residentBaseMip, 1U);
    ASSERT_EQ(records[2]->streamingMipRange.residentBaseMip, reader.tailBase);
    const auto sharpBands = reader.sharpBands;
    const auto host = h.gpuRuntime->CaptureUploadSubmissionDiagnostics().frameCopyBytes;
    for (unsigned frame = 0; frame < 70 && records[1]->streamingMipRange.residentBaseMip != 2;
         ++frame)
        ASSERT_NO_FATAL_FAILURE(tick(2, 2.55));
    EXPECT_EQ(records[0]->streamingMipRange.residentBaseMip, 2U);
    EXPECT_EQ(records[1]->streamingMipRange.residentBaseMip, 2U);
    EXPECT_EQ(reader.sharpBands, sharpBands);
    EXPECT_EQ(h.gpuRuntime->CaptureUploadSubmissionDiagnostics().frameCopyBytes, host);
    EXPECT_EQ(highestOverlap, budget);

    auto now = std::chrono::steady_clock::now();
    const auto sample = [&](std::uint64_t capacity, std::uint64_t usage) {
        h.budgetSample.heaps.clear();
        if (capacity)
            h.budgetSample.heaps.push_back(
                {.usageBytes = usage, .budgetBytes = capacity, .budgetSupported = true});
        now += std::chrono::seconds(2);
        h.gpuRuntime->RefreshMemoryBudgetIfDue(now);
    };
    const auto metrics = [&] { return h.manager->Metrics().materialStreaming; };
    constexpr auto mib = std::uint64_t{1} << 20;
    const auto physicalCount = h.device.GetTextureCreateCount();
    EXPECT_EQ(metrics().streamCount, 3U);
    EXPECT_EQ(metrics().partialCount, 2U);
    EXPECT_EQ(metrics().tailOnlyCount, 1U);
    const auto tailBytes =
        reader.layout.fileBytes - reader.layout.levels[reader.tailBase].fileOffset;
    EXPECT_EQ(metrics().pinnedTailBytes, 2 * tailBytes);

    sample(0, 0);
    for (unsigned f = 0; f < 4; ++f)
        ASSERT_NO_FATAL_FAILURE(tick(2, -1));
    EXPECT_EQ(metrics().waiting, render::MaterialStreamingWait::BudgetUnavailable);
    EXPECT_EQ(records[0]->streamingMipRange.residentBaseMip, 2U);
    EXPECT_EQ(h.device.GetTextureCreateCount(), physicalCount);

    // Leave a distinct submitted frontier unretired so a queued downgrade cannot count as
    // a native release. One active image is enough for this Warning revision.
    ASSERT_NO_FATAL_FAILURE(tick(2, 2.55, false));
    sample(128 * mib, 103 * mib);
    ASSERT_NO_FATAL_FAILURE(tick(2, -1, false));
    ASSERT_EQ(metrics().pressure, GpuMemoryPressureLevel::Warning);
    EXPECT_EQ(metrics().partialCount, 1U);
    EXPECT_EQ(metrics().confirmedReliefBytes, 0U);
    const auto scheduled = metrics().scheduledReliefBytes;
    ASSERT_GT(scheduled, 0U);
    for (unsigned f = 0; f < 4; ++f) {
        ASSERT_NO_FATAL_FAILURE(tick(2, -1, false));
        EXPECT_EQ(metrics().partialCount, 1U);
        EXPECT_EQ(metrics().scheduledReliefBytes, scheduled);
    }
    h.device.MarkCompletedGpuProgressForTest(rhi::GpuProgressValue{serial});
    ASSERT_NO_FATAL_FAILURE(tick(2, -1));
    EXPECT_EQ(metrics().scheduledReliefBytes, 0U);
    EXPECT_EQ(metrics().confirmedReliefBytes, scheduled);
    EXPECT_EQ(metrics().partialCount, 1U);

    const auto extra = resources.RegisterLoaded("/candidate/whole", MakeTexture(32, 32)).Unwrap();
    ASSERT_TRUE(
        h.manager->GetOrUploadTexture(extra, resources.Get(extra).Unwrap().get(), {}).IsOk());
    const auto oldWhole = h.manager->GetTexture(extra, {})->texture;
    serial += 350; // Whole-record eligibility; the mip path did not require this age.
    sample(128 * mib, 124 * mib);
    ASSERT_NO_FATAL_FAILURE(tick(2, -1));
    EXPECT_EQ(metrics().pressure, GpuMemoryPressureLevel::Critical);
    EXPECT_EQ(metrics().tailOnlyCount, 3U);
    EXPECT_EQ(metrics().pinnedTailBytes, 0U);
    EXPECT_EQ(metrics().activePayloadBytes, 3 * tailBytes);
    EXPECT_EQ(metrics().targetPayloadBytes, metrics().activePayloadBytes);
    EXPECT_EQ(h.device.GetTextureCreateCount(), physicalCount + 1);
    EXPECT_FALSE(h.device.GetTextureInfo(oldWhole).IsOk());
    EXPECT_EQ(h.gpuRuntime->CaptureUploadSubmissionDiagnostics().frameCopyBytes, host);

    sample(128 * mib, 100 * mib);
    for (unsigned f = 0; f < 6; ++f) {
        ASSERT_NO_FATAL_FAILURE(tick(2, 2.15));
        EXPECT_EQ(metrics().upgradeInFlight, 0U);
        EXPECT_EQ(metrics().tailOnlyCount, 3U);
    }
    sample(128 * mib, 100 * mib);
    ASSERT_NO_FATAL_FAILURE(tick(2, 2.15));
    EXPECT_EQ(metrics().waiting, render::MaterialStreamingWait::Headroom); // 32 MiB floor

    sample(2048 * mib, 0);
    const auto revision = h.gpuRuntime->GetLocalVramBudget().revision;
    h.gpuRuntime->AccountTransientBacking(revision, 1940 * mib); // 108 MiB left, 5% reserve
    ASSERT_NO_FATAL_FAILURE(tick(2, 2.15));
    EXPECT_EQ(metrics().headroomBytes, 108 * mib);
    EXPECT_EQ(metrics().waiting, render::MaterialStreamingWait::Headroom);
    EXPECT_EQ(metrics().upgradeInFlight, 0U);
    sample(2048 * mib, 0);
    ASSERT_NO_FATAL_FAILURE(tick(2, 2.15));
    EXPECT_GT(metrics().upgradeInFlight, 0U);
    const auto sharedRevision = h.gpuRuntime->GetLocalVramBudget().revision;
    const auto remaining = 2048 * mib - metrics().candidateAllocationEstimate;
    EXPECT_EQ(h.gpuRuntime->RemainingTransientGrowth(sharedRevision), remaining);
    const rhi::TextureDesc desc{.width = 512,
                                .height = 512,
                                .format = rhi::Format::R8G8B8A8_UNorm,
                                .usage = rhi::TextureUsage::Sampled};
    const auto allocated =
        h.device.GetPlacedTextureRequirements(desc, rhi::GpuMemoryDomain::DeviceLocal)
            .Unwrap()
            .requiredAllocationSize;
    const auto image =
        h.gpuRuntime->TryCreateBudgetedTexture(desc, sharedRevision, allocated, 0).Unwrap().value();
    const rhi::GpuProgressValue pending{++serial};
    h.device.MarkSubmittedGpuProgressForTest(pending);
    ASSERT_TRUE(
        h.gpuRuntime->RetireTexture(image, h.device.GraphicsRetirementToken(pending)).IsOk());
    h.gpuRuntime->CollectRetired();
    EXPECT_FALSE(h.device.IsTextureReleased(image));
    EXPECT_EQ(h.gpuRuntime->RemainingTransientGrowth(sharedRevision), remaining - allocated);
    h.device.MarkCompletedGpuProgressForTest(pending);
    h.gpuRuntime->CollectRetired();
    EXPECT_TRUE(h.device.IsTextureReleased(image));
    EXPECT_EQ(h.gpuRuntime->RemainingTransientGrowth(sharedRevision), remaining);
}

TEST(RenderResidencyManager, UnalignedTexturePrefixStaysOnGraphicsWithinTheSharedBudget) {
    using namespace duct;
    constexpr std::uint32_t side = 256;
    constexpr std::uint64_t rowBytes = side * 4U;
    constexpr std::uint32_t partialRows = 65;
    const auto texture = MakeTexture(side, side);
    for (const std::uint32_t grain : {0U, 1U, 2U}) {
        SCOPED_TRACE(grain);
        ResidencyHarness h;
        auto topology = h.device.GetQueueTopology();
        constexpr auto copy = rhi::QueueIndex(rhi::GpuQueueClass::Copy);
        topology.actual[copy] = rhi::GpuQueueClass::Copy;
        topology.channels[copy] = {.copy = true,
                                   .imageTransferGranularity = {grain, grain, grain ? 1U : 0U}};
        h.device.SetQueueTopologyForTest(topology);
        constexpr auto budget = partialRows * rowBytes;
        auto upload = h.manager->BeginUploadTransaction(budget, false, true).Unwrap();
        auto load = h.manager->PrepareFrameTexture({17, 1}, {2, 1}, texture, {}, upload);
        ASSERT_TRUE(load.IsOk()) << load.GetError().Message();
        EXPECT_EQ(load.Unwrap(), nullptr); // Uploaded prefix cannot be sampled.
        auto prepared = h.manager->PrepareFrameUploadTransaction(upload, false);
        ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
        EXPECT_LE(prepared.Unwrap().footprintBytes, budget);
        ASSERT_TRUE(h.manager->SealFrameUploadTransaction(upload, prepared.Unwrap()).IsOk());
        const auto ops = (grain == 1 ? upload.CopyPlan() : upload.FramePlan()).Copies();
        ASSERT_EQ(ops.size(), 1U);
        EXPECT_EQ(std::get<rhi::BlockingBufferToTextureCopy>(ops.front()).region.height,
                  partialRows);
        EXPECT_TRUE((grain == 1 ? upload.FramePlan() : upload.CopyPlan()).Copies().empty());
        ASSERT_TRUE(h.manager->AbortUploadTransaction(upload).IsOk());
        EXPECT_EQ(h.gpuRuntime->CaptureLedgerSnapshot().stagingRing.occupiedBytes, 0U);
    }
}

TEST(RenderResidencyManager, TextureReplacementSharesFrameBudgetAndKeepsPublishedGeneration) {
    using namespace duct;
    io::VFS vfs;
    resource::Registry resources(vfs);
    const auto oldHandle =
        resources.RegisterLoaded<TextureResource>("/residency/active.tex", MakeTexture(16, 1))
            .Unwrap();
    const auto nextHandle =
        resources.RegisterLoaded<TextureResource>("/residency/reimported.tex", MakeTexture(16, 5))
            .Unwrap();
    const core::AssetId asset{4, 1};
    resource::AssetRegistry assets;
    ASSERT_TRUE(assets
                    .RegisterAsset(asset, "/residency/reimported.tex",
                                   resource::Traits<TextureResource>::GetTypeHash())
                    .IsOk());
    const render_residency::TexturePolicy policy{.colorSpace =
                                                     resource::MaterialColorSpace::Linear};
    ResidencyHarness h;
    auto initial = h.manager->BeginUploadTransaction().Unwrap();
    auto old = h.manager->PrepareFrameTexture(asset, oldHandle, resources.Get(oldHandle).Unwrap(),
                                              policy, initial);
    ASSERT_TRUE(old.IsOk()) << old.GetError().Message();
    ASSERT_NE(old.Unwrap(), nullptr);
    const auto oldImage = old.Unwrap()->texture;
    ASSERT_TRUE(h.manager->SubmitUploadTransaction(initial).IsOk());
    ASSERT_TRUE(resources.Unload(oldHandle).IsOk());
    EXPECT_EQ(h.manager->ReleaseUnloadedResources(resources, &assets), 0U);

    auto pixels = std::make_shared<std::vector<std::byte>>(2048);
    auto lightmap = MakeLightmap(pixels);
    const Handle<resource::LightmapResource> atlas{2, 1};
    const auto row = h.gpuRuntime
                         ->ValidateTextureUploadLayout(
                             {.format = rhi::Format::R8G8B8A8_UNorm, .width = 16, .height = 1})
                         .Unwrap()
                         .copyRowPitch;
    const auto budget = 2 * row;
    for (unsigned step = 0; step < 3; ++step) {
        for (unsigned attempt = 0; attempt < (step == 1 ? 2U : 1U); ++attempt) {
            auto upload = h.manager->BeginUploadTransaction(budget).Unwrap();
            auto texture = h.manager->PrepareFrameTexture(
                asset, nextHandle, resources.Get(nextHandle).Unwrap(), policy, upload);
            ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
            ASSERT_NE(texture.Unwrap(), nullptr);
            EXPECT_EQ(texture.Unwrap()->texture == oldImage, step < 2);
            ASSERT_TRUE(
                h.manager->AdvanceLightmapUpload(atlas, lightmap, &upload, budget, true).IsOk());
            auto measured = h.manager->MeasureUploadTransaction(upload);
            ASSERT_TRUE(measured.IsOk()) << measured.GetError().Message();
            EXPECT_LE(measured.Unwrap(), budget);
            auto prepared = h.manager->PrepareFrameUploadTransaction(upload, false);
            ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
            ASSERT_TRUE(h.manager->SealFrameUploadTransaction(upload, prepared.Unwrap()).IsOk());
            ASSERT_FALSE(upload.FramePlan().Copies().empty());
            const auto& copy =
                std::get<rhi::BlockingBufferToTextureCopy>(upload.FramePlan().Copies().front());
            EXPECT_EQ(copy.region.offsetY, 2 * step);
            EXPECT_NE(copy.dst, oldImage);
            tests::rendering::MockCommandList commands;
            ASSERT_TRUE(h.gpuRuntime->EncodeFrameUploads(upload.FramePlan(), commands).IsOk());
            if (step == 1 && attempt == 0) {
                ASSERT_TRUE(h.manager->AbortUploadTransaction(upload).IsOk());
                continue;
            }
            const auto serial = step + 2;
            const rhi::GpuProgressValue progress{serial};
            h.device.MarkSubmittedGpuProgressForTest(progress);
            ASSERT_TRUE(h.manager
                            ->SubmitFrameUploadTransaction(
                                upload, h.device.GraphicsRetirementToken(progress, serial))
                            .IsOk());
            h.device.MarkCompletedGpuProgressForTest(progress);
            h.gpuRuntime->CollectRetired();
        }
    }
    ASSERT_NE(h.manager->GetTexture(nextHandle, policy), nullptr);
    EXPECT_EQ(h.manager->GetTexture(nextHandle, policy)->state, State::Resident);
    EXPECT_NE(h.manager->GetTexture(nextHandle, policy)->texture, oldImage);
    EXPECT_EQ(h.manager->ReleaseUnloadedResources(resources, &assets), 2U);
    EXPECT_EQ(h.manager->GetTexture(oldHandle, policy), nullptr);
}

TEST(RenderResidencyLightmap, FailedSourceReadReleasesLeaseAndDiscardsPartialAtlas) {
    using namespace duct;
    ResidencyHarness h;
    const auto directory = tests::TempDir::Create("lightmap_upload");
    ASSERT_TRUE(directory.IsOk()) << directory.GetError().Message();
    const auto path = directory.Unwrap().Subpath("one-row");
    const std::array<std::byte, 128> firstRow{};
    const auto written = io::WriteBinaryFileAtomic(path, firstRow);
    ASSERT_TRUE(written.IsOk()) << written.GetError().Message();
    auto lease = std::make_shared<std::vector<std::byte>>(2048);
    auto desc = MakeLightmap(lease).GetDesc();
    desc.planes = resource::LightmapPlaneSource::FromFile(path, 0, 2048, lease);
    const resource::LightmapResource lightmap{std::move(desc)};
    const auto refs = lease.use_count();

    const Handle<resource::LightmapResource> handle{1, 1};
    const auto partial = h.manager->AdvanceLightmapUpload(handle, lightmap, nullptr, 128);
    ASSERT_TRUE(partial.IsOk()) << partial.GetError().Message();
    ASSERT_EQ(partial.Unwrap(), nullptr);
    EXPECT_EQ(lease.use_count(), refs + 1);
    auto transaction = h.manager->BeginUploadTransaction();
    ASSERT_TRUE(transaction.IsOk()) << transaction.GetError().Message();
    const auto broken =
        h.manager->AdvanceLightmapUpload(handle, lightmap, &transaction.Unwrap(), 128);
    ASSERT_TRUE(broken.IsErr());
    EXPECT_NE(broken.GetError().Message().find("DLM0"), std::string_view::npos);
    EXPECT_EQ(lease.use_count(), refs);
    ASSERT_TRUE(h.manager->AbortUploadTransaction(transaction.Unwrap()).IsOk());
    EXPECT_EQ(h.manager->GetLightmap(handle), nullptr);
    EXPECT_EQ(h.manager->Metrics().current.textureCount, 0U);
}

TEST(RenderResidencyLightmap, UnloadedOrShutdownRetiresAgainstLastSubmission) {
    using namespace duct;
    for (bool shutdown : {false, true}) {
        SCOPED_TRACE(shutdown);
        ResidencyHarness h;
        io::VFS vfs;
        resource::Registry resources(vfs);
        auto pixels = std::make_shared<std::vector<std::byte>>(2048);
        auto registered = resources.RegisterLoaded("/residency/partial.dlm", MakeLightmap(pixels));
        ASSERT_TRUE(registered.IsOk());
        const auto handle = registered.Unwrap();
        const auto resource = resources.Get(handle);
        ASSERT_TRUE(resource.IsOk());
        const auto partial =
            h.manager->AdvanceLightmapUpload(handle, resource.Unwrap().get(), nullptr, 128);
        ASSERT_TRUE(partial.IsOk()) << partial.GetError().Message();
        ASSERT_EQ(partial.Unwrap(), nullptr);
        const auto* record = h.manager->GetLightmap(handle);
        ASSERT_NE(record, nullptr);
        const auto image = record->atlas;
        const auto rects = record->rectangles;
        const rhi::GpuProgressValue progress{42};
        h.device.MarkSubmittedGpuProgressForTest(progress);
        ASSERT_TRUE(resources.Unload(handle).IsOk());
        if (shutdown)
            h.manager->Shutdown();
        else
            EXPECT_EQ(h.manager->ReleaseUnloadedResources(resources), 1U);
        EXPECT_EQ(h.manager->GetLightmap(handle), nullptr);
        EXPECT_EQ(pixels.use_count(), 1);
        h.gpuRuntime->CollectRetired();
        EXPECT_FALSE(h.device.GetTextureDestroyed(image.index));
        EXPECT_FALSE(h.device.GetBufferDestroyed(rects.index));
        h.device.MarkCompletedGpuProgressForTest(progress);
        h.gpuRuntime->CollectRetired();
        EXPECT_TRUE(h.device.GetTextureDestroyed(image.index));
        EXPECT_TRUE(h.device.GetBufferDestroyed(rects.index));
    }
}

TEST(RenderResidencyLightmap, DeviceLostAbandonsPartialAtlasAndDropsSourceLease) {
    using namespace duct;
    ResidencyHarness h;
    auto pixels = std::make_shared<std::vector<std::byte>>(2048);
    auto lightmap = MakeLightmap(pixels);
    const auto refs = pixels.use_count();
    const Handle<resource::LightmapResource> handle{1, 1};
    const auto partial = h.manager->AdvanceLightmapUpload(handle, lightmap, nullptr, 128);
    ASSERT_TRUE(partial.IsOk()) << partial.GetError().Message();
    ASSERT_EQ(partial.Unwrap(), nullptr);
    const auto* record = h.manager->GetLightmap(handle);
    ASSERT_NE(record, nullptr);
    const auto image = record->atlas;
    const auto rectangles = record->rectangles;
    const auto progress = h.device.GetLastSubmittedGpuProgress();
    h.device.NotifyDeviceLost();
    h.device.SetFailNextCompletedToken(true);
    h.manager->InvalidateForDeviceLost();
    EXPECT_EQ(record->state, State::DeviceLost);
    EXPECT_EQ(pixels.use_count(), refs);
    h.manager->Shutdown();
    EXPECT_FALSE(h.device.GetTextureDestroyed(image.index));
    EXPECT_FALSE(h.device.GetBufferDestroyed(rectangles.index));
    EXPECT_EQ(h.device.GetLastSubmittedGpuProgress(), progress);
    const auto probe = h.device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics, "test");
    ASSERT_TRUE(probe.IsErr());
    EXPECT_NE(probe.GetError().Message().find("mock completed token creation failed"),
              std::string::npos);
}

struct SlottedFallbackTextures {
    duct::render_residency::TextureRecord albedo;
    duct::render_residency::TextureRecord normal;
    duct::render_residency::TextureRecord metallicRoughness;
    duct::render_residency::TextureRecord emissive;
};

[[nodiscard]] auto MakeSlottedFallbackTextures(ResidencyHarness& harness, std::string_view prefix)
    -> SlottedFallbackTextures {
    auto table = harness.gpuRuntime->EnsureIndexedMaterialTable(MaterialRowHandle::kStride,
                                                                MaterialRowHandle::kCapacity);
    EXPECT_TRUE(table.IsOk()) << table.GetError().Message();
    using Slot = duct::resource::MaterialTextureSlot;
    auto make = [&](Slot slot, const char* suffix) {
        auto resource = duct::render_assets::material::MakeStandardPBRFallbackTexture(slot);
        EXPECT_TRUE(resource.IsOk()) << resource.GetError().Message();
        auto entry = harness.manager->CreateExplicitTextureEntry(
            resource.Unwrap(), std::string(prefix) + suffix,
            {.colorSpace = duct::render_assets::material::ExpectedStandardPBRTextureColorSpace(slot)
                               .Unwrap()});
        EXPECT_TRUE(entry.IsOk()) << entry.GetError().Message();
        return entry.Unwrap().get();
    };
    return SlottedFallbackTextures{
        .albedo = make(Slot::BaseColor, "_albedo"),
        .normal = make(Slot::Normal, "_normal"),
        .metallicRoughness = make(Slot::MetallicRoughness, "_mr"),
        .emissive = make(Slot::Emissive, "_emissive"),
    };
}

[[nodiscard]] auto MakeBudgetSnapshot(GpuMemoryPressureLevel level) -> GpuMemoryBudgetSnapshot {
    std::uint64_t usageBytes = 500;
    switch (level) {
    case GpuMemoryPressureLevel::Warning:
        usageBytes = 850;
        break;
    case GpuMemoryPressureLevel::Critical:
        usageBytes = 950;
        break;
    case GpuMemoryPressureLevel::OutOfBudget:
        usageBytes = 1000;
        break;
    case GpuMemoryPressureLevel::Normal:
        break;
    }
    GpuMemoryBudgetSnapshot budget;
    budget.sampleSerial = usageBytes;
    budget.heaps.push_back(GpuMemoryHeapBudget{
        .domain = duct::rhi::GpuMemoryDomain::DeviceLocal,
        .budgetClass = duct::rhi::GpuMemoryBudgetClass::Default,
        .usageBytes = usageBytes,
        .budgetBytes = 1000,
        .pressureLevel = GpuMemoryPressureLevel::Normal,
        .budgetSupported = true,
        .debugName = "eviction test heap",
    });
    return budget;
}

} // namespace

TEST(RenderResidency, RayBuildMeshLeaseSurvivesPressureUntilReleased) {
    ResidencyHarness harness;
    harness.EstablishCompletedFrame();
    harness.device.SetInlineRayQuerySupport(true);
    harness.device.SetBufferDeviceAddressSupport(true);
    const auto mesh = MakeTriangleMesh();
    const Handle<MeshResource> pinned{104, 1}, evictable{105, 1};
    auto leased = harness.manager->AcquireRayBuildMesh(pinned, mesh);
    ASSERT_TRUE(leased.IsOk());
    auto lease = std::move(leased).Unwrap();
    const auto vertices = lease->vertices;
    const auto indices = lease->indices;
    ASSERT_TRUE(harness.manager->GetOrUploadMesh(evictable, mesh).IsOk());
    const auto pressure = MakeBudgetSnapshot(GpuMemoryPressureLevel::Critical);
    EXPECT_EQ(harness.manager->ApplyMemoryPressure(pressure, 400).Unwrap().evictionsPerformed, 1U);
    EXPECT_EQ(harness.manager->GetMesh(evictable), nullptr);
    ASSERT_NE(harness.manager->GetMesh(pinned), nullptr);
    EXPECT_EQ(harness.manager->GetMesh(pinned)->vertexBuffer, vertices);
    EXPECT_EQ(harness.manager->GetMesh(pinned)->indexBuffer, indices);
    EXPECT_FALSE(harness.device.GetBufferDestroyed(vertices.index));
    EXPECT_FALSE(harness.device.GetBufferDestroyed(indices.index));
    lease.reset();
    EXPECT_EQ(harness.manager->ApplyMemoryPressure(pressure, 401).Unwrap().evictionsPerformed, 1U);
    EXPECT_EQ(harness.manager->GetMesh(pinned), nullptr);
}

TEST(RenderResidencyManager, MeshResidencyOwnsBuffersSubmeshesBoundsAndMetrics) {
    ResidencyHarness harness;
    auto mesh = MakeTriangleMesh();
    auto handle = Handle<MeshResource>{1, 1};

    auto result = harness.manager->GetOrUploadMesh(handle, mesh);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& record = result.Unwrap().get();

    EXPECT_EQ(record.state, State::Resident);
    EXPECT_EQ(record.resourceHandle, handle);
    EXPECT_TRUE(record.vertexBuffer.IsValid());
    EXPECT_TRUE(record.indexBuffer.IsValid());
    EXPECT_EQ(record.vertexCount, mesh.GetVertexCount());
    EXPECT_EQ(record.indexCount, mesh.GetIndexCount());
    ASSERT_EQ(record.subMeshes.size(), 1U);
    EXPECT_EQ(record.subMeshes[0].materialSlot, 7U);
    EXPECT_EQ(record.bounds.min.x, mesh.GetBoundingBox().min.x);
    EXPECT_EQ(record.residentByteSize,
              mesh.GetStaticVertexBytes().size() + std::as_bytes(mesh.GetIndices()).size());

    const auto& metrics = harness.manager->Metrics();
    EXPECT_EQ(metrics.current.meshCount, 1U);
    EXPECT_EQ(metrics.current.residentBytes, record.residentByteSize);

    auto hit = harness.manager->GetOrUploadMesh(handle, mesh);
    ASSERT_TRUE(hit.IsOk()) << hit.GetError().Message();
    EXPECT_EQ(hit.Unwrap().get().vertexBuffer, record.vertexBuffer);
    EXPECT_EQ(harness.manager->Metrics().current.meshCount, 1U);
}

TEST(RenderResidencyManager, RepeatedMeshReuseKeepsBuffersStableAndShutdownReleasesThem) {
    ResidencyHarness harness;
    auto mesh = MakeTriangleMesh();
    auto first = harness.manager->GetOrUploadMesh(Handle<MeshResource>{1, 1}, mesh);
    auto second = harness.manager->GetOrUploadMesh(Handle<MeshResource>{2, 1}, mesh);
    ASSERT_TRUE(first.IsOk());
    ASSERT_TRUE(second.IsOk());
    const auto firstVertex = first.Unwrap().get().vertexBuffer;
    const auto firstIndex = first.Unwrap().get().indexBuffer;
    const auto secondVertex = second.Unwrap().get().vertexBuffer;
    const auto secondIndex = second.Unwrap().get().indexBuffer;
    for (int request = 0; request < 1000; ++request) {
        const bool useFirst = request % 2 == 0;
        auto reused =
            harness.manager->GetOrUploadMesh(Handle<MeshResource>{useFirst ? 1U : 2U, 1}, mesh);
        ASSERT_TRUE(reused.IsOk());
        EXPECT_EQ(reused.Unwrap().get().vertexBuffer, useFirst ? firstVertex : secondVertex);
        EXPECT_EQ(reused.Unwrap().get().indexBuffer, useFirst ? firstIndex : secondIndex);
        ASSERT_EQ(harness.manager->Metrics().current.meshCount, 2U);
    }
    harness.manager->Shutdown();
    EXPECT_TRUE(harness.device.GetBufferDestroyed(firstVertex.index));
    EXPECT_TRUE(harness.device.GetBufferDestroyed(firstIndex.index));
    EXPECT_TRUE(harness.device.GetBufferDestroyed(secondVertex.index));
    EXPECT_TRUE(harness.device.GetBufferDestroyed(secondIndex.index));
    EXPECT_EQ(harness.gpuRuntime->CaptureLedgerSnapshot().committedRhiResourceMirrorCount, 0U);
}

TEST(RenderResidencyManager, TextureResidencyTracksColorSpaceMipLayerReadinessAndFailedUploads) {
    ResidencyHarness harness;
    auto texture = MakeTexture(2, 2);
    auto handle = Handle<TextureResource>{2, 1};
    const duct::render_residency::TexturePolicy baseColorPolicy{

        .colorSpace = duct::resource::MaterialColorSpace::SRGB,
    };

    auto uploaded = harness.manager->GetOrUploadTexture(handle, texture, baseColorPolicy);
    ASSERT_TRUE(uploaded.IsOk()) << uploaded.GetError().Message();
    const auto& record = uploaded.Unwrap().get();
    const auto uploadedResidencyHandle = record.handle;

    EXPECT_EQ(record.state, State::Resident);
    EXPECT_EQ(record.colorSpace, duct::resource::MaterialColorSpace::SRGB);
    EXPECT_EQ(record.mipReadiness.size(), 1U);
    EXPECT_TRUE(record.mipReadiness[0].resident);
    EXPECT_EQ(record.layerReadiness.size(), 1U);
    EXPECT_TRUE(record.layerReadiness[0].resident);
    EXPECT_TRUE(record.texture.IsValid());
    EXPECT_EQ(harness.device.GetSamplerCreateCount(), 0U);
    EXPECT_EQ(harness.manager->Metrics().current.textureCount, 1U);

    auto cacheHit = harness.manager->GetOrUploadTexture(handle, texture, baseColorPolicy);
    ASSERT_TRUE(cacheHit.IsOk()) << cacheHit.GetError().Message();
    EXPECT_EQ(cacheHit.Unwrap().get().handle, uploadedResidencyHandle);

    auto normalPolicyUpload = harness.manager->GetOrUploadTexture(
        handle, texture,
        duct::render_residency::TexturePolicy{

            .colorSpace = duct::resource::MaterialColorSpace::Normal,
        });
    ASSERT_TRUE(normalPolicyUpload.IsOk()) << normalPolicyUpload.GetError().Message();
    const auto& normalRecord = normalPolicyUpload.Unwrap().get();
    EXPECT_EQ(normalRecord.resourceHandle, handle);
    EXPECT_EQ(normalRecord.colorSpace, duct::resource::MaterialColorSpace::Normal);
    EXPECT_NE(normalRecord.handle, uploadedResidencyHandle);
    EXPECT_EQ(harness.manager->Metrics().current.textureCount, 2U);

    harness.device.SetFailNextCopyBufferToTexture(true);
    auto failedTexture = MakeTexture(2, 2);
    auto failed = harness.manager->GetOrUploadTexture(
        Handle<TextureResource>{3, 1}, failedTexture,
        duct::render_residency::TexturePolicy{

            .colorSpace = duct::resource::MaterialColorSpace::Normal,
        });
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(harness.manager->Metrics().cumulative.failedRequests, 1U);
    EXPECT_EQ(harness.manager->Metrics().current.textureCount, 2U);
}

static_assert(!std::is_copy_constructible_v<UploadTransaction>);
static_assert(!std::is_copy_assignable_v<UploadTransaction>);
static_assert(std::is_move_constructible_v<UploadTransaction>);
static_assert(std::is_move_assignable_v<UploadTransaction>);

TEST(RenderResidencyUploadTransaction, PublishesMultipleTexturesWithOneBlockingSubmission) {
    ResidencyHarness harness;
    auto firstTexture = MakeTexture(2, 2);
    auto secondTexture = MakeTexture(1, 1);
    const auto firstHandle = Handle<TextureResource>{30, 1};
    const auto secondHandle = Handle<TextureResource>{31, 1};
    const duct::render_residency::TexturePolicy policy{

        .colorSpace = duct::resource::MaterialColorSpace::SRGB,
    };
    auto transactionResult = harness.manager->BeginUploadTransaction();
    ASSERT_TRUE(transactionResult.IsOk()) << transactionResult.GetError().Message();
    auto transaction = std::move(transactionResult).Unwrap();

    auto first =
        harness.manager->GetOrUploadTexture(firstHandle, firstTexture, policy, &transaction);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    auto second =
        harness.manager->GetOrUploadTexture(secondHandle, secondTexture, policy, &transaction);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();

    EXPECT_EQ(first.Unwrap().get().state, State::Uploading);
    EXPECT_EQ(second.Unwrap().get().state, State::Uploading);
    EXPECT_EQ(harness.manager->Metrics().current.textureCount, 0U);
    EXPECT_EQ(harness.device.GetCopyBatchSubmissionCount(), 0U);
    EXPECT_TRUE(harness.manager->BeginUploadTransaction().IsErr());
    EXPECT_TRUE(
        harness.manager->GetOrUploadTexture(Handle<TextureResource>{34, 1}, secondTexture, policy)
            .IsErr());

    auto submit = harness.manager->SubmitUploadTransaction(transaction);

    ASSERT_TRUE(submit.IsOk()) << submit.GetError().Message();
    EXPECT_EQ(submit.Unwrap().copyOperationCount, 2U);
    EXPECT_EQ(submit.Unwrap().tickets.size(), 2U);
    EXPECT_EQ(transaction.GetState(), UploadTransactionState::Submitted);
    ASSERT_NE(harness.manager->GetTexture(firstHandle, policy), nullptr);
    ASSERT_NE(harness.manager->GetTexture(secondHandle, policy), nullptr);
    EXPECT_EQ(harness.manager->GetTexture(firstHandle, policy)->state, State::Resident);
    EXPECT_EQ(harness.manager->GetTexture(secondHandle, policy)->state, State::Resident);
    EXPECT_EQ(harness.manager->Metrics().current.textureCount, 2U);
    EXPECT_EQ(harness.device.GetCopyBatchSubmissionCount(), 1U);
    EXPECT_TRUE(harness.manager->SubmitUploadTransaction(transaction).IsErr());
}

TEST(RenderResidencyUploadTransaction, SecondChunkFailureRollsBackAllPendingRecords) {
    constexpr std::uint64_t cap = 1U << 20;
    ResidencyHarness harness(cap);
    auto texture = MakeTexture(1024, 512);
    const auto handle = Handle<TextureResource>{32, 1};
    const duct::render_residency::TexturePolicy policy{

        .colorSpace = duct::resource::MaterialColorSpace::Normal,
    };
    auto transactionResult = harness.manager->BeginUploadTransaction();
    ASSERT_TRUE(transactionResult.IsOk()) << transactionResult.GetError().Message();
    auto transaction = std::move(transactionResult).Unwrap();
    auto pending = harness.manager->GetOrUploadTexture(handle, texture, policy, &transaction);
    ASSERT_TRUE(pending.IsOk()) << pending.GetError().Message();
    ASSERT_NE(harness.manager->GetTexture(handle, policy), nullptr);
    harness.device.SetFailCopyBatchNumber(2U);

    auto submit = harness.manager->SubmitUploadTransaction(transaction);

    EXPECT_TRUE(submit.IsErr());
    EXPECT_EQ(transaction.GetState(), UploadTransactionState::Failed);
    EXPECT_EQ(harness.manager->GetTexture(handle, policy), nullptr);
    EXPECT_EQ(harness.manager->Metrics().current.textureCount, 0U);
    EXPECT_EQ(harness.device.GetCopyBatchSubmissionCount(), 2U);
    EXPECT_EQ(harness.gpuRuntime->CaptureUploadSubmissionDiagnostics().stagingCopyBytes, cap);
    auto next = harness.manager->BeginUploadTransaction();
    ASSERT_TRUE(next.IsOk()) << next.GetError().Message();
    EXPECT_TRUE(harness.manager->AbortUploadTransaction(next.Unwrap()).IsOk());
}

TEST(RenderResidencyUploadTransaction, DestructionAbortsAndRollsBackWithoutSubmitting) {
    ResidencyHarness harness;
    auto texture = MakeTexture(2, 2);
    const auto handle = Handle<TextureResource>{33, 1};
    const duct::render_residency::TexturePolicy policy{

        .colorSpace = duct::resource::MaterialColorSpace::SRGB,
    };
    {
        auto transactionResult = harness.manager->BeginUploadTransaction();
        ASSERT_TRUE(transactionResult.IsOk()) << transactionResult.GetError().Message();
        auto transaction = std::move(transactionResult).Unwrap();
        auto pending = harness.manager->GetOrUploadTexture(handle, texture, policy, &transaction);
        ASSERT_TRUE(pending.IsOk()) << pending.GetError().Message();
        EXPECT_EQ(pending.Unwrap().get().state, State::Uploading);
    }

    EXPECT_EQ(harness.manager->GetTexture(handle, policy), nullptr);
    EXPECT_EQ(harness.manager->Metrics().current.textureCount, 0U);
    EXPECT_EQ(harness.device.GetCopyBatchSubmissionCount(), 0U);
    auto next = harness.manager->BeginUploadTransaction();
    ASSERT_TRUE(next.IsOk()) << next.GetError().Message();
    EXPECT_TRUE(harness.manager->AbortUploadTransaction(next.Unwrap()).IsOk());
}

void ExpectLostRollbackDidNotProveCompletion(MockDevice& device,
                                             duct::rhi::GpuProgressValue progressBefore,
                                             duct::rhi::BufferHandle vertex,
                                             duct::rhi::BufferHandle index) {
    EXPECT_EQ(device.GetLastSubmittedGpuProgress(), progressBefore);
    auto probe = device.IssueCompletedRetirementToken(duct::rhi::GpuQueueClass::Graphics,
                                                      "lost-rollback probe");
    ASSERT_TRUE(probe.IsErr());
    EXPECT_NE(std::string(probe.GetError().Message()).find("mock completed token creation failed"),
              std::string::npos)
        << probe.GetError().Message();
    EXPECT_FALSE(device.GetBufferDestroyed(vertex.index));
    EXPECT_FALSE(device.GetBufferDestroyed(index.index));
}

TEST(RenderResidencyUploadTransaction, DeviceLostAbortAbandonsPendingMeshWithoutCompletedToken) {
    ResidencyHarness harness;
    auto mesh = MakeTriangleMesh();
    auto transactionResult = harness.manager->BeginUploadTransaction();
    ASSERT_TRUE(transactionResult.IsOk()) << transactionResult.GetError().Message();
    auto transaction = std::move(transactionResult).Unwrap();
    auto pending =
        harness.manager->GetOrUploadMesh(Handle<MeshResource>{40, 1}, mesh, &transaction);
    ASSERT_TRUE(pending.IsOk()) << pending.GetError().Message();
    const auto uploaded = pending.Unwrap();
    const auto vertexBuffer = uploaded.get().vertexBuffer;
    const auto indexBuffer = uploaded.get().indexBuffer;
    const auto progressBefore = harness.device.GetLastSubmittedGpuProgress();

    harness.device.NotifyDeviceLost();
    harness.device.SetFailNextCompletedToken(true);
    auto aborted = harness.manager->AbortUploadTransaction(transaction);

    ASSERT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
    EXPECT_EQ(transaction.GetState(), UploadTransactionState::Aborted);
    EXPECT_EQ(harness.manager->GetMesh(Handle<MeshResource>{40, 1}), nullptr);
    EXPECT_EQ(harness.manager->Metrics().cumulative.deviceLostInvalidationCount, 1U);
    ExpectLostRollbackDidNotProveCompletion(harness.device, progressBefore, vertexBuffer,
                                            indexBuffer);
}

TEST(RenderResidencyUploadTransaction,
     DeviceLostDestructorAbandonsPendingMeshWithoutCompletedToken) {
    ResidencyHarness harness;
    auto mesh = MakeTriangleMesh();
    duct::rhi::BufferHandle vertexBuffer{};
    duct::rhi::BufferHandle indexBuffer{};
    duct::rhi::GpuProgressValue progressBefore{};
    {
        auto transactionResult = harness.manager->BeginUploadTransaction();
        ASSERT_TRUE(transactionResult.IsOk()) << transactionResult.GetError().Message();
        auto transaction = std::move(transactionResult).Unwrap();
        auto pending =
            harness.manager->GetOrUploadMesh(Handle<MeshResource>{41, 1}, mesh, &transaction);
        ASSERT_TRUE(pending.IsOk()) << pending.GetError().Message();
        const auto uploaded = pending.Unwrap();
        vertexBuffer = uploaded.get().vertexBuffer;
        indexBuffer = uploaded.get().indexBuffer;
        progressBefore = harness.device.GetLastSubmittedGpuProgress();
        harness.device.NotifyDeviceLost();
        harness.device.SetFailNextCompletedToken(true);
    }

    EXPECT_EQ(harness.manager->GetMesh(Handle<MeshResource>{41, 1}), nullptr);
    EXPECT_EQ(harness.manager->Metrics().cumulative.deviceLostInvalidationCount, 1U);
    ExpectLostRollbackDidNotProveCompletion(harness.device, progressBefore, vertexBuffer,
                                            indexBuffer);
}

TEST(RenderResidencyUploadTransaction,
     DeviceLostSubmitFailureAbandonsPendingMeshWithoutCompletedToken) {
    ResidencyHarness harness;
    auto mesh = MakeTriangleMesh();
    auto transactionResult = harness.manager->BeginUploadTransaction();
    ASSERT_TRUE(transactionResult.IsOk()) << transactionResult.GetError().Message();
    auto transaction = std::move(transactionResult).Unwrap();
    auto pending =
        harness.manager->GetOrUploadMesh(Handle<MeshResource>{42, 1}, mesh, &transaction);
    ASSERT_TRUE(pending.IsOk()) << pending.GetError().Message();
    const auto uploaded = pending.Unwrap();
    const auto vertexBuffer = uploaded.get().vertexBuffer;
    const auto indexBuffer = uploaded.get().indexBuffer;
    const auto progressBefore = harness.device.GetLastSubmittedGpuProgress();

    harness.device.NotifyDeviceLost();
    harness.device.SetFailNextCompletedToken(true);
    harness.device.SetFailNextCopyBatch(true);
    auto submit = harness.manager->SubmitUploadTransaction(transaction);

    ASSERT_TRUE(submit.IsErr());
    EXPECT_EQ(transaction.GetState(), UploadTransactionState::Failed);
    EXPECT_EQ(harness.manager->GetMesh(Handle<MeshResource>{42, 1}), nullptr);
    EXPECT_EQ(harness.manager->Metrics().cumulative.deviceLostInvalidationCount, 1U);
    ExpectLostRollbackDidNotProveCompletion(harness.device, progressBefore, vertexBuffer,
                                            indexBuffer);
}

TEST(RenderResidencyManager, MaterialResidencyKeyIncludesMaterialAndSelectedTexturePolicy) {
    ResidencyHarness harness;

    auto uploadedTexture = MakeTexture(1, 1);
    auto uploaded = harness.manager->GetOrUploadTexture(
        Handle<TextureResource>{9, 1}, uploadedTexture,
        duct::render_residency::TexturePolicy{

            .colorSpace = duct::resource::MaterialColorSpace::SRGB,
        });
    ASSERT_TRUE(uploaded.IsOk()) << uploaded.GetError().Message();
    const duct::render_residency::TexturePolicy baseColorPolicy{

        .colorSpace = duct::resource::MaterialColorSpace::SRGB,
    };
    const duct::render_residency::TexturePolicy normalPolicy{

        .colorSpace = duct::resource::MaterialColorSpace::Normal,
    };
    auto uploadedAsNormal = harness.manager->GetOrUploadTexture(Handle<TextureResource>{9, 1},
                                                                uploadedTexture, normalPolicy);
    ASSERT_TRUE(uploadedAsNormal.IsOk()) << uploadedAsNormal.GetError().Message();
    const auto* uploadedRecord =
        harness.manager->GetTexture(Handle<TextureResource>{9, 1}, baseColorPolicy);
    const auto* uploadedNormalRecord =
        harness.manager->GetTexture(Handle<TextureResource>{9, 1}, normalPolicy);
    ASSERT_NE(uploadedRecord, nullptr);
    ASSERT_NE(uploadedNormalRecord, nullptr);
    const auto uploadedSnapshot = *uploadedRecord;
    const auto uploadedNormalSnapshot = *uploadedNormalRecord;
    const auto fallbacks = MakeSlottedFallbackTextures(harness, "material_key_fallback");
    ASSERT_NE(uploadedSnapshot.handle, uploadedNormalSnapshot.handle);

    MaterialResource material({0.3f, 0.4f, 0.5f, 1.0f}, 0.0f, 0.5f);
    auto materialHandle = Handle<MaterialResource>{4, 1};

    auto first = harness.manager->GetOrUploadMaterial(
        materialHandle, material, fallbacks.albedo, fallbacks.normal, fallbacks.metallicRoughness,
        fallbacks.emissive, fallbacks.metallicRoughness);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    const auto firstRow = first.Unwrap().get().indexedRow;
    auto second = harness.manager->GetOrUploadMaterial(
        materialHandle, material, uploadedSnapshot, fallbacks.normal, fallbacks.metallicRoughness,
        fallbacks.emissive, fallbacks.metallicRoughness);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    const auto secondRow = second.Unwrap().get().indexedRow;
    const auto secondNormalTexture = second.Unwrap().get().normalTexture;
    auto third = harness.manager->GetOrUploadMaterial(
        materialHandle, material, uploadedSnapshot, uploadedNormalSnapshot,
        fallbacks.metallicRoughness, fallbacks.emissive, fallbacks.metallicRoughness);
    ASSERT_TRUE(third.IsOk()) << third.GetError().Message();

    EXPECT_NE(firstRow, secondRow);
    EXPECT_NE(secondRow, third.Unwrap().get().indexedRow);
    EXPECT_NE(secondNormalTexture, third.Unwrap().get().normalTexture);
    EXPECT_EQ(harness.manager->Metrics().current.materialCount, 3U);
    const auto expectedResidentBytes = harness.manager->Metrics().current.textureBytes +
                                       harness.manager->Metrics().current.materialBytes;
    EXPECT_EQ(harness.manager->Metrics().current.residentBytes, expectedResidentBytes);
    EXPECT_EQ(harness.manager->Metrics().current.materialBytes,
              3U * kMaterialResidentBytesPerEntry);
}

TEST(RenderResidencyManager, ExplicitTextureAndMaterialEntriesAreIncludedInMetrics) {
    ResidencyHarness harness;
    const auto fallbacks = MakeSlottedFallbackTextures(harness, "explicit_metrics");
    EXPECT_EQ(harness.manager->Metrics().current.textureCount, 4U);
    EXPECT_GT(harness.manager->Metrics().current.textureBytes, 0U);

    MaterialResource material = duct::render_assets::material::MakeStandardPBRFallbackMaterial();
    auto explicitMaterial = harness.manager->CreateExplicitMaterialEntry(
        "explicit_metrics_material", material, fallbacks.albedo, fallbacks.normal,
        fallbacks.metallicRoughness, fallbacks.emissive, fallbacks.metallicRoughness);
    ASSERT_TRUE(explicitMaterial.IsOk()) << explicitMaterial.GetError().Message();
    EXPECT_EQ(harness.manager->Metrics().current.materialCount, 1U);
    EXPECT_EQ(harness.manager->Metrics().current.materialBytes, kMaterialResidentBytesPerEntry);
    EXPECT_EQ(harness.manager->Metrics().current.residentBytes,
              harness.manager->Metrics().current.textureBytes + kMaterialResidentBytesPerEntry);
}

TEST(RenderResidencyManager, ExplicitMaterialPolicyRejectsEmptyPolicyKey) {
    ResidencyHarness harness;
    const auto fallbacks = MakeSlottedFallbackTextures(harness, "empty_policy");
    MaterialResource valid = duct::render_assets::material::MakeStandardPBRFallbackMaterial();
    auto emptyPolicy = harness.manager->CreateExplicitMaterialEntry(
        "", valid, fallbacks.albedo, fallbacks.normal, fallbacks.metallicRoughness,
        fallbacks.emissive, fallbacks.metallicRoughness);
    EXPECT_TRUE(emptyPolicy.IsErr());
}

TEST(RenderResidencyManager, PackedOrmReusesOneUploadAcrossMaterialRoles) {
    ResidencyHarness harness;
    const auto texture = MakeTexture(4, 4);
    const auto handle = Handle<TextureResource>{71, 1};
    const auto before = harness.device.GetCopyBufferToTextureCount();
    auto request = [&](duct::resource::MaterialTextureSlot slot) {
        auto colorSpace = duct::render_assets::material::ExpectedStandardPBRTextureColorSpace(slot);
        EXPECT_TRUE(colorSpace.IsOk());
        return harness.manager->GetOrUploadTexture(handle, texture,
                                                   {.colorSpace = colorSpace.Unwrap()});
    };
    auto mr = request(duct::resource::MaterialTextureSlot::MetallicRoughness);
    auto ao = request(duct::resource::MaterialTextureSlot::Occlusion);
    ASSERT_TRUE(mr.IsOk());
    ASSERT_TRUE(ao.IsOk());
    EXPECT_EQ(&mr.Unwrap().get(), &ao.Unwrap().get());
    EXPECT_EQ(harness.device.GetCopyBufferToTextureCount() - before, 1U);
    auto srgb = request(duct::resource::MaterialTextureSlot::BaseColor);
    ASSERT_TRUE(srgb.IsOk());
    EXPECT_NE(srgb.Unwrap().get().handle, ao.Unwrap().get().handle);
    EXPECT_EQ(harness.device.GetCopyBufferToTextureCount() - before, 2U);
    auto srgbInfo = harness.device.GetTextureInfo(srgb.Unwrap().get().texture);
    auto dataInfo = harness.device.GetTextureInfo(ao.Unwrap().get().texture);
    ASSERT_TRUE(srgbInfo.IsOk());
    ASSERT_TRUE(dataInfo.IsOk());
    EXPECT_EQ(srgbInfo.Unwrap().format, duct::rhi::Format::R8G8B8A8_SRGB);
    EXPECT_EQ(dataInfo.Unwrap().format, duct::rhi::Format::R8G8B8A8_UNorm);
}

TEST(RenderResidencyManager, MaterialGpuLayoutRejectsMismatchedColorSpaces) {
    ResidencyHarness harness;
    const auto fallbacks = MakeSlottedFallbackTextures(harness, "color_space_mismatch");
    MaterialResource material = duct::render_assets::material::MakeStandardPBRFallbackMaterial();
    auto mismatch = harness.manager->GetOrUploadMaterial(
        Handle<MaterialResource>{5, 1}, material, fallbacks.albedo, fallbacks.albedo,
        fallbacks.metallicRoughness, fallbacks.emissive, fallbacks.metallicRoughness);
    ASSERT_TRUE(mismatch.IsErr());
    EXPECT_EQ(mismatch.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(mismatch.GetError().Message().find("color space"), std::string_view::npos);
}

TEST(RenderResidencyManager, DoubleSidedStandardPBRUploadsWhenGpuLayoutIsValid) {
    ResidencyHarness harness;
    const auto fallbacks = MakeSlottedFallbackTextures(harness, "double_sided_gpu");
    MaterialResource doubleSided(duct::math::float4{1.0f, 1.0f, 1.0f, 1.0f}, 0.0f, 0.5f, 1.0f,
                                 duct::math::float3{0.0f, 0.0f, 0.0f}, {},
                                 duct::resource::MaterialAlphaMode::Opaque, 0.5f, true);
    ASSERT_TRUE(duct::resource::ValidateMaterial(doubleSided).IsOk());
    auto materialHandle = Handle<MaterialResource>{6, 1};

    auto first = harness.manager->GetOrUploadMaterial(
        materialHandle, doubleSided, fallbacks.albedo, fallbacks.normal,
        fallbacks.metallicRoughness, fallbacks.emissive, fallbacks.metallicRoughness);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    const auto firstRow = first.Unwrap().get().indexedRow;
    auto second = harness.manager->GetOrUploadMaterial(
        materialHandle, doubleSided, fallbacks.albedo, fallbacks.normal,
        fallbacks.metallicRoughness, fallbacks.emissive, fallbacks.metallicRoughness);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_EQ(second.Unwrap().get().indexedRow, firstRow);
    EXPECT_EQ(harness.manager->Metrics().current.materialCount, 1U);
}

TEST(RenderResidencyManager, EnvironmentResidencyRequiresExplicitInertPolicy) {
    ResidencyHarness harness;

    auto denied = harness.manager->GetInertEnvironment(EnvironmentPolicy::RequireActiveEnvironment);
    EXPECT_TRUE(denied.IsErr());

    auto allowed = harness.manager->GetInertEnvironment(EnvironmentPolicy::AllowNoEnvironment);
    ASSERT_TRUE(allowed.IsOk()) << allowed.GetError().Message();
    EXPECT_EQ(allowed.Unwrap().get().state, State::Resident);
    EXPECT_TRUE(allowed.Unwrap().get().inert);
    EXPECT_EQ(harness.manager->Metrics().current.environmentCount, 1U);
}

TEST(RenderResidencyManager, FailedCubemapUploadRetiresTextureWithoutPublishingEnvironment) {
    ResidencyHarness harness;
    const auto textureCreates = harness.device.GetTextureCreateCount();
    harness.device.SetFailNextCopyBufferToTexture(true);

    auto failed = harness.manager->GetInertEnvironment(EnvironmentPolicy::AllowNoEnvironment);

    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(failed.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(failed.GetError().Message(), "mock: copy buffer to texture failure");
    EXPECT_EQ(harness.device.GetCopyBufferToTextureCount(), 1U);
    EXPECT_EQ(harness.device.GetTextureCreateCount(), textureCreates + 1U);
    EXPECT_EQ(harness.manager->Metrics().current.environmentCount, 0U);
    EXPECT_EQ(harness.manager->Metrics().cumulative.failedRequests, 1U);
    for (const auto& resource : harness.device.CaptureResourceLeakReport().committedResources) {
        EXPECT_FALSE(resource.debugName.starts_with("render_residency_inert_"))
            << resource.debugName;
    }

    auto retry = harness.manager->GetInertEnvironment(EnvironmentPolicy::AllowNoEnvironment);
    ASSERT_TRUE(retry.IsOk()) << retry.GetError().Message();
    EXPECT_EQ(harness.manager->Metrics().current.environmentCount, 1U);
}

TEST(RenderResidencyManager, FailedBrdfUploadRetiresAllEnvironmentTexturesAndAllowsRetry) {
    ResidencyHarness harness;
    const auto textureCreates = harness.device.GetTextureCreateCount();
    // The inert environment uploads six faces for each of its three single-mip cubes,
    // then writes the BRDF staging buffer. Fail that write after the cubes succeed.
    constexpr std::size_t kCubeUploads = 3U * 6U;
    harness.device.SetFailWriteOnCall(harness.device.GetWriteBufferCount() + kCubeUploads + 1U);

    auto failed = harness.manager->GetInertEnvironment(EnvironmentPolicy::AllowNoEnvironment);

    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(failed.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(failed.GetError().Message(), "mock: write buffer failure on call");
    EXPECT_EQ(harness.device.GetCopyBufferToTextureCount(), kCubeUploads);
    EXPECT_EQ(harness.device.GetTextureCreateCount(), textureCreates + 4U);
    EXPECT_EQ(harness.manager->Metrics().current.environmentCount, 0U);
    EXPECT_EQ(harness.manager->Metrics().cumulative.failedRequests, 1U);
    for (const auto& resource : harness.device.CaptureResourceLeakReport().committedResources) {
        EXPECT_FALSE(resource.debugName.starts_with("render_residency_inert_"))
            << resource.debugName;
    }

    auto retry = harness.manager->GetInertEnvironment(EnvironmentPolicy::AllowNoEnvironment);
    ASSERT_TRUE(retry.IsOk()) << retry.GetError().Message();
    EXPECT_EQ(harness.manager->Metrics().current.environmentCount, 1U);
}

TEST(RenderResidencyManager, DefaultConstructedEnvironmentIsRejectedAtResidencyBoundary) {
    ResidencyHarness harness;
    auto brdfTexture = MakeTexture(1, 1, duct::resource::TextureFormat::R16G16_SFloat);
    auto brdf = harness.manager->GetOrUploadTexture(
        Handle<TextureResource>{14, 1}, brdfTexture,
        duct::render_residency::TexturePolicy{

            .colorSpace = duct::resource::MaterialColorSpace::Data,
        });
    ASSERT_TRUE(brdf.IsOk()) << brdf.GetError().Message();

    EnvironmentResource environment;
    const auto textureCreates = harness.device.GetTextureCreateCount();

    auto result = harness.manager->GetOrUploadEnvironment(Handle<EnvironmentResource>{15, 1},
                                                          environment, brdf.Unwrap().get());

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(std::string(result.GetError().Message()).find("envCubemap size must be non-zero"),
              std::string::npos);
    EXPECT_EQ(harness.device.GetTextureCreateCount(), textureCreates);
    EXPECT_EQ(harness.manager->Metrics().current.environmentCount, 0U);
    EXPECT_EQ(harness.manager->Metrics().cumulative.failedRequests, 1U);
}

TEST(RenderResidencyManager, TextureUploadCleanupFailureIsAttachedToPrimaryError) {
    ResidencyHarness harness;
    auto texture = MakeTexture(2, 2);
    const auto handle = Handle<TextureResource>{16, 1};
    const duct::render_residency::TexturePolicy policy{

        .colorSpace = duct::resource::MaterialColorSpace::SRGB,
    };
    harness.device.SetFailNextCopyBufferToTexture(true);
    harness.device.SetFailNextCompletedToken(true);

    auto result = harness.manager->GetOrUploadTexture(handle, texture, policy);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(result.GetError().Message(), "mock: copy buffer to texture failure");
    ASSERT_EQ(result.GetError().RelatedErrors().size(), 1U);
    EXPECT_EQ(result.GetError().RelatedErrors()[0].Code(), ErrorCode::BackendFailure);
    EXPECT_NE(std::string(result.GetError().RelatedErrors()[0].Message())
                  .find("completed token creation failed"),
              std::string::npos);
    EXPECT_EQ(harness.manager->GetTexture(handle, policy), nullptr);
    EXPECT_EQ(harness.manager->Metrics().current.textureCount, 0U);
    EXPECT_EQ(harness.manager->Metrics().cumulative.failedRequests, 1U);
}

TEST(RenderResidencyManager, EnvironmentResidencyOwnsCubemapIrradiancePrefilterAndBrdfRecords) {
    ResidencyHarness harness;
    auto brdfTexture = MakeTexture(1, 1, duct::resource::TextureFormat::R16G16_SFloat);
    auto brdf = harness.manager->GetOrUploadTexture(
        Handle<TextureResource>{6, 1}, brdfTexture,
        duct::render_residency::TexturePolicy{

            .colorSpace = duct::resource::MaterialColorSpace::Data,
        });
    ASSERT_TRUE(brdf.IsOk()) << brdf.GetError().Message();
    const auto brdfSnapshot = brdf.Unwrap().get();
    auto environment = MakeEnvironment();

    auto result = harness.manager->GetOrUploadEnvironment(Handle<EnvironmentResource>{7, 1},
                                                          environment, brdfSnapshot);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& record = result.Unwrap().get();

    EXPECT_TRUE(record.envCubemap.texture.IsValid());
    EXPECT_TRUE(record.irradianceCubemap.texture.IsValid());
    EXPECT_TRUE(record.prefilterCubemap.texture.IsValid());
    EXPECT_EQ(record.brdfLut.texture, brdfSnapshot.texture);
    EXPECT_EQ(record.prefilterCubemap.mipReadiness.size(), environment.GetPrefilterMipLevels());
    EXPECT_EQ(record.maxPrefilterLod, environment.GetMaxPrefilterLod());
    EXPECT_EQ(harness.manager->Metrics().current.environmentCount, 1U);
}

TEST(RenderResidencyManager, RejectsMergedAtlasBeyondDeviceBeforeTextureCreation) {
    using namespace duct;
    ResidencyHarness harness;
    auto limits = harness.device.GetFeatureProfile().limits;
    limits.maxTexture2DDimension = 128;
    harness.device.SetDeviceLimits(limits);
    io::VFS vfs;
    resource::Registry resources(vfs);
    const auto grid =
        resource::MakeIrradianceGrid({{-.5F, -.5F, -.5F}, {.5F, .5F, .5F}}, 2).Unwrap();
    const auto a = resources
                       .RegisterLoaded("/gi/a",
                                       resource::IrradianceVolumeResource{
                                           tests::MakeUniformIrradianceVolume({11, 1}, grid)})
                       .Unwrap();
    const auto b = resources
                       .RegisterLoaded("/gi/b",
                                       resource::IrradianceVolumeResource{
                                           tests::MakeUniformIrradianceVolume({11, 2}, grid)})
                       .Unwrap();
    const std::array inputs{
        render_residency::IrradianceVolumeInput{a, resources.Get(a).Unwrap().get()},
        render_residency::IrradianceVolumeInput{b, resources.Get(b).Unwrap().get()}};
    const auto before = harness.device.GetTextureCreateCount();
    const auto result = harness.manager->GetOrUploadIrradianceVolumes(inputs);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("geometry atlas 112x192 exceeds limit 128"),
              std::string::npos);
    EXPECT_EQ(harness.device.GetTextureCreateCount(), before);
}

TEST(IrradianceSetLayout, LimitIsInclusiveForEveryAtlasAndBothAxes) {
    using namespace duct::render_assets;
    constexpr std::array names{"energy", "geometry", "metadata"};
    for (std::size_t image = 0; image < names.size(); ++image) {
        for (std::size_t axis = 0; axis < 2; ++axis) {
            IrradianceSetLayout layout;
            layout.dimensions[image] = {16384, 16384};
            EXPECT_TRUE(ValidateIrradianceSetLayout(layout, 16384).IsOk());
            layout.dimensions[image][axis] = 16385;
            const auto result = ValidateIrradianceSetLayout(layout, 16384);
            ASSERT_TRUE(result.IsErr());
            EXPECT_NE(result.GetError().Message().find(names[image]), std::string::npos);
            EXPECT_NE(result.GetError().Message().find("limit 16384"), std::string::npos);
        }
    }
}

TEST(RenderResidencyManager, IrradianceCollectionRollsBackReusesAndReleasesAsOneOwner) {
    using namespace duct;
    ResidencyHarness harness;
    io::VFS vfs;
    resource::Registry resources(vfs);
    const auto grid = resource::MakeIrradianceGrid({{-1, -1, -1}, {1, 1, 1}}, 1).Unwrap();
    const auto a =
        resources
            .RegisterLoaded("/gi/global",
                            resource::IrradianceVolumeResource{
                                tests::MakeUniformIrradianceVolume({11, 1}, grid, {4, 4, 4})})
            .Unwrap();
    const auto b = resources
                       .RegisterLoaded("/gi/local",
                                       resource::IrradianceVolumeResource{
                                           tests::MakeUniformIrradianceVolume({11, 2}, grid)})
                       .Unwrap();
    const std::array inputs{
        render_residency::IrradianceVolumeInput{a, resources.Get(a).Unwrap().get()},
        render_residency::IrradianceVolumeInput{b, resources.Get(b).Unwrap().get()}};
    for (int cycle = 0; cycle < 3; ++cycle) {
        auto opened = harness.manager->BeginUploadTransaction();
        ASSERT_TRUE(opened.IsOk());
        auto transaction = std::move(opened).Unwrap();
        auto queued = harness.manager->GetOrUploadIrradianceVolumes(inputs, &transaction);
        ASSERT_TRUE(queued.IsOk());
        const auto texture = queued.Unwrap().get().irradiance.texture;
        ASSERT_EQ(queued.Unwrap().get().layout.regions.size(), 2);
        EXPECT_EQ(harness.manager->Metrics().current.environmentCount, 0);
        ASSERT_TRUE(harness.manager->AbortUploadTransaction(transaction).IsOk());
        EXPECT_TRUE(harness.device.GetTextureDestroyed(texture.index));
        EXPECT_EQ(harness.manager->Metrics().current.residentBytes, 0);
    }
    auto published = harness.manager->GetOrUploadIrradianceVolumes(inputs);
    ASSERT_TRUE(published.IsOk());
    const auto texture = published.Unwrap().get().irradiance.texture;
    const auto bytes = harness.manager->Metrics().current.residentBytes;
    const auto creates = harness.device.GetTextureCreateCount();
    ASSERT_GT(bytes, 0);
    for (int frame = 0; frame < 4; ++frame) {
        auto reused = harness.manager->GetOrUploadIrradianceVolumes(inputs);
        ASSERT_TRUE(reused.IsOk());
        EXPECT_EQ(reused.Unwrap().get().irradiance.texture, texture);
        EXPECT_EQ(harness.device.GetTextureCreateCount(), creates);
        EXPECT_EQ(harness.manager->Metrics().current.residentBytes, bytes);
    }
    ASSERT_TRUE(resources.Unload(b).IsOk());
    EXPECT_EQ(harness.manager->ReleaseUnloadedResources(resources), 1);
    EXPECT_TRUE(resources.IsValid(a));
    EXPECT_TRUE(harness.device.GetTextureDestroyed(texture.index));
    EXPECT_EQ(harness.manager->Metrics().current.residentBytes, 0);
    harness.manager->Shutdown();
    EXPECT_EQ(harness.manager->Metrics().current.residentBytes, 0);
}

TEST(RenderResidencyEviction, WarningEvictsOldestUnusedTextureFirst) {
    ResidencyHarness harness;
    harness.EstablishCompletedFrame();
    const duct::render_residency::TexturePolicy policy{

        .colorSpace = duct::resource::MaterialColorSpace::SRGB,
    };
    const auto handleA = Handle<TextureResource>{90, 1};
    const auto handleB = Handle<TextureResource>{91, 1};
    auto textureA = MakeTexture(2, 2);
    auto textureB = MakeTexture(1, 1);
    auto first = harness.manager->GetOrUploadTexture(handleA, textureA, policy);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    const auto firstGpuTexture = first.Unwrap().get().texture;
    const auto firstBytes = first.Unwrap().get().residentByteSize;

    EXPECT_EQ(harness.manager
                  ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Normal), 100)
                  .Unwrap()
                  .evictionsPerformed,
              0U);
    auto second = harness.manager->GetOrUploadTexture(handleB, textureB, policy);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    const auto secondGpuTexture = second.Unwrap().get().texture;

    auto oldest =
        harness.manager
            ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Warning), 350)
            .Unwrap();
    EXPECT_EQ(oldest.evictionsPerformed, 1U);
    EXPECT_EQ(oldest.evictedBytes, firstBytes);
    EXPECT_EQ(harness.manager->GetTexture(handleA, policy), nullptr);
    ASSERT_NE(harness.manager->GetTexture(handleB, policy), nullptr);
    harness.gpuRuntime->CollectRetired();
    EXPECT_TRUE(harness.device.GetTextureDestroyed(firstGpuTexture.index));
    EXPECT_FALSE(harness.device.GetTextureDestroyed(secondGpuTexture.index));
    EXPECT_EQ(harness.manager->Metrics().cumulative.evictionsPerformed, 1U);
    EXPECT_EQ(harness.manager->Metrics().cumulative.evictedBytes, firstBytes);

    EXPECT_EQ(harness.manager
                  ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Warning), 350)
                  .Unwrap()
                  .evictionsPerformed,
              0U);
    ASSERT_NE(harness.manager->GetTexture(handleB, policy), nullptr);

    auto younger =
        harness.manager
            ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Warning), 400)
            .Unwrap();
    EXPECT_EQ(younger.evictionsPerformed, 1U);
    EXPECT_EQ(harness.manager->GetTexture(handleB, policy), nullptr);
    harness.gpuRuntime->CollectRetired();
    EXPECT_TRUE(harness.device.GetTextureDestroyed(secondGpuTexture.index));
    const auto evictedBytes = harness.manager->Metrics().cumulative.evictedBytes;
    ASSERT_TRUE(harness.manager->GetOrUploadTexture(handleA, textureA, policy).IsOk());
    EXPECT_EQ(harness.manager->Metrics().current.textureCount, 1U);
    EXPECT_EQ(harness.manager->Metrics().cumulative.evictionsPerformed, 2U);
    EXPECT_EQ(harness.manager->Metrics().cumulative.evictedBytes, evictedBytes);
}

TEST(RenderResidencyEviction, RecordsRequestedInTheCurrentFrameAreNotEvicted) {
    ResidencyHarness harness;
    harness.EstablishCompletedFrame();
    const duct::render_residency::TexturePolicy policy{

        .colorSpace = duct::resource::MaterialColorSpace::SRGB,
    };
    const auto handle = Handle<TextureResource>{92, 1};
    auto texture = MakeTexture(2, 2);
    ASSERT_TRUE(harness.manager->GetOrUploadTexture(handle, texture, policy).IsOk());

    EXPECT_EQ(harness.manager
                  ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Normal), 500)
                  .Unwrap()
                  .evictionsPerformed,
              0U);
    ASSERT_TRUE(harness.manager->GetOrUploadTexture(handle, texture, policy).IsOk());

    EXPECT_EQ(harness.manager
                  ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Warning), 500)
                  .Unwrap()
                  .evictionsPerformed,
              0U);
    EXPECT_EQ(harness.manager
                  ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Warning), 799)
                  .Unwrap()
                  .evictionsPerformed,
              0U);
    ASSERT_NE(harness.manager->GetTexture(handle, policy), nullptr);

    EXPECT_EQ(harness.manager
                  ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Warning), 800)
                  .Unwrap()
                  .evictionsPerformed,
              1U);
    EXPECT_EQ(harness.manager->GetTexture(handle, policy), nullptr);
}

TEST(RenderResidencyEviction, PressureLevelsBoundTheEvictionBatch) {
    ResidencyHarness harness;
    harness.EstablishCompletedFrame();
    const duct::render_residency::TexturePolicy policy{

        .colorSpace = duct::resource::MaterialColorSpace::SRGB,
    };
    for (std::uint32_t index = 0; index < 6U; ++index) {
        auto texture = MakeTexture(1, 1);
        auto uploaded = harness.manager->GetOrUploadTexture(
            Handle<TextureResource>{100U + index, 1}, texture, policy);
        ASSERT_TRUE(uploaded.IsOk()) << uploaded.GetError().Message();
    }
    EXPECT_EQ(harness.manager->Metrics().current.textureCount, 6U);

    EXPECT_EQ(harness.manager
                  ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Normal), 1000)
                  .Unwrap()
                  .evictionsPerformed,
              0U);
    EXPECT_EQ(harness.manager->Metrics().current.textureCount, 6U);

    EXPECT_EQ(harness.manager
                  ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Warning), 1000)
                  .Unwrap()
                  .evictionsPerformed,
              1U);
    EXPECT_EQ(harness.manager->Metrics().current.textureCount, 5U);

    EXPECT_EQ(harness.manager
                  ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Critical), 1000)
                  .Unwrap()
                  .evictionsPerformed,
              4U);
    EXPECT_EQ(harness.manager->Metrics().current.textureCount, 1U);

    EXPECT_EQ(
        harness.manager
            ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::OutOfBudget), 1000)
            .Unwrap()
            .evictionsPerformed,
        1U);
    EXPECT_EQ(harness.manager->Metrics().current.textureCount, 0U);
    EXPECT_EQ(harness.manager->Metrics().cumulative.evictionsPerformed, 6U);
    EXPECT_GT(harness.manager->Metrics().cumulative.evictedBytes, 0U);
}

TEST(RenderResidencyEviction, PinnedFallbackTexturesAndInertEnvironmentSurviveEviction) {
    ResidencyHarness harness;
    auto inert = harness.manager->GetInertEnvironment(EnvironmentPolicy::AllowNoEnvironment);
    ASSERT_TRUE(inert.IsOk()) << inert.GetError().Message();
    const auto inertBindGroup = inert.Unwrap().get().bindGroup;
    const auto fallbacks = MakeSlottedFallbackTextures(harness, "eviction_pin");
    const auto albedoHandle = fallbacks.albedo.handle;

    auto outcome =
        harness.manager
            ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Critical), 5000)
            .Unwrap();

    EXPECT_EQ(outcome.evictionsPerformed, 0U);
    EXPECT_EQ(harness.manager->Metrics().current.textureCount, 4U);
    EXPECT_EQ(harness.manager->Metrics().current.environmentCount, 1U);

    auto inertAgain = harness.manager->GetInertEnvironment(EnvironmentPolicy::AllowNoEnvironment);
    ASSERT_TRUE(inertAgain.IsOk()) << inertAgain.GetError().Message();
    EXPECT_EQ(inertAgain.Unwrap().get().bindGroup, inertBindGroup);
    auto albedoAgain = harness.manager->CreateExplicitTextureEntry(
        MakeTexture(1, 1), "eviction_pin_albedo",
        duct::render_residency::TexturePolicy{.colorSpace =
                                                  duct::resource::MaterialColorSpace::SRGB});
    ASSERT_TRUE(albedoAgain.IsOk()) << albedoAgain.GetError().Message();
    EXPECT_EQ(albedoAgain.Unwrap().get().handle, albedoHandle);
}

TEST(RenderResidencyEviction, SharedBrdfLutFollowsEnvironmentLifetime) {
    ResidencyHarness harness;
    harness.EstablishCompletedFrame();
    const duct::render_residency::TexturePolicy brdfPolicy{

        .colorSpace = duct::resource::MaterialColorSpace::Data,
    };
    const auto brdfHandle = Handle<TextureResource>{120, 1};
    auto brdfTexture = MakeTexture(1, 1, duct::resource::TextureFormat::R16G16_SFloat);
    auto brdf = harness.manager->GetOrUploadTexture(brdfHandle, brdfTexture, brdfPolicy);
    ASSERT_TRUE(brdf.IsOk()) << brdf.GetError().Message();
    const auto brdfGpuTexture = brdf.Unwrap().get().texture;

    EXPECT_EQ(harness.manager
                  ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Normal), 200)
                  .Unwrap()
                  .evictionsPerformed,
              0U);
    const auto environmentHandle = Handle<EnvironmentResource>{121, 1};
    auto environment = MakeEnvironment();
    auto environmentEntry = harness.manager->GetOrUploadEnvironment(environmentHandle, environment,
                                                                    brdf.Unwrap().get());
    ASSERT_TRUE(environmentEntry.IsOk()) << environmentEntry.GetError().Message();

    // The shared BRDF LUT is older than the minimum age, but the live environment pins it.
    EXPECT_EQ(harness.manager
                  ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Warning), 400)
                  .Unwrap()
                  .evictionsPerformed,
              0U);
    ASSERT_NE(harness.manager->GetTexture(brdfHandle, brdfPolicy), nullptr);
    EXPECT_EQ(harness.manager->Metrics().current.environmentCount, 1U);

    // The environment reaches the minimum age first and consumes the batch; the BRDF LUT is only
    // evicted once it is unreferenced and a later tick has budget.
    EXPECT_EQ(harness.manager
                  ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Warning), 500)
                  .Unwrap()
                  .evictionsPerformed,
              1U);
    EXPECT_EQ(harness.manager->Metrics().current.environmentCount, 0U);
    ASSERT_NE(harness.manager->GetTexture(brdfHandle, brdfPolicy), nullptr);

    EXPECT_EQ(harness.manager
                  ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Warning), 500)
                  .Unwrap()
                  .evictionsPerformed,
              1U);
    EXPECT_EQ(harness.manager->GetTexture(brdfHandle, brdfPolicy), nullptr);
    harness.gpuRuntime->CollectRetired();
    EXPECT_TRUE(harness.device.GetTextureDestroyed(brdfGpuTexture.index));
}

TEST(RenderResidencyEviction, MaterialEvictionCascadesToItsTexturesOnly) {
    ResidencyHarness harness;
    const duct::render_residency::TexturePolicy albedoPolicy{

        .colorSpace = duct::resource::MaterialColorSpace::SRGB,
    };
    const auto fallbacks = MakeSlottedFallbackTextures(harness, "cascade_fallback");
    const auto oldTextureHandle = Handle<TextureResource>{130, 1};
    const auto liveTextureHandle = Handle<TextureResource>{131, 1};
    auto oldTexture = MakeTexture(1, 1);
    auto liveTexture = MakeTexture(1, 1);
    auto oldAlbedo =
        harness.manager->GetOrUploadTexture(oldTextureHandle, oldTexture, albedoPolicy);
    ASSERT_TRUE(oldAlbedo.IsOk()) << oldAlbedo.GetError().Message();
    auto liveAlbedo =
        harness.manager->GetOrUploadTexture(liveTextureHandle, liveTexture, albedoPolicy);
    ASSERT_TRUE(liveAlbedo.IsOk()) << liveAlbedo.GetError().Message();
    MaterialResource material = duct::render_assets::material::MakeStandardPBRFallbackMaterial();
    const auto oldMaterialHandle = Handle<MaterialResource>{132, 1};
    const auto liveMaterialHandle = Handle<MaterialResource>{133, 1};
    auto oldMaterial = harness.manager->GetOrUploadMaterial(
        oldMaterialHandle, material, oldAlbedo.Unwrap().get(), fallbacks.normal,
        fallbacks.metallicRoughness, fallbacks.emissive, fallbacks.metallicRoughness);
    ASSERT_TRUE(oldMaterial.IsOk()) << oldMaterial.GetError().Message();
    auto liveMaterial = harness.manager->GetOrUploadMaterial(
        liveMaterialHandle, material, liveAlbedo.Unwrap().get(), fallbacks.normal,
        fallbacks.metallicRoughness, fallbacks.emissive, fallbacks.metallicRoughness);
    ASSERT_TRUE(liveMaterial.IsOk()) << liveMaterial.GetError().Message();
    const auto liveRow = liveMaterial.Unwrap().get().indexedRow;

    EXPECT_EQ(harness.manager
                  ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Normal), 250)
                  .Unwrap()
                  .evictionsPerformed,
              0U);
    ASSERT_TRUE(
        harness.manager->GetOrUploadTexture(liveTextureHandle, liveTexture, albedoPolicy).IsOk());
    ASSERT_TRUE(harness.manager
                    ->GetOrUploadMaterial(liveMaterialHandle, material, liveAlbedo.Unwrap().get(),
                                          fallbacks.normal, fallbacks.metallicRoughness,
                                          fallbacks.emissive, fallbacks.metallicRoughness)
                    .IsOk());

    auto outcome =
        harness.manager
            ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Critical), 500)
            .Unwrap();

    // The stale material releases its texture in the same tick; the texture still referenced by
    // the live material is not evicted even though a younger record was requested later.
    EXPECT_EQ(outcome.evictionsPerformed, 2U);
    EXPECT_EQ(harness.manager->GetTexture(oldTextureHandle, albedoPolicy), nullptr);
    ASSERT_NE(harness.manager->GetTexture(liveTextureHandle, albedoPolicy), nullptr);
    EXPECT_EQ(harness.manager->Metrics().current.materialCount, 1U);
    auto liveAgain = harness.manager->GetOrUploadMaterial(
        liveMaterialHandle, material, liveAlbedo.Unwrap().get(), fallbacks.normal,
        fallbacks.metallicRoughness, fallbacks.emissive, fallbacks.metallicRoughness);
    ASSERT_TRUE(liveAgain.IsOk()) << liveAgain.GetError().Message();
    EXPECT_EQ(liveAgain.Unwrap().get().indexedRow, liveRow);
}

TEST(RenderResidencyEviction, EvictedTextureCanBeRequestedAgainWithoutImmediateReEviction) {
    ResidencyHarness harness;
    harness.EstablishCompletedFrame();
    const duct::render_residency::TexturePolicy policy{

        .colorSpace = duct::resource::MaterialColorSpace::SRGB,
    };
    const auto handle = Handle<TextureResource>{140, 1};
    auto texture = MakeTexture(2, 2);
    ASSERT_TRUE(harness.manager->GetOrUploadTexture(handle, texture, policy).IsOk());
    const auto textureCreates = harness.device.GetTextureCreateCount();

    EXPECT_EQ(harness.manager
                  ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Warning), 300)
                  .Unwrap()
                  .evictionsPerformed,
              1U);
    EXPECT_EQ(harness.manager->Metrics().current.textureCount, 0U);
    EXPECT_EQ(harness.manager->GetTexture(handle, policy), nullptr);

    auto refetched = harness.manager->GetOrUploadTexture(handle, texture, policy);
    ASSERT_TRUE(refetched.IsOk()) << refetched.GetError().Message();
    EXPECT_EQ(harness.device.GetTextureCreateCount(), textureCreates + 1U);
    EXPECT_EQ(harness.manager->Metrics().current.textureCount, 1U);
    EXPECT_EQ(harness.manager->Metrics().cumulative.evictionsPerformed, 1U);

    EXPECT_EQ(harness.manager
                  ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Critical), 300)
                  .Unwrap()
                  .evictionsPerformed,
              0U);
    EXPECT_EQ(harness.manager
                  ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Critical), 599)
                  .Unwrap()
                  .evictionsPerformed,
              0U);
    ASSERT_NE(harness.manager->GetTexture(handle, policy), nullptr);
}

TEST(RenderResidencyEviction, DeviceLostSkipsEvictionWithoutDestroyingRecords) {
    ResidencyHarness harness;
    const duct::render_residency::TexturePolicy policy{

        .colorSpace = duct::resource::MaterialColorSpace::SRGB,
    };
    const auto handle = Handle<TextureResource>{150, 1};
    auto texture = MakeTexture(2, 2);
    auto uploaded = harness.manager->GetOrUploadTexture(handle, texture, policy);
    ASSERT_TRUE(uploaded.IsOk()) << uploaded.GetError().Message();
    const auto gpuTexture = uploaded.Unwrap().get().texture;
    auto fallbacks = MakeSlottedFallbackTextures(harness, "lost_sampler");
    auto material = harness.manager->GetOrUploadMaterial(
        Handle<MaterialResource>{151, 1}, MaterialResource{}, fallbacks.albedo, fallbacks.normal,
        fallbacks.metallicRoughness, fallbacks.emissive, fallbacks.metallicRoughness);
    ASSERT_TRUE(material.IsOk()) << material.GetError().Message();
    const auto gpuSampler = harness.MaterialSampler(material.Unwrap().get(), 0);
    const auto progressBefore = harness.device.GetLastSubmittedGpuProgress();

    harness.device.NotifyDeviceLost();
    harness.device.SetFailNextCompletedToken(true);
    auto outcome =
        harness.manager
            ->ApplyMemoryPressure(MakeBudgetSnapshot(GpuMemoryPressureLevel::Critical), 5000)
            .Unwrap();

    EXPECT_EQ(outcome.evictionsPerformed, 0U);
    EXPECT_EQ(outcome.evictedBytes, 0U);
    EXPECT_EQ(harness.manager->Metrics().cumulative.evictionsPerformed, 0U);
    EXPECT_EQ(harness.manager->Metrics().cumulative.deviceLostInvalidationCount, 1U);
    ASSERT_NE(harness.manager->GetTexture(handle, policy), nullptr);
    EXPECT_EQ(harness.manager->GetTexture(handle, policy)->state, State::DeviceLost);
    EXPECT_FALSE(harness.device.GetTextureDestroyed(gpuTexture.index));
    EXPECT_FALSE(harness.device.GetSamplerDestroyed(gpuSampler.index));
    EXPECT_EQ(harness.device.GetLastSubmittedGpuProgress(), progressBefore);
    auto probe = harness.device.IssueCompletedRetirementToken(duct::rhi::GpuQueueClass::Graphics,
                                                              "lost-eviction probe");
    ASSERT_TRUE(probe.IsErr());
}

TEST(RenderResidencyEviction, PressureRetiresAtSubmittedFrontierWithoutRequestingCompletedWork) {
    ResidencyHarness h;
    const auto policy = duct::render_residency::TexturePolicy{
        .colorSpace = duct::resource::MaterialColorSpace::SRGB};
    const auto handle = Handle<TextureResource>{172, 1};
    const auto resident = h.manager->GetOrUploadTexture(handle, MakeTexture(2, 2), policy);
    ASSERT_TRUE(resident.IsOk()) << resident.GetError().Message();
    const auto texture = resident.Unwrap().get().texture;
    const auto previous = h.device.GetLastSubmittedGpuProgress();
    const duct::rhi::GpuProgressValue frontier{previous.value + 1};
    h.device.MarkSubmittedGpuProgressForTest(frontier);
    h.device.SetFailNextCompletedToken(true);
    const auto idleBefore = h.device.GetWaitIdleCount();
    const auto frameWaitsBefore = h.device.GetWaitForFrameCompletionCount();

    auto outcome = h.manager->ApplyMemoryPressure(GpuMemoryPressureLevel::Critical, 300);
    ASSERT_TRUE(outcome.IsOk()) << outcome.GetError().Message();
    EXPECT_EQ(outcome.Unwrap().evictionsPerformed, 1u);
    EXPECT_EQ(h.device.GetLastSubmittedGpuProgress(), frontier);
    EXPECT_EQ(h.device.GetWaitIdleCount(), idleBefore);
    EXPECT_EQ(h.device.GetWaitForFrameCompletionCount(), frameWaitsBefore);
    EXPECT_EQ(h.manager->GetTexture(handle, policy), nullptr);
    h.gpuRuntime->CollectRetired();
    EXPECT_FALSE(h.device.GetTextureDestroyed(texture.index));

    h.device.MarkCompletedGpuProgressForTest(frontier);
    h.gpuRuntime->CollectRetired();
    EXPECT_TRUE(h.device.GetTextureDestroyed(texture.index));
    const auto probe = h.device.IssueCompletedRetirementToken(duct::rhi::GpuQueueClass::Graphics,
                                                              "pressure retirement probe");
    EXPECT_TRUE(probe.IsErr());
}

TEST(RenderResidencyEviction, MissingGraphicsFrontierLeavesCacheAndCountersIntact) {
    ResidencyHarness h;
    const auto policy = duct::render_residency::TexturePolicy{};
    const auto handle = Handle<TextureResource>{173, 1};
    ASSERT_TRUE(h.manager->GetOrUploadTexture(handle, MakeTexture(2, 2), policy).IsOk());
    ASSERT_FALSE(h.device.GetLastSubmittedGpuProgress().IsValid());
    auto outcome = h.manager->ApplyMemoryPressure(GpuMemoryPressureLevel::Critical, 300);
    ASSERT_TRUE(outcome.IsOk()) << outcome.GetError().Message();
    EXPECT_EQ(outcome.Unwrap().evictionsPerformed, 0u);
    EXPECT_EQ(h.manager->Metrics().cumulative.evictionsPerformed, 0u);
    EXPECT_NE(h.manager->GetTexture(handle, policy), nullptr);
}

TEST(RenderResidencyEviction, RecordingReadersPinTheWorkingSetUntilCancellation) {
    ResidencyHarness h;
    h.EstablishCompletedFrame();
    const auto policy = duct::render_residency::TexturePolicy{};
    const auto textureId = Handle<TextureResource>{174, 1};
    ASSERT_TRUE(h.manager->GetOrUploadTexture(textureId, MakeTexture(2, 2), policy).IsOk());
    const auto textures = MakeSlottedFallbackTextures(h, "pressure_readers");
    ASSERT_TRUE(h.manager
                    ->GetOrUploadMaterial(Handle<MaterialResource>{175, 1}, MaterialResource{},
                                          textures.albedo, textures.normal,
                                          textures.metallicRoughness, textures.emissive,
                                          textures.metallicRoughness)
                    .IsOk());
    auto lease = h.gpuRuntime->PrepareIndexedVersion(
        {.frameSlot = 0,
         .framesInFlight = h.device.GetFeatureProfile().limits.indexedTableVersions,
         .frameSerial = 1});
    ASSERT_TRUE(lease.IsOk()) << lease.GetError().Message();
    EXPECT_EQ(h.manager->ApplyMemoryPressure(GpuMemoryPressureLevel::Critical, 300)
                  .Unwrap()
                  .evictionsPerformed,
              0u);
    EXPECT_NE(h.manager->GetTexture(textureId, policy), nullptr);

    h.gpuRuntime->CancelIndexedVersion(std::move(lease).Unwrap());
    EXPECT_EQ(h.manager->ApplyMemoryPressure(GpuMemoryPressureLevel::Critical, 301)
                  .Unwrap()
                  .evictionsPerformed,
              2u);
    EXPECT_EQ(h.manager->GetTexture(textureId, policy), nullptr);
}

TEST(RenderResidencyFutureSeams, AccelerationStructureRecordsCarryScratchAndCompactionMetadata) {
    duct::render_residency::AccelerationStructureRecord blas;
    blas.handle = duct::render_residency::AccelerationStructureHandle{.index = 1, .generation = 3};
    blas.kind = duct::render_residency::AccelerationStructureKind::BottomLevel;
    blas.state = State::Resident;
    blas.memoryDomain = duct::rhi::GpuMemoryDomain::AccelerationStructure;
    blas.scratch.domain = duct::rhi::GpuMemoryDomain::AccelerationStructureScratch;
    blas.scratch.sizeBytes = 4096;
    blas.scratch.buffer = duct::rhi::BufferHandle(7, 1);
    blas.gpuVirtualAddress = duct::rhi::GpuVirtualAddress{.value = 0x100000};
    blas.compaction.state =
        duct::render_residency::AccelerationStructureCompactionState::ReadbackPending;
    blas.compaction.readbackBuffer = duct::rhi::BufferHandle(8, 1);
    blas.compaction.uncompactedSizeBytes = 8192;
    blas.compaction.compactedSizeBytes = 4096;

    duct::render_residency::AccelerationStructureRecord tlas;
    tlas.handle = duct::render_residency::AccelerationStructureHandle{.index = 2, .generation = 1};
    tlas.kind = duct::render_residency::AccelerationStructureKind::TopLevel;
    tlas.memoryDomain = duct::rhi::GpuMemoryDomain::AccelerationStructure;

    EXPECT_TRUE(blas.handle.IsValid());
    EXPECT_EQ(blas.kind, duct::render_residency::AccelerationStructureKind::BottomLevel);
    EXPECT_EQ(tlas.kind, duct::render_residency::AccelerationStructureKind::TopLevel);
    EXPECT_EQ(blas.scratch.domain, duct::rhi::GpuMemoryDomain::AccelerationStructureScratch);
    EXPECT_TRUE(blas.scratch.buffer.IsValid());
    EXPECT_EQ(blas.gpuVirtualAddress.value, 0x100000u);
    EXPECT_EQ(blas.compaction.state,
              duct::render_residency::AccelerationStructureCompactionState::ReadbackPending);
    EXPECT_TRUE(blas.compaction.readbackBuffer.IsValid());
}

TEST(RenderResidencyFutureSeams, TextureCompressionStreamingAndVirtualTextureShapesAreDistinct) {
    duct::render_residency::TextureRecord record;
    record.handle = duct::render_residency::TextureHandle{.index = 4, .generation = 1};
    record.compression.profile = duct::rhi::TextureCompressionProfile::BC;
    record.compression.blockLayout = duct::rhi::TextureBlockLayout{
        .compressed = true,
        .blockWidth = 4,
        .blockHeight = 4,
        .blockDepth = 1,
        .bytesPerBlock = 16,
    };
    record.streamingMipRange = duct::render_residency::TextureStreamingMipRange{
        .residentBaseMip = 2,
        .residentMipCount = 4,
        .requestedBaseMip = 1,
        .requestedMipCount = 5,
    };
    record.virtualTexture = duct::render_residency::VirtualTextureHandle{
        .index = 9,
        .generation = 2,
    };
    record.tiledTexture = duct::render_residency::TiledTextureHandle{
        .index = 10,
        .generation = 2,
    };
    record.sparseBinding = duct::render_residency::SparseTiledTextureBindingRecord{
        .strategy = duct::gpu_runtime::AllocationStrategy::SparseTiledBinding,
        .pageWidth = 128,
        .pageHeight = 128,
        .pageDepth = 1,
        .residentPageCount = 3,
    };

    EXPECT_TRUE(record.compression.blockLayout.compressed);
    EXPECT_EQ(record.compression.profile, duct::rhi::TextureCompressionProfile::BC);
    EXPECT_EQ(record.compression.blockLayout.bytesPerBlock, 16u);
    EXPECT_EQ(record.streamingMipRange.residentBaseMip, 2u);
    EXPECT_EQ(record.streamingMipRange.requestedMipCount, 5u);
    EXPECT_TRUE(record.virtualTexture.IsValid());
    EXPECT_TRUE(record.tiledTexture.IsValid());
    EXPECT_NE(record.virtualTexture.index, record.tiledTexture.index);
    EXPECT_EQ(record.sparseBinding.strategy,
              duct::gpu_runtime::AllocationStrategy::SparseTiledBinding);
    EXPECT_EQ(record.sparseBinding.residentPageCount, 3u);
}

TEST(RenderResidencyFutureSeams, DefragRelocationRecordsDescriptorRebindRequirement) {
    duct::rhi::GpuDefragRelocationRecord relocation{
        .oldBackingBlock = duct::rhi::BackingBlockHandle(1, 4),
        .newBackingBlock = duct::rhi::BackingBlockHandle(2, 1),
        .oldOffset = 4096,
        .newOffset = 8192,
        .bytes = 16384,
        .oldGeneration = 4,
        .newGeneration = 5,
        .descriptorRebindRequired = true,
        .debugName = "relocated material atlas",
    };

    EXPECT_TRUE(relocation.oldBackingBlock.IsValid());
    EXPECT_TRUE(relocation.newBackingBlock.IsValid());
    EXPECT_TRUE(relocation.descriptorRebindRequired);
    EXPECT_EQ(relocation.oldGeneration + 1, relocation.newGeneration);
    EXPECT_EQ(relocation.bytes, 16384u);
}

TEST(RenderResidencyManager, DeviceLostInvalidatesRecordsAndShutdownDestroysInExplicitOrder) {
    ResidencyHarness harness;

    auto mesh = MakeTriangleMesh();
    auto meshResult = harness.manager->GetOrUploadMesh(Handle<MeshResource>{8, 1}, mesh);
    ASSERT_TRUE(meshResult.IsOk()) << meshResult.GetError().Message();
    auto texture = MakeTexture(1, 1);
    auto textureResult = harness.manager->GetOrUploadTexture(
        Handle<TextureResource>{9, 1}, texture,
        duct::render_residency::TexturePolicy{

            .colorSpace = duct::resource::MaterialColorSpace::SRGB,
        });
    ASSERT_TRUE(textureResult.IsOk()) << textureResult.GetError().Message();

    harness.manager->InvalidateForDeviceLost();
    EXPECT_EQ(harness.manager->Metrics().cumulative.deviceLostInvalidationCount, 1U);
    EXPECT_EQ(harness.manager->GetMesh(Handle<MeshResource>{8, 1})->state, State::DeviceLost);
    const duct::render_residency::TexturePolicy texturePolicy{

        .colorSpace = duct::resource::MaterialColorSpace::SRGB,
    };
    EXPECT_EQ(harness.manager->GetTexture(Handle<TextureResource>{9, 1}, texturePolicy)->state,
              State::DeviceLost);
    EXPECT_TRUE(harness.manager->GetOrUploadMesh(Handle<MeshResource>{10, 1}, mesh).IsErr());

    harness.manager->Shutdown();
    const auto& order = harness.manager->LastShutdownDestroyOrder();
    ASSERT_GE(order.size(), 2U);
    EXPECT_EQ(order[0], duct::render_residency::DestroyKind::Environment);
    EXPECT_EQ(order[1], duct::render_residency::DestroyKind::Material);
    EXPECT_EQ(harness.manager->Metrics().current.meshCount, 0U);
    EXPECT_EQ(harness.manager->Metrics().current.textureCount, 0U);
    EXPECT_EQ(harness.manager->Metrics().current.residentBytes, 0U);
}

TEST(RenderResidencyManager, DeviceLostShutdownAbandonsRecordsWithoutDestroyingOnLostDevice) {
    ResidencyHarness harness;

    auto mesh = MakeTriangleMesh();
    auto meshResult = harness.manager->GetOrUploadMesh(Handle<MeshResource>{12, 1}, mesh);
    ASSERT_TRUE(meshResult.IsOk()) << meshResult.GetError().Message();
    const auto vertexBuffer = meshResult.Unwrap().get().vertexBuffer;
    const auto indexBuffer = meshResult.Unwrap().get().indexBuffer;

    auto texture = MakeTexture(1, 1);
    const duct::render_residency::TexturePolicy texturePolicy{

        .colorSpace = duct::resource::MaterialColorSpace::SRGB,
    };
    auto textureResult =
        harness.manager->GetOrUploadTexture(Handle<TextureResource>{13, 1}, texture, texturePolicy);
    ASSERT_TRUE(textureResult.IsOk()) << textureResult.GetError().Message();
    const auto textureHandle = textureResult.Unwrap().get().texture;
    auto fallbacks = MakeSlottedFallbackTextures(harness, "lost_sampler");
    auto material = harness.manager->GetOrUploadMaterial(
        Handle<MaterialResource>{14, 1}, MaterialResource{}, fallbacks.albedo, fallbacks.normal,
        fallbacks.metallicRoughness, fallbacks.emissive, fallbacks.metallicRoughness);
    ASSERT_TRUE(material.IsOk()) << material.GetError().Message();
    const auto samplerHandle = harness.MaterialSampler(material.Unwrap().get(), 0);

    harness.device.NotifyDeviceLost();
    harness.manager->Shutdown();

    // The lost shutdown routes through InvalidateForDeviceLost and then abandons the generation:
    // no completion token and no Destroy* on the lost device, records dropped.
    EXPECT_EQ(harness.manager->Metrics().cumulative.deviceLostInvalidationCount, 1U);
    EXPECT_FALSE(harness.device.GetBufferDestroyed(vertexBuffer.index));
    EXPECT_FALSE(harness.device.GetBufferDestroyed(indexBuffer.index));
    EXPECT_FALSE(harness.device.GetTextureDestroyed(textureHandle.index));
    EXPECT_FALSE(harness.device.GetSamplerDestroyed(samplerHandle.index));
    EXPECT_EQ(harness.manager->Metrics().current.residentBytes, 0U);
}

TEST(RenderResidencyManager, ReleaseUnloadedResourcesDropsRecordsOfUnloadedHandles) {
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    auto firstRegistered =
        resources.RegisterLoaded<MeshResource>("/residency/first.mesh", MakeTriangleMesh());
    auto secondRegistered =
        resources.RegisterLoaded<MeshResource>("/residency/second.mesh", MakeTriangleMesh());
    ASSERT_TRUE(firstRegistered.IsOk()) << firstRegistered.GetError().Message();
    ASSERT_TRUE(secondRegistered.IsOk()) << secondRegistered.GetError().Message();
    const auto first = firstRegistered.Unwrap();
    const auto second = secondRegistered.Unwrap();
    auto firstMesh = resources.Get(first);
    auto secondMesh = resources.Get(second);
    ASSERT_TRUE(firstMesh.IsOk());
    ASSERT_TRUE(secondMesh.IsOk());

    ResidencyHarness harness;
    auto uploadedFirst = harness.manager->GetOrUploadMesh(first, firstMesh.Unwrap().get());
    auto uploadedSecond = harness.manager->GetOrUploadMesh(second, secondMesh.Unwrap().get());
    ASSERT_TRUE(uploadedFirst.IsOk()) << uploadedFirst.GetError().Message();
    ASSERT_TRUE(uploadedSecond.IsOk()) << uploadedSecond.GetError().Message();
    const auto vertexBuffer = uploadedFirst.Unwrap().get().vertexBuffer;
    const auto indexBuffer = uploadedFirst.Unwrap().get().indexBuffer;
    ASSERT_TRUE(resources.Unload(first).IsOk());

    EXPECT_EQ(harness.manager->ReleaseUnloadedResources(resources), 1U);
    EXPECT_EQ(harness.manager->GetMesh(first), nullptr);
    EXPECT_NE(harness.manager->GetMesh(second), nullptr);
    EXPECT_TRUE(harness.device.GetBufferDestroyed(vertexBuffer.index));
    EXPECT_TRUE(harness.device.GetBufferDestroyed(indexBuffer.index));
    EXPECT_EQ(harness.manager->Metrics().cumulative.unloadedResourceReleases, 1U);

    harness.manager->Shutdown();
    EXPECT_TRUE(harness.device.GetBufferDestroyed(vertexBuffer.index));
    EXPECT_TRUE(harness.device.GetBufferDestroyed(indexBuffer.index));
}

TEST(RenderResidencyManager, ReleaseUnloadedResourcesSkipsWhenNothingWasUnloaded) {
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    ResidencyHarness harness;
    auto mesh = MakeTriangleMesh();
    const auto handle = Handle<MeshResource>{1, 1};
    ASSERT_TRUE(harness.manager->GetOrUploadMesh(handle, mesh).IsOk());
    EXPECT_EQ(harness.manager->ReleaseUnloadedResources(resources), 0U);
    EXPECT_EQ(harness.manager->ReleaseUnloadedResources(resources), 0U);
    EXPECT_NE(harness.manager->GetMesh(handle), nullptr);
    EXPECT_EQ(harness.manager->Metrics().current.meshCount, 1U);
}

TEST(RenderResidencyManager, ReleaseUnloadedResourcesDropsMaterialsUsingUnloadedTexture) {
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    auto texture = MakeTexture(1, 1);
    auto textureRegistered =
        resources.RegisterLoaded<TextureResource>("/residency/albedo.tex", std::move(texture));
    auto materialRegistered = resources.RegisterLoaded<MaterialResource>(
        "/residency/surface.mat", MaterialResource({0.2F, 0.3F, 0.4F, 1.0F}, 0.0F, 0.5F));
    ASSERT_TRUE(textureRegistered.IsOk()) << textureRegistered.GetError().Message();
    ASSERT_TRUE(materialRegistered.IsOk()) << materialRegistered.GetError().Message();
    const auto textureHandle = textureRegistered.Unwrap();
    const auto materialHandle = materialRegistered.Unwrap();
    auto textureResource = resources.Get(textureHandle);
    auto materialResource = resources.Get(materialHandle);
    ASSERT_TRUE(textureResource.IsOk());
    ASSERT_TRUE(materialResource.IsOk());

    ResidencyHarness harness;
    const duct::render_residency::TexturePolicy policy{

        .colorSpace = duct::resource::MaterialColorSpace::SRGB,
    };
    auto uploadedTexture =
        harness.manager->GetOrUploadTexture(textureHandle, textureResource.Unwrap().get(), policy);
    ASSERT_TRUE(uploadedTexture.IsOk()) << uploadedTexture.GetError().Message();
    const auto uploaded = uploadedTexture.Unwrap().get();
    const auto fallbacks = MakeSlottedFallbackTextures(harness, "unloaded_texture");
    auto uploadedMaterial = harness.manager->GetOrUploadMaterial(
        materialHandle, materialResource.Unwrap().get(), uploaded, fallbacks.normal,
        fallbacks.metallicRoughness, fallbacks.emissive, fallbacks.metallicRoughness);
    ASSERT_TRUE(uploadedMaterial.IsOk()) << uploadedMaterial.GetError().Message();
    const auto before = harness.manager->Metrics().current;
    ASSERT_TRUE(resources.Unload(textureHandle).IsOk());

    EXPECT_EQ(harness.manager->ReleaseUnloadedResources(resources), 2U);
    EXPECT_EQ(harness.manager->GetTexture(textureHandle, policy), nullptr);
    EXPECT_EQ(harness.manager->Metrics().current.materialCount, before.materialCount - 1U);
    EXPECT_EQ(harness.manager->Metrics().current.textureCount, before.textureCount - 1U);
    EXPECT_FALSE(harness.device.GetTextureDestroyed(fallbacks.albedo.texture.index));
    EXPECT_EQ(harness.manager->Metrics().cumulative.unloadedResourceReleases, 2U);
}

TEST(RenderResidencyManager, NonCopyableNonMovable) {
    static_assert(!std::is_copy_constructible_v<Manager>);
    static_assert(!std::is_copy_assignable_v<Manager>);
    static_assert(!std::is_move_constructible_v<Manager>);
    static_assert(!std::is_move_assignable_v<Manager>);
}

TEST(RenderResidencyManager, TextureUploadsEveryMipWithoutOwningSampler) {
    ResidencyHarness h;
    TextureResource texture(4, 4, duct::resource::TextureFormat::R8G8B8A8_UNorm,
                            std::vector<std::byte>(84, std::byte{127}), 3);
    auto result =
        h.manager->GetOrUploadTexture(Handle<TextureResource>{401, 1}, texture,
                                      {.colorSpace = duct::resource::MaterialColorSpace::Data});
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& record = result.Unwrap().get();
    EXPECT_EQ(record.mipLevels, 3U);
    EXPECT_EQ(h.device.GetTextureDesc(record.texture).mipLevels, 3U);
    EXPECT_EQ(h.device.GetCopyBufferToTextureCount(), 3U);
    ASSERT_EQ(record.mipReadiness.size(), 3U);
    for (const auto& mip : record.mipReadiness)
        EXPECT_TRUE(mip.resident);
    EXPECT_EQ(h.device.GetSamplerCreateCount(), 0U);
}

TEST(RenderResidencyManager, MaterialSamplerPreservesExplicitFilterAndCachesEffectiveAnisotropy) {
    ResidencyHarness h;
    auto limits = h.device.GetFeatureProfile().limits;
    limits.maxSamplerAnisotropy = 16;
    h.device.SetDeviceLimits(limits);
    auto textures = MakeSlottedFallbackTextures(h, "sampler");
    duct::resource::MaterialTextureSlots slots;
    auto& sampler = slots.baseColorMap.sampling.sampler;
    sampler.minFilter = duct::resource::TextureMinFilter::Linear;
    sampler.wrapU = duct::resource::TextureWrap::Mirror;
    sampler.wrapV = duct::resource::TextureWrap::Clamp;
    MaterialResource material({1, 1, 1, 1}, 0, 0.5F, 1, {}, slots);
    auto first = h.manager->GetOrUploadMaterial(
        Handle<MaterialResource>{402, 1}, material, textures.albedo, textures.normal,
        textures.metallicRoughness, textures.emissive, textures.metallicRoughness);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    const auto& record = first.Unwrap().get();
    const auto& explicitDesc = h.device.GetSamplerDesc(h.MaterialSampler(record, 0));
    EXPECT_EQ(explicitDesc.maxLod, 0);
    EXPECT_EQ(explicitDesc.maxAnisotropy, 1);
    EXPECT_EQ(explicitDesc.addressU, duct::rhi::AddressMode::MirroredRepeat);
    EXPECT_EQ(explicitDesc.addressV, duct::rhi::AddressMode::ClampToEdge);
    const auto& defaultDesc = h.device.GetSamplerDesc(h.MaterialSampler(record, 1));
    EXPECT_EQ(defaultDesc.mipFilter, duct::rhi::FilterMode::Linear);
    EXPECT_EQ(defaultDesc.maxLod, 1);
    EXPECT_EQ(defaultDesc.maxAnisotropy, 16);
    EXPECT_EQ(record.indexedSamplers[1], record.indexedSamplers[2]);
    EXPECT_EQ(record.indexedSamplers[1], record.indexedSamplers[3]);
    EXPECT_EQ(record.indexedSamplers[1], record.indexedSamplers[4]);
    EXPECT_EQ(h.device.GetSamplerCreateCount(), 2U);
    auto second = h.manager->GetOrUploadMaterial(
        Handle<MaterialResource>{403, 1}, material, textures.albedo, textures.normal,
        textures.metallicRoughness, textures.emissive, textures.metallicRoughness);
    ASSERT_TRUE(second.IsOk());
    EXPECT_EQ(second.Unwrap().get().indexedSamplers, record.indexedSamplers);
    EXPECT_EQ(h.device.GetSamplerCreateCount(), 2U);
    limits.maxSamplerAnisotropy = 8;
    h.device.SetDeviceLimits(limits);
    auto third = h.manager->GetOrUploadMaterial(
        Handle<MaterialResource>{404, 1}, material, textures.albedo, textures.normal,
        textures.metallicRoughness, textures.emissive, textures.metallicRoughness);
    ASSERT_TRUE(third.IsOk());
    EXPECT_NE(third.Unwrap().get().indexedSamplers[1], record.indexedSamplers[1]);
    EXPECT_EQ(h.device.GetSamplerDesc(h.MaterialSampler(third.Unwrap().get(), 1)).maxAnisotropy, 8);
    EXPECT_EQ(h.device.GetSamplerCreateCount(), 3U);
}

TEST(RenderResidencyManager, NearestMipFiltersDoNotEnableAnisotropy) {
    ResidencyHarness h;
    auto limits = h.device.GetFeatureProfile().limits;
    limits.maxSamplerAnisotropy = 16;
    h.device.SetDeviceLimits(limits);
    auto textures = MakeSlottedFallbackTextures(h, "nearest_sampler");
    duct::resource::MaterialTextureSlots slots;
    slots.baseColorMap.sampling.sampler.minFilter = duct::resource::TextureMinFilter::Nearest;
    slots.normalMap.sampling.sampler.minFilter =
        duct::resource::TextureMinFilter::NearestMipmapNearest;
    slots.metallicRoughnessMap.sampling.sampler.minFilter =
        duct::resource::TextureMinFilter::LinearMipmapNearest;
    MaterialResource material({1, 1, 1, 1}, 0, 0.5F, 1, {}, slots);
    auto result = h.manager->GetOrUploadMaterial(
        Handle<MaterialResource>{405, 1}, material, textures.albedo, textures.normal,
        textures.metallicRoughness, textures.emissive, textures.metallicRoughness);
    ASSERT_TRUE(result.IsOk());
    for (std::size_t i = 0; i < 3; ++i) {
        const auto& desc = h.device.GetSamplerDesc(h.MaterialSampler(result.Unwrap().get(), i));
        EXPECT_EQ(desc.maxAnisotropy, 1);
        EXPECT_EQ(desc.mipFilter, duct::rhi::FilterMode::Nearest);
    }
}

TEST(RenderResidencyManager, MixedNearestFiltersKeepLinearMipWithoutAnisotropy) {
    ResidencyHarness h;
    auto limits = h.device.GetFeatureProfile().limits;
    limits.maxSamplerAnisotropy = 16;
    h.device.SetDeviceLimits(limits);
    auto textures = MakeSlottedFallbackTextures(h, "mixed_nearest_sampler");
    duct::resource::MaterialTextureSlots slots;
    slots.baseColorMap.sampling.sampler.minFilter =
        duct::resource::TextureMinFilter::NearestMipmapLinear;
    slots.normalMap.sampling.sampler.minFilter =
        duct::resource::TextureMinFilter::LinearMipmapLinear;
    slots.normalMap.sampling.sampler.magFilter = duct::resource::TextureFilter::Nearest;
    MaterialResource material({1, 1, 1, 1}, 0, 0.5F, 1, {}, slots);
    auto result = h.manager->GetOrUploadMaterial(
        Handle<MaterialResource>{407, 1}, material, textures.albedo, textures.normal,
        textures.metallicRoughness, textures.emissive, textures.metallicRoughness);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& minNearest = h.device.GetSamplerDesc(h.MaterialSampler(result.Unwrap().get(), 0));
    EXPECT_EQ(minNearest.minFilter, duct::rhi::FilterMode::Nearest);
    EXPECT_EQ(minNearest.magFilter, duct::rhi::FilterMode::Linear);
    EXPECT_EQ(minNearest.mipFilter, duct::rhi::FilterMode::Linear);
    EXPECT_FLOAT_EQ(minNearest.maxAnisotropy, 1);
    const auto& magNearest = h.device.GetSamplerDesc(h.MaterialSampler(result.Unwrap().get(), 1));
    EXPECT_EQ(magNearest.minFilter, duct::rhi::FilterMode::Linear);
    EXPECT_EQ(magNearest.magFilter, duct::rhi::FilterMode::Nearest);
    EXPECT_EQ(magNearest.mipFilter, duct::rhi::FilterMode::Linear);
    EXPECT_FLOAT_EQ(magNearest.maxAnisotropy, 1);
}

TEST(RenderResidencyManager, MaterialSamplerFailureDoesNotPublishOrRequestRetirement) {
    ResidencyHarness h;
    auto textures = MakeSlottedFallbackTextures(h, "sampler_failure");
    h.device.SetFailNextCreateSampler(true);
    h.device.SetFailNextCompletedToken(true);
    auto result = h.manager->GetOrUploadMaterial(
        Handle<MaterialResource>{406, 1}, MaterialResource{}, textures.albedo, textures.normal,
        textures.metallicRoughness, textures.emissive, textures.metallicRoughness);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(result.GetError().Message(), "mock");
    EXPECT_TRUE(result.GetError().RelatedErrors().empty());
    // The first sampler failed before a native material object or table row was allocated.
    const auto retirement =
        h.device.IssueCompletedRetirementToken(duct::rhi::GpuQueueClass::Graphics, 0);
    ASSERT_TRUE(retirement.IsErr());
    EXPECT_EQ(retirement.GetError().Code(), ErrorCode::BackendFailure);
    EXPECT_NE(retirement.GetError().Message().find("completed token creation failed"),
              std::string_view::npos);
    EXPECT_EQ(h.manager->Metrics().current.materialCount, 0U);
    EXPECT_EQ(h.manager->Metrics().cumulative.failedRequests, 1U);
}

TEST(RenderResidencyManager, MissingBcCapabilityFailsBeforeAllocatingTexture) {
    ResidencyHarness harness;
    TextureResource texture(4, 4, duct::resource::TextureFormat::BC7_UNorm,
                            std::vector<std::byte>(16));
    auto uploaded = harness.manager->CreateExplicitTextureEntry(
        texture, "Content/bc_fixture.ducttex",
        {.colorSpace = duct::resource::MaterialColorSpace::Linear});
    ASSERT_TRUE(uploaded.IsErr());
    EXPECT_NE(uploaded.GetError().Message().find("BC7_UNorm"), std::string_view::npos);
    EXPECT_NE(uploaded.GetError().Message().find("Content/bc_fixture.ducttex"),
              std::string_view::npos);
    EXPECT_EQ(harness.manager->Metrics().current.textureCount, 0U);
}

TEST(RenderResidencyManager, CompressedTextureRetainsItsFormatAndBlockMetadata) {
    ResidencyHarness harness;
    harness.device.SetTextureCompressionSupport(true);
    TextureResource texture(4, 4, duct::resource::TextureFormat::BC7_SRGB,
                            std::vector<std::byte>(48), 3);
    auto uploaded = harness.manager->CreateExplicitTextureEntry(
        texture, "Content/bc_fixture.ducttex",
        {.colorSpace = duct::resource::MaterialColorSpace::Linear});
    ASSERT_TRUE(uploaded.IsOk()) << uploaded.GetError().Message();
    const auto& record = uploaded.Unwrap().get();
    EXPECT_EQ(record.residentByteSize, 48U);
    EXPECT_EQ(record.compression.profile, duct::rhi::TextureCompressionProfile::BC);
    EXPECT_EQ(record.compression.blockLayout.bytesPerBlock, 16U);
    EXPECT_EQ(record.mipLevels, 3U);
    EXPECT_EQ(harness.device.GetTextureInfo(record.texture).Unwrap().format,
              duct::rhi::Format::BC7_SRGB);
}

TEST(RenderResidencyManager, CompressedEnvironmentUsesBlocksAndRequiresFormatCapability) {
    ResidencyHarness h;
    auto brdfTexture = MakeTexture(1, 1, duct::resource::TextureFormat::R16G16_SFloat);
    auto brdf = h.manager->GetOrUploadTexture(Handle<TextureResource>{901, 1}, brdfTexture, {});
    ASSERT_TRUE(brdf.IsOk());
    duct::resource::EnvironmentResourceDesc desc;
    desc.envCubemapSize = desc.prefilterSize = 4;
    desc.envCubemapMipLevels = desc.prefilterMipLevels = 3;
    desc.irradianceSize = 1;
    desc.maxPrefilterLod = 2;
    desc.envCubemapFormat = desc.prefilterFormat = duct::resource::TextureFormat::BC6H_UFloat;
    desc.envCubemapPixels.assign(288, std::byte{0});
    desc.prefilterPixels.assign(288, std::byte{0});
    desc.irradiancePixels.assign(48, std::byte{0});
    auto environment = duct::resource::CreateEnvironmentResource(std::move(desc));
    ASSERT_TRUE(environment.IsOk());
    h.device.SetTextureCompressionSupport(false);
    auto rejected = h.manager->GetOrUploadEnvironment(Handle<EnvironmentResource>{902, 1},
                                                      environment.Unwrap(), brdf.Unwrap().get());
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_NE(rejected.GetError().Message().find("BC6H_UFloat"), std::string_view::npos);
    EXPECT_NE(rejected.GetError().Message().find("sampled"), std::string_view::npos);
    EXPECT_NE(rejected.GetError().Message().find("render_residency_environment_env"),
              std::string_view::npos);
    EXPECT_EQ(h.manager->Metrics().current.environmentCount, 0U);
    h.device.SetTextureCompressionSupport(true);
    const auto copies = h.device.GetCopyBufferToTextureCount();
    auto uploaded = h.manager->GetOrUploadEnvironment(Handle<EnvironmentResource>{902, 1},
                                                      environment.Unwrap(), brdf.Unwrap().get());
    ASSERT_TRUE(uploaded.IsOk()) << duct::FormatError(uploaded.GetError());
    const auto& record = uploaded.Unwrap().get();
    EXPECT_EQ(h.device.GetTextureDesc(record.envCubemap.texture).format,
              duct::rhi::Format::BC6H_UFloat);
    EXPECT_EQ(h.device.GetTextureDesc(record.irradianceCubemap.texture).format,
              duct::rhi::Format::R16G16B16A16_SFloat);
    EXPECT_EQ(h.device.GetTextureDesc(record.prefilterCubemap.texture).format,
              duct::rhi::Format::BC6H_UFloat);
    EXPECT_EQ(h.device.GetCopyBufferToTextureCount() - copies, 18U + 6U + 18U);
    EXPECT_EQ(h.manager->Metrics().current.environmentBytes, record.residentByteSize);
    EXPECT_GE(record.residentByteSize, 624U);
    EXPECT_LE(record.residentByteSize, 624U + 256U);
}
