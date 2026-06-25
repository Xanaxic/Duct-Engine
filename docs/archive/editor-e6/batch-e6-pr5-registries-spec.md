<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# batch-e6-pr5 — E6.3 Panel / Menu / Command Registry（可执行 spec）

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-06-23
> 上游：`docs/plans/batch-e6-editor-platform-foundation-plan.md` §8（E6.3 全文）、§25 PR 5。
> 本 PR 在 §25 序列里是 **PR 5**，依赖 **PR 1**（命令上下文解耦：`EditorCommandInvokeContext` 需要 PR 1 的 `IEditorCommandContext`）。
> 它把 panel、菜单、命令注册化，未来任何 editor 模块都通过 registry 扩展 editor，而不是修改主循环。
> **本 PR 做 registry 数据结构 + 注册/查询 API + 内置 panel/command 注册，不做 layout manager（§9 单独评估是否并入）、不做完整 menu 绘制重写。**

---

## 0. 范围

### 0.1 范围内

- `EditorPanelRegistry`：注册 / 查询 / 稳定名解析，`IEditorPanel` 接口，`EditorPanelDesc`，`EditorPanelId`（interned handle）。
- `EditorMenuRegistry`：`EditorMenuItemDesc`，`DrawMainMenu`，menu item 注册。
- `EditorCommandRegistry`：`EditorCommandDesc`，`EditorCommandId`（interned handle），`IEditorCommandHandler`，
  `EditorCommandInvokeContext`，`Execute`。
- 稳定 ImGui Label 约定（`###` 后缀 stable ID）。
- E6 内置 panel 稳定名注册（Viewport / Hierarchy / Inspector / Project / Console / status_bar / stubs）。
- E6 内置 command 稳定名注册（file.save / edit.undo / edit.redo / view.reset_layout / tool.* / viewport.focus_selection）。
- 把现有 Viewport / Hierarchy / Inspector panel 适配成 `IEditorPanel` 并注册。
- 把现有 File Save / Edit Undo / Edit Redo 适配成 command handler 并注册。
- 新增测试 `duct_test_editor_registry`。

### 0.2 范围外

- ❌ 不实现 `EditorLayoutManager`（§9）——**已补开 PR 5b 专属实现**（`duct.view.reset_layout` 稳定名在本 PR 注册，
  handler 留占位；reset 实现由 PR 5b 的 `EditorLayoutManager::ResetToBuiltInDefault()` 接入）。
  （§9.7 dock 状态归属、§9.3 优先级加载在 PR 5b。）
- ❌ 不实现 ProjectSession / DocumentRegistry（PR 6c）——`EditorServices` 里对应指针保持 nullptr。
- ❌ 不实现 EditorInputSystem / action map（PR 7b）——command 的 `defaultActionName` 是字符串引用，
  action registry 在 PR 7b 填充，本 PR 只记字符串名。
