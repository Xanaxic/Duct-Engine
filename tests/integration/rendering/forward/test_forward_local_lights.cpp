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

class ForwardLocalShadowVisibility : public ForwardClusteredLights {
  protected:
    auto Scene() -> duct::Result<void> {
        using namespace duct;
        DUCT_TRY(Prepare(255));
        scene_->world.ForEachEntityWith<scene::MeshRenderer>(
            [](auto, auto& renderer) { renderer.visible = false; });
        RegisterMaterial(scene_->resources, scene_->assets, kWhite, "/local_visibility/white.mat",
                         {1, 1, 1, 1}, MaterialAlphaMode::Opaque, true);
        RegisterMaterial(scene_->resources, scene_->assets, kBlend, "/local_visibility/blend.mat",
                         {1, 1, 1, .5F}, MaterialAlphaMode::Blend, true);
        RegisterMaterial(scene_->resources, scene_->assets, kMasked, "/local_visibility/mask.mat",
                         {1, 1, 1, 1}, MaterialAlphaMode::Mask, true);
        return Result<void>::Ok();
    }

    auto Plane(float3 origin, float3 normal, float left, float right, float halfHeight,
               AssetId material = kWhite, bool mirror = false)
        -> duct::Result<duct::ecs::EntityHandle> {
        using namespace duct;
        const auto mesh = AssetId{0x3274, ++serial_};
        auto geometry = [&] {
            auto quad = MakeQuadMesh(left, right, -halfHeight, halfHeight);
            if (material != kMasked)
                return quad;
            auto src = quad.GetVertices();
            std::vector<StaticMeshVertex> vertices(src.begin(), src.end());
            for (auto& v : vertices)
                v.color.w = ((v.position.x <= left) != mirror) ? 0.F : 1.F;
            return MeshResource(std::move(vertices), {0, 1, 2, 0, 2, 3},
                                std::vector<MeshResource::SubMesh>{{0, 6, 0}});
        }();
        RegisterMesh(scene_->resources, scene_->assets, mesh,
                     ("/local_visibility/" + std::to_string(serial_) + ".mesh").c_str(),
                     std::move(geometry));
        DUCT_TRY_ASSIGN(auto entity, scene_->scene.CreateEntity());
        DUCT_TRY_ASSIGN(auto rotation, math::TryFromToRotation({0, 0, 1}, normal));
        scene::Transform pose;
        pose.position = origin;
        pose.rotation = rotation;
        if (mirror)
            pose.scale.x = -1.F;
        DUCT_TRY(scene_->scene.SetTransform(entity, pose));
        DUCT_TRY_ASSIGN(auto renderer, scene_->world.AddComponent<scene::MeshRenderer>(entity));
        renderer.get().meshRef.assetId = mesh;
        renderer.get().materials = {{material}};
        return Result<ecs::EntityHandle>::Ok(entity);
    }

    static auto Camera(float3 direction, float distance, bool perspective = false,
                       float halfWidth = 1.F) -> duct::scene::CameraView {
        using namespace duct;
        scene::CameraView camera;
        camera.hasActiveCamera = true;
        camera.cameraPosition = direction * distance;
        const auto up = std::abs(direction.y) > .9F ? float3{0, 0, -1} : float3{0, 1, 0};
        camera.viewMatrix =
            float4x4::TryLookAt(camera.cameraPosition, camera.cameraPosition + direction, up)
                .Unwrap();
        camera.projectionMatrix =
            perspective
                ? float4x4::TryPerspective(.95F, float(kExtent.width) / kExtent.height, .02F, 12.F)
                      .Unwrap()
                : float4x4::Ortho(-halfWidth, halfWidth, -halfWidth, halfWidth, .02F, 12.F);
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        return camera;
    }

    struct Visibility {
        std::vector<float> data;
        auto At(unsigned x, unsigned y) const -> float { return data[y * kExtent.width + x]; }
    };

    template <class Light>
    auto Measure(Light& light, const duct::scene::CameraView& camera,
                 std::string_view artifact = {}) -> duct::Result<Visibility> {
        using namespace duct;
        light.enabled = false;
        DUCT_TRY_ASSIGN(auto baseline, CaptureLinear(0, {}, camera));
        light.enabled = true;
        light.castsShadow = false;
        DUCT_TRY_ASSIGN(auto reference, CaptureLinear(1, {}, camera));
        light.castsShadow = true;
        DUCT_TRY_ASSIGN(auto shadowed, CaptureLinear(1, {}, camera));
        Visibility result{std::vector<float>(kExtent.width * kExtent.height, -1.F)};
        for (unsigned y = 0; y < kExtent.height; ++y) {
            for (unsigned x = 0; x < kExtent.width; ++x) {
                const float off = Sample(baseline, x, y, 0);
                const float full = Sample(reference, x, y, 0) - off;
                const float shadow = Sample(shadowed, x, y, 0) - off;
                if (full > .0005F)
                    result.data[y * kExtent.width + x] = shadow / full;
            }
        }
        if (!artifact.empty()) {
            DUCT_TRY_ASSIGN(auto evidence, tests::rendering::detail::CurrentGpuGateEvidenceRoot());
            if (evidence) {
                const auto name = *evidence / ("visibility_" + std::string(artifact) + ".f32");
                DUCT_TRY(io::WriteBinaryFileAtomic(name, std::as_bytes(std::span{result.data})));
            }
        }
        return Result<Visibility>::Ok(std::move(result));
    }

    void EnableSun(bool active) {
        scene_->world.ForEachEntityWith<duct::scene::DirectionalLight>([&](auto, auto& light) {
            light.intensity = active ? .5F : 0.F;
            light.castsShadow = active;
        });
    }

    static constexpr AssetId kWhite{0x3275, 0}, kBlend{0x3276, 0}, kMasked{0x3277, 0};

  private:
    std::uint64_t serial_ = 0;
};

