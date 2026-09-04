# Render Stack Architecture Convergence Plan

> **Status**：approved macro plan
> **Decision authority**：[`ADR-0003`](../adr/0003-render-stack-scene-pipeline-and-extension-boundaries.md)
> **Baseline**：`main @ 2c52bf90f3e83ae2f7b2b5969f70e54acf900490`
> **Target diagram**：[`docs/reference/rendering/duct-render-stack-architecture.svg`](../reference/rendering/duct-render-stack-architecture.svg)
> **Scope**：收敛 Duct 的 RenderScene、View、RenderPipeline、RenderStack、Material、Technique、
> Semantic Resource 与扩展边界；协调 RF-12 至 RF-18。
> **Nature**：这是活跃宏观计划，不是“立即建立全量插件框架”的授权。

---

## 1. 结论

Duct 的长期渲染产品模型固定为：

```text
Project / Cook Configuration
  -> Render Stack Resolver
  -> ResolvedRenderStack
  -> RenderScene
  -> View / ViewFamily
  -> Official Duct RenderPipeline
  -> FrameGraph
  -> GPU Runtime / RHI
```

官方 RenderPipeline 必须完整、可生产使用，不是空壳。Duct 不定义强制的唯一视觉风格；项目画面由
`RenderStackAsset`、Material/Shading、Scene Environment、domain techniques、Render Features、
`RenderQualityProfile` 与 `LookProfile` 的受控组合决定。

Whole-pipeline replacement 继续由现有 `RenderRuntimePipelineProvider` 作为 engine-internal SPI
保留，但在多个真实 pipeline 验证前不冻结为稳定 public SDK/ABI。

本计划纠正以下过度简化：

- 不把所有扩展压进一个 `RenderFeature` 或 `Provider` 基类。
- 不把 Geometry、Material、GI、Reflection 当成全局一对一 provider slot。
- 不把技术结构、硬件质量、艺术 look 和 Scene Environment 合成一个巨型 Profile。
- 不把当前 `RenderOverlayPass` / `RenderOverlayMeshDraw` 扩展成通用渲染插件 API。
- 不在只有一个真实实现时预建大型 registry、plugin runtime 或十一态生命周期。
- 不把 static-linked extension 误写成 runtime dynamic loading。

---

## 2. 与现有 RF plans 的权威关系

本计划与 ADR-0003 是 RF-12 至 RF-18 的架构上位约束。

在各 RF spec 完成逐条重写前，若出现冲突，按以下优先级执行：

```text
AGENTS.md / project overrides
  > ADR-0003
  > 本宏观计划
  > 单个 RF spec
  > 历史/归档计划
```

这不授权 Agent 跳过单个 RF spec 的 executable acceptance、错误政策或测试门槛。它只修正
domain ownership、cardinality、extension timing 和长期 public contract。

---

## 3. 当前仓库事实

### 3.1 已存在且应复用

- `render_runtime::RenderRuntimePipelineRegistry`
- `render_runtime::RenderRuntimePipelineProvider`
- neutral `RenderPipelineInstance` lifecycle
- `SceneRenderer::GetRenderItemBatch()` / `GetVisibilitySet()`
- backend-neutral `RenderItem`
- Forward product pipeline
- internal `TraditionalGeometryBackend`
- FrameGraph pass/resource/access/lifetime/physicalization
- typed render residency
- ShaderLibrary / package / reflection contract
- versioned mesh/material/texture/environment resources
- analytic grid + editor selection outline typed overlay consumers
- Vulkan + D3D12 product backend parity direction
- explicit no-silent-fallback and Result/error policy

### 3.2 当前实现不代表永久架构

以下是当前工作实现，不得自动视为长期唯一答案：

- Forward 是唯一产品 pipeline。
- StandardPBR 是唯一正式 material schema。
- Traditional indexed path 是主要 geometry backend。
- Scene extraction 由当前 `SceneRenderer` central query 完成。
- 单 directional light、HDRI/IBL v0、Reinhard tonemap。
- `RenderOverlayMeshDraw` 只支持 renderer-ready opaque static indexed draw。
- Render capabilities 主要覆盖 output/frame-level 能力，尚无完整 semantic capability catalog。
- cook/pack、PostChain、GI/sky techniques、GPU-driven、Mesh Shader 与 public render extensions 仍是
  active plans，不是已实现能力。

