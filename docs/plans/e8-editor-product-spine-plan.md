# E8 Editor Product Spine Plan

> Status: active macro plan (not yet started — planning only)
> Scope: industrial editor product spine: `editor-app` decomposition, `EditorWorkbench`,
> true empty scene product path, document lifecycle, render preview seams, analytic grid, native
> file/folder dialogs, required Windows-native-preserving custom titlebar/chrome, minimal launcher/workbench workflow
> wiring, and a `ui_lab` workspace workflow for Project Launcher / Editor UI experiments.
> Language: Chinese (code identifiers in English)
> Created: 2026-07-02
> Updated: 2026-07-02
> Related reality: `docs/architecture/CODEBASE_REALITY.md`
> Verified probes: `forward-ibl-skybox-coupling`, `editor-overlay-pass-seam`, close/quit routing

## 0. Implementation progress

- 尚未开始。本文件是方向锁定 + 工业化批次分解,不是已实现记录。
- 本计划替代早期 E8A/E8B/E8C/E8D/E8E/E8F 字母批次。后续可执行 spec 统一按
  `batch-e8-1-...-spec.md`、`batch-e8-2-...-spec.md` 命名。
- 本阶段的目标不是设计正式 editor 界面,也不是做一个临时可看的 editor demo,而是把 editor 产品
  主干的 owner、入口、窗口、document、viewport、platform 能力一次打正。launcher/editor UI 叙事、
  布局和视觉语言在 `ui_lab` 的 workspace workflow 中由用户迭代;产品路径不得依赖 lab 代码、
  隐藏 scene entity、路径 hash、默认磁盘路径或 silent fallback。
- `CustomEditorChrome` 是本阶段 final product 的必交地基,不是后续 polish。它不是"丢掉系统窗口
  好处的廉价 borderless";目标是保留 Windows/DWM 原生窗口行为,只把顶部可视 chrome 交给 Duct
  自绘。它必须经平台层 window/chrome API 落地,并与 OS close event 共用 dirty close guard。

## 1. Goal

交付 Duct Editor 的**阶段性 final product**:一个稳定、工业化、可持续扩展的编辑器产品主干。
完成后,后续 Asset Browser、Material Editor、Play Mode、Cook/Pack、Prefab、Multi-scene、插件工具
不需要再推翻 `editor-app` 主架构。

完成时应达到:

- 启动:`duct_editor` 无参数进入 Project Launcher;valid `--project` 进入 Workbench;invalid
  `--project` 回 Launcher 并显示阻塞诊断;Release/product build 不允许无 project Workbench。
  `--dev-empty-workspace` 仅限 Debug/Development、自动化测试或 lab harness。
- `editor-app`:拆掉业余化 `EditorHost` 巨石;`EditorRenderPath` / `ProjectLauncherRenderPath` 只是
  Application render-path adapter;`EditorWorkbench` 是 workspace 产品 owner;各 workflow controller
  边界清晰、可测试。
- 场景:项目默认 scene 是真 0 用户实体 Empty Scene;缺失 default scene 时创建 0 实体 document 并把
  source 设为项目 default scene path,首次 Save 可落盘;只有 Debug/Development `--dev-empty-workspace`、
  unit/integration test harness 或 lab harness 才允许无 project 的 Unsaved document,Save 触发
  SaveAsRequired。
- 视口:Blender 风格 void 背景(平灰,无天空)+ editor preview studio IBL 打光(拖入 PBR mesh 不黑)+
  analytic infinite grid + 轴线。editor camera/grid/preview environment 均是 editor 状态,不进
  SceneSerializer。
- 窗口:支持 `NativeDecorated` 与 Windows-native-preserving `CustomEditorChrome`。Custom chrome
  本阶段只交付平台级窗口能力:自绘顶部 chrome、拖拽、edge/corner resize、minimize、
  maximize/restore、close、窗口状态恢复,并与 OS close 共用 dirty close guard。必须保留 DWM 阴影、
  Win11 圆角、native snap/tile、最大化拖拽还原、DPI/多显示器窗口行为;若平台证明确实保不住某项,
  必须停下来让用户决定,不能默认降级;不规定 editor menu/toolbar/panel 设计。
- Project Launcher:继续作为真实产品入口 workflow;支持 native Browse/Open/Create folder 行为;recent
  index 损坏和写入失败保持可观察、可恢复,不 silent overwrite。launcher 视觉界面不在本阶段定稿。
- 工作区:只交付承载 empty scene viewport、document lifecycle、dirty close、diagnostics contract 所需的
  最小 Workbench 宿主能力;Hierarchy/Inspector/Content Browser/Console/Toolbar/Status bar 的正式 UI
  设计不在本阶段交付。
- Lab:在 `ui_lab` 交付一个明确的 workspace workflow/interface,作为 Project Launcher UI 与 Editor UI
  的试验地;用户可以在其中制作界面,成熟后按 graduation 规则接入正式代码。lab UI 本身不是产品交付,
  产品代码不得 include `labs/**`。

## 2. Non-goals

- Play Mode / runtime simulation session boundary。
- Material Editor / Blueprint / Prefab / Asset Browser / Content Browser / Console。
- Editor / Project Launcher 正式 UI 设计:菜单、toolbar、panel layout、status bar、视觉叙事、图标体系、
  交互细节均由 lab 迭代,不作为本阶段产品验收。
- Asset Database identity / thumbnails / cook/import pipeline,后续接 RF-12。
- Multi-scene tabs。本阶段只做 single active scene document,但 document/source 状态机不能阻塞未来
  多文档扩展。
- 真 environment 拖入/编辑 workflow。本阶段只做 editor-only preview environment;未来用户 scene
  中的 active `EnvironmentComponent` 优先级高于 preview environment。
- Runtime UI、plugin system、dedicated render thread、worker-backed ECS。本计划不得暗示这些已实现。

## 3. Current repo facts

- `editor-app/app/editor_host.cpp` 当前承担 workspace 组合根职责: `EditorShell`、panel/menu/command
  registries、layout、reflection/edit context、scene binding、save/undo/redo、input/tool manager、
  viewport camera、grid CPU overlay、UI runtime 等。它是 E8 必须拆掉的主债务。
- `EditorRenderPath` 已是 `app::IRenderPath` + `app::IRenderFrameLifecyclePath` adapter,并不应该重新
  吸收 document/menu/tool/panel policy。它应只负责 render runtime、ImGui backend/frame lifecycle、
  viewport texture registration、swapchain UI pass 和调用 Workbench。
- `ProjectLauncherRenderPath` 是真实产品入口,不是 lab demo。它已有 create/open/recent/index
  controller,但只有文本路径字段,没有 native file/folder dialog、repair/reset UI 或完整创建向导。
- `engine/tools/editor_project/project_template.cpp` 已经写出 0 entity default scene blob。真正错误的
  "Root + DirectionalLight" fallback 在 `editor-app/app/editor_scene_binding.cpp::BuildMinimalScene`。
- `engine/application/event_routing.cpp` 当前把 `Quit` / `WindowClose` / `WindowFramebufferResize` 归为
  不可消费 system event;`Quit` / `WindowClose` 无条件 request quit。dirty guard 和 custom close
  button 因此需要 application close/quit veto seam。
- `IApplicationControl::RequestQuit()` 已存在,launcher 已用它在选中项目后干净退出当前 app。
- Forward preview 当前可在 editor/test 选择 `AllowNoEnvironment`,但 IBL 和 skybox 绘制由同一个
  environment-present flag 耦合。需要拆 `drawSkybox`,并增加 caller-supplied preview environment
  override 和 scene clear color。
- 当前只暴露 `GetViewportColorFrameGraphResource()`。analytic grid 需要 scene color/depth resource
  getter 以及 `preserveSceneDepth` 门控;runtime game 默认仍不保存 depth。
- `ui_lab` / `rendering_lab` 是 opt-in 沙盒。labs 只能依赖 `engine/`,生产代码不得依赖 labs;成熟组件
  必须毕业到 engine/platform/render 正规层后由产品消费。
- 当前 `ui_lab` 已有 Control、Icon/Button/Toolbar/Panel Shell/Viewport Chrome/Dialog、Theme/DGUI
  Foundation、Diagnostics 等独立窗口,但缺少一个面向 Project Launcher / Editor 制作流程的
  workspace workflow。E8 不应把这些 gallery 直接当产品 UI;它应补一个 lab-only workflow 壳,
  让用户能在 lab 中组合、验证、迭代界面。

## 4. 架构目标

### 4.1 `editor-app` 目标形态

`editor-app` 仍是 L12 Application 边界,也是唯一允许包含 `engine/application/` 头的 editor 库。
但它必须从"一个 Host 巨石"拆成可审计的产品组合:

```text
duct_editor executable
  -> EditorBootstrap / EditorAppFlow
       - command-line decision, launcher/workspace transition
       - no half-initialized Workbench during launcher
  -> ProjectLauncherRenderPath
       - UI-only render-path adapter
       - ProjectLauncherController + native dialog actions
       - shared app UI backend helper, not final launcher UI
  -> EditorRenderPath
       - scene+UI render-path adapter
       - render runtime / ImGui backend / frame lifecycle / swapchain pass
       - calls EditorWorkbench only through explicit lifecycle/event methods
  -> EditorWorkbench
       - workspace product owner
       - owns workflow controllers below
```

`EditorWorkbench` 子 owner:

- `EditorDocumentController`:active document 状态、`SceneDocumentSource`、save/save-as/new/open/close
  策略、dirty guard 决策模型、command context 绑定。
- `EditorViewportController`:editor camera 状态、preview environment 策略、viewport 渲染尺寸、grid 状态、
  未来 picking/snap/gizmo viewport 策略。
