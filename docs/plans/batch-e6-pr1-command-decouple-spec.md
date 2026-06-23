<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# batch-e6-pr1 — P0 命令模型从 SceneWorld 解耦（可执行 spec）

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-06-23
> 上游：`docs/plans/batch-e6-editor-platform-foundation-plan.md` §3.0 P0、§11.0、§25 PR 1。
> 本 PR 在 §25 序列里是 **PR 1**，是 §3.0 前置 foundation 的第一项，不依赖任何其它 PR。
> 它把 `IEditorCommand` 从物理绑死 `scene::SceneWorld&` 解耦成 document-scoped 命令上下文，
> 为 §10.6 多文档模型、§15 gizmo command、未来 Material/Blueprint/Graph/Timeline 命令边界铺路。
> **本 PR 只做命令接口解耦 + scene-specific 命令迁移 + header 拆分，不引入新文档类型、不动 panel 逻辑、不改 UI 行为。**

---

## 0. 范围

### 0.1 范围内

- 引入 `IEditorCommandContext` 接口：命令作用对象从硬参数 `scene::SceneWorld&` 抽象成 document 命令上下文。
- 泛化 `IEditorCommand`：`Apply` / `Revert` 从接 `scene::SceneWorld&` 改为接 `IEditorCommandContext&`。
- 新增 `SceneCommandContext`（实现 `IEditorCommandContext`，持有 `SceneWorld&`），归属 `duct_editor_documents`。
- `EditorCommandStack::Execute/Undo/Redo` 签名从接 `scene::SceneWorld&` 改为接 `IEditorCommandContext&`。
- 把 scene-specific 命令 `SetTrivialReflectedPropertyCommand`（及 §11.3 `SetTransformCommand` 若已存在）
  从 `duct_editor_framework` 迁到 `duct_editor_documents`，`Apply/Revert` 从 `SceneCommandContext` 取 `SceneWorld`。
- 新增 CMake target `duct_editor_documents`（若尚不存在），单向依赖 `duct_editor_framework`。
- `duct_editor_panels` 新增依赖 `duct_editor_documents`（InspectorPanel 创建 scene command）。
- framework 内部 header 按依赖顺序拆分（见 §3），避免循环 include。
- 迁移/新增测试：`duct_test_editor_documents` 覆盖迁移后的命令 apply/revert。

### 0.2 范围外

- ❌ 不引入 `SceneDocument` / `IEditorDocument` 的完整实现（那是 PR 6c）。
  本 PR 只把接口和纯类型（`EditorDocumentType`、`EditorDocumentId`、`IEditorDocument`）放进 framework header，
  具体文档实现留给 PR 6c。
- ❌ 不实现 §11.2 `EditorTransaction`（那是 PR 9 gizmo 的事）。
- ❌ 不改 Inspector / Hierarchy / Viewport panel 的 UI 行为——只改它们创建命令的 include 路径和签名。
- ❌ 不动 gizmo / transform command 的父矩阵逻辑（P4 在 PR 9）。
- ❌ 不引入 Material / Blueprint / Graph / Timeline 文档类型（后续批次）。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md` —— Non-Negotiable Rules 第 2 条（层级纪律）、第 4 条（不得用 shortcut 顶里程碑）、
   Code Conventions（namespace `duct::<module>`、`Result<T>` 错误处理、禁止 silent fallback）。
2. `docs/architecture/CODEBASE_REALITY.md` —— 确认 editor framework / panels / documents 当前真实状态。
3. `docs/plans/batch-e6-editor-platform-foundation-plan.md` §3.0 P0、§11.0（命令解耦全文 + 接口归属规则）、
   §20.3（CMake 依赖建议：`duct_editor_documents` 归属）、§22.10（跳过 P0 的后果）。
4. 现状核对（只读，确认当前命令模型形态）：
   - `engine/ui/editor_framework/editor_command.h`（`IEditorCommand::Apply(scene::SceneWorld&)` 纯虚）。
   - `engine/ui/editor_framework/editor_command_stack.{h,cpp}`（`Execute/Undo/Redo` 吃 `SceneWorld&`）。
   - `engine/ui/editor_framework/set_trivial_reflected_property_command.{h,cpp}`（scene-specific 命令当前在 framework）。
   - `engine/ui/editor_framework/edit_context.h`（`EditorSelection` 当前形态）。
   - `engine/ui/editor_panels/inspector_panel.cpp`（`#include set_trivial_reflected_property_command.h` + `::Create` 调用）。
   - `engine/ui/editor_framework/CMakeLists.txt`、`engine/ui/editor_panels/CMakeLists.txt`（当前依赖）。

