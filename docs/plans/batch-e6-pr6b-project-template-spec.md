<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# batch-e6-pr6b — P1b Editor Project Template Service（可执行 spec）

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-06-23
> 上游：`docs/plans/batch-e6-editor-platform-foundation-plan.md` §3.0 P1b、§10.4（项目模板结构）、§25 PR 6b。
> 本 PR 在 §25 序列里是 **PR 6b**，依赖 **PR 6a**（manifest writer）。
> 它新增 `duct_editor_project` target，实现 `CreateProjectFromTemplate`：铸造 ProjectId、构造 `config::Project`、
> 生成目录树/默认 scene/engine.toml/默认 layout，最后调 PR 6a writer 写出 `.ductproj`。
> **本 PR 只做模板生成服务 + 测试，不做 Project manager UI / templates 库 / recent projects 列表（editor/tools 层后续）。**

---

## 0. 范围

### 0.1 范围内

- 新增 CMake target `duct_editor_project`（editor/tools 层）。
- 实现 `CreateProjectFromTemplate(desc) -> Result<config::Project>`：
  - 调 `GenerateProjectIdV4()` 铸造 ProjectId。
  - 构造 `config::Project`（复用现有结构，不拆字段复制）。
  - 生成目录树 / 默认 scene / `engine.toml` / `.duct/editor/default_layout.ini`。
  - 调 PR 6a `SaveProjectManifest` / `WriteProjectManifestAtomic` 写出 `.ductproj`。
- 新增测试 `duct_test_editor_project`。

### 0.2 范围外

- ❌ 不做 Project manager UI（Open/Create/Recent 面板）——后续批次或 editor/app 接线。
- ❌ 不做 templates 库（多个预设模板选择）——E6 只有一个默认模板。
- ❌ 不做 Recent Projects 数据模型——PR 6c / 后续。
- ❌ 不做运行时切换项目——后续批次。
- ❌ 不做 per-project registry 隔离——后续批次。
- ❌ 不在 core 层生成模板——模板生成是 editor/tools 层职责，不下沉到 Core（plan §3.0 P1b）。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md` —— Non-Negotiable Rules 第 4 条（稳定 GUID 身份）、Code Conventions。
2. `docs/architecture/CODEBASE_REALITY.md` —— 确认 core config / scene serializer 现状。
3. `docs/plans/batch-e6-editor-platform-foundation-plan.md` §3.0 P1b（模板服务职责）、§10.4（项目模板目录结构）、
   §20.3（`duct_editor_project` 依赖建议）、§25 PR 6b gate。
4. 现状核对（只读）：
   - `engine/core/identity/project_id.h`（`GenerateProjectIdV4()`——铸造入口）。
   - `engine/core/config/project_config.h`（`Project` 结构——模板服务构造它）。
   - PR 6a 的 `SaveProjectManifest` / `WriteProjectManifestAtomic`（本 PR 调用）。
   - `engine/scene/` scene serializer（创建默认 scene 用）。
   - 现有 `engine.toml` 默认配置（`config/` 目录）。
   - 现有 ImGui layout `.ini` 默认形态（`default_layout.ini` 参考现有 editor dock 布局）。

### 1.2 完成后报告

- 被改文件清单（新增 `duct_editor_project` target + 模板服务 + 测试）。
- 声明：ProjectId 由 `GenerateProjectIdV4` 铸造；manifest 由 PR 6a writer 写出；core 未被修改。
- §5 验收清单逐条勾选。

---

## 2. 模板服务 API（plan §3.0 P1b）

```cpp
namespace duct::editor_project {

struct CreateProjectTemplateDesc {
    std::string projectName;                          // 用户输入的项目名
    std::filesystem::path targetParentDir;            // 项目目录的父目录
    // E6 只有一个默认模板；后续可扩展 templateId 选择
};

[[nodiscard]] auto CreateProjectFromTemplate(const CreateProjectTemplateDesc& desc)
    -> Result<config::Project>;

} // namespace duct::editor_project
```

### 2.1 流程

```text
1. 调 GenerateProjectIdV4() 铸造 ProjectId。
2. 构造 config::Project（id / name / projectPath / projectRoot / contentRoot / defaultScene / engineConfigPath）。
3. 生成目录树（§3）。
4. 生成默认 scene 文件（用 scene serializer；不依赖 active SceneDocument 生命周期）。
5. 生成 engine.toml（从默认配置拷贝/生成）。
6. 生成 .duct/editor/default_layout.ini（默认 dock 布局）。
7. 调 PR 6a WriteProjectManifestAtomic 写出 .ductproj。
8. 返回构造好的 config::Project（供调用方加载 / 装入 EditorProjectSession）。
```

---

## 3. 项目模板目录结构（plan §10.4）

```text
<ProjectName>/
  <ProjectName>.ductproj          （PR 6a writer 写出）
  Content/
    Scenes/
      Main.ductscene              （scene serializer 生成）
  Config/
    engine.toml                   （默认引擎配置）
  .duct/
    editor/
      default_layout.ini          （默认 dock 布局，供 §9 layout manager 加载）
