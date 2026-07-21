# Project Manager Visual Preview Oracle

Status: formal workflow closed through PM4; C4 automated and manual gates passed

The approved Project Manager preview remains the protected visual truth after its renderer graduated
to the formal product surface. The cutover does not delete or restyle its fonts, layout, custom
chrome, dialogs, or interactions.

## Composition truth

```text
ProjectManagerRenderPath
  -> ProjectManagerSurfaceRoute
       -> DrawProjectManagerSurface
```

The formal no-argument entry, startup-error entry and dev-only preview scenarios share the same
`EditorProductUiHost`, DGUI runtime/native boundary, render-frame lifecycle, RHI device, swapchain,
route and composition tree. Preview arguments only select deterministic app-owned scenario/capture
state. The formal route owns a real ProjectIndex-backed product session and executes project IO,
owner-window dialogs and workspace launch actions only after the DGUI frame finalizes. The preview
route alone remains mock-backed and never mutates the user's recent-project index.

## Dev-only entry points

```powershell
build\debug-msvc-ninja\editor-app\duct_editor.exe --pm-visual-preview
build\debug-msvc-ninja\editor-app\duct_editor.exe `
  --pm-visual-preview-scenario settings
```

Supported scenario IDs:

- `projects`
- `templates-all`
- `templates-built-in`
- `templates-custom`
- `settings`
- `new-project`
- `save-template`
- `remove-project-confirmation`
- `delete-template-confirmation`
- `projects-empty`
- `recent-index-error`

## Exact visual gate

The matrix contract lives in
`tools/ui_visual/project_manager_visual_matrix.json` (manifest version 4). It defines 65 cases:
33 at 100% DPI and 32 at 150% DPI. Every page/modal, custom chrome hover/pressed state, open dropdown,
legitimate empty-project-index state and corrupt-index recovery feedback cover restored/maximized.
The project-list scrollbar case is restricted to 100% restored because the larger 150% capture client
and both maximized layouts do not overflow and therefore have no real scrollbar thumb; the matrix must
not manufacture a target that the product does not submit.
Interaction cases declare a typed semantic target instead of an anchor/offset. The app records the
actual chrome hit-test, DGUI hit-target or vertical-scrollbar-thumb rectangle for the same successfully
presented frame in the current window client coordinate space; the harness uses that center directly
for client mouse input. DPI remains an environment and restored-size contract, not a second target
coordinate transform. Chrome cases additionally
assert the submitted Win32 hit-test result before sending client mouse input: minimize/close remain
client-owned DGUI regions and maximize remains native `HTMAXBUTTON`. Missing target records, wrong
geometry kinds and manifest versions other than 4 are hard failures with no coordinate fallback.

Capture one case:

```powershell
.\tools\ui_visual\capture_project_manager_visual_preview.ps1 `
  -Scenario settings -DpiPercent 100 -WindowState restored `
  -Interaction language-dropdown-open -Action click -Target settings.language
```

Run one DPI exact comparison after approved baselines exist for every manifest case:

```powershell
.\tools\ui_visual\run_project_manager_visual_matrix.ps1 -DpiPercent 100 -Capture
```

Capture the complete matrix as review evidence without reading, creating, or promoting baselines:

```powershell
.\tools\ui_visual\run_project_manager_visual_matrix.ps1 `
  -DpiPercent 100 -Capture -CaptureOnly
```

Client-area PNGs are captured from the owned HWND with
`PrintWindow(PW_CLIENTONLY | PW_RENDERFULLCONTENT)`, decoded to 32-bit RGBA, and compared
byte-for-byte. This keeps the exact oracle independent from desktop overlays, DWM rounded-corner
background pixels, and Snap Layout flyouts. There is no tolerance and
no automatic baseline update option. Captures are written only below `build/`. Promotion into this
directory is always a separate manual action after explicit user approval. Until every manifest
case has an approved baseline, `-CaptureOnly` is evidence generation rather than an exact-regression
pass and must not be reported as byte-for-byte matrix success.
`PrintWindow` returning success is not sufficient evidence: the capture path rejects an all-black
client bitmap before stability hashing, so an unavailable GPU/window capture surface cannot converge
into a false candidate corpus.
Full-window captures are retained as Win32/DWM frame evidence for manual review; client-drawn custom
chrome remains part of the exact client-area comparison.

