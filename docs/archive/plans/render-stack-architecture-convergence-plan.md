# Rendering 架构纠正 Implementation Plan

> Archived: RA-0～RA-7 的历史实施合同。正文中的起点、拟新增 API、批次和验证命令属于当次执行，
> 不作为当前实现说明；后续 RF 工作使用 `docs/reference/rendering/rendering-verification-contract.md`。
> accepted ADR 保留原文中的历史路径，实际历史内容由本归档及 Git 历史保存。

> Historical status: RA-0～RA-7 已在源码落地。原有执行过程及验证约定留作历史记录；后续 RF 工作使用上方的新参考合同。
> Scope authority: 2026-09-07 用户明确要求：按目标架构纠正现有实现；新增算法、Deferred 和渲染效果以后另做。
> Inspected baseline: `main @ e9269ff7ba76ded554d149faa038a41f9994311e`，`D:\project\Duct Engine`；制定计划前工作树干净。
> Acceptance owner: 执行者完成实现与自测，原规划/审查者最后独立复核，用户负责人工视觉验收。
> 本文件是本轮唯一执行合同；RA-0～RA-7 是任务编号，只用于计划和证据，不进入生产命名。
> 目标职责图：[Rendering SVG](../../reference/rendering/duct-render-stack-architecture.svg)。
> 计划复审：已按当前产品创建、输入、UI 建图和异常收尾路径修订；这是规划者自审，非独立实现验收。
> 不变合同：[ADR-0002](../../adr/0002-render-frame-runtime-contract-and-transaction.md)、
> [ADR-0003](../../adr/0003-render-stack-scene-pipeline-and-extension-boundaries.md)、
> [ADR-0004](../../adr/0004-asset-publication-and-render-resolution-boundaries.md)。

## 1. 目标、范围与完成定义

把当前实际运行的 Forward 渲染器迁到目标职责结构：Scene/View 输入、Pipeline composition、
Geometry、Material/Lighting、Environment、Post/Output、FrameGraph 与 GPU owner 各自承重。
保留当前算法、shader 数学、资产格式和产品画面；后续 Deferred 可以作为并列 Pipeline 接入，
不需要复制 Forward 的世界调度、Editor 接线或改写通用运行时。

这不是先建一套空框架。每个新增类型都必须由本轮迁移的现有功能消费；当前功能的内部接口和
所有权可以改变，当前不支持的功能不必实现。第一方内部接口不等于稳定公共 SDK。

### 1.1 本轮必须交付

1. 场景准备由 renderer 的公共场景输入 owner 执行；Forward 的建图与执行不访问 ECS。
2. Scene 数据、View 请求、创建期政策有分开的类型和生命周期，不能继续揉进万能 runtime context。
3. `ForwardRenderPipelineInstance` 真正拥有 composition；现有几何、材质绑定、天空、Tonemap、
   输出与 overlay 各归其位，删除 `TraditionalGeometryBackend` 及其当前依赖足迹。
4. 公共输出/overlay 合同不暴露 Forward 私有 draw replay；现有选中 mask 由几何侧生产，描边只合成。
5. 材质 schema 校验、当前 PBR GPU 表示校验、Forward 支持政策分开；底层 residency 不决定 Forward 能画什么。
6. FrameGraph、GpuRuntime、residency、transient physicalization、Application 帧事务沿用正式 owner。
7. Editor 与 runtime 默认产品路径、错误路径、资源退休、现有算法输出有可复核回归证据。
8. 代码、tests、CMake、边界检查和当前架构文档同步完成；交付执行记录供独立复核。

### 1.2 明确不做

- Deferred 的 G-buffer/lighting pass；Bloom、TAA、自动曝光、新调色/升频、MSAA/HDR 显示实现。
- 第二材质、程序化天空、多灯、新阴影、GI/RT、GPU-driven、HiZ、Mesh Shader、虚拟几何。
- RenderStack 持久资产、全局 resolver、各领域 registry、插件 SDK、动态加载和跨线程 renderer。
- 新的多场景/多相机场景渲染产品功能、Preview 系统、XR、Asset Browser 功能和 shipping cook/pack。
- 改材质/mesh/environment/shader package 的持久 schema、给冻结中央 enum 加项、改 UI 控件与画风。

现有 StandardPBR 的 opaque/mask/blend、单 directional light、HDRI/IBL、Tonemap、grid、
StaticMesh/Opaque selection 是迁移样本。图上未来能力只约束职责归属，不构成本轮实现清单。
只有一个材质模型不阻止迁移其现有代码，但仍不触发 OVR-009 的材质注册表改造。

## 2. 当前证据与差距

以下路径在上述基线核实；不是从旧计划推断的完成状态。行号会变，接手时按符号确认。

| 当前入口/文件 | 核实事实 | 本轮处理 |
|---|---|---|
| `engine/application/render_frame_transaction.cpp`、`product_render_frame_driver.cpp` | 产品 RHI begin/submit/present 与失败清理在 Application | 保留 ADR-0002 owner，不搬循环 |
| `engine/application/scene_render_path_adapter.cpp` | 注册 Forward provider，经 runtime 执行 scene 帧 | 换输入/输出接线，保留 lifecycle/service profile |
| `editor-app/app/render/editor_render_path.cpp` | UI layout 后提供相机/尺寸，Extract 后取得 mesh draws 交给 outline | 改为 View 请求和选中 ID 请求，保留 UI 帧顺序 |
| `render_runtime/render_runtime_instance.*`、`render_runtime_pipeline_registry.h` | runtime 当前主要转发；context 把 World、camera、window、GPU/resource services 混在一起 | runtime 拥有场景输入准备，provider 请求分域 |
| `render_core/render_pipeline.h` | 已有 PipelineId、typed assembly、Begin/Extract/Build/End 合同 | 保留低层生命周期抽象，禁止引入 Scene/ECS 依赖 |
| `pipelines/forward/forward_render_pipeline.cpp::Extract` | 忽略 extract 输入内容，调用 `backend_->Tick(runtime_)` | 从正式场景输入源读取本帧，再做 pipeline GPU 准备 |
| `pipelines/forward/traditional_geometry_backend.cpp::Impl/Tick/BuildFrameGraph` | 同时拥有 Scheduler、场景系统、residency、PBR/sky PSO、frame UBO、draw lists、outputs、overlay | 按 §4 owner 表迁移，最终删除整个类型 |
| `scene_renderer/scene_renderer.cpp::OnUpdate` | 读取单例相机，执行 mesh/material/texture 上传，使用 PBR fallback，再生成 RenderItemBatch | CPU 提取与 GPU 准备分开 |
| `scene_renderer/culling_system.cpp::Run` | CPU frustum 算法依赖 World 单例 view，并写回 RenderVisibility | 算法保持，结果移到 view-local 数据 |
| `render_residency/render_residency_manager.cpp::GetOrUploadMaterial` 等 | 调用 `ValidateForwardStandardPBRMaterial` | 拆分表示合法性与 pipeline 支持政策 |
| `scene_renderer/scene_frame_uniforms.*` | 192-byte 布局混合相机、单灯、environment flags | 移到 Forward binding owner，布局/字节不变 |
| `pipelines/forward/forward_frame_target_manager.*` | target owner 同时创建/绑定/调度 Tonemap | target、PostChain 分工，保持资源生命周期 |
| `render_core/render_overlay.h`、`overlays/editor_selection_outline.*` | public mesh draws 携带 vertex/index buffers；outline 自己画 mask | 现有 mask pass 迁到几何 owner，outline 消费 mask semantic |

本轮不把源码存在称为验证通过。制定本计划只做静态核实，没有运行 engine build、GPU 或人工验收。

## 3. 固定架构决策

### 3.1 保留低层 Pipeline，场景合同放在 scene-renderer

`duct_render_core` 是 L2，当前明确禁止依赖 `scene`、`scene_renderer`、ECS、GpuRuntime。
不能为了给 `RenderExtractContext` 加场景字段而反向 include 高层类型，也不能放 `void*`/字符串
payload 或 `services.Get<T>()` 绕过这个约束。

采用已有 typed assembly 机制：

