#pragma once

#include "editor_workbench.h"

#include "engine/core/error/result.h"

#include <optional>

namespace duct::editor {

enum class EditorDirtyDecisionAction : std::uint8_t {
    Cancel,
    DiscardChanges,
    SaveAndContinue,
};

struct EditorPendingCloseSurfaceDesc {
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
