#include "editor-app/app/product/dispatch/editor_input_ownership.h"
#include "editor-app/app/product/dispatch/editor_scene_controls_intent_dispatcher.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/workbench/command/editor_command_router.h"
#include "editor-app/app/workbench/viewport/editor_viewport_camera.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "editor-app/app/workbench/viewport/editor_viewport_picker.h"

#include "engine/application/engine_context.h"
#include "engine/application/engine_resources.h"
#include "engine/core/error/error_code.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/io/vfs.h"
#include "engine/core/math/angle.h"
#include "engine/core/math/intersections.h"
#include "engine/core/math/picking.h"
#include "engine/core/math/projection.h"
#include "engine/core/math/quat.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/rendering/render_core/reflection_probe_preview.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/rendering/scene_renderer/culling_system.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_action_registry.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_input_system.h"
#include "engine/ui/editor_framework/editor_services.h"
#include "engine/ui/editor_tools/editor_tool.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"

#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "tests/shared/scoped_env_var.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace duct::editor {
namespace {

using resource::MeshResource;
using resource::StaticMeshVertex;
using resource::Traits;

TEST(EditorViewportFraming, FitsBoundsAndPreservesViewportMinimumRadius) {
    const math::AABB bounds{{-1, -2, -3}, {3, 2, 5}};
    const auto fit = FrameCameraBounds(bounds, {0, 0, -1}, math::kPi / 2, math::kPi / 3, 1);
    const float radius = math::Length(math::Extents(bounds));
    const float distance = radius / std::sin(math::kPi / 6);
    EXPECT_FLOAT_EQ(fit.radius, radius);
    EXPECT_FLOAT_EQ(fit.distance, distance);
    EXPECT_FLOAT_EQ(fit.position.x, 1);
    EXPECT_FLOAT_EQ(fit.position.y, 0);
    EXPECT_FLOAT_EQ(fit.position.z, 1 + distance);
    const math::AABB tiny{{-1e-4F, -1e-4F, -1e-4F}, {1e-4F, 1e-4F, 1e-4F}};
    const auto viewport = FrameCameraBounds(tiny, {0, 0, -1}, math::kPi / 3, math::kPi / 3, 1);
    EXPECT_FLOAT_EQ(viewport.radius, 1);
    EXPECT_NEAR(viewport.position.z, 2, 1e-6F);
    const auto thumbnail = FrameCameraBounds(tiny, {0, 0, -1}, math::kPi / 6, math::kPi / 6, 1e-3F);
    EXPECT_FLOAT_EQ(thumbnail.radius, 1e-3F);
    EXPECT_NEAR(thumbnail.position.z, 1e-3F / std::sin(math::kPi / 12), 1e-7F);
}

[[nodiscard]] auto MakeUnitCubeMesh() -> MeshResource {
    const math::float3 normal{0.0F, 1.0F, 0.0F};
    const math::float2 uv{};
    const math::float4 tangent{1.0F, 0.0F, 0.0F, 1.0F};
    const auto vertex = [&](float x, float y, float z) {
        return StaticMeshVertex{
            .position = {x, y, z},
            .normal = normal,
            .texCoord0 = uv,
            .tangent = tangent,
        };
    };
    std::vector<StaticMeshVertex> vertices{
        vertex(-0.5F, -0.5F, -0.5F), vertex(0.5F, -0.5F, -0.5F), vertex(0.5F, 0.5F, -0.5F),
        vertex(-0.5F, 0.5F, -0.5F),  vertex(-0.5F, -0.5F, 0.5F), vertex(0.5F, -0.5F, 0.5F),
        vertex(0.5F, 0.5F, 0.5F),    vertex(-0.5F, 0.5F, 0.5F),
    };
    std::vector<std::uint32_t> indices{
        0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7, 0, 3, 7, 0, 7, 4,
        1, 5, 6, 1, 6, 2, 0, 4, 5, 0, 5, 1, 3, 2, 6, 3, 6, 7,
    };
    return MeshResource(std::move(vertices), std::move(indices));
}

struct PickerScene {
    io::VFS vfs;
    resource::Registry resources{vfs};
    resource::AssetRegistry assets;
    ecs::World world;
    scene::World sceneWorld{world};
    ViewportPicker picker;
    ViewportCameraState camera{};
    dgui::Rect imageRect{.min = {}, .max = {.x = 640.0F, .y = 480.0F}};
    core::AssetId cubeAsset{1, 0};

    PickerScene() {
        camera.position = {0.0F, 0.0F, 4.0F};
        auto loaded = resources.RegisterLoaded<MeshResource>("/meshes/cube", MakeUnitCubeMesh());
        EXPECT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
        auto registered =
            assets.RegisterAsset(cubeAsset, "/meshes/cube", Traits<MeshResource>::GetTypeHash());
        EXPECT_TRUE(registered.IsOk()) << registered.GetError().Message();
    }

    void RebuildTransforms() {
        scene::ComputeWorldTransforms compute(world);
        compute.OnUpdate();
    }

    auto SpawnCube(const scene::Transform& transform,
                   std::optional<core::SceneEntityId> id = std::nullopt) -> ecs::EntityHandle {
        auto entity =
            id.has_value() ? sceneWorld.CreateEntityWithId(*id) : sceneWorld.CreateEntity();
        EXPECT_TRUE(entity.IsOk()) << entity.GetError().Message();
        const ecs::EntityHandle handle = entity.Unwrap();
        EXPECT_TRUE(sceneWorld.SetTransform(handle, transform).IsOk());
        auto renderer = world.AddComponent<scene::MeshRenderer>(handle);
        EXPECT_TRUE(renderer.IsOk()) << renderer.GetError().Message();
        renderer.Unwrap().get().visible = true;
        renderer.Unwrap().get().meshRef.assetId = cubeAsset;
        RebuildTransforms();
        return handle;
    }

    [[nodiscard]] auto CameraView() const -> scene::CameraView {
        auto view = BuildSceneCameraView(camera, 640, 480);
        EXPECT_TRUE(view.IsOk()) << view.GetError().Message();
        return view.Unwrap();
    }

    [[nodiscard]] auto MakeRequest(dgui::Vec2 pointer) const -> ViewportPickRequest {
        const auto view = CameraView();
        auto inverse = view.viewProjectionMatrix.TryInverse();
        EXPECT_TRUE(inverse.IsOk()) << inverse.GetError().Message();
        return {
            .pointerScreen = pointer,
            .imageRect = imageRect,
            .inverseViewProjection = inverse.Unwrap(),
        };
    }

    [[nodiscard]] auto PointerForWorld(math::float3 worldPosition) const -> dgui::Vec2 {
        const auto view = CameraView();
        auto screen =
            math::TryProjectWorldToScreen(worldPosition, view.viewProjectionMatrix, 640.0F, 480.0F);
        EXPECT_TRUE(screen.IsOk()) << screen.GetError().Message();
        const auto pixel = screen.Unwrap();
        return {
            .x = imageRect.min.x + pixel.x,
            .y = imageRect.min.y + pixel.y,
        };
    }
};

TEST(EditorViewportPicker, BvhMatchesTriangleReferenceForTransformedAndCoplanarMeshes) {
    PickerScene scene;
    const auto rotation = math::Quat::FromEuler(0.24F, -0.28F, 0.12F);
    const std::array placements{
        scene::Transform{
            .position = {0.2F, 0.04F, 0.6F}, .rotation = rotation, .scale = {1.4F, 0.8F, 0.45F}},
        scene::Transform{
            .position = {0.2F, 0.04F, 0.6F}, .rotation = rotation, .scale = {1.4F, 0.8F, 0.45F}},
        scene::Transform{.position = {-0.4F, 0, -0.9F}, .scale = {0.9F, 1.0F, 1.0F}},
    };
    const std::array<core::SceneEntityId, 3> ids{{{4, 3}, {4, 2}, {4, 1}}};
    std::array<math::float4x4, 3> transforms;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        scene.SpawnCube(placements[i], ids[i]);
        transforms[i] = math::float4x4::TRS(placements[i].position, placements[i].rotation,
                                            placements[i].scale);
    }
    scene.camera.yawRadians = 0.045F;
    scene.camera.pitchRadians = 0.015F;
    const auto referenceMesh = MakeUnitCubeMesh();
    const auto vertices = referenceMesh.GetVertices();
    const auto indices = referenceMesh.GetIndices();
    const auto transform = [](const math::float4x4& model, math::float3 p) {
        const auto d = model * math::float4{p.x, p.y, p.z, 1};
        return math::float3{d.x, d.y, d.z};
    };
    std::size_t hits = 0;
    for (const auto x : {181.0F, 268.0F, 301.0F, 331.0F, 357.0F, 420.0F}) {
        for (const auto y : {215.0F, 240.0F, 263.0F}) {
            const auto request = scene.MakeRequest({x, y});
            const auto ray =
                math::TryBuildPickingRay(x, y, request.inverseViewProjection, 640, 480).Unwrap();
            std::optional<ViewportPickHit> expected;
            for (std::size_t i = 0; i < ids.size(); ++i) {
                for (std::size_t j = 0; j < indices.size(); j += 3) {
                    const math::Triangle tri{
                        transform(transforms[i], vertices[indices[j]].position),
                        transform(transforms[i], vertices[indices[j + 1]].position),
                        transform(transforms[i], vertices[indices[j + 2]].position)};
                    float t, u, v;
                    if (!math::IntersectRayTriangle(ray, tri, t, u, v))
                        continue;
                    if (expected &&
                        (t > expected->worldDistance ||
                         (t == expected->worldDistance && ids[i].lo >= expected->entityId.lo)))
                        continue;
                    auto normal = math::Cross(tri.v1 - tri.v0, tri.v2 - tri.v0);
                    normal /= math::Length(normal);
                    expected = ViewportPickHit{
                        .entityId = ids[i],
                        .worldPosition = ray.origin + t * ray.direction,
                        .worldDistance = t,
                        .worldNormal = math::Dot(normal, ray.direction) > 0 ? -normal : normal};
                }
            }
            const auto picked =
                scene.picker.Pick(request, scene.sceneWorld, scene.assets, scene.resources);
            ASSERT_TRUE(picked.IsOk());
            EXPECT_EQ(picked.Unwrap().hit.has_value(), expected.has_value());
            if (!picked.Unwrap().hit || !expected)
                continue;
            ++hits;
            const auto& hit = *picked.Unwrap().hit;
            EXPECT_EQ(hit.entityId, expected->entityId);
            EXPECT_NEAR(hit.worldDistance, expected->worldDistance, 1e-4F);
            EXPECT_LT(math::Length(hit.worldPosition - expected->worldPosition), 1e-4F);
            ASSERT_TRUE(hit.worldNormal);
            EXPECT_LT(math::Length(*hit.worldNormal - *expected->worldNormal), 1e-4F);
        }
    }
    EXPECT_GT(hits, 2U);
}

TEST(EditorViewportPicker, UnloadAndSlotReuseNeverUseThePreviousMeshBounds) {
    PickerScene scene;
    scene.SpawnCube({});
    const auto pick = [&](dgui::Vec2 point) {
        return scene.picker.Pick(scene.MakeRequest(point), scene.sceneWorld, scene.assets,
                                 scene.resources);
    };
    ASSERT_TRUE(pick({320, 240}).Unwrap().hit);
    const auto initial = scene.resources.FindLoaded<MeshResource>("/meshes/cube").Unwrap();
    ASSERT_TRUE(scene.resources.Unload(initial).IsOk());
    scene.picker.PruneUnloadedMeshes(scene.resources);
    const auto empty = scene.resources.RegisterLoaded("/meshes/cube", MeshResource{}).Unwrap();
    EXPECT_EQ(initial.index, empty.index);
    EXPECT_NE(initial.generation, empty.generation);
    EXPECT_FALSE(pick({320, 240}).Unwrap().hit);
    ASSERT_TRUE(scene.resources.Unload(empty).IsOk());

    const auto cube = MakeUnitCubeMesh();
    std::vector<StaticMeshVertex> vertices(cube.GetVertices().begin(), cube.GetVertices().end());
    for (auto& vertex : vertices)
        vertex.position.x += 2.0F;
    std::vector<std::uint32_t> indices(cube.GetIndices().begin(), cube.GetIndices().end());
    ASSERT_TRUE(
        scene.resources
            .RegisterLoaded("/meshes/cube", MeshResource(std::move(vertices), std::move(indices)))
            .IsOk());
    EXPECT_FALSE(pick({320, 240}).Unwrap().hit);
    const auto hit = pick(scene.PointerForWorld({2, 0, 0.5F})).Unwrap().hit;
    ASSERT_TRUE(hit);
    EXPECT_NEAR(hit->worldPosition.x, 2.0F, 1e-4F);
}

TEST(EditorViewportIcons, ScreenSizeClipDepthAndDeterministicOverlap) {
    PickerScene scene;
    const auto spawn = [&](core::SceneEntityId id, math::float3 position) {
        const auto entity = scene.sceneWorld.CreateEntityWithId(id).Unwrap();
        EXPECT_TRUE(scene.world.AddComponent<scene::DirectionalLight>(entity).IsOk());
        scene::Transform pose;
        pose.position = position;
        EXPECT_TRUE(scene.sceneWorld.SetTransform(entity, pose).IsOk());
    };
    spawn({1, 1}, {0, 0, 0});
    spawn({1, 2}, {0, 0, 0});
    spawn({1, 3}, {0, 0, -1});
    spawn({1, 4}, {0, 0, 10});    // Behind camera.
    spawn({1, 5}, {0, 0, -2000}); // Beyond far plane.
    spawn({1, 6}, {1000, 0, 0});  // Outside image.
    scene.RebuildTransforms();
    const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> hidden{{1, 2}};
    const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> locked{{1, 1}};
    const auto view = scene.CameraView();
    auto icons = ProjectViewportEntityMarkers(scene.sceneWorld, view.viewProjectionMatrix,
                                              scene.imageRect, 1, nullptr, nullptr);
    ASSERT_EQ(icons.size(), 3U);
    EXPECT_EQ(icons.front().entityId, (core::SceneEntityId{1, 3}));
    EXPECT_FLOAT_EQ(icons.front().rect.Width(), 36);
    EXPECT_FLOAT_EQ(icons.front().hitRect.Width(), 40);
    const auto* hit = HitViewportEntityMarker(
        icons, {320, 240}, view.viewProjectionMatrix.TryInverse().Unwrap(), scene.imageRect);
    ASSERT_NE(hit, nullptr);
    EXPECT_EQ(hit->entityId, (core::SceneEntityId{1, 1}));
    icons = ProjectViewportEntityMarkers(scene.sceneWorld, view.viewProjectionMatrix,
                                         scene.imageRect, 2, &hidden, &locked);
    ASSERT_EQ(icons.size(), 2U);
    EXPECT_FLOAT_EQ(icons.front().rect.Width(), 72);
    EXPECT_FLOAT_EQ(icons.front().hitRect.Width(), 80);
    hit = HitViewportEntityMarker(icons, {320, 240},
                                  view.viewProjectionMatrix.TryInverse().Unwrap(), scene.imageRect);
    ASSERT_NE(hit, nullptr);
    EXPECT_EQ(hit->entityId, (core::SceneEntityId{1, 3}));
}

TEST(EditorViewportIcons, IconWinsOverOccludingMeshOnlyWhenShown) {
    PickerScene scene;
    const auto cube = scene.SpawnCube({});
    const auto light = scene.sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<scene::DirectionalLight>(light).IsOk());
    scene::Transform pose;
    pose.position = {0, 0, -2};
    ASSERT_TRUE(scene.sceneWorld.SetTransform(light, pose).IsOk());
    scene.RebuildTransforms();
    auto request = scene.MakeRequest({320, 240});
    request.iconsVisible = true;
    auto result = scene.picker.Pick(request, scene.sceneWorld, scene.assets, scene.resources);
    ASSERT_TRUE(result.IsOk());
    ASSERT_TRUE(result.Unwrap().hit.has_value());
    EXPECT_EQ(result.Unwrap().hit->entityId, *scene.sceneWorld.GetSceneId(light));
    request.iconsVisible = false;
    result = scene.picker.Pick(request, scene.sceneWorld, scene.assets, scene.resources);
    ASSERT_TRUE(result.IsOk());
    ASSERT_TRUE(result.Unwrap().hit.has_value());
    EXPECT_EQ(result.Unwrap().hit->entityId, *scene.sceneWorld.GetSceneId(cube));
}

