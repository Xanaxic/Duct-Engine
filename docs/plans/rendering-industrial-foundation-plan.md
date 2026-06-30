# Duct Engine Industrial Rendering Foundation Plan

> Status: active execution source
> Scope: final industrial rendering foundation for Duct Engine
> Language: Chinese
> Repo: `D:\Projects\Duct-Engine`
> Date: 2026-06-27

## 0. 这份计划要解决什么

这份计划是 RF-00 之后渲染地基的唯一 active execution source。旧
`rendering-technique-seams-architecture-plan.md` 已被本计划吸收，只能作为设计背景阅读，
不得作为并行执行路线或命名来源。本文不是为了把当前渲染代码“修一修继续用”，也不是为了在
现阶段找一个最省事的实现顺序。它定义的是 Duct Engine 后续长期使用的工业化渲染地基：一套稳定、
可扩展、可验证、可替换后端、可承载现代渲染技术演进的渲染架构。

用户明确要求：

- 目标是最终工业化地基，不是短期折中。
- 当前 rendering 地基如果方向不对，可以重构或替换。
- 不为了兼容旧路径牺牲长期维护性。
- 缺少插件、材质 schema、shader 系统、frame graph、D3D12 parity、资源 cook、GPU-driven 等关键能力时，计划必须补齐，而不是绕开。
- 以大型引擎的长期标准对齐，后续主要精力应能放在渲染技术本身，而不是反复动地基。

本计划因此采用一个明确原则：

> Runtime 架构不保留拖累长期维护的兼容层。旧代码要么迁移到新地基，要么移动到 lab/test，要么删除。持久化资产只允许通过显式版本迁移工具升级，不允许运行时静默兼容、隐式 fallback、双语义路径长期并存。

## 1. 当前 repo 事实基线

本计划基于当前仓库事实，而不是基于文档愿望推导：

- `application` 已存在，并且是产品级 app loop / render path assembly / `EngineContext` / `ApplicationDesc::renderPathFactory` 的真实入口。
- 当前 `duct::app::IRenderPath` 是 application 层接口，已有 `Tick()`、`BuildFrameGraph()`、`OnFramebufferResized()`、`Shutdown()`、`HandleEvent()`。
- `ScenePreviewRenderPath` 是 application-owned scene preview/product scene 路径，输出支持 swapchain 或 viewport texture，已经承担真实 preview/app 渲染入口。
- `rendering/rhi` 已有 backend-neutral 公开契约。
- Vulkan 1.3 路径较完整，是当前真实 draw/resource backend。
- D3D12 是公开 backend participant 和长期 parity target，不是 proof-only backend；目前仅有
  clear-present/proof slice，resource/draw/readback 尚未达到 Vulkan parity，后续 shared RHI
  contract 验证必须给 D3D12 单独信号，不能用 Vulkan-only 成功替代。
- `frame_graph` 在本计划起草时是 v0 builder/compile/execution plan；Pre-RF11 hardening 已让 FrameGraph 执行 backed texture/backbuffer/history/imported texture barrier，并对 unbacked transient barrier 与 queue sync point 显式失败。完整 transient physical allocation、physical aliasing、buffer/AS backend barriers、async compute 和 imported resource lifetime 仍是后续工业化职责。
- `scene_renderer` 已能从 ECS 收集 draw command，支持 PBR v0、GPU mesh/material/texture/environment cache、skybox/IBL set=2、DamagedHelmet E2E；但缺少 LOD、instancing、GPU culling、scene-owned visibility、项目级 environment import/cook UI、更完整 golden/image diff、D3D12 parity。
- `material_resource.h` 当前是固定 PBR 字段，缺少 material model id、schema version、参数块版本、显式迁移策略。
- `mesh_resource.h` 当前只有 `StaticPbr` 顶点格式、vertices/indices/submeshes/bounds，缺少 mesh schema version、LOD、meshlet/cluster、streaming-friendly 表达。
- `gpu-resource-bridge` 是 v0 同步上传桥，缺少 staging ring、async upload、row pitch 对齐、residency/retirement 等最终职责。
- `post-processing` 目前只有 Reinhard tonemap 和 ViewportColor/editor path，缺少工业 post chain、history、TAA、bloom、color grading、debug exposure。
- 当前仓库没有成熟插件系统；计划必须定义插件/模块标准，而不是把插件当作临时 register 函数。

## 2. 最终结果定义

完成本计划后，Duct Engine 的 rendering 地基应达到以下结果。

### 2.1 架构结果

- 有一个 engine 层 `render_core`，负责渲染设置 contract、能力协商、registry descriptor、frame context、frame lifecycle contract、跨技术共享契约；它不直接依赖具体 scene renderer、pipeline、postprocess 或 backend implementation。
- 有一个 engine 层 `render_runtime` / composition target，负责把 `render_core` 的 contract 和具体 scene renderer、pipeline、postprocess、shader、asset、FrameGraph、RHI dispatch 装配成可运行实例。
- application 层只适配产品入口和窗口/viewport 输出，不再承载 scene renderer、shader、material、pipeline、post chain 的领域决策。
- renderer 级接口不再命名为 `IRenderPath`，避免和 `duct::app::IRenderPath` 混淆；采用
  `IRenderPipeline` / `RenderPipelineInstance` 作为 renderer 内部主抽象。`duct::app::IRenderPath`
  只保留 application adapter 语义：接收 app loop/window/event/viewport 生命周期，再把工作委托给
  `RenderRuntimeInstance`，不得成为 renderer 内部 pipeline/provider 的主抽象。
- scene rendering 的真实入口统一为：

```text
ApplicationDesc / Project Render Settings
  -> RenderSetupDesc
  -> RenderSetup validation and capability negotiation
  -> RenderRuntimeInstance / RenderFrameLifecycle
  -> app::IRenderPath adapter
  -> FrameGraph compile/execute
  -> RHI dispatch/backend submit/present
```

- clear / triangle / textured_quad 等 demo/smoke 路径不再作为产品渲染架构的并列主路径；它们只能作为 lab/test/sample 或 backend smoke gate 存在。
- FrameGraph 成为 frame resource state、pass scheduling、barrier、lifetime、aliasing 和 queue
  scheduling 的最终 owner。不允许 render pass、post pass、scene renderer、backend smoke path 或
  application adapter 绕过 FrameGraph 私自处理跨 pass resource state；当前 v0 未实现的部分必须
  作为 FrameGraph 后续硬化交付，而不是迁给局部 pass。
- Shader library、shader reflection、pipeline layout、descriptor/bind group layout、pipeline cache 全部进入版本化契约。
- Material、Mesh、Geometry、RenderItem、Lighting、Sky、Post、GI、DebugView 都有明确 owner、schema、生命周期和 extension point。
- Vulkan 和 D3D12 都是第一等 public backend parity target，RHI contract 不允许 Vulkan-only 假定泄漏到上层。
- 插件/模块系统是 engine 级能力，不是 rendering 私有 hack；render plugin 通过 manifest、ABI version、extension registry、shader/asset schema 声明接入。

### 2.2 工程结果

- 每个长期 public contract 都有版本、验证、错误路径和测试。
- 对旧 schema 的处理只发生在显式 importer/migration/cook 工具中；runtime 不做隐式旧格式适配。
- 所有 fallback 必须可见、可诊断、可失败；不允许“缺什么就默默换默认材质/默认 shader/默认 sky/默认 backend”。
- 所有 feature downgrade 必须来自显式 capability negotiation，且结果进入 diagnostics。
- frame lifecycle、swapchain/output、device lost、retirement/fence 规则进入渲染地基，不靠 application 层临时顺序约定维持正确性。
- 新 backend、新 geometry path、新 shading model、新 post pass、新 GI provider 可以接入，但必须通过固定 registry 和 validation gate。
- 每个 batch 结束时都有可运行的 build/test/golden/perf gate，不能只靠编译通过证明架构闭合。

## 3. 非目标

以下不是本计划的目标：

- 不追求保留旧 rendering API 的源码兼容。
- 不把当前 `SceneRenderer` 包一层薄 wrapper 就宣布工业化完成。
- 不把插件系统降级为“几个全局函数注册 callback”。
- 不把 FrameGraph 降级为 pass vector 或 render target 列表。
- 不把 D3D12 永久保留为 clear-present demo backend。
- 不以“Vulkan 能跑”为准判定上层 contract 正确。
- 不把材质 schema、mesh schema、shader variant key 当作本地 struct 随手改。
- 不把 editor viewport 的特殊性泄漏成 runtime renderer 的默认设计。
- 不在 runtime 中长期支持历史资产语义；资产升级必须通过版本化 migration/cook。

## 4. 总体原则

### 4.1 产品路径优先

所有架构判断以真实产品路径为准：

- runtime app scene view
- editor viewport scene view
- project launcher preview
- GPU backend execution
- cooked project asset loading
- test/golden/perf gates

模块存在、文档存在、helper API 存在，都不能证明路径真实闭合。

### 4.2 旧路径处理原则

旧路径分三类处理：

| 类型 | 处理方式 | 说明 |
|---|---|---|
| 产品渲染路径 | 迁移到新地基 | 不保留旧 runtime 分支 |
| backend smoke/sample | 移到 lab/test | 不参与产品架构 |
| 已持久化资产格式 | migration/cook 显式升级 | runtime 不静默兼容 |

### 4.3 Backend-neutral 原则

上层 renderer 不允许假设：

- Vulkan descriptor set 编号等于最终 binding model。
- Push constant 大小永远够用。
- Combined image sampler 永远可用。
- Render target layout transition 可以由 pass 自己随手处理。
- Shader reflection 只有 SPIR-V。
- Pipeline cache 只服务 Vulkan。
- Texture upload row pitch 可以按 Vulkan 路径偷懒。

RHI capability 是契约，不是优化提示。

### 4.4 显式失败原则

以下情况必须返回 `Result<T>` / diagnostic，不允许 silent fallback：

- pipeline 不存在
- material model 不被 pipeline 支持
- shader variant 不存在或 reflection mismatch
- mesh format 不被 geometry backend 支持
- backend 缺少 required feature
- frame graph resource 未声明却被读取/写入
- plugin ABI/version/dependency 不匹配
- asset schema 版本无法迁移
- environment/IBL 缺资源但 pipeline 声明为 required

### 4.5 Extension point 不是随意正交

不是每个渲染概念都要做成同等自由组合。最终架构采用“pipeline owns composition, providers declare capabilities”的方式：

- `RenderPipeline` 决定整帧结构和主要资源布局。
- `GeometryBackend` 决定 draw/dispatch submission 形态。
- `ShadingModel` 决定 material surface 和 shader contract。
- `LightingProvider` / `ShadowProvider` / `GIProvider` / `SkyProvider` 提供被 pipeline 接纳的能力。
- `PostProcessPass` 只在 pipeline 允许的 post chain slot 中运行。
- `DebugView` 只能读取声明过的 frame resources。
- Plugin 只能通过 registry 接入这些 extension point，不能直接改 core 私有状态。

这样可以扩展，但不会变成不可验证的任意组合爆炸。

## 5. 最终模块分层

### 5.1 目标模块

建议最终形成以下 engine rendering 模块。命名可以在实施前按 CMake/archmap 规则微调，但职责边界不应改变。

| 模块 | 层级倾向 | 职责 | 禁止事项 |
|---|---:|---|---|
| `rendering/rhi` | low | backend-neutral device/resource/command/bind/pipeline contract | 禁止泄漏 Vulkan/D3D12 私有类型到上层 |
| `rendering/vulkan` | backend | Vulkan implementation target `duct_rhi_vulkan` | 禁止上层依赖 Vulkan-only assumption |
| `rendering/d3d12` | backend | D3D12 implementation target `duct_rhi_d3d12` | 禁止长期停留在 clear-present |
| `rendering/rhi_dispatch` | backend-neutral assembly | 唯一定义 public RHI factory/adapter/presentation dispatch | 禁止 `duct_rhi` 或 render core 重新吞 backend factory |
| `rendering/frame_graph` | low/mid | pass/resource/barrier/aliasing/queue scheduling | 禁止 pass 绕过资源状态声明 |
| `rendering/gpu_upload` | low/mid | upload/staging/retirement/readback/residency bridge | 禁止同步偷跑成为唯一机制 |
| `rendering/shader_system` | mid | shader library、reflection、variant、pipeline layout、cache key | 禁止 shader path string 直连 pipeline |
| `rendering/render_assets` | mid | material/mesh/texture/environment render schema 和 cook target | 禁止 runtime 容忍旧 schema |
| `rendering/render_core` | mid/high | RenderSetup contract、FrameContext、FrameLifecycle contract、registry descriptor、capability negotiation | 禁止依赖 application/editor/concrete pipeline/backend implementation |
| `rendering/render_runtime` | mid/high composition | 按项目设置装配 selected pipeline/providers/FrameGraph/RHI dispatch 并持有 runtime instance | 禁止定义新的 public RHI factory 或绕过 `render_core` registry |
| `rendering/scene_renderer` | high | ECS scene extraction、visibility、RenderItemBatch、scene render data | 禁止直接控制 app loop/window |
| `rendering/pipelines/forward` | high | Forward/Forward+ pipeline implementation | 禁止把 pipeline contract 写死进 scene renderer |
| `rendering/pipelines/deferred` | high | Deferred pipeline implementation（future plugin pipeline seam，本计划不交付该 target） | 禁止依赖 forward 私有结构 |
| `rendering/postprocess` | high | PostChain、TAA、bloom、tonemap、color grading、debug post | 禁止绕过 pipeline resource declarations |
| `rendering/plugins` | high | rendering extension adapters over engine plugin runtime | 禁止 ad-hoc global singleton |
| `application` | app | app loop、project path、render runtime assembly、window/viewport adapter | 禁止承载 shader/material/pipeline domain logic |
| `editor-app` | product | editor UI、viewport integration、tooling | 禁止成为 engine renderer 的依赖 |
| `labs` | leaf | isolated experiments | 禁止 production 依赖 labs |

### 5.2 依赖方向

最终依赖方向：

```text
editor-app / runtime-app
  -> application
    -> render_runtime
      -> render_core
      -> scene_renderer
      -> pipelines/*
      -> postprocess
      -> shader_system
      -> render_assets
      -> frame_graph
      -> gpu_upload
      -> rhi_dispatch
        -> rhi
        -> vulkan / d3d12 implementations
```

注意：

- `render_core` 不依赖 `application`、`editor-app`、`scene_renderer`、`pipelines/*`、`postprocess`、`vulkan`、`d3d12`。
- `render_runtime` 是 composition/assembly target，可以依赖 concrete renderer modules，但它不能定义新的 public contract 来替代 `render_core`。
- `duct_rhi_dispatch` 继续是 public RHI factory/adapter/presentation dispatch owner；`duct_rhi` 保持 backend-neutral contract。
- `scene_renderer` 不依赖 `application` 或 `editor-app`。
- `pipelines/*` 不依赖具体 app。
- `plugins` 依赖 engine plugin runtime contract，但 plugin runtime 不依赖 rendering plugin 实现。
- `labs` 只依赖 engine，production 不依赖 labs。
- `rendering/pipelines/deferred` 是 registry-pluggable 的未来 pipeline 形状，用来证明 `IRenderPipeline` contract 不被 forward 私有结构锁死；RF-00 到 RF-19 的交付目标只有 RF-05 `rendering/pipelines/forward`，不得为了匹配表格提前创建空 deferred target。
- 当前 repo 的 `scene_renderer` 仍持有 `GpuMeshCache`、`GpuMaterialCache`、`GpuTextureCache`、`GpuEnvironmentCache` 和 `RenderEnvironmentSystem`。这些是迁移源，不是最终边界；最终 GPU residency/cache owner 必须迁到 GPU residency/upload 层，environment/skybox/IBL owner 必须迁到 provider/render asset contract。

## 6. 关键 contract 设计

### 6.1 Renderer 级主接口

现有 `duct::app::IRenderPath` 保留为 application adapter 接口，但 renderer 内部新建：

```cpp
namespace duct::render {

class IRenderPipeline {
public:
    virtual ~IRenderPipeline() = default;
    virtual RenderPipelineId Id() const noexcept = 0;
    virtual RenderPipelineCapabilities Capabilities() const = 0;
    virtual Result<RenderPipelineInstance> CreateInstance(RenderPipelineCreateContext&) = 0;
};

class RenderPipelineInstance {
public:
    Result<void> BeginFrame(RenderFrameBeginContext&);
    Result<void> Extract(RenderExtractContext&);
    Result<void> BuildFrameGraph(RenderGraphBuildContext&);
    Result<void> EndFrame(RenderFrameEndContext&);
};

}
```

约束：

