---
id: editor-app
layer: 12
title: Editor App
status: v1
path: editor-app/app/
group: infrastructure
cmake_targets: [duct_editor_app, duct_viewport_pick_kernel]
depends_on: [core, job-system, platform, application, render-runtime, render-assets, gpu-runtime, render-pipeline-forward, pipeline-cache, editor-framework, editor-tools, editor-documents, editor-project, editor-widgets, dgui, imgui-backend, ui-theme, ui-runtime, startup-presentation, camera, resource, scene, asset-identity-database, tools-cli, texture-codec]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L12: Editor App

## 职责

`duct_editor_app` 是 Application/RenderPath 与 editor product workflow 的装配层。它创建
window/RHI/render lifecycle，初始化 native backend 与 `Runtime`，把 `UiDrawContext`
交给 `Frame`，再把 Project Manager、Workbench、panels 和 surfaces 组合起来。

进程入口在 RunBootstrap 前初始化文件日志，路径为启动工作目录下的 `duct_engine.log`，
并在 bootstrap 结束后关闭日志。RunBootstrap 返回错误时保留完整 FormatError：Windows 弹出
错误及日志绝对路径，Linux 保持 stderr。Application 在 render-path teardown 前记录原始帧错误；
清理期的致命错误进入统一 Fatal，先写文件日志并 emergency flush，再 abort，不能只 terminate。

## 强制 UI 边界

editor-app 不包含 `<imgui.h>`，不调用 `ImGui::*`，不使用 `ImVec*`/`ImDrawList`/raw texture id。
所有 editor/Project Manager 绘制通过：

```text
ImGuiBackend (native/GPU owner)
  -> Runtime (theme/icon/texture service)
  -> Frame + WindowScope/Canvas
  -> editor widgets/surfaces
  -> app-owned state transition and IO
```

backend 的类名保留 `imgui_backend` 只是实现事实；native type 不越过 backend/DGUI boundary。

## Product paths

- Scene viewport 的布局与投影入口按实际 Body 字体测量生成共用 chrome 几何，使用
  ContextIconDropdown 家族的投影与 Lit/Wireframe 文字 / 固定布局 SVG 和 chevron，18 logical px 行同字体、
  同基线；Viewport 区域 trigger 常态透明、hover / open 半透明灰，无长下划线。
  SelectPopup 的 Viewport 区域外壳半透明，保留 24 logical px 行；投影菜单左锚定，布局菜单
  右锚定、候选项仅显示分格 SVG；布局 trigger 和候选项均不显示 tooltip。
  控件参数和 alpha 以 control-catalog 为准。无工作流 owner 的
  Play / Pause / Stop 占位已删除。每视图相机保存 focusDistance，观察点为 position + forward ×
  focusDistance；投影切换保留观察点并按当前 pane 的 vFOV 换算透视距离与正交高度。
  Frame Selected / Home 更新距离，正交平移只移动观察平面、缩放只改高度。workspace v7 要求
  focusDistance、各布局 splitRatios 与 renderModes；缺字段、v6 或其他版本按原错误加载路径回默认，不迁移。
  Surface 绘制必须提供 DGUI Context，只有标准控件路径。一次 DrawPane 复用同一份布局、
  控件矩形与文字测量，供 chrome 命中和绘制消费；纯几何入口不要求绘制 Context。
- SceneEditCoordinator 从实体和父级 Transform 的旋转链建立 Local gizmo 方向；不依赖
  缩放矩阵分解，因此极薄或零 Scale 不会在绘制 gizmo 时中断帧。SceneInteractionSession
  在缩放手势开始时捕获主实体的实际 Scale 和坐标空间。native seam 显式传递有符号的
  轴向 Scale 增量或 uniform 倍率变化；轴向可持续向内缩小，uniform 保持非均匀初值比例；
  Local 主实体直接形成 authored Scale 候选，避免薄轴倍率放大矩阵误差；World 及其余
  选中根仍沿共享 delta 和既有 TRS 分解约束处理。结果正数下限为 0.001，重复 preview
  从同一起点计算，沿既有事务提交、撤销或取消。真正为零的 Scale
  使用现有 Reset Scale 恢复；不存在用失败的矩阵分解结果兜底的路径。
- Windows `duct_editor.exe` 通过 linker-embedded application manifest 在任何 Duct-owned HWND 前声明
  process-wide Per-Monitor V2，并保留 legacy `true/pm` fallback；Platform、SDL glue 和 native
  startup presentation 均不得调用 process DPI setter 争抢全局状态。集成专用
  `--diagnose-process-dpi-awareness` 在 `wmain` 首段、进入 bootstrap/SDL 前无窗口早退，同时验证 manifest
  resource ID 1 的两代 declaration 与 effective thread context，不能用独立 test executable 冒充真实
  Editor 进程证据。
- 无参数启动进入 Project Manager；`--project` 由 `ResolveBootstrap()` 只路由为 owned
  `WorkspaceLaunchCandidate`，coordinator 真正进入 Workspace 状态后才加载并校验 manifest，成功才
  创建 workspace。旧 `--dev-empty-workspace` 已删除。
- Project Manager 的 window chrome policy 只在 `RunProjectManager()` 解析一次，并把同一 mode 传给
  `ApplicationDesc` 与 `editor::project_manager::RenderPathDesc`：Windows/Linux 均使用
  `CustomEditorChrome`。Workspace Editor policy 保持独立，当前 Windows 使用 custom、Linux 仍使用
  `NativeDecorated`；本合同不把现有 Editor UI 纳入 Project Manager 视觉改造。
- Linux Project Manager 通过 `ApplicationDesc::windowSystemPreference` 请求 Wayland-first，并保留 X11
  fallback；Workspace Editor 保持 `Automatic`。Manager Application 析构后创建 Workspace Application
  时，Platform 必须清除前一 lifetime 的普通 SDL video-driver hint，不能把 Manager policy 泄漏给
  Workspace。`SDL_VIDEO_DRIVER` 环境覆盖仍用于显式诊断。
- `editor::project_manager::RenderPath` 创建 DGUI frame/window，并固定委托 app-private
  `editor::project_manager::SurfaceRoute` 进入唯一 `editor::project_manager::DrawSurface` renderer。无参数正式入口、
  startup-error 与 `--pm-visual-preview` 共用同一 Product UI Host、DGUI runtime/backend、GPU
  lifecycle、`EditorGraphite` 主题和 composition tree；dev-only preview 参数只覆盖确定性
  scenario/capture 行为，不得覆盖主题或充当视觉基准。
  capture-sync 可额外携带 typed `--pm-visual-preview-target <id>`；route 从同帧 chrome hit-test
  provider 或 DGUI semantic probe 取得 logical rect，RenderPath 只在该 UI frame 成功 Present 后输出
  app-private target record。target 不兼容 scenario、缺 capture-sync 或 geometry kind 不匹配均显式失败。
- Workspace Editor 的 `--editor-scene-visual-review` 与
  `--editor-asset-browser-visual-review` 是可组合的 app-private development fixtures；两者均要求
  `--project`，Release 与 Project Manager preview 明确拒绝。Asset Browser fixture 在正式 Workspace
  composition 中提供足量目录、资产与独立 UI state，使 source/content 两处真实 overflow；其 typed
  intents 只提交给 fixture owner，Import/Create 等 IO capabilities 保持 fail-closed。未启用 fixture 时
  Asset Browser 消费 `DomainSession` 所属 `ProjectAssets` 发布的只读资产快照。
  导航 / 过滤 / 选择 / 父卡展开 / Refresh / Import / Reimport 走正式 dispatcher；文件夹
  New Folder / Rename 由 product composition 拥有 pending-rename 状态与就地文本输入，提交
  `ProjectAssets::CreateFolder` / `RenameFolder`；文件夹 Delete 由同一 `erase_if` 交接先
  `PreviewTrashFolder` 再打开确认 form，确认后 `TrashFolder`；资产 Rename / Move / Trash / Restore
  由 composition 拥有跨帧 form，再交给同一 `ProjectAssets` writer。现行 owner 见
  `docs/reference/rendering/duct-asset-browser-architecture.svg`。
  Browser 将同一导入源投影为一张父卡（根 Mesh），材质/贴图为该卡子行；Filter 为 All assets /
  Static Mesh / Scene / Material / Texture。projector 只消费只读 catalog 快照；`presence == Trashed`
  的行不进入活目录，而是投影到源树 Content 旁的虚拟 Trash 视图。
