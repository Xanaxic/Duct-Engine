# Batch PM2 — Project Manager 预览 UI 产品化可执行规范

状态：待实现；方向已获用户批准

Authored against repository baseline: `1d79de80 feat(editor): refine project manager visual preview`

视觉基准：已批准的 `duct_editor --pm-visual-preview` 实现和 PM1 参考

主要实现目标：在保留已批准预览外观的同时，用一套正式的 Project Manager UI 栈替换重复的预览/产品渲染树

## 0. 执行者契约

本文档是一份可执行的 implementation specification。由于实现工作可能会委托给 secondary model，
因此本文档特意写得十分明确。执行者在修改代码前必须遵守以下规则：

1. 阅读 `CLAUDE.md`、`AGENTS.md`、`docs/architecture/CODEBASE_REALITY.md`、相关的 editor UI
   architecture 文档、两份 engineering coding-guideline 文档以及 `docs/README.md`。
2. 验证 preview source、production surface、CMake targets、tests 和 architecture checker
   仍与 Section 3 中记录的 repository facts 一致。如果它们发生了实质性偏移，必须停止并在实现前
   更新本规范。不得围绕更新后的代码默默重新解释本计划。
3. 保留 dirty worktree 中与本任务无关的用户修改。不得 reset、checkout、delete 或 rewrite
   explicit batch scope 之外的文件。
4. 按顺序执行各 batch。前一个 batch 的 automated gate 和要求的 visual checkpoint 未通过前，
   不得开始后一个 batch。
5. 不得以现有 production Project Manager 作为视觉起点。已批准的 fake preview 才是 visual
   oracle。当现有 DGUI 和 editor-widget APIs 会妨碍精确重建时，它们不具有 compatibility
   priority。
6. 不得将 2,600 行的 preview implementation 复制到另一个巨型文件中。应将其 geometry、
   drawing algorithms、interaction contracts 和 state transitions 提取到本文定义的 formal
   layers 中。
7. 本 batch 不得实现 Template Catalog persistence、project rename/duplicate、Save as Template IO、
   editor settings persistence changes、update services、localization 或其他 product subsystems。
   这些属于后续的 product-integration batches。
8. 本 UI migration 明确允许使用 mock projects、templates、settings values 和 modal drafts。
   它们必须来自 app-owned mock provider，且绝不得嵌入 DGUI、editor widgets 或 editor surfaces。
9. Mock mode 必须是显式的 bootstrap/data-source selection。真实 index、settings file 或
   controller operation 失败后，绝不得将其作为 fallback 使用。
10. 当没有真实 subsystem 处理某个 external action 时，绝不得将其报告为成功。Mock-mode
    actions 可以更新 in-memory UI state、打开/关闭 modal 或记录 emitted intent；但不得声称
    project、template、directory、settings file、update check 或 rename 已完成。
11. 在需要实现 parity 时，允许且应当使用 DrawList。它只能存在于 DGUI 或 editor-widget 的
    private implementation files 中，不得出现在 public headers 或
    `engine/ui/editor_surfaces/**` 中。
12. build 通过不代表 visual completion。用户批准的 visual matrix 是 blocking acceptance gate。

### 0.1 决策优先级

本规范取代任何要求在同一 batch 中将所有 Project Manager business features 实现为 real 的旧版
PM2/PM3 表述。PM1 仍是 approved visual source，但其 preview-local architecture 不是目标
architecture。

当 requirements 看起来发生冲突时，按以下顺序处理：

1. 保留 approved preview 的 visible result 和 interaction composition。
2. 强制执行本规范中的 formal layer 和 ownership boundaries。
3. 让缺失的 business integrations 保持 explicit，并由 mock-backed 实现支撑。
4. 在不削弱第 1–3 项的前提下，保留已经正常工作的 real controller behavior。
5. 对于已替换的 Project Manager UI contracts，优先选择 deletion 或 direct migration，而不是
   compatibility shims。

执行者必须停止，不得选择其他 priority order。

## 1. 目标

将已批准的 Project Manager 假预览转换为唯一的正式 Project Manager UI 场景。

完成后的批次必须具备以下特性：

- 无项目编辑器入口使用与已批准预览相同的导航、工具栏、项目行、模板卡片、详情面板、状态栏、响应式布局和模态框。
- 只有一个渲染器和一棵组件树。`--pm-visual-preview` 不再选择第二个手写页面。
- 正式 UI 通过以下依赖链实现：

  ```text
  editor-app data source / UI-state owner / intent handler
      -> duct_editor_surfaces page composition
      -> duct_editor_widgets Project Manager components
      -> duct_dgui controls, scopes, geometry, and draw primitives
      -> duct_ui_runtime / duct_imgui_theme / private Dear ImGui substrate
  ```

- 现有 DGUI 和 Project Manager widget 实现可以在其消费者迁移后重写或删除。旧外观不是兼容性契约。
- 默认项目和模板由显式的 app-owned mock source 提供，使正式场景在后续加入真实产品集成时仍保持视觉填充。
- 将来的真实 ProjectIndex、Template Catalog 或 Settings adapter 可以替换 mock source，而无需改变 DGUI、Project Manager widgets、surface geometry 或 modal composition。
- 在 1360×980 以及 Wide、Compact、Narrow、100% DPI 和 150% DPI 检查点上保留已批准的视觉结果。

## 2. 范围

### 2.1 范围内

- 重构前将当前预览冻结为持久的视觉和几何基准。
- 建立 Project Manager 参考矩阵和提取台账。
- 重建或扩展预览所需的 DGUI 原语：
   - 稳定 ID 项行为；
   - 语义化按钮变体；
   - 图标/文本对齐；
   - 文本输入和搜索框；
   - select/combo；
   - checkbox/toggle；
   - region/scroll/clip scope；
   - modal/form frame scope；
   - 文本测量和裁剪；
   - surface/border/accent 绘制；
   - 确定性几何辅助函数。
- 构建正式的 Project Manager widgets：
   - 导航；
   - 项目工具栏；
   - 模板工具栏；
   - 项目行/卡片；
   - 模板卡片；
   - 项目详情面板；
   - 模板详情面板；
   - 状态栏；
   - Settings dialog；
   - New Project dialog；
   - Save as Template dialog；
   - remove/delete confirmation dialog。
- 将 Project Manager 响应式几何从 app-local preview code 移动到纯 surface-layout contract。
- 用基于正式 widgets 的纯组合替换当前生产版 `project_manager_surface.cpp`。
- 移除 `duct_editor_surfaces` 对 Dear ImGui 的直接依赖。
- 添加显式 mock provider 和 app-owned Project Manager UI state。
- 在可行的地方保留并适配现有真实 ProjectIndex adapter path，同时将 mock mode 保持为本批次的批准默认模式。
- 正式场景达到 parity 后，移除重复的 preview renderer、preview-only state、preview-only font resolver 和 CLI 分支。
- 完成消费者审计后，移除已替换的 Project Manager widget APIs 和陈旧代码。
- 更新 CMake、测试、architecture checker、架构文档和 codebase-reality 文档。

### 2.2 明确不在范围内

- 持久化的 Project Template ID 或 `.ducttemplate` 格式。
- Template Catalog service 或自定义模板目录事务。
- 真实的 Save as Template、Delete Template 或 Open Template Folder 行为。
- 真实的 Rename 或 Duplicate project 操作。
- 扩展 project manifest 或 recent-project index schema。
- 为 `EditorSettings` 扩展 UI scale、startup behavior 或 default project location。
- localization subsystem、language selection、update channel 或 update checker。
- 缩略图生成、资产预览或缩略图缓存。
- 新的 scripting、dependency、asset-database、package 或 binary-copy 语义。
- 替换 Dear ImGui 或现有的 backend/runtime/theme/font/icon ownership。
- 重新设计无关的 editor gizmos、viewport widgets、panels 或 workbench surfaces。
- 通用的跨产品 screenshot testing framework。
- 宣称 Project Manager business workflow 已达到 production-complete。

### 2.3 本批次允许的完成声明

唯一有效的完成声明是：

> 已批准的 Project Manager preview UI 已重建为正式的分层 Project Manager scene，并使用显式 mock data source，且不存在重复 renderer。

执行者不得声称 Templates、Settings persistence、Rename、Duplicate、Save as Template、update checking 或全部 project actions 已达到 production-ready。

## 3. 当前仓库事实

这些事实已在本文编写时的基线中验证，必须在实现前重新检查。

