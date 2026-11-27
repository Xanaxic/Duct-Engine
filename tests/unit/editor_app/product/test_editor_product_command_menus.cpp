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

TEST_F(EditorCommandMenusTest, ReservedCommandsAreExactlyTheUnregisteredEntries) {
    std::function<void(std::span<const CommandMenuDescription>)> check;
    check = [&](std::span<const CommandMenuDescription> entries) {
        for (const auto& entry : entries) {
            if (!entry.stableName.empty()) {
                const bool found = domain.Commands().Find(entry.stableName).IsOk();
                EXPECT_EQ(found, !entry.reserved) << entry.stableName;
            }
            check(entry.children);
        }
    };
    check(kMainCommandMenus);
    for (const auto* menu : kContextCommandMenus)
        check(std::span{menu, 1});
}

TEST_F(EditorCommandMenusTest, SettingsTitleDragMovesTheModalAndReopeningCentersIt) {
    ClickProductTarget("editor.global_toolbar.settings");
    RunProductFrame("editor.settings.shell");
    const auto initial = dgui::test::OpenPopupRect();
    ASSERT_TRUE(initial);
    EXPECT_FLOAT_EQ(initial->Width(), 732);
    EXPECT_FLOAT_EQ(initial->Height(), 488);
    auto& io = ImGui::GetIO();
    const float x = initial->min.x + 100, y = initial->min.y + 20;
    io.AddMousePosEvent(x, y);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RunProductFrame();
    io.AddMousePosEvent(x + 70, y + 40);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RunProductFrame();
    RunProductFrame();
    const auto moved = dgui::test::OpenPopupRect();
    ASSERT_TRUE(moved);
    EXPECT_NEAR(moved->min.x - initial->min.x, 70, 1);
    EXPECT_NEAR(moved->min.y - initial->min.y, 40, 1);
    ClickProductTarget("editor.settings.shell");
    ASSERT_FALSE(surface->HasModal());
    ClickProductTarget("editor.global_toolbar.settings");
    RunProductFrame();
    const auto reopened = dgui::test::OpenPopupRect();
    ASSERT_TRUE(reopened);
    EXPECT_FLOAT_EQ(reopened->min.x, initial->min.x);
    EXPECT_FLOAT_EQ(reopened->min.y, initial->min.y);
}

TEST_F(EditorCommandMenusTest, SettingsEscapeClosesTheSelectBeforeTheModal) {
    ClickProductTarget("editor.global_toolbar.settings");
    ASSERT_TRUE(surface->HasModal());
    ClickProductTarget("editor.settings.field.9");
    RunProductFrame("editor.settings.field.9.popup.option.125");
    ASSERT_TRUE(observedTarget);
    ASSERT_EQ(GImGui->OpenPopupStack.Size, 2);
    auto& io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiKey_Escape, true);
    RunProductFrame();
    EXPECT_TRUE(surface->HasModal());
    EXPECT_EQ(GImGui->OpenPopupStack.Size, 1);
    io.AddKeyEvent(ImGuiKey_Escape, false);
    RunProductFrame("editor.settings.field.9");
    io.AddKeyEvent(ImGuiKey_Escape, true);
    RunProductFrame();
    EXPECT_FALSE(surface->HasModal());
    EXPECT_EQ(GImGui->OpenPopupStack.Size, 0);
}

TEST_F(EditorCommandMenusTest, SettingsCommandsOpenTheirPageAndModalBlocksTheToolbar) {
    auto file = Build("File");
    auto edit = Build("Edit");
    ASSERT_TRUE(file.IsOk());
    ASSERT_TRUE(edit.IsOk());
    const auto* projectSettings = Find(file.Unwrap(), kProjectSettingsCommand);
    const auto* preferences = Find(edit.Unwrap(), kPreferencesCommand);
    ASSERT_NE(projectSettings, nullptr);
    ASSERT_NE(preferences, nullptr);
    EXPECT_FALSE(projectSettings->disabled);
    EXPECT_FALSE(preferences->disabled);
    EXPECT_EQ(preferences->shortcut, "Ctrl+,");

    ClickProductTarget("editor.product.main_menu.File.popup.trigger");
    ClickProductTarget(
        "editor.product.main_menu.File.popup.item.duct.command.file.project_settings");
    ASSERT_TRUE(surface->HasModal());
    RunProductFrame("settings.aa.taa");
    ClickProductTarget("editor.global_toolbar.workspace.profiler");
    EXPECT_EQ(surface->ActivePage(), WorkspacePage::Scene);
    RunProductFrame("editor.settings.reset_page");
    ASSERT_TRUE(observedTarget);
    const auto modal = dgui::test::OpenPopupRect();
    ASSERT_TRUE(modal);
    EXPECT_FLOAT_EQ(modal->max.x - observedTarget->max.x, 14);
    ClickProductTarget("editor.settings.shell");
    ASSERT_FALSE(surface->HasModal());

    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.preferences");
    ASSERT_TRUE(surface->HasModal());
    RunProductFrame("editor.settings.field.9");
    ASSERT_TRUE(observedTarget);
    EXPECT_FLOAT_EQ(observedTarget->Width(), 180.0F);
    const float controlX = observedTarget->min.x;
    RunProductFrame("editor.settings.shell");
    ASSERT_TRUE(observedTarget);
    auto& mouse = ImGui::GetIO();
    mouse.AddMousePosEvent(observedTarget->min.x - 100.0F,
                           (observedTarget->min.y + observedTarget->max.y) * 0.5F);
    RunProductFrame();
    mouse.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RunProductFrame();
    mouse.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RunProductFrame();
    mouse.AddInputCharactersUTF8("display adaptive");
    RunProductFrame("editor.settings.field.3");
    ClickProductTarget("editor.settings.nav.3");
    RunProductFrame("editor.settings.field.10");
    ASSERT_TRUE(observedTarget);
    EXPECT_FLOAT_EQ(observedTarget->Width(), 112.0F);
    EXPECT_FLOAT_EQ(observedTarget->min.x, controlX);
    ClickProductTarget("editor.settings.shell");

    ClickProductTarget("editor.global_toolbar.settings");
    ASSERT_TRUE(surface->HasModal());
    RunProductFrame("editor.settings.field.10");
}