TEST_F(ForwardLocalShadowVisibility, PointFacesAndTransparentReceiverUseTheirOwnShadowRecord) {
    using namespace duct;
    const auto setup = Scene();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    auto& light =
        scene_->world
            .AddComponent<scene::PointLight>(lamp, scene::PointLight{.intensity = 8, .range = 4})
            .Unwrap()
            .get();
    unsigned index = 0;
    for (const auto direction : render_assets::kCubeForward) {
        ASSERT_TRUE(
            Plane(direction * 1.6F, -direction, -1.04F, 1.04F, 1.04F, index == 5 ? kBlend : kWhite)
                .IsOk());
        ASSERT_TRUE(Plane(direction * .6F, -direction, -.20F, .20F, .20F).IsOk());
        ++index;
    }
    index = 0;
    for (const auto direction : render_assets::kCubeForward) {
        auto result = Measure(light, Camera(direction, .95F), "point" + std::to_string(index++));
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
        const auto& visibility = result.Unwrap();
        EXPECT_GE(visibility.At(64, 48), 0.F);
        EXPECT_LE(visibility.At(64, 48), .02F);
        EXPECT_GE(visibility.At(12, 48), .98F);
        std::printf("[Local shadow] point %g,%g,%g: core=%g lit=%g\n", direction.x, direction.y,
                    direction.z, visibility.At(64, 48), visibility.At(12, 48));
    }
    light.sourceRadius = .05F;
    const auto transparent = Measure(light, Camera(render_assets::kCubeForward.back(), .95F));
    ASSERT_TRUE(transparent.IsOk()) << FormatError(transparent.GetError());
    EXPECT_GE(transparent.Unwrap().At(64, 48), 0.F);
    EXPECT_LE(transparent.Unwrap().At(64, 48), .02F);
    EXPECT_GE(transparent.Unwrap().At(12, 48), .98F);
    light.sourceRadius = 0.F;
    EnableSun(true); // A pure clustered local shadow initialized Set 3 first.
    const auto combined = CaptureLinear(1, {}, Camera({0, 0, 1}, .95F), [](const auto& builder) {
        EXPECT_EQ(std::ranges::count_if(
                      builder.GetDeclarations(),
                      [](const auto& pass) { return pass.name.starts_with("shadow_depth_"); }),
                  4);
        EXPECT_EQ(std::ranges::count_if(builder.GetDeclarations(),
                                        [](const auto& pass) {
                                            return pass.name.starts_with("local_shadow_atlas/");
                                        }),
                  1);
    });
    ASSERT_TRUE(combined.IsOk()) << FormatError(combined.GetError());
}

TEST_F(ForwardLocalShadowVisibility, SpotConeEndpointsAndMaskedReceiverShadow) {
    using namespace duct;
    const auto setup = Scene();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    ASSERT_TRUE(Plane({0, 0, 2}, {0, 0, -1}, -1.1F, 1.1F, 1.1F).IsOk());
    const auto mask = Plane({.03F, 0, .6F}, {0, 0, 1}, -.20F, .20F, .24F, kMasked, true);
    ASSERT_TRUE(mask.IsOk()) << FormatError(mask.GetError());
    EnableSun(true);
    const auto first = CaptureLinear(0, {}, Camera({0, 0, 1}, .9F), [](const auto& builder) {
        EXPECT_EQ(std::ranges::count_if(
                      builder.GetDeclarations(),
                      [](const auto& pass) { return pass.name.starts_with("shadow_depth_"); }),
                  4);
    });
    ASSERT_TRUE(first.IsOk()) << FormatError(first.GetError());
    EnableSun(false);
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    auto& spot =
        scene_->world
            .AddComponent<scene::SpotLight>(lamp, scene::SpotLight{.intensity = 18, .range = 4})
            .Unwrap()
            .get();
    for (float degrees : {30.F, 74.F, 76.F, 89.99F, 90.F}) {
        for (const bool perspective : {false, true}) {
            const auto camera = Camera({0, 0, 1}, .9F, perspective);
            spot.innerHalfAngle = spot.outerHalfAngle = degrees * math::kPi / 180.F;
            const float tilt = (degrees - .5F) * math::kPi / 180.F;
            scene::Transform pose;
            pose.rotation = math::Quat::FromAxisAngle({0, 1, 0}, tilt);
            ASSERT_TRUE(scene_->scene.SetTransform(lamp, pose).IsOk());
            auto result = Measure(spot, camera,
                                  "spot" + std::to_string(degrees) + (perspective ? "_p" : "_o"));
            ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
            const auto solid = result.Unwrap().At(44, 48);
            EXPECT_GE(solid, 0.F) << degrees << ' ' << perspective;
            EXPECT_LE(solid, .02F) << degrees << ' ' << perspective;
            EXPECT_GE(result.Unwrap().At(64, 48), .98F) << degrees << ' ' << perspective;
            EXPECT_EQ(result.Unwrap().At(108, 48), -1.F) << degrees << ' ' << perspective;
            std::printf("[Local shadow] spot %g perspective=%d: core=%g hole=%g\n", degrees,
                        perspective ? 1 : 0, solid, result.Unwrap().At(64, 48));
            if (degrees > 75.F) {
                spot.sourceRadius = 0.025F;
                const auto soft = Measure(spot, camera);
                ASSERT_TRUE(soft.IsOk()) << FormatError(soft.GetError());
                EXPECT_GE(soft.Unwrap().At(44, 48), 0.F);
                EXPECT_LE(soft.Unwrap().At(44, 48), .10F);
                EXPECT_GE(soft.Unwrap().At(64, 48), .85F);
                spot.sourceRadius = 0.F;
            }
        }
    }
}

TEST_F(ForwardLocalShadowVisibility, SpherePenumbraGrowsWithSeparationAndStopsAtTheAtlasCap) {
    using namespace duct;
    ASSERT_TRUE(Scene().IsOk());
    ASSERT_TRUE(Plane({0, 0, 2}, {0, 0, -1}, -1.1F, 1.1F, 1.1F).IsOk());
    const auto blocker = Plane({0, 0, 1.3F}, {0, 0, 1}, 0.F, .85F, .95F).Unwrap();
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    const auto camera = Camera({0, 0, 1}, 1.55F);
    const auto measure = [&](auto& light, std::string_view kind) {
        for (const float radius : {0.F, .19F}) {
            light.sourceRadius = radius;
            std::array<unsigned, 3> widths{};
            const std::array depths{1.7F, .40F, .18F};
            for (std::size_t i = 0; i < depths.size(); ++i) {
                ASSERT_TRUE(
                    scene_->scene.SetTransform(blocker, {.position = {0, 0, depths[i]}}).IsOk());
                const auto artifact =
                    std::string(kind) + (radius > 0.F ? "_pcss_" : "_pcf_") + std::to_string(i);
                const auto result = Measure(light, camera, artifact);
                ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
                for (unsigned x = 40; x < 88; ++x) {
                    float mean = 0.F;
                    for (unsigned y = 30; y < 67; ++y)
                        mean += result.Unwrap().At(x, y) / 37.F;
                    if (mean > .1F && mean < .9F)
                        ++widths[i];
                }
            }
            std::printf("[Sphere PCSS] %.*s radius=%.2f 10-90 widths=%u/%u/%u px\n",
                        static_cast<int>(kind.size()), kind.data(), radius, widths[0], widths[1],
                        widths[2]);
            if (radius > 0.F) {
                EXPECT_GT(widths[1], widths[0]) << kind;
                EXPECT_NEAR(widths[2], widths[1], 1.F) << kind;
            }
        }
    };
    auto& point =
        scene_->world
            .AddComponent<scene::PointLight>(lamp, scene::PointLight{.intensity = 8, .range = 4})
            .Unwrap()
            .get();
    measure(point, "Point");
    point.enabled = false;
    auto& spot =
        scene_->world
            .AddComponent<scene::SpotLight>(lamp, scene::SpotLight{.intensity = 8, .range = 4})
            .Unwrap()
            .get();
    measure(spot, "Spot");
}

