# Batch RF-14 — Lighting and Environment Domain Foundation Spec

> **Status**：active executable spec
> **Depends on**：RF-13
> **Architecture authority**：
> [`ADR-0003`](../adr/0003-render-stack-scene-pipeline-and-extension-boundaries.md) and
> [`Render Stack Architecture Convergence Plan`](render-stack-architecture-convergence-plan.md)
> **Scope**：standard light data、LightingSystem、shadow techniques、indirect-lighting/reflection
> contributions、SkyModel、EnvironmentLightingSource、Atmosphere seam、debug/capability resolution。
> **Language**：Chinese

## 1. 目标

把 current single-directional-light + environment/IBL v0 提升为两个职责清楚的组合 owner：

```text
LightingSystem
  -> direct light data/evaluation
  -> shadow techniques
  -> indirect-lighting contributions
  -> reflection contributions

EnvironmentSystem
  -> SkyModel
  -> AtmosphereTechnique
  -> EnvironmentLightingSource
  -> fog/aerial-perspective semantics
```

RF-14 结束后：

- Directional/Point/Spot 等 light 是标准 Scene data，不依赖插件才能存在；
- direct lighting、shadow、indirect lighting、reflection 的 cardinality与组合规则明确；
- visible sky 与 environment lighting source 可以分离；
- HDRI Sky 与 Procedural Sky 是两个真实 `SkyModel` 消费者；
- Environment selection、sky draw、IBL binding/residency不再由
  `scene_renderer` private cache/system作为最终 owner；
- GI/Reflection不被简化为单个全局 provider；
- missing required technique/asset/semantic显式失败；
- optional downgrade只通过 resolved stack policy发生。

本批次建立 domain foundation，不承诺完整 production GI、ray-traced lighting或physical
atmosphere实现。

## 2. 非目标

- 不实现完整 DDGI/SDFGI/Lumen-like/RTGI solution。
- 不实现完整 RT shadows/reflections，除非作为明确的额外真实 technique slice。
- 不建立全局 `GIProvider`、`ReflectionProvider`、`EnvironmentProvider` 单例槽。
- 不把 `DisabledGI`、stub、test double当成第二个真实实现来证明 registry。
- 不强迫 visible sky 与 IBL source相同。
- 不把 physical atmosphere压成“返回一张cubemap”。
- 不让 Scene Renderer private cache拥有长期 environment/IBL policy。
- 不在缺少 Environment 时偷偷绑定默认 HDRI/sky。
- 不启动通用 plugin runtime或动态加载。
- 不为了未来可能存在的技术一次性增加无消费者的 semantic/catalog entries。

## 3. 当前仓库事实

- `render_lighting.*`、`render_environment.*` 与相关 systems存在。
- Scene/Resource有 `.ductenv` / `EnvironmentResource` / `EnvironmentComponent`。
- Forward当前支持单 directional direct-light PBR + HDRI skybox/IBL。
- `.ductenv`当前将 environment cubemap、irradiance、prefilter和BRDF LUT放在一个资源中。
- `GpuEnvironmentCache` / `RenderEnvironmentSystem`目前参与sky/IBL路径。
- real-model GPU E2E覆盖当前skybox/IBL候选。
- RF-13应提供第一批typed semantic resource contract。
- 当前没有多light GPU buffer、shadow system、真实动态GI或程序化天空产品路径。

## 4. Real entry path

```text
Scene light/environment components
+ cooked light/environment/sky assets
+ ResolvedRenderStack
  -> light/environment extraction
  -> LightingSystem / EnvironmentSystem resolution
  -> renderer-side persistent state and frame data
  -> required semantics / shared services
  -> selected pipeline FrameGraph passes
  -> material lighting consumption
  -> post/output
```

Hard invariants:

- Pipeline拥有frame composition；domain systems拥有各自策略与数据组合。
- Scene data与render technique分离。
- direct light extraction不得隐式“选第一个有效light”掩盖冲突。
- required semantic producer唯一且已解析。
- composable indirect/reflection贡献必须定义coverage、priority/blend/fallback。
- visible sky、ambient diffuse和specular environment source可分别配置。
- no-environment policy仍是显式产品选择。
- environment/sky/IBL assets经过RF-12 cooked path。
- providers/techniques不暴露backend-private对象给public/editor层。
- optional downgrade进入diagnostics；required缺失abort setup或frame build。

## 5. File targets

- `engine/rendering/lighting/**`
- `engine/rendering/shadows/**`
- `engine/rendering/environment/**` or repo-consistent existing ownership
- `engine/rendering/gi/**` only for real contribution contracts/implementations
- `engine/rendering/reflections/**` only for real contribution contracts/implementations
- `engine/rendering/sky/**`
- `engine/rendering/scene_renderer/**` migration points
- `engine/rendering/pipelines/forward/**`
- `engine/rendering/render_core/**` for minimal semantic/capability extension
- `engine/rendering/render_assets/**`
- `engine/resource/resource_types/**`
- `shaders/**`
- `tests/unit/rendering/lighting/**`
- `tests/unit/rendering/environment/**`
- `tests/integration/rendering/**`
- relevant architecture docs

