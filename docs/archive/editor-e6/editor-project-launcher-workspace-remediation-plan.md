# Editor Project Launcher 与 Workspace Shell 架构补救计划

> 状态: active remediation plan
> 创建时间: 2026-06-25
> 范围: `a8985802bb870a27d9ed2d31edd9fff2d557d47a..HEAD` 之后的 editor 架构补救
> 文档定位: 可执行 remediation 计划, 不是 UI 草图, 不是短期补丁清单

## 1. 结论

### 0.1 术语(必须先锁死 — 三个不同概念, 不要再混叫 "chrome/shell")

这份计划最大的历史问题是把三种东西都叫 "Chrome" 或 "Shell", 导致前后文自相矛盾。本节锁死定义,
全文按此使用:

| 术语 | 是什么 | 何时做 |
|---|---|---|
| **Workspace Shell** | 客户区**内部**的编辑器 UI 骨架: menu / toolbar / dockspace / status bar / panel registry / layout manager。**让编辑器可用的就是它。** | Phase A(现在) |
| **Launcher Shell** | Project Launcher 的客户区 UI: 项目列表 / create / import / scan / filter / sort。 | Phase B |
| **Custom Window Chrome** | 真正替换系统标题栏: borderless SDL 窗口 + hit-test + 窗口命令(min/max/close/drag/resize)。纯产品面外观。 | Phase B5(最后) |

落地代码里的类名 `EditorShell` 指 **Workspace Shell**(不强制改名, 但读文档时按此理解)。
"top bar / 顶栏" 指 Workspace Shell 客户区内画的那两行(§2.3), **不是** Custom Window Chrome。
Phase A 的 Workspace Shell **不画** min/max/close 窗口按钮 —— 那属于 Custom Window Chrome(B5)。

当前 editor 的问题不是“界面难看”或“少几个按钮”。核心问题是:

1. 默认启动路径没有 Project Launcher, 直接进入了无 project 的 Workspace。
2. Workspace 把 project 当可选状态, 导致后续 Save、Document、Layout、Viewport、Tool 都必须背负 no-project 分支。
3. 顶层 UI 没有 Shell 架构, 菜单、Logo、标题栏、工具栏、dockspace、状态栏、panel 生命周期散在 `EditorHost` 和 ImGui 调用里。
4. `EditorLayoutManager`、`EditorPanelRegistry` 已经存在, 但不是当前可见布局的实际 owner。
5. Windows 标题栏仍是系统标题栏, 菜单被画在客户区第二行, Logo 和 top bar 不在同一条应用 chrome 里, 不符合专业引擎 editor 的基础产品合同。

本计划的方向是: **先补 Workspace Shell / Project Launcher / Layout 主路径三个架构边界, 再继续做 editor 功能。**
Custom Window Chrome(borderless 标题栏替换)是后续产品面, **不在**这三个前置边界里(见 §0.1 术语 + §15 Phase B)。

## 2. 硬性产品合同

这些不是建议, 是本 remediation 的验收线。

### 2.1 启动合同

- 双击或无参数启动 `duct_editor.exe` 时, 第一屏必须是 Project Launcher。
- 只有选择或创建有效 `.ductproj` 后, 才进入 Editor Workspace。
- `--project <path>` 是快速进入 Workspace 的路径; project 加载失败时进入 Launcher 并显示错误。
- 无 project 的空 Workspace 只能通过显式 `--dev-empty-workspace` 进入, 用于调试, 不能是用户默认路径。

### 2.2 Custom Window Chrome 合同(Phase B5 — 不参与 Phase A 验收)

> 本节定义的是**未来**合同(见 §0.1 的 Custom Window Chrome 定义)。它**不是**让编辑器可用的硬化项,
> **不计入 Phase A 验收线**。Phase A 用普通 SDL native 标题栏即可; 本节到 §15 Phase B5 才落地。

- Custom Window Chrome(borderless 窗口 + ImGui 客户区顶栏)是**一套跨平台实现**, 不是 Windows 专属。实现手段见 §5(SDL3 hit-test)。
- 替换系统标题栏后, Logo、应用标题、主菜单、Undo/Redo、项目名、窗口控制按钮属于同一个客户区顶部区域。
- 必须保留原生窗口行为(由 SDL 委托给 OS, **不自己模拟**):
  - 拖拽移动窗口(hit-test 返回 draggable, OS 跑移动循环 → Snap/Aero 自动可用)
  - 双击标题栏最大化/还原
  - 四边/四角 resize hit-test
  - 最小化、最大化/还原、关闭按钮 → 调用真实 OS window command
  - DPI 缩放正确
- editor 层不能直接散落 Win32/SDL 私有调用。窗口装饰、hit-test、窗口命令必须通过 `duct_platform` 的正式接口或 app 层集中桥接。

### 2.3 Top bar 合同(两行, 不是一行塞满)

顶部是 **caption 行 + toolbar 行** 两层, 不是把 logo/菜单/命令/项目名/搜索/窗口按钮全挤进一条
34px 行 —— 那在任何正经 DPI + 小窗口下都会挤成一团或横向溢出。真引擎(Unreal/Godot/Blender)
都至少两层。

```text
+--------------------------------------------------------------------------------+
| ●Duct  File  Edit  View  Tools  Help                 ProjectName · Scene*       |  <- Phase A caption: 无窗口控制按钮
+--------------------------------------------------------------------------------+
|  Save | Undo  Redo                                                              |  <- toolbar: 稍高, 高频命令, 留白
+--------------------------------------------------------------------------------+
| Dockspace: Hierarchy | Viewport | Inspector                                      |
| Bottom: Project / Console                                                        |
| Status: scene, dirty, selection, diagnostics                                     |
+--------------------------------------------------------------------------------+
```

