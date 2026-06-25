#include "project_panel.h"

#include "engine/core/identity/typed_guid.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "engine/ui/editor_framework/editor_services.h"

#include <imgui.h>

namespace duct::editor {

namespace {
constexpr editor_framework::EditorPanelDesc kProjectPanelDesc{
    .stableName = "duct.project",
    .displayTitle = "Project",
    .defaultDockSlot = editor_framework::EditorDockSlot::Bottom,
    .openByDefault = true,
};
} // namespace

auto ProjectPanel::Desc() const noexcept -> const editor_framework::EditorPanelDesc& {
    return kProjectPanelDesc;
}

auto ProjectPanel::Draw(editor_framework::EditorPanelContext& ctx) -> Result<void> {
    const std::string label = std::string(kProjectPanelDesc.displayTitle) + "###" +
                              std::string(kProjectPanelDesc.stableName);
    if (!ImGui::Begin(label.c_str())) {
        ImGui::End();
        return Result<void>::Ok();
    }

    const editor::EditorProjectSession* session =
        (ctx.services != nullptr) ? ctx.services->projectSession : nullptr;
    const editor_framework::EditorDocumentRegistry* docs =
        (ctx.services != nullptr) ? ctx.services->documents : nullptr;

    if (session == nullptr || !session->HasProject()) {
        ImGui::TextUnformatted("No project loaded.");
        ImGui::End();
        return Result<void>::Ok();
    }

    const auto& proj = *session->project;

    // ---------- Project fields (plan §10.5) ----------
    ImGui::SeparatorText("Project");

    ImGui::LabelText("Name", "%s", proj.name.c_str());

    {
        const auto idStr = core::FormatGuid(proj.id.ToGuid());
        ImGui::LabelText("ProjectId", "%s", idStr.c_str());
    }

    {
        const auto pathStr = proj.projectPath.generic_string();
        ImGui::LabelText("Project file", "%s", pathStr.c_str());
    }

    {
        const auto rootStr = proj.projectRoot.generic_string();
        ImGui::LabelText("Project root", "%s", rootStr.c_str());
    }

    {
        const auto contentStr = proj.contentRoot.generic_string();
        ImGui::LabelText("Content root", "%s", contentStr.c_str());
    }

    {
        const auto sceneStr = proj.defaultScene.generic_string();
        ImGui::LabelText("Default scene", "%s", sceneStr.c_str());
    }

    {
        const auto cfgStr = proj.engineConfigPath.generic_string();
        ImGui::LabelText("Engine config", "%s", cfgStr.c_str());
    }

    // ---------- Scene save state ----------
    ImGui::SeparatorText("Scene");

    if (docs != nullptr) {
        const auto* activeDoc = docs->GetActiveDocument();
        if (activeDoc != nullptr) {
            const bool dirty = activeDoc->IsDirty();
            ImGui::LabelText("Save state", "%s", dirty ? "Unsaved changes" : "Saved");
        } else {
            ImGui::LabelText("Save state", "No active document");
        }
    } else {
        ImGui::LabelText("Save state", "(document registry not connected)");
    }

    // ---------- Editor user paths ----------
    ImGui::SeparatorText("Editor paths");

    if (!session->userLayoutPath.empty()) {
        ImGui::LabelText("Layout", "%s", session->userLayoutPath.generic_string().c_str());
    } else {
        ImGui::LabelText("Layout", "(default)");
    }

    if (!session->userKeymapPath.empty()) {
        ImGui::LabelText("Keymap", "%s", session->userKeymapPath.generic_string().c_str());
    } else {
        ImGui::LabelText("Keymap", "(default)");
    }

    ImGui::End();
    return Result<void>::Ok();
}

} // namespace duct::editor