新增 engine static library仍须满足当前默认产品路径真实消费者准入；不能按目录清单机械建库。

## 6. Contracts to define

### 6.1 Light data and direct lighting

- `LightType`
- `DirectionalLightData`
- `PointLightData`
- `SpotLightData`
- `LightCommonData`
- `ExtractedLightSet`
- `GpuLightBufferLayout`
- `DirectLightingPolicy`
- `LightingDiagnostics`
- `DebugLightingView`

Scene components保持pure data。Renderer extraction负责：

- stable source scene identity；
- world-space position/direction；
- physically/artistically defined intensity units；
- range/cone；
- layer/channel mask；
- shadow request；
- validity diagnostics。

### 6.2 Shadow techniques

- `ShadowTechniqueId`
- `ShadowTechniqueDescriptor`
- `ShadowRequest`
- `ResolvedShadowRoute`
- `ShadowMapAtlasDesc`
- `ShadowVisibilitySemantic`
- `ShadowDiagnostics`

Shadow不是全局只能选一个实现。Resolution至少允许按：

- light type；
- view purpose；
- quality profile；
- hardware capability；
- material/pass participation

选择技术。Directional CSM/atlas可以作为第一真实产品路径。Contact或RT shadow只有真实实现时才加入
registry/combination contract。

### 6.3 Indirect-lighting contributions

- `IndirectLightingContributionId`
- `IndirectLightingContributionDesc`
- `IndirectLightingCoverage`
- `IndirectLightingCompositionPolicy`
- `IndirectDiffuseSemantic`
- `AmbientOcclusionSemantic`
- `BentNormalSemantic`
- `IndirectLightingDiagnostics`

可能的长期来源：

- environment diffuse IBL；
- baked lightmap；
- probe/DDGI；
- screen-space indirect；
- ray-traced indirect。

本批次最低真实贡献是当前 environment diffuse IBL。只有第二个真实贡献存在时，才固定通用
contribution registry/combiner。`None`不算第二实现。

### 6.4 Reflection contributions

- `ReflectionContributionId`
- `ReflectionContributionDesc`
- `ReflectionCoverage`
- `ReflectionFallbackChain`
- `IndirectSpecularSemantic`
- `ReflectionDiagnostics`

长期允许显式链：

```text
screen-space
  -> ray traced
  -> local reflection probe
  -> sky/environment
```

当前 environment prefiltered specular可作为一个真实来源，但不提前宣称完整 hybrid reflection
system已实现。

### 6.5 Environment composition

- `EnvironmentState`
- `SkyModelId`
- `SkyModelDescriptor`
- `SkyAsset`
- `SkyFrameData`
- `EnvironmentLightingSource`
- `EnvironmentLightingResourceSet`
- `AtmosphereTechniqueId`
- `AtmosphereFrameData`
- `EnvironmentDiagnostics`

#### Required first-party SkyModels

1. `HdriSkyModel`
   - background sky radiance；
   - optional sky-derived diffuse/specular IBL；
   - cooked `.ductenv` migration path。

2. `ProceduralSkyModel`
   - adjustable sky/horizon/ground/sun parameters；
   - real product draw path；
   - deterministic test time/sun inputs；
   - optional environment-lighting bake/update policy explicitly stated。

只有这两个真实 model都进入产品路径后，建立 `SkyModelRegistry` 才符合第二实现准入。

#### Atmosphere semantics

Physical atmosphere future seam应能产生：

- `AtmosphericTransmittance`
- `AerialPerspective`
- optional `SkyRadiance`
- sun/ground interaction data

但没有真实消费者/实现时，不新增完整 `AtmosphereRegistry`。简单 Procedural Sky不需要伪装成
完整 atmosphere。

#### Environment lighting source

必须允许：

```text
Visible sky = Procedural / Physical / Black
Environment lighting = same sky / external HDRI / probes / constant / disabled
```

当前 `.ductenv`可以继续捆绑background+IBL payload作为一种资产，但架构不假设所有SkyModel都必须
返回cubemap或所有IBL都来自visible sky。

## 7. Semantic requirements

RF-14可消费/产生的语义按真实实现逐步加入RF-13 catalog：

Inputs候选：

- SceneDepthDevice / Linear only when required；
- SurfaceNormals / MaterialProperties；
- View data；
- Light set；
- optional DepthPyramid；
- optional RayTracingScene。

Outputs候选：

