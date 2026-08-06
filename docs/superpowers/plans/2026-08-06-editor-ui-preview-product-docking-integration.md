# Editor UI Preview Product Docking Integration Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace the old formal Editor UI with the approved Preview visual system while adding a maintainable two-level workspace/pane architecture, real docking, detachable native windows, custom Duct chrome, real product data, deterministic layout recovery, and deletion of the old UI renderer.

**Architecture:** The product owns ordered Workspace Hosts and their top-level workspace tabs; DGUI/Dear ImGui owns pane docking inside each workspace. Every visible editor region is a stateless typed surface fed by an owning frame snapshot and returns typed intents. The existing document, scene, command, reflection, tool, viewport-rendering, UI-host, RHI, and platform foundations remain; the old `EditorShell`/`IEditorPanel`/service-bag composition model is replaced.

**Tech Stack:** C++20, DGUI, Dear ImGui docking branch, SDL3 platform windows, Duct custom window chrome, Duct `Result<T>`, `EditorProductUiHost`, RHI supplemental presentation targets, CMake/CTest/Pytest, GPU visual capture matrix.

## Global Constraints

- Implementation branch: `codex/editor-ui-preview`.
- This plan is derived from current source code and the product decisions made in the design discussion. Older Editor UI migration plans are not normative.
- Later decisions override earlier exploratory ideas. In particular: do not remove docking; do not treat the four top workspace tabs as ordinary panes; do not keep the absolute-layout `EditorWorkspaceSurface` as the formal composition root.
- No public header above `engine/ui/dgui` or `engine/ui/imgui_backend` may expose `ImGui*`, `ImGuiID`, `ImGuiViewport`, `ImGuiDockNode`, or native window implementation types.
- Product UI code must not add architecture-checker exceptions.
- Formal Editor paths must never substitute Preview fixtures for unavailable document, scene, asset, viewport, command, profiler, animation, or material services. Unsupported capabilities are explicit and disabled.
- All persistent schemas are versioned. Invalid or incompatible native dock payloads fall back to a deterministic Duct preset while preserving recoverable product state.
- Workspace and pane moves are atomic transactions: no missing instance, duplicated instance, permanent placeholder, half-created host, or partially collapsed source tree may become committed state.
- Visible product chrome is always Duct-drawn. Product auxiliary windows use borderless native windows with native move/resize/snap/focus semantics and Duct client chrome; default Dear ImGui and visible system decorations are not accepted.
- A single workspace tab and a single pane tab remain visible so the user always has a drag-back handle.
- The main Editor host always exists. If every workspace is detached, it renders an empty workspace drop target and restore actions.
- Viewport render extent is derived from the current frame’s resolved pane content rectangle, not a stale panel size from a previous frame.
- Preview visual baselines remain immutable unless the user explicitly approves a visual change.
- Each batch must keep the branch buildable and testable. Do not defer all integration until the final batch.
- Every fallible operation returns `Result<T>` or `Result<void>` with explicit failure context.
- Use the default Windows verification route from `AGENTS.md`: MSVC + Ninja first; wrap long runs with `tools/run_with_watchdog.ps1`.
- Conventional commits: `type(scope): subject`.

---

## 1. Current Source Baseline

### 1.1 Preview assets that are worth preserving

The Preview branch already contains stateless shared surfaces for:

- Global toolbar.
- Context toolbar.
- Scene tool rail and context deck.
- Scene viewport visuals and interaction intents.
- Scene hierarchy.
- Inspector.
- Asset browser.
- Console.
- Output log.
- Materials.
- Animation.
- Profiler.
- Work tray shell.
- Status bar.
- Workspace shell/background.

The Preview adapter already uses typed models and typed intents for most regions. Those visual implementations are the approved source, not the old formal Editor panels.

### 1.2 Preview contracts that must be retired as top-level architecture

The following concepts are useful for the visual harness but wrong as the formal product root:

- `EditorWorkspacePageContent` as one active `variant<Scene, Materials, Animation, Profiler>`.
- One absolute `EditorWorkspaceLayout` containing every panel rectangle.
- `EditorSceneWorkspaceSurface` as the owner of viewport, hierarchy, inspector, toolbox, and work-tray composition.
- `EditorWorkTrayRegionSurface` as a fake internal tab container for Asset Browser, Console, and Output.
- `EditorUiPreviewSession` as the product state owner.
- Preview fixtures and fake interaction semantics.

They are replaced by ordered workspace instances, workspace window hosts, pane instances, and pane dock trees.

### 1.3 Old formal Editor code that is not a foundation

The old formal path is still centered on:

- `EditorWorkbench`.
- `EditorShell`.
- `EditorPanelRegistry`.
- `IEditorPanel`.
- `EditorServices`.
- `DguiDockLayoutService` v1.
- `ViewportPanel`.
- `HierarchyPanel`.
- `InspectorPanel`.
- `ProjectPanel`.

The domain logic embedded in those files may be extracted, but their drawing/composition model is deleted after cutover.

### 1.4 Existing lower-level foundations to retain

Retain and extend:

- `EditorProductUiHost` and its generation/frame lifecycle.
- `ImGuiBackend` supplemental presentation ownership and retirement.
- `DguiRuntime`, `DguiFrame`, `DguiCanvas`, and typed input.
- `EditorChromeController` concepts and platform hit-test contracts.
- `EditorDocumentRegistry`, `EditorDocumentController`, `EditorSceneDocument`.
- `EditContext`, selection, command stack, reflection and reflected-property commands.
- `EditorToolManager` and viewport navigation/tool controllers.
- Scene render runtime, viewport texture registration, analytic grid, clear color, and environment.
- UI theme, fonts, icons, and visual capture infrastructure.

### 1.5 Known capability gaps

The existing `DguiDockLayoutService` is insufficient because it only exposes:

- One dockspace handle.
- Fixed `Center/Left/Right/Bottom/Floating` placement.
- Hardcoded split ratios.
- Whole-context native payload save/load.
- No pane-window scope.
- No topology snapshot.
- No host identity.
- No semantic dock nodes.
- No return anchors.
- No floating-pane normalization.
- No Duct tab/chrome contract.
- No per-host scoped persistence.

The product UI backend currently initializes with multi-viewport disabled even though `ImGuiBackend` and `multi_window_lab` already support required multi-viewport mode.

---

## 2. Final Product Model

## 2.1 Two independent hierarchy levels

### Level A — Workspace Hosts

Top-level built-in workspaces:

- Scene.
- Materials.
- Animation.
- Profiler.

They are not ordinary panes. Each workspace owns its own pane dock tree and workspace-local UI state.

A Workspace Host owns an ordered list of workspace tabs:

```cpp
struct EditorWorkspaceHostState {
    EditorWorkspaceHostId id{};
    EditorWindowHostId windowHost{};
    std::vector<EditorWorkspaceInstanceId> orderedTabs{};
    std::optional<EditorWorkspaceInstanceId> activeTab{};
    bool primary = false;
};
```

Default:

```text
Primary Host
[Scene] [Materials] [Animation] [Profiler]
```

Dragging `Materials` out:

```text
Primary Host
[Scene] [Animation] [Profiler]

Workspace Host 2
[Materials]
```

The source list closes immediately after the detach transaction commits. A permanent empty slot is forbidden.

### Level B — Pane Dock Trees

Each workspace owns dockable pane instances.

Scene default panes:

- Toolbox.
- Scene Viewport.
- Hierarchy.
- Inspector.
- Asset Browser.
- Console.
- Output Log.

Materials default panes:

- Material Graph.
- Material Preview.
- Material Parameters.
- Material Node Inspector.
- Asset Browser reference or dedicated asset picker.

Animation default panes:

- Rig Preview.
- Track List.
- Timeline/Dope Sheet.
- Curve Editor.
- Key Inspector.

Profiler default panes:

- Frame Graph.
- Thread Timeline.
- Hotspots.
- Frame Inspector.

Pane docking uses DGUI/Dear ImGui. Workspace movement uses the product-owned Workspace Host runtime.

## 2.2 Window host kinds

```cpp
enum class EditorWindowHostKind : std::uint8_t {
    PrimaryEditor,
    Workspace,
    Tool,
};
```

### Primary Editor Host

Structure:

```text
Primary Duct Chrome
Global Bar containing global commands and Workspace Tab Strip
Active Workspace Top Tool Bar
Workspace Backdrop
Active Workspace Pane Dock Tree
Global Status/Notifications
```

The main window always exists.

### Secondary Workspace Host

Structure:

```text
Compact Duct Workspace Chrome
Workspace Tab Strip
Active Workspace Top Tool Bar
Workspace Backdrop
Active Workspace Pane Dock Tree
Optional workspace-local status
```

It may hold one or several workspace tabs. A single workspace tab remains visible.

