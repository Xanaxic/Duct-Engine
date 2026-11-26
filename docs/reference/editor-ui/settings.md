# Settings 窗口与 Environment Inspector

> 状态：已批准，已接入正式 Editor。[交互原型](settings.html)保留用于布局与交互对照。

Settings 收纳项目画质与编辑器个人偏好。Inspector 将同一个 EnvironmentComponent 投影为与 Transform 同级、独立折叠的四段：Environment、Exposure、Ambient Occlusion、Bloom。折叠只改变显示，不改场景字段、序列化或 Undo。

## 1. 一个窗口，三个入口

| 入口 | 打开到 |
|---|---|
| `File → Project Settings…` | `Project / Rendering` |
| `Edit → Preferences…` / `Ctrl+,` | `Editor / General` |
| Global Toolbar 齿轮 | 本次会话最后停留页；未访问过则 `General`。打开同一模态 |

- **尺寸（100%）**：732 × 488 logical px，头和脚各 44 px，侧栏 156 px。打开时居中，拖动标题栏可移动；窗口受可用面积约束，长表单在正文区滚动；不改变 Dock 拓扑。对话框盖在真实工作台布局上，背景不接受操作。
- **导航**：`PROJECT` 与 `EDITOR` 是分区文字，不可折叠。每区一层：`Rendering / Project` 和 `General / Viewport`。正文以扁平小节分区，不用手风琴。
- **搜索**：跨四页按标签、分区、页名、分组和选项值过滤，同一输入的词全部匹配。结果带来源（如 `Project / Rendering`），直接可编辑；仍执行依赖条件。清空恢复所在页；点侧栏切页即清空。
- **修改**：选项、数字和复位均直接提交；数字横拖超过 3 logical px 调值，松开提交；单击进入精确输入，Enter 提交，Esc 还原。项目名去首尾空白后必须非空，Enter 保存。
- **恢复**：可复位控件旁预留复位槽，仅偏离默认且可复位时显示图标。TAA 子项即使隐藏，仍计入 `Reset Page` 可用状态；只复位导航选中页，不受搜索范围影响。项目名和只读路径不复位。
- **关闭**：标题栏 `×` 和 Esc 关闭同一模态；下拉展开时，第一次 Esc 仅关闭下拉。Esc 也优先取消数字或文本编辑，或退出搜索焦点。关闭窗口后，后台恢复输入，齿轮回中性。
- **重启**：VSync 与 Graphics Backend 写入待下次启动值。VSync 与本次启动时的请求值不同才显示 `Restart`；后端回退不触发重启提示。悬停 VSync 可查看交换链实际采用的模式。Graphics Backend 与当前设备后端比对。

原型初次打开直接展示 Rendering（示例项目已启用 TAA），可关闭查看 Inspector。原型用浏览器本地存储模拟持久化并记住分类，不写任何引擎配置；画面由本地 Canvas 绘制，视口亮度、色调和 AO/Bloom 有轻量示意。TAA 及 VSync 浏览器交互不测真实渲染或显示后端。

## 2. 字段归属