- DirectLighting；
- ShadowVisibility；
- IndirectDiffuse；
- IndirectSpecular；
- AmbientOcclusion；
- BentNormal；
- SkyRadiance；
- AtmosphericTransmittance；
- AerialPerspective。

每个新增semantic必须有真实producer+consumer与versioned contract；不要一次性把候选全部加入中央
enum。

## 8. Implementation order

1. Define standard light data model and extraction validation。
2. Add GPU light buffer layout and multiple-light product path。
3. Move current direct-light state out of single-light shader-special-case ownership。
4. Define Environment composition owner and migrate current environment extraction。
5. Implement `HdriSkyModel` through cooked EnvironmentAsset/residency。
6. Implement real `ProceduralSkyModel` product path。
7. Establish SkyModel registry only after both models are live。
8. Separate visible sky selection from EnvironmentLightingSource。
9. Move IBL binding/residency final policy out of SceneRenderer private cache。
10. Add first shadow technique foundation and atlas contract。
11. Express current environment diffuse/specular as indirect/reflection contributions without
    prematurely building empty global registries。
12. Add explicit unsupported state for advanced GI/RT techniques。
13. Add semantic/capability diagnostics and debug views。
14. Add independent lighting、shadow、sky/environment golden tests。
15. Update editor render/environment settings projection only through public models。

## 9. Error handling

Fail visibly for:

- invalid/non-finite light data；
- duplicate unique directional/sun role where policy permits only one；
- GPU light buffer layout/version mismatch；
- selected shadow technique unsupported；
- shadow atlas invalid/out of range；
- required semantic missing；
- multiple unresolved single-producer SkyModel/Atmosphere semantic；
- required environment/sky asset missing；
- multiple active EnvironmentComponent under one-active policy；
- environment asset schema/cook mismatch；
- technique consumes missing residency handle；
- visible sky and environment lighting source reference incompatible contracts；
- contribution chain cycle or undefined composition；
- required advanced GI selected while no implementation exists。

No default HDRI、first-valid-light selection、inert descriptor or silent technique fallback unless an explicit
resolved policy authorizes and diagnoses it。Editor/test `AllowNoEnvironment` remains a named policy, not
product default。

## 10. Tests

Cover:

- extraction for Directional/Point/Spot；
- invalid/multiple light diagnostics；
- GPU light buffer layout；
- shadow technique/atlas validation；
- current environment asset through cooked/residency path；
- HDRI SkyModel product output；
- Procedural SkyModel product output；
- SkyModel registry contains two real implementations；
- visible sky and environment lighting source separation；
- background black + external HDRI lighting；
- sky visible + lighting disabled；
- no-environment explicit policy；
- contribution composition/priority/coverage validation；
- advanced GI unsupported state；
- semantic producer/consumer validation；
- Vulkan and D3D12 golden/smoke；
- editor/environment settings use public models only。

Required targets:

```text
duct_test_lighting
duct_test_light_extraction
duct_test_shadow
duct_test_environment
duct_test_sky
duct_test_render_semantics
duct_test_forward_pipeline
duct_test_gpu_real_model_e2e
duct_test_lighting_golden
duct_test_shadow_golden
duct_test_sky_golden
```

Do not create `duct_test_gi` solely around `Disabled`/unsupported stubs and call the domain complete. A GI target
becomes required when a real non-environment indirect technique exists。

## 11. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_lighting
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_environment
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_sky
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_shadow
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_(lighting|light_extraction|shadow|environment|sky|render_semantics|forward_pipeline)$"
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

- LightingSystem与EnvironmentSystem职责分离且由selected pipeline消费。
- Standard light model与multi-light GPU data真实工作。
- Shadow是domain technique，不是硬编码single implementation。
- HDRI 与 Procedural是两个真实SkyModel。
- visible sky 与 environment lighting source可分离。
- GI/Reflection 按 contribution语义设计，不是假全局provider。
- Environment/IBL 最终 policy不留在SceneRenderer private cache。
- required缺失显式失败；optional downgrade可诊断。
- public/editor 不 includebackend-private objects。
- lighting/shadow/sky goldens独立。
- Vulkan/D3D12产品路径都有证据。

## 13. Stop conditions

- `EnvironmentProvider`成为同时拥有sky、IBL、GI、fog、atmosphere的万能接口。
- `GIProvider`被实现成全局single slot并阻断hybrid contributions。
- `DisabledGI`被当作第二实现建立registry。
- HDRI 与 Procedural共用接口只剩`GetCubemap()`，导致physical atmosphere无路可走。
- visible sky和IBL source无法分离。
- SceneRenderer private cache仍是最终environment/IBL owner。
- missing asset/technique绑定默认资源。
- Feature或Editor读取Forward/private descriptors。
- 未有真实producer/consumer却批量扩展semantic enum。
- 本批次顺手启动plugin runtime或动态加载。
