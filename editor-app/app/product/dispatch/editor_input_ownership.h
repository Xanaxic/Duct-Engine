#pragma once

#include "editor-app/app/workspace/editor_pane_identity.h"
#include "engine/platform/event.h"
#include "engine/ui/editor_framework/editor_binding_registry.h"

#include <optional>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

namespace duct::editor {

inline constexpr std::string_view kReleaseGameInputAction = "duct.action.play.release_input";
inline constexpr std::string_view kStopPlaySessionAction = "duct.action.play.stop";
inline constexpr std::string_view kStartPlaySessionAction = "duct.action.play.start";
inline constexpr std::string_view kStartSimulateSessionAction = "duct.action.play.simulate";

enum class ActionHandler { Command, Cancel, Panel, AssetBrowser, PlayInput };
[[nodiscard]] auto ResolveActionHandler(std::string_view action) noexcept -> ActionHandler;
[[nodiscard]] auto IsSceneSelectionAction(std::string_view action) noexcept -> bool;

struct ViewportFocus {
    friend auto operator==(ViewportFocus, ViewportFocus) -> bool = default;
};

struct ProfilerFocus {
    friend auto operator==(ProfilerFocus, ProfilerFocus) -> bool = default;
};
using FocusTarget = std::variant<ViewportFocus, PaneStableKey, ProfilerFocus>;

struct FocusLocation {
    FocusTarget target;
    platform::WindowId window;
    std::vector<PaneStableKey> tabs{};
    bool active = true;
};

struct FocusRequest {
    FocusTarget target;
    platform::WindowId window;
};

// Workbench owns this session. Native observations and accepted Workspace topology are
// inputs; the session never reads native UI state or stores persistent layout identities.
class InputSession {
  public:
    void Publish(std::vector<FocusLocation> locations, std::span<const FocusRequest> requests);
    void InitializeWindowFocus(platform::WindowId window);
    void ObserveWindowEvent(const platform::Event& event);
    void Suspend() noexcept;
    [[nodiscard]] auto ConsumeEvent(std::uint64_t sequence) noexcept -> bool;
    [[nodiscard]] auto AcceptsInput(platform::WindowId window) const noexcept -> bool;
    [[nodiscard]] auto Target(platform::WindowId window) const -> std::optional<FocusTarget>;
    [[nodiscard]] auto Owns(const FocusTarget& target, platform::WindowId window) const -> bool;
    [[nodiscard]] auto FocusedPane(platform::WindowId window) const -> std::optional<PaneStableKey>;

  private:
    struct WindowFocus {
        platform::WindowId window;
        std::optional<FocusTarget> target;
    };
    void Remember(platform::WindowId window, FocusTarget target);
    std::vector<FocusLocation> locations_;
    std::vector<WindowFocus> remembered_;
    platform::WindowId activeWindow_;
    bool ready_ = false;
    bool initializedWindowFocus_ = false;
    std::uint64_t lastConsumedSequence_ = 0;
};

/// Per-frame facts that decide which frozen InputContext values are active.
/// Modal, text, and navigation capture select a single exclusive chain used by both
/// receipt-time Trigger arbitration and frame-time Continuous / Axis resolution.
struct InputOwnershipFacts {
    bool profilerFocused = false;
    bool navigationCaptured = false;
    bool textInputActive = false;
    bool modalOpen = false;
    // Play spectator capture stands in for the navigation gate.
    bool playPointerCaptured = false;
    bool viewportFocused = false;
};

struct GizmoActivationFacts {
    bool paneAllowsActivation = false;
    bool navigationCaptured = false;
};

/// Builds the ordered activation set. Does not widen InputContext.
[[nodiscard]] auto ActiveInputContexts(const InputOwnershipFacts& facts)
    -> std::vector<editor_framework::InputContext>;

/// Applies the product-level navigation exclusion after the pane has resolved its local geometry.
[[nodiscard]] auto ResolveGizmoActivationAllowed(const GizmoActivationFacts& facts) noexcept
    -> bool;

} // namespace duct::editor