- 在现有 `duct_scene_renderer` 内新增 `RenderSceneSource` 和 owning `RenderSceneFrame`。
- `RenderRuntimeInstance` 独占 `RenderSceneSource`，负责准备和发布本帧 CPU 数据。
- provider create request 显式携带 `const RenderSceneSource&`；Forward 创建时借用该源。
- runtime 在调用现有 `RenderPipelineInstance::Extract(context)` 前完成 CPU capture。
- Forward 使用 `context.snapshot.serial` 从该源读取准确帧；不能读取“最近一帧”作为默认值。
- `RenderSceneSource::ReadFrame(serial)` 是受约束的只读输入接口：未发布、错 serial、失效后读取均返回 `Result` 错误。
- 不新增第二个 Pipeline 生命周期，也不新增 `ExtractScene` 与 `Extract` 两条并行入口。

这让 L6 runtime 和 L6 Forward 同时依赖 L5 scene-renderer，L2 不变。选择固定：不要改为
“每个 pipeline 自己调度 ECS”，也不要复制 RenderItem 到 L2 以携带 resource/Scene 依赖。

### 3.2 创建期依赖分组

下列新名字是计划新增，尚非现有 API。必需服务使用引用；可选项有显式语义。

| 输入组 | 包含 | 不包含 | 使用者 |
|---|---|---|---|
| `RenderSceneSourceDesc` | World、SceneWorld、ComputeWorldTransforms、可选 CameraSystem、JobSystem、VFS、CPU 资产/资源服务 | RHI、GpuRuntime、shader、输出纹理 | scene source |
| `RenderPipelineDeviceServices` | RHIDevice、GpuRuntime、AssetRegistry、ResourceRegistry、创建期 ShaderLibrary | World、SceneWorld、CameraSystem、Scheduler、Window | selected pipeline |
| `RenderViewRequest` | 当前 output identity、frame kind、相机来源/值、render extent、clear、现有环境 fallback、选中请求 | GPU handles、scene ownership、算法发现 | runtime 输入准备 |
| pipeline create policy | PipelineId、已有 capability report、已有输出模式、preserve-depth/无环境政策等 | 某帧相机、selected IDs、FrameGraph handle | provider/instance |

window/presentation target acquire 的事实继续由产品帧上下文提供；pipeline 不保存 Window 去查询
另一份尺寸。相机来源是 runtime 的输入适配选择，不是 Forward 技术选项。
ShaderLibrary 沿现有创建期借用使用：需要保留的字节/布局由相应 owner 拷贝或创建，不能留下悬空引用。
CPU resource registry 按当前单 owner 线程服务使用；本轮不新增异步加载或热替换。
实例只保留正式服务对象的引用和值，不保留栈上 EngineContext、CreateDesc、assemblyServices
或局部 provider registry 的地址；本轮新增 source 同样遵守此约束。

创建能力报告必须有实际来源。当前 `RenderRuntimeInstance::Create` 把 provider 的 `capabilities`
填成空值；迁移时由产品 `ValidateRenderSetupDesc` 的成功结果沿 CreateDesc → provider request →
PipelineCreateContext 原样传递，不能在 runtime 重新拼一份“全部支持”的报告。
runtime adapter 已先验证 setup；Editor 当前顺序相反，RA-2 将初始 setup 描述和验证前移到创建
scene instance 之前。输出描述来自明确的创建输出政策（当前 viewport 为 R8G8B8A8_UNorm），
不能为拿格式先创建整个 Pipeline。资源创建后核对实际输出描述；不匹配返回创建错误并清理。
创建请求的 PipelineId 必须与已验证 setup 一致。保留现有 capability 的含义，不把产品的
UiComposite 支持解释成 Forward shader/RHI feature 支持，不增加 capability enum 或协商框架。
每帧尺寸变化仍按现有 setup 验证；不会借此重新选择 Pipeline 或重建创建期能力报告。

### 3.3 场景、视图和快照的精确范围

`RenderSceneFrame` 在 scene-renderer target，包含三个具名部分：

1. `scene`：owning CPU candidates（身份、transform、bounds、mesh/material 引用）、提取 diagnostics、
   复制的 lighting/environment CPU 数据；使用现有 SceneEntityId、AssetId、generation-checked
   resource handles。不在这里提前解析所有候选的材质/贴图。
2. `view`：本帧解析后的 camera 值、output identity、extent、frame kind；无 camera 是具名合法状态。
3. `visibility`：该 view 的 frustum 分类/索引集合和 diagnostics，以及按需生成的 RenderItemBatch；
   不把 view 剔除结果当成世界资产事实。当前 Forward 消费这里的已选 item，未来的视图/管线
   可以复用 candidates 的合同，但本轮不实现一个 capture 并发服务多个 view。

RenderItemBatch 的 storage 可迁移/调整为一份 owning item 容器与分类索引；不要再复制一份完整
batch 并在旁边保留可变 span 作为实际输入。只有当前 static mesh 路径需要产品实现。
场景提取负责 CPU 引用解析/合法性及 authoring 信息；PBR 贴图缺省资源、GPU buffer/bind group
与上传事务不属于它。当前未被 view 使用的数据不因此变成新增 eager-load 功能。

固定按需顺序：先收集当前剔除真正需要的 mesh bounds/引用 → 原 frustum 分类 → 对原路径会渲染
的 items 做 material 引用/schema 与 submesh 校验 → GPU 准备。当前位于视锥外/不可见/no-camera
对象未触发的材质错误，不能在迁移后提前成为 hard error。保留 mesh lookup 既有可选缺失与错误
分类；CPU candidates 与最终 submesh RenderItems 是不同粒度的数据，不是复制两份完整 draw batch。

当前产品每个 runtime instance 每帧一个 scene view：用已有 output identity 在 instance scope
内标识，拒绝重复/不匹配的请求，不制造新的持久 Scene GUID 或多视图调度器。
不同 source/runtime 实例不共享可变相机、visibility 或 frame cache。测试可连续使用不同 view
证明无串帧，但不能据此声称多相机产品功能已经实现。

快照拥有 item/矩阵/lighting/environment 元数据；resource handles 只校验 registry 槽位及 generation，
不保证资源内容不可变，也不是 asset revision。mesh/texture 字节不深拷贝进快照。
Capture→pipeline Extract 由同一 owner 线程连续调用，期间不能插入用户回调、任务队列交接或
资源替换/卸载/原地修改；需要的材质标量在 prepared data 中取值。
BuildGraph/Execute 仅用已经准备好的 GPU 记录和值，不重新查 World 或可变 MaterialResource。
因此本轮提供单线程帧内封闭输入，不宣称完成跨线程/异步不可变资源快照。

### 3.4 View-local culling 与世界更新

保留当前 CPU frustum 测试的数学、顺序、边界行为；改成明确传入 view 和 CPU bounds，返回 owning
visibility。不得增加 occlusion/HiZ，也不能改变透明排序、mask alpha 或 selection coverage 范围。
runtime 场景准备仍在现有产品 Tick/Extract 时间点执行：

```text
产品 UI layout / 用户命令写回（Editor）
  → 解析本帧尺寸和相机请求
  → Scene source: ComputeWorldTransforms
  → ECS 相机模式才执行 CameraSystem；Editor 外部相机直接取值
  → CPU light/environment/candidate capture
  → 对当前 View 运行原 CPU frustum culling
  → 按原可见性政策解析材质引用并生成本 View 的 RenderItems
  → 原子发布 RenderSceneFrame
  → Pipeline::Extract: 验证材质支持 → 一次 residency upload transaction
  → GPU frame bindings 准备成功 → 发布本帧 prepared data
```

Scheduler 从 Forward 移入 Scene source，保持已有系统的依赖与错误传播；不能让 Application
和 source 各跑一次变换更新。Editor 相机不再写进 World 的 SceneCameraView/RenderViewData 作为
渲染传参；ECS CameraSystem 为当前游戏相机保留自身既有世界输出。
ECS 模式仍按本帧 extent 提供 CameraSystem 所需的 SceneViewport aspect；external 模式不为
传参改写 SceneViewport。不能删除前者而使游戏相机退回旧宽高比。
RenderVisibility/CullingFrameState 的 view scratch 从产品 culling 路径撤出；迁移实际消费者。
若删除组件定义，同步处理 `engine/scene/scene_subtree_snapshot.cpp` 的 transient 排除项和测试；
若发现其他真实消费者需要该组件语义，先报告，不能保留双写作为默契。

### 3.5 GPU 准备与材质边界

