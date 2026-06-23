<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# batch-e6-pr10 — E6.9 Future UI Panel Stubs + Docs + CODEBASE_REALITY（可执行 spec）

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-06-23
> 上游：`docs/plans/batch-e6-editor-platform-foundation-plan.md` §16（E6.9）、§24（E6 完成标准）、§25 PR 10。
> 本 PR 在 §25 序列里是 **PR 10**，是 E6 的收尾 PR，依赖 **PR 5**（panel registry，stub panels 需注册稳定名）。
> 它提前占住长期模块边界，验证 panel registry / layout / menu visibility / theme 是否可扩展，并同步架构文档 + CODEBASE_REALITY。
> **本 PR 做 stub panels + 文档同步，不实现任何 stub 的真实功能、不引入未来模块的依赖。**

---

## 0. 范围

### 0.1 范围内

- 4 个 stub panel：Content Browser / Profiler / Graph Editor / Sequencer。
- 每个 stub panel 注册稳定名（PR 5 registry）+ 实现占位 `IEditorPanel::Draw`（显示 planned 信息）。
- 每个 stub 显示：panel name / module status / future owner target / required future dependencies。
- stub 可通过 menu 显示/隐藏。
- 架构文档更新（新增模块 front-matter：`duct_imgui_theme` / `duct_editor_tools` / `duct_editor_project` / `duct_editor_documents`）。
- `archmap check` + `archmap generate` + `archmap check --generated` 全绿。
- `CODEBASE_REALITY.md` 更新，反映 E6 新增模块与能力。
- E6 完成标准（plan §24）逐条核实并记录差距（若有）。

### 0.2 范围外

- ❌ 不实现 Content Browser / Profiler / Graph / Sequencer 的任何真实功能。
- ❌ 不引入 `duct_editor_content` / `duct_editor_profiler` / `duct_editor_graph` / `duct_editor_timeline` /
  `duct_editor_material` / `duct_editor_blueprint` target——它们是未来模块（plan §16.4），E6 只登记边界。
