# Batch P1 — 编辑器 Profiler 产品规格

状态：设计已定，阶段 0（HTML 原型）待执行。上级计划：[rendering-sample-scenes-plan](rendering-sample-scenes-plan.md) P1。
布局参考 Unreal Insights 的 Timing Insights（Frames / Timing / Timers / 详情四区），视觉与控件一律用 Duct。

## 1. 目标

在编辑器内回答三个问题：这一帧慢在 CPU 还是 GPU；慢在哪个 pass / scope；编辑器自身占了多少。
数据只描述本进程。编辑器 Play 与独立 runtime 的差异靠「Owner」分组和模式标记呈现，不另做第二套 Profiler。

## 2. 阶段与门禁

| 阶段 | 内容 | 门禁 |
|---|---|---|
| 0 | 单文件 HTML 原型，假数据，覆盖本文全部布局、交互、状态 | 用户与评审共同视觉验收，通过前不进引擎 |
| 1（P1a） | 引擎数据：帧记录、CPU work/wait、GPU pass 起止与 Owner、时钟校准；编辑器 Profiler 页与 Stats Overlay 复刻原型 | 产品入口实测 + 与原型逐项对照截图 |
| 2（P1b） | CPU scope 记录（主线程 + job worker），点亮 Timeline 的 CPU 子轨与 CPU Hotspots（仅 Flat，不做 Call tree） | 同上 |

阶段 1 完成时 CPU 轨只有 `Frame` / `Wait` 两段，CPU Hotspots 页签不显示（不是禁用态，是不存在）。
阶段 0 原型按阶段 2 的完整形态做，用户一次看全。

## 3. 不做

- 保存 / 打开 capture、导出 CSV、远程连接其他进程、Record 按钮、Channels / Target 选择。
- Draws、Dispatches、Render size 等没有数据源的字段。
- 内存、网络、资源加载轨道。
- runtime-app 的 Stats Overlay（另排批次；本批 engine 侧数据接口须让 runtime-app 可直接消费）。

## 4. 数据口径

所有时间单位 ms，读数显示两位小数；< 0.01 显示 `<0.01`。坐标刻度用能区分相邻刻度的最少小数位（`0 ms`、`2 ms`、`0.5 ms`）。

| 量 | 定义 | 来源 |
|---|---|---|
| Frame interval | 相邻两次帧开始的单调时钟差 | Application 帧边界 |
| CPU wait | 本帧内阻塞调用的耗时之和：`BeginPresentationBatch`（fence / acquire / 帧槽等待）+ `SubmitAndPresent` | 帧事务计时 |
| CPU work | interval − wait | 派生 |
| GPU frame | 本帧首末 timestamp 差 | `GpuFrameTiming.frameGpuNs` |
| GPU pass | 每 pass 起止 timestamp | `GpuFrameTimer`，需补起点（现只公开时长） |
| Unattributed | GPU frame − pass 合计 | 现有字段 |
| Owner | `Scene` / `Editor`；GPU pass 注册时声明，CPU scope 定义时声明（阶段 2） | 新增；不按名字猜 |
| Resolution | 本帧场景渲染目标尺寸（viewport 像素） | 编辑器 |
| Mode | `Edit` / `Play` / `Simulate`，本帧开始时的 `PlayMode` | 编辑器 |

- wait 不是单一切点，而是对已知阻塞调用计时后求和；它们内部若含非等待工作（录制、分配）须在设计说明中列出；
  不含显著非等待工作就按此定义。只有确实无法单独计时时才回退：只记录 interval，
  CPU work 列显示 `—`，不得用 interval 冒充 work。
- GPU 结果延迟回读。每条帧记录以 `frameSerial` 为键，GPU 部分晚到后填入同一条记录；
  未回读的帧 GPU 字段为空，不填 0、不插值。
- 瓶颈判定（每帧）：`busy = max(work, gpu)`；`busy < 0.8 × interval` → `Present`；否则较大方为 `CPU` 或 `GPU`。
  GPU 缺失时判定为空。
- 历史为有界环形缓冲，容量 1000 帧；Mode 变化时清空，避免两种模式混入同一统计。
  Paused 时 Mode 变化：冻结的快照保留到 Resume，Resume 时才换成新缓冲。Resolution 变化不清空（拖动 Splitter
  会连续触发），只在工具条显示当前值。
- 不是每帧都有的 pass / scope（如缩略图生成）：`Avg`/`P50`/`P99`/`Max` 只在它出现的实例上算；
  `Share` = 范围内它的总时长 ÷ 范围内 GPU frame 总时长；Details 的 `Frames` 值为出现帧数 / 范围帧数（`12 / 360`）。
- 统计（均值 / P50 / P99 / 最大）只在「当前范围」上算：选中一帧即该帧，框选即框选范围，
  无选择即可见窗口全部帧。

### 4.1 GPU pass 身份与显示名

完整注册名与可读显示名分别承担身份和展示职责：

- `name` 保持现有完整注册名，如 `scene_color/editor.viewport.0`。GPU 统计分组、Timeline 行集合、
  选择联动和 Details 实例导航都以它为身份；不同注册名即使显示名相同也不得合并。
  不改注册名、RHI 调试标记、现有 CSV 的名称列及 benchmark 的按名消费行为。
- `displayName` 是注册处显式提供的展示元数据，使用下表的英文名称。Hotspots 的 `Pass` 列、Timeline 的 GPU pass
  行名及事件条、Details 主标题共用同一显示名，不各自维护转换表；CPU scope 名称与身份规则不变。
- 输出用途由创建 view / output 的调用方声明，沿现有 view 数据传到 pass 注册点；注册点组合最终显示名。
  主场景输出不加重复的 `editor.viewport.0` 后缀；缩略图预览使用 `Thumbnail · ` 限定词。
  不通过拆 `/`、删前后缀、替换 `_` / `.` 或匹配名字前缀推断用途，Forward / PostChain 不判断编辑器专有 ID。
  ImGui 的窗口索引与场景 `OutputId` 是不同身份，不把 `imgui.viewport.render.0` 当成 `editor.viewport.0`。