TEST(EditorViewportIcons, OffCenterAnchorStaysOnItsWorldPickingRayDuringRotation) {
    PickerScene scene;
    scene.imageRect = {{80, 40}, {720, 520}};
    scene.camera.position = {0.6F, 1.6F, 6};
    const auto light = scene.sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<scene::DirectionalLight>(light).IsOk());
    scene::Transform pose;
    pose.position = {0.4F, 0.8F, -0.2F};
    for (const auto projection : {ViewportProjection::Perspective, ViewportProjection::Front}) {
        scene.camera.projection = projection;
        for (const auto [yaw, pitch] :
             {std::pair{-0.25F, -0.2F}, std::pair{0.15F, 0.25F}, std::pair{0.35F, -0.1F}}) {
            SCOPED_TRACE(::testing::Message() << "yaw=" << yaw << " pitch=" << pitch);
            scene.camera.yawRadians = yaw;
            scene.camera.pitchRadians = pitch;
            pose.rotation = math::Quat::FromAxisAngle({1, 0, 0}, yaw);
            ASSERT_TRUE(scene.sceneWorld.SetTransform(light, pose).IsOk());
            scene.RebuildTransforms();
            const auto view = scene.CameraView();
            const auto expected = scene.PointerForWorld(pose.position);
            for (const float scale : {1.0F, 2.0F}) {
                const auto icons =
                    ProjectViewportEntityMarkers(scene.sceneWorld, view.viewProjectionMatrix,
                                                 scene.imageRect, scale, nullptr, nullptr);
                ASSERT_EQ(icons.size(), 1U);
                const auto& rect = icons.front().rect;
                const dgui::Vec2 center{(rect.min.x + rect.max.x) * 0.5F,
                                        (rect.min.y + rect.max.y) * 0.5F};
                EXPECT_NEAR(center.x, expected.x, 1e-4F);
                EXPECT_NEAR(center.y, expected.y, 1e-4F);
                const auto inverse = view.viewProjectionMatrix.TryInverse().Unwrap();
                const auto ray = math::TryUnprojectScreenToWorldRay(
                                     center.x - scene.imageRect.min.x,
                                     center.y - scene.imageRect.min.y, inverse, 640, 480)
                                     .Unwrap();
                EXPECT_NEAR(math::Length(math::Cross(pose.position - ray.origin, ray.direction)), 0,
                            2e-4F);
                auto request = scene.MakeRequest(expected);
                request.iconsVisible = true;
                request.iconScale = scale;
                auto picked =
                    scene.picker.Pick(request, scene.sceneWorld, scene.assets, scene.resources);
                ASSERT_TRUE(picked.IsOk());
                ASSERT_TRUE(picked.Unwrap().hit);
                EXPECT_EQ(picked.Unwrap().hit->entityId, *scene.sceneWorld.GetSceneId(light));
            }
        }
    }
}

TEST(EditorViewportIcons, PerSlotVisibilitySurvivesLayoutAndPrimaryViewOverride) {
    ViewportController viewport;
    EXPECT_TRUE(viewport.IconsVisible(0));
    viewport.SetIconsVisible(0, false);
    ASSERT_TRUE(viewport.SetLayout(scene_viewport::LayoutMode::Four).IsOk());
    EXPECT_TRUE(viewport.IconsVisible(1));
    viewport.SetPrimaryOnly(true);
    viewport.SetPrimaryOnly(false);
    EXPECT_FALSE(viewport.IconsVisible(0));
    EXPECT_TRUE(viewport.IconsVisible(1));
    EXPECT_TRUE(viewport.PersistenceDirty()); // Layout changed; icon state alone is not persisted.
    viewport.AcknowledgePersistenceWrite();
    viewport.SetIconsVisible(1, false);
    EXPECT_FALSE(viewport.PersistenceDirty());
}

TEST(EditorViewportLmbOwner, ModalDisablesViewportPointer) {
    EXPECT_EQ(ResolveViewportLmbOwner({.interactionEnabled = false,
                                       .pickToolActive = true,
                                       .primaryPointerPressed = true,
                                       .pointerInImage = true}),
              ViewportLmbOwner::None);
}

TEST(EditorViewportLmbOwner, GizmoUsingBeatsPicking) {
    EXPECT_EQ(ResolveViewportLmbOwner({.gizmoUsing = true,
                                       .pickToolActive = true,
                                       .primaryPointerPressed = true,
                                       .pointerInImage = true}),
              ViewportLmbOwner::Gizmo);
}

TEST(EditorViewportLmbOwner, GizmoHoverBeatsPicking) {
    EXPECT_EQ(ResolveViewportLmbOwner({.gizmoHovered = true,
                                       .pickToolActive = true,
                                       .primaryPointerPressed = true,
                                       .pointerInImage = true}),
              ViewportLmbOwner::Gizmo);
}

TEST(EditorViewportLmbOwner, NavigationCaptureBlocksSceneClick) {
    EXPECT_EQ(ResolveViewportLmbOwner({.navigationCaptured = true,
                                       .pickToolActive = true,
                                       .primaryPointerPressed = true,
                                       .pointerInImage = true}),
              ViewportLmbOwner::Navigation);
}

TEST(EditorViewportLmbOwner, CreateToolClaimsClickWithoutPicking) {
    EXPECT_EQ(ResolveViewportLmbOwner({.createToolActive = true,
                                       .pickToolActive = false,
                                       .primaryPointerPressed = true,
                                       .pointerInImage = true}),
              ViewportLmbOwner::Create);
}

TEST(EditorViewportLmbOwner, SelectToolClickOwnsPicker) {
    EXPECT_EQ(ResolveViewportLmbOwner(
                  {.pickToolActive = true, .primaryPointerPressed = true, .pointerInImage = true}),
              ViewportLmbOwner::Picker);
}

TEST(EditorViewportLmbOwner, ChromeClickBeatsPicking) {
    EXPECT_EQ(ResolveViewportLmbOwner({.chromeClaimed = true,
                                       .pickToolActive = true,
                                       .primaryPointerPressed = true,
                                       .pointerInImage = true}),
              ViewportLmbOwner::Chrome);
}

TEST(EditorViewportLmbOwner, GizmoUsingBeatsChrome) {
    EXPECT_EQ(ResolveViewportLmbOwner({.gizmoUsing = true,
                                       .chromeClaimed = true,
                                       .pickToolActive = true,
                                       .primaryPointerPressed = true,
                                       .pointerInImage = true}),
              ViewportLmbOwner::Gizmo);
}

TEST(EditorViewportLmbOwner, ChromeClickBeatsGizmoHover) {
    EXPECT_EQ(ResolveViewportLmbOwner({.gizmoHovered = true,
                                       .chromeClaimed = true,
                                       .pickToolActive = true,
                                       .primaryPointerPressed = true,
                                       .pointerInImage = true}),
              ViewportLmbOwner::Chrome);
}

TEST(EditorViewportLmbOwner, UnavailablePreviewDoesNotPick) {
    EXPECT_EQ(ResolveViewportLmbOwner({.pickToolActive = true,
                                       .scenePreviewAvailable = false,
                                       .primaryPointerPressed = true,
                                       .pointerInImage = true}),
              ViewportLmbOwner::None);
}

TEST(EditorViewportPicker, HitsASingleBox) {
    PickerScene scene;
    const auto entity = scene.SpawnCube({});
    const auto id = scene.sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());

    auto picked = scene.picker.Pick(scene.MakeRequest(scene.PointerForWorld({})), scene.sceneWorld,
                                    scene.assets, scene.resources);
    ASSERT_TRUE(picked.IsOk()) << picked.GetError().Message();
    ASSERT_TRUE(picked.Unwrap().hit.has_value());
    EXPECT_EQ(picked.Unwrap().hit->entityId, *id);
    EXPECT_FALSE(picked.Unwrap().unresolvedMesh.has_value());
}

TEST(EditorViewportPicker, BlankClickIsAMiss) {
    PickerScene scene;
    scene.SpawnCube({});

    auto picked = scene.picker.Pick(scene.MakeRequest({.x = 4.0F, .y = 4.0F}), scene.sceneWorld,
                                    scene.assets, scene.resources);
    ASSERT_TRUE(picked.IsOk()) << picked.GetError().Message();
    EXPECT_FALSE(picked.Unwrap().hit.has_value());
    EXPECT_FALSE(picked.Unwrap().unresolvedMesh.has_value());
}

TEST(EditorViewportPicker, OrthographicProjectionAndPickingAgreeOnAllAxisViews) {
    const math::float3 point{2, 1, -3};
    for (const auto projection : {ViewportProjection::Top, ViewportProjection::Front,
                                  ViewportProjection::Left, ViewportProjection::Right}) {
        SCOPED_TRACE(static_cast<int>(projection));
        PickerScene scene;
        scene.camera.projection = projection;
        scene.camera.orthographicHeight = 12;
        scene.camera.position = projection == ViewportProjection::Top     ? math::float3{0, 20, 0}
                                : projection == ViewportProjection::Front ? math::float3{0, 0, 20}
                                : projection == ViewportProjection::Left  ? math::float3{-20, 0, 0}
                                                                          : math::float3{20, 0, 0};
        const auto entity = scene.SpawnCube({.position = point});
        const auto pointer = scene.PointerForWorld(point);
        if (projection == ViewportProjection::Left)
            EXPECT_LT(pointer.x, 320.0F);
        else if (projection == ViewportProjection::Right)
            EXPECT_GT(pointer.x, 320.0F);
        auto picked = scene.picker.Pick(scene.MakeRequest(pointer), scene.sceneWorld, scene.assets,
                                        scene.resources);
        ASSERT_TRUE(picked.IsOk()) << picked.GetError().Message();
        ASSERT_TRUE(picked.Unwrap().hit);
        EXPECT_EQ(picked.Unwrap().hit->entityId, *scene.sceneWorld.GetSceneId(entity));
        const auto surfacePixel = scene.PointerForWorld(picked.Unwrap().hit->worldPosition);
        EXPECT_NEAR(surfacePixel.x, pointer.x, 1e-3F);
        EXPECT_NEAR(surfacePixel.y, pointer.y, 1e-3F);
        EXPECT_FLOAT_EQ(scene.CameraView().projectionMatrix.m[2][3], 0);
    }
}

TEST(EditorViewportPicker, OrthographicObjectsOnBothSidesOfCameraPlaneAreVisibleAndPickable) {
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.singleThread = true}).IsOk());
    scene_renderer::CullingSystem culling(jobs);
    for (const auto projection : {ViewportProjection::Top, ViewportProjection::Front,
                                  ViewportProjection::Left, ViewportProjection::Right}) {
        SCOPED_TRACE(static_cast<int>(projection));
        PickerScene scene;
        scene.camera.projection = projection;
        scene.camera.position = {};
        const auto normal = projection == ViewportProjection::Top     ? math::float3{0, 1, 0}
                            : projection == ViewportProjection::Front ? math::float3{0, 0, 1}
                                                                      : math::float3{1, 0, 0};
        const auto lateral =
            projection == ViewportProjection::Left || projection == ViewportProjection::Right
                ? math::float3{0, 0, 2}
                : math::float3{2, 0, 0};
        const std::array points{normal * 8 + lateral, normal * -8 - lateral};
        std::array<scene_renderer::CullingCandidate, 2> candidates;
        for (std::size_t index = 0; index < points.size(); ++index) {
            const auto point = points[index];
            candidates[index] = {.entity = scene.SpawnCube({.position = point}),
                                 .worldBounds = {.min = point - math::float3{0.5F, 0.5F, 0.5F},
                                                 .max = point + math::float3{0.5F, 0.5F, 0.5F}}};
        }
        const auto view = scene.CameraView();
        auto visible = culling.Run({.hasActiveCamera = view.hasActiveCamera,
                                    .viewMatrix = view.viewMatrix,
                                    .projectionMatrix = view.projectionMatrix,
                                    .viewProjectionMatrix = view.viewProjectionMatrix,
                                    .cameraPosition = view.cameraPosition},
                                   candidates);
        ASSERT_TRUE(visible.IsOk()) << visible.GetError().Message();
        for (std::size_t index = 0; index < points.size(); ++index) {
            EXPECT_TRUE(visible.Unwrap().IsClassifiedVisible(candidates[index].entity));
            const auto pointer = scene.PointerForWorld(points[index]);
            auto picked = scene.picker.Pick(scene.MakeRequest(pointer), scene.sceneWorld,
                                            scene.assets, scene.resources);
            ASSERT_TRUE(picked.IsOk()) << picked.GetError().Message();
            ASSERT_TRUE(picked.Unwrap().hit);
            EXPECT_EQ(picked.Unwrap().hit->entityId,
                      *scene.sceneWorld.GetSceneId(candidates[index].entity));
            const auto pixel = scene.PointerForWorld(picked.Unwrap().hit->worldPosition);
            EXPECT_NEAR(pixel.x, pointer.x, 1e-3F);
            EXPECT_NEAR(pixel.y, pointer.y, 1e-3F);
        }
    }
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(EditorViewportPicker, NearerBoxWinsFrontToBack) {
    PickerScene scene;
    scene::Transform farTransform{};
    farTransform.position = {0.0F, 0.0F, -3.0F};
    const auto farEntity = scene.SpawnCube(farTransform);
    const auto nearEntity = scene.SpawnCube({});
    const auto nearId = scene.sceneWorld.GetSceneId(nearEntity);
    const auto farId = scene.sceneWorld.GetSceneId(farEntity);
    ASSERT_TRUE(nearId.has_value());
    ASSERT_TRUE(farId.has_value());

    auto picked = scene.picker.Pick(scene.MakeRequest(scene.PointerForWorld({})), scene.sceneWorld,
                                    scene.assets, scene.resources);
    ASSERT_TRUE(picked.IsOk()) << picked.GetError().Message();
    ASSERT_TRUE(picked.Unwrap().hit.has_value());
    EXPECT_EQ(picked.Unwrap().hit->entityId, *nearId);
}

TEST(EditorViewportPicker, HitsRotatedNonUniformScale) {
    PickerScene scene;
    scene::Transform transform{};
    transform.rotation = math::Quat::FromEuler(0.0F, math::DegreesToRadians(45.0F), 0.0F);
    transform.scale = {2.0F, 0.25F, 1.0F};
    const auto entity = scene.SpawnCube(transform);
    const auto id = scene.sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());

    auto picked = scene.picker.Pick(scene.MakeRequest(scene.PointerForWorld({})), scene.sceneWorld,
                                    scene.assets, scene.resources);
    ASSERT_TRUE(picked.IsOk()) << picked.GetError().Message();
    ASSERT_TRUE(picked.Unwrap().hit.has_value());
    EXPECT_EQ(picked.Unwrap().hit->entityId, *id);
}

TEST(EditorViewportPicker, InvisibleMeshIsNotAHit) {
    PickerScene scene;
    const auto entity = scene.SpawnCube({});
    auto* renderer = scene.world.TryGetComponent<scene::MeshRenderer>(entity);
    ASSERT_NE(renderer, nullptr);
    renderer->visible = false;

    auto picked = scene.picker.Pick(scene.MakeRequest(scene.PointerForWorld({})), scene.sceneWorld,
                                    scene.assets, scene.resources);
    ASSERT_TRUE(picked.IsOk()) << picked.GetError().Message();
    EXPECT_FALSE(picked.Unwrap().hit.has_value());
}

TEST(EditorViewportPicker, UnloadedMeshIsSkippedWithoutError) {
    PickerScene scene;
    const core::AssetId missing{9, 0};
    auto registered =
        scene.assets.RegisterAsset(missing, "/meshes/missing", Traits<MeshResource>::GetTypeHash());
    ASSERT_TRUE(registered.IsOk()) << registered.GetError().Message();
    const auto entity = scene.SpawnCube({});
    auto* renderer = scene.world.TryGetComponent<scene::MeshRenderer>(entity);
    ASSERT_NE(renderer, nullptr);
    renderer->meshRef.assetId = missing;
    renderer->meshRef.InvalidateCache();

    auto picked = scene.picker.Pick(scene.MakeRequest(scene.PointerForWorld({})), scene.sceneWorld,
                                    scene.assets, scene.resources);
    ASSERT_TRUE(picked.IsOk()) << picked.GetError().Message();
    EXPECT_FALSE(picked.Unwrap().hit.has_value());
    EXPECT_FALSE(picked.Unwrap().unresolvedMesh.has_value());
}

TEST(EditorViewportPicker, TypeMismatchedMeshReportsOneError) {
    PickerScene scene;
    ASSERT_TRUE(scene.assets.Unregister(scene.cubeAsset).IsOk());
    auto registered = scene.assets.RegisterAsset(scene.cubeAsset, "/meshes/cube",
                                                 Traits<resource::MaterialResource>::GetTypeHash());
    ASSERT_TRUE(registered.IsOk()) << registered.GetError().Message();
    scene.SpawnCube({});

    auto picked = scene.picker.Pick(scene.MakeRequest(scene.PointerForWorld({})), scene.sceneWorld,
                                    scene.assets, scene.resources);
    ASSERT_TRUE(picked.IsOk()) << picked.GetError().Message();
    EXPECT_FALSE(picked.Unwrap().hit.has_value());
    ASSERT_TRUE(picked.Unwrap().unresolvedMesh.has_value());
    EXPECT_EQ(picked.Unwrap().unresolvedMesh->Code(), ErrorCode::ResourceTypeMismatch);
}

