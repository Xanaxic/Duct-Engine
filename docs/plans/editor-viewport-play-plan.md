# Editor 多视图与 Play Mode 计划

> Status: planned（2026-10-07 立项）。MV1 → MV2 → MV3 → P1 顺序执行，每批交付并验收后再开下一批。
> 角色：评审写计划与提示词并验收；执行者写代码；用户提交与人工验收。
> 本文件记录目标、裁定、依赖与验收；逐批执行细节由任务消息给出，不在此追加工具输出。

## 1. 目标

1. Viewport 支持固定布局预设 1 / 2 横 / 2 竖 / 3 / 4，每个视图可选透视或 Top / Front / Side 正交。
2. 每个视图可选 Lit 或 Wireframe 渲染模式，为后续 Hammer 式建模准备正交 + 线框工作方式。
3. Play Mode 在 Viewport 内运行，不开新窗口；编辑世界在 Play 期间不被修改。
4. 物理等玩法功能在 P1 之后接入，不属于本计划。

## 2. 用户裁定

| # | 裁定 |
|---|------|
| U1 | 布局只做固定预设，不做任意拆分 / 拖拽合并 |
| U2 | Play 在 Viewport 内运行；独立 Play 窗口不做，留作以后可选项 |
| U3 | 采用克隆 Play 世界（PIE 式）：进入时复制编辑世界，Stop 直接丢弃，不做"原地运行 + 恢复快照" |
| U4 | 非 active 视图在 Play 期间显示 Play 世界，用各自编辑相机 |
| U5 | 正交视图支持线框模式（Hammer / Unreal 式） |
| U6 | Simulate 与 Play 共用克隆世界会话（Unreal SIE 式）：Simulate 全部视图用编辑相机、不捕获输入；Play 生效即捕获，无游戏相机时用会话观察相机，Stop 后恢复编辑机位；Esc 停止、Shift+F1 释放、点击当前画面重新捕获。两种会话都禁用编辑命令和 gizmo，Play 当前视口不画 grid／描边；Toolbar 为 Play／Simulate 两个切换按钮 |
| U7 | 编辑器中编辑世界任何时候不跑 fixed-step 模拟；runtime-app 主世界照常模拟 |
| U8 | Play 世界及其模拟由 Application 拥有；game loop 仍是唯一 fixed-step 驱动，编辑器只请求开始 / 结束会话 |

## 3. 立项时已核实的现状

以源码为准；实施前执行者再核对一次，有出入先报告。

| 事实 | 位置 |
|------|------|
| `render_runtime::Instance::Extract` 每帧只接收一个 `ViewRequest`，内部单个 `activeOutputSet_` | `engine/rendering/render_runtime/render_runtime_instance.h` |
| Forward `FrameTargets` 只有一张持久 `viewportColor_` 与一份 offscreen 尺寸 | `engine/rendering/pipelines/forward/forward_frame_target_manager.h` |
| residency 与 transient pool 由 Forward `PipelineInstance` 拥有 | `forward_render_pipeline_internal.h` |
| `RenderSceneSource` 以 frame serial 发布单个 `RenderSceneFrame`；世界在 `RenderSceneSourceDesc` 创建时绑定 | `engine/rendering/scene_renderer/render_scene_source.h` |
| RHI `GraphicsPipelineDesc` 无光栅状态（无 fill / cull mode） | `engine/rendering/rhi/rhi_pipeline.h` |
| 编辑相机只有位置 / yaw / pitch / 水平 FOV，无正交 | `engine/ui/editor_framework/editor_viewport_camera_tuning.h` |
| `ViewportController` 是单相机、单 pane 状态 | `editor-app/app/workbench/viewport/editor_viewport_controller.h` |
| Scene viewport surface 已有未接通骨架：`LayoutMode{Single, Quad}`、4 个 cell、`SceneViewportView{Perspective, Top, Front, Side}`、`SetLayoutIntent` / `SelectCellIntent`；产品路径 `layoutControl = false` | `engine/ui/editor_surfaces/editor_scene_viewport_surface.h`、`editor-app/app/product/projection/editor_scene_projector.h` |
| `AnalyticGridConfig` 只有 `planeY` | `engine/rendering/overlays/analytic_grid_overlay.h` |
| `CameraComponent` 已有 Perspective / Orthographic（游戏相机） | `engine/camera/camera_component.h` |
| `SimulationDomain(World&)` 绑定单个 ECS World，`Step(dt, tick)` 驱动 | `engine/ecs/simulation_domain.h` |
| `scene::World` 有 `CaptureSubtree` / `RestoreSubtree` / `RestoreSubtreeWithIds` | `engine/scene/scene_world.h` |
| workspace 持久化 schema 为 v4，旧 schema 不迁移 | `editor-app/app/workspace/editor_workspace_codec.cpp` |

