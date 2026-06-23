<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# batch-e6-pr6c — E6.4 ProjectSession + SceneDocument v0（可执行 spec）

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-06-23
> 上游：`docs/plans/batch-e6-editor-platform-foundation-plan.md` §10（E6.4 全文）、§3.0 P1a/P1b（writer/template 前置）、§25 PR 6c。
> 本 PR 在 §25 序列里是 **PR 6c**，依赖 **PR 6a**（manifest writer）、**PR 6b**（template service）、**PR 1**（`IEditorDocument` / `EditorDocumentType` / `EditorDocumentId` 已在 PR 1 framework header 定义）。
> 它把项目会话和当前 defaultScene 保存流程升级为可扩展文档模型，为多场景、多资源文档做准备。
> **本 PR 做 ProjectSession + SceneDocument v0 + DocumentId 身份模型，不做多场景 tab / Material/Blueprint 文档（后续批次）。**

---

## 0. 范围

### 0.1 范围内

- `EditorProjectSession`：持有 `optional<config::Project>`（不拆字段复制）+ editor-only 用户态路径。
- `EditorDocumentId`：持久文档身份，派生自 `AssetId` / project-relative 源路径（非随机 Guid）。
- `IEditorDocument` 接口完整版（PR 1 已放壳，本 PR 填实现）。
- `SceneDocument` v0：包住当前 project default scene，owns source save path / dirty / save / command stack / command context。
- `EditorDocumentRegistry`（最小版：注册/查询 active document）。
- 现有 EditorRenderPath / EditorHost 的 project-mode save 流程适配到 SceneDocument boundary。
- Project Panel 显示项目信息（plan §10.5）。
- 新增/扩展测试覆盖 Session / Document dirty/save / DocumentId 身份。

### 0.2 范围外

- ❌ 不做多场景 tab（一个 ProjectSession 一个 active SceneDocument）——后续批次。
- ❌ 不做 Material / Blueprint / Prefab / Animation / Graph / Timeline 文档——后续批次。
- ❌ 不做 Project Launcher UI / Recent Projects UI——后续批次（数据模型可最小占位）。
- ❌ 不做 SaveAs / file picker——后续批次（E6 只有 project-mode default scene save）。
- ❌ 不做运行时切换项目——后续批次。
- ❌ 不改 scene serializer 格式——本 PR 复用现有 serializer。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md` —— Non-Negotiable Rules 第 4 条（稳定身份：DocumentId 派生自来源，非随机 Guid）、Code Conventions。
2. `docs/architecture/CODEBASE_REALITY.md` —— 确认 project mode / scene binding / save 现状。
3. `docs/plans/batch-e6-editor-platform-foundation-plan.md` §10（E6.4 全文 + 身份注记 + 复用注记）、
   §11.0（`IEditorDocument` / `EditorDocumentType` / `EditorDocumentId` 已在 PR 1 framework）、
   §20.3（`duct_editor_documents` 依赖）、§22.10/§22.11（身份风险）、§25 PR 6c gate。
4. 现状核对（只读）：
   - `engine/core/config/project_config.h`（`Project` 7 字段——Session 持有它不复制）。
   - `engine/core/identity/asset_id.h`（`AssetId`——DocumentId 的持久来源之一）。
   - PR 1 的 `editor_document_types.h` / `editor_document.h`（`EditorDocumentType` / `EditorDocumentId` / `IEditorDocument` 壳）。
   - `editor-app/` EditorSceneBinding / SceneSerializer 当前 save 流程（本 PR 适配到 SceneDocument）。
   - `engine/ui/editor_panels/`（Project Panel 当前形态——若无则新增）。

### 1.2 完成后报告

- 被改文件清单（Session / Document / Registry / save 流程适配 / Project Panel / 测试）。
- 声明：Session 持有 `optional<config::Project>` 不拆字段；DocumentId 派生自 AssetId/源路径非随机 Guid。
- §6 验收清单逐条勾选。

---

## 2. EditorProjectSession（plan §10.2，复用注记）

> `config::Project` 已有 `id / name / projectPath / projectRoot / contentRoot / defaultScene / engineConfigPath`。
> Session **不得**把这 7 个字段拍平再声明一份——两份必然漂移。Session 应**持有** `config::Project`，
> 在其上只追加 editor-only 用户态路径。

```cpp
struct EditorProjectSession {
    // 项目权威数据快照：session 拥有完整 config::Project value，不拆字段复制。
    // 用 optional 让"是否有项目"由 presence 单一事实源决定，去掉冗余 hasProject bool。
    // 注：EngineContext::project 仍是 app-owned borrowed pointer；session 初始化时拷贝一份完整
    // config::Project value，生命周期清晰，不与 app 共享可变状态。
    std::optional<config::Project> project;