TEST(EditorViewportPicker, PickCachesResolvedMeshHandle) {
    PickerScene scene;
    const auto entity = scene.SpawnCube({});
    auto* renderer = scene.world.TryGetComponent<scene::MeshRenderer>(entity);
    ASSERT_NE(renderer, nullptr);
    EXPECT_TRUE(renderer->meshRef.GetCachedHandle().IsNull());

    auto picked = scene.picker.Pick(scene.MakeRequest(scene.PointerForWorld({})), scene.sceneWorld,
                                    scene.assets, scene.resources);
    ASSERT_TRUE(picked.IsOk()) << picked.GetError().Message();
    EXPECT_TRUE(picked.Unwrap().hit.has_value());
    EXPECT_FALSE(renderer->meshRef.GetCachedHandle().IsNull());
}

TEST(EditorViewportPicker, RespectsImageRectOffset) {
    PickerScene scene;
    scene.imageRect = {.min = {.x = 80.0F, .y = 40.0F}, .max = {.x = 720.0F, .y = 520.0F}};
    const auto entity = scene.SpawnCube({});
    const auto id = scene.sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());

    auto picked = scene.picker.Pick(scene.MakeRequest(scene.PointerForWorld({})), scene.sceneWorld,
                                    scene.assets, scene.resources);
    ASSERT_TRUE(picked.IsOk()) << picked.GetError().Message();
    ASSERT_TRUE(picked.Unwrap().hit.has_value());
    EXPECT_EQ(picked.Unwrap().hit->entityId, *id);
}

TEST(EditorViewportPicker, TieBreakUsesStableSceneEntityId) {
    PickerScene scene;
    const core::SceneEntityId higher{0, 2};
    const core::SceneEntityId lower{0, 1};
    scene.SpawnCube({}, higher);
    scene.SpawnCube({}, lower);

    auto picked = scene.picker.Pick(scene.MakeRequest(scene.PointerForWorld({})), scene.sceneWorld,
                                    scene.assets, scene.resources);
    ASSERT_TRUE(picked.IsOk()) << picked.GetError().Message();
    ASSERT_TRUE(picked.Unwrap().hit.has_value());
    EXPECT_EQ(picked.Unwrap().hit->entityId, lower);
}

TEST(EditorViewportPicker, NearerMeshWinsWhenDistanceDiffIsBelowEpsilon) {
    PickerScene scene;
    const core::SceneEntityId fartherId{0, 1};
    const core::SceneEntityId nearerId{0, 2};
    scene::Transform farther{};
    farther.position = {0.0F, 0.0F, 0.0F};
    scene::Transform nearer{};
    nearer.position = {0.0F, 0.0F, 5.0e-7F};
    scene.SpawnCube(farther, fartherId);
    scene.SpawnCube(nearer, nearerId);

    auto picked = scene.picker.Pick(scene.MakeRequest(scene.PointerForWorld({})), scene.sceneWorld,
                                    scene.assets, scene.resources);
    ASSERT_TRUE(picked.IsOk()) << picked.GetError().Message();
    ASSERT_TRUE(picked.Unwrap().hit.has_value());
    EXPECT_EQ(picked.Unwrap().hit->entityId, nearerId);
    EXPECT_LT(picked.Unwrap().hit->worldDistance, 4.0F);
}

TEST(EditorViewportPicker, BehindCameraMeshIsNotAHit) {
    PickerScene scene;
    scene::Transform behind{};
    behind.position = {0.0F, 0.0F, 8.0F};
    scene.SpawnCube(behind);

    auto picked = scene.picker.Pick(scene.MakeRequest(scene.PointerForWorld({})), scene.sceneWorld,
                                    scene.assets, scene.resources);
    ASSERT_TRUE(picked.IsOk()) << picked.GetError().Message();
    EXPECT_FALSE(picked.Unwrap().hit.has_value());
}

class EditorViewportPointerSelectionTest : public ::testing::Test {
  protected:
    void SetUp() override {
        auto engineResources =
            app::InitializeEngineResources(assets_, vfs_, DUCT_ENGINE_RESOURCE_DIR);
        ASSERT_TRUE(engineResources.IsOk()) << engineResources.GetError().Message();
        engine_.assetRegistry = &assets_;
        engine_.resourceRegistry = &resources_;
        engine_.world = &world_;
        engine_.sceneWorld = &sceneWorld_;
        auto initialized = session_.Initialize(engine_);
        ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
        auto camera = session_.Viewport().ActiveCamera();
        camera.position = {0.0F, 0.0F, 4.0F};
        ASSERT_TRUE(session_.Viewport().SetCamera(0, camera).IsOk());
        auto begun = session_.BeginFrame(engine_);
        ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
        auto loaded = resources_.RegisterLoaded<MeshResource>("/meshes/cube", MakeUnitCubeMesh());
        ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
        auto registered =
            assets_.RegisterAsset(cubeAsset_, "/meshes/cube", Traits<MeshResource>::GetTypeHash());
        ASSERT_TRUE(registered.IsOk()) << registered.GetError().Message();
    }

    void TearDown() override {
        if (session_.IsFrameActive()) {
            EXPECT_TRUE(session_.EndFrame().IsOk());
        }
        session_.Shutdown();
    }

    auto SpawnCube(const scene::Transform& transform = {}) -> ecs::EntityHandle {
        auto entity = sceneWorld_.CreateEntity();
        EXPECT_TRUE(entity.IsOk()) << entity.GetError().Message();
        const auto handle = entity.Unwrap();
        EXPECT_TRUE(sceneWorld_.SetTransform(handle, transform).IsOk());
        auto renderer = world_.AddComponent<scene::MeshRenderer>(handle);
        EXPECT_TRUE(renderer.IsOk()) << renderer.GetError().Message();
        renderer.Unwrap().get().visible = true;
        renderer.Unwrap().get().meshRef.assetId = cubeAsset_;
        scene::ComputeWorldTransforms compute(world_);
        compute.OnUpdate();
        return handle;
    }

    [[nodiscard]] auto PointerForWorld(const dgui::Rect& imageRect, float dpiScale,
                                       math::float3 worldPosition) const -> dgui::Vec2 {
        auto renderSizeResult =
            ViewportController::MakeRenderSize(imageRect.Width(), imageRect.Height(), dpiScale);
        EXPECT_TRUE(renderSizeResult.IsOk()) << renderSizeResult.GetError().Message();
        const auto renderSize = renderSizeResult.Unwrap();
        auto viewResult = BuildSceneCameraView(session_.Viewport().ActiveCamera(), renderSize.width,
                                               renderSize.height);
        EXPECT_TRUE(viewResult.IsOk()) << viewResult.GetError().Message();
        const auto view = viewResult.Unwrap();
        auto screenResult = math::TryProjectWorldToScreen(worldPosition, view.viewProjectionMatrix,
                                                          static_cast<float>(renderSize.width),
                                                          static_cast<float>(renderSize.height));
        EXPECT_TRUE(screenResult.IsOk()) << screenResult.GetError().Message();
        const auto screen = screenResult.Unwrap();
        const float scaleX = static_cast<float>(renderSize.width) / imageRect.Width();
        const float scaleY = static_cast<float>(renderSize.height) / imageRect.Height();
        return {
            .x = imageRect.min.x + screen.x / scaleX,
            .y = imageRect.min.y + screen.y / scaleY,
        };
    }

    io::VFS vfs_{};
    resource::Registry resources_{vfs_};
    resource::AssetRegistry assets_{};
    ecs::World world_{};
    scene::World sceneWorld_{world_};
    app::EngineContext engine_{};
    DomainSession session_{};
    core::AssetId cubeAsset_{1, 0};
    dgui::Rect imageRect_{.min = {}, .max = {.x = 640.0F, .y = 480.0F}};
};

class EditorViewportFrameTest : public EditorViewportPointerSelectionTest {
  protected:
    void SetUp() override {
        EditorViewportPointerSelectionTest::SetUp();
        ASSERT_FALSE(HasFatalFailure());
        ASSERT_TRUE(session_.Viewport().RenderSize(0, 640, 480).IsOk());
    }

    auto SpawnPoint(math::float3 position) -> ecs::EntityHandle {
        auto created = sceneWorld_.CreateEntity();
        EXPECT_TRUE(created.IsOk()) << created.GetError().Message();
        const auto entity = created.Unwrap();
        EXPECT_TRUE(sceneWorld_.SetTransform(entity, {.position = position}).IsOk());
        return entity;
    }

    auto ExecuteFrame(std::string_view command) -> Result<void> {
        editor_framework::Services services{.editContext = &session_.EditContext()};
        return session_.CommandRouter().ExecuteByName(command, services);
    }

    void ExpectBoundsInView(const math::AABB& bounds) {
        const auto view = session_.Viewport().BuildActiveCameraView();
        ASSERT_TRUE(view.IsOk()) << FormatError(view.GetError());
        for (unsigned corner = 0; corner < 8; ++corner) {
            SCOPED_TRACE(corner);
            const math::float4 point{corner & 1 ? bounds.max.x : bounds.min.x,
                                     corner & 2 ? bounds.max.y : bounds.min.y,
                                     corner & 4 ? bounds.max.z : bounds.min.z, 1};
            const auto clip = view.Unwrap().viewProjectionMatrix * point;
            ASSERT_GT(clip.w, 0);
            EXPECT_GE(clip.x, -clip.w);
            EXPECT_LE(clip.x, clip.w);
            EXPECT_GE(clip.y, -clip.w);
            EXPECT_LE(clip.y, clip.w);
            EXPECT_GE(clip.z, 0);
            EXPECT_LE(clip.z, clip.w);
        }
    }
};

TEST_F(EditorViewportPointerSelectionTest, ClickInSecondCellUsesItsCameraWithoutOwningActivation) {
    auto& viewport = session_.Viewport();
    ASSERT_TRUE(viewport.SetLayout(scene_viewport::LayoutMode::TwoColumns).IsOk());
    const auto first = SpawnCube();
    const auto second = SpawnCube({.position = {8, 0, 0}});
    auto secondCamera = viewport.Camera(1);
    secondCamera.projection = ViewportProjection::Front;
    secondCamera.position = {8, 0, 4};
    ASSERT_TRUE(viewport.SetCamera(1, secondCamera).IsOk());
    const dgui::Rect right{.min = {640, 0}, .max = {1280, 480}};
    const auto firstCamera = viewport.Camera(0);
    auto click = session_.ApplyViewportPointerSelection(
        {.imageRect = right,
         .input = {.primaryPointerPressed = true, .pointerPosition = {960, 240}},
         .pointerOwned = true,
         .slot = 1});
    ASSERT_TRUE(click.IsOk()) << click.GetError().Message();
    EXPECT_EQ(viewport.State().activeSlot, 0U);
    EXPECT_EQ(session_.EditContext().selection.primary, second);
    EXPECT_NE(session_.EditContext().selection.primary, first);
    EXPECT_EQ(viewport.Camera(0).position, firstCamera.position);
    // A context click in an empty area intersects Front's XY construction plane.
    auto context = session_.ApplyViewportContextSelection(
        {.imageRect = right, .input = {.pointerPosition = {1120, 120}}, .slot = 1});
    ASSERT_TRUE(context.IsOk()) << context.GetError().Message();
    ASSERT_TRUE(context.Unwrap().pastePosition);
    EXPECT_NEAR(context.Unwrap().pastePosition->z, 0, 1e-5F);
}

TEST_F(EditorViewportFrameTest, LightIconUsesSelectionModifiersContextAndShowStateAtHighDpi) {
    const auto first = SpawnPoint({-0.5F, 0, 0});
    const auto second = SpawnPoint({0.5F, 0, 0});
    ASSERT_TRUE(world_.AddComponent<scene::DirectionalLight>(first).IsOk());
    ASSERT_TRUE(world_.AddComponent<scene::DirectionalLight>(second).IsOk());
    scene::ComputeWorldTransforms compute(world_);
    compute.OnUpdate();
    ViewportPointerSelectionRequest click{.imageRect = {{80, 40}, {720, 520}},
                                          .dpiScale = 2,
                                          .iconScale = 1.5F,
                                          .input = {.primaryPointerPressed = true},
                                          .pointerOwned = true};
    click.input.pointerPosition = PointerForWorld(click.imageRect, 2, {-0.5F, 0, 0});
    ASSERT_TRUE(session_.ApplyViewportPointerSelection(click).IsOk());
    EXPECT_EQ(session_.EditContext().selection.primary, first);
    click.input.pointerPosition = PointerForWorld(click.imageRect, 2, {0.5F, 0, 0});
    click.input.shiftDown = true;
    ASSERT_TRUE(session_.ApplyViewportPointerSelection(click).IsOk());
    EXPECT_EQ(session_.EditContext().selection.selected.size(), 2U);
    click.input.shiftDown = false;
    click.input.ctrlDown = true;
    ASSERT_TRUE(session_.ApplyViewportPointerSelection(click).IsOk());
    EXPECT_EQ(session_.EditContext().selection.selected, (std::vector{first}));
    click.input.ctrlDown = false;
    auto context = session_.ApplyViewportContextSelection(click);
    ASSERT_TRUE(context.IsOk());
    ASSERT_TRUE(context.Unwrap().pastePosition);
    EXPECT_NEAR(context.Unwrap().pastePosition->x, 0.5F, 1e-5F);
    EXPECT_EQ(session_.EditContext().selection.primary, second);
    ASSERT_TRUE(ExecuteFrame("duct.command.view.show.icons").IsOk());
    ASSERT_FALSE(session_.Viewport().IconsVisible(0));
    ASSERT_TRUE(session_.ApplyViewportPointerSelection(click).IsOk());
    EXPECT_FALSE(session_.EditContext().selection.HasSelection());
}

TEST_F(EditorViewportFrameTest, HideRemovesSelectionAndExcludesViewportPickUntilUnhidden) {
    const auto entity = SpawnCube();
    const auto id = *sceneWorld_.GetSceneId(entity);
    ASSERT_TRUE(session_.SceneEdit().RequestSelection({.targets = {id}}).IsOk());
    ASSERT_TRUE(ExecuteFrame("duct.command.object.hide").IsOk());
    EXPECT_FALSE(session_.EditContext().selection.HasSelection());
    EXPECT_TRUE(session_.SceneEdit().HiddenSceneIds().contains(id));
    EXPECT_FALSE(session_.EditContext().commandStack.CanUndo());
    EXPECT_TRUE(world_.GetComponent<scene::MeshRenderer>(entity).Unwrap().get().visible);
    const ViewportPointerSelectionRequest click{
        .imageRect = imageRect_,
        .input = {.primaryPointerPressed = true,
                  .pointerPosition = PointerForWorld(imageRect_, 1.0F, {})},
        .pointerOwned = true,
    };
    ASSERT_TRUE(session_.ApplyViewportPointerSelection(click).IsOk());
    EXPECT_FALSE(session_.EditContext().selection.HasSelection());

    ASSERT_TRUE(ExecuteFrame("duct.command.object.unhide_all").IsOk());
    EXPECT_TRUE(session_.SceneEdit().HiddenSceneIds().empty());
    ASSERT_TRUE(session_.ApplyViewportPointerSelection(click).IsOk());
    ASSERT_TRUE(session_.EditContext().selection.primary.has_value());
    EXPECT_EQ(*session_.EditContext().selection.primary, entity);
}

TEST_F(EditorViewportFrameTest, LockedEntityIsExcludedFromViewportPickUntilUnlocked) {
    const auto entity = SpawnCube();
    const auto id = *sceneWorld_.GetSceneId(entity);
    ASSERT_TRUE(session_.SceneEdit().RequestSelection({.targets = {id}}).IsOk());
    ASSERT_TRUE(ExecuteFrame("duct.command.object.lock").IsOk());
    EXPECT_TRUE(session_.SceneEdit().LockedSceneIds().contains(id));
    ASSERT_TRUE(session_.SceneEdit().DeselectAll().IsOk());
    const ViewportPointerSelectionRequest click{
        .imageRect = imageRect_,
        .input = {.primaryPointerPressed = true,
                  .pointerPosition = PointerForWorld(imageRect_, 1.0F, {})},
        .pointerOwned = true,
    };
    ASSERT_TRUE(session_.ApplyViewportPointerSelection(click).IsOk());
    EXPECT_FALSE(session_.EditContext().selection.HasSelection());
    ASSERT_TRUE(session_.SceneEdit()
                    .RequestSelection({.source = SelectionSource::Hierarchy, .targets = {id}})
                    .IsOk());
    ASSERT_TRUE(ExecuteFrame("duct.command.object.lock").IsOk());
    EXPECT_TRUE(session_.SceneEdit().LockedSceneIds().empty());
    EXPECT_FALSE(session_.EditContext().commandStack.CanUndo());
}

