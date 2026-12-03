#include "editor_product_path_fixture.h"

#include "tests/unit/dgui/dgui_dock_test_support.h"

#include "editor-app/app/bootstrap/editor_project_paths.h"
#include "editor-app/app/bootstrap/editor_settings_session.h"
#include "editor-app/app/product/composition/editor_command_menus.h"
#include "editor-app/app/product/composition/editor_product_layout.h"
#include "editor-app/app/product/composition/editor_product_main_menu.h"
#include "editor-app/app/product/dispatch/editor_input_ownership.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_route.h"
#include "editor-app/app/product/dispatch/editor_scene_intent_dispatcher.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "editor-app/app/product/editor_product_surface.h"
#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/product/projection/editor_hierarchy_projector.h"
#include "editor-app/app/product/projection/editor_inspector_projector.h"
#include "editor-app/app/product/projection/editor_scene_controls_projector.h"
#include "editor-app/app/product/projection/editor_scene_projector.h"
#include "editor-app/app/workbench/command/editor_command_router.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workbench/editor_workbench.h"
#include "editor-app/app/workspace/editor_scene_pane_frame_context.h"
#include "editor-app/app/workspace/editor_scene_pane_providers.h"
#include "editor-app/app/workspace/editor_scene_workspace_layout_defaults.h"
#include "editor-app/app/workspace/editor_workspace_codec.h"
#include "editor-app/app/workspace/editor_workspace_session.h"
#include "tests/unit/editor_app/assets/editor_box_resource_test_support.h"

#include "engine/application/application_worlds.h"
#include "engine/application/engine_context.h"
#include "engine/application/event_routing.h"
#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/config/project_config.h"
#include "engine/core/math/projection.h"
#include "engine/core/profiler/profiler.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/platform/input.h"
#include "engine/platform/platform.h"
#include "engine/platform/timer.h"
#include "engine/platform/window.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_input_system.h"
#include "engine/ui/editor_framework/editor_services.h"
#include "engine/ui/editor_framework/viewport_navigation_tool.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "engine/ui/imgui_backend/imgui_platform_input.h"
#include "tests/shared/application/render_path_test_support.h"
#include "tests/shared/rendering/mock_rhi_device.h"
#include "tests/shared/temp_dir.h"
#include "tests/support/ui_layout_scale_test_support.h"
#include <algorithm>

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <functional>
#include <optional>
#include <ranges>
#include <string>
#include <thread>
#include <tuple>

namespace duct::editor::product_test {

TEST_F(EditorWorkbenchProductPathTest, SelectedVolumeBoundsReachTheRenderOutputWithThemeColor) {
    const auto entity = engine.sceneWorld->CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::IrradianceVolume>(entity).IsOk());
    ASSERT_TRUE(engine.sceneWorld->SetTransform(entity, {.scale = {2, 3, 4}}).IsOk());
    scene::ComputeWorldTransforms(world).OnUpdate();
    selectionToInstall = {*engine.sceneWorld->GetSceneId(entity)};
    RunFrame(true);
    ASSERT_EQ(preparedVolumeBounds.size(), 1U);
    EXPECT_EQ(preparedVolumeBounds[0].outputId, ViewportController::OutputId(0));
    ASSERT_EQ(preparedVolumeBounds[0].boxes.size(), 1U);
    const auto& box = preparedVolumeBounds[0].boxes[0];
    EXPECT_EQ(box.bounds.min, (math::float3{-1, -1.5F, -2}));
    EXPECT_EQ(box.bounds.max, (math::float3{1, 1.5F, 2}));
    auto color = ui_theme::TryColor(fixture.theme, ui_theme::ColorRole::SelectionOutline).Unwrap();
    color.w *= .4F;
    EXPECT_EQ(box.visibleColor, color);
    EXPECT_FLOAT_EQ(box.occludedColor.w, .1F);
    EXPECT_LT(box.occludedColor.x - box.occludedColor.z, color.x - color.z);
    EXPECT_FLOAT_EQ(box.lineWidthPixels, 1.0F);
    workbench.Domain().Viewport().SetIrradianceVolumesVisible(0, false);
    RunFrame(true);
    EXPECT_TRUE(preparedVolumeBounds[0].boxes.empty());
}

TEST_F(EditorWorkbenchProductPathTest, ReflectionVolumeBoundsUseDistinctOuterAndBlendColors) {
    const auto entity = engine.sceneWorld->CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::ReflectionProbe>(entity).IsOk());
    ASSERT_TRUE(engine.sceneWorld->SetTransform(entity, {.scale = {4, 6, 8}}).IsOk());
    scene::ComputeWorldTransforms(world).OnUpdate();
    selectionToInstall = {*engine.sceneWorld->GetSceneId(entity)};
    RunFrame(true);
    ASSERT_EQ(preparedVolumeBounds.size(), 1U);
    const auto& boxes = preparedVolumeBounds[0].boxes;
    ASSERT_EQ(boxes.size(), 2U);
    auto outer = ui_theme::TryColor(fixture.theme, ui_theme::ColorRole::SelectionOutline).Unwrap();
    auto blend = ui_theme::TryColor(fixture.theme, ui_theme::ColorRole::TextSecondary).Unwrap();
    outer.w *= .4F;
    blend.w *= .4F;
    EXPECT_EQ(boxes[0].visibleColor, outer);
    EXPECT_EQ(boxes[1].visibleColor, blend);
    EXPECT_FLOAT_EQ(boxes[1].occludedColor.x, blend.x);
    EXPECT_FLOAT_EQ(boxes[1].occludedColor.y, blend.y);
    EXPECT_FLOAT_EQ(boxes[1].occludedColor.z, blend.z);
    EXPECT_FLOAT_EQ(boxes[1].occludedColor.w, .1F);
    EXPECT_FLOAT_EQ(boxes[0].lineWidthPixels, 1.0F);
    EXPECT_FLOAT_EQ(boxes[1].lineWidthPixels, 1.0F);
}

TEST_F(EditorWorkbenchProductPathTest, LocalLightRangesUsePrimaryAndDoNotDependOnEnabled) {
    const auto point = sceneWorld.CreateEntity().Unwrap();
    const auto spot = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(
        world
            .AddComponent<scene::PointLight>(point, scene::PointLight{.range = 2, .enabled = false})
            .IsOk());
    ASSERT_TRUE(world.AddComponent<scene::SpotLight>(spot, scene::SpotLight{.range = 3}).IsOk());
    ASSERT_TRUE(sceneWorld.SetTransform(point, {.position = {1, 2, 0}, .scale = {2, 3, 4}}).IsOk());
    ASSERT_TRUE(sceneWorld.SetTransform(spot, {.position = {-1, 2, 0}}).IsOk());
    scene::ComputeWorldTransforms(world).OnUpdate();
    selectionToInstall = {*sceneWorld.GetSceneId(spot), *sceneWorld.GetSceneId(point)};
    RunFrame(true);
    ASSERT_EQ(preparedVolumeBounds.size(), 1U);
    const auto& pointRange = preparedVolumeBounds.front().segments;
    ASSERT_EQ(pointRange.size(), 192U);
    EXPECT_EQ(pointRange.front().start, (math::float3{3, 2, 0}));
    EXPECT_EQ(pointRange[63].end, pointRange.front().start);
    EXPECT_FLOAT_EQ(pointRange.front().visibleColor.w, .4F);
    EXPECT_FLOAT_EQ(pointRange.front().occludedColor.w, .1F);

    selectionToInstall = {*sceneWorld.GetSceneId(spot)};
    RunFrame(true);
    const auto& spotRange = preparedVolumeBounds.front().segments;
    ASSERT_EQ(spotRange.size(), 133U);
    EXPECT_EQ(spotRange.front().start, (math::float3{-1, 2, 0}));
    EXPECT_EQ(spotRange.front().end, (math::float3{-1, 2, 3}));
    EXPECT_NE(spotRange.back().visibleColor, spotRange.front().visibleColor);
    world.TryGetComponent<scene::SpotLight>(spot)->innerHalfAngle = 0;
    RunFrame(true);
    EXPECT_EQ(preparedVolumeBounds.front().segments.size(), 69U);
    world.TryGetComponent<scene::SpotLight>(spot)->range = 0;
    RunFrame(true);
    EXPECT_TRUE(preparedVolumeBounds.front().segments.empty());
}

