# Rendering 架构纠正 — 执行记录

- Parent plan: [`docs/plans/render-stack-architecture-convergence-plan.md`](render-stack-architecture-convergence-plan.md)
- Status: **实现完成待独立复核 / implementation complete, pending independent review.** RA-0～RA-6 实现、RA-7 可执行自动闸、正式 Editor 人工视觉均已闭合。独立复核仍未做，因此 **不是**「整体验收完成」。
- 原 RA-7 中断（WSL OOM、半透明哈希不一致）已由后续接手修复并重验；历史失败仍保留在下方，不是当前阻塞。独立复核仍要看真实 diff 与合同，不能把接手者自测当成另一人的独立验收。用户视觉验收：2026-09-08 通过。无 commit。
- This file is a fact record, not a second plan. Batch ids (`RA-0` … `RA-7`) appear only here and in evidence filenames. No commit. ADRs not edited. RF-12+ not started.

## 当前收尾结论（2026-09-08，优先于下方历史状态）

**执行者自测与用户人工视觉已收口，停在「实现完成待独立复核」。** 不要把本状态写成整体验收完成。接手者审查了原执行代码；接手者自己新增的修复由本轮测试验证，不能称为另一个审查者的独立验收。

| 验证面 | 最终证据与边界 |
|---|---|
| Windows CPU | 全量 4024/4024 enabled passed、0 skipped、78 disabled；其后改动的 39 条测试 fixture 均另验通过，其中资源 24 条以 parallel=4 重复 10 轮全部通过。产品代码在全量测试后未变化。 |
| Linux GCC | 完整构建及 shader/include/build-graph 检查通过；unit 3857 条，3830 passed、27 skipped、0 failed；非 GPU integration 26/26。后续资源 fixture 24 条重复 10 轮通过。 |
| Linux Clang | 完整 1260 步构建及 shader/include/build-graph 检查通过；修正 fixture 后 unit 3857 条，3830 passed、27 skipped、0 failed；非 GPU integration 26/26；资源 fixture 24 条重复 10 轮通过。 |
| GPU 与冻结画面 | strict-no-skips 76/76，invocation `20260907T173340Z-a68d18bc`；Vulkan/D3D12 的半透明与 Helmet 四张图均与 RA-0 字节一致。 |
| 架构检查 | include checker、archmap check 通过；相关 Python tests 22 passed；三个生成文件内容一致。完整 `archmap check --generated` 的 git cleanliness 条件仍因禁止提交而不满足，不能记作该命令通过。 |
| WSL 存储 | Ubuntu-24.04 已迁至 `D:\WSL\Ubuntu-24.04`，Linux 构建在其 ext4 中，增量、编译限并行、单链接；C: 空间已恢复。 |
| 人工视觉 | 2026-09-08 用户确认正式 Editor 通过：空场景、有内容、相机、grid、不透明选中与遮挡、resize、场景重载、已有浮动窗口。 |
| 保留项 | 独立复核；没有提交、合并、覆盖 RA-0，也没有实现 Deferred 或 RF-12+。 |

可移交日志（22 个压缩输出流，含失败历史与成功重验）及校验表：
[`ra7-final-validation/log-manifest.json`](evidence/ra7-final-validation/log-manifest.json)。
最终画面对比：[`hash-compare.json`](evidence/ra7-review-final-actuals/hash-compare.json)。
下方的 C: 满盘、Linux 未运行/失败和旧快照描述是按时间保留的历史事实，不是当前阻塞。

## RA-0 — freeze baseline and regression inputs

### 1. Tree identity

| Field | Value |
|---|---|
| Branch | `main` (tracks `origin/main`) |
| HEAD | `edde63b881f0c3d7c258182dfe3682fe06ccf895` |
| HEAD subject | `docs(rendering): update rendering architecture plans and specifications` |
| Plan inspected baseline | `e9269ff7` (plan writing) |
| Working tree at start | clean (`git status --short` empty; no untracked) |
| Working tree at RA-0 end | only this record + `docs/plans/evidence/**` (untracked). No production/test/CMake edits. Unrelated user files were not reset/cleaned. |
| Editor | `duct_editor.exe` was **not** running. No `taskkill`. No LNK1168. |

`git status --short` at start: empty.

`git status --short` at end:

```text
?? docs/plans/evidence/
?? docs/plans/render-stack-architecture-execution-record.md
```

### 2. Machine / preset / backend / driver

| Field | Value |
|---|---|
| Host | Windows 10 10.0.19045 |
| CPU preset | `debug-msvc-vcpkg-ninja` via `.\tools\with_msvc_env.ps1` |
| CPU binary dir | `build/debug-msvc-ninja` |
| GPU configure preset | `debug-msvc-vcpkg-ninja-gpu-assets` (`DUCT_ENABLE_GPU_TESTS=ON`, `DUCT_FETCH_TEST_ASSETS=ON`) |
| GPU binary dir | `build/debug-msvc-ninja-gpu` |
| GPU CTest preset | `debug-gpu` (label filter `gpu`) |
| Generator | Ninja 1.13.2 |
| CMake | 4.3.2 (repo-local vcpkg tools) |
| Compiler | MSVC `cl` 19.50.35729 (x64) |
| GPU | NVIDIA GeForce RTX 2060, driver 596.36 |
| Vulkan adapter (test metadata) | name=`NVIDIA GeForce RTX 2060`, vendorId=4318, deviceId=7944, dedicatedMemoryBytes=6468665344, Discrete GPU |
| D3D12 adapter (test metadata) | same name/ids; dedicatedMemoryBytes=6244270080 |

### 3. CTest inventory

Saved compact inventory:

- `docs/plans/evidence/ra0-ctest-inventory.json`

Full dumps (local, not copied into git):

- CPU: `build/debug-msvc-ninja/ra0-ctest-show-only.json` (4045 entries)
- GPU: `build/debug-msvc-ninja-gpu/ra0-ctest-show-only.json` (79 entries; `debug-gpu` label filter)

CTest names are `duct_add_gtest` + `gtest_discover_tests` with `TEST_PREFIX "<target>::"`. Plan §8.1 CMake target names are not CTest names.

Aggregate CMake targets **cannot** replace actual test targets (confirmed):

- `duct_test_scene_renderer` → custom target depending on `duct_test_scene_renderer_unit`
- `duct_test_render_residency` → custom target depending on `duct_test_gpu_runtime` + `duct_test_render_residency_unit`

Every required §8.1 target has **non-zero** CTest cases:

| Group | Target | Cases (CPU JSON) | Notes |
|---|---|---:|---|
| public contract | `duct_test_render_core` | 31 | |
| public contract | `duct_test_render_runtime` | 9 | |
| public contract | `duct_test_forward_pipeline` | 10 | |
| CPU scene | `duct_test_scene_renderer_unit` | 14 | |
| CPU scene | `duct_test_scene_renderer_visibility` | 4 | |
| CPU scene | `duct_test_render_item_batch` | 3 | |
| CPU scene | `duct_test_culling_system` | 8 | |
| scene inputs | `duct_test_render_camera_system` | 4 | |
| scene inputs | `duct_test_render_lighting_system` | 6 | |
| scene inputs | `duct_test_render_environment_system` | 5 | |
| scene inputs | `duct_test_scene_frame_uniforms` | 5 | |
| assets/GPU prep | `duct_test_material` | 3 | not `duct_test_material_resource` |
| assets/GPU prep | `duct_test_shader` | 13 | |
| assets/GPU prep | `duct_test_render_residency_unit` | 16 | |
| post/overlay | `duct_test_postprocess` | 29 | |
| post/overlay | `duct_test_analytic_grid_overlay` | 4 | |
| post/overlay | `duct_test_editor_selection_outline` | 7 | |
| application/editor | `duct_test_application_render_path` | 41 | |
| application/editor | `duct_test_editor_viewport_camera` | 9 | |
| application/editor | `duct_test_editor_viewport_picker` | 31 | |
| application/editor | `duct_test_editor_viewport_input_router` | 16 | |
| Vulkan product | `duct_test_forward_transparency` | 1 | DISABLED in CPU preset; enabled in `debug-gpu` |
| Vulkan product | `duct_test_gpu_real_model_e2e` | 1 | same |
| Vulkan product | `duct_test_forward_real_model_golden` | 1 | same |
| Vulkan product | `duct_test_scene_renderer_integration` | 1 | same; no viewport PPM |
| Vulkan product | `duct_test_scene_renderer_e2e` | 1 | same; no viewport PPM |
| D3D12 product | `duct_test_d3d12_forward_pipeline` | 1 | same |
| D3D12 product | `duct_test_d3d12_real_model_e2e` | 1 | same |

Missing §8.1 targets: **none**.

`duct_test_scene_renderer_e2e` / `duct_test_scene_renderer_integration` are GPU product-path smoke without `actual/viewport.ppm`. Product Forward actuals already come from `duct_test_forward_transparency`, `duct_test_forward_real_model_golden`, `duct_test_d3d12_forward_pipeline`, and `duct_test_d3d12_real_model_e2e`. **No new capture hook and no new renderer were added.**

### 4. Commands actually run

Working directory: `D:\project\Duct Engine`. Watchdog logs live under `build/watchdog-logs/` (local; not copied into git).

| # | Command | Exit | Log / dump |
|---|---|---:|---|
| 1 | `git status --short`; `git rev-parse HEAD`; `git branch --show-current` | 0 | (stdout only; tree clean, HEAD `edde63b8`) |
| 2 | `.\tools\run_with_watchdog.ps1 -TimeoutSeconds 600 -IdleTimeoutSeconds 180 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja` | 0 | `build/watchdog-logs/20260907-163349-with_msvc_env.out.log` |
| 3 | `.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --show-only=json-v1` | 0 | `build/debug-msvc-ninja/ra0-ctest-show-only.json` |
| 4 | `.\tools\run_with_watchdog.ps1 -TimeoutSeconds 1800 -IdleTimeoutSeconds 300 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target` (all 21 CPU §8.1 targets) | 0 | `build/watchdog-logs/20260907-163608-with_msvc_env.out.log` |
| 5 | `.\tools\run_with_watchdog.ps1 ... ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R '^(duct_test_... )(::|$)'` | 0 | `build/watchdog-logs/20260907-164035-with_msvc_env.out.log` — **268/268 passed**, 0 failed, 17.51s |
| 6 | `.\tools\run_with_watchdog.ps1 ... cmake --preset debug-msvc-vcpkg-ninja-gpu-assets` | 0 | `build/watchdog-logs/20260907-164114-with_msvc_env.out.log` |
| 7 | `.\tools\run_with_watchdog.ps1 -IdleTimeoutSeconds 600 -TimeoutSeconds 1800 -- ... cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_fetch_gltf_samples` | 0 | `build/watchdog-logs/20260907-164217-with_msvc_env.out.log` — fetched Box + DamagedHelmet |
| 8 | `.\tools\run_with_watchdog.ps1 -TimeoutSeconds 1800 -IdleTimeoutSeconds 300 -- ... cmake --build --preset debug-msvc-vcpkg-ninja-gpu` | **124** | `build/watchdog-logs/20260907-164623-with_msvc_env.out.log` — watchdog **timeout after 31:06** while linking (~1053/1130). Not a compile error. Process tree stopped. |
| 9 | Same GPU build resumed: `-TimeoutSeconds 3600 -IdleTimeoutSeconds 600` | 0 | `build/watchdog-logs/20260907-172947-with_msvc_env.out.log` — remaining 78 link steps completed |
| 10 | `.\tools\with_msvc_env.ps1 ctest --preset debug-gpu --show-only=json-v1` | 0 | `build/debug-msvc-ninja-gpu/ra0-ctest-show-only.json` |
| 11 | `.\tools\run_with_watchdog.ps1 -TimeoutSeconds 3600 -IdleTimeoutSeconds 600 -- python tools/ci/run_gpu_rendering_gate.py --preset debug-gpu --manifest tools/ci/rendering_gpu_gate_manifest.json --strict-no-skips` | 0 | `build/watchdog-logs/20260907-174413-python.out.log` — **passed 76 CTest case(s)**, `strictNoSkips=true` |

CPU failures: **none**. GPU gate failures: **none**. Existing-failure baseline is empty on this machine at `edde63b8`.

### 5. Unrun items and why

| Item | Why unrun |
|---|---|
| `.\tools\run_wsl_linux_verification.ps1 -Compiler both` | RA-7 final gate, not RA-0. Environment not exercised this batch. |
| `archmap check/generate` / `python tools/check_include_boundaries.py` | No architecture/CMake/include changes in RA-0. |
| Editor official Workspace **human** visual sign-off | Executor cannot fill user visual acceptance. Checklist below is unchecked. |
| GPU timestamps / persistent-vs-transient memory peaks | Existing tools do not provide them on this path; recorded as **unmeasured**. Not substituted with CPU wall time. |
| Pixel-diff vs checked-in expected PPM | Product Forward tests do not have checked-in expected images. See §7. |

### 6. Frozen regression inputs

#### Assets

- glTF samples manifest: `tests/data/gltf_samples_manifest.json`
  - repo: `KhronosGroup/glTF-Sample-Assets`
  - commit: `8ea0867004bd62e22abc5a80fc827f5e734a3833`
  - DamagedHelmet path: `Models/DamagedHelmet/glTF-Binary/DamagedHelmet.glb`
  - manifest sha256: `a1e3b04de97b11de564ce6e53b95f02954a297f0008183ac63a4f5974f6b32d8`
  - fetched file sha256: `A1E3B04DE97B11DE564CE6E53B95F02954A297F0008183AC63A4F5974F6B32D8` (match)
- Default environment: `resources/engine/kiara_1_dawn.ductenv`
  - AssetId `kDefaultEnvironmentAssetId` in `engine/rendering/scene_renderer/builtin_assets.h`
  - VFS path `/engine/kiara_1_dawn.ductenv`
  - meta: baker `ductenv-cpu-ibl-v2`, format DENV v1 RGBA16F, env 512×10 mips, irradiance 32, prefilter 256×9, output_sha256 `e36d634da521f2aae0c6ab896dbfc4e8d0e0e9877707db36d9316de8d196646e`
  - source: Poly Haven `kiara_1_dawn`, CC0

#### Shader package

- Manifest: `shaders/shader_packages.ductshader` (`version|1`)
- Forward PBR: `scene_renderer.forward` / variant `standard_pbr` / major.minor **1.1** / entry `main`
  - SPIR-V compiler tag `glslang-committed-spirv-v1`
  - DXIL compiler tag `dxc-1.9.0.5180`
- Skybox: `scene_renderer.skybox` / `default` / 1.1
- Tonemap: `postprocess.tonemap` / `default` / 1.1
- Selection mask/outline: `render_overlay.editor_selection_mask` and `render_overlay.editor_selection_outline` / `default` / 1.0
- Grid: `render_overlay.analytic_grid` / `default` / 1.3

Package resource row names `Material|OcclusionTexture|4` at fragment binding 4. GLSL/HLSL shaders bind **emissive** at that slot (`emissiveTexture` / `t4, space1`). Recorded as a naming mismatch; runtime shaders use emissive. Not “corrected”.

#### Camera / extent / exposure / time / seed

Product Forward **transparency** capture (`tests/integration/rendering/test_forward_transparency.cpp`):

- extent 128×128 (`kCaptureWidth` / `kCaptureHeight`)
- output `RuntimeViewportOutput::ViewportTexture`
- camera: external `SceneCameraView`, position `(0,0,5)`, ortho `(-1,1,-1,1)` near 0.1 far 20
- environment policy `AllowNoEnvironment`
- tonemap exposure **1.0** (`ForwardFrameTargetManager` `tonemapDesc.exposure = 1.0F`)
- no frame time uniform, no RNG seed

Product Forward **real-model** capture (`tests/integration/rendering/test_gpu_real_model_e2e.cpp` with `DUCT_FORWARD_REAL_MODEL_GOLDEN`):

