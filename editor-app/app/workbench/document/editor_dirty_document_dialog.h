#pragma once

#include "editor-app/app/workbench/document/editor_dirty_document_state.h"

#include "engine/core/error/result.h"

#include <optional>
#include <string_view>

namespace duct::dgui {
class DguiFrame;
} // namespace duct::dgui

namespace duct::editor {

struct EditorDirtyDocumentDialogDesc {
    dgui::DguiFrame* frame = nullptr;
    std::string_view title = "Unsaved Changes";
    std::string_view documentName{};
    std::string_view prompt{};
    std::string_view errorMessage{};
};

struct EditorDirtyDocumentDialogResult {
    std::optional<EditorDirtyDecisionAction> action;
};

[[nodiscard]] auto DrawEditorDirtyDocumentDialog(const EditorDirtyDocumentDialogDesc& desc)
    -> Result<EditorDirtyDocumentDialogResult>;

} // namespace duct::editor
