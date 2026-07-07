# Duct Engine UI Industrial Refactor Plan

Status: active execution plan  
Scope: UI Lab / Project Manager UI (renamed from Project Launcher in Phase 1.5) / Editor Shell Lab Harness / Native Chrome Lab / duplicate UI cleanup  
Primary goal: 将 UI Lab 从“综合展示窗口集合”重构为工业化 UI 验证体系；产品 UI 由 shared product surface 承载，Lab 只提供 fixture、mock services、action recorder 和认证矩阵。

## 0. Current Repo Facts

当前 `ui_lab` 是独立 executable，通过 `ApplicationDesc.renderPathFactory` 启动 `UiLabRenderPath`，入口设计已经接入真实 Application/RenderPath 生命周期。fileciteturn5file0

当前 `UiLabRenderPath::Tick()` 集中绘制 Control window、Project Launcher Page、Editor Workspace Page、Window Chrome Page、DGUI/Foundation/Gallery/Diagnostics 等所有 UI Lab 内容。fileciteturn7file0

当前 `UiLabAppState` 用 `UiLabWindowVisibility` 控制多个 page 和 gallery 的显示状态，说明 Lab 已有矩阵窗口与 workspace page 混合调度结构。fileciteturn9file0

当前 `labs/ui_lab/workspace/ui_lab_workspace_surfaces.cpp` 已经有一套 Project Launcher mock UI，包括 project rows、search、action column、modal 和 action recorder。fileciteturn18file0

当前 `editor-app/app/launcher/project_launcher_render_path.cpp` 也有一套真实 Project Launcher UI，包括 real controller、native dialog、recent index、action column、modal、custom chrome、application quit flow。fileciteturn29file0

当前 `EditorShell` 已经是生产级 shell/dockspace 路径，拥有 caption/menu、toolbar、status bar、dockspace 和 panel registry 绘制流程。fileciteturn25file0

当前 `EditorServices` 已经是 borrowed-services bag，适合被 Lab 用 mock services 驱动真实 `EditorShell`。fileciteturn28file0

当前 `editor_widgets` 已经明确承担无状态可复用 UI 控件职责，产品 workflow、project IO、命令执行和消息生命周期由调用方拥有。fileciteturn37file0

## 1. Hard Architecture Rules

1. 产品代码保持零 `labs/**` include。
2. `labs/**` 只能向下依赖 `engine/**`。shared editor surfaces（如 Project Manager
   surface）放在 `engine/ui/editor_surfaces/**`，labs 和 editor-app 都从这里 include，不
   跨越 labs→editor-app 边界。`editor-app/app/ui/**` 只放产品专属 adapter 胶水。
3. UI 控件只放在 `engine/ui/editor_widgets/**`。
4. Project Manager 页面绘制只保留一套 shared product surface。
5. Project Manager 真实业务只保留在 controller / product adapter。
6. UI Lab 只拥有 fixture、mock services、action recorder、certification matrix、diagnostics。
7. `UiLabRenderPath` 只保留 runtime host + router 职责。
8. `ProjectManagerRenderPath` 只保留 Application/RenderPath adapter、controller wiring、native dialog、chrome submit、frame graph。
9. `EditorShell` Lab 验证必须调用真实 `EditorShell::Draw()`。
10. Window Chrome 的视觉矩阵和真实 native chrome harness 分离。
11. 每个阶段完成后必须删除对应旧实现、更新 CMake、更新 docs、跑测试。
12. 每个阶段必须通过验收门槛后进入下一阶段。

> 命名说明：仓库当前代码仍使用 `ProjectLauncher*` / `launcher` 命名。Phase 1.5 会先把这个域整体改名为
> `ProjectManager*` / `manager`，Phase 2 及之后的所有文本、代码示例、文件路径均采用改名后的
> `ProjectManager` 命名，按此顺序执行不会与 Phase 1.5 冲突。

## 2. Target Directory Shape

完成后目标结构如下：

```text id="yx140k"
engine/ui/
  dgui/
  ui_runtime/
  editor_widgets/
  editor_surfaces/            # shared stateless editor screen drawing (~L8, sibling of editor_widgets)
    project_manager_surface.h
    project_manager_surface.cpp
    project_manager_surface_model.h
    project_manager_surface_model.cpp

editor-app/app/
  render/
    editor_product_ui_backend.h
    editor_product_ui_backend.cpp

  ui/                        # product-only UI glue (adapter helpers); shared surfaces live in engine/ui/editor_surfaces/

  manager/
    project_manager_controller.h
    project_manager_controller.cpp
    project_manager_render_path.h
    project_manager_render_path.cpp

  workbench/
    editor_workbench.h
    editor_workbench.cpp
    document/
      editor_pending_close_surface.h
      editor_pending_close_surface.cpp
    chrome/
      editor_chrome_controller.h
      editor_chrome_controller.cpp

labs/
  ui_lab/
    runtime/
      ui_lab_runtime_host.h
      ui_lab_runtime_host.cpp
      ui_lab_router.h
      ui_lab_router.cpp

    galleries/
      button_gallery_window.*
      icon_gallery_window.*
      toolbar_gallery_window.*
      panel_shell_matrix_window.*
      viewport_chrome_matrix_window.*
      dialog_feedback_matrix_window.*
      dgui_foundation_window.*
      dgui_quality_matrix_window.*
      theme_gallery_window.*
      diagnostics_window.*

    surfaces/
      project_manager_fixture.h
      project_manager_fixture.cpp
      editor_shell_lab_host.h
      editor_shell_lab_host.cpp
      chrome_visual_matrix.h
      chrome_visual_matrix.cpp

    main.cpp
    ui_lab_render_path.h
    ui_lab_render_path.cpp

  native_chrome_lab/
    main.cpp
    native_chrome_lab_render_path.h
    native_chrome_lab_render_path.cpp
```

> `editor_product_ui_backend.*` stays at its current location `editor-app/app/render/`; no phase in
> this plan moves it. `dirty_close_surface` has been removed from this shape — the repo already has
> an equivalent dirty-close confirmation surface at
> `editor-app/app/workbench/document/editor_pending_close_surface.h/.cpp`, wired into
> `EditorWorkbench` and unrelated to the Project Manager domain. It is out of scope for this plan and
> listed above only for completeness.

## 3. Phase 1 — Architecture Lock And Duplicate Inventory

### Goal

冻结重构边界，先建立可审计的任务地图，避免 agent 半路创建第三套 UI。

### Tasks

1. 新增文档：

```text id="os03pa"
docs/plans/ui-industrial-refactor-plan.md
```

2. 在文档中记录以下 ownership map：

```text id="msfue7"
ProjectLauncherSurface
  owner: editor-app/app/ui/
  consumed by: ProjectLauncherRenderPath + ui_lab fixture harness

ProjectLauncherController
  owner: editor-app/app/launcher/
  consumed by: ProjectLauncherRenderPath only

EditorShell
  owner: engine/ui/editor_framework/
  consumed by: EditorWorkbench + ui_lab EditorShellLabHost

UiLab fixtures
  owner: labs/ui_lab/
  consumed by: ui_lab only

NativeChromeLab
  owner: labs/native_chrome_lab/
  consumed by: manual/platform validation only
```

3. 搜索并记录所有 Project Launcher 绘制代码：

```text id="zjkdcm"
editor-app/app/launcher/project_launcher_render_path.cpp
labs/ui_lab/workspace/ui_lab_workspace_surfaces.cpp
```

4. 搜索并记录所有 fake chrome 绘制代码：

```text id="3z7f7h"
labs/ui_lab/workspace/ui_lab_workspace_surfaces.cpp
labs/ui_lab/windows/viewport_chrome_matrix_window.*
engine/ui/editor_widgets/duct_shell_chrome.*
engine/ui/editor_framework/editor_chrome_controller.*
```

5. 搜索并记录所有 UI backend 初始化代码：

```text id="mjdo7l"
editor-app/app/render/editor_product_ui_backend.*
editor-app/app/launcher/project_launcher_render_path.cpp
labs/ui_lab/ui_lab_render_path.cpp
```

6. 在计划文档中创建 “Deletion Ledger”：

```text id="z4hc9f"
Delete after Phase 2:
  - duplicated launcher rendering helpers in ProjectLauncherRenderPath

Delete after Phase 3:
  - duplicated launcher mock drawing in ui_lab workspace surfaces

Delete after Phase 4:
  - fake Editor Workspace Page drawing that bypasses EditorShell

Delete after Phase 5:
  - fake chrome workflow page used as native validation substitute

Delete after Phase 6:
  - monolithic UiLabRenderPath direct gallery/page dispatch
```

### Acceptance Gate

1. `docs/plans/ui-industrial-refactor-plan.md` 存在。
2. 文档包含 ownership map、duplicate map、deletion ledger。
3. 代码尚未重构。
4. Baseline build/test 状态已记录在文档尾部。

## 3.5 Phase 1.5 — Rename Project Launcher To Project Manager

### Goal

将当前 Project Launcher 产品域统一改名为 Project Manager。代码标识、文件名、CMake target/source list、文档引用、UI 显示文案中的 launcher 命名统一迁移到 manager 命名。迁移范围只覆盖现有 Project Launcher 域。

### Rename Scope

Rename these concepts:

```text id="pa2rpd"
Project Launcher -> Project Manager
ProjectLauncher -> ProjectManager
project_launcher -> project_manager
launcher -> manager
Launcher -> Manager
```

Apply to these areas:

```text id="goht72"
editor-app/app/launcher/
labs/ui_lab/workspace launcher page names
labs/ui_lab project launcher fixture names
ProjectLauncherRenderPath
ProjectLauncherController
ProjectLauncherResult
ProjectLauncherDesc
ProjectLauncherRow*
ProjectLauncherSurface*
ProjectLauncherAction*
ProjectLauncherDialog*
ProjectLauncherBanner*
ProjectLauncherIndex*
ProjectLauncherScanResult
ProjectLauncherRenderPathDesc
Project Launcher UI labels
Project Launcher docs references
CMake source entries
test file names and test symbols
```

Target naming examples:

```text id="x2rm2b"
editor-app/app/launcher/                       -> editor-app/app/manager/
project_launcher_render_path.cpp               -> project_manager_render_path.cpp
project_launcher_render_path.h                 -> project_manager_render_path.h
project_launcher_controller.cpp                -> project_manager_controller.cpp
project_launcher_controller.h                  -> project_manager_controller.h
project_launcher_surface.cpp                   -> project_manager_surface.cpp
project_launcher_surface.h                     -> project_manager_surface.h
project_launcher_surface_model.h               -> project_manager_surface_model.h

ProjectLauncherRenderPath                      -> ProjectManagerRenderPath
ProjectLauncherController                      -> ProjectManagerController
ProjectLauncherResult                          -> ProjectManagerResult
ProjectLauncherSurfaceViewModel                -> ProjectManagerSurfaceViewModel
DrawProjectLauncherSurface                     -> DrawProjectManagerSurface

DrawUiLabProjectLauncherPage                   -> DrawUiLabProjectManagerPage
BuildProjectLauncherLabViewModel               -> BuildProjectManagerLabViewModel
ApplyProjectLauncherLabAction                  -> ApplyProjectManagerLabAction
DrawProjectLauncherFixtureSurface              -> DrawProjectManagerFixtureSurface
```

### Required Tasks

1. Rename files and directories for the product domain:

```text id="r1eyzs"
editor-app/app/launcher/
  -> editor-app/app/manager/
```

2. Rename Project Launcher product source/header files to Project Manager equivalents.

3. Rename all C++ types in this domain from `ProjectLauncher*` to `ProjectManager*`.

4. Rename all snake_case symbols in this domain from `project_launcher_*` to `project_manager_*`.

5. Rename local variables named `launcher` to `manager` when they refer to the Project Launcher domain.

6. Rename UI text:

```text id="llgecb"
"Project Launcher" -> "Project Manager"
"Duct Project Launcher" -> "Duct Project Manager"
"Project Launcher Page" -> "Project Manager Page"
```

7. Rename Lab page visibility fields:

```cpp id="c9z7do"
projectLauncherPage -> projectManagerPage
```

8. Rename fixture and action recorder labels:

```text id="qzw6sd"
"launcher" -> "manager"
"Project Launcher mock action" -> "Project Manager mock action"
```

9. Update CMake source lists and source groups.

10. Update test file names and test symbols.

11. Update docs references in the active refactor plan and architecture docs.

12. Keep executable and application-level startup behavior unchanged.

13. Keep product semantics unchanged:
    - recent project list
    - create project
    - import project
    - scan folder
    - open project path
    - native browse
    - reset index
    - custom chrome
    - selected project result flow

### Cleanup Required In This Phase

After renaming, remove all stale identifiers in the renamed domain:

```text id="bzb73x"
ProjectLauncher
project_launcher
Project Launcher
launcherSurface
launcherFixture
launcherPage
launcherAction
launcherDialog
launcherBanner
launcherRows
```

Allowed residual use of “launch” / “launcher” only when it refers to general application startup, executable launch, process launch, or non-Project-Manager concepts.

### Required Search Checks

Run searches:

```text id="8e5mi5"
grep -R "ProjectLauncher" editor-app labs tests docs
grep -R "project_launcher" editor-app labs tests docs
grep -R "Project Launcher" editor-app labs tests docs
grep -R "launcherSurface" editor-app labs tests
grep -R "launcherFixture" editor-app labs tests
grep -R "launcherPage" editor-app labs tests
```

Expected result:

```text id="1a42rx"
No stale Project Launcher domain identifiers remain.
Only general launch/startup terminology remains where semantically unrelated to Project Manager.
```

### Acceptance Gate

1. Product domain is named Project Manager everywhere.
2. `editor-app/app/manager/` exists.
3. `editor-app/app/launcher/` has been removed or fully emptied from the build.
4. Product code builds with `ProjectManager*` types.
5. UI Lab page is named Project Manager Page.
6. Shared surface files use `project_manager_surface*`.
7. Fixture files use `project_manager_fixture*`.
8. Tests and docs use Project Manager naming.
9. Search checks pass.
10. Product behavior remains unchanged.
11. Build passes.

## 3.6 Phase 1.6 — Migrate The Icon Pipeline To SVG Source, Deprecate PNG Source

### Decision

The repo's existing icon pipeline is raster-PNG-sourced end to end. This phase replaces the source
format with SVG and deprecates the PNG source pipeline. There is still exactly **one** pipeline after
this phase — SVG in, same generated atlas/header contract out. This is not a second pipeline running
alongside the first; it is a source-format migration of the one pipeline that exists today.

### Current Repo Facts (Icon Pipeline, Pre-Migration)

```text id="icfact1"
Source manifest:  resources/source/ui/icons/editor_icons.manifest.json
Source assets:    resources/source/ui/icons/{brand,asset}/*.png  (raster PNG — being replaced)
Generator:        tools/ui_icon_atlas/build_editor_icon_atlas.py  (rewritten by this phase)
Generator tests:  tools/tests/test_ui_icon_atlas.py
Generated atlas:  resources/engine/ui/icons/duct_editor_icons.png  (output shape unchanged)
Generated header: engine/ui/imgui_theme/generated/editor_icon_roles.generated.h
                     (enum class EditorIconRole — unchanged)
Generated header: engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h
Provenance:       resources/engine/ui/icons/duct_editor_icons.provenance.md
Existing roles:   DuctLogo, NewFile, OpenFolder, History, SearchFolder, ImportFolder, Tiles,
                   AssetCubes, DocumentList, Settings, Pin, DuplicateFile
```

All 12 existing roles are already consumed by `editor_widgets` (`duct_button.h`, `duct_panel_shell.h`,
`duct_toolbar.h`, `duct_widget_action.h`, `dgui_widgets.h`) and by `ui_lab` gallery windows. This
phase must not rename, remove, or renumber `EditorIconRole` entries. The enum, the generated atlas
PNG, and the runtime registry contract stay byte-shape-compatible — only what feeds the generator
changes.

### Goal

用 SVG 作为图标的唯一来源真相，替换现有基于 PNG 的图标来源管线；同时新增分类目录（project_manager /
editor / panels / filetypes）和对应 manifest 条目，让后续 Project Manager、Editor Shell、Panel、
Toolbar、Filetype 等 UI 都通过稳定 `EditorIconRole` 消费图标。不手写 atlas 坐标，不在产品代码中临时
加载散图，不保留两套并行的图标来源格式。

### Architecture Rule (source format changes, output contract does not)

```text id="bsxjla"
Source SVGs (resources/source/ui/icons/<class>/<role>_<size>.svg)
  -> editor_icons.manifest.json  (source paths point at .svg files)
  -> tools/ui_icon_atlas/build_editor_icon_atlas.py
       [NEW] rasterize each SVG to an in-memory RGBA raster at its declared nominal size
       [UNCHANGED] pack rasters into atlas, hash, emit provenance and headers
  -> duct_editor_icons.png + provenance.md
  -> editor_icon_roles.generated.h + editor_icon_manifest.generated.h
  -> UiRuntime icon registry
  -> editor_widgets / product surfaces
```

Downstream of the generator, nothing changes: the atlas is still one flat PNG, the runtime still
loads it the same way, and product code still consumes `EditorIconRole` and the generated manifest
only. The blast radius of this migration is the generator's source-reading step and the source tree
under `resources/source/ui/icons/`; it does not touch `ui_icon_registry.cpp`, `imgui_theme`, or any
product/editor_widgets code.

### New Build-Time Dependency — Needs Separate Sign-Off

Rasterizing SVG to RGBA requires an SVG rasterizer. The repo currently has none (the existing
generator is stdlib-only: `argparse`, `hashlib`, `json`, `re`, `struct`, `zlib`, `binascii`, plus a
hand-rolled PNG reader). This phase introduces the repo's first SVG rasterization dependency. This
is called out separately because it is a new supply-chain surface, not because the direction is in
question — the direction (SVG source, PNG source deprecated) is decided.

Recommended default, to be confirmed before implementation starts:

```text id="svgdep1"
Tool:      resvg (static CLI binary), MPL-2.0
Reason:    deterministic, no system Cairo/Pango dependency, handles both vector shapes and
           embedded raster <image> elements (needed for the interim PNG-in-SVG bridge below)
Placement: vendored binary under tools/ui_icon_atlas/vendor/resvg/, pinned by exact version and
           SHA-256 checksum recorded next to it; invoked as a subprocess from
           build_editor_icon_atlas.py, no network fetch at build time
Fallback:  if resvg cannot be vendored this way, the next candidate is a pinned `cairosvg` pip
           dependency; pick one before writing code, do not support both
```

Do not add a Python `pip` SVG library and a vendored binary at the same time. Pick exactly one
rasterizer and record the choice in the README alongside the naming rules.

### Migration Path For The 12 Existing Roles

Redrawing 12 raster icons as true hand-authored vector art is a manual art task, not something this
plan (or an agent executing it) can automate — vectorization quality requires a human artist's
judgment. To avoid blocking this phase's pipeline cutover on new artwork, the migration uses a
two-step path per role:

```text id="mig12a"
Step 1 (this phase, mechanical, agent-executable):
  Wrap each existing PNG in a trivial passthrough SVG:
    <svg width="<size>" height="<size>" viewBox="0 0 <size> <size>">
      <image width="<size>" height="<size>" href="<role>_<size>.png"/>
    </svg>
  This makes the SOURCE FORMAT uniformly .svg for all 12 roles today, satisfying the pipeline
  cutover, without requiring new art before this phase can close.

Step 2 (follow-up, human art task, out of scope for this plan):
  Replace individual passthrough SVGs with true hand-authored vector paths as redrawn art becomes
  available, one role at a time. No pipeline or generator change is needed when this happens — a
  passthrough SVG and a hand-drawn SVG are both just "an .svg source file" to the generator.
```

The 12 roles needing a Step 1 passthrough SVG: `DuctLogo, NewFile, OpenFolder, History,
SearchFolder, ImportFolder, Tiles, AssetCubes, DocumentList, Settings, Pin, DuplicateFile`.

Once a role has a passthrough (or real) SVG, delete its old `.png` source file — do not keep both a
`.png` and a `.svg` source for the same role past this phase.

### Target Directory Shape

```text id="z7mz44"
resources/
  source/
    ui/
      icons/
        editor_icons.manifest.json     (existing file, source paths rewritten to .svg)
        brand/                          (existing class, PNGs replaced with SVGs)
        asset/                          (existing class, PNGs replaced with SVGs)
        toolbar/                        (existing class, currently unused — populate here)
        status/                        (existing class, currently unused — populate here)
        project_manager/                (new class)
        editor/                         (new class)
        panels/                         (new class)
        filetypes/                      (new class)

  engine/
    ui/
      icons/
        duct_editor_icons.png           (existing generated output, regenerated)
        duct_editor_icons.provenance.md (existing generated output, regenerated)

engine/
  ui/
    imgui_theme/
      generated/
        editor_icon_roles.generated.h   (existing, regenerated with new roles appended)
    ui_runtime/
      generated/
        editor_icon_manifest.generated.h (existing, regenerated with new entries appended)
```

No parallel `assets/` tree is introduced. `resources/source/ui/icons/` remains the one source tree;
only the file extension inside it changes from `.png` to `.svg`.