TEST_F(EditorCommandMenusTest, LightingOrderAndAutoPreviewCheckUseExistingCommandProjection) {
    const auto scene =
        std::ranges::find(kMainCommandMenus, "Scene", &CommandMenuDescription::label);
    ASSERT_NE(scene, kMainCommandMenus.end());
    const auto lighting =
        std::ranges::find(scene->children, "Lighting", &CommandMenuDescription::label);
    ASSERT_NE(lighting, scene->children.end());
    const std::array labels{
        "Bake", "Bake Lightmaps Only", "Rebuild All", "", "Preview", "Auto Preview",
        "",     "Cancel Bake",         "Clear Baked"};
    ASSERT_EQ(lighting->children.size(), labels.size());
    for (std::size_t i = 0; i < labels.size(); ++i)
        EXPECT_EQ(lighting->children[i].label, labels[i]) << i;
    for (const bool checked : {false, true}) {
        auto tree = BuildProductMenuCommands(*scene, {.autoPreview = checked}, domain.Commands(),
                                             domain.Bindings(), {.services = &services}, true);
        ASSERT_TRUE(tree.IsOk());
        const auto* group = Find(tree.Unwrap(), "Lighting");
        ASSERT_NE(group, nullptr);
        ASSERT_EQ(group->children.size(), labels.size());
        const auto& bake = group->children[0];
        EXPECT_EQ(bake.id, "duct.command.scene.lighting.bake");
        EXPECT_EQ(bake.label, "Bake");
        EXPECT_EQ(group->children[1].id, "duct.command.scene.lighting.bake_lightmaps");
        EXPECT_EQ(group->children[2].id, "duct.command.scene.lighting.rebuild_all");
        EXPECT_EQ(group->children[7].id, "duct.command.scene.lighting.cancel");
        const auto& preview = group->children[4];
        EXPECT_EQ(preview.id, "duct.command.scene.lighting.preview");
        EXPECT_TRUE(preview.shortcut.empty());
        const auto& automatic = group->children[5];
        EXPECT_EQ(automatic.id, "duct.command.scene.lighting.auto");
        EXPECT_EQ(automatic.checked, std::optional{checked});
        EXPECT_FALSE(automatic.disabled);
        EXPECT_TRUE(automatic.shortcut.empty());
        const auto& clear = group->children[8];
        EXPECT_EQ(clear.id, "duct.command.scene.lighting.clear");
        EXPECT_TRUE(clear.disabled);
        EXPECT_EQ(clear.disabledReason, "No baked lighting in this scene");
    }
    const auto active = domain.Documents().ActiveDocument();
    domain.Documents().SetActiveDocument({});
    const auto command = domain.Commands().Find("duct.command.scene.lighting.auto");
    ASSERT_TRUE(command.IsOk());
    const auto unavailable =
        domain.Commands().CanExecute(command.Unwrap(), {.services = &services});
    ASSERT_TRUE(unavailable.IsOk());
    EXPECT_FALSE(unavailable.Unwrap().executable);
    domain.Documents().SetActiveDocument(active);
}

TEST_F(EditorCommandMenusTest, SaveRowShowsCtrlS) {
    auto tree = Build("File");
    ASSERT_TRUE(tree.IsOk()) << tree.GetError().Message();
    const auto* save = Find(tree.Unwrap(), "duct.command.file.save");
    ASSERT_NE(save, nullptr);
    EXPECT_EQ(save->shortcut, "Ctrl+S");
}

TEST_F(EditorCommandMenusTest, ImportSlotShowsWorkspaceChordAndUnavailableReasonWithoutProjection) {
    const auto file = std::ranges::find(kMainCommandMenus, "File", &CommandMenuDescription::label);
    ASSERT_NE(file, kMainCommandMenus.end());
    auto tree = BuildProductMenuCommands(*file, {}, domain.Commands(), domain.Bindings(),
                                         {.services = &services}, true);
    ASSERT_TRUE(tree.IsOk()) << tree.GetError().Message();
    const auto* item = Find(tree.Unwrap(), CommandMenuSlotId(CommandMenuSlot::ImportAsset));
    ASSERT_NE(item, nullptr);
    EXPECT_EQ(item->kind, editor_widgets::CommandMenuItemKind::Command);
    EXPECT_EQ(item->shortcut, "Ctrl+Shift+I");
    EXPECT_TRUE(item->disabled);
    EXPECT_EQ(item->disabledReason, "Open a Content folder in the Asset Browser");
}

TEST_F(EditorCommandMenusTest, ImportSlotProjectsAvailabilityAndWorkspaceChord) {
    const auto file = std::ranges::find(kMainCommandMenus, "File", &CommandMenuDescription::label);
    ASSERT_NE(file, kMainCommandMenus.end());
    for (const bool canImport : {false, true}) {
        const ProductMenuModel model{
            .importAsset = {.executable = canImport,
                            .reason =
                                canImport ? "" : "Open a Content folder in the Asset Browser"}};
        for (const bool interactionEnabled : {false, true}) {
            auto tree = BuildProductMenuCommands(*file, model, domain.Commands(), domain.Bindings(),
                                                 {.services = &services}, interactionEnabled);
            ASSERT_TRUE(tree.IsOk()) << tree.GetError().Message();
            const auto* item = Find(tree.Unwrap(), CommandMenuSlotId(CommandMenuSlot::ImportAsset));
            ASSERT_NE(item, nullptr);
            EXPECT_EQ(item->disabled, !canImport || !interactionEnabled);
            EXPECT_EQ(item->shortcut, "Ctrl+Shift+I");
            if (item->disabled) {
                EXPECT_FALSE(item->disabledReason.empty());
            }
        }
    }
}

TEST_F(EditorCommandMenusTest, ImportSlotClickProducesOneProductSlotIntent) {
    ASSERT_TRUE(DrawImportMenu(true, "test.product.import_menu.item.file.import_asset").IsOk());
    ASSERT_TRUE(observedTarget);
    const auto rect = *observedTarget;
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent((rect.min.x + rect.max.x) * 0.5F, (rect.min.y + rect.max.y) * 0.5F);
    ASSERT_TRUE(DrawImportMenu(false).IsOk());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    auto pressed = DrawImportMenu(false);
    ASSERT_TRUE(pressed.IsOk());
    EXPECT_TRUE(pressed.Unwrap().intents.empty());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    auto clicked = DrawImportMenu(false);
    ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
    ASSERT_EQ(clicked.Unwrap().intents.size(), 1U);
    EXPECT_TRUE(std::holds_alternative<ImportAssetIntent>(clicked.Unwrap().intents.front()));
    auto following = DrawImportMenu(false);
    ASSERT_TRUE(following.IsOk());
    EXPECT_TRUE(following.Unwrap().intents.empty());
}

TEST_F(EditorCommandMenusTest, UndoRowShowsCtrlZ) {
    auto tree = Build("Edit");
    ASSERT_TRUE(tree.IsOk()) << tree.GetError().Message();
    const auto* undo = Find(tree.Unwrap(), "duct.command.edit.undo");
    ASSERT_NE(undo, nullptr);
    EXPECT_EQ(undo->shortcut, "Ctrl+Z");
}

