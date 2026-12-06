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

void ForwardMeshAttributes::SetUp() {
    setup_.emplace(duct::tests::rendering::CreateGpuWindowTestContext({
        .windowTitle = "Forward mesh attributes",
        .width = 128,
        .height = 128,
        .validationPolicy = duct::rhi::ValidationPolicy::Required,
        .preferredBackend = kBackend,
        .surfaceIntent = kSurfaceIntent,
        .enableGpuBasedValidation = GpuBasedValidation(),
        .indexedTable = duct::rhi::IndexedTableReservation{},
    }));
    if (setup_->status == duct::tests::rendering::GpuWindowSetupStatus::Skip)
        GTEST_SKIP() << setup_->message;
    ASSERT_EQ(setup_->status, duct::tests::rendering::GpuWindowSetupStatus::Ready)
        << setup_->message;
    validation_.Arm(*setup_->context.device, kBackend);
}

auto ForwardMeshAttributes::Capture(MeshResource mesh, std::vector<MaterialResource> materials,
                                    std::optional<duct::resource::TextureResource> texture,
                                    bool normalLighting, bool editorViewport)
    -> duct::Result<ViewportReadback> {
    auto& context = setup_->context;
    duct::tests::rendering::ForwardGpuScene scene;
    const AssetId meshId{0x7101, 0};
    DUCT_TRY_ASSIGN(auto meshHandle, scene.resources.RegisterLoaded<MeshResource>(
                                         "/test/attributes.mesh", std::move(mesh)));
    (void)meshHandle;
    DUCT_TRY(scene.assets.RegisterAsset(meshId, "/test/attributes.mesh",
                                        duct::resource::Traits<MeshResource>::GetTypeHash()));
    if (texture) {
        DUCT_TRY_ASSIGN(auto handle,
                        scene.resources.RegisterLoaded<duct::resource::TextureResource>(
                            "/test/attributes.texture", std::move(*texture)));
        (void)handle;
        DUCT_TRY(scene.assets.RegisterAsset(
            kTextureId, "/test/attributes.texture",
            duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash()));
    }
    DUCT_TRY_ASSIGN(auto entity, scene.scene.CreateEntity());
    DUCT_TRY(scene.scene.SetTransform(entity, {}));
    DUCT_TRY_ASSIGN(auto renderer, scene.world.AddComponent<duct::scene::MeshRenderer>(entity));
    renderer.get().meshRef.assetId = meshId;
    for (std::size_t i = 0; i < materials.size(); ++i) {
        const AssetId id{0x7200 + i, 0};
        const auto path = "/test/attributes_" + std::to_string(i) + ".material";
        DUCT_TRY_ASSIGN(auto handle, scene.resources.RegisterLoaded<MaterialResource>(
                                         path, std::move(materials[i])));
        (void)handle;
        DUCT_TRY(scene.assets.RegisterAsset(
            id, path, duct::resource::Traits<MaterialResource>::GetTypeHash()));
        renderer.get().materials.push_back({id});
    }
    if (normalLighting) {
        DUCT_TRY_ASSIGN(auto light, scene.scene.CreateEntity());
        DUCT_TRY_ASSIGN(auto lighting,
                        scene.world.AddComponent<duct::scene::DirectionalLight>(light));
        duct::scene::Transform lightPose;
        lightPose.rotation = duct::math::TryFromToRotation({0, 0, -1}, {1, 0, 1}).Unwrap();
        DUCT_TRY(scene.scene.SetTransform(light, lightPose));
        lighting.get().intensity = 3;
        lighting.get().ambientStrength = .05F;
    } else {
        AddAmbientOnlyLight(scene.scene, scene.world);
    }
    duct::render_runtime::CreateOptions options;
    options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
    options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
    if (editorViewport)
        options = duct::editor::ViewportController::BuildScenePreviewCreateOptions();
    DUCT_TRY(scene.Start(context, DUCT_SHADER_DIR, options, kRenderOwner));
    DUCT_TRY_ASSIGN(auto camera, MakeExternalCameraView());
    DUCT_TRY_ASSIGN(
        auto image,
        RenderAndReadViewport(*context.platform, *context.device, context.primaryPresentationTarget,
                              *scene.runtime, *scene.lifecycle, camera, {},
                              {{.outputId = {"forward_transparency.viewport"},
                                .camera = duct::render_runtime::ViewExternalCamera{camera},
                                .extent = {kCaptureWidth, kCaptureHeight},
                                .clearColor = {0, 0, 0, 1}}}));
    DUCT_TRY(scene.Shutdown());
    return duct::Result<ViewportReadback>::Ok(std::move(image));
}