### 3.1 当前重复渲染路径

`editor-app/app/manager/project_manager_render_path.cpp` 当前在活动的 ImGui 窗口内进行分支：

```text
visualPreview == true
    -> DrawProjectManagerVisualPreview(...)
visualPreview == false
    -> BuildProjectManagerSurfaceViewModel(...)
    -> editor::ui::DrawProjectManagerSurface(...)
```

预览路径和产品路径不共享组件树。

- `editor-app/app/manager/project_manager_visual_preview.cpp` 约为 141 KB，包含 app-local DrawList controls、fake projects/templates、dialogs、page sections 和 status content。
- `engine/ui/editor_surfaces/project_manager_surface.cpp` 约为 29 KB，使用另一套 generic control composition。
- 因此，视觉不一致是架构问题，而不是小型样式 bug。

### 3.2 预览事实来源

已批准的预览实现包含相关的提取来源：

| 预览实现区域 | 当前来源 | 正式目标 |
|---|---|---|
| 调色板/上下文/字体/图标辅助函数 | `project_manager_visual_preview.cpp` private helpers | DGUI style/draw primitives 或 widget-private helpers |
| `Button`、`TextButton` | preview private helpers | DGUI controls |
| `DrawSearchField` | preview private helper | DGUI search/text-input control |
| settings input/select/toggle helpers | preview private helpers | DGUI form controls |
| modal popup framing | preview modal functions | DGUI modal scope + Project Manager dialog widgets |
| 导航 | `DrawNavigation` | Project Manager navigation widget |
| 项目工具栏 | `DrawProjectToolbar` | Project Manager toolbar widget |
| 模板工具栏 | `DrawTemplateToolbar` | Project Manager toolbar widget |
| 项目行 | `DrawProjectRow` | Project Manager project-row widget |
| 项目列表滚动 | `DrawProjectList` | surface layout + DGUI region/virtual-list scope |
| 项目详情 | `DrawDetailPanel` | Project Manager detail-panel widget |
| 模板卡片/列表 | `DrawTemplateCard`、`DrawTemplateList` | Project Manager template-card widget + surface layout |
| 模板详情 | `DrawTemplateDetailPanel` | Project Manager detail-panel widget |
| 状态 | `DrawStatusBar` | Project Manager status-bar widget |
| 响应式/模态框几何 | `project_manager_visual_preview_layout.*` | 纯 `editor_surfaces` layout resolver |
| fake arrays 和 draft state | preview `.cpp` / `.h` | app-owned mock provider 和 UI state |

执行者必须有意识地迁移此表中的每一行。仅仅因为存在名称相似的旧 widget，并不代表该行已经完成。

### 3.3 当前 DGUI 和 widgets

- `duct_dgui` 已拥有 Duct geometry、style、drawing、budget/effects、base widgets 和 virtual list。Dear ImGui 是 PRIVATE dependency。
- `DguiButtonDesc` 及相关 base widgets 已存在，但其当前输出不是 preview oracle。
- `duct_editor_widgets` 包含 generic buttons、feedback、panels、`DuctProjectRow` 和 `DuctProjectCard`。
- 在本文编写时的基线中，`DuctProjectRow` 和 `DuctProjectCard` 没有 non-test/non-surface product consumers。使用 `rg` 重新检查后，可以在不添加 compatibility wrapper 的情况下替换它们。
- 其他 DGUI APIs 被 viewport chrome、feedback widgets、panel shell 和 DGUI Lab 使用。在这些消费者完成迁移或确认不受影响前，不得删除这些 API。

### 3.4 相对于目标的当前 surface 边界违规

- `duct_editor_surfaces` 当前调用 `ImGui::*`，使用 `ImDrawList`、`BeginChild`、`SameLine` 和 popup APIs。
- `engine/ui/editor_surfaces/CMakeLists.txt` 直接查找并链接 `imgui::imgui`。
- 现有 architecture checker 保护的是 Project Manager drawing 位于 surface 的旧规则；它目前还没有禁止 surface 使用 ImGui。

必须随代码一起更新 checker 和文档。当它们编码的是将被替换的架构时，它们不是不可变的约束。

### 3.5 现有真实产品基础

- `ProjectManagerController` 已拥有真实的 recent-index loading、open/import/scan/create、favorite、refresh、remove、reveal-path resolution 和显式 index-warning behavior。
- `EditorProjectIndex` v1 和 atomic index persistence 已存在于 `engine/tools/editor_project/project_index.*`。
- 当前 project creation service 只创建真实的 default empty project template。
- `EditorSettings` 当前为 v2，拥有 viewport-camera 和 window settings。本批次不改变其 schema。
- Product UI backend initialization、fonts、icon atlas、texture policy、DPI detection 和 runtime initialization 已存在。本批次复用这些 owners。

### 3.6 现有视觉资源

生成的 icon pipeline 已包含 Project Manager 和 preview template roles。新的正式 widgets 落地后，执行者必须审计实际消费者。仅由已删除的 fake templates 使用的 roles，只有在 reference fixture 不再需要它们后才能移除；否则它们仍是本批次有效的 UI fixture assets。

## 4. 定义

### 4.1 正式场景

“正式场景”是指通过 engine UI targets 和真实 app render path，由常规无项目编辑器入口绘制的
Project Manager。这并不意味着每个按钮都已经具备持久化的业务实现。

### 4.2 视觉基准

视觉基准是编写基线下已批准的 PM1 fake preview。它是输出契约，而不是源代码契约。实现可以
完全改变；但可见结果不得随意重新设计。

### 4.3 视觉一致性

视觉一致性要求匹配以下内容，但有意设置为可变的文本/数据除外：

- 区域顺序和尺寸；
- 外边距和区域间间距；
- 字体族、角色、大小、字重、基线和裁剪；
- 控件高度、内部内边距、图标大小以及图标/文本对齐；
- 背景、边框、分隔线、悬停、选中、禁用和危险色；
- 圆角和边框厚度；
- project-row 和 template-card 组合；
- detail-panel 操作分组；
- 滚动条所有权和裁剪；
- modal header/content/footer 构造；
- 响应式断点行为；
- DPI 缩放行为。

“看起来更干净”、“使用标准 widget”或“足够接近”都不构成验收依据。

### 4.4 显式 mock 源

显式 mock 源是由配置选择的、由 app 所有的确定性数据。它可以表示项目、模板、设置值、时间戳、
徽章和模态框草稿，但目的仅限于开发和检查 UI。

它不是：

- real data 失败后的 fallback；
- 持久化格式；
- controller；
- filesystem service；
- 隐藏的 success path；
- 第二个 renderer。

### 4.5 fixture 与 renderer 的区别

fixture 向产品入口使用的同一个正式 surface 提供 view-model 数据。renderer 拥有绘制代码。本批次
可以保留 fixture，但必须删除 preview renderer。

## 5. 严格架构不变量

### 5.1 依赖与所有权表

| Layer | 所有者 | 可依赖 | 不得拥有或包含 |
|---|---|---|---|
| `duct_dgui` | Duct geometry、由主题派生的度量、低级控件、scope、裁剪、绘制原语 | core, theme, UI runtime, PRIVATE ImGui | Project Manager model、app state、controller、platform dialogs、project IO |
| `duct_editor_widgets` | 无状态 Project Manager 视觉组件和交互结果 | core, theme/runtime, DGUI, PRIVATE ImGui | ProjectIndex、mock catalogs、modal workflow state、filesystem、platform、controller |
| `duct_editor_surfaces` | 响应式页面几何、组件组合、view-model 验证、intent 聚合 | core, UI runtime, editor widgets，以及仅在公共且必要时使用的 DGUI types | ImGui、DrawList、RGB 字面量、popup 实现、controller、IO、native dialogs |
| `duct_editor_app` | mock/real adapters、UI state、modal drafts、data-source selection、intent handling、native dialogs、现有 controller | lower UI layers 和 product services | 从 DGUI/widgets 重复的可复用原语绘制 |
| backend/runtime/theme | context、atlas、fonts、textures、DPI-scaled runtime tokens、render lifecycle | 现有 lower engine services | Project Manager workflow |

### 5.2 公共头文件规则

DGUI、editor widgets 和 editor surfaces 中的公共头文件不得暴露：

- `ImGui*` types;
- `ImVec*`;
- `ImRect`;
- `ImDrawList`;
- `ImTextureID`;
- `ImGuiID`;
- ImGui flag types；
- backend-owned pointers whose lifetime extends across frames.