- `EditorCommandRouter`:只有测试和当前 glue 所需的最小 document/window 命令分发。它不得定义最终
  menu/toolbar UI,也不得创建产品 shell 契约。
- `EditorSurfaceMount`:用于 viewport/chrome/diagnostic 呈现的最小挂载点。它不得规定
  Hierarchy/Inspector/Content Browser/Console 布局。
- `EditorToolController`:`EditorToolManager`、document 作用域事务、Escape 取消语义。
- `EditorChromeController`:窗口 chrome 模式、逻辑 hit rect、min/max/close 动作与 dirty-close 集成。
  它不负责最终 editor caption/menu/toolbar 设计。
- `EditorDiagnostics`:可恢复错误的收集与呈现契约。最终 console/status UI 推迟到 lab 或单独经用户
  批准的 UI 工作;仅靠日志不等于产品可观测性。
- `EditorSettingsController`:editor 设置、窗口状态与 chrome 模式持久化。最终 editor 布局持久化推迟到
  UI 设计定型后再做。

硬规则:`EditorHost` 在 Batch 1 删除。不保留兼容 wrapper,不允许两个组合根。

### 4.2 空场景契约

```text
Serialized scene      = 0 user entities (no camera/light/env/floor)     -> SceneSerializer clean
Editor camera         = editor state owned by ViewportController         -> not serialized
Editor background     = flat void clear color                            -> render/editor option
Editor preview IBL    = caller-supplied preview environment              -> not an ECS entity
Editor overlay/grid   = analytic grid pass + axis state                  -> not serialized
```

Environment 优先级链:

```text
active scene EnvironmentComponent
  -> caller-supplied editor preview environment (IBL on, skybox off)
  -> explicit AllowNoEnvironment inert path
```

这是长期规则。未来 "拖 environment 进场景" 走第一个分支,自动抢占 editor preview IBL,无需改动
document 或渲染架构。

### 4.3 产品入口状态机

产品 Workbench 需要项目上下文。无项目 Workbench 是 build-gated 的开发/test/lab 路径,不是面向用户
的产品启动模式,Release/product build 不得暴露。

```text
duct_editor
  -> ProjectLauncher

duct_editor --project valid.ductproj
  -> Application project mode
  -> Workbench(ProjectSceneFile(defaultScene))

duct_editor --project invalid/missing/corrupt.ductproj
  -> ProjectLauncher(initial blocking diagnostic)

duct_editor --dev-empty-workspace        (Debug/Development or automated test only)
  -> Workbench(Unsaved empty scene, SaveAsRequired)

duct_editor --dev-empty-workspace        (Release/product build)
  -> ProjectLauncher(initial diagnostic: dev empty workspace unavailable)

unit/integration/lab harness             (test-only)
  -> Workbench/TestViewport(Unsaved empty scene, SaveAsRequired)
```

项目默认 scene:

- 文件存在:作为 `ProjectSceneFile` 加载,加载后 clean。
- 文件缺失:创建 0 实体 scene,source 为 `ProjectSceneFile(defaultScene target)`,
  `requiresInitialSave=true`,dirty 指示可见,`Save` 写入配置的 default scene 路径。
- 加载错误:不构造 fallback scene。按调用路径留在 Launcher 或显示阻塞 workspace 错误;不得掩盖
  损坏的项目内容。

Unsaved document:

- `Save` 返回 `SaveAsRequired`,仅当产品策略允许时才打开 SaveAs 流程。
- `SaveAs` 使用 native save-file dialog,写入 scene 文件,然后当文件位于活动项目 content root 下时
  把 source 转为 `ProjectSceneFile`,否则转为 `ExternalSceneFile`。
- 用户取消在平台层返回空 optional,在产品策略层返回非错误的 cancelled result。

### 4.4 平台与 UI 归属

- Native file/folder dialog 与 custom chrome 位于 `engine/platform` 抽象和 SDL3/Win32 实现。DGUI/widgets
  只绘制产品表面并返回 actions/rects。
- `CustomEditorChrome` 使用平台 hit-test/window 命令 API;不得从 `editor-app` 直接调用 SDL/Win32。
- 在 Windows 上,`CustomEditorChrome` 指在保留 native/DWM 窗口策略之上自绘顶部 chrome。不得静默丢掉
  DWM 阴影、Win11 圆角、native snap/tile、maximize-drag-restore、taskbar/Alt-Tab/system menu 身份或
  DPI/多显示器行为。
- Close 按钮与 OS close 事件必须共用同一条 close-request 路径和 dirty guard。
- Lab UI 可以是临时方案,但毕业的 widget/chrome 原语必须落在 `engine/ui/*` 下并带测试,产品代码
  才能依赖。

### 4.5 `ui_lab` workspace workflow 契约

`ui_lab` 必须提供一个 lab-only workflow 表面,让用户在不动 `editor-app` 的情况下设计 Project Launcher
与 Editor 界面:

```text
ui_lab executable
  -> UiLabWorkspace
       - workflow mode switcher
       - fixture/state presets
       - action recorder and diagnostics
       - shared theme/widget/chrome tokens under test
  -> ProjectLauncherExperiment
       - recent projects, empty state, error/corrupt-index state, create/open/browse action states
       - no dependency on ProjectLauncherRenderPath or editor-app
  -> EditorWorkspaceExperiment
       - custom titlebar/chrome composition region with native-behavior checklist
       - empty-scene viewport slot or preview texture slot
       - mock document/project/dirty/diagnostic state for UI iteration
       - no real document persistence contract
  -> GraduationReport
       - lists primitives/contracts ready to move to engine/ui or engine/platform
```

规则:

- `UiLabWorkspace` 是 interface/workflow 脚手架,不是最终产品 UI。
- 它可以使用 mock project/document 数据和 fixture 状态;任何触及真实项目文件的路径必须使用为产品
  规划的同款 platform dialog 和 Result/cancel 语义。
- 它不得 include `editor-app/**`、调用 `ProjectLauncherController` 或依赖 `EditorWorkbench`。
- 它应暴露稳定的 lab 扩展点供用户自写表面,例如注册 launcher surface、editor workspace surface、
  chrome button/drag rect provider、fixture preset 和 action sink。
- 毕业通过把可复用 widget/token/layout 原语移入 `engine/ui/*` 或把平台契约移入 `engine/platform/*`
  完成;`editor-app` 之后把真实 controller 绑到这些毕业后的 API。
- 任何 lab 实现、fixture 对象或 mock workflow 状态都不得成为持久产品契约。

## 5. Batch 顺序

依赖顺序:

```text
Batch 1 -> Batch 2 -> Batch 3 -> Batch 4
```

Batch 1 建立 owner 和 close veto。Batch 2 把空场景 + document 生命周期做成真实产品切片。Batch 3
加入必要的 platform window chrome。Batch 4 完成 viewport overlay、`UiLabWorkspace` workflow、产品
workflow 闭环和硬化。

每个 batch 在编码前都应有自己的可执行 spec。不要通过回探更早 batch 的内部实现来启动后续 batch;
若出现缺失 seam,更新更早的 spec 或拆分一个 foundation task。

### 5.1 当前 repo 落点

执行 batch 前先按下面的真实代码入口落地,不要从抽象要求反推新架构:

- Application close seam:
  `engine/application/render_path.h`、`engine/application/event_routing.h/.cpp`、
  `engine/application/game_loop.cpp`、`tests/unit/application/test_event_routing.cpp`。
  当前 `Quit` / `WindowClose` 在 `RouteEventDecision` 中无条件 `requestQuit=true`。
- Workbench 拆分:
  `editor-app/app/editor_host.h/.cpp` 当前是巨石 owner;
  `editor-app/app/editor_render_path.cpp` 持有 `std::unique_ptr<EditorHost>`;
  `editor-app/app/CMakeLists.txt` 明确列出 `editor_host.*`。
  测试入口是 `tests/unit/editor_app/test_editor_host.cpp` 和
  `tests/unit/editor_app/CMakeLists.txt` 中的 `duct_test_editor_host`。
- Startup / no-project gate:
  `editor-app/app/editor_bootstrap.h/.cpp` 已有
  `EditorBootstrapMode::ProjectLauncher / Workspace / DevEmptyWorkspace`;
  `editor-app/main.cpp` 解析 `--dev-empty-workspace`;
  `tests/unit/editor_app/test_editor_bootstrap.cpp` 已锁定现有模式选择。
- Empty scene:
  项目模板的 0 实体 scene 在
  `engine/tools/editor_project/project_template.cpp`;
  错误的 `Root + DirectionalLight` fallback 在
  `editor-app/app/editor_scene_binding.cpp::BuildMinimalScene`;
  现有验收在 `tests/integration/editor/test_editor_scene_binding.cpp` 和
  `tests/unit/editor_project/test_editor_project.cpp`。
- Platform window/dialog/chrome:
  `engine/platform/platform.h` 当前定义 `WindowDesc`;
  `engine/platform/window.h` 当前只有 size/native handle/text input/cursor/display scale;
  SDL3 实现在 `engine/platform/platform.cpp`;
  构建列表在 `engine/platform/CMakeLists.txt`;
  平台单测入口在 `tests/unit/platform/CMakeLists.txt`。
- Render preview/grid:
  `editor-app/app/editor_render_path.cpp` 以
  `RuntimeEnvironmentPolicy::AllowNoEnvironment` 创建 scene path,并只读取
  `GetViewportColorFrameGraphResource()`;
  forward seam 在 `engine/rendering/render_runtime/*`、
  `engine/rendering/pipelines/forward/forward_render_pipeline*`、
  `engine/rendering/pipelines/forward/traditional_geometry_backend.*`;
  当前 CPU grid 脚手架是 `editor-app/app/editor_grid_overlay.*`。