TEST_F(EditorCommandMenusTest, RenameRequiresOneSelectionAndDisplaysF2) {
    const auto a = sceneWorld.CreateEntity().Unwrap();
    const auto b = sceneWorld.CreateEntity().Unwrap();
    const std::array entities{a, b};
    SelectContextEntities(entities);
    const auto ids = domain.SceneEdit().SelectedSceneIds();
    auto model = BuildProductMenuModel(*paneRegistry, workspaceSession->AcceptedState(), ids);
    ASSERT_TRUE(model.IsOk());
    const auto menu = std::ranges::find(kMainCommandMenus, "Edit", &CommandMenuDescription::label);
    ASSERT_NE(menu, kMainCommandMenus.end());
    auto tree = BuildProductMenuCommands(*menu, model.Unwrap(), domain.Commands(),
                                         domain.Bindings(), {.services = &services}, true);
    ASSERT_TRUE(tree.IsOk());
    const auto* rename = Find(tree.Unwrap(), "edit.rename_entity");
    ASSERT_NE(rename, nullptr);
    EXPECT_TRUE(rename->disabled);
    EXPECT_EQ(rename->disabledReason, "Select one object");
    EXPECT_EQ(rename->shortcut, "F2");
}

class HierarchyRenameMenuTest : public EditorCommandMenusTest,
                                public ::testing::WithParamInterface<std::string_view> {};
TEST_P(HierarchyRenameMenuTest, StartsNativeHierarchyEditorThroughProductSurface) {
    viewportTextureAvailable = true;
    const auto entity = SpawnContextBox({}, "Original");
    const std::array selected{entity};
    SelectContextEntities(selected);
    RunProductFrame();
    std::string target;
    if (GetParam() == "Edit") {
        ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
        target = "editor.product.main_menu.Edit.popup.item.edit.rename_entity";
    } else if (GetParam() == "Viewport") {
        OpenViewportContext(ContextPointer({}));
        target = "editor.product.viewport.context_menu.item.edit.rename_entity";
    } else {
        RightClickHierarchy(entity);
        target = "editor.product.hierarchy.context_menu.item.edit.rename_entity";
    }
    ClickProductTarget(target);
    EXPECT_TRUE(surface->HasPendingInputActivation());
    RunProductFrame();
    RunProductFrame();
    ASSERT_NE(GImGui->ActiveId, 0U);
    EXPECT_EQ(GImGui->InputTextState.ID, GImGui->ActiveId);
    EXPECT_EQ(GImGui->InputTextState.TextLen, 8);
    EXPECT_EQ(sceneWorld.GetName(entity), "Original");
}

TEST_F(EditorCommandMenusTest, RenameFromEditMenuRevealsSelectedChildOfCollapsedParent) {
    const auto parent = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(parent, "Parent").IsOk());
    ASSERT_TRUE(sceneWorld.SetName(child, "Child").IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());
    RunProductFrame();
    const auto parentTarget = HierarchyTarget(parent);
    RunProductFrame(parentTarget);
    ASSERT_TRUE(observedTarget);
    const auto parentRect = *observedTarget;
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent(parentRect.min.x + 28, (parentRect.min.y + parentRect.max.y) * 0.5F);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RunProductFrame();
    const std::array selected{child};
    SelectContextEntities(selected);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.edit.rename_entity");
    RunProductFrame();
    RunProductFrame();
    ASSERT_NE(GImGui->ActiveId, 0U);
    EXPECT_EQ(GImGui->InputTextState.ID, GImGui->ActiveId);
    EXPECT_EQ(GImGui->InputTextState.TextLen, 5);
    EXPECT_EQ(sceneWorld.GetName(child), "Child");
}

TEST_F(EditorCommandMenusTest, UndoBecomesAvailableAfterUndoableDelete) {
    auto tree = Build("Edit");
    ASSERT_TRUE(tree.IsOk());
    const auto* undo = Find(tree.Unwrap(), "duct.command.edit.undo");
    ASSERT_NE(undo, nullptr);
    EXPECT_TRUE(undo->disabled);
    EXPECT_EQ(undo->disabledReason, "Nothing to undo");
    auto begun = domain.BeginFrame(engine);
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    auto selected =
        domain.SceneEdit().RequestSelection({.targets = {*sceneWorld.GetSceneId(entity)}});
    ASSERT_TRUE(selected.IsOk()) << selected.GetError().Message();
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.delete", services).IsOk());
    auto after = Build("Edit");
    ASSERT_TRUE(after.IsOk());
    const auto* available = Find(after.Unwrap(), "duct.command.edit.undo");
    ASSERT_NE(available, nullptr);
    EXPECT_FALSE(available->disabled);
    EXPECT_TRUE(available->disabledReason.empty());
    ASSERT_TRUE(domain.EndFrame().IsOk());
}

TEST_F(EditorCommandMenusTest, ReservedRowClickProducesNoActivatedId) {
    auto tree = Build("File");
    ASSERT_TRUE(tree.IsOk());
    const auto* reserved = Find(tree.Unwrap(), "duct.command.file.new_scene");
    ASSERT_NE(reserved, nullptr);
    ASSERT_TRUE(reserved->disabled);
    ASSERT_EQ(reserved->disabledReason, "Not available yet");
    ASSERT_TRUE(
        DrawMenu(tree.Unwrap(), true, "test.product.command_menu.item." + std::string(reserved->id))
            .IsOk());
    ASSERT_TRUE(observedTarget.has_value());
    const auto rect = *observedTarget;
    const dgui::Vec2 point{(rect.min.x + rect.max.x) * 0.5F, (rect.min.y + rect.max.y) * 0.5F};
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent(point.x, point.y);
    ASSERT_TRUE(DrawMenu(tree.Unwrap(), false).IsOk());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    ASSERT_TRUE(DrawMenu(tree.Unwrap(), false).IsOk());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    auto clicked = DrawMenu(tree.Unwrap(), false);
    ASSERT_TRUE(clicked.IsOk());
    EXPECT_FALSE(clicked.Unwrap().activatedId.has_value());
}

TEST_F(EditorCommandMenusTest, SaveRowClickCommitsOneAuthoredSceneSave) {
    // Warm the catalog before counting authored commits; the initial query has no receipt id.
    RunProductFrame();
    const auto before = domain.ProjectAssets().OperationReceipt().operationId;
    ClickProductTarget("editor.product.main_menu.File.popup.trigger");
    ClickProductTarget("editor.product.main_menu.File.popup.item.duct.command.file.save");
    const auto saves = domain.ProjectAssets().OperationReceipt().operationId - before;
    EXPECT_EQ(saves, 1U);
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Main.ductscene"));
}

