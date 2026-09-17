# Startup Handoff Probe Baseline

> **Historical record:** the corresponding `labs/startup_handoff_probe/` lab was deleted on
> 2026-09-16. This document is kept as history only; its commands cannot be run as written.
> The probe's `assets/startup_background.jpg` was not probe glue: it is the original
> `download1.jpg` startup source (2752 x 1536) and now lives at
> `resources/source/design/startup/download1.jpg`.

Status: S1-0 admission passed for one explicit Windows/GPU/runtime combination; this is not Editor
product-path parity

Admission date: 2026-07-20

## Decision

`sdl-hidden` is the only admitted S1-0 reveal mechanism for both Vulkan and D3D12 on the recorded
environment. The proven order is:

```text
Per-Monitor V2 process contract
  -> native 800 x 450 DIP Splash visible and responsive
  -> SDL Workspace created hidden at final 1280 x 720 client/drawable extent
  -> backend surface/swapchain created against the final native window
  -> non-black prepared frame submitted and natively Presented while Workspace is hidden
  -> SDL_ShowWindow + no-activate Z-order request
  -> SDL/Win32 event pump and extent/identity settlement check
  -> first composed frame contains the prepared color
  -> second non-black frame submitted and natively Presented while visible
  -> validation/debug evidence captured
  -> Splash closed, Workspace activation requested, final composed frame captured
```

The lab therefore clears the feasibility gate required before S1-P. It does **not** prove that the
formal Editor can select D3D12, create the correct SDL surface intent, or execute the same handoff.
Those are product-entry obligations of S1-P and later units.

## Real probe path and ownership

| State | Real owner | Hard invariant used for admission |
|---|---|---|
| Process bootstrap | probe executable manifest / `wmain` | Per-Monitor V2 is effective before the first HWND |
| Splash visible | `Win32SplashWindow` worker | 800 x 450 DIP client, topmost/no-activate, caption hit test and move accepted, message response 0 ms |
| Workspace hidden | main thread `SdlWorkspaceWindow` | final 1280 x 720 logical/pixel extent, native and SDL visibility both hidden |
| Backend ready | `VulkanHandoffProbe` or `D3D12HandoffProbe` | real hardware device and final-window surface/swapchain exist; no fallback backend |
| Hidden presented | backend probe | Vulkan native acquire/present results or D3D12 raw HRESULT prove Presented; Workspace remains hidden |
| Reveal settled | main thread SDL/Win32 path | show is no-activate; client, drawable, window/surface, swapchain, and generation remain stable |
| Visible presented | backend probe | a second native Present targets the same identity and exact 1280 x 720 extent |
| Handoff complete | main thread | validation/debug gate passes, Splash closes, focus is requested only after a visible frame exists |

The capture-only Z-order override is evidence instrumentation. It is used only when four HWND
ownership samples show that another top-level window occludes the Workspace. Neither clean admission
needed the override. It is not part of the reveal state machine.

## Admission identity and durable evidence

Both runs came from the same clean, inspectable source and executable:

| Field | Value |
|---|---|
| Source commit | `9a2e3216d8201ad7b0af660b5276d44d03bae9d4` |
| Dirty | `false` for both runs |
| Executable SHA-256 | `6E7BE20AC987EF291690BD2A49964D679BDDEF1730342B37ADAABFDBA6ECB388` |
| Preset | `debug-msvc-vcpkg-ninja`, `DUCT_BUILD_LABS=ON` |
| Archive container | PowerShell 7.6.1 `Compress-Archive -CompressionLevel Optimal`; expanded and hash-verified |
| Background source | `labs/startup_handoff_probe/assets/startup_background.jpg` |
| Background SHA-256 | `ECC6826AA1EB213D0A91320EDFEF6E936ABA008FAAB2EBE1872BFCEC0B2A988E` |
| Background disposition | probe-only; production promotion remains blocked on provenance/license and S1-E asset gates |

| Backend | Clean run ID | UTC | Durable archive | Archive bytes | Archive SHA-256 |
|---|---|---|---|---:|---|
| D3D12 | `s1-0-d3d12-sdl-hidden-20260720T154635Z-9a2e3216d820-admission` | `2026-07-20T15:46:35Z` | [`d3d12-sdl-hidden-admission.zip`](startup-handoff-probe/evidence/9a2e3216d820/d3d12-sdl-hidden-admission.zip) | 1,377,515 | `BE010B4A63054B2738E96A04A9D145BBFA0D01E89D7C0EF1426D838105044C75` |
| Vulkan | `s1-0-vulkan-sdl-hidden-20260720T154642Z-9a2e3216d820-admission` | `2026-07-20T15:46:42Z` | [`vulkan-sdl-hidden-admission.zip`](startup-handoff-probe/evidence/9a2e3216d820/vulkan-sdl-hidden-admission.zip) | 1,382,607 | `16D2E35EBF5508CEDB3FDA7550217605117354069EA5FEC8A7EB3FB5FB76944C` |