- pipeline instance 仍独占一个 `RenderResidencyManager`；记录仍由它管理，不在 source 再建缓存。
- geometry/material/environment 准备参加同一次 `BeginUploadTransaction/SubmitUploadTransaction`；
  避免拆模块后退回逐资源 blocking submit。沿用当前同队列执行能力。
- material schema/StandardPBR 槽位与色彩政策在 resource/render-assets；GPU 表示的 layout/slot
  校验在 residency；Forward 支持的 model、double-sided、pass/alpha 能力在 Forward material owner。
- `ValidateForwardStandardPBRMaterial` 的政策迁到 Forward；低层不得再调用它。residency 仍拒绝
  自己不支持的 GPU 表示，不能以“解耦”为由取消校验。直接调用 residency 的测试也覆盖拒绝。
- 支持政策在 GPU 缓存查询前针对本帧实际材质执行，不能只在 cache miss 时验证；普通材质和
  explicit/default material 路径均迁移。GPU 缓存命中不能成为“Forward 支持该材质”的证据。
- shader reflection、192-byte frame UBO、材质 GPU 布局、贴图默认值和 Shader 数学保持不变。
  `SceneFrameUniforms` 移为 `ForwardFrameUniforms`，全量迁移真实消费者，不能保留类型别名。
- 不添加新的 MaterialModelId；未来第二模型再按 OVR-009 另做 stable identity/registration。

### 3.6 Composition、后处理与输出

`ForwardRenderPipelineInstance::BuildGraph` 是唯一 Forward composition 入口；子模块只接收需要的
frame bindings、资源语义和 pipeline state，不能拿完整 instance/Impl 去反查别人的字段。

当前顺序保持：sky + opaque/alpha-test → 可选 transparent → 既有 scene-color overlays/mask →
Tonemap → 既有 display-color outline → UI composite/present。sky 与几何现在共用 rendering pass，
可以保留该 pass 中分别调用两个 recorder；不为了模块名称强拆 GPU pass 或改变 clear/load/store。

在 `duct_postprocess` 内新增内部 `PostChain`：将当前 Tonemap 的 prepare/build/retire 收入其中。
它接收明确 SceneColor 和输出目标、显式顺序，只有现有 Tonemap 一个真实成员也合法。
不加 Bloom 验证接口，不建 post registry，不提供 arbitrary callback 插件。
pass 的资源访问仍通过 FrameGraph；typed 输入至少区分 scene-linear color、display color、depth。

typed graph bindings 位于 render-core，字段仅含 frame/output identity、graph-local resource、
extent、format/sample、色彩或深度约定。不要建立全域 semantic 名称数据库。
约定必须由当前 shader/attachment/readback 核实：保留现有 exposure、alpha、gamma/transfer、
depth clear/compare。若当前输出并非准确命名为 sRGB，不可为了文档整齐修改 gamma 数学。
RA-0 必须记录实际约定，RA-4 将其编码为类型/验证，禁止猜测或静默纠正画面。

SceneColor/SceneDepth 保持 transient；ViewportColor 保持跨帧 UI 可采样的 imported persistent
资源。输出拆为两类：

- `RenderOutputTexture`：UI 可读的 texture/extent/format/generation，生命周期受正式 output owner 管理。
- graph-local bindings：只在当前图有效；不存到 Editor 长期 UI model、create policy 或资源资产。

保持现有 Editor 的调用前置：成功 Extract 后，`EnsureViewportTextureRegistered` 已能取得
完整 persistent output 描述；不能把首次纹理分配推迟到 UI 注册之后。此后 scene BuildGraph
导入该资源并发布 graph binding，UI build 更新本帧描述符并声明采样依赖。

收拢现有零散 getters 时直接迁移调用方；不要只新加 struct wrapper 并保留旧 getters 为正式入口。
resize 依现有安全边界更新 generation；同帧 layout 与 acquire 尺寸不一致的处理沿用现有契约，
不得偷选另一个相机宽高比。

输出可绑定与内容已提交是两个事实，必须分开处理：

1. scene graph 成功建立后，本帧 persistent texture 可以交给
   `EditorProductUiHost::UpdateTextureForCurrentFrame`，随后建立 UI draw snapshots 和 sampled
   graph dependencies；此时 GPU 尚未提交。不能改成只给 UI 上一帧已提交的 texture。
2. texture/extent/format/generation 来自同一个 target owner 的完整记录；generation 只表示资源
   更换，不表示一次成功绘制。创建失败不能发布新记录，旧资源仍按实际 retirement 处理。
3. 只有 `EndFrame(submitted=true)` 才提交目标的 pending access/content 状态；false 清 pending。
   如需记录已提交内容 serial，同样只由 target owner 更新，Editor 不再维护第二份事实。
   resize 后的新纹理不得继承旧纹理的有效内容标记；abort 也不保证一定还有上一帧图片可用。
4. graph-local binding 只在本次 graph build/消费范围内有效；Reset/abort 后清除发布记录，
   不能把相同整数 resource index 当作跨图身份。不得缓存为下一帧可用输出。

View 请求明确指向 scene 输出。Editor 当前是 `editor.viewport`，并非同一 output set 中的
`editor.swapchain`；runtime 沿其现有 scene 输出 ID。camera aspect、CPU culling 和 scene targets
使用同一冻结 extent。presentation acquire 的目标/格式属于 graph 上下文，不写回 source 相机。
Swapchain 输出须与实际 acquired target 校验一致；不匹配走当前显式失败/abort，不在 BuildGraph
偷偷重算相机。ViewportTexture 的声明不依赖某个 swapchain 的尺寸/格式；产品是否能继续一帧
仍由既有 acquisition/事务政策决定，不能在迁移时自行改变窗口不可用的处理。

### 3.7 选中覆盖迁移

Editor 只提交本帧选中 SceneEntityIds 和现有 theme-derived outline config。
新增 `ObjectMaskRequest`（render-core 中的 ID 请求）与 `ObjectMaskBindings`（本图 selection
depth/class handles、frame/output identity、extent、validity）。这里的 mask depth 保留当前
轮廓的遮挡判断，不以二值贴图替代现有深度/分类表示。

现有 `EditorSelectionOutlinePass::BuildSelectionMask` 的 shader、PSO、绘制和资源声明迁到
Forward geometry 的 `IndexedObjectMaskPass`；输入是已准备的几何记录与请求，不经过 Editor。
`EditorSelectionOutlinePass` 留在 overlays，仅消费 mask/depth/display color 做原合成。
mask 的 vertex layout 属于当前 indexed 实现，不能作为公共 geometry 合同。

范围严格保持 StaticMesh/Opaque；alpha-test、transparent、skinned 的已选对象继续按现有政策
不产生轮廓，diagnostics 说明范围。空选择不生成 mask/composite GPU 工作。
不得基于未来 occlusion-culling 的 visible-only 列表设计合同；本轮采用当前 frustum 可见且
符合 authoring/coverage 的对象，保留现有遮挡轮廓行为。
任何失败均不发布半成品 mask/prepared draws，也不能消费上帧请求。

这是已有算法的 owner 迁移，不增加效果；无需等待 GPU-driven。相关 shader 内容可以保持，
但 mask 的文件/manifest 归属和诊断命名需体现 geometry，所有引用一起迁移。

### 3.8 接口形状与调用约束

以下是拟实现的签名形状，用来固定责任，不是可直接编译的头文件。`RenderViewRequest` 放在
render-runtime；传给 scene-renderer 的 CPU capture request 放在 scene-renderer，不能反向 include
runtime。两者不是完整字段复制：前者含产品输出政策，后者仅含本次 CPU capture 需要的相机/extent。

```cpp
// scene-renderer: concrete owner; no global lookup or generic service locator.
class RenderSceneSource {
  public:
    static auto Create(const RenderSceneSourceDesc& desc)
        -> Result<std::unique_ptr<RenderSceneSource>>;
    auto Capture(const RenderSceneCaptureRequest& request) -> Result<void>;
    auto ReadFrame(render::RenderFrameSerial serial) const
        -> Result<std::reference_wrapper<const RenderSceneFrame>>;
    void InvalidateFrame() noexcept;
};

// render-runtime: replaces the existing Extract overload in the same batch.
auto RenderRuntimeInstance::Extract(const render::RenderFrameSnapshot& snapshot,
                                   render::FrameContext& frameContext,
                                   RenderViewRequest request) -> Result<void>;
```