- ❌ 不实现 stub panels 的内容（PR 10a）——本 PR 只注册它们的稳定名 + `PlannedStubPanel` 占位。
- ❌ 不引入 `core::StableId64`（不存在）——身份用"稳定字符串名 + 进程内 interned handle"。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md` —— Non-Negotiable Rules 第 4 条（不得用 shortcut 顶里程碑：不能用 GUID/path hash 当注册项身份）、Code Conventions。
2. `docs/architecture/CODEBASE_REALITY.md` —— 确认现有 panel / menu / command 形态。
3. `docs/plans/batch-e6-editor-platform-foundation-plan.md` §8（registry 全文 + 身份模型注记）、
   §11.0（`EditorCommandInvokeContext` vs `IEditorCommandContext` 命名区分）、§22.10/§22.11（身份风险）、§25 PR 5 gate。
4. 现状核对（只读）：
   - `engine/ui/editor_framework/`（现有 panel 基类 / menu 绘制 / command stack 形态）。
   - `editor-app/`（现有 panel 实例化 + menu 绘制位置）。
   - `engine/core/identity/`（确认 `TypedGuid` 存在但**不用于注册项**；`AssetId` / `SceneEntityId` 是持久身份）。
   - `engine/core/hash/stable_type_hash.h`（FNV-1a 可用于 interned handle 底层）。

### 1.2 完成后报告

- 被改文件清单（registry 新增 + 现有 panel/command 适配 + 测试）。
- 声明：注册项身份是"稳定字符串名 + 进程内 interned handle"，非 GUID / 非 path hash / 非 `StableId64`。
- §6 验收清单逐条勾选。

---

## 2. 身份模型（plan §8.2 注记，关键设计决策）

> panel / menu / command / action 都是**进程内注册项**，编译期已知，从不跨磁盘持久化。
> 给它们套 GUID 或 path hash 是过度设计，也违反"不要用 runtime/临时约定冒充持久身份"。
> 正确形状：**稳定字符串名 + 进程内 interned handle**。
> 字符串名（如 `"duct.viewport"`）是稳定契约，handle 是注册时换取的轻量不透明值，仅在本进程有效。
> 持久身份（asset / scene entity）才用既有 `core::AssetId` / `core::SceneEntityId`。

---

## 3. Panel Registry（plan §8.2）

```cpp
// 进程内 interned handle：注册时铸造，仅本进程有效，不序列化。
struct EditorPanelId {
    std::uint64_t value = 0;
    [[nodiscard]] auto IsValid() const noexcept -> bool { return value != 0; }
    bool operator==(const EditorPanelId&) const = default;
};

enum class EditorDockSlot { Center, Left, Right, Bottom, Floating };

struct EditorPanelDesc {
    std::string_view stableName;     // "duct.viewport" —— 稳定契约
    std::string_view displayTitle;   // "Viewport" —— 可随语言/版本变化
    EditorDockSlot defaultDockSlot;
    bool openByDefault = true;
};

class IEditorPanel {
public:
    virtual ~IEditorPanel() = default;
    // 返回 panel-owned、长生命周期的 desc（desc 里的 string_view 须指向 panel 自身的静态/长存字面量）。
    virtual auto Desc() const noexcept -> const EditorPanelDesc& = 0;
    virtual auto Draw(EditorPanelContext& ctx) -> Result<void> = 0;
};

// PR 5 注册 stub panel 的通用占位实例：Draw 显示 "Planned — not implemented in E6" + future owner target。
// PR 10a 复用这些已注册的稳定名，只丰富 Draw 内容 / metadata（不重复注册——重复 stableName 返回 Err）。
// 这避免 PR 5 与 PR 10a 对 stub 注册责任的冲突（P0 修订）。
class PlannedStubPanel final : public IEditorPanel {
public:
    explicit PlannedStubPanel(EditorPanelDesc desc, std::string_view futureOwnerTarget);
    auto Desc() const noexcept -> const EditorPanelDesc& override;
    auto Draw(EditorPanelContext& ctx) -> Result<void> override;  // PR 5: 最小占位；PR 10a: 丰富内容
private:
    EditorPanelDesc desc_;
    std::string futureOwnerTarget_;  // 拷贝进 panel-owned storage
};

class EditorPanelRegistry {
public:
    // 注册返回进程内 handle；stableName 重复注册返回 Err，不静默覆盖。
    // lifetime 契约：Register 必须把 stableName / displayTitle / defaultDockSlot / openByDefault
    // 拷贝进 registry-owned record；registry 不得保存 panel desc 的 string_view（只作注册输入）。
    [[nodiscard]] auto Register(std::unique_ptr<IEditorPanel> panel) -> Result<EditorPanelId>;
    [[nodiscard]] auto Find(std::string_view stableName) const -> Result<EditorPanelId>;
};
```

> 关键：registry 必须拷贝 stableName / displayTitle 进自身 storage，不得保存调用方传入的 string_view（会悬空）。

---

## 4. 稳定 ImGui Label（plan §8.3）

```text
Viewport###duct.viewport
Hierarchy###duct.hierarchy
Inspector###duct.inspector
Project###duct.project
Console###duct.console
Content Browser###duct.content_browser
Profiler###duct.profiler
Graph###duct.graph
Sequencer###duct.sequencer
```

显示名可变化，`###` 后的 stable ID 不变。

---

## 5. Menu Registry（plan §8.4）