Closing the platform window returns every contained workspace to the primary host, preserving tab order and internal pane layout, then destroys the auxiliary host.

### Tool Host

Structure:

```text
Compact Duct Tool Chrome
Workspace Backdrop
Pane Dock Tree
```

It may contain one pane or a tab/split group of panes. A single pane tab remains visible.

Closing the platform window hides its panes, preserves return anchors and pane UI state, and destroys the auxiliary host. Reopening a pane restores its previous location when valid or uses the workspace preset location.

## 2.3 Three drag handles with non-overlapping semantics

| Drag origin | Product action |
|---|---|
| Workspace tab | Move one whole workspace instance between Workspace Hosts or create a new Workspace Host |
| Pane tab | Move one pane instance within a pane dock tree, between workspace/tool hosts where allowed, or detach to a Tool Host |
| Window chrome | Move the native platform window only |

Viewport canvas, gizmos, inspector content, tree rows, scrollbars, splitters, and local toolbars are never window-drag handles.

## 2.4 Workspace tab behavior

Workspace tabs are product-managed, custom Duct tabs.

Rules:

1. Ordered storage uses a compact `std::vector`; no fixed slots.
2. Dragging starts with a visual ghost placeholder only.
3. The source list does not commit removal until the target host exists and accepts the workspace.
4. On commit, later tabs shift left immediately.
5. Cancel or host-creation failure restores the original list and active tab.
6. If the active tab is removed, activate the new item at the same index; if none exists, activate the previous last item.
7. Dragging back shows an insertion line between tabs.
8. An empty auxiliary Workspace Host is destroyed.
9. An empty primary host renders a drop target and `Restore Scene` / `Restore All`.
10. Non-drag actions exist: `Return to Main Window`, `Move to Window`, `Move to New Window`, `Reset Workspace Layout`.
11. Closing a workspace-host window returns tabs to the primary host; closing/hiding a workspace itself is a separate tab/menu command.

## 2.5 Scene workspace ownership

### Workspace-level fixed region

`Scene Context Bar` belongs to the Scene workspace, not to a pane. It contains high-frequency workspace controls:

- Object/Edit mode.
- World/Local.
- Pivot/Center.
- Grid size.
- Angle step.
- Grid/angle/vertex/surface snap summaries.
- Selection lock.
- Other compact workspace-wide controls.

It travels with the whole Scene workspace when that workspace is detached, but does not follow an individual viewport pane.

### Toolbox pane

`Tool Rail` and `Context Deck` form one dockable `Toolbox` pane.

The Tool Rail selects a tool. The Context Deck shows detailed parameters for the selected tool. Collapsing the deck retains the rail; detaching the Toolbox moves both rail and deck together.

### Viewport-local region

Each Scene Viewport pane owns:

- Pane tab/header drag handle.
- Perspective/orthographic selector.
- Lit/Show/Camera controls.
- Single/Quad controls.
- Play/Pause/Stop.
- Viewport stats and HUD.
- Real scene texture.
- Viewport-local camera and overlay state.

## 2.6 Workspace backdrop and pane surfaces

Below the host chrome/global/workspace bars, the host paints one continuous Workspace Backdrop.

Docking calculates geometry. Pane surfaces are visually inset over the backdrop:

```text
Workspace Backdrop
  + pane surface A
  + pane surface B
  + pane surface C
```

The backdrop remains visible:

- Between panes.
- Around the outer edge.
- Under visible splitter gaps.
- In an empty central document node.
- Around panes in a detached window.

This is visual layering, not absolute-position overlay windows. Every pane still owns a real dock node, clip region, focus/input region, minimum size, and tab.

Initial metrics:

```cpp
struct EditorWorkspaceVisualMetrics {
    float outerPadding = 4.0F;
    float paneGap = 4.0F;
    float visibleSplitterWidth = 4.0F;
    float splitterHitWidth = 8.0F;
    float paneRounding = 3.0F;
    float paneBorderWidth = 1.0F;
    float paneShadowExtent = 2.0F;
};
```

Splitter visuals use backdrop color at rest and a subtle raised state on hover. The hit target may be wider than the visible gap.

## 2.7 Default Scene dock tree and collapse rules

Default semantic tree:

```text
Scene Dock Root
├── Main/Bottom split
│   ├── Main Area
│   │   ├── Toolbox/CenterRight split
│   │   │   ├── Toolbox Pane
│   │   │   └── CenterRight
│   │   │       ├── Central Document Dock
│   │   │       │   └── Scene Viewport
│   │   │       └── Right Stack
│   │   │           ├── Hierarchy
│   │   │           └── Inspector
│   └── Bottom Group
│       ├── Asset Browser
│       ├── Console
│       └── Output Log
```

Exact collapse rules:

- Remove Hierarchy: Inspector fills the entire right stack vertically.
- Remove Inspector: Hierarchy fills the entire right stack vertically.
- Remove both: right stack disappears and the central document dock expands right.
- Collapse Context Deck: Tool Rail remains and central area partially expands left.
- Detach/hide Toolbox: the complete left node disappears and the central area expands left.
- Remove one bottom tab: remaining tabs keep the bottom node.
- Remove all bottom panes: bottom node disappears and main area expands down.
- Detach Scene Viewport: the Central Document Dock remains as an empty persistent drop target. Peripheral panes do not consume the central editor region.
- A normal leaf dock node with no panes is removed.
- A split node with one remaining child is collapsed and the child inherits the parent rectangle.
- A Tool Host with no panes is destroyed.
- A Workspace Host with no workspaces is destroyed unless it is the primary host.

The Dock Runtime must expose these semantics explicitly; product correctness must not depend on undocumented Dear ImGui cleanup behavior.

## 2.8 Viewport geometry and rendering

Moving an existing viewport moves the same `EditorViewportInstanceId`; it does not clone the camera or render output.

The pane frame returns:

```cpp
struct EditorViewportPaneGeometry {
    EditorPaneInstanceId pane{};
    EditorViewportInstanceId viewport{};
    EditorWindowHostId windowHost{};
    DguiPlatformViewportId platformViewport{};
    dgui::DguiRect paneRect{};
    dgui::DguiRect imageRect{};
    float dpiScale = 1.0F;
    bool visible = false;
    bool hovered = false;
    bool focused = false;
};
```

Frame ordering:

1. Begin UI frame.
2. Resolve host/workspace/pane layout.
3. Draw panes and collect current content geometry.
4. Apply current viewport image extent to the scene render runtime before frame-graph build.
5. Build/render scene output into the registered UI texture.
6. Render main and supplemental UI targets.

If the render runtime cannot resize after scene extraction but before frame-graph build, adjust the render-path ordering. Do not reintroduce a previous-frame `ViewportPanel` size cache as the final contract.

`Window > New Scene Viewport` is a future/multi-instance command. The architecture uses instance IDs now, but the first formal cutover may keep one Scene Viewport instance per Scene workspace.

## 2.9 Dock return anchors

Every pane records a semantic return anchor after a stable dock commit:

```cpp
struct EditorDockReturnAnchor {
    EditorWorkspaceInstanceId workspace{};
    EditorDockSemanticNodeId parentNode{};
    std::optional<EditorPaneInstanceId> sibling{};
    EditorDockSplitDirection splitDirection = EditorDockSplitDirection::None;
    EditorDockPlacementRelative placement = EditorDockPlacementRelative::Tab;
    float splitRatio = 0.5F;
    std::size_t tabIndex = 0;
};
```

Examples:

- Hierarchy: before Inspector in `Scene.RightStack`, vertical ratio 0.32.
- Inspector: after Hierarchy in `Scene.RightStack`.
- Toolbox: left of `Scene.Central`.
- Asset Browser: tab index 0 in `Scene.Bottom`.
- Console: tab index 1 in `Scene.Bottom`.
- Viewport: center in `Scene.Documents`.

`Return to Previous Dock` validates the anchor against the current workspace. If invalid, use the pane definition’s deterministic preset location and report recovery through diagnostics.

## 2.10 Duct chrome

Visible default Dear ImGui/system chrome is prohibited.

### Primary chrome

Full Duct chrome with brand, main menu, document/project information, minimize, maximize/restore, close.

### Workspace-window chrome

Compact application-style Duct chrome with:

- Duct mark.
- Active workspace title/context.
- Minimize.
- Maximize/restore.
- Close.

It has an Alt-Tab/taskbar identity. Close returns workspaces to the primary host.

### Tool-window chrome

Compact owned-tool chrome with:

- Duct tools mark/title.
- Context label.
- `Return All`/dock-back action.
- Maximize/restore.
- Close.
- No default minimize button.

Close hides panes and saves anchors.

Chrome belongs to the platform window host, never to a pane. A tool host containing Hierarchy and Inspector has one platform chrome and two pane regions.

All auxiliary windows are borderless native windows. Platform hit-test regions preserve:

- Caption dragging.
- Resize edges/corners.
- Double-click maximize.
- Windows Snap Layout where supported.
- System menu where supported.
- Focus, Z-order, DPI, and native shadow behavior.

## 2.11 State, frame models, and intents

### Product/domain state

Owned by `EditorDomainSession`:

- Project session.
- Documents and active document.
- Scene binding/world.
- Reflection.
- Selection and command stack.
- Tool manager.
- Viewport controller/camera.
- Asset services.
- Diagnostics/log sources.
- Material/animation/profiler services when real.

### UI state

Owned by Editor product runtime:

- Window hosts.
- Workspace ordered tabs.
- Active workspace per host.
- Workspace-local pane instances.
- Dock layout and return anchors.
- Pane UI state: tabs, expansion, scrolling, splitter preferences, search fields, menus.
- Modal/overlay state.

UI state never becomes a second source of truth for document dirtiness, selection, transform values, tool state, asset metadata, or play state.

### Owning frame snapshot

Every frame projection builds owning backing storage:

```cpp
class EditorProductFrameSnapshot {
  public:
    [[nodiscard]] auto View() const noexcept -> EditorProductFrameView;

  private:
    std::vector<std::string> strings_;
    std::vector<EditorHierarchyRowStorage> hierarchyRows_;
    std::vector<EditorInspectorSectionStorage> inspectorSections_;
    std::vector<EditorAssetStorage> assets_;
    EditorProductFrameView view_{};
};
```

Surfaces receive spans/string views into this snapshot. The snapshot remains alive through the complete UI draw.

### Intent classes

```cpp
using EditorProductIntent = std::variant<
    EditorUiStateIntent,
    EditorDomainIntent,
    EditorExternalIntent>;
```

- UI state intents: tab order, active tab, scroll, splitter, expansion, open/close, focus.
- Domain intents: select entity, edit property, activate tool, save, undo/redo, viewport transport.
- External intents: native dialogs, auxiliary host creation/destruction, import, build/run, application close.

Draw stages intents. UI-state changes that are required for same-frame visual coherence may be reduced into a transaction copy, but domain/external side effects commit only after UI-frame finalization succeeds.

## 2.12 Persistence

Persist two layers.

### Versioned product document

```cpp
struct EditorWorkspaceLayoutDocumentV1 {
    std::uint32_t schemaVersion = 1;
    std::vector<EditorWindowHostRecord> hosts;
    std::vector<EditorWorkspaceRecord> workspaces;
    std::vector<EditorPaneRecord> panes;
};
```

Contains:

- Workspace hosts and ordered tabs.
- Auxiliary window placement and host kind.
- Pane instances/open state.
- Document bindings.
- Pane UI state.
- Return anchors.
- Preset IDs.
- Last active workspace/pane.

### Opaque DGUI dock blobs

Capture per workspace/tool dock host:

```cpp
struct DguiScopedDockLayoutBlob {
    std::uint32_t schemaVersion = 1;
    std::string hostStableId;
    std::string nativePayload;
};
```

DGUI owns capture/filter/restore of the relevant dockspace subtree. Product code cannot inspect or synthesize native payloads.

Recovery:

1. Validate product schema.
2. Recreate hosts/workspaces/panes.
3. Attempt scoped dock restore.
4. If native restore fails, apply deterministic Duct preset for that workspace/tool host.
5. Preserve product state and report the recovery.
6. Never silently keep a partially restored topology.

---

## 3. Target Ownership and File Structure

## 3.1 Engine UI lower layer

### `engine/ui/imgui_backend`

Owns:

- Dear ImGui context and docking/multi-viewport activation.
- Auxiliary platform window and presentation target lifecycle.
- RHI frame-graph passes for supplemental targets.
- Platform viewport/window identity mapping.
- Retirement/fault diagnostics.

It does not know Editor workspace or pane semantics.

### `engine/ui/dgui`

Add/replace:

```text
dgui_dock_runtime.h/.cpp
dgui_dock_host.h/.cpp
dgui_dock_pane.h/.cpp
dgui_dock_topology.h/.cpp
dgui_auxiliary_host_window.h/.cpp
dgui_platform_viewport.h/.cpp
dgui_scoped_dock_layout.h/.cpp
```

Responsibilities:

- Typed dock hosts and dockable pane windows.
- Semantic node IDs and default presets.
- Dock topology snapshots/events.
- Detection and normalization of raw floating panes into managed Tool Hosts.
- Always-visible single pane tabs.
- Duct dock-tab styling and splitter metrics.
- Scoped dock persistence.
- Auxiliary host window scopes without native type leakage.

`dgui_dock_layout_service.*` v1 is replaced or reduced to a private compatibility adapter during migration, then deleted.

### `engine/ui/editor_widgets`

Add:

```text
duct_workspace_tab_strip.h/.cpp
duct_secondary_window_chrome.h/.cpp
duct_pane_surface.h/.cpp
duct_dock_empty_state.h/.cpp
duct_dock_preview_style.h/.cpp
```

### `engine/ui/editor_surfaces`

Add/refactor:

```text
editor_workspace_host_surface.h/.cpp
editor_workspace_empty_surface.h/.cpp
editor_toolbox_pane_surface.h/.cpp
editor_scene_viewport_pane_surface.h/.cpp
editor_material_graph_pane_surface.h/.cpp
editor_material_preview_pane_surface.h/.cpp
editor_animation_timeline_pane_surface.h/.cpp
editor_profiler_timeline_pane_surface.h/.cpp
```

Retain the existing pane-local visual code by moving it behind these pane surfaces.

Formal composition no longer consumes:

```text
editor_workspace_surface.*
editor_scene_workspace_surface.*
editor_workspace_layout.*
editor_work_tray_region_surface.*
```

Those files remain temporarily for Preview comparison, then are deleted after fixture migration.

## 3.2 Editor application layer

Create:

```text
editor-app/app/product/editor_product_controller.h/.cpp
editor-app/app/product/editor_domain_session.h/.cpp
editor-app/app/product/editor_product_ui_state.h
editor-app/app/product/editor_product_frame_snapshot.h/.cpp
editor-app/app/product/editor_product_action_queue.h/.cpp

editor-app/app/workspace/editor_ids.h
editor-app/app/workspace/editor_window_host_runtime.h/.cpp
editor-app/app/workspace/editor_workspace_runtime.h/.cpp
editor-app/app/workspace/editor_workspace_host_reducer.h/.cpp
editor-app/app/workspace/editor_workspace_drag_transaction.h/.cpp
editor-app/app/workspace/editor_pane_catalog.h/.cpp
editor-app/app/workspace/editor_pane_runtime.h/.cpp
editor-app/app/workspace/editor_workspace_presets.h/.cpp
editor-app/app/workspace/editor_workspace_persistence.h/.cpp

editor-app/app/product/projection/editor_scene_projector.h/.cpp
editor-app/app/product/projection/editor_hierarchy_projector.h/.cpp
editor-app/app/product/projection/editor_inspector_projector.h/.cpp
editor-app/app/product/projection/editor_asset_projector.h/.cpp
editor-app/app/product/projection/editor_material_projector.h/.cpp
editor-app/app/product/projection/editor_animation_projector.h/.cpp
editor-app/app/product/projection/editor_profiler_projector.h/.cpp
editor-app/app/product/projection/editor_status_projector.h/.cpp

editor-app/app/product/dispatch/editor_intent_router.h/.cpp
editor-app/app/product/dispatch/editor_workspace_intent_dispatcher.h/.cpp
editor-app/app/product/dispatch/editor_scene_intent_dispatcher.h/.cpp
editor-app/app/product/dispatch/editor_inspector_intent_dispatcher.h/.cpp
editor-app/app/product/dispatch/editor_asset_intent_dispatcher.h/.cpp
editor-app/app/product/dispatch/editor_external_intent_dispatcher.h/.cpp
```

`EditorDomainSession` reuses existing workbench document/command/viewport classes initially; those files can be relocated only when relocation serves a clear ownership boundary.

## 3.3 Tests

Create:

```text
tests/unit/editor_app/test_editor_workspace_host_reducer.cpp
tests/unit/editor_app/test_editor_workspace_drag_transaction.cpp
tests/unit/editor_app/test_editor_pane_runtime.cpp
tests/unit/editor_app/test_editor_workspace_persistence.cpp
tests/unit/editor_app/test_editor_product_action_queue.cpp
tests/unit/editor_app/test_editor_product_projection.cpp
tests/unit/editor_app/test_editor_intent_router.cpp

tests/unit/dgui/test_dgui_dock_runtime.cpp
tests/unit/dgui/test_dgui_dock_topology.cpp
tests/unit/dgui/test_dgui_auxiliary_host_window.cpp
tests/unit/dgui/test_dgui_scoped_dock_layout.cpp

tests/unit/editor_widgets/test_duct_workspace_tab_strip.cpp
tests/unit/editor_widgets/test_duct_secondary_window_chrome.cpp
tests/unit/editor_surfaces/test_editor_workspace_host_surface.cpp
tests/unit/editor_surfaces/test_editor_toolbox_pane_surface.cpp
tests/unit/editor_surfaces/test_editor_scene_viewport_pane_surface.cpp
```