- 行名、条内文字和主标题沿用各自现有字号与省略规则；已提供显示名且无重名时，完整注册名只在 §7 指定的 tooltip 标题中呈现。
  不新增名称切换开关、列、Tag、Details 键值行或解释文字。
- 若整个历史缓冲中不同注册名的最终显示名相同，仅该重名组统一显示 `显示名 · 完整注册名`，
  保证行和事件可区分；判断范围与 §5.3 行集合一致，不随选帧、框选或缩放变化。不按出现顺序临时编号。
  暂停或选中冻结时使用既有显示快照，不因后台继续采集而改变冻结视图里的名称。
- 搜索同时匹配显示名与完整注册名，仍限当前显示帧、忽略大小写；同一事件匹配两者时只计一个命中。
  按名称排序时比较显示名，同名以完整注册名确定顺序；按耗时排序及所有数值口径不变。

当前产品路径的显示词汇如下。`N` / `index` 是注册名模式，不表示 Profiler 增加视图或渲染目标：

| 完整注册名或模式 | 显示名 |
|---|---|
| `scene_color/editor.viewport.N` | `Scene color` |
| `scene_transparent/editor.viewport.N` | `Transparent` |
| `tonemap/editor.viewport.N` | `Tonemap` |
| `indexed_object_mask/editor.viewport.N` | `Object mask` |
| `analytic_grid_overlay/editor.viewport.N` | `Grid overlay` |
| `editor_selection_outline/editor.viewport.N` | `Selection outline` |
| `scene_color/editor.thumbnail.preview` | `Thumbnail · Scene color` |
| `scene_transparent/editor.thumbnail.preview` | `Thumbnail · Transparent` |
| `tonemap/editor.thumbnail.preview` | `Thumbnail · Tonemap` |
| `editor_thumbnail_upload` | `Thumbnail upload` |
| `editor_thumbnail_render` | `Thumbnail render` |
| `imgui.viewport.render.<index>` | `Editor UI` |

此表只规定名称，不改变 pass 的执行条件、Owner、数量或计时。其他合法 pass 未提供展示元数据时，
在注册边界一次性取完整注册名作为显示名，后续原样透传；不导致渲染失败，不增加状态提示。
上表产品注册点必须显式声明显示名，不能依赖此缺省规则；新增产品显示词汇先补本合同。

## 5. 布局

`WorkspacePage::Profiler` 是一套「实时画面 + 性能数据」的工作区布局，替换现有 unavailable 占位。
页签保留；切到此页画面不消失，Play 会话不暂停。

```
┌──────────────────────── 工具条 32 ────────────────────────┐
├───────────────────────────────┬───────────────────────────┤
│                               │ Hotspots                  │
│ Viewport                      ├───────────────────────────┤
│                               │ Details                   │
├───────────────────────────────┴───────────────────────────┤
│ Frames                                                    │
├───────────────────────────────────────────────────────────┤
│ Timeline                                                  │
└───────────────────────────────────────────────────────────┘
```

区间全部用 Workspace 产品 Splitter，可拖动；本批不持久化，每次启动回到默认尺寸。

| 区 | 默认尺寸 | 最小 | 内容 |
|---|---|---|---|
| 工具条 | 高 32 | 固定 | 见 §5.1，通栏 |
| 上半区 | 高 ≈52% | 240 | 左 Viewport，右侧栏 |
| Viewport | 宽 = 上半区 − 右侧栏 | 宽 320 | 见 §5.6 |
| 右侧栏 | 宽 420 | 320 | 上 Hotspots（≈60%），下 Details（≈40%），中间横向 Splitter；Hotspots 最小高 120，Details 最小高 96 |
| Frames | 高 132 | 96 | 帧柱状图 + 选中帧读数行，通栏 |
| Timeline | 剩余高度 | 160 | 左侧轨道树 + 右侧时间轴，通栏 |

Frames 与 Timeline 通栏，因为两者都是横向时间数据。底部不设状态栏以外的额外条；编辑器全局状态栏照常。尺寸为 logical px，随 UI Scale 缩放；字体用 `Body`（11）为表格与轨道正文、
Frames / Timeline 标题采用标准 PanelHeader 的 `PanelTitle`（12），Details 标题保留 `PanelTitleStrong`（12）；
`Annotation`（10）为刻度与次要读数、`Mono`（13）不用于本页。
数字用 Inter 的等宽数字（tabular figures），若字体管线不支持则报告，不换字体。
本页用到的字符（`–` `—` `·` `×`）必须在已加载字形范围内；`DefaultLatin` 覆盖补上 General Punctuation
（U+2010–U+2027），Inter 自带这些字形。界面上不得出现 `?` 替代字符。

分区底色沿用 Scene 工作区的语义分工，只引用现有主题角色，不修改全局色板：

| 区域 | 底色 |
|---|---|
| 工作区底板、分隔槽、Hotspots 页签条空白 | SurfaceCanvas `#141414` |
| Frames 绘图区、Timeline 右侧时间画布及标尺 | SurfaceCanvas `#141414` |
| Timeline 左侧轨道列、Hotspots 列表与固定小计 | SurfacePreview `#1A1A1A` |
| Details 内容区 | SurfacePanel `#202020` |
| Frames / Timeline 标题操作行、Hotspots 表头 | SurfaceToolbar `#1C1C1C` |
| 顶部 Pause / 读数工具条、Frames 读数行 | SurfaceMetadata `#181818` |

布局、字号、数据颜色与交互反馈保持各节规定；不增加逐行交替底色或轨道头独立底色。

外壳与边缘按整个 Scene 工作区的标准控件组合：

- 顶部工具条使用 `Toolbar::Context`；Frames / Timeline 标题分别高 24 / 28，使用 `PanelHeader::Workspace`，
  标题、10 px 左内缩、4 px 圆角及向下淡出的 4 px HeaderDropShadow 均由既有 recipe 拥有，不另画一套标题外壳。
  标题内的图例、帧导航、搜索和筛选仍由本页组合，不增加按钮、图标或可停靠 Pane。
