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
4. 只按 Section 11 的 Execution Unit 顺序执行。前一个 Unit 的 automated gate、commit 与要求的
   visual checkpoint 未通过前，不得开始后一个 Unit。
5. 不得以现有 production Project Manager 作为视觉起点。已批准的 fake preview 才是 visual
   oracle。当现有 DGUI 和 editor-widget APIs 会妨碍精确重建时，它们不具有 compatibility
   priority。
6. 不得将 2,600 行的 preview implementation 复制到另一个巨型文件中。应将其 geometry、
   drawing algorithms、interaction contracts 和 state transitions 提取到本文定义的 formal
   layers 中。
7. 本 batch 不得实现 Template Catalog persistence、project rename/duplicate、Save as Template IO、
   editor settings persistence changes、update services、localization 或其他 product subsystems。
   这些属于后续的 product-integration batches。
8. 本 UI migration 明确允许并要求使用 mock projects、templates、settings values 和 modal
   drafts。它们必须来自 app-owned mock provider，且绝不得嵌入 DGUI、editor widgets 或 editor
   surfaces。
9. 本 batch 的正式 Project Manager 入口只消费 `ReferenceMock`。不得在本 batch 内适配新的
   `RecentIndex` view model、Template Catalog 或 Settings provider。现有
   `ProjectManagerController`、`EditorProjectIndex` 和相关测试必须保留且继续编译，但它们不属于本次
   UI cutover 的运行路径。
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
4. 保留现有 real controller/index 源码与测试，不在本 batch 中删除、扩建或接到新 UI。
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
- 将来的真实 ProjectIndex、Template Catalog 或 Settings adapter 可以替换 mock source，而无需改变
  DGUI、Project Manager widgets、surface geometry、view-model contract 或 modal composition；
  证明该替换能力依靠 provider-neutral contract 和 mock adapter tests，不依靠本 batch 提前接线真实业务。
- 在 1360×980 以及 Wide、Compact、Narrow、100% DPI 和 150% DPI 检查点上保留已批准的视觉结果。

## 2. 范围

### 2.1 范围内

- 重构前将当前预览冻结为持久的视觉和几何基准。
- 建立 Project Manager 参考矩阵和提取台账。
- 重建或扩展预览所需的 DGUI 原语：
   - 稳定 ID 项行为；
   - 文本输入和搜索框；
   - select/combo；
   - checkbox/toggle；
   - region/scroll/clip scope；
   - modal/form frame scope；
   - 文本测量和裁剪；
   - surface/border/accent 绘制；
   - 确定性几何辅助函数。
- 在 `duct_editor_widgets` private implementation 中提取 preview 精确的 button、text-button、badge、
  icon/text alignment 与 clipping kernel；不为了复用旧 generic button牺牲视觉一致性。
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
- 将 `editor-app/app/manager/project_manager_surface_adapter.h/.cpp` 重写为 provider-neutral mock
  adapter；从其 public header
  移除 `project_manager_controller.h` 依赖。现有 controller/index 文件保持原样并继续编译，本批不把
  它们接入新 surface。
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
- 为本次 UI cutover 新增 `RecentIndex` data mode，或把现有 real controller/index 适配到新的 richer
  view model。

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
| 调色板/上下文/字体/图标辅助函数 | `project_manager_visual_preview.cpp` private helpers | Section 3.2.1/9.2 指定的 theme/DGUI style + widget-private draw kernel exact paths |
| `Button`、`TextButton` | preview private helpers | Project Manager widget-private draw kernel；不强迫套用视觉不一致的旧 generic button |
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
| 响应式/模态框几何 | `project_manager_visual_preview_layout.h/.cpp` | `engine/ui/editor_surfaces/project_manager_surface_layout.h/.cpp` |
| fake arrays 和 draft state | preview `.cpp` / `.h` | app-owned mock provider 和 UI state |

执行者必须有意识地迁移此表中的每一行。仅仅因为存在名称相似的旧 widget，并不代表该行已经完成。

#### 3.2.1 锁定的 source-to-destination 路径

下表是 Unit 01 ledger 的最低确定路由；executor 只能补充 line/metric/test/capture 信息，不能把 symbol
改投其他 layer：

| Preview symbols | Exact destination |
|---|---|
| `U8Color`, `U8ColorVec`, local `Palette` | values -> `imgui_theme_tokens.h`/`imgui_theme.cpp`; mapping -> `dgui_style.h/.cpp`; preview helpers deleted |
| `ThemeColor`, `MakeDrawContext` | Tool-role mapping stays in `dgui_style.h/.cpp`; validated per-call acquisition becomes private implementation in `project_manager_widget_draw_internal.cpp`；不修改 `dgui_context.*` |
| `TextSize`, `SnapTextPosition`, `Text`, `ClippedText`, `Icon` | `project_manager_widget_draw_internal.h/.cpp` ImGui-free helper declarations + private `.cpp` exact implementation；可调用 existing DGUI measure/draw但不得改其无关 public contract |
| `Button`, `TextButton` | `project_manager_widget_draw_internal.h/.cpp` private PM visual primitive；stable ID/rect/semantic tone/result明确 |
| `BadgeColors`, `BadgeWidth`, `Badge` | `project_manager_widget_draw_internal.h/.cpp` private PM badge primitive；tone来自 shared enum/theme |
| `Projects`, `Templates`, `FakeProject`, `FakeTemplate`, `FakeTag` | `editor-app/app/manager/project_manager_mock_data.h/.cpp` |
| `CopyPreviewBuffer`, modal open/clear helpers | `editor-app/app/manager/project_manager_ui_state.h/.cpp` |
| `IsBlank`, invalid-name validation, mock draft/path display | `project_manager_ui_state.cpp`; visual-only validation, no filesystem IO |
| `ContainsAsciiCaseInsensitive`, `TemplateMatches`, sort/filter selection repair | `project_manager_surface_adapter.cpp` |
| `DrawSearchField`, settings/input/select/checkbox/toggle/form-section helpers | `dgui_forms.h/.cpp` |
| modal header/footer/frame shared geometry | `project_manager_dialog_frame.h/.cpp` |
| `DrawSettingsModal` | `project_manager_settings_dialog.h/.cpp`; phase/drafts stay in app UI state |
| `DrawNewProjectModal` | `project_manager_new_project_dialog.h/.cpp`; phase/drafts stay in app UI state |
| `DrawSaveTemplateModal` | `project_manager_save_template_dialog.h/.cpp`; phase/drafts stay in app UI state |
| `DrawConfirmationModal` | `project_manager_confirmation_dialog.h/.cpp`; phase/target stay in app UI state |
| `DrawNavigation` | `project_manager_navigation.h/.cpp` |
| `DrawProjectToolbar`, `DrawTemplateToolbar`, `TemplateFilterButton` | `project_manager_toolbar.h/.cpp` |
| `DrawProjectRow` | `project_manager_project_row.h/.cpp` |
| `DrawProjectList` | `project_manager_surface.cpp` composition + `dgui_scopes.h/.cpp` region + `dgui_virtual_list.h/.cpp` |
| `DrawDetailPanel` | `project_manager_project_detail_panel.h/.cpp` |
| `DrawTemplateCard` | `project_manager_template_card.h/.cpp` |
| `DrawTemplateList`, `DrawTemplates` | `project_manager_surface.cpp` composition + DGUI region/clip/virtual-list contracts |
| `DrawTemplateDetailPanel` | `project_manager_template_detail_panel.h/.cpp` |
| `DrawStatusBar` | `project_manager_status_bar.h/.cpp` |
| `ResolveProjectManagerVisualPreviewFonts` | deleted; widgets request existing Heading/Ui/Small roles through DGUI context |
| `DrawProjectManagerVisualPreview` | replaced by `engine/ui/editor_surfaces/project_manager_surface.cpp` composition; no copied helper |
| every resolver in `project_manager_visual_preview_layout.cpp` | `engine/ui/editor_surfaces/project_manager_surface_layout.h/.cpp` |

任何 symbol 若同时混合了 geometry、drawing 和 state，必须按表拆分，而不是把整个 function 移动到其中
一个 destination。迁移完成后，ledger 中每一行必须标记 `migrated + tested + visually approved`，不能
只标记 `implemented`。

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
- `EditorProjectIndex` v1 和 atomic index persistence 已存在于
  `engine/tools/editor_project/project_index.h/.cpp`。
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
| `duct_editor_app` | ReferenceMock catalog、provider-neutral adapter、UI state、modal drafts、intent handling | lower UI layers；现有 controller 仅继续独立编译 | 从 DGUI/widgets 重复的可复用原语绘制；本 batch 的新 UI 路径不得发起 native dialog/IO |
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
- bootstrap initial-error banner；
- 如开发者验证需要，记录 last emitted mock intent/diagnostic。

每帧 hovered/pressed state 仍由 Dear ImGui 保持。本批次不将持久化的 project/template/business state
放入 `ProjectManagerUiState`。

### 5.6 错误行为

- 无效的 view-model identity、重复 stable ID、无效 selection、无效 span、必需的 null
   buffer、unbalanced scope、missing theme/font/icon 或 invalid geometry 时返回 `Err`。
- `ReferenceMock` 必须在正常 Project Manager bootstrap 中显式且确定性地创建；不得保留“真实加载
  失败后才进入 mock”的分支。
- 未实现的 external intent 必须记录为 unhandled 或显示为 neutral diagnostic；不得显示 success toast，
   也不得改变代表 filesystem 的状态。
- 子 widget 的错误必须携带 component context，经由 surface 和 render path 继续向上传播。

### 5.7 根画布与绝对矩形合同

`duct_editor_surfaces` 被禁止调用 ImGui 后，不能自行查询 cursor、content region 或 viewport。
根画布由仍然允许调用 ImGui 的 app render-path owner 计算并显式传入：

```cpp
namespace duct::editor::ui {

struct ProjectManagerSurfaceFrameDesc {
    dgui::DguiRect canvas{}; // absolute screen-space logical rect for this draw call
    float dpiScale = 1.0F;   // current app-owned display scale; finite and in (0, 8]
};

[[nodiscard]] auto DrawProjectManagerSurface(
    const ui_runtime::UiDrawContext& ui,
    const ProjectManagerSurfaceFrameDesc& frame,
    const ProjectManagerSurfaceViewModel& model)
    -> Result<ProjectManagerSurfaceResult>;

} // namespace duct::editor::ui
```

固定调用路径：

1. `editor-app/app/manager/project_manager_render_path.cpp` owns the active ImGui window。
2. 在 `ImGui::Begin("Duct Project Manager", ...)` 成功后读取一次
   `ImGui::GetCursorScreenPos()` 与 `ImGui::GetContentRegionAvail()`。
3. 将其转换为 finite、non-empty 的 `dgui::DguiRect`，写入
   `ProjectManagerSurfaceFrameDesc::canvas`；同一 owner读取已经驱动 UI runtime rebuild 的 current
   display scale，写入 `dpiScale`。
4. surface 以 `dpiScale` 恰好调用一次 `MakeProjectManagerVisualMetrics()`，再把 `canvas + metrics`
   交给纯 layout resolver，得到 navigation/toolbar/list/detail/status/modal rects。
5. 每个 Project Manager widget desc 都接收显式 absolute `dgui::DguiRect rect`；widget private
   `.cpp` 负责将 rect 转换为 ImGui/DrawList 坐标。

surface 可以调用 DGUI 的纯 layout/region/clip scope API 和正式 Project Manager widgets；不得调用
低级 `DrawSurface`/`DrawText` 来手搓页面，也不得查询当前 ImGui window。根画布缺失、非 finite、反向/
empty，或 dpiScale 非 finite/超出 `(0,8]` 时，surface 在绘制任何 child 前返回 `InvalidData`。不得从
已经 DPI-scaled 的 theme metrics 反推 scale，也不得对同一 metric 重复缩放。

### 5.8 DGUI scope/form 公共合同

`engine/ui/dgui/dgui_scopes.h` 固定公开 move-only、ImGui-free RAII scopes：

```cpp
struct DguiRegionDesc {
    const char* stableId = nullptr;
    DguiRect rect{};
    DguiSurfaceRole surface = DguiSurfaceRole::ToolPanel;
    DguiStrokeRole stroke = DguiStrokeRole::ToolBorder;
    bool verticalScroll = false;
    bool alwaysShowVerticalScrollbar = false;
    float contentHeight = 0.0F;
    float initialScrollY = 0.0F;
};

class DguiRegionScope final {
  public:
    DguiRegionScope(DguiRegionScope&&) noexcept;
    auto operator=(DguiRegionScope&&) noexcept -> DguiRegionScope&;
    DguiRegionScope(const DguiRegionScope&) = delete;
    auto operator=(const DguiRegionScope&) -> DguiRegionScope& = delete;
    ~DguiRegionScope();
    [[nodiscard]] auto VisibleRect() const noexcept -> DguiRect;
    [[nodiscard]] auto ContentOrigin() const noexcept -> DguiVec2;
    [[nodiscard]] auto ScrollY() const noexcept -> float;
    [[nodiscard]] auto IsVisible() const noexcept -> bool;
};

[[nodiscard]] auto BeginRegion(const DguiContext& ctx, const DguiRegionDesc& desc)
    -> Result<DguiRegionScope>;
```

`DguiClipScope` 与 `DguiModalScope` 使用相同 move-only RAII 规则。scope object 只存 Duct-owned
rect/flags 与 active bit，不存/暴露 ImGui types。destructor 必须在所有 early-return/child `Err` 路径平衡
End/Pop；move 后 source inactive，double-End 不允许。`DguiModalScope` 只封装 popup begin/end、dim layer、
clip 和 fixed header/content/footer region；Project Manager modal phase/draft 仍归 app。

`engine/ui/dgui/dgui_forms.h` 固定公开：

- `DguiTextInputDesc/Result` + `TextInput()`；
- `DguiSelectOption`、`DguiSelectDesc/Result` + `Select()`；
- `DguiCheckboxDesc/Result` + `Checkbox()`；
- `DguiToggleDesc/Result` + `Toggle()`；
- `DguiFormSectionDesc` + `FormSection()` for the accent/header/label geometry used by PM1。

每个 desc 必须含 `stableId`、explicit `rect`、visible label、disabled state 和必要的 caller-owned
buffer/value；每个 result 必须区分 `changed`、`committed`、`hovered`。Select state 使用 stable option ID，
不能持久化 array index。缺 buffer/capacity pair、duplicate option stable ID、invalid rect 或缺 runtime
service 返回 `InvalidData`/原始 Result error，不 silent clamp/fallback。

## 6. 目标运行时路径与状态机

### 6.1 目标启动路径

```text
duct_editor with no project
  -> ResolveEditorBootstrap
  -> RunProjectManager creates app-owned ReferenceMock catalog + ProjectManagerUiState
  -> ProjectManagerRenderPath owns backend/runtime frame lifecycle
  -> app obtains the active-window content rect and builds ProjectManagerSurfaceFrameDesc
  -> provider-neutral adapter builds ProjectManagerSurfaceViewModel from ReferenceMock + UI state
  -> DrawProjectManagerSurface(ui, frame, model)
  -> formal Project Manager widgets
  -> DGUI
  -> action intents returned to app
  -> app updates UI state or records unsupported external intent without success claim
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
  -> perform no ProjectIndex, filesystem, template, settings, localization, or network persistence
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
- 浏览 Settings/New Project location；
- check for updates。

本 batch 的所有 external actions 都停留在 app-owned mock intent boundary。不得因为现有 controller
已经有部分同名 action 就顺手接线，也不得伪造 success result。后续真实集成 batch 再定义每项 action
的 IO、错误和部分成功语义。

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
       Confirm valid -> emit one external intent
           -> app records intent
           -> app closes modal and discards draft
           -> no success claim and no catalog/filesystem/settings mutation
```

widget 可以绘制 modal 并返回按钮结果，但不得拥有此状态机。

## 7. 正式 View-Model 与 Intent 契约

### 7.1 唯一公共合同路径

本 batch 不允许执行者自行选择替代 API。公共合同固定落在：

- `engine/ui/editor_surfaces/project_manager_surface_model.h`
- `engine/ui/editor_surfaces/project_manager_surface.h`
- `engine/ui/editor_widgets/project_manager_widget_types.h`
- Section 10.2 列出的各 Project Manager widget headers

以下 visual/interaction enums 固定定义在 lower-layer
`engine/ui/editor_widgets/project_manager_widget_types.h`，surface model/app 向下复用；widget headers
绝不得 include `engine/ui/editor_surfaces/project_manager_surface_model.h`，避免 reverse dependency。
不得用裸 `int` 表达：

```cpp
enum class ProjectManagerTab : std::uint8_t { Projects, Templates };
enum class ProjectManagerDensity : std::uint8_t { Narrow, Compact, Wide };
enum class ProjectManagerTemplateFilter : std::uint8_t { All, BuiltIn, Custom };
enum class ProjectManagerSortPreset : std::uint8_t { RecentlyEdited, Name, Path };
enum class ProjectManagerModalPhase : std::uint8_t { Closed, Opening, Open };
enum class ProjectManagerModalKind : std::uint8_t {
    None,
    Settings,
    NewProject,
    SaveAsTemplate,
    RemoveProjectConfirmation,
    DeleteTemplateConfirmation,
};
enum class ProjectManagerItemTone : std::uint8_t {
    Neutral,
    Info,
    Success,
    Warning,
    Error,
};
```