- `IRenderPipeline` 不处理 window events。
- `IRenderPipeline` 不直接 present。
- `IRenderPipeline` 不读取 app/editor singleton。
- frame 资源只能通过 FrameGraph/FrameContext contract 暴露。
- pipeline instance 必须有显式创建、frame、shutdown 生命周期。

### 6.2 RenderSetup 状态机

`RenderSetup` 是 scene rendering 产品路径的强制入口。它不应该覆盖 UI-only path 或 backend smoke lab，但所有产品 scene rendering 必须经过它。

状态机：

```text
Unconfigured
  -> Described
  -> Validating
  -> CapabilitiesNegotiated
  -> ResourcesCreated
  -> RuntimeReady
  -> ActiveFrame
  -> RuntimeReady
  -> ShuttingDown
  -> Destroyed
```

非法状态：

- 未完成 capability negotiation 就创建 pipeline instance。
- 未创建 render targets 就 build frame graph。
- swapchain/output resize 或 out-of-date 后继续 acquire/present 旧 swapchain extent 的 frame resources。
- editor viewport texture resize 未声明 same-frame 或 one-frame-latency extent policy，却继续使用旧 viewport texture extent。
- backend lost 后继续提交 draw。
- scene output mode 变更后复用旧 pipeline instance。
- project settings 变更后只改局部字段但不重建受影响资源。

`RenderSetupDesc` 至少包含：

- backend policy
- output set policy: one or more swapchain / viewport texture / offscreen capture outputs
- render pipeline id
- shading model policy
- geometry backend policy
- post chain policy
- lighting/shadow/GI/sky policy
- target color format/depth format/HDR policy
- MSAA/sample count
- render resolution policy
- viewport extent policy: `SameFrameLayoutResolved` / `OneFrameLatencyViewport`（只允许用于 editor viewport texture，不得放宽 swapchain stale-extent 规则）
- required/optional feature flags
- debug/profiling capture flags
- project asset root/cook profile

### 6.3 RenderFrameLifecycle / OutputSurface

`RenderSetup` 只解决“该用什么渲染配置启动”。工业地基还必须把“每一帧如何 acquire、build、submit、present、abort、retire”变成 engine contract，不能继续让 application 以本地顺序直接驱动 RHI。

新增 renderer contract：

```text
RenderFrameLifecycle
  BeginFrame(RenderFrameBeginDesc)
  AcquireOutputs(RenderOutputSet)
  BeginGraphBuild()
  SubmitFrame(FrameGraphExecutionPlan)
  PresentOutputs()
  AbortFrame(RenderFrameAbortReason)
  RetireCompletedFrames()
```

输出抽象：

```text
RenderOutputSet
  OutputId
  SurfaceId
  ViewportId
  OutputKind: Swapchain / ViewportTexture / Offscreen / Capture / XRViewArray
  Extent
  Format
  ColorSpace
  PresentMode
  ResizePolicy
  FencePolicy
```

帧状态机：

```text
Idle
  -> FrameBeginning
  -> OutputsAcquired
  -> GraphBuilding
  -> Submitted
  -> Presenting
  -> Retiring
  -> Idle

Any active state
  -> Aborting
  -> Retiring
  -> Idle

Any state
  -> DeviceLost
  -> RecreateRequired or Destroyed
```

UI/editor 帧所有权规则：

- 每个产品 swapchain frame 只能有一个 acquire/submit/present owner：`RenderFrameLifecycle`。`ImGuiBackend`、editor chrome、project launcher、UI lab 不能直接拥有 RHI frame sequence。
- `RenderSetup` 仍然是 scene rendering 的强制入口；UI-only frame 不需要创建 scene `RenderSetup`，但必须使用 frame-lifecycle-only contract 来获得 `FrameToken` / `FrameSlot` / `FrameSerial`、device-lost/out-of-date diagnostic 和 fence retirement。
- editor scene viewport 是 composite frame：同一个 `RenderFrameLifecycle` frame 内，scene pipeline 写 `ViewportTexture` output，ImGui/editor chrome 作为 final swapchain pass 消费该 texture 并输出到 swapchain。不得形成 “scene lifecycle 一套、ImGui swapchain frame 另一套” 的双 owner。
- editor composite frame 不能被描述成简单的 “scene -> ImGui” 单向线性顺序；contract 必须表达帧内 UI layout 依赖：
  1. `UiLayoutPhase`：开始 ImGui UI frame，运行 editor chrome/layout/input capture，只解析 viewport panel rect、viewport extent、camera/control request；该阶段不得 acquire/present swapchain，也不得提交 RHI work。
  2. `SceneViewportPhase`：用 layout 阶段解析出的 viewport extent / camera input 渲染 scene 到 `ViewportTexture`，由 FrameGraph 记录 texture lifetime/state。
  3. `UiDrawPhase`：生成最终 ImGui draw data，把 `ViewportTexture` 作为 UI texture 消费，并作为 swapchain output pass 提交。
- editor viewport extent latency 必须是显式 policy，不能靠 `SetViewportRenderSize()` 这类 side-channel 的调用顺序隐含：
  - `SameFrameLayoutResolved`：推荐最终模式，本帧 `UiLayoutPhase` 解析出的 extent 立刻用于本帧 `SceneViewportPhase`。
  - `OneFrameLatencyViewport`：只允许作为 editor viewport texture 的迁移/兼容执行策略。本帧 scene 使用上一帧已验证的非零 viewport texture extent，本帧 UI layout 产出的 extent 成为下一帧 request；必须有 diagnostic/telemetry 标明 pending resize，且不得用于 runtime scene output、swapchain output 或 offscreen capture 的 stale extent 处理。
  - `OneFrameLatencyViewport` 不违反 §6.2 的 swapchain stale-extent 禁令，因为它只作用于 editor 内嵌 viewport texture 的 render resolution；swapchain resize/out-of-date 后继续 acquire/present 旧 swapchain extent 仍是非法状态。
- project launcher 是 UI-only frame：没有 scene pipeline，但 ImGui pass 仍作为 lifecycle/FrameGraph consumer 运行，并通过 lifecycle token 获取 per-frame resources。
- `ImGuiBackend::BeginFrame()` 只表示 UI state/draw-list frame begin，不表示 RHI `BeginFrame()`；`ImGuiBackend::Render()` 必须接收 lifecycle/FrameGraph 提供的 frame token，而不是在 pass 内调用 `RHIDevice::GetFrameResourceContext()`。
- `EditorImGuiFrameScope` 只能管理 ImGui UI frame begin/end 的异常收口，不能成为 swapchain acquire/submit/present/retire owner。
- labs 可以保留实验性 wrapper，但任何 product path 的 UI frame side-channel 都必须在 RF-02 收口。

必须进入 contract 的失败/边界：

- owner thread：明确 Main thread、Render thread、JobSystem worker 对 RenderFrameLifecycle、FrameContext、RHI device、FrameGraph builder 的访问权限。当前实现可以继续单线程执行，但 contract 不能把 main-thread 直驱固化为最终模型。
- Main -> Render handoff：定义 `RenderFrameSnapshot`，包含 camera/view、visible scene snapshot、render settings、time/interpolation alpha、output set、debug flags。render thread 不直接读取 mutable scene/editor state。
- frames in flight：定义 max frames-in-flight、frame slot、frame serial、back-pressure policy、CPU submit lead、GPU fence retirement，避免无限排队或错误复用 frame resource。
- frame pacing：定义 present mode、max frame latency、vsync/offscreen/capture pacing、fixed-step simulation 到 variable-rate render 的 interpolation 输入。
- frame resource token：当前 RHI 的 `FrameResourceContext` 只能在 BeginFrame 到 Submit/Abort 之间有效；最终必须由 `RenderFrameLifecycle` 或 `FrameContext` 暴露 `FrameToken` / `FrameSlot` / `FrameSerial` / per-output frame token，禁止 app/editor pass 直接调用 `RHIDevice::GetFrameResourceContext()` 形成侧通道。
- minimized / zero-size output：不能继续 acquire invalid swapchain image；必须进入 paused/no-present frame policy。
- swapchain out-of-date / suboptimal：必须返回 resize/recreate required diagnostic，不允许当普通 present failure 吞掉。
- device lost：必须通过 RHI device-lost seam 进入 RenderFrameLifecycle diagnostic 和 recreate/teardown path。
- submit 后 fence signal failure：必须保留已提交 frame slot 的安全语义，不能假设资源可立即复用。
- multi-output：每个 output 有独立 resize/present/fence 结果；单 output 失败不能隐式污染未提交 output。
- editor multi-viewport / future multi-window：使用 `OutputSet` 表达，不用在 editor-app 中复制一套 viewport texture 特例。
- XR/multiview：可作为后续技术，但 `XRViewArray`、view count、per-view camera、multiview capability negotiation 的 seam 必须在 contract 中存在。

RF-01 必须先建立这个 contract 的类型、状态机和测试；RF-02 再把 application game loop 接入。任何 pipeline batch 都不能直接调用 `RHIDevice::BeginFrame()` / `SubmitAndPresent()` 绕过 RenderFrameLifecycle。

### 6.4 Capability negotiation

每个 provider 声明：

- required RHI features
- optional RHI features
- resource format requirements
- shader model requirements
- descriptor/bind group requirements
- push constant/root constant requirements
- queue requirements
- history resource requirements
- asset schema requirements

negotiation 输出：

- selected backend capability set
- selected pipeline
- selected providers
- accepted optional features
- rejected optional features and reasons
- hard failure list
- diagnostic records

规则：

- required feature 缺失必须失败。
- optional feature 缺失必须记录 downgrade diagnostic。
- downgrade 不能改变用户显式 required policy。
- 不允许 provider 在 frame 内临时发现 capability 不够后静默换路径。

### 6.5 FrameContext

FrameContext 不应是公开可随意写字段的结构。最终形式：

```cpp
class FrameContext {
public:
    FrameIndex FrameNumber() const noexcept;
    FrameTime Time() const noexcept;
    RHIBackend Backend() const noexcept;
    RHIFeatureProfile FeatureProfile() const noexcept;

    Result<FrameTextureView> GetTexture(FrameResourceId id, AccessIntent intent) const;
    Result<FrameBufferView> GetBuffer(FrameResourceId id, AccessIntent intent) const;
    Result<ProviderPrivateContext&> GetProviderContext(ProviderId id);
    Diagnostics& Diagnostics();
};
```

规则：

- shared field 进入 core ABI 前必须证明多个 provider 真实需要。
- provider-private state 放入 provider context，不污染公共 frame ABI。
- resource access 必须绑定 access intent。
- 未声明资源访问必须失败。
- FrameContext 不能保存跨 frame dangling RHI handle。

### 6.6 FrameGraph 最终职责

FrameGraph 最终负责：

- pass DAG
- transient texture/buffer 声明
- imported resource 声明
- resource read/write state
- barrier synthesis
- aliasing
- lifetime analysis
- pass culling
- async compute/copy queue scheduling
- debug dump
- graph validation
- execution statistics

FrameGraph 不负责：

- 决定用户选择哪个 render pipeline
- 持有 scene world
- 持久化 asset
- 替代 shader/material registry

### 6.7 Shader system

Shader system 最终负责：

- shader package/cook output
- source identity and stable shader id
- backend bytecode: SPIR-V / DXIL
- reflection data
- bind group layout
- push/root constant layout
- vertex input layout
- render target format compatibility
- shader variant key ABI
- shader permutation pruning
- pipeline state object cache key
- pipeline cache invalidation
- debug name/source mapping
- material graph generated shader provenance
- ray tracing shader stages and shader binding table metadata

`ShaderVariantKey` 必须版本化，且 hash 输入必须稳定：

- shader id
- entry points
- backend
- shader model
- material model id
- material graph source id and graph hash when generated by graph compiler
- geometry backend id
- render pipeline id
- pass id
- feature defines
- render target formats
- depth/stencil state
- vertex layout id
- bind group layout hash
- specialization constants
- ray tracing pipeline layout / shader binding table layout when applicable

禁止：

- 运行时通过文件路径 string 直接拼 shader。
- Vulkan/D3D12 使用不同语义的 variant key。
- shader reflection mismatch 时 fallback 到空 layout。
- material graph 生成 shader 后丢失 source graph provenance。
- DXR/Vulkan ray tracing shader stage 被塞进普通 graphics pipeline key。

### 6.8 Material schema

最终 material resource 不再是固定 PBR struct，而是版本化 material asset：

```text
MaterialAsset
  schemaVersion
  materialModelId
  parameterBlockSchemaId
  textureSetSchemaId
  featureFlags
  renderQueue
  surfaceOptions
  parameterData
  textureBindings
  fallbackPolicy: explicit error policy only, no silent fallback
```

内置 material model：

- `StandardPBR`
- `Unlit`
- `Sky`
- `Debug`
- `PostProcess`
- 后续可加入 `Subsurface`、`Hair`、`ClearCoat`、`Terrain` 等，但必须通过 schema/registry。

Material source graph seam：

- `MaterialGraphAsset` 是 source/project asset，拥有 schema version、node ABI version、graph id、graph hash、exposed parameters、generated shader requirements。
- Graph compiler 负责把 material graph cook 成 `MaterialAsset`、shader package、variant requirements 和 parameter block schema。
- `ShaderVariantKey` 必须包含 graph hash / generated shader provenance，避免 graph 改了但 pipeline cache 复用旧 shader。
- Node ABI 改动必须进入 migration/cook，而不是 runtime 兼容旧 graph。
- Material editor 只是 source graph authoring UI，不拥有 runtime material contract。

规则：

- material model 必须由 pipeline 支持。
- 参数 block 必须和 shader reflection/material schema 对齐。
- texture slot 缺失必须由 material schema 明确声明是否允许。
- 默认材质只能作为 editor/tool 创建资产的显式选择，不能作为 runtime 缺失资源 fallback。
- 历史 material 只允许 importer/migration tool 升级，不允许 runtime 双读旧结构。
- graph material 和 hand-authored material 走同一个 cooked runtime `MaterialAsset` contract，runtime 不读取 editor graph。

### 6.9 Mesh / Geometry schema

最终 mesh resource 应支持：

- schemaVersion
- vertex streams
- index buffer
- submesh ranges
- bounds
- LOD group
- material slots
- meshlet/cluster data
- optional acceleration data
- optional ray tracing acceleration input data
- optional skinning data: skeleton asset id, joint indices/weights streams, bind pose reference, morph/deformer streams
- compression/cook profile
- source asset identity
- GPU upload layout

初始 canonical geometry backend：

- `TraditionalIndexedGeometry`

后续扩展：

- `GpuDrivenIndexedGeometry`
- `MeshletGeometry`
- `MeshShaderGeometry`
- `VirtualizedGeometry`

规则：

- scene renderer 输出 `RenderItemBatch`，不输出 backend-specific draw command。
- geometry backend 将 `RenderItemBatch` 转为 draw/dispatch/indirect commands。
- meshlet/cluster 是 geometry backend 能力，不应该污染普通 material schema。
- Mesh schema 迁移必须和 Material schema 同级对待。
- Skinned mesh 数据是 mesh/resource/cook contract，不是 `SkinningProvider` 私有临时数据。
- Ray tracing BLAS input 数据是 geometry cook contract，不是 GI provider 私有临时数据。

Ray tracing foundation seam：

- RHI capability 必须显式声明 ray tracing support、acceleration structure support、shader table support、ray dispatch limits。
- RHI resource model 必须能表达 BLAS/TLAS、scratch buffer、compaction/readback metadata。
- FrameGraph 必须能表达 acceleration-structure build/update/read barriers。
- Shader system 必须能表达 raygen/miss/closest-hit/any-hit/intersection/callable stages、RT PSO、SBT layout。
- Geometry cook 必须能输出 BLAS build input，dynamic/skinned geometry 必须声明 update/refit/rebuild policy。
- D3D12 DXR 和 Vulkan ray tracing 都必须走同一 backend-neutral contract；unsupported backend 必须 setup-time failure。

### 6.10 Render item contract

最终 scene extraction 输出：

```text
RenderItem
  entity identity
  transform
  bounds
  geometry handle
  material instance handle
  visibility layer
  render queue
  sort key inputs
  instance data range
  motion data
  debug tags
```

`DrawCommand` 只能作为某个 geometry backend 的内部结果，不应作为 scene renderer 的 public contract。

### 6.11 Non-static Render Contributors

最终地基不能只服务 static mesh。即使 animation、terrain、particles、procedural rendering 暂未实现，地基也必须保留可验证 seam，避免后续把它们硬塞进 static geometry path。

新增 contributor contract：

```text
IRenderContributor
  ContributorId
  ContributesTo: Geometry / Lighting / Volume / Post / Debug
  RequiredCapabilities
  Extract(RenderExtractContext, RenderContributionBuilder)
```

