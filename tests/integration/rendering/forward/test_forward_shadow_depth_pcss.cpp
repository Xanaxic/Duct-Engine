#include "csm_quality_evidence.h"
#include "editor-app/app/product/editor_lighting_bake.h"
#include "editor-app/app/product/editor_lighting_bake_inputs.h"
#include "editor-app/app/product/editor_lightmap_scene.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/product/interaction/editor_scene_interaction_session.h"
#include "editor-app/app/product/interaction/editor_selection_controller.h"
#include "editor-app/app/render/editor_thumbnail_preview.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_binding.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workbench/document/editor_scene_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_file_io.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "engine/application/gpu_frame_timer.h"
#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/config/engine_config.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/core/log/recent_log.h"
#include "engine/core/math/color.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/packing.h"
#include "engine/core/math/projection.h"
#include "engine/core/math/quat.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/overlays/editor_selection_outline.h"
#include "engine/rendering/overlays/world_line_overlay.h"
#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward/local_shadow_atlas.h"
#include "engine/rendering/pipelines/forward/scene_view_normal.h"
#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"
#include "engine/rendering/postprocess/exposure_pass.h"
#include "engine/rendering/postprocess/post_chain.h"
#include "engine/rendering/postprocess/tonemap_pass.h"
#include "engine/rendering/render_assets/environment/cube_radiance.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/render_runtime/hdr_cube_capture.h"
#include "engine/rendering/render_runtime/ray_bake_gpu_scene.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/rendering/render_runtime/render_view_request.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/scene_renderer.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/mesh_artifact.h"
#include "engine/resource/resource_load_request.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/lightmap_codec.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/viewport.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/ui/editor_documents/delete_entity_command.h"
#include "engine/ui/editor_documents/rename_entity_command.h"
#include "engine/ui/editor_documents/set_transform_command.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "runtime-app/runtime_project_scene.h"
#include "tests/integration/rendering/bake/irradiance_product_frame.h"
#include "tests/integration/rendering/bake/irradiance_scene_evidence.h"
#include "tests/shared/irradiance_volume_fixture.h"
#include "tests/shared/normal_transform_gltf.h"
#include "tests/shared/reflection_probe_fixture.h"
#include "tests/shared/rendering/forward_gpu_scene.h"
#include "tests/shared/rendering/gpu_failure_evidence.h"
#include "tests/shared/rendering/gpu_test_helpers.h"
#include "tests/shared/rendering/presentation_clear_frame.h"
#include "tests/shared/rendering/required_validation_diagnostics_guard.h"
#include "tests/shared/rendering/rhi_resource_test_context.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_importer/mesh_import.h"
#include "tools/asset_manifest_io/asset_manifest_json.h"
#include "tools/texture_codec/texture_codec.h"
#include <cstdlib>

#include <gtest/gtest.h>

#include "shaders/src/common/irradiance_bake_parameters.inc"
#include <algorithm>
#include <array>

#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#ifndef DUCT_SHADER_DIR
#define DUCT_SHADER_DIR ""
#endif

#include "forward_surface_fixture.h"

namespace duct::tests::rendering::forward_fixture {

class ForwardLocalShadowDepth : public ForwardIndirectLighting {
  protected:
    static constexpr auto kAtlas = duct::render_pipeline_forward::kLocalShadowAtlasSize;
    static constexpr std::uint32_t kTile = 128;
    static constexpr std::uint32_t kPitch = kAtlas * 4;

    auto BeginScene() -> duct::Result<void> {
        DUCT_TRY(Prepare(255));
        scene_->world.ForEachEntityWith<duct::scene::MeshRenderer>(
            [](auto, auto& renderer) { renderer.visible = false; });
        RegisterMaterial(scene_->resources, scene_->assets, kOpaque, "/shadow/opaque.mat",
                         {1, 1, 1, 1}, MaterialAlphaMode::Opaque, true);
        RegisterMaterial(scene_->resources, scene_->assets, kMask, "/shadow/mask.mat", {1, 1, 1, 1},
                         MaterialAlphaMode::Mask, true);
        return duct::Result<void>::Ok();
    }

    auto Quad(float z, const float3& direction, float extent, bool mask = false,
              bool mirror = false, float3 offset = {}) -> duct::Result<duct::ecs::EntityHandle> {
        using namespace duct;
        const auto mesh = AssetId{0x8500, ++meshSerial_};
        auto geometry = [&] {
            auto quad = MakeQuadMesh(-extent, extent, -extent, extent);
            if (!mask)
                return quad;
            const auto original = quad.GetVertices();
            std::vector<StaticMeshVertex> vertices(original.begin(), original.end());
            for (auto& v : vertices)
                v.color.w = v.position.x < 0 ? 0.F : 1.F;
            return MeshResource(std::move(vertices), {0, 1, 2, 0, 2, 3},
                                std::vector<MeshResource::SubMesh>{{0, 6, 0}});
        }();
        RegisterMesh(scene_->resources, scene_->assets, mesh,
                     ("/shadow/" + std::to_string(meshSerial_) + ".mesh").c_str(),
                     std::move(geometry));
        DUCT_TRY_ASSIGN(auto entity, scene_->scene.CreateEntity());
        scene::Transform pose;
        pose.rotation = math::TryFromToRotation({0, 0, 1}, direction).Unwrap();
        pose.position = direction * z + offset;
        if (mirror)
            pose.scale.x = -1;
        DUCT_TRY(scene_->scene.SetTransform(entity, pose));
        DUCT_TRY_ASSIGN(auto renderer, scene_->world.AddComponent<scene::MeshRenderer>(entity));
        renderer.get().meshRef.assetId = mesh;
        renderer.get().materials = {{mask ? kMask : kOpaque}};
        return Result<ecs::EntityHandle>::Ok(entity);
    }

