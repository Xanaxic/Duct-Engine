#include "editor_product_menu_fixture.h"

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

TEST_F(EditorCommandMenusTest, ViewportDropdownsDriveLayoutsAndPerSlotProjection) {
    viewportTextureAvailable = true;
    RunProductFrame();
    const auto layoutIcon = fixture.icons.Icon(ui_theme::EditorIconRole::ViewportLayout);
    ASSERT_TRUE(layoutIcon.IsOk()) << layoutIcon.GetError().Message();
    const auto& uv = layoutIcon.Unwrap().uv;
    const std::array choices{
        std::pair{"TwoColumns", scene_viewport::LayoutMode::TwoColumns},
        std::pair{"TwoRows", scene_viewport::LayoutMode::TwoRows},
        std::pair{"Three", scene_viewport::LayoutMode::Three},
        std::pair{"Four", scene_viewport::LayoutMode::Four},
        std::pair{"Single", scene_viewport::LayoutMode::Single},
    };
    for (const auto& [label, mode] : choices) {
        SCOPED_TRACE(label);
        ClickProductTarget("editor.scene_viewport.layout");
        ClickProductTarget("editor.scene_viewport.layout.popup.option." + std::string(label));
        EXPECT_EQ(domain.Viewport().State().layoutMode, mode);
        RunProductFrame();
        for (std::size_t slot = 0; slot < scene_viewport::VisibleCellCount(mode); ++slot) {
            ASSERT_TRUE(domain.Viewport().Pane(slot));
        }
        for (std::size_t slot = scene_viewport::VisibleCellCount(mode); slot < 4; ++slot) {
            EXPECT_FALSE(domain.Viewport().Pane(slot));
        }
        HoverProductTarget("editor.scene_viewport.layout");
        const auto* viewportWindow = ImGui::GetCurrentContext()->HoveredWindow;
        ASSERT_NE(viewportWindow, nullptr);
        const auto drawnIcon =
            dgui::test::FindWindowIconRect(viewportWindow->Name, {uv.u0, uv.v0, uv.u1, uv.v1});
        EXPECT_TRUE(drawnIcon.has_value());
        if (mode == scene_viewport::LayoutMode::Single) {
            const auto tooltip =
                dgui::test::RecordWindowLabelDrawCommands("1 View", 11.0F, viewportWindow->Name);
            EXPECT_TRUE(tooltip.empty());
        }
    }
    ClickProductTarget("editor.scene_viewport.layout");
    ClickProductTarget("editor.scene_viewport.layout.popup.option.TwoColumns");
    for (const auto& [label, projection] : {std::pair{"Left", ViewportProjection::Left},
                                            std::pair{"Right", ViewportProjection::Right}}) {
        SCOPED_TRACE(label);
        ClickProductTarget("editor.scene_viewport.projection.1");
        ClickProductTarget("editor.scene_viewport.projection.1.popup.option." + std::string(label));
        EXPECT_EQ(domain.Viewport().Camera(1).projection, projection);
    }
    EXPECT_EQ(domain.Viewport().State().activeSlot, 0U);
    EXPECT_EQ(domain.Viewport().Camera(0).projection, ViewportProjection::Perspective);

    RunProductFrame();
    const auto rect = domain.Viewport().Pane(1)->geometry.imageRect;
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent((rect.min.x + rect.max.x) * 0.5F, (rect.min.y + rect.max.y) * 0.5F);
    RunProductFrame();
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RunProductFrame();
    EXPECT_EQ(domain.Viewport().State().activeSlot, 1U);
}

TEST_F(EditorCommandMenusTest, ViewportShowIconsPopupDrivesTheSessionSetting) {
    viewportTextureAvailable = true;
    RunProductFrame();
    EXPECT_TRUE(domain.Viewport().IconsVisible(0));
    ClickProductTarget("editor.scene_viewport.show.0");
    ClickProductTarget("editor.scene_viewport.show.0.popup.item.icons");
    EXPECT_FALSE(domain.Viewport().IconsVisible(0));
    ClickProductTarget("editor.scene_viewport.show.0");
    ClickProductTarget("editor.scene_viewport.show.0.popup.item.icons");
    EXPECT_TRUE(domain.Viewport().IconsVisible(0));
    const bool dirty = domain.EditContext().commandStack.IsDirty();
    const auto source = domain.EditContext().commandStack.SourceEditSequence();
    ClickProductTarget("editor.scene_viewport.show.0");
    ClickProductTarget("editor.scene_viewport.show.0.popup.item.reflection_probes");
    EXPECT_FALSE(domain.Viewport().ReflectionProbesVisible(0));
    EXPECT_TRUE(domain.Viewport().IconsVisible(0));
    ClickProductTarget("editor.scene_viewport.show.0");
    ClickProductTarget("editor.scene_viewport.show.0.popup.item.reflection_probes");
    EXPECT_TRUE(domain.Viewport().ReflectionProbesVisible(0));
    EXPECT_EQ(domain.EditContext().commandStack.IsDirty(), dirty);
    EXPECT_EQ(domain.EditContext().commandStack.SourceEditSequence(), source);
}

TEST_F(EditorCommandMenusTest, ProfilerPreviewSwitchUsesPrimarySlotAndRestoresItInScene) {
    viewportTextureAvailable = true;
    RunProductFrame();
    ClickProductTarget("editor.global_toolbar.workspace.profiler");
    domain.Viewport().SetPrimaryOnly(true);
    RunProductFrame();
    const auto icons = domain.Commands().Find("duct.command.view.show.icons").Unwrap();
    const auto availability = domain.Commands().CanExecute(icons, {}).Unwrap();
    EXPECT_FALSE(availability.executable);
    EXPECT_EQ(availability.reason, "Not available in Profiler");
    const bool dirty = domain.EditContext().commandStack.IsDirty();
    ClickProductTarget("editor.scene_viewport.show.0");
    ClickProductTarget("editor.scene_viewport.show.0.popup.item.reflection_probes");
    EXPECT_FALSE(domain.Viewport().ReflectionProbesVisible(0));
    EXPECT_TRUE(domain.Viewport().IconsVisible(0));
    ClickProductTarget("editor.global_toolbar.workspace.scene");
    domain.Viewport().SetPrimaryOnly(false);
    RunProductFrame();
    EXPECT_FALSE(domain.Viewport().ReflectionProbesVisible(0));
    EXPECT_EQ(domain.EditContext().commandStack.IsDirty(), dirty);
}

TEST_F(EditorCommandMenusTest, ShowGridMenuControlsEachViewportWithoutEditingTheScene) {
    viewportTextureAvailable = true;
    RunProductFrame();
    ClickProductTarget("editor.scene_viewport.layout");
    ClickProductTarget("editor.scene_viewport.layout.popup.option.Four");
    const auto source = domain.EditContext().commandStack.SourceEditSequence();
    const auto undo = domain.EditContext().commandStack.GetUndoCursor();
    const bool dirty = domain.EditContext().commandStack.IsDirty();
    domain.Viewport().AcknowledgePersistenceWrite();
    RunProductFrame();
    for (const auto slot : {1U, 2U}) {
        const auto pane = domain.Viewport().Pane(slot)->geometry.imageRect;
        ImGui::GetIO().AddMousePosEvent((pane.min.x + pane.max.x) * 0.5F,
                                        (pane.min.y + pane.max.y) * 0.5F);
        RunProductFrame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        RunProductFrame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        RunProductFrame();
        ASSERT_EQ(domain.Viewport().State().activeSlot, slot);
        domain.Viewport().AcknowledgePersistenceWrite();
        const auto base = "editor.scene_viewport.show." + std::to_string(slot);
        ClickProductTarget(base);
        ClickProductTarget(base + ".popup.item.grid");
        EXPECT_FALSE(domain.Viewport().PersistenceDirty());
    }
    for (std::size_t slot = 0; slot < 4; ++slot) {
        const bool expected = slot == 0 || slot == 3;
        EXPECT_EQ(domain.Viewport().GridVisible(slot), expected);
        auto config = domain.Viewport().BuildAnalyticGridOverlayConfig(slot, fixture.theme);
        ASSERT_TRUE(config.IsOk());
        EXPECT_EQ(config.Unwrap().visible, expected);
    }
    EXPECT_FALSE(domain.Viewport().PersistenceDirty());
    EXPECT_EQ(domain.EditContext().commandStack.SourceEditSequence(), source);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), undo);
    EXPECT_EQ(domain.EditContext().commandStack.IsDirty(), dirty);
    EXPECT_TRUE(domain.Commands().Find("duct.command.view.show.gizmos").IsErr());
    ClickProductTarget("editor.global_toolbar.workspace.profiler");
    domain.Viewport().SetPrimaryOnly(true);
    RunProductFrame();
    for (const auto name : {"duct.command.view.show.icons", "duct.command.view.show.bounds"}) {
        const auto command = domain.Commands().Find(name).Unwrap();
        const auto availability = domain.Commands().CanExecute(command, {}).Unwrap();
        EXPECT_FALSE(availability.executable);
        EXPECT_EQ(availability.reason, "Not available in Profiler");
    }
    ClickProductTarget("editor.scene_viewport.show.0");
    ClickProductTarget("editor.scene_viewport.show.0.popup.item.grid");
    EXPECT_FALSE(domain.Viewport().GridVisible(0));
    ClickProductTarget("editor.global_toolbar.workspace.scene");
    domain.Viewport().SetPrimaryOnly(false);
    RunProductFrame();
    EXPECT_FALSE(domain.Viewport().GridVisible(0));
}

