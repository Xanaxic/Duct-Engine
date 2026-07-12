#pragma once

#include <cstdint>
#include <string>

namespace duct::editor {

enum class EditorCloseRequestSource : std::uint8_t {
    PlatformClose,
    CustomChrome,
};

enum class EditorPendingCloseAction : std::uint8_t {
    Cancel,
    DiscardChanges,
    SaveAndClose,
};

struct EditorPendingCloseState {
    EditorCloseRequestSource source = EditorCloseRequestSource::PlatformClose;
    std::uint64_t requestedAtFrame = 0;
    std::string errorMessage{};
};

enum class EditorPendingDocumentActionKind : std::uint8_t {
    OpenScene,
};

struct EditorPendingDocumentActionState {
    EditorPendingDocumentActionKind kind = EditorPendingDocumentActionKind::OpenScene;
    std::uint64_t requestedAtFrame = 0;
    std::string errorMessage{};
};

enum class EditorDirtyDecisionAction : std::uint8_t {
    Cancel,
    DiscardChanges,
    SaveAndContinue,
};

} // namespace duct::editor
