---
id: editor-app
layer: 12
title: Editor App
status: v0
path: editor-app/app/
group: infrastructure
cmake_targets: [duct_editor_app]
depends_on: [core, platform, application, render-runtime, render-pipeline-forward, pipeline-cache, editor, editor-framework, editor-tools, editor-project, editor-widgets, dgui, imgui-backend, imgui-theme, ui-runtime]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L12: Editor App

## 职责

编辑器的 Application 层边界。
通过注入 `RenderPathFactory` 并将 `duct_editor_panels`
连入应用生命周期来包装 `duct_application`。

这是编辑器栈中**唯一**允许包含 `engine/application/` 头文件的库。
面板与控件**不得**依赖本库。

## 禁止包含

- `engine/application/internal/application_internal.h`（内部实现头，限 application.cpp / game_loop.cpp 使用）

## E0 状态

`duct_editor_app` 已通过 `ApplicationDesc::renderPathFactory` 注入 `EditorRenderPath` 或
`ProjectManagerRenderPath`。workspace editor render path
只保留 RenderPath 边界：render_runtime::RenderRuntimeInstance(ViewportTexture + ExternalSceneCameraView，显式注册 Forward provider)、ImGui backend、
viewport texture registration/sampler 和 swapchain ImGui frame-graph pass。Editor 内部服务由
`EditorWorkbench` 组合，但长期 owner 不再集中在一个方法体里：`EditorDocumentController`
拥有单活动 scene document policy、active-document Save/SaveAs/Open dirty guard、全 registry dirty
close scan、pending close / pending document action 和 pending native dialog operation；
`EditorCommandRouter` 拥有 v0 内置 command/menu glue 的注册与按名执行，不是最终菜单/toolbar
composition owner；
`EditorViewportController` 拥有 editor camera、viewport size、preview runtime policy 和 analytic grid
theme-derived config；engine-side `EditorChromeController` 拥有 custom chrome button overlay frame submission，
显式 `EditorChromeLayoutTokens`（titlebar、resize border、button width、caption drag width）以及
从 widget 返回的上一帧 button/caption rect snapshot 构造 OS hit-test provider；
`EditorSettingsController` 拥有 `editor_settings.toml` path/load/persist 与 window placement capture。
`EditorWorkbench` 仍组合 `EditorShell` / panel registry / layout manager / ViewportPanel、HierarchyPanel、
writeable InspectorPanel、ProjectPanel、`EditorReflectionContext`、`EditContext` 命令栈、
v0 scene binding 和 editor-side event routing，但不缓存 `EngineContext` 或 Application-owned service
指针；每帧通过参数借用 Application-owned services。`EditorServices` 由 `EditorWorkbench` 填充
theme/reflection/editContext、panel/menu/command registries、layout、input、tool manager、
document registry、project session 和 owner window。Workspace dockspace 由 `EditorShell` 生成稳定 id
(`duct.editor.main_dockspace`)，panel 绘制主路径是 `EditorPanelRegistry::DrawAll()`。
`EditorWorkbench::Initialize` 解析 global user layout、project-recommended layout 和 project-scoped
user config 路径；`EditorRenderPath::Tick` 在 ImGui backend/context 初始化后、首次 `BeginFrame`
前调用 `EditorWorkbench::LoadLayoutIfNeeded()`，因此 dock layout load 发生在真实 ImGui context 上，
且早于 shell/panel window 创建。

ImGui backend/context 初始化后、首个 editor UI draw 前，`EditorRenderPath` 通过
`imgui_backend::BuildDuctGraphiteFontAssets()` 从 `/engine/ui/fonts` 解析默认 Graphite
字体资产，交给 `duct_imgui_backend::ImGuiFontRegistry` 注册，再把 backend 暴露的
`IEditorFontResolver` 填入 `EditorFrameDesc` 传给 `EditorWorkbench`。由 `EditorWorkbench` 持有的
`EditorUiRuntime` 执行主题初始化并暴露 `ThemeStore`。产品路径通过 `duct_imgui_backend`
解析 editor UI texture atlases：icon atlas 进入 `UiIconRegistry`，noise/shadow effect
atlases 进入 `UiEffectTextureCatalog`，并使用 editor DGUI texture budget 初始化
`UiTexturePolicy`。未知 font family/style、非法 size、缺失 ImGui context、空 font atlas、
缺失 icon/effect atlas 或不满足 texture policy 的 Product/Cinematic surface 请求都返回 Err，
不做 silent fallback。`ui_runtime::BuiltInImGuiFontResolver` 只服务 backend-only / 轻量测试路径，
不是 editor 产品路径的 font resolver。