### 3.3 当前 selection outline 的架构意义

Selection outline 已证明：

- editor semantic state 可以保持在 Editor；
- stable `SceneEntityId` 可以映射到 renderer-ready frame data；
- effect work 可以进入 FrameGraph；
- sampled depth capability 可以完整打通 Vulkan 与 D3D12；
- 一个“小效果”若没有中层 contract，会迫使 editor、runtime、pipeline、backend、RHI 同时变化。

但当前 `RenderOverlayMeshDraw` 不能推广为通用 geometry contribution，因为它直接携带 indexed
vertex/index RHI handles，无法覆盖 Mesh Shader、indirect GPU draws、skinning、terrain、particles
和 procedural geometry。

---

## 4. 目标 owner 模型

### 4.1 Project / Cook Configuration

#### `RenderStackAsset`

拥有：

- pipeline family id；
- enabled first-party / static feature modules；
- allowed and preferred domain techniques；
- supported material models；
- PostChain/reconstruction/output structure；
- required semantic contracts；
- declared compatibility/fallback policy。

不拥有：

- 当前 Scene 的 sky/environment content；
- 每个平台的所有数值质量设置；
- Camera/Volume creative look overrides；
- runtime handles。

#### `RenderQualityProfile`

拥有：

- platform/hardware tier；
- resolution/render scale；
- quality budgets；
- shadow/GI/reflection/volumetric/AA/upscaling quality；
- allowed explicit downgrade/fallback chains；
- memory/performance limits。

#### `LookProfile`

拥有：

- exposure policy；
- creative color transform；
- color grading；
- bloom character；
- stylized thresholds；
- art-facing defaults。

可由 Scene Volume、Camera 或 shot override，不能改写 pipeline structural contract。

#### Scene Environment assets/components

拥有：

- active `SkyAsset` / `SkyModel` config；
- `AtmosphereAsset` / parameters；
- environment lighting source；
- fog/aerial perspective settings；
- time/weather-facing parameters。

### 4.2 `RenderStackResolver`

输入：

```text
RenderStackAsset
RenderQualityProfile
installed static descriptors
RHI / backend feature profile
pipeline family capabilities
view purpose
cook/shader availability
```

输出：

```text
ResolvedRenderStack
```

必须完成：

- identity/version validation；
- dependency ordering；
- conflict detection；
- cardinality validation；
- semantic producer selection；
- shared-service coalescing；
- material/geometry compatibility；
- view-purpose compatibility；
- explicit fallback/downgrade selection；
- shader/cook variant resolution；
- deterministic stack hash。

禁止：

- active frame 中重新注册结构性 extension；
- 每帧全局依赖求解；
- 缺功能时默默换 technique；
- 由 Feature 直接读取 concrete pipeline private state。

### 4.3 `RenderScene`

目标职责：

- 持有 renderer-facing persistent Scene state；
- 接收 game/editor Scene 的变更；
- 运行 `RenderSceneProcessor`；
- 维护 backend-neutral render proxies/packets；
- 暴露 lights、environment、bounds、motion、material/geometry intent；
- 为多个 View/Pipeline 提供稳定输入。

迁移规则：

- 当前 `SceneRenderer` 是 extraction migration source。
- 不要求一次性重命名或重写。
- 新复杂 feature 不应继续以中央 `SceneRenderer::OnUpdate()` 的 `if(component)` 形式无限加宽。
- 第二个真实 contributor 出现时，再抽取对应 processor registry。
- `RenderItemBatch` 可以继续作为 frame-local compatibility output，直到 RenderScene packet contract
  被真实消费者验证。

### 4.4 `View` / `ViewFamily`

必须表达：

- view purpose；
- camera/transform/projection；
- viewport/output extent；
- visibility mask；
- jitter/reconstruction state；
- history scope；
- auxiliary view relation；
- multiview/XR relation。

最低 view purposes：

```text
Game
Editor
Shadow
Reflection
ProbeCapture
AssetPreview
Thumbnail
XR
Debug
```

Feature/Technique descriptor 必须声明它支持哪些 view purposes，不允许默认假设“所有 camera 都是
main game camera”。

### 4.5 Official Duct `RenderPipeline`

拥有：