`RenderSceneCaptureRequest` 固定包含 serial、outputId、frameKind、render extent、camera input 和现有
environment fallback 值；最后一项用于 CPU 环境选择/引用解析，不用于 GPU 创建。
camera input 使用 `variant<EcsCameraRequest, ExternalCameraRequest>`，后者拥有 SceneCameraView
值；禁止 optional camera + useExternal 两个独立字段。创建期 source 的相机模式与请求必须相符，
ECS 模式要求 CameraSystem，external 模式不运行它。不要新增运行时相机模式切换功能。
`RenderViewRequest` 另外拥有当前 clear 和 ObjectMaskRequest；这些由 runtime 交给
pipeline 的 neutral frame controls，不能被 scene source 当作需要生成 GPU 资源的指令。
当前 Tonemap exposure 固定为 1.0，继续由现有后处理配置持有，不新加产品曝光/look 请求字段。

Editor 当前 `BuildPreviewEnvironmentOverride` 的 AssetId + drawSkybox=false 必须迁移。
产品配置保留这些默认值，每帧生成拥有副本的请求；取代一次 SetEnvironmentOverride 后永久存于
Forward 的隐式状态。source 先复制场景环境状态：有效 scene environment 优先；确实无环境时
才使用 fallback；多 active/null ref 等错误不得被 fallback 掩盖。选中环境的 CPU 解析归 source，
GPU IBL/sky 准备及无环境 inert GPU 表示归 Forward/residency。保留原错误分类和
allowed-no-environment 诊断；NoCamera 只意味着没有 geometry draws，不能因此跳过原来仍执行的
环境验证/准备。不能把这里的 fallback 扩展成新的环境混合或强制覆盖产品功能。

上述是最终形状。RA-2 引入 camera/extent/clear、现有环境 fallback 和 serial；ObjectMaskRequest 字段及
其 neutral control 输入在 RA-5 随真实 mask producer 一起加入。RA-2～RA-4 的 selection 继续
走尚未迁移的现有路径，RA-5 同批删除；不能提前加一个没有消费者的 mask 字段。

为保持一次输入提交，runtime 的 `Extract` 内完成：验证 active token/输入消费状态 →
校验请求与 snapshot/output → Capture →
将 neutral frame settings（serial/clear/ObjectMaskRequest）一次绑定到 pipeline controls →
调用原 Pipeline::Extract。此绑定是整帧值传递、有 serial 校验的 `SetFrameSettings`，取代零散
clear/selection setters；合法的新 BeginFrame、Extract 失败、EndFrame 和终止清理均失效。不得出现
“Editor 设置一次以后永久生效”的选择请求。图建造只读本帧 prepared settings。

EditorViewportController/Workbench 只构造本帧值，不再用 SetViewportRenderSize 修改 renderer。
layout 后解析尺寸 → 创建 snapshot/BeginFrame → 用该尺寸生成相机和完整请求 → Extract；
相同尺寸也必须每帧提交，删除 `lastAppliedRenderSize_` 对提交动作的抑制。已有 last-valid camera
size 可继续服务输入/picking，但不能作为 runtime 缺少本帧请求时的补值。
产品配置中的默认 clear 每帧复制，不能每帧清空 settings 后忘记原先只在 Create 设置一次的值。

`ReadFrame` 在 Capture 或 InvalidateFrame 后不能再持有旧引用；Graph callbacks 不能捕获它。
instance/source 销毁顺序由 `RenderRuntimeInstance` 私有成员与显式 Shutdown 保证；provider
create request 只读借用，不转移 source 所有权。现有低层 RenderExtractContext 不增加场景类型。

PostChain 采用静态 C++ composition：现有 Tonemap owner 负责 Prepare/Build/Retire，chain 负责
验证输入输出并组织调用。只为当前真实依赖建接口，不加 pass 类型中央 enum 或单注册者 registry。
未来增加第二 pass 时可以扩展内部 composition；本轮不能用任意 callback list 冒充插件合同。

没有空 `DeferredRenderPipeline`、`IGiProvider`、`IAtmosphere`、全域 `RenderFeature` 或
“所有 domain 统一继承 AddPass”基类。未来 Deferred 的 layout、MRT 和光照数据由其功能批次决定。

## 4. 文件与 owner 落点

新文件名为执行落点，执行者可为同一 owner 拆小 TU；不得改变表中职责。没有理由新建 engine 静态库。

| Owner | 现有迁移源 | 目标落点（新增除已存在项） | 最终允许持有 |
|---|---|---|---|
| 场景输入 | TraditionalGeometryBackend 的 scheduler/systems；SceneRenderer | `scene_renderer/render_scene_source.*`、`render_scene_frame.h`；改现有 scene_renderer/culling | CPU scene services、owning frame；无 GPU |
| runtime 装配 | runtime instance/provider request | `render_runtime/render_runtime_instance.*`、`render_view_request.h`、registry header | Scene source、selected pipeline、输入适配状态 |
| Forward composition | backend Tick/BuildFrameGraph | `pipelines/forward/forward_render_pipeline.*` 与 internal header | geometry/material/environment/post/target owner、transient pool |
| indexed geometry | draw lists/DrawForwardCommands/PSO、selection mask | `pipelines/forward/forward_geometry_pass.*`、`indexed_object_mask_pass.*` | prepared geometry、PSO；无 World、Window、tonemap |
| Forward 材质与 frame binding | ResolveForwardMaterial/Texture、frame UBO | `pipelines/forward/forward_material_bindings.*`、`forward_frame_uniforms.*` | 当前 layout/binding、支持政策；借用 residency |
| 环境与天空 | ResolveEnvironmentForFrame、sky shader/draw | `pipelines/forward/forward_environment.*`、`hdri_sky_pass.*` | 当前 HDRI/IBL 绑定及 sky PSO；借用 residency |
| 输出 target | ForwardFrameTargetManager | 保留该 owner，移出其 Tonemap 状态 | transient 声明、persistent output 与提交状态 |
| 后处理 | target manager 的 Tonemap、现有 tonemap_pass | `postprocess/post_chain.*` 与现有 `tonemap_pass.*` | Tonemap 资源及正式 retirement；无 Forward include |
| 覆盖与合成合同 | render_overlay.h 的 draw replay | `render_core/object_mask.h`、`render_image_semantics.h`；调整 render_overlay.h | neutral 请求/资源语义；无 vertex/index buffers |
| Editor overlay | selection outline | 保留 `overlays/editor_selection_outline.*` / analytic grid | theme config、合成 shader；无 geometry replay |

环境的可见 sky 与 illumination 在内部输入中明确分开，但只表达当前已有组合，不新增 UI/Scene
字段、第二环境资产选择或 Procedural。`EnvironmentResource` 仍含三组 cubemaps，BRDF LUT 独立。
Forward 专有 shader bindings 可以留在 Forward；未来 Deferred 可用同一 CPU 场景和资产合同，
不保证两条管线共享 PSO/layout，更不把 Forward 的 combined lighting pass 提升成通用接口。

共享 frame/material bind-group layout 由 Forward binding owner 唯一持有；geometry/sky PSO
只借用所需 layout/绑定值，不各造一份，也不反向借用完整 composition。创建按真实依赖排序：
layout 与设备资源 → residency/依赖该布局的领域资源 → 可发布 instance；失败逆序清理。
销毁先完成既有 drain/设备丢失 generation teardown，再撤销使用者，最后销毁被借用对象。
子 owner 不自行声称 GPU 已完成，不以 shared_ptr 环或全体持有同一 Impl 避免设计销毁顺序。

## 5. 生命周期、失败与持久化合同

### 5.1 帧输入状态

Application 的 RenderFrameLifecycle 仍是 token、submission、retirement 唯一权威。
runtime 新增的只是本帧输入消费状态，不复制一套 GPU lifecycle；source 只负责数据发布。
固定分工如下，不能靠“vector 非空”判断成功：

```text
runtime: 无 active inputs
           → AwaitingInputs(token, serial, output)
           → Consuming → Prepared / Failed
           → 无 active inputs（EndFrame / abort / terminal invalidation）
source: 未发布 → Capture 局部构造 → 发布完整 RenderSceneFrame(serial)
         ↑ Capture 失败、结束或终止清理均不保留可读帧
```

