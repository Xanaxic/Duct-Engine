<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# batch-e6-pr7b — P3 Selection 多选化 + E6.5 EditorInputSystem（可执行 spec）

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-06-23
> 上游：`docs/plans/batch-e6-editor-platform-foundation-plan.md` §3.0 P3、§12（E6.5 全文）、§25 PR 7b。
> 本 PR 在 §25 序列里是 **PR 7b**，依赖 **PR 7a**（chord 数据契约 + 平台输入查询）。
> 它把 `EditorSelection` 扩成多选形状 + 用 `SceneEntityId` 寻址，并实现 `EditorInputSystem`（action map + binding registry + context 优先级）。
> **本 PR 做 selection 多选化 + action/binding registry + 内置默认绑定 + 解析，不做 keymap.json IO / 可编辑快捷键 UI（§12.7 推迟）。**

---

## 0. 范围

### 0.1 范围内

- **P3**：`EditorSelection` 从单实体 `{ ecs::EntityHandle selected; }` 扩成多实体形状（primary + set）。
- 补 `EntityHandle -> SceneEntityId` 解析点（复用现有 `SceneWorld::GetSceneId` / `FindBySceneId` + inspector 范式）。
- **E6.5**：`EditorActionRegistry`（稳定字符串名 + interned handle + 注册式）。
- `EditorActionBindingDesc`（context 在 binding 上，不在 action 上）+ `EditorBindingRegistry`（Bind + Resolve）。
- `EditorInputContext` 闭合 enum（Global/Workspace/Panel/Viewport/Gizmo/Modal/TextEditing）+ 优先级。
- `EditorActionKind`（Trigger/Continuous/Axis）。
- E6 启动时注册内置 action 全集 + 内置默认绑定全集（§12.2 / §12.4）。
- action 解析 + context 优先级 + repeat-keydown 不重复触发 undo/redo。
- 测试：多选 add/remove/primary + SceneEntityId 往返 + input action 解析 + context 优先级。

### 0.2 范围外

- ❌ 不实现 `keymap.json` load/save / action→bindings 反查 / default+user override 两层 / 重绑期冲突报告 / 可编辑快捷键 UI——§12.7 推迟 seam。
- ❌ 不实现 viewport navigation / gizmo / tool manager——那是 PR 8 / PR 9。本 PR 只注册 action 稳定名 + 绑定 chord，
  action 的实际消费方在 PR 8/9 接入。
- ❌ 不把 `EditorInputContext` 升级为注册式 `EditorInputContextId`——§12.2 YAGNI：E6 没有模块需要自定义 context。
  预留 seam（注释标注），未来 Graph/Sequencer 需要 panel-local context 时再升级。
- ❌ 不改 ImGui backend 事件路由——本 PR 在 framework 层做 action 解析，事件获取走 PR 7a 的 platform input 查询。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md` —— Non-Negotiable Rules 第 4 条（注册项身份不用闭合 enum / 不用 GUID）、Code Conventions。
2. `docs/architecture/CODEBASE_REALITY.md` —— 确认 editor selection / input 现状。
3. `docs/plans/batch-e6-editor-platform-foundation-plan.md` §3.0 P3（selection 多选化）、
   §12（E6.5 全文 + §12.2 action 注册式 + §12.3a binding + §12.4 默认绑定 + §12.5 优先级 + §12.6 规则 + §12.7 推迟 seam）、
   §22.10/§22.11（身份风险）、§25 PR 7b gate。
4. 现状核对（只读）：
   - `engine/ui/editor_framework/edit_context.h:17`（`EditorSelection { ecs::EntityHandle selected; }`——单实体、frame-local handle）。
   - `engine/scene/scene_world.h:43`（`GetSceneId`）、`:45`（`FindBySceneId`）——双向解析已存在。
   - `engine/ui/editor_panels/inspector_panel.cpp:126-130`——"命令存 SceneEntityId 不存 EntityHandle"的正确范式，直接复用。
   - PR 7a 的 `InputChord` / `FormatChord` / `ParseChord` / platform input 查询。

### 1.2 完成后报告

- 被改文件清单（selection 扩展 + action/binding registry + 内置注册 + 测试）。
- 声明：action 是稳定字符串名 + interned handle（非闭合 enum）；context 在 binding 上不在 action 上；
  `EditorInputContext` 保持闭合 enum（YAGNI，预留 seam）。
- §6 验收清单逐条勾选。

---

## 2. P3 Selection 多选化（plan §3.0 P3）

### 2.1 现状

```cpp
// engine/ui/editor_framework/edit_context.h:17 — 当前
struct EditorSelection {
    ecs::EntityHandle selected;  // 单实体、frame-local runtime handle
};
```

### 2.2 冲突

§11 / §15 的 transaction / gizmo 建在单选上；E6 自称"脊柱"却无法承载多选编辑。
**注意**：UI 状态持有 `EntityHandle` 本身没错（它是 frame-local），错在不是多选形状。

### 2.3 动作

```cpp
struct EditorSelection {
    // primary 是当前 inspector / gizmo 操作的主实体；set 是完整多选集（含 primary）。
    std::optional<ecs::EntityHandle> primary;
    std::vector<ecs::EntityHandle> selected;  // 多选集