auto ForwardIndirectLighting::Prepare(std::uint8_t ao, bool direct, float3 emissive,
                                      std::optional<std::uint16_t> irradiance,
                                      bool preserveSceneDepth, float3 albedo, float roughness,
                                      bool unitSpecular) -> duct::Result<void> {
    scene_ = std::make_unique<duct::tests::rendering::ForwardGpuScene>();
    auto& scene = *scene_;
    const AssetId meshId{0x8101, 0}, materialId{0x8102, 0}, aoId{0x8103, 0};
    RegisterMesh(scene.resources, scene.assets, meshId, "/indirect/quad.mesh",
                 MakeQuadMesh(-.75F, .75F, -.75F, .75F));
    const auto channel = static_cast<std::byte>(ao);
    DUCT_TRY_ASSIGN(
        [[maybe_unused]] auto aoHandle,
        scene.resources.RegisterLoaded<duct::resource::TextureResource>(
            "/indirect/ao.texture",
            duct::resource::TextureResource(1, 1, duct::resource::TextureFormat::R8G8B8A8_UNorm,
                                            {channel, channel, channel, std::byte{255}}, 1)));
    DUCT_TRY(scene.assets.RegisterAsset(
        aoId, "/indirect/ao.texture",
        duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash()));
    duct::resource::MaterialTextureSlots slots;
    slots.occlusionMap.texture.assetId = aoId;
    DUCT_TRY_ASSIGN(
        [[maybe_unused]] auto materialHandle,
        scene.resources.RegisterLoaded<MaterialResource>(
            "/indirect/white.material",
            MaterialResource({albedo.x, albedo.y, albedo.z, 1}, 0, roughness, 1, emissive, slots)));
    DUCT_TRY(scene.assets.RegisterAsset(materialId, "/indirect/white.material",
                                        duct::resource::Traits<MaterialResource>::GetTypeHash()));
    AddRenderable(scene.scene, scene.world, meshId, materialId, 0);
    DUCT_TRY_ASSIGN(auto light, scene.scene.CreateEntity());
    duct::scene::Transform pose;
    pose.rotation = duct::math::TryFromToRotation({0, 0, -1}, {0, 0, 1}).Unwrap();
    DUCT_TRY(scene.scene.SetTransform(light, pose));
    DUCT_TRY_ASSIGN(auto lighting, scene.world.AddComponent<duct::scene::DirectionalLight>(light));
    lighting.get().intensity = direct ? 2.0F : 0.0F;
    lighting.get().ambientStrength = .4F;
    if (irradiance) {
        duct::resource::EnvironmentResourceDesc desc;
        desc.envCubemapSize = desc.irradianceSize = desc.prefilterSize = 1;
        desc.envCubemapMipLevels = desc.prefilterMipLevels = 1;
        desc.envCubemapPixels.resize(48);
        desc.prefilterPixels.resize(48);
        if (unitSpecular) {
            for (std::size_t highByte = 1; highByte < desc.prefilterPixels.size(); highByte += 2)
                desc.prefilterPixels[highByte] = std::byte{0x3c}; // FP16 1.0
        }
        for (int face = 0; face != 6; ++face) {
            for (int component = 0; component != 4; ++component) {
                const std::uint16_t value = component == 3 ? 0x3c00 : *irradiance;
                desc.irradiancePixels.push_back(static_cast<std::byte>(value & 255));
                desc.irradiancePixels.push_back(static_cast<std::byte>(value >> 8));
            }
        }
        DUCT_TRY_ASSIGN(auto environment,
                        duct::resource::CreateEnvironmentResource(std::move(desc)));
        const AssetId environmentId = duct::scene_renderer::kDefaultEnvironmentAssetId;
        DUCT_TRY_ASSIGN([[maybe_unused]] auto environmentHandle,
                        scene.resources.RegisterLoaded<duct::resource::EnvironmentResource>(
                            "/indirect/environment.ductenv", std::move(environment)));
        DUCT_TRY(scene.assets.RegisterAsset(
            environmentId, "/indirect/environment.ductenv",
            duct::resource::Traits<duct::resource::EnvironmentResource>::GetTypeHash()));
        DUCT_TRY_ASSIGN(
            [[maybe_unused]] auto lutHandle,
            scene.resources.RegisterLoaded<duct::resource::TextureResource>(
                "/indirect/brdf.texture",
                duct::resource::TextureResource(1, 1, duct::resource::TextureFormat::R16G16_SFloat,
                                                {std::byte{0}, std::byte{0}, std::byte{0},
                                                 unitSpecular ? std::byte{0x3c} : std::byte{0}},
                                                1)));
        DUCT_TRY(scene.assets.RegisterAsset(
            duct::scene_renderer::kBrdfLutAssetId, "/indirect/brdf.texture",
            duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash()));
        DUCT_TRY_ASSIGN(auto entity, scene.scene.CreateEntity());
        DUCT_TRY_ASSIGN(auto environmentComponent,
                        scene.world.AddComponent<duct::scene::EnvironmentComponent>(entity));
        environmentComponent.get().environment.assetId = environmentId;
    }
    duct::render_runtime::CreateOptions options;
    options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
    options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
    options.preserveSceneDepth = preserveSceneDepth;
    return scene.Start(setup_->context, DUCT_SHADER_DIR, options, kRenderOwner);
}

auto ForwardIndirectLighting::Capture(
    duct::render::IndirectLightingView mode,
    const std::function<duct::Result<void>(duct::frame_graph::Graph&)>& readback)
    -> duct::Result<ViewportReadback> {
    DUCT_TRY_ASSIGN(auto camera, MakeExternalCameraView());
    return RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                                 setup_->context.primaryPresentationTarget, *scene_->runtime,
                                 *scene_->lifecycle, camera, {},
                                 {{.outputId = {"forward_transparency.viewport"},
                                   .camera = duct::render_runtime::ViewExternalCamera{camera},
                                   .indirectLightingView = mode,
                                   .extent = {kCaptureWidth, kCaptureHeight},
                                   .enableDepthNormalPrepass = true}},
                                 nullptr, {}, nullptr, {}, readback);
}

void ForwardIndirectLighting::TearDown() {
    if (scene_) {
        auto stopped = scene_->Shutdown();
        EXPECT_TRUE(stopped.IsOk()) << stopped.GetError().Message();
    }
}

auto ForwardDepthNormal::SetupReadback() -> duct::Result<void> {
    using namespace duct;
    auto& device = *setup_->context.device;
    DUCT_TRY_ASSIGN(auto kernel, scene_->shaderLibrary->FindVariantStage(
                                     {.shader = {"test.scene_depth_normal_read"},
                                      .variant = "default",
                                      .entryPoint = {"main"}},
                                     shader::Stage::Compute, device.GetBackend()));
    DUCT_TRY_ASSIGN(readShader_, device.CreateShaderModule({.format = kernel.bytecode.format,
                                                            .stage = rhi::ShaderStage::Compute,
                                                            .bytecode = kernel.bytecode.bytes}));
    const auto layout = shader::BuildPipelineLayoutDescriptor(kernel.reflection);
    std::vector<rhi::BindGroupLayoutEntry> entries;
    for (const auto& res : layout.groups.front().resources)
        entries.push_back({.binding = res.slot, .type = res.type, .stages = res.stages});
    DUCT_TRY_ASSIGN(readBindings_, device.CreateBindGroupLayout({.bindings = entries}));
    const auto push = kernel.reflection.pushConstants.front();
    const rhi::PushConstantRange range{
        .stages = push.stages, .offset = push.offset, .size = push.size};
    DUCT_TRY_ASSIGN(readLayout_,
                    device.CreatePipelineLayout({.bindGroupLayouts = std::span{&readBindings_, 1},
                                                 .pushConstantRanges = std::span{&range, 1}}));
    DUCT_TRY_ASSIGN(readPipeline_, device.CreateComputePipeline({.computeShader = readShader_,
                                                                 .pipelineLayout = readLayout_}));
    DUCT_TRY_ASSIGN(sampler_, device.CreateSampler({.addressU = rhi::AddressMode::ClampToEdge,
                                                    .addressV = rhi::AddressMode::ClampToEdge}));
    return Result<void>::Ok();
}