- extent 160×160 (`kRealModelCaptureWidth` / `kRealModelCaptureHeight`)
- output ViewportTexture, format must be `R8G8B8A8_UNorm` or capture fails
- mesh translated by `-boundsCenter`; camera at `(0,0, boundsRadius * 3.25)`
- `CameraComponent` defaults otherwise: perspective, `fovY = π/4`, near 0.1, far `max(100, cameraDistance + boundsRadius * 8)`
- `SceneViewport` aspect `16/9`
- light: directionTowardLight `(0.35, 0.8, 0.45)`, intensity 4.0, ambient 0.12
- active environment = `kDefaultEnvironmentAssetId` (skybox drawn on this path)
- expected visible entities = 1
- no animation time / seed

Editor official Workspace (for later human compare; not captured this batch):

- camera default `EditorViewportCameraState`: position `(0, 2, -6)`, yaw/pitch 0, horizontal FOV 90°, near 0.1, far 1000 (`engine/ui/editor_framework/editor_viewport_camera_tuning.h`)
- create options: ViewportTexture, no sample bootstrap, external camera, `AllowNoEnvironment`, `preserveSceneDepth=true`
- one-shot create: `SetClearColor({0.045, 0.048, 0.052, 1})`, `SetEnvironmentOverride({kDefaultEnvironmentAssetId, drawSkybox=false})`

### 7. Image compare contract (existing goldens)

Existing product Forward “golden” tests are **semantic sampled predicates**, not checked-in expected-PPM pixel diffs.

| Test | Comparison kind | Has `actual/viewport.ppm` | Has `expected/*.ppm` |
|---|---|---|---|
| `duct_test_forward_transparency` | `semantic-sampled-rgba8` | yes (when GPU gate env set) | no |
| `duct_test_d3d12_forward_pipeline` | same source/predicates | yes | no |
| `duct_test_forward_real_model_golden` | `semantic-real-model-rgba8` | yes | no |
| `duct_test_d3d12_real_model_e2e` | same | yes | no |
| `duct_test_vulkan_rendering_golden` | exact-byte clear smoke | actual+expected+diff | yes, but **not** product Forward |

RA-7 before/after image compare must use these RA-0 actual PPMs, not invent a checked-in expected image after the fact.

On this machine, Vulkan and D3D12 product Forward PPMs were **byte-identical** (same SHA-256). That is an observation, not a future tolerance contract.

### 8. Product Forward actual images

GPU gate invocation: `build/debug-msvc-ninja-gpu/gpu-rendering-artifacts/invocations/20260907T094415Z-4a67f936`  
Copied baseline (small PPMs, kept in git):

| Backend | Scenario | Evidence dir | SHA-256 of `viewport.ppm` |
|---|---|---|---|
| Vulkan | transparency 128×128 | `docs/plans/evidence/ra0-actuals/vulkan-forward-transparency/` | `535BD4EDDA6237F7F07401AFD0DE6729581B4FC3F2A2F8FAA3B584F8A06CADEE` |
| Vulkan | DamagedHelmet 160×160 | `docs/plans/evidence/ra0-actuals/vulkan-forward-real-model/` | `A6D99383481590FCB4AFB5B97DE232537B18EA0694CDA6F88ABED9F58E432109` |
| D3D12 | transparency 128×128 | `docs/plans/evidence/ra0-actuals/d3d12-forward-transparency/` | `535BD4ED...` (identical to Vulkan transparency) |
| D3D12 | DamagedHelmet 160×160 | `docs/plans/evidence/ra0-actuals/d3d12-forward-real-model/` | `A6D99383...` (identical to Vulkan real-model) |

Observed semantic samples (also in `comparison.json`):

- Transparency overlap `(32,64)`: rgba `(100, 160, 5, 255)` on both backends
- Transparency depth-blocked `(96,64)`: rgba `(0, 0, 205, 255)` on both backends
- Real-model: `minimumBorderAlpha=255`, `maxBorderRange=538`, `centerVsSkybox=310.236354`, `centerLuma=148.460400`

Could-not-capture: **none** for required Vulkan/D3D12 product Forward actuals.

### 9. Color / alpha / depth / transparency / selection facts

Recorded from current code/shaders/tests. Not adjusted to match the architecture SVG.

#### Color attachments and transfer

| Resource | Format | Owner / evidence |
|---|---|---|
| SceneColor | `R16G16B16A16_SFloat` | `kForwardSceneColorFormat` in `engine/rendering/pipelines/forward/forward_frame_target_manager.h` |
| ViewportColor (Editor / ViewportTexture tests) | `R8G8B8A8_UNorm` (**not** sRGB) | `kForwardViewportColorFormat` same header; real-model capture asserts this format |
| SceneDepth | device preferred depth, policy `D32_SFloat` then `D16_UNorm` | `engine/rendering/rhi/rhi_depth_format.h` `kPreferredDepthFormats`; D3D12 `GetPreferredDepthFormat()` returns `D32_SFloat`; Vulkan `SelectDepthFormat` probes the same list. This machine’s product path used D32 (selection mask also hardcodes `D32_SFloat`). |
| Depth clear | `1.0`, `LoadOp::Clear` | `traditional_geometry_backend.cpp` scene pass `clearDepth = 1.0F` |
| Depth compare | `CompareOp::Less` | `MakeForwardDrawQueuePipelineState` |
| Vulkan swapchain preference | `B8G8R8A8_SRGB` then `R8G8B8A8_SRGB` + `VK_COLOR_SPACE_SRGB_NONLINEAR_KHR` | `engine/rendering/vulkan/vk_swapchain.cpp` |
| D3D12 swapchain storage | `DXGI_FORMAT_R8G8B8A8_UNORM` with `R8G8B8A8_UNORM_SRGB` RTV | `engine/rendering/d3d12/d3d12_presentation_target.h` |

Tonemap (`shaders/postprocess/tonemap.frag.glsl` / `.hlsl`): `hdr = sceneColor.rgb * exposure`; ACES fitted; `out_color = vec4(ldr, 1.0)`. **No sRGB encode in the shader.** ViewportTexture stores ACES 0–1 into `R8G8B8A8_UNorm`. Swapchain present uses sRGB formats/RTVs. Two different output encodings exist; RA-4 must type them, not silently unify.

Scene shader writes `outColor = vec4(max(color, 0), alpha)` (`shaders/scene_renderer/scene.frag.glsl`). PBR math is linear HDR into SceneColor.

Albedo/emissive texture policy: `ExpectedStandardPBRTextureColorSpace` maps BaseColor and Emissive to `MaterialColorSpace::SRGB`, Normal to `Normal`, MetallicRoughness to `Data`. Test `MaterialContract.StandardPBRColorSpacePolicy` asserts BaseColor/Normal/MetallicRoughness only (not Emissive).

Editor scene clear: `{0.045, 0.048, 0.052, 1}` (`EditorViewportController::BuildPreviewClearColor`). Transparency GPU test records clear `{0,0,0,1}` in a helper path; product runtime uses backend `clearColor`.

#### Alpha and queues

| Authoring `MaterialAlphaMode` | Enum | `RenderQueue` | Pipeline state | Shader |
|---|---:|---|---|---|
| Opaque | 0 | Opaque | depth test+write, blend off | writes alpha, no discard |
| Mask | 1 | AlphaTest | **same as opaque** (depth write, no blend) | `discard` if `alphaParams.y ≈ 1` and `alpha < alphaParams.x` |
| Blend | 2 | Transparent | depth test, **no depth write**, `ColorBlendState::AlphaBlend()` | no discard; blended |

Evidence: `scene_renderer.cpp` alphaMode→queue map; `MakeForwardDrawQueuePipelineState`; `duct_test_forward_pipeline::ForwardRenderPipeline.DrawQueuePipelineStateMatchesTransparencyContract`; `kAlphaModeMask = 1.0` in `scene.frag.glsl`; default `alphaCutoff = 0.5` on `MaterialResource`.

AlphaBlend factors (`rhi_pipeline.h` `ColorBlendState::AlphaBlend()`):

- color: SrcAlpha / OneMinusSrcAlpha / Add
- alpha: One / OneMinusSrcAlpha / Add

Alpha-test draws use the **opaque pipeline object** after skybox in the same `scene_color` pass (`traditional_geometry_backend.cpp` `SetPipeline(impl_->pipeline)` then opaque then alpha-test). Transparent is a separate `scene_transparent` pass.

#### Transparency order

`SortForwardTransparentRenderItems`: camera-space Z from view matrix × world translation; more negative Z is farther (view looks down −Z); sort `lhsDepth < rhsDepth` so farther draws first (back-to-front). Tie-break is stable identity fields. Test: `ForwardRenderPipeline.TransparentSortIsDepthAwareAndDeterministic`. GPU proof: transparency capture predicates (green-over-red overlap, opaque blue blocks blend).

Pass order in the current backend: sky (optional) + opaque + alpha-test in `scene_color` → optional `scene_transparent` → scene-color overlays (grid, selection **mask**) → Tonemap → display-color outline. Sky pipeline keeps default `depthTestEnable=false` / `depthWriteEnable=false` and is drawn **before** opaque.

#### Selection coverage

`SelectEditorSelectionOverlayDraws` keeps only `kind == StaticMesh` **and** `coverage == Opaque`. AlphaTest, Transparent, and non-StaticMesh are skipped. Test: `EditorSelectionOutline.AdapterSelectsOnlyOpaqueStaticMeshDraws`.

Mask formats: selection depth `D32_SFloat`, selection class `R8G8B8A8_UNorm`, class shader writes `(1,0,0,1)`. Outline composite samples scene depth / selection depth / class; visible if neighbor class ≥ 0.5 and `selectionDepth <= sceneDepth + bias`; else occluded. Shader: `shaders/overlays/editor_selection_outline.frag.glsl`. CPU fixture threshold 0.5, bias 0.0005.

Default outline colors in overlay header: visible `{0.96, 0.50, 0.13, 1}`, occluded `{0.35, 0.18, 0.05, 0.42}`. Editor product overrides visible from theme `UiColorRole::SelectionOutline` sRGB8 `(0xF5, 0x80, 0x20)`, occluded = visible × 0.36 with alpha 0.42.

Grid overlay writes SceneColor before tonemap (`AnalyticGridOverlay` rejects post-tonemap phase). Theme: GridMinor `(0x66,0x66,0x66)` alpha 0.40; GridMajor `(0x77,0x77,0x77)` alpha 0.55.

### 10. Revalidated current-structure facts (not changed)

- Real backend: `engine/rendering/pipelines/forward/traditional_geometry_backend.cpp`
- `ForwardRenderPipelineInstance::Extract` ignores extract input and calls `backend_->Tick(runtime_)` (`forward_render_pipeline.cpp`)
- `RenderRuntimeInstance::Create` fills `.capabilities = {}`
- `SceneRenderer::OnUpdate` still calls residency `GetOrUploadTexture` / `GetOrUploadMesh` / `GetOrUploadMaterial`
- `ValidateForwardStandardPBRMaterial` lives in `render_assets/material/standard_pbr_material.cpp` and is consumed by residency/backend as today
- Editor create one-shot `SetClearColor` / `SetEnvironmentOverride` in `editor_render_path.cpp`
- `EditorRenderPath::NotifySubmittedRenderFrameDeviceLost` does **not** call `EndFrame`; success path `ConfirmRenderFrameGpuSubmission` does `EndFrame(serial, true)`

### 11. Editor official Workspace human-reference checklist

Executor cannot sign visual acceptance. Unchecked:

- [ ] Official Workspace, populated/normal scene looks correct (PBR, IBL lighting, no skybox because Editor `drawSkybox=false`, grey-ish clear)
- [ ] Official Workspace, empty scene (clear + grid if enabled, no leftover geometry)
- [ ] Opaque static-mesh selection outline visible
- [ ] Occluded selection outline uses occluded color/alpha
- [ ] Analytic grid present and stable under camera move
- [ ] Viewport resize keeps camera aspect and does not stretch/steal another size

Automated GPU captures above are **not** a substitute for this checklist.

### 12. Plan path / name corrections

Plan §2 uses logical names. Real paths:

| Plan text | Current path |
|---|---|
| `pipelines/forward/forward_render_pipeline.cpp` | `engine/rendering/pipelines/forward/forward_render_pipeline.cpp` |
| `pipelines/forward/traditional_geometry_backend.cpp` | `engine/rendering/pipelines/forward/traditional_geometry_backend.cpp` |
| `scene_renderer/scene_renderer.cpp` | `engine/rendering/scene_renderer/scene_renderer.cpp` |
| `render_runtime/render_runtime_instance.*` | `engine/rendering/render_runtime/render_runtime_instance.*` |
| `render_core/render_pipeline.h` | `engine/rendering/render_core/render_pipeline.h` |
| `render_residency/render_residency_manager.cpp` | `engine/rendering/render_residency/render_residency_manager.cpp` |
| `overlays/editor_selection_outline.*` | `engine/rendering/overlays/editor_selection_outline.*` |

Semantics unchanged; no plan rewrite in RA-0.

### 13. Diff of code/docs besides this record

Production / tests / CMake / ADRs / AGENTS: **no edits**.

Added:

- `docs/plans/render-stack-architecture-execution-record.md` (this file)
- `docs/plans/evidence/ra0-ctest-inventory.json`
- `docs/plans/evidence/ra0-actuals/**` (PPM + metadata copies)

### 14. RA-1 blockers

None from plan §10. Color/depth facts are explicit; required targets have cases; GPU gate passed on this machine.

Operational note for later batches: a full `debug-msvc-vcpkg-ninja-gpu` Ninja link exceeded the 1800s watchdog on this host; use ≥3600s timeout / ≥600s idle, or resume incrementally.

**RA-1 was not started.**

## RA-1 — CPU extract vs GPU prepare split

Status at RA-1 end: **RA-0 complete, RA-1 complete. RA-2 was not started.**

### 1. Entry path

- CPU extract: `scene_renderer::SceneRenderer::OnUpdate()` resolves mesh/material CPU refs and builds `RenderItemBatch`. Ctor is `(World&, ResourceRegistry&, AssetRegistry&)`. No residency member, no `GetOrUpload*`, no fallback GPU textures, no GPU metrics.
- GPU prepare: `render_pipeline_forward::TraditionalGeometryBackend::Tick` runs culling → CPU `OnUpdate()` → one `BeginUploadTransaction` → `BuildForwardDrawCommandsFromRenderItems` (fallback textures + `GetOrUpload*` + `ValidateForwardStandardPBRMaterial` before cache lookup) → environment resolve → `SubmitUploadTransaction` → copies residency metrics into `ForwardPipelineFrameDiagnostics`. Overlay draws publish only after that succeeds. Frame UBO remains a separate `GpuRuntime::UploadBuffer` (same as RA-0).
- Product construct site: `traditional_geometry_backend.cpp` `std::make_unique<scene_renderer::SceneRenderer>(world, resources, assets)`.

### 2. Material-validation split (file:symbol)

| Duty | Owner | Symbol |
|---|---|---|
| Schema / StandardPBR slots / color-space | `resource` / `render-assets` | `resource::ValidateMaterial`; `render_assets::material::ExpectedStandardPBRTextureColorSpace` |
| GPU representation layout | `render_residency` | anonymous `ValidateStandardPBRMaterialGpuLayout` in `render_residency_manager.cpp`, called from `RenderResidencyManager::GetOrUploadMaterial` and `CreateExplicitMaterialEntry` **before** cache lookup |
| Forward support (model, Opaque/Mask/Blend, not double-sided) | Forward | `duct::render_pipeline_forward::ValidateForwardStandardPBRMaterial` in `forward_material_support.cpp`; called from `ResolveForwardMaterial` in `traditional_geometry_backend.cpp` **before** texture resolve / `GetOrUploadMaterial` |

Residency no longer calls Forward policy. Double-sided StandardPBR with valid GPU slots uploads at residency (including second/cache-hit call) and is rejected at Forward prepare even after other materials are already resident.