- Timeline 标题下仅保留标准 HeaderDropShadow，不另画全宽 Divider；其他接缝同样不叠加常驻明边或重复描边。
- GPU 页签使用 Pane Tab 的实际主题度量（基准高 19、宽按正文加两侧 padding），表头紧接页签下沿。
- 分隔槽静止不画反馈线；悬停时为 1 px BorderStrong，拖动时为 2 px Accent，沿用 Scene 的 Workspace Splitter。
- 图表分隔线、预算线、选择竖线和事件边框统一按 1 logical px 经 UI Scale 缩放，再投影为整数 framebuffer 像素厚度，
  线条位置与描边外框对齐 framebuffer 像素网格；不混用默认宽度 1 和未经统一换算的缩放宽度。
- GPU 折叠箭头使用已登记的 Chevron 图标，不手画折线；事件颜色、悬停与选中语义保持原规定。

### 5.1 工具条

从左到右：

1. **Pause / Resume** 按钮，高 22，图标 14 + 文字（暂停 / 播放图标必须可见）。运行时为中性按钮 `Pause`；
   暂停时为 Accent 实心填充的 `Resume`，文字与图标用 SurfaceChrome `#121212`（深色，保证对比度）。
   不用 Error 红色。用控件目录已有的工具条按钮种类，不为本页新增 ButtonKind。采集照常进行，视图冻结在暂停时刻的缓冲快照上。
2. 弹性空白。
3. **只读读数**（右对齐，`Annotation`，TextSecondary，无边框、无底色、不可点击）：`Edit · Vulkan · 1000 frames`。
   - Mode：`Edit` / `Play` / `Simulate`，告诉用户当前数据属于哪个模式（切换模式会清空历史）。
   - Backend：当前渲染后端。
   - 帧计数：缓冲中的帧数；暂停时前缀 `Paused · `。
   - 分辨率不在工具条显示：viewport 角落已有现成的尺寸读数，不重复。

不放 Record、Target、Channels、Capture、保存、打开。

### 5.2 Frames 区

- 区标题行（高 24）：左 `Frames`（标准 PanelHeader）；右侧图例三项：CPU work、GPU frame、`16.67 ms` 预算线。
  图例只有色块 + 名称，不加说明句。
- 柱状图：每帧一组两根细柱，左 CPU work、右 GPU frame；柱宽随缩放，最小 1 px，组间距 1 px。
  - 每帧可分到的宽度不足 3 px 时改为按像素合桶：每 2 px 一桶，左 1 px CPU、右 1 px GPU，无间距；
    桶内各取最大值，超预算标记也按桶最大值。不画亚像素柱，不做抗锯齿混色。
  - 点击、框选、悬停仍按指针 x 映射到具体帧，不按桶。
  - CPU work 颜色：TextSecondary `#A8A8A8`；GPU：Info `#3B82C4`。只有这两种数据色，不用青、绿。
  - 超过预算的柱顶部 2 px 改为 Warning `#F9C74F`。
  - 预算线：Warning，1 px 虚线 4/3。预算值固定 16.67 ms，本批不提供设置。
  - 纵轴档位固定 16.67 / 33.33 / 66.67 / 133.33 ms（最小档即预算，保证预算线始终可见），取能装下可见范围最大值的最小档；左侧 32 px 刻度栏，
    只标 `0`、预算、顶档三个值，`Annotation`，TextDisabled。
  - 横轴：帧序号刻度，按可见范围自动取 10/50/100/500 的整数倍，`Annotation`，TextDisabled。
  - 当前选中帧：1 px Accent 竖线贯穿图高，横轴刻度处显示该帧序号，Accent 色。
  - 框选范围：SurfaceSelected `#33383F` α160 覆盖。
  - Timeline 当前可见时间段：1 px BorderStrong 矩形框住对应的柱，随 Timeline 平移缩放实时移动；不填充。
  - 未回读 GPU 的帧只画 CPU 柱。
- 选中帧读数行（高 24，顶部 1 px Divider）：用 `|` 分隔的若干项，项名 TextSecondary、数值 TextPrimary：
  `Frame 1482 | Interval 18.40 ms | CPU work 5.12 ms | GPU 12.60 ms | Bound GPU`。
  `Bound` 值为 CPU/GPU 时用 Accent，Present 用 TextPrimary。无选择时显示最新已回读帧，项 `Frame` 后不加任何标注。
  框选范围时改为 `Frames 1400–1480 | Avg interval … | Avg CPU work … | Avg GPU … | P99 GPU …`。

### 5.3 Timeline 区

- 区标题行（高 28）：左 `Timeline`，其后 ‹ › 两个图标按钮（上一帧 / 下一帧，到缓冲两端时禁用）和当前帧号
  `Frame 1482`（TextSecondary）；右侧依次为搜索框和轨道过滤下拉（宽 120，选项 `All tracks` / `CPU` / `GPU`，
  用控件目录「下拉选择框」）。标题行下方仅用标准 HeaderDropShadow 分隔，不另画全宽 Divider。
- 搜索框宽 220，占位文字 `Search`。搜索只在 Timeline 当前显示的帧内匹配事件名（不区分大小写）；
  GPU 按 §4.1 同时匹配显示名与完整注册名，CPU 按 scope 名匹配。
  输入后自动选中第一个命中，框内右侧始终显示 `当前/总数`（如 `1/3`，Annotation，TextSecondary）和 ‹ › 图标按钮；
  无命中显示 `0/0` 且 ‹ › 禁用。不单独显示总数，不显示其他文字。
- 左侧轨道树，固定宽 180，可通过竖向 Splitter 调到 140–320。右侧时间轴。
- 时间标尺（高 20）：选中帧的 CPU 帧开始 = `0 ms`，刻度自动取 0.1/0.5/1/2/5/10 ms 整数倍，`Annotation`。
  时间轴是连续的：可平移到相邻帧，前一帧刻度为负值（`-4 ms`）。帧边界画 1 px Divider 虚线 2/4 贯穿所有轨道，
  选中帧以外的事件照常绘制、照常可点击。不用绝对时钟值作刻度。