Each ZIP contains the nine original run files at archive root. Both archives were expanded after
creation and every expanded file's name, byte count, and SHA-256 was compared with its source run;
the comparisons were exact. The run-local `artifacts.json` is the machine-readable inner ledger.

## Environment fingerprint

| Category | Recorded value |
|---|---|
| Registry product/display version | `Windows 10 Pro`, `25H2` (recorded verbatim; build is authoritative) |
| Windows build | `26200.8457`; process-reported OS version `10.0.26200.0` |
| Windows SDK | `10.0.26100.0` |
| Compiler/language | MSVC `_MSC_VER=1943`, `_MSC_FULL_VER=194334808`, C++20 `_MSVC_LANG=202002` |
| PowerShell | `7.6.1` |
| Monitor topology | 2 monitors; target was primary `2560 x 1440`, work area `2560 x 1392`, 96 DPI, 59 Hz, 32 bpp |
| Splash | 800 x 450 client pixels at 96 DPI, Per-Monitor V2, topmost, no-activate |
| Workspace | 1280 x 720 logical/pixel extent at 96 DPI, Per-Monitor V2 |
| GPU | NVIDIA GeForce RTX 5060 Ti, vendor `4318`, device `11524` |

### D3D12 capability combination

| Field | Recorded value |
|---|---|
| Driver | `32.0.16.1047`; raw high/low `2097152` / `1049623` |
| D3D12 runtime | `C:\Windows\SYSTEM32\d3d12.dll`, `10.0.26100.8328` |
| DXGI runtime | `C:\Windows\SYSTEM32\dxgi.dll`, `10.0.26100.8457` |
| Requested / maximum feature level | `11_0` / `12_2` |
| Swapchain | 3 buffers, `R8G8B8A8_UNORM`, `DXGI_SWAP_EFFECT_FLIP_DISCARD`, flags `0` |
| Present policy | sync interval `1`, flags `0`; tearing capability available but not enabled |
| Diagnostics | D3D12 debug layer and DXGI debug factory enabled |

### Vulkan capability combination

| Field | Recorded value |
|---|---|
| Vulkan SDK environment | `1.4.309.0` |
| Requested / device / loader / header API | `1.3.0` / `1.4.341` / `1.4.341` / `1.4.350` |
| Driver | NVIDIA `610.47`, driver ID `4`, raw version `2559295488` |
| Enabled instance extensions | `VK_KHR_surface`; `VK_KHR_win32_surface`; `VK_EXT_debug_utils` |
| Enabled device extensions | `VK_KHR_swapchain` |
| Enabled layers | `VK_LAYER_KHRONOS_validation` |
| Enabled optional core features | count `0`; the probe requires no optional feature bit or feature-chain struct |
| Queues | graphics family `0`, present family `0` |
| Swapchain | 3 images, format raw `44`, color space raw `0`, FIFO present mode raw `2` |
| Diagnostics | validation enabled; 126 informational messages, 0 warnings, 0 errors |

## Native-result and handoff results

| Gate | D3D12 | Vulkan |
|---|---|---|
| Hidden present | HRESULT `0x0` / exact `S_OK`; Presented; back buffer `0 -> 1` | acquire `VK_SUCCESS`; queue present `VK_SUCCESS`; per-swapchain result `VK_SUCCESS`; queue idle `VK_SUCCESS`; Presented |
| Reveal stability | client/drawable/swapchain extent `1280 x 720`; window/surface, swapchain, generation stable; foreground unchanged | same; surface and swapchain identities and generation stable |
| First composed frame | prepared orange, 561,702 / 921,600 matching pixels (609 permille) | prepared orange, 561,702 / 921,600 matching pixels (609 permille) |
| Visible present | HRESULT `0x0` / exact `S_OK`; Presented; back buffer `1 -> 2` | acquire/present/per-swapchain/queue-idle all `VK_SUCCESS`; Presented |
| Post-show composed frame | visible blue, 561,564 / 921,600 matching pixels (609 permille) | visible blue, 561,564 / 921,600 matching pixels (609 permille) |
| Activated frame | visible blue, 921,564 / 921,600 matching pixels (999 permille) | visible blue, 921,564 / 921,600 matching pixels (999 permille) |
| Capture ownership | 4 / 4 client-corner samples owned by Workspace; no visibility override; foreground preserved | same |
| Debug/validation | 0 messages, 0 corruption, 0 warnings, 0 errors | 126 info, 0 warnings, 0 errors |
| Final focus | Workspace owned foreground | Workspace owned foreground |

The prepared, post-show, and activated BMPs were manually inspected. They show the orange prepared
frame around the still-visible Splash, then the blue post-show frame, then the fully blue activated
Workspace. No black or white Workspace frame appears in the captured state sequence.

## Inner artifact ledger

Paths below are archive-internal. The durable locator is the corresponding ZIP in the admission table.
All BMPs were produced by `win32-gdi-bitblt-v1`; their ownership/match metadata is in `events.jsonl`.

### D3D12 archive

