# 0003 Render Stack、Render Scene、Pipeline 与扩展边界

## Status

accepted

## Context

Duct 当前产品渲染路径已经具备几个正确的长期边界：

- `SceneRenderer` 输出 backend-neutral 的 `RenderItemBatch` / `VisibilitySet`，不把 RHI draw
  command 暴露为 Scene extraction 合同。
- `RenderRuntimePipelineRegistry` + `RenderRuntimePipelineProvider` 允许产品选择具体
  `RenderPipelineInstance`，而 `render_runtime` 不反向依赖 Forward。
- FrameGraph 是 pass、resource state、barrier、transient lifetime、physicalization 与 execution
  的最终 owner。
- Forward 当前是唯一正式产品 pipeline；Traditional indexed geometry、StandardPBR、HDRI/IBL、
  Reinhard tonemap 是当前实现事实，不应自动升级为永久公共架构。
- Editor analytic grid 与 selection outline 已形成第二个 typed overlay consumer。当前
  `RenderOverlayMeshDraw` 只覆盖 renderer-ready opaque static indexed draws，并不构成通用
  Render Feature geometry API。
- runtime rendering path 明确禁止动态加载；未来第三方渲染扩展应优先采用 static-linked 或
  cook-time integration。

产品愿景要求 Duct 提供完整、可直接生产使用的官方 Renderer，同时避免把某一套 PBR、GI、Sky、
Tonemap、AA 和后处理组合固化成唯一“Duct 画面”。过去“Provider = 替换、Feature = 叠加、
Profile = 风格”的简化模型方向正确，但不足以表达真实的 cardinality、生命周期和 cook/runtime
边界：

- Geometry technique 与 Material model 会在同一帧同时存在多个，不是全局二选一。
- GI 与 Reflection 往往是多个有序 contribution 的组合，不是单个全局 provider。
- HDRI、简单 procedural sky 和 physical sky 首先是 Environment 资产/模型选择；完整 atmosphere
  还会提供 transmittance、aerial perspective 等多个 renderer semantics。
- Water、Terrain、Cloud、Particle 等复杂模块同时需要 Scene processing、cook、shader、
  graph passes、diagnostics 和可能的 auxiliary views，不能被压进一个万能 `RenderFeature`
  虚接口。
- 项目技术结构、硬件质量和艺术 look 的生命周期不同，不能合并成一个不断膨胀的 Profile 对象。

成熟引擎提供了有用证据，但 Duct 不照搬任何一个：

- Unity 将 active render pipeline、Render Pipeline Asset、质量覆盖和 renderer features 分开，
  同时明确不同 pipeline 的资产/代码兼容性不是自动成立。
- O3DE Atom 明确区分 Scene、Render Pipeline、View、Feature Processor 和 Pass；同一个 Scene
  可以挂接多条 Pipeline。
- Unreal 的 RDG 证明高层渲染工作应进入统一 Render Graph；Substrate 证明 Material/Shading
  灵活性必须贯穿 compiler、classification、runtime layout 和平台简化，不能只靠运行时 provider。
- Godot 区分 rendering method 与 rendering driver，并把 Panorama、Procedural、Physical Sky
  作为 Environment/Sky 资源模型，同时明确不同 renderer 支持不同 feature 集。

## Decision

### 1. 官方 Pipeline 是完整产品，不是空壳

Duct 必须提供一个完整的 first-party product render pipeline。它拥有整帧 composition、
domain orchestration、错误政策和基础可用能力。当前 Forward pipeline 是该产品路径的迁移源，
但 “Forward + StandardPBR + 当前 tonemap” 只是当前实现，不是永久视觉政策。

默认实现必须强且可生产；默认实现不等于唯一允许的画面风格。

### 2. 分离 RenderScene、View 与 RenderPipeline

长期 owner 模型固定为：