- 轨道（阶段 0 原型全部画出，阶段 1 只有标 ★ 的）：
  - `CPU Main` ★：深度 0 为 `Frame` 整段，其上叠画两段 `Wait`（Begin batch、Submit/Present 各一段，
    按实际偏移绘制，Wait 样式盖住 Frame 对应部分）；`Frame` 条内耗时与 tooltip `Duration` 显示 CPU work，
    不显示 interval。阶段 2 起 Frame 下按 scope 嵌套展开。
  - `CPU Worker N`：每个 job worker 一条，阶段 2。
  - `GPU Graphics` ★：首行 `GPU frame` 整段，其下每 pass 一段；pass 按开始时间错行排列，不重叠。
- 行高 18，事件条高 16，圆角 2。轨道之间 1 px Divider。
- CPU 线程是一条轨道，不是树节点：轨道高度 = 泳道数 × 18，线程名（TextPrimary）放在第一条泳道那一行。
  嵌套深度即泳道：深度 0（`Frame` / `Wait`）在第一条，子 scope 依次向下，总是全部画出。
- 左侧轨道列用 SurfacePreview，右侧时间轴及标尺用 SurfaceCanvas；不给任何轨道头加独立填充、悬停态或选中态，轨道之间只靠 1 px Divider 分隔。
  名称下方的空白就是空白，不画子行、分隔线、缩进，不出现 scope 名。
- CPU 轨道没有展开 / 折叠，不画箭头，不可点击；名称左侧留出与 GPU 箭头同宽的空位，保持各轨道名称对齐。
- `GPU Graphics` 轨道头只有箭头 + 名称那一行可点击；箭头平时 TextSecondary，悬停时变 TextPrimary，
  不加任何底色。
- `GPU Graphics` 是带子行的树：头行 `GPU Graphics` 即 `GPU frame` 整段所在行；展开后每个 pass 一行，
  行名为 §4.1 显示名（缩进 12 px，TextSecondary），折叠后所有 pass 压到头行下方一条泳道。
- 默认：`GPU Graphics` 展开。
- 行集合（结构）与统计范围无关，取整个历史缓冲：CPU 泳道数取缓冲内该线程的最大深度；GPU pass 行取缓冲内
  出现过的 pass 并集，按平均开始时间排序。选帧、框选、Frames 缩放平移都不改变行集合；
  只在缓冲淘汰或清空（Mode 切换）时变化。本帧没有的 pass 保留空行。
- 事件条颜色按 Owner，而不是按耗时彩虹：
  - Scene：SurfaceSelected `#33383F` 填充，边框 Info α180。
  - Editor：SurfaceRaisedHover `#343434` 填充，边框 BorderStrong。
  - Wait：Divider `#323232` 填充，无边框，文字 TextDisabled。
  - 汇总段没有 Owner：GPU frame 整段 Info α90 填充；CPU `Frame` 段 SurfaceRaised `#262626` 填充、边框 Border。
  - 选中事件：边框 1 px Accent，填充不变。
  - 搜索命中：边框 1 px AccentHovered；未命中事件整体 α 降到 0.35。
- 事件条最小绘制宽度 2 px，悬停 / 点击命中区最小 6 px（以事件中心为准），保证极短 pass 可悬停、可选中。
- GPU pass 行名可单击：等同在 Hotspots 单击该 pass 行。pass 子行悬停用 SurfaceRaised 底色，
  选中用 SurfaceSelected 底色，文字 TextPrimary，不加左侧 Accent 竖条；此反馈仅用于 pass 子行，
  CPU 线程头与 GPU Graphics 头仍按上述规则无底色。
- 条内文字：`名称 3.20 ms`，名称 TextPrimary、耗时 TextSecondary，`Body`，左内缩 6 px。宽度不够时先去掉耗时，
  再对名称加省略号；宽度 < 24 px 时不画文字。不得无省略号硬截断。
- CPU 与 GPU 之间 1 px Divider 分隔。GPU 时间已校准到 CPU 时钟（§11）；校准不可用时 GPU 轨以 GPU frame 起点
  对齐到 CPU work 起点，并在 GPU 轨头名称后显示 Warning 色 `!` 图标，悬停 tooltip 标题 `Clock not calibrated`。
  这是本页唯一允许的状态图标。

### 5.4 右侧栏：Hotspots

- 页签 `GPU` / `CPU`，Pane Tab 样式；阶段 1 只有 `GPU`，页签条仍保留以便阶段 2 加入。
- `CPU` 页签（阶段 2）只有平铺表：按 scope 名 + 线程合并，不做调用树，没有 Flat / Tree 切换。
- 统计范围按 §4「当前范围」。表头右侧显示范围摘要 `Frame 1482` 或 `Frames 1400–1480 (81)`，`Annotation`，TextSecondary。
- GPU 列：`Pass` | `Owner` | `Avg` | `P99` | `Max` | `Share`。CPU 列（阶段 2）：`Scope` | `Thread` | `Incl avg` | `Excl avg` | `Max` | `Calls`。
  `Incl` 含子 scope，`Excl` 扣除直接子 scope；两者都是「每次调用」均值。默认按 `Excl avg` 降序。
- `Pass` 单元格用 §4.1 显示名；行身份仍为完整注册名，悬停名称单元格显示 §7 的完整注册名 tooltip。
- 行高 22，交替行不着色；悬停 SurfaceRaised，选中 SurfaceSelected + 左侧 2 px Accent 竖条。
- 数值列右对齐；`Share` 列显示百分比数字，不画条形图。
- 表内时间只写数字（`5.00`），不带 `ms`；`Share` 带 `%`。列间距至少 12 px，表头与表头右侧范围摘要都不得省略或贴边，
  右内缩 8 px。侧栏最小宽度下宽度不足时只缩 `Pass` / `Scope` 列（名称加省略号）。
- pass / scope 行区域独立纵向滚动，可滚动时显示控件目录的滚动条；行高始终 22，不得为塞下固定行而压缩；表头与底部 `Unattributed` / 小计行固定。行放不下时必须可滚动到，
  不得被固定行遮住；行少时固定行紧跟最后一行，不留空白。