### New Icon Classes

Add these classes to `ALLOWED_ICON_CLASSES` / `ALLOWED_SIZES_BY_CLASS` in
`build_editor_icon_atlas.py`, alongside the existing `toolbar`, `status`, `asset`, `brand`,
`illustration` (all now SVG-sourced):

```text id="o8fr83"
project_manager  (nominal size 32x32 or 64x64, alpha required)
  project manager actions: new_project, open_project, import_project, scan_folder, recent_project, pin, unpin

editor  (nominal size 32x32 or 64x64, alpha required)
  editor tools and commands: select, translate, rotate, scale, play, pause, save, save_as, undo, redo

panels  (nominal size 32x32 or 64x64, alpha required)
  panel identity: hierarchy, inspector, viewport, console, content_browser, diagnostics, asset_browser

filetypes  (nominal size 128x128, matches existing `asset` sizing)
  asset type identity: scene, material, texture, mesh, script, prefab, shader
```

`toolbar` and `status` classes already exist in the tool and README but currently have zero source
files under them — this phase is also the first to populate them, if toolbar/editor icons are placed
there instead of under the new `editor` class. Pick one; do not create both `toolbar/` and `editor/`
for overlapping content.

### Naming Rules (updated for SVG)

1. File names use lowercase snake_case: `<role>_<size>.svg`, where `<size>` is the nominal
   rasterization size (same meaning as the old PNG pixel size, now validated against the SVG's
   `viewBox`/`width`/`height` instead of a PNG `IHDR` chunk).
2. File names describe semantic role, not visual implementation (`new_project_32.svg`, not
   `plus_folder_32.svg`).
3. One semantic icon role maps to one canonical source SVG.
4. Manifest roles remain stable PascalCase (existing `ROLE_RE` pattern in the generator, unchanged).
5. The generator rejects source paths that escape their declared class directory and filenames that
   don't match the class's declared nominal size — same enforcement as before, re-pointed at `.svg`.
6. `.png` source files under `resources/source/ui/icons/` are no longer valid input once a role has
   migrated; the generator should reject a manifest entry whose `source` still ends in `.png`.

Example manifest additions:

```json id="j0ermp"
{ "role": "ProjectManagerNewProject", "displayName": "New Project", "class": "project_manager", "source": "project_manager/new_project_32.svg" },
{ "role": "EditorTranslate", "displayName": "Translate", "class": "editor", "source": "editor/translate_32.svg" },
{ "role": "PanelInspector", "displayName": "Inspector", "class": "panels", "source": "panels/inspector_32.svg" },
{ "role": "FiletypeMaterial", "displayName": "Material", "class": "filetypes", "source": "filetypes/material_128.svg" }
```

### Source Asset Rules (updated for SVG)

1. `project_manager` / `editor` / `panels` icons: nominal `32x32` or `64x64`, rasterize with alpha,
   transparent outside the artwork — same rule as existing `toolbar`/`status` classes.
2. `filetypes` icons: nominal `128x128`, transparent outside the artwork — same rule as existing
   `asset` class.
3. Rasterized output stays sRGB, straight alpha, no baked hover/selected/disabled states — the SVG
   source must not bake those states in either.
4. New source icons are authored as SVG. A Step-1 passthrough SVG (see migration path above) that
   wraps a raster `<image>` is acceptable as an interim source; a bare `.png` file is not a valid
   source once this phase lands.
5. SVG sources must use only static shapes/paths/gradients/embedded raster `<image>` — no `<script>`,
   no external `href` references outside the source tree, no animation. The generator should reject
   SVGs containing `<script>` or remote references before rasterizing them.

### Atlas And Provenance Rules (output contract unchanged)

1. Atlas generation remains deterministic; determinism now also depends on the pinned rasterizer
   version (see dependency section above) producing identical raster output for identical SVG input
   — pin that version for the same reason PNG bytes were hashed before.
2. Provenance records source SVG SHA-256 (replacing source PNG SHA-256) and atlas SHA-256
   (`duct_editor_icons.provenance.md`).
3. Handwritten atlas rects remain forbidden except pre-existing bootstrap/legacy `sourceRect`
   entries, per current README rules.
4. Product code must not depend on source file paths or format — only on `EditorIconRole`.
5. Runtime icon lookup already fails explicitly when a role is out of range
   (`ui_icon_registry.cpp` `IsRoleInRange`); keep this behavior for new roles.

### Build Tool Changes

Rewrite the source-reading step of `tools/ui_icon_atlas/build_editor_icon_atlas.py` (keep the
packer, hasher, manifest parsing, and codegen — they are already format-agnostic once they receive
raw RGBA):

1. Replace the PNG source decoder with: read `.svg` file -> invoke the pinned rasterizer at the
   manifest-declared nominal size -> RGBA buffer -> feed into the existing packer, unchanged.
2. Add `project_manager`, `editor`, `panels`, `filetypes` to `ALLOWED_ICON_CLASSES`.
3. Add corresponding entries to `ALLOWED_SIZES_BY_CLASS`.
4. Reject manifest `source` entries ending in `.png`.
5. Reject SVG input containing `<script>` or non-local references (see Source Asset Rules above).
6. Extend `tools/tests/test_ui_icon_atlas.py` with cases covering: SVG rasterization for at least
   one vector-path fixture and one passthrough-`<image>` fixture, the new classes' size validation,
   and the `.png`-source rejection.

### CMake Integration

No new CMake target is required. `duct_ui_runtime` and `duct_imgui_theme` already declare the
generated headers as build outputs (see `engine/ui/ui_runtime/CMakeLists.txt` and
`engine/ui/imgui_theme/CMakeLists.txt`). If those targets do not currently invoke the generator as a
build step (verify during implementation — today generation appears to be a manual/CI step, not a
`add_custom_command` build step), add one `add_custom_command` in `engine/ui/imgui_theme/CMakeLists.txt`
that runs `python tools/ui_icon_atlas/build_editor_icon_atlas.py --check` (or without `--check` to
regenerate) before compiling `imgui_theme_tokens.h` consumers. Do not add a second Python
interpreter discovery — `find_package(Python3 ...)` already exists in `tests/CMakeLists.txt` and
`shaders/CMakeLists.txt`; reuse the same pattern. If the vendored rasterizer binary needs a platform-
specific path, resolve it in the Python script (by `platform.system()`), not in CMake.

### Runtime Integration

Update or verify:

```text id="f3wcs9"
engine/ui/imgui_theme/generated/editor_icon_roles.generated.h
engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h
engine/ui/ui_runtime/ui_icon_registry.h / .cpp
```

Runtime requirements:

1. `EditorIconRole` gains new entries appended after the existing 12 — do not renumber existing
   entries, since `IsRoleInRange` and manifest indexing depend on stable ordering.
2. No runtime code changes are expected — the runtime never knew about PNG vs SVG; it only ever
   consumed the generated atlas PNG and headers. If a runtime change turns out to be necessary,
   treat that as a signal the migration leaked past the generator and re-check scope.
3. `editor_widgets` consume only `EditorIconRole`.
4. Project Manager surface (`project_manager_surface.cpp`, from Phase 2) uses roles only, once it
   exists — Phase 1.6 runs before Phase 2, so this is a forward-looking constraint, not an
   immediate task.

### UI Lab Requirements

Update Icon Gallery (`labs/ui_lab/windows/icon_gallery_window.*`) to group icons by class:

```text id="g81l9h"
Brand
Asset
Toolbar
Status
Project Manager
Editor
Panels
Filetypes
```

Icon Gallery must display:

1. role name
2. source class
3. nominal size
4. runtime tint preview
5. missing-role diagnostics
6. light/dark theme preview
7. whether the source is a Step-1 passthrough or a true hand-authored SVG (helps track redraw
   progress for the 12 migrated roles)

### Cleanup Required In This Phase

1. Delete `.png` source files under `resources/source/ui/icons/` once their role's `.svg` source
   lands — do not leave both formats checked in for the same role.
2. Remove duplicate icon assets with different names but same semantic role.
3. Remove any ad-hoc icon loading in product code that bypasses `EditorIconRole` (search below).
4. Update `resources/source/ui/icons/README.md` to describe the SVG pipeline (naming, size/alpha
   rules, the passthrough bridge, the pinned rasterizer) and remove the PNG-only wording.

### Required Search Checks

Run:

```text id="gjjw82"
grep -R "\.png" resources/source/ui/icons/editor_icons.manifest.json
find resources/source/ui/icons -name "*.png"
grep -R "duct_editor_icons" .
grep -R "EditorIconRole::" engine/ui editor-app labs
grep -R "ui_icon_atlas" . --include=CMakeLists.txt
```

Expected result:

```text id="z61jzy"
No manifest entry's source ends in .png.
No .png files remain under resources/source/ui/icons/ (all replaced by .svg, at least via Step-1
  passthrough for the original 12 roles).
Only one generated atlas path exists (duct_editor_icons.png) — this is a generated OUTPUT, not a
  source, and is expected to remain a PNG.
Icon roles are consumed through generated manifest, including the 12 migrated roles.
```

### Acceptance Gate

1. Icon pipeline source format is SVG only; no `.png` source files remain under
   `resources/source/ui/icons/`.
2. All 12 pre-existing roles have a Step-1 (or better) SVG source and are unchanged/unrenumbered in
   `EditorIconRole`.
3. New icon classes (`project_manager`, `editor`, `panels`, `filetypes`) are registered in
   `build_editor_icon_atlas.py`.
4. The pinned SVG rasterizer dependency is vendored/pinned with a recorded version and checksum, and
   its choice is recorded in `resources/source/ui/icons/README.md`.
5. Atlas generation remains deterministic with the new source format.
6. Generated manifest builds; generated atlas PNG output shape is unchanged.
7. UI runtime loads generated atlas — no runtime code changes required.
8. Product widgets consume `EditorIconRole` only.
9. UI Lab Icon Gallery groups icons by class, including the new ones, and flags passthrough-vs-real
   SVG sources.
10. Missing icons produce explicit diagnostics (existing `IsRoleInRange` behavior, unchanged).
11. Exactly one icon pipeline exists (no second/parallel pipeline), no `assets/**` tree introduced.
12. Build passes.

## 4. Phase 2 — Extract Shared ProjectManagerSurface

### Goal

把 Project Manager 页面绘制从 `ProjectManagerRenderPath` 抽成一套 shared product surface。产品路径和 Lab 路径后续共用它。

### New Files

新增：

```text id="mq9mja"
engine/ui/editor_surfaces/project_manager_surface_model.h
engine/ui/editor_surfaces/project_manager_surface_model.cpp
engine/ui/editor_surfaces/project_manager_surface.h
engine/ui/editor_surfaces/project_manager_surface.cpp
```