void ForwardDepthNormal::TearDown() {
    ForwardIndirectLighting::TearDown();
    if (!setup_ || !setup_->context.device)
        return;
    auto& device = *setup_->context.device;
    if (readPipeline_.IsValid())
        device.DestroyComputePipeline(readPipeline_);
    if (readLayout_.IsValid())
        device.DestroyPipelineLayout(readLayout_);
    if (readBindings_.IsValid())
        device.DestroyBindGroupLayout(readBindings_);
    if (readShader_.IsValid())
        device.DestroyShaderModule(readShader_);
    if (sampler_.IsValid())
        device.DestroySampler(sampler_);
}

auto ForwardDepthNormal::Read(
    std::vector<duct::render_runtime::ViewRequest> views, bool abort, std::string_view texture,
    std::uint32_t mip, std::optional<std::size_t> activeGtaoViews,
    std::optional<bool> dynamicMotion,
    const std::function<void(const duct::frame_graph::Builder&)>& inspect,
    const std::function<duct::Result<void>(duct::frame_graph::Graph&)>& seed)
    -> duct::Result<Capture> {
    using namespace duct;
    namespace fg = frame_graph;
    auto& context = setup_->context;
    auto& device = *context.device;
    auto& runtime = *scene_->runtime;
    const auto output = views.front().outputId;
    auto [width, height] = views.front().extent;
    if (texture == "WorkingDepth") {
        width = ((width + 15U) / 16U * 16U) >> mip;
        height = ((height + 15U) / 16U * 16U) >> mip;
    } else if (texture == "LightShaftMask" || texture == "LightShaftRadial" ||
               texture == "LightShaftRadialFine") {
        width = (width + 1U) / 2U;
        height = (height + 1U) / 2U;
    }
    const auto bytes = static_cast<std::uint64_t>(width) * height * sizeof(Pixel);
    const auto camera = std::get<render_runtime::ViewExternalCamera>(views.front().camera).view;
    if (texture == "SceneMotion")
        views.front().requestSceneMotionReadback = true;
    const bool nativeDepth = texture.empty() || texture == "SceneDepth";
    views.front().requestSceneDepthReadback = nativeDepth;
    const auto describe = views;
    rhi::BufferHandle staging{}, depthBuffer{};
    gpu_runtime::ReadbackTicket depthTicket{};
    rhi::Format depthFormat{};
    std::uint32_t depthPitch{};
    rhi::BindGroupHandle bindGroup;
    rhi::TextureHandle sampledTexture;
    auto result = [&]() -> Result<Capture> {
        auto append = [&](fg::Graph& graph) -> Result<void> {
            auto& builder = graph.GetBuilder();
            if (seed)
                DUCT_TRY(seed(graph));
            if (inspect)
                inspect(builder);
            auto passes = 0;
            for (const auto& view : describe) {
                const bool expected =
                    view.enableDepthNormalPrepass &&
                    std::holds_alternative<render_runtime::ViewLitShading>(view.shading) &&
                    !view.captureReflectionRadiance;
                const bool present = runtime.GetPublishedSceneViewNormal(view.outputId).has_value();
                const auto name = "scene_depth_normal/" + view.outputId.value;
                const bool scheduled = std::ranges::any_of(
                    builder.GetDeclarations(), [&](const auto& pass) { return pass.name == name; });
                EXPECT_EQ(present, expected) << view.outputId.value;
                EXPECT_EQ(scheduled, expected) << name;
                const auto declares = [&](std::string_view prefix) {
                    const auto name = std::string(prefix) + view.outputId.value;
                    return std::ranges::any_of(builder.GetDeclarations(),
                                               [&](const auto& pass) { return pass.name == name; });
                };
                EXPECT_EQ(declares("motion_camera/"),
                          expected && (view.requestSceneMotionReadback ||
                                       declares("taa_resolve/") || declares("gtao_temporal/")));
                passes += expected ? 1 : 0;
            }
            EXPECT_EQ(std::ranges::count_if(
                          builder.GetResourceDeclarations(),
                          [](const auto& resource) { return resource.name == "SceneViewNormal"; }),
                      passes);
            if (activeGtaoViews) {
                const auto gtaoPasses =
                    std::ranges::count_if(builder.GetDeclarations(), [](const auto& pass) {
                        return pass.name.starts_with("gtao_");
                    });
                const auto aoTextures =
                    std::ranges::count_if(builder.GetResourceDeclarations(), [](const auto& entry) {
                        return entry.name == "WorkingDepth" || entry.name == "WorkingAOTerm" ||
                               entry.name == "WorkingEdges" || entry.name == "SceneGTAO" ||
                               entry.name == "SpatialGTAO";
                    });
                EXPECT_EQ(gtaoPasses, 4U * *activeGtaoViews);
                EXPECT_EQ(aoTextures, 5U * *activeGtaoViews);
            }
            if (dynamicMotion) {
                EXPECT_EQ(std::ranges::any_of(builder.GetDeclarations(),
                                              [&](const auto& pass) {
                                                  return pass.name ==
                                                         "motion_dynamic/" + output.value;
                                              }),
                          *dynamicMotion);
            }
            const auto depth = runtime.GetPublishedSceneDepth(output);
            if (!depth)
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Missing SceneDepth readback source",
                                         ErrorSubsystem::Rendering);
            auto input = depth->texture.resource;
            auto normal = runtime.GetPublishedSceneViewNormal(output);
            if (!nativeDepth) {
                if (texture == "WorkingDepth" || texture == "IndexedObjectMaskClass" ||
                    texture == "LightShaftMask" || texture == "LightShaftRadial" ||
                    texture == "LightShaftRadialFine")
                    normal.reset(); // The padded/mip extent differs from SceneViewNormal.
                const auto passName =
                    std::string((texture == "OceanMediumColor" || texture == "WaterComposite")
                                    ? "ocean_medium/"
                                : texture == "OceanMediumHistory"     ? "ocean_medium_class/"
                                : texture == "ocean_near_coverage"    ? "ocean_near_waterline/"
                                : texture == "ocean_interface_tag"    ? "ocean_first_interface/"
                                : texture == "SharpenedSceneColor"    ? "cas_sharpen/"
                                : texture == "ResolvedSceneColor"     ? "taa_resolve/"
                                : texture == "IndexedObjectMaskClass" ? "indexed_object_mask/"
                                : texture == "SceneGTAO"              ? "gtao_temporal/"
                                : texture == "SceneAOContact"         ? "contact_shadows/"
                                : texture == "LightShaftMask"         ? "light_shaft_mask/"
                                : texture == "LightShaftRadial"       ? "light_shaft_radial_coarse/"
                                : texture == "LightShaftRadialFine"   ? "light_shaft_radial_fine/"
                                : texture == "LightShaftColor"        ? "light_shaft_composite/"
                                : texture == "SpatialGTAO"            ? "gtao_denoise/"
                                : texture == "SceneMotion"            ? "motion_camera/"
                                : texture == "WorkingDepth"           ? "gtao_prefilter/"
                                : texture == "AtmosphereColor"        ? "atmosphere_composite/"
                                : texture == "WorkingAOTerm"          ? "gtao_main/"
                                                                      : "scene_color/") +
                    output.value;
                const auto& declarations = builder.GetDeclarations();
                const auto producer =
                    std::ranges::find(declarations, passName, &fg::Builder::PassDeclaration::name);
                if (producer == declarations.end())
                    return Result<void>::Err(ErrorCode::InvalidState, "Missing readback producer",
                                             ErrorSubsystem::Rendering);
                const auto& resources = builder.GetResourceDeclarations();
                const auto resource = std::ranges::find_if(resources, [&](const auto& entry) {
                    if (texture == "WaterComposite")
                        return std::ranges::any_of(producer->uses, [&](const auto& u) {
                            return u.resource == entry.handle &&
                                   u.state == rhi::ResourceState::ColorAttachment;
                        });
                    return entry.name == texture &&
                           std::ranges::any_of(producer->uses, [&](const auto& use) {
                               return use.resource == entry.handle;
                           });
                });
                if (resource == resources.end())
                    return Result<void>::Err(ErrorCode::InvalidState, "Missing readback texture",
                                             ErrorSubsystem::Rendering);
                input = resource->handle;
                EXPECT_EQ(resource->desc.width >> mip, width);
                EXPECT_EQ(resource->desc.height >> mip, height);
                EXPECT_EQ(resource->desc.mipLevels, texture == "WorkingDepth" ? 5U : 1U);
            }
            if (normal) {
                EXPECT_EQ(normal->format, rhi::Format::R8G8B8A8_UNorm);
                EXPECT_EQ(normal->extent.width, width);
                EXPECT_EQ(normal->extent.height, height);
            }

            if (nativeDepth) {
                depthFormat = depth->texture.format;
                const auto rowBytes = rhi::FormatBlockLayout(depthFormat).RowBytes(width);
                const auto align = device.GetFeatureProfile().limits.bufferCopyRowPitchAlignment;
                depthPitch = static_cast<std::uint32_t>((rowBytes + align - 1) / align * align);
                const auto size = static_cast<std::uint64_t>(depthPitch) * height;
                DUCT_TRY_ASSIGN(depthBuffer,
                                device.CreateBuffer({.size = size,
                                                     .usage = rhi::BufferUsage::TransferDst,
                                                     .memoryUsage = rhi::MemoryUsage::GpuToCpu}));
                DUCT_TRY_ASSIGN(
                    depthTicket,
                    context.gpuRuntime->EnqueueReadback(
                        {.size = size, .debugName = "SceneDepth", .buffer = depthBuffer}));
                const auto out = builder.ImportBuffer(
                    "Native depth readback", depthBuffer,
                    {.sizeBytes = size,
                     .usage = rhi::BufferUsage::TransferDst,
                     .memoryUsage = rhi::MemoryUsage::GpuToCpu,
                     .initialState = rhi::ResourceState::CopyDst,
                     .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                     .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
                DUCT_TRY(builder.BeginPass(
                    "Copy native SceneDepth", fg::PassType::Copy,
                    [&, input, out](fg::ExecuteContext& ctx) -> Result<void> {
                        if (abort)
                            return Result<void>::Err(ErrorCode::OperationCancelled,
                                                     "Discard recorded depth-normal frame",
                                                     ErrorSubsystem::Rendering);
                        DUCT_TRY_ASSIGN(sampledTexture,
                                        ctx.ResolveTexture(input, fg::FrameAccessIntent::Read));
                        DUCT_TRY_ASSIGN(auto buffer,
                                        ctx.ResolveBuffer(out, fg::FrameAccessIntent::Write));
                        return ctx.commandList.CopyTextureToBuffer(sampledTexture, buffer,
                                                                   depthPitch);
                    },
                    {.hasSideEffects = true}));
                DUCT_TRY(builder.Read(input, rhi::ResourceState::CopySrc,
                                      fg::FrameAccessStage::Transfer,
                                      fg::FrameQueueIntent::Graphics));
                DUCT_TRY(builder.Write(out, rhi::ResourceState::CopyDst,
                                       fg::FrameAccessStage::Transfer,
                                       fg::FrameQueueIntent::Graphics));
                if (!normal)
                    return Result<void>::Ok();
                input = normal->resource; // Only the normal channels come from the unpack shader.
            }
            DUCT_TRY_ASSIGN(bindGroup, device.AllocateBindGroup(readBindings_));
            DUCT_TRY_ASSIGN(staging,
                            device.CreateBuffer({.size = bytes,
                                                 .usage = rhi::BufferUsage::TransferDst,
                                                 .memoryUsage = rhi::MemoryUsage::GpuToCpu}));
            constexpr auto usage = rhi::BufferUsage::Storage | rhi::BufferUsage::TransferSrc;
            DUCT_TRY_ASSIGN(auto unpacked,
                            builder.CreateBuffer({.sizeBytes = bytes,
                                                  .usage = usage,
                                                  .memoryUsage = rhi::MemoryUsage::GpuOnly,
                                                  .debugName = "View geometry texels"}));
            const auto destination = builder.ImportBuffer(
                "View geometry readback", staging,
                {.sizeBytes = bytes,
                 .usage = rhi::BufferUsage::TransferDst,
                 .memoryUsage = rhi::MemoryUsage::GpuToCpu,
                 .initialState = rhi::ResourceState::CopyDst,
                 .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                 .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
            DUCT_TRY(builder.BeginPass(
                "Read view geometry texels", fg::PassType::Compute,
                [&, input, normal, unpacked](fg::ExecuteContext& ctx) -> Result<void> {
                    DUCT_TRY_ASSIGN(auto d, ctx.ResolveTexture(input, fg::FrameAccessIntent::Read));
                    if (!nativeDepth)
                        sampledTexture = d;
                    auto n = d;
                    if (normal) {
                        DUCT_TRY_ASSIGN(
                            n, ctx.ResolveTexture(normal->resource, fg::FrameAccessIntent::Read));
                    }
                    DUCT_TRY_ASSIGN(auto out,
                                    ctx.ResolveBuffer(unpacked, fg::FrameAccessIntent::Write));
                    const std::array writes{
                        rhi::BindGroupWrite{.bindGroup = bindGroup,
                                            .binding = 0,
                                            .type = rhi::BindingType::CombinedImageSampler,
                                            .image = {.texture = d, .sampler = sampler_}},
                        rhi::BindGroupWrite{.bindGroup = bindGroup,
                                            .binding = 1,
                                            .type = rhi::BindingType::CombinedImageSampler,
                                            .image = {.texture = n, .sampler = sampler_}},
                        rhi::BindGroupWrite{
                            .bindGroup = bindGroup,
                            .binding = 2,
                            .type = rhi::BindingType::StorageBuffer,
                            .buffer = {.buffer = out, .range = bytes, .stride = sizeof(Pixel)}}};
                    DUCT_TRY(device.UpdateBindGroup(writes));
                    DUCT_TRY(ctx.commandList.SetComputePipeline(readPipeline_));
                    DUCT_TRY(ctx.commandList.SetComputeBindGroup(0, readLayout_, bindGroup));
                    const std::array push{width, height, normal ? 1U : 0U, mip};
                    DUCT_TRY(ctx.commandList.PushConstants(readLayout_,
                                                           rhi::ShaderStageMask::Compute, 0,
                                                           std::as_bytes(std::span{push})));
                    return ctx.commandList.Dispatch((width + 7U) / 8U, (height + 7U) / 8U, 1);
                }));
            DUCT_TRY(builder.Read(input, rhi::ResourceState::ShaderRead,
                                  fg::FrameAccessStage::ComputeShader,
                                  fg::FrameQueueIntent::Graphics));
            if (normal && normal->resource != input)
                DUCT_TRY(builder.Read(normal->resource, rhi::ResourceState::ShaderRead,
                                      fg::FrameAccessStage::ComputeShader,
                                      fg::FrameQueueIntent::Graphics));
            DUCT_TRY(builder.Write(unpacked, rhi::ResourceState::ShaderWrite,
                                   fg::FrameAccessStage::ComputeShader,
                                   fg::FrameQueueIntent::Graphics));
            DUCT_TRY(builder.BeginPass(
                "Copy view geometry", fg::PassType::Copy,
                [unpacked, destination, bytes, abort](fg::ExecuteContext& ctx) -> Result<void> {
                    DUCT_TRY_ASSIGN(auto from,
                                    ctx.ResolveBuffer(unpacked, fg::FrameAccessIntent::Read));
                    DUCT_TRY_ASSIGN(auto to,
                                    ctx.ResolveBuffer(destination, fg::FrameAccessIntent::Write));
                    if (abort)
                        return Result<void>::Err(ErrorCode::OperationCancelled,
                                                 "Discard recorded depth-normal frame",
                                                 ErrorSubsystem::Rendering);
                    return ctx.commandList.CopyBufferRegion(from, 0, to, 0, bytes);
                },
                {.hasSideEffects = true}));
            DUCT_TRY(builder.Read(unpacked, rhi::ResourceState::CopySrc,
                                  fg::FrameAccessStage::Transfer, fg::FrameQueueIntent::Graphics));
            return builder.Write(destination, rhi::ResourceState::CopyDst,
                                 fg::FrameAccessStage::Transfer, fg::FrameQueueIntent::Graphics);
        };
        DUCT_TRY_ASSIGN(auto viewport,
                        RenderAndReadViewport(*context.platform, device,
                                              context.primaryPresentationTarget, runtime,
                                              *scene_->lifecycle, camera, {}, std::move(views),
                                              nullptr, {}, nullptr, {}, append));
        Capture capture{.viewport = std::move(viewport),
                        .pixels = std::vector<Pixel>(width * height),
                        .sampledTexture = sampledTexture};
        if (staging.IsValid())
            DUCT_TRY(
                device.ReadBuffer(staging, 0, std::as_writable_bytes(std::span{capture.pixels})));
        if (nativeDepth) {
            auto& gpu = *context.gpuRuntime;
            DUCT_TRY(gpu.SubmitReadback(depthTicket, capture.viewport.submitted));
            std::vector<std::byte> raw(static_cast<std::size_t>(depthPitch) * height);
            DUCT_TRY(gpu.FinishReadback(depthTicket, raw));
            for (std::size_t y = 0; y < height; ++y) {
                const auto* row = raw.data() + y * depthPitch;
                for (std::size_t x = 0; x < width; ++x) {
                    auto& pixel = capture.pixels[y * width + x];
                    if (depthFormat == rhi::Format::D16_UNorm) {
                        std::uint16_t value;
                        std::memcpy(&value, row + x * sizeof(value), sizeof(value));
                        pixel.depth = std::bit_cast<std::uint32_t>(value / 65535.0F);
                    } else {
                        std::memcpy(&pixel.depth, row + x * sizeof(float), sizeof(float));
                    }
                    pixel.green = pixel.blue = 0;
                }
            }
        }
        return Result<Capture>::Ok(std::move(capture));
    }();
    if (bindGroup.IsValid())
        device.FreeBindGroup(bindGroup);
    if (depthTicket.IsValid())
        DUCT_TRY(context.gpuRuntime->AbortReadback(depthTicket));
    if (depthBuffer.IsValid())
        device.DestroyBuffer(depthBuffer);
    if (staging.IsValid())
        device.DestroyBuffer(staging);
    return result;
}

auto ForwardGtao::Camera(bool perspective, duct::render::Extent2D extent, float3 eye, float3 target,
                         float3 up) -> duct::scene::CameraView {
    duct::scene::CameraView camera;
    camera.hasActiveCamera = true;
    camera.cameraPosition = eye;
    camera.viewMatrix = float4x4::TryLookAt(eye, target, up).Unwrap();
    camera.projectionMatrix = perspective
                                  ? float4x4::TryPerspective(0.785398163F,
                                                             static_cast<float>(extent.width) /
                                                                 static_cast<float>(extent.height),
                                                             0.1F, 100.0F)
                                        .Unwrap()
                                  : float4x4::Ortho(-1.2F, 1.2F, -1.2F, 1.2F, 0.1F, 100.0F);
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    return camera;
}

auto ForwardGtao::View(duct::scene::CameraView camera, duct::render::Extent2D extent)
    -> duct::render_runtime::ViewRequest {
    namespace rt = duct::render_runtime;
    return {.outputId = {"gtao.fixture"},
            .camera = rt::ViewExternalCamera{camera},
            .indirectLightingView = duct::render::IndirectLightingView::AOOnly,
            .extent = extent,
            .enableDepthNormalPrepass = true};
}

auto ForwardGtao::Surface(AssetId mesh, const char* path, MeshResource data,
                          duct::scene::Transform pose) -> duct::ecs::EntityHandle {
    using namespace duct;
    RegisterMesh(scene_->resources, scene_->assets, mesh, path, std::move(data));
    const auto entity = scene_->scene.CreateEntity().Unwrap();
    EXPECT_TRUE(scene_->scene.SetTransform(entity, pose).IsOk());
    auto& renderer = scene_->world.AddComponent<scene::MeshRenderer>(entity).Unwrap().get();
    renderer.meshRef.assetId = mesh;
    renderer.materials = {{AssetId{0x8102, 0}}};
    return entity;
}

void ForwardGtao::HideSeedMesh() {
    scene_->world.ForEachEntityWith<duct::scene::MeshRenderer>(
        [](auto, auto& renderer) { renderer.visible = false; });
}

auto ForwardGtao::Environment() -> duct::scene::EnvironmentComponent& {
    duct::scene::EnvironmentComponent* environment = nullptr;
    scene_->world.ForEachEntityWith<duct::scene::EnvironmentComponent>(
        [&](auto, auto& candidate) { environment = &candidate; });
    return *environment;
}

auto ForwardGtao::LinearDepth(float depth, const float4x4& projection) -> double {
    const auto& m = projection.m;
    const auto d = static_cast<double>(depth);
    return -(m[3][2] - d * m[3][3]) / (d * m[2][3] - m[2][2]);
}

auto ForwardTaa::LitView(duct::scene::CameraView camera, duct::render::Extent2D extent)
    -> duct::render_runtime::ViewRequest {
    auto view = View(camera, extent);
    view.outputId.value = "taa.fixture";
    view.indirectLightingView = duct::render::IndirectLightingView::Normal;
    return view;
}

auto ForwardClusteredLights::CaptureLinear(
    std::size_t lightCount,
    std::shared_ptr<const duct::scene_renderer::RenderIrradianceVolume> irradiance,
    std::optional<duct::scene::CameraView> cameraOverride,
    const std::function<void(const duct::frame_graph::Builder&)>& inspect)
    -> duct::Result<LinearFrame> {
    using namespace duct;
    auto& context = setup_->context;
    auto& device = *context.device;
    auto& runtime = *scene_->runtime;
    const render::OutputId output{"forward_transparency.viewport"};
    const auto alignment = device.GetFeatureProfile().limits.bufferCopyRowPitchAlignment;
    const auto pitch =
        static_cast<std::uint32_t>((kExtent.width * 8 + alignment - 1) / alignment * alignment);
    const auto imageBytes = std::uint64_t{pitch} * kExtent.height;
    const auto words = (lightCount + 31) / 32;
    const auto tableWords = lightCount * 16 + 5 * 4 * 24 * words;
    const auto tableBytes = tableWords * sizeof(std::uint32_t);
    DUCT_TRY_ASSIGN(auto staging, device.CreateBuffer({.size = imageBytes + tableBytes,
                                                       .usage = rhi::BufferUsage::TransferDst,
                                                       .memoryUsage = rhi::MemoryUsage::GpuToCpu,
                                                       .debugName = "cluster_test_readback"}));
    auto captured = [&]() -> Result<LinearFrame> {
        DUCT_TRY_ASSIGN(auto camera, MakeExternalCameraView());
        if (cameraOverride)
            camera = *cameraOverride;
        DUCT_TRY_ASSIGN(
            [[maybe_unused]] auto display,
            RenderAndReadViewport(
                *context.platform, device, context.primaryPresentationTarget, runtime,
                *scene_->lifecycle, camera, {},
                {{.outputId = output,
                  .camera = render_runtime::ViewExternalCamera{camera},
                  .extent = kExtent,
                  .irradianceVolume = std::move(irradiance)}},
                nullptr, {}, nullptr, {}, [&](frame_graph::Graph& graph) -> Result<void> {
                    auto& builder = graph.GetBuilder();
                    if (inspect)
                        inspect(builder);
                    const auto& resources = builder.GetResourceDeclarations();
                    const auto table =
                        std::ranges::find(resources, "local_light_table/" + output.value,
                                          &frame_graph::Builder::ResourceDeclaration::name);
                    if ((table == resources.end()) != (lightCount == 0))
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Unexpected clustered table presence",
                                                 ErrorSubsystem::Rendering);
                    const auto cluster = table == resources.end()
                                             ? frame_graph::kInvalidResourceHandle
                                             : table->handle;
                    const auto color = runtime.GetPublishedSceneColor(output)->texture.resource;
                    const auto dest = builder.ImportBuffer(
                        "cluster test readback", staging,
                        {.sizeBytes = imageBytes + tableBytes,
                         .usage = rhi::BufferUsage::TransferDst,
                         .memoryUsage = rhi::MemoryUsage::GpuToCpu,
                         .initialState = rhi::ResourceState::CopyDst,
                         .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
                         .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent});
                    DUCT_TRY(builder.BeginPass(
                        "cluster_test_readback", frame_graph::PassType::Copy,
                        [&, color, cluster,
                         dest](frame_graph::ExecuteContext& execute) -> Result<void> {
                            DUCT_TRY_ASSIGN(auto texture,
                                            execute.ResolveTexture(
                                                color, frame_graph::FrameAccessIntent::Read));
                            DUCT_TRY_ASSIGN(
                                auto buffer,
                                execute.ResolveBuffer(dest, frame_graph::FrameAccessIntent::Write));
                            DUCT_TRY(
                                execute.commandList.CopyTextureToBuffer(texture, buffer, pitch));
                            if (cluster != frame_graph::kInvalidResourceHandle) {
                                DUCT_TRY_ASSIGN(auto source,
                                                execute.ResolveBuffer(
                                                    cluster, frame_graph::FrameAccessIntent::Read));
                                DUCT_TRY(execute.commandList.CopyBufferRegion(
                                    source, 0, buffer, imageBytes, tableBytes));
                            }
                            return Result<void>::Ok();
                        },
                        {.hasSideEffects = true}));
                    for (auto source : {color, cluster}) {
                        if (source != frame_graph::kInvalidResourceHandle)
                            DUCT_TRY(builder.Read(source, rhi::ResourceState::CopySrc,
                                                  frame_graph::FrameAccessStage::Transfer,
                                                  frame_graph::FrameQueueIntent::Graphics));
                    }
                    return builder.Write(dest, rhi::ResourceState::CopyDst,
                                         frame_graph::FrameAccessStage::Transfer,
                                         frame_graph::FrameQueueIntent::Graphics);
                }));
        LinearFrame result{.image = std::vector<std::byte>(imageBytes),
                           .table = std::vector<std::uint32_t>(tableWords),
                           .rowPitch = pitch,
                           .display = std::move(display)};
        DUCT_TRY(device.ReadBuffer(staging, 0, result.image));
        if (tableWords)
            DUCT_TRY(device.ReadBuffer(staging, imageBytes,
                                       std::as_writable_bytes(std::span{result.table})));
        return Result<LinearFrame>::Ok(std::move(result));
    }();
    device.DestroyBuffer(staging);
    return captured;
}

auto ForwardClusteredLights::Sample(const LinearFrame& frame, std::uint32_t x, std::uint32_t y,
                                    std::uint32_t channel) -> float {
    std::uint16_t half;
    const auto offset = std::size_t(y) * frame.rowPitch + 8 * x + 2 * channel;
    std::memcpy(&half, frame.image.data() + offset, sizeof(half));
    return duct::math::HalfBitsToFloat(half);
}

auto ForwardClusteredLights::Expected(float3 pixel, float3 light, float cd,
                                      std::optional<std::array<float, 2>> cone) -> double {
    const auto ray = light - pixel;
    const double d =
        std::sqrt(double(ray.x) * ray.x + double(ray.y) * ray.y + double(ray.z) * ray.z);
    if (d == 0 || d >= kRange)
        return 0;
    const double nl = ray.z / d;
    double a = 1;
    if (cone) {
        const double inner = (*cone)[0], outer = (*cone)[1];
        a = inner <= outer ? double(nl >= outer)
                           : std::pow(std::clamp((nl - outer) / (inner - outer), 0.0, 1.0), 2);
    }
    const auto eye = float3{0, 0, 5} - pixel;
    const double magnitude =
        std::sqrt(double(eye.x) * eye.x + double(eye.y) * eye.y + double(eye.z) * eye.z);
    const double nv = eye.z / magnitude;
    const double lv =
        (double(eye.x) * ray.x + double(eye.y) * ray.y + double(eye.z) * ray.z) / (magnitude * d);
    const double hv = std::sqrt((1 + lv) * 0.5);
    const double fresnel = 0.04 + 0.96 * std::pow(1 - hv, 5);
    const double pi = std::acos(-1.0);
    const double brdf = ((1 - fresnel) + fresnel / ((1 + nv) * (1 + nl))) / pi;
    return cd * nl * brdf * a * std::pow(1 - std::pow(d / kRange, 4), 2) /
           (std::max)(d * d, 0.0001);
}

auto ForwardLocalReflections::Capture(
    duct::render::IndirectLightingView mode,
    const std::function<duct::Result<void>(duct::frame_graph::Graph&)>& readback)
    -> duct::Result<ViewportReadback> {
    DUCT_TRY_ASSIGN(auto image, ForwardIndirectLighting::Capture(mode, readback));
    DUCT_TRY_ASSIGN(auto evidence, duct::tests::rendering::GpuFailureEvidence::Create(
                                       "forward-local-reflections"));
    DUCT_TRY(evidence.MarkCaptureStarted());
    const auto name = std::string(::testing::UnitTest::GetInstance()->current_test_info()->name()) +
                      "-" + std::to_string(++captures_) + ".ppm";
    DUCT_TRY(evidence.WriteRgba8Ppm(std::filesystem::path("actual") / name, image.width,
                                    image.height, image.pixels));
    DUCT_TRY(evidence.MarkEvidenceReady());
    DUCT_TRY(evidence.MarkCompleted());
    return duct::Result<ViewportReadback>::Ok(std::move(image));
}

auto ForwardLocalReflections::PrepareLocal(float roughness, const std::filesystem::path& shaders,
                                           float metallic, bool diffuseGreen,
                                           bool allowNoEnvironment, bool preserveSceneDepth,
                                           bool addReceiver) -> duct::Result<void> {
    scene_ = std::make_unique<duct::tests::rendering::ForwardGpuScene>();
    auto& scene = *scene_;
    const AssetId meshId{0x9101, 0}, materialId{0x9102, 0}, environmentId{0x9103, 0};
    RegisterMesh(scene.resources, scene.assets, meshId, "/reflection/quad.mesh",
                 MakeQuadMesh(-.75F, .75F, -.75F, .75F));
    const AssetId mrId{0x9104, 0};
    DUCT_TRY_ASSIGN([[maybe_unused]] auto mr,
                    scene.resources.RegisterLoaded<duct::resource::TextureResource>(
                        "/reflection/mr.texture",
                        duct::resource::TextureResource(
                            1, 1, duct::resource::TextureFormat::R8G8B8A8_UNorm,
                            {std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}}, 1)));
    DUCT_TRY(scene.assets.RegisterAsset(
        mrId, "/reflection/mr.texture",
        duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash()));
    duct::resource::MaterialTextureSlots materialTextures;
    materialTextures.metallicRoughnessMap.texture.assetId = mrId;
    DUCT_TRY_ASSIGN(
        [[maybe_unused]] auto material,
        scene.resources.RegisterLoaded<MaterialResource>(
            "/reflection/white.material",
            MaterialResource({1, 1, 1, 1}, metallic, roughness, 1, {}, materialTextures)));
    DUCT_TRY(scene.assets.RegisterAsset(materialId, "/reflection/white.material",
                                        duct::resource::Traits<MaterialResource>::GetTypeHash()));
    if (addReceiver)
        AddRenderable(scene.scene, scene.world, meshId, materialId, 0);
    duct::resource::EnvironmentResourceDesc env;
    env.envCubemapSize = env.irradianceSize = env.prefilterSize = 1;
    env.envCubemapMipLevels = env.prefilterMipLevels = 1;
    env.envCubemapPixels.resize(48);
    env.irradiancePixels.resize(48);
    if (diffuseGreen) {
        for (std::size_t face = 0; face < 6; ++face) {
            env.irradiancePixels[face * 8 + 2] = std::byte{0x48};
            env.irradiancePixels[face * 8 + 3] = std::byte{0x42}; // E green = 3.140625.
        }
    }
    for (int face = 0; face < 6; ++face) {
        // Exact half float blue = (0,0,1,1). Diffuse E is zero.
        for (const auto byte : {0, 0, 0, 0, 0, 60, 0, 60})
            env.prefilterPixels.push_back(static_cast<std::byte>(byte));
    }
    DUCT_TRY_ASSIGN(auto environment, duct::resource::CreateEnvironmentResource(std::move(env)));
    DUCT_TRY_ASSIGN([[maybe_unused]] auto environmentHandle,
                    scene.resources.RegisterLoaded<duct::resource::EnvironmentResource>(
                        "/reflection/global.ductenv", std::move(environment)));
    DUCT_TRY(scene.assets.RegisterAsset(
        environmentId, "/reflection/global.ductenv",
        duct::resource::Traits<duct::resource::EnvironmentResource>::GetTypeHash()));
    // Analytic BRDF LUT (1,0): a white metal returns exactly the sampled radiance.
    DUCT_TRY_ASSIGN([[maybe_unused]] auto lut,
                    scene.resources.RegisterLoaded<duct::resource::TextureResource>(
                        "/reflection/brdf.texture",
                        duct::resource::TextureResource(
                            1, 1, duct::resource::TextureFormat::R16G16_SFloat,
                            {std::byte{0}, std::byte{60}, std::byte{0}, std::byte{0}}, 1)));
    DUCT_TRY(scene.assets.RegisterAsset(
        duct::scene_renderer::kBrdfLutAssetId, "/reflection/brdf.texture",
        duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash()));
    DUCT_TRY_ASSIGN(auto entity, scene.scene.CreateEntity());
    DUCT_TRY_ASSIGN(auto component,
                    scene.world.AddComponent<duct::scene::EnvironmentComponent>(entity));
    component.get().environment.assetId = environmentId;
    duct::render_runtime::CreateOptions options;
    options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
    options.preserveSceneDepth = preserveSceneDepth;
    if (allowNoEnvironment)
        options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
    return scene.Start(setup_->context, shaders, options, kRenderOwner);
}

auto ForwardLocalReflections::AddProbe(std::string_view fixture, std::uint64_t id, float3 lo,
                                       float3 hi, float3 capture, float blend,
                                       std::int32_t priority)
    -> duct::Result<duct::ecs::EntityHandle> {
    DUCT_TRY_ASSIGN(auto cube, duct::tests::ReadReflectionProbeFixture(fixture));
    const auto path = "/reflection/" + std::to_string(id) + ".ductreflection";
    const AssetId assetId{0x9200, id};
    DUCT_TRY_ASSIGN([[maybe_unused]] auto resource,
                    scene_->resources.RegisterLoaded<duct::resource::ReflectionProbeResource>(
                        path, std::move(cube)));
    DUCT_TRY(scene_->assets.RegisterAsset(
        assetId, path,
        duct::resource::Traits<duct::resource::ReflectionProbeResource>::GetTypeHash()));
    DUCT_TRY_ASSIGN(auto entity, scene_->scene.CreateEntityWithId({0x9300, id}));
    DUCT_TRY_ASSIGN(auto component,
                    scene_->world.AddComponent<duct::scene::ReflectionProbe>(entity));
    auto& probe = component.get();
    const auto center = (lo + hi) * .5F;
    DUCT_TRY(scene_->scene.SetTransform(entity, {.position = center, .scale = hi - lo}));
    probe.captureOffset = capture - center;
    probe.blendDistance = blend;
    probe.priority = priority;
    probe.reflection.assetId = assetId;
    return duct::Result<duct::ecs::EntityHandle>::Ok(entity);
}

void ForwardLocalReflections::ExpectRgb(const ViewportReadback& image, std::uint32_t x,
                                        std::uint32_t y, float3 expected) {
    const auto pixel = ReadPixel(image, x, y);
    EXPECT_NEAR(pixel.r, AcesByte(expected.x), 2) << x << "," << y;
    EXPECT_NEAR(pixel.g, AcesByte(expected.y), 2) << x << "," << y;
    EXPECT_NEAR(pixel.b, AcesByte(expected.z), 2) << x << "," << y;
}

} // namespace duct::tests::rendering::forward_fixture