使用 `DguiVec2`、`DguiRect`、语义化枚举、借用的 string views、spans 和显式 result types。

### 5.3 DrawList 规则

只有在以下条件全部满足时，才能保留 Preview DrawList 算法：

1. 代码位于 DGUI 或 editor-widget 的 private `.cpp` 中。
2. 几何由语义化度量或纯 geometry helper 解析。
3. 颜色来自 theme/DGUI roles，而不是本地 packed RGB literals。
4. 项目具有独立于可见标签的 stable ID。
5. Hover、pressed、selected、disabled、clipping 和 double-click 行为均为显式行为。
6. DPI 缩放由 runtime tokens/metrics 派生。
7. 不得跨帧或跨重建缓存 draw list、font、atlas、texture、context 或 backend 的指针。
8. 函数不得直接读取 mock 或 business data。
9. 可失败的 icon/font/runtime lookup 返回 `Result` error，而不是绘制 fallback glyph。

### 5.4 稳定 ID

- 可见文案和项目身份必须是分离的字段。
- Mock stable IDs 使用显式的非持久化命名空间，例如
   `mock.project.fft-ocean` 和 `mock.template.empty-project`。
- Mock IDs 绝不得解析为 `ProjectId`、写入磁盘，或暴露为未来持久化
   contract。
- Real adapters 继续从 typed `ProjectId` formatting 派生 stable UI IDs。
- 列表排序/过滤不得改变项目身份。

### 5.5 状态所有权

Surface 和 widgets 在帧之间无状态。由 app 所有的 `ProjectManagerUiState` 包含：

- active tab；
- selected project stable ID；
- selected template stable ID；
- project 和 template search text；
- sort preset；
- template filter；
- narrow-layout detail drawer open/closed state；
- active modal kind；
- pending confirmation target；
- editable mock settings values；
- New Project draft；
- Save as Template draft；
- 如开发者验证需要，记录 last emitted mock intent/diagnostic。

每帧 hovered/pressed state 仍由 Dear ImGui 保持。本批次不将持久化的 project/template/business state
放入 `ProjectManagerUiState`。

### 5.6 错误行为

- 无效的 view-model identity、重复 stable ID、无效 selection、无效 span、必需的 null
   buffer、unbalanced scope、missing theme/font/icon 或 invalid geometry 时返回 `Err`。
- 配置的 real data source 失败时可以显示 error model；但绝不得切换到 mocks。
- 配置的 mock data source 必须显式且确定性地创建。
- 未实现的 external intent 必须记录为 unhandled 或显示为 neutral diagnostic；不得显示 success toast，
   也不得改变代表 filesystem 的状态。
- 子 widget 的错误必须携带 component context，经由 surface 和 render path 继续向上传播。

## 6. 目标运行时路径与状态机

### 6.1 目标启动路径

```text
duct_editor with no project
  -> ResolveEditorBootstrap
  -> explicit ProjectManagerDataMode selected for this batch
       ReferenceMock (approved default)
       RecentIndex (existing real path, no mock fallback)
  -> RunProjectManager
  -> ProjectManagerRenderPath owns backend/runtime frame lifecycle
  -> app builds ProjectManagerSurfaceViewModel from selected provider
  -> DrawProjectManagerSurface
  -> formal Project Manager widgets
  -> DGUI
  -> action intents returned to app
  -> app updates UI state or delegates supported intents to existing controller
```

目标路径中不存在 `visualPreview` 绘制分支。

### 6.2 帧状态机

```text
Begin frame
  -> create borrowed UiDrawContext
  -> validate app UI state against provider data
  -> build borrowed view model and stable storage
  -> resolve pure responsive layout
  -> draw surface/widgets
  -> collect zero or more ordered intents
  -> end ImGui window/frame
  -> process intents in app owner
  -> persist only when a real existing controller action is explicitly supported
```

widget 绘制期间不得发生 controller 或 filesystem mutation。

### 6.3 本地 UI intents

以下属于 app-local，在 mock mode 中可以完整支持：

- 更改 active tab；
- 选择 project/template；
- 切换 mock favorite display state；
- 更改 search/sort/filter；
- 打开/关闭 narrow detail drawer；
- 打开/关闭 modal；
- 编辑 form buffers；
- 更改 mock settings controls；
- 打开/关闭 confirmation；
- 验证 mock form；
- 发出 confirmation intent。

Mock favorite changes 明确属于 ephemeral UI state，不是 ProjectIndex writes。

### 6.4 外部 intents

Surface 必须发出以下 intents，但本批次不要求实现它们：

- 打开 project；
- 打开 folder；
- duplicate；
- save as template；
- rename；
- 从列表移除；
- 创建 project；
- import；
- scan folder；
- 删除 custom template；
- 打开 template folder；
- 保存 settings；
- check for updates。

现有由 controller 支持的 actions 可以继续通过 real adapter path 接线。不支持的 mock actions
不得伪造 success result。

### 6.5 Modal 状态机

```text
Closed
  -> OpenRequested(kind, optional target stable ID)
  -> app initializes a fresh draft from provider data
  -> Opening
  -> Open
       Edit -> Open
       Cancel/Escape/HeaderClose -> Closed and discard draft
       Confirm invalid -> Open with validation result
       Confirm valid -> emit external intent, then:
           mock mode: close without success claim
           supported real handler: close only after handler accepts request
           handler error: remain open or show explicit error according to action contract
```

widget 可以绘制 modal 并返回按钮结果，但不得拥有此状态机。

## 7. 正式 View-Model 与 Intent 契约

### 7.1 必需的模型形状

将当前最小化的 Project Manager model 替换为足以表达预览、且无需从 widgets 读取 app state 的模型。

公共 surface model 必须包含以下领域。确切类型名称可以遵循现有命名，但不得省略字段和所有权：

#### Project row 视图

- stable ID;
- display name;
- project path display text;
- engine-version text;
- last-edited text;
- optional created text;
- optional project-type text;
- zero or more tag views, each with semantic tone;
- optional status badge with semantic tone;
- valid/missing/corrupt state;
- favorite;
- selected;
- optional thumbnail icon role or neutral-placeholder mode;
- enabled/openable flags;
- optional diagnostic.

#### Template card 视图

- stable ID;
- display name;
- description;
- source kind: built-in or custom;
- compatible-engine text;
- tags;
- selected;
- optional neutral preview/icon role;
- can delete;
- can open folder;
- can create project.

#### Page/status 视图

- active tab;
- project/template search buffers supplied as writable app-owned storage;
- sort preset and available presets;
- template filter and available filters;
- project/template spans;
- selected detail views;
- engine version text;
- indexed/visible count text;
- last scan text;
- optional right-side status action only when a handler exists or when explicit mock interaction is
  intended;
- banner/diagnostic views;
- responsive drawer state pointer or an equivalent result-driven contract.

#### Modal 视图

- modal kind;
- title/copy;
- app-owned writable buffers;
- selected option indices/IDs;
- validation state;
- pending target stable ID;
- enabled/disabled confirm state;
- optional explicit handler-support state.

### 7.2 借用与分配规则

- Surface models 为一次 draw call 借用 strings/spans/buffers。
- `ProjectManagerSurfaceAdapterStorage` 或其替代者拥有 backing strings 和 vectors。
- Widgets 返回后不得保留 string pointers 或 spans。
- Per-frame adapter rebuilds 可以分配内存；per-row widget drawing 不得复制整个 collections。
- mock provider 拥有不可变的 catalog seed data；可变 UI state 单独存放。

### 7.3 Intent 规则

每个可操作控件都返回一个 intent，其中包含：

- action kind；
- 适用时的 target stable ID；
- 仅在必要时提供 textual draft payload；
- 可能存在歧义时的 source tab/modal context。

Intent 顺序必须是确定性的。例如：

- project-row single click -> `SelectProject`；
- valid project-row double click -> `SelectProject`，然后 `OpenProject`；
- favorite control click -> 仅 `ToggleFavorite`，不得同时选择/打开该 row；
- narrow drawer close -> `CloseDetailDrawer`；
- modal confirm -> 一个 confirm intent；同一帧内不得重复提交 button + Enter。

无效或 disabled controls 不发出 intent。

### 7.4 模型验证

绘制任何 child widget 前，验证：

