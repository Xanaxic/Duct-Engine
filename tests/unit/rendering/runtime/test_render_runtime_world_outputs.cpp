#include "engine/rendering/render_runtime/render_runtime_instance.h"

#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/vfs.h"
#include "engine/core/math/constants.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/math/mat4.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_core/render_graph_semantics.h"
#include "engine/rendering/render_core/render_overlay.h"
#include "engine/rendering/render_core/render_setup.h"
#include "engine/rendering/render_runtime/render_runtime_pipeline_registry.h"
#include "tests/shared/irradiance_volume_fixture.h"

#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/rendering/scene_renderer/render_scene_frame.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/mesh_artifact.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/viewport.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/scene/transform_dirty.h"
#include "tests/shared/rendering/mock_rhi_device.h"
#include "tests/shared/rendering/preview_sample_scene.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#ifndef DUCT_SHADER_PACKAGE_ROOT
#define DUCT_SHADER_PACKAGE_ROOT "../../../../shaders"
#endif

#ifndef DUCT_ENGINE_RESOURCE_DIR
#define DUCT_ENGINE_RESOURCE_DIR "resources/engine"
#endif

#include "render_runtime_fixture.h"

namespace duct::tests::rendering::runtime_fixture {

class SceneSourceLeaseTest : public testing::Test {
  protected:
    SceneRuntimeHarness harness;
    std::unique_ptr<duct::scene_renderer::RenderSceneSource> source;
    duct::resource::Handle<duct::resource::EnvironmentResource> a;
    duct::resource::Handle<duct::resource::EnvironmentResource> b;
    const duct::core::AssetId assetA{0x3301, 1};
    const duct::core::AssetId assetB{0x3302, 1};

    void SetUp() override {
        ASSERT_TRUE(harness.jobs.Initialize({}).IsOk());
        const auto type =
            duct::resource::Traits<duct::resource::EnvironmentResource>::GetTypeHash();
        ASSERT_TRUE(harness.assets.RegisterAsset(assetA, "/lease/a.env", type).IsOk());
        ASSERT_TRUE(harness.assets.RegisterAsset(assetB, "/lease/b.env", type).IsOk());
        a = harness.resources.RegisterLoaded("/lease/a.env", duct::resource::EnvironmentResource{})
                .Unwrap();
        b = harness.resources.RegisterLoaded("/lease/b.env", duct::resource::EnvironmentResource{})
                .Unwrap();
        auto created = duct::scene_renderer::RenderSceneSource::Create(
            {.mainWorld = {.world = &harness.world,
                           .sceneWorld = &harness.sceneWorld,
                           .computeWorldTransforms = &harness.transforms},
             .jobSystem = &harness.jobs,
             .vfs = &harness.vfs,
             .assetRegistry = &harness.assets,
             .resourceRegistry = &harness.resources});
        ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
        source = std::move(created).Unwrap();
    }
    void TearDown() override {
        source.reset();
        EXPECT_EQ(harness.resources.Get(a).Unwrap().get().GetRefCount(), 1U);
        EXPECT_EQ(harness.resources.Get(b).Unwrap().get().GetRefCount(), 1U);
        EXPECT_TRUE(harness.jobs.Shutdown().IsOk());
    }
    auto Request(std::optional<duct::core::AssetId> asset)
        -> duct::scene_renderer::RenderSceneCaptureRequest {
        duct::scene_renderer::RenderSceneCaptureRequest request;
        request.serial = {.value = 1};
        request.worldId = source->MainWorldId();
        request.outputId = duct::render::OutputId{"lease.viewport"};
        request.extent = {.width = 64, .height = 64};
        request.camera = duct::scene_renderer::ExternalCameraRequest{};
        if (asset) {
            request.environmentFallback = duct::scene_renderer::RenderSceneEnvironmentFallback{
                .environmentAssetId = *asset, .drawSkybox = false};
        }
        return request;
    }
};

TEST_F(SceneSourceLeaseTest, DetachReleasesOnlyItsWorldAndInvalidatesPublishedFrames) {
    duct::ecs::World playWorld;
    duct::scene::World playScene(playWorld);
    duct::scene::ComputeWorldTransforms playTransforms(playWorld);
    auto attached = source->AttachWorld(
        {.world = &playWorld, .sceneWorld = &playScene, .computeWorldTransforms = &playTransforms});
    ASSERT_TRUE(attached.IsOk());
    auto main = Request(assetA);
    auto play = Request(assetB);
    play.worldId = attached.Unwrap();
    play.outputId = {"lease.play"};
    ASSERT_TRUE(source->Capture({main, play}).IsOk());
    EXPECT_EQ(harness.resources.Get(a).Unwrap().get().GetRefCount(), 2U);
    EXPECT_EQ(harness.resources.Get(b).Unwrap().get().GetRefCount(), 2U);
    ASSERT_TRUE(source->DetachWorld(attached.Unwrap()).IsOk());
    EXPECT_EQ(harness.resources.Get(a).Unwrap().get().GetRefCount(), 2U);
    EXPECT_EQ(harness.resources.Get(b).Unwrap().get().GetRefCount(), 1U);
    EXPECT_TRUE(source->ReadFrame(main.serial, main.outputId).IsErr());
    EXPECT_TRUE(source->ReadFrame(play.serial, play.outputId).IsErr());
    EXPECT_TRUE(source->Capture({play}).IsErr());
    auto next = source->AttachWorld(
        {.world = &playWorld, .sceneWorld = &playScene, .computeWorldTransforms = &playTransforms});
    ASSERT_TRUE(next.IsOk());
    EXPECT_NE(next.Unwrap(), attached.Unwrap());
    EXPECT_TRUE(source->Capture({play}).IsErr());
    ASSERT_TRUE(source->DetachWorld(next.Unwrap()).IsOk());
}

TEST_F(SceneSourceLeaseTest, SwitchAndUnsetReleaseOnlyThePreviousFallback) {
    ASSERT_TRUE(source->Capture({Request(assetA)}).IsOk());
    EXPECT_EQ(harness.resources.Get(a).Unwrap().get().GetRefCount(), 2U);
    ASSERT_TRUE(source->Capture({Request(assetB)}).IsOk());
    EXPECT_EQ(harness.resources.Get(a).Unwrap().get().GetRefCount(), 1U);
    EXPECT_EQ(harness.resources.Get(b).Unwrap().get().GetRefCount(), 2U);
    ASSERT_TRUE(source->Capture({Request(assetA)}).IsOk());
    EXPECT_EQ(harness.resources.Get(a).Unwrap().get().GetRefCount(), 2U);
    EXPECT_EQ(harness.resources.Get(b).Unwrap().get().GetRefCount(), 1U);
    ASSERT_TRUE(source->Capture({Request(std::nullopt)}).IsOk());
    EXPECT_EQ(harness.resources.Get(a).Unwrap().get().GetRefCount(), 1U);
}

TEST_F(SceneSourceLeaseTest, FailedReplacementKeepsOwnedLeaseButPublishesNoFrame) {
    ASSERT_TRUE(source->Capture({Request(assetA)}).IsOk());
    auto failed = source->Capture({Request(duct::core::AssetId{0xFFFF, 1})});
    EXPECT_TRUE(failed.IsErr());
    EXPECT_TRUE(source->ReadFrame({.value = 1}, duct::render::OutputId{"lease.viewport"}).IsErr());
    EXPECT_EQ(harness.resources.Get(a).Unwrap().get().GetRefCount(), 2U);
    EXPECT_EQ(harness.resources.Get(b).Unwrap().get().GetRefCount(), 1U);
    ASSERT_TRUE(source->Capture({Request(assetA)}).IsOk());
    EXPECT_EQ(harness.resources.Get(a).Unwrap().get().GetRefCount(), 2U);
}

TEST_F(SceneSourceLeaseTest, SecondCameraUpdateFailureAbortsAllViewPublication) {
    class CameraSystem final : public duct::ecs::System {
      public:
        explicit CameraSystem(duct::ecs::World& world) : System(world) {}
        void OnUpdate() override { ++updates; }
        auto DeclareAccess() const -> duct::ecs::SystemAccess override { return {}; }
        auto LastError() const -> duct::Result<void> override {
            return updates == 2 ? duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                                          "camera rejected the second extent",
                                                          duct::ErrorSubsystem::Rendering)
                                : duct::Result<void>::Ok();
        }
        int updates = 0;
    } camera(harness.world);
    auto created = duct::scene_renderer::RenderSceneSource::Create(
        {.mainWorld = {.world = &harness.world,
                       .sceneWorld = &harness.sceneWorld,
                       .computeWorldTransforms = &harness.transforms,
                       .cameraSystem = &camera},
         .jobSystem = &harness.jobs,
         .vfs = &harness.vfs,
         .assetRegistry = &harness.assets,
         .resourceRegistry = &harness.resources});
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    source = std::move(created).Unwrap();
    auto first = Request(std::nullopt);
    first.camera = duct::scene_renderer::EcsCameraRequest{};
    auto second = first;
    second.outputId = duct::render::OutputId{"camera.second"};
    second.extent = {128, 32};
    auto capture = source->Capture({first, second});
    ASSERT_TRUE(capture.IsErr());
    EXPECT_EQ(capture.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(capture.GetError().Message().find("camera rejected the second extent"),
              std::string_view::npos);
    EXPECT_EQ(camera.updates, 2);
    EXPECT_TRUE(source->ReadFrame(first.serial, first.outputId).IsErr());
    EXPECT_TRUE(source->ReadFrame(second.serial, second.outputId).IsErr());
    // A later healthy batch can publish both views without retaining the partial first batch.
    ASSERT_TRUE(source->Capture({first, second}).IsOk());
    EXPECT_TRUE(source->ReadFrame(first.serial, first.outputId).IsOk());
    EXPECT_TRUE(source->ReadFrame(second.serial, second.outputId).IsOk());
    source.reset();
}

TEST_F(SceneSourceLeaseTest, SceneEnvironmentBorrowsAndReleasesFallbackOwnership) {
    ASSERT_TRUE(source->Capture({Request(assetA)}).IsOk());
    auto entity = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk());
    auto environment =
        harness.world.AddComponent<duct::scene::EnvironmentComponent>(entity.Unwrap());
    ASSERT_TRUE(environment.IsOk());
    environment.Unwrap().get().environment.assetId = assetB;
    environment.Unwrap().get().isActive = true;
    ASSERT_TRUE(source->Capture({Request(assetA)}).IsOk());
    EXPECT_EQ(harness.resources.Get(a).Unwrap().get().GetRefCount(), 1U);
    EXPECT_EQ(harness.resources.Get(b).Unwrap().get().GetRefCount(), 1U);
    EXPECT_FALSE(source->ReadFrame({.value = 1}, duct::render::OutputId{"lease.viewport"})
                     .Unwrap()
                     .get()
                     .scene.environment.usedFallback);
}