Extend:

```text
tests/unit/imgui_backend/test_imgui_viewport_backend.cpp
tools/ui_visual/editor_ui_preview_visual_matrix.json
tools/ui_visual/run_editor_ui_preview_visual_matrix.ps1
```

---

## 4. Implementation Batches

### Task 1: Freeze the New Architecture Contract and Evidence Matrix

**Files:**
- Create: `docs/architecture/04-editor/editor-workspace-runtime.md`
- Create: `docs/architecture/04-editor/editor-window-hosts.md`
- Modify: `docs/architecture/04-editor/11-editor.md`
- Modify: `docs/architecture/04-editor/dgui.md`
- Modify: `docs/architecture/04-editor/ui-runtime.md`
- Modify: `docs/architecture/CODEBASE_REALITY.md`
- Modify: `tools/ui_visual/editor_ui_preview_visual_matrix.json`
- Test: `tools/tests/test_editor_ui_preview_visual_matrix.py`

**Interfaces:**
- Consumes: current Preview surfaces and current product entry path.
- Produces: authoritative ownership rules and a named visual/interaction scenario matrix used by every later batch.

- [ ] **Step 1: Write architecture docs with the exact ownership model**

Document:
- Product-managed Workspace Hosts.
- DGUI-managed pane dock trees.
- Window host kinds.
- Workspace/pane/window drag-handle separation.
- Backdrop/surface layering.
- Collapse rules.
- Custom chrome.
- Persistence layers.
- Current-source baseline and obsolete top-level Preview contracts.

- [ ] **Step 2: Add matrix scenario identifiers**

Add, without changing current PNG baselines:

```text
workspace-scene-default
workspace-materials-default
workspace-animation-default
workspace-profiler-default
pane-hierarchy-detached
pane-inspector-fills-right
pane-right-stack-empty
pane-toolbox-collapsed
pane-toolbox-detached
pane-bottom-one-removed
pane-bottom-empty
pane-viewport-detached
workspace-middle-tab-detached
workspace-tab-redocked
workspace-host-closed
tool-host-closed
secondary-window-active
secondary-window-inactive
secondary-window-dpi150
```

Scenarios not yet executable are marked `planned` in the matrix schema, not silently omitted.

- [ ] **Step 3: Add a matrix schema test**

Assert:
- Scenario IDs are unique.
- Every scenario declares required host kind.
- Every detach scenario declares source/target and expected collapse behavior.
- Planned scenarios cannot reference a baseline PNG until implemented.

- [ ] **Step 4: Run documentation and tool tests**

```powershell
python -m pytest tools\tests\test_editor_ui_preview_visual_matrix.py -q
python tools\check_ui_architecture_boundaries.py
python tools\check_include_boundaries.py
```

Expected: PASS.

- [ ] **Step 5: Run ArchMap workflow if architecture front matter changed**

```powershell
archmap check
archmap generate
archmap check --generated
python -m pytest tools\archmap\tests -q
git diff --check
```

Expected: PASS and generated files synchronized.

- [ ] **Step 6: Commit**

```powershell
git add docs/architecture tools/ui_visual tools/tests
git commit -m "docs(editor): define workspace and window host architecture"
```

### Task 2: Add Strongly Typed Workspace, Host, Pane, and Transaction Models

**Files:**
- Create: `editor-app/app/workspace/editor_ids.h`
- Create: `editor-app/app/workspace/editor_workspace_model.h`
- Create: `editor-app/app/workspace/editor_workspace_host_reducer.h`
- Create: `editor-app/app/workspace/editor_workspace_host_reducer.cpp`
- Create: `editor-app/app/workspace/editor_workspace_drag_transaction.h`
- Create: `editor-app/app/workspace/editor_workspace_drag_transaction.cpp`
- Test: `tests/unit/editor_app/test_editor_workspace_host_reducer.cpp`
- Test: `tests/unit/editor_app/test_editor_workspace_drag_transaction.cpp`
- Modify: `editor-app/app/CMakeLists.txt`
- Modify: `tests/unit/editor_app/CMakeLists.txt`

**Interfaces:**
- Produces:
  - `EditorWindowHostId`
  - `EditorWorkspaceHostId`
  - `EditorWorkspaceInstanceId`
  - `EditorPaneInstanceId`
  - `EditorViewportInstanceId`
  - `EditorWorkspaceHostState`
  - `EditorWorkspaceMoveRequest`
  - `EditorWorkspaceMoveTransaction`
  - `ReduceEditorWorkspaceHostAction(...)`

- [ ] **Step 1: Write failing reducer tests**

Cover:
- Remove middle tab and shift right tabs left.
- Active-tab fallback to the new same index.
- Active-tab fallback to previous last item.
- Empty primary host remains valid.
- Empty auxiliary host requests destruction.
- Duplicate workspace identity is rejected.
- A workspace cannot exist in two hosts.
- Reorder within one host.
- Insert at beginning/middle/end.
- Close auxiliary workspace host returns tabs to primary in original order.

- [ ] **Step 2: Run the tests and verify failure**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_editor_app_tests
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R "EditorWorkspaceHostReducer|EditorWorkspaceDragTransaction"
```

Expected: FAIL because models/reducer do not exist.

- [ ] **Step 3: Implement value types and validation**

Use opaque integer wrappers with:
- Invalid zero value.
- Equality/order/hash support.
- No implicit conversion between identity classes.

- [ ] **Step 4: Implement reducer as pure functions**

No platform windows, DGUI, filesystem, or domain services.

The reducer returns:

```cpp
struct EditorWorkspaceHostReduction {
    EditorWorkspaceRuntimeState next;
    std::vector<EditorWorkspaceHostEffect> effects;
};
```

Effects include:
- `CreateWorkspaceHost`.
- `DestroyWorkspaceHost`.
- `FocusWorkspaceHost`.
- `PersistWorkspaceLayout`.

- [ ] **Step 5: Implement atomic drag transaction**

States:

```text
Idle
Dragging
TargetPrepared
Committed
Canceled
Failed
```

The committed state is produced only after target-host creation succeeds.

- [ ] **Step 6: Run targeted tests**

Expected: PASS.

- [ ] **Step 7: Commit**

```powershell
git add editor-app/app/workspace tests/unit/editor_app editor-app/app/CMakeLists.txt tests/unit/editor_app/CMakeLists.txt
git commit -m "feat(editor): add workspace host state and transactions"
```

### Task 3: Replace DGUI Dock v1 with Typed Dock Runtime Contracts

**Files:**
- Create: `engine/ui/dgui/dgui_dock_topology.h`
- Create: `engine/ui/dgui/dgui_dock_runtime.h`
- Create: `engine/ui/dgui/dgui_dock_runtime.cpp`
- Create: `engine/ui/dgui/dgui_dock_host.h`
- Create: `engine/ui/dgui/dgui_dock_host.cpp`
- Create: `engine/ui/dgui/dgui_dock_pane.h`
- Create: `engine/ui/dgui/dgui_dock_pane.cpp`
- Modify: `engine/ui/dgui/CMakeLists.txt`
- Test: `tests/unit/dgui/test_dgui_dock_runtime.cpp`
- Test: `tests/unit/dgui/test_dgui_dock_topology.cpp`
- Modify: `tests/unit/dgui/CMakeLists.txt`

**Interfaces:**
- Produces:

```cpp
struct DguiDockHostId;
struct DguiDockPaneId;
struct DguiDockSemanticNodeId;
struct DguiDockHostDesc;
struct DguiDockPaneDesc;
struct DguiDockPaneResult;
struct DguiDockTopologySnapshot;
struct DguiDockTopologyEvent;
class DguiDockHostScope;
class DguiDockPaneScope;
class DguiDockRuntime;
```

- [ ] **Step 1: Write compile-contract tests**

Verify public headers compile without `imgui.h` and contain no forbidden native names.

- [ ] **Step 2: Write topology validation tests**

Cover:
- Duplicate pane IDs.
- Missing semantic node.
- Invalid split ratio.
- Cycle rejection.
- Normal leaf deletion.
- One-child split collapse.
- Persistent central-node preservation.
- Tab removal without node deletion.
- Empty host classification.

- [ ] **Step 3: Implement public typed contracts**

`DguiDockPaneResult` includes:

```cpp
struct DguiDockPaneResult {
    bool visible;
    bool focused;
    bool hovered;
    bool docked;
    bool rawFloating;
    dgui::DguiRect contentRect;
    DguiPlatformViewportId platformViewport;
    float dpiScale;
};
```

- [ ] **Step 4: Implement native adapter privately**

Use Dear ImGui docking/internal APIs only in `.cpp` files.

- [ ] **Step 5: Add topology snapshot/event extraction**

Events include:
- Pane tab reordered.
- Pane docked.
- Pane undocked.
- Pane became raw floating.
- Dock node collapsed.
- Active tab changed.
- Host became empty.

- [ ] **Step 6: Keep a temporary v1 adapter**

Implement old `DguiDockLayoutService` calls through v2 where practical so the old formal Editor continues to build during migration. Mark it deprecated in comments, not in the public type system.

- [ ] **Step 7: Run tests and architecture checker**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_dgui_tests
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R "DguiDock"
python tools\check_ui_architecture_boundaries.py
```

