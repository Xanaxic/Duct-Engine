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

void EditorCommandMenusTest::SetUp() {
    EditorProductPathTest::SetUp();
    if (IsSkipped() || HasFatalFailure()) {
        return;
    }
    auto initialized = domain.Initialize(engine);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    ASSERT_TRUE(chrome.Initialize(*window, {}).IsOk());
    managedWindow.window = window->Id();
    services = {.theme = &fixture.theme,
                .reflection = domain.Reflection(),
                .editContext = &domain.EditContext(),
                .input = domain.InputSystem(),
                .tools = &domain.Tools(),
                .documents = &domain.Documents(),
                .projectSession = &domain.ProjectSession(),
                .ownerWindow = &*window};
    PaneRegistry registry;
    paneKeys = std::move(RegisterScenePanes(registry, paneFrameContext)).Unwrap();
    paneRegistry.emplace(std::move(registry.Freeze()).Unwrap());
    auto layout = ResolveProductLayout(1280, 720, test::MakeLayoutScale());
    ASSERT_TRUE(layout.IsOk());
    auto defaults =
        BuildDefaultSceneWorkspaceLayout(*paneRegistry, paneKeys, layout.Unwrap().workspaceMetrics);
    ASSERT_TRUE(defaults.IsOk());
    auto session = workspace::Session::Create({.layout = std::move(defaults.Unwrap().layout),
                                               .anchors = defaults.Unwrap().anchors,
                                               .toolStation = {}},
                                              *paneRegistry);
    ASSERT_TRUE(session.IsOk());
    workspaceSession.emplace(std::move(session).Unwrap());
    auto created = ProductSurface::Create({.paneRegistry = &*paneRegistry,
                                           .workspaceSession = &*workspaceSession,
                                           .paneFrameContext = &paneFrameContext,
                                           .paneKeys = paneKeys});
    ASSERT_TRUE(created.IsOk());
    surface.emplace(std::move(created).Unwrap());
}

void EditorCommandMenusTest::TearDown() {
    surface.reset();
    if (domain.IsFrameActive()) {
        EXPECT_TRUE(domain.AbortFrame().IsOk());
    }
    domain.Shutdown();
    EditorProductPathTest::TearDown();
}

auto EditorCommandMenusTest::Build(std::string_view label) -> Result<CommandMenuTree> {
    const auto menu = std::ranges::find(kMainCommandMenus, label, &CommandMenuDescription::label);
    if (menu == kMainCommandMenus.end()) {
        return Result<CommandMenuTree>::Err(ErrorCode::InvalidData, "Missing menu",
                                            ErrorSubsystem::Editor);
    }
    return BuildCommandMenu(menu->children, domain.Commands(), domain.Bindings(),
                            {.services = &services});
}

auto EditorCommandMenusTest::Find(const CommandMenuTree& tree, std::string_view name)
    -> const editor_widgets::CommandMenuItem* {
    const auto item = std::ranges::find(tree.items, name, &editor_widgets::CommandMenuItem::id);
    return item == tree.items.end() ? nullptr : &*item;
}

void EditorCommandMenusTest::RunProductFrame(std::string_view observeTarget) {
    dgui::test::BeginNativeFrame();
    auto frame = dgui::test::BeginFrame(dguiRuntime, fixture.ui);
    ASSERT_TRUE(frame.IsOk()) << frame.GetError().Message();
    observedTarget.reset();
    if (!observeTarget.empty()) {
        ASSERT_TRUE(frame.Unwrap().ObserveSemanticTarget(observeTarget).IsOk());
    }
    auto begun = domain.BeginFrame(engine);
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    domain.Viewport().BeginViewportLayoutFrame();
    auto snapshot = CaptureProductFrameSnapshot(domain);
    ASSERT_TRUE(snapshot.IsOk());
    auto style = styleSheet.Resolve(
        {.theme = &fixture.theme, .dpiGeneration = frame.Unwrap().Context().RuntimeGeneration()});
    ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
    services.dguiFrame = &frame.Unwrap();
    std::array<ui_runtime::UiTextureHandle, kViewportSlotCount> viewportTextures{};
    if (viewportTextureAvailable) {
        viewportTextures.fill(
            ui_runtime::UiTextureHandle::Unpack(tests::ui_draw::kDefaultTextureHandleBase));
    }
    auto drawn = surface->Draw({.engine = &engine,
                                .domain = &domain,
                                .settings = &settings,
                                .services = &services,
                                .chrome = &chrome,
                                .managedWindows = &managedWindow,
                                .dguiFrame = &frame.Unwrap(),
                                .style = &style.Unwrap().get(),
                                .frame = snapshot.Unwrap().View(),
                                .frameDeltaSeconds = 1.0F / 60.0F,
                                .viewportTextures = viewportTextures,
                                .viewportContextMenu = std::exchange(contextRequest, std::nullopt),
                                .inputSession = &inputSession});
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    if (!observeTarget.empty()) {
        auto target = frame.Unwrap().ObservedSemanticTarget();
        ASSERT_TRUE(target.IsOk()) << observeTarget << ": " << target.GetError().Message();
        observedTarget = target.Unwrap().logicalRect;
    }
    ASSERT_TRUE(frame.Unwrap().End().IsOk());
    dgui::test::EndNativeFrame();
    auto committed = surface->Commit({.engine = &engine,
                                      .domain = &domain,
                                      .chrome = &chrome,
                                      .managedWindows = &managedWindow,
                                      .services = &services,
                                      .settings = &settings,
                                      .requestPlayMode = {}});
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    auto published = surface->PublishInputFocus(inputSession, dguiRuntime.InputObservations(),
                                                managedWindow, window->Id());
    ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
    ASSERT_TRUE(domain.EndFrame().IsOk());
    services.dguiFrame = nullptr;
}