Scene binding 当前是单活动 scene document v0 契约：`duct_editor --project <path>` 将 `.ductproj` 传给
`EditorBootstrap`，先经 `LoadProject` 校验，成功后才传给 `ApplicationDesc::projectPath`，
Application 挂载项目 `content_root` 到 `/project`。启动时读取
`EngineContext::project->defaultScene`；文件存在则加载到空 `SceneWorld`，文件缺失则保持 0 实体
空场景并注册 `ProjectSceneFile` document source，要求首次 Save。无项目开发路径注册 0 实体
`Unsaved` dirty scene document，document identity 为 transient handle，不把 `Untitled.ductscene`
冒充为项目相对路径。File -> Save 对 `ProjectSceneFile` 仍经同一 defaultScene 写入项目内容根；对
`Unsaved` 返回显式 SaveAs-required 状态并进入 owner-window native Save As dialog，不静默写默认路径。
写盘先落同目录 temp 文件，flush/close 成功后原子替换目标，避免普通
保存失败截断旧 scene 文件。该 v0 不是断电/进程崩溃级 durability 合同；那需要后续补平台级
file/directory sync 策略。保存成功后命令栈
`MarkSavePoint()`，后续 dirty 状态由 `EditorCommandStack::IsDirty()` 与首次保存要求共同决定。Ctrl+Z/Ctrl+Y
经 app 侧 shortcut policy 接入；Escape KeyDown 由 editor shortcut policy 消费，即使当前没有可取消
interaction，也不会泄漏到 application 级退出快捷键。`EditorRenderPath` 在 workbench frame 前开启
ImGui frame，并把当前 ImGui capture state 注入 `EditorWorkbench`，因此 ImGui keyboard capture 时消费不执行，
repeat keydown 消费但不重复 undo/redo。

