<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# batch-e6-pr9 — P4 Gizmo 父矩阵 API + E6.8 ImGuizmo Adapter + Transform Tools（可执行 spec）

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-06-23
> 上游：`docs/plans/batch-e6-editor-platform-foundation-plan.md` §3.0 P4、§11.2–§11.4（Transaction + SetTransformCommand）、§15（E6.8 全文）、§25 PR 9。
> 本 PR 在 §25 序列里是 **PR 9**，依赖 **PR 1**（命令模型 + `SceneCommandContext`）、**PR 2**（widgets 层就位）、**PR 3**（theme `GizmoX`/`GizmoY`/`GizmoZ` color role —— gizmo 颜色来自运行时 token，非硬编码）、**PR 7b**（多选 + `SceneEntityId` 寻址 + tool action）。
> 按 §25 序列 PR 3 远早于 PR 9 合入，此处显式声明只为契约完整性。
> 它通过 Duct adapter 接入 ImGuizmo，让 Transform Gizmo 成为 ToolManager 的一部分，并修正 gizmo transform API 串入父世界矩阵。
> **本 PR 做 gizmo parent-matrix API + ImGuizmo adapter + Translate/Rotate/Scale tools + transaction + SetTransformCommand，不做 mouse picking / multi-viewport。**

---

## 0. 范围

### 0.1 范围内

- **P4**：`ComposeWorldMatrix(local, parentWorld)` / `DecomposeWorldMatrixToLocal(world, parentWorld)` 带 parentWorld 参数。
- parentWorld 新鲜度规则（读取前确保当前帧 world transform 已更新）。
- `EditorGizmo` adapter（封装 ImGuizmo，header 只出现在 `editor_widgets` implementation）。
- `EditorViewGizmo`（viewport 右上角 orientation widget，draw-only seam）。
- `EditorToolManager`（最小版：注册/激活/当前 tool）。
- `TranslateTool` / `RotateTool` / `ScaleTool`（用 `EditorGizmo`）。
- `EditorTransaction`（Begin/Preview/Commit/Cancel）。
- `SetTransformCommand`（吃 `IEditorCommandContext&`，向下转型 `SceneCommandContext`，用 `SceneEntityId` 寻址）。
- gizmo 拖拽生成一次 undo command。
- W/E/R tool 切换（消费 PR 7b 的 `duct.action.tool.*`）。
- compile-boundary 测试（ImGuizmo header 仅出现在 `editor_widgets` implementation）。

### 0.2 范围外