> Surface 归属说明：shared surface 放在 `engine/ui/editor_surfaces/`（~L8，与
> `editor_widgets` 平级），而不是 `editor-app/app/ui/`。这样 labs 可以向下依赖
> `engine/` 调用同一套 surface，不跨越 labs→editor-app 边界（见 §1 rule 2）。
> `editor-app/app/ui/` 只保留产品专属 adapter 胶水。

### Required Public Model

实现以下数据模型，字段名称可微调，但语义必须保留：

```cpp id="00o1ol"
namespace duct::editor::ui {

enum class ProjectManagerRowState {
    Valid,
    Missing,
    Corrupt,
};

struct ProjectManagerRowView {
    std::string_view stableId;
    std::string_view displayName;
    std::string_view path;
    std::string_view lastOpenedText;
    ProjectManagerRowState state = ProjectManagerRowState::Valid;
    bool favorite = false;
    bool selected = false;
};

enum class ProjectManagerBannerKind {
    Info,
    Warning,
    Error,
};

struct ProjectManagerBannerView {
    ProjectManagerBannerKind kind = ProjectManagerBannerKind::Info;
    std::string_view message;
};

enum class ProjectManagerDialogKind {
    None,
    NewProject,
    ImportProject,
    ScanFolder,
    OpenProjectPath,
};

struct ProjectManagerDialogView {
    ProjectManagerDialogKind kind = ProjectManagerDialogKind::None;
    std::string_view projectName;
    std::string_view parentFolder;
    std::string_view importProjectPath;
    std::string_view scanFolderPath;
    std::string_view openProjectPath;
};

struct ProjectManagerSurfaceViewModel {
    std::string_view title = "Project Manager";
    std::string_view subtitle = "Open a recent project or enter a project path.";
    std::string_view searchText;
    std::span<const ProjectManagerRowView> rows;
    std::span<const ProjectManagerBannerView> banners;
    ProjectManagerDialogView dialog;
    bool indexRepairAvailable = false;
};

enum class ProjectManagerActionKind {
    None,
    SearchChanged,
    SelectRecent,
    OpenRecent,
    ToggleFavorite,
    NewProjectRequested,
    ImportProjectRequested,
    ScanFolderRequested,
    OpenPathRequested,
    BrowseCreateParent,
    BrowseImportProject,
    BrowseScanFolder,
    BrowseOpenProject,
    CreateProjectConfirmed,
    ImportProjectConfirmed,
    ScanFolderConfirmed,
    OpenPathConfirmed,
    EditSelected,
    RevealSelected,
    RefreshSelected,
    RemoveSelected,
    ResetIndex,
    CloseDialog,
};

struct ProjectManagerAction {
    ProjectManagerActionKind kind = ProjectManagerActionKind::None;
    std::string stableId;
    std::string text;
};

struct ProjectManagerSurfaceResult {
    std::vector<ProjectManagerAction> actions;
};

} // namespace duct::editor::ui
```

### Required Draw API

```cpp id="ldcywm"
namespace duct::editor::ui {

[[nodiscard]] auto DrawProjectManagerSurface(
    const ui_runtime::UiDrawContext& ui,
    ProjectManagerSurfaceViewModel& model) -> Result<ProjectManagerSurfaceResult>;

} // namespace duct::editor::ui
```

### Implementation Rules

1. Surface may include:
   - `engine/ui/editor_widgets/duct_button.h`
   - `engine/ui/editor_widgets/duct_feedback.h`
   - `engine/ui/editor_widgets/duct_panel_shell.h`
   - `engine/ui/editor_widgets/duct_project_widgets.h`
   - `engine/ui/dgui/dgui_widgets.h`
   - `engine/ui/ui_runtime/ui_draw_context.h`
   - ImGui implementation headers inside `.cpp`

2. Surface must not include:
   - `engine/application/**`
   - `engine/platform/file_manager.h`
   - `ProjectManagerController`
   - `ProjectManagerRenderPath`
   - `labs/**`

3. Surface must return action intents only.
4. Surface must hold zero persistent business state.
5. Surface must not call native file/folder dialogs.
6. Surface must not call `RequestQuit()`.
7. Surface must not read/write project index files.
8. Surface must not own selected row identity beyond frame result.
9. Search input changes must return `SearchChanged`.
10. Modal buttons must return confirm/cancel/browse actions.

### Migration From ProjectManagerRenderPath

1. Move visual layout constants into `project_manager_surface.cpp`:

```text id="zowiyf"
kActionColumnWidth
kModalContentWidth
modal ids
manager body layout
```

2. Replace `Impl::DrawProjectList()` visual code with view-model conversion.
3. Replace `Impl::DrawActionColumn()` visual code with surface action handling.
4. Replace `Impl::DrawModals()` visual code with surface action handling.
5. Keep controller calls in `ProjectManagerRenderPath::Impl`.
6. Keep native dialog calls in `ProjectManagerRenderPath::Impl`.
7. Keep `RequestQuit()` in `ProjectManagerRenderPath::Impl`.
8. Keep custom chrome submit in `ProjectManagerRenderPath::Impl`.

### Product Adapter Tasks

Inside `ProjectManagerRenderPath::Impl` add:

```cpp id="jpz184"
[[nodiscard]] auto BuildSurfaceViewModel() -> editor::ui::ProjectManagerSurfaceViewModel;
[[nodiscard]] auto HandleSurfaceAction(app::EngineContext& engine,
                                       const editor::ui::ProjectManagerAction& action)
    -> Result<void>;
```

Required mapping:

```text id="gq5wxp"
SearchChanged -> update searchText/searchBuffer
SelectRecent -> selectedProjectGuid = stableId
OpenRecent -> OpenRecentEntry()
ToggleFavorite -> controller.ToggleFavorite()
NewProjectRequested -> open NewProject modal state
ImportProjectRequested -> open Import modal state
ScanFolderRequested -> open Scan modal state
OpenPathRequested -> open OpenPath modal state
BrowseCreateParent -> BrowseCreateParent()
BrowseImportProject -> BrowseImportProject()
BrowseScanFolder -> BrowseScanFolder()
BrowseOpenProject -> BrowseOpenProject()
CreateProjectConfirmed -> controller.CreateProject()
ImportProjectConfirmed -> controller.ImportProjectPath()
ScanFolderConfirmed -> controller.ScanProjectFolder()
OpenPathConfirmed -> controller.OpenProjectPath()
EditSelected -> existing edit behavior
RevealSelected -> existing reveal behavior
RefreshSelected -> existing refresh behavior
RemoveSelected -> controller.RemoveRecent()
ResetIndex -> controller.ResetRecentIndex()
CloseDialog -> close modal state
```

### Cleanup Required In This Phase

After product path compiles through surface:

1. Remove old `DrawProjectList()` body.
2. Remove old `DrawActionColumn()` body.
3. Remove old `DrawModals()` body.
4. Remove duplicate inline layout comments that describe the old body.
5. Keep only conversion/handler code in `ProjectManagerRenderPath`.

### Acceptance Gate

1. Project Manager product path renders through `DrawProjectManagerSurface()`.
2. `project_manager_render_path.cpp` contains no direct `DuctProjectRow()` calls.
3. `project_manager_render_path.cpp` contains no direct `DuctPanelHeader()` call for manager body.
4. `project_manager_render_path.cpp` contains no direct `SearchBox()` call for manager body.
5. `project_manager_render_path.cpp` retains controller/native dialog/application quit logic.
6. `engine/ui/editor_surfaces/project_manager_surface.cpp` contains all manager visual layout.
7. Product build passes.
8. Existing manager behavior remains:
   - recent list selection
   - double-click open
   - favorite toggle
   - new project
   - import
   - scan
   - open path
   - reset index
   - native browse
   - error/info banners
   - custom chrome

## 5. Phase 3 — Convert UiLab Project Manager Page To Fixture Harness

### Goal

让 UI Lab 的 Project Manager Page 调用同一套 `DrawProjectManagerSurface()`，Lab 只提供 mock data 和 action recorder。

### New Files

新增：

```text id="f40t2c"
labs/ui_lab/surfaces/project_manager_fixture.h
labs/ui_lab/surfaces/project_manager_fixture.cpp
```

### Required API

```cpp id="htv43h"
namespace duct::ui_lab {

[[nodiscard]] auto BuildProjectManagerLabViewModel(UiLabWorkspaceState& state)
    -> editor::ui::ProjectManagerSurfaceViewModel;

void ApplyProjectManagerLabAction(UiLabWorkspaceState& state,
                                   const editor::ui::ProjectManagerAction& action);

[[nodiscard]] auto DrawProjectManagerFixtureSurface(
    UiLabWorkspaceSurfaceContext& context) -> Result<void>;

} // namespace duct::ui_lab
```

### Migration Tasks

1. Move mock rows from `ui_lab_workspace_surfaces.cpp` into `project_manager_fixture.cpp`.
2. Move mock search/action/modal state mapping into `project_manager_fixture.cpp`.
3. Replace `DrawDefaultManagerWorkspaceSurface()` implementation with:

```cpp id="nyw3jh"
auto model = BuildProjectManagerLabViewModel(context.workspace);
auto result = editor::ui::DrawProjectManagerSurface(context.ui, model);
for each action:
    ApplyProjectManagerLabAction(context.workspace, action);
```

4. Keep `UiLabWorkspaceState` as fixture state owner.
5. Keep `UiLabActionRecorder` as Lab-only action log.
6. Keep fixture presets:
   - CleanProject
   - DirtyScene
   - SaveAsRequired
   - BlockingDiagnostic
   - DpiChromeRestart

### Cleanup Required In This Phase

Remove from `ui_lab_workspace_surfaces.cpp`:

1. `LabProjectRow`
2. `kManagerRows`
3. `ContainsText`
4. `DrawManagerBanner`
5. `DrawManagerButton`
6. `DrawManagerProjectList`
7. `SelectedManagerRow`
8. `DrawManagerActionColumn`
9. `DrawManagerMockPathField`
10. `DrawManagerMockPrimaryButton`
11. `DrawManagerModals`
12. all direct manager-specific modal ids

Keep only generic workspace wrapper functions in `ui_lab_workspace_surfaces.cpp`.

### Acceptance Gate

1. `labs/ui_lab/workspace/ui_lab_workspace_surfaces.cpp` contains no direct `DuctProjectRow()` calls.
2. `labs/ui_lab/workspace/ui_lab_workspace_surfaces.cpp` contains no direct manager modal implementation.
3. `labs/ui_lab/surfaces/project_manager_fixture.cpp` builds a `ProjectManagerSurfaceViewModel`.
4. Lab Project Manager Page and product Project Manager visually share the same surface implementation.
5. Lab action recorder records every action returned by the shared surface.
6. No `editor-app/app/manager/ProjectManagerController` dependency enters `labs/ui_lab`.
7. CMake includes new fixture files.
8. Build passes.