TEST_F(EditorWorkbenchProductPathTest, QuickLightEnabledCommitsOneUndo) {
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::RectangleLight>(entity).IsOk());
    auto* light = world.TryGetComponent<scene::RectangleLight>(entity);
    ASSERT_TRUE(light->enabled);
    selectionToInstall = {*sceneWorld.GetSceneId(entity)};
    RunFrame(true);
    RunFrame(true, "editor.scene.quick.enabled");
    ASSERT_TRUE(observedTarget);
    const auto rect = *observedTarget;
    Click({rect.min.x + rect.Width() * 0.5F, rect.min.y + rect.Height() * 0.5F});
    SettleInput();
    EXPECT_FALSE(light->enabled);
    HistoryShortcut(platform::KeyCode::Z);
    EXPECT_TRUE(light->enabled);
    EXPECT_FALSE(canUndo);
}

TEST_F(EditorWorkbenchProductPathTest, QuickLightDragRollsBackWhenTheBarBecomesTooNarrow) {
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::RectangleLight>(entity).IsOk());
    ASSERT_TRUE(sceneWorld.SetName(entity, "Large rectangular emitter").IsOk());
    ASSERT_TRUE(workbench.Domain().SceneEdit().RequestTool(ToolId::Move).IsOk());
    const auto* light = world.TryGetComponent<scene::RectangleLight>(entity);
    const float initial = light->width;
    selectionToInstall = {*sceneWorld.GetSceneId(entity)};
    constexpr std::string_view field = "editor.scene.quick.width";
    RunFrame(true);
    RunFrame(true, field);
    ASSERT_TRUE(observedTarget);
    const auto rect = *observedTarget;
    const auto x = rect.min.x + rect.Width() * 0.5F;
    const auto y = rect.min.y + rect.Height() * 0.5F;
    const auto pointer = [&](platform::EventType type, float at) {
        platform::Event event;
        event.type = type;
        const platform::PointerEventPositionData pos{
            .local = {at, y}, .desktop = {at, y}, .hasLocal = true, .hasDesktop = true};
        if (type == platform::EventType::MouseMove) {
            event.data.mouseMove.position = pos;
        } else {
            event.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Left);
            event.data.mouseButton.position = pos;
        }
        Queue(event);
        RunFrame(true);
        RunFrame(true);
    };
    pointer(platform::EventType::MouseMove, x);
    pointer(platform::EventType::MouseButtonDown, x);
    pointer(platform::EventType::MouseMove, x + 24);
    ASSERT_GT(light->width, initial);
    auto placement = window->GetPlacement().Unwrap();
    placement.width = 800;
    ASSERT_TRUE(window->SetPlacement(placement).IsOk());
    RunFrame(true, field, false);
    EXPECT_FALSE(observedTarget);
    pointer(platform::EventType::MouseButtonUp, x + 24);
    EXPECT_FLOAT_EQ(light->width, initial);
    EXPECT_FALSE(canUndo);
}

TEST_F(EditorWorkbenchProductPathTest, QuickLightHidesForAmbiguousSelections) {
    const auto point = sceneWorld.CreateEntity().Unwrap();
    const auto empty = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::PointLight>(point).IsOk());
    constexpr std::string_view field = "editor.scene.quick.range";
    selectionToInstall = {*sceneWorld.GetSceneId(empty), *sceneWorld.GetSceneId(point)};
    RunFrame(true);
    RunFrame(true, field, false);
    EXPECT_FALSE(observedTarget);
    selectionToInstall = {*sceneWorld.GetSceneId(point)};
    RunFrame(true);
    RunFrame(true, field);
    ASSERT_TRUE(observedTarget);
    ASSERT_TRUE(world.AddComponent<scene::SpotLight>(point).IsOk());
    RunFrame(true, field, false);
    EXPECT_FALSE(observedTarget);
}

TEST_F(EditorWorkbenchProductPathTest, QuickLightFollowsTheLastToolRatherThanReservingFullWidth) {
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::RectangleLight>(entity).IsOk());
    selectionToInstall = {*sceneWorld.GetSceneId(entity)};
    RunFrame(true);
    RunFrame(true, "editor.context.scene.lock");
    ASSERT_TRUE(observedTarget);
    const float selectEnd = observedTarget->max.x;
    RunFrame(true, "editor.scene.quick.enabled");
    ASSERT_TRUE(observedTarget);
    const float selectEnabled = observedTarget->min.x;

    ASSERT_TRUE(workbench.Domain().SceneEdit().RequestTool(ToolId::Move).IsOk());
    RunFrame(true, "editor.context.scene.lock");
    ASSERT_TRUE(observedTarget);
    const float moveEnd = observedTarget->max.x;
    RunFrame(true, "editor.scene.quick.enabled");
    ASSERT_TRUE(observedTarget);
    EXPECT_GT(moveEnd, selectEnd);
    EXPECT_FLOAT_EQ(observedTarget->min.x - moveEnd, selectEnabled - selectEnd);
}

TEST_F(EditorWorkbenchProductPathTest, QuickMeshVisibilityDoesNotHideTheSelection) {
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::MeshRenderer>(entity).IsOk());
    const auto id = *sceneWorld.GetSceneId(entity);
    auto* mesh = world.TryGetComponent<scene::MeshRenderer>(entity);
    ASSERT_TRUE(mesh->visible);
    selectionToInstall = {id};
    RunFrame(true);
    RunFrame(true, "editor.scene.quick.visible");
    ASSERT_TRUE(observedTarget);
    const auto r = *observedTarget;
    Click({r.min.x + r.Width() * 0.5F, r.min.y + r.Height() * 0.5F});
    SettleInput();
    EXPECT_FALSE(mesh->visible);
    RunFrame(true, "editor.scene.quick.visible");
    EXPECT_TRUE(observedTarget);
    EXPECT_FALSE(workbench.Domain().SceneEdit().HiddenSceneIds().contains(id));
    HistoryShortcut(platform::KeyCode::Z);
    EXPECT_TRUE(mesh->visible);
    EXPECT_FALSE(canUndo);
}

TEST_F(EditorWorkbenchProductPathTest, QuickProbePriorityUsesIntegerEditing) {
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::ReflectionProbe>(entity).IsOk());
    const auto* probe = world.TryGetComponent<scene::ReflectionProbe>(entity);
    const auto initialPriority = probe->priority;
    selectionToInstall = {*sceneWorld.GetSceneId(entity)};
    RunFrame(true);
    RunFrame(true, "editor.scene.quick.priority");
    ASSERT_TRUE(observedTarget);
    const auto r = *observedTarget;
    Click({r.min.x + r.Width() * 0.5F, r.min.y + r.Height() * 0.5F});
    SettleInput();
    Text("12");
    Key(platform::KeyCode::Return, true);
    Key(platform::KeyCode::Return, false);
    SettleInput();
    EXPECT_EQ(probe->priority, 12);
    HistoryShortcut(platform::KeyCode::Z);
    EXPECT_EQ(probe->priority, initialPriority);
    EXPECT_FALSE(canUndo);
}