TEST_F(ForwardLocalShadowVisibility, RectanglePenumbraGrowsWithBlockerSeparation) {
    using namespace duct;
    const auto setup = Scene();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    auto receiver = Plane({0, 0, 2}, {0, 0, -1}, -1.1F, 1.1F, 1.1F);
    ASSERT_TRUE(receiver.IsOk()) << FormatError(receiver.GetError());
    const auto blocker = Plane({0, 0, 1.3F}, {0, 0, 1}, 0.F, .8F, .8F);
    ASSERT_TRUE(blocker.IsOk()) << FormatError(blocker.GetError());
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    auto& light =
        scene_->world
            .AddComponent<scene::RectangleLight>(
                lamp,
                scene::RectangleLight{.luminance = 750, .width = .16F, .height = .10F, .range = 4})
            .Unwrap()
            .get();
    // At z=2 on the +Z face, the 128 tile has 108 nominal pixels. Even the
    // far blocker's major penumbra radius stays below the filter's 8 px cap.
    EXPECT_LT(.08F * 54.F / 2.F * (2.F / .45F - 1.F), 8.F);
    std::array<unsigned, 2> widths{};
    const auto camera = Camera({0, 0, 1}, 1.5F);
    for (const auto [i, depth] : {std::pair{0U, 1.3F}, {1U, .45F}}) {
        scene::Transform pose;
        pose.position.z = depth;
        ASSERT_TRUE(scene_->scene.SetTransform(blocker.Unwrap(), pose).IsOk());
        const auto measured = Measure(light, camera, "rectangle" + std::to_string(i));
        ASSERT_TRUE(measured.IsOk()) << FormatError(measured.GetError());
        const auto& v = measured.Unwrap();
        EXPECT_GE(v.At(24, 48), 0.F);
        EXPECT_LE(v.At(24, 48), .02F);
        EXPECT_GE(v.At(105, 48), .98F);
        for (unsigned x = 32; x < 97; ++x) {
            float average = 0.F;
            for (unsigned y = 24; y < 73; ++y)
                average += v.At(x, y) / 49.F;
            if (average > .1F && average < .9F)
                ++widths[i];
        }
    }
    EXPECT_GT(widths[1], widths[0]);
    std::printf("[Local shadow] Rectangle 10-90 width: near=%u far=%u pixels\n", widths[0],
                widths[1]);
    for (const float depth : {-.2F, 0.F}) {
        ASSERT_TRUE(
            scene_->scene.SetTransform(blocker.Unwrap(), {.position = {0, 0, depth}}).IsOk());
        const auto unblocked = Measure(light, camera);
        ASSERT_TRUE(unblocked.IsOk()) << FormatError(unblocked.GetError());
        EXPECT_GE(unblocked.Unwrap().At(24, 48), .98F) << depth;
    }
    float worst = 1.F;
    for (const auto direction :
         {math::Normalize(float3{1, 0, 1}), math::Normalize(float3{-1, 0, 1}),
          math::Normalize(float3{0, 1, 1}), math::Normalize(float3{0, -1, 1})}) {
        const auto rotation = math::TryFromToRotation({0, 0, 1}, -direction).Unwrap();
        ASSERT_TRUE(scene_->scene
                        .SetTransform(receiver.Unwrap(),
                                      {.position = 2.F * direction, .rotation = rotation})
                        .IsOk());
        const auto unblocked = Measure(light, Camera(direction, .95F));
        ASSERT_TRUE(unblocked.IsOk()) << FormatError(unblocked.GetError());
        for (unsigned y = 42; y < 55; ++y)
            for (unsigned x = 58; x < 71; ++x)
                worst = (std::min)(worst, unblocked.Unwrap().At(x, y));
    }
    EXPECT_GE(worst, .98F);
    std::printf("[Local shadow] rectangle unoccluded hemisphere seams min=%g\n", worst);
}