### 1.2 完成后报告

- 被改文件清单（新增 header / 迁移命令 / CMake 改动 / 测试新增）。
- 声明：`IEditorCommand` 已不引用 `scene::SceneWorld`；framework 不持有 scene-specific 命令实现。
- `duct_editor_documents` target 已建且单向依赖 framework（archmap check 无环）。
- §5 验收清单逐条勾选结果。
- 现有 inspector 写回 + Ctrl+Z/Ctrl+Y 行为等价性确认（测试绿 / 手测通过）。

---

## 2. 解耦模型（plan §11.0）

### 2.1 现状（必须先核实）

```cpp
// engine/ui/editor_framework/editor_command.h:13 — 当前
class IEditorCommand {
    virtual auto Apply(scene::SceneWorld& sceneWorld) -> Result<void> = 0;
    virtual auto Revert(scene::SceneWorld& sceneWorld) -> Result<void> = 0;
    ...
};
```

命令接口物理绑死 `scene::SceneWorld`。`MaterialDocument` / `BlueprintDocument` 命令无法实现 `Apply(SceneWorld&)`。

### 2.2 目标接口

```cpp
// 命令上下文基类：每种 document 提供自己的上下文。归属 duct_editor_framework。
class IEditorCommandContext {
public:
    virtual ~IEditorCommandContext() = default;
    virtual auto DocumentType() const noexcept -> EditorDocumentType = 0;
};

// 命令泛化：不再吃 SceneWorld&，改吃上下文。归属 duct_editor_framework。
class IEditorCommand {
public:
    virtual ~IEditorCommand() = default;
    virtual auto Apply(IEditorCommandContext& ctx) -> Result<void> = 0;
    virtual auto Revert(IEditorCommandContext& ctx) -> Result<void> = 0;
    virtual auto MergeWith(const IEditorCommand& other) -> bool { (void)other; return false; }
    [[nodiscard]] virtual auto Label() const -> std::string_view = 0;
};

// SceneDocument 的上下文：持有 SceneWorld。归属 duct_editor_documents。
class SceneCommandContext final : public IEditorCommandContext {
public:
    explicit SceneCommandContext(scene::SceneWorld& world) noexcept : world_(&world) {}
    auto DocumentType() const noexcept -> EditorDocumentType override {
        return EditorDocumentType::Scene;
    }
    [[nodiscard]] auto World() noexcept -> scene::SceneWorld& { return *world_; }
private:
    scene::SceneWorld* world_ = nullptr;
};
```

### 2.3 命令向下转型规则

scene-specific 命令的 `Apply/Revert` 接 `IEditorCommandContext&`，内部向下转型到 `SceneCommandContext` 取 `SceneWorld`。
类型不符返回 `Err`，**不静默 fallback**。

---

## 3. 接口/实现层归属（必须钉死，否则 target 成环）

> `IEditorCommandContext` 引用 `EditorDocumentType`，`IEditorDocument` 持有 `EditorCommandStack`，
> scene-specific 命令需要 `SceneCommandContext`。若把纯类型或 scene 命令错放到 documents，会 framework→documents→framework 成环。

### 3.1 duct_editor_framework 拥有（接口 + 纯类型 + 通用机制，无 scene 依赖的具体命令）

```text
EditorDocumentType        （纯枚举）
EditorDocumentId          （纯类型占位；完整定义见 PR 6c spec，本 PR 只放占位/前向）
IEditorDocument           （接口；完整定义见 PR 6c spec，本 PR 只放接口壳）
IEditorCommandContext     （接口）
IEditorCommand            （接口）
EditorCommandStack        （通用机制，吃 IEditorCommandContext）
EditorTransaction 接口     （前向声明；实现在 PR 9）
```

### 3.2 duct_editor_documents 拥有（具体实现，单向依赖 framework）