- Phase A caption 行: Logo + 菜单 + 项目名/dirty 在同一行; **不画** min/max/close。
- B5 Custom Window Chrome 接入后, 窗口控制按钮才属于同一顶部区域。
- toolbar 行: 单独一行, 放高频**全局**命令(Save/Undo/Redo), 有呼吸感, 不和菜单挤一行。
- **Transform 工具(Select/Move/Rotate/Scale)不在全局 top bar** —— 它们是视口上下文操作,
  放**视口左上角 overlay**(像 Unreal/Godot), 离 gizmo 和光标近。Q/W/E/R 快捷键保留。
- Undo/Redo 不只在菜单里, 必须在 toolbar 行可见。
- dockspace 从 toolbar 行下方开始, 不能把 panel 顶到标题栏下面造成重叠。
- **不放没有后端的壳**: 不画 `Window`/`Help` 多窗口菜单(无多窗口系统)、不放 command palette
  搜索框(无 palette 后端), 直到对应系统真实存在。空壳按钮一律不画。

### 2.4 Workspace 合同

- Workspace 进入后默认可见 Viewport、Scene Hierarchy、Inspector、Project/Console 区域。
- 用户不需要先手动 dock 才能看到正常编辑器。
- Dock/undock/resize panel 不得 debug abort。
- Reset Layout 必须恢复专业默认布局。
- Viewport 必须有明确 loading/error 状态, 不能因为 viewport texture 未注册就消失。
- Grid 默认可见。
- Gizmo 在有合法 transform selection 且当前工具为 translate/rotate/scale 时可见。

## 3. 当前代码事实

### 3.1 已经修掉的旧 E6 审核项

前两份 review 里有一批旧问题, 当前历史里已有补救提交。执行本计划时不能重复修已经闭合的项, 必须先看当前代码。

- `300272a build(editor): vendor upstream ImGuizmo`
- `e71458e fix(core): harden project persistence and input edges`
- `4df40e9 fix(editor): close framework and tool remediation gaps`
- `cc11268 chore(editor): clean remediation-era comments`
- `3542f66 refactor(core): qualify Duct math namespace`
- `df4cc99 docs(editor): sync remediation architecture state`

### 3.2 仍然存在的当前问题

| 问题 | 当前事实 | 后果 |
|---|---|---|
| 没有 Launcher 模式 | `editor-app/main.cpp` 只解析 `--project` / `--engine-resource-root`, 然后总是调用 `RunEditor` | 默认进入空 Workspace |
| Workspace 不要求 project | `editor_app.cpp` 总是创建 `Application` + `EditorRenderPath` | no-project 状态污染 workspace |
| `EditorHost` 仍是上帝对象 | `EditorHost::Impl` 同时持有 theme、reflection、panels、document、input、commands、tools、grid、camera | 后续每加功能都往 Host 塞 |
| Panel Registry 不是主路径 | `EditorHost::Draw()` 直接画 `viewportPanel`、`hierarchyPanel`、`inspectorPanel`、`projectPanel` | LayoutManager 无法统一掌控可见 panel |
| LayoutManager 没掌控实际布局 | `EditorHost::Draw()` 直接 `DockSpaceOverViewport(0, ...)`, 未由 Shell 提供稳定 dockspace | 默认 layout 和实际 dockspace 断开 |
| 默认 project layout 生成不可靠 | `CreateProjectFromTemplate()` 用 transient ImGui context 直接保存 ini, 没构建真实 shell/panel layout | `.duct/editor/default_layout.ini` 可能没有意义 |
| 菜单位置错误 | `DrawMainMenuBar()` 在 panel draw 后调用, 且是 ImGui 主菜单条 | Logo/title/window buttons 与 menu 分离 |
| ImGui frame 顺序仍有问题 | `EditorRenderPath::Tick()` 先 `BeginEditorFrame`, 后 `imgui->BeginFrame()` | capture state 和 frame UI 状态可能滞后 |
| 平台窗口缺少自绘标题栏能力 | `WindowDesc` 当前只有 title/width/height/vsync/resizable/highDpi | 无法做真正 Windows chrome |

## 4. 总体架构

目标架构分四层:

```text
duct_editor.exe
  -> EditorBootstrap
      -> ProjectLauncherApp
      -> EditorWorkspaceApp

EditorWorkspaceApp
  -> Application
      -> EditorRenderPath
          -> EditorHost
              -> EditorShell
                  -> EditorTopArea        // Phase A Workspace Shell 客户区 UI
                  -> EditorDockspace
                  -> EditorPanelRegistry
                  -> EditorStatusBar

duct_platform
  -> Window custom chrome support         // B5 only
      -> decoration mode
      -> hit-test regions
      -> window commands
```

关键点:

- `EditorBootstrap` 决定当前是 Launcher 还是 Workspace。
- `ProjectLauncherApp` 不创建 ScenePreviewRenderPath。
- `EditorWorkspaceApp` 必须绑定有效 Project。
- `EditorShell` 是 Workspace Shell 的顶层 UI owner。
- `duct_platform` 的自绘标题栏能力属于 B5, 不参与 A1。
- `EditorHost` 只做 app/render/framework 的粘合, 不继续扩张成 UI 总管。

## 5. 平台前置: Editor Chrome via SDL3 Hit-Test

editor chrome 用 **SDL3 borderless 窗口 + `SDL_SetWindowHitTest` 回调** 实现, ImGui 在客户区画顶栏。
**不写 Win32 `WM_NCHITTEST`。** 这是一套跨平台代码, 不是 Windows 专属。

代码现实(已核实): 本项目就是 SDL3(`vcpkg.json` 依赖 `sdl3`, `platform.cpp` 用
`SDL_CreateWindowWithProperties`), 且 `window.h::GetNativeHandle()` 已返回 `SDL_Window*`。

> **排序修正**: chrome 是 net-new 产品面, **不是** 让编辑器可用的硬化项, 因此**不再是 Batch 0**。
> 它排在产品面阶段的最后(见 §15)。让编辑器可用的是 §10(Panel Registry + LayoutManager
> 接进 Host)= §15.0 的 **A1**, 那个先做。

### 5.1 平台无关窗口装饰合同

在 `engine/platform/window.h` 引入(形状几乎与 SDL3 hit-test API 1:1):