TEST_F(EditorViewportFrameTest, IsolateKeepsSelectedRootAndItsSubtree) {
    const auto parent = SpawnPoint({});
    const auto child = SpawnPoint({1.0F, 0.0F, 0.0F});
    const auto other = SpawnPoint({10.0F, 0.0F, 0.0F});
    ASSERT_TRUE(sceneWorld_.SetParent(child, parent).IsOk());
    const auto parentId = *sceneWorld_.GetSceneId(parent);
    const auto childId = *sceneWorld_.GetSceneId(child);
    const auto otherId = *sceneWorld_.GetSceneId(other);
    ASSERT_TRUE(session_.SceneEdit().RequestSelection({.targets = {parentId}}).IsOk());

    ASSERT_TRUE(ExecuteFrame("duct.command.object.isolate").IsOk());

    ASSERT_EQ(session_.SceneEdit().HiddenSceneIds().size(), 1U);
    EXPECT_TRUE(session_.SceneEdit().HiddenSceneIds().contains(otherId));
    EXPECT_FALSE(session_.SceneEdit().HiddenSceneIds().contains(parentId));
    EXPECT_FALSE(session_.SceneEdit().HiddenSceneIds().contains(childId));
    EXPECT_FALSE(session_.EditContext().commandStack.CanUndo());
}

TEST_F(EditorViewportFrameTest, HideSelectedParentDoesNotHideItsChild) {
    const auto parent = SpawnPoint({});
    const auto child = SpawnPoint({});
    ASSERT_TRUE(sceneWorld_.SetParent(child, parent).IsOk());
    const auto parentId = *sceneWorld_.GetSceneId(parent);
    const auto childId = *sceneWorld_.GetSceneId(child);
    ASSERT_TRUE(session_.SceneEdit().RequestSelection({.targets = {parentId}}).IsOk());
    ASSERT_TRUE(ExecuteFrame("duct.command.object.hide").IsOk());
    ASSERT_EQ(session_.SceneEdit().HiddenSceneIds().size(), 1U);
    EXPECT_TRUE(session_.SceneEdit().HiddenSceneIds().contains(parentId));
    EXPECT_FALSE(session_.SceneEdit().HiddenSceneIds().contains(childId));
}

TEST_F(EditorViewportFrameTest, SelectAllAndInvertSkipHiddenEntitiesEvenWhenPrimaryIsHidden) {
    const auto hidden = SpawnPoint({});
    const auto visible = SpawnPoint({1.0F, 0.0F, 0.0F});
    const auto hiddenId = *sceneWorld_.GetSceneId(hidden);
    ASSERT_TRUE(session_.SceneEdit().RequestSelection({.targets = {hiddenId}}).IsOk());
    ASSERT_TRUE(ExecuteFrame("duct.command.object.hide").IsOk());
    ASSERT_TRUE(session_.SceneEdit()
                    .RequestSelection({.source = SelectionSource::Hierarchy, .targets = {hiddenId}})
                    .IsOk());

    ASSERT_TRUE(ExecuteFrame("duct.command.edit.select_all").IsOk());
    ASSERT_EQ(session_.EditContext().selection.selected.size(), 1U);
    EXPECT_EQ(session_.EditContext().selection.selected.front(), visible);
    ASSERT_TRUE(ExecuteFrame("duct.command.edit.invert_selection").IsOk());
    EXPECT_TRUE(session_.EditContext().selection.selected.empty());
}

TEST_F(EditorViewportFrameTest, LockMixedSelectionLocksAllAndSecondInvocationUnlocksAll) {
    const auto first = SpawnPoint({});
    const auto second = SpawnPoint({});
    const auto firstId = *sceneWorld_.GetSceneId(first);
    const auto secondId = *sceneWorld_.GetSceneId(second);
    ASSERT_TRUE(session_.SceneEdit().RequestSelection({.targets = {firstId}}).IsOk());
    ASSERT_TRUE(ExecuteFrame("duct.command.object.lock").IsOk());
    ASSERT_TRUE(session_.SceneEdit().RequestSelection({.targets = {firstId, secondId}}).IsOk());
    ASSERT_TRUE(ExecuteFrame("duct.command.object.lock").IsOk());
    EXPECT_EQ(session_.SceneEdit().LockedSceneIds().size(), 2U);
    EXPECT_TRUE(session_.SceneEdit().LockedSceneIds().contains(firstId));
    EXPECT_TRUE(session_.SceneEdit().LockedSceneIds().contains(secondId));
    ASSERT_TRUE(ExecuteFrame("duct.command.object.lock").IsOk());
    EXPECT_TRUE(session_.SceneEdit().LockedSceneIds().empty());
}

TEST_F(EditorViewportFrameTest, DeleteRejectsLockedEntityAndUndoRestoresHiddenEntity) {
    const auto entity = SpawnPoint({});
    const auto id = *sceneWorld_.GetSceneId(entity);
    ASSERT_TRUE(session_.SceneEdit().RequestSelection({.targets = {id}}).IsOk());
    ASSERT_TRUE(ExecuteFrame("duct.command.object.lock").IsOk());
    ASSERT_TRUE(ExecuteFrame("duct.command.object.hide").IsOk());
    ASSERT_TRUE(session_.SceneEdit()
                    .RequestSelection({.source = SelectionSource::Hierarchy, .targets = {id}})
                    .IsOk());
    ASSERT_TRUE(ExecuteFrame("duct.command.edit.delete").IsOk());
    ASSERT_TRUE(sceneWorld_.FindBySceneId(id).has_value());
    EXPECT_TRUE(session_.SceneEdit().LockedSceneIds().contains(id));
    EXPECT_FALSE(session_.EditContext().commandStack.CanUndo());
    ASSERT_TRUE(ExecuteFrame("duct.command.object.lock").IsOk());
    ASSERT_TRUE(ExecuteFrame("duct.command.edit.delete").IsOk());
    ASSERT_FALSE(sceneWorld_.FindBySceneId(id).has_value());
    ASSERT_TRUE(ExecuteFrame("duct.command.edit.undo").IsOk());
    EXPECT_TRUE(sceneWorld_.FindBySceneId(id).has_value());
    EXPECT_TRUE(session_.SceneEdit().EffectiveHiddenSceneIds().contains(id));
    EXPECT_FALSE(session_.SceneEdit().EffectiveLockedSceneIds().contains(id));
}

class SessionVisibilityAvailabilityTest
    : public EditorViewportFrameTest,
      public ::testing::WithParamInterface<std::pair<std::string_view, std::string_view>> {};

TEST_P(SessionVisibilityAvailabilityTest, EmptySessionReportsTheContractReason) {
    const auto command = session_.Commands().Find(GetParam().first);
    ASSERT_TRUE(command.IsOk());
    const auto availability = session_.Commands().CanExecute(command.Unwrap(), {});
    ASSERT_TRUE(availability.IsOk());
    EXPECT_FALSE(availability.Unwrap().executable);
    EXPECT_EQ(availability.Unwrap().reason, GetParam().second);
}

INSTANTIATE_TEST_SUITE_P(
    ObjectMenu, SessionVisibilityAvailabilityTest,
    ::testing::Values(std::pair<std::string_view, std::string_view>{"duct.command.object.hide",
                                                                    "Select an object"},
                      std::pair<std::string_view, std::string_view>{"duct.command.object.isolate",
                                                                    "Select an object"},
                      std::pair<std::string_view, std::string_view>{"duct.command.object.lock",
                                                                    "Select an object"},
                      std::pair<std::string_view, std::string_view>{
                          "duct.command.object.unhide_all", "Nothing hidden"}));

TEST_F(EditorViewportFrameTest, FrameSelectedBoxPreservesOrientationAndCentersInFront) {
    const auto entity = SpawnCube({.position = {4.0F, 0.0F, 0.0F}});
    ASSERT_TRUE(session_.SceneEdit()
                    .RequestSelection({.targets = {*sceneWorld_.GetSceneId(entity)}})
                    .IsOk());

    const auto framed = ExecuteFrame("duct.command.view.frame_selected");

    ASSERT_TRUE(framed.IsOk()) << framed.GetError().Message();
    const auto& camera = session_.Viewport().ActiveCamera();
    EXPECT_FLOAT_EQ(camera.yawRadians, 0.0F);
    EXPECT_FLOAT_EQ(camera.pitchRadians, 0.0F);
    EXPECT_NEAR(camera.position.x, 4.0F, 1e-5F);
    EXPECT_NEAR(camera.position.y, 0.0F, 1e-5F);
    // 90-degree horizontal FOV at 4:3 gives sin(vertical FOV / 2) = 3/5.
    EXPECT_NEAR(camera.position.z, 5.0F / 3.0F, 1e-5F);
    EXPECT_NEAR(camera.focusDistance, 5.0F / 3.0F, 1e-5F);
}

TEST_F(EditorViewportFrameTest, ReflectionProbeCreationFramesWorldBoxButRedoDoesNotMoveCamera) {
    ASSERT_TRUE(ExecuteFrame("duct.command.create.environment.reflection_probe").IsOk());
    ASSERT_TRUE(session_.EditContext().selection.primary.has_value());
    const auto entity = *session_.EditContext().selection.primary;
    ASSERT_NE(world_.TryGetComponent<scene::ReflectionProbe>(entity), nullptr);
    const auto id = *sceneWorld_.GetSceneId(entity);
    const auto createdCamera = session_.Viewport().ActiveCamera();
    // A 10 m cube has radius sqrt(75); framing uses the box, not the marker/capture offset.
    EXPECT_NEAR(createdCamera.focusDistance, std::sqrt(75.0F) / 0.6F, 1e-4F);
    auto camera = createdCamera;
    camera.position = {20, 30, 40};
    ASSERT_TRUE(session_.Viewport().SetCamera(0, camera).IsOk());
    ASSERT_TRUE(ExecuteFrame("duct.command.edit.undo").IsOk());
    EXPECT_FALSE(sceneWorld_.FindBySceneId(id).has_value());
    ASSERT_TRUE(ExecuteFrame("duct.command.edit.redo").IsOk());
    EXPECT_TRUE(sceneWorld_.FindBySceneId(id).has_value());
    EXPECT_EQ(session_.Viewport().ActiveCamera().position, camera.position);
}

TEST_F(EditorViewportFrameTest, IrradianceCreationFramesEightCornersWithoutReframingUndoRedo) {
    for (const auto projection : {ViewportProjection::Perspective, ViewportProjection::Front}) {
        SCOPED_TRACE(static_cast<int>(projection));
        auto camera = session_.Viewport().ActiveCamera();
        camera.projection = projection;
        camera.yawRadians = .4F;
        camera.pitchRadians = -.2F;
        ASSERT_TRUE(session_.Viewport().SetCamera(0, camera).IsOk());
        ASSERT_TRUE(ExecuteFrame("duct.command.create.environment.irradiance_volume").IsOk());
        ExpectBoundsInView({{-5, -2, -5}, {5, 2, 5}});
        camera = session_.Viewport().ActiveCamera();
        camera.position = {20, 30, 40};
        ASSERT_TRUE(session_.Viewport().SetCamera(0, camera).IsOk());
        ASSERT_TRUE(ExecuteFrame("duct.command.edit.undo").IsOk());
        EXPECT_EQ(session_.Viewport().ActiveCamera().position, camera.position);
        EXPECT_FLOAT_EQ(session_.Viewport().ActiveCamera().orthographicHeight,
                        camera.orthographicHeight);
        ASSERT_TRUE(ExecuteFrame("duct.command.edit.redo").IsOk());
        EXPECT_EQ(session_.Viewport().ActiveCamera().position, camera.position);
        EXPECT_FLOAT_EQ(session_.Viewport().ActiveCamera().focusDistance, camera.focusDistance);
        ASSERT_TRUE(ExecuteFrame("duct.command.edit.undo").IsOk());
    }
}

TEST_F(EditorViewportFrameTest, IrradianceFramingUsesTranslatedParentScaledBoxForSelectedAndAll) {
    const auto parent = SpawnPoint({12, -3, 9});
    ASSERT_TRUE(
        sceneWorld_.SetTransform(parent, {.position = {12, -3, 9}, .scale = {2, 3, 4}}).IsOk());
    const auto volume = SpawnPoint({});
    ASSERT_TRUE(world_.AddComponent<scene::IrradianceVolume>(volume).IsOk());
    ASSERT_TRUE(sceneWorld_.SetParent(volume, parent).IsOk());
    ASSERT_TRUE(
        sceneWorld_.SetTransform(volume, {.position = {1, 2, -1}, .scale = {10, 4, 10}}).IsOk());
    const auto volumeId = *sceneWorld_.GetSceneId(volume);
    ASSERT_TRUE(session_.SceneEdit().RequestSelection({.targets = {volumeId}}).IsOk());
    for (const auto projection : {ViewportProjection::Perspective, ViewportProjection::Right}) {
        for (const auto command :
             {"duct.command.view.frame_selected", "duct.command.view.frame_all"}) {
            SCOPED_TRACE(static_cast<int>(projection));
            SCOPED_TRACE(command);
            auto camera = session_.Viewport().ActiveCamera();
            camera.projection = projection;
            camera.yawRadians = -.6F;
            camera.pitchRadians = .3F;
            ASSERT_TRUE(session_.Viewport().SetCamera(0, camera).IsOk());
            ASSERT_TRUE(ExecuteFrame(command).IsOk());
            ExpectBoundsInView({{4, -3, -15}, {24, 9, 25}});
        }
    }
}

TEST_F(EditorViewportFrameTest, IrradianceFitUsesAuthorVisibilityAndUndoRestoresPreviousBounds) {
    ASSERT_TRUE(ExecuteFrame("duct.command.create.environment.irradiance_volume").IsOk());
    const auto volume = *session_.EditContext().selection.primary;
    const auto volumeId = *sceneWorld_.GetSceneId(volume);
    const auto visible = SpawnCube({.scale = {2, 2, 2}});
    const auto distant = SpawnCube({.position = {1000, 0, 0}, .scale = {2, 2, 2}});
    world_.TryGetComponent<scene::MeshRenderer>(distant)->visible = false;
    // Temporary viewport hiding is deliberately not author visibility.
    ASSERT_TRUE(session_.SceneEdit()
                    .RequestSelection({.targets = {*sceneWorld_.GetSceneId(visible)}})
                    .IsOk());
    ASSERT_TRUE(ExecuteFrame("duct.command.object.hide").IsOk());
    ASSERT_TRUE(session_.FitIrradianceVolume(volumeId).IsOk());
    // Fit changes local author data; evaluate through the normal world-transform update.
    const auto currentGrid = [&] {
        scene::ComputeWorldTransforms(world_).OnUpdate();
        return scene::ComputeIrradianceGrid(
            *world_.TryGetComponent<scene::IrradianceVolume>(volume),
            *world_.TryGetComponent<scene::LocalToWorld>(volume));
    };
    auto grid = currentGrid();
    ASSERT_TRUE(grid.IsOk()) << FormatError(grid.GetError());
    EXPECT_EQ(grid.Unwrap().bounds.min, (math::float3{-3, -3, -3}));
    EXPECT_EQ(grid.Unwrap().bounds.max, (math::float3{3, 3, 3}));
    EXPECT_EQ(grid.Unwrap().ProbeCount(), 27U);
    world_.TryGetComponent<scene::MeshRenderer>(distant)->visible = true;
    ASSERT_TRUE(session_.FitIrradianceVolume(volumeId).IsOk());
    grid = currentGrid();
    ASSERT_TRUE(grid.IsOk()) << FormatError(grid.GetError());
    EXPECT_EQ(grid.Unwrap().bounds.min, (math::float3{-3, -3, -3}));
    EXPECT_EQ(grid.Unwrap().bounds.max, (math::float3{1003, 3, 3}));
    EXPECT_EQ(grid.Unwrap().ProbeCount(), 4527U);
    ASSERT_TRUE(ExecuteFrame("duct.command.edit.undo").IsOk());
    grid = currentGrid();
    ASSERT_TRUE(grid.IsOk()) << FormatError(grid.GetError());
    EXPECT_EQ(grid.Unwrap().bounds.min, (math::float3{-3, -3, -3}));
    EXPECT_EQ(grid.Unwrap().bounds.max, (math::float3{3, 3, 3}));
    EXPECT_EQ(grid.Unwrap().ProbeCount(), 27U);
}

