# Batch PM3 — Project Manager 正式 UI Cutover 可执行规范

状态：已完成并通过用户最终人工视觉批准（2026-07-15）

Authored against repository baseline: branch `codex/project-manager-chrome-visual-pass`,
commit `cc18d121 fix(editor): harden product ui host state contracts`

视觉基准：用户当前可见并已人工批准的 `duct_editor --pm-visual-preview` fake preview。
用户是视觉是否正确的最终裁决者；截图、hash、capture script 只能提供辅助证据，不能否决或
代替用户判断，也不得阻塞本批次主线。

阶段决策：PM3 **有意**让无项目正式入口先使用 app-owned mock catalog / mock interaction，
不在同一批次接入真实 `ProjectManagerController`、`EditorProjectIndex`、Template Catalog、
Settings persistence 或文件系统工作流。这是用户为控制步幅作出的明确决定，不得被执行者
“顺手补全”。PM3 完成后只能宣称 **production renderer cutover 完成**，不能宣称
Project Manager workflow production-ready。

## 0. 执行者契约

本文档可能交给 secondary model 执行。修改代码前必须：

1. 阅读 `AGENTS.md`、`docs/architecture/CODEBASE_REALITY.md`、相关 editor UI 架构文档、
   engineering coding guidelines 与 `docs/README.md`。
2. 重新核对 Section 3 的仓库事实。事实偏移时停止并先修订本规范，不得自行改方向。
3. 严格按 Section 5 的 Execution Unit 顺序执行；每个 Unit 是独立 review/人工验收点。
4. 只执行用户当前明确批准的一个 Unit。不得因为后续 Unit 已写在本文而连续执行。
5. 保留 worktree 中与本批次无关的用户修改。

### 0.1 铁律

1. **现有 preview renderer 的可见结果就是视觉规格，不是参考。** 迁移原则是“数字不动、
   绘制算法不重写、所有权逐步换人”。
2. **禁止用现有 generic widget 重拼 oracle。** 不得用 `DuctButton`、`DuctProjectRow`、
   `DuctPanelShell` 等替换 preview 专属绘制 kernel，不能接受“看起来差不多”。
3. **用户人工观察是视觉 gate。** 每个 Unit 完成后由用户运行并观察当前页面；自动截图或
   pixel diff 可在工具可靠时补充，但不是执行前置条件，也不能代签。
4. **一次只改变一种 owner。** 数据移动、state/intent 分离、入口 cutover、旧代码删除、
   符号/文件改名必须分属不同 Unit。
5. **不做兼容 shim。** 但删除旧契约只能发生在新路径已经人工验收后，不能提前删除。
6. **mock 动作不得谎报成功。** mock handler 只允许更新 in-memory UI state、开关 modal、
   记录 typed intent 或显示明确的 unavailable 状态；不得声称项目、模板、目录或设置已持久化。
7. 当前 oracle 已完整通过 DGUI 绘制。若执行中发现必须新增 DGUI primitive，立即停止 PM3，
   把该 primitive 拆成独立 foundation batch；不得在 cutover diff 中扩 DGUI 公共 API。
8. PM3 内不把 preview kernel 下沉 `duct_editor_widgets`，不合并 `DuctButton` 家族，不调整
   Theme token，不清理 magic geometry，不“顺手统一”padding/圆角/字号。
9. `ProjectManagerVisual*` 符号和文件改名一律放在最后；在 renderer/model/intent/入口尚未稳定
   前禁止制造机械 rename diff。

## 1. 目标与非目标

### 1.1 目标

- 把已批准的 fake preview renderer 转正为唯一 Project Manager renderer。
- 无项目正式入口先使用 app-owned mock catalog，呈现与 oracle 相同的 navigation、toolbar、
  project row、template card、detail panel、status bar、modal、chrome 与响应式布局。
- `--pm-visual-preview` 与正式入口最终共用同一 renderer；区别只在启动 scenario/capture 辅助开关。
- engine surface 只消费 borrowed presentation view；不拥有 fake project/template catalog。
- surface 只更新 transient UI state并产生 typed intent；不执行 IO、controller、platform dialog
  或 application lifetime 决策。
- 旧 generic-widget Project Manager renderer 在 cutover 人工验收后删除。

### 1.2 非目标

- 不接真实 `ProjectManagerController`、`EditorProjectIndex`、Template Catalog 或 Settings。
- 不实现 project/template create、rename、duplicate、delete、save、scan、update 等真实操作。
- 不把 Project Manager 专属控件通用化为 editor widgets。
- 不重做 Theme/DGUI，不根据旧正式 UI 调整 oracle。
- 不修 capture tooling；如需处理，另立工具 batch。
- 不删除 `--pm-visual-preview`。

## 2. 范围与长期边界

### 2.1 PM3 范围内