- `ProjectAssets` 在项目初始化时提交 JobSystem 查询，首次目录由主线程等待并接纳，保证
  首帧 Scene extraction 前完成可用资产注册。后续操作在 domain BeginFrame 发布
  `{ProjectId, sessionEpoch, revision, catalog}` owned immutable snapshot；失败保留上一份快照。
  查询复用 `tools/asset_database/project_asset_catalog`，只读源、sidecar、Trash 与 schema 3 索引。
  同一查询 worker 读取 `.ductbake` 的真实 kind/sourceScene/entity，每个相关 Scene 只读取一次
  `scene::ReadEntityNames` 元数据名录，连同 `bakedLighting` 发布；逐项损坏保留名称诊断，
  不使整个目录失败。Browser 将独立结果以 Baked Reflection / Baked Irradiance 类型、人类可读实体名投影到 Scene
  父卡。作者线程仅叠加当前文档的实时实体/祖先名，不在帧内读盘，也不从 Play clone 取名称。
  展示父子关系不写回 Scene sidecar 的 subassets，不改变 AssetId、文件名、写事务或 Clear Baked。
  Browser 按 AssetId 保持选择，提供 Refresh、状态、Import/Reimport 和文件管理 Actions。
  Import 使用异步原生文件选择器与项目写入 worker，模型由 `ImportProjectAsset` 导入；HDRI
  复用离线卷积与 BC6H 编码，由同一 `WriteSession` 原子发布原始源、sidecar、`.ductenv` 和索引。
  产品按采用后的资产目录注册资源并提供 Inspector 指派、清空和拖放；重导入
  在下一帧换绑并刷新场景与放置引用。  文件夹 New Folder / Rename 使用就地
  编辑与同一项目 writer；文件夹 Trash 通过 `TrashFolder` / `PreviewTrashFolder` 在一次 write
  session 里按源 AssetId 归档到 `.duct/trash/<AssetId>/` 并去掉空目录。资产 Rename/Move、
  Trash/Restore 使用同一 writer 和恢复日志，对话框
  生命周期留在 composition，不进入 dispatcher。
  Trash 检查活动 Scene 的 owned 序列化快照及项目持久
  引用，检查期间阻止 Scene 修改；文件夹删除把同一子树内的引用视为内部，外部引用或未知引用格式明确失败。
  Browser 拖放仅传 ProjectId/sessionEpoch/AssetId；drop 在提交阶段复核源、manifest、资源绑定
  和材质槽，经现有 `SceneEditCoordinator` / `CreateMeshEntityCommand` 创建实体。
  放置按材质槽支持多子网格，每个槽必须有导入的材质身份；Undo/Redo 和保存重开使用持久身份。
  缩略图由 `AssetThumbnails` 按可见卡片调度，后台只读 DTEX 目标 mip，
  每帧最多上传 8 张贴图；网格与材质使用独立 Forward world，显示背景跟随主题预览井。
  卡片的比例、占位和交互见[控件目录](../../reference/editor-ui/control-catalog.md)。
- 正式 Editor 的 `ProductUiHost` 实现 typed managed-window platform bridge；
  `EditorWindowHostRuntime` 为每个 Workspace/Tool host 独立配置 Duct custom chrome、提交 hit-test，并把
  Workspace close 映射为 return transaction、Tool close 映射为 hide transaction。状态迁移提交前 host 不得
  销毁；正式 Workspace reducer 对该 runtime 的消费仍由后续任务接入。
- 正式 `editor::project_manager::SurfaceRoute` 拥有 app-private product session，读取 global-user
  `recent_projects.toml`，把真实 ProjectIndex/empty/index-error 映射到唯一 surface，并在 finalized
  DGUI frame 后执行 project IO、owner-window async native dialog、recovery 和 filesystem action。
  native dialog pending 时 RenderPath 消费普通输入并延迟 close；dialog callback 被正常 poll 后，曾延迟
  的 close 才转换成一次 application quit。dev-only preview route 才拥有 deterministic mock
  catalog/handler；formal 初始化失败不会回退 mock。
- Project Manager capability 默认 fail-closed；formal product content 和 dev-only preview fixture 必须逐项
  opt-in。Open/Create capability 还必须同时满足 index 可用、formal route 拥有空闲 one-shot launch sink，
  且当前 frame 提供 `IApplicationControl`。session 不持有 sink/control，而是只在 launch-capable intent
  执行前接收 route 构造的 validated workspace-transition port。成功 action 通过该 port 提交 owned typed
  request `{ProjectId, canonicalProjectPath, origin}`；coordinator 只有在 sink 接受 request 后才调用
  `IApplicationControl::RequestQuit()`；
  `RunProjectManager()` 在 local Manager Application 完整析构后才返回该 request。bootstrap coordinator
  随后加载 manifest，并要求其中的 ProjectId 与 request identity 一致；校验所得 canonical path 与
  expected ProjectId 经 `WorkspaceLaunchDesc` 进入 `ApplicationDesc`，Application 在自己的 manifest reload
  后再次比较身份，才允许 Platform/Workspace 创建。bootstrap validation failure 携带原 ProjectId/error
  recovery context 回到新的 startup-error Manager；direct CLI candidate 的失败也回 Manager，但不伪造
  recent/create recovery。`RunEditor()` 与 coordinator test seam 已返回 typed
  `WorkspaceRunOutcome`：coordinator 消费 `WorkspaceStartupFailed` 时把稳定 gate ID 与完整
  formatted `Error` 交给新的 startup-error Manager，只有真实 PM request 才同时生成 workspace recovery；
  repeated failure 每次替换 plan，不得泄漏旧 recovery。真实 Workspace route 现在为每次 launch 构造
  冻结的 18-gate `StartupTransaction`：bootstrap 拥有 request-validation gate；Application 拥有创建段与
  跨帧 handoff gate；`EditorRenderPath` 只在同步 factory call 内消费 move-only gates 13-17 writer。
  `RunEditor()` 只在 transaction 仍有 active gate 时把 Application create/run failure 转成
  `WorkspaceStartupFailed`；Ready 后的 runtime error 仍保持 outer `Err`，不能猜成 startup failure。
  `RunEditor()` 接受 unmanaged、`Ready`、显式 `Aborted`，以及携带 pending abort reason 的
  `Planned` / `Running` 两阶段取消返回；没有 pending request 的 `Planned` / `Running` 和任何 `Failed`
  transaction 都是 product invariant `Err`，不得伪装成普通 user exit。Splash 的 Alt+F4 通过 thread-safe
  event sink 请求取消；Application 完整析构后 coordinator 才 `Abort`，terminal observer 最后 close/join
  presentation。
  pre-ready shutdown 使用 `StartupFailed` disposition，使 Workbench 丢弃 transient settings/layout；正常退出
  与 post-ready runtime failure 保留既有 persist policy。Windows Workspace 在 transaction 存在时使用 deferred
  primary visibility，经 hidden Presented -> `Show(NoActivate)` -> event/resize settle -> matching post-show
  Presented 后才 Ready/activate；其他当前产品路径保持 Immediate。bootstrap coordinator 已在 manifest
  validation 前为 CLI/Project Manager 两条路径创建 `StartupSession`，从解析后的 physical engine
  resource root 构造独立视觉规格并接入 native startup presentation；capability/update/close failure 显式记录
  diagnostic 后只退为 headless，不改变真实 transaction。manifest 的 `Project.name` 由下一次 transaction
  emission 发布，terminal completion report 负责 close/join presentation。产品 visual spec 单点冻结
  800×450 DIP、
  固定文字/进度 slots、独立 palette、120 ms reveal，以及 bootstrap loose bundle 的 1x/2x/4x JPEG、
  JetBrains Mono/Inter 字体路径；它不读取 DGUI/Workbench/theme，也不假设 VFS 已挂载。新 product session 在首次 content rebuild
  前由 controller 将对应 recent entry更新为 Missing/Corrupt。index save 失败作为原 handoff
  error 的 related error 保留，runtime fatal error 仍直接向上传播。旧 path-only request overload 仅保留为
  短期 source adapter，不代表正式产品合同。