```cpp
struct EditorMenuItemDesc {
    EditorCommandId command;
    std::string_view path;       // "File/Save"
    std::string_view label;      // "Save"
    std::string_view shortcut;   // "Ctrl+S"
    std::uint32_t order = 0;
};

class EditorMenuRegistry {
public:
    [[nodiscard]] auto RegisterMenuItem(EditorMenuItemDesc desc) -> Result<void>;
    [[nodiscard]] auto DrawMainMenu(EditorMenuContext& ctx) -> Result<void>;
};
```

---

## 6. Command Registry（plan §8.5）

> `EditorCommandId` 同 §3 用进程内 interned handle + 稳定字符串名，不用 `core::StableId64`（不存在）。
> `defaultActionName` 改为稳定字符串名引用（见 §12 actions 注册化，PR 7b），不引用闭合 enum。

```cpp
struct EditorCommandId {
    std::uint64_t value = 0;
    [[nodiscard]] auto IsValid() const noexcept -> bool { return value != 0; }
    bool operator==(const EditorCommandId&) const = default;
};

struct EditorCommandDesc {
    std::string_view stableName;          // "duct.file.save"
    std::string_view displayName;         // "Save"
    std::string_view defaultActionName;   // "duct.action.save"（PR 7b action registry 解析）
};

class EditorCommandRegistry {
public:
    [[nodiscard]] auto Register(EditorCommandDesc desc,
                                std::unique_ptr<IEditorCommandHandler> handler)
        -> Result<EditorCommandId>;

    // 命名区分（plan §11.0）：EditorCommandInvokeContext 是"命令调用上下文"，
    // 给 command handler 用，持有 active document / services / selection 等；
    // 它不同于 IEditorCommandContext（文档 mutation 上下文，给 IEditorCommand::Apply/Revert 用）。
    [[nodiscard]] auto Execute(EditorCommandId id,
                               EditorCommandInvokeContext& ctx) -> Result<void>;
};

// 命令处理器接口：command registry 注册时绑定，Execute 时回调。
// 区别于 IEditorCommand（文档级 undo 单元）：handler 是"命令触发后做什么"的顶层逻辑
// （如 file.save -> 取 active document -> 调其 Save()），不直接 mutate document 数据。
class IEditorCommandHandler {
public:
    virtual ~IEditorCommandHandler() = default;
    [[nodiscard]] virtual auto Execute(EditorCommandInvokeContext& ctx) -> Result<void> = 0;
};
```

> 实现定义的 context bag（签名出现但不展开字段，由各 PR 接线时设计内容）：
> `EditorPanelContext`（panel Draw 时拿 services/selection/document）、
> `EditorMenuContext`（DrawMainMenu 时拿 services）、
> `EditorCommandInvokeContext`（Execute 时拿 active document / services / selection，内容见 plan §11.0）。
> 这些是运行时服务包，非持久契约；执行者按各 PR 实际需要填字段，不跨 PR 强制同构。

---

## 7. E6 内置 Panel 稳定名（plan §8.6）

```text
duct.viewport
duct.hierarchy
duct.inspector
duct.project
duct.console
duct.status_bar
duct.content_browser_stub   （PR 5 注册 PlannedStubPanel；PR 10a 丰富 Draw 内容）
duct.profiler_stub          （PR 5 注册；PR 10a 丰富）
duct.graph_stub             （PR 5 注册；PR 10a 丰富）
duct.sequencer_stub         （PR 5 注册；PR 10a 丰富）
```

本 PR 注册全部稳定名；stub panels 用 `PlannedStubPanel` 占位（Draw 显示 "planned"），内容由 PR 10a 丰富。

---

## 8. E6 内置 Command 稳定名（plan §8.7）

```text
duct.file.save
duct.file.open_project
duct.file.new_project
duct.edit.undo
duct.edit.redo
duct.view.reset_layout
duct.view.focus_viewport
duct.tool.select
duct.tool.translate
duct.tool.rotate
duct.tool.scale
duct.viewport.focus_selection
```

本 PR 实现 `file.save` / `edit.undo` / `edit.redo` 的 handler（适配现有逻辑）；
`tool.*` / `view.*` / `file.open_project` / `file.new_project` 注册稳定名 + handler 占位（后续 PR 填实现）。

