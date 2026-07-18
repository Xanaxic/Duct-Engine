# Batch PM4 — Project Manager Workflow Closure 可执行规范

状态：已完成并归档（Unit 0–4 与后续合并整改 A–E 已闭合；本文件只保留
历史执行合同与证据）

Authored against repository baseline: branch `codex/project-manager-workflow-closure`,
commit `8ca86011 fix(editor): refine project manager chrome visuals`

用户已批准的正式 Project Manager surface、custom chrome、B 版 Save as Template 图标和品牌组
6px 左内边距是受保护视觉合同。本批次替换 mock 数据与 unavailable handler，不能引入第二套
renderer，也不能借 workflow 接线重排已批准的视觉数字。

## 0. 执行契约

1. 修改代码前必须重新核对 `AGENTS.md`、`docs/architecture/CODEBASE_REALITY.md`、
   `docs/architecture/05-infrastructure/editor-project.md`、
   `docs/architecture/05-infrastructure/editor-app.md`、
   `docs/architecture/04-editor/dgui.md` 与 engineering coding rules。
2. 严格按 Unit 0 → Unit 4 执行。每个 Unit 先跑定向测试，再进入下一 Unit；视觉可见状态必须由
   用户人工验收。
3. `docs/archive/plans/batch-pm2-project-manager-ui-productionization-spec.md` 与 PM3 spec 只作为
   历史证据，不能当当前执行说明。PM2 有意拆除了真实 workflow，PM4 才负责接回。
4. 当前 worktree 如出现与本批次无关的修改，停止并保护用户改动，不得覆盖或顺手格式化。
5. 本批次不得修改 persistent ProjectIndex v1 schema、Project manifest v1、DGUI native boundary
   或 rendering architecture。

## 1. 目标与非目标

### 1.1 目标

- 无参数正式入口读取真实 global-user `recent_projects.toml`，不再展示 mock project rows。
- 正式 route 使用已有 `ProjectManagerController` 执行 Open、Import、Scan Folder、Create、
  Remove from List 和 Reveal Folder。
- Project Manager 所有真实 filesystem/platform/application 副作用只在 app-owned session 中执行；
  `duct_editor_surfaces` 继续只绘制 borrowed view、更新 transient state、返回 typed intents。
- owner-window native dialog 使用 `BeginOpenFileDialog()` / `BeginSelectFolderDialog()` 异步启动并在
  normal frame loop 中 poll；同时最多一个 pending dialog。
- empty index、corrupt index、missing/corrupt recent project、dialog failure、project IO failure 和
  index-save warning 都有显式且可测试的用户可见/日志行为。
- Open/Create 成功后，Project Manager Application 有序退出；完整 teardown 后 bootstrap 重新校验
  project path 并创建 Workspace Application。
- `--pm-visual-preview` 继续使用现有 mock catalog/scenarios，但与正式入口共用唯一
  `DrawProjectManagerSurface()` renderer。

### 1.2 非目标

- 不实现同一 Application 内 render-path 热切换；仓库当前没有 replace/swap render path contract。
- 不实现 workspace 内项目热切换或多 project registry 隔离。
- 不实现 Duplicate、Rename、Save as Template persistence、Custom Template persistence、Delete
  Template、Template Folder 或 Check for Updates。
- 不为多个假模板复用同一个默认创建实现。正式 catalog 只暴露后端真实支持的单一
  `empty-project` 模板；preview 仍保留完整视觉 fixture。
- 不持久化当前 Settings modal 的 display-only 字段；其 Save/Apply 语义尚未批准。
- 不把 preview state 中的 `D:\Projects` 当正式跨平台默认路径。正式 session 在没有持久设置时
  将 default/new-project location 初始化为空，要求用户输入或 Browse；不从 cwd/仓库路径猜测。
- 不重做 Project Manager layout/style/control kernel，不提取 generic widgets，不修改 theme token。
- 不修改 ProjectIndex/manifest schema，不增加路径 hash、runtime handle 或 test-only identity。

## 2. 当前仓库事实

1. 正式入口链路是：

   ```text
   main.cpp
     -> RunEditorBootstrap()
     -> RunProjectManager()
     -> ProjectManagerRenderPath
     -> ProjectManagerSurfaceRoute
     -> DrawProjectManagerSurface()
   ```

   `ProjectManagerSurfaceRoute::Draw()` 当前固定调用 `ProjectManagerMockContentView()`，随后把 owning
   intents 交给 `ProjectManagerMockIntentHandler` 记录为 unavailable。