- D3D12 parity:
  `engine/rendering/pipelines/forward/forward_render_pipeline.cpp` 已接受 `rhi::Backend::D3D12`;
  `engine/rendering/d3d12/d3d12_resource_state.cpp` 已把 `ResourceState::DepthRead` 映射为
  `D3D12_RESOURCE_STATE_DEPTH_READ`;
  `engine/rendering/d3d12/d3d12_device.cpp::BeginRendering` 在 depth final state 为 `DepthRead` 时使用
  read-only DSV,并切到 `D3D12_RESOURCE_STATE_DEPTH_READ`;
  `engine/rendering/frame_graph/frame_graph.cpp::SetDepthReadAttachment` 已有只读 depth attachment
  契约且禁止 Clear/Store。
  因此 Batch 4 的 grid/overlay 不能以 "Vulkan-only" 交付;风险主要在新增 overlay shader 的 DXIL
  package、D3D12 shader contract 与 D3D12/WARP smoke 覆盖。
- `ui_lab` workflow:
  `labs/ui_lab/CMakeLists.txt` 当前只有 gallery/window 文件;
  `labs/ui_lab/ui_lab_app_state.*` 持有 lab 状态;
  `labs/ui_lab/ui_lab_render_path.cpp` 负责 draw existing control/gallery/diagnostics。
  它链接 engine/UI 目标,不得链接或 include `duct_editor_app`。

## 6. Batch 1 — Editor-App 工业化主干

### Goal

把 `editor-app` 从 host/render-path 混合体拆成工业化 application 边界:`EditorWorkbench` 拥有
workspace 产品 workflow;render path 仍是 adapter;Application close 事件可被 defer 给 dirty guard
和 custom chrome。

### Work

1. 删除 `EditorHost`,引入 `EditorWorkbench`。
   - 文件目标:`editor_workbench.h/.cpp` 及各专注 controller 文件。
   - 把现有职责移入 §4.1 列出的具名 sub-owner。
   - 应用层 only 的策略留在 `editor-app`;不要把产品 workflow 推进 `engine/ui/editor_framework`,除非
     它是可复用 framework 契约。

2. 拆 `editor-app` 生命周期 glue。
   - 保持 `EditorBootstrap` / launcher/workspace 切换与 Workbench 分离。
   - 扩展现有共享 `editor_product_ui_backend.*` helper,使 launcher/workspace 不重复
     font/icon/effect/runtime 设置。不要发明第三条 UI 生命周期路径。
   - `EditorRenderPath` 可拥有 render runtime 与 ImGui backend,但只能调用:
     `Workbench.Initialize`、`BeginFrame`、`Draw`、`EndFrame`、`HandleEvent`、`OnCloseRequested`、
     `Shutdown`。

3. 加入 application close/quit veto seam。
   - 扩展 `app::IRenderPath`,加入 close-request callback,例如
     `OnCloseRequested(EngineContext&) -> Result<CloseDecision>`。
   - `CloseDecision` 至少要能表达 `Proceed` 和 `Defer`。
   - `WindowClose` 和 `Quit` 必须在设置 `shouldQuit_` 之前先询问 render path。
   - 默认 runtime render path 返回 `Proceed`,保持现有 runtime 行为。
   - `Defer` 让 app 继续运行;Workbench 拥有 dirty guard,用户确认后再调用现有
     `IApplicationControl::RequestQuit()`。
   - `Defer` 必须配套 Workbench-owned `PendingClose` 状态机,不能只是返回一个枚举:
     `None`、`AwaitingUserDecision{source, requestedAtFrame, error}`。
   - `OnCloseRequested` 在 dirty document 存在时设置 `AwaitingUserDecision` 并返回 `Defer`;
     已经 pending 时再次收到 `WindowClose` / `Quit` 必须幂等返回 `Defer`,不叠第二个 modal。
   - Workbench 下一帧 `Draw` 必须渲染最小 dirty-close harness surface,只承载
     Save / Discard / Cancel action,不定义最终 UI 风格。
   - Save 成功后调用 `IApplicationControl::RequestQuit()`;Save 失败保持 pending 并显示可恢复错误;
     Discard 直接 `RequestQuit()`;Cancel 清回 `None`。
   - `Quit` 的 defer 范围只覆盖用户主动退出/SDL quit 事件。OS session ending、关机、注销等强制关闭
     不在本 batch 契约内;若平台后续暴露这些事件,必须单独定义不可阻塞或限时保存策略。

4. 修复 Escape 语义。
   - Workbench 即使在没有活动 cancelable 状态时也消耗 Escape。默认 runtime Escape quit 不得泄进
     editor。
   - 优先顺序:取消活动 tool transaction/gizmo drag/box select;否则按产品策略清除瞬态 selection
     状态;始终返回 `Consumed`。

5. 加入 Workbench 状态机测试。
   - 以 project scene world 启动。
   - Workbench 生命周期方法对缺失 service 显式拒绝。
   - `EditorRenderPath` 不再直接注册 menu/tool/panel。
   - `WindowClose` defer 路径不设置 app quit。
   - Escape consumed 路径不请求 quit。
   - Pending close 状态机覆盖:
     `DeferSetsPendingClose`、`SecondCloseWhilePendingIsIdempotent`、
     `CancelClearsPendingClose`、`DiscardRequestsQuit`、`SaveFailureKeepsPending`、
     `SaveSuccessRequestsQuit`。

### 执行顺序（按当前代码库）

1. 先做 close seam,不碰 editor UI。
   - 在 `engine/application/render_path.h` 增加
     `enum class CloseDecision { Proceed, Defer }` 和
     `IRenderPath::OnCloseRequested(EngineContext&) -> Result<CloseDecision>` 默认实现。
   - 在 `engine/application/event_routing.h/.cpp` 给 `EventRouteDecision` 增加
     `closeRequested` / `closeDeferred` / `closeRequestErrored` 之类的可测试字段。
   - `Quit` / `WindowClose` 调用 `OnCloseRequested` 后才设置 `requestQuit`:
     `Proceed` -> quit,`Defer` -> 不 quit,Err -> 记录错误并 fail-open 为 `Proceed`,
     避免错误实现让窗口无法关闭。
   - `WindowFramebufferResize` 仍是 system event,但不调用 close callback。
   - `engine/application/game_loop.cpp` 只消费新的 `EventRouteDecision`;不要把 dirty guard
     写进 game loop。
   - 替换 `tests/unit/application/test_event_routing.cpp` 中
     `WindowCloseAlwaysHandled` / `QuitEventAlwaysHandledRegardlessOfConsumed` 的旧断言,
     增加 `WindowCloseProceedRequestsQuit`、`WindowCloseDeferDoesNotQuit`、
     `QuitDefaultProceedRequestsQuit`、`CloseRequestErrorFallsBackToQuit`。

2. 再把 `EditorHost` 原样搬成 `EditorWorkbench`,先保持行为等价。
   - 新增 `editor-app/app/editor_workbench.h/.cpp`。
   - 第一步只把 `EditorHostDesc`、public lifecycle/event 方法、`Impl` 拥有物迁移过去,
     方法名改成 `EditorWorkbench`,不要同时做 UI/文档/渲染行为重写。
   - `editor-app/app/editor_render_path.cpp` 改为 include/持有 `EditorWorkbench`;
     `EditorHostFrameScope` 同步改名为 Workbench frame scope。
   - `editor-app/app/CMakeLists.txt` 移除 `editor_host.h/.cpp`,加入
     `editor_workbench.h/.cpp`。
   - `tests/unit/editor_app/test_editor_host.cpp` 改名为
     `test_editor_workbench.cpp`;
     `tests/unit/editor_app/CMakeLists.txt` 中
     `duct_test_editor_host` 改为 `duct_test_editor_workbench`。

3. 在行为等价测试过后再拆 controller。
   - `EditorDocumentController`:从 Workbench `Impl` 中先迁出 scene binding、
     scene serializer、document registry、save/undo/redo command context。
   - `EditorViewportController`:迁出 viewport camera、scene preview submit、grid state 引用。
   - `EditorToolController`:迁出 `EditorToolManager`、Escape cancel、document-scope transaction。
   - `EditorCommandRouter`:只保留当前测试需要的 command/action dispatch,不定义最终 menu/toolbar。
   - `EditorDiagnostics` / `EditorSettingsController` 只迁出现有可观察错误和 settings/layout path,
     不新增 console/status UI。
   - 每拆一个 controller,对应增加一个 focused unit test;如果 controller 只有透传,撤回该拆分。

4. 最后接 `EditorRenderPath::OnCloseRequested`。
   - `EditorRenderPath` 实现 close callback,只转发到 `EditorWorkbench::OnCloseRequested`。
   - Workbench 在 Batch 1 就必须拥有 `PendingClose` 状态机和最小 harness surface:
     no-dirty -> `Proceed`;dirty -> set pending + `Defer`;pending -> idempotent `Defer`。
   - 最小 harness surface 只提供 Save/Discard/Cancel action 与错误展示;不接最终 editor chrome/menu
     视觉设计。
   - `EditorRenderPath::HandleEvent` 中继续让 system events pass-through;close 决策只走
     `OnCloseRequested`。
   - `EditorWorkbench` 不缓存跨帧 `EngineContext*`;需要 quit 时通过当帧 borrowed
     `IApplicationControl` service 调用 `RequestQuit()`。

5. 同 batch 锁住 dev-only Workbench 入口。
   - 在 `editor-app/main.cpp` 或 `editor-app/app/editor_bootstrap.cpp` 对
     `--dev-empty-workspace` 做 build gate;Release/product build 返回 Launcher diagnostic,
     不能进入 Workbench。
   - 更新 `tests/unit/editor_app/test_editor_bootstrap.cpp`:Debug/Development 允许
     `DevEmptyWorkspace`;Release 预期 `ProjectLauncher` + diagnostic。