TEST_F(EditorViewportFrameTest, LightingMenuUsesProbeThenSavedSceneAvailabilityAndNoWorkReason) {
    EXPECT_EQ(session_.BakeAvailability().reason,
              "No probes or static lightmap receivers in this scene");
    const auto entity = SpawnPoint({});
    ASSERT_TRUE(world_.AddComponent<scene::ReflectionProbe>(entity).IsOk());
    EXPECT_EQ(session_.BakeAvailability().reason, "Save the scene first");
    const auto cancel = session_.Commands().Find("duct.command.scene.lighting.cancel");
    ASSERT_TRUE(cancel.IsOk());
    const auto availability = session_.Commands().CanExecute(cancel.Unwrap(), {});
    ASSERT_TRUE(availability.IsOk());
    EXPECT_FALSE(availability.Unwrap().executable);
    EXPECT_EQ(availability.Unwrap().reason, "No bake running");
}

TEST_F(EditorViewportFrameTest, PreviewSwitchIsIndependentFromIconsAndDoesNotEditTheScene) {
    const auto entity = SpawnPoint({});
    auto& probe = world_.AddComponent<scene::ReflectionProbe>(entity).Unwrap().get();
    const core::AssetId asset{0x2211, 3};
    auto resource = resources_.RegisterLoaded(
        "/probe", resource::ReflectionProbeResource{{.probeId = *sceneWorld_.GetSceneId(entity),
                                                     .size = 1,
                                                     .mipLevels = 1,
                                                     .pixels = std::vector<std::byte>(48)}});
    ASSERT_TRUE(resource.IsOk());
    ASSERT_TRUE(
        assets_
            .RegisterAsset(asset, "/probe",
                           resource::Traits<resource::ReflectionProbeResource>::GetTypeHash())
            .IsOk());
    const auto id = *sceneWorld_.GetSceneId(entity);
    EXPECT_EQ(session_.ReflectionProbePreviews(0).Unwrap(), std::vector{id});
    probe.reflection.assetId = asset;
    const auto sourceSequence = session_.EditContext().commandStack.SourceEditSequence();
    const bool dirty = session_.EditContext().commandStack.IsDirty();
    for (bool icons : {false, true}) {
        for (bool previews : {false, true}) {
            session_.Viewport().SetIconsVisible(0, icons);
            session_.Viewport().SetReflectionProbesVisible(0, previews);
            const auto ready = session_.ReflectionProbePreviews(0);
            ASSERT_TRUE(ready.IsOk()) << FormatError(ready.GetError());
            EXPECT_EQ(ready.Unwrap(),
                      previews ? std::vector{id} : std::vector<core::SceneEntityId>{});
            const auto view = session_.Viewport().BuildCameraView(0, {640, 480}).Unwrap();
            const auto markers = ProjectViewportEntityMarkers(
                sceneWorld_, view.viewProjectionMatrix, imageRect_, 1, nullptr, nullptr,
                ready.Unwrap(), icons, view.cameraPosition);
            ASSERT_EQ(markers.size(), previews ? 1U : 0U);
            if (!markers.empty())
                EXPECT_GT(markers.front().hitRadius, 0);
        }
    }
    ASSERT_TRUE(ExecuteFrame("duct.command.view.show.reflection_probes").IsOk());
    EXPECT_FALSE(session_.Viewport().ReflectionProbesVisible(0));
    EXPECT_TRUE(session_.Viewport().ReflectionProbesVisible(1));
    ASSERT_TRUE(ExecuteFrame("duct.command.view.show.reflection_probes").IsOk());
    EXPECT_TRUE(session_.Viewport().ReflectionProbesVisible(0));
    ASSERT_TRUE(session_.Viewport().SetLayout(scene_viewport::LayoutMode::TwoColumns).IsOk());
    ASSERT_TRUE(session_.Viewport().Activate(1).IsOk());
    session_.Viewport().SetPrimaryOnly(true);
    EXPECT_EQ(session_.ReflectionProbePreviews(0).Unwrap(), std::vector{id});
    ASSERT_TRUE(session_
                    .ApplyViewportPointerSelection(
                        {.imageRect = imageRect_,
                         .input = {.primaryPointerPressed = true, .pointerPosition = {320, 240}},
                         .pointerOwned = true})
                    .IsOk());
    EXPECT_FALSE(session_.EditContext().selection.HasSelection());
    auto iconsCommand = session_.Commands().Find("duct.command.view.show.icons").Unwrap();
    const auto availability = session_.Commands().CanExecute(iconsCommand, {}).Unwrap();
    EXPECT_FALSE(availability.executable);
    EXPECT_EQ(availability.reason, "Not available in Profiler");
    ASSERT_TRUE(ExecuteFrame("duct.command.view.show.reflection_probes").IsOk());
    EXPECT_FALSE(session_.Viewport().ReflectionProbesVisible(0));
    EXPECT_TRUE(session_.Viewport().ReflectionProbesVisible(1));
    session_.Viewport().SetPrimaryOnly(false);
    EXPECT_FALSE(session_.Viewport().ReflectionProbesVisible(0));
    session_.Viewport().SetReflectionProbesVisible(0, true);
    ASSERT_TRUE(session_.Viewport()
                    .SetIndirectLightingView(0, false, render::IndirectLightingView::AOOnly)
                    .IsOk());
    const auto ao = session_.ReflectionProbePreviews(0);
    ASSERT_TRUE(ao.IsOk());
    EXPECT_TRUE(ao.Unwrap().empty());
    const auto view = session_.Viewport().BuildCameraView(0, {640, 480}).Unwrap();
    const auto icons =
        ProjectViewportEntityMarkers(sceneWorld_, view.viewProjectionMatrix, imageRect_, 1, nullptr,
                                     nullptr, ao.Unwrap(), true, view.cameraPosition);
    EXPECT_TRUE(icons.empty());
    ASSERT_TRUE(session_.Viewport().SetRenderMode(0, ViewportRenderMode::Wireframe).IsOk());
    EXPECT_TRUE(session_.ReflectionProbePreviews(0).Unwrap().empty());
    EXPECT_EQ(session_.EditContext().commandStack.SourceEditSequence(), sourceSequence);
    EXPECT_EQ(session_.EditContext().commandStack.IsDirty(), dirty);
    EXPECT_FALSE(session_.EditContext().commandStack.CanUndo());
}

TEST(EditorViewportPicker, ProbeSphereHitsItsCircleAndNearestOverlappingCapture) {
    PickerScene scene;
    const auto far = scene.sceneWorld.CreateEntity().Unwrap();
    const auto near = scene.sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<scene::ReflectionProbe>(far).IsOk());
    ASSERT_TRUE(scene.world.AddComponent<scene::ReflectionProbe>(near).IsOk());
    ASSERT_TRUE(scene.sceneWorld.SetTransform(far, {.position = {0, 0, -2}}).IsOk());
    ASSERT_TRUE(scene.sceneWorld.SetTransform(near, {.scale = {4, 2, 8}}).IsOk());
    scene.RebuildTransforms();
    auto request = scene.MakeRequest({330, 240});
    request.cameraPosition = scene.camera.position;
    request.reflectionProbePreviews = {*scene.sceneWorld.GetSceneId(far),
                                       *scene.sceneWorld.GetSceneId(near)};
    auto hit = scene.picker.Pick(request, scene.sceneWorld, scene.assets, scene.resources);
    ASSERT_TRUE(hit.IsOk());
    ASSERT_TRUE(hit.Unwrap().hit);
    EXPECT_EQ(hit.Unwrap().hit->entityId, *scene.sceneWorld.GetSceneId(near));
    const auto view = scene.CameraView();
    auto markers = ProjectViewportEntityMarkers(
        scene.sceneWorld, view.viewProjectionMatrix, scene.imageRect, 1, nullptr, nullptr,
        request.reflectionProbePreviews, false, scene.camera.position);
    ASSERT_EQ(markers.size(), 2U);
    const auto& sphere = markers.back();
    // 0.25 m at 4 m, a 90-degree horizontal FOV and a 640 px viewport.
    EXPECT_NEAR(sphere.hitRadius, 20.0392F, .001F);
    EXPECT_NEAR(sphere.hitRadius, sphere.rect.Width() * .5F, .001F);
    const auto outsideCircle =
        dgui::Vec2{(sphere.hitRect.min.x + sphere.hitRect.max.x) * .5F + sphere.hitRadius * .95F,
                   (sphere.hitRect.min.y + sphere.hitRect.max.y) * .5F + sphere.hitRadius * .95F};
    EXPECT_EQ(HitViewportEntityMarker(markers, outsideCircle,
                                      view.viewProjectionMatrix.TryInverse().Unwrap(),
                                      scene.imageRect),
              nullptr);
    // A distant sphere never inherits the light icon's minimum hit size.
    ASSERT_TRUE(scene.sceneWorld.SetTransform(near, {.position = {0, 0, -40}}).IsOk());
    scene.RebuildTransforms();
    request.reflectionProbePreviews = {*scene.sceneWorld.GetSceneId(near)};
    request.pointerScreen = {335, 240};
    hit = scene.picker.Pick(request, scene.sceneWorld, scene.assets, scene.resources);
    ASSERT_TRUE(hit.IsOk());
    EXPECT_FALSE(hit.Unwrap().hit);
    request.iconsVisible = true;
    request.reflectionProbePreviews.clear();
    request.pointerScreen = {320, 240};
    hit = scene.picker.Pick(request, scene.sceneWorld, scene.assets, scene.resources);
    ASSERT_TRUE(hit.IsOk());
    EXPECT_FALSE(hit.Unwrap().hit);
}

TEST(EditorViewportPicker, ProbePickingRejectsInvisibleSpheresAndClipsTheActualRayIntersection) {
    PickerScene scene;
    const auto entity = scene.sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<scene::ReflectionProbe>(entity).IsOk());
    const auto id = *scene.sceneWorld.GetSceneId(entity);
    const auto cube = scene.SpawnCube({.position = {0, 0, -3}});
    const auto cubeId = *scene.sceneWorld.GetSceneId(cube);
    const auto perspective =
        math::float4x4::TryPerspective(math::kPi / 2, 4.0F / 3, 1, 10).Unwrap();
    const auto orthographic = math::float4x4::Ortho(-2, 2, -1.5F, 1.5F, 1, 10);
    for (const auto& projection : {perspective, orthographic}) {
        ViewportPickRequest request{.pointerScreen = {320, 240},
                                    .imageRect = scene.imageRect,
                                    .inverseViewProjection = projection.TryInverse().Unwrap(),
                                    .reflectionProbePreviews = {id},
                                    .cameraPosition = {}};
        for (const auto center : {math::float3{2, 0, 0}, math::float3{0, 0, -.5F},
                                  math::float3{0, 0, -20}, math::float3{5, 0, -3}}) {
            ASSERT_TRUE(scene.sceneWorld.SetTransform(entity, {.position = center}).IsOk());
            scene.RebuildTransforms();
            const auto markers = ProjectViewportEntityMarkers(
                scene.sceneWorld, projection, scene.imageRect, 1, nullptr, nullptr,
                request.reflectionProbePreviews, false, {});
            EXPECT_TRUE(markers.empty());
            const auto hit =
                scene.picker.Pick(request, scene.sceneWorld, scene.assets, scene.resources);
            ASSERT_TRUE(hit.IsOk());
            ASSERT_TRUE(hit.Unwrap().hit);
            EXPECT_EQ(hit.Unwrap().hit->entityId, cubeId); // Invisible probe cannot steal the cube.
        }
        for (const float z : {-.9F, -10.1F}) {
            ASSERT_TRUE(scene.sceneWorld.SetTransform(entity, {.position = {0, 0, z}}).IsOk());
            scene.RebuildTransforms();
            const auto markers = ProjectViewportEntityMarkers(
                scene.sceneWorld, projection, scene.imageRect, 1, nullptr, nullptr,
                request.reflectionProbePreviews, false, {});
            ASSERT_EQ(markers.size(), 1U); // Partial near/far intersections remain visible.
            const auto* hit = HitViewportEntityMarker(
                markers, {320, 240}, request.inverseViewProjection, scene.imageRect);
            ASSERT_NE(hit, nullptr);
            EXPECT_EQ(hit->entityId, id);
        }
    }
    // The projected rectangle of a near-clipped sphere contains pixels the shader discards.
    ASSERT_TRUE(scene.sceneWorld.SetTransform(entity, {.position = {0, 0, -.8F}}).IsOk());
    scene.RebuildTransforms();
    const std::array ids{id};
    const auto markers = ProjectViewportEntityMarkers(
        scene.sceneWorld, orthographic, scene.imageRect, 1, nullptr, nullptr, ids, false, {});
    ASSERT_EQ(markers.size(), 1U);
    const auto inverse = orthographic.TryInverse().Unwrap();
    EXPECT_NE(HitViewportEntityMarker(markers, {320, 240}, inverse, scene.imageRect), nullptr);
    EXPECT_EQ(HitViewportEntityMarker(markers, {348.8F, 240}, inverse, scene.imageRect), nullptr);
    const auto eyeProjection =
        math::float4x4::TryPerspective(math::kPi / 2, 4.0F / 3, .05F, 10).Unwrap();
    ASSERT_TRUE(scene.sceneWorld.SetTransform(entity, {.position = {.26F, 0, -.03F}}).IsOk());
    scene.RebuildTransforms();
    const auto eyeMarkers = ProjectViewportEntityMarkers(
        scene.sceneWorld, eyeProjection, scene.imageRect, 1, nullptr, nullptr, ids, false, {});
    ASSERT_EQ(eyeMarkers.size(), 1U);
    const auto eyeInverse = eyeProjection.TryInverse().Unwrap();
    EXPECT_EQ(HitViewportEntityMarker(eyeMarkers, {320, 240}, eyeInverse, scene.imageRect),
              nullptr);
    EXPECT_NE(HitViewportEntityMarker(eyeMarkers, {600, 240}, eyeInverse, scene.imageRect),
              nullptr);
}

TEST_F(EditorViewportFrameTest, FrameSelectedPointUsesMinimumRadius) {
    const auto entity = SpawnPoint({2.0F, 3.0F, 4.0F});
    ASSERT_TRUE(session_.SceneEdit()
                    .RequestSelection({.targets = {*sceneWorld_.GetSceneId(entity)}})
                    .IsOk());

    const auto framed = ExecuteFrame("duct.command.view.frame_selected");

    ASSERT_TRUE(framed.IsOk()) << framed.GetError().Message();
    const auto& camera = session_.Viewport().ActiveCamera();
    EXPECT_NEAR(camera.position.x, 2.0F, 1e-5F);
    EXPECT_NEAR(camera.position.y, 3.0F, 1e-5F);
    EXPECT_NEAR(camera.position.z, 17.0F / 3.0F, 1e-5F);
    EXPECT_NEAR(camera.focusDistance, 5.0F / 3.0F, 1e-5F);
}

TEST_F(EditorViewportFrameTest, FrameSelectedPreservesLeftAndRightViewingDirections) {
    const math::float3 center{4, 2, -3};
    const auto entity = SpawnCube({.position = center});
    ASSERT_TRUE(session_.SceneEdit()
                    .RequestSelection({.targets = {*sceneWorld_.GetSceneId(entity)}})
                    .IsOk());
    for (const auto projection : {ViewportProjection::Left, ViewportProjection::Right}) {
        SCOPED_TRACE(static_cast<int>(projection));
        auto initial = session_.Viewport().ActiveCamera();
        initial.projection = projection;
        ASSERT_TRUE(session_.Viewport().SetCamera(0, initial).IsOk());
        const auto& camera = session_.Viewport().ActiveCamera();
        ASSERT_TRUE(ExecuteFrame("duct.command.view.frame_selected").IsOk());
        const float forwardX = projection == ViewportProjection::Left ? 1.0F : -1.0F;
        EXPECT_NEAR(camera.position.x + forwardX * camera.focusDistance, center.x, 1e-5F);
        EXPECT_FLOAT_EQ(camera.position.y, center.y);
        EXPECT_FLOAT_EQ(camera.position.z, center.z);
        EXPECT_GT(camera.focusDistance, 0);
        EXPECT_GT(camera.orthographicHeight, 0);
        if (projection == ViewportProjection::Left)
            EXPECT_LT(camera.position.x, center.x);
        else
            EXPECT_GT(camera.position.x, center.x);
    }
}

