#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_dock_host.h"
#include "engine/ui/dgui/dgui_dock_pane.h"
#include "engine/ui/dgui/dgui_dock_topology.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/dgui/dgui_scoped_dock_layout.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <memory>
#include <optional>
#include <vector>

namespace duct::dgui {

struct DguiDockTabWellAccessoryDesc {
    DguiDockHostId host;
    DguiDockSemanticNodeId semanticNode;
    DguiId id;
    float width = 0.0F;
    float rightInset = 0.0F;
    bool disabled = false;
};

struct DguiDockTabWellAccessoryResult {
    DguiRect tabWellRect{};
    DguiRect accessoryRect{};
    DguiInteractionResult interaction{};
    bool visible = false;
};

struct DguiDockTabWellLeadingAccessoryDesc {
    DguiDockHostId host;
    DguiDockSemanticNodeId semanticNode;
    DguiId id;
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorDockGroupDrag;
    float width = 0.0F;
    float iconSize = 0.0F;
    bool disabled = false;
};

struct DguiDockTabWellLeadingAccessoryResult {
    DguiRect tabWellRect{};
    DguiRect accessoryRect{};
    DguiInteractionResult interaction{};
    bool visible = false;
};

class DguiDockRuntime final {
  public:
    DguiDockRuntime();
    ~DguiDockRuntime();

    DguiDockRuntime(const DguiDockRuntime&) = delete;
    auto operator=(const DguiDockRuntime&) -> DguiDockRuntime& = delete;
    DguiDockRuntime(DguiDockRuntime&&) noexcept;
    auto operator=(DguiDockRuntime&&) noexcept -> DguiDockRuntime&;

    [[nodiscard]] auto BeginHost(const DguiContext& context, const DguiDockHostDesc& desc)
        -> Result<DguiDockHostScope>;
    [[nodiscard]] auto BeginPane(const DguiContext& context, const DguiDockPaneDesc& desc)
        -> Result<DguiDockPaneScope>;
    [[nodiscard]] auto SubmitTabWellAccessory(const DguiContext& context,
                                              const DguiDockTabWellAccessoryDesc& desc)
        -> Result<DguiDockTabWellAccessoryResult>;
    [[nodiscard]] auto
    SubmitTabWellLeadingAccessory(const DguiContext& context,
                                  const DguiDockTabWellLeadingAccessoryDesc& desc)
        -> Result<DguiDockTabWellLeadingAccessoryResult>;
    [[nodiscard]] auto Topology(DguiDockHostId host) const -> Result<DguiDockTopologySnapshot>;
    [[nodiscard]] auto ConsumeTopologyEvents(DguiDockHostId host)
        -> Result<std::vector<DguiDockTopologyEvent>>;
    [[nodiscard]] auto CaptureLayout(DguiDockHostId host) const -> Result<DguiScopedDockLayoutBlob>;
    [[nodiscard]] auto RestoreLayout(DguiDockHostId host, const DguiScopedDockLayoutBlob& blob)
        -> Result<void>;
    [[nodiscard]] auto Reset() -> Result<void>;

  private:
    [[nodiscard]] auto EndHost(DguiDockHostId host, std::uint64_t hostFrameSerial) -> Result<void>;
    [[nodiscard]] auto EndPane(DguiDockPaneId pane, std::uint64_t hostFrameSerial)
        -> Result<DguiDockPaneResult>;
    void AbortHost(DguiDockHostId host, std::uint64_t hostFrameSerial) noexcept;
    void AbortPane(DguiDockPaneId pane, std::uint64_t hostFrameSerial) noexcept;

    struct Impl;
    std::unique_ptr<Impl> impl_;

    friend class DguiDockHostScope;
    friend class DguiDockPaneScope;
};

} // namespace duct::dgui