    // editor-only 用户态路径（本机偏好，见 §21；不进项目仓库，不影响 scene/resource 身份）。
    std::filesystem::path userProjectConfigDir;
    std::filesystem::path userLayoutPath;
    std::filesystem::path userKeymapPath;
    std::filesystem::path recentProjectsPath;

    [[nodiscard]] auto HasProject() const noexcept -> bool { return project.has_value(); }

    // 便捷访问器转发到 project（调用方需先 HasProject）。
    [[nodiscard]] auto ProjectId() const noexcept -> core::ProjectId {
        return project ? project->id : core::ProjectId::Null();
    }
};
```

无项目启动时 `project == std::nullopt`、`HasProject() == false`，Save 不可用且显式失败——
与现有 `EditorRenderPath` 无项目行为一致。

---

## 3. EditorDocumentId（plan §10.6，身份注记）

> `EditorDocumentId` **不能是每次会话随机铸造的 `core::Guid`**。§21 `session.json` 要"记住上次开了哪些文档"，
> 随机 Guid 每次启动都变，无法持久映射。文档身份必须从其**稳定来源**派生：`AssetId`（已存在）或
> project content root 解析的规范化源路径。

```cpp
// 持久文档身份：派生自来源，不随机生成。
struct EditorDocumentId {
    EditorDocumentType type = EditorDocumentType::Scene;

    core::AssetId asset = core::AssetId::Null();       // 已落盘且已进 asset database
    std::string projectRelativeSourcePath;              // 项目内容根下的规范化相对路径，如 "Scenes/Main.ductscene"
    std::uint64_t transientHandle = 0;                  // 未落盘新文档的进程内临时身份

    [[nodiscard]] auto IsPersistent() const noexcept -> bool {
        return !asset.IsNull() || !projectRelativeSourcePath.empty();
    }
    bool operator==(const EditorDocumentId&) const = default;
};
```

### 3.0 身份 invariant（P2 修订：exactly-one persistent identity，防 registry 去重失效）

> 原 spec 允许 `asset` 与 `projectRelativeSourcePath` 同时非空，且 `operator==` 比较全部字段。
> 后果：同一 scene document 先用 path 注册、asset database 接入后用 AssetId 注册，registry 会认成两个不同 document，
> 而 §5.1 要求同一 EditorDocumentId 重复注册返回 Err —— 实际会误判"不重复"导致重复注册通过。
> 钉死 invariant：

```text
Persistent EditorDocumentId 必须 exactly one of:
  (A) AssetId 非空，projectRelativeSourcePath 为空 —— 已进 asset database 的文档；
  (B) AssetId 为空（Null），projectRelativeSourcePath 非空 —— 已落盘但未进 asset database（E6 default scene 形态）。
Transient document:
  (C) AssetId 为空，projectRelativeSourcePath 为空，transientHandle 非 0 —— 未落盘新文档。

禁止：asset 与 projectRelativeSourcePath 同时非空（ambiguous identity）。
转换：document 首次 Save 落盘后，从 (C) 转到 (B)（绑定 path）；asset database 接入该文档后，
      从 (B) 转到 (A)（path 降级为 debug/display，不参与 equality）。
```

equality 规则（canonical restore key）：

```text
持久 equality 用 canonical key：
  persistent 文档：key = (type, asset) if asset 非空 else (type, projectRelativeSourcePath)。
  同一文档从 (B) 升级到 (A) 后，旧 path-key 与新 asset-key 视为同一文档 —— registry 须在升级时
  re-register（旧 handle 失效或映射到新 handle），不允许多份并存。