2. `ProjectManagerController` 已实现并有单测：ProjectIndex initialize、Open/Import/Scan/Create、
   missing/corrupt classification、Favorite/Remove/Refresh/Reveal、explicit reset 和 index warning。
   它尚未进入正式 render path。
3. `ResolveEditorRecentProjectsPath()` 已提供权威 global-user index 路径：
   `<UserConfig>/Duct/Editor/recent_projects.toml`。
4. `ProjectManagerContentView` 是一次 draw 内有效的 borrowed presentation contract；正式 adapter
   必须拥有所有 string/span backing storage。surface 不得保存 controller/index 引用到下一帧。
5. `ValidateProjectManagerContentView()` 当前拒绝 empty projects，surface 还会把空集合大小转换后
   clamp selection；真实首次启动必须先补 empty-state contract，不能伪造 project row。
6. `ProjectManagerProjectView` 要求的 `created`、`lastEdited`、`projectType` 并不属于 ProjectIndex v1
   或 Project manifest v1。PM4 不能从路径或文件名猜测这些值；正式 view 对不可用字段使用明确的
   presentation placeholder，不扩 persistent schema。
7. `ProjectManagerExternalIntent` 已使用 owning payload；project intent 的 string ID 可由正式 adapter
   写入 canonical `core::FormatGuid(ProjectId)`，执行时必须用 `ParseProjectId()` 恢复强类型身份。
8. `ProjectManagerRenderPath::Tick()` 当前顺序是 BeginFrame → DrawManager → FinalizeFrame。
   mock handler 在 Draw 内执行没有副作用，但真实 IO/application action 不能沿用此时序。
9. `RunProjectManager()` 与 `RunEditor()` 当前各自创建一个 `Application`；Application 没有正式
   render-path replacement API。最窄且不制造临时架构的 handoff 是 Manager 完整退出后重新创建
   Workspace Application。
10. native dialog 已提供异步 `NativeDialogOperation::Poll()`，blocking wrappers 明确禁止产品 UI
    使用。`BuildOpenProjectDialogDesc()`、`BuildCreateProjectParentDialogDesc()` 和
    `BuildScanProjectFolderDialogDesc()` 已保证 owner/filter/initial-directory descriptor。
11. `platform::RevealPathInFileManager()` 已提供跨平台显式 `Result<void>` 边界；
    `ProjectManagerController::ProjectRootForReveal()` 负责以 ProjectId 解析真实路径。
12. visual preview matrix 当前只覆盖非空 mock scenarios。empty/index-error/operation-error 属于 PM4
    新状态，必须作为增量 scenario 加入，不能改写既有 baseline scenario 的视觉合同。
13. Projects toolbar 的 Search/Sort 当前只更新 transient buffer/preset，`DrawProjectList()` 仍按原
    collection order 绘制全部 rows。正式数据接入后如果继续如此，产品 UI 会暴露无效控件；PM4
    必须关闭这项 presentation behavior，不能把它归类为后续 domain workflow。
14. `ProjectManagerButtonDesc` 当前没有 enabled contract，只有 text-only button 支持 disabled。
    formal product model 必须提供 capability，control kernel 必须以同一视觉 geometry 绘制 disabled
    actions；preview capabilities 保持 enabled，避免 baseline 漂移。

## 3. 目标架构与 owner 边界

```text
editor-app/bootstrap
  RunEditorBootstrap coordinator
    -> RunProjectManager() -> ProjectManagerRunResult
    -> ResolveEditorBootstrap(selected path again)
    -> RunEditor() only after Manager Application destruction

editor-app/manager
  ProjectManagerRenderPath
    -> frame begin
    -> ProjectManagerSurfaceRoute.Draw() stages owning intents
    -> UI frame finalize succeeds
    -> ProjectManagerSurfaceRoute.CommitFinalizedFrameActions()

  ProjectManagerSurfaceRoute
    -> preview mode: mock content + mock unavailable handler
    -> formal mode: ProjectManagerProductSession

  ProjectManagerProductSession
    -> ProjectManagerController (ProjectIndex/Project IO owner)
    -> ProjectManagerProductContent (owning presentation backing storage)
    -> one optional NativeDialogOperation + typed pending kind
    -> operation feedback / index recovery state
    -> borrowed ProjectManagerLaunchRequest sink

engine/ui/editor_surfaces
  DrawProjectManagerSurface()
    -> borrowed content + transient UI state
    -> owning typed intents only
    -> no filesystem/platform/application dependency
```

### 3.1 Route mode

