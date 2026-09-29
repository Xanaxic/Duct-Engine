# Duct 场景编辑主链闭合实施计划

> **目标仓库**：`Xanaxic/Duct-Engine`
> **基线**：`main @ e9e456b54e23b2591e46ccc0b9d244237db498e4`
> **建议落点**：直接替换 `docs/plans/editor-scene-authoring-closure-plan.md` 的现有内容，不新增第二份并行活跃计划。
> **状态**：可执行设计；本轮只闭合 Scene 编辑主链，不扩展 UI、不扩大编辑器功能面。
> **目标架构图**：[`docs/reference/editor-scene-authoring/duct-scene-editing-main-chain-architecture.svg`](../../reference/editor-scene-authoring/duct-scene-editing-main-chain-architecture.svg)（目标态，不是当前实现）。

---

## 1. 结论

上一轮失败不能靠局部补丁修复。问题并不是某个 Gizmo 参数、某个快捷键条件或 Create 按钮回调写错，而是四个 owner 没有立住：

1. **Viewport 没有真正拥有 Gizmo 的绘制时机和 draw list。**
2. **连续编辑没有唯一生命周期 owner。** Gizmo、Inspector、命令栈、Surface 各持有一部分活动状态。
3. **Selection 没有唯一写入口。** Hierarchy 已经直接写 `EditContext.selection`，Viewport picking 若照此再写一次，会继续分裂。
4. **输入没有按“所有权”仲裁。** 当前动作上下文让 RMB+W/E/Q 导航与 Q/W/E/R 工具切换可能同时成立。
5. **Output Log 是全量帧投影。** 即使没有新日志，也会锁 logger、复制 recent ring、格式化、排序、过滤和重建字符串视图。

本计划的最终结构是：

- `EditorSceneViewportPane`：唯一 Viewport 绘制 owner；Viewport 图像、Gizmo 和 Viewport 内 overlay 在同一 pane scope 内完成。
- `EditorSceneEditCoordinator`：所有 Scene 编辑请求的产品入口。
- `EditorSceneInteractionSession`：唯一连续交互 owner；同一时刻只能有一个 Gizmo 或 Inspector gesture。
- `EditorSelectionController`：唯一 Selection 写 owner。
- `EditorCommandStack`：持久 Scene 变更历史；Create、Inspector、Gizmo 最终都形成正式命令。
- `EditorOutputLogStore`：增量日志缓存；没有 source/UI revision 变化时不重投影。
- `EditorDirtyDocumentDialog`：专用 Duct 对话框 body；原生 modal 只负责模态和焦点。

**这次不保留上一轮失败实现的兼容层、旧状态字段、替代路径、临时 Box 资源或错误合同测试。**

---

## 2. 目标范围

### 2.1 本轮必须完成

1. Viewport 左键点击最前方可见 Mesh：
   - 命中：单选该实体。
   - 空白：清空选择。
   - 与 Hierarchy、Inspector、Gizmo 共用同一 `EditContext.selection`。
2. Move / Rotate / Scale Gizmo：
   - 只在选中有效实体且对应工具激活时出现。
   - 由 Viewport pane 在其自己的 draw-list-bound canvas 内绘制。
   - 拖动时实时 preview。
   - 正常松开只生成一个 Undo item。
   - Escape、窗口/Viewport 失焦、pointer capture 丢失、选择变化、工具变化、文档变化、modal 打开、frame abort、目标失效全部 Cancel 并恢复原值。
3. Inspector：
   - 离散编辑一次命令。
   - 连续编辑显式 Begin / Update / Commit / Cancel。
   - 拖出控件、失焦、选择变化、控件消失、frame abort 必须 Cancel。
   - 任意路径结束后 `EditorCommandStack::IsMergeGestureActive() == false`。
4. Create：
   - 保留现有 Create UI 结构、类别、卡片和辅助控件。
   - 只开放 Primitive / Box。
   - 其余类型仍显示，禁用且不产生 intent。
   - 激活 Create（rail 或 Shift+C）立即武装默认 Primitive / Box（现有 `EditorSceneCreateDeckModel::type = 0`），进入连续 placement；不必展开 Context Deck，也不必再点 Box 卡片。
   - `contextDeckExpanded` 不是 placement 前置条件。Deck 只编辑 kind/config；折叠时仍用当前武装的 kind。
   - 本轮不因选中 Create 自动展开 Deck（与 Select/Move/Rotate/Scale 同一 chrome 规则）。
   - 每次 Viewport 左键点击都构造新的命令与新的 `SceneEntityId`。
   - 创建后自动选中；Create/Box 保持激活，可继续创建。
   - Undo 删除；Redo 使用同一持久 ID 重建。
5. 快捷键：
   - Q/W/E/R 工具快捷键统一受同一 gate 管理；验收重点为 W/E/R。
   - 只有 Viewport 拥有键盘输入、无文本编辑、无 modal、未处于 RMB navigation capture 时才切换工具。
   - RMB+W/A/S/D/Q/E 只导航，不切工具。
6. Unsaved Changes：
   - 使用 Duct 专用结构化对话框。
   - Save 为默认/主操作，Discard 为 destructive，Cancel 为普通操作。
   - Escape = Cancel；Enter = Save；Discard 永远不是默认键。
   - 使用 `EditorDirtyDocumentDialog` + `DuctStructuredModal`；产品自己画 body。
7. 性能与日志：
   - Output Log 不再每帧全量复制/格式化/排序。
   - 稳定 sticky 条件由 owner 持有为当前状态（status bar / pane availability），不每帧写入 logger ring。
   - 列表绘制成本与可见行数相关，而不是与历史总行数相关。

### 2.2 明确不做

- 不改 Dock、Toolbar、Hierarchy、Inspector、Create deck 的布局与视觉结构。
- 不把 Context Deck 展开当作 Create 门槛；不因选中 Create 自动展开 Deck；不把 Box 卡片复制到 Tool Rail。
- 不开放 Sphere、Plane、Cylinder、Light、Camera、Volume 等 Create 类型。
- 不做多选、框选、套索、outline、hover highlight。
- 不做 GPU ID buffer picking、异步 readback 或 physics picking。
- 不做 Drag-create、surface alignment、selected-parent placement、vertex/grid snap 扩展。
- 不实现 Pivot / Transform 组合工具。
- 不扩展 Asset Browser。
- 不引入第二套 Selection、第二套 Undo、第二套输入系统。
- 不创建 preview-only Box，不把 `scene_preview.ductmesh` 当正式 Box。
- 不对 logger 做全局丢弃、静默降级或粗暴时间节流。
- 不新增用于兼容旧计划/旧失败实现的 adapter、alias 或分支。
- 不添加断言旧错误行为“仍然如此”的测试。

---

## 3. 仓库现实与根因审计

| 现象 | 当前真实路径 | 根因 | 本计划修复点 |
|---|---|---|---|
| Gizmo 不可见 | Viewport pane 先结束；Workbench 随后 `TickViewportTools()`；`dgui_gizmo.cpp` 再取当前活动 native draw list | Gizmo 绘制 owner 错位，调用时已不保证处于 Viewport pane | Gizmo 调用移动到 `DrawEditorSceneViewportPane()` 内的 overlay phase，并显式传入 Viewport 的 draw-list-bound `DguiCanvas` |
| W/E 与 WASD 冲突 | 导航绑定在 Viewport context；Q/W/E/R 工具绑定在 Panel context；ToolManager 每帧消费工具 action | Context 可同时满足；事件路由和动作轮询存在双通道 | 用现有 `Viewport` / `Gizmo` / `Panel` / `Global` 激活集仲裁；禁止加宽冻结的 `EditorInputContext` 枚举 |
| Q 仍有隐患 | RMB+Q 是向下导航，Q 是 Select 工具 | 与 W/E 同一根因，只修 W/E 会留下同型 bug | Q/W/E/R 一起收口到同一 gate |
| Create 第二次报错 | 现有 `CreateEntityCommand` 每实例可生成新 ID，但 Create product backend 未正式闭合 | 上层很可能复用 intent/command/ID，或创建实体缺正式 MeshRenderer 资源 | 每次 placement 新建 `CreateMeshEntityCommand`；命令持有新 ID 和正式 Box AssetId |
| Hierarchy/Viewport 选择易分裂 | Hierarchy dispatcher 直接复制并回写 `EditContext.selection` | 没有唯一 Selection owner | 所有来源只发 `EditorSelectionRequest`，由 `EditorSelectionController` 写入 |
| Gizmo 拖动目标可能漂移 | 当前 Gizmo tool 读取每帧 `selection.primary`，只保存 `before_` | 活动 gesture 没固定持久目标；选择变化时可能提交到另一个实体 | Begin 时固定 `SceneEntityId`、document/selection generation 和 before transform |
| Inspector merge 可能悬空 | Dispatcher 自持 `activeEdit_`；Surface 依赖 active/commit 事实；错误清理并非覆盖所有已有 gesture | 生命周期分散；失焦、控件消失、frame abort 没有统一取消屏障 | `EditorSceneInteractionSession` 唯一持有 active gesture；所有中断进入 `Cancel(reason)` |
| Frame abort 不恢复 | `EditorDomainSession::AbortFrame()` 当前等价于正常 End | abort 没进入 transaction cancel | `AbortFrame()` 首先取消 active interaction，再清 frame action |
| Merge cancel 失败可卡死 | `CancelMergeGesture()` 在某条 Revert 失败时提前 return | `activeMergeGesture_` 可能仍保留 | cleanup-guaranteed cancel：成功路径恢复 redo/save point；Revert 失败时仍释放 merge、不把历史改写成成功 cancel、清 save point 使 `IsDirty()==true` |
| Error/Warning 每帧刷新 | `EditorProductSurface` 每帧调用 full recent-log snapshot；projection 每次重建所有 entry/channel/string | 没有 source revision、delta 和 projection cache | atomic revision + delta API + persistent `EditorOutputLogStore` + filtered index cache |
| Unsaved dialog 不符合 Duct | 当前 pending-close body 调用过期 MessageModal recipe | 使用了错误的视觉 owner | 专用 `EditorDirtyDocumentDialog` + `DuctStructuredModal` shell |