auto EditorCommandMenusTest::SpawnContextBox(math::float3 position, std::string_view name)
    -> ecs::EntityHandle {
    EXPECT_TRUE(domain.BeginFrame(engine).IsOk());
    EXPECT_TRUE(domain.SceneEdit().CreateBox().IsOk());
    const auto entity = *domain.EditContext().selection.primary;
    EXPECT_TRUE(sceneWorld.SetTransform(entity, {.position = position}).IsOk());
    EXPECT_TRUE(sceneWorld.SetName(entity, std::string(name)).IsOk());
    scene::ComputeWorldTransforms compute(world);
    compute.OnUpdate();
    EXPECT_TRUE(domain.EndFrame().IsOk());
    return entity;
}

void EditorCommandMenusTest::SelectContextEntities(std::span<const ecs::EntityHandle> entities) {
    EXPECT_TRUE(domain.BeginFrame(engine).IsOk());
    SelectionRequest request{.source = SelectionSource::Command};
    for (const auto entity : entities)
        request.targets.push_back(*sceneWorld.GetSceneId(entity));
    EXPECT_TRUE(domain.SceneEdit().RequestSelection(request).IsOk());
    EXPECT_TRUE(domain.EndFrame().IsOk());
}

auto EditorCommandMenusTest::ContextPointer(math::float3 point) -> dgui::Vec2 {
    const auto& geometry = domain.Viewport().ActivePane()->geometry;
    const auto size =
        ViewportController::MakeRenderSize(geometry.imageRect.Width(), geometry.imageRect.Height(),
                                           geometry.dpiScale)
            .Unwrap();
    const auto camera =
        domain.Viewport().BuildCameraView(domain.Viewport().State().activeSlot, size).Unwrap();
    const auto pixel = math::TryProjectWorldToScreen(point, camera.viewProjectionMatrix,
                                                     static_cast<float>(size.width),
                                                     static_cast<float>(size.height))
                           .Unwrap();
    return {geometry.imageRect.min.x + pixel.x * geometry.imageRect.Width() / size.width,
            geometry.imageRect.min.y + pixel.y * geometry.imageRect.Height() / size.height};
}

void EditorCommandMenusTest::OpenViewportContext(dgui::Vec2 position, std::string_view target) {
    const auto origin = ImGui::GetMainViewport()->Pos;
    contextRequest = ViewportContextMenuRequest{
        .window = window->Id(), .position = {position.x - origin.x, position.y - origin.y}};
    RunProductFrame(target);
}

auto EditorCommandMenusTest::HierarchyTarget(ecs::EntityHandle entity) -> std::string {
    auto snapshot = CaptureProductFrameSnapshot(domain).Unwrap();
    const HierarchyUiState state;
    auto projection = HierarchyProjection::Project(
                          {.sceneWorld = &sceneWorld, .frame = snapshot.View(), .uiState = &state})
                          .Unwrap();
    for (const auto& row : projection.Model().rows) {
        const auto address = projection.Resolve(row.key).Unwrap();
        if (address.entity == *sceneWorld.GetSceneId(entity))
            return "editor.scene.hierarchy.row." + std::to_string(row.key.Value());
    }
    ADD_FAILURE() << "Entity missing from hierarchy projection";
    return {};
}

