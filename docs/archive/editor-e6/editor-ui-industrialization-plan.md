# Editor UI Industrialization Plan

## Goal

Build the industrial workflow required before broad editor UI production starts. This plan is not
about making a few attractive widgets in isolation. It closes the full path from authored UI assets
to UI Lab certification, graduated product widgets, editor shell migration, and the first real
Project Launcher product workflow.

The target end-to-end path is:

```text
source UI assets
  -> deterministic atlas / generated manifest / provenance
  -> duct_imgui_backend texture registration
  -> duct_ui_runtime icon/effect/font runtime services
  -> duct_dgui primitives and quality policy
  -> duct_editor_widgets certified product widgets
  -> editor-app product surfaces
```

This is the UI equivalent of an engine subsystem going through import, validation, runtime
registration, public API ownership, product integration, and tests. No batch in this plan may ship a
temporary local ImGui styling path and call it product UI.

## Non-Goals

- Do not implement Content Browser in this plan. Content Browser requires project asset database
  integration, thumbnail policy/cache, import state, drag/drop, and asset identity decisions beyond
  this UI workflow foundation.
- Do not introduce a new UI backend, official ImGui platform/backend binding, web UI, or runtime game
  UI.
- Do not add native file dialog integration as a hidden subtask. If Project Launcher acceptance
  requires a native browse dialog, split that into a separate editor-platform/file-dialog foundation
  plan first.
- Do not implement real Cinematic blur/offscreen rendering. Current DGUI blur support is a request
  gate only.
- Do not make product code depend on `labs/**`, or make `labs/**` depend on `editor-app/**`.

## Plan-Start Repo Facts

These facts describe the repository state when this plan was written. Batch implementation must
update the architecture docs that describe current shipped reality.

- `duct_imgui_backend` owns Dear ImGui context, asset-backed font registry, raster icon/effect PNG
  decode/upload/register, and explicit UI texture budget
  (`docs/architecture/04-editor/imgui-backend.md`).
- `duct_ui_runtime` owns initialized theme store, icon registry, texture policy view, and optional
  effect texture catalog. It only borrows backend-provided packed texture ids and does not own GPU
  texture lifetime (`docs/architecture/04-editor/ui-runtime.md`).
- `duct_dgui` is v0 visual foundation: Duct-owned geometry/style/layout/stats, visual budget,
  Product texture effects, Cinematic blur request gate, base widgets, `SearchBox`, and virtual list
  exist. It does not define Project Launcher or Content Browser workflows
  (`docs/architecture/04-editor/dgui.md`).
- `duct_editor_widgets` already owns certified button, toolbar, status pill, viewport/gizmo
  primitives. Button/status compatibility APIs internally compose DGUI while keeping DGUI types out
  of public editor widget headers (`docs/architecture/04-editor/editor-widgets.md`).
- `ui_lab` exists as an opt-in lab target and already has Control, Diagnostics, DGUI Foundation,
  Theme, Button, Toolbar, and Icon Gallery windows (`labs/ui_lab/CMakeLists.txt`).
- At plan start, the icon manifest still used a bootstrap whole-atlas source with `sourceRect` entries
  (`resources/source/ui/icons/editor_icons.manifest.json`). The documented long-term pipeline is
  standalone source icons -> generator -> runtime atlas/generated headers/provenance
  (`docs/engineering/ui-icon-asset-standards.md`).
- `EditorShell::Draw()` still owns product workspace chrome and uses local ImGui window/child/menu
  layout. Toolbar/status already call certified widgets, but shell chrome, panel header, status bar
  structure, and viewport overlay are not fully DGUI/certified-widget surfaces.
- Project entry UI was intentionally removed. `ResolveEditorBootstrap()` returns an explicit error
  for no `--project` and invalid `--project`, pending UI Lab certification
  (`editor-app/app/editor_bootstrap.cpp`).
- `duct_editor_project` already provides project template creation and versioned `EditorProjectIndex`
  IO, but it explicitly does not provide UI (`docs/architecture/05-infrastructure/editor-project.md`).

## Architecture Decision

Industrial editor UI must move through three owner layers:

1. `duct_dgui` owns generic visual primitives, quality policy, and Duct-owned geometry contracts.
2. `duct_editor_widgets` owns certified editor/product compositions with stable public APIs that
   consume `ui_runtime::UiDrawContext`. Public headers should continue to hide DGUI implementation
   details unless a DGUI public type is intentionally part of the long-term contract.
3. Product surfaces (`editor_framework` and `editor-app`) own workflow state, command execution,
   project/session decisions, and error propagation. They consume certified widgets; they do not
   create local style systems.

This is not a shortcut because product behavior stays with product owners, DGUI remains a visual
foundation, the backend/runtime keep texture/font ownership, and assets are generated from source
with provenance instead of hand-maintained runtime blobs.

## Layer Constraints

- `labs/ui_lab` may depend on engine libraries only. It must not include `editor-app/**` or
  `runtime-app/**`.
- `engine/ui/dgui` must not depend on `editor_framework`, `editor_panels`, `editor-app`,
  `imgui_backend`, ECS, Scene, Resource, or Application.
- `engine/ui/editor_widgets` may depend on `duct_ui_runtime`, `duct_imgui_theme`, and privately on
  `duct_dgui` / `imgui::imgui`; it must not depend on `editor-app`, `runtime-app`, Application, ECS,
  Scene, or backend-specific headers.
- `engine/ui/editor_framework` may own shell/panel workflow and consume `duct_editor_widgets`, but
  it must not depend on `duct_application` or `editor-app`.
- `editor-app/app` is the only editor stack library allowed to depend on `duct_application`; it may
  assemble product entry paths and link `duct_editor_project` only when Project Launcher product
  re-entry is implemented.
- Third-party UI headers stay within their owner adapters according to
  `docs/engineering/ui-vendor-matrix.md`.

## Batch 1: UI Asset Authoring Pipeline

### Goal

Make icon and small UI visual asset production deterministic before new artwork starts. The output
must be source assets plus generated runtime assets, not hand-edited runtime atlas files.

### Entry Path

```text
resources/source/ui/icons/<class>/<role>_<size>.png
  -> resources/source/ui/icons/editor_icons.manifest.json
  -> tools/ui_icon_atlas/build_editor_icon_atlas.py
  -> resources/engine/ui/icons/duct_editor_icons.png
  -> engine/ui/imgui_theme/generated/editor_icon_roles.generated.h
  -> engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h
  -> resources/engine/ui/icons/duct_editor_icons.provenance.md
```

### Work

- Add `resources/source/ui/icons/README.md` that defines the source directory layout:
  `toolbar/`, `status/`, `asset/`, `brand/`, and `illustration/`.
- Keep `docs/engineering/ui-icon-asset-standards.md` as the human-facing asset spec, but update it
  when implementation details change: required source paths, role naming, generator command, and
  review checklist.
- Convert the runtime icon manifest away from whole-atlas bootstrap `sourceRect` entries for product
  icons. Product icons should reference individual source PNGs. `sourceRect` may remain only as a
  clearly named bootstrap/legacy escape hatch, and tests/checks must prevent it from silently being
  used for new production roles.
- Extend `tools/ui_icon_atlas/build_editor_icon_atlas.py` validation:
  - manifest version and atlas fields remain explicit;
  - role names remain stable PascalCase semantic names;
  - source files must exist and be PNG;
  - toolbar/status icons must include alpha and must not be fully opaque background blocks;
  - declared icon class must match allowed sizes from the standards doc;
  - duplicate roles, missing display names, invalid dimensions, and atlas overflow return non-zero
    errors;
  - `--check` verifies generated headers, runtime atlas, and provenance are current.
- Update generated headers only through the generator:
  - `engine/ui/imgui_theme/generated/editor_icon_roles.generated.h`
  - `engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h`
- Keep runtime output under `resources/engine/ui/icons/` and include source file hashes in
  `duct_editor_icons.provenance.md`.
- Add or update tests/checks that prove the generated manifest still initializes
  `UiIconRegistry` and that missing/duplicate/out-of-bounds roles remain explicit `Err`.
- Do not add icon fallback behavior. Missing artwork must fail generator/checks or show UI Lab
  diagnostics.

### File Targets

