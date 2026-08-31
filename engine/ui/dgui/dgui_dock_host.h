#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_dock_topology.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace duct::dgui {

class DguiDockRuntime;

enum class DguiDockHostCapability : std::uint8_t {
    None = 0,
    UserSplit = 1U << 0U,
    NativeTabExtraction = 1U << 1U,
};

struct DguiDockSplitResizePolicy {
    DguiDockSplitAxis axis = DguiDockSplitAxis::Vertical;
    float minimumPaneExtentLogical = 0.0F;

    friend auto operator==(const DguiDockSplitResizePolicy&,
                           const DguiDockSplitResizePolicy&) noexcept -> bool = default;
};

[[nodiscard]] constexpr auto operator|(DguiDockHostCapability lhs,
                                       DguiDockHostCapability rhs) noexcept
    -> DguiDockHostCapability {
    return static_cast<DguiDockHostCapability>(static_cast<std::uint8_t>(lhs) |
                                               static_cast<std::uint8_t>(rhs));
}

[[nodiscard]] constexpr auto HasFlag(DguiDockHostCapability flags,
                                     DguiDockHostCapability flag) noexcept -> bool {
    return (static_cast<std::uint8_t>(flags) & static_cast<std::uint8_t>(flag)) ==
           static_cast<std::uint8_t>(flag);
}

struct DguiDockHostDesc {
    DguiDockHostId id;
    std::string_view stableId;
    DguiVec2 size;
    DguiDockTopologySnapshot topology;
    std::optional<ui_theme::UiFontBinding> tabFont{};
    DguiDockHostCapability capabilities = DguiDockHostCapability::None;
    std::optional<DguiDockSplitResizePolicy> splitResize{};
    std::uint64_t topologyRevision = 1;
    bool initializeNativeTopology = true;
    bool captureTopology = true;
};

class DguiDockHostScope final {
  public:
    DguiDockHostScope() = default;
    ~DguiDockHostScope();

    DguiDockHostScope(const DguiDockHostScope&) = delete;
    auto operator=(const DguiDockHostScope&) -> DguiDockHostScope& = delete;
    DguiDockHostScope(DguiDockHostScope&& other) noexcept;
    auto operator=(DguiDockHostScope&& other) noexcept -> DguiDockHostScope&;

    [[nodiscard]] auto IsActive() const noexcept -> bool { return active_; }
    [[nodiscard]] auto End() -> Result<void>;

  private:
    DguiDockRuntime* runtime_ = nullptr;
    DguiDockHostId host_;
    std::uint64_t hostFrameSerial_ = 0;
    bool active_ = false;

    friend class DguiDockRuntime;
};

} // namespace duct::dgui
