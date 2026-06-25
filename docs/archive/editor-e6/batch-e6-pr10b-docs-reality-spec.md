<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# batch-e6-pr10b — archmap + CODEBASE_REALITY + E6 完成标准核实（可执行 spec）

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-06-23
> 上游：`docs/plans/batch-e6-editor-platform-foundation-plan.md` §24（E6 完成标准）、§25 PR 10b。
> 本 PR 在 §25 序列里是 **PR 10b**，是 E6 的最终收尾 PR，**硬依赖 PR0–PR9 全部落地**（含 PR5b / PR6a/b/c / PR7a/b / PR8 / PR9 / PR10a）。
> 它做架构文档 front-matter 同步 + CODEBASE_REALITY 更新 + E6 完成标准逐条核实。
> **本 PR 不写任何功能代码、不建 CMake target、只动 `docs/architecture/` + `docs/architecture/CODEBASE_REALITY.md` + archmap 生成物。**
>
> 拆分原因：原 PR 10 只声明依赖 PR 5，但实际要同步全 E6 的 CODEBASE_REALITY + 完成标准核实。
> 过早执行会写成"未来完成状态"违反真实/计划边界权威。PR 10a 只做 stubs（仅依赖 PR 5）；
> 本 PR 10b 硬依赖 PR0–PR9 全部落地，确保所有功能 PR 合入后再做 reality sync。

---

## 0. 范围

### 0.1 范围内

- E6 新增模块的 architecture front-matter 与实际 CMake target 一致性核实（PR3/PR1+6c/PR6b/PR9 的模块）。
- `archmap check` + `archmap generate` + `archmap check --generated` 全绿。
- `pytest tools/archmap/tests` 绿。
- `git diff --check` 干净。
- `docs/architecture/CODEBASE_REALITY.md` 更新，反映 E6 新增模块与全部能力。
- plan §24 E6 完成标准逐条核实，记录全绿项与差距项。

### 0.2 范围外

- ❌ 不写任何功能代码 / 不建 CMake target。
- ❌ 不做 stub panels（那是 PR 10a）。
- ❌ 不手编辑 archmap 生成物（`MAP.md` / `architecture.json` / `module-registry.md`）——它们是 `archmap generate` 产物。
- ❌ 不在 PR0–PR9 任一未合入时执行——本 PR 硬依赖全序列。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md` —— Architecture Doc Changes（archmap 流程）、Non-Negotiable Rules 第 6 条（文档更新）。
2. `docs/README.md` —— 文档治理决策树（archmap 触发规则）。
3. `docs/architecture/CODEBASE_REALITY.md` —— 当前真实/计划边界（本 PR 更新它）。
4. `docs/plans/batch-e6-editor-platform-foundation-plan.md` §24（E6 完成标准）、§25 PR 10b。
5. `tools/archmap/` 用法。
6. 各 PR spec 的 DoD（核实每项已落地）。

### 1.2 完成后报告

- 被改文件清单（`docs/architecture/` front-matter + `CODEBASE_REALITY.md` + archmap 生成物）。
- 声明：PR0–PR9 全部已合入（列出每个 PR 的合入证据 / gate 绿证据）。
- §24 E6 完成标准逐条核实结果（全绿项 / 差距项）。
- `archmap check` + `generate` + `check --generated` + `pytest tools/archmap/tests` 全绿输出。

---

## 2. 架构文档 front-matter 核实

E6 新增模块需在 `docs/architecture/` 有对应设计文档 + front-matter：

```text
duct_imgui_theme           （PR 3）
duct_editor_documents      （PR 1 / PR 6c）
duct_editor_project        （PR 6b）
duct_editor_tools          （PR 9）
```

若模块设计文档已在各自 PR 落地，本 PR 只需确认 front-matter 与实际 CMake target 一致；若有遗漏，本 PR 补齐。

### 2.1 archmap 流程

```text
archmap check                 -> 确认 front-matter 与代码一致
archmap generate              -> 重生成 MAP.md / architecture.json / module-registry.md
archmap check --generated     -> 确认生成物与 front-matter 一致
pytest tools/archmap/tests    -> 确认 archmap 工具自身测试绿
git diff --check              -> 干净
```

> 不要手编辑生成物——它们是 `archmap generate` 的产物。

---

## 3. CODEBASE_REALITY 更新（plan §24）

`docs/architecture/CODEBASE_REALITY.md` 是真实 vs 计划边界权威。E6 完成后需反映：

```text
新增模块：duct_imgui_theme / duct_editor_documents / duct_editor_project / duct_editor_tools
Editor 能力升级：
  - Duct Industrial Graphite theme（PR 3，三段式 MakeSource/Resolve/ApplyToStyle）
  - EditorHost 服务容器（PR 4）
  - Panel/Menu/Command registry 注册化（PR 5）
  - Editor Layout Manager + dock 状态归属（PR 5b，io.IniFilename=nullptr）
  - ProjectSession + SceneDocument v0（PR 6c）
  - EditorInputSystem + action map + frame API（PR 7b）
  - ViewportNavigationTool + grid overlay（PR 8）
  - ImGuizmo transform tools + document-scoped transaction（PR 9）