- 所有 stable IDs 均非空，且在其 domain 内唯一；
- 最多有一个 selected project 和一个 selected template；
- selected IDs 存在于对应的 visible/source collection 中；
- writable buffer pointer 和 capacity pair 必须同时有效或同时不存在；
- active modal 具备所有必需的 draft buffer；
- enum values 在有效范围内；
- tag/status spans 具有有效 labels；
- requested icon roles 存在于 runtime registry 中；
- mock provider data 声明自身为 mock，且不冒充 persistent IDs。

## 8. Mock Provider 契约

### 8.1 文件与所有者

在以下位置创建 app-owned mock data：

- `editor-app/app/manager/project_manager_mock_data.h`
- `editor-app/app/manager/project_manager_mock_data.cpp`
- `editor-app/app/manager/project_manager_ui_state.h`
- `editor-app/app/manager/project_manager_ui_state.cpp`

不得将 mock arrays 放入 engine UI targets。

### 8.2 确定性种子数据

将已批准的 PM1 project 和 template 内容从
`project_manager_visual_preview.cpp` 移入 mock provider；除非 reference matrix 记录并批准变更，否则不得改变可见字符串。

mock provider 必须包含足够的状态，以覆盖：

- selected favorite valid project；
- valid non-favorite project；
- WIP/status-tag composition；
- sample/status-tag composition；
- needs-upgrade warning composition；
- missing-path error composition；
- built-in template；
- custom template；
- selected template；
- delete-capable custom-template detail；
- populated status bar；
- every modal。

这些标签是 UI fixture，不代表真实 engine subsystems 已存在。

### 8.3 Mock 模式变更

允许：

- selection changes；
- search/filter/sort changes；
- ephemeral favorite toggle；
- modal drafts；
- modal open/close；
- recording the last emitted external intent for diagnostics/tests。

禁止：

- filesystem IO；
- 除非显式选择了现有 real handler，否则不得使用 native dialogs；
- ProjectIndex writes；
- EditorSettings writes；
- catalog writes；
- generating GUIDs for mock identities；
- 将 mock collection items 添加/移除并伪装成 external action 已成功；
- 为 unhandled actions 显示 success toasts。

### 8.4 数据模式选择

引入显式的 app-level data-mode enum 或等价配置，并严格具备以下语义：

- `ReferenceMock`：deterministic mock provider，本批次的 approved default；
- `RecentIndex`：existing real ProjectIndex/controller adapter path。

不得添加 `Auto`。不得因为 `RecentIndex` 失败而选择 `ReferenceMock`。选定的 mode 必须在代码/配置和测试中可见，即使不在终端用户 UI 中显示。

## 9. 视觉契约

### 9.1 参考画布

基准窗口为 1360×980 logical pixels，其中包含已批准的 64 px custom chrome profile。因此 Project Manager content area 为 1360×916。

PM1 的锁定基准内容几何：

| Region/metric | Value |
|---|---:|
| navigation height | 52 px |
| toolbar height, Wide | 76 px |
| status height | 52 px |
| outer horizontal margin | 24 px |
| main panel gap | 12 px |
| detail width, baseline | 328 px |
| project list width, baseline | 972 px |
| body height, baseline | 716 px |
| project row height, Wide | 136 px |
| project row gap | 8 px |
| status/body vertical gap | 20 px |
| minimum content width | 760 px |
| minimum content height | 560 px |

执行者必须保留已经测试过的响应式几何，而不是重新推导任意断点。

### 9.2 响应式类别

- Narrow：`760 <= width < 900`；320 px right-side detail drawer；无 permanent inspector。
- Compact：`900 <= width < 1160`；300 px detail column；two-row toolbar；缩减 row/thumbnail
   metrics；隐藏低优先级 metadata。
- Wide：`width >= 1160`；permanent inspector 和 one-row toolbar。
- 宽度低于 760 或高度低于 560 时返回显式 layout error。不得将已批准结构静默压缩到不受支持的 canvas 中。

Boundary tests 必须覆盖 759、760、899、900、1159 和 1160。

### 9.3 Navigation

- chrome 下方为全宽 graphite navigation band。
- Projects 和 Templates 占据已批准的左侧 tab 宽度。
- Active tab 使用微微凸起的填充和橙色底部 accent。
- Settings 保持右对齐，并使用已批准的 icon/text spacing。
- Stable IDs 独立于 `Projects`、`Templates` 和 `Settings` 的可见标签。
- Tab interaction 不得改变几何布局。

### 9.4 Project toolbar

- New Project、Import 和 Scan Folder 使用已批准的 icons、height、padding 和 gaps。
- Search 和 sort 在 Wide 中组成右对齐的 action group。
- Compact 使用已批准的 second-row placement。
- Narrow 保持全宽 search behavior，并且不得让 labels 与 controls 重叠。
- Search placeholder、icon、clipping、focus border 和 text baseline 必须匹配预览。
- Sort chevron 必须是真实的 icon role，而不是 Unicode glyph。

### 9.5 Project rows

- 保留方形 neutral thumbnail geometry。
- 保留 favorite rail、content rail、metadata baseline、tag rail、status rail 和 selected outline。
- Selected state 是橙色边框，而不是填充橙色的 card。
- Inactive favorite 仍保持可见，但应降低视觉强调。
- 较长的 name/path/meta 必须在已分配的 rails 内裁剪，不能将 tags/status 移到 row 外。
- Missing-path state 必须同时显示 reference 中的 error treatment 和 badge。
- Row background、border、hover、selected 和 disabled states 必须具有显式 semantic roles。
- Favorite click 不得意外触发 row open 或 selection。
- 如果 child control 已处理 click，double-click 不得重复发出。

### 9.6 Project detail panel

- 保留 title/path/divider layout。
- 保留一个橙色 primary action，后接 neutral full-width action stack。
- 所有 actions 保留 icon 和 text columns。
- 保留分隔开的 red destructive section。
- 保留 two-column metadata layout。
- Unsupported actions 仍可以发出 mock intents，但 app 不得声称 external success。

### 9.7 Templates page

- 保留 All/Built-in/Custom filters 和右对齐的 search behavior。
- 保留 neutral 16:9 preview surfaces。
- 保留 card selection、source label、description、tags 和 detail panel composition。
- Built-in template details 不暴露 delete。
- Custom template details 暴露 delete 和 confirmation。
- 本批次的 Template data 仍为 mock。

### 9.8 Status bar

- 保留全宽 bottom anchoring 和 one-pixel separation。
- 保留 left/right grouping、text baselines、icon sizing 和 separators。
- Mock status content 可以复现 PM1 reference。
- right-side update affordance 在 `ReferenceMock` mode 中是 mock intent。不得声称已执行 network update check。

### 9.9 Modals

所有 modals：

- 是 same-window modal surfaces；
- 阻止 background interaction；
- 保留固定的 header/content/footer construction；
- 支持 header close、Cancel 和 Escape；
- 使用 app-owned drafts；
- content 滚动时保持 footer actions 可见；
- 至少保持在 supported canvas 内侧 16 px；
- 在 PM1 使用 text-only footer actions 的地方继续使用；
- 绝不在 widget object 中缓存 ImGui popup state。

Locked preferred sizes:

| Modal | Preferred size |
|---|---:|
| Settings | 640×600 |
| New Project | 720×540 |
| Save as Template | 720×560 |
| confirmation | 480×230 |

Settings may continue to show the approved mock fields in `ReferenceMock` mode. They are fixture
values and do not change `EditorSettings` in this batch.

### 9.10 DPI

- 所有 authored values 都是通过当前 runtime DPI scale 解析的 logical units。
- 不得对已经缩放过的 theme metrics 重复乘以缩放因子。
- 在 150% 下，font bindings、icon sizes、strokes、rounding、padding 和 geometry 必须一起重建。
- 现有 render-path DPI rebuild 后，任何 DGUI/widget object 都不得保留旧的 font、icon、texture、context 或 DrawList pointer。
- User-configurable UI scale 不在范围内；OS/display DPI rebuild 仍在范围内。

## 10. 目标文件结构

以下是要求的目标结构。secondary model 不得将这些职责重新合并回一个文件。

### 10.1 DGUI

修改：

- `engine/ui/dgui/dgui_context.h/.cpp`
- `engine/ui/dgui/dgui_style.h/.cpp`
- `engine/ui/dgui/dgui_layout.h/.cpp`
- `engine/ui/dgui/dgui_draw.h/.cpp`
- `engine/ui/dgui/dgui_widgets.h/.cpp`
- `engine/ui/dgui/CMakeLists.txt`

当当前文件无法清晰表达该 contract 时创建：