`ProjectManagerUiState` 使用上述 enum 和 stable-ID strings；不得延续 preview 的 tab/filter/modal
裸整数和 selected array index。数组 index 只允许作为本帧遍历位置，不得跨帧持久化。

Project/template row/card/detail view models 和 `ProjectManagerActionKind` 继续定义在
`project_manager_surface_model.h`；surface 将它们映射成 lower-layer widget desc。Widget desc 不引用
surface view type，避免 `duct_editor_widgets -> duct_editor_surfaces` 反向依赖。

### 7.2 Widget rect/desc/result 合同

每个正式 Project Manager widget 必须满足：

```cpp
struct ProjectManagerWidgetFrameDesc {
    dgui::DguiRect rect{};
    ProjectManagerDensity density = ProjectManagerDensity::Wide;
};
```

具体 header 固定公开以下 desc/result 语义：

| Header | Desc 至少包含 | Result 至少包含 |
|---|---|---|
| `project_manager_navigation.h` | frame、active tab、Settings enabled | optional activated tab、settings pressed |
| `project_manager_toolbar.h` | frame、tab、search buffer/capacity、sort/filter state、action enabled flags | search changed/committed、sort/filter changed、New/Import/Scan pressed |
| `project_manager_project_row.h` | frame、stable ID、all row view fields、selected/favorite/enabled | body clicked、body double-clicked、favorite pressed、hovered |
| `project_manager_template_card.h` | frame、stable ID、template view fields、selected/enabled | clicked、double-clicked、hovered |
| `project_manager_project_detail_panel.h` | frame、project detail view、borrowed action span | exactly one pressed action ID、drawer-close pressed |
| `project_manager_template_detail_panel.h` | frame、template detail view、borrowed action span | exactly one pressed action ID、drawer-close pressed |
| `project_manager_status_bar.h` | frame、borrowed left/right item spans | optional pressed status action ID |
| each `project_manager_*_dialog.h` | frame、modal phase、matching app-owned draft buffers、validation、action support flags | opened、close requested、cancel pressed、confirm pressed、changed flags |

所有 desc 的 `stableId` 与 visible label 分离；所有 result 是本帧纯值。Widget 不接受
`ProjectManagerUiState&`、controller、provider、collection owner 或 filesystem path object。

Project row、template card、detail panel 和 dialog widget 允许 private DrawList；navigation、toolbar
和 status bar 若使用 DrawList，同样必须满足 Section 5.3。不得添加一个拥有整页状态的
`ProjectManagerWidget` 巨型 wrapper。

Stable ID registry 固定如下；visible label 可本地化/变化，但 ID 不得变化或拼入 array index：

| Region | Stable IDs |
|---|---|
| navigation | `pm.nav.projects`、`pm.nav.templates`、`pm.nav.settings` |
| project toolbar | `pm.projects.new`、`pm.projects.import`、`pm.projects.scan`、`pm.projects.search`、`pm.projects.sort` |
| template toolbar | `pm.templates.filter.all`、`.builtin`、`.custom`、`pm.templates.search` |
| project row | scope = project stable ID；children `.body`、`.favorite` |
| template card | scope = template stable ID；child `.body` |
| project detail | `pm.project.open`、`.folder`、`.duplicate`、`.save-template`、`.rename`、`.remove`、`.drawer-close` |
| template detail | `pm.template.create`、`.folder`、`.delete`、`.drawer-close` |
| status | `pm.status.check-updates` |
| modal roots | `pm.modal.settings`、`.new-project`、`.save-template`、`.remove-project`、`.delete-template` |
| modal children | root scope + `.header-close`、`.cancel`、`.confirm`；fields使用 `.field.<semantic-name>` |

ImGui ID composition 只能在 widget private implementation 中通过 root/item stable ID scope完成。不得把
display name、path、translated label或 visible row index作为 identity。

### 7.3 必需的模型形状

将当前最小化的 Project Manager model 替换为足以表达预览、且无需从 widgets 读取 app state 的模型。

公共 surface model 必须包含以下领域。类型统一使用 `ProjectManager*View`、
`ProjectManager*Action` 和上述 enum；不得另建同义类型或省略字段/所有权：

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
- PM1 right-side `Check for Updates` mock status action；它始终可见并只产生 external mock intent；
- banner/diagnostic views;
- drawer-open state value；drawer open/close changes only through returned intents，surface model 不暴露
  mutable `bool*`。

#### Modal 视图

- modal kind;
- title/copy;
- app-owned writable buffers;
- selected option indices/IDs;
- validation state;
- pending target stable ID;
- enabled/disabled confirm state;
- optional explicit handler-support state.

### 7.4 借用、过滤与分配规则

- Surface models 为一次 draw call 借用 strings/spans/buffers。
- `ProjectManagerSurfaceAdapterStorage` 或其替代者拥有 backing strings 和 vectors。
- Widgets 返回后不得保留 string pointers 或 spans。
- Per-frame adapter rebuilds 可以分配内存；per-row widget drawing 不得复制整个 collections。
- mock provider 拥有不可变的 catalog seed data；可变 UI state 单独存放。
- project/template search、filter 和 sort 全部在
  `editor-app/app/manager/project_manager_surface_adapter.cpp` 中完成。adapter 输出已经排序/过滤的
  borrowed spans，并修复 app selection state；surface 不进行 lowercase conversion、collection
  filtering、sorting 或 selection fallback，也不为这些操作分配临时集合。
- adapter storage 在每帧开始时清空并重建；widget draw loop 只借用 view，不复制整行 strings/tags。

### 7.5 Intent 规则

`ProjectManagerActionKind` 固定定义在 `project_manager_surface_model.h`，值集合固定如下；不得增删、
用 string action names 或多个近义 enum 替代：

```cpp
enum class ProjectManagerActionKind : std::uint8_t {
    ActivateTab,
    SelectProject,
    OpenProject,
    ToggleFavorite,
    SelectTemplate,
    ProjectSearchChanged,
    TemplateSearchChanged,
    SortChanged,
    TemplateFilterChanged,
    SettingsDraftChanged,
    NewProjectDraftChanged,
    SaveTemplateDraftChanged,
    OpenDetailDrawer,
    CloseDetailDrawer,
    OpenSettings,
    OpenNewProject,
    OpenSaveAsTemplate,
    OpenRemoveProjectConfirmation,
    OpenDeleteTemplateConfirmation,
    CloseModal,
    ConfirmNewProject,
    ConfirmSaveAsTemplate,
    ConfirmRemoveProject,
    ConfirmDeleteTemplate,
    ImportProject,
    ScanFolder,
    OpenProjectFolder,
    DuplicateProject,
    RenameProject,
    CreateFromTemplate,
    OpenTemplateFolder,
    BrowseSettingsProjectLocation,
    BrowseNewProjectLocation,
    CheckForUpdates,
};
```

Form buffers由 DGUI 直接写入 app-owned storage，但 changed/committed result仍映射为对应 action，供 app
统一进行 state normalization。External kinds 在本 batch 只记录，不执行 IO。

```cpp
struct ProjectManagerAction {
    ProjectManagerActionKind kind{};
    std::string targetStableId; // empty only for page-global actions
};

struct ProjectManagerSurfaceResult {
    std::vector<ProjectManagerAction> actions;
    std::optional<float> projectScrollY;
    std::optional<float> templateScrollY;
};
```

不得保留 current generic `.text` payload 作为不同 action 的万能通道。Search/form text继续由明确的
app-owned buffers承载；confirm action读取对应 modal draft，避免 stringly-typed payload contract。

每个可操作控件都返回一个 intent，其中包含：

- action kind；
- 适用时的 target stable ID；
- 不携带 generic textual payload；draft/search/settings values 从 action kind 对应的 app-owned state 读取；
- action kind 本身必须足以区分 source tab/modal，不额外使用 string context。

Intent 顺序必须是确定性的。例如：

- project-row single click -> `SelectProject`；
- valid project-row double click -> `SelectProject`，然后 `OpenProject`；
- favorite control click -> 仅 `ToggleFavorite`，不得同时选择/打开该 row；
- narrow drawer close -> `CloseDetailDrawer`；
- modal confirm -> 一个 confirm intent；同一帧内不得重复提交 button + Enter。

无效或 disabled controls 不发出 intent。

### 7.6 Modal phase 合同

`ProjectManagerModalPhase` 是 app-owned state，禁止依靠 `ImGui::IsPopupOpen()` 作为跨帧事实源：

- `Closed`：widget 不调用 `OpenPopup`，也不 begin modal。
- `Opening`：dialog widget 恰好调用一次 private `ImGui::OpenPopup(stableId)`；成功 begin 后 result
  返回 `opened=true`，app 在 draw 后转为 `Open`。
- `Open`：widget 只 begin existing popup，不再次调用 `OpenPopup`。
- header close、Cancel、Escape：result 返回 close request，app 在 draw 后转为 `Closed` 并清空 draft。
- confirm：只返回 intent；mock app 关闭 modal、记录 intent，不显示成功、不修改 catalog。
- popup unexpectedly missing while phase is `Open`：返回显式 close request 与 diagnostic，不能每帧
  偷偷 reopen。

Modal stable ID 固定由 modal kind 映射，不能包含 target display name 或 array index。同一帧 button
confirm 与 Enter 只能产生一个 confirm result。

### 7.7 模型验证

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

- `editor-app/app/manager/project_manager_catalog_view.h`
- `editor-app/app/manager/project_manager_mock_data.h`
- `editor-app/app/manager/project_manager_mock_data.cpp`
- `editor-app/app/manager/project_manager_ui_state.h`
- `editor-app/app/manager/project_manager_ui_state.cpp`

不得将 mock arrays 放入 engine UI targets。

`project_manager_catalog_view.h` 固定定义只借用 project/template/status seed views 的
`ProjectManagerCatalogView`，不包含 mock/controller/index 类型。`project_manager_surface_adapter.h`
固定提供 provider-neutral app seam：

```cpp
struct ProjectManagerCatalogView; // borrowed provider-neutral seed/domain views
struct ProjectManagerSurfaceAdapterStorage; // owns filtered/sorted backing views for one frame

struct ProjectManagerSurfaceAdapterDesc {
    ProjectManagerCatalogView catalog{};
    ProjectManagerUiState* uiState = nullptr;
};

[[nodiscard]] auto BuildProjectManagerSurfaceViewModel(
    const ProjectManagerSurfaceAdapterDesc& desc,
    ProjectManagerSurfaceAdapterStorage& storage)
    -> Result<editor::ui::ProjectManagerSurfaceViewModel>;

[[nodiscard]] auto ApplyProjectManagerSurfaceResult(
    const editor::ui::ProjectManagerSurfaceResult& result,
    ProjectManagerCatalogView catalog,
    ProjectManagerUiState& uiState)
    -> Result<void>;
```

adapter header 不 include `project_manager_mock_data.h`、`project_manager_controller.h`、
`project_index.h`、platform dialog 或 filesystem service。`ProjectManagerMockData::View()` 在 app
`.cpp` 中生成 `ProjectManagerCatalogView`；future real provider 也只需生成同一 borrowed view。
`Build...` 执行过滤/排序和 state normalization；`Apply...` 只更新 ephemeral UI state/recorded
intent。两者均不得执行 IO 或显示 success。本 batch 不预先创建 interface/vtable hierarchy。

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

项目 seed/ID 不得改名或缩减：

| Stable ID | Visible name | Required visual state |
|---|---|---|
| `mock.project.fft-ocean` | `FFT Ocean` | selected、favorite、C++/Vulkan/WIP、Duct 0.1.0-dev |
| `mock.project.material-lab` | `Material Lab` | normal、C++/Vulkan/Sample |
| `mock.project.duct-sandbox` | `Duct Sandbox` | C++/Vulkan/Jolt/WIP |
| `mock.project.desert-test` | `Desert Test` | `Needs Upgrade` warning |
| `mock.project.old-prototype` | `Old Prototype` | missing path + error icon/badge |

template seed/ID 不得改名或缩减：

| Stable ID | Visible name | Source |
|---|---|---|
| `mock.template.empty-project` | `Empty Project` | Built-in |
| `mock.template.basic-3d` | `Basic 3D` | Built-in |
| `mock.template.material-lab` | `Material Lab` | Built-in |
| `mock.template.first-person` | `First Person` | Custom |
| `mock.template.physics-sandbox` | `Physics Sandbox` | Custom |

所有 path、meta、description、engine version、created/edited/project type、tags 和 includes 必须逐字从
PM1 arrays 移动；不得在迁移中“润色”产品文案。mock data tests 对上述 stable IDs、visible strings、
collection order、selected defaults 和 built-in/custom capabilities 做 exact assertions。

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

### 8.4 正式入口选择

本 batch 不创建只有一个值的 `ProjectManagerDataMode` thin enum，也不创建 provider interface
hierarchy。正常 no-project bootstrap 直接构造 `ProjectManagerMockData` 与 `ProjectManagerUiState`，并
通过 provider-neutral `ProjectManagerSurfaceAdapterDesc` 生成 model。

现有 `ProjectManagerController`、`EditorProjectIndex` 与旧 adapter 测试中的真实业务事实不得被
伪装成 mock、不得在加载失败后 fallback 到 mock，也不得为了“保留功能”而接入此次 cutover。未来
real-data batch 直接实现同一个 `ProjectManagerSurfaceViewModel` 输入 contract；届时若确有两个运行时
provider，再基于真实差异引入选择机制。

### 8.5 固定初始 UI 状态

正常正式入口的 deterministic 初始状态必须与 PM1 一致：

- active tab = Projects；
- selected project = `mock.project.fft-ocean`；
- selected template = PM1 中第一个 built-in template 的 stable ID；
- template filter = All；
- sort preset = Recently Edited；
- project/template search buffers empty；
- detail drawer closed except when Narrow selection explicitly opens it；
- modal phase = Closed；
- pending confirmation target empty；
- favorite/tag/status/mock Settings/modal draft values与 PM1 visible state 一致。
- bootstrap `managerInitialError` 写入 app-owned `startupDiagnostic` 并映射为 visible error banner；空值表示
  无 startup diagnostic，非空值不得被 mock catalog覆盖或丢弃。

这些初始值集中在 `project_manager_mock_data.cpp` 与 `project_manager_ui_state.cpp` 的 factory/reset
函数中；不得散落在 render path、surface 或 widgets。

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

### 9.2 Graphite token 精确迁移

preview 当前使用的灰阶不能继续留在 app-local `U8Color()` 调用，也不能被现有偏蓝黑的通用 token
替代。固定修改路径：

- `engine/ui/imgui_theme/imgui_theme_tokens.h`
- `engine/ui/imgui_theme/imgui_theme.cpp`
- `engine/ui/dgui/dgui_style.h`
- `engine/ui/dgui/dgui_style.cpp`
- `tests/unit/imgui_theme/test_imgui_theme.cpp`
- `tests/unit/dgui/test_dgui_style.cpp`

在 `EditorColorRole` 和 `DguiSurfaceRole`/`DguiStrokeRole` 中新增可供未来工具面复用的 `Tool*`
semantic roles，不得使用 `ProjectManager*` color role，也不得改变已有 role 的值来间接影响整个
Workbench。authoring sRGB8 值锁定如下，runtime 继续只存 linear float4：

| Preview palette meaning | Theme/DGUI semantic role | sRGB8 |
|---|---|---|
| canvas | `ToolCanvas` | `(22, 22, 22)` |
| navigation | `ToolNavigation` | `(27, 27, 27)` |
| toolbar | `ToolToolbar` | `(24, 24, 24)` |
| panel | `ToolPanel` | `(27, 27, 27)` |
| card | `ToolCard` | `(31, 31, 31)` |
| card hover | `ToolCardHovered` | `(37, 37, 37)` |
| control | `ToolControl` | `(38, 38, 38)` |
| control hover | `ToolControlHovered` | `(46, 46, 46)` |
| border | `ToolBorder` | `(51, 51, 51)` |
| strong border | `ToolBorderStrong` | `(66, 66, 66)` |
| navigation hover base | `ToolNavigationHovered` | `(42, 42, 42)` |
| inset/search/status | `ToolInset` | `(20, 20, 20)` |
| template preview/include | `ToolPreview` | `(25, 25, 25)` |
| thumbnail | `ToolThumbnail` | `(39, 39, 39)` |
| scrollbar background | `ToolScrollbarBackground` | `(11, 11, 11)` |
| scrollbar grab | `ToolScrollbarGrab` | `(61, 46, 30)` |
| scrollbar grab hover | `ToolScrollbarGrabHovered` | `(91, 59, 25)` |