- 为现有 oracle 做 owner classification，并由用户批准。
- 把 immutable fake project/template catalog 移到 `editor-app` mock provider。
- 为 renderer 增加 provider-neutral borrowed content view。
- 明确 app-owned transient surface state 与 typed external intent 边界。
- 正式入口切到 mock-backed oracle renderer，并统一正式/preview chrome composition。
- 人工验收后删除旧 generic Project Manager renderer 及其 app adapter。
- 更新 CMake、public compile consumer、unit tests、UI boundary checker 和相关架构文档。
- 最后独立执行 `ProjectManagerVisual*` / `project_manager_visual_preview_*` 转正命名。

### 2.2 PM3 之后

- 真实数据/IO adapter 是独立 PM5 候选批次。
- Theme/Widget 提取是独立候选批次，必须先重新判断哪些概念真的跨页面共享；不得预设所有
  preview kernel 都要与现有 `DuctButton` 家族合并。

## 3. 已核实的仓库事实（2026-07-14）

1. oracle 已位于 `engine/ui/editor_surfaces/`，通过 `DguiFrame` / `DguiCanvas` 绘制，没有
   app-local ImGui/native escape：
   - `project_manager_visual_preview_surface.{h,cpp}`：页面 composition 与 transient state；
   - `project_manager_visual_preview_controls.{h,cpp}`：PM 专属 control kernels；
   - `project_manager_visual_preview_layout.{h,cpp}`：纯布局 resolver；
   - `project_manager_visual_preview_style.{h,cpp}`、`runtime.{h,cpp}`：主题绑定和字体绑定。
2. immutable fake content 仍嵌在 `project_manager_visual_preview_surface.cpp`：
   `FakeTag`、`FakeProject`、`FakeTemplate`、`kProjects`、`kTemplates`。
3. `ProjectManagerVisualPreviewState` 把 tab/filter/selection、modal、settings/form draft 与
   confirmation 状态放在同一个 transient struct 中；对象实例已由 app-private
   `ProjectManagerVisualPreviewRoute` 持有。PM3 不把它误判为 engine-owned persistent state。
4. `DrawProjectManagerVisualPreview(...)` 当前返回 `Result<void>`，没有正式 surface-level
   typed external intent result；这是 catalog 移动后的下一处边界工作。
5. `project_manager_responsive.{h,cpp}` 不是旧丑 UI 的专属文件。oracle layout/controls 直接使用
   `ProjectManagerResponsiveClass` 和 `ResolveProjectManagerResponsiveLayout()`，PM3 必须保留它。
6. 正式入口当前在 `ProjectManagerRenderPath::Impl::DrawManager` 中二选一：preview route 与
   `BuildSurfaceViewModel()` + `DrawProjectManagerSurface()` + `HandleSurfaceAction()`。
7. 旧 generic surface 由 `project_manager_surface*`、`project_manager_surface_actions_internal*`
   和 `editor-app/project_manager_surface_adapter*` 组成；它消费现有 editor widgets。
8. `engine/ui/editor_surfaces/CMakeLists.txt` 显式列举所有 PM source；public compile consumer
   直接 include 旧 `project_manager_surface.h`。
9. `tools/check_ui_architecture_boundaries.py` 硬编码旧 surface allowlist、preview tokens、preview
   allowed prefix。文件/符号转正时必须同步更新，不能只“运行 checker”。
10. visual matrix/capture 工具存在，但当前用户人工确认的可见 oracle 才是批准依据。
11. 当前 renderer 绘制了多项可点击但未向 surface 返回的动作：Import、Scan Folder、Open
    Project、Open Folder、Duplicate、Rename、Open Template Folder、Check for Updates 与两个
    path-field Browse。它们的 hit result 当前被 control/surface 丢弃。
12. New Project 的 Create、Save as Template 的 Save、Remove/Delete confirmation 的 Confirm
    当前与 Cancel 一样只关闭 popup，没有可区分的 external-effect result。Unit 01B 不能沿用
    这种含混结果。
13. Settings modal 没有 Save/Apply gesture；language/scale/startup/update-channel/auto-check 和
    default-location edit 当前只修改 route-owned transient state。PM3 没有仓库证据可决定未来是
    即时持久化还是关闭时提交，因此不得在本批次发明 Settings persistence intent。
14. `tools/check_ui_architecture_boundaries.py` 的 app-owned mock token 仍写着旧的
    `ProjectManagerMockDataSource` / `ProjectManagerPreviewScenario`；Unit 01A 引入实际 mock catalog
    名称时必须同步加精确规则和 checker test，不能等到最终 rename 才处理。

## 4. 目标架构与所有权