    auto ReadAtlas(bool twoViews = false, bool abort = false, bool expected = true,
                   ViewportReadback* viewport = nullptr,
                   const std::function<void(const frame_graph::Builder&)>& inspect = {})
        -> duct::Result<std::vector<float>> {
        using namespace duct;
        namespace fg = frame_graph;
        auto& context = setup_->context;
        auto& device = *context.device;
        constexpr auto bytes = static_cast<std::uint64_t>(kPitch) * kAtlas;
        DUCT_TRY_ASSIGN(auto staging,
                        device.CreateBuffer({.size = expected ? bytes : 4,
                                             .usage = rhi::BufferUsage::TransferDst,
                                             .memoryUsage = rhi::MemoryUsage::GpuToCpu}));
        auto operation = [&]() -> Result<std::vector<float>> {
            DUCT_TRY_ASSIGN(auto camera, MakeExternalCameraView());
            std::vector<render_runtime::ViewRequest> views{
                {.outputId = {"forward_transparency.viewport"},
                 .camera = render_runtime::ViewExternalCamera{camera},
                 .extent = {96, 96}}};
            if (twoViews) {
                auto second = views.front();
                second.outputId.value = "local_shadow.second";
                views.push_back(second);
            }
            auto append = [&](fg::Graph& graph) -> Result<void> {
                auto& builder = graph.GetBuilder();
                if (inspect)
                    inspect(builder);
                const auto& passes = builder.GetDeclarations();
                const auto count = std::ranges::count_if(passes, [](const auto& pass) {
                    return pass.name.starts_with("local_shadow_atlas/");
                });
                EXPECT_EQ(count, expected ? 1 : 0);
                const auto& resources = builder.GetResourceDeclarations();
                const auto texture = std::ranges::find(resources, "local_shadow_atlas",
                                                       &fg::Builder::ResourceDeclaration::name);
                if (!expected) {
                    EXPECT_EQ(texture, resources.end());
                    return Result<void>::Ok();
                }
                if (texture == resources.end())
                    return Result<void>::Err(ErrorCode::InvalidState, "Missing local shadow atlas",
                                             ErrorSubsystem::Rendering);
                EXPECT_EQ(std::ranges::count_if(resources,
                                                [](const auto& resource) {
                                                    return resource.name == "local_shadow_atlas";
                                                }),
                          1);
                EXPECT_EQ(std::ranges::count_if(resources,
                                                [](const auto& resource) {
                                                    return resource.name == "local_shadow_metadata";
                                                }),
                          twoViews ? 2 : 1);
                EXPECT_EQ(texture->desc.width, kAtlas);
                EXPECT_EQ(texture->desc.height, kAtlas);
                EXPECT_EQ(texture->desc.mipLevels, 1U);
                EXPECT_EQ(texture->desc.format, rhi::Format::D32_SFloat);
                const auto source = texture->handle;
                const auto destination = builder.ImportBuffer(
                    "Raw D32 atlas readback", staging,
                    {.sizeBytes = bytes,
                     .usage = rhi::BufferUsage::TransferDst,
                     .memoryUsage = rhi::MemoryUsage::GpuToCpu,
                     .initialState = rhi::ResourceState::CopyDst,
                     .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                     .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
                DUCT_TRY(builder.BeginPass(
                    "Copy raw D32 atlas", fg::PassType::Copy,
                    [source, destination, abort](fg::ExecuteContext& ctx) -> Result<void> {
                        DUCT_TRY_ASSIGN(auto from,
                                        ctx.ResolveTexture(source, fg::FrameAccessIntent::Read));
                        DUCT_TRY_ASSIGN(
                            auto to, ctx.ResolveBuffer(destination, fg::FrameAccessIntent::Write));
                        if (abort)
                            return Result<void>::Err(ErrorCode::OperationCancelled,
                                                     "Discard recorded local shadow atlas frame",
                                                     ErrorSubsystem::Rendering);
                        return ctx.commandList.CopyTextureToBuffer(from, to, kPitch);
                    },
                    {.hasSideEffects = true}));
                DUCT_TRY(builder.Read(source, rhi::ResourceState::CopySrc,
                                      fg::FrameAccessStage::Transfer,
                                      fg::FrameQueueIntent::Graphics));
                return builder.Write(destination, rhi::ResourceState::CopyDst,
                                     fg::FrameAccessStage::Transfer,
                                     fg::FrameQueueIntent::Graphics);
            };
            DUCT_TRY_ASSIGN(auto color, RenderAndReadViewport(*context.platform, device,
                                                              context.primaryPresentationTarget,
                                                              *scene_->runtime, *scene_->lifecycle,
                                                              camera, {}, std::move(views), nullptr,
                                                              {}, nullptr, {}, append));
            if (viewport)
                *viewport = std::move(color);
            std::vector<float> depth;
            if (expected) {
                depth.resize(static_cast<std::size_t>(kAtlas) * kAtlas);
                DUCT_TRY(device.ReadBuffer(staging, 0, std::as_writable_bytes(std::span{depth})));
            }
            return Result<std::vector<float>>::Ok(std::move(depth));
        }();
        device.DestroyBuffer(staging);
        return operation;
    }

    static auto Pixel(std::span<const float> pixels, unsigned face, unsigned x = 64,
                      unsigned y = 64) -> float {
        const auto tx = kTile * ((face & 1) + ((face & 4) >> 1));
        const auto ty = kTile * ((face & 2) >> 1);
        return pixels[(ty + y) * kAtlas + tx + x];
    }
    static void RecordDepth(std::string_view name, std::span<const float> pixels, unsigned count) {
        const auto directory = duct::tests::rendering::detail::CurrentGpuGateEvidenceRoot();
        ASSERT_TRUE(directory.IsOk()) << FormatError(directory.GetError());
        if (!directory.Unwrap())
            return;
        const auto path = *directory.Unwrap() / (std::string(name) + ".f32");
        std::ofstream output(path, std::ios::binary);
        for (unsigned tile = 0; tile < count; ++tile) {
            const auto tx = kTile * ((tile & 1) + ((tile & 4) >> 1));
            const auto ty = kTile * ((tile & 2) >> 1);
            for (unsigned y = 0; y < kTile; ++y)
                output.write(reinterpret_cast<const char*>(pixels.data() + (ty + y) * kAtlas + tx),
                             kTile * sizeof(float));
        }
        EXPECT_TRUE(output.good()) << path;
    }

    static auto ExpectedDepth(float z, float farDepth) -> float {
        const float nearDepth =
            (std::min)(.01F * farDepth, std::clamp(farDepth / 2048.F, .00025F, .02F));
        return farDepth * (z - nearDepth) / (z * (farDepth - nearDepth));
    }

  private:
    static constexpr AssetId kOpaque{0x8501, 0};
    static constexpr AssetId kMask{0x8502, 0};
    std::uint64_t meshSerial_ = 0;
};

TEST_F(ForwardLocalShadowDepth, FirstFrameSharesMaskedTextureBetweenShadowAndBothColorViews) {
    using namespace duct;
    ASSERT_TRUE(BeginScene().IsOk());
    constexpr AssetId kTexture{0x8590, 1}, kMaterial{0x8590, 2};
    ASSERT_TRUE(scene_->assets
                    .RegisterAsset(kTexture, "/shadow/coverage.dtex",
                                   resource::Traits<resource::TextureResource>::GetTypeHash())
                    .IsOk());
    ASSERT_TRUE(
        scene_->resources
            .RegisterLoaded("/shadow/coverage.dtex",
                            resource::TextureResource(
                                2, 1, resource::TextureFormat::R8G8B8A8_UNorm,
                                {std::byte{255}, std::byte{255}, std::byte{255}, std::byte{0},
                                 std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}}))
            .IsOk());
    resource::MaterialTextureSlots slots;
    slots.baseColorMap.texture.assetId = kTexture;
    slots.baseColorMap.sampling.sampler.magFilter = resource::TextureFilter::Nearest;
    slots.baseColorMap.sampling.sampler.minFilter = resource::TextureMinFilter::Nearest;
    ASSERT_TRUE(scene_->assets
                    .RegisterAsset(kMaterial, "/shadow/coverage.mat",
                                   resource::Traits<resource::MaterialResource>::GetTypeHash())
                    .IsOk());
    ASSERT_TRUE(scene_->resources
                    .RegisterLoaded(
                        "/shadow/coverage.mat",
                        resource::MaterialResource({1, 1, 1, 1}, 0, 1, 1, {0, 1, 0}, slots,
                                                   resource::MaterialAlphaMode::Mask, 0.5F, true))
                    .IsOk());
    const auto quad = Quad(1.2F, {0, 0, 1}, 0.6F);
    ASSERT_TRUE(quad.IsOk()) << FormatError(quad.GetError());
    scene_->world.TryGetComponent<scene::MeshRenderer>(quad.Unwrap())->materials = {{kMaterial}};
    const auto light = scene_->scene.CreateEntity();
    ASSERT_TRUE(light.IsOk());
    ASSERT_TRUE(
        scene_->world
            .AddComponent<scene::RectangleLight>(
                light.Unwrap(),
                scene::RectangleLight{.width = 1, .height = 1, .range = 4, .castsShadow = true})
            .IsOk());
    auto& gpu = *setup_->context.gpuRuntime;
    const auto before = gpu.CaptureUploadSubmissionDiagnostics();
    ViewportReadback color;
    const auto shadow =
        ReadAtlas(true, false, true, &color, [](const frame_graph::Builder& builder) {
            const auto& resources = builder.GetResourceDeclarations();
            const auto match = [](const auto& r) {
                return r.name == "Forward upload texture" && r.desc.width == 2 &&
                       r.desc.height == 1;
            };
            ASSERT_EQ(std::ranges::count_if(resources, match), 1);
            const auto texture = std::ranges::find_if(resources, match)->handle;
            unsigned uploads = 0, shadows = 0, colors = 0;
            for (const auto& pass : builder.GetDeclarations()) {
                if (pass.name == "upload_scene_resources")
                    uploads += static_cast<unsigned>(
                        std::ranges::count_if(pass.uses, [&](const auto& use) {
                            return use.resource == texture &&
                                   use.state == rhi::ResourceState::CopyDst;
                        }));
                if (std::ranges::any_of(pass.uses, [&](const auto& use) {
                        return use.resource == texture &&
                               use.state == rhi::ResourceState::ShaderRead &&
                               use.stage == frame_graph::FrameAccessStage::FragmentShader;
                    })) {
                    shadows += pass.name.starts_with("local_shadow_atlas/");
                    colors += pass.name.starts_with("scene_color/");
                }
            }
            EXPECT_EQ(uploads, 1U);
            EXPECT_EQ(shadows, 1U);
            EXPECT_EQ(colors, 2U);
        });
    ASSERT_TRUE(shadow.IsOk()) << FormatError(shadow.GetError());
    EXPECT_LT(Pixel(shadow.Unwrap(), 4, 48), 1.F);
    EXPECT_EQ(Pixel(shadow.Unwrap(), 4, 80), 1.F);
    const auto hole = ReadPixel(color, 41, 48);
    const auto solid = ReadPixel(color, 55, 48);
    EXPECT_GT(solid.g, hole.g + 100);
    auto second =
        ReadViewportColor(*setup_->context.device, *scene_->runtime, {"local_shadow.second"});
    ASSERT_TRUE(second.IsOk()) << FormatError(second.GetError());
    EXPECT_EQ(ReadPixel(second.Unwrap(), 41, 48).g, hole.g);
    EXPECT_EQ(ReadPixel(second.Unwrap(), 55, 48).g, solid.g);
    const auto after = gpu.CaptureUploadSubmissionDiagnostics();
    EXPECT_EQ(after.frameUploadSubmissionCount, before.frameUploadSubmissionCount + 1);
    EXPECT_EQ(after.blockingSubmissionCount, before.blockingSubmissionCount);
    EXPECT_EQ(after.blockingWaitNanoseconds, before.blockingWaitNanoseconds);
}

TEST_F(ForwardLocalShadowDepth, MixedLightsReuseRectanglePlaneResourcesAcrossFrameSlots) {
    using namespace duct;
    const auto prepared = BeginScene();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene_->world
                    .AddComponent<scene::PointLight>(
                        lamp, scene::PointLight{.intensity = 1, .range = 4, .castsShadow = true})
                    .IsOk());
    ASSERT_TRUE(scene_->world
                    .AddComponent<scene::SpotLight>(
                        lamp, scene::SpotLight{.intensity = 1, .range = 4, .castsShadow = true})
                    .IsOk());
    ASSERT_TRUE(
        scene_->world
            .AddComponent<scene::RectangleLight>(
                lamp, scene::RectangleLight{.luminance = 1, .range = 4, .castsShadow = true})
            .IsOk());
    const auto caster = Quad(1, {0, 0, -1}, .25F).Unwrap();
    ASSERT_TRUE(Quad(1, {0, 0, 1}, .25F).IsOk());
    const auto mesh = *scene_->world.TryGetComponent<scene::MeshRenderer>(caster);
    for (int i = 0; i < 47; ++i) {
        const auto entity = scene_->scene.CreateEntity().Unwrap();
        ASSERT_TRUE(scene_->scene.SetTransform(entity, {.position = {0, 0, -1}}).IsOk());
        ASSERT_TRUE(scene_->world.AddComponent<scene::MeshRenderer>(entity, mesh).IsOk());
    }

