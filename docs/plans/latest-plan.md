最终架构
```mermaid
flowchart TD
    R["EditorRenderPath<br/>窗口、GPU、Frame 生命周期"] --> C["Editor Product Controller<br/>唯一产品 UI 总控"]
    C --> D["EditorDomainSession<br/>文档、场景、选择、命令、工具、相机"]
    C --> U["EditorProductUiState<br/>Host、Workspace、Pane、折叠、滚动、筛选"]
    C --> K["DguiDockRuntime<br/>真实 Dock 节点、分割几何、Native Blob"]
    C --> W["EditorWindowHostRuntime<br/>主窗口、Workspace 窗口、Tool 窗口"]
    C --> Q["Finalized Action Queue<br/>收集 → Finalize → 提交或整帧回滚"]
    C --> S["无状态 Pane Surfaces"]
```



不用为了名字马上再造一个空壳 EditorProductController。最小正确做法是先让现有 EditorWorkbench 直接承担这个职责，替换它内部的旧 Shell。最终只能有一个 composition root，不能同时保留 Workbench、新 Controller、Preview 三套 owner。
状态放在哪里
内容	唯一 owner
SceneWorld、文档、dirty、selection、command stack、tool、camera	EditorDomainSession
Workspace/Pane 实例、open 状态、active tab、return anchor	产品 UI 状态
Hierarchy filter/展开、Inspector fold/scroll、Asset 当前目录	每个 Pane instance 的 UI state
Dock node、split ratio、tab geometry、native layout blob	DguiDockRuntime
OS Window、DPI、focus、presentation target、GPU retirement	Application/backend
Host 类型、Pane/Workspace 属于哪个窗口、关闭事务	EditorWindowHostRuntime + 产品 reducer
文件保存、导入、native dialog、窗口创建销毁	Finalize 后的 action/effect executor
Surface	只画、只返回 intent，绝不持有业务状态


正式状态应按 PaneInstanceId 保存 typed state，不允许用一个顶层大对象装四个页面的全部状态；以后同一种 Pane 开两个实例也不会撞状态。
第一批先接什么
第一批只做“正式 Scene 纵向切换”，但结束后必须是肉眼可见的：正常启动 Editor，直接进入唯一的正式产品 UI 路径。
必须同时接通：
Scene Viewport
使用真实 viewport texture、camera、当前帧 pane content rect。

Hierarchy
从真实 SceneWorld 投影，选择写回正式 EditorSelection。

Inspector
从真实 reflection 投影，修改走 command stack、dirty、undo/redo。

Toolbox / Context Deck
连接正式 EditorToolManager，折叠只修改 Pane UI state。

Asset Browser
第一版只接现有只读项目目录 catalog。Import/New Folder 等能力保持 disabled，不能伪装完成。

Output Log
接真实 recent-log snapshot。

Console
明确显示 unavailable。现在没有正式 Console service，绝不能塞 Preview transcript。

Materials、Animation、Profiler 的四个顶层 tab视觉和选中样式全部保留，但真实服务不存在时显示明确 unavailable，不接任何 Preview fixture。
Hierarchy 的 Create/Reparent 已有命令地基；Delete 仍缺完整子树事务。Inspector 当前先接已支持的 trivial reflected properties。功能没实现就 disabled，不造假。
颜色和选中必须分语义
这里绝不能再有一个全局 selectedColor 到处乱套。
顶部 Scene / Materials / Animation / Profiler：保持现在的橙色选中，现有实现不改视觉，只把固定数组换成 runtime workspace model。[editor_global_toolbar_surface.cpp (line 288)](D:/Projects/Duct-Engine-worktrees/editor-ui-preview/engine/ui/editor_surfaces/editor_global_toolbar_surface.cpp:288)
Dock Pane tag：石灰色 active，背景 bar 比 tag 深。
Hierarchy row：石灰色选中；橙色只做既定的细强调。
Tool active：独立的工具状态样式。
眼睛关闭：整行文字、图标、辅助操作一起变暗；这是 visibility 状态，不是 selection 状态。
警告、错误、运行状态：各用自己的语义颜色。
这样不会再发生“改 tag 顺手把上面四个 tab 也改了”。
背景 bar 属于 Dock Host，tag 属于 Pane。拖 Pane 时只移动 Pane，绝不能把整条背景带走。
闪退必须从帧事务上解决
现在正式路径有一个结构性问题：EndEditorFrame() 发生在 uiHost->FinalizeFrame() 之前。[editor_render_path.cpp (line 856)](D:/Projects/Duct-Engine-worktrees/editor-ui-preview/editor-app/app/render/editor_render_path.cpp:856) [editor_render_path.cpp (line 906)](D:/Projects/Duct-Engine-worktrees/editor-ui-preview/editor-app/app/render/editor_render_path.cpp:906)
正确顺序应改成：
BeginFrame
  -> 捕获 owning snapshot
  -> 绘制全部 Host/Pane
  -> 只收集 intents/effects
  -> 关闭全部 DGUI scopes
  -> UI Host Finalize 成功
  -> 原子提交 UI state、domain commands、host effects