- 末尾固定一行 `Unattributed`，TextSecondary，不参与排序，不可选中。
- `Owner` 小计：表底固定两行 `Scene total`、`Editor total`，上方 1 px Divider；同样不参与排序。
  小计表示每帧 Owner 负载，单行仍是每次出现 / 调用统计。GPU 在每个完整 Ready 帧内先累计该 Owner 的 pass 时长，
  再对帧样本计算 `Avg` / `P99` / `Max`；`Share` 用同一组完整帧内 Owner 时长总和除以 GPU frame 时长总和。
  CPU 在每个完整采集帧内先累计该 Owner 全部线程的 Excl 时长，再计算帧均值（`Excl avg` 列）和帧最大值（`Max` 列）；
  `Incl avg`、`Thread`、`Calls` 列留空。CPU 多线程累计时间不是主线程 wall-clock。
  有效帧内 Owner 未执行贡献 0；尚未返回的 GPU、关闭 / 缺失的 CPU、任一线程 / pass 截断的帧不作为小计样本。
  当前范围没有完整样本时用既有 `—`，不伪造零。
  CPU 页签末尾不设 `Unattributed`。
- 默认按 `Avg` 降序。点击表头切换排序（同列再点切换升降序），排序列表头 TextPrimary 加 ▾/▴，其余 TextDisabled。
- GPU truncated 时 `Unattributed` 行名称后显示 TagWarning `truncated`，悬停 tooltip 标题 `Pass limit reached (<捕获时的 pass 上限>)`，普通帧为 64、详细 recording 为 1024；多帧范围显示实际最小到最大上限。
- CPU 当前范围内任一线程截断时，表头右侧范围摘要后紧跟 TagWarning `truncated`，tooltip 标题 `Scope limit reached (<捕获时的每线程 scope 上限>)`，当前为 1024。

### 5.5 右侧栏：Details

显示当前选中事件或 Hotspots 行。

- 标题：名称（GPU 用 §4.1 显示名，PanelTitleStrong）；副标题 `GPU · Graphics · Scene` / `CPU · Main`（Annotation，TextSecondary）。
  不加 `EVENT` / `MARKER` 一类类型标签。
- 实例导航（标题行右侧）：`2 / 14`（Annotation，TextSecondary）+ ‹ › 图标按钮。实例 = 当前范围内与 Hotspots 行同一身份的事件（GPU：完整注册名；CPU：scope 名 + 线程），
  所以计数必须等于该行的 `Calls`（CPU）或帧数（GPU）；
  按时间排序；点 ‹ › 选中该实例、切到它所在帧并把时间轴滚到可见。选中 Hotspots 行但未选实例时显示 `14`，
  ‹ › 从第一 / 最后一个开始。只有 1 个实例时不显示整组。
- 主数值：标题下一行，Inter Medium 20，TextPrimary，后跟 `ms`（Body，TextSecondary）。事件为 Duration，
  Hotspots 行为 Avg。这是本页唯一的大字号。
- 键值表（行高 20，键 TextSecondary 左列宽 96，值 TextPrimary）：
  - 事件：`Frame`、`Start`（相对帧开始）、`Self`（仅 CPU）、`Share`（仅 GPU，占 GPU frame 的百分比）。
  - Hotspots 行：`Frames`、`P50`、`P99`、`Max`、`Max at frame`（值可点击，选中该实例并定位）。
  - 不列事件 ID、父级、路径、范围起止、采集时钟等信息；不分可折叠小节。
- 无选择：整个区域空白，只留标题位置显示 `No selection`（TextDisabled）。不放引导语。

### 5.6 Viewport

- 用现有 Scene viewport 组件，不做简化版。显示与 Scene 工作区同一个场景：Edit 时是编辑场景，
  Play / Simulate 时是运行中的会话。
- 带现有 viewport 工具条与相机操作；Play 时输入规则与 Scene 页 viewport 相同。
- 本页只有这一个 viewport，不支持分格；本页 viewport 工具条不显示布局 / 分屏切换按钮，其余工具条项照常。Scene 页处于分屏时，Profiler 页只显示并只渲染主视图
  （`editor.viewport.0`），其余视图在本页期间不渲染；切回 Scene 页恢复原分屏布局与各视图状态。
  Play 中切页同样适用，Play 会话不受影响。
- 不显示 Stats Overlay（同样的数据已在本页）。
- 工具条中的 Play / Stop 照常使用全局 toolbar，不在本页重复放。

## 6. 交互

| 操作 | 结果 |
|---|---|
| Frames 区单击 | 选中该帧；Timeline 显示该帧；暂停不自动开启 |
| Frames 区拖拽 | 框选帧范围；Timeline 显示范围首帧；Hotspots/Details 按范围统计 |
| Frames 区 Esc / 点空白 | 清除选择，回到「最新帧跟随」 |
| Frames 区滚轮 | 横向缩放（以指针为中心），可见帧数 60–1000 |
| Frames 区中键拖拽 | 横向平移 |
| Timeline 滚轮 | 以指针为中心缩放时间轴，0.05 ms 到整帧宽 |
| Timeline 中键或右键拖拽 | 平移 |
| Timeline 单击事件 | 选中事件，Details 显示它，Hotspots 同身份行高亮（GPU：完整注册名；CPU：scope 名 + 线程） |
| Timeline 双击事件 | 时间轴缩放到该事件宽度的 110% |
| Timeline `F` | 有选中事件时缩放到该事件，否则缩放到整帧 |
| `[` / `]`，或 Timeline 标题 ‹ › | 上一帧 / 下一帧；等同在 Frames 区单击该帧 |
| 搜索框输入 | 实时按名称子串（不区分大小写）高亮；GPU 匹配显示名和完整注册名，同一事件不重复计数；Enter / Shift+Enter 跳到下 / 上一个命中并选中 |
| Ctrl+F（页内焦点） | 聚焦搜索框 |
| `GPU Graphics` 轨道头单击 | 展开 / 折叠（本批不持久化）。CPU 轨道头不可点击 |
| Hotspots 单击行 | 选中；Timeline 高亮该身份全部实例；Details 显示统计 |
| Hotspots 双击行 | 选中该行在当前范围内耗时最长的实例并定位 |
| Details ‹ › | 上 / 下一个实例（§5.5） |
| 悬停柱 / 事件 | Tooltip（§7） |
| Space（页内焦点） | Pause / Resume |