`ProjectManagerSurfaceRoute` 必须用显式 formal/preview construction，而不是“formal 失败就回退 mock”：

- `CreateFormal(...)`：Unit 1/2 要求有效 recent-index path 和 startup-error presentation；
  Unit 2 只有在提供完整 finalized-action executor 时才呈现可执行的 Manager-local capability。
  Unit 3 引入必需 launch sink 后，formal construction 才额外要求 handoff dependency 并启用
  Open/Create。
- `CreatePreview(...)`：要求 dev-only scenario，使用现有 mock catalog/handler。
- formal 初始化失败返回 `Err` 或进入明确 recovery state；禁止 silent fallback 到 preview data。
- 两种 mode 都调用同一个 `DrawProjectManagerSurface()`。

实现可以用 app-private `std::variant` 表达 mode；不得用一组相互矛盾的 bool/optional 形成
“formal 但又持有 mock handler”的非法状态。

### 3.2 Finalized-frame action transaction

真实副作用的强制顺序：

1. 每帧 Draw 前清空/开启一份 staged-action transaction。
2. `DrawProjectManagerSurface()` 成功后只把 owning intents 存入 route staged storage。
3. Draw abort 或 `EditorProductUiHost::FinalizeFrame()` 失败时丢弃 staged intents。
4. 只有 FinalizeFrame 成功后，`ProjectManagerRenderPath::Tick()` 才调用
   `CommitFinalizedFrameActions(engine)`。
5. 同一批 intents 按 surface draw order 执行；Unit 3 接入 launch request 后，遇到 launch
   request 不再执行后续 filesystem intent。
6. commit 失败转换为 session operation feedback；只有破坏 lifecycle/owner invariant 的错误才让
   render path 返回 fatal `Err`。

这样可避免“用户没看到成功 frame，但 Create/Remove 已写盘”的半提交行为。staged intents 必须 owning，
不得借用 surface state buffer 或 content view。

### 3.3 Product content ownership

新增 app-private owning presentation model，职责不是复制 domain model，而是保证 borrowed view 的
字符串/span 生命周期：

- `stableId`：`core::FormatGuid(entry.projectId)`。
- `name/path/engineVersion/favorite/state/diagnostic`：来自 ProjectIndex entry。
- `status/statusTone/missingPath/tags`：由 `EditorProjectIndexEntryState` 纯映射。
- row `meta` 中的 last opened 使用稳定 `YYYY-MM-DD HH:MM UTC` 格式；零值显示 `Never opened`。
  `lastSeenUnixSeconds` 只用于 health/scan summary，不冒充 edit timestamp。
- ProjectIndex 没有的 created/lastEdited/projectType 不猜测、不访问路径 metadata 伪造，detail 使用统一
  `—`；PM4 不把 `Last Edited` 标签下的值偷换成 `lastSeen`。
- project order 必须 deterministic：favorite first，再按 `lastOpenedUnixSeconds` descending，最后以
  canonical ProjectId tie-break；不得以 row index 作为 identity。
- 正式 template catalog 只包含 `empty-project`，其 Create intent 是当前
  `CreateProjectFromTemplate()` 的真实语义。
- 每次 controller mutation 成功后整体 rebuild owning view；surface state 只保留 transient cursor，
  formal route 在 rebuild 前捕获 selected canonical ProjectId、rebuild 后按 stable identity 重映射 index；
  identity 已移除时才回退首个 visible row/empty state，不能只对旧 row index 做 clamp。
- formal session 创建时清空 `settingsProjectLocation` / `newProjectLocation` 的 preview-only
  `D:\Projects` 初值。Browse 或用户文本输入是 PM4 唯一 location 来源；Settings persistence 仍 deferred。

### 3.3.1 Project search/sort contract

- Search 对 name、project file path 和 project root path 做 ASCII case-insensitive presentation
  filter；不访问磁盘、不改变 index。
- Sort preset 0 在 formal content 中显示 `Recently Opened`；所有 preset 都先按 favorite partition，
  preset 0 再按 `lastOpenedUnixSeconds` descending，preset 1 按 name，preset 2 按 normalized display
  path，最后统一以 canonical ProjectId tie-break。
- preview content 继续显示既有 `Recently Edited` copy 和 fixture order，避免改写受保护 baseline；
  sort labels 由 borrowed presentation view 提供，不在 control kernel 硬编码正式语义。
