# Fake Project Manager Visual Reference Implementation Plan

> Status: completed and archived (2026-07-26)
>
> The unchecked boxes below are preserved as the original execution template. They are not the
> completion authority: the implemented reference surface, approved shared chrome, generated icon
> assets, product integration, and archived PM4 closure evidence supersede this stale checklist.

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development
> (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use
> checkbox (`- [ ]`) syntax for tracking.

**Goal:** Restore `duct_editor --pm-visual-preview` as a high-fidelity visual reference matching the
approved Project Manager screenshot, without upgrading shared editor widgets or DGUI.

**Architecture:** Add a pure preview-local layout resolver and consume it from one app-local ImGui
reference surface. Missing glyphs enter the existing SVG-to-atlas pipeline. The production Project
Manager stays on `DrawProjectManagerSurface`; only the fake preview gets exact composition and a
64 px chrome profile.

**Tech Stack:** C++20, ImGui draw lists, Duct `Result<T>`, `UiIconRegistry`, SVG icon atlas,
GoogleTest, CMake, PowerShell presets.

## Global Constraints

- Scope is `duct_editor --pm-visual-preview` only.
- Do not modify `engine/ui/editor_widgets/**`, `engine/ui/dgui/**`, or
  `engine/ui/editor_surfaces/project_manager_surface*`.
- Do not create project thumbnail artwork; keep only thumbnail geometry and neutral placeholders.
- Fake controls must not call controller, native-dialog, file-manager, quit, or workspace handoff.
- Missing theme/icon/runtime state returns `Result` errors; no glyph fallback is allowed.
- Use test-first red/green cycles for pure layout and copy behavior.
- Use `debug-msvc-vcpkg-ninja` first and watchdog-wrap long final commands.

---

### Task 1: Lock The Preview Layout Contract

**Files:**

- Create: `editor-app/app/manager/project_manager_visual_preview_layout.h`
- Create: `editor-app/app/manager/project_manager_visual_preview_layout.cpp`
- Create: `tests/unit/editor_app/test_project_manager_visual_preview_layout.cpp`
- Modify: `editor-app/app/CMakeLists.txt`
- Modify: `tests/unit/editor_app/CMakeLists.txt`

**Interfaces:**

```cpp
namespace duct::editor {
struct ProjectManagerVisualRect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};
struct ProjectManagerVisualPreviewLayout {
    ProjectManagerVisualRect navigation;
    ProjectManagerVisualRect toolbar;
    ProjectManagerVisualRect projectList;
    ProjectManagerVisualRect detailPanel;
    ProjectManagerVisualRect statusBar;
    float outerMargin;
    float panelGap;
    float projectRowHeight;
    float projectRowGap;
};
inline constexpr float kProjectManagerVisualPreviewChromeHeight = 64.0F;
[[nodiscard]] auto ResolveProjectManagerVisualPreviewLayout(float width, float height)
    -> Result<ProjectManagerVisualPreviewLayout>;
} // namespace duct::editor
```

Baseline content input is `1360 x 916`. Locked values: navigation `52`, toolbar `76`, status `52`,
margin `24`, gap `12`, detail width `328`, list width `972`, body height `716`, row height `136`, row
gap `8`. Detail width uses `clamp((width - 48.0F) * 0.25F, 300.0F, 360.0F)`. Width below `760` or
height below `560` returns `InvalidData`.

- [ ] **Step 1: Write failing tests**

```cpp
TEST(ProjectManagerVisualPreviewLayout, ResolvesReferenceBaseline) {
    auto result = duct::editor::ResolveProjectManagerVisualPreviewLayout(1360.0F, 916.0F);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.navigation.height, 52.0F);
    EXPECT_FLOAT_EQ(layout.toolbar.height, 76.0F);
    EXPECT_FLOAT_EQ(layout.statusBar.height, 52.0F);
    EXPECT_FLOAT_EQ(layout.projectList.width, 972.0F);
    EXPECT_FLOAT_EQ(layout.detailPanel.width, 328.0F);
    EXPECT_FLOAT_EQ(layout.projectList.height, 716.0F);
}

TEST(ProjectManagerVisualPreviewLayout, RejectsCanvasThatCannotPreserveInspector) {
    auto result = duct::editor::ResolveProjectManagerVisualPreviewLayout(759.0F, 916.0F);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerVisualPreviewLayout, KeepsStatusAnchoredWhenHeightGrows) {
    auto result = duct::editor::ResolveProjectManagerVisualPreviewLayout(1360.0F, 1000.0F);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto layout = result.Unwrap();
    EXPECT_FLOAT_EQ(layout.statusBar.y + layout.statusBar.height, 1000.0F);
    EXPECT_FLOAT_EQ(layout.projectList.height, 800.0F);
}
```

- [ ] **Step 2: Register only the test and verify RED**

Add a `duct_test_project_manager_visual_preview_layout` target linked to `duct_editor_app` and
`duct_core`, configure, then build:

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_project_manager_visual_preview_layout
```

Expected: undefined `ResolveProjectManagerVisualPreviewLayout` link failure.

- [ ] **Step 3: Implement the resolver and register its sources**

Use navigation `52`, toolbar `76`, status `52`, margin `24`, gap `12`. Compute:

```cpp
const float bodyY = 52.0F + 76.0F;
const float bodyHeight = height - bodyY - 52.0F - 20.0F;
const float detailWidth = std::clamp((width - 48.0F) * 0.25F, 300.0F, 360.0F);
const float listWidth = width - 48.0F - 12.0F - detailWidth;
```

Body panels start at `bodyY`; status starts at `height - 52`. Register header/source in
`DUCT_EDITOR_APP_SOURCES`.

- [ ] **Step 4: Verify GREEN and commit**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_project_manager_visual_preview_layout
ctest --test-dir build\debug-msvc-ninja -R duct_test_project_manager_visual_preview_layout --output-on-failure
git add editor-app/app/manager/project_manager_visual_preview_layout.* editor-app/app/CMakeLists.txt tests/unit/editor_app/test_project_manager_visual_preview_layout.cpp tests/unit/editor_app/CMakeLists.txt
git commit -m "test(editor): lock fake project manager layout"
```

---

### Task 2: Add The Reference Icon Set

**Files:**

- Create 14 SVGs under `resources/source/design/icons/20/` for plus, import, folder-search, search,
  chevron-down, star regular/filled, play, folder, copy, pencil, trash, error-circle filled, and
  cloud-download.
- Modify: `resources/source/design/editor_icons.manifest.json`
- Generate: atlas PNG, provenance, icon-role header, and runtime manifest header.

**Interfaces:** Produce the 14 exact `ProjectManager*` roles listed in Section 7 of the approved
spec. Sources use a 20 px transparent canvas, neutral white, 1.5 px regular stroke, and round joins.

- [ ] **Step 1: Add manifest rows first and verify RED**

Add the exact role/source pairs from the spec, then run:

```powershell
python tools\ui_icon_atlas\build_editor_icon_atlas.py --check
```

Expected: failure naming the first missing SVG.

- [ ] **Step 2: Author all SVGs**

Each file uses this root element and the concrete child geometry below:

```xml
<svg width="20" height="20" viewBox="0 0 20 20" fill="none" xmlns="http://www.w3.org/2000/svg">
  <path d="M10 3.5V16.5M3.5 10H16.5" stroke="#FFFFFF" stroke-width="1.5" stroke-linecap="round"/>
</svg>
```

The shown path is `icon-plus-20-regular.svg`. Use these exact SVG primitives for the remaining
files, carrying the same white stroke width/caps/joins unless a fill is stated:

- import: rounded rect `x=2.75 y=4 width=10 height=12 rx=1.5`; paths
  `M8.5 10H17.25` and `M14.25 7L17.25 10L14.25 13`.
- folder-search: path `M2.5 6.25H7L8.5 4.5H11.5L13 6.25H16.5V9`; circle
  `cx=12.75 cy=12.75 r=3`; path `M15 15L17.25 17.25`.
- search: circle `cx=8.75 cy=8.75 r=5.25`; path `M12.75 12.75L17 17`.
- chevron-down: path `M5 7.5L10 12.5L15 7.5`.
- star regular: path
  `M10 2.5L12.25 7.05L17.25 7.78L13.63 11.3L14.48 16.25L10 13.9L5.52 16.25L6.37 11.3L2.75 7.78L7.75 7.05Z`.
- star filled: the same star path with `fill="#FFFFFF"` and no stroke.
- play: path `M6.5 4.25L15.5 10L6.5 15.75Z`.
- folder: path `M2.5 6.25H7L8.5 4.5H11.5L13 6.25H17.5V15.5H2.5Z`.
- copy: rects `x=6 y=3 width=10 height=11 rx=1.5` and
  `x=3 y=6 width=10 height=11 rx=1.5`.
- pencil: path `M4 14.5L3.5 17L6 16.5L15.75 6.75L13.25 4.25Z`; path
  `M11.75 5.75L14.25 8.25`.
- trash: paths `M4 5.5H16`, `M7 5.5V3.5H13V5.5`, `M6 8V16.5H14V8`,
  `M8.5 9.5V14`, and `M11.5 9.5V14`.
- error-circle filled: circle `cx=10 cy=10 r=7.5 fill=#FFFFFF`; paths
  `M10 5.75V11 stroke=#000000 stroke-width=1.5` and a black circle
  `cx=10 cy=14 r=1`.
- cloud-download: path
  `M5.25 15.5H4.75C2.96 15.5 1.5 14.04 1.5 12.25C1.5 10.58 2.76 9.2 4.38 9.02C4.78 6.43 7.02 4.5 9.7 4.5C12.32 4.5 14.53 6.34 15 8.84C16.98 8.95 18.5 10.58 18.5 12.55C18.5 14.18 17.45 15.5 15.75 15.5H14.75`;
  paths `M10 9V17`, `M7.25 14.25L10 17L12.75 14.25`.

- [ ] **Step 3: Generate, verify, and commit**

```powershell
python tools\ui_icon_atlas\build_editor_icon_atlas.py
python tools\ui_icon_atlas\build_editor_icon_atlas.py --check
python -m pytest tools\tests\test_ui_icon_atlas.py -q
git add resources/source/design resources/engine/ui/icons engine/ui/imgui_theme/generated/editor_icon_roles.generated.h engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h
git commit -m "feat(ui): add project manager reference icons"
```

---

### Task 3: Replace The Fake Preview Composition

**Files:**

- Modify: `editor-app/app/manager/project_manager_visual_preview.h`
- Modify: `editor-app/app/manager/project_manager_visual_preview.cpp`
- Modify: `editor-app/app/manager/project_manager_render_path.cpp`
- Modify: `tests/unit/editor_app/test_project_manager_visual_preview_layout.cpp`

**Interfaces:** Consume the layout resolver, generated icon roles, theme, icon registry, and live
ImGui window. Preserve
`DrawProjectManagerVisualPreview(const UiDrawContext&, ProjectManagerVisualPreviewState&) ->
Result<void>` and emit no production actions.

- [ ] **Step 1: Write failing copy tests**

Tests reference these not-yet-defined constants and assert none contains `fake` or `preview`:

```cpp
kProjectManagerVisualStatusEngine = "Duct Engine 0.1.0-dev"
kProjectManagerVisualStatusCount = "4 projects indexed"
kProjectManagerVisualStatusScan = "Last scan: 14:32"
kProjectManagerVisualStatusUpdate = "Check for Updates"
```

Build once and observe the missing-symbol compile failure, then add the exact `std::string_view`
constants to the layout header and restore green.

- [ ] **Step 2: Apply preview-only chrome height**

In `ProjectManagerRenderPath::Create`:

```cpp
chromeTokens.titleBarHeight = desc.visualPreview
    ? static_cast<std::int32_t>(kProjectManagerVisualPreviewChromeHeight)
    : 52;
```

- [ ] **Step 3: Implement app-local reference drawing**

Replace widget-led drawing with focused private helpers:

```cpp
auto RequirePreviewServices(const ui_runtime::UiDrawContext& ui) -> Result<void>;
auto DrawPreviewIcon(const ui_runtime::UiDrawContext& ui, ImDrawList& drawList,
                     imgui_theme::EditorIconRole role, const ImVec2& min,
                     const ImVec2& max, ImU32 tint) -> Result<void>;
auto DrawNavigation(const ui_runtime::UiDrawContext& ui, const ImVec2& origin,
                    const ProjectManagerVisualPreviewLayout& layout,
                    ProjectManagerVisualPreviewState& state) -> Result<void>;
auto DrawToolbar(const ui_runtime::UiDrawContext& ui, const ImVec2& origin,
                 const ProjectManagerVisualPreviewLayout& layout,
                 ProjectManagerVisualPreviewState& state) -> Result<void>;
auto DrawProjectRow(const ui_runtime::UiDrawContext& ui, const ImVec2& origin,
                    const ProjectManagerVisualRect& rect, std::size_t index,
                    ProjectManagerVisualPreviewState& state) -> Result<void>;
auto DrawProjectList(const ui_runtime::UiDrawContext& ui, const ImVec2& origin,
                     const ProjectManagerVisualPreviewLayout& layout,
                     ProjectManagerVisualPreviewState& state) -> Result<void>;
auto DrawDetailPanel(const ui_runtime::UiDrawContext& ui, const ImVec2& origin,
                     const ProjectManagerVisualPreviewLayout& layout,
                     const ProjectManagerVisualPreviewState& state) -> Result<void>;
auto DrawStatusBar(const ui_runtime::UiDrawContext& ui, const ImVec2& origin,
                   const ProjectManagerVisualPreviewLayout& layout) -> Result<void>;
```

Resolve all rects from window size. Use full-width graphite navigation/toolbar/status bands, 24 px
body margins, 12 px panel gap, five 136 px rows with 8 px gaps in a scrolling child, a 328 px
baseline inspector, a thin accent selection outline, real SVG icons, 50 px detail actions with 12 px
gaps, two-column metadata, and the four locked status strings. Keep square neutral thumbnail slots
without illustrative artwork. Every action button is visual-only and discards its click result.

- [ ] **Step 4: Targeted verification and commit**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_editor duct_test_project_manager_visual_preview_layout duct_test_editor_ui_runtime_assets
ctest --test-dir build\debug-msvc-ninja -R "duct_test_project_manager_visual_preview_layout|duct_test_editor_ui_runtime_assets" --output-on-failure
python tools\check_ui_architecture_boundaries.py
git add editor-app/app/manager/project_manager_visual_preview* editor-app/app/manager/project_manager_render_path.cpp tests/unit/editor_app/test_project_manager_visual_preview_layout.cpp
git commit -m "feat(editor): restore fake project manager reference"
```

---

### Task 4: Visual QA And Completion Verification

**Files:** Modify only Task 1-3 files for concrete visual mismatches. Update the spec status after all
gates pass.

- [ ] **Step 1: Run and compare the fake preview**

Launch the freshly built `duct_editor.exe --pm-visual-preview`. Capture the full default window and
compare chrome, navigation, toolbar, rows, scrollbar, inspector, metadata, icons, and status bar to
the approved screenshot.

- [ ] **Step 2: Exercise state without side effects**

Switch Projects/Templates, select rows, focus search, open sort, and hover each button class. Confirm
no native dialog, project-index mutation, quit, or workspace handoff occurs.

- [ ] **Step 3: Run fresh full verification**

```powershell
python tools\ui_icon_atlas\build_editor_icon_atlas.py --check
python -m pytest tools\tests\test_ui_icon_atlas.py -q
python tools\check_ui_architecture_boundaries.py
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_editor duct_test_editor_app duct_test_editor_widgets
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-no-benchmark --output-on-failure -R "duct_test_editor_app|duct_test_editor_widgets"
git diff --check
```

Expected: every command exits `0`, CTest reports zero failed tests, and the visual gate shows no
material mismatch outside the explicitly excluded thumbnail artwork.

- [ ] **Step 4: Record closure and commit**

Set the spec status to `implemented and verified`, record the verification evidence, and commit:

```powershell
git add docs/plans/batch-pm1-fake-project-manager-visual-reference-spec.md docs/plans/fake-project-manager-visual-reference-implementation-plan.md
git commit -m "docs(editor): close fake project manager reference batch"
```

---

### Task 5: Align Shared Chrome Tone And Restored-Window Corners

**Files:**

- Modify: `engine/ui/editor_widgets/duct_window_chrome.cpp:222`
- Modify: `engine/platform/win32/window_chrome_sdl3_win32.cpp:17`
- Verify: `tests/unit/editor_app/test_editor_chrome_controller.cpp`

**Interfaces:** Preserve `DuctWindowChromeButtonStrip(const
DuctWindowChromeButtonStripDesc&) -> Result<DuctWindowChromeButtonStripResult>` and the existing
`WindowChromeMode::CustomEditorChrome` platform contract. This task changes no public signature,
state transition, or product workflow.

- [ ] **Step 1: Record the approved visual RED evidence**

The approved reference title bar samples as sRGB `#131312`; the current running title bar samples
as sRGB `#0D0D0D`. The current Win32 restored-window region uses logical corner value `10` and is
visibly squarer than approved. These integration-only constants have no useful public API to unit
test, so the approved spec uses this observed screenshot mismatch as the RED gate.

- [ ] **Step 2: Apply the minimal shared chrome changes**

In `engine/ui/editor_widgets/duct_window_chrome.cpp`, use the exact approved sRGB fill:

```cpp
const ImU32 titleBarColor = ToImU32Srgb(19, 19, 18);
```

In `engine/platform/win32/window_chrome_sdl3_win32.cpp`, increase the existing DPI-scaled logical
corner value without adding configuration or changing maximized-window behavior:

```cpp
constexpr int kRoundedChromeCornerRadius = 16;
```

- [ ] **Step 3: Build and run the existing focused tests**

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_editor duct_test_editor_chrome_controller duct_test_editor_widgets
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R "duct_test_editor_chrome_controller|duct_test_editor_widgets"
git diff --check
```

Expected: both watchdog commands exit `0`, CTest reports zero failed tests, and `git diff --check`
reports no whitespace errors. The repository has no `duct_test_editor_app` aggregate CMake target;
the concrete custom-chrome target is `duct_test_editor_chrome_controller`, and the matching test
preset for this build tree is `debug-msvc-ninja-no-benchmark`.

- [ ] **Step 4: Run the fresh visual GREEN gate**

Launch the freshly built `duct_editor.exe --pm-visual-preview` from the repository root. Confirm the
restored title bar matches `#131312`, the outer window corners are visibly rounder, internal card
rounding is unchanged, and maximizing clears the rounded region without exposed desktop gaps.
Review the final diff and leave all changes uncommitted unless the user separately asks for a
commit.

---

### Task 6: Add DPI-Aware Dedicated Brand Atlases

**Files:**

- Modify: `resources/source/design/editor_icons.manifest.json`
- Modify: `tools/ui_icon_atlas/build_editor_icon_atlas.py`
- Modify: `tools/tests/test_ui_icon_atlas.py`
- Modify: `engine/ui/ui_runtime/ui_icon_registry.h`
- Modify: `engine/ui/ui_runtime/ui_icon_registry.cpp`
- Modify: `engine/ui/ui_runtime/ui_runtime.h`
- Modify: `engine/ui/ui_runtime/ui_runtime.cpp`
- Modify: `engine/ui/imgui_backend/imgui_backend.h`
- Modify: `engine/ui/imgui_backend/imgui_backend.cpp`
- Modify: `editor-app/app/render/editor_product_ui_backend.h`
- Modify: `editor-app/app/render/editor_product_ui_backend.cpp`
- Modify: `editor-app/app/render/editor_render_path.cpp`
- Modify: `editor-app/app/manager/project_manager_render_path.cpp`
- Modify: `editor-app/app/workbench/editor_workbench.h`
- Modify: `editor-app/app/workbench/editor_workbench.cpp`
- Modify: `engine/ui/editor_widgets/duct_window_chrome.cpp`
- Modify: focused UI runtime/backend/widget tests that construct generated atlas descriptors
- Generate: `resources/engine/ui/brand/duct_editor_brand_1x.png`
- Generate: `resources/engine/ui/brand/duct_editor_brand_2x.png`
- Generate: existing icon atlas, generated manifest headers, and provenance

**Interfaces:** The generated manifest produces an ordered atlas layout list and variant entries
`{role, atlasIndex, rect, scale}`. `UiIconRegistry::Icon(role)` preserves 1x behavior;
`UiIconRegistry::Icon(role, framebufferScale)` selects a density variant. `EditorUiRuntimeDesc`
accepts `std::span<const UiIconAtlasDesc> iconAtlases`. `ImGuiBackendDesc` accepts an ordered vector
of generated icon/brand atlas paths and `GetIconAtlasInfos()` returns matching uploaded descriptors.

- [ ] **Step 1: Write generator RED tests**

Add tests proving manifest v2 packs three named atlases, writes both brand PNGs, emits two entries
for each brand role with scales `1.0F` and `2.0F`, keeps general icons in one 1x atlas, and rejects a
duplicate role+scale variant. Run:

```powershell
python -m pytest tools/tests/test_ui_icon_atlas.py -q
```

Expected before implementation: the new tests fail because manifest v2/variants are unsupported.

- [ ] **Step 2: Implement manifest v2 and regenerate assets**

Use three explicit atlas descriptors in the source manifest: `duct_editor_brand_1x`,
`duct_editor_brand_2x`, and `duct_editor_icons`. Brand variants specify their atlas, scale, and
raster longest edge; general icons have one 1x variant in `duct_editor_icons`. Generate all PNGs,
the ordered atlas layouts, variant manifest entries, role header, and provenance from one command.

- [ ] **Step 3: Write and verify registry RED tests**

Add focused `UiIconRegistry` tests for exact 1x selection, 1.25x choosing 2x, scale above 2x choosing
the largest variant, duplicate role+scale rejection, and missing-role rejection. Build/run the
focused target and observe expected failures before implementation.

- [ ] **Step 4: Implement variant-aware multi-atlas runtime**

Store validated variants per semantic role. Keep `Icon(role)` as `Icon(role, 1.0F)` and add:

```cpp
[[nodiscard]] auto Icon(imgui_theme::EditorIconRole role, float framebufferScale) const
    -> Result<UiIconDesc>;
```

Change `EditorUiRuntimeDesc::iconAtlas` to
`std::span<const UiIconAtlasDesc> iconAtlases` and initialize through `ApplyAtlases` with the
runtime DPI scale. Do not add fallback assets or infer atlas order.

- [ ] **Step 5: Load every generated atlas through the product backend**

Replace the singular icon-atlas path/asset/info with ordered collections. Resolve all generated
virtual paths through VFS, upload/register every atlas as sRGB, unwind all loaded assets on any
failure, and pass matching atlas descriptors through Project Manager and workspace initialization.
The existing explicit texture budget remains `16`.

- [ ] **Step 6: Use the current framebuffer scale in custom chrome**

Resolve `DuctLogo` and `DuctWordmark` with
`ImGui::GetIO().DisplayFramebufferScale.x`. Preserve 44 px/20 px logical geometry, use sRGB
`#131312` for the shared chrome fill, and set the Win32 restored-window corner value to `16`.

- [ ] **Step 7: Verify and run the product path**

```powershell
python tools/ui_icon_atlas/build_editor_icon_atlas.py --check
python -m pytest tools/tests/test_ui_icon_atlas.py -q
python tools/check_ui_architecture_boundaries.py
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_editor duct_test_ui_runtime duct_test_imgui_backend duct_test_editor_chrome_controller duct_test_editor_widgets
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R "duct_test_ui_runtime|duct_test_imgui_backend|duct_test_editor_chrome_controller|duct_test_editor_widgets"
git diff --check
```

Launch `duct_editor.exe --pm-visual-preview`, capture the restored window, and compare the brand
edges, approved black, and outer corner shape. Confirm maximizing clears the rounded region. Leave
changes uncommitted unless the user separately requests a commit.