TEST_F(EditorCommandMenusTest, CreateMeshBoxMenuSelectsOriginBoxAndUndoesOnce) {
    ASSERT_EQ(sceneWorld.EntityCount(), 0U);
    RunProductFrame();
    ClickProductTarget("editor.product.main_menu.Create.popup.trigger");
    HoverProductTarget("editor.product.main_menu.Create.popup.item.Mesh");
    ClickProductTarget(
        "editor.product.main_menu.Create.popup.group.Mesh.item.duct.command.create.mesh.box");
    ASSERT_EQ(sceneWorld.EntityCount(), 1U);
    const auto& selection = domain.EditContext().selection;
    ASSERT_TRUE(selection.primary.has_value());
    ASSERT_EQ(selection.selected.size(), 1U);
    EXPECT_EQ(selection.selected.front(), *selection.primary);
    const auto* transform = world.TryGetComponent<scene::Transform>(*selection.primary);
    ASSERT_NE(transform, nullptr);
    EXPECT_EQ(transform->position, (math::float3{0.0F, 0.0F, 0.0F}));
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 1U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.undo");
    EXPECT_EQ(sceneWorld.EntityCount(), 0U);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 0U);
}

TEST_F(EditorCommandMenusTest, TopCreatePointMakesAnEnabledRootLightAtOrigin) {
    RunProductFrame();
    const auto create = [&] {
        ClickProductTarget("editor.product.main_menu.Create.popup.trigger");
        HoverProductTarget("editor.product.main_menu.Create.popup.item.Light");
        ClickProductTarget("editor.product.main_menu.Create.popup.group.Light.item."
                           "duct.command.create.light.point");
    };
    create();
    ASSERT_TRUE(domain.EditContext().selection.primary.has_value());
    const auto entity = *domain.EditContext().selection.primary;
    EXPECT_EQ(sceneWorld.GetName(entity), "Point Light");
    EXPECT_FALSE(sceneWorld.GetParent(entity));
    const auto* light = world.TryGetComponent<scene::PointLight>(entity);
    ASSERT_NE(light, nullptr);
    EXPECT_FLOAT_EQ(light->intensity, 2.0F);
    EXPECT_FLOAT_EQ(light->range, 5.0F);
    EXPECT_EQ(light->color, (math::float3{1, 1, 1}));
    EXPECT_TRUE(light->enabled);
    const auto* pose = world.TryGetComponent<scene::Transform>(entity);
    ASSERT_NE(pose, nullptr);
    EXPECT_EQ(pose->position, (math::float3{}));
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 1U);

    viewportTextureAvailable = true;
    auto before = domain.Viewport().ActiveCamera();
    before.position = {3, 2, 9};
    before.yawRadians = before.pitchRadians = 0;
    before.horizontalFovRadians = math::kPi / 2;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, before).IsOk());
    RunProductFrame();
    create();
    ASSERT_TRUE(domain.EditContext().selection.primary);
    const auto duplicate = *domain.EditContext().selection.primary;
    const auto id = *sceneWorld.GetSceneId(duplicate);
    EXPECT_EQ(sceneWorld.GetName(duplicate), "Point Light.001");
    const auto framed = domain.Viewport().ActiveCamera();
    const auto size = domain.Viewport().ActiveCameraSize();
    ASSERT_TRUE(size);
    const float aspect = std::max(1.0F, static_cast<float>(size->width) / size->height);
    // At 90° horizontal FOV, a unit sphere requires distance sqrt(1 + aspect²).
    const float distance = std::sqrt(1.0F + aspect * aspect);
    EXPECT_NEAR(framed.focusDistance, distance, 1e-5F);
    EXPECT_NEAR(framed.position.z, distance, 1e-5F);
    EXPECT_NEAR(framed.position.x, 0, 1e-5F);
    EXPECT_NEAR(framed.position.y, 0, 1e-5F);

    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    ASSERT_TRUE(domain.Viewport().SetCamera(0, before).IsOk());
    ASSERT_TRUE(
        domain.CommandRouter().ExecuteByName("duct.command.view.frame_selected", services).IsOk());
    EXPECT_NEAR(domain.Viewport().ActiveCamera().focusDistance, distance, 1e-5F);
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.undo", services).IsOk());
    EXPECT_FALSE(sceneWorld.FindBySceneId(id));
    ASSERT_TRUE(sceneWorld.SetName(entity, "Renamed").IsOk()); // Redo must not reclaim a name.
    ASSERT_TRUE(domain.Viewport().SetCamera(0, before).IsOk());
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.redo", services).IsOk());
    const auto redone = sceneWorld.FindBySceneId(id);
    ASSERT_TRUE(redone);
    EXPECT_EQ(sceneWorld.GetName(*redone), "Point Light.001");
    EXPECT_EQ(world.TryGetComponent<scene::Transform>(*redone)->position, (math::float3{}));
    EXPECT_EQ(domain.Viewport().ActiveCamera().position, before.position);
    ASSERT_TRUE(domain.EndFrame().IsOk());
}

TEST_F(EditorCommandMenusTest, HierarchyEmptyCreatesSpotAtOriginWithDefaultRoll) {
    RunProductFrame();
    HoverProductTarget("editor.scene.hierarchy.empty");
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    RunProductFrame();
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    RunProductFrame();
    constexpr auto createTarget = "editor.product.hierarchy.empty_context_menu.item.Create";
    constexpr auto lightTarget =
        "editor.product.hierarchy.empty_context_menu.group.Create.item.Light";
    HoverProductTarget(createTarget);
    HoverProductTarget(lightTarget);
    ClickProductTarget("editor.product.hierarchy.empty_context_menu.group.Create.group."
                       "Light.item.duct.command.create.light.spot");
    ASSERT_TRUE(domain.EditContext().selection.primary.has_value());
    const auto entity = *domain.EditContext().selection.primary;
    EXPECT_FALSE(sceneWorld.GetParent(entity));
    EXPECT_EQ(sceneWorld.GetName(entity), "Spot Light");
    const auto* light = world.TryGetComponent<scene::SpotLight>(entity);
    ASSERT_NE(light, nullptr);
    EXPECT_FLOAT_EQ(light->intensity, 2.0F);
    EXPECT_FLOAT_EQ(light->range, 5.0F);
    const auto& transform = *world.TryGetComponent<scene::Transform>(entity);
    EXPECT_EQ(transform.position, (math::float3{}));
    const float q = std::sqrt(0.5F);
    EXPECT_NEAR(std::abs(math::Dot(transform.rotation, math::Quat{q, 0, 0, q})), 1.0F, 1e-6F);
}

class RectangleOriginMenuTest : public EditorCommandMenusTest,
                                public ::testing::WithParamInterface<bool> {};

