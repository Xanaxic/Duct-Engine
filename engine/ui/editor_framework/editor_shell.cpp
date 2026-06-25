#include "engine/ui/editor_framework/editor_shell.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_framework/editor_layout_manager.h"
#include "engine/ui/editor_framework/editor_panel_registry.h"

#include <imgui.h>

#include <utility>

namespace duct::editor_framework {

namespace {

[[nodiscard]] auto ValidateShellServices(const EditorServices& services) -> Result<void> {
    if (services.panels == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorShell: panels service is null");
    }
    if (services.layout == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorShell: layout service is null");
    }
    return Result<void>::Ok();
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

    ImGui::SetNextWindowPos(workPos);
    ImGui::SetNextWindowSize(workSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0F, 0.0F});
    if (ImGui::Begin("Workspace###duct.editor.workspace", nullptr, shellWindowFlags)) {
        lastDockspaceId_ = ImGui::GetID(kEditorMainDockspaceName);
        ImGui::DockSpace(lastDockspaceId_, ImVec2{0.0F, 0.0F}, ImGuiDockNodeFlags_None);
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