- `engine/ui/dgui/dgui_scopes.h/.cpp`
- `engine/ui/dgui/dgui_forms.h/.cpp`

不得在 DGUI 内创建以 Project Manager 命名的文件。

### 10.2 Editor widgets

创建：

- `engine/ui/editor_widgets/project_manager_widget_types.h`
- `engine/ui/editor_widgets/project_manager_visual_metrics.h/.cpp`
- `engine/ui/editor_widgets/project_manager_navigation.h/.cpp`
- `engine/ui/editor_widgets/project_manager_toolbar.h/.cpp`
- `engine/ui/editor_widgets/project_manager_project_row.h/.cpp`
- `engine/ui/editor_widgets/project_manager_template_card.h/.cpp`
- `engine/ui/editor_widgets/project_manager_detail_panel.h/.cpp`
- `engine/ui/editor_widgets/project_manager_status_bar.h/.cpp`
- `engine/ui/editor_widgets/project_manager_dialog_widgets.h/.cpp`

修改：

- `engine/ui/editor_widgets/editor_widgets.h`
- `engine/ui/editor_widgets/CMakeLists.txt`

如果 consumer migration 后仍未使用，则删除：

- `engine/ui/editor_widgets/duct_project_widgets.h/.cpp`
- `engine/ui/editor_widgets/duct_project_card.h/.cpp`

不得仅为让目录看起来更整洁而删除无关的 button、feedback、shell、viewport、toolbar、tab-bar 或 gizmo widgets。

### 10.3 Editor surface

创建或替换：

- `engine/ui/editor_surfaces/project_manager_surface_layout.h/.cpp`
- `engine/ui/editor_surfaces/project_manager_surface_model.h/.cpp`
- `engine/ui/editor_surfaces/project_manager_surface_actions_internal.h/.cpp`
- `engine/ui/editor_surfaces/project_manager_surface.h/.cpp`

Modify:

- `engine/ui/editor_surfaces/CMakeLists.txt`

迁移后删除：

- `engine/ui/editor_surfaces/project_manager_responsive.h/.cpp`，如果已完全被新的 layout contract
   替代且不再存在 consumers。

最终的 surface CMake target 不得查找或链接 `imgui::imgui`。

### 10.4 Editor app

创建：

- `editor-app/app/manager/project_manager_mock_data.h/.cpp`
- `editor-app/app/manager/project_manager_ui_state.h/.cpp`

修改：

- `editor-app/app/manager/project_manager_render_path.h/.cpp`
- `editor-app/app/manager/project_manager_surface_adapter.h/.cpp`
- `editor-app/app/manager/project_manager_controller.h/.cpp`，仅在新的 intent adapter 必须保留现有 action
   的位置修改；不得添加新的 product operations
- `editor-app/app/bootstrap/editor_bootstrap.h/.cpp`
- `editor-app/app/bootstrap/editor_app.*` or CLI parsing owner that currently defines
  `--pm-visual-preview`
- `editor-app/app/CMakeLists.txt`

正式切换后删除：

- `editor-app/app/manager/project_manager_visual_preview.h/.cpp`
- `editor-app/app/manager/project_manager_visual_preview_layout.h/.cpp`

### 10.5 测试/checkers/docs

修改或创建：

- `tests/unit/dgui/test_dgui_widgets.cpp`
- 在 `tests/unit/dgui/CMakeLists.txt` 中注册的新的 focused DGUI scope/form tests
- `tests/unit/editor_widgets/test_certified_product_widgets.cpp` 或在 `tests/unit/editor_widgets/CMakeLists.txt` 中注册的新的 focused Project Manager
   widget test files
- `tests/unit/editor_surfaces/test_project_manager_surface.cpp`
- `tests/unit/editor_app/test_project_manager_surface_adapter.cpp`
- `tests/unit/editor_app/test_project_manager.cpp`
- 迁移后删除
  `tests/unit/editor_app/test_project_manager_visual_preview_layout.cpp`
- `tools/check_ui_architecture_boundaries.py`
- `tools/tests/test_check_ui_architecture_boundaries.py`
- `docs/architecture/04-editor/dgui.md`
- `docs/architecture/04-editor/editor-widgets.md`
- 添加/更新拥有 `duct_editor_surfaces` 的 architecture document；如果不存在 standalone document，
   则更新最近的 authoritative editor UI architecture document 和 module registry
- `docs/architecture/05-infrastructure/editor-app.md`
- `docs/architecture/CODEBASE_REALITY.md`

参考产物：

- `docs/reference/project-manager/README.md`
- `docs/reference/project-manager/` 下的 approved screenshots
- 记录 canvas、DPI、state、backend 和 source commit 的小型 manifest/table

不得将 screenshots 放在 `docs/plans/` 下。

## 11. 实现批次

## Batch 0 — 固化基准并建立提取台账

### 目的

在移动任何源码前，使已批准的输出成为持久基准。

### 步骤

1. 仅当当前 preset 需要时，以 `DUCT_BUILD_LABS=ON` 构建编写基准；通过实际可执行文件路径启动
   `duct_editor --pm-visual-preview`。
2. 在修改预览代码前，捕获下列参考状态：
   - Projects 已选中、已填充，第一行已选中；
   - Templates 已选中，内置模板已选中；
   - Templates 自定义筛选，自定义模板已选中；
   - Settings 已打开；
   - New Project 已打开；
   - Save as Template 已打开；
   - Remove 确认框已打开；
   - Delete Template 确认框已打开；
   - project search 空结果；
   - template search 空结果；
   - Narrow 详情抽屉已打开。
3. 捕获 1360×980/100% 和 150% 下的 Wide 基准；捕获具有代表性的 Compact 1000×980 和
   Narrow 760×980。
4. 将截图存储在 `docs/reference/project-manager/` 中，并使用稳定名称，例如
   `projects-wide-1360x980-dpi100.png`.
5. 编写 `docs/reference/project-manager/README.md`，内容包括：
   - source commit;
   - capture command;
   - backend;
   - logical window size;
   - display scale;
   - state setup;
   - known dynamic text;
   - allowed differences.
6. 盘点每一个预览 helper 和常量。对每一项记录其目标 DGUI/widget/surface/app owner。Section 3.2
   中的表格是最低要求；使用实际 helper 名称扩展该表格。
7. 对每个考虑删除的现有 DGUI/widget API 运行 `rg`，并记录所有非测试 consumer。
8. 在移动实现前，为所有锁定值添加或保留纯几何测试。

### 禁止的捷径

- 不得只捕获默认页面。
- 不得使用旧 production surface 作为参考。
- 在记录其参考状态和目标位置前，不得开始删除预览函数。
- 不得将聊天客户端中的临时截图路径视为持久 oracle。

### 门禁

- 正确的文档位置存在 reference matrix。
- 每个主要预览函数都有命名的目标位置。
- 当前预览布局测试通过。
- `git diff --check` 通过。

### 建议的 commit

`test(editor): freeze project manager visual contract`

## Batch 1 — 锁定新层边界和纯布局契约

### 目的

在移动绘制代码前，先移动几何和依赖规则。

### 步骤

1. 在 `duct_editor_surfaces` 中创建 `project_manager_surface_layout.h/.cpp`。
2. 从 `project_manager_visual_preview_layout.*` 移动纯几何逻辑，不改变数值输出。
3. 将 `ProjectManagerVisualRect` 替换为 `dgui::DguiRect` 或其他现有的 Duct-owned geometry
   type；没有不变量时不得暴露重复的矩形类型。
4. 使 page、template-toolbar、modal、detail-action、16:9 preview、icon/text column 和 vertical
   alignment resolver 均可独立测试。
5. 将布局测试从 `editor_app` 移至 `editor_surfaces`，并保留所有现有断言。
6. 在 759/760/899/900/1159/1160 处添加边界测试，以及无效 finite/negative 输入测试。
7. Update `tools/check_ui_architecture_boundaries.py` to reject in
   `engine/ui/editor_surfaces/**`:
   - `#include <imgui.h>` and any ImGui include;
   - `ImGui::`;
   - `ImDrawList`;
   - `ImVec`;
   - `BeginChild`, `SameLine`, `BeginPopup`, or `BeginPopupModal` textual use;
   - packed RGB/`IM_COL32` usage.