- filtered/sorted rows 使用 source index 绘制，`selectedIndex` 仍指向 source collection。当前 selection
  不可见时选第一个 visible source index；无 match 时在 list/detail 原 geometry 内显示
  `No matching projects`，不对 `size()-1` 做空集合 clamp。

### 3.4 Empty 与 recovery contract

- empty projects 是合法 product state；templates 仍要求至少一个真实 supported template。
- Projects tab 在原 list/detail geometry 内绘制 empty message 和 Open/Create 引导，不改变导航、
  toolbar、status bar 或 chrome 几何。
- Index load 损坏时 controller 保持 `IndexError`，正式 view 不伪造空 index success。
- recovery UX 显示 error summary、detail/index path 和显式 `Reset Recent Projects` action。
- reset 只有用户确认后调用 `ResetRecentIndex()`；失败保持 IndexError 并更新 error detail。
- Open recent 失败时调用 `RecordRecentOpenFailure(ProjectId, Error)`，Missing/Corrupt 状态持久化并
  rebuild view；如果 index 本身不可写，原始 open error和 index-update error都要保留关联诊断。

错误/恢复 presentation 使用独立 borrowed `ProjectManagerOperationFeedbackView`（title、summary、detail、
optional recovery action），由 product session 拥有 backing strings。surface 复用现有 modal geometry/
control kernel 并加入单一 `operationFeedbackOpen` transient 状态；modal 优先级是 startup error →
operation/recovery feedback → settings/create/save/confirmation。Reset Recent Projects 复用 confirmation
pattern，但新增独立 confirmation kind，不能使用 project index 或 clamp 到某个 row。

### 3.5 Intent execution table

下表是 PM4 最终闭环合同，但分 Unit 接入：Unit 2 只执行成功后留在 Manager 的动作；
`ProjectManagerOpenProject` 和 `ProjectManagerCreateProject` 必须等 Unit 3 同时提供 required
launch sink、`RequestQuit()` 和 bootstrap revalidation 后才能启用。禁止在 Unit 2 先修改
ProjectIndex/创建项目却无法完成 workspace transition。

| intent | formal execution | success | failure/cancel |
|---|---|---|---|
| `ProjectManagerOpenProject` | Parse ProjectId → locate index entry → `OpenProjectPath()` | stage workspace launch | classify recent failure + visible feedback |
| `ProjectManagerRequestImportProject` | owner-window open-file dialog → `ImportProjectPath()` | rebuild list, no launch | cancel no-op；Err visible |
| `ProjectManagerRequestScanFolder` | owner-window folder dialog → `ScanProjectFolder()` | rebuild list + scan summary | cancel no-op；partial diagnostics visible |
| `ProjectManagerCreateProject` | require `templateId == "empty-project"` → `CreateProject()` | stage workspace launch | Err visible；不伪造其他 template |
| `ProjectManagerOpenProjectFolder` | Parse ProjectId → `ProjectRootForReveal()` → `RevealPathInFileManager()` | remain Manager | Err visible |
| `ProjectManagerRemoveProject` | Parse ProjectId → `RemoveRecent()` | rebuild list | Err visible |
| `ProjectManagerBrowseProjectLocation` | owner-window folder dialog for typed target | update correct transient path buffer | cancel preserves buffer；Err visible |
| unsupported variants | no domain call | none | disabled where possible；defensive handler returns explicit unavailable feedback |

Unit 2 feedback presentation follows severity rather than displaying every completed operation as
a modal. Successful Import rebuilds the list without a success modal. A fully successful Scan
rebuilds the list and publishes its summary through the existing status-bar field without a modal.
Browse success only updates the target path buffer, and dialog cancel remains a no-op. Import/Scan
domain errors remain modal; Scan diagnostics or index-save warnings use `Folder Scan Completed with
Issues`; Import manifest validation followed by an index-save warning remains visibly
warning-bearing. Feedback detail scroll resets once when a new feedback instance opens and must not
reset continuously while the user reads or scrolls it. Because controller index commit is
transactional, an Import index-save warning must state that the selected manifest is valid but was
not added to Recent Projects; it must not claim an in-memory import that did not occur.

Favorite/Refresh controller APIs 不在当前 surface intent contract 中，PM4 不用 decorative icon click 或
hidden gesture 发明新行为。

### 3.5.1 Formal capability contract

Capability 是 app-private presentation policy，不进入 ProjectIndex/manifest persistence：

- Unit 2 Project row：Reveal Folder、Remove from List enabled；Open、Duplicate、Rename、
  Save as Template disabled。Unit 3 只在 required launch sink 存在时启用 Open。