### Acceptance

- `EditorHost` 符号不再存在。
- `duct_editor --project` 仍可打开 workspace,现有 Viewport/Hierarchy/Inspector/Save/Undo/Redo
  行为保持。
- 未把产品 workflow 代码移入 render path。
- Application close veto 在 `unit/application` 有单测。
- Workbench 单测覆盖生命周期/事件义务与 pending close 状态机。
- 现有 launcher 路径仍通过 `RequestQuit()` 在选中项目后切换。

### Stop conditions

- 若 Workbench 需要跨 callback 持久化 `EngineContext*` 或裸 application service 指针,停下来重设计
  borrowed-service 边界。
- 若 close veto 需要超出现有 event 抽象的平台特定行为,停下来先拆 platform event 契约。
- 若 controller 变成透传 wrapper,删掉它或给它真实不变量;不要加装饰性层。

## 7. Batch 2 — 空场景、Document 生命周期、Native Dialog

### Goal

把真空场景和单活动 scene document 做成真实产品路径,含 Save/SaveAs/Open/New/Close 状态机、
native file/folder dialog、launcher browse 流程和非持久化的 preview 打光。

### Work

1. 用真空场景替代 minimal scene fallback。
   - 移除创建 `Root` + `DirectionalLight` 的 `BuildMinimalScene` 行为。
   - 项目模板已写出空场景;保留该行为并加测试锁定 0 实体序列化。
   - 缺失项目 default scene 时创建空 document,目标为 `Project.defaultScene`,标记
     initial-save-required,允许 File -> Save 写入该路径。
   - Debug/Development `--dev-empty-workspace` 与 unit/integration/lab harness 仍是明确的 no-project
     `Unsaved` 路径且 SaveAsRequired;Release/product build 拒绝 `--dev-empty-workspace`,回到 Launcher
     diagnostics。

2. 定义 `SceneDocumentSource`。
   - 状态:
     `Unsaved{suggestedName, optionalProjectContext}`、
     `ProjectSceneFile{absolutePath, projectRelativePath}`、
     `ExternalSceneFile{absolutePath}`、
     `Invalid/Closed` 仅在需要让无效状态不可表示时才加。
   - 不要把 source identity 编码成 runtime handle 或 path hash。
   - `ProjectSceneFile` 用于活动项目 content root 下的文件。`ExternalSceneFile` 用于项目外显式
     用户选择的磁盘文件;它仍是 scene document 路径,不是 asset database identity。
   - Source 状态属于 `EditorDocumentController` / document 层,不属于 panel。

3. 实现 document action。
   - `New Scene`:dirty guard 后创建 0 实体 `Unsaved` document。
   - `Open Scene`:使用 native open-file dialog;这是单 document 替换,不是多 tab。
     项目 content 下的路径变为 `ProjectSceneFile`;其他被选 `.ductscene` 文件变为
     `ExternalSceneFile`。
   - `Save`:写入 `ProjectSceneFile` 或 `ExternalSceneFile`;对 `Unsaved` 返回 `SaveAsRequired`。
   - `SaveAs`:native save-file dialog;cancel 不是错误;成功写入按项目根包含性把 source 转为
     `ProjectSceneFile` 或 `ExternalSceneFile`。
   - `Close`:使用 dirty guard;若最后一个 document 关闭,要么回到 Launcher,要么仅在 batch spec
     明确写入产品决策时才创建一个新 unsaved 空 document。

4. 加入平台 native dialog。
   - `engine/platform` 提供 open-file、save-file、folder selection API。
   - 返回类型:`Result<std::optional<std::filesystem::path>>`;cancel = `Ok(nullopt)`。
   - Dialog 必须接受 owner window/parent handle,以便在 custom chrome 下 modal 行为仍有效。
   - SDL3/Win32 实现拥有 OS 调用;editor 代码不直接调 Win32/SDL。
   - 单测覆盖 API 契约;手动 gate 覆盖真实 OS dialog 交互。

5. 在 Project Launcher 中使用 dialog。
   - Open 时 Browse `.ductproj`。
   - Create 时 Browse 父文件夹。
   - 保留 ProjectIndex 规则:即使 index 更新失败,成功的项目加载/create 仍可继续;损坏的 index
     不被覆盖,除非有明确的未来 repair/reset UI。

6. 正确渲染空场景。
   - 加入空场景 preview 所需的 render/runtime seam:
     `drawSkybox` option、preview environment bind group override、scene clear color。
   - Preview environment 使用真实内置 `.ductenv` 资产,由现有 CPU IBL baker 生成或有溯源的 checked-in
     等价物。不允许假装照明的 flat ambient。
   - Preview environment 不是 ECS 实体,从不持久化。
   - Scene 活动 `EnvironmentComponent` 仍是第一优先级,并开启真实 skybox 路径。
   - Preview environment owner 是 `EditorViewportController`,不是 scene/document/panel。
     Controller 在 Workbench 初始化时加载 builtin `.ductenv`,并通过 render runtime/residency seam
     获得 editor-scoped environment bind group。
   - `RenderResidencyManager` 仍拥有 GPU resource lifetime。Preview env 走现有
     `GetOrUploadEnvironment(...)` / BRDF LUT 路径或 batch spec 中等价的 editor-scoped wrapper;
     禁止为 preview IBL 创建隐藏 `EnvironmentComponent`。
   - Device lost 后 preview environment residency 必须随 render residency invalidation 重建;
     重建失败是可观察 viewport diagnostic,不是 silent no-light fallback。

### 执行顺序（按当前代码库）

1. 先移除 minimal scene fallback。
   - 删除 `editor-app/app/editor_scene_binding.h/.cpp` 中对
     `BuildMinimalScene` 的公开声明和实现。
   - `OpenProjectDefaultScene` 遇到 default scene 文件缺失时,只要求 `SceneWorld` 为空,
     设置 `binding.scenePath` 为项目 default scene 路径、`loadedFromDisk=false`、
     `requiresInitialSave=true`,不添加 entity。
   - 保留 corrupt/existing load failure 的错误返回;不要 fallback 到空 scene 掩盖坏文件。
   - 更新 `tests/integration/editor/test_editor_scene_binding.cpp`:
     `MissingDefaultSceneBuildsMinimalSceneAndCanBeSaved` 改为
     `MissingDefaultSceneCreatesEmptyInitialSaveDocument`,断言 entity count 为 0,
     且没有 `DirectionalLight` / `Root`。

2. 锁定项目模板 0 实体。
   - 在 `tests/unit/editor_project/test_editor_project.cpp` 对
     `engine/tools/editor_project/project_template.cpp` 写出的
     `Content/Scenes/Main.ductscene` 做 serializer round-trip,断言 0 entities。
   - 这个测试失败时修模板,不要在 editor startup 再补隐藏 entity。

3. 建 document source model,先在 `editor-app` 内落地。
   - 新增 `editor-app/app/editor_scene_document_source.h/.cpp` 或放入新的
     `editor_document_controller.*`,由 Batch 1 的 `EditorDocumentController` 拥有。
   - 定义 `SceneDocumentSource` 与 `SaveSceneDocumentResult`
     (`Saved` / `SaveAsRequired` / `Cancelled` 等),所有写盘失败返回 `Result` 错误。
   - 复用 `editor-app/app/editor_scene_file_io.*` 执行 scene 文件读写;
     不把 project-relative 判断散落到 UI 代码。
   - 新增/扩展 `tests/unit/editor_app/test_editor_scene_file_io.cpp` 或新增
     `test_editor_document_controller.cpp`,覆盖 source 转换、SaveAs cancel、项目内外路径判断。

4. 再加 native dialog 平台 API。
   - 新增 `engine/platform/native_dialog.h/.cpp`,并在
     `engine/platform/CMakeLists.txt` 的 source/header 列表接线。
   - API 形状固定为
     `Result<std::optional<std::filesystem::path>> OpenFileDialog(...)`、
     `SaveFileDialog(...)`、`SelectFolderDialog(...)`;
     cancel = `Ok(std::nullopt)`。
   - Dialog desc 必须包含 owner `platform::Window*` 或等价 parent handle、title、filters、
     initial directory、default filename。
   - Windows/SDL3 实现在 `engine/platform` 内部取得 native HWND/SDL window;`editor-app`
     只调用 platform API。
   - `tests/unit/platform/CMakeLists.txt` 增加 dialog contract 测试,单测只测 desc/结果语义和
     unsupported/cancel adapter;真实 OS dialog 走手动 gate。

5. 把 dialog 接到产品入口。
   - `editor-app/app/project_launcher_render_path.cpp` 的 Open/Create Browse action 调用
     platform dialog,不要让用户只填文本路径。
   - Document `Open Scene` / `SaveAs` 通过 `EditorDocumentController` 调 dialog;
     UI 只发 command,不直接决定 source type。
   - Project index 损坏/写入失败继续按现有 `ProjectLauncher` 规则报 diagnostic,不要 silent overwrite。