## 6. Phase 4 — Replace Fake Editor Workspace Page With EditorShellLabHost

### Goal

让 UI Lab 的 Editor Workspace Page 调用真实 `EditorShell::Draw()`，用 mock services 代替真实 Workbench。

### New Files

新增：

```text id="8gthon"
labs/ui_lab/surfaces/editor_shell_lab_host.h
labs/ui_lab/surfaces/editor_shell_lab_host.cpp
```

### Required Class

```cpp id="ulgeth"
namespace duct::ui_lab {

class EditorShellLabHost {
  public:
    [[nodiscard]] auto Initialize() -> Result<void>;
    [[nodiscard]] auto Draw(UiLabWorkspaceState& state,
                            const ui_runtime::UiDrawContext& ui,
                            const dgui::DguiContext* dgui) -> Result<void>;
    void Reset();

  private:
    editor_framework::EditorShell shell_;
    // mock registries/services/state owned here
};

} // namespace duct::ui_lab
```

### Required Mock Services

The host must create or own mock equivalents for:

```text id="rf0z9j"
EditorPanelRegistry
EditorMenuRegistry
EditorCommandRegistry
EditorLayoutManager
EditorInputSystem or null-safe test equivalent
EditorToolManager or minimal active tool shim
EditorProjectSession mock or nullptr-compatible mode
EditorDocumentRegistry mock
EditorThemeRuntimeStore borrowed from UiDrawContext
UiDrawContext borrowed per frame
ownerWindow left null unless required
```

### Required Mock Panels

Register at least these panels:

```text id="ros5zd"
Viewport
Hierarchy
Inspector
Content Browser
Console
Diagnostics
```

Each panel may draw certified widgets or simple ImGui text, but the panel registration/dock path must use `EditorPanelRegistry`.

### Required Mock Menus

Register at least:

```text id="rkna8u"
File
Edit
View
Tools
Help
```

Each item dispatches to mock `EditorCommandRegistry` and records action into `UiLabActionRecorder`.

### Required Mock Commands

Register at least:

```text id="qc3f8n"
duct.command.file.save
duct.command.file.save_as
duct.command.file.close
duct.command.tool.select
duct.command.tool.translate
duct.command.tool.rotate
duct.command.tool.scale
duct.command.view.reset_layout
duct.command.debug.emit_diagnostic
```

### Integration Tasks

1. Add `EditorShellLabHost` to `UiLabAppState` through owned pointer or `UiLabRenderPath::Impl`.
2. Replace `DrawDefaultEditorWorkspaceSurface()` fake implementation with a call to `EditorShellLabHost::Draw()`.
3. Feed `workspace.fixture.viewportTextureAvailable` into `EditorShellDrawDesc`。
4. Feed action recorder through mock command handlers。
5. Ensure dirty/save/save-as fixture affects mock document status。
6. Ensure blocking diagnostic fixture produces visible diagnostics panel/message。
7. Ensure DPI/chrome restart fixture produces visible diagnostic through mock status/panel。

### Cleanup Required In This Phase

Remove from `ui_lab_workspace_surfaces.cpp`:

1. fake editor workspace experiment section
2. direct Save/Save As/Discard/Cancel Close buttons
3. fake viewport slot path used as full workspace substitute

Keep a small `DrawDefaultWorkspaceViewportSlot()` only as optional helper for mock viewport panel.

### Acceptance Gate

1. UI Lab Editor Workspace Page calls real `EditorShell::Draw()`.
2. Mock services satisfy `EditorShell` validation.
3. Toolbar clicks execute mock commands through command registry.
4. Menu clicks execute mock commands through command registry.
5. Panels draw through panel registry.
6. Dockspace appears through real `EditorShell`。
7. Old fake editor workspace buttons are removed。
8. Build passes。

## 7. Phase 5 — Split Window Chrome Visual Matrix From NativeChromeLab

### Goal

明确区分 chrome 视觉验证和真实 OS/native window 行为验证。

### Part A — Keep Visual Matrix In ui_lab

Move fake draw-list chrome from `DrawDefaultChromeWorkspaceSurface()` into:

```text id="wkvvq9"
labs/ui_lab/surfaces/chrome_visual_matrix.h
labs/ui_lab/surfaces/chrome_visual_matrix.cpp
```

It may continue to display:

```text id="q3c15q"
caption region
minimize/maximize/close button visuals
DPI/chrome restart warning text
manual checklist
```

### Part B — Add NativeChromeLab Executable

新增：

```text id="uoxbrx"
labs/native_chrome_lab/CMakeLists.txt
labs/native_chrome_lab/main.cpp
labs/native_chrome_lab/native_chrome_lab_render_path.h
labs/native_chrome_lab/native_chrome_lab_render_path.cpp
```

### NativeChromeLab Requirements

NativeChromeLab must exercise real:

```text id="zy0h45"
platform::Window
EditorChromeController
NativeDecorated
CustomEditorChrome
caption drag
edge resize
corner resize
minimize
maximize
restore
close request
dirty close guard route
DPI scale read
manual checklist diagnostics
```

### Required Modes

CLI:

```text id="nqmufp"
native_chrome_lab --mode native
native_chrome_lab --mode custom
native_chrome_lab --mode custom --dirty
native_chrome_lab --mode custom --dpi-warning
```

### Cleanup Required In This Phase

1. `Window Chrome Page` in `ui_lab` becomes visual matrix only.
2. Real native validation language moves to `native_chrome_lab`.
3. Manual checklist text in `ui_lab` labels itself as visual-only.
4. Native checklist text lives in `native_chrome_lab`.

### Acceptance Gate

1. `ui_lab` still shows chrome visual matrix.
2. `native_chrome_lab` builds as separate executable.
3. `native_chrome_lab` initializes `EditorChromeController`.
4. `native_chrome_lab` submits real custom chrome frames.
5. `native_chrome_lab --mode native` and `--mode custom` both run.
6. `ui_lab` no longer claims fake draw-list chrome validates native OS behavior.
7. Build passes。

## 8. Phase 6 — Slim UiLabRenderPath Into Runtime Host + Router

### Goal

把 `UiLabRenderPath` 从 monolithic dispatcher 拆成 runtime host 和 lab router。

### New Files

新增：

```text id="85l3ic"
labs/ui_lab/runtime/ui_lab_runtime_host.h
labs/ui_lab/runtime/ui_lab_runtime_host.cpp
labs/ui_lab/runtime/ui_lab_router.h
labs/ui_lab/runtime/ui_lab_router.cpp
```

### UiLabRuntimeHost Responsibilities

Own:

```text id="8cfa1i"
ImGuiBackend
EditorUiRuntime
font/icon/effect texture initialization
BeginFrame
EndFrame
CreateDrawContext
Render
Shutdown
```

### UiLabRouter Responsibilities

Own:

```text id="t71bnh"
active lab mode
control window
gallery dispatch
surface lab dispatch
diagnostics dispatch
layout reset handling
```

### Required Modes

```cpp id="buffop"
enum class UiLabMode {
    ComponentGallery,
    ProductSurfaces,
    EditorShellHarness,
    ChromeVisualMatrix,
    AllDiagnostics,
};
```

### Migration Tasks

1. Move ImGui initialization from `UiLabRenderPath::Impl::EnsureInitialized()` to `UiLabRuntimeHost`.
2. Reuse shared product UI backend helper where possible:

```text id="lvgidb"
editor-app/app/render/editor_product_ui_backend.*
```

3. Keep `UiLabRenderPath` responsible for:
   - `IRenderPath` interface
   - `BuildFrameGraph`
   - `HandleEvent`
   - calling runtime host/router
4. Move direct calls to gallery windows into `UiLabRouter`.
5. Move direct calls to workspace pages into `UiLabRouter`.
6. Move layout reset completion into `UiLabRouter`。

### Cleanup Required In This Phase

`ui_lab_render_path.cpp` must no longer directly call:

```text id="t46305"
DrawUiLabControlWindow
DrawUiLabProjectManagerPage
DrawUiLabEditorWorkspacePage
DrawUiLabWindowChromePage
DrawDguiFoundationWindow
DrawIconGalleryWindow
DrawButtonGalleryWindow
DrawToolbarGalleryWindow
DrawPanelShellMatrixWindow
DrawViewportChromeMatrixWindow
DrawDialogFeedbackMatrixWindow
DrawDguiQualityMatrixWindow
DrawThemeGalleryWindow
DrawDiagnosticsWindow
```

Only `UiLabRouter::Draw()` should dispatch those.

### Acceptance Gate

1. `UiLabRenderPath::Tick()` contains only frame setup, runtime host begin/create context, router draw, runtime host end.
2. `UiLabRenderPath::BuildFrameGraph()` remains functional.
3. `UiLabRenderPath::HandleEvent()` still routes ImGui capture correctly。
4. All previous lab windows still accessible through router。
5. Build passes。

## 9. Phase 7 — Delete Duplicate And Dead Code

### Goal

完成所有重复代码和废旧路径清理，避免后续 agent 在多套 UI 中选错实现。

### Required Deletion Checklist

Delete or fully replace:

```text id="r2c291"
ProjectManagerRenderPath inline manager visual drawing
UiLab manager mock visual drawing
UiLab fake editor workspace implementation
UiLab fake native chrome validation wording
Monolithic UiLabRenderPath dispatch
Obsolete workspace mode selector code
Obsolete manager modal ids in lab workspace surfaces
Obsolete comments describing removed architecture
```

### Required Search Checks

Run repository searches and confirm:

```text id="h01amh"
DuctProjectRow(
  allowed:
    engine/ui/editor_surfaces/project_manager_surface.cpp
    tests
  disallowed:
    project_manager_render_path.cpp
    labs/ui_lab/workspace/ui_lab_workspace_surfaces.cpp

SearchBox(
  allowed:
    project_manager_surface.cpp
    dgui/gallery tests
  disallowed:
    project_manager_render_path.cpp for manager body
    ui_lab_workspace_surfaces.cpp for manager body

Project Manager mock action:
  allowed:
    labs/ui_lab/surfaces/project_manager_fixture.cpp
  disallowed:
    shared product surface

old fake editor workspace wording
  allowed:
  none

old fake native chrome wording
  allowed:
  chrome visual matrix only
```

### Required CMake Cleanup

Update:

```text id="z3izlo"
labs/ui_lab/CMakeLists.txt
labs/CMakeLists.txt
editor-app/app/CMakeLists.txt or relevant app target file
```