- Workspace startup 的 recoverable gate failure 使用 Application-owned
  `StartupRecoveredDiagnostic { gateId, diagnostic }`；terminal observer 消费同一份冻结
  `StartupCompletionReport` 完成 Splash close/join，而 transaction 在 observer 缺失、提前脱离或失败时仍
  保留可读取报告。当前范围只提供结构化日志与 typed diagnostics contract，不新增或重设计 Editor
  Diagnostics panel。
- `BootstrapDesc`、`WorkspaceLaunchDesc`、`ApplicationDesc` 的 project/resource-root handoff 均拥有
  `optional<filesystem::path>`；Workspace launch 还拥有非空 expected ProjectId，Application 不借用
  bootstrap 的 config snapshot。Windows executable 从 `wmain` 直接取得 native wide path；Linux argv
  按 UTF-8 经 Core codec 解码。Manager selection、bootstrap revalidation 和 Application creation 之间
  不再通过 `string()`/`const char*` 降级，也不进入 Workspace UI 才能验证该接口。
- Project Manager 的默认/新项目位置使用动态 UTF-8 presentation state，不设 `MAX_PATH` 式 surface
  容量。Browse 返回的 owned native path 经 Core codec 编码后才能进入 surface；Create 和 native dialog
  提交时由 product session 经同一 codec 解码回 native path。route 使用 editor-project 的权威项目名
  validator 和 Core path codec，把 typed field state、native display path 与 Create capability 投影给
  surface；surface 不复制文件系统规则或手写平台分隔符。字段显示或水平裁剪不得截断、改写底层值。
- `RunBootstrap()` 在进入 Manager/Workspace coordinator 前解析一次产品 engine resource root，
  并把同一 resolved root 显式传入两种 Application。显式 `--engine-resource-root` 优先；未提供时
  仍按默认 CWD-relative 路径加载 `config/engine.toml`，并把其中的 `[resources] engine_resource_dir`
  相对该 config 文件解析。Project Manager 不依赖 frame-scoped theme 来完成 Workspace 初始化，
  也不做其它 cwd 猜测或 silent fallback。
- `RunBootstrap()` 同时创建唯一 bootstrap-lifetime `SettingsSession`：进程内只加载一次
  `editor_settings.toml`，Manager 与 Workspace 的 launch descriptor、render path、surface projection 和
  window size policy 都借用该 owner。Project Manager Settings 与 Workspace 临时 Settings 齿轮提交的是
  同一个 `UserScale`；选择在下一帧触发同一 `ProductUiHost` generation rebuild，并在 coordinator
  终止后由 session 原子保存一次。Workbench 与各 surface 不得再次加载、保存或持有第二份 settings。
- Project Manager product session 是错误展示边界：反馈摘要与详情只呈现用户可行动的消息、
  subsystem/code、native code 和 related error，不显示 `source_location` 的 `.cpp`、行号、函数签名或
  内部 context；完整 `FormatError()` 诊断写入 `ProjectManager` 日志，不得通过删减 core `Error` 合同来
  清理产品 UI。
- Project Manager 的 Scan Folder 由 product session 拥有
  `Idle/Scanning/Completed/Failed/Cancelled` 状态和 generation。worker 通过 Application-owned
  `JobSystem` 只消费 owned root/index snapshot，并构造 index draft；主线程同时验证 generation 与
  controller index revision 后才 atomic save/swap。扫描期间同一 toolbar control 显示 Cancel Scan；
  新扫描取消旧 worker 并仅保留最新请求，旧结果不得回写。
- `EditorRenderPath` 在真实 scene preview 前开启 backend frame，Workbench 在其中创建 DGUI
  frame；viewport texture 使用 `UiTextureHandle`，由 DGUI canvas 绘制。Workspace Viewport 点选由
  editor-app `ViewportPicker` 拥有：pane overlay 先 tick Gizmo，pane 返回 chrome / preview
  事实后才 `RequestSelection`。`SelectTool` 仍只负责激活。网格拾取按世界 AABB 近端排序，
  用按资源代际持有的局部空间 BVH 求三角形交点；帧边界清除已卸载网格的缓存。相同距离仍以
  SceneEntityId 决胜，返回真实三角面法线。
- Workbench 在 Domain BeginFrame 和 UI 快照之前消费已完成的原生场景对话框。打开操作替换
  SceneDocument/World、清空选择后，Lighting 观察和 Hierarchy/Inspector 投影才借用新文档；
  不允许同一帧拿旧选择或旧文档指针查询已经替换的场景。取消和失败不替换活动文档。
- 反射探针的预览显示请求由 DomainSession / Workbench 写入 `ViewRequest.reflectionProbePreviews`，
  仅携带稳定 SceneEntityId，不取得 GPU cube 或访问 residency 内部状态。Forward 解析本帧完整
  reflectionPreview / 提取列表并通过 residency 上传，绘制镜面/金属占位解析球与正确深度，不进入 object mask。
  Reflection Probes 与 Icons 是独立的每槽位会话命令，默认开启，不参与场景 dirty / Undo 或工作区持久化；
  探针在视口只画世界半径 0.25 m 球，无数据时用维护者已确认的光滑灰金属着色器占位材质；
  上方柔高光、下方弱反光，无条纹、无 MatCap 贴图依赖；
  AO Only / Play / Wireframe / 捕获不请求球且不回退图标。悬停显示浅色轮廓及半透明名称 tooltip，
  选中显示 Accent 轮廓、名称和盒线，不重复弹 tooltip；盒线不受两个开关影响。
  GI / Reflection 的选中盒（含 blend 内框）由 DomainSession 生成世界 AABB，Workbench 按槽位解析
  theme 选中色与线宽，EditorRenderPath 交给 WorldLinePass。主选局部灯的范围线也由 Workbench 生成，
  受每槽 Icons 控制，不消费 Volume Bounds 开关或参与拾取。Show → Volume Bounds 按槽位默认开启，
  关闭后更换选择不重开，不改变 Mesh Bounds 默认关闭的合同，也不关闭探针球。
  盒线在 tonemap 后只读场景深度、不写深度，使用 1 logical px 连续线：可见段 SelectionOutline
  RGB / 40% 原 alpha；遮挡段与自身亮度混合 50%、10% 原 alpha。Gizmo 保持 UI 置顶。
  名称、轮廓和 tooltip 跟随球显隐；Profiler 不画这些辅助表达。
  绘制范围只作保守包围；拾取用同一 logical near/far 射线与球交点，拒绝完全在视锥外或有效深度外的球。
  作者、预览与标记身份在帧内索引联结；状态聚合使用 typed validity/invalid reason，界面只负责格式化，
  不从英文状态文案反推等级或 Warning。
  Profiler 的 PrimaryOnly 只排除编辑标记/拾取，不排除球请求；该页 Reflection Probes 命令和菜单作用于
  slot 0，Icons 禁用原因为 `Not available in Profiler`。Forward 的独立 `Reflection probe previews`
  pass 由既有 frame graph GPU timing 计时，不增加测量设施或修改 SceneRenderPathAdapter。
