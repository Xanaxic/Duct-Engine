#pragma once

#include <cstdint>
#include <string>

namespace duct::editor {

enum class CloseRequestSource : std::uint8_t {
    PlatformClose,
    CustomChrome,
};

enum class PendingCloseAction : std::uint8_t {
    Cancel,
    DiscardChanges,
    SaveAndClose,
};

struct PendingCloseState {
    CloseRequestSource source = CloseRequestSource::PlatformClose;
    std::uint64_t requestedAtFrame = 0;
    std::string errorMessage{};
};

enum class PendingDocumentActionKind : std::uint8_t {
    OpenScene,
};

struct PendingDocumentActionState {
    PendingDocumentActionKind kind = PendingDocumentActionKind::OpenScene;
    std::uint64_t requestedAtFrame = 0;
    std::string errorMessage{};
};

enum class DirtyDecisionAction : std::uint8_t {
    Cancel,
    DiscardChanges,
    SaveAndContinue,
};

} // namespace duct::editor
