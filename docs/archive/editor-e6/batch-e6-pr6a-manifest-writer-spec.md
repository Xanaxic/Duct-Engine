<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# batch-e6-pr6a — P1a Core Project Manifest Writer（可执行 spec）

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-06-23
> 上游：`docs/plans/batch-e6-editor-platform-foundation-plan.md` §3.0 P1a、§25 PR 6a。
> 本 PR 在 §25 序列里是 **PR 6a**，不依赖任何其它 PR（与 PR 1–5 并行）。
> 它在 `duct_core` config 层新增 `.ductproj` v1 manifest **writer**，补上当前只有 `LoadProject` 没有 writer 的缺口。
> **本 PR 只动 core config 层，不碰 document model、不生成 ProjectId、不创建 scene/layout/模板目录树。**

---

## 0. 范围

### 0.1 范围内

- 在 `engine/core/config/` 新增 `SaveProjectManifest(const Project&)` / `WriteProjectManifestAtomic`。
- 只负责 `.ductproj` v1 格式写出 + 字段/路径校验 + 原子替换。
- 要求 `Project.id` 非空（校验，不在此生成——生成在 PR 6b）。
- 字段写出与现有 `LoadProject` 对齐（round-trip 等价）。
- 新增测试 `duct_test_project_config`。

### 0.2 范围外

- ❌ **不生成 `ProjectId`。** `GenerateProjectIdV4()`（`engine/core/identity/project_id.h:11`）已存在，
  ProjectId 铸造是 PR 6b `CreateProjectFromTemplate` 的职责。Core 只拥有 manifest contract。
- ❌ **不创建 scene 文件。** 默认场景创建是 PR 6b 模板服务的职责。
- ❌ **不创建 layout / editor 配置。** `.duct/editor/default_layout.ini` 是 PR 6b 的职责。
- ❌ **不生成模板目录树。** 目录树生成是 PR 6b `CreateProjectFromTemplate` 的职责。
- ❌ 不碰 document model / ProjectSession（PR 6c）。
- ❌ 不加 Project manager UI / recent projects（editor/tools 层，PR 6b 之后）。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md` —— Non-Negotiable Rules 第 4 条（不得用 path hash 当 project 身份）、Code Conventions、第 8 条（不加无谓 wrapper）。
2. `docs/architecture/CODEBASE_REALITY.md` —— 确认 core config 现状。
3. `docs/plans/batch-e6-editor-platform-foundation-plan.md` §3.0 P1a（writer 职责边界）、§22.10/§22.11（身份风险）、§25 PR 6a gate。
4. 现状核对（只读）：
   - `engine/core/config/project_config.h`（`Project` 结构 + `LoadProject` :22 + `ResolveProjectContentPath` / `ResolveProjectDefaultScenePath`）。
   - `engine/core/identity/project_id.h`（`GenerateProjectIdV4()` :11——确认已存在，**勿再写"无生成入口"**）。
   - 现有 `.ductproj` v1 格式（parser 对应的写出格式，round-trip 必须等价）。
   - `engine/core/` 现有原子写模式（若有 `WriteAtomic` 工具可复用；若无，按本 PR 实现原子替换）。

### 1.2 完成后报告

- 被改文件清单（config 新增 writer + 测试）。
- 声明：writer 不生成 ProjectId、不创建 scene、不创建 layout、不生成模板目录树。
- `ProjectId` 非空校验：传 Null id 返回 `Err`。
- §5 验收清单逐条勾选。

---

## 2. 现状（plan §3.0 P1a）

```text
engine/core/config/project_config.h 只有 LoadProject(:22) / ResolveProjectContentPath /
ResolveProjectDefaultScenePath，没有 writer。ProjectId 生成入口已存在：
engine/core/identity/project_id.h:11 GenerateProjectIdV4()。
```

---

## 3. Writer API（plan §3.0 P1a）

```cpp
namespace duct::config {

// 校验 + 写出 .ductproj v1。要求 Project.id 非空（校验，不在此生成）。
// 字段/路径校验失败、id 为 Null、IO 失败均返回 Err，不静默 fallback。
[[nodiscard]] auto SaveProjectManifest(const Project& project,
                                       const std::filesystem::path& manifestPath)
    -> Result<void>;

// 原子替换：写到临时文件 -> fsync -> rename 到目标路径。
// 平台差异（Windows rename 语义）按现有 core 文件工具模式处理。
[[nodiscard]] auto WriteProjectManifestAtomic(const Project& project,
                                               const std::filesystem::path& manifestPath)
    -> Result<void>;

} // namespace duct::config
```

> Windows rename/fsync 语义说明：Windows 上 `std::filesystem::rename` 对已存在目标文件会**替换**（与 POSIX 一致），
> 但若目标被其它进程打开会失败（`ERROR_SHARING_VIOLATION`）。E6 的 `.ductproj` 不被编辑器持续打开（只在 load/save 短暂读写），
> 故 rename-replace 可行。若遇 sharing violation，返回 `Err` + diagnostic（不静默 fallback 到非原子覆盖写）。
> fsync：临时文件写后 `flush` + `fsync`（Windows 上 `commit` on filebuf 或 `_commit`）再 rename，
> 防 crash 后留下半写文件。现有 core 文件工具若有 `WriteAtomic` helper 可复用；若无，按此语义实现。

### 3.1 职责边界（必须钉死）

```text
writer 负责：.ductproj v1 格式写出 + 字段/路径校验 + 原子替换。
writer 不负责：ProjectId 铸造（PR 6b）、scene 创建（PR 6b）、layout 创建（PR 6b）、模板目录树（PR 6b）。
```

### 3.2 校验规则

```text
Project.id 非 Null（传 Null 返回 Err，不写空 id 文件）。
projectPath / projectRoot / contentRoot / defaultScene 路径字段非空且合规。
写出格式与 LoadProject 的 v1 parser 对齐（round-trip 等价）。
路径不越界（无 absolute path 混入 project-relative 字段——继承现有 .ductproj 路径安全策略）。
```

---

## 4. 验收清单（plan §25 PR 6a gate）

- [ ] `SaveProjectManifest` / `WriteProjectManifestAtomic` 已实现。
- [ ] writer 不生成 ProjectId（`GenerateProjectIdV4` 不在 writer 调用路径）。
- [ ] 传 Null `ProjectId` 返回 `Err`（不写空 id 文件）。
- [ ] 原子替换已实现（写临时文件 → rename）。
- [ ] save→load round-trip：写出后 `LoadProject` 读回，字段全等。
- [ ] 新增 `duct_test_project_config` 覆盖 round-trip + Null id 校验 + 原子替换。
- [ ] 只动 core config，不碰 document model / scene / layout / 模板。
- [ ] watchdog 包裹的 `ctest --preset debug-nmake-no-benchmark` 全绿。

---

## 5. 测试要求

```text
duct_test_project_config（新增）：
  SaveProjectManifest
    合法 Project -> 写出 -> LoadProject 读回 -> 字段全等（id / name / paths / defaultScene / engineConfigPath）
    Null ProjectId -> 返回 Err，不产生文件
    路径字段非法（空 / 含 ".." / absolute 混入 project-relative）-> 返回 Err

  WriteProjectManifestAtomic
    写到目标路径 -> 目标文件存在且内容正确
    原子性：写到临时文件后 rename（若平台支持，验证中途不产生半写目标文件）
    覆盖已有文件 -> 新内容完整替换旧内容