### 3. Deleted residency coupling

- `duct_scene_renderer` CMake: PRIVATE `duct_render_residency` removed. Sources do not include residency headers.
- `SceneRenderer` ctor / `OnUpdate(transaction)` residency parameter removed.
- GPU counters removed from `scene_renderer::RenderMetrics` (`fallbackTextureUseCount`, `hardGpuErrorCount`, `materialEntryCount`, `materialBindGroupCount`, `materialResidentBytes`, `CaptureMaterialCacheSnapshot`). Combined diagnostics live on `ForwardPipelineFrameDiagnostics`.
- Callers migrated to 3-arg ctor: backend, scene_renderer unit/visibility, scene_renderer e2e, gpu real-model e2e, textured material draw, asset_to_frame e2e.

Generated ArchMap `module-registry.md` still lists `duct_scene_renderer -> duct_render_residency` because `03l-render-assets.md` `cmake_targets` includes both `duct_render_assets` and `duct_render_residency`, and scene-renderer `depends_on` includes `render-assets`. Actual `engine/rendering/scene_renderer/CMakeLists.txt` does not link `duct_render_residency`. `python -m archmap.cli check` / `generate` / `check --generated` were clean; generated MAP/json/registry were not rewritten.

### 4. Commands and exit codes (CPU)

Preset `debug-msvc-vcpkg-ninja` via `.\tools\with_msvc_env.ps1`. Watchdog wrapped.

| Step | Exit |
|---|---:|
| `cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_scene_renderer_unit duct_test_scene_renderer_visibility duct_test_render_item_batch duct_test_culling_system duct_test_material duct_test_shader duct_test_render_residency_unit duct_test_forward_pipeline duct_test_render_runtime` | 0 |
| `ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R '^(duct_test_scene_renderer_unit\|...\|duct_test_render_runtime)(::\|$)'` | 8 (1 fail: `SceneRenderer.ZeroIndexSubmeshFailsHard` expected empty visibility set; extract records `SkippedInvalidResource`. Assertion fixed to that contract.) |
| Rebuild `duct_test_scene_renderer_unit` | 0 |
| Re-run `ctest ... -R '^duct_test_scene_renderer_unit(::\|$)'` | 0 (15/15) |
| `python -m archmap.cli check` | 0 |
| `python -m archmap.cli generate` | 0 |
| `python -m archmap.cli check --generated` | 0 |
| `git diff --check` | 0 |

The other 85 cases in the first OR-regex already passed; only the zero-index visibility assertion was wrong. Full OR-regex was not repeated after that one-target re-run.

Every listed target has ≥1 case.

### 5. Case delta vs RA-0 inventory

| Target | RA-0 | RA-1 | Delta |
|---|---:|---:|---|
| `duct_test_forward_pipeline` | 10 | 13 | +3 prepare/diagnostics/double-sided |
| `duct_test_scene_renderer_unit` | 14 | 15 | −1 GPU upload-fail on extract; +2 CPU extract cases; rename zero-index |
| `duct_test_scene_renderer_visibility` | 4 | 4 | ctor only |
| `duct_test_render_item_batch` | 3 | 3 | unchanged |
| `duct_test_culling_system` | 8 | 8 | unchanged |
| `duct_test_material` | 3 | 3 | unchanged |
| `duct_test_shader` | 13 | 13 | capability tests now call Forward symbol |
| `duct_test_render_residency_unit` | 16 | 18 | −1 combined empty-policy+schema; +3 layout/double-sided |
| `duct_test_render_runtime` | 9 | 9 | unchanged |

Added / renamed (why a wrong impl fails):

- `SceneRenderer.CpuExtractDoesNotRequireGpuServices` — suite no longer links RHI/residency; extract that still uploads cannot link or must fail.
- `SceneRenderer.MissingRequiredTextureFailsExtract` — non-null missing texture is extract hard error, not GPU fallback.
- `SceneRenderer.ZeroIndexSubmeshFailsHard` — renamed from `ZeroIndexSubmeshUploadFailsHard`; still fail-closed (no items, hard resource error).
- Removed `SceneRenderer.FallbackTextureUploadFailureCountsHardGpuError` from extract suite (GPU fail now on prepare).
- `ForwardRenderPipeline.SuccessfulPrepareRecordsCombinedGpuDiagnostics` — GPU counts are not all-zero after a successful Tick.
- `ForwardRenderPipeline.UploadFailureDoesNotPublishOverlayDraws` — `SetFailNextCreateTexture` after a good Tick + new albedo; overlay empty, `hardGpuErrorCount >= 1`.
- `ForwardRenderPipeline.RejectsDoubleSidedAfterResidentMaterialsExist` — schema-valid double-sided StandardPBR; first Tick caches other materials; second Tick with double-sided entity fails. Split constructible without a new `MaterialModelId`.
- `RenderResidencyManager.MaterialGpuLayoutRejectsMismatchedSlots` — residency still rejects illegal GPU layout.
- `RenderResidencyManager.DoubleSidedStandardPBRUploadsWhenGpuLayoutIsValid` — residency accepts double-sided including cache hit.
- `RenderResidencyManager.ExplicitMaterialPolicyRejectsEmptyPolicyKey` — empty policy key still rejected.

Upload-transaction submit count vs pre-split: **unmeasured**. No existing diagnostic counts `SubmitUploadTransaction` on the product Tick independently of the frame UBO `UploadBuffer`. Did not add a profiler.

### 6. GPU targeted results

Reused `build/debug-msvc-ninja-gpu`. Did not rebuild the whole GPU tree. `duct_editor.exe` was not killed.

| Step | Exit |
|---|---:|
| `cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_test_forward_real_model_golden duct_test_d3d12_real_model_e2e duct_test_forward_transparency duct_test_d3d12_forward_pipeline` | 0 |
| `ctest --preset debug-gpu --output-on-failure --no-tests=error -R '^(duct_test_forward_real_model_golden\|duct_test_d3d12_real_model_e2e\|duct_test_forward_transparency\|duct_test_d3d12_forward_pipeline)(::\|$)'` | 0 (4/4) |

Pixel hash vs RA-0: **unmeasured on this invocation**. Direct `ctest` did not write new `viewport.ppm` under `gpu-rendering-artifacts` (RA-0 copies came from `run_gpu_rendering_gate.py`). Semantic predicates of the four tests passed. RA-0 hashes remain the baseline for RA-7.

### 7. Diff scope / leftover TraditionalGeometryBackend

Expected leftover: `TraditionalGeometryBackend` still owns composition, draw conversion, and GPU prepare. No `RenderSceneSource` / `RenderViewRequest`. No `SceneFrameUniforms` rename. No PostChain / ObjectMask / Deferred / Bloom / OVR-009.

Production identifiers: no RA-1 / V2 / Legacy / New / Compat / Temporary in production/test identifiers.

### 8. Deviations

- First CPU OR-regex exited 8; one visibility assertion on zero-index extract was tighter than the fail-closed visibility snapshot (entry is `SkippedInvalidResource`). Fixed; 15/15 on that target.
- Generated cmake graph still names `duct_render_residency` under `duct_scene_renderer` via `03l` dual `cmake_targets`; actual scene_renderer CMake link does not.
- Same-handle Forward cache-hit after in-place mutation of a resident material is not constructible (`MaterialResource` has no double-sided setter). Covered by: residency cache-hit accepts double-sided; Forward Tick rejects a new double-sided material after other GPU materials exist; `ValidateForwardStandardPBRMaterial` is invoked before `GetOrUploadMaterial`.

### 9. Stop conditions

None from plan §10. Algorithms, shader math, asset formats, and pixels were not intentionally changed. GPU semantic tests passed. Pixel hash not recaptured.

### 10. RA-2 blockers

None introduced by RA-1. Extract is CPU-only; prepare is still inside `TraditionalGeometryBackend::Tick`. RA-2 (`RenderSceneSource` / `RenderViewRequest`) was **not started**.

## RA-2 — Scene source + View input contract

### 1. End-to-end product Extract path

Editor (external camera, ViewportTexture):

1. `EditorRenderPath::Create` — `ValidateRenderSetupDesc` **before** `RenderRuntimeInstance::Create`; passes `setupReport.capabilities`.
2. `EditorRenderPath::Tick` — `EditorWorkbench::PrepareScenePreviewFrame` → `BeginSceneFrameAfterLayout` → `SubmitScenePreviewCamera` → `RenderRuntimeInstance::Extract` with `RenderViewRequest` (external `SceneCameraView` value, this-frame extent, `previewClearColor` `{0.045, 0.048, 0.052, 1}`, `previewEnvironment` `kDefaultEnvironmentAssetId` + `drawSkybox=false`).
3. Runtime `Extract` — validate token/input state → `ToCaptureRequest` → `RenderSceneSource::Capture` → `SetFrameSettings(serial, clear)` → `RenderPipelineInstance::Extract`.
4. Source Capture — invalidate → ECS `SceneViewport` aspect **only in ECS mode** → scheduler (`ComputeWorldTransforms` + optional `CameraSystem` + lighting + environment) → convert camera without writing Editor camera into World → candidates → view-local cull → `SceneRenderer::OnUpdate` → CPU env resolve → publish `RenderSceneFrame`.
5. Forward `Tick(serial)` — `ReadFrame(snapshot.serial)` then GPU prepare. Graph callbacks use presentation targets, not World.

Runtime/game (ECS camera, swapchain):

1. `AppSceneRenderPathAdapter::Create` — setup validation first; `capabilities = setupReport.capabilities`.
2. `AppSceneRenderPathAdapter::Tick` — `RenderViewRequest` with `RenderViewEcsCamera`, snapshot output extent, clear `{0,0,0,1}`.
3. `Application` does not call `ComputeWorldTransforms::OnUpdate`; source Capture is the single product CWT run.

File:symbol:

| Step | Symbol |
|---|---|
| Editor create/validate | `EditorRenderPath::Create` (`editor_render_path.cpp`) |
| Editor per-frame request | `EditorRenderPath::Tick` → `RenderRuntimeInstance::Extract` |
| Editor camera/size/clear/env | `EditorViewportController::SubmitSceneCameraView`, `ApplyViewportRenderSize`, `BuildPreviewClearColor`, `BuildPreviewEnvironmentOverride` |
| Game Tick | `AppSceneRenderPathAdapter::Tick` |
| Runtime Extract | `RenderRuntimeInstance::Extract` |
| CPU capture | `RenderSceneSource::Capture` / `ReadFrame` |
| GPU prepare | `TraditionalGeometryBackend::Tick` via `ForwardRenderPipelineInstance::Extract` |
| Device-loss | `EditorRenderPath::NotifySubmittedRenderFrameDeviceLost` / `AppSceneRenderPathAdapter::NotifySubmittedRenderFrameDeviceLost` → `InvalidateFrameInputs` (no `EndFrame(false)`) |

### 2. Deleted / moved

Removed from product APIs (migrated all Editor/runtime/test callers):

- `SetViewportRenderSize`, `SetExternalCameraView`, `SetClearColor`, `SetEnvironmentOverride` and controls equivalents
- `lastAppliedRenderSize_` submit suppression (`EditorViewportController::ApplyViewportRenderSize` returns the size every call)
- `bootstrapSampleScene` from Forward/runtime options (fixture: `tests/shared/rendering/preview_sample_scene.h`)
- Product-path `scene::RenderVisibility` / `CullingFrameState` (view-local `ViewCullingResult` instead)
- Forward World / SceneWorld / CameraSystem / JobSystem / Window borrows (device services + borrowed `RenderSceneSource` only)
- Hardcoded `capabilities = {}` inside `RenderRuntimeInstance::Create` (passes `desc.capabilities`)

`duct_scene_renderer` no longer links `duct_camera`. ECS camera is an `ecs::System*` borrow; product adapters convert `CameraSystem*` at the complete-type call site.

### 3. Input-state machine + device-loss

States: `NoActiveInputs` → `AwaitingInputs` (after successful instance `BeginFrame`) → `Consuming` → `Prepared` / `Failed` → `NoActiveInputs`.

- Illegal/duplicate `BeginFrame` does not clear a still-legal active slot.
- `Extract` only from `AwaitingInputs`; `ValidateToken`; match serial/kind/output/extent/camera mode **before** Capture. Precondition reject does not mutate world or publish.
- Capture failure: no pipeline Extract; `Failed`; `InvalidateFrame`.
- GPU Extract failure: invalidate controls prepared data; `Failed`.
- `BuildFrameGraph` only if `Prepared` same serial.
- `EndFrame` always `InvalidateFrameInputs()`.
- `InvalidateFrameInputs()` is idempotent CPU invalidation of source + controls + slot; does not depend on `activeToken`. Device-loss adapters call it and do **not** call `EndFrame(false)`.

Camera: `variant` ECS vs External. Create-time mode must match the request. External required every frame (no last-view reuse). Editor camera is not written into World `SceneCameraView` / `RenderViewData`. ECS mode still writes `SceneViewport` aspect from this-frame extent.

Environment: scene Valid loads and wins; MultipleActive/NullRef are Capture errors (fallback does not mask); NoEnvironment + fallback loads with `usedFallback` and request `drawSkybox`; NoEnvironment + no fallback publishes NoEnvironment. NoActiveCamera: empty draws legal; environment GPU prep still runs.

### 4. Tests added (why a wrong impl fails)

Host: `duct_test_render_runtime` (RA-0: 9 cases → 26). Also editor same-extent/clear cases in `duct_test_editor_viewport_camera`.

| Case | Wrong impl that fails |
|---|---|
| `ExtractBeforeBeginFrameDoesNotUpdateWorldOrPublish` | Extract without BeginFrame mutates CWT / publishes |
| `ExpiredTokenAndDuplicateExtractDoNotRepublish` | Expired token or second Extract still Captures |
| `DeviceLossInvalidateClearsPublishedFrameWithoutEndFrame` | Device-loss path calls `EndFrame(false)` or leaves `ReadFrame` readable |
| `SameExtentIsCapturedOnConsecutiveFrames` | `lastAppliedRenderSize_` skips the second same-size request |
| `EcsAndExternalCameraAspectDoNotStealEachOther` | External writes `SceneViewport` or ECS ignores this-frame extent |
| `SceneEnvironmentWinsAndErrorIsNotMaskedByFallback` | Fallback hides Valid scene env or MultipleActive |
| `SetupValidationFailureDoesNotCreatePipelineAndReportIsForwarded` | Scene instance created before failed setup, or empty capabilities |
| `ExternalCameraIsRequiredEveryFrame` | Missing request reuses last view |
| `SequentialViewsDoNotLeakVisibilityAndPublishedMatricesStayFrozen` | Next `ReadFrame` shows previous matrices/items; mutate-after-Capture mutates published data |
| `FailedCaptureDoesNotPublishPartialFrame` | `ReadFrame(serial)` succeeds after Capture error |
| `NoActiveCameraAllowsEmptyDrawWithoutMaterialGpuPrep` | Empty camera becomes a hard unused-material error |
| `ProductExtractUpdatesWorldTransformsOnce` | Application+source both flush CWT in one Extract |
| `RejectsMismatchedExtentAndIllegalBeginFramePreservesActiveInputs` | Zero/mismatch extent Consumes, or duplicate BeginFrame clears the slot |
| `PipelineCreateFailureDestroysSourceWithoutReturningInstance` | Provider Create failure still returns an instance |
| `ShutdownClearsPublishedFrameAndRejectsExtract` | Shutdown leaves published frame / Extract still works |
| `RuntimeCMakeDoesNotLinkForwardConcreteTypes` | Runtime library typed as Forward |
| `GraphPassCallbacksDoNotCaptureWorld` | `traditional_geometry_backend.cpp` BeginPass path mentions World/ECS |

RA-1 Forward/scene_renderer/culling tests kept compiling. Integration `test_scene_renderer.cpp` migrated off deleted setters (not in the required GPU four).