TEST_F(ForwardLocalShadowVisibility, TwelveCubeSeamsAndClosedMillimeterWall) {
    using namespace duct;
    const auto setup = Scene();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    const auto receiver = Plane({}, {0, 0, 1}, -1.2F, 1.2F, 1.2F);
    ASSERT_TRUE(receiver.IsOk()) << FormatError(receiver.GetError());

    std::vector<StaticMeshVertex> vertices;
    for (const float z : {0.F, .001F}) {
        for (const auto& p :
             {float3{-.45F, -.45F, z}, {.45F, -.45F, z}, {.45F, .45F, z}, {-.45F, .45F, z}}) {
            vertices.push_back({p, {0, 0, 1}, {}, {1, 0, 0, 1}});
        }
    }
    const AssetId wallMesh{0x3281, 0};
    RegisterMesh(scene_->resources, scene_->assets, wallMesh, "/local_visibility/thin.mesh",
                 MeshResource(std::move(vertices),
                              {0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4,
                               1, 2, 6, 1, 6, 5, 2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7},
                              std::vector<MeshResource::SubMesh>{{0, 36, 0}}));
    const auto wall = scene_->scene.CreateEntity().Unwrap();
    auto& wallRenderer = scene_->world.AddComponent<scene::MeshRenderer>(wall).Unwrap().get();
    wallRenderer.meshRef.assetId = wallMesh;
    wallRenderer.materials = {{kWhite}};
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    auto& light =
        scene_->world
            .AddComponent<scene::PointLight>(lamp, scene::PointLight{.intensity = 14, .range = 4})
            .Unwrap()
            .get();
    constexpr std::array axes{float3{1, 0, 0}, float3{0, 1, 0}, float3{0, 0, 1}};
    float maxJump = 0.F;
    float minLitFraction = 1.F;
    unsigned id = 0;
    for (unsigned a = 0; a < axes.size(); ++a) {
        for (unsigned b = a + 1; b < axes.size(); ++b) {
            for (const float u : {-1.F, 1.F}) {
                for (const float v : {-1.F, 1.F}) {
                    const auto direction = math::Normalize(u * axes[a] + v * axes[b]);
                    const auto pose = math::TryFromToRotation({0, 0, 1}, -direction).Unwrap();
                    ASSERT_TRUE(scene_->scene
                                    .SetTransform(receiver.Unwrap(),
                                                  {.position = 2.F * direction, .rotation = pose})
                                    .IsOk());
                    ASSERT_TRUE(
                        scene_->scene
                            .SetTransform(wall, {.position = .7F * direction, .rotation = pose})
                            .IsOk());
                    const auto camera = Camera(direction, .95F);
                    const auto separator = u * axes[a] - v * axes[b];
                    const auto screen =
                        camera.viewMatrix * float4{separator.x, separator.y, separator.z, 0};
                    const bool horizontal = std::abs(screen.x) >= std::abs(screen.y);
                    const auto x = horizontal ? 8U : 0U, y = horizontal ? 0U : 8U;
                    for (const float radius : {0.F, .06F}) {
                        light.sourceRadius = radius;
                        for (const bool blocked : {false, true}) {
                            scene_->world.TryGetComponent<scene::MeshRenderer>(wall)->visible =
                                blocked;
                            const auto m = Measure(light, camera,
                                                   "seam" + std::to_string(id) +
                                                       (radius == 0.F ? "_pcf" : "_pcss") +
                                                       (blocked ? "_dark" : "_lit"));
                            ASSERT_TRUE(m.IsOk()) << FormatError(m.GetError());
                            const float first = m.Unwrap().At(64 - x, 48 - y);
                            const float second = m.Unwrap().At(64 + x, 48 + y);
                            EXPECT_GE(first, 0.F);
                            EXPECT_GE(second, 0.F);
                            maxJump = (std::max)(maxJump, std::abs(first - second));
                            if (blocked) {
                                EXPECT_LE(first, .02F);
                                EXPECT_LE(second, .02F);
                            } else {
                                unsigned lit = 0;
                                for (unsigned j = 32; j < 65; ++j)
                                    for (unsigned i = 48; i < 81; ++i)
                                        lit += m.Unwrap().At(i, j) >= .98F ? 1U : 0U;
                                minLitFraction = (std::min)(minLitFraction, float(lit) / (33 * 33));
                            }
                        }
                    }
                    ++id;
                }
            }
        }
    }
    EXPECT_LE(maxJump, .03F);
    EXPECT_GE(minLitFraction, .99F);
    std::printf("[Local shadow] max seam jump=%g, worst unoccluded sloped coverage=%g\n", maxJump,
                minLitFraction);
    light.sourceRadius = 0.F;
    auto wallRotation = math::TryFromToRotation({0, 0, 1}, {1, 0, 0}).Unwrap();
    ASSERT_TRUE(
        scene_->scene.SetTransform(wall, {.position = {0, 0, 1.55F}, .rotation = wallRotation})
            .IsOk());
    const auto receiverRotation = math::TryFromToRotation({0, 0, 1}, {0, 0, -1}).Unwrap();
    ASSERT_TRUE(
        scene_->scene
            .SetTransform(receiver.Unwrap(), {.position = {0, 0, 2}, .rotation = receiverRotation})
            .IsOk());
    ASSERT_TRUE(scene_->scene.SetTransform(lamp, {.position = {-.6F, 0, .3F}}).IsOk());
    const auto contact = Measure(light, Camera({0, 0, 1}, 1.1F), "contact");
    ASSERT_TRUE(contact.IsOk()) << FormatError(contact.GetError());
    float separation = 0.F;
    for (unsigned x = 63; x > 45; --x) {
        float line = 0.F;
        for (unsigned y = 36; y < 61; ++y)
            line += contact.Unwrap().At(x, y) / 25.F;
        if (line <= .5F) {
            separation = float(64U - x) * 2.F / kExtent.width;
            break;
        }
        separation = 1.F;
    }
    const float texel = 2.F * 1.7F / (128.F - 20.F);
    EXPECT_LE(separation, texel);
    std::printf("[Local shadow] contact separation=%g internal texels\n", separation / texel);
}

TEST_F(ForwardLocalShadowVisibility, LitTileEdgeIgnoresItsOppositeDepthNeighbor) {
    using namespace duct;
    const auto setup = Scene();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    // Morton places +X and -X next to each other. Only +X has the near occluder;
    // the -X receiver approaches both nominal vertical edges without obstruction.
    ASSERT_TRUE(Plane({.6F, 0, 0}, {-1, 0, 0}, -1.1F, 1.1F, 1.1F).IsOk());
    ASSERT_TRUE(Plane({-1.6F, 0, 0}, {1, 0, 0}, -1.7F, 1.7F, 1.7F).IsOk());
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    auto& light =
        scene_->world
            .AddComponent<scene::PointLight>(lamp, scene::PointLight{.intensity = 14, .range = 4})
            .Unwrap()
            .get();
    const auto result = Measure(light, Camera({-1, 0, 0}, .95F, false, 1.6F), "opposite_neighbor");
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    float worst = 1.F;
    for (unsigned y = 34; y < 63; ++y) {
        for (const unsigned x : {0U, 1U, 2U, 126U, 127U, 128U})
            worst = (std::min)(worst, result.Unwrap().At(x, y));
    }
    EXPECT_GE(worst, .98F);
    std::printf("[Local shadow] lit tile edges with opposite-depth neighbor min=%g\n", worst);
    light.sourceRadius = .05F;
    const auto sphere = Measure(light, Camera({-1, 0, 0}, .95F, false, 1.6F));
    ASSERT_TRUE(sphere.IsOk()) << FormatError(sphere.GetError());
    for (unsigned y = 34; y < 63; ++y)
        for (const unsigned x : {0U, 1U, 2U, 126U, 127U, 128U})
            EXPECT_GE(sphere.Unwrap().At(x, y), .98F) << x << ',' << y;
}