---

## 4. 不变量

以下不变量是实现和测试的唯一标准。

### 4.1 Ownership

1. **只有 `EditorSelectionController` 可以调用** `SelectSingle / Clear / Add / Remove / SetPrimary`。
2. **只有 `EditorSceneInteractionSession` 可以拥有活动连续 gesture。**
3. **只有 Viewport pane 的 overlay phase 可以调用 Viewport Gizmo draw。**
4. `EditorToolManager` 只决定工具与生成 Gizmo observation，不再拥有 `EditorTransaction`（SC-5 落地；SC-2 只把绘制放回 Viewport pane）。
5. Inspector Surface 只返回 typed intents；不直接修改 Scene，不直接控制 command stack。
6. Create kind/config 是 Create 工具的 session 状态，不是 Context Deck 的可见性。Deck 只编辑该状态；`contextDeckExpanded` 不是 placement 前置条件。激活 Create（rail 或 Shift+C）立即武装默认 Primitive/Box。真正创建发生在 Viewport placement 请求。
7. `DguiCanvas` 的 native draw list 不暴露给 app/product；DGUI 内部通过传入的 canvas 绑定正确目标。

### 4.2 Identity

8. 任何跨帧 gesture、Undo command、Redo command只保存 `SceneEntityId`，不保存 runtime `EntityHandle`。
9. 每次 Box placement 都构造新的 command 实例和新的 `SceneEntityId`。
10. Redo 使用该 command 原持有的 ID；不得重新分配。
11. Selection 本身是 editor-session 状态，不序列化、不使 Scene dirty、不进入 document history。

### 4.3 Transaction

12. 同一时刻最多一个活动 continuous gesture。
13. 活动 gesture 的 target、document generation、selection generation、owner 和 mechanism 必须一致。
14. Gizmo Update 只做 preview；Commit 先撤 preview，再执行一个 `SetTransformCommand`。
15. Inspector continuous Update 使用同一 merge key；Commit/Cancel 后 merge 必须关闭。
16. 无变化的 Gizmo/Inspector gesture 不新增 Undo item。
17. 任何 cancellation 都是幂等的：重复触发不得二次 Revert 或生成新错误链。
18. `AbortEditorFrame()` 返回前，活动 transaction/merge 必须释放。
19. `Undo/Redo` 前必须先 Cancel 活动 gesture。
20. 选择、工具、文档、modal 变化前必须先 Cancel 活动 gesture。

### 4.4 Input

21. Hover 不是 keyboard ownership；Viewport 内左键按下的最终 router owner 才能转移 keyboard ownership。
22. 文本编辑期间 Q/W/E/R 不切工具。
23. RMB navigation capture 期间 resolve contexts 不含工具快捷键所在 context；不得为此加宽冻结的 `EditorInputContext` 枚举。
24. 工具快捷键只消费 key-down edge，一次按下只切换一次。
25. Gizmo hot/active 时拥有 LMB；Create placement 次之；普通 picking 最后。

### 4.5 Diagnostics

26. 禁用控件不产生 intent，因此不能靠 dispatcher 每帧返回“不支持”错误。
27. 稳定 sticky 条件由 owning caller 持有为 keyed 当前状态；false→true 最多写一条 log，true→false 最多一条 recovery。禁止通用 latch、全局 throttle 或按 message 去重。
28. 没有新增日志且 Output Log UI 状态未变化时，不复制 entry、不格式化时间、不排序 channel、不重建过滤结果。
29. Fatal/Error 的真实性与顺序不能被全局 throttle 或 message-text 去重破坏。

---

## 5. 最终架构

本节与架构图都是**目标态**。SC-1 只落地当前产品路径已消费的入口；`ObserveGizmo` / `DispatchInspector` / `PlaceBox` 不得在无消费者时以空实现进入产品面。

## 5.1 `EditorSceneEditCoordinator`

**位置**：`editor-app/app/product/interaction/editor_scene_edit_coordinator.{h,cpp}`
**Owner**：`EditorDomainSession`

它是产品路径唯一 Scene 编辑入口，不保存 Scene 数据副本，只协调现有 document、`EditContext`、command stack 和资源服务。

```cpp
class EditorSceneEditCoordinator final {
  public:
    [[nodiscard]] auto BeginFrame(EditorSceneFrameFacts facts) -> Result<void>;
    [[nodiscard]] auto EndFrame(EditorSceneFrameFacts facts) -> Result<void>;
    [[nodiscard]] auto AbortFrame(EditorInteractionCancelReason reason) -> Result<void>;

    [[nodiscard]] auto RequestSelection(const EditorSelectionRequest& request) -> Result<void>;
    [[nodiscard]] auto RequestTool(EditorToolId tool) -> Result<void>;

    [[nodiscard]] auto ObserveGizmo(const EditorGizmoObservation& observation) -> Result<void>;
    [[nodiscard]] auto DispatchInspector(std::span<const EditorInspectorIntent> intents)
        -> Result<void>;
    [[nodiscard]] auto PlaceBox(const EditorBoxPlacementRequest& request) -> Result<void>;

    [[nodiscard]] auto CancelActive(EditorInteractionCancelReason reason) -> Result<void>;

    [[nodiscard]] auto Selection() noexcept -> EditorSelectionController&;
    [[nodiscard]] auto Interaction() noexcept -> EditorSceneInteractionSession&;
};
```

### 职责

- 在任何会破坏 gesture 合同的操作前调用 `CancelActive(reason)`。
- 将持久 Scene 变更交给 active document 的正式 command stack。
- 将 transient selection 请求交给 `EditorSelectionController`。
- 统一校验 active document、SceneWorld、command context、resource registry 与 frame generation。
- 为 Frame End/Abort 提供唯一收口点。
- 不绘 UI；不持有 Viewport native 类型；不吞错误。

---

## 5.2 `EditorSceneInteractionSession`

**位置**：`editor-app/app/product/interaction/editor_scene_interaction_session.{h,cpp}`

```cpp
enum class EditorInteractionKind : std::uint8_t {
    None,
    GizmoTransform,
    InspectorProperty,
};

enum class EditorInteractionCancelReason : std::uint8_t {
    Escape,
    PointerLeftControl,
    PointerCaptureLost,
    ViewportFocusLost,
    WindowFocusLost,
    SelectionChanging,
    ToolChanging,
    DocumentChanging,
    ModalOpening,
    FrameAborted,
    OwnerNotObserved,
    TargetInvalidated,
    PreviewFailed,
};

struct EditorInteractionIdentity {
    std::uint64_t leaseId = 0;
    std::uint64_t documentGeneration = 0;
    std::uint64_t selectionGeneration = 0;
    core::SceneEntityId entityId{};
};

struct EditorGizmoInteractionState {
    EditorInteractionIdentity identity{};
    EditorToolId tool{};
    scene::Transform before{};
    scene::Transform preview{};
    editor_framework::EditorTransaction transaction{};
    bool changed = false;
};

struct EditorInspectorInteractionState {
    EditorInteractionIdentity identity{};
    EditorInspectorAddress address{};
    editor_framework::EditorCommandMergeKey mergeKey{};
    bool changed = false;
};

using EditorInteractionState =
    std::variant<std::monostate, EditorGizmoInteractionState,
                 EditorInspectorInteractionState>;
```

### 关键行为

- Begin 时固定 `SceneEntityId`，并记录 document/selection generation。
- 每帧必须收到一次 owner heartbeat：
  - Gizmo：来自 Viewport overlay。
  - Inspector：来自同一 property control。
- 成功帧结束时，只有 owner 仍存在、pointer/focus 合同仍成立，gesture 才可跨帧继续。
- `AbortFrame` 无条件 Cancel。
- `Cancel()`：
  - Gizmo 调用 `EditorTransaction::Cancel()`。
  - Inspector 调用 `EditorCommandStack::CancelMergeGesture()`。
  - 清除 session state。
  - 若恢复失败，返回带上下文的错误，但禁止留下 active transaction/merge。
- `Commit()`：
  - Gizmo：一个 `SetTransformCommand`。
  - Inspector：`CommitMergeGesture()`。