```cpp
enum class WindowDecorationMode : std::uint8_t {
    Native,
    CustomChrome,   // borderless + hit-test
};

// 与 SDL_HitTestResult 一一对应; 没有单个 Resize, 用 8 个方向变体
enum class WindowChromeHitZone : std::uint8_t {
    Client,
    Drag,           // -> SDL_HITTEST_DRAGGABLE
    ResizeLeft, ResizeRight, ResizeTop, ResizeBottom,
    ResizeTopLeft, ResizeTopRight, ResizeBottomLeft, ResizeBottomRight,
};

enum class WindowCommand : std::uint8_t {
    Minimize, Maximize, Restore, ToggleMaximize, Close,
};

struct WindowChromeRegion {
    WindowChromeHitZone zone = WindowChromeHitZone::Client;
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
};
```

`Window` 新增:

```cpp
[[nodiscard]] auto SetDecorationMode(WindowDecorationMode mode) -> Result<void>;
[[nodiscard]] auto SetChromeHitRegions(std::span<const WindowChromeRegion> regions) -> Result<void>;
[[nodiscard]] auto ExecuteWindowCommand(WindowCommand command) -> Result<void>;
[[nodiscard]] auto IsMaximized() const -> Result<bool>;
```

注意按钮(min/max/close)不进 `WindowChromeHitZone` —— 它们是 chrome 里的普通 ImGui 按钮(命中
`Client`), 点击时由 bridge 调 `ExecuteWindowCommand`。hit-zone 只负责 OS 级的 drag/resize 委托。

### 5.2 SDL3 实现要求

实现位置(全部藏在 `duct_platform` 内部):

- `engine/platform/window.h` / `platform.cpp` / `CMakeLists.txt`
- **不需要** `windows/window_chrome_win32.{h,cpp}` —— 第一阶段不写任何 Win32 私有代码。

实现规则:

- **decoration mode 运行时切换靠 `SDL_SetWindowBordered(window, bordered)`**, 不是只靠 create flag:
  `Native` → `SDL_SetWindowBordered(true)`; `CustomChrome` → `SDL_SetWindowBordered(false)` + 装 hit-test。
  这样 Phase A(native)→ B5(custom)可同窗口切换, 不必重建窗口。
- 建窗口加 `SDL_WINDOW_RESIZABLE`(borderless 可后置切换, 但 RESIZABLE 必须建窗口时就有 ——
  缺它 resize hit-test 不触发, 且 `SDL_MaximizeWindow` 不生效)。
- `SDL_SetWindowHitTest(window, cb, ctx)`; 回调把 `WindowChromeRegion` 命中翻译成
  `SDL_HitTestResult`:
  - 标题栏空白 → `SDL_HITTEST_DRAGGABLE`
  - 8 个边/角 → `SDL_HITTEST_RESIZE_*`(无单个 `SDL_HITTEST_RESIZE`)
  - 菜单/按钮/输入框 → `SDL_HITTEST_NORMAL`
- 窗口命令(`ExecuteWindowCommand`)映射:
  - `Minimize` → `SDL_MinimizeWindow`
  - `Maximize` → `SDL_MaximizeWindow`(需 RESIZABLE)
  - `Restore` → `SDL_RestoreWindow`
  - `ToggleMaximize` → `IsMaximized() ? Restore : Maximize`
  - **`Close` 不直接销毁窗口** —— 它向 app loop 发 close/quit 请求, 走 §6 的
    dirty-document guard → save prompt → 有序 shutdown。把 close 当成 `SDL_DestroyWindow`
    会跳过 dirty 保护和 shutdown 顺序。
- **max/restore 是异步请求**: `SDL_MaximizeWindow`/`RestoreWindow` 在部分窗口系统上是请求,
  最终状态经窗口事件反映。chrome 的 maximize/restore 图标必须从窗口事件或 `IsMaximized()` 查询
  同步, **不能**点完就乐观翻转本地 bool。
- **关键**: 返回 `DRAGGABLE` 后由 **OS 跑移动循环**, 所以 Aero Snap / 边缘平铺**自动可用**。
  绝不允许"自己监听鼠标 + `SDL_SetWindowPosition` 挪窗口"—— 那样会丢掉 Snap。
- editor-app 不能直接 include `SDL.h` / `windows.h`; 只通过 `platform::Window` 接口。
- 官方可抄参考: `SDL3 test/testhittesting.c`。

> 结论: borderless + min/max/close **技术上完全能做, SDL3 接口现成**, 不是风险不可控项。它排在
> 后面纯粹因为它横跨 platform / app / shell / input-capture / dirty-shutdown 多层, 不该和 A1
> 的布局主路径硬化混在一个 batch。

### 5.3 必须防御的 SDL bug(text-input + borderless 拖拽卡死)

**未修的上游 bug `libsdl-org/SDL#12750`**: Windows 上当 text input 处于 active 且窗口 borderless 时,
鼠标拖拽 resize 会卡死整个 app。本项目**特别相关** —— `window.h` 已有
`SetTextInputEnabled`/`SetTextInputArea`, inspector 字段编辑、实体重命名都在用 IME 文本输入。

落地要求:
- 接 chrome 时先确认当前 SDL3 版本是否已修该 bug。
- 未修则在无活跃 resize/drag 时收掉 text input, 或拖拽期间临时 stop text input。
- 这是本方案唯一需要认真对待的风险, 必须在 chrome batch 的验收里显式测到。

### 5.4 不能接受的实现

- 只用 ImGui 画一条假标题栏, 但窗口仍有系统标题栏。
- 标题栏能看但不能拖拽/resize/snap。
- 自己用 `SetWindowPosition` 模拟拖动(丢 Snap)。
- 平台代码散落在 `EditorHost`、`EditorShell`、`imgui_backend`。
- 点击窗口按钮只改局部状态, 不调用真实 OS window command。

## 6. Project Launcher 架构

### 6.1 启动路径