Expected: PASS.

- [ ] **Step 8: Commit**

```powershell
git add engine/ui/dgui tests/unit/dgui
git commit -m "feat(dgui): add typed dock runtime"
```

### Task 4: Implement Duct Dock Visual Layer, Backdrop, Tabs, and Splitters

**Files:**
- Create: `engine/ui/editor_widgets/duct_pane_surface.h`
- Create: `engine/ui/editor_widgets/duct_pane_surface.cpp`
- Create: `engine/ui/editor_widgets/duct_dock_tab_style.h`
- Create: `engine/ui/editor_widgets/duct_dock_tab_style.cpp`
- Create: `engine/ui/editor_widgets/duct_dock_empty_state.h`
- Create: `engine/ui/editor_widgets/duct_dock_empty_state.cpp`
- Modify: `engine/ui/dgui/dgui_dock_runtime.cpp`
- Modify: `engine/ui/dgui/internal/dgui_native_style.cpp`
- Modify: `engine/ui/editor_widgets/CMakeLists.txt`
- Test: `tests/unit/editor_widgets/test_duct_pane_surface.cpp`
- Test: `tests/unit/editor_widgets/test_duct_dock_tab_style.cpp`
- Test: `tests/unit/dgui/test_dgui_dock_runtime.cpp`

**Interfaces:**
- Consumes: Task 3 dock host/pane contracts.
- Produces:
  - Duct pane surface metrics.
  - Always-visible single pane tabs.
  - Backdrop gaps and splitter interaction geometry.
  - Persistent central empty-state rendering.

- [ ] **Step 1: Add geometry tests**

Assert:
- 4px visual gap.
- 8px splitter hit area centered on the visual gap.
- 4px outer padding.
- Shadows never extend into neighboring content rects.
- Single-tab strip retains drag target.
- Empty central node retains full central geometry.

- [ ] **Step 2: Apply Duct dock style inside DGUI**

Style:
- Backdrop-colored dock separators.
- No default blue/gray ImGui tab colors.
- Subtle selected fill.
- No orange top/bottom rail for ordinary local tabs.
- Duct fonts and icons.
- No native-style border around every dock node.

- [ ] **Step 3: Make pane windows transparent hosts**

The ImGui/DGUI pane host window provides docking/input/clip ownership. `DuctPaneSurface` draws the visible surface inset over the workspace backdrop.

- [ ] **Step 4: Implement single-tab visibility**

If Dear ImGui cannot guarantee the required result through stable flags/style, keep the native behavior private and implement a DGUI-owned tab rendering/drag bridge using internal APIs. Do not expose an ImGui tab contract upward.

- [ ] **Step 5: Render the empty central drop target**

Text/actions:
- `No editor open`
- `Drop a viewport or document here`
- `Open Scene Viewport`

- [ ] **Step 6: Run tests and Preview comparison**

Expected: geometry tests PASS and unchanged current Preview regions remain pixel-identical where no dock chrome is introduced.

- [ ] **Step 7: Commit**

```powershell
git add engine/ui/dgui engine/ui/editor_widgets tests/unit
git commit -m "feat(editor-ui): add Duct dock surface styling"
```

### Task 5: Activate Product Multi-Viewport and Expose Typed Platform-Viewport Identity

**Files:**
- Modify: `editor-app/app/render/editor_product_ui_backend.cpp`
- Modify: `editor-app/app/render/editor_product_ui_backend.h`
- Modify: `editor-app/app/render/editor_product_ui_host.cpp`
- Modify: `editor-app/app/render/editor_product_ui_host.h`
- Modify: `engine/ui/imgui_backend/imgui_backend.h`
- Modify: `engine/ui/imgui_backend/imgui_backend.cpp`
- Create: `engine/ui/dgui/dgui_platform_viewport.h`
- Create: `engine/ui/dgui/dgui_platform_viewport.cpp`
- Modify: `engine/ui/dgui/CMakeLists.txt`
- Extend: `tests/unit/imgui_backend/test_imgui_viewport_backend.cpp`
- Test: `tests/unit/dgui/test_dgui_platform_viewport.cpp`

**Interfaces:**
- Produces:
  - `DguiPlatformViewportId`.
  - Typed mapping from DGUI viewport to `platform::WindowId`.
  - Query for primary/auxiliary viewport, logical size, DPI, active/focused state.
  - Product multi-viewport initialization.

- [ ] **Step 1: Add failing product-init tests**

Verify Editor product initialization in required mode supplies:
- Platform.
- Primary window.
- Primary presentation target.
- Supplemental surface intent.
- Present mode.
- Budget.

- [ ] **Step 2: Change formal Editor backend policy**

Formal Editor uses `MultiViewportPolicy::Required`. Project Manager remains independently configured and does not inherit Editor auxiliary-window behavior unless explicitly needed.

- [ ] **Step 3: Expose typed viewport identity**

No native handles in public UI contracts.

- [ ] **Step 4: Integrate supplemental presentation targets into EditorRenderPath**

Collect, acquire, build UI frame-graph passes, report outcomes, and service retirements using the already-certified backend lifecycle.

- [ ] **Step 5: Add failure tests**

Cover:
- Auxiliary window creation failure.
- Presentation target creation failure.
- Resize/acquire/present failure.
- Close/redock retirement.
- Budget exhaustion.
- Primary host remains usable after recoverable auxiliary fault.