TEST_F(EditorCommandMenusTest, BoundsDrawsEachVisibleSelectedMeshInWorldSpace) {
    viewportTextureAvailable = true;
    const auto a = SpawnContextBox({-1, .8F, 0}, "Left mesh");
    const auto b = SpawnContextBox({1, .8F, 0}, "Right mesh");
    const auto probe = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::ReflectionProbe>(probe).IsOk());
    ASSERT_TRUE(sceneWorld.SetTransform(probe, {.position = {0, .8F, -1}}).IsOk());
    scene::ComputeWorldTransforms transforms(world);
    transforms.OnUpdate();
    SelectContextEntities(std::array{a, b, probe});
    domain.Viewport().SetReflectionProbesVisible(0, false);
    const auto undo = domain.EditContext().commandStack.GetUndoCursor();
    RunProductFrame();
    EXPECT_FALSE(domain.Viewport().BoundsVisible(0));
    ClickProductTarget("editor.scene_viewport.show.0");
    ClickProductTarget("editor.scene_viewport.show.0.popup.item.bounds");
    EXPECT_TRUE(domain.Viewport().BoundsVisible(0));
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), undo);
    for (const auto [yaw, pitch] : {std::pair{-.2F, .05F}, std::pair{.15F, -.1F}}) {
        auto camera = domain.Viewport().Camera(0);
        camera.position = {0, 1, 12};
        camera.yawRadians = yaw;
        camera.pitchRadians = pitch;
        ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
        RunProductFrame();
        HoverProductTarget("editor.scene_viewport.layout");
        const auto* native = ImGui::GetCurrentContext()->HoveredWindow;
        ASSERT_NE(native, nullptr);
        const auto text = dgui::PackColor(
            fixture.theme.Current()
                ->colors[static_cast<std::size_t>(ui_theme::ColorRole::TextPrimary)]);
        for (const float center : {-1.0F, 1.0F})
            for (unsigned i = 0; i < 8; ++i) {
                const auto expected = ContextPointer(
                    {center + (i & 1 ? .5F : -.5F), i & 2 ? 1.3F : .3F, i & 4 ? .5F : -.5F});
                bool drawn = false;
                for (const auto& vertex : native->DrawList->VtxBuffer)
                    if (vertex.col == text && std::abs(vertex.pos.x - expected.x) < 2 &&
                        std::abs(vertex.pos.y - expected.y) < 2)
                        drawn = true;
                EXPECT_TRUE(drawn)
                    << "Missing mesh AABB corner at " << expected.x << ", " << expected.y;
            }
    }
    SelectContextEntities(std::array{a});
    EXPECT_TRUE(domain.BeginFrame(engine).IsOk());
    ASSERT_TRUE(domain.SceneEdit().Hide().IsOk());
    EXPECT_TRUE(domain.EndFrame().IsOk());
    // A hidden mesh selected from the hierarchy and a probe must not create mesh Bounds geometry.
    SelectContextEntities(std::array{a, probe});
    RunProductFrame();
    const auto withBounds = ImGui::GetDrawData()->TotalVtxCount;
    domain.Viewport().SetBoundsVisible(0, false);
    RunProductFrame();
    EXPECT_EQ(ImGui::GetDrawData()->TotalVtxCount, withBounds);
}

TEST_F(EditorCommandMenusTest, LightIconAndDirectionArrowTrackTheRenderedWorldAnchor) {
    viewportTextureAvailable = true;
    const auto light = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::DirectionalLight>(light).IsOk());
    scene::Transform pose;
    pose.position = {1, 0.8F, 0};
    pose.rotation = math::Quat::FromAxisAngle({1, 0, 0}, -math::kPi / 2);
    ASSERT_TRUE(sceneWorld.SetTransform(light, pose).IsOk());
    scene::ComputeWorldTransforms transforms(world);
    transforms.OnUpdate();
    SelectContextEntities(std::array{light});
    const auto icon = fixture.icons.Icon(ui_theme::EditorIconRole::EditorLight).Unwrap();
    for (const auto [yaw, pitch] :
         {std::pair{-0.2F, 0.05F}, std::pair{0.15F, -0.1F}, std::pair{0.0F, 0.1F}}) {
        SCOPED_TRACE(::testing::Message() << "yaw=" << yaw << " pitch=" << pitch);
        auto camera = domain.Viewport().Camera(0);
        camera.position = {0, 2, 8};
        camera.yawRadians = yaw;
        camera.pitchRadians = pitch;
        ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
        pose.rotation =
            math::TryFromToRotation({0, 0, 1}, BuildViewportCameraAxes(camera).up).Unwrap();
        ASSERT_TRUE(sceneWorld.SetTransform(light, pose).IsOk());
        transforms.OnUpdate();
        RunProductFrame();
        HoverProductTarget("editor.scene_viewport.layout");
        const auto expected = ContextPointer(pose.position);
        const auto* native = ImGui::GetCurrentContext()->HoveredWindow;
        ASSERT_NE(native, nullptr);
        const auto imageRect = domain.Viewport().Pane(0)->geometry.imageRect;
        ASSERT_TRUE(dgui::ContainsPoint(imageRect, expected))
            << "anchor is outside the fixture viewport: " << expected.x << ", " << expected.y;
        std::optional<dgui::Rect> rect;
        const auto& vertices = native->DrawList->VtxBuffer;
        for (int index = 0; index + 3 < vertices.Size; ++index) {
            const auto& first = vertices[index];
            const auto& last = vertices[index + 2];
            const dgui::Rect candidate{{first.pos.x, first.pos.y}, {last.pos.x, last.pos.y}};
            if (first.uv.x == icon.uv.u0 && first.uv.y == icon.uv.v0 && last.uv.x == icon.uv.u1 &&
                last.uv.y == icon.uv.v1 && candidate.Width() == 36 && candidate.Height() == 36 &&
                dgui::ContainsPoint(imageRect, {(first.pos.x + last.pos.x) * 0.5F,
                                                (first.pos.y + last.pos.y) * 0.5F})) {
                ASSERT_FALSE(rect.has_value());
                rect = candidate;
            }
        }
        ASSERT_TRUE(rect);
        // Icon quads snap to physical pixels at this fixture's 1x scale.
        EXPECT_NEAR((rect->min.x + rect->max.x) * 0.5F, expected.x, 0.5F);
        EXPECT_NEAR((rect->min.y + rect->max.y) * 0.5F, expected.y, 0.5F);
        const dgui::Vec2 tip{expected.x, expected.y - 72};
        bool tipDrawn = false;
        for (const auto& vertex : native->DrawList->VtxBuffer) {
            if ((vertex.col >> 24) != 0 && std::abs(vertex.pos.x - tip.x) < 3 &&
                std::abs(vertex.pos.y - tip.y) < 3)
                tipDrawn = true;
        }
        EXPECT_TRUE(tipDrawn);
    }
}