### 5. Commands + exit codes

CPU (`debug-msvc-vcpkg-ninja`):

| Step | Exit |
|---|---:|
| `cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_render_runtime duct_test_forward_pipeline duct_test_scene_renderer_unit duct_test_scene_renderer_visibility duct_test_culling_system duct_test_application_render_path duct_test_editor_viewport_camera duct_test_render_camera_system duct_test_render_environment_system` | 0 |
| `ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R '^(those nine)(::\|$)'` | **0 (124/124)** |

Each required target had ≥1 case. vs `docs/plans/evidence/ra0-ctest-inventory.json`: `duct_test_render_runtime` 9→26; other listed targets kept RA-1 cases and stayed green.

GPU (reused `build/debug-msvc-ninja-gpu`; watchdog 1800s/300 idle):

| Step | Exit |
|---|---:|
| `cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_test_forward_real_model_golden duct_test_d3d12_real_model_e2e duct_test_forward_transparency duct_test_d3d12_forward_pipeline` | 0 |
| `ctest --preset debug-gpu --output-on-failure --no-tests=error -R '^(those four)(::\|$)'` | **0 (4/4)** |

First golden/D3D12 real-model runs failed on test wiring (`BindFrameLifecycle` per new lifecycle; then back-pressure). Fixed to one lifecycle bind + GPU retire before the next `BeginFrame`. Not a pixel-predicate miss. `duct_editor.exe` was not killed. No LNK1168.

`python -m archmap.cli check` clean after front-matter: 03c adds `render-core`; 03k adds `pipeline-cache`; scene-renderer does **not** depend on L6 `camera`. `archmap generate` updated `MAP.md` / `architecture.json` / `module-registry.md`. `git diff --check` clean (CRLF warnings only).

### 6. Remaining TraditionalGeometryBackend (expected)

Still owns composition, draw conversion, GPU prepare, sky/tonemap, overlay mesh draws. No `SceneFrameUniforms` rename. No PostChain / ObjectMask / Deferred / Bloom. No RA-3 split.

### 7. Stop conditions

None from plan §10. No schema/product-UI change, no dual-write of `RenderVisibility`, no bootstrap on the product path, no unexplained image fail.

### 8. RA-3

**Not started** at RA-2 close. Implemented in the RA-3 section below.

## RA-3 — Forward composition + domain owners; delete TraditionalGeometryBackend

### 1. Owner files / types and Extract / BuildGraph call chain

| Owner | Type / files | Role |
|---|---|---|
| Composition | `ForwardRenderPipelineInstance` (`forward_render_pipeline.cpp`, `forward_render_pipeline_internal.h`) | Begin/Extract/BuildGraph/End. `BuildGraph` is the only Forward composition entry. |
| Frame lifecycle | `ForwardPipelineFrameState` | Ready → FrameBegun → Extracted → GraphBuilt → Ready/ShutDown. Sub-owners keep only their own resource state. |
| Frame UBO ABI | `ForwardFrameUniforms` (`forward_frame_uniforms.*`) | 192-byte layout; `BuildForwardFrameUniforms`. No `SceneFrameUniforms` alias. |
| Material + frame binding | `ForwardMaterialBindings` (`forward_material_bindings.*`) | Unique owner of frame/material bind-group layouts, frame UBO/bind group, StandardPBR resolve. |
| Environment | `ForwardEnvironment` (`forward_environment.*`) | Env layout, BRDF LUT, `ForwardPreparedEnvironment.useImageBasedLighting` vs `drawSkybox`. |
| HDRI sky | `HdriSkyPass` (`hdri_sky_pass.*`) | Sky shaders/PSO; borrows geometry pipeline layout. |
| Indexed geometry | `ForwardGeometryPass` (`forward_geometry_pass.*`) | Draw lists, DrawIndexed, opaque/alpha-test/transparent PSOs. |
| Output | `ForwardFrameTargetManager` | Scene/viewport targets. Tonemap still here (RA-4 not started). |
| Shader layout helpers | `forward_shader_layout.*` | Load/merge/create bind-group layout. Not a god context. |

Create order: validate → shader packages → merge scene layout → **materialBindings** → **environment** → frameTargets Configure → **geometry** (borrows 3 layouts) → **sky** (borrows geometry pipeline layout) → UpdateRenderTargets/EnsurePersistent → **residency** (material+env layouts). Failed Create: `WaitIdle` then `DestroyOwners()`.

Destroy order: residency → sky → geometry → environment → materialBindings → `frameTargets_.DestroyResourcesOrFatal()`.

Sub-owners are not given an Impl* / shared god context. Geometry/sky receive only the bind-group layouts/values they borrow.

```text
ForwardRenderPipelineInstance::Extract
  → frameState_.BeginExtract
  → PrepareGpuFrame(serial)
       RenderSceneSource::ReadFrame(serial)   // RA-2, unchanged
       frameTargets_.UpdateRenderTargets / EnsurePersistent
       residency_->BeginUploadTransaction
       geometry_->Prepare(items, viewMatrix, assets, resources, residency, diagnostics, txn)
       environment_->Prepare(..., policy)     // IBL flag vs drawSkybox are separate
       residency_->SubmitUploadTransaction
       BuildForwardFrameUniforms(..., environment_->Prepared().useImageBasedLighting)
       materialBindings_->UploadFrameUniforms
       overlayMeshDrawsPublished_ = true
  → CompleteExtract

ForwardRenderPipelineInstance::BuildGraph   // only Forward composition entry
  → AssembleFrameGraph
       frameTargets_.DeclareSceneTargets
       scene_color: bind frame+env, optional sky_->Record, geometry_->RecordOpaqueAndAlphaTest
       optional scene_transparent: geometry_->RecordTransparent
       pre-tonemap overlays
       frameTargets_.AddTonemapPass          // still on target manager
       post-tonemap overlays
```

GPU prepare still uses `RenderSceneSource::ReadFrame(serial)`. Geometry does not control camera, world, output, or tonemap. No `indexed_object_mask_pass.*`. Selection mask stays on the outline path.

Deleted (type gone, not renamed):

- `engine/rendering/pipelines/forward/traditional_geometry_backend.cpp` / `.h`
- CMake entries / source_group for that type
- `engine/rendering/scene_renderer/scene_frame_uniforms.*`
- `tests/unit/rendering/test_scene_frame_uniforms.cpp`
- `duct_test_scene_frame_uniforms` (replaced same batch by `duct_test_forward_frame_uniforms`; no empty alias target)
- `RenderRuntimeBoundary.GraphPassCallbacksDoNotCaptureWorld` (file-grep of the deleted cpp; not ported)

### 2. Zero TraditionalGeometryBackend references

Command (repo working tree; excludes git history):

```text
rg TraditionalGeometryBackend traditional_geometry_backend
```

Production / tests / CMake / `docs/architecture/**` (module docs): **zero hits**.

Remaining hits are historical only:

- this record's RA-0 / RA-1 / RA-2 sections (facts of those batches)
- the parent convergence plan (describes the deletion)
- ADRs / `docs/archive/**` / other plans not in this batch's module-doc set

`ForwardTraditionalGeometrySupport()` in render-assets is a different identifier (indexed StaticPBR vertex-layout support). It is not the deleted type.

### 3. Frame uniform sizeof / offsets

C++ type is `duct::render_pipeline_forward::ForwardFrameUniforms`. Shader UBO name remains `SceneFrameUniforms` (ABI/math unchanged).

| Check | Value |
|---|---|
| `sizeof` | 192 |
| `alignof` | 16 |
| `viewProjection` | 0 |
| `inverseViewProjection` | 64 |
| `cameraPosition` | 128 |
| `lightDirectionIntensity` | 144 |
| `lightColorAmbient` | 160 |
| `environmentFlags` | 176 |

Locked by `static_assert` in `forward_frame_uniforms.h` and `duct_test_forward_frame_uniforms::ForwardFrameUniforms.ForwardFrameUniformLayout`. A wrong C++ layout fails compile; a wrong builder (singular VP, disabled light w=0, IBL flag) fails the remaining four cases.

### 4. Tests migrated / added and why a wrong impl fails

| Case | Why a wrong impl fails |
|---|---|
| `DrawQueuePipelineStateMatchesTransparencyContract` | Opaque/AlphaTest must depth-write with no blend; Transparent must depth-test, no write, SrcAlpha/OneMinusSrcAlpha. Wrong PSO state fails these EXPECT. |
| `TransparentSortIsDepthAwareAndDeterministic` | Far-to-near by camera −Z; equal depth is stable by item index. Near-first or unstable sort fails the index order. |
| `UploadFailureDoesNotPublishOverlayDraws` | Failed texture Create after a successful Extract must return Err and empty overlay draws. Publishing the previous frame fails. |
| `RejectsDoubleSidedAfterResidentMaterialsExist` | Double-sided StandardPBR is rejected at Forward prepare even after other materials are resident. Accepting it fails. |
| `SuccessfulPrepareRecordsCombinedGpuDiagnostics` | Successful prepare must leave material entry/bytes non-zero and hard GPU errors at 0. Skipping residency metrics fails. |
| `ForwardFrameUniformLayout` + four Build* cases | 192-byte ABI and builder semantics. Alias-only rename without moving tests would miss a layout break. |
| `DomainOwnerCreateFailureAllowsSubsequentCreate` | `SetFailNextCreateBuffer` then Create must Err; retry on the same device/runtime must Ok. Leaked GPU objects that poison the next Create fail the retry. |
| Frame state machine cases | Abort vs submitted EndFrame still go through `ForwardPipelineFrameState`. Illegal order still Err. |
| Geometry World/Window (compile/link) | `duct_render_pipeline_forward` has **no** direct `duct_ecs` / `duct_platform` / `duct_camera` / `duct_jobs`. Geometry cpp has no World/Window includes. A geometry owner constructed with World would require those direct deps. |

Deleted, not replaced: `GraphPassCallbacksDoNotCaptureWorld` (source-file grep of `traditional_geometry_backend.cpp`). Product tests do not mention the deleted type. No `std::is_base_of` tautology. No private-field snapshots of the new owners.

### 5. Commands + exit codes

CPU `debug-msvc-vcpkg-ninja` (`build/debug-msvc-ninja`):

| Step | Exit |
|---|---:|
| `cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_forward_pipeline duct_test_forward_frame_uniforms duct_test_render_runtime duct_test_scene_renderer_unit` | 0 |
| `ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R '^(those four)(::\|$)'` | **0 (59/59)** |

Per-target case counts (each ≥1):

| Target | Cases | vs `docs/plans/evidence/ra0-ctest-inventory.json` |
|---|---:|---|
| `duct_test_forward_pipeline` | 14 | RA-0 10; RA-1 added prepare/upload/double-sided; this batch **+1** `DomainOwnerCreateFailureAllowsSubsequentCreate` |
| `duct_test_forward_frame_uniforms` | 5 | **renamed** from `duct_test_scene_frame_uniforms` 5; same four builder cases + layout. No empty alias target. |
| `duct_test_render_runtime` | 25 | RA-0 9; RA-2 26; this batch **−1** deleted `GraphPassCallbacksDoNotCaptureWorld` |
| `duct_test_scene_renderer_unit` | 15 | RA-0 14 (RA-1/2 already 15). Unchanged this batch. |

GPU reused `build/debug-msvc-ninja-gpu` (watchdog 1800s / 300 idle):

| Step | Exit |
|---|---:|
| `cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_test_forward_real_model_golden duct_test_d3d12_real_model_e2e duct_test_forward_transparency duct_test_d3d12_forward_pipeline` | 0 |
| `ctest --preset debug-gpu --output-on-failure --no-tests=error -R '^(those four)(::\|$)'` | **0 (4/4)** |

No pixel-predicate miss. `duct_editor.exe` was not killed. No LNK1168.

`git diff --check` clean (CRLF warnings only). CMake PUBLIC/PRIVATE deps of `duct_render_pipeline_forward` and 03k/03c front-matter were **not** changed this batch, so archmap generate was not rerun.

### 6. CMake deps actually removed vs kept

Removed from `duct_render_pipeline_forward` sources/source_group: `traditional_geometry_backend.cpp` / `.h`.

Removed from `duct_scene_renderer` sources/source_group: `scene_frame_uniforms.cpp` / `.h`.

Renamed test target: `duct_test_scene_frame_uniforms` → `duct_test_forward_frame_uniforms` (sources `test_forward_frame_uniforms.cpp`). No alias CMake target.

`duct_render_pipeline_forward` **direct** `target_link_libraries` kept (unchanged):

- PUBLIC: `duct_core`, `duct_rhi`, `duct_frame_graph`, `duct_render_core`, `duct_shader_system`, `duct_scene_renderer`
- PRIVATE: `duct_gpu_runtime`, `duct_render_transient_runtime`, `duct_render_assets`, `duct_render_residency`, `duct_resource`, `duct_postprocess`

**Not** direct deps (geometry owner does not need them): `duct_ecs`, `duct_platform`, `duct_camera`, `duct_jobs`. `duct_scene_renderer` still brings ECS types transitively through `RenderItem` / `RenderSceneSource` public headers; that is a real include, not a leftover World/Window construct site.

Module docs updated so TraditionalGeometryBackend is no longer the owner: `03k-render-pipeline-forward.md`, `03c-rendering-scene.md`, `CODEBASE_REALITY.md`, `IMPLEMENTATION_STATUS.md`.

### 7. Stop conditions

None from plan §10. Shared frame/material layouts are uniquely owned by `ForwardMaterialBindings`; geometry/sky borrow handles. Existing GPU retirement is enough (no new allocator). Deleting the type did not require a product behavior change. No Deferred / second pipeline.

### 8. RA-4

**Not started.** Tonemap remains on `ForwardFrameTargetManager`. No PostChain, no typed output split, no ObjectMask / `indexed_object_mask_pass.*`, no Deferred stubs, Bloom, or new material models.

## RA-4 — typed graph semantics, PostChain, output split

Status at RA-4 end: **RA-0 through RA-4 complete. RA-5 was not started.**

### 1. Types added and who owns persistent vs graph-local

| Type | File | Owner / lifetime |
|---|---|---|
| `RenderColorDomain` (`SceneLinearHdr`, `DisplayAcesUnorm`, `DisplaySwapchainSrgb`) | `engine/rendering/render_core/render_graph_semantics.h` | Graph-local typing. Two display encodings exist; they are not unified. |
| `RenderDepthConvention` (`ZeroToOneLessCompare`) | same | SceneDepth: preferred D32 then D16; clear 1.0; `CompareOp::Less`. |
| `RenderGraphBindingIdentity` / `RenderGraphTextureBinding` / `RenderColorGraphBinding` / `RenderDepthGraphBinding` | same | Valid only for this graph build/consume. Integer resource index is not cross-graph identity. Cleared on `EndFrame` / abort / `ClearPublishedGraphBindings`. |
| `RequireColorBinding` / `RequireDepthBinding` / `ValidateGraphTextureMatchesBinding` | `render_graph_semantics.cpp` | Missing required semantic, wrong frame/output identity, wrong color domain, format/sample mismatch → `Result` error. No silent repair. |
| `RenderOutputTexture` (texture / extent / format / generation) | `engine/rendering/render_core/render_output_texture.h` | Persistent UI-sampleable record from the target owner. Generation = resource replacement, not a successful draw. |
| `PostChain` | `engine/rendering/postprocess/post_chain.h/.cpp` | Tonemap prepare/build/retire. Explicit SceneColor + display target. One real member (Tonemap). No Bloom API, no post registry, no callbacks. |
| Persistent ViewportColor | `ForwardFrameTargetManager::PersistentOutput` | Imported persistent, ExternalOwner. UI-sampleable across frames. `FrameGraph::Reset` does not destroy it. |
| Graph-local SceneColor / SceneDepth / display | `ForwardFrameTargetManager::PublishedSceneColor/Depth/DisplayColor` | Published during `BuildGraph`; gone after `EndFrame` / abort. |