- BeginFrame 先验证正式 token 与 snapshot，且已有 instance BeginFrame 成功后才建立输入槽。
  输入槽保存 FrameToken 值及本次身份；每次 Extract 用已绑定 lifecycle 的 ValidateToken 校验，
  不能只比较 serial。非法/重复 BeginFrame 不得先清空一个仍合法的 active frame。
- Extract 在 AwaitingInputs 状态才可消费；任何世界更新、资源解析、GPU 操作之前检查 token、
  serial/output/extent 与 camera mode。前置条件拒绝不得修改世界或已准备帧。
  合法调用进入 Consuming 后失败则标 Failed 并清发布；本帧不隐式重试 Capture/Extract。
- BuildFrameGraph 只允许 Prepared 的相同帧；source Capture 失败时不得绕过 runtime 直接建图。
- source capture 用局部 owning 候选数据，成功后整体发布；新合法帧开始失效旧数据。
- external camera/request 在当前调用取值并消费；缺请求返回错误，不能复用上帧或世界中的 Editor camera。
- NoActiveCamera/空 scene 是合法 empty draw 状态，保持当前无 camera 时跳过 draw/material GPU 准备的行为。
- serial 不等、重复消费、结束后读取、同一 output 重复请求均显式报错。
- `RenderRuntimeInstance::Extract` capture 失败时不调用 pipeline Extract；pipeline GPU 准备失败时清掉
  prepared data，由已有 Application error/abort 路径结束该帧，不发布可用输出。
- pipeline 先销毁 controls，再销毁 instance，最后销毁 source；create 中途失败也保证借用不悬空。
  实现要核对实际字段销毁顺序，不能仅依赖这段文字。

所有产品收尾必须接入，不能仅在 EndFrame 清 source：

| 真实分支 | CPU 输入与发布记录 | GPU/目标状态 |
|---|---|---|
| Extract/Build/Execute 失败且未提交，普通 Abort 或 prepared-frame Abort | 现有 EndFrame(false) 路径清 source/settings/prepared/graph bindings | 按原未提交 rollback/cancel，不伪造完成 fence |
| ConfirmRenderFrameGpuSubmission 成功 | EndFrame(true) 后清输入；后续 Retire 不再次 EndFrame | 提交 pending target state，GPU 资源仍等待正式退休 |
| NotifySubmittedFrameDeviceLost / terminal teardown | 调用 runtime 新增的幂等 `InvalidateFrameInputs()`，包含 source、controls 的 CPU prepared/settings/graph 发布记录；不依赖 activeToken 分支 | 不调用 EndFrame(false) 冒充未提交，不提交 pending target state，不把 pipeline 恢复可用；走既有整代设备丢失清理 |
| Shutdown / 创建中途失败 | 撤销借用和输入；先执行正式 shutdown，再按 controls → instance → source 释放 | 按已证实的正常 drain 或 terminal teardown 路径销毁 |

`InvalidateFrameInputs()` 是 CPU 状态失效入口，不是新的 submit/retire/设备恢复入口。
runtime 与 Editor 两个 adapter 都核对上述分支；当前 Editor 的 device-loss 回调没有调用 EndFrame，
不能假设普通 abort 已覆盖。清理错误不得跳过后续必要的 CPU 失效，根因仍保留为主错误。

### 5.2 GPU 和图生命周期

CPU snapshot 的生命周期止于本帧 recording/清理边界；GPU lifetime 继续由 submission token 控制。
图 callback 不捕获可被下一次 Capture 改写的 source、ECS 引用或 mutable resource 对象。
可捕获本次 immutable prepared data，或 pipeline-owned frame storage，其复用必须由现有帧状态与
GPU/recording 合同证明安全。禁止假设 frame slot index 就是完成证明。

不得给 frame buffer/descriptor 更新引入新的跨帧写覆盖；如迁移时发现现有复用缺少证据，记录
具体资源、producer/consumer 和 in-flight 场景，先修 owner 内生命周期或报告，不能扩大为新 allocator。
所有清理保留 root error 与 related cleanup error；无异常时空列表不是失败，但必需 shader/
material/asset/布局缺失必须报错。已提交 work 不走 unsubmitted rollback。

### 5.3 持久化与产品行为

不变更 `.ductmeta`、AssetId、`.ductmat`、`.ductmesh`、`.ductenv`、shader package schema。
现有资源缺失分类、显式 optional-texture fallback、无环境政策与诊断含义保留。
不得把本轮 snapshot serial 当作 asset revision，不造 RenderStack hash 或可保存 FG handle。
`bootstrapSampleScene` 当前仅有测试消费者的部分迁入 `tests/shared/` fixture（lab 若有使用自行提供
sample owner），从正式 runtime/provider/Forward options 删除；不能在 renderer 内创建/销毁用户世界实体。
若接手时发现默认产品路径实际依赖 bootstrap，记录入口并暂停该删除，交规划者裁决归属。

## 6. 实施顺序与每批验收

顺序固定：`RA-0 → RA-1 → RA-2 → RA-3 → RA-4 → RA-5 → RA-6 → RA-7`。
每批是实现与自测检查点，不要求另找模型批准。用户授权执行整份计划后，达到本批退出标准即可
继续下一批；遇到 §10 的实质冲突才暂停相关工作。最终审查集中在 RA-7 交付之后。
批内可以有短暂不编译的编辑过程；批末不能留两套正式入口、空接线或失败测试。

### RA-0：固定基线与回归输入

**改动范围**：证据与必要的现有测试捕获能力，不修改渲染组织或算法。

1. 记录 branch、HEAD、dirty/untracked、build preset/backend/driver；不得 reset/clean 用户改动。
2. 读取本计划、AGENTS、对应 module docs、CMake，按 §8 发现真实 targets/cases，保存 JSON。
3. 跑当前 CPU 相关 tests 与 GPU gate，保存退出码及失败项。现有失败记录为 baseline，不能算迁移成功。
4. 固定真实资产版本、相机、extent、曝光、time/seed、shader package；保存本机 Vulkan/D3D12
   产品 Forward actual 图与 metadata；existing golden 不一定是前后完整图像比较，必须确认。
5. 核实 shader/输出的颜色、alpha、depth、透明顺序和选中 coverage，记录当前值。
6. 记录 Editor 正式 Workspace 的初始人工参考：正常场景、空场景、选中/遮挡轮廓、grid、resize。
   自动捕获可先做；执行者不能代填用户视觉验收。

**退出**：有可复用基线、每个必需 target 非零 cases、颜色/深度事实明确。若只有 harness 冒烟而无
真实输出，补进现有 GPU test 的 capture 场景；不建新 renderer。硬 gate 环境失败不算通过。

### RA-1：CPU 提取与 GPU 准备拆分

**修改源**：`scene_renderer/scene_renderer.*`、culling/render_item_batch、Forward 的
ResolveForwardMaterial/Texture/BuildForwardDrawCommands、render-assets/residency、相关单测。

1. 将 SceneRenderer 的 mesh/material CPU 引用解析与 item 构造保留；删除 residency 成员/构造参数，
   移走 GetOrUpload、PBR fallback 和 GPU metrics 采样。
2. 将现有上传/贴图默认资源准备集中在 pipeline material/geometry 准备路径，消除原提取和 draw
   conversion 的重复准备。仍由原一个 residency transaction 包住全部资源准备。
3. 拆分 §3.5 的三个 material 校验职责，迁移直接低层调用 tests；不放松缺资产或 double-sided 拒绝。
4. GPU diagnostics 由 pipeline 记录并与 CPU extraction diagnostics 组合，不留虚假的全零成功计数。
5. 删除 SceneRenderer 对 render_residency 的实际依赖；更新 CMake/source_group 与 module docs。

**新增/迁移断言**：CPU 提取不触发 RHI；相同输入 item 身份/矩阵/ranges/顺序相同；错误材质/贴图
仍失败；缺省贴图相同；同一准备批一次提交；任一上传失败不发布 prepared draws。
**退出**：既有 Forward 产品路径已消费新 CPU 提取；CPU tests + 定向真实模型 GPU 回归通过。

### RA-2：Scene source 与 View 输入收口

**修改源**：runtime instance/registry/provider、Forward create context/Tick、scene systems、
EditorRenderPath、SceneRenderPathAdapter、viewport controller 的相关接口。

