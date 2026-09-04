#pragma once

#include "editor-app/app/workbench/document/editor_dirty_document_state.h"

#include "engine/core/error/result.h"

#include <optional>
#include <string_view>

namespace duct::dgui {
class DguiFrame;
} // namespace duct::dgui

namespace duct::editor {

struct EditorPendingCloseSurfaceDesc {
    dgui::DguiFrame* frame = nullptr;
    const EditorPendingCloseState* pendingClose = nullptr;
    const EditorPendingDocumentActionState* pendingDocumentAction = nullptr;
    std::string_view documentName{};
};

struct EditorPendingCloseSurfaceResult {
    bool visible = false;
    std::optional<EditorDirtyDecisionAction> action;
};

[[nodiscard]] auto DrawEditorPendingCloseSurface(const EditorPendingCloseSurfaceDesc& desc)
    -> Result<EditorPendingCloseSurfaceResult>;

} // namespace duct::editor