TextPrimary/TextSecondary/TextDisabled、Accent/AccentHovered、Error/Warning/Success/Info 继续使用
现有语义角色。navigation hover 的 0.55/0.70 alpha 是 widget interaction-state metric，颜色基值只
来自 `ToolNavigationHovered`。不得继续保留任何 preview packed RGB literal。每个新增 role 都要有
enum-count、factory fill、resolve mapping、missing-role 和 exact sRGB round-trip test。

### 9.3 组件 metrics 精确迁移

`engine/ui/editor_widgets/project_manager_visual_metrics.h/.cpp` 是 Project Manager-specific logical
metrics 的唯一 owner。初始值必须直接来自 PM1，不得根据旧 widget 猜测：

| Metric | 1× logical value |
|---|---:|
| custom Project Manager chrome height | 64 |
| Projects tab width | 150 |
| Templates tab width | 146 |
| Settings hit width | 142 |
| Settings/action leading icon | 24 |
| icon/text gap | 10 |
| toolbar top inset | 14 |
| toolbar action height | 48 |
| New Project width | 164 |
| Import width | 124 |
| Scan Folder width | 164 |
| action gap | 8 |
| project search width | 334 |
| sort label width | 68 |
| sort control width | 204 |
| project favorite icon | 26 |
| project favorite left inset | 16 |
| project thumbnail left inset | 64 |
| project thumbnail/text gap | 24 |
| row right inset | 18 |
| template grid gap | 10 |
| template list inner padding | 12 |
| scrollbar width | 10 |
| dialog close icon | 20 |
| Settings select chevron | 20 |
| location browse width | 44 |
| checkbox size | 18 |
| toggle track | 46×24 |
| toggle knob radius | 8 |

Page, responsive, template-toolbar, action-column and modal metrics继续使用 Section 9.1 与现有
`project_manager_visual_preview_layout.cpp:13-60` 的锁定值。Unit 01 ledger 必须补录未列出的 text
baselines、badge padding、row rails、detail action gaps、template detail offsets 和 modal row offsets；
Unit 04 将 ledger 的最终值作为 `ProjectManagerVisualMetrics` tests 固化后，后续 Unit 不得修改这些
值来“调到差不多”。所有值只在 resolve 时乘一次 runtime DPI scale。

### 9.4 响应式类别

- Narrow：`760 <= width < 900`；320 px right-side detail drawer；无 permanent inspector。
- Compact：`900 <= width < 1160`；300 px detail column；two-row toolbar；缩减 row/thumbnail
   metrics；隐藏低优先级 metadata。
- Wide：`width >= 1160`；permanent inspector 和 one-row toolbar。
- 宽度低于 760 或高度低于 560 时返回显式 layout error。不得将已批准结构静默压缩到不受支持的 canvas 中。

Boundary tests 必须覆盖 759、760、899、900、1159 和 1160。

### 9.5 Navigation

- chrome 下方为全宽 graphite navigation band。
- Projects 和 Templates 占据已批准的左侧 tab 宽度。
- Active tab 使用微微凸起的填充和橙色底部 accent。
- Settings 保持右对齐，并使用已批准的 icon/text spacing。
- Stable IDs 独立于 `Projects`、`Templates` 和 `Settings` 的可见标签。
- Tab interaction 不得改变几何布局。

### 9.6 Project toolbar

- New Project、Import 和 Scan Folder 使用已批准的 icons、height、padding 和 gaps。
- Search 和 sort 在 Wide 中组成右对齐的 action group。
- Compact 使用已批准的 second-row placement。
- Narrow 保持全宽 search behavior，并且不得让 labels 与 controls 重叠。
- Search placeholder、icon、clipping、focus border 和 text baseline 必须匹配预览。
- Sort chevron 必须是真实的 icon role，而不是 Unicode glyph。

### 9.7 Project rows

- 保留方形 neutral thumbnail geometry。
- 保留 favorite rail、content rail、metadata baseline、tag rail、status rail 和 selected outline。
- Selected state 是橙色边框，而不是填充橙色的 card。
- Inactive favorite 仍保持可见，但应降低视觉强调。
- 较长的 name/path/meta 必须在已分配的 rails 内裁剪，不能将 tags/status 移到 row 外。
- Missing-path state 必须同时显示 reference 中的 error treatment 和 badge。
- Row background、border、hover、selected 和 disabled states 必须具有显式 semantic roles。
- Favorite click 不得意外触发 row open 或 selection。
- 如果 child control 已处理 click，double-click 不得重复发出。

### 9.8 Project detail panel

- 保留 title/path/divider layout。
- 保留一个橙色 primary action，后接 neutral full-width action stack。
- 所有 actions 保留 icon 和 text columns。
- 保留分隔开的 red destructive section。
- 保留 two-column metadata layout。
- Unsupported actions 仍可以发出 mock intents，但 app 不得声称 external success。

### 9.9 Templates page

- 保留 All/Built-in/Custom filters 和右对齐的 search behavior。
- 保留 neutral 16:9 preview surfaces。
- 保留 card selection、source label、description、tags 和 detail panel composition。
- Built-in template details 不暴露 delete。
- Custom template details 暴露 delete 和 confirmation。
- 本批次的 Template data 仍为 mock。

### 9.10 Status bar

- 保留全宽 bottom anchoring 和 one-pixel separation。
- 保留 left/right grouping、text baselines、icon sizing 和 separators。
- Mock status content 可以复现 PM1 reference。
- right-side update affordance 在 `ReferenceMock` mode 中是 mock intent。不得声称已执行 network update check。

### 9.11 Modals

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

### 9.12 DPI

- 所有 authored values 都是通过当前 runtime DPI scale 解析的 logical units。
- 不得对已经缩放过的 theme metrics 重复乘以缩放因子。
- 在 150% 下，font bindings、icon sizes、strokes、rounding、padding 和 geometry 必须一起重建。
- 现有 render-path DPI rebuild 后，任何 DGUI/widget object 都不得保留旧的 font、icon、texture、context 或 DrawList pointer。
- User-configurable UI scale 不在范围内；OS/display DPI rebuild 仍在范围内。

## 10. 目标文件结构

以下是唯一允许的目标结构。secondary model 不得自行选择替代路径，也不得将职责重新合并回一个
巨型文件。

### 10.1 Theme 与 icon pipeline

修改：

- `engine/ui/imgui_theme/imgui_theme_tokens.h`
- `engine/ui/imgui_theme/imgui_theme.cpp`
- `tests/unit/imgui_theme/test_imgui_theme.cpp`
- `resources/source/design/editor_icons.manifest.json` only if the extraction ledger proves a
  required semantic role is missing

generated files 只通过 `python tools/ui_icon_atlas/build_editor_icon_atlas.py` 更新：

- `engine/ui/imgui_theme/generated/editor_icon_roles.generated.h`
- `engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h`
- `resources/engine/ui/icons/duct_editor_icons.png`

图标源只允许放在 `resources/source/design/icons/20/` 或现有 `icons/48/` template-role 位置。不得
手改 generated headers/atlas，不得用 Unicode/text glyph 代替缺失 icon。

### 10.2 DGUI

修改：

- `engine/ui/dgui/dgui_style.h/.cpp`
- `engine/ui/dgui/CMakeLists.txt`

固定创建：

- `engine/ui/dgui/dgui_scopes.h/.cpp`
- `engine/ui/dgui/dgui_forms.h/.cpp`
- `tests/unit/dgui/test_dgui_forms.cpp`
- `tests/unit/dgui/test_dgui_scopes.cpp`

修改：

- `tests/unit/dgui/test_dgui_style.cpp`
- `tests/unit/dgui/CMakeLists.txt`

`dgui_context`、`dgui_layout`、`dgui_draw`、`dgui_widgets` 在本计划中保持不改；若 implementation 证明
确实需要扩展其中之一，必须先新增独立 remediation Unit，不能借 forms/scopes Unit 顺手修改。不得在
DGUI 内创建以 Project Manager 命名的文件。

### 10.3 Editor widgets

固定创建：

- `engine/ui/editor_widgets/project_manager_widget_types.h`
- `engine/ui/editor_widgets/project_manager_visual_metrics.h/.cpp`
- `engine/ui/editor_widgets/project_manager_widget_draw_internal.h/.cpp`
- `engine/ui/editor_widgets/project_manager_navigation.h/.cpp`
- `engine/ui/editor_widgets/project_manager_toolbar.h/.cpp`
- `engine/ui/editor_widgets/project_manager_project_row.h/.cpp`
- `engine/ui/editor_widgets/project_manager_template_card.h/.cpp`
- `engine/ui/editor_widgets/project_manager_project_detail_panel.h/.cpp`
- `engine/ui/editor_widgets/project_manager_template_detail_panel.h/.cpp`
- `engine/ui/editor_widgets/project_manager_status_bar.h/.cpp`
- `engine/ui/editor_widgets/project_manager_dialog_frame.h/.cpp`
- `engine/ui/editor_widgets/project_manager_settings_dialog.h/.cpp`
- `engine/ui/editor_widgets/project_manager_new_project_dialog.h/.cpp`
- `engine/ui/editor_widgets/project_manager_save_template_dialog.h/.cpp`
- `engine/ui/editor_widgets/project_manager_confirmation_dialog.h/.cpp`
- `tests/unit/editor_widgets/test_project_manager_widgets.cpp`
- `tests/unit/editor_widgets/test_project_manager_visual_metrics.cpp`
- `labs/ui/dgui_lab/windows/project_manager_widget_matrix_window.h`
- `labs/ui/dgui_lab/windows/project_manager_widget_matrix_window.cpp`

修改：

- `engine/ui/editor_widgets/editor_widgets.h`
- `engine/ui/editor_widgets/CMakeLists.txt`
- `tests/unit/editor_widgets/CMakeLists.txt`
- `labs/ui/dgui_lab/CMakeLists.txt`
- `labs/ui/dgui_lab/runtime/dgui_lab_router.cpp`
- `labs/ui/dgui_lab/dgui_lab_app_state.h`
- `labs/ui/dgui_lab/dgui_lab_app_state.cpp`

Unit 31 consumer audit 证明只剩旧 Project Manager surface/tests 后删除：

- `engine/ui/editor_widgets/duct_project_widgets.h/.cpp`
- `engine/ui/editor_widgets/duct_project_card.h/.cpp`

不得删除或重写无关的 button、feedback、shell、viewport、toolbar、tab-bar 或 gizmo widgets。

### 10.4 Editor surface

固定创建或替换：

- `engine/ui/editor_surfaces/project_manager_surface_layout.h/.cpp`
- `engine/ui/editor_surfaces/project_manager_surface_model.h/.cpp`
- `engine/ui/editor_surfaces/project_manager_surface_actions_internal.h/.cpp`
- `engine/ui/editor_surfaces/project_manager_surface.h/.cpp`
- `tests/unit/editor_surfaces/test_project_manager_surface_layout.cpp`

修改：

- `engine/ui/editor_surfaces/CMakeLists.txt`
- rewrite `tests/unit/editor_surfaces/test_project_manager_surface.cpp`
- `tests/unit/editor_surfaces/CMakeLists.txt`

Unit 31 consumer audit 完成后删除：

- `engine/ui/editor_surfaces/project_manager_responsive.h/.cpp`

最终 `duct_editor_surfaces` production target 不得直接 find/link `imgui::imgui`。由于 full-draw unit
fixture 需要建立 live ImGui context，`duct_test_editor_surfaces` 可以 PRIVATE link `imgui::imgui`，但
production surface source/header 仍不得 include/call ImGui；其余 layout/model/action tests 使用纯合同。

### 10.5 Editor app

固定创建：

- `editor-app/app/manager/project_manager_catalog_view.h`
- `editor-app/app/manager/project_manager_mock_data.h/.cpp`
- `editor-app/app/manager/project_manager_ui_state.h/.cpp`
- `tests/unit/editor_app/test_project_manager_mock_data.cpp`
- `tests/unit/editor_app/test_project_manager_ui_state.cpp`

修改：

- `editor-app/app/manager/project_manager_render_path.h/.cpp`
- `editor-app/app/manager/project_manager_surface_adapter.h/.cpp`
- `editor-app/app/bootstrap/editor_bootstrap.h/.cpp`
- `editor-app/app/bootstrap/editor_app.h`
- `editor-app/app/bootstrap/editor_app.cpp`
- `editor-app/main.cpp`
- `editor-app/app/CMakeLists.txt`
- rewrite `tests/unit/editor_app/test_project_manager_surface_adapter.cpp`
- update `tests/unit/editor_app/test_project_manager.cpp`
- update `tests/unit/editor_app/test_editor_bootstrap.cpp`
- `tests/unit/editor_app/CMakeLists.txt`

必须保持不修改，除非出现单纯编译错误且先报告原因：

- `editor-app/app/manager/project_manager_controller.h/.cpp`
- `engine/tools/editor_project/project_index.h/.cpp`
- `engine/tools/editor_project/project_template.h/.cpp`
- `engine/ui/editor_framework/editor_settings.h/.cpp`

Units 29–30 正式切换并通过 Gate B 后删除：

- `editor-app/app/manager/project_manager_visual_preview.h/.cpp`
- `editor-app/app/manager/project_manager_visual_preview_layout.h/.cpp`
- `tests/unit/editor_app/test_project_manager_visual_preview_layout.cpp`

### 10.6 Checkers 与 docs

修改：

- `tools/check_ui_architecture_boundaries.py`
- `tools/tests/test_check_ui_architecture_boundaries.py`
- `docs/architecture/04-editor/dgui.md`
- `docs/architecture/04-editor/editor-widgets.md`
- `docs/architecture/05-infrastructure/editor-app.md`
- `docs/architecture/CODEBASE_REALITY.md`

固定创建：

- `docs/architecture/04-editor/editor-surfaces.md`，front matter 必须声明 existing
  `duct_editor_surfaces` target、真实 layer/dependencies 和 standards
- `docs/reference/project-manager/README.md`
- `docs/reference/project-manager/reference-matrix.md`
- approved screenshots under `docs/reference/project-manager/`

`docs/architecture/MAP.md`、`docs/architecture/architecture.json` 和
`docs/architecture/05-infrastructure/module-registry.md` 是 generated outputs，只能通过
`python -m archmap.cli generate` 更新，绝不得手工编辑。不得将 screenshots 放在 `docs/plans/`。

## 11. 权威顺序执行流水线

本节是 secondary model 的唯一执行入口。Sections 0–10、12–18 只提供合同和验收依据；不得从这些
章节自行抽取工作、改变顺序或合并提交。

执行规则：

1. 一次只执行一个 `Execution Unit`。
2. 一个 Unit 对应一个 commit；Unit 内没有获得 GREEN 前不得提交。
3. 前一 Unit 的 commit hash、自动门禁、人工门禁全部满足后，下一 Unit 才从 `LOCKED` 变为
   `READY`。
4. 不得提前创建、修改、删除后续 Unit 的文件；共享 CMake 文件也只加入当前 Unit 的 source/test。
5. Unit 中未列出的 production files 一律禁止修改。发现必须修改时停止，先修订本 spec。
6. RED 必须来自本 Unit 指定的 missing symbol/failed assertion；若 RED 原因不同，停止诊断，不得继续
   写实现。
7. GREEN 必须运行本 Unit 指定的全部命令。只编译 library、不运行 tests/checkers 不算 GREEN。
8. `git diff --name-status` 必须只包含本 Unit 的 Allowed Diff。出现其他文件时不得提交。
9. commit 后立即记录 hash；不得 amend 已通过 Unit 来偷偷吸收后续工作。
10. 人工视觉门禁只能由用户批准。secondary model、review model、截图 diff 或测试不得代签。

每个 Unit 提交后，执行者必须在任务回复中输出以下固定证据块；这是执行记录，不写入 repo，因此不会
制造“提交无法记录自身 hash”的循环，也不得为了记录 hash 修改本 spec：

```text
UNIT EVIDENCE
unit: <number>
status: GREEN | AWAITING_USER_GATE | STOPPED
commit: <full hash or N/A>
allowed_diff: <git diff --name-status before commit>
red_evidence: <target + expected failure>
green_evidence: <commands + pass/fail>
manual_gate: <O/W/A/B approved by user, pending, or N/A>
next_unit: <number or LOCKED>
```

下一 Unit 开始前必须先核对上一证据块与实际 `git show --stat --oneline <hash>`。没有证据块、hash与
HEAD history不一致、或状态不是 GREEN 时，下一 Unit保持 `LOCKED`。

本流水线定义两个不可缩减的局部验证 profile。Unit 写“运行 V-DGUI/V-WIDGET”时，含义是逐条运行
对应代码块；不得只跑 build 或只跑一个 test case：

**V-DGUI**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_dgui
ctest --test-dir build\debug-msvc-ninja -R duct_test_dgui --output-on-failure
python tools\check_ui_architecture_boundaries.py
python tools\check_include_boundaries.py
git diff --check
```

**V-WIDGET**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_editor_widgets
ctest --test-dir build\debug-msvc-ninja -R duct_test_editor_widgets --output-on-failure
python tools\check_ui_architecture_boundaries.py
python tools\check_include_boundaries.py
git diff --check
```