TEST_P(RectangleOriginMenuTest, CreatesRootAndUndoRedoKeepsTheIdentity) {
    RunProductFrame();
    if (GetParam()) {
        HoverProductTarget("editor.scene.hierarchy.empty");
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
        RunProductFrame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
        RunProductFrame();
        HoverProductTarget("editor.product.hierarchy.empty_context_menu.item.Create");
        HoverProductTarget("editor.product.hierarchy.empty_context_menu.group.Create.item.Light");
        ClickProductTarget("editor.product.hierarchy.empty_context_menu.group.Create.group."
                           "Light.item.duct.command.create.light.rectangle");
    } else {
        ClickProductTarget("editor.product.main_menu.Create.popup.trigger");
        HoverProductTarget("editor.product.main_menu.Create.popup.item.Light");
        ClickProductTarget("editor.product.main_menu.Create.popup.group.Light.item."
                           "duct.command.create.light.rectangle");
    }
    const auto selected = domain.EditContext().selection.primary;
    ASSERT_TRUE(selected.has_value());
    const auto id = *sceneWorld.GetSceneId(*selected);
    const auto check = [&](auto entity) {
        EXPECT_FALSE(sceneWorld.GetParent(entity));
        EXPECT_EQ(sceneWorld.GetName(entity), "Rectangle Light");
        const auto* light = world.TryGetComponent<scene::RectangleLight>(entity);
        ASSERT_NE(light, nullptr);
        EXPECT_EQ(light->color, (math::float3{1, 1, 1}));
        EXPECT_FLOAT_EQ(light->luminance, 10.0F);
        EXPECT_FLOAT_EQ(light->width, 0.6F);
        EXPECT_FLOAT_EQ(light->height, 0.3F);
        EXPECT_FLOAT_EQ(light->range, 5.0F);
        EXPECT_TRUE(light->enabled);
        const auto* transform = world.TryGetComponent<scene::Transform>(entity);
        ASSERT_NE(transform, nullptr);
        EXPECT_EQ(transform->position, (math::float3{}));
        EXPECT_NEAR(transform->rotation.RotateVector({0, 0, 1}).y, -1.0F, 1e-6F);
    };
    check(*selected);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 1U);
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.undo", services).IsOk());
    EXPECT_FALSE(sceneWorld.FindBySceneId(id));
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.redo", services).IsOk());
    const auto redone = sceneWorld.FindBySceneId(id);
    ASSERT_TRUE(redone.has_value());
    check(*redone);
    ASSERT_TRUE(domain.EndFrame().IsOk());
}

TEST_F(EditorCommandMenusTest, LightMenuUsesTheSameVisibleCreateTreeAtFourEntrances) {
    RunProductFrame();
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    const auto top = std::ranges::find(kMainCommandMenus, "Create", &CommandMenuDescription::label);
    ASSERT_NE(top, kMainCommandMenus.end());
    std::vector<CommandMenuTree> menus;
    for (const auto* description :
         {&*top, &kHierarchyEmptyMenu, &kViewportEmptyMenu, &kViewportSelectedMenu}) {
        auto tree = BuildProductMenuCommands(
            *description,
            {.placeLocalLight = editor_framework::CommandAvailability{.executable = true}},
            domain.Commands(), domain.Bindings(), {.services = &services}, true);
        ASSERT_TRUE(tree.IsOk()) << FormatError(tree.GetError());
        menus.push_back(std::move(tree).Unwrap());
    }
    const auto compare = [&](auto&& self, auto a, auto b) -> void {
        ASSERT_EQ(a.size(), b.size());
        for (std::size_t i = 0; i < a.size(); ++i) {
            SCOPED_TRACE(a[i].label);
            EXPECT_EQ(a[i].label, b[i].label);
            EXPECT_EQ(a[i].kind, b[i].kind);
            EXPECT_EQ(a[i].disabled, b[i].disabled);
            self(self, a[i].children, b[i].children);
        }
    };
    for (std::size_t i = 1; i < menus.size(); ++i) {
        const auto& tree = menus[i];
        ASSERT_EQ(tree.items.front().label, "Create");
        if (i >= 2)
            EXPECT_EQ(tree.items[1].kind, editor_widgets::CommandMenuItemKind::Separator);
        compare(compare, std::span<const editor_widgets::CommandMenuItem>{menus[0].items},
                tree.items.front().children);
    }
    for (const auto* menu : {&kViewportEmptyMenu, &kViewportSelectedMenu}) {
        const auto tree = BuildProductMenuCommands(
            *menu,
            {.placeLocalLight =
                 editor_framework::CommandAvailability{.reason = "No placement point"}},
            domain.Commands(), domain.Bindings(), {.services = &services}, true);
        ASSERT_TRUE(tree.IsOk());
        auto children = tree.Unwrap().items.front().children;
        auto light = std::ranges::find(children, "Light", &editor_widgets::CommandMenuItem::label);
        ASSERT_NE(light, children.end());
        ASSERT_EQ(light->children.size(), 4U);
        EXPECT_FALSE(light->children[0].disabled);
        EXPECT_EQ(light->children[1].id, CommandMenuSlotId(CommandMenuSlot::PlacePointLight));
        EXPECT_EQ(light->children[2].id, CommandMenuSlotId(CommandMenuSlot::PlaceSpotLight));
        EXPECT_EQ(light->children[3].id, CommandMenuSlotId(CommandMenuSlot::PlaceRectangleLight));
        EXPECT_EQ(light->children[3].label, "Rectangle");
        for (const auto& item : light->children.subspan(1)) {
            EXPECT_TRUE(item.disabled);
            EXPECT_EQ(item.disabledReason, "No placement point");
        }
    }
    auto missing = BuildProductMenuCommands(kViewportSelectedMenu, {}, domain.Commands(),
                                            domain.Bindings(), {.services = &services}, true);
    EXPECT_TRUE(missing.IsErr());
    const std::array leaves{
        CommandMenuDescription{.label = "Lamp", .slot = static_cast<CommandMenuSlot>(-1)}};
    const std::array groups{CommandMenuDescription{.label = "Light", .children = leaves}};
    const auto unknown =
        BuildProductMenuCommands({.label = "Create", .children = groups}, {}, domain.Commands(),
                                 domain.Bindings(), {.services = &services}, true);
    EXPECT_TRUE(unknown.IsErr());
    ASSERT_TRUE(domain.EndFrame().IsOk());
}

using PlacementLight = editor_documents::LocalLightKind;

class ViewportLocalLightMenuTest
    : public EditorCommandMenusTest,
      public ::testing::WithParamInterface<std::tuple<bool, PlacementLight>> {};