transient 文档：key = (type, transientHandle)。
```

> E6 阶段：default scene 走 (B)（asset database 尚未接入 scene）。后续 asset database 接入时，
> SceneDocument 升级到 (A) 并 re-register。此 invariant 防止升级时 registry 出现两个身份。

### 3.1 作用域（M5）

`projectRelativeSourcePath` 只在单个 `EditorProjectSession` / `ProjectId` scope 内唯一
（同一 "Scenes/Main.ductscene" 在两个项目里都合法）。per-project session 文件内无冲突；
未来跨项目 global recent/open-document 列表，restore key 必须是 `ProjectId + EditorDocumentId`。

### 3.2 规范化

`projectRelativeSourcePath` 必须用规范化分隔符、无 traversal 形式（如 "Scenes/Main.ductscene"）；
**不得**保存 absolute path、root-relative path 或含 ".." 的 path——继承 `.ductproj` 路径安全策略。

---

## 4. IEditorDocument（plan §10.6，PR 1 已放壳，本 PR 填完整）

```cpp
class IEditorDocument {
public:
    virtual ~IEditorDocument() = default;

    virtual auto Id() const noexcept -> EditorDocumentId = 0;
    virtual auto Type() const noexcept -> EditorDocumentType = 0;
    virtual auto DisplayName() const -> std::string_view = 0;
    virtual auto SourcePath() const -> std::optional<std::filesystem::path> = 0;

    virtual auto Save() -> Result<void> = 0;
    virtual auto IsDirty() const noexcept -> bool = 0;
    virtual auto CommandStack() noexcept -> EditorCommandStack& = 0;

    // 命令上下文由 document 提供（PR 1 §11.0）；命令栈通过它作用于文档。
    virtual auto CommandContext() noexcept -> IEditorCommandContext& = 0;
};
```

---

## 5. SceneDocument v0（plan §10.7）

```text
SceneDocument
  wraps current project default scene
  owns source save path
  owns or references SceneSerializer
  owns command stack（或 exposes current EditContext command stack）
  provides CommandContext() -> SceneCommandContext（PR 1 已实现）
  exposes dirty/save status
  handles Save
```

- `Save()` 写回 `Project.defaultScene` 相对 content root（复用现有 save 逻辑，搬进 Document boundary）。
- 无 project 时 Save 显式失败（`HasProject() == false`）。
- `IsDirty()` 基于 command stack 是否在 save point 之后。
- `CommandContext()` 返回 `SceneCommandContext`（PR 1 已在 `duct_editor_documents`）。

---

## 5.1 EditorDocumentRegistry（最小版 API）

> PR5 给了 Panel/Menu/Command 三个 registry 的完整 API，本 registry 同构但更简单：
> E6 只有一个 SceneDocument，registry 为后续多文档铺路。注册项身份同 PR5 §2：进程内 interned handle，
> 不序列化（持久映射走 `EditorDocumentId` 的 AssetId/源路径，非 handle）。

```cpp
namespace duct::editor_framework {

struct EditorDocumentInstanceId {
    std::uint64_t value = 0;   // 进程内实例 handle（非持久身份；持久身份是 EditorDocumentId）
    [[nodiscard]] auto IsValid() const noexcept -> bool { return value != 0; }
    bool operator==(const EditorDocumentInstanceId&) const = default;
};

class EditorDocumentRegistry {
public:
    // 注册一个已构造的 document实例；返回进程内 handle。
    // 同一 EditorDocumentId 重复注册返回 Err，不静默覆盖。
    [[nodiscard]] auto Register(std::unique_ptr<IEditorDocument> doc) -> Result<EditorDocumentInstanceId>;
    [[nodiscard]] auto Find(const EditorDocumentId& id) const -> Result<EditorDocumentInstanceId>;

    // E6 只有一个 active document；后续多文档 tab 扩展为 active set。
    [[nodiscard]] auto ActiveDocument() const noexcept -> EditorDocumentInstanceId;
    auto SetActiveDocument(EditorDocumentInstanceId id) -> void;