8. 添加 checker 自测试，证明每个禁止模式都会失败，而纯 widget-composition surface 会通过。
9. 如果旧 surface 在中间 commit 中仍需要 ImGui link，暂时不要移除 surface 的 ImGui link。将移除
   标记为 Batch 6 cutover gate；checker 只能为这一个旧文件使用范围严格、文档明确的临时例外。新代码不得使用该例外。

### 测试

- all migrated layout tests;
- invalid canvas and finite-input tests;
- checker unit tests;
- include-boundary checker.

### 门禁

- 新 layout resolver 产生逐字节等价的数值期望。
- 没有 preview-specific fake strings/data 被移动到 surface target。
- Checker 阻止新的 surface ImGui 代码。

### 建议的 commit

`test(ui): lock project manager surface geometry boundaries`

## Batch 2 — 根据预览算法重建 DGUI 控件

### 目的

在不改变可见输出的前提下，将预览的底层视觉行为提取为正式、可复用的 DGUI contracts。

### 必需的控件契约

1. Button/icon-button:
   - stable ID 独立于 label；
   - primary/secondary/danger/ghost variants;
   - optional leading icon;
   - centered group 或 fixed icon/text columns；
   - selected/disabled states;
   - explicit width/height;
   - clicked/hovered/pressed result.
2. Search/text input:
   - stable ID;
   - writable buffer and capacity;
   - placeholder;
   - leading icon;
   - changed and committed results;
   - focus/active border;
   - clipping.
3. Select/combo:
   - stable ID;
   - selected index or stable option ID;
   - borrowed option span;
   - chevron icon;
   - changed result;
   - popup lifetime 正确平衡。
4. Toggle/checkbox:
   - stable ID;
   - caller-owned value;
   - changed result;
   - required/disabled presentation.
5. Region/scroll/clip scope:
   - Duct-owned rect/size;
   - balanced begin/end even when a child returns `Err`;
   - explicit scroll ownership;
   - no public ImGui types.
6. Modal/form scope:
   - same-window modal;
   - explicit open state/result;
   - balanced lifetime;
   - fixed header/footer and scrollable content support;
   - Escape/close behavior 作为 result 暴露，而不是在内部持久化。

### Steps

1. 将当前 DGUI 输出和 API 与预览 helper 行为进行比较。不得假定名称相似的现有控件就足够。
2. Move semantic colors into `DguiSurfaceRole`, `DguiStrokeRole`, and `DguiTextRole` only when a
   存在真实区别时才这样做。不得添加 `ProjectManagerOrange` 或屏幕专用的 role 名称。
3. 将 spacing、control heights、rounding、borders、icon sizes 和 typography-derived metrics 移入
   `DguiMetrics` 或 component metrics。从已迁移的底层 helper 中移除本地 magic values。
4. 当对齐逻辑不简单时，将几何计算实现为纯 helper。
5. 将 DrawList/ImGui item code 保持为 `.cpp` 私有实现。
6. 如果替换了 public DGUI contract，则迁移 DGUI Lab 和现有 editor-widget consumers。不得留下
   compatibility aliases，也不得保留两个含义相同的 button 实现。
7. 为 validation、result state、disabled behavior、buffer changes/commit、option changes、
   clipping、scope balance 和 missing runtime services 添加测试。
8. 为每个重建的控件在 DGUI Lab 中添加 gallery row，使人工检查不需要运行完整的 Project Manager。

### 需要避免的知识点陷阱

- `InputText` visible label must not become the stable ID.
- select 打开的 popup 在 errors 时必须保持 lifetime 平衡。
- disabled controls 不得发出 click/change。
- icon lookup failure 必须返回 `Err`；不得使用 font glyph fallback。
- text metrics 必须使用请求的 font role，不得隐式使用当前 ImGui font。
- border/stroke widths 必须在 DPI scales 下进行 pixel-snap。
- 不得缓存 `DguiContext`；它按 frame 借用。

### Tests

- `duct_test_dgui` targeted tests;
- DGUI Lab build;
- icon atlas check;
- architecture/include checkers.

### 视觉门禁

在 oracle control crops 旁捕获 DGUI 控件。Primary、secondary、danger、search、select、toggle
和 modal frame 必须匹配后，才能基于它们构建 Project Manager widgets。

### Suggested commit

`feat(ui): rebuild project manager grade dgui controls`

## Batch 3 — 构建经过认证的 Project Manager widgets

### 目的

将预览中的语义视觉组件提取为无状态的正式 widgets。

### Steps

1. Add `project_manager_visual_metrics.*` as the single owner of Project Manager component metrics
   that are more specific than DGUI metrics.
2. Metrics must be resolved from DGUI/theme scale plus authored logical constants. They must not read
   app data or responsive page state except an explicit compactness/layout descriptor.
3. Implement navigation and both toolbars first. Compare against reference crops before continuing.
4. Implement the project-row widget by porting the preview geometry:
   - favorite rail;
   - thumbnail rect;
   - name/path/meta rails;
   - tag/status right rails;
   - selected outline;
   - missing/error indicator;
   - clipping.
5. Return independent row interaction results for body click, double click, and favorite click.
6. Implement the template-card widget with exact 16:9 preview geometry and source/tag rails.
7. Implement project/template detail-panel widgets with exact action alignment and metadata columns.
8. Implement status-bar widget.
9. Implement dialog widgets using DGUI form/modal scopes; keep draft ownership outside widgets.
10. Add deterministic widget tests with a live ImGui test context:
    - idle/hover/pressed/selected/disabled;
    - favorite child hit does not trigger row body;
    - double-click ordering;
    - long-text clipping;
    - empty tag/status spans;
    - invalid stable ID;
    - missing icon/font/runtime;
    - custom versus built-in template action visibility;
    - modal action result and disabled confirm.
11. Add a component matrix in DGUI Lab or an existing appropriate QA window using only engine-owned
    widget fixtures. Labs remain leaf consumers and production code must not depend on them.
12. Once all consumers move, delete `DuctProjectRow`/`DuctProjectCard`. Do not wrap new widgets behind
    the old APIs.

### Widget API 不变量

- Pure desc input, result output.
- No mutable global/static interaction state.
- No ProjectIndex, controller, filesystem path operations, or native dialog calls.
- No fake arrays.
- No public DGUI implementation details beyond approved Duct-owned types.
- Private DrawList is allowed.
- One widget does not begin the whole Project Manager page.

### Visual gate

Produce side-by-side crops for:

- active/inactive navigation;
- project toolbar;
- selected project row;
- normal project row;
- missing project row;
- template card;
- project detail;
- template detail;
- status bar;
- every modal.

Do not advance on “similar.” Correct geometry/token/widget behavior until the crops match.

### Suggested commit

`feat(ui): add certified project manager visual widgets`

## Batch 4 — 基于 Mock View Models 构建正式 Surface

### 目的

通过 formal surface 创建精确的已批准完整页面，仅将 mock provider 用作数据源。

### Steps

1. Expand `project_manager_surface_model.*` according to Section 7.
2. Update the internal action seam to validate the richer model and map widget results to intents.
3. Implement `DrawProjectManagerSurface` using only:
   - pure layout resolver;
   - Project Manager widgets;
   - Duct-owned types;
   - view-model validation;
   - ordered intent aggregation.
4. Do not include Dear ImGui. Do not reproduce page drawing in the surface.
5. Implement the mock provider and app-owned UI state.
6. Move the exact PM1 fake project/template arrays into the app mock provider.
7. Move all mutable preview state from `ProjectManagerVisualPreviewState` into
   `ProjectManagerUiState`, replacing selected indices with stable IDs where practical.
8. Build `ProjectManagerSurfaceViewModel` from mock provider + UI state through adapter storage.
9. Process local UI intents after drawing and update only app UI state.
10. Record unsupported external intents without fake success.
11. Add tests for:
   - mock model determinism；
   - unique mock stable IDs；
   - tab/selection/search/sort/filter state；
    - modal state initialization/reset;
    - empty search results;
    - action ordering;
    - invalid model rejection;
    - Wide/Compact/Narrow composition;
   - no surface ImGui dependency。

### 全页面视觉门禁

使用 `ReferenceMock` data 运行 formal surface，并与 Batch 0 的每一张 oracle image 比较。

在此检查点，旧 preview renderer 仍仅作为比较源存在。在任何 cutover 或删除前，formal
surface 必须与其匹配。

### Suggested commit

`feat(editor): rebuild project manager surface with reference mock data`

## Batch 5 — 完成 Modal 与交互一致性

### 目的

弥补静态截图可能隐藏的交互缺口。

### Steps