TEST_P(ViewportLocalLightMenuTest, CreatesFromTheFrozenPointWithoutMovingTheCamera) {
    const auto [mesh, kind] = GetParam();
    const bool point = kind == PlacementLight::Point;
    const bool spot = kind == PlacementLight::Spot;
    viewportTextureAvailable = true;
    auto camera = domain.Viewport().ActiveCamera();
    camera.position = mesh ? math::float3{0, 0, 4} : math::float3{0, 5, 10};
    camera.yawRadians = 0;
    camera.pitchRadians = mesh ? 0 : -math::kPi / 4.0F;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    if (mesh)
        SpawnContextBox({}, "Target");
    RunProductFrame();
    const auto rect = domain.Viewport().ActivePane()->geometry.imageRect;
    OpenViewportContext({(rect.min.x + rect.max.x) / 2, (rect.min.y + rect.max.y) / 2});
    EXPECT_EQ(domain.EditContext().selection.HasSelection(), mesh);
    camera.position.x = 3.0F;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    HoverProductTarget("editor.product.viewport.context_menu.item.Create");
    HoverProductTarget("editor.product.viewport.context_menu.group.Create.item.Light");
    const auto slot = point  ? CommandMenuSlot::PlacePointLight
                      : spot ? CommandMenuSlot::PlaceSpotLight
                             : CommandMenuSlot::PlaceRectangleLight;
    ClickProductTarget(
        std::string("editor.product.viewport.context_menu.group.Create.group.Light.item.") +
        std::string(CommandMenuSlotId(slot)));
    const auto primary = domain.EditContext().selection.primary;
    ASSERT_TRUE(primary.has_value());
    EXPECT_EQ(sceneWorld.GetName(*primary), point  ? "Point Light"
                                            : spot ? "Spot Light"
                                                   : "Rectangle Light");
    EXPECT_EQ(world.HasComponent<scene::SpotLight>(*primary), spot);
    EXPECT_EQ(world.HasComponent<scene::PointLight>(*primary), point);
    EXPECT_EQ(world.HasComponent<scene::RectangleLight>(*primary), !point && !spot);
    const auto& pose = *world.TryGetComponent<scene::Transform>(*primary);
    EXPECT_NEAR(pose.position.x, 0, 1e-4F);
    EXPECT_NEAR(pose.position.y, 0, 1e-4F);
    EXPECT_NEAR(pose.position.z, mesh ? (point ? 1.25F : 0.60F) : 5.0F, 1e-4F);
    const auto axis = pose.rotation.RotateVector({0, 0, 1});
    EXPECT_NEAR(axis.y, !point && !mesh ? -1.0F : 0.0F, 1e-5F);
    EXPECT_NEAR(axis.z, !point && !mesh ? 0.0F : 1.0F, 1e-5F);
    const auto up = pose.rotation.RotateVector({0, 1, 0});
    EXPECT_NEAR(up.y, !point && !mesh ? 0.0F : 1.0F, 1e-5F);
    EXPECT_NEAR(up.z, !point && !mesh ? 1.0F : 0.0F, 1e-5F);
    EXPECT_EQ(domain.Viewport().ActiveCamera().position, camera.position);
}

TEST_F(EditorCommandMenusTest, DeletedAndUndoneViewportTargetNeverRequalifiesButPasteKeepsPoint) {
    viewportTextureAvailable = true;
    const auto source = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetTransform(source, {.position = {8, 0, 0}}).IsOk());
    auto camera = domain.Viewport().ActiveCamera();
    camera.position = {0, 0, 4};
    camera.yawRadians = camera.pitchRadians = 0;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    const auto box = SpawnContextBox({}, "Pick target");
    const auto boxId = *sceneWorld.GetSceneId(box);
    SelectContextEntities(std::array{source});
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.copy", services).IsOk());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    RunProductFrame();
    OpenViewportContext(ContextPointer({0, 0, 0.5F}));
    ASSERT_EQ(domain.EditContext().selection.primary, box);

    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.delete", services).IsOk());
    EXPECT_FALSE(sceneWorld.FindBySceneId(boxId));
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.undo", services).IsOk());
    ASSERT_TRUE(sceneWorld.FindBySceneId(boxId));
    ASSERT_TRUE(domain.EndFrame().IsOk());
    const auto undo = domain.EditContext().commandStack.GetUndoCursor();
    HoverProductTarget("editor.product.viewport.context_menu.item.Create");
    HoverProductTarget("editor.product.viewport.context_menu.group.Create.item.Light");
    ClickProductTarget("editor.product.viewport.context_menu.group.Create.group.Light.item.create."
                       "light.place_point");
    ClickProductTarget("editor.product.viewport.context_menu.group.Create.group.Light.item.create."
                       "light.place_rectangle");
    EXPECT_EQ(sceneWorld.EntityCount(), 2U);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), undo);
    ASSERT_TRUE(IsProductPopupOpen("editor.product.viewport.context_menu"));
    ClickProductTarget("editor.product.viewport.context_menu.item.edit.paste");
    ASSERT_EQ(sceneWorld.EntityCount(), 3U);
    const auto& transform =
        *world.TryGetComponent<scene::Transform>(*domain.EditContext().selection.primary);
    EXPECT_NEAR(transform.position.x, 0.0F, 1e-4F);
    EXPECT_NEAR(transform.position.y, 0.0F, 1e-4F);
    EXPECT_NEAR(transform.position.z, 0.5F, 1e-4F);
}

