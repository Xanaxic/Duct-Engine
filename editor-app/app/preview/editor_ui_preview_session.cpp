#include "editor_ui_preview_session.h"

#include "editor_ui_preview_docking.h"

namespace duct::editor {

EditorUiPreviewSession::EditorUiPreviewSession() = default;
EditorUiPreviewSession::~EditorUiPreviewSession() = default;
EditorUiPreviewSession::EditorUiPreviewSession(EditorUiPreviewSession&&) noexcept = default;
auto EditorUiPreviewSession::operator=(EditorUiPreviewSession&&) noexcept
    -> EditorUiPreviewSession& = default;

} // namespace duct::editor