Application 对 `Quit` / `WindowClose` 不再直接退出，而是调用当前 render path 的
`IRenderPath::OnCloseRequested()`。Workspace `EditorRenderPath` 将该请求委托给
`EditorWorkbench::OnCloseRequested()`：registry 内无 dirty document 时返回 `CloseDecision::Proceed`；存在
dirty document 时记录 `EditorPendingCloseState`（source / requestedAtFrame / errorMessage）并返回
`CloseDecision::Defer`。pending close 的 Cancel、DiscardChanges、SaveAndClose 都是显式动作；
SaveAndClose 失败时保留 pending close、写入 errorMessage，且不调用 `IApplicationControl::RequestQuit()`。
Workbench 下一帧 Draw 会渲染严格 modal dirty decision surface，承载 Save / Discard / Cancel；
pending 期间会阻断背景 Open/Save/Close 等命令输入，Escape 显式 Cancel，Enter 显式 Save；dirty
Open Scene 也进入 `EditorPendingDocumentActionState`，复用同一用户决策 surface，只有用户选择
Save 或 Discard 后才启动 owner-window native Open Scene dialog。SaveAs/Open native dialog 通过
`platform::NativeDialogOperation` 在正常 frame loop 中轮询；dialog 未完成时 dirty decision surface
不会叠加第二层 modal，close request 会被记录并在 dialog callback 完成后继续进入 close guard。
底层 `EditorSceneDocumentController::OpenScene` 默认仍拒绝 dirty active document；Workbench 在用户确认
Discard 后显式传入 replace-dirty policy，并在替换 live world 前完成文件加载、scene index rebuild、
document identity 构造和 registry preflight。`CanSaveSceneNow()` 仍只反映 active document dirty
状态，避免未来 inactive dirty document 错误启用当前 active document 的 Save 命令。
render path close callback 自身返回 Err 时，application fail-open 继续退出并记录 warning，避免窗口被永久卡死。
启动入口由 `EditorBootstrap` 决策：`--project <path>` 校验成功后进入 workspace；无参数启动进入
Project Manager；`--project <path>` 校验失败时进入 Project Manager 并显示阻塞错误。Manager
使用与 workspace 相同的产品 UI runtime/backend 路径：`BuildDuctGraphiteFontAssets`、raster icon atlas、
Product DGUI texture budget、noise/shadow effect atlases 和 `EditorUiRuntime`，不使用
`BuiltInImGuiFontResolver` fallback。workspace 与 manager 都通过 app 私有
`InitializeEditorProductUiBackend()` helper 初始化 backend/font/icon/effect 资产，避免两条产品路径漂移。
Manager create/open 成功后先得到已验证/已创建的
`config::Project`，再通过 `Application` 的窄 `IApplicationControl::RequestQuit()` 生命周期边界退出
manager app，由 `RunEditorBootstrap` 重新进入既有 workspace launch path；不创建半初始化
`EditorWorkbench`。recent index 写入是 Project Manager 的可恢复入口缓存更新，不是 workspace 启动前置
条件：项目 load/create 已经成功但 index 写入失败时，manager 返回可启动的 project + warning；
`ProjectManagerRenderPath` 在调用 `RequestQuit()` 进入 workspace 前先写 `ProjectManager` warn 日志
保留诊断；后续 first-frame workspace toast/notification 仍是产品化增强项。若启动时 `ProjectIndex`
格式损坏，controller 保持 `IndexError`，后续 Open/Create 不会静默覆盖损坏 index 文件；Manager
暴露显式 reset action，只有用户选择 reset 时才用空 `ProjectIndex` 原子替换损坏文件并恢复 ready 状态。
空 workspace 只允许通过 `--dev-empty-workspace` 显式开发调试路径进入；Release build 下该 flag 不进入
workspace，而是回到 Project Manager 并显示阻塞错误。
dev-empty workspace 是 0 个 scene 实体、`Unsaved` dirty scene document；Save 不会写默认路径，
而是显式要求 SaveAs 并走 owner-window native Save As dialog。Open Scene 在 dirty 状态下不返回
用户决策错误，而是进入 Workbench dirty decision surface。
编辑器相机不进入 scene World，不序列化，而是由 editor app 每帧提交 `SceneCameraView` 给 preview path。
Workspace `EditorRenderPath` 从配置的 shader package root 加载 `ShaderLibrary` 后再创建
`RenderRuntimeInstance`；它创建 runtime pipeline registry，注册内置 Forward provider，选择
`kForwardRenderPipelineId`，并显式选择 `ExternalSceneCameraView`、`bootstrapSampleScene=false` 和
`AllowNoEnvironment`。这些 scene preview create options、preview clear color 和 preview environment
override 由 `EditorViewportController` 提供 policy，`EditorRenderPath` 只负责创建/应用 runtime
adapter；`EditorRenderPath::NotifySubmittedRenderFrameDeviceLost()` 会回写
`EditorViewportController` preview diagnostic，标记 preview environment invalidated / rebuild deferred；
device-lost 后的 preview environment residency rebuild 本身仍是后续生命周期硬化项。
viewport texture、external camera 和 diagnostics 通过 runtime-neutral controls 暴露，因此无环境 preview
是 editor policy，不是 product runtime fallback。
Project Manager 是真实产品入口，不是 UI Lab demo。它消费 `duct_editor_project` 的
`ProjectIndex`、atomic IO 和 project template service，recent rows 以稳定 `ProjectId` 为身份；
所有 recent row mutation 先写 draft index，atomic save 成功后才提交到 controller 内存状态。
recent row 打开失败按 `LoadProject` 错误分类：`FileNotFound` 标记 Missing，
`FileCorrupted` / `InvalidData` 标记 Corrupt，权限/IO 等其它错误只显示诊断，不改变 row state。
损坏 index 显示为 `IndexError`，不 silent fallback 为空列表。Project Manager 的 Open Project、
Import Project、Create Project parent folder 和 Scan Project Folder 均通过 owner-window async native
dialog 启动，并在 manager frame 中轮询；cancel 为非错误 `Ok(nullopt)`，dialog/backend 失败作为
manager 可恢复诊断显示，不绕过 `ProjectManagerController` 的 load/create/import/scan 校验、recent
index 原子写和 corrupt-index guard。Project Manager surface 支持 Import existing `.ductproj`、Scan
folder、Reveal project location、Refresh status、Favorite 和 Remove-from-list；Remove 只删除 index row，
不删除磁盘项目。Scan 只把成功加载并带稳定 `ProjectId` 的 `.ductproj` 写入 index；损坏 project file
进入 scan diagnostics，不能伪造 identity。Reveal 通过 `engine/platform/file_manager.h` 的 OS file
manager seam，不直接调用 Win32。路径和项目名的业务状态保存在 `std::string` model 中，ImGui fixed
char buffer 只是当前 text-edit view；native Browse 返回的长路径不会因为 view buffer 截断而改写业务
状态。文本输入控件仍保留为产品面内的最小 ImGui `InputText` 包装，直到 certified text input widget
毕业。Document Open/SaveAs 已接入；多场景 tab 尚未接入。
`ProjectManagerRenderPath::Shutdown` tear down ImGui backend 后会清理 font dpi、frame time、
icon/effect texture descriptors、texture policy、resize snapshot 和 `EditorUiRuntime`。窗口 DPI
变化会先保存 ImGui ini layout blob，再重建 font atlas/UI backend 并恢复 layout；不再要求退出产品。