快捷键只有本表这些；不做快捷键帮助弹窗，按钮 tooltip 只写标题和快捷键（如 `Previous frame  [`），不写句子。

- 「最新帧跟随」（无选择且未暂停）：
  - Frames 显示整个缓冲（至多 1000 帧），逐帧平滑左移；纵轴档位只升不降，除非连续 2 s 都能装进更低档。
  - Timeline 轴跨度固定为 Frames 当前纵轴档位（如 16.67 ms），不随每帧长度重新缩放；内容每 250 ms 换到最新已回读帧。
  - Hotspots、Details、读数行每 250 ms 刷新。
  - 有选择时：选中的帧、Timeline、Hotspots、Details 完全静止；Frames 继续左移，选中标记跟着对应帧移动。
  采集始终每帧进行。
- 缓冲滚动导致选中帧被淘汰时，清除选择并回到跟随，不报错、不提示。
- 所有键盘操作只在 Profiler 的数据区（Frames / Timeline / Hotspots / Details）拥有焦点时生效，
  不注册全局快捷键。Viewport 拥有焦点时键盘归 viewport / Play 会话，Space、F 等不被 Profiler 拦截。
- 点击数据区不改变 Play 会话状态；点击 Viewport 进入它现有的输入规则。

## 7. Tooltip

用控件目录「Tooltip」组件，CommandMenu 求宽规则（最小 174、最大 280）。标题 + 至多 3 行数值，无说明句。
上一帧 / 下一帧按钮的单行 Tooltip 为紧凑例外：保留 `[` / `]` 快捷键，按标题、快捷键、间距与内边距的实际宽度求宽，不设 174 px 最小值；公共 Tooltip 默认尺寸不改。

| 悬停对象 | 标题 | 数值行 |
|---|---|---|
| Frames 柱 | `Frame 1482` | `Interval 18.40 ms` / `CPU work 5.12 ms` / `GPU 12.60 ms` |
| Frames 柱（GPU 未回读） | `Frame 1482` | `Interval …` / `CPU work …` / `GPU —` |
| Timeline GPU 事件 | 完整注册名 | `Duration 3.20 ms` / `Start 7.20 ms` |
| Timeline CPU 事件 / 汇总段 | 事件名 | `Duration 3.20 ms` / `Start 7.20 ms` |
| Hotspots GPU 名称单元格 / Timeline GPU pass 行名 / Details GPU 标题 | 完整注册名 | 无 |
| 截断 / 未校准图标 | 见 §5.3、§5.4 | 无 |

GPU 完整注册名按标准 Tooltip 宽度换行，不省略、不另加显示名或说明行；保持现有最多 3 行数值的限制。
延迟 400 ms 出现，指针移出立即消失。

## 8. 状态

| 状态 | 表现 |
|---|---|
| GPU `Unavailable` | Frames 只画 CPU 柱，图例去掉 GPU 项；Timeline 不画 GPU 轨；Hotspots `GPU` 页签整区显示居中一行 `GPU timing unavailable`（TextDisabled） |
| GPU `Waiting` | 与 Unavailable 相同布局，那一行改为 `Waiting for GPU results` |
| 缓冲为空（刚打开 / Mode 切换后） | Frames、Timeline 空白坐标轴；Hotspots 空表；Details `No selection` |
| CPU work 切分不可用（§4） | CPU 柱改画 interval，图例项名改为 `CPU frame`；Timeline 不画 `Wait` 段 |
| Paused | 见 §5.1；没有其他额外标记 |

状态文字只有上表这几句，一律居中单行，不加图标、不加原因解释、不加操作建议。

## 9. Stats Overlay

`duct.command.debug.stats` 切换；作用于当前活动 viewport，状态随工作区持久化。

- 位置：viewport 右上角，距边 8 px；宽 168；底板 SurfaceChrome α217，1 px Border，圆角 4，内缩 6/8。
- 内容 4 行，每行高 16，左名称 TextSecondary、右数值 TextPrimary 右对齐：
  `FPS 54`、`Frame 18.40 ms`、`CPU 5.12 ms`、`GPU 12.60 ms`。
- 数值取最近 60 帧均值，每 250 ms 刷新一次文字，避免跳动。
- 限制方（§4 判定为 CPU 或 GPU）那一行数值改为 Accent。
- GPU 不可用 / 等待时该行数值 `—`。
- 不画曲线、不画比例条、不显示帧序号。
- 不拦截 viewport 输入：指针穿透，不可选中、不可拖动。

## 10. 文案与界面禁令

本页所有可见文字只来自本文列出的标签、表头、读数项、Tooltip 和 §8 状态句。实现者不得自行增加文字。

禁止：

- 常驻说明、口径解释、脚注、「提示」「注意」「说明」块；包括 `CPU work 不含 Present` 这类定义句。口径只写在本文。
- 空状态里的引导语、操作建议、原因推测（如「请检查驱动」「点击开始」）。
- 字段旁的 `(i)` 帮助图标、问号图标；§5.3 未校准图标与 §5.4 truncated 标签是仅有的状态标记。
- 数据来源、帧延迟、采样方式的标注（如「GPU 延迟 2 帧」「均值 120 帧」）。
- 「原型」「Mock」「Demo」「TODO」「暂未实现」等字样；阶段内没有的功能直接不出现，不画禁用态占位。
- 本文未列出的按钮、下拉、页签、Toast、Banner、徽标。
- 中英混排：界面文字全英文，与现有编辑器一致；本文中文仅为说明。
- 用颜色以外的装饰表达同一状态（如超预算柱再加图标、选中行再加粗体）。
- 页内状态栏、表格页脚、Timeline 页脚一类的读数条（如 `21 markers · 21 instances`、`View 812 – 846 ms`、
  `GPU 1/1 timed`、`Times in ms`、`Capture clock · ms`）。同一信息只出现在本文指定的一个位置。
