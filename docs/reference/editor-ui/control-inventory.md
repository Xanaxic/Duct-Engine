# Editor UI 控件语义盘点

> 本文是代码现状审计，不是视觉规范。视觉与交互裁决只来自
> [控件目录](control-catalog.md)；目录当前只裁定了普通下拉选择、Debug Configuration
> 特例、临时 Settings 入口、Asset Browser Filter 入口、动作角色/操作后果与按区域登记的视觉族，
> 以及 Project Manager operation feedback 关闭行为，其余视觉仍未裁定。

## 1. 审计基线与口径

| 项 | 值 |
|---|---|
| 分支 | `codex/editor-ui-preview` |
| 任务基线 | `9a2b5aeb0763b8666238a44261a83823d415bb89` |
| 审计日期 | 2026-08-10 |
| 生产范围 | `editor-app/app/**`、`engine/ui/dgui/**`、`engine/ui/editor_widgets/**`、`engine/ui/editor_surfaces/**` |
| 排除范围 | `tests/**`、`labs/**`、`build/**`、vendored ImGui |
| 实例粒度 | 一处定义和一处调用分别成行；循环/数据驱动调用按“一个调用点产生的一组同构运行时实例”记一行，不按运行时数据条数展开 |
| 颜色记法 | “token”表示经 `UiColorRole`、DGUI role 或由其解析出的 surface style；“内联”表示局部颜色构造、packed literal 或局部透明度包装 |

任务锁定的“反馈与空状态”组合项在审计表中拆成“反馈”和“空状态 / 不可用 / 加载”两个子类，因此主清单为 20 个编号类别；该拆分只用于实例归档，没有增加视觉语义或裁决。