- frame composition；
- core domain orchestration；
- RenderScene/View consumption；
- semantic catalog binding；
- feature/technique scheduling；
- FrameGraph build；
- error and downgrade reporting；
- output/display mapping；
- pipeline-instance lifecycle。

不拥有：

- project asset identity；
- importer/cook tool implementation；
- app/editor UI state；
- backend-specific Scene component identity；
- hidden resource lifetime outside FrameGraph/pipeline-owned persistent resources。

---

## 5. Extension taxonomy

### 5.1 `RenderFeatureModule`

模块级包装，可提供多种 contribution：

```text
scene/component schema
cook integration
RenderSceneProcessor
domain techniques
graph passes
shader packages
material models
semantic producers/consumers
diagnostics/debug views
editor settings metadata
```

不要设计：

```cpp
class IRenderFeature {
    virtual void AddPass(FrameGraph&) = 0;
};
```

作为覆盖所有需求的唯一接口。

### 5.2 Domain techniques

Technique 是某个 domain 的实现贡献，cardinality 由 domain 决定。

#### Geometry techniques

- Traditional indexed
- GPU-driven indexed
- Mesh Shader / meshlet
- Skinned
- Terrain
- Particle / procedural

同一帧可并存。路由单位是 item/batch，不是全局 renderer 开关。

#### Material models

- StandardPBR
- Unlit
- Toon/NPR
- future Hair/Subsurface/custom domains

同帧可并存。必须通过 material compiler/cook/runtime classification。

#### Lighting contributions

- direct-light evaluation strategy；
- shadow techniques；
- indirect-lighting contributions；
- reflection contributions。

GI/reflection不是简单全局 provider 单选。

#### Environment

- SkyModel：每个 Environment 一个 active model；
- AtmosphereTechnique：零或一个主要系统；
- EnvironmentLightingSource：sky-derived、external HDRI、probe/constant 等；
- Fog/AerialPerspective 可由 atmosphere 或独立 feature 提供，但 semantic producer 必须唯一/可组合
  地解析。

#### Post / Reconstruction

- ordered graph contributions；
- controlled single reconstruction/output chain；
- history lifecycle由 FrameGraph/pipeline persistent owner管理。

### 5.3 Shared renderer services

第一批目标候选：

- Depth Pyramid / HiZ
- GPU Scene
- Temporal History service
- Light Cluster
- Ray Tracing Scene / TLAS
- common noise/sampling tables

Resolver 根据消费者需求只选择一个兼容 producer，Feature 不重复私建。

### 5.4 Editor/debug overlay

`RenderOverlayPass` 保持独立、窄、typed：

- analytic grid；
- editor selection outline；
- future debug/editor-only overlays。

它不作为 Water、Cloud、GI、Decal、Post 或通用 geometry feature host。

---

## 6. Semantic resource contracts

### 6.1 第一批 catalog 候选

```text
SceneColor
ViewportColor
SceneDepthDevice
SceneDepthLinear
SurfaceNormals
MaterialProperties
MotionVectors
ObjectMask
DepthPyramid
IndirectDiffuse
IndirectSpecular
AmbientOcclusion
AtmosphericTransmittance
AerialPerspective
Exposure
```

不要求一次全部实现。

### 6.2 每个 contract 的最小字段

```text
SemanticId
ContractVersion
Scope
FormatClass
ColorOrCoordinateSpace
ExtentPolicy
SamplePolicy
HistoryPolicy
ProducerCardinality
AccessClass
SupportedViewPurposes
```

### 6.3 Resolver 规则

- 一个 required single-producer semantic 不得有零个或多个未裁决 producer。
- composable semantic 必须定义 blend/priority/coverage contract，不允许 arbitrary pass order。
- optional semantic 缺失只能按 stack 中已声明的 downgrade 处理。
- Feature 只能访问 resolved context 授予的 semantic handle。
- semantic 最终映射到 FrameGraph resource；persistent history由 pipeline-owned history contract管理。
- concrete RHI handle 只在 FrameGraph execute/physicalization 允许的作用域出现。

---

## 7. Material / Shading 子架构

Material flexibility 是实现“无固定 Duct 味”的核心，必须单独规划。

### 7.1 最低合同

```text
MaterialModelId
MaterialSchemaVersion
MaterialDomain
MaterialCompiler
MaterialPassParticipation
MaterialClassification
MaterialCookRecord
MaterialShaderVariantSet
MaterialPlatformSimplification
```