1. 验证 Projects/Templates tab 切换会保留独立的 selection/search state。
2. 验证筛选 templates 时只通过 app state logic 选择 deterministic visible item。
3. 验证空结果会渲染已批准的 empty state，且不会保留无效的 selected detail。
4. 验证 narrow detail drawer mask、close action 和 background blocking。
5. 验证 modal background blocking、Escape、header close、Cancel、Enter submission、disabled confirm、
   scroll region，以及 fixed footer。
6. 验证每次打开 Save as Template 都会创建 fresh draft。
7. 验证 visible collections 被筛选或排序后，confirmation target 仍保持稳定。
8. 验证 search buffers 以 NUL 结尾且 capacities 得到遵守。
9. 验证不会因 child item 和 parent row 同时观察到相同 input 而重复发出 action。
10. 验证 100% 和 150% DPI 下的 hover/selected/disabled colors。

### 自动化门禁

- focused DGUI/widget/surface/app tests;
- architecture checkers;
- no ASan-equivalent requirement is added here, but debug assertions and Result errors must remain
  clean during manual interaction.

### 手工门禁

在旧预览和 formal mock surface 中与每个控件交互。将任何行为差异记录到 reference README 中，
除非明确批准，否则修复这些差异。

### Suggested commit

`fix(editor): close project manager interaction parity gaps`

## Batch 6 — 正式入口切换并保留现有真实 adapter

### 目的

使新 surface 成为唯一的 Project Manager renderer，同时不强制实现新的业务功能。

### Steps

1. 在 app/bootstrap contract 中添加显式的 Project Manager data-mode selection。
2. 将 `ReferenceMock` 设为本批次批准的默认值。
3. 保留使用现有 controller/index adapter 的显式 `RecentIndex` mode。如果适配
   如果 richer model 需要 index 没有的字段，则将这些字段保留为 optional/empty；不得臆造值。
4. 在语义保持不变时映射已有的 real controller actions：
   - open/import/scan/create;
   - favorite;
   - refresh;
   - remove;
   - reveal folder.
5. 没有 real controller 支持的新 preview-only actions 在 mock mode 中仍保持为 intents。不得添加
   本批次不得添加 persistence implementations。
6. 用一次 formal surface 调用替换 `visualPreview` render branch。
7. 移除 preview-only font resolution。Formal widgets 使用现有 runtime font roles。
8. 如果 formal Project Manager 现在始终拥有已批准的
   64 px chrome profile。验证这不会改变 workspace chrome。
9. 确认普通 no-project
   entry 到达 formal mock scene。不得留下选择旧代码的 alias。
10. 从 `duct_editor_surfaces` CMake 中移除 `imgui::imgui`，并移除临时 checker exception。
11. Build both `ReferenceMock` and `RecentIndex` paths in tests. A real-index failure must remain an
   error/banner，并且绝不得显示 mock rows。

### Gate

- 普通 no-project launch 到达已批准的 formal scene。
- 不再存在 duplicate renderer branch。
- Real data mode 是显式的，且不会 fallback。
- 现有 real controller unit tests 仍然通过。
- Surface target 没有 ImGui link/include。

### Suggested commit

`feat(editor): promote project manager reference surface to formal entry`

## Batch 7 — 删除预览和被替换的 UI 代码

### 目的

只有在 cutover 得到证明后，才删除过时的实现。

### Steps

1. 删除 `project_manager_visual_preview.h/.cpp`。
2. 所有测试移动后，删除 `project_manager_visual_preview_layout.h/.cpp`。
3. 从 CMake 中移除 preview sources。
4. Delete `ProjectManagerVisualPreviewState`, preview fonts, fake arrays, preview modal helpers, and
   从 app code 中移除 preview constants。
5. Delete obsolete preview layout test target.
6. 仅当 `rg` 证明没有剩余 real
   consumers。先将测试迁移到新的 component contracts。
7. 仅在完成 generated-atlas consumer audit 后，移除 duplicate helpers 和 unused icon roles。
8. 在 production code 中搜索 `fake`、`preview`、`pm_visual`、old modal IDs 和 old helper names。
   剩余引用必须属于 docs/reference provenance 或有意保留的 mock-provider names。
9. 搜索 surface 和 public UI headers 中的 direct ImGui use。
10. 运行 `git diff --check` 并检查 deleted-versus-replaced behavior。

### Forbidden cleanup

- 不得删除 PM1 reference documentation 或 oracle screenshots。
- Do not delete the existing ProjectManagerController or index path because mock is the temporary
  default.
- 不得删除无关的 DGUI Lab/gallery coverage。
- 未迁移所有 consumers 和 tests 前，不得重命名 broad UI APIs。

### Suggested commit

`refactor(editor): remove duplicate project manager preview renderer`

## Batch 8 — 文档、checker 与验证闭环

### 目的

使仓库文档和机器保护规则描述最终的架构事实。

### Steps

1. 更新 DGUI architecture docs，加入新 controls/scopes 和 private DrawList rules。
2. 更新 editor-widget docs，加入 formal Project Manager components 以及 stateless desc/result
   ownership.
3. 更新 editor-app docs，加入显式的 mock/real provider selection 和 app UI-state ownership。
4. 更新 surface ownership docs 和 CMake dependency reality。
5. 更新 `CODEBASE_REALITY.md`，说明：
   - preview visuals 已被提升；
   - 本批次 formal UI 默认由 mock 支持；
   - real template/settings/rename/duplicate integrations 尚未实现；
   - 不存在 second renderer。
6. 更新 architecture checker tests 和 include checker（如果新路径需要 enforcement）。
7. Regenerate ArchMap outputs only if architecture front matter or target/dependency declarations
   changed.
8. 完成 Sections 13–14 中完整的 automated 和 manual verification matrices。
9. 只有在实现和所有 manual approvals 完成后，才按照
   `docs/README.md` lifecycle rules.

### Suggested commit

`docs(editor): document formal project manager ui architecture`

## 12. 详细测试矩阵

### 12.1 DGUI

- stable ID 独立于 visible label；
- 具有 unique IDs 的 duplicate visible labels 不会冲突；
- invalid/empty stable ID 返回 `InvalidData`；
- primary/secondary/danger/ghost states；
- idle/hover/pressed/selected/disabled state resolution；
- disabled item 不发出 action；
- icon lookup success/failure;
- missing font/theme/runtime error；
- search changed 与 committed 的区别；
- input buffer capacity and NUL termination;
- select opens, changes once, and balances popup lifetime;
- toggle/checkbox changed 和 disabled behavior；
- clip region prevents text/item spill;
- scroll region 拥有 scroll，且不会出现外层意外 scrollbar；
- modal/region RAII closes on early `Err`;
- finite/negative geometry validation;
- 100% 和 150% scale 下的 pixel snapping。

### 12.2 Project Manager widgets

- navigation active/inactive/pressed;
- toolbar control ordering 和 disabled results；
- row single click;
- row double click;
- favorite child click isolation;
- selected outline;
- missing/corrupt status；
- long name/path/meta clipping;
- no tags/status；
- many tags 被裁剪但不移动 status rail；
- template built-in/custom action difference；
- detail action ordering and tones;
- status left/right groups；
- 每个 modal 的 open result 和 action result；
- confirmation danger action；
- invalid desc/model inputs 返回 errors。

### 12.3 Surface

- 759 rejected, 760 Narrow;
- 899 Narrow, 900 Compact;
- 1159 Compact, 1160 Wide;
- minimum height 560 and below-minimum rejection;
- status anchored 在更高的窗口上；
- Compact two-row toolbar；
- Narrow drawer；
- Projects/Templates composition;
- empty search state；
- selected model validation;
- duplicate stable ID rejection；
- invalid modal buffers rejected；
- deterministic intent order；
- surface source 不包含 forbidden ImGui/DrawList/RGB constructs。

### 12.4 App/mock adapter

- mock provider 在不同 builds 间 deterministic；
- mock stable IDs non-persistent 且 unique；
- mock 被显式选中；
- real-mode load failure 不会 fallback 到 mock；
- tab/selection/search/sort/filter persistence；
- fresh modal drafts；
- unsupported external intent 不产生 success claim；
- existing real controller action mappings 保持正确；
- mock 和 real adapters 都满足相同的 surface model contract；
- preview CLI removal/bootstrap behavior.

### 12.5 DPI/lifetime

