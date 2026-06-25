#include "engine/ui/editor_framework/editor_shell.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_command_registry.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_layout_manager.h"
#include "engine/ui/editor_framework/editor_menu_registry.h"
#include "engine/ui/editor_framework/editor_panel_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"

#include <imgui.h>

#include <algorithm>
#include <string>
#include <utility>

namespace duct::editor_framework {

namespace {
constexpr log::Category kLogCategory{"EditorShell"};
constexpr float kCaptionHeight = 34.0F;
constexpr float kToolbarHeight = 32.0F;
constexpr float kStatusBarHeight = 24.0F;

[[nodiscard]] auto ValidateShellServices(const EditorServices& services) -> Result<void> {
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

void LogCommandFailure(std::string_view source, std::string_view stableName,
                       const Result<void>& result) {
    if (result.IsOk()) {
        return;
    }
    DUCT_LOG_WARN(kLogCategory, "%.*s command '%.*s' failed: %s", static_cast<int>(source.size()),
                  source.data(), static_cast<int>(stableName.size()), stableName.data(),
                  std::string(result.GetMessage()).c_str());
}

[[nodiscard]] auto ExecuteCommand(EditorServices& services, std::string_view stableName)
    -> Result<void> {
    auto commandId = services.commands->Find(stableName);
    if (commandId.IsErr()) {
        return Result<void>::Err(commandId.GetError(), std::string(commandId.GetMessage()));
    }
    EditorCommandInvokeContext invokeCtx{.services = &services};
    return services.commands->Execute(commandId.Unwrap(), invokeCtx);
}

void ExecuteUiCommand(EditorServices& services, std::string_view source,
                      std::string_view stableName) {
    auto result = ExecuteCommand(services, stableName);
    LogCommandFailure(source, stableName, result);
}

[[nodiscard]] auto HasDirtyActiveDocument(const EditorServices& services) noexcept -> bool {
    if (services.documents == nullptr) {
        return false;
    }
    const auto* activeDoc = services.documents->GetActiveDocument();
    return activeDoc != nullptr && activeDoc->IsDirty();
}

auto DrawCaptionRow(EditorServices& services, ImVec2 pos, float width,
                    ImGuiWindowFlags shellWindowFlags) -> Result<void> {
    ImGui::SetNextWindowPos(pos);
    ImGui::SetNextWindowSize(ImVec2{width, kCaptionHeight});
    if (!ImGui::Begin("Caption###duct.editor.caption", nullptr,
                      shellWindowFlags | ImGuiWindowFlags_MenuBar)) {
        ImGui::End();
        return Result<void>::Ok();
    }

    if (!ImGui::BeginMenuBar()) {
        ImGui::End();
        return Result<void>::Ok();
    }

    Result<void> menuResult = Result<void>::Ok();
    ImGui::TextUnformatted("Duct Engine");
    ImGui::Separator();

    EditorMenuContext menuCtx{.services = &services};
    menuResult = services.menus->DrawMenuItems(menuCtx);
    if (menuResult.IsErr()) {
        LogCommandFailure("menu", "registered menu item", menuResult);
    }

    const auto* session = services.projectSession;
    const char* projectName = (session != nullptr && session->HasProject())
                                  ? session->project->name.c_str()
                                  : "No project";
    bool dirty = false;
    if (services.documents != nullptr) {
        const auto* activeDoc = services.documents->GetActiveDocument();
        dirty = activeDoc != nullptr && activeDoc->IsDirty();
    }

    const std::string state = std::string(projectName) + (dirty ? " / Scene*" : " / Scene");
    const float stateWidth = ImGui::CalcTextSize(state.c_str()).x;
    const float rightX =
        std::max(ImGui::GetCursorPosX(),
                 ImGui::GetWindowWidth() - stateWidth - ImGui::GetStyle().ItemSpacing.x * 2.0F);
    ImGui::SetCursorPosX(rightX);
    ImGui::TextUnformatted(state.c_str());

    ImGui::EndMenuBar();
    ImGui::End();
    return Result<void>::Ok();
}

auto DrawToolbar(EditorServices& services) -> Result<void> {
    const bool saveEnabled = HasDirtyActiveDocument(services) &&
                             services.projectSession != nullptr &&
                             services.projectSession->HasProject();
    const bool undoEnabled =
        services.editContext != nullptr && services.editContext->commandStack.CanUndo();
    const bool redoEnabled =
        services.editContext != nullptr && services.editContext->commandStack.CanRedo();

    auto drawButton = [&](const char* label, const char* commandName, bool enabled) {
        ImGui::BeginDisabled(!enabled);
        if (ImGui::Button(label)) {
            ExecuteUiCommand(services, "toolbar", commandName);
        }
        ImGui::EndDisabled();
    };

    drawButton("Save", "duct.command.file.save", saveEnabled);
    ImGui::SameLine();
    drawButton("Undo", "duct.command.edit.undo", undoEnabled);
    ImGui::SameLine();
    drawButton("Redo", "duct.command.edit.redo", redoEnabled);
    return Result<void>::Ok();
}

void DrawStatusBar(EditorServices& services) {
    bool dirty = false;
    if (services.documents != nullptr) {
        const auto* activeDoc = services.documents->GetActiveDocument();
        dirty = activeDoc != nullptr && activeDoc->IsDirty();
    }
    ImGui::TextUnformatted(dirty ? "Unsaved changes" : "Ready");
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
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoDocking;

    if (auto captionResult = DrawCaptionRow(services, workPos, workSize.x, shellWindowFlags);
        captionResult.IsErr()) {
        return captionResult;
    }

    ImGui::SetNextWindowPos(ImVec2{workPos.x, workPos.y + kCaptionHeight});
    ImGui::SetNextWindowSize(ImVec2{workSize.x, kToolbarHeight});
    if (ImGui::Begin("Toolbar###duct.editor.toolbar", nullptr, shellWindowFlags)) {
        if (auto toolbarResult = DrawToolbar(services); toolbarResult.IsErr()) {
            ImGui::End();
            return toolbarResult;
        }
    }
    ImGui::End();

    const float dockTop = workPos.y + kCaptionHeight + kToolbarHeight;
    const float dockHeight =
        std::max(0.0F, workSize.y - kCaptionHeight - kToolbarHeight - kStatusBarHeight);
    ImGui::SetNextWindowPos(ImVec2{workPos.x, dockTop});
    ImGui::SetNextWindowSize(ImVec2{workSize.x, dockHeight});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0F, 0.0F});
    if (ImGui::Begin("Workspace###duct.editor.workspace", nullptr, shellWindowFlags)) {
        lastDockspaceId_ = ImGui::GetID(kEditorMainDockspaceName);
        ImGui::DockSpace(lastDockspaceId_, ImVec2{0.0F, 0.0F}, ImGuiDockNodeFlags_None);
        if (services.layout->NeedsBuiltInDefaultLayout() && workSize.x > 0.0F &&
            dockHeight > 0.0F) {
            auto layoutResult = services.layout->ApplyDockBuilderLayout(
                EditorBuiltInDefaultLayoutDesc{.dockspaceId = lastDockspaceId_,
                                               .dockspaceWidth = workSize.x,
                                               .dockspaceHeight = dockHeight,
                                               .panels = services.panels});
            if (layoutResult.IsErr()) {
                ImGui::End();
                ImGui::PopStyleVar();
                return layoutResult;
            }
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

    ImGui::SetNextWindowPos(ImVec2{workPos.x, dockTop + dockHeight});
    ImGui::SetNextWindowSize(ImVec2{workSize.x, kStatusBarHeight});
    if (ImGui::Begin("Status###duct.editor.status", nullptr, shellWindowFlags)) {
        DrawStatusBar(services);
    }
    ImGui::End();

    return Result<void>::Ok();
}

} // namespace duct::editor_framework
