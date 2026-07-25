# Batch PM1 — Fake Project Manager Visual Reference Spec

Status: completed and archived (2026-07-26); implementation and shared chrome visual refinement
approved

Scope: `duct_editor --pm-visual-preview`, plus the approved shared custom-window chrome refinement

Reference: user-provided Project Manager screenshot in the task thread

## 1. Goal

Turn the dev-only fake Project Manager preview into the visual reference board for the future
Project Manager widget and DGUI upgrade. This batch optimizes for the strongest match to the
approved screenshot, not for extracting reusable UI abstractions.

The preview must reproduce the screenshot's composition, density, hierarchy, dark graphite
material, restrained orange accent, icon treatment, selected state, right-side inspector, and
bottom status bar. Project thumbnail artwork is explicitly excluded; template cards and the detail
panel keep uniform 16:9 neutral preview placeholders so their proportions remain stable.

## 2. Product Boundary

The only supported entry path in this batch is:

```text
duct_editor --pm-visual-preview
  -> EditorBootstrap visualPreview launch decision
  -> ProjectManagerRenderPathDesc::visualPreview
  -> ProjectManagerRenderPath::DrawManager
  -> DrawProjectManagerVisualPreview
```

`ProjectManagerRenderPath` remains the lifecycle and rendering owner. The fake preview owns only
fake view state and presentation. It does not initialize `ProjectManagerController`, read or write
the recent-project index, open native dialogs, launch a workspace, or mutate the filesystem.

The production path continues to call `editor::ui::DrawProjectManagerSurface`. This batch must not
change its model, actions, workflow, persistence behavior, or tests except where a generated icon
role header mechanically affects compilation.

## 3. Locked Scope

### In scope

- Preserve the established custom window chrome and align the fake preview below it.
- Match the shared custom-window chrome fill to the approved reference black and increase the
  restored-window outer corner rounding on Windows. This follow-up refinement applies to every
  Duct custom editor chrome window, not only the fake preview.
- Reproduce the Projects / Templates navigation band and Settings affordance.
- Reproduce the action toolbar, search field, sort label, and sort combo.
- Reproduce five project rows, including selection, favorite markers, tags, status badges,
  separators, clipping, and the internal list scrollbar.
- Preserve thumbnail geometry with neutral placeholders only; no project thumbnail artwork.
- Reproduce the selected-project detail panel, action stack, metadata block, and destructive action.
- Reproduce the fake Templates page with All/Built-in/Custom filters, a right-aligned search field,
  five uniform preview cards, and a selected-template detail panel. Template thumbnail artwork
  remains out of scope; SVG icons must not substitute for previews.
- Reproduce the bottom status bar and update affordance.
- Add missing monochrome SVG sources and runtime icon roles required by the reference.
- Add preview-local layout contracts and tests where geometry or state can be tested without a GPU.
- Validate the final result with a real `--pm-visual-preview` run and screenshot comparison.

### Out of scope

- Upgrading, redesigning, or extracting new APIs in `engine/ui/editor_widgets/**`.
- Upgrading or redesigning `engine/ui/dgui/**`.
- Replacing the production Project Manager surface with this preview.
- Connecting any fake button to product IO or application actions.
- Creating ocean, material, corridor, desert, or other thumbnail imagery.
- Introducing a generic layout system, screenshot framework, or new renderer abstraction.
- Treating preview-local geometry constants as a public or reusable engine contract.

The approved shared chrome refinement is the sole exception to the first item: it changes the
existing `DuctWindowChromeButtonStrip` fill constant without adding or redesigning a widget API.

## 4. Chosen Approach

Use an app-local, hand-composed reference surface in
`editor-app/app/manager/project_manager_visual_preview.*`.

The preview may use exact ImGui layout and draw-list composition when that yields a closer visual
match than an existing certified widget. Existing font, theme, icon registry, texture atlas, frame
lifecycle, and custom window chrome services remain mandatory. Missing icons go through the normal
SVG manifest and atlas pipeline; text glyphs, Unicode stand-ins, and silent missing-icon fallbacks
are forbidden.

This deliberate asymmetry is the purpose of the batch:

```text
fake preview = approved visual target
future batch = compare existing widgets/DGUI against target, then upgrade shared foundations
```

The batch must not prematurely push reference-specific geometry into shared widgets. A later task
may extract reusable primitives only after the reference surface has been visually approved.

## 5. Visual Contract

### 5.1 Visual thesis

A dense professional engine launcher made from near-black graphite surfaces, precise one-pixel
separators, soft raised controls, and one controlled orange accent for selection and primary action.

### 5.2 Canvas and vertical composition

Keep the current `1360 x 980` logical default window because its aspect ratio matches the reference
closely and it remains usable on the current development display. The later industrial resize
contract supersedes the original fixed-inspector rule: Wide keeps the reference inspector,
Compact uses a 300px detail column and two-row toolbar, and Narrow replaces the inspector with a
320px right-side drawer.

The vertical stack is:

1. A 64 px fake-preview custom window chrome profile, selected only when
   `ProjectManagerRenderPathDesc::visualPreview` is true. The production manager keeps its current
   chrome profile.
2. Navigation band.
3. Action/search/sort toolbar.
4. Main list and detail-panel body.
5. Bottom status bar.

The status bar is anchored to the bottom. The body receives the remaining height. Only the project
list scrolls; the detail panel and outer window do not expose accidental scrollbars.

### 5.3 Navigation and toolbar

- Projects is active by default and uses an orange underline plus a subtly raised surface.
- Templates is an interactive fake reference surface with All/Built-in/Custom filters. Its search
  control is anchored to the toolbar's right margin in Wide/Compact and owns a full second row in
  Narrow.
- Template cards and the selected-template detail panel use neutral 16:9 preview placeholders until
  real thumbnail artwork exists. They expose source/category and feature tags, but never use
  semantic SVG icons as thumbnail substitutes or show a `Planned` badge.
- Settings is right-aligned and uses a real settings icon.
- New Project, Import, and Scan Folder use leading icons, equal control height, and compact gaps.
- Search and sorting are right-aligned as a single control group.
- Search includes a real search icon and muted placeholder.
- Sort includes a visible chevron and preserves the `Recently Edited` default.

### 5.4 Project rows

- Five rows use the reference names, paths, metadata, tags, and status labels.
- The first row is selected by default and receives an orange outline, not a thick filled accent.
- Favorite is shown as a star at the left edge; inactive stars remain visible but subdued.
- The thumbnail slot keeps the reference square size and uses a neutral inset surface. Material Lab
  and Old Prototype retain simple cube/folder status glyphs only when a suitable runtime role already
  exists after the required action-icon set is registered. No illustrative thumbnail asset is created.
- Name, path, metadata, tag rail, and status rail align consistently across rows.
- Long text clips inside its allocated region and cannot push badges outside the row.
- Missing Path includes a clear error indicator in addition to its error badge.

### 5.5 Detail panel

- The selected project name and path are followed by a one-pixel divider.
- Open Project is the single orange primary action.
- Open Folder, Duplicate, and Rename are neutral full-width actions.
- Remove from List is a red destructive action separated from the neutral action group.
- Every action uses a real SVG icon with consistent size and baseline.
- Metadata is a two-column layout with labels on the left and right-aligned values.

### 5.6 Settings modal

- Settings opens as a same-window `BeginPopupModal()` surface; it does not create a second native
  window or enable ImGui multi-viewports.
- The modal uses a header, scrollable content region, and fixed footer. Its preferred logical size
  is `640 x 600`; it remains at least 16 px inside the preview canvas and reduces height on the
  minimum supported window.
- General exposes Language and Display Scale; Projects exposes Default Project Location and On
  Launch; Updates exposes Check Automatically and Update Channel.
- Settings values are interactive in-memory preview state only. Close, the header close control,
  and Escape dismiss the modal without persistence, native dialogs, update requests, or product
  actions.
- The dimmed Project Manager remains visible but cannot be interacted with while the modal is open.

### 5.7 New Project modal

- Projects `New Project` and Templates `Create Project` open one shared same-window
  `BeginPopupModal()` surface. The Projects entry selects Empty Project; the Templates entry carries
  the current fake template into the modal.