    auto& context = setup_->context;
    auto& device = *context.device;
    auto& gpu = *context.gpuRuntime;
    const auto camera = MakeExternalCameraView().Unwrap();
    std::uint32_t framesInFlight = 0;
    const auto draw = [&](render_runtime::ViewWorld world = {}) {
        const auto frame =
            RenderAndReadViewport(*context.platform, device, context.primaryPresentationTarget,
                                  *scene_->runtime, *scene_->lifecycle, camera, {},
                                  {{.outputId = {"forward_transparency.viewport"},
                                    .world = world,
                                    .camera = render_runtime::ViewExternalCamera{camera},
                                    .extent = {96, 96}}},
                                  nullptr, {}, nullptr, [&] {
                                      const auto acquired = device.GetFrameResourceContext();
                                      ASSERT_TRUE(acquired.IsOk())
                                          << FormatError(acquired.GetError());
                                      framesInFlight = acquired.Unwrap().framesInFlight;
                                  });
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        gpu.CollectRetired();
    };
    const auto planeResources = [&] {
        const auto report = gpu.CaptureLeakReport();
        const auto collect = [](const auto& records, std::string_view name) {
            std::set<std::pair<std::uint32_t, std::uint32_t>> identities;
            for (const auto& record : records)
                if (record.debugName == name)
                    identities.emplace(record.handleIndex, record.handleGeneration);
            return identities;
        };
        return std::pair{collect(report.poolAllocations, "local_shadow_planes"),
                         collect(report.descriptorAllocations, "local_shadow_clip_plane")};
    };
    ASSERT_NO_FATAL_FAILURE(draw());
    ASSERT_GT(framesInFlight, 0U);
    for (std::uint32_t i = 1; i < framesInFlight; ++i)
        ASSERT_NO_FATAL_FAILURE(draw());
    const auto warm = planeResources();
    EXPECT_EQ(warm.first.size(), framesInFlight);
    EXPECT_EQ(warm.second.size(), framesInFlight);
    for (std::uint32_t i = 0; i < 3 * framesInFlight; ++i) {
        SCOPED_TRACE(i);
        ASSERT_NO_FATAL_FAILURE(draw());
        EXPECT_EQ(planeResources(), warm);
    }
    ASSERT_TRUE(scene_->scene.InitializeSnapshotCodecs().IsOk());
    auto frozen =
        editor::FrozenLightingScene::Freeze(scene_->scene, scene_->assets, scene_->resources);
    ASSERT_TRUE(frozen.IsOk()) << FormatError(frozen.GetError());
    const auto attached = scene_->runtime->AttachWorld(frozen.Unwrap()->RenderWorld());
    ASSERT_TRUE(attached.IsOk()) << FormatError(attached.GetError());
    ASSERT_NO_FATAL_FAILURE(draw(render_runtime::ViewAttachedWorld{attached.Unwrap()}));
    const auto twoWorlds = planeResources();
    EXPECT_EQ(twoWorlds.first.size(), warm.first.size() + 1);
    EXPECT_EQ(twoWorlds.second.size(), warm.second.size() + 1);
    ASSERT_TRUE(scene_->runtime->DetachWorld(attached.Unwrap()).IsOk());
    ASSERT_NO_FATAL_FAILURE(draw());
    EXPECT_EQ(planeResources(), warm);