- 不允许 Gizmo 与 Inspector 同时活动；第二个 Begin 必须先通过 coordinator 取消第一个。

---

## 5.3 `EditorSelectionController`

**位置**：`editor-app/app/product/interaction/editor_selection_controller.{h,cpp}`

```cpp
enum class EditorSelectionSource : std::uint8_t {
    Hierarchy,
    Viewport,
    Create,
    UndoReconcile,
    DocumentLifecycle,
};

struct EditorSelectionRequest {
    EditorSelectionSource source{};
    std::optional<core::SceneEntityId> target{};
};

class EditorSelectionController final {
  public:
    [[nodiscard]] auto Apply(const EditorSelectionRequest& request,
                             scene::SceneWorld& world,
                             editor_framework::EditContext& editContext,
                             EditorSceneInteractionSession& interaction)
        -> Result<void>;

    [[nodiscard]] auto Reconcile(scene::SceneWorld& world,
                                 editor_framework::EditContext& editContext,
                                 EditorSceneInteractionSession& interaction)
        -> Result<void>;

    [[nodiscard]] auto Generation() const noexcept -> std::uint64_t;

  private:
    std::uint64_t generation_ = 1;
};
```

### 规则

- Apply 前先 `interaction.Cancel(SelectionChanging)`。
- target 为 `nullopt`：Clear。
- target 有值：通过 `SceneWorld::FindBySceneId()` 解析，然后 `SelectSingle()`。
- 若 target 不存在，返回 `EntityNotFound`，不保留旧/半新状态。
- 实际选择未变化时不递增 generation。
- Hierarchy dispatcher 删除直接写 Selection 的逻辑。
- Create 命令执行成功后再请求自动选择。
- Undo 后 `Reconcile()` 清掉已不存在的实体。
- Redo 只重建实体，不抢占用户后来选择的对象。

> Selection 走正式 typed request/controller 路径，但不进入 document Undo 栈。把 transient UI 状态塞进 Scene history 会污染 dirty/save 语义。

---

## 5.4 Viewport pane-owned Gizmo

### DGUI 改动

**修改**：

- `engine/ui/dgui/dgui_canvas.h/.cpp`
- `engine/ui/dgui/dgui_gizmo.h/.cpp`
- `engine/ui/editor_widgets/editor_gizmo.h/.cpp`

`DguiCanvas::Create()` 必须私有捕获创建时的 native window draw list 与 host frame serial，而不是每次绘制再调用“当前窗口 draw list”。

```cpp
class DguiCanvas final {
  public:
    // Existing public drawing API.
  private:
    void* nativeDrawList_ = nullptr; // private implementation detail
    void* nativeWindow_ = nullptr;
};
```

实际实现可使用内部强类型 token，不要求真的用 `void*`。硬要求是：

- raw `ImDrawList*` 只存在于 `.cpp` / internal header。
- `ValidateActiveCanvas()` 校验 frame serial、window identity 和 draw target。
- Gizmo API 改为显式接收目标 canvas：

```cpp
[[nodiscard]] auto DrawGizmo(
    DguiCanvas& targetCanvas,
    const DguiContext& context,
    const DguiGizmoDesc& desc) -> Result<DguiGizmoResult>;
```

`dgui_gizmo.cpp` 内部：

```cpp
ImGuizmo::SetDrawlist(targetCanvas.NativeDrawListForGizmo());
ImGuizmo::SetRect(...);
ImGuizmo::Manipulate(...);
```

### Viewport Surface 改动

**修改**：

- `engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h/.cpp`

新增 lower-layer overlay interface：

```cpp
struct EditorSceneViewportOverlayFrame {
    dgui::DguiRect imageRect{};
    dgui::DguiInputState input{};
    bool imageHovered = false;
    bool imageFocused = false;
    bool interactionEnabled = true;
    bool activationAllowed = false;
};

struct EditorSceneViewportOverlayResult {
    bool pointerHovered = false;
    bool pointerActive = false;
};

class IEditorSceneViewportOverlay {
  public:
    virtual ~IEditorSceneViewportOverlay() = default;
    [[nodiscard]] virtual auto Draw(
        dgui::DguiCanvas& viewportCanvas,
        const dgui::DguiContext& context,
        const EditorSceneViewportOverlayFrame& frame)
        -> Result<EditorSceneViewportOverlayResult> = 0;
};
```

Pane 内顺序固定为：

1. 计算 `imageRect`。
2. `AddImage()`（纯绘制，不提交任何 hit target / invisible button）。
3. 计算几何 hover（`imageRect + pointerPosition`）与 pane-local activation permission（interaction、scene preview、keyboard owner、图内、非 chrome 几何）。
4. 打开以 `imageRect` 为边界的 clip scope。
5. 调用 `overlay->Draw(viewportCanvas, ...)`；DomainSession 在工具 Tick 前排除 RMB navigation capture，再把最终 `activationAllowed` 传给原生 gizmo。
6. 关闭 clip。
7. 绘制需要位于最上层的 pane chrome。
8. 返回 pane geometry/intents/overlay claim。

Viewport tools 只在 pane 的 overlay pass 中 Tick；Workbench 不在 pane 结束后再次 Tick。

Viewport 图像只通过 `AddImage()` 写 draw list，ImGuizmo `Manipulate` 也不请求 ImGui 全局 mouse
capture。Native backend 会先收到事件以驱动 pane chrome，但 window 级 `WantCaptureMouse` 不参与
Viewport pointer route；精确 image geometry 归 `EditorViewportInputRouter` 所有。Router 是 pointer
press/release 的唯一 owner；`Manipulate` 的
`activationAllowed` 为必填参数，命中、hover、active 与矩阵变化仍由 ImGuizmo 自身计算。

---

## 5.5 Gizmo observation 与产品 mutation 分离

本段是 **SC-5 目标**。SC-2 只把 Gizmo 画进 Viewport pane 的 bound canvas；`GizmoToolBase` 仍可在该 overlay 内持有现有 `EditorTransaction`。SC-2 不预埋未消费的 `ObserveGizmo` / `EditorGizmoObservation`。

`GizmoToolBase` 不再直接持有 transaction 或修改 Scene。它只在正确 canvas 内调用 `EditorGizmo`，返回 observation：

```cpp
struct EditorGizmoObservation {
    core::SceneEntityId entityId{};
    EditorGizmoOperation operation{};
    scene::Transform source{};
    scene::Transform candidate{};
    bool available = false;
    bool hovered = false;
    bool usingGizmo = false;
    bool changed = false;
};
```

`EditorToolManager::TickViewportOverlay()` 返回 observation；`EditorSceneEditCoordinator::ObserveGizmo()` 立即在同一 frame 处理：

| 前一状态 | observation | 动作 |
|---|---|---|
| Idle | `usingGizmo=true` | Begin transaction，固定 target/before |
| Gizmo active | `usingGizmo=true, changed=true` | Preview candidate |
| Gizmo active | `usingGizmo=true, changed=false` | heartbeat；不生成命令 |
| Gizmo active | `usingGizmo=false` 且正常 pointer release | Commit 一个 `SetTransformCommand` |
| Gizmo active | 失焦/capture loss/Abort/selection/tool/document 变化 | Cancel，恢复 before |
| Idle | `usingGizmo=false` | 无动作 |

矩阵分解失败、NaN/Inf、target 失效都走 Cancel，不允许保留最后一个非法 preview。

---

## 5.6 Input ownership

`editor_framework::EditorInputContext` 在 OVR-009 下冻结，SC-3 **不得**新增 `ViewportTool` 枚举值。需要新条目时，先独立做 stable-ID registry batch。

本轮用现有 context 的**激活集**表达仲裁，而不是加宽中央枚举。离散 Trigger 在 native
event 阶段解析；`ResolveFrame()` 只保留 Continuous / Axis：

- Navigation 继续绑定 `Viewport`。
- Q/W/E/R 从 `Panel` 移到现有更高优先级、且 RMB capture 时不进入 resolve set 的 context（优先复用 `Gizmo` 或证明 `Viewport` 单独激活即可）。
- RMB capture 时 Trigger / frame resolve set 只含导航所需 `Viewport` context；Escape 在该 context
  有 cancel binding。
- Viewport 未拥有键盘、文本编辑或 modal 打开时，不激活工具快捷键 context。

### Context 激活

```cpp
if (modalOpen) {
    contexts = {Modal};
} else if (input.textInputActive) {
    contexts = {TextEditing};
} else if (viewportInputRouter.IsCaptured()) {
    contexts = {Viewport};
} else if (sceneViewportIsEventKeyboardTarget) {
    contexts = {Gizmo, Viewport, Panel, Workspace, Global};
} else {
    contexts = {Panel, Workspace, Global};
}
```

`Gizmo` 是现有 `EditorInputContext` 值；本批没有新增枚举项。

### 绑定

- Navigation：
  - RMB+W/A/S/D/Q/E。
- 工具快捷键（Q Select / W Move / E Rotate / R Scale / Shift+C Create）：
  - 绑定在 `Gizmo`，不绑定 `Panel`。