```text
editor-app
  ProjectManagerVisualMockCatalog    immutable fake fixture owner
  ProjectManager surface-state object transient instance owner
  ProjectManagerVisualMockIntentHandler records mock-only unavailable outcomes
       |
       v borrowed view + mutable transient state
duct_editor_surfaces
  Project Manager renderer           exact existing visual composition
  PM-specific control kernels        stay beside the surface in PM3
  responsive/layout/style binding    no native UI types, no IO
       |
       v
duct_dgui -> ui_runtime/theme -> private native backend
```

### 4.1 Owner classification ledger（Unit 00 结论）

| 当前符号/数据 | 当前 owner | PM3 目标 owner | Unit 00 disposition |
|---|---|---|---|
| `FakeTag` / `FakeProject` / `FakeTemplate`、`Projects()` / `Templates()` | engine surface `.cpp` | app-private mock catalog | Unit 01A 移动，engine 不留副本 |
| status constants 与 new-project/save-template 中 fixture/version copy | layout/surface | app-private mock catalog，经 borrowed summary view 暴露 | Unit 01A 移动可变内容；按钮标题、section label 等 UI copy 留在 renderer |
| `TemplateSource`、tag tone、project/template presentation shape | surface/controls private types | `duct_editor_surfaces` 的 borrowed presentation contract | 只表达绘制需要，不成为 project domain/persistence model |
| `ProjectManagerVisualPreviewState` type | engine surface header | 保持 engine-declared transient type | PM3 前半段不拆字段、不换语义 |
| `ProjectManagerVisualPreviewState state_` instance | app-private route | app-private route | 保持；不是 engine persistent owner |
| scenario parse/initialize | editor-app preview folder | editor-app dev-only scenario owner | 保持；只 seed transient state，不拥有 renderer/content |
| surface `DrawContext`、popup IDs、geometry constants、draw helpers | engine surface `.cpp` | engine surface private implementation | 保持原位、原值、原算法 |
| controls desc/result 和 `DrawProjectManagerVisual*` kernels | engine controls | engine PM-specific controls | 保持；Unit 01B 只补回被丢弃的 click result |
| layout/style/runtime/responsive | engine surfaces | engine surfaces | 全部保留；`project_manager_responsive.*` 不删除 |
| custom chrome draw result | engine surface -> app route | 现有 typed chrome boundary | 已闭合；继续由 route 执行 window action，不并入 PM content intent |
| old generic surface/model/actions + app adapter | engine/app | 临时 rollback path | Unit 02 人工验收前保留，Unit 03 才删除 |
| PM-specific button/row/card/modal kernels | engine surfaces | PM3 保持 engine surfaces | 仅记为 PM4 候选，不在 PM3 提取 widget/theme |
| DGUI canvas/control/style/popup primitives | `duct_dgui` | `duct_dgui` | 现有能力足够；PM3 不扩公共 API |

### 4.2 Borrowed content view ledger（Unit 00 结论）

Unit 01A 拟新增 `project_manager_visual_preview_model.{h,cpp}`，名称保持 preview 阶段词汇，
Unit 04 再机械转正。该文件只放 presentation contract 与纯 validation，不放 fixture。

| 拟用 type | 字段 | owner / lifetime |
|---|---|---|
| `ProjectManagerVisualTagView` | `label`, `tone` | type 属于 surfaces；text 借自 app catalog |
| `ProjectManagerVisualProjectView` | `stableId`, `name`, `path`, `meta`, `status`, `statusTone`, `favorite`, `missingPath`, `tags`, `engineVersion`, `created`, `lastEdited`, `projectType` | type 属于 surfaces；所有 text/span 借自 app catalog |
| `ProjectManagerVisualTemplateSource` | `BuiltIn`, `Custom` | presentation-only enum；不冒充未来 template domain enum |
| `ProjectManagerVisualTemplateView` | `stableId`, `name`, `category`, `descriptionLine1`, `descriptionLine2`, `engineVersion`, `source`, `tags`, `includes` | type 属于 surfaces；所有 text/span 借自 app catalog |
| `ProjectManagerVisualSummaryView` | `statusEngineText`, `projectCountText`, `lastScanText`, `updateActionLabel`, `templateCountText`, `newProjectEngineText`, `customTemplateEngineText` | exact fixture/version copy；借自 app catalog |
| `ProjectManagerVisualContentView` | `projects`, `templates`, `summary` | non-owning aggregate，只在一次 draw 内有效 |

合同规则：

- text 采用 borrowed `std::string_view`；在一次 draw 调用内有效。凡需传给现有 DGUI
  `const char*` select API 的 text，catalog 必须保证底层 NUL-terminated；surface 不保存其
  `data()`、span 或 view 到下一帧。
- `ValidateProjectManagerVisualContentView(...)` 在 draw 入口先验证：project/template collection
  非空；必需 text 非空；stable ID 非空且在各自 collection 内唯一；span size 符合 presentation
  capacity；project tags 不超过当前可见容量 4、template tags 不超过 2、includes 不超过 4。
