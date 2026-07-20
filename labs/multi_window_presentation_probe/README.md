# Multi-Window Presentation Probe

This Windows-only lab is the M1-0 feasibility gate for the future production multi-window RHI
contract. It proves native behavior without adding a production dependency on lab code.

## Contract under test

- SDL creates 1, 2, or 4 hidden Per-Monitor V2 windows.
- One hardware device and one graphics/present queue own all presentation targets.
- Every renderable probe frame records all acquired targets into one command buffer and performs
  exactly one graphics submission.
- A primary pacing target may block; follower acquisition/presentation is non-blocking or bounded.
- Acquire and Present outcomes remain target-local. An injected last-follower unavailable outcome
  must not roll back an earlier target.
- A target's GPU and WSI retirement evidence is complete before its swapchain/surface and native
  window are destroyed.
- A hidden target is Presented before its first native Show. The probe captures the first composed
  client image and rejects black, white, wrong-color, or extent-changing results.

This executable is not a reusable backend, production API, or Editor integration. Production code
must not include or link files from this directory.

## Backend policies

### Vulkan

The probe requires Vulkan 1.3, `VK_KHR_swapchain`, and one queue family that supports graphics and
presentation for every live surface. The primary/fallback pacing target acquires with an infinite
timeout; followers acquire with timeout zero. Acquired targets are cleared in one command buffer,
submitted once, and passed to one `vkQueuePresentKHR` call with `pResults` per swapchain. Binary
semaphores waited by Present are owned per swapchain image and selected by the acquired image index;
they are not incorrectly recycled from a frame fence that only proves graphics-submit completion.

When the complete dependency chain is supported, the probe enables
`VK_EXT_surface_maintenance1` + `VK_EXT_swapchain_maintenance1` and uses per-present fences as
swapchain-destruction-safe evidence. It does not call those fences scanout completion. Without that
capability, target retirement performs a timed `vkQueueWaitIdle` only at an explicit lifecycle safe
point and reports the capability as conditional.

### D3D12

The probe uses one direct command queue, one command list, a three-buffer flip-discard swapchain per
window, and one RTV heap partitioned by stable target slot. The pacing target uses sync interval 1;
followers use sync interval 0 plus `DXGI_PRESENT_DO_NOT_WAIT`. GPU completion uses one shared D3D12
fence. WSI evidence records the per-swapchain frame-latency waitable object and a timed `DwmFlush`
at lifecycle safe points; it does not claim scanout completion.

## Build and diagnostic run

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja -DDUCT_BUILD_LABS=ON
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja `
  --target multi_window_presentation_probe

$exe = '.\build\debug-msvc-ninja\labs\multi_window_presentation_probe\multi_window_presentation_probe.exe'
.\tools\run_with_watchdog.ps1 -- $exe --backend vulkan --windows 4 --frames 120 `
  --run-id dirty-vulkan-4-diagnostic --repo-commit (git rev-parse HEAD) --repo-dirty true
```

Run both backends with `--windows 1`, `2`, and `4`. Useful options are:

- `--recreate-cycles 1..1000`: one visible target-release/window-recreate/Present-before-Show proof,
  followed by hidden target/window retirement cycles. Use at least 100 for the deterministic
  lifetime soak. Separating visible behavior proof from resource churn prevents the probe itself
  from looking like steady-state product flicker.
- `--show-recreate-soak`: also Show every repeated soak window. This is an explicit operator-visible
  churn diagnostic and rapidly flashes the recreated auxiliary window by design; it is not the
  default admission mode.
- `--no-lifecycle`: pacing-only diagnostics. Admission runs must not use this option.
- `--no-validation`: driver diagnostics only. Admission runs must keep validation enabled.
- `--output <directory>`: evidence root; a non-empty run directory is never overwritten.

## Evidence

Each run writes an immutable run directory containing:

- `events.jsonl`: ordered environment, topology, frame, target, first-show, lifecycle, retirement,
  and validation facts;
- `timings.csv`: raw CPU frame, acquire, submit, Present, GPU completion, WSI completion, and drain
  samples in nanoseconds;
- `first-show-target-*.bmp` and `recreated-first-show-target-1.bmp`: GDI desktop captures of the
  composed client surface;
- `vulkan-validation.txt` or `d3d12-debug.txt`: unfiltered backend diagnostics;
- `summary.json`: terminal result and environment-scoped capability decision.

Dirty-tree runs are diagnostic only. An admission baseline must be rerun from a detectable clean
commit, hash the executable and every retained artifact, preserve the exact build/run commands, and
record any hardware matrix gap (for example, no 200% DPI display) as unverified rather than passed.