### Execution Unit 00 — Preflight 与基线锁定（不提交）

**状态：** 首个可执行单元。

**唯一目标：** 证明执行环境仍位于本 spec 的可复现基线；不修改任何文件。

**开始前读取：**

- `CLAUDE.md`
- `AGENTS.md`
- `docs/architecture/CODEBASE_REALITY.md`
- `docs/architecture/04-editor/dgui.md`
- `docs/architecture/04-editor/editor-widgets.md`
- `docs/architecture/05-infrastructure/editor-app.md`
- `docs/engineering/agent-coding-guidelines.md`
- `docs/engineering/project-coding-overrides.md`
- `docs/README.md`
- 本 spec 全文

**按顺序执行：**

1. `git status --short`，记录用户已有修改；不得清理。
2. `git log -1 --oneline`，确认可定位 `1d79de80` PM1 baseline。HEAD 可以包含用户对本 spec 的后续
   commit，但 preview source 必须仍可用。
3. 运行：

   ```powershell
   .\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
   .\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_editor
   python tools\check_ui_architecture_boundaries.py
   python tools\check_include_boundaries.py
   git diff --check
   ```

4. 启动 `build\debug-msvc-ninja\editor-app\duct_editor.exe --pm-visual-preview`，确认 PM1 Projects
   页面、Templates 页面和至少一个 modal 可见。

**Allowed Diff：** 空。任何文件变化都属于失败。

**STOP：** preview 不能启动、source 与 Section 3.2 不符、baseline geometry tests 已失败，或存在会与
本 spec 文件重叠的未知用户代码修改时，停止报告。

**解锁 Unit 01：** 上述命令通过、preview 可见、无本 Unit 新增 diff。

### Execution Unit 01 — 固化视觉 oracle 与完整迁移台账

**前置条件：** Unit 00 GREEN。

**唯一目标：** 将删除前 preview 变成仓库内持久 reference；不改任何 C++/CMake。

**Create：**

| Path | 录入内容 |
|---|---|
| `docs/reference/project-manager/README.md` | baseline commit、build/launch command、capture host/backend、DPI、dynamic-text policy、用户批准记录 |
| `docs/reference/project-manager/reference-matrix.md` | 每张截图的状态、窗口尺寸、content 尺寸、DPI、selection/filter/modal setup；Section 3.2.1 每个 source symbol 的 exact destination/test/capture 状态 |
| `docs/reference/project-manager/projects-wide-1360x980-dpi100.png` | Projects populated、FFT Ocean selected |
| `docs/reference/project-manager/projects-wide-1360x980-dpi150.png` | 同状态 150% DPI |
| `docs/reference/project-manager/projects-compact-1000x980-dpi100.png` | Compact two-row toolbar |
| `docs/reference/project-manager/projects-narrow-760x980-dpi100.png` | Narrow drawer open |
| `docs/reference/project-manager/templates-wide-1360x980-dpi100.png` | built-in selected |
| `docs/reference/project-manager/templates-custom-wide-1360x980-dpi100.png` | Custom filter/selection |
| `docs/reference/project-manager/settings-modal-wide.png` | Settings open |
| `docs/reference/project-manager/new-project-modal-wide.png` | New Project open |
| `docs/reference/project-manager/save-template-modal-wide.png` | Save as Template open |
| `docs/reference/project-manager/remove-confirmation-wide.png` | Remove confirmation |
| `docs/reference/project-manager/delete-template-confirmation-wide.png` | Delete custom template confirmation |
| `docs/reference/project-manager/projects-search-empty-wide.png` | project search empty result |
| `docs/reference/project-manager/templates-search-empty-wide.png` | template search empty result |

**逐步录入：**

1. 按上表逐张启动/操作/capture；禁止用聊天临时图代替 repo screenshot。
2. 在 `reference-matrix.md` 复制
   `editor-app/app/manager/project_manager_visual_preview.cpp` 的所有 helpers（当前从 `U8Color` 到
   `DrawProjectManagerVisualPreview`）与
   `project_manager_visual_preview_layout.cpp` 的全部 11 个 resolver；每行填写 source path+line、
   destination path+symbol、owning Unit、test file、oracle image。
3. 复制 PM1 palette、page metrics、component metrics、mock strings 的 exact 值；不得概括成“same as
   preview”。
4. 在 README 写入“User visual approval: pending”。

**验证：**

```powershell
git diff --check
git diff --name-status
```

**Allowed Diff：** 仅 `docs/reference/project-manager/**`。

**人工门禁 O：** 停止，把 reference matrix 与截图交给用户。只有用户明确确认“oracle 完整”后，把
README 改为 approved 并继续；未批准不得提交、不得进入 Unit 02。

**提交：**

```powershell
git add docs/reference/project-manager
git commit -m "test(editor): freeze project manager visual oracle"
```

**解锁 Unit 02：** commit 成功，README 记录用户批准，worktree 只剩 Unit 01 前已有的用户修改。

### Execution Unit 02 — 新增精确 Graphite Tool theme roles

**前置条件：** Unit 01 committed；oracle approved。

**唯一目标：** 将 Section 9.2 的 17 个 preview palette values 变成 theme source tokens；不改 DGUI、
widget、surface 或 app。

**Modify：**

| Path | 精确变更 |
|---|---|
| `engine/ui/imgui_theme/imgui_theme_tokens.h` | 在 `EditorColorRole` 的 Info roles 后加入 Section 9.2 的 `ToolCanvas`…`ToolScrollbarGrabHovered`；更新 `kEditorColorRoleCount` |
| `engine/ui/imgui_theme/imgui_theme.cpp` | `MakeDuctIndustrialGraphiteSource()` 使用 exact sRGB8 填满每个 Tool role；不改变任何 existing role value |
| `tests/unit/imgui_theme/test_imgui_theme.cpp` | 添加 exact role/count/round-trip/missing-role coverage |

**RED：**

1. 先只修改 test，新增 `DuctIndustrialGraphiteExposesExactToolPalette`，逐项断言 Section 9.2 sRGB8。
2. build `duct_test_imgui_theme`；预期因 `EditorColorRole::ToolCanvas` 等 symbol 不存在而 compile RED。
3. RED 若是其他错误，停止。

**GREEN 实现顺序：**

1. 添加 enum values 与 count。
2. 填入 17 个 factory values。
3. 不触碰 WindowBg/PanelBg/Header/Border existing values。
4. 添加 `TryColor` 遍历 coverage，证明所有 enum roles 已填充。