Ensure:

```text id="abzou3"
project_manager_surface.* included in editor app target
ui_lab links required editor app ui surface target
native_chrome_lab added as opt-in lab executable
obsolete files removed from source_group
```

### Required Documentation Cleanup

Update:

```text id="as3nxw"
docs/architecture/04-editor/editor-widgets.md
docs/architecture/04-editor/editor-framework.md
docs/plans/e8-editor-product-spine-plan.md
docs/architecture/CODEBASE_REALITY.md
docs/plans/ui-industrial-refactor-plan.md
```

Docs must say:

```text id="ctdvp5"
Project Manager visual surface is shared by product and UI Lab.
Lab owns fixtures only.
EditorShell Lab Host drives real EditorShell with mock services.
Native chrome validation lives in native_chrome_lab.
Product code has zero labs dependency.
```

### Acceptance Gate

1. Duplicate visual implementations removed.
2. Dead comments removed.
3. CMake source lists clean。
4. Docs reflect new architecture。
5. Repo search checks pass。
6. Build passes。

## 10. Phase 8 — Tests And Certification

### Goal

把新架构固化成 tests，防止后续 agent 重新引入重复实现。

### Unit Tests

Add or update tests:

```text id="djtwb9"
tests/unit/editor_ui/test_project_manager_surface_model.cpp
tests/unit/editor_ui/test_project_manager_surface_actions.cpp
tests/unit/ui_lab/test_project_manager_fixture.cpp
tests/unit/ui_lab/test_editor_shell_lab_host.cpp
```

### Required Test Cases

ProjectManagerSurface model/actions:

```text id="syk326"
valid row select returns SelectRecent
valid row double-open returns OpenRecent
favorite button returns ToggleFavorite
search edit returns SearchChanged
new/import/scan/open path buttons return requested actions
modal confirm returns corresponding confirmed action
modal cancel returns CloseDialog
reset index returns ResetIndex
disabled invalid selection blocks edit/open actions
```

UiLab fixture:

```text id="g8fp42"
CleanProject builds valid rows
BlockingDiagnostic builds error banner
DpiChromeRestart builds chrome warning diagnostic
fixture action recorder records every action
search action updates fixture search buffer
favorite action toggles mock favorite
```

EditorShellLabHost:

```text id="pimb61"
Initialize registers panels
Initialize registers menus
Initialize registers commands
Draw succeeds with valid UiDrawContext
toolbar action records command
menu action records command
blocking diagnostic fixture appears
missing viewport fixture produces visible diagnostic
```

### Architecture Guard Tests

Add a lightweight script or test target:

```text id="pdxqpu"
tools/check_ui_architecture_boundaries.py
```

Required checks:

```text id="r7k8l7"
product code contains no #include "labs/
project_manager_render_path.cpp contains no DuctProjectRow(
project_manager_render_path.cpp contains no manager body SearchBox(
ui_lab_workspace_surfaces.cpp contains no DuctProjectRow(
ui_lab_workspace_surfaces.cpp contains no Project Manager modal ids
shared project_manager_surface.cpp contains no ProjectManagerController
shared project_manager_surface.cpp contains no platform file dialog include
shared project_manager_surface.cpp contains no RequestQuit
```

### Acceptance Gate

1. Unit tests compile.
2. Architecture guard script passes.
3. Existing editor widget tests still pass。
4. New surface tests pass。
5. Build passes。

## 11. Phase 9 — Final Integration Verification

### Goal

确认产品路径、Lab 路径、native chrome 路径全部走新架构，并且旧重复代码已经清干净。

### Manual Verification

Run:

```text id="c4n1jy"
duct_editor
duct_editor --project <valid project>
ui_lab
native_chrome_lab --mode native
native_chrome_lab --mode custom
native_chrome_lab --mode custom --dirty
```

Verify:

```text id="is8wr4"
duct_editor Project Manager still opens real recent projects
duct_editor Project Manager still supports native browse
duct_editor Project Manager still opens selected project and exits manager app cleanly
ui_lab Project Manager page visually matches product surface
ui_lab Project Manager actions record into action recorder
ui_lab Editor Workspace page shows real EditorShell dockspace
ui_lab component galleries still work
native_chrome_lab exercises real custom chrome
```

### Final Repo Search Verification

Run searches:

```text id="fi59n1"
grep -R "DuctProjectRow(" editor-app/app/manager labs/ui_lab/workspace
grep -R "BeginPopupModal" labs/ui_lab/workspace
grep -R "old fake editor workspace wording" .
grep -R "Project Manager mock action" editor-app
grep -R "#include .*labs/" engine editor-app
```

Expected result:

```text id="7hg7zi"
No product dependency on labs
No duplicate manager visual implementation
No old fake editor workspace wording
No lab mock wording inside product code
No manager modal implementation in ui_lab workspace surfaces
```

### Final Acceptance Gate

1. Product manager uses shared surface。
2. UI Lab manager uses shared surface through fixture。
3. Editor Workspace Lab uses real EditorShell。
4. Native chrome validation is separated into native_chrome_lab。
5. UiLabRenderPath is slim runtime adapter。
6. Duplicate UI implementations removed。
7. Architecture guard passes。
8. Docs updated。
9. Build/test pass。

## 12. Agent Execution Policy

1. Execute phases strictly in order。
2. A phase with failing build/test/search gate blocks the next phase。
3. Do not add temporary alternate manager UI。
4. Do not leave compatibility wrappers around deleted duplicate drawing code。
5. Do not move controller/business logic into shared surface。
6. Do not move Lab fixture state into product code。
7. Do not include `labs/**` from `engine/**` or `editor-app/**`。
8. Do not silence `Result Err` with placeholder UI。
9. Do not introduce local RGB styling in product widgets or surfaces where theme/DGUI roles exist。
10. Do not create hidden fallback rows, paths, scenes, or controller actions。
11. Every deleted old implementation must be removed from CMake source lists。
12. Every new public surface must have tests or an architecture guard。

## 13. Recommended Commit Split

Use these commits:

```text id="uop6ig"
1. docs(ui): lock UI industrial refactor plan and duplicate ledger
2. refactor(editor-ui): extract shared ProjectManagerSurface model and draw API
3. refactor(manager): route product ProjectManagerRenderPath through shared surface
4. refactor(ui_lab): convert manager page to fixture-backed shared surface
5. refactor(ui_lab): add EditorShellLabHost with mock editor services
6. feat(labs): add native_chrome_lab for real platform chrome validation
7. refactor(ui_lab): split runtime host and router from UiLabRenderPath
8. chore(ui): delete duplicate manager/workspace/chrome lab implementations
9. test(ui): add surface, fixture, and architecture boundary tests
10. docs(ui): update architecture reality and editor UI docs
```

## 14. Final Architecture Contract

After completion, the UI architecture is:

```text id="yu73oq"
editor_widgets
  = certified stateless controls

project_manager_surface
  = shared product screen drawing

project_manager_controller
  = real manager business and project IO

project_manager_render_path
  = product Application/RenderPath adapter

ui_lab project manager fixture
  = mock data + action recorder around shared surface

EditorShell
  = production editor workspace shell

EditorShellLabHost
  = mock services around real EditorShell

NativeChromeLab
  = real platform chrome validation

UiLabRenderPath
  = runtime adapter only
```

This contract is the new source of truth for future UI work.

## 15. Baseline Build/Test Status (Phase 1 Acceptance Gate)

Recorded before starting Phase 1.5 to establish a known-good starting point.

- **Date**: 2026-07-07
- **Git commit**: `9086403c` (docs(ui): update industrial refactor plan with phase 1.5 naming and phase 1.6 icon pipeline details)
- **Preset**: `debug-msvc-vcpkg-ninja` (MSVC + Ninja, parallel)
- **Configure**: SUCCESS — `cmake --preset debug-msvc-vcpkg-ninja` (11s)
- **Build**: SUCCESS — `cmake --build --preset debug-msvc-vcpkg-ninja` (532/532 targets, ~16min total)
- **Tests**: 2053/2054 passed (99%) — `ctest --preset debug-no-benchmark -L unit` (118s)
  - 1 pre-existing failure: `duct_py_tools_tests::test_vcpkg_runtime_scan_excludes_existing_destination_dlls`
    (Python test about CMake `copy_vcpkg_runtime_dlls.cmake` substring; unrelated to UI refactor)
- **Conclusion**: Baseline is green for the UI refactor scope. The single pre-existing Python test
  failure is in the build-tooling layer, not in any code touched by this plan.

## 16. Phase 1.5 Completion Status

Executed on 2026-07-07. All acceptance gates met:

1. Product domain is named Project Manager everywhere. **DONE**
2. `editor-app/app/manager/` exists. **DONE** (renamed from `launcher/` via `git mv`)
3. `editor-app/app/launcher/` removed from build. **DONE** (directory renamed, CMake updated)
4. Product code builds with `ProjectManager*` types. **DONE** (build passed, 45/45 targets)
5. UI Lab page is named Project Manager Page. **DONE** (UI text updated)
6. Shared surface files use `project_manager_surface*`. **N/A** — created in Phase 2
7. Fixture files use `project_manager_fixture*`. **N/A** — created in Phase 3
8. Tests and docs use Project Manager naming. **DONE** (38/38 tests passed, docs updated)
9. Search checks pass. **DONE** (no stale `ProjectLauncher`/`project_launcher` in source)
10. Product behavior remains unchanged. **DONE** (all controller/dialog/bootstrap tests pass)
11. Build passes. **DONE** (`debug-msvc-vcpkg-ninja`, exit 0)

**Files renamed (git mv):**
- `editor-app/app/launcher/` → `editor-app/app/manager/`
- `project_launcher.{h,cpp}` → `project_manager_controller.{h,cpp}`
- `project_launcher_render_path.{h,cpp}` → `project_manager_render_path.{h,cpp}`
- `project_launcher_dialogs.{h,cpp}` → `project_manager_dialogs.{h,cpp}`
- `test_project_launcher.cpp` → `test_project_manager.cpp`
- `test_project_launcher_dialogs.cpp` → `test_project_manager_dialogs.cpp`

**Types renamed:** `ProjectLauncherController` → `ProjectManagerController`,
`ProjectLauncherRenderPath` → `ProjectManagerRenderPath`, `EditorBootstrapMode::ProjectLauncher`
→ `EditorBootstrapMode::ProjectManager`, `RunProjectLauncher` → `RunProjectManager`,
`UiLabProjectLauncherMockState` → `UiLabProjectManagerMockState`,
`DrawUiLabProjectLauncherPage` → `DrawUiLabProjectManagerPage`,
`DrawDefaultLauncherWorkspaceSurface` → `DrawDefaultManagerWorkspaceSurface`, and all
associated Desc/Result/Action/Scan/Dialog/Index types and field names.