```text
game / editor scene state
  -> RenderScene
  -> View / ViewFamily
  -> RenderPipelineInstance
  -> FrameGraph
```

- `RenderScene` 持有 renderer-facing、跨帧的 Scene 数据与 feature-specific persistent state。
- `View` / `ViewFamily` 表达 Game、Editor、Shadow、Reflection、Probe、XR、Preview、Debug 等
  渲染用途、相机与 view-local history scope。
- `RenderPipelineInstance` 定义如何针对一个 RenderScene 和一组 View 构造、执行整帧工作。
- 同一个 RenderScene 可以被多条 Pipeline 或多个 View 以不同方式消费。
- 当前名为 `SceneRenderer` 的类仍是 extraction 迁移源，不得被误称为最终 pipeline owner；
  后续可以演化、拆分或被 RenderScene processors 吸收，但不通过薄 wrapper 假装完成目标架构。

### 3. 项目配置拆成三种资产

不得建立一个同时持有技术结构、平台质量、艺术 look 和 Scene Environment 的巨型
`RendererProfile`。持久配置至少分成：

- `RenderStackAsset`：pipeline family、启用的 feature modules、允许的 domain techniques、
  material model support、PostChain 结构和 required semantics。
- `RenderQualityProfile`：平台/硬件预算、分辨率、shadow/GI/AA/upscaling 质量和允许的显式
  downgrade/fallback。
- `LookProfile`：曝光、creative color transform、color grading、bloom character、风格阈值等
  可由 Camera/Volume 覆盖的艺术参数。

Sky、Atmosphere、Environment Lighting Source、Fog 等仍是 Scene Environment 资产/组件数据。
RenderStack 只规定支持与组合规则，不把当前场景内容硬编码进项目技术栈。

### 4. 引入 Render Stack Resolver，而不是只建注册表

Registry 只负责发现已静态链接或已 cook 的 descriptor。真正的组合 owner 是
`RenderStackResolver` / compiler：

```text
RenderStackAsset
+ RenderQualityProfile
+ installed static descriptors
+ RHI / pipeline capabilities
+ view purpose
  -> ResolvedRenderStack
```

`ResolvedRenderStack` 必须：

- immutable、versioned、hashed；
- 在 active pipeline instance 生命周期内稳定；
- 已完成依赖、冲突、cardinality、ordering、view-purpose 和 capability 验证；
- 已选择所有显式 fallback/downgrade；
- 已锁定 shader/cook variants 与 semantic resource producers；
- 不在每帧重新发现插件或重新做全局依赖求解。

### 5. 不建立一个万能 RenderFeature/Provider 继承体系

渲染扩展以“贡献什么”分类，而不是强迫一个模块只能属于一种类型。一个
`RenderFeatureModule` 可以同时提供：

- Scene/component/cook integration；
- `RenderSceneProcessor`；
- domain-specific technique contributions；
- FrameGraph pass factories；
- material/shading compiler/runtime integration；
- shader packages；
- semantic producers/consumers；
- diagnostics、debug views 和 tooling metadata。

以下是不同的 contract，不能被一个万能基类合并：

- Pipeline family；
- RenderScene processor；
- Geometry technique；
- Material model；
- Shadow technique；
- Indirect-lighting contribution；
- Reflection contribution；
- Sky model；
- Atmosphere technique；
- Post/reconstruction pass；
- Shared renderer service；
- Editor/debug overlay。

“Provider”可以在局部文档中作为普通描述词，但不作为覆盖所有 domain 的统一公共抽象。

### 6. Cardinality 由 domain contract 决定

固定以下长期原则：