    // SceneEntityId 解析：调用方需要持久身份时经 SceneWorld::GetSceneId(handle) 解析。
    // 命令存 SceneEntityId 不存 EntityHandle（inspector_panel.cpp:126-130 范式，直接复用）。
};
```

补 `EntityHandle -> SceneEntityId` 解析点：复用现有 `scene_world.h:43 GetSceneId` / `:45 FindBySceneId` 双向解析，
不新建机制。inspector 已是正确范式（命令存 `SceneEntityId`），直接复用。

### 2.4 门槛

`duct_test_editor_framework` 覆盖多选 add/remove/primary 解析 + SceneEntityId 往返。

---

## 3. E6.5 EditorInputSystem — action 注册式（plan §12.2）

> 设计一致性：actions **不用闭合 enum**。§8 整个论点是"未来模块通过 registry 扩展 editor，不改主循环 / 不动 core"。
> 若 `EditorActionId` 是固定枚举，每加一个 Material/Graph/Sequencer 模块就要回头改 core 的输入枚举，正好破坏这个论点。
> action 与 command 同构：**稳定字符串名 + 进程内 interned handle + 注册式**。

```cpp
enum class EditorActionKind {
    Trigger,      // 触发一次
    Continuous,   // 维持状态
    Axis,         // 标量轴（如滚轮 dy）
};

struct EditorActionId {
    std::uint64_t value = 0;
    [[nodiscard]] auto IsValid() const noexcept -> bool { return value != 0; }
    bool operator==(const EditorActionId&) const = default;
};

// action 只描述语义，不绑 context（context 在 binding 上，见 §4）。
struct EditorActionDesc {
    std::string_view stableName;   // "duct.action.viewport.move_forward"
    std::string_view displayName;  // "Move Forward"
    EditorActionKind kind;
};

class EditorActionRegistry {
public:
    // 注册时拷贝 stableName / displayName 进 registry-owned storage，不保存调用方 string_view。
    // 重复 stableName 返回 Err。
    [[nodiscard]] auto Register(EditorActionDesc desc) -> Result<EditorActionId>;
    [[nodiscard]] auto Find(std::string_view stableName) const -> Result<EditorActionId>;
};
```

### 3.1 E6 内置 action（启动时注册）

```text
duct.action.save
duct.action.undo
duct.action.redo

duct.action.viewport.navigate
duct.action.viewport.move_forward
duct.action.viewport.move_backward
duct.action.viewport.move_left
duct.action.viewport.move_right
duct.action.viewport.move_up
duct.action.viewport.move_down
duct.action.viewport.speed_boost
duct.action.viewport.adjust_speed
duct.action.viewport.focus_selection

duct.action.tool.select
duct.action.tool.translate
duct.action.tool.rotate
duct.action.tool.scale
```

> 注：原 `duct.action.viewport.adjust_fov` 已删除。FOV 改由 viewport 滚动条手动调节（UI 控件直接 setter），
> **不入 action map**——action map 只承载"输入手势→语义"，不承载数值控件的直接赋值。
> `adjust_speed` 是 Axis kind，由 RMB+滚轮驱动，实时调基础 moveSpeed 并持久化（PR 8）。
> `speed_boost` 是 Shift 按住的临时冲刺，与 `adjust_speed` 是两个独立旋钮。

---

## 4. Action Binding（plan §12.3a，context 在 binding 上）

> M2 修订：action 是语义，binding 决定它在哪个 context、用什么 chord、什么策略触发。
> 这样同一 action 可被菜单/工具栏/多个 chord 复用，并可在特定 context 禁用。

```cpp
struct EditorActionBindingDesc {
    std::string_view actionName;       // "duct.action.viewport.move_forward"，解析成 EditorActionId
    EditorInputContext context;        // 该绑定生效的 context（见 §5 优先级）
    InputChord chord;                  // PR 7a 已定义
};

