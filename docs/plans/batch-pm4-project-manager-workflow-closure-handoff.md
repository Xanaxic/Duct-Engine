# Batch PM4 — Project Manager Workflow Closure 跨电脑交接

更新时间：2026-07-15  
当前阶段：Unit 0/1/2 已完成并通过人工验收；下一步只执行 Unit 3。  
执行规范（SSOT）：`docs/plans/batch-pm4-project-manager-workflow-closure-spec.md`

本文件是跨会话状态快照，不替代执行规范。若两者冲突，先以当前代码和执行规范核实；不得依据本
快照静默改变产品行为或架构边界。

## 1. 家里电脑从这里开始

```powershell
git fetch origin
git switch codex/project-manager-chrome-visual-pass
git pull --ff-only origin codex/project-manager-chrome-visual-pass
git status --short
```

开始工作前依次阅读：

1. `CLAUDE.md`
2. `AGENTS.md`
3. 本交接文档
4. `docs/plans/batch-pm4-project-manager-workflow-closure-spec.md`
5. `docs/architecture/CODEBASE_REALITY.md`
6. `docs/architecture/05-infrastructure/editor-app.md`
7. `docs/architecture/05-infrastructure/editor-project.md`
8. `docs/architecture/04-editor/dgui.md`
9. `docs/engineering/agent-coding-guidelines.md`
10. `docs/engineering/project-coding-overrides.md`

期望工作树初始状态为空。不要从 `main` 重新开 PM4，也不要继续使用已合并并删除的
`codex/project-manager-workflow-closure` 本地分支。

## 2. 已完成事实

| Unit | Commit | 结果 |
|---|---|---|
| Unit 0 | `8cb1ad9b` | 修正文档 truth，建立 PM4 可执行规范 |
| Unit 1 | `e5845854` | 正式入口接入真实 ProjectIndex-backed content；人工视觉通过 |
| Unit 1/2 boundary | `2369ca83` | 锁定 Open/Create 必须等 Unit 3 handoff sink 后启用 |
| Unit 2 | `6d8b52ec` | finalized action transaction、Manager-local actions、异步 native dialogs、显式反馈；人工交互通过 |

Unit 2 当前产品行为：

- Import、Scan Folder、Browse Location、Reveal Folder、Remove from List、Reset Recent List 已进入
  无参数正式入口。
- native dialog 由 product session 单 owner 异步 poll；cancel 是 no-op，busy 有显式反馈。
- UI intents 只在 DGUI frame finalize 成功后执行；abort/finalize failure 丢弃 staged intents。
- Import 正常成功刷新列表且不弹成功 modal。
- Scan 全成功刷新列表并在既有 status bar 显示摘要；部分失败或 index-save warning 才显示
  `Folder Scan Completed with Issues`。
- operation feedback detail 在新反馈打开时只复位一次到顶部，不会每帧拉回。
- Open/Create 仍 intentionally disabled；这是 Unit 2/3 边界，不是遗漏。

受保护视觉合同没有重开：正式 surface、preview renderer、custom chrome、B 版 Save as Template 图标、
品牌组 6px 左内边距以及已批准 geometry/style 均保持不变。

## 3. Unit 2 验证证据

- `duct_editor` 和相关测试 targets 使用 `debug-msvc-vcpkg-ninja` 构建成功。
- Project Manager + DGUI 相关集合排除已知顺序依赖用例后：`206/206` 通过。
- `DguiDockLayoutService.HandleCannotCrossNativeContextGeneration` 的组合失败属于现有 Editor
  docking/layout 生命周期，不属于 Project Manager 或 Manager → Workspace 的 launch/revalidation
  接口。2026-07-16 已将 PM4-R07 移交 Editor 重做阶段；当前整改不得修改 DGUI dock、Editor
  Framework/Shell，也不得用进入 Workspace 或 Reset Layout 作为 PM4 人工门禁。
- Python 工具测试：`128/128` 通过。
- include boundary、UI architecture boundary、icon atlas `--check`、`git diff --check` 通过。
- 2026-07-15 人工门禁通过：Browse、Import、Scan 成功、Scan 部分损坏、反馈 modal 与滚动初始位置。
- 人工门禁使用 `build/manual-gates/pm4-unit2/**` 和隔离 APPDATA；没有触碰用户真实
  `%APPDATA%/Duct/Editor/recent_projects.toml`，这些 gate 数据不进入 Git。

## 4. Unit 3 唯一目标

让真实 Open/Create 从 Project Manager 有序交付 Workspace launch request，同时保证 Manager
Application 完整退出、selected project path 重新校验、错误不被 fallback 掩盖。这里的 Workspace
只表示 bootstrap/application 创建接口；现有 Workspace/Editor UI、Workbench、dock/layout/panel 不在
本 Unit 的实现或验收范围。

真实端到端路径必须闭合为：

```text
RunEditorBootstrap
  -> RunProjectManager
  -> ProjectManagerRenderPath frame
  -> finalized intent commit
  -> ProjectManagerProductSession Open/Create
  -> one-shot ProjectManagerLaunchRequestSink owns project path
  -> ApplicationControl::RequestQuit
  -> Manager Application fully destructs
  -> RunProjectManager returns ProjectManagerRunResult::OpenWorkspace
  -> bootstrap re-runs ResolveEditorBootstrap on the owned path
  -> invoke Workspace Application creation boundary
```