TEST_F(EditorCommandMenusTest, LocalLightViewportSelectionOnlyChangesOutlineTint) {
    using Role = ui_theme::EditorIconRole;
    viewportTextureAvailable = true;
    auto camera = domain.Viewport().Camera(0);
    camera.position = {0, 1, 8};
    camera.yawRadians = camera.pitchRadians = 0;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    const auto point = sceneWorld.CreateEntity().Unwrap();
    const auto spot = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(
        world.AddComponent<scene::PointLight>(point, scene::PointLight{.color = {2, 0, 0}}).IsOk());
    ASSERT_TRUE(
        world.AddComponent<scene::SpotLight>(spot, scene::SpotLight{.color = {0, 0, 2}}).IsOk());
    ASSERT_TRUE(sceneWorld.SetTransform(point, {.position = {-1, 1, 0}}).IsOk());
    ASSERT_TRUE(sceneWorld.SetTransform(spot, {.position = {1, 1, 0}}).IsOk());
    scene::ComputeWorldTransforms(world).OnUpdate();

    const auto findViewportQuad = [&](const ImDrawList& draws, Role role) -> std::optional<int> {
        const auto uv = fixture.icons.Icon(role).Unwrap().uv;
        const auto& vertices = draws.VtxBuffer;
        for (int index = 0; index + 3 < vertices.Size; ++index) {
            const auto& first = vertices[index];
            const auto& opposite = vertices[index + 2];
            if (first.uv.x == uv.u0 && first.uv.y == uv.v0 && opposite.uv.x == uv.u1 &&
                opposite.uv.y == uv.v1 && opposite.pos.x - first.pos.x == 36 &&
                opposite.pos.y - first.pos.y == 36)
                return index;
        }
        return std::nullopt;
    };
    const auto checkFrame = [&](ui_theme::ColorRole outlineColor) {
        HoverProductTarget("editor.scene_viewport.layout");
        const auto* native = ImGui::GetCurrentContext()->HoveredWindow;
        ASSERT_NE(native, nullptr);
        const auto& draws = *native->DrawList;
        const auto expectedOutline =
            dgui::PackColor(ui_theme::TryColor(fixture.theme, outlineColor).Unwrap());
        for (const auto& [outlineRole, fillRole, expectedFill] :
             {std::tuple{Role::EditorPointLight, Role::EditorPointLightFill,
                         IM_COL32(255, 0, 0, 255)},
              std::tuple{Role::EditorSpotLight, Role::EditorSpotLightFill,
                         IM_COL32(0, 0, 255, 255)}}) {
            SCOPED_TRACE(static_cast<unsigned>(outlineRole));
            const auto fill = findViewportQuad(draws, fillRole);
            const auto outline = findViewportQuad(draws, outlineRole);
            ASSERT_TRUE(fill);
            ASSERT_TRUE(outline);
            EXPECT_LT(*fill, *outline);
            EXPECT_EQ(draws.VtxBuffer[*fill].col, expectedFill);
            EXPECT_EQ(draws.VtxBuffer[*outline].col, expectedOutline);
            EXPECT_FLOAT_EQ(draws.VtxBuffer[*fill].pos.x, draws.VtxBuffer[*outline].pos.x);
            EXPECT_FLOAT_EQ(draws.VtxBuffer[*fill].pos.y, draws.VtxBuffer[*outline].pos.y);
        }
    };
    RunProductFrame();
    checkFrame(ui_theme::ColorRole::TextSecondary);
    SelectContextEntities(std::array{point, spot});
    checkFrame(ui_theme::ColorRole::Accent);
}

TEST_F(EditorCommandMenusTest, ReflectionProbeBoxLeavesTheUiCanvasWhileCameraRotates) {
    viewportTextureAvailable = true;
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    auto probe = world.AddComponent<scene::ReflectionProbe>(entity);
    ASSERT_TRUE(probe.IsOk()) << probe.GetError().Message();
    probe.Unwrap().get().blendDistance = 0;
    ASSERT_TRUE(
        sceneWorld.SetTransform(entity, {.position = {1, .8F, 0}, .scale = {2, 2, 2}}).IsOk());
    scene::ComputeWorldTransforms transforms(world);
    transforms.OnUpdate();
    SelectContextEntities(std::array{entity});
    for (const auto [yaw, pitch] :
         {std::pair{-.2F, .05F}, std::pair{.15F, -.1F}, std::pair{0.0F, .1F}}) {
        SCOPED_TRACE(::testing::Message() << "yaw=" << yaw << " pitch=" << pitch);
        auto camera = domain.Viewport().Camera(0);
        camera.position = {0, 1, 12};
        camera.yawRadians = yaw;
        camera.pitchRadians = pitch;
        ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
        RunProductFrame();
        ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
        const auto bounds = domain.VolumeBounds(0);
        ASSERT_EQ(bounds.size(), 1U);
        EXPECT_EQ(bounds.front().bounds.min.x, 0);
        EXPECT_FLOAT_EQ(bounds.front().bounds.min.y, -.2F);
        EXPECT_EQ(bounds.front().bounds.min.z, -1);
        EXPECT_EQ(bounds.front().bounds.max, (math::float3{2, 1.8F, 1}));
        ASSERT_TRUE(domain.EndFrame().IsOk());
        HoverProductTarget("editor.scene_viewport.layout");
        const auto* native = ImGui::GetCurrentContext()->HoveredWindow;
        ASSERT_NE(native, nullptr);
        const auto imageRect = domain.Viewport().Pane(0)->geometry.imageRect;
        for (unsigned i = 0; i < 8; ++i) {
            SCOPED_TRACE(i);
            // Known authored box corners, projected through the established scene camera path.
            const auto expected =
                ContextPointer({i & 1 ? 2.0F : 0.0F, i & 2 ? 1.8F : -.2F, i & 4 ? 1.0F : -1.0F});
            ASSERT_TRUE(dgui::ContainsPoint(imageRect, expected));
            bool drawn = false;
            for (const auto& vertex : native->DrawList->VtxBuffer) {
                if ((vertex.col >> 24) != 0 && std::abs(vertex.pos.x - expected.x) < 2 &&
                    std::abs(vertex.pos.y - expected.y) < 2)
                    drawn = true;
            }
            EXPECT_FALSE(drawn)
                << "Volume edges must be rendered with scene depth, not UI vertices";
        }
    }
}

TEST_F(EditorCommandMenusTest, ViewportContextOnUnselectedObjectReplacesSelection) {
    viewportTextureAvailable = true;
    auto camera = domain.Viewport().ActiveCamera();
    camera.position = {0, 0, 8};
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    const auto a = SpawnContextBox({-1.5F, 0, 0}, "A");
    const auto b = SpawnContextBox({1.5F, 0, 0}, "B");
    SelectContextEntities(std::array{a});
    RunProductFrame();
    OpenViewportContext(ContextPointer({1.5F, 0, 0}),
                        "editor.product.viewport.context_menu.item.duct.command.edit.delete");
    ASSERT_EQ(domain.EditContext().selection.selected, (std::vector{b}));
    EXPECT_EQ(domain.EditContext().selection.primary, b);
    EXPECT_TRUE(observedTarget.has_value());
}

TEST_F(EditorCommandMenusTest, HierarchyEmptyContextOmitsSelectedObjectTitle) {
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(entity, "Selected object").IsOk());
    SelectContextEntities(std::array{entity});
    HoverProductTarget("editor.scene.hierarchy.empty");
    auto& io = ImGui::GetIO();
    io.AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    RunProductFrame();
    EXPECT_EQ(domain.EditContext().selection.primary, entity);
    ASSERT_TRUE(IsProductPopupOpen("editor.product.hierarchy.empty_context_menu"));
    const auto popup = dgui::test::OpenPopupWindowName();
    ASSERT_TRUE(popup.has_value());
    const auto labels =
        dgui::test::RecordWindowLabelDrawCommands("Selected object", 11.0F, popup->c_str());
    EXPECT_EQ(labels.size(), 0U);
}

TEST_F(EditorCommandMenusTest, ViewportBlankContextPreservesMultipleSelectionAndTitle) {
    const auto a = sceneWorld.CreateEntity().Unwrap();
    const auto b = sceneWorld.CreateEntity().Unwrap();
    SelectContextEntities(std::array{a, b});
    RunProductFrame();
    const auto rect = domain.Viewport().ActivePane()->geometry.imageRect;
    OpenViewportContext({rect.min.x + 4, rect.min.y + 4},
                        "editor.product.viewport.context_menu.item.duct.command.edit.delete");
    EXPECT_EQ(domain.EditContext().selection.selected, (std::vector{a, b}));
    ASSERT_TRUE(observedTarget.has_value());
    const auto popup = dgui::test::OpenPopupWindowName();
    ASSERT_TRUE(popup.has_value());
    const auto labels =
        dgui::test::RecordWindowLabelDrawCommands("2 objects", 11.0F, popup->c_str());
    ASSERT_EQ(labels.size(), 1U);
}