TEST_F(EditorWorkbenchProductPathTest, QuickVolumeSpacingEditsDoNotBakeAndUndoOnce) {
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::IrradianceVolume>(entity).IsOk());
    ASSERT_TRUE(sceneWorld.SetTransform(entity, {.scale = {20, 12, 8}}).IsOk());
    scene::ComputeWorldTransforms(world).OnUpdate();
    const auto* volume = world.TryGetComponent<scene::IrradianceVolume>(entity);
    const float initialSpacing = volume->spacing;
    selectionToInstall = {*sceneWorld.GetSceneId(entity)};
    RunFrame(true);
    RunFrame(true, "editor.scene.quick.spacing");
    ASSERT_TRUE(observedTarget);
    const auto rect = *observedTarget;
    Click({rect.min.x + rect.Width() * 0.5F, rect.min.y + rect.Height() * 0.5F});
    SettleInput();
    Text("1.25");
    Key(platform::KeyCode::Return, true);
    Key(platform::KeyCode::Return, false);
    SettleInput();
    EXPECT_FLOAT_EQ(volume->spacing, 1.25F);
    EXPECT_TRUE(volume->irradiance.IsNull());
    HistoryShortcut(platform::KeyCode::Z);
    EXPECT_FLOAT_EQ(volume->spacing, initialSpacing);
    EXPECT_FALSE(canUndo);
}

TEST_F(EditorWorkbenchProductPathTest, SelectedRectangleShowsItsUnscaledEmitterOutline) {
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    auto added = world.AddComponent<scene::RectangleLight>(
        entity, scene::RectangleLight{.width = 2, .height = 1, .enabled = false});
    ASSERT_TRUE(added.IsOk());
    const auto rotation = math::Quat::FromEuler(0, math::kPi / 2, 0);
    ASSERT_TRUE(
        sceneWorld
            .SetTransform(entity, {.position = {1, 2, 3}, .rotation = rotation, .scale = {3, 4, 5}})
            .IsOk());
    scene::ComputeWorldTransforms(world).OnUpdate();
    RunFrame(true);
    ASSERT_EQ(preparedVolumeBounds.size(), 1U);
    EXPECT_TRUE(preparedVolumeBounds.front().segments.empty());

    selectionToInstall = {*sceneWorld.GetSceneId(entity)};
    const auto checkOutline = [&](float halfWidth, float halfHeight) {
        RunFrame(true);
        const auto& edges = preparedVolumeBounds.front().segments;
        ASSERT_EQ(edges.size(), 4U);
        const std::array corners{
            math::float3{1, 2 - halfHeight, 3 + halfWidth},
            math::float3{1, 2 - halfHeight, 3 - halfWidth},
            math::float3{1, 2 + halfHeight, 3 - halfWidth},
            math::float3{1, 2 + halfHeight, 3 + halfWidth},
        };
        for (std::size_t i = 0; i < edges.size(); ++i) {
            EXPECT_NEAR(math::Distance(edges[i].start, corners[i]), 0, 1e-5F);
            EXPECT_EQ(edges[i].end, edges[(i + 1) % edges.size()].start);
        }
    };
    checkOutline(1, .5F);
    auto* light = world.TryGetComponent<scene::RectangleLight>(entity);
    ASSERT_NE(light, nullptr);
    std::swap(light->width, light->height);
    checkOutline(.5F, 1);
    workbench.Domain().Viewport().SetIconsVisible(0, false);
    RunFrame(true);
    EXPECT_TRUE(preparedVolumeBounds.front().segments.empty());
    workbench.Domain().Viewport().SetIconsVisible(0, true);
    light->width = 0;
    RunFrame(true);
    EXPECT_TRUE(preparedVolumeBounds.front().segments.empty());
}

class LocalLightGizmoTest : public EditorWorkbenchProductPathTest,
                            public ::testing::WithParamInterface<editor_documents::LocalLightKind> {
};

TEST_P(LocalLightGizmoTest, DragCancelsOnEscapeAndCommitsOnRelease) {
    viewportTextureAvailable = true;
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetTransform(entity, {}).IsOk());
    if (GetParam() == editor_documents::LocalLightKind::Rectangle) {
        ASSERT_TRUE(world.AddComponent<scene::RectangleLight>(entity).IsOk());
    } else {
        ASSERT_TRUE(world.AddComponent<scene::PointLight>(entity).IsOk());
    }
    const auto id = *sceneWorld.GetSceneId(entity);
    scene::ComputeWorldTransforms(world).OnUpdate();
    auto camera = workbench.Domain().Viewport().ActiveCamera();
    camera.position = {0, 0, 4};
    camera.yawRadians = camera.pitchRadians = 0;
    ASSERT_TRUE(workbench.Domain().Viewport().SetCamera(0, camera).IsOk());
    RunFrame(true);
    const auto& pane = workbench.Domain().Viewport().Pane(0);
    ASSERT_TRUE(pane);
    const auto viewport = pane->geometry.imageRect;
    const dgui::Vec2 center{(viewport.min.x + viewport.max.x) * .5F,
                            (viewport.min.y + viewport.max.y) * .5F};
    Click(center);
    SettleInput();
    ASSERT_EQ(workbench.SnapshotSelectedSceneEntities().Unwrap(),
              (std::vector<core::SceneEntityId>{id}));
    Key(platform::KeyCode::W, true);
    Key(platform::KeyCode::W, false);
    SettleInput();
    ASSERT_EQ(activeToolName, "translate");
    const auto sendPointer = [&](platform::EventType type, float x) {
        platform::Event event;
        event.type = type;
        const platform::PointerEventPositionData pos{
            .local = {x, center.y}, .desktop = {x, center.y}, .hasLocal = true, .hasDesktop = true};
        if (type == platform::EventType::MouseMove) {
            event.data.mouseMove.position = pos;
        } else {
            event.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Left);
            event.data.mouseButton.position = pos;
        }
        Queue(event);
        RunFrame(true);
        RunFrame(true);
    };
    const auto& tools = workbench.Domain().Tools();
    float grip = center.x + 30;
    for (; grip <= center.x + 100; grip += 5) {
        sendPointer(platform::EventType::MouseMove, grip);
        if (tools.ViewportGizmoClaim().hovered)
            break;
    }
    ASSERT_TRUE(tools.ViewportGizmoClaim().hovered);
    sendPointer(platform::EventType::MouseButtonDown, grip);
    sendPointer(platform::EventType::MouseMove, grip + 49);
    const auto* pose = world.TryGetComponent<scene::Transform>(entity);
    ASSERT_NE(pose, nullptr);
    ASSERT_GT(std::abs(pose->position.x), 0.01F);
    ASSERT_TRUE(workbench.Domain().SceneEdit().HasActiveInteraction());
    Key(platform::KeyCode::Escape, true);
    Key(platform::KeyCode::Escape, false);
    SettleInput();
    EXPECT_EQ(pose->position, (math::float3{}));
    EXPECT_FALSE(workbench.Domain().SceneEdit().HasActiveInteraction());
    sendPointer(platform::EventType::MouseButtonUp, grip + 49);
    EXPECT_EQ(pose->position, (math::float3{}));
    EXPECT_FALSE(canUndo);
    sendPointer(platform::EventType::MouseMove, grip);
    sendPointer(platform::EventType::MouseButtonDown, grip);
    sendPointer(platform::EventType::MouseMove, grip + 49);
    sendPointer(platform::EventType::MouseButtonUp, grip + 49);
    ASSERT_GT(std::abs(pose->position.x), .01F);
    EXPECT_TRUE(canUndo);
    EXPECT_FALSE(workbench.Domain().SceneEdit().HasActiveInteraction());
}