```text
main()
  -> ParseEditorArgs
  -> EditorBootstrap::Run(args)
      no project       -> RunProjectLauncher()
      project valid    -> RunWorkspace(project)
      project invalid  -> RunProjectLauncher(error)
      dev empty flag   -> RunDevEmptyWorkspace()
```

### 6.2 Launcher 不依赖 Workspace

Launcher 可以复用:

- `duct_platform`
- `duct_rhi`
- `duct_imgui_backend`
- `duct_imgui_theme`
- `duct_editor_project`

Launcher 不允许创建:

- `ScenePreviewRenderPath`
- `EditorHost`
- `SceneDocument`
- `EditorToolManager`
- `ViewportPanel`
- `SceneWorld` 编辑绑定

### 6.3 Launcher UI 合同

Launcher 第一阶段用**普通 SDL native 标题栏 + 客户区内的 LauncherShell 顶部区域**, **不依赖**
Custom Window Chrome(borderless/hit-test)。Custom Window Chrome 到 §15 Phase B5 时再统一替换
Launcher 与 Workspace 两处的窗口装饰。下图是客户区内的 LauncherShell 布局(顶上那条仍是系统标题栏):

```text
+--------------------------------------------------------------------------------+
| Logo Duct Engine | Projects | Settings                                          |
+--------------------------------------------------------------------------------+
| Create | Import | Scan | Filter Projects                         Sort: Last Edited |
+--------------------------------------------------------------------------------+
| Project list                                                       Action rail     |
|   favorite icon | name | path | version | last opened | Edit           |
|                                                                    Remove         |
|                                                                    Reveal         |
+--------------------------------------------------------------------------------+
| status: editor version, project index diagnostics                                  |
+--------------------------------------------------------------------------------+
```

必须支持:

- Create
- Import/Open
- Scan
- Filter
- Sort
- Recent projects
- Missing/corrupt project diagnostics
- Remove from list
- Reveal in Explorer

第一阶段可暂不支持:

- Asset Store
- Run game
- Duplicate project
- Manage tags

这些未实现项如果出现在 UI 上, 必须是 disabled 且语义明确, 不允许假按钮。

## 7. ProjectIndex 数据模型

位置建议: `engine/tools/editor_project/project_index.{h,cpp}`。

B2a 状态: 已实现 `EditorProjectIndex` / `EditorProjectIndexEntry` 数据模型、atomic
save/load、upsert/remove/mark-missing 基础 API。Launcher UI actions 仍未接线。

理由:

- 它是 editor tooling/project tooling 数据, 不是 runtime scene 数据。
- Project Launcher 和后续 CLI project 工具都可能用它。
- 不应该放在 `editor-app`, 否则无法测试和复用。

建议结构:

```cpp
struct EditorProjectIndexEntry {
    core::ProjectId projectId;
    std::string displayName;
    std::filesystem::path projectPath;
    std::filesystem::path projectRoot;
    std::string engineVersion;
    std::uint64_t lastOpenedUnixSeconds = 0;
    bool favorite = false;
    bool missing = false;
    std::string diagnostic;
};

struct EditorProjectIndex {
    std::uint32_t version = 1;
    std::vector<EditorProjectIndexEntry> projects;
};
```

规则:

- key 是 `ProjectId`, 不是 path hash。
- path 用 canonical path 存储。
- 文件缺失不删除 entry, 标记 missing。
- project manifest 解析失败不删除 entry, 标记 corrupt diagnostic。
- Remove 只删 index entry, 不删磁盘目录。
- Scan 必须有用户指定 root, 不默认扫整个盘。

## 8. Workspace 架构

### 8.1 Workspace 必须 project-bound

目标:

```cpp
struct EditorWorkspaceDesc {
    config::Project project;
    const char* engineResourceRoot = nullptr;
};

auto RunEditorWorkspace(const EditorWorkspaceDesc& desc) -> Result<void>;
```

正常 Workspace 中:

- `EditorProjectSession::HasProject()` 必须为 true。
- `SceneDocument` 必须存在, 除非 project scene load 返回显式错误并进入错误页面。
- Save/Open/Close Project 都以当前 project 为前提。
- `ProjectPanel` 不再显示 `No project loaded.` 作为正常状态。

保留:

- `RunDevEmptyWorkspace()` 用于调试 viewport/tools/layout, 显示水印。

### 8.2 EditorWorkspaceContext

建议新增 workspace context, 把 project/document/layout/session 集中成一个硬边界:

```cpp
struct EditorWorkspaceContext {
    config::Project project;
    EditorProjectSession projectSession;
    editor_framework::EditorDocumentRegistry documents;
    std::filesystem::path userProjectLayoutPath;
    std::filesystem::path projectRecommendedLayoutPath;
    bool dirty = false;
};
```

这个 context 不能拥有 platform window 或 RHI device。那些属于 app/render path。

## 9. EditorShell 架构

### 9.1 Shell 职责

新增 `engine/ui/editor_framework/editor_shell.{h,cpp}`。

`EditorShell` 负责:

- 绘制 Workspace Shell 顶部客户区区域
- 绘制主菜单
- 绘制 top toolbar
- 创建稳定 dockspace
- 调用 panel registry 绘制 panels
- 绘制 status bar
- 调用 layout manager load/apply/save/reset

`EditorShell` 不负责:

- 创建 Application
- 创建 ScenePreviewRenderPath
- 加载 project manifest
- 保存 scene 文件
- 直接调用 Win32/SDL
- Phase A 不生成 custom chrome hit-test regions
- Phase A 不绘制 min/max/close 窗口按钮

### 9.2 Chrome 与 Shell 分层

需要分成两个概念:

| 概念 | 所属层 | 职责 |
|---|---|---|
| `EditorShell` | `editor_framework` | 画 Workspace 客户区 UI, dockspace/panel/status; Phase A 不计算 chrome hit regions |
| `EditorChromeBridge` | `editor-app` | B5 only: 把 shell/chrome hit regions 提交给 `platform::Window`, 执行窗口命令 |
| `platform::Window` | `duct_platform` | B5 only: 真正改变窗口装饰、处理 hit-test、min/max/close |

