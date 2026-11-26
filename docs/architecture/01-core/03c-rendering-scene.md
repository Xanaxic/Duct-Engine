---
id: scene-renderer
layer: 5
title: Scene Renderer
status: v1
path: engine/rendering/scene_renderer/
group: renderer
cmake_targets: [duct_scene_renderer]
depends_on: [core, rendering-rhi, render-core, ecs, job-system, resource, render-assets, scene]
depends_on_planned: [serialization]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L5: Rendering — Scene Renderer

> 本模块使用 ECS Query 从 Scene 模块读取渲染实体数据，生成 backend-neutral scene extraction。
> 视锥分类是 view-local `ViewCullingResult`，由 `RenderSceneSource` 在 Capture 时拥有并写入
> `RenderSceneFrame`。产品路径不再把可见性写回 World 组件。

## 职责

`duct_scene_renderer` is the CPU scene source. It owns capture, frustum classification, and
published `RenderSceneFrame` data. It does not include gpu_runtime, render_residency, postprocess,
overlays, or a concrete pipeline. GPU prepare belongs to the selected pipeline.

Scene Renderer extracts visible ECS entities into backend-neutral scene render intent.
RF-04 public scene extraction output is `RenderItemBatch` / `VisibilitySet`: `RenderItem`
expresses scene/pipeline-neutral intent (scene/resource identity, world/previous transform,
queue/sort/submesh/range, visibility/motion/material-model extension fields) and does not expose
RHI buffer, descriptor, pipeline, or backend draw command. The current implementation queries
`MeshRenderer`, `EnvironmentComponent`, `LocalToWorld`, and resource/material/environment data to
produce render items, view-local visibility, skybox/IBL binding data, PBR binding data, and frame
metrics. Indexed draw payload belongs to the selected pipeline geometry owner. GPU-driven visibility
buffer, mesh shader, GPU culling, shadows, and atmosphere remain future work.

RF-00 ownership lock：当前 `SceneRenderer` 是后续 `RenderItemBatch` / scene extraction 的迁移源，
不是最终 render pipeline owner。产品 scene rendering 的目标入口必须是
`RenderSetup` / `FrameLifecycle`，renderer 内部主抽象必须是
`IPipeline` / `PipelineInstance`。RF-10.7 后 typed render residency records 由
`duct_render_residency` 拥有；application-owned pass glue 仍是迁移对象；不能把
`SceneRenderer` 包一层薄 wrapper 后声明为工业化 pipeline。

**不包含**：RHI 核心抽象（见 03a-rendering-rhi.md）、Frame Graph 核心机制（见 03a-rendering-rhi.md）、GPU 资源生命周期管理（见 03b-gpu-runtime.md）、Entity/Component 类型定义（见 04-ecs.md）、Mesh/Texture/Material 资产格式定义（见 06-resource.md）。

### v0/v1 能力边界（2026-05-25）

在完整 GPU-driven/PBR 管线落地前，Scene Renderer v0/v1 先固定可验证的数据契约：Scene 中的
`MeshRenderer` 通过 Resource 系统解析 mesh、material 与 material texture slots，生成
`RenderItemBatch` 和 visibility snapshot。`SceneRenderer::GetRenderItemBatch()` /
`GetVisibilitySet()` 是 Capture 内部 CPU 数据。产品路径通过
`RenderSceneSource::ReadFrame(serial, OutputId)` 消费 owning `RenderSceneFrame`。
发布通过 `SceneRenderer::TakeRenderItemBatch()` 转移 batch storage；提取器不再保留同一帧的完整副本。
无 active camera 时不解析 mesh bounds/几何资源；环境仍按现有政策验证。场景指定环境只解析已经
加载的资源，Editor 显式 environment fallback 保留其按需加载路径，两者不互相兜底。
`SceneRenderer::GetFrameMetrics()` 暴露上一帧只读 CPU extraction metrics，用于量化 matched/visible/culled entity、
invalid/missing resource skip、generated render items、conversion errors 和 hard resource errors。GPU upload、
fallback texture use 与 material residency pressure 由 Forward pipeline frame diagnostics 记录。Renderer 仍只读消费
Scene-owned 数据；产品路径不再把可见性写回 World 组件。`RenderSceneSource::Capture`
拥有 view-local `ViewCullingResult` 并写入 `RenderSceneFrame`。

- 帧级数据使用 set=0 `FrameUniforms` UBO（C++ owner 在 Forward；前 192 B 的矩阵、相机、方向光、ambient 和环境标志偏移不变；局部灯变体另读 64 B 分簇参数与 binding 5 的只读灯表）；材质级数据使用 set=1 material UBO + albedo/normal/metallic-roughness/emissive/occlusion combined image samplers；environment 数据使用 set=2 environment params UBO + environment/irradiance/prefilter cubemap + BRDF LUT；每次 draw 通过 push constant 提供 model matrix。
- 当前 shader 支持 opaque direct-light PBR v1 + environment lighting v0：`baseColorFactor`、albedo、normal map、metallic-roughness（ORM: roughness=G, metallic=B）、emissive、单个 `DirectionalLight` 的 Cook-Torrance GGX 直接光，以及 active environment 时的 irradiance diffuse、prefiltered specular 和 BRDF LUT split-sum 项。CPU baker 写入的 irradiance cubemap 存储真实半球积分 `E = ∫ L cosθ dω`；fragment shader 在 diffuse IBL 项中应用 Lambert `albedo / π`，保持 direct 与 IBL 漫反射能量约定一致。
- 缺失的 material 不是 fallback 情况：null material、非空 material 引用解析失败、类型错误或损坏引用
  都作为 hard resource error 返回。  只有 StandardPBR schema 中声明为可选的 null texture slot 可以使用
  `render_assets/material` 声明的 explicit texture fallback policy：base color 白色、normal 平法线、
  metallic-roughness 默认非金属粗糙、emissive 白色（缺省 factor 为 0）、occlusion 为 1（复用 MR fallback 的 R）。该 fallback 在 Forward GPU prepare 时应用，不是
  SceneRenderer extract 的静默成功。非空 texture 引用解析失败、类型错误、损坏引用必须作为 extract
  hard resource error 返回。GPU/descriptor 失败由 Forward prepare 作为 hard GPU error 返回，不能由
  residency cache 私自替换。
- 材质 residency 身份必须同时包含 material 资源身份和实际选中的五类 texture residency/policy
  身份。Typed material/texture residency 只消费已验证 schema 与调用方传入的 explicit policy
  resource，不拥有 fallback、color-space 或 material model support 语义。