- `ViewportController` 独占四个稳定槽位的相机、projection、pane 观测、extent 与网格参数，以及
  Single / TwoColumns / TwoRows / Three / Four 布局和 active 槽位。Three 为左大右上下。
  布局与每 cell 的投影使用 ContextIconDropdown / SelectPopup 返回 intent；鼠标交互选择该槽位，捕获导航保持起始槽位，
  F / Home 使用 active。正交视图只平移与缩放；拾取和 gizmo 使用同一相机矩阵，构造平面随视图轴。
  Workbench 按 slot 累积导航输入，Domain 按 slot 消费；同批跨 cell 的滚轮各归自己的相机，
  RMB 捕获固定原槽位。相机仅提供 const 读取，SetCamera / RestoreState 建立写入保证；
  空视口 intent 不复制或重建相机。
  正交 near 为 -farPlane，支持相机平面两侧的物体；投影切换使用显式 focusDistance 保留观察点。
  投影为 Perspective / Top / Front / Left / Right，Right 从 +X 看向 -X，Left 反向；两者网格为 ZY，
  平移按视角镜像。Four 默认为 Perspective / Top / Front / Right；v7 拒绝 Side，不提供兼容别名。
  Controller 的 renderModes[4] 按稳定槽位保存 Lit/Wireframe，默认槽 0 Lit、槽 1/2/3 Wireframe，
  与布局无关，workspace v7 必填四个模式，v6 及其他版本拒绝并回默认。设备能力来自 RHI
  FeatureProfile；缺线框能力时 UI 生效值与 ViewRequest.shading 为 Lit，存储值不改写，
  Wireframe 候选项 disabled。用户选择 Lit 才修改存储值。颜色直接使用主题的线性
  ColorRole::ViewportWireframe，不改变 grid/selection outline 或渲染层的不支持错误合同。
  Workbench 在有效 UI 帧内准备 ViewRequest；EndFrame / AbortFrame 结束主题借用，
  此后 PrepareScenePreviewViews 返回 InvalidState，不使用默认主题替代。
  原始鼠标输入与同帧 gizmo 前的画面输入建立 active，点选/右键选中/资产放置只消费 slot。
  Session 的 AcceptedState 只含工作区状态；codec 的 PersistenceState 在 Workbench 保存边界
  显式组合 AcceptedState 与 controller 的视口状态，加载时拆开。关闭时只保存脏状态，
  controller 的比较基线在加载与成功保存后更新。投影下拉不激活槽位。
  TwoColumns / TwoRows / Three / Four 的分格可拖动，各布局分别记忆比例；Four 为共享十字，
  中心同时调两轴。Controller 的临时 splitter gesture 不进入 State 或持久化脏比较，
  持有按下时的比例 / 指针锚点，位移为零或返回按下位置时精确保留原比例。
  DrawPane 当帧更新几何，松手或双击帧经 DispatchSceneViewportIntents 提交一次；
  切布局、失焦、disabled、Escape 或 abort 取消。最小 cell 尺寸与 gap 同源于 PaneMetrics，
  拖动乘 UI Scale 后夹住，被动缩窗按记忆比例布局。splitter 几何和捕获优先排除画面输入，
  覆盖 Workbench、事件目标、overlay activation、点选、拖放与右键；渲染路径保持原有
  extent 更新与 ViewportColor retirement。视觉引用 control-catalog 的 Viewport 分格 Splitter。
  capture 只读 Controller 的实时手势，不复制进跨帧 PaneGeometry；区域排除共用
  PaneGeometry::ContainsSplitter。命中阶段返回明确轴，反馈复用当前几何，不再猜测或重算；
  Workspace 与 Viewport 共用 editor_widgets::DrawSplitterFeedback，手势 owner 保持各自独立。
  gizmo 由 active cell tick，所有 cell 共享选择并显示各自的 selection outline。
  `EditorRenderPath` 在 UI 绘制后捕获该帧 N 个 ViewRequest；布局/投影 intent 对下一帧生效。
  一个 Instance/FrameGraph 提交各槽位输出，OutputId 只由槽位派生；消失输出经 Forward/GPU
  retirement 释放，UI texture 在下一 UI frame 开始前注销。引擎已支持按 view 指定挂接世界，
  EditorRenderPath 转发 Application 的 AttachWorld/DetachWorld；Workbench 为当前布局各 view
  填入本帧 Play WorldId。Play 的 active view 使用 ViewEcsCamera，其余及 Simulate 使用各自编辑
  相机；无有效游戏相机时 active 使用 DomainSession 的会话观察相机，FindActiveCamera 共享
  引擎选择规则。观察相机复制进入时的编辑机位并用专用 spectatorNav 驱动，Stop 清空，不写
  ECS 或 workspace，不改编辑相机。投影复用 BuildSceneCameraView，速度共用 cameraTuning。
  DomainSession 拥有模式、待处理请求和取走的错误；CommandRouter 统一编辑 admission，
  Hierarchy / Inspector 按冻结选择只读投影 Play 世界，不建立第二份选择或撤销状态。
  创建上下文没有 Application 控制接口；DomainSession 在运行帧同步时从当前 EngineContext
  取得 IApplicationControl，再投影 Toolbar 可用性。开始还需满足 StartupTransaction Ready。
  Global Toolbar 的 tabs 后分隔线右侧为两个 28px Play／Simulate 切换按钮，复用正式 SVG，
  Play 为 Success 绿色、Simulate 为 Info 蓝色；短 tooltip 按文字和标准内缩求宽，无最小宽度。
  当前运行项换成 Danger tone 的 Stop 并选中，另一项禁用。无下拉、独立 Stop 或构建配置。
  Surface runningMode 是实际模式的只读投影，产品值仍归 DomainSession，不持久化。
  开始/停止意图回到 Workbench；Stop、失焦和 Shift+F1 共用捕获收尾函数，
  顺序为恢复鼠标模式、IApplicationControl::ReleaseGameInput、再提交 Stop。ViewportInputRouter
  独占 captureWindow 与按键配对；游戏事件在 HandleEvent 返回 InputOnly，直接进入当轮模拟前
  的 Application Input。press/repeat/release 共用 control-owner 查询；释放捕获后的旧 Game
  repeat 与 KeyUp 仍由 Game 消费，不能进入 Native UI。
  managed-window adapter 借用随 Workbench 生命周期，Workbench 统一迁移主辅窗口指针；
  Absolute 未确认时保留应释放的 WindowId，held keys 仍无条件清空。首次 Relative 失败进入
  既有会话错误 Modal，保留 Play 会话且不声称捕获成功，不作为致命 Tick 错误。
  不保存 native Window 指针或 Play 世界借用到下一帧。
  Play 生效即捕获；Shift+F1 释放后当前画面点击重新捕获，Esc 停止，Alt+G／Alt+S 同按钮
  切换。观察相机的捕获事件直接累计到既有 navigationInputs，返回 Consumed；通过现有
  ResolveInput 传 pointerCaptured，替代 Viewport 导航的 RMB／hover 门槛，Modal 仍优先。
  已准入并进入 Relative 的 RMB 导航同样在 HandleEvent 接收 MouseMove，避免 UI 的按键
  batch 边界推迟鼠标响应。首次 RMB 与待定 context click 保留 Native/UI 准入；两种导航
  共用 mouseSensitivity 和同一 Tick，事件只累计一次，配对释放由 Workbench 统一写入 Input。
  游戏相机事件仍走 InputOnly，不解析编辑导航。错误 Modal 展示前统一结束捕获。
  主窗口关闭经过 OnCloseRequested，进入 Defer/脏文档 Modal 前释放捕获；Cancel 保留会话且
  不自动重新捕获。DocumentController 独占关闭决定，Workbench 没有未消费的关闭转发 wrapper。
  ViewportController 冻结会话 activeSlot；导航接收槽位取 router 的 captureSlot，无捕获才取
  activeSlot。只解析一份动作并交给接收槽位，其他视图的 RMB 导航不受固定 Play 输出影响。
  Play 画面不显示常驻操作提示，捕获操作说明保留在本节。PlayActiveOutputId 排除当前输出的 grid
  和 outline（visible=false / 空 objectMask），Simulate 保留二者；两种会话均不画 gizmo。
  GPU submission confirmation 只确认 lifecycle；SubmitPhysicalizedFrame 将真实提交 token 写入
  活视图后，RetireFrame 才调用 scene EndFrame，退休替换/消失的输出并清除该帧数据。
  主窗口 Present 尺寸使用 outputSet 最后一项，不随视图数改变。
  outline bind group 重建依赖 `cpuSubmitLead == 1`：BeginFrame 的 backpressure 等待上一帧 GPU
  completion，之后才允许因 viewCount 改变释放资源；提高并发前必须改成 token retirement。
