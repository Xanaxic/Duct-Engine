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

struct EditorSceneHierarchyPaneFrame {
    EditorSurfaceAvailability availability{};
    EditorSceneHierarchyDesc surface{};
};

struct EditorInspectorPaneFrame {
    EditorSurfaceAvailability availability{};
    EditorInspectorDesc surface{};
};

struct EditorAssetBrowserPaneFrame {
    EditorSurfaceAvailability availability{};
    EditorAssetBrowserDesc surface{};
};

struct EditorConsolePaneFrame {
    EditorSurfaceAvailability availability{};
    EditorConsoleDesc surface{};
};

struct EditorOutputLogPaneFrame {
    EditorSurfaceAvailability availability{};
    EditorOutputLogDesc surface{};
};

struct EditorScenePaneIntentCollector {
    std::vector<EditorSceneHierarchyIntent> hierarchy;
    std::vector<EditorInspectorIntent> inspector;
    EditorInspectorOwnerObservation inspectorOwner{};
    std::vector<EditorAssetBrowserIntent> assetBrowser;
    std::vector<EditorConsoleIntent> console;
    std::vector<EditorOutputLogIntent> outputLog;

    [[nodiscard]] auto Empty() const noexcept -> bool;
    void Clear() noexcept;
};

struct EditorScenePaneFrame {
    std::uint64_t frameSerial = 0;
    std::optional<EditorSceneHierarchyPaneFrame> hierarchy{};
    std::optional<EditorInspectorPaneFrame> inspector{};
    std::optional<EditorAssetBrowserPaneFrame> assetBrowser{};
    std::optional<EditorConsolePaneFrame> console{};
    std::optional<EditorOutputLogPaneFrame> outputLog{};
    EditorScenePaneIntentCollector& intents;
};

class EditorScenePaneFrameContext final {
  public:
    [[nodiscard]] auto BeginFrame(const EditorScenePaneFrame& frame) -> Result<void>;
    [[nodiscard]] auto FinishFrame(std::uint64_t frameSerial) -> Result<void>;
    [[nodiscard]] auto AbortFrame(std::uint64_t frameSerial) -> Result<void>;
    [[nodiscard]] auto HasActiveFrame() const noexcept -> bool { return activeFrame_ != nullptr; }

    [[nodiscard]] auto HierarchyAvailability(std::uint64_t frameSerial) const
        -> Result<EditorSurfaceAvailability>;
    [[nodiscard]] auto InspectorAvailability(std::uint64_t frameSerial) const
        -> Result<EditorSurfaceAvailability>;
    [[nodiscard]] auto AssetBrowserAvailability(std::uint64_t frameSerial) const
        -> Result<EditorSurfaceAvailability>;
    [[nodiscard]] auto ConsoleAvailability(std::uint64_t frameSerial) const
        -> Result<EditorSurfaceAvailability>;
    [[nodiscard]] auto OutputLogAvailability(std::uint64_t frameSerial) const
        -> Result<EditorSurfaceAvailability>;

    [[nodiscard]] auto DrawHierarchy(const EditorPaneDrawContext& context) const -> Result<void>;
    [[nodiscard]] auto DrawInspector(const EditorPaneDrawContext& context) const -> Result<void>;
    [[nodiscard]] auto DrawAssetBrowser(const EditorPaneDrawContext& context) const -> Result<void>;
    [[nodiscard]] auto DrawConsole(const EditorPaneDrawContext& context) const -> Result<void>;
    [[nodiscard]] auto DrawOutputLog(const EditorPaneDrawContext& context) const -> Result<void>;

  private:
    [[nodiscard]] auto RequireFrame(std::uint64_t frameSerial) const
        -> Result<std::reference_wrapper<const EditorScenePaneFrame>>;
    [[nodiscard]] auto RequireActiveFrame() const
        -> Result<std::reference_wrapper<const EditorScenePaneFrame>>;

    const EditorScenePaneFrame* activeFrame_ = nullptr;
};

} // namespace duct::editor