## 4. 统一视图模型

四批共用一个模型，每批只填自己那部分：

```text
ViewportView {
    id            // 稳定视图槽位，决定 OutputId
    projection    // Perspective | Top | Front | Side          (MV2)
    camera        // 每视图编辑相机；Play 时 active 视图改用游戏相机 (MV2 / P1)
    renderMode    // Lit | Wireframe                           (MV3)
    world         // Edit | Play                               (P1)
}
ViewportLayout { preset, views[1..4], activeView }
```

不为后续批次提前加空字段；字段在对应批次加入。

## 5. 分批

### MV1 — 渲染层多视图

状态：已完成（`27ff1069`）。网格配置由 `AnalyticGridPass` 按 OutputId 持有；真实 GPU 双 view readback 已构建未运行，随 MV2 执行。

一个 `render_runtime::Instance` 每帧接收 N 个 view，编辑器产品路径仍只传 1 个，行为不变。

- 共享且每帧一次：residency、upload transaction、shader / PSO、overlay pipeline、世界变换。
- 每 view 独立：OutputId、相机、extent、clear、hidden 集合、object mask、剔除、持久 ViewportColor（按 OutputId）。
- 所有 view 进同一 FrameGraph、一次提交；任一 view 失败走现有整帧 abort，不做部分提交。
- 消失的 view 经 gpu_runtime 退休其 ViewportColor。
- 单 view API 直接替换为多 view，调用方（Application、EditorRenderPath、labs、tests）同步改，不保留兼容重载。
- 世界仍由 SourceDesc 绑定；按 view 指定世界属于 P1。

验收：双 view 不同相机 / 尺寸各自出图且 upload 只发生一次；去掉 view 后纹理被退休；第二 view 失败整帧 abort；现有单视图测试全部保持通过。

### MV2 — 编辑器多视图

状态：已完成（`92826226`）。

- 布局预设 1 / 2 横 / 2 竖 / 3 / 4，每视图可切 Perspective / Top / Front / Side。
- 正交编辑相机：只平移和缩放（正交尺寸），不旋转；透视视图沿用现有导航。
- 网格平面随视图轴：Top = XZ，Front = XY，Side = ZY；`AnalyticGridConfig` 由 `planeY` 改为轴向平面。
- 输入按鼠标所在视图路由：导航、点选、gizmo、Frame Selected / All、Box 放置、资产拖放、右键菜单与 Paste 落点都使用该视图相机。构造平面在正交视图中取该视图的网格平面。
- 有 active 视图概念：最后一次交互的视图，带边框高亮；快捷键（F / Home 等）作用于 active 视图。
- 布局、每视图投影、相机、分格比例与 renderModes[4] 进 workspace 持久化，当前 schema 为 v7（旧文件按现有规则回默认，不迁移）。
- 分格调节：TwoColumns.x、TwoRows.y、Three 的列 x / 右列 y、Four 共享十字 x / y；
  各预设分别记忆比例，Four 中心同时调两轴。拖动实时更新几何，松手或双击才提交一次，
  切布局 / 失焦取消临时捕获。workspace schema v7 保存比例及 renderModes[4]，v6 及其他版本回默认，不迁移。
- 分格 splitter 的视觉与输入优先级按 control-catalog“Viewport 分格 Splitter”；拖动下限
  随 UI Scale，被动缩窗不报错；extent 变化使用已有 ViewportColor retirement。
- 布局切换入口位置和视觉样式按 UI 合同与控件目录确定；控件目录缺项时先补目录条目，再接线。

验收：各预设下每个视图独立导航与出图；正交视图点选 / gizmo / 落点正确；切换布局后选择与撤销栈不受影响；workspace 重开恢复布局；人工检查 100% / 150% DPI。

### MV3a — RHI 线框填充模式

状态：已完成（`5016e7d5`，设备丢失修正 `6be58ec8`）。

- RHI `GraphicsPipelineDesc` 增加 `FillMode::{Solid, Wireframe}`，默认 Solid；Vulkan 与 D3D12 均接通。Device 的 `supportsWireframeFill` 表示实际启用能力，创建线框管线前统一校验，缺失时显式返回 Err，不静默退回实体；不扩展剔除、线宽或 depth bias。

验收：两 backend 线框出图（opt-in GPU readback 断言）；特性缺失路径返回显式错误。

### MV3b — Forward 渲染模式（线框）

状态：已完成（渲染 `fb6f51ea`，编辑器接线 `736f2013`，上传对齐修正 `cfded126`）；用户已视觉验收。