- The preferred logical size is `720 x 540`. Header and footer remain fixed while the content region
  owns any overflow. The content keeps a two-column composition at the minimum supported canvas.
- The left column contains Project Name, Location, and a clipped read-only Project Path summary. The
  right column uses a divider instead of a nested card and shows Template selection, description,
  compatible engine, and a compact Includes list.
- Cancel and Create are text-only footer actions. Create is disabled for blank names, blank
  locations, or invalid project-name path characters.
- Name, location, and selected template persist only for the lifetime of the preview state. Create
  closes the modal without creating directories, writing files, changing the fake project list, or
  handing off to the editor workspace.

### 5.8 Custom Template creation

- Project details expose `Save as Template` between Duplicate and Rename. This is the sole Custom
  Template creation entry; the Templates filter toolbar contains only All, Built-in, and Custom.
- Save as Template opens a same-window modal and preselects the current fake project.
- The modal uses a `720 x 560` preferred size with fixed header/footer and a two-column content
  region. The left column contains Source Project, Template Name, and Description; the right column
  contains compact Content, Config, Default Scene, and required Project Manifest rows.
- Every open starts a fresh preview draft. The name defaults to `<Project Name> Template`, optional
  content rows default on, and Project Manifest remains visibly required and cannot be disabled.
- Cancel, the header close control, and Escape discard the draft. Save Template closes the modal
  without copying files, writing a template manifest, changing the fake template list, or invoking
  production actions.

### 5.9 Remove and delete confirmations

- Remove from List opens a `480 x 230` confirmation that states project files remain on disk and
  the project can be added again later. Its danger action is named Remove, never Delete.
- Custom Template details expose Delete Template below Open Template Folder. Built-in templates do
  not expose deletion. Its confirmation states that template files are removed while the source
  project and projects previously created from the template remain unaffected.
- Both confirmations share one same-window modal layout with fixed header/footer, text-only Cancel
  and red danger actions, header close, Escape handling, and blocked background input.
- Confirming either preview action closes the modal and clears pending confirmation state without
  mutating fake collections or touching the filesystem.

### 5.10 Status bar

- Left group: engine version, indexed project count, and last scan time, separated visually.
- Right group: cloud/update icon plus `Check for Updates`.
- Remove the implementation-facing `Visual preview | fake data only` copy from the visible UI; the
  CLI flag and code boundary already carry that developer meaning.

## 6. Interaction and State Contract

The preview state machine contains only:

- `activeTab`: Projects or Templates.
- `selectedIndex`: one valid fake project index while Projects is active.
- `selectedTemplateIndex`: one valid visible fake template index while Templates is active.
- `templateFilter`: All, Built-in, or Custom.
- `searchBuffer` and `templateSearchBuffer`: independent visual-only editable text.
- `sortPreset`: visual-only combo choice.
- Settings language, display scale, project location, startup behavior, automatic update check, and
  update channel values persist only for the lifetime of the preview state.
- New Project name, location, initialization state, and selected template persist only for the
  lifetime of the preview state.
- Save as Template source project, name, description, and optional content toggles are preview-only
  draft state and reset each time the project-detail creation entry opens.
- Pending Remove Project or Delete Custom Template confirmation type and target index exist only in
  preview state.
- Per-frame hover/pressed state owned by ImGui.

Hard invariants:

- `selectedIndex` is clamped before indexing fake data.
- Fake controls never emit production `ProjectManagerSurfaceAction` values.
- Fake actions never call `ProjectManagerController`, native dialogs, file manager, or application
  quit/workspace handoff.
- Missing UI runtime, theme, font, or icon assets return explicit `Result` errors.
- Switching tabs does not destroy the selected fake project.
- Filtering or searching templates selects the first remaining visible template without creating
  production actions; an empty result renders an explicit empty state.
- Settings browse, scale, language, startup, and update controls never call platform dialogs,
  settings IO, localization, DPI rebuild, application launch, or network services.
- New Project browse and Create controls never call platform dialogs, filesystem IO, project
  generation, project-index mutation, or workspace handoff.
- Save as Template never calls filesystem IO, mutates the fake template list, or creates production
  template actions.
- Remove Project and Delete Custom Template confirmations never mutate fake collections or call
  filesystem IO.

