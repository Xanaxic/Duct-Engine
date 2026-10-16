#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/render/editor_asset_thumbnails.h"
#include "editor-app/app/render/editor_product_ui_host.h"
#include "editor-app/app/render/editor_thumbnail_preview.h"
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
#include "tests/unit/editor_app/editor_box_resource_test_support.h"

#include <gtest/gtest.h>

#include <algorithm>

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
        device_.SetPrimaryPresentationTarget(640, 480, rhi::Format::B8G8R8A8_UNorm, window_->Id());
        ASSERT_TRUE(resources_.Initialize().IsOk());
        ASSERT_TRUE(jobs_.Initialize({}).IsOk());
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
                     .kind = material ? resource::ManifestAssetKind::Material
                                      : resource::ManifestAssetKind::Mesh,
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
        return thumbnails_.PreparePreview(resources_.resources, resources_.assets,
                                          render::FrameKind::SceneWithUiComposite, {});
    }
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
} // namespace
} // namespace duct::editor