- 非空 collection 是 PM3 approved oracle 的显式前置条件，不是假装完整的真实 workflow。
  空 recent-project/template UX 属于 PM5 的产品决策；Unit 01A 不自行设计 empty state。
- select label projection 从对应 view 的 `name` 生成，禁止在 surface 再维护一份
  `kProjectNames` / `kTemplateNames` 文本 SSOT。集合长度不以 row index 充当 identity。
- mock catalog 继续提供现有 `preview.project.*` / `preview.template.*` IDs。它们只在 mock/session
  域稳定，不持久化、不映射路径 hash、不冒充未来 project/template GUID。
- `ProjectManagerVisualContentView` 是 renderer presentation contract，不是 PM5 的业务实体模型；
  PM5 adapter 只能映射到它，不能反向让 engine surface 依赖 controller/index/template service。

### 4.3 Transient state ledger（Unit 00 结论）

| state group | 现有字段 | PM3 语义 |
|---|---|---|
| navigation/selection | `activeTab`, `selectedIndex`, `selectedTemplateIndex`, `templateFilter`, `sortPreset`, `detailDrawerOpen` | app-owned session cursor；允许按 view 边界 clamp；不得出现在 external intent |
| query buffers | `searchBuffer`, `templateSearchBuffer` | renderer-local filter/display draft；不持久化 |
| modal visibility | `settingsOpen`, `newProjectOpen`, `saveTemplateOpen`, `confirmationOpen` | 一次最多一个 active modal；open/close/cancel/Escape 是本地 transition |
| settings mock state | language/scale/startup/update-channel/auto-check/default location | PM3 仅 session-local mock；不 emit persistence intent，不宣称保存 |
| new-project draft | template index、initialized、name、location | 本地 draft；只有 enabled Create gesture 才生成 owning external intent |
| save-template draft | source index、name、description、include flags | 本地 draft；Project Manifest 始终 included；只有 enabled Save 才生成 owning intent |
| confirmation | `pendingConfirmation`, `pendingConfirmationIndex` | 本地 pending state；Confirm 时必须先验证 index，再解析 stable ID；非法 index 返回 `InvalidData`，不得 clamp 后作用于另一项 |

Settings persistence 是明确 deferred decision：当前 UI 没有 Save/Apply contract，PM3 只保持 mock
session 行为。PM5 若接真实 Settings，必须先由用户确认“即时应用”还是“提交应用”，不得把当前字段
变化误读为已批准持久化语义。

### 4.4 External intent ledger（Unit 00 结论）

Unit 01B 使用 owning payload，拟用
`ProjectManagerVisualExternalIntent = std::variant<...>` 与
`ProjectManagerVisualSurfaceResult { std::vector<ProjectManagerVisualExternalIntent> intents; }`。
不使用 `ActionKind + stableId + text` 万能袋，避免 kind/payload 不匹配的非法状态。surface 在返回前
复制 stable ID 和 draft text；app handler 不持有 state buffer/view borrow。

| visual gesture | typed variant / payload | 当前行为 | PM3 mock outcome |
|---|---|---|---|
| Import | `RequestImportProject` | click 被丢弃 | 记录 unavailable；不发 native dialog |
| Scan Folder | `RequestScanFolder` | click 被丢弃 | 记录 unavailable；不扫描 |
| Open Project | `OpenProject { projectId }` | click 被丢弃 | 记录 unavailable；不 handoff/quit |
| Open Folder | `OpenProjectFolder { projectId }` | click 被丢弃 | 记录 unavailable；不调用 platform shell |
| Duplicate | `RequestDuplicateProject { projectId }` | click 被丢弃 | 记录 unavailable；不复制 |
| Rename | `RequestRenameProject { projectId }` | click 被丢弃 | 记录 unavailable；不改 catalog |
| New Project -> Create | `CreateProject { templateId, projectName, parentLocation }` | 与 Cancel 一样关 modal | 保持既有 close transition，记录 unavailable；不建目录/项目 |
| Save as Template -> Save | `SaveProjectAsTemplate { sourceProjectId, name, description, includeContent, includeConfig, includeDefaultScene }` | 与 Cancel 一样关 modal | 保持既有 close transition，记录 unavailable；manifest inclusion 为不变量，不放可选 flag |
| Remove confirmation -> Confirm | `RemoveProject { projectId }` | 与 Cancel 一样清 confirmation | 清本地 confirmation，记录 unavailable；不改 catalog |
| Open Template Folder | `OpenTemplateFolder { templateId }` | click 被丢弃 | 记录 unavailable；不调用 platform shell |
| Delete Template -> Confirm | `DeleteTemplate { templateId }` | 与 Cancel 一样清 confirmation | 清本地 confirmation，记录 unavailable；不改 catalog/files |
| Check for Updates | `CheckForUpdates` | result 被 surface 忽略 | 记录 unavailable；不做网络/更新检查 |
| default/new-project location Browse | `BrowseProjectLocation { target }`，target 为 `DefaultLocation` 或 `NewProjectLocation` | press 被 control 丢弃 | 记录 unavailable；不发 native dialog、不改 buffer |

