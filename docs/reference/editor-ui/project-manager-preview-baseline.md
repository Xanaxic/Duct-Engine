# Project Manager Fake Preview Baseline

Status: restored Projects baseline captured; remaining state matrix is a manual gate

Baseline commit: `38fddeea139be2152ae9165e89b6b355340f31f7`

Baseline branch: `codex/project-manager-chrome-visual-pass`

Launch command:

```powershell
build\debug\editor-app\duct_editor.exe --pm-visual-preview
```

## Capture record

The existing `build\debug-msvc-ninja\editor-app\duct_editor.exe` was launched from the repository
root with `--pm-visual-preview` and remained alive for a five-second smoke window. A restored Projects
window was captured from the desktop at 1350x990 pixels:

- `project-manager-preview/baseline-projects-restored.png`

The capture includes the approved fake records, selected row, toolbar, search/sort controls, detail
actions and footer. Maximized, Templates and modal states remain open manual gates.

Before UI0-G closes the preview port, capture the remaining approved states in a desktop session and
add the images under this directory. Record restored/maximized dimensions, DPI scale, RHI backend and
the visible state name in each image filename or adjacent manifest.

## Required state coverage

- Projects: default, selected, hovered, missing-path and favorite rows.
- Templates: All/Built-in/Custom filters, search, selected template and detail panel.
- Settings modal.
- New Project modal.
- Save as Template modal.
- Remove/delete confirmation modal.
- Window chrome: restored, maximized, resize, close/minimize/maximize hover states.
- DPI rebuild and scrollbar-visible states where the approved reference includes them.

## Preview-derived palette ledger

These values are sRGB authoring observations from the baseline preview source. The final theme
contract must re-check them against approved screenshots; old `imgui_theme` structure is not a
compatibility source.

| Semantic surface | sRGB |
|---|---|
| shared chrome black | `#131312` |
| canvas | `#161616` |
| navigation/panel | `#1B1B1B` |
| toolbar/footer | `#181818` |
| card | `#1F1F1F` |
| card hover | `#252525` |
| control | `#262626` |
| control hover | `#2E2E2E` |
| inset/search/status | `#141414` |
| template/metadata preview | `#191919` |
| thumbnail | `#272727` |
| border | `#333333` |
| strong border | `#424242` |
| modal dim alpha | `0.68` black overlay |

Additional status fills/strokes, scrollbar colors, typography, radius and geometry remain to be
confirmed from the approved screenshots before UI0-B freezes the final token table.

## Source ledger

- Formal composition: `engine/ui/editor_surfaces/project_manager_surface.*`
- Preview data and initial state: `editor-app/app/manager/project_manager/preview/*`
- Existing approved visual-reference spec: `docs/plans/batch-pm1-fake-project-manager-visual-reference-spec.md`
- UI0 architecture owner: `docs/plans/batch-ui0-editor-ui-foundation-reconstruction-spec.md`

`--pm-visual-preview` remains fake-state-only, but it now uses the production Project Manager
surface, DGUI runtime, formal theme, and chrome. It is an oracle for visual parity, not a second
renderer or a production data source.
