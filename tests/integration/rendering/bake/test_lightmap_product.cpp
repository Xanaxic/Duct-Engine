#include "editor-app/app/product/editor_lighting_bake.h"
#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workbench/document/editor_scene_file_io.h"
#include "engine/camera/camera_system.h"
#include "engine/core/config/project_config.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/lightmap_codec.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/scene_serializer.h"
#include "tests/shared/rendering/forward_gpu_scene.h"
#include "tests/shared/rendering/gpu_failure_evidence.h"
#include "tests/shared/rendering/presentation_clear_frame.h"
#include "tests/shared/rendering/rhi_resource_test_context.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>
#include <utility>

namespace {
using namespace duct;
using namespace duct::rhi;
using namespace duct::tests::rendering;

auto SubmitBakeFrame(GpuWindowTestContext& context, editor::LightingBake& bake,
                     GpuRetirementToken rollback) -> Result<void> {
    auto& device = *context.device;
    DUCT_TRY_ASSIGN(auto active, BeginPresentationFrame(device, context.primaryPresentationTarget));
    const auto record = [&]() -> Result<CommandList*> {
        DUCT_TRY_ASSIGN(auto* commands, device.BeginCommandList());
        DUCT_TRY(commands->Begin());
        frame_graph::Graph graph;
        DUCT_TRY(bake.AppendEncoding(graph, active.frame, rollback));
        DUCT_TRY(graph.Compile());
        DUCT_TRY(graph.Execute(device, *commands, {}));

        const auto& target = active.acquired.front();
        RenderingInfo rendering;
        rendering.colorAttachment.target = {.kind =
                                                RenderingAttachmentTargetKind::PresentationTarget,
                                            .presentationTarget = target.target};
        rendering.colorAttachment.format = target.info.colorFormat;
        rendering.colorAttachment.loadOp = LoadOp::Clear;
        rendering.colorAttachment.finalState = ResourceState::Present;
        rendering.renderWidth = target.info.width;
        rendering.renderHeight = target.info.height;
        DUCT_TRY(commands->BeginRendering(rendering));
        DUCT_TRY(commands->EndRendering());
        DUCT_TRY(commands->End());
        return Result<CommandList*>::Ok(commands);
    };
    auto recorded = record();
    if (recorded.IsErr()) {
        auto error = std::move(recorded).TakeError();
        if (auto aborted = bake.FinishFrame(active.frame, std::nullopt); aborted.IsErr())
            error = std::move(error).WithRelated(std::move(aborted).TakeError());
        if (auto aborted = device.AbortPresentationBatch(std::move(active.batch)); aborted.IsErr())
            error = std::move(error).WithRelated(std::move(aborted).TakeError());
        return Result<void>::Err(std::move(error));
    }
    auto result = device.SubmitAndPresent(std::move(active.batch), *recorded.Unwrap());
    if (result.IsErr()) {
        DUCT_TRY(bake.FinishFrame(active.frame, std::nullopt));
        return Result<void>::Err(std::move(result).TakeError());
    }
    auto& outcome = result.Unwrap();
    if (const auto* tracked = std::get_if<SubmittedPresentationBatch>(&outcome)) {
        DUCT_TRY(bake.FinishFrame(active.frame,
                                  GpuRetirementToken{.queue = GpuQueueClass::Graphics,
                                                     .progress = tracked->Progress(),
                                                     .frameSerial = active.frame.frameSerial}));
    } else {
        bake.NotifyUntrackableSubmission();
    }
    return ConsumeSubmitAndPresentOutcome(std::move(result));
}

TEST(LightmapProductTiming, WarmBakeWithoutViewportReadback) {
    using Clock = std::chrono::steady_clock;
    const auto source =
        duct::tests::rendering::detail::ReadEnvironmentVariable("DUCT_LIGHTMAP_TIMING_PROJECT");
    ASSERT_TRUE(source.IsOk()) << FormatError(source.GetError());
    if (!source.Unwrap())
        GTEST_SKIP() << "Set DUCT_LIGHTMAP_TIMING_PROJECT to a disposable real-content project";
    const auto project = config::LoadProject(*source.Unwrap());
    ASSERT_TRUE(project.IsOk()) << FormatError(project.GetError());
    const auto diagnostics = duct::tests::rendering::detail::ReadEnvironmentVariable(
        "DUCT_LIGHTMAP_TRACE_DIAGNOSTIC_OUTPUT");
    ASSERT_TRUE(diagnostics.IsOk()) << FormatError(diagnostics.GetError());
    const auto packages = duct::tests::rendering::detail::ReadEnvironmentVariable(
        "DUCT_LIGHTMAP_TRACE_DIAGNOSTIC_SHADERS");
    ASSERT_TRUE(packages.IsOk()) << FormatError(packages.GetError());
    ASSERT_EQ(diagnostics.Unwrap().has_value(), packages.Unwrap().has_value());
    const auto tracePairs = duct::tests::rendering::detail::ReadEnvironmentVariable(
        "DUCT_LIGHTMAP_TRACE_DIAGNOSTIC_PAIRS");
    ASSERT_TRUE(tracePairs.IsOk()) << FormatError(tracePairs.GetError());
    const auto roiPairs = duct::tests::rendering::detail::ReadEnvironmentVariable(
        "DUCT_LIGHTMAP_TRACE_DIAGNOSTIC_NINE_PAGE_PAIRS");
    ASSERT_TRUE(roiPairs.IsOk()) << FormatError(roiPairs.GetError());
    ASSERT_FALSE(roiPairs.Unwrap() && !diagnostics.Unwrap());
    auto setup = CreateGpuWindowTestContext({.windowTitle = "Lightmap bake timing",
                                             .width = 64,
                                             .height = 64,
                                             .validationPolicy = ValidationPolicy::Disabled,
                                             .preferredBackend = kResourceBackend,
                                             .surfaceIntent = kResourceSurface,
                                             .vsync = platform::VsyncMode::Off});
    ASSERT_EQ(setup.status, GpuWindowSetupStatus::Ready) << setup.message;
    auto& context = setup.context;
    ForwardGpuScene scene;
    ASSERT_TRUE(scene.scene.InitializeSnapshotCodecs().IsOk());
    const auto start =
        scene.Start(context, packages.Unwrap().value_or(DUCT_SHADER_PACKAGE_ROOT),
                    {.output = render_runtime::ViewportOutput::ViewportTexture}, {17});
    ASSERT_TRUE(start.IsOk()) << FormatError(start.GetError());

    editor::ProjectAssets assets;
    ASSERT_TRUE(assets.Open(project.Unwrap(), scene.Jobs(), &scene.assets, &scene.vfs).IsOk());
    ASSERT_TRUE(assets.CompleteInitialQuery().IsOk());
    ASSERT_TRUE(
        scene.vfs.Mount({.virtualRoot = "/engine", .physicalRoot = DUCT_ENGINE_RESOURCE_DIR})
            .IsOk());
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(scene_renderer::kDefaultEnvironmentAssetId,
                                   scene_renderer::kDefaultEnvironmentVfsPath,
                                   resource::Traits<resource::EnvironmentResource>::GetTypeHash())
                    .IsOk());
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    const auto file = project.Unwrap().contentRoot / project.Unwrap().defaultScene;
    const auto bytes = editor::ReadBinaryFile(file);
    ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
    const auto loaded = serializer.LoadForEditing(scene.scene, bytes.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    scene.world.ForEachEntityWith<scene::MeshRenderer>(
        [](auto, auto& mesh) { mesh.mobility = scene::MeshMobility::Static; });
    editor_framework::CommandStack commands;
    auto document =
        editor::SceneDocument::Create({}, scene.scene, serializer, commands, {}, 1, true);
    ASSERT_TRUE(document.IsOk()) << FormatError(document.GetError());

    editor::LightingBake bake(scene.resources, scene.assets, *context.gpuRuntime, *scene.runtime,
                              scene.Jobs());
    ASSERT_TRUE(bake.InitializeShaders(*scene.shaderLibrary).IsOk());
    editor::LightingBakeRequest request{
        .world = &scene.scene,
        .document = document.Unwrap().get(),
        .documentGeneration = [] { return 1U; },
        .environmentFallback =
            scene_renderer::RenderSceneEnvironmentFallback{
                .environmentAssetId = scene_renderer::kDefaultEnvironmentAssetId},
        .mode = editor::LightingBakeMode::LightmapsOnly};
    if (diagnostics.Unwrap()) {
        if (roiPairs.Unwrap()) {
            ASSERT_TRUE(scene.scene.SetLightmapBakeSettings({16.F, 2048}).IsOk());
            request.quality.lightmapPairs =
                static_cast<std::uint32_t>(std::stoul(*roiPairs.Unwrap()));
        } else {
            ASSERT_TRUE(scene.scene.SetLightmapBakeSettings({3.1F, 1024}).IsOk());
            request.quality.lightmapPairs =
                tracePairs.Unwrap() ? static_cast<std::uint32_t>(std::stoul(*tracePairs.Unwrap()))
                                    : 1;
        }
    } else {
        request.rayBakeBackend = editor::RayBakeBackendPreference::Hardware;
    }

    const auto observed = bake.Observe(request, false, assets, 0);
    ASSERT_TRUE(observed.IsOk()) << FormatError(observed.GetError());

    const auto rollback = context.device->IssueCompletedRetirementToken(GpuQueueClass::Graphics,
                                                                        "lightmap_timing_rollback");
    ASSERT_TRUE(rollback.IsOk()) << FormatError(rollback.GetError());

    // First bake warms normal caches; the second performs a full bake into a new resource.
    for (const bool warm : {false, true}) {
        const auto begin = Clock::now();
        const auto started = bake.Request(request);
        ASSERT_TRUE(started.IsOk()) << FormatError(started.GetError());
        const auto deadline = begin + std::chrono::minutes(4);
        while (bake.HasWork() && Clock::now() < deadline) {
            (void)context.platform->PollEvents();
            context.gpuRuntime->CollectRetired();
            ASSERT_TRUE(assets.Poll().IsOk());
            const auto polled = bake.Observe(request, false, assets, 0);
            ASSERT_TRUE(polled.IsOk()) << FormatError(polled.GetError());
            if (!bake.HasWork())
                break;
            const auto frame = SubmitBakeFrame(context, bake, rollback.Unwrap());
            ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        }
        ASSERT_FALSE(bake.HasWork()) << bake.StatusText();
        ASSERT_NE(scene.scene.GetLightmaps(), nullptr) << bake.StatusText();
        EXPECT_EQ(bake.Status().worldClones, 1u);
        EXPECT_EQ(bake.Status().raySceneBuilds, 1u);
        EXPECT_EQ(bake.Status().maskAlphaUploads, 1u);
        if (diagnostics.Unwrap()) {
            const auto atlas = scene.resources.Get(scene.scene.GetLightmaps()->atlas);
            ASSERT_TRUE(atlas.IsOk()) << FormatError(atlas.GetError());
            const auto saved = resource::WriteLightmapFile(
                *diagnostics.Unwrap(), atlas.Unwrap().get().GetDesc(), std::atomic_bool{false});
            ASSERT_TRUE(saved.IsOk()) << FormatError(saved.GetError());
            break;
        }

        std::printf("[Lightmap no viewport readback] warm=%d quality=%u seconds=%.3f\n",
                    warm ? 1 : 0,
                    static_cast<unsigned>(scene.scene.GetLightmapBakeSettings().quality),
                    std::chrono::duration<double>(Clock::now() - begin).count());
        std::fflush(stdout);
    }
    ASSERT_TRUE(bake.Shutdown().IsOk());
    ASSERT_TRUE(scene.scene.SetLightmaps(nullptr).IsOk());
    assets.Close();
}
} // namespace