| Domain | Cardinality / resolution |
|---|---|
| Pipeline family | 每个 pipeline instance 一个 |
| Geometry techniques | 同一帧多个，按 item/batch 确定性路由 |
| Material models | 同一帧多个，按 material classification 路由 |
| Shadow techniques | 可按 light/view 类型选择，并允许明确组合 |
| Indirect lighting | 多个有序 contribution，可按空间/距离/频率组合 |
| Reflections | 有序 hybrid chain，例如 SSR -> RT -> probe -> sky |
| Sky model | 每个 Environment 一个 active model |
| Atmosphere | 每个 Environment 零或一个主要系统，可产生多个 semantics |
| Graph/Post features | 多个有序 contribution |
| Tonemap/display mapping | 一个受控输出链 |
| AA/upscaling | 一个明确 reconstruction chain，fallback 必须预先解析 |

### 7. Geometry 是 per-item routing，不是全局 backend 开关

未来同一帧必须允许：

```text
static opaque      -> mesh-shader or GPU-driven indexed
legacy mesh        -> traditional indexed
skinned character  -> skinned geometry path
terrain            -> terrain clusters
particles          -> particle path
editor gizmo       -> editor/debug path
```

Profile 声明允许、偏好和 fallback policy；resolver 与 geometry domain 根据 asset payload、
material、view purpose 和 GPU capability 进行确定性路由。任何 fallback 必须在
`ResolvedRenderStack` 中显式存在并可诊断，不能运行时悄悄换路。

### 8. Material/Shading 是 compiler + cook + runtime 合同

StandardPBR、Unlit、Toon、Hair、Subsurface 等是 per-material model，可以同帧共存。Material
扩展必须定义：

- source schema 与 stable model identity；
- material compiler / shader variant generation；
- depth、shadow、opaque/transparent、motion-vector、lighting 等 pass participation；
- runtime classification、binding 和 platform simplification；
- cook key 与 compatibility validation。

不得把 Shading Model 简化为单个运行时虚函数或全局 provider slot。

### 9. GI、Reflection、Sky 与 Environment 的语义边界

- Direct lights 是 Scene core data，不要求安装插件才能创建 Directional/Point/Spot light。
- GI 属于 `IndirectLightingSystem`，由一个或多个 contribution 产生
  `IndirectDiffuse`、`AmbientOcclusion`、`BentNormal` 等语义。
- Reflection 属于独立的 ordered contribution chain，产生 `IndirectSpecular` 等语义。
- `SkyModel` 负责背景/sky radiance；HDRI、简单 Procedural、Physical Sky 可以是不同 model。
- `AtmosphereTechnique` 负责 transmittance、aerial perspective 等大气语义。
- `EnvironmentLightingSource` 可以来自 visible sky，也可以来自独立 HDRI/probe；visible sky 与
  IBL source 必须可分离。
- Environment 是组合 owner，不定义一个与 Sky、GI 平行且职责重叠的万能
  `EnvironmentProvider`。

### 10. Semantic Resource Contract 必须 typed、versioned、scoped

Feature 不得通过具体 pipeline 私有字段获取 SceneDepth、SceneColor、Normals、MotionVectors、
HiZ、ObjectMask 等资源。每个 semantic contract 至少定义：

- stable semantic id 与 contract version；
- Scene / View / ViewFamily / Output scope；
- format class、color/coordinate space；
- extent、sample、history policy；
- producer cardinality；
- access intent；
- supported view purposes。

例如 `SceneDepth` 必须区分 device depth、linear depth、reverse-Z、sample policy；
`MotionVectors` 必须定义方向、单位、jitter 约定；`SceneColor` 必须定义 working color space、
pre-exposure 和 alpha 语义。最终由 resolver 将 semantic 映射为当前 FrameGraph resource。

### 11. Shared Renderer Services 由多消费者共同解析

HiZ、GPU Scene、Temporal History、Light Clusters、Ray Tracing Scene/TLAS、noise/sampling 等
不是每个 Feature 私建一份。多个消费者声明同一 service/semantic 后，resolver 选择一个兼容
producer，并保证一帧只建立所需实例。

### 12. FrameGraph 仍是唯一 GPU work/lifetime owner