TEST_F(EditorCommandMenusTest, ViewportBlankWithoutSelectionUsesEmptyMenu) {
    RunProductFrame();
    const auto rect = domain.Viewport().ActivePane()->geometry.imageRect;
    OpenViewportContext({rect.min.x + 4, rect.min.y + 4},
                        "editor.product.viewport.context_menu.item.Create");
    ASSERT_TRUE(observedTarget.has_value());
    EXPECT_TRUE(domain.EditContext().selection.selected.empty());
    auto availability = domain.Commands().CanExecute(
        domain.Commands().Find("duct.command.edit.delete").Unwrap(), {.services = &services});
    ASSERT_TRUE(availability.IsOk());
    EXPECT_FALSE(availability.Unwrap().executable);
}

TEST_F(EditorCommandMenusTest, HierarchyContextOnUnselectedRowReplacesSelection) {
    const auto a = sceneWorld.CreateEntity().Unwrap();
    const auto b = sceneWorld.CreateEntity().Unwrap();
    SelectContextEntities(std::array{a});
    RunProductFrame();
    RightClickHierarchy(b);
    EXPECT_EQ(domain.EditContext().selection.selected, (std::vector{b}));
    EXPECT_EQ(domain.EditContext().selection.primary, b);
}

TEST_F(EditorCommandMenusTest, HierarchyContextOnSelectedRowMakesItPrimary) {
    const auto a = sceneWorld.CreateEntity().Unwrap();
    const auto b = sceneWorld.CreateEntity().Unwrap();
    SelectContextEntities(std::array{a, b});
    RunProductFrame();
    RightClickHierarchy(a);
    EXPECT_EQ(domain.EditContext().selection.selected, (std::vector{a, b}));
    EXPECT_EQ(domain.EditContext().selection.primary, a);
}

TEST_F(EditorCommandMenusTest, HierarchyContextCreatesChildOfClickedRowAndUndoesOnce) {
    const auto parent = sceneWorld.CreateEntity().Unwrap();
    const auto parentId = *sceneWorld.GetSceneId(parent);
    RunProductFrame();
    RightClickHierarchy(parent);
    HoverProductTarget("editor.product.hierarchy.context_menu.item.Create");
    ClickProductTarget(
        "editor.product.hierarchy.context_menu.group.Create.item.duct.command.create.empty_child");
    ASSERT_EQ(sceneWorld.EntityCount(), 2U);
    const auto child = *domain.EditContext().selection.primary;
    ASSERT_TRUE(sceneWorld.GetParent(child).has_value());
    EXPECT_EQ(*sceneWorld.GetParent(child), parent);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 1U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.undo");
    EXPECT_EQ(sceneWorld.EntityCount(), 1U);
    EXPECT_TRUE(sceneWorld.FindBySceneId(parentId).has_value());
}

TEST_F(EditorCommandMenusTest, CrossDragUpdatesGeometryWithoutPickingAndCommitsOnlyOnRelease) {
    viewportTextureAvailable = true;
    const auto box = SpawnContextBox({}, "Splitter selection");
    ASSERT_TRUE(domain.Viewport().SetLayout(scene_viewport::LayoutMode::Four).IsOk());
    ASSERT_TRUE(domain.Viewport().Activate(1).IsOk());
    domain.Viewport().AcknowledgePersistenceWrite();
    RunProductFrame();
    const auto first = domain.Viewport().Pane(0)->geometry.imageRect;
    const auto second = domain.Viewport().Pane(1)->geometry.imageRect;
    const auto third = domain.Viewport().Pane(2)->geometry.imageRect;
    const dgui::Vec2 center{(first.max.x + second.min.x) * 0.5F,
                            (first.max.y + third.min.y) * 0.5F};
    const auto camera = domain.Viewport().Camera(1);
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent(center.x, center.y);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RunProductFrame();
    ASSERT_TRUE(domain.Viewport().SplitterGesture());
    EXPECT_EQ(domain.Viewport().SplitterGesture()->axes, scene_viewport::SplitterAxes::Both);
    for (const float move : {15.0F, 30.0F, 45.0F}) {
        io.AddMousePosEvent(center.x + move, center.y + move);
        RunProductFrame();
        EXPECT_FALSE(domain.Viewport().PersistenceDirty());
        EXPECT_EQ(domain.Viewport().State().activeSlot, 1U);
        EXPECT_EQ(domain.EditContext().selection.primary, box);
        EXPECT_EQ(domain.Viewport().Camera(1).position, camera.position);
        EXPECT_GT(domain.Viewport().Pane(0)->geometry.imageRect.Width(), first.Width());
        EXPECT_GT(domain.Viewport().Pane(0)->geometry.imageRect.Height(), first.Height());
    }
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RunProductFrame();
    EXPECT_FALSE(domain.Viewport().SplitterGesture());
    EXPECT_TRUE(domain.Viewport().PersistenceDirty());
    EXPECT_GT(domain.Viewport().State().fourRatios.x, 0.5F);
    EXPECT_GT(domain.Viewport().State().fourRatios.y, 0.5F);
    domain.Viewport().AcknowledgePersistenceWrite();
    RunProductFrame();
    EXPECT_FALSE(domain.Viewport().PersistenceDirty());
}

TEST_F(EditorCommandMenusTest, SplitterDoubleClickResetsOnlyTheHitAxis) {
    viewportTextureAvailable = true;
    ASSERT_TRUE(domain.Viewport().SetLayout(scene_viewport::LayoutMode::Four).IsOk());
    const std::array intents{scene_viewport::Intent{scene_viewport::ResizeSplitterIntent{
        .phase = scene_viewport::SplitterPhase::Commit,
        .gesture = {.layoutMode = scene_viewport::LayoutMode::Four,
                    .axes = scene_viewport::SplitterAxes::Both,
                    .ratios = {0.3F, 0.7F}}}}};
    ASSERT_TRUE(DispatchSceneViewportIntents(domain.Viewport(), intents,
                                             {.capabilities = {.layoutControl = true}})
                    .IsOk());
    domain.Viewport().AcknowledgePersistenceWrite();
    RunProductFrame();
    const auto first = domain.Viewport().Pane(0)->geometry.imageRect;
    const auto second = domain.Viewport().Pane(1)->geometry.imageRect;
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent((first.max.x + second.min.x) * 0.5F, first.min.y + 80);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RunProductFrame();
    EXPECT_FALSE(domain.Viewport().PersistenceDirty());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RunProductFrame();
    EXPECT_FLOAT_EQ(domain.Viewport().State().fourRatios.x, 0.5F);
    EXPECT_FLOAT_EQ(domain.Viewport().State().fourRatios.y, 0.7F);
    EXPECT_TRUE(domain.Viewport().PersistenceDirty());
    domain.Viewport().AcknowledgePersistenceWrite();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RunProductFrame();
    EXPECT_FALSE(domain.Viewport().PersistenceDirty());
    EXPECT_FALSE(domain.Viewport().SplitterGesture());
}

TEST_F(EditorCommandMenusTest, ViewportPasteUsesFrozenPointAndMovesRootsAroundTheirMedian) {
    viewportTextureAvailable = true;
    const auto first = sceneWorld.CreateEntity().Unwrap();
    const auto second = sceneWorld.CreateEntity().Unwrap();
    const math::Quat rotation{0, 0, 0.7071067812F, 0.7071067812F};
    ASSERT_TRUE(
        sceneWorld.SetTransform(first, {.position = {10, 0, 0}, .rotation = rotation}).IsOk());
    ASSERT_TRUE(sceneWorld.SetTransform(second, {.position = {12, 0, 0}}).IsOk());
    SelectContextEntities(std::array{first, second});
    RunProductFrame();
    auto camera = domain.Viewport().ActiveCamera();
    camera.position = {0, 5, 10};
    camera.yawRadians = 0;
    camera.pitchRadians = -0.7853981634F;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.copy", services).IsOk());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    const auto rect = domain.Viewport().ActivePane()->geometry.imageRect;
    // The center ray from (0,5,10) at -45 degrees meets y=0 at (0,0,5).
    OpenViewportContext({(rect.min.x + rect.max.x) / 2, (rect.min.y + rect.max.y) / 2});
    camera.position = {20, 5, 10};
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    ClickProductTarget("editor.product.viewport.context_menu.item.edit.paste");
    const auto& copies = domain.EditContext().selection.selected;
    ASSERT_EQ(copies.size(), 2U);
    const auto* a = sceneWorld.GetWorld().TryGetComponent<scene::Transform>(copies[0]);
    const auto* b = sceneWorld.GetWorld().TryGetComponent<scene::Transform>(copies[1]);
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    EXPECT_NEAR(a->position.x, -1, 1e-4F);
    EXPECT_NEAR(a->position.y, 0, 1e-4F);
    EXPECT_NEAR(a->position.z, 5, 1e-4F);
    EXPECT_NEAR(b->position.x, 1, 1e-4F);
    EXPECT_NEAR(b->position.y, 0, 1e-4F);
    EXPECT_NEAR(b->position.z, 5, 1e-4F);
    EXPECT_NEAR(a->rotation.z, 0.7071067812F, 1e-5F);
    EXPECT_NEAR(a->rotation.w, 0.7071067812F, 1e-5F);
    EXPECT_NEAR(b->rotation.z, 0, 1e-5F);
    EXPECT_NEAR(b->rotation.w, 1, 1e-5F);
    EXPECT_EQ(sceneWorld.EntityCount(), 4U);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 1U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.undo");
    EXPECT_EQ(sceneWorld.EntityCount(), 2U);
    EXPECT_FALSE(domain.EditContext().commandStack.CanUndo());
}