TEST_F(EditorViewportFrameTest, EmptySelectedScopeDoesNotFrameEntireScene) {
    SpawnPoint({10.0F, 0.0F, 0.0F});

    const auto framed = FrameViewportScene(session_.Viewport(), sceneWorld_, assets_, resources_,
                                           ViewportFrameScope::Selected, {});

    ASSERT_TRUE(framed.IsOk()) << framed.GetError().Message();
    const auto& camera = session_.Viewport().ActiveCamera();
    EXPECT_FLOAT_EQ(camera.position.x, 0.0F);
    EXPECT_FLOAT_EQ(camera.position.y, 0.0F);
    EXPECT_FLOAT_EQ(camera.position.z, 4.0F);
}

TEST_F(EditorViewportFrameTest, FrameAllCentersTwoPointEntities) {
    SpawnPoint({0.0F, 0.0F, 0.0F});
    SpawnPoint({10.0F, 0.0F, 0.0F});

    const auto framed = ExecuteFrame("duct.command.view.frame_all");

    ASSERT_TRUE(framed.IsOk()) << framed.GetError().Message();
    const auto& camera = session_.Viewport().ActiveCamera();
    EXPECT_NEAR(camera.position.x, 5.0F, 1e-5F);
    EXPECT_NEAR(camera.position.y, 0.0F, 1e-5F);
    EXPECT_NEAR(camera.position.z, 25.0F / 3.0F, 1e-5F);
    EXPECT_NEAR(camera.focusDistance, 25.0F / 3.0F, 1e-5F);
}

TEST_F(EditorViewportFrameTest, FrameSelectedUnavailableWithoutSelection) {
    const auto command = session_.Commands().Find("duct.command.view.frame_selected");
    ASSERT_TRUE(command.IsOk());
    const auto available = session_.Commands().CanExecute(command.Unwrap(), {});
    ASSERT_TRUE(available.IsOk());
    EXPECT_FALSE(available.Unwrap().executable);
    EXPECT_EQ(available.Unwrap().reason, "Select an object");
    ASSERT_TRUE(ExecuteFrame("duct.command.view.frame_selected").IsOk());
    EXPECT_FLOAT_EQ(session_.Viewport().ActiveCamera().position.z, 4.0F);
}

TEST_F(EditorViewportFrameTest, FrameAllUnavailableInEmptyScene) {
    const auto command = session_.Commands().Find("duct.command.view.frame_all");
    ASSERT_TRUE(command.IsOk());
    const auto available = session_.Commands().CanExecute(command.Unwrap(), {});
    ASSERT_TRUE(available.IsOk());
    EXPECT_FALSE(available.Unwrap().executable);
    EXPECT_EQ(available.Unwrap().reason, "Scene is empty");
    ASSERT_TRUE(ExecuteFrame("duct.command.view.frame_all").IsOk());
    EXPECT_FLOAT_EQ(session_.Viewport().ActiveCamera().position.z, 4.0F);
}

TEST_F(EditorViewportFrameTest, NavigationCaptureSuppressesFrameCommands) {
    const auto entity = SpawnPoint({10.0F, 0.0F, 0.0F});
    ASSERT_TRUE(session_.SceneEdit()
                    .RequestSelection({.targets = {*sceneWorld_.GetSceneId(entity)}})
                    .IsOk());
    const platform::Input input;
    ASSERT_TRUE(session_.ResolveInput(0, input, {.navigationCaptured = true}, true, false).IsOk());
    for (const auto command : {"duct.command.view.frame_selected", "duct.command.view.frame_all"}) {
        ASSERT_TRUE(ExecuteFrame(command).IsOk());
        EXPECT_FLOAT_EQ(session_.Viewport().ActiveCamera().position.x, 0.0F);
        EXPECT_FLOAT_EQ(session_.Viewport().ActiveCamera().position.z, 4.0F);
    }
}

TEST_F(EditorViewportFrameTest, FrameSelectedIncludesSubtreeAndOmitsUnselectedRoots) {
    const auto parent = SpawnPoint({});
    const auto child = SpawnCube({.position = {10.0F, 0.0F, 0.0F}});
    ASSERT_TRUE(sceneWorld_.SetParent(child, parent).IsOk());
    SpawnPoint({1000.0F, 0.0F, 0.0F});
    ASSERT_TRUE(session_.SceneEdit()
                    .RequestSelection({.targets = {*sceneWorld_.GetSceneId(parent),
                                                   *sceneWorld_.GetSceneId(child)}})
                    .IsOk());

    const auto framed = ExecuteFrame("duct.command.view.frame_selected");

    ASSERT_TRUE(framed.IsOk()) << framed.GetError().Message();
    const auto& camera = session_.Viewport().ActiveCamera();
    EXPECT_NEAR(camera.position.x, 5.25F, 1e-5F);
    EXPECT_NEAR(camera.position.y, 0.0F, 1e-5F);
    // Bounds are [0,10.5] x [-0.5,0.5] x [-0.5,0.5]; radius = sqrt(449)/4.
    EXPECT_NEAR(camera.position.z, std::sqrt(449.0F) * 5.0F / 12.0F, 1e-5F);
}

TEST_F(EditorViewportFrameTest, FrameSelectedUsesWorldBoundsAndExistingNonzeroYaw) {
    ASSERT_TRUE(session_.Viewport().RenderSize(0, 512, 512).IsOk());
    auto initialCamera = session_.Viewport().ActiveCamera();
    initialCamera.yawRadians = math::DegreesToRadians(90.0F);
    ASSERT_TRUE(session_.Viewport().SetCamera(0, initialCamera).IsOk());
    const auto entity = SpawnCube({.position = {4.0F, 0.0F, 0.0F}, .scale = {4.0F, 2.0F, 2.0F}});
    ASSERT_TRUE(session_.SceneEdit()
                    .RequestSelection({.targets = {*sceneWorld_.GetSceneId(entity)}})
                    .IsOk());

    const auto framed = ExecuteFrame("duct.command.view.frame_selected");

    ASSERT_TRUE(framed.IsOk()) << framed.GetError().Message();
    const auto& camera = session_.Viewport().ActiveCamera();
    EXPECT_FLOAT_EQ(camera.yawRadians, math::DegreesToRadians(90.0F));
    EXPECT_FLOAT_EQ(camera.pitchRadians, 0.0F);
    // Half-extents (2,1,1), radius sqrt(6), 90-degree FOV: distance sqrt(12).
    EXPECT_NEAR(camera.position.x, 4.0F + std::sqrt(12.0F), 1e-5F);
    EXPECT_NEAR(camera.position.y, 0.0F, 1e-5F);
    EXPECT_NEAR(camera.position.z, 0.0F, 1e-5F);
}

TEST_F(EditorViewportPointerSelectionTest, ContextPointUsesPickedBoxSurface) {
    SpawnCube();
    const auto result = session_.ApplyViewportContextSelection(
        {.imageRect = imageRect_, .input = {.pointerPosition = {320, 240}}});
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    ASSERT_TRUE(result.Unwrap().pastePosition);
    // Center ray from (0,0,4) points along -Z; the unit cube front face is z=0.5.
    EXPECT_NEAR(result.Unwrap().pastePosition->x, 0, 1e-5F);
    EXPECT_NEAR(result.Unwrap().pastePosition->y, 0, 1e-5F);
    EXPECT_NEAR(result.Unwrap().pastePosition->z, 0.5F, 1e-5F);
    ASSERT_TRUE(result.Unwrap().lightPlacement);
    ASSERT_TRUE(result.Unwrap().lightPlacement->surfaceNormal);
    EXPECT_EQ(*result.Unwrap().lightPlacement->surfaceNormal, (math::float3{0, 0, 1}));
}

TEST_F(EditorViewportPointerSelectionTest, LocalLightMarkerSelectsAndFreezesPasteButNotPlacement) {
    const auto back = SpawnCube();
    const auto lamp = sceneWorld_.CreateEntity().Unwrap();
    const math::float3 anchor{0.1F, 0.15F, 0.75F};
    ASSERT_TRUE(sceneWorld_.SetTransform(lamp, {.position = anchor}).IsOk());
    ASSERT_TRUE(world_.AddComponent<scene::PointLight>(lamp).IsOk());
    ASSERT_TRUE(
        world_.AddComponent<scene::SpotLight>(lamp, scene::SpotLight{.enabled = false}).IsOk());
    scene::ComputeWorldTransforms(world_).OnUpdate();
    const auto camera = session_.Viewport().BuildCameraView(0, {640, 480}).Unwrap();
    const auto visuals =
        ProjectViewportEntityMarkers(sceneWorld_, camera.viewProjectionMatrix, imageRect_, 1,
                                     nullptr, nullptr, {}, true, camera.cameraPosition);
    ASSERT_EQ(visuals.size(), 1U);
    ASSERT_TRUE(visuals.front().light);
    EXPECT_EQ(visuals.front().light->icon, ui_theme::EditorIconRole::EditorSpotLight);
    EXPECT_FALSE(visuals.front().light->enabled);
    const auto atLamp = PointerForWorld(imageRect_, 1, anchor);
    const ViewportPointerSelectionRequest press{
        .imageRect = imageRect_,
        .input = {.primaryPointerPressed = true, .pointerPosition = atLamp},
        .pointerOwned = true,
        .scenePreviewAvailable = true,
    };
    ASSERT_TRUE(session_.ApplyViewportPointerSelection(press).IsOk());
    EXPECT_EQ(session_.EditContext().selection.primary, lamp);
    EXPECT_FALSE(session_.EditContext().commandStack.CanUndo());
    const auto context = session_.ApplyViewportContextSelection(
        {.imageRect = imageRect_, .input = {.pointerPosition = atLamp}});
    ASSERT_TRUE(context.IsOk());
    EXPECT_EQ(session_.EditContext().selection.primary, lamp);
    EXPECT_EQ(context.Unwrap().pastePosition, anchor);
    EXPECT_FALSE(context.Unwrap().lightPlacement);
    EXPECT_EQ(session_.LocalLightPlacementAvailability(context.Unwrap().lightPlacement).reason,
              "No placement point");

    auto onGizmo = press;
    onGizmo.gizmoClaim.pointerHovered = true;
    onGizmo.input.ctrlDown = true;
    ASSERT_TRUE(session_.ApplyViewportPointerSelection(onGizmo).IsOk());
    EXPECT_EQ(session_.EditContext().selection.primary, lamp);
    ASSERT_TRUE(session_.SceneEdit().SetEntityLocked(*sceneWorld_.GetSceneId(lamp), true).IsOk());
    ASSERT_TRUE(session_.ApplyViewportPointerSelection(press).IsOk());
    EXPECT_EQ(session_.EditContext().selection.primary, back);
}

TEST_F(EditorViewportPointerSelectionTest, MeshPlacementNormalFacesRayFromBothSides) {
    SpawnCube({.scale = {-1, 2, 1}});
    auto camera = session_.Viewport().ActiveCamera();
    // Start inside the box: the hit is a back face, but the normal must face the ray origin.
    camera.position = {0, 0, 0};
    ASSERT_TRUE(session_.Viewport().SetCamera(0, camera).IsOk());
    auto context = session_.ApplyViewportContextSelection(
        {.imageRect = imageRect_, .input = {.pointerPosition = {320, 240}}});
    ASSERT_TRUE(context.IsOk());
    ASSERT_TRUE(context.Unwrap().lightPlacement);
    ASSERT_TRUE(context.Unwrap().lightPlacement->surfaceNormal);
    EXPECT_EQ(*context.Unwrap().lightPlacement->surfaceNormal, (math::float3{0, 0, 1}));
    EXPECT_NEAR(context.Unwrap().lightPlacement->position.z, -0.5F, 1e-5F);
}

TEST_F(EditorViewportPointerSelectionTest, SpotPlacementPreservesRollOnCeilingFloorAndSlope) {
    struct Surface {
        math::float3 normal;
        math::float3 up;
        float meshPitch;
    };
    const float s = std::sqrt(0.5F);
    const std::array surfaces{Surface{{0, -1, 0}, {0, 0, 1}, 0}, Surface{{0, 1, 0}, {0, 0, 1}, 0},
                              Surface{{0, s, s}, {0, s, -s}, -math::kPi / 4}};
    const auto expectVector = [](math::float3 actual, math::float3 expected) {
        EXPECT_NEAR(actual.x, expected.x, 1e-5F);
        EXPECT_NEAR(actual.y, expected.y, 1e-5F);
        EXPECT_NEAR(actual.z, expected.z, 1e-5F);
    };
    math::float3 center{};
    for (const auto& surface : surfaces) {
        SCOPED_TRACE(surface.normal.y);
        SpawnCube({.position = center,
                   .rotation = math::Quat::FromAxisAngle({1, 0, 0}, surface.meshPitch)});
        auto camera = session_.Viewport().ActiveCamera();
        camera.position = center + surface.normal * 4;
        camera.yawRadians = 0;
        camera.pitchRadians = -std::asin(surface.normal.y);
        ASSERT_TRUE(session_.Viewport().SetCamera(0, camera).IsOk());
        const auto point = center + surface.normal * 0.5F + math::float3{0.15F, 0, 0};
        const auto hit = session_.ApplyViewportContextSelection(
            {.imageRect = imageRect_,
             .input = {.pointerPosition = PointerForWorld(imageRect_, 1.0F, point)}});
        ASSERT_TRUE(hit.IsOk());
        const auto& placement = hit.Unwrap().lightPlacement;
        ASSERT_TRUE(placement);
        ASSERT_TRUE(
            session_.PlaceLocalLight(editor_documents::LocalLightKind::Spot, placement).IsOk());
        ASSERT_TRUE(session_.EditContext().selection.primary);
        const auto entity = *session_.EditContext().selection.primary;
        ASSERT_TRUE(world_.HasComponent<scene::SpotLight>(entity));
        const auto* pose = world_.TryGetComponent<scene::Transform>(entity);
        ASSERT_NE(pose, nullptr);
        expectVector(pose->position, point + 0.10F * surface.normal);
        expectVector(pose->rotation.RotateVector({0, 0, 1}), surface.normal);
        expectVector(pose->rotation.RotateVector({0, 1, 0}), surface.up);
        center.x += 6.0F;
    }
}

TEST_F(EditorViewportPointerSelectionTest, RemovingAndReusingSlotDoesNotRequalifyPlacement) {
    auto& viewport = session_.Viewport();
    ASSERT_TRUE(viewport.SetLayout(scene_viewport::LayoutMode::TwoColumns).IsOk());
    auto camera = viewport.Camera(1);
    camera.projection = ViewportProjection::Perspective;
    camera.position = {0, 2, 4};
    camera.yawRadians = 0;
    camera.pitchRadians = -math::kPi / 4.0F;
    ASSERT_TRUE(viewport.SetCamera(1, camera).IsOk());
    auto context = session_.ApplyViewportContextSelection(
        {.imageRect = imageRect_, .input = {.pointerPosition = {320, 240}}, .slot = 1});
    ASSERT_TRUE(context.IsOk());
    const auto& snapshot = context.Unwrap();
    ASSERT_TRUE(snapshot.lightPlacement);
    ASSERT_TRUE(snapshot.pastePosition);
    ASSERT_TRUE(session_.LocalLightPlacementAvailability(snapshot.lightPlacement).executable);
    ASSERT_TRUE(viewport.Activate(0).IsOk());
    EXPECT_TRUE(session_.LocalLightPlacementAvailability(snapshot.lightPlacement).executable);
    ASSERT_TRUE(viewport.SetLayout(scene_viewport::LayoutMode::Single).IsOk());
    EXPECT_EQ(session_.LocalLightPlacementAvailability(snapshot.lightPlacement).reason,
              "No placement point");
    ASSERT_TRUE(viewport.SetLayout(scene_viewport::LayoutMode::TwoColumns).IsOk());
    EXPECT_EQ(session_.LocalLightPlacementAvailability(snapshot.lightPlacement).reason,
              "No placement point");
    ASSERT_TRUE(
        session_.PlaceLocalLight(editor_documents::LocalLightKind::Point, snapshot.lightPlacement)
            .IsOk());
    EXPECT_EQ(sceneWorld_.EntityCount(), 0U);
    EXPECT_NEAR(snapshot.pastePosition->z, 2.0F, 1e-4F);
}

TEST_F(EditorViewportPointerSelectionTest, DocumentChangeRevokesExistingPlacement) {
    SpawnCube();
    auto context = session_.ApplyViewportContextSelection(
        {.imageRect = imageRect_, .input = {.pointerPosition = {320, 240}}});
    ASSERT_TRUE(context.IsOk());
    const auto& placement = context.Unwrap().lightPlacement;
    ASSERT_TRUE(placement);
    ASSERT_TRUE(session_.LocalLightPlacementAvailability(placement).executable);
    auto* document = session_.Documents().GetActiveDocument();
    ASSERT_NE(document, nullptr);
    session_.SceneEdit().SetActiveDocument(nullptr);
    EXPECT_EQ(session_.LocalLightPlacementAvailability(placement).reason,
              "Scene action is unavailable");
    session_.SceneEdit().SetActiveDocument(document);
    EXPECT_EQ(session_.LocalLightPlacementAvailability(placement).reason, "No placement point");
    ASSERT_TRUE(session_.PlaceLocalLight(editor_documents::LocalLightKind::Spot, placement).IsOk());
    EXPECT_EQ(sceneWorld_.EntityCount(), 1U);
}

