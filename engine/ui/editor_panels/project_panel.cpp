#include "project_panel.h"

#include "engine/core/error/error_code.h"
#include "engine/core/identity/typed_guid.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "engine/ui/editor_framework/editor_services.h"

#include <string>

namespace duct::editor {

namespace {
constexpr editor_framework::EditorPanelDesc kProjectPanelDesc{
    .stableName = "duct.project",
    .displayTitle = "Project",
    .defaultDockSlot = editor_framework::EditorDockSlot::Bottom,
    .openByDefault = true,
};

[[nodiscard]] auto DrawValue(const dgui::DguiContext& context, std::string_view label,
                             std::string_view value) -> Result<void> {
    return dgui::LabelValue(context, label, value);
}
} // namespace

auto ProjectPanel::Desc() const noexcept -> const editor_framework::EditorPanelDesc& {
    return kProjectPanelDesc;
}

auto ProjectPanel::Draw(editor_framework::EditorPanelContext& ctx) -> Result<void> {
    if (ctx.services == nullptr || ctx.services->dguiFrame == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectPanel::Draw: DGUI frame service is required",
                                 duct::ErrorSubsystem::Editor);
    }
    auto windowResult = dgui::DguiWindowScope::Begin(
        *ctx.services->dguiFrame,
        dgui::DguiWindowDesc{.stableId = kProjectPanelDesc.stableName.data(),
                             .title = kProjectPanelDesc.displayTitle.data(),
                             .noSavedState = false,
                             .noCollapse = false,
                             .open = ctx.panelOpen});
    if (windowResult.IsErr()) {
        return Result<void>::Err(std::move(windowResult).TakeError());
    }
    auto window = std::move(windowResult).Unwrap();
    if (!window.IsVisible()) {
        return window.End();
    }

    const editor::EditorProjectSession* session = ctx.services->projectSession;
    const editor_framework::EditorDocumentRegistry* docs = ctx.services->documents;
    if (session == nullptr || !session->HasProject()) {
        auto empty = dgui::TextLabel(ctx.services->dguiFrame->Context(), "No project loaded.");
        if (empty.IsErr()) {
            return empty;
        }
        return window.End();
    }

    const auto& proj = *session->project;
    for (const auto& section : {std::string_view{"Project"}, std::string_view{"Scene"},
                                std::string_view{"Editor paths"}}) {
        const auto& dguiContext = ctx.services->dguiFrame->Context();
        auto separator = dgui::SeparatorText(dguiContext, section);
        if (separator.IsErr()) {
            return separator;
        }
        if (section == "Project") {
            if (auto result = DrawValue(dguiContext, "Name", proj.name); result.IsErr())
                return result;
            const auto idStr = core::FormatGuid(proj.id.ToGuid());
            if (auto result = DrawValue(dguiContext, "ProjectId", idStr); result.IsErr())
                return result;
            if (auto result =
                    DrawValue(dguiContext, "Project file", proj.projectPath.generic_string());
                result.IsErr())
                return result;
            if (auto result =
                    DrawValue(dguiContext, "Project root", proj.projectRoot.generic_string());
                result.IsErr())
                return result;
            if (auto result =
                    DrawValue(dguiContext, "Content root", proj.contentRoot.generic_string());
                result.IsErr())
                return result;
            if (auto result =
                    DrawValue(dguiContext, "Default scene", proj.defaultScene.generic_string());
                result.IsErr())
                return result;
            if (auto result =
                    DrawValue(dguiContext, "Engine config", proj.engineConfigPath.generic_string());
                result.IsErr())
                return result;
        } else if (section == "Scene") {
            std::string saveState = "(document registry not connected)";
            if (docs != nullptr) {
                const auto* activeDoc = docs->GetActiveDocument();
                saveState = activeDoc == nullptr   ? "No active document"
                            : activeDoc->IsDirty() ? "Unsaved changes"
                                                   : "Saved";
            }
            if (auto result = DrawValue(dguiContext, "Save state", saveState); result.IsErr())
                return result;
        } else {
            if (auto result = DrawValue(dguiContext, "Layout",
                                        session->userLayoutPath.empty()
                                            ? std::string_view{"(default)"}
                                            : session->userLayoutPath.generic_string());
                result.IsErr())
                return result;
            if (auto result = DrawValue(dguiContext, "Keymap",
                                        session->userKeymapPath.empty()
                                            ? std::string_view{"(default)"}
                                            : session->userKeymapPath.generic_string());
                result.IsErr())
                return result;
        }
    }
    return window.End();
}

} // namespace duct::editor
