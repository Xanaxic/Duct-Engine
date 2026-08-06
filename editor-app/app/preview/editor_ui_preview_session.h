#pragma once

#include "editor_ui_preview_asset_browser.h"
#include "engine/ui/editor_surfaces/editor_scene_context_deck_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_tool.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace duct::editor {

class EditorUiPreviewDocking;

inline constexpr std::size_t kEditorUiPreviewSceneToolCount = kEditorSceneToolCount;
inline constexpr std::size_t kEditorUiPreviewInspectorSectionCount = 6;

enum class EditorUiPreviewWorkspacePage : std::uint8_t {
    Scene,
    Materials,
    Animation,
    Profiler,
};

enum class EditorUiPreviewTransportState : std::uint8_t {
    Stopped,
    Playing,
    Paused,
};

struct EditorUiPreviewConsoleTranscriptEntry {
    std::string context;
    std::string command;
    std::string response;
};

// Persistent state owned by the preview route. Per-frame geometry and transient interaction
// observations remain in the renderer and must not be added here.
struct EditorUiPreviewWorkspaceState {
    std::size_t mode = 0;
    EditorSceneTool selectedTool = EditorSceneTool::Select;
    std::size_t sceneTab = 0;
    std::array<bool, 12> sceneTreeExpanded{true, true, true, true, true, true,
                                           true, true, true, true, true, true};
    std::array<std::array<bool, 12>, 3> sceneTreeVisible{{
        {true, true, true, true, true, true, true, true, true, true, true, true},
        {true, true, true, true, true, true, true, true, true, true, true, true},
        {true, true, true, true, true, true, true, true, true, true, true, true},
    }};
    std::array<std::array<bool, 12>, 3> sceneTreeLocked{};
    std::array<std::size_t, 3> sceneTreeSelection{6, 1, 0};
    std::array<std::string, 3> sceneTreeFilters{};
    std::array<float, 3> sceneTreeScrollOffsets{};
    std::size_t trayTab = 0;
    std::size_t consoleContext = 0;
    std::size_t outputSeverity = 0;
    std::size_t outputChannel = 0;
    int consoleHistoryCursor = -1;
    bool consolePaused = false;
    bool consoleWrap = true;
    bool outputPaused = false;
    bool outputAutoScroll = true;
    bool outputCleared = false;
    bool outputErrorExpanded = false;
    bool outputSourceOpened = false;
    std::string consoleCommand;
    std::string consoleSearch;
    std::string outputSearch;
    float consoleScroll = 0.0F;
    float outputScroll = 0.0F;
    std::vector<std::string> consoleHistory{"stat fps", "reload_shader duct_surface"};
    std::vector<EditorUiPreviewConsoleTranscriptEntry> consoleTranscript{
        {"Editor", "stat fps", "FPS: 117.3"},
        {"Editor", "reload_shader duct_surface", "Shader compiled successfully in 183 ms"},
    };
    EditorUiPreviewAssetBrowserState assetBrowser;
    std::size_t materialView = 0;
    std::size_t materialTool = 0;
    std::size_t materialNode = 2;
    std::size_t animationView = 0;
    std::size_t animationTool = 0;
    std::size_t animationTrack = 1;
    std::size_t animationFrame = 48;
    std::size_t profilerDomain = 0;
    std::size_t profilerTool = 0;
    std::size_t profilerFrame = 1217;
    bool contextDeckOpen = true;
    bool trayOpen = true;
    float trayDrawerHeight = 300.0F;
    bool viewportQuad = false;
    std::size_t activeViewportCell = 0;
    bool spaceLocal = false;
    bool pivotCenter = false;
    std::size_t gridSize = 1;
    std::size_t angleStep = 3;
    std::size_t inputMode = 0;
    std::size_t selectionScope = 0;
    std::size_t constraint = 3;
    std::size_t createOrigin = 0;
    std::size_t createParent = 0;
    std::size_t createPlacement = 0;
    std::size_t createCategory = 0;
    std::size_t createType = 0;
    std::size_t volumeShape = 0;
    std::array<std::array<bool, 4>, kEditorUiPreviewSceneToolCount> toolSections{{
        {true, true, true, true},
        {true, true, true, true},
        {true, true, true, true},
        {true, true, true, true},
        {true, true, true, true},
        {true, true, true, true},
        {true, true, true, true},
    }};
    std::array<float, kEditorUiPreviewSceneToolCount> deckScroll{};
    std::array<bool, 6> selectionFilters{true, true, true, true, true, true};
    std::array<bool, kEditorUiPreviewInspectorSectionCount> inspectorSections{true, true, true,
                                                                              true, true, true};
    float inspectorScroll = 0.0F;
    bool selectThrough = false;
    bool ignoreLocked = true;
    bool marqueeContain = false;
    bool preserveOffset = true;
    bool scaleUniform = false;
    bool linkAxes = true;
    bool preserveTransform = true;
    bool autoSelectCreated = true;
    bool surfaceAlign = false;
    bool duplicateOnDrag = true;
    bool gridSnap = true;
    bool angleSnap = true;
    bool scaleSnap = true;
    bool vertexSnap = false;
    bool surfaceSnap = false;
    bool xray = false;
    bool lockSelection = false;
    bool materialLivePreview = true;
    bool materialTwoSided = false;
    bool animationAutoKey = true;
    bool animationSnap = true;
    std::optional<EditorScenePivotAction> lastPivotAction;
    bool profilerCapturing = false;
    EditorUiPreviewTransportState transport = EditorUiPreviewTransportState::Stopped;
};

struct EditorUiPreviewSurfaceState {
    EditorUiPreviewWorkspacePage activeWorkspacePage = EditorUiPreviewWorkspacePage::Scene;
    std::size_t selectedDebugConfiguration = 0;
    bool debugSessionActive = false;
};

struct EditorUiPreviewSession {
    EditorUiPreviewSession();
    ~EditorUiPreviewSession();

    EditorUiPreviewSession(const EditorUiPreviewSession&) = delete;
    auto operator=(const EditorUiPreviewSession&) -> EditorUiPreviewSession& = delete;
    EditorUiPreviewSession(EditorUiPreviewSession&&) noexcept;
    auto operator=(EditorUiPreviewSession&&) noexcept -> EditorUiPreviewSession&;

    EditorUiPreviewSurfaceState surface;
    EditorUiPreviewWorkspaceState workspace;
    std::unique_ptr<EditorUiPreviewDocking> docking;
};

} // namespace duct::editor