- `OutputLogStore` 是 Output Log 历史的产品 owner，挂在 `ProductSurface`。每帧先读
  `log::GetRecentRevision`，ring 前进时再 `ReadRecentDelta`；store 跨帧持有格式化条目、
  channel intern、counts 和预过滤 view。`DrawOutputLog` 只消费该 model 的可见行窗口。
- `Workbench::InputSession` 是逻辑焦点与输入消费的唯一 owner：使用真实 `WindowId`、
  `PaneStableKey` 和独立的 Viewport 目标；记忆每个窗口的有效 Pane，只有活动窗口具有输入资格。
  `ProductSurface` 把 DGUI 观察映射到 Workspace 已接受的 Tab、可用性和宿主，再发布焦点请求；
  `PanePresentationState::focused` 只是展示投影，不能授权业务动作。
- Editor 输入入口保留普通输入并阻止 Application 默认行为；`ProductUiHost` / backend 按输入边界
  投递，实际处理回执保留进程内序号与来源窗口。`Workbench::PrepareInputEvent` 在获准批次中运行
  导航捕获状态机，只有导航拥有的事件更新 Workbench 内的 `platform::Input`；导航键标记消费后
  不进入 native 或产品 Trigger。已获准的指针捕获优先于文本编辑；模态仍优先。UI Host 在导航期间暂停
  系统文本输入，保留原生编辑焦点及文本草稿，避免 IME 在松键后补入导航键。失焦、最小化、关闭仍立即释放，
  帧失败清空导航状态。
  交互式缩放进入冻结时，Workbench 取消导航与场景手势，ProductUiHost 调用 backend 的统一输入
  取消协议；旧 Down 与对应的延后 Up 一起失效，冻结期间禁止新业务输入，解冻不重放。
  UI 完成后 Workbench 根据该次原生控件占用解析 Trigger，执行确定目标的 `RoutedAction`，然后
  提交产品意图与 Workspace 操作，成功后发布焦点，后续输入批次才继续。失败帧不发布观察，已消费
  事件不重放；backend abort / discard 清除待处理输入和残留 native 按键。
- Delete 只交给 Viewport / Hierarchy 的场景选择或 Asset Browser 的现有文件夹处理器；Inspector、
  Console、Output Log 不向场景透传。F2、Ctrl+Shift+N、Enter、Backspace 沿已有 Action/Binding
  进入资产处理器；领域意图复制文件夹身份。场景路由固定文档 generation 与选择身份，失效即取消。
  文本框、Console 与菜单使用原生控件结果，不在绘制阶段重新读取全局业务按键；文本编辑保留 Ctrl+S。
- 点击内容、空白或被接受的 Tab 转移焦点，悬停、工具栏和 Chrome 保留 Pane 记忆。关闭或隐藏焦点
  Pane 时优先同组活动 Tab，再同窗口 Viewport，最后清空；布局 revision 变化本身不清空焦点。
  浮动迁移按接受后的真实窗口绑定迁移，等待原生窗口获得焦点；失焦或最小化停用输入并保留有效记忆。
  焦点不写入 Workspace schema、Settings 或 `imgui.ini`。模态阻断所有编辑器窗口，关闭按键不透传。
- Asset Browser 操作对话框使用 `Error::Message()` 展示失败原因，完整结构化错误写入
  `EditorAssetBrowser` 日志；默认场景和打开文档的删除保护不因展示层简化而改变。
- 正式 Editor 通过 `BuildProductUiHostDesc()` 强制选择
  `MultiViewportPolicy::Required`；缺少 CrossWindowDrag、supplemental surface/target 或 backend capability
  时初始化显式失败，不提供 BestEffort 或 silent fallback。Project Manager 继续显式使用 `Disabled`。
- `EditorRenderPath` 实现正式 supplemental presentation owner；`ProductSurface` 将
  `editor::workspace::Session::floatingRoots` materialize 为 managed Floating Tool Window，并接通 Pane
  detach/redock、custom Chrome、placement persistence、target-local fault 与 safe-point retirement。
  Primary 暂时 inactive/minimized 时，Application 仍可提交可见 auxiliary target；auxiliary Presented
  不推进 Primary startup readiness。完整 Windows 双 backend、多显示器与 mixed-DPI 人工矩阵仍是验收
  边界，不能把当前 v0 写成全平台 certified。
- `InteractiveResizeController` 是 Product UI Host 的 resize state/presentation owner，状态机固定为
  `Idle -> InteractiveResize -> AwaitingFinalPresent -> Idle`。它从 platform capability 读取 presentation
  owner：Win32 custom chrome 由 Platform native overlay 呈现，Linux SDL custom chrome 才在
  `ProductUiHost::FinalizeFrame()` 的所有产品 DGUI scopes 关闭后绘制共享实色 `Resizing...` surface。
  controller 不创建 snapshot texture/sampler、不插 FrameGraph copy pass，也不触发 GPU drain；end 后只有
  与最新 framebuffer extent 匹配的成功 Present 才能解除 interaction freeze。Manager/Workbench 不得各自
  复制 presentation 或按平台宏猜 owner。
- shell/panels/widgets/surfaces 只返回 `Result` 与 action intent；controller/document/app
  owner 执行 project IO、native dialog、dirty decision 和 application lifetime。
- custom chrome 的 OS hit-test 由 platform/controller geometry contract 负责。Project Manager
  maximize/restore intent 必须先读取
  `WindowChromeCapabilities::maximizeButtonActionOwner`：Platform owner 时产品不得重复执行，Client
  owner 时由统一 `ChromeController` 执行；产品 surface 不用平台宏猜动作所有权。

## Profiler 与 Stats Overlay

`ProductSurface` 的 Profiler 页使用 `editor_profiler_model` 持有至多 1000 帧历史，按 RHI
serial 将 `IApplicationControl::GetFrameTiming()` 与迟到的 GPU 结果合并；缺失 GPU 保持为空。
模式变化清空 live 历史并丢弃首条新模式 interval；暂停拥有独立快照，直到 Resume。分辨率
变化不清空历史；尺寸只由共享 Viewport 的既有 HUD 显示，不从本帧临时 Pane 查询。采集逐帧进行，
跟随时 Frames 逐帧展示 live 缓冲；纵轴档位立即升高，连续 2 s 可容纳于低档后才降低。
Timeline 跨度使用该档位，内容与 Hotspots、Details、读数每 250 ms 更新一次展示快照。
选择后保留该快照，Frames 继续移动；Mode 清空、选择新帧、Pause / Resume 不等待节流。
当前范围是选中的一帧、框选范围，或无选择时的可见窗口。GPU 行集合取整个历史内出现过的 pass，
按平均开始时刻排序，不随选择变化；CPU 泳道取该线程在历史内的最大嵌套深度。