- 按钮 / 字段的 `title` 写句子；tooltip 只有 §7 规定的内容和「标题 + 快捷键」。
- 快捷键帮助弹窗、设置弹窗、引导弹窗；任何弹窗内的说明段落。
- 全大写加字距的区标题；区标题按 §5 字体，首字母大写。
- 单复数错误（`1 instances`）；数量为 1 时用单数或按 §5.5 不显示。
- Accent 用于以下用途之外的任何地方（不限同时出现的数量）：当前选中（帧竖线与帧号、事件边框、表格行竖条）、
  搜索命中边框（AccentHovered）、`Bound` 读数、
  焦点环、Pause 激活态与 Workspace 分隔器拖动反馈。选中不得整块填充橙色；除帧号与 `Bound` 读数外，文字不用橙色。

原则：每一处像素要么是数据，要么是操作入口。需要解释才能看懂的设计是设计问题，报告给评审，不用文字补。

## 11. 引擎数据合同（阶段 1）

阶段 1 动手前，执行者先提交简短设计说明（入口、所有权、状态、失败结果），评审通过再写代码。

- 帧记录类型放在 `engine/application`，editor-app 与 runtime-app 都能消费；Profiler 历史缓冲归编辑器
  Profiler 页所有，engine 只提供「最新完成帧」与「最新 GPU 回读」两个查询，不在 engine 内建历史。
- CPU：`Application` 帧开始取单调时钟点得 interval；帧事务对 §4 列出的阻塞调用计时求和得 wait。
  不新增 Tracy 依赖，不改 Tracy zone。
- GPU pass 起点：`GpuFrameTimer` 已读回每 pass 的 begin/end tick，扩展 `GpuPassTiming` 增加相对帧首的
  `startNs`。不新增查询。
- Owner：frame graph 注册 pass 时确定，默认 `Scene`。两种来源：编辑器自有 pass（网格、选中 mask / 描边、ImGui、
  缩略图 upload / render）在注册处显式声明 `Editor`；整个 view 属于编辑器时（缩略图预览），ViewRequest 带 Owner，
  Forward 在现有逐 view 构图循环（`RetainExecutionOwner` 与 `AssembleFrameGraph` 那一处）按该 view 的 Owner
  设 frame graph 默认 Owner 作用域，只透传、不做判断；PostChain 与各 pass 不感知 Owner。不新增 pipeline 接口。
  画进场景 viewport 的编辑器内容（网格、gizmo、选中描边、拾取等）同样声明 `Editor`；Play 中游戏自身 UI 属于 `Scene`。
  设计说明须列出当前全部 pass 及其 Owner，交评审核对。
  不得按 pass 名字前缀推断。
- 时钟校准：若 `ReadTimestampClock` 能给出 CPU/GPU 对应点，用它把 GPU 起点映射到 CPU 时间轴；不能则按 §5.3 回退。
- 现有 `GpuFrameTiming` 字段语义、CSV 输出、benchmark 消费者保持不变；已有测试是规格。
- 本批不做持久化（Splitter 比例、轨道折叠、Overlay 开关都只在本次运行内有效），不扩工作区状态与 codec。
- GPU pass 命名遵守 §4.1：保留完整注册身份，另传显示元数据。扩展现有 `Builder::PassOptions` / pass 声明与
  `PassTimingMetadata`，沿当前图执行 → 帧槽元数据 → `GpuPassTiming` → EditorProfilerModel 透传 `displayName`；
  不新建命名 Registry、按名适配层、第二套 ID 或查询接口。
  注册边界将输入字符串转为自己所有的存储；GPU 回读前由原帧槽持有，编辑器历史及暂停快照复制展示元数据，
  不借用局部字符串、已 Reset 的 frame graph 或已复用帧槽。
  完整注册名 `name` 及计时字段的原有含义不变；新增展示元数据不进入 CSV，不改变 benchmark、RHI 调试名称及 Owner 判定。
  view 用途沿现有请求 / 配置字段透传，不新增 pipeline 虚接口、不改 pane 或工作区模型。
  接缝为 [BeginPass](../../engine/rendering/frame_graph/frame_graph.cpp:947)、
  [图执行的计时元数据写入](../../engine/rendering/frame_graph/frame_graph.cpp:1197)、
  [GpuFrameTimer 回读](../../engine/application/gpu_frame_timer.cpp:183)。
- 设计说明必须回答（按源码事实）：
  1. viewport pane 的渲染与输入是否绑定在 `WorkspacePage::Scene`；若是，从哪里解绑。
  2. 切页签时场景渲染与 Play 会话是否继续；不继续就是缺陷，在本批修。
  3. Profiler 页的 viewport 与 Scene 页 viewport 是同一实例移位还是各自一个；选择须保证同一时刻只有一个
     场景 viewport 在渲染，不让打开 Profiler 本身翻倍场景负载。

### 11.1 引擎数据合同（阶段 2）

- 现状：Tracy 默认关闭（`DUCT_ENABLE_PROFILING=OFF`），且 Tracy client 不提供进程内读取 zone 的接口；
  现有 `DUCT_PROFILE_SCOPE` 调用点极少。所以 CPU scope 不能从 Tracy 取数。
- 记录：`DUCT_PROFILE_SCOPE(name, owner)` 一个宏同时写入引擎自有的 scope 记录，并在 Tracy 开启时照常发 zone。
  不另设第二套宏；现有调用点迁到新签名。scope 名为字符串字面量，记录只存指针，不拷贝、不 hash。
- 每线程记录 begin/end 单调时钟 ns、深度、名字、Owner，按帧序号归档；engine 只提供「最新完成帧的 scope 列表」
  查询，历史仍归编辑器 Profiler 页。每线程每帧上限 1,024 条已结束 scope（GI短采样覆盖72面捕获；原256条不足），超出计 truncated，显示按 §5.4。关闭记录时仍不采时钟或发布scope。