- ❌ 不引入 ImPlot / imnodes / ImSequencer / GraphEditor——§5.2 未来边界库，集成时再审。
- ❌ 不做 Asset Browser 接口（§17）——E8。
- ❌ 不做 Play Mode / Prefab / Material Editor / Blueprint Editor——E10–E16。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md` —— Non-Negotiable Rules 第 6 条（文档更新）、Architecture Doc Changes（archmap 流程）、Code Conventions。
2. `docs/README.md` —— 文档治理决策树（stub panel 文档落点 / archmap 触发规则）。
3. `docs/architecture/CODEBASE_REALITY.md` —— 当前真实/计划边界（本 PR 要更新它）。
4. `docs/plans/batch-e6-editor-platform-foundation-plan.md` §16（E6.9 全文）、§24（E6 完成标准）、
   §26（E6 后路线：E7–E16）、§25 PR 10 gate。
5. PR 5 的 `EditorPanelRegistry`（stub panels 注册稳定名）。
6. `tools/archmap/` 用法（`archmap check` / `archmap generate` / `archmap check --generated` / `pytest tools/archmap/tests`）。

### 1.2 完成后报告

- 被改文件清单（stub panel 占位 + 文档更新 + archmap 生成物）。
- 声明：所有 stub panel 标 planned，不宣称功能完成。
- E6 完成标准（§24）逐条核实结果（全绿 / 差距列表）。
- `archmap check` + `generate` + `check --generated` 全绿输出。
- `CODEBASE_REALITY.md` 更新 diff 摘要。

---

## 2. Stub Panels（plan §16.2 / §16.3）

### 2.1 4 个 stub

```text
Content Browser    -> stableName "duct.content_browser_stub"
Profiler           -> stableName "duct.profiler_stub"
Graph Editor       -> stableName "duct.graph_stub"
Sequencer          -> stableName "duct.sequencer_stub"
```

> PR 5 已注册这些稳定名 + 占位 `IEditorPanel`。本 PR 填占位 Draw 的内容（planned 信息），不建新 target。

### 2.2 每个 stub 显示

```text
Panel name                 （如 "Content Browser"）
Module status              （"Planned — not implemented in E6"）
Future owner target        （如 "duct_editor_content"）
Required future dependencies （如 "Asset Browser / Thumbnail Cache — E8"）
```

### 2.3 Stub 规则（plan §16.5）

```text
Stub panel 明确标识 planned。
Stub panel 不宣称功能完成。
Stub panel 有稳定 panel id。
Stub panel 可通过 menu 显示/隐藏。
```

> §22.9 风险：stub 被误认成功能。措施：Draw 内容必须含 "Planned" 字样 + future owner target，不能只画个空面板。

---

## 3. Future Module Targets（plan §16.4，登记边界，不建 target）

```text
duct_editor_content        -> Content Browser（E8）
duct_editor_profiler       -> Profiler / Debugging UI（E14）
duct_editor_graph          -> Graph Editor（E11）
duct_editor_timeline       -> Timeline / Sequencer（E13）
duct_editor_material       -> Material Editor（E10）
duct_editor_blueprint      -> Blueprint Editor（E12）
```

本 PR 只在 stub panel 内容 + 文档里登记这些未来 owner，不创建 CMake target、不引入依赖。

---

## 4. 架构文档更新（AGENTS.md archmap 规则）

### 4.1 新增模块 front-matter

E6 新增的模块需要在 `docs/architecture/` 有对应设计文档 + front-matter：

```text
duct_imgui_theme           （PR 3）
duct_editor_documents      （PR 1 / PR 6c）
duct_editor_project        （PR 6b）
duct_editor_tools          （PR 9）
```

若模块设计文档已在各自 PR 落地，本 PR 只需确认 front-matter 与实际 CMake target 一致；
若有遗漏，本 PR 补齐。

### 4.2 archmap 流程

```text
archmap check                 -> 确认 front-matter 与代码一致
archmap generate              -> 重生成 MAP.md / architecture.json / module-registry.md
archmap check --generated     -> 确认生成物与 front-matter 一致
pytest tools/archmap/tests    -> 确认 archmap 工具自身测试绿
git diff --check              -> 干净
```

> 不要手编辑生成物（`MAP.md` / `architecture.json` / `module-registry.md`）——它们是 archmap generate 的产物。

---

## 5. CODEBASE_REALITY 更新（plan §24）

`docs/architecture/CODEBASE_REALITY.md` 是真实 vs 计划边界权威。E6 完成后需反映：

```text
新增模块：duct_imgui_theme / duct_editor_documents / duct_editor_project / duct_editor_tools
Editor 能力升级：
  - EditorHost 服务容器（PR 4）
  - Panel/Menu/Command registry 注册化（PR 5）
  - Editor Layout Manager + dock 状态归属（PR 5b）
  - ProjectSession + SceneDocument v0（PR 6c）
  - EditorInputSystem + action map（PR 7b）
  - ViewportNavigationTool + grid overlay（PR 8）
  - ImGuizmo transform tools + transaction（PR 9）
  - Duct Industrial Graphite theme（PR 3）
仍 planned（不在 E6 做）：
  - Asset Browser / Material Editor / Blueprint Editor / Animation / Sequencer / Profiler / Graph Editor
  - Mouse Picking / Selection Outline / Multi-Viewport / Play Mode / Prefab
  - keymap.json IO / 可编辑快捷键（§12.7 推迟 seam）