    const auto stopped = scene_->Shutdown();
    ASSERT_TRUE(stopped.IsOk()) << FormatError(stopped.GetError());
    gpu.CollectRetired();
    const auto retired = planeResources();
    EXPECT_TRUE(retired.first.empty());
    EXPECT_TRUE(retired.second.empty());
}

TEST_F(ForwardLocalShadowDepth, PointAndSpotProduceRawDepthWithOneWorldPass) {
    using namespace duct;
    const auto prepared = BeginScene();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    auto& point = scene_->world
                      .AddComponent<scene::PointLight>(
                          lamp, scene::PointLight{.intensity = 1, .range = 4, .castsShadow = true})
                      .Unwrap()
                      .get();
    for (std::size_t i = 0; i < render_assets::kCubeForward.size(); ++i) {
        const float distance = .7F + static_cast<float>(i) * .12F;
        auto surface = Quad(distance, render_assets::kCubeForward[i], i == 5 ? distance : .25F,
                            false, false, render_assets::kCubeUp[i] * .1F);
        ASSERT_TRUE(surface.IsOk()) << FormatError(surface.GetError());
    }
    {
        auto image = ReadAtlas(true);
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
        const auto& pixels = image.Unwrap();
        for (unsigned face = 0; face < 6; ++face) {
            const float distance = .7F + static_cast<float>(face) * .12F;
            EXPECT_NEAR(Pixel(pixels, face), ExpectedDepth(distance, 4), 2e-6F);
        }
        EXPECT_LT(Pixel(pixels, 0, 64, 40), 1.F);
        EXPECT_EQ(Pixel(pixels, 0, 64, 88), 1.F);
        const float edgeDepth = ExpectedDepth(1.30F, 4);
        EXPECT_EQ(Pixel(pixels, 5, 9), 1.F);
        EXPECT_NEAR(Pixel(pixels, 5, 10), edgeDepth, 2e-6F);
        EXPECT_NEAR(Pixel(pixels, 5, 117), edgeDepth, 2e-6F);
        EXPECT_EQ(Pixel(pixels, 5, 118), 1.F);
        RecordDepth("point", pixels, 7);
        // -Z is the farthest plane; adjoining tiles cannot write into this unallocated tile.
        EXPECT_EQ(Pixel(pixels, 6), 1.F);
        std::printf("[Local shadow D32] point=%g,%g,%g,%g,%g,%g clear=%g\n", Pixel(pixels, 0),
                    Pixel(pixels, 1), Pixel(pixels, 2), Pixel(pixels, 3), Pixel(pixels, 4),
                    Pixel(pixels, 5), Pixel(pixels, 6));
    }
    point.enabled = false;
    auto& spot = scene_->world
                     .AddComponent<scene::SpotLight>(
                         lamp, scene::SpotLight{.intensity = 1, .range = 4, .castsShadow = true})
                     .Unwrap()
                     .get();
    for (float degrees : {30.F, 89.99F, 90.F}) {
        spot.outerHalfAngle = degrees * math::kPi / 180.F;
        auto image = ReadAtlas();
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
        const auto& pixels = image.Unwrap();
        if (degrees == 30) {
            EXPECT_NEAR(Pixel(pixels, 0), ExpectedDepth(1.18F, 4), 2e-6F);
            EXPECT_EQ(Pixel(pixels, 1), 1.F);
        } else {
            for (unsigned face = 0; face < 5; ++face)
                EXPECT_NEAR(Pixel(pixels, face),
                            ExpectedDepth(.7F + .12F * static_cast<float>(face), 4), 2e-6F);
            EXPECT_EQ(Pixel(pixels, 5), 1.F);
        }
        RecordDepth(degrees == 30 ? "spot_30" : (degrees == 90 ? "spot_90" : "spot_8999"), pixels,
                    degrees == 30 ? 2 : 6);
        std::printf("[Local shadow D32] spot %g degrees center=%g\n", degrees,
                    Pixel(pixels, degrees == 30 ? 0 : 4));
    }
    spot.castsShadow = false;
    auto absent = ReadAtlas(false, false, false);
    EXPECT_TRUE(absent.IsOk()) << FormatError(absent.GetError());
}

TEST_F(ForwardLocalShadowDepth, RectangleClipsAtEmitterAndRetainsMirroredAlphaMaskAfterAbort) {
    using namespace duct;
    const auto prepared = BeginScene();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    ASSERT_TRUE(
        scene_->world
            .AddComponent<scene::RectangleLight>(
                lamp,
                scene::RectangleLight{.width = 1, .height = 1, .range = 4, .castsShadow = true})
            .IsOk());
    const float farDepth = 4 + std::hypot(.5F, .5F);
    ASSERT_TRUE(Quad(-.3F, {0, 0, 1}, .2F).IsOk());
    ASSERT_TRUE(Quad(0.F, {0, 0, 1}, .2F).IsOk());
    {
        auto cleared = ReadAtlas();
        ASSERT_TRUE(cleared.IsOk()) << FormatError(cleared.GetError());
        EXPECT_TRUE(
            std::ranges::all_of(cleared.Unwrap(), [](float depth) { return depth == 1.F; }));
    }
    ASSERT_TRUE(Quad(1.0F, {1, 0, 0}, .7F).IsOk());
    ASSERT_TRUE(Quad(1.2F, {0, 0, 1}, .6F, true, true).IsOk());
    auto aborted = ReadAtlas(false, true);
    ASSERT_TRUE(aborted.IsErr());
    EXPECT_EQ(aborted.GetError().Code(), ErrorCode::OperationCancelled);
    auto image = ReadAtlas();
    ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    const auto& pixels = image.Unwrap();
    const std::array sides{Pixel(pixels, 0, 48), Pixel(pixels, 0, 80)};
    EXPECT_EQ(sides[0], 1.F);
    EXPECT_NEAR(sides[1], ExpectedDepth(1, farDepth), 2e-6F);
    EXPECT_EQ(Pixel(pixels, 4, 48), 1.F);
    EXPECT_NEAR(Pixel(pixels, 4, 80), ExpectedDepth(1.2F, farDepth), 2e-6F);
    RecordDepth("rectangle", pixels, 6);
    std::printf("[Local shadow D32] rectangle side=%g,%g masked/mirror=%g,%g\n", sides[0], sides[1],
                Pixel(pixels, 4, 48), Pixel(pixels, 4, 80));
    const auto stopped = scene_->Shutdown();
    ASSERT_TRUE(stopped.IsOk()) << FormatError(stopped.GetError());
    auto& gpu = *setup_->context.gpuRuntime;
    gpu.CollectRetired();
    const auto live = gpu.CaptureLeakReport();
    const auto local = [](const auto& entry) {
        return entry.debugName.starts_with("local_shadow");
    };
    EXPECT_TRUE(std::ranges::none_of(live.poolAllocations, local));
    EXPECT_TRUE(std::ranges::none_of(live.descriptorAllocations, local));
    EXPECT_EQ(std::ranges::count(live.transientSuballocations, "forward_transient",
                                 &gpu_runtime::LiveRecord::debugName),
              0);
}

TEST_F(ForwardLocalShadowDepth, RotatedRectangleKeepsOffCenterMaskedDepthInLogicalRows) {
    using namespace duct;
    const auto prepared = BeginScene();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    const scene::Transform emitter{.position = {.2F, -.1F, .15F},
                                   .rotation = math::Quat::FromAxisAngle({0, 1, 0}, .36F)};
    ASSERT_TRUE(scene_->scene.SetTransform(lamp, emitter).IsOk());
    ASSERT_TRUE(
        scene_->world
            .AddComponent<scene::RectangleLight>(
                lamp,
                scene::RectangleLight{.width = 1, .height = 1, .range = 4, .castsShadow = true})
            .IsOk());

    const auto center = emitter.position + emitter.rotation.RotateVector({0, .5F, 1.45F});
    ASSERT_TRUE(Quad(0, {0, 0, 1}, .28F, true, false, center).IsOk());

    auto image = ReadAtlas();
    ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    const auto project = [&](float3 point) {
        const auto local = emitter.rotation.Conjugate().RotateVector(point - emitter.position);
        constexpr float halfCore = (kTile - 2 * render_pipeline_forward::kLocalShadowGutter) / 2.F;
        return std::array{static_cast<unsigned>(kTile / 2.F - halfCore * local.x / local.z),
                          static_cast<unsigned>(kTile / 2.F - halfCore * local.y / local.z)};
    };
    const auto [solidX, solidY] = project(center + float3{.16F, 0, 0});
    const auto [holeX, holeY] = project(center - float3{.16F, 0, 0});
    ASSERT_LT(solidY, kTile / 2);
    ASSERT_LT(holeY, kTile / 2);
    const auto& pixels = image.Unwrap();
    constexpr unsigned kForwardFace = 4;
    EXPECT_LT(Pixel(pixels, kForwardFace, solidX, solidY), 1.F);
    EXPECT_EQ(Pixel(pixels, kForwardFace, holeX, holeY), 1.F);
    EXPECT_EQ(Pixel(pixels, kForwardFace, solidX, kTile - 1 - solidY), 1.F);
}

TEST_F(ForwardLocalShadowDepth, RejectedLightSetWarnsOnceAcrossSubmittedFrames) {
    using namespace duct;
    const auto logged = log::Init({.enableFileSink = false});
    ASSERT_TRUE(logged.IsOk());
    LogScope logScope{.active = true};
    const auto prepared = BeginScene();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    for (std::uint32_t i = 0; i < 65; ++i) {
        const auto entity = scene_->scene.CreateEntity().Unwrap();
        ASSERT_TRUE(
            scene_->world
                .AddComponent<scene::SpotLight>(
                    entity, scene::SpotLight{.intensity = 1, .range = 4, .castsShadow = true})
                .IsOk());
    }
    for (int i = 0; i < 2; ++i) {
        auto rendered = ReadAtlas();
        ASSERT_TRUE(rendered.IsOk()) << FormatError(rendered.GetError());
    }
    const auto logs = log::SnapshotRecentEntries();
    EXPECT_EQ(std::ranges::count_if(logs.entries,
                                    [](const auto& item) {
                                        return item.entry.level == log::Level::Warn &&
                                               item.entry.message.find("rejected local shadows:") !=
                                                   std::string::npos &&
                                               item.entry.message.find("(light budget)") !=
                                                   std::string::npos;
                                    }),
              1);
}

class ForwardPcss : public ForwardTaa {
  protected:
    static constexpr duct::render::Extent2D kExtent{384, 192};

    auto SetupShadows(bool local) -> duct::Result<void> {
        using namespace duct;
        DUCT_TRY(Prepare(255, !local, {}, std::nullopt, true));
        DUCT_TRY(SetupReadback());
        HideSeedMesh();
        receiver_ = Surface({0xc552, 1}, "/pcss/receiver.mesh", MakeQuadMesh(-5, 5, -3, 3));
        caster_ = Surface({0xc552, 2}, "/pcss/caster.mesh", MakeQuadMesh(0, .5F, -1, 1));
        scene_->world.ForEachEntityWith<scene::DirectionalLight>([&](auto entity, auto& light) {
            sunEntity_ = entity;
            sun_ = &light;
        });
        sun_->ambientStrength = 0.F;
        sun_->castsShadow = !local;
        sun_->angularDiameter = math::kPi / 90.F;
        scene_->shaderLibrary.reset();
        DUCT_TRY(scene_->scene.SetTransform(
            sunEntity_, {.rotation = math::TryFromToRotation({0, 0, -1}, {.8F, 0, 1}).Unwrap()}));
        if (local) {
            DUCT_TRY_ASSIGN(const auto lamp, scene_->scene.CreateEntity());
            DUCT_TRY(scene_->scene.SetTransform(lamp, {.position = {1.4F, 0, 2.F}}));
            DUCT_TRY_ASSIGN(
                auto point,
                scene_->world.AddComponent<scene::PointLight>(
                    lamp, scene::PointLight{.intensity = 12, .range = 5, .castsShadow = true}));
            point_ = &point.get();
        }
        return PositionCaster(local ? .45F : 4.F);
    }

