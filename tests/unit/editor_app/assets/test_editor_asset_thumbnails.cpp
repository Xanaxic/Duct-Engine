#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/product/editor_texture_thumbnail.h"
#include "editor-app/app/render/editor_asset_thumbnails.h"
#include "editor-app/app/render/editor_product_ui_host.h"
#include "editor-app/app/render/editor_thumbnail_preview.h"
#include "editor_box_resource_test_support.h"
#include "engine/core/io/atomic_file.h"
#include "engine/ecs/world.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/rendering/mock_rhi_device.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_importer/project_asset_import.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <semaphore>
#include <thread>

namespace duct::editor {
namespace {
class EditorAssetThumbnails : public testing::Test {
  protected:
    void SetUp() override {
        auto platform = platform::Platform::Create({.appName = "Thumbnail scheduling"});
        ASSERT_TRUE(platform.IsOk());
        platform_.emplace(std::move(platform).Unwrap());
        auto window = platform_->CreateWindow(
            {.title = "Thumbnail scheduling",
             .width = 640,
             .height = 480,
             .surfaceIntent = platform::WindowSurfaceIntent::NativeHandleOnly,
             .initialVisibility = platform::WindowInitialVisibility::Deferred});
        ASSERT_TRUE(window.IsOk());
        window_.emplace(std::move(window).Unwrap());
        device_.SetBackend(rhi::Backend::D3D12);
        device_.EnableIndexedMaterials();
        device_.SetPrimaryPresentationTarget(640, 480, rhi::Format::B8G8R8A8_UNorm, window_->Id());
        ASSERT_TRUE(resources_.Initialize().IsOk());
        ASSERT_TRUE(jobs_.Initialize({.workerCount = 1}).IsOk());
        auto gpu = gpu_runtime::Runtime::Create({.device = &device_});
        ASSERT_TRUE(gpu.IsOk());
        gpu_.emplace(std::move(gpu).Unwrap());
        auto shaders = shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
        ASSERT_TRUE(shaders.IsOk());
        shaders_.emplace(std::move(shaders).Unwrap());
        ASSERT_TRUE(
            pipelines_.Register(render_pipeline_forward_runtime::CreateForwardRuntimeProvider())
                .IsOk());
        render_runtime::CreateDesc desc{.shaderLibrary = *shaders_};
        desc.pipelineId = render_pipeline_forward::kRenderPipelineId;
        desc.pipelineRegistry = &pipelines_;
        desc.context = {.rhiDevice = &device_,
                        .primaryPresentationTarget = device_.PrimaryPresentationTarget(),
                        .gpuRuntime = &*gpu_,
                        .vfs = &resources_.vfs,
                        .assetRegistry = &resources_.assets,
                        .resourceRegistry = &resources_.resources,
                        .world = &world_,
                        .sceneWorld = &scene_,
                        .computeWorldTransforms = &transforms_,
                        .jobSystem = &jobs_};
        desc.options.output = render_runtime::ViewportOutput::ViewportTexture;
        desc.options.environmentPolicy = render_runtime::EnvironmentPolicy::AllowNoEnvironment;
        auto runtime = render_runtime::Instance::Create(desc);
        ASSERT_TRUE(runtime.IsOk()) << FormatError(runtime.GetError());
        runtime_ = std::move(runtime).Unwrap();
        auto lifecycle =
            render::FrameLifecycle::Create({.framesInFlight = {2, 1}, .ownerToken = {1}});
        ASSERT_TRUE(lifecycle.IsOk());
        lifecycle_.emplace(std::move(lifecycle).Unwrap());
        ASSERT_TRUE(runtime_->BindFrameLifecycle(*lifecycle_).IsOk());
        engine_ = {.platform = &*platform_,
                   .window = &*window_,
                   .primaryWindowId = window_->Id(),
                   .rhiDevice = &device_,
                   .primaryPresentationTarget = device_.PrimaryPresentationTarget()};
        resources_.Bind(engine_);
        ASSERT_TRUE(host_
                        .Initialize(engine_, {.shaderDir = DUCT_SHADER_DIR,
                                              .framesInFlight = 2,
                                              .ownerName = "Thumbnail scheduling"})
                        .IsOk());
        ASSERT_TRUE(thumbnails_.Initialize(device_, host_, jobs_, 2, *shaders_, *runtime_).IsOk());
        snapshot_ = std::make_shared<ProjectAssetSnapshot>();
        for (const bool material : {false, true}) {
            const auto asset = material ? scene_renderer::kEditorBoxMaterialAssetId
                                        : scene_renderer::kEditorBoxMeshAssetId;
            snapshot_->catalog.assets.push_back(
                {.sourcePath = "Content/box.gltf",
                 .assetId = asset,
                 .artifactState = asset_database::AssetArtifactState::Recorded,
                 .artifact = asset_database::AssetDatabaseEntry{
                     .assetId = asset,
                     .kind = material ? duct::resource::asset_kind_ids::kMaterial
                                      : duct::resource::asset_kind_ids::kMesh,
                     .latestOutputPath = "unused",
                     .artifactId = {1, material ? 2ULL : 1ULL}}});
        }
        ASSERT_TRUE(thumbnails_.Prepare(snapshot_).IsOk());
        visible_ = {"asset:" + core::FormatGuid(scene_renderer::kEditorBoxMeshAssetId)};
        ASSERT_TRUE(thumbnails_.ObserveVisible(visible_).IsOk());
    }
    void TearDown() override {
        if (runtime_) {
            EXPECT_TRUE(thumbnails_.ShutdownAfterDrain(host_, false).IsOk());
            EXPECT_TRUE(host_.ShutdownAfterDrain(engine_).IsOk());
            runtime_->Shutdown();
            runtime_.reset();
        }
        EXPECT_TRUE(jobs_.Shutdown().IsOk());
    }
    auto Request() -> Result<std::optional<render_runtime::ViewRequest>> {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        do {
            auto result = thumbnails_.PreparePreview(resources_.resources, resources_.assets,
                                                     render::FrameKind::SceneWithUiComposite, {});
            if (result.IsErr() || result.Unwrap() ||
                thumbnails_.Lookup(visible_.front()).state ==
                    asset_browser::ThumbnailState::Unavailable)
                return result;
            std::this_thread::yield();
        } while (std::chrono::steady_clock::now() < deadline);
        return Result<std::optional<render_runtime::ViewRequest>>::Err(
            ErrorCode::InvalidState, "Thumbnail worker did not complete", ErrorSubsystem::Editor);
    }
    void ImportTexturedProject(std::uint32_t extent = 1) {
        auto created = tests::TempDir::Create("thumbnail_project");
        ASSERT_TRUE(created.IsOk());
        projectDirectory_.emplace(std::move(created).Unwrap());
        const auto source = projectDirectory_->Subpath("Content/mesh.gltf");
        const std::string json = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
          "nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0}]}],
          "buffers":[{"uri":"mesh.bin","byteLength":48}],
          "bufferViews":[{"buffer":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":12}],
          "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,0,1]},
          {"bufferView":1,"componentType":5125,"count":3,"type":"SCALAR"}],
          "materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}],
          "textures":[{"source":0}],"images":[{"uri":"albedo.bmp"}]})";
        ASSERT_TRUE(io::WriteTextFileAtomic(source, json).IsOk());
        std::array<std::byte, 48> mesh{};
        const float one = 1;
        std::memcpy(mesh.data() + 12, &one, sizeof(one));
        std::memcpy(mesh.data() + 32, &one, sizeof(one));
        mesh[40] = std::byte{1};
        mesh[44] = std::byte{2};
        ASSERT_TRUE(
            io::WriteBinaryFileAtomic(projectDirectory_->Subpath("Content/mesh.bin"), mesh).IsOk());
        const auto rowBytes = (extent * 3 + 3) / 4 * 4;
        std::vector<std::byte> bmp(54 + static_cast<std::size_t>(rowBytes) * extent);
        const auto put32 = [&](std::size_t offset, std::uint32_t value) {
            for (unsigned i = 0; i < 4; ++i)
                bmp[offset + i] = std::byte{static_cast<unsigned char>(value >> (i * 8))};
        };
        bmp[0] = std::byte{'B'};
        bmp[1] = std::byte{'M'};
        put32(2, static_cast<std::uint32_t>(bmp.size()));
        put32(10, 54);
        put32(14, 40);
        put32(18, extent);
        put32(22, extent);
        bmp[26] = std::byte{1};
        bmp[28] = std::byte{24};
        for (std::uint32_t y = 0; y < extent; ++y)
            for (std::uint32_t x = 0; x < extent; ++x) {
                const auto offset = 54 + static_cast<std::size_t>(y) * rowBytes + x * 3;
                bmp[offset] = std::byte{64};
                bmp[offset + 1] = std::byte{32};
                bmp[offset + 2] = std::byte{16};
            }
        ASSERT_TRUE(io::WriteBinaryFileAtomic(projectDirectory_->Subpath("Content/albedo.bmp"), bmp)
                        .IsOk());
        std::atomic_bool cancelled{false};
        auto imported = asset_importer::ImportProjectAsset(
            {projectDirectory_->Path(), "Content/mesh.gltf", "Generated/mesh.ductmesh"}, cancelled);
        ASSERT_TRUE(imported.IsOk()) << FormatError(imported.GetError());
        auto catalog = asset_database::QueryAssets(
            {projectDirectory_->Path(), projectDirectory_->Subpath("Content")}, cancelled);
        ASSERT_TRUE(catalog.IsOk()) << FormatError(catalog.GetError());
        snapshot_ = std::make_shared<ProjectAssetSnapshot>();
        snapshot_->catalog = std::move(catalog).Unwrap();
        ASSERT_TRUE(resources_.vfs.Mount({"/thumbnail", projectDirectory_->Path()}).IsOk());
        for (const auto& record : snapshot_->catalog.assets) {
            if (!record.artifact)
                continue;
            const auto& artifact = *record.artifact;
            ASSERT_TRUE(resources_.assets
                            .RegisterAsset(artifact.assetId,
                                           "/thumbnail/" + artifact.latestOutputPath,
                                           resource::TypeHash(artifact.typeName))
                            .IsOk());
            if (artifact.kind == duct::resource::asset_kind_ids::kMesh)
                visible_ = {"asset:" + core::FormatGuid(artifact.assetId)};
        }
        ASSERT_TRUE(thumbnails_.Prepare(snapshot_).IsOk());
        ASSERT_TRUE(thumbnails_.ObserveVisible(visible_).IsOk());
    }
    std::optional<tests::TempDir> projectDirectory_;
    std::optional<platform::Platform> platform_;
    std::optional<platform::Window> window_;
    tests::rendering::MockDevice device_;
    test_support::BoxResourceHarness resources_;
    jobs::JobSystem jobs_;
    ecs::World world_;
    scene::World scene_{world_};
    scene::ComputeWorldTransforms transforms_{world_};
    std::optional<gpu_runtime::Runtime> gpu_;
    std::optional<shader::Library> shaders_;
    render_runtime::PipelineRegistry pipelines_;
    std::optional<render::FrameLifecycle> lifecycle_;
    std::unique_ptr<render_runtime::Instance> runtime_;
    app::EngineContext engine_;
    ProductUiHost host_;
    AssetThumbnails thumbnails_;
    std::shared_ptr<ProjectAssetSnapshot> snapshot_;
    std::vector<std::string> visible_;
};

TEST_F(EditorAssetThumbnails, FourViewportOutputsAndPreviewWaitForCompleteBeforeWritingAtlas) {
    for (const bool complete : {false, true}) {
        auto prepared = Request();
        ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
        ASSERT_TRUE(prepared.Unwrap());
        auto preview = *prepared.Unwrap();
        EXPECT_EQ(preview.outputId, ThumbnailPreview::OutputId());
        EXPECT_EQ(preview.owner, profiler::Owner::Editor);
        EXPECT_EQ(preview.frameKind, render::FrameKind::SceneWithUiComposite);
        preview.environmentFallback.reset();
        if (!complete)
            std::get<render_runtime::ViewExternalCamera>(preview.camera).view.hasActiveCamera =
                false;
        std::vector<render_runtime::ViewRequest> views;
        render::OutputSetDesc outputs;
        for (std::size_t slot = 0; slot < 4; ++slot) {
            auto view = preview;
            view.outputId = {"editor.scene.viewport." + std::to_string(slot)};
            view.world = render_runtime::ViewMainWorld{};
            views.push_back(view);
            outputs.outputs.push_back({.outputId = view.outputId,
                                       .surfaceId = {"editor.scene.viewport"},
                                       .kind = render::OutputKind::ViewportTexture,
                                       .format = rhi::Format::R8G8B8A8_UNorm,
                                       .extent = view.extent});
        }
        views.push_back(preview);
        outputs.outputs.push_back({.outputId = preview.outputId,
                                   .kind = render::OutputKind::Offscreen,
                                   .format = rhi::Format::R8G8B8A8_UNorm,
                                   .extent = preview.extent});
        auto begun = lifecycle_->BeginFrame(
            {.kind = preview.frameKind, .ownerToken = {1}, .outputSet = outputs});
        ASSERT_TRUE(begun.IsOk()) << FormatError(begun.GetError());
        auto token = std::move(begun).Unwrap();
        auto frameSnapshot = render::CreateFrameSnapshot(
            preview.frameKind, token.GetFrameSerial().Unwrap(), outputs, 0, 0);
        ASSERT_TRUE(frameSnapshot.IsOk());
        const auto& snapshot = frameSnapshot.Unwrap();
        ASSERT_TRUE(runtime_->BeginFrame(snapshot, token).IsOk());
        render::FrameContext context;
        auto extracted = runtime_->Extract(snapshot, context, views);
        ASSERT_TRUE(extracted.IsOk()) << FormatError(extracted.GetError());
        frame_graph::Graph graph;
        const rhi::FrameResourceContext frame{token.GetFrameSlot().Unwrap().value, 2,
                                              snapshot.serial.value};
        const rhi::AcquiredPresentationTarget acquired[]{
            {.target = device_.PrimaryPresentationTarget(),
             .info =
                 device_.GetPresentationTargetInfo(device_.PrimaryPresentationTarget()).Unwrap()}};
        auto built = runtime_->BuildFrameGraph(
            snapshot, context,
            {.frameGraph = graph, .frameResource = frame, .acquiredPresentationTargets = acquired});
        ASSERT_TRUE(built.IsOk()) << FormatError(built.GetError());
        for (const auto& view : views)
            EXPECT_TRUE(runtime_->GetPublishedDisplayColor(view.outputId).has_value());
        auto content = runtime_->GetOutputContent(preview.outputId);
        ASSERT_TRUE(content.IsOk());
        ASSERT_TRUE(content.Unwrap());
        EXPECT_EQ(content.Unwrap()->completeness, complete
                                                      ? render::OutputCompleteness::Complete
                                                      : render::OutputCompleteness::Incomplete);
        auto atlas = thumbnails_.BuildFrameGraph(graph.GetBuilder(), frame);
        ASSERT_TRUE(atlas.IsOk()) << FormatError(atlas.GetError());
        const auto& passes = graph.GetBuilder().GetDeclarations();
        EXPECT_EQ(
            std::count_if(passes.begin(), passes.end(),
                          [](const auto& pass) { return pass.name == "editor_thumbnail_render"; }),
            complete ? 1 : 0);
        EXPECT_EQ(thumbnails_.Lookup(visible_.front()).state,
                  asset_browser::ThumbnailState::Pending);
        thumbnails_.AbortFrame();
        ASSERT_TRUE(runtime_->EndFrame(snapshot.serial, false).IsOk());
        ASSERT_TRUE(lifecycle_->Abort(token, render::FrameAbortReason::ValidationFailed).IsOk());
        ASSERT_TRUE(lifecycle_->RetireFrame(snapshot.serial).IsOk());
        ASSERT_TRUE(lifecycle_->CancelUnsubmittedFrame(snapshot.serial).IsOk());
    }
}

TEST_F(EditorAssetThumbnails, MissingMaterialIsUnavailableBeforeAnyPreviewViewIsRequested) {
    snapshot_->catalog.assets.pop_back();
    auto prepared = Request();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    EXPECT_FALSE(prepared.Unwrap());
    EXPECT_EQ(thumbnails_.Lookup(visible_.front()).state,
              asset_browser::ThumbnailState::Unavailable);
    auto repeated = Request();
    ASSERT_TRUE(repeated.IsOk());
    EXPECT_FALSE(repeated.Unwrap());
}
TEST_F(EditorAssetThumbnails, CurrentProjectTextureProducerReachesAtlasUpload) {
    ASSERT_NO_FATAL_FAILURE(ImportTexturedProject());
    const auto texture = std::ranges::find_if(snapshot_->catalog.assets, [](const auto& entry) {
        return entry.artifact &&
               entry.artifact->kind == duct::resource::asset_kind_ids::kBaseColorTexture;
    });
    ASSERT_NE(texture, snapshot_->catalog.assets.end());
    ASSERT_EQ(texture->artifact->format, "ducttex.v3");
    const auto id = "asset:" + core::FormatGuid(*texture->assetId);
    const std::array visible{id};
    ASSERT_TRUE(thumbnails_.ObserveVisible(visible).IsOk());
    ASSERT_EQ(thumbnails_.Lookup(id).state, asset_browser::ThumbnailState::Pending);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    frame_graph::Graph graph;
    do {
        ASSERT_TRUE(thumbnails_.ObserveVisible(visible).IsOk());
        graph.Reset();
        ASSERT_TRUE(thumbnails_.BuildFrameGraph(graph.GetBuilder(), {0, 2, 1}).IsOk());
        const auto& passes = graph.GetBuilder().GetDeclarations();
        if (std::ranges::any_of(
                passes, [](const auto& pass) { return pass.name == "editor_thumbnail_upload"; }))
            break;
        std::this_thread::yield();
    } while (std::chrono::steady_clock::now() < deadline);
    ASSERT_TRUE(graph.Compile().IsOk());
    tests::rendering::MockCommandList commands;
    ASSERT_TRUE(graph.Execute(device_, commands, {}).IsOk());
    ASSERT_EQ(commands.bufferTextureCopies.size(), 1U);
    const auto& copy = commands.bufferTextureCopies.front();
    auto region = rhi::BufferTextureCopyRegion{.bufferOffset = copy.offset,
                                               .bufferRowLength = copy.rowPitch / 4,
                                               .offsetX = copy.region.destinationOffsetX,
                                               .offsetY = copy.region.destinationOffsetY,
                                               .width = copy.region.width,
                                               .height = copy.region.height};
    ASSERT_TRUE(device_.CopyBufferToTexture(copy.src, copy.dst, region).IsOk());
    const auto& atlas = device_.GetTextureStorage(copy.dst);
    ASSERT_EQ(region.width, kThumbnailExtent);
    ASSERT_EQ(region.height, kThumbnailExtent);
    // The 1x1 source must fill the cell's gutters, including the last padded row.
    for (const auto y : {0U, region.height - 1}) {
        for (const auto x : {0U, region.width - 1}) {
            const auto offset =
                ((static_cast<std::size_t>(region.offsetY) + y) * kThumbnailAtlasExtent +
                 region.offsetX + x) *
                4;
            EXPECT_EQ(atlas[offset], std::byte{16});
            EXPECT_EQ(atlas[offset + 1], std::byte{32});
            EXPECT_EQ(atlas[offset + 2], std::byte{64});
            EXPECT_EQ(atlas[offset + 3], std::byte{255});
        }
    }
    thumbnails_.ConfirmSubmission();
    EXPECT_EQ(thumbnails_.Lookup(id).state, asset_browser::ThumbnailState::Ready);
}

TEST_F(EditorAssetThumbnails, RefreshRetriesMissingTextureWithUnchangedRootArtifact) {
    ASSERT_NO_FATAL_FAILURE(ImportTexturedProject());
    const auto texture = std::ranges::find_if(snapshot_->catalog.assets, [](const auto& entry) {
        return entry.artifact &&
               entry.artifact->kind == duct::resource::asset_kind_ids::kBaseColorTexture;
    });
    ASSERT_NE(texture, snapshot_->catalog.assets.end());
    const auto file = projectDirectory_->Path() / texture->artifact->latestOutputPath;
    const auto saved = file.parent_path() / "held.ducttex";
    std::filesystem::rename(file, saved);
    const auto root = snapshot_->catalog.assets.front().artifact->artifactId;
    ASSERT_TRUE(Request().IsOk());
    ASSERT_EQ(thumbnails_.Lookup(visible_.front()).state,
              asset_browser::ThumbnailState::Unavailable);
    std::filesystem::rename(saved, file);
    auto refreshed = std::make_shared<ProjectAssetSnapshot>(*snapshot_);
    ASSERT_EQ(refreshed->catalog.assets.front().artifact->artifactId, root);
    ASSERT_TRUE(thumbnails_.Prepare(refreshed).IsOk());
    auto recovered = Request();
    ASSERT_TRUE(recovered.IsOk()) << FormatError(recovered.GetError());
    EXPECT_TRUE(recovered.Unwrap());
}

TEST_F(EditorAssetThumbnails, NewCatalogRetriesMissingMaterialWithoutChangingRootArtifact) {
    const auto material = snapshot_->catalog.assets.back();
    const auto root = snapshot_->catalog.assets.front().artifact->artifactId;
    snapshot_->catalog.assets.pop_back();
    ASSERT_TRUE(Request().IsOk());
    ASSERT_EQ(thumbnails_.Lookup(visible_.front()).state,
              asset_browser::ThumbnailState::Unavailable);
    auto refreshed = std::make_shared<ProjectAssetSnapshot>(*snapshot_);
    refreshed->catalog.assets.push_back(material);
    ASSERT_EQ(refreshed->catalog.assets.front().artifact->artifactId, root);
    ASSERT_TRUE(thumbnails_.Prepare(refreshed).IsOk());
    ASSERT_TRUE(thumbnails_.ObserveVisible(visible_).IsOk());
    auto recovered = Request();
    ASSERT_TRUE(recovered.IsOk()) << FormatError(recovered.GetError());
    EXPECT_TRUE(recovered.Unwrap());
}

TEST_F(EditorAssetThumbnails, FailedUiFrameStillReleasesThumbnailRegistrationOnShutdown) {
    const auto begun = host_.BeginFrame(*window_, 0);
    ASSERT_TRUE(begun.IsErr());
    EXPECT_EQ(begun.GetError().Code(), ErrorCode::InvalidData);
    ASSERT_EQ(host_.State(), UiHostState::Failed);
    EXPECT_FALSE(host_.HasFinalizedFrame());
    const auto closed = thumbnails_.ShutdownAfterDrain(host_, false);
    EXPECT_TRUE(closed.IsOk()) << (closed.IsErr() ? FormatError(closed.GetError()) : "");
    // Cleanup must not make the failed host usable for another frame.
    EXPECT_EQ(host_.State(), UiHostState::Failed);
    EXPECT_TRUE(host_.BeginFrame(*window_, 1.0F / 60.0F).IsErr());
}

TEST_F(EditorAssetThumbnails, PendingCpuPreparationDoesNotBlockAndPageExitCancelsAdoption) {
    std::binary_semaphore entered{0}, release{0};
    auto blocker = jobs_.Submit({.body = [&](jobs::JobContext&) {
        entered.release();
        release.acquire();
    }});
    ASSERT_TRUE(blocker.IsOk());
    entered.acquire();
    const auto refs = resources_.resources.GetHeldRefCountTotal();
    const auto start = std::chrono::steady_clock::now();
    auto pending = thumbnails_.PreparePreview(resources_.resources, resources_.assets,
                                              render::FrameKind::SceneWithUiComposite, {});
    const auto elapsed = std::chrono::steady_clock::now() - start;
    auto hidden = thumbnails_.ObserveVisible({});
    // Always release the worker before asserting so a failure cannot strand shutdown.
    release.release();
    EXPECT_TRUE(jobs_.Wait(blocker.Unwrap()).IsOk());
    EXPECT_TRUE(hidden.IsOk());
    ASSERT_TRUE(pending.IsOk());
    EXPECT_FALSE(pending.Unwrap());
    EXPECT_LT(elapsed, std::chrono::milliseconds(250));
    ASSERT_TRUE(thumbnails_.Prepare(nullptr).IsOk());
    ASSERT_TRUE(thumbnails_.ShutdownAfterDrain(host_, false).IsOk());
    EXPECT_EQ(resources_.resources.GetHeldRefCountTotal(), refs);
}

TEST_F(EditorAssetThumbnails, ColdLargeTexturePreparationReportsOwnerThreadPeak) {
    ASSERT_NO_FATAL_FAILURE(ImportTexturedProject(2048));
    const auto before = resources_.resources.GetHeldRefCountTotal();
    std::chrono::steady_clock::duration peak{};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    bool adopted = false;
    do {
        const auto start = std::chrono::steady_clock::now();
        auto result = thumbnails_.PreparePreview(resources_.resources, resources_.assets,
                                                 render::FrameKind::SceneWithUiComposite, {});
        peak = std::max(peak, std::chrono::steady_clock::now() - start);
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
        if (result.Unwrap()) {
            adopted = true;
            break;
        }
        std::this_thread::yield();
    } while (std::chrono::steady_clock::now() < deadline);
    EXPECT_TRUE(adopted);
    std::printf("[thumbnail-cold] 2048x2048 + generated mip chain; owner call peak %.3f ms\n",
                std::chrono::duration<double, std::milli>(peak).count());
    ASSERT_TRUE(thumbnails_.ObserveVisible({}).IsOk());
    ASSERT_TRUE(thumbnails_
                    .PreparePreview(resources_.resources, resources_.assets,
                                    render::FrameKind::SceneWithUiComposite, {})
                    .IsOk());
    EXPECT_EQ(resources_.resources.GetHeldRefCountTotal(), before);
}

TEST_F(EditorAssetThumbnails, AdoptedPreviewReferencesAreReleasedWhenNoLongerVisible) {
    const auto before = resources_.resources.GetHeldRefCountTotal();
    auto prepared = Request();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    ASSERT_TRUE(prepared.Unwrap());
    EXPECT_GT(resources_.resources.GetHeldRefCountTotal(), before);
    ASSERT_TRUE(thumbnails_.ObserveVisible({}).IsOk());
    auto hidden = thumbnails_.PreparePreview(resources_.resources, resources_.assets,
                                             render::FrameKind::SceneWithUiComposite, {});
    ASSERT_TRUE(hidden.IsOk());
    EXPECT_FALSE(hidden.Unwrap());
    EXPECT_EQ(resources_.resources.GetHeldRefCountTotal(), before);
}
} // namespace
} // namespace duct::editor