TEST_F(EditorCommandMenusTest, ViewportPasteWithoutTargetPointPreservesCopiedWorldPosition) {
    viewportTextureAvailable = true;
    const auto first = sceneWorld.CreateEntity().Unwrap();
    const auto second = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetTransform(first, {.position = {10, 0, 0}}).IsOk());
    ASSERT_TRUE(sceneWorld.SetTransform(second, {.position = {12, 0, 0}}).IsOk());
    SelectContextEntities(std::array{first, second});
    RunProductFrame();
    auto camera = domain.Viewport().ActiveCamera();
    camera.position = {0, 5, 10};
    camera.yawRadians = 0;
    camera.pitchRadians = 0;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.copy", services).IsOk());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    const auto rect = domain.Viewport().ActivePane()->geometry.imageRect;
    // With no mesh and a horizontal center ray above y=0, there is no target point.
    OpenViewportContext({(rect.min.x + rect.max.x) / 2, (rect.min.y + rect.max.y) / 2});
    ClickProductTarget("editor.product.viewport.context_menu.item.edit.paste");
    const auto& copies = domain.EditContext().selection.selected;
    ASSERT_EQ(copies.size(), 2U);
    EXPECT_EQ(world.TryGetComponent<scene::Transform>(copies[0])->position,
              (math::float3{10, 0, 0}));
    EXPECT_EQ(world.TryGetComponent<scene::Transform>(copies[1])->position,
              (math::float3{12, 0, 0}));
    EXPECT_FALSE(sceneWorld.GetParent(copies[0]));
    EXPECT_FALSE(sceneWorld.GetParent(copies[1]));
    EXPECT_EQ(sceneWorld.EntityCount(), 4U);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 1U);
}

TEST_F(EditorCommandMenusTest, ViewportContextDeleteRemovesAllSelectedInOneUndoStep) {
    const auto a = sceneWorld.CreateEntity().Unwrap();
    const auto b = sceneWorld.CreateEntity().Unwrap();
    const auto aId = *sceneWorld.GetSceneId(a);
    const auto bId = *sceneWorld.GetSceneId(b);
    SelectContextEntities(std::array{a, b});
    RunProductFrame();
    const auto rect = domain.Viewport().ActivePane()->geometry.imageRect;
    OpenViewportContext({rect.min.x + 4, rect.min.y + 4});
    ClickProductTarget("editor.product.viewport.context_menu.item.duct.command.edit.delete");
    EXPECT_EQ(sceneWorld.EntityCount(), 0U);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 1U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.undo");
    EXPECT_EQ(sceneWorld.EntityCount(), 2U);
    EXPECT_TRUE(sceneWorld.FindBySceneId(aId).has_value());
    EXPECT_TRUE(sceneWorld.FindBySceneId(bId).has_value());
}

TEST_F(EditorCommandMenusTest, SceneActionGroupsAreAccessibleInMainAndContextMenus) {
    const std::array cases{std::pair{"Create", "Mesh"},
                           std::pair{"Create", "Environment"},
                           std::pair{"Object", "Transform"},
                           std::pair{"Object", "Parent"},
                           std::pair{"Viewport Empty", "Create"},
                           std::pair{"Viewport Selected", "Transform"},
                           std::pair{"Viewport Selected", "Parent"},
                           std::pair{"Hierarchy Row", "Create"},
                           std::pair{"Hierarchy Row", "Parent"},
                           std::pair{"Hierarchy Empty", "Create"}};
    for (const auto& [menuLabel, groupLabel] : cases) {
        SCOPED_TRACE(menuLabel);
        SCOPED_TRACE(groupLabel);
        const CommandMenuDescription* menu = nullptr;
        const auto found =
            std::ranges::find(kMainCommandMenus, menuLabel, &CommandMenuDescription::label);
        if (found != kMainCommandMenus.end())
            menu = &*found;
        for (const auto* contextMenu : kContextCommandMenus)
            if (contextMenu->label == menuLabel)
                menu = contextMenu;
        ASSERT_NE(menu, nullptr);
        auto tree = BuildCommandMenu(menu->children, domain.Commands(), domain.Bindings(),
                                     {.services = &services});
        ASSERT_TRUE(tree.IsOk()) << tree.GetError().Message();
        const auto* group = Find(tree.Unwrap(), groupLabel);
        ASSERT_NE(group, nullptr);
        EXPECT_FALSE(group->disabled);
        EXPECT_EQ(group->kind, editor_widgets::CommandMenuItemKind::Group);
        if (menuLabel == std::string_view{"Viewport Empty"} ||
            menuLabel == std::string_view{"Hierarchy Empty"}) {
            const auto environment = std::ranges::find(group->children, "Environment",
                                                       &editor_widgets::CommandMenuItem::id);
            ASSERT_NE(environment, group->children.end());
            EXPECT_FALSE(environment->disabled);
            EXPECT_EQ(environment->kind, editor_widgets::CommandMenuItemKind::Group);
        }
    }
}

