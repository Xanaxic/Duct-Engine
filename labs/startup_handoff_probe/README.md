# Startup Handoff Probe

Windows-only, deletable S1-0 feasibility executable. It validates the risky mechanism before any
production startup API exists:

```text
native Splash remains responsive
  -> SDL Workspace is created hidden at final geometry
  -> backend renders and presents while hidden
  -> Workspace is shown without changing surface/extent
  -> backend renders and presents again while visible
```

This directory may depend only on `engine/` and external SDKs. Production code must never depend on
the probe. The target is opt-in through `DUCT_BUILD_LABS=ON`.

`window-only` proves the executable manifest, native Splash thread and SDL hidden-window foundation.
`vulkan` additionally performs a real hidden Present, no-activate reveal, post-show Present,
surface/extent stability checks, validation-layer capture and composed-frame capture. `d3d12`
remains an explicit failure until its independent S1-0 unit lands; no mode silently falls back.

The Vulkan admission mechanism is `sdl-hidden`: `SDL_ShowWindow()` is followed by a Win32
no-activate Z-order raise so visibility and activation remain separate facts. DWM-cloak,
offscreen-visible and layered-alpha variants exist only for dirty-tree diagnostics and the harness
rejects them for clean admission evidence.

Desktop BitBlt captures can otherwise photograph an unrelated foreground/topmost window and label
that occlusion as a Workspace frame. The probe samples the top-level HWND at four client corners;
when the Workspace is occluded, capture instrumentation temporarily raises only its Z-order,
preserves foreground ownership, captures the composed frame, then restores the original topmost
state. This capture-only override is evidence instrumentation, not the deferred-reveal mechanism.
The final activation request is recorded as a non-fatal warning when Windows foreground-stealing
policy denies it after the Workspace is already visible with a confirmed post-show frame.

## Build

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja -DDUCT_BUILD_LABS=ON
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target startup_handoff_probe
```

## Diagnostic run

```powershell
.\labs\startup_handoff_probe\run_probe.ps1 `
  -Mode vulkan `
  -RevealMechanism sdl-hidden `
  -OutputRoot .\build\startup-handoff-evidence `
  -AllowDirtyDiagnostic
```

Omit `-AllowDirtyDiagnostic` for admission evidence; the harness rejects a dirty repository and
records the exact commit, input hash and artifact hashes. Generated evidence remains diagnostic
until the corresponding backend run is repeated from a clean, inspectable commit and promoted into
the S1-0 baseline ledger.