- TexturePolicy 仅包含 colorSpace；texture residency 身份为 resource handle + colorSpace，
  TextureRecord 不保存材质槽标签。RGBA8 GPU 格式按 colorSpace 选择 SRGB/UNorm；上传字节不变。
  调用方按 StandardPBR 槽推导 colorSpace，绑定验证有效 texture/sampler 及预期 colorSpace，
  不验证历史上传槽。MR 与 AO 使用同一资源和 Data 策略时共享记录、只上传一次；
  SRGB 与 Data 请求分开记录。MaterialKey 包含全部五个实际 TextureHandle，释放/淘汰同样保护 AO。
  TextureRecord 只拥有 texture 和完整 mip 链，不拥有 sampler。MaterialRecord 按槽 AcquireSampler，
  配对 ReleaseSampler 并等待 GPU retirement，复用 GPU Runtime 的 descriptor sampler cache。
  sampler 不参与 texture identity。显式 Nearest/Linear 的 maxLod=0；mip 过滤按材质设置。
  仅 *_MIPMAP_LINEAR 或未指定过滤（默认三线性）启用 min(16, device limit) 各向异性，
  其他模式为 1；缓存 key 包含实际各向异性值。材质 UBO 为 224 字节，含五槽各两个 float4 UV row，
  shader 分别应用 offset + rotation * scale * UV0，不把逐槽变换烘入共享顶点。
- `RenderLightingSystem` 读取 ECS `DirectionalLight` 和派生的 `LocalToWorld.rotation`，旋转 local −Z 得到 toward-light 方向，写入 renderer-owned singleton `RenderLightingData`；不读取矩阵中的 scale/shear。多 directional light、非有限输入、缺失世界变换和退化旋转必须显式标记无效，不隐式选第一个。
  `shadowDepthBias` / `shadowNormalOffset` 与 color/intensity/ambient 一起遵守已有输入策略：非有限值标记 InvalidLightData 并停用该光；负的有限值只在 renderer 输出中钳到 0 并标记 InvalidLightData，不改写 authored component。RenderLightingSystem 建立有限非负偏移保证，Forward 不重复校验。
  `shadowDistance` 默认100 m，非有限值同样标记无效；非正有限距离只关闭阴影，保留直接光，修正后自动恢复。
  Directional v6 追加 `contactShadowLength`（0–0.5 m），Point/Spot v5 追加
  `sourceRadius`（0–2 m），Rectangle 仍为 v4。旧组件默认读为 0；存档保留越界原值，
  渲染提取只停用越界的效果并记录告警，保留光源和原有阴影。
  Directional v7 追加 `lightShaftIntensity`（0–1）；v3–v6 缺省为 0。
  v1/v2 与其旧独立方向字段仍原样透传，不转换成可编辑太阳灯。超范围或非有限光柱强度
  只停用该效果，不改变原值或直接光。
  同一次提取按 (SceneEntityId, kind) 发布不可变 Point/Spot/Rectangle 记录，可由同一世界的多个视图共享。
  位置取 LocalToWorld 的平移，Spot 保留 local +Z 光轴和归一化世界旋转；范围和锥角不受缩放。
  方向光缺失或失效不影响局部灯收集。局部阴影偏移倍率必须有限且在 [0, 4]；异常时按灯键告警，
  只禁用该灯的阴影，保留合法直射数据和原组件值。启用且有非零输出的有效阴影灯可请求 CPU caster。
  探针烘焙仍从冻结场景移除局部灯，反射辐射捕获不消费局部灯记录。
- `RenderEnvironmentSystem` 只读 ECS `EnvironmentComponent`，写入 renderer-owned singleton `RenderEnvironmentData`；没有 active environment 只是一种 extracted 状态，是否允许由 Forward/runtime 的显式 environment policy 决定。产品默认 `RequireActiveEnvironment` 会返回错误；editor/test 可显式选择 `AllowNoEnvironment`，此时才允许绑定 inert descriptor 维持 set=2 ABI，并通过 `render_pipeline_forward::PipelineFrameDiagnostics.allowedNoEnvironmentUseCount` 记录 policy 使用。多 active environment 或 active 空 `resource::Ref` 必须显式诊断并让渲染路径返回错误，而不是隐式选第一个或绑定默认环境。
- `CullingSystem` 当前提供 CPU AABB 视锥剔除 v0：调用方传入本帧 `RenderViewData` 与 owning CPU bounds，
  `JobSystem::ParallelFor` 并行测试 AABB，返回 owning `ViewCullingResult`（缺失条目按可见处理）。没有
  active camera 时保持 conservative visible。产品路径不写回 World 可见性组件。
- Scene Renderer core 不拥有 alpha、bindless、shadow map、运行时材质热更新或
  `.ductbundle` runtime 读取。HDR/tonemapping/post-processing 作为 application/render-path
  级组合接入：Scene pass 可渲染到 HDR SceneColor texture，随后由 `duct_postprocess`
  tonemap pass 输出到 swapchain，或在 editor 组合下输出到 LDR `ViewportColor` 中间纹理。

### 当前 ownership 边界（2026-05-10）

`duct_scene_renderer` 不再拥有 application preview path。示例 scene bootstrap、app-owned
`EngineContext`、`gpu_runtime::Runtime`、`resource::Registry`、`World`、`SceneWorld` 和
`CameraSystem` 位于 `duct_application`。`duct_scene_renderer` 保留 reusable renderer core：
`SceneRenderer`、`RenderCameraSystem`、`RenderLightingSystem`、`RenderEnvironmentSystem`、
`RenderViewData`、`RenderLightingData`、`RenderEnvironmentData`、
`RenderItem` / `RenderItemBatch` / `VisibilitySet`、`RenderMetrics`。`SceneRenderer` 从 ECS 解析
mesh/material CPU 引用并构造 `RenderItem`；GPU upload、default-texture prepare 与 material GPU
records 由 Forward pipeline 在 `render_residency::Manager` 上完成。

RF-04/RF-10.7 boundary：`RenderItemBatch` 已是 public scene extraction 输出；draw command 和
typed GPU residency records 都不是 `SceneRenderer` public output。Indexed draw generation belongs
to the selected pipeline geometry owner; mesh/texture/material/environment residency records
由 `duct_render_residency` 拥有。`SceneRenderer` 不拥有 descriptor lifetime policy、
residency/cache policy 或 RF-10 resource eviction 决策，也不 include scene_renderer 旧 GPU cache
headers。
RenderItem.localBoundsCenter 是当前 submesh 已验证局部 AABB 中心的帧内快照。
SceneRenderer 提取它，Forward 在透明队列中进行 world/view 深度计算；它不替代 MeshAsset 的持久 bounds。