## Approved corpus contract

The authoritative v4 corpus lives at
`docs/reference/editor-ui/project-manager-preview/matrix-v4/`. It contains exactly one client PNG per
matrix case plus `baseline_manifest.json`; full-window evidence and launch logs remain below `build/`
and are not baselines. The manifest locks:

- matrix version and checkout-independent UTF-8 SHA256 (CRLF/LF are normalized to LF; every other
  byte remains protected);
- source revision and explicit approval record;
- Windows build, renderer backend and adapter;
- theme, font and icon asset paths and SHA256 values; UTF-8 theme sources use the same newline
  normalization, while binary font/icon bytes remain exact;
- every case key, canonical file name and PNG SHA256.

Validate the checked-in corpus before any comparison:

```powershell
python tools\ui_visual\project_manager_visual_baselines.py check `
  --repo-root . `
  --matrix tools\ui_visual\project_manager_visual_matrix.json `
  --manifest docs\reference\editor-ui\project-manager-preview\matrix-v4\baseline_manifest.json
```

The checker fails on missing/duplicate/unexpected cases, orphan PNGs, path escape, stale asset hashes,
matrix drift, modified PNG bytes or non-approved status. The matrix runner invokes this checker before
reading any baseline unless it is explicitly running `-CaptureOnly`.

## Candidate and approval workflow

1. Capture both DPI sets into the same directory on real 100% and 150% Windows displays. The capture
   script rejects a requested DPI that does not match the active window DPI.
2. Prepare an unapproved candidate below `build/`:

```powershell
python tools\ui_visual\project_manager_visual_baselines.py prepare-candidate `
  --repo-root . `
  --matrix tools\ui_visual\project_manager_visual_matrix.json `
  --capture-root build\ui-visual-captures-c3 `
  --output-root build\ui-visual-baseline-candidate-c3 `
  --source-revision <40-hex-source-revision> `
  --os-name Windows --os-build <windows-build> `
  --renderer-backend Vulkan --renderer-adapter <adapter-name>
```

3. Review the candidate client PNGs together with the corresponding full-window evidence. Candidate
   preparation always writes `approval.status = candidate`; the normal runner rejects it.
4. Only after explicit human approval, copy the candidate client PNGs into the authoritative corpus
   and set a real UTC approval time and review record. There is deliberately no runner flag that
   promotes or overwrites baselines.
5. Run the corpus checker, then run exact comparison without `-CaptureOnly`.

## Existing evidence

The matrix-v4 window-owned corpus was approved on 2026-07-18 from source revision
`96114103ded97caf3c2eb88615c47b01f29eaf8e`. The reference environment was Windows build 26200,
Vulkan, and `NVIDIA GeForce RTX 5060 Ti`. It contains 33 cases at 100% DPI and 32 cases at 150%
DPI. The 150% lane used a 3620x2036 display mode so the required 2040x1470 restored client stayed
fully on-screen; a prior 2560x1440 diagnostic set was rejected because it captured taskbar and
off-screen pixels. C4 recaptured all 65 cases through the HWND-owned client surface and passed exact
comparison at 100% (`2560x1440`) and 150% (`3620x2036`). The earlier screen-derived corpus had one
100% close-hover image contaminated by a stale Windows Snap Layout flyout; the approved window-owned
corpus removes that external overlay without changing Project Manager geometry or styling.

On 2026-07-18, the user also approved the C4 Windows window/interaction gate on real 100% and 150%
DPI displays. Restored and maximized window controls, Snap Layout hover, title-bar drag/double-click,
eight-direction resize, search, sort, Settings dropdown, scrollbar, and modal controls all behaved
correctly without clipping, overflow, or incorrect hit targets.

`baseline-projects-restored.png` is the earlier 1350x990 full-window evidence from commit
`38fddeea139be2152ae9165e89b6b355340f31f7`. It remains historical evidence, not a substitute for
the new client-area matrix baselines.

## Protected source ledger

- Route owner: `editor-app/app/manager/project_manager_surface_route.*`
- Deterministic scenarios:
  `editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.*`
- Approved formal renderer: `engine/ui/editor_surfaces/project_manager_surface*`
- Architecture checker: `tools/check_ui_architecture_boundaries.py`
- Matrix/capture/verification tools: `tools/ui_visual/`