- display-scale change 触发现有的 safe UI teardown/reinitialize path；
- app UI state survives rebuild;
- old borrowed draw context 不会被复用；
- old font/icon/context pointers 不会被保留；
- rebuild 后的 first frame 一致地解析 new metrics。

## 13. 自动化验证命令

在相关 batch 后运行；完成前运行完整列表。

```powershell
python tools\ui_icon_atlas\build_editor_icon_atlas.py --check
python tools\check_ui_architecture_boundaries.py
python tools\check_include_boundaries.py
python -m pytest tools\tests tools\build_test\tests -q
python -m archmap.cli check
python -m archmap.cli generate
python -m archmap.cli check --generated
python -m pytest tools\archmap\tests -q
git diff --check

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja -DDUCT_BUILD_LABS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --test-dir build/debug-msvc-ninja --output-on-failure -LE benchmark
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

如果 MSVC Ninja preset 确实失败或停滞，遵循仓库的 fallback 顺序。不得从 NMake 开始。

针对性迭代命令应包含实际注册的 targets：

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_dgui duct_test_editor_widgets duct_test_editor_surfaces duct_test_project_manager duct_test_project_manager_surface_adapter
ctest --test-dir build\debug-msvc-ninja -R "duct_test_dgui|duct_test_editor_widgets|duct_test_editor_surfaces|duct_test_project_manager|duct_test_project_manager_surface_adapter" --output-on-failure
```

执行者必须在任何 CMake 重组后核验 target 名称，不得盲目复制过时名称。

## 14. 手工视觉与交互矩阵

在编辑器支持 backend selection 的情况下，Vulkan 和 D3D12 都要运行。

### 14.1 必需的捕获

| 状态 | Wide 100% | Wide 150% | Compact 100% | Narrow 100% |
|---|---:|---:|---:|---:|
| Projects populated/selected | 必需 | 必需 | 必需 | 必需 |
| Projects missing/corrupt | 必需 | 必需 | 必需 | 必需 |
| Project search empty | 必需 | — | 必需 | 必需 |
| Templates built-in | 必需 | 必需 | 必需 | 必需 |
| Templates custom | 必需 | — | 必需 | 必需 |
| Template search empty | 必需 | — | 必需 | 必需 |
| Settings modal | 必需 | 必需 | 必需 | 必需 |
| New Project modal | 必需 | 必需 | 必需 | 必需 |
| Save as Template modal | 必需 | 必需 | 必需 | 必需 |
| confirmation modal | 必需 | 必需 | 必需 | 必需 |
| Narrow drawer | 不适用 | 不适用 | 不适用 | 必需 |

### 14.2 交互检查清单

- hover 每个控件；
- 在每个 button 内部/外部按下并释放；
- 使用键盘聚焦 search/input/select；
- Enter and Escape behavior;
- 反复切换 tabs；
- sort/filter/search with active selection;
- 仅滚动 project list；
- 滚动 modal content，同时 footer 保持固定；
- favorite click isolation;
- double-click open intent;
- open/close drawer;
- 连续调整大小并经过各 breakpoints；
- maximize/restore/minimize;
- 在显示器之间移动并触发 DPI rebuild；
- 验证没有残留 popup、overlay、卡住的 dim layer 或意外 scrollbar。

### 14.3 验收规则

除明确记录的动态文本和 backend rasterization noise 外，formal scene 必须在以下方面匹配已批准的参考：

- geometry;
- region hierarchy;
- spacing;
- font baselines;
- border/rounding;
- accent placement;
- control density;
- row/card composition;
- modal composition;
- responsive transitions.

用户是最终视觉批准者。自动化测试不能豁免此门禁。

## 15. 知识点与捷径审计

每个 commit 前，执行者必须根据代码而不是假设回答以下问题：

1. 是否有 fake data 存储在 editor-app 以下？
2. 是否有 surface 直接通过 ImGui 或 DrawList 绘制？
3. widget 是否获取了 business state 或 IO？
4. stable ID 是否与 visible text 或 list index 耦合？
5. mock ID 是否变成了 persistence identity？
6. 是否有 real-data failure fallback 到 mock？
7. unsupported action 是否显示 success 或修改 collection？
8. compatibility wrapper 是否保留了过时的 Project Manager API？
9. 是否有 magic RGB/spacing value 脱离 semantic metrics？
10. 是否有 context/font/icon/texture/draw pointer 跨 frames 或 DPI rebuild 被缓存？
11. 执行者是否因为 generic controls 比匹配 oracle 更容易而替换了控件？
12. 执行者是否实现了本批次未要求的新 business semantics？
13. mock mode 是否意外变得无文档说明，或在代码中无法与 real mode 区分？
14. error、empty、loading、disabled 和 modal states 是否仍都可表示？
15. docs/checkers 是否描述了实际的 final dependencies？

对问题 1–12 中任何一项回答“是”，都是阻塞性缺陷，除非本规范明确允许。

## 16. 停止条件

出现以下情况时，停止实现并报告，不得猜测：

- 视觉一致性似乎要求在公共头文件或 surface 中使用 ImGui/DrawList 类型；
- 预览算法无法在不改变可见输出的情况下拆分，且没有明确的所有者边界；
- 提议的 DGUI 重写会破坏无关的产品消费者，并且迁移范围尚未明确；
- 无法从基线复现 oracle screenshots；
- reference geometry 与当前 PM1 tests 发生冲突；
- 某个控件需要一个不存在的 theme/icon/font role，且正确的 semantic role 存在歧义；
- 在当前 bootstrap contract 中无法显式选择 mock 或 real data-mode；
- 保留现有 real action 将要求臆造 Rename、Duplicate、Template Catalog、Settings schema、update、
   localization 或其他不在范围内的语义；
- DPI rebuild 留下过期的 font/icon/context pointers；
- Windows-specific fixes 要求在没有证据的情况下改变 Linux/SDL 共享行为；
- 某个 failure 正通过 mock fallback、silent clamp、empty success 或 default glyph 被隐藏；
- formal surface 在阻塞性 checkpoint 上与 oracle 存在可见差异；
- 清理工作将删除唯一剩余的 real controller/index path。

## 17. Commit 切片

使用独立且可审查的 commits。不得将所有工作 squash 成一个 migration commit。

1. `test(editor): freeze project manager visual contract`
2. `test(ui): lock project manager surface geometry boundaries`
3. `feat(ui): rebuild project manager grade dgui controls`
4. `feat(ui): add certified project manager visual widgets`
5. `feat(editor): rebuild project manager surface with reference mock data`
6. `fix(editor): close project manager interaction parity gaps`
7. `feat(editor): promote project manager reference surface to formal entry`
8. `refactor(editor): remove duplicate project manager preview renderer`
9. `docs(editor): document formal project manager ui architecture`

每个 commit 都必须构建其受影响的 targets，并且不得留下已知损坏的 public contract。如果无法避免
中间 CMake exception，则必须将其保持在狭窄范围内、记录清楚，并在 cutover commit 中移除。

## 18. 完成定义（Definition of Done）

只有在以下条件全部满足时，本批次才算完成：

- 普通 Project Manager 入口显示已批准的预览构成。
- `ReferenceMock` 是本批次显式的默认数据模式。
- 同一个正式 surface 可以在不使用 mock fallback 的情况下消费现有 real-index adapter。
- 只有一个 Project Manager renderer。
- 预览 fake arrays 只存在于 app mock provider 中。
- DGUI 和正式 Project Manager widgets 拥有全部细节绘制。
- Surface 只负责纯布局/组合/模型验证/intent 聚合。
- Surface 没有直接的 ImGui 依赖。
- 公共 DGUI/widget/surface 头文件不暴露 ImGui 类型。
- DrawList 代码是私有的、使用 token、经过裁剪、支持 DPI 且无状态。
- 旧的预览 renderer/layout/state/font 代码已删除。
- 被替换的 Project Manager row/card API 在无使用者时已删除；不保留兼容包装器。
- 不支持的业务操作不会声称成功。
- 本批次没有臆造 Template Catalog、settings schema、rename/duplicate 持久化、update 或 localization 功能。
- DGUI/widget/surface/app 测试和架构保护检查通过。
- Windows 构建/测试和 Linux 编译器验证通过。
- 在可用的情况下，Vulkan 和 D3D12 手工矩阵通过。
- 用户批准最终视觉对比。

只有满足这些条件后，后续批次才可以在不重新设计 UI 的情况下，用真实的 ProjectIndex、Template Catalog、Settings 和生命周期操作实现替换 mock adapters。