RF-07 boundary：`.ductmesh` stream/index/submesh/LOD/schema validation 属于 Resource /
Render Assets；Forward traditional backend 在 setup/consumption path 显式调用 geometry
compatibility validation，并对 skinning、morph/deformer、meshlet execution 返回 unsupported
diagnostic。Mesh residency 先消费 RF-07 geometry compatibility validation，再记录
`UploadMeshBuffers()` 产生的 vertex/index buffer、submesh metadata、bounds 和 resident bytes；
mesh schema byte size、budget policy 和 eviction 仍不属于 `SceneRenderer`。

当前产品 scene rendering 由 `render_runtime::Instance` 拥有
`scene_renderer::RenderSceneSource`，再组装
`render_pipeline_forward::PipelineInstance`。Source 在 runtime Extract 中 Capture
CPU `RenderSceneFrame`（scene + view + visibility）；Forward 按 snapshot serial `ReadFrame`
后做 GPU prepare。`SceneRenderer::OnUpdate(view, culling)` 只消费这次 Capture 的 view-local
数据。Editor 外部相机是每帧 `ViewRequest` 里的 `scene::CameraView` 值，不写回 World
`scene::CameraView` / `RenderViewData`。ECS 模式才运行 `CameraSystem`，并用本帧 extent 写入
`scene::Viewport` 供游戏相机求 aspect。

Irradiance offered preview 在抽取时按稳定 `volumeId` 联结当前唯一作者，CPU/GPU 来源使用同一规则。
不匹配时只解析当前作者自己的显式引用，否则无 GI；同一作者的完整 stale 结果仍可显示。
Forward 着色与预览球都消费该帧解析结果，不从另一作者的快照补数据。

Scene preview 当前的输出链路为 `scene_color` graphics pass -> HDR SceneColor texture
(`R16G16B16A16_SFloat`) -> `tonemap` graphics pass。tonemap 输出目标由
`Instance::Create` 的 `ViewportOutput` 参数决定：默认 `Swapchain`
模式直出 swapchain（runtime "scene" 模式，行为不变）；`ViewportTexture` 模式则把 tonemap
写到 path 自有的线性显示范围 `ViewportColor`（`ColorAttachment | Sampled`，
`finalState = ShaderRead`，作为 imported persistent 跨 render/UI frame 持有）。
Scene Editor 指定 `R16G16B16A16_SFloat`，在唯一的 swapchain pass 内采样并合成 ImGui，
避免暗部提前量化；最终窗口附件仍负责显示编码和量化。无指定格式的 ViewportTexture 调用继续使用
`R8G8B8A8_UNorm`。每帧 `ViewRequest.extent` 必须与该帧
snapshot output extent 一致；Editor 在 layout 之后把本帧 Viewport 尺寸放进 snapshot 再 Extract。
零尺寸被显式拒绝。swapchain pass 不受影响（仍用 swapchain 自身 extent）。`scene_color` pass 同时
绑定一个 `D32_SFloat` SceneDepth texture，启用 depth test + depth write（`CompareOp::Less`，
clear depth = 1.0，store = DontCare）。SceneColor 与 SceneDepth 都由 FrameGraph 按当前 extent
逐帧声明为 transient，经 Forward-owned `TransientResourcePool` physicalize；Forward 在 execute
前把物理 SceneColor 句柄写入 tonemap bind group，失败即 abort，不回退到持久纹理。ViewportColor
仍由 forward pipeline backend 持有，并在 resize 时重建。当 `RenderEnvironmentData` 表示 active
environment 且 GPU environment bind group
解析成功时，scene pass 先绘制 fullscreen triangle skybox，再绘制 scene draw commands；无 active
environment 时是否允许绑定 inert descriptor 由 runtime environment policy 决定，产品默认不允许。Scene Renderer 仍只负责生成 scene draw data 和执行 scene draw；
`duct_postprocess::PostChain` 拥有 tonemap prepare/build/retire；Forward/Application 选择输出目标，tonemap bind group
和 sampler lifetime 经由 `gpu_runtime::Runtime`。Tonemap pass 保持 color-only，不受 depth 影响。
Runtime preview sample 不再创建默认 `EnvironmentComponent`，也不是 IBL 验证路径；只有显式
`AllowNoEnvironment` 的 editor/test 路径可在没有 active environment 时绑定 inert set=2 descriptor 维持 shader ABI，`environmentFlags.x` 保持关闭。
如果 scene/editor world 显式提供 active `EnvironmentComponent`，preview path 仍按上述
IBL 是否启用只由 active environment 决定；插值/法线贴图使 `N·V` 越过零时仍使用 IBL，
BRDF 查表使用 clamp 到零的 `N·V`，不能在掠射边缘切回常量 ambient 形成黑带。
`RenderEnvironmentData` -> ResourceRef -> render residency environment record 路径解析并绘制 skybox/IBL。内置
environment `resources/engine/kiara_1_dawn.ductenv` 由 Poly Haven Kiara 1 Dawn HDRI 经
`duct_asset_importer --import-environment` 的 C++ CPU cosine convolution + GGX prefilter 生成，并通过 `/engine`
built-in asset 注册；prefilter cubemap sampler 的 `maxLod` 必须覆盖 resource 声明的 prefilter
mip chain。缺失或损坏必须让加载/渲染返回 `Err`，不得重新合成色块环境。real-content
DamagedHelmet GPU E2E 是当前 IBL smoke/golden 候选验证路径：它挂载 `/engine`，加载
`kiara_1_dawn.ductenv` 和 `brdf_lut.ducttex`，创建 active `EnvironmentComponent`，上传真实
environment bind group，并验证 frame uniforms 启用 environment lighting。

---

## Scene ↔ Renderer 数据契约

Scene Renderer 与 Scene 模块（L5，同层单向依赖，见 05-scene-world.md）之间通过以下数据契约交互：

### Scene 提供给 Renderer（只读）

