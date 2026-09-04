# Batch RF-13 — Post Chain, Semantic Resources, and Temporal Foundation Spec

> **Status**：active executable spec
> **Depends on**：RF-12
> **Architecture authority**：
> [`ADR-0003`](../adr/0003-render-stack-scene-pipeline-and-extension-boundaries.md) and
> [`Render Stack Architecture Convergence Plan`](render-stack-architecture-convergence-plan.md)
> **Scope**：pipeline-owned PostChain、第一批 typed semantic resource contracts、history lifecycle、
> bloom、color/look separation、TAA/reconstruction foundation、motion vectors、MSAA/HDR output gates。
> **Language**：Chinese

## 1. 目标

把 `duct_postprocess` 从 standalone Reinhard tonemap pass 升级为 selected pipeline-owned
`PostChain`，并用真实 Post consumers 建立第一批 semantic resource contract。

RF-13 结束后：

- Tonemap 是 PostChain 中的正式 pass，不再是 Forward backend 中难以替换的孤立步骤；
- Post pass 只通过 typed semantic/resource contract 获取输入，不读取 concrete Forward private
  targets；
- history resource 由 pipeline/FrameGraph lifecycle显式拥有；
- Creative Look、Tonemap 和 Display Mapping语义分离；
- TAA/reconstruction是受控单链，不是多个“AA provider”任意同时运行；
- selected post/reconstruction功能缺输入或能力时，setup/resolution显式失败或按已声明政策降级；
- semantic contract可以被后续 Lighting、Environment、Geometry和Editor debug复用。

本批次不是全量 Render Feature SDK。它只在 Tonemap、Bloom、Temporal/Exposure 等真实消费者压力下
建立必要的最小合同。

## 2. 非目标

- 不实现完整 cinematic renderer 或 path tracer。
- 不建立通用 engine plugin runtime。
- 不让 PostPass 绕过 FrameGraph resource declarations。
- 不把 TAA history放在 app/editor globals。
- 不承诺 skinned motion vectors，除非 animation/GPU skinning previous/current pose 真正执行。
- 不把 scene-linear HDR color 等同于 scRGB/HDR10 display output。
- 不用裸字符串 target name 或 concrete `ForwardFrameTargetManager` 字段作为 public semantic API。
- 不把 Compatibility Mode、legacy callback或 arbitrary pass index作为长期插入机制。
- 不在只有 Tonemap 一个真实 pass时建立过度泛化 registry；Bloom成为第二个正式消费者后再固定
  registry shape。

## 3. 当前仓库事实

- `engine/rendering/postprocess/tonemap_pass.*` 存在，当前是 Reinhard tonemap v0。
- Forward 当前拥有 SceneColor/SceneDepth/ViewportColor composition。
- FrameGraph已经表达 pass、resource、access、transient lifetime和physicalization。
- `RenderItem`有 motion data placeholder。
- Editor selection outline已需要 SceneDepth与ViewportColor，但它仍属于 narrow overlay，不是
  PostChain owner。
- 当前 `RenderCapability`主要描述 output/frame-level能力，不能替代 semantic catalog。
- 当前没有成熟 history resource、TAA、Bloom或color grading runtime contract。

## 4. Real entry path

```text
ResolvedRenderStack / selected pipeline
  -> View / ViewFamily
  -> scene-linear color, depth, velocity and exposure inputs
  -> PostChain resolution
  -> typed semantic handles
  -> FrameGraph pass declarations
  -> pipeline-owned history resources
  -> viewport/swapchain/display output
```

Hard invariants:

- PostChain由selected RenderPipeline拥有。
- semantic descriptor描述意义；FrameGraph resource handle描述当前图中的实例，两者不能混用。
- history scope至少绑定 pipeline instance + view identity + extent/sample/format contract。
- missing required semantic在graph build之前失败。
- optional downgrade必须已存在于resolved stack并进入diagnostics。
- Creative Look不负责display transfer function；Display Mapping不负责项目艺术look。
- reconstruction chain同一输出最多一个active temporal/spatial owner。
- static/rigid motion-vector closure必须真实；skinned路径不得伪装成功。
- MSAA和HDR display只有真实resolve/output能力与测试时才可被接受。