### 7.2 Pass participation

每个 material model 必须显式声明其参与能力：

- depth；
- shadow；
- opaque；
- alpha-test；
- transparent；
- velocity；
- selection/object mask；
- lighting；
- auxiliary capture。

不得由 selection、shadow 或 motion-vector feature 私自假设 StandardPBR vertex/index layout。

### 7.3 Compatibility

`ResolvedRenderStack` 必须验证：

- active pipeline family 是否支持该 model；
- active geometry technique 是否能执行该 model；
- required pass variants 是否已 cook；
- selected quality/platform profile 是否允许；
- unsupported material 是可定位的 asset compatibility error，不是粉色材质或 silent replacement。

---

## 8. First-party Render Stack 验证

### 8.1 `ReferencePbrDesktop`

目标是现代、稳定、可作为质量和正确性基准的默认技术栈，不命名为永久“Duct Look”。

最低预期：

- StandardPBR；
- modern raster/Forward+ evolution；
- soft shadow baseline；
- environment lighting；
- explicit indirect/reflection chain；
- neutral/filmic configurable output；
- supported temporal reconstruction；
- Vulkan/D3D12 parity。

### 8.2 `StylizedDesktop`

最低预期：

- Toon 或 Unlit + stylized lit material；
- ramp/quantized direct lighting；
- stylized/hard shadow；
- simple/disabled indirect options；
- procedural graphic sky；
- outline；
- creative color transform；
- no mandatory filmic tonemap；
- no mandatory TAA。

### 8.3 双栈验收

- 共用 RenderScene/View/Pipeline/FrameGraph/RHI 基础。
- 不给 `EngineContext`、中央 `RenderItemKind`、Forward private class 加 stack-specific 特例。
- Material compatibility 和缺失 technique 显式报错。
- Editor、Game、Preview 至少能明确显示当前 stack。
- 两套 golden 独立。
- shader variant 数量和 GPU cost 可观察。
- 切换 stack 是 pipeline re-resolution/recreation，不是在 active frame 中突变内部结构。

---

## 9. 与 RF-12～RF-18 的整合

### 9.1 RF-12 — Render Asset Cook

必须补入：

- `RenderStackAsset` 与 schema version；
- `ResolvedRenderStackHash` 或等价 deterministic identity；
- feature/technique/material model versions；
- selected platform/quality profile identity；
- shader/material variant set；
- semantic contract versions；
- stack compatibility/cook diagnostics。

Cook cache key 必须随 stack structural inputs、platform profile、tool/schema/extension version 变化。
Look-only runtime/volume 参数不应无条件导致所有 geometry/material artifact 重 cook。

### 9.2 RF-13 — PostChain / Temporal

RF-13 是第一批真实 semantic + ordered graph contribution 验证，不是全量 Render Feature SDK。

必须增加：

- `RenderSemanticCatalog` v0；
- typed Post input/output contract；
- View/history scope；
- Creative Look 与 Display Mapping 的语义分离；
- Tonemap + Bloom 至少两个真实 first-party pass；
- TAA/reconstruction 的单一 chain resolution；
- deterministic history invalidation diagnostics。

禁止：

- pass 通过具体 Forward private target name 取资源；
- PostPass registry 在只有 Tonemap 一个真实 pass 时提前泛化过度；
- app/editor 持有 temporal history。

### 9.3 RF-14 — Lighting / Shadow / GI / Sky

必须重写成两个组合 owner：

```text
LightingSystem
  -> direct lights
  -> shadow techniques
  -> indirect-lighting contributions
  -> reflection contributions

EnvironmentSystem
  -> SkyModel
  -> AtmosphereTechnique
  -> EnvironmentLightingSource
  -> fog/aerial semantics
```

必须：

- visible sky 与 environment lighting source 可分离；
- 至少 HDRI + Procedural Sky 两个真实 SkyModel 后再引入 sky registry；
- `DisabledGI`、stub、test double 不算第二个真实 GI；
- GI/reflection contribution 的 composition/coverage/priority 明确；
- physical atmosphere 不被压成 `GetSkyTexture()`；
- environment selection、IBL residency 不留在 `scene_renderer` private cache/system。