TEST_F(EditorViewportPointerSelectionTest, ContextClickDoesNotSelectHiddenBox) {
    const auto entity = SpawnCube();
    ASSERT_TRUE(
        session_.SceneEdit().SetEntityVisible(*sceneWorld_.GetSceneId(entity), false).IsOk());

    const auto result = session_.ApplyViewportContextSelection(
        {.imageRect = imageRect_, .input = {.pointerPosition = {320, 240}}});

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(session_.EditContext().selection.selected.empty());
    EXPECT_FALSE(result.Unwrap().pastePosition);
}

TEST_F(EditorViewportPointerSelectionTest, ContextClickDoesNotSelectLockedBox) {
    const auto entity = SpawnCube();
    ASSERT_TRUE(session_.SceneEdit().SetEntityLocked(*sceneWorld_.GetSceneId(entity), true).IsOk());

    const auto result = session_.ApplyViewportContextSelection(
        {.imageRect = imageRect_, .input = {.pointerPosition = {320, 240}}});

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(session_.EditContext().selection.selected.empty());
    EXPECT_FALSE(result.Unwrap().pastePosition);
}

TEST_F(EditorViewportPointerSelectionTest, ContextClickPassesHiddenBoxAndReturnsVisibleBoxSurface) {
    const auto near = SpawnCube();
    const auto far = SpawnCube({.position = {0, 0, -2}});
    ASSERT_TRUE(session_.SceneEdit().SetEntityVisible(*sceneWorld_.GetSceneId(near), false).IsOk());

    const auto result = session_.ApplyViewportContextSelection(
        {.imageRect = imageRect_, .input = {.pointerPosition = {320, 240}}});

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(session_.EditContext().selection.selected, (std::vector<ecs::EntityHandle>{far}));
    ASSERT_TRUE(result.Unwrap().pastePosition);
    EXPECT_NEAR(result.Unwrap().pastePosition->x, 0, 1e-5F);
    EXPECT_NEAR(result.Unwrap().pastePosition->y, 0, 1e-5F);
    EXPECT_NEAR(result.Unwrap().pastePosition->z, -1.5F, 1e-5F);
}

TEST_F(EditorViewportPointerSelectionTest, ContextPointFallsBackToConstructionPlaneOrIsAbsent) {
    auto camera = session_.Viewport().ActiveCamera();
    camera.position = {0, 2, 4};
    camera.pitchRadians = -0.7853981634F;
    ASSERT_TRUE(session_.Viewport().SetCamera(0, camera).IsOk());
    const auto result = session_.ApplyViewportContextSelection(
        {.imageRect = imageRect_, .input = {.pointerPosition = {320, 240}}});
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    ASSERT_TRUE(result.Unwrap().pastePosition);
    // Center ray descends at 45 degrees: y falls by 2 while z falls from 4 to 2.
    EXPECT_NEAR(result.Unwrap().pastePosition->x, 0, 1e-5F);
    EXPECT_NEAR(result.Unwrap().pastePosition->y, 0, 1e-5F);
    EXPECT_NEAR(result.Unwrap().pastePosition->z, 2, 1e-5F);
    camera.pitchRadians = 0;
    ASSERT_TRUE(session_.Viewport().SetCamera(0, camera).IsOk());
    const auto parallel = session_.ApplyViewportContextSelection(
        {.imageRect = imageRect_, .input = {.pointerPosition = {320, 240}}});
    ASSERT_TRUE(parallel.IsOk()) << parallel.GetError().Message();
    EXPECT_FALSE(parallel.Unwrap().pastePosition);
}

TEST_F(EditorViewportPointerSelectionTest, ClickSelectsMeshThroughSelectionController) {
    const auto entity = SpawnCube();
    const auto id = sceneWorld_.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());
    const auto pointer = PointerForWorld(imageRect_, 1.0F, {});
    const dgui::InputState input{
        .primaryPointerPressed = true,
        .pointerPosition = pointer,
    };
    auto applied = session_.ApplyViewportPointerSelection({.imageRect = imageRect_,
                                                           .dpiScale = 1.0F,
                                                           .input = input,
                                                           .interactionEnabled = true,
                                                           .pointerOwned = true});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    ASSERT_TRUE(session_.EditContext().selection.HasSelection());
    EXPECT_EQ(*session_.EditContext().selection.primary, entity);
}

TEST_F(EditorViewportPointerSelectionTest, OnlyGizmoOverlayRequiresSelectedTransform) {
    dgui::test::ImGuiContextGuard guard{640.0F, 480.0F, 0.0F, nullptr, nullptr};
    tests::ui_draw::Context draw;
    auto initialized = draw.Initialize();
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    dgui::Runtime runtime;
    const auto entity = SpawnCube();
    ASSERT_TRUE(session_.SceneEdit()
                    .RequestSelection({.targets = {*sceneWorld_.GetSceneId(entity)}})
                    .IsOk());
    ASSERT_TRUE(world_.RemoveComponent<scene::Transform>(entity).IsOk());
    ASSERT_EQ(session_.EditContext().selection.primary, entity);
    ASSERT_FALSE(world_.HasComponent<scene::Transform>(entity));
    const editor_widgets::ViewportRect viewport{0.0F, 0.0F, 640.0F, 480.0F};
    const auto drawOverlay = [&]() -> Result<void> {
        dgui::test::ImGuiWindowScope window{"Scene viewport", 640.0F, 480.0F};
        DUCT_TRY_ASSIGN(auto frame, dgui::test::BeginFrame(runtime, draw.ui));
        DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(frame));
        auto overlay = session_.DrawViewportOverlay(canvas, frame.Context(), viewport, 1.0F,
                                                    1.0F / 60.0F, {.activationAllowed = true});
        DUCT_TRY_ASSIGN([[maybe_unused]] auto drawData, frame.End());
        return overlay;
    };
    ASSERT_TRUE(session_.SceneEdit().RequestTool(ToolId::Select).IsOk());
    const auto selected = drawOverlay();
    ASSERT_TRUE(selected.IsOk()) << selected.GetError().Message();
    ASSERT_TRUE(session_.SceneEdit().RequestTool(ToolId::Move).IsOk());
    const auto translated = drawOverlay();
    ASSERT_TRUE(translated.IsErr());
    EXPECT_EQ(translated.GetError().Code(), ErrorCode::ComponentTypeNotFound);
}

TEST_F(EditorViewportPointerSelectionTest, ViewportOverlayUsesContextBarTranslationSnap) {
    dgui::test::ImGuiContextGuard guard{640.0F, 480.0F, 0.0F, nullptr, nullptr};
    tests::ui_draw::Context draw;
    auto initialized = draw.Initialize();
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    dgui::Runtime runtime;
    const auto entity = SpawnCube();
    ASSERT_TRUE(session_.SceneEdit()
                    .RequestSelection({.targets = {*sceneWorld_.GetSceneId(entity)}})
                    .IsOk());
    ASSERT_TRUE(session_.SceneEdit().RequestTool(ToolId::Move).IsOk());
    auto camera = session_.Viewport().ActiveCamera();
    camera.horizontalFovRadians = math::DegreesToRadians(90.0F);
    ASSERT_TRUE(session_.Viewport().SetCamera(0, camera).IsOk());
    const std::array<ContextToolbarIntent, 2> intents{
        SelectCoordinateSpaceIntent{CoordinateSpace::World}, SetGridSizeIntent{0}};
    ASSERT_TRUE(DispatchContextToolbarIntents(intents, session_.SceneEdit()).IsOk());
    const editor_widgets::ViewportRect viewport{0.0F, 0.0F, 640.0F, 480.0F};
    const auto drawAt = [&](float x, bool down) -> Result<void> {
        dgui::test::QueueMousePosition(x, 240.0F);
        dgui::test::QueuePrimaryMouseButton(down);
        dgui::test::ImGuiWindowScope window{"Scene viewport", 640.0F, 480.0F};
        DUCT_TRY_ASSIGN(auto frame, dgui::test::BeginFrame(runtime, draw.ui));
        DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(frame));
        auto overlay = session_.DrawViewportOverlay(canvas, frame.Context(), viewport, 1.0F,
                                                    1.0F / 60.0F, {.activationAllowed = true});
        auto ended = frame.End();
        DUCT_TRY(std::move(overlay));
        DUCT_TRY_ASSIGN([[maybe_unused]] auto drawData, std::move(ended));
        DUCT_TRY(session_.EndFrame());
        DUCT_TRY_ASSIGN([[maybe_unused]] auto serial, session_.BeginFrame(engine_));
        return Result<void>::Ok();
    };
    ASSERT_TRUE(drawAt(345.0F, false).IsOk());
    ASSERT_TRUE(drawAt(345.0F, false).IsOk());
    ASSERT_TRUE(drawAt(345.0F, true).IsOk());
    ASSERT_TRUE(session_.SceneEdit().HasActiveInteraction());
    ASSERT_TRUE(drawAt(366.0F, true).IsOk());
    ASSERT_TRUE(drawAt(366.0F, false).IsOk());
    const auto* transform = world_.TryGetComponent<scene::Transform>(entity);
    ASSERT_NE(transform, nullptr);
    // 640 px, horizontal 90° FOV, depth 4 m: 21 / 80 = 0.2625 m; nearest 8 cm is 0.24 m.
    EXPECT_NEAR(transform->position.x, 0.24F, 0.0001F);
    EXPECT_NEAR(transform->position.y, 0.0F, 0.0001F);
    EXPECT_NEAR(transform->position.z, 0.0F, 0.0001F);
}

TEST_F(EditorViewportPointerSelectionTest, BlankClickClearsSelection) {
    const auto entity = SpawnCube();
    ASSERT_TRUE(session_.SceneEdit()
                    .RequestSelection(SelectionRequest{
                        .source = SelectionSource::Hierarchy,
                        .targets = {*sceneWorld_.GetSceneId(entity)},
                    })
                    .IsOk());
    ASSERT_TRUE(session_.EditContext().selection.HasSelection());

    const dgui::InputState input{
        .primaryPointerPressed = true,
        .pointerPosition = {.x = 4.0F, .y = 4.0F},
    };
    auto applied = session_.ApplyViewportPointerSelection({.imageRect = imageRect_,
                                                           .dpiScale = 1.0F,
                                                           .input = input,
                                                           .interactionEnabled = true,
                                                           .pointerOwned = true});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    EXPECT_FALSE(session_.EditContext().selection.HasSelection());
}

TEST_F(EditorViewportPointerSelectionTest, NavigationCaptureDoesNotPick) {
    SpawnCube();
    platform::Input platformInput;
    platformInput.BeginFrame();
    auto resolved =
        session_.ResolveInput(0, platformInput, {.navigationCaptured = true}, true, false);
    ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();

    const auto pointer = PointerForWorld(imageRect_, 1.0F, {});
    const dgui::InputState input{
        .primaryPointerPressed = true,
        .pointerPosition = pointer,
    };
    auto applied = session_.ApplyViewportPointerSelection({.imageRect = imageRect_,
                                                           .dpiScale = 1.0F,
                                                           .input = input,
                                                           .interactionEnabled = true,
                                                           .pointerOwned = true});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    EXPECT_FALSE(session_.EditContext().selection.HasSelection());
}

TEST_F(EditorViewportPointerSelectionTest, ShiftCActivatesCreateToolOnProductDomainPath) {
    platform::Event shiftC;
    shiftC.type = platform::EventType::KeyDown;
    shiftC.data.key.key = static_cast<std::int32_t>(platform::KeyCode::C);
    shiftC.data.key.modifiers = platform::KeyModifierFlags{} | platform::KeyModifier::Shift;
    const auto contexts = ActiveInputContexts({});
    auto resolved =
        session_.InputSystem()->ResolveTriggerEvent({.event = shiftC, .activeContexts = contexts});
    ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    ASSERT_TRUE(resolved.Unwrap().pressedAction.has_value());
    auto action = session_.Actions().Get(*resolved.Unwrap().pressedAction);
    ASSERT_TRUE(action.IsOk()) << action.GetError().Message();
    auto command = session_.CommandRouter().ResolveDefaultCommand(action.Unwrap().stableName);
    ASSERT_TRUE(command.IsOk()) << command.GetError().Message();
    ASSERT_TRUE(command.Unwrap().has_value());
    editor_framework::Services services{};
    ASSERT_TRUE(session_.CommandRouter().Execute(*command.Unwrap(), services).IsOk());
    EXPECT_EQ(session_.Tools().ActiveToolName(), "create");
}

TEST_F(EditorViewportPointerSelectionTest, ShiftADoesNotActivateCreateAfterNavigationEnds) {
    platform::Event shiftA;
    shiftA.type = platform::EventType::KeyDown;
    shiftA.data.key.key = static_cast<std::int32_t>(platform::KeyCode::A);
    shiftA.data.key.modifiers = platform::KeyModifierFlags{} | platform::KeyModifier::Shift;
    const auto contexts = ActiveInputContexts({});
    auto resolved =
        session_.InputSystem()->ResolveTriggerEvent({.event = shiftA, .activeContexts = contexts});
    ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    EXPECT_FALSE(resolved.Unwrap().claimed);
    EXPECT_EQ(session_.Tools().ActiveToolName(), "select");
}

TEST_F(EditorViewportPointerSelectionTest, DisabledInteractionDoesNotPick) {
    SpawnCube();
    const auto pointer = PointerForWorld(imageRect_, 1.0F, {});
    const dgui::InputState input{
        .primaryPointerPressed = true,
        .pointerPosition = pointer,
    };
    auto applied = session_.ApplyViewportPointerSelection({.imageRect = imageRect_,
                                                           .dpiScale = 1.0F,
                                                           .input = input,
                                                           .interactionEnabled = false,
                                                           .pointerOwned = true});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    EXPECT_FALSE(session_.EditContext().selection.HasSelection());
}

TEST_F(EditorViewportPointerSelectionTest, ChromeClaimDoesNotPick) {
    SpawnCube();
    const auto pointer = PointerForWorld(imageRect_, 1.0F, {});
    const dgui::InputState input{
        .primaryPointerPressed = true,
        .pointerPosition = pointer,
    };
    auto applied = session_.ApplyViewportPointerSelection({.imageRect = imageRect_,
                                                           .dpiScale = 1.0F,
                                                           .input = input,
                                                           .interactionEnabled = true,
                                                           .pointerOwned = true,
                                                           .chromeClaimed = true});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    EXPECT_FALSE(session_.EditContext().selection.HasSelection());
}

TEST_F(EditorViewportPointerSelectionTest, UnavailablePreviewDoesNotPick) {
    SpawnCube();
    const auto pointer = PointerForWorld(imageRect_, 1.0F, {});
    const dgui::InputState input{
        .primaryPointerPressed = true,
        .pointerPosition = pointer,
    };
    auto applied = session_.ApplyViewportPointerSelection({.imageRect = imageRect_,
                                                           .dpiScale = 1.0F,
                                                           .input = input,
                                                           .interactionEnabled = true,
                                                           .pointerOwned = true,
                                                           .scenePreviewAvailable = false});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    EXPECT_FALSE(session_.EditContext().selection.HasSelection());
}

TEST_F(EditorViewportPointerSelectionTest, MoveToolClickStillSelects) {
    const auto entity = SpawnCube();
    ASSERT_TRUE(session_.SceneEdit().RequestTool(ToolId::Move).IsOk());
    EXPECT_EQ(session_.Tools().ActiveToolName(), "translate");

    const auto pointer = PointerForWorld(imageRect_, 1.0F, {});
    const dgui::InputState input{
        .primaryPointerPressed = true,
        .pointerPosition = pointer,
    };
    auto applied = session_.ApplyViewportPointerSelection({.imageRect = imageRect_,
                                                           .dpiScale = 1.0F,
                                                           .input = input,
                                                           .interactionEnabled = true,
                                                           .pointerOwned = true});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    ASSERT_TRUE(session_.EditContext().selection.HasSelection());
    EXPECT_EQ(*session_.EditContext().selection.primary, entity);
}

