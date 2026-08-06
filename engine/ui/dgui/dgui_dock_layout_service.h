#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace duct::dgui {

struct DguiDockspaceDesc {
    std::string_view stableId{};
    DguiVec2 size{};
    /// Set by the caller only when it will immediately apply a DGUI layout.
    /// DockBuilder must run before Dear ImGui submits the dockspace node.
    bool deferSubmissionForLayout = false;
};

enum class DguiDockPlacement : std::uint8_t {
    Center,
    Left,
    Right,
    Bottom,
    Floating,
};

struct DguiDockPanelPlacement {
    std::string stablePanelId;
    DguiDockPlacement placement = DguiDockPlacement::Center;
    bool open = true;
};

/// Opaque, frame-local dockspace reference. Native Dear ImGui IDs never cross
/// the DGUI boundary.
struct DguiDockspaceHandle {
  public:
    [[nodiscard]] auto IsValid() const noexcept -> bool { return value_ != 0; }

  private:
    std::uint64_t value_ = 0;

    friend class DguiDockLayoutService;
};

/// Opaque native docking payload owned by DGUI. The caller may persist this
/// value inside a higher-level, versioned application envelope, but must not
/// inspect or synthesize its contents.
struct DguiDockLayoutBlob {
    static constexpr std::uint32_t kSchemaVersion = 1;

    std::string nativePayload;
};

/// Migration-only DGUI Dock v1 compatibility bridge. New product code must use
/// DguiDockRuntime. This type remains temporarily available so existing Editor
/// callers can migrate without exposing native docking IDs or serialization.
class DguiDockLayoutService final {
  public:
    DguiDockLayoutService();
    ~DguiDockLayoutService();

    DguiDockLayoutService(const DguiDockLayoutService&) = delete;
    auto operator=(const DguiDockLayoutService&) -> DguiDockLayoutService& = delete;
    DguiDockLayoutService(DguiDockLayoutService&&) noexcept;
    auto operator=(DguiDockLayoutService&&) noexcept -> DguiDockLayoutService&;

    [[nodiscard]] auto BeginDockspace(const DguiContext& context, const DguiDockspaceDesc& desc)
        -> Result<DguiDockspaceHandle>;

    [[nodiscard]] auto ApplyBuiltInLayout(const DguiContext& context, DguiDockspaceHandle dockspace,
                                          std::span<const DguiDockPanelPlacement> panels)
        -> Result<void>;

    [[nodiscard]] auto LoadLayout(const DguiDockLayoutBlob& blob) -> Result<void>;
    [[nodiscard]] auto SaveLayout() const -> Result<DguiDockLayoutBlob>;

    [[nodiscard]] auto ResetLayout(const DguiContext& context, DguiDockspaceHandle dockspace,
                                   std::span<const DguiDockPanelPlacement> panels) -> Result<void>;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::dgui
