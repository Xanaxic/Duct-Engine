#include "engine/ui/editor_framework/editor_shell.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_framework/editor_layout_manager.h"
#include "engine/ui/editor_framework/editor_menu_registry.h"
#include "engine/ui/editor_framework/editor_panel_registry.h"
#include "engine/ui/editor_widgets/duct_panel_shell.h"
#include "engine/ui/editor_widgets/duct_shell_chrome.h"
#include "engine/ui/editor_widgets/duct_status_pill.h"
#include "engine/ui/editor_widgets/duct_toolbar.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

#include <imgui.h>

#include <array>
#include <string>
#include <string_view>
#include <utility>

namespace duct::editor_framework {

namespace {

[[nodiscard]] auto ValidateShellServices(const EditorServices& services) -> Result<void> {
    if (services.ui == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorShell: UI draw context service is null");
    }
    if (services.ui->theme == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorShell: theme service is null");
    }
    if (services.panels == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorShell: panels service is null");
    }
    if (services.menus == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorShell: menus service is null");
    }
    if (services.commands == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorShell: commands service is null");
    }
    if (services.layout == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorShell: layout service is null");
    }
    return Result<void>::Ok();
}

constexpr editor_widgets::DuctToolbarItemId kToolbarSelect{.value = 1U};
constexpr editor_widgets::DuctToolbarItemId kToolbarTranslate{.value = 2U};
constexpr editor_widgets::DuctToolbarItemId kToolbarRotate{.value = 3U};
constexpr editor_widgets::DuctToolbarItemId kToolbarScale{.value = 4U};

[[nodiscard]] auto ToolbarItemFromToolName(std::string_view name)
    -> Result<editor_widgets::DuctToolbarItemId> {
    if (name == "select") {
        return Result<editor_widgets::DuctToolbarItemId>::Ok(kToolbarSelect);
    }
    if (name == "translate") {
        return Result<editor_widgets::DuctToolbarItemId>::Ok(kToolbarTranslate);
    }
    if (name == "rotate") {
        return Result<editor_widgets::DuctToolbarItemId>::Ok(kToolbarRotate);
    }
    if (name == "scale") {
        return Result<editor_widgets::DuctToolbarItemId>::Ok(kToolbarScale);
    }
    return Result<editor_widgets::DuctToolbarItemId>::Err(
        ErrorCode::InvalidData, "EditorShell: active tool name is not toolbar-addressable");
}

[[nodiscard]] auto CommandNameForToolbarItem(editor_widgets::DuctToolbarItemId itemId)
    -> std::string_view {
    if (itemId == kToolbarSelect) {
        return "duct.command.tool.select";
    }
    if (itemId == kToolbarTranslate) {
        return "duct.command.tool.translate";
    }
    if (itemId == kToolbarRotate) {
        return "duct.command.tool.rotate";
    }
    if (itemId == kToolbarScale) {
        return "duct.command.tool.scale";
    }
    return {};
}

[[nodiscard]] auto DrawEditorToolbar(EditorServices& services) -> Result<void> {
    auto activeItemId = ToolbarItemFromToolName(services.activeToolName);
    if (activeItemId.IsErr()) {
        return Result<void>::Err(activeItemId.GetError(), std::string(activeItemId.GetMessage()));
    }

    editor_widgets::DuctToolbarState toolbarState{.activeItemId = activeItemId.Unwrap()};
    constexpr std::array<editor_widgets::DuctToolbarItemDesc, 4> kToolbarItems{
        editor_widgets::DuctToolbarItemDesc{
            .itemId = kToolbarSelect,
            .label = "Select",
        },
        editor_widgets::DuctToolbarItemDesc{
            .itemId = kToolbarTranslate,
            .label = "Translate",
        },
        editor_widgets::DuctToolbarItemDesc{
            .itemId = kToolbarRotate,
            .label = "Rotate",
        },
        editor_widgets::DuctToolbarItemDesc{
            .itemId = kToolbarScale,
            .label = "Scale",
        },
    };

    auto toolbar = editor_widgets::DuctToolbar(
        *services.ui, toolbarState,
        editor_widgets::DuctToolbarDesc{.items = kToolbarItems, .horizontal = true});
    if (toolbar.IsErr()) {
        return Result<void>::Err(toolbar.GetError(),
                                 "EditorShell toolbar: " + std::string(toolbar.GetMessage()));
    }

    const auto toolbarResult = toolbar.Unwrap();
    if (!toolbarResult.activated) {
        return Result<void>::Ok();
    }

    const std::string_view commandName = CommandNameForToolbarItem(toolbarResult.activeItemId);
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
    const char* label = "Workspace";
    if (services.projectSession != nullptr && services.projectSession->HasProject()) {
        label = "Project";
    }
    return editor_widgets::DuctStatusPill(*services.ui, editor_widgets::DuctStatusPillDesc{
                                                            .label = label,
                                                        });
}

template <typename DrawFn>
[[nodiscard]] auto DrawCertifiedShellBar(const ui_runtime::UiDrawContext& ui,
                                         editor_widgets::DuctShellBarDesc desc, DrawFn&& draw)
    -> Result<void> {
    auto bar = editor_widgets::DuctShellBar(ui, desc);
    if (bar.IsErr()) {
        return Result<void>::Err(bar.GetError(), std::string(bar.GetMessage()));
    }

    const auto barResult = bar.Unwrap();
    const ImVec2 afterBar = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2{barResult.contentX, barResult.contentY});
    ImGui::BeginGroup();
    auto drawResult = draw(barResult);
    ImGui::EndGroup();
    ImGui::SetCursorScreenPos(afterBar);
    ImGui::Dummy(ImVec2{0.0F, 0.0F});
    if (drawResult.IsErr()) {
        return drawResult;
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawEditorCaption(EditorServices& services, float shellWidth) -> Result<void> {
    return DrawCertifiedShellBar(
        *services.ui,
        editor_widgets::DuctShellBarDesc{.stableLabel = "duct.editor.shell.caption",
                                         .kind = editor_widgets::DuctShellBarKind::Caption,
                                         .width = shellWidth},
        [&services](const editor_widgets::DuctShellBarResult& bar) -> Result<void> {
            const float titleWidth = bar.contentWidth > 220.0F ? 220.0F : bar.contentWidth;
            auto title =
                editor_widgets::DuctPanelHeader(*services.ui, editor_widgets::DuctPanelHeaderDesc{
                                                                  .title = "Duct Engine",
                                                                  .subtitle = "Workspace",
                                                                  .width = titleWidth,
                                                              });
            if (title.IsErr()) {
                return Result<void>::Err(title.GetError(),
                                         "EditorShell caption: " + std::string(title.GetMessage()));
            }
            ImGui::SameLine();
            EditorMenuContext menuCtx{.services = &services};
            if (auto menuResult = services.menus->DrawMenuItems(menuCtx); menuResult.IsErr()) {
                return menuResult;
            }
            return Result<void>::Ok();
        });
}

[[nodiscard]] auto DrawEditorToolbarBar(EditorServices& services, float shellWidth)
    -> Result<void> {
    return DrawCertifiedShellBar(
        *services.ui,
        editor_widgets::DuctShellBarDesc{.stableLabel = "duct.editor.shell.toolbar",
                                         .kind = editor_widgets::DuctShellBarKind::Toolbar,
                                         .width = shellWidth},
        [&services](const editor_widgets::DuctShellBarResult&) -> Result<void> {
            return DrawEditorToolbar(services);
        });
}

[[nodiscard]] auto DrawEditorStatusBar(EditorServices& services, float shellWidth) -> Result<void> {
    return DrawCertifiedShellBar(
        *services.ui,
        editor_widgets::DuctShellBarDesc{.stableLabel = "duct.editor.shell.status",
                                         .kind = editor_widgets::DuctShellBarKind::Status,
                                         .width = shellWidth},
        [&services](const editor_widgets::DuctShellBarResult&) -> Result<void> {
            return DrawEditorStatus(services);
        });
}

} // namespace

auto EditorShell::Draw(EditorShellDrawDesc desc) -> Result<void> {
    if (desc.services == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorShell::Draw: services are null");
    }
    auto& services = *desc.services;
    if (auto servicesResult = ValidateShellServices(services); servicesResult.IsErr()) {
        return servicesResult;
    }

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImVec2 workPos = viewport->WorkPos;
    ImVec2 workSize = viewport->WorkSize;
    if (workSize.x <= 0.0F || workSize.y <= 0.0F) {
        workPos = viewport->Pos;
        workSize = ImGui::GetIO().DisplaySize;
    }

    const ImGuiWindowFlags shellWindowFlags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoDocking;

    ImGui::SetNextWindowPos(workPos);
    ImGui::SetNextWindowSize(workSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0F, 0.0F});
    if (ImGui::Begin("Workspace###duct.editor.workspace", nullptr, shellWindowFlags)) {
        if (auto captionResult = DrawEditorCaption(services, workSize.x); captionResult.IsErr()) {
            ImGui::End();
            ImGui::PopStyleVar();
            return captionResult;
        }
        if (auto toolbarResult = DrawEditorToolbarBar(services, workSize.x);
            toolbarResult.IsErr()) {
            ImGui::End();
            ImGui::PopStyleVar();
            return toolbarResult;
        }

        auto statusMetrics = editor_widgets::DuctShellBarMetricsFor(
            *services.ui, editor_widgets::DuctShellBarMetricsDesc{
                              .kind = editor_widgets::DuctShellBarKind::Status,
                          });
        if (statusMetrics.IsErr()) {
            ImGui::End();
            ImGui::PopStyleVar();
            return Result<void>::Err(statusMetrics.GetError(),
                                     "EditorShell status metrics: " +
                                         std::string(statusMetrics.GetMessage()));
        }
        const float statusHeight = statusMetrics.Unwrap().height;

        lastDockspaceId_ = ImGui::GetID(kEditorMainDockspaceName);
        const ImVec2 dockAvail = ImGui::GetContentRegionAvail();
        const float dockHeight = dockAvail.y > statusHeight ? dockAvail.y - statusHeight : 0.0F;
        ImGui::DockSpace(lastDockspaceId_, ImVec2{0.0F, dockHeight}, ImGuiDockNodeFlags_None);
        if (services.layout->NeedsBuiltInDefaultLayout() && workSize.x > 0.0F &&
            workSize.y > 0.0F) {
            auto layoutResult = services.layout->ApplyDockBuilderLayout(
                EditorBuiltInDefaultLayoutDesc{.dockspaceId = lastDockspaceId_,
                                               .dockspaceWidth = workSize.x,
                                               .dockspaceHeight = workSize.y,
                                               .panels = services.panels});
            if (layoutResult.IsErr()) {
                ImGui::End();
                ImGui::PopStyleVar();
                return layoutResult;
            }
        }

        if (auto statusResult = DrawEditorStatusBar(services, workSize.x); statusResult.IsErr()) {
            ImGui::End();
            ImGui::PopStyleVar();
            return statusResult;
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();

    EditorPanelContext panelCtx{
        .services = &services,
        .viewportTextureRaw = desc.viewportTextureRaw,
        .viewportTextureAvailable = desc.viewportTextureAvailable,
        .viewportOverlayDraw = std::move(desc.viewportOverlayDraw),
    };
    if (auto panelsResult = services.panels->DrawAll(panelCtx); panelsResult.IsErr()) {
        return panelsResult;
    }

    return Result<void>::Ok();
}

} // namespace duct::editor_framework