明确不进入 external intent 的动作：tab/filter/sort/search、row/card selection、drawer open/close、
modal open/close/cancel/Escape、field typing、include checkbox、settings mock fields。Chrome 的
minimize/maximize/close 已有独立 typed result，保持原边界。

失败与顺序规则：

- draw/content validation/DGUI 失败继续返回 `Result::Err`；不得为了 mock 演示静默 fallback。
- 每个 intent variant 自身表达完整 payload；ID-bearing intent 必须复制 view stable ID，禁止 raw
  index、path hash、runtime handle。
- app-private `ProjectManagerVisualMockIntentHandler` 只记录 last intent/outcome 并产生可测试的
  `Unavailable` 结果；可写诊断日志，但不得显示 success copy、修改 catalog、执行 IO 或退出应用。
- 保持 oracle 当前 popup close/open、geometry 与 copy；“记录 unavailable”本身不新增页面 banner，
  避免 Unit 01B 借错误反馈之名改视觉。真实可见错误 UX 留给 PM5 产品设计。

### 4.5 Dependency and verification impact ledger（Unit 00 结论）

| area | 最早受影响 Unit | 必须同步的事实 |
|---|---|---|
| `engine/ui/editor_surfaces/CMakeLists.txt` | 01A | 显式加入 preview model `.h/.cpp`；保留 responsive 和全部 oracle 文件 |
| `editor-app/app/CMakeLists.txt` | 01A | 显式加入 app-private mock catalog；01B 再加入 mock handler（若独立文件） |
| preview route/scenarios | 01A/01B | app-private mock module 持有 process-lifetime immutable catalog storage；route 借用 content view 并持有 state/handler；scenario 只 seed state，capture flags 不变 |
| `tests/unit/editor_surfaces` | 01A/01B | content validation、borrow/capacity、stable-ID、intent payload/invalid-index tests；现有 layout/style tests 保留 |
| `tests/unit/editor_app` | 01A/01B | mock catalog fixture、scenario 和 mock unavailable handler tests；旧 controller tests 保留 |
| public compile consumer | 01A | 新 presentation header 加入 compile coverage；旧 surface include 到 Unit 03 才移除 |
| UI boundary checker + tests | 01A、03、04 | 01A 先保护实际 mock catalog token/path；03 收口 single renderer；04 同步最终 rename，不放宽规则 |
| old generic surface/adapter tests | 03 | cutover 人工批准前继续编译；删除旧路径时才删/改 |
| architecture/reference docs | 04 | 最后同步 production renderer + mock-backed workflow 事实；Unit 00 不改事实文档 |
| visual capture tools | none in PM3 | 可选辅助，不修、不作为 gate；命令行 scenario 入口保留 |

## 5. Execution Units

### Unit 00 — Owner/contract ledger（已执行，等待用户审批）

类型：只读分析 + 更新本计划；不修改 C++、CMake、checker、测试或截图工具。

1. 逐个阅读 preview surface/controls/layout/style/runtime、route、scenario 与旧正式入口。
2. 把每个相关 type/function/static data 分类为：
   - immutable mock content → editor-app mock catalog；
   - transient surface state → app-owned instance / surface-declared type；
   - external effect → typed intent；
   - PM-specific drawing/layout → 保留在 editor surfaces；
   - Theme/Widget candidate → 仅记录，PM3 不移动；
   - DGUI primitive → 已有能力，仅引用，不扩 API。
3. 在本计划追加字段级 content-view ledger 和完整 external-intent ledger，写出拟用类型名、字段、
   owner、borrow lifetime、stable-id 规则与 invalid-state 行为。
4. 核对 `project_manager_responsive.*`、CMake、compile consumer、checker、相关 tests 的依赖清单。

Gate：本节 ledger 已写入并经用户批准；Unit 01A 可执行。

### Unit 01A — 只移动 immutable fake catalog

允许改变的 owner 只有 fake content。

1. 在 `editor-app/app/manager/project_manager/mock/` 新建 app-private mock catalog owner。catalog
   storage 由该模块以 process-lifetime immutable storage 持有，route 每帧只取得一次 borrowed
   content view；禁止让可移动 route 持有指向自身成员的 self-referential span。
2. 在 engine surface 侧增加 Unit 00 已批准的 borrowed content-view contract 与纯 validation；为避免
   controls/model 反向依赖，允许把现有 tag tone enum 机械移到 presentation model header，数值不变。
3. 把 `FakeTag` / `FakeProject` / `FakeTemplate` / `kProjects` / `kTemplates` 及 fixture-derived
   status copy 移到 mock catalog；不复制两份数据。