TEST_F(ForwardLocalShadowVisibility, PixelNoiseDoesNotRepeatAt64Pixels) {
    using namespace duct;
    const auto setup = Scene();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    ASSERT_TRUE(Plane({0, 0, 1.5F}, {0, 0, -1}, -1.4F, 1.4F, 1.1F).IsOk());
    ASSERT_TRUE(Plane({.132F, 0, .75F}, {0, 0, 1}, 0, .8F, .8F).IsOk());
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    auto& light =
        scene_->world
            .AddComponent<scene::PointLight>(lamp, scene::PointLight{.intensity = 12, .range = 4})
            .Unwrap()
            .get();
    auto camera = Camera({0, 0, 1}, .95F);
    const auto first = Measure(light, camera);
    ASSERT_TRUE(first.IsOk()) << FormatError(first.GetError());
    // Pan left in camera space by exactly 64 pixels; the compared samples hit the same surface.
    camera.cameraPosition.x += 128.F / kExtent.width;
    camera.viewMatrix = float4x4::TryLookAt(camera.cameraPosition,
                                            camera.cameraPosition + float3{0, 0, 1}, {0, 1, 0})
                            .Unwrap();
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    const auto shifted = Measure(light, camera);
    ASSERT_TRUE(shifted.IsOk()) << FormatError(shifted.GetError());
    unsigned distinct = 0;
    for (unsigned y = 24; y < 73; ++y)
        for (unsigned x = 44; x < 51; ++x) {
            const auto a = first.Unwrap().At(x, y);
            const auto b = shifted.Unwrap().At(x + 64, y);
            if (a >= 0.F && b >= 0.F && std::abs(a - b) > .03F)
                ++distinct;
        }
    EXPECT_GT(distinct, 10U);
    std::printf("[Local shadow] non-repeating 64px phases: %u of 343 comparisons\n", distinct);
}

TEST_F(ForwardClusteredLights, GrazingNormalMapKeepsDirectionalAndPointLight) {
    using namespace duct;
    using resource::TextureResource;
    scene_ = std::make_unique<duct::tests::rendering::ForwardGpuScene>();
    auto& scene = *scene_;
    const AssetId meshId{0x8105, 0}, materialId{0x8106, 0}, normalId{0x8107, 0};
    RegisterMesh(scene.resources, scene.assets, meshId, "/grazing/quad",
                 MakeQuadMesh(-.75F, .75F, -.75F, .75F));
    // At the center, Ng = +Z and V = +Z; this texture tilts N past the view toward +X.
    auto normal = scene.resources.RegisterLoaded<TextureResource>(
        "/grazing/normal",
        TextureResource(1, 1, resource::TextureFormat::R8G8B8A8_UNorm,
                        {std::byte{250}, std::byte{128}, std::byte{108}, std::byte{255}}));
    ASSERT_TRUE(normal.IsOk()) << FormatError(normal.GetError());
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(normalId, "/grazing/normal",
                                   resource::Traits<TextureResource>::GetTypeHash())
                    .IsOk());
    resource::MaterialTextureSlots slots;
    slots.normalMap.texture.assetId = normalId;
    auto material = scene.resources.RegisterLoaded<MaterialResource>(
        "/grazing/material", MaterialResource({1, 1, 1, 1}, 0, 1, 1, {}, slots));
    ASSERT_TRUE(material.IsOk()) << FormatError(material.GetError());
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(materialId, "/grazing/material",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    AddRenderable(scene.scene, scene.world, meshId, materialId, 0);
    const auto sun = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene
                    .SetTransform(
                        sun, {.rotation = math::TryFromToRotation({0, 0, -1}, {1, 0, 0}).Unwrap()})
                    .IsOk());
    ASSERT_TRUE(
        scene.world
            .AddComponent<scene::DirectionalLight>(
                sun,
                scene::DirectionalLight{.color = {1, 0, 0}, .intensity = 2, .ambientStrength = 0})
            .IsOk());
    const auto point = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(point, {.position = {1, 0, .25F}}).IsOk());
    ASSERT_TRUE(scene.world
                    .AddComponent<scene::PointLight>(
                        point, scene::PointLight{.color = {0, 1, 0}, .intensity = 2, .range = 2})
                    .IsOk());
    render_runtime::CreateOptions options;
    options.output = render_runtime::ViewportOutput::ViewportTexture;
    options.environmentPolicy = render_runtime::EnvironmentPolicy::AllowNoEnvironment;
    auto started = scene.Start(setup_->context, DUCT_SHADER_DIR, options, kRenderOwner);
    ASSERT_TRUE(started.IsOk()) << FormatError(started.GetError());
    auto capture = CaptureLinear(1);
    ASSERT_TRUE(capture.IsOk()) << FormatError(capture.GetError());
    EXPECT_GT(Sample(capture.Unwrap(), 64, 48, 0), .1F); // Directional only.
    EXPECT_GT(Sample(capture.Unwrap(), 64, 48, 1), .1F); // Clustered point only.
    EXPECT_FLOAT_EQ(Sample(capture.Unwrap(), 64, 48, 2), 0.F);
}

TEST_F(ForwardClusteredLights, SmoothDielectricKeepsTheAlignedGgxPeak) {
    constexpr float roughness = .05F;
    // A black dielectric isolates the Fresnel specular term from diffuse and ambient.
    auto prepared = Prepare(255, true, {}, std::nullopt, false, {0, 0, 0}, roughness);
    ASSERT_TRUE(prepared.IsOk()) << duct::FormatError(prepared.GetError());
    auto captured = CaptureLinear(0);
    ASSERT_TRUE(captured.IsOk()) << duct::FormatError(captured.GetError());

    // At the center of the odd-sized view, L = V = H = +Z. Account for the flat
    // normal texture's UNORM8 encoding of (0.5, 0.5, 1).
    const double nz = 1.0 / std::sqrt(1.0 + 2.0 / (255.0 * 255.0));
    const double alphaSquared = std::pow(static_cast<double>(roughness), 4.0);
    const double ggxDenominator = (1.0 - nz * nz) + alphaSquared * nz * nz;
    const double distribution = alphaSquared / (std::acos(-1.0) * ggxDenominator * ggxDenominator);
    const double k = std::pow(1.0 + roughness, 2.0) / 8.0;
    const double smith = nz / (nz * (1.0 - k) + k);
    const double reference = 2.0 * .04 * distribution * smith * smith / (4.0 * nz);
    EXPECT_NEAR(Sample(captured.Unwrap(), kExtent.width / 2, kExtent.height / 2, 0), reference,
                reference * .02);
}