- ❌ 不做 mouse picking / selection outline——E9。
- ❌ 不做 ImViewGizmo 点击切换 Front/Back/...——draw-only seam，点击交互后续。
- ❌ 不做 snap-to-grid UI（gizmo API 预留 `snapEnabled` / `snapValue`，但 snap 配置 UI 后续）。
- ❌ 不做多 gizmo 同时操作多选（E6 操作 primary selected；多选批量 transform 后续）。
- ❌ 不引入 ImPlot / imnodes / ImSequencer——§5.2 未来边界库。
- ❌ 不改 scene renderer / frame graph——gizmo 走 ImGui draw list（ImGuizmo 自带），不进 scene pass。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md` —— Non-Negotiable Rules 第 4 条（不得用 shortcut 顶里程碑：P4 父矩阵是前置）、Code Conventions。
2. `docs/architecture/CODEBASE_REALITY.md` —— 确认 scene transform / world transform 现状。
3. `docs/plans/batch-e6-editor-platform-foundation-plan.md` §3.0 P4（父矩阵 API + 新鲜度规则）、
   §11.2–§11.4（Transaction + SetTransformCommand + gizmo transaction 流程）、§15（E6.8 全文 + §15.5 父矩阵注记）、
   §19.4（compile-boundary 测试）、§20.3（`duct_editor_tools` 依赖）、§22.10（跳过 P4 后果）、§25 PR 9 gate。
4. 现状核对（只读，逐一确认数据源存在）：
   - `engine/scene/systems/compute_world_transforms.cpp:100`（`worldMatrix = parentWorld * local`——世界矩阵数据源已存在）。
   - `engine/scene/components/transform.h`（`scene::Transform`——本地 TRS，带 `DUCT_REFLECT()`）。
   - `engine/core/math/transform.h`（`math::Transform`——高层 TRS helper，`ToMat4()`/`TryFromMat4()`）。
   - `engine/core/math/`（`float4x4::TRS()` 合成 + `TryDecompose()` 分解已存在）。
   - `engine/scene/scene_world.h:43`（`GetSceneId`）、`:45`（`FindBySceneId`）——SceneEntityId 寻址。
   - PR 1 的 `IEditorCommandContext` / `SceneCommandContext` / `IEditorCommand`。
   - PR 7b 的 `EditorSelection`（primary + set）+ `SceneEntityId` 寻址。
   - PR 2 的 `duct_editor_widgets` 层（ImGuizmo adapter 落点）。
   - `EditorViewportRect`：来自现有 `ViewportPanel` 的 content rect（PR 2 接触过的 ViewportPanel 已记录
     content size / mouse-inside 状态，`editor_viewport_panel.h` 或等价）。若现有类型不叫 `EditorViewportRect`，
     本 PR 在 `editor_framework` 或 `editor_widgets` 定义它（x/y/width/height），不要复用 backend 类型。

### 1.2 完成后报告

- 被改文件清单（gizmo adapter + tools + transaction + SetTransformCommand + tool manager + compile-boundary 测试）。
- 声明：ImGuizmo header 仅出现在 `editor_widgets` implementation；gizmo 带父实体正确 world↔local；
  gizmo 拖拽生成一次 undo command；命令用 SceneEntityId 寻址不存 EntityHandle。
- §7 验收清单逐条勾选。

---

## 2. P4 Transform Matrix Helper（plan §3.0 P4 / §15.5）

### 2.1 现状（数据源已存在）

```text
scene::LocalToWorld 组件由 ComputeWorldTransforms 计算（compute_world_transforms.cpp:100 worldMatrix = parentWorld * local）。
注意两个 Transform 类型（勿混淆）：
  - scene::Transform 是 scene component 的本地 TRS（engine/scene/components/transform.h，带 DUCT_REFLECT()）。
  - math::Transform 是 core math 层的高层 TRS helper（engine/core/math/transform.h，带 ToMat4()/TryFromMat4()）。
math::float4x4 已有 TRS() 合成与 TryDecompose() 分解，可复用，但 gizmo API 的输入输出用 scene::Transform。
```

### 2.2 冲突

§15.5 原 `ComposeTransformMatrix(Transform)` / `DecomposeTransformMatrix(matrix)` 只吃单个本地 Transform，没有父矩阵参数。
gizmo 在世界空间编辑后按此签名直接 decompose 成 local 写回，**带父实体会算错**。数据通路在，但 API 形状会绕开它。

### 2.3 修订 API（显式接收 parentWorld）

```cpp
// 本地 TRS -> 世界矩阵：parentWorld 来自父实体的 scene::LocalToWorld（根实体传 Identity）。
// 内部用 math::float4x4::TRS(position, rotation, scale) 合成本地，再左乘 parentWorld。
[[nodiscard]] auto ComposeWorldMatrix(const scene::Transform& localTransform,
                                       const math::float4x4& parentWorld)
    -> Result<math::float4x4>;

// gizmo 世界矩阵 -> 本地 TRS：先用 parentWorld 的逆把 world 转回 local，再 TryDecompose。
// math::float4x4::TryDecompose 已存在，拒绝 shear/reflection 时返回 Err（不静默吞掉）。
[[nodiscard]] auto DecomposeWorldMatrixToLocal(const math::float4x4& worldMatrix,
                                                const math::float4x4& parentWorld)
    -> Result<scene::Transform>;