这样做的原因:

- framework 可以测试和复用。
- app 层负责和平台窗口交互。
- platform 层隔离 SDL/Win32。
- Phase A 只接 Workspace Shell / Layout 主路径; B5 才接 EditorChromeBridge 和平台 hit-test。

### 9.3 顶部布局(两行 — 与 §2.3 一致)

caption 行用约 30–34 logical px, toolbar 行用约 32–36 logical px, 按 DPI 缩放。

```text
caption 行 (细, Phase A):
  left:  [logo 20x20] [Duct Engine] [File] [Edit] [View] [Tools] [Help]
  right: [ProjectName / SceneName / dirty dot]

caption 行 (B5 Custom Window Chrome):
  right additionally: [minimize] [maximize/restore] [close]

toolbar 行 (稍高, 留白):
  [Save] | [Undo] [Redo]
```

规则:

- Logo 和 menu 在 caption 行同一行。
- menu 不是 `BeginMainMenuBar()` 的全局主菜单条, 而是 caption row 内的 menu widgets。
- toolbar 行只放高频**全局**命令(Save/Undo/Redo), 单独一行有呼吸感。
- **Transform 工具(Select/Move/Rotate/Scale)不在 top bar** —— 放视口左上角 overlay(见 §12.3),
  Q/W/E/R 快捷键保留。
- **不画无后端的壳**: 无 `Window`/`Help`-多窗口菜单、无 command palette 搜索框, 直到后端存在。
- Phase A 的 caption 区域不注册 `WindowChromeHitZone::Drag`。
- B5 接入 Custom Window Chrome 后, caption 空白区才注册为 `WindowChromeHitZone::Drag`。
- B5 接入 Custom Window Chrome 后, 菜单、按钮、输入框区域命中 `Client`, 不拖动窗口。
- B5 接入 Custom Window Chrome 后, 窗口按钮是 caption 里的普通 ImGui 按钮(命中 `Client`), 点击调 `ExecuteWindowCommand`。
- B5 接入 Custom Window Chrome 后, resize border 由 platform hit-test(§5.2 的 8 个方向变体)提供。

### 9.4 Dockspace

Shell 创建稳定 dockspace:

```cpp
constexpr std::string_view kEditorMainDockspace = "duct.editor.main_dockspace";
```

要求:

- dockspace 的 ImGui ID 由 Shell 统一生成。
- `EditorLayoutManager::ApplyDockBuilderLayout()` 接受 dockspace id 或 shell layout context, 不再内部猜 `ImGui::GetID("MainDockSpace")`。
- panels 使用稳定 label: `Title###stableName`。
- `EditorHost::Draw()` 不再直接画各个 panel。

默认布局:

```text
root dockspace
  left 18%: Scene Hierarchy
  right 22%: Inspector
  bottom 24%: Project + Console
  center: Viewport
```

## 10. Panel Registry 与 LayoutManager 补救

### 10.1 Panel 迁移

当前直接成员:

- `ViewportPanel viewportPanel`
- `HierarchyPanel hierarchyPanel`
- `InspectorPanel inspectorPanel`
- `ProjectPanel projectPanel`

迁移目标:

- 全部注册进 `EditorPanelRegistry`。
- `EditorPanelRegistry::DrawAll()` 是主路径。
- panel open/close 状态归 registry 或 shell 管。
- default dock slot 来自 panel desc。

### 10.2 LayoutManager 补救

必须改:

- `ApplyDockBuilderLayout()` 不再自己找 `"MainDockSpace"`。
- `BuildDefaultLayoutIni()` 必须先应用 shell default layout, 再 serialize。
- `CreateProjectFromTemplate()` 不再用空 transient ImGui 状态直接写 layout。

建议新增:

```cpp
struct EditorDefaultLayoutDesc {
    ImGuiID dockspaceId = 0;
    EditorPanelRegistry* panels = nullptr;
};

auto ApplyBuiltInDefaultLayout(const EditorDefaultLayoutDesc& desc) -> Result<void>;
auto BuildBuiltInDefaultLayoutIni(const EditorDefaultLayoutDesc& desc) -> Result<std::string>;
```

## 11. Command / Menu / Toolbar 统一

当前 `EditorCommandRegistry` 已有 stableName/displayName/defaultActionName, 但 top bar 需要 presentation。

新增:

```cpp
struct EditorCommandPresentation {
    std::string_view iconName;
    std::string_view tooltip;
    std::string_view category;
    std::uint32_t order = 0;
    bool showInMenu = true;
    bool showInGlobalToolbar = false;   // Save/Undo/Redo 等全局命令
    bool showInViewportOverlay = false; // transform 工具等视口上下文命令
    bool checkable = false;
};

struct EditorCommandState {
    bool enabled = true;
    bool checked = false;
    std::string_view disabledReason;
};
```

最低命令集:

| 命令 | 菜单 | GlobalToolbar | ViewportOverlay | enabled 条件 |
|---|---|---|---|---|
| `duct.command.file.new_project` | File | false | false | launcher/workspace 均可 |
| `duct.command.file.open_project` | File | false | false | 总是 |
| `duct.command.file.close_project` | File | false | false | workspace project loaded |
| `duct.command.file.save` | File | true | false | active document dirty |
| `duct.command.edit.undo` | Edit | true | false | command stack can undo |
| `duct.command.edit.redo` | Edit | true | false | command stack can redo |
| `duct.command.view.reset_layout` | View | false | false | shell/layout initialized |
| `duct.command.tool.select` | Tools | false | true | workspace |
| `duct.command.tool.translate` | Tools | false | true | workspace |
| `duct.command.tool.rotate` | Tools | false | true | workspace |
| `duct.command.tool.scale` | Tools | false | true | workspace |

规则:

- menu、toolbar、shortcut、未来 command palette 必须执行同一 command。
- disabled 命令可见但不可点, 不允许直接消失。
- tool active state 由 `EditorToolManager` 提供 checked 状态。