```

---

## 6. E6 完成标准核实（plan §24）

本 PR 逐条核实 §24 的完成标准，记录全绿项与差距项：

### 6.1 前置 foundation（§3.0）

```text
P0 IEditorCommand 已从 SceneWorld 解耦（PR 1）
P1a config 层 manifest writer（PR 6a）
P1b editor/tools 层 CreateProjectFromTemplate（PR 6b）
P2 editor_widgets/editor_ui re-layering（PR 2）
P3 EditorSelection 多选化 + SceneEntityId（PR 7b）
P4 gizmo transform helper 带 parentWorld（PR 9）
```

### 6.2 功能与门槛（§24）

```text
Duct Industrial Graphite theme（PR 3）
EditorHost 服务容器（PR 4）
Panel registry 注册化（PR 5）
Command registry 执行（PR 5）
Dock layout deterministic default + reset（§9，PR 5b 落地）
ProjectSession 持有 config::Project（PR 6c）
SceneDocument + DocumentId 派生自 AssetId/源路径（PR 6c）
Input actions + context 优先级（PR 7b）
RMB + mouse editor camera（PR 8）
WASD/QE/Shift camera movement（PR 8）
RMB+滚轮调速 + 持久化（PR 8）
FOV viewport 滚动条（PR 8）
InputChord 文本 round-trip（PR 7a）
Grid floor + theme 颜色（PR 8）
ImGuizmo transform tool + 带父实体正确（PR 9）
Gizmo 拖拽一次 undo command（PR 9）
Undo/redo 恢复 gizmo transform（PR 9）
第三方 UI headers adapter-contained（PR 9 compile-boundary）
Stub panels 标 planned（本 PR）
测试覆盖（各 PR gate）
watchdog ctest 全绿（各 PR gate）
archmap check --generated（本 PR）
CODEBASE_REALITY 更新（本 PR）
```

> §9 EditorLayoutManager 已补开 PR 5b 专属实现；本 PR 核实 PR 5b 已落地，dock 状态归属（§9.7）已处理。
> 若 PR 5b 尚未合入，作为差距项记录。

---

## 7. 验收清单（plan §25 PR 10 gate）

- [ ] 4 个 stub panel（Content Browser / Profiler / Graph / Sequencer）已注册稳定名 + 占位 Draw 显示 planned 信息。
- [ ] 每个 stub 显示 panel name / module status / future owner target / required future dependencies。
- [ ] stub 可通过 menu 显示/隐藏。
- [ ] stub 不宣称功能完成（Draw 含 "Planned" 字样）。
- [ ] 未创建未来模块 CMake target（`duct_editor_content` 等）。
- [ ] 未引入 ImPlot / imnodes / ImSequencer / GraphEditor。
- [ ] E6 新增模块 front-matter 与实际 CMake target 一致。
- [ ] `archmap check` + `archmap generate` + `archmap check --generated` 全绿。
- [ ] `pytest tools/archmap/tests` 绿。
- [ ] `git diff --check` 干净。
- [ ] `CODEBASE_REALITY.md` 已更新，反映 E6 新增模块与能力。
- [ ] E6 完成标准（§24）逐条核实，全绿项与差距项记录。
- [ ] watchdog 包裹的 `ctest --preset debug-nmake-no-benchmark` 全绿。

---

## 8. 反捷径护栏（本 PR 专属）

1. **不许把 stub 当功能实现。** §16.5 / §22.9：stub panel 必须显示 "Planned" + future owner target，
   不能画个空面板或假界面让用户以为 Content Browser 已完成。
2. **不许创建未来模块 CMake target。** §16.4：`duct_editor_content` 等是未来 owner 登记，E6 不建 target、不引入依赖。
   提前建会让 archmap / 依赖图出现空 target，且未来模块需求未定时形状会变。
3. **不许手编辑 archmap 生成物。** AGENTS.md archmap 规则：`MAP.md` / `architecture.json` / `module-registry.md`
   是 `archmap generate` 产物，不是源。改 front-matter 后 regenerate，不手改生成物。
4. **不许跳过 CODEBASE_REALITY 更新。** §24 完成标准明确要求。CODEBASE_REALITY 是真实 vs 计划边界权威，
   E6 新增的 7 个模块 + 各能力必须反映，否则后续 agent 会误判已实现/未实现。
5. **不许在本 PR 偷偷实现 stub 的真实功能。** "顺手画个 Content Browser 文件树"是越界——那是 E8 的事。
   本 PR 只占边界 + 验证 registry/layout/menu/theme 可扩展。
6. **不许让 stub 隐藏 planned 标识。** stub 面板即使收起也要在 menu / title 体现 "planned"，
   不能只在 body 文字里标（用户可能不展开）。

---

## 9. 完成定义（DoD）

1. 4 个 stub panel 落地，标 planned，可通过 menu 显示/隐藏。
2. 架构文档 front-matter 与实际 CMake 一致，archmap 三步全绿。
3. `CODEBASE_REALITY.md` 反映 E6 新增模块与能力。
4. E6 完成标准（§24）核实完成，全绿项与差距项记录。
5. §7 验收清单全绿。
6. 后续提示：E6 收尾后，`docs/plans/batch-e6-*.md` 按文档治理规则可移入 `archive/`（§docs/README.md 生命周期规则）；
   E7–E16 各自在 E6 的 registry / document / tool / theme / input 脊柱上接入。