- 不添加“检测 RMB 时忽略 W”的特殊条件；正确做法是 context 不同时激活。
- `RequestTool()` 前统一 Cancel `ToolChanging`。
- 工具 action 只认 key-down edge，不按 held 每帧重复切换。

### Keyboard owner

- Viewport 内 LMB 按下后，`EditorViewportController::SetViewportKeyboardOwned(true)` 成为 ownership 事实（左键且未被其他 UI 消费时）。Draw 观察不分配该位。
- 鼠标只 hover 不获得键盘所有权。
- 点击 Hierarchy/Inspector/Console/Asset Browser 后，Viewport 失去 owner。
- 文本控件 active 时，即使 Viewport 上一帧 focused，也不解析工具快捷键。
- modal open 时 Viewport 全部工具输入关闭。

---

## 5.7 Pointer arbitration

Viewport 内 LMB 顺序不可变：

| 优先级 | 条件 | Owner | 结果 |
|---:|---|---|---|
| 1 | modal / interaction disabled | Modal/System | Viewport 不响应 |
| 2 | Gizmo 正在使用 | Gizmo | Preview/Commit；禁止 picking/create |
| 3 | 指针落在 pane chrome 几何上（Layout / Transport；Quad cell 仅在 layout control 启用时） | Chrome | 禁止 picking/create；chrome intent 仍由 pane 返回 |
| 4 | Gizmo handle hovered | Gizmo | 允许开始 Gizmo；禁止 picking |
| 5 | RMB navigation capture | Navigation | 禁止 LMB scene action |
| 6 | Create tool + Box active | Create placement | 放置一个 Box |
| 7 | Select/Move/Rotate/Scale 且 LMB click，且 scene preview 可用 | Picker | 选中或清空 |
| 8 | 其他 | None | 无动作 |

不能通过“先 pick，发现是 gizmo 再撤销 selection”实现。Pointer owner 必须在 mutation 前确定。

绘制顺序保持 image → overlay（只 tick Gizmo）→ chrome。`RequestSelection` 发生在 pane 返回 chrome / preview-available 事实之后，而不是 overlay `Draw` 内部。Texture unavailable 只禁止 scene picking，不取消 overlay。

---

## 5.8 Viewport picking

**位置**：`editor-app/app/workbench/viewport/editor_viewport_picker.{h,cpp}`

```cpp
struct EditorViewportPickRequest {
    dgui::DguiVec2 pointerScreen{};
    dgui::DguiRect imageRect{};
    math::float4x4 inverseViewProjection{};
};

struct EditorViewportPickHit {
    core::SceneEntityId entityId{};
    math::float3 worldPosition{};
    float worldDistance = 0.0F;
};

class EditorViewportPicker final {
  public:
    [[nodiscard]] auto Pick(
        const EditorViewportPickRequest& request,
        scene::SceneWorld& world,
        resource::AssetRegistry& assets,
        resource::ResourceRegistry& resources)
        -> Result<std::optional<EditorViewportPickHit>>;
};
```

### 算法

1. 只在 LMB click edge 执行；绝不每帧 picking。
2. 将 pointer 转为 `imageRect` 内的 local pixel。
3. 使用与当前 Scene preview 相同的 inverse view-projection 与 viewport size，调用现有 `TryBuildPickingRay()`。
4. 枚举带 `MeshRenderer + LocalToWorld` 的实体。
5. 排除：
   - 无有效 `SceneEntityId`；
   - `MeshRenderer.visible == false`；
   - null/unresolved Mesh Asset；
   - 非有限 transform；
   - behind-camera hit。
6. Broad phase：
   - 使用 MeshResource local AABB 和 world transform。
7. Narrow phase：
   - 对通过 broad phase 的 mesh 用现有 `IntersectRayTriangle()` 做 CPU triangle hit。
   - ray 可变换到 local space；最终将 hit point 转回 world，以 world distance 比较，避免 non-uniform scale 下直接比较 local `t`。
8. 选择 world distance 最近的 hit。
9. 距离完全相同用 `SceneEntityId` 稳定排序，保证测试与重放确定性。
10. 无命中返回 `nullopt`，由 SelectionController 清空。

### 为什么本轮不用 GPU picking

- Picking 只发生在 click edge，CPU 路径没有 idle-frame 成本。
- 仓库已有 picking ray、AABB、triangle intersection 和 CPU MeshResource 数据。
- GPU ID pass 会引入 render graph、ID attachment、readback、frame latency 和 resize 同步，不属于本轮主链闭合。
- 若真实 profile 证明大型 mesh click 延迟不可接受，再以真实数据引入 per-mesh BVH；本轮不预造未消费设施。

---

## 5.9 Inspector 生命周期

### Surface contract

扩展 property interaction 的本帧事实，不创建第二套 Widget ID：

```cpp
struct EditorPropertyInteraction {
    bool began = false;
    bool updated = false;
    bool committed = false;
    bool cancelled = false;
    bool ownerObserved = false;
};
```

连续控件行为：

- pointer press inside：Begin。
- active + pointer inside + value changed：Update。
- pointer release inside：Commit。
- active + pointer leaves control rect：Cancel。
- active + focus/capture lost：Cancel。
- 该 property 本帧未被绘制，但 session 仍指向它：EndFrame `OwnerNotObserved` Cancel。
- model key / selection generation / document generation 变化：Cancel。
- Escape：Cancel。

离散控件行为：

- 生成一个 `Begin + Update + Commit` 的同帧 intent，或直接一个 `DiscreteCommit` typed intent。
- 只执行一个正式 property command。

### Dispatcher contract

`EditorInspectorIntentDispatcher` 不再拥有独立 `activeEdit_` 生命周期。它将 intents 交给 `EditorSceneInteractionSession`：

- Begin：
  - 固定 SceneEntityId、component type、property info、UI key。
  - 分配 non-zero merge key。
  - `BeginMergeGesture()`。
- Update：
  - 验证 lease、address、generation。
  - 构造新的 `SetTrivialReflectedPropertyCommand`。
  - `Execute(command, mergeKey)`。
- Commit：
  - `CommitMergeGesture()`。
  - 清 session。
- Cancel：
  - `CancelMergeGesture()`。
  - 成功：恢复 before / displaced redo / 原 save point。
  - Revert 失败：仍释放 `activeMergeGesture_`；不把 cursor/save point 改写成成功 cancel；`savePoint_` 清空，`IsDirty()==true`； displaced redo 接到当前历史之后以免丢失；返回错误。
  - 清 session。

### Command stack cleanup guarantee

修改 `EditorCommandStack::CancelMergeGesture()`：

- active key 不匹配仍是调用错误。
- 一旦 key 匹配，必须保证：
  - `activeMergeGesture_` 最终 reset；
  - 全部 Revert 成功时恢复 cursor、displaced redo、原 save point；
  - 任一 Revert 失败时停止继续回滚，不假装 cancel 成功，清空 save point，保留能描述当前世界的命令，并把 displaced redo 接到当前历史之后；
  - 返回结构化错误。
- 不能在第一条 Revert 失败时直接 return 并留下 active merge。
- 不能在回滚失败后恢复原 save point，让 `IsDirty()==false` 而 Scene/property 仍保留未回滚写入。
- 本轮不引入独立 Faulted document 状态机；失败态的最低诚实合同是：merge 已释放、文档 dirty、历史不是成功 cancel。完整 faulted-document（拒绝继续 Execute/Undo/Redo 直到 reload）若需要，另开合同后再做。

---

## 5.10 Create / Box

### UI capability model

在现有 Create deck model 中增加每个现有控件的 availability，不删除任何控件：

```cpp
struct EditorCreateTypeAvailability {
    EditorCreateType type{};
    EditorSurfaceAvailability availability{};
};

struct EditorSceneCreateCapabilities {
    bool placementClick = true;
    bool placementDrag = false;
    bool originCenter = true;
    bool parentSceneRoot = true;
    bool autoSelectCreated = true; // visible and locked on
    std::array<EditorCreateTypeAvailability, N> types{};
};
```

- Box：Available。
- 所有其他 type：Unavailable，使用现有 disabled token。
- Disabled 卡片不注册 hit target或 hit target 为 disabled；不得发 unsupported intent。
- Category/列表/卡片/辅助区布局不变。
- Create toolbox slot启用。
- Transform/Pivot 等未接 backend 的槽继续显示但禁用。
- 选中 Create 不改变 `contextDeckExpanded`。Deck 展开与否由用户经 Tool Rail 辅助按钮控制，与其它工具相同。

### Placement 状态

- Create tool 激活即武装默认 Box（model `type = 0`）。Deck 折叠时同样等待 Viewport click；打开 Deck 时 Box 卡片为 selected，其余 disabled。
- 用户在 Deck 里改 kind 才会换武装对象；本轮除 Box 外的卡片不发 intent，因此武装对象保持 Box。
- 每次 click：
  1. 用 picking ray 与 construction plane `Y=0` 求交。
  2. 生成 `EditorBoxPlacementRequest`。
  3. 新建 command。
  4. Execute 成功后自动选中。
  5. Create/Box 保持激活。