## 7. Asset Contract

Missing icons are authored as neutral-white SVGs under
`resources/source/design/icons/<size>/` and registered in
`resources/source/design/editor_icons.manifest.json` with stable semantic PascalCase roles.

The required role/source set is:

| Role | Source |
|---|---|
| `ProjectManagerNewProject` | `icons/20/icon-plus-20-regular.svg` |
| `ProjectManagerImport` | `icons/20/icon-import-20-regular.svg` |
| `ProjectManagerScanFolder` | `icons/20/icon-folder-search-20-regular.svg` |
| `ProjectManagerSearch` | `icons/20/icon-search-20-regular.svg` |
| `ProjectManagerSortChevron` | `icons/20/icon-chevron-down-20-regular.svg` |
| `ProjectManagerFavoriteOutline` | `icons/20/icon-star-20-regular.svg` |
| `ProjectManagerFavoriteFilled` | `icons/20/icon-star-20-filled.svg` |
| `ProjectManagerPlay` | `icons/20/icon-play-20-regular.svg` |
| `ProjectManagerOpenFolder` | `icons/20/icon-folder-20-regular.svg` |
| `ProjectManagerDuplicate` | `icons/20/icon-copy-20-regular.svg` |
| `ProjectManagerSaveAsTemplate` | `icons/20/icon-copy-20-regular.svg` |
| `ProjectManagerRename` | `icons/20/icon-pencil-20-regular.svg` |
| `ProjectManagerRemove` | `icons/20/icon-trash-20-regular.svg` |
| `ProjectManagerMissingPath` | `icons/20/icon-error-circle-20-filled.svg` |
| `ProjectManagerUpdate` | `icons/20/icon-cloud-download-20-regular.svg` |

Existing template icon roles may remain available for semantic inline controls, but the template
card and detail preview regions do not consume them. Removing those already-generated assets is a
separate asset-cleanup concern and is outside this UI-only correction.

If an identical suitable SVG is already registered when implementation begins, reuse its existing
role and remove the duplicate row from this list. This is the only allowed variation; missing
semantics must not be represented by text glyphs.

Generated outputs are updated only through:

```powershell
python tools\ui_icon_atlas\build_editor_icon_atlas.py
python tools\ui_icon_atlas\build_editor_icon_atlas.py --check
```

No generated header, atlas PNG, or provenance file is hand-edited.

## 8. Anticipated Files

Primary implementation:

- `editor-app/app/manager/project_manager_visual_preview.h`
- `editor-app/app/manager/project_manager_visual_preview.cpp`
- `editor-app/app/manager/project_manager_visual_preview_layout.h`
- `editor-app/app/manager/project_manager_visual_preview_layout.cpp`
- `tests/unit/editor_app/test_project_manager_visual_preview_layout.cpp`
- `tests/unit/editor_app/CMakeLists.txt`

Icon sources and generated outputs:

- the 20 px and 48 px SVG files listed in Section 7
- `resources/source/design/editor_icons.manifest.json`
- `resources/engine/ui/icons/duct_editor_icons.png`
- `resources/engine/ui/icons/duct_editor_icons.provenance.md`
- `engine/ui/imgui_theme/generated/editor_icon_roles.generated.h`
- `engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h`

Forbidden implementation areas for this batch:

- `engine/ui/editor_widgets/**`
- `engine/ui/dgui/**`
- `engine/ui/editor_surfaces/project_manager_surface*`

If the desired visual cannot be reached without changing one of those forbidden areas, keep the
reference-specific composition local to the fake preview. If that is impossible, stop and report
the exact blocker instead of silently broadening scope.

The approved shared chrome refinement is the sole exception: it may change
`engine/ui/editor_widgets/duct_window_chrome.cpp` and
`engine/platform/win32/window_chrome_sdl3_win32.cpp`, but must not change their public contracts or
the production Project Manager workflow.

## 9. Test-First Implementation Contract

Before production edits, add the smallest failing tests that lock pure behavior available at this
boundary, such as:

- reference layout preserves the baseline inspector and bottom status reservation at Wide width,
  while the shared 1160/900/760 breakpoints remain gap-free and non-overlapping;