任何一步失败：
Discard staged actions
-> Abort domain frame
-> Abort UI frame
-> 保留上一帧完整状态
折叠、切 tab、关闭 Pane、detach、创建窗口、销毁窗口，都不允许在绘制过程中直接改 live 容器。这才是解决“什么操作都可能闪退”的根，而不是继续给每个按钮补空指针判断。
Multiple Windows 怎么做
先明确：第一版是“一个 Editor Session，多个 Window Host”，不是两个互相独立的项目 Editor。
接入顺序：
Primary Host
先把正式 Scene 在主窗口跑稳。

Tool Host
拖出 Hierarchy、Inspector、Viewport 等 Pane，创建受管辅助窗口。

Workspace Host
拖出整个 Scene/Materials workspace，带走完整 Workspace tab 和 dock tree。

已有正确底层路径：
DGUI 创建 typed auxiliary host scope。[dgui_auxiliary_host_window.h (line 19)](D:/Projects/Duct-Engine-worktrees/editor-ui-preview/engine/ui/dgui/dgui_auxiliary_host_window.h:19)
EditorWindowHostRuntime 负责 custom chrome、close transaction 和平台 bridge。[editor_window_host_runtime.h (line 60)](D:/Projects/Duct-Engine-worktrees/editor-ui-preview/editor-app/app/workspace/editor_window_host_runtime.h:60)
Backend/Application 负责真实窗口、swapchain/presentation、DPI、retirement。
Pane detach 状态机必须是：
Docked
-> 观察到 Raw Floating
-> 准备 Tool Host
-> 平台窗口和 Dock Root 创建成功
-> 提交 Pane 所有权迁移
-> 清理原 Dock 节点
目标窗口没成功前，源 Pane绝不能移除。
关闭窗口则是：
Close requested
-> Return/Hide Pane 或 Workspace
-> 产品状态提交成功
-> Host 停止绘制
-> Backend 释放 target
-> GPU retirement 完成
-> 销毁 native Window
按你前面定的视觉，单 Pane Tool Window 只显示一条深色圆角 chrome：名称加关闭按钮，不再重复一条 panel tag。名称区域可以作为 Pane 拖回 handle，剩余空白 caption 才移动 OS 窗口。多个 Pane 合入同一 Tool Host 时，才在 chrome 下出现 Pane tabs。
我建议的实施批次
第一批：正式 Scene 切换
一个产品 owner、事务队列、主窗口 dock、真实 Viewport/Hierarchy/Inspector/Toolbox、Asset/Output、布局恢复；删掉默认路径上的旧 Shell。

第二批：Tool Windows
Pane detach/redock/close、单 Pane chrome、窗口持久化、反复操作不闪退。

第三批：Workspace Windows
顶部 workspace tab detach、多个 workspace 合并、Return to Main、空 Primary 恢复。

第四批：补真实功能
Console service、Asset Database 操作、Material document、Animation document、Profiler capture。每个功能由自己的 subsystem 提供数据和命令，UI 只消费。

下一批最合理的边界就是第一批。完成门不是“类写好了”，而是正常打开正式 Editor 就能看到当前 Scene UI，并完成：
Hierarchy 选择
-> Inspector 显示
-> 修改属性
-> SceneWorld 改变
-> dirty
-> undo/redo
-> 保存