- Escape：退出 Create 或清除 active create kind；没有已开始但未提交的 Scene command。
- 本轮不实现 drag placement、surface alignment、selected parent、snap。
- 对应 UI 仍在，灰掉。

### 正式 Box 资源

新增正式、可序列化、可解析资源：

- `resources/engine/editor_box.ductmesh`
- `resources/engine/editor_box.ductmat`
- 资源 source/cook 输入按现有 asset-cook 规范落位。
- 稳定 AssetId / VFS path 属于公共 Application built-in 资产合同（与 `scene_renderer::builtin_assets.h` + `MountEngineResourcesAndRegisterBuiltinAssets` 同类），不得放在 `editor-app`。
- Editor product 只拥有 Create Box 行为与 `CreateMeshEntityCommand`。
- Save/Load 门禁必须覆盖 Runtime 或至少公共 Application 的解析路径。
- 不能引用 `kPreviewMeshAssetId` 或 `scene_preview.ductmesh`。
- 不能在首次点击时用 `RegisterLoaded()` 临时生成资源。
- 启动/项目加载时按正式 built-in asset registration 路径注册并可解析。

### `CreateMeshEntityCommand`

**位置**：

- `engine/ui/editor_documents/create_mesh_entity_command.h`
- `engine/ui/editor_documents/create_mesh_entity_command.cpp`

```cpp
struct CreateMeshEntityDesc {
    core::SceneEntityId entityId{};
    std::string name;
    scene::Transform transform{};
    std::optional<core::SceneEntityId> parentId{};
    core::AssetId meshAssetId{};
    core::AssetId materialAssetId{};
};

class CreateMeshEntityCommand final : public IEditorCommand {
  public:
    [[nodiscard]] static auto Create(CreateMeshEntityDesc desc)
        -> Result<std::unique_ptr<CreateMeshEntityCommand>>;

    auto Apply(IEditorCommandContext& context) -> Result<void> override;
    auto Revert(IEditorCommandContext& context) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override;

    [[nodiscard]] auto EntityId() const noexcept -> core::SceneEntityId;
};
```

`Apply()` 必须是强回滚：

1. `CreateEntityWithId(entityId)`。
2. SetName。
3. SetTransform。
4. 可选 SetParent。
5. Add `MeshRenderer`，写正式 AssetId。
6. 任一步失败，销毁半成品并返回带 related error 的根错误。
7. 成功后不直接写 Selection。

`Revert()`：

- 解析 `entityId`。
- 验证它仍是该 command 创建的实体且当前 Undo 顺序合法。
- Destroy。
- Selection 由 coordinator 之后 `Reconcile()`。

每次 placement：

```cpp
auto command = CreateMeshEntityCommand::Create({
    .entityId = core::SceneEntityId::New(),
    ...
});
document.CommandStack().Execute(std::move(command), document.CommandContext());
selection.Apply({.source = Create, .target = createdId}, ...);
```

绝不缓存或复用 `command`。

---

## 5.11 Unsaved Changes 对话框

新增：

- `editor-app/app/workbench/document/editor_dirty_document_dialog.h`
- `editor-app/app/workbench/document/editor_dirty_document_dialog.cpp`

修改：

- `editor_pending_close_surface.cpp`

结构：

1. `DguiPopupScope::BeginModal()`：
   - 只负责 modality、focus trap、Escape/Enter。
2. 创建 Window canvas。
3. `DuctStructuredModal()`：
   - Duct header、body、footer。
4. Body：
   - warning icon；
   - 文档/Scene 名称；
   - “This scene has unsaved changes.”；
   - Save 失败时展示结构化错误摘要。
5. Footer：
   - Cancel：普通。
   - Discard：destructive。
   - Save：primary。
6. 默认焦点：Save。
7. Escape：Cancel。
8. Enter：Save。
9. 点击 X：Cancel。
10. modal 打开前 `EditorSceneEditCoordinator::CancelActive(ModalOpening)`。

禁止：

- 过期 MessageModal recipe 或任何泛化 title/message/三槽对话框作为 body。
- 将 Discard 设为默认动作。
- 依赖按钮顺序猜测 action。
- 在对话框内复制 pending-close 状态机。
- 新增通用 MessageModal 控件。

视觉只使用现有 Duct token、字体、图标、间距和 button semantic；不改 workspace UI。

---

## 5.12 Output Log 与 diagnostics

### Core log 增量 API

新增：

```cpp
struct RecentLogRevision {
    std::uint64_t value = 0;
};

struct RecentLogDelta {
    std::vector<RecentLogEntry> entries;
    std::uint64_t firstSequence = 0;
    std::uint64_t nextSequence = 1;
    std::uint64_t evictedEntryCount = 0;
    std::size_t capacity = 0;
    bool resetRequired = false;
};

[[nodiscard]] auto QueryRecentLogRevision() noexcept -> RecentLogRevision;
[[nodiscard]] auto ReadRecentLogDelta(std::uint64_t afterSequence)
    -> RecentLogDelta;
```

- Write / eviction / clear / capacity change后原子递增 revision。
- `QueryRecentLogRevision()` 无 mutex、无 allocation。
- `ReadRecentLogDelta()` 只在 revision 变化时调用。
- cursor 已落后于 ring eviction 时 `resetRequired=true`，返回当前可用窗口；caller 重建一次。
- 保留旧 full snapshot 仅给测试/诊断调用；产品帧路径不再使用。

### `EditorOutputLogStore`

新增：

- `editor-app/app/product/diagnostics/editor_output_log_store.h`
- `editor-app/app/product/diagnostics/editor_output_log_store.cpp`

Owner：`EditorProductSurface` 或更上层长期 product state，不能是本帧局部。

Store 持有：

- source revision / next sequence；
- 已格式化 immutable entry storage；
- channel intern table；
- error/warning/message counts；
- filtered index vector；
- projection key；
- expanded/opened ID；
- prefix/row metrics。

Filter key（只有这些变化才重建 filtered indices）：

```text
sourceRevision
activeChannel
severity
search
paused
clearedSequence
```

`expandedEntryId` 与 `scroll` 是 layout keys，不是 filter keys。展开一行不得重建过滤结果。

### 绘制

- `EditorOutputLogModel.entries` 是已经过滤的 span。
- 每 entry 已包含 channel label，不在 Draw 中 `find_if`。
- collapsed row 高度固定；expanded 只有一行，可 O(1) 计算 content height。
- 根据 scroll 直接计算 first/last visible row，只 draw 可见窗口加 1 行 overscan。
- 关闭 Output Log pane 时仍可轻量积累 delta，但不做过滤/行布局。

### Sticky diagnostics

Event log 与 current diagnostics 分开：logger ring 只做 append-only 增量读；稳定故障保持为 owner 上的 keyed 当前状态（已有 `viewportDiagnostic` / pane availability / status bar）。

禁止新增通用 `EditorDiagnosticLatch`、全局 throttle 或按 message 去重。若产品帧路径出现对同一稳定条件的每帧 `DUCT_LOG_*`，在 **owning caller** 改为 false→true 一条、true→false 可选一条 recovery。没有这样的调用点就不加类型。

---

## 6. Frame 生命周期

## 6.1 Event phase

`EditorWorkbench::HandleEvent()` 顺序：

1. 将 WindowFocus / pointer capture transition 送入 scene edit coordinator。
2. 若失焦：
   - `CancelActive(WindowFocusLost / PointerCaptureLost)`。
3. 再由 `EditorViewportInputRouter` 决定 Engine/Editor route。
4. `EditorInputSystem::ResolveTriggerEvent()` 按 event modifier 精确匹配唯一 binding owner；repeat
   KeyDown 只 claim，不产生第二次 action。
5. action 通过 command registry 的唯一 `defaultActionName` 反查 `EditorCommandId`；cancel action 由
   Workbench 按 owner 优先级立即处理。
6. 已 claim 或 native UI keyboard capture 的事件被消费；只有未处理的 engine-owned 事件进入全局
   `platform::Input`。

不可在 event 与 frame polling 两条路径各生成一次同一 tool action。

## 6.2 Begin frame

1. `EditorDomainSession::BeginFrame()` 清本帧 Continuous / Axis action state。
2. `EditorSceneEditCoordinator::BeginFrame()`：
   - 重置 owner heartbeat；
   - snapshot document/selection generation；
   - 应用上一事件阶段的 cancellation。
3. `EditorViewportController::BeginViewportLayoutFrame()`。
4. 计算本帧 active input contexts，解析 viewport navigation 的 Continuous / Axis 状态。
5. 执行 event 阶段排队的 `EditorCommandId`；每个 command 先查询 `CanExecute`，不可执行是正常 no-op。

## 6.3 Draw

1. Draw Hierarchy / Inspector / Create deck，收集 typed intents。
2. Draw Viewport pane。
3. Viewport pane 内：
   - image；
   - overlay；
   - Gizmo observation；
   - pointer arbitration；
   - create/pick intent。
4. Dispatch 每个 typed request 到 coordinator。
5. UI Surface 不直接写 Scene/Selection。

## 6.4 End frame

`EditorSceneEditCoordinator::EndFrame()`：