TEST_F(EditorCommandMenusTest, RectangleSnapshotDoesNotRequalifyWhenViewportSlotReturns) {
    viewportTextureAvailable = true;
    auto& viewport = domain.Viewport();
    ASSERT_TRUE(viewport.SetLayout(scene_viewport::LayoutMode::TwoColumns).IsOk());
    auto camera = viewport.Camera(1);
    camera.projection = ViewportProjection::Perspective;
    camera.position = {0, 0, 4};
    camera.yawRadians = camera.pitchRadians = 0;
    ASSERT_TRUE(viewport.SetCamera(1, camera).IsOk());
    const auto box = SpawnContextBox({}, "Right viewport target");
    RunProductFrame();
    ASSERT_TRUE(viewport.Pane(1).has_value());
    const auto rect = viewport.Pane(1)->geometry.imageRect;
    const dgui::Vec2 center{(rect.min.x + rect.max.x) * .5F, (rect.min.y + rect.max.y) * .5F};
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    auto picked = domain.ApplyViewportContextSelection(
        {.imageRect = rect, .input = {.pointerPosition = center}, .slot = 1});
    ASSERT_TRUE(picked.IsOk()) << picked.GetError().Message();
    ASSERT_TRUE(picked.Unwrap().lightPlacement.has_value());
    ASSERT_EQ(picked.Unwrap().lightPlacement->target, box);
    ASSERT_TRUE(domain.LocalLightPlacementAvailability(picked.Unwrap().lightPlacement).executable);
    ASSERT_TRUE(viewport.SetLayout(scene_viewport::LayoutMode::Single).IsOk());
    EXPECT_EQ(domain.LocalLightPlacementAvailability(picked.Unwrap().lightPlacement).reason,
              "No placement point");
    ASSERT_TRUE(viewport.SetLayout(scene_viewport::LayoutMode::TwoColumns).IsOk());
    EXPECT_EQ(domain.LocalLightPlacementAvailability(picked.Unwrap().lightPlacement).reason,
              "No placement point");
    const auto undo = domain.EditContext().commandStack.GetUndoCursor();
    ASSERT_TRUE(domain
                    .PlaceLocalLight(editor_documents::LocalLightKind::Rectangle,
                                     picked.Unwrap().lightPlacement)
                    .IsOk());
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), undo);
    EXPECT_EQ(sceneWorld.EntityCount(), 1U);
    ASSERT_TRUE(picked.Unwrap().pastePosition.has_value());
    EXPECT_NEAR(picked.Unwrap().pastePosition->z, .5F, 1e-4F);
    ASSERT_TRUE(domain.EndFrame().IsOk());
}

TEST_F(EditorCommandMenusTest, MarkerCenterDisablesPlacementButRemainsThePastePoint) {
    viewportTextureAvailable = true;
    const auto source = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetTransform(source, {.position = {8, 0, 0}}).IsOk());
    const auto marker = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::DirectionalLight>(marker).IsOk());
    ASSERT_TRUE(sceneWorld.SetTransform(marker, {.position = {0, 0, 1}}).IsOk());
    scene::ComputeWorldTransforms compute(world);
    compute.OnUpdate();
    auto camera = domain.Viewport().ActiveCamera();
    camera.position = {0, 0, 4};
    camera.yawRadians = camera.pitchRadians = 0;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    SelectContextEntities(std::array{source});
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.copy", services).IsOk());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    RunProductFrame();
    OpenViewportContext(ContextPointer({0, 0, 1}));
    ASSERT_EQ(domain.EditContext().selection.primary, marker);
    HoverProductTarget("editor.product.viewport.context_menu.item.Create");
    HoverProductTarget("editor.product.viewport.context_menu.group.Create.item.Light");
    constexpr auto spot = "editor.product.viewport.context_menu.group.Create.group.Light.item."
                          "create.light.place_spot";
    HoverProductTarget(spot);
    EXPECT_TRUE(HoveredPopupDrawsTooltipToHost());
    ClickProductTarget(spot);
    EXPECT_EQ(sceneWorld.EntityCount(), 2U);
    EXPECT_FALSE(domain.EditContext().commandStack.CanUndo());
    ClickProductTarget("editor.product.viewport.context_menu.item.edit.paste");
    ASSERT_EQ(sceneWorld.EntityCount(), 3U);
    const auto& pose =
        *world.TryGetComponent<scene::Transform>(*domain.EditContext().selection.primary);
    EXPECT_EQ(pose.position, (math::float3{0, 0, 1}));
}

TEST_F(EditorCommandMenusTest, ViewportEmptyParallelRayDisablesLocalLightsWithoutFallback) {
    viewportTextureAvailable = true;
    auto camera = domain.Viewport().ActiveCamera();
    camera.position = {0, 3, 4};
    camera.yawRadians = camera.pitchRadians = 0;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    RunProductFrame();
    OpenViewportContext(ContextPointer({0, 3, 0}));
    ASSERT_FALSE(domain.EditContext().selection.HasSelection());
    HoverProductTarget("editor.product.viewport.context_menu.item.Create");
    HoverProductTarget("editor.product.viewport.context_menu.group.Create.item.Light");
    constexpr auto point = "editor.product.viewport.context_menu.group.Create.group.Light.item."
                           "create.light.place_point";
    HoverProductTarget(point);
    EXPECT_TRUE(HoveredPopupDrawsTooltipToHost());
    ClickProductTarget(point);
    EXPECT_EQ(sceneWorld.EntityCount(), 0U);
    EXPECT_FALSE(domain.EditContext().commandStack.CanUndo());
}

TEST_F(EditorCommandMenusTest, CreateDirectionalLightMenuSelectsLightAndSupportsUndoRedo) {
    ASSERT_EQ(sceneWorld.EntityCount(), 0U);
    viewportTextureAvailable = true;
    auto initialCamera = domain.Viewport().Camera(0);
    initialCamera.position = {4, 3, 9};
    initialCamera.yawRadians = 0.2F;
    initialCamera.pitchRadians = -0.1F;
    initialCamera.focusDistance = 6;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, initialCamera).IsOk());
    RunProductFrame();
    ClickProductTarget("editor.product.main_menu.Create.popup.trigger");
    HoverProductTarget("editor.product.main_menu.Create.popup.item.Light");
    ClickProductTarget("editor.product.main_menu.Create.popup.group.Light.item."
                       "duct.command.create.light.directional");
    ASSERT_EQ(sceneWorld.EntityCount(), 1U);
    const auto& selection = domain.EditContext().selection;
    ASSERT_TRUE(selection.primary.has_value());
    ASSERT_EQ(selection.selected.size(), 1U);
    EXPECT_EQ(selection.selected.front(), *selection.primary);
    const auto id = *sceneWorld.GetSceneId(*selection.primary);
    EXPECT_EQ(sceneWorld.GetName(*selection.primary), "Directional Light");
    const auto* light = world.TryGetComponent<scene::DirectionalLight>(*selection.primary);
    ASSERT_NE(light, nullptr);
    EXPECT_FALSE(light->castsShadow);
    EXPECT_FLOAT_EQ(light->shadowDepthBias, 1.0F);
    EXPECT_FLOAT_EQ(light->shadowNormalOffset, 1.0F);
    const auto* pose = world.TryGetComponent<scene::Transform>(*selection.primary);
    ASSERT_NE(pose, nullptr);
    const auto frozenPosition = pose->position;
    const auto& camera = domain.Viewport().ActiveCamera();
    const auto focus =
        camera.position + BuildViewportCameraAxes(camera).forward * camera.focusDistance;
    EXPECT_EQ(frozenPosition, (math::float3{}));
    EXPECT_NEAR(focus.x, 0, 1e-5F);
    EXPECT_NEAR(focus.y, 0, 1e-5F);
    EXPECT_NEAR(focus.z, 0, 1e-5F);
    const auto emitted = pose->rotation.RotateVector({0, 0, 1});
    EXPECT_NEAR(emitted.y, -1, 1e-5F);
    auto snapshot = CaptureProductFrameSnapshot(domain).Unwrap();
    const HierarchyUiState hierarchyState;
    auto hierarchy =
        HierarchyProjection::Project(
            {.sceneWorld = &sceneWorld, .frame = snapshot.View(), .uiState = &hierarchyState})
            .Unwrap();
    bool found = false;
    for (const auto& row : hierarchy.Model().rows) {
        const auto address = hierarchy.Resolve(row.key).Unwrap();
        if (address.entity == id) {
            found = true;
            EXPECT_EQ(row.kind, hierarchy::RowKind::Light);
        }
    }
    EXPECT_TRUE(found);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 1U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.undo");
    EXPECT_EQ(sceneWorld.EntityCount(), 0U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.redo");
    const auto restored = sceneWorld.FindBySceneId(id);
    ASSERT_TRUE(restored.has_value());
    EXPECT_EQ(sceneWorld.GetName(*restored), "Directional Light");
    ASSERT_NE(world.TryGetComponent<scene::DirectionalLight>(*restored), nullptr);
    EXPECT_FALSE(world.TryGetComponent<scene::DirectionalLight>(*restored)->castsShadow);
    EXPECT_EQ(world.TryGetComponent<scene::Transform>(*restored)->position, frozenPosition);
}