**Docs updated:** `CODEBASE_REALITY.md`, `editor-app.md`, `editor-project.md`, `editor-widgets.md`,
`dgui.md`, `e8-editor-product-spine-plan.md`, `e8-editor-platform-manual-gate-spec.md`,
`batch-e8-1-editor-app-industrial-spine-spec.md`, `rendering-industrial-foundation-plan.md`,
`batch-rf-02-product-entry-path-migration-spec.md`, `README.md`, `labs/README.md`.

**Note:** The plan document itself (this file) intentionally retains `ProjectLauncher` / `launcher`
naming in the Phase 1.5 rename instructions and the Phase 1 ownership/duplicate maps, as those
sections describe the rename operation and the pre-rename state. Phase 2+ sections already use
`ProjectManager` naming per the plan's naming note.

## 17. Phase 1.6 Completion Status

Executed on 2026-07-07. All acceptance gates met:

1. Icon pipeline source format is SVG only; no `.png` source files remain under
   `resources/source/ui/icons/`. **DONE** (12 SVGs, 0 PNGs)
2. All 12 pre-existing roles have a Step-1 passthrough SVG and are unchanged/unrenumbered in
   `EditorIconRole`. **DONE** (12 passthrough SVGs with embedded PNG data URIs)
3. New icon classes (`project_manager`, `editor`, `panels`, `filetypes`) registered in
   `build_editor_icon_atlas.py`. **DONE** (added to `ALLOWED_ICON_CLASSES` + `ALLOWED_SIZES_BY_CLASS`)
4. Pinned SVG rasterizer vendored with version + checksum, choice recorded in README. **DONE**
   (resvg v0.47.0, Apache-2.0; `tools/ui_icon_atlas/vendor/resvg/README.md` records binaries +
   SHA-256; `resources/source/ui/icons/README.md` records choice)
5. Atlas generation remains deterministic with new source format. **DONE** (resvg is deterministic;
   `--check` passes)
6. Generated manifest builds; atlas PNG output shape unchanged. **DONE** (flat PNG, 12 rects)
7. UI runtime loads generated atlas — no runtime code changes. **DONE** (no runtime code changed;
   25 ui_runtime tests pass)
8. Product widgets consume `EditorIconRole` only. **DONE** (editor_widgets unchanged)
9. UI Lab Icon Gallery groups by class + flags passthrough-vs-real SVG. **DONE**
   (`icon_gallery_window.cpp` rewritten with class grouping + passthrough/vector badge)
10. Missing icons produce explicit diagnostics. **DONE** (`IsRoleInRange` unchanged)
11. Exactly one icon pipeline, no `assets/**` tree. **DONE**
12. Build passes. **DONE** (`debug-msvc-vcpkg-ninja`, 121/122 targets, exit 0)

**Rasterizer choice:** resvg v0.47.0 (vendored binary, Apache-2.0). The plan recommended MPL-2.0
for resvg, but the upstream license is Apache-2.0; this is recorded in
`tools/ui_icon_atlas/vendor/resvg/README.md`. Binaries vendored for Windows (`win64/resvg.exe`)
and Linux (`linux-x86_64/resvg`), resolved at runtime via `platform.system()`.

**Generator changes:** `tools/ui_icon_atlas/build_editor_icon_atlas.py` rewritten:
- `SOURCE_FILENAME_RE` matches `.svg` instead of `.png`
- New classes + sizes added to `ALLOWED_ICON_CLASSES` / `ALLOWED_SIZES_BY_CLASS`
- `read_svg_rgba()` rasterizes SVG via resvg subprocess → temp PNG → existing `read_png_rgba`
- `validate_svg_content()` rejects `<script>` and non-local `href` (http/https/ftp); allows
  `data:` URIs (embedded) and local relative references
- `is_passthrough_svg()` detects Step-1 passthrough SVGs (embedded `data:image/png` in `<image>`)
- `load_manifest` rejects `.png` sources, validates SVG content at load time
- `pack_icons` uses `read_svg_rgba` instead of `read_png_rgba`
- `validate_icon_image` requires alpha + transparent pixels for `project_manager`/`editor`/`panels`
  (same as `toolbar`/`status`)
- `render_role_header` emits `className` + `isPassthrough` fields in `EditorIconRoleInfo`
- `render_provenance` records "Source format: SVG" + resvg provenance

**Passthrough SVGs:** 12 Step-1 passthrough SVGs created by embedding each original PNG as a
base64 `data:image/png` URI inside a trivial `<image>` element. This makes each SVG self-contained
so the standalone PNG could be deleted (satisfying "no .png source files remain"). The passthrough
approach was chosen over the plan's relative-`href` example because the acceptance gate requires
no `.png` files under the source tree.

**CMake integration:** `add_custom_target(duct_verify_editor_icon_atlas)` added in
`engine/ui/imgui_theme/CMakeLists.txt`; runs `build_editor_icon_atlas.py --check` before
`duct_imgui_theme` builds. Reuses `find_package(Python3 ...)` pattern from `shaders/` and `tests/`.

**Tests:** `tools/tests/test_ui_icon_atlas.py` extended from 8 to 13 tests. New cases:
passthrough-`<image>` rasterization, `.png`-source rejection, `<script>` rejection, remote-`href`
rejection, new-class size acceptance. Existing tests updated to use SVG sources (vector-path
fixtures via `_write_vector_svg`, passthrough fixtures via `_write_passthrough_svg`).

**UI Lab Icon Gallery:** `labs/ui_lab/windows/icon_gallery_window.cpp` rewritten to group icons by
class (Brand, Asset, Toolbar, Status, Project Manager, Editor, Panels, Filetypes), display class
name, and flag passthrough-vs-vector SVG sources using the new `EditorIconRoleInfo` fields.

**Verification:**
- Python tests: 13/13 pass (`pytest tools/tests/test_ui_icon_atlas.py`)
- C++ UI tests: 79/79 pass (`ctest -R icon|ui_runtime|imgui_theme|editor_widget`)
- Full unit suite: 2285/2286 pass (1 pre-existing `duct_py_tools_tests` failure unrelated to UI
  refactor — same as baseline)
- Build: `debug-msvc-vcpkg-ninja` exit 0 (121/122 targets, ~2.7 min incremental)

## 18. Phase 2 Completion Status

Executed on 2026-07-07. All acceptance gates met:

1. `ProjectManagerSurfaceViewModel` (pure-data) defined in
   `engine/ui/editor_surfaces/project_manager_surface_model.h`. **DONE** — structs `ProjectManagerRowView`,
   `ProjectManagerBannerView`, `ProjectManagerDialogView`, `ProjectManagerSurfaceViewModel`,
   `ProjectManagerAction`, `ProjectManagerSurfaceResult` + enums `ProjectManagerRowState`,
   `ProjectManagerBannerKind`, `ProjectManagerDialogKind`, `ProjectManagerActionKind`. No UI runtime,
   controller, or render path types leak into the model header.
2. `DrawProjectManagerSurface(const UiDrawContext&, ProjectManagerSurfaceViewModel&)` declared in
   `engine/ui/editor_surfaces/project_manager_surface.h` and implemented in
   `engine/ui/editor_surfaces/project_manager_surface.cpp`. **DONE** — renders header, banners, search,
   project list, action column, and all four modal dialogs (New / Import / Scan / Open Path) from the
   view model; returns `Result<ProjectManagerSurfaceResult>` with a vector of `ProjectManagerAction`.
   Zero persistent business state; never calls native dialogs, file I/O, or `RequestQuit`.
3. Product adapter (`ProjectManagerRenderPath::Impl`) builds the view model via
   `BuildSurfaceViewModel()` and maps returned actions via `HandleSurfaceAction()`. **DONE** —
   `Impl` gained `SurfaceRowStorage` / `SurfaceBannerStorage` owning containers (so `string_views`
   in the model outlive the surface call), `surfaceRows` / `surfaceBanners` vectors, and
   `pendingModalKind`. Adapter translates `EditorProjectIndexEntry` → `ProjectManagerRowView`,
   controller errors / action errors / action messages → `ProjectManagerBannerView`, and dialog text
   buffers → `ProjectManagerDialogView` (with mutable `char*` + size pairs for ImGui `InputText`).
4. Old visual layout code removed from `project_manager_render_path.cpp`. **DONE** — `DrawProjectList`,
   `DrawActionColumn`, `DrawModalPathField`, `DrawModals`, `FindSelectedEntry`, `kActionColumnWidth`,
   `kModalLabel`, `ToLowerAscii`, `MatchesSearch` deleted (~470 lines). `DrawManager` now only sets up
   the ImGui window, calls `DrawProjectManagerSurface`, drains returned actions through
   `HandleSurfaceAction`, and draws custom chrome.
5. Text input buffers owned by the adapter; surface receives mutable `char*` + size. **DONE** —
   `ProjectManagerDialogView` and `ProjectManagerSurfaceViewModel` carry `char* buffer` +
   `std::size_t bufferSize` pairs (`searchBuffer`, `projectNameBuffer`, `parentFolderBuffer`,
   `importProjectPathBuffer`, `scanFolderPathBuffer`, `openProjectPathBuffer`). The adapter's
   `std::array<char, kPathBufferSize>` / `std::array<char, kNameBufferSize>` / `std::array<char, 256>`
   buffers back these pointers. The surface reads from and writes to these buffers; the adapter copies
   buffer contents back to `std::string` fields on confirm actions via `CopyBufferToText`.
6. `CMakeLists.txt` updated; new files compile. **DONE** — `editor-app/app/CMakeLists.txt` lists the
   4 new files (`project_manager_surface_model.h/.cpp`, `project_manager_surface.h/.cpp`) in
   `DUCT_EDITOR_APP_SOURCES`.
7. Build passes. **DONE** — `debug-msvc-vcpkg-ninja` exit 0 (21/21 targets incremental, ~20s)
8. Tests pass. **DONE** — 355/355 editor-related tests pass
   (`ctest -R "project_manager|editor"`); 2285/2286 full unit suite (1 pre-existing
   `duct_py_tools_tests` failure unrelated to UI refactor — same as baseline)

**Surface model design:** The model is a pure-data `struct` with `std::string_view` fields for
read-only text (title, subtitle, row display name / path / last-opened text, banner messages) and
`char*` + `std::size_t` pairs for mutable text inputs (search, project name, parent folder, import
path, scan path, open path). `std::span<const ...>` is used for the row and banner lists. This keeps
the model free of any UI runtime, controller, or render path types while still allowing ImGui
`InputText` to write directly into adapter-owned buffers.