```

---

## 4. CMake target（plan §20.3）

```text
duct_editor_project
  owns: ProjectTemplateService（P1b）, RecentProjects model（后续）
  depends: duct_core, duct_scene, duct_serialization
  note: 创建 default scene 优先用 scene serializer / scene helper，避免依赖 active SceneDocument 生命周期；
        若实现确需复用 SceneDocument 才加 duct_editor_documents 边。
```

> 不依赖 `duct_editor_documents`：模板服务创建的是磁盘上的默认 scene 文件，不是运行时 Document 对象。

---

## 5. 验收清单（plan §25 PR 6b gate）

- [ ] `duct_editor_project` target 已建，依赖 `duct_core` / `duct_scene` / `duct_serialization`。
- [ ] `CreateProjectFromTemplate` 已实现，调 `GenerateProjectIdV4` 铸造 id。
- [ ] 调 PR 6a 的 `WriteProjectManifestAtomic` 写出 `.ductproj`（不在 core 生成 scene/layout/模板树）。
- [ ] 生成的 `config::Project.id` 非空。
- [ ] 目录结构断言：`§3` 全部路径存在。
- [ ] create-from-template → `LoadProject` round-trip：生成的 `.ductproj` 能被现有 loader 读回。
- [ ] 新增 `duct_test_editor_project` 覆盖 round-trip + 目录结构 + ProjectId 非空。
- [ ] core 层未被修改（writer 在 PR 6a，本 PR 只调用）。
- [ ] watchdog 包裹的 `ctest --preset debug-nmake-no-benchmark` 全绿。

---

## 6. 测试要求

```text
duct_test_editor_project（新增）：
  CreateProjectFromTemplate
    合法 desc -> 返回 config::Project，id 非空
    生成目录树 -> §3 全部路径存在
    .ductproj -> LoadProject 读回 -> 字段与生成时一致
    Main.ductscene -> scene serializer 能读回（或至少文件格式合法）
    engine.toml -> 存在且可解析
    default_layout.ini -> 存在

  错误路径
    父目录不存在 / 无写权限 -> 返回 Err
    项目名非法（含路径分隔符 / 空）-> 返回 Err
```

---

## 7. 反捷径护栏（本 PR 专属）

1. **不许把模板生成下沉到 core。** §3.0 P1b 明确：Project manager UI / templates / recent projects 归属 editor/tools 层。
   core 只拥有 manifest contract（PR 6a）。在 core 生成模板目录树会让 core 依赖 scene serializer + layout 格式，
   破坏层级纪律。
2. **不许在模板服务里跳过 `GenerateProjectIdV4`。** ProjectId 必须由它铸造，不能用 path hash / 项目名哈希 / 硬编码 id。
3. **不许绕过 PR 6a writer 写 manifest。** 模板服务不自己写 `.ductproj`，调 `WriteProjectManifestAtomic`。
   自己写会绕过原子替换 + 非空 id 校验。
4. **不许让模板服务依赖 `duct_editor_documents` / active SceneDocument。** §20.3 note：创建 default scene 用 scene serializer，
   不依赖运行时 Document 生命周期（模板服务可能在 editor 启动前 / 无 document 时被调）。
5. **不许在本 PR 做 Project manager UI。** UI 是后续批次。本 PR 只交付可编程的模板服务 API + 测试。

---

## 8. 完成定义（DoD）

1. `duct_editor_project` target 落地，`CreateProjectFromTemplate` 可用。
2. 生成的项目能被 `LoadProject` 读回，目录结构完整，ProjectId 非空。
3. core 层未被修改，manifest 写出走 PR 6a writer。
4. §5 验收清单全绿。
5. 后续提示：PR 6c `EditorProjectSession` 持有本 PR 或 `LoadProject` 产出的 `config::Project`；
   Project manager UI 后续批次调用本 API。
