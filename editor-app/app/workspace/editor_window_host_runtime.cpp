#include "editor-app/app/workspace/editor_window_host_runtime.h"

#include "engine/core/error/error_code.h"

#include <string>
#include <unordered_map>
#include <utility>

namespace duct::editor {

namespace {

enum class HostCloseState : std::uint8_t {
    Open,
    AwaitingStateTransferCommit,
    DestructionReady,
};

struct HostRecord {
    EditorWindowHostKind kind = EditorWindowHostKind::PrimaryEditor;
    HostCloseState closeState = HostCloseState::Open;
    std::optional<EditorWindowHostIntent> pendingCloseIntent{};
    dgui::DguiPlatformViewportId viewport{};
    std::optional<platform::WindowId> window{};
    bool chromeConfigured = false;
};

template <typename T> [[nodiscard]] auto InvalidData(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto ChromeKindMatches(EditorWindowHostKind host,
                                     editor_widgets::DuctSecondaryWindowChromeKind chrome) noexcept
    -> bool {
    return (host == EditorWindowHostKind::Workspace &&
            chrome == editor_widgets::DuctSecondaryWindowChromeKind::Workspace) ||
           (host == EditorWindowHostKind::Tool &&
            chrome == editor_widgets::DuctSecondaryWindowChromeKind::Tool);
}

} // namespace

struct EditorWindowHostRuntime::Impl {
    std::unordered_map<EditorWindowHostId, HostRecord> hosts;
};

auto ResolveEditorWindowHostChromeProfile(EditorWindowHostKind kind)
    -> Result<EditorWindowHostChromeProfile> {
    switch (kind) {
    case EditorWindowHostKind::PrimaryEditor:
        return Result<EditorWindowHostChromeProfile>::Ok({
            .kind = kind,
            .secondaryChromeKind = std::nullopt,
            .taskbarMode = dgui::DguiAuxiliaryHostTaskbarMode::Normal,
            .allowMinimize = true,
            .closeIntent = EditorWindowHostIntentKind::RequestApplicationClose,
        });
    case EditorWindowHostKind::Workspace:
        return Result<EditorWindowHostChromeProfile>::Ok({
            .kind = kind,
            .secondaryChromeKind = editor_widgets::DuctSecondaryWindowChromeKind::Workspace,
            .taskbarMode = dgui::DguiAuxiliaryHostTaskbarMode::Normal,
            .allowMinimize = true,
            .closeIntent = EditorWindowHostIntentKind::ReturnWorkspacesToPrimary,
        });
    case EditorWindowHostKind::Tool:
        return Result<EditorWindowHostChromeProfile>::Ok({
            .kind = kind,
            .secondaryChromeKind = editor_widgets::DuctSecondaryWindowChromeKind::Tool,
            .taskbarMode = dgui::DguiAuxiliaryHostTaskbarMode::Utility,
            .allowMinimize = false,
            .closeIntent = EditorWindowHostIntentKind::HideHostedPanes,
        });
    }
    return InvalidData<EditorWindowHostChromeProfile>("Editor window host kind is invalid");
}

EditorWindowHostRuntime::EditorWindowHostRuntime() : impl_(std::make_unique<Impl>()) {}

EditorWindowHostRuntime::~EditorWindowHostRuntime() = default;

EditorWindowHostRuntime::EditorWindowHostRuntime(EditorWindowHostRuntime&&) noexcept = default;

auto EditorWindowHostRuntime::operator=(EditorWindowHostRuntime&&) noexcept
    -> EditorWindowHostRuntime& = default;

auto EditorWindowHostRuntime::RegisterHost(const EditorWindowHostRegistration& registration)
    -> Result<void> {
    if (!registration.id.IsValid()) {
        return InvalidData<void>("Editor window host registration requires a valid identity");
    }
    auto profile = ResolveEditorWindowHostChromeProfile(registration.kind);
    if (profile.IsErr()) {
        return Result<void>::Err(std::move(profile).TakeError());
    }
    if (impl_->hosts.contains(registration.id)) {
        return InvalidData<void>("Editor window host identity is already registered");
    }
    impl_->hosts.emplace(registration.id, HostRecord{.kind = registration.kind});
    return Result<void>::Ok();
}

auto EditorWindowHostRuntime::PrepareFrame(IEditorManagedWindowPlatform& platform,
                                           EditorChromeController& chromeController,
                                           EditorWindowHostId host,
                                           const dgui::DguiAuxiliaryHostWindowResult& window)
    -> Result<EditorWindowHostPreparedFrame> {
    const auto found = impl_->hosts.find(host);
    if (found == impl_->hosts.end()) {
        return InvalidData<EditorWindowHostPreparedFrame>(
            "Editor window host frame references an unknown host");
    }
    HostRecord& record = found->second;
    if (record.kind == EditorWindowHostKind::PrimaryEditor) {
        return InvalidData<EditorWindowHostPreparedFrame>(
            "Primary Editor host does not use an auxiliary host window scope");
    }
    if (record.closeState == HostCloseState::DestructionReady) {
        return InvalidData<EditorWindowHostPreparedFrame>(
            "Editor window host cannot draw after close transfer committed");
    }
    if (!window.platformViewport.IsValid()) {
        return InvalidData<EditorWindowHostPreparedFrame>(
            "Editor window host frame requires a valid platform viewport identity");
    }

    EditorWindowHostPreparedFrame prepared{
        .id = host,
        .kind = record.kind,
        .window = window,
        .awaitingPlatformWindow = !window.platformWindowReady,
        .active = false,
    };
    if (!window.platformWindowReady) {
        return Result<EditorWindowHostPreparedFrame>::Ok(std::move(prepared));
    }

    auto viewport = platform.QueryPlatformViewport(window.platformViewport);
    if (viewport.IsErr()) {
        return Result<EditorWindowHostPreparedFrame>::Err(std::move(viewport).TakeError());
    }
    const auto& info = viewport.Unwrap();
    if (info.id != window.platformViewport || !info.windowId.IsValid() ||
        info.kind != dgui::DguiPlatformViewportKind::Auxiliary || info.logicalWidth == 0 ||
        info.logicalHeight == 0 || info.dpiScale <= 0.0F) {
        return InvalidData<EditorWindowHostPreparedFrame>(
            "Editor window host platform viewport facts are inconsistent");
    }

    const bool bindingChanged = record.viewport != info.id || record.window != info.windowId;
    if (!record.chromeConfigured || bindingChanged) {
        if (record.window.has_value() && record.window != info.windowId) {
            auto unregistered = chromeController.UnregisterManagedWindow(*record.window);
            if (unregistered.IsErr()) {
                return Result<EditorWindowHostPreparedFrame>::Err(
                    std::move(unregistered).TakeError());
            }
        }
        auto capabilities = platform.ConfigureCustomChrome(info.id);
        if (capabilities.IsErr()) {
            return Result<EditorWindowHostPreparedFrame>::Err(std::move(capabilities).TakeError());
        }
        auto registered = chromeController.RegisterManagedWindow(EditorManagedWindowChromeState{
            .windowId = info.windowId,
            .mode = platform::WindowChromeMode::CustomEditorChrome,
            .capabilities = capabilities.Unwrap(),
        });
        if (registered.IsErr()) {
            return Result<EditorWindowHostPreparedFrame>::Err(std::move(registered).TakeError());
        }
        record.viewport = info.id;
        record.window = info.windowId;
        record.chromeConfigured = true;
    }
    prepared.platformViewport = info;
    prepared.active = info.active && info.focused;
    return Result<EditorWindowHostPreparedFrame>::Ok(std::move(prepared));
}

auto EditorWindowHostRuntime::FinalizeFrame(
    IEditorManagedWindowPlatform& platform, EditorChromeController& chromeController,
    const EditorWindowHostPreparedFrame& prepared,
    const editor_widgets::DuctSecondaryWindowChromeResult& chrome,
    std::span<const editor_widgets::DuctWindowChromeRect> interactiveChromeRects)
    -> Result<EditorWindowHostFrameDecision> {
    const auto found = impl_->hosts.find(prepared.id);
    if (found == impl_->hosts.end() || found->second.kind != prepared.kind) {
        return InvalidData<EditorWindowHostFrameDecision>(
            "Editor window host finalized frame does not match a registered host");
    }
    HostRecord& record = found->second;
    if (!ChromeKindMatches(record.kind, chrome.layout.kind)) {
        return InvalidData<EditorWindowHostFrameDecision>(
            "Editor window host chrome kind does not match its product host kind");
    }
    if (prepared.awaitingPlatformWindow) {
        if (chrome.action != editor_widgets::DuctSecondaryWindowChromeAction::None) {
            return InvalidData<EditorWindowHostFrameDecision>(
                "Provisional Editor host viewport cannot execute chrome actions");
        }
        return Result<EditorWindowHostFrameDecision>::Ok({});
    }
    if (!prepared.platformViewport.has_value() ||
        prepared.platformViewport->id != record.viewport) {
        return InvalidData<EditorWindowHostFrameDecision>(
            "Editor window host finalized frame lost its platform viewport binding");
    }

    auto provider = chromeController.BuildHitTestProvider(prepared.platformViewport->logicalWidth,
                                                          prepared.platformViewport->logicalHeight,
                                                          chrome.layout, interactiveChromeRects);
    if (provider.IsErr()) {
        return Result<EditorWindowHostFrameDecision>::Err(std::move(provider).TakeError());
    }
    auto submitted =
        platform.SubmitHitTestProvider(prepared.platformViewport->id, std::move(provider).Unwrap());
    if (submitted.IsErr()) {
        return Result<EditorWindowHostFrameDecision>::Err(std::move(submitted).TakeError());
    }

    auto profile = ResolveEditorWindowHostChromeProfile(record.kind);
    if (profile.IsErr()) {
        return Result<EditorWindowHostFrameDecision>::Err(std::move(profile).TakeError());
    }
    if (record.closeState == HostCloseState::AwaitingStateTransferCommit) {
        return Result<EditorWindowHostFrameDecision>::Ok({});
    }

    EditorWindowHostFrameDecision decision;
    const auto stageClose = [&]() {
        record.pendingCloseIntent = EditorWindowHostIntent{
            .host = prepared.id,
            .kind = profile.Unwrap().closeIntent,
        };
        record.closeState = HostCloseState::AwaitingStateTransferCommit;
        decision.intent = record.pendingCloseIntent;
    };
    if (prepared.window.closeRequested ||
        chrome.action == editor_widgets::DuctSecondaryWindowChromeAction::Close) {
        stageClose();
        return Result<EditorWindowHostFrameDecision>::Ok(std::move(decision));
    }

    switch (chrome.action) {
    case editor_widgets::DuctSecondaryWindowChromeAction::None:
        break;
    case editor_widgets::DuctSecondaryWindowChromeAction::ReturnAll:
        if (record.kind != EditorWindowHostKind::Tool) {
            return InvalidData<EditorWindowHostFrameDecision>(
                "Return All is only valid for a Tool host");
        }
        decision.intent = EditorWindowHostIntent{
            .host = prepared.id,
            .kind = EditorWindowHostIntentKind::ReturnHostedPanesToAnchors,
        };
        break;
    case editor_widgets::DuctSecondaryWindowChromeAction::Minimize: {
        if (!profile.Unwrap().allowMinimize) {
            return InvalidData<EditorWindowHostFrameDecision>(
                "This Editor window host has no minimize action");
        }
        auto minimized = platform.Minimize(prepared.platformViewport->id);
        if (minimized.IsErr()) {
            return Result<EditorWindowHostFrameDecision>::Err(std::move(minimized).TakeError());
        }
        break;
    }
    case editor_widgets::DuctSecondaryWindowChromeAction::MaximizeOrRestore: {
        auto maximized = platform.MaximizeOrRestore(prepared.platformViewport->id);
        if (maximized.IsErr()) {
            return Result<EditorWindowHostFrameDecision>::Err(std::move(maximized).TakeError());
        }
        break;
    }
    case editor_widgets::DuctSecondaryWindowChromeAction::Close:
        break;
    }
    return Result<EditorWindowHostFrameDecision>::Ok(std::move(decision));
}

auto EditorWindowHostRuntime::CommitCloseIntent(const EditorWindowHostIntent& intent)
    -> Result<void> {
    const auto found = impl_->hosts.find(intent.host);
    if (found == impl_->hosts.end() ||
        found->second.closeState != HostCloseState::AwaitingStateTransferCommit ||
        found->second.pendingCloseIntent != intent) {
        return InvalidData<void>(
            "Editor window host close commit does not match the pending transfer");
    }
    found->second.closeState = HostCloseState::DestructionReady;
    found->second.pendingCloseIntent.reset();
    return Result<void>::Ok();
}

auto EditorWindowHostRuntime::AbortCloseIntent(EditorWindowHostId host) -> Result<void> {
    const auto found = impl_->hosts.find(host);
    if (found == impl_->hosts.end() ||
        found->second.closeState != HostCloseState::AwaitingStateTransferCommit) {
        return InvalidData<void>("Editor window host has no pending close transfer to abort");
    }
    found->second.closeState = HostCloseState::Open;
    found->second.pendingCloseIntent.reset();
    return Result<void>::Ok();
}

auto EditorWindowHostRuntime::IsDestructionReady(EditorWindowHostId host) const -> Result<bool> {
    const auto found = impl_->hosts.find(host);
    if (found == impl_->hosts.end()) {
        return InvalidData<bool>("Editor window host destruction query references unknown host");
    }
    return Result<bool>::Ok(found->second.closeState == HostCloseState::DestructionReady);
}

auto EditorWindowHostRuntime::ReleaseDestroyedHost(EditorChromeController& chromeController,
                                                   EditorWindowHostId host) -> Result<void> {
    const auto found = impl_->hosts.find(host);
    if (found == impl_->hosts.end() ||
        found->second.closeState != HostCloseState::DestructionReady) {
        return InvalidData<void>(
            "Editor window host release requires a committed destruction-ready host");
    }
    if (found->second.window.has_value()) {
        auto unregistered = chromeController.UnregisterManagedWindow(*found->second.window);
        if (unregistered.IsErr()) {
            return Result<void>::Err(std::move(unregistered).TakeError());
        }
    }
    impl_->hosts.erase(found);
    return Result<void>::Ok();
}

} // namespace duct::editor