    auto PositionCaster(float distance) -> duct::Result<void> {
        // Keep the left shadow edge at receiver x=0, clear of the projected caster.
        return scene_->scene.SetTransform(
            caster_, {.position = {(point_ ? .7F : .8F) * distance, 0, distance}});
    }

    auto ShadowView(duct::render::Extent2D extent = kExtent) -> duct::render_runtime::ViewRequest {
        auto camera = Camera(false, extent, {0, 0, 5}, {});
        camera.projectionMatrix = float4x4::Ortho(-.45F, .45F, -.25F, .25F, .1F, 8.F);
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        return LitView(camera, extent);
    }

    auto SetTaa(bool on) -> void {
        scene_->runtime->SetTemporalAntiAliasing(
            {.antiAliasing =
                 on ? duct::config::AntiAliasingMode::TAA : duct::config::AntiAliasingMode::Off,
             .taaSharpness = 0,
             .textureMipBias = 0});
    }

    void EnableShadow(bool enable) {
        if (point_)
            point_->castsShadow = enable;
        else
            sun_->castsShadow = enable;
    }

    using Pixels = std::vector<Pixel>;
    static auto Visibility(const Pixels& image, const Pixels& unshadowed, std::size_t index)
        -> double {
        return static_cast<double>(image[index].Color()[0]) / unshadowed[index].Color()[0];
    }

    static auto Profile(const Pixels& image, const Pixels& reference) -> std::vector<double> {
        constexpr unsigned firstY = kExtent.height / 4, lastY = 3 * kExtent.height / 4;
        std::vector<double> p(kExtent.width);
        for (unsigned x = 0; x < kExtent.width; ++x) {
            for (unsigned y = firstY; y < lastY; ++y)
                p[x] += Visibility(image, reference, y * kExtent.width + x);
            p[x] /= lastY - firstY;
        }
        return p;
    }

    static auto PenumbraWidth(std::span<const double> profile, double bright, double dark)
        -> double {
        const auto crossing = [&](double level) {
            for (unsigned x = kExtent.width / 2 - 20; x < kExtent.width / 2 + 20; ++x) {
                if (profile[x] >= level && profile[x + 1] < level)
                    return x + (profile[x] - level) / (profile[x] - profile[x + 1]);
            }
            return -1.0;
        };
        const auto x90 = crossing(dark + .9 * (bright - dark));
        const auto x10 = crossing(dark + .1 * (bright - dark));
        EXPECT_GE(x90, 0.);
        EXPECT_GE(x10, x90);
        return x10 - x90;
    }

    // Remove the mean visibility per x; a smooth edge, however wide, has zero residual.
    static auto BandNoise(const Pixels& image, const Pixels& reference,
                          std::span<const double> phaseZero) -> double {
        double squares = 0;
        unsigned count = 0;
        constexpr unsigned firstY = kExtent.height / 4, lastY = 3 * kExtent.height / 4;
        for (unsigned x = kExtent.width / 2 - 20; x < kExtent.width / 2 + 20; ++x) {
            if (phaseZero[x] < .10 || phaseZero[x] > .90)
                continue;
            double sum = 0, sumSquared = 0;
            for (unsigned y = firstY; y < lastY; ++y) {
                const auto z = Visibility(image, reference, y * kExtent.width + x);
                sum += z;
                sumSquared += z * z;
            }
            squares += sumSquared - sum * sum / (lastY - firstY);
            count += lastY - firstY;
        }
        EXPECT_GT(count, 0U);
        return std::sqrt((std::max)(squares, 0.0) / (std::max)(count, 1U));
    }

    void MeasureTaaNoise(bool local) {
        auto setup = SetupShadows(local);
        ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
        const auto view = ShadowView();
        EnableShadow(false);
        auto reference = Read({view}, false, "SceneColor");
        ASSERT_TRUE(reference.IsOk()) << FormatError(reference.GetError());
        EnableShadow(true);
        auto off = Read({view}, false, "SceneColor");
        ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
        auto next = Read({view}, false, "SceneColor");
        ASSERT_TRUE(next.IsOk()) << FormatError(next.GetError());
        EXPECT_EQ(off.Unwrap().viewport.pixels, next.Unwrap().viewport.pixels);
        EXPECT_EQ(off.Unwrap().pixels, next.Unwrap().pixels);

        SetTaa(true);
        auto first = Read({view}, false, "ResolvedSceneColor");
        ASSERT_TRUE(first.IsOk()) << FormatError(first.GetError());
        for (int frame = 1; frame < 16; ++frame) {
            next = Read({view}, false, "ResolvedSceneColor");
            ASSERT_TRUE(next.IsOk()) << FormatError(next.GetError());
        }
        const auto& denominator = reference.Unwrap().pixels;
        const auto profile = Profile(first.Unwrap().pixels, denominator);
        const double raw = BandNoise(first.Unwrap().pixels, denominator, profile);
        const double final = BandNoise(next.Unwrap().pixels, denominator, profile);
        ASSERT_GT(raw, .001);
        EXPECT_LE(final, .55 * raw);
        std::printf("[Shadow TAA] %s noise=%.8f -> %.8f, reduction=%.2f%%, maxDiffOff=0\n",
                    local ? "local point" : "directional", raw, final, 100 * (1 - final / raw));
        WriteTemporalEvidence(local ? "taa_local16.rgba8" : "taa_csm16.rgba8",
                              next.Unwrap().viewport.pixels);
    }