6. 最后修 preview environment seam。
   - 在 `engine/rendering/render_runtime/render_runtime_pipeline_registry.h` 和
     forward pipeline control 接口加明确三态:
     `environmentBindGroupOverride`、`drawSkybox`、`clearColor`。
   - 在 `engine/rendering/pipelines/forward/traditional_geometry_backend.cpp`
     的 `ResolveEnvironmentForFrame` / skybox draw 位置拆开
     "有 IBL 环境" 与 "画 skybox"。
   - 环境解析顺序写死:
     scene active `EnvironmentComponent` -> scene env bind group + `drawSkybox=true`;
     无 scene env 且 editor preview override 有效 -> preview env bind group + `drawSkybox=false`;
     二者都没有 -> `GetInertEnvironment(AllowNoEnvironment)` + `drawSkybox=false`。
   - `EditorViewportController` 加载 builtin `.ductenv` resource handle;`EditorRenderPath` / render runtime
     用 `RenderResidencyManager::GetOrUploadEnvironment(...)` 取得常驻 bind group,并在 device-lost
     invalidation 后重新上传。
   - `editor-app/app/editor_render_path.cpp` 设置灰色 clear、preview IBL override、
     `drawSkybox=false`;普通 runtime 默认保持现有 skybox 行为。
   - 本 batch 不做 GPU IBL baker。当前产品只需要稳定可复现的 preview `.ductenv`;
     复用现有 CPU baker 或 checked-in builtin environment 即可。GPU baker 会引入异步 GPU job、
     readback、缓存/资产生成和失败恢复,应作为后续 asset/import/tooling 工作,不要塞进空场景切片。

### Acceptance

- 项目模板 default scene 以 0 实体 round-trip。
- 缺失项目 default scene 打开 0 实体 workspace document,Save 写入配置的项目 default scene 路径。
- Debug/Development `--dev-empty-workspace` 与 test/lab harness 的空场景是 0 实体、Unsaved、且
  SaveAsRequired;无参 `duct_editor` 仍打开 Project Launcher,Release/product build 不暴露
  no-project Workbench。
- `Unsaved + Save` 不静默写入默认路径。
- `Unsaved + SaveAs` 写入选定文件并更新 source 状态。
- Native dialog cancel 可观察且非错误。
- Project Launcher 对 Open 与 Create 有 native Browse 流程。
- 空场景以平灰背景、无 skybox、preview IBL 打光渲染。
- `SceneSerializer` 输出只包含用户 scene 实体;preview environment/grid/camera 从不出现。

### Stop conditions

- 若实现 SaveAs 需要发明 asset database identity,停下来。本 batch 写 scene 文件,不写 asset 记录。
- 若 preview 打光无法在没有隐藏 `EnvironmentComponent` 的情况下提供,停下来先修 render seam。
- 若 preview IBL 没有明确 residency owner 或 device-lost 重建路径,停下来补 owner,不要用每帧临时上传
  或隐藏 ECS entity 顶替。
- 若平台 dialog 无法 parent 到 application window,不要交付 dialog 路径;custom chrome 会使无父
  dialog 无法接受。

## 8. Batch 3 — 必要的平台 Custom Chrome

### Goal

交付 `NativeDecorated` 与保留 Windows native 的 `CustomEditorChrome` 作为真实 platform/application
窗口模式,含明确的 platform API、Workbench dirty guard 集成和窗口状态持久化。本 batch 不设计最终
editor caption/menu/toolbar。

### Work

1. 加入 platform chrome API。
   - `WindowChromeMode {NativeDecorated, CustomEditorChrome}`。
   - `WindowHitTestRegion` / `IWindowHitTestProvider` 使用逻辑坐标。
   - `SetChromeMode`、`SetHitTestProvider`、`Minimize`、`MaximizeOrRestore`、`RequestClose`、
     `IsMaximized`、在支持时提供窗口 position/size/maximized 查询。
   - 为 native frame 保留能力增加查询/汇报,至少覆盖:
     DWM 阴影、圆角、snap/tile、maximize-drag-restore、system menu/taskbar 身份、DPI/多显示器正确性,
     以及平台暴露的 Win11 Snap Layouts hover 行为。
   - 所有可失败操作返回 `Result<>`。
   - 不支持的能力返回明确的 `Err(Unsupported)` 或项目等价错误;不允许静默的 partial custom chrome。

2. SDL3/Win32 实现。
   - 固定方案:Windows 不走 SDL borderless,不清掉 `WS_CAPTION` / `WS_THICKFRAME`,
     不改成 `WS_POPUP`,不用 layered window、window region 或自绘 shadow 假装原生行为。
     窗口仍是标准 top-level overlapped window;只把可见 titlebar 区域交给 Duct 绘制。
   - SDL window 正常创建后,platform 通过 `SDL_GetWindowProperties` 取得
     `SDL_PROP_WINDOW_WIN32_HWND_POINTER`,在 `engine/platform` 内 subclass HWND WndProc。
     `editor-app` 不 include Win32/SDL。
   - 保留/校验 style bits:
     `WS_CAPTION | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX`。
     若 SDL 或平台状态缺失这些 style,`SetChromeMode(CustomEditorChrome)` 返回明确错误。
   - DWM 设置:
     `DwmSetWindowAttribute(DWMWA_WINDOW_CORNER_PREFERENCE, DWMWCP_ROUND)` 尝试启用 Win11 圆角;
     `DwmGetWindowAttribute(DWMWA_VISIBLE_FRAME_BORDER_THICKNESS)` 读取 DPI-aware 外框厚度;
     `DwmExtendFrameIntoClientArea` 按当前 DPI/chrome metrics 扩展 frame。metrics 明确为:
     top = 自绘 titlebar 高度 + visible frame border thickness;
     left/right/bottom = visible frame border thickness;全部换算为 Win32 physical pixels;
     `SetWindowPos(..., SWP_FRAMECHANGED)` 强制刷新 non-client 计算。
   - WndProc 必须处理:
     `WM_NCCALCSIZE`、`WM_NCHITTEST`、`WM_NCLBUTTONUP`、`WM_GETMINMAXINFO`、
     `WM_NCRBUTTONUP`、`WM_DPICHANGED`、`WM_SYSCOMMAND`、`WM_CLOSE`。
     其他消息走原始 SDL WndProc / `DefWindowProcW`,不得吞掉 SDL event pump。
   - `WM_NCCALCSIZE`:custom 模式下移除可见系统 caption,让 client 覆盖整窗;
     最大化时用 `MonitorFromWindow` / `GetMonitorInfoW` 与 DPI frame metrics 修正 client rect,
     避免内容压到 taskbar 或落到屏幕外。
   - `WM_NCHITTEST`:先调用 `DwmDefWindowProc`;未处理时把上一帧 UI 上报的逻辑 rect 转成 Win32 client
     坐标并返回:
     edge/corner -> `HTLEFT/HTRIGHT/HTTOP/HTBOTTOM/HTTOPLEFT/...`;
     drag region -> `HTCAPTION`;
     minimize -> `HTMINBUTTON`;
     maximize/restore -> `HTMAXBUTTON`;
     close -> `HTCLOSE`;
     其余 -> `HTCLIENT`。
     Snap Layouts hover 依赖 maximize 区域返回 `HTMAXBUTTON`,不是可选调查项。
   - `WM_NCHITTEST` 首帧/无 provider 兜底:
     使用 DPI metrics 和 configured titlebar height 构造保守 hit-test。顶部 caption strip 返回
     `HTCAPTION`,可 resize 边框返回对应 edge/corner,其余返回 `HTCLIENT`。
     不允许因为 UI 尚未提交 rect 就让窗口完全不可拖拽。
   - OS 模态拖拽/resize 循环期间 app frame loop 可能暂停。Hit-test provider 必须是上一帧不可变快照,
     WndProc 只读快照;不能在 WndProc 中调用 DGUI/ImGui 或 Workbench。
   - 不手写拖窗/resize。拖拽、edge resize、双击标题区最大化、最大化后拖拽还原交给 OS
     non-client hit-test 结果处理,这样才保留 Windows 原生 snap/tile 与 maximize-drag-restore。
   - Close 路径:
     自绘 close button 的 non-client click 或 DGUI action 都只能调用 `Window::RequestClose`;
     `RequestClose` 向 HWND 投递 `WM_CLOSE`,继续进入 SDL close event -> `platform::EventType::WindowClose`
     -> Batch 1 close veto,不得直接设置 app quit。
   - System menu:
     `Alt+Space`、caption right-click、taskbar/Alt-Tab 身份保持 OS 路径;
     若自绘 caption 覆盖右键区域,WndProc 在 `HTCAPTION` 右键上调用 `GetSystemMenu` / `TrackPopupMenu`
     或让 `DefWindowProcW` 处理,不能丢失 system menu。
   - DPI:
     resize border、caption button rect、min track size 均按 `GetDpiForWindow` 与
     `GetSystemMetricsForDpi` 计算;`WM_DPICHANGED` 更新 metrics 并应用 suggested rect。
   - UI backend init 之后的 DPI 变更成为产品状态:restart-required 横幅 + 允许 Save,而非未处理的帧
     失败。这是本阶段的有意限制:不做运行时 font atlas/theme 全量热重建,但必须保持窗口、hit-test、
     Save/close guard 可用。
   - SDL 集成 probe 是必做项:
     custom mode 启用后验证 `SDL_GetWindowSizeInPixels` / framebuffer size / mouse event client
     coordinates / swapchain extent 与 Win32 client rect 一致。若不一致,custom mode 保持 disabled,
     先修 platform SDL/Win32 桥,不能靠 editor UI 偏移补偿。

3. 实现 `EditorChromeController`。
   - 拥有 chrome 模式、窗口命令动作、dirty-close 集成与上一帧绘制的 hit rect 模型。
   - 当前 app UI 或 `ui_lab` 提供 draggable region、resize border 和 min/max/close button rect;
     controller 把逻辑 rect 上报给平台。
   - 它不得定义最终 editor menu/toolbar/panel 布局。
   - Hit-test 源真相是 DGUI 上一帧绘制的 rect;spec 必须记录在快速 resize 时可接受的 1 帧延迟。

4. 持久化窗口状态。
   - 使用现有 editor settings/layout 归属来持久化 size、position、maximized 与 chrome 模式。
   - 不创建无关的 settings 机制。
   - 检测到无效的持久化 position 时显式 clamp/recover。