所有 `CustomEditorChrome` 产品路径持有 app-side `EditorInteractiveResizeController`。控制器状态为
`Idle -> InteractiveResize -> CommitPending -> CapturePending -> Idle`：正常帧经 FrameGraph 把
swapchain 复制到 persistent snapshot；交互拖拽期间冻结输入，并用统一的 `#131312` 全窗遮罩隐藏
全部产品 UI，只显示居中的 `Resizing...` 状态。Win32 在原生 size/move 模态循环内由平台子合成层
绘制同一遮罩，应用恢复后由 controller 保持到首个有效提交帧。快照资源通过 RHI retirement 销毁，
拖拽路径禁止 `WaitIdle()`。

Project Manager 使用共享 `ProjectManagerResponsiveClass`：`Wide >= 1160`、`Compact 900-1159`、
`Narrow 760-899`。Compact 使用两行工具区、300px 详情列和 80px 缩略图；Narrow 使用单列列表
和 320px 右侧详情抽屉。选择、搜索、排序和 modal state 不属于布局分类，不因跨断点重建。

RF-02 后，Workspace `EditorRenderPath` 与 `ProjectManagerRenderPath` 都实现
`app::IRenderFrameLifecyclePath`。Workspace 使用 `RenderFrameKind::SceneWithUiComposite`，并显式守护
`UiLayoutPhase -> SceneViewportPhase -> UiDrawPhase` 顺序：同一个 render-core lifecycle frame 覆盖
viewport texture 输出和最终 swapchain ImGui pass。Project Manager 使用 `RenderFrameKind::UiOnly`。
两个产品 UI pass 的 per-frame descriptor slot 都来自 lifecycle `FrameToken` 注入的
`RenderPathFrameContext::renderFrameResource`；该 context 由 application game loop 在当前 RHI
`BeginFrame()` 成功后绑定，保证 descriptor slot 与实际 RHI frame slot 一致。Editor/manager pass
callback 不再直接调用 `RHIDevice::GetFrameResourceContext()`。`InitializeEditorProductUiBackend()`
仍接收一个 RF-02 migration frame context，用于把当前 ImGui backend 的 `framesInFlight`
初始化需求桥接到现有 RHI backend；这是 RF-03/RF-05 前的迁移点，不是最终 renderer abstraction。
绑定时会使用 application 共享的 frame-resource binding guard 校验 `framesInFlight`、RHI frame
serial 和 RHI frame slot 必须分别匹配当前 `RenderSetupDesc` 与 `RenderFrameLifecycle` token；
不匹配会显式返回 `Err`，不会让 UI descriptor slot 和 lifecycle backpressure 分别沿两套状态继续运行。
Editor/manager lifecycle backpressure uses the shared application-side
`RhiFrameRetirementWaiter`, which calls `RHIDevice::WaitForFrameCompletion()` before
`RenderFrameLifecycle` releases an in-flight frame slot. Bound RHI frames are tracked for backend
completion on abort/retire; only CPU-only aborts may call `MarkGpuFenceRetired()` immediately.

Workspace `EditorRenderPath` 与 `ProjectManagerRenderPath` 目前共享产品 UI asset/backend 初始化 helper，
但仍各自维护 frame delta、DPI 检测、Begin/Render frame 和 swapchain frame-graph pass。若后续新增
Content Browser / Settings 等第三个 standalone editor 产品入口，必须先抽 app-side UI render path
生命周期 helper，避免复制第三套 frame loop glue。