- 活动 gesture 必须有本帧 heartbeat。
- target/document/selection generation 必须匹配。
- Inspector active 时 property owner 必须仍存在且 pointer/focus 合同有效。
- Gizmo active 时 viewport/gizmo owner 必须仍存在。
- 不满足则 Cancel。
- 允许合法 pointer-owned drag跨成功帧继续。

最后：

- 断言不存在“session idle 但 command stack merge active”。
- 断言不存在“session active 但 document 不可用”。
- 清 frame-only facts。

## 6.5 Abort frame

`EditorWorkbench::EndEditorFrame()` / `AbortEditorFrame()`：

1. 尽最大可能 `CancelActive` / `AbortFrame`。
2. 清 action state 与 frame-only 指针（`dguiFrame`、snapshot、services）。
3. 返回聚合错误。
4. Domain `AbortFrame` 在已经 inactive 时幂等成功，以便 End 失败后的二次 Abort 仍能清 Workbench 指针。
5. 不得在清 frame-only 状态之前 `DUCT_TRY` 并提前返回。

`AbortFrame()` 不能再调用正常 `EndFrame()` 代替。

---

## 7. 实施批次

每批一个独立 commit。下一批只能建立在上一批全部门禁通过后。禁止一次把所有功能混成一个大提交。

## Batch SC-0 — 锁定最终合同与删除错误前提

### 目标

- 用最终行为测试取代旧计划假设。
- 只写会在实现后变绿的测试，不写“当前 bug 复现必须一直存在”的测试。
- 在现有活跃计划文件中替换旧内容。

### 工作

- 全仓确认失败实现未提交。
- 删除/修改任何断言以下错误合同的测试：
  - tool action 属于 Panel；
  - Gizmo 在 pane 结束后 tick；
  - Create 所有 type 可点击；
  - Output Log 每帧 full snapshot。
- 新增最终不变量测试 skeleton。在对应消费 batch 落地前，这些测试以 `GTEST_SKIP` 占位，**Skip 不是合同已证明**：
  - skip 原因必须指向未实现批次（SC-3 输入仲裁、SC-7 可重复 Box、SC-9 Output Log）；
  - 该批次把对应 Skip 改成真断言后必须变绿；
  - 禁止把 Skip 当“可先红”的门禁通过信号。
  - 本轮不把这些测试改成真失败，以免默认 ctest 在后续批次完成前长期全红。
- 不添加 production compatibility hook 来让测试通过。

### 门禁

- 测试编译。
- 未实现合同的 skeleton 必须 Skip 且 skip 原因指向批次；不得以 Skip 充当已证明。
- 没有第二份平行 scene closure 计划。

### Commit

`test(editor): define scene editing closure contracts`

---

## Batch SC-1 — 建立唯一 Scene 编辑 owner

### 新增

- `editor_scene_edit_coordinator.{h,cpp}`
- `editor_scene_interaction_session.{h,cpp}`
- `editor_selection_controller.{h,cpp}`

### 修改

- `editor_domain_session.{h,cpp}`
- Workbench frame lifecycle。
- Hierarchy dispatcher。

### 工作

1. `EditorDomainSession` own coordinator。
2. SelectionController 接管 Hierarchy selection。
3. InteractionSession 只提供 Idle + 幂等 `Cancel`。Gizmo/Inspector 状态机放到第一个真实产品消费者批次（SC-5 / SC-6），SC-1 不预埋 `BeginGizmo` / `BeginInspector`。
4. `AbortFrame()` 正式调用 coordinator Cancel；Workbench End/Abort 无条件结束 frame-only 状态并聚合错误。
5. 所有 Undo/Redo、document switch、pending-close open 前加 cancellation barrier。
6. 修复 `CancelMergeGesture()` cleanup guarantee，含 Revert 失败时的 dirty 合同。
7. 文档替换提交点通过 coordinator 清 selection 并递增 generation。
8. 添加 owner/generation/invariant 单测；Abort 门禁走产品路径上的 ToolManager transaction，不人工构造未接线的 session 状态。

### 门禁

- 全仓只有 SelectionController 写 `EditContext.selection`（含 Open Scene）。
- `AbortFrame` 可关闭产品路径上的 ToolManager preview transaction。
- cancel error 后 `IsMergeGestureActive()==false`，且 Revert 失败时 `IsDirty()==true`。
- Workbench End/Abort 失败后下一帧仍可 Begin。
- 无 UI 变化。

### Commit

`refactor(editor): centralize scene edit ownership`

---

## Batch SC-2 — 将 Gizmo 绘制放回 Viewport pane

### 修改

- DguiCanvas。
- dgui_gizmo。
- EditorGizmo。
- Viewport pane surface。
- Scene product composition。
- Tool frame/manager。
- Workbench 删除 post-pane tool tick。

### 工作

1. DguiCanvas 私有绑定 native draw target。
2. Gizmo API 要求 `DguiCanvas&`。
3. 添加 Viewport overlay interface。
4. 产品 overlay 在 pane 内调用 `ToolManager::Tick`；本批不拆 observation / mutation（见 SC-5）。
5. Viewport pane image 后、chrome 前调用 overlay。
6. clip 到 `imageRect`。
7. 删除旧 `TickViewportTools()` 产品路径。
8. 增加 draw-target identity 测试。视觉对齐走现有 editor GPU/manual 路径，不新增 GPU 管线。

### 门禁

- Gizmo 调用栈只从 Viewport pane overlay 到达。
- app/product header 不出现 `ImDrawList`。
- Viewport 移动/resize/DPI 下 Gizmo 仍与画面一致。
- 没有 fallback post-pane draw。

### Commit

`refactor(editor): draw scene gizmos inside the viewport pane`

---

## Batch SC-3 — 输入所有权与 W/E/R/WASD 仲裁

### 修改

- editor input context/action registry。
- viewport input router。
- domain session context resolve。
- tool activation path。

### 工作

1. 不得新增 `ViewportTool`；用现有 `EditorInputContext` 激活集完成仲裁。若现有值不够，先停并做独立 registry batch。
2. Q/W/E/R 从 Panel 移到工具快捷键所用的现有 context。
3. RMB capture 时 contexts 只含 `Viewport`；Escape 使用该 context 的 cancel binding。
4. Scene Viewport 是事件 keyboard target 且 no text + no modal 时才激活 `Gizmo`。
5. tool switch 先 Cancel active。
6. Trigger 只从 native event 解析；repeat key-down 保持 claim，但不重复执行。
7. 测试 Q 隐性冲突，不只测试 W/E。

### 必测矩阵

| 场景 | W | E | Q | R |
|---|---|---|---|---|
| Viewport focused | Move | Rotate | Select | Scale |
| RMB held | Forward | Up | Down | 无工具切换 |
| Inspector text active | 文本 | 文本 | 文本 | 文本 |
| Hierarchy focused | 无工具切换 | 无 | 无 | 无 |
| Modal open | 无 | 无 | 无 | 无 |

### Commit

`fix(editor): arbitrate viewport navigation and tool shortcuts`

---

## Batch SC-4 — Viewport picking 与统一 Selection

### 新增

- `editor_viewport_picker.{h,cpp}`

### 修改

- Viewport overlay controller。
- Selection controller integration。
- 相关 CMake/test bundles。

### 工作

1. click-edge CPU ray。
2. broad-phase bounds。
3. triangle narrow phase。
4. nearest world hit。
5. blank clear。
6. hidden/null/unresolved mesh 排除。
7. Gizmo / Chrome / Create pointer precedence；unavailable preview 不 pick。
8. Hierarchy/Viewport/Inspector projection都从同一 Selection 读。

### 测试

- 单 Box 命中。
- 空白清空。
- 前后两个 Box 选前者。
- 旋转/non-uniform scale。
- invisible mesh 不命中。
- unresolved mesh 不命中且单次结构化错误。
- Gizmo hovered 时不触发 picking。
- pane chrome / unavailable preview 不触发 picking。
- DPI/viewport rect offset 正确。
- 最近 hit 胜出；仅距离完全相同时按 SceneEntityId 决胜。

### Commit

`feat(editor): select scene meshes from the viewport`

---

## Batch SC-5 — Gizmo transaction 闭合

### 修改

- Gizmo observation dispatch。
- InteractionSession Gizmo state。
- SetTransform command integration。
- frame/focus/capture lifecycle。

### 工作

1. Begin 固定 SceneEntityId/before/generations。
2. Update 使用 `EditorTransaction::Preview`。
3. Commit 一个 SetTransformCommand。
4. no-op 不入 history。
5. 所有 cancel source 接入。
6. target 失效和 matrix decomposition fail 进入 cancel。
7. Undo/Redo 前 cancellation barrier。

### 测试

- 每帧 preview 可见。
- 20 次 Update 最终只有 1 个 Undo。
- Undo 回 before，Redo 回 after。
- Escape、Alt-Tab、pointer capture loss、frame abort、selection change、tool change全部恢复 before。
- 正在拖 A 时选择 B，不得写 B。
- Commit Apply 失败后 transaction idle。
- Cancel Revert 失败后 session idle并返回错误。

### Commit