TEST_F(EditorCommandMenusTest, EnvironmentMenusCreateOrSelectWithOneUndoableEdit) {
    RunProductFrame();
    ClickProductTarget("editor.product.main_menu.Scene.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Scene.popup.item.duct.command.scene.environment");
    ASSERT_EQ(sceneWorld.EntityCount(), 1U);
    const auto first = domain.EditContext().selection.primary;
    ASSERT_TRUE(first);
    const auto id = sceneWorld.GetSceneId(*first);
    ASSERT_TRUE(id);
    const auto* firstSky = world.TryGetComponent<scene::EnvironmentComponent>(*first);
    ASSERT_NE(firstSky, nullptr);
    EXPECT_EQ(firstSky->skyMode, scene::SkyMode::Physical);
    EXPECT_TRUE(firstSky->isActive);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 1U);

    ClickProductTarget("editor.product.main_menu.Create.popup.trigger");
    HoverProductTarget("editor.product.main_menu.Create.popup.item.Environment");
    ClickProductTarget("editor.product.main_menu.Create.popup.group.Environment.item."
                       "duct.command.create.environment.environment");
    ASSERT_EQ(sceneWorld.EntityCount(), 2U);
    const auto alternate = domain.EditContext().selection.primary;
    ASSERT_TRUE(alternate);
    EXPECT_NE(alternate, first);
    const auto* nextSky = world.TryGetComponent<scene::EnvironmentComponent>(*alternate);
    ASSERT_NE(nextSky, nullptr);
    EXPECT_FALSE(nextSky->isActive);
    EXPECT_EQ(nextSky->skyMode, scene::SkyMode::Physical);

    ClickProductTarget("editor.product.main_menu.Scene.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Scene.popup.item.duct.command.scene.environment");
    EXPECT_EQ(domain.EditContext().selection.primary, first);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 2U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.undo");
    EXPECT_EQ(sceneWorld.EntityCount(), 1U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.undo");
    EXPECT_EQ(sceneWorld.EntityCount(), 0U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.redo");
    const auto restored = sceneWorld.FindBySceneId(*id);
    ASSERT_TRUE(restored);
    const auto* restoredSky = world.TryGetComponent<scene::EnvironmentComponent>(*restored);
    ASSERT_NE(restoredSky, nullptr);
    EXPECT_EQ(restoredSky->skyMode, scene::SkyMode::Physical);
    EXPECT_TRUE(restoredSky->isActive);
}

TEST_F(EditorCommandMenusTest, IrradianceVolumeCreateSelectsDefaultBoxAndSupportsUndo) {
    RunProductFrame();
    ClickProductTarget("editor.product.main_menu.Create.popup.trigger");
    HoverProductTarget("editor.product.main_menu.Create.popup.item.Environment");
    ClickProductTarget("editor.product.main_menu.Create.popup.group.Environment.item."
                       "duct.command.create.environment.irradiance_volume");
    ASSERT_EQ(sceneWorld.EntityCount(), 1U);
    const auto entity = *domain.EditContext().selection.primary;
    EXPECT_EQ(sceneWorld.GetName(entity), "Irradiance Volume");
    ASSERT_NE(world.TryGetComponent<scene::IrradianceVolume>(entity), nullptr);
    const auto* transform = world.TryGetComponent<scene::Transform>(entity);
    ASSERT_NE(transform, nullptr);
    EXPECT_EQ(transform->scale, (math::float3{10, 4, 10}));
    EXPECT_EQ(transform->position, math::float3{});
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.undo");
    EXPECT_EQ(sceneWorld.EntityCount(), 0U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.redo");
    EXPECT_EQ(sceneWorld.EntityCount(), 1U);
}

TEST_F(EditorCommandMenusTest, IrradianceInspectorFitsRenderableBoundsAsOneUndoStep) {
    const auto mesh = SpawnContextBox({3, 7, -2}, "Architecture");
    ASSERT_TRUE(
        sceneWorld.SetTransform(mesh, {.position = {3, 7, -2}, .scale = {30, 14, 20}}).IsOk());
    RunProductFrame();
    ClickProductTarget("editor.product.main_menu.Create.popup.trigger");
    HoverProductTarget("editor.product.main_menu.Create.popup.item.Environment");
    ClickProductTarget("editor.product.main_menu.Create.popup.group.Environment.item."
                       "duct.command.create.environment.irradiance_volume");
    const auto entity = *domain.EditContext().selection.primary;
    InspectorUiState inspectorState;
    const auto projectInspector = [&] {
        scene::ComputeWorldTransforms(world).OnUpdate();
        const auto snapshot = CaptureProductFrameSnapshot(domain).Unwrap();
        const InspectorUiState state;
        return InspectorProjection::Project({.sceneWorld = &sceneWorld,
                                             .reflection = domain.Reflection(),
                                             .frame = snapshot.View(),
                                             .uiState = &state});
    };
    auto before = projectInspector();
    ASSERT_TRUE(before.IsOk()) << FormatError(before.GetError());
    const auto section = std::ranges::find(before.Unwrap().Model().sections, "Irradiance Volume",
                                           &inspector::SectionModel::title);
    ASSERT_NE(section, before.Unwrap().Model().sections.end());
    ASSERT_EQ(section->rows.size(), 6U);
    EXPECT_EQ(before.Unwrap().Model().sections.front().title, "Irradiance Volume");
    EXPECT_EQ(std::get<inspector::TextRowModel>(section->rows[0]).label, "Irradiance");
    EXPECT_EQ(std::get<inspector::TextRowModel>(section->rows[0]).value, "Not baked");
    const auto* spacing = std::get_if<inspector::FloatRowModel>(&section->rows[1]);
    ASSERT_NE(spacing, nullptr);
    EXPECT_EQ(spacing->label, "Probe Spacing");
    EXPECT_EQ(spacing->minimum, .25F);
    EXPECT_EQ(spacing->maximum, 8.0F);
    EXPECT_EQ(spacing->unit, editor_widgets::NumberUnit::Metres);
    const auto* axisScale = std::get_if<inspector::Float3RowModel>(&section->rows[2]);
    ASSERT_NE(axisScale, nullptr);
    EXPECT_EQ(axisScale->label, "Spacing Scale");
    EXPECT_EQ(axisScale->value, (math::float3{1, 1, 1}));
    EXPECT_EQ(axisScale->unit, editor_widgets::NumberUnit::None);
    EXPECT_EQ(std::get<inspector::TextRowModel>(section->rows[3]).label, "Probes");
    EXPECT_EQ(std::get<inspector::TextRowModel>(section->rows[4]).label, "Invalid Probes");
    EXPECT_EQ(std::get<inspector::TextRowModel>(section->rows[4]).value, "—");
    const auto& fit = std::get<inspector::ActionRowModel>(section->rows[5]);
    EXPECT_EQ(fit.label, "Bounds");
    const auto originalTransform = *world.TryGetComponent<scene::Transform>(entity);
    const auto undo = domain.EditContext().commandStack.GetUndoCursor();
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    InspectorIntentDispatcher dispatcher;
    const std::array<inspector::Intent, 1> intents{inspector::InvokeActionIntent{fit.key}};
    ASSERT_TRUE(RouteInspectorIntents({.dispatcher = &dispatcher,
                                       .state = &inspectorState,
                                       .projection = &before.Unwrap(),
                                       .sceneEdit = &domain.SceneEdit(),
                                       .intents = intents,
                                       .reflection = domain.Reflection(),
                                       .domain = &domain})
                    .IsOk());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    const auto* transform = world.TryGetComponent<scene::Transform>(entity);
    ASSERT_NE(transform, nullptr);
    EXPECT_EQ(transform->position, (math::float3{3, 7, -2}));
    EXPECT_EQ(transform->scale, (math::float3{34, 18, 24}));
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), undo + 1);
    auto after = projectInspector();
    ASSERT_TRUE(after.IsOk());
    const auto fitted = std::ranges::find(after.Unwrap().Model().sections, "Irradiance Volume",
                                          &inspector::SectionModel::title);
    EXPECT_EQ(std::get<inspector::TextRowModel>(fitted->rows[3]).value, "1,836");
    world.TryGetComponent<scene::IrradianceVolume>(entity)->spacing = 3;
    EXPECT_EQ(world.TryGetComponent<scene::Transform>(entity)->scale, (math::float3{34, 18, 24}));
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.undo");
    const auto* restored = world.TryGetComponent<scene::Transform>(entity);
    EXPECT_EQ(restored->position, originalTransform.position);
    EXPECT_EQ(restored->rotation, originalTransform.rotation);
    EXPECT_EQ(restored->scale, originalTransform.scale);
    world.TryGetComponent<scene::IrradianceVolume>(entity)->spacing = .25F;
    ASSERT_TRUE(sceneWorld
                    .SetTransform(entity, {.rotation = math::Quat::FromEuler(.2F, .3F, 0),
                                           .scale = {64, 64, 64}})
                    .IsOk());
    auto rejected = projectInspector();
    ASSERT_TRUE(rejected.IsOk());
    const auto invalid = std::ranges::find(rejected.Unwrap().Model().sections, "Irradiance Volume",
                                           &inspector::SectionModel::title);
    ASSERT_EQ(invalid->rows.size(), 7U);
    const auto& count = std::get<inspector::TextRowModel>(invalid->rows[3]);
    EXPECT_TRUE(count.error);
    EXPECT_EQ(count.value, "16,777,216 · Limit 32,768");
    EXPECT_EQ(std::get<inspector::TextRowModel>(invalid->rows[6]).value,
              "Rotation ignored. The volume is always axis-aligned.");
}

TEST_F(EditorCommandMenusTest, IrradianceBoxRequiresSelectionAndViewportVisibility) {
    viewportTextureAvailable = true;
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::IrradianceVolume>(entity).IsOk());
    ASSERT_TRUE(
        sceneWorld.SetTransform(entity, {.position = {1, .8F, 0}, .scale = {2, 2, 2}}).IsOk());
    scene::ComputeWorldTransforms(world).OnUpdate();
    auto camera = domain.Viewport().Camera(0);
    camera.position = {0, 1, 12};
    camera.yawRadians = camera.pitchRadians = 0;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    for (int phase = 0; phase < 3; ++phase) {
        SCOPED_TRACE(phase);
        if (phase == 1)
            SelectContextEntities(std::array{entity});
        if (phase == 2)
            domain.Viewport().SetIrradianceVolumesVisible(0, false);
        RunProductFrame();
        ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
        const auto bounds = domain.VolumeBounds(0);
        ASSERT_EQ(bounds.size(), phase == 1 ? 1U : 0U);
        if (!bounds.empty()) {
            EXPECT_EQ(bounds.front().bounds.min.x, 0);
            EXPECT_FLOAT_EQ(bounds.front().bounds.min.y, -.2F);
            EXPECT_EQ(bounds.front().bounds.min.z, -1);
            EXPECT_EQ(bounds.front().bounds.max, (math::float3{2, 1.8F, 1}));
        }
        ASSERT_TRUE(domain.EndFrame().IsOk());
        HoverProductTarget("editor.scene_viewport.layout");
        const auto* native = ImGui::GetCurrentContext()->HoveredWindow;
        ASSERT_NE(native, nullptr);
        const auto corner = ContextPointer({2, 1.8F, 1});
        bool drawn = false;
        for (const auto& vertex : native->DrawList->VtxBuffer)
            if ((vertex.col >> 24) != 0 && std::abs(vertex.pos.x - corner.x) < 2 &&
                std::abs(vertex.pos.y - corner.y) < 2)
                drawn = true;
        EXPECT_FALSE(drawn) << "Volume edges must not bypass scene depth through the UI canvas";
    }
}