class EditorBindingRegistry {
public:
    // 注册时拷贝 actionName 进 registry-owned storage。
    // Bind 时 actionName 必须能在 EditorActionRegistry 解析；未知 actionName 返回 Err
    // （keymap 文件写错 action 名时显式报错，不静默丢弃绑定）。
    [[nodiscard]] auto Bind(EditorActionBindingDesc desc) -> Result<void>;

    // 解析命中的 action。未命中是正常控制流，返回 Ok(nullopt)，不返回 Err。
    // 仅真正错误（binding 表损坏、context 非法、冲突绑定）才返回 Err。
    [[nodiscard]] auto Resolve(EditorInputContext context, const InputChord& chord) const
        -> Result<std::optional<EditorActionId>>;
};
```

---

## 5. EditorInputContext + 优先级（plan §12.2 / §12.5）

```cpp
enum class EditorInputContext {
    Global,
    Workspace,
    Panel,        // panel-local 快捷键容器；未来 Graph/Sequencer 可先挂到此，避免立刻改 enum
    Viewport,
    Gizmo,
    Modal,
    TextEditing,
    // seam：当 panel-local context 需要进一步细分（每个 graph/sequencer 实例独立）时，
    // 本 enum 升级为注册式 EditorInputContextId（与 action 同构）。
};
```

> `EditorInputContext` 暂保持闭合 enum（YAGNI）：E6 没有任何模块需要自定义输入 context；
> 这 6 个是稳定的输入路由层。未来需要时再升级为注册式——此处预留 seam，不现在建注册机器。

优先级（高 → 低）：

```text
Modal > TextEditing > Gizmo > Viewport > Panel > Workspace > Global
```

（Panel 在 Viewport 后、Workspace 前：viewport 专属交互优先于普通 panel-local 快捷键，
panel 又优先于全局 workspace/global。）

---

## 6. 默认绑定（plan §12.4）

```text
Global
  Ctrl+S      duct.action.save
  Ctrl+Z      duct.action.undo
  Ctrl+Y      duct.action.redo

Viewport
  RMB           duct.action.viewport.navigate
  RMB+W         duct.action.viewport.move_forward
  RMB+S         duct.action.viewport.move_backward
  RMB+A         duct.action.viewport.move_left
  RMB+D         duct.action.viewport.move_right
  RMB+Q         duct.action.viewport.move_down
  RMB+E         duct.action.viewport.move_up
  RMB+Shift     duct.action.viewport.speed_boost
  RMB+WheelY    duct.action.viewport.adjust_speed
  F             duct.action.viewport.focus_selection

Tools
  Q           duct.action.tool.select
  W           duct.action.tool.translate
  E           duct.action.tool.rotate
  R           duct.action.tool.scale
