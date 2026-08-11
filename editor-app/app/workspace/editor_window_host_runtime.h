#pragma once

#include "editor_ids.h"
#include "editor_workspace_model.h"
#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_auxiliary_host_window.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/editor_widgets/duct_secondary_window_chrome.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>

namespace duct::editor {

enum class EditorWindowHostIntentKind : std::uint8_t {
    RequestApplicationClose,
    ReturnWorkspacesToPrimary,
    HideHostedPanes,
    ReturnHostedPanesToAnchors,
};

struct EditorWindowHostIntent {
    EditorWindowHostId host;
    EditorWindowHostIntentKind kind = EditorWindowHostIntentKind::RequestApplicationClose;

    friend constexpr auto operator==(const EditorWindowHostIntent&,
                                     const EditorWindowHostIntent&) noexcept -> bool = default;
};

struct EditorWindowHostChromeProfile {
    EditorWindowHostKind kind = EditorWindowHostKind::PrimaryEditor;
    std::optional<editor_widgets::DuctSecondaryWindowChromeKind> secondaryChromeKind;
    dgui::DguiAuxiliaryHostTaskbarMode taskbarMode = dgui::DguiAuxiliaryHostTaskbarMode::Normal;
    bool allowMinimize = true;
    EditorWindowHostIntentKind closeIntent = EditorWindowHostIntentKind::RequestApplicationClose;
};

[[nodiscard]] auto ResolveEditorWindowHostChromeProfile(EditorWindowHostKind kind)
    -> Result<EditorWindowHostChromeProfile>;

struct EditorWindowHostRegistration {
    EditorWindowHostId id;
    EditorWindowHostKind kind = EditorWindowHostKind::PrimaryEditor;
};

struct EditorWindowHostPreparedFrame {
    EditorWindowHostId id;
    EditorWindowHostKind kind = EditorWindowHostKind::PrimaryEditor;
    dgui::DguiAuxiliaryHostWindowResult window{};
    std::optional<dgui::DguiPlatformViewportInfo> platformViewport{};
    bool awaitingPlatformWindow = false;
    bool active = false;
};

struct EditorWindowHostFrameDecision {
    std::optional<EditorWindowHostIntent> intent;
};

class EditorWindowHostRuntime final {
  public:
    EditorWindowHostRuntime();
    ~EditorWindowHostRuntime();

    EditorWindowHostRuntime(const EditorWindowHostRuntime&) = delete;
    auto operator=(const EditorWindowHostRuntime&) -> EditorWindowHostRuntime& = delete;
    EditorWindowHostRuntime(EditorWindowHostRuntime&&) noexcept;
    auto operator=(EditorWindowHostRuntime&&) noexcept -> EditorWindowHostRuntime&;

    [[nodiscard]] auto RegisterHost(const EditorWindowHostRegistration& registration)
        -> Result<void>;
    [[nodiscard]] auto
    PrepareFrame(IEditorManagedWindowPlatform& platform, EditorChromeController& chromeController,
                 EditorWindowHostId host, const dgui::DguiAuxiliaryHostWindowResult& window)
        -> Result<EditorWindowHostPreparedFrame>;
    [[nodiscard]] auto
    FinalizeFrame(IEditorManagedWindowPlatform& platform, EditorChromeController& chromeController,
                  const EditorWindowHostPreparedFrame& prepared,
                  const editor_widgets::DuctSecondaryWindowChromeResult& chrome,
                  std::span<const editor_widgets::DuctWindowChromeRect> interactiveChromeRects = {})
        -> Result<EditorWindowHostFrameDecision>;

    [[nodiscard]] auto CommitCloseIntent(const EditorWindowHostIntent& intent) -> Result<void>;
    [[nodiscard]] auto AbortCloseIntent(EditorWindowHostId host) -> Result<void>;
    [[nodiscard]] auto IsDestructionReady(EditorWindowHostId host) const -> Result<bool>;
    [[nodiscard]] auto ReleaseDestroyedHost(EditorChromeController& chromeController,
                                            EditorWindowHostId host) -> Result<void>;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
