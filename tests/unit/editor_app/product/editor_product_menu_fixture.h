#pragma once

#include "editor-app/app/product/composition/editor_command_menus.h"
#include "editor-app/app/product/composition/editor_product_layout.h"
#include "editor-app/app/product/composition/editor_product_main_menu.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_product_surface.h"
#include "editor-app/app/workspace/editor_scene_pane_frame_context.h"
#include "editor-app/app/workspace/editor_scene_workspace_layout_defaults.h"
#include "editor-app/app/workspace/editor_workspace_session.h"
#include "editor_product_path_fixture.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/editor_framework/editor_services.h"
#include "engine/ui/editor_widgets/duct_command_menu.h"
#include <span>

namespace duct::editor::product_test {

class EditorCommandMenusTest : public EditorProductPathTest {
  protected:
    void SetUp() override;

    void TearDown() override;

    auto Build(std::string_view label) -> Result<CommandMenuTree>;

    static auto Find(const CommandMenuTree& tree, std::string_view name)
        -> const editor_widgets::CommandMenuItem*;

    void RunProductFrame(std::string_view observeTarget = {});

    auto SpawnContextBox(math::float3 position, std::string_view name) -> ecs::EntityHandle;

    void SelectContextEntities(std::span<const ecs::EntityHandle> entities);

    auto ContextPointer(math::float3 point) -> dgui::Vec2;

    void OpenViewportContext(dgui::Vec2 position, std::string_view target = {});

    auto HierarchyTarget(ecs::EntityHandle entity) -> std::string;

    void RightClickHierarchy(ecs::EntityHandle entity);

    void ClickProductTarget(std::string_view id);

    void HoverProductTarget(std::string_view id);

    auto DrawMenu(const CommandMenuTree& tree, bool open, std::string_view observeTarget = {})
        -> Result<editor_widgets::CommandMenuResult>;

    auto DrawImportMenu(bool open, std::string_view observeTarget = {})
        -> Result<ProductCommandMenuResult>;

    static auto IsProductPopupOpen(const char* id) -> bool;

    static auto HoveredPopupDrawsTooltipToHost() -> bool;

    std::optional<ViewportContextMenuRequest> contextRequest;
    InputSession inputSession;
    bool viewportTextureAvailable = false;
    DomainSession domain;
    editor_framework::Services services;
    ChromeController chrome;
    ProductStyleSheet styleSheet;
    ScenePaneFrameContext paneFrameContext;
    SceneWorkspacePaneKeys paneKeys;
    std::optional<FrozenPaneRegistry> paneRegistry;
    std::optional<workspace::Session> workspaceSession;
    std::optional<ProductSurface> surface;
    std::optional<dgui::Rect> observedTarget;
};

} // namespace duct::editor::product_test
