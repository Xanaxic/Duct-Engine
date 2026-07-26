# Batch RF-13 — Post Chain and Temporal Foundation Spec

> Status: active executable spec
> Depends on: RF-12
> Scope: PostChain, temporal resources, TAA foundation, bloom, color grading, motion vectors
> Language: Chinese

## 1. 目标

把 `duct_postprocess` 从 standalone Reinhard tonemap pass 升级为 pipeline-owned PostChain：pass registry, input/output contract, history resource lifecycle, bloom, color grading, TAA foundation, motion vectors, debug exposure and deterministic test profile hooks.

## 2. 非目标

- 不实现全量 cinematic renderer 或 path tracer。
- 不把 post passes 绕过 pipeline/FrameGraph resource declarations.
- 不把 TAA history lifetime 做成 app/editor side-channel.
- 不在没有 deterministic input profile 时承诺 strict golden equality.
- 不把 skinned motion vectors 声称为闭合，除非 animation/GPU skinning previous/current pose execution is delivered and tested in this batch or an explicit prerequisite.
- 不把 HDR scene color pipeline 等同于 scRGB/HDR10 display output without a real output/swapchain gate.

## 3. 当前 repo 事实

- `engine/rendering/postprocess/tonemap_pass.*` exists and current post-processing is v0 Reinhard tonemap.
- `docs/architecture/02-systems/16-post-processing.md` is the architecture doc.
- FrameGraph resource contract and industrialization should already exist from RF-03/RF-09.
- RF-04 introduced motion data placeholder in render items.

## 4. Real entry path

```text
ForwardRenderPipeline
  -> scene color/depth/velocity/material resources
  -> PostChain build
  -> FrameGraph pass declarations
  -> history resources
  -> final viewport/swapchain output
```

Hard invariants:

- PostChain is owned/accepted by the selected render pipeline.
- History resources are declared through FrameGraph/lifecycle, not global hidden state.
- Missing temporal inputs fail or explicitly disable selected post feature with diagnostics.
- Debug/quality downgrade is explicit capability negotiation.
- RF-13 closes static/rigid motion vectors; skinned motion vectors are a named dependency unless GPU skinning execution exists.
- MSAA sample counts and HDR output modes must be accepted only when resolve/output policy is implemented and verified.

## 5. File targets

- `engine/rendering/postprocess/**`
- `engine/rendering/pipelines/forward/**`
- `engine/rendering/frame_graph/**`
- `engine/rendering/render_core/**`
- `shaders/post/**`
- `tests/unit/rendering/postprocess/**` or current rendering tests
- `tests/integration/rendering/**`
- `tests/data/rendering/golden/**`
- `docs/architecture/02-systems/16-post-processing.md`

## 6. Contracts to define

- `PostChain`
- `PostProcessPass`
- `PostPassRegistry`
- `PostPassInputDesc`
- `PostPassOutputDesc`
- `PostHistoryResourceDesc`
- `TemporalJitterSequence`
- `MotionVectorPolicy`
- `MsaaResolvePolicy`
- `HdrOutputPolicy`
- `ExposureSettings`
- `ColorGradingSettings`
- `PostDiagnostics`

## 7. Implementation order

1. Move tonemap into `PostChain` as a pass.
2. Define pass input/output declarations compatible with RF-09 FrameGraph.
3. Add history resource contract and resize invalidation policy.
4. Add velocity/motion vector input path using RF-04 placeholder.
5. Implement bloom foundation.
6. Implement color grading LUT/curve placeholder with explicit unsupported cases.
7. Implement TAA foundation with deterministic jitter policy and history validation.
8. Implement static/rigid motion-vector generation and validation; reject or explicitly mark skinned motion vectors unavailable unless GPU skinning previous/current pose execution is present.
9. Add MSAA resolve policy:
   - support `sampleCount > 1` only when color/depth resolve resources and backend transitions are implemented.
   - otherwise reject MSAA setup with a visible diagnostic.
10. Add HDR output policy:
    - preserve scene-linear HDR color through PostChain.
    - gate scRGB/HDR10 display output separately from offscreen HDR color.
11. Add debug views for post inputs/outputs.
12. Add tests/golden gates with deterministic input profile.

## 8. Error handling

Fail visibly for:

- missing required pass input
- invalid history resource after resize without reset policy
- TAA selected without motion/depth inputs
- MSAA requested without resolve support
- HDR display output requested without backend/swapchain capability
- unsupported color grading LUT format
- post pass attempts undeclared resource access

No silent disabling of selected post feature unless capability negotiation records explicit downgrade.

## 9. Tests

Cover:

- tonemap migrated into PostChain.
- pass input/output validation.
- history reset on resize.
- TAA rejects missing motion/depth.
- TAA static/rigid motion vector path is covered; skinned motion path is either tested through GPU skinning or reported unavailable.
- MSAA resolve accepts only implemented sample counts and rejects unsupported modes visibly.
- HDR output policy distinguishes HDR scene color from HDR display swapchain output.
- bloom pass declares resources correctly.
- deterministic post test profile locks camera, exposure, seed/time/interpolation.

Required targets:

```text
duct_test_postprocess
duct_test_post_chain
duct_test_taa
duct_test_frame_graph
duct_test_msaa_resolve
duct_test_postprocess_golden
duct_test_tonemap
duct_test_bloom
duct_test_hdr_output
```

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_postprocess
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_post_chain
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_taa
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_frame_graph
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_msaa_resolve
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_postprocess::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_post_chain::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_taa::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_frame_graph::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_msaa_resolve::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_postprocess::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_post_chain::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_taa::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_frame_graph::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_msaa_resolve::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_postprocess_golden::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_tonemap::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_bloom::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_taa::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_hdr_output::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_postprocess_golden::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_tonemap::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_bloom::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_taa::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_hdr_output::"
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 11. Acceptance criteria

- Tonemap is a PostChain pass.
- Temporal/history resources are explicit and validated.
- Selected post features fail visibly when inputs/backend support are missing.
- Deterministic test profile is documented and used by golden tests.
- Post passes cannot bypass FrameGraph access declarations.
- GPU targets used by `debug-gpu` are registered with the `gpu` label, plus backend/window labels where applicable.
- Static/rigid motion-vector closure is explicit; skinned motion vectors are either truly implemented with skinning execution or reported as a dependency.
- MSAA/HDR support cannot remain placeholder text: unsupported setup fails visibly, supported setup has resolve/output gates.

## 12. Stop conditions

- If post history lives in app/editor globals, stop and move it to pipeline/FrameGraph lifecycle.
- If TAA requires hidden previous-frame state not represented in `RenderFrameLifecycle`, repair lifecycle/history contract.
- If skinned motion vectors are required for a TAA gate but animation/GPU skinning is not executable, mark that gate out of RF-13 closure instead of faking static motion.
- If MSAA or HDR output is exposed in public setup without resolve/output implementation, reject setup before marking RF-13 complete.
- If golden tests depend only on manual inspection, add artifacts/thresholds first.