TEST_F(ForwardClusteredLights, InertEnvironmentLightsGlossySurfaceFromARectangle) {
    using namespace duct;
    constexpr float roughness = .5F;
    constexpr float halfSize = .35F;
    auto prepared = Prepare(255, false, {}, std::nullopt, false, {0, 0, 0}, roughness);
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene_->scene
                    .SetTransform(lamp, {.position = {0, 0, 1}, .rotation = math::Quat{1, 0, 0, 0}})
                    .IsOk());
    ASSERT_TRUE(
        scene_->world
            .AddComponent<scene::RectangleLight>(lamp, scene::RectangleLight{.luminance = 1,
                                                                             .width = 2 * halfSize,
                                                                             .height = 2 * halfSize,
                                                                             .range = 10})
            .IsOk());
    const auto rendered = CaptureLinear(1);
    ASSERT_TRUE(rendered.IsOk()) << FormatError(rendered.GetError());
    const double nz = 1.0 / std::sqrt(1.0 + 2.0 / (255.0 * 255.0));
    constexpr int count = 128;
    constexpr double step = 2.0 * halfSize / count;
    constexpr double k = (1 + roughness) * (1 + roughness) / 8;
    constexpr double alphaSquared = roughness * roughness * roughness * roughness;
    const double gv = nz / (k + (1 - k) * nz);
    double reference = 0;
    for (int j = 0; j < count; ++j) {
        for (int i = 0; i < count; ++i) {
            const double x = (i + .5) * step - halfSize, y = (j + .5) * step - halfSize;
            const double distance = std::sqrt(1 + x * x + y * y);
            const double lz = 1 / distance;
            const double nl = nz * (1 + (x + y) / 255.0) * lz;
            const double vh = std::sqrt(.5 * (1 + lz));
            const double nh = (nz + nl) / (2 * vh);
            const double denominator = 1 + nh * nh * (alphaSquared - 1);
            const double d = alphaSquared / (std::acos(-1.0) * denominator * denominator);
            const double gl = nl / (k + (1 - k) * nl);
            const double f = .04 + .96 * std::pow(1 - vh, 5);
            reference += (d * gv * gl * f / (4 * nz)) * step * step / std::pow(distance, 3);
        }
    }
    reference *= (1.0 - .0001) * (1.0 - .0001);
    const float measured = Sample(rendered.Unwrap(), kExtent.width / 2, kExtent.height / 2, 0);
    std::printf("[Rectangle LTC] inert center measured=%g reference=%g\n", measured, reference);
    EXPECT_NEAR(measured, reference, reference * .08);
    const auto evidence = tests::rendering::detail::CurrentGpuGateEvidenceRoot();
    ASSERT_TRUE(evidence.IsOk()) << FormatError(evidence.GetError());
    if (evidence.Unwrap()) {
        std::vector<float> luminance;
        luminance.reserve(kExtent.width * kExtent.height);
        for (std::uint32_t y = 0; y < kExtent.height; ++y)
            for (std::uint32_t x = 0; x < kExtent.width; ++x)
                luminance.push_back(.2126F * Sample(rendered.Unwrap(), x, y, 0) +
                                    .7152F * Sample(rendered.Unwrap(), x, y, 1) +
                                    .0722F * Sample(rendered.Unwrap(), x, y, 2));
        const auto written = io::WriteBinaryFileAtomic(*evidence.Unwrap() / "rectangle_inert.f32",
                                                       std::as_bytes(std::span{luminance}));
        ASSERT_TRUE(written.IsOk()) << FormatError(written.GetError());
    }
}

class ForwardRectanglePerformance : public ForwardClusteredLights {
  protected:
    // Keep the debug layer, but do not time GPU-based validation's instrumented shaders.
    auto GpuBasedValidation() const noexcept -> bool override { return false; }
};

TEST_F(ForwardRectanglePerformance, FullViewportRectangleGpuTiming) {
    using namespace duct;
#if defined(_MSC_VER) && defined(_WIN32)
    char* value = nullptr;
    std::size_t length = 0;
    ASSERT_EQ(_dupenv_s(&value, &length, "DUCT_RECTANGLE_GPU_TIMING"), 0);
    const std::unique_ptr<char, decltype(&std::free)> enabled(value, &std::free);
    if (!enabled)
#else
    if (!std::getenv("DUCT_RECTANGLE_GPU_TIMING"))
#endif
        GTEST_SKIP() << "Set DUCT_RECTANGLE_GPU_TIMING for the 1080p timestamp fixture";

    auto prepared = Prepare(255, false, {}, std::nullopt, false, {.5F, .5F, .5F}, .5F);
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    auto& scene = *scene_;
    const auto area = scene.scene.CreateEntity().Unwrap();
    const auto point = scene.scene.CreateEntity().Unwrap();
    const auto spot = scene.scene.CreateEntity().Unwrap();
    const scene::Transform emitter{.position = {0, 0, .25F}, .rotation = math::Quat{1, 0, 0, 0}};
    ASSERT_TRUE(scene.scene.SetTransform(area, emitter).IsOk());
    ASSERT_TRUE(scene.scene.SetTransform(point, emitter).IsOk());
    ASSERT_TRUE(scene.scene.SetTransform(spot, {.position = emitter.position}).IsOk());
    auto& areaLight =
        scene.world
            .AddComponent<scene::RectangleLight>(
                area,
                scene::RectangleLight{
                    .luminance = 3, .width = 1.2F, .height = .8F, .range = 4, .enabled = false})
            .Unwrap()
            .get();
    auto& pointLight =
        scene.world
            .AddComponent<scene::PointLight>(
                point, scene::PointLight{.intensity = .3F, .range = 4, .enabled = false})
            .Unwrap()
            .get();
    auto& spotLight =
        scene.world
            .AddComponent<scene::SpotLight>(
                spot, scene::SpotLight{.intensity = .3F, .range = 4, .enabled = false})
            .Unwrap()
            .get();
    auto camera = MakeExternalCameraView().Unwrap();
    camera.projectionMatrix = float4x4::Ortho(-.7F, .7F, -.394F, .394F, .1F, 20.F);
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    auto& context = setup_->context;
    auto timer = app::GpuFrameTimer::Create(*context.device, 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    constexpr render::Extent2D extent{1920, 1080};
    const render::OutputId output{"rectangle-timing"};
    for (std::string_view phase : {"off", "rectangle", "off-return", "point-spot"}) {
        SCOPED_TRACE(phase);
        areaLight.enabled = phase == "rectangle";
        pointLight.enabled = spotLight.enabled = phase == "point-spot";
        std::vector<double> samples;
        for (int frame = 0; frame < 28; ++frame) {
            const auto result = RenderAndReadViewport(
                *context.platform, *context.device, context.primaryPresentationTarget,
                *scene.runtime, *scene.lifecycle, camera, {},
                {{.outputId = output,
                  .camera = render_runtime::ViewExternalCamera{camera},
                  .extent = extent,
                  .enableDepthNormalPrepass = true}},
                nullptr, {}, nullptr, {}, {}, 0.F, timer.Unwrap().get());
            ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
            if (frame < 4)
                continue;
            const auto& latest = timer.Unwrap()->Latest();
            ASSERT_EQ(latest.status, app::GpuTimingStatus::Ready);
            const auto pass = std::ranges::find(latest.passes, "scene_color/rectangle-timing",
                                                &app::GpuPassTiming::name);
            ASSERT_NE(pass, latest.passes.end());
            samples.push_back(pass->gpuNs / 1.0e6);
        }
        std::ranges::sort(samples);
        std::printf("[Rectangle timing] %.*s n=%zu P50=%.3f ms P95=%.3f ms\n",
                    static_cast<int>(phase.size()), phase.data(), samples.size(),
                    .5 * (samples[11] + samples[12]), samples[22]);
    }
}

TEST_F(ForwardClusteredLights, AuthoredRectangleKeepsTheNearestEdgeAndUsesOneSidedEmission) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255).IsOk());
    const auto entity = scene_->scene.CreateEntity().Unwrap();
    auto& rectangle =
        scene_->world
            .AddComponent<scene::RectangleLight>(entity, scene::RectangleLight{.luminance = 2.0F,
                                                                               .width = 1.8F,
                                                                               .height = .6F,
                                                                               .range = 1.0F,
                                                                               .enabled = false})
            .Unwrap()
            .get();
    ASSERT_TRUE(
        scene_->scene
            .SetTransform(entity, {.position = {1.2F, 0, .55F}, .rotation = math::Quat{1, 0, 0, 0}})
            .IsOk());
    auto off = CaptureLinear(0);
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    rectangle.enabled = true;
    auto on = CaptureLinear(1);
    ASSERT_TRUE(on.IsOk()) << FormatError(on.GetError());
    EXPECT_EQ(on.Unwrap().table[13], 2U);
    EXPECT_FLOAT_EQ(std::bit_cast<float>(on.Unwrap().table[12]), 1.8F);
    EXPECT_FLOAT_EQ(std::bit_cast<float>(on.Unwrap().table[14]), .6F);
    EXPECT_FLOAT_EQ(std::bit_cast<float>(on.Unwrap().table[15]), 1.0F);
    EXPECT_GT(Sample(on.Unwrap(), 64, 48, 0), Sample(off.Unwrap(), 64, 48, 0));
    rectangle.range = .6F;
    auto outside = CaptureLinear(1);
    ASSERT_TRUE(outside.IsOk()) << FormatError(outside.GetError());
    EXPECT_FLOAT_EQ(Sample(outside.Unwrap(), 64, 48, 0), Sample(off.Unwrap(), 64, 48, 0));
    rectangle.range = 1.0F;
    ASSERT_TRUE(scene_->scene.SetTransform(entity, {.position = {1.2F, 0, .55F}}).IsOk());
    auto back = CaptureLinear(1);
    ASSERT_TRUE(back.IsOk()) << FormatError(back.GetError());
    for (const auto x : {44U, 64U, 96U})
        EXPECT_FLOAT_EQ(Sample(back.Unwrap(), x, 48, 0), Sample(off.Unwrap(), x, 48, 0));
}