- Forward 增加线框绘制路径，按 view 选择 Lit / Wireframe；线框颜色来自 theme token。
- 默认按稳定槽位：槽 0 Lit，槽 1/2/3 Wireframe，与布局和投影无关；用户修改持久化到 workspace v7 的 renderModes[4]。
- 编辑器缺线框能力时禁用 Wireframe 选项，UI 与渲染请求生效为 Lit，保存值仍保留；渲染器不降级。
- selection outline 与 grid 在线框模式下仍可用。

验收：两 backend 线框出图（opt-in GPU readback 断言）；特性缺失路径返回显式错误；人工视觉检查。

### P1 — Play Mode

状态：P1a 已实现；P1b 已返工并执行本轮产品路径验收，待用户最终验收。

拆为 P1a（引擎：克隆世界、Application 模拟目标、按 view 选世界与相机来源，headless 验证）与
P1b（编辑器：Global Toolbar Play / Simulate / Stop、只读、输入捕获、无游戏相机时的观察相机、人工验收）。
克隆走 `CaptureSubtree` / `RestoreSubtree`：`Serializer::Save` 把 `CameraComponent` 视为 Forbidden，
内存序列化往返不可用。

- 进入 Play：从编辑世界克隆出独立 Play 世界（新 ECS World + `scene::World`），保持 SceneEntityId；`SimulationDomain` 绑定 Play 世界并以 fixed-step 驱动。
- 每个 view 可指定渲染 Edit 或 Play 世界（MV1 的单世界绑定在本批扩展）；Play 期间所有视图显示 Play 世界，active 视图用场景中的游戏相机，其余用编辑相机。
- 场景无有效游戏相机时，active 视图使用 DomainSession 的会话观察相机，由进入时的编辑机位初始化；只驱动观察相机，Stop 后编辑机位不变。
- Play 期间编辑命令（创建、删除、变换、重命名、Paste 等）不可用，Hierarchy / Inspector 只读显示 Play 世界；撤销栈与 dirty 不变。
- Stop：销毁 Play 世界及其渲染 / residency 引用，视图回到编辑世界；编辑世界、选择、hidden / locked 集合保持进入前状态。
- 输入：Play 生效即捕获；Shift+F1 释放后点击当前画面重新捕获，Esc 停止。会话中
  activeSlot 冻结，未捕获时其他 pane 保留编辑导航；Simulate 不捕获。
- Play 当前视口不画 grid 和描边；Play / Simulate 都不画 gizmo，Simulate 保留 grid/outline。
- Alt+G／Alt+S 与 Play／Simulate 按钮一样切换开始和停止；Alt+P 已用于清除父级，不复用（用户确认）。
- Global Toolbar 正中为 Play／Simulate 两个纯图标切换按钮；无下拉或独立 Stop，视觉按控件目录。


验收：Play → 修改 Play 世界 → Stop 后编辑世界逐实体不变；Play 期间编辑命令不可用；多视图同时显示 Play 世界；无游戏相机时使用会话观察相机；Play 画面不显示常驻操作提示。

操作提示：不做常驻提示。Esc 停止是业界通用约定，Shift+F1 释放沿用 UE 习惯；释放后点击画面即重新捕获。

游戏相机来源：推迟到 gameplay / 脚本计划。`CameraComponent` 仍是场景持久化 Forbidden 类型，本计划不改持久化；
Play 一律使用会话观察相机。`duct.command.create.camera` 已注册但无 handler，属菜单残留，随该计划接线或删除。

## 6. 不在本计划内

- 物理、脚本、gameplay module（P1 之后另立计划）。
- 独立 Play 窗口、多人 PIE、在编辑世界原地模拟。
- Brush / CSG 建模、网格吸附、测量工具（建模计划另立，复用 MV2 正交视图与 MV3 线框）。
- 任意视图拆分、视图浮出为独立窗口。
- Forward+（tiled / clustered 光源剔除）另立渲染计划。立项时事实：场景只有单个 `DirectionalLight`，无点光 / 聚光；RHI `BindingType` 只有 UniformBuffer / CombinedImageSampler，命令列表无 compute pipeline / Dispatch。前置依次为局部光源组件与着色、RHI compute + storage buffer（两 backend）、depth prepass。光源网格按 view 构建，挂在 MV1 的 per-view 阶段，因此 MV1 先行不产生返工。

## 7. 每批通用要求

- 先在交付里写设计：真实入口、状态 owner、失效时机、失败结果，再实现。
- 只跑受影响消费者测试，不跑全量 CTest；门禁按 AGENTS.md。
- 同步 CODEBASE_REALITY 对应行与本文件状态；架构可见变更跑 archmap。
- 交付写入 `build/verification/<批次>/delivery.md`，末行"摩擦/缺口"。
- 不提交，由用户提交。
