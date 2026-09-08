#pragma once

#include "editor-app/app/workbench/document/editor_dirty_document_state.h"

#include "engine/core/error/result.h"

#include <optional>
#include <string_view>

namespace duct::dgui {
class Frame;
} // namespace duct::dgui

namespace duct::editor {

struct DirtyDocumentDialogDesc {
    dgui::Frame* frame = nullptr;
    std::string_view title = "Unsaved Changes";
    std::string_view documentName{};
    std::string_view prompt{};
    std::string_view errorMessage{};
};

struct DirtyDocumentDialogResult {
    std::optional<DirtyDecisionAction> action;
};

[[nodiscard]] auto DrawDirtyDocumentDialog(const DirtyDocumentDialogDesc& desc)
    -> Result<DirtyDocumentDialogResult>;

} // namespace duct::editor