| 层与位置 | 字段（源码名） | 读写与持久化 |
|---|---|---|
| Project · Project | [`project_config.h`](../../../engine/core/config/project_config.h)：`config::Project::name` | 可编辑；使用项目 Manifest 原子写入 `.ductproj` |
| Project · Project | 同上：`defaultScene`、`contentRoot`、`engineConfigPath` | 只读，展示项目相对路径；此页不迁移目录、启动场景或配置指针 |
| Project · Project / Lighting Bake | `LightmapBakeSettings::texelsPerMeter`、`preferredPageEdge` | 当前作者场景的烘焙参数：默认 16 texels/m、2048 px。使用标准数值控件、场景撤销和保存；不进入视口快调。改布局不会清空可用旧图，重新烘焙后生效。 |
| Project · Rendering / Anti-Aliasing | [`RenderingConfig::antiAliasing`](../../../engine/core/config/engine_config.h) | `Off / TAA`，默认 Off；写入项目 `engine.toml`，Editor 下一帧热生效，独立 Runtime 启动读取同一配置 |
| Project · Rendering / Anti-Aliasing | `RenderingConfig::taaSharpness`、`textureMipBias` | 仅 TAA 可见，Off 保留作者值。步进 0.05；锐度 0.00–1.00，默认 0.30；Mip Bias −1.00–0.00，默认 −0.50 |
| Project · Rendering / Display | `RenderingConfig::vsync`、`backend` | `Off / On / Mailbox / Adaptive`（默认 Mailbox），`Vulkan / D3D12`（默认 Vulkan，D3D12 仅 Windows）；原子更新 `engine.toml [rendering]`，均在启动时应用 |
| Editor · General | [`editor_framework::Settings::uiScale`](../../../engine/ui/editor_framework/editor_settings.h) | `SettingsSession` 保存至用户 `editor_settings.toml [ui]`，100% / 125% / 150%，默认 100%；与 Project Manager 共享，保存后立即生效 |
| Editor · Viewport / Navigation | [`editor_viewport_camera_tuning.h`](../../../engine/ui/editor_framework/editor_viewport_camera_tuning.h) 的 `Settings::viewportCamera`：`moveSpeed` 5 m/s、`boostMultiplier` 4×、`mouseSensitivity` 0.0025 rad/px、`speedAdjustFactor` 1.15×/格 | 既有 `[viewport_camera]`；按原入口实时更新。Wheel Multiplier 是右键＋滚轮飞行速度倍率，不是另造的相机缩放灵敏度 |
| Editor · Viewport / Speed Limits | 同上：`minMoveSpeed` 0.05 m/s、`maxMoveSpeed` 500 m/s | 既有 `[viewport_camera]`。下限正且小于上限；编辑边界后按既有合同夹住当前速度 |
| Scene · Environment | [`environment.h`](../../../engine/scene/components/environment.h)：`environment`、`isActive` | 场景序列化；资产引用沿用 Inspector 资产控件与选择流程 |
| Scene · Exposure | 同上：`exposureMode`、`manualEV`、`compensationEV`、`minEV`、`maxEV`、`lowPercent`、`highPercent`、`speedUp`、`speedDown` | 场景序列化；Compensation 一直可见，Manual 仅显示 Manual EV，Auto 切到 EV、百分位和适应速度六项。切换不丢原值 |
| Scene · Ambient Occlusion / Bloom | 同上：`aoEnabled`、`aoRadius`、`aoIntensity`；`bloomEnabled`、`bloomIntensity`、`bloomThreshold`、`bloomSoftKnee`、`bloomFilterRadius` | 场景序列化；各自 Enabled 行始终可见，关掉只隐藏参数不改值。沿用真实字段单位、验证和撤销；原型的资产选项是本地示例名 |
| Scene · 原型示意 | `Sky Atmosphere` / `Height Fog` | 仅在 HTML 排版示意中出现；正式 Inspector 不显示这些组件或占位 |

`window`、各视口相机位置和投影不列入当前设置页：前者是窗口状态，后者是 Workspace 状态，不是导航偏好。 `validationPolicy`、`gpuBasedValidation`、`mode`、`shaderDir` 是诊断或启动选路；`clearColor` 是渲染清屏配置，不是用户在场景里调的环境背景。这些项不入当前原型。

[Application 初始化](../../../engine/application/application.cpp)仅在启动时选择交换链模式。Vulkan 支持 Adaptive 时使用 FIFO Relaxed，否则按现有策略回退 FIFO；D3D12 的 Mailbox / Adaptive 回退 FIFO。例如，D3D12 启动时请求 Mailbox、实际用了 FIFO，仍显示已保存的 Mailbox，悬停提示 FIFO；改成 Off 后才会显示 `Restart`。

## 3. 控件与 token