TEST_F(SceneSourceLeaseTest, BothViewsConsumeOfferedIrradianceOrResolvePublishedRegions) {
    using namespace duct;
    const auto authorA = harness.sceneWorld.CreateEntity().Unwrap();
    const auto idA = *harness.sceneWorld.GetSceneId(authorA);
    ASSERT_TRUE(harness.world.AddComponent<scene::IrradianceVolume>(authorA).IsOk());
    auto dataA = tests::MakeUniformIrradianceVolume(
        idA, resource::MakeIrradianceGrid({{-.5F, -.5F, -.5F}, {.5F, .5F, .5F}}, 1).Unwrap(),
        {1, 1, 1});
    auto registered = harness.resources.RegisterLoaded("/lease/author_a.ductirradiance",
                                                       resource::IrradianceVolumeResource{dataA});
    ASSERT_TRUE(registered.IsOk());
    const auto handleA = registered.Unwrap();
    auto cpu = std::make_shared<scene_renderer::RenderIrradianceVolume>();
    *cpu = handleA;
    auto gpuVolume = std::make_shared<scene_renderer::GpuIrradianceVolume>();
    gpuVolume->layout.regions.push_back({.volumeId = idA, .grid = dataA.grid});
    auto native = std::make_shared<scene_renderer::RenderIrradianceVolume>();
    *native = std::shared_ptr<const scene_renderer::GpuIrradianceVolume>{std::move(gpuVolume)};
    const auto capture = [&](const std::shared_ptr<scene_renderer::RenderIrradianceVolume>& offered,
                             resource::Handle<resource::IrradianceVolumeResource> expected,
                             bool expectGpu, core::SceneEntityId publishedAuthor = {}) {
        auto left = Request(std::nullopt), right = left;
        left.outputId = {"left"};
        right.outputId = {"right"};
        left.irradiancePreview = right.irradiancePreview = offered;
        ASSERT_TRUE(source->Capture({left, right}).IsOk());
        for (const auto& request : {left, right}) {
            const auto frame = source->ReadFrame(request.serial, request.outputId);
            ASSERT_TRUE(frame.IsOk());
            const auto& resolved = frame.Unwrap().get().scene.irradianceVolume;
            if (expected.IsNull() && !expectGpu) {
                EXPECT_FALSE(resolved.has_value());
            } else {
                ASSERT_TRUE(resolved.has_value());
                ASSERT_EQ(
                    std::holds_alternative<
                        std::shared_ptr<const scene_renderer::GpuIrradianceVolume>>(*resolved),
                    expectGpu);
                if (expectGpu) {
                    const auto& gpuVolume =
                        std::get<std::shared_ptr<const scene_renderer::GpuIrradianceVolume>>(
                            *resolved);
                    ASSERT_EQ(gpuVolume,
                              std::get<std::shared_ptr<const scene_renderer::GpuIrradianceVolume>>(
                                  *native));
                    ASSERT_EQ(gpuVolume->layout.regions.size(), 1U);
                    EXPECT_EQ(gpuVolume->layout.regions.front().volumeId, idA);
                } else if (offered) {
                    EXPECT_EQ(
                        std::get<resource::Handle<resource::IrradianceVolumeResource>>(*resolved),
                        expected);
                } else {
                    const auto* set =
                        std::get_if<std::shared_ptr<const scene_renderer::IrradianceVolumeSet>>(
                            &*resolved);
                    ASSERT_NE(set, nullptr);
                    ASSERT_EQ((*set)->regions.size(), 1U);
                    const auto& region = (*set)->regions.front();
                    EXPECT_EQ(region.volumeId, publishedAuthor);
                    ASSERT_TRUE(region.source.has_value());
                    EXPECT_EQ(std::get<resource::Handle<resource::IrradianceVolumeResource>>(
                                  *region.source),
                              expected);
                }
            }
        }
    };
    ASSERT_NO_FATAL_FAILURE(capture(cpu, handleA, false));
    ASSERT_NO_FATAL_FAILURE(capture(native, {}, true));
    // A changed transform does not revoke a complete stale result belonging to this same author.
    ASSERT_TRUE(harness.sceneWorld.SetTransform(authorA, {.position = {1, 0, 0}}).IsOk());
    ASSERT_NO_FATAL_FAILURE(capture(cpu, handleA, false));
    ASSERT_NO_FATAL_FAILURE(capture(native, {}, true));
    ASSERT_TRUE(harness.sceneWorld.DestroyEntity(authorA).IsOk());
    const auto authorB = harness.sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(harness.world.AddComponent<scene::IrradianceVolume>(authorB).IsOk());
    ASSERT_NE(*harness.sceneWorld.GetSceneId(authorB), idA);
    // The bake owner withdraws its preview when an author is replaced.
    ASSERT_NO_FATAL_FAILURE(capture(nullptr, {}, false));
    auto dataB = dataA;
    dataB.volumeId = *harness.sceneWorld.GetSceneId(authorB);
    auto second = harness.resources.RegisterLoaded(
        "/lease/author_b.ductirradiance", resource::IrradianceVolumeResource{std::move(dataB)});
    ASSERT_TRUE(second.IsOk());
    const core::AssetId asset{0x3340, 2};
    ASSERT_TRUE(
        harness.assets
            .RegisterAsset(asset, "/lease/author_b.ductirradiance",
                           resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
            .IsOk());
    harness.world.TryGetComponent<scene::IrradianceVolume>(authorB)->irradiance.assetId = asset;
    ASSERT_NO_FATAL_FAILURE(
        capture(nullptr, second.Unwrap(), false, *harness.sceneWorld.GetSceneId(authorB)));
    ASSERT_TRUE(harness.sceneWorld.DestroyEntity(authorB).IsOk());
    const auto restored = harness.sceneWorld.CreateEntityWithId(idA).Unwrap();
    ASSERT_TRUE(harness.world.AddComponent<scene::IrradianceVolume>(restored).IsOk());
    ASSERT_NO_FATAL_FAILURE(capture(cpu, handleA, false));
    ASSERT_NO_FATAL_FAILURE(capture(native, {}, true));
    source->InvalidateFrame();
}

TEST(RenderRuntimeInstance, MultiViewSharesResidencyUploadsAndSeparatesCullingAndGraphOutputs) {
    duct::gpu_runtime::UploadSubmissionDiagnostics singleUploads;
    duct::render::ResidencyMetrics singleResidency;
    for (const bool multiple : {false, true}) {
        SCOPED_TRACE(multiple);
        SceneRuntimeHarness harness;
        ASSERT_TRUE(harness.CreateRuntime(false, nullptr,
                                          duct::render_runtime::ViewportOutput::ViewportTexture));
        const auto startupUploads = harness.gpuRuntime->CaptureUploadSubmissionDiagnostics();
        EXPECT_EQ(harness.gpuRuntime->CaptureLedgerSnapshot().indexedSelectorUploads, 1U);
        MountPreviewSampleAssets(harness.vfs, harness.assets);
        ASSERT_TRUE(
            duct::tests::rendering::LoadPreviewSampleResources(harness.assets, harness.resources)
                .IsOk());
        std::vector<duct::core::SceneEntityId> ids;
        for (const auto position : {-4.0F, 4.0F}) {
            const auto created = harness.sceneWorld.CreateEntity();
            ASSERT_TRUE(created.IsOk());
            const auto entity = created.Unwrap();
            ids.push_back(*harness.sceneWorld.GetSceneId(entity));
            harness.world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position = {
                0.0F, 0.0F, position};
            auto& renderer =
                harness.world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
            renderer.meshRef.assetId = duct::scene_renderer::kPreviewMeshAssetId;
            renderer.materials = {{duct::scene_renderer::kPreviewMaterialAssetId}};
        }
        auto views = MakeOppositeViews();
        views[0].objectMask.selectedSceneEntityIds = {ids[0]};
        views[1].objectMask.selectedSceneEntityIds = {ids[1]};
        views[1].owner = duct::profiler::Owner::Editor;
        views[1].displayNamePrefix = "Thumbnail";
        views[0].indirectLightingView = duct::render::IndirectLightingView::IndirectOff;
        views[1].indirectLightingView = duct::render::IndirectLightingView::AOOnly;
        if (!multiple) {
            views.resize(1);
        }
        auto begun = harness.BeginSceneFrame(MakeViewOutputs(views));
        ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
        auto [token, snapshot] = std::move(begun).Unwrap();
        ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
        duct::render::FrameContext context;
        auto extracted = harness.runtime->Extract(snapshot, context, views);
        ASSERT_TRUE(extracted.IsOk()) << extracted.GetError().Message();
        EXPECT_EQ(harness.runtime->GetFrameDiagnostics().objectMask.requestedEntityCount,
                  views.size());
        duct::frame_graph::Graph graph;
        const duct::rhi::FrameResourceContext frame{token.GetFrameSlot().Unwrap().value, 2,
                                                    snapshot.serial.value};
        const duct::rhi::AcquiredPresentationTarget acquired[]{
            {.target = harness.device.PrimaryPresentationTarget(),
             .info = harness.device
                         .GetPresentationTargetInfo(harness.device.PrimaryPresentationTarget())
                         .Unwrap()}};
        auto built = harness.runtime->BuildFrameGraph(
            snapshot, context,
            {.frameGraph = graph, .frameResource = frame, .acquiredPresentationTargets = acquired});
        ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
        ASSERT_TRUE(graph.Compile().IsOk());
        // The provider and Forward's per-view scope must preserve request ownership, while
        // editor-only mask registration overrides even a Scene view's default.
        for (const auto& view : views) {
            for (const auto& declaration : graph.GetBuilder().GetDeclarations()) {
                if (declaration.name == "scene_color/" + view.outputId.value ||
                    declaration.name == "tonemap/" + view.outputId.value) {
                    EXPECT_EQ(declaration.owner, view.owner) << declaration.name;
                    const std::string prefix =
                        view.displayNamePrefix.empty() ? "" : view.displayNamePrefix + " · ";
                    EXPECT_EQ(declaration.options.displayName,
                              prefix + (declaration.name == "scene_color/" + view.outputId.value
                                            ? "Scene color"
                                            : "Tonemap"));
                }
                if (declaration.name == "indexed_object_mask/" + view.outputId.value) {
                    EXPECT_EQ(declaration.owner, duct::profiler::Owner::Editor);
                    EXPECT_EQ(declaration.options.displayName,
                              view.displayNamePrefix.empty()
                                  ? "Object mask"
                                  : view.displayNamePrefix + " · Object mask");
                }
            }
        }
        std::vector<duct::rhi::TextureHandle> textures;
        std::vector<duct::frame_graph::ResourceHandle> colors;
        for (std::size_t index = 0; index < views.size(); ++index) {
            const auto& request = views[index];
            const auto published =
                harness.runtime->ReadPublishedFrame(snapshot.serial, request.outputId);
            ASSERT_TRUE(published.IsOk());
            const auto& items = published.Unwrap().get().visibility.items.GetItems();
            ASSERT_EQ(items.size(), 1U);
            EXPECT_EQ(items.front().sourceSceneEntity, ids[index]);
            const auto output = harness.runtime->GetPersistentOutput(request.outputId);
            ASSERT_TRUE(output.has_value());
            EXPECT_EQ(output->extent.width, request.extent.width);
            EXPECT_EQ(output->extent.height, request.extent.height);
            textures.push_back(output->texture);
            const auto color = harness.runtime->GetPublishedSceneColor(request.outputId);
            ASSERT_TRUE(color.has_value());
            EXPECT_EQ(color->texture.identity.outputId, request.outputId);
            colors.push_back(color->texture.resource);
            EXPECT_EQ(CountPassesByName(graph.GetCompilePlan().Unwrap().get(),
                                        "scene_color/" + request.outputId.value),
                      1U);
            EXPECT_EQ(CountPassesByName(graph.GetCompilePlan().Unwrap().get(),
                                        "tonemap/" + request.outputId.value),
                      1U);
        }
        if (multiple) {
            EXPECT_NE(textures[0], textures[1]);
            EXPECT_NE(colors[0], colors[1]);
        }
        const auto rollback = harness.device
                                  .IssueCompletedRetirementToken(duct::rhi::GpuQueueClass::Graphics,
                                                                 "multiview_unsubmitted")
                                  .Unwrap();
        auto physical = harness.runtime->PhysicalizeFrameGraph(graph, frame, rollback);
        ASSERT_TRUE(physical.IsOk()) << physical.GetError().Message();
        duct::tests::rendering::MockCommandList commands;
        auto executed = graph.Execute(harness.device, commands, physical.Unwrap());
        ASSERT_TRUE(executed.IsOk()) << executed.GetError().Message();
        std::vector<duct::rhi::BindGroupHandle> frameGroups;
        std::vector<duct::rhi::BindGroupHandle> tonemapGroups;
        for (std::size_t index = 0; index < commands.recordedBindGroups.size(); ++index) {
            const auto group = commands.recordedBindGroups[index];
            const auto& writes = harness.device.GetBindGroupWrites(group);
            if (commands.recordedBindGroupSlots[index] == 0 && writes.size() == 7 &&
                writes[0].type == duct::rhi::BindingType::UniformBuffer &&
                writes[1].type == duct::rhi::BindingType::UniformBuffer &&
                writes[2].type == duct::rhi::BindingType::CombinedImageSampler &&
                writes[3].type == duct::rhi::BindingType::CombinedImageSampler &&
                writes[5].binding == 7 && writes[6].binding == 8 &&
                std::find(frameGroups.begin(), frameGroups.end(), group) == frameGroups.end()) {
                frameGroups.push_back(group);
            }
        }
        ASSERT_EQ(frameGroups.size(), views.size());
        for (const auto group : commands.recordedBindGroups) {
            const auto& writes = harness.device.GetBindGroupWrites(group);
            if (writes.size() == 1 &&
                writes[0].type == duct::rhi::BindingType::CombinedImageSampler) {
                tonemapGroups.push_back(group);
            }
        }
        ASSERT_EQ(tonemapGroups.size(), views.size());
        for (std::size_t index = 0; index < views.size(); ++index) {
            EXPECT_EQ(harness.device.GetBindGroupWrites(tonemapGroups[index])[0].image.texture,
                      physical.Unwrap().textureHandles.at(colors[index]));
        }
        if (multiple) {
            EXPECT_NE(tonemapGroups[0], tonemapGroups[1]);
        }
        if (multiple) {
            EXPECT_NE(frameGroups[0], frameGroups[1]);
        }
        for (std::size_t index = 0; index < views.size(); ++index) {
            const auto& writes = harness.device.GetBindGroupWrites(frameGroups[index]);
            duct::render_pipeline_forward::FrameUniforms uniforms;
            const auto& bytes = harness.device.GetMockBuffer(writes[0].buffer.buffer).storage;
            ASSERT_GE(bytes.size(), sizeof(uniforms));
            std::memcpy(&uniforms, bytes.data(), sizeof(uniforms));
            const auto& camera =
                std::get<duct::render_runtime::ViewExternalCamera>(views[index].camera).view;
            EXPECT_TRUE(
                duct::math::NearlyEqual(uniforms.viewProjection, camera.viewProjectionMatrix));
            EXPECT_EQ(uniforms.environmentFlags[1],
                      static_cast<std::uint32_t>(views[index].indirectLightingView));
        }
        EXPECT_EQ(
            CountPassesByName(graph.GetCompilePlan().Unwrap().get(), "upload_scene_resources"), 1U);
        auto submitted = harness.SubmitRecordedFrame(token, frame);
        ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
        harness.device.MarkCompletedGpuProgressForTest(submitted.Unwrap());
        auto uploads = harness.gpuRuntime->CaptureUploadSubmissionDiagnostics();
        uploads.stagingCopyOperationCount -= startupUploads.stagingCopyOperationCount;
        uploads.stagingCopyBytes -= startupUploads.stagingCopyBytes;
        const auto residency = harness.runtime->GetFrameDiagnostics().residency;
        ASSERT_GT(uploads.stagingCopyOperationCount, 0U);
        EXPECT_EQ(uploads.blockingSubmissionCount, startupUploads.blockingSubmissionCount);
        EXPECT_EQ(uploads.blockingWaitNanoseconds, startupUploads.blockingWaitNanoseconds);
        EXPECT_EQ(uploads.frameUploadSubmissionCount - startupUploads.frameUploadSubmissionCount,
                  1U);
        if (!multiple) {
            singleUploads = uploads;
            singleResidency = residency;
        } else {
            EXPECT_EQ(uploads.stagingCopyOperationCount, singleUploads.stagingCopyOperationCount);
            EXPECT_EQ(uploads.stagingCopyBytes, singleUploads.stagingCopyBytes);
            EXPECT_EQ(residency.current.meshCount, singleResidency.current.meshCount);
            EXPECT_EQ(residency.current.textureCount, singleResidency.current.textureCount);
            EXPECT_EQ(residency.current.materialCount, singleResidency.current.materialCount);
            EXPECT_EQ(residency.current.uploadBytes, singleResidency.current.uploadBytes);
        }
        graph.Reset();
        harness.Shutdown();
    }
}

[[nodiscard]] auto SubmitViewsWithPendingGpuProgress(
    SceneRuntimeHarness& harness, const std::vector<duct::render_runtime::ViewRequest>& views,
    const std::function<void(const duct::frame_graph::Builder&,
                             const duct::tests::rendering::MockCommandList&)>& inspect = {})
    -> duct::Result<duct::rhi::GpuProgressValue> {
    DUCT_TRY_ASSIGN(auto begun, harness.BeginSceneFrame(MakeViewOutputs(views)));
    auto& [token, snapshot] = begun;
    DUCT_TRY(harness.runtime->BeginFrame(snapshot, token));
    duct::render::FrameContext context;
    DUCT_TRY(harness.runtime->Extract(snapshot, context, views));
    duct::frame_graph::Graph graph;
    const duct::rhi::FrameResourceContext frame{token.GetFrameSlot().Unwrap().value, 2,
                                                snapshot.serial.value};
    const duct::rhi::AcquiredPresentationTarget acquired[]{
        {.target = harness.device.PrimaryPresentationTarget(),
         .info =
             harness.device.GetPresentationTargetInfo(harness.device.PrimaryPresentationTarget())
                 .Unwrap()}};
    DUCT_TRY(harness.runtime->BuildFrameGraph(
        snapshot, context,
        {.frameGraph = graph, .frameResource = frame, .acquiredPresentationTargets = acquired}));
    DUCT_TRY(graph.Compile());
    DUCT_TRY_ASSIGN(auto rollback, harness.device.IssueCompletedRetirementToken(
                                       duct::rhi::GpuQueueClass::Graphics, "multiview_rollback"));
    DUCT_TRY_ASSIGN(auto physical, harness.runtime->PhysicalizeFrameGraph(graph, frame, rollback));
    duct::tests::rendering::MockCommandList commands;
    DUCT_TRY(graph.Execute(harness.device, commands, physical));
    if (inspect)
        inspect(graph.GetBuilder(), commands);
    DUCT_TRY_ASSIGN(const auto submitted, harness.SubmitRecordedFrame(token, frame));
    graph.Reset();
    return duct::Result<duct::rhi::GpuProgressValue>::Ok(submitted);
}

TEST(RenderRuntimeInstance, TwoViewsBindOnlyTheirMountedAtlasOnItsCompletingUpload) {
    using namespace duct;
    SceneRuntimeHarness h;
    ASSERT_TRUE(h.CreateRuntime(false, nullptr, render_runtime::ViewportOutput::ViewportTexture));
    MountPreviewSampleAssets(h.vfs, h.assets);
    ASSERT_TRUE(tests::rendering::LoadPreviewSampleResources(h.assets, h.resources).IsOk());
    const auto mesh = scene_renderer::kPreviewMeshAssetId;
    const core::ArtifactId artifact{9, 1};
    ASSERT_TRUE(h.assets.Unregister(mesh).IsOk());
    ASSERT_TRUE(h.assets
                    .RegisterAsset(mesh, scene_renderer::kPreviewMeshVfsPath,
                                   resource::Traits<resource::MeshResource>::GetTypeHash(),
                                   artifact)
                    .IsOk());
    const auto loaded = resource::LoadMeshArtifact(mesh, h.assets, h.resources);
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    const auto entity = h.sceneWorld.CreateEntity().Unwrap();
    h.world.GetComponent<scene::Transform>(entity).Unwrap().get().position = {0, 0, -4};
    auto& receiver = h.world.AddComponent<scene::MeshRenderer>(entity).Unwrap().get();
    receiver.meshRef.assetId = mesh;
    receiver.materials = {{scene_renderer::kPreviewMaterialAssetId}};
    receiver.mobility = scene::MeshMobility::Static;
    const auto id = *h.sceneWorld.GetSceneId(entity);
    const auto makeAtlas = [&](const char* name, unsigned width) {
        auto bytes = std::make_shared<std::vector<std::byte>>(width * 4 * 16);
        return h.resources.RegisterLoaded(
            name, resource::LightmapResource{
                      {.pageWidth = width,
                       .pageHeight = 4,
                       .pageCount = 1,
                       .surfaces = {{.entity = id,
                                     .mesh = mesh,
                                     .artifact = artifact,
                                     .uvScaleBias = {1, 1, 0, 0}}},
                       .planes = resource::LightmapPlaneSource::FromView(*bytes, bytes)}});
    };
    const auto mounted = makeAtlas("/receiver.dlm", 16);
    const auto warming = makeAtlas("/warming.dlm", 32);
    ASSERT_TRUE(mounted.IsOk() && warming.IsOk());
    auto set = std::make_shared<scene::LightmapSet>();
    set->atlas = mounted.Unwrap();
    set->surfaces.emplace(id, scene::LightmapSurface{
                                  .mesh = mesh, .artifact = artifact, .uvScaleBias = {1, 1, 0, 0}});
    ASSERT_TRUE(h.sceneWorld.SetLightmaps(set).IsOk());
    ASSERT_FALSE(h.runtime->PrepareLightmap(warming.Unwrap()).Unwrap());
    auto views = MakeOppositeViews();
    views[1].camera = views[0].camera;
    auto frame =
        SubmitViewsWithPendingGpuProgress(h, views, [&](const auto& graph, const auto& commands) {
            const auto& resources = graph.GetResourceDeclarations();
            auto atlas = [&](unsigned width) {
                return std::ranges::find_if(resources, [&](const auto& r) {
                    return r.name == "Forward upload texture" && r.desc.width == width &&
                           r.desc.height == 4 && r.desc.arrayLayers == 2;
                });
            };
            const auto bound = atlas(16), warm = atlas(32);
            ASSERT_NE(bound, resources.end());
            ASSERT_NE(warm, resources.end());
            const auto copiesOf = [&](rhi::TextureHandle texture) {
                return std::ranges::count(
                    commands.bufferTextureCopies, texture,
                    &tests::rendering::MockCommandList::BufferTextureCopy::dst);
            };
            EXPECT_EQ(copiesOf(bound->texture),
                      2); // L0 and L1, not a second upload for the second view.
            EXPECT_EQ(copiesOf(warm->texture), 2);
            for (const auto& view : views) {
                const auto& passes = graph.GetDeclarations();
                auto color = std::ranges::find(passes, "scene_color/" + view.outputId.value,
                                               &frame_graph::Builder::PassDeclaration::name);
                ASSERT_NE(color, passes.end());
                EXPECT_TRUE(std::ranges::any_of(color->uses, [&](const auto& use) {
                    return use.resource == bound->handle &&
                           use.stage == frame_graph::FrameAccessStage::FragmentShader;
                }));
                EXPECT_FALSE(std::ranges::any_of(
                    color->uses, [&](const auto& use) { return use.resource == warm->handle; }));
            }
            EXPECT_EQ(std::ranges::count_if(commands.recordedVertexStreams,
                                            [](const auto& stream) { return stream.slot == 1; }),
                      2);
        });
    ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
    h.device.MarkCompletedGpuProgressForTest(frame.Unwrap());
    EXPECT_TRUE(h.runtime->PrepareLightmap(mounted.Unwrap()).Unwrap());
    EXPECT_TRUE(h.runtime->PrepareLightmap(warming.Unwrap()).Unwrap());
    h.Shutdown();
}

TEST(RenderRuntimeInstance, RemovedViewRetiresAfterGpuFrontierAndPreservesRemainingHandle) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false, nullptr,
                                      duct::render_runtime::ViewportOutput::ViewportTexture));
    auto views = MakeOppositeViews();
    auto submitted = SubmitViewsWithPendingGpuProgress(harness, views);
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
    const auto kept = harness.runtime->GetPersistentOutput(views[0].outputId)->texture;
    duct::render::FrameContext context;
    const auto removed = harness.runtime->GetPersistentOutput(views[1].outputId)->texture;
    views.resize(1);
    auto next = harness.BeginSceneFrame(MakeViewOutputs(views));
    ASSERT_TRUE(next.IsOk());
    auto [nextToken, nextSnapshot] = std::move(next).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(nextSnapshot, nextToken).IsOk());
    ASSERT_TRUE(harness.runtime->Extract(nextSnapshot, context, views).IsOk());
    EXPECT_EQ(harness.runtime->GetPersistentOutput(views[0].outputId)->texture, kept);
    const auto idleBefore = harness.device.GetWaitIdleCount();
    ASSERT_TRUE(harness.runtime->EndFrame(nextSnapshot.serial, false).IsOk());
    EXPECT_EQ(harness.device.GetWaitIdleCount(), idleBefore);
    EXPECT_FALSE(harness.runtime->GetPersistentOutput({"test.back"}).has_value());
    EXPECT_FALSE(harness.device.GetTextureDestroyed(removed.index));
    harness.device.MarkCompletedGpuProgressForTest({submitted.Unwrap().value - 1});
    harness.gpuRuntime->CollectRetired();
    EXPECT_FALSE(harness.device.GetTextureDestroyed(removed.index));
    harness.device.MarkCompletedGpuProgressForTest(submitted.Unwrap());
    harness.gpuRuntime->CollectRetired();
    EXPECT_TRUE(harness.device.GetTextureDestroyed(removed.index));
    EXPECT_FALSE(harness.device.GetTextureDestroyed(kept.index));
    ASSERT_TRUE(
        harness.lifecycle->Abort(nextToken, duct::render::FrameAbortReason::ValidationFailed)
            .IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(nextSnapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(nextSnapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, SecondViewExtractFailurePreservesSubmittedOutput) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false, nullptr,
                                      duct::render_runtime::ViewportOutput::ViewportTexture));
    auto views = MakeOppositeViews();
    auto submitted = SubmitViewsWithPendingGpuProgress(harness, views);
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
    const auto kept = harness.runtime->GetPersistentOutput(views[0].outputId)->texture;
    duct::render::FrameContext context;
    // A failure in the second capture must not prepare or write either GPU output.
    const auto previousBytes = harness.device.GetTextureStorage(kept);
    const auto uploadsBefore = harness.gpuRuntime->CaptureUploadSubmissionDiagnostics();
    views[1].environmentFallback = duct::render_runtime::EnvironmentOverride{
        .environmentAssetId = duct::core::AssetId{0xFFFF, 1}};
    auto failedFrame = harness.BeginSceneFrame(MakeViewOutputs(views));
    ASSERT_TRUE(failedFrame.IsOk()) << failedFrame.GetError().Message();
    auto [failedToken, failedSnapshot] = std::move(failedFrame).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(failedSnapshot, failedToken).IsOk());
    auto failed = harness.runtime->Extract(failedSnapshot, context, views);
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::Failed);
    EXPECT_TRUE(
        harness.runtime->ReadPublishedFrame(failedSnapshot.serial, views[0].outputId).IsErr());
    EXPECT_TRUE(
        harness.runtime->ReadPublishedFrame(failedSnapshot.serial, views[1].outputId).IsErr());
    EXPECT_EQ(harness.runtime->GetPersistentOutput(views[0].outputId)->texture, kept);
    EXPECT_EQ(harness.device.GetTextureStorage(kept), previousBytes);
    EXPECT_EQ(harness.gpuRuntime->CaptureUploadSubmissionDiagnostics().directWriteOperationCount,
              uploadsBefore.directWriteOperationCount);
    duct::frame_graph::Graph graph;
    const duct::rhi::FrameResourceContext frame{failedToken.GetFrameSlot().Unwrap().value, 2,
                                                failedSnapshot.serial.value};
    const duct::rhi::AcquiredPresentationTarget acquired[]{
        {.target = harness.device.PrimaryPresentationTarget(),
         .info =
             harness.device.GetPresentationTargetInfo(harness.device.PrimaryPresentationTarget())
                 .Unwrap()}};
    auto rejectedBuild = harness.runtime->BuildFrameGraph(
        failedSnapshot, context,
        {.frameGraph = graph, .frameResource = frame, .acquiredPresentationTargets = acquired});
    EXPECT_TRUE(rejectedBuild.IsErr());
    ASSERT_TRUE(harness.runtime->EndFrame(failedSnapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(failedToken, duct::render::FrameAbortReason::ValidationFailed)
            .IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(failedSnapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(failedSnapshot.serial).IsOk());

    graph.Reset();
    harness.device.MarkCompletedGpuProgressForTest(submitted.Unwrap());
    harness.gpuRuntime->CollectRetired();
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, EmptyAndDuplicateViewsAreRejectedBeforeCapture) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk());
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext context;
    auto empty = harness.runtime->Extract(snapshot, context, {});
    ASSERT_TRUE(empty.IsErr());
    EXPECT_EQ(empty.GetError().Code(), duct::ErrorCode::InvalidData);
    const auto view = MakeExternalViewRequest();
    auto duplicate = harness.runtime->Extract(snapshot, context, {view, view});
    ASSERT_TRUE(duplicate.IsErr());
    EXPECT_EQ(duplicate.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::AwaitingInputs);
    ASSERT_TRUE(harness.runtime->Extract(snapshot, context, {view}).IsOk());
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, OutputContentDistinguishesMissingMeshEmptySceneAndOptionalTextures) {
    for (const int scenario : {0, 1, 2}) {
        SCOPED_TRACE(scenario); // Loaded mesh, unloaded mesh, no renderable object.
        SceneRuntimeHarness harness;
        ASSERT_TRUE(harness.CreateRuntime(false, nullptr,
                                          duct::render_runtime::ViewportOutput::ViewportTexture));
        MountPreviewSampleAssets(harness.vfs, harness.assets);
        if (scenario == 0) {
            ASSERT_TRUE(
                harness.resources
                    .Load<duct::resource::MeshResource>(duct::scene_renderer::kPreviewMeshVfsPath)
                    .IsOk());
        }
        ASSERT_TRUE(harness.resources
                        .RegisterLoaded(duct::scene_renderer::kPreviewMaterialVfsPath,
                                        duct::resource::MaterialResource{})
                        .IsOk());
        if (scenario != 2) {
            const auto entity = harness.sceneWorld.CreateEntity().Unwrap();
            harness.world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position = {
                0.0F, 0.0F, -4.0F};
            auto& renderer =
                harness.world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
            renderer.meshRef.assetId = duct::scene_renderer::kPreviewMeshAssetId;
            renderer.materials = {{duct::scene_renderer::kPreviewMaterialAssetId}};
        }
        const auto view = MakeOppositeViews().front();
        auto begun = harness.BeginSceneFrame(MakeViewOutputs({view}));
        ASSERT_TRUE(begun.IsOk());
        auto [token, snapshot] = std::move(begun).Unwrap();
        ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
        EXPECT_TRUE(harness.runtime->GetOutputContent(view.outputId).IsErr());
        duct::render::FrameContext context;
        auto extracted = harness.runtime->Extract(snapshot, context, {view});
        ASSERT_TRUE(extracted.IsOk()) << extracted.GetError().Message();
        EXPECT_TRUE(harness.runtime->GetOutputContent(view.outputId).IsErr());
        duct::frame_graph::Graph graph;
        const duct::rhi::FrameResourceContext frame{token.GetFrameSlot().Unwrap().value, 2,
                                                    snapshot.serial.value};
        const duct::rhi::AcquiredPresentationTarget acquired[]{
            {.target = harness.device.PrimaryPresentationTarget(),
             .info = harness.device
                         .GetPresentationTargetInfo(harness.device.PrimaryPresentationTarget())
                         .Unwrap()}};
        auto built = harness.runtime->BuildFrameGraph(
            snapshot, context,
            {.frameGraph = graph, .frameResource = frame, .acquiredPresentationTargets = acquired});
        ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
        auto report = harness.runtime->GetOutputContent(view.outputId);
        ASSERT_TRUE(report.IsOk());
        ASSERT_TRUE(report.Unwrap().has_value());
        const auto& content = *report.Unwrap();
        EXPECT_EQ(content.completeness, scenario == 0
                                            ? duct::render::OutputCompleteness::Complete
                                            : duct::render::OutputCompleteness::Incomplete);
        EXPECT_EQ(content.skippedObjectCount, scenario == 1 ? 1U : 0U);
        EXPECT_EQ(content.drawnObjectCount, scenario == 0 ? 1U : 0U);
        EXPECT_FALSE(content.failure.has_value());
        auto absent = harness.runtime->GetOutputContent({"not-requested"});
        ASSERT_TRUE(absent.IsOk());
        EXPECT_FALSE(absent.Unwrap().has_value());
        ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
        EXPECT_TRUE(harness.runtime->GetOutputContent(view.outputId).IsErr());
        ASSERT_TRUE(
            harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
        ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
        graph.Reset();
        harness.Shutdown();
    }
}

TEST(RenderRuntimeInstance, OutputContentRetainsExplicitTextureAndUploadFailureCauses) {
    for (const bool failUpload : {false, true}) {
        SCOPED_TRACE(failUpload);
        SceneRuntimeHarness harness;
        ASSERT_TRUE(harness.CreateRuntime(false, nullptr,
                                          duct::render_runtime::ViewportOutput::ViewportTexture));
        MountPreviewSampleAssets(harness.vfs, harness.assets);
        ASSERT_TRUE(
            harness.resources
                .Load<duct::resource::MeshResource>(duct::scene_renderer::kPreviewMeshVfsPath)
                .IsOk());
        duct::resource::MaterialTextureSlots textures;
        if (!failUpload) {
            textures.baseColorMap.texture.assetId = duct::scene_renderer::kPreviewTextureAssetId;
        }
        ASSERT_TRUE(harness.resources
                        .RegisterLoaded(duct::scene_renderer::kPreviewMaterialVfsPath,
                                        duct::resource::MaterialResource{
                                            {1, 1, 1, 1}, 0, 0.5F, 1, {}, textures})
                        .IsOk());
        const auto entity = harness.sceneWorld.CreateEntity().Unwrap();
        harness.world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position = {0, 0,
                                                                                              -4};
        auto& renderer =
            harness.world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
        renderer.meshRef.assetId = duct::scene_renderer::kPreviewMeshAssetId;
        renderer.materials = {{duct::scene_renderer::kPreviewMaterialAssetId}};
        const auto views = MakeOppositeViews();
        auto begun = harness.BeginSceneFrame(MakeViewOutputs(views));
        ASSERT_TRUE(begun.IsOk());
        auto [token, snapshot] = std::move(begun).Unwrap();
        ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
        harness.device.SetFailNextWriteBuffer(failUpload);
        duct::render::FrameContext context;
        auto extracted = harness.runtime->Extract(snapshot, context, views);
        ASSERT_TRUE(extracted.IsErr());
        duct::frame_graph::Graph graph;
        EXPECT_TRUE(
            harness.runtime->BuildFrameGraph(snapshot, context, {.frameGraph = graph}).IsErr());
        for (const auto& view : views) {
            auto report = harness.runtime->GetOutputContent(view.outputId);
            ASSERT_TRUE(report.IsOk());
            ASSERT_TRUE(report.Unwrap().has_value());
            EXPECT_EQ(report.Unwrap()->completeness, duct::render::OutputCompleteness::Failed);
            ASSERT_TRUE(report.Unwrap()->failure.has_value());
            EXPECT_EQ(duct::FormatError(*report.Unwrap()->failure),
                      duct::FormatError(extracted.GetError()));
        }
        ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
        ASSERT_TRUE(
            harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
        ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
        harness.Shutdown();
    }
}

TEST(RenderRuntimeInstance, OutputContentCountsEachWorldAndDoesNotReuseUnrequestedView) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false, nullptr,
                                      duct::render_runtime::ViewportOutput::ViewportTexture));
    MountPreviewSampleAssets(harness.vfs, harness.assets);
    ASSERT_TRUE(harness.resources
                    .Load<duct::resource::MeshResource>(duct::scene_renderer::kPreviewMeshVfsPath)
                    .IsOk());
    ASSERT_TRUE(harness.resources
                    .RegisterLoaded(duct::scene_renderer::kPreviewMaterialVfsPath,
                                    duct::resource::MaterialResource{})
                    .IsOk());
    ASSERT_TRUE(
        harness.assets
            .RegisterAsset(duct::scene_renderer::kEditorBoxMeshAssetId,
                           duct::scene_renderer::kEditorBoxMeshVfsPath,
                           duct::resource::Traits<duct::resource::MeshResource>::GetTypeHash())
            .IsOk());
    duct::ecs::World previewWorld;
    duct::scene::World previewScene(previewWorld);
    duct::scene::ComputeWorldTransforms previewTransforms(previewWorld);
    for (const bool preview : {false, true}) {
        auto& scene = preview ? previewScene : harness.sceneWorld;
        auto& world = preview ? previewWorld : harness.world;
        const auto entity = scene.CreateEntity().Unwrap();
        world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position = {0, 0, -4};
        auto& renderer = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
        renderer.meshRef.assetId = preview ? duct::scene_renderer::kEditorBoxMeshAssetId
                                           : duct::scene_renderer::kPreviewMeshAssetId;
        renderer.materials = {{duct::scene_renderer::kPreviewMaterialAssetId}};
    }
    auto attached = harness.runtime->AttachWorld({.world = &previewWorld,
                                                  .sceneWorld = &previewScene,
                                                  .computeWorldTransforms = &previewTransforms});
    ASSERT_TRUE(attached.IsOk());
    auto main = MakeOppositeViews().front();
    auto preview = main;
    preview.outputId = {"test.preview"};
    preview.world = duct::render_runtime::ViewAttachedWorld{attached.Unwrap()};
    const auto outputs = MakeViewOutputs({main, preview});
    for (const bool requestPreview : {true, false}) {
        auto begun = harness.BeginSceneFrame(outputs);
        ASSERT_TRUE(begun.IsOk());
        auto [token, snapshot] = std::move(begun).Unwrap();
        ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
        duct::render::FrameContext context;
        std::vector views{main};
        if (requestPreview)
            views.push_back(preview);
        ASSERT_TRUE(harness.runtime->Extract(snapshot, context, views).IsOk());
        duct::frame_graph::Graph graph;
        const duct::rhi::FrameResourceContext frame{token.GetFrameSlot().Unwrap().value, 2,
                                                    snapshot.serial.value};
        const duct::rhi::AcquiredPresentationTarget acquired[]{
            {.target = harness.device.PrimaryPresentationTarget(),
             .info = harness.device
                         .GetPresentationTargetInfo(harness.device.PrimaryPresentationTarget())
                         .Unwrap()}};
        auto built = harness.runtime->BuildFrameGraph(
            snapshot, context,
            {.frameGraph = graph, .frameResource = frame, .acquiredPresentationTargets = acquired});
        ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
        auto mainReport = harness.runtime->GetOutputContent(main.outputId);
        ASSERT_TRUE(mainReport.IsOk());
        ASSERT_TRUE(mainReport.Unwrap().has_value());
        EXPECT_EQ(mainReport.Unwrap()->completeness, duct::render::OutputCompleteness::Complete);
        EXPECT_EQ(mainReport.Unwrap()->skippedObjectCount, 0U);
        EXPECT_EQ(mainReport.Unwrap()->drawnObjectCount, 1U);
        auto previewReport = harness.runtime->GetOutputContent(preview.outputId);
        ASSERT_TRUE(previewReport.IsOk());
        ASSERT_EQ(previewReport.Unwrap().has_value(), requestPreview);
        if (requestPreview) {
            EXPECT_EQ(previewReport.Unwrap()->completeness,
                      duct::render::OutputCompleteness::Incomplete);
            EXPECT_EQ(previewReport.Unwrap()->skippedObjectCount, 1U);
            EXPECT_EQ(previewReport.Unwrap()->drawnObjectCount, 0U);
        }
        ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
        ASSERT_TRUE(
            harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
        ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
        graph.Reset();
    }
    ASSERT_TRUE(harness.runtime->DetachWorld(attached.Unwrap()).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, SecondViewBuildFailureAbortsWholeGraph) {
    class FailingOverlay final : public duct::render::OverlayPass {
      public:
        int calls = 0;
        auto Build(duct::render::OverlayFrameContext& context) -> duct::Result<void> override {
            if (++calls == 2) {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                               "second view overlay rejected",
                                               duct::ErrorSubsystem::Rendering);
            }
            return context.frameGraph.GetBuilder().BeginPass(
                "overlay/" + context.expectedIdentity.outputId.value,
                duct::frame_graph::PassType::Graphics,
                [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); });
        }
    };
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false, nullptr,
                                      duct::render_runtime::ViewportOutput::ViewportTexture));
    auto overlay = std::make_shared<FailingOverlay>();
    ASSERT_TRUE(harness.runtime
                    ->ConfigureOverlayPasses({.passes = {{.id = "second-view-failure",
                                                          .readsSceneDepth = false,
                                                          .pass = overlay}}})
                    .IsOk());
    const auto views = MakeOppositeViews();
    auto begun = harness.BeginSceneFrame(MakeViewOutputs(views));
    ASSERT_TRUE(begun.IsOk());
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext context;
    ASSERT_TRUE(harness.runtime->Extract(snapshot, context, views).IsOk());
    duct::frame_graph::Graph graph;
    const duct::rhi::FrameResourceContext frame{token.GetFrameSlot().Unwrap().value, 2,
                                                snapshot.serial.value};
    const duct::rhi::AcquiredPresentationTarget acquired[]{
        {.target = harness.device.PrimaryPresentationTarget(),
         .info =
             harness.device.GetPresentationTargetInfo(harness.device.PrimaryPresentationTarget())
                 .Unwrap()}};
    const auto submissionsBefore = harness.device.GetSubmitAndPresentCount();
    auto built = harness.runtime->BuildFrameGraph(
        snapshot, context,
        {.frameGraph = graph, .frameResource = frame, .acquiredPresentationTargets = acquired});
    ASSERT_TRUE(built.IsErr());
    EXPECT_EQ(built.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(overlay->calls, 2);
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::NoActiveInputs);
    for (const auto& view : views) {
        EXPECT_FALSE(harness.runtime->GetPublishedSceneColor(view.outputId).has_value());
        EXPECT_FALSE(harness.runtime->GetPublishedDisplayColor(view.outputId).has_value());
        EXPECT_TRUE(harness.runtime->ReadPublishedFrame(snapshot.serial, view.outputId).IsErr());
    }
    EXPECT_EQ(harness.device.GetSubmitAndPresentCount(), submissionsBefore);
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
    graph.Reset();
    harness.Shutdown();
}

} // namespace duct::tests::rendering::runtime_fixture
