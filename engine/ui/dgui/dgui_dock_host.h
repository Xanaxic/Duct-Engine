#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_dock_constraints.h"
#include "engine/ui/dgui/dgui_dock_topology.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace duct::dgui {

class DguiDockRuntime;

struct DguiDockHostDesc {
    DguiDockHostId id;
    std::string_view stableId;
    DguiVec2 size;
    DguiDockTopologySnapshot topology;
    std::optional<ui_theme::UiFontBinding> tabFont;
    std::uint64_t topologyRevision = 1;
    bool initializeNativeTopology = true;
    bool captureTopology = true;
    std::span<const DguiDockSplitConstraint> splitConstraints;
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