TEST_F(ForwardClusteredLights, WordBoundariesAndSpotCosinesAgreeWithLinearReference) {
    ASSERT_TRUE(Prepare(255).IsOk());
    auto& world = scene_->world;
    std::vector<duct::ecs::EntityHandle> points;
    for (unsigned i = 0; i < 257; ++i) {
        auto entity = scene_->scene.CreateEntity();
        ASSERT_TRUE(entity.IsOk());
        points.push_back(entity.Unwrap());
        ASSERT_TRUE(
            scene_->scene.SetTransform(entity.Unwrap(), {.position = kPointPosition}).IsOk());
        ASSERT_TRUE(world
                        .AddComponent<duct::scene::PointLight>(
                            entity.Unwrap(), duct::scene::PointLight{.color = {1, 0, 0},
                                                                     .intensity = 0.02F,
                                                                     .range = kRange,
                                                                     .enabled = false})
                        .IsOk());
    }
    auto off = CaptureLinear(0);
    ASSERT_TRUE(off.IsOk()) << duct::FormatError(off.GetError());
    for (const auto count : {1U, 31U, 32U, 33U, 255U, 256U, 257U, 0U, 1U}) {
        SCOPED_TRACE(count);
        for (std::size_t i = 0; i < points.size(); ++i)
            world.TryGetComponent<duct::scene::PointLight>(points[i])->enabled = i < count;
        auto actual = CaptureLinear(count);
        ASSERT_TRUE(actual.IsOk()) << duct::FormatError(actual.GetError());
        for (const auto x : {3U, 32U, 64U, 96U, 125U}) {
            const float px = (2.0F * (static_cast<float>(x) + 0.5F) / kExtent.width) - 1.0F;
            const double delta = std::abs(px) < 0.75F
                                     ? count * Expected({px, 0, 0}, kPointPosition, 0.02F, {})
                                     : 0.0;
            const auto expected = Sample(off.Unwrap(), x, 48, 0) + delta;
            EXPECT_NEAR(Sample(actual.Unwrap(), x, 48, 0), expected, 0.002 + 0.002 * expected);
            EXPECT_FLOAT_EQ(Sample(actual.Unwrap(), x, 48, 1), Sample(off.Unwrap(), x, 48, 1));
            if (count && delta > 0) {
                const auto words = (count + 31) / 32;
                const auto cell = (5 * 4 + 48 / 32) * 5 + x / 32;
                unsigned hits = 0;
                for (unsigned word = 0; word < words; ++word)
                    hits += std::popcount(actual.Unwrap().table[count * 16 + cell * words + word]);
                EXPECT_EQ(hits, count);
            }
        }
    }
    world.TryGetComponent<duct::scene::PointLight>(points.front())->enabled = false;
    auto spot = scene_->scene.CreateEntity();
    ASSERT_TRUE(spot.IsOk());
    const auto rad = duct::math::kPi / 180.0F;
    auto added = world.AddComponent<duct::scene::SpotLight>(
        spot.Unwrap(), duct::scene::SpotLight{.color = {0, 1, 0}, .intensity = 2, .range = kRange});
    ASSERT_TRUE(added.IsOk());
    const auto litX = 88U;
    const float spotX = (2.0F * (static_cast<float>(litX) + 0.5F) / kExtent.width) - 1.0F;
    ASSERT_TRUE(scene_->scene
                    .SetTransform(
                        spot.Unwrap(),
                        {.position = {spotX, 0, 1},
                         .rotation = duct::math::TryFromToRotation({0, 0, 1}, {0, 0, -1}).Unwrap()})
                    .IsOk());
    for (const auto angles : {std::array{0.1F, 0.100001F}, std::array{6.0F, 22.0F}}) {
        added.Unwrap().get().innerHalfAngle = angles[0] * rad;
        added.Unwrap().get().outerHalfAngle = angles[1] * rad;
        const std::array cosines{std::cos(angles[0] * rad), std::cos(angles[1] * rad)};
        EXPECT_EQ(cosines[0] == cosines[1], angles[0] == 0.1F);
        auto actual = CaptureLinear(1);
        ASSERT_TRUE(actual.IsOk()) << duct::FormatError(actual.GetError());
        EXPECT_EQ(actual.Unwrap().table[7], std::bit_cast<std::uint32_t>(cosines[1]));
        EXPECT_EQ(actual.Unwrap().table[12], std::bit_cast<std::uint32_t>(cosines[0]));
        for (const auto x : {litX, litX + 1, litX - 12, litX - 24}) {
            const float px = (2.0F * (static_cast<float>(x) + 0.5F) / kExtent.width) - 1.0F;
            const auto delta = Expected({px, 0, 0}, {spotX, 0, 1}, 2.0F, cosines);
            const auto expected = Sample(off.Unwrap(), x, 48, 1) + delta;
            EXPECT_NEAR(Sample(actual.Unwrap(), x, 48, 1), expected, 0.002 + 0.002 * expected);
            if (delta > 0) {
                const auto cell = (5 * 4 + 48 / 32) * 5 + x / 32;
                EXPECT_EQ(actual.Unwrap().table[16 + cell] & 1U, 1U);
            }
        }
    }
}