TEST_F(EditorWorkbenchProductPathTest, HierarchyTextEditingSuppressesSceneClipboardActions) {
    const auto entity = BeginHierarchyRename();
    SettleInput();
    ASSERT_NE(GImGui->InputTextState.ID, 0U);
    for (const auto key :
         {platform::KeyCode::C, platform::KeyCode::V, platform::KeyCode::X, platform::KeyCode::D}) {
        HistoryShortcut(key);
        EXPECT_EQ(sceneWorld.EntityCount(), 1U);
        EXPECT_EQ(sceneWorld.GetName(entity), "Original");
        EXPECT_FALSE(canUndo);
    }
    Key(platform::KeyCode::Escape, true);
    Key(platform::KeyCode::Escape, false);
    SettleInput();
}

TEST_F(EditorWorkbenchProductPathTest, RightClickDeadZonePreservesCameraYawAndPitch) {
    RunFrame(true);
    const auto before = std::get<render_runtime::ViewExternalCamera>(preparedViews[0].camera).view;
    Navigate(true);
    SettleInput();
    platform::Event motion;
    motion.type = platform::EventType::MouseMove;
    motion.data.mouseMove.dx = 1.8F;
    motion.data.mouseMove.dy = 2.4F; // Length is 3 logical px.
    Queue(motion);
    SettleInput();
    Navigate(false);
    SettleInput();
    const auto after = std::get<render_runtime::ViewExternalCamera>(preparedViews[0].camera).view;
    for (const auto& camera : {before, after}) {
        // Recover yaw/pitch from the public camera view; the default camera faces -Z.
        const auto inverse = camera.viewMatrix.TryInverse().Unwrap();
        EXPECT_NEAR(std::atan2(inverse.m[0][2], inverse.m[2][2]), 0.0F, 1.0e-6F);
        EXPECT_NEAR(std::asin(-inverse.m[1][2]), 0.0F, 1.0e-6F);
    }
}

TEST_F(EditorWorkbenchProductPathTest, HierarchyF2DefersQueuedTextAndCommitsUndoableTrimmedName) {
    const auto entity = BeginHierarchyRename();
    Text("  Lamp  ");
    SettleInput();
    ASSERT_NE(GImGui->ActiveId, 0U);
    EXPECT_EQ(GImGui->InputTextState.ID, GImGui->ActiveId);
    EXPECT_EQ(sceneWorld.GetName(entity), "Original");
    Key(platform::KeyCode::Return, true);
    Key(platform::KeyCode::Return, false);
    SettleInput();
    EXPECT_EQ(sceneWorld.GetName(entity), "Lamp");
    HistoryShortcut(platform::KeyCode::Z);
    EXPECT_EQ(sceneWorld.GetName(entity), "Original");
    HistoryShortcut(platform::KeyCode::Y);
    EXPECT_EQ(sceneWorld.GetName(entity), "Lamp");
}

class HierarchyNativeNoChangeTest
    : public EditorWorkbenchProductPathTest,
      public ::testing::WithParamInterface<std::pair<std::string, bool>> {};
TEST_P(HierarchyNativeNoChangeTest, NativeFinishDoesNotRenameOrCreateUndoStep) {
    const auto entity = BeginHierarchyRename();
    const auto& [draft, cancel] = GetParam();
    Text(draft);
    SettleInput();
    const auto finish = cancel ? platform::KeyCode::Escape : platform::KeyCode::Return;
    Key(finish, true);
    Key(finish, false);
    SettleInput();
    EXPECT_EQ(sceneWorld.GetName(entity), "Original");
    EXPECT_FALSE(canUndo);
}

TEST_F(EditorWorkbenchProductPathTest, OutlineSnapshotContainsWholeSelection) {
    RunFrame(true);
    const auto a = sceneWorld.CreateEntity().Unwrap();
    const auto b = sceneWorld.CreateEntity().Unwrap();
    selectionToInstall = {*sceneWorld.GetSceneId(a), *sceneWorld.GetSceneId(b)};
    RunFrame(true);
    const auto selected = workbench.SnapshotSelectedSceneEntities();
    ASSERT_TRUE(selected.IsOk());
    EXPECT_EQ(selected.Unwrap(), (std::vector<core::SceneEntityId>{*sceneWorld.GetSceneId(a),
                                                                   *sceneWorld.GetSceneId(b)}));
}

TEST_F(EditorWorkbenchProductPathTest, HideShortcutPublishesHiddenSubtreeForRenderRequest) {
    RunFrame(true);
    const auto viewport = ContentRect("editor.viewport");
    ASSERT_GT(viewport.Width(), 0);
    Click({viewport.min.x + 20, viewport.min.y + 35});
    SettleInput();
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto id = *sceneWorld.GetSceneId(entity);
    selectionToInstall = {id};
    RunFrame(true);
    const auto child = sceneWorld.CreateEntity().Unwrap();
    const auto childId = *sceneWorld.GetSceneId(child);
    ASSERT_TRUE(sceneWorld.SetParent(child, entity).IsOk());
    Key(platform::KeyCode::H, true);
    Key(platform::KeyCode::H, false);
    SettleInput();
    const auto hidden = workbench.SnapshotHiddenSceneEntities();
    ASSERT_TRUE(hidden.IsOk());
    EXPECT_EQ(hidden.Unwrap().size(), 2U);
    EXPECT_TRUE(std::ranges::find(hidden.Unwrap(), id) != hidden.Unwrap().end());
    EXPECT_TRUE(std::ranges::find(hidden.Unwrap(), childId) != hidden.Unwrap().end());
    const auto selected = workbench.SnapshotSelectedSceneEntities();
    ASSERT_TRUE(selected.IsOk());
    EXPECT_TRUE(selected.Unwrap().empty());
}