**读数。** Frame interval 是相邻帧开始的单调时钟差。CPU wait 是 BeginPresentationBatch 与
SubmitAndPresent 两段计时之和，包含这两个调用执行的重建和释放工作；CPU work = interval − wait，
未采到两段时显示 CPU frame（interval），不把它当作 work。GPU frame 是首末 GPU timestamp 差，
不含 CPU 等待或 Present；Unattributed 是 frame 范围内未归到 pass 的 GPU 时间。回读按 serial 合并；
缺失为 —，不填 0、不插值。GPU 未校准时从 CPU work 起点对齐并显示 Clock not calibrated。
仅在 work 和 GPU frame 都有效时分类：两者最大值小于 interval 的 80% 为 Present，否则显示较慢一方。
GPU Timing 区别 unavailable、尚待回读和已完成，不为缺失结果补造事件。

**GPU pass 名称。** 注册处提供 displayName；完整注册名仍是统计、行集合、选择联动和实例导航的身份，
RHI 标记、CSV 和按名基准不改。主视口不附重复 slot 后缀，缩略图使用 Thumbnail · 前缀，由 view 用途元数据决定，
不拆注册字符串猜用途。主场景使用 Scene color、Transparent、Tonemap、Object mask、Grid overlay、Selection outline；
缩略图对应 Scene color、Transparent、Tonemap，上传和绘制分别为 Thumbnail upload、Thumbnail render，
ImGui 视口为 Editor UI。其它未显式命名的 pass 使用完整注册名。历史内不同注册名同显示名时，重名组附加完整名称，
暂停和冻结视图保留其快照；搜索同时匹配两种名称、同一事件只计一次，按名称排序时同名再比较注册名。
Owner 由注册或 view 声明，不从名称猜测。

**Hotspots。** GPU 显示 Pass / Owner / Avg / P99 / Max / Share；时间统计只计出现实例，
Share 的分母仍为范围内全部已返回 GPU frame。CPU 范围包含 Main 和已登记的 job worker；
按 scope 名和线程合并，只显示平铺表 Scope / Thread / Incl avg / Excl avg / Max / Calls，
默认按 Excl avg 降序。Incl 包含子 scope，Excl 扣直接子 scope。Scope 用引擎自身记录，
与可选 Tracy zone 共用埋点；Profiler 页或 Stats Overlay 启用采集，跨帧未结束的 scope 按结束帧归档。
每线程每帧最多 1,024 条，超出报告截断。Scene / Editor 小计先按 Owner 在完整帧内求和，
再对帧计算；CPU 只累计 Excl，不当成主线程墙钟。缺失或截断帧不用于小计，无完整样本显示 —。
Details 的 GPU 实例按注册名、CPU 按 scope 名和线程在范围内导航，定位到对应帧与事件；
未选中时显示 No selection。