```

### 2.4 parentWorld 新鲜度规则（必须遵守）

```text
读取 parent LocalToWorld 前，必须确保当前帧的 world transform 已由 ComputeWorldTransforms 计算完成。
若 parent LocalToWorld 缺失或其 TransformDirty 未清，返回 Err 或显式触发 world-transform 更新路径，
不得读取 stale LocalToWorld 后继续写回 local Transform（否则父变换同帧改动会让 child 写回错位）。
```

### 2.5 调用方流程

```text
取 primary selected SceneEntityId -> FindBySceneId -> EntityHandle
取该实体本地 Transform 和父 LocalToWorld（无父则 Identity）
ComposeWorldMatrix(local, parentWorld) -> 喂给 EditorGizmo 的 objectMatrix
gizmo 编辑产出新的世界 objectMatrix
DecomposeWorldMatrixToLocal(newWorld, parentWorld) -> 新本地 Transform
进入 §4 transaction：SetTransformCommand(SceneEntityId, before, after)
```

---

## 3. EditorGizmo Adapter（plan §15.2 / §15.3）

### 3.1 新 adapter 落点

```text
engine/ui/editor_widgets/
  editor_gizmo.h          （EditorGizmo 公共 API，不暴露 ImGuizmo 类型）
  editor_gizmo.cpp        （ImGuizmo header 只在此 implementation）
  editor_view_gizmo.h
  editor_view_gizmo.cpp
```

### 3.2 API

```cpp
enum class EditorGizmoOperation { Translate, Rotate, Scale };
enum class EditorGizmoMode { Local, World };

struct EditorGizmoDrawDesc {
    math::float4x4 view;
    math::float4x4 projection;
    math::float4x4 objectMatrix;
    EditorGizmoOperation operation;
    EditorGizmoMode mode;
    EditorViewportRect viewportRect;
    bool snapEnabled = false;
    math::float3 snapValue{};
};

struct EditorGizmoResult {
    bool hovered = false;
    bool active = false;
    bool started = false;
    bool changed = false;
    bool ended = false;
    math::float4x4 objectMatrix{};
};

class EditorGizmo {
public:
    [[nodiscard]] auto Draw(const EditorGizmoDrawDesc& desc)
        -> Result<EditorGizmoResult>;
};
```

### 3.3 ViewGizmo（plan §15.6，draw-only seam）

```text
Viewport 右上角 orientation gizmo
后续支持点击切换 Front / Back / Left / Right / Top / Bottom
E6 只做 draw-only seam（显示朝向，不接点击交互）
```

---

## 4. Transaction + SetTransformCommand（plan §11.2–§11.4）

### 4.1 EditorTransaction（document-scoped，P1 修订）

> P1 修订：原 `Begin(desc)` / `Commit(command)` 没有接收 `IEditorDocument&` / `EditorCommandStack&` /
> `IEditorCommandContext&`，无法定义 undo 的真实落点。执行者会猜出"preview 已改 ECS，commit 只 push 不 apply"
> 或"commit 每次 re-apply"两种不一致状态。现钉死 transaction 是 **document-scoped**：

```cpp
// 事务描述：Begin 时传入，仅作 label（undo 栈显示 / diagnostic 用）。
struct EditorTransactionDesc {
    std::string_view label;   // 如 "Transform Entity"
};

// 预览变更接口：拖拽期间每帧 preview，必须可回滚（§11.5）。
// 实现者在此接口里把 mutation 写入 ECS 并标 dirty；Cancel/下一帧 Preview 前回滚上一帧。
class IEditorPreviewMutation {
public:
    virtual ~IEditorPreviewMutation() = default;
    [[nodiscard]] virtual auto Apply() -> Result<void> = 0;    // 写入预览值
    [[nodiscard]] virtual auto Revert() -> Result<void> = 0;   // 回滚到 preview 前
};

class EditorTransaction {
public:
    // document-scoped：Begin 绑定到具体 document，后续 Commit 把 command 推进该 document 的 command stack。
    [[nodiscard]] auto Begin(IEditorDocument& document, EditorTransactionDesc desc) -> Result<void>;
    // Preview mutation 由 transaction owning（unique_ptr，方案 A）——避免 borrowed 栈临时悬空。
    // 每次 Preview 前 transaction 自动 Revert 上一次 owned preview mutation，然后 Apply 新的。
    // gizmo 的 preview mutation 是一次拖拽事务里的内部对象，由 transaction owning 生命周期最清晰。
    [[nodiscard]] auto Preview(std::unique_ptr<IEditorPreviewMutation> mutation) -> Result<void>;
    // Commit：先 Revert last owned preview（恢复到 before），再 Execute(command, ctx)（push + Apply after）。
    //   对绝对值命令：Revert 后 Apply(after) == preview 末态，幂等无副作用。
    //   清除 owned preview；退出 active。
    [[nodiscard]] auto Commit(std::unique_ptr<IEditorCommand> command) -> Result<void>;
    [[nodiscard]] auto Cancel() -> Result<void>;               // 回滚 preview，不 push command
    [[nodiscard]] bool IsActive() const noexcept;
};
```

#### 4.1.1 状态语义（必须钉死，否则 preview/commit 错乱）

```text
Begin(document, desc):
  记录 document_ = &document；标记 active；owned preview = nullptr。
  不动 ECS。