1. 增加 §3.1 的 source/frame 与 §3.2 的输入分组；把 scene scheduler/camera/light/environment
   capture 从 backend 移到 source。runtime 先创建 source，再带只读引用创建 provider instance。
   产品先验证 setup，再按 §3.2 传递真实 capabilities；Editor 创建顺序同批调整。
2. runtime 接收具名 `RenderViewRequest`。将尺寸、camera、clear 等 current-frame 值一起封闭，
   从 runtime/Forward controls 移除已被请求取代的 per-frame setter；迁移 Editor/runtime 全部调用者。
3. source 按 §3.4 顺序准备；Forward::Extract 从 `ReadFrame(context.snapshot.serial)` 读值。
4. 将 CPU culling 改成 view-local；搬迁/删除 product-path renderer scratch 单例和重复更新。
   不改变 CPU AABB/frustum 算法；保留 NoActiveCamera 和当前可选资源分类。
5. 移出测试 sample bootstrap；Forward 不再借用 World/SceneWorld/CameraSystem/JobSystem/Window。
6. 执行 create rollback、shutdown 顺序和所有权测试；从 graph callbacks 搜索并消除 World 访问。
7. 同批实现 §5.1 的输入消费前置校验和全部失效路径，迁移 Editor 默认 clear/environment fallback。
   不把 source 清理、错误路径或重复调用约束留给 RA-7 补救。

**断言**：external camera 每帧必需；两次不同 view 不串帧；失败 Capture 无部分发布；source 数据
独立于后续 ECS transform 修改；错 serial 拒绝；no camera 不因未使用材质报新错误；创建半途失败
不悬空；一个产品 Extract 只更新一次 transforms；runtime target 不依赖 Forward。
还必须覆盖：Extract-before-Begin/过期 token/重复 Extract 均无世界更新或上传；device-loss 后
ReadFrame/settings 不可读；连续同尺寸两帧均有请求；ECS aspect 与 external aspect 各取当前尺寸；
Editor 默认灰底/IBL 不画天空、有效 scene environment 优先、错误环境不被 fallback 掩盖；
capability report 完整传到 recording provider，setup 验证失败不创建 scene instance。
**退出**：两个默认产品 adapter 全接通；旧 scene-driven backend Tick 入口删除。此批是最大合同迁移，
不能留“下一批再改真正调用方”。

### RA-3：Forward composition 与领域 owner

**修改源**：TraditionalGeometryBackend 全部剩余内容、forward pipeline/internal、frame uniform
与 shader/binding consumers；必要 CMake/tests。

1. 按 §4 提取 geometry、material bindings、environment、HDRI sky owners；不把 Impl 指针传给子模块。
2. 将 Begin/Prepare/Build/End 的 orchestration 放回 ForwardRenderPipelineInstance；保留
   `ForwardPipelineFrameState` 为 lifecycle 事实，子 owner 只维护自己需要的资源状态。
3. frame UBO 布局移至 ForwardFrameUniforms，保持 192-byte/offset/字节结果，迁移 integration fixtures。
4. sky 可见性与 IBL 使用在 prepared environment 中分别命名；保持现有组合与 shader 数学。
5. PSO/shader/descriptor teardown 归各 owner，统一经过原 GPU retirement；失败 creation 用 RAII 清理。
6. 剩余 graph assembly 移回 Pipeline。彻底删除 `traditional_geometry_backend.*`、对应 CMake、
   friend/sample helpers、旧说明与测试命名；不得更名为另一个全能 Backend 或 common Impl。

**断言**：原 opaque/mask/blend 排序与 state；sky/IBL/无环境结果；绑定布局；submission/abort/recreate。
**退出**：源码中旧类型零引用；geometry 不控制 camera/world/output/tonemap；全链实际输出保持。

### RA-4：Typed semantics、PostChain 与输出

**修改源**：frame target manager、postprocess、render-core overlay frame contract、runtime 输出
接口、Editor/runtime consumers。

1. 由 RA-0 记录固定现有 scene color/display color/depth metadata，用具名类型和验证消除混用。
2. 分开 persistent `RenderOutputTexture` 与 graph-local bindings；保留当前 output identity 与 generation。
3. Tonemap 生命周期与 AddTonemapPass 从 target manager 迁入 `PostChain`；target 不接受 Tonemap bytecode。
4. Pipeline 按 §3.6 装配现有 pass；物理化后绑定真实 SceneColor，禁止以未 physicalize handle
   提前写 descriptor。处理格式/尺寸变化、abort、empty graph 的真实分支。
5. 迁移 overlay 资源读取和 Editor 输出 getters，删除旧正式接口；不增加 effects 或 UI 开关。

**断言**：缺必需 semantic、错 frame/output、错误颜色域、格式/采样不匹配明确失败；
Tonemap 在 chain 内只执行一次；resize 后输入绑定正确；本帧 UI 在提交前绑定本帧 texture，
只有成功提交更新目标状态；abort/resize 不继承不存在的旧内容；
graph Reset 不销毁 persistent texture；两后端 actual 图与 RA-0 比较。
single-/multi-viewport UI 都保留 sampled graph dependency；scene extent 与 presentation extent
不混用。对当前 unconditional primary-target 依赖先记录 RA-0 行为，再按 §3.6 收回产品 acquisition
边界，不能擅自承诺主窗口不可用时继续渲染的新行为，也不能继续由 offscreen target 偷查 Window。
**退出**：PostChain 由真实 Tonemap 消费，target owner 不再管理 Tonemap，UI 颜色/overlay 不回归。

### RA-5：Geometry-owned ObjectMask

**修改源**：render_core/render_overlay、selection outline、Forward geometry、runtime controls、
EditorRenderPath、selection shaders/package references、相关 tests。

1. 增加请求与 typed mask bindings。Editor 在 Extract 前提交拥有副本的 selected IDs；空请求显式表达。
2. 将现有 mask shader/PSO/draw 从 outline 搬至 IndexedObjectMaskPass；prepared geometry 内选取
   当前受支持对象。保持原选中深度、分类、遮挡与 thickness/bias 算法。
3. Forward 图装配先生成 mask，再让 outline composite 消费；overlay API 不拿 buffer handles。
4. 删除 GetOverlayMeshDraws、RenderOverlayMeshDraw、SelectEditorSelectionOverlayDraws、
   FrameDraws 及所有 adapter/fixture 使用；所需 diagnostics 改为 request/coverage counts。
5. mask 生产、合成和 FrameGraph access 每个有独立失败测试；失败 Extract/Build 后不得遗留请求。

**断言**：空选择零 pass；opaque static 有原轮廓；遮挡色一致；不支持的对象维持原范围；
请求复制后调用者可修改原 vector；错帧 mask 拒绝；resize/failed upload/failed submit 无旧选择泄漏。
**退出**：Editor 不再拿几何 GPU buffers；outline 不再画 mesh；GPU 图像回归通过。

### RA-6：公共边界与 Deferred 接入审计

**修改范围**：本轮接口的剩余消费者、dependency checks、测试、当前 module 文档；不新增 Deferred。

1. 对 runtime provider create request、controls、outputs 逐字段审计：每个字段归 creation policy、
   scene source、frame view、pipeline/device、graph output 五类之一，删除重复 state。
2. 保留必要 neutral lifecycle/physicalization 服务；不要为减少代码把 controls adapter 换成无类型回调。
   产品只消费 `RenderRuntimePipelineControls`；保留 provider 内负责类型转换的
   `ForwardRuntimeControlAdapter`，`ForwardRuntimeControls` 收在 Forward internal header。
   Forward 不反向依赖 runtime，runtime 不 dynamic_cast 到 Forward；该内部接线不是第二套产品 API。
3. 强化现有 include-boundary checker，禁止 runtime 依赖具体 pipeline、scene-renderer CPU source
   依赖 GPU owners、Forward geometry 依赖 ECS/Window、postprocess/overlay 依赖 Forward。
4. 写一份计划内验收表（§9），逐项解释未来 Deferred 如何取 Scene/View、建立 G-buffer、自己的
   lighting/透明阶段、复用输出语义。禁止写生产 Deferred stub、G-buffer shader 或假 feature flag。
5. 可在现有 runtime contract tests 使用中性 recording provider 证明输入/输出和 lifecycle 可替换；
   只算接口证据，不能算第二真实渲染器，也不能据此开放 stable SDK/registry。
   替换性测试覆盖 create report/只读 source、帧输入顺序、输出身份和错误传播；不只断言注册成功。