5. Lab 认证。
   - `ui_lab` 验证 custom titlebar drag region、edge/corner resize、min/max/close 状态、hit rect
     可视化、DWM/native 行为清单展示、高 DPI 指标与 diagnostics。
   - `ui_lab` 可探索 launcher/editor UI 变体,但那些变体不是 Batch 3 交付物。
   - Lab 代码仍是叶子。任何可复用 widget 原语必须在 `editor-app` 消费之前毕业到
     `engine/ui/editor_widgets` 或 `engine/ui/dgui` 并带测试。

6. Windows native 行为保留必须在 batch spec 中明确。
   - 必需:在支持的 Windows 版本上 DWM 阴影与 Win11 圆角。
   - 必需:native snap/tile 与 maximize-drag-restore 行为必须保留,或在继续前被已验证的平台限制
     明确阻塞。
   - 必需:taskbar、Alt-Tab、system menu、minimize/maximize 动画、DPI 与多显示器行为必须保持 native
     感受,并在手动 gate 中记录。
   - Win11 Snap Layouts 的解决方案是 `WM_NCHITTEST` 在自绘 maximize/restore rect 返回
     `HTMAXBUTTON`,并保持窗口有 maximize box style 与合理 minimum tracking size。若这条路径在目标
     Windows 版本上仍无法弹出 Snap Layouts,该模式不能标为 supported。

### Windows custom chrome 方案依据

- Microsoft DWM custom frame 官方路径:扩展 client frame、处理 `WM_NCCALCSIZE` 移除标准 frame、
  处理 `WM_NCHITTEST` 恢复 resize/move/caption hit-test。
- Microsoft Windows 11 Snap Layouts 官方路径:自定义 titlebar 的 Win32 app 需要在 maximize/restore
  button hit-test 上返回 `HTMAXBUTTON`。
- SDL3 Windows native handle 路径:`SDL_GetWindowProperties(window)` 提供
  `SDL_PROP_WINDOW_WIN32_HWND_POINTER`。
- 不使用 `SDL_SetWindowHitTest` 作为 Windows custom chrome 主方案:
  SDL hit-test 能覆盖 drag/resize 的跨平台基础,但不能表达 Snap Layouts 需要的 `HTMAXBUTTON`、
  也不负责 DWM frame extension、corner preference、system menu 与 non-client message 细节。

这些依据决定 Batch 3 的实现不是"普通 borderless + 手写拖拽",而是"标准 overlapped window +
Win32/DWM custom non-client contract"。

### 执行顺序（按当前代码库）

1. 先扩平台类型,不先画 UI。
   - 新增 `engine/platform/window_chrome.h`,并接入 `engine/platform/CMakeLists.txt`;
     这里放 `WindowChromeMode`、`WindowHitTestRegion`、`WindowChromeCapabilities`、
     `WindowPlacement`、hit-test provider/callback 结构,供 `platform.h` 与 `window.h` 共同包含。
   - 在 `engine/platform/platform.h` 的 `WindowDesc` 增加
     `WindowChromeMode chromeMode = WindowChromeMode::NativeDecorated`。
   - 在 `engine/platform/window.h` 给 `Window` 增加 `SetChromeMode`、`SetHitTestProvider`、
     `ClearHitTestProvider`、`Minimize`、`MaximizeOrRestore`、`RequestClose`、
     `IsMaximized`、`GetPlacement`、`SetPlacement`、`GetChromeCapabilities`。
   - 所有接口返回 `Result` 或明确的 value result;不支持时返回 `Unsupported`,不 silently no-op。
   - 更新 `tests/unit/platform/test_platform_types.cpp`,确保默认仍是 native decorated。

2. 再实现 SDL3/Win32 后端。
   - 在 `engine/platform/platform.cpp` 当前 SDL3 implementation 内扩展 `Window::Impl`;
     若文件继续膨胀,本 batch spec 可先把 Windows chrome 代码拆到
     `engine/platform/sdl3/sdl3_window_chrome.*`,并更新 `engine/platform/CMakeLists.txt`。
   - `Window::Impl` 增加 Win32-only chrome state:
     `HWND hwnd`,original WndProc,chrome mode,current hit-test provider pointer/callback,
     DPI metrics,last reported capabilities。
   - `SetChromeMode(CustomEditorChrome)`:
     取得 HWND -> 校验 overlapped/style bits -> subclass WndProc -> 设置 DWM attributes ->
     `DwmExtendFrameIntoClientArea` -> `SetWindowPos(..., SWP_FRAMECHANGED)`。
   - `SetChromeMode(NativeDecorated)`:
     清 provider -> 恢复原 WndProc -> 恢复 native frame/chrome -> `SWP_FRAMECHANGED`。
   - `SetHitTestProvider` 保存上一帧 UI 逻辑 rect provider;Win32 WndProc 在 `WM_NCHITTEST` 时查询,
     并负责 logical/client/screen 坐标转换。
     provider 未设置时使用 DPI metrics fallback,保证首帧和 OS 模态循环期间仍可拖拽/resize。
   - `Minimize` / `MaximizeOrRestore` 调 `ShowWindow(hwnd, SW_MINIMIZE/SW_MAXIMIZE/SW_RESTORE)`。
   - `RequestClose` 调 `PostMessageW(hwnd, WM_CLOSE, 0, 0)`,然后由 SDL close event 转回
     `platform::EventType::WindowClose`;如果实际验证发现 SDL 不回发 close event,platform 必须自己
     enqueue 同等 `WindowClose` event,仍不得直接 quit。
   - Platform capability query 必须报告:
     hwnd acquired、style preserved、DWM nc rendering enabled、corner preference applied/unsupported、
     visible frame border thickness、Snap Layouts hit-test path enabled、system menu path enabled。

3. 接 application/window owner。
   - `engine/application/application.cpp` 创建窗口时从 editor/runtime app desc 传入 chrome mode;
     初版 runtime 保持 `NativeDecorated`。
   - 如果需要 app-level desc,只在 `duct_application` contract 上加字段,不要让 editor 直接拿 SDL window。
   - Dialog owner 继续使用同一 `Window` native handle,确保 Batch 2 dialog 在 custom chrome 下仍 parent 正确。

4. 实现 `EditorChromeController`。
   - 新增 `editor-app/app/editor_chrome_controller.h/.cpp`,接入
     `editor-app/app/CMakeLists.txt`。
   - Controller 输入是上一帧 UI 上报的 drag/min/max/close/hit rect 和 dirty state;
     输出是 platform window command。
   - close action 调用 `Window::RequestClose`,再由 Batch 1 close veto 进入 Workbench dirty guard。
   - Controller 不创建菜单、toolbar、caption 内容或 panel layout。

5. 增加 lab/manual gate。
   - 在 `labs/ui_lab/windows/viewport_chrome_matrix_window.*` 或 Batch 4 的
     `UiLabWorkspace` chrome workflow 中显示 hit rect overlay、capability checklist、DPI 指标。
   - 手动 gate 逐项记录:阴影、圆角、snap/tile、maximize-drag-restore、Alt-Tab/taskbar/system menu、
     minimize/maximize animation、Win11 Snap Layouts hover、DPI/多显示器。
   - 如果 Snap Layouts hover 或 DWM/native 行为无法保留,Batch 3 不通过;
     `CustomEditorChrome` 必须保持 disabled/unsupported diagnostic,不能作为已交付模式。

### Acceptance

- Native decorated 模式仍可用。
- Custom chrome 模式支持自绘顶部 chrome、拖拽、edge/corner resize、minimize、maximize/restore、
  close。
- 在支持的 Windows 版本上,custom chrome 保留 DWM 阴影、圆角、native snap/tile、maximize-drag-restore、
  taskbar/Alt-Tab 身份、system menu 行为与 DPI/多显示器行为。
- Close 按钮与 OS close 都通过 Batch 1 close veto 进入 Workbench dirty guard。
- Chrome 模式与窗口状态跨重启保留。
- Dialog parent 归属在 custom chrome 模式下仍有效。
- Platform chrome 测试覆盖 hit-test 模型与 window 命令 Result 契约。
- 手动 Windows gate 记录 DWM 阴影、圆角、snap/tile、maximize-drag-restore、Win11 Snap Layouts hover
  结果、resize、DPI、多显示器、SDL framebuffer/mouse 坐标一致性。

### Stop conditions

- 若 custom chrome 需要 editor 代码直接调 Win32/SDL,停下来扩展 platform API。
- 若 close 按钮能绕过 dirty guard,停下来;不要交付 custom close。
- 若保留 Windows native 窗口行为需要与 SDL borderless 不同的平台策略,在 `engine/platform` 内切换
  策略;不要在 `editor-app` 中降低要求。
- 若在支持的 Windows 版本上 DWM 阴影/圆角或 snap/tile 行为丢失,停下来;不接受退化的 borderless 窗口作为默认。
- 若 SDL window size/framebuffer size/mouse coordinate 与 Win32 client rect 在 custom mode 下不一致,
  停下来修 platform 桥;不要在 editor UI 层硬编码偏移。
- 若 DPI 或 hit-test 行为无法确定地描述,在契约修复前让该模式处于明确 disabled/unsupported 诊断之下。

## 9. Batch 4 — Viewport、UiLab Workflow、硬化

### Goal

完成 editor foundation 切片:analytic grid、空场景 viewport 可用性、launcher/workbench workflow 闭环、
以及让用户可设计 Project Launcher 与 Editor 界面的真实 `ui_lab` workflow workspace。本 batch 不交付最终
editor UI。

### Work