### 9.4 RF-15 — GPU-driven

修改“backend selection”语义：

- 建立 GPU Scene / indirection / HiZ shared services；
- `GpuDrivenIndexedGeometryTechnique` 与 Traditional 可同帧存在；
- Profile 声明 allowed/preferred techniques；
- resolver 按 item/batch、asset payload、material、view purpose 和 capabilities 路由；
- explicit fallback chain 可存在，但必须进入 `ResolvedRenderStack` 与 diagnostics；
- selection/object mask、depth、shadow、velocity 等 coverage contract 必须能由 geometry technique 提供。

### 9.5 RF-16 — Meshlet / Mesh Shader

保持：

- meshlet属于 cook/schema；
- Mesh Shader 是 geometry technique；
- traditional path不被污染；
- capability gate 显式。

补充：

- Mesh Shader不是全局 renderer；
- 与 GPU-driven indexed、skinning、terrain、editor paths可共存；
- selection/object mask、shadow/depth/motion variants必须在 material/geometry pass participation 中
  显式；
- virtual geometry page/cluster identity进入 deterministic cook/version contract；
- 不允许 editor overlay依赖 indexed RHI draw seam来支持 Mesh Shader entity。

### 9.6 RF-17 — Extensions

继续保持 direction-only / deferred。

启动条件至少包括：

- 两个真实 SkyModel；
- 两个真实 geometry techniques；
- 多个 PostChain passes；
- 两个明显不同的 first-party Render Stack；
- 一个跨 Scene + Graph + Material/Cook 的复杂 Feature（Water、Terrain 或等价）；
- resolver/semantic contract已由上述消费者验证。

即使启动：

- runtime rendering path 仍禁止动态加载；
- built-ins和third-party static extensions共享descriptor/validation，不要求共享不合理的稳定 C++ ABI；
- 不建立一个万能 `ExtensionDomain` callback list；
- active frame禁止结构性 registration/unload。

### 9.7 RF-18 — Editor / Debug / Profiling

新增工具目标：

- Resolved Render Stack Inspector；
- dependency/conflict graph；
- semantic producer/consumer viewer；
- view-purpose inspector；
- per-feature/pass GPU cost；
- geometry technique routing view；
- material compatibility/variant inspector；
- history invalidation diagnostics；
- stack hash/cook provenance；
- first-party stack golden management。

---

## 10. 实施门槛与顺序

### Gate A — 文档收口

完成条件：

- ADR-0003 accepted；
- 本宏观计划存在；
- SVG目标图存在；
- RF-12～RF-18 的执行不再使用冲突的全局-provider/全局-geometry-switch语义。

本次变更只完成 Gate A。

### Gate B — Post semantic slice

真实消费者：

- Tonemap；
- Bloom；
- Selection outline或debug display只可作为辅助验证，不代替两个post consumer。

交付：

- semantic descriptor最小集；
- resolved semantic handles；
- PostChain owner；
- history scope。

### Gate C — Environment model slice

真实消费者：

- HDRI SkyModel；
- Procedural SkyModel；
- sky-derived与external environment lighting source。

交付：

- Environment组合owner；
- SkyModel registry（此时才有第二实现）；
- cook/residency contract；
- editor/scene settings projection。

### Gate D — Geometry routing slice

真实消费者：

- Traditional indexed；
- GPU-driven indexed；
- 后续 Mesh Shader。

交付：

- per-item/batch technique routing；
- pass participation；
- coverage/object-mask contract；
- metrics/debug view。

### Gate E — Second first-party stack

交付：

- `StylizedDesktop`；
- Toon/Unlit material path；
- independent look/output policy；
- golden/performance/compatibility evidence。

### Gate F — Public extension surface

只有 A～E 证明 contract 后，才能决定哪些 C++ interfaces/version promises 对第三方稳定。

---

## 11. Admission rules

### 11.1 Registry admission

新增 registry 前必须列出至少两个默认产品路径真实实现及其共同/差异 contract。以下不算：

- `Disabled`/`None`；
- test double；
- lab；
- plan/doc；
- compatibility alias；
- wrapper around the only implementation。

### 11.2 New engine target admission

遵守现有 convergence rule：必须有当期默认产品路径真实消费者、明确帧阶段与失败行为。仅有
module/tests/doc 不构成准入。