- [ ] **Step 6: Run backend and lab tests**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_imgui_backend_tests
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R "ImGuiViewport|MultiWindow"
```

Expected: PASS.

- [ ] **Step 7: Commit**

```powershell
git add editor-app/app/render engine/ui/imgui_backend engine/ui/dgui tests/unit
git commit -m "feat(editor): enable product multi-viewport"
```

### Task 6: Add Managed Auxiliary Host Windows and Custom Duct Chrome

**Files:**
- Create: `engine/ui/dgui/dgui_auxiliary_host_window.h`
- Create: `engine/ui/dgui/dgui_auxiliary_host_window.cpp`
- Create: `engine/ui/editor_widgets/duct_secondary_window_chrome.h`
- Create: `engine/ui/editor_widgets/duct_secondary_window_chrome.cpp`
- Create: `editor-app/app/workspace/editor_window_host_runtime.h`
- Create: `editor-app/app/workspace/editor_window_host_runtime.cpp`
- Modify: `engine/ui/editor_framework/editor_chrome_controller.h`
- Modify: `engine/ui/editor_framework/editor_chrome_controller.cpp`
- Modify: `engine/ui/dgui/CMakeLists.txt`
- Modify: `engine/ui/editor_widgets/CMakeLists.txt`
- Modify: `editor-app/app/CMakeLists.txt`
- Test: `tests/unit/dgui/test_dgui_auxiliary_host_window.cpp`
- Test: `tests/unit/editor_widgets/test_duct_secondary_window_chrome.cpp`
- Test: `tests/unit/editor_app/test_editor_window_host_runtime.cpp`

**Interfaces:**
- Produces:
  - `DguiAuxiliaryHostWindowScope`.
  - `EditorWindowHostRuntime`.
  - Primary/workspace/tool chrome descriptors.
  - Per-window hit-test submission.

- [ ] **Step 1: Write chrome geometry/hit-test tests**

Cover:
- Caption excludes buttons, tabs, and interactive controls.
- Resize borders/corners.
- Maximize button semantic region.
- Tool host has no minimize action.
- Workspace host close action returns workspaces.
- Tool host close action hides panes.
- Active/inactive chrome states.

- [ ] **Step 2: Implement borderless auxiliary host scope**

It creates/owns a DGUI host window that is forced into a supplemental platform viewport and reserves a chrome inset plus workspace-backdrop content area.

- [ ] **Step 3: Generalize chrome controller to any managed platform window**

Do not cache one global primary window. Associate per-window chrome state and capabilities by `platform::WindowId`.

- [ ] **Step 4: Draw Duct chrome**

No ImGui/system title bar is visible. The host window uses Duct chrome and platform hit-test semantics.

- [ ] **Step 5: Implement host close semantics**

- Workspace host: emit `ReturnWorkspacesToPrimary`.
- Tool host: emit `HideHostedPanes`.
- Empty host: request destruction only after state transfer/hide commits.

- [ ] **Step 6: Run tests and manual Windows snap check**

Verify drag, resize, maximize, Snap Layout, focus, and close.

- [ ] **Step 7: Commit**

```powershell
git add engine/ui/dgui engine/ui/editor_widgets engine/ui/editor_framework editor-app/app/workspace tests/unit
git commit -m "feat(editor): add custom auxiliary window hosts"
```

### Task 7: Implement Product-Managed Workspace Tabs and Workspace Hosts

**Files:**
- Create: `engine/ui/editor_widgets/duct_workspace_tab_strip.h`
- Create: `engine/ui/editor_widgets/duct_workspace_tab_strip.cpp`
- Create: `engine/ui/editor_surfaces/editor_workspace_host_surface.h`
- Create: `engine/ui/editor_surfaces/editor_workspace_host_surface.cpp`
- Create: `engine/ui/editor_surfaces/editor_workspace_empty_surface.h`
- Create: `engine/ui/editor_surfaces/editor_workspace_empty_surface.cpp`
- Create: `editor-app/app/workspace/editor_workspace_runtime.h`
- Create: `editor-app/app/workspace/editor_workspace_runtime.cpp`
- Modify: relevant CMake files
- Test: `tests/unit/editor_widgets/test_duct_workspace_tab_strip.cpp`
- Test: `tests/unit/editor_surfaces/test_editor_workspace_host_surface.cpp`
- Test: `tests/unit/editor_app/test_editor_workspace_runtime.cpp`

**Interfaces:**
- Consumes: Tasks 2 and 6.
- Produces: primary/secondary Workspace Hosts with custom ordered tabs and active workspace content.

- [ ] **Step 1: Write tab-strip interaction tests**

Cover:
- Reorder.
- Detach middle tab.
- Ghost placeholder.
- Insert line.
- Single tab remains visible.
- Context menu actions.
- Active fallback.
- Empty primary host.
- Tab width/overflow behavior.

- [ ] **Step 2: Implement custom drag payload**

Workspace drag is product-level and cannot be accepted by a pane dock target.

- [ ] **Step 3: Create a new Workspace Host on detach**

Host creation must succeed before the source list commits removal.

- [ ] **Step 4: Implement drag-back and host merge**

Move the workspace at the indicated insertion index. Destroy an empty auxiliary host.

- [ ] **Step 5: Implement close/return semantics**

Closing the auxiliary platform window returns contained tabs to the primary host.

- [ ] **Step 6: Render empty primary host**

Provide restore actions and a large workspace drop target over the backdrop.

- [ ] **Step 7: Run tests**

Expected: PASS.

- [ ] **Step 8: Commit**

```powershell
git add engine/ui/editor_widgets engine/ui/editor_surfaces editor-app/app/workspace tests/unit
git commit -m "feat(editor): add workspace hosts and detachable tabs"
```

### Task 8: Add Pane Catalog, Pane Instances, Presets, and Return Anchors

**Files:**
- Create: `editor-app/app/workspace/editor_pane_catalog.h`
- Create: `editor-app/app/workspace/editor_pane_catalog.cpp`
- Create: `editor-app/app/workspace/editor_pane_runtime.h`
- Create: `editor-app/app/workspace/editor_pane_runtime.cpp`
- Create: `editor-app/app/workspace/editor_workspace_presets.h`
- Create: `editor-app/app/workspace/editor_workspace_presets.cpp`
- Test: `tests/unit/editor_app/test_editor_pane_runtime.cpp`
- Test: `tests/unit/editor_app/test_editor_workspace_presets.cpp`

**Interfaces:**
- Produces:

```cpp
enum class EditorPaneKind;
struct EditorPaneDefinition;
struct EditorPaneInstanceState;
class EditorPaneCatalog;
class EditorPaneRuntime;
```

- [ ] **Step 1: Register pane definitions**

Each definition declares:
- Stable kind/name.
- Icon/title.
- Singleton/multi-instance.
- Close/dock/float policy.
- Workspace compatibility.
- Minimum/preferred size.
- Preset semantic node.
- Return-anchor policy.

- [ ] **Step 2: Write preset topology tests**

Assert exact Scene tree and default ratios.

- [ ] **Step 3: Write collapse tests**

Cover every rule from §2.7.

- [ ] **Step 4: Implement return-anchor capture/validation**

No path-hash or native-ID shortcuts.

- [ ] **Step 5: Implement raw-floating normalization**

A pane that Dear ImGui reports as raw floating is migrated into a managed Tool Host and redocked into that host’s dock root. A raw default ImGui floating title bar must not survive as stable product state.

- [ ] **Step 6: Run tests**

Expected: PASS.

- [ ] **Step 7: Commit**

```powershell
git add editor-app/app/workspace tests/unit/editor_app
git commit -m "feat(editor): add pane runtime and workspace presets"
```

### Task 9: Split Preview Composition into Formal Pane Surfaces

**Files:**
- Create: `engine/ui/editor_surfaces/editor_toolbox_pane_surface.h/.cpp`
- Create: `engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h/.cpp`
- Refactor: `engine/ui/editor_surfaces/editor_scene_hierarchy_surface.*`
- Refactor: `engine/ui/editor_surfaces/editor_inspector_surface.*`
- Refactor: `engine/ui/editor_surfaces/editor_asset_browser_surface.*`
- Refactor: `engine/ui/editor_surfaces/editor_console_surface.*`
- Refactor: `engine/ui/editor_surfaces/editor_output_log_surface.*`
- Refactor: Materials/Animation/Profiler surfaces into pane-local components
- Modify: `editor-app/app/preview/editor_ui_preview_workspace.cpp`
- Test: pane surface contract tests
- Modify: visual matrix harness

**Interfaces:**
- Consumes: Pane content rects and existing approved Preview visuals.
- Produces: one stateless surface per pane; Preview becomes a fixture adapter over the same pane host runtime.

- [ ] **Step 1: Extract Toolbox**

Move Tool Rail + Context Deck composition into one pane surface. Preserve collapsed rail-only state.

- [ ] **Step 2: Extract real viewport pane shell**

Add pane-local controls and a texture slot; retain approved HUD/control visuals.

- [ ] **Step 3: Remove fake Work Tray composition**

Asset Browser, Console, and Output become independent pane surfaces docked into the same preset bottom node.

- [ ] **Step 4: Decompose Materials**

Split current monolithic materials workspace surface into graph, preview, parameters, and inspector pane surfaces while preserving visual geometry within the default preset.

- [ ] **Step 5: Decompose Animation and Profiler**

Apply the same rule: pane-local drawing only; no page-level absolute layout owner.

- [ ] **Step 6: Make Preview call the new pane runtime**

Preview owns fixtures only. It uses the same workspace hosts, pane catalog, preset, dock runtime, and surfaces as formal Editor.

- [ ] **Step 7: Run all current exact-pixel Preview baselines**

Expected: existing approved states remain exact unless a specifically approved tab/chrome change is required.

- [ ] **Step 8: Commit**

```powershell
git add engine/ui/editor_surfaces editor-app/app/preview tests tools/ui_visual
git commit -m "refactor(editor-ui): split preview into dockable pane surfaces"
```

### Task 10: Add Editor Domain Session, Owning Frame Snapshot, and Style Sheet

**Files:**
- Create: `editor-app/app/product/editor_domain_session.h/.cpp`
- Create: `editor-app/app/product/editor_product_frame_snapshot.h/.cpp`
- Create: `editor-app/app/product/editor_product_style_sheet.h/.cpp`
- Refactor: existing `workbench` document/command/viewport ownership as needed
- Test: `tests/unit/editor_app/test_editor_product_projection.cpp`
- Test: `tests/unit/editor_app/test_editor_product_style_sheet.cpp`

**Interfaces:**
- Produces:
  - `EditorDomainSession`.
  - `EditorProductFrameSnapshot`.
  - `EditorProductStyleSheet`.

- [ ] **Step 1: Move ownership without changing behavior**

Domain session owns current document/scene/selection/commands/tools/viewport services. No UI drawing.

- [ ] **Step 2: Build owning frame snapshot**

No dangling spans or string views.

- [ ] **Step 3: Build cached style sheet**

Resolve fonts/colors/metrics on theme or DPI generation change, not through ad hoc Preview adapters every frame.

- [ ] **Step 4: Add validation tests**

Reject missing required services, invalid fonts, duplicate UI keys, invalid pane models, and unsupported state combinations.

- [ ] **Step 5: Commit**

```powershell
git add editor-app/app/product editor-app/app/workbench tests/unit/editor_app
git commit -m "refactor(editor): add domain session and frame snapshots"
```

### Task 11: Connect the Real Scene Viewport Through the New Pane Runtime

**Files:**
- Modify: `engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.*`
- Modify: `editor-app/app/workbench/viewport/editor_viewport_controller.*`
- Create: `editor-app/app/product/projection/editor_scene_projector.h/.cpp`
- Create: `editor-app/app/product/dispatch/editor_scene_intent_dispatcher.h/.cpp`
- Modify: `editor-app/app/render/editor_render_path.cpp`
- Test: `tests/unit/editor_surfaces/test_editor_scene_viewport_pane_surface.cpp`
- Test: `tests/unit/editor_app/test_editor_scene_viewport_integration.cpp`

**Interfaces:**
- Produces real viewport texture/model/geometry and scene intent execution.

- [ ] **Step 1: Extend viewport model with real texture state**

Explicit unavailable/valid state. No fake backdrop in formal mode.

- [ ] **Step 2: Return current pane image geometry**

Include host/platform viewport/DPI/focus/hover.

- [ ] **Step 3: Reorder render-path extent application**

Use current frame geometry before frame-graph build.

- [ ] **Step 4: Route input by active viewport pane and originating platform window**

Camera navigation and gizmos activate only over the correct viewport image.

- [ ] **Step 5: Test dock resize and detach**

Verify:
- Inspector/Hierarchy removal increases image extent.
- Bottom removal increases image height.
- Viewport detach changes platform viewport identity and extent.
- Selection/camera state survives movement.
- Empty central node remains in source workspace.

- [ ] **Step 6: Commit**

```powershell
git add engine/ui/editor_surfaces editor-app/app/product editor-app/app/render editor-app/app/workbench/viewport tests/unit
git commit -m "feat(editor): connect real scene viewport pane"
```

### Task 12: Connect Hierarchy, Inspector, Toolbox, and Context Bar

**Files:**
- Create: `editor-app/app/product/projection/editor_hierarchy_projector.h/.cpp`
- Create: `editor-app/app/product/projection/editor_inspector_projector.h/.cpp`
- Create: `editor-app/app/product/dispatch/editor_inspector_intent_dispatcher.h/.cpp`
- Modify: `engine/ui/editor_surfaces/editor_inspector_surface.*`
- Modify: `engine/ui/editor_surfaces/editor_scene_hierarchy_surface.*`
- Modify: `engine/ui/editor_surfaces/editor_toolbox_pane_surface.*`
- Modify: `engine/ui/editor_surfaces/editor_context_toolbar_surface.*`
- Test: hierarchy/inspector/toolbox integration tests

**Interfaces:**
- Produces real scene tree, selection, typed reflected properties, tool state, and workspace context controls.

- [ ] **Step 1: Replace string identity with `EditorUiKey` mappings**

Projectors map UI keys to durable scene/property addresses.

- [ ] **Step 2: Extend inspector rows to typed values**

Support bool, integer, float, float3, enum, text/read-only, and explicit unsupported states.

- [ ] **Step 3: Add property edit phases**

```cpp
enum class EditorPropertyEditPhase {
    Begin,
    Update,
    Commit,
    Cancel,
};
```

Continuous edits use command merge keys; commit/cancel semantics remain explicit.

- [ ] **Step 4: Connect hierarchy selection and expansion**

Visibility/lock actions are enabled only where real backend behavior exists.

- [ ] **Step 5: Connect Toolbox**

Unsupported tool options render disabled and do not mutate fake UI truth.

- [ ] **Step 6: Connect fixed Scene Context Bar**

It remains workspace-level and follows whole-workspace detach.

- [ ] **Step 7: Verify exact collapse behavior**

Hierarchy detach -> Inspector fills right.
Inspector detach -> Hierarchy fills right.
Both detach -> viewport expands right.
Toolbox detach -> viewport expands left.

- [ ] **Step 8: Commit**

```powershell
git add editor-app/app/product engine/ui/editor_surfaces tests/unit
git commit -m "feat(editor): connect scene hierarchy inspector and toolbox"
```

### Task 13: Connect Bottom Utility Panes and Remaining Workspaces

**Files:**
- Create/modify real projectors and dispatchers for Asset Browser, Console, Output, Materials, Animation, Profiler
- Modify corresponding pane surfaces
- Test: product projection/intent tests
- Extend visual matrix

**Interfaces:**
- Produces real or explicitly unavailable product content for all approved workspaces.

- [ ] **Step 1: Connect Console and Output**

Use real transcript/diagnostic sources. Preserve scroll, filter, pause/wrap/auto-scroll UI state.

- [ ] **Step 2: Connect Asset Browser**

Use real asset/VFS/database services where available. Missing thumbnail/import/create capabilities are explicit and disabled.

- [ ] **Step 3: Connect Materials**

No fake nodes on formal path. If material graph/document services are incomplete, show an honest unavailable state while retaining the workspace host and pane layout.

- [ ] **Step 4: Connect Animation and Profiler**

Apply the same rule: real data or explicit unavailable state.

- [ ] **Step 5: Verify bottom collapse rules**

One tab removed -> node remains.
Last tab removed -> main area expands down.
Return anchor restores tab order.

- [ ] **Step 6: Commit**

```powershell
git add editor-app/app/product engine/ui/editor_surfaces tests tools/ui_visual
git commit -m "feat(editor): connect utility and workspace panes"
```

### Task 14: Add Versioned Workspace Persistence and DPI Recovery

**Files:**
- Create: `engine/ui/dgui/dgui_scoped_dock_layout.h/.cpp`
- Create: `editor-app/app/workspace/editor_workspace_persistence.h/.cpp`
- Modify: settings paths/controllers
- Test: `tests/unit/dgui/test_dgui_scoped_dock_layout.cpp`
- Test: `tests/unit/editor_app/test_editor_workspace_persistence.cpp`

**Interfaces:**
- Produces product layout document and per-host opaque DGUI blobs.

- [ ] **Step 1: Write round-trip tests**

Cover:
- Primary + workspace + tool hosts.
- Ordered workspace tabs.
- Pane instances.
- Floating window placements.
- Return anchors.
- Active workspace/pane.
- Collapsed Toolbox.
- Empty central node.

- [ ] **Step 2: Implement scoped DGUI capture**

Capture only the requested dock host subtree and its pane windows.

- [ ] **Step 3: Implement recovery tests**

Corrupt native blob -> deterministic preset with product state preserved and diagnostic recorded.

- [ ] **Step 4: Integrate DPI rebuild**

Before UI generation destruction:
- Capture product state.
- Capture scoped dock blobs.
- Drain frames.
- Rebuild fonts/icons/backend.
- Recreate hosts.
- Restore product state and dock blobs.
- Reapply window placements using logical coordinates and per-monitor DPI.

- [ ] **Step 5: Commit**

```powershell
git add engine/ui/dgui editor-app/app/workspace editor-app/app/workbench/settings tests/unit
git commit -m "feat(editor): persist workspace and dock hosts"
```

### Task 15: Add Product Controller, Action Queue, and Cut Over the Formal Entry Path

**Files:**
- Create: `editor-app/app/product/editor_product_controller.h/.cpp`
- Create: `editor-app/app/product/editor_product_action_queue.h/.cpp`
- Create: intent router/dispatcher files
- Modify: `editor-app/app/render/editor_render_path.cpp`
- Modify: `editor-app/app/render/editor_render_path.h`
- Modify: `editor-app/app/CMakeLists.txt`
- Test: `tests/unit/editor_app/test_editor_product_action_queue.cpp`
- Test: `tests/unit/editor_app/test_editor_product_controller.cpp`
- Test: `tests/unit/editor_app/test_editor_product_entry_path.cpp`

**Interfaces:**
- Produces the only formal Editor product composition root.

- [ ] **Step 1: Implement action queue states**

```text
Idle
Collecting
Finalized
Committed
Aborted
```

External/domain actions commit only after successful UI finalization.

- [ ] **Step 2: Implement product controller frame flow**

- Begin domain frame.
- Build frame snapshot.
- Draw all hosts/workspaces/panes.
- Collect geometry and intents.
- Finalize UI.
- Apply viewport geometry.
- Commit intents.
- Persist dirty layout state at controlled points.

- [ ] **Step 3: Replace `EditorWorkbench::Draw` entry**

Formal path calls `EditorProductController`, not `EditorShell`.

- [ ] **Step 4: Preserve pending-close/native-dialog behavior**

Use product modal surfaces and finalized external actions.

- [ ] **Step 5: Add end-to-end entry-path tests**

Assert the real `EditorRenderPath` creates and consumes:
- Product controller.
- Workspace runtime.
- DGUI dock runtime.
- Real scene viewport.
- Multi-viewport backend.

- [ ] **Step 6: Commit**

```powershell
git add editor-app/app/product editor-app/app/render editor-app/app/CMakeLists.txt tests/unit/editor_app
git commit -m "feat(editor): cut over to product workspace runtime"
```

### Task 16: Certify Visual, Interaction, Multi-Window, and Failure Behavior

**Files:**
- Modify: `tools/ui_visual/editor_ui_preview_visual_matrix.json`
- Modify: capture scripts
- Add approved baseline PNGs after user review
- Extend multi-window lab or create product-specific certification harness
- Add manual runbook under `docs/engineering/`

**Interfaces:**
- Produces evidence required before deleting old/Preview routes.

- [ ] **Step 1: Implement all planned matrix scenarios**

Required states:
- Default four workspaces.
- Middle workspace detach and source tab compaction.
- Workspace redock insertion.
- Single workspace tab visible in auxiliary host.
- Workspace-host close return.
- Hierarchy detach and Inspector fill.
- Inspector detach and Hierarchy fill.
- Empty right stack and viewport expansion.
- Toolbox collapse.
- Toolbox detach.
- Bottom tab removal.
- Empty bottom and viewport expansion.
- Viewport detach with persistent central empty target.
- Pane redock.
- Tool-host close/hide.
- Active/inactive secondary chrome.
- 100% -> 150% DPI cross-monitor move.
- Auxiliary create/present/retire failure.

- [ ] **Step 2: Add geometry assertions**

Do not rely only on pixels. Assert host/pane rectangles, collapse results, splitter hit regions, tab order, platform viewport identity, and viewport render extent.

- [ ] **Step 3: Add repeated detach/redock lifecycle test**

At least 100 scripted cycles with resource/descriptor/window/target baselines returning to stable counts.

- [ ] **Step 4: Run targeted/full verification**

```powershell
.\tools\run_with_watchdog.ps1 -IdleTimeoutSeconds 600 -TimeoutSeconds 1800 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_editor
python tools\check_ui_architecture_boundaries.py
python tools\check_include_boundaries.py
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R "dgui|editor|imgui_backend|ui_runtime|ui_theme"
python -m pytest tools\tests tools\build_test\tests -q
```

Expected: PASS.

- [ ] **Step 5: Run GPU visual matrix**

Use strict current product assets and zero unexpected skips.

- [ ] **Step 6: User visual review**

Baseline changes are added only after explicit approval.

- [ ] **Step 7: Commit**

```powershell
git add tools docs/engineering tests
git commit -m "test(editor): certify docked multi-window product UI"
```

### Task 17: Delete the Old Editor UI and Preview Product Route

**Files to delete after all gates pass:**
- `engine/ui/editor_framework/editor_shell.h/.cpp`
- Old panel registry/interfaces if no other product consumer remains
- `engine/ui/editor_framework/viewport_panel.h/.cpp`
- `engine/ui/editor_panels/hierarchy_panel.h/.cpp`
- `engine/ui/editor_panels/inspector_panel.h/.cpp`
- `engine/ui/editor_panels/project_panel.h/.cpp`
- Old absolute workspace root files:
  - `editor_workspace_surface.*`
  - `editor_scene_workspace_surface.*`
  - `editor_workspace_layout.*`
  - `editor_work_tray_region_surface.*`
- `editor-app/app/preview/` product runtime adapters after fixtures move to tests/tools
- `--editor-preview` route and Preview-specific product theme/session glue
- DGUI dock v1 compatibility adapter
- Obsolete CMake target links and architecture references

**Files to preserve/move:**
- Approved pane surfaces/widgets.
- Preview fixture catalogs moved under `tests/fixtures/editor_product_ui/`.
- Visual baseline PNGs and scenario matrix.
- Capture scripts generalized to formal product hosts.

- [ ] **Step 1: Add a source-absence test**

Assert deleted types/paths are not referenced by formal product CMake or source.

- [ ] **Step 2: Delete old code in one focused batch**

Do not leave dead fallback routes.

- [ ] **Step 3: Update CMake and architecture docs**

Remove `duct_editor_panels` from `duct_editor_app` if no consumer remains. Update ArchMap front matter and regenerate outputs.

- [ ] **Step 4: Run full build/test/GPU/visual gates**

Expected: PASS.

- [ ] **Step 5: Commit**

```powershell
git add -A
git commit -m "refactor(editor-ui): remove legacy editor and preview routes"
```

### Task 18: Final Merge-Readiness Review

**Files:**
- Update: implementation plan status/checklist
- Update: `docs/architecture/CODEBASE_REALITY.md`
- Create: final handoff under `docs/engineering/` only if required by repository documentation policy

- [ ] **Step 1: Verify architecture closure**

Confirm:
- Formal entry path uses new owner.
- No fake data on product path.
- No raw floating default ImGui windows survive.
- All auxiliary windows have Duct chrome.
- Dock/pane/workspace ownership is unique.
- Persistent invalid states are rejected/recovered.
- Multi-window failures are observable.
- Viewport geometry is current-frame truth.

- [ ] **Step 2: Run final complete verification**

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -IdleTimeoutSeconds 600 -TimeoutSeconds 1800 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -IdleTimeoutSeconds 600 -TimeoutSeconds 1800 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
python tools\check_ui_architecture_boundaries.py
python tools\check_include_boundaries.py
python -m pytest tools\tests tools\build_test\tests -q
git diff --check
```