- `resources/source/ui/icons/README.md`
- `resources/source/ui/icons/editor_icons.manifest.json`
- `resources/source/ui/icons/**`
- `tools/ui_icon_atlas/build_editor_icon_atlas.py`
- `resources/engine/ui/icons/duct_editor_icons.png`
- `resources/engine/ui/icons/duct_editor_icons.provenance.md`
- `engine/ui/imgui_theme/generated/editor_icon_roles.generated.h`
- `engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h`
- `tests/unit/ui_runtime/test_ui_runtime.cpp`
- `tests/unit/editor_app/test_editor_ui_runtime_assets.cpp`

### Acceptance

- New toolbar/status/product roles are authored as individual source icons.
- `python tools/ui_icon_atlas/build_editor_icon_atlas.py --check` fails if generated runtime outputs
  are stale.
- Runtime icon role API stays semantic; product code never depends on atlas cell order.
- UI Lab Icon Gallery can show every role and report missing/out-of-range role diagnostics.
- Provenance identifies every source image hash and generated atlas hash.

### Validation

```powershell
python tools\ui_icon_atlas\build_editor_icon_atlas.py --check
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_ui_runtime
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_editor_ui_runtime_assets
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_ui_runtime|duct_test_editor_ui_runtime_assets"
python tools\check_include_boundaries.py
git diff --check
```

### Stop Conditions

- Stop if a requested icon role has no stable semantic role name.
- Stop if product code would need to reference atlas coordinates directly.
- Stop if a generated file was hand-edited instead of regenerated.

## Batch 2: UI Lab Certification Matrix

### Goal

Turn UI Lab from a showcase into a certification workspace. Each product UI category should have a
matrix of states, diagnostics, and manual gates before graduation.

### Work

- Add a small in-memory certification model to `UiLabAppState`:
  - matrix name;
  - pass/warn/error state;
  - first diagnostic message;
  - optional manual notes field if needed for on-screen inspection.
- Keep this model runtime-only for now. Do not invent a persisted certification file format unless a
  later batch explicitly needs versioned reporting.
- Expand existing windows instead of creating a monolithic gallery:
  - Icon Matrix: every role, multiple preview sizes, tint/background variants, UV display, missing
    role diagnostic, alpha/background inspection guidance.
  - Button Matrix: text/icon/icon+text, primary/secondary/danger/ghost, idle/hover/pressed/selected/
    disabled, narrow width, long labels, missing icon diagnostic.
  - Toolbar Matrix: horizontal/vertical, disabled items, active item, icon-only, icon+text,
    command error surface.
  - Panel Shell Matrix: panel title bar, panel header actions, tabs preview, empty/loading/error
    state, section divider.
  - Viewport Chrome Matrix: viewport overlay badges, camera mode controls, stats block, gizmo
    chrome, missing viewport texture diagnostic.
  - Dialog and Feedback Matrix: modal, confirm/cancel, toast, banner, tooltip, progress and error
    badge.
  - DGUI Quality Matrix: Basic/Refined/Product/Cinematic, texture shadow/noise availability, blur
    request acceptance/rejection, downgrade reason, previous-frame draw stats.
- Route every widget/result error to Diagnostics. UI Lab must not swallow errors because a window is
  only a visual test.
- Keep all lab-specific fake data in `labs/ui_lab`; do not graduate fake project/index/browser data
  into engine libraries.
- Add Control Window toggles for the new galleries and a "show only failing diagnostics" view.
- Add manual gate instructions to the plan or lab window comments only where automated tests cannot
  inspect visual clarity.

### File Targets

- `labs/ui_lab/ui_lab_app_state.h`
- `labs/ui_lab/ui_lab_app_state.cpp`
- `labs/ui_lab/ui_lab_render_path.cpp`
- `labs/ui_lab/windows/*`
- `labs/ui_lab/CMakeLists.txt`
- `docs/plans/editor-ui-lab-roadmap-plan.md`

### Acceptance

- UI Lab exposes the full certification matrix needed for icon/button/shell/feedback work.
- Each matrix window is independent and can be toggled from Control.
- Any missing theme/font/icon/effect dependency appears in Diagnostics.
- No lab code includes `editor-app/**` or `runtime-app/**`.
- No production code includes `labs/**`.