- Unit 2 `empty-project` template：Create、Template Folder、Delete Template disabled。Unit 3 只在
  required launch sink 存在时启用 Create。
- New、Import、Scan Folder enabled；IndexError 状态下会写 index 的 action 全部 disabled，仅保留
  recovery/reset 流程。
- Check for Updates disabled；Settings 中未获批准的 Save/Apply 继续没有 domain effect。
- `ProjectManagerButtonDesc`、`ProjectManagerToolbarActionDesc` 增加 `enabled`；
  `ProjectManagerProjectDetailDesc` / `ProjectManagerTemplateDetailDesc` 增加逐 action capability，
  `ProjectManagerStatusBarDesc` 增加 update capability。disabled control 沿用现有 geometry/muted visual，
  不产生 intent。preview content 的既有 action capability 全部 enabled，确保 baseline fixture 不变。
- formal handler 仍必须防御伪造/过期 intent：unsupported action 返回 explicit unavailable feedback，
  不能依赖 UI disabled 作为唯一安全边界。

### 3.6 Async dialog state machine

```text
Idle
  -> Begin requested
  -> Pending(kind, NativeDialogOperation)
  -> Poll Pending
       -> still Pending
       -> Completed(nullopt): Idle, no mutation
       -> Completed(path): execute typed continuation -> Idle/LaunchPending/Error
       -> Poll Err: Error feedback -> Idle
```

- Begin 时 `engine.window` 必须非空并作为 owner。
- Pending 时第二个 dialog intent 返回 explicit busy feedback，不替换已有 operation。
- pending operation 由 product session owning；不得存 raw callback state。
- Shutdown 只释放 operation owner；不 blocking wait、不 detach 自建线程。
- 沿用 `EditorDocumentController` 的 optional pending-state pattern；将 completed/cancel/error 的纯状态
  转换抽成 app-private helper，production `AdvancePendingNativeDialog()` 只负责 `Poll()` 后委托该 helper。
  单测向 helper 输入 typed `NativeDialogOperationResult`，不伪造 platform thread 或增加 test-only backend。

### 3.7 Workspace handoff contract

新增强类型结果，禁止 `optional path + bool` 组合非法状态：

```text
ProjectManagerRunResult
  UserExit
  OpenWorkspace { owned projectPath }
```

- `RunProjectManager()` 在 stack 上拥有 one-shot `ProjectManagerLaunchRequestSink`；sink 拒绝空路径和
  第二次 launch。render path/session 只在 Application lifetime 内借用它，descriptor 必须验证非空。
- successful Open/Create 在 finalized-frame action commit 中填入 owned project path，然后调用
  `engine.applicationControl->RequestQuit()`。
- `Application::Run()` 返回 Err 时优先传播 Err，不把 stale launch sink 当成功。
- `RunProjectManager()` 返回前 local Application 已析构；`RunEditorBootstrap()` 之后才可启动 Workspace。
- bootstrap 用 selected owned path 再调用 `ResolveEditorBootstrap()`：若路径在 handoff 间消失/损坏，
  回到 Manager 并显示现有 startup-error modal；不能继续用 controller 中的旧 `config::Project`。
- bootstrap 在调用 `RunEditor()` 前把 selected path 保存在 coordinator-local owning `std::string`；
  `EditorBootstrapDesc::projectPath` 只借用该稳定 storage，不能借用临时 result/variant 内部字符串。
- `RunEditor()` 创建成功后发生的 runtime/render fatal error直接传播，不回退 Manager 掩盖根因。
- index-save warning 不阻止 launch；必须调用 `LogProjectManagerIndexWarning()` 并保留 operation context。

## 4. Execution Units

### Unit 0 — Truth repair + executable spec

目标：锁定真实范围，不写功能代码。

文件：

- `README.md`
- `docs/architecture/CODEBASE_REALITY.md`
- `docs/archive/plans/batch-pm4-project-manager-workflow-closure-spec.md`

步骤：

1. 删除 README 中“真实 rows/Open/Create/Browse/reset UI 已接入”的错误表述。
2. 修正 `CODEBASE_REALITY` 中把 Project Manager Browse 写成已进入产品路径的漂移表述。
3. 写入本 spec。
4. 按 repo truth、架构边界、edge cases、handoff clarity 四个维度 review 本 spec。
5. Unit 0 只运行 Markdown link/path/whitespace 检查；不声称代码测试覆盖。

验收：README、editor-app/editor-project architecture docs 与代码对“formal mock-backed”事实一致；
spec 不依赖不存在的 render-path swap、template system 或 silent fallback。

