# Editor UI Lab Roadmap Plan

## Goal

Record the editor UI elements that should be certified through `ui_lab` before they
graduate into `engine/ui/editor_widgets` and then re-enter `editor-app`.

This is a planning note, not an implementation status document. Items listed here are
future work unless `CODEBASE_REALITY.md` says they already exist.

## Current Repo Facts

- `labs/ui_lab/` exists and is opt-in through `DUCT_BUILD_LABS=ON`.
- `ui_lab` is a multi-window certification workspace with UI Lab Control,
  Diagnostics, DGUI Foundation, Theme Gallery, and Icon/Button/Toolbar/Panel
  Shell/Viewport Chrome/Dialog and Feedback/DGUI Quality Matrix windows.
- `UiLabAppState` owns runtime-only certification records for each matrix:
  matrix name, pass/warn/error state, first diagnostic message, and manual
  inspection notes. No persisted certification report format exists.
- Diagnostics aggregates runtime/widget/DGUI errors and can show only
  failing/warn matrix rows.
- DGUI Foundation Gallery displays fake lab data for typography, surfaces,
  controls, badges, rows, Basic/Refined/Product/Cinematic effects policy,
  Product texture shadow/noise availability, Cinematic blur request gate, and
  previous-frame DGUI stats.
- Icon Matrix covers every `EditorIconRole`, multiple preview sizes,
  tint/background variants, UV display, missing-role diagnostics, and
  alpha/background inspection guidance.
- Button Matrix covers text/icon/icon+text forms, primary/secondary/danger/ghost
  variants, idle/hover/pressed/selected/disabled states, narrow and long-label
  cases, and missing-icon diagnostics.
- Toolbar Matrix covers horizontal/vertical layout, disabled items, active item,
  icon-only, icon+text, and disabled-command error surface.
- Panel Shell, Viewport Chrome, and Dialog and Feedback matrices use
  lab-local fake data to certify visual states before any product workflow is
  reintroduced.
- DGUI Quality Matrix covers Basic/Refined/Product/Cinematic quality, texture
  shadow/noise availability, blur request acceptance/rejection, downgrade
  reason, and previous-frame draw stats.
- `engine/ui/editor_widgets/` already owns certified button, toolbar, status pill,
  viewport rect, and gizmo-related primitives.
- `editor-app` already consumes certified toolbar/status/product chrome through the
  E7.5 path.
- Content Browser, Console, Profiler, Graph, Sequencer, and Project Launcher product
  surfaces are still not wired back as certified product UI.

## Editor UI Element Map

### Global Shell

- Menu bar: File, Edit, View, Tools, Help.
- Toolbar: Select, Translate, Rotate, Scale, snap, play controls, save/undo/redo.
- Status bar: project state, save state, render backend, FPS, errors, background work.
- Docking and splitters: panel docking, resizable panes, saved layouts.
- Tabs: scene tabs, material tabs, graph tabs, multi-document tabs.

### Core Panels

- Viewport: scene view, grid, gizmo, camera controls, overlays, stats.
- Hierarchy / Outliner: entity tree, search, filters, parent-child drag/drop.
- Inspector / Properties: component editing, Transform, material fields, asset refs.
- Content / Asset Browser: folder tree, asset tiles, list rows, import state.
- Console / Log: log rows, filters, severity colors, command input.
- Profiler / Stats: CPU/GPU frame time, draw calls, memory, timing rows.
- Settings / Project Panel: project config, rendering config, input config, plugins.

### Primitive Controls

- Icon button, text button, tool button.
- Toggle, checkbox, radio, segmented control.
- Slider, drag numeric, stepper.
- Text input and search box.
- Combo box, dropdown, context menu.
- Tree view, list view, table.
- Collapsible header and section group.
- Color picker, gradient editor, curve editor.
- Modal dialog, toast, tooltip.
- Progress bar, spinner, error badge.
- Scrollbar, resize handle, separator.

## Recommended UI Lab Galleries

### 0. DGUI Foundation Gallery

Purpose: certify the DGUI visual foundation before product surfaces consume it:
typography roles, surface roles, base controls, badges, dense rows, cheap
effects, Product texture effects, Cinematic request gating, quality tiers, and
frame statistics.

Graduation target: DGUI primitives remain in `engine/ui/dgui`; product-specific
compositions graduate through `engine/ui/editor_widgets` before `editor-app`
consumes them.

### 1. Panel Shell Matrix

Purpose: certify panel title bars, dock-like surfaces, tabs, splitters, empty states,
loading states, and error states.

Graduation target: shared panel shell primitives in `engine/ui/editor_widgets`.

### 2. Inspector Controls Gallery

Purpose: certify editor property controls for Transform, `float3`, color, enum,
boolean, numeric ranges, asset references, and component sections.

Graduation target: inspector/property primitives that can be consumed by
`editor-panels` without product-local styling.

### 3. Asset Browser Gallery

Purpose: certify folder tree, asset tile, list row, thumbnail frame, search/filter
bar, selection, import/progress/error badges, and context menu.

Graduation target: asset browser primitives before Project Launcher and Content
Browser return to the product path.

### 4. Viewport Chrome Matrix

Purpose: certify viewport toolbar, overlay stats, camera mode controls, snap controls,
gizmo chrome, and render diagnostics badges.

Graduation target: viewport chrome primitives consumed by `EditorShell` and
`ViewportPanel`.

### 5. Dialog And Feedback Matrix

Purpose: certify modal dialogs, confirm/cancel flows, toast notifications, tooltips,
blocking errors, and progress indicators.

Graduation target: shared editor feedback primitives and project-entry UI flows.

## Execution Rules

- UI experiments must start in `labs/ui_lab/`.
- Product-ready controls must graduate into `engine/ui/editor_widgets/` before
  `editor-app` consumes them.
- `editor-app` must not hand-style button, hover, pressed, selected, disabled, icon,
  or theme details locally.
- Missing theme, missing icon, missing font, or missing asset diagnostics must be
  visible as explicit errors or lab diagnostics. No silent fallback.
- Runtime icon assets must follow
  [docs/engineering/ui-icon-asset-standards.md](../../engineering/ui-icon-asset-standards.md)
  before they enter the UI Lab atlas or product editor paths.
- Product surfaces such as Project Launcher, Content Browser, Console, and Profiler
  should return only after their required primitives are certified in UI Lab.

## Suggested Batch Order

1. Inspector Controls Matrix.
2. Asset Browser Matrix.
3. Project Launcher product re-entry after required shell/feedback/project-row
   primitives graduate into `engine/ui/editor_widgets`.
4. Content Browser / Console / Profiler product re-entry after their matrix
   coverage exists and graduates.

## Stop Conditions

- A UI element needs product behavior that is not evidenced in current repo contracts.
- A lab primitive starts depending on `editor-app` or `runtime-app`.
- Product code starts depending on `labs/**`.
- A product surface uses uncertified local styling to bypass `editor_widgets`.
- Missing icon, font, theme, or asset data is hidden behind a silent fallback.
