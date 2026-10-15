#pragma once

#include "editor_pane_context.h"
#include "engine/ui/editor_surfaces/editor_asset_browser_surface.h"
#include "engine/ui/editor_surfaces/editor_console_surface.h"
#include "engine/ui/editor_surfaces/editor_inspector_surface.h"
#include "engine/ui/editor_surfaces/editor_output_log_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_hierarchy_surface.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace duct::editor {

struct SceneHierarchyPaneFrame {
    SurfaceAvailability availability{};
    hierarchy::Desc surface{};
};

struct InspectorPaneFrame {
    SurfaceAvailability availability{};
    inspector::Desc surface{};
};

struct AssetBrowserPaneFrame {
    SurfaceAvailability availability{};
    asset_browser::Desc surface{};
};

struct ConsolePaneFrame {
    SurfaceAvailability availability{};
    ConsoleDesc surface{};
};

struct OutputLogPaneFrame {
    SurfaceAvailability availability{};
    OutputLogDesc surface{};
};

struct ScenePaneIntentCollector {
    std::vector<hierarchy::Intent> hierarchy;
    std::vector<inspector::Intent> inspector;
    inspector::OwnerObservation inspectorOwner{};
    std::vector<asset_browser::Intent> assetBrowser;
    std::vector<std::string> visibleAssetIds;
    std::vector<ConsoleIntent> console;
    std::vector<OutputLogIntent> outputLog;

    [[nodiscard]] auto Empty() const noexcept -> bool;
    void Clear() noexcept;
};

struct ScenePaneFrame {
    std::uint64_t frameSerial = 0;
    std::optional<SceneHierarchyPaneFrame> hierarchy{};
    std::optional<InspectorPaneFrame> inspector{};
    std::optional<AssetBrowserPaneFrame> assetBrowser{};
    std::optional<ConsolePaneFrame> console{};
    std::optional<OutputLogPaneFrame> outputLog{};
    ScenePaneIntentCollector& intents;
};

class ScenePaneFrameContext final {
  public:
    [[nodiscard]] auto BeginFrame(const ScenePaneFrame& frame) -> Result<void>;
    [[nodiscard]] auto FinishFrame(std::uint64_t frameSerial) -> Result<void>;
    [[nodiscard]] auto AbortFrame(std::uint64_t frameSerial) -> Result<void>;
    [[nodiscard]] auto HasActiveFrame() const noexcept -> bool { return activeFrame_ != nullptr; }

    [[nodiscard]] auto HierarchyAvailability(std::uint64_t frameSerial) const
        -> Result<SurfaceAvailability>;
    [[nodiscard]] auto InspectorAvailability(std::uint64_t frameSerial) const
        -> Result<SurfaceAvailability>;
    [[nodiscard]] auto AssetBrowserAvailability(std::uint64_t frameSerial) const
        -> Result<SurfaceAvailability>;
    [[nodiscard]] auto ConsoleAvailability(std::uint64_t frameSerial) const
        -> Result<SurfaceAvailability>;
    [[nodiscard]] auto OutputLogAvailability(std::uint64_t frameSerial) const
        -> Result<SurfaceAvailability>;

    [[nodiscard]] auto DrawHierarchy(const PaneDrawContext& context) const -> Result<void>;
    [[nodiscard]] auto DrawInspector(const PaneDrawContext& context) const -> Result<void>;
    [[nodiscard]] auto DrawAssetBrowser(const PaneDrawContext& context) const -> Result<void>;
    [[nodiscard]] auto DrawConsole(const PaneDrawContext& context) const -> Result<void>;
    [[nodiscard]] auto DrawOutputLog(const PaneDrawContext& context) const -> Result<void>;

  private:
    [[nodiscard]] auto RequireFrame(std::uint64_t frameSerial) const
        -> Result<std::reference_wrapper<const ScenePaneFrame>>;
    [[nodiscard]] auto RequireActiveFrame() const
        -> Result<std::reference_wrapper<const ScenePaneFrame>>;

    const ScenePaneFrame* activeFrame_ = nullptr;
};

} // namespace duct::editor