仍 planned（不在 E6 做）：
  - Asset Browser / Material Editor / Blueprint Editor / Animation / Sequencer / Profiler / Graph Editor
  - Mouse Picking / Selection Outline / Multi-Viewport / Play Mode / Prefab
  - keymap.json IO / 可编辑快捷键（§12.7 推迟 seam）
  - icon font runtime wiring（PR 3 定义 EditorIconRole，运行时 atlas 接线 post-E6）
```

---

## 4. E6 完成标准核实（plan §24）

本 PR 逐条核实 §24 的完成标准，记录全绿项与差距项：

### 4.1 前置 foundation（§3.0）

```text
P0 IEditorCommand 已从 SceneWorld 解耦（PR 1）
P1a config 层 manifest writer（PR 6a）
P1b editor/tools 层 CreateProjectFromTemplate（PR 6b）
P2 editor_widgets/editor_ui re-layering（PR 2）
P3 EditorSelection 多选化 + SceneEntityId（PR 7b）
P4 gizmo transform helper 带 parentWorld（PR 9）
```

### 4.2 功能与门槛（§24）

```text
Duct Industrial Graphite theme 三段式 API（PR 3）
EditorHost 服务容器（PR 4）
Panel registry 注册化（PR 5）
Command registry 执行（PR 5）
Dock layout deterministic default + reset + dock 状态单一所有者（PR 5b）
ProjectSession 持有 config::Project（PR 6c）
SceneDocument + DocumentId 派生自 AssetId/源路径 + exactly-one invariant（PR 6c）
EditorInputSystem frame API + action map + context 优先级（PR 7b）
InputChord 文本 round-trip（PR 7a）
RMB + mouse editor camera + WASD/QE/Shift + RMB+滚轮调速持久化（PR 8）
FOV viewport 滚动条（PR 8）
editor_settings.json schema/path/atomic/recovery（PR 8）
Grid floor + theme 颜色（PR 8）
ImGuizmo transform tool + 带父实体正确 + document-scoped transaction（PR 9）
Gizmo 拖拽一次 undo command + undo/redo 恢复（PR 9）
第三方 UI headers adapter-contained（PR 9 compile-boundary）
Stub panels 标 planned（PR 10a）
测试覆盖（各 PR gate）
watchdog ctest 全绿（各 PR gate）
archmap check --generated（本 PR）
CODEBASE_REALITY 更新（本 PR）
```

> 若任一项未达标，作为差距项记录，不假装全绿。

---

## 5. 验收清单（plan §25 PR 10b gate）

- [ ] PR0–PR9 全部已合入（列出每个 PR 的 gate 绿证据）。
- [ ] E6 新增模块 front-matter 与实际 CMake target 一致。
- [ ] `archmap check` + `archmap generate` + `archmap check --generated` 全绿。
- [ ] `pytest tools/archmap/tests` 绿。
- [ ] `git diff --check` 干净。
- [ ] `CODEBASE_REALITY.md` 已更新，反映 E6 新增模块与全部能力（§3 清单）。
- [ ] §24 E6 完成标准逐条核实，全绿项与差距项记录（不假装全绿）。
- [ ] 未手编辑 archmap 生成物。

---

## 6. 反捷径护栏（本 PR 专属）

1. **不许在 PR0–PR9 任一未合入时执行。** 本 PR 是 reality sync，必须基于已落地的代码。
   过早执行会写成"未来完成状态"，违反 CODEBASE_REALITY 真实/计划边界权威。
2. **不许手编辑 archmap 生成物。** `MAP.md` / `architecture.json` / `module-registry.md` 是 `archmap generate` 产物。
   改 front-matter 后 regenerate，不手改生成物。
3. **不许跳过 CODEBASE_REALITY 更新。** §24 完成标准明确要求。E6 新增的模块 + 各能力必须反映，
   否则后续 agent 会误判已实现/未实现。
4. **不许把差距项藏起来。** §24 核实发现未达标项必须显式记录，不能假装全绿。
5. **不许在本 PR 偷偷补功能代码。** 发现某 PR 未达标时，回该 PR 修，不在本 PR 塞代码。
   本 PR 只动文档 + archmap 生成物。

---

## 7. 完成定义（DoD）

1. PR0–PR9 全部已合入并核实。
2. 架构文档 front-matter 与实际 CMake 一致，archmap 三步 + pytest 全绿，`git diff --check` 干净。
3. `CODEBASE_REALITY.md` 反映 E6 新增模块与全部能力。
4. §24 E6 完成标准核实完成，全绿项与差距项记录。
5. §5 验收清单全绿。
6. 后续提示：E6 收尾后，`docs/plans/batch-e6-*.md` 按文档治理规则可移入 `archive/`（§docs/README.md 生命周期规则）；
   E7–E16 各自在 E6 的 registry / document / tool / theme / input 脊柱上接入。
