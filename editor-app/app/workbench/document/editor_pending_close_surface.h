#pragma once

#include "editor-app/app/workbench/document/editor_dirty_document_state.h"

#include "engine/core/error/result.h"

#include <optional>

namespace duct::ui_runtime {
struct UiDrawContext;
} // namespace ui_runtime

namespace duct::editor {

struct EditorPendingCloseSurfaceDesc {
    const ui_runtime::UiDrawContext* ui = nullptr;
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