### 11.3 Public API admission

Public extension API 必须：

- 不暴露 concrete Forward/Traditional/private RHI state；
- 有版本与 compatibility policy；
- 有至少两个 first-party implementations/consumers；
- 有 Vulkan/D3D12 或显式 platform applicability；
- 有 diagnostics 与 negative tests；
- 有 cook/runtime lifecycle；
- 有 unload/registration policy；
- 有性能/variant预算。

---

## 12. Review checklist

每个 rendering PR 必须回答：

1. 这是 Scene data、RenderScene state、View、Pipeline、Technique、Feature、Pass、Shared Service、
   Material Model 还是 Tooling？
2. 谁是 persistent owner？谁是 frame-local owner？
3. 它的 cardinality 是 one、many、per-item、per-light、per-view 还是 ordered chain？
4. 它需要和产生哪些 typed semantics？
5. 它支持哪些 view purposes？
6. 它是否进入 FrameGraph？是否偷建了第二套 resource/pass lifetime？
7. 它是否把 RHI handles 泄漏给不应知道 geometry backend 的上层？
8. 它的 cook/schema/shader variant identity 是什么？
9. fallback 是否在 stack 中预先解析并可诊断？
10. 是否为只有一个实现的domain提前建registry？
11. 是否修改中央 enum/struct/EngineContext只是为了加一个新能力？
12. 当前实现是否被误写成永久 public contract？
13. Selection/object mask、shadow、depth、velocity是否复用active geometry/material participation？
14. Vulkan与D3D12证据分别是什么？
15. Editor/Game/Preview之间的view-purpose差异是否显式？

---

## 13. Acceptance criteria

本宏观计划完成的最终判据：

- `RenderScene`、`View`、`RenderPipeline` owner分离。
- `RenderStackAsset`、`RenderQualityProfile`、`LookProfile`职责分离。
- `ResolvedRenderStack`是确定、不可变、可诊断、带hash的组合结果。
- semantic contracts不是裸string或concrete private target。
- Geometry、Material、GI/Reflection的真实cardinality被支持。
- current Overlay没有成为通用RenderFeature API。
- RF-13～RF-16真实消费者逐步压出contract，而不是一次性搭空架子。
- runtime rendering无动态插件加载。
- `ReferencePbrDesktop`与`StylizedDesktop`证明Duct没有架构强制的单一引擎脸。
- 公开扩展只在多个真实消费者后冻结。
- 所有GPU work仍由FrameGraph拥有。
- D3D12不是文档占位，而是持续parity target。

---

## 14. Stop conditions

出现以下任一情况立即停止并修复架构：

- 新Feature直接include Forward/Traditional private headers。
- Feature通过`RenderOverlayMeshDraw`实现通用Mesh Shader/GPU-driven geometry。
- 每加一个semantic都向中央固定enum无约束追加，却没有registry admission判断。
- `RendererProfile`同时拥有stack结构、质量、look和scene environment。
- 全局`GIProvider`/`GeometryProvider`强迫真实many-cardinality domain二选一。
- active frame中注册、卸载或重新求解结构性extension。
- Feature私建HiZ、TLAS、history等已有共享service。
- Material model不经过compiler/cook/pass participation。
- unsupported组合走silent fallback或默认材质/默认天空。
- Scene Renderer重新输出backend-specific draw commands。
- FrameGraph之外出现第二套barrier/transient/history owner。
- 在没有第二个真实实现时新建大规模plugin/registry framework。
- 文档声称public extension稳定，但没有first-party dual-stack与negative compatibility证据。

---

## 15. 本次文档批次的验证

由于本批次只修改 ADR、宏观计划与 SVG，不修改 `docs/architecture/**` front-matter 或生成物，
不触发 architecture registry 内容变化。合入前仍应执行：

```powershell
git diff --check
python -c "import xml.etree.ElementTree as ET; ET.parse(r'docs/reference/rendering/duct-render-stack-architecture.svg')"
python tools/check_include_boundaries.py
archmap check
archmap check --generated
pytest tools/archmap/tests
```

SVG应另外人工检查：

- 2400×2080 viewBox；
- 所有文本留在所属框内；
- 箭头不穿过文本；
- GitHub SVG渲染正常；
- 暗色背景下对比度足够；
- 缩放后仍能区分七个主要层级。
