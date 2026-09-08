#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_dock_topology.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace duct::dgui {

class DockRuntime;

enum class DockHostCapability : std::uint8_t {
    None = 0,
    UserSplit = 1U << 0U,
    NativeTabExtraction = 1U << 1U,
};

struct DockSplitResizePolicy {
    DockSplitAxis axis = DockSplitAxis::Vertical;
    float minimumPaneExtentLogical = 0.0F;

    friend auto operator==(const DockSplitResizePolicy&,
                           const DockSplitResizePolicy&) noexcept -> bool = default;
};

[[nodiscard]] constexpr auto operator|(DockHostCapability lhs,
                                       DockHostCapability rhs) noexcept
    -> DockHostCapability {
    return static_cast<DockHostCapability>(static_cast<std::uint8_t>(lhs) |
                                               static_cast<std::uint8_t>(rhs));
}

[[nodiscard]] constexpr auto HasFlag(DockHostCapability flags,
                                     DockHostCapability flag) noexcept -> bool {
    return (static_cast<std::uint8_t>(flags) & static_cast<std::uint8_t>(flag)) ==
           static_cast<std::uint8_t>(flag);
}

struct DockHostDesc {
    DockHostId id;
    std::string_view stableId;
    Vec2 size;
    DockTopologySnapshot topology;
    std::optional<ui_theme::UiFontBinding> tabFont{};
    DockHostCapability capabilities = DockHostCapability::None;
    std::optional<DockSplitResizePolicy> splitResize{};
    std::uint64_t topologyRevision = 1;
    bool initializeNativeTopology = true;
    bool captureTopology = true;
};

class DockHostScope final {
  public:
    DockHostScope() = default;
    ~DockHostScope();

    DockHostScope(const DockHostScope&) = delete;
    auto operator=(const DockHostScope&) -> DockHostScope& = delete;
    DockHostScope(DockHostScope&& other) noexcept;
    auto operator=(DockHostScope&& other) noexcept -> DockHostScope&;

    [[nodiscard]] auto IsActive() const noexcept -> bool { return active_; }
    [[nodiscard]] auto End() -> Result<void>;

  private:
    DockRuntime* runtime_ = nullptr;
    DockHostId host_;
    std::uint64_t hostFrameSerial_ = 0;
    bool active_ = false;

    friend class DockRuntime;
};

} // namespace duct::dgui