- [ ] **Step 3: Run Windows/Linux and GPU gates required by changed paths**

Record exact pass/failure evidence; do not report unsupported gates as passed.

- [ ] **Step 4: Commit final docs**

```powershell
git add docs
git commit -m "docs(editor): close product UI docking migration"
```

---

## 5. Commit Sequence

Recommended mergeable sequence:

1. `docs(editor): define workspace and window host architecture`
2. `feat(editor): add workspace host state and transactions`
3. `feat(dgui): add typed dock runtime`
4. `feat(editor-ui): add Duct dock surface styling`
5. `feat(editor): enable product multi-viewport`
6. `feat(editor): add custom auxiliary window hosts`
7. `feat(editor): add workspace hosts and detachable tabs`
8. `feat(editor): add pane runtime and workspace presets`
9. `refactor(editor-ui): split preview into dockable pane surfaces`
10. `refactor(editor): add domain session and frame snapshots`
11. `feat(editor): connect real scene viewport pane`
12. `feat(editor): connect scene hierarchy inspector and toolbox`
13. `feat(editor): connect utility and workspace panes`
14. `feat(editor): persist workspace and dock hosts`
15. `feat(editor): cut over to product workspace runtime`
16. `test(editor): certify docked multi-window product UI`
17. `refactor(editor-ui): remove legacy editor and preview routes`
18. `docs(editor): close product UI docking migration`