所有高层 feature、technique 与 post work 最终必须进入 FrameGraph。扩展不得建立第二套 pass
scheduler、barrier tracker、transient allocator 或 hidden history lifetime。

FrameGraph 不理解 GI、Water 或 Outline 的产品语义；它执行 resolver/pipeline 已经确定的 pass 和
resource contract。

### 13. RenderOverlay 保持窄，不升级为通用 Feature API

现有 `RenderOverlayPass` 只服务 editor/debug overlay 这类窄需求。其 phase 和
`RenderOverlayMeshDraw` 不得继续扩展成 Water、Cloud、GI、Decal、Post 或通用 geometry hook。

当前 selection outline 的长期迁移方向是：

```text
Editor selected SceneEntityIds
  -> ObjectMaskRequest
  -> active geometry techniques produce selected coverage
  -> ObjectMask semantic
  -> Outline composite
```

Outline 本身不应长期重放每一种 geometry backend 的 draw。当前
`RenderOverlayMeshDraw` 可作为 private/transitional editor seam 保留，但不得进入公共 Render Feature
合同。

### 14. Whole-pipeline replacement 继续是 Engine Internal SPI

`RenderRuntimePipelineProvider` 继续保留 Raster、Path Tracer、Experimental Renderer 等整套
pipeline replacement 能力，但暂不冻结为稳定公共 SDK/ABI。

runtime rendering path 不支持 `LoadLibrary` / `dlopen` 型动态加载。第三方高级渲染扩展优先采用：

- source/static-linked integration；
- build-time registration；
- cook-time shader/asset integration；
- versioned descriptors。

只有真实的第二、第三实现验证过 contract 后，某个 extension domain 才能公开为稳定 API。

### 15. 公开扩展前必须有两个 first-party Render Stack

至少交付并独立验证：

1. `ReferencePbrDesktop`
   - modern raster/Forward+ direction；
   - StandardPBR；
   - soft shadows；
   - environment/indirect lighting；
   - filmic/neutral output；
   - temporal reconstruction as supported。

2. `StylizedDesktop`
   - Toon/Unlit material path；
   - quantized or ramp lighting；
   - stylized/hard shadow policy；
   - procedural/graphic sky；
   - outline and custom color transform；
   - 不强制 filmic tonemap 或 TAA。

两者必须：

- 使用同一 RHI、FrameGraph 与 lifecycle；
- 不通过修改 `EngineContext`、中央 enum 或 pipeline private state 加 profile-specific 特例；
- 有独立 compatibility diagnostics、golden 和性能预算；
- Editor view、asset preview 和 material preview 能显式选择并遵守 stack。

### 16. Extension registry 遵守“第二个真实实现”准入规则

在某个 domain 只有一个真实实现时，不建立只含一个注册者的泛化 registry。新增第二个真实实现时，
先比较共同 contract，再一次性建立正确 registry/resolver surface。文档、stub、Disabled provider、
lab 或 test double 不算真实第二实现。

## Consequences

### Positive

- Duct 保留完整默认产品能力，同时避免把当前 PBR/Forward look 固化为永久身份。
- Scene、View、Pipeline、Feature state 和 FrameGraph lifetime 的 owner 清晰。
- Geometry、Material、GI、Reflection、Sky 等真实 cardinality 被表达，不会被一个万能 Provider
  抽象扭曲。
- RenderStack、Quality 和 Look 的 cook/cache/lifecycle 可以独立演化。
- 第三方扩展依赖 typed semantics 和 resolved stack，而不是具体 Forward/private RHI 对象。
- GPU-driven、Mesh Shader、Stylized、Path Tracer 等路线不要求推翻底层。

### Costs

- 在第二个真实实现出现前，部分注册表与公共 SDK 必须延后。
- RenderStack resolver、semantic contracts、material compiler/cook 和 tooling 是额外工程。
- 兼容性不是自动成立；扩展必须声明 pipeline family、view purpose、material/semantic 与平台要求。
- 多种 first-party stack 需要独立测试、golden、shader variant 和性能预算。