TEST_F(EditorWorkbenchProductPathTest, DeleteAndPaneClickReachOnlyTheOriginalDomainInSourceOrder) {
    for (const bool clickFirst : {false, true}) {
        SCOPED_TRACE(clickFirst);
        RunFrame(true);
        const auto browser = ContentRect("scene.asset_browser");
        ASSERT_GT(browser.Width(), 0);
        Click({browser.min.x + 300, browser.min.y + 100});
        for (int i = 0; i < 6; ++i)
            RunFrame(true);
        const auto viewport = ContentRect("editor.viewport");
        ASSERT_GT(viewport.Width(), 0);
        Click({viewport.min.x + 20, viewport.min.y + 35});
        for (int i = 0; i < 6; ++i)
            RunFrame(true);
        const auto selected = workbench.SnapshotSelectedSceneEntities();
        ASSERT_TRUE(selected.IsOk());
        // Install a scene selection through the public services, independently of Pane focus.
        const auto entity = sceneWorld.CreateEntity().Unwrap();
        ASSERT_TRUE(sceneWorld.SetName(entity, "Input Cube").IsOk());
        const auto id = *sceneWorld.GetSceneId(entity);
        selectionToInstall = {id};
        RunFrame(true);
        RunFrame(true);
        const auto assets = ContentRect("scene.asset_browser");
        ASSERT_GT(assets.Width(), 0);
        platform::Event key;
        key.type = platform::EventType::KeyDown;
        key.data.key.key = static_cast<int>(platform::KeyCode::Delete);
        if (clickFirst)
            Click({assets.max.x - 10, assets.max.y - 10});
        Queue(key);
        key.type = platform::EventType::KeyUp;
        Queue(key);
        if (!clickFirst)
            Click({assets.max.x - 10, assets.max.y - 10});
        for (int i = 0; i < 12; ++i)
            RunFrame(true);
        EXPECT_EQ(sceneWorld.FindBySceneId(id).has_value(), clickFirst);
        if (clickFirst) {
            EXPECT_FALSE(GImGui->OpenPopupStack.empty());
            key.type = platform::EventType::KeyDown;
            key.data.key.key = static_cast<int>(platform::KeyCode::Escape);
            Queue(key);
            key.type = platform::EventType::KeyUp;
            Queue(key);
            for (int i = 0; i < 6; ++i)
                RunFrame(true);
            EXPECT_TRUE(GImGui->OpenPopupStack.empty());
            EXPECT_TRUE(sceneWorld.FindBySceneId(id));
            EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Meshes"));
            key.type = platform::EventType::KeyDown;
            key.data.key.key = static_cast<int>(platform::KeyCode::Delete);
            Queue(key);
            key.type = platform::EventType::KeyUp;
            Queue(key);
            for (int i = 0; i < 6; ++i)
                RunFrame(true);
            ASSERT_FALSE(GImGui->OpenPopupStack.empty());
            key.type = platform::EventType::KeyDown;
            key.data.key.key = static_cast<int>(platform::KeyCode::Return);
            Queue(key);
            key.type = platform::EventType::KeyUp;
            Queue(key);
            for (int i = 0; i < 8; ++i)
                RunFrame(true);
            // This destructive dialog requires its explicit Delete button. Enter stays in
            // the popup and must not open the folder or affect the scene underneath it.
            ASSERT_FALSE(GImGui->OpenPopupStack.empty());
            EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Meshes"));
            EXPECT_TRUE(sceneWorld.FindBySceneId(id));
            const auto* popup = GImGui->OpenPopupStack.back().Window;
            ASSERT_NE(popup, nullptr);
            Click({popup->Pos.x + popup->Size.x - 64, popup->Pos.y + popup->Size.y - 30});
            for (int i = 0; i < 8; ++i)
                RunFrame(true);
            EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "Meshes"));
            EXPECT_TRUE(sceneWorld.FindBySceneId(id));
        } else {
            EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Meshes"));
        }
    }
}

TEST_F(EditorWorkbenchProductPathTest, NativeDeleteAndUndoRestoreTheEntireSelection) {
    RunFrame(true);
    const auto viewport = ContentRect("editor.viewport");
    ASSERT_GT(viewport.Width(), 0);
    Click({viewport.min.x + 20, viewport.min.y + 35});
    SettleInput();
    const auto a = sceneWorld.CreateEntity().Unwrap();
    const auto b = sceneWorld.CreateEntity().Unwrap();
    const auto aId = *sceneWorld.GetSceneId(a);
    const auto bId = *sceneWorld.GetSceneId(b);
    selectionToInstall = {aId, bId};
    RunFrame(true);
    RunFrame(true);
    Key(platform::KeyCode::Delete, true);
    Key(platform::KeyCode::Delete, false);
    SettleInput();
    ASSERT_EQ(sceneWorld.EntityCount(), 0U);
    EXPECT_FALSE(sceneWorld.FindBySceneId(aId).has_value());
    EXPECT_FALSE(sceneWorld.FindBySceneId(bId).has_value());
    platform::Event undo;
    undo.type = platform::EventType::KeyDown;
    undo.data.key.key = static_cast<int>(platform::KeyCode::Z);
    undo.data.key.modifiers = platform::KeyModifierFlags{} | platform::KeyModifier::Ctrl;
    Queue(undo);
    undo.type = platform::EventType::KeyUp;
    Queue(undo);
    SettleInput();
    EXPECT_EQ(sceneWorld.EntityCount(), 2U);
    EXPECT_TRUE(sceneWorld.FindBySceneId(aId).has_value());
    EXPECT_TRUE(sceneWorld.FindBySceneId(bId).has_value());
}

TEST_F(EditorWorkbenchProductPathTest, KeepsOneWorkspaceAcrossUiRuntimeResetAndFrameAbort) {
    RunFrame(true);
    dguiRuntime.Reset();
    ASSERT_TRUE(workbench.LoadWorkspaceIfNeeded(*window, kTestPaneTabHeight).IsOk());
    RunFrame(false);
    EXPECT_TRUE(workbench.UiScale().IsOk());
}

TEST_F(EditorWorkbenchProductPathTest, UnchangedViewportDoesNotWriteWorkspaceOnShutdown) {
    RunFrame(true);
    RunFrame(true);
    const auto resolved = ResolveUserProjectWorkspacePath(project.id);
    ASSERT_TRUE(resolved.IsOk());
    const auto path = resolved.Unwrap();
    ASSERT_FALSE(std::filesystem::exists(path));
    workbench.Shutdown(engine, WorkbenchShutdownPolicy::PersistUserState);
    workbenchInitialized = false;
    EXPECT_FALSE(std::filesystem::exists(path));
}

struct WheelBatchCase {
    bool crossView;
    bool captured;
    int firstSteps;
    int secondSteps;
};

class EditorViewportWheelBatch : public EditorWorkbenchProductPathTest,
                                 public ::testing::WithParamInterface<WheelBatchCase> {};

TEST_P(EditorViewportWheelBatch, NativeBatchPreservesEachWheelTargetAndCapture) {
    viewportTextureAvailable = true;
    RunFrame(true);
    const auto clickTarget = [&](std::string_view id) {
        RunFrame(true, id);
        ASSERT_TRUE(observedTarget);
        Click({(observedTarget->min.x + observedTarget->max.x) * 0.5F,
               (observedTarget->min.y + observedTarget->max.y) * 0.5F});
        SettleInput();
    };
    clickTarget("editor.scene_viewport.layout");
    clickTarget("editor.scene_viewport.layout.popup.option.TwoColumns");
    clickTarget("editor.scene_viewport.projection.0");
    clickTarget("editor.scene_viewport.projection.0.popup.option.Top");
    clickTarget("editor.scene_viewport.projection.1");
    clickTarget("editor.scene_viewport.projection.1.popup.option.Front");
    ASSERT_FALSE(HasFatalFailure());
    const auto viewport = ContentRect("editor.viewport");
    const dgui::Vec2 a{viewport.min.x + viewport.Width() * 0.25F,
                       viewport.min.y + viewport.Height() * 0.5F};
    const dgui::Vec2 b{viewport.min.x + viewport.Width() * 0.75F, a.y};
    if (GetParam().captured) {
        platform::Event press;
        press.type = platform::EventType::MouseButtonDown;
        press.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Right);
        press.data.mouseButton.position = {
            .local = {a.x, a.y}, .desktop = {a.x, a.y}, .hasLocal = true, .hasDesktop = true};
        Queue(press);
        RunFrame(true);
    }
    const auto heights = [&]() {
        const auto& views = preparedViews;
        EXPECT_EQ(views.size(), 2U);
        return std::array{
            2.0F / std::abs(std::get<render_runtime::ViewExternalCamera>(views[0].camera)
                                .view.projectionMatrix.m[1][1]),
            2.0F / std::abs(std::get<render_runtime::ViewExternalCamera>(views[1].camera)
                                .view.projectionMatrix.m[1][1])};
    };
    const auto before = heights();
    platform::Event wheel;
    wheel.type = platform::EventType::MouseWheel;
    wheel.data.mouseWheel.dy = 1;
    wheel.data.mouseWheel.position = {
        .local = {a.x, a.y}, .desktop = {a.x, a.y}, .hasLocal = true, .hasDesktop = true};
    Queue(wheel);
    if (GetParam().crossView) {
        platform::Event move;
        move.type = platform::EventType::MouseMove;
        move.data.mouseMove.position = {
            .local = {b.x, b.y}, .desktop = {b.x, b.y}, .hasLocal = true, .hasDesktop = true};
        Queue(move);
        wheel.data.mouseWheel.position = move.data.mouseMove.position;
    }
    Queue(wheel);
    // TakeInputBatch keeps Wheel/Move/Wheel together; no intervening click boundary.
    RunFrame(true);
    const auto after = heights();
    const float factor = settings.Settings().viewportCamera.speedAdjustFactor;
    EXPECT_NEAR(after[0], before[0] * std::pow(factor, -GetParam().firstSteps), 0.0001F);
    EXPECT_NEAR(after[1], before[1] * std::pow(factor, -GetParam().secondSteps), 0.0001F);
}