```

---

## 6. 反捷径护栏（本 PR 专属）

1. **不许在 writer 里生成 ProjectId。** §3.0 P1a 明确：ProjectId 铸造是 PR 6b 的职责。
   writer 只校验非空。在 writer 里调 `GenerateProjectIdV4` 会把 core config 变成身份铸造点，职责越界。
2. **不许在 writer 里创建 scene / layout / 模板目录树。** 那是 PR 6b `CreateProjectFromTemplate` 的职责。
   core 只拥有 manifest contract，不拥有模板生成。
3. **不许用 path hash 当 project 身份。** `ProjectId` 是 `GenerateProjectIdV4` 产出的稳定 GUID，
   不是路径哈希。writer 校验它非空，不重新计算。
4. **不许静默写空 id。** 传 Null id 必须返回 `Err`，不能写出 `id = ""` 的文件让 loader 静默接受。
5. **不许让 save→load 不 round-trip。** writer 的写出格式必须与现有 v1 parser 对齐；
   若发现 parser 接受的字段 writer 没写，是 bug 不是 feature。

---

## 7. 完成定义（DoD）

1. core config 层有 `SaveProjectManifest` / `WriteProjectManifestAtomic`。
2. writer 只校验+写出，不生成 id / scene / layout / 模板。
3. round-trip 测试绿，Null id 返回 Err。
4. §4 验收清单全绿。
5. 后续提示：PR 6b `CreateProjectFromTemplate` 调 `GenerateProjectIdV4` 铸造 id + 调本 PR writer 写出 manifest；
   PR 6c `EditorProjectSession` 持有 `config::Project`（由 PR 6b 或既有 `LoadProject` 产出）。
