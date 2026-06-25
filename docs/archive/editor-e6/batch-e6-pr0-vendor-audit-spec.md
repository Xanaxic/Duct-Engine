<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# batch-e6-pr0 — UI Vendor Stack Audit（可执行 spec）

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-06-23
> 上游：`docs/plans/batch-e6-editor-platform-foundation-plan.md` §5（E6.0）、§25 PR 0。
> 本 PR 在 §25 序列里是 **PR 0**，是整个 E6 的第一步，不依赖任何其它 PR。
> **本 PR 只产出治理文档，不写任何 C++ 代码、不动 CMake、不引入任何 vendor 库。**
> 它建立一份 UI Vendor Matrix，作为后续 PR 引入第三方 UI 库时的强制 include-boundary / license / owner 账本。

---

## 0. 范围

### 0.1 范围内（只产出治理文档）

- 新增一份 **UI Vendor Matrix** 文档，记录 E6 触碰的第三方 UI 库的 owner module、license、
  integration mode、public include boundary、replacement strategy 等字段（字段全集见 §3）。
- 对 **E6 full-audit 库**（§2.1）填满 §3 全部字段。
- 对 **未来边界库**（§2.2）只登记 owner module + 用途 + 计划集成批次，**不做 full audit**。
- 在文档里写死 §4 的强制 include-boundary 规则（后续 PR 的 compile-boundary 测试据此验收）。

### 0.2 范围外

- ❌ **不写任何 C++ 代码。** 不引入 ImGuizmo / ImViewGizmo / icon font 的头文件或源码。
- ❌ **不动任何 `CMakeLists.txt`**，不新增 vcpkg 依赖、不加 `find_package`、不加 vendor 子目录。
- ❌ 不 pin 未来边界库（imnodes / ImPlot / ImSequencer / GraphEditor）的 version/commit ——
  它们要到 E11–E14 才集成（plan §26），现在 pin 几个月后必然过期。vendor 审计应在**集成那一刻**做。
- ❌ 不实现 §19.4 的 compile-boundary 测试（那是引入 vendor 的 PR 各自的 gate；本 PR 只定规则）。
- ❌ 不替 ImGuizmo 决定具体 commit —— PR 9 集成时再 pin（本 PR 只确认它是否入 E6 + owner module）。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md` —— "Non-Negotiable Rules" 第 2 条（层级纪律）、第 4 条（不得用 shortcut 顶里程碑）。
2. `docs/README.md` —— 文档治理决策树（本 PR 产文档，必须落对目录、命名合规）。
3. `docs/plans/batch-e6-editor-platform-foundation-plan.md` §4（分层 + 第三方库只进 adapter）、
   §5（vendor audit 全文）、§22.2（第三方 UI 泄漏风险）、§23（不可违反规则）。
4. 现状核对（只读，确认现有 vendor 集成形态）：
   - `engine/ui/imgui_backend/CMakeLists.txt`（Dear ImGui / FreeType 当前如何接入）。
   - `engine/ui/editor_widgets/CMakeLists.txt`（当前 PUBLIC 依赖 `duct_imgui_backend`，几乎为空的占位 target）。
   - 仓库根 vcpkg manifest（`vcpkg.json` 或等价），确认 imgui / freetype 的 feature 声明。

### 1.2 完成后报告

- 被改文件清单（理想情况下只有 1 个新增治理文档，0 个代码/CMake 改动）。
- 声明：未写任何 C++、未动任何 CMake、未引入任何 vendor 库。
- §5 验收清单逐条勾选结果。
- 若现状核对发现 plan §5.4 初版矩阵与真实 CMake/vcpkg 有 drift（如 ImGui feature 名不符），
  在报告里列出 drift 并在矩阵里用真实值，不照抄 plan。

---

## 2. 审计范围（哪些做 full audit，哪些只登记）

> 决策依据（plan §5.2 范围注记）：full audit 只对 **E6 真正集成的 vendor** 做。E11–E14 才用的库
> 现在 pin version 会过期，降为"未来边界登记"。

### 2.1 E6 full-audit 库（必须填满 §3 全部字段）

```text
Dear ImGui Docking         已集成；本 PR 复核 boundary，不重新集成
FreeType                   已集成；本 PR 复核 boundary
ImGuizmo                   PR 9 集成；本 PR 确认 owner=duct_editor_widgets + 入 E6 决策
ImViewGizmo                PR 9 draw-only seam；本 PR 确认 owner=duct_editor_widgets
```

> P2 修订：**icon font 从 full-audit 降为 future/strategy-only**。原 spec 把 "FontAwesome / Lucide Icons"
> 列入 full-audit，但 PR 3 明确不做 icon font runtime loading / atlas build（只定义 `EditorIconRole` 枚举 seam），
> 真正集成 icon font 在 post-E6（imgui_backend font atlas 扩展）。现在 full-audit icon font 会逼执行者猜库、
> 猜 license、猜 codepoint mapping，几个月后集成时必然过期重做（违反 §5.2"vendor 审计应在集成那一刻做"）。
> 故 icon font 移到 §2.2 未来边界登记，只记 owner + 策略 + 计划批次，不做 full audit。

### 2.2 未来边界登记（只记 owner + 用途 + 计划批次，不 full audit）

```text
ImPlot          -> 未来 duct_editor_widgets / duct_debugging_ui（E14）
imnodes         -> 未来 duct_editor_graph（E11）
ImSequencer     -> 未来 duct_editor_timeline（E13）
GraphEditor     -> 未来 duct_editor_graph 参考（E11）
ImThemes        -> duct_imgui_theme 的离线参考/生成来源（非运行时依赖）
Icon font       -> 未来 duct_imgui_theme / imgui_backend font atlas（post-E6 runtime wiring）；
                   E6 只在 PR 3 定义 EditorIconRole 枚举 seam，不集成 runtime font。
                   选型（FontAwesome 6 Free / Lucide 等）+ pin version 在集成那一刻做。