| 数据来源 | 数据内容 | Renderer 消费方式 |
|----------|---------|------------------|
| ECS Query | `MeshRenderer` 组件（mesh 句柄、material 句柄、渲染标志） | `Query<Read<MeshRenderer>, ...>` |
| ECS Query | `EnvironmentComponent` 组件（environment `resource::Ref`、active flag） | `RenderEnvironmentSystem` 读取并写入 renderer-owned `RenderEnvironmentData` |
| ECS Query | `Light` 组件（类型、颜色、强度、范围、阴影标志） | `Query<Read<Light>, Read<LocalToWorld>>` |
| ECS Query | `Camera` 组件（view/proj 矩阵、FOV、near/far） | `Query<Read<Camera>>` |
| ECS Query | `LocalToWorld` 组件（世界变换矩阵） | `Query<Read<LocalToWorld>>` |
| ECS Query | `Material` 组件（材质参数、纹理索引） | `Query<Read<Material>>` |
| View-local culling | `ViewCullingResult`（本帧视锥结果，由 `RenderSceneSource` 拥有） | `SceneRenderer::OnUpdate` 读取；`CullingSystem::Run` 返回 |
| ECS Query | `VisibilityState` 组件（future Scene-owned 可见/剔除/仅阴影投射） | 计划由 Scene `CullObjects` 写入后读取 |
| ECS Query | `SelectedLOD` 组件（future LOD 级别、屏幕占比） | 计划由 Scene LOD system 写入后读取 |
| Loose Octree | future Scene-owned 视锥体剔除候选实体集 | 未来通过 `VisibilityState` / spatial query 间接消费 |

### Renderer 生成

| 输出 | 描述 |
|------|------|
| `RenderItemBatch` | RF-04 public scene extraction output；包含 backend-neutral `RenderItem` 向量、frame serial、diagnostics 和 contributor output slots，不拥有 GPU 资源 |
| `VisibilitySet` | RF-04 public visibility snapshot；当前由 CPU frustum culling / view-local `ViewCullingResult` 生成，不序列化，RF-15 可替换为 GPU visibility producer |
| GPU Draw Payload | Forward geometry-pass local; `render_pipeline_forward::GeometryPass` builds indexed draws from `RenderItemBatch`. Not a `SceneRenderer` public output |
| GPU Scene Data | 光源列表、材质参数缓冲区、实例数据缓冲区 |
| GPU Camera Data | View/Projection 矩阵、Frustum 参数、级联分割 |
| Frame Graph Passes | 声明并执行几何、阴影、光照、后处理等渲染 Pass |
| `RenderSceneFrame` | Capture 发布的 owning CPU 帧：scene / view / visibility。`ReadFrame(serial, OutputId)` 读取；错误 serial 或 Invalidate 后不可读 |
| `RenderMetrics` | renderer-owned frame snapshot；只读暴露 matched、visible、culled、skipped invalid/missing resource、generated render item、conversion error、fallback、hard error 和 material bind group pressure 计数 |

**关键约束**：`SceneRenderer` 自身只读 ECS，并且不得写回 Scene-owned 状态。它不得写
`Transform`、future `VisibilityState`、`SelectedLOD` 或任何持久 Scene 语义组件。CPU 视锥结果是
view-local owning `ViewCullingResult`，由 `RenderSceneSource` 发布进 `RenderSceneFrame`；并行 job
体只处理 POD 数组，不访问 ECS、ResourceRegistry 或 RHI。缺失的 culling 条目按默认可见处理（保守正确性）。

---

## 依赖

- `03a-rendering-rhi.md` (L2a-RHI & Frame Graph) — 提供 RHI 设备、命令录制、Frame Graph 编排与执行、Pass 声明机制
- `03b-gpu-runtime.md` (L2b-GPU Runtime) — 提供 GPU 缓冲区/纹理创建与退休、上传环形缓冲区、upload ticket、descriptor/bindless/sampler runtime 管理
- `04-ecs.md` (L3-ECS) — 提供 World、View/Group (ECS Query) 迭代，读取 MeshRenderer/Light/Camera/Transform 等组件
- `01-core/job-system.md` (L1-Job System) — `CullingSystem` 使用 `ParallelFor` 对收集后的 AABB 数组并行剔除
- `14-serialization.md` (L3-Serialization) — 材质参数的序列化与反序列化（TOML 格式）
- `06-resource.md` (L4-Resource) — 提供 Mesh、Texture、Material 资产的加载与句柄，通过 GPU Runtime 创建 GPU 资源
- `05-scene-world.md` (L5-Scene，同层单向依赖) — 提供 Transform、MeshRenderer、Light 等 Scene components；Scene-owned `VisibilityState`、LOD 和空间查询仍是 future 方向

**不依赖**：L6-Physics、L7-Audio、L8-Animation、L9-AI/Nav、L10-Scripting、L11-Editor 等上层模块。

---

## 模块划分

### 1. GPU-Driven Rendering Pipeline

**Duct Engine 采用前瞻性的 GPU 驱动管线**，旨在消除 CPU 瓶颈并支持海量几何体。

#### 1.1 可见性缓冲 (Visibility Buffer)

- **设计初衷**：
    - 传统的 G-Buffer 包含 BaseColor, Normal, Roughness 等多个大纹理，带宽开销巨大。
    - Visibility Buffer 只存储几何信息，将材质计算推迟到解析阶段。
- **数据格式**：
    - `R32_UINT`：高 10 位存储 `InstanceID`，低 22 位存储 `PrimitiveID`。
- **解析算法**：
    1. 读取像素对应的 ID。
    2. 从全局 Buffer 检索顶点索引。
    3. 读取三个顶点的属性。
    4. 使用重心坐标插值得到像素点的法线、UV 等。
- **优势**：
    - 极大地减少了过度绘制（Overdraw）。
    - 材质计算只针对最终可见像素。
    - 适合处理极高复杂度的几何体。

#### 1.2 材质解析与纹理数组

- **Bindless 访问**：
    - 解析 Pass 绑定一个包含所有纹理的全局 Bind Group（由 GPU Runtime 管理，见 03b-gpu-runtime.md）。
    - 通过 `MaterialID` 索引到纹理索引表，再通过索引采样。
- **纹理过滤**：
    - 支持各向异性过滤和高质量 Mipmap 采样。

#### 1.3 Mesh Shading (VK_EXT_mesh_shader)

- **Meshlet 结构**：
    - 每个 Meshlet 包含顶点索引、三角形索引和包围球信息。
    - 预处理阶段将 Mesh 划分为 Meshlets（见第 9 节 Meshlet 生成算法）。
- **Task Shader 逻辑**：
    - 执行视锥体剔除。
    - 执行背面剔除。
    - 执行遮挡剔除（基于上一帧的 H-Z Buffer）。
    - 决定当前 Meshlet 是否需要分发给 Mesh Shader。
- **Mesh Shader 逻辑**：
    - 快速生成顶点和三角形数据，直接送入光栅化器。
    - 替代了传统的 Vertex/Geometry Shader 阶段。

#### 1.4 GPU 剔除 (GPU Culling)