Preview(unique_ptr<IEditorPreviewMutation> mutation):
  要求 active。
  若 owned preview 非空：先 owned->Revert() 回滚上一帧预览，再析构旧 mutation。
  mutation->Apply() 写入预览值到 ECS + mark dirty。
  owned preview = std::move(mutation)（transaction 拥有所有权）。
  不 push command。
  单一机制：EditorTransaction owns last preview mutation（unique_ptr），每次 Preview 前自动 Revert+析构上一次。
  **不**留"或由调用方保证 preview 幂等"灰区；**不**用 borrowed 指针（避免栈临时悬空）。

Commit(unique_ptr<IEditorCommand> command):
  要求 active。若 owned preview 非空：先 owned->Revert() 回滚 preview（恢复到 before），析构 owned。
  Execute(command, document.CommandContext()):
    push command 到 document.CommandStack()；调 command.Apply(ctx)（设 after）。
  对绝对值命令：Revert 后 Apply(after) == preview 末态，幂等无副作用。
  对增量命令：执行者须保证 command.Apply 结果 == preview 末态，否则 commit 会双倍增量——
    E6 的 SetTransformCommand 是绝对值，无此问题。
  dirty/savepoint：Execute 后 document 标 dirty（command stack 在 savepoint 之后）。
  owned preview = nullptr；退出 active。

Cancel():
  要求 active。若 owned preview 非空：owned->Revert() 回滚 preview，析构 owned。
  不 push command；退出 active。

Document close 时若有 active transaction：EditorHost/Document 必须调 Cancel（§11.5）。
Dirty preflight 失败时不得修改 ECS 值（Preview/Commit 前检查）。
```

### 4.2 SetTransformCommand（plan §11.3）

> 与 §11.0 一致：命令吃 `IEditorCommandContext&`，内部向下转型到 `SceneCommandContext` 取 `SceneWorld`。
> 命令以 `core::SceneEntityId` 寻址（不存 frame-local `EntityHandle`）——inspector 已落地范式，直接复用。

```cpp
class SetTransformCommand final : public IEditorCommand {
public:
    SetTransformCommand(core::SceneEntityId entityId,
                        scene::Transform before,
                        scene::Transform after);