File dialog 候选 -> 未来 Asset Browser / Open / SaveAs 批次（E8）
Custom Duct Widgets -> duct_editor_widgets（随用随加）
```

---

## 3. Vendor Matrix 字段（full-audit 库逐项填满）

每个 full-audit 库记录以下字段。未来边界库只填 `Name / Purpose / Owning Duct module / 计划集成批次`。

```text
Name
Purpose
Source
Pinned version / commit          （未来边界库留空 + 标 "pin at integration time"）
License
Integration mode                 （vcpkg / vendor submodule / header-only vendored 等）
CMake target                     （owner target；未来库写 "future <target>"）
Public include boundary          （允许 #include 第三方头文件的模块；其它模块禁止）
Owning Duct module
Runtime dependency allowed        （yes/no；区分运行时依赖 vs 离线工具/参考）
Persistent data ownership         （恒为 "Duct owns identity/document/format"，见 §4）
Replacement strategy
Known limitations
Verification test                 （引入 PR 的 compile-boundary / smoke test 名；未引入写 "at integration PR"）
```

---

## 4. 强制 include-boundary 规则（写进矩阵文档，后续 PR 据此验收）

> 这是本 PR 最有价值的产出：不是表格本身，而是写死下列规则，让后续引入 vendor 的 PR 有明确红线，
> §19.4 compile-boundary 测试有明确断言对象。

```text
R1 第三方 UI 头文件只出现在 owner adapter 模块的 implementation（.cpp），不进 public header。
R2 第三方 UI 库只负责绘制和交互。
R3 Duct 自己负责 identity / document / command / undo / serialization / project ownership。
R4 第三方 UI 库不得决定持久化格式。
R5 第三方 UI 库不得决定 AssetId / SceneEntityId / GraphNodeId / DocumentId。
R6 每个 vendor adapter 至少有编译测试或 smoke test（在引入它的 PR 落地，不在本 PR）。
R7 vendor 更新必须独立 review（不与功能改动混在一个 PR）。
R8 ImGui 本体 vs duct_imgui_backend target 是两回事：依赖 imgui 本体（画 immediate UI）
   不等于依赖 backend target；boundary 规则分别表述（详见 plan §3.0 P2）。
```

owner → 允许 include 边界（E6 范围内的映射）：

```text
Dear ImGui      -> duct_imgui_backend（已集成）；其它 editor 模块按需 PRIVATE 依赖 imgui 本体画 UI
FreeType        -> duct_imgui_backend（font atlas）
ImGuizmo        -> duct_editor_widgets implementation only（PR 9）
ImViewGizmo     -> duct_editor_widgets implementation only（PR 9）
Icon font       -> future duct_imgui_theme + imgui_backend font atlas wiring（post-E6）；
                   PR 3 only defines EditorIconRole seam; no runtime font include / atlas build.