---

## 9. 验收清单（plan §25 PR 5 gate）

- [ ] `EditorPanelRegistry` / `EditorMenuRegistry` / `EditorCommandRegistry` 已实现。
- [ ] 注册项身份是"稳定字符串名 + 进程内 interned handle"，非 GUID / 非 path hash / 非 `StableId64`。
- [ ] `Register` 拷贝 string 进 registry-owned storage，不保存调用方 string_view。
- [ ] 重复 stableName 注册返回 `Err`，不静默覆盖。
- [ ] Viewport / Hierarchy / Inspector 通过 registry 注册和绘制。
- [ ] Project / Console / stub panels 可注册（占位 Draw）。
- [ ] File Save / Edit Undo / Edit Redo 通过 command registry 执行（适配现有逻辑）。
- [ ] 所有 panel 使用稳定 ImGui Label（`###stable_id`）。
- [ ] 新增 `duct_test_editor_registry` 覆盖：panel/menu/command 注册 + 稳定名解析 + 重复注册返回 Err。
- [ ] `EditorCommandInvokeContext` 与 `IEditorCommandContext` 命名区分正确（不混用）。
- [ ] watchdog 包裹的 `ctest --preset debug-nmake-no-benchmark` 全绿。
- [ ] archmap check 同步。

---

## 10. 测试要求（plan §19.1）

```text
duct_test_editor_registry（新增）：
  EditorPanelRegistry
    Register -> 返回有效 EditorPanelId
    Find(stableName) -> 返回已注册 id
    Find(unknown) -> 返回 Err（不返 nullptr 静默）
    重复 stableName Register -> 返回 Err
    registry 生存过 panel 析构后 string_view 不悬空（拷贝验证）

  EditorMenuRegistry
    RegisterMenuItem -> DrawMainMenu 出现对应 path/label
    重复 path+command -> 返回 Err

  EditorCommandRegistry
    Register -> 返回有效 EditorCommandId
    Execute(已注册) -> handler 被调用
    Execute(未知 id) -> 返回 Err
    重复 stableName Register -> 返回 Err
```

---

## 11. 反捷径护栏（本 PR 专属）

1. **不许用 GUID / path hash / `StableId64` 当注册项身份。** §8.2 注记明确：注册项是进程内、编译期已知、
   不跨磁盘持久化。用 GUID 是过度设计，用 path hash 违反"不用 runtime 约定冒充持久身份"（虽然这里不持久，
   但 path hash 会误导后续者以为可持久化）。必须用"稳定字符串名 + interned handle"。
2. **不许让 registry 保存调用方传入的 string_view。** `EditorPanelDesc::stableName` 是 `string_view`，
   registry 必须拷贝进自身 storage。存 view 会在 panel 析构后悬空。
3. **不许静默覆盖重复注册。** 同 stableName 二次注册返回 `Err`——否则两个模块注册同名 panel 会互相覆盖，
   排查困难。
4. **不许混淆 `EditorCommandInvokeContext` 与 `IEditorCommandContext`。** §11.0 命名区分：
   前者是命令调用上下文（给 handler，持有 services/selection），后者是文档 mutation 上下文（给 Apply/Revert）。
   混用会让命令栈和命令调用栈语义错位。
5. **不许把 stub panels 注册成有功能的。** stub 的 Draw 必须显示 "planned"，不能假装已实现（§22.9 风险）。
6. **不许在本 PR 实现 layout manager。** §9 的 dock 状态归属 / 优先级加载是独立设计，混进来扩大范围。

---

## 12. 完成定义（DoD）

1. 三个 registry 已落地，注册/查询/重复拒绝都工作。
2. 现有 Viewport/Hierarchy/Inspector 已适配 `IEditorPanel` 并注册。
3. File Save / Edit Undo / Edit Redo 已适配 command handler 并经 registry 执行。
4. 内置 panel + command 稳定名全集已注册。
5. §9 验收清单全绿。
6. 后续提示：PR 4 EditorHost 接入 registry 指针；PR 7b action registry 与 command 的 `defaultActionName` 对接；
   PR 10a 丰富 stub panel 内容。