TEST_F(EditorCommandMenusTest, SelectAllDeleteAndUndoUseTheAuthoredScene) {
    viewportTextureAvailable = true;
    ASSERT_EQ(sceneWorld.EntityCount(), 0U);
    const auto a = sceneWorld.CreateEntity().Unwrap();
    const auto b = sceneWorld.CreateEntity().Unwrap();
    const auto aId = *sceneWorld.GetSceneId(a);
    const auto bId = *sceneWorld.GetSceneId(b);
    RunProductFrame();
    const auto observations = dguiRuntime.InputObservations();
    const auto hierarchy =
        std::ranges::find(observations, paneKeys.hierarchy.value, &dgui::InputObservation::scope);
    ASSERT_NE(hierarchy, observations.end());
    const auto rect = hierarchy->rect;
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent((rect.min.x + rect.max.x) * 0.5F, (rect.min.y + rect.max.y) * 0.5F);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RunProductFrame();
    ASSERT_EQ(inputSession.FocusedPane(window->Id()), paneKeys.hierarchy);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.select_all");
    EXPECT_EQ(inputSession.FocusedPane(window->Id()), paneKeys.hierarchy);
    ASSERT_EQ(domain.EditContext().selection.selected.size(), 2U);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 0U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.delete");
    EXPECT_EQ(inputSession.FocusedPane(window->Id()), paneKeys.hierarchy);
    ASSERT_EQ(sceneWorld.EntityCount(), 0U);
    EXPECT_FALSE(sceneWorld.FindBySceneId(aId).has_value());
    EXPECT_FALSE(sceneWorld.FindBySceneId(bId).has_value());
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 1U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.undo");
    EXPECT_EQ(inputSession.FocusedPane(window->Id()), paneKeys.hierarchy);
    EXPECT_EQ(sceneWorld.EntityCount(), 2U);
    EXPECT_TRUE(sceneWorld.FindBySceneId(aId).has_value());
    EXPECT_TRUE(sceneWorld.FindBySceneId(bId).has_value());
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 0U);
}

TEST_F(EditorCommandMenusTest, HoveringAnotherChromeChipSwitchesTheOpenMenu) {
    RunProductFrame();
    ClickProductTarget("editor.product.main_menu.File.popup.trigger");
    ASSERT_TRUE(IsProductPopupOpen("editor.product.main_menu.File.popup"));
    HoverProductTarget("editor.product.main_menu.Edit.popup.trigger");
    EXPECT_FALSE(IsProductPopupOpen("editor.product.main_menu.File.popup"));
    EXPECT_TRUE(IsProductPopupOpen("editor.product.main_menu.Edit.popup"));
}

TEST_F(EditorCommandMenusTest, ResetRowOpensConfirmationWithoutChangingLayout) {
    RunProductFrame();
    const auto revision = workspaceSession->Revision();
    ClickProductTarget("editor.product.main_menu.Window.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Window.popup.item.window.reset_workspace_layout");
    RunProductFrame();
    EXPECT_TRUE(surface->HasModal());
    EXPECT_NE(ImGui::GetTopMostPopupModal(), nullptr);
    EXPECT_EQ(workspaceSession->Revision(), revision);
}

TEST_F(EditorCommandMenusTest, SceneToolsProjectRegisteredAvailability) {
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    auto snapshot = CaptureProductFrameSnapshot(domain);
    ASSERT_TRUE(snapshot.IsOk());
    auto projected =
        ProjectSceneControls(snapshot.Unwrap().View(), {}, {}, domain.SceneEdit().ToolSettings(),
                             domain.Commands(), domain.Bindings(), {.services = &services});
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const std::array<bool, kSceneToolCount> expected{true, true, true, true, false, false, true};
    EXPECT_EQ(projected.Unwrap().toolbox.toolEnabled, expected);
    ASSERT_TRUE(domain.EndFrame().IsOk());
}

TEST_F(EditorCommandMenusTest, DisabledSiblingHoverKeepsTheSubmenuOpen) {
    RunProductFrame();
    ClickProductTarget("editor.product.main_menu.Window.popup.trigger");
    HoverProductTarget("editor.product.main_menu.Window.popup.item.window.panels");
    RunProductFrame();
    ASSERT_EQ(GImGui->OpenPopupStack.size(), 2);
    const auto child = GImGui->OpenPopupStack.back().PopupId;
    HoverProductTarget(
        "editor.product.main_menu.Window.popup.item.duct.command.window.save_layout");
    RunProductFrame();
    EXPECT_TRUE(std::ranges::any_of(GImGui->OpenPopupStack,
                                    [child](const auto& popup) { return popup.PopupId == child; }));
}

INSTANTIATE_TEST_SUITE_P(Entries, HierarchyRenameMenuTest,
                         ::testing::Values(std::string_view{"Edit"}, std::string_view{"Viewport"},
                                           std::string_view{"Hierarchy"}));

INSTANTIATE_TEST_SUITE_P(Entrance, RectangleOriginMenuTest, ::testing::Bool());

INSTANTIATE_TEST_SUITE_P(EntranceAndKind, ViewportLocalLightMenuTest,
                         ::testing::Combine(::testing::Bool(),
                                            ::testing::Values(PlacementLight::Point,
                                                              PlacementLight::Spot,
                                                              PlacementLight::Rectangle)));

} // namespace duct::editor::product_test