TEST_F(EditorWorkbenchProductPathTest, SplitterWheelAndRightPressCannotNavigateOrOpenContext) {
    viewportTextureAvailable = true;
    RunFrame(true);
    const auto clickTarget = [&](std::string_view id) {
        RunFrame(true, id);
        ASSERT_TRUE(observedTarget);
        Click({(observedTarget->min.x + observedTarget->max.x) * 0.5F,
               (observedTarget->min.y + observedTarget->max.y) * 0.5F});
        SettleInput();
    };
    clickTarget("editor.scene_viewport.layout");
    clickTarget("editor.scene_viewport.layout.popup.option.TwoColumns");
    const auto viewport = ContentRect("editor.viewport");
    const dgui::Vec2 divider{(viewport.min.x + viewport.max.x) * 0.5F,
                             viewport.min.y + viewport.Height() * 0.6F};
    const auto before = preparedViews;
    platform::Event event;
    event.type = platform::EventType::MouseWheel;
    event.data.mouseWheel.dy = 2;
    event.data.mouseWheel.position = {.local = {divider.x, divider.y},
                                      .desktop = {divider.x, divider.y},
                                      .hasLocal = true,
                                      .hasDesktop = true};
    Queue(event);
    RunFrame(true);
    event.type = platform::EventType::MouseButtonDown;
    event.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Right);
    event.data.mouseButton.position = {.local = {divider.x, divider.y},
                                       .desktop = {divider.x, divider.y},
                                       .hasLocal = true,
                                       .hasDesktop = true};
    Queue(event);
    RunFrame(true);
    Key(platform::KeyCode::W, true);
    RunFrame(true);
    Key(platform::KeyCode::W, false);
    event.type = platform::EventType::MouseButtonUp;
    Queue(event);
    SettleInput();
    const auto after = preparedViews;
    ASSERT_EQ(after.size(), before.size());
    for (std::size_t slot = 0; slot < after.size(); ++slot)
        EXPECT_EQ(
            std::get<render_runtime::ViewExternalCamera>(after[slot].camera).view.cameraPosition,
            std::get<render_runtime::ViewExternalCamera>(before[slot].camera).view.cameraPosition);
    EXPECT_TRUE(GImGui->OpenPopupStack.empty());
}

TEST_F(EditorWorkbenchProductPathTest, SplitterReleaseAndCancellationRestoreSceneInput) {
    viewportTextureAvailable = true;
    RunFrame(true);
    const auto clickTarget = [&](std::string_view id) {
        RunFrame(true, id);
        ASSERT_TRUE(observedTarget);
        Click({(observedTarget->min.x + observedTarget->max.x) * 0.5F,
               (observedTarget->min.y + observedTarget->max.y) * 0.5F});
        SettleInput();
    };
    clickTarget("editor.scene_viewport.layout");
    clickTarget("editor.scene_viewport.layout.popup.option.TwoColumns");
    const auto viewport = ContentRect("editor.viewport");
    const dgui::Vec2 divider{(viewport.min.x + viewport.max.x) * 0.5F,
                             viewport.min.y + viewport.Height() * 0.6F};
    platform::Event move;
    move.type = platform::EventType::MouseMove;
    move.data.mouseMove.position = {.local = {divider.x, divider.y},
                                    .desktop = {divider.x, divider.y},
                                    .hasLocal = true,
                                    .hasDesktop = true};
    const auto press = [&](bool down) {
        platform::Event event;
        event.type =
            down ? platform::EventType::MouseButtonDown : platform::EventType::MouseButtonUp;
        event.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Left);
        event.data.mouseButton.position = move.data.mouseMove.position;
        Queue(event);
        RunFrame(true);
    };
    Queue(move);
    RunFrame(true);
    press(true);
    press(false);

    // Start navigation immediately, before another Draw can replace the release-frame geometry.
    const auto before = CameraPosition();
    Navigate(true);
    Key(platform::KeyCode::W, true);
    RunFrame(true);
    RunFrame(true);
    EXPECT_NE(CameraPosition(), before);
    Navigate(false);
    Key(platform::KeyCode::W, false);
    SettleInput();

    // Start a fresh press after the native double-click interval.
    SettleInput();
    Queue(move);
    RunFrame(true);
    press(true);
    ASSERT_EQ(GImGui->MouseCursor, ImGuiMouseCursor_ResizeEW);
    Key(platform::KeyCode::Escape, true);
    RunFrame(true);
    Key(platform::KeyCode::Escape, false);
    RunFrame(true);
    move.data.mouseMove.position = {.local = {viewport.min.x + 40, viewport.min.y + 100},
                                    .desktop = {viewport.min.x + 40, viewport.min.y + 100},
                                    .hasLocal = true,
                                    .hasDesktop = true};
    Queue(move);
    RunFrame(true);
    ASSERT_EQ(GImGui->IO.MousePos.x, move.data.mouseMove.position.local.x);
    ASSERT_EQ(GImGui->IO.MousePos.y, move.data.mouseMove.position.local.y);
    EXPECT_EQ(GImGui->MouseCursor, ImGuiMouseCursor_Arrow);
    press(false);
    SettleInput();
}