```text
SceneDocument             （壳；完整实现在 PR 6c，本 PR 可放最小占位以承载 SceneCommandContext）
SceneCommandContext
SetTrivialReflectedPropertyCommand   （从 framework 迁入）
SetTransformCommand                   （若已存在，迁入；否则 PR 9 新增）
其它 scene-specific writeback 命令     （随迁移）
```

### 3.3 framework 内部 header 拆分（按依赖顺序，避免循环 include）

```text
engine/ui/editor_framework/editor_document_types.h    ：EditorDocumentType（纯枚举，无依赖）；
                                                       EditorDocumentId 在本 PR 只放前向/占位
                                                       （完整定义含 core::AssetId 成员，由 PR 6c 填入 ——
                                                        core::AssetId 是下层 core 依赖，不引入 framework
                                                        内部环，故不破坏 header 拆分顺序）。
engine/ui/editor_framework/editor_command_context.h   ：IEditorCommandContext（含 editor_document_types.h）
engine/ui/editor_framework/editor_command.h           ：IEditorCommand（含 editor_command_context.h fwd）
engine/ui/editor_framework/editor_command_stack.h     ：EditorCommandStack（含 editor_command.h）
engine/ui/editor_framework/editor_document.h          ：IEditorDocument（含上述，引 EditorCommandStack）
```

> B1 澄清：`editor_document_types.h` 在本 PR 只需 `EditorDocumentType`（纯枚举）让 `IEditorCommandContext::DocumentType()`
> 能编译；`EditorDocumentId` 完整定义（含 `core::AssetId`）是 PR 6c 的职责，本 PR 用前向/占位即可。
> `core::AssetId` 属 `duct_core` 下层，PR 6c 把它 include 进 `editor_document_types.h` 时不会形成 framework 内部环。
>
> **占位不可误用**（P1 修订）：本 PR 的 `EditorDocumentId` 占位**不能**提供临时 equality / hash / constructor / 字段访问。
> 只允许前向声明或最小空 struct。PR 6c 一次性落地 exactly-one identity invariant（§3.0）时才填完整定义 + operator==。
> 若本 PR 提供临时 equality，PR 6c 改 invariant 时会破坏 ABI / 语义，返工。

依赖方向：`duct_editor_documents -> duct_editor_framework`（单向，无反向）。

---

## 4. 迁移步骤（建议两个 commit）

### Commit 1：接口解耦 + header 拆分 + 命令栈签名改

1. 新增 `editor_document_types.h` / `editor_command_context.h`，按 §3.3 拆分 header。
2. `IEditorCommand::Apply/Revert` 改接 `IEditorCommandContext&`。
3. `EditorCommandStack::Execute/Undo/Redo` 改接 `IEditorCommandContext&`。
4. 新建 `duct_editor_documents` target + `SceneCommandContext`。
5. 此时 `SetTrivialReflectedPropertyCommand` 暂留在 framework 但改成新签名（临时状态，commit 2 迁走）。
6. `duct_editor_panels` 调用点改新签名（传 `SceneCommandContext`）。
7. build + test 绿。

### Commit 2：scene-specific 命令迁出 framework

1. `SetTrivialReflectedPropertyCommand` 从 framework 迁到 documents。
2. framework CMake 删掉该命令源文件；documents CMake 加入。
3. `duct_editor_panels` CMake 新增依赖 `duct_editor_documents`；include 路径改。
4. `archmap check` + `archmap generate` + `archmap check --generated` 全绿，无环。
5. build + test 绿。

> 迁移注意：`InspectorPanel` 当前直接 `#include set_trivial_reflected_property_command.h` 并调用 `::Create`
> （`inspector_panel.cpp:8,129`）。命令迁到 documents 后，panels 需新增依赖 `duct_editor_documents`。
> E6 采用此 migration-friendly 方案（panels 直接创建 scene command）；后续可引入 command factory
> （经 EditorServices / EditContext 暴露）把 panels 与具体 document command 再解耦，那是 E6 之后的事。

---

## 5. 验收清单（plan §25 PR 1 gate）