**验证：**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_imgui_theme
ctest --test-dir build\debug-msvc-ninja -R duct_test_imgui_theme --output-on-failure
python tools\check_include_boundaries.py
git diff --check
```

**Forbidden：** `engine/ui/dgui/**`、`editor_widgets/**`、preview source、generated icon files。

**Allowed Diff：** 上表 3 个文件。

**提交：**

```powershell
git add engine/ui/imgui_theme/imgui_theme_tokens.h engine/ui/imgui_theme/imgui_theme.cpp tests/unit/imgui_theme/test_imgui_theme.cpp
git commit -m "feat(ui): add project manager grade graphite tokens"
```

**解锁 Unit 03：** target/test/checker GREEN；diff scope exact；commit 成功。

### Execution Unit 03 — 将 Tool tokens 映射为 DGUI style roles

**前置条件：** Unit 02 committed。

**唯一目标：** DGUI 可以通过 semantic role 读取所有 Tool colors；不实现控件。

**Modify：**

| Path | 精确变更 |
|---|---|
| `engine/ui/dgui/dgui_style.h` | `DguiSurfaceRole` 加 ToolCanvas/Navigation/NavigationHovered/Toolbar/Panel/Card/CardHovered/Control/ControlHovered/Inset/Preview/Thumbnail；`DguiStrokeRole` 加 ToolBorder/ToolBorderStrong/ToolScrollbarBackground/Grab/GrabHovered；更新 counts |
| `engine/ui/dgui/dgui_style.cpp` | `ResolveDguiStyle` 一对一映射 Unit 02 roles；existing mappings 不改 |
| `tests/unit/dgui/test_dgui_style.cpp` | exact mapping、count、missing runtime role、existing role regression tests |

**RED：** 先写 `ResolveDguiStyleMapsExactToolPalette`；预期 missing DGUI enum symbols compile RED。

**GREEN：** 添加 enums/counts，再添加 mappings；不得在 DGUI 重新写 RGB。

**验证：**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_dgui
ctest --test-dir build\debug-msvc-ninja -R duct_test_dgui --output-on-failure
python tools\check_include_boundaries.py
git diff --check
```

**Allowed Diff：** 上表 3 个文件。

**提交：**

```powershell
git add engine/ui/dgui/dgui_style.h engine/ui/dgui/dgui_style.cpp tests/unit/dgui/test_dgui_style.cpp
git commit -m "feat(ui): map graphite tool roles into dgui"
```

**解锁 Unit 04：** GREEN + committed。

### Execution Unit 04 — 建立 Project Manager 共享视觉类型与 metrics

**前置条件：** Unit 03 committed。

**唯一目标：** 在 widget 层建立后续 layout/widget/surface 共用的稳定枚举和视觉尺寸事实源；不画任何
控件，不引用 ImGui，不改 preview。

**Create：**

| Path | 录入内容 |
|---|---|
| `engine/ui/editor_widgets/project_manager_widget_types.h` | Section 7.1 的 `ProjectManagerTab`、`ProjectManagerDensity`、`ProjectManagerTemplateFilter`、`ProjectManagerSortPreset`、`ProjectManagerModalPhase`、`ProjectManagerModalKind`、`ProjectManagerItemTone`；不得增删或另造同义 enum |
| `engine/ui/editor_widgets/project_manager_visual_metrics.h` | `ProjectManagerVisualMetrics` 纯数据结构、`MakeProjectManagerVisualMetrics(float effectiveScale) -> Result<ProjectManagerVisualMetrics>`；public header 只用 Duct types |
| `engine/ui/editor_widgets/project_manager_visual_metrics.cpp` | Section 9.3 全部 100% 基准值；只在 factory 入口乘 scale；拒绝 non-finite 或不在 `(0,8]` 的 scale |
| `tests/unit/editor_widgets/test_project_manager_visual_metrics.cpp` | 100% exact values、150% proportional values、zero/negative/non-finite/>8 scale、enum exhaustiveness |

**Modify：**

| Path | 精确变更 |
|---|---|
| `engine/ui/editor_widgets/CMakeLists.txt` | 只注册上述 shared types/metrics files |
| `tests/unit/editor_widgets/CMakeLists.txt` | 只注册 metrics test |

**RED：** 先写 test，include 两个不存在的 header；预期 missing header/symbol compile RED。

**GREEN 实现顺序：**

1. 添加 enums；不得把同名 enum 留在 surface/app。
2. 从 Unit 01 台账逐项录入 metrics；字段名必须表达语义，禁止 `padding1`、`magicHeight`。
3. 实现 scale factory；不得读取 global ImGui style/DPI。
4. 添加 static/exhaustive tests，保证新增 enum value 会迫使测试更新。

**验证：**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_editor_widgets
ctest --test-dir build\debug-msvc-ninja -R duct_test_editor_widgets --output-on-failure
python tools\check_include_boundaries.py
git diff --check
```

**Allowed Diff：** 上表 6 个文件。

**提交：**

```powershell
git add engine/ui/editor_widgets/project_manager_widget_types.h engine/ui/editor_widgets/project_manager_visual_metrics.h engine/ui/editor_widgets/project_manager_visual_metrics.cpp engine/ui/editor_widgets/CMakeLists.txt tests/unit/editor_widgets/test_project_manager_visual_metrics.cpp tests/unit/editor_widgets/CMakeLists.txt
git commit -m "feat(ui): define project manager visual metrics"
```

**解锁 Unit 05：** GREEN + committed。

### Execution Unit 05 — 迁移纯 Project Manager layout resolver

**前置条件：** Unit 04 committed。

**唯一目标：** 将 app-local pure geometry 原样搬到 surface target；不改 preview caller，不写 drawing。

**Create：**

| Path | 录入内容 |
|---|---|
| `engine/ui/editor_surfaces/project_manager_surface_layout.h` | Duct-owned layout structs；使用 `dgui::DguiRect`；全部 resolver declarations均显式接收 Unit 04 const metrics，不读取global scale/theme |
| `engine/ui/editor_surfaces/project_manager_surface_layout.cpp` | 原 11 个 resolver 与 exact constants；namespace `duct::editor::ui` |
| `tests/unit/editor_surfaces/test_project_manager_surface_layout.cpp` | 原 layout tests + finite/negative + 759/760/899/900/1159/1160 boundaries |

**Modify：**

| Path | 精确变更 |
|---|---|
| `engine/ui/editor_surfaces/CMakeLists.txt` | 只加入新 layout h/cpp |
| `tests/unit/editor_surfaces/CMakeLists.txt` | 只加入新 test source |

**RED：** 先创建 test 并 include 新 header；预期 missing header/symbol RED。

**GREEN 实现顺序：**

1. include Unit 04 的 shared types/metrics；surface 不得重新定义同名 enum/metric。
2. 按 `project_manager_visual_preview_layout.cpp:13-60` 复制 constants。
3. 按原函数顺序迁移 11 个 resolver；输出 rect 由 x/y/width/height 转为 min/max，测试数值保持等价。
4. 原 preview layout files/caller 保持不动，形成 temporary duplicate pure implementation 仅用于 A/B。

**验证：**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_editor_surfaces duct_test_project_manager_visual_preview_layout
ctest --test-dir build\debug-msvc-ninja -R "duct_test_editor_surfaces|duct_test_project_manager_visual_preview_layout" --output-on-failure
python tools\check_ui_architecture_boundaries.py
git diff --check
```

**Forbidden：** `project_manager_surface.cpp`、preview files、widgets、app。

**Allowed Diff：** 上表 5 个文件。

**提交：**

```powershell
git add engine/ui/editor_surfaces/project_manager_surface_layout.h engine/ui/editor_surfaces/project_manager_surface_layout.cpp engine/ui/editor_surfaces/CMakeLists.txt tests/unit/editor_surfaces/test_project_manager_surface_layout.cpp tests/unit/editor_surfaces/CMakeLists.txt
git commit -m "test(ui): migrate project manager geometry contract"
```

**解锁 Unit 06：** old/new geometry tests simultaneously GREEN；commit 成功。

### Execution Unit 06 — 实现 DGUI region/clip RAII scopes

**前置条件：** Unit 05 committed。

**唯一目标：** 提供 Project/Template list 和 modal content 所需 balanced scope；不实现 forms/modal。

**Create：**

| Path | 录入内容 |
|---|---|
| `engine/ui/dgui/dgui_scopes.h` | Section 5.8 `DguiRegionDesc`、move-only `DguiRegionScope`、`DguiClipScope`、BeginRegion/BeginClip declarations；public header 无 ImGui |
| `engine/ui/dgui/dgui_scopes.cpp` | PRIVATE ImGui BeginChild/EndChild、PushClipRect/PopClipRect、style stack balance、VisibleRect/ContentOrigin |
| `tests/unit/dgui/test_dgui_scopes.cpp` | invalid rect/ID、move semantics、early return balance、vertical scroll、initial/current scroll Y round-trip、clip balance |

**Modify：** `engine/ui/dgui/CMakeLists.txt`、`tests/unit/dgui/CMakeLists.txt` 只注册当前 files。

**RED：** test include missing `dgui_scopes.h`；预期 missing header RED。

**GREEN 顺序：** header contract → move-only implementation → BeginRegion validation → BeginClip → tests。

**验证：**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_dgui
ctest --test-dir build\debug-msvc-ninja -R duct_test_dgui --output-on-failure
python tools\check_include_boundaries.py
git diff --check
```

**Allowed Diff：** 新 3 files + 两个 CMakeLists。不得修改 `dgui_widgets.*`。

**提交：**

```powershell
git add engine/ui/dgui/dgui_scopes.h engine/ui/dgui/dgui_scopes.cpp engine/ui/dgui/CMakeLists.txt tests/unit/dgui/test_dgui_scopes.cpp tests/unit/dgui/CMakeLists.txt
git commit -m "feat(ui): add balanced dgui region scopes"
```

**解锁 Unit 07：** GREEN + committed。

### Execution Unit 07 — 实现 DGUI TextInput 与 FormSection

**前置条件：** Unit 06 committed。

**唯一目标：** 提供 search、single-line/multiline draft 和 modal section header 所需的通用 form
primitive；不实现 select/toggle/checkbox。

**Create：**

| Path | 录入内容 |
|---|---|
| `engine/ui/dgui/dgui_forms.h` | `DguiTextInputDesc/Result`、`DguiFormSectionDesc`、`TextInput()`、`FormSection()`；stable ID 与 label/hint 分离；caller-owned buffer+capacity |
| `engine/ui/dgui/dgui_forms.cpp` | 从 preview `DrawSearchField`、`DrawNewProjectInput`、`DrawPreviewMultilineInput`、`DrawSettingsSectionHeader` 提取通用实现；ImGui/InputText/DrawList 仅在 `.cpp` |
| `tests/unit/dgui/test_dgui_forms.cpp` | invalid pointer/capacity、zero capacity、invalid rect、changed/committed、disabled、single/multiline、clipping、stable ID/visible hint 分离 |

**Modify：** `engine/ui/dgui/CMakeLists.txt` 与 `tests/unit/dgui/CMakeLists.txt` 只注册当前 files。

**RED：** 先创建 tests/include；预期 `dgui_forms.h` missing RED。不得用 preview helper 通过测试。

**GREEN 顺序：** public desc/result → validation → single-line → multiline → FormSection → state tests。
`committed` 只允许 Enter 或明确 focus-commit 产生；每帧保持 focus 不得重复 commit。

**验证：**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_dgui
ctest --test-dir build\debug-msvc-ninja -R duct_test_dgui --output-on-failure
python tools\check_include_boundaries.py
git diff --check
```

**Allowed Diff：** 新 3 files + 两个 DGUI CMakeLists。preview source 不改。

**提交：**

```powershell
git add engine/ui/dgui/dgui_forms.h engine/ui/dgui/dgui_forms.cpp engine/ui/dgui/CMakeLists.txt tests/unit/dgui/test_dgui_forms.cpp tests/unit/dgui/CMakeLists.txt
git commit -m "feat(ui): add dgui text and form primitives"
```

**解锁 Unit 08：** GREEN + committed。

### Execution Unit 08 — 实现 DGUI Select

**前置条件：** Unit 07 committed。

**唯一目标：** 将 preview `DrawSettingsSelect`/sort popup 变成 stable-option-ID select；不添加 PM
业务枚举。

**Modify：**

| Path | 精确变更 |
|---|---|
| `engine/ui/dgui/dgui_forms.h/.cpp` | 添加 `DguiSelectOption`、`DguiSelectDesc/Result`、`Select()`；private popup；chevron 使用 icon role |
| `tests/unit/dgui/test_dgui_forms.cpp` | open/select/close、selected stable ID、duplicate/empty option ID、disabled、empty options、keyboard commit、popup lifetime |

**RED：** 只加 select tests；预期 missing `DguiSelectOption`/`Select` symbols。

**GREEN 顺序：** contract → duplicate-ID validation → closed frame → popup open → option activation →
close/commit。不得持久化 option array index，不得用 visible label 作为 ImGui ID。

**验证：** 与 Unit 07 相同，并额外运行：

```powershell
python tools\ui_icon_atlas\build_editor_icon_atlas.py --check
```

**Allowed Diff：** `dgui_forms.h/.cpp`、`test_dgui_forms.cpp`。若 atlas check 证明 chevron role 缺失，
STOP 并在 spec 插入独立 icon Unit；不得在本 Unit 顺手改 atlas。

**提交：**

```powershell
git add engine/ui/dgui/dgui_forms.h engine/ui/dgui/dgui_forms.cpp tests/unit/dgui/test_dgui_forms.cpp
git commit -m "feat(ui): add stable dgui select primitive"
```

**解锁 Unit 09：** GREEN + committed；无缺失 icon role。

### Execution Unit 09 — 实现 DGUI Checkbox 与 Toggle

**前置条件：** Unit 08 committed。

**唯一目标：** 提取 preview `DrawTemplateContentToggle` 与 `DrawSettingsToggle` 的通用交互和精确
构图；不实现 modal。

**Modify：** `engine/ui/dgui/dgui_forms.h/.cpp`、`tests/unit/dgui/test_dgui_forms.cpp`。

**RED：** 添加 checkbox/toggle tests；预期 missing symbols。

**GREEN 约束：**

1. 添加 `DguiCheckboxDesc/Result`、`DguiToggleDesc/Result`、`Checkbox()`、`Toggle()`。
2. caller owns bool value；result 返回 `changed/hovered`，primitive 不缓存值。
3. required checkbox 禁止取消，但必须绘制 disabled/required treatment；disabled control 不变值。
4. checkbox 18 px、toggle 46×24、knob radius 8 只来自传入 style/metrics，不在调用点重写。
5. keyboard/鼠标 activation 每帧最多切换一次。

**验证：** 运行 V-DGUI。

**Allowed Diff：** 仅上列 3 files。

**提交：**

```powershell
git add engine/ui/dgui/dgui_forms.h engine/ui/dgui/dgui_forms.cpp tests/unit/dgui/test_dgui_forms.cpp
git commit -m "feat(ui): add dgui boolean form primitives"
```

**解锁 Unit 10：** GREEN + committed。

### Execution Unit 10 — 提取 Project Manager 私有绘制内核

**前置条件：** Unit 09 committed。

**唯一目标：** 将 preview 的像素级基础算法变成 `duct_editor_widgets` 的 PRIVATE 实现，使后续
widgets 复用同一套 text/icon/button/badge/hit-test 规则；不创建整页 renderer。

**Create：**

| Path | 录入内容 |
|---|---|
| `engine/ui/editor_widgets/project_manager_widget_draw_internal.h` | 仅 module-private、ImGui-free declarations：clipped text、icon、button、text button、badge、interaction result；不得暴露 draw context/ImGui types，不得被 public widget header include |
| `engine/ui/editor_widgets/project_manager_widget_draw_internal.cpp` | 精确迁移 preview `MakeDrawContext`、`Text`、`ClippedText`、`Icon`、`Button`、`TextButton`、`BadgeColors`、`BadgeWidth`、`Badge`；颜色/几何改读 Unit 03/04 |

**Modify：**

- `engine/ui/editor_widgets/CMakeLists.txt`：注册 private files；
- `tests/unit/editor_widgets/test_project_manager_widgets.cpp`：新增 invalid runtime/icon、clipping、
  button states、badge tone、DPI 100/150 geometry tests；
- `tests/unit/editor_widgets/CMakeLists.txt`：注册 test（若 Unit 04 已注册同一 target，只追加 source，
  不新建第二个重复 target）。

**RED：** test target可直接 include module-private internal header并调用 internal test seam；预期 missing
header/symbol RED。不得为了测试把 private helper加入 `editor_widgets.h` 或任何 public widget header。

**GREEN 约束：** DrawList/ImGui types 不得出现在任何 public header；draw context 只借用当前帧
runtime，不得 static/cache；missing font/icon/runtime 原样返回 `Result` error；不得 fallback 到 Unicode。

**验证：**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_editor_widgets
ctest --test-dir build\debug-msvc-ninja -R duct_test_editor_widgets --output-on-failure
python tools\check_ui_architecture_boundaries.py
python tools\check_include_boundaries.py
git diff --check
```

**Allowed Diff：** 新 internal h/cpp、widget/test CMakeLists、`test_project_manager_widgets.cpp`。

**提交：**

```powershell
git add engine/ui/editor_widgets/project_manager_widget_draw_internal.h engine/ui/editor_widgets/project_manager_widget_draw_internal.cpp engine/ui/editor_widgets/CMakeLists.txt tests/unit/editor_widgets/test_project_manager_widgets.cpp tests/unit/editor_widgets/CMakeLists.txt
git commit -m "refactor(ui): extract project manager draw kernel"
```

**解锁 Unit 11：** GREEN + committed。

### Execution Unit 11 — 正式化 Project Manager Navigation

**前置条件：** Unit 10 committed。

**唯一目标：** 精确迁移 preview `DrawNavigation`；不画 toolbar/body/status。

**Create：** `engine/ui/editor_widgets/project_manager_navigation.h/.cpp`。

**Public contract：** header 只定义 `ProjectManagerNavigationDesc/Result`，包含 explicit frame、active
tab、Settings enabled；result 只返回 optional activated tab、settings pressed、hovered control stable ID。

**Test first：** 在 `test_project_manager_widgets.cpp` 添加 Projects/Templates/Settings hit rect、active
underline、hover、disabled Settings、stable ID 与 label 分离、100/150% geometry；预期 missing header RED。

**Implementation：** 从 `DrawNavigation` 逐段迁移 graphite band、bottom line、150/146 tab widths、active
fill/2 px accent、right-aligned 142 px Settings hit region、24 px icon/10 px gap。只读 metrics/tokens。

**Modify：** widget CMakeLists、`editor_widgets.h` aggregate include、widget test。

**验证：** 运行 V-WIDGET。

**Allowed Diff：** new navigation h/cpp + 上列 3 registration/test files。

**提交：**

```powershell
git add engine/ui/editor_widgets/project_manager_navigation.h engine/ui/editor_widgets/project_manager_navigation.cpp engine/ui/editor_widgets/editor_widgets.h engine/ui/editor_widgets/CMakeLists.txt tests/unit/editor_widgets/test_project_manager_widgets.cpp
git commit -m "feat(ui): certify project manager navigation"
```

**解锁 Unit 12：** GREEN + committed。

### Execution Unit 12 — 正式化 Project/Template Toolbars

**前置条件：** Unit 11 committed。

**唯一目标：** 精确迁移 `DrawProjectToolbar`、`DrawTemplateToolbar`、`TemplateFilterButton`、
`DrawSearchField`；不实现 list/cards。

**Create：** `engine/ui/editor_widgets/project_manager_toolbar.h/.cpp`。

**Public contract：** 一个明确的 tab-discriminated desc；Projects 输入 New/Import/Scan enabled、search
buffer、sort stable ID；Templates 输入 filter/search；result 分别返回 action pressed、search
changed/committed、sort/filter changed。不得用 `void*`、generic payload 或裸 index。

**Test first：** Wide/Compact/Narrow rect matrix；action/search/sort/filter hit isolation；long search
clipping；disabled；stable option IDs；预期 missing header RED。

**Implementation order：** background → action group → DGUI TextInput → DGUI Select → template filters →
responsive placements。所有值来自 layout/metrics；search/sort 不得自己过滤数据。

**Modify：** widget CMakeLists注册 toolbar h/cpp；`editor_widgets.h`加入public include；widget test加入本
Unit cases。**Allowed Diff：** toolbar h/cpp、上述两个 registration headers/CMake、widget test。
**验证：** 运行 V-WIDGET。提交：

```powershell
git add engine/ui/editor_widgets/project_manager_toolbar.h engine/ui/editor_widgets/project_manager_toolbar.cpp engine/ui/editor_widgets/editor_widgets.h engine/ui/editor_widgets/CMakeLists.txt tests/unit/editor_widgets/test_project_manager_widgets.cpp
git commit -m "feat(ui): certify project manager toolbars"
```

**解锁 Unit 13：** V-WIDGET GREEN + committed。

### Execution Unit 13 — 正式化 Project Row

**前置条件：** Unit 12 committed。

**唯一目标：** 精确迁移 preview `DrawProjectRow`，替代视觉上不合格的旧
`DuctProjectCard/DuctProjectRow`，但本 Unit 不删除旧文件、不接 surface。

**Create：** `engine/ui/editor_widgets/project_manager_project_row.h/.cpp`。

**Test first：** selected/favorite/normal/missing/needs-upgrade、hover/pressed/double-click、favorite hit
isolation、long name/path/meta clipping、tags/status rails、invalid stable ID/rect、100/150% geometry；预期
missing header RED。

**Implementation order：** row hit region → card fill/border → favorite rail → neutral thumbnail → text rails
→ tag/status badges → missing-path icon → selected outline。double-click 只在 body；favorite press suppresses
body click/open。

**Modify：** widget CMakeLists、aggregate header、widget test。

**验证：** 运行 V-WIDGET。

**Forbidden：** `duct_project_card.*`、`duct_project_widgets.*`、surface/app/preview。

**Allowed Diff：** new project-row h/cpp、widget CMakeLists、aggregate header、widget test。

**提交：**

```powershell
git add engine/ui/editor_widgets/project_manager_project_row.h engine/ui/editor_widgets/project_manager_project_row.cpp engine/ui/editor_widgets/editor_widgets.h engine/ui/editor_widgets/CMakeLists.txt tests/unit/editor_widgets/test_project_manager_widgets.cpp
git commit -m "feat(ui): certify project manager project row"
```

**解锁 Unit 14：** GREEN + committed。

### Execution Unit 14 — 正式化 Template Card

**前置条件：** Unit 13 committed。

**唯一目标：** 精确迁移 `DrawTemplateCard`；不组合 grid，不接 surface。

**Create：** `engine/ui/editor_widgets/project_manager_template_card.h/.cpp`。

**Test first：** built-in/custom、selected/hover/disabled、single/double click、16:9 preview rect、title/
description/source clipping、tags、stable ID、100/150% geometry；预期 missing header RED。

**Implementation：** card hit region → fill/border → exact neutral preview → text/source/tag rails → selected
outline；built-in/custom 只影响传入文案/tone/capability，不在 widget 伪造业务。

**Modify：** widget CMakeLists、aggregate header、widget test。**验证：** 运行 V-WIDGET。

**Allowed Diff：** new template-card h/cpp、widget CMakeLists、aggregate header、widget test。

**提交：**

```powershell
git add engine/ui/editor_widgets/project_manager_template_card.h engine/ui/editor_widgets/project_manager_template_card.cpp engine/ui/editor_widgets/editor_widgets.h engine/ui/editor_widgets/CMakeLists.txt tests/unit/editor_widgets/test_project_manager_widgets.cpp
git commit -m "feat(ui): certify project manager template card"
```

**解锁 Unit 15：** GREEN + committed。

### Execution Unit 15 — 正式化 Project Detail Panel

**前置条件：** Unit 14 committed。

**唯一目标：** 精确迁移 preview `DrawDetailPanel` 的 project 分支；不实现 template detail。

**Create：** `engine/ui/editor_widgets/project_manager_project_detail_panel.h/.cpp`。

**Test first：** empty/selected、Wide/Compact/Narrow drawer、drawer mask/close、primary/neutral/destructive
action hit isolation、disabled action、metadata two-column clipping、long path、missing project；预期 missing header。

**Implementation：** panel/mask（Narrow only）→ header/path/divider → full-width action stack → destructive
separator → metadata panel。Action stable ID 由 desc 提供，result 最多一个 pressed ID；widget 不执行动作。

**Modify：** widget CMakeLists、aggregate header、widget test。**验证：** 运行 V-WIDGET。

**Allowed Diff：** new project-detail h/cpp、widget CMakeLists、aggregate header、widget test。

**提交：**

```powershell
git add engine/ui/editor_widgets/project_manager_project_detail_panel.h engine/ui/editor_widgets/project_manager_project_detail_panel.cpp engine/ui/editor_widgets/editor_widgets.h engine/ui/editor_widgets/CMakeLists.txt tests/unit/editor_widgets/test_project_manager_widgets.cpp
git commit -m "feat(ui): certify project manager project detail"
```

**解锁 Unit 16：** GREEN + committed。

### Execution Unit 16 — 正式化 Template Detail Panel

**前置条件：** Unit 15 committed。

**唯一目标：** 精确迁移 preview `DrawTemplateDetailPanel`；不与 project detail 合并成条件巨型函数。

**Create：** `engine/ui/editor_widgets/project_manager_template_detail_panel.h/.cpp`。

**Test first：** no selection、built-in/custom、Wide/Compact/Narrow drawer、preview/includes rows、compatible
version、Create/Open Folder/Delete capability、custom-only delete、long copy clipping；预期 missing header RED。

**Implementation：** narrow mask/header composition 与 wide composition 分别保留；result 最多返回一个
pressed stable action ID 或 drawer close。Widget 不推断 built-in/custom capability，以 desc flags 为准。

**Modify：** widget CMakeLists、aggregate header、widget test。**验证：** 运行 V-WIDGET。

**Allowed Diff：** new template-detail h/cpp、widget CMakeLists、aggregate header、widget test。

**提交：**

```powershell
git add engine/ui/editor_widgets/project_manager_template_detail_panel.h engine/ui/editor_widgets/project_manager_template_detail_panel.cpp engine/ui/editor_widgets/editor_widgets.h engine/ui/editor_widgets/CMakeLists.txt tests/unit/editor_widgets/test_project_manager_widgets.cpp
git commit -m "feat(ui): certify project manager template detail"
```

**解锁 Unit 17：** GREEN + committed。

### Execution Unit 17 — 正式化 Project Manager Status Bar

**前置条件：** Unit 16 committed。

**唯一目标：** 精确迁移 preview `DrawStatusBar`。

**Create：** `engine/ui/editor_widgets/project_manager_status_bar.h/.cpp`。

**Test first：** left/right groups、separator geometry、empty optional items、right action hover/press、long
status clipping、disabled action、100/150%；预期 missing header RED。

**Implementation：** bottom-anchored inset fill/1 px top border → borrowed left items → separators →
right-aligned update icon/text hit region。Status bar 只返回 optional pressed action ID，不检查更新。

**Modify：** widget CMakeLists、aggregate header、widget test。**验证：** 运行 V-WIDGET。

**Allowed Diff：** new status-bar h/cpp、widget CMakeLists、aggregate header、widget test。

**提交：**

```powershell
git add engine/ui/editor_widgets/project_manager_status_bar.h engine/ui/editor_widgets/project_manager_status_bar.cpp engine/ui/editor_widgets/editor_widgets.h engine/ui/editor_widgets/CMakeLists.txt tests/unit/editor_widgets/test_project_manager_widgets.cpp
git commit -m "feat(ui): certify project manager status bar"
```

**解锁 Unit 18：** GREEN + committed。

### Execution Unit 18 — 实现 DGUI Modal RAII scope

**前置条件：** Unit 17 committed。

**唯一目标：** 在 DGUI 完成 popup begin/end、dim layer 和 fixed header/content/footer region 的平衡
封装；不实现任何 PM dialog/state machine。

**Modify/Create：**

| Path | 精确变更 |
|---|---|
| `engine/ui/dgui/dgui_scopes.h/.cpp` | 添加 Section 5.8 `DguiModalDesc`、move-only `DguiModalScope`、`BeginModal()`；public header ImGui-free |
| `tests/unit/dgui/test_dgui_scopes.cpp` | Closed 不 open、Opening 恰好 open 一次、Open 不 reopen、unexpectedly missing、Escape/close、header/content/footer rect、scroll、move/early-error balance、background block |

**RED：** 先加 modal scope tests；预期 missing symbols。

**GREEN 约束：** scope 不拥有 `ProjectManagerModalPhase`，只接收明确 open request/current-open flags；
destructor 唯一 EndPopup owner；fixed footer 不在 scroll child 内；scope 不缓存跨帧 ImGuiID/context。

**验证：** 运行 V-DGUI。

**Allowed Diff：** 仅 `dgui_scopes.h/.cpp`、`test_dgui_scopes.cpp`。

**提交：**

```powershell
git add engine/ui/dgui/dgui_scopes.h engine/ui/dgui/dgui_scopes.cpp tests/unit/dgui/test_dgui_scopes.cpp
git commit -m "feat(ui): add balanced dgui modal scope"
```

**解锁 Unit 19：** GREEN + committed。

### Execution Unit 19 — 正式化 Project Manager Dialog Frame

**前置条件：** Unit 18 committed。

**唯一目标：** 把四类 modal 共用的 header/content/footer、close hit target、preferred-size clamp 提取为
private visual widget；不包含任何表单字段。

**Create：** `engine/ui/editor_widgets/project_manager_dialog_frame.h/.cpp`。

**Public contract：** `ProjectManagerDialogFrameDesc/Result` + move-only frame scope；输入 stable ID、phase、
canvas、preferred size、title、footer layout；输出 opened、unexpected close、header close、content rect、
footer rect。不得暴露 DGUI modal implementation 或 ImGui types。

**Test first：** 640×600、720×540、720×560、480×230 preferred sizes；16 px canvas inset；small supported
canvas clamp；Opening/Open/Closed；header close；scroll/fixed footer；100/150%；预期 missing header RED。

**Implementation：** 使用 Unit 18 scope；迁移四个 preview modal 重复的 fill/border/header line/title/close/
footer construction；不得复制 form/body。

**Modify：** widget CMakeLists、aggregate header、widget test。**验证：** 运行 V-WIDGET。

**Allowed Diff：** new dialog-frame h/cpp、widget CMakeLists、aggregate header、widget test。

**提交：**

```powershell
git add engine/ui/editor_widgets/project_manager_dialog_frame.h engine/ui/editor_widgets/project_manager_dialog_frame.cpp engine/ui/editor_widgets/editor_widgets.h engine/ui/editor_widgets/CMakeLists.txt tests/unit/editor_widgets/test_project_manager_widgets.cpp
git commit -m "feat(ui): certify project manager dialog frame"
```

**解锁 Unit 20：** GREEN + committed。

### Execution Unit 20 — 正式化 Settings Dialog

**前置条件：** Unit 19 committed。

**唯一目标：** 视觉一致地迁移 preview `DrawSettingsModal`；所有字段只写 app-owned mock draft。

**Create：** `engine/ui/editor_widgets/project_manager_settings_dialog.h/.cpp`。

**Test first：** sections/rows、language/display scale/location/startup/automatic/channel controls、Browse
intent、Close header/footer/Escape、changed/committed flags、disabled support、scroll/fixed footer、invalid draft
buffer；预期 missing header RED。

**Implementation：** DialogFrame → FormSection → label rails → DGUI Select/TextInput/Toggle → footer Close。
Visible mock fields逐字匹配 oracle；widget 不 include/read/write `EditorSettings`。

**Modify：** widget CMakeLists、aggregate header、widget test。**验证：** 运行 V-WIDGET。

**Forbidden：** `editor_settings*`、filesystem/platform dialogs、app state。

**Allowed Diff：** new settings-dialog h/cpp、widget CMakeLists、aggregate header、widget test。

**提交：**

```powershell
git add engine/ui/editor_widgets/project_manager_settings_dialog.h engine/ui/editor_widgets/project_manager_settings_dialog.cpp engine/ui/editor_widgets/editor_widgets.h engine/ui/editor_widgets/CMakeLists.txt tests/unit/editor_widgets/test_project_manager_widgets.cpp
git commit -m "feat(ui): certify project manager settings dialog"
```

**解锁 Unit 21：** GREEN + committed。

### Execution Unit 21 — 正式化 New Project Dialog

**前置条件：** Unit 20 committed。

**唯一目标：** 精确迁移 preview `DrawNewProjectModal`；Confirm 只返回 intent。

**Create：** `engine/ui/editor_widgets/project_manager_new_project_dialog.h/.cpp`。

**Test first：** name/location/template fields、derived path clipping、validation error、Create disabled/enabled、
Browse、Cancel/header/Escape、button+Enter dedupe、left/right divider、scroll/fixed footer；预期 missing header。

**Implementation：** DialogFrame → two-column body → DGUI inputs/select → selected-template summary/includes →
validation copy → Cancel/Create。不得创建目录、ProjectId、manifest 或 success toast。

**Modify：** widget CMakeLists、aggregate header、widget test。**验证：** 运行 V-WIDGET。

**Allowed Diff：** new new-project-dialog h/cpp、widget CMakeLists、aggregate header、widget test。

**提交：**

```powershell
git add engine/ui/editor_widgets/project_manager_new_project_dialog.h engine/ui/editor_widgets/project_manager_new_project_dialog.cpp engine/ui/editor_widgets/editor_widgets.h engine/ui/editor_widgets/CMakeLists.txt tests/unit/editor_widgets/test_project_manager_widgets.cpp
git commit -m "feat(ui): certify project manager new project dialog"
```

**解锁 Unit 22：** GREEN + committed。

### Execution Unit 22 — 正式化 Save as Template Dialog

**前置条件：** Unit 21 committed。

**唯一目标：** 精确迁移 preview `DrawSaveTemplateModal`；不保存 template。

**Create：** `engine/ui/editor_widgets/project_manager_save_template_dialog.h/.cpp`。

**Test first：** source select、name/description、four content options、required manifest、validation、details
summary、Cancel/Save/header/Escape、Enter dedupe、scroll/footer；预期 missing header。

**Implementation：** DialogFrame → two-column body → DGUI select/text/multiline/checkbox → summary → footer。
Required option cannot be cleared；confirm 只返回 result。

**Modify：** widget CMakeLists、aggregate header、widget test。**验证：** 运行 V-WIDGET。

**Allowed Diff：** new save-template-dialog h/cpp、widget CMakeLists、aggregate header、widget test。

**提交：**

```powershell
git add engine/ui/editor_widgets/project_manager_save_template_dialog.h engine/ui/editor_widgets/project_manager_save_template_dialog.cpp engine/ui/editor_widgets/editor_widgets.h engine/ui/editor_widgets/CMakeLists.txt tests/unit/editor_widgets/test_project_manager_widgets.cpp
git commit -m "feat(ui): certify project manager save template dialog"
```

**解锁 Unit 23：** GREEN + committed。

### Execution Unit 23 — 正式化 Confirmation Dialog

**前置条件：** Unit 22 committed。

**唯一目标：** 精确迁移 preview `DrawConfirmationModal`，支持 remove-project/delete-template 两种 copy 与
danger action；不执行删除。

**Create：** `engine/ui/editor_widgets/project_manager_confirmation_dialog.h/.cpp`。

**Test first：** 两类 confirmation、target copy/path、Cancel/Confirm/header/Escape、danger tone、disabled
confirm、Enter dedupe、480×230；预期 missing header。

**Implementation：** DialogFrame → supplied copy lines → fixed footer text buttons。所有 copy/model 来自
desc；widget 不根据 target ID 自编文案。

**Modify：** widget CMakeLists、aggregate header、widget test。**验证：** 运行 V-WIDGET。

**Allowed Diff：** new confirmation-dialog h/cpp、widget CMakeLists、aggregate header、widget test。

**提交：**

```powershell
git add engine/ui/editor_widgets/project_manager_confirmation_dialog.h engine/ui/editor_widgets/project_manager_confirmation_dialog.cpp engine/ui/editor_widgets/editor_widgets.h engine/ui/editor_widgets/CMakeLists.txt tests/unit/editor_widgets/test_project_manager_widgets.cpp
git commit -m "feat(ui): certify project manager confirmation dialog"
```

**解锁 Unit 24：** GREEN + committed。

### Execution Unit 24 — 建立正式 Widget 视觉矩阵并通过人工门禁 W

**前置条件：** Units 11–23 committed。

**唯一目标：** 在不依赖 app preview renderer 的独立 lab 窗口中同时展示所有正式 widgets/states，
证明提取件本身已达到 oracle；不画整页、不改产品入口。

**Create：**

- `labs/ui/dgui_lab/windows/project_manager_widget_matrix_window.h`
- `labs/ui/dgui_lab/windows/project_manager_widget_matrix_window.cpp`
- `docs/reference/project-manager/widget-matrix.md`
- `docs/reference/project-manager/widget-matrix-wide-dpi100.png`
- `docs/reference/project-manager/widget-matrix-wide-dpi150.png`
- `docs/reference/project-manager/widget-dialogs-wide-dpi100.png`

**Modify：**

- `labs/ui/dgui_lab/CMakeLists.txt` 注册 window；
- `labs/ui/dgui_lab/runtime/dgui_lab_router.cpp` 注册 route；
- `labs/ui/dgui_lab/dgui_lab_app_state.h/.cpp` 只加入 matrix window local demo state。

**内容必须包括：** Navigation 各 tab；三个 density toolbar；project row 五种 seed state；template card
built-in/custom；两种 detail；status；四个 dialog 的 closed/open sample；normal/hover/selected/disabled；
100%/150% scale switch。数据只在 lab，不 include app mock provider。

**验证：**

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja -DDUCT_BUILD_LABS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target dgui_lab
python tools\check_ui_architecture_boundaries.py
python tools\check_include_boundaries.py
git diff --check
```

启动 lab，按 Unit 01 oracle 逐组件对照。**人工门禁 W：** 用户未明确批准“正式 widgets 与 preview
组件一致”时，不得提交 Unit 24，也不得进入数据/model/surface。若发现偏差，只能修改对应既有 Unit
的 owner files；先在本 spec 插入 `Unit 24R<n>`（exact files/tests/commit），经用户确认后执行，禁止把
修复塞进 lab 或后续 surface。

把每个正式 widget/source Unit、展示 cell、状态和 oracle crop写入 `widget-matrix.md`；截图必须来自本
Unit编译出的 lab，不得复用 preview图。

**Allowed Diff：** 上列 6 个 lab files + 4 个 `docs/reference/project-manager/widget-*` artifacts。

**提交（用户批准后）：**

```powershell
git add labs/ui/dgui_lab/windows/project_manager_widget_matrix_window.h labs/ui/dgui_lab/windows/project_manager_widget_matrix_window.cpp labs/ui/dgui_lab/CMakeLists.txt labs/ui/dgui_lab/runtime/dgui_lab_router.cpp labs/ui/dgui_lab/dgui_lab_app_state.h labs/ui/dgui_lab/dgui_lab_app_state.cpp docs/reference/project-manager/widget-matrix.md docs/reference/project-manager/widget-matrix-wide-dpi100.png docs/reference/project-manager/widget-matrix-wide-dpi150.png docs/reference/project-manager/widget-dialogs-wide-dpi100.png
git commit -m "test(ui): add project manager widget visual matrix"
```

**解锁 Unit 25：** user gate W approved + lab build/checkers GREEN + committed。

### Execution Unit 25 — 建立 provider-neutral Catalog View 与 ReferenceMock 数据

**前置条件：** Unit 24 committed；Gate W approved。

**唯一目标：** 将 preview 的 project/template/status fixture 逐字搬到 app-owned mock provider；不创建
mutable UI state，不接 surface，不做 IO。

**Create：**

| Path | 录入内容 |
|---|---|
| `editor-app/app/manager/project_manager_catalog_view.h` | borrowed、provider-neutral project/template/status seed structs；只依赖 standard library与 Unit 04 shared enums，不依赖尚未重写的 surface model，也不出现 Mock/Controller/Index/filesystem 类型 |
| `editor-app/app/manager/project_manager_mock_data.h/.cpp` | owning immutable strings/vectors；`CreateReferenceProjectManagerMockData()` 与 `View()`；Section 8.2 全量 seeds |
| `tests/unit/editor_app/test_project_manager_mock_data.cpp` | exact stable IDs、visible strings、path/meta/tags/includes/order/capabilities/default selections、`isMockFixture=true` |

**Modify：** `editor-app/app/CMakeLists.txt` 注册 production files；
`tests/unit/editor_app/CMakeLists.txt` 新建唯一 target `duct_test_project_manager_mock_data` 注册当前 test。

**RED：** 先写 exact seed tests；预期 missing mock-data header/symbol RED。

**GREEN 顺序：** provider-neutral borrowed structs → immutable owning provider → projects → templates →
status/copy。禁止重新手打一份“近似数据”；每个字段必须可追溯到 Unit 01 ledger/source line。

**验证：**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_project_manager_mock_data
ctest --test-dir build\debug-msvc-ninja -R duct_test_project_manager_mock_data --output-on-failure
python tools\check_include_boundaries.py
git diff --check
```

**Forbidden：** controller/index/settings/filesystem/platform dialog/surface/render path。

**Allowed Diff：** new catalog/mock/test files + app/test CMakeLists。

**提交：**

```powershell
git add editor-app/app/manager/project_manager_catalog_view.h editor-app/app/manager/project_manager_mock_data.h editor-app/app/manager/project_manager_mock_data.cpp editor-app/app/CMakeLists.txt tests/unit/editor_app/test_project_manager_mock_data.cpp tests/unit/editor_app/CMakeLists.txt
git commit -m "test(editor): add project manager reference mock catalog"
```

**解锁 Unit 26：** GREEN + committed。

### Execution Unit 26 — 建立 Project Manager app-owned UI state

**前置条件：** Unit 25 committed。

**唯一目标：** 用 typed enums/stable IDs 表达 preview 的全部交互状态和 modal drafts；不包含 catalog
数据，不执行 external actions。

**Create：**

- `editor-app/app/manager/project_manager_ui_state.h`
- `editor-app/app/manager/project_manager_ui_state.cpp`
- `tests/unit/editor_app/test_project_manager_ui_state.cpp`

**State fields 必须包含：** active tab；project/template selected stable IDs；两套 128-byte search buffers；
sort/filter；project/template scroll Y；narrow drawer；ephemeral favorite overrides；modal kind/phase/target；
260-byte Settings location、128-byte New name、260-byte New location、128-byte Save name、256-byte Save
description，以及与 preview 相同的 select/toggle/checkbox drafts；validation；startup diagnostic；last external
intent diagnostic。不得存 collection index、ImGui popup state、backend pointer。

**APIs：** `CreateReferenceProjectManagerUiState(catalog, initialDiagnostic)`、`ResetModalDraft()`、
`ValidateProjectManagerUiStateStructure(state)`。本 Unit只校验 buffers/enums/modal invariants；selection对
catalog的成员关系由 Unit 27 adapter按固定规则规范化：source collection为空则清空selection，否则
missing/filtered selection选中当前visible集合首项，并在 adapter test中可观察。不得把真正的 provider
load/error当作selection normalization吞掉。

**RED/GREEN：** 先写 exact initial state、fresh draft、cancel discard、invalid ID/buffer/enum、modal transition
tests；预期 missing header。再按 fields → factory → validation → draft reset 实现。

**Modify：** app CMakeLists注册 state production files；test CMakeLists新建
`duct_test_project_manager_ui_state`。

**验证：**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_project_manager_ui_state
ctest --test-dir build\debug-msvc-ninja -R duct_test_project_manager_ui_state --output-on-failure
python tools\check_include_boundaries.py
git diff --check
```

**Allowed Diff：** 新 3 files + 两个 CMakeLists。

**提交：**

```powershell
git add editor-app/app/manager/project_manager_ui_state.h editor-app/app/manager/project_manager_ui_state.cpp editor-app/app/CMakeLists.txt tests/unit/editor_app/test_project_manager_ui_state.cpp tests/unit/editor_app/CMakeLists.txt
git commit -m "feat(editor): define project manager ui state"
```

**解锁 Unit 27：** GREEN + committed。

### Execution Unit 27 — 原子重建 Surface Model、Adapter 与 Composition

**前置条件：** Unit 26 committed。

**为什么本 Unit 必须是一个原子 commit：** 当前 model、adapter 和 surface 使用同一组已存在的 public
type names。把三者拆成三个 build-green commits，必须引入 dual model、临时 alias 或 generic payload
compatibility shim；这些都是本 spec 明确禁止的过渡架构。因此 secondary model 不得擅自拆分本 Unit，
也不得提交中间编译失败状态。

**唯一目标：** 一次性建立 Section 7 最终 borrowed view-model/action contract、provider-neutral
Build/Apply adapter 和 widget-only surface composition；不接产品 render path、不执行 IO。

**Modify：**

| Path | 精确变更 |
|---|---|
| `engine/ui/editor_surfaces/project_manager_surface_model.h/.cpp` | 用最终 Project/Template/Detail/Status/Modal views、`ProjectManagerActionKind/Action/SurfaceResult`、validation 替换旧最小模型；删除 generic `.text` payload |
| `engine/ui/editor_surfaces/project_manager_surface.h/.cpp` | 添加 `ProjectManagerSurfaceFrameDesc`；validate→layout→Navigation/Toolbar/Region rows/cards→Detail→Status→Dialog；无 ImGui |
| `engine/ui/editor_surfaces/project_manager_surface_actions_internal.h/.cpp` | widget result 到 action 的 exhaustive one-to-one mapping |
| `engine/ui/editor_surfaces/CMakeLists.txt` | link `duct_dgui`/`duct_editor_widgets`；production target 移除 `imgui::imgui` direct link |
| `editor-app/app/manager/project_manager_surface_adapter.h/.cpp` | 改为 Section 8.1 provider-neutral Build/Apply seam；header 去掉 controller/index include |
| `tests/unit/editor_surfaces/test_project_manager_surface.cpp` | 完整 model validation、invalid frame/dpi、full draw、三 density、两 tab、empty/search-empty、all dialogs、ordered intents |
| `tests/unit/editor_surfaces/CMakeLists.txt` | test fixture 必要时 PRIVATE link ImGui；production target不受影响 |
| `tests/unit/editor_app/test_project_manager_surface_adapter.cpp` | filter/sort/selection/favorite/modal/action exhaustive tests |

**RED 阶段（一次完成后才写实现）：**

1. 先把 surface tests 改为 final frame/model/action signature。
2. 把 adapter tests 改为 CatalogView + UiState seam。
3. build `duct_test_editor_surfaces duct_test_project_manager_surface_adapter`；预期旧 contract 的 missing
   fields/signatures RED。
4. RED 若来自 unrelated target、link/environment，停止；不得开始 production implementation。

**GREEN 实现顺序（不可调整）：**

1. 最终 model structs/enums + pure validation；
2. adapter storage + Build：clear→validate→filter→stable sort→borrowed views→validate output；
3. Apply reducer：exhaustive action switch，只改 ephemeral UI state或记录 external intent；
4. surface frame validation + pure layout；
5. Projects composition；
6. Templates composition；
7. Status/dialog composition；
8. action aggregation与单帧 dedupe；
9. 删除旧 model fields、旧 adapter controller/index seam和 generic payload；
10. 全仓 `rg` 确认没有 consumer。

**强制行为测试：**

- duplicate/empty stable IDs、multiple selection、bad buffers/enums/tags/icons/modal draft在 draw 前失败；
- project/template search、三 sort、三 filter exact；
- favorite child click不同时发 select/open；
- row double-click固定发 Select→Open；
- modal button+Enter最多一个 confirm；
- external action只记录，不改 mock catalog、不显示 success；
- project/template scroll offset通过专用 result fields回写 UiState，DPI rebuild后由 region
  `initialScrollY`恢复；
- 1,000 projects按 `DguiVirtualList` visible range绘制，100 templates按visible grid rows绘制；
- surface不做 filter/sort/string lowercase/collection copy；
- 759/760/899/900/1159/1160 与 minimum-height边界；
- missing/corrupt/long path/empty/search-empty。

**Source audits：**

```powershell
rg -n "ImGui::|ImDrawList|ImVec|IM_COL32|BeginChild|SameLine|OpenPopup|BeginPopup|U8Color" engine\ui\editor_surfaces
rg -n "project_manager_controller|project_index|filesystem|native_dialog|EditorSettings" editor-app\app\manager\project_manager_surface_adapter.h
rg -n "ProjectManagerAction.*text|detailDrawerOpen\s*=\s*&" engine\ui\editor_surfaces editor-app\app\manager
```

三个命令均应无命中；如果命中属于无关明确字符串，必须在 commit说明逐条解释，不能忽略。

**验证：**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_editor_surfaces duct_test_project_manager_surface_adapter
ctest --test-dir build\debug-msvc-ninja -R "duct_test_editor_surfaces|duct_test_project_manager_surface_adapter" --output-on-failure
python tools\check_ui_architecture_boundaries.py
python tools\check_include_boundaries.py
git diff --check
```

**Allowed Diff：** 上表 8 个路径集合；禁止 render path/bootstrap/preview/controller/index/settings。

**提交：**

```powershell
git add engine/ui/editor_surfaces/project_manager_surface_model.h engine/ui/editor_surfaces/project_manager_surface_model.cpp engine/ui/editor_surfaces/project_manager_surface.h engine/ui/editor_surfaces/project_manager_surface.cpp engine/ui/editor_surfaces/project_manager_surface_actions_internal.h engine/ui/editor_surfaces/project_manager_surface_actions_internal.cpp engine/ui/editor_surfaces/CMakeLists.txt editor-app/app/manager/project_manager_surface_adapter.h editor-app/app/manager/project_manager_surface_adapter.cpp tests/unit/editor_surfaces/test_project_manager_surface.cpp tests/unit/editor_surfaces/CMakeLists.txt tests/unit/editor_app/test_project_manager_surface_adapter.cpp
git commit -m "feat(editor): rebuild project manager ui contract"
```

**解锁 Unit 28：** tests/checkers/audits GREEN + committed。

### Execution Unit 28 — 将正式 Surface 接入默认入口并保留 oracle A/B

**前置条件：** Unit 27 committed。

**唯一目标：** normal no-project path 使用 ReferenceMock + UiState + adapter + formal surface；
`--pm-visual-preview` 暂时保留为只读 oracle A/B。不得删除 preview。

**Modify：**

| Path | 精确变更 |
|---|---|
| `editor-app/app/manager/project_manager_render_path.h/.cpp` | `ProjectManagerRenderPathDesc` 删除 controller-owned `ProjectManagerDesc/ProjectManagerResult*`，只保留 `initialError` 与暂时的 `visualPreview`；Impl owns mock data/ui state/adapter storage；active window content rect构造 frame；normal branch Build→Draw→Apply；preview branch不变 |
| `editor-app/app/bootstrap/editor_app.h/.cpp` | `EditorProjectManagerLaunchDesc` 删除 `indexPath`，`RunProjectManager` 改为 `Result<void>`，删除无真实消费者的 selected-project launch result；normal launch不接 controller/index |
| `editor-app/app/bootstrap/editor_bootstrap.h/.cpp` | Manager branch不再解析 recent-index path，调用 UI-only `RunProjectManager` 后返回；保留 `managerInitialError` 显示；preview flag暂留用于 A/B |
| `editor-app/app/CMakeLists.txt` | 注册 mock/ui files已存在时只确认 link，不删除 preview |
| `tests/unit/editor_app/test_project_manager.cpp` | render desc无 controller/index/result owner；normal path selects ReferenceMock；external intent no IO/success；frame failure visible error |
| `tests/unit/editor_app/test_editor_bootstrap.cpp` | no args→formal mock path；不解析 recent index；flag→oracle path；project-load failure diagnostic仍进入 Manager；不能 silent fallback |

**Implementation order：**

1. 从 formal branch删除 `ProjectManagerController` instance、index load/poll、pending native-dialog state、旧
   action switch和旧 form buffers；controller/dialog utility files本身保持不改。
2. create ReferenceMock、UiState（传入 `initialError`）和adapter storage owners once。
3. per-frame从active ImGui window读取一次content rect，并从现有 display-scale owner读取当前scale，立即
   转换为Duct frame desc；两者都不得在surface/widget中再次查询。
4. Build model → Draw surface → frame draw结束后Apply result。
5. explicit error propagation/visible startup/runtime diagnostic。

禁止在 widget draw期间 Apply；禁止在 model/provider失败时调用旧 surface/preview fallback；formal branch
不得打开native dialog或写index/filesystem/settings。

**Owner audit：**

```powershell
rg -n "ProjectManagerController|ProjectManagerDesc|ProjectManagerResult|BeginOpen|Poll.*Dialog|EditorProjectIndex" editor-app\app\manager\project_manager_render_path.h editor-app\app\manager\project_manager_render_path.cpp
```

预期无命中；preview branch也不需要这些owners。

**验证：**

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_editor duct_test_project_manager duct_test_editor_bootstrap duct_test_editor_surfaces duct_test_project_manager_surface_adapter
ctest --test-dir build\debug-msvc-ninja -R "duct_test_project_manager$|duct_test_editor_bootstrap|duct_test_editor_surfaces|duct_test_project_manager_surface_adapter" --output-on-failure
python tools\check_ui_architecture_boundaries.py
python tools\check_include_boundaries.py
git diff --check
```

同时运行本 Unit 的 Owner audit；结果必须无命中。

**人工门禁 A（提交前）：** 分别启动无参数 formal path 与 `--pm-visual-preview`，逐项 capture Unit 01
矩阵。用户必须明确批准：整体层级、几何、字体基线、控件、卡片、详情、status、四个 modal、三 density
和 100/150% 均一致。发现任何偏差：停止，在 spec 新增 owner-specific `Unit 28R<n>` 并先执行；禁止在
render path 添加覆盖坐标/RGB/DrawList来调图。

**必须保存的 Gate A 证据：** 创建
`docs/reference/project-manager/formal/formal-matrix.md`，逐行记录 oracle basename、formal basename、
backend、window/content size、DPI、approved/pending。Unit 01 的每个 `.png` basename都必须在
`formal/vulkan/` 与 `formal/d3d12/` 下各有一张同名 formal capture；不得只保存“代表图”。

**Allowed Diff：** 上表 files + `docs/reference/project-manager/formal/**`；preview h/cpp/layout/tests零
变化；controller/index/settings implementation零变化。

**提交（Gate A 批准后）：**

```powershell
git add editor-app/app/manager/project_manager_render_path.h editor-app/app/manager/project_manager_render_path.cpp editor-app/app/bootstrap/editor_app.h editor-app/app/bootstrap/editor_app.cpp editor-app/app/bootstrap/editor_bootstrap.h editor-app/app/bootstrap/editor_bootstrap.cpp editor-app/app/CMakeLists.txt tests/unit/editor_app/test_project_manager.cpp tests/unit/editor_app/test_editor_bootstrap.cpp docs/reference/project-manager/formal
git commit -m "feat(editor): route project manager through formal surface"
```

**解锁 Unit 29：** Gate A approved + commands GREEN + committed。

### Execution Unit 29 — 移除 preview 路由并锁定正式默认入口

**前置条件：** Unit 28 committed；Gate A approved。

**唯一目标：** 删除 CLI/launch/render-path 中的 `visualPreview` 选择；无参数 no-project 启动只有一个
正式 Project Manager 路径。preview source 本 Unit 暂留但不可达，供下一 Unit 单纯删除。

**Modify：**

| Path | 精确变更 |
|---|---|
| `editor-app/main.cpp` | 删除 `--pm-visual-preview` 参数解析/help |
| `editor-app/app/bootstrap/editor_bootstrap.h/.cpp` | 删除 preview option/conflict/release-only branches；no project固定 Manager |
| `editor-app/app/bootstrap/editor_app.h/.cpp` | 删除 `visualPreview` launch field/forwarding |
| `editor-app/app/manager/project_manager_render_path.h/.cpp` | 删除 preview include/state/fonts/branch/chrome conditional；64 px正式 chrome 与 formal Draw path唯一 |
| `tests/unit/editor_app/test_editor_bootstrap.cpp` | 删除 `pmVisualPreview` desc/flag成功测试，新增 bootstrap desc无preview mode和normal unique-path tests |
| `tests/unit/editor_app/test_project_manager.cpp` | 断言 render-path desc 无 mode switch，error不 fallback |

**RED：** 先改 tests，预期旧 flag/field仍存在导致 assertion/compile RED。

**GREEN：** 依次从 public CLI→bootstrap→launch desc→render path owner 移除，不留 ignored flag、hidden env
switch、debug define或第二套 draw branch。

**Source audit：**

```powershell
rg -n "pm-visual-preview|visualPreview|DrawProjectManagerVisualPreview|ProjectManagerVisualPreviewState|ProjectManagerVisualPreviewFonts" editor-app --glob "!app/manager/project_manager_visual_preview*"
```

预期无命中。

**验证：** Unit 28 build/test/checkers + source audit；运行
`build\debug-msvc-ninja\editor-app\duct_editor.exe --pm-visual-preview`，预期 main打印 unknown argument并以
code 1退出；再启动无参数 executable，执行最终人工门禁 B：
用户确认默认入口确实是已批准 formal UI、resize/DPI/modal/close均可用。未批准不得提交。

**Allowed Diff：** 上表 files。preview source/CMake entry暂不删除不修改。

**提交（Gate B 批准后）：**

```powershell
git add editor-app/main.cpp editor-app/app/bootstrap/editor_bootstrap.h editor-app/app/bootstrap/editor_bootstrap.cpp editor-app/app/bootstrap/editor_app.h editor-app/app/bootstrap/editor_app.cpp editor-app/app/manager/project_manager_render_path.h editor-app/app/manager/project_manager_render_path.cpp tests/unit/editor_app/test_editor_bootstrap.cpp tests/unit/editor_app/test_project_manager.cpp
git commit -m "refactor(editor): make formal project manager the sole route"
```

**解锁 Unit 30：** Gate B approved + audit/commands GREEN + committed。

### Execution Unit 30 — 删除 fake preview 与旧 preview geometry fixture

**前置条件：** Unit 29 committed；正式 path 唯一且用户批准。

**唯一目标：** 删除已经不可达的第二套页面和专属 geometry fixture；不改正式 widget/surface视觉。

**Delete：**

- `editor-app/app/manager/project_manager_visual_preview.h`
- `editor-app/app/manager/project_manager_visual_preview.cpp`
- `editor-app/app/manager/project_manager_visual_preview_layout.h`
- `editor-app/app/manager/project_manager_visual_preview_layout.cpp`
- `tests/unit/editor_app/test_project_manager_visual_preview_layout.cpp`

**Modify：** `editor-app/app/CMakeLists.txt`、`tests/unit/editor_app/CMakeLists.txt` 仅移除上述 registrations。

**删除前 audit：**

```powershell
rg -n "project_manager_visual_preview|DrawProjectManagerVisualPreview|ResolveProjectManagerVisualPreview" . --glob "!docs/**"
```

除待删文件和 CMake/test registration 外不得有 consumer；否则 STOP。

**验证：** build `duct_editor duct_test_project_manager duct_test_editor_bootstrap
duct_test_project_manager_surface_adapter duct_test_editor_surfaces`、对应 ctest、两 checker、
`git diff --check`；再次 audit 预期零命中。

**Allowed Diff：** 5 deletes + 2 CMakeLists。

**提交：**

```powershell
git add -u editor-app/app/manager/project_manager_visual_preview.h editor-app/app/manager/project_manager_visual_preview.cpp editor-app/app/manager/project_manager_visual_preview_layout.h editor-app/app/manager/project_manager_visual_preview_layout.cpp tests/unit/editor_app/test_project_manager_visual_preview_layout.cpp editor-app/app/CMakeLists.txt tests/unit/editor_app/CMakeLists.txt
git commit -m "refactor(editor): remove project manager visual preview"
```

**解锁 Unit 31：** no non-doc references + GREEN + committed。

### Execution Unit 31 — 删除被替代的旧 PM responsive 与旧 project widgets

**前置条件：** Unit 30 committed。

**唯一目标：** 删除只服务旧 Project Manager composition 的废旧 API/tests；不删除仍有其他产品
consumer 的通用 editor widgets。

`editor-app/app/manager/project_manager_controller.*`、`project_manager_dialogs.*` 及其 tests属于后续真实
业务接入基础，不是旧 renderer；即使本批次正式 UI 暂无 consumer，也明确保留且不得加入本 Unit diff。

**必须先运行 consumer audit：**

```powershell
rg -n "project_manager_responsive|ResolveProjectManagerResponsiveLayout|DuctProjectRow|DuctProjectCard" . --glob "!docs/**" --glob "!engine/ui/editor_widgets/duct_project_*" --glob "!engine/ui/editor_surfaces/project_manager_responsive*"
```

允许命中仅限 registration、aggregate includes 和
`tests/unit/editor_widgets/test_certified_product_widgets.cpp` 中专属 tests。若 labs/产品/其他 test仍有真实
consumer，STOP 并修订 spec；不得删除 API 让 consumer坏掉，也不得留 deprecated wrapper。

**Delete：**

- `engine/ui/editor_surfaces/project_manager_responsive.h/.cpp`
- `engine/ui/editor_widgets/duct_project_card.h/.cpp`
- `engine/ui/editor_widgets/duct_project_widgets.h/.cpp`

**Modify：**

- `engine/ui/editor_surfaces/CMakeLists.txt` 移除 responsive；
- `engine/ui/editor_widgets/CMakeLists.txt` 的所有 source/install lists 移除四个 old widget files；
- `engine/ui/editor_widgets/editor_widgets.h` 移除 old includes；
- `tests/unit/editor_widgets/test_certified_product_widgets.cpp` 只删除 old DuctProjectRow/Card cases；保留
  其他 certified widget tests；
- `tools/check_ui_architecture_boundaries.py` 暂不改规则，留给 Unit 32。

**Icon audit：** 对 Unit 01 ledger 中每个 preview icon role运行 `rg`；只删除明确 preview-only source
icon/manifest role。若没有 preview-only role，本 Unit不改 atlas。若有，STOP 并插入独立 `Unit 31I`，
通过 manifest source修改+atlas generator+check提交，禁止手改 generated files。

**Allowed Diff：** 上列 6 deletes、surface/widget CMakeLists、aggregate header、certified widget test；若
触发 Unit 31I，本 Unit本身仍不得包含 icon/atlas diff。

**验证：** full widget/surface/app build+ctest、两 checker、`git diff --check`、consumer audit零命中。

**提交：**

```powershell
git add -u engine/ui/editor_surfaces/project_manager_responsive.h engine/ui/editor_surfaces/project_manager_responsive.cpp engine/ui/editor_surfaces/CMakeLists.txt engine/ui/editor_widgets/duct_project_card.h engine/ui/editor_widgets/duct_project_card.cpp engine/ui/editor_widgets/duct_project_widgets.h engine/ui/editor_widgets/duct_project_widgets.cpp engine/ui/editor_widgets/CMakeLists.txt engine/ui/editor_widgets/editor_widgets.h tests/unit/editor_widgets/test_certified_product_widgets.cpp
git commit -m "refactor(ui): remove superseded project manager widgets"
```

**解锁 Unit 32：** consumer/icon audit closed + GREEN + committed。

### Execution Unit 32 — 强化 UI architecture checker

**前置条件：** Unit 31 committed。

**唯一目标：** 把此次分层约束变成 CI 自动门禁；不改 production code。

**Modify：**

| Path | 必须新增的规则/测试 |
|---|---|
| `tools/check_ui_architecture_boundaries.py` | editor_surfaces 禁止 direct ImGui include/call、DrawList/ImVec/BeginChild/SameLine/popup/RGB；widget public headers禁止 ImGui types；production禁止 include labs/preview；app mock provider禁止下沉 engine UI |
| `tools/tests/test_check_ui_architecture_boundaries.py` | 每条规则至少一个 reject fixture + one valid private-widget/surface-composition fixture；移除只针对旧 `DuctProjectRow` 的过时 wording |

**RED：** 先只加 Python tests，运行指定 pytest，预期新 forbidden fixtures未被拒绝。

**GREEN：** 扩展 checker；不得用文件名白名单放过当前代码，不得扫描 docs/generated/third-party造成
false positive；错误信息必须包含 layer、file、symbol/pattern、owner guidance。

**验证：**

```powershell
python -m pytest tools\tests\test_check_ui_architecture_boundaries.py -q
python tools\check_ui_architecture_boundaries.py
python tools\check_include_boundaries.py
python -m pytest tools\tests tools\build_test\tests -q
git diff --check
```

**Allowed Diff：** 上表 2 files。

**提交：**

```powershell
git add tools/check_ui_architecture_boundaries.py tools/tests/test_check_ui_architecture_boundaries.py
git commit -m "test(ui): enforce project manager ui boundaries"
```

**解锁 Unit 33：** checker tests/full tool tests GREEN + committed。

### Execution Unit 33 — 同步架构文档与 ArchMap

**前置条件：** Unit 32 committed；代码路径稳定。

**唯一目标：** 只记录已实现事实，删除“旧 surface/preview仍为当前产品”的错误叙述；不改代码。

**Read first：** `docs/README.md`、四份目标 architecture docs、当前 generated ArchMap；逐条以 source/CMake/
tests核实，不复制本 plan 的未来叙事。

**Create：** `docs/architecture/04-editor/editor-surfaces.md`，front matter声明真实
`duct_editor_surfaces` target、layer、depends_on、standards、owner；正文按职责→依赖→模块→接口→设计决策。

**Modify：**

- `docs/architecture/04-editor/dgui.md`：forms/scopes/modal contracts、private ImGui boundary；
- `docs/architecture/04-editor/editor-widgets.md`：正式 PM widget清单、DrawList private rule、删除 old API说明；
- `docs/architecture/05-infrastructure/editor-app.md`：ReferenceMock owner、adapter/reducer、single route、external
  intents unsupported/no success；
- `docs/architecture/CODEBASE_REALITY.md`：准确说明 UI已正式迁移但真实 project/template/settings actions仍未接入；
- generated `MAP.md`/`architecture.json`/`module-registry.md` 只由 generator产生。

**Forbidden wording：** production docs中不得出现 PM1/PM2/PM3/Batch、preview仍为入口、fake business已
实现、Template Catalog/Settings persistence已存在。

**验证：**

```powershell
python -m archmap.cli check
python -m archmap.cli generate
python -m archmap.cli check --generated
python -m pytest tools\archmap\tests -q
git diff --check
```

**Allowed Diff：** 上述 5 authored docs + generator实际更新的3份 generated outputs；任何其他 generated
变化都要解释并确认由本 front matter引起。

**提交：**

```powershell
git add docs/architecture/04-editor/dgui.md docs/architecture/04-editor/editor-widgets.md docs/architecture/04-editor/editor-surfaces.md docs/architecture/05-infrastructure/editor-app.md docs/architecture/CODEBASE_REALITY.md docs/architecture/MAP.md docs/architecture/architecture.json docs/architecture/05-infrastructure/module-registry.md
git commit -m "docs(editor): document project manager ui architecture"
```

**解锁 Unit 34：** ArchMap/tool checks GREEN + committed。

### Execution Unit 34 — 最终全量验证与完成判定（不提交功能代码）

**前置条件：** Units 00–33 全部 committed；Gates O/W/A/B均有用户批准记录；无开放 remediation Unit。

**唯一目标：** 用 clean HEAD 验证完成定义；失败只报告并创建新的 remediation Unit，不 amend历史 commit。

**按顺序执行：**

```powershell
git status --short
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
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --test-dir build\debug-msvc-ninja --output-on-failure -LE benchmark
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

然后在 Vulkan 与 D3D12 下重跑 Section 14 人工矩阵：1360×980、三 density、100/150%、两 tabs、
empty/search-empty、五 project states、built-in/custom template、四 dialogs、resize/minimize/maximize/restore/
跨显示器、DPI rebuild。只允许动态时间/机器路径文本差异；本计划 mock seed本身是固定字符串，不属于
动态差异。

**最终 audits：**

```powershell
rg -n "pm-visual-preview|ProjectManagerVisualPreview|DuctProjectRow|DuctProjectCard|project_manager_responsive" . --glob "!docs/archive/**" --glob "!docs/plans/**" --glob "!docs/reference/**"
rg -n "ImGui::|ImDrawList|ImVec|IM_COL32|BeginChild|SameLine|OpenPopup|BeginPopup" engine\ui\editor_surfaces
rg -n "PM1|PM2|PM3|Batch [0-9]" engine editor-app tools --glob "*.h" --glob "*.cpp" --glob "*.py"
```

均应无非历史/测试fixture命中。`git status --short` 最终必须只显示执行前用户已有且未归入本计划的
修改；ArchMap generate不得留下未提交 diff。

**Allowed Diff：** 空。Unit 34不改源码、docs、screenshots或generated outputs；任何验证产生的diff都
先恢复到已提交generator结果或转为新的 remediation Unit，不得在本 Unit直接提交。

**完成声明必须同时包含：** 每个 Unit commit hash、四个人工 gate批准证据、所有命令结果、双后端
截图矩阵路径、明确说明真实 IO actions仍未实现且不会显示成功。缺任何一项不得声称完成。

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
- two rows/cards with identical visible names but different stable IDs do not collide；
- UTF-8 display name、very long Windows path、very long POSIX path 和 empty optional metadata；
- 1,000-row deterministic fixture only emits/draws the visible virtual-list range；
- widget draw loop 不复制完整 project/template collections，不上传 texture，不重建 font/atlas。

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
- tab/selection/search/sort/filter persistence；
- fresh modal drafts；
- unsupported external intent 不产生 success claim；
- existing real controller/index tests continue to pass without entering the formal UI path；
- mock adapter satisfies the complete provider-neutral surface model contract；
- preview CLI removal/bootstrap behavior.
- invalid `--project` load returns to formal mock Manager with the original `managerInitialError`
  visible as an error banner；不得 silent discard diagnostic。

### 12.5 DPI/lifetime

- OS/display DPI change 触发现有的 safe UI teardown/reinitialize path；本计划不新增 user-configurable UI
  scale；
- app UI state survives rebuild;
- old borrowed draw context 不会被复用；
- old font/icon/context pointers 不会被保留；
- rebuild 后的 first frame 一致地解析 new metrics。

### 12.6 性能与资源边界

- 1,000 mock projects、100 mock templates 的 stress fixture 下只提交 visible rows/cards；
- no per-frame font/icon/effect texture upload；
- no per-frame backend reinitialize or device `WaitIdle()`；
- no one-allocation-per-widget-item string copy；adapter-owned storage may rebuild once per frame；
- Project Manager 使用现有 `kProductSurfaceBudget`/DGUI frame stats 记录 draw commands、vertices、
  indices 和 texture switches；超预算必须形成可见 test/diagnostic，不得 silent quality downgrade；
- DPI rebuild 是允许的 teardown/reinitialize 点，但必须发生在 active ImGui frame 之外。

## 13. 自动化验证命令

在相关 Unit 后运行；完成前运行完整列表。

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
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_imgui_theme duct_test_dgui duct_test_editor_widgets duct_test_editor_surfaces duct_test_project_manager_mock_data duct_test_project_manager_ui_state duct_test_project_manager duct_test_project_manager_surface_adapter duct_test_editor_bootstrap dgui_lab duct_editor
ctest --test-dir build\debug-msvc-ninja -R "duct_test_imgui_theme|duct_test_dgui|duct_test_editor_widgets|duct_test_editor_surfaces|duct_test_project_manager_mock_data|duct_test_project_manager_ui_state|duct_test_project_manager$|duct_test_project_manager_surface_adapter|duct_test_editor_bootstrap" --output-on-failure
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
- 验证 64 px custom chrome 中 Duct logo、Project Manager title、drag region、minimize、maximize/
  restore、close、double-click maximize 和 Win32 hit-test；不得在 page/widget 中复制 chrome。
- 验证 resize 后 selected IDs、search/filter/sort、scroll position、modal phase/draft 和 drawer state
  不因 DPI/runtime rebuild 被重置。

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

Gates O、W、A 与 B 必须分别获得用户明确批准。缺少任一批准时，执行状态只能写
“awaiting visual approval”，不得写 complete；Gate A/B 未批准时不得删除 oracle/preview。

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
16. surface 是否绕过 frame desc，直接查询 ImGui window/cursor/content region？
17. 是否仍有 preview palette RGB 未进入 Section 9.2 指定 Tool token，或被近似颜色替代？
18. surface/widget 是否执行了本应属于 app adapter 的 search/filter/sort？
19. 是否在用户批准前删除了 preview 或宣称视觉通过？
20. 是否为了“顺手保留功能”接入了 controller/index 或新增 real data mode？

对问题 1–12、16–20 中任何一项回答“是”，都是阻塞性缺陷，除非本规范明确允许。

## 16. 停止条件

出现以下情况时，停止实现并报告，不得猜测：

- 视觉一致性似乎要求在公共头文件或 surface 中使用 ImGui/DrawList 类型；
- 预览算法无法在不改变可见输出的情况下拆分，且没有明确的所有者边界；
- 提议的 DGUI 重写会破坏无关的产品消费者，并且迁移范围尚未明确；
- 无法从基线复现 oracle screenshots；
- reference geometry 与当前 PM1 tests 发生冲突；
- 某个控件需要一个不存在的 theme/icon/font role，且正确的 semantic role 存在歧义；
- normal no-project bootstrap 无法在不加载 real index/controller 的情况下显式构造 ReferenceMock；
- 保留现有 real action 将要求臆造 Rename、Duplicate、Template Catalog、Settings schema、update、
   localization 或其他不在范围内的语义；
- DPI rebuild 留下过期的 font/icon/context pointers；
- Windows-specific fixes 要求在没有证据的情况下改变 Linux/SDL 共享行为；
- 某个 failure 正通过 mock fallback、silent clamp、empty success 或 default glyph 被隐藏；
- formal surface 在阻塞性 checkpoint 上与 oracle 存在可见差异；
- 清理工作将删除唯一剩余的 real controller/index path。
- render path 无法向 surface 提供 finite absolute content rect，迫使 surface 查询 ImGui；
- Tool palette role 会改变 unrelated Workbench existing-role values，而不是新增独立 semantic roles；
- search/filter/sort 需要 surface 持有 mutable collection/business state；
- Gate O、W、A 或 B 尚未获得用户明确视觉批准；
- executor 认为必须接入 ProjectIndex/controller 才能完成本 UI batch。

## 17. Commit 状态机索引

本节只做 Section 11 的索引，不赋予执行者合并、改名或重排权限。Unit 00 与 Unit 34 是无提交验证点；
其余每个 Unit 恰好一个 commit。唯一较大的 Unit 27 是为了避免 dual-contract/compatibility shim 的
原子垂直切换，理由已经写在该 Unit 中，不能再拆。

| Unit | Commit |
|---:|---|
| 01 | `test(editor): freeze project manager visual oracle` |
| 02 | `feat(ui): add project manager grade graphite tokens` |
| 03 | `feat(ui): map graphite tool roles into dgui` |
| 04 | `feat(ui): define project manager visual metrics` |
| 05 | `test(ui): migrate project manager geometry contract` |
| 06 | `feat(ui): add balanced dgui region scopes` |
| 07 | `feat(ui): add dgui text and form primitives` |
| 08 | `feat(ui): add stable dgui select primitive` |
| 09 | `feat(ui): add dgui boolean form primitives` |
| 10 | `refactor(ui): extract project manager draw kernel` |
| 11 | `feat(ui): certify project manager navigation` |
| 12 | `feat(ui): certify project manager toolbars` |
| 13 | `feat(ui): certify project manager project row` |
| 14 | `feat(ui): certify project manager template card` |
| 15 | `feat(ui): certify project manager project detail` |
| 16 | `feat(ui): certify project manager template detail` |
| 17 | `feat(ui): certify project manager status bar` |
| 18 | `feat(ui): add balanced dgui modal scope` |
| 19 | `feat(ui): certify project manager dialog frame` |
| 20 | `feat(ui): certify project manager settings dialog` |
| 21 | `feat(ui): certify project manager new project dialog` |
| 22 | `feat(ui): certify project manager save template dialog` |
| 23 | `feat(ui): certify project manager confirmation dialog` |
| 24 | `test(ui): add project manager widget visual matrix` |
| 25 | `test(editor): add project manager reference mock catalog` |
| 26 | `feat(editor): define project manager ui state` |
| 27 | `feat(editor): rebuild project manager ui contract` |
| 28 | `feat(editor): route project manager through formal surface` |
| 29 | `refactor(editor): make formal project manager the sole route` |
| 30 | `refactor(editor): remove project manager visual preview` |
| 31 | `refactor(ui): remove superseded project manager widgets` |
| 32 | `test(ui): enforce project manager ui boundaries` |
| 33 | `docs(editor): document project manager ui architecture` |

每次提交后把实际 hash 写入执行记录。hash、Unit规定的GREEN证据、Allowed Diff和所需人工批准四项缺一，
下一 Unit保持 `LOCKED`。不得 amend已经解锁后续 Unit的历史提交；修复必须在本 spec中追加有owner、
files、RED/GREEN、commit的 `Unit <n>R<m>`。

## 18. 完成定义（Definition of Done）

只有在以下条件全部满足时，本批次才算完成：

- 普通 Project Manager 入口显示已批准的预览构成。
- normal no-project bootstrap 直接构造并消费 `ReferenceMock`，不存在 real-load-then-fallback 分支。
- surface model/adapter contract 不依赖 mock concrete types，但本 batch 不接线 real-index adapter。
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
- 用户分别批准 oracle（Gate O）、正式 widgets（Gate W）、formal A/B（Gate A）和唯一默认入口
  （Gate B）四个人工视觉停止点。

只有满足这些条件后，后续批次才可以在不重新设计 UI 的情况下，用真实的 ProjectIndex、Template Catalog、Settings 和生命周期操作实现替换 mock adapters。
