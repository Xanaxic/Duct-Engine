#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_dock_topology.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace duct::dgui {

class DockRuntime;

enum class DockPaneScrollOwner : std::uint8_t {
    NativeWindow,
    PaneContent,
};

enum class DockPanePresentationState : std::uint8_t {
    Hidden,
    Transitioning,
    Ready,
};

struct DockPaneDesc {
    DockHostId host;
    DockPaneId id;
    std::optional<DockSemanticNodeId> semanticNode{};
    std::string_view title;
    std::string_view stableWindowId;
    std::optional<ui_theme::EditorIconRole> iconRole{};
    DockPaneScrollOwner scrollOwner = DockPaneScrollOwner::NativeWindow;
    bool floatingCloseButton = false;
    bool requestFocus = false;
    bool* open = nullptr;
};

struct DockPaneResult {
    DockPanePresentationState presentation = DockPanePresentationState::Hidden;
    bool visible = false;
    bool focused = false;
    bool hovered = false;
    bool docked = false;
    bool rawFloating = false;
    bool tabPressed = false;
    bool closeRequested = false;
    Rect contentRect{};
    PlatformViewportId platformViewport{};
    float dpiScale = 1.0F;
};

class DockPaneScope final {
  public:
    DockPaneScope() = default;
    ~DockPaneScope();

    DockPaneScope(const DockPaneScope&) = delete;
    auto operator=(const DockPaneScope&) -> DockPaneScope& = delete;
    DockPaneScope(DockPaneScope&& other) noexcept;
    auto operator=(DockPaneScope&& other) noexcept -> DockPaneScope&;

    [[nodiscard]] auto IsActive() const noexcept -> bool { return active_; }
    [[nodiscard]] auto FrameResult() const noexcept -> const DockPaneResult& { return result_; }
    [[nodiscard]] auto End() -> Result<DockPaneResult>;

  private:
    DockRuntime* runtime_ = nullptr;
    DockPaneId pane_;
    std::uint64_t hostFrameSerial_ = 0;
    DockPaneResult result_{};
    bool active_ = false;

    friend class DockRuntime;
};

} // namespace duct::dgui