TEST_F(EditorViewportPointerSelectionTest, ActiveGizmoGestureDoesNotPick) {
    const auto entity = SpawnCube();
    const auto id = sceneWorld_.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());
    ASSERT_TRUE(session_.SceneEdit().RequestSelection({.targets = {*id}}).IsOk());
    auto* document = session_.Documents().GetActiveDocument();
    ASSERT_NE(document, nullptr);
    session_.SceneEdit().SetActiveDocument(document);
    const scene::Transform before = [&] {
        const auto* transform = world_.TryGetComponent<scene::Transform>(entity);
        EXPECT_NE(transform, nullptr);
        return transform != nullptr ? *transform : scene::Transform{};
    }();
    GizmoObservation observation;
    observation.entityId = *id;
    observation.source = before;
    observation.candidate = before;
    observation.available = true;
    observation.usingGizmo = true;
    observation.started = true;
    auto begun = session_.SceneEdit().ObserveGizmo(observation);
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    EXPECT_TRUE(session_.SceneEdit().HasActiveInteraction());

    const auto pointer = dgui::Vec2{imageRect_.max.x - 4.0F, imageRect_.min.y + 4.0F};
    const dgui::InputState input{
        .primaryPointerPressed = true,
        .pointerPosition = pointer,
    };
    auto applied = session_.ApplyViewportPointerSelection({.imageRect = imageRect_,
                                                           .dpiScale = 1.0F,
                                                           .input = input,
                                                           .interactionEnabled = true,
                                                           .pointerOwned = true});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    ASSERT_EQ(session_.EditContext().selection.selected.size(), 1U);
    EXPECT_EQ(session_.EditContext().selection.primary, entity);
    ASSERT_TRUE(session_.SceneEdit().CancelActive(InteractionCancelReason::Escape).IsOk());
}

TEST_F(EditorViewportPointerSelectionTest, DpiScaleAndRectOffsetSelectTheSameMesh) {
    const auto entity = SpawnCube();
    const dgui::Rect offsetRect{.min = {.x = 40.0F, .y = 80.0F}, .max = {.x = 680.0F, .y = 560.0F}};
    constexpr float kDpi = 1.25F;
    const auto pointer = PointerForWorld(offsetRect, kDpi, {});
    const dgui::InputState input{
        .primaryPointerPressed = true,
        .pointerPosition = pointer,
    };
    auto applied = session_.ApplyViewportPointerSelection({.imageRect = offsetRect,
                                                           .dpiScale = kDpi,
                                                           .input = input,
                                                           .interactionEnabled = true,
                                                           .pointerOwned = true});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    ASSERT_TRUE(session_.EditContext().selection.HasSelection());
    EXPECT_EQ(*session_.EditContext().selection.primary, entity);
}

TEST_F(EditorViewportPointerSelectionTest, CtrlClickTogglesPickedMesh) {
    const auto entity = SpawnCube();
    const dgui::InputState input{
        .ctrlDown = true,
        .primaryPointerPressed = true,
        .pointerPosition = PointerForWorld(imageRect_, 1.0F, {}),
    };
    ASSERT_TRUE(session_
                    .ApplyViewportPointerSelection(
                        {.imageRect = imageRect_, .input = input, .pointerOwned = true})
                    .IsOk());
    EXPECT_EQ(session_.EditContext().selection.primary, entity);
    ASSERT_TRUE(session_
                    .ApplyViewportPointerSelection(
                        {.imageRect = imageRect_, .input = input, .pointerOwned = true})
                    .IsOk());
    EXPECT_FALSE(session_.EditContext().selection.HasSelection());
}

class ViewportShiftSelectionTest : public EditorViewportPointerSelectionTest,
                                   public ::testing::WithParamInterface<bool> {};

TEST_P(ViewportShiftSelectionTest, ExtendsPickedMeshAndMakesItPrimary) {
    const auto existing = sceneWorld_.CreateEntity().Unwrap();
    const auto picked = SpawnCube();
    ASSERT_TRUE(session_.SceneEdit()
                    .RequestSelection({.targets = {*sceneWorld_.GetSceneId(existing)}})
                    .IsOk());
    const dgui::InputState input{
        .shiftDown = true,
        .ctrlDown = GetParam(),
        .primaryPointerPressed = true,
        .pointerPosition = PointerForWorld(imageRect_, 1.0F, {}),
    };
    ASSERT_TRUE(session_
                    .ApplyViewportPointerSelection(
                        {.imageRect = imageRect_, .input = input, .pointerOwned = true})
                    .IsOk());
    EXPECT_EQ(session_.EditContext().selection.selected,
              (std::vector<ecs::EntityHandle>{existing, picked}));
    EXPECT_EQ(session_.EditContext().selection.primary, picked);
}

INSTANTIATE_TEST_SUITE_P(Modifiers, ViewportShiftSelectionTest, ::testing::Bool());

} // namespace
} // namespace duct::editor

namespace duct::editor {
TEST(EditorViewportEntityMarkers, ProbeCaptureAndLightShareDepthOrderingAndLockedPicking) {
    PickerScene scene;
    auto light = scene.sceneWorld.CreateEntityWithId({2, 1});
    auto probe = scene.sceneWorld.CreateEntityWithId({2, 2});
    ASSERT_TRUE(light.IsOk());
    ASSERT_TRUE(probe.IsOk());
    ASSERT_TRUE(scene.world.AddComponent<scene::DirectionalLight>(light.Unwrap()).IsOk());
    auto added = scene.world.AddComponent<scene::ReflectionProbe>(probe.Unwrap());
    ASSERT_TRUE(added.IsOk());
    added.Unwrap().get().captureOffset = {0, 0, 1};
    scene.RebuildTransforms();
    const std::array previews{*scene.sceneWorld.GetSceneId(probe.Unwrap())};
    auto markers = ProjectViewportEntityMarkers(
        scene.sceneWorld, scene.CameraView().viewProjectionMatrix, scene.imageRect, 1, nullptr,
        nullptr, previews, true, scene.camera.position);
    ASSERT_EQ(markers.size(), 2U);
    EXPECT_EQ(markers.front().kind, ViewportEntityMarkerKind::Light);
    EXPECT_TRUE(markers.front().light.has_value());
    EXPECT_EQ(markers.back().kind, ViewportEntityMarkerKind::ReflectionProbe);
    EXPECT_FALSE(markers.back().light.has_value());
    EXPECT_FLOAT_EQ(markers.back().worldPosition.z, 1);
    const auto* hit = HitViewportEntityMarker(
        markers, {320, 240}, scene.CameraView().viewProjectionMatrix.TryInverse().Unwrap(),
        scene.imageRect);
    ASSERT_NE(hit, nullptr);
    EXPECT_EQ(hit->entityId, (core::SceneEntityId{2, 2}));
    const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> locked{{2, 2}};
    markers = ProjectViewportEntityMarkers(
        scene.sceneWorld, scene.CameraView().viewProjectionMatrix, scene.imageRect, 1, nullptr,
        &locked, previews, true, scene.camera.position);
    hit = HitViewportEntityMarker(markers, {320, 240},
                                  scene.CameraView().viewProjectionMatrix.TryInverse().Unwrap(),
                                  scene.imageRect);
    ASSERT_NE(hit, nullptr);
    EXPECT_EQ(hit->entityId, (core::SceneEntityId{2, 1}));
    markers = ProjectViewportEntityMarkers(
        scene.sceneWorld, scene.CameraView().viewProjectionMatrix, scene.imageRect, 1, &locked,
        nullptr, previews, true, scene.camera.position);
    ASSERT_EQ(markers.size(), 1U);
    EXPECT_EQ(markers[0].entityId, (core::SceneEntityId{2, 1}));
}

TEST(EditorViewportEntityMarkers, HomogeneousNearClipKeepsOnlyVisibleEdgeSegment) {
    const auto identity = math::float4x4::Identity();
    const dgui::Rect rect{{10, 20}, {210, 120}};
    const auto crossing = ProjectViewportEdge({-.5F, .5F, -.5F}, {.5F, .5F, .5F}, identity, rect);
    ASSERT_TRUE(crossing.has_value());
    EXPECT_FLOAT_EQ(crossing->first.x, 110);
    EXPECT_FLOAT_EQ(crossing->first.y, 95);
    EXPECT_FLOAT_EQ(crossing->second.x, 160);
    EXPECT_FLOAT_EQ(crossing->second.y, 95);
    EXPECT_FALSE(ProjectViewportEdge({0, 0, -1}, {0, 0, -.1F}, identity, rect).has_value());
    auto eyePlane = identity;
    eyePlane.m[3][3] = -1;
    EXPECT_FALSE(ProjectViewportEdge({}, {1, 0, 0}, eyePlane, rect).has_value());
}
} // namespace duct::editor

namespace duct::editor {
TEST(EditorViewportEntityMarkers, PreviewProjectionStaysInWorldSpaceForTurnedAndOrthographicViews) {
    const math::float3 center{1.2F, 2.4F, -3.1F};
    for (auto projection : {ViewportProjection::Perspective, ViewportProjection::Front}) {
        ViewportCameraState camera;
        camera.projection = projection;
        camera.position = {2, 3, 2};
        camera.yawRadians = .2F;
        camera.pitchRadians = -.12F;
        camera.orthographicHeight = 8;
        const auto view = BuildSceneCameraView(camera, 800, 600).Unwrap();
        const auto bounds = render::ReflectionProbePreviewBounds(center, view.viewProjectionMatrix,
                                                                 camera.position);
        ASSERT_TRUE(bounds);
        const auto point =
            view.viewProjectionMatrix * math::float4{center.x, center.y, center.z, 1};
        EXPECT_LT(bounds->x, point.x / point.w);
        EXPECT_GT(bounds->z, point.x / point.w);
        EXPECT_LT(bounds->y, point.y / point.w);
        EXPECT_GT(bounds->w, point.y / point.w);
        // Independent surface samples must fit the same logical NDC, including off-axis Y.
        for (int axis = 0; axis < 3; ++axis)
            for (float sign : {-1.0F, 1.0F}) {
                auto surface = center;
                if (axis == 0)
                    surface.x += .25F * sign;
                if (axis == 1)
                    surface.y += .25F * sign;
                if (axis == 2)
                    surface.z += .25F * sign;
                auto clip =
                    view.viewProjectionMatrix * math::float4{surface.x, surface.y, surface.z, 1};
                EXPECT_GE(clip.x / clip.w, bounds->x - 1e-5F);
                EXPECT_LE(clip.x / clip.w, bounds->z + 1e-5F);
                EXPECT_GE(clip.y / clip.w, bounds->y - 1e-5F);
                EXPECT_LE(clip.y / clip.w, bounds->w + 1e-5F);
            }
        PickerScene scene;
        const auto entity = scene.sceneWorld.CreateEntity().Unwrap();
        ASSERT_TRUE(scene.world.AddComponent<scene::ReflectionProbe>(entity).IsOk());
        ASSERT_TRUE(scene.sceneWorld.SetTransform(entity, {.position = center}).IsOk());
        scene.RebuildTransforms();
        const auto id = *scene.sceneWorld.GetSceneId(entity);
        const std::array ids{id};
        const dgui::Rect image{{20, 35}, {820, 635}};
        const auto markers =
            ProjectViewportEntityMarkers(scene.sceneWorld, view.viewProjectionMatrix, image, 1,
                                         nullptr, nullptr, ids, false, camera.position);
        ASSERT_EQ(markers.size(), 1U);
        const dgui::Vec2 screen{20 + (point.x / point.w + 1) * 400,
                                35 + (point.y / point.w + 1) * 300};
        const auto inverse = view.viewProjectionMatrix.TryInverse().Unwrap();
        const auto* hit = HitViewportEntityMarker(markers, screen, inverse, image);
        ASSERT_NE(hit, nullptr);
        EXPECT_EQ(hit->entityId, id);
        EXPECT_EQ(HitViewportEntityMarker(markers, {screen.x + 80, screen.y}, inverse, image),
                  nullptr);
        EXPECT_FALSE(render::ReflectionProbePreviewBounds(
            camera.position, view.viewProjectionMatrix, camera.position));
    }
}

TEST(EditorLargeScene, MeasureSponzaPicking) {
    const auto root = tests::ScopedEnvVar::GetEnv("DUCT_EDITOR_SCENE_BENCH_ROOT");
    if (!root)
        GTEST_SKIP() << "Set DUCT_EDITOR_SCENE_BENCH_ROOT to the isolated fixture root";
    PickerScene scene;
    ASSERT_TRUE(scene.vfs
                    .Mount({"/sponza",
                            std::filesystem::path(*root) / "NewSponza2022/Content/Sponza2022", 100})
                    .IsOk());
    std::size_t triangles = 0;
    for (const auto* name : {"Base", "Curtains", "Ivy", "Trees"}) {
        const std::string path = "/sponza/" + std::string{name} + ".ductmesh";
        const auto loaded = scene.resources.Load<MeshResource>(path);
        ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
        const auto& mesh = scene.resources.Get(loaded.Unwrap()).Unwrap().get();
        triangles += mesh.GetIndices().size() / 3;
        if (std::string_view(name) == "Base") {
            const auto& bounds = mesh.GetBoundingBox();
            const auto middle = math::Center(bounds);
            scene.camera.position = {middle.x, bounds.min.y + 5.0F, bounds.max.z + 2.0F};
            scene.camera.horizontalFovRadians = math::DegreesToRadians(45.0F);
        }
        const auto id = core::GenerateAssetIdV4();
        ASSERT_TRUE(
            scene.assets.RegisterAsset(id, path, Traits<MeshResource>::GetTypeHash()).IsOk());
        const auto entity = scene.SpawnCube({});
        scene.world.TryGetComponent<scene::MeshRenderer>(entity)->meshRef.assetId = id;
    }
    auto pick = [&](int index, bool requireHit) {
        const auto request =
            scene.MakeRequest({270.0F + (index % 10) * 10.0F, 215.0F + (index / 10) * 12.0F});
        const auto start = std::chrono::steady_clock::now();
        const auto result =
            scene.picker.Pick(request, scene.sceneWorld, scene.assets, scene.resources);
        const double ms =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
                .count();
        EXPECT_TRUE(result.IsOk()) << FormatError(result.GetError());
        if (requireHit && result.IsOk())
            EXPECT_TRUE(result.Unwrap().hit);
        return ms;
    };
    const auto first = pick(25, true);
    const auto phase = duct::tests::ScopedEnvVar::GetEnv("DUCT_EDITOR_SCENE_BENCH_PHASE");
    if (phase == "after")
        for (int i = 0; i < 50; ++i)
            (void)pick(i, false);
    std::array<double, 50> samples{};
    for (int i = 0; i < 50; ++i)
        samples[i] = pick(i, false);
    std::ranges::sort(samples);
    std::printf("pick triangles=%zu first_ms=%.6f p50_ms=%.6f p95_ms=%.6f\n", triangles, first,
                (samples[24] + samples[25]) * .5, samples[47]);
    if (phase == "after")
        EXPECT_LT((samples[24] + samples[25]) * .5, 1);
}
} // namespace duct::editor

namespace duct::editor {
TEST(EditorViewportEntityMarkers, ProjectionAndPickingAcrossProbeAndViewCounts) {
    const auto matrix = math::float4x4::Ortho(-2, 2, -1.5F, 1.5F, .1F, 10) *
                        math::float4x4::TryLookAt({0, 0, 5}, {0, 0, 0}, {0, 1, 0}).Unwrap();
    const auto inverse = matrix.TryInverse().Unwrap();
    for (const std::size_t count : {10U, 100U, 1000U}) {
        PickerScene scene;
        std::vector<core::SceneEntityId> requested;
        for (std::size_t index = 0; index < count; ++index) {
            auto entity = scene.sceneWorld.CreateEntity().Unwrap();
            ASSERT_TRUE(scene.world.AddComponent<scene::ReflectionProbe>(entity).IsOk());
            requested.push_back(*scene.sceneWorld.GetSceneId(entity));
        }
        scene.RebuildTransforms();
        for (const std::size_t views : {1U, 4U}) {
            std::vector<double> times;
            for (int sample = 0; sample < 30; ++sample) {
                const auto start = std::chrono::steady_clock::now();
                for (std::size_t view = 0; view < views; ++view) {
                    const auto markers =
                        ProjectViewportEntityMarkers(scene.sceneWorld, matrix, scene.imageRect, 1,
                                                     nullptr, nullptr, requested, false, {0, 0, 5});
                    ASSERT_EQ(markers.size(), count);
                    EXPECT_NE(
                        HitViewportEntityMarker(markers, {320, 240}, inverse, scene.imageRect),
                        nullptr);
                }
                times.push_back(std::chrono::duration<double, std::milli>(
                                    std::chrono::steady_clock::now() - start)
                                    .count());
            }
            std::sort(times.begin(), times.end());
            std::printf("[PROBE_PICK] probes=%zu views=%zu samples=30 medianMs=%.3f p99Ms=%.3f\n",
                        count, views, times[15], times[29]);
        }
    }
}
} // namespace duct::editor