```

---

## 5. 验收清单（治理门槛，非纯形式文档）

- [ ] 新增一份 UI Vendor Matrix 文档，落在 `docs/` 正确目录、命名合规（见 §6）。
- [ ] §2.1 全部 4 个 full-audit 库都填满 §3 全部字段（无 "TBD" 占位在 license / owner / boundary）。
- [ ] §2.2 全部未来边界库都登记了 owner module + 用途 + 计划集成批次。
- [ ] ImGuizmo 是否入 E6 已明确确认（入；owner=duct_editor_widgets；集成在 PR 9）。
- [ ] Theme 来源策略明确（ImThemes 仅离线参考/生成来源，非运行时依赖）。
- [ ] **Icon font 策略明确**：降为未来边界登记（owner=duct_imgui_theme / font atlas，runtime wiring post-E6），
      E6 只定义 EditorIconRole 枚举 seam；选型 + pin version 延迟到集成那一刻（不在本 PR full-audit）。
- [ ] §4 的 R1–R8 include-boundary 规则 + owner→边界映射已写进文档。
- [ ] 未来边界库（imnodes / ImPlot / ImSequencer / GraphEditor）已登记 owner 但**未** pin version/commit。
- [ ] `git diff`：未碰任何 `.cpp` / `.h` / `CMakeLists.txt` / `vcpkg.json`。
- [ ] 现状 drift（若有，如 ImGui feature 名与 plan §5.4 不符）已在矩阵里用真实值并在报告说明。

---

## 6. 文档落点与命名

> 按 `docs/README.md` 决策树：本文档是"给人读的治理账本/参考表"，不是模块设计文档（不进 `architecture/`，
> 不走 archmap），也不是 blocking 标准（不进 `standards/`）。它是 E6 vendor 治理的单一事实源。

落点二选一（执行者按 §1.1 复核 `docs/README.md` 现状后定，并在报告说明选择理由）：

```text
首选：docs/engineering/ui-vendor-matrix.md
      —— vendor 治理是长期人读账本（owner / license / include boundary），engineering/ 是其家。
      命名合规：小写、连字符、无空格/大写/特殊字符。

备选：docs/reference/ui-vendor-matrix.md
      —— 若维护者认为它更接近"参考表"（如 benchmark baseline 同类）。
```

不在 `plans/` 落最终矩阵：plans 是计划/spec，完成后要归档；vendor matrix 是 E6 全程乃至 E6 之后
长期被引用的活账本，不应随本 batch 一起进 `archive/`。本 spec（计划本身）留在 `plans/`，
产出的矩阵文档进 engineering/ 或 reference/。

---

## 7. 反捷径护栏（本 PR 专属）

1. **不许把未来库现在就 pin 死。** imnodes/ImPlot/ImSequencer 的 version/commit 留空 + 标
   "pin at integration time"。现在 pin = 几个月后过期 = 假精确（违反 plan §5.2）。
2. **不许在本 PR 引入任何 vendor 头文件或 CMake 依赖。** 本 PR 是治理文档，集成动作在各自功能 PR。
3. **不许把矩阵写成空壳。** full-audit 库的 license / owner / include boundary 必须是实值，
   不能 "TBD" 占位 —— 那等于没审计（PR 0 gate 是治理门槛，不是纯形式文档，见 plan §25 PR 0 gate）。
4. **不许新建顶层目录。** 矩阵进 engineering/ 或 reference/ 既有目录（`docs/README.md` 白名单）。
5. **不许照抄 plan §5.4 而不核对现状。** ImGui/FreeType 的真实 feature 名、vcpkg 声明以实际
   `CMakeLists.txt` / `vcpkg.json` 为准；plan 的初版矩阵是设计稿，drift 以代码为准（AGENTS 开头警告）。

## 8. 完成定义（DoD）

1. UI Vendor Matrix 文档落地，目录/命名合规，§3 字段对 full-audit 库填满、对未来库登记。
2. §4 include-boundary 规则（R1–R8 + owner 映射）写进文档，可被后续 PR 的 compile-boundary 测试引用。
3. 未碰任何代码 / CMake / vcpkg manifest。
4. §5 验收清单全绿。
5. 报告含 §1.2 全部产出。
6. 后续提示：PR 3 集成 icon font、PR 9 集成 ImGuizmo 时，各自补 owner adapter 的 compile-boundary
   测试（§19.4），并回填本矩阵的 `Pinned version / commit` 与 `Verification test` 字段。