1. 加入 analytic infinite grid。
   - `EditorViewportController` 拥有 grid 状态/策略:visible、spacing、major/minor line、fade distance、
     axis 颜色、plane、snapping seam。
   - 使用 analytic shader 作为 editor-only overlay pass 渲染,不是 CPU LineList。
   - 架构方向固定为 overlay 注入 seam:forward pipeline 只暴露 scene color/depth resource 与 overlay
     挂点;editor grid/gizmo/selection/debug draw 不进入 forward 产品管线本体。
   - Shader 方式:fragment 在 grid plane 上重建世界坐标,用 `fwidth` 得到稳定像素线宽与距离 fade,
     X/Z 轴端到 shader 中,可选垂直轴线。
   - 消费 render seam:scene color/depth resource getter 与 `preserveSceneDepth`。
   - Grid pass 顺序:scene opaque/transparent 完成之后、tonemap 之前,绑定 scene color + scene depth,
     color `LoadOp::Load`,depth `LoadOp::Load`,depth-test on,depth-write off。
     Grid shader 输出 pre-tonemap linear color;不要在 LDR viewport texture 上后画假深度网格。
   - Runtime 游戏默认保持不变:除非 editor 显式要求,否则不保留 depth。
   - D3D12 不是后续 parity 项。RHI/FrameGraph 现有 depth-read attachment 能力已经覆盖本 pass
     需要的 read-only depth test;本 batch 新增 shader/overlay 资源时必须同步交付 D3D12 DXIL 包、
     shader contract 和可运行 smoke。
   - GPU 路径产品化后删除 `editor-app/app/editor_grid_overlay.*` CPU 脚手架。

2. 构建 `UiLabWorkspace` workflow。
   - 文件目标应在 `labs/ui_lab/` 下,例如 `workspace/` 或 `workflows/`,CMake 接线在
     `labs/ui_lab/CMakeLists.txt`。
   - 为 `ProjectLauncherExperiment`、`EditorWorkspaceExperiment` 与 chrome/window 行为实验提供
     workflow 模式。
   - 提供 fixture preset:空 recent list、填充 recent list、缺失/损坏项目 diagnostic、create project
     表单状态、open project browse 状态、干净 scene、dirty scene、SaveAsRequired、阻塞 diagnostic、
     DPI/chrome restart 警告。
   - 为 Open/Create/Browse/Save/SaveAs/Discard/Cancel/min/max/close 提供 action sink/recorder,无需
     真实产品 controller。
   - 为用户自写表面提供扩展点:launcher surface、editor workspace surface、chrome control、
     viewport slot、diagnostics slot、fixture preset 注册。
   - `ui_lab` 可使用 mock project/document 状态与 preview texture;它不得 include `editor-app/**`
     或调用产品 controller。
   - 若某个可复用 widget 原语为 lab 与产品同时所需,先毕业到 `engine/ui/*`,再让 `editor-app` 消费。

3. 保持 Workbench UI 最小且与 UI 设计无关。
   - 只提供承载空场景 viewport、document action、dirty-close 决策、diagnostics 与 custom chrome 命令
     所需的 mount/state seam。
   - 不要在本 batch 中加最终 menu、toolbar、Hierarchy、Inspector、Content Browser、Console、status bar
     或占位 panel。
   - 用于测试/手动 gate 的任何临时呈现必须明确作为 harness glue,不得成为产品 UI 契约。

4. 闭合产品 workflow 环。
   - Launcher -> Workbench -> dirty edit -> OS close/custom close -> Save/Discard/Cancel。
   - Launcher Browse/Open/Create 在 native 与 custom chrome 模式下都工作。
   - Debug/Development `--dev-empty-workspace` 与 test/lab harness 仍与无参 launcher 启动明确分开;
     Release/product build 拒绝 no-project Workbench 入口。
   - 空场景 viewport 视觉可用:void 灰、preview IBL、grid、editor camera。

5. Lab 毕业。
   - `ui_lab`:launcher/editor UI 实验的 lab workflow 存在;它是升级前制作那些界面的地方。
   - Batch 4 只能毕业 foundation 切片所需的可复用原语或平台契约。
   - 未经单独经用户批准的 UI spec,不得毕业最终 editor 界面。
   - `rendering_lab` 或渲染测试:验证 grid shader 行为与非空空场景 preview。
   - 毕业代码移入 engine/platform/render/ui owner 并带测试;产品只消费毕业原语或稳定 engine API。

6. 硬化与文档。
   - 更新 `docs/architecture/05-infrastructure/editor-app.md`,记录 Workbench 拆分与 render-path adapter
     边界。
   - 实现后更新 `labs/README.md`,记录 `UiLabWorkspace` workflow 模式与毕业规则。
   - 若公共平台契约变更,更新平台架构文档中的 file dialog/chrome API 部分。
   - 更新渲染文档中的 preview environment override、skybox draw flag、clear color、depth preservation
     与 overlay resource getter。
   - 实现落地后更新 CODEBASE_REALITY。

### 执行顺序（按当前代码库）

1. 先补 render resource seam,再做 grid shader。
   - 在 `engine/rendering/render_runtime/render_runtime_pipeline_registry.h`、
     `engine/rendering/render_runtime/render_runtime_instance.h/.cpp`、
     `engine/rendering/pipelines/forward/forward_render_pipeline.h/.cpp`、
     `engine/rendering/pipelines/forward/forward_render_pipeline_internal.h`、
     `engine/rendering/pipelines/forward/traditional_geometry_backend.h/.cpp`
     增加 scene depth resource getter 和 `preserveSceneDepth` 控制。
   - 默认 `preserveSceneDepth=false`,只由 editor preview path 打开。
   - `preserveSceneDepth=true` 时必须联动 depth attachment:
     opaque pass depth `storeOp=Store`;
     无 transparent pass 时 finalState 转为 `DepthRead`;
     有 transparent pass 时沿用 transparent pass 的 depth-read 路径,但最终 depth resource 仍可作为
     overlay read resource 暴露。
   - `editor-app/app/editor_render_path.cpp` 同时读取 color/depth resource;depth 缺失时返回明确错误,
     不画假 grid。
   - 增加 `tests/unit/rendering` 覆盖 depth preserve 默认值、editor 开启值和 resource getter 契约。

2. 再加 overlay 注入 seam。
   - 在 `engine/rendering/render_runtime/*` 增加 generic overlay pass contract,例如
     `RenderOverlayPass` / `RenderOverlayFrameContext`:
     scene color resource、scene depth resource、camera matrices、viewport size、FrameGraph builder、
     RHI format/attachment state 均由 context 提供。
   - `engine/rendering/pipelines/forward/*` 只负责在 scene pass 和 tonemap 之间调用 registered overlay
     pass,并提供资源/状态;它不 include editor-app,也不拥有 grid config。
   - Overlay pass registration 由 `EditorRenderPath` / `EditorViewportController` 完成。
     Runtime 默认不注册 overlay,因此默认不保留 depth、不增加 pass。
   - `tests/unit/rendering` 覆盖 overlay 调用顺序、缺失 depth 时的错误、runtime 默认无 overlay。
   - D3D12 parity check 同步加入:
     overlay pass 在 D3D12 backend 下使用 read-only DSV / `DepthRead`,不需要新增 D3D12-only RHI
     能力;若实现发现需要采样 depth SRV 或额外 attachment usage,先扩 RHI contract 并同步 Vulkan/D3D12,
     不允许只给 Vulkan 开旁路。

3. 再实现 analytic grid overlay。
   - 新增可复用渲染原语放在 rendering overlay owner 下,例如
     `engine/rendering/overlays/analytic_grid_overlay.*`;shader 放入现有 shader asset/layout 体系,
     不留在 `editor-app`,也不放进 forward pipeline 私有目录。
   - Shader package 必须同时包含 Vulkan SPIR-V 与 D3D12 DXIL;新增独立 D3D12 overlay shader
     contract,不要塞进 forward shader contract:
     `tests/unit/rendering/test_d3d12_overlay_shader_contract.cpp` +
     `duct_test_d3d12_overlay_shader_contract`。
     CMake label 使用 `unit;shader;d3d12;overlay`,并同样设置
     `DUCT_SHADER_PACKAGE_ROOT="${PROJECT_SOURCE_DIR}/shaders"`。
     测试断言 analytic grid vertex/fragment DXIL 存在且 bytecode format 为 `Dxil`。
   - `EditorViewportController` 只持有 grid config/state 并注册 overlay pass;不直接操作 RHI。
   - GPU grid 产品化后删除 `editor-app/app/editor_grid_overlay.h/.cpp`,
     并移除 `tests/unit/editor_app/CMakeLists.txt` 中的 `duct_test_editor_grid_overlay`,
     或把它改为 controller state 测试。
   - GPU/integration gate 复用现有 rendering test 风格,验证网格被 mesh depth 遮挡。

4. 构建 `UiLabWorkspace` 工作流壳。
   - 新增 `labs/ui_lab/workspace/ui_lab_workspace.h/.cpp`、
     `workspace/ui_lab_workspace_state.h/.cpp`、
     `workspace/project_launcher_experiment.*`、
     `workspace/editor_workspace_experiment.*`、
     `workspace/ui_lab_action_recorder.*`。
   - 更新 `labs/ui_lab/CMakeLists.txt` source 和 source_group。
   - `labs/ui_lab/ui_lab_app_state.h/.cpp` 增加 workspace mode、fixture preset、
     action recorder/diagnostic state;不要塞进现有 gallery visibility 结构里造成混乱。
   - `labs/ui_lab/ui_lab_render_path.cpp` 在 Control window 之后调用 `DrawUiLabWorkspace(...)`,
     再绘制现有 galleries/diagnostics。
   - 保持 target links 不含 `duct_editor_app`;用 `python tools/check_include_boundaries.py`
     验证 labs 仍是叶子。

