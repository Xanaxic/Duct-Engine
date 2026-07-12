#include "engine/ui/editor_framework/editor_shell.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_dock_layout_service.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_framework/editor_layout_manager.h"
#include "engine/ui/editor_framework/editor_menu_registry.h"
#include "engine/ui/editor_framework/editor_panel_registry.h"
#include "engine/ui/editor_widgets/duct_panel_shell.h"
#include "engine/ui/editor_widgets/duct_shell_chrome.h"
#include "engine/ui/editor_widgets/duct_status_pill.h"
#include "engine/ui/editor_widgets/duct_toolbar.h"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <utility>

namespace duct::editor_framework {

namespace {

[[nodiscard]] auto ValidateShellServices(const EditorServices& services) -> Result<void> {
    if (services.dguiFrame == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorShell: DGUI frame service is null");
    }
    if (services.theme == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorShell: theme service is null");
    }
    if (services.panels == nullptr || services.menus == nullptr || services.commands == nullptr ||
        services.layout == nullptr || services.dockLayout == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorShell: registry/layout service is null");
    }
    return Result<void>::Ok();
}

constexpr editor_widgets::DuctToolbarItemId kToolbarSelect{.value = 1U};
constexpr editor_widgets::DuctToolbarItemId kToolbarTranslate{.value = 2U};
constexpr editor_widgets::DuctToolbarItemId kToolbarRotate{.value = 3U};
constexpr editor_widgets::DuctToolbarItemId kToolbarScale{.value = 4U};

[[nodiscard]] auto ToolbarItemFromToolName(std::string_view name)
    -> Result<editor_widgets::DuctToolbarItemId> {
    if (name == "select")
        return Result<editor_widgets::DuctToolbarItemId>::Ok(kToolbarSelect);
    if (name == "translate")
        return Result<editor_widgets::DuctToolbarItemId>::Ok(kToolbarTranslate);
    if (name == "rotate")
        return Result<editor_widgets::DuctToolbarItemId>::Ok(kToolbarRotate);
    if (name == "scale")
        return Result<editor_widgets::DuctToolbarItemId>::Ok(kToolbarScale);
    return Result<editor_widgets::DuctToolbarItemId>::Err(
        ErrorCode::InvalidData, "EditorShell: active tool name is not toolbar-addressable");
}

[[nodiscard]] auto CommandNameForToolbarItem(editor_widgets::DuctToolbarItemId itemId)
    -> std::string_view {
    if (itemId == kToolbarSelect)
        return "duct.command.tool.select";
    if (itemId == kToolbarTranslate)
        return "duct.command.tool.translate";
    if (itemId == kToolbarRotate)
        return "duct.command.tool.rotate";
    if (itemId == kToolbarScale)
        return "duct.command.tool.scale";
    return {};
}

[[nodiscard]] auto DrawEditorToolbar(EditorServices& services) -> Result<void> {
    auto activeItemId = ToolbarItemFromToolName(services.activeToolName);
    if (activeItemId.IsErr()) {
        return Result<void>::Err(activeItemId.GetError(), std::string(activeItemId.GetMessage()));
    }
    editor_widgets::DuctToolbarState toolbarState{.activeItemId = activeItemId.Unwrap()};
    constexpr std::array<editor_widgets::DuctToolbarItemDesc, 4> kToolbarItems{
        editor_widgets::DuctToolbarItemDesc{.itemId = kToolbarSelect, .label = "Select"},
        editor_widgets::DuctToolbarItemDesc{.itemId = kToolbarTranslate, .label = "Translate"},
        editor_widgets::DuctToolbarItemDesc{.itemId = kToolbarRotate, .label = "Rotate"},
        editor_widgets::DuctToolbarItemDesc{.itemId = kToolbarScale, .label = "Scale"},
    };
    auto toolbar = editor_widgets::DuctToolbar(
        services.dguiFrame->Context(), toolbarState,
        editor_widgets::DuctToolbarDesc{.items = kToolbarItems, .horizontal = true});
    if (toolbar.IsErr()) {
        return Result<void>::Err(toolbar.GetError(),
                                 "EditorShell toolbar: " + std::string(toolbar.GetMessage()));
    }
    if (!toolbar.Unwrap().activated)
        return Result<void>::Ok();
    const auto commandName = CommandNameForToolbarItem(toolbar.Unwrap().activeItemId);
    if (commandName.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorShell toolbar activated an unknown tool");
    }
    auto command = services.commands->Find(commandName);
    if (command.IsErr()) {
        return Result<void>::Err(command.GetError(), "EditorShell toolbar command: " +
                                                         std::string(command.GetMessage()));
    }
    EditorCommandInvokeContext invokeCtx{.services = &services};
    return services.commands->Execute(command.Unwrap(), invokeCtx);
}

[[nodiscard]] auto DrawEditorStatus(EditorServices& services) -> Result<void> {
    const char* label =
        (services.projectSession != nullptr && services.projectSession->HasProject()) ? "Project"
                                                                                      : "Workspace";
    return editor_widgets::DuctStatusPill(services.dguiFrame->Context(),
                                          editor_widgets::DuctStatusPillDesc{.label = label});
}

template <typename DrawFn>
[[nodiscard]] auto DrawCertifiedShellBar(const dgui::DguiContext& context,
                                         editor_widgets::DuctShellBarDesc desc, DrawFn&& draw)
    -> Result<void> {
    auto bar = editor_widgets::DuctShellBar(context, desc);
    if (bar.IsErr())
        return Result<void>::Err(bar.GetError(), std::string(bar.GetMessage()));
    auto before = dgui::CursorScreenPosition(context);
    if (before.IsErr()) {
        return Result<void>::Err(before.GetError(), std::string(before.GetMessage()));
    }
    auto set = dgui::SetCursorScreenPosition(
        context, dgui::DguiVec2{.x = bar.Unwrap().contentX, .y = bar.Unwrap().contentY});
    if (set.IsErr())
        return set;
    auto groupResult = dgui::DguiGroupScope::Begin(context);
    if (groupResult.IsErr())
        return Result<void>::Err(groupResult.GetError(), std::string(groupResult.GetMessage()));
    auto group = std::move(groupResult).Unwrap();
    auto drawResult = draw(bar.Unwrap());
    auto endGroup = group.End();
    auto restore = dgui::SetCursorScreenPosition(context, before.Unwrap());
    auto advance = dgui::Dummy(context, dgui::DguiVec2{});
    if (drawResult.IsErr())
        return drawResult;
    if (endGroup.IsErr())
        return endGroup;
    if (restore.IsErr())
        return restore;
    return advance;
}

[[nodiscard]] auto DrawEditorCaption(EditorServices& services, float shellWidth) -> Result<void> {
    return DrawCertifiedShellBar(
        services.dguiFrame->Context(),
        editor_widgets::DuctShellBarDesc{.stableLabel = "duct.editor.shell.caption",
                                         .kind = editor_widgets::DuctShellBarKind::Caption,
                                         .width = shellWidth},
        [&services](const editor_widgets::DuctShellBarResult& bar) -> Result<void> {
            auto title = editor_widgets::DuctPanelHeader(
                services.dguiFrame->Context(),
                editor_widgets::DuctPanelHeaderDesc{
                    .id = dgui::DguiId{.value = "editor.shell.header"},
                    .title = "Duct Engine",
                    .subtitle = "Workspace",
                    .width = std::min(220.0F, bar.contentWidth)});
            if (title.IsErr())
                return Result<void>::Err(title.GetError(), std::string(title.GetMessage()));
            return Result<void>::Ok();
        });
}

} // namespace

auto EditorShell::Draw(EditorShellDrawDesc desc) -> Result<void> {
    if (desc.services == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorShell::Draw: services are null");
    }
    auto& services = *desc.services;
    auto valid = ValidateShellServices(services);
    if (valid.IsErr())
        return valid;

    auto windowResult = dgui::DguiWindowScope::Begin(
        *services.dguiFrame, dgui::DguiWindowDesc{.stableId = "duct.editor.workspace",
                                                  .title = "Workspace",
                                                  .placement = dgui::DguiWindowPlacement::MainWorkArea,
                                                  .topInset = services.chromeTopInset,
                                                  .noSavedState = true,
                                                  .noTitleBar = true,
                                                  .noCollapse = true,
                                                  .noResize = true,
                                                  .noMove = true,
                                                  .noBringToFront = true,
                                                  .noScrollbar = true,
                                                  .noScrollWithMouse = true,
                                                  .menuBar = true});
    if (windowResult.IsErr()) {
        return Result<void>::Err(windowResult.GetError(), std::string(windowResult.GetMessage()));
    }
    auto window = std::move(windowResult).Unwrap();
    if (window.IsVisible()) {
        auto content = dgui::ContentRegionAvailable(services.dguiFrame->Context());
        if (content.IsErr()) {
            return Result<void>::Err(content.GetError(), std::string(content.GetMessage()));
        }
        const float shellWidth = content.Unwrap().x;
        auto menuBarResult = dgui::DguiMenuBarScope::Begin(services.dguiFrame->Context());
        if (menuBarResult.IsErr()) {
            return Result<void>::Err(menuBarResult.GetError(),
                                     std::string(menuBarResult.GetMessage()));
        }
        auto menuBar = std::move(menuBarResult).Unwrap();
        if (menuBar.IsVisible()) {
            EditorMenuContext menuCtx{.services = &services};
            auto menu = services.menus->DrawMenuItems(menuCtx);
            if (menu.IsErr())
                return menu;
            auto menuEnd = menuBar.End();
            if (menuEnd.IsErr())
                return menuEnd;
        }
        if (auto result = DrawEditorCaption(services, shellWidth); result.IsErr())
            return result;
        if (auto result = DrawCertifiedShellBar(
                services.dguiFrame->Context(),
                editor_widgets::DuctShellBarDesc{.stableLabel = "duct.editor.shell.toolbar",
                                                 .kind = editor_widgets::DuctShellBarKind::Toolbar,
                                                 .width = shellWidth},
                [&services](const auto&) { return DrawEditorToolbar(services); });
            result.IsErr())
            return result;
        auto statusMetrics = editor_widgets::DuctShellBarMetricsFor(
            services.dguiFrame->Context(),
            editor_widgets::DuctShellBarMetricsDesc{.kind = editor_widgets::DuctShellBarKind::Status});
        if (statusMetrics.IsErr()) {
            return Result<void>::Err(statusMetrics.GetError(),
                                     std::string(statusMetrics.GetMessage()));
        }
        auto dockspaceSize = dgui::ContentRegionAvailable(services.dguiFrame->Context());
        if (dockspaceSize.IsErr()) {
            return Result<void>::Err(dockspaceSize.GetError(),
                                     std::string(dockspaceSize.GetMessage()));
        }
        const dgui::DguiVec2 dockspaceExtent{
            .x = dockspaceSize.Unwrap().x,
            .y = std::max(0.0F, dockspaceSize.Unwrap().y - statusMetrics.Unwrap().height),
        };
        if (dockspaceExtent.x > 0.0F && dockspaceExtent.y > 0.0F) {
            const bool needsBuiltInDefault = services.layout->NeedsBuiltInDefaultLayout();
            auto dockspace = services.dockLayout->BeginDockspace(
                services.dguiFrame->Context(),
                dgui::DguiDockspaceDesc{.stableId = kEditorMainDockspaceName,
                                        .size = dockspaceExtent,
                                        .deferSubmissionForLayout = needsBuiltInDefault});
            if (dockspace.IsErr()) {
                return Result<void>::Err(dockspace.GetError(), std::string(dockspace.GetMessage()));
            }
            if (needsBuiltInDefault) {
                auto layout = services.layout->ApplyBuiltInDefaultLayout(
                    EditorBuiltInDefaultLayoutDesc{.dockspace = dockspace.Unwrap(),
                                                   .dockService = services.dockLayout,
                                                   .panels = services.panels});
                if (layout.IsErr()) {
                    return Result<void>::Err(layout.GetError(),
                                             "EditorShell default layout: " +
                                                 std::string(layout.GetMessage()));
                }
            }
        }
        if (auto result = DrawCertifiedShellBar(
                services.dguiFrame->Context(),
                editor_widgets::DuctShellBarDesc{.stableLabel = "duct.editor.shell.status",
                                                 .kind = editor_widgets::DuctShellBarKind::Status,
                                                 .width = shellWidth},
                [&services](const auto&) { return DrawEditorStatus(services); });
            result.IsErr())
            return result;
    }
    auto windowEnd = window.End();
    if (windowEnd.IsErr())
        return windowEnd;

    EditorPanelContext panelCtx{
        .services = &services,
        .viewportTexture = desc.viewportTexture,
        .viewportTextureAvailable = desc.viewportTextureAvailable,
    };
    return services.panels->DrawAll(panelCtx);
}

} // namespace duct::editor_framework