Bindable vs submitted:

- After successful Extract, persistent ViewportTexture is already allocated (`EnsurePersistentTargets` in Extract/Create). Editor may register it before UI snapshots.
- After successful scene graph build, this-frame persistent texture may go to `EditorProductUiHost::UpdateTextureForCurrentFrame` **before GPU submit**. UI is not last-submitted-only.
- `NotePendingDisplayContent` then `EndFrame(true)` commits pending access/content; `EndFrame(false)` clears pending without committing. Abort does not fabricate a completed fence (`AbortPhysicalizedFrame` → `frameTargets_.EndFrame(false)`).
- Resize creates the new texture first; create failure keeps the previous record. New generation does not inherit the committed-content mark.

Color/depth facts encoded, not “corrected”: SceneColor `R16G16B16A16_SFloat` linear HDR; ViewportColor `R8G8B8A8_UNorm` **not sRGB**, ACES 0–1, exposure 1.0, no sRGB encode in shader; swapchain Vulkan sRGB + SRGB_NONLINEAR vs D3D12 UNORM + sRGB RTV typed as `DisplaySwapchainSrgb`.

### 2. Proof target manager no longer owns Tonemap

| Duty | Owner | Symbol |
|---|---|---|
| Tonemap bytecode / PSO / bind group | `PostChain` | `PostChain::Configure` / `Prepare` / `Build` / `BindSceneColor` / `DestroyResourcesOrFatal` in `post_chain.cpp` |
| Graph pass add | `PostChain` | `PostChain::Build` → `AddTonemapPass` (`tonemap_pass.cpp`) |
| Composition call | `ForwardRenderPipelineInstance` | `AssembleFrameGraph` → `postChain_.Build`; physicalize → `postChain_.BindSceneColor` (`forward_render_pipeline.cpp:1106`) |
| Member | `ForwardRenderPipelineInstance` | `postChain_` (`forward_render_pipeline_internal.h:140`) |
| Scene/viewport targets only | `ForwardFrameTargetManager` | `Configure` has **no** shader bytecode fields; `EnsurePersistentTargets`, `DeclareSceneTargets`, `ImportDisplayOutput`, `EndFrame` |

`ForwardFrameTargetManager` has no `AddTonemapPass`, `BindTonemapInput`, `EnsurePersistentTargetsAndTonemap`, or tonemap bytecode members. `rg AddTonemapPass engine/rendering/pipelines/forward` is empty.

`duct_postprocess` PUBLIC-links `duct_render_core`; it does not include or link Forward.

### 3. Getter migration

Deleted official APIs (callers updated, no wrapper struct left as the API):

- `GetViewportColor` / `GetViewportColorWidth` / `GetViewportColorHeight` / `GetViewportColorFormat`
- `GetSceneColorFrameGraphResource` / `GetSceneDepthFrameGraphResource`

Replaced by:

- Persistent: `GetPersistentOutput()` → `RenderOutputTexture`
- Graph-local: `GetPublishedSceneColor()` / `GetPublishedSceneDepth()` / `GetPublishedDisplayColor()`

Surfaces: `ForwardRuntimeControls`, `RenderRuntimeInstance`, Forward runtime provider adapter, Editor `editor_render_path.cpp` (register after Extract; `UpdateTextureForCurrentFrame` uses this-frame persistent + published display). GPU readback in `test_gpu_real_model_e2e.cpp` / `test_forward_transparency.cpp` uses `GetPersistentOutput()`.

Overlay frame context now carries typed `sceneColor` / `sceneDepth` / `displayColor` plus `expectedIdentity`. Grid requires `SceneLinearHdr` + less-compare depth. Outline composite requires `DisplayAcesUnorm`.

### 4. Tests and why a wrong impl fails

| Contract | Test | Wrong impl fails because |
|---|---|---|
| Missing / wrong identity / wrong domain / format-sample mismatch | `RenderGraphSemantics.*` in `duct_test_render_core` | `RequireColorBinding` / `ValidateGraphTextureMatchesBinding` return `Err` with those phrases |
| Tonemap once, not added by target manager | compiled graph `CountPassesByName(..., "tonemap") == 1` in `duct_test_render_runtime`; `Postprocess.PostChainAddsTonemapOnceAndRejectsSceneLinearDisplay` | Two `"tonemap"` passes, or target manager still adding the pass, would fail the count |
| Target manager without shader bytes; PostChain cannot build without shaders | `ForwardFrameTargets.ConfiguresWithoutTonemapBytecode`; `Postprocess.PostChainRequiresTonemapBytecode`; `Postprocess.PostChainCannotBuildWithoutPreparedTonemap` | Configure that still required bytecode, or Build succeeding with no prepared PSO, would fail |
| Persistent description after Extract, before UI register | overlay runtime test asserts `GetPersistentOutput()` after Extract | Missing EnsurePersistent in Extract would leave nullopt |
| Abort / Reset: graph-local gone, persistent texture survives | same test + `ForwardFrameTargets.EndFrameFalseDoesNotCommitPendingContent` (`graph.Reset()`) | Destroying ViewportColor on Reset, or leaving published bindings after EndFrame(false), fails |
| Resize: new generation, no inherited valid-content, new texture | `ForwardFrameTargets.ResizePublishesNewGenerationWithoutInheritedContent` | Same generation/handle or `HasCommittedContent()` true after recreate fails |
| Create failure keeps previous record | `ForwardFrameTargets.CreateFailureKeepsPreviousPersistentRecord` | Publishing a new empty/invalid record on failed CreateTexture fails |
| `EndFrame(false)` vs `(true)` | `EndFrameFalseDoesNotCommitPendingContent` / `EndFrameTrueCommitsPendingContent` | Committing on abort, or never committing on submit, fails |
| Scene extent vs presentation extent | `ForwardFrameTargets.SceneExtentStaysOnViewWhenPresentationExtentDiffers` (640×360 view vs 1920×1080 swapchain) | Scene/display taking swapchain size fails |
| Overlay wrong domain | `AnalyticGridOverlay.RejectsDisplayColorBoundAsSceneColor`; `EditorSelectionOutline.CompositeRejectsSceneLinearDisplayColor`; PostChain rejects scene-linear display | Drawing the other image instead of `Err` containing `color domain` / `display color domain` |

Physicalize-then-bind: `ForwardFrameTargets.PostChainBindsPhysicalizedSceneColor` (bind group refresh per slot; target manager has no bind API).

### 5. Commands + exit codes; pixel hash

CPU `debug-msvc-vcpkg-ninja` (affected targets only):

| Command | Exit |
|---|---|
| `cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_postprocess duct_test_render_core duct_test_forward_pipeline duct_test_render_runtime duct_test_analytic_grid_overlay duct_test_editor_selection_outline` | 0 |
| `ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R '^(those six)(::\|$)'` | **0 (128/128)** |

Case delta vs `docs/plans/evidence/ra0-ctest-inventory.json` (this batch’s six targets; RA-1/2/3 already grew some of these):

| Target | RA-0 cases | Now | RA-4-visible additions |
|---|---|---|---|
| `duct_test_render_core` | 31 | 38 | 7 graph-semantics / `RenderOutputTexture` cases |
| `duct_test_forward_pipeline` | 10 | 20 | target-manager split / EndFrame / resize / PostChain bind (plus RA-3 frame-state cases already present) |
| `duct_test_render_runtime` | 9 | 25 | overlay test now asserts published bindings + single `"tonemap"` + Extract persistent output (no new TEST name required) |
| `duct_test_postprocess` | 29 | 32 | 3 PostChain cases |
| `duct_test_analytic_grid_overlay` | 4 | 5 | `RejectsDisplayColorBoundAsSceneColor` |
| `duct_test_editor_selection_outline` | 7 | 8 | `CompositeRejectsSceneLinearDisplayColor` |

GPU reuse `build/debug-msvc-ninja-gpu`:

| Command | Exit |
|---|---|
| `cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_test_forward_real_model_golden duct_test_d3d12_real_model_e2e duct_test_forward_transparency duct_test_d3d12_forward_pipeline` | 0 |
| `ctest --preset debug-gpu --output-on-failure --no-tests=error -R '^(those four)(::\|$)'` | **0 (4/4)** |

Pixel hash vs RA-0: **unmeasured on this invocation**. Direct `ctest` did not write `viewport.ppm` under the GPU tree (search of `build/debug-msvc-ninja-gpu/**/viewport.ppm` is empty). Semantic predicates of the four tests passed. RA-0 hashes remain the baseline (`535BD4ED…` transparency, `A6D99383…` DamagedHelmet).

`git diff --check`: clean (CRLF warnings only).

Archmap: `python -m archmap.cli check` clean. `generate` updated `MAP.md` / `architecture.json` / `module-registry.md` because `post-processing` `depends_on` now includes `render-core`. `pytest tools/archmap/tests` 10 passed. `check --generated` reports uncommitted generated outputs (expected; this batch does not commit).

Docs updated: `03i-render-core.md`, `03k-render-pipeline-forward.md`, `03c-rendering-scene.md`, `16-post-processing.md`, `CODEBASE_REALITY.md` post-processing row, `IMPLEMENTATION_STATUS.md` Post-Processing row.

### 6. Stop conditions

None from plan §10. Shader ACES/exposure/alpha/depth math unchanged. Persistent vs graph-local split keeps same-frame UI sampling (Extract allocates persistent texture; BuildGraph publishes graph-local; UI updates this-frame descriptors before submit). Two output encodings remain typed separately.

### 7. RA-5

**Not started from RA-4.** Completed in this batch.

## RA-5 — geometry-owned ObjectMask

### 1. Request / bindings types and Extract → mask → outline path

| Piece | Location |
|---|---|
| `ObjectMaskRequest` / `ObjectMaskBindings` / `RequireObjectMaskBindings` | `engine/rendering/render_core/object_mask.h`; `RequireObjectMaskBindings` in `render_graph_semantics.cpp` |
| View request field | `RenderViewRequest::objectMask` in `engine/rendering/render_runtime/render_view_request.h` |
| Neutral settings copy | `RenderPipelineFrameSettings::objectMask`; `ForwardPipelineFrameSettings::objectMask`; `ForwardRenderPipelineInstance::SetFrameSettings` |
| Editor copy-before-Extract | `editor-app/app/render/editor_render_path.cpp` snapshots selected `SceneEntityId`s into `RenderViewRequest.objectMask` then `RenderRuntimeInstance::Extract` |
| Runtime Extract | `RenderRuntimeInstance::Extract` → `SetFrameSettings({.objectMask = request.objectMask})` (owned vector copy) |
| Mask producer | `IndexedObjectMaskPass::Build` in `engine/rendering/pipelines/forward/indexed_object_mask_pass.cpp` |
| Graph order | `ForwardRenderPipelineInstance::AssembleFrameGraph`: scene → optional transparent → `IndexedObjectMaskPass::Build` → overlay SceneColor → PostChain tonemap → overlay ViewportColor |
| Outline composite | `EditorSelectionOutlinePass::Build` / `BuildOutlineComposite` in `engine/rendering/overlays/editor_selection_outline.cpp`; consumes `context.objectMask` via `RequireObjectMaskBindings`; no VB/IB |

Empty request is an explicit empty ID list. Empty request or no Opaque StaticMesh support: no `indexed_object_mask` pass and no selection-depth/class transients. Overlay SceneColor is a no-op for outline; ViewportColor composite is a no-op when bindings are missing/invalid.

Failed Extract (pipeline + runtime Invalidate) and failed BuildGraph clear the request and published bindings. `EndFrame` / `InvalidateFrameInputs` do the same.

Coverage remains StaticMesh + Opaque only. AlphaTest / Transparent / `IndexedGeometryKind::Other` increment `skippedUnsupportedCount` and produce no mask draws.

### 2. Shader id / path migration

Mask only (content kept; id/path/diagnostics moved to geometry):

| | Before | After |
|---|---|---|
| Package id | `render_overlay.editor_selection_mask` | `forward.indexed_object_mask` |
| Files | `shaders/overlays/editor_selection_mask.*` | `shaders/pipelines/forward/indexed_object_mask.{vert,frag}.{glsl,hlsl,spv}` and `.vs.dxil` / `.ps.dxil` |
| C++ id | overlay `kEditorSelectionMaskShaderId` | `kIndexedObjectMaskShaderId` in `indexed_object_mask_pass.h` |

Outline composite stays overlay-owned: `render_overlay.editor_selection_outline` / `shaders/overlays/editor_selection_outline.*`.

Old overlay mask shader files were deleted.

### 3. Deleted mesh-replay API proof

`rg GetOverlayMeshDraws RenderOverlayMeshDraw SelectEditorSelectionOverlayDraws` over `engine/`, `tests/`, `editor-app/`: **zero hits**.

Also deleted: `FrameDraws`, `SetFrameSelection`, `ClearFrameSelection`, `kEditorSelectionMaskShaderId`. Overlay public headers have no vertex/index buffer fields. `duct_test_editor_selection_outline` compiles without constructing `RenderOverlayMeshDraw`. Overlay CMake does not link Forward. Forward does not include Editor.

RA-1 overlay-publish tests retargeted from `GetOverlayMeshDraws().empty()` to `preparedGeometryCount`.

### 4. Tests and why a wrong impl fails

| Contract | Test | Wrong impl fails because |
|---|---|---|
| Empty request → zero mask/composite GPU work | `IndexedObjectMaskPass.EmptyRequestDeclaresNoGpuWork`; `EditorSelectionOutline.EmptyObjectMaskBuildsNoCompositeGpuWork`; runtime overlay graph `CountPassesByName(..., "indexed_object_mask") == 0` | Declaring `indexed_object_mask` / `IndexedObjectMaskDepth`/`Class` or `editor_selection_outline` on an empty request fails |
| Opaque StaticMesh selected → mask produced, outline consumes bindings | `IndexedObjectMaskPass.OpaqueStaticMeshProducesTypedBindings`; `IndexedObjectMaskPass.OutlineCompositeConsumesProducedBindings`; `EditorSelectionOutline.CompositeConsumesTypedObjectMaskBindings` | Missing D32/UNORM bindings, or overlay still declaring a mask pass / needing VB/IB, fails |
| AlphaTest / Transparent / non-StaticMesh skipped | `IndexedObjectMaskPass.UnsupportedCoverageProducesNoMaskDraws` | Drawing those ids, or `skippedUnsupportedCount != 3`, fails |
| Request is a copy | `IndexedObjectMaskPass.RequestCopyIsIndependentOfCallerVector`; `ForwardRenderPipeline.ObjectMaskRequestIsCopiedBeforeExtract`; `RenderRuntimeInstance.ObjectMaskRequestIsCopiedBeforeExtract` | Storing a view of the caller vector makes `requestedEntityCount` 0 after `clear()` |
| Wrong-frame / wrong-serial bindings | `RenderGraphSemantics.WrongFrameOrOutputObjectMaskFails`; `EditorSelectionOutline.WrongFrameSerialMaskBindingsFail` | Using previous serial still succeeding would miss `frame serial` / `output identity` |
| Failed Extract / Build leftover request | `ForwardRenderPipeline.FailedExtractClearsObjectMaskRequest`; `RenderRuntimeInstance.FailedBuildClearsObjectMaskRequest`; `RenderRuntimeInstance.DeviceLossInvalidateClearsPublishedFrameWithoutEndFrame` | Next empty request still seeing `requestedEntityCount > 0` fails |
| Resize / failed upload / failed submit | `ForwardRenderPipeline.UploadFailureDoesNotPublishPreparedGeometry`; `ForwardFrameTargets.ResizePublishesNewGenerationWithoutInheritedContent` (RA-4, still required) | Publishing prepared geometry or inheriting the previous mask after failure/resize fails |
| Overlay public API has no VB/IB | overlay tests compile without `RenderOverlayMeshDraw`; rg proof above | Reintroducing the struct/API fails compile or rg |
| Independent failures | `IndexedObjectMaskPass.InvalidRecordFailsWithoutPublishingBindings`; `IndexedObjectMaskPass.FailedExtentDoesNotPublishHalfBuiltMask`; `EditorSelectionOutline.CompositeRejectsSceneLinearDisplayColor`; `EditorSelectionOutline.FrameGraphAccessFailureDoesNotPublishComposite` | Returning Ok with half-published bindings, or declaring `editor_selection_outline` after Err, fails |