- **两阶段剔除**：
    1. **粗粒度剔除**：Compute Shader 对 Instance 进行剔除，生成可见 Instance 列表。
    2. **细粒度剔除**：Task Shader 对 Meshlet 进行剔除。
- **H-Z Buffer 遮挡剔除**：
    - 使用上一帧的深度图生成 Hierarchical Z-Buffer。
    - 在当前帧进行遮挡测试。
- **间接绘制 (Draw Indirect)**：
    - CPU 只发出一个 `vkCmdDrawMeshTasksIndirectEXT` 调用。
    - 所有的绘制参数（数量、偏移）都由 GPU 在剔除阶段动态生成。

---

### 2. PBR Material System

**工作流**：Metallic-Roughness（与 glTF 兼容）。

#### 2.1 Shader 变体表 (Shader Permutation Table)

| 变体宏 | 描述 | 影响 |
|--------|------|------|
| `USE_ALBEDO_MAP` | 是否使用基础色贴图 | 采样开销 |
| `USE_NORMAL_MAP` | 是否使用法线贴图 | 切线空间计算 |
| `USE_ORM_MAP` | 是否使用组合的 ORM 贴图 | 采样合并 |
| `ALPHA_CUTOFF` | 是否开启 Alpha 裁剪 | 丢弃像素逻辑 |
| `DOUBLE_SIDED` | 是否双面渲染 | 法线翻转 |
| `SKINNING` | 是否支持骨骼动画 | 顶点变换逻辑 |
| `CLEAR_COAT` | 是否支持清漆层 | 额外的镜面反射计算 |

#### 2.2 材质模板注册 (MaterialType Registry)

- **模板定义**：
    - 包含 Shader 源码路径、默认参数值、渲染状态（混合、深度）。
- **预定义模板**：
    - `StandardPBR`：通用金属/绝缘体模型。
    - `Unlit`：不受光模型，用于特效或 UI。
    - `Glass`：折射与透明混合模型。
    - `Skin`：次表面散射 (SSS) 简化模型。
- **注册表管理**：
    - `MaterialSystem` 维护一个全局模板表。
    - 资源加载器（L4-Resource，见 06-resource.md）根据材质文件的 `type` 字段匹配模板。

#### 2.3 混合与 LOD (Blending & LOD)

- **透明度排序**：
    - 透明物体不进入 Visibility Buffer，而是使用传统的 Forward 渲染。
    - 按照从后往前的顺序进行绘制。
- **LOD 切换**：
    - 结合 Scene 模块的 LOD 系统（L5，同层，见 05-scene-world.md）。
    - Renderer 读取 `SelectedLOD` 组件选择对应精度的 Mesh 和 Shader。
    - 远距离物体切换到简化 Shader（如禁用复杂的 ClearCoat 计算）。
- **抖动混合 (Dithered Blending)**：
    - 用于透明物体排序或 LOD 切换时的平滑过渡。

#### 2.4 渲染状态控制

- **双面渲染 (Double-sided)**：
    - 自动处理背面法线翻转。
- **Alpha-to-Coverage**：
    - 解决植被叶片在开启 MSAA 时的锯齿问题。
    - 将 Alpha 值映射到多重采样掩码。

#### 2.5 GPU 数据布局

```cpp
// 存储在 GPU 上的材质常量
struct GPU_MaterialData {
    vec4 baseColor;
    float metallic;
    float roughness;
    float emissiveIntensity;
    float alphaCutoff;
    uint textureIndices[8]; // 0:Albedo, 1:Normal, 2:ORM, 3:Emissive...
    uint flags;
    uint padding[2];
};
```

#### 2.6 实例管理 (Instance Management)

- **引用计数**：
    - 多个物体共享同一个 `MaterialInstance` 时，仅占用一份显存。
- **动态更新**：
    - 支持在运行时通过脚本修改材质参数（如改变颜色），系统自动标记为 Dirty 并同步。
- **句柄化设计**：
    - 用户持有 `MaterialHandle`，内部通过引用计数管理。

---

### 3. Lighting

#### 3.1 基于图像的光照 (IBL)

- **预处理管线**：
    1. **环境映射**：将等距柱状投影 (Equirectangular) HDR 转换为 Cubemap。
    2. **辐照度图 (Irradiance Map)**：对环境图进行漫反射卷积（Diffuse Convolution）。
    3. **预过滤环境图 (Prefiltered Env Map)**：生成不同粗糙度等级的镜面反射图。
    4. **BRDF LUT**：预计算 2D 查找表（NdotV × Roughness），存储 Schlick 近似项。
- **辐照度计算**：
    - 使用蒙特卡洛积分对环境图进行采样。
    - 结果存储在 32x32 的小 Cubemap 中。
- **镜面反射预过滤**：
    - 使用不同的粗糙度作为卷积核。
    - 存储在带 Mipmap 的 Cubemap 中，Mip 0 对应粗糙度 0。

#### 3.2 级联阴影映射 (CSM)

- **级联划分算法**：
    - `split[i] = lambda * near * (far/near)^(i/count) + (1-lambda) * (near + (far-near)*i/count)`。
    - 平衡了近处的高精度和远处的覆盖范围。
- **稳定阴影 (Stable CSM)**：
    - 将阴影相机的移动步长对齐到阴影贴图的像素大小，消除相机移动时的闪烁。
- **视锥拟合**：
    - 自动计算每个级联的最紧凑包围盒，减少阴影贴图浪费。
- **软阴影**：
    - 支持 PCF (Percentage Closer Filtering) 和 PCSS (Percentage Closer Soft Shadows) 实现接触硬化效果。

#### 3.3 点光源阴影 (Point Light Shadows)

- **全向阴影**：
    - 使用 Cube Shadow Map 或双抛物线映射 (Dual-paraboloid mapping)。
- **双抛物线映射**：
    - 相比 Cube Map 需要 6 次绘制，双抛物线只需要 2 次绘制。
    - 缺点是边缘有畸变，适用于远距离或次要光源。
- **阴影图集 (Shadow Atlas)**：
    - 将所有点光源阴影打包进一个大的纹理图集，支持动态分配空间（见第 7 节阴影图集管理）。

#### 3.4 光照探针系统 (Light Probe System)

- **球谐函数 (SH)**：
    - 使用 3 阶 SH（9 个系数）存储低频环境光。
- **探针放置**：
    - 编辑器中手动放置或按网格自动生成。
- **探针体积 (Probe Volume)**：
    - 在空间中生成网格化的探针，支持三线性插值。
- **实时混合**：
    - 支持静态烘焙探针与动态光源的平滑混合。