`feat(editor): close gizmo preview and undo transactions`

---

## Batch SC-6 — Inspector gesture 闭合

### 修改

- Inspector surface interaction facts。
- Inspector intent dispatcher。
- InteractionSession Inspector state。
- Command stack cancel cleanup。
- Inspector integration tests。

### 工作

1. 移除 dispatcher 独立生命周期 owner。
2. Begin/Update/Commit/Cancel 全部通过 session。
3. pointer leave control = Cancel。
4. property owner 本帧消失 = Cancel。
5. selection/document/tool/modal/frame中断 = Cancel。
6. 离散编辑一条命令。
7. 连续编辑同 merge key。
8. Error scope guard 保证 merge 释放。

### 测试

- bool/enum 离散 edit。
- float/float3 连续 edit。
- drag out。
- release out。
- focus loss。
- filter/selection 使 control 消失。
- frame abort。
- update command error。
- redo branch在成功 Cancel 后恢复。
- save point在成功 Cancel 后恢复。
- Revert 失败时 merge 释放且 `IsDirty()==true`。
- 每条路径结束 `IsMergeGestureActive()==false`。

### Commit

`fix(editor): make inspector edit gestures cancellation-safe`

---

## Batch SC-7 — 正式 Box 与重复 Create

### 新增

- Box source/cooked mesh/material。
- built-in editor asset constants。
- `CreateMeshEntityCommand`。
- create placement request/dispatcher。

### 修改

- Create deck capabilities。
- Scene controls projector/dispatcher。
- Viewport pointer arbiter。
- resource registration/bootstrap。
- tests/CMake。

### 工作

1. 通过正式 cook pipeline 生成 Box。
2. 稳定 AssetId。
3. Create tool slot启用。
4. Box enabled；其余 type disabled。
5. 激活 Create 即武装默认 Box；placement 不读取、不要求 `contextDeckExpanded`。Deck 可见时 Box 为 selected，其余 disabled。
6. Viewport click计算 construction plane。
7. 每 click fresh ID + fresh command。
8. Execute 成功后 auto-select。
9. Create 保持 active。
10. Undo reconcile selection；Redo 不抢选择。

### 测试

- 连续创建 1、2、10、100 个 Box。
- 每个 SceneEntityId 唯一。
- 每个 MeshRenderer 指向正式 Box AssetId。
- 第二次创建不报 AlreadyExists。
- 100 次 Undo/Redo完整。
- Undo 后创建新 Box正确截断 redo branch。
- Apply 中间失败无半实体。
- disabled type无 intent、无日志。
- Context Deck 折叠时仍可连续放置 Box；选中 Create 不自动展开 Deck。
- preview mesh AssetId从未出现在 Create Box command。
- Save/Load 后 Box 仍可解析与渲染。

### Commit

`feat(editor): create repeatable box entities through scene history`

---

## Batch SC-8 — Duct Unsaved Changes 对话框

### 新增

- `editor_dirty_document_dialog.{h,cpp}`

### 修改

- pending close surface。
- modal semantic tests/visual fixture。

### 工作

1. 保留原 pending-close state machine。
2. body 改用 `DuctStructuredModal`；抽出 `ResolveDuctStructuredModalRegions`，Unsaved 与 Reset Workspace 共用。
3. Duct warning icon、文档名、错误区、footer canvas `DuctButton`。
4. Save/Discard/Cancel typed result。
5. Enter/Escape/default focus。
6. 打开前 Cancel active gesture。
7. 删除过期 MessageModal recipe 本体、调用和对应测试 residue。

### 门禁

- 视觉与现有 Duct token一致。
- Discard不可被 Enter 触发。
- Save error留在 modal并展示。
- Modal close不绕过 pending-close transaction。

### Commit

`refactor(editor): use a structured dirty-document dialog`

---

## Batch SC-9 — 增量 Output Log

### 新增

- recent log revision/delta API。
- `EditorOutputLogStore`。

### 修改

- product surface。
- output log projector/surface。
- log tests/benchmarks。
- 本计划 §5.12 / 本批次合同（去掉通用 latch）。

### 工作

1. Product frame path移除 full snapshot。
2. source revision unchanged直接复用 store/projection。
3. delta append/eviction reset；live window 前缀淘汰时 trim，不整窗重格式化。
4. channel intern/count增量维护。
5. filter key cache。
6. visible row window。
7. 审计产品帧 `DUCT_LOG_*`：若有稳定条件每帧写 ring，在 owner 改为 sticky 状态；否则不加 latch 类型。
8. Fatal/Error 保持独立顺序。
9. Store `SyncStats` 作为 idle 门禁；可选 core-log benchmark 比较 Query 与 Snapshot。

### 性能门禁

Idle、无新日志、UI 不变时：

- 0 recent-entry copy。
- 0 timestamp format。
- 0 channel sort。
- 0 filtered-index rebuild。
- 0 OutputLog-owned heap allocation。
- 只有可见行进入 row draw。

600 idle Sync、logger 安静：

- `reusedIdle == true`。
- ring `nextSequence` 不变。
- sticky viewport unavailable 不写入 ring（status bar 拥有当前状态）。

### Commit

`perf(editor): make output log updates incremental`

---

## Batch SC-10 — 全链集成、清理与文档

### 工作

1. 跑全量单元测试、Windows editor build、GPU manual gate。
2. 全仓搜索并删除：
   - post-pane Gizmo tick；
   - direct selection writes；
   - Panel Q/W/E/R bindings；
   - Create command cache/reuse；
   - 过期 MessageModal recipe pending-close usage；
   - product full recent snapshot；
   -旧失败计划术语和测试。
3. 更新 architecture 文档中的 owner、入口与生命周期。
4. 若 architecture front-matter 受影响，跑 archmap gate。
5. 将本计划完成后移入 archive，不能继续留在 active plans。
6. 记录真实性能 before/after，不写没有测量的 FPS 宣称。

### Commit

`docs(editor): record the closed scene editing path`

---

## 8. 目标文件清单

### 新增

```text
editor-app/app/product/interaction/editor_scene_edit_coordinator.h
editor-app/app/product/interaction/editor_scene_edit_coordinator.cpp
editor-app/app/product/interaction/editor_scene_interaction_session.h
editor-app/app/product/interaction/editor_scene_interaction_session.cpp
editor-app/app/product/interaction/editor_selection_controller.h
editor-app/app/product/interaction/editor_selection_controller.cpp
editor-app/app/product/diagnostics/editor_output_log_store.h
editor-app/app/product/diagnostics/editor_output_log_store.cpp
editor-app/app/workbench/viewport/editor_viewport_picker.h
editor-app/app/workbench/viewport/editor_viewport_picker.cpp
editor-app/app/workbench/document/editor_dirty_document_dialog.h
editor-app/app/workbench/document/editor_dirty_document_dialog.cpp
engine/rendering/scene_renderer/builtin_assets.h
engine/application/application.cpp
engine/ui/editor_documents/create_mesh_entity_command.h
engine/ui/editor_documents/create_mesh_entity_command.cpp
resources/engine/editor_box.ductmesh
resources/engine/editor_box.ductmat
```

### 重点修改

```text
engine/ui/dgui/dgui_canvas.h
engine/ui/dgui/dgui_canvas.cpp
engine/ui/dgui/dgui_gizmo.h
engine/ui/dgui/dgui_gizmo.cpp
engine/ui/editor_widgets/editor_gizmo.h
engine/ui/editor_widgets/editor_gizmo.cpp
engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h
engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.cpp
engine/ui/editor_surfaces/editor_inspector_surface.h
engine/ui/editor_surfaces/editor_inspector_surface.cpp
engine/ui/editor_surfaces/editor_scene_context_deck_surface.h
engine/ui/editor_surfaces/editor_scene_context_deck_surface.cpp
engine/ui/editor_framework/editor_builtin_actions.cpp
engine/ui/editor_framework/editor_input_system.*
engine/ui/editor_framework/editor_command_stack.*
engine/ui/editor_tools/editor_tool.*
engine/ui/editor_tools/editor_tool_manager.*
engine/ui/editor_tools/gizmo_tool_base.*
editor-app/app/product/editor_domain_session.*
editor-app/app/product/composition/editor_scene_product_units.*
editor-app/app/product/dispatch/editor_hierarchy_intent_dispatcher.*
editor-app/app/product/dispatch/editor_inspector_intent_dispatcher.*
editor-app/app/product/dispatch/editor_scene_controls_intent_dispatcher.*
editor-app/app/product/projection/editor_scene_controls_projector.*
editor-app/app/product/projection/editor_output_log_projector.*
editor-app/app/product/editor_product_surface.*
editor-app/app/workbench/editor_workbench.*
editor-app/app/workbench/document/editor_pending_close_surface.*
engine/core/log/recent_log.h
engine/core/log/log.cpp
engine/ui/editor_surfaces/editor_output_log_surface.*
```

最终以 `rg` 和 include graph核实真实消费者；禁止为了匹配本清单而创建没有 product consumer 的空文件。

---

## 9. 测试矩阵

## 9.1 Input