### Unit 1 — Real content + formal route foundation

目标：正式入口显示真实 ProjectIndex/empty/index-error content，但所有外部 intents 仍只产生明确
unavailable feedback；preview 完全不变。

拟新增/修改文件：

- `editor-app/app/manager/project_manager/product/project_manager_product_content.h/.cpp`
- `editor-app/app/manager/project_manager/product/project_manager_product_session.h/.cpp`
- `editor-app/app/manager/project_manager_surface_route.h/.cpp`
- `editor-app/app/manager/project_manager_render_path.h/.cpp`
- `editor-app/app/bootstrap/editor_app.h/.cpp`
- `editor-app/app/CMakeLists.txt`
- `engine/ui/editor_surfaces/project_manager_surface_model.h/.cpp`
- `engine/ui/editor_surfaces/project_manager_surface_intent.h`
- `engine/ui/editor_surfaces/project_manager_surface.h/.cpp`
- `tests/unit/editor_app/test_project_manager_product_content.cpp`
- `tests/unit/editor_app/test_project_manager_surface_route.cpp`
- `tests/unit/editor_surfaces/test_project_manager_surface_model.cpp`
- `tests/unit/editor_surfaces/test_project_manager_surface_intent.cpp`
- corresponding test CMake lists

步骤：

1. 实现 owning product content projection、deterministic ordering、search/sort/no-match mapping。
2. 正式 route factory 解析 recent-index path并初始化 product session；preview factory保留 mock。
3. 扩 surface contract，允许 empty projects并绘制受限 empty/recovery状态。
4. 接入 capability/disabled presentation；为 reset recovery增加 typed intent，但 Unit 1 暂不执行
   domain mutation。
5. formal session 清除 preview-only `D:\Projects` 初值；不猜默认位置。
6. 删除/更新“fake-only surface state”注释；不机械 rename现有稳定 public symbols。
7. 新增 preview scenarios `projects-empty`、`recent-index-error`；scenario content 来自 app-owned preview
   catalog variant，formal route 不得重新依赖 mock content。保留原 scenarios baseline。

Unit 1 stop gate：若 empty/recovery UX 需要新增 DGUI public primitive，停止并拆 foundation batch；不得在
surface 内直接调用 native UI。

Unit 1 manual gate：启动 `projects-empty`、`recent-index-error` 和既有 `projects` preview，让用户确认新增
状态仍在批准 geometry 内且旧 baseline 未漂移；通过后才进入 Unit 2。

### Unit 2 — Finalized Manager-local intents + async platform actions

目标：接通 finalized intent execution、dialog polling、Manager-local controller mutation 和显式
feedback。Open/Create 保持 disabled，不在本 Unit 制造无法 handoff 的半完成工作流。

拟新增/修改文件：

- Unit 1 product session/content files
- `editor-app/app/manager/project_manager_dialogs.h/.cpp`
- `editor-app/app/manager/project_manager_render_path.cpp`
- `engine/ui/editor_surfaces/project_manager_surface_controls.h/.cpp`
- surface/model/intent files（capability/feedback/recovery presentation only）
- `tests/unit/editor_app/test_project_manager_product_session.cpp`
- `tests/unit/editor_app/test_project_manager_dialogs.cpp`
- `tests/unit/editor_surfaces/test_project_manager_surface_controls.cpp`
- `tests/unit/editor_app/CMakeLists.txt`

步骤：

1. route 加 staged-intent transaction；render path 只在 FinalizeFrame success 后 commit。
2. abort/finalize failure显式 discard staged intents并测试 exactly-once。
3. 执行 intent table 中能留在 Manager 内闭环的 supported actions：Import、Scan Folder、
   Reveal Folder、Remove from List、Browse Location、Reset Recent List。
4. 实现 single-pending async dialog state machine和 typed completion。
5. controller mutation 后 rebuild content；成功使用 list/status-bar in-place feedback，错误或
   persistence warning 进入 feedback/recovery，不 silent log-only。
6. Open/Create 与其他 unsupported controls 增加 disabled presentation；defensive handler 仍返回
   explicit unavailable，capability 由 required executor dependency 决定，不用 milestone bool。

Unit 2 stop gate：若 native dialog backend不能在现有 frame loop安全 poll，停止并修 platform contract；
不得调用 blocking wrapper或自建 detached thread。

Unit 2 manual gate：正式入口验证 empty/real rows、disabled capability、operation feedback、dialog cancel/
busy 行为；用户通过后才进入 handoff。

