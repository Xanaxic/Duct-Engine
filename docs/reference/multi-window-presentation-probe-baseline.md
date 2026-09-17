# Multi-Window Presentation Probe Baseline

> **Historical record:** the corresponding `labs/multi_window_presentation_probe/` lab was deleted
> on 2026-09-16. This document is kept as history only; its commands cannot be run as written.

Status: M1-0 feasibility admission passed for one explicit Windows/GPU/runtime combination;
mixed-DPI, mixed-refresh, other-driver, and product-path parity remain unverified

Admission date: 2026-07-21 (Asia/Shanghai); run timestamps below are UTC

## Decision

The recorded environment admits the M1 production direction:

```text
one Platform
  -> N native windows
one graphics device / queue
  -> N presentation targets
one product frame
  -> one command buffer/list
  -> exactly one graphics submission
  -> target-local acquire / Present outcomes
```

Both Vulkan and D3D12 drove 1, 2, and 4 visible windows without an approximately N-times refresh
stall. The four-window steady CPU-frame median was slightly lower than the one-window median on both
backends:

| Backend | 1 window median | 2 windows median | 4 windows median | 4 / 1 ratio |
|---|---:|---:|---:|---:|
| D3D12 | 16.430 ms | 16.305 ms | 16.259 ms | 0.990 |
| Vulkan | 16.359 ms | 16.367 ms | 16.223 ms | 0.992 |

Every recorded batch had `graphicsSubmissionCount=1`. In the injected follower-unavailable frame,
all earlier targets remained Presented while only the last follower became unavailable. Both
backends completed 100 auxiliary target/window release-and-recreate cycles with target resources
released before the native window, validation/debug issue count zero, and the main window still
live.

The admitted backend policy for this environment is:

- Vulkan: FIFO primary/fallback pacing acquire, timeout-zero follower acquire, one command buffer,
  one `vkQueueSubmit`, one multi-swapchain `vkQueuePresentKHR`, `pResults` per swapchain, and
  `VK_EXT_swapchain_maintenance1` present fences for destruction-safe retirement. Present wait
  semaphores are indexed by acquired swapchain image, following the Khronos
  [swapchain semaphore reuse guidance](https://docs.vulkan.org/guide/latest/swapchain_semaphore_reuse.html).
- D3D12: one direct queue/list execution, primary sync interval 1, followers sync interval 0 plus
  `DXGI_PRESENT_DO_NOT_WAIT`, one shared graphics fence, and target-local DXGI HRESULTs.
- Repeated resource soak is hidden by default. One recreated target is shown only after a successful
  hidden Present; the remaining 99 cycles do not call native Show. `--show-recreate-soak` is an
  explicit flashing diagnostic and is not an admission mode.

This closes the native feasibility gate and unlocks M1-A. It does **not** implement or certify the
production Platform registry, RHI v3, Application routing, ImGui viewports, or Editor UI.

## Real probe path and ownership

| State | Real owner | Admission invariant |
|---|---|---|
| Process bootstrap | executable manifest / `wmain` | Per-Monitor V2 is effective before the first probe window |
| Native windows | `ProbeWindow` on the main thread | 1/2/4 SDL windows begin hidden; Vulkan intent is set only for Vulkan windows |
| Backend selection | probe CLI / backend factory | exactly the requested Vulkan or D3D12 backend; no fallback backend |
| Global rendering resources | backend probe | one hardware device, one graphics queue, one command buffer/list, one graphics progress primitive |
| Presentation targets | backend target slots | one surface/swapchain and target-local state per live window |
| Hidden prepared frame | backend `PresentFrame` | all available targets recorded together and submitted exactly once before native Show |
| First Show | main-thread lifecycle | show is no-activate; pixel extent remains stable; first composed capture matches the prepared non-empty color |
| Steady frame | backend `PresentFrame` | primary may pace; follower acquire/Present is nonblocking or bounded; target outcomes remain local |
| Target retirement | backend `ReleaseTarget` / `ResizeTarget` | graphics completion and WSI evidence precede swapchain/surface release |
| Native destruction | `ProbeWindow` | target resources are already released; main remains live when an auxiliary window closes |
| Final shutdown | main thread | all targets release before windows; backend/device teardown completes before SDL quit |

## Admission identity and evidence location

All six runs came from the same clean, inspectable source and executable:

| Field | Value |
|---|---|
| Source commit | `f7ebf81f6b7903edf0d967c55e136b44d322791d` |
| Dirty | `false` for all runs |
| Executable | `build/debug-msvc-ninja/labs/multi_window_presentation_probe/multi_window_presentation_probe.exe` |
| Executable bytes | 947,712 |
| Executable SHA-256 | `DF42D754CC5F8383495EB97363016E6CD95CA9D3964256E26A846F8DA33EEE02` |
| Configure preset/options | `debug-msvc-vcpkg-ninja`, `DUCT_BUILD_LABS=ON` |
| Build target | `multi_window_presentation_probe` |
| Compiler | MSVC 19.43.34808.0; `_MSC_VER=1943`; `_MSC_FULL_VER=194334808`; `_MSVC_LANG=202002` |
| Windows SDK | `10.0.26100.0` |
| CMake / Ninja / PowerShell | 4.3.2 / 1.13.2 / 7.6.1 |
| Raw evidence root | `build/m1-probe-admission/f7ebf81f/<run-id>/` |

The raw run directories are repo-relative, immutable probe outputs but are intentionally not tracked
source. The complete per-file SHA-256 ledger below detects reconstruction or transfer drift. A clean
operation that removes `build/` removes the local raw evidence; rerun the commands in this document
to reproduce it.

| Backend | Windows | Recreate cycles | Clean run ID | UTC | Result |
|---|---:|---:|---|---|---|
| Vulkan | 1 | 1 | `20260721-admission-f7ebf81f-vulkan-w1-f120-c1-hidden` | `2026-07-20T19:12:23Z` | passed |
| Vulkan | 2 | 100 | `20260721-admission-f7ebf81f-vulkan-w2-f120-c100-hidden` | `2026-07-20T19:12:26Z` | passed |
| Vulkan | 4 | 1 | `20260721-admission-f7ebf81f-vulkan-w4-f120-c1-hidden` | `2026-07-20T19:12:35Z` | passed |
| D3D12 | 1 | 1 | `20260721-admission-f7ebf81f-d3d12-w1-f120-c1-hidden` | `2026-07-20T19:12:40Z` | passed |
| D3D12 | 2 | 100 | `20260721-admission-f7ebf81f-d3d12-w2-f120-c100-hidden` | `2026-07-20T19:12:43Z` | passed |
| D3D12 | 4 | 1 | `20260721-admission-f7ebf81f-d3d12-w4-f120-c1-hidden` | `2026-07-20T19:12:49Z` | passed |

## Environment fingerprint

| Category | Recorded value |
|---|---|
| Registry product/display version | `Windows 10 Pro`, `25H2` (recorded verbatim; build is authoritative) |
| Windows build | registry `26200.8457`; process `10.0.26200` |
| Process | x64, Per-Monitor V2, system DPI 96 |
| GPU | NVIDIA GeForce RTX 5060 Ti, vendor `0x10DE`, device `0x2D04` |
| Display 0 | `Mi Monitor`, `(0,0)`, `2560x1440`, scale 1.0, 59.950001 Hz |
| Display 1 | `X3 DP`, `(2560,-371)`, `1080x1920`, scale 1.0, 60.000000 Hz |
| Topology proof | two displays, negative desktop coordinate present, cross-monitor movement succeeded |

Both connected displays were 100% scale and effectively 60 Hz. Therefore 150%/200% DPI and a
meaningfully different refresh-rate pair are **unverified**, not passed.

### D3D12 capability combination

| Field | Recorded value |
|---|---|
| Driver | raw high/low `2097152` / `1049623` |
| D3D12 runtime | `C:\Windows\SYSTEM32\d3d12.dll`, `10.0.26100.8328` |
| DXGI runtime | `C:\Windows\SYSTEM32\dxgi.dll`, `10.0.26100.8457` |
| Requested / maximum feature level | `11_0` / `12_2` |
| Swapchain | 3 buffers, `R8G8B8A8_UNORM`, `FLIP_DISCARD`, flags `0x40` |
| Present policy | primary sync 1; followers sync 0 + `DO_NOT_WAIT`; tearing supported but not requested |
| WSI observation | per-swapchain frame-latency waitable object plus `DwmFlush` at lifecycle safe points |
| Diagnostics | D3D12 debug layer and DXGI debug queue enabled |

### Vulkan capability combination

| Field | Recorded value |
|---|---|
| Device / loader / header API | 1.4.341 / 1.4.341 / 1.4.350; probe minimum is Vulkan 1.3 |
| Driver | NVIDIA `610.47`, driver ID `4`, raw version `2559295488` |
| Queue | family `0`, graphics and presentation support for every live surface |
| Swapchain | `VK_FORMAT_B8G8R8A8_UNORM`, color space `0`, FIFO |
| Enabled instance extensions | `VK_KHR_surface`; `VK_KHR_win32_surface`; `VK_KHR_get_surface_capabilities2`; `VK_EXT_surface_maintenance1`; `VK_EXT_debug_utils` |
| Enabled device extensions | `VK_KHR_swapchain`; `VK_EXT_swapchain_maintenance1` |
| Present wait reuse | one binary semaphore per swapchain image, selected by acquired image index |
| Retirement capability | per-present fences available; destruction-safe, explicitly not called scanout completion |
| Diagnostics | `VK_LAYER_KHRONOS_validation`; 126 info messages, 0 warning/error issues |

## Timing method

The tables use only rows with `phase=steady`; the explicit injected-unavailable frame is excluded
from the multi-window steady distribution. Values are raw wall-clock durations from `timings.csv`.
Median uses the standard midpoint definition; p95 uses nearest rank `ceil(0.95 * N)`. Entries are
`median / p95 / max` in milliseconds, rounded to three decimals with midpoint values rounded away
from zero.

The Vulkan Present duration is one multi-swapchain call attached to each participating target row;
it must not be summed across targets. D3D12 records each target's separate `Present` duration.

### CPU pacing

| Backend | Windows | N | CPU frame median / p95 / max | 4-window p95 vs 1-window p95 |
|---|---:|---:|---:|---:|
| D3D12 | 1 | 120 | 16.430 / 16.490 / 16.521 | — |
| D3D12 | 2 | 119 | 16.305 / 16.424 / 16.461 | — |
| D3D12 | 4 | 119 | 16.259 / 16.331 / 19.907 | 0.990x |
| Vulkan | 1 | 120 | 16.359 / 16.656 / 50.240 | — |
| Vulkan | 2 | 119 | 16.367 / 16.577 / 84.356 | — |
| Vulkan | 4 | 119 | 16.223 / 16.446 / 49.891 | 0.987x |

The isolated Vulkan maxima are outliers in GPU-completion wait, not monotonic window-count scaling.
Median and p95 are the admission measures; neither backend shows a 2x/4x refresh stall.

### Backend operation timings

| Backend | Windows | Acquire | Submit | Present | GPU completion | WSI completion |
|---|---:|---:|---:|---:|---:|---:|
| D3D12 | 1 | 0.001 / 0.002 / 0.003 | 0.093 / 0.132 / 0.283 | 0.211 / 0.268 / 0.796 | 0.006 / 0.008 / 0.014 | 15.995 / 16.128 / 16.186 |
| D3D12 | 2 | 0.001 / 0.002 / 0.003 | 0.130 / 0.205 / 0.305 | 0.213 / 0.401 / 0.872 | 0.095 / 0.219 / 13.169 | 15.432 / 15.734 / 15.810 |
| D3D12 | 4 | 0.000 / 0.002 / 0.003 | 0.146 / 0.183 / 0.221 | 0.212 / 0.341 / 1.397 | 0.080 / 0.159 / 18.504 | 14.930 / 15.201 / 15.395 |
| Vulkan | 1 | 0.023 / 0.032 / 0.061 | 0.074 / 0.135 / 0.220 | 0.065 / 0.099 / 0.187 | 16.008 / 16.332 / 49.924 | 0.028 / 0.048 / 0.162 |
| Vulkan | 2 | 0.009 / 0.022 / 0.055 | 0.074 / 0.132 / 0.226 | 0.083 / 0.167 / 0.211 | 16.024 / 16.361 / 83.931 | 0.025 / 0.070 / 0.193 |
| Vulkan | 4 | 0.007 / 0.026 / 0.129 | 0.105 / 0.184 / 0.252 | 0.146 / 0.256 / 0.316 | 15.676 / 15.957 / 49.339 | 0.042 / 0.111 / 0.230 |

## Failure locality, lifecycle, and first-show evidence

| Gate | D3D12 | Vulkan |
|---|---|---|
| Last-follower injection, 2 windows | target 0 `S_OK`; target 1 injected `DXGI_ERROR_WAS_STILL_DRAWING`; one submit | target 0 `VK_SUCCESS`; target 1 injected `VK_NOT_READY`; one submit |
| Last-follower injection, 4 windows | targets 0-2 `S_OK`; target 3 unavailable; one submit | targets 0-2 `VK_SUCCESS`; target 3 unavailable; one submit |
| Auxiliary resize/minimize/restore | passed; sibling target remained live | passed; sibling target remained live |
| Primary minimized + auxiliary visible | auxiliary continued to Present | auxiliary continued to Present using fallback pacing target |
| Covered/occlusion exercise | batch continued without global failure | batch continued without global failure |
| Cross-monitor move | display identity 2, position `(2592,-339)`, negative-coordinate path passed | same |
| Auxiliary close | target retired before window; main remained live | same |
| 100 recreates | one visible proof + 99 hidden cycles; completed | one visible proof + 99 hidden cycles; completed |
| Final teardown | all targets before windows; backend before SDL quit | same |
| Debug/validation | 0 issues; two exact mirrored live-device report messages retained raw and excluded | 0 warning/error issues |

Every captured first-show client had stable `640x360` pre/post extent, matched its prepared color at
999 permille, was neither black nor white, and preserved foreground activation. The recreated
target-1 capture also matched at 999 permille on both backends. The retained Vulkan and D3D12
target-0, target-3, and recreated target-1 BMPs were manually inspected and contain the expected
solid orange, purple, and blue client images with only the native rounded corner pixels outside the
client color.

The captures prove the settled first composed state after hidden Present and native Show. No
black/white state was observed in the retained sequence. This run did not retain a high-speed video,
so sub-capture-interval compositor transients are not claimed as certified.

## Retirement evidence

| Backend / scenario | Evidence | Median / p95 / max |
|---|---|---:|
| Vulkan, 100-cycle run | 106 target WSI retirements using present fences | 0.004 / 0.009 / 0.012 ms |
| Vulkan, 4-window capability probe | explicit `vkQueueWaitIdle` fallback cost, safe-point only | 0.189 ms |
| D3D12, 100-cycle run | 106 frame-latency + `DwmFlush` WSI retirements | 5.636 / 14.214 / 18.470 ms |
| D3D12, 4-window capability probe | explicit `DwmFlush`, safe-point only | 17.442 ms |

Vulkan `pollReady` was 4/4 in the four-window capability sample. Present fences are recorded as
swapchain-destruction-safe and **not** scanout completion. A device without the complete
surface/swapchain-maintenance extension chain remains conditional: this machine measured the
explicit queue-drain path, but did not emulate an extension-absent driver. No global drain is hidden
in the per-frame path.

D3D12's frame-latency object and `DwmFlush` observations are likewise reported by their real
semantics; the ledger does not relabel them scanout completion. Their refresh-sized cost is confined
to lifecycle safe points.

## Admission matrix

| Requirement | Result | Evidence boundary |
|---|---|---|
| Vulkan/D3D12 1/2/4 visible windows | passed | six clean runs |
| One device/queue and one graphics submit | passed | max batch submission count 1 in all runs |
| No approximately N-times refresh stall | passed | median and p95 tables above |
| Target-local follower unavailable | passed | earlier targets preserved in 2/4-window injected frames |
| Resize/minimize/occlusion/primary-minimized/aux-close | passed | lifecycle events in every 2/4-window run |
| Negative-coordinate cross-monitor move | passed | display 1 at `(2560,-371)`; moved window at `(2592,-339)` |
| 100 release/recreate cycles | passed | both 2-window runs; one visible proof + 99 hidden cycles |
| Present-before-Show non-empty first frame | passed at retained capture points | 999-permille BMP and extent evidence |
| Vulkan/D3D12 diagnostics | passed | validation/debug issue count zero |
| 150%/200% mixed DPI | unverified | both connected displays reported scale 1.0 |
| Meaningfully mixed refresh | unverified | connected displays were 59.95 and 60.00 Hz |
| Driver without Vulkan present-fence capability | unverified/conditional | fallback drain measured on a capable driver, not an extension-absent driver |
| 1000-cycle exploratory soak | not run | 100-cycle deterministic admission gate passed |
| Product Platform/RHI/ImGui/Editor path | not implemented | lab is an isolated leaf; production has no dependency on it |

## Artifact ledger

All paths below are relative to the corresponding run directory under
`build/m1-probe-admission/f7ebf81f/`. BMPs were produced by `win32-gdi-bitblt-v1`; their ownership,
expected color, extent, and pixel-match metadata are in `events.jsonl`.

### `20260721-admission-f7ebf81f-d3d12-w1-f120-c1-hidden`

| Path | Bytes | SHA-256 |
|---|---:|---|
| `d3d12-debug.txt` | 145 | `2F503AFF589EA70BD4AEE65AC66C42444E08065FE6B8C4301444482117C41DC4` |
| `events.jsonl` | 71,014 | `B8FEC6CAE167E512428B531603B8735C9AFF80FB087DF1B1133D6B18C38F6929` |
| `first-show-target-0.bmp` | 921,654 | `EED49E5FDD56C6BB593FD078165BD4D5C031B6CF1B0E323F9709ACCA8183F245` |
| `summary.json` | 412 | `85501F592410FDD996893657744823C99E32C5D0008CBFAFB11781D1F5AD2965` |
| `timings.csv` | 35,967 | `295458324D124F5F1B4A29C80BCD861E64A77CE3F5769DF0A7C8122CA51CF9CF` |

### `20260721-admission-f7ebf81f-d3d12-w2-f120-c100-hidden`

| Path | Bytes | SHA-256 |
|---|---:|---|
| `d3d12-debug.txt` | 145 | `BF50CA695D18EDB9066AC86E619F2FD119B2EABDA35C6220A87EF90467ECEB35` |
| `events.jsonl` | 254,258 | `9FFB4D283F39AA6F1457C640539784FECA656C5026478B6B80D867025E88C3E1` |
| `first-show-target-0.bmp` | 921,654 | `EED49E5FDD56C6BB593FD078165BD4D5C031B6CF1B0E323F9709ACCA8183F245` |
| `first-show-target-1.bmp` | 921,654 | `E9EDDC88AA20EE21E61A8D29501C25D85BAAD31A3F03EBB9FC5F7558818C31B9` |
| `recreated-first-show-target-1.bmp` | 921,654 | `E9EDDC88AA20EE21E61A8D29501C25D85BAAD31A3F03EBB9FC5F7558818C31B9` |
| `summary.json` | 412 | `1736FB55FC759974DDAC974286740D4AB10A82AA9405CBB70EB5D309229B8F7D` |
| `timings.csv` | 117,885 | `C1F5AFB125ADDE59EB26A3F1E9F8198C6BDBE36A7471B2FDF4926B3C77F7CD0C` |

### `20260721-admission-f7ebf81f-d3d12-w4-f120-c1-hidden`

| Path | Bytes | SHA-256 |
|---|---:|---|
| `d3d12-debug.txt` | 145 | `7ADD7EAAD184B53AB6A41C0A8234574BE5EDE8D4B5B1D3EAE327AABCC5A2D43D` |
| `events.jsonl` | 189,124 | `701C2A1ECFA55D44BAA0152ACD9C43A190706EB2E581A9FA6A8677DB8C7CF286` |
| `first-show-target-0.bmp` | 921,654 | `EED49E5FDD56C6BB593FD078165BD4D5C031B6CF1B0E323F9709ACCA8183F245` |
| `first-show-target-1.bmp` | 921,654 | `E9EDDC88AA20EE21E61A8D29501C25D85BAAD31A3F03EBB9FC5F7558818C31B9` |
| `first-show-target-2.bmp` | 921,654 | `13EADB71FB5E8B75A640548E8C9389F3FD027A5B1C59FF2CBE7CF844BBA6EA9A` |
| `first-show-target-3.bmp` | 921,654 | `81125A65F1C8724523DAA835AFBE5DAED1E98DF70E59AC8902F73B64C1611D6B` |
| `recreated-first-show-target-1.bmp` | 921,654 | `E9EDDC88AA20EE21E61A8D29501C25D85BAAD31A3F03EBB9FC5F7558818C31B9` |
| `summary.json` | 412 | `9FB285253E7F560132ED29966F68C5C3EB72B4B2E00503F64B9C91B85B4B1E04` |
| `timings.csv` | 72,053 | `A1028BEB9DCB0754E507B5F21F3957F0C9D93AF8458D76554D1C7DD04E7B2D58` |

### `20260721-admission-f7ebf81f-vulkan-w1-f120-c1-hidden`

| Path | Bytes | SHA-256 |
|---|---:|---|
| `events.jsonl` | 69,710 | `E746A2C86CD90CCDFBD091F70B43007F64C6B546814C44BC8AC4D1C2E7CB1B80` |
| `first-show-target-0.bmp` | 921,654 | `EED49E5FDD56C6BB593FD078165BD4D5C031B6CF1B0E323F9709ACCA8183F245` |
| `summary.json` | 428 | `F208FFD6DCA045089763F40B939D8E34506377EFC969BA09AD780D199067ADCB` |
| `timings.csv` | 34,660 | `E19BADC0458FD9347548737914A64BCF6F9ED55BEE38E9A68A694C1E0E922F60` |
| `vulkan-validation.txt` | 13,895 | `573030ADB270AE888774C2AB98B60E2B067070BA9D4B20E26C4736C371D1B304` |

### `20260721-admission-f7ebf81f-vulkan-w2-f120-c100-hidden`

| Path | Bytes | SHA-256 |
|---|---:|---|
| `events.jsonl` | 248,565 | `BA68E53146437533200BE389A9A936704BA6F262D16E2C8554B3EEA0AF8BDAFC` |
| `first-show-target-0.bmp` | 921,654 | `EED49E5FDD56C6BB593FD078165BD4D5C031B6CF1B0E323F9709ACCA8183F245` |
| `first-show-target-1.bmp` | 921,654 | `E9EDDC88AA20EE21E61A8D29501C25D85BAAD31A3F03EBB9FC5F7558818C31B9` |
| `recreated-first-show-target-1.bmp` | 921,654 | `E9EDDC88AA20EE21E61A8D29501C25D85BAAD31A3F03EBB9FC5F7558818C31B9` |
| `summary.json` | 428 | `5B68AC8EA862196FB5F3B9112641B7C5A858B3013B560CB808B76A80A0626552` |
| `timings.csv` | 112,328 | `835AD481558F61165B065D02E5A8D4AE7328A0A438A4191AF2CD9A17611537B1` |
| `vulkan-validation.txt` | 13,895 | `573030ADB270AE888774C2AB98B60E2B067070BA9D4B20E26C4736C371D1B304` |

### `20260721-admission-f7ebf81f-vulkan-w4-f120-c1-hidden`

| Path | Bytes | SHA-256 |
|---|---:|---|
| `events.jsonl` | 184,510 | `F08377C3425D82BCACCB5148D32C49971484D644F10B7757EDCB23C995CB92F7` |
| `first-show-target-0.bmp` | 921,654 | `EED49E5FDD56C6BB593FD078165BD4D5C031B6CF1B0E323F9709ACCA8183F245` |
| `first-show-target-1.bmp` | 921,654 | `E9EDDC88AA20EE21E61A8D29501C25D85BAAD31A3F03EBB9FC5F7558818C31B9` |
| `first-show-target-2.bmp` | 921,654 | `13EADB71FB5E8B75A640548E8C9389F3FD027A5B1C59FF2CBE7CF844BBA6EA9A` |
| `first-show-target-3.bmp` | 921,654 | `81125A65F1C8724523DAA835AFBE5DAED1E98DF70E59AC8902F73B64C1611D6B` |
| `recreated-first-show-target-1.bmp` | 921,654 | `E9EDDC88AA20EE21E61A8D29501C25D85BAAD31A3F03EBB9FC5F7558818C31B9` |
| `summary.json` | 428 | `D7577CD7902F103C235C89DD3A9CBA9D1D689E0A0DD0C23C7049A7485E75D036` |
| `timings.csv` | 67,483 | `066F708A7362E4EAC715A9987629F4E949812696D73EA0ABCDE1E1CD3DF1D178` |
| `vulkan-validation.txt` | 13,895 | `573030ADB270AE888774C2AB98B60E2B067070BA9D4B20E26C4736C371D1B304` |

## Replay commands

From the repository root in PowerShell:

```powershell
$commit = 'f7ebf81f6b7903edf0d967c55e136b44d322791d'
if ((git rev-parse HEAD).Trim() -ne $commit) { throw "check out the exact M1-0 source commit" }
if ((git status --porcelain).Count -ne 0) { throw "admission requires a clean worktree" }

.\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja -DDUCT_BUILD_LABS=ON
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja `
  --target multi_window_presentation_probe

$exe = '.\build\debug-msvc-ninja\labs\multi_window_presentation_probe\multi_window_presentation_probe.exe'
$output = '.\build\m1-probe-admission\f7ebf81f'

& $exe --backend vulkan --windows 1 --frames 120 --recreate-cycles 1 `
  --output $output --run-id 20260721-admission-f7ebf81f-vulkan-w1-f120-c1-hidden `
  --repo-commit $commit --repo-dirty false
& $exe --backend vulkan --windows 2 --frames 120 --recreate-cycles 100 `
  --output $output --run-id 20260721-admission-f7ebf81f-vulkan-w2-f120-c100-hidden `
  --repo-commit $commit --repo-dirty false
& $exe --backend vulkan --windows 4 --frames 120 --recreate-cycles 1 `
  --output $output --run-id 20260721-admission-f7ebf81f-vulkan-w4-f120-c1-hidden `
  --repo-commit $commit --repo-dirty false

& $exe --backend d3d12 --windows 1 --frames 120 --recreate-cycles 1 `
  --output $output --run-id 20260721-admission-f7ebf81f-d3d12-w1-f120-c1-hidden `
  --repo-commit $commit --repo-dirty false
& $exe --backend d3d12 --windows 2 --frames 120 --recreate-cycles 100 `
  --output $output --run-id 20260721-admission-f7ebf81f-d3d12-w2-f120-c100-hidden `
  --repo-commit $commit --repo-dirty false
& $exe --backend d3d12 --windows 4 --frames 120 --recreate-cycles 1 `
  --output $output --run-id 20260721-admission-f7ebf81f-d3d12-w4-f120-c1-hidden `
  --repo-commit $commit --repo-dirty false
```

The probe refuses to overwrite a non-empty run directory. Admission requires validation enabled,
lifecycle enabled, a clean inspectable commit, and `--repo-dirty false`; `--no-validation`,
`--no-lifecycle`, or `--show-recreate-soak` are diagnostic-only deviations.

## Limits and next unit

- This baseline certifies only the exact OS, GPU, driver, runtime, display topology, and capability
  combination recorded above. Material changes require a new appended environment-scoped run set.
- Both monitors were 100% / approximately 60 Hz. Mixed-DPI and mixed-refresh behavior must be
  certified on suitable hardware before a broad Windows Required-capability claim.
- The Vulkan extension-absent fallback was timed as an explicit safe-point queue drain on this
  capable driver, but an actual driver without present fences remains conditional/unverified.
- Covered-window exercise is a controlled occlusion case; it is not exhaustive Windows compositor,
  remote-desktop, HDR, fullscreen, or monitor-hotplug certification.
- The first-show proof is a solid-color native presentation probe, not ImGui or Editor composition.
- The 100-cycle run proves deterministic target/window churn on this probe. It does not substitute
  for M1's future generational handles, asynchronous retirement tickets, or 1000-cycle exploratory
  product soak.
- No production target includes or links this lab. The lab is evidence for the contract, not a code
  source to copy into `engine/`.

M1-0 is closed for this environment. The next executable unit is M1-A: typed `WindowId`, Platform
window registry, targeted events, close policy, display/DPI queries, and explicit native ownership.
