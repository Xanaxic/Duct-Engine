# Duct Engine UI Industrial Refactor Plan

Status: active execution plan  
Scope: UI Lab / Project Launcher UI / Editor Shell Lab Harness / Native Chrome Lab / duplicate UI cleanup  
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
2. `labs/**` 可以 include `engine/**` 和允许暴露给 Lab 的 `editor-app/app/ui/**` surface headers。
3. UI 控件只放在 `engine/ui/editor_widgets/**`。
4. Project Launcher 页面绘制只保留一套 shared product surface。
5. Project Launcher 真实业务只保留在 controller / product adapter。
6. UI Lab 只拥有 fixture、mock services、action recorder、certification matrix、diagnostics。
7. `UiLabRenderPath` 只保留 runtime host + router 职责。
8. `ProjectLauncherRenderPath` 只保留 Application/RenderPath adapter、controller wiring、native dialog、chrome submit、frame graph。
9. `EditorShell` Lab 验证必须调用真实 `EditorShell::Draw()`。
10. Window Chrome 的视觉矩阵和真实 native chrome harness 分离。
11. 每个阶段完成后必须删除对应旧实现、更新 CMake、更新 docs、跑测试。
12. 每个阶段必须通过验收门槛后进入下一阶段。

## 2. Target Directory Shape

完成后目标结构如下：

```text id="yx140k"
engine/ui/
  dgui/
  ui_runtime/
  editor_widgets/

editor-app/app/
  ui/
    editor_product_ui_backend.h
    editor_product_ui_backend.cpp

    project_launcher_surface.h
    project_launcher_surface.cpp
    project_launcher_surface_model.h
    project_launcher_surface_model.cpp

    dirty_close_surface.h
    dirty_close_surface.cpp

  launcher/
    project_launcher_controller.h
    project_launcher_controller.cpp
    project_launcher_render_path.h
    project_launcher_render_path.cpp

  workbench/
    editor_workbench.h
    editor_workbench.cpp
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
      project_launcher_fixture.h
      project_launcher_fixture.cpp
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
editor-app/app/workbench/chrome/editor_chrome_controller.*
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

## 3.6 Phase 1.6 — SVG Icon Source Pipeline And Atlas Contract

### Goal

建立工业化 SVG icon 源文件、分类目录、生成 atlas、generated manifest 和 runtime icon role 的完整契约。后续 Project Manager、Editor Shell、Panel、Toolbar、Filetype 等 UI 都通过稳定 icon role 消费图标，不直接读取 SVG 路径，不手写 atlas 坐标，不在产品代码中临时加载散图。

### Architecture Rule

SVG source is the authoring truth. Generated atlas and generated manifest are runtime artifacts.

```text id="bsxjla"
SVG source files
  -> icon build tool
  -> atlas png/json
  -> generated C++ manifest
  -> UiRuntime icon registry
  -> editor_widgets / product surfaces
```

Product code must consume icon roles and generated manifest only.

### Target Directory Shape

Create or normalize this directory structure:

```text id="z7mz44"
assets/
  source/
    ui/
      icons/
        symbolic/
          common/
          project_manager/
          editor/
          panels/
          filetypes/

        brand/
        app/

resources/
  engine/
    ui/
      generated/
        editor_icon_atlas.png
        editor_icon_atlas.json

engine/
  ui/
    ui_runtime/
      generated/
        editor_icon_manifest.generated.h
        editor_icon_manifest.generated.cpp
```

### Icon Categories

Use these categories:

```text id="o8fr83"
symbolic/common
  shared UI actions: search, close, settings, warning, info, error, add, remove, back, forward

symbolic/project_manager
  project manager actions: new_project, open_project, import_project, scan_folder, recent_project, pin, unpin

symbolic/editor
  editor tools and commands: select, translate, rotate, scale, play, pause, save, save_as, undo, redo

symbolic/panels
  panel identity: hierarchy, inspector, viewport, console, content_browser, diagnostics, asset_browser

symbolic/filetypes
  asset type identity: scene, material, texture, mesh, script, prefab, shader

brand
  duct_logo, duct_mark, wordmark

app
  duct_editor app icon source