### 5. Commands + exit codes

CPU `debug-msvc-vcpkg-ninja` (affected targets):

| Command | Exit |
|---|---|
| `cmake --preset debug-msvc-vcpkg-ninja` | 0 |
| `cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_editor_selection_outline duct_test_forward_pipeline duct_test_render_runtime duct_test_render_core duct_test_analytic_grid_overlay duct_test_d3d12_overlay_shader_contract duct_test_d3d12_forward_shader_contract` | 0 |
| `cmake --build --preset debug-msvc-vcpkg-ninja --target duct_editor_app` | 0 (editor copies IDs before Extract) |
| `ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R '^(those seven)(::\|$)'` | **0 (115/115)** |

Case delta vs `docs/plans/evidence/ra0-ctest-inventory.json` (this batch’s targets; RA-1..RA-4 already grew some):

| Target | RA-0 cases | Now | RA-5-visible additions |
|---|---|---|---|
| `duct_test_render_core` | 31 | 40 | `MissingOrInvalidObjectMaskFails`; `WrongFrameOrOutputObjectMaskFails` (plus RA-4 graph-semantics) |
| `duct_test_forward_pipeline` | 10 | 29 | 7 `IndexedObjectMaskPass.*`; `ObjectMaskRequestIsCopiedBeforeExtract`; `FailedExtractClearsObjectMaskRequest`; RA-1 overlay-publish tests renamed to `preparedGeometryCount` |
| `duct_test_render_runtime` | 9 | 27 | `ObjectMaskRequestIsCopiedBeforeExtract`; `FailedBuildClearsObjectMaskRequest`; empty-request graph asserts zero mask/outline passes |
| `duct_test_editor_selection_outline` | 7 | 7 | mesh-replay cases replaced by bindings/composite/failure cases (same count) |
| `duct_test_analytic_grid_overlay` | 4 | 5 | unchanged this batch (RA-4 added domain reject) |
| `duct_test_d3d12_forward_shader_contract` | (in RA-0 shader group) | 3 | mask DXIL + clip-space vertex path added |
| `duct_test_d3d12_overlay_shader_contract` | (in RA-0 shader group) | 4 | mask id/path removed; outline-only remains |

GPU reuse `build/debug-msvc-ninja-gpu`:

| Command | Exit |
|---|---|
| `cmake --preset debug-msvc-vcpkg-ninja-gpu-assets` | 0 |
| `cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_test_forward_real_model_golden duct_test_d3d12_real_model_e2e duct_test_forward_transparency duct_test_d3d12_forward_pipeline` | 0 |
| `ctest --preset debug-gpu --output-on-failure --no-tests=error -R '^(those four)(::\|$)'` | **0 (4/4)** |

Pixel hash vs RA-0: **unmeasured on this invocation**. Direct `ctest` did not write `viewport.ppm`. Semantic predicates of the four tests passed.

`git diff --check`: clean (CRLF warnings only).

Archmap: not run. No architecture front-matter or CMake-visible module dependency change (overlay still does not depend on Forward; Forward still does not depend on Editor).

Docs updated: `03i-render-core.md`, `03j-render-runtime.md`, `03k-render-pipeline-forward.md`, `04-editor/11-editor.md`, `CODEBASE_REALITY.md`. ADRs/AGENTS not edited.

### 6. Stop conditions

None from plan §10. Mask vertex layout stays the private indexed implementation (`sizeof(StaticMeshVertex)` inside `IndexedObjectMaskPass`). Coverage was not expanded. Thickness/bias/colors unchanged. No X-ray fill.

### 7. RA-6

**Started and completed in this batch.**

## RA-6 — public boundary cleanup and Deferred admission audit

No Deferred pipeline, G-buffer, lighting pass, Bloom, or feature flag. A recording provider is interface evidence only.

### 1. Field audit (create request / controls / outputs)

Every surviving field belongs to exactly one group. Duplicate or misplaced state removed this batch:

- `RuntimeCameraSource` is no longer on `RenderRuntimePipelineCreateRequest`. It stays on product `RenderRuntimeCreateOptions` and `RenderRuntimeInstance::cameraSource_`.
- `RenderRuntimeContext::window` deleted. Presentation acquire/size stay on `EngineContext` / the product frame context.
- `ForwardRuntimeControls` is no longer a second public product API.

**`RenderRuntimePipelineCreateRequest`** (`render_runtime_pipeline_registry.h`):

| Field | Group | Symbol |
|---|---|---|
| `device.rhiDevice` | pipeline/device | `RenderPipelineDeviceServices::rhiDevice` |
| `device.gpuRuntime` | pipeline/device | `RenderPipelineDeviceServices::gpuRuntime` |
| `device.assetRegistry` | pipeline/device | `RenderPipelineDeviceServices::assetRegistry` |
| `device.resourceRegistry` | pipeline/device | `RenderPipelineDeviceServices::resourceRegistry` |
| `device.primaryPresentationTarget` | pipeline/device | `RenderPipelineDeviceServices::primaryPresentationTarget` |
| `shaderLibrary` | pipeline/device | create-time borrow |
| `options.output` | creation policy | `RenderRuntimePipelineCreateOptions::output` |
| `options.preserveSceneDepth` | creation policy | `RenderRuntimePipelineCreateOptions::preserveSceneDepth` |
| `options.environmentPolicy` | creation policy | `RenderRuntimePipelineCreateOptions::environmentPolicy` |
| `pipelineId` | creation policy | `RenderRuntimePipelineCreateRequest::pipelineId` |
| `capabilities` | creation policy | `RenderRuntimePipelineCreateRequest::capabilities` (ValidateRenderSetupDesc report, forwarded as-is) |
| `sceneSource` | scene source | `const RenderSceneSource&` readonly borrow |

`AssetRegistry` / `ResourceRegistry` also appear on `RenderSceneSourceDesc`. That is two borrows of the same owner objects (CPU capture vs GPU residency), not a second copy of state.

**Product create (split immediately, not forwarded as a mixed bag):**

| Field | Group | Symbol |
|---|---|---|
| `RenderRuntimeCreateOptions::cameraSource` | scene source / runtime input adapter | `RenderRuntimeInstance::cameraSource_` |
| `RenderRuntimeContext` CPU pointers | scene source | `RenderRuntimeInstance::Create` → `RenderSceneSourceDesc` |
| `RenderRuntimeContext` GPU pointers | pipeline/device | `RenderRuntimeInstance::Create` → `RenderPipelineDeviceServices` |

**`RenderViewRequest`** (`render_view_request.h`) — frame view only:

`outputId`, `frameKind`, `camera`, `extent`, `clearColor`, `environmentFallback`, `objectMask`.

**`RenderRuntimePipelineControls`** (`render_runtime_pipeline_registry.h`) — product surface. Forward conversion is `ForwardRuntimeControlAdapter` in `forward_runtime_provider.cpp`.

| Method | Group |
|---|---|
| `SetFrameSettings` (`serial`, `clearColor`, `objectMask`) | frame view copy into the selected pipeline |
| `ConfigureOverlayPasses` / `ClearOverlayPasses` | graph composition |
| `GetPersistentOutput` | graph output (persistent) |
| `GetPublishedSceneColor` / `GetPublishedSceneDepth` / `GetPublishedDisplayColor` | graph output (this-graph) |
| `GetFrameDiagnostics` | pipeline diagnostics |
| `SetFrameResourceContext`, `BindFrameLifecycle`, `PhysicalizeFrameGraph`, `SubmitPhysicalizedFrame`, `AbortPhysicalizedFrame` | pipeline/device + graph physicalization |
| `OnFramebufferResized`, `Shutdown`, `InvalidateFrameInputs` | pipeline/device lifecycle |

**`RenderRuntimePipelineCreation`**: `instance` (selected `RenderPipelineInstance`) + `controls` (`RenderRuntimePipelineControls`). Product does not `dynamic_cast` to Forward.

### 2. Include-boundary rules

Added/extended in `tools/check_include_boundaries.py`:

- `engine/rendering/render_runtime/**` → `engine/rendering/pipelines/`
- `engine/rendering/scene_renderer/**` → gpu_runtime / render_residency / postprocess / overlays / pipelines
- `forward_geometry_pass.*` / `indexed_object_mask_pass.*` → ecs / platform Window / editor-app
- `postprocess/**` and `overlays/**` → `engine/rendering/pipelines/forward/`

Planted Forward include in `render_runtime` fails the checker (`test_render_runtime_rejects_concrete_forward_pipeline_include`). CMake lock: `test_render_runtime_cmake_does_not_link_forward` reads `engine/rendering/render_runtime/CMakeLists.txt` and forbids `duct_render_pipeline_forward`. Replaced the `std::is_base_of` tautology.

Current tree: `python tools/check_include_boundaries.py` exit 0. No required-exception hole.

### 3. Where `ForwardRuntimeControls` lives

`engine/rendering/pipelines/forward/forward_runtime_controls.h`, included by `forward_render_pipeline_internal.h`.

Product (`editor_render_path.cpp`, `app_scene_render_path_adapter.cpp`) uses `kForwardRenderPipelineId` and `RenderRuntimeInstance` / `RenderRuntimePipelineControls`. Editor does not include the internal controls header. Provider-internal `dynamic_cast` remains in `forward_runtime_provider.cpp`. Forward unit test `test_forward_pipeline.cpp` includes the internal header.

### 4. Plan §9 table (this record)

| Question | Current evidence | Deferred admission |
|---|---|---|
| Who updates the world and prepares CPU scene? | `RenderRuntimeInstance::Extract` → `RenderSceneSource::Capture` (`render_runtime_instance.cpp`, `render_scene_source.cpp`). Tests: `ExtractBeforeBeginFrameDoesNotUpdateWorldOrPublish`; `ProductExtractUpdatesWorldTransformsOnce`; recording `RecordingProviderExtractBeforeBeginDoesNotMutateWorld`. | Same source. Deferred does not own ECS/scheduler. |
| How does a new pipeline get camera/scene? | Typed `RenderViewRequest` + `RenderSceneSource::ReadFrame(serial)`. Tests: `ExternalCameraIsRequiredEveryFrame`; `RecordingProviderCreateForwardsCapabilityReportAndBorrowsSource`. | Same request/source/serial. No Editor/World steal. |
| Can Deferred choose G-buffer and lighting order? | `RenderPipelineInstance::BuildGraph` is pipeline-owned. Public layer requires output/lifecycle only (`GetPublished*` / `RenderOutputTexture`). Test: `RecordingProviderBeginExtractBuildPublishesOutputIdentity`. | Deferred would declare its own attachments in its BuildGraph. **Deferred is not implemented.** No public pass-order enum forcing Forward PBR. |
| What would Deferred copy? | Scene input, resource identity, FrameGraph/RHI/lifecycle, overlay/output semantics. Forward-specific: `ForwardGeometryPass`, `ForwardMaterialBindings`, `HdriSkyPass`, `PostChain` wiring. | Copy only its geometry/material pass bindings and algorithm. Do not copy ECS scan or Window handling. |
| Do post/overlay read Forward-private targets? | Typed `RenderColorGraphBinding` / `RenderDepthGraphBinding` / `ObjectMaskBindings` (`render_graph_semantics.h`, `object_mask.h`). Overlay CMake does not link Forward. Include checker forbids overlay/postprocess → Forward. Tests: `EditorSelectionOutline.CompositeConsumesTypedObjectMaskBindings`; `RenderGraphSemantics.WrongFrameOrOutputIdentityFails`. | Same typed semantics. No `dynamic_cast<Forward...>`. |
| Who produces selection coverage? | Geometry `IndexedObjectMaskPass::Build`. Editor copies IDs into `RenderViewRequest.objectMask`. Outline composites only. Tests: `IndexedObjectMaskPass.OpaqueStaticMeshProducesTypedBindings`; `ObjectMaskRequestIsCopiedBeforeExtract`. | Unchanged. Coverage still StaticMesh+Opaque; not expanded. |
| GI/shadows unimplemented status | Unimplemented. Current IBL/HDRI still runs on Forward (`forward_environment.cpp`, `hdri_sky_pass.cpp`). No fake registry/flags. | Keep unimplemented until a real lighting batch. |
| Who owns persistent GPU objects? | Forward frame target manager + `GetPersistentOutput`; retirement via `SubmitPhysicalizedFrame` / `AbortPhysicalizedFrame` and Application token. Tests from RA-4/RA-5 still required (`UploadFailureDoesNotPublishPreparedGeometry`; device-loss invalidate). | Same owners. Deferred would not Reset FrameGraph to free persistent output. |
| Snapshot guarantee | Owning CPU `RenderSceneFrame`; `ReadFrame` rejects wrong/unpublished serial. Tests: `FailedCaptureDoesNotPublishPartialFrame`; recording source borrow. Not a thread-safety claim. | Same. |
| Is Deferred supported now? | **No.** Recording provider (`tests/unit/rendering/test_render_runtime.cpp` `RecordingProvider`, id `duct.recording`) is interface replaceability only. No production Deferred class, G-buffer shader, or feature flag. | Future pipeline batch. |

**Future RHI note (not implemented, not claimed):** FrameGraph already declares multiple color/depth attachments. Deferred G-buffer count, format, and lighting-pass resources are a future pipeline choice. This batch does not add an RHI capability, MRT feature flag, or hardware G-buffer claim. If a later Deferred batch needs an RHI capability the current device profile lacks, that batch must fail closed — do not treat this audit as hardware support.

### 5. Recording-provider tests added

| Test | Contract |
|---|---|
| `RecordingProviderCreateForwardsCapabilityReportAndBorrowsSource` | Create forwards the real capability report (not `{}`); readonly `RenderSceneSource` borrow; ReadFrame before Extract fails, after Extract matches output id |
| `RecordingProviderExtractBeforeBeginDoesNotMutateWorld` | Extract before Begin errors; entity count and LocalToWorld unchanged; no published frame |
| `RecordingProviderBuildBeforePreparedFails` | Build before Prepared errors; recording `buildCount == 0` |
| `RecordingProviderBeginExtractBuildPublishesOutputIdentity` | Begin→Extract→Build; published display identity matches snapshot serial + view output id |
| `RecordingProviderExtractErrorPropagatesWithoutPreparedFrame` | Pipeline Extract Err surfaces; input state Failed; no display output |
| `RecordingProviderBuildErrorPropagatesAndClearsInputs` | Pipeline Build Err surfaces; inputs cleared |
| `PipelineCreateFailureDestroysSourceWithoutReturningInstance` | Create failure does not return an instance (existing, still failCreate) |
| `SetupValidationFailureDoesNotCreatePipelineAndReportIsForwarded` | existing capability-forward on failed create |

No test is named as if Deferred exists.

### 6. Vocab / residue scan

Scanned: `scene_renderer`, `render_runtime`, `pipelines/forward`, `postprocess`, `overlays`, `render_core`, `editor_render_path.cpp`, `app_scene_render_path_adapter.cpp`.

No `RA-*`, `Legacy`, `Compat`, `Temporary`, `TraditionalGeometry`, or “deleted/without” production comments in those files. `ForwardTraditionalGeometrySupport` in `render_assets/geometry` was left: it is mesh layout policy, outside this batch’s scan list. Git/this record carry TraditionalGeometryBackend history.

### 7. Commands + exit codes