    duct::scene::DirectionalLight* sun_ = nullptr;
    duct::scene::PointLight* point_ = nullptr;
    duct::ecs::EntityHandle receiver_, caster_, sunEntity_;
};

TEST_F(ForwardPcss, DirectionalPenumbraGrowsWithSeparationAndDiameter) {
    auto setup = SetupShadows(false);
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    const auto view = ShadowView();
    EnableShadow(false);
    const auto reference = Read({view}, false, "SceneColor");
    ASSERT_TRUE(reference.IsOk()) << FormatError(reference.GetError());
    EnableShadow(true);
    ASSERT_TRUE(PositionCaster(.2F).IsOk());
    const auto nearShadow = Read({view}, false, "SceneColor");
    ASSERT_TRUE(nearShadow.IsOk()) << FormatError(nearShadow.GetError());
    ASSERT_TRUE(PositionCaster(4.F).IsOk());
    const auto farShadow = Read({view}, false, "SceneColor");
    ASSERT_TRUE(farShadow.IsOk()) << FormatError(farShadow.GetError());
    sun_->angularDiameter = 0;
    const auto hard = Read({view}, false, "SceneColor");
    ASSERT_TRUE(hard.IsOk()) << FormatError(hard.GetError());
    const auto hardRepeat = Read({view}, false, "SceneColor");
    ASSERT_TRUE(hardRepeat.IsOk()) << FormatError(hardRepeat.GetError());
    EXPECT_EQ(hard.Unwrap().viewport.pixels, hardRepeat.Unwrap().viewport.pixels);
    const auto width = [&](const Capture& image) {
        const auto profile = Profile(image.pixels, reference.Unwrap().pixels);
        EXPECT_GE(profile[kExtent.width / 2 - 20], .98);
        EXPECT_LE(profile[kExtent.width / 2 + 20], .02);
        return PenumbraWidth(profile, 1., 0.);
    };
    const double wNear = width(nearShadow.Unwrap());
    const double wFar = width(farShadow.Unwrap());
    const double wHard = width(hard.Unwrap());
    EXPECT_GT(wFar, wNear + 1);
    EXPECT_GT(wFar, wHard + 1);
    std::printf("[PCSS] 10-90 px: near=%.4f far=%.4f zero-angle=%.4f\n", wNear, wFar, wHard);
    WriteTemporalEvidence("penumbra_near.rgba8", nearShadow.Unwrap().viewport.pixels);
    WriteTemporalEvidence("penumbra_far.rgba8", farShadow.Unwrap().viewport.pixels);
    WriteTemporalEvidence("penumbra_zero.rgba8", hard.Unwrap().viewport.pixels);
}

TEST_F(ForwardPcss, SlopedReceiverDoesNotShadowItself) {
    using namespace duct;
    ASSERT_TRUE(SetupShadows(false).IsOk());
    ASSERT_TRUE(scene_->scene.SetTransform(caster_, {.position = {6, 0, 4}}).IsOk());
    ASSERT_TRUE(
        scene_->scene
            .SetTransform(sunEntity_,
                          {.rotation = math::TryFromToRotation({0, 0, -1}, {0, 0, 1}).Unwrap()})
            .IsOk());
    ASSERT_TRUE(scene_->scene
                    .SetTransform(receiver_, {.rotation = math::Quat::FromAxisAngle(
                                                  {0, 1, 0}, -math::kPi / 4)})
                    .IsOk());
    const auto view = ShadowView();
    EnableShadow(false);
    const auto reference = Read({view}, false, "SceneColor");
    ASSERT_TRUE(reference.IsOk()) << FormatError(reference.GetError());
    EnableShadow(true);
    const auto shaded = Read({view}, false, "SceneColor");
    ASSERT_TRUE(shaded.IsOk()) << FormatError(shaded.GetError());
    double minimum = 1;
    for (unsigned y = 32; y < kExtent.height - 32; ++y)
        for (unsigned x = 32; x < kExtent.width - 32; ++x)
            minimum =
                (std::min)(minimum, Visibility(shaded.Unwrap().pixels, reference.Unwrap().pixels,
                                               y * kExtent.width + x));
    EXPECT_GE(minimum, .98);
    std::printf("[PCSS] 45 degree unoccluded minimum=%.8f\n", minimum);
    WriteTemporalEvidence("slope.rgba8", shaded.Unwrap().viewport.pixels);
}

TEST_F(ForwardPcss, TaaConvergesDirectionalAndStaticPhaseDoesNotFlicker) {
    MeasureTaaNoise(false);
}

TEST_F(ForwardPcss, TaaConvergesLocalAndStaticPhaseDoesNotFlicker) {
    MeasureTaaNoise(true);
}

TEST_F(ForwardPcss, ProbeShadowAtCubeFaceBoundaryIgnoresTaaPhase) {
    using namespace duct;
    const auto started = SetupShadows(false);
    ASSERT_TRUE(started.IsOk()) << FormatError(started.GetError());
    constexpr render::Extent2D extent{128, 128};
    // The shared ray hits inside a noise cell, not exactly at the floor() discontinuity.
    // At a cell boundary, independent rasterizers can land one ULP on opposite sides.
    constexpr math::float3 eye{-4.9883F, .003F, 5.F};
    // Both outermost pixel centers lie on the same cube-edge ray. A half-pixel
    // overscan on each end avoids comparing two distinct physical samples.
    const auto fov = 2.F * std::atan(static_cast<float>(extent.width) / (extent.width - 1.F));
    const auto views = [&](unsigned face) {
        const auto direction = face == 0 ? math::float3{1, 0, 0} : math::float3{0, 0, -1};
        auto camera = Camera(true, extent, eye, eye + direction);
        camera.projectionMatrix = math::float4x4::TryPerspective(fov, 1.F, .1F, 8.F).Unwrap();
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        auto view = LitView(camera, extent);
        view.outputId.value += face == 0 ? ".faceX" : ".faceZ";
        view.captureReflectionRadiance = true;
        return view;
    };
    {
        std::array<std::vector<double>, 2> edge;
        for (unsigned face = 0; face != 2; ++face) {
            const auto view = views(face);
            SetTaa(false);
            EnableShadow(false);
            const auto reference = Read({view}, false, "SceneColor");
            ASSERT_TRUE(reference.IsOk()) << FormatError(reference.GetError());
            EnableShadow(true);
            const auto off = Read({view}, false, "SceneColor");
            ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
            SetTaa(true);
            const auto after = Read({view}, false, "SceneColor");
            ASSERT_TRUE(after.IsOk()) << FormatError(after.GetError());
            EXPECT_EQ(off.Unwrap().pixels, after.Unwrap().pixels);
            const auto x = face == 0 ? 0U : extent.width - 1;
            for (unsigned y = extent.height / 2 - 12; y < extent.height / 2 + 12; ++y)
                edge[face].push_back(Visibility(off.Unwrap().pixels, reference.Unwrap().pixels,
                                                y * extent.width + x));
        }
        EXPECT_GT(std::ranges::count_if(edge[0], [](double v) { return v > .1 && v < .9; }), 0);
        double maxJump = 0, totalJump = 0;
        unsigned changed = 0;
        for (std::size_t i = 0; i < edge[0].size(); ++i) {
            const double delta = std::abs(edge[0][i] - edge[1][i]);
            maxJump = (std::max)(maxJump, delta);
            totalJump += delta;
            changed += delta > .01;
        }
        const double meanJump = totalJump / static_cast<double>(edge[0].size());
        // The two cameras rasterize independently and can disagree on one point comparison.
        // Reject a systematic edge mismatch as well as any jump larger than one filter tap.
        EXPECT_LE(maxJump, 1.0 / 16.0 + .001);
        EXPECT_LE(meanJump, .01);
        std::printf("[PCSS probe] %s shared cube edge max=%.8f mean=%.8f changed=%u/%zu\n",
                    "reflection", maxJump, meanJump, changed, edge[0].size());
    }
}

TEST_F(ForwardPcss, CommittedShadowPhaseWrapsAfter64AndAbortDoesNotAdvanceIt) {
    using namespace duct;
    const auto started = SetupShadows(false);
    ASSERT_TRUE(started.IsOk()) << FormatError(started.GetError());
    auto view = ShadowView({128, 64});
    SetTaa(true);
    auto initial = Read({view}, false, "SceneColor");
    ASSERT_TRUE(initial.IsOk()) << FormatError(initial.GetError());
    const auto aborted = Read({view}, true, "SceneColor");
    ASSERT_TRUE(aborted.IsErr());
    EXPECT_EQ(aborted.GetError().Code(), ErrorCode::OperationCancelled);
    auto phaseOne = Read({view}, false, "SceneColor");
    ASSERT_TRUE(phaseOne.IsOk()) << FormatError(phaseOne.GetError());
    for (unsigned index = 2; index <= 65; ++index) {
        const auto raw = Read({view}, false, "SceneColor");
        ASSERT_TRUE(raw.IsOk()) << FormatError(raw.GetError()) << index;
        if (index == 9)
            EXPECT_NE(raw.Unwrap().pixels, phaseOne.Unwrap().pixels);
        if (index == 65)
            EXPECT_EQ(raw.Unwrap().pixels, phaseOne.Unwrap().pixels);
    }
    view.exposureContext.cameraCut = true;
    const auto cut = Read({view}, false, "SceneColor");
    ASSERT_TRUE(cut.IsOk()) << FormatError(cut.GetError());
    EXPECT_EQ(cut.Unwrap().pixels, initial.Unwrap().pixels);
}

class ForwardPcssPerformance : public ForwardPcss {
  protected:
    auto GpuBasedValidation() const noexcept -> bool override { return false; }
};

TEST_F(ForwardPcssPerformance, SceneColorAt1080p) {
    using namespace duct;
    const auto enabled = tests::rendering::detail::ReadEnvironmentVariable("DUCT_PCSS_GPU_TIMING");
    ASSERT_TRUE(enabled.IsOk());
    if (!enabled.Unwrap())
        GTEST_SKIP() << "Set DUCT_PCSS_GPU_TIMING for the 1080p timestamp fixture";
    ASSERT_TRUE(SetupShadows(false).IsOk());
    auto& context = setup_->context;
    ASSERT_TRUE(context.adapter.has_value());
    auto timer = app::GpuFrameTimer::Create(*context.device, 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    const auto view = ShadowView({1920, 1080});
    SetTaa(true);
    for (const float diameter : {0.F, scene::kDirectionalLightDefaultAngularDiameter}) {
        sun_->angularDiameter = diameter;
        std::vector<double> samples;
        for (int i = 0; i < 26; ++i) {
            const auto frame = RenderAndReadViewport(
                *context.platform, *context.device, context.primaryPresentationTarget,
                *scene_->runtime, *scene_->lifecycle,
                std::get<render_runtime::ViewExternalCamera>(view.camera).view, {}, {view}, nullptr,
                {}, nullptr, {}, {}, 0.F, timer.Unwrap().get());
            ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
            if (i >= 6) {
                const auto& timing = timer.Unwrap()->Latest();
                ASSERT_EQ(timing.status, app::GpuTimingStatus::Ready);
                const auto pass = std::ranges::find(timing.passes, "scene_color/taa.fixture",
                                                    &app::GpuPassTiming::name);
                ASSERT_NE(pass, timing.passes.end());
                samples.push_back(pass->gpuNs / 1.e6);
            }
        }
        std::ranges::sort(samples);
        std::printf("[PCSS timing] %s diameter=%.2f deg P50=%.4f ms P95=%.4f ms\n",
                    context.adapter->name.c_str(), diameter * 180.0 / math::kPi,
                    .5 * (samples[9] + samples[10]), samples[18]);
    }
}

TEST(ForwardShadow, TexelOffsetsRemainStableWhenCasterDepthRangeChanges) {
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation;
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext({
        .windowTitle = "Shadow texel offset units",
        .width = 128,
        .height = 128,
        .validationPolicy = duct::rhi::ValidationPolicy::Required,
        .preferredBackend = kBackend,
        .surfaceIntent = kSurfaceIntent,
        .indexedTable = duct::rhi::IndexedTableReservation{},
    });
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready) << setup.message;
    auto& device = *setup.context.device;
    validation.Arm(device, kBackend);
    duct::tests::rendering::ForwardGpuScene scene;
    const AssetId receiverMesh{0x5201, 0}, casterMesh{0x5202, 0}, material{0x5203, 0};
    RegisterMesh(scene.resources, scene.assets, receiverMesh, "/shadow/receiver.mesh",
                 MakeQuadMesh(-0.9F, 0.9F, -0.9F, 0.9F));
    RegisterMesh(scene.resources, scene.assets, casterMesh, "/shadow/caster.mesh",
                 MakeQuadMesh(0.2F, 0.65F, -0.25F, 0.25F));
    RegisterMaterial(scene.resources, scene.assets, material, "/shadow/white.material",
                     {1, 1, 1, 1}, MaterialAlphaMode::Opaque);
    AddRenderable(scene.scene, scene.world, receiverMesh, material, 0);
    AddRenderable(scene.scene, scene.world, casterMesh, material, 0.6F);
    const auto entity = scene.scene.CreateEntity().Unwrap();
    auto light = scene.world.AddComponent<duct::scene::DirectionalLight>(entity);
    ASSERT_TRUE(light.IsOk());
    duct::scene::Transform lightPose;
    lightPose.rotation = duct::math::TryFromToRotation({0, 0, -1}, {0.8F, 0, 1}).Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(entity, lightPose).IsOk());
    light.Unwrap().get().intensity = 2;
    light.Unwrap().get().ambientStrength = 0.02F;
    light.Unwrap().get().castsShadow = true;
    duct::render_runtime::CreateOptions options;
    options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
    options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
    auto started = scene.Start(setup.context, DUCT_SHADER_DIR, options, kRenderOwner);
    ASSERT_TRUE(started.IsOk()) << started.GetError().Message();
    const auto camera = MakeExternalCameraView().Unwrap();
    const std::vector<duct::render_runtime::ViewRequest> views{
        {.outputId = {"forward_transparency.viewport"},
         .camera = duct::render_runtime::ViewExternalCamera{camera},
         .extent = {kCaptureWidth, kCaptureHeight}}};
    auto before = RenderAndReadViewport(*setup.context.platform, device,
                                        setup.context.primaryPresentationTarget, *scene.runtime,
                                        *scene.lifecycle, camera, {}, views);
    ASSERT_TRUE(before.IsOk()) << before.GetError().Message();
    EXPECT_LT(ReadPixel(before.Unwrap(), 57, 64).r + 32, ReadPixel(before.Unwrap(), 30, 64).r);
    // This caster is behind the camera and far outside the receiver's shadow XY footprint,
    // but must extend the upstream depth interval. It must not amplify the world-space bias.
    AddRenderable(scene.scene, scene.world, casterMesh, material, 1000);
    auto after = RenderAndReadViewport(*setup.context.platform, device,
                                       setup.context.primaryPresentationTarget, *scene.runtime,
                                       *scene.lifecycle, camera, {}, views);
    ASSERT_TRUE(after.IsOk()) << after.GetError().Message();
    for (std::uint32_t x = 40; x < 65; ++x) {
        SCOPED_TRACE(x);
        EXPECT_NEAR(ReadPixel(after.Unwrap(), x, 64).r, ReadPixel(before.Unwrap(), x, 64).r, 2);
    }
    scene.runtime->Shutdown();
}

