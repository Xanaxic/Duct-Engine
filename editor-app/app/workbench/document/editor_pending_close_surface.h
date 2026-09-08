#pragma once

#include "editor-app/app/workbench/document/editor_dirty_document_state.h"

#include "engine/core/error/result.h"

#include <optional>
#include <string_view>

namespace duct::dgui {
class Frame;
} // namespace duct::dgui

namespace duct::editor {

struct PendingCloseSurfaceDesc {
    dgui::Frame* frame = nullptr;
    const PendingCloseState* pendingClose = nullptr;
    const PendingDocumentActionState* pendingDocumentAction = nullptr;
    std::string_view documentName{};
};

struct PendingCloseSurfaceResult {
    bool visible = false;
    std::optional<DirtyDecisionAction> action;
};

[[nodiscard]] auto DrawPendingCloseSurface(const PendingCloseSurfaceDesc& desc)
    -> Result<PendingCloseSurfaceResult>;

} // namespace duct::editor