#### 3.5 大气散射 (Sky & Atmosphere)

- **物理模型**：
    - 基于 Rayleigh 和 Mie 散射理论。
- **Rayleigh 散射**：导致天空呈现蓝色。
- **Mie 散射**：导致太阳周围出现光晕。
- **预计算 LUT**：
    - 生成透射率 (Transmittance)、多重散射 (Multiple Scattering) 和天空视图 (Sky View) 查找表（见第 8 节大气散射 LUT 细节）。
- **大气透视 (Aerial Perspective)**：
    - 根据距离自动计算空气雾效和颜色偏移。

---

### 4. 渲染管线数据流 (Data Flow)

为了清晰描述 Scene Renderer 各子系统如何协作，以下是单帧渲染的数据流向：

1. **场景采集 (Scene Gathering)**：
    - 当前 v0：`RenderSceneSource::Capture` 收集 `MeshRenderer`、`LocalToWorld` 和 loaded mesh AABB，调用 `CullingSystem::Run(view, candidates)` 得到 owning `ViewCullingResult`，再交给 `SceneRenderer::OnUpdate`。
    - Renderer 通过 ECS Query（L3，见 04-ecs.md）读取 `MeshRenderer`、`Light`、`Camera`、`LocalToWorld`，同时写入 renderer-owned frame metrics。可见性不写回 World。
    - Future Scene path：Scene 模块（L5，同层，见 05-scene-world.md）的 `CullObjects` / LOD 系统将写入 Scene-owned `VisibilityState` / `SelectedLOD`，Renderer 再消费这些结果。
    - 提取光源信息（Directional, Point, Spot）。
2. **GPU 剔除 (GPU Culling)**：
    - 将可见列表上传至 GPU（通过 GPU Runtime 的上传环形缓冲区，见 03b-gpu-runtime.md）。
    - 运行 Compute Shader 进行 H-Z 遮挡剔除。
    - 生成 `IndirectDrawCommands`。
3. **几何阶段 (Geometry Pass)**：
    - 执行 Visibility Buffer Pass（Frame Graph Pass，见 03a-rendering-rhi.md）。
    - 写入 `InstanceID` 和 `PrimitiveID`。
4. **阴影阶段 (Shadow Pass)**：
    - 为每个级联（CSM）和动态光源录制阴影图。
    - 阴影贴图写入 Shadow Atlas（见第 7 节）。
5. **光照解析 (Lighting Resolve)**：
    - 全屏 Pass 读取 Visibility Buffer。
    - 检索顶点数据，计算 PBR 参数（见第 6 节 PBR BRDF 细节）。
    - 结合阴影贴图和 IBL 计算最终颜色。
6. **后处理 (Post-Processing)**：
    - 执行 Bloom, TAA, Tonemapping 等（见第 10 节后处理管线集成）。
7. **呈现 (Present)**：
    - 将最终图像拷贝至交换链 Backbuffer（通过 RHI 模块 L2，见 03a-rendering-rhi.md）。

---

### 5. 坐标系定义 (Coordinate Systems)

| 坐标系 | 定义 | 备注 |
|--------|------|------|
| **World Space** | 右手系，Y 轴向上 | 引擎统一空间 |
| **View Space** | 相机位于原点，看向 -Z | 观察空间 |
| **Clip Space** | Vulkan 标准：Z 范围 [0, 1] | 投影后空间 |
| **NDC Space** | X, Y 范围 [-1, 1]，Y 向下 | Vulkan 屏幕空间 |

---

### 6. PBR 物理模型细节 (PBR BRDF)

引擎采用标准的 Cook-Torrance 微表面模型：

- **漫反射 (Diffuse)**：Lambert 模型。
  `f_diffuse = albedo / PI`
- **镜面反射 (Specular)**：
  `f_specular = (D * G * F) / (4 * (N·V) * (N·L))`
    - **D (Normal Distribution Function)**：Trowbridge-Reitz GGX。
    - **G (Geometry Function)**：Smith-GGX。
    - **F (Fresnel Equation)**：Schlick 近似。

---

### 7. 阴影图集管理 (Shadow Atlas Management)

为了减少描述符切换，所有动态光源的阴影贴图被打包进一个全局图集。

#### 7.1 分配算法

- 使用 **MaxRects** 算法进行 2D 矩形装箱。
- 阴影分辨率根据光源在屏幕上的占比动态调整。

#### 7.2 数据结构

```cpp
struct ShadowAtlasSlot {
    uint32_t lightID;
    vec4 uvRange; // x, y, width, height in [0, 1]
    uint32_t lastUsedFrame;
};
```

---

### 8. 大气散射 LUT 细节 (Sky Atmosphere LUTs)

引擎预计算以下查找表以实现实时大气渲染：

- **Transmittance LUT**：存储光线穿过大气层的透射率。
- **Multi-Scattering LUT**：存储多次散射后的能量贡献。
- **Sky-View LUT**：存储从地面看向天空的颜色。
- **Aerial Perspective LUT**：存储相机到物体之间的雾效。

---

### 9. Meshlet 生成算法 (Meshlet Generation)

为了支持 Mesh Shading，引擎在资源导入阶段进行 Meshlet 预处理（由 Resource 模块 L4 触发，见 06-resource.md）：

1. **顶点去重**：合并位置和属性完全相同的顶点。
2. **图划分**：使用 **METIS** 或简单的贪心算法将三角形划分为簇。
3. **约束检查**：确保每个簇不超过 64 个顶点和 126 个三角形。
4. **包围体计算**：为每个 Meshlet 计算包围球（Bounding Sphere）和锥体（Normal Cone）用于剔除。

---

### 10. 后处理管线集成 (Post-Processing Integration)

后处理作为 Frame Graph（L2，见 03a-rendering-rhi.md）的一系列 Pass 实现：

1. **TAA (Temporal Anti-Aliasing)**：利用历史帧和运动矢量。
2. **SSAO (Screen Space Ambient Occlusion)**：基于深度缓冲的遮挡计算。
3. **Bloom**：高亮区域提取与多级高斯模糊。
4. **Tonemapping**：ACES 曲线映射。
5. **Color Grading**：基于 3D LUT 的调色。

---

### 11. GPU 剔除算法步骤 (GPU Culling Algorithm)

1. **Instance 上传**：CPU 将所有潜在可见物体的 AABB 和 Transform 上传至 GPU Storage Buffer（通过 GPU Runtime，见 03b-gpu-runtime.md）。
2. **视锥体剔除**：Compute Shader 对每个 Instance 进行视锥体碰撞检测。
3. **遮挡剔除**：
    - 读取上一帧生成的 H-Z Buffer。
    - 将 Instance AABB 投影至屏幕空间。
    - 比较投影区域的最大深度与 H-Z Buffer 中的对应值。
