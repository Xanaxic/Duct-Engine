#pragma once

#include "editor-app/app/workbench/document/editor_dirty_document_state.h"

#include "engine/core/error/result.h"

#include <optional>

namespace duct::dgui {
class DguiContext;
} // namespace duct::dgui

namespace duct::editor {

struct EditorPendingCloseSurfaceDesc {
    const dgui::DguiContext* dgui = nullptr;
    const EditorPendingCloseState* pendingClose = nullptr;
    const EditorPendingDocumentActionState* pendingDocumentAction = nullptr;
};

struct EditorPendingCloseSurfaceResult {
    bool visible = false;
    std::optional<EditorDirtyDecisionAction> action;
};

[[nodiscard]] auto DrawEditorPendingCloseSurface(const EditorPendingCloseSurfaceDesc& desc)
    -> Result<EditorPendingCloseSurfaceResult>;

} // namespace duct::editor