必须预留的 provider/source：

- `SkinningProvider` / `DeformerProvider`：负责 skeleton/skinning/deformation GPU buffer、previous/current pose、motion vector 输入。
- `ParticleRenderSource`：负责 billboard/mesh particle、simulation buffer、transparent queue、soft particle depth 输入。
- `TerrainPatchProvider`：负责 terrain patch/clipmap、material layer indirection、LOD selection、height/normal data。
- `ProceduralRenderSource`：负责 compute-generated geometry、append/consume buffers、indirect args ownership。
- `VolumeRenderSource`：负责 fog/cloud/volume texture 和 transparent/lighting integration。

规则：

- contributor 输出 `RenderItemBatch` 或 provider-declared frame resources，不直接提交 RHI commands。
- transparent sorting、motion vector、history reset、visibility layer 必须有共享 contract。
- skinned/particle/terrain/procedural path 不能要求修改 `MaterialAsset` 或 `MeshAsset` 的私有语义才能接入。
- 若某 contributor 是明确非目标，也必须写成 non-goal with seam，而不是留白。

### 6.12 Plugin / module standard

Duct Engine 最终需要 engine 级 plugin runtime；rendering 插件只是其中一种 plugin domain。

插件 manifest 最低要求：

```text
pluginId
pluginVersion
engineAbiVersionRange
pluginAbiVersion
entryPoint
dependencies
providedDomains
providedExtensions
shaderPackages
assetSchemas
requiredRhiFeatures
optionalRhiFeatures
validationSuites
```

插件生命周期：

```text
Discovered
  -> ManifestValidated
  -> DependenciesResolved
  -> BinaryLoaded or StaticLinked
  -> Registered
  -> RuntimeCreated
  -> Active
  -> Deactivated
  -> Unloaded
```

render plugin 可提供：

- render pipeline
- shading model
- geometry backend
- post process pass
- GI provider
- sky provider
- debug view
- shader package
- material/mesh schema extension
- import/cook step

禁止：

- plugin 绕过 registry 改 global state。
- plugin 直接持有 backend 私有对象并暴露给 core。
- plugin 在 frame 中注册/注销 extension。
- plugin 使用未版本化 C++ struct 作为跨 ABI contract。
- plugin 失败后 core 自动忽略并继续跑。

短期可以先实现 static-linked plugin registry，但 manifest、version、lifecycle、validation 不能省。这样未来切到 dynamic plugin 不会重做设计。

## 7. Batch 总览

本宏计划保留最终工业化方向和整体依赖关系；实际执行时以每个 batch 的独立 executable spec 为入口。

| Batch | 名称 | 目标 | 执行 spec |
|---|---|---|---|
| RF-00 | Architecture Lock | 锁定最终 contract、命名、旧路径处理策略 | `docs/plans/batch-rf-00-architecture-lock-spec.md` |
| RF-01 | Render Core Foundation | 建立 `render_core`、RenderSetup、FrameLifecycle、registry、diagnostics | `docs/plans/batch-rf-01-render-core-foundation-spec.md` |
| RF-02 | Product Entry Path Migration | application scene path 强制走 RenderSetup | `docs/plans/batch-rf-02-product-entry-path-migration-spec.md` |
| RF-03 | FrameContext and FrameGraph Contract | 消除 raw/public frame state，建立资源访问契约 | `docs/plans/batch-rf-03-frame-context-frame-graph-contract-spec.md` |
| RF-04 | Scene Extraction and RenderItemBatch | 先把 scene renderer 输出从 DrawCommand 升级为 backend-neutral render item | `docs/plans/batch-rf-04-scene-extraction-render-item-batch-spec.md` |
| RF-05 | Forward Pipeline Rebuild | 再用新 pipeline contract 重建当前 PBR/sky/tonemap 主线 | `docs/plans/batch-rf-05-forward-pipeline-rebuild-spec.md` |
| RF-06 | Material System Finalization | 版本化材质、material model、参数 schema、迁移工具 | `docs/plans/batch-rf-06-material-system-finalization-spec.md` |
| RF-07 | Mesh and Geometry Resource Finalization | 版本化 mesh、LOD、meshlet-ready 数据、geometry backend | `docs/plans/batch-rf-07-mesh-geometry-resource-finalization-spec.md` |
| RF-08 | Shader Library and Pipeline Cache | shader package、reflection、variant、PSO cache | `docs/plans/batch-rf-08-shader-library-pipeline-cache-spec.md` |
| RF-09 | FrameGraph v1/v2 Industrialization | barrier、aliasing、pass culling、debug dump、queue plan | `docs/plans/batch-rf-09-framegraph-industrialization-spec.md` |
| RF-10 | GPU Memory, Descriptor, Upload, Residency | VMA/D3D12MA allocator、descriptor model、staging ring、retirement | `docs/plans/batch-rf-10-gpu-memory-descriptor-upload-residency-spec.md` |
| RF-11 | D3D12 Resource/Draw Parity | D3D12 达到真实 scene rendering parity | `docs/plans/batch-rf-11-d3d12-resource-draw-parity-spec.md` |
| RF-12 | Render Asset Cook Pipeline | shader/material/mesh/environment cook 与 project 资产闭环 | `docs/plans/batch-rf-12-render-asset-cook-pipeline-spec.md` |
| RF-13 | Post Chain and Temporal Foundation | TAA/bloom/color grading/history/motion vectors | `docs/plans/batch-rf-13-post-chain-temporal-foundation-spec.md` |
| RF-14 | Lighting, Shadows, GI, Sky | 标准光照、阴影、IBL、GI/sky provider contract | `docs/plans/batch-rf-14-lighting-shadows-gi-sky-spec.md` |
| RF-15 | GPU-Driven Rendering | indirect、GPU culling、HZB、instance/material GPU buffers | `docs/plans/batch-rf-15-gpu-driven-rendering-spec.md` |
| RF-16 | Meshlet/Mesh Shader/Virtual Geometry Readiness | meshlet builder、mesh shader backend、cluster streaming | `docs/plans/batch-rf-16-meshlet-mesh-shader-virtual-geometry-spec.md` |
| RF-17 | Plugin Runtime and Render Extensions | engine plugin runtime + rendering extension registry | `docs/plans/batch-rf-17-plugin-runtime-render-extensions-spec.md` |
| RF-18 | Editor, Tooling, Debug, Profiling | editor UI、render doc、debug views、capture/profiling | `docs/plans/batch-rf-18-editor-tooling-debug-profiling-spec.md` |
| RF-19 | CI, Golden, Performance Gates | GPU matrix、image diff、benchmark、portability gates | `docs/plans/batch-rf-19-ci-golden-performance-gates-spec.md` |

Batch 顺序允许在局部验证后并行，但 RF-00 到 RF-05 是强依赖链，不能跳过。RF-05 不得在 RF-04 的 `RenderItemBatch` contract 落地前基于旧 `DrawCommand` 搭建新 Forward pipeline。

RF-17/RF-18/RF-19 的正文在 §25-§27，独立 spec 仍是执行时的细节合同；如果宏计划和独立 spec 出现 target roster 或验收命令不一致，以本节 §7.0 target 名册和独立 spec 的更严格门禁为准，并先修文档再执行。

### 7.0 Required test target 名册

下表是 RF specs 的权威 required target 名册。任一 spec 需要改名、拆分或新增 target 时，必须先更新本表，再同步该 spec 的 build / `ctest -N` / `ctest --no-tests=error` 命令。不得在 batch spec 中临时发明另一套 target 名。

| Batch | CPU / non-GPU required targets | GPU / real-content required targets |
|---|---|---|
| RF-01 | `duct_test_render_core` | - |
| RF-02 | `duct_test_application_render_path`, `duct_test_scene_preview_lifecycle` | - |
| RF-03 | `duct_test_frame_graph`, `duct_test_frame_context`, `duct_test_postprocess` | - |
| RF-04 | `duct_test_scene_renderer`, `duct_test_render_item`, `duct_test_visibility` | `duct_test_scene_renderer` |
| RF-05 | `duct_test_forward_pipeline`, `duct_test_render_runtime`, `duct_test_scene_renderer`, `duct_test_postprocess` | `duct_test_gpu_real_model_e2e`, `duct_test_forward_real_model_golden` |
| RF-06 | `duct_test_material`, `duct_test_resource`, `duct_test_shader` | `duct_test_gpu_real_model_e2e`, `duct_test_material_golden` |
| RF-07 | `duct_test_mesh`, `duct_test_geometry`, `duct_test_gpu_upload` | `duct_test_gpu_real_model_e2e`, `duct_test_geometry_golden` |
| RF-08 | `duct_test_shader`, `duct_test_pipeline_cache`, `duct_test_rhi`, `duct_test_d3d12_forward_shader_contract` | `duct_test_shader`, `duct_test_forward_pipeline` |
| RF-09 | `duct_test_frame_graph`, `duct_test_rhi` | `duct_test_frame_graph`, `duct_test_forward_pipeline` |
| RF-10 | `duct_test_gpu_upload`, `duct_test_descriptor`, `duct_test_gpu_memory`, `duct_test_rhi` | `duct_test_gpu_upload`, `duct_test_texture_upload`, `duct_test_d3d12_clear`, `duct_test_gpu_real_model_e2e` |
| RF-11 | `duct_test_rhi`, `duct_test_shader`, `duct_test_d3d12_forward_shader_contract` | `duct_test_forward_transparency`, `duct_test_d3d12_resource_draw`, `duct_test_d3d12_forward_pipeline`, `duct_test_d3d12_real_model_e2e`, `duct_test_d3d12_frame_graph_barriers`, `duct_test_d3d12_ray_tracing_unsupported_or_smoke` |
| RF-12 | `duct_test_asset_identity`, `duct_test_cook_pack`, `duct_test_render_asset_cook`, `duct_test_pack_manifest_rejection` | `duct_test_gpu_real_model_e2e`, `duct_test_render_asset_pack_runtime` |
| RF-13 | `duct_test_postprocess`, `duct_test_post_chain`, `duct_test_taa`, `duct_test_frame_graph`, `duct_test_msaa_resolve` | `duct_test_postprocess_golden`, `duct_test_tonemap`, `duct_test_bloom`, `duct_test_taa`, `duct_test_hdr_output` |
| RF-14 | `duct_test_lighting`, `duct_test_shadow`, `duct_test_gi`, `duct_test_sky`, `duct_test_scene_renderer` | `duct_test_gpu_real_model_e2e`, `duct_test_lighting_golden`, `duct_test_shadow_golden`, `duct_test_sky_golden`, `duct_test_forward_pipeline` |
| RF-15 | `duct_test_gpu_driven`, `duct_test_visibility`, `duct_test_geometry` | `duct_test_gpu_driven`, `duct_test_indirect`, `duct_test_hzb`, `duct_test_gpu_driven_real_model_e2e` |
| RF-16 | `duct_test_meshlet`, `duct_test_geometry`, `duct_test_cook` | `duct_test_meshlet`, `duct_test_mesh_shader` |
| RF-17 | `duct_test_plugin`, `duct_test_render_registry`, `duct_test_extension`, `duct_test_render_plugins` | - |
| RF-18 | `duct_test_editor`, `duct_test_render_debug`, `duct_test_profiling`, `duct_test_golden`, `duct_test_render_thread_snapshot`, `duct_test_shader_hot_reload` | - |
| RF-19 | gate audit uses this full roster plus `duct_test_render_residency_pressure` and benchmark targets | GPU/golden/backend gates use this full roster |

### 7.1 通用验证规则

所有 batch 的验证命令都必须遵守以下规则，即使命令片段中为了阅读省略了重复前缀：

如果后文某个 batch 的宏计划片段只列出执行命令而没有重复 `ctest -N` 注册证明，仍以本节和对应 executable spec 为准；执行者必须补齐注册证明后才能把 gate 视为通过。

1. 所有 required test gate 必须用独立、锚定、target-scoped 的 regex。禁止把 required
   future target 和 existing broad group 写成一个 `a|b|c` alternation 后直接当验收；这会让
   已有测试命中后掩盖新增 target 未注册。
2. 每个 required target 必须先用独立的 `ctest -N` 证明该 target 已注册，再用独立的
   `ctest ... --no-tests=error` 执行。匹配 0 个测试不能算通过。regex 必须匹配实际注册方式：
   - `duct_add_gtest` / GTest discovered tests use `-R "^target::"` because CTest names are
     `target::Suite.Case`.
   - `duct_add_runtime_test` / one-test executables use `-R "^target$"`.
   - CMake aggregate-only targets are verified with `cmake --build --target target`; do not use
     aggregate target names as CTest regex.
