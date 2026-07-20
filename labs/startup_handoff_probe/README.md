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

The initial `window-only` mode proves the executable manifest, native Splash thread and SDL hidden
window foundation. Vulkan and D3D12 modes are implemented as subsequent S1-0 units; a mode that has
not landed fails explicitly instead of silently falling back.

## Build

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja -DDUCT_BUILD_LABS=ON
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target startup_handoff_probe
```

## Diagnostic run

```powershell
.\labs\startup_handoff_probe\run_probe.ps1 `
  -Mode window-only `
  -OutputRoot .\build\startup-handoff-evidence `
  -AllowDirtyDiagnostic
```

Omit `-AllowDirtyDiagnostic` for admission evidence; the harness rejects a dirty repository and
records the exact commit, input hash and artifact hashes. Generated evidence remains diagnostic
until the corresponding backend run is repeated from a clean, inspectable commit and promoted into
the S1-0 baseline ledger.