void EditorCommandMenusTest::RightClickHierarchy(ecs::EntityHandle entity) {
    HoverProductTarget(HierarchyTarget(entity));
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    RunProductFrame();
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    RunProductFrame();
}

void EditorCommandMenusTest::ClickProductTarget(std::string_view id) {
    HoverProductTarget(id);
    auto& io = ImGui::GetIO();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RunProductFrame();
}

void EditorCommandMenusTest::HoverProductTarget(std::string_view id) {
    RunProductFrame(id);
    ASSERT_TRUE(observedTarget.has_value()) << id;
    const auto rect = *observedTarget;
    ImGui::GetIO().AddMousePosEvent((rect.min.x + rect.max.x) * 0.5F,
                                    (rect.min.y + rect.max.y) * 0.5F);
    RunProductFrame();
}

auto EditorCommandMenusTest::DrawMenu(const CommandMenuTree& tree, bool open,
                                      std::string_view observeTarget)
    -> Result<editor_widgets::CommandMenuResult> {
    dgui::test::ImGuiWindowScope host{"command menu product test", 1280, 720};
    DUCT_TRY_ASSIGN(auto frame, dgui::test::BeginFrame(dguiRuntime, fixture.ui));
    if (!observeTarget.empty()) {
        DUCT_TRY(frame.ObserveSemanticTarget(observeTarget));
    }
    DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(frame));
    DUCT_TRY_ASSIGN(auto result,
                    editor_widgets::CommandMenu(frame.Context(), canvas,
                                                {.popupId = "test.product.command_menu",
                                                 .origin = {80, 80},
                                                 .items = tree.items,
                                                 .openRequested = open}));
    if (!observeTarget.empty()) {
        DUCT_TRY_ASSIGN(auto target, frame.ObservedSemanticTarget());
        observedTarget = target.logicalRect;
    }
    DUCT_TRY_ASSIGN(auto stats, frame.End());
    static_cast<void>(stats);
    return Result<editor_widgets::CommandMenuResult>::Ok(result);
}

auto EditorCommandMenusTest::DrawImportMenu(bool open, std::string_view observeTarget)
    -> Result<ProductCommandMenuResult> {
    dgui::test::ImGuiWindowScope host{"import menu product test", 1280, 720};
    DUCT_TRY_ASSIGN(auto frame, dgui::test::BeginFrame(dguiRuntime, fixture.ui));
    if (!observeTarget.empty())
        DUCT_TRY(frame.ObserveSemanticTarget(observeTarget));
    DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(frame));
    const auto file = std::ranges::find(kMainCommandMenus, "File", &CommandMenuDescription::label);
    const ProductMenuModel model{.importAsset = {.executable = true}};
    DUCT_TRY_ASSIGN(auto result, DrawProductCommandMenu(frame.Context(), canvas, model,
                                                        {.menu = &*file,
                                                         .commands = &domain.Commands(),
                                                         .bindings = &domain.Bindings(),
                                                         .invokeContext = {.services = &services},
                                                         .popupId = "test.product.import_menu",
                                                         .popupOrigin = {80, 80},
                                                         .uiScale = test::MakeLayoutScale(),
                                                         .openRequested = open}));
    if (!observeTarget.empty()) {
        DUCT_TRY_ASSIGN(auto target, frame.ObservedSemanticTarget());
        observedTarget = target.logicalRect;
    }
    DUCT_TRY(frame.End().Map([](auto) {}));
    return Result<ProductCommandMenuResult>::Ok(std::move(result));
}

auto EditorCommandMenusTest::IsProductPopupOpen(const char* id) -> bool {
    auto* root = ImGui::FindWindowByName("Duct Editor###duct.editor.product.surface");
    if (root == nullptr)
        return false;
    const auto nativeId = root->GetID(id);
    for (const auto& popup : GImGui->OpenPopupStack) {
        if (popup.PopupId == nativeId)
            return true;
    }
    return false;
}

auto EditorCommandMenusTest::HoveredPopupDrawsTooltipToHost() -> bool {
    const auto* root = ImGui::FindWindowByName("Duct Editor###duct.editor.product.surface");
    const auto* popup = ImGui::GetCurrentContext()->HoveredWindow;
    return root != nullptr && popup != nullptr && popup != root &&
           dgui::test::WindowDrawListContainsClipRect(popup->Name, root->Pos.x, root->Pos.y,
                                                      root->Pos.x + root->Size.x,
                                                      root->Pos.y + root->Size.y);
}

} // namespace duct::editor::product_test