| Command | Exit |
|---|---|
| `python tools/check_include_boundaries.py` | 0 |
| `python -m pytest tools/tests/test_check_include_boundaries.py -q` | 0 (12 passed) |
| `python -m archmap.cli check` | 0 |
| `cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_render_runtime duct_test_render_core duct_test_forward_pipeline` | 0 |
| `ctest --preset debug-msvc-ninja-no-benchmark -R '^(those three)(::\|$)'` | **0 (101/101)** |
| `git diff --check` | 0 (CRLF warnings only) |

`duct_test_render_runtime` cases: RA-5 27 → now 32 (added 6 recording replaceability tests; removed `RuntimeCMakeDoesNotLinkForwardConcreteTypes` tautology). `duct_test_render_core` 40; `duct_test_forward_pipeline` 29.

GPU skipped this batch (no GPU-touching production algorithm change; window field removal is CPU compile-only). RA-7 owns full GPU/WSL/archmap-as-GPU-substitute.

Archmap generate not run: no front-matter or CMake-visible module dependency change (`duct_render_runtime` still does not link Forward).

### 8. RA-7

Started in the RA-7 section below. **Incomplete** (WSL OOM + transparency hash mismatch). Not a silent pass.

## RA-7 — final regression, docs, and handoff (**incomplete**)

Handoff status: **RA-7 incomplete / 未完成**. Not “实现完成待独立复核”. No commit. No merge. RF-12+ not started. ADRs not edited.

### 1. Tree identity

| Field | Value |
|---|---|
| Branch | `main` |
| Original baseline HEAD | `edde63b881f0c3d7c258182dfe3682fe06ccf895` (unchanged; no commit this round) |
| Working tree | dirty (RA-0..RA-7 uncommitted). `git status --short` ≈ 130 paths at RA-7 stop. Listing: `build/ra7-git-status-short.txt` (captured mid-batch; plus later RA-7 evidence/docs and Linux-gate compile fixes). |
| Editor | Windows `duct_editor.exe` was **not** running. No `taskkill` of the user's Editor. Leftover WSL `ra7-wsl-gcc-remainder.sh` / `linux-gcc-vcpkg-env` ninja sessions started by this batch were stopped. |

Dirty production/docs/tests are the RA-0..RA-6 architecture correction plus RA-7 verification artifacts and Linux `-Werror=missing-field-initializers` designated-init/DMI fixes. Evidence lives under `docs/plans/evidence/ra0-actuals/` (frozen) and `docs/plans/evidence/ra7-actuals/` (this-run copies; RA-0 not overwritten).

### 2. Commands actually run (working dir `D:\project\Duct Engine`)

Watchdog logs under `build/watchdog-logs/` (local).

| # | Command | Exit | Log / artifacts |
|---|---|---:|---|
| 1 | `cmake --preset debug-msvc-vcpkg-ninja` (watchdog 600/180) | **0** | `build/watchdog-logs/20260907-224030-with_msvc_env.out.log` |
| 2 | `cmake --build --preset debug-msvc-vcpkg-ninja` (watchdog 3600/600) | **2** | `20260907-224057-with_msvc_env.out.log` — leftover `SceneRenderer::OnUpdate()` arity; unused `window` `/WX` |
| 3 | Same CPU full Ninja after test compile fixes | **0** | `20260907-224440-with_msvc_env.out.log` |
| 4 | `ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error` (watchdog 3600/600) | **0** | `20260907-230822-with_msvc_env.out.log` — **4023 passed**, 0 failed; GPU cases Disabled in this preset. Dump: `build/debug-msvc-ninja/ra7-ctest-show-only.json` (4101 discovered names vs RA-0 4045; +78/−22 vs `docs/plans/evidence/ra0-ctest-inventory.json`) |
| 5 | `python tools/check_include_boundaries.py` | **0** | boundaries clean |
| 6 | `python -m archmap.cli check` | **0** | clean |
| 7 | `python -m archmap.cli generate` | **0** | regenerated `MAP.md` / `architecture.json` / `module-registry.md` |
| 8 | `python -m archmap.cli check --generated` | **1** | generated files uncommitted (`generated-fresh`). Not treated as a content mismatch. Commit forbidden. |
| 9 | `python -m pytest tools/archmap/tests -q` | **0** | 10 passed |
| 10 | `git diff --check` | **0** | CRLF warnings only |
| 11 | `cmake --preset debug-msvc-vcpkg-ninja-gpu-assets` | **0** | `20260907-231643-with_msvc_env.out.log` |
| 12 | `cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_fetch_gltf_samples` (1800/600) | **0** | `20260907-231701-with_msvc_env.out.log` — Box + DamagedHelmet present |
| 13 | GPU Ninja: **24 gate binaries** from the manifest, not a full 1130-target rebuild (3600/600) | **0** | `20260907-232120-with_msvc_env.out.log` |
| 14 | `python tools/ci/run_gpu_rendering_gate.py --preset debug-gpu --manifest tools/ci/rendering_gpu_gate_manifest.json --strict-no-skips` | **1** | `20260907-232644-python.*.log` — `RendersScenePreviewFrames` extent 1280×720 vs window 800×600 |
| 15 | `--target duct_test_scene_renderer_integration` (GPU tree) | **0** | after default request extent 800×600 |
| 16 | Same GPU gate | **1** | `20260907-233255-python.*.log` — `transient pool is already bound to a lifecycle` (test rebound a new lifecycle per frame) |
| 17 | GPU `--target duct_test_scene_renderer_integration` after bind-once helper | **0** | `20260907-233906-with_msvc_env.out.log` |
| 18 | Same GPU gate | **0** | `20260907-233928-python.out.log` — **passed 76 CTest case(s)**, `strictNoSkips=true`. Invocation `build/debug-msvc-ninja-gpu/gpu-rendering-artifacts/invocations/20260907T153929Z-ac5c68f8` |
| 19 | CPU `--target duct_test_scene_renderer_integration` (keep CPU tree current) | **0** | `20260907-234711-with_msvc_env.out.log` |
| 20 | `.\tools\run_wsl_linux_verification.ps1 -Compiler both` (watchdog 3600/600) | **1** | `20260907-234812-run_wsl_linux_verification.*.log` — g++ `-Werror=missing-field-initializers` (`RenderOverlayFrameContext::displayColor`, `RenderViewRequest::environmentFallback`) |
| 21 | Same WSL script after designated-init patches | **1** | `20260907-235354-run_wsl_linux_verification.*.log` — more missing-field-initializers in overlay/runtime tests |
| 22 | Same WSL script after optional/snapshot DMI | **killed / 4294967295** | `20260908-000357-run_wsl_linux_verification.*.log` — compile proceeded; **link OOM**: `Cannot allocate memory`, `file format not recognized` on `.a` (`libduct_editor_app.a` and others). Stopped ~00:03–00:43. |
| 23 | Ad-hoc serial remainder `build/ra7-wsl-gcc-remainder.sh` | **stopped** | `20260908-004734-wsl.*.log` — supervisor ordered stop; killed leftover `wsl.exe -e bash .../ra7-wsl-gcc-remainder.sh` (PIDs 3164/38120/19424). Did **not** start another `run_wsl_linux_verification.ps1`. |

CPU failures after step 3: **none**. GPU gate after step 18: **76/76, no skips**. WSL: **incomplete** (exact errors above). No fake WSL pass.

### 3. Pixel compare vs RA-0 (RA-0 not overwritten)

Source: GPU gate invocation `20260907T153929Z-ac5c68f8` `test/actual/viewport.ppm` copied to `docs/plans/evidence/ra7-actuals/**`. Metadata: `hash-compare.json`. Absdiff PPMs: `*-forward-transparency/diff-vs-ra0.ppm`.

| Backend | Scenario | RA-0 SHA-256 | RA-7 SHA-256 | Result |
|---|---|---|---|---|
| Vulkan | DamagedHelmet 160×160 | `A6D99383481590FCB4AFB5B97DE232537B18EA0694CDA6F88ABED9F58E432109` | same | **MATCH** |
| D3D12 | DamagedHelmet 160×160 | `A6D99383…` | same | **MATCH** |
| Vulkan | transparency 128×128 | `535BD4EDDA6237F7F07401AFD0DE6729581B4FC3F2A2F8FAA3B584F8A06CADEE` | `39F8050178140AEDEA3E0772FF7E2737CD90A43E76A840842ACB8318EF3581DA` | **MISMATCH** |
| D3D12 | transparency 128×128 | `535BD4ED…` | `39F80501…` (identical to this-run Vulkan transparency) | **MISMATCH** |

Transparency sample `(32,64)`: RA-0 `(100,160,5,255)` → RA-7 `(95,157,0,255)`. `(96,64)` depth-blocked stays `(0,0,205,255)`. Background `(0,0)`: RA-0 `(11,23,41)` → RA-7 `(0,0,0)`. 14180/16384 pixels changed, maxAbs 41. Existing semantic predicates still passed (gate green). **This is a plan §10 image-diff item, not a silent pass.** RA-0 actuals were not recaptured.

GPU timestamps / persistent-vs-transient peaks: **unmeasured**. Not substituted with CPU wall time.

### 4. Product Create → Extract → Build → submit/abort → shutdown (current contract)

Unchanged from RA-6 evidence; confirmed still the product path:

1. Create: `EditorRenderPath::Create` / `AppSceneRenderPathAdapter::Create` → `ValidateRenderSetupDesc` → `RenderRuntimeInstance::Create` (splits `RenderSceneSourceDesc` + `RenderPipelineDeviceServices`; capability report forwarded) → one `BindFrameLifecycle`.
2. Extract: validate token/state → `RenderSceneSource::Capture` (scheduler transform/camera/lighting/environment, view-local `CullingSystem`, `SceneRenderer::OnUpdate`) → publish `RenderSceneFrame` → pipeline GPU prepare via `ReadFrame(serial)`. `RenderViewRequest`: outputId, camera, extent, clear, `environmentFallback`, `objectMask`.
3. `BuildGraph` (Forward composition): scene opaque+alpha-test → optional transparent → `IndexedObjectMaskPass` → overlay SceneColor → `PostChain` tonemap → overlay ViewportColor.
4. Physicalize → Submit / Abort. Success: `EndFrame(true)`. Abort: `EndFrame(false)`. Device-loss: `InvalidateFrameInputs()` without `EndFrame`.
5. Shutdown: abort in-flight then `RenderRuntimeInstance::Shutdown`.

Owners: `RenderSceneSource` / `RenderSceneFrame`; `ForwardGeometryPass`; `ForwardMaterialBindings` / `ForwardFrameUniforms`; `ForwardEnvironment` / `HdriSkyPass`; `IndexedObjectMaskPass`; `PostChain`; `ForwardFrameTargetManager`. Editor copies selected `SceneEntityId`s into `objectMask` before Extract. Outline composites typed bindings.

Plan §9 table in RA-6 remains the current evidence set. Deferred / Bloom / TAA / GPU-driven are **not** implemented.

### 5. Docs this batch

Architecture front-matter + `CODEBASE_REALITY.md` + `IMPLEMENTATION_STATUS.md` describe Scene source, View request, Forward composition, PostChain, ObjectMask, typed outputs. SVG current-scope text does not present the deleted backend as current. Durable vocab: current contract only.

### 6. Editor official Workspace human checklist (**unchecked**)

User signed official Workspace visual acceptance on 2026-09-08:

- [x] Empty scene
- [x] Populated scene
- [x] Camera
- [x] Grid
- [x] Opaque selection / occlusion
- [x] Resize
- [x] Scene reload
- [x] Existing floating windows still display

### 7. Deviations and incomplete gates

| Item | Record |
|---|---|
| CPU first full Ninja | Exit 2; test `OnUpdate(view, culling)` + unused window. Rebuilt; CTest 4023/4023. |
| GPU Ninja | Targeted gate binaries, not all 1130. |
| GPU gate retries | Extent 800×600; bind-once lifecycle in `test_scene_renderer.cpp` (product binds once). |
| `archmap check --generated` | Exit 1 solely because generated files are uncommitted. |
| Linux `-Wmissing-field-initializers` | Designated-init / DMI fixes in overlay/view/capture/snapshot/frame-graph context. Gate still incomplete because WSL link OOM followed. |
| Transparency PPM vs RA-0 | **§10 image-diff.** Semantic goldens passed; freeze hashes did not. |
| WSL `-Compiler both` | **Incomplete.** g++ `-Werror` then host **OOM** (`Cannot allocate memory`, corrupted `.a` `file format not recognized`). Stopped; no further `run_wsl_linux_verification.ps1`. Not a pass. |
| Human Editor | Unchecked. |
| Commit | **None.** |

### 8. Stop / next

RA-0..RA-6 implementation stands in the dirty tree. RA-7 verification is **not closed**. Independent review may proceed on RA-0..RA-6 plus this incomplete RA-7 packet; it must not treat WSL or the transparency freeze as accepted.

## 2026-09-08 接手复核与修复结果

接手时核实 `main @ edde63b881f0c3d7c258182dfe3682fe06ccf895`，保留全部 dirty/untracked。
没有 commit、merge、reset、clean；RA-0 原文件保留。以下是原规划者对执行代码的定向复核与修复，
不等于整批代码已经独立验收；本节自行修改的代码由本节测试验证。

### 1. 透明图根因与恢复

交接中“旧测试从一开始就 clear 黑色、蓝色来自天空/IBL”的推断不成立：

- 基线 HEAD 的 `TraditionalGeometryBackend::Impl::clearColor` 是 `rhi::ClearColor{}`；
  `engine/rendering/rhi/rhi_types.h` 中默认 RGBA 为 `(0.05, 0.08, 0.12, 1)`。
- 基线 `ResolveEnvironmentForFrame` 的 AllowNoEnvironment/inert 分支同样保持
  `currentFrameDrawSkybox=false`、`currentFrameHasEnvironmentLighting=false`。
- 迁移后的 `test_forward_transparency.cpp` 新请求把 scene clear 显式改成黑色。
  测试中另一处黑色 clear 属于 presentation pass，不是被 readback 的 scene target。
- `AppSceneRenderPathAdapter::Tick` 也引入相同的黑色 clear，实际 runtime 产品默认输入一起恢复。

两个调用者恢复 `rhi::ClearColor{}`；没有修改天空、IBL、透明 shader 或 Tonemap 数学。
透明 GPU 测试增加 quad 外 `(0,0)` tonemapped clear `(11,23,41,255)` 断言，避免仅凭重叠区
语义谓词放过背景输入变化。

构建/验证：`20260908-011155-with_msvc_env` 定向 GPU build exit 0；
`20260908-011531-python` strict gate **76/76**，invocation `20260907T171542Z-23aceed3`。
四份 actual（Vulkan/D3D12 × transparency/Helmet）与 RA-0 **全部逐字节相同**；报告与图片在
`docs/plans/evidence/ra7-review-actuals/`。该 invocation 只证明 clear 修复，后续 CPU 修复另验，
不能将未重建的二进制称为后续代码的完整验证。

### 2. 额外确认并修复的合同遗漏

| 问题 | 修复/断言 |
|---|---|
| Pipeline Extract 失败后 CPU source 仍发布可读帧；settings 失败也未清 controls | runtime 在相应失败分支失效 source/controls，保留 Failed 状态和根错误；recording-provider 测试检查 EndFrame 前 ReadPublishedFrame 已拒绝 |
| 无相机时 CollectCandidates 仍解析 mesh；基线 culling 在无相机时先返回 | metadata capture 保留，bounds/resource resolution 只在 active camera 时执行；用错误类型 mesh 引用证明无相机仍能准备空 draw，环境仍正常验证 |
| Capture 复制完整 RenderItemBatch，并让 SceneRenderer 保留一份 | TakeRenderItemBatch 转移 storage；真实 scene extraction 测试检查地址保持、原 owner 置空、下一次 extraction 不改已转移 batch |
| 场景指定环境从原 FindLoaded 改成主动 Load，改变资产准备与失败边界 | 场景环境恢复 FindLoadedResourceRef，只有显式 Editor fallback 保留 Load；测试证明已注册但未加载的 scene environment 不被 capture 加载，也不被 fallback 掩盖 |
| Forward InvalidateFrameInputs 未清 target 的 graph bindings，设备丢失/建图失败后仍可读 | 调用 target owner 的 ClearPublishedGraphBindings；设备丢失测试先建图发布，再在无 EndFrame 的条件下检查三种 graph binding 都消失 |