4. `DrawProjectManagerVisualPreview` 增加 borrowed content view 输入，绘制和交互算法原样读取。
5. 保持 `ProjectManagerVisualPreviewState`、scenario 初始化、route、chrome、旧正式入口、所有
   `ProjectManagerVisual*` 名称不变。
6. 同步 engine/app CMake、public compile consumer，并把实际 mock catalog token/path 加入 UI
   boundary checker 及其负向测试；不等待 Unit 03 才补 ownership enforcement。
7. 为 model validation、borrowed spans、stable-id 非空/唯一性、presentation capacity 和 fixture
   exact-copy 增加定向单测。

Gate：定向构建/测试、public compile consumer、include/error/UI boundary checker 已通过；
用户已人工确认 preview 视觉无异常。Unit 01A 关闭，未开始 Unit 01B。

### Unit 01B1 — non-modal typed external intent 边界

允许改变的 owner 只有 external-effect handling。

1. 按 Section 4.4 增加 owning variant/result，不引入万能 `ActionKind` payload。
2. 只接 non-modal gestures：Import、Scan、project Open/Folder/Duplicate/Rename、template folder、
   Check for Updates、两个 location Browse。
3. control result 只补回现有 hit target 已产生但被丢弃的 pressed bit；不得改 hit rect/ID/draw order。
4. app-private mock handler 记录 typed intent + `Unavailable`，不执行真实 IO、不伪造成功。
5. Settings mock fields、本地 transition、四类 modal commit 暂不改，避免一次跨过两组交互。

执行进度（2026-07-14）：B1a 已建立 non-modal owning variant/result、public compile coverage 与
app-private `Unavailable` mock handler。B1b 已从现有 DGUI pressed 结果恢复 non-modal semantic bits，
由 surface 组装 owning typed intents，并仅在整帧 draw 成功后由 route 按顺序交给 mock handler。
本 Unit 未接 modal commit、真实 IO/controller/platform service，未增加 unavailable banner，也未改变
location buffer。定向构建/测试、intent contract tests、boundary checker 与用户人工视觉 gate 均已
通过；Unit 01B1 已关闭，Unit 01B2 尚未开始。

Gate：定向构建/测试 + intent contract tests + boundary checker；用户人工确认 preview 未变。

### Unit 01B2 — modal commit typed intent 边界

1. 只接 New Project Create、Save Template Save、Remove Confirm、Delete Template Confirm。
2. Create/Save payload 在 surface return 前拥有 stable ID 与 draft text；Confirm 对 pending index 做
   strict validation，不用 clamp 代替 identity validation。
3. 保持现有 modal close/clear transition；mock handler 只记录 `Unavailable`，不改 catalog/files，
   不显示成功文案。
4. Cancel/header-close/Escape 仍是纯本地 transition，不 emit intent。
5. 不接 Settings persistence；该语义明确 deferred 到 PM5。

执行进度（2026-07-15）：已增加四类 owning modal commit intent，并在 internal assembly seam 中
对 Create/Save identity 与 Remove/Delete pending identity 做严格验证；surface 只在 commit gesture
组装 intent，现有 close/clear transition 保持不变。mock handler 继续只记录 `Unavailable`，未接入
catalog、文件系统、controller、Settings persistence 或成功提示。定向测试、完整 Ninja 构建、
无 benchmark 全量回归、boundary checker 与用户人工 modal 视觉/交互 gate 均已通过；Unit 01B2 已关闭，
Unit 02 尚未开始。

Gate：定向构建/测试 + modal intent/invalid-state tests + boundary checker；用户人工确认全部 modal
视觉与开关行为未变。

### Unit 02 — mock-backed 正式入口 cutover

1. 让正式无项目入口与 `--pm-visual-preview` 共用同一 mock catalog、transient state contract、
   renderer 和 chrome composition。PM3 暂时继续使用 `ProjectManagerVisualPreviewRoute` 名称，
   Unit 04 才机械转正；不得为 cutover 新建第二个 renderer、route 或空壳 binding owner。
2. `visualPreview` 只保留为显式 dev-only scenario/capture 启动语义，不得再选择 renderer，也不得
   再用 route pointer 是否为空表达运行模式。普通正式入口固定 seed `Projects` scenario；
   `--pm-visual-preview-scenario` 才能覆盖 fixture，capture-sync 仍只允许 dev-only visual launch。
3. route 不再通过 `EditorProductUiHost` private friend 取得 `FontResolver()`。Heading/UI/Small/Mono 必须
   从 active DGUI frame 所借用的 `PreviewGraphite` theme runtime 取得已解析 binding；删除 Host friend、
   resolver accessor、route generation cache 和手工 reset，不增加新的 Host public resolver seam。