    [[nodiscard]] auto Apply(IEditorCommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Revert(IEditorCommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override;

private:
    // ctx 向下转型到 SceneCommandContext；类型不符返回 Err，不静默 fallback。
    // 经 SceneWorld::FindBySceneId(entityId_) 解析回当前 EntityHandle 再写 Transform。
    core::SceneEntityId entityId_{};
    scene::Transform before_{};
    scene::Transform after_{};
};
```

### 4.3 Gizmo Transaction 流程（plan §11.4，document-scoped）

```text
Gizmo begin
  resolve primary selected SceneEntityId
  snapshot Transform before
  Begin(activeSceneDocument, "Transform Entity")   // 绑定到 active document

Gizmo drag
  preview mutation 写 Transform 到 ECS + mark dirty
  viewport redraw

Gizmo end
  snapshot Transform after
  Commit(SetTransformCommand(entityId, before, after))
    -> activeSceneDocument.CommandStack().Execute(cmd, activeSceneDocument.CommandContext())
    -> push + Apply(after)（幂等，preview 已设 after）
    -> document dirty

Gizmo cancel
  preview mutation.Revert() 回滚到 before + mark dirty
  Cancel()（不 push command）
```

### 4.4 Transaction 规则（plan §11.5）

```text
Preview mutation 必须可回滚。
Commit 产生真实 command。
Command 用 SceneEntityId 寻址。
Transform dirty 协议在 preview / apply / revert 都执行。
Dirty preflight 失败时不得修改 ECS 值。
Document close 时必须结束或取消 active transaction。
```

---

## 5. Tool 对接（plan §15.4）

```text
EditorToolManager（最小版：注册/激活/当前 tool）
  SelectTool / TranslateTool / RotateTool / ScaleTool

TranslateTool  -> uses EditorGizmo Translate
RotateTool     -> uses EditorGizmo Rotate
ScaleTool      -> uses EditorGizmo Scale

W/E/R tool 切换：消费 PR 7b 的 duct.action.tool.translate/rotate/scale
Q -> select tool
```

---

## 6. CMake target（plan §20.3）

```text
duct_editor_tools
  depends: duct_core, duct_scene, duct_editor_framework, duct_editor_widgets, duct_editor_documents
```

归属明细（必须钉死，避免 target 成环）：
- `SetTransformCommand`：**PR 9 新增到** `duct_editor_documents`（PR 1 §11.0 规则：scene-specific 命令在 documents；
  PR 1 时该命令尚不存在，本 PR 首次实现）。
- `EditorTransaction`：实现归属 `duct_editor_framework`（通用机制，与 `EditorCommandStack` 同层；PR 1 §3.1
  只前向声明接口，本 PR 填实现）。`duct_editor_tools` 消费它驱动 gizmo 拖拽事务。
- `EditorToolManager` / `TranslateTool` / `RotateTool` / `ScaleTool` / `SelectTool`：归属 `duct_editor_tools`。
- `EditorGizmo` / `EditorViewGizmo`：归属 `duct_editor_widgets`（ImGuizmo header 边界在此）。

---

## 7. 验收清单（plan §25 PR 9 gate）

- [ ] `ComposeWorldMatrix(local, parentWorld)` / `DecomposeWorldMatrixToLocal(world, parentWorld)` 已实现，带 parentWorld 参数。
- [ ] parentWorld 新鲜度规则已遵守（读取前确保当前帧 world transform 已更新 / stale 时返回 Err）。
- [ ] `EditorGizmo` adapter 已实现，ImGuizmo header 仅出现在 `editor_widgets` implementation。
- [ ] `EditorGizmo` 公共 header 不暴露 ImGuizmo 类型。
- [ ] `TranslateTool` / `RotateTool` / `ScaleTool` 已实现，用 `EditorGizmo`。
- [ ] `EditorToolManager` 最小版落地（注册/激活/当前 tool）。
- [ ] W/E/R/Q tool 切换工作（消费 PR 7b tool action）。
- [ ] `EditorTransaction` 已实现，**document-scoped**：`Begin(IEditorDocument&, desc)` 绑定 document，`Commit(command)` 内部调 `document.CommandStack().Execute(cmd, document.CommandContext())`。
- [ ] Commit 对绝对值命令幂等（preview 末态 == Apply 结果），无双倍增量。
- [ ] Cancel 回滚 preview、不 push command；document close 时 active transaction 被 Cancel。
- [ ] `SetTransformCommand` 已实现（吃 `IEditorCommandContext&`，向下转型 `SceneCommandContext`，用 `SceneEntityId` 寻址）。
- [ ] gizmo 拖拽生成一次 undo command（不是每帧一个）。
- [ ] undo/redo 能恢复 gizmo transform。
- [ ] 新增 `duct_test_editor_tools` 覆盖"带父实体世界编辑→写回 local TRS"等值断言。
- [ ] "父变换同帧修改后编辑 child，world→local 写回正确"测试绿。
- [ ] compile-boundary 测试：ImGuizmo include 仅限 `editor_widgets` implementation（§19.4）。
- [ ] gizmo 颜色来自 theme role（PR 3 `GizmoX`/`GizmoY`/`GizmoZ`）。
- [ ] `EditorViewGizmo` draw-only seam 可见。
- [ ] watchdog 包裹的 `ctest --preset debug-nmake-no-benchmark` 全绿。

---

## 8. 测试要求（plan §19.1 / §19.4）

```text
duct_test_editor_tools（新增）：
  ComposeWorldMatrix / DecomposeWorldMatrixToLocal
    无父实体（parentWorld=Identity）-> compose/decompose round-trip 等值
    带父实体：compose(local, parentWorld) -> decompose(world, parentWorld) -> 回 local 等值
    带父实体 gizmo 世界编辑 -> 写回 local TRS 等值断言
    父变换同帧修改后编辑 child -> world→local 写回正确
    decompose shear/reflection -> 返回 Err（不静默吞掉）

  SetTransformCommand
    apply -> Transform 写入；revert -> 回 before
    ctx 类型非 SceneCommandContext -> 返回 Err
    用 SceneEntityId 寻址（FindBySceneId 往返）

  EditorTransaction
    Begin -> Preview 多次 -> Commit(SetTransformCommand) -> undo 恢复 before
    Begin -> Preview -> Cancel -> 回 before，无 command 入栈
    Document close 时 active transaction 被结束或取消

compile-boundary（§19.4）：
  ImGuizmo include 仅出现在 editor_widgets implementation（.cpp），不进 public header
  editor_tools 不直接 include ImGuizmo
  editor_framework 不依赖 editor_app
```

---

## 9. 反捷径护栏（本 PR 专属）

1. **不许用无父矩阵的 `ComposeTransformMatrix` / `DecomposeTransformMatrix`。** §3.0 P4 / §15.5：原 API 只吃单个本地 Transform，
   带父实体 gizmo 世界编辑后直接 decompose 成 local 会算错。必须用带 `parentWorld` 的新 API，world→local 反算后再写。
2. **不许读 stale `LocalToWorld`。** §15.5 新鲜度规则：读取 parent LocalToWorld 前必须确保当前帧 world transform 已更新。
   读 stale 值会让"父变换同帧改动后编辑 child"写回错位。
3. **不许让 ImGuizmo header 越过 adapter 边界。** §15.7 / §19.4：ImGuizmo header 只出现在 `editor_widgets` implementation（.cpp）。
   进 public header 或进 editor_tools 会让第三方 UI 泄漏（§22.2 风险）。`EditorGizmo` 公共 API 不暴露 ImGuizmo 类型。
4. **不许让 gizmo 拖拽每帧生成 command。** §11.4：拖拽期间是 preview（可回滚），结束时 Commit 一次 `SetTransformCommand`。
   每帧一个 command 会把 undo 栈塞满无效中间态。
5. **不许在 command 里存 `EntityHandle`。** §11.3 / §22.6：`SetTransformCommand` 用 `SceneEntityId` 寻址。
   `EntityHandle` 是 frame-local，存进 undo command 跨帧会失效。
6. **不许让向下转型静默 fallback。** `SetTransformCommand::Apply` 收到非 `SceneCommandContext` 的 ctx 必须返回 `Err`，
   不能假装成功。静默 fallback 违反 no-silent-fallback。
7. **不许让 gizmo 颜色散写常量。** §15.7：gizmo 颜色来自 theme role（PR 3 `GizmoX`/`GizmoY`/`GizmoZ`）。
8. **不许混淆 `scene::Transform` 与 `math::Transform`。** §15.5：前者是 scene component 本地 TRS（带 `DUCT_REFLECT`），
   后者是 core math helper。gizmo API 输入输出用 `scene::Transform`。

---

## 10. 完成定义（DoD）

1. P4 父矩阵 API 落地，带父实体 gizmo 世界编辑→local 写回正确。
2. `EditorGizmo` adapter 封装 ImGuizmo，header boundary 干净（compile-boundary 测试绿）。
3. Translate/Rotate/Scale tools + ToolManager + W/E/R 切换工作。
4. Transaction + SetTransformCommand 落地，gizmo 拖拽生成一次 undo command，undo/redo 恢复 transform。
5. `EditorViewGizmo` draw-only seam 可见。
6. §7 验收清单全绿。
7. 后续提示：E9 接 mouse picking / selection outline；后续批次接 snap-to-grid UI / 多选批量 transform；
   ImViewGizmo 点击切换视角后续。