主题唯一来源：[MakeEditorGraphiteSource](../../../engine/ui/ui_theme/ui_theme.cpp)。正式 Settings 标题使用 Ui；导航、标签、字段与页脚动作使用 Small（14 logical px）。正文按 41 px 行距排版，分组之间留 16 px，由一条横线分隔。Anti-Aliasing 分组内的开关标作 Method，搜索时保留完整字段名。下拉框、抗锯齿分段、数值和项目名统一使用与项目名相同的近黑底；下拉展开时，候选列表也保持近黑底。分段用橙框标记当前选项，不使用亮灰色块。只读路径使用与字段标签相同的次级灰字，不绘制底色或边框。HTML 内嵌仓库 Inter Regular（附 OFL），窄屏和缺字体时有系统回落。

| 原型部位 | 生产 recipe / owner | Token 与状态 |
|---|---|---|
| Modal header、侧栏、正文、footer | `StructuredModal`（`headerRect` / `bodyRect` / `footerRect` / `sidebarRect` / `sidebarInsetRect`）；Surface 决定分栏与焦点 | `SurfaceModal`、`SurfaceModalHeader/Footer/Sidebar/SidebarInset`、1 px `Divider`、6 logical px 圆角外框、主题 `modalDimOpacity`；标题 `Ui` |
| Header 搜索 | `SearchField(ModalHeader)`+ 现有安静清空图标 | `SurfaceSearch`、`Border`、`TextSecondary`、四边 `Accent` 焦点框 |
| 左导航 / 分组 | `Row(Navigation)` 负责圆角选择底及上下各内缩 4 px 的橙条；分类前置 16 px 功能图标，Settings 的小节用自然大小写标题和 1 px 水平线 | `SurfaceSelected` / `SurfaceRaisedHover`、`Accent`、`Divider` |
| 下拉、数字、复选框 | `Select`、`NumberField`（内部 `dgui::NumberEdit`）、`DrawCheckbox` | `SurfaceInset` / `SurfaceControl`、`Border` / `BorderStrong`、`Accent` 焦点、`ToggleOnFill`；数字等宽，checkbox 18 px |
| AA / Exposure 分段 | 复用 Inspector Mobility 现有两段式视觉和交互，及 `.seg` 的等宽结构；三处共用 `editor_widgets::SegmentedControl` | `SurfaceInset` 黑底、`Accent` 选中描边；`SurfaceChrome` / `SurfaceActive` |
| Environment 资产 / Inspector 标题 | 复用 Inspector 的资产引用行和面板头；原型默认浏览器 Select 只演示选中值 | 四个标题均使用标准 Inspector 段头；单值数值保持单格宽度 |
| 页脚 / 关闭 / 单行复位 | `Button(Dialog)`：右侧仅 `Reset Page`（Secondary + Normal）；`Button(ModalClose)` 默认灰色 ×，悬停时红底白叉；复位为安静 Utility 图标 | Reset Page 使用 Duct 橙（Accent）底、深色图文与 DrawRaisedSurface；禁用复位时降低底色亮度并去掉浮雕 |
| 滚动、Tag、Tooltip | `Scrollbar` 固定 11 px Inspector gutter；Tag 复用既有语义；`DrawStandardTooltip` | `ScrollbarBackground` / `ScrollbarGrab` / `ScrollbarGrabHovered`；`TagWarning*`、`TagNeutral*`；`SurfacePopup` + `BorderStrong` |

表单值列左对齐：数字、分段、下拉、项目名分别宽 112 / 168 / 180 / 210 logical px，不足时截短。Restart 紧跟下拉框，间距 8 px；复位图标距控件 6 px；需要 Restart 时排在标签之后。输入框外圆角 4 px，数值和单位之间留一空格。

## 4. 会话边界

找回上次分类只需要当前 ProductSurface 的会话状态，不写入用户文件。没有项目时两个 Project 分类仍可查看，但控件禁用，悬停解释原因。项目变更与用户偏好分别由各自的原子写入路径处理；写盘成功前不会替换当前值。