### Unit 3 — Orderly application handoff

目标：Open/Create 成功从 Manager 进入真实 Workspace。

拟修改文件：

- `editor-app/app/bootstrap/editor_app.h/.cpp`
- `editor-app/app/bootstrap/editor_bootstrap.h/.cpp`
- `editor-app/app/manager/project_manager_render_path.h/.cpp`
- product session/route files
- `tests/unit/editor_app/test_editor_bootstrap.cpp`
- `tests/unit/editor_app/test_project_manager_product_session.cpp`
- `tests/unit/application/test_application_resource_root.cpp`（仅在可用现有 fixture证明 sequential
  Application lifecycle 时修改；否则新增窄测试）

步骤：

1. 引入强类型 `ProjectManagerRunResult` 和 borrowed launch sink lifetime contract；formal route 只在
   required sink 存在时启用 Open/Create capability。
2. successful Open/Create 在 finalized commit后写 sink并 RequestQuit。
3. `RunProjectManager()` 在 Application析构后返回 owned outcome。
4. bootstrap coordinator重新 Resolve selected path并启动 Workspace；revalidation failure回 Manager。
5. 测试 UserExit、OpenWorkspace、revalidation failure和 runtime fatal propagation。
6. 手工证明同一进程 sequential Application create/run/destroy/create可用。

Unit 3 stop gate：若 sequential Application recreation暴露 platform/RHI全局生命周期不支持，立即停止。
不得用静态 flag、leaked singleton或跳过 shutdown修补；另立 Application transition foundation。

Unit 3 manual gate：由真实 Create/Open 完成 Manager teardown → Workspace 启动，并验证 handoff revalidation
failure 返回 Manager；用户通过后才进入文档收口。

### Unit 4 — Verification + docs closure

目标：关闭产品路径、视觉和文档证据。

文件：

- `README.md`
- `docs/architecture/05-infrastructure/editor-project.md`
- `docs/architecture/05-infrastructure/editor-app.md`
- `docs/architecture/CODEBASE_REALITY.md`
- `docs/architecture/IMPLEMENTATION_STATUS.md`
- `tools/ui_visual/project_manager_visual_matrix.json`
- `docs/reference/editor-ui/project-manager-preview/**`（只新增 PM4 scenario evidence）
- 完成后将本 spec移入 `docs/archive/plans/`

步骤：

1. 更新 docs只宣称实际闭合的行为；明确 runtime hot switch和 unsupported actions仍未实现。
2. 运行 targeted→broad verification。
3. 启动无参数正式入口，人工验证 empty/list/index-error/dialog/Create/Open handoff。
4. 跑 protected preview matrix，确认既有 scenarios未发生未批准漂移。
5. 用户人工通过后提交 Unit 4并归档 spec。该步骤已于 2026-07-18 完成。

## 5. Tests and verification

### 5.1 Unit tests

- product content：stable ProjectId、owned lifetime、deterministic order、empty、Missing/Corrupt mapping、
  unavailable metadata、single supported template。
- surface model：empty projects accepted、empty templates rejected、recovery presentation invariant、
  duplicate stable ID rejected。
- staged actions：draw success + finalize success commits once；draw/finalize abort commits zero。
- controller integration：Open failure classification、reset保护、Import/Scan/Create/Remove mutation、
  index warning不取消 project success。
- dialog state：owner descriptor、cancel、busy rejection、poll error、typed target buffer update。
- presentation behavior：formal capability disabled不发 intent、preview capability不变、search source-index
  selection、sort tie-break、no-match不发生空集合clamp。
- handoff：UserExit、OpenWorkspace owned path、revalidation failure回 Manager、fatal error不 silent fallback。

### 5.2 Commands

```powershell
python tools\ui_icon_atlas\build_editor_icon_atlas.py --check
python tools\check_ui_architecture_boundaries.py
python tools\check_include_boundaries.py
python -m pytest tools\tests\test_project_manager_visual_matrix.py tools\tests\test_check_ui_architecture_boundaries.py -q

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target `
    duct_test_editor_surfaces duct_test_project_manager_surface_layout `
    duct_test_project_manager duct_test_project_manager_dialogs `
    duct_test_project_manager_surface_route duct_test_editor_bootstrap duct_editor

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --test-dir build\debug-msvc-ninja --output-on-failure `
    -R "^(duct_test_editor_surfaces|duct_test_project_manager_surface_layout|duct_test_project_manager|duct_test_project_manager_dialogs|duct_test_project_manager_surface_route|duct_test_editor_bootstrap)::"

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
git diff --check
```