### Migration

- 当前 Forward、TraditionalGeometryBackend、StandardPBR、EnvironmentResource、tonemap 和 Overlay
  继续工作，作为迁移源，不要求一次性重写。
- RF-12 至 RF-18 按 `docs/plans/render-stack-architecture-convergence-plan.md` 收敛。
- 不因本 ADR 立即创建 `engine/plugin/**`、大型 registry、全量 provider hierarchy 或新 engine
  static library；每一步必须有默认产品路径真实消费者。

## Rejected alternatives

### Everything is a plugin

拒绝。它会在官方 Renderer 尚未成熟时冻结庞大 API/ABI，并把相互强耦合的 depth、material、
lighting、transparency、history 和 output 拆成无法验证的组合。

### One fixed renderer and one canonical look

拒绝。它不能满足 Duct 的产品愿景，并会把当前 StandardPBR、GI、Sky、Tonemap 和 TAA 选择固化成
引擎身份。

### One global Provider slot per rendering domain

拒绝。Geometry、Material、GI、Reflection 和 Shadow 的真实 cardinality并非全局一对一。

### Generalize RenderOverlay into RenderFeature

拒绝。Overlay 当前暴露的 phase/resource/draw seam 是 editor/debug 专用形状，无法覆盖
GPU-driven、Mesh Shader、skinning、terrain、particles、auxiliary views 和复杂 cook lifecycle。

### Public whole-renderer replacement now

拒绝。内部 seam 保留，但在多个真实 pipeline 和 material/feature 组合验证之前不承诺稳定 public
contract。

## Related plans and modules

- `docs/plans/render-stack-architecture-convergence-plan.md`
- `docs/plans/batch-rf-12-render-asset-cook-pipeline-spec.md`
- `docs/plans/batch-rf-13-post-chain-temporal-foundation-spec.md`
- `docs/plans/batch-rf-14-lighting-shadows-gi-sky-spec.md`
- `docs/plans/batch-rf-15-gpu-driven-rendering-spec.md`
- `docs/plans/batch-rf-16-meshlet-mesh-shader-virtual-geometry-spec.md`
- `docs/plans/batch-rf-17-plugin-runtime-render-extensions-spec.md`
- `docs/plans/batch-rf-18-editor-tooling-debug-profiling-spec.md`
- `docs/architecture/01-core/03c-rendering-scene.md`
- `docs/architecture/01-core/03i-render-core.md`
- `docs/architecture/01-core/03j-render-runtime.md`
- `docs/architecture/01-core/03k-render-pipeline-forward.md`

## External evidence

- Unity active Render Pipeline Assets and quality overrides:
  https://docs.unity3d.com/6000.1/Documentation/Manual/srp-setting-render-pipeline-asset.html
- Unity URP custom rendering and Render Graph direction:
  https://docs.unity3d.com/6000.0/Manual/urp/customizing-urp.html
- O3DE Atom RPI Scene / Render Pipeline / View / Feature Processor:
  https://docs.o3de.org/docs/atom-guide/dev-guide/rpi/rpi-system/
- O3DE Atom frame data flow:
  https://docs.o3de.org/docs/atom-guide/dev-guide/frame-rendering/
- Unreal Render Dependency Graph:
  https://dev.epicgames.com/documentation/en-us/unreal-engine/render-dependency-graph-in-unreal-engine
- Unreal Substrate material architecture:
  https://dev.epicgames.com/documentation/en-us/unreal-engine/overview-of-substrate-materials-in-unreal-engine
- Godot renderer capability split:
  https://docs.godotengine.org/en/stable/tutorials/rendering/renderers.html
- Godot Environment and Sky materials:
  https://docs.godotengine.org/en/latest/tutorials/3d/environment_and_post_processing.html