- Viewport focus + W：Move，一次。
- RMB+W：Forward，无 Move。
- RMB+E：Up，无 Rotate。
- RMB+Q：Down，无 Select。
- TextInput active + W/E/R/Q：无工具切换。
- 其他 pane focused：无工具切换。
- modal open：无工具切换。
- key repeat：不重复重新激活同一工具。
- tool change active gesture：先 Cancel 后切换。

## 9.2 Selection/Picking

- 命中前方 mesh。
- 空白 Clear。
- Hierarchy 后 Inspector/Gizmo同帧读取一致。
- Viewport 后 Hierarchy selection样式一致。
- invisible、unresolved、behind-camera不选。
- 重叠 mesh选择最近 triangle hit。
- Viewport offset/DPI/resize。
- Gizmo hovered/active不 pick。
- Create active不 pick。

## 9.3 Gizmo

- Move/Rotate/Scale 可见且位于 Viewport。
- 每帧 preview。
- 1 drag = 1 Undo。
- no-op = 0 Undo。
- Undo/Redo。
- Escape。
- pointer capture loss。
- Window focus loss。
- viewport focus loss。
- selection/tool/document变化。
- modal open。
- frame abort。
- target deleted。
- invalid matrix。
- device-lost导致 frame abort。

## 9.4 Inspector

- 离散 bool/enum。
- 连续 float/float3。
- drag out cancel。
- release out cancel。
- focus loss cancel。
- selection change cancel。
- control disappears cancel。
- frame abort cancel。
- active command error cleanup。
- redo branch/save point 在成功 Cancel 后恢复。
- Revert 失败时 merge 释放且文档保持 dirty。
- 任意结束路径 merge idle。

## 9.5 Create

- Box enabled，其余显示 disabled。
- disabled type 0 intent。
- Create 激活且 Deck 折叠：Viewport click 仍放置 Box。
- 选中 Create 不把 `contextDeckExpanded` 改为 true。
- Create 100 次 ID unique。
- create auto-select。
- Create 保持激活。
- Undo/Redo 100 次。
- undo-then-new-create截断 redo。
- resource refs持久。
- Save/Load。
- failure rollback。
- 不引用 preview asset。

## 9.6 Modal

- Duct structured shell。
- Save default。
- Enter Save。
- Escape Cancel。
- Discard destructive且非默认。
- Save fail显示错误并保持 modal。
- 打开 modal取消活动 gesture。
- pending-close state machine不变。

## 9.7 Log/Performance

- revision unchanged fast path。
- delta append。
- ring eviction reset。
- pause/clear/search/channel/severity行为。
- 4096 entries只 draw visible rows。
- 600 idle Sync 不增长 ring、不重建 store。
- sticky 条件不每帧写 ring。
- different errors不被错误合并。
- Fatal/Error 不被 throttle 或 text-dedup 改写。
- benchmark记录 idle refresh与 changed refresh。

---

## 10. 对抗性审计

| 攻击场景 | 旧模型风险 | 新模型必须表现 |
|---|---|---|
| RMB 按住 W，鼠标恰好在 Viewport | 同时 Move + Forward | 只有 Forward |
| RMB 按住 E | Rotate + Up | 只有 Up |
| RMB 按住 Q | Select + Down，容易遗漏 | 只有 Down |
| Inspector 正拖动，点击 Hierarchy | merge target漂移/悬空 | 先恢复 Inspector before，再切 Selection |
| Gizmo 拖 A 时脚本/Undo 删除 A | runtime handle失效 | 用 SceneEntityId校验，Cancel并释放 transaction |
| Gizmo 正拖动时 Alt-Tab | release丢失，preview永久留下 | WindowFocusLost Cancel |
| Inspector 控件因 selection/filter消失 | Surface不再发 Commit/Cancel | owner heartbeat缺失，EndFrame Cancel |
| Frame 在 preview 后抛错 | Abort当End，preview残留 | Abort统一 Cancel |
| Cancel merge时 Revert失败 | merge一直 active，Undo/Redo永久被堵 | cleanup-guaranteed reset + structured error |
| Create 第二次点击 | 复用 ID/command，AlreadyExists | fresh ID + fresh command |
| Undo Create 后 Redo | 重分配 ID、引用失效 | 同一 ID/AssetId重建 |
| Undo 后新建 | 旧 redo branch残留 | command stack正式截断 |
| Create Box 资源未加载 | 半实体或 preview mesh fallback | 命令前 validation；失败无 mutation |
| Gizmo overlay不在正确 pane | 画到别的 window或不可见 | canvas绑定 draw target，scope mismatch hard error |
| Output Log 无新数据 | 每帧 copy/format/filter | revision fast path零重建 |
| 同一 preview error持续 | 每帧新增 warn | owner 持有 sticky 状态；ring 不增长 |
| 不同资产同时报错 | 全局 throttle吞信息 | 不引入 throttle；各自独立写 ring |
| Modal 打开时拖动仍在进行 | 背景 Scene继续 mutate | ModalOpening cancellation barrier |

---

## 11. 性能验证

不能只看最终 FPS。必须拆成可归因指标。

### 11.1 Instrumentation

使用长期有意义的 profiler counters，不加临时布尔：

```text
editor.output_log.revision_checks
editor.output_log.delta_reads
editor.output_log.entries_copied
editor.output_log.entries_formatted
editor.output_log.filter_rebuilds
editor.output_log.rows_drawn
editor.viewport.pick_requests
editor.viewport.pick_candidates
editor.viewport.pick_triangles_tested
editor.scene.active_interaction
```

### 11.2 场景

1. Empty Scene，Output Log 关闭，600 idle frames。
2. Empty Scene，Output Log 打开，4096 existing entries，600 idle frames。
3. 每 60 帧新增 1 条日志。
4. sticky viewport unavailable 持续 600 帧（ring 不增长）。
5. 100 Box scene，正常导航。
6. 100 Box scene，连续 picking。
7. Gizmo 5 秒拖动。
8. Inspector float3 5 秒拖动。

### 11.3 门槛

- Idle log counters满足本计划零重建要求。
- Picking只在 click增长。
- Gizmo/Inspector每帧 preview不增长 Undo history。
- 稳定 warning不增长 recent ring。
- 记录 before/after CPU frame p50/p95、allocation和lock counters；不得用肉眼“感觉更快”代替。

---

## 12. 构建与门禁命令

Windows 默认：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
```

局部测试使用 `ctest -R`，但每个 batch 合并前至少跑相关 bundle；SC-10 必须跑全量。

Linux portability：

```powershell
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

GPU/manual gate使用仓库既有 GPU preset与 strict-no-skips runner；Gizmo 可见性、Viewport resize/DPI、真实 Box render必须提供本地证据。

架构文档变化时：

```powershell
python -m archmap.cli check
python -m archmap.cli generate
python -m archmap.cli check --generated
python -m pytest tools/archmap/tests -q
```

命令以仓库实际脚本入口为准，不新造第二套 runner。

---

## 13. 完成定义

只有以下全部成立，才能称为“场景编辑主链闭合”：

- [ ] Viewport 点击 Mesh 选中，点击空白清空。
- [ ] Hierarchy、Viewport、Inspector、Gizmo共享同一 selection。
- [ ] Selection 只有一个写 owner。
- [ ] Move/Rotate/Scale Gizmo 可见，且由 Viewport canvas/draw list绘制。
- [ ] W/E/R 不再与 navigation冲突；Q 同型冲突一并消除。
- [ ] Gizmo 1 drag = 1 Undo。
- [ ] Gizmo 所有中断恢复 before。
- [ ] Inspector 所有结束/中断路径关闭 merge。
- [ ] Create UI 没有删减或重排。
- [ ] 只有 Box 可用，其余类型可见 disabled。
- [ ] 激活 Create 即武装 Box；Context Deck 折叠时仍可放置；选中 Create 不自动展开 Deck。
- [ ] Box 可连续创建 100 次，无 ID/资源/命令复用。
- [ ] Create Undo/Redo、save/load成立。
- [ ] Unsaved dialog 使用 `EditorDirtyDocumentDialog` + `DuctStructuredModal`。
- [ ] Output Log idle frame不全量重投影。
- [ ] sticky warning/error 不每帧写入 logger ring。
- [ ] 全量测试、Windows build、WSL portability、GPU/manual gate通过。
- [ ] 无兼容层、无临时状态、无 preview asset冒充正式资源。
- [ ] 旧错误路径、测试、注释和计划残留已删除。
- [ ] 架构文档与真实 product path一致。

---

## 14. 最后裁决

本计划最关键的不是“把 Gizmo 画出来”，而是把 **owner 与中断合同**立住：

- Viewport owns draw。
- Coordinator owns mutation entry。
- InteractionSession owns continuous lifetime。
- SelectionController owns selection writes。
- CommandStack owns persistent history。
- OutputLogStore owns incremental presentation state。

只要这五个 owner 不再被绕过，当前报告的 WER/WASD、Gizmo 不可见、Create 第二次失败、Inspector merge 悬空和每帧日志重建会在同一套架构中一起消失；若继续在旧调用顺序上补条件，这些问题只会换一种形式再次出现。