```

绑定把 `InputChord` 映射到 action 稳定字符串名（注册后解析成 handle），不引用 enum 成员。

---

## 7. 规则（plan §12.6）

```text
Trigger action 触发一次。
Continuous action 维持状态。
Axis action 取标量增量（如滚轮 dy），不离散触发。
Repeat keydown 不连续触发 Undo/Redo。
文本输入捕获时不触发全局快捷键。
Viewport navigation 只在 viewport 内激活。
SDL modifier bit 包装成 editor modifier abstraction（PR 7a PI-2 已补查询）。
```

---

## 8. 推迟 seam 登记（plan §12.7，明确不在 E6 做）

```text
keymap.json load/save        -> 后续批次；PR 7a 的 FormatChord/ParseChord 已为其备好 round-trip。
action -> bindings 反查       -> 重绑 UI 需要；E6 的 EditorBindingRegistry 只有正向 Bind + Resolve。
default / user-override 两层  -> reset 单条 = 删该 action 的 override；E6 只有单层内置默认。
重绑期冲突检测/报告           -> 同 chord+context 撞两个 action 时在重绑期报告；E6 不做编辑故无需。
可编辑快捷键 UI               -> 设置面板里改键；依赖以上全部。
```

E6 的 binding 层必须 serializable-ready（chord 能文本 round-trip，PR 7a 已做），但不得提前建上述机器。

---

## 9. 验收清单（plan §25 PR 7b gate）

- [ ] `EditorSelection` 已扩成多选（primary + set），不再是单实体。
- [ ] `EntityHandle -> SceneEntityId` 解析复用现有 `GetSceneId` / `FindBySceneId`，不新建机制。
- [ ] `EditorActionRegistry` 已实现（稳定字符串名 + interned handle + 注册式，非闭合 enum）。
- [ ] 注册时拷贝 string 进 registry-owned storage，不保存调用方 string_view。
- [ ] 重复 stableName 注册返回 `Err`。
- [ ] `EditorBindingRegistry` 已实现（Bind + Resolve）。
- [ ] `EditorActionBindingDesc` 的 context 在 binding 上，不在 action 上。
- [ ] `EditorInputContext` 保持闭合 enum（6 个），预留升级 seam 但不建注册机器。
- [ ] context 优先级：Modal > TextEditing > Gizmo > Viewport > Panel > Workspace > Global。
- [ ] E6 启动时注册内置 action 全集 + 内置默认绑定全集。
- [ ] action 解析命中返回 `Ok(actionId)`，未命中返回 `Ok(nullopt)`，真正错误返回 `Err`。
- [ ] repeat keydown 不连续触发 undo/redo。
- [ ] 文本输入捕获时不触发全局快捷键。
- [ ] `duct_test_editor_framework` 覆盖多选 add/remove/primary + SceneEntityId 往返。
- [ ] input action 解析 + context 优先级测试绿。
- [ ] 未实现 keymap.json IO / 可编辑快捷键（§12.7 推迟）。
- [ ] watchdog 包裹的 `ctest --preset debug-nmake-no-benchmark` 全绿。

---

## 10. 测试要求（plan §19.1）

```text
duct_test_editor_framework（扩展）：
  EditorSelection
    add 多个实体 -> set 含全部，primary 为最后加入或指定
    remove -> set 移除，若移除 primary 则 primary 清空或降级
    clear -> set 空，primary nullopt
    EntityHandle -> SceneEntityId 经 GetSceneId 往返 -> FindBySceneId 回 handle 等值

  EditorActionRegistry
    Register -> 返回有效 EditorActionId
    Find(stableName) -> 返回已注册 id
    Find(unknown) -> 返回 Err
    重复 stableName -> 返回 Err
    registry 生存过调用方析构后 string 不悬空（拷贝验证）

  EditorBindingRegistry
    Bind(actionName=已注册, context, chord) -> Ok
    Bind(actionName=未知) -> Err
    Resolve(context, 命中 chord) -> Ok(actionId)
    Resolve(context, 未命中 chord) -> Ok(nullopt)
    Resolve(高优先级 context, chord) 优先于低优先级 context 的同 chord

  repeat keydown
    Undo action 在 key repeat 时不连续触发（只触发一次）
```

---

## 11. 反捷径护栏（本 PR 专属）

1. **不许用闭合 enum 当 `EditorActionId`。** §12.2 设计一致性：每加一个模块就要改 core enum，破坏"registry 扩展"论点。
   必须用稳定字符串名 + interned handle + 注册式。
2. **不许把 context 放在 action 上。** §12.3a M2 修订：action 是语义，同一 action 可来自菜单/工具栏/快捷键，
   可在不同 context 触发或禁用。context 必须在 binding 上。
3. **不许现在就把 `EditorInputContext` 升级为注册式。** §12.2 YAGNI：E6 没有模块需要自定义 context。
   预留 seam（注释），未来 Graph/Sequencer 需要 panel-local context 时再升级。现在建注册机器是过度设计。
4. **不许让 `Resolve` 把未命中当 `Err`。** §12.3a：未命中是正常控制流，返回 `Ok(nullopt)`，
   避免输入系统遍地处理非错误。仅真正错误（binding 表损坏 / context 非法 / 冲突）才返回 `Err`。
5. **不许让 repeat keydown 连续触发 undo/redo。** §12.6：repeat keydown 不连续触发 Trigger action。
   否则按住 Ctrl+Z 会狂退。
6. **不许在本 PR 做 keymap.json IO / 可编辑快捷键。** §12.7 明确推迟：纯加法 feature，不动 chord/binding 数据结构。
   本 PR 只在 PR 7a 的 chord 契约上交付 action 注册 + 内置默认绑定 + 解析。
7. **不许新建 `EntityHandle -> SceneEntityId` 解析机制。** §3.0 P3：`GetSceneId` / `FindBySceneId` 双向齐全，
   inspector 已是正确范式，直接复用。新建是重复造轮子。

---

## 12. 完成定义（DoD）

1. `EditorSelection` 多选化，SceneEntityId 寻址复用现有机制。
2. `EditorActionRegistry` / `EditorBindingRegistry` 注册式落地，action 是稳定字符串名。
3. context 在 binding 上，优先级正确，闭合 enum + 预留 seam。
4. 内置 action + 默认绑定全集已注册，解析工作。
5. repeat keydown / 文本输入捕获规则生效。
6. §9 验收清单全绿。
7. 后续提示：PR 8 消费 viewport action（navigate / move / speed_boost / adjust_speed）实现飞行相机；
   PR 9 消费 tool action（select/translate/rotate/scale）切换 gizmo；
   后续批次接入 keymap.json IO（§12.7）时 chord 文本契约已就位。
