#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_dock_constraints.h"
#include "engine/ui/dgui/dgui_dock_topology.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace duct::dgui {

class DguiDockRuntime;

enum class DguiDockPaneScrollOwner : std::uint8_t {
    NativeWindow,
    PaneContent,
};

enum class DguiDockPanePresentationState : std::uint8_t {
    Hidden,
    Transitioning,
    Ready,
};

struct DguiDockPaneDesc {
    DguiDockHostId host;
    DguiDockPaneId id;
    std::optional<DguiDockSemanticNodeId> semanticNode;
    std::string_view title;
    std::string_view stableWindowId;
    std::optional<ui_theme::EditorIconRole> iconRole;
    DguiDockPaneScrollOwner scrollOwner = DguiDockPaneScrollOwner::NativeWindow;
    bool iconOnlyWhenDocked = false;
    bool floatingCloseButton = false;
    bool* open = nullptr;
};

struct DguiDockPaneResult {
    DguiDockPanePresentationState presentation = DguiDockPanePresentationState::Hidden;
    bool visible = false;
    bool focused = false;
    bool hovered = false;
    bool docked = false;
    bool rawFloating = false;
    bool tabPressed = false;
    bool closeRequested = false;
    DguiRect contentRect;
    DguiPlatformViewportId platformViewport;
    float dpiScale = 1.0F;
};

class DguiDockPaneScope final {
  public:
    DguiDockPaneScope() = default;
    ~DguiDockPaneScope();

    DguiDockPaneScope(const DguiDockPaneScope&) = delete;
    auto operator=(const DguiDockPaneScope&) -> DguiDockPaneScope& = delete;
    DguiDockPaneScope(DguiDockPaneScope&& other) noexcept;
    auto operator=(DguiDockPaneScope&& other) noexcept -> DguiDockPaneScope&;

    [[nodiscard]] auto IsActive() const noexcept -> bool { return active_; }
    [[nodiscard]] auto FrameResult() const noexcept -> const DguiDockPaneResult& { return result_; }
    [[nodiscard]] auto End() -> Result<DguiDockPaneResult>;

  private:
    DguiDockRuntime* runtime_ = nullptr;
    DguiDockPaneId pane_;
    std::uint64_t hostFrameSerial_ = 0;
    DguiDockPaneResult result_{};
    bool active_ = false;

    friend class DguiDockRuntime;
};

} // namespace duct::dgui