TEST_F(EditorCommandMenusTest, IrradianceRotationWarningKeepsPropertyIdentityAcrossFrames) {
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::IrradianceVolume>(entity).IsOk());
    SelectContextEntities(std::array{entity});
    InspectorUiState state;
    const auto projectInspector = [&] {
        scene::ComputeWorldTransforms(world).OnUpdate();
        const auto snapshot = CaptureProductFrameSnapshot(domain).Unwrap();
        return InspectorProjection::Project({.sceneWorld = &sceneWorld,
                                             .reflection = domain.Reflection(),
                                             .frame = snapshot.View(),
                                             .uiState = &state});
    };
    const auto rotationKey = [](const auto& projection) {
        const auto& sections = projection.Model().sections;
        const auto section =
            std::ranges::find(sections, "Transform", &inspector::SectionModel::title);
        return std::get<inspector::RotationRowModel>(section->rows[1]).key;
    };
    auto before = projectInspector();
    ASSERT_TRUE(before.IsOk());
    const auto key = rotationKey(before.Unwrap());
    const inspector::OwnerObservation owner{
        .paneDrawn = true, .observedKey = key, .pointerInsideControl = true, .ownsEditFocus = true};
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    const std::array<inspector::Intent, 2> preview{
        inspector::EditPropertyIntent{key, inspector::PropertyEditPhase::Begin,
                                      math::Quat::Identity()},
        inspector::EditPropertyIntent{key, inspector::PropertyEditPhase::Update,
                                      math::Quat::FromEuler(.01F, 0, 0)}};
    ASSERT_TRUE(domain.SceneEdit()
                    .DispatchInspector(preview, owner, before.Unwrap(), *domain.Reflection())
                    .IsOk());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    auto during = projectInspector();
    ASSERT_TRUE(during.IsOk());
    const std::array<inspector::Intent, 1> commit{inspector::EditPropertyIntent{
        key, inspector::PropertyEditPhase::Commit, math::Quat::FromEuler(.01F, 0, 0)}};
    ASSERT_TRUE(domain.SceneEdit()
                    .DispatchInspector(commit, owner, during.Unwrap(), *domain.Reflection())
                    .IsOk());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    for (int frame = 0; frame < 5; ++frame) {
        SCOPED_TRACE(frame);
        RunProductFrame();
        auto projected = projectInspector();
        ASSERT_TRUE(projected.IsOk());
        EXPECT_EQ(rotationKey(projected.Unwrap()), key);
        const auto& sections = projected.Unwrap().Model().sections;
        const auto section =
            std::ranges::find(sections, "Irradiance Volume", &inspector::SectionModel::title);
        ASSERT_NE(section, sections.end());
        ASSERT_EQ(section->rows.size(), 7U);
        EXPECT_EQ(std::get<inspector::TextRowModel>(section->rows.back()).value,
                  "Rotation ignored. The volume is always axis-aligned.");
    }
}

TEST_F(EditorCommandMenusTest, VolumeBoundsRespectSelectionAndEachViewsShowFlags) {
    const auto gi = sceneWorld.CreateEntity().Unwrap();
    const auto reflection = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::IrradianceVolume>(gi).IsOk());
    ASSERT_TRUE(world.AddComponent<scene::ReflectionProbe>(reflection).IsOk());
    ASSERT_TRUE(
        sceneWorld.SetTransform(reflection, {.position = {1, 2, 3}, .scale = {4, 6, 8}}).IsOk());
    scene::ComputeWorldTransforms(world).OnUpdate();
    ASSERT_TRUE(domain.Viewport().SetLayout(scene_viewport::LayoutMode::TwoColumns).IsOk());
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    EXPECT_TRUE(domain.VolumeBounds(0).empty());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    SelectContextEntities(std::array{gi, reflection});
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    const auto bounds = domain.VolumeBounds(0);
    ASSERT_EQ(bounds.size(), 3U);
    EXPECT_EQ(bounds[1].bounds.min, (math::float3{-1, -1, -1}));
    EXPECT_EQ(bounds[1].bounds.max, (math::float3{3, 5, 7}));
    EXPECT_EQ(bounds[2].bounds.min, (math::float3{-.5F, -.5F, -.5F}));
    EXPECT_EQ(bounds[2].bounds.max, (math::float3{2.5F, 4.5F, 6.5F}));
    domain.Viewport().SetIrradianceVolumesVisible(0, false);
    EXPECT_EQ(domain.VolumeBounds(0).size(), 2U);
    domain.Viewport().SetReflectionProbesVisible(0, false);
    EXPECT_EQ(domain.VolumeBounds(0).size(), 2U); // Reflection Probes controls spheres, not boxes.
    EXPECT_EQ(domain.VolumeBounds(1).size(), 3U);
    ASSERT_TRUE(
        domain.SceneEdit().SetEntityVisible(*sceneWorld.GetSceneId(reflection), false).IsOk());
    EXPECT_TRUE(domain.VolumeBounds(0).empty());
    EXPECT_EQ(domain.VolumeBounds(1).size(), 1U);
    domain.Viewport().SetPrimaryOnly(true);
    EXPECT_TRUE(domain.VolumeBounds(1).empty());
    ASSERT_TRUE(domain.EndFrame().IsOk());
}

TEST_F(EditorCommandMenusTest, IrradianceShowIsPerViewportAndDoesNotEnterSceneHistory) {
    viewportTextureAvailable = true;
    RunProductFrame();
    ClickProductTarget("editor.scene_viewport.layout");
    ClickProductTarget("editor.scene_viewport.layout.popup.option.Four");
    const auto undo = domain.EditContext().commandStack.GetUndoCursor();
    const auto source = domain.EditContext().commandStack.SourceEditSequence();
    EXPECT_TRUE(domain.Viewport().IrradianceVolumesVisible(0));
    EXPECT_TRUE(domain.Viewport().IrradianceVolumesVisible(1));
    ClickProductTarget("editor.scene_viewport.show.0");
    ClickProductTarget("editor.scene_viewport.show.0.popup.item.irradiance_volumes");
    EXPECT_FALSE(domain.Viewport().IrradianceVolumesVisible(0));
    EXPECT_TRUE(domain.Viewport().IrradianceVolumesVisible(1));
    EXPECT_TRUE(domain.Viewport().ReflectionProbesVisible(0));
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), undo);
    EXPECT_EQ(domain.EditContext().commandStack.SourceEditSequence(), source);
}

TEST_F(EditorCommandMenusTest, VolumeBoundsShowIsPerViewAndSurvivesSelectionChanges) {
    viewportTextureAvailable = true;
    const auto gi = sceneWorld.CreateEntity().Unwrap();
    const auto reflection = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::IrradianceVolume>(gi).IsOk());
    ASSERT_TRUE(world.AddComponent<scene::ReflectionProbe>(reflection).IsOk());
    ASSERT_TRUE(sceneWorld.SetTransform(reflection, {.scale = {4, 4, 4}}).IsOk());
    scene::ComputeWorldTransforms(world).OnUpdate();
    SelectContextEntities(std::array{gi});
    RunProductFrame();
    ClickProductTarget("editor.scene_viewport.layout");
    ClickProductTarget("editor.scene_viewport.layout.popup.option.Four");
    const auto undo = domain.EditContext().commandStack.GetUndoCursor();
    const auto source = domain.EditContext().commandStack.SourceEditSequence();
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    EXPECT_EQ(domain.VolumeBounds(0).size(), 1U);
    ASSERT_TRUE(domain.EndFrame().IsOk());
    ClickProductTarget("editor.scene_viewport.show.0");
    ClickProductTarget("editor.scene_viewport.show.0.popup.item.volume_bounds");
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    EXPECT_TRUE(domain.VolumeBounds(0).empty());
    EXPECT_EQ(domain.VolumeBounds(1).size(), 1U);
    EXPECT_FALSE(domain.Viewport().BoundsVisible(0));
    ASSERT_TRUE(domain.EndFrame().IsOk());
    SelectContextEntities(std::array{reflection});
    RunProductFrame();
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    EXPECT_TRUE(domain.VolumeBounds(0).empty());
    EXPECT_EQ(domain.VolumeBounds(1).size(), 2U);
    ASSERT_TRUE(domain.EndFrame().IsOk());
    ClickProductTarget("editor.scene_viewport.show.0");
    ClickProductTarget("editor.scene_viewport.show.0.popup.item.volume_bounds");
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    EXPECT_EQ(domain.VolumeBounds(0).size(), 2U);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), undo);
    EXPECT_EQ(domain.EditContext().commandStack.SourceEditSequence(), source);
    ASSERT_TRUE(domain.EndFrame().IsOk());
}