6. 对 §4 中迁移文件扫描过程词、旧类型、逆向 include、TODO 实现洞和 unused APIs；删除当前残留。

**退出**：§9 全部有 source/test 证据；没有通用层对 Forward pass 顺序或 attachment 数量的假设。
若发现 Deferred 实际需要新的 RHI 能力，记录未来 capability，不实现、不承诺当前硬件支持。

### RA-7：整体回归与交付审查

1. 执行 §8 最终构建、CPU、strict GPU、Linux portability、archmap/include gates。
2. actual 与 RA-0 同机同后端固定输入比较，保存实际/基线/diff/metadata；不重录基线掩盖差异。
3. 正式 Editor 人工检查 empty/populated scene、相机、grid、opaque selection/遮挡、resize、
   scene reload 和既有浮动窗口继续显示。保存用户实际确认项，不能用 lab 顶替。
4. 更新相关 architecture front-matter、CODEBASE_REALITY、需要变化的 IMPLEMENTATION_STATUS；
   仅写本轮真实完成能力，不把算法 future 项标 implemented。
5. 填完 §11 交接包；停在“实现完成待独立复核”。不 merge、不清理共享 worktree、不自动启动 RF 功能。

## 7. CMake / 文档的执行清单

- 复用 `duct_scene_renderer`，PUBLIC 增加所需 `duct_render_core` 合同依赖；移除实际已无调用的
  PRIVATE `duct_render_residency`。CameraSystem 调度需要 `duct_camera` 时在 source owner 声明。
- `duct_render_runtime` 对 `duct_scene_renderer` 增加显式依赖，具体 PUBLIC/PRIVATE 由公开头
  是否暴露该类型确定；头文件自包含。禁止新增 Forward 依赖。
- `duct_render_pipeline_forward` 删除不再使用的 ECS/jobs/camera/platform 直接依赖，保留真实
  scene-renderer、residency、postprocess 等依赖。不要因为传递链接还能编译而不声明直接依赖。
- `duct_render_core` 不添加 Scene/ECS/resource/GpuRuntime 依赖；只容纳中性图/请求合同。
- 已存在的 frame-graph 依赖声明若与模块 front-matter 不一致，按实际依赖校正；不手改生成文件。
- source_group、unit/integration fixtures 与 target link 同步迁移；不新建空聚合测试满足目标名。
- 更新 `03c-rendering-scene.md`、`03i-render-core.md`、`03j-render-runtime.md`、
  `03k-render-pipeline-forward.md` 及通过 archmap 查到的 post-processing/residency/overlay 模块文档。
- SVG 按“当前迁移/未来能力”表达；未来 RF specs 仍是后续功能资料，不是本轮执行依赖。
- accepted ADR 不编辑。上述分工在 ADR-0002/0004 内实现；若执行发现必须改变其硬合同，停止报告。

## 8. 验证目标、命令与证据

### 8.1 当前核实存在的目标

| 组 | CMake 中已存在的 target | 主要批次 |
|---|---|---|
| 公共合同 | `duct_test_render_core`、`duct_test_render_runtime`、`duct_test_forward_pipeline` | 所有 |
| CPU scene | `duct_test_scene_renderer_unit`、`duct_test_scene_renderer_visibility`、`duct_test_render_item_batch`、`duct_test_culling_system` | RA-1/2 |
| scene inputs/binding | `duct_test_render_camera_system`、`duct_test_render_lighting_system`、`duct_test_render_environment_system`、`duct_test_scene_frame_uniforms` | RA-2/3 |
| assets/GPU preparation | `duct_test_material`、`duct_test_shader`、`duct_test_render_residency_unit` | RA-1/3 |
| post/overlay | `duct_test_postprocess`、`duct_test_analytic_grid_overlay`、`duct_test_editor_selection_outline` | RA-4/5 |
| application/editor | `duct_test_application_render_path`、`duct_test_editor_viewport_camera`、`duct_test_editor_viewport_picker`、`duct_test_editor_viewport_input_router` | RA-2/5/7 |
| Vulkan product | `duct_test_forward_transparency`、`duct_test_gpu_real_model_e2e`、`duct_test_forward_real_model_golden`、`duct_test_scene_renderer_integration`、`duct_test_scene_renderer_e2e` | RA-0/1/3/4/5/7 |
| D3D12 product | `duct_test_d3d12_forward_pipeline`、`duct_test_d3d12_real_model_e2e` | 同上 |

targets 不等于 CTest 名称。聚合目标 `duct_test_scene_renderer` / `duct_test_render_residency`
不能代替对应实际 test targets。`duct_test_scene_frame_uniforms` 随 owner 迁移可改为
`duct_test_forward_frame_uniforms`，必须同批更新 CMake/发现清单，不保留空 alias target。
新测试优先加入上述有真实实现的 suite；表中未覆盖的新增行为必须补 case。

### 8.2 PowerShell 执行方式

工作目录必须是接手时确认的 checkout。构建不得并发运行两份 Ninja。

```powershell
git status --short
git rev-parse HEAD
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_render_core duct_test_render_runtime duct_test_forward_pipeline
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --show-only=json-v1
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R '^duct_test_render_runtime(::|$)'
```

上面是命令形状，不是只测 runtime 就算完成。每批按 §8.1 构建/运行所有受影响 target；保存
CTest JSON 并逐目标确认至少一个 case。若一条 OR regex 只命中其中一组，其余组仍不算验证。
执行者在 RA-0 从 JSON 固定实际 case 清单；后续每批比较新增/删除的 case 与理由。