4. **命令压缩**：使用 `AtomicAdd` 在 GPU 上生成紧凑的 `IndirectDrawCommand` 列表。

---

### 12. 可见性缓冲解析伪代码 (Visibility Buffer Resolve Pseudo-code)

```glsl
// resolve.frag
void main() {
    uint packedID = texture(visibilityBuffer, uv).r;
    uint instanceID = packedID >> 22;
    uint primitiveID = packedID & 0x3FFFFF;
    
    // 检索顶点索引
    uint i0 = indexBuffer[primitiveID * 3 + 0];
    uint i1 = indexBuffer[primitiveID * 3 + 1];
    uint i2 = indexBuffer[primitiveID * 3 + 2];
    
    // 计算重心坐标
    vec3 bary = calculateBarycentrics(screenPos, v0.pos, v1.pos, v2.pos);
    
    // 插值属性
    vec3 normal = interpolate(v0.normal, v1.normal, v2.normal, bary);
    vec2 texCoord = interpolate(v0.uv, v1.uv, v2.uv, bary);
    
    // 采样材质（通过 Bindless 纹理索引，由 GPU Runtime 管理）
    uint materialID = instanceData[instanceID].materialID;
    vec4 albedo = sampleBindless(materialData[materialID].albedoIdx, texCoord);
    
    // 光照计算...
}
```

---

### 13. 性能目标 (Performance Targets)

| 指标 | 目标 | 备注 |
|------|------|------|
| **帧率** | 60+ FPS | 4K 分辨率，主流显卡 |
| **显存占用** | < 4GB | 基础场景 |
| **Draw Calls** | < 100 | 依靠 GPU-Driven 间接绘制 |
| **Shader 编译** | < 1s | 依靠 Pipeline Cache（见 03b-gpu-runtime.md） |

---

### 14. 性能分析集成 (Performance Profiling)

Scene Renderer 深度集成 **Tracy Profiler**（由 Core Foundation L1 提供）：

- **CPU 标记**：使用 `ZoneScoped` 标记每个渲染阶段的耗时（场景采集、GPU 剔除、Pass 录制等）。
- **GPU 标记**：使用 `TracyVkContext` 和 `TracyVkCollect` 收集 GPU 时间戳。
- **内存跟踪**：监控 GPU Runtime 的分配和释放。

---

### 15. 材质实例序列化格式 (Material Instance Serialization)

材质文件采用 **TOML** 格式存储，方便版本控制和手动编辑。序列化由 L3-Serialization（见 14-serialization.md）处理：

```toml
[material]
type = "StandardPBR"
double_sided = false

[parameters]
baseColorFactor = [1.0, 1.0, 1.0, 1.0]
metallicFactor = 1.0
roughnessFactor = 0.5

[textures]
baseColorTexture = "textures/brick_albedo.png"
normalTexture = "textures/brick_normal.png"
```

---

### 16. 关键 Vulkan 扩展使用

Scene Renderer 依赖以下 Vulkan 扩展（由 RHI 模块 L2 暴露，见 03a-rendering-rhi.md）：

| 扩展名称 | 用途 | 理由 |
|----------|------|------|
| `VK_KHR_dynamic_rendering` | 消除 RenderPass 对象 | 简化 Frame Graph Pass 实现 |
| `VK_EXT_descriptor_indexing` | Bindless 纹理 | 消除绑定瓶颈，支持海量纹理访问 |
| `VK_EXT_mesh_shader` | Mesh Shading | 高效几何处理，支持 GPU 驱动剔除 |
| `VK_KHR_synchronization2` | 简化屏障 API | 更清晰的同步描述 |
| `VK_EXT_scalar_block_layout` | 简化 Buffer 布局 | 允许更紧凑的 GPU 数据结构 |

---

## 接口

### C++ 公共 API

```cpp
namespace duct::scene_renderer {

class SceneRenderer {
public:
    SceneRenderer(ecs::World& world,
                  resource::Registry& resources,
                  const resource::AssetRegistry& assets);

    auto OnUpdate() -> duct::Result<void>;

    [[nodiscard]] auto GetRenderItemBatch() const -> const RenderItemBatch&;
    [[nodiscard]] auto GetVisibilitySet() const -> const VisibilitySet&;
    [[nodiscard]] auto GetFrameMetrics() const -> const RenderMetrics&;
};

} // namespace duct::scene_renderer
```

`RenderItemBatch` contributor output contract:

| Contributor | RF-04 status | Contract |
|---|---|---|
| Static mesh | Implemented | `AddStaticMeshItem()` populates `RenderItemKind::StaticMesh` items from `MeshRenderer` submeshes |
| Skinning / deformer | Explicit non-goal | Empty typed output slot exists; later batches add pose/deformer payload without changing base `RenderItem` identity/queue/range contract |
| Particle | Explicit non-goal | Empty typed output slot exists; later batches add billboard/mesh particle source data without reusing RHI descriptors as public scene output |
| Terrain patch | Explicit non-goal | Empty typed output slot exists; later batches add LOD/clipmap/layer indirection while preserving backend-neutral item shape |
| Procedural | Explicit non-goal | Empty typed output slot exists; later batches add compute-generated geometry/indirect ownership without moving descriptor lifetime into SceneRenderer |

### CameraView 结构

```cpp
struct CameraView {
    mat4 viewMatrix;
    mat4 projMatrix;
    float3 position;
    float fov;
    float nearPlane;
    float farPlane;
    uint32_t viewportWidth;
    uint32_t viewportHeight;
};
```

### ECS Query 使用模式

Scene Renderer 通过以下 ECS Query（L3，见 04-ecs.md）读取场景数据：