TEST_F(EditorCommandMenusTest, ReflectionProbeIsReachableThroughCreateEnvironmentMenu) {
    ASSERT_EQ(sceneWorld.EntityCount(), 0U);
    RunProductFrame();
    ClickProductTarget("editor.product.main_menu.Create.popup.trigger");
    HoverProductTarget("editor.product.main_menu.Create.popup.item.Environment");
    ClickProductTarget("editor.product.main_menu.Create.popup.group.Environment.item."
                       "duct.command.create.environment.reflection_probe");
    ASSERT_EQ(sceneWorld.EntityCount(), 1U);
    const auto& selection = domain.EditContext().selection;
    ASSERT_TRUE(selection.primary.has_value());
    EXPECT_NE(world.TryGetComponent<scene::ReflectionProbe>(*selection.primary), nullptr);
    const auto probe = *selection.primary;
    const auto id = *sceneWorld.GetSceneId(probe);
    ASSERT_TRUE(sceneWorld.SetName(probe, "Courtyard").IsOk());
    for (const bool hasLight : {false, true}) {
        SCOPED_TRACE(hasLight);
        if (hasLight)
            ASSERT_TRUE(world.AddComponent<scene::DirectionalLight>(probe).IsOk());
        auto snapshot = CaptureProductFrameSnapshot(domain).Unwrap();
        const HierarchyUiState state;
        auto hierarchy = HierarchyProjection::Project(
            {.sceneWorld = &sceneWorld, .frame = snapshot.View(), .uiState = &state});
        ASSERT_TRUE(hierarchy.IsOk()) << hierarchy.GetError().Message();
        bool found = false;
        for (const auto& row : hierarchy.Unwrap().Model().rows) {
            if (hierarchy.Unwrap().Resolve(row.key).Unwrap().entity == id) {
                found = true;
                EXPECT_EQ(row.kind, hasLight ? hierarchy::RowKind::Light
                                             : hierarchy::RowKind::ReflectionProbe);
            }
        }
        ASSERT_TRUE(found);
        const auto rowTarget = HierarchyTarget(probe);
        HoverProductTarget(rowTarget);
        RunProductFrame(rowTarget);
        ASSERT_TRUE(observedTarget.has_value()) << rowTarget;
        const auto* native = ImGui::GetCurrentContext()->HoveredWindow;
        ASSERT_NE(native, nullptr);
        const auto icon = fixture.icons
                              .Icon(hasLight ? ui_theme::EditorIconRole::EditorLight
                                             : ui_theme::EditorIconRole::EditorReflectionProbe)
                              .Unwrap();
        const auto drawn = dgui::test::FindWindowIconRect(
            native->Name, {icon.uv.u0, icon.uv.v0, icon.uv.u1, icon.uv.v1}, *observedTarget);
        ASSERT_TRUE(drawn.has_value()) << "Hierarchy must draw the component identity SVG";
        EXPECT_FLOAT_EQ(drawn->Width(), 15);
        EXPECT_FLOAT_EQ(drawn->Height(), 15);
    }
}

TEST_F(EditorCommandMenusTest, SceneEntityIdentityMatchesHierarchyDrawingAndInspector) {
    using Kind = hierarchy::RowKind;
    using Role = ui_theme::EditorIconRole;
    const auto created = sceneWorld.CreateEntity();
    ASSERT_TRUE(created.IsOk());
    const auto entity = created.Unwrap();
    SelectContextEntities(std::array{entity});
    const auto id = *sceneWorld.GetSceneId(entity);
    RunProductFrame();
    const auto target = HierarchyTarget(entity);
    HoverProductTarget(target);

    const auto verify = [&]<typename... Components>(Kind kind, Role role) {
        SCOPED_TRACE(static_cast<int>(kind));
        ASSERT_TRUE((world.AddComponent<Components>(entity).IsOk() && ...));
        const auto snapshot = CaptureProductFrameSnapshot(domain).Unwrap();
        const HierarchyUiState hierarchyState;
        const auto rows = HierarchyProjection::Project(
            {.sceneWorld = &sceneWorld, .frame = snapshot.View(), .uiState = &hierarchyState});
        ASSERT_TRUE(rows.IsOk()) << FormatError(rows.GetError());
        const auto& projected = rows.Unwrap();
        const auto row = std::ranges::find_if(projected.Model().rows, [&](const auto& candidate) {
            return projected.Resolve(candidate.key).Unwrap().entity == id;
        });
        ASSERT_NE(row, projected.Model().rows.end());
        EXPECT_EQ(row->kind, kind);

        const InspectorUiState inspectorState;
        const auto inspector = InspectorProjection::Project({.sceneWorld = &sceneWorld,
                                                             .reflection = domain.Reflection(),
                                                             .frame = snapshot.View(),
                                                             .uiState = &inspectorState});
        ASSERT_TRUE(inspector.IsOk()) << FormatError(inspector.GetError());
        EXPECT_EQ(inspector.Unwrap().Model().identity.icon, role);

        RunProductFrame(target);
        ASSERT_TRUE(observedTarget.has_value());
        const auto* window = ImGui::GetCurrentContext()->HoveredWindow;
        ASSERT_NE(window, nullptr);
        const auto icon = fixture.icons.Icon(role);
        ASSERT_TRUE(icon.IsOk()) << FormatError(icon.GetError());
        const auto [u0, v0, u1, v1] = icon.Unwrap().uv;
        const auto drawn =
            dgui::test::FindWindowIconRect(window->Name, {u0, v0, u1, v1}, *observedTarget);
        ASSERT_TRUE(drawn.has_value());
        EXPECT_EQ(drawn->Width(), 15.0F);
        EXPECT_EQ(drawn->Height(), 15.0F);
        ASSERT_TRUE((world.RemoveComponent<Components>(entity).IsOk() && ...));
    };
    using scene::DirectionalLight, scene::EnvironmentComponent, scene::IrradianceVolume,
        scene::MeshRenderer, scene::PointLight, scene::RectangleLight, scene::ReflectionProbe,
        scene::SpotLight;
    verify(Kind::Object, Role::EditorObject);
    verify.operator()<MeshRenderer>(Kind::Geometry, Role::EditorGeometry);
    verify.operator()<camera::CameraComponent>(Kind::Camera, Role::EditorCamera);
    verify.operator()<EnvironmentComponent>(Kind::Environment, Role::EditorEnvironment);
    verify.operator()<DirectionalLight>(Kind::Light, Role::EditorLight);
    verify.operator()<PointLight>(Kind::PointLight, Role::EditorPointLight);
    verify.operator()<SpotLight>(Kind::SpotLight, Role::EditorSpotLight);
    verify.operator()<RectangleLight>(Kind::RectangleLight, Role::EditorAreaLight);
    verify.operator()<ReflectionProbe>(Kind::ReflectionProbe, Role::EditorReflectionProbe);
    verify.operator()<IrradianceVolume>(Kind::IrradianceVolume, Role::EditorIrradianceVolume);
    verify.operator()<DirectionalLight, MeshRenderer>(Kind::Light, Role::EditorLight);
    verify.operator()<camera::CameraComponent, MeshRenderer>(Kind::Camera, Role::EditorCamera);
    verify.operator()<EnvironmentComponent, MeshRenderer>(Kind::Environment,
                                                          Role::EditorEnvironment);
    verify.operator()<ReflectionProbe, MeshRenderer>(Kind::ReflectionProbe,
                                                     Role::EditorReflectionProbe);
    verify.operator()<RectangleLight, SpotLight, PointLight, DirectionalLight>(
        Kind::RectangleLight, Role::EditorAreaLight);
}

} // namespace duct::editor::product_test