editor_profiler_surface 负责绘制并返回运行时交互状态和 Pause 意图，不拥有采集或历史。
视觉与控件规格见 [Editor Profiler](../../reference/editor-ui/control-catalog.md#editor-profiler)。
Viewport 通过 `ComposeSceneViewport` 与 Scene 页共享。Workbench 在帧边界按活动页设置
`ViewportController::SetPrimaryOnly`：Profiler 仅提交 `editor.viewport.0`，原分屏布局、活动
slot、相机与非活动 output 身份保留；返回 Scene 恢复原投影，不改变 pane/工作区模型，也不
停止 Play/Simulate。进入/退出覆盖时释放已有输入捕获，Profiler 数据区拥有独立的运行时焦点。

Debug 菜单的 Profiler 打开同一页，Stats Overlay 在 Scene 页活动 viewport 显示最近 60 帧
统计，最多每秒更新四次，无输入命中区域。Splitter、GPU 折叠和 Overlay 开关只保存在本次
运行中，不进入 Workspace schema/codec。绘制失败沿既有 UI 帧恢复边界返回原始 `Error`。

## 生命周期不变量

1. backend `BeginFrame()` 成功后才能 `Frame::Begin()`。
2. DGUI window/canvas 必须在 active DGUI frame 内使用；frame 结束前关闭所有 scopes。
3. backend `EndFrame()` 返回 finalized token 后才允许 render graph UI pass。
4. runtime/backend teardown 前清空所有 borrowed frame state；失败不以默认主题、空图标、
   隐藏窗口或伪造 texture 继续。
5. `ProductUiHost` 只有 `Ready` / `FrameActive` 可以借用 live backend；调用顺序和
   lifecycle phase 错误返回 `InvalidState`，无效 descriptor/session identity/尺寸/handle 返回
   `InvalidData`，尚未建立 backend 服务返回 `NotInitialized`。
   资源注销是清理例外：`RequestUnregisterTexture` 允许 live generation 的 `Ready` /
   `RebuildPending` / `Failed`，仍拒绝活动或 finalized UI frame，并由 backend 保留 in-flight
   退休约束；不把 Failed 改回 Ready。正常 shutdown 在 GPU drain 后注销缩略图，避免二次清理失败遮住原始错误。
6. framebuffer resize 在 `Ready` / `FrameActive` 转发 resize controller；`Cold` / `Destroyed` /
   `RebuildPending` 保持 inactive/frozen no-op，`Failed` 显式返回 `InvalidState`。
7. `editor::project_manager::SurfaceRoute` 只从活动 DGUI frame/theme runtime 借用 generation-bound font
   binding；非法状态或缺失 backend 是 fatal invariant violation，不能通过空 resolver 或默认字体继续。
8. Project Manager typed intents 只有在 `FinalizeFrame()` 成功后才能提交；abort/finalize failure 必须
   丢弃 staged intents，禁止在 Draw 阶段执行真实 IO、dialog、quit 或 index mutation。
9. launch sink stack-owned、one-shot 且只由 formal route 的 workspace-transition coordinator 借用；
   product session 不得分别持有 sink 或 application control。Open/Create 在任何 project IO、index mutation
   或 scan invalidation 前必须先取得 validated transition port。正式产品请求同时拥有非空 ProjectId、
   canonical native path 和 origin；空 identity/path、非法 origin 或第二次 launch 返回显式错误，且 sink
   未接受请求时不得请求退出。path-only overload 只服务短期 source compatibility，不得回流到 formal
   Open/Create owner。
10. Manager/Workspace 是同一进程中的顺序 Application lifetime，不是 Workspace 内项目热切换；
    两个 Application 不得重叠、泄漏 singleton 或跳过 shutdown。
11. dev capture target snapshot 必须来自当前 fixture UI frame，且只能随成功 Present 的 frame marker 对外；
    snapshot 使用最终 client input coordinate，capture harness 直接使用其 center，不得再按 DPI 二次缩放；
    chrome target 还必须通过
    `WM_NCHITTEST` 返回产品实际提交的 region（minimize/close 为 client-owned，maximize 为
    `HTMAXBUTTON`），禁止回退到 manifest 手写坐标。只在特定窗口状态真实存在的 DGUI target 必须由
  manifest 显式限定 `windowStates`；不存在的 target 不得用固定坐标伪造覆盖。
12. Project Manager scan worker 不得持有 product session、controller、`EngineContext` 或 frame-local
    borrow；取消只通过 worker-owned atomic flag 协作。关闭 route 时必须请求取消，JobSystem shutdown
    负责 drain 已接收的 worker，任何取消或过期 generation 都不得提交 ProjectIndex draft。
13. Project Manager 的 window chrome mode 在同一 Application lifetime 内只有一个 resolved value；窗口创建、
    render path/controller 初始化不得各自运行平台默认策略。maximize/restore 每次交互只允许 capability
    声明的唯一 owner 执行。
14. interactive resize 只有 presentation owner 为 `ProductUi`、controller 已初始化且状态非 `Idle` 时才
    绘制；DGUI frame 无效、DPI 非法、font 缺失或产品 window scope 未关闭都必须使 finalize 显式失败并
    abort 当前 UI frame。`WindowInteractiveResizeEnd` 只进入 `AwaitingFinalPresent`，必须等最新 framebuffer
    extent 成功 Present 后才能解除 freeze，不能按事件到达或任意旧尺寸 Present 提前恢复 live UI。
15. Product UI generation 是 backend、runtime、DGUI semantic state 和 resize resources 的生命周期单元，
    不是对外暴露的装饰性数字。DPI rebuild 继续执行 drain-before-destroy；texture stale-handle identity
    由 backend registry 单独拥有且跨 rebuild 单调，generation 耗尽必须显式失败，不能由 Host 维护第二份
    无消费方的 generation 计数器。
16. `EditorRenderPath` 只把 Application-owned shutdown disposition 映射成 Workbench policy：
    `NormalExit` / `RuntimeFailure` 保持 `PersistUserState`，`StartupFailed` 使用
    `DiscardTransientState`；未知 disposition 显式失败。Workbench 不依赖 `StartupTransaction`，且
    只把相机与窗口状态写回 bootstrap settings session；`editor_settings.toml` 的唯一 commit point 是
    bootstrap coordinator 的进程级 terminal path，Manager/Workspace 切换期间不得写盘。
17. Workspace run outcome 是 closed variant：`WorkspaceUserExit` 结束 coordinator；
    `WorkspaceStartupFailed` 必须携 typed gate ID 与原始 `Error` 并回到 Manager；外层 `Err` 保持 fatal。
    direct CLI failure 不得生成虚假 recent/create recovery，连续失败不得复用上一轮 recovery。managed
    Application 成功返回时 transaction 必须已经 `Ready` 或 `Aborted`；其他状态是 invariant failure。
18. Editor startup gate IDs/text catalog 与 frozen plan 一一对应；render-path writer 必须在 factory 返回前
    耗尽且不得存入 RenderPath/Workbench。只有 Application-owned handoff writer 可以跨帧；Ready/Failed/
    Aborted 后 transaction 不再保活任何 Application、Window 或未来 startup-presentation resource。
19. 产品最小窗口尺寸与用户/accessibility scale 使用同一份 policy。Workspace 在 100% / 125% / 150%
    分别为 `960×680` / `1200×850` / `1440×1020`；Project Manager 分别为
    `760×624` / `950×780` / `1140×936`。platform framebuffer DPI 仍只由 Window 转换。scale
    transaction 在 UI generation rebuild 前更新约束，最大化窗口的 restore 不能回到容纳不下当前
    semantic UI 的旧 normal placement；普通窗口若小于新最小值则由产品事务显式扩展，不允许 surface
    以 `ToolRail` overlap 错误接管整帧，也不允许 widget 临时隐藏或重排工具动作。
20. Project Manager 的 bespoke geometry 与字体、图标、custom chrome 必须消费同一 frame user scale；
    responsive layout resolver 在 design logical units 中求解后整体投影。surface 不得查询 framebuffer
    scale 做文本吸附；physical-pixel projection 只属于 DGUI。
21. Product UI framebuffer-scale rebuild 是 event-qualified transaction：只有 primary window 的
    `WindowDisplayScaleChanged` 携带与当前 generation 不同的 scale 才能触发；用户 scale 变化仍可独立触发。
    最小化/恢复期间的 transient logical/framebuffer extent 或裸 `GetPixelDensity()` 样本不能创建新
    generation。Project Manager 在 minimized 或小于正式 minimum constraints 的过渡 extent 上仍开始并
    finalize 空 UI frame，但不解析 scale、不绘制 surface，也不执行 chrome action。

## 验证

`duct_editor.exe --pm-visual-preview`、`--pm-visual-preview-scenario <id>` 与 capture-only
`--pm-visual-preview-target <id>` 只是同一正式 surface 的 dev-only 确定性 fixture/capture 入口。
它们不拥有 palette、不携带 checked-in golden image，也不得反向定义产品布局或颜色。主题由
`EditorGraphite` token tests 锁定；视觉验收在当前正式产品 build 上人工执行并保留本次证据，不把旧截图
登记为永久 oracle。全量 CMake/CTest、include-boundary checker、UI architecture checker 和 icon-role
generator check 必须通过。

Startup 产品组合的自动证据包括：`duct_test_editor_startup_visual_spec` 3/3、
`duct_test_editor_startup_session` 18/18、`duct_test_editor_bootstrap` 22/22、Windows-only
`duct_test_editor_startup_native_product` 1/1、repo asset checker 7/7，以及真实 executable 的
`duct_test_editor_process_dpi_awareness` 1/1。opt-in `duct_test_application_startup_handoff_gpu` 在 Vulkan/D3D12
各覆盖基本 deferred handoff 与 reveal-adjacent extent drift，共 4/4；它证明 Application readiness，不替代
正式 Editor + Splash 的可见视觉、focus、黑/白帧人工门。真实 150% Project Manager 视觉门与
install/package asset staging 仍未完成，当前只宣称 repo-run Windows 产品接线；Linux presentation 保持
typed-unavailable/headless。

Multi-window 的底层 GPU/平台长期交互证据仍由 opt-in `multi_window_lab` 补充；它只依赖 engine libraries。
正式 Editor 的 `ProductUiHost` 已明确使用 `MultiViewportPolicy::Required`，并接入 Application
supplemental transaction、managed Floating Tool Window、compact Chrome、close/redock 与 placement
persistence。Project Manager 保持 Disabled。正式可见交互、错误 UX、多显示器/DPI、任务栏/owner 和
Chrome 审美仍须走 Editor 人工门；lab 证据不能替代这些产品验收。

## Lighting bake ownership

DomainSession owns LightingBake and advances it after ProjectAssets adoption and author commits.
EditorRenderPath initializes it with the live GPU runtime, renderer and viewport environment.
Its composite setup requires CaptureOutput alongside viewport, offscreen and UI output capabilities.
Capture requests join the editor's SceneWithUiComposite frame rather than a separate Scene frame.
Opening a document only establishes state; Auto Preview is session-only and defaults off. Physical
edits retain old results and show `Lighting: Out of date`; enabling Auto Preview queues memory-only preview work
after editing gestures finish. The existing command/menu placement is unchanged. Selection,
navigation, names and page changes do not invalidate physical lighting. Play uses published
author data and does not cancel capture. Cancel Bake and Auto Preview are session controls, not author edits; they remain usable in Play/Simulate. Bake and Clear keep their own ordered availability rules.
Document generation changes at successful document replacement, not when requesting an Open dialog.
Cancellation or load failure preserves the current document generation. Lighting also checks the actual
document and source Scene identity before borrowing it; closing clears those borrows. DomainSession
has a stable address and is not movable.
CommandStack's source-input sequence excludes derived-result association; the complete edit sequence
and Scene dirty/save meaning remain unchanged. SourceRevision records the captured provenance.
Relevant source identities/asset locators are checked before accepting CPU/GPU/final results.
A changed source-input sequence triggers a canonical physical-input check, not cancellation by
itself. Names and directional-light translation/scale keep active automatic work and complete
unsaved previews current. The captured SourceRevision remains the original provenance; accepting
an unrelated edit does not stamp an existing result with a newer Scene revision.

Physical freshness is separate from complete Scene provenance and concurrent-edit admission.
GI inputs include visible geometry, materials/textures, world transforms, directional lights,
active/fallback environment and volume authoring, excluding reflection probes and output refs.
Reflection inputs additionally include probe authoring and the content identity of adopted
complete GI (Preview or Final). Input resolution returns a complete result, including no GI, before adoption changes owner
state. Reuse requires the current volume author's stable identity; deletion/replacement revokes
it. An empty authored reference can retain a complete in-memory result for that same author.
Records are ordered by persistent entity identity and include asset identity plus its published
locator. `.ductbake` recipes store each stage's `inputRevision`; SourceRevision and Scene/Undo
formats keep their existing meaning. Recipes predating stage provenance keep rendering their
results but are out of date until re-baked. External linked resources retain in-session adoption.
Stage selection follows separate GI and reflection freshness. Reflection-probe edits retain the GI
checkpoint: Preview recaptures only reflections with current Preview GI; Bake recaptures only
reflections with fresh complete Final GI (in memory or published). Otherwise Bake resumes a complete GI Preview for the
same document generation and GI inputs, or starts Preview followed by Final. A manual Bake skips
stages that are already fresh. Source-asset reload events still invalidate their dependent stages even if a
published locator is reused. Only a complete accepted final tier establishes GI freshness.

FrozenLightingScene clones author data on its owner thread and leases immutable mesh, material,
texture and environment handles. Local emitters and their hierarchy remain in the clone; local
reflection and irradiance-volume components are removed to avoid feedback. The latter supplies
validated grids. Preview starts with zero E; Final reads the complete second Preview round.
Reflection starts only after the requested GI and surface stages finish. The clone shares the atlas
and receiver leases of the selected current mount. A stored atlas contributes its artifact and
input revision to reflection freshness; a session atlas contributes its revision and bake quality.
Reflection consumes the mounted surface atlas and local lights; Irradiance consumes neither.
Preview can proceed with reduced shadow coverage if a budget is exhausted. A final capture that
still has rejected lights after allocation fails before publishing and keeps the previously
published reflection asset.
Capture reuses GPU residency. Reflection filtering runs each probe × face as one shared JobSystem
job; the entire stage finishes before exposure.
The frame driver appends capture views/readbacks, checks CanSubmitPreview, and calls FinishFrame
with the actual GPU token (or nullopt on abort) before runtime EndFrame. Shutdown drains jobs,
readbacks and retired preview leases before documents, resources or renderer are destroyed.
Submission callbacks only account for GPU ownership and complete snapshot replacement. The next
CPU filtering stage is scheduled by the normal owner-thread Poll, so preparation/job submission
errors fail the bake rather than being classified as GPU submission tracking failures.
Health-preserving capture/readback graph errors mark the bake Failed and request an unsubmitted
frame abort through the existing application recovery channel.
Complete-preview uploads use a residency transaction separate from author geometry/material uploads.
Forward diagnostics report a preview upload failure only after rollback succeeds, scoped to the current
frame. Editor uses that fact to fail the bake and abort the unsubmitted frame; device loss or cleanup
errors retain the terminal policy. Ordinary scene failures are not relabelled as bake failures. Bake cleanup participates in the
same aggregate as UI/scene/lifecycle cleanup; one cleanup failure does not skip the others.

Preview and Auto Preview never publish, including already associated results. Preview is usable
without saving or registering a Scene; Play/Simulate and active work disable it with the existing
availability reasons. Bake alone records save intent and prepares the selected stages' `.ductbake` identities in memory. ProjectAssets submits one
background WriteSession for recipes, sidecars, cubes and index. The operation's terminal receipt
must prove committed artifacts and their runtime adoption revision before one `Bake Lighting`
association edit; existing registration alone is not completion. Catalog failure becomes Failed,
retains the complete preview and files already committed, and requires an explicit retry.
Target discovery uses adopted recipe ownership, current authored associations and the current
Scene's lighting directory, not a strict parse of every recipe in the project. It reconciles
committed recipes and sidecar identities on disk even when catalog adoption failed, so an explicit
Bake retry keeps the same AssetId and path without a separate Refresh. Selected recipes still
require valid schema, ownership and sidecar identity; WriteSession rechecks concurrent changes.
An unrelated damaged recipe retains its catalog-row diagnostic without blocking this Scene.
Reference scanning remains fail-closed when a damaged recipe's references cannot be established.
Association waits for any newly started Inspector gesture, retaining the receipt and Saving state;
freshness is checked again after the gesture. An update requiring no reference edit can complete
without waiting for an unrelated gesture. Cancellation or changed inputs cannot attach old results.
Persistent Bake admission and target preparation use ProjectAssets' same adopted native-Scene
lookup. Pending Scene registration queues accepted work before capture; registration failure keeps
its root error. An external or unidentified Scene must be saved in the project before publishing.
This admission does not restrict unassociated, memory-only automatic previews.
Writable targets belong to source Scene + component kind + entity identity, independently of
inherited references.
Save As keeps the historical result until a new Scene-owned target is published and associated;
it never rewrites the original Scene's recipe. Display names do not form output filenames.
Cancel targets only this operation. Before publication begins it leaves no recipe; after commit
it suppresses association without pretending that committed files were rolled back.
Snapshot and registered resource share one immutable cube descriptor. Workers retain those data
handles and frozen source locators, not mutable world/registry references or copied pixel arrays.
The association command refreshes published reflection leases through DocumentController on Apply
and Revert, so newly linked, reopened and redone references resolve on the real renderer path.
Association Undo/Redo does not invalidate capture; Undo keeps the files. Cancel/close/project switch
clear save intent. Source edits preserve it for the newest request. Failures retain complete previews
and wait for a new edit or explicit retry; scenes without any valid author probes/volumes issue no capture request. Invalid GI cores still
participate in placement and outer Sky, but not transport.

The approved UI is documented in `docs/reference/editor-ui/scene-tool-panels.md`. Reflection is a
normal reflected/persisted field, excluded by the Inspector projector as a bake-owned reference;
HiddenBlocksReadAndWrite remains unchanged. Formal UI/GPU/manual acceptance is tracked separately
in `build/verification/r3-indirect-lighting/editor-reflection-probes/verification.md`.

Irradiance work shares this same LightingBake owner, Snapshot/ResourceLease, Forward whole-upload
transaction and ProjectAssets/WriteSession publication/adoption receipt. A volume runs preview
32²/2 rounds followed by one final 64² round, seeded with the complete Preview GPU atlas.
Preview alone performs two 16² core relocation captures and two outer relocation captures
(24 faces/frame), classifies the actual quantized positions and captures outer Sky once at 64².
Final reuses offsets, validity and outer Sky; it performs no relocation or solid classification.
Transport skips invalid core probes; their tiles stay at canonical zero RGB/geometry, E alpha=1,
metadata retains the offset and valid=0. Runtime queries reject validity before reading their
lighting. The first round of each tier generates geometry; Preview's second round reuses it.
The capture budget is 18 faces/frame for Preview and 12 for Final, with three in-flight
batches, 32-byte per-probe statistics and no per-probe waits. Only complete rounds replace input.
LightingBake retains a complete Preview's frozen scene, offsets/validity and GPU snapshot as the
resumable checkpoint. Cancel Final restores it while current. GI input changes, document or
project replacement, Clear and shutdown release it. Bake during Preview upgrades the active request;
during Preview reflections it retires those captures before selecting the remaining stages.
Every request freezes current reflection-probe authoring even when GI data is reused.
Before any capture, merged energy/geometry/metadata dimensions must fit
min(device.maxTexture2DDimension, 16384). Errors identify the atlas, dimensions and limit.
Published-set residency validates against the active device's limit before texture allocation.

Only completed tiers become offered snapshots. The final GI tier is accepted before reflection
capture starts for Bake; Preview reflections instead consume completed Preview GI. Only explicit
Bake saves a complete Final set through one write/adoption and one association edit.
There is no separate GI preview publisher. GI-only scenes can bake and publish without reflection
cubes. Clear Baked clears both kinds in the same undo edit, preserves files and does not change
the source-input sequence. DocumentController leases both baked resource kinds on apply/revert
and document loading. The same document lease loads authored EnvironmentComponent references
before scene extraction and releases them on scene replacement. Scene reference inspection includes
both baked component reference fields.

Bake/Preview availability accepts reflection probes or a validated set of at most 32 volumes,
rejecting invalid or oversized individual grids. CommandAvailability owns its reason text; menu trees retain
those dynamic reasons through projection and tree moves. The single Lighting status reports GI
Preview bounce progress, Final `Irradiance N/M` without placement/bounce text, then Reflections.
Result status ranks Not baked > Out of date > Preview > Not saved > Baked; Not saved means
unpublished Final, while Preview also covers preview-quality reflections. Volume creation,
custom Inspector rows and Show remain separate integration steps. Author views consume the complete
offered GI snapshot; Play consumes published references through the same RenderSceneSource as reflections.