| Path | Bytes | SHA-256 |
|---|---:|---|
| `artifacts.json` | 1,411 | `3BDDD2519301EA02E9D60931FD65658378C2895ABE66D23762D28C6CA48B4D74` |
| `console.log` | 177 | `1149957B6E97AB4E3C98CA9BA39AB34D0365D32651B0523DD01F98B19BDF9925` |
| `d3d12-activated-present.bmp` | 3,686,454 | `4EE6A02053B894826C4C877663A47F30A4C13B678B4AA3848FE327A213949268` |
| `d3d12-debug.log` | 46 | `26B9A5B245EE761D59CF0989A994B61D41F40047690840A0E52BDFCBB258D3E3` |
| `d3d12-post-show-present.bmp` | 3,686,454 | `5DCCEAB0D4A2882BAD417BD753EBB2E2100B99D0C33B82BFFB95B7B8BEFCEDD9` |
| `d3d12-reveal-prepared.bmp` | 3,686,454 | `E8F228809F98AB45591A94E28087EBAE69E1EBA6DAD093CF3F155475857145D6` |
| `events.jsonl` | 6,117 | `71255E1922FD16BD56F891AE1EA14AE90305FF0B0E2ACA5C134FAB8569E8AC9A` |
| `harness.json` | 1,655 | `0B5B8709F942E0CFA980EFF62321ED24B7C14388149B7952A4352A2AABB3D3CB` |
| `summary.json` | 92 | `8BE508BC3E8538C6E077318342A3C04081C0A26C30CB6920E8F4F8AE83CB631E` |

### Vulkan archive

| Path | Bytes | SHA-256 |
|---|---:|---|
| `artifacts.json` | 1,425 | `6A7C2B765C3CBC10B03865400005F8A0A033D56FD726BB5BB4F265CD550AB0D6` |
| `console.log` | 179 | `DC9D50B95A975E97D79845A7BB4EEEEBE9C9C0347743E7FBCFF338C374222618` |
| `events.jsonl` | 39,843 | `18681461328430D5C13C2BA5BD95229FD5EA10B4A5F537B3984B2190937527D9` |
| `harness.json` | 1,658 | `09A64F504CE1368CAEBA022A97BC2F74B200E7822B34A24AED144045D52146A7` |
| `summary.json` | 94 | `3F7DEE9F8E71C22F25C313CF753EDE628CBAB048FB5A0D2654181B2A2AEC9E8D` |
| `vulkan-activated-present.bmp` | 3,686,454 | `4EE6A02053B894826C4C877663A47F30A4C13B678B4AA3848FE327A213949268` |
| `vulkan-post-show-present.bmp` | 3,686,454 | `FA25609551B6D5C7D0D99845666EF03448CB6B9018A442F351F5AD39C096FBFC` |
| `vulkan-reveal-prepared.bmp` | 3,686,454 | `8CDF110CF9131630018D21C7FD6CF6D147E10C869CB088EEBC3079665E6E1EAF` |
| `vulkan-validation.log` | 17,439 | `856A915241F2FE447098AF9DBD1E1C5B692DD8C63B1EB8B61EB786857FFDC864` |

## Replay commands

From the repository root in PowerShell:

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja -DDUCT_BUILD_LABS=ON
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target startup_handoff_probe

.\labs\startup_handoff_probe\run_probe.ps1 `
  -Mode d3d12 -RevealMechanism sdl-hidden `
  -OutputRoot .\build\s1-probe-admission -ObservationMilliseconds 500

.\labs\startup_handoff_probe\run_probe.ps1 `
  -Mode vulkan -RevealMechanism sdl-hidden `
  -OutputRoot .\build\s1-probe-admission -ObservationMilliseconds 500
```

The harness rejects dirty admission runs and every non-`sdl-hidden` admission mechanism. Use
`-AllowDirtyDiagnostic` only for development evidence that will not enter this ledger.

## Non-winning mechanisms and limits

- `dwm-cloak`, `offscreen-visible`, and `layered-alpha` were explored only as Vulkan dirty-tree
  diagnostics. None is admitted or enabled in production. The documented SDL hidden path already
  passed both backends, so adding a second platform-private reveal contract would add risk without
  solving an observed requirement.
- Desktop BitBlt without HWND ownership sampling was rejected as an evidence method because a
  foreground application can be captured in place of the Workspace. The retained capture path
  samples four client corners and, only when necessary, applies a reversible no-activate Z-order
  override solely for capture.
- Final focus acquisition remains a post-visible request. Windows foreground-stealing policy may
  deny it; that is recorded as a warning, never rewritten as a failed Present or hidden rollback.
- This baseline certifies only the exact OS, driver, SDK/runtime, GPU, display, and presentation
  policy recorded above. Rerun S1-0 after any material change to those inputs.
- The lab directly creates backend resources. It does not satisfy S1-P's config -> window surface
  intent -> formal Application backend-selection gate and cannot be cited as product parity.

S1-0 is closed by this baseline. The next executable unit is S1-P.