## 5. File targets

- `engine/rendering/postprocess/**`
- `engine/rendering/render_core/**`
- `engine/rendering/render_runtime/**` only for neutral controls/diagnostics
- `engine/rendering/pipelines/forward/**`
- `engine/rendering/frame_graph/**`
- `engine/rendering/shader_system/**` only for package/variant contracts
- `shaders/post/**`
- `tests/unit/rendering/postprocess/**` or current rendering tests
- `tests/integration/rendering/**`
- `tests/data/rendering/golden/**`
- relevant architecture docs

## 6. Contracts to define

### 6.1 Minimal semantic catalog

Define a typed/versioned catalog for the semantics actually consumed in this batch:

- `RenderSemanticId`
- `RenderSemanticContractVersion`
- `RenderSemanticScope`
- `RenderSemanticDesc`
- `ResolvedSemanticResource`
- `ResolvedSemanticResourceSet`
- `RenderSemanticDiagnostics`

Initial semantic ids:

```text
SceneColorHdr
ViewportColor
SceneDepthDevice
MotionVectors
Exposure
CreativeColor
DisplayColor
```

Add `SceneDepthLinear` only if a real consumer is implemented in this batch. Do not add speculative catalog
entries without a current consumer.

Each `RenderSemanticDesc` must state:

- scope: View / ViewFamily / Output；
- format class；
- color/coordinate space；
- extent policy；
- sample policy；
- history policy；
- producer cardinality；
- access class；
- supported view purposes。

Examples:

- `SceneColorHdr`：scene-linear working space、pre-exposure convention、alpha semantics。
- `SceneDepthDevice`：device depth、compare/reverse-Z convention、sample policy。
- `MotionVectors`：direction、unit、jitter inclusion and invalid-pixel convention。
- `DisplayColor`：output/display-referred contract，not creative grading input。

### 6.2 Post and history contracts

Define:

- `PostChain`
- `PostChainDesc`
- `PostProcessPass`
- `PostPassDescriptor`
- `PostPassRegistry` only after Tonemap + Bloom are real consumers
- `PostPassInputDesc`
- `PostPassOutputDesc`
- `PostHistoryResourceDesc`
- `PostHistoryKey`
- `PostHistoryInvalidationReason`
- `TemporalJitterSequence`
- `MotionVectorPolicy`
- `ReconstructionPolicy`
- `MsaaResolvePolicy`
- `HdrOutputPolicy`
- `ExposureSettings`
- `CreativeLookSettings`
- `DisplayMappingSettings`
- `ColorGradingSettings`
- `PostDiagnostics`

### 6.3 Post pass descriptor

Must declare:

```text
stable id + version
supported pipeline families
supported view purposes
required semantics
optional semantics
produced semantics
history requirements
ordering constraints
required RHI capabilities
cook/shader package identity
```

It must not expose:

- `TraditionalGeometryBackend*`
- `ForwardFrameTargetManager*`
- backend-private attachment names
- persistent raw RHI handles
- arbitrary callback access to pipeline private state

## 7. Implementation order

1. Define the minimal semantic descriptor/types with no speculative global registry。
2. Wrap current Forward targets as pipeline-owned semantic producers。
3. Move tonemap into `PostChain` as first formal pass。
4. Implement Bloom as the second real Post pass。
5. Only then establish the minimum `PostPassRegistry`/ordering contract shared by both。
6. Separate scene-linear input、Creative Look、Tonemap and Display Mapping outputs。
7. Add history resource contract and resize/format/sample/view invalidation。
8. Add deterministic exposure inputs/debug controls。
9. Add velocity/motion-vector semantic using RF-04 data。
10. Implement static/rigid motion-vector path。
11. Add TAA/reconstruction with deterministic jitter and validated history。
12. Add MSAA resolve policy; reject unsupported sample counts。
13. Add HDR output policy; distinguish offscreen HDR from HDR display swapchain。
14. Add semantic/pass/history diagnostics and debug views。
15. Add deterministic golden profiles and artifacts。