生产调用链为：Project Manager / Editor 产品入口 → `editor_surfaces` 产品表面 →
`editor_widgets` 复合控件 → `dgui` 原语。主题角色的 DGUI 映射见
[dgui_style.cpp](../../../engine/ui/dgui/dgui_style.cpp#L65)，Editor 产品 palette 映射见
[editor_product_surface.cpp](../../../editor-app/app/product/editor_product_surface.cpp#L215)，
Project Manager palette 映射见
[project_manager_surface_style.cpp](../../../engine/ui/editor_surfaces/project_manager_surface_style.cpp#L26)。

## 2. 生产控件清单

### 2.1 下拉选择（select / dropdown）

| 类型 | 层级 | 位置 | 视觉描述（尺寸 / 圆角 / 颜色来源） | 颜色 | 交互行为 | 备注 |
|---|---|---|---|---|---|---|
| 定义 | dgui | [SelectOption](../../../engine/ui/dgui/dgui_controls.cpp#L1348) | ImGui selectable 行；尺寸由 popup 内容决定；DGUI popup preset | token | 单击返回 selected | 只有选项行，没有完整 select trigger 封装 |
| 定义 | editor_widgets | [DuctSelect](../../../engine/ui/editor_widgets/duct_select.cpp#L184) / [公开契约](../../../engine/ui/editor_widgets/duct_select.h#L14) | 普通紧凑 trigger、chevron、统一 popup 与 option row | token | 打开/取消不提交；选择后只返回一次稳定 option identity | 不持有产品当前值；调用方持有 model 并生成 typed intent |
| 适配 | Project Manager | [DrawProjectManagerSelect](../../../engine/ui/editor_surfaces/project_manager_surface_controls.cpp#L384) | PM 尺寸与布局适配到 DuctSelect | token | 将稳定 identity 映射回 PM index | 不再拥有独立 popup/option 绘制路径 |
| 调用 | Project Manager | [项目排序](../../../engine/ui/editor_surfaces/project_manager_surface_controls_projects.cpp#L212) / [Settings 选择项](../../../engine/ui/editor_surfaces/project_manager_surface_shared.cpp#L376) | 消费 PM 的 DuctSelect 适配层 | token | 打开浮层并提交选择 | 两处共享普通 select 语言 |
| 调用 | Editor global toolbar | [Debug 配置 trigger](../../../engine/ui/editor_surfaces/editor_global_toolbar_surface.cpp#L441) / [popup](../../../engine/ui/editor_surfaces/editor_global_toolbar_surface.cpp#L506) | 137×26 级别 toolbar trigger；popup 内手绘 row、选中底色与左侧 rail | token + 内联 | 打开浮层；选择 Debug / Development / Release | 局部手绘，不调用 SelectOption |
| 调用 | Editor global toolbar | [Settings trigger](../../../engine/ui/editor_surfaces/editor_global_toolbar_surface.cpp#L587) / [临时 UI Scale popup](../../../engine/ui/editor_surfaces/editor_global_toolbar_surface.cpp#L617) | Settings 齿轮 trigger；popup 内显示 Auto / 100% / 125% / 150% | token + 内联透明度 | 打开临时 Settings 浮层并切换 scale choice | catalog 登记的临时特例，不是普通 select |
| 调用 | Editor Asset Browser | [Filter trigger](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L533) / [Filter menu](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L980) | filter 图标表达 active；canvas 菜单绘制选中/hover 行 | token + 内联透明度 | 选择过滤项；All assets 清除过滤 | catalog 登记的命令型特例，不是普通 select |
| 调用 | Editor Asset Browser | [Sort](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L546) | DuctSelect 普通 trigger 与 popup | token | 按稳定 identity 提交 Name / Type | 已从 Asset Browser 内联菜单体系移出 |
| 调用 | Editor Console | [Context](../../../engine/ui/editor_surfaces/editor_console_surface.cpp#L290) | 126×26 DuctSelect | token | 打开 popup 后按稳定 context id 提交 | 不再点击循环 |
| 调用 | Editor Output Log | [Channel](../../../engine/ui/editor_surfaces/editor_output_log_surface.cpp#L394) | 118×26 DuctSelect | token | 打开 popup 后按稳定 channel id 提交 | 不再点击循环 |
| 定义 | Editor Inspector | [DrawDropdownField](../../../engine/ui/editor_surfaces/editor_inspector_surface.cpp#L245) | inset field、线绘 chevron | token + 内联透明度 | 只绘制，无命中 | surface 局部 helper |
| 调用 | Editor Inspector | [asset property](../../../engine/ui/editor_surfaces/editor_inspector_surface.cpp#L451) | asset thumbnail 右侧 field + chevron | token | 纯显示 | 不打开浮层 |
| 调用 | Editor Inspector | [enum row](../../../engine/ui/editor_surfaces/editor_inspector_surface.cpp#L689) | property field 内 DuctSelect | token | 按稳定 option identity 提交 enum edit intent | 不再点击循环 |
| 调用 | Editor Inspector | [identity status](../../../engine/ui/editor_surfaces/editor_inspector_surface.cpp#L899) | identity header 右侧紧凑 field + chevron | token | 纯显示 | 不打开浮层 |
| 调用 | Editor Context Toolbar | [Grid Size](../../../engine/ui/editor_surfaces/editor_context_toolbar_surface.cpp#L547) / [Angle Step](../../../engine/ui/editor_surfaces/editor_context_toolbar_surface.cpp#L587) | toolbar 内紧凑 DuctSelect | token | 按稳定 identity 生成 scene control intent | backend 未接通时继续走显式错误路径 |
| 适配/调用 | Editor Context Deck | [choice row 适配](../../../engine/ui/editor_surfaces/editor_scene_context_deck_surface.cpp#L530) / [Selection Scope](../../../engine/ui/editor_surfaces/editor_scene_context_deck_surface.cpp#L647) / [其他 choices](../../../engine/ui/editor_surfaces/editor_scene_context_deck_surface.cpp#L763) | label + DuctSelect field | token | popup 提交稳定 identity 后生成 typed choice intent | backend 未接通时继续走显式错误路径；打开/取消不发 intent |
| 定义 | Materials workspace | [DrawDropDownField](../../../engine/ui/editor_surfaces/editor_material_workspace_surface.cpp#L289) | inset field + chevron | token + 内联透明度 | 只绘制 | surface 局部 helper |
| 调用 | Materials workspace | [Domain](../../../engine/ui/editor_surfaces/editor_material_workspace_surface.cpp#L459) | deck field + chevron | token | 无 HitTarget | 纯显示 |
| 调用 | Materials workspace | [Blend](../../../engine/ui/editor_surfaces/editor_material_workspace_surface.cpp#L471) | deck field + chevron | token | 无 HitTarget | 纯显示 |
| 调用 | Materials workspace | [Node Type](../../../engine/ui/editor_surfaces/editor_material_workspace_surface.cpp#L865) | inspector field + chevron | token | 无 HitTarget | 纯显示 |
| 定义 | Animation workspace | [DrawDropDownField](../../../engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp#L304) | inset field + chevron | token + 内联透明度 | 只绘制 | surface 局部 helper |
| 调用 | Animation workspace | [Clip](../../../engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp#L449) | deck field + chevron | token | 无 HitTarget | 纯显示 |
| 调用 | Animation workspace | [Rig](../../../engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp#L461) | deck field + chevron | token | 无 HitTarget | 纯显示 |
| 调用 | Animation workspace | [Interpolation](../../../engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp#L521) | deck field + chevron | token | 无 HitTarget | 纯显示 |
| 调用 | Animation workspace | [Key Inspector Interpolation](../../../engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp#L1024) | inspector field + chevron | token | 无 HitTarget | 纯显示 |
| 定义 | Profiler workspace | [DrawDropDownField](../../../engine/ui/editor_surfaces/editor_profiler_workspace_surface.cpp#L281) | inset field + chevron | token + 内联透明度 | 只绘制 | surface 局部 helper |
| 调用 | Profiler workspace | [Target](../../../engine/ui/editor_surfaces/editor_profiler_workspace_surface.cpp#L441) | deck field + chevron | token | 无 HitTarget | 纯显示 |
| 调用 | Profiler workspace | [Window](../../../engine/ui/editor_surfaces/editor_profiler_workspace_surface.cpp#L453) | deck field + chevron | token | 无 HitTarget | 纯显示 |
| 调用 | Editor 主 chrome | [Project trigger](../../../editor-app/app/product/editor_product_surface.cpp#L939) / [绘制](../../../editor-app/app/product/editor_product_surface.cpp#L960) | project 图标、项目名、chevron、hover surface | token + 内联透明度 | 有 HitTarget 和 hover；pressed 没有动作分支 | 视觉为下拉，行为未接入 |

### 2.2 弹出菜单（popup / context menu）

| 类型 | 层级 | 位置 | 视觉描述 | 颜色 | 交互行为 | 备注 |
|---|---|---|---|---|---|---|
| 定义 | dgui | [DguiPopupScope::Begin](../../../engine/ui/dgui/dgui_controls.cpp#L819) | 原生 popup window，popup preset 决定 padding、圆角、背景 | token | 生命周期由 RAII scope 管理 | 非 modal |
| 定义 | dgui | [MenuItem](../../../engine/ui/dgui/dgui_controls.cpp#L1240) | 原生 menu item，含 selected / disabled | token | 单击返回 pressed | DguiMenuScope / MenuBarScope 同文件定义 |
| 调用 | Global toolbar | [Debug popup](../../../engine/ui/editor_surfaces/editor_global_toolbar_surface.cpp#L506) | DguiPopupScope 外壳 + canvas 手绘行 | token + 内联 | 选择配置后关闭 | 与 UI Scale 是同一局部体系 |
| 调用 | Global toolbar | [UI Scale popup](../../../engine/ui/editor_surfaces/editor_global_toolbar_surface.cpp#L641) | DguiPopupScope 外壳 + canvas 手绘行 | token + 内联透明度 | 选择 scale 后关闭 | 同上 |
| 定义/调用 | editor_widgets | [DuctSelect popup](../../../engine/ui/editor_widgets/duct_select.cpp#L184) | DguiPopupScope + SelectOption；普通 select 统一入口 | token | 选择一次稳定 identity 后关闭 | PM、Asset Sort、Console、Output、Inspector、Context Toolbar/Deck 共同消费 |
| 调用 | Workspace tabs | [tab context popup](../../../engine/ui/editor_widgets/duct_workspace_tab_strip.cpp#L422) | DguiPopupScope + MenuItem | token | Move / Return / Close 等 context action | 生产调用在 workspace host |
| 调用 | Asset Browser | [Add menu](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L353) | DuctButton toolbar trigger + DguiPopupScope 命令菜单（CommandMenuPopup preset + MenuItem，与 Editor `Window` 菜单同一文法） | token | 提交一次 typed action intent 后由 popup 自身关闭；trigger toggle 走 popup 外点关闭 | 无当前选中值；不是 select；开合状态由 native popup 拥有 |
| 调用 | Asset Browser | [Filter menu](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L980) | canvas 直接在 pane 内绘制 popup-like surface | token + 内联透明度 | 选择 Filter 后关闭；与 Add 互斥（Add 打开时先提交 SetOpenMenu{None}） | Sort 已迁至 DuctSelect；Filter 是目录独立“命令型 Filter”条目，仍为 surface 手绘，不使用 DguiPopupScope |

### 2.3 模态对话框

| 类型 | 层级 | 位置 | 视觉描述 | 颜色 | 交互行为 | 备注 |
|---|---|---|---|---|---|---|
| 定义 | dgui | [DguiPopupScope::BeginModal](../../../engine/ui/dgui/dgui_controls.cpp#L866) | 原生 modal window 与 dim background | token | modal 焦点与关闭生命周期 | 只提供容器 |
| 定义 | editor_widgets | [DuctModalSurface](../../../engine/ui/editor_widgets/duct_feedback.cpp#L294) | 标题、正文、可选详情；动作区消费 DuctDialogButtonRow | token | 任意有序 Primary / Secondary 角色与 Normal / destructive 后果；默认焦点 | MessageModal 复合内容；Utility 不进入 dialog row |
| 定义 | editor_widgets | [DuctStructuredModal](../../../engine/ui/editor_widgets/duct_structured_modal.cpp#L132) | header/body/footer 与可选 sidebar/inset；header 小型安静关闭钮 | token | 返回 Utility + Normal 关闭 intent；popup 生命周期、Esc/Enter 与事务由产品持有 | PM 结构化 modal 复合 shell |
| 调用 | Editor | [Unsaved Changes](../../../editor-app/app/workbench/document/editor_pending_close_surface.cpp#L68) | BeginModal + DuctModalSurface | token | Save / Discard / Cancel | 生产关闭保护 |
| 调用 | Project Manager | [Settings](../../../engine/ui/editor_surfaces/project_manager_surface_settings.cpp#L73) | BeginModal + DuctStructuredModal + PM 设置内容 | token | 设置选择、toggle、关闭 | 结构 shell 已提升；产品状态与事务不变 |
| 调用 | Project Manager | [New Project](../../../engine/ui/editor_surfaces/project_manager_surface_new_project.cpp#L93) | BeginModal + DuctStructuredModal + PM 表单 | token | 输入、创建、取消；Enter/Esc 保持 | 消费统一结构 shell |
| 调用 | Project Manager | [Save Template](../../../engine/ui/editor_surfaces/project_manager_surface_save_template.cpp#L78) | BeginModal + DuctStructuredModal + PM 表单/checkbox | token | 保存、取消；Enter/Esc 保持 | 消费统一结构 shell |
| 调用 | Project Manager | [Confirmation](../../../engine/ui/editor_surfaces/project_manager_surface_confirmation.cpp#L156) | BeginModal + DuctStructuredModal + Destructive Commit 最终动作 | token | 确认、取消；关闭事务保持 | 消费统一结构 shell；footer 保留原实心红视觉 |
| 调用 | Project Manager | [Feedback / startup error](../../../engine/ui/editor_surfaces/project_manager_surface_feedback.cpp#L78) | BeginModal + DuctStructuredModal + 可滚动详情 | token | Dismiss / recovery / 关闭 | 消费统一结构 shell |

### 2.4 关闭按钮 / 窗口 chrome 操作钮

| 类型 | 层级 | 位置 | 视觉描述 | 颜色 | 交互行为 | 备注 |
|---|---|---|---|---|---|---|
| 定义 | editor_widgets | [DuctWindowChromeButton](../../../engine/ui/editor_widgets/duct_window_chrome.cpp) / [DuctWindowChrome](../../../engine/ui/editor_widgets/duct_window_chrome.cpp) / [按钮条](../../../engine/ui/editor_widgets/duct_window_chrome.cpp) | 窄 canvas control recipe；按 ProjectManager / MainWindow / SecondaryWindow 保留各自 rest、hover、divider、icon/text 语义；主窗口 minimize / maximize / close | token | 返回窗口 action；支持产品级 interaction disabled | §2.1 显式 `DguiRect`；PM / 主 Chrome 消费；产品 title/drag/behavior 不下沉 |
| 调用 | Project Manager | [主窗口按钮条](../../../editor-app/app/manager/project_manager_surface_route.cpp#L465) | 复用 DuctWindowChromeButtonStrip | token | 路由到平台窗口动作 | PM 自身 logo/title 仍由 surface 绘制 |
| 定义 | editor_widgets | [DuctSecondaryWindowChrome](../../../engine/ui/editor_widgets/duct_secondary_window_chrome.cpp#L106) | 辅助 workspace/tool window 标题、Return All、min/max/close；绘制 API 使用 `DguiContext + DguiCanvas + Desc` | token | 返回辅助窗口 action | workspace 与 tool 两种 kind；布局 owner 仍是 `BuildDuctSecondaryWindowChromeLayout` |
| 调用 | Editor | [辅助窗口动作路由](../../../editor-app/app/workspace/editor_window_host_runtime.cpp#L183) | 消费 secondary chrome hit rect/action | 不绘色 | 最小化、最大化、返回、关闭 | 产品窗口 runtime |
| 调用 | Editor 主 chrome | [DrawProductChrome](../../../editor-app/app/product/editor_product_surface.cpp) | 产品 surface 组合 brand/menu/document/project，并调用 `DuctWindowChromeButton(MainWindow)` 绘制 min/max/close | token | shared button 返回 pressed，产品映射为 `ProductWindowAction` | 产品继续拥有 title/drag/window behavior，不再并行实现窗口按钮 |
| 调用 | Editor 产品 | [ProductChrome call](../../../editor-app/app/product/editor_product_surface.cpp) | 主窗口顶部 chrome | token | 消费 ProductWindowAction | 产品 draw path |
| 定义/调用 | editor_widgets / Project Manager modal | [DuctStructuredModal header close](../../../engine/ui/editor_widgets/duct_structured_modal.cpp#L173) | 小型安静 X 图标，静止无常驻皮肤，hover 中性提亮 | token | Utility + Normal；返回关闭 intent，由 PM 五个 modal 处理关闭事务 | 不属于窗口 chrome |
| 定义 | dgui dock | [native dock tab close geometry](../../../engine/ui/dgui/dgui_dock_runtime.cpp#L119) | 读取 ImGui dock tab 原生 close/button 几何 | native mapping | 提供 tab chrome 几何 | runtime 局部 helper |
| 调用 | dgui dock | [BeginPane](../../../engine/ui/dgui/dgui_dock_runtime.cpp#L967) | ImGui dock tab 原生 close/button 区，附加自绘 tab icon | token / native mapping | 关闭 pane、tab press | 产品 BeginPane 调用另见 [1333](../../../editor-app/app/product/editor_product_surface.cpp#L1333) |

### 2.5 工具栏按钮（图标 / 图标+文字）

| 类型 | 层级 | 位置 | 视觉描述 | 颜色 | 交互行为 | 备注 |
|---|---|---|---|---|---|---|
| 定义 | editor_widgets | [DuctToolbar / DuctToolbarItem](../../../engine/ui/editor_widgets/duct_toolbar.cpp) | canvas Toolbar chrome、Global icon command / debug session、Context text / icon / selected state / segmented group | token + 已登记 Global 静态 icon 色 | 返回本帧 interaction，不拥有产品 selected 或 intent | Asset、Console/Output、Global、Context 已消费；不是 Tab / Select special / Command Menu |
| 定义 | editor_widgets | [DuctToolRail](../../../engine/ui/editor_widgets/duct_tool_rail.cpp#L217) | 竖向方形图标按钮、selected stripe、auxiliary button | token + 调用方透明度 | 单击选择工具，hover 生成 tooltip | 统一 rail 复合控件 |
| 调用 | Scene Toolbox | [tool rail](../../../engine/ui/editor_surfaces/editor_toolbox_pane_surface.cpp#L200) | Select/Move/Rotate/Scale/Transform/Pivot/Create | token + 内联透明度 | 选择 tool；底部折叠/展开辅助按钮 | 生产调用 |
| 调用 | Materials | [tool rail](../../../engine/ui/editor_surfaces/editor_material_workspace_surface.cpp#L934) | workspace 左 rail | token + 内联透明度/白 tint | 选择 material tool | placeholder workspace |
| 调用 | Animation | [tool rail](../../../engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp#L1092) | workspace 左 rail | token + 内联透明度/白 tint | 选择 animation tool | placeholder workspace |
| 调用 | Profiler | [tool rail](../../../engine/ui/editor_surfaces/editor_profiler_workspace_surface.cpp#L876) | workspace 左 rail | token + 内联透明度/白 tint | 选择 profiler tool | placeholder workspace |
| 定义 | Global toolbar | [DrawEditorGlobalToolbar](../../../engine/ui/editor_surfaces/editor_global_toolbar_surface.cpp) | 文件、撤销/重做、运行/停止经 `DuctToolbarItem`；workspace Tab、Debug Configuration 与 Settings 保留专属表达 | token + 特例内联色 | 各按钮发出 intent | 标准工具项已迁；Tab / Select special 未误收 |
| 调用 | Editor 产品 | [global toolbar call](../../../editor-app/app/product/editor_product_surface.cpp#L1700) | 主 chrome 下方全局工具栏 | token + 内联色 | intents 进入产品 pending state | 产品 draw path |
| 定义 | Context toolbar | [scene / page context toolbar](../../../engine/ui/editor_surfaces/editor_context_toolbar_surface.cpp) | text mode、icon toggle、icon+text 与 segmented group 经 `DuctToolbar` family；divider、Select、状态文字保留 surface 语义 | token + 已登记白 tint | 发出 scene/page intent | 两个 public surface 函数；Grid/Angle 仍是 Select |
| 调用 | Scene workspace | [scene context call](../../../engine/ui/editor_surfaces/editor_scene_workspace_surface.cpp#L84) | Scene workspace 顶部 context bar | token + 内联透明度 | 发 scene intent | 产品后端当前拒绝非空 scene context intents |
| 调用 | Material workspace | [page context call](../../../engine/ui/editor_surfaces/editor_material_workspace_surface.cpp#L905) | Materials context bar | token + 内联透明度 | 发 page mode intent | workspace 调用 |
| 调用 | Animation workspace | [page context call](../../../engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp#L1064) | Animation context bar | token + 内联透明度 | 发 page mode intent | workspace 调用 |
| 调用 | Profiler workspace | [page context call](../../../engine/ui/editor_surfaces/editor_profiler_workspace_surface.cpp#L848) | Profiler context bar | token + 内联透明度 | 发 page mode intent | workspace 调用 |
| 调用 | Scene Viewport | [view controls](../../../engine/ui/editor_surfaces/editor_scene_viewport_surface.cpp#L129) / [layout controls](../../../engine/ui/editor_surfaces/editor_scene_viewport_surface.cpp#L194) | viewport overlay 内 Perspective/Lit/Show/Camera 与 layout/play 控制 | token + 内联透明度 | 发出 camera mode、view mode、overlay 与 layout intent | viewport-specific toolbar |
| 调用 | Asset Browser | [toolbar](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L400) | Add/Import、导航、breadcrumb、search、filter/sort/view、slider | token + 内联透明度 | 命令、导航、菜单、view toggle | surface 内联 |
| 调用 | Project Manager | [projects toolbar](../../../engine/ui/editor_surfaces/project_manager_surface_controls_projects.cpp#L118) / [templates toolbar](../../../engine/ui/editor_surfaces/project_manager_surface_controls_templates.cpp#L70) | 大型 icon+text action 已消费 DuctButton；search/sort 保持各自已裁定入口 | token / 产品 style sheet | New/Import/Scan、search/sort | 本批只收敛动作按钮 |

### 2.6 Tab（workspace / dock pane tag / 内容内 tab）

| 类型 | 层级 | 位置 | 视觉描述 | 颜色 | 交互行为 | 备注 |
|---|---|---|---|---|---|---|
| 定义 | editor_widgets | [DuctTab](../../../engine/ui/editor_widgets/duct_tab.cpp) | 普通 Tab 视觉核心；Basic / Workspace kind；§2.1 canvas-rect | token | 返回本帧 interaction，不改产品 selected | Hierarchy / Work Tray / Workspace strip chrome |
| 定义 | editor_widgets | [DuctWorkspaceTabStrip](../../../engine/ui/editor_widgets/duct_workspace_tab_strip.cpp) | 可变宽 workspace tab、overflow、拖拽插入、context menu；chrome 走 DuctTab | token | 激活、拖动、右键、overflow | 产品 workspace tab |
| 调用 | Editor workspace host | [workspace tab strip](../../../engine/ui/editor_surfaces/editor_workspace_host_surface.cpp#L85) | 调用 DuctWorkspaceTabStrip | token | 激活/拖拽/菜单结果上送 | primary/secondary host |
| 调用 | Global toolbar | [Scene / Materials / Animation / Profiler](../../../engine/ui/editor_surfaces/editor_global_toolbar_surface.cpp#L300) | raised rectangular tabs、selected 下边 accent rail | token + 内联色 | 单击选择 workspace page | DrawEditorGlobalToolbar 内固定四项实例 |
| 调用 | Hierarchy | [Scene / Layers / Sets](../../../engine/ui/editor_surfaces/editor_scene_hierarchy_surface.cpp) | panel 顶部 Basic Tab；`DuctTab` | token | enabled tab 可切换 | DrawEditorSceneHierarchy 固定三项；Layers/Sets 可禁用 |
| 调用 | Work Tray | [DrawTabs](../../../engine/ui/editor_surfaces/editor_work_tray_surface.cpp) | Basic Tab + icon；折叠态底边 accent 与 error count 仍在 surface | token | 展开时切换；折叠时请求展开对应 pane | Asset Browser / Console / Output Log |
| 调用 | Project Manager | [Projects / Templates navigation](../../../engine/ui/editor_surfaces/project_manager_surface_controls_shell.cpp#L19) | 大型导航 tab、active accent 下边线 | token | 切换 PM section | PM 独立导航样式 |
| 定义 | dgui dock | [BeginPane](../../../engine/ui/dgui/dgui_dock_runtime.cpp#L967) / [tab icon helper](../../../engine/ui/dgui/dgui_dock_runtime.cpp#L210) | ImGui native dock tab + 自绘 icon/tag accessory | token / native mapping | 激活、重排、关闭、拖出 | dock pane tag 实现 |
| 调用 | Editor 产品 | [BeginPane call](../../../editor-app/app/product/editor_product_surface.cpp#L1333) | pane catalog 中各 pane 的 native dock tab | token / native mapping | 激活、重排、关闭、拖出 | 数据驱动 pane 调用组 |

### 2.7 文本输入 / 搜索框

| 类型 | 层级 | 位置 | 视觉描述 | 颜色 | 交互行为 | 备注 |
|---|---|---|---|---|---|---|
| 定义 | dgui | [固定 buffer TextInput](../../../engine/ui/dgui/dgui_controls.cpp#L1260) / [动态 string TextInput](../../../engine/ui/dgui/dgui_controls.cpp#L1305) | 原生 InputText；DGUI style scope 控制 frame/input 色 | token | 键盘输入、focus、commit 状态 | 两个数据所有权变体 |
| 定义 | dgui | [SearchBox](../../../engine/ui/dgui/dgui_widgets.cpp#L624) | 搜索输入复合控件 | token | 输入并返回 changed | 生产范围没有调用点；产品 Search 走 DuctSearchField |
| 定义 | editor_widgets | [DuctSearchField](../../../engine/ui/editor_widgets/duct_search_field.cpp) | canvas chrome + TextInput；kind 保持区域像素 | token | 输入并返回 edited/focused | Hierarchy / Asset / PM / Console 工具条 / Output Log |
| 定义 | Project Manager | [SearchField adapter](../../../engine/ui/editor_surfaces/project_manager_surface_controls.cpp) | 转调 DuctSearchField ProjectManager kind | token | 实时筛选 | 项目/模板页调用 |
| 定义 | Project Manager | [PathField](../../../engine/ui/editor_surfaces/project_manager_surface_controls.cpp) / [TextField](../../../engine/ui/editor_surfaces/project_manager_surface_controls.cpp) / [Multiline](../../../engine/ui/editor_surfaces/project_manager_surface_controls.cpp) | PM 表单 field；path 带 browse action | token | 输入、browse、multiline | modal 表单调用 |
| 调用 | Asset Browser | [search](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp) | DuctSearchField AssetBrowser kind | token | 更新 query、focus 边框 | surface 复合 |
| 调用 | Hierarchy | [search](../../../engine/ui/editor_surfaces/editor_scene_hierarchy_surface.cpp) | DuctSearchField Hierarchy kind；可见性图标仍在 surface | token | 更新 filter | surface 复合 |
| 调用 | Console | [toolbar search](../../../engine/ui/editor_surfaces/editor_console_surface.cpp) / [command](../../../engine/ui/editor_surfaces/editor_console_surface.cpp) | 工具条搜索走 DuctSearchField WorkTray kind；命令行仍是 TextInput | token | 搜索；command Enter 执行 | 两个输入实例 |
| 调用 | Output Log | [search](../../../engine/ui/editor_surfaces/editor_output_log_surface.cpp) | DuctSearchField WorkTray kind | token | 更新过滤文本 | surface 复合 |
| 调用 | Inspector | [text property row](../../../engine/ui/editor_surfaces/editor_inspector_surface.cpp#L550) | 自绘 property field | token | 点击/commit 发出 edit intent | 不调用 Dgui TextInput，当前是 canvas 命中模型 |

### 2.8 复选 / 开关 / segmented 切换

| 类型 | 层级 | 位置 | 视觉描述 | 颜色 | 交互行为 | 备注 |
|---|---|---|---|---|---|---|
| 定义 | dgui | [BoolEdit](../../../engine/ui/dgui/dgui_controls.cpp#L1504) | 原生 checkbox | token / native mapping | 切换 bool | DGUI property primitive |
| 定义 | Project Manager | [CheckboxRow](../../../engine/ui/editor_surfaces/project_manager_surface_controls.cpp#L644) | 方形 checkbox + label/required | token | 点击切换 | Save Template 调用 |
| 定义 | Project Manager | [Toggle](../../../engine/ui/editor_surfaces/project_manager_surface_controls.cpp#L704) | pill track + thumb | token | 点击切换 | Settings 调用 |
| 调用 | Inspector | [checkbox](../../../engine/ui/editor_surfaces/editor_inspector_surface.cpp#L266) / [bool row](../../../engine/ui/editor_surfaces/editor_inspector_surface.cpp#L524) | 小方框、选中 accent tick | token | 切换 bool property | surface 自绘 |
| 调用 | Inspector | [segmented row](../../../engine/ui/editor_surfaces/editor_inspector_surface.cpp#L485) | 连续矩形 segment；选中 accent | token | 单击选择 index | property editor |
| 调用 | Context Deck | [switch](../../../engine/ui/editor_surfaces/editor_scene_context_deck_surface.cpp#L464) / [toggle row](../../../engine/ui/editor_surfaces/editor_scene_context_deck_surface.cpp#L493) / [segment](../../../engine/ui/editor_surfaces/editor_scene_context_deck_surface.cpp#L607) | switch、checkbox-like row、segment 三种画法 | token + 内联透明度 | 发出 deck option/choice intent | 产品 dispatcher 当前拒绝大部分控制 intent |
| 调用 | Materials / Animation | [material toggle row](../../../engine/ui/editor_surfaces/editor_material_workspace_surface.cpp#L368) / [animation toggle row](../../../engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp#L411) | workspace deck 内方框/tick 或 switch | token | placeholder model 交互有限 | surface 局部画法 |
| 调用 | Asset Browser / Output | [view toggles](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L571) / [severity toggles](../../../engine/ui/editor_surfaces/editor_output_log_surface.cpp#L422) | icon toggle 与带计数文本 toggle | token + 内联透明度 | 选择 grid/list；过滤 severity | surface 局部画法 |

### 2.9 滚动条

| 类型 | 层级 | 位置 | 视觉描述 | 颜色 | 交互行为 | 备注 |
|---|---|---|---|---|---|---|
| 定义 | dgui | [DguiChildScope](../../../engine/ui/dgui/dgui_controls.cpp#L1001) / [thumb observation](../../../engine/ui/dgui/dgui_controls.cpp#L1028) | ImGui native scrollbar；size/rounding 来自 DGUI native style | token | wheel、thumb drag | 可暴露 semantic target |
| 调用 | Project Manager | [project list child](../../../engine/ui/editor_surfaces/project_manager_surface_projects.cpp#L67) / [template list child](../../../engine/ui/editor_surfaces/project_manager_surface_templates.cpp#L70) | 原生 child scrollbar，PM token track/grab | token | wheel、thumb drag | PM 主要长列表 |
| 调用 | Project Manager modals | [settings child](../../../engine/ui/editor_surfaces/project_manager_surface_settings.cpp#L107) / [new project child](../../../engine/ui/editor_surfaces/project_manager_surface_new_project.cpp#L122) / [save template child](../../../engine/ui/editor_surfaces/project_manager_surface_save_template.cpp#L107) | modal body 原生 child scrollbar | token | wheel、thumb drag | feedback detail 也使用 child |
| 定义 | editor_widgets | [DuctScrollbar](../../../engine/ui/editor_widgets/duct_scrollbar.cpp) | canvas-rect 非 overlay scrollbar；WorkTray / Inspector / Hierarchy / AssetBrowser 四种已登记区域 recipe | token + recipe alpha | thumb hit 与 drag offset | surface 保留 overflow、gutter、wheel、单位换算与 typed intent；Hierarchy 与 AssetBrowser kind 独立，即使 AssetBrowser 与 WorkTray 共享 gutter recipe |
| 调用 | Asset Browser | [source tree scrollbar](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L655) | `DuctScrollbarKind::AssetBrowser` source tree 右侧 track/thumb | token + recipe alpha | thumb drag | source overflow、gutter reservation、logical offset 与 SourceScroll intent 仍由 surface 持有 |
| 调用 | Asset Browser | [content scrollbar](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L951) | `DuctScrollbarKind::AssetBrowser` asset content 右侧 track/thumb | token + recipe alpha | thumb drag | content overflow、gutter reservation、logical offset 与 ContentScroll intent 仍由 surface 持有 |
| 调用 | Hierarchy | [DuctScrollbar call](../../../engine/ui/editor_surfaces/editor_scene_hierarchy_surface.cpp#L460) | `DuctScrollbarKind::Hierarchy` DrawRows 右侧 gutter/track/thumb | token + recipe alpha | wheel、thumb drag intent | surface 自己持有 overflow、gutter reveal、scroll offset 与 typed intent |
| 调用 | Inspector | [DuctScrollbar call](../../../engine/ui/editor_surfaces/editor_inspector_surface.cpp) | panel 右侧 Inspector gutter/track/thumb | token + recipe alpha | wheel、thumb drag | surface 持有 logical offset 与 wheel；chrome/drag 走共享 owner |
| 调用 | Console | [DuctScrollbar call](../../../engine/ui/editor_surfaces/editor_console_surface.cpp) | transcript 右侧 WorkTray gutter/thumb | token + recipe alpha | wheel、thumb drag intent | chrome/drag 走共享 owner |
| 调用 | Output Log | [DuctScrollbar call](../../../engine/ui/editor_surfaces/editor_output_log_surface.cpp) | log body 右侧 WorkTray gutter/thumb | token + recipe alpha | wheel、thumb drag intent | surface 保留 auto-scroll；chrome/drag 走共享 owner |

### 2.10 状态指示（badge / status pill / count）

| 类型 | 层级 | 位置 | 视觉描述 | 颜色 | 交互行为 | 备注 |
|---|---|---|---|---|---|---|
| 定义 | dgui | [StatusBadge](../../../engine/ui/dgui/dgui_widgets.cpp#L481) | 紧凑 outlined badge；Neutral/Success/Warning/Error | token | 纯显示 | 基础状态原语 |
| 定义 | editor_widgets | [DuctBadge](../../../engine/ui/editor_widgets/duct_badge.cpp#L60) | Tech/Info/Warning/Error/Neutral badge | token | 纯显示 | 复用 DGUI role |
| 定义 | editor_widgets | [DuctStatusPill](../../../engine/ui/editor_widgets/duct_status_pill.cpp#L12) | pill 状态文本 | token | 纯显示 | 生产范围无调用点 |
| 调用 | Feedback | [banner badge](../../../engine/ui/editor_widgets/duct_feedback.cpp#L234) / [toast rows](../../../engine/ui/editor_widgets/duct_feedback.cpp#L269) | severity badge + message | token | banner 可有 action，toast 纯显示 | widget 内部 |
| 调用 | Project Manager | [status bar](../../../engine/ui/editor_surfaces/project_manager_surface_controls_shell.cpp#L122) | 底部版本/项目数/更新状态 | token | 可产生 update action | PM 独立 status bar |
| 调用 | Editor | [status bar](../../../engine/ui/editor_surfaces/editor_status_bar_surface.cpp#L179) | 底部左右分组 segment、状态点 | token + 内联透明度 | segment 可点击 | 产品底栏 |
| 调用 | Output Log | [severity counts](../../../engine/ui/editor_surfaces/editor_output_log_surface.cpp#L416) | Error/Warning/Info 文本计数与颜色 | token | 点击过滤 severity | 同时是 toggle |
| 调用 | Project rows/cards | [DuctProjectRow status](../../../engine/ui/editor_widgets/duct_project_widgets.cpp#L43) / [DuctProjectCard status](../../../engine/ui/editor_widgets/duct_project_card.cpp#L30) | Missing/Corrupt badge 与卡片 tag | token | 行/卡片本体可选择 | widgets 定义；PM 产品另有自绘 row/card |

### 2.11 普通动作按钮

| 类型 | 层级 | 位置 | 视觉描述 | 颜色 | 交互行为 | 备注 |
|---|---|---|---|---|---|---|
| 定义 | dgui | [Button / IconButton](../../../engine/ui/dgui/dgui_widgets.cpp#L537) | control/accent/danger/transparent role；rest/hover/pressed/disabled/selected | token | pressed/hovered/active | 仅作为 DuctButton 的底层绘制原语；产品/surface 不直调 |
| 定义 | editor_widgets | [DuctButton](../../../engine/ui/editor_widgets/duct_button.cpp) | §2.1 canvas-rect；按目录区域 kind 分皮；消费 Primary / Secondary / Utility 与 Normal / Destructive Entry / Destructive Commit | token / 产品 style sheet | 返回 interaction 与 clicked | 不是一种皮；`dgui::Button` 只服务 ImGui-layout recipe |
| 定义 | editor_widgets | [DuctDialogButtonRow](../../../engine/ui/editor_widgets/duct_dialog_button_row.cpp#L30) | 任意有序 Primary / Secondary 角色；后果独立 | token / 产品 style sheet | disabled、唯一默认焦点标记、点击 action id | DuctModalSurface 已消费；Utility 非 dialog action |
| 定义 | editor_widgets internal | [DrawActionButton](../../../engine/ui/editor_widgets/duct_widget_internal.cpp) | ImGui-layout recipe 内部走 `dgui::Button` / `IconButton` | token | 返回是否点击 | Feedback、project widgets、dialog row 内部调用 |
| 适配 | Project Manager | [Action / Text / Filter presenters](../../../engine/ui/editor_surfaces/project_manager_surface_controls.cpp#L162) | 保留 PM 既有尺寸、图标/文字布局和区域视觉族；直接读取共享 role/effect | token / 产品 style sheet | pressed/disabled/selected | 不再定义 PM 本地 tone/语义枚举；局部 presenter 是 catalog 登记视觉族，不是另一套语义 |
| 调用 | Project Manager | [project actions](../../../engine/ui/editor_surfaces/project_manager_surface_controls_projects.cpp#L298) / [template actions](../../../engine/ui/editor_surfaces/project_manager_surface_controls_templates.cpp#L229) | detail panel 与 toolbar 提交共享动作语义，由 PM presenter 保留旧视觉 | token / 产品 style sheet | Open/Create 为 Primary；普通替代为 Secondary；Filter 为 Utility + selected | Remove/Delete 入口为 Destructive Entry；中性底红内容，hover 才红边 |
| 调用 | Project Manager confirmation | [final actions](../../../engine/ui/editor_surfaces/project_manager_surface_confirmation.cpp#L184) | modal footer 文本按钮 | token | Remove / Delete Template / Reset / Cancel | 最终动作是 Destructive Commit，保留实心红视觉 |
| 调用 | Project Manager feedback | [Reset Recent List recovery](../../../engine/ui/editor_surfaces/project_manager_surface_feedback.cpp#L160) | modal footer PM presenter | token / 产品 style sheet | 打开 Reset confirmation | Reset 为 Destructive Entry；Dismiss 为 Secondary + Normal |
| 调用 | Editor modal | [Unsaved Changes action row](../../../editor-app/app/workbench/document/editor_pending_close_surface.cpp#L68) | DuctModalSurface + DuctDialogButtonRow | token / 产品 style sheet | Save/Discard/Cancel | Primary + Normal / Secondary + Destructive Commit / Secondary + Normal；Discard 无二次确认 |
| 调用 | Workspace empty | [restore actions](../../../engine/ui/editor_surfaces/editor_workspace_empty_surface.cpp#L190) | 中央中性 action presenter | token / 产品 style sheet | Restore Scene / Restore All | 语义为 Primary / Secondary + Normal；两者都保留迁移前中性视觉族 |
| 调用 | Console / Output / Asset | [console action](../../../engine/ui/editor_surfaces/editor_console_surface.cpp#L120) / [output action](../../../engine/ui/editor_surfaces/editor_output_log_surface.cpp#L171) / [asset command](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L190) | 各 surface 的 catalog 登记 toolbar presenter | token / 产品 style sheet | 执行、清空、toggle、导航、导入等 | toolbar 为 Utility + Normal；Console Execute 为 Primary + Normal，但保留紧凑中性 command 视觉；selected 正交表达 |

### 2.12 可选择行 / 树节点 / 卡片 / 网格项

| 类型 | 层级 | 位置 | 视觉描述 | 颜色 | 交互行为 | 备注 |
|---|---|---|---|---|---|---|
| 定义 | dgui | [DenseRow](../../../engine/ui/dgui/dgui_widgets.cpp#L516) / [Card](../../../engine/ui/dgui/dgui_widgets.cpp#L571) / [SidebarItem](../../../engine/ui/dgui/dgui_widgets.cpp#L598) | ImGui cursor-layout row/card/sidebar shell；selected/disabled 状态 | token | pressed/hovered/active | 基础 primitive；`DenseRow` 不是 canvas surface owner，当前无默认产品调用 |
| 定义 | dgui | [TreeNode](../../../engine/ui/dgui/dgui_controls.cpp#L1672) | 原生 tree node，selected/defaultOpen | token / native mapping | 展开/选择 | 生产 surface 没有调用 |
| 定义 | editor_widgets | [DuctRow](../../../engine/ui/editor_widgets/duct_row.cpp#L61) | §2.1 canvas-rect Row；Tree selected/hover/accent，Property field hit，Log alternating/hover | theme role + 保留的既有区域 alpha | 返回 `DguiInteractionResult`，不拥有产品状态 | 当前只准入 Tree / Property / Log；无真实消费者时不造 Dense kind |
| 定义 | editor_widgets | [DuctProjectRow](../../../engine/ui/editor_widgets/duct_project_widgets.cpp#L43) / [DuctProjectCard](../../../engine/ui/editor_widgets/duct_project_card.cpp#L30) | DGUI row/card + project metadata/tag/action | token | 选择、favorite、action | 生产 PM 没有调用这两个 widgets |
| 调用 | Project Manager | [自绘 project row](../../../engine/ui/editor_surfaces/project_manager_surface_controls_projects.cpp#L19) / [template card](../../../engine/ui/editor_surfaces/project_manager_surface_controls_templates.cpp#L19) | PM 独立 row/card，selected border、thumbnail、metadata | token | 选择、favorite、open | 与 Duct project widgets 并行 |
| 调用 | Hierarchy | [Tree Row](../../../engine/ui/editor_surfaces/editor_scene_hierarchy_surface.cpp#L293) | `DuctRow::Tree` 提供 selection / hover / accent；surface 保留缩进、chevron、label、visibility / lock | token + 既有 dimmed alpha | 选择、双击展开、chevron 展开、眼睛、锁 | hidden 时整行内容降 alpha；2026-08-16 人工通过 |
| 调用 | Inspector | [Property Row](../../../engine/ui/editor_surfaces/editor_inspector_surface.cpp#L100) | `DuctRow::Property` 只拥有 editable field hit area；Bool / Integer / Float / Float3 继续使用各自业务字段 chrome | 既有 Inspector style | begin / update / commit property edit intent | Transform / Vector / Asset / Enum 业务行不被通用 Row 吞并；2026-08-16 人工通过 |
| 调用 | Console / Output Log | [Console Log Row](../../../engine/ui/editor_surfaces/editor_console_surface.cpp#L431) / [Output Log Row](../../../engine/ui/editor_surfaces/editor_output_log_surface.cpp#L553) | `DuctRow::Log` 保留 Console 90-alpha、Output 80-alpha alternating 与 110-alpha hover；文字、severity rail、expanded detail 仍属 surface | theme raised roles + 既有 alpha | Console 行只展示；Output header 切换展开或提交 entry action | 迁移不改像素与行为；2026-08-16 人工通过 |
| 调用 | Asset Browser | [source tree](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L589) / [asset grid/list](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L822) | folder row；thumbnail card 或 list row | token + 内联透明度/白 tint | 选择 folder/asset、展开 folder、双击 | 两种内容视图 |
| 调用 | Materials / Animation / Profiler | [material nodes](../../../engine/ui/editor_surfaces/editor_material_workspace_surface.cpp#L512) / [animation track rows](../../../engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp#L883) / [profiler samples](../../../engine/ui/editor_surfaces/editor_profiler_workspace_surface.cpp#L570) | 节点、track row、timeline sample | token + 内联透明度 | 选择 model item | placeholder workspace 自绘 |

### 2.13 折叠 / 展开与 section header

| 类型 | 层级 | 位置 | 视觉描述 | 颜色 | 交互行为 | 备注 |
|---|---|---|---|---|---|---|
| 定义 | editor_widgets | [DrawDuctInspectorSectionHeader](../../../engine/ui/editor_widgets/duct_inspector_section_header.cpp#L81) | header surface、左 accent、手绘 chevron、shadow | token | 整个 header 点击切换 expanded | Inspector 调用 |
| 调用 | Inspector | [section header 调用](../../../engine/ui/editor_surfaces/editor_inspector_surface.cpp#L1213) | Duct inspector header | token + 内联 shadow alpha | 展开/折叠 section | 生产 property sections |
| 定义 | Context Deck | [DrawSectionHeader](../../../engine/ui/editor_surfaces/editor_scene_context_deck_surface.cpp#L397) | 手绘 header/chevron | token + 内联透明度 | 点击切换 section | deck 局部 helper |
| 调用 | Context Deck | [section wrapper call](../../../engine/ui/editor_surfaces/editor_scene_context_deck_surface.cpp#L449) | 各 deck section 的 header | token + 内联透明度 | 点击切换 expanded | 数据驱动 section 调用组 |
| 调用 | Hierarchy | [tree row expansion](../../../engine/ui/editor_surfaces/editor_scene_hierarchy_surface.cpp#L370) | 左 chevron；双击 row 也展开 | token + 内联透明度 | chevron 或双击展开 | 两种命中方式 |
| 调用 | Asset Browser | [folder expansion](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L655) | folder chevron 独立 hit rect | token | chevron 展开；row 选择 | source tree |
| 调用 | Work Tray | [collapse control](../../../engine/ui/editor_surfaces/editor_work_tray_surface.cpp#L247) | tab bar 右侧 chevron | token + 内联透明度 | 折叠/展开 work tray | 折叠状态下 tab press 也可展开对应 pane |
| 定义 | Materials workspace | [DrawSectionHeader](../../../engine/ui/editor_surfaces/editor_material_workspace_surface.cpp#L228) | uppercase section row 与 accent marker | token + 内联透明度 | 纯绘制 | surface 局部 helper |
| 调用 | Materials workspace | [Palette / Settings / Properties](../../../engine/ui/editor_surfaces/editor_material_workspace_surface.cpp#L395) | 三组 section 实例 | token + 内联透明度 | 静态分区 | 调用另见 450、855 |
| 定义 | Animation workspace | [DrawSectionHeader](../../../engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp#L243) | uppercase section row 与 accent marker | token + 内联透明度 | 纯绘制 | surface 局部 helper |
| 调用 | Animation workspace | [Active Clip / Keying / Keyframe](../../../engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp#L440) | 三组 section 实例 | token + 内联透明度 | 静态分区 | 调用另见 497、988 |
| 定义 | Profiler workspace | [DrawSectionHeader](../../../engine/ui/editor_surfaces/editor_profiler_workspace_surface.cpp#L241) | uppercase section row 与 accent marker | token + 内联透明度 | 纯绘制 | surface 局部 helper |
| 调用 | Profiler workspace | [Session / Filters / Frame Totals](../../../engine/ui/editor_surfaces/editor_profiler_workspace_surface.cpp#L423) | 三组 section 实例 | token + 内联透明度 | 静态分区 | 调用另见 475、802 |

### 2.14 属性编辑器 / 数值输入

| 类型 | 层级 | 位置 | 视觉描述 | 颜色 | 交互行为 | 备注 |
|---|---|---|---|---|---|---|
| 定义 | dgui | [Int32Edit](../../../engine/ui/dgui/dgui_controls.cpp#L1532) / [FloatEdit](../../../engine/ui/dgui/dgui_controls.cpp#L1561) / [Float3Edit](../../../engine/ui/dgui/dgui_controls.cpp#L1590) | 原生 drag/input numeric | token / native mapping | 编辑并返回 changed | DGUI 属性原语 |
| 调用 | Inspector | [axis row](../../../engine/ui/editor_surfaces/editor_inspector_surface.cpp#L387) / [scalar/int/float/float3](../../../engine/ui/editor_surfaces/editor_inspector_surface.cpp#L567) | label + inset fields；axis 色条；lock utility | token + 内联语义色/透明度 | commit property edit intent | X 使用 Duct Accent 橙色，Y / Z 保持绿色 / 蓝色；surface 自绘字段，不调用 DGUI numeric primitives |
| 调用 | Inspector | [asset row](../../../engine/ui/editor_surfaces/editor_inspector_surface.cpp#L428) / [tags](../../../engine/ui/editor_surfaces/editor_inspector_surface.cpp#L725) | thumbnail/asset select、tag chips、utility buttons | token + 内联语义色 | 资产/标签动作 | property-specific |
| 调用 | Context Deck | [field](../../../engine/ui/editor_surfaces/editor_scene_context_deck_surface.cpp#L518) / [axis fields](../../../engine/ui/editor_surfaces/editor_scene_context_deck_surface.cpp#L561) | 静态 inset field 与 XYZ fields | token | 命中后发 intent 或仅显示 | X 使用 Duct Accent 橙色，Y / Z 保持绿色 / 蓝色；dispatcher 能力受限 |
| 调用 | Materials / Animation / Profiler | [material field](../../../engine/ui/editor_surfaces/editor_material_workspace_surface.cpp#L279) / [animation field](../../../engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp#L294) / [profiler field](../../../engine/ui/editor_surfaces/editor_profiler_workspace_surface.cpp#L271) | 各 workspace 局部 inset field | token + 内联透明度 | 多数为展示性 placeholder | 不复用 Inspector/DGUI property editor |
| 调用 | Project Manager | [表单字段组](../../../engine/ui/editor_surfaces/project_manager_surface_controls.cpp#L475) | path/text/multiline + checkbox/toggle | token | 编辑 modal 数据 | PM 表单体系 |

### 2.15 Slider / range

| 类型 | 层级 | 位置 | 视觉描述 | 颜色 | 交互行为 | 备注 |
|---|---|---|---|---|---|---|
| 定义 | Asset Browser | [DrawThumbnailSlider](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L307) | 水平 track、圆形 thumb | token + 内联透明度 | pointer drag/press 更新 thumbnail size | surface 局部 helper |
| 调用 | Asset Browser | [toolbar slider call](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L586) | toolbar 右侧 thumbnail size slider | token + 内联透明度 | 更新 thumbnail size | 生产范围唯一明确 slider 实例 |
| 缺席事实 | dgui / editor_widgets | [dgui public widgets](../../../engine/ui/dgui/dgui_widgets.h#L102) / [editor widgets umbrella](../../../engine/ui/editor_widgets/editor_widgets.h#L1) | 没有 slider/range 公共控件声明 | — | — | 不表示设计裁决，仅记录代码现状 |

### 2.16 Breadcrumb / 导航链接

| 类型 | 层级 | 位置 | 视觉描述 | 颜色 | 交互行为 | 备注 |
|---|---|---|---|---|---|---|
| 调用 | Asset Browser | [toolbar breadcrumb](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L481) | Content / Environment / … 文本段 + right chevron | token | 点击段导航到 folder | DrawToolbar 内联实例；与 back/forward/up icon buttons 同区 |
| 调用 | Asset Browser | [source tree navigation](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L589) | folder row 也充当导航入口 | token + 内联透明度 | 点击选定 current folder | tree 与 breadcrumb 两种导航表现 |
| 调用 | Project Manager | [Projects / Templates](../../../engine/ui/editor_surfaces/project_manager_surface_controls_shell.cpp#L19) | 顶部 section navigation | token | 切换 section | 在本文主分类归为 Tab；此处记录其导航语义重叠 |

### 2.17 反馈（banner / toast）

| 类型 | 层级 | 位置 | 视觉描述 | 颜色 | 交互行为 | 备注 |
|---|---|---|---|---|---|---|
| 定义 | editor_widgets | [DuctFeedbackBanner](../../../engine/ui/editor_widgets/duct_feedback.cpp) / [DuctToastStack](../../../engine/ui/editor_widgets/duct_feedback.cpp) | Banner 是 §2.1 canvas-rect 的 UI 帧恢复诊断 recipe；toast stack 保留 cursor card stack | token | Banner 纯显示；toast 纯显示 | Banner 不扩展 badge/action/dismiss 或通用通知生命周期 |
| 调用 | Editor render path | [UI frame recovered banner](../../../editor-app/app/render/editor_render_path.cpp) | 全窗口恢复背景内组合 `DuctFeedbackBanner` | token | 纯显示，成功 present 后清除 | render path 决定显示时机、rect 与诊断，不再手绘 Banner 内部视觉 |
| 调用 | Project Manager | [feedback modal](../../../engine/ui/editor_surfaces/project_manager_surface_feedback.cpp#L19) | 错误/不可用 modal | token | Dismiss | 反馈通过 modal，不是 banner/toast |

### 2.18 空状态 / 不可用 / 加载（unavailable / empty / loading）

| 类型 | 层级 | 位置 | 视觉描述 | 颜色 | 交互行为 | 备注 |
|---|---|---|---|---|---|---|
| 定义 | editor_widgets | [DuctEmptyState](../../../engine/ui/editor_widgets/duct_panel_shell.cpp#L253) / [DuctDockEmptyState](../../../engine/ui/editor_widgets/duct_dock_empty_state.cpp#L155) | panel 空态；dock 中央空态含 action | token | 可选 action | 两种 empty state |
| 定义 | Editor surfaces | [DrawEditorUnavailableSurface](../../../engine/ui/editor_surfaces/editor_surface_availability.cpp#L77) | pane 内标题、reason、边框/背景 | token | 纯显示 | 公共 unavailable surface |
| 调用 | Editor 产品 | [DrawUnavailable wrapper](../../../editor-app/app/product/editor_product_surface.cpp#L1060) | 各 unavailable pane/page content rect | token | 纯显示 | wrapper 调用公共 unavailable surface |
| 调用 | Inspector | [empty selection](../../../engine/ui/editor_surfaces/editor_inspector_surface.cpp#L1090) | panel body 内空状态文字 | token | 纯显示 | 无选中对象 |
| 调用 | Project Manager | [empty project/detail states](../../../engine/ui/editor_surfaces/project_manager_surface_projects.cpp#L96) / [DrawEmptyState](../../../engine/ui/editor_surfaces/project_manager_surface_shared.cpp#L259) | 中央标题、正文、可选 action | token | 可选 action | Recent Projects、detail 等 |
| 调用 | Editor startup | [startup visual spec](../../../editor-app/app/startup/editor_startup_visual_spec.cpp#L1) | startup gate 文本/进度由 startup presentation 消费 | token 由宿主 | 启动状态推进 | 不是 editor surface 内普通控件 |

### 2.19 Tooltip

| 类型 | 层级 | 位置 | 视觉描述 | 颜色 | 交互行为 | 备注 |
|---|---|---|---|---|---|---|
| 定义 | editor_widgets | [DuctToolRail tooltip](../../../engine/ui/editor_widgets/duct_tool_rail.cpp#L325) | foreground canvas 上固定宽高 surface、border、label、shortcut、hint | token + 调用方透明度 | rail item hover 时显示 | 不是 ImGui native tooltip |
| 调用 | Scene Toolbox | [tool tooltip data](../../../engine/ui/editor_surfaces/editor_toolbox_pane_surface.cpp#L23) / [style mapping](../../../engine/ui/editor_surfaces/editor_toolbox_pane_surface.cpp#L98) | Q/W/E/R/T/Insert/Shift+A shortcut + hint | token + 内联透明度 | hover 对应 tool item | 7 项 |
| 调用 | Materials | [tool rail tooltip style](../../../engine/ui/editor_surfaces/editor_material_workspace_surface.cpp#L934) | 与 DuctToolRail 相同 shell | token + 内联透明度 | hover 显示 | material items |
| 调用 | Animation | [tool rail tooltip style](../../../engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp#L1092) | 与 DuctToolRail 相同 shell | token + 内联透明度 | hover 显示 | animation items |
| 调用 | Profiler | [tool rail tooltip style](../../../engine/ui/editor_surfaces/editor_profiler_workspace_surface.cpp#L876) | 与 DuctToolRail 相同 shell | token + 内联透明度 | hover 显示 | profiler items |
| 缺席事实 | dgui | [controls public API](../../../engine/ui/dgui/dgui_controls.h#L1) | 没有公开 tooltip scope/widget | — | — | 生产 tooltip 目前集中在 DuctToolRail |

### 2.20 Splitter / resize handle / drag-drop target

| 类型 | 层级 | 位置 | 视觉描述 | 颜色 | 交互行为 | 备注 |
|---|---|---|---|---|---|---|
| 定义 | dgui dock | [BeginHost](../../../engine/ui/dgui/dgui_dock_runtime.cpp#L857) / [BeginPane](../../../engine/ui/dgui/dgui_dock_runtime.cpp#L967) | ImGui native dock splitters 与 dock target | token / native mapping | splitter drag、dock/undock、tab reorder | semantic topology 提供约束 |
| 定义 | editor_widgets | [DuctSplitter layout](../../../engine/ui/editor_widgets/duct_pane_surface.cpp#L80) | 只计算 splitter rect；pane surface 绘背景/border | token | 本组件本身不提交 drag interaction | 几何构件 |
| 定义 | Workspace tabs | [drag layout](../../../engine/ui/editor_widgets/duct_workspace_tab_strip.cpp#L204) / [DuctWorkspaceTabStrip](../../../engine/ui/editor_widgets/duct_workspace_tab_strip.cpp#L268) | held tab、插入位置、overflow target | token | tab 拖动、跨 host move intent | 复合控件实现 |
| 调用 | Editor workspace host | [workspace tab strip call](../../../engine/ui/editor_surfaces/editor_workspace_host_surface.cpp#L85) | host 顶部 workspace tabs | token | 激活、拖动、context menu | 产品 workspace host 调用 |
| 调用 | dgui dock | [tab well accessory](../../../engine/ui/dgui/dgui_dock_runtime.cpp#L1138) | dock tab well 末端附加 hit rect | token / native mapping | work tray collapse/expand accessory | 非 splitter |
| 调用 | Editor auxiliary host | [DguiAuxiliaryHostWindowScope::Begin](../../../engine/ui/dgui/dgui_auxiliary_host_window.cpp#L103) | 平台辅助窗口原生 resize/chrome 区域 | native | OS resize；窗口内容继续使用 dock runtime | multi-window host |
| 调用 | Editor main host | [interactive resize controller](../../../editor-app/app/render/editor_interactive_resize_controller.cpp#L1) | 不绘制；跟踪 framebuffer resize state | — | 主窗口 resize transaction | 产品平台层 |

## 3. 同语义不同画法横向对照

| 语义 | 画法 A | 画法 B | 画法 C | 画法 D |
|---|---|---|---|---|
| Select | 普通选择：DuctSelect，供 PM / Asset Sort / Console / Output / Inspector / Context Toolbar / Deck 消费 | Debug Configuration：catalog 登记的局部强调特例 | 临时 Settings 与 Asset Filter：catalog 登记的非普通 select 入口 | Materials/Animation/Profiler：只有下拉外观、无命中，不属于已裁定普通 select |
| Popup menu | DGUI MenuItem / SelectOption | Global toolbar canvas row | Asset Browser canvas overlay | Workspace tab context MenuItem |
| Modal | Dgui modal + DuctModalSurface（MessageModal） | Dgui modal + DuctStructuredModal（PM 五个结构化 modal） | — | — |
| Window actions | DuctWindowChrome | DuctSecondaryWindowChrome | Editor ProductChrome 内联 | — |
| Toolbar | DuctToolbar（Asset / Console / Output 等） | DuctToolRail（多 workspace 调用） | Global/Context toolbar 内联 | PM 自有 toolbar composition |
| Tab | DuctWorkspaceTabStrip | native dock tab | Global toolbar workspace tab | Hierarchy / Work Tray / PM navigation 内容 tab |
| Input | DGUI TextInput | DuctSearchField（Hierarchy / Asset / PM / Work Tray） | Console 命令行 / PM 表单 field | Inspector canvas property field |
| Toggle | DGUI BoolEdit | PM checkbox/toggle | Inspector checkbox/segmented | Deck/workspace 局部 switch/toggle |
| Scrollbar | DGUI native child | `DuctScrollbar`（WorkTray / Inspector） | `DuctScrollbarKind::Hierarchy` | `DuctScrollbarKind::AssetBrowser` |
| Status | DGUI StatusBadge | DuctBadge / DuctStatusPill | PM status bar | Editor status bar / Output severity count |
| Action button | DGUI Button（底层 presentation 原语） | DuctButton 共享 role/effect 入口 | PM catalog 视觉族 presenter + 共享语义 | Asset / Console / Output / Workspace Empty catalog 视觉族 presenter + 共享语义 |
| Selectable item | DGUI row/card/sidebar/tree | DuctProjectRow/Card | PM project row/template card | Hierarchy/Asset/workspace canvas item |
| Section header | DuctInspectorSectionHeader | Context Deck header | workspace uppercase section | Hierarchy/Asset tree chevron |
| Property editor | DGUI numeric/bool edits | Inspector custom property rows | PM form fields | Deck/workspace display fields |
| Slider | Asset Browser thumbnail slider | — | — | — |
| Breadcrumb | Asset Browser breadcrumb | Asset source tree navigation | PM top navigation（同时归类为 tab） | — |
| Feedback | Duct banner/toast | Editor recovery banner | PM feedback modal | — |
| Empty/unavailable/loading | Duct empty states | Editor unavailable surface | PM empty states | Editor startup gate presentation |
| Tooltip | DuctToolRail custom foreground tooltip | — | — | — |
| Resize/drag | native dock splitter | workspace tab drag | DuctSplitter geometry-only | OS auxiliary window resize |

## 4. 生产调用层级与状态矩阵

### 4.1 调用层级

| 层级 | 当前职责事实 | 代表入口 |
|---|---|---|
| 产品/平台层 | 窗口、frame、产品状态、intent dispatch | [EditorProductSurface::Draw](../../../editor-app/app/product/editor_product_surface.cpp#L1645)、[ProjectManagerSurfaceRoute](../../../editor-app/app/manager/project_manager_surface_route.cpp#L430) |
| editor_surfaces | 产品页面/pane 组合；同时存在大量局部控件绘制与命中 | [DrawEditorAssetBrowser](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L1111)、[DrawProjectManagerSurface](../../../engine/ui/editor_surfaces/project_manager_surface.cpp#L92) |
| editor_widgets | 跨 surface 复合控件；普通 select、动作按钮、dialog action row 与结构化 modal shell 已有统一入口，通用菜单行与通用表单组仍未覆盖 | [editor_widgets.h](../../../engine/ui/editor_widgets/editor_widgets.h#L1) / [duct_button.h](../../../engine/ui/editor_widgets/duct_button.h#L13) / [duct_structured_modal.h](../../../engine/ui/editor_widgets/duct_structured_modal.h#L11) |
| dgui | ImGui 封装、role-based style、基础交互与 dock runtime | [dgui_widgets.h](../../../engine/ui/dgui/dgui_widgets.h#L102)、[dgui_controls.h](../../../engine/ui/dgui/dgui_controls.h#L374) |

### 4.2 状态矩阵

“有”表示实现中有独立状态输入或视觉分支；“继承”表示由 ImGui/native style 处理；“无”表示该实例没有该状态语义。

| 实现族 | Rest | Hover | Pressed/Active | Selected/Checked | Disabled | Focus | Open/Expanded | Error/Warning |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| DGUI Button | 有 | 有 | 有 | 有 | 有 | 继承 | 无 | 由 role variant |
| DuctButton（共享语义入口） | 有 | 有 | 有 | 有 | 有 | 继承 | 无 | Destructive effect 映射到底层 presentation |
| catalog 登记 action presenter（PM / Asset / Console / Output / Workspace Empty） | 有 | 有 | 有 | 有 | 有/部分 | 无独立 ring | 无 | effect 与状态色独立 |
| Global toolbar controls | 有 | 有 | 有 | 有 | 有 | 无独立 ring | popup 两态 | debug error state |
| DGUI SelectOption/MenuItem | 有 | 有 | 有 | 有 | 有 | 继承 | popup scope | 无 |
| DuctSelect（含 PM 适配与普通调用） | 有 | 有 | 有 | popup row 有 | 有 | 继承 | 有 | 调用方 backend 错误显式上送 |
| visual-only dropdown（Material/Animation/Profiler） | 有 | 无 | 无 | 当前值文字 | 无 | 无 | 无 | 无 |
| DuctWorkspaceTabStrip | 有 | 有 | held | 有 | 有 | 无独立 ring | context popup | 无 |
| Native dock tab | 继承 | 继承 | 继承 | 继承 | 部分 | 继承 | dock/undock | 无 |
| Hierarchy row | 有 | 有 | 有 | 有 | action 可禁用 | 无 | 有 | hidden overlay |
| Asset row/card | 有 | 有 | 有 | 有 | command 可禁用 | search 有 | folder 有 | 无 |
| TextInput | 有 | 继承 | active | 无 | scope 可禁用 | 有 | 无 | 外围提供 |
| Checkbox/toggle/segment | 有 | 有 | 有 | 有 | 部分 | 继承/无 | 无 | 无 |
| Custom scrollbar | 有 | 有 | drag | 无 | 无 | 无 | 可见/隐藏 | 无 |
| DuctFeedback | 有 | action 有 | action 有 | severity | action 可禁用 | modal 默认焦点 | modal open | 有 |
| DuctToolRail tooltip | 无 | hover 触发 | 无 | 无 | 无 | 无 | visible/hidden | 无 |

## 5. Affordance 违约清单

| 控件 | 位置 | 视觉承诺 | 实际行为 | 可观察结果 |
|---|---|---|---|---|
| Editor 主 chrome Project | [绘制 chevron](../../../editor-app/app/product/editor_product_surface.cpp#L999) / [action 返回](../../../editor-app/app/product/editor_product_surface.cpp#L1028) | 项目选择下拉 | project 有 HitTarget/hover，但 pressed 不产生 action | 点击不打开任何选择层 |
| Materials dropdown fields | [定义](../../../engine/ui/editor_surfaces/editor_material_workspace_surface.cpp#L289) / [调用](../../../engine/ui/editor_surfaces/editor_material_workspace_surface.cpp#L459) | field + chevron 表示可展开 | 没有 HitTarget | 点击无行为 |
| Animation dropdown fields | [定义](../../../engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp#L304) / [调用](../../../engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp#L449) | field + chevron 表示可展开 | 没有 HitTarget | 点击无行为 |
| Profiler dropdown fields | [定义](../../../engine/ui/editor_surfaces/editor_profiler_workspace_surface.cpp#L281) / [调用](../../../engine/ui/editor_surfaces/editor_profiler_workspace_surface.cpp#L441) | field + chevron 表示可展开 | 没有 HitTarget | 点击无行为 |
| Editor 主菜单文字 | [File…Help 绘制](../../../editor-app/app/product/editor_product_surface.cpp#L993) | 顶部菜单名称表现为菜单入口 | ProductChrome hit target 集合只含 project/minimize/maximize/close | File/Edit/Create/… 不可点击 |

## 6. Token 旁路专项

### 6.1 统计定义

- **语义颜色**：直接 `PackSrgb` / `MakeLinearColorFromSrgb8`、局部 `Srgb` 包装及其调用。
- **透明度变换**：局部 `WithAlpha` 包装、全部调用点，以及直接 alpha mask。
- **纯白 tint sentinel**：直接 packed literal `0xFFFFFFFFU`。

在锁定生产范围内没有发现除 `0x00FFFFFFU` 与 `0xFFFFFFFFU` 之外的 8 位 packed color literal。以下数字按表达式计数，不按 `rg` 输出行计数。

### 6.2 汇总

| 分类 | 包装定义 | 包装体底层调用/掩码 | 调用点 | packed sentinel | 合计事实 |
|---|---:|---:|---:|---:|---|
| 语义颜色 | 2（`PackSrgb`、`Srgb`） | 2 次 `MakeLinearColorFromSrgb8` | 37（9 + 28） | 0 | 仅 global toolbar 与 editor product palette |
| 透明度变换 | 15 个 `WithAlpha` | 15 个 alpha mask，另有 1 个直接 mask | 106 | 0 | 121 个 `WithAlpha(...)` 表达式含 15 个定义 |
| 纯白 tint sentinel | 0 | 0 | 0 | 15 | icon tint/default tint |

### 6.3 语义颜色调用

| 文件 | 位置 | 包装/底层 | 全部调用点 | 计数 |
|---|---|---|---|---:|
| Global toolbar | [定义与转换](../../../engine/ui/editor_surfaces/editor_global_toolbar_surface.cpp#L60) | `PackSrgb` → `MakeLinearColorFromSrgb8` | [201–202](../../../engine/ui/editor_surfaces/editor_global_toolbar_surface.cpp#L201)、[339–340](../../../engine/ui/editor_surfaces/editor_global_toolbar_surface.cpp#L339)、[361](../../../engine/ui/editor_surfaces/editor_global_toolbar_surface.cpp#L361)、[406](../../../engine/ui/editor_surfaces/editor_global_toolbar_surface.cpp#L406)、[410](../../../engine/ui/editor_surfaces/editor_global_toolbar_surface.cpp#L410) | 9 calls |
| Editor product surface | [定义与转换](../../../editor-app/app/product/editor_product_surface.cpp#L203) | `Srgb` → `MakeLinearColorFromSrgb8` | [684](../../../editor-app/app/product/editor_product_surface.cpp#L684)、[738](../../../editor-app/app/product/editor_product_surface.cpp#L738)、[744–752](../../../editor-app/app/product/editor_product_surface.cpp#L744)、[777–783](../../../editor-app/app/product/editor_product_surface.cpp#L777)、[820–822](../../../editor-app/app/product/editor_product_surface.cpp#L820) | 28 calls |

### 6.4 透明度变换按文件

“调用数”排除了每个文件自己的 `WithAlpha` 定义；mask 列包含包装体 mask 或直接 mask。

| 文件 | 定义/首个位置 | 调用数 | alpha mask |
|---|---|---:|---:|
| Editor product surface | [209](../../../editor-app/app/product/editor_product_surface.cpp#L209) | 5 | 1 |
| Animation workspace | [101](../../../engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp#L101) | 13 | 1 |
| Asset Browser | [63](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L63) | 14 | 1 |
| Console | [52](../../../engine/ui/editor_surfaces/editor_console_surface.cpp#L52) | 7 | 1 |
| Context toolbar | [82](../../../engine/ui/editor_surfaces/editor_context_toolbar_surface.cpp#L82) | 4 | 1 |
| Global toolbar | [55](../../../engine/ui/editor_surfaces/editor_global_toolbar_surface.cpp#L55) | 3 | 1 |
| Inspector | [81](../../../engine/ui/editor_surfaces/editor_inspector_surface.cpp#L81) | 4 | 1 |
| Material workspace | [100](../../../engine/ui/editor_surfaces/editor_material_workspace_surface.cpp#L100) | 13 | 1 |
| Output Log | [67](../../../engine/ui/editor_surfaces/editor_output_log_surface.cpp#L67) | 7 | 1 |
| Profiler workspace | [101](../../../engine/ui/editor_surfaces/editor_profiler_workspace_surface.cpp#L101) | 13 | 1 |
| Scene Context Deck | [152](../../../engine/ui/editor_surfaces/editor_scene_context_deck_surface.cpp#L152) | 5 | 1 |
| Hierarchy | [133](../../../engine/ui/editor_surfaces/editor_scene_hierarchy_surface.cpp#L133) | 11 | 1 |
| Scene Viewport | [58](../../../engine/ui/editor_surfaces/editor_scene_viewport_surface.cpp#L58) | 4 | 1 |
| Status Bar | [56](../../../engine/ui/editor_surfaces/editor_status_bar_surface.cpp#L56) | 1 | 1 |
| Work Tray | [67](../../../engine/ui/editor_surfaces/editor_work_tray_surface.cpp#L67) | 2 | 1 |
| Scene Viewport pane | [直接 mask](../../../engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.cpp#L123) | 0 | 1 |
| **合计** | — | **106** | **16** |

全部 `WithAlpha` 调用行可由上述定义链接所在文件核对；调用分布为：Product 662/667/668/968/1764；Animation 219/229/240/253/607/616/716/717/742/749/1100/1105/1106；Asset 182/219/225/260/301/316/341/722/727/781/802/957/1081/1186；Console 123/127/182/297/374/409/487；Context Toolbar 171/368/506/639；Global Toolbar 235/277/455；Inspector 232/344/855/1222；Material 204/214/225/238/425/725/726/734/735/777/941/946/947；Output 139/143/234/399/545/547/615；Profiler 217/227/238/251/544/552/593/649/660/738/884/889/890；Deck 262/272/345/473/795；Hierarchy 234/248/420/427/435/466/478/486/557/575/576；Viewport 98/108/278/388；Status 195；Work Tray 119/266。

### 6.5 纯白 tint sentinel 全部调用

| 文件 | 调用点 | 数量 |
|---|---|---:|
| Editor product surface | [983、986](../../../editor-app/app/product/editor_product_surface.cpp#L983) | 2 |
| Animation workspace | [209](../../../engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp#L209)、[933](../../../engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp#L933) | 2 |
| Asset Browser | [743](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L743)、[938](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L938) | 2 |
| Context toolbar | [368](../../../engine/ui/editor_surfaces/editor_context_toolbar_surface.cpp#L368)、[693](../../../engine/ui/editor_surfaces/editor_context_toolbar_surface.cpp#L693) | 2 |
| Global toolbar | [431](../../../engine/ui/editor_surfaces/editor_global_toolbar_surface.cpp#L431) | 1 |
| Material workspace | [194](../../../engine/ui/editor_surfaces/editor_material_workspace_surface.cpp#L194) | 1 |
| Profiler workspace | [207](../../../engine/ui/editor_surfaces/editor_profiler_workspace_surface.cpp#L207) | 1 |
| Scene Context Deck | [1044](../../../engine/ui/editor_surfaces/editor_scene_context_deck_surface.cpp#L1044) | 1 |
| Scene Viewport pane desc | [header default](../../../engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h#L29) | 1 |
| Project Manager chrome | [43、51](../../../engine/ui/editor_surfaces/project_manager_surface.cpp#L43) | 2 |
| **合计** | — | **15** |

## 7. 非控件视觉构件

| 构件 | 类型 | 层级 | 位置 | 当前实现事实 | 颜色来源 |
|---|---|---|---|---|---|
| Panel shell | 定义 | editor_widgets | [DuctPanelHeader](../../../engine/ui/editor_widgets/duct_panel_shell.cpp) | §2.1 canvas-rect；Inspector / Workspace kind；EmptyState 仍在同文件 | token |
| Shell bar | 定义 | editor_widgets | [DuctShellBar](../../../engine/ui/editor_widgets/duct_shell_chrome.cpp#L88) | Primary/Secondary/Tertiary 三种 shell bar kind，提交背景矩形和内容槽 | token；生产锁定范围内无调用点 |
| Pane surface | 定义 | editor_widgets | [DrawDuctPaneSurface](../../../engine/ui/editor_widgets/duct_pane_surface.cpp#L114) | pane 背景、border 与 content rect 几何 | token；生产锁定范围内无调用点 |
| Panel shell | 调用 | editor_surfaces | [Inspector](../../../engine/ui/editor_surfaces/editor_inspector_surface.cpp)、[Material](../../../engine/ui/editor_surfaces/editor_material_workspace_surface.cpp)、[Animation](../../../engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp)、[Profiler](../../../engine/ui/editor_surfaces/editor_profiler_workspace_surface.cpp) | 标准 PanelHeader；Deck collapse / viewport 多段正文仍在 surface | token |
| Popup shell | 定义 | dgui | [DguiPopupScope](../../../engine/ui/dgui/dgui_controls.cpp#L819) | native popup window shell | token |
| Popup shell | 并行实现 | editor_surfaces | [Asset Browser Filter menu](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L980) | pane 内 canvas popup-like surface（仅 Filter；Add 命令菜单已迁 DguiPopupScope 文法） | token + 内联透明度 |
| Modal shell | 定义 | dgui/editor_widgets | [BeginModal](../../../engine/ui/dgui/dgui_controls.cpp#L866)、[DuctModalSurface](../../../engine/ui/editor_widgets/duct_feedback.cpp#L294)、[DuctStructuredModal](../../../engine/ui/editor_widgets/duct_structured_modal.cpp#L132) | popup 容器、MessageModal 内容与结构化 header/body/footer/sidebar 分层 | token |
| Modal shell | 调用 | Project Manager | [Settings modal](../../../engine/ui/editor_surfaces/project_manager_surface_settings.cpp#L73) | 五个 PM modal 统一消费 DuctStructuredModal；PM 保留产品内容与事务 | token |
| Raised surface | 定义 | editor_widgets | [DrawDuctRaisedSurface](../../../engine/ui/editor_widgets/duct_raised_surface.cpp#L29) | Rest/Hovered/Pressed 三态矩形 surface | token |
| Raised surface | 调用 | Global toolbar | [workspace tabs](../../../engine/ui/editor_surfaces/editor_global_toolbar_surface.cpp#L337) | Scene / Materials / Animation / Profiler tab surface | token + global toolbar 内联色 |
| Inset surface | 定义 | editor_widgets | [DrawDuctInsetSurface](../../../engine/ui/editor_widgets/duct_raised_surface.cpp#L126) | 普通 recessed field 的 fill、border 与 scale-aware border thickness | `SurfaceInset` / `Border` token |
| Inset surface | 调用 | editor_surfaces | [Context Deck](../../../engine/ui/editor_surfaces/editor_scene_context_deck_surface.cpp) / [Inspector](../../../engine/ui/editor_surfaces/editor_inspector_surface.cpp) | Deck 与 Inspector 普通 inset chrome；不包含 Inspector 专用 section relief | token |
| Divider | 定义 | editor_widgets | [DrawDuctCompactDivider](../../../engine/ui/editor_widgets/duct_compact_divider.cpp#L68) | 四条 sRGB delta bands | token-derived |
| Divider | 调用/并行实现 | product/surfaces | [main chrome divider](../../../editor-app/app/product/editor_product_surface.cpp#L987)、[Asset recessed divider](../../../engine/ui/editor_surfaces/editor_asset_browser_surface.cpp#L186) | 主 chrome/toolbar 复用 Duct divider；Asset 自有同类 bands | token-derived / 内联透明度 |
| Focus ring | 基础状态 | dgui | [text input implementation](../../../engine/ui/dgui/dgui_controls.cpp#L1260)、[native style](../../../engine/ui/dgui/internal/dgui_native_style.cpp#L91) | 输入焦点由 ImGui/DGUI style 处理；多数 canvas 控件没有独立 focus-ring 分支 | token/native |
| Selection background | 基础状态 | dgui/product | [DGUI selected state](../../../engine/ui/dgui/dgui_widgets.cpp#L257)、[product palette](../../../editor-app/app/product/editor_product_surface.cpp#L245) | DGUI role 与 product `surfaceSelected`；surface 自绘控件直接消费 palette 字段 | token，部分叠加 alpha |
| Dock tab style | 定义 | editor_widgets | [ResolveDuctDockTabStyle](../../../engine/ui/editor_widgets/duct_dock_tab_style.cpp#L20) / [layout](../../../engine/ui/editor_widgets/duct_dock_tab_style.cpp#L47) | 将 dock backdrop/selected/hover/text role 与 tab strip/drag target 几何组合 | token |
| Disabled overlay | 基础状态 | dgui/surfaces | [DGUI disabled state](../../../engine/ui/dgui/dgui_widgets.h#L28)、[global toolbar disabled](../../../engine/ui/editor_surfaces/editor_global_toolbar_surface.cpp#L220) | DGUI 具独立 disabled；surface 多以 text alpha 或不提交 hit 表示 | token + 内联透明度 |
| Hidden overlay | 调用 | Hierarchy | [hidden row](../../../engine/ui/editor_surfaces/editor_scene_hierarchy_surface.cpp#L415) | selection/hover 背景、accent rail、文字/icon 均按 hidden 状态降 alpha | token + 内联透明度 |
| Dock drop preview | native | dgui dock | [dock runtime host/pane](../../../engine/ui/dgui/dgui_dock_runtime.cpp#L857) | 由 ImGui docking 原生绘制/命中；DGUI 没有独立产品绘制函数 | native style/token mapping |

## 8. 非生产残留

以下内容被审计范围显式排除；列出是因为其仍包含可见控件/视觉实现，不代表生产调用。

| 位置 | 残留类型 | 控件/视觉事实 | 生产关系 |
|---|---|---|---|
| [multi_window_lab_render_path.cpp](../../../labs/multi_window_lab/multi_window_lab_render_path.cpp#L422) | lab 直接 ImGui UI | TreeNode、Button、Checkbox、SliderFloat、InputText、dock windows、diagnostic text | `labs/` 独立 executable；生产不依赖 labs |
| [native_chrome_lab_render_path.cpp](../../../labs/native_chrome_lab/native_chrome_lab_render_path.cpp#L230) | lab 直接 ImGui modal/control | Dirty Close Guard、Button、Checkbox、window command panel | `labs/` 独立 executable |
| [project_manager_preview_scenarios.cpp](../../../editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.cpp#L1) | preview scenario data | 枚举 projects/templates/modal/empty 等场景；没有独立绘制函数 | 复用 Project Manager 生产 surface，不是另一套视觉实现 |
| [test_dgui_dock_runtime.cpp](../../../tests/unit/dgui/test_dgui_dock_runtime.cpp#L214) | 测试直接 ImGui | 测试 host、dock builder、测试 pane、size constraints | 仅测试 native dock 行为 |
| [test_imgui_backend_gpu.cpp](../../../tests/integration/rendering/test_imgui_backend_gpu.cpp#L339) | 集成测试直接 ImGui | GPU smoke window、Text、Image | 仅 backend smoke |

没有发现已删除的 `editor_ui_preview_theme` 或 preview screenshot/golden baseline 在生产目录中继续提供视觉 token；`project_manager/preview` 仍存在的是场景数据，不是绘制实现。

## 9. 未分类发现

| 发现 | 位置 | 现状描述 |
|---|---|---|
| 主菜单 trigger 语义 | [ProductChrome File…Help](../../../editor-app/app/product/editor_product_surface.cpp#L993) | 视觉上是菜单栏文字，但没有对应 HitTarget/MenuBar 调用；既不是已工作的 popup menu，也不是普通动作按钮 |
| Viewport gizmo | [EditorViewGizmo](../../../engine/ui/editor_widgets/editor_view_gizmo.cpp#L1) / [EditorGizmo](../../../engine/ui/editor_widgets/editor_gizmo.cpp#L1) | 具有轴/面命中、hover/active 与 3D orientation 语义；不属于锁定的 20 个编号 UI 控件类别 |
| Viewport overlay chrome | [DuctViewportOverlay](../../../engine/ui/editor_widgets/duct_viewport_chrome.cpp#L12) | overlay label/action 组合，介于 toolbar、status 与 viewport-specific chrome 之间 |
| Native menu bar abstraction | [DguiMenuBarScope](../../../engine/ui/dgui/dgui_controls.cpp#L1112) | DGUI 有定义，生产范围没有调用；Editor 主菜单没有走该 abstraction |

## 10. 验证记录

### 10.1 初始盘点边界

任务开始 SHA 为 `9a2b5aeb0763b8666238a44261a83823d415bb89`。`4838cc60` 建立目录裁决权，
`340b8e3d` 提交初始生产控件盘点；初始盘点提交不包含 C++ 改动。后续 V1 实现与验证见第 11 章。

### 10.2 链接口径

本文所有源码位置使用从 `docs/reference/editor-ui/` 出发的 Markdown 相对路径和 `#L` 行锚；
不存在纯文本 `file.cpp:123` 作为唯一定位。

## 11. 批 V1 后状态

### 11.1 提交链与产品路径

V1 实现与本次验证基线为 `f3a51fa472e1bdb453b83a4f0719121af00cc59f`；开始补录证据前，
`codex/editor-ui-preview` 与 `origin/codex/editor-ui-preview` 指向同一 SHA。V1 从任务基线到该
实现基线的提交顺序为：

```text
4838cc60 docs(editor-ui): establish visual language authority
340b8e3d docs(editor-ui): inventory production control language
83d151f4 docs(editor-ui): correct asset add control classification
699f3bdb docs(editor-ui): define dropdown selection language
171f3a97 feat(editor-ui): add ordinary dropdown selection control
6597f57f fix(editor-ui): make output channel a real dropdown
d1a915c8 docs(editor-ui): classify angle step as ordinary select
5a6082c8 fix(editor-ui): unify ordinary dropdown selections
611bfb58 docs(editor-ui): clarify contextual control contracts
f3a51fa4 fix(editor-ui): restore contextual controls and dismiss feedback
```

当前真实路径为：产品 model → `editor_surfaces` → `editor_widgets::DuctSelect` → 稳定 option
identity → owning typed intent → finalized frame → dispatcher。控件不拥有产品当前值；打开、浏览和
取消 popup 不提交；backend 拒绝仍沿显式错误路径返回。Debug Configuration、临时 Settings、
Asset Browser Filter 与纯展示字段继续遵守 catalog 中的分类边界，不被普通 select 迁移吞并。

### 11.2 2026-08-10 自动验证证据

- 当前 HEAD 重新执行 MSVC + Ninja configure 成功；完整编译产物生成后，单次非重叠增量复核返回
  `[1/1] Verifying Duct UI theme icon roles are up-to-date`，watchdog exit code 为 0。
- V1 定向 CTest：`284/284` 通过，0 失败；覆盖 `editor_widgets`、`editor_surfaces` 与受影响的
  Project Manager / Editor product contract 路径。
- 宽门 CTest：`ctest ... -R "editor|widgets|manager"` 为 `752/752` 通过，0 失败。
- `check_ui_architecture_boundaries.py --root .` 与 `check_include_boundaries.py` 均报告无违规；对应
  UI 架构 checker pytest 为 `42 passed`。
- Editor icon atlas `--check` 通过，对应 pytest 为 `28 passed`。
- 生产范围有 8 处 `DuctSelect` 调用；`editor_surfaces` 与 `editor-app` 中直接
  `dgui::SelectOption(` 为零；旧式 selected index/option 加一取模与“cycle next”模式 grep 为零。
- catalog 特例与恢复路径仍可定位：`editor.global_toolbar.settings`、
  `editor.asset_browser.filter`、`ProjectManagerDismissOperationFeedback` 均存在于真实产品路径。

### 11.3 人工验证状态

人工门已于 **2026-08-10 由用户明确确认通过**。该结论来自用户人工验收，不由上述自动化结果
代替；确认范围按既定清单记录为：

- Project Manager 的 Settings 与 Project Sort；Editor 的 Asset Sort、Console Context、Output
  Channel、Inspector Enum、Context Toolbar Grid/Angle 和 Context Deck choices 均实际打开、浏览、
  取消、选择一次；确认普通下拉观感统一且不再点击循环。
- Debug Configuration 保持独立强调样式；Settings 齿轮临时 UI Scale 与 Asset Filter 图标入口的
  catalog 特例未被普通 select 覆盖。
- Scene Context backend 未接通项只在提交选择时显示现有显式错误；打开、浏览、取消不报错。
- Project Manager operation feedback 分别通过标题栏关闭、`Dismiss`、Escape 关闭；每次只关闭
  一次且下一帧不重新出现；Reset Recent List recovery 能结束 feedback 后进入确认流程。

### 11.4 V2 前置裁定

V2 开工时曾把 Primary、Secondary、Danger、Ghost 误当成全局视觉变体；用户检查真实界面后否决了
这种做法，并明确裁定“统一语义，不抹平视觉语言”。当前唯一有效规则是：动作角色为 Primary、
Secondary、Utility；操作后果独立为 Normal、Destructive Entry、Destructive Commit；disabled、
selected、default focus、hover、pressed 正交。具体画法必须来自 catalog 登记的区域视觉族。V1 的
Select 语义与该二维动作模型没有冲突；V1 人工门已经用户确认关闭；本次纠偏不授权提前处理
V3/V4 范围。

## 12. 批 V2 后状态

### 12.1 提交链与真实产品路径

V2 在 V1 已关闭的前提下按逻辑单元提交：

```text
a72e45b5 docs(editor-ui): close V1 gate and define action semantics
0c00fe52 feat(editor-widgets): unify dialog button semantics
1c116b79 feat(editor-widgets): promote structured project manager modals
e8c66eda refactor(editor-surfaces): consume unified action buttons
23944a73 refactor(editor-surfaces): remove obsolete PM action palette
79b2d3f4 docs(editor-ui): record V2 modal and action convergence
7994fc8d docs(editor-ui): separate action semantics from presentation
85030167 refactor(editor-ui): separate action semantics from visual families
9d49b34d feat(editor): add console visual review route
```

动作按钮真实路径为：产品/surface 显式提交 `DuctActionSemantics{role, effect}` → 共享控件或 catalog
登记的区域 presenter → owning typed intent / 产品 dispatcher。`DuctButton` 是共享语义入口之一，
不是必须覆盖所有区域的单一皮肤。Project Manager、Asset Browser、Console/Output 与 Workspace
Empty 恢复迁移前视觉族，但不再持有本地产品 tone/语义枚举，也不从颜色反推动作后果。

Modal 真实路径为：产品持有 popup 生命周期、Esc/Enter、表单状态与关闭事务；MessageModal 使用
`DuctModalSurface + DuctDialogButtonRow`；Settings、New Project、Save Template、Confirmation、
Feedback 五个 Project Manager modal 使用 `DuctStructuredModal` shell。被替代的 PM 自绘 modal
结构与局部 modal 关闭钮绘制已经删除；footer 的区域视觉由共享语义驱动的 PM presenter 保留。

Console 的正常产品服务投影仍明确返回 `Unavailable`。开发参数
`--editor-console-visual-review --project <path>` 只在正式 `EditorProductSurface` 布局中注入 app-private
确定性样例状态，便于审查真实 Console surface；Release 构建和无项目启动拒绝该参数。该入口不安装
command service，也不改变产品 readiness 结论。

同样，`--editor-scene-visual-review --project <path>` 只为人工验收向正式 Workspace 的 Hierarchy
与 Inspector surface 提供 app-private 确定性模型。fixture 只持有 Hierarchy 审查交互以及 Inspector
section 折叠和滚动；Inspector 属性编辑明确拒绝。它不写入 `SceneWorld`、项目文件或任何持久化状态；
无参数和普通 `--project` 启动仍只投影真实 SceneWorld 数据。Release、无项目和 Project Manager preview
组合均明确拒绝该参数。

`--editor-asset-browser-visual-review --project <path>` 为 Asset Browser 提供独立的 app-private
确定性目录、资产与 UI state，使 source tree 和 content 两处在正式 Workspace composition 中同时
形成真实 overflow，供人工检查 wheel 与 thumb drag。fixture capabilities 对 Import/Create 等真实 IO
动作保持 fail-closed，所有 Asset Browser typed intents 只回到 fixture owner，不进入真实项目 dispatcher。
无该参数时，Asset Browser 仍只消费项目 `Content` 扫描结果；Release、无项目和 Project Manager
preview 组合均明确拒绝该参数。

### 12.2 2026-08-10 自动验证证据

- MSVC + Ninja 默认全目标图完成重链，随后增量复核为 no work，exit code 为 0。运行时 DLL 复制步骤仍报告
  `HvsiFileTrust.dll;PdmUtilities.dll` unresolved warning，因此本节不把成功编译替代为人工启动证据。
- 语义/视觉纠偏后的定向 CTest：`ctest ... -R "editor_widgets|editor_surfaces|project_manager"`
  为 `334/334` 通过，0 失败；Console 视觉入口的 bootstrap / utility pane 定向门为 `28/28` 通过。
- 最终宽门 CTest：`ctest ... -R "editor|widgets|manager"` 为 `761/761` 通过，0 失败；其中
  `editor_app` 327 项、`editor_surfaces` 175 项、`editor_widgets` 52 项。
- `check_ui_architecture_boundaries.py --root .` 与 `check_include_boundaries.py` 均报告无违规；两类
  checker pytest 合计 `48 passed`。
- grep 门为零：`DuctButtonVariant`、`DuctButtonDangerEmphasis`、`ProjectManagerButtonTone`、
  `dangerEmphasis` 与被替代的 PM `ModalHeader` / `ModalFooter` 结构均无匹配。catalog 明确允许的
  区域 presenter 仍存在；检查目标是“无局部产品语义”，不再错误要求“无局部视觉绘制”。
- `git diff --check` 通过。

### 12.3 人工验证状态

自动门已经关闭，人工门尚未由用户确认，不能用测试替代。待验清单保持任务原文边界：

- Project Manager 的 Settings、New Project、Save Template、Confirmation、Feedback 五个 modal
  各打开、操作、关闭一次，确认标题栏关闭、Esc/Enter 与产品事务无回退；
- Editor Unsaved Changes 完整走一次 Save / Discard / Cancel；
- 检查 Primary / Secondary / Utility 与 Destructive Entry / Commit 对应视觉族的 hover / pressed /
  disabled，确认迁移前的区域视觉语言已经恢复，语义映射没有回退。

正式 `duct_editor.exe` 已通过 Console visual-review 参数进入真实 Editor 布局并保持响应。人工审查
暴露的 D3D12 transient texture 状态复用错误已在 12.5 所列修复中关闭；同一正式 D3D12 项目入口受控
运行 15 秒保持存活，随后仅由验证脚本按精确 PID 停止。该启动事实不等于用户视觉验收。

人工门确认前，V2 代码与自动验证完成，但不记录为“人工验收完成”。确认后应停止并等待 V3 指令。

### 12.4 范围边界

本批没有迁移窗口 chrome、选中色、scrollbar，也没有执行 token 全面收敛。PM 主窗口关闭 hover
仍保留既有 `dangerHover` 产品路径；它属于后续 V3 chrome 范围，不由本批改动。

### 12.5 人工审查问题修复

V2 自动门之后的人工审查发现了七组真实问题，已按根因分开提交：

```text
7024c6ea fix(rendering): preserve transient states across pool reuse
cf972c3f fix(editor): commit toolbox expansion geometry atomically
f66d26cb fix(platform): discard unowned SDL pointer events
c38bac34 fix(editor-ui): show live output log diagnostics
1f9af741 fix(dgui): snap text to framebuffer pixels
ddb97d80 test(dgui): honor transparent surface semantics
930bc933 fix(editor-ui): add high-density functional icons
bdd7e390 fix(editor): scale minimum window with UI
```

- Output Log 的 Error / Warning 数字改为真实模型计数；折叠行显示完整错误的首行根因，不再把多行
  `FormatError` 垂直居中后裁掉首行。Console visual-review 仍只是正式布局内的确定性审查数据入口。
- SDL 无 mouse focus 时产生的 zero-window pointer event 作为明确的 unowned input 丢弃，不再由
  Platform 与 GameLoop 重复报警；zero-window keyboard/window/text event 仍显式报错并携带事件类型。
- Toolbox 展开事务先验证目标 geometry 与持久化，再原子提交状态；native geometry 尚未追上目标宽度的
  单帧只画 rail，不再把非法宽度传给 `DuctSelect`。
- D3D12 transient pool 保存实际 physical state，并只在 submit 成功后提交新状态；失败/abort 回滚
  pending state，下一帧首 barrier 不再错误地把复用资源当作 `Undefined`。
- DGUI 文字在 native draw boundary 按 framebuffer 物理像素吸附；99 个功能图标增加同源 SVG 的
  1x / 2x atlas variant，并按 `framebuffer scale × user scale` 选择密度档。125% / 150% 用户缩放不会
  再把 1x 图标放大采样；几何、字号、颜色和区域视觉族未改变。
- Editor 最小窗口约束与用户缩放共用一份 policy：Auto/100%、125%、150% 分别为 `960×640`、
  `1200×800`、`1440×960`。scale transaction 在 UI generation rebuild 前更新约束，恢复窗口不能
  回到容纳不下 Tool Rail 的旧 normal placement；Tool Rail 视觉、顺序和动作没有重排或隐藏。
- 自动证据：UI runtime / DGUI / editor widgets / editor surfaces 为 `322/322`；
  `ctest -R "editor|widgets|manager"` 为 `764/764`；window scale / bootstrap / Tool Rail 定向门为
  `33/33`；frame graph 与 SDL 定向门为 `206/206`；icon
  generator `--check` 通过且 pytest 为 `28 passed`；两类边界 checker 无违规，checker pytest
  `48 passed`；`git diff --check` 通过。

上述关闭的是错误与栅格清晰度实现问题；125% / 150% 的最终肉眼清晰度以及五个 PM modal、Unsaved
Changes 三分支仍保留为用户人工验收，不以自动门冒充完成。

## 13. UL-10 Surface Migration A（2026-08-16）

UL-10 的自动化迁移已闭环，人工视觉验收仍为 **pending**，不能以测试替代：

- Hierarchy：`EditorSceneWorkspaceComposer → DrawEditorSceneHierarchy → DuctScrollbarKind::Hierarchy → EditorSetSceneHierarchyScrollIntent`；surface 保留 overflow、gutter reveal、wheel、physical offset 与 tree-domain 自绘。
- Console：`EditorSceneWorkspaceComposer → DrawEditorConsole → DuctScrollbarKind::WorkTray → EditorSetConsoleScrollIntent`；command line 仍是领域 `DguiTextInput`，不是 `DuctSearchField`。
- Asset Browser：`EditorSceneWorkspaceComposer → DrawEditorAssetBrowser → DuctScrollbarKind::AssetBrowser → EditorSetAssetBrowserSourceScrollIntent / EditorSetAssetBrowserContentScrollIntent`；source/content 两处各自保留 logical offset、wheel 与 typed intent。
- Output Log 明确未纳入 UL-10；其 Work Tray scrollbar 与 auto-scroll 行为留在既有路径，后续按 UL-11 边界复评。
- UL-9 不在本批实现，记录为 `deferred until post-UL-10 reassessment`；本批未新增 Row/Column/Layout API。