3. GPU gate 必须使用 GPU build tree：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^<target-scoped-regex>"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^<target-scoped-regex>"
```

4. Real-content / DamagedHelmet gate 不能只用 `DamagedHelmet` 作为 regex。当前 repo 的真实测试目标是 `duct_test_gpu_real_model_e2e`，后续新增 golden test 必须有明确 target 名，例如 `duct_test_forward_real_model_golden`、`duct_test_d3d12_forward_pipeline`、`duct_test_d3d12_real_model_e2e`。
5. 所有由 `debug-gpu` preset 验收的测试 target 必须在 CMake 注册时带 `gpu` label（并按 backend/窗口需求补 `vulkan`、`d3d12`、`window` 等标签）。当前 `debug-gpu` preset 按 label `gpu` 过滤；缺少该 label 时，target-scoped regex 会和 preset 过滤取交集后变成 0 个测试，不能算 target 已注册。
6. Real-content required gate 必须先准备样本资产：configure GPU preset 时打开 `DUCT_FETCH_TEST_ASSETS=ON` 或提供等价 fetch step，构建 `duct_fetch_gltf_samples`，再运行 required-mode/non-skipping test。资产缺失导致 clean skip 不能算通过。
7. 新增 architecture-visible CMake target 必须同步 architecture front-matter，运行 `archmap check`、`archmap generate`、`archmap check --generated`、`pytest tools/archmap/tests`。
8. 新增 module/layer 必须更新 `tools/check_include_boundaries.py`，让 include boundary 由工具执行，而不是只靠计划文字。
9. Architecture Boundary Gate 是每个 architecture-visible batch 的硬 gate，不是某些验证块里的可选补充。凡是 batch 新建/搬迁 module、CMake target、architecture front-matter、target dependency、layer owner，或把源文件从一个 engine rendering module 迁到另一个 module，都必须在该 batch 验证末尾追加以下命令：

```powershell
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
```

如果 `archmap` 未安装为 console script，按本节 fallback 使用 `python -m archmap.cli ...`。当前计划中至少 RF-04、RF-05、RF-06、RF-07、RF-08、RF-09、RF-10、RF-11、RF-12、RF-13、RF-14、RF-15、RF-16、RF-17、RF-18 都属于 architecture-visible batch；它们的本地验证块即使只列了编译/ctest，也不能视为完整验收，除非同时执行本 gate。执行者不得用“验证块没有重复列出”解释为本 batch 不需要 include-boundary 或 ArchMap gate。
10. 新增测试必须放入当前 repo 测试布局：`tests/unit/**`、`tests/integration/**`、`tests/benchmark/**`、必要样本/黄金图放 `tests/data/**`，并通过 `tests/CMakeLists.txt` / 对应子目录 CMake 注册。

## 8. Batch RF-00 — Architecture Lock

### 目标

把最终架构 contract 锁住，避免后续 batch 一边写代码一边改根概念。

### 文件范围

- `docs/plans/rendering-industrial-foundation-plan.md`
- `docs/architecture/CODEBASE_REALITY.md`
- `docs/architecture/01-core/03a-rendering-rhi.md`
- `docs/architecture/01-core/03b-gpu-resource-bridge.md`
- `docs/architecture/01-core/03c-rendering-scene.md`
- `docs/architecture/01-core/03d-gpu-upload.md`
- `docs/architecture/01-core/03g-gpu-memory.md`
- `docs/architecture/02-systems/16-post-processing.md`
- `docs/architecture/02-systems/gpu-feature-profile.md`
- `docs/architecture/02-systems/06a-asset-identity-database.md`
- `docs/architecture/02-systems/06c-cook-pack-pipeline.md`
- `docs/architecture/05-infrastructure/12-application.md`
- `docs/architecture/05-infrastructure/28-testing.md`
- `docs/plans/rendering-technique-seams-architecture-plan.md`（标记为被本计划吸收，不再作为 active execution plan；RF-11/RF-19 清理时移入 archive）
- `docs/engineering/project-coding-overrides.md`（仅当需要补 Duct-specific 渲染约束）

### 任务

1. 明确 renderer 内部接口命名为 `IRenderPipeline` / `RenderPipelineInstance`，不复用 `IRenderPath`。
2. 明确 `duct::app::IRenderPath` 只作为 application adapter。
3. 明确产品 scene rendering 必须经过 `RenderSetup`。
4. 明确 clear/triangle/textured_quad 的最终归属：test/lab/sample，不是产品并列 render path。
5. 明确 FrameGraph 是 pass/resource/barrier/lifetime owner。
6. 明确 material/mesh/shader/asset schema 都必须版本化。
7. 明确 D3D12 是 public backend parity target，不允许只作为 proof backend 长期存在。
8. 明确插件标准：先 static-linked registry 也必须遵守 manifest/version/lifecycle。
9. 明确 `render_core` contract-only、`render_runtime` composition、`rhi_dispatch` public factory owner 三者边界。
10. 明确 `RenderFrameLifecycle` / `RenderOutputSurface` 属于地基，不留在 application 本地流程中。
11. 更新 architecture docs 中和上述结论冲突的旧描述。
12. 如果修改 architecture front-matter 或生成目标，按 archmap 流程 regenerate。
13. 将 `docs/plans/rendering-technique-seams-architecture-plan.md` 的状态收口为 superseded/absorbed，并指向本计划；不允许它继续作为 active plan 保留 renderer 层 `IRenderPath` 执行接口命名。
14. RF-11 Phase 11 或 RF-19 收尾时执行 stale plan cleanup：在移除 active 引用后，把 `docs/plans/rendering-technique-seams-architecture-plan.md` 和 `docs/plans/rendering-foundation-pre-rf11-hardening-plan.md` 移入 `docs/archive/rendering-infrastructure/`。归档后 active docs 不得继续引用 archive 路径；需要的事实必须并入当前 plan/spec。

### 接受标准

- 文档中没有把 `IRenderPath` 同时用作 app 和 renderer 两层主接口。
- 所有 active rendering plan 互相不冲突。
- `rendering-technique-seams-architecture-plan.md` 已明确标注 superseded/absorbed 或被归档；active plan 中不再保留 renderer 层 `IRenderPath` 执行入口。
- `rendering-foundation-pre-rf11-hardening-plan.md` 不再被当作 active RF-11 前置路线；RF-11/RF-19 收尾必须清理到 archive 或记录仍未满足的阻塞条件。
- 旧路径处理策略明确写入计划。
- D3D12 parity 被列为硬目标，不是 optional future note。

### 验证

```powershell
git diff --check
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
```

如果 `archmap` 未安装，用：

```powershell
python -m archmap.cli check
python -m archmap.cli generate
python -m archmap.cli check --generated
pytest tools/archmap/tests
```

### 停止条件

- 如果当前 architecture docs 和代码事实冲突，先更新事实文档，不允许直接按旧文档编码。
- 如果 `IRenderPipeline` 命名和已有符号冲突，先做命名 ADR，不允许继续制造歧义。

## 9. Batch RF-01 — Render Core Foundation

### 目标

新增 engine 层 `render_core`，建立 RenderSetup contract、RenderFrameLifecycle contract、registry descriptor、capability negotiation、diagnostics 的基础。`render_core` 不装配具体 pipeline；具体装配放到后续 `render_runtime` composition target。

### 新增/调整文件

- `engine/rendering/render_core/render_setup.h`
- `engine/rendering/render_core/render_setup.cpp`
- `engine/rendering/render_core/render_runtime_contract.h`
- `engine/rendering/render_core/render_pipeline.h`
- `engine/rendering/render_core/render_registry.h`
- `engine/rendering/render_core/render_registry.cpp`
- `engine/rendering/render_core/render_capabilities.h`
- `engine/rendering/render_core/render_diagnostics.h`
- `engine/rendering/render_core/render_frame_lifecycle.h`
- `engine/rendering/render_core/render_output_surface.h`
- `engine/rendering/render_core/render_ids.h`
- `engine/rendering/render_core/frame_context.h`
- `engine/rendering/render_core/CMakeLists.txt`
- top-level engine rendering CMake wiring
- `tools/check_include_boundaries.py`
- `docs/architecture/01-core/03a-rendering-rhi.md`
- `docs/architecture/01-core/03c-rendering-scene.md`
- `docs/architecture/05-infrastructure/12-application.md`
- tests under `tests/unit/rendering/render_core/**`

### 任务

1. 新建 stable id 类型：
   - `RenderPipelineId`
   - `RenderProviderId`
   - `RenderFeatureId`
   - `MaterialModelId`
   - `GeometryBackendId`
   - `RenderPassId`
   - `FrameResourceId`
2. 新建 `RenderSetupDesc`。
3. 新建 `RenderSetupState` 状态机。
4. 新建 `RenderSetup` validation 流程。
5. 新建 `RenderFrameLifecycle` contract，覆盖 BeginFrame、AcquireOutputs、GraphBuild、Submit、Present、Abort、Retire。
6. 新建 `RenderOutputSurface` / `RenderOutputSet` contract，覆盖 swapchain、viewport texture、offscreen capture、future XR view array，并把 swapchain extent policy 与 editor viewport texture extent policy 分开建模。
7. 新建 `RenderFrameKind` / `RenderFrameParticipant` contract，至少覆盖 `Scene`、`UiOnly`、`SceneWithUiComposite`、`OffscreenCapture`。UI-only path 不走 scene `RenderSetup`，但仍走 `RenderFrameLifecycle`。`SceneWithUiComposite` 必须显式包含 `UiLayoutPhase` / `SceneViewportPhase` / `UiDrawPhase`，不能把 ImGui layout 和 draw 合并成一个无法表达 viewport extent 依赖的 pass。
8. 新建 `RenderFrameSnapshot`、`FrameToken`、`FrameSlot`、`FrameSerial`、`FramePacingPolicy`，覆盖 main->render handoff、frames-in-flight、max frame latency、present pacing 和 render interpolation 输入。
9. 新建 `RenderRuntimeContract` interface/handle 类型，但不在 `render_core` 中依赖具体 pipeline/scene/post 模块。
10. 新建 registry：
   - pipeline registry
   - geometry backend registry
   - shading model registry
   - post pass registry
   - sky/GI/light provider registry
11. registry descriptor 从第一天起包含：
   - provider id
   - provider kind
   - source domain: built-in / static plugin / dynamic plugin
   - plugin id/version if any
   - engine ABI/schema version
   - lifecycle phase
   - required/optional feature provenance
12. 新建 capability request/result 类型。
13. 新建 diagnostic collection：
   - setup diagnostics
   - negotiation diagnostics
   - frame diagnostics
   - asset/schema diagnostics
14. 更新 `tools/check_include_boundaries.py`，新增 `render_core` 不能 include application/editor/concrete backend/concrete pipeline 的规则。
15. 更新 architecture front-matter / generated ArchMap 输出。
16. 所有失败路径返回 `Result<T>`。
17. 单元测试覆盖：
   - missing required pipeline
   - duplicate id registration
   - required feature missing
   - optional feature rejected with diagnostic
   - invalid state transition
   - setup teardown idempotency rules
   - register after runtime-created phase fails unless explicitly hot-reload capable
   - output acquire failure enters AbortFrame path
   - device-lost diagnostic is propagated
   - zero-size/minimized output enters no-present policy
   - frame token cannot be used outside active frame
   - frame slot is not reused before retirement
   - main->render snapshot is immutable after handoff
   - max frame latency/back-pressure policy blocks or drops according to explicit policy
   - UI-only frame gets a lifecycle token without scene `RenderSetup`
   - scene+UI composite frame has one swapchain owner and one shared frame token
   - editor composite frame ordering is `UiLayoutPhase -> SceneViewportPhase -> UiDrawPhase`
   - `SameFrameLayoutResolved` uses this frame's resolved viewport extent for scene render-to-texture
   - `OneFrameLatencyViewport` is accepted only for editor viewport texture, only with an explicit nonzero previous extent and pending-resize diagnostic
   - swapchain stale extent remains illegal even when editor viewport texture uses one-frame latency

### 接受标准

- `render_core` 不 include `application` 或 `editor-app`。
- `render_core` 不 include `scene_renderer`、`pipelines/*`、`postprocess`、`vulkan`、`d3d12`。
- `RenderSetup` 可以在无 scene renderer 情况下独立测试。
- `RenderFrameLifecycle` 可以在 mock RHI/output 下独立测试。
- `FrameToken` / `FrameSlot` / `FrameSerial` 取代直接 `GetFrameResourceContext()` 侧通道。
- UI-only 和 editor composite frame 的 swapchain acquire/submit/present owner 都是 `RenderFrameLifecycle`，不是 ImGui/editor path 本地顺序。
- editor composite frame 的 UI layout、scene viewport render、UI draw 三阶段顺序在 contract/test 中可见；viewport texture 的 one-frame latency 不是隐含 side-channel。
- Render thread 未来化 contract 已有 owner-thread、handoff snapshot、frame pacing/back-pressure 规则；当前单线程实现只是该 contract 的一种执行策略。
- registry descriptor 已经 plugin-aware；后续 RF-17 不需要替换 registry contract。
- required feature 缺失不能通过。
- duplicate registry id 不能通过。
- setup state transition 有测试覆盖。
- diagnostic 有结构化 reason，不只是 string。

### 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_render_core$"
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

### 停止条件

- 如果 `render_core` 需要 app/editor 类型才能编译，说明层级错了，必须停下改边界。
- 如果 capability negotiation 只能用 bool 表示成功/失败，必须补 diagnostic 结构。

## 10. Batch RF-02 — Product Entry Path Migration

### 目标

让真实 scene rendering 产品路径强制经过 `RenderSetup` / `RenderFrameLifecycle` contract，application 只做 app adapter 和 lifecycle caller。RF-02 不创建最终 `render_runtime` composition target；最终 composition target 等 RF-05 Forward pipeline 和 RF-04 RenderItemBatch 都存在后再创建。

### 文件范围

- `engine/application/render_path.h`
- `engine/application/create_render_path.h`
- `engine/application/scene_preview_render_path.h`
- `engine/application/scene_preview_render_path.cpp`
- `engine/application/application.cpp`
- `engine/application/game_loop.cpp`
- `editor-app/app/editor_render_path.*`
- `editor-app/app/project_launcher_render_path.*`
- `editor-app/app/editor_product_ui_backend.*`
- `editor-app/app/editor_imgui_frame_scope.*`
- `runtime-app/**`（如存在相关 path）
- `labs/ui_lab/ui_lab_render_path.cpp`
- `labs/**`（用于迁移 smoke/demo）
- tests under `tests/unit/application/**`
- tests under `tests/unit/rendering/render_core/**`

### 任务

1. 新建 `AppSceneRenderPathAdapter`，实现 `duct::app::IRenderPath`，内部持有 `render_core::RenderRuntimeContract` / `RenderFrameLifecycle` handle；不得在 RF-02 依赖未来的 `pipelines/*`、`shader_system`、`render_assets` 模块。
2. `ScenePreviewRenderPath` 不再直接拥有具体 shader/pipeline/material/sky 细节，只负责：
   - output target selection
   - camera/view submission
   - project scene binding
   - app lifecycle bridge
   - RF-02 到 RF-05 过渡期仍需要保留的 legacy scene shader/pipeline/sky 执行细节，必须移动到 engine 层 `scene_renderer` transitional preview composition（名称实施时定），并标明 migration-only。
   - 该 transitional owner 不得 include `application` / `editor-app`，不得成为 public final contract；RF-05 必须用 `ForwardRenderPipeline` 删除/替换它。
3. `CreateRenderPath` 当前定义在 `engine/application/application.cpp`；如果本 batch 抽出 `.cpp` 文件，必须同步 `engine/application/CMakeLists.txt`。
4. `CreateRenderPath` 中 `"scene"` 路径通过 `RenderSetupDesc` 创建 lifecycle/runtime contract。
5. application game loop 不再直接拼接 RHI frame 顺序；scene rendering 通过 `RenderFrameLifecycle` 处理 begin/acquire/submit/present/abort/retire。
6. 迁移 app/editor 直接调用 `RHIDevice::GetFrameResourceContext()` 的路径，改为通过 `FrameToken` / `FrameSlot` / per-output frame token 获取当前帧资源信息。当前必须覆盖：
   - `editor-app/app/editor_render_path.cpp`
   - `editor-app/app/project_launcher_render_path.cpp`
   - `editor-app/app/editor_product_ui_backend.cpp`
   - `labs/ui_lab/ui_lab_render_path.cpp`（lab 可保持实验入口，但不能作为 product side-channel 范本）
7. `"clear"` / `"triangle"` / `"textured_quad"` 从产品 render path 表中剥离：
   - backend smoke test 保留在 tests/labs
   - app product mode 不再把它们作为用户可选主路径
8. `ApplicationDesc::renderPathFactory` 保持 external injection contract，但 injection 结果必须也能选择使用 `RenderSetup`。
9. editor viewport 通过同一 lifecycle/output contract 输出到 viewport texture；outer swapchain frame 仍由 `RenderFrameLifecycle` acquire/submit/present，ImGui 只作为 final composition pass。
   - `editor_render_path.cpp` 的迁移必须把当前 “ImGui panel content size drives `ScenePreviewRenderPath::SetViewportRenderSize()`” 的隐式顺序改成 explicit `UiLayoutPhase -> SceneViewportPhase -> UiDrawPhase`，或在迁移期显式声明 `OneFrameLatencyViewport` policy。
   - 如果选择 `SameFrameLayoutResolved`，本帧 layout 解析出的 viewport extent 必须在本帧 scene render-to-texture 前进入 `RenderOutputSet`。
   - 如果选择 `OneFrameLatencyViewport`，上一帧 extent 必须非零且仍有有效 viewport texture resource；本帧 layout extent 只能作为下一帧 request，并产生 pending-resize diagnostic。该 policy 不得用于 swapchain extent。
10. project launcher / editor product UI backend / UI lab 的 ImGui frame 必须接入 lifecycle token；`ImGuiBackend::BeginFrame()` 不再代表 RHI frame ownership。
11. 取消任何 “scene path 缺资源后 fallback 到 clear/triangle” 行为。
12. 增加 entry-path tests：
   - scene mode creates RenderSetup
   - missing required `/engine` resource returns Err
   - viewport output resize recreates frame targets
   - invalid render pipeline id fails visibly
   - zero-size/minimized output pauses present without invalid frame submission
   - device-lost and swapchain-out-of-date propagate visible diagnostics
   - direct `GetFrameResourceContext()` app/editor side-channel is gone or explicitly wrapped by lifecycle token
   - editor scene+ImGui composite frame has exactly one swapchain frame owner
   - editor composite frame executes layout-before-scene-before-draw ordering, or explicitly records `OneFrameLatencyViewport`
   - viewport texture one-frame latency never masks swapchain stale extent / out-of-date diagnostics
   - project launcher UI-only frame has lifecycle token and no direct frame-resource side channel

### 接受标准

- 产品 scene path 有唯一真实入口。
- app layer 没有 shader/material/pipeline 领域决策。
- editor viewport 和 runtime scene 使用同一个 RenderSetup/RenderFrameLifecycle contract。
- editor / launcher / product UI path 没有第二套 ImGui-owned swapchain frame sequence。
- editor viewport texture extent policy 是显式 contract；`SetViewportRenderSize()` / `SetExternalCameraView()` 不能继续作为无法追踪的 app/editor side-channel。
- RF-02 过渡期 shader/pipeline/sky 细节的 owner 是 engine 层 transitional composition，且 RF-05 有删除/替换责任。
- demo render paths 不再影响产品渲染架构。
- RF-02 没有引入依赖未来模块的空 `render_runtime` target。

### 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_application_render_path$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_scene_preview_lifecycle$"
python tools/check_include_boundaries.py
git diff --check
```

### 停止条件

- 如果 `ScenePreviewRenderPath` 仍是具体 shader/pipeline owner，不能进入下一批。
- 如果 `project_launcher_render_path.cpp`、`editor_product_ui_backend.cpp` 或 `editor_render_path.cpp` 仍直接调用 `RHIDevice::GetFrameResourceContext()` 作为 product frame path，不能进入下一批。
- 如果 ImGui path 仍独立拥有 swapchain acquire/submit/present/retire，必须先回到 `RenderFrameLifecycle` contract。
- 如果缺资源会自动 clear screen 并继续，必须先改成可见失败。

## 11. Batch RF-03 — FrameContext and FrameGraph Contract

### 目标

消除 public raw frame state，建立 frame resource 访问契约，为后续 FrameGraph 工业化铺路。

### 文件范围

- `engine/rendering/frame_graph/**`
- `engine/rendering/render_core/frame_context.h`
- `engine/rendering/render_core/frame_context.cpp`
- `engine/rendering/rhi/**`
- `engine/rendering/scene_renderer/**`
- `engine/rendering/postprocess/**`
- tests under `tests/unit/rendering/frame_graph/**`

### 任务

1. 定义 `FrameResourceId`、`FrameTextureDesc`、`FrameBufferDesc`、`AccessIntent`。
2. FrameContext 只允许通过 accessor 获取 resource view。
3. FrameGraph builder 要求每个 pass 声明：
   - read textures/buffers
   - write textures/buffers
   - sampled/storage/attachment/copy usage
   - queue preference
4. pass callback 不允许捕获裸 RHI resource 并跨 pass 使用。
5. imported resources 必须显式标记 ownership：
   - swapchain image
   - viewport output texture
   - persistent history texture
   - external readback buffer
6. 编译期/运行期 validation：
   - undeclared read
   - undeclared write
   - write-after-write conflict
   - missing imported resource
   - invalid output extent
7. debug dump：
   - pass list
   - resource lifetime
   - dependencies
   - barriers placeholder
   - culled passes

### 接受标准

- frame pass 不能直接访问未声明资源。
- FrameContext 不暴露可任意写的 raw public state。
- FrameGraph compile output 可 dump 并用于测试断言。
- 当前 forward/PBR/tonemap 路径能通过新访问契约。

### 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_frame_graph$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_frame_context$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_postprocess$"
git diff --check
```

### 停止条件

- 如果某 pass 必须绕过 FrameGraph 才能跑，必须先补 FrameGraph contract。
- 如果 resource id 和 RHI handle 生命周期混在一起，必须先拆清。

## 12. Batch RF-04 — Scene Extraction and RenderItemBatch

### 目标

把 scene renderer 从“生成 draw command”升级为“生成 backend-neutral render item batch + visibility data”。

### 文件范围

- `engine/rendering/scene_renderer/scene_renderer.h`
- `engine/rendering/scene_renderer/scene_renderer.cpp`
- `engine/rendering/scene_renderer/render_item.h`
- `engine/rendering/scene_renderer/render_item_batch.h`
- `engine/rendering/scene_renderer/visibility/**`
- `engine/rendering/pipelines/forward/**`
- tests under `tests/unit/rendering/scene_renderer/**`
- integration tests under `tests/integration/rendering/**`

### 任务

1. 新建 `RenderItem`。
2. 新建 `RenderItemBatch`。
3. 新建 `VisibilitySet`。
4. `SceneRenderer::Extract()` 输出 render items，而不是直接 public draw commands。
5. `DrawCommand` 降级为 `TraditionalGeometryBackend` 内部结构。
6. 增加 render queue / sort key 基础：
   - opaque
   - alpha test
   - transparent
   - sky
   - debug
7. 增加 per-object motion data placeholder，为 TAA/motion blur 做地基。
8. 增加 instance range placeholder，为 GPU-driven 做地基。
9. visibility 初期 CPU frustum，但 contract 允许 GPU visibility 替换。
10. 接入 non-static contributor seam：
    - `SkinningProvider` / `DeformerProvider` 输出 skinned render item data 和 motion data。
    - `ParticleRenderSource` 输出 transparent render item 或 provider-declared frame resources。
    - `TerrainPatchProvider` 输出 terrain patch render items、LOD 和 material layer indirection。
    - `ProceduralRenderSource` 输出 generated buffer/indirect args ownership。
11. Metrics 拆分：
   - extracted item count
   - visible item count
   - submitted draw/dispatch count
   - culled count
   - material/geometry cache misses
12. 盘点并标记当前 `scene_renderer` 内的迁移源：
   - `GpuMeshCache`
   - `GpuTextureCache`
   - `GpuMaterialCache`
   - `GpuEnvironmentCache`
   - `RenderEnvironmentSystem` / `RenderEnvironmentData`
   RF-04 不能继续扩大这些 owner；它们的最终迁移由 RF-10/RF-14 收口。

### 接受标准

- scene renderer 不再把 RHI command data 作为主 public API。
- forward pipeline 通过 geometry backend 消费 render item。
- CPU visibility 和未来 GPU visibility 使用同一 `VisibilitySet` contract。
- motion/instance fields 有明确默认和 invalid-state 规则。
- skinned/particle/terrain/procedural path 有 seam 或明确 non-goal，不会要求后续推翻 `RenderItemBatch`。
- RF-05 可以在不读取旧 public `DrawCommand` 的情况下实现 forward pipeline。
- `scene_renderer` 不新增 GPU residency/cache owner；现有 cache/system 被明确标为 RF-10/RF-14 迁移源。

### 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_scene_renderer$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_render_item$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_visibility$"
git diff --check
```

### 停止条件

- 如果 material 或 mesh cache 仍需要直接写入 DrawCommand public 字段，说明 resource handle contract 未闭合。
- 如果 RF-04 结束时 `SceneRenderer::GetDrawCommands()` 仍是产品路径 public API，不能进入 RF-05。
- 如果 RF-04 为了实现 `RenderItemBatch` 又新增 scene_renderer-owned GPU residency cache，必须回到 ownership 设计。

## 13. Batch RF-05 — Forward Pipeline Rebuild

### 目标

用新 `IRenderPipeline` contract 重建当前可运行主线：PBR forward scene、sky/IBL、tonemap、viewport/swapchain output。该 batch 的前置条件是 RF-04 已完成 `RenderItemBatch` contract；不得基于旧 public `DrawCommand` 搭建新 pipeline。

### 文件范围

- `engine/rendering/pipelines/forward/**`
- `engine/rendering/render_runtime/**`
- `engine/rendering/render_runtime/CMakeLists.txt`
- `engine/rendering/CMakeLists.txt`
- `engine/rendering/scene_renderer/**`
- `engine/rendering/postprocess/**`
- `engine/application/scene_preview_render_path.*`
- `shaders/**`
- unit tests under `tests/unit/rendering/forward/**`
- integration/golden tests under `tests/integration/rendering/**`
- golden artifacts under `tests/data/rendering/golden/**`

### 任务

1. 新建 `render_runtime` composition target，依赖已经存在的 `render_core`、RF-04 `scene_renderer`/`RenderItemBatch`、`postprocess`、`frame_graph`、`gpu_upload`、`rhi_dispatch` 和本批新增 `pipelines/forward`。不得依赖尚未落地的 RF-06 material graph、RF-08 shader library 或 RF-12 cook-pack 模块；这些依赖只能在对应 batch 追加。
2. 新建 `ForwardRenderPipeline`。
3. 新建 `ForwardRenderPipelineInstance`。
4. 把当前 scene renderer PBR path 接入 pipeline instance，而不是由 app path 直接驱动。
5. pipeline 只能消费 RF-04 的 `RenderItemBatch` / `VisibilitySet` / geometry backend output；禁止依赖旧 public `DrawCommand`。
6. 定义 forward frame resources：
   - HDR color
   - depth
   - optional normal/velocity pre-target placeholders
   - sky/IBL resources
   - LDR output
7. 定义 pipeline slots：
   - scene extraction
   - visibility
   - shadow prepass placeholder
   - depth prepass optional
   - opaque forward
   - sky
   - transparent placeholder
   - post chain
   - debug overlay placeholder
8. 将 tonemap 作为 post chain pass 接入。
9. Sky/IBL 通过 `SkyProvider` / `EnvironmentProvider` 接入。
10. 支持 `RenderOutputSet` 中的 swapchain output 和 viewport texture output。
11. 当前 shader path、manual bind group layout、fixed `StaticMeshVertex` stride 只能作为 marked migration bridge；它们不得写入 `ForwardRenderPipeline` public contract，并且 RF-08 前必须删除。
12. 删除/迁移旧 app-owned forward implementation，并删除/替换 RF-02 的 engine-layer legacy forward transitional bridge；forward 主线只能由 `ForwardRenderPipeline` 拥有。
13. 增加 golden：
    - real-content scene gate，当前 repo 对应 `duct_test_gpu_real_model_e2e`，后续新增 target 应命名为 `duct_test_forward_real_model_golden`。
    - no sky explicit failure or explicit disabled sky。
    - viewport output resize。
    - backend smoke if GPU preset available。

### 接受标准

- 当前主线渲染由 `ForwardRenderPipeline` 负责。
- `render_runtime` target 在本批建立，且只链接本批已经存在的 concrete modules；未来模块依赖不得提前写空 target。
- app path 只传 camera/output/project，不传 shader/material internals。
- forward pipeline 的 frame resources 在 FrameGraph 中可见。
- sky/IBL 缺失行为由 policy 决定，不能 silent fallback。
- pipeline public contract 不包含 shader file path、manual layout、fixed legacy vertex stride。
- RF-02 transitional preview composition 已被 `ForwardRenderPipeline` 替换，不再作为第二套 forward owner 留在 engine 中。

### 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_forward_pipeline$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_scene_renderer$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_postprocess$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_gpu_real_model_e2e$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_forward_real_model_golden$"
git diff --check
```

### 停止条件

- 如果 forward pipeline 无法独立于 application 编译，边界错误。
- 如果 forward pipeline 需要读取旧 public `DrawCommand`，必须回到 RF-04。
- 如果 real-content test 因样本资产未准备而 skip，不能把 GPU/golden gate 判为通过。

## 14. Batch RF-06 — Material System Finalization

### 目标

建立长期材质系统：版本化 material asset、material model registry、参数 schema、texture set schema、显式迁移工具。

### 文件范围

- `engine/resource/resource_types/material_resource.h`
- `engine/resource/resource_types/material_resource.cpp`
- `engine/rendering/render_assets/material/**`
- `engine/rendering/shader_system/**`
- `engine/rendering/pipelines/forward/**`
- `engine/rendering/scene_renderer/gpu_material_cache.*`
- `engine/rendering/scene_renderer/gpu_texture_cache.*`
- `docs/architecture/04-editor/20-material-editor.md`
- `tools/**` importer/cooker/migration
- tests under `tests/unit/resource/**` and `tests/unit/rendering/material/**`
- integration tests under `tests/integration/rendering/**`

### 任务

1. 定义 `MaterialSchemaVersion`。
2. 定义 `MaterialModelId`。
3. 定义 `MaterialParameterBlockSchema`。
4. 定义 `TextureSetSchema`。
5. 内置 `StandardPBR` schema：
   - baseColor
   - metallic
   - roughness
   - normal
   - occlusion
   - emissive
   - alpha mode
   - two-sided
   - surface flags
6. 内置 `Unlit` schema。
7. 内置 `PostProcess` schema。
8. 旧固定 PBR struct 迁移为 v1 -> vFinal migration。
9. 迁移只在 importer/cook/tool 中执行。
10. runtime load 遇到旧 schema：
    - uncooked dev mode 可提示运行 migration
    - cooked runtime 必须失败
11. material instance 支持 override parameter block，但必须保留 schema id。
12. shader variant 必须包含 material model id 和 parameter schema hash。
13. 定义 MaterialGraph source seam：
    - `MaterialGraphAsset` schema version
    - node ABI version
    - graph hash
    - exposed parameter metadata
    - generated shader provenance
    - graph -> material/shader cook mapping
14. material graph migration 只在 editor/tool/cook 中执行；runtime 不读取 source graph。
15. material validation：
    - missing required texture
    - unsupported material model
    - parameter type mismatch
    - texture color space mismatch
    - render queue mismatch
16. 从现有 `scene_renderer::GpuMaterialCache` / `GpuTextureCache` 迁出 material/texture schema、fallback policy、color-space policy；RF-06 后这些 policy 的 owner 是 `render_assets/material` 与 texture schema，GPU residency 容器迁移由 RF-10 完成。

### 接受标准

- material resource 有 schema version。
- material graph source 有 schema/node ABI version，且能 cook 成 runtime `MaterialAsset`。
- forward pipeline 只接受声明支持的 material model。
- 旧 material 不在 runtime 静默读取。
- real-content material 通过 migration/cook 后在 `duct_test_gpu_real_model_e2e` 或新增 golden target 中正常渲染。
- 缺失 texture/material 的错误可诊断。
- `GpuMaterialCache` / `GpuTextureCache` 不再定义 material schema 或 fallback 语义；它们最多是 RF-10 前的迁移源。

### 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_material$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_resource$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_shader$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_gpu_real_model_e2e$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_material_golden$"
git diff --check
```

### 停止条件

- 如果为了保持旧 asset 运行而在 runtime 写 legacy branch，必须停止，改为 migration/cook。
- 如果 material schema 无法参与 shader variant key，不能进入 shader cache batch。
- 如果 graph material 需要 runtime 读取 editor graph 才能渲染，必须先补 cook seam。
- 如果 material/texture 语义仍只能从 `scene_renderer` GPU cache 里读出来，必须先迁到 `render_assets` schema。

## 15. Batch RF-07 — Mesh and Geometry Resource Finalization

### 目标

建立长期 mesh/geometry schema，支持传统 indexed draw、LOD、meshlet/cluster、GPU-driven 和未来 virtualized geometry。

### 文件范围

- `engine/resource/resource_types/mesh_resource.h`
- `engine/resource/resource_types/mesh_resource.cpp`
- `engine/rendering/render_assets/geometry/**`
- `engine/rendering/gpu_upload/mesh_upload.*`
- `engine/rendering/scene_renderer/gpu_mesh_cache.*`
- `engine/rendering/scene_renderer/**`
- `engine/rendering/pipelines/forward/**`
- tools importer/cooker/migration
- tests under `tests/unit/resource/**` and `tests/unit/rendering/geometry/**`
- integration tests under `tests/integration/rendering/**`

### 任务

1. 定义 `MeshSchemaVersion`。
2. 定义 `MeshVertexStreamDesc`。
3. 定义 `MeshIndexDesc`。
4. 定义 `MeshSubmeshDesc`。
5. 定义 `MeshLodGroup`。
6. 定义 `MeshClusterData` / `MeshletData` optional block。
7. 定义 `GeometryCookProfile`：
   - static mesh
   - skinned mesh
   - high-poly source
   - gpu-driven optimized
8. 定义 skinned mesh 数据：
   - skeleton asset id
   - joint index/weight vertex streams
   - inverse bind / bind pose reference
   - morph target streams
   - deformer stream metadata
   - previous/current pose ownership for motion vectors
9. 旧 `StaticPbr` 格式迁移为 canonical vertex stream schema。
10. uploader 支持：
   - vertex stream 多 buffer
   - index buffer
   - meshlet buffer
   - skinning/joint streams
   - morph/deformer streams
   - bounds buffer
   - material slot metadata
11. geometry backend：
    - `TraditionalIndexedGeometryBackend`
    - 输出 direct indexed draw commands
12. 为后续 GPU-driven 预留：
    - indirect args layout
    - instance data layout
    - culling input layout
13. validation：
    - vertex/index range
    - submesh material slot
    - bounds validity
    - LOD order
    - meshlet data consistency
    - skeleton id / joint range / weight normalization
    - bind pose and morph stream consistency
14. 从现有 `scene_renderer::GpuMeshCache` 迁出 geometry buffer schema、mesh residency key、resident-byte metrics 的 owner；RF-07 定义 CPU/cooked geometry schema，RF-10 接管 GPU residency container 和 retirement。

### 接受标准

- mesh resource 有 schema version。
- render item 只引用 geometry handle，不依赖旧 mesh struct layout。
- uploader 不假设单 vertex buffer。
- skinned mesh 不再是 placeholder；skeleton/joint/weight/bind-pose/morph 数据有 schema 和 cook validation。
- forward pipeline 通过 geometry backend 消费 mesh。
- 旧 mesh 只能通过 migration/cook 升级。
- `GpuMeshCache` 不再决定 mesh schema；scene renderer 只输出 geometry/render-item 引用。

### 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_mesh$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_geometry$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_gpu_upload$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_gpu_real_model_e2e$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_geometry_golden$"
git diff --check
```

### 停止条件

- 如果 meshlet/LOD 被塞进 material 或 pipeline 私有结构，必须停止并回到 render_assets/geometry。
- 如果 mesh GPU residency key / resident bytes / retirement 语义仍由 `scene_renderer::GpuMeshCache` 定义，必须回到 RF-07/RF-10 ownership split。

## 16. Batch RF-08 — Shader Library and Pipeline Cache

### 目标

建立 shader package、reflection、variant、pipeline layout、PSO cache 的最终地基。

### 文件范围

- `engine/rendering/shader_system/**`
- `shaders/**`
- `shaders/CMakeLists.txt`
- `tools/validate_shaders.py`
- `engine/application/CMakeLists.txt`
- `tools/shader*`
- `engine/rendering/rhi/**`
- `engine/rendering/vulkan/**`
- `engine/rendering/d3d12/**`
- `engine/rendering/pipelines/**`
- tests under `tests/unit/rendering/shader_system/**`

### 任务

1. 定义 `ShaderLibrary`。
2. 定义 `ShaderPackage` cook output。
3. 定义 `ShaderId`、`ShaderEntryPointId`。
4. 定义 versioned `ShaderVariantKey`。
5. 定义 backend bytecode artifact：
   - SPIR-V
   - DXIL
6. 统一 reflection schema：
   - bind groups
   - bindings
   - resource types
   - push/root constants
   - vertex input
   - render target outputs
   - specialization constants
   - ray tracing shader stages
   - shader binding table metadata
7. pipeline layout 由 reflection 构建，不允许手写散落 layout。
8. 定义 ray tracing shader package seam：
   - raygen / miss / closest-hit / any-hit / intersection / callable stages
   - RT PSO layout
   - shader binding table layout
   - DXR/Vulkan RT backend bytecode mapping
9. pipeline cache key 包含：
   - shader variant key
   - render target formats
   - depth/stencil
   - blend/raster state
   - topology
   - vertex layout
   - backend
10. pipeline cache invalidation：
   - shader source hash
   - compiler version
   - engine shader ABI version
   - backend driver cache compatibility
11. 编译工具输出 debug source mapping。
12. 迁移当前 shader root：
    - 当前真实根是 top-level `shaders/`
    - `shaders/CMakeLists.txt`、`tools/validate_shaders.py`、`engine/application/CMakeLists.txt` 的 `DUCT_SHADER_DIR` 必须同步迁移到 ShaderLibrary/ShaderPackage
    - 不得把新 shader package 放到未接入 CMake/runtime validation 的平行目录后，留下旧验证/runtime 仍扫 `shaders/`
13. Vulkan/D3D12 共享高层 shader contract，各自只处理 backend bytecode。
14. shader missing / reflection mismatch 必须失败。

### 接受标准

- pipeline creation 不再依赖散落 shader path string。
- Vulkan 和 D3D12 使用同一 shader variant key 语义。
- reflection mismatch 有测试。
- shader package 可 dump 和 validate。
- forward pipeline 使用 shader library。
- top-level `shaders/`、shader CMake、shader validation tool、application shader dir 不再和 ShaderLibrary 分裂。
- ray tracing shader stages/SBT/RT PSO 有 schema，即使 backend unsupported 也能 setup-time failure。

### 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_shader$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_pipeline_cache$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_rhi$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_d3d12_forward_shader_contract::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_shader$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_forward_pipeline$"
git diff --check
```

### 停止条件

- 如果 shader reflection 只覆盖 Vulkan，不能进入 D3D12 parity。
- 如果 variant key 不是稳定 ABI，不能开始 plugin shader package。

## 17. Batch RF-09 — FrameGraph v1/v2 Industrialization

### 目标

把 FrameGraph 从 v0 pass plan 升级为工业 frame execution owner。

### 文件范围

- `engine/rendering/frame_graph/**`
- `engine/rendering/rhi/**`
- `engine/rendering/gpu_upload/**`
- `engine/rendering/pipelines/**`
- tests under `tests/unit/rendering/frame_graph/**`

### 任务

1. Resource lifetime analysis。
2. Barrier synthesis：
   - color attachment
   - depth attachment
   - sampled texture
   - storage texture/buffer
   - transfer src/dst
   - present
   - acceleration-structure build/update/read
3. Backend-neutral resource state model。
4. Vulkan/D3D12 state mapping。
5. Transient resource allocator contract。
6. Resource aliasing plan。
7. Pass culling。
8. Imported resource lifetime validation。
9. History resource contract。
10. Ray tracing resource state model：
    - BLAS/TLAS build/update pass declarations
    - scratch buffer lifetime
    - AS read in ray tracing/compute/graphics passes
    - compaction/readback metadata
11. Async compute/copy queue scheduling model：
    - v1 可以只 validate single queue
    - v2 开启 queue split
12. Graph debug dump：
    - DOT/JSON
    - pass timing hooks
    - resource lifetime table
12. Tests：
    - simple DAG
    - diamond dependency
    - read-after-write
    - write-after-read
    - alias compatible
    - alias incompatible
    - imported swapchain
    - culled pass

### 接受标准

- pipeline 不手写跨 pass barrier。
- resource state bug 能被 FrameGraph validation 抓到。
- transient resource 生命周期可观测。
- Vulkan 和 D3D12 都通过同一 graph contract。
- acceleration-structure resources 不通过 private backend side-channel 处理。

### 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_frame_graph$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_rhi$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_frame_graph$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_forward_pipeline$"
git diff --check
```

### 停止条件

- 如果某 backend 需要上层传私有 barrier，RHI/FrameGraph contract 不完整。

## 18. Batch RF-10 — GPU Memory, Descriptor, Upload, Residency

### 目标

建立工业级 GPU resource lifecycle：allocator、descriptor、upload、readback、retirement、residency。

RF 最终完成态不允许保留旧式 raw allocation 或手写 heap/suballocation manager 作为 production allocator。Vulkan 的 production allocator 必须是 VMA-backed backend-private wrapper；D3D12 的 production allocator 必须是 D3D12MA-backed backend-private wrapper，除非有明确 license/build/platform blocker 并由维护者批准同级成熟替代方案。VMA/D3D12MA 不进入 public RHI 或上层 renderer contract。

### 文件范围

- `engine/rendering/rhi/**`
- `engine/rendering/vulkan/**`
- `engine/rendering/d3d12/**`
- `engine/rendering/gpu_upload/**`
- `engine/rendering/render_assets/**`
- `engine/rendering/scene_renderer/gpu_mesh_cache.*`
- `engine/rendering/scene_renderer/gpu_texture_cache.*`
- `engine/rendering/scene_renderer/gpu_material_cache.*`
- `engine/rendering/scene_renderer/gpu_environment_cache.*`
- tests under `tests/unit/rendering/gpu_resource/**`

### 任务

1. 设计 backend-neutral memory allocation contract。
2. Vulkan 使用 VMA-backed backend-private allocator wrapper。
3. D3D12 使用 D3D12MA-backed backend-private allocator wrapper。
4. Descriptor model 分层：
   - persistent bind groups
   - frame transient descriptors
   - bindless descriptor heap/table
   - sampler cache
5. Descriptor lifetime 绑定 fence retirement。
6. Upload staging ring：
   - aligned row pitch
   - buffer upload
   - texture upload
   - mip upload
   - array/cube upload
   - readback
7. Async upload queue contract：
   - dedicated copy queue if supported
   - fallback to graphics queue must be explicit diagnostic
8. Resource residency：
   - budget query
   - eviction policy contract
   - streaming priority
   - streamable mip range
   - per-texture residency state
9. Texture format/residency seam：
   - BCn/平台压缩格式族
   - block-compressed layout
   - sparse/tiled resource capability
   - virtual texture page table placeholder
10. Ray tracing resource seam：
   - acceleration structure memory domain
   - scratch buffer allocation/retirement
   - BLAS/TLAS residency
   - compaction/readback metadata
11. Debug labels and leak detection。
12. GPU crash/validation diagnostics hooks。
13. 迁移现有 scene renderer GPU residency cache：
    - `GpuMeshCache` -> final geometry/mesh residency cache under GPU residency/upload owner
    - `GpuTextureCache` -> final texture residency cache under GPU residency/upload owner
    - `GpuMaterialCache` -> descriptor/material instance residency owner that consumes RF-06 material schema
    - `GpuEnvironmentCache` -> environment/sky residency owner consumed by RF-14 provider
14. 定义 GPU residency cache 的统一 contract：
    - stable resource key domain（runtime handle 只可作为 live lookup key，不可持久化）
    - descriptor ownership
    - fence retirement
    - destroy order
    - device-lost invalidation
    - metrics snapshot
    - budget/eviction diagnostic
    - deterministic OOM / budget-pressure behavior to be proven by RF-19 if RF-10 cannot run a real pressure gate locally
15. 从 `duct_scene_renderer` CMake target 移除 migrated GPU cache sources；scene_renderer 只保留 extraction/render item/visibility/scene data，不保留 GPU residency container。

### 接受标准

- texture upload 不再依赖 backend-specific row pitch shortcut。
- descriptors 有明确 owner 和 retirement。
- readback 和 upload 都通过统一 bridge。
- memory leak/late destroy 可测试。
- backend feature downgrade 可诊断。
- texture compression、streaming mip、virtual texture/tiled resource 至少有 RHI/cook seam 或明确 unsupported diagnostic。
- acceleration-structure memory/scratch/residency 至少有 RHI seam 或明确 unsupported diagnostic。
- `GpuMeshCache` / `GpuTextureCache` / `GpuMaterialCache` / `GpuEnvironmentCache` 已迁出 `scene_renderer`，或被同批删除替换；`duct_scene_renderer` 不再是 GPU residency owner。
- residency metrics 通过 GPU residency contract 暴露，不通过 scene_renderer private cache 泄漏。
- Vulkan production allocation path 已经接入 VMA；raw `vkAllocateMemory` / `vkFreeMemory` allocation policy 不再是 RF-complete production path。
- D3D12 production allocation path 已经接入 D3D12MA 或维护者明确批准的同级成熟 allocator；手写 D3D12 heap/suballocation allocator 不再是 RF-complete production path。
- VMA/D3D12MA handle、header 和 backend allocation object 不泄漏到 public RHI、FrameGraph、render assets、scene renderer、application/editor/runtime-facing contract。

### 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_gpu_upload$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_descriptor$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_gpu_memory$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_rhi$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_gpu_upload$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_texture_upload$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_d3d12_clear$"
git diff --check
```

### 停止条件

- 如果 D3D12 upload/readback 无法表达，说明 RHI contract 仍偏 Vulkan。
- 如果 RF-10 结束时 `scene_renderer` 仍拥有 GPU residency cache、descriptor lifetime 或 fence retirement，不能进入后续 lighting/GPU-driven batch。
- 如果 Vulkan 不能接入 VMA，必须停止并记录具体 dependency/license/build/platform blocker；不能用手写 allocator 替代。
- 如果 D3D12 不能接入 D3D12MA，必须停止并记录具体 dependency/license/build/platform blocker；不能用手写 heap/suballocation manager 替代。

## 19. Batch RF-11 — D3D12 Resource/Draw Parity

### 目标

把 D3D12 从 proof backend 升级为真实 scene rendering backend。

### 文件范围

- `engine/rendering/d3d12/**`
- `engine/rendering/rhi/**`
- `engine/rendering/shader_system/**`
- `engine/rendering/frame_graph/**`
- `engine/rendering/pipelines/forward/**`
- unit tests under existing `tests/unit/rendering/**`; if RF-11 creates `tests/unit/rendering_d3d12/**`, it must migrate/register D3D12 unit coverage in one move so D3D12 tests are not split across two directories.
- integration tests under `tests/integration/rendering/**`

### 任务

1. Test namespace cleanup：
   - rename current CPU `duct_test_d3d12_forward_pipeline` shader-package contract target to
     `duct_test_d3d12_forward_shader_contract`
   - reserve `duct_test_d3d12_forward_pipeline` for the RF-11 GPU forward parity target
   - keep all D3D12 coverage discoverable through the `d3d12` label
2. D3D12 feature profile upgrade from clear-present-only to real resource/draw capabilities after
   the implementation is present and tested.
3. D3D12 resource creation parity through the RF-10 D3D12MA-backed allocator boundary：
   - buffers
   - 2D textures
   - depth textures
   - cube textures
   - mip textures
   - public backing/placed resource APIs
4. D3D12 command list parity：
   - Begin/End
   - render pass equivalent
   - SetPipeline
   - SetViewport/Scissor
   - SetVertexBuffer/IndexBuffer
   - SetBindGroup
   - PushConstants/root constants
   - Draw/DrawIndexed
   - CopyBuffer/CopyTexture
   - Readback
5. Descriptor heap/table implementation with fence-safe descriptor retirement and reflected
   `SetBindGroup(groupIndex)` -> D3D12 root-parameter mapping.
6. Pipeline state object creation from shared shader reflection。
7. DXIL shader package integration for scene forward, skybox, and tonemap; tonemap shader inputs
   must become backend-neutral and must not rely on `ShaderModuleDesc` SPIR-V defaults.
8. FrameGraph state mapping to D3D12 texture, buffer, and acceleration-structure resource barriers。
9. Swapchain/output parity。
10. RF-11b backend-neutral transparency debt backfill, Vulkan/default first：
   - `ForwardRenderPipeline` transparent placeholder becomes a real backend-neutral transparent pass
   - opaque / alpha-test / transparent queue separation
   - alpha-test keeps depth write; transparent reads depth and disables depth write by default
   - transparent sort key includes depth policy and deterministic stable tie-breaker
   - blend/depth state is expressed through backend-neutral RHI state and exercised on Vulkan and D3D12
   - this work must land independently before D3D12 Forward integration, so D3D12 is aligning to an already-green Forward contract
   - WBOIT/depth peeling may remain a future technique seam, but sorted alpha blend path must be real
11. D3D12 ray tracing seam：
   - DXR capability query
   - acceleration-structure resource type
   - BLAS/TLAS build/update API shape
   - acceleration-structure build/read/scratch barrier contract
   - SBT/RT PSO descriptor shape
   - if not implemented in this batch, setup-time unsupported diagnostic and tests
12. Validation：
   - unsupported feature fails at setup
   - supported path renders same golden scene
13. Golden tests:
   - clear
   - textured quad
   - transparent overlap/sort/blend path via `duct_test_forward_transparency`
   - real-content forward through planned `duct_test_d3d12_forward_pipeline`
   - viewport output if applicable
   - deterministic artifacts and per-backend thresholds; smoke-only rendering is not RF-11 parity
14. 新增明确 test targets：
    - `duct_test_forward_transparency`
    - `duct_test_d3d12_resource_draw`
    - `duct_test_d3d12_forward_pipeline`
    - `duct_test_d3d12_real_model_e2e`
    - `duct_test_d3d12_frame_graph_barriers`
    - `duct_test_d3d12_ray_tracing_unsupported_or_smoke`

### 接受标准

- D3D12 能跑同一 `ForwardRenderPipeline`。
- D3D12 不要求 application/scene_renderer 特判。
- D3D12 missing feature gate 是 setup-time error。
- RF-11 closes the existing Forward transparency gap; RF-19 must not rely on archived RF-05 text for transparent rendering proof.
- Transparency backfill is not a D3D12-specific implementation shortcut: Vulkan/default path must pass before D3D12 Forward parity consumes it.
- D3D12 feature profile 已从 clear-present-only 升级为真实资源/绘制能力报告，缺少必需能力时 setup-time failure。
- D3D12 production resource allocation 通过 RF-10 D3D12MA-backed allocator boundary；公开 backing/placed resource API 不能继续 broad unsupported。
- Scene forward、skybox、tonemap 都使用 backend-correct shader package；D3D12 路径不能依赖 SPIR-V 默认格式。
- FrameGraph D3D12 barrier execution 覆盖 texture、buffer、AS declaration contract；AS declaration 不能静默降级成 `Common`。
- Vulkan/D3D12 golden 差异在已提交的 per-backend 阈值内。
- `duct_test_d3d12_forward_pipeline` 是 GPU forward parity target；旧 CPU shader-package contract 已改名为 `duct_test_d3d12_forward_shader_contract`。
- 验收必须命中新增 D3D12 forward/resource/golden target；只跑现有 clear-present 不算通过。
- 手动截图或 smoke-only forward path 不算 RF-11 parity。
- DXR/RT capability 不能缺字段；unsupported path 必须是 setup-time diagnostic，而不是未来再改 RHI public contract。

### 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_rhi
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -L d3d12
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_shader::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_d3d12_forward_shader_contract::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_forward_transparency::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_d3d12_resource_draw::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_d3d12_forward_pipeline::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_d3d12_real_model_e2e::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_d3d12_frame_graph_barriers::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_d3d12_ray_tracing_unsupported_or_smoke::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_forward_transparency::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_d3d12_resource_draw::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_d3d12_forward_pipeline::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_d3d12_real_model_e2e::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_d3d12_frame_graph_barriers::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_d3d12_ray_tracing_unsupported_or_smoke::"
git diff --check
```

### 停止条件

- 如果需要在 upper renderer 中写 `if backend == D3D12` 才能跑，必须回到 RHI/FrameGraph/Shader contract。
- 如果 RF-11 仍依赖 `ctest -R "^duct_test_d3d12$"`、clear-present target、或 broad prefix 证明 parity，必须先修测试注册。
- 如果 transparent pass 仍是 RF-05 placeholder，必须在 RF-11 先补真实 sorted alpha blend path，再声明 Forward/D3D12 parity。
- 如果 tonemap/skybox/scene shader 仍在 D3D12 路径依赖 SPIR-V 默认格式，必须先修 shader bytecode contract。
- 如果 AS declarations 仍没有 public RHI/backend barrier contract，必须先修 FrameGraph/RHI contract。

## 20. Batch RF-12 — Render Asset Cook Pipeline

### 目标

让 shader/material/mesh/texture/environment 进入 project-level cook/pack pipeline，runtime 消费 pack manifest + bundle/chunk 中的 cooked render assets。该 batch 禁止创建 rendering 私有资产身份系统。

RF-06/RF-07/RF-08 负责的是 importer / in-tool migration 和 source schema finalization；RF-12 才负责 project-level pack manifest、bundle/chunk、runtime mount/load 闭环。RF-12 之前 runtime 不能依赖 cooked-only 资产来证明产品路径，RF-06 到 RF-08 也不能因为 RF-12 尚未存在就在 runtime 保留旧 schema 双读。

### 文件范围

- `engine/resource/**`
- `engine/assets/**`（如存在）
- `engine/rendering/render_assets/**`
- `tools/asset_database/**`
- `tools/asset_importer/**`
- `tools/**cook**`
- `tools/**pack**`
- `editor-app/**` project asset UI
- `resources/engine/**`
- `docs/architecture/02-systems/06a-asset-identity-database.md`
- `docs/architecture/02-systems/06b-import-graph.md`
- `docs/architecture/02-systems/06c-cook-pack-pipeline.md`
- `docs/architecture/02-systems/06d-runtime-resource-resolution.md`
- unit tests under `tests/unit/resource/**`
- unit tests under `tests/unit/rendering/assets/**`
- integration tests under `tests/integration/rendering/**`
- pack/cook sample data under `tests/data/**`

### 任务

1. 定义 render asset cook records，但必须挂到 project asset database 和 pack manifest：
   - source/project `AssetId` 来自 `.ductmeta`
   - `ArtifactId` 由结构化 import/cook 输入派生
   - runtime 持久引用 source `AssetId`，不引用 path/hash/runtime handle
   - pack manifest 是 runtime-facing contract
   - `.ductmanifest` / dev import output 不能冒充 shipping pack manifest
2. Shader cook：
   - source -> SPIR-V/DXIL package
   - reflection output
   - variant manifest
3. Material cook：
   - schema validation
   - texture slot validation
   - variant requirements
4. Mesh cook：
   - vertex/index packing
   - LOD
   - meshlet optional
   - bounds
5. Texture cook：
   - format selection
   - mip generation
   - color space
   - cube/environment
   - BCn/platform compression family
   - block layout and row pitch
   - streamable mip range
   - sparse/tiled/virtual texture page metadata placeholder
6. Environment cook：
   - HDRI import
   - irradiance
   - prefiltered specular
   - BRDF LUT ownership
   - output consumed by RF-14 environment/sky provider and RF-10 environment residency cache
   - no hardcoded engine resource path as runtime identity
7. Project-level import UI：
   - environment import
   - material preview
   - mesh validation
8. Pack/bundle：
   - `PackManifestVersion`
   - engine/cook compatibility range
   - platform profile
   - deterministic cook cache key
   - dependency table
   - bundle/chunk layout
   - manifest hash
   - bundle/chunk content hash
   - dependency table integrity hash
   - transactional publish
   - interrupted-run recovery
9. Runtime mount：
   - runtime loader reads pack manifest + bundles/chunks
   - runtime does not link importer/database/JSON tooling chain
   - missing artifact is visible load error, not source fallback
   - unsupported pack manifest version is a visible load error
   - corrupt manifest/bundle/chunk hash is a visible load error
10. Runtime load only cooked render assets for production mode。
11. Dev mode uncooked import must emit visible diagnostics。
12. Asset identity uses stable ids, not path hash shortcuts。
13. 明确从现有 `GpuEnvironmentCache` / built-in environment path 到 cooked `EnvironmentAsset` + provider residency 的迁移；runtime production mode 只能从 pack/runtime mount 解析 environment artifact。

### 接受标准

- Real-content model path can be imported/cooked/loaded through project asset pipeline。
- Environment asset 不再靠 hardcoded engine resource path。
- runtime production mode 不读 source-only asset。
- cook records、pack manifest、bundle/chunk dependency table 可 diff、可 validate。
- runtime-facing pack manifest 与 dev `.ductmanifest` 边界明确，二者不能互相冒充。
- `AssetId` / `ArtifactId` / source path / runtime handle 的语义域有测试锁定。
- `PackManifestVersion`、兼容范围、manifest/bundle/chunk hash 校验有 runtime rejection tests。
- environment/sky runtime path 消费 cooked asset + pack manifest，不依赖 `resources/engine/**` hardcoded path 或 scene_renderer-owned environment cache。

### 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_asset_identity$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_cook_pack$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_render_asset_cook$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_pack_manifest_rejection$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_gpu_real_model_e2e$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_render_asset_pack_runtime$"
git diff --check
```

### 停止条件

- 如果 asset identity 只能靠 file path/hash，必须先补资产身份 contract。
- 如果 runtime 需要读取 source asset、dev import manifest 或 importer/tool 数据库才能加载 production scene，必须先补 pack/runtime mount contract。
- 如果 environment/BRDF LUT/skybox 仍只能通过 built-in resource path 或 `scene_renderer::GpuEnvironmentCache` 私有路径工作，必须先完成 RF-12/RF-14 迁移。

## 21. Batch RF-13 — Post Chain and Temporal Foundation

### 目标

建立工业 post-processing 和 temporal 地基，为 TAA、motion blur、bloom、color grading、upscaling 做准备。

### 文件范围

- `engine/rendering/postprocess/**`
- `engine/rendering/pipelines/forward/**`
- `engine/rendering/frame_graph/**`
- `engine/rendering/render_core/**`
- `shaders/post/**`
- tests under `tests/unit/rendering/postprocess/**`

### 任务

1. 定义 `PostChain`。
2. 定义 `PostProcessPass` registry。
3. 定义 post pass input/output contract。
4. Tonemap 从 standalone pass 迁入 PostChain。
5. Bloom：
   - downsample chain
   - upsample combine
   - threshold/knee
6. Color grading：
   - exposure
   - contrast
   - LUT placeholder
7. TAA foundation：
   - jitter sequence
   - history color
   - motion vectors
   - depth
   - reset rules
8. Motion vector frame resource：
   - current/previous transform source
   - static/rigid render item motion is closed in RF-13
   - skinned motion vectors are explicit dependency on animation/GPU skinning execution; RF-13 must not claim skinned TAA closure unless that execution path is delivered and tested
9. MSAA resolve:
   - if `RenderSetupDesc` / output sample count accepts `sampleCount > 1`, RF-13 must provide backend-neutral color/depth resolve contract and at least one real resolve gate
   - if resolve is not implemented, setup must reject MSAA with visible diagnostic; it cannot allocate multisampled resources and silently present unresolved output
10. HDR output policy:
   - post chain owns scene-linear HDR color through tonemap/color grading
   - swapchain/display HDR (`scRGB`/HDR10 metadata) is explicit capability negotiation; hardware-unavailable CI may use an offscreen contract test, but RF-19 must not market HDR display as complete without a real display/output gate
11. History resource lifecycle：
   - resize reset
   - camera cut reset
   - pipeline change reset
12. Debug views：
   - HDR color
   - depth
   - velocity
   - exposure
   - bloom mips

### 接受标准

- post pass 不能随意读写 undeclared resources。
- Tonemap/Bloom/TAA 走统一 PostChain。
- history reset 有显式规则。
- viewport resize 不使用旧 history。
- RF-13 closure covers static/rigid motion vectors; skinned motion vectors remain a named dependency unless GPU skinning + previous/current pose execution is added and verified.
- MSAA and HDR are not allowed to remain ambiguous placeholders: either real resolve/output gates pass, or setup rejects unsupported modes with diagnostics.

### 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_postprocess$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_post_chain$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_taa$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_frame_graph$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_msaa_resolve::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_postprocess_golden$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_tonemap$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_bloom$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_taa$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_hdr_output::"
git diff --check
```

### 停止条件

- 如果 post pass 需要直接拿 swapchain image 当中间资源，FrameGraph/output contract 必须先改。

## 22. Batch RF-14 — Lighting, Shadows, GI, Sky

### 目标

建立 lighting/shadow/GI/sky provider contract，避免后续每加一种光照技术都改地基。

### 文件范围

- `engine/rendering/lighting/**`
- `engine/rendering/shadows/**`
- `engine/rendering/gi/**`
- `engine/rendering/sky/**`
- `engine/rendering/pipelines/forward/**`
- `engine/rendering/scene_renderer/**`
- `engine/rendering/scene_renderer/render_environment.*`
- `engine/rendering/scene_renderer/render_environment_system.*`
- `engine/rendering/scene_renderer/gpu_environment_cache.*`
- `shaders/**`
- tests under `tests/unit/rendering/lighting/**`
- integration tests under `tests/integration/rendering/**`

### 任务

1. 定义 light data model：
   - directional
   - point
   - spot
   - area placeholder
2. 定义 light component extraction contract。
3. 定义 GPU light buffer layout。
4. Shadow provider：
   - directional shadow
   - cascaded shadow map
   - point/spot shadow placeholders
   - atlas allocation
   - shadow pass FrameGraph resources
5. GI provider：
   - IBL provider baseline
   - probe/DDGI placeholder
   - hardware RT GI placeholder
6. Sky provider：
   - cubemap sky
   - physical atmosphere placeholder
   - environment capture source
7. Pipeline 接收 provider outputs：
   - shadow maps
   - light buffers
   - irradiance/specular IBL
   - sky view
8. Capability negotiation：
   - max lights
   - shadow format
   - cube/array support
   - compute requirement
   - ray tracing optional
9. 迁移现有 environment/sky ownership：
   - `RenderEnvironmentSystem` 的 scene extraction 语义迁到 lighting/sky provider input contract，scene_renderer 不再拥有 environment state machine。
   - `RenderEnvironmentData` 变成 provider-facing extracted environment input 或被替换为新的 provider input type。
   - `GpuEnvironmentCache` 的 residency/descriptor owner 已由 RF-10 接管；RF-14 只通过 provider output 引用 residency handle。
   - skybox pass / IBL set=2 绑定由 `SkyProvider` / `GIProvider` 声明，不能继续 hardcode 在 scene_renderer 或 forward pipeline 私有路径里。

### 接受标准

- lighting/shadow/GI/sky 有各自 owner。
- forward pipeline 不 hardcode 单一 environment path。
- 无 shadow/GI 的场景由 explicit policy 决定，不 silent fallback。
- light buffer layout backend-neutral。
- `RenderEnvironmentSystem` / `GpuEnvironmentCache` 不再让 `scene_renderer` 成为 skybox/IBL owner。
- environment active/missing/multiple-active diagnostics 由 provider/setup diagnostics 暴露。

### 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_lighting$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_shadow$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_gi$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_sky$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_scene_renderer$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_lighting_golden$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_shadow_golden$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_sky_golden$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_forward_pipeline$"
git diff --check
```

### 停止条件

- 如果 sky/IBL 仍是 forward pipeline 私有 hardcoded resource，不能扩展 GI。
- 如果 environment selection、skybox draw 或 IBL descriptor residency 仍由 `scene_renderer` 私有系统/cache 拥有，RF-14 不能关闭。

## 23. Batch RF-15 — GPU-Driven Rendering

### 目标

在已稳定的 render item/geometry/frame graph/shader/RHI 地基上接入 GPU-driven path。

### 文件范围

- `engine/rendering/geometry_backends/gpu_driven/**`
- `engine/rendering/scene_renderer/visibility/**`
- `engine/rendering/pipelines/forward/**`
- `engine/rendering/frame_graph/**`
- `shaders/gpu_driven/**`
- tests under `tests/unit/rendering/gpu_driven/**`
- integration tests under `tests/integration/rendering/**`

### 任务

1. 新增 `GpuDrivenIndexedGeometryBackend`。
2. GPU instance buffer。
3. GPU material/geometry indirection buffer。
4. Indirect draw args buffer。
5. Compute culling pass：
   - frustum
   - bounds
   - optional occlusion
6. HZB generation。
7. Occlusion culling。
8. Draw compaction。
9. CPU fallback 仅作为 explicit selected backend，不作为 silent fallback。
10. Metrics：
    - input instances
    - visible instances
    - culled by frustum
    - culled by occlusion
    - indirect draw count

### 接受标准

- GPU-driven 是 geometry backend，不是 forked renderer。
- Forward pipeline 可选择 traditional 或 gpu-driven backend。
- capability 缺 compute/indirect 必须 setup 失败或 explicit downgrade。
- CPU/GPU visibility debug 可对比。

### 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_gpu_driven$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_visibility$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_geometry$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_gpu_driven$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_indirect$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_hzb$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_gpu_driven_real_model_e2e$"
git diff --check
```

### 停止条件

- 如果 GPU-driven 需要修改 material schema 私有细节才能跑，说明 indirection contract 错。

## 24. Batch RF-16 — Meshlet, Mesh Shader, Virtual Geometry Readiness

### 目标

把 meshlet/mesh shader/cluster streaming 作为正式 geometry evolution path 接入，而不是未来重写。

### 文件范围

- `engine/rendering/render_assets/geometry/**`
- `engine/rendering/geometry_backends/meshlet/**`
- `engine/rendering/geometry_backends/mesh_shader/**`
- `engine/rendering/streaming/**`
- `shaders/meshlet/**`
- tools mesh cook
- tests under `tests/unit/rendering/meshlet/**`
- integration tests under `tests/integration/rendering/**`

### 任务

1. Meshlet builder。
2. Meshlet validation。
3. Cluster bounds/cone data。
4. Mesh shader backend capability negotiation。
5. Non-mesh-shader fallback only as explicit selected backend。
6. Cluster streaming metadata。
7. Virtual geometry placeholder：
   - page id
   - cluster id
   - residency status
   - streaming priority
8. Debug views：
   - meshlet bounds
   - cluster LOD
   - streaming residency

### 接受标准

- meshlet data 属于 mesh schema/cook output。
- mesh shader backend 不污染 traditional backend。
- 不支持 mesh shader 的 backend 能明确拒绝该 geometry backend。
- cluster streaming metadata 不要求立即实现完整 Nanite-like 系统，但 contract 不阻塞。

### 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_meshlet$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_geometry$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_cook$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_meshlet$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_mesh_shader$"
git diff --check
```

### 停止条件

- 如果 meshlet path 要求 scene renderer 输出 backend-specific draw command，必须回到 RF-04。

## 25. Batch RF-17 — Plugin Runtime and Render Extensions

### 目标

建立 engine plugin runtime，并让 rendering extension 使用统一标准接入。

### 文件范围

- `engine/plugin/**`
- `engine/rendering/plugins/**`
- `engine/rendering/render_core/render_registry.*`
- `tools/plugin*`
- `docs/architecture/**plugin**`
- tests under `tests/unit/plugin/**` and `tests/unit/rendering/plugins/**`

### 任务

1. 定义 plugin manifest schema。
2. 定义 plugin ABI version。
3. 定义 static-linked plugin registration。
4. 定义 dynamic plugin loading boundary placeholder。
5. Plugin lifecycle state machine。
6. Dependency resolver。
7. Version range validator。
8. Extension domain registry：
   - rendering
   - asset import/cook
   - editor tool
9. Rendering extension adapter：
   - pipeline
   - shading model
   - geometry backend
   - post pass
   - sky/GI provider
   - shader package
   - material schema
10. Plugin diagnostics。
11. Plugin validation suite runner。
12. Security/robustness baseline：
   - no unload while active frame
   - no register after runtime created unless explicitly hot-reload capable
   - plugin failure aborts setup for required plugin

### 接受标准

- built-in rendering modules can register through same manifest/lifecycle model。
- plugin missing/incompatible version fails visibly。
- render plugin cannot bypass render registry。
- dynamic loading can be added later without changing render extension contract。

### 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_plugin$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_render_registry$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_extension$"
python tools/check_include_boundaries.py
git diff --check
```

### 停止条件

- 如果 plugin 只是 global callback list，没有 manifest/version/lifecycle，不能接入 rendering。

## 26. Batch RF-18 — Editor, Tooling, Debug, Profiling

### 目标

把渲染地基变成可调试、可观察、可编辑、可验证的生产工具链。

### 文件范围

- `editor-app/**`
- `engine/rendering/render_core/**`
- `engine/rendering/debug/**`
- `engine/rendering/profiling/**`
- `labs/rendering_lab/**`
- `tools/**`
- golden integration tests under `tests/integration/rendering/**`
- golden artifacts under `tests/data/rendering/golden/**`

### 任务

1. Editor render settings panel：
   - pipeline selection
   - backend selection
   - geometry backend selection
   - post chain toggles
   - GI/sky/shadow policy
   - debug views
2. Render diagnostics panel：
   - setup diagnostics
   - frame diagnostics
   - current `RenderFrameLifecycle` state / frame kind / output owner
   - editor composite output set: viewport texture producer + ImGui swapchain consumer
   - shader/material/mesh errors
   - capability negotiation results
3. GPU profiler：
   - pass timings
   - graph timings
   - backend markers
4. Frame capture hooks：
   - RenderDoc/Vulkan
   - PIX/D3D12
   - D3D12 DRED/device-removed artifact capture
   - Vulkan device fault artifact seam
   - NVIDIA Aftermath / vendor crash dump optional integration seam
5. Debug views：
   - depth
   - normals
   - velocity
   - light list
   - shadow atlas
   - IBL
   - material id
   - overdraw placeholder
6. `rendering_lab`：
   - each experimental renderer is isolated
   - production code never depends on lab
   - graduation checklist from lab to engine module
7. Asset preview:
   - material sphere
   - mesh preview
   - environment preview
8. Golden image management tooling:
   - capture
   - compare
   - threshold
   - update workflow
9. GPU fault artifact schema：
   - backend
   - device/driver ids
   - frame serial
   - RenderFrameLifecycle state
   - FrameGraph dump path
   - shader/pipeline ids
   - DRED/VK fault/vendor dump attachment paths
10. Deterministic render test profile：
   - fixed seed
   - fixed time step and render interpolation
   - fixed camera/exposure/weather/environment inputs
   - deterministic particle/procedural/GPU-driven inputs
   - explicit tolerance per backend
11. Render-thread execution gate：
    - construct immutable `RenderFrameSnapshot` on the main/product side
    - hand snapshot to a worker/render thread that records at least one real FrameGraph/command-list path
    - prove main-side scene/editor mutation after handoff cannot affect the recorded frame
    - define back-pressure/failure propagation for aborted, device-lost, and resize/recreate frames
12. Shader hot reload transaction:
    - hot reload is RF-18 tooling, not RF-08 pipeline-cache foundation
    - compile/reflection/package update must be transactional; failed reload keeps the old working package and emits diagnostics
    - runtime never silently swaps to fallback shaders

### 接受标准

- renderer setup failure can be understood in editor without reading logs only。
- editor/launcher can show which lifecycle owns the current swapchain frame and why a frame was paused, aborted, recreated, or marked device-lost。
- GPU pass timings visible。
- Vulkan uses RenderDoc-friendly markers; D3D12 uses PIX-friendly markers。
- GPU device fault artifacts are emitted in a structured format。
- Golden/profile tests have deterministic input profile, not only deterministic camera/exposure。
- labs remain deletable leaves。
- render thread is no longer contract-only: `duct_test_render_thread_snapshot` proves immutable handoff and worker-side command recording.
- shader hot reload has an explicit transaction contract or is reported unsupported; it cannot stay an unnamed placeholder in RF-19.

### 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_editor$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_render_debug$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_profiling$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_golden$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_render_thread_snapshot::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_shader_hot_reload::"
python tools/check_include_boundaries.py
git diff --check
```

### 停止条件

- 如果 editor UI 需要 include backend private headers，必须补 debug/profiling abstraction。

## 27. Batch RF-19 — CI, Golden, Performance Gates

### 目标

让 rendering 地基有长期质量门禁，而不是靠人工打开窗口看一眼。

### 文件范围

- `.github/workflows/**`（如存在）
- `tools/**`
- `tests/unit/**`
- `tests/integration/**`
- `tests/benchmark/**`
- `tests/data/rendering/golden/**`
- `docs/engineering/**`
- `CMakePresets.json`

### 任务

1. CPU/unit gate：
   - render_core
   - frame_graph
   - shader library / pipeline cache targets from §7.0
   - material / mesh schema targets from §7.0
   - plugin registry
2. GPU smoke gate：
   - Vulkan
   - D3D12
   - clear
   - textured quad
   - real-content model via `duct_test_gpu_real_model_e2e`
   - D3D12 forward via `duct_test_d3d12_forward_pipeline`
3. Golden image gate：
   - deterministic camera
   - deterministic exposure
   - deterministic seed/time/interpolation
   - deterministic particle/procedural/GPU-driven inputs
   - threshold policy
   - per-backend tolerance
4. Performance gate：
   - frame time benchmarks
   - GPU pass timing trend
   - CPU extraction timing
   - upload cost
5. Portability gate：
   - MSVC
   - Clang/GCC via WSL
   - Windows/Linux backend availability
6. Architecture gate：
   - include boundaries
   - archmap
   - generated docs parity
7. Asset cook gate：
   - shader/material/mesh/environment cook
   - runtime load cooked output
8. Failure artifact upload：
   - frame graph dump
   - diagnostics JSON
   - golden diff image
   - shader compile log
   - GPU fault artifact JSON
   - D3D12 DRED/device-removed dump if available
   - Vulkan device fault dump if available
   - vendor crash dump if enabled
9. Runtime residency pressure gate：
   - deterministic budget-pressure/OOM scenario
   - expected eviction/refusal behavior
   - visible diagnostics and no silent fallback to leaked resident resources
10. Explicit capability status report generated from gates, not prose:
    - ray tracing is `contract-ready / unsupported-or-smoke` unless a separate RT batch adds real ray dispatch/output gates
    - HDR display output is complete only if a real scRGB/HDR10 output gate exists; otherwise only HDR color pipeline is complete
    - MSAA is complete only if `duct_test_msaa_resolve` and relevant backend GPU resolve gates pass
    - shader hot reload is complete only if RF-18 transaction tests pass

### 接受标准

- Rendering PR 不能只靠 build pass 合并。
- GPU backend regressions 有独立信号。
- image diff 和 performance diff 可追踪。
- Linux portability 不被 Windows-only rendering changes 破坏。
- GPU crash/fault artifacts are uploaded on device-lost/device-removed failures.
- Golden/perf tests declare deterministic render input profile beyond camera/exposure.
- RF-19 cannot label the rendering foundation mature while residency pressure, target roster registration, or capability-status gates are still prose-only.

### 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
# First run §7.1 registration-style `ctest -N` audits for the full §7.0 CPU/non-GPU target roster.
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
# Then run §7.1 registration-style `ctest -N` audits for the full §7.0 GPU/real-content target roster.
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error
.\tools\run_wsl_linux_verification.ps1 -Compiler both
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

### 停止条件

- 如果某 GPU test 只能人工判断，必须补截图/diagnostic artifact。
- 如果 ray tracing 只有 AS/RT seam 和 unsupported smoke，RF-19 release notes 必须写成 contract-ready, not rendering-capable。

## 27.1 RF-19 explicit capability status

| Capability | RF owner | RF-19 status rule |
|---|---|---|
| Transparent rendering | RF-11 backfill | RF-05 left only a placeholder; RF-11 must ship sorted alpha blend pass and `duct_test_forward_transparency`. WBOIT/depth peeling may remain future seam but not the only transparent story. |
| Render thread / command recording | RF-18 | Must pass `duct_test_render_thread_snapshot`; otherwise render-thread contract is declared but not closed. |
| Skinned motion vectors for TAA | RF-13 plus animation/GPU skinning owner | RF-13 may claim static/rigid motion only unless GPU skinning previous/current pose execution is delivered and tested. |
| Cook/pack runtime closure | RF-12 | RF-06/RF-07/RF-08 importer migrations do not substitute for pack/runtime mount. |
| Ray tracing | RF-08/RF-10/RF-11 contracts, future RT execution batch | RF-19 means contract-ready with unsupported/smoke diagnostics, not ray-traced output, unless a new RT batch adds real dispatch/golden gates. |
| MSAA resolve | RF-13 | Supported only if resolve contract and `duct_test_msaa_resolve` pass; otherwise setup rejects MSAA visibly. |
| HDR display output | RF-13/RF-19 | HDR scene color may be complete without HDR display; scRGB/HDR10 output needs explicit display/swapchain gate or must be reported incomplete. |
| Shader hot reload | RF-18 | Requires transactional reload test; failed reload keeps old package and emits diagnostics. |
| Residency eviction / OOM | RF-10/RF-19 | RF-10 contract is insufficient alone; RF-19 needs `duct_test_render_residency_pressure` or must mark runtime eviction policy unclosed. |
| Stale plan cleanup | RF-11 Phase 11 / RF-19 | `rendering-technique-seams-architecture-plan.md` and `rendering-foundation-pre-rf11-hardening-plan.md` leave `docs/plans/` after active references are removed. |

## 28. 推荐执行路线

建议按以下路线执行，不要直接从高级技术开始：

1. RF-00 到 RF-03：先建立 contract、真实入口、FrameContext/FrameGraph 访问约束。
2. RF-04 到 RF-05：先完成 `RenderItemBatch`，再建立 Forward 主线。
3. RF-06 到 RF-08：稳定 material/mesh/shader 三个核心数据 contract。
4. RF-09 到 RF-11：把 FrameGraph/GPU/D3D12 补成工业 backend 地基。
5. RF-12 到 RF-14：补资产 cook-pack-runtime、post、lighting/shadow/GI/sky。
6. RF-15 到 RF-16：接 GPU-driven、meshlet、mesh shader、virtual geometry readiness。
7. RF-17 到 RF-19：插件、工具、CI/golden/perf 完成长期治理。

核心判断：

- RF-00 至 RF-05 是“地基方向正确”的最低闭环。
- RF-06 至 RF-11 是“后续不反复推倒”的关键闭环。
- RF-12 至 RF-19 是“大型引擎长期可用”的工程闭环。

## 29. 每批实施前必须回答的问题

每个 batch 开始前必须在任务说明中写清：

1. 本 batch 的真实入口路径是什么？
2. 该入口路径的 owner 是谁？
3. 哪些旧路径会被迁移、移动到 lab/test、或删除？
4. 哪些 public contract 会改变？
5. 哪些 persistent schema 会改变？
6. 是否需要 migration/cook tool？
7. Vulkan 和 D3D12 的行为是否一致？
8. 失败是否可见？
9. 是否存在 silent fallback？
10. 本 batch 的验收场景是什么？

如果这些问题答不清，不能进入编码。

## 30. 每批完成标准

每个 batch 完成时必须满足：

- 代码编译通过。
- 相关单元测试通过。
- 相关 GPU/golden 测试通过，或明确说明硬件/环境缺失。
- architecture docs 和实际行为一致。
- 旧路径处理完成，不留下“之后再删”的产品并行路径。
- failure path 有测试或可执行 gate。
- `git diff --check` 通过。
- 没有新增 reverse dependency。
- 没有新增 silent fallback。
- 没有新增 thin wrapper。
- 没有用 path hash/runtime handle 冒充 stable asset identity。

## 31. 架构完成后的最终形态示意

```text
runtime/editor product
  |
  v
application app::IRenderPath adapter
  |
  v
render_runtime::RenderRuntimeInstance
  |
  +-- render_core::RenderSetup / CapabilityNegotiation / Diagnostics
  +-- render_core::RenderRegistry descriptors
  +-- render_core::FrameContext / RenderFrameLifecycle / OutputSet
  |
  v
IRenderPipeline instance
  |
  +-- Scene Extraction -> RenderItemBatch
  +-- GeometryBackend -> draw/dispatch/indirect commands
  +-- ShadingModel -> material surface contract
  +-- Lighting/Shadow/GI/Sky providers
  +-- PostChain
  |
  v
FrameGraph
  |
  +-- resource declarations
  +-- dependencies
  +-- barriers
  +-- aliasing
  +-- queue scheduling
  |
  v
RHI
  |
  +-- Vulkan
  +-- D3D12
```

## 32. 明确要替换的旧心智模型

| 旧心智模型 | 新标准 |
|---|---|
| app render path 直接拥有 scene renderer 细节 | app 只做 adapter，render_runtime 装配运行时，render_core 只拥有 contract |
| `DrawCommand` 是 scene renderer 输出 | `RenderItemBatch` 是 scene 输出，draw command 是 geometry backend 内部结果 |
| shader path string 创建 pipeline | ShaderLibrary + VariantKey + Reflection + PipelineCache |
| fixed PBR material struct | versioned MaterialAsset + MaterialModel + ParameterBlockSchema |
| fixed StaticPbr mesh | versioned MeshAsset + vertex streams + LOD + optional meshlet |
| FrameGraph 是 pass 列表 | FrameGraph 是 resource/barrier/lifetime/queue owner |
| Vulkan 能跑就算 contract 对 | Vulkan/D3D12 同一 RHI contract 都要可解释 |
| 缺资源就默认 fallback | setup/runtime 显式失败或用户配置的 explicit downgrade |
| plugin 是 callback 注册 | plugin 是 manifest/version/lifecycle/extension registry |
| lab demo 可进入产品路径 | lab 永远是 leaf，生产代码不依赖 lab |

## 33. 风险和对应处理

| 风险 | 处理 |
|---|---|
| 重构范围大，短期渲染功能下降 | 先 RF-04 建立 RenderItemBatch，再 RF-05 建立 forward 主线 |
| D3D12 parity 拖慢进度 | 不把 D3D12 特判推给上层，按 RHI/FrameGraph/Shader contract 补 |
| Material/Mesh schema 迁移影响资产 | 只通过 migration/cook tool 升级，不在 runtime 双读 |
| Plugin runtime 过早过重 | 先 static-linked plugin，但 manifest/version/lifecycle 不省 |
| FrameGraph 工业化复杂 | v1 先 single queue + barrier/lifetime，v2 再 async/aliasing 扩展 |
| GPU-driven 诱惑提前进入 | 只有 RF-04/RF-09/RF-10 稳定后才接，否则会污染地基 |
| Editor UI 绑死 backend 私有对象 | 通过 debug/profiling abstraction 暴露 |

## 34. 第一阶段可执行切分建议

如果要开始实际执行，建议第一阶段只开以下 6 个 batch：

1. RF-00 Architecture Lock
2. RF-01 Render Core Foundation
3. RF-02 Product Entry Path Migration
4. RF-03 FrameContext and FrameGraph Contract
5. RF-04 Scene Extraction and RenderItemBatch
6. RF-05 Forward Pipeline Rebuild

第一阶段完成后，必须能证明：

- scene rendering 只有一个真实产品入口。
- app/editor 不再拥有 renderer 技术细节。
- `RenderFrameLifecycle` 已经成为 frame acquire/submit/present/abort 的统一入口。
- scene renderer public 输出已经是 `RenderItemBatch`，不是 RHI handle 级 `DrawCommand`。
- forward PBR 主线跑在 `IRenderPipeline` contract 上。
- FrameGraph/FrameContext 已经开始约束资源访问。
- 旧 demo paths 不再污染产品 rendering 架构。

这时才能继续做 Material/Mesh/Shader schema 的深改。否则越往后写，兼容负担越重。

## 35. 最终验收定义

本计划全部完成后，Duct Engine rendering 地基应通过以下最终验收：

1. 同一 scene 可在 Vulkan 和 D3D12 下通过同一 render pipeline contract 渲染。
2. real-content 场景可通过项目导入、cook、加载、渲染闭环；当前样例可以是 DamagedHelmet，但测试 gate 必须使用明确 target 名。
3. Material/Mesh/Shader 都有版本化 schema 和 migration/cook 工具。
4. FrameGraph 负责 barrier/lifetime/aliasing/pass culling，并有 debug dump。
5. Forward pipeline、PostChain、Sky/IBL、Lighting/Shadow provider 都通过 registry/capability 接入。
6. GPU-driven 和 meshlet path 可以作为 geometry backend 接入，而不是 fork renderer。
7. Plugin runtime 可以注册 render extension，且有 manifest/version/lifecycle validation。
8. Editor 可以显示 render setup diagnostics、debug views、GPU pass timings。
9. CI/golden/perf 能捕捉 backend regression、image regression、performance regression。
10. Runtime 不存在 silent fallback、旧 schema 双读、backend-specific upper-layer 特判、产品路径依赖 lab 的情况。

## 36. 对现有方案的整合结论

已有 `rendering-technique-seams-architecture-plan.md` 的方向是正确的：Render pipeline、ShadingModel、GeometryBackend、GIProvider、SkyProvider 这些 seams 是必要的。

但本计划把它提升为最终地基标准：

- 不把 seams 只作为当前 scene renderer 的局部整理。
- 不把 `IRenderPath` 继续扩大为两层含义。
- 不让 RenderSetup 变成可绕过的可选初始化工具。
- 不让 plugin 只停留在 registry callback。
- 不让 Material 有完整 schema 而 Mesh 继续保持旧格式。
- 不让 D3D12 停在 proof backend。
- 不让 FrameGraph 停在 v0 pass plan。

后续如果采用本计划，应把旧 plan 视为被吸收的设计背景，而不是并行执行源。
