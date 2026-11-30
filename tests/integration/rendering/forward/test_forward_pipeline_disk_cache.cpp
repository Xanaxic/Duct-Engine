#include "engine/application/application.h"
#include "engine/application/pipeline_cache_file.h"
#include "engine/camera/camera_system.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/math/packing.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/overlays/editor_selection_outline.h"
#include "engine/rendering/render_core/frame_context.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/resource/mesh_artifact.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "tests/shared/rendering/forward_gpu_scene.h"
#include "tests/shared/temp_dir.h"

#include <chrono>
#include <format>

#include "forward_frame_fixture.h"

namespace duct::tests::rendering::forward_fixture {
namespace {

using Clock = std::chrono::steady_clock;

auto ElapsedNs(Clock::time_point begin) -> std::uint64_t {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - begin).count());
}

constexpr render::Extent2D kExtent{128, 128};
const render::OutputId kOutput{"pipeline-cache.fixture"};

struct Workload {
    render::ObjectMaskRequest mask;
    std::shared_ptr<const scene::LightmapSet> lightmaps;
    ecs::EntityHandle sun;
};

auto AuthorWorkload(ForwardGpuScene& scene, Workload& workload) -> Result<void> {
    constexpr AssetId receiverMesh{0x7c10, 1}, plainMesh{0x7c10, 2}, maskedMesh{0x7c10, 3};
    constexpr AssetId opaque{0x7c11, 1}, masked{0x7c11, 2};
    constexpr core::ArtifactId artifact{0x7c12, 1};
    constexpr core::SceneEntityId receiverId{0x7c13, 1};

    auto mesh = MakeQuadMesh(-.42F, .42F, -.5F, .5F);
    auto vertices = mesh.GetVertices();
    std::vector<StaticMeshVertex> withUv(vertices.begin(), vertices.end());
    for (auto& vertex : withUv)
        vertex.texCoord1 = vertex.texCoord0;
    const auto receiverPath = resource::MeshArtifactKey(artifact);
    MeshResource receiverResource(std::move(withUv), {0, 1, 2, 0, 2, 3},
                                  std::vector<MeshResource::SubMesh>{{0, 6, 0}});
    DUCT_TRY(
        scene.resources.RegisterLoaded(receiverPath, std::move(receiverResource)).Map([](auto) {}));
    DUCT_TRY(scene.assets.RegisterAsset(receiverMesh, receiverPath,
                                        resource::Traits<MeshResource>::GetTypeHash(), artifact));
    RegisterMesh(scene.resources, scene.assets, plainMesh, "/pso/opaque.mesh",
                 MakeQuadMesh(-.95F, -.55F, -.7F, .7F));
    RegisterMesh(scene.resources, scene.assets, maskedMesh, "/pso/masked.mesh",
                 MakeQuadMesh(.55F, .95F, -.4F, .7F));
    RegisterMaterial(scene.resources, scene.assets, opaque, "/pso/opaque.mat",
                     {.85F, .35F, .2F, 1.F}, MaterialAlphaMode::Opaque);
    RegisterMaterial(scene.resources, scene.assets, masked, "/pso/masked.mat", {.2F, .8F, .4F, .8F},
                     MaterialAlphaMode::Mask);

    DUCT_TRY_ASSIGN(auto receiver, scene.scene.CreateEntityWithId(receiverId));
    DUCT_TRY_ASSIGN(auto rendered, scene.world.AddComponent<scene::MeshRenderer>(receiver));
    rendered.get().meshRef.assetId = receiverMesh;
    rendered.get().materials = {{.assetId = opaque}};
    rendered.get().mobility = scene::MeshMobility::Static;
    AddRenderable(scene.scene, scene.world, plainMesh, opaque, 0, &workload.mask);
    AddRenderable(scene.scene, scene.world, maskedMesh, masked, .1F);

    const scene::LightmapSurface surface{
        .mesh = receiverMesh, .artifact = artifact, .uvScaleBias = {1.F, 1.F, 0.F, 0.F}};
    resource::LightmapResourceDesc atlas{.pageWidth = 4, .pageHeight = 4};
    atlas.surfaces.push_back({.entity = receiverId,
                              .mesh = surface.mesh,
                              .artifact = surface.artifact,
                              .uvScaleBias = surface.uvScaleBias});
    std::vector<std::uint16_t> planes(2 * 4 * 4 * 4);
    for (unsigned pixel = 0; pixel < 16; ++pixel) {
        planes[4 * pixel] = math::FloatToHalfBits(1.F);
        planes[4 * pixel + 1] = math::FloatToHalfBits(.25F);
        planes[4 * pixel + 3] = math::FloatToHalfBits(1.F);
    }
    const auto bytes = std::as_bytes(std::span{planes});
    atlas.planes = resource::LightmapPlaneSource::FromMemory(
        std::vector<std::byte>(bytes.begin(), bytes.end()));
    DUCT_TRY_ASSIGN(auto handle, scene.resources.RegisterLoaded(
                                     "/pso/atlas", resource::LightmapResource(std::move(atlas))));
    auto lightmaps = std::make_shared<scene::LightmapSet>();
    lightmaps->atlas = handle;
    lightmaps->surfaces.emplace(receiverId, surface);
    workload.lightmaps = std::move(lightmaps);

    DUCT_TRY_ASSIGN(workload.sun, scene.scene.CreateEntity());
    DUCT_TRY(scene.scene.SetTransform(workload.sun, {.rotation = math::Quat{1, 0, 0, 0}}));
    DUCT_TRY_ASSIGN(auto directional,
                    scene.world.AddComponent<scene::DirectionalLight>(workload.sun));
    directional.get().castsShadow = false;
    directional.get().intensity = 2.F;
    DUCT_TRY_ASSIGN(auto sky, scene.scene.CreateEntity());
    DUCT_TRY_ASSIGN(auto environment, scene.world.AddComponent<scene::EnvironmentComponent>(sky));
    constexpr AssetId environmentId{0x7c14, 1};
    constexpr auto environmentPath = "/pso/bloom-environment";
    resource::EnvironmentResourceDesc skyPixels;
    skyPixels.envCubemapSize = skyPixels.irradianceSize = skyPixels.prefilterSize = 1;
    skyPixels.envCubemapMipLevels = skyPixels.prefilterMipLevels = 1;
    skyPixels.envCubemapPixels.resize(48);
    skyPixels.irradiancePixels.resize(48);
    skyPixels.prefilterPixels.resize(48);
    DUCT_TRY_ASSIGN(auto cpu, resource::CreateEnvironmentResource(std::move(skyPixels)));
    DUCT_TRY(
        scene.assets.RegisterAsset(environmentId, environmentPath,
                                   resource::Traits<resource::EnvironmentResource>::GetTypeHash()));
    DUCT_TRY(scene.resources.RegisterLoaded(environmentPath, std::move(cpu)).Map([](auto) {}));
    constexpr auto lutPath = "/pso/brdf.texture";
    DUCT_TRY(
        scene.assets.RegisterAsset(scene_renderer::kBrdfLutAssetId, lutPath,
                                   resource::Traits<resource::TextureResource>::GetTypeHash()));
    DUCT_TRY(
        scene.resources
            .RegisterLoaded(lutPath,
                            resource::TextureResource{1, 1, resource::TextureFormat::R16G16_SFloat,
                                                      std::vector<std::byte>(4), 1})
            .Map([](auto) {}));
    environment.get().environment.assetId = environmentId;
    environment.get().bloomEnabled = true;
    environment.get().bloomThreshold = .1F;
    return Result<void>::Ok();
}