## 12. Viewport / Grid / Gizmo

### 12.1 Viewport

Viewport panel 必须一直存在。

状态:

- `LoadingTexture`
- `Ready`
- `RenderError`
- `NoValidSize`

不允许:

- `viewportTextureAvailable == false` 时不画 viewport panel。
- 用 magic 1280x720 当真实 viewport size。

### 12.2 Grid

- Grid 默认开启。
- 当前 CPU overlay 可以继续使用。
- 后续 GPU grid pass 是单独批次, 不能阻塞本 remediation。
- theme 缺失时显式 diagnostic, 不 hardcoded fallback color。

### 12.3 Gizmo

- transform tool button 在**视口左上角 overlay** 可见(不在全局 top bar; 见 §2.3/§9.3)。
- no selection 时按钮仍可见, gizmo 不显示。
- selection stale 要先 sanitize, 不让 Inspector/Tool 把整帧炸掉。
- gizmo 继续走 transaction/document command path, 不允许 direct ECS write fallback。

## 13. Frame 顺序补救

当前问题:

```text
host.BeginEditorFrame()
scene.Tick()
imgui.BeginFrame()
host.Draw()
```

目标:

```text
Poll platform events
  -> imgui.ProcessEvent
  -> platform input snapshot

Begin render frame
  -> imgui.BeginFrame()
  -> shell computes current frame capture/client UI state
  -> host.BeginEditorFrame(frame capture + input)
  -> scenePreview.Tick(editor camera already submitted)
  -> host.Draw(shell + panels)
  -> imgui.EndFrame()
```

规则:

- capture state 是 frame-current, 不是 event-current。
- RMB viewport navigation 不抢文本框、菜单、modal 的输入。
- Phase A 无 custom chrome hit-test; B5 接入后, 标题栏 drag/client hit-test 也要参与输入路由。

## 14. 文件与模块计划

### 14.1 新增或修改文件

平台(B5 Custom Window Chrome):

- `engine/platform/platform.h`
- `engine/platform/window.h`
- `engine/platform/platform.cpp`
- `engine/platform/CMakeLists.txt`
- (第一阶段**不**新增 Win32 私有文件; chrome 走 SDL3 hit-test, 见 §5.2)
- `docs/architecture/01-core/01-platform.md`

Launcher / Bootstrap(B1/B2, `editor_chrome_bridge` 除外):

- `editor-app/main.cpp`
- `editor-app/app/editor_app.h`
- `editor-app/app/editor_app.cpp`
- 新增 `editor-app/app/editor_bootstrap.{h,cpp}`
- 新增 `editor-app/app/project_launcher_app.{h,cpp}`
- 新增 `editor-app/app/editor_chrome_bridge.{h,cpp}` // B5 only
- `editor-app/app/CMakeLists.txt`

Project tooling(B2):

- 新增 `engine/tools/editor_project/project_index.{h,cpp}`
- `engine/tools/editor_project/project_template.cpp`
- `engine/tools/editor_project/CMakeLists.txt`

Shell / framework(A1):

- 新增 `engine/ui/editor_framework/editor_shell.{h,cpp}`
- `engine/ui/editor_framework/editor_command_registry.*`
- `engine/ui/editor_framework/editor_menu_registry.*`
- `engine/ui/editor_framework/editor_panel_registry.*`
- `engine/ui/editor_framework/editor_layout_manager.*`
- `engine/ui/editor_framework/editor_services.h`

Workspace(A1/A2):

- `editor-app/app/editor_render_path.cpp`
- `editor-app/app/editor_host.{h,cpp}`
- `editor-app/app/editor_scene_binding.*`
- `engine/ui/editor_panels/*`

文档:

- `docs/architecture/04-editor/editor-framework.md`
- `docs/architecture/05-infrastructure/editor-app.md`
- `docs/architecture/05-infrastructure/editor-project.md`
- `docs/architecture/CODEBASE_REALITY.md`

### 14.2 不允许修改的方向

- 不把 Project Launcher 写成浏览器或 WebView。
- 不让 `editor_framework` include `engine/application/`。
- 不让 `editor_panels` 反向依赖 `editor-app`。
- 不把 custom chrome 的 Win32 代码散到 UI widgets 里。
- 不为快速跑通引入 fake project、path hash project id、runtime handle layout id。

## 15. 分批执行计划

### 15.0 执行阶段(排序修正 — 硬化先, 产品面后)

原排序把最难、最平台脆弱的 chrome 当 Batch 0 前置, 把"让编辑器可用"的布局接线埋到 Batch 5。
这与"冻结范围、硬化架构"阶段冲突。修正为两阶段:

**Phase A — 硬化(现在做, 不需要解冻, 让编辑器变可用):**
- **A1 = WorkspaceShell + 原 Batch 5**(Panel Registry + LayoutManager 接进 Host)。这是修 #1「无布局」的正解,
  纯接线已写好已测的组件。**第一个做。** A1 不做 CustomWindowChrome / hit-test / window buttons。
- **A2 = 原 Batch 7**(frame order / capture)。
- **A1 前置(无代码, 先做):**
  1. **#2 dock 崩溃**: 先跑 debug 构建、dock 一个面板、抓真实 `IM_ASSERT` 文本 + 栈。**别在没有
     assert 文本前改代码。** 已排除"漏 End()"(四面板 Begin/End 全平衡)。
  2. **#3 启动崩溃**: 先 **clean rebuild** 排除 stale `.obj`(近期改过 core 头, stale obj →
     `0xC0000005` 而非编译错)。survive clean build 才是真代码缺陷。
  3. **#1b label 漂移(必须在 A1 内一起修)**: `ApplyDockBuilderLayout` 按 `Title###stableName`
     dock(`Viewport###duct.viewport` / `Hierarchy###duct.hierarchy` / `Inspector###duct.inspector`),
     但面板实际 `Begin("Viewport")` / `Begin("Scene Hierarchy")` / `Begin("Inspector")` —— ID 不符,
     DockBuilder 指向不存在的窗口。且 builder 用 `GetID("MainDockSpace")`, host 用
     `DockSpaceOverViewport(0,...)` 生成的是不同 id。A1 必须先统一 label 生成 + dockspace id,
     否则接线后默认布局静默 no-op。

