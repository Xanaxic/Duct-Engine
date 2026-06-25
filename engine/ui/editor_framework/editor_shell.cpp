#include "engine/ui/editor_framework/editor_shell.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_framework/editor_layout_manager.h"
#include "engine/ui/editor_framework/editor_menu_registry.h"
#include "engine/ui/editor_framework/editor_panel_registry.h"
#include "engine/ui/editor_widgets/duct_status_pill.h"
#include "engine/ui/editor_widgets/duct_toolbar.h"
#include "engine/ui/imgui_theme/imgui_theme.h"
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

[[nodiscard]] auto ShellToolbarPadding(const EditorServices& services) -> Result<float> {
    auto padding = imgui_theme::TrySpacing(*services.ui->theme,
                                           imgui_theme::EditorSpacingRole::ToolbarPadding);
    if (padding.IsErr()) {
        return Result<float>::Err(padding.GetError(), "EditorShell toolbar spacing: " +
                                                          std::string(padding.GetMessage()));
    }
    return Result<float>::Ok(padding.Unwrap());
}

[[nodiscard]] auto ToolbarToolFromName(std::string_view name)
    -> Result<editor_widgets::DuctToolbarTool> {
    using Tool = editor_widgets::DuctToolbarTool;
    if (name == "select") {
        return Result<Tool>::Ok(Tool::Select);
    }
    if (name == "translate") {
        return Result<Tool>::Ok(Tool::Translate);
    }
    if (name == "rotate") {
        return Result<Tool>::Ok(Tool::Rotate);
    }
    if (name == "scale") {
        return Result<Tool>::Ok(Tool::Scale);
    }
    return Result<Tool>::Err(ErrorCode::InvalidData,
                             "EditorShell: active tool name is not toolbar-addressable");
}

[[nodiscard]] auto CommandNameForToolbarTool(editor_widgets::DuctToolbarTool tool)
    -> std::string_view {
    using Tool = editor_widgets::DuctToolbarTool;
    switch (tool) {
    case Tool::Select:
        return "duct.command.tool.select";
    case Tool::Translate:
        return "duct.command.tool.translate";
    case Tool::Rotate:
        return "duct.command.tool.rotate";
    case Tool::Scale:
        return "duct.command.tool.scale";
    }
    return {};
}

[[nodiscard]] auto DrawEditorToolbar(EditorServices& services) -> Result<void> {
    auto activeTool = ToolbarToolFromName(services.activeToolName);
    if (activeTool.IsErr()) {
        return Result<void>::Err(activeTool.GetError(), std::string(activeTool.GetMessage()));
    }

    editor_widgets::DuctToolbarState toolbarState{.activeTool = activeTool.Unwrap()};
    constexpr std::array<editor_widgets::DuctToolbarItemDesc, 4> kToolbarItems{
        editor_widgets::DuctToolbarItemDesc{
            .tool = editor_widgets::DuctToolbarTool::Select,
            .label = "Select",
        },
        editor_widgets::DuctToolbarItemDesc{
            .tool = editor_widgets::DuctToolbarTool::Translate,
            .label = "Translate",
        },
        editor_widgets::DuctToolbarItemDesc{
            .tool = editor_widgets::DuctToolbarTool::Rotate,
            .label = "Rotate",
        },
        editor_widgets::DuctToolbarItemDesc{
            .tool = editor_widgets::DuctToolbarTool::Scale,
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

    const std::string_view commandName = CommandNameForToolbarTool(toolbarResult.activeTool);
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
    const ImVec2 workPos = viewport->WorkPos;
    const ImVec2 workSize = viewport->WorkSize;

    const ImGuiWindowFlags shellWindowFlags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoDocking |
        ImGuiWindowFlags_MenuBar;

    ImGui::SetNextWindowPos(workPos);
    ImGui::SetNextWindowSize(workSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0F, 0.0F});
    if (ImGui::Begin("Workspace###duct.editor.workspace", nullptr, shellWindowFlags)) {
        if (ImGui::BeginMenuBar()) {
            ImGui::TextUnformatted("Duct Engine");
            ImGui::Separator();
            EditorMenuContext menuCtx{.services = &services};
            if (auto menuResult = services.menus->DrawMenuItems(menuCtx); menuResult.IsErr()) {
                ImGui::EndMenuBar();
                ImGui::End();
                ImGui::PopStyleVar();
                return menuResult;
            }
            ImGui::EndMenuBar();
        }

        auto toolbarPaddingResult = ShellToolbarPadding(services);
        if (toolbarPaddingResult.IsErr()) {
            ImGui::End();
            ImGui::PopStyleVar();
            return Result<void>::Err(toolbarPaddingResult.GetError(),
                                     std::string(toolbarPaddingResult.GetMessage()));
        }
        const float toolbarPadding = toolbarPaddingResult.Unwrap();
        const float toolbarHeight = ImGui::GetFrameHeight() + toolbarPadding * 2.0F;
        const float statusHeight = ImGui::GetFrameHeight() + toolbarPadding;

        if (ImGui::BeginChild("duct.editor.toolbar", ImVec2{0.0F, toolbarHeight},
                              ImGuiChildFlags_None,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + toolbarPadding);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + toolbarPadding);
            if (auto toolbarResult = DrawEditorToolbar(services); toolbarResult.IsErr()) {
                ImGui::EndChild();
                ImGui::End();
                ImGui::PopStyleVar();
                return toolbarResult;
            }
        }
        ImGui::EndChild();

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

        if (ImGui::BeginChild("duct.editor.status", ImVec2{0.0F, statusHeight},
                              ImGuiChildFlags_None,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + toolbarPadding * 0.5F);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + toolbarPadding);
            if (auto statusResult = DrawEditorStatus(services); statusResult.IsErr()) {
                ImGui::EndChild();
                ImGui::End();
                ImGui::PopStyleVar();
                return statusResult;
            }
        }
        ImGui::EndChild();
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