**Adapter ↔ surface contract:** Each frame, `DrawManager` calls `BuildSurfaceViewModel()` (which
clears and rebuilds `surfaceRowStorage` / `surfaceRows` / `surfaceBannerStorage` / `surfaceBanners`
from controller state), passes the model to `DrawProjectManagerSurface`, then iterates the returned
`actions` vector and dispatches each to `HandleSurfaceAction`. The action kinds cover: search edits,
row select / open / favorite toggle, new / import / scan / open-path requests, browse dialogs,
confirm / cancel modal, edit / reveal / refresh / remove selected, reset index, and close dialog.
Modal lifecycle is driven by `pendingModalKind` (set on request, cleared on confirm / cancel).

**Files added:**
- `engine/ui/editor_surfaces/project_manager_surface_model.h` (123 lines)
- `engine/ui/editor_surfaces/project_manager_surface_model.cpp` (17 lines)
- `engine/ui/editor_surfaces/project_manager_surface.h` (26 lines)
- `engine/ui/editor_surfaces/project_manager_surface.cpp` (588 lines)

**Files modified:**
- `editor-app/app/manager/project_manager_render_path.cpp` — removed ~470 lines of visual code,
  added `BuildSurfaceViewModel` + `HandleSurfaceAction` + surface storage members, simplified
  `DrawManager` to ~45 lines, cleaned up unused includes (`dgui_*`, `duct_button/feedback/panel_shell/
  project_widgets`, `<cctype>`)
- `editor-app/app/CMakeLists.txt` — added 4 new surface files to `DUCT_EDITOR_APP_SOURCES`

**Architecture closure:** The real entry path is `EditorBootstrap → ProjectManagerRenderPath::Draw →
Impl::DrawManager → BuildSurfaceViewModel → DrawProjectManagerSurface → HandleSurfaceAction`. The
surface owns zero business state; all state lives in the adapter / controller. Modal dialogs are
driven by `pendingModalKind` (adapter-owned), not by hidden ImGui popup state. Text inputs write into
adapter-owned buffers; the adapter reads them back on confirm. No silent fallbacks, no reverse
dependencies — the surface depends only downward on `ui_runtime` + `editor_widgets` + `dgui` +
`imgui_theme`, not on the controller or render path.

---

## Phase 3 — Convert UiLab Project Manager Page To Fixture Harness — DONE

### Architecture decision (surface relocation)

Phase 2 originally placed the shared surface at `editor-app/app/ui/`. Before starting Phase 3,
a conflict was identified: `tools/check_include_boundaries.py` and AGENTS.md labs rule 1 enforce
that `labs/**` may only depend downward on `engine/` (no `editor-app/` includes), but Phase 3
requires `labs/ui_lab` to call `DrawProjectManagerSurface()`. Two directions were evaluated;
the user approved **direction A**: relocate the shared surface from `editor-app/app/ui/` to
`engine/ui/editor_surfaces/` (~L8, sibling of `editor_widgets`). This keeps the labs boundary
intact (labs depend on `engine/` only) and treats the surface as what it is — stateless reusable
editor screen drawing, same layer as `editor_widgets`. `editor-app/app/ui/` now holds only
product-specific adapter glue.

### Surface relocation (pre-Phase-3 prerequisite)

**Files moved** from `editor-app/app/ui/` to `engine/ui/editor_surfaces/`:
- `project_manager_surface_model.h/.cpp`
- `project_manager_surface.h/.cpp`

**New CMake target:** `duct_editor_surfaces` (engine/ui/editor_surfaces/CMakeLists.txt), layer ~L8,
links `duct_editor_widgets` + `duct_ui_runtime` + `duct_imgui_theme` (PUBLIC) and `duct_core` +
`duct_dgui` + `imgui::imgui` (PRIVATE). Registered in `engine/ui/CMakeLists.txt`.

**Updated:** `editor-app/app/CMakeLists.txt` (removed 4 surface source entries, added
`duct_editor_surfaces` to `duct_editor_app` PRIVATE link), `editor-app/app/manager/
project_manager_render_path.cpp` (include path → `engine/ui/editor_surfaces/...`), `engine/ui/
CMakeLists.txt` (subdirectory + layer comment). Old `editor-app/app/ui/` surface files deleted.

### Phase 3 fixture harness

**Files added:**
- `labs/ui_lab/surfaces/project_manager_fixture.h` — `BuildProjectManagerLabViewModel`,
  `ApplyProjectManagerLabAction`, `DrawProjectManagerFixtureSurface` API
- `labs/ui_lab/surfaces/project_manager_fixture.cpp` — mock rows (`kLabRows`), view-model
  builder, action handler mirroring the product adapter's `pendingModalKind` lifecycle, and
  the surface draw+drain loop

**Files modified:**
- `labs/ui_lab/workspace/ui_lab_workspace_state.h` — added `pendingModalKind` field to
  `UiLabProjectManagerMockState` (drives shared surface modal lifecycle), include of the
  surface model header
- `labs/ui_lab/workspace/ui_lab_workspace_surfaces.{h,cpp}` — removed all manager mock code
  (`LabProjectRow`, `kManagerRows`, `ContainsText`, `DrawManagerBanner`, `DrawManagerButton`,
  `DrawManagerProjectList`, `SelectedManagerRow`, `DrawManagerActionColumn`,
  `DrawManagerMockPathField`, `DrawManagerMockPrimaryButton`, `DrawManagerModals`, all
  `kLab*ModalId`, `kManagerActionColumnWidth`, `kManagerModalContentWidth`,
  `RecordManagerAction`); `DrawDefaultManagerWorkspaceSurface` now delegates to
  `DrawProjectManagerFixtureSurface()`. File went from 615 → 147 lines.
- `labs/ui_lab/CMakeLists.txt` — added fixture files to `add_executable` + `source_group`,
  added `duct_editor_surfaces` to `ui_lab` PRIVATE link

### Architecture closure

Real entry path: `UiLabRenderPath::Tick → DrawDefaultManagerWorkspaceSurface →
DrawProjectManagerFixtureSurface → BuildProjectManagerLabViewModel →
DrawProjectManagerSurface (shared) → ApplyProjectManagerLabAction`. The Lab page and the
product page now render through the same `DrawProjectManagerSurface()` implementation. The
fixture owns mock rows + `pendingModalKind` + buffer pointers; the shared surface owns zero
persistent state. Modal lifecycle mirrors the product adapter: request actions set
`pendingModalKind`, confirm/cancel reset it to `None`. No `ProjectManagerController` or
native-dialog dependency enters `labs/ui_lab` (verified by
`check_include_boundaries.py`).

### Verification

- `python tools/check_include_boundaries.py`: clean (labs→engine-only boundary preserved)
- `debug-msvc-vcpkg-ninja` build: 20/20 targets, exit 0
- `ctest -R "project_manager|editor|ui_lab"`: 266/274 pass; 8 failures are pre-existing
  `_NOT_BUILT` preset artifacts (confirmed present on the pre-Phase-3 clean commit), not
  regressions from this change

---

## Phase 4 — Replace Fake Editor Workspace Page With EditorShellLabHost — DONE

Completed on 2026-07-07 continuation.

- Added `labs/ui_lab/surfaces/editor_shell_lab_host.*`.
- `EditorShellLabHost` owns mock editor services and drives the real `EditorShell::Draw()` path with
  fixture-backed panels, menus, commands, layout, documents, edit context and reflection context.
- `DrawUiLabEditorWorkspacePage()` bypasses the lab page window and delegates directly to the host,
  because `EditorShell` owns its own full-viewport workspace window.
- Removed the fake editor workspace surface/buttons from `ui_lab_workspace_surfaces.*`.
- Build/targeted editor UI tests passed in the continuation run.

## Phase 5 — Split Window Chrome Visual Matrix From NativeChromeLab — DONE

Completed on 2026-07-07 continuation.

- Moved UI Lab fake draw-list chrome into
  `labs/ui_lab/surfaces/chrome_visual_matrix.*`; UI Lab text now labels it visual-only.
- Added `labs/native_chrome_lab/` as an opt-in lab executable with `--mode native`,
  `--mode custom`, `--dirty` and `--dpi-warning`.
- Graduated `EditorChromeController` from `editor-app/app/workbench/chrome/` to
  `engine/ui/editor_framework/editor_chrome_controller.*` so both product app and native lab consume
  the same engine-side controller without violating labs boundaries.
- `native_chrome_lab` initializes a real `platform::Window`, submits custom chrome hit-test frames
  in custom mode, exposes real window command buttons and routes dirty close through
  `IRenderPath::OnCloseRequested()`.

## Phase 6 — Slim UiLabRenderPath Into Runtime Host + Router — DONE

Completed on 2026-07-07 continuation.

- Added `labs/ui_lab/runtime/ui_lab_runtime_host.*` for ImGui backend, editor UI runtime, frame
  begin/end, draw-context creation, render and shutdown ownership.
- Added `labs/ui_lab/runtime/ui_lab_router.*` for control window, workspace pages, gallery,
  diagnostics and layout-reset dispatch.
- `UiLabRenderPath` now keeps the Application/RHI adapter surface: create, tick frame setup,
  frame-graph pass, resize, shutdown and event routing.
- Search gate confirmed `ui_lab_render_path.cpp` no longer directly calls lab page/gallery window
  draw functions.

## Phase 7 — Delete Duplicate And Dead Code — DONE

Completed on 2026-07-07 continuation.

- Deleted the duplicate fake editor workspace surface and routed the page through
  `EditorShellLabHost`.
- Replaced the UI Lab fake native chrome validation wording with a visual-only chrome matrix and
  moved real platform chrome validation to `native_chrome_lab`.
- Removed the obsolete `editor-app/app/workbench/chrome/` controller location after graduating
  `EditorChromeController` into `engine/ui/editor_framework/`.
- Search gates passed for duplicate manager visuals, old workspace/chrome wording, manager modal
  ownership in UI Lab workspace surfaces, and product references to lab code.

## Phase 8 — Tests And Certification — PARTIAL

Continued on 2026-07-07.

- Added `tools/check_ui_architecture_boundaries.py`.
- Added `tools/tests/test_check_ui_architecture_boundaries.py` for the new guard.
- Guard verifies product code does not include labs, manager render path does not duplicate
  `DuctProjectRow`/`SearchBox`, UI Lab workspace surfaces do not own manager modal UI/IDs, and the
  shared `ProjectManagerSurface` does not depend on controller, platform dialog, or application
  lifetime logic.
- Remaining Phase 8 work: C++ interaction tests for `ProjectManagerSurface`, UI Lab fixture action
  behavior, and `EditorShellLabHost` draw/registration behavior.