- 线程：主线程 + 现有 job worker；Thread 名取 `Main` / `Worker N`，由线程创建处登记，不按 OS 线程名猜。
- 跨帧未结束的 scope（worker 上跨帧任务）按结束时所在帧归档；设计说明须按源码回答 worker 任务与帧的关系。
- 埋点覆盖 §12 列出的帧阶段（Input / Scene update / Visibility / Render prepare / Editor UI / Record commands）
  及其下一层的现有函数，名字按源码实际阶段定；不为凑数据在热循环逐元素埋点。
- 编辑器关闭 Profiler 页且 Overlay 关闭时，记录开销须可忽略；设计说明给出关闭态的实际开销与开关位置。
- 不改变 `FrameTiming` / `GpuFrameTiming` 现有语义；已有测试是规格。
  任一项需要改工作区或 pane 模型的，停下报告。

## 12. 阶段 0：HTML 原型要求

- 路径：`docs/reference/editor-ui/profiler.html`，单文件，不依赖网络，浏览器直接打开。
  字体用相对路径 `@font-face` 引用 `resources/engine/ui/fonts/Inter-*.ttf`，不得把字体或图片 base64 内嵌进文件。
- 视口按 1600×900 设计，同时在 1280×720 下无重叠、无截断（省略号除外）。
- 颜色、字号、间距全部取自 `engine/ui/ui_theme/ui_theme.cpp` 的 token，在文件顶部 CSS 变量中一次性声明，
  正文不出现裸色值。
- 假数据形状与 §4 / §11 一致：帧记录、GPU 延迟 2 帧回读、pass 有 `startNs` 与 Owner。pass 名用
  `shadow_depth`、`scene_color`、`tonemap`、`scene_presentation`、`editor_selection_outline`、`editor_ui`、
  `editor_swapchain`；另有 `editor_thumbnail_render` 只在约 5% 的帧出现。这是示意数据，真实名单以 P1a 设计说明为准
  （带 `/editor.viewport.N` 后缀、没有 shadow_depth / scene_presentation、UI 为 `imgui.viewport.render.<index>`）。
  `?mode=play` 时去掉 `editor_selection_outline`（由阶段 1 按源码核实 Play 中编辑器叠加是否关闭）。
  CPU scope（阶段 2 形态）用 `Input`、`Scene update`、`Visibility`、`Render prepare`、`Editor UI`、`Record commands`。
- GPU 假数据保留注册身份，另带 `displayName`；名称呈现、tooltip、搜索、重名区分与 §4.1 一致。
  既有示意注册名在假数据声明处直接提供显示名：`shadow_depth` → `Shadow depth`、`scene_color` → `Scene color`、
  `tonemap` → `Tonemap`、`scene_presentation` → `Scene presentation`、`editor_selection_outline` → `Selection outline`、
  `editor_ui` → `Editor UI`、`editor_swapchain` → `Editor swapchain`、`editor_thumbnail_render` → `Thumbnail render`。
  这些示意注册名不改，不据此增加真实 pass；不在绘制层另造名称替换表，不改变其出现条件、时序或统计口径。
- §6 全部交互必须可用，§8 全部状态必须可切换。
- 状态切换放在页面外：URL 参数 `?gpu=ready|waiting|unavailable&bound=gpu|cpu|present&split=on|off&truncated=0|1`，
  页面内不放任何演示控件或演示文字。
- Viewport 区用静态场景底图加现有 viewport 工具条的外观（参照 `scene-tool-panels.html`），不做相机交互；
  底图上不加任何文字。
- Stats Overlay 在同一文件中以第二个视图呈现：URL 参数 `?view=overlay` 显示一块 960×540 的 viewport 底图加浮层。
- 交付时附 1600×900 下各状态截图到 `build/verification/p1-profiler/`，不入库。必须包含 `?mode=play`。
  目录里只留与当前 HTML 对应的截图，旧版截图和中间产物删除。

## 13. 验收

阶段 0 由用户和评审对照本文逐节过：

1. §10 禁令逐条检查，出现任何一条即退回。
2. §5 尺寸与颜色抽查：工具条 32、轨道行 18、Hotspots 行 22、两种数据色、Owner 配色。
3. §6 交互表逐行操作。
4. §8 状态逐个切换。
5. 1280×720 无重叠。

阶段 1/2 另加：产品入口（Debug → Profiler / Stats Overlay）实测、Edit↔Play 切换清空历史、
Play 中在 Scene 与 Profiler 页签间来回切换会话不中断、打开 Profiler 页前后 `scene_color` 等场景 pass 仍在且只有一份、
GPU Unavailable 设备或强制关闭时间戳下的表现、与原型同尺寸截图对照。

GPU 名称调整另验：

- 自动合同测试覆盖注册元数据经过图 Reset、GPU 延迟回读、历史及暂停快照后仍正确；
  不同注册名而显示名相同的两个 pass 保持两行、两组统计和各自实例导航，选中不串行。
  未提供展示元数据的合法 pass 保留原注册名；本表注册点的产品路径用例确认其显式提供正确显示名。
- 表中各名称在 Hotspots / Timeline / Details 一致；主视图不重复附 `editor.viewport.0`，缩略图显示用途限定词；
  重名组按整个缓冲区分，选帧或框选不改变名称。原始注册名可在既有 tooltip 查到且不被省略。
- 搜索显示名与完整注册名都能命中当前帧，命中数按事件去重；CPU 搜索与实例身份保持原合同。
- 旧 CSV 列、注册名及 benchmark 按名断言保持；Vulkan / D3D12 实际入口核对默认 GPU 名称、
  行名选择、搜索及 tooltip，并在 1600×900、1280×720 和侧栏最小宽 320 下确认既有省略与列宽规则。
- 实施时同步 HTML 原型及受影响的模块 API 文档；本次合同更新本身不代表实现或原型已完成。

执行者遇到本文没覆盖、或与源码事实冲突的情况，停下报告，不自行补设计。