超过 30 秒的 broad build/test按 `AGENTS.md` 使用 watchdog；Ninja实际失败或 stall 后才允许按 preset
优先级 fallback。

### 5.3 Manual product matrix

除最终只读 smoke 外，empty/corrupt/reset/index-save-failure 等场景在独立临时 user-config root 中运行：
Windows 启动进程前临时设置 `APPDATA=<repo-outside temp dir>`，Linux 设置
`XDG_CONFIG_HOME=<repo-outside temp dir>`。不得修改或 reset 用户真实
`%APPDATA%\Duct\Editor\recent_projects.toml`；Create 目标也使用独立临时项目目录。

1. 无 index文件：显示 empty state，可 Import/Scan/Create。
2. valid index：真实 rows、stable selection、Open Folder、Remove。
3. corrupt index：不覆盖；显示 recovery；确认 reset后才写空 index。
4. missing/corrupt recent project：Open失败后 row状态和诊断可见。
5. Import/Scan/Create Browse：owner window正确；cancel不改 buffer/数据；second dialog不并发。
6. Create成功：真实文件落盘，Manager退出，Workspace打开创建项目。
7. Open成功：Manager退出，Workspace打开选择项目。
8. handoff前删除/损坏 project：bootstrap回 Manager并显示 startup error。
9. index save失败但项目Create/Open成功：记录 warning，仍允许 Workspace launch。
10. `--pm-visual-preview` 原 projects/templates/modal/chrome scenarios保持批准视觉。

## 6. Error and logging policy

- domain/platform/IO失败保留原 `ErrorCode`和message，通过 `PropagateError`/related context增加操作语义。
- user-correctable failure进入 product feedback，不终止 render loop。
- lifecycle、missing owner、invalid route mode、staged-action protocol violation属于 invariant failure，返回
  `Err`，不得伪装为用户操作错误。
- cancel不是 error；busy dialog是显式 operation feedback。
- Create/Open成功但 index save失败调用 `LogProjectManagerIndexWarning()`；不回滚已成功项目。
- corrupt index只有 explicit reset可覆盖；Import/Scan/Create/Open不得隐式 repair。

## 7. Commit slicing

1. `docs(editor): define project manager workflow closure`
2. `feat(editor): connect project manager product content`
3. `feat(editor): execute project manager product intents`
4. `feat(editor): hand off project manager to workspace`
5. `docs(editor): close project manager workflow batch`

每个提交只包含对应 Unit；不得把大面积 formatting或相邻 editor功能混入。

## 8. Risks and stop conditions

1. **Application recreation**：如果 platform/RHI不支持同进程顺序重建，停止 Unit 3并设计正式
   application transition foundation；不泄漏旧 Application绕过。
2. **Empty/recovery视觉**：如果无法在现有 surface geometry内表达，先让用户审阅窄视觉方案；不重做
   整页 renderer。
3. **Template semantics**：如果产品要求多模板，必须另立 versioned template catalog/service；PM4
   不用一个实现冒充五个模板。
4. **Borrowed lifetime**：content view只能活一次 Draw；任何跨帧保存string_view/span是P1 blocker。
5. **Intent timing**：任何真实IO在FinalizeFrame前执行是P1 blocker。
6. **Index corruption**：任何非Reset action覆盖corrupt index是P1 blocker。
7. **Unsupported actions**：任何当前不可实现动作显示成功或静默无反馈是P1 blocker。
8. **Visual oracle**：既有preview scenario出现未批准pixel/geometry漂移时停止对应Unit并回退该视觉改动。

## 9. Definition of Done

PM4只有同时满足以下条件才完成：

- formal route无mock project/template data和mock unavailable handler依赖。
- preview/formal共享唯一renderer，preview fixture与visual matrix仍在。
- real ProjectIndex empty/list/error进入正式surface。
- supported intent、async dialog、recovery和workspace handoff在真实入口闭合。
- Application handoff完成完整Manager teardown和project revalidation。
- targeted/broad tests、boundary checker、atlas check、`git diff --check`通过。
- 用户人工通过新增product states和既有protected visual regression。
- README、architecture、CODEBASE_REALITY与代码一致；spec归档。

最终闭环裁定见同目录下
`batch-pm4-project-manager-merge-readiness-remediation-spec.md`。该记录只宣称 PM4 受影响路径
已闭合；其中列明的 DGUI generation、rendering lifecycle 与 WSL GCC 全量门禁 finding
仍保持为未判绿的转交项。