4. 正式入口不初始化/调用真实 controller/index；这是本批次的明确阶段决策。旧 generic renderer、
   adapter 和 controller helper 代码暂时保留为源码级回退路径，但 active draw/event path 不得进入。
5. 正常启动、dev scenario 和 capture 使用同一 64px self-drawn chrome composition。Project Manager
   在提交 `EditorChromeController::BuildHitTestProvider()` 的结果前，必须把 `MaximizeButton` region
   改为 `Client`，由 DGUI 独占最大化按钮的视觉和点击；Win32 `HTMAXBUTTON` 会把原生按钮视觉叠到
   approved chrome 上，已被 2026-07-15 用户人工 gate 明确判为不通过。Project Manager 的 hover
   Snap Layout 不属于 PM3 验收项，不得以恢复双重 chrome 为代价保留；maximize/restore、hover、drag、
   resize 和 DPI 仍属于人工 gate。
6. `ResolveEditorBootstrap()` 必须把启动失败转换为 app-owned typed startup error：人类可读 summary
   与完整 detail 分字段进入同一 renderer 的 startup-error modal，surface 不得解析 core diagnostic
   文案、前缀或换行。底层完整诊断必须记录日志；modal 的 detail 使用主题 Mono 字体自动换行，极端
   长度只在 detail region 内垂直滚动，不截断、不省略。不得吞掉无效 `--project` 或 release preview
   错误，也不得因此恢复旧 renderer。无 startup error 时 approved Projects 页面不得改变任何
   geometry/copy/style。
7. mock 动作严格遵守 Section 0.1，不向用户显示虚假持久化成功。
8. 保留旧 generic renderer 和 adapter 文件不删；正常入口与 startup-error 人工验收前不得进入
   Unit 03，也不得提交本 Unit。

Gate：定向/全量构建测试 + boundary checker + `git diff --check`；先运行普通正式入口与 preview
入口确认 approved UI、modal 和交互一致，再运行无效 `--project` 确认 startup-error modal，最后在
Windows 验证 64px chrome、无原生按钮叠加、hover、maximize/restore、restored/maximized 与 DPI。
自动截图只作为辅助，不代替用户人工 gate。

执行进度（2026-07-15）：正式无项目入口已切换到与 dev scenario/capture 相同的 mock-backed
renderer、transient state 与 64px chrome；字体从 active theme runtime 借用，Host resolver friend 与
route generation cache 已移除，startup error 进入同一 renderer 的 modal。首次普通入口人工 gate
发现 `HTMAXBUTTON` 原生视觉叠加；恢复 Project Manager client-owned maximize hit-test 并补回归测试后，
普通入口已通过用户人工复验。随后 invalid-project gate 先发现 startup-error 正文因 `TextWrapped`
未绑定主题字体而继承 28px atlas 默认字体；绑定 `Small` 后用户再次判定字号过小、信息层级和留白不合格。
第二次候选把 core 单行错误误当成带换行的 reason/detail，导致 19px 单行 canvas text 在右侧被裁切；
现已删除该字符串猜测。当前候选使用 app-owned `ProjectManagerStartupError{summary, detail}` 从
bootstrap 贯穿正式 renderer，原始诊断写日志；modal 调整为 `560×244`，19px UI summary 与带内衬的
13px Mono detail region 分层，正常路径完整自动换行，极端长度在 detail region 内垂直滚动，单一动作
仍为 `Back to Projects`。typed bootstrap、layout 与无空格长路径换行均有回归测试；route 构造边界
在首帧前拒绝空 summary，bootstrap mapping 与 route lifecycle 均有定向覆盖。普通正式入口、chrome
修复与 startup-error modal 已于 2026-07-15 通过用户人工视觉 gate，并以 commit `d860752d`
提交。Unit 02 已关闭。

### Unit 03 — 删除旧 generic Project Manager 路径

1. 删除旧 `project_manager_surface.{h,cpp}`、`project_manager_surface_actions_internal.{h,cpp}`、
   旧 surface model 中仅服务旧 renderer 的部分，以及
   `editor-app/project_manager_surface_adapter.{h,cpp}` 和 render-path 旧接线。
2. **保留** `project_manager_responsive.{h,cpp}`；它属于 oracle/shared PM layout。
3. 保留 `ProjectManagerController` / `EditorProjectIndex` 源码和原有测试，但不在 PM3 运行路径。
4. 更新 `engine/ui/editor_surfaces/CMakeLists.txt`、editor-app CMake/source list、unit-test CMake、
   `tests/compile/ui_public_consumers/editor_surfaces_public_consumer.cpp`。
5. 更新 `tools/check_ui_architecture_boundaries.py` 的 single-surface allowlist/规则，使其验证新唯一
   renderer，而不是简单删除约束。
6. 更新/删除只验证旧 generic renderer 的测试；保留并强化新 model/intent/layout/style tests。