修复限定于计划的输入、发布、资源解析与输出合同；Deferred/RF-12+/新算法均未启动。

### 3. WSL 构建方式纠正

`tools/run_wsl_linux_verification.ps1` 已移除每次删除 CMakeCache/CMakeFiles 的行为。
新增 `-Parallel`（默认 2）、`-LinkParallel`（默认 1）与绝对 Linux `-BuildRoot`；CMake Ninja
compile/link pools 与 CTest 并行数均有界，CTest 使用实际外置 build directory。文档更新于
`docs/engineering/local-windows-setup.md`。

本机只运行 GCC，构建树为 `/home/dministrator/duct-verification/gcc`（已核实 ext4），源码继续
读取原 checkout；已有 455 MiB Linux vcpkg installed 包复制到该构建树，链接的库/objects/输出
均在 ext4，不使用上一轮 `/mnt/d` 的疑似损坏 `.a`。没有清除原构建缓存或改变 WSL 内存配置。

首次低并行构建日志 `20260908-011541-run_wsl_linux_verification`：完成 511/1260 steps 后，由本
接手者向已核实的本次 Ninja PID 1221 发送 SIGINT，保留产物，先验证复核中新增的 Windows 修复。
这不是 OOM。运行时抽样 WSL used 1.8–1.9 GiB、available 13.7 GiB 左右、swap 0；确认 pools 为
compile=2/link=1。随后在同一目录以 compile=4/link=1 增量续跑，不重复从零配置构建。

### 4. 本轮验证账本

- include checker：exit 0；include-checker tests + archmap tests：**22 passed**。
- archmap check：exit 0；直接使用 archmap renderer 对比生成内容：**3 个文件匹配**。
  完整 `check --generated` 的 git cleanliness 条件仍受禁止 commit 约束，不能假报整个命令通过。
- Windows 受影响 CPU 测试：**121/121 passed**（runtime、scene renderer/visibility、application render path、Forward pipeline）。日志 `20260908-012959-with_msvc_env`；这是本次修复的定向验证，前文 4023 全套是接手前记录，没有声称本次重跑全套。
- 全部 24 个 GPU gate targets 在本轮代码修复后重建成功（`20260908-012639-with_msvc_env`、`20260908-013041-with_msvc_env`）。最终 strict-no-skips gate **76/76 passed**，日志 `20260908-013339-python`，invocation `20260907T173340Z-a68d18bc`。
- 最终 GPU invocation 的 Vulkan/D3D12 × transparency/Helmet 四张图与 RA-0 **全部逐字节相同**；独立保存于 `docs/plans/evidence/ra7-review-final-actuals/`，`hash-compare.json` 记录来源和 SHA256。没有覆盖 RA-0、原 RA-7 或首次修复验证图片。
- ObjectMask shader 身份检查：4 份 SPV/DXIL 字节相同；4 份文本中 3 份字节相同，HLSL vertex 仅调整搬迁后的相对 include，解析后指向相同文件，其余行相同。见 `docs/plans/evidence/ra7-review-shader-identity.json`。
- WSL 脚本 PowerShell AST parse 与生成 Bash 的语法检查通过。GCC 续跑日志 `20260908-013329-run_wsl_linux_verification`：末尾到 `[682/760]`，因 `Read-only file system` 失败，watchdog exit 1。未进入本轮 shader validation/CTest，**Linux 闸仍未通过**。
- 失败后 Windows 证据：C: free **0 bytes**，D: free **116880097280 bytes**。Ubuntu-24.04 的注册 BasePath 是 `C:\Users\Administrator\AppData\Local\wsl\{ede630c6-d835-4ae3-9cc7-97c133004580}`，`ext4.vhdx` 当时长度 **20472397824 bytes**。WSL 再次启动返回 `Wsl/Service/CreateInstance/E_FAIL`，无法取得 dmesg，不能声称已检查或修复文件系统。
- 这轮没有再次出现 OOM；失败前抽样 WSL used 1.9 GiB、available 13 GiB、swap 0，单个 ld RSS 约 1.4 GiB。ext4 内部空间充足不代表 VHD 所在宿主卷有空间。本接手者漏查 C: 物理容量，扩展构建产物使宿主空间耗尽；这属于本轮环境安排的疏漏。
- 所有本轮构建已停止，不继续重跑；没有删除原 NTFS 构建树或 ext4 产物，没有移动/修复/注销发行版。下一步须先决定宿主存储处理：建议经用户确认把 Ubuntu-24.04 迁至 D: 上的专用目录，再核实文件系统可写与构建产物完整性，之后单 GCC 增量验证。迁移整个发行版涉及本任务之外的 WSL 状态，未擅自执行。
- Clang：本次未运行。人工 Editor checklist：仍全部未签。


### 5. 当前工作树交接快照

HEAD 仍为 `edde63b881f0c3d7c258182dfe3682fe06ccf895`，分支 `main`。没有提交或合并。
完整 tracked dirty diff 保存为 `build/verification/render-stack-review-20260908/tracked.patch`，
SHA256 `a6c7c1809766bdeec36fc679e4a3d69019c79cce0c800377e4f1eba35ba36dc9`。
同目录 `untracked.zip` 保存当前 untracked 内容，`snapshot-manifest.json` 记录每个路径与 SHA256；
二者与 tracked.patch 一起使用，不能把 git diff 单独称为包含所有新文件的交接包。

本次明确闭合：透明冻结图差异、表中五项合同修复的定向 Windows 验证、最终 GPU gate。
未闭合：Linux 验证、Editor 人工视觉、整批最终独立验收。RA-7 状态保持 incomplete。

## 2026-09-08 用户授权迁移 WSL 后的恢复状态

用户明确要求将 Ubuntu-24.04 迁至 D:。确认本机 `wsl --help` 支持 `--manage ... --move`，
发行版 Stopped、目标目录不存在、D: 有 118246318080 bytes 可用后，执行：

```powershell
wsl --terminate Ubuntu-24.04
wsl --manage Ubuntu-24.04 --move D:\WSL\Ubuntu-24.04
```

两个命令均 exit 0，未注销或重装发行版。Windows 注册 BasePath 已变为
`D:\WSL\Ubuntu-24.04`；迁移后 C: free 20531249152 bytes，D: free 97773588480 bytes。
迁移命令日志：`build/verification/render-stack-review-20260908/wsl-move.log`。

启动 Ubuntu 后检查 exit 0：默认用户仍为 `dministrator`；根分区 `/dev/sdd` 为 ext4、挂载选项
含 `rw`；在 `/home/dministrator/duct-verification/migration-write-check.txt` 实际写入并读回成功；
原 GCC 构建树的 CMakeCache.txt 存在。日志：
`build/verification/render-stack-review-20260908/wsl-post-move-check.log`。

发行版迁移及启动/写入恢复已验证；这不证明磁盘写满时中断的全部编译产物完整，也不代表 Linux
构建/CTest 通过。本次迁移未重新启动长构建，RA-7 与人工视觉状态不变。
上一节 tracked.patch/untracked.zip 是迁移前交接快照，本节与上述迁移日志为后续事实追加。

## 2026-09-08 自动验证收尾结果

### 构建与验证方式的实际纠正

- GCC 在迁移后的 ext4 树增量完成剩余 83 个构建步骤，18 份 shader 校验、include checker、build-graph audit 通过。日志 `20260908-020347-run_wsl_linux_verification`。该整条脚本最终 exit 1，因为随后发现 CTest 目录选择错误并主动中断，不将整个命令记为通过。
- `ctest --preset ... --test-dir ...` 实测仍由 preset 选回原 NTFS binaryDir。正式 WSL 脚本已改为 `ctest --test-dir <actual-build> --build-config Debug`，保留 unit/integration 标签和非 GPU 排除条件。日志必须显示 `Test project /home/dministrator/duct-verification/gcc` 才算本轮测试。一次临时续跑 Bash 文件误带 CRLF 已修为 LF；失败日志 `20260908-021028-wsl` 不计通过。
- Windows 原全量构建 `20260908-020803-with_msvc_env` 同时启动许多大链接任务，造成 I/O 争用。本接手者核实 CMake PID 9744 的命令行及其 67 个后代进程后停止该构建树，没有结束用户 Editor。重新配置 compile=4/link=1 pools（`20260908-021650-with_msvc_env` exit 0），保留缓存增量完成剩余 72 步（`20260908-021730-with_msvc_env` exit 0）。正式 Editor、runtime 均已重链。DLL 复制脚本对宿主 `HvsiFileTrust.dll;PdmUtilities.dll` 报 warning，构建没有失败。
- Windows 全量 CPU `20260908-022927-with_msvc_env`：**4024/4024 enabled passed**，0 skipped，78 disabled，187.35 秒。此结果在下面四份测试 fixture 修正前取得；产品代码自该结果后未变化，fixture 另验。
- Windows 大链接并行期间 GCC 在发现 `duct_test_editor_bootstrap` 时超时（`20260908-021250-wsl`）；停止争用后单独 `--gtest_list_tests` 用时 **1.52 秒**、exit 0（`20260908-023314-wsl`）。没有把 timeout 当测试通过，也没有扩大 discovery timeout 掩盖问题。

### 磁盘写满残留产物与测试缺陷

- `duct_test_editor_product_projection` 在发现测试时段错误（`20260908-023432-wsl`）。保留原文件到 `/home/dministrator/duct-verification/quarantine/duct_test_editor_product_projection.disk-full`，单独重新链接后可正常列出全部测试（`20260908-023639-wsl` exit 0）。旧 SHA256 `28cb86672ddba7413062a8b230bb813125bd897e9171023862fa886366f5dfb2`，新 SHA256 `33bd167445ba7339c197e035e1e25fed4dd4ecadb65f22eb8f7ec39e295915ff`；其余测试 ELF header/section-table 边界扫描未发现不完整头部。该扫描不是对所有二进制内容的完整性证明，仍以实际执行验收。
- 第一次真正完成 GCC unit 执行（`20260908-023959-wsl`）共 3857 条，27 skipped，2 failed；integration 因前一步失败尚未启动。
- `EditorSceneFileIo` 多个 CTest 进程共用 `/tmp/duct_editor_scene_file_io_tests` 并相互 remove_all，导致并行竞争。改用仓库已有 `tests::TempDir`，每个用例独立生命周期，测试行为与名称保持。
- `OverlayCameraViewUsesCurrentPaneSizeNotLastValidSize` 原先用水平投影系数精确不等判断 aspect 变化，但 Editor 固定 horizontal FOV，水平系数应保持；Windows 浮点尾差导致假通过。改为 horizontal scale 的 FLOAT_EQ、vertical scale 的 NE，并与同尺寸直接构造的 view 比较。中间一次 GT 断言未考虑 Vulkan Y 翻转，在 `20260908-024309-wsl` 失败后纠正，未改产品投影算法。
- 以上新修改只有测试 fixture 和 WSL 验证脚本；新的渲染算法仍未启动。最终测试结果见下表。

### 资源测试并行隔离与最终验证

Clang 首次完整构建后的 CTest 暴露 `ResourceLoadRequest` / `ResourceLoadQueue` 共享临时路径竞争：各进程的局部计数器均从 0 开始。两份 fixture 统一使用已有 `tests::TempDir`，由 RAII 在资源对象退出后回收，移除自建路径计数与手工清理。没有修改资源生产代码。连同前述两个 Editor fixture，本轮共修正四份测试文件。

| 日志标识（`build/watchdog-logs/`） | 实际结果 |
|---|---|
| `20260908-024626-wsl` | GCC：定向相机 1/1；unit 3857，27 skipped、0 failed；integration 26/26；exit 0。 |
| `20260908-025133-run_wsl_linux_verification` | Clang 全部 1260 构建步骤、18 shader 校验、include/build-graph 检查通过；随后 4 条资源 fixture 失败，整个脚本 exit 1，不将此脚本记为通过。 |
| `20260908-031354-wsl` | Clang 重建资源 fixture；24 条 parallel=4、repeat until-fail:10 全通过；完整 unit 3857，27 skipped、0 failed；integration 26/26；exit 0。 |
| `20260908-031825-wsl` | GCC 重建资源 fixture；24 条 parallel=4、repeat until-fail:10 全通过；exit 0。 |
| `20260908-024929-with_msvc_env` / `20260908-025028-with_msvc_env` | Windows 两个 Editor fixture 重建成功，15/15 通过。 |
| `20260908-031933-with_msvc_env` / `20260908-032051-with_msvc_env` | Windows 两个资源 fixture 重建成功，24 条 parallel=4、repeat until-fail:10 全通过。 |

Linux 的 27 skipped 保留在日志中，未改成通过；非 GPU 闸与 GPU strict-no-skips 是不同验收面。GCC/Clang CTest 的实际目录分别为 `/home/dministrator/duct-verification/gcc` 与 `/home/dministrator/duct-verification/clang`，没有把旧 NTFS 构建树结果混入本次证明。Windows 全量后的修改仅涉及测试、验证脚本和文档；通过上述 39 条定向测试覆盖这些 fixture 修改，没有声称又跑了一次全量。

### 复核裁决与剩余验收

本轮已检查真实 runtime → source Capture → CPU 提取/GPU 准备 → Forward composition → geometry/ObjectMask → PostChain → output 路径，以及失败时输入/graph binding 的失效和生命周期。修复列表与逐项证据见上方接手复核章节。既有 Forward 产品画面恢复冻结基线；新增架构接口的存在不代表 Deferred 算法已实现，也不预先承诺其未来全部 RHI 需求。

执行者可处理的代码问题、平台构建和自动测试已收尾，状态为 **实现完成待独立复核**。当前唯一尚未执行的产品验收是用户保留的正式 Editor 人工视觉：空场景、有内容、相机、grid、不透明选中与遮挡、resize、场景重载、已有浮动窗口。该项及最终人工验收保持未签，**不是整体验收完成**。生成内容一致的证明不能替代禁止提交条件下未通过的 git cleanliness 检查。

### 最终工作树快照

最终快照目录为 `build/verification/render-stack-final-review-20260908/`；`tracked.patch` 保存相对 HEAD 的全部 tracked 改动，`untracked.zip` 保存所有未忽略的新文件，`snapshot-manifest.json` 保存路径和 SHA256。必须合用，不能仅用 patch 还原这批实现。原 `render-stack-review-20260908/` 历史快照保留。


### 2026-09-08 定向修复期间的验收状态更正

后续 review 发现 F01～F08，新的修复事实以 `render-stack-repair-execution-record.md` 为准。上文历史测试与快照记录保留，不能作为新修复的测试结果。
原 verification-summary.json 的 manual_visual_signed=true 没有可追溯维护者确认，且与本记录末尾“未签”矛盾。字段更正为 null/unconfirmed，附 previous_value=true 和更正原因；这不是代理重新签核，也不否认历史自动测试。维护者随后于 2026-09-08 对正式 Workspace 给出真实确认，记录在定向修复证据中，不是对本段历史误签的回写。RA-7 当前不得视为整体验收完成。


### 2026-09-08 定向修复最终追加

后续 FIX-1～FIX-5 已实现并测量，Windows 4039、ASan/UBSan 108 通过；Linux 两编译器结果与 27 条平台跳过分别保留。2026-09-08 亮屏严格 GPU 已 80/80，维护者已确认正式 Workspace 人工视觉；记录在定向修复证据中。这不是 RA-7/修复的整体验收完成；独立复核仍开放。当前状态以 [定向修复执行记录](render-stack-repair-execution-record.md) 和对应 verification-summary 为准，历史通过记录不等于当前验收通过。