- selected project index remains valid;
- required new icon roles exist in the generated manifest;
- visible status copy contains product-facing text and excludes implementation-facing preview text.

Each test must be observed failing for the intended missing behavior before the implementation is
added. GPU visual quality remains a manual gate and cannot be replaced by geometry-only unit tests.

## 10. Verification

Required automated checks:

```powershell
python tools\ui_icon_atlas\build_editor_icon_atlas.py --check
python -m pytest tools\tests\test_ui_icon_atlas.py -q
python tools\check_ui_architecture_boundaries.py
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_editor duct_test_editor_app duct_test_editor_widgets
.\tools\with_msvc_env.ps1 ctest --preset debug-no-benchmark --output-on-failure -R "duct_test_editor_app|duct_test_editor_widgets"
git diff --check
```

Required visual gate:

1. Run `duct_editor --pm-visual-preview` from the freshly built target.
2. Capture the full window at the default logical size.
3. Compare title chrome, navigation, toolbar, card rhythm, inspector, scrollbar, and status bar
   against the approved screenshot.
4. Exercise Projects/Templates, row selection, search focus, sort dropdown, and hover/pressed states.
5. Confirm no fake action opens a dialog, touches project state, or exits into a workspace.

The work is complete only when automated checks pass and the running preview is visually accepted
as the reference board for the later widget/DGUI upgrade.

## 11. Approved Shared Chrome Visual Refinement

The reference screenshot establishes the shared chrome black as sRGB `#131312`. The current
custom title-bar fill is sRGB `#0D0D0D`, which is observably darker. Update the existing shared
chrome fill to `#131312` so the Project Manager and editor workspace use the same approved black.
Navigation, toolbar, canvas, cards, controls, and other internal surfaces remain unchanged.

On Windows, increase the existing restored-window rounded-region logical corner value from `10` to
`16`. Keep the current native Win32 owner and DPI scaling path. Maximized windows must continue to
clear the rounded region and fill the monitor work area; native-decorated windows and non-Windows
backends remain unchanged. Do not emulate outer rounding with ImGui masks or introduce a new public
configuration surface.

These two constants are visual integration policy, not independently useful public behavior.
Verification therefore consists of a fresh targeted build, the existing editor-widget and
platform/editor tests, and a real `duct_editor --pm-visual-preview` run at restored and maximized
sizes. The manual gate must confirm that the restored outer corners are visibly rounder, the
maximized window has no rounded gaps, and the title bar matches the approved reference black.

## 12. Approved DPI-Aware Brand Asset Channel

The custom chrome brand must not minify the 512 px source mark directly to a 44 px logical quad.
Keep `DuctLogo` and `DuctWordmark` as stable semantic roles, but cook them into dedicated 1x and 2x
brand atlases. Keep monochrome controls and Project Manager icons in the existing general icon
atlas. The generated manifest is the source of truth for all three physical atlases and for each
role variant's atlas index, pixel rect, and density scale.

`UiIconRegistry` remains the runtime semantic owner because it already supports multiple physical
atlases. Extend it to retain density variants per role and resolve the first variant whose scale is
not smaller than the current framebuffer scale, falling back only to the largest authored variant
when the display scale exceeds the authored range. Duplicate role+scale entries, non-finite or
non-positive scales, missing roles, missing atlases, and out-of-bounds rects remain explicit errors.

The ImGui backend loads the generated atlas list as permanent sRGB textures. The editor product
backend resolves every generated virtual path through VFS and passes every uploaded atlas to
`EditorUiRuntime`; no path inference, optional brand fallback, or text replacement is allowed.
`DuctWindowChromeButtonStrip` resolves brand roles with the current ImGui framebuffer scale each
frame, so moving the window across monitors changes the selected 1x/2x variant without re-uploading
textures. General icons continue to resolve their single 1x entry through the existing API.

The 1x cooked targets are a 48 px mark and a wordmark raster whose cropped visible height is 20 px.
The 2x targets double those dimensions. Rasterization remains offline through the pinned resvg
tool, preserving sRGB assets and alpha coverage. The brand atlases use independent padding and can
later receive brand-specific mip policy without risking bleed from the tightly packed general icon
atlas.