- [ ] `IEditorCommand::Apply/Revert` 签名已改为接 `IEditorCommandContext&`，不再引用 `scene::SceneWorld`。
- [ ] `EditorCommandStack::Execute/Undo/Redo` 签名已改为接 `IEditorCommandContext&`。
- [ ] `SceneCommandContext` 已落地在 `duct_editor_documents`，持有 `SceneWorld&`。
- [ ] `SetTrivialReflectedPropertyCommand` 已从 framework 迁到 documents，`Apply/Revert` 从 `SceneCommandContext` 取 `SceneWorld`。
- [ ] framework header 按 §3.3 拆分，无循环 include。
- [ ] `duct_editor_documents` target 已建，单向依赖 `duct_editor_framework`（无反向）。
- [ ] `duct_editor_panels` 已新增依赖 `duct_editor_documents`，inspector 写回用新签名。
- [ ] `duct_test_editor_framework` 全绿（无回归）。
- [ ] 新增/迁移 `duct_test_editor_documents` 覆盖 `SetTrivialReflectedPropertyCommand` apply/revert。
- [ ] inspector 写回 + Ctrl+Z / Ctrl+Y 行为等价（手测或集成测试）。
- [ ] `archmap check` + `archmap generate` + `archmap check --generated` 全绿，无 target cycle。
- [ ] watchdog 包裹的 `ctest --preset debug-nmake-no-benchmark` 全绿。

---

## 6. 测试要求（plan §19.1）

```text
duct_test_editor_documents（新增）：
  SetTrivialReflectedPropertyCommand
    apply 写入反射属性 -> 读取等值
    revert 恢复 -> 读取回原值
    ctx 类型非 SceneCommandContext -> apply 返回 Err（不静默 fallback）

duct_test_editor_framework（现有，确保不回归）：
  EditorCommandStack execute/undo/redo 经新签名路径等价
```

> B3 澄清 context 来源：`duct_test_editor_framework` 测试 command stack 新签名时，**用 test-local mock
> `IEditorCommandContext`**（接口在 framework，无需让 framework 测试 target 依赖 `duct_editor_documents`）。
> `SceneCommandContext` 的真实路径由 `duct_test_editor_documents` 覆盖（它依赖 documents）。
> 这样 framework 测试 target 不因测试而被迫加 documents 边（会违反单向依赖）。

---

## 7. 反捷径护栏（本 PR 专属）

1. **不许把 `SceneCommandContext` 放进 framework。** 它持有 `scene::SceneWorld&`，放 framework 会让 framework
   继续物理依赖 scene 的具体类型，解耦等于没做。它必须在 `duct_editor_documents`。
2. **不许把 scene-specific 命令留在 framework。** `SetTrivialReflectedPropertyCommand` 当前直接吃 `SceneWorld&`，
   若改成吃 `SceneCommandContext` 但仍留在 framework，会形成 framework→documents→framework 环（framework 要 include
   documents 的 `SceneCommandContext`）。必须迁到 documents。
3. **不许把接口和纯类型放进 documents。** `IEditorCommand` / `IEditorCommandContext` / `EditorDocumentType` 是通用契约，
   放 documents 会让所有未来文档类型反向依赖 documents，破坏"接口在上、实现在下"。
4. **不许静默 fallback 向下转型。** 命令收到类型不符的 context 必须返回 `Err`，不能假装成功或跳过。
5. **不许在本 PR 引入 `SceneDocument` 完整实现。** 本 PR 只解耦命令模型；document 生命周期 / dirty / save 是 PR 6c。
   在此提前实现会越界扩大重构范围。
6. **不许把 header 塞进一个大文件。** §3.3 的拆分是为了打破 `IEditorCommandContext→EditorDocumentType` /
   `IEditorDocument→EditorCommandStack→IEditorCommand` 的循环 include，合并会编译失败或用 fwd hack 掩盖问题。

---

## 8. 完成定义（DoD）

1. `IEditorCommand` 已从 `SceneWorld` 解耦，命令吃 `IEditorCommandContext`。
2. scene-specific 命令已迁到 `duct_editor_documents`，framework 只保留通用机制。
3. framework header 按依赖顺序拆分，无循环 include。
4. `duct_editor_documents` 单向依赖 framework，archmap 无环。
5. 现有 editor framework 测试全绿，inspector 写回 + undo/redo 不回归。
6. §5 验收清单全绿。
7. 后续提示：PR 6c 在此基础上实现 `SceneDocument` / `IEditorDocument` 完整版；PR 9 在此基础上实现 `SetTransformCommand` + transaction。