最终全量：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja-gpu-assets
.\tools\run_with_watchdog.ps1 -IdleTimeoutSeconds 600 -TimeoutSeconds 1800 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu
.\tools\run_with_watchdog.ps1 -- python tools/ci/run_gpu_rendering_gate.py --preset debug-gpu --manifest tools/ci/rendering_gpu_gate_manifest.json --strict-no-skips
.\tools\run_with_watchdog.ps1 -- .\tools\run_wsl_linux_verification.ps1 -Compiler both
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
python -m pytest tools/archmap/tests
git diff --check
```

archmap 未安装 console script 时使用 `python -m archmap.cli`；先按工具实际包装环境配置，不能
伪造命令通过。修改 include checker 时运行其真实 Python tests。GPU/WSL 环境不可用需报告具体原因，
不得以 CPU mock、skip 或旧 CI 代替；可以完成不依赖该环境的工作，但最终保持未验收。

### 8.3 图像与性能判定

同后端、同驱动、同 scene/assets/shaders/config、同 extent/camera/time 比较迁移前后图像。
优先逐像素一致；若已有 fixture 的确定性噪声要求容差，RA-0 在修改前测定并记录，不能事后放宽。
新差异先查 pass/load/store、颜色、alpha、排序、相机和绑定；非确定性无法解释就停下报告。

记录 CPU capture/preparation/build 与 GPU 时间、draw/pass/upload-submit 数、persistent/transient
峰值。在相同内容下 pass/draw/upload-submit 数不得因拆模块无故增加；抽样 CPU/GPU 时间显著
变化须复测并定位。性能噪声不编造硬阈值，不为满足计划新加 benchmark 产品功能。
现有工具未提供的 GPU timestamp/内存峰值明确记“未测量”和原因，不以 CPU wall time 冒充
GPU 时间，不为补一栏数据引入 profiler/新 RHI 功能。一次 residency transaction 不代表本帧只有
一次 GPU upload：当前 frame UBO 另有 UploadBuffer/ConsumeUpload，按类别对比实际提交次数。
graph 图和 mock 证明声明/错误合同，真实 GPU 图像证明渲染，用户操作证明人工体验；三者分列。

## 9. 最终架构验收表（Deferred 为设计检查场景）

| 必须能回答的问题 | 合格证据 | 不合格做法 |
|---|---|---|
| 谁更新世界并准备 CPU 场景？ | runtime-owned scene source 的真实入口和一次调用测试 | Forward 内部 scheduler 换名 |
| 新 Pipeline 怎样获得相机/场景？ | 同一 typed source/frame + View request，按 serial 校验 | 复制 Tick、偷读 Editor/World |
| Deferred 能否自己建立 G-buffer 和 lighting 顺序？ | BuildGraph 由所选 pipeline 决定 attachments/pass，公共层只要求输出/生命周期 | 公共阶段枚举强制 scene_color=完整 PBR |
| Deferred 需要复制哪些东西？ | 只需其实际 geometry/material pass bindings 与算法；复用 scene input、资源身份和基础服务 | 复制 ECS 调度、资产扫描、窗口处理 |
| Post/overlay 是否读取 Forward 私有目标？ | typed current graph semantics 和 optional output contract | `dynamic_cast<Forward...>` / private target accessor |
| 描边是谁生产覆盖？ | Geometry mask producer；Editor 仅 ID；outline 仅合成 | Editor 获得 VB/IB 再重放 |
| GI/阴影等没实现时是什么状态？ | 未实现，现有 IBL 仍工作；没有假 registry/flags | 用 Disabled/mock 声称已支持 |
| 谁拥有 persistent GPU 对象？ | owner + real retirement token 路径/负测 | FrameGraph Reset 顺带释放一切 |
| snapshot 到底保证什么？ | owning CPU 数据、帧内资源引用规则、错帧/失败测试 | 复制 span 后称跨线程安全 |
| 当前是否支持 Deferred？ | 明确尚未实现，仅完成接入边界整理 | recording provider/test double 被称为 Deferred renderer |

## 10. 执行者权限与停止条件

可自行决定：同一 owner 内的局部命名/小函数拆分、容器 reserve、include/编译修复、既有 suite 的
fixture 组织、事实未变的路径/行号校正。可连续完成已授权的全部 RA 批次，不逐批制造审批。
不因最终有人复核而省略执行者自测。

以下情况暂停依赖它的步骤，给规划者“当前证据、冲突合同、最小两个选项、已保留改动”报告：

1. 必须改持久 schema、产品行为、UI、世界身份或外部 shader contract 才能继续。
2. 需要实现新的算法/Deferred/RHI capability、扩大 selection coverage 或建新的 global registry。
3. source/图 callback 需要跨线程持有可变资源，或想移动 Application submit/present owner。
4. 计划的所有权导致真实依赖环；禁止 forward declaration/void pointer 偷渡逆向语义依赖。
5. baseline 与计划相比已被其他任务改动，且影响同一 owner/帧顺序；不得覆盖他人修改。
6. 新旧图像差异、GPU lifetime 错误、重复更新/上传不能在现有合同内解释修复。
7. 发现本计划列为测试专用/renderer scratch 的概念仍有默认产品消费者，需要不同长期归属。

环境/工具失败先诊断一次实际原因，翻译错误 shell 语法或纠正命令；不是立即请求改目标。
长构建用 watchdog，LNK1168 先核对锁定 PID/path，不自动结束用户 Editor。
不修改 AGENTS/OVR 放宽约束，不开多代理、不换模型、不创建新任务；这些由用户指定。

## 11. 交接包与审查入口

2026-09 的 RA 执行日志和定向修复日志已移出活跃计划。它们记录当次跑过什么，不是现行合同。现行渲染合同是本文、ADR-0002、ADR-0003、ADR-0004 和架构文档。不要再在 `docs/plans/` 写第二份实现日志。

当时的交接要求是：开头注明关联计划和状态，并包含：

- 原基线、接手 HEAD/branch、最终 HEAD 与完整 dirty diff；没有 commit 时记录 diff 文件路径和 hash。
- 每批完成表：本批真实改动、删除清单、验证命令/退出码/日志路径、未运行项、下一批前置。
- §4 每个 owner 的最终文件/类型/调用者，真实产品创建→Extract→Build→submit/abort→shutdown 路径。
- §9 逐项证据，尤其 source lifetime、材质校验三层、geometry mask、post/output 分离。
- 当前 target/case JSON、GPU actual/baseline/diff/metadata、性能记录、人工验收状态。
- 所有计划偏差和理由；未闭合项不能藏在“完成”标题后面。

自测通过后交原规划/审查者独立过目。审查者核对合同、入口、ownership、invalid states、失败行为、
实际证据和删除足迹；不只看文件尺寸和 tests 是否绿。用户确认人工视觉后才可记“整体验收完成”。
提交、合并、删除 worktree 需遵循届时用户授权，不因本计划自动执行。

## 12. 后续功能资料与本轮边界

RF-12 shipping cook、RF-13 后续 effects/temporal、RF-14 新 lighting/shadow、RF-15 GPU-driven、
RF-16 Mesh Shader、RF-17 高级扩展、RF-18 新工具面保留为未来资料。它们需要用户另行启动，
并以完成后的真实架构重新核对；编号不表示本轮依赖。
RF-19 中当前已经要求的真实 GPU/golden/失败证据 gate 继续适用；不借重构启动整个未来 tooling 项目。
Asset Browser 仍沿自己的计划推进；共同资源身份和 publication 合同不变。

本轮完成的含义只有一个：**现在的渲染器已按目标职责实际运行，未来算法有正确落点。**

## 13. 计划复审记录与执行时重点复核

以下是对本计划再次沿源码检查后确认的缺口，均已修入正文和批次断言。严重度针对原计划
可能造成的执行结果，不代表现有引擎已经发生对应故障。表格是审查索引，不是另一套实现合同。

| 严重度 | 原计划缺口与影响 | 当前代码证据（符号定位） | 已固定的纠正与验证 |
|---|---|---|---|
| P1 | Capture 移到 Pipeline 前，却没将输入合法性验证同步前移；错误调用可先修改 World | `render_runtime_instance.cpp::Extract` 当前只是转发；`forward_render_pipeline.cpp::Extract` 在 backend Tick 前检查 BeginExtract | §5.1 runtime 输入消费门槛；RA-2 检查非法 token/重复 Extract 零世界更新、零上传 |
| P1 | 只靠 EndFrame 失效输入，漏掉 terminal device-loss 分支 | `editor_render_path.cpp::NotifySubmittedFrameDeviceLost` 直接清 activeToken，不调用 EndFrame；正常 Confirm 才 EndFrame(true) | §5.1 分支表与 CPU-only InvalidateFrameInputs；不伪造未提交/退休 |
| P1 | “未提交输出不能有效”没有区分绑定与内容，会破坏同帧 UI 采样 | `editor_render_path.cpp::BuildFrameGraph` 在 UI snapshots 前 UpdateTextureForCurrentFrame；`forward_frame_target_manager.cpp::EndFrame` 才提交 pending state | §3.6 区分 persistent 绑定、graph binding、提交状态；RA-4 测 resize/abort/两个 UI 路径 |
| P1 | 输入迁移漏了默认环境和一次性 clear 配置，容易造成灰底/IBL 丢失或错误环境被覆盖 | `EditorRenderPath::Create` 一次 SetClearColor/SetEnvironmentOverride；`ResolveEnvironmentForFrame` 的 scene/error/fallback 优先顺序 | §3.8 显式每帧值与优先级；RA-2 保留已有画面及错误分类 |
| P2 | View 合同未处理原“相同尺寸不再设置”的缓存，也未明确 ECS aspect 输入 | `EditorViewportController::ApplyViewportRenderSize` 的 lastAppliedRenderSize_ early return；backend Tick 写 SceneViewport | §3.4/3.8 固定每帧请求和相机来源；连续同尺寸、不同 aspect 回归 |
| P2 | capability report 写在类型表中，但实际没有来源，Editor 先创建后验证 | `RenderRuntimeInstance::Create` 的 capabilities={}；两个产品 Create 的不同顺序 | §3.2/RA-2 验证前移并原样传递，测试失败不创建、报告不丢失 |
| P2 | resource handle 被称为资源版本，且材质校验迁移未要求覆盖 cache hit，易把缓存当合法性依据 | `resource_handle.h` 仅 index/generation；residency 的 GetOrUploadMaterial/CreateExplicitMaterialEntry 先返回 cache 再验证 | §3.3 明确帧内引用限制；§3.5 先验证本帧政策、再查询缓存，覆盖两个入口 |

另将共享 layout/PSO 的借用与逆序销毁、Forward 内部 controls 的唯一公开边界、现有 frame UBO
独立上传计数写明确，避免执行者自行拼接 owner 或误设验收条件。

未来扩展审查结论：保留 scene source → 所选 Pipeline → typed output 的方向；不提前统一
Forward 与 Deferred 的 PSO、MRT 数量或光照 pass。Deferred 尚未实现，RHI/算法可行性留在其
实际功能任务核实。当前不能以本次文档自审替代 RA-0 基线、执行后的独立代码审查或人工验收。