TEST(ForwardShadow, OrthographicDistanceFadeSupportsSignedCoverageEndpoints) {
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation;
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext({
        .windowTitle = "Signed orthographic shadow fade",
        .width = 128,
        .height = 128,
        .validationPolicy = duct::rhi::ValidationPolicy::Required,
        .preferredBackend = kBackend,
        .surfaceIntent = kSurfaceIntent,
        .indexedTable = duct::rhi::IndexedTableReservation{},
    });
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready) << setup.message;
    auto& device = *setup.context.device;
    validation.Arm(device, kBackend);
    for (const auto endpoints : {std::pair{-100.0F, -1.0F}, std::pair{-100.0F, 0.0F},
                                 std::pair{-0.01F, 0.001F}, std::pair{0.1F, 20.0F}}) {
        const auto [nearDepth, farDepth] = endpoints;
        SCOPED_TRACE(::testing::Message() << nearDepth << "," << farDepth);
        // Non-positive view depths put the receiver behind the view origin. Face its
        // authored normal and light toward that origin so the lit control has direct light.
        const float normalZ = farDepth <= 0 ? -1.0F : 1.0F;
        duct::tests::rendering::ForwardGpuScene scene;
        const AssetId receiverMesh{0x5301, 0}, casterMesh{0x5302, 0}, material{0x5303, 0};
        RegisterMesh(scene.resources, scene.assets, receiverMesh, "/shadow/receiver.mesh",
                     MakeQuadMesh(-0.9F, 0.9F, -0.9F, 0.9F, {0, 0, normalZ}));
        RegisterMesh(scene.resources, scene.assets, casterMesh, "/shadow/caster.mesh",
                     MakeQuadMesh(0.2F, 0.65F, -0.25F, 0.25F, {0, 0, normalZ}));
        RegisterMaterial(scene.resources, scene.assets, material, "/shadow/white.material",
                         {1, 1, 1, 1}, MaterialAlphaMode::Opaque, true);
        const auto receiver = scene.scene.CreateEntity().Unwrap();
        const auto caster = scene.scene.CreateEntity().Unwrap();
        for (const auto entity : {receiver, caster}) {
            auto& mesh = scene.world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
            mesh.meshRef.assetId = entity == receiver ? receiverMesh : casterMesh;
            mesh.materials.resize(1);
            mesh.materials[0].assetId = material;
        }
        const auto lightEntity = scene.scene.CreateEntity().Unwrap();
        auto& light =
            scene.world.AddComponent<duct::scene::DirectionalLight>(lightEntity).Unwrap().get();
        duct::scene::Transform pose;
        pose.rotation = duct::math::TryFromToRotation({0, 0, -1}, {0.8F, 0, normalZ}).Unwrap();
        ASSERT_TRUE(scene.scene.SetTransform(lightEntity, pose).IsOk());
        light.ambientStrength = 0.02F;
        duct::render_runtime::CreateOptions options;
        options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
        options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
        ASSERT_TRUE(scene.Start(setup.context, DUCT_SHADER_DIR, options, kRenderOwner).IsOk());
        duct::scene::CameraView camera;
        camera.hasActiveCamera = true;
        camera.viewMatrix = float4x4::Identity();
        camera.projectionMatrix = float4x4::Ortho(-1, 1, -1, 1, nearDepth, farDepth);
        camera.viewProjectionMatrix = camera.projectionMatrix;
        const std::vector<duct::render_runtime::ViewRequest> views{
            {.outputId = {"forward_transparency.viewport"},
             .camera = duct::render_runtime::ViewExternalCamera{camera},
             .extent = {kCaptureWidth, kCaptureHeight}}};
        const auto capture = [&]() {
            return RenderAndReadViewport(*setup.context.platform, device,
                                         setup.context.primaryPresentationTarget, *scene.runtime,
                                         *scene.lifecycle, camera, {}, views);
        };
        const auto linear = [](int byte) {
            const double y = byte / 255.0;
            const double a = 2.51 - 2.43 * y;
            const double b = 0.03 - 0.59 * y;
            return (-b + std::sqrt(b * b + 4 * a * 0.14 * y)) / (2 * a);
        };
        const float width = 0.1F * (farDepth > 0 ? farDepth : farDepth - nearDepth);
        for (const float weight : {0.0F, 0.5F, 0.999F}) {
            const float depth = farDepth - width * (1 - weight);
            pose = {};
            pose.position.z = -depth;
            ASSERT_TRUE(scene.scene.SetTransform(receiver, pose).IsOk());
            pose.position.z += 0.6F * normalZ;
            ASSERT_TRUE(scene.scene.SetTransform(caster, pose).IsOk());
            light.intensity = 0;
            light.castsShadow = false;
            auto ambient = capture();
            ASSERT_TRUE(ambient.IsOk()) << ambient.GetError().Message();
            light.intensity = 2;
            auto lit = capture();
            ASSERT_TRUE(lit.IsOk()) << lit.GetError().Message();
            light.castsShadow = true;
            auto faded = capture();
            ASSERT_TRUE(faded.IsOk()) << faded.GetError().Message();
            const int ambientByte = ReadPixel(ambient.Unwrap(), 57, 64).r;
            const int litByte = ReadPixel(lit.Unwrap(), 57, 64).r;
            EXPECT_GT(litByte, ambientByte + 32);
            const double expectedLinear =
                linear(ambientByte) * (1 - weight) + linear(litByte) * weight;
            const double mapped = 255 * expectedLinear * (2.51 * expectedLinear + 0.03) /
                                  (expectedLinear * (2.43 * expectedLinear + 0.59) + 0.14);
            EXPECT_NEAR(ReadPixel(faded.Unwrap(), 57, 64).r, mapped, 4) << "weight=" << weight;
        }
        ASSERT_TRUE(scene.Shutdown().IsOk());
    }
}