### Validation

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake -DDUCT_BUILD_LABS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target ui_lab
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_dgui
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_dgui"
python tools\check_include_boundaries.py
git diff --check
```

Manual gate:

- Launch `ui_lab`.
- Inspect each matrix at 1x and a high-DPI display scale if available.
- Confirm long text, disabled states, selected states, and missing asset diagnostics remain readable.
- Confirm Product-tier texture effects are visible when resources exist and diagnostic when absent.

### Stop Conditions

- Stop if a matrix needs product state not evidenced by current engine/editor contracts.
- Stop if UI Lab starts acting as product implementation instead of certification.

## Batch 3: Certified Product Widget Graduation

### Goal

Graduate certified compositions from UI Lab into stable `duct_editor_widgets` APIs. Product surfaces
must consume these APIs instead of copying lab code or styling local ImGui calls.

### Public Contract Direction

`duct_editor_widgets` public APIs should continue to consume `ui_runtime::UiDrawContext` and
product-facing desc/result structs. Internally they may compose DGUI. DGUI implementation types
should not leak into public editor widget headers unless a review explicitly decides that the type
is a durable editor-widget contract.

### Work

- Add certified widget APIs required by Shell and Project Launcher:
  - `DuctPanelHeader`: title, subtitle/status, optional leading icon, action buttons, active/dirty/
    error state.
  - `DuctEmptyState`: icon, title, detail, optional primary/secondary action.
  - `DuctFeedbackBanner`: info/warning/error/success state, message, optional action.
  - `DuctToastStack`: transient visual composition only; product owner supplies messages and
    lifetime state.
  - `DuctModalSurface`: modal shell/confirm layout; caller owns modal state and command execution.
  - `DuctProjectRow`: project display name, path, state valid/missing/corrupt, favorite pin, last
    opened text, selected/hovered/click result.
  - `DuctViewportOverlay`: compact overlay badges/stats/action strip for viewport chrome.
- Add DGUI primitives only when the widget cannot be expressed cleanly by existing `Button`,
  `IconButton`, `StatusBadge`, `DenseRow`, `Card`, `SidebarItem`, `SearchBox`, layout helpers, and
  draw primitives. Do not add wrappers that merely rename existing primitives.
- Keep property-row/Inspector-specific widgets out of this batch unless they are required by Shell
  or Project Launcher. Inspector controls should remain a later focused batch.
- Extend `duct_editor_widgets` tests:
  - desc validation;
  - no click for disabled actions;
  - missing icon/theme/runtime returns `Err`;
  - long labels do not require product-local truncation hacks;
  - public headers remain self-contained.
- Extend `duct_dgui` tests only for newly added generic primitives.
- Update architecture docs when public APIs or dependencies change.

### File Targets

- `engine/ui/editor_widgets/CMakeLists.txt`
- `engine/ui/editor_widgets/duct_panel_shell.h`
- `engine/ui/editor_widgets/duct_panel_shell.cpp`
- `engine/ui/editor_widgets/duct_feedback.h`
- `engine/ui/editor_widgets/duct_feedback.cpp`
- `engine/ui/editor_widgets/duct_project_widgets.h`
- `engine/ui/editor_widgets/duct_project_widgets.cpp`
- `engine/ui/editor_widgets/duct_viewport_chrome.h`
- `engine/ui/editor_widgets/duct_viewport_chrome.cpp`
- `engine/ui/editor_widgets/editor_widgets.h`
- `engine/ui/dgui/*` only if a real generic primitive is needed
- `tests/unit/editor_widgets/*`
- `tests/unit/dgui/*`
- `docs/architecture/04-editor/editor-widgets.md`
- `docs/architecture/04-editor/dgui.md` if DGUI public contract changes

### Acceptance

- UI Lab no longer owns production implementations for the graduated widgets.
- Product surfaces can draw panel headers, feedback, modal shells, project rows, and viewport chrome
  through `duct_editor_widgets`.
- Error behavior is explicit and test-covered.
- No app/framework/product code reads DGUI internals or local color constants to recreate widget
  styles.

### Validation

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_editor_widgets
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_dgui
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_editor_widgets|duct_test_dgui"
python tools\check_include_boundaries.py
git diff --check
```

If architecture front-matter, target dependencies, or module status change:

```powershell
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
```

### Stop Conditions

- Stop if a widget needs ECS/Scene/Application state. That belongs in product/framework, not
  `editor_widgets`.
- Stop if an API would persist runtime texture ids, ImGui ids, row indices, or path hashes as stable
  identity.

## Batch 4: Editor Shell DGUI Migration

### Goal

Prove the real editor workspace shell is consuming certified UI, not local product styling. This is
the industrial gate that turns DGUI from lab foundation into editor product chrome.

### Required State Machine

`EditorShell::Draw()` remains the owner of workspace chrome and dockspace:

```text
Validate services
  -> draw menu/caption area
  -> draw certified toolbar chrome
  -> create/apply stable dockspace
  -> draw certified status bar
  -> draw registered panels
  -> propagate any Result Err
```

The shell must not keep a second tool state. Active tool still comes from `EditorHost` services and
toolbar activation still dispatches through `EditorCommandRegistry`.

### Work

- Replace local shell styling/layout code in `EditorShell::Draw()` with certified widget calls where
  the visual surface is product chrome:
  - caption/menu row container;
  - toolbar shell background and spacing;
  - status bar container and diagnostic/status pills;
  - panel header/title surface where panels expose title/action chrome;
  - viewport overlay chrome and stats/action strip.
- Preserve existing dockspace ownership:
  - stable dockspace id remains `duct.editor.main_dockspace`;
  - `EditorLayoutManager` remains the owner of layout load/save/reset;
  - built-in default layout still applies only after a real dockspace exists.
- Keep menu command execution in `EditorMenuRegistry` and toolbar command execution in
  `EditorCommandRegistry`.
- Surface shell errors through `Result`, and ensure `EditorHost` / `EditorRenderPath` propagate them.
  Do not convert service/runtime/widget failures into absent UI.
- Add or update tests:
  - missing `UiDrawContext`/theme/menu/command/layout services return explicit `Err`;
  - unknown active tool remains explicit `Err`;
  - disabled toolbar item cannot activate;
  - shell can draw with certified widget services in a test ImGui context;
  - panel drawing remains the single `EditorPanelRegistry::DrawAll()` path.
- Update UI Lab Viewport Chrome and Panel Shell galleries to match the graduated shell widgets.

### File Targets

- `engine/ui/editor_framework/editor_shell.h`
- `engine/ui/editor_framework/editor_shell.cpp`
- `engine/ui/editor_framework/viewport_panel.h`
- `engine/ui/editor_framework/viewport_panel.cpp`
- `engine/ui/editor_panels/*` only for panel header consumption
- `engine/ui/editor_widgets/*`
- `labs/ui_lab/windows/*viewport*` / `*panel*` windows added in Batch 2
- `tests/unit/editor_framework/test_editor_shell.cpp`
- `tests/unit/editor_framework/test_viewport_panel.cpp`
- `tests/unit/editor_widgets/*`
- `docs/architecture/04-editor/editor-framework.md`
- `docs/architecture/04-editor/editor-widgets.md`

### Acceptance

- Editor workspace chrome is drawn through DGUI/certified widgets for shell surfaces.
- Product shell still uses the existing menu/command/layout/panel owners.
- No `editor-app` or `editor_framework` code hardcodes local RGB colors, hover/pressed/selected
  styling, or fake icon fallbacks for shell chrome.
- Shell migration does not introduce a dependency on `labs/**`.

### Validation

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_editor_shell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_editor_widgets
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_editor_shell|duct_test_editor_widgets|duct_test_viewport_panel"
python tools\check_include_boundaries.py
git diff --check
```

Manual gate:

- Launch `duct_editor --project <valid .ductproj>`.
- Confirm menu, toolbar, dockspace, panel headers, viewport overlay, and status bar render with the
  certified visual language.
- Trigger an invalid/missing widget dependency in a controlled test path and confirm it is reported,
  not hidden.

### Stop Conditions

- Stop if shell migration requires a product behavior decision unrelated to chrome migration.
- Stop if a panel needs new domain state to draw a header; make that state explicit in framework or
  panel contracts first.

## Batch 5: Project Launcher DGUI Vertical Slice

### Goal

Reintroduce the first real DGUI product workflow: Project Launcher. This proves the full UI workflow
can handle product state, errors, project IO, and transition into the existing workspace path.

### Product Decisions Required Before Implementation

These are not safe for an agent to silently choose:

1. No-argument `duct_editor` behavior:
   - Option A: open Project Launcher.
   - Option B: keep explicit CLI error until launcher is complete.
2. Invalid `--project <path>` behavior:
   - Option A: open Project Launcher with the load error visible.
   - Option B: keep explicit CLI error and do not show UI.
3. File/folder selection:
   - Option A: first slice uses validated text path fields and recent-project rows only.
   - Option B: split a native file dialog foundation before enabling browse buttons.

The recommended product direction after Batch 4 is: no-argument opens Launcher; invalid `--project`
opens Launcher with a blocking error banner/modal; first slice may use text path fields only if the
UI clearly labels them and browse buttons are not faked. Native file picker should be a separate
foundation if required.

### Required State Machine

```text
Startup
  -> Resolve engine resource root
  -> Initialize launcher ImGui/backend/ui-runtime path
  -> Load ProjectIndex
     -> ReadyEmpty
     -> ReadyList
     -> IndexError
  -> User action
     -> CreateProjectForm
     -> OpenProjectPathForm
     -> MarkMissing / RemoveRecent / Favorite
     -> LaunchExistingProject
  -> Validate project manifest
     -> WorkspaceLaunch
     -> LauncherError
```

Invalid states must not survive:

- no workspace launch without a validated `config::Project`;
- no index write with null `ProjectId`;
- no recent row identity based on path hash;
- no transition from launcher to workspace through a half-initialized `EditorHost`;
- no hidden fallback from corrupt index to empty index. Corrupt index must be visible.

### Architecture Direction

- Add a product launcher surface under `editor-app/app` or a new editor product UI module only after
  verifying dependencies. If the surface needs `duct_application`, it belongs in `editor-app`.
- Link `duct_editor_project` from `duct_editor_app` only when launcher product re-entry is
  implemented and documented.
- Keep project data operations in `duct_editor_project`:
  - `CreateProjectFromTemplate`
  - `LoadProjectIndex`
  - `SaveProjectIndexAtomic`
  - `UpsertProjectIndexEntry`
  - `RemoveProjectIndexEntry`
  - `MarkProjectIndexEntryMissing`
- Keep project manifest validation in core config (`LoadProject`).
- Launcher UI consumes `duct_editor_widgets` project rows, modal/feedback/empty state, search box,
  and buttons. It must not hand-style local ImGui product controls.

### Work

- Add launcher mode to bootstrap only after decisions above are made:
  - extend `EditorBootstrapMode` with `ProjectLauncher` if no-argument/invalid project should show
    UI;
  - preserve `DevEmptyWorkspace` as explicit dev-only path;
  - preserve `Workspace` as validated project path.
- Add launcher render path or host flow that initializes the same product UI runtime path as editor
  workspace:
  - Graphite fonts through `BuildDuctGraphiteFontAssets`;
  - icon atlas through backend/runtimes;
  - Product DGUI texture budget and effect atlases;
  - no BuiltIn resolver fallback.
- Implement launcher UI states:
  - empty recent project list;
  - recent project list from `EditorProjectIndex`;
  - valid/missing/corrupt project row states;
  - create project form backed by `CreateProjectFromTemplate`;
  - open project path form backed by `LoadProject`;
  - error banner/modal for failed load/create/index save;
  - success transition into existing `RunEditor` workspace path.
- Update project index on successful create/open:
  - use stable `ProjectId`;
  - preserve absolute/canonical paths only as location fields per current `EditorProjectIndex`
    contract;
  - save index atomically;
  - report index write failure visibly without pretending launch history updated.
- Add tests:
  - bootstrap mode decisions;
  - invalid project to launcher/error behavior if enabled;
  - project index load corruption visible;
  - create/open updates index;
  - no workspace launch without validated project;
  - launcher widget desc validation and missing icon/theme errors.
- Manual UX gate after tests pass.

### File Targets

- `editor-app/app/editor_bootstrap.h`
- `editor-app/app/editor_bootstrap.cpp`
- `editor-app/app/editor_app.cpp`
- `editor-app/app/CMakeLists.txt`
- `editor-app/app/project_launcher*` new files if kept in editor-app
- `engine/tools/editor_project/*` only if project data APIs need real extensions
- `engine/ui/editor_widgets/duct_project_widgets.*`
- `tests/unit/editor_app/test_editor_bootstrap.cpp`
- `tests/unit/editor_app/*project_launcher*` new tests
- `tests/unit/editor_project/test_project_index.cpp`
- `docs/architecture/05-infrastructure/editor-app.md`
- `docs/architecture/05-infrastructure/editor-project.md` if project data contract changes
- `README.md` if launch usage changes

### Acceptance

- `duct_editor` startup behavior matches the explicit product decision.
- Launcher uses certified widgets/DGUI runtime services and no product-local styling.
- Recent projects are keyed by stable `ProjectId`, not path hash or row index.
- Corrupt/missing project/index cases are visible and test-covered.
- Successful project selection enters the existing workspace path with a validated project.
- Project Launcher can be manually inspected as a real product flow, not a UI Lab fake.

### Validation

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_editor_project
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_editor_bootstrap
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_editor_ui_runtime_assets
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_editor
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_editor_project|duct_test_editor_bootstrap|duct_test_editor_ui_runtime_assets"
python tools\check_include_boundaries.py
git diff --check
```

Manual gate:

- Launch `duct_editor` with no args according to the chosen product decision.
- Launch `duct_editor --project <valid project>` and confirm workspace path still works.
- Launch `duct_editor --project <invalid path>` and confirm chosen error/launcher behavior.
- Create a project through launcher and confirm it can be opened immediately.
- Corrupt the recent project index in a test profile and confirm the launcher reports the error
  visibly.

### Stop Conditions

- Stop if native file dialog becomes required. Do not add platform-specific dialog code directly in
  launcher UI.
- Stop if launcher requires per-project registry isolation beyond current contracts. Plan that
  foundation separately.
- Stop if launch transition would require keeping both launcher and workspace hosts half-alive in
  the same app path without a clear lifecycle owner.

## Cross-Batch Documentation Updates

Update these docs as implementation lands:

- `docs/architecture/CODEBASE_REALITY.md` after each completed batch that changes real capability.
- `docs/architecture/04-editor/dgui.md` when DGUI public primitives or guarantees change.
- `docs/architecture/04-editor/editor-widgets.md` when certified widget APIs change.
- `docs/architecture/04-editor/editor-framework.md` when Shell ownership or service contracts
  change.
- `docs/architecture/05-infrastructure/editor-app.md` when startup/product path changes.
- `docs/architecture/05-infrastructure/editor-project.md` when project data contracts change.
- `docs/plans/editor-ui-lab-roadmap-plan.md` when the active roadmap ordering becomes stale.
- `README.md` when user-visible editor launch behavior changes.

Changing architecture front-matter, dependency lists, status markers, standards declarations, or
architecture-visible CMake targets requires the archmap flow from `AGENTS.md`.

## Commit Slicing

Use one focused commit per completed batch:

```text
feat(ui): harden editor icon authoring pipeline
feat(lab): add UI certification matrices
feat(ui): graduate certified product widgets
feat(editor): migrate shell chrome to certified DGUI widgets
feat(editor): add DGUI project launcher slice
```

Do not mix vendor updates, generated assets, shell migration, and launcher workflow in one commit.
Generated icon atlas/header/provenance changes may be in the same commit as their manifest/source
change if the generator command is included in the review notes.

## Final Definition of Done

The UI workflow foundation is ready for broad UI production only when:

- source UI assets are governed by manifest/generator/provenance, not runtime blob editing;
- UI Lab has state matrices for the surfaces artists/engineers will actually certify;
- product widgets graduate into `engine/ui/editor_widgets` with tests and explicit error behavior;
- the real editor shell consumes certified widgets for product chrome;
- Project Launcher exists as a real DGUI workflow or has an explicit product decision blocking it;
- include boundaries pass;
- targeted tests for DGUI, editor widgets, editor framework shell, editor project, and editor app
  pass;
- manual UI Lab/editor gates are recorded in the implementing PR notes.