---

## 6. Stop Conditions

Stop the affected batch and report the exact gap if any condition occurs:

1. Dear ImGui cannot be made to provide the required single-pane tab drag behavior without exposing native contracts above DGUI.
2. A raw floating ImGui window cannot be normalized into a managed Tool Host without visible default chrome or unstable one-frame ownership.
3. Auxiliary platform windows cannot accept Duct hit-test providers while preserving native resize/snap/DPI behavior.
4. Scoped dock-host persistence cannot be implemented deterministically from the current docking backend.
5. Same-frame viewport content geometry cannot reach render-target sizing before frame-graph build.
6. A formal pane requires fake fixture data to appear complete.
7. A product action would need to execute before UI-frame finalization and cannot be made transactional.
8. A visual requirement would require adding an architecture-checker allowlist.
9. A change would make Project Manager or another product path depend on Editor-specific workspace code.
10. A proposed refactor crosses an unverified platform/persistence/product behavior decision not settled in this plan.

Do not resolve these by silently reducing visual fidelity, reintroducing absolute overlay composition, accepting default ImGui chrome, or creating a second source of truth.

---

## 7. Definition of Done

The migration is complete only when all statements are true:

- The formal Editor visually matches the approved Preview direction.
- Four workspace tabs can reorder, detach, merge, redock, and survive host close/restart.
- Removing a middle workspace tab compacts the source strip with no gap.
- Hierarchy/Inspector/Toolbox/bottom panes collapse exactly as specified.
- Viewport can detach through its pane tab; its source central node remains a drop target.
- Viewport render extent follows current dock geometry and detached-window DPI.
- All detached windows use Duct chrome and native platform behavior.
- Pane tabs and workspace tabs remain visible when alone.
- Pane and workspace drag handles have distinct semantics.
- Workspace backdrop fills all pane gaps and empty regions.
- Product state, UI state, dock native state, and platform-window state each have one clear owner.
- The formal path uses real data or explicit unavailable states.
- Old formal Editor drawing, old panel composition, absolute Preview root composition, and Preview product runtime are physically deleted.
- Unit, architecture, include-boundary, visual, GPU, multi-window lifecycle, and relevant portability gates pass with recorded evidence.
