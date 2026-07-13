#include "editor-app/app/render/editor_ui_frame_session.h"

#include "engine/core/error/error_code.h"
#include "engine/platform/window.h"
#include "engine/ui/dgui/dgui_context.h"

#include <exception>
#include <string>
#include <utility>

namespace duct::editor {

namespace {
[[noreturn]] void TerminateActiveUiSession() noexcept {
    std::terminate();
}
} // namespace

EditorUiFrameSession::~EditorUiFrameSession() {
    if (active_) {
        TerminateActiveUiSession();
    }
}

EditorUiFrameSession::EditorUiFrameSession(EditorUiFrameSession&& other) noexcept
    : owner_(other.owner_), backend_(other.backend_), window_(other.window_),
      dguiRuntime_(other.dguiRuntime_), hostToken_(other.hostToken_),
      dguiFrame_(std::move(other.dguiFrame_)), active_(other.active_) {
    other.owner_ = nullptr;
    other.backend_ = nullptr;
    other.window_ = nullptr;
    other.dguiRuntime_ = nullptr;
    other.hostToken_ = ui_runtime::UiHostFrameToken{};
    other.dguiFrame_.reset();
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
    owner_ = other.owner_;
    backend_ = other.backend_;
    window_ = other.window_;
    dguiRuntime_ = other.dguiRuntime_;
    hostToken_ = other.hostToken_;
    dguiFrame_ = std::move(other.dguiFrame_);
    active_ = other.active_;
    other.owner_ = nullptr;
    other.backend_ = nullptr;
    other.window_ = nullptr;
    other.dguiRuntime_ = nullptr;
    other.hostToken_ = ui_runtime::UiHostFrameToken{};
    other.dguiFrame_.reset();
    other.active_ = false;
    return *this;
}

auto EditorUiFrameSession::Begin(EditorProductUiHost& owner, imgui_backend::ImGuiBackend& backend,
                                 platform::Window& window, dgui::DguiRuntime& dguiRuntime,
                                 ui_runtime::EditorUiRuntime& uiRuntime, float deltaSeconds)
    -> Result<EditorUiFrameSession> {
    auto begun = backend.BeginFrame(window, deltaSeconds);
    if (begun.IsErr()) {
        return Result<EditorUiFrameSession>::Err(std::move(begun).TakeError());
    }

    const auto hostToken = begun.Unwrap();
    auto drawContext = uiRuntime.CreateDrawContext();
    if (drawContext.IsErr()) {
        auto aborted = backend.AbortFrame(hostToken);
        if (aborted.IsErr()) {
            return duct::PropagateError(std::move(aborted).TakeError(),
                                        "EditorUiFrameSession backend abort after draw context "
                                        "failure");
        }
        return Result<EditorUiFrameSession>::Err(std::move(drawContext).TakeError());
    }

    auto dguiFrame = dguiRuntime.BeginFrame(hostToken, drawContext.Unwrap());
    if (dguiFrame.IsErr()) {
        auto aborted = backend.AbortFrame(hostToken);
        if (aborted.IsErr()) {
            return duct::PropagateError(std::move(aborted).TakeError(),
                                        "EditorUiFrameSession backend abort after DGUI begin "
                                        "failure");
        }
        return Result<EditorUiFrameSession>::Err(std::move(dguiFrame).TakeError());
    }

    EditorUiFrameSession session;
    session.owner_ = &owner;
    session.backend_ = &backend;
    session.window_ = &window;
    session.dguiRuntime_ = &dguiRuntime;
    session.hostToken_ = hostToken;
    session.dguiFrame_ = std::move(dguiFrame).Unwrap();
    session.active_ = true;
    return Result<EditorUiFrameSession>::Ok(std::move(session));
}

auto EditorUiFrameSession::BelongsTo(const EditorProductUiHost& owner) const noexcept -> bool {
    return owner_ == &owner;
}

auto EditorUiFrameSession::ActiveDguiFrame() -> Result<std::reference_wrapper<dgui::DguiFrame>> {
    if (!active_ || !dguiFrame_.has_value()) {
        return Result<std::reference_wrapper<dgui::DguiFrame>>::Err(
            ErrorCode::InvalidData, "EditorUiFrameSession requires an active DGUI frame",
            duct::ErrorSubsystem::Editor);
    }
    return Result<std::reference_wrapper<dgui::DguiFrame>>::Ok(*dguiFrame_);
}

auto EditorUiFrameSession::End() -> Result<imgui_backend::UiBackendFinalizedFrameToken> {
    if (!active_ || backend_ == nullptr || window_ == nullptr || !hostToken_.IsValid() ||
        !dguiFrame_.has_value()) {
        return Result<imgui_backend::UiBackendFinalizedFrameToken>::Err(
            ErrorCode::InvalidData, "EditorUiFrameSession::End requires an active session",
            duct::ErrorSubsystem::Editor);
    }
    auto semanticTokenResult = dguiFrame_->End();
    if (semanticTokenResult.IsErr()) {
        auto aborted = Abort();
        if (aborted.IsErr()) {
            return duct::PropagateError(std::move(aborted).TakeError(),
                                        "EditorUiFrameSession abort after DGUI end failure");
        }
        return Result<imgui_backend::UiBackendFinalizedFrameToken>::Err(
            std::move(semanticTokenResult).TakeError());
    }
    const auto semanticToken = semanticTokenResult.Unwrap();
    if (!semanticToken.IsValid() || semanticToken.Serial() != hostToken_.Serial()) {
        auto aborted = Abort();
        if (aborted.IsErr()) {
            return duct::PropagateError(std::move(aborted).TakeError(),
                                        "EditorUiFrameSession abort after semantic token mismatch");
        }
        return Result<imgui_backend::UiBackendFinalizedFrameToken>::Err(
            ErrorCode::InvalidData,
            "EditorUiFrameSession semantic token does not match the host frame",
            duct::ErrorSubsystem::Editor);
    }
    auto ended = backend_->EndFrame(*window_, hostToken_);
    if (ended.IsErr()) {
        active_ = false;
        owner_ = nullptr;
        backend_ = nullptr;
        window_ = nullptr;
        dguiRuntime_ = nullptr;
        hostToken_ = ui_runtime::UiHostFrameToken{};
        dguiFrame_.reset();
        return Result<imgui_backend::UiBackendFinalizedFrameToken>::Err(
            std::move(ended).TakeError());
    }
    active_ = false;
    owner_ = nullptr;
    backend_ = nullptr;
    window_ = nullptr;
    dguiRuntime_ = nullptr;
    hostToken_ = ui_runtime::UiHostFrameToken{};
    dguiFrame_.reset();
    return ended;
}

auto EditorUiFrameSession::Abort() -> Result<void> {
    if (!active_ || backend_ == nullptr || !hostToken_.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorUiFrameSession::Abort requires an active session",
                                 duct::ErrorSubsystem::Editor);
    }
    Result<void> result = Result<void>::Ok();
    if (dguiFrame_.has_value()) {
        auto dguiAbort = dguiFrame_->Abort();
        if (dguiAbort.IsErr()) {
            result = Result<void>::Err(std::move(dguiAbort).TakeError());
        }
    }
    auto aborted = backend_->AbortFrame(hostToken_);
    if (result.IsOk() && aborted.IsErr()) {
        result = aborted;
    }
    active_ = false;
    owner_ = nullptr;
    backend_ = nullptr;
    window_ = nullptr;
    dguiRuntime_ = nullptr;
    hostToken_ = ui_runtime::UiHostFrameToken{};
    dguiFrame_.reset();
    return result;
}

} // namespace duct::editor