TEST_F(EditorWorkbenchProductPathTest,
       ChangedViewportIsSavedAndReloadRespectsSchemaWithoutRewrite) {
    RunFrame(true);
    const auto before = CameraPosition();
    Navigate(true);
    Key(platform::KeyCode::W, true);
    RunFrame(true);
    RunFrame(true);
    Navigate(false);
    Key(platform::KeyCode::W, false);
    SettleInput();
    const auto changed = CameraPosition();
    ASSERT_NE(changed, before);

    const auto path = ResolveUserProjectWorkspacePath(project.id).Unwrap();
    ASSERT_FALSE(std::filesystem::exists(path));
    workbench.Shutdown(engine, WorkbenchShutdownPolicy::PersistUserState);
    workbenchInitialized = false;
    ASSERT_TRUE(std::filesystem::is_regular_file(path));

    ScenePaneFrameContext frameContext;
    PaneRegistry registry;
    ASSERT_TRUE(RegisterScenePanes(registry, frameContext).IsOk());
    auto frozen = registry.Freeze().Unwrap();
    const auto layout = ResolveProductLayout(1280, 720, duct::test::MakeLayoutScale()).Unwrap();
    auto saved =
        workspace::Load(path, {.paneRegistry = frozen,
                               .workspaceRect = layout.workspace,
                               .viewportSizeContract = layout.viewportSizeContract,
                               .splitterThickness = layout.workspaceMetrics.splitterThickness,
                               .paneTabHeight = kTestPaneTabHeight,
                               .uiScale = duct::test::MakeLayoutScale()});
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap().viewport.cameras[0].position, changed);

    // A sentinel timestamp detects atomic replacement without sleeps or clock-resolution guesses.
    const auto sentinel = std::filesystem::last_write_time(path) - std::chrono::hours(24);
    std::filesystem::last_write_time(path, sentinel);
    ASSERT_EQ(std::filesystem::last_write_time(path), sentinel);
    Workbench reopened;
    ASSERT_TRUE(reopened.Initialize(engine, {.settings = &settings}).IsOk());
    ASSERT_TRUE(reopened.LoadWorkspaceIfNeeded(*window, kTestPaneTabHeight).IsOk());
    auto restored = PrepareViews(reopened);
    ASSERT_TRUE(restored.IsOk());
    EXPECT_EQ(std::get<render_runtime::ViewExternalCamera>(restored.Unwrap()[0].camera)
                  .view.cameraPosition,
              changed);
    reopened.Shutdown(engine, WorkbenchShutdownPolicy::PersistUserState);
    EXPECT_EQ(std::filesystem::last_write_time(path), sentinel);

    // A current-schema file without explicit focus must take the product's default-load path.
    auto missingFocus = workspace::Encode(saved.Unwrap(), frozen).Unwrap();
    const auto focusField = missingFocus.find("\"focusDistance\"");
    ASSERT_NE(focusField, std::string::npos);
    const auto fieldBegin = missingFocus.rfind(',', focusField);
    const auto fieldEnd = missingFocus.find('\n', focusField);
    ASSERT_NE(fieldBegin, std::string::npos);
    ASSERT_NE(fieldEnd, std::string::npos);
    missingFocus.erase(fieldBegin, fieldEnd - fieldBegin);
    {
        std::ofstream file(path, std::ios::trunc);
        file << missingFocus;
        ASSERT_TRUE(file.good());
    }
    Workbench defaulted;
    ASSERT_TRUE(defaulted.Initialize(engine, {.settings = &settings}).IsOk());
    ASSERT_TRUE(defaulted.LoadWorkspaceIfNeeded(*window, kTestPaneTabHeight).IsOk());
    const auto defaultViews = PrepareViews(defaulted);
    ASSERT_TRUE(defaultViews.IsOk());
    ASSERT_EQ(defaultViews.Unwrap().size(), 1U);
    EXPECT_EQ(std::get<render_runtime::ViewExternalCamera>(defaultViews.Unwrap()[0].camera)
                  .view.cameraPosition,
              ViewportCameraState{}.position);
    defaulted.Shutdown(engine, WorkbenchShutdownPolicy::PersistUserState);
    std::ifstream retained(path);
    EXPECT_EQ((std::string{std::istreambuf_iterator<char>(retained), {}}), missingFocus);
    retained.close();
    std::filesystem::remove(path);
    std::filesystem::remove(path.parent_path());
}

TEST_F(EditorWorkbenchProductPathTest, FocusLossCancelsTabGhostAndDoesNotReplayTheDrag) {
    RunFrame(true);
    dgui::Rect tab;
    for (const auto& observation : dguiRuntime.InputObservations()) {
        if (observation.scope == "scene.asset_browser" &&
            (tab.Width() == 0 || observation.rect.Height() < tab.Height()))
            tab = observation.rect;
    }
    ASSERT_GT(tab.Width(), 0);
    platform::Event down;
    down.type = platform::EventType::MouseButtonDown;
    down.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Left);
    down.data.mouseButton.position = {.local = {tab.min.x + 10, tab.min.y + 5},
                                      .desktop = {tab.min.x + 10, tab.min.y + 5},
                                      .hasLocal = true,
                                      .hasDesktop = true};
    Queue(down);
    RunFrame(true);
    platform::Event move;
    move.type = platform::EventType::MouseMove;
    move.data.mouseMove.position = {.local = {tab.min.x + 100, tab.min.y - 60},
                                    .desktop = {tab.min.x + 100, tab.min.y - 60},
                                    .hasLocal = true,
                                    .hasDesktop = true};
    Queue(move);
    RunFrame(true);
    RunFrame(true);
    const auto ghostActive = [] {
        for (const auto* nativeWindow : GImGui->Windows) {
            if (nativeWindow->Active &&
                std::string_view(nativeWindow->Name).starts_with("Pointer Preview"))
                return true;
        }
        return false;
    };
    ASSERT_TRUE(ghostActive());
    platform::Event focus;
    focus.type = platform::EventType::WindowFocus;
    focus.data.windowFocus.gained = false;
    Queue(focus);
    RunFrame(true);
    EXPECT_FALSE(ghostActive());
    EXPECT_FALSE(ImGui::IsMousePosValid());
    focus.data.windowFocus.gained = true;
    Queue(focus);
    Queue(move);
    RunFrame(true);
    RunFrame(true);
    EXPECT_FALSE(ghostActive());
}

TEST_F(EditorWorkbenchProductPathTest, PaneTabFocusBeforeDeleteRoutesToTheFolderSelection) {
    RunFrame(true);
    const auto browser = ContentRect("scene.asset_browser");
    ASSERT_GT(browser.Width(), 0);
    Click({browser.min.x + 300, browser.min.y + 100});
    for (int i = 0; i < 6; ++i)
        RunFrame(true);
    const auto viewport = ContentRect("editor.viewport");
    Click({viewport.min.x + 20, viewport.min.y + 35});
    for (int i = 0; i < 6; ++i)
        RunFrame(true);
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto id = *sceneWorld.GetSceneId(entity);
    selectionToInstall = {id};
    RunFrame(true);
    RunFrame(true);
    dgui::Rect tab;
    for (const auto& observation : dguiRuntime.InputObservations()) {
        if (observation.scope == "scene.asset_browser" &&
            (tab.Width() == 0 || observation.rect.Height() < tab.Height()))
            tab = observation.rect;
    }
    ASSERT_GT(tab.Width(), 0);
    Click({tab.min.x + 10, tab.min.y + 5});
    platform::Event key;
    key.type = platform::EventType::KeyDown;
    key.data.key.key = static_cast<int>(platform::KeyCode::Delete);
    Queue(key);
    key.type = platform::EventType::KeyUp;
    Queue(key);
    for (int i = 0; i < 12; ++i)
        RunFrame(true);
    EXPECT_TRUE(sceneWorld.FindBySceneId(id));
    EXPECT_FALSE(GImGui->OpenPopupStack.empty());
    EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Meshes"));
}

TEST_F(EditorWorkbenchProductPathTest, FolderRenameTakesQueuedDeleteBeforeOtherDomainActions) {
    RunFrame(true);
    const auto browser = ContentRect("scene.asset_browser");
    ASSERT_GT(browser.Width(), 0);
    Click({browser.min.x + 300, browser.min.y + 100});
    for (int i = 0; i < 6; ++i)
        RunFrame(true);
    platform::Event key;
    key.type = platform::EventType::KeyDown;
    key.data.key.key = static_cast<int>(platform::KeyCode::F2);
    Queue(key);
    key.type = platform::EventType::KeyUp;
    Queue(key);
    key.type = platform::EventType::KeyDown;
    key.data.key.key = static_cast<int>(platform::KeyCode::Delete);
    Queue(key);
    key.type = platform::EventType::KeyUp;
    Queue(key);
    for (int i = 0; i < 5; ++i)
        RunFrame(true);
    EXPECT_TRUE(GImGui->OpenPopupStack.empty());
    ASSERT_NE(GImGui->ActiveId, 0U);
    EXPECT_EQ(GImGui->InputTextState.ID, GImGui->ActiveId);
    EXPECT_EQ(GImGui->InputTextState.TextLen, 0);
    EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Meshes"));
}