Gate：全量构建/测试 + include/UI boundary checkers + `git diff --check`；用户人工复验正式入口。

执行进度（2026-07-15）：旧 generic surface/model/internal actions、app adapter、result handoff 与
render-path controller/dialog 接线已删除；controller/index/dialog 基础与 responsive layout 保留。
single-surface checker 已转向当前唯一 renderer，并增加 duplicate renderer、internal seam 与 renderer
不得拥有 product workflow 的负向覆盖。MSVC + Ninja 全量构建通过；无 benchmark CTest 2361/2361、
Python tools 128/128、UI checker 31/31 通过，include/UI/error/build-graph/ArchMap 审计与
`git diff --check` 均 clean。正式无参数入口已通过用户人工视觉 gate；Unit 03 完成，Unit 04
尚未开始。

### Unit 04 — 转正命名与文档收口

1. 在旧名字释放后，单独把 `ProjectManagerVisual*` / `project_manager_visual_preview_*` 转为正式
   Project Manager surface/control/layout/style/runtime 命名；不改逻辑和数字。
2. 同步更新 CMake、compile consumer、tests、`tools/check_ui_architecture_boundaries.py` 中硬编码
   token/path/prefix；不得用放宽 checker 代替正确迁移。
3. 保留 `--pm-visual-preview` 作为同一 renderer 的 dev-only scenario 入口。
4. 更新 `CODEBASE_REALITY.md`、editor-app/editor UI 架构文档：明确 production renderer 已 cutover，
   但正式入口仍是 mock-backed，真实 workflow 尚未生产化。
5. 若修改 architecture front-matter/target ownership，执行完整 archmap 流程；否则只运行
   `archmap check --generated` 确认无生成漂移。

Gate：全量构建/测试 + boundary checkers + archmap applicable gates + `git diff --check`；用户最终
人工批准。

Unit 04 自动门禁记录：正式 product symbols/files 已机械转为 `ProjectManagerSurface*` /
`project_manager_surface*`，app-private route 与 mock support 同步转正；`--pm-visual-preview`、scenario、
capture/matrix 工具继续保留 dev-only preview 语义。检查器 RED→GREEN 后 31/31，受保护 renderer 的
15 个文件通过归一化精确 mechanical-rename equivalence；MSVC + Ninja 全量构建通过，非 benchmark
CTest 2361/2361、Python tools 128/128 通过，include/UI/error/build-graph/icon/ArchMap 审计与
`git diff --check` 均 clean。用户于 2026-07-15 批准最终人工视觉 gate；机械命名迁移以 commit
`68803a6a refactor(editor): graduate project manager surface naming` 提交。Unit 04 与 PM3 全部关闭，
本计划转入归档。

## 6. 验证命令

Windows 默认顺序遵循 `AGENTS.md`：

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\with_msvc_env.ps1 ctest --preset debug-no-benchmark --output-on-failure
python tools\check_include_boundaries.py
python tools\check_ui_architecture_boundaries.py
python -m pytest tools\tests -q
git diff --check
```

长时间命令按 `AGENTS.md` 使用 `tools/run_with_watchdog.ps1`；只有 Ninja 实际失败或静默 stall 后
才按规定 fallback。每个 Unit 先跑受影响 target/test，Unit 03/04 再跑全量 gate。

视觉验收：用户直接运行相关入口人工观察。visual matrix/capture/verify 脚本是可选补充，不是必须
命令，也不得因为工具自身黑屏而修改 renderer 或阻塞下一步。

## 7. 完成标准

- 用户确认正式入口保持 approved oracle 的视觉和交互感觉。
- 正式入口与 preview 入口只有一棵 renderer tree。
- 正式入口在 PM3 中明确、诚实地处于 mock-backed 阶段；无虚假 IO 成功。
- immutable fake project/template catalog 不再位于 engine target。
- surface 不执行 controller/IO/platform/application 操作；外部动作通过 typed intent 到 app mock handler。
- `project_manager_responsive.*` 保留并继续服务正式 renderer。
- CMake、public compile consumer、tests、boundary checker 与转正路径同步。
- 真实 `ProjectManagerController` / `EditorProjectIndex` 仍编译并通过原测试，留待后续 adapter 批次。

## 8. 后续批次挂点

1. **PM4 候选 — Theme/Widget ownership review**：先验证哪些视觉概念跨两个以上真实页面共享，再
   决定提取；不预设与现有 generic widget 合并。
2. **PM5 候选 — 真实业务 adapter**：接入前先单独确认 empty recent/template UX 与 Settings
   persistence 语义；若这些前置决策会改变可见页面，先拆视觉/contract batch。之后再以真实
   RecentIndex / Template Catalog / Settings service 替换 mock provider/handler，不得借 adapter
   接入重写已批准 renderer geometry/style/layout。
3. preview 入口去留在真实 adapter 和视觉回归路径稳定后再议。
