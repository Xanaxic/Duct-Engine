# Editor UI Preview Visual Handoff

> Archived: the preview sources and launch route described here are absent from the current repository.
> This records historical visual decisions and verification claims; it is not a current UI contract.
> Current authority is the repository control catalog and UI language contract.

## 1. Scope

This handoff records the current visual and interaction baseline of the Duct Editor UI preview.
The work is isolated to the preview path:

- `editor-app/app/preview/editor_ui_preview_surface.cpp`
- `editor-app/app/preview/editor_ui_preview_theme.cpp`
- `editor-app/app/preview/editor_ui_preview_workspace.cpp`

The formal editor theme and Project Manager theme are not part of this experiment and must not be
changed to tune the preview. New visual trials belong in the preview theme copy until they are
explicitly approved for graduation.

## 2. Product Path

The preview is launched through `duct_editor`:

```powershell
build\debug-msvc-ninja\editor-app\duct_editor.exe `
  --editor-preview `
  --engine-resource-root resources\engine
```

> **Unavailable entry:** the current `duct_editor` argument parser (`editor-app/main.cpp`) does not
> accept `--editor-preview`; that flag came from a source branch that is not merged. The live visual
> entry is `--pm-visual-preview` (with `--pm-visual-preview-capture-sync`,
> `--pm-visual-preview-scenario`, and `--pm-visual-preview-target`) for the Project Manager
> renderer, and the `--editor-*-visual-review` flags for the workspace surfaces. The visual
> baseline below still describes the preview surfaces, but this command is historical.

The preview owns its workspace state and interactions. The current Asset Browser supports directory
navigation, breadcrumb navigation, search, filtering, sorting, grid/list switching, thumbnail-size
control, source-tree resizing, selection, and conditional scrollbars. Scrollbars participate in
layout when needed; they must not overlay content or cover splitters.

## 3. Approved Visual Direction

The target is a restrained black/graphite editor UI with clear surface hierarchy and fewer drawn
edges. Layout remains Duct Editor's own; the visual reference is used for contrast, restraint, and
spacing rather than copied structurally.

The surface order is:

1. Title Chrome — darkest application frame.
2. Global Toolbar — brighter command layer.
3. Context Toolbar — slightly recessed contextual layer.
4. Workspace Canvas — deep working background.
5. Browser / Scene Card — visibly separate from Canvas by fill color.
6. Property Panel — brighter than the workspace.
7. Inspector Section — raised local group inside the Property Panel.

Large adjacent regions are separated primarily by surface color. Do not restore closed white/gray
frames around panels merely to make their bounds visible.

## 4. Divider Rules

Divider ownership is intentionally narrow:

| Situation | Rule |
|---|---|
| Short separator between tool or command groups | Use the recessed multi-tone divider algorithm. |
| Large panel, header, toolbar, or browser-region boundary | Do not use the recessed algorithm; use surface color. |
| Resizable splitter | One weak neutral 1 px line at rest; 2 px orange only on hover or drag. |
| Data row or label-column divider | One low-contrast 1 px line. |
| Inspector Section header/body relief | Keep the existing section-specific multi-layer relief. |

The recessed algorithm is for small bounded separators such as the short line between groups in a
vertical tool rail. It is not a general panel-border algorithm.

## 5. Selection and Control Rules

- Workspace tabs (`Scene`, `Materials`, `Animation`, `Profiler`) remain the strongest navigation
  selection. The selected tab uses a weak 1 px top accent and a stronger 2 px bottom accent.
- Ordinary local tabs (`Scene / Layers / Sets`, `Asset Browser / Console / Output`) use a subtle
  selected fill without orange top/bottom rails.
- Resting buttons should not all look like enclosed input fields. Borders appear only when they
  communicate a real control boundary.
- Hover uses a restrained fill lift. Active controls may use a small bottom accent.
- Search focus uses a single bottom accent.
- Asset cards have no idle outer border or preview-image inner border. Selection keeps one orange
  outline.
- Inspector Section relief is the sole approved exception to the general subtraction rule.

## 6. Asset Browser Baseline

The current Asset Browser layout is:

- tab strip;
- one compact command/chrome row containing Add, Import, navigation, breadcrumb, search, Filter,
  Sort, grid/list icons, and thumbnail-size slider;
- resizable Sources tree on the left;
- asset count/header and asset viewport on the right;
- no redundant bottom status bar.

Product rules:

- `Save All` is not an Asset Browser command.
- Grid mode does not display fake table headers such as `Name · Asset Type`.
- Search, Filter, Sort, view mode, and thumbnail size form one coherent control group.
- Grid/List controls use icons rather than text buttons.
- Folder icons use the approved bright yellow treatment and remain visually subordinate to names.
- Sources and content may both scroll, but each scrollbar stays inside its own layout allocation.
- Collapsing Sources must expose a deliberate expand control, not a question-mark placeholder.

## 7. Current Preview Palette

The preview-only graphite ramp currently uses:

| Role | sRGB gray |
|---|---:|
| `SurfaceChrome` | `0x12` |
| `SurfaceCanvas` | `0x14` |
| `SurfacePreview` | `0x1A` |
| `SurfaceMetadata` | `0x18` |
| `SurfaceToolbar` | `0x1C` |
| `SurfacePanel` | `0x20` |
| `SurfaceRaised` | `0x26` |
| `Divider` | `0x32` |
| `TextPrimary` | `0xD0` |
| `TextSecondary` | `0xA8` |
| `TextDisabled` | `0x78` |

These values are a preview calibration baseline, not an approved change to the formal theme.

## 8. Verification

Build only the editor target for preview iteration:

```powershell
.\tools\run_with_watchdog.ps1 -IdleTimeoutSeconds 600 -TimeoutSeconds 1800 -- `
  .\tools\with_msvc_env.ps1 cmake --build `
  --preset debug-msvc-vcpkg-ninja `
  --target duct_editor
```

The last verification completed successfully with the targeted `duct_editor` build. Avoid a full
workspace build for visual-only preview iterations unless it is specifically required; generated
build trees previously consumed more than 100 GB on the development machine.

Before accepting another visual batch, inspect at least:

1. the three top layers at full width;
2. Scene tree and Context Inspector separation;
3. Asset Browser tab strip, chrome row, Sources splitter, grid/list modes, and both scroll axes;
4. left tool rail short group separators;
5. Inspector Section relief;
6. 100% and 150% DPI if geometry or line placement changed.

## 9. Remaining Work

No additional visual redesign is implied by this handoff. Continue with small, screenshot-driven
corrections only. In particular:

- do not reintroduce global gradients, stacked borders, or double separator lines;
- do not propagate preview colors into the formal theme without explicit approval;
- do not replace color hierarchy with more outlines;
- ask for clarification before changing a visual detail whose requested target is ambiguous.

During this UI-preview phase, do not use skills or Superpowers workflows.