TEST_F(EditorWorkbenchProductPathTest, NavigationStartWaitsForPriorNativeInputBoundary) {
    RunFrame(true);
    const auto browser = ContentRect("scene.asset_browser");
    const auto viewport = ContentRect("editor.viewport");
    ASSERT_GT(browser.Width(), 0);
    ASSERT_GT(viewport.Width(), 0);
    // The Add click has not reached its native popup or product commit yet.
    Click({browser.min.x + 30, browser.min.y + 15});
    platform::Event navigation;
    navigation.type = platform::EventType::MouseButtonDown;
    navigation.windowId = window->Id();
    navigation.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Right);
    navigation.data.mouseButton.position = {.local = {viewport.min.x + 20, viewport.min.y + 35},
                                            .desktop = {viewport.min.x + 20, viewport.min.y + 35},
                                            .hasLocal = true,
                                            .hasDesktop = true};
    const auto routed = workbench.HandleEvent(engine, navigation);
    ASSERT_TRUE(routed.IsOk());
    EXPECT_EQ(routed.Unwrap().disposition, app::EventDisposition::Consumed);
    ASSERT_TRUE(routed.Unwrap().deliverToUi);
    nativeInput.QueueEvent(navigation);
    Key(platform::KeyCode::W, true);
    const auto before = CameraPosition();
    SettleInput();
    EXPECT_EQ(CameraPosition(), before);
    bool popupPrecededNavigation = false;
    bool keyboardDelivered = false;
    for (const auto& source : processedInput) {
        if (source.event.type == platform::EventType::MouseButtonDown &&
            source.event.data.mouseButton.button == navigation.data.mouseButton.button)
            popupPrecededNavigation = source.popupOpen;
        if (source.event.type == platform::EventType::KeyDown) {
            keyboardDelivered = true;
            EXPECT_FALSE(source.productConsumed);
        }
    }
    EXPECT_TRUE(popupPrecededNavigation);
    EXPECT_TRUE(keyboardDelivered);
}

TEST_F(EditorWorkbenchProductPathTest, NavigationMovesCameraAndKeepsTheKeyReleaseAfterCaptureEnds) {
    RunFrame(true);
    const auto before = CameraPosition();
    Navigate(true);
    Key(platform::KeyCode::W, true);
    RunFrame(true);
    EXPECT_EQ(CameraPosition(), before);
    RunFrame(true);
    EXPECT_NE(CameraPosition(), before);
    EXPECT_FALSE(ImGui::IsKeyDown(ImGuiKey_W));

    Navigate(false);
    Key(platform::KeyCode::W, false);
    SettleInput();
    const auto stopped = CameraPosition();
    Navigate(true);
    SettleInput();
    EXPECT_EQ(CameraPosition(), stopped);
    int navigationKeys = 0;
    for (const auto& source : processedInput) {
        if (source.event.type == platform::EventType::KeyDown ||
            source.event.type == platform::EventType::KeyUp) {
            EXPECT_TRUE(source.productConsumed);
            ++navigationKeys;
        }
    }
    EXPECT_EQ(navigationKeys, 2);
}

TEST_F(EditorWorkbenchProductPathTest, FocusLossStopsNavigationBeforeQueuedInputAndClearsHeldKeys) {
    RunFrame(true);
    Navigate(true);
    Key(platform::KeyCode::W, true);
    SettleInput();
    const auto stopped = CameraPosition();
    Navigate(false);
    Navigate(true);
    platform::Event focus;
    focus.type = platform::EventType::WindowFocus;
    focus.windowId = window->Id();
    focus.data.windowFocus.gained = false;
    primaryWindowFocused = false;
    ASSERT_TRUE(workbench.HandleEvent(engine, focus).IsOk());
    nativeInput.QueueEvent(focus);
    SettleInput();
    EXPECT_EQ(CameraPosition(), stopped);
    primaryWindowFocused = true;
    focus.data.windowFocus.gained = true;
    ASSERT_TRUE(workbench.HandleEvent(engine, focus).IsOk());
    nativeInput.QueueEvent(focus);
    Navigate(true);
    SettleInput();
    EXPECT_EQ(CameraPosition(), stopped);
}

TEST_F(EditorWorkbenchProductPathTest, ResizeBeginStopsNavigationBeforeAnotherUiFrame) {
    RunFrame(true);
    Navigate(true);
    Key(platform::KeyCode::W, true);
    RunFrame(true);
    RunFrame(true);
    const auto stopped = CameraPosition();
    platform::Event resize;
    resize.type = platform::EventType::WindowInteractiveResizeBegin;
    resize.windowId = window->Id();
    ASSERT_TRUE(workbench.HandleEvent(engine, resize).IsOk());
    RunFrame(true);
    EXPECT_EQ(CameraPosition(), stopped);
    // A later navigation gesture must not inherit W, even if its physical Up was filtered.
    Navigate(true);
    RunFrame(true);
    RunFrame(true);
    EXPECT_EQ(CameraPosition(), stopped);
}

TEST_F(EditorWorkbenchProductPathTest, AbortAfterEndAllowsTheNextFrameToBegin) {
    RunFrame(true);
    ASSERT_TRUE(workbench.AbortFrame(engine).IsOk());
    RunFrame(true);
    EXPECT_TRUE(workbench.UiScale().IsOk());
}

TEST_F(EditorWorkbenchProductPathTest, AbortedFrameReleasesNavigationWithoutReplayingThePress) {
    RunFrame(true);
    Navigate(true);
    Key(platform::KeyCode::W, true);
    SettleInput();
    RunFrame(false);
    const auto stopped = CameraPosition();
    SettleInput();
    EXPECT_EQ(CameraPosition(), stopped);
    Navigate(true);
    SettleInput();
    EXPECT_EQ(CameraPosition(), stopped);
}

TEST_F(EditorWorkbenchProductPathTest, RepeatedAbortDoesNotStickTheWorkbenchFrame) {
    RunFrame(false);
    ASSERT_TRUE(workbench.AbortFrame(engine).IsOk());
    RunFrame(true);
    EXPECT_TRUE(workbench.UiScale().IsOk());
}

TEST_F(EditorWorkbenchProductPathTest, FailedCommitAllowsTheNextDrawWithoutAbort) {
    dgui::test::BeginNativeFrame();
    auto dguiFrame = dgui::test::BeginFrame(dguiRuntime, fixture.ui);
    ASSERT_TRUE(dguiFrame.IsOk()) << dguiFrame.GetError().Message();
    auto begun = workbench.BeginFrame(engine, {.dguiFrame = &dguiFrame.Unwrap(),
                                               .theme = &fixture.theme,
                                               .scenePreview = TestScenePreview()});
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    WorkbenchDrawContext draw{.scenePreview = TestScenePreview()};
    auto drawn = workbench.Draw(engine, draw);
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    ASSERT_TRUE(dguiFrame.Unwrap().End().IsOk());
    dgui::test::EndNativeFrame();

    platform::Window* const restoredWindow = engine.window;
    engine.window = nullptr;
    auto committed = workbench.EndFrame(engine);
    engine.window = restoredWindow;
    ASSERT_TRUE(committed.IsErr());
    EXPECT_EQ(committed.GetError().Code(), ErrorCode::InvalidData);

    RunFrame(true);
    EXPECT_TRUE(workbench.UiScale().IsOk());
}

INSTANTIATE_TEST_SUITE_P(LocalLights, LocalLightGizmoTest,
                         ::testing::Values(editor_documents::LocalLightKind::Point,
                                           editor_documents::LocalLightKind::Rectangle));

INSTANTIATE_TEST_SUITE_P(Drafts, HierarchyNativeNoChangeTest,
                         ::testing::Values(std::pair<std::string, bool>{"Changed", true},
                                           std::pair<std::string, bool>{"   ", false},
                                           std::pair<std::string, bool>{"Original", false}));

INSTANTIATE_TEST_SUITE_P(ViewTargets, EditorViewportWheelBatch,
                         ::testing::Values(WheelBatchCase{true, false, 1, 1},
                                           WheelBatchCase{false, false, 2, 0},
                                           WheelBatchCase{true, true, 2, 0}));

} // namespace duct::editor::product_test