auto ConfigureOverlays(ForwardGpuScene& scene, rhi::Device& device) -> Result<void> {
    DUCT_TRY_ASSIGN(auto grid, render_overlays::AnalyticGridPass::Create(
                                   {.device = &device, .shaderLibrary = &*scene.shaderLibrary}));
    const std::array grids{render_overlays::AnalyticGridViewConfig{
        kOutput, {.minorSpacing = .2F, .planeOffset = -.4F}}};
    DUCT_TRY(grid->SetConfigs(grids));
    DUCT_TRY_ASSIGN(auto outline, render_overlays::EditorSelectionOutlinePass::Create(
                                      {.device = &device, .shaderLibrary = &*scene.shaderLibrary}));
    DUCT_TRY(outline->SetConfig({.visibleColor = {1, 0, 0, 1}, .occludedColor = {0, 1, 0, 1}}));
    return scene.runtime->ConfigureOverlayPasses(
        {.passes = {{.id = "grid", .readsSceneDepth = true, .pass = std::move(grid)},
                    {.id = "outline", .readsSceneDepth = true, .pass = std::move(outline)}}});
}

TEST(ForwardPipelineDiskCache, RendersAndRetiresRealGraphicsAndComputePipelines) {
    auto output = detail::ReadEnvironmentVariable("DUCT_PSO_TEST_OUTPUT");
    ASSERT_TRUE(output.IsOk()) << FormatError(output.GetError());
    auto stage = detail::ReadEnvironmentVariable("DUCT_PSO_TEST_STAGE");
    ASSERT_TRUE(stage.IsOk()) << FormatError(stage.GetError());
    const auto mode = stage.Unwrap().value_or("cold");
    const bool timing = mode.starts_with("timing-");
    const bool disabled = mode == "timing-disabled";
    const bool taa = mode != "start-taa-off";
    const bool warm = mode.ends_with("warm") || !taa;
    auto temp = TempDir::Create("pipeline-cache");
    ASSERT_TRUE(temp.IsOk()) << FormatError(temp.GetError());
    auto path = temp.Unwrap().Path();
    if (output.Unwrap()) {
        const auto decoded = io::PathFromUtf8(*output.Unwrap());
        ASSERT_TRUE(decoded.IsOk()) << FormatError(decoded.GetError());
        path = decoded.Unwrap();
    }
    const auto cacheDirectory = path / (mode == "read-only" ? "cache" : ".");
    RequiredValidationDiagnosticsGuard validation;
    const auto started = Clock::now();
    auto setup = CreateGpuWindowTestContext({
        .windowTitle = "Pipeline cache Forward",
        .width = kExtent.width,
        .height = kExtent.height,
        .validationPolicy =
            timing ? rhi::ValidationPolicy::Disabled : rhi::ValidationPolicy::Required,
        .preferredBackend = kBackend,
        .surfaceIntent = kSurfaceIntent,
        .enableGpuBasedValidation = !timing,
        .indexedTable = rhi::IndexedTableReservation{},
    });
    ASSERT_EQ(setup.status, GpuWindowSetupStatus::Ready) << setup.message;
    auto& device = *setup.context.device;
    if (!timing)
        validation.Arm(device, kBackend);
    const auto deviceReady = Clock::now();

    auto cache =
        app::StartPipelineDiskCache(device,
                                    {.mode = disabled ? app::PipelineDiskCacheMode::Disabled
                                                      : app::PipelineDiskCacheMode::Directory,
                                     .directory = cacheDirectory},
                                    DUCT_SHADER_DIR);
    ASSERT_TRUE(cache.IsOk()) << FormatError(cache.GetError());
    EXPECT_EQ(cache.Unwrap().has_value(), !disabled);
    ForwardGpuScene scene;
    Workload workload;
    ASSERT_NO_FATAL_FAILURE({
        const auto authored = AuthorWorkload(scene, workload);
        ASSERT_TRUE(authored.IsOk()) << FormatError(authored.GetError());
    });
    const auto created = scene.Start(
        setup.context, DUCT_SHADER_DIR,
        {.output = render_runtime::ViewportOutput::ViewportTexture,
         .preserveSceneDepth = true,
         .environmentPolicy = render_runtime::EnvironmentPolicy::AllowNoEnvironment},
        kRenderOwner, nullptr,
        {.antiAliasing = taa ? config::AntiAliasingMode::TAA : config::AntiAliasingMode::Off});
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    const auto startup = device.GetPipelineCacheStats();
    EXPECT_EQ(startup.prewarmCandidates, warm ? 3U + static_cast<unsigned>(taa) : 0U);
    EXPECT_EQ(startup.prewarmAttempted, startup.prewarmCandidates);
    EXPECT_EQ(startup.prewarmedPipelines, startup.prewarmAttempted);
    EXPECT_EQ(startup.prewarmedThenUsed, 0U);
    if (!timing) {
        const auto whileLive = device.ExportPipelineCacheData();
        ASSERT_TRUE(whileLive.IsErr());
        EXPECT_EQ(whileLive.GetError().Code(), ErrorCode::InvalidState);
        const auto lateInit = device.InitializePipelineCache({});
        ASSERT_TRUE(lateInit.IsErr());
        EXPECT_EQ(lateInit.GetError().Code(), ErrorCode::InvalidState);
    }
    const auto overlays = ConfigureOverlays(scene, device);
    ASSERT_TRUE(overlays.IsOk()) << FormatError(overlays.GetError());
    auto camera = MakeExternalCameraView();
    ASSERT_TRUE(camera.IsOk()) << FormatError(camera.GetError());

    std::uint64_t firstSubmitNs = 0, firstPrepassSubmitNs = 0;
    auto draw = [&](bool prepass, bool shadows = false) {
        const auto frameBegin = Clock::now();
        return RenderAndReadViewport(
            *setup.context.platform, device, setup.context.primaryPresentationTarget,
            *scene.runtime, *scene.lifecycle, camera.Unwrap(), {},
            {{.outputId = kOutput,
              .camera = render_runtime::ViewExternalCamera{camera.Unwrap()},
              .extent = kExtent,
              .objectMask = workload.mask,
              .enableDepthNormalPrepass = prepass}},
            nullptr, {}, nullptr,
            [&] {
                if (!prepass)
                    firstSubmitNs = ElapsedNs(frameBegin);
                else if (!shadows)
                    firstPrepassSubmitNs = ElapsedNs(frameBegin);
            },
            [&](frame_graph::Graph& graph) -> Result<void> {
                EXPECT_GE(scene.runtime->GetFrameDiagnostics().preparedGeometryCount, 3U);
                const auto hasPass = [&](std::string_view name) {
                    return std::ranges::any_of(
                        graph.GetBuilder().GetDeclarations(),
                        [&](const auto& pass) { return pass.name.starts_with(name); });
                };
                EXPECT_EQ(hasPass("scene_depth_normal/"), prepass);
                EXPECT_EQ(hasPass("shadow_depth_"), shadows);
                EXPECT_EQ(hasPass("taa_resolve/"), prepass && taa);
                for (const auto* name : {"scene_color/", "bloom_", "analytic_grid_overlay/",
                                         "editor_selection_outline/"}) {
                    EXPECT_TRUE(hasPass(name)) << name;
                }
                return Result<void>::Ok();
            });
    };
    const auto first = draw(false);
    ASSERT_TRUE(first.IsOk()) << FormatError(first.GetError());
    const auto deviceToFirstFrameNs = ElapsedNs(deviceReady);
    const auto prepass = draw(true);
    ASSERT_TRUE(prepass.IsOk()) << FormatError(prepass.GetError());
    EXPECT_EQ(device.GetPipelineCacheStats().prewarmedThenUsed, startup.prewarmedPipelines);
    ASSERT_TRUE(scene.scene.SetLightmaps(workload.lightmaps).IsOk());
    scene.world.TryGetComponent<scene::DirectionalLight>(workload.sun)->castsShadow = true;
    const auto capture = draw(true, true);
    ASSERT_TRUE(capture.IsOk()) << FormatError(capture.GetError());
    ASSERT_EQ(capture.Unwrap().pixels.size(), kExtent.width * kExtent.height * 4);
    EXPECT_NE(ReadPixel(capture.Unwrap(), 4, 4).r, ReadPixel(capture.Unwrap(), 64, 64).r);
    const auto stopped = scene.Shutdown();
    ASSERT_TRUE(stopped.IsOk()) << FormatError(stopped.GetError());
    device.WaitIdle();
    if (cache.Unwrap()) {
        app::FinishPipelineDiskCache(device, *cache.Unwrap());
        const auto seed = app::ReadPipelineCacheFile(*cache.Unwrap());
        ASSERT_TRUE(seed.IsOk()) << FormatError(seed.GetError());
        ASSERT_TRUE(seed.Unwrap().has_value());
        EXPECT_FALSE(seed.Unwrap()->nativeBlob.empty());
        EXPECT_FALSE(seed.Unwrap()->directory.empty());
    }
    const auto stats = device.GetPipelineCacheStats();
    if (warm && taa && kBackend == rhi::Backend::D3D12) {
        EXPECT_GT(stats.graphicsSeedHits, 0U);
        EXPECT_GT(stats.computeSeedHits, 0U);
    }
    EXPECT_EQ(stats.recipeMismatches, 0U);
    if (output.Unwrap()) {
        const auto frame =
            io::WriteBinaryFileAtomic(path / (mode + ".rgba8"), capture.Unwrap().pixels);
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        const auto metrics = io::WriteTextFileAtomic(
            path / (mode + ".json"),
            std::format(
                R"({{"deviceCreateNs":{},"deviceToFirstReadbackNs":{},"firstFrameCpuNs":{},"firstPrepassFrameCpuNs":{},"nativeCreateNs":{},"nativeLoadNs":{},"slowestNativeNs":{},"graphicsHits":{},"computeHits":{},"graphicsSeedHits":{},"computeSeedHits":{},"misses":{},"unknown":{},"duplicateStores":{},"prewarmCandidates":{},"prewarmAttempted":{},"prewarmedPipelines":{},"prewarmedThenUsed":{},"prewarmNs":{}}})",
                std::chrono::duration_cast<std::chrono::nanoseconds>(deviceReady - started).count(),
                deviceToFirstFrameNs, firstSubmitNs, firstPrepassSubmitNs, stats.nativeCreateNs,
                stats.nativeLoadNs, stats.slowestNativeNs, stats.graphicsHits, stats.computeHits,
                stats.graphicsSeedHits, stats.computeSeedHits, stats.misses, stats.unknown,
                stats.duplicateStores, stats.prewarmCandidates, stats.prewarmAttempted,
                stats.prewarmedPipelines, stats.prewarmedThenUsed, stats.prewarmNs));
        ASSERT_TRUE(metrics.IsOk()) << FormatError(metrics.GetError());
    }
}

} // namespace
} // namespace duct::tests::rendering::forward_fixture
