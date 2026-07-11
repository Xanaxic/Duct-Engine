#include "editor-app/app/render/editor_ui_frame_session.h"

#include "engine/core/error/error_code.h"
#include "engine/platform/window.h"

#include <exception>
#include <string>
#include <utility>

namespace duct::editor {

namespace {
[[noreturn]] void TerminateActiveUiSession() noexcept { std::terminate(); }
} // namespace

EditorUiFrameSession::~EditorUiFrameSession() {
    if (active_) {
        TerminateActiveUiSession();
    }
}

EditorUiFrameSession::EditorUiFrameSession(EditorUiFrameSession&& other) noexcept
    : backend_(other.backend_), window_(other.window_), hostToken_(other.hostToken_),
      active_(other.active_) {
    other.backend_ = nullptr;
    other.window_ = nullptr;
    other.hostToken_ = ui_runtime::UiHostFrameToken{};
    other.active_ = false;
}

auto EditorUiFrameSession::operator=(EditorUiFrameSession&& other) noexcept
    -> EditorUiFrameSession& {
    if (this == &other) {
        return *this;
    }
    if (active_) {
        TerminateActiveUiSession();
    }
    backend_ = other.backend_;
    window_ = other.window_;
    hostToken_ = other.hostToken_;
    active_ = other.active_;
    other.backend_ = nullptr;
    other.window_ = nullptr;
    other.hostToken_ = ui_runtime::UiHostFrameToken{};
    other.active_ = false;
    return *this;
}

auto EditorUiFrameSession::Begin(imgui_backend::ImGuiBackend& backend,
                                 platform::Window& window, float deltaSeconds)
    -> Result<EditorUiFrameSession> {
    auto begun = backend.BeginFrame(window, deltaSeconds);
    if (begun.IsErr()) {
        return Result<EditorUiFrameSession>::Err(begun.GetError(),
                                                  std::string(begun.GetMessage()));
    }
    EditorUiFrameSession session;
    session.backend_ = &backend;
    session.window_ = &window;
    session.hostToken_ = begun.Unwrap();
    session.active_ = true;
    return Result<EditorUiFrameSession>::Ok(std::move(session));
}

auto EditorUiFrameSession::End(ui_runtime::UiSemanticFrameToken semanticToken)
    -> Result<imgui_backend::UiBackendFinalizedFrameToken> {
    if (!active_ || backend_ == nullptr || window_ == nullptr || !hostToken_.IsValid()) {
        return Result<imgui_backend::UiBackendFinalizedFrameToken>::Err(
            ErrorCode::InvalidData, "EditorUiFrameSession::End requires an active session");
    }
    if (!semanticToken.IsValid() || semanticToken.Serial() != hostToken_.Serial()) {
        return Result<imgui_backend::UiBackendFinalizedFrameToken>::Err(
            ErrorCode::InvalidData,
            "EditorUiFrameSession semantic token does not match the host frame");
    }
    auto ended = backend_->EndFrame(*window_, hostToken_);
    if (ended.IsErr()) {
        active_ = false;
        backend_ = nullptr;
        window_ = nullptr;
        hostToken_ = ui_runtime::UiHostFrameToken{};
        return Result<imgui_backend::UiBackendFinalizedFrameToken>::Err(
            ended.GetError(), std::string(ended.GetMessage()));
    }
    active_ = false;
    backend_ = nullptr;
    window_ = nullptr;
    hostToken_ = ui_runtime::UiHostFrameToken{};
    return ended;
}

auto EditorUiFrameSession::Abort() -> Result<void> {
    if (!active_ || backend_ == nullptr || !hostToken_.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorUiFrameSession::Abort requires an active session");
    }
    auto aborted = backend_->AbortFrame(hostToken_);
    if (aborted.IsErr()) {
        return aborted;
    }
    active_ = false;
    backend_ = nullptr;
    window_ = nullptr;
    hostToken_ = ui_runtime::UiHostFrameToken{};
    return Result<void>::Ok();
}

} // namespace duct::editor