```

### Naming Rules

1. File names use lowercase snake_case.
2. File names describe semantic role, not visual implementation.
3. Use `new_project.svg`, not `plus_folder.svg`.
4. Use `scan_folder.svg`, not `magnifier_folder_01.svg`.
5. Use `content_browser.svg`, not `grid_icon.svg`.
6. One semantic icon role maps to one canonical source SVG.
7. Experimental variants must live under `_experimental/` and must not enter generated manifest.
8. Deprecated icons must move to `_deprecated/` and must not enter generated manifest.
9. Generated manifest names use stable PascalCase role names.

Example mapping:

```text id="j0ermp"
assets/source/ui/icons/symbolic/project_manager/new_project.svg
  -> EditorIconRole::ProjectManagerNewProject

assets/source/ui/icons/symbolic/editor/translate.svg
  -> EditorIconRole::EditorTranslate

assets/source/ui/icons/symbolic/panels/inspector.svg
  -> EditorIconRole::PanelInspector

assets/source/ui/icons/symbolic/filetypes/material.svg
  -> EditorIconRole::FiletypeMaterial
```

### SVG Source Rules

1. Symbolic UI icons are monochrome.
2. Symbolic UI icons are tintable at runtime.
3. Symbolic UI icons use a fixed nominal grid.
4. Symbolic UI icons avoid embedded raster images.
5. Symbolic UI icons avoid inline colors except approved `currentColor` or canonical monochrome fill/stroke.
6. Symbolic UI icons avoid editor/export metadata that changes across machines.
7. Symbolic UI icons must pass deterministic normalization before atlas generation.
8. Brand icons may be full-color.
9. App icons may generate platform-specific outputs.

### Atlas Rules

1. Symbolic UI icons generate into `editor_icon_atlas.png`.
2. Atlas generation must be deterministic.
3. Atlas JSON records:
   - source path
   - stable role name
   - atlas rect
   - nominal size
   - content bounds
   - category
   - hash
4. Generated C++ manifest is derived from atlas JSON.
5. Handwritten atlas rects are forbidden.
6. Product code must not depend on source SVG file paths.
7. Runtime icon lookup must fail explicitly when a role is missing.
8. Missing icon fallback must be a diagnostics failure, not silent substitution.

### Build Tool Requirements

Create or update icon build tooling:

```text id="bohu84"
tools/ui/build_icon_atlas.py
```

The tool must:

1. Scan `assets/source/ui/icons/symbolic/**`.
2. Ignore `_experimental/` and `_deprecated/`.
3. Normalize SVG input deterministically.
4. Validate naming rules.
5. Validate category rules.
6. Rasterize SVGs into atlas cells.
7. Emit `resources/engine/ui/generated/editor_icon_atlas.png`.
8. Emit `resources/engine/ui/generated/editor_icon_atlas.json`.
9. Emit `engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h`.
10. Emit `engine/ui/ui_runtime/generated/editor_icon_manifest.generated.cpp`.
11. Return non-zero on duplicate role, invalid SVG, missing category, unstable name, or atlas overflow.

### CMake Integration

Add a build target:

```text id="fy8eyn"
duct_generate_editor_icons
```

It must run before targets that consume generated icon manifest:

```text id="rjr9ps"
duct_ui_runtime
duct_imgui_backend
duct_editor_widgets
ui_lab
duct_editor
```

### Runtime Integration

Update or verify:

```text id="f3wcs9"
engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h
engine/ui/ui_runtime/ui_runtime.h
engine/ui/imgui_backend/imgui_backend.*
```

Runtime requirements:

1. `EditorIconRole` contains generated role enum entries.
2. `GeneratedEditorIconManifest()` returns all generated roles.
3. `UiRuntime` validates icon atlas metadata at initialization.
4. `editor_widgets` consume only `EditorIconRole`.
5. `DuctProjectRow`, `DuctPanelHeader`, `DuctToolbar`, `DuctViewportOverlay`, and Project Manager surface use roles only.

### UI Lab Requirements

Update Icon Gallery to group icons by category:

```text id="g81l9h"
Common
Project Manager
Editor
Panels
Filetypes
Brand
App
```

Icon Gallery must display:

1. role name
2. source category
3. atlas rect
4. nominal size
5. runtime tint preview
6. missing-role diagnostics
7. light/dark theme preview
8. pixel-grid preview if available

### Cleanup Required In This Phase

1. Move ad-hoc icon SVGs into the new source tree.
2. Move generated atlas outputs into `resources/engine/ui/generated/`.
3. Remove old test icon locations that bypass the icon source tree.
4. Remove handwritten or stale icon manifest entries.
5. Remove direct references to source SVG paths from product code.
6. Remove duplicate icon assets with different names but same semantic role.

### Required Search Checks

Run:

```text id="gjjw82"
grep -R "\.svg" engine editor-app labs
grep -R "editor_icon_atlas" .
grep -R "EditorIconRole" engine/ui editor-app labs
grep -R "test icon" assets resources engine editor-app labs docs
```

Expected result:

```text id="z61jzy"
Product code does not reference source SVG paths.
Generated atlas path is centralized.
Icon roles are consumed through generated manifest.
Old test icon assets are removed or moved into an approved fixture path.
```

### Acceptance Gate

1. SVG source tree exists.
2. Icon categories are explicit.
3. Atlas generation is deterministic.
4. Generated manifest builds.
5. UI runtime loads generated atlas.
6. Product widgets consume icon roles only.
7. UI Lab Icon Gallery groups icons by category.
8. Missing icons produce explicit diagnostics.
9. Old duplicate/test icon paths are cleaned.
10. Build passes.

## 4. Phase 2 — Extract Shared ProjectLauncherSurface

### Goal

把 Project Launcher 页面绘制从 `ProjectLauncherRenderPath` 抽成一套 shared product surface。产品路径和 Lab 路径后续共用它。

### New Files

新增：

```text id="mq9mja"
editor-app/app/ui/project_launcher_surface_model.h
editor-app/app/ui/project_launcher_surface_model.cpp
editor-app/app/ui/project_launcher_surface.h
editor-app/app/ui/project_launcher_surface.cpp
```

### Required Public Model

实现以下数据模型，字段名称可微调，但语义必须保留：

```cpp id="00o1ol"
namespace duct::editor::ui {

enum class ProjectLauncherRowState {
    Valid,
    Missing,
    Corrupt,
};

struct ProjectLauncherRowView {
    std::string_view stableId;
    std::string_view displayName;
    std::string_view path;
    std::string_view lastOpenedText;
    ProjectLauncherRowState state = ProjectLauncherRowState::Valid;
    bool favorite = false;
    bool selected = false;
};

enum class ProjectLauncherBannerKind {
    Info,
    Warning,
    Error,
};

struct ProjectLauncherBannerView {
    ProjectLauncherBannerKind kind = ProjectLauncherBannerKind::Info;
    std::string_view message;
};

enum class ProjectLauncherDialogKind {
    None,
    NewProject,
    ImportProject,
    ScanFolder,
    OpenProjectPath,
};

struct ProjectLauncherDialogView {
    ProjectLauncherDialogKind kind = ProjectLauncherDialogKind::None;
    std::string_view projectName;
    std::string_view parentFolder;
    std::string_view importProjectPath;
    std::string_view scanFolderPath;
    std::string_view openProjectPath;
};

struct ProjectLauncherSurfaceViewModel {
    std::string_view title = "Project Launcher";
    std::string_view subtitle = "Open a recent project or enter a project path.";
    std::string_view searchText;
    std::span<const ProjectLauncherRowView> rows;
    std::span<const ProjectLauncherBannerView> banners;
    ProjectLauncherDialogView dialog;
    bool indexRepairAvailable = false;
};

enum class ProjectLauncherActionKind {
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

struct ProjectLauncherAction {
    ProjectLauncherActionKind kind = ProjectLauncherActionKind::None;
    std::string stableId;
    std::string text;
};

struct ProjectLauncherSurfaceResult {
    std::vector<ProjectLauncherAction> actions;
};

} // namespace duct::editor::ui
```

### Required Draw API

```cpp id="ldcywm"
namespace duct::editor::ui {

[[nodiscard]] auto DrawProjectLauncherSurface(
    const ui_runtime::UiDrawContext& ui,
    ProjectLauncherSurfaceViewModel& model) -> Result<ProjectLauncherSurfaceResult>;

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
   - `ProjectLauncherController`
   - `ProjectLauncherRenderPath`
   - `labs/**`

3. Surface must return action intents only.
4. Surface must hold zero persistent business state.
5. Surface must not call native file/folder dialogs.
6. Surface must not call `RequestQuit()`.
7. Surface must not read/write project index files.
8. Surface must not own selected row identity beyond frame result.
9. Search input changes must return `SearchChanged`.
10. Modal buttons must return confirm/cancel/browse actions.

### Migration From ProjectLauncherRenderPath

1. Move visual layout constants into `project_launcher_surface.cpp`:

```text id="zowiyf"
kActionColumnWidth
kModalContentWidth
modal ids
launcher body layout
```

2. Replace `Impl::DrawProjectList()` visual code with view-model conversion.
3. Replace `Impl::DrawActionColumn()` visual code with surface action handling.
4. Replace `Impl::DrawModals()` visual code with surface action handling.
5. Keep controller calls in `ProjectLauncherRenderPath::Impl`.
6. Keep native dialog calls in `ProjectLauncherRenderPath::Impl`.
7. Keep `RequestQuit()` in `ProjectLauncherRenderPath::Impl`.
8. Keep custom chrome submit in `ProjectLauncherRenderPath::Impl`.

### Product Adapter Tasks

Inside `ProjectLauncherRenderPath::Impl` add:

```cpp id="jpz184"
[[nodiscard]] auto BuildSurfaceViewModel() -> editor::ui::ProjectLauncherSurfaceViewModel;
[[nodiscard]] auto HandleSurfaceAction(app::EngineContext& engine,
                                       const editor::ui::ProjectLauncherAction& action)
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
5. Keep only conversion/handler code in `ProjectLauncherRenderPath`.

### Acceptance Gate

1. Project Launcher product path renders through `DrawProjectLauncherSurface()`.
2. `project_launcher_render_path.cpp` contains no direct `DuctProjectRow()` calls.
3. `project_launcher_render_path.cpp` contains no direct `DuctPanelHeader()` call for launcher body.
4. `project_launcher_render_path.cpp` contains no direct `SearchBox()` call for launcher body.
5. `project_launcher_render_path.cpp` retains controller/native dialog/application quit logic.
6. `editor-app/app/ui/project_launcher_surface.cpp` contains all launcher visual layout.
7. Product build passes.
8. Existing launcher behavior remains:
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

## 5. Phase 3 — Convert UiLab Project Launcher Page To Fixture Harness

### Goal

让 UI Lab 的 Project Launcher Page 调用同一套 `DrawProjectLauncherSurface()`，Lab 只提供 mock data 和 action recorder。

### New Files

新增：

```text id="f40t2c"
labs/ui_lab/surfaces/project_launcher_fixture.h
labs/ui_lab/surfaces/project_launcher_fixture.cpp
```

### Required API

```cpp id="htv43h"
namespace duct::ui_lab {

[[nodiscard]] auto BuildProjectLauncherLabViewModel(UiLabWorkspaceState& state)
    -> editor::ui::ProjectLauncherSurfaceViewModel;

void ApplyProjectLauncherLabAction(UiLabWorkspaceState& state,
                                   const editor::ui::ProjectLauncherAction& action);

[[nodiscard]] auto DrawProjectLauncherFixtureSurface(
    UiLabWorkspaceSurfaceContext& context) -> Result<void>;

} // namespace duct::ui_lab
```

### Migration Tasks

1. Move mock rows from `ui_lab_workspace_surfaces.cpp` into `project_launcher_fixture.cpp`.
2. Move mock search/action/modal state mapping into `project_launcher_fixture.cpp`.
3. Replace `DrawDefaultLauncherWorkspaceSurface()` implementation with:

```cpp id="nyw3jh"
auto model = BuildProjectLauncherLabViewModel(context.workspace);
auto result = editor::ui::DrawProjectLauncherSurface(context.ui, model);
for each action:
    ApplyProjectLauncherLabAction(context.workspace, action);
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
2. `kLauncherRows`
3. `ContainsText`
4. `DrawLauncherBanner`
5. `DrawLauncherButton`
6. `DrawLauncherProjectList`
7. `SelectedLauncherRow`
8. `DrawLauncherActionColumn`
9. `DrawLauncherMockPathField`
10. `DrawLauncherMockPrimaryButton`
11. `DrawLauncherModals`
12. all direct launcher-specific modal ids

Keep only generic workspace wrapper functions in `ui_lab_workspace_surfaces.cpp`.

### Acceptance Gate

1. `labs/ui_lab/workspace/ui_lab_workspace_surfaces.cpp` contains no direct `DuctProjectRow()` calls.
2. `labs/ui_lab/workspace/ui_lab_workspace_surfaces.cpp` contains no direct launcher modal implementation.
3. `labs/ui_lab/surfaces/project_launcher_fixture.cpp` builds a `ProjectLauncherSurfaceViewModel`.
4. Lab Project Launcher Page and product Project Launcher visually share the same surface implementation.
5. Lab action recorder records every action returned by the shared surface.
6. No `editor-app/app/launcher/ProjectLauncherController` dependency enters `labs/ui_lab`.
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

1. fake `Editor Workspace Experiment` section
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
DrawUiLabProjectLauncherPage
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
ProjectLauncherRenderPath inline launcher visual drawing
UiLab launcher mock visual drawing
UiLab fake editor workspace implementation
UiLab fake native chrome validation wording
Monolithic UiLabRenderPath dispatch
Obsolete workspace mode selector code
Obsolete launcher modal ids in lab workspace surfaces
Obsolete comments describing removed architecture
```

### Required Search Checks

Run repository searches and confirm:

```text id="h01amh"
DuctProjectRow(
  allowed:
    editor-app/app/ui/project_launcher_surface.cpp
    tests
  disallowed:
    project_launcher_render_path.cpp
    labs/ui_lab/workspace/ui_lab_workspace_surfaces.cpp

SearchBox(
  allowed:
    project_launcher_surface.cpp
    dgui/gallery tests
  disallowed:
    project_launcher_render_path.cpp for launcher body
    ui_lab_workspace_surfaces.cpp for launcher body

Project Launcher mock action:
  allowed:
    labs/ui_lab/surfaces/project_launcher_fixture.cpp
  disallowed:
    shared product surface

Editor Workspace Experiment
  allowed:
    none

Window Chrome Experiment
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
project_launcher_surface.* included in editor app target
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
Project Launcher visual surface is shared by product and UI Lab.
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
tests/unit/editor_ui/test_project_launcher_surface_model.cpp
tests/unit/editor_ui/test_project_launcher_surface_actions.cpp
tests/unit/ui_lab/test_project_launcher_fixture.cpp
tests/unit/ui_lab/test_editor_shell_lab_host.cpp
```

### Required Test Cases

ProjectLauncherSurface model/actions:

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
project_launcher_render_path.cpp contains no DuctProjectRow(
project_launcher_render_path.cpp contains no launcher body SearchBox(
ui_lab_workspace_surfaces.cpp contains no DuctProjectRow(
ui_lab_workspace_surfaces.cpp contains no Project Launcher modal ids
shared project_launcher_surface.cpp contains no ProjectLauncherController
shared project_launcher_surface.cpp contains no platform file dialog include
shared project_launcher_surface.cpp contains no RequestQuit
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
duct_editor Project Launcher still opens real recent projects
duct_editor Project Launcher still supports native browse
duct_editor Project Launcher still opens selected project and exits launcher app cleanly
ui_lab Project Launcher page visually matches product surface
ui_lab Project Launcher actions record into action recorder
ui_lab Editor Workspace page shows real EditorShell dockspace
ui_lab component galleries still work
native_chrome_lab exercises real custom chrome
```

### Final Repo Search Verification

Run searches:

```text id="fi59n1"
grep -R "DuctProjectRow(" editor-app/app/launcher labs/ui_lab/workspace
grep -R "BeginPopupModal" labs/ui_lab/workspace
grep -R "Editor Workspace Experiment" .
grep -R "Project Launcher mock action" editor-app
grep -R "#include .*labs/" engine editor-app
```

Expected result:

```text id="7hg7zi"
No product dependency on labs
No duplicate launcher visual implementation
No old fake editor workspace wording
No lab mock wording inside product code
No launcher modal implementation in ui_lab workspace surfaces
```

### Final Acceptance Gate

1. Product launcher uses shared surface。
2. UI Lab launcher uses shared surface through fixture。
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
3. Do not add temporary alternate launcher UI。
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
2. refactor(editor-ui): extract shared ProjectLauncherSurface model and draw API
3. refactor(launcher): route product ProjectLauncherRenderPath through shared surface
4. refactor(ui_lab): convert launcher page to fixture-backed shared surface
5. refactor(ui_lab): add EditorShellLabHost with mock editor services
6. feat(labs): add native_chrome_lab for real platform chrome validation
7. refactor(ui_lab): split runtime host and router from UiLabRenderPath
8. chore(ui): delete duplicate launcher/workspace/chrome lab implementations
9. test(ui): add surface, fixture, and architecture boundary tests
10. docs(ui): update architecture reality and editor UI docs
```

## 14. Final Architecture Contract

After completion, the UI architecture is:

```text id="yu73oq"
editor_widgets
  = certified stateless controls

project_launcher_surface
  = shared product screen drawing

project_launcher_controller
  = real launcher business and project IO

project_launcher_render_path
  = product Application/RenderPath adapter

ui_lab project launcher fixture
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