**Phase B — 产品面(需显式解冻, 净新增功能):**
- **B1 = 原 Batch 1**(Bootstrap 模式拆分)
- **B2 = 原 Batch 2**(ProjectIndex + Launcher)
- **B3 = 原 Batch 3**(Workspace project invariant)
- **B4 = 原 Batch 6**(Command presentation / toolbar)
- **B5 = CustomWindowChrome only**(原 Batch 0 + 原 Batch 4 的 window chrome 部分)—— chrome 用 §5 的 SDL3 hit-test,
  **排在最后**, 风险最高。EditorShell/WorkspaceShell 已在 A1 建立, B5 只升级窗口装饰。
- **B6 = 原 Batch 8**(文档 / 归档 / archmap)

下面各 Batch 描述保留原编号供参考, 实际执行按上面 Phase A→B 顺序。

### Batch 0: (已重排到 Phase B5) Editor Chrome — SDL3 hit-test

> **不再是 Batch 0 前置。** 实现手段见 §5(SDL3 borderless + `SDL_SetWindowHitTest`, 跨平台一套,
> 不写 Win32)。排在 Phase B 最后做。

工作:

1. 在 `duct_platform` 引入 §5.1 的 `WindowDecorationMode` / `WindowChromeHitZone` / `WindowCommand`。
2. SDL3 后端: borderless+resizable 窗口 + hit-test 回调 + window command(§5.2)。
3. 防御 §5.3 的 text-input + borderless 拖拽卡死 bug。
4. 增加可测试的 region resolver 单元测试。
5. 更新 platform 架构文档。

验收:

- editor 可创建无系统标题栏窗口(全平台一套实现)。
- shell 提交 drag region 后可拖动窗口, **Aero Snap / 边缘平铺正常**(OS 跑移动循环)。
- resize border 可工作(窗口带 `SDL_WINDOW_RESIZABLE`)。
- minimize/maximize/close 调用真实 OS window command。
- text-input active 时拖拽 resize 不卡死 app。

### Batch 1: Bootstrap 模式拆分

目标: 默认启动进入 Project Launcher。

工作:

1. 新增 `EditorBootstrap`。
2. CLI 增加 `--dev-empty-workspace`。
3. `--project` 先验证 project, 再进入 workspace。
4. 无参数进入 launcher。
5. project 失败进入 launcher 错误状态。
6. Launcher 使用 CMake 注入的专用 engine config 绝对路径创建较小的 resizable OS 窗口，并在进入 `Application::Create` 前显式预检 config 存在；不要只缩小 ImGui 内容，也不要改全局 workspace 默认窗口尺寸，不依赖进程 CWD。
7. 本批允许 launcher skeleton 在 app render path 内直接调用 Dear ImGui；记录为后续技术债，B2+ 应抽成 editor UI adapter/widgets，避免上层长期直接依赖 ImGui immediate calls。

验收:

- 无参数启动不再出现空 Workspace。
- `--project valid.ductproj` 进入 Workspace。
- `--project invalid.ductproj` 进入 Launcher 并显示错误。
- Launcher 初始 native 窗口约 1000x640，仍可 resize。

### Batch 2: ProjectIndex 与 Launcher

目标: 做出 Godot 风格的 native Project Launcher 基础闭环。

工作:

1. 新增 `ProjectIndex` 数据模型和 atomic IO。B2a 已完成。
2. 实现 Create/Open/Import/Scan/Remove/Reveal。
3. Create 调用现有 `CreateProjectFromTemplate()`。
4. Open/Import 调用 `config::LoadProject()`。
5. 成功打开后 upsert index。
6. Launcher 使用 native titlebar + LauncherShell 客户区顶栏; CustomWindowChrome 到 B5 再统一替换。

验收:

- 创建项目后进入 Workspace。
- 重新启动后能看到 recent project。
- 缺失 project 显示 missing, 不静默删除。
- Remove 只删 index。

### Batch 3: Workspace Project Invariant

目标: 正常 Workspace 不再支持 optional project。

工作:

1. 新增 `RunEditorWorkspace(EditorWorkspaceDesc)`。
2. `EditorRenderPath::Create()` 正常路径要求 project。
3. `EditorHost::Initialize()` 正常 workspace 下 project 不可为空。
4. no-project 迁移到 `RunDevEmptyWorkspace()`。
5. `ProjectPanel` 去掉正常路径下的 `No project loaded.`。

验收:

- 正常 Workspace 中 `projectSession.HasProject()` 恒 true。
- Save command 不再需要猜测 no-project 正常路径。
- dev empty workspace 有清晰水印和限制。

### Batch 4: EditorShell 与 Top Chrome(历史编号; Shell 部分并入 A1, CustomWindowChrome 部分并入 B5)

目标: Logo、menu、toolbar、window controls 成为一体化 top shell。

工作:

1. 新增 `EditorShell`。 // A1 WorkspaceShell
2. 新增 `EditorChromeBridge`。 // B5 only
3. Shell 画 integrated top bar。 // A1, 不含 window buttons
4. Shell 生成 chrome hit regions。 // B5 only
5. Bridge 提交 regions 到 `platform::Window`。 // B5 only
6. Bridge 执行 minimize/maximize/close。 // B5 only
7. `EditorHost::Draw()` 改为调用 shell。 // A1

验收:

- A1: Logo/menu/undo/redo 在 WorkspaceShell 顶部客户区可见, 仍使用系统标题栏。
- B5: Windows 上没有系统标题栏。
- B5: Logo/menu/undo/redo/window buttons 在同一顶部 chrome。
- B5: 拖拽/最大化/关闭正常。

### Batch 5: Panel Registry 与 LayoutManager 主路径

目标: 默认布局由 Shell/LayoutManager 真实掌控。