    // 按 handle 取 document 引用（borrowed，registry 拥有 ownership）。
    [[nodiscard]] auto Get(EditorDocumentInstanceId id) const -> Result<IEditorDocument*>;
};

} // namespace duct::editor_framework
```

> 归属：`duct_editor_framework`（接口 + 通用机制，与 EditorCommandStack 同层）。
> `SceneDocument` 具体实现在 `duct_editor_documents`（§5），registry 持有 `unique_ptr<IEditorDocument>`。

---

## 6. 验收清单（plan §25 PR 6c gate）

- [ ] `EditorProjectSession` 持有 `optional<config::Project>`（不拆字段复制）。
- [ ] `HasProject()` 由 `optional` presence 单一事实源决定，无冗余 bool。
- [ ] `EditorDocumentId` 派生自 `AssetId` / project-relative path，非随机 Guid。
- [ ] **身份 invariant（§3.0）**：persistent document exactly one of (asset 非空, path 空) 或 (asset 空, path 非空)；transient = (asset 空, path 空, handle 非 0)。
- [ ] `asset` 与 `projectRelativeSourcePath` 同时非空被拒绝（构造/校验时返回 Err 或 normalize）。
- [ ] `projectRelativeSourcePath` 规范化（无 absolute / 无 ".." / 无 root-relative）。
- [ ] `IEditorDocument` 完整接口已实现（PR 1 壳填充）。
- [ ] `SceneDocument` 包住 default scene，dirty/save 状态正确。
- [ ] Save 经 Document boundary，无 project 时显式失败。
- [ ] `EditorDocumentRegistry` 最小版可注册/查询 active document。
- [ ] 现有 project-mode save 行为等价（写回 `Project.defaultScene`）。
- [ ] Project Panel 显示项目信息（§10.5 字段）。
- [ ] 新增测试覆盖 Session / Document dirty/save / DocumentId 身份。
- [ ] watchdog 包裹的 `ctest --preset debug-nmake-no-benchmark` 全绿。

---

## 7. Project Panel 显示字段（plan §10.5）

```text
Project name / ProjectId / Project file / Project root / Content root /
Default scene / Engine config / Scene save state / Layout path / Keymap path.
```

---

## 8. 规则（plan §10.9）

```text
Save / Undo / Redo 针对 active document。
Scene entity identity 使用 SceneEntityId。
Command 不存 runtime EntityHandle。
每种 document 类型有自己的 command boundary。
E6 只有一个 SceneDocument，但必须走 DocumentRegistry。
```

---

## 9. 反捷径护栏（本 PR 专属）

1. **不许把 `config::Project` 字段拆复制到 Session。** §10.2 复用注记：两份 project 路径数据必然漂移。
   Session 持有 `optional<config::Project>`，只追加 editor-only 用户态路径。
2. **不许用随机 Guid 当 DocumentId。** §10.6 身份注记：随机 Guid 每次启动都变，`session.json` 无法持久映射。
   DocumentId 派生自 `AssetId` / project-relative 源路径。进程内可再用 interned handle 做快速比较，
   但持久层只认 AssetId / 源路径。
3. **不许在 DocumentId 里存 absolute path。** `projectRelativeSourcePath` 必须是 project-relative 规范化路径，
   继承 `.ductproj` 路径安全策略。存 absolute path 会在项目移动/跨机器时断裂。
4. **不许让 Save 绕过 Document boundary。** 现有 `EditorRenderPath` 直接调 `SceneSerializer` 的路径要搬进
   `SceneDocument::Save()`。绕过 boundary 会让 dirty 状态 / command stack 失同步。
5. **不许用 `hasProject` bool + `project` 字段双重表达。** §10.2：用 `optional` presence 单一事实源，
   bool 冗余且会与 optional 漂移。
6. **不许在本 PR 做多场景 tab / 多文档类型。** E6 只有一个 SceneDocument，但必须走 DocumentRegistry——
   registry 是为后续多文档铺路，不是现在就开多 tab。

---

## 10. 完成定义（DoD）

1. `EditorProjectSession` 持有 `optional<config::Project>`，editor-only 路径齐全。
2. `EditorDocumentId` 派生自来源，非随机 Guid；规范化规则落地。
3. `SceneDocument` v0 包住 default scene，save/dirty/command stack/command context 工作。
4. 现有 project-mode save 等价，无 project 显式失败。
5. Project Panel 显示项目信息。
6. §6 验收清单全绿。
7. 后续提示：多场景 tab / Material/Blueprint 文档后续批次在此 DocumentRegistry 上扩展；
   `session.json` 恢复（§21.2）后续批次用 DocumentId 持久映射。
