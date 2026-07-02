# E8 Editor Platform Manual Gate Spec

> Status: Ready for manual gate. Do not mark any row as passed until the row is executed on a
> real Windows desktop with the current editor build.

## Purpose

This gate closes the remaining E8 review risk that cannot be proven by unit tests alone:

- native dialog owner/modal behavior with custom editor chrome
- custom chrome integration with close veto and OS window affordances
- Project Manager workflows that cross native dialogs and project index state
- multi-scene dirty decision workflows
- analytic grid visual correctness across viewport, depth and resize states

The expected result is an auditable manual record. A failed or blocked row is useful evidence; do
not overwrite it with a generic pass.

## Preparation

Run these commands from the repository root:

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
```

Launch the editor from the built binary or the existing local launch profile. Record the exact
binary path, commit, GPU, monitor layout and Windows version before testing:

| Field | Value |
|---|---|
| Commit |  |
| Binary path |  |
| Windows version |  |
| GPU / driver |  |
| Monitor layout / DPI scale |  |
| Tester |  |
| Date |  |

## Result Legend

| Value | Meaning |
|---|---|
| Pass | Behavior matched the expected result. Evidence path is recorded where useful. |
| Fail | Behavior was wrong or unsafe. Minimal reproduction is recorded. |
| Blocked | The row could not be executed because the environment lacked the required capability. |
| Not Run | The row has not been executed yet. |

## Native Dialog Gate

| ID | Steps | Expected result | Result | Evidence / notes |
|---|---|---|---|---|
| ND-01 | Start Project Launcher, click Open Project, then cancel the native file dialog. | Dialog is parented to the editor window; cancel returns to launcher with no error and no stale pending state. | Not Run |  |
| ND-02 | Open Project dialog, Alt-Tab away and back, then select a valid `.ductproj`. | Launcher remains responsive after callback; selected project is validated through Project Launcher controller before workspace launch. | Not Run |  |
| ND-03 | Open Project dialog, try to close/minimize the editor window while dialog is visible. | OS modal behavior is consistent: no hidden orphan dialog, no crash, and close either waits for the dialog callback or returns to dirty/close guard after callback. | Not Run |  |
| ND-04 | Create Project, open folder dialog, select a long path that exceeds the visible text field width. | Business state keeps the full path; visible field may scroll/truncate visually without corrupting the path. | Not Run |  |
| ND-05 | Trigger Save As from a dirty unsaved scene, cancel the save dialog. | Dirty state remains; pending close/open action is not incorrectly completed. | Not Run |  |
| ND-06 | Trigger Save As, select a location without write permission or an invalid target. | Error is visible and recoverable; existing scene/document state is preserved. | Not Run |  |

## Custom Chrome Gate

| ID | Steps | Expected result | Result | Evidence / notes |
|---|---|---|---|---|
| CC-01 | Start workspace with custom editor chrome enabled. Drag title bar area. | Window moves normally; client viewport/panels do not steal caption drag. | Not Run |  |
| CC-02 | Hover and click minimize, maximize/restore and close buttons. | Button hit regions match visuals; commands route through platform `Window` APIs. | Not Run |  |
| CC-03 | Dirty the scene, click custom close button, choose Cancel. | Application close veto defers quit; dirty decision surface remains recoverable; app does not exit. | Not Run |  |
| CC-04 | Dirty the scene, click custom close button, choose Discard. | App proceeds through close path exactly once; no second modal or stale pending state appears. | Not Run |  |
| CC-05 | Dirty the scene, click custom close button, choose Save. | Save succeeds then close proceeds; save failure keeps pending close visible with the error. | Not Run |  |
| CC-06 | Drag window to screen top and sides; use Win+Arrow. | Win11 snap/tile affordances still work, including maximize/restore. | Not Run |  |
| CC-07 | Press Alt+Space and use taskbar / Alt-Tab. | System menu, taskbar grouping and Alt-Tab identity remain available. | Not Run |  |
| CC-08 | Move window between monitors with different DPI scale. | No crash or silent rescale corruption; current DPI rebuild limitation is surfaced as explicit diagnostic/restart-required behavior. | Not Run |  |

## Project Manager Gate

| ID | Steps | Expected result | Result | Evidence / notes |
|---|---|---|---|---|
| PM-01 | Create a project from an empty parent folder. | Project manifest, default scene and engine config are created; project row appears with stable project id. | Not Run |  |
| PM-02 | Import an existing `.ductproj`. | Project validates before index mutation; valid import appears in project list. | Not Run |  |
| PM-03 | Scan a folder containing valid, missing and corrupt projects. | Valid projects are imported; missing/corrupt states are visible and do not block valid imports. | Not Run |  |
| PM-04 | Remove a project row from the manager. | Row is removed from index only; project files remain on disk. | Not Run |  |
| PM-05 | Mark/unmark favorite, restart launcher. | Favorite state persists and sort/filter behavior remains stable. | Not Run |  |
| PM-06 | Reveal a project in Explorer. | The OS opens the project location or reports a visible error; no silent failure. | Not Run |  |
| PM-07 | Corrupt the project index file, restart launcher, choose reset. | Launcher shows recoverable index error; reset atomically replaces only the index, not project data. | Not Run |  |
| PM-08 | From workspace, use Switch Project with a dirty scene and choose Cancel. | Switch is cancelled; current project, scene and dirty state remain active. | Not Run |  |
| PM-09 | From workspace, use Switch Project with a dirty scene and choose Discard. | Controlled restart/switch enters the selected project through bootstrap; previous project state is not reused. | Not Run |  |

## Multi-Scene Gate

| ID | Steps | Expected result | Result | Evidence / notes |
|---|---|---|---|---|
| MS-01 | Open two project scene files as separate documents. | Each scene has its own tab, source identity and dirty state. | Not Run |  |
| MS-02 | Dirty scene A, switch to scene B, choose Cancel. | Active document remains scene A; no live world replacement occurs. | Not Run |  |
| MS-03 | Dirty scene A, switch to scene B, choose Save. | Scene A is saved, then scene B becomes active. | Not Run |  |
| MS-04 | Dirty scene A, switch to scene B, choose Discard. | Scene A changes are discarded only for that document; scene B becomes active. | Not Run |  |
| MS-05 | Close a dirty tab and cancel. | Tab remains open and active state is unchanged. | Not Run |  |
| MS-06 | Save As an unsaved scene into the project scene folder. | Document source becomes project-relative; tab/source identity rekeys without duplication. | Not Run |  |

## Analytic Grid Gate

| ID | Steps | Expected result | Result | Evidence / notes |
|---|---|---|---|---|
| AG-01 | Open an empty scene. | Grid is visible but the scene serializes with zero user entities. | Not Run |  |
| AG-02 | Open a scene with depth-writing geometry. | Grid respects scene depth and does not draw through foreground geometry incorrectly. | Not Run |  |
| AG-03 | Pan, orbit and zoom the editor camera. | Grid spacing, axes and fade remain stable and do not shimmer excessively. | Not Run |  |
| AG-04 | Resize the viewport and maximize/restore the window. | Overlay resources rebuild or remain valid; no stale frame graph resource error is hidden. | Not Run |  |
| AG-05 | Toggle grid off/on if the UI exposes the control. | Overlay registration updates without duplicate pass id or resource leak diagnostics. | Not Run |  |

## Failure Record

For every Fail or Blocked row, add a record here:

| Gate ID | Minimal reproduction | Expected | Actual | Logs/screenshots | Owner |
|---|---|---|---|---|---|
|  |  |  |  |  |  |