状态机：

```text
ManagerRunning
  -> UserExit
  -> LaunchRequested(owned project path)
       -> RequestQuit
       -> Manager Application returns and destructs
       -> Revalidate
            -> WorkspaceLaunchAccepted
            -> Manager startup-error presentation
```

## 5. Unit 3 硬不变量

1. 使用强类型 `ProjectManagerRunResult`：`UserExit` 或 `OpenWorkspace { owned projectPath }`；禁止
   `optional path + bool`。
2. launch sink 是 `RunProjectManager()` stack-owned one-shot owner；拒绝空路径和第二次 launch。
3. Open/Create 只有在 formal route 获得 required sink 时才 enabled；preview capability 不漂移。
4. Open/Create 仍只在 finalized action commit 后执行，不能在 Draw 阶段产生 IO 或 quit。
5. successful Open/Create 写 sink 后调用 `RequestQuit()`；Manager Application 未析构前不得启动 Workspace。
6. bootstrap 必须重新调用 `ResolveEditorBootstrap()`；不能复用 controller 中的旧 `config::Project`。
7. revalidation failure 返回 Manager 并使用既有 startup-error surface；runtime/render fatal error直接传播，
   不能回退 Manager 掩盖根因。
8. index-save warning 记录 `LogProjectManagerIndexWarning()`，但不阻止合法 workspace launch。
9. 不引入第二 renderer、不直接调用 ImGui、不用 blocking dialog、自建 detached thread、静态 flag、
   leaked singleton 或跳过 shutdown。
10. 不修改 ProjectIndex v1、Project manifest v1 或 persistent identity；ProjectId 仍是 recent identity，
    manifest 仍是项目启动真源。

## 6. Unit 3 文件与执行顺序

预期修改范围：

- `editor-app/app/bootstrap/editor_app.h/.cpp`
- `editor-app/app/bootstrap/editor_bootstrap.h/.cpp`
- `editor-app/app/manager/project_manager_render_path.h/.cpp`
- product session/content、surface route（只接 sink/capability/Open/Create）
- `tests/unit/editor_app/test_editor_bootstrap.cpp`
- `tests/unit/editor_app/test_project_manager_product_session.cpp`
- application sequential lifecycle 的现有窄 fixture；只有 repo evidence 证明合适时才修改
  `tests/unit/application/test_application_resource_root.cpp`

执行顺序：

1. 先写 one-shot launch sink 与 `ProjectManagerRunResult` 的 RED tests。
2. 接 `RunProjectManager()` owning outcome，证明 Application 析构后才返回。
3. 将 required sink 注入 formal render path/route；再启用 Open capability。
4. 接 Open finalized continuation：controller load → sink → `RequestQuit()`。
5. 接 empty-project Create finalized continuation：创建成功 → sink → `RequestQuit()`；不发明其他模板。
6. bootstrap coordinator 重新 resolve owned path；覆盖 revalidation failure 与 runtime fatal propagation。
7. 自动验证后启动真实 Create/Open 手工门禁；门禁验证 Manager 行为和 launch/revalidation 接口，
   不进入或操作现有 Workspace UI。用户通过前不提交 Unit 3。

## 7. Stop gate

如果同一进程顺序执行 Manager Application create/run/destroy，再调用 Workspace Application 创建接口
暴露 platform/RHI 全局生命周期不支持，立即停止 Unit 3。不得用静态状态、泄漏 singleton、隐藏窗口、
跳过 shutdown 或第二进程捷径修补；应另立 Application transition foundation。不得为通过该门禁修改
Workspace/Editor UI 内部实现。

任何未能从代码确认的产品语义、持久化语义或 public contract 也必须停止并询问用户。

## 8. Unit 3 验收与提交

自动验收至少包括：

- UserExit、OpenWorkspace、empty/duplicate sink rejection。
- Open/Create capability 只有 required sink 存在时启用。
- finalized-frame exactly-once 与 abort discard 不回归。
- Manager 析构后 bootstrap revalidation 才发生。
- revalidation failure 返回 startup-error Manager；runtime fatal error直接传播。
- targeted Project Manager/editor bootstrap/application tests、相关 build、boundary check、Python tools、
  `git diff --check`。

人工门禁必须从无参数正式入口完成真实 Open/Create：确认 Manager 关闭并产生有效 launch outcome；
Workspace bootstrap/revalidation 由自动化和日志证据验证，不要求进入或操作现有 Workspace UI。还要验证
handoff 期间项目被删除/损坏时回到 startup-error Manager。人工通过后再提交 Unit 3。

## 9. 新会话可直接粘贴的指令

```text
打开并完整阅读：
1. AGENTS.md
2. docs/plans/batch-pm4-project-manager-workflow-closure-handoff.md
3. docs/plans/batch-pm4-project-manager-workflow-closure-spec.md

当前远端分支是 codex/project-manager-chrome-visual-pass。PM4 Unit 0/1/2 已完成并人工通过，
下一步只做 Unit 3 orderly application handoff。先核对文档所列真实入口、状态机、硬不变量、文件范围
和 stop gate，只思考并报告执行方案，不修改代码；等我说“开始”再执行。
```