TEST(ForwardShadow, OpaqueAndMaskedCastersDarkenReceiverWhileBlendAndDiscardedMaskDoNot) {
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation;
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext({
        .windowTitle = "Directional shadow coverage",
        .width = 128,
        .height = 128,
        .validationPolicy = duct::rhi::ValidationPolicy::Required,
        .preferredBackend = kBackend,
        .surfaceIntent = kSurfaceIntent,
        .indexedTable = duct::rhi::IndexedTableReservation{},
    });
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready) << setup.message;
    auto& device = *setup.context.device;
    validation.Arm(device, kBackend);
    struct Case {
        MaterialAlphaMode mode;
        float alpha;
        bool casts;
    };
    for (const auto test :
         {Case{MaterialAlphaMode::Opaque, 1, true}, Case{MaterialAlphaMode::Mask, 0.75F, true},
          Case{MaterialAlphaMode::Mask, 0.25F, false},
          Case{MaterialAlphaMode::Blend, 0.25F, false}}) {
        SCOPED_TRACE(static_cast<int>(test.mode));
        SCOPED_TRACE(test.alpha);
        duct::tests::rendering::ForwardGpuScene scene;
        const AssetId receiverMesh{0x5101, 0}, casterMesh{0x5102, 0};
        const AssetId receiverMaterial{0x5103, 0}, casterMaterial{0x5104, 0};
        RegisterMesh(scene.resources, scene.assets, receiverMesh, "/shadow/receiver.mesh",
                     MakeQuadMesh(-0.9F, 0.9F, -0.9F, 0.9F));
        RegisterMesh(scene.resources, scene.assets, casterMesh, "/shadow/caster.mesh",
                     MakeQuadMesh(0.2F, 0.65F, -0.25F, 0.25F));
        RegisterMaterial(scene.resources, scene.assets, receiverMaterial,
                         "/shadow/receiver.material", {1, 1, 1, 1}, MaterialAlphaMode::Opaque);
        RegisterMaterial(scene.resources, scene.assets, casterMaterial, "/shadow/caster.material",
                         {1, 1, 1, test.alpha}, test.mode);
        AddRenderable(scene.scene, scene.world, receiverMesh, receiverMaterial, 0);
        AddRenderable(scene.scene, scene.world, casterMesh, casterMaterial, 0.6F);
        auto entity = scene.scene.CreateEntity();
        ASSERT_TRUE(entity.IsOk());
        auto light = scene.world.AddComponent<duct::scene::DirectionalLight>(entity.Unwrap());
        ASSERT_TRUE(light.IsOk());
        duct::scene::Transform lightPose;
        lightPose.rotation = duct::math::TryFromToRotation({0, 0, -1}, {0.8F, 0, 1}).Unwrap();
        ASSERT_TRUE(scene.scene.SetTransform(entity.Unwrap(), lightPose).IsOk());
        light.Unwrap().get().intensity = 2;
        light.Unwrap().get().ambientStrength = 0.02F;
        duct::render_runtime::CreateOptions options;
        options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
        options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
        auto started = scene.Start(setup.context, DUCT_SHADER_DIR, options, kRenderOwner);
        ASSERT_TRUE(started.IsOk()) << started.GetError().Message();
        auto camera = MakeExternalCameraView();
        ASSERT_TRUE(camera.IsOk());
        const std::vector<duct::render_runtime::ViewRequest> views{
            {.outputId = {"forward_transparency.viewport"},
             .camera = duct::render_runtime::ViewExternalCamera{camera.Unwrap()},
             .extent = {kCaptureWidth, kCaptureHeight}}};
        auto baseline = RenderAndReadViewport(
            *setup.context.platform, device, setup.context.primaryPresentationTarget,
            *scene.runtime, *scene.lifecycle, camera.Unwrap(), {}, views);
        ASSERT_TRUE(baseline.IsOk()) << baseline.GetError().Message();
        // Application's creation-time shader library is gone before shadow activation.
        scene.shaderLibrary.reset();
        light.Unwrap().get().castsShadow = true;
        for (int frame = 0; frame < 4; ++frame) {
            auto image = RenderAndReadViewport(
                *setup.context.platform, device, setup.context.primaryPresentationTarget,
                *scene.runtime, *scene.lifecycle, camera.Unwrap(), {}, views);
            ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
            const auto original = ReadPixel(baseline.Unwrap(), 57, 64);
            const auto shadow = ReadPixel(image.Unwrap(), 57, 64);
            const auto lit = ReadPixel(image.Unwrap(), 22, 64);
            if (test.casts)
                EXPECT_LT(shadow.r + 32, original.r);
            else
                EXPECT_NEAR(shadow.r, original.r, 2);
            EXPECT_GT(lit.r, shadow.r - 2);
        }
        if (test.mode == MaterialAlphaMode::Opaque) {
            std::array<int, 5> samples{};
            const std::array distances{6.0F, 5.0F / 0.9F, 5.0F / 0.95F, 5.0F, 4.0F};
            for (std::size_t i = 0; i < distances.size(); ++i) {
                light.Unwrap().get().shadowDistance = distances[i];
                auto image = RenderAndReadViewport(
                    *setup.context.platform, device, setup.context.primaryPresentationTarget,
                    *scene.runtime, *scene.lifecycle, camera.Unwrap(), {}, views);
                ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
                samples[i] = ReadPixel(image.Unwrap(), 57, 64).r;
            }
            // Receiver view depth is 5 m: no fade, 0.9D, 0.95D, D, then outside coverage.
            // Undo the existing ACES output transform to compare the linear-light midpoint.
            const auto hdr = [](int byte) {
                const double y = byte / 255.0;
                const double a = 2.51 - 2.43 * y;
                const double b = 0.03 - 0.59 * y;
                return (-b + std::sqrt(b * b + 4 * a * 0.14 * y)) / (2 * a);
            };
            const double midpoint = (hdr(samples[0]) + hdr(samples[4])) * 0.5;
            const double mapped = (midpoint * (2.51 * midpoint + 0.03)) /
                                  (midpoint * (2.43 * midpoint + 0.59) + 0.14) * 255;
            EXPECT_NEAR(samples[1], samples[0], 2);
            EXPECT_NEAR(samples[2], mapped, 3);
            EXPECT_LT(samples[0] + 8, samples[2]);
            EXPECT_LT(samples[2] + 8, samples[4]);
            EXPECT_NEAR(samples[3], ReadPixel(baseline.Unwrap(), 57, 64).r, 2);
            EXPECT_NEAR(samples[4], ReadPixel(baseline.Unwrap(), 57, 64).r, 2);
        }
        light.Unwrap().get().castsShadow = false;
        auto restored = RenderAndReadViewport(
            *setup.context.platform, device, setup.context.primaryPresentationTarget,
            *scene.runtime, *scene.lifecycle, camera.Unwrap(), {}, views);
        ASSERT_TRUE(restored.IsOk()) << restored.GetError().Message();
        EXPECT_NEAR(ReadPixel(restored.Unwrap(), 57, 64).r, ReadPixel(baseline.Unwrap(), 57, 64).r,
                    1);
        ASSERT_TRUE(scene.Shutdown().IsOk());
    }
}

} // namespace duct::tests::rendering::forward_fixture