## 8. Ordering model

Post passes must not depend on “pass #17” or concrete function call order.

Use:

- typed required/produced semantics；
- explicit dependency edges；
- a small stable set of Post stages only where data dependency alone is insufficient。

Candidate stages:

```text
PreExposure
PreReconstruction
PostReconstruction
PreTonemap
CreativeLook
Tonemap
DisplayMapping
FinalOutput
```

Do not expose all internal Forward passes as public insertion anchors.

## 9. Error handling

Fail visibly for:

- missing required semantic；
- duplicate unresolved single-producer semantic；
- incompatible semantic contract version；
- pass reads/writes undeclared FrameGraph resource；
- history key mismatch after resize/format/sample/view change；
- TAA selected without valid depth/motion/history；
- two reconstruction owners selected for one output；
- MSAA requested without color/depth resolve path；
- HDR display requested without backend/swapchain capability；
- unsupported color grading LUT format；
- Post pass shader package/variant missing；
- skinned motion vectors claimed without executable pose history；
- Creative Look and Display Mapping connected in an invalid order。

No implicit disable unless the resolved stack explicitly selected a diagnosed optional downgrade。

## 10. Tests

Cover:

- semantic descriptor validation；
- semantic contract version mismatch；
- single-producer and missing-producer errors；
- tonemap migrated into PostChain；
- Bloom as second real registry consumer；
- pass input/output declarations；
- pass order from semantics/dependencies；
- no access to undeclared resources；
- history reset on resize/format/sample/view change；
- Creative Look vs Display Mapping separation；
- TAA rejects missing motion/depth/history；
- static/rigid motion vectors；
- skinned motion path explicit unavailable state；
- duplicate reconstruction owner rejected；
- MSAA resolve capability gate；
- HDR scene color vs HDR display output distinction；
- deterministic camera/exposure/time/jitter profile；
- Vulkan and D3D12 shader/resource contracts。

Required targets:

```text
duct_test_render_semantics
duct_test_postprocess
duct_test_post_chain
duct_test_post_history
duct_test_taa
duct_test_motion_vectors
duct_test_msaa_resolve
duct_test_hdr_output
duct_test_postprocess_golden
duct_test_tonemap
duct_test_bloom
```

## 11. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_render_semantics
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_post_chain
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_post_history
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_taa
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_(render_semantics|postprocess|post_chain|post_history|taa|motion_vectors|msaa_resolve|hdr_output)$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja-gpu-assets
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu
python tools\ci\run_gpu_rendering_gate.py --preset debug-gpu --manifest tools\ci\rendering_gpu_gate_manifest.json --strict-no-skips
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 12. Acceptance criteria

- Tonemap and Bloom are pipeline-owned PostChain passes。
- Minimal semantic catalog is typed、versioned、scoped and used on real product path。
- Post passes cannot read concrete Forward private targets。
- history lifecycle and invalidation are explicit。
- Creative Look、Tonemap and Display Mapping are separate contracts。
- selected reconstruction chain is unique and validated。
- static/rigid motion-vector path is real；skinned gap is explicit。
- MSAA/HDR display support cannot remain placeholder。
- deterministic golden profile includes camera、time、exposure、jitter and stack identity。
- Vulkan/D3D12 gates are independent and strict。

## 13. Stop conditions

- Post history lives in app/editor globals。
- semantic id is a bare string with undefined format/space/history semantics。
- a pass obtains raw target through concrete Forward/private pointer。
- PostChain becomes a generic callback list。
- Tonemap remains special-cased outside the same pass contract after Bloom exists。
- multiple reconstruction passes can write the same final output without resolution。
- TAA uses hidden previous-frame state。
- skinned motion is faked from rigid transform。
- unsupported MSAA/HDR is exposed as selectable。
- this batch attempts to implement whole Render Feature/plugin runtime。