TEST_F(ForwardClusteredLights, FourOutputsSelectIndependentTablesAndRetireRemovedView) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255).IsOk());
    auto light = scene_->scene.CreateEntity();
    ASSERT_TRUE(light.IsOk());
    ASSERT_TRUE(scene_->scene.SetTransform(light.Unwrap(), {.position = kPointPosition}).IsOk());
    ASSERT_TRUE(
        scene_->world
            .AddComponent<scene::PointLight>(
                light.Unwrap(), scene::PointLight{.color = {1, 0, 0}, .intensity = 2, .range = 2})
            .IsOk());
    const auto ortho = MakeExternalCameraView().Unwrap();
    auto perspective = ortho;
    perspective.projectionMatrix = float4x4::TryPerspective(.4F, 1.0F, .1F, 20).Unwrap();
    perspective.viewProjectionMatrix = perspective.projectionMatrix * perspective.viewMatrix;
    auto distant = ortho;
    distant.cameraPosition.x = 40;
    distant.viewMatrix =
        float4x4::TryLookAt(distant.cameraPosition, {40, 0, 0}, {0, 1, 0}).Unwrap();
    distant.viewProjectionMatrix = distant.projectionMatrix * distant.viewMatrix;
    std::vector<render_runtime::ViewRequest> requests{
        {.outputId = {"forward_transparency.viewport"},
         .camera = render_runtime::ViewExternalCamera{ortho},
         .extent = kExtent},
        {.outputId = {"second"},
         .camera = render_runtime::ViewExternalCamera{perspective},
         .extent = {79, 81}},
        {.outputId = {"outside"},
         .camera = render_runtime::ViewExternalCamera{distant},
         .extent = {97, 65},
         .clearColor = {0, 0, 0, 1}},
        {.outputId = {"indirect"},
         .camera = render_runtime::ViewExternalCamera{ortho},
         .indirectLightingView = render::IndirectLightingView::IndirectOnly,
         .extent = kExtent}};
    auto& context = setup_->context;
    auto& device = *context.device;
    auto& runtime = *scene_->runtime;
    const auto render = [&](bool expectSecond, bool abort = false) {
        return RenderAndReadViewport(
            *context.platform, device, context.primaryPresentationTarget, runtime,
            *scene_->lifecycle, ortho, {}, requests, nullptr, {}, nullptr, {},
            [&](frame_graph::Graph& graph) -> Result<void> {
                const auto& resources = graph.GetBuilder().GetResourceDeclarations();
                std::vector<rhi::BufferHandle> tables;
                for (const auto& entry : resources) {
                    if (entry.name.starts_with("local_light_table/"))
                        tables.push_back(entry.buffer);
                }
                EXPECT_EQ(tables.size(), expectSecond ? 2U : 1U);
                if (tables.size() == 2)
                    EXPECT_NE(tables[0], tables[1]);
                if (abort)
                    return Result<void>::Err(ErrorCode::OperationCancelled,
                                             "Cancel before submission", ErrorSubsystem::Rendering);
                return Result<void>::Ok();
            });
    };
    auto first = render(true);
    ASSERT_TRUE(first.IsOk()) << FormatError(first.GetError());
    auto second = ReadViewportColor(device, runtime, {"second"});
    auto indirect = ReadViewportColor(device, runtime, {"indirect"});
    auto outside = ReadViewportColor(device, runtime, {"outside"});
    ASSERT_TRUE(second.IsOk());
    ASSERT_TRUE(indirect.IsOk());
    ASSERT_TRUE(outside.IsOk());
    EXPECT_GT(ReadPixel(first.Unwrap(), 64, 48).r, ReadPixel(indirect.Unwrap(), 64, 48).r + 12);
    EXPECT_GT(ReadPixel(second.Unwrap(), 39, 40).r, ReadPixel(indirect.Unwrap(), 64, 48).r + 12);
    EXPECT_EQ(ReadPixel(outside.Unwrap(), 48, 32).r, 0);
    requests.erase(requests.begin() + 1);
    auto next = render(false);
    ASSERT_TRUE(next.IsOk()) << FormatError(next.GetError());
    EXPECT_EQ(first.Unwrap().pixels, next.Unwrap().pixels);
    EXPECT_FALSE(runtime.GetPersistentOutput({"second"}).has_value());
    requests.front().extent = {3840, 2160};
    auto cancelled = render(false, true);
    ASSERT_TRUE(cancelled.IsErr());
    EXPECT_EQ(cancelled.GetError().Code(), ErrorCode::OperationCancelled);
    EXPECT_FALSE(runtime.GetPublishedSceneColor(requests.front().outputId).has_value());
    auto resized = render(false);
    ASSERT_TRUE(resized.IsOk()) << FormatError(resized.GetError());
    EXPECT_EQ(resized.Unwrap().width, 3840U);
    EXPECT_EQ(resized.Unwrap().height, 2160U);
    EXPECT_NEAR(ReadPixel(resized.Unwrap(), 1920, 1080).r, ReadPixel(first.Unwrap(), 64, 48).r, 1);
    requests.front().extent = kExtent;
    auto recovered = render(false);
    ASSERT_TRUE(recovered.IsOk()) << FormatError(recovered.GetError());
    EXPECT_EQ(first.Unwrap().pixels, recovered.Unwrap().pixels);
}

} // namespace duct::tests::rendering::forward_fixture