工作:

1. 注册 Viewport/Hierarchy/Inspector/Project/Console panels。
2. `EditorPanelRegistry::DrawAll()` 成为正常 draw path。
3. `EditorLayoutManager` 接受 shell dockspace id。
4. 默认 layout 通过 DockBuilder 应用。
5. Reset Layout command 接线。
6. Project template 暂不离线生成 `.duct/editor/default_layout.ini`; 首次打开由真实 Shell/LayoutManager 应用 built-in layout。

验收:

- 首帧出现专业默认布局。
- 用户不需要手动 dock。
- Dock panel 不崩溃。
- Reset Layout 可恢复。

### Batch 6: Command Presentation 与 Toolbar

目标: menu、toolbar、shortcut 共用同一 command。

工作:

1. 扩展 command presentation/state。
2. Shell 按 metadata 画 toolbar。
3. Undo/Redo/Save/Tools 都走 command registry。
4. active tool checked 状态接入。
5. disabled command 可见但不可点。

验收:

- Undo/Redo 在 Edit menu 和 top bar 都可见。
- Transform tools 在 Tools menu 和**视口左上角 overlay** 可见(不在全局 top bar)。
- 快捷键、菜单、按钮行为一致。

### Batch 7: Frame Order 与 Capture

目标: 修正 ImGui/frame/input/chrome 顺序。

工作:

1. `imgui->BeginFrame()` 移到 host frame 前。
2. frame-current capture state 传入 host/shell。
3. 为 B5 预留 chrome hit-test/client routing; A2 不接 custom chrome hit-test。
4. viewport navigation 只在 viewport active 时工作。

验收:

- 打开菜单/文本框时 WASD/RMB 不误触 viewport。
- B5 接入后, 标题栏拖拽和菜单点击不互相污染。

### Batch 8: 文档、归档、archmap

目标: 文档不再骗后续 agent。

工作:

1. 更新 editor-framework/editor-app/editor-project/platform 架构文档。
2. 更新 `CODEBASE_REALITY.md`。
3. 已完成 E6 specs 移出 `docs/plans/` 到 archive。
4. 如改 front-matter/targets/deps, 跑 archmap generate。

验收:

- `docs/plans/` 只剩 active plan。
- reality doc 明确 Project Launcher / Workspace Shell 状态。
- 生成文件和 archmap 校验通过。

## 16. 验证命令

docs-only 更新:

```powershell
git diff --check
```

实现批次本地标准门禁:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure
```

架构文档/target/front-matter 变更:

```powershell
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

如果没有 console script:

```powershell
python -m archmap.cli check
python -m archmap.cli generate
python -m archmap.cli check --generated
```

## 17. 手工验收清单

### Launcher

1. 无参数启动: 看到 Project Launcher。
2. Launcher 顶部第一阶段是 native titlebar + LauncherShell 客户区顶栏; B5 后才是 CustomWindowChrome。
3. Create 项目后进入 Workspace。
4. 重启 editor 后 recent project 出现。
5. project 路径缺失时 entry 显示 missing。
6. Remove 只从列表移除, 不删磁盘。

### Workspace

1. Phase A: Workspace 使用系统标题栏, 客户区内有 WorkspaceShell 顶部区域。
2. Phase A: Logo、File/Edit/View/Tools、Undo/Redo 在客户区 top area; Transform tools 在视口左上角 overlay。
3. 默认 Viewport 居中, Hierarchy 左侧, Inspector 右侧, Project/Console 底部。
4. Grid 默认可见。
5. 选中实体后 transform gizmo 可见。
6. Undo/Redo toolbar/menu/shortcut 行为一致。
7. 任意 dock/undock panel 不崩溃。
8. Reset Layout 恢复默认布局。
9. 关闭 project 前 dirty document 有明确处理。

### Windows chrome(B5 only)

1. 顶部空白区域可拖动窗口。
2. 双击顶部空白区域最大化/还原。
3. 最小化/最大化/关闭按钮行为正确。
4. 窗口边缘 resize 正常。
5. Windows Snap 正常。
6. DPI 缩放后 hit-test 区域仍对齐。

## 18. Commit 切分

建议提交:

1. `refactor(editor): route panels through shell layout`
2. `fix(editor): align imgui frame capture order`
3. `feat(editor): add launcher workspace bootstrap`
4. `feat(editor): add project index and launcher`
5. `refactor(editor): require project workspace context`
6. `feat(editor): add command toolbar presentation`
7. `feat(platform): add custom window chrome contract`
8. `refactor(editor): introduce editor chrome bridge`
9. `docs(editor): sync launcher shell architecture`

规则:

- 不把注释清理混进架构提交, 除非该注释正好在被改代码旁边且已经错误。
- 不再重复做 `duct::math` 全仓清理, 当前历史已有对应提交。
- 每个 batch 单独跑能覆盖它的测试。

## 19. 停止条件

遇到以下情况必须停止实现并回报, 不允许继续补丁式推进:

- Windows custom chrome 只能画出来, 但无法保留 resize/snap/drag 原生行为。
- `EditorShell` 无法在不依赖 `engine/application/` 的情况下设计清楚。
- Project Launcher 为了复用代码必须创建 `EditorHost` 或 `ScenePreviewRenderPath`。
- LayoutManager 无法拿到稳定 dockspace id。
- Workspace 仍需要把 project 作为 optional 正常状态。
- 任何持久数据需要 path hash/runtime handle 才能跑通。

## 20. 最终完成标准

本 remediation 完成后, 后续增加 Asset Browser、Mouse Picking、Play Mode、多场景 tab、Console、Profiler 时:

- 不需要再改 `EditorHost` 的巨型 draw 函数。
- 新 panel 通过 registry 加入。
- 新 top bar 命令通过 command presentation 加入。
- 新 project 操作通过 ProjectIndex/ProjectSession 加入。
- 新窗口 chrome 行为通过 platform/window contract 加入。
- Workspace 永远从有效 project 开始, 不再继承 no-project 分支污染。