5. 给用户留可制作 UI 的接口,不是做正式 UI。
   - `UiLabWorkspace` 暴露注册点:
     launcher surface、editor workspace surface、chrome surface、viewport slot、diagnostics slot、
     fixture preset、action sink。
   - 内置两个默认 surface 只作为 lab harness:Project Launcher experiment 和 Editor Workspace experiment。
   - Mock 状态覆盖 recent list、corrupt index、create/open browse、clean/dirty scene、
     SaveAsRequired、blocking diagnostic、DPI/chrome restart warning。
   - action recorder 记录 Open/Create/Browse/Save/SaveAs/Discard/Cancel/min/max/close,
     但不调用真实 `ProjectLauncherController` / `EditorWorkbench`。

6. 最后闭合手动产品 workflow。
   - 验证 `duct_editor` -> Launcher -> create/open project -> Workbench -> empty scene viewport。
   - 验证 dirty edit -> OS close/custom close -> Save/Discard/Cancel。
   - 验证 `--project valid` / `--project invalid` / `--dev-empty-workspace` Debug/Release gate。
   - 只有这些 foundation workflow 通过后,才更新 CODEBASE_REALITY 和架构文档。

### Acceptance

- 最终产品路径:
  `duct_editor` -> Launcher -> create/open project -> Workbench -> 空场景 viewport -> 编辑 dirty
  状态 -> Save/SaveAs -> custom close dirty guard -> 干净退出。
- `duct_editor --project valid.ductproj` 直接进入 Workbench。
- `duct_editor --project invalid.ductproj` 进入带 diagnostic 的 Launcher。
- 没有 scene 序列化包含 editor camera/grid/preview environment/chrome 状态。
- Grid 是 analytic、无限感、稳定像素线宽、随距离 fade,且被前景 mesh 深度遮挡。
- Grid 通过 overlay 注入 seam 渲染;forward pipeline 不包含 editor-grid 私有策略,runtime 默认无 overlay。
- `ui_lab` 暴露 `UiLabWorkspace` workflow,含 Project Launcher 实验模式、Editor Workspace 实验模式、
  chrome/window 行为模式、fixture preset、action recorder 与用户可扩展表面注册。
- `UiLabWorkspace` 在无任何 `editor-app/**` include 或产品 controller 依赖的情况下构建。
- Diagnostics 有可恢复错误契约,且在当前 harness/手动 gate 中可观察;最终 console/status 呈现推迟到
  UI 工作。
- 本 batch 不引入任何最终 editor menu、toolbar、Content Browser、Console 或占位 panel。

### Stop conditions

- 若 grid 需要只在 Vulkan 下有效的 render backend 捷径,停下来,要么加合适 RHI 路径,要么作为不支持
  并配 D3D12 parity 计划。
- 若新增 analytic grid shader 只有 SPIR-V、没有 DXIL package 或 D3D12 shader contract,停下来;
  这不是可接受的 Vulkan-first 交付。
- 若实现开始把 editor grid/gizmo/selection 策略直接写入 forward pipeline 私有代码,停下来先补 generic
  overlay seam。
- 若某任务开始需要 Content Browser 或 asset identity,停下来移到 RF-12,不要发明 path hash。
- 若某任务开始定义最终 editor UI 布局/风格,停下来拆成单独经用户批准的 UI spec 或 lab-only 实验。
- 若 `UiLabWorkspace` 需要 `editor-app` 头或产品 controller,停下来先把所需契约毕业到
  `engine/ui/*`、`engine/platform/*` 或其他更低 owner。

## 10. 跨 batch 不变量

1. `EditorRenderPath` 与 `ProjectLauncherRenderPath` 是 adapter。它们可拥有 render/UI backend 生命周期,
   但不拥有 document、tool、panel、chrome 策略或 scene source 状态。
2. `EditorWorkbench` 拥有 workspace 产品 workflow。它不直接调 SDL/Win32/RHI。
3. 平台 OS 行为位于 `engine/platform`;DGUI/widgets 只绘制并上报用户 action/rect。
4. 所有可失败操作返回 `Result<T>` / `Result<void>`。用户取消是明确状态,不是失败也不是静默成功。
5. `SceneWorld` 只存用户 scene 数据。Editor camera/grid/preview IBL/chrome/window 状态是独立的
   editor/platform 状态。
6. 面向用户的 Workbench 需要项目。无项目 Workbench 仅在 Debug/Development `--dev-empty-workspace`、
   unit/integration test 与 lab 中允许;Release/product build 必须拒绝。
7. 不允许 path hash、runtime handle、默认硬编码文件路径、隐藏 scene 实体或 test-only identity 成为
   持久产品契约。
8. Launcher 与 Workbench 不得漂移成各自独立的 UI backend 生命周期。在更低可复用 owner 出现前,共享
   app-side helper 是必需的。
9. Lab 是叶子可执行文件。生产代码不得 include 或链接 lab 实现。
10. `UiLabWorkspace` 是用户自写 launcher/editor UI 实验的批准地点。升级到产品需要把可复用代码毕业到
    `engine/ui/*`,或通过 `editor-app` adapter 绑定真实产品 controller;不得把 lab mock 或 fixture 复制
    进产品契约。
11. 公共 API、平台契约、render 契约、workflow 或持久化变更,在实现后需相应更新架构文档。
12. 若两个合理决策会产生不同的长期契约,停下来询问,不要静默选择。

## 11. 验证计划

按区域的最小目标测试:

- `unit/application`:close/quit veto;默认 Proceed 行为;Defer 不设置 quit;Escape consumed 不请求 quit。
- `unit/editor_app` / `duct_test_editor_workbench`:生命周期、service 验证、事件路由、Escape 消耗、
  RenderPath 只调用 Workbench API;pending close 状态机的 set/idempotent/cancel/save-fail/save-success。
- `unit/editor_app` / document controller tests:0 实体 scene 序列化、`SceneDocumentSource` 状态转换、
  `Unsaved Save -> SaveAsRequired`、`SaveAs cancel`、`SaveAs 成功 -> ProjectSceneFile/ExternalSceneFile`。
- `unit/editor_project`:模板创建 0 实体默认 scene;项目 index 仍按 ProjectId 稳定。
- `unit/platform`:dialog cancel/invalid path 契约;chrome hit-test/window 命令契约;首帧 no-provider
  fallback;SDL framebuffer/mouse 坐标一致性 probe 可自动化部分。
- `unit/editor_viewport`:viewport/grid 状态归属;preview environment owner/residency request;grid/camera/preview
  environment 不属于 scene 实体。
- `unit/rendering`:drawSkybox 拆分、preview environment bind group override 优先级、clear color、
  depth preserve 默认关且 editor 开;overlay pass 调用顺序;depth store/finalState contract;
  `duct_test_d3d12_overlay_shader_contract` 锁定 analytic grid DXIL shader package。
- `integration/editor_startup`:无参 launcher、invalid 项目 launcher diagnostic、valid 项目 workspace。
- `integration/editor_empty_scene`:项目 default 缺失 -> 0 实体 workspace -> Save 写入 default scene。
- `integration/editor_close_guard`:OS close 与 custom close 共享 dirty Save/Discard/Cancel 路径;重复 close
  不叠 modal;Save 失败保持 pending。
- `integration/editor_custom_chrome`:native/custom 模式烟雾测试,在平台测试基础设施支持处测 hit-test/window 命令行为。
- `ui_lab` build/手动 gate:Project Launcher 实验模式、Editor Workspace 实验模式、fixture 切换、action recorder、chrome min/max/close workflow,且不依赖 `editor-app`。
- GPU/手动 gate:空场景 viewport 非空、灰 void、preview IBL residency/device-lost rebuild、grid depth 遮挡、
  grid pre-tonemap 色彩、custom chrome 拖拽/resize/min/max/close、DWM 阴影、圆角、snap/tile、
  maximize-drag-restore、Win11 Snap Layouts hover、dialog parenting、SDL/Win32 坐标一致性;D3D12/WARP
  或可用 D3D12 adapter 的 overlay smoke。

实现各 batch 后的本地验证推荐:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake -DDUCT_BUILD_LABS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target ui_lab
python tools\check_include_boundaries.py
git diff --check
```

GPU/render/viewport gate 使用渲染测试已用的仓库 GPU preset/manifest,加上手动 Windows custom chrome 验证,直到有自动化的 window hit-test/native 行为覆盖。

## 12. 文档与 spec 拆分

每个 batch 编码前创建可执行 spec:

- `docs/plans/batch-e8-1-editor-app-industrial-spine-spec.md`
- `docs/plans/batch-e8-2-empty-scene-document-dialogs-spec.md`
- `docs/plans/batch-e8-3-platform-custom-chrome-spec.md`
- `docs/plans/batch-e8-4-viewport-uilab-workflow-hardening-spec.md`

每个 spec 必须包含:

- 确切文件目标与 CMake/test target 变更
- 公共 API 契约变更
- 相关的 owner/state machine 示意图
- 边缘情况与 rollback/cleanup 行为
- 验收测试与手动 gate
- 实现后需更新的文档

不要手编生成型架构输出。若架构 front-matter 或 CMake 可见模块归属变更,运行 `AGENTS.md` 要求的
archmap 流程。

## 13. Commit/PR 拆分

推荐 PR 形式:

1. Batch 1 PR:Workbench 拆分 + close veto。除 Escape 与 close 路由修复外,保持渲染/空场景视觉行为不变。
2. Batch 2 PR:平台 dialog、document source、空场景、preview IBL/void render seam、launcher browse。
3. Batch 3 PR:平台 custom chrome API、Windows-native 保留自绘 titlebar 集成与 min/max/close 行为。
4. Batch 4 PR:analytic grid、`UiLabWorkspace` workflow、workflow 闭环与最终 gate。

除非特定依赖强制,不要把 custom chrome 平台 API 与 analytic grid 或 document source 合并。保持每个 PR
可审阅且可独立测试。