```cpp
// 当前 v0 渲染实体；可见性由 Capture 的 ViewCullingResult 提供，不写回 World。
world.ForEachEntityWith<MeshRenderer, LocalToWorld>(
    [&](EntityHandle entity, const MeshRenderer& meshRenderer, const LocalToWorld& ltw) {
        const bool culled = culling.IsCulled(entity);
        (void)meshRenderer;
        (void)ltw;
        (void)culled;
    });

// 光源
auto lights = world.Query<Read<Light>, Read<LocalToWorld>>();

// 相机
auto cameras = world.Query<Read<Camera>, Read<LocalToWorld>>();
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| **GPU-Driven Pipeline** | 现代渲染趋势，极大提升海量物体渲染效率。CPU 仅上传场景数据，剔除和绘制由 GPU 自主完成。 |
| **Visibility Buffer** | 相比 G-Buffer 显著降低带宽压力，适合高分辨率渲染。材质计算推迟到解析阶段，减少 Overdraw。 |
| **Bindless Textures** | 消除每物体绑定开销，简化 Shader 编写。通过 GPU Runtime（L2b）管理全局纹理表。 |
| **View-local culling result** | `SceneRenderer` 对 Scene-owned Transform/MeshRenderer/Light 保持只读；`CullingSystem` 返回 owning `ViewCullingResult`，由 `RenderSceneSource` 发布。产品路径不再把可见性写回 World 组件。 |
| **RenderItemBatch as public extraction output** | RF-04 将 SceneRenderer public output 收口到 backend-neutral render items 和 visibility snapshot。RHI handles、descriptor lifetime、pipeline state 和 backend draw/dispatch command 不进入 `RenderItem` 合同。 |
| **Geometry-pass draw payload** | Forward `render_pipeline_forward::GeometryPass` builds RHI indexed draws from `RenderItemBatch`; SceneRenderer does not expose a draw-command accessor. |
| **Renderer-owned frame metrics** | `RenderMetrics` 是当前帧 renderer output 的观测面，统计 matched、visible、culled、invalid/missing resource skip、generated render items、conversion errors、explicit optional texture fallback、hard resource/GPU error 和 material bind group pressure；它不写入 Scene、Resource 或序列化合同。 |
| **Frame Graph Pass 声明** | 所有渲染阶段（几何、阴影、光照、后处理）作为 Frame Graph Pass 声明；FrameGraph 是 frame resource state、pass scheduling、barrier、lifetime、aliasing 的最终 owner，Scene Renderer 只声明需求和执行体。 |
| **Mesh Shading** | 替代传统顶点管线，支持更高效的几何剔除。Task Shader 执行逐 Meshlet 剔除，Mesh Shader 生成顶点。 |
| **Cook-Torrance PBR** | 业界标准，与 glTF 兼容，物理正确且艺术家友好。 |
| **CSM + Shadow Atlas** | 级联阴影处理方向光，Shadow Atlas 打包点/聚光灯阴影，减少描述符切换和 Pass 切换。 |
| **大气散射 LUT** | 预计算查找表实现实时物理大气，避免运行时积分开销。 |
| **后处理作为 Frame Graph Pass** | 与渲染管线统一编排，自动处理资源转换和内存别名。 |
| **Scene Renderer 位于 L5** | 正确的层级位置：与 Scene 同层（L5），高于 RHI（L2）和 ECS（L3），可同时依赖两者。依赖 L5 Scene 是同层单向依赖（类似 L3 ECS/Serialization），不依赖 L6+ 模块，保持渲染核心的独立性。 |
| **Material 模板注册** | 预定义材质模板（StandardPBR, Unlit, Glass, Skin）简化常见用例，同时支持自定义扩展。 |

---

## 被依赖

- `11-editor.md` (L8-Editor) — 编辑器 Viewport 使用 Scene Renderer 渲染场景，Gizmo 绘制通过自定义 Frame Graph Pass 注入
- `08-animation.md` (L6-Animation) — 骨骼动画的 Compute Skinning 输出（Skinning Matrix Buffer）被 Scene Renderer 的 Mesh Shader 消费
- `12-application.md` (Application) — Game Loop 调用 `SceneRenderer::Render()` 驱动每帧渲染

### Fallback CPU reference ownership

`RenderSceneSource` owns fallback environment leases keyed by (WorldId, OutputId). Captures borrow each
resolved handle while valid; successful replacement, unset, view removal, or scene-environment
precedence releases its prior reference. Acquisition is staged until all views publish successfully;
failure keeps prior leases and publishes no new frame. Source destruction releases its leases on the
resource owner thread, before ResourceRegistry destruction. Scene environment handles remain
borrowed. CPU reference release and GPU residency/retirement are separate ownership contracts.

View-local culling 使用拥有数据的连续分类数组；构造时按完整 EntityHandle 排序，
同 index 的不同 generation 不混用，未分类实体保持保守可见。分类输出不写入 ECS。
Source 在 InvalidateFrame 撤销本帧借用后回收 candidate 和 RenderItemBatch 的容量，
按 OutputId 保存供下一次 Capture 独占使用，消失的 view 释放对应 CPU 容量；
共享 SceneRenderer 每次 extract 前接收当前 view 的 batch 容量。复制出的 frozen frame
拥有独立数组，不随回收改变。手动执行 ECS 相机更新后检查 LastError，任一 view 失败
整批 Capture 不发布帧。
内部 culling 输入 scratch 仅在 Run/Wait 的同步范围内借用。

`RenderSceneCaptureRequest.hiddenSceneEntityIds` 是仅在同步 Capture 期间借用的会话隐藏
SceneEntityId span。CollectCandidates 保留这些实体的身份，将 authoringVisible 设为 false，
并跳过资源和包围盒解析。SceneRenderer::OnUpdate 使用同一组排除项，输出
HiddenByAuthoring 分类及原因，不生成 render item。ECS 的 visible 标志和持久场景数据不变；
发布帧拥有生成的记录，不持有排除项的借用。

Capture 每次将隐藏列表构建到 Impl 持有的 unordered_set scratch，清空元素后复用桶容量；
CollectCandidates 和 SceneRenderer::OnUpdate 同步借用同一个集合，调用 scene::IsMeshVisible
组合场景数据可见标志与隐藏身份过滤；ViewportPicker 共用该判定，锁定过滤独立保留。
SceneRenderer 的集合指针默认为空，表示没有会话隐藏排除项。

### Multi-view capture

Capture accepts a nonempty same-serial request list with unique OutputId values and an attached
WorldId per view. SourceDesc binds the initial main world; AttachWorld allocates a source-scoped,
monotonic WorldId and owns that world's scheduler, lighting/environment systems, renderer, culling,
view storage and leases. World services are borrowed until DetachWorld; identity never uses addresses.
Scheduler updates transforms, lighting and environment once per participating world per frame.
Camera resolution, hidden filtering, culling and extract run separately for each view, using either
that world's CameraSystem or the request's external camera. No active ECS camera is an observable
hasActiveCamera=false frame with no geometry, never a camera fallback. Published owning frames are
addressed by (serial, OutputId); a failure in any view invalidates the whole publication. DetachWorld
invalidates all publications, releases the world's fallback references and erases all its systems and
CPU storage before the caller can destroy the borrowed world. Unknown attachment requests fail.
