<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# batch-e6-pr10a — E6.9 Future UI Panel Stubs（可执行 spec）

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-06-23
> 上游：`docs/plans/batch-e6-editor-platform-foundation-plan.md` §16（E6.9）、§25 PR 10a。
> 本 PR 在 §25 序列里是 **PR 10a**，依赖 **PR 5**（panel registry，stub panels 需注册稳定名）。
> 它提前占住长期模块边界，验证 panel registry / layout / menu visibility / theme 是否可扩展。
> **本 PR 只做 stub panels 占位，不碰 CODEBASE_REALITY / archmap（那是 PR 10b 的职责）、不实现任何 stub 的真实功能、不引入未来模块的依赖。**
>
> 拆分原因：原 PR 10 只声明依赖 PR 5，但实际要同步全 E6 的 CODEBASE_REALITY + E6 完成标准核实。
> 过早执行 reality sync 会写成"未来完成状态"违反真实/计划边界权威。故拆：PR 10a 只做 stubs（仅依赖 PR 5），
> PR 10b 做文档/reality sync（硬依赖 PR0–PR9 全部落地）。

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

本 PR 只在 stub panel 内容里登记这些未来 owner，不创建 CMake target、不引入依赖。

---

## 4. 验收清单（plan §25 PR 10a gate）

- [ ] 4 个 stub panel（Content Browser / Profiler / Graph / Sequencer）已注册稳定名 + 占位 Draw 显示 planned 信息。
- [ ] 每个 stub 显示 panel name / module status / future owner target / required future dependencies。
- [ ] stub 可通过 menu 显示/隐藏。
- [ ] stub 不宣称功能完成（Draw 含 "Planned" 字样）。
- [ ] 未创建未来模块 CMake target（`duct_editor_content` 等）。
- [ ] 未引入 ImPlot / imnodes / ImSequencer / GraphEditor。
- [ ] **不碰 CODEBASE_REALITY / archmap front-matter**（那是 PR 10b 的职责；本 PR 只动 stub panel 代码 + 注册）。
- [ ] watchdog 包裹的 `ctest --preset debug-nmake-no-benchmark` 全绿。

---

## 5. 反捷径护栏（本 PR 专属）

1. **不许把 stub 当功能实现。** §16.5 / §22.9：stub panel 必须显示 "Planned" + future owner target，
   不能画个空面板或假界面让用户以为 Content Browser 已完成。
2. **不许创建未来模块 CMake target。** §16.4：`duct_editor_content` 等是未来 owner 登记，E6 不建 target、不引入依赖。
3. **不许在本 PR 偷偷实现 stub 的真实功能。** "顺手画个 Content Browser 文件树"是越界——那是 E8 的事。
   本 PR 只占边界 + 验证 registry/layout/menu/theme 可扩展。
4. **不许让 stub 隐藏 planned 标识。** stub 面板即使收起也要在 menu / title 体现 "planned"，
   不能只在 body 文字里标（用户可能不展开）。
5. **不许在本 PR 做 archmap / CODEBASE_REALITY 同步。** 那是 PR 10b 的职责，硬依赖 PR0–PR9 全部落地。
   本 PR 只依赖 PR 5，过早做 reality sync 会写成"未来完成状态"违反真实/计划边界权威。

---

## 6. 完成定义（DoD）

1. 4 个 stub panel 落地，标 planned，可通过 menu 显示/隐藏。
2. 未建未来模块 target，未引入未来 vendor。
3. §4 验收清单全绿。
4. 后续提示：PR 10b 在 PR0–PR9 全部合入后做 archmap + CODEBASE_REALITY + E6 完成标准核实。
