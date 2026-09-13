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

struct DockTabWellAccessoryDesc {
    DockHostId host;
    DockSemanticNodeId semanticNode;
    Id id;
    float width = 0.0F;
    float rightInset = 0.0F;
    bool disabled = false;
};

struct DockTabWellAccessoryResult {
    Rect tabWellRect{};
    Rect accessoryRect{};
    InteractionResult interaction{};
    bool visible = false;
};

struct DockTabWellLeadingAccessoryDesc {
    DockHostId host;
    DockSemanticNodeId semanticNode;
    Id id;
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorDockGroupDrag;
    float width = 0.0F;
    float iconSize = 0.0F;
    bool disabled = false;
};

struct DockTabWellLeadingAccessoryResult {
    Rect tabWellRect{};
    Rect accessoryRect{};
    InteractionResult interaction{};
    bool visible = false;
};

class DockRuntime final {
  public:
    DockRuntime();
    ~DockRuntime();

    DockRuntime(const DockRuntime&) = delete;
    auto operator=(const DockRuntime&) -> DockRuntime& = delete;
    DockRuntime(DockRuntime&&) noexcept;
    auto operator=(DockRuntime&&) noexcept -> DockRuntime&;

    [[nodiscard]] auto BeginHost(const Context& context, const DockHostDesc& desc)
        -> Result<DockHostScope>;
    [[nodiscard]] auto BeginPane(const Context& context, const DockPaneDesc& desc)
        -> Result<DockPaneScope>;
    [[nodiscard]] auto SubmitTabWellAccessory(const Context& context,
                                              const DockTabWellAccessoryDesc& desc)
        -> Result<DockTabWellAccessoryResult>;
    [[nodiscard]] auto SubmitTabWellLeadingAccessory(const Context& context,
                                                     const DockTabWellLeadingAccessoryDesc& desc)
        -> Result<DockTabWellLeadingAccessoryResult>;
    [[nodiscard]] auto Topology(DockHostId host) const -> Result<DockTopologySnapshot>;
    [[nodiscard]] auto ConsumeTopologyEvents(DockHostId host)
        -> Result<std::vector<DockTopologyEvent>>;
    [[nodiscard]] auto CaptureLayout(DockHostId host) const -> Result<ScopedDockLayoutBlob>;
    [[nodiscard]] auto RestoreLayout(DockHostId host, const ScopedDockLayoutBlob& blob)
        -> Result<void>;
    [[nodiscard]] auto Reset() -> Result<void>;

  private:
    [[nodiscard]] auto EndHost(DockHostId host, std::uint64_t hostFrameSerial) -> Result<void>;
    [[nodiscard]] auto EndPane(DockPaneId pane, std::uint64_t hostFrameSerial)
        -> Result<DockPaneResult>;
    void AbortHost(DockHostId host, std::uint64_t hostFrameSerial) noexcept;
    void AbortPane(DockPaneId pane, std::uint64_t hostFrameSerial) noexcept;

    struct Impl;
    std::unique_ptr<Impl> impl_;

    friend class DockHostScope;
    friend class DockPaneScope;
};

} // namespace duct::dgui
