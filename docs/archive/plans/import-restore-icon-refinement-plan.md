# Import / Restore Icon Refinement Implementation Plan

> Status: completed and archived (2026-07-26)
>
> The unchecked boxes below are preserved as the original execution template. Current repository
> evidence is authoritative: both approved source geometries are present, generated outputs pass
> the deterministic atlas check, and the semantic roles remain consumed by the product UI.

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development
> (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use
> checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace the misleading Import glyph and visually merged Restore glyph with approved
Duct-standard 20 px regular-line SVGs, regenerate the runtime atlas, and verify the real Project
Manager path.

**Architecture:** Preserve the existing semantic roles and multi-atlas runtime. Change only the two
source SVGs, then let the deterministic editor-icon generator update the shared icon atlas and
provenance. Product rendering continues through `EditorIconRole -> UiIconRegistry -> ImGui`.

**Tech Stack:** SVG, Python editor-icon generator, pinned resvg, C++20, CMake/MSVC/Ninja, CTest.

## Global Constraints

- Canvas and view box are exactly `20 x 20`.
- Both icons remain regular outline glyphs with `#FFFFFF`, `1.5 px` strokes, round caps, round
  joins, and transparent backgrounds.
- Import uses a centered downward arrow entering a rounded container.
- Restore keeps a complete front window and an unobscured rear top/right silhouette with a nominal
  `1 px` transparent gap between strokes.
- Do not change roles, manifest entries, atlas ordering, widget layout, colors, runtime APIs, or
  fallback behavior.
- Preserve all existing uncommitted visual-batch changes; do not stage or commit implementation
  files in this pass.

---

### Task 1: Redraw Import and Restore source glyphs

**Files:**
- Modify: `resources/source/design/icons/20/icon-import-20-regular.svg`
- Modify: `resources/source/design/icons/20/icon-window-restore-20-regular.svg`
- Reference: `docs/engineering/ui-icon-asset-standards.md`

**Interfaces:**
- Consumes: existing manifest roles `ProjectManagerImport` and `ChromeUnmaximize`.
- Produces: two valid 20 px neutral-white SVG inputs for the existing generator.

- [ ] **Step 1: Replace the Import SVG with the approved geometry**

```xml
<svg width="20" height="20" viewBox="0 0 20 20" fill="none" xmlns="http://www.w3.org/2000/svg">
  <path d="M6.5 4.75H4.75C3.78 4.75 3 5.53 3 6.5V14.25C3 15.22 3.78 16 4.75 16H15.25C16.22 16 17 15.22 17 14.25V6.5C17 5.53 16.22 4.75 15.25 4.75H13.5" stroke="#FFFFFF" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"/>
  <path d="M10 2.75V12.25M7.25 9.5L10 12.25L12.75 9.5" stroke="#FFFFFF" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"/>
</svg>
```

- [ ] **Step 2: Replace the Restore SVG with separated front/rear geometry**

```xml
<svg width="20" height="20" viewBox="0 0 20 20" fill="none" xmlns="http://www.w3.org/2000/svg">
  <path d="M8 5.25H14.75V12" stroke="#FFFFFF" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"/>
  <rect x="4.25" y="7.75" width="8" height="8" rx="1" stroke="#FFFFFF" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"/>
</svg>
```

- [ ] **Step 3: Verify the source-only change makes generated outputs stale**

Run:

```powershell
python tools\ui_icon_atlas\build_editor_icon_atlas.py --check
```

Expected: non-zero exit because the checked-in atlas/provenance no longer matches the two source
SVG hashes. A successful result here means the source edit was not detected and must be investigated.

### Task 2: Regenerate and validate the editor icon atlas

**Files:**
- Modify: `resources/engine/ui/icons/duct_editor_icons.png`
- Modify: `resources/engine/ui/icons/duct_editor_icons.provenance.md`
- Verify unchanged layout contract: `engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h`

**Interfaces:**
- Consumes: the two Task 1 SVGs and `resources/source/design/editor_icons.manifest.json`.
- Produces: deterministic runtime PNG/provenance consumed by all editor products and labs.

- [ ] **Step 1: Generate runtime outputs**

Run:

```powershell
python tools\ui_icon_atlas\build_editor_icon_atlas.py
```

Expected: exit code `0`; the icon atlas and provenance hashes change while atlas layouts and role
rectangles remain unchanged.

- [ ] **Step 2: Verify generated outputs are current**

Run:

```powershell
python tools\ui_icon_atlas\build_editor_icon_atlas.py --check
```

Expected: exit code `0` with no stale-output diagnostics.

- [ ] **Step 3: Run generator tests**

Run:

```powershell
python -m pytest tools\tests\test_ui_icon_atlas.py -q
```

Expected: all tests pass.

- [ ] **Step 4: Inspect the generated atlas**

Open `resources/engine/ui/icons/duct_editor_icons.png` at original resolution. Confirm the Import
arrow points down into its container and the Restore glyph has visible transparent separation
between the rear top/right silhouette and the front rectangle.

### Task 3: Build, test, and launch the real product path

**Files:**
- Verify: `build/debug-msvc-ninja/editor-app/duct_editor.exe`
- Test: `tests/unit/ui_runtime/test_ui_runtime.cpp`
- Test: `tests/unit/editor_widgets/test_duct_button_compile.cpp`
- Test: `tests/unit/editor_app/test_editor_chrome_controller.cpp`

**Interfaces:**
- Consumes: regenerated icon atlas through the existing backend and `UiIconRegistry` roles.
- Produces: a running Project Manager visual preview for user inspection.

- [ ] **Step 1: Stop the currently running preview process before relinking**

Run:

```powershell
Get-Process duct_editor -ErrorAction SilentlyContinue | Stop-Process
```

Expected: no `duct_editor` process holds the executable after the command.

- [ ] **Step 2: Build the editor and relevant tests**

Run:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_editor duct_test_ui_runtime duct_test_editor_widgets duct_test_editor_chrome_controller
```

Expected: all requested targets build and link successfully.

- [ ] **Step 3: Run the focused CTest set**

Run:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --test-dir build/debug-msvc-ninja --output-on-failure -R "ui_runtime|editor_widgets|editor_chrome_controller"
```

Expected: `100% tests passed`.

- [ ] **Step 4: Launch the Project Manager visual preview**

Run from the repository root:

```powershell
.\build\debug-msvc-ninja\editor-app\duct_editor.exe --pm-visual-preview
```

Expected: the Project Manager window remains responsive and loads the regenerated editor icon
atlas without runtime errors.

- [ ] **Step 5: Perform the manual visual gate**

Confirm at normal display scale:

- Import reads as downward ingestion, not rightward export.
- Restore reads as two distinct offset windows with no merged corner.
- Both glyphs match the weight, roundness, neutral tint, and optical size of adjacent Duct icons.
