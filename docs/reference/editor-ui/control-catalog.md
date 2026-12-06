# Editor UI 控件目录

本文档是 Duct Engine 所有 UI 视觉与交互语言裁定的唯一裁决源。

当前仅完成“下拉选择框”、Editor 命令菜单、Editor Settings 模态、Asset Browser
Filter 入口、动作角色/操作后果与既有视觉族的映射、Scrollbar 既有区域视觉族，以及 Project Manager
operation feedback 模态关闭行为、项目 Row 与模板 Card 家族归属，Dock Target 的交互几何与状态归属，
Bottom Strip Span Grip、收起入口与恢复条、标准 Checkbox、公共文字分段选择，以及 Tooltip。
其余控件类别仍未裁定，禁止从这些条目推导其他控件的视觉、区域映射或交互契约。

现有代码事实见[控件语义盘点报告](control-inventory.md)。

## 编辑器图标

用户逐项确认的图标于 2026-10-05 批准批量接入。SVG 源、角色映射与生成物遵循
[图标资产标准](../../engineering/ui-icon-asset-standards.md)，以
`resources/source/design/editor_icons.manifest.json` 为运行时资源清单。

- 形象按所在位置的语义区分。Hierarchy pane 使用 `EditorHierarchy`，Collection 数据行使用
  `EditorCollection`；Material 资产使用 `EditorMaterial`。Parameter、通用材质节点、Memory、
  Texture、GPU、Frame、Math 使用各自角色，保留这些位置已有的形象。
- SceneRoot、Collection、Prefab 数据身份分别使用 `#A8C9E8`、`#A3CEC4`、`#BDB3E4`。
  隐藏行降低图标 alpha；文字、选中背景和操作入口保持既有控件状态表达。
  锁定行只将锁按钮图标切换为锁定状态，不改变整行背景、文字或数据图标。
- Hierarchy 行内的方向光、点光源、聚光灯、矩形灯统一用暖金 `#D8BB7D`，不取灯本身的光色；
  环境用雾青 `#80B9B6`，反射探针与辐照体积共用灰蓝紫 `#9FAAD4`，相机用灰玫瑰 `#C7A4BE`。
  网格、空节点及未分配类型色的行跟随行前景色。固定类型色不随选中改变，且不应用到 Inspector、
  视口、面板页签或行内操作图标。
- Hierarchy 实体行与 Inspector 身份头使用同一图标。多组件按矩形灯、聚光灯、点光源、
  方向光、相机、环境、反射探针、辐照体积、网格的顺序取第一项；没有这些组件时用普通物体图标。
  环境使用双弧地平线 `EditorEnvironment`，与方向光太阳和 World 坐标空间按钮的地球区分。
- 场景视觉审查的 Player Start、HUD Anchor、Ambience 样例行分别使用旗标、框角锚点和波形，
  在 Hierarchy 中分别用柔砖红 `#D98683`、与相机相同的灰玫瑰 `#C7A4BE`、与环境相同的雾青
  `#80B9B6`。Inspector 身份头复用同一字形，保持中性色。正式场景不按实体名称分配这些图标。
- Pane tab 和普通工具动作使用既有中性主题 tint。Project 入口沿用当前 Accent 配色。
- Angle Snap、Vertex Snap、Surface Snap 使用无磁铁的主体形象。角度圆弧与刻度、顶点方块、
  面接触点使用 `#9CCDDD`；主体使用既有主题 tint。两层共用同一图标画布、尺寸与像素吸附，
  禁用时两层同步降至既有 toggle 图标 alpha；选中仍由现有背景和橙色底线表达。
- 颜色在绘制时赋予；双色细节使用独立中性白 SVG 蒙版，不把主题色烘焙进源文件。
- Local、Median Point、Active Element、Individual Origins 的中性图标已批准入库，分别登记为
  `EditorLocal`、`EditorPivotMedian`、`EditorPivotActive`、`EditorPivotIndividual`。
  Scene Context Bar 使用这些图标投影当前空间与轴心；World 沿用 `EditorWorld`。
- Create 的 Box、Plane、Sphere、Cylinder 保留原图；本次不增加创建、吸附、XRay 或模板行为。
  尚无产品入口的模板图标只更新资产，不新增控件接线。

## 下拉选择框

### 语义

下拉选择框用于从一组有限候选项中选择一个当前值。用户点击 trigger 后展开候选项，提交某个候选项后更新产品 owner 持有的当前值。

带 chevron 的 trigger 视觉由普通下拉、资源选择器和保留中的选择字段共用；尚未接通产品选择语义的字段以 disabled trigger 绘制，不建立交互；不得为保留字段去掉 chevron 或改画成输入字段。

以下控件不属于下拉选择框：

- 点击后执行命令的菜单，例如 Asset Browser Add；
- 资源或对象选择器，例如 Inspector Asset Property；
- 项目切换等包含独立产品工作流的入口；
- 只有下拉外观、尚未定义产品选择语义的展示字段。视觉见上条。

### 默认规则

频繁出现、信息权重较低的下拉选择统一使用普通下拉选择框。产品区域不同本身不构成新增视觉变体的理由。

普通下拉选择框的视觉语言固定为：

- 紧凑的小矩形 trigger，使用 4 logical px 圆角和 1 px 描边，不使用卡片式或胶囊式外形；
- trigger 显示当前值，右侧显示向下 chevron；
- 使用普通控件的背景、边框、文字、hover、pressed、open、focus、disabled 与 selection 主题语义，不使用功能专属颜色；
- popup 外壳与 option row 由 `editor_widgets::SelectPopup` 统一绘制，普通 Select 与候选项入口共用；
- 普通外壳使用 SurfacePopup 底色；采用近黑表单样式的 Select（Settings、Project Manager）收起和展开均用 SurfaceInset。两种外壳共用 SurfacePopupBorder 的 1 logical px 边框、圆角 2、内边距 4；
- popup 宽度取 trigger（或锚点）宽度与最长标签宽度加两侧各 8 的行边距、两侧各 4 的外壳内边距中的较大值；
- option row 高 24，文字左右边距 8，字体沿用调用方的 fontRole，文字使用 TextPrimary；
- 候选项可单独 disabled：行命中禁用，不产生提交，文字和图标使用 TextDisabled；整个
  popup 禁用时同样作用于所有行。普通 Select 与区域候选菜单共用此规则。
- 带图标的候选项在文字左侧绘制 18 logical px 图标，图标与文字相隔 8；颜色沿用行的文字语义，宽度计算包含图标与间距；
- 选中、hover、按下分别使用 SurfaceSelected、SurfaceRaisedHover、SurfaceActive；高亮位于外壳内边距以内，上下各缩 1，圆角 2；
- 所有尺寸随 UI Scale 缩放；选项行使用 canvas 绘制与 HitTarget 命中，不继承 ImGui 默认 Header 色；
- 宽度可以由所在布局决定，但不得因调用位置不同重新发明圆角、颜色、option row 或 popup shell。

Inspector 的标准属性行高 26 logical px，标签列按 38% 分配（118–158 px），固定右侧 24 px
为 Reset 列。可编辑且偏离组件默认值时显示 EditorReset，一次点击产生一条可撤销编辑。
属性框左对齐：数值 118×22 px，三轴组宽至 224 px；有界比例的橙线嵌入数值框底边，
不用于开放物理量或顶部快调。普通枚举下拉上限 184 px；短标签分段两项为 148 px，
三项上限 200 px，选中项为橙边加暖暗底。组件折叠头沿用原生凸起样式：26 px 标题高、8 px 段间距。
Identity 右下用 20 px 的色点胶囊替代独立 Layer 行；同层显示实心图层色点，跨层显示空心圆与 Mixed。弹窗走 SelectPopup，选项带 7 px 色点、最小宽 140 px、限在面板横向范围。

普通下拉选择框适用于：

- Project Manager Settings 选择与 Project Sort；目录输入、浏览按钮以及开关行复用 Settings 的近黑表单外观。Manager Settings 页脚保留中性浮雕 Close（ButtonSurface::Raised）；
- Asset Browser Sort；
- Output Log Channel；
- Inspector Enum；
- Scene Context Bar Grid Size 与 Angle Step；
- Scene Context Deck Choices。

### 特殊语义

特殊视觉只允许用于语义本身明显不同、需要更高识别权重的下拉选择框。特殊样式必须在本目录中逐项登记；不得因为控件位于新的 panel、toolbar 或 window 就创建新样式。

Editor 主 chrome 的 Project 入口尚未完成项目切换工作流裁定，不得暂时套用普通下拉选择框。

### 交互契约

- 点击 trigger 打开或关闭候选项 popup；不得直接循环到下一个值。
- hover、浏览候选项、点击外部或取消 popup 不提交选择。
- 点击候选项只提交一次稳定 option identity，并关闭 popup。
- 控件不拥有产品当前值，不得在 draw 阶段直接改写调用方状态。
- 产品 dispatcher 成功后，下一帧 model 才显示新值。
- 产品 backend 拒绝选择时，保留原值并走现有显式错误路径；不得伪装成功、吞掉错误或静默 fallback。
- Scene Context Bar 与 Scene Context Deck 在产品 backend 尚未接通期间，选择候选项触发现有显式错误属于预期行为；打开、浏览和取消 popup 不应触发该错误。

#### Scene Context Bar（2026-10-07 图标裁定，替换空间与轴心的文字组画法）

- World / Local 使用一个 `27 x 25` logical px 的 `ContextToggleIcon`。图标显示当前状态：World 使用 `EditorWorld`，Local 使用 `EditorLocal`；点击提交另一种空间。Local 为选中态；tooltip 显示完整名称和 Gizmo 坐标轴说明；
- 轴心使用一个 `40 x 25` logical px 的 `ContextIconDropdown`，只显示当前图标和向下 chevron；图标为 18，chevron 为 7，间距为 6 logical px。关闭时透明，打开时 selected，hover 与 pressed 沿用吸附按钮的画法；不显示常驻文字，不套描边容器；
- 轴心 popup 复用 `SelectPopup` 外壳与选项行，每行显示当前已批准的图标和完整名称：Median Point / Active Element / Individual Origins。当前没有登记快捷键，本轮留空，不新增绑定；
- `ContextIconDropdown` 同时承载 Viewport 工具栏的当前文字加 chevron（投影和渲染模式）、正式 SVG 分格图加 chevron（布局）；其 Viewport 区域视觉见下方“Viewport 布局与投影选择”。轴心入口保留本节的 25 px 行和吸附按钮状态画法，不因 Viewport 的半透明视觉改变；
- Viewport popup 仍由 `SelectPopup` 统一持有交互、外壳和 24 logical px 候选行，使用下方登记的半透明区域视觉；不建立第二套下拉 recipe，也不在 Surface 绘制候选菜单；
- 两个按钮相邻，步进宽度分别为 29 与 42 logical px，组后使用现有分隔线与吸附组分开；所有尺寸随 UI Scale 缩放。Grid Snap、Angle Snap、Grid Size、Angle Step 保留现有画法；
- 轴心语义不变：Median 为选中根世界原点平均，Active 为 primary 原点，Individual 旋转/缩放绕各自原点，平移一致。控件只提交既有 typed intent，不直接改写 model；
- Vertex Snap、Surface Snap、Lock Selection 在无 backend 期间保持 disabled。

#### Scene Context Bar · 组件快调

- Edit 模式下，单选时在工具组与右侧 Object/Space 状态之间最多显示一组快调。单一灯组件优先；
  无灯时只在 Mesh Renderer、Reflection Probe 和 Irradiance Volume 中恰有一个适用组件时显示。无选、多选、复合灯、
  无灯但候选不唯一、Play/Simulate 不显示；四视口共用一组。紧接当前工具组实际末端，
  复用 Scene Context Bar 的同一分隔线、间距及配色，行高不变。用 16 logical px 的组件已登记 SVG 代替类型文字；
  实体名按内容占宽，最多 100 logical px，省略时悬停可读全名。不新增图标，也不拿可见性图标代替发光开关。
  Rectangle 的灯型图标依赖独立发布的 `EditorAreaLight`；未登记时只显示实体名和字段，不借用其他灯型图标。
- Directional：Color、Intensity。Point：Enabled、Color、Intensity、Range。
  Spot：Enabled、Color、Intensity、Outer Half Angle。Rectangle：Enabled、Color、
  Luminance、Width、Height。栏内数字短标签使用 Int、Lum、Rng、Outer、W、H；
  单位放进数字框：Spot/Point 强度为 cd，Rectangle 亮度为 cd/m²。
  每个控件悬停显示完整字段名；数值复用 NumberField 的范围、拖动和文字编辑。
- Mesh Renderer：`EditorMesh`、`Render` Checkbox 对应 Inspector 的 `Visible`，
  只改网格的渲染可见性，不改 Hierarchy 的临时隐藏，关闭后仍可从上栏打开。
- Reflection Probe：`EditorReflectionProbe`、`Pri` 对应整数 `Priority`、`Blend` 对应米制
  `Blend Distance`；捕获点和烘焙状态留在 Inspector。Transform、Camera、Environment 不上栏。
- Irradiance Volume：`EditorIrradianceVolume`、`Spacing` 对应米制 `Probe Spacing`，并排显示
  同源只读的预计探针数（例如 `240 probes`）。按当前体积、Spacing Scale 和间距实时更新；超限或
  网格无效复用 Inspector 的 Error 语义色，悬停说明原因。数字不是已烘焙数量。Spacing Scale、
  Fit to Scene、无效探针及 Bake 状态只在 Inspector；上栏不触发 Bake。
- 空间不够时整组及其分隔线隐藏，属性仍可在 Inspector 编辑。不挤压原工具和状态，不设可编辑下拉。
  两处使用同一属性与撤销栈；只有发起编辑的控件持有输入。缩窄导致快调消失、切换选择或文档时
  取消旧预览，不把预览转交给另一处。颜色继续使用已有 HDR ColorPicker 的 Apply/Cancel。

##### 组件快调接入判定

1. 从作者的实际操作判断：是否会在看着视口时反复改这个值？能否用一个紧凑控件和必要的同源读数判断改动？
   两项都成立才提议上栏。只在配置时使用、已经有直接工具、或离开完整状态就容易误判的字段留在 Inspector。
   例如灯光强度可直接上栏；Irradiance Volume 的间距必须与预计探针数一起显示，不能只放一个数字框。
2. 接入前在本节登记组件、字段、短标签或现有图标，以及不可省略的反馈。未获裁定的新增字段或控件语义
   按 OVR-007 先确认，不因组件有 Inspector 就自动加入快调。
3. 在[产品投影的 `FindQuickGroup`](../../../editor-app/app/product/projection/editor_inspector_projector.cpp)
   登记，复用同一属性值、单位、约束、只读诊断和事务。Surface 只布局并发送意图，不识别组件类型、
   不复制领域计算或另造控件。验收沿正式 Scene 入口核对上栏与 Inspector 同步、一条 Undo，
   以及预览中切选或缩窄导致整组消失时能恢复原值。

Environment、Fog、Exposure、Ambient Occlusion、Bloom 按此顺序组成同一 EnvironmentComponent 的五个
Inspector 段。它们沿用 Transform 的 Inspector 段头并各自记住折叠状态。

**Environment** 的 Sky Mode 决定显示资产槽（HDRI），还是物理天空参数、标准 Checkbox
`Aerial Perspective` 和只读 `Sun` 来源（Physical）。Sky Mode 切换保留隐藏值。
HDRI 资产槽为 44 px 行：36 px 缩略图 + 144 px 内嵌 Select 与工具行。触发器显示文件名，
候选保留完整路径；Browse 打开同一弹窗，Locate 让真实 Asset Browser 切到所属目录并滚至资产，
Clear 清空指派；选择、清空和整卡接收 HDRI 拖放各为一笔 Scene Undo。
未设置资产时使用类型图标和一行缺失提示；真实预览由资产缩略图缓存提供。
多个 Active 时仍提示只保留一个。资产指派是配置操作，不进入快调上栏。

**Fog** 使用标准 Checkbox `Enabled`。开启后显示 `Density`（0–1，四位小数）、
`Height`（米）、`Height Falloff`（0–1，三位小数）、`Start Distance`（非负米数）、
`Max Opacity`（0–1）、`Color`（现有 ColorPicker）、`Sun Inscattering`（0–4）。
关闭隐藏子字段但保留值。Fog 警告只出现在 Fog 段，天空警告只出现在 Environment 段。
所有 Inspector 通栏警告的三角图标在首行文字行盒内垂直居中。行高随实际换行增减，单行不预留第二行。
这两组设置需要同时查看介质参数和太阳来源，按组件快调准入规则留在 Inspector，不进入 Scene Context Bar。

`Create → Environment → Ocean` 在世界原点创建 Ocean 实体；海平面取实体世界 Y。Inspector 默认展开
Ocean，其余四组单独折叠。Calm、Breeze、Storm 一次修改 Sea State（分别为 0.5、2、7），与
Preset 一起撤销；不覆盖 Wave Scale、Swell、Optics 或 Foam。四个谱网格为 2048 / 512 / 128 / 64 m，
Swell Wavelength 范围 150–1500 m。透视视图在浪面网格之外接续到地平线，不改变场景相机的裁剪距离。
多于一个激活 Ocean 时停用海面渲染并显示警告。完整海况、
光学与质量设置留在 Inspector，不进入 Scene Context Bar。
在 Optics 中把 `Screen-Space Reflections` 从 1 降到 0，可直接对比场景倒影与环境反射；
0 会跳过该视口的反射 Pass。Simulation & LOD → Shading Debug 中，`SsrHit` 用命中 UV 着色，
未命中为暗蓝色；`SsrConfidence` 显示逐像素的最终置信度。
`WaterlineCoverage` 显示近裁剪面的空气（深蓝）、水体（青绿）和像素覆盖边（白）。
`MediumTopology` 显示从近面出发的光路：空气直达为灰蓝、空气遇正面为绿、水体直达为深蓝、水体遇背面为橙；洋红是水线，纯红是首界面朝向与起始介质矛盾。

Exposure 先显示 Mode（文字分段选择）与 Compensation；Manual 显示
Manual EV，Auto 显示 EV 范围、亮度分位与适应速度；两档共用 Compensation，
切换不清空隐藏值。Auto 用当前视口的场景亮度测光，网格等视口叠加不参与测光；
开启探针可视化时暂停适应，关闭后恢复。

**Ambient Occlusion** 的 Enabled 使用标准 Checkbox。开启后显示
`Radius`（`0.05–1.00 m`，米制 NumberField）和 `Intensity`（`0.00–1.00`）；两者均以
`0.05` 步进、显示两位小数。关闭只隐藏字段，不丢失作者值；非法值在组件内用只读文本提示。
这组参数用于场景配置，不进入快调栏。

**Bloom** 的 Enabled 使用标准 Checkbox。开启后显示 NumberField：
`Intensity`（0–4）、`Threshold`（0–16）、`Soft Knee`（0–1）、`Filter Radius`（0.25–2）。
关闭保留作者值并隐藏子项；非法值使用组件内只读警告。Bloom 是场景级配置，不进入快调栏。

**Anti-Aliasing**、**TAA Sharpness** 和 **Texture Mip Bias** 归项目 `engine.toml [rendering]`。
只在 Settings 的 Project / Rendering 编辑。TAA 开启才使用材质 Mip Bias，且锐度大于 0 才运行 CAS。

## 标准 Checkbox

### 语义

Checkbox 投影产品 owner 持有的布尔状态；需要表达聚合状态时可以投影 indeterminate。共享控件只拥有
方框与状态标记的视觉，不拥有产品值、属性行布局或业务提交。Inspector 与 Project Manager 可以让整行
参与命中，但仍必须复用同一个 Checkbox 视觉核心。

### 视觉合同

- 方框为 `18 × 18` logical px，使用 `SurfaceInset` 暗色内凹表面、`Border` 边框和 `3` logical px 圆角；
- checked 使用居中的 `EditorCheck` 正式图标，图标画布为 `12 × 12` logical px，颜色使用 `Accent`；
  方框不得整块填充 Accent；
- indeterminate 不显示对勾，改为居中的 `8 × 2` logical px `Accent` 短横；
- unchecked 只显示方框，不保留透明图标或额外占位绘制；
- 方框、图标和短横随 UI Scale 缩放。图标与短横的最终像素边界必须对齐，125% / 150% 下不得重新
  使用任意线段拼接对勾；
- Inspector、Project Manager 和后续 canvas surface 不得局部重画 Checkbox。DGUI `BoolEdit` 继续是
  native layout primitive，不作为 canvas surface 的视觉 owner。

### 交互合同

- Checkbox 视觉核心不直接改写调用方状态；调用 Surface 负责稳定命中、disabled/read-only 规则和 typed
  intent；
- checked、unchecked 和 indeterminate 只来自当前 finalized 产品状态。一次用户提交不能在 draw 阶段
  先行改变显示值；
- disabled/read-only 不提交 intent。所在 Surface 可以禁用整行命中，但不得另造一套 Checkbox 外观。

## Editor 命令菜单

### 语义

命令菜单用于从 Chrome、toolbar 或上下文入口组织命令与带状态动作。它不是下拉选择框：菜单项可以执行命令、打开子菜单，或显式改变一个布尔产品状态；菜单本身不拥有该状态。

Owner 是 `editor_widgets::CommandMenu`。`CommandMenuDesc::title` 借用当次绘制的对象名或 `N objects`，为空时省略标题行；标题不建立命中。当前正式消费者是 Editor 主 Chrome 的 11 个顶栏菜单、视口右键、Hierarchy 行 / 空白右键、Asset Browser Add、资产右键、文件夹右键（树 / 网格或列表文件夹 / 内容区空白）以及 Workspace Tab 右键和视口 Show。顶栏与视口 / Hierarchy 右键的条目以 [main-menu.md](main-menu.md) 为准。Asset Browser Add 菜单为 **New Folder** 与 **Import…** 两项，均为可用命令。`Panels` 与 `Utilities` 是分组子菜单，Pane 行的勾选只反馈当前可见性；点击行提交一次 Show/Hide intent。`Reset Workspace Layout` 是普通命令行，不使用强调按钮样式。Asset Browser Filter 不是本族。

### 视觉合同

命令菜单是抬起的浮层，不是 Chrome 的延续，也不是下拉选择框。密度参考专业桌面编辑器，只使用 Duct 主题角色：

- 各层 popup 按本层最长标签、行内 padding，以及本层实际需要的勾选槽 / chevron 槽求宽。普通区域最低外宽 `160` logical px（随 UI Scale）；视口 Show 的区域规则见下方“Viewport Entity Marker”。短标签菜单不得按单词收成细带。同一菜单树里，子 popup 外宽不得小于父层外宽；本层内容更长时可以更宽；
- 所有分组行和命令行统一使用 `PanelTitle` regular 字体，基准字号 `12` logical px，行高 `24` logical px；不得把 `Ui` 19px 字体或 heading 字体用于命令菜单；
- popup shell 使用 `SurfaceChrome` 底板、`SurfacePopupBorder` 边、`4` logical px 内边距、`1` logical px 边框和 `2` logical px 圆角；不使用卡片阴影、胶囊轮廓、大圆角或原生滚动条；外框一次算死，禁止 `autoResize` 把溢出变成滚动条；
- 行内水平 padding 为 `8` logical px；分组行使用右侧紧凑 `EditorChevronRight`，不加粗、不放大，不绘制独立标题底板；子菜单贴父层窗口外沿右侧并对齐该行，不得重叠父层文字或 chevron；
- 右侧余量不足但整个菜单链能放进宿主时，根弹层向左收进宿主，保留子菜单右开与父行对齐；不改变触发命令的场景拾取点。
- 普通文字使用 `TextPrimary`，disabled 使用 `TextDisabled`；
- 行选中高亮画在 4px shell 内边距之内，上下再各缩 `1` logical px，圆角 `2`；hover 与 group open 使用 `SurfaceRaisedHover`，只有 pressed 使用 `SurfaceActive`；高亮以行矩形 vs 指针为准，不得贴弹层边框，也不得铺进滚动条槽；
- 菜单已选状态统一为居中的 `6` logical px `Accent` 实心圆点，随 UI Scale 缩放，不使用对勾；整行文字和背景不得变成橙色。只有本层存在勾选投影的命令时才留左侧同宽状态槽；无勾选投影的菜单不得留空槽。普通 Checkbox 不变（维护者于 2026-10-20 批准）；
- 分隔线使用 `Divider` 的 `1` logical px 中性线，不附加额外标题或大段垂直留白；
- 快捷键列：命令有绑定时在行右侧右对齐显示快捷键文字，`Body`（`11` logical px），颜色 `TextDisabled`；与标签至少间隔 `18` logical px，计入本层求宽；hover 行的快捷键颜色不变。快捷键文字只来自绑定注册表，不在菜单数据里手写；
- 右键菜单可有标题行：写对象名或 `N objects`，`Body`（`11` logical px）、`TextDisabled`、不可命中，行高 `24`，下接一条分隔线；
- Chrome 顶栏 11 个标签 `File` / `Edit` / `Create` / `Object` / `View` / `Scene` / `Build` / `Debug` / `Tools` / `Window` / `Help` 都是字上的芯片，不是通栏选区：高 `24` logical px，在 `44` px 标题栏内垂直居中，宽 = 文字 + 左右各 `6` logical px，圆角 `3`；rest 无底板；hover 铺 `SurfaceControlHover`；open 铺 `SurfaceActive`；菜单上沿贴芯片下沿打开；
- 所有尺寸随用户 UI Scale 等比缩放，字体继续使用主题 runtime 提供的 generation-bound binding。

### 交互合同

- 点击任一 Chrome 顶栏芯片打开菜单；再次点击同一芯片、点击外部或按 Escape 关闭；有菜单打开时指针移到另一芯片直接切换，不需再点击；
- hover 或点击分组行打开相邻子菜单，子菜单沿用同一视觉合同；
- 点击普通命令或状态行只提交一次 typed intent，并关闭当前菜单链；draw 阶段不得直接修改产品 owner；
- 勾选状态只投影当前 finalized 产品状态，不作为 native toggle 真值；
- disabled 行不提交 intent、不画 hover 高亮，仍使用稳定的菜单行几何。原因未在界面上显示时，按 Tooltip 规则补充原因；不重复菜单已显示的快捷键。原因来自命令自身的可用性回答；尚未实现的预留项原因固定为 `Not available yet`；
- 预留项与暂不可用项外观相同，都是 disabled 行；不隐藏、不弹错误。
- 两种视口右键菜单都以完整 `Create` 和一条分隔线开头。只有 `Point` / `Spot` 会因视口放置资格禁用，
  原因显示 `No placement point`；无可编辑场景时复用 `Scene action is unavailable`，
  Play / Simulate 沿用公共禁用反馈。禁用灯放置不改变 Paste 的原始拾取点。
- 当前页面没有正式 Workspace owner 时，`Window` popup 的 `Panels`、`Utilities` 与
  `Reset Workspace Layout` 三个 surface 插槽均 disabled，悬停说明为 `No workspace is open`；
  不得继续投影 Scene pane，也不得提交 pane 或 layout intent。

## Tooltip

### 语义

Tooltip 是附在控件上的只读补充说明：标题、可选快捷键、可选说明。它不接收点击、不抢焦点、不提交 intent。
工具栏、菜单、属性面板和视口按同一顺序决定是否显示：

1. **做对操作必须知道的事直接显示。** 删除、覆盖的后果在确认前说清楚；阻塞操作的状态和修复入口放在发生处；必要格式、单位随输入显示。不能只靠 Tooltip 告知数据丢失或不可撤销的后果。
2. **界面没说、但值得补充的信息才使用 Tooltip。** 无文字图标给名称及已绑定的快捷键；被截断的标题在截断时给全称；禁用且原因未直接显示时给原因和可实行的解锁条件；不明显的可逆行为或跨系统影响给一句说明。
3. **其余不显示。** 不重复完整的可见标签或快捷键，不给 Position、Rotation、Scale 写同义释义；Scale 是倍率，不加单位。

### 触发合同

- 指针在同一目标停稳 450 ms 显示；移开、按下鼠标、滚动、窗口失焦或 Esc 时收起。不设预热或自动超时。
- 拖拽和视口相机捕获期间不显示，释放后重新计时。正在输入的字段不显示自身 Tooltip。
- 已支持键盘导航的目标由键盘聚焦时也用 450 ms，锚定控件，开始输入或执行命令时收起。Tooltip 不消费 Esc，不覆盖所属控件、菜单或编辑会话已有的 Esc 行为。
- 统一时序和绘制归 `editor_widgets::Tooltip`（[duct_tooltip.h](../../../engine/ui/editor_widgets/duct_tooltip.h)）；各区域只提供真实命中、焦点和本控件的说明，保留各自已经登记的视觉和位置。
- 主工具栏、场景工具栏、工具轨和资产浏览器工具栏的纯图标遵守名称提示规则；同一入口在宽布局已显示文字时不重复。Tooltip 在内容上方绘制，不推挤布局。

### 视觉合同

以 ToolRail 既有 tooltip 像素为准，不改变 ToolRail 现有外观：

- 底板为 palette `popup` α248，边框 palette `borderStrong` α210、`1` logical px，圆角 `2`（即 ToolRail 现有 `tooltipSurface` / `tooltipBorder`）；
- 标题 `Body` 字体、palette `text`；快捷键与标题同行右对齐，palette `accentHigh`；说明另起一行，`Annotation` 字体、palette `textMuted`；文字内缩 `9` logical px；
- 宽度：ToolRail 保持现有固定 `174 × 43`；CommandMenu 按内容求宽，最小 `174`、最大 `280` logical px；Global Toolbar 的运行按钮没有最小宽度，按单行文字加两侧各 `9` logical px 内缩求宽。超出最大宽度时省略，不换行；无说明时只有标题行，高度随之收缩；
- Profiler 的 GPU 完整注册名按其规格 §7 使用 `wrapTitle`：仍限制在 `174–280` logical px，标题完整换行，
  高度随标题增长，数值行下移；其他消费者默认关闭此选项，维持原省略规则。换行由 DGUI 文字布局 primitive 提供，页面不手绘第二套 Tooltip。
- 位置：ToolRail 保持现有位置；CommandMenu 在当前 popup 外沿右侧 `7` logical px、与该行上沿对齐，屏幕右侧放不下时翻到左侧；
- 所有尺寸随 UI Scale 缩放。

## Workspace 产品 Splitter

纯 hover / drag 线条由 `editor_widgets::DrawSplitterFeedback` 绘制，Workspace 与 Viewport
共用；调用方拥有命中、capture、cursor 和 intent，recipe 不登记 hit target 或保存交互状态。

Workspace splitter 按产品边界而不是绘制层级分类。Side splitter 包括外层 Side shell，以及 Viewport
到 Main root 水平祖先链上的 Local Side 边界；两者调整同方向 remembered width，Local Side 同时更新
承载它的 `BinarySplit` ratio。Bottom shell 调整 remembered height，其余 Pane tree splitter 只调整自身
ratio。所有类型共享同一套视觉和指针反馈，也都不依赖 DGUI native dock tree。

### 视觉合同

- splitter 分配 `4` logical px 命中区域，该区域在 rest 状态不绘制常驻 surface，继续露出
  Workspace 的 `SurfaceCanvas` backdrop；
- pointer hover 时只在命中区域中心绘制 `1` logical px 的 `BorderStrong` 中性灰线；
- pointer 按下并持续拖动时，中心线使用 `Accent`，宽度增加为 `2` logical px；
- Left-Right split 的 splitter 为垂直线，使用 East-West resize cursor；Top-Bottom split 的 splitter
  为水平线，使用 North-South resize cursor；
- 命中区域、反馈线宽与所有坐标随用户 UI Scale 等比缩放；不得为了扩大命中范围侵入相邻 Pane；
- 不改变 Pane 背景、边框、tab、tag、dock target 或 native dock splitter 视觉。

### 交互合同

- hover 只改变临时 presentation 和 cursor，不提交产品状态；
- pointer press 捕获对应 splitter，drag 期间即使 pointer 离开命中区域也保持 active 橙色反馈和
  resize cursor；
- pointer release 结束 capture；Side splitter 由 `editor::workspace::Session` 根据 finalized Accepted
  topology 提交 remembered width，Local Side 同时提交 ratio；Bottom shell 提交 remembered height，
  其余二叉产品树 splitter 只提交 ratio；
- Panels 外层 splitter 的用户拖动宽度实时停在 `120` logical px，按住时即停止，不在 release 后回弹；
  二叉产品树 splitter 不使用该固定 floor，其拖动范围由 Geometry 根据两个子树的当前 size contract、
  splitter 厚度和可用矩形求解。窗口被动缩放可以临时把产品区域压到用户拖动下限以下且不得报错；
- splitter 不 materialize、产品 interaction disabled 或 region 无面积时，不绘制反馈也不请求 cursor。

## Pane Tab

Pane Tab 是主窗口普通 Pane 叶子的唯一标题与激活入口。单 Pane 和多 Pane 使用同一视觉语言；单 Pane
不会变成第二套 Panel Header。`PaneTabStrip` 统一拥有度量、排列、省略、间距、Tab chrome 和命中；
Workspace Composer 只解析 Pane 产品数据，并把控件返回的稳定 Tab 索引翻译成 typed intent。

### 视觉合同

- 使用 `Body` regular 字体，基准字号为 `11` logical px；
- 上下 padding 各为 `4` logical px，基准总高度为 `19` logical px；
- 左右 content padding 各为 `8` logical px；
- Pane 图标基准尺寸为 `11` logical px，图标与标题间距为 `4` logical px；
- 相邻 Pane Tab 之间保留 `4` logical px 间距；
- 背景只在左上、右上使用 `4` logical px 圆角，左下、右下保持直角；Tab 底边与内容面
  使用同一纵向边界，不留中间缝或额外填充条；
- rest 使用 `TabInactive`，hover 使用 `SurfaceRaisedHover`，active 使用 `SurfaceSelected`；不显示
  Accent rail；
- Tab 宽度由图标、标题和固定间距紧凑求得，不平均拉伸填满 Tab Strip；单 Pane 后方保留
  `SurfaceCanvas` 空白；
- 可用宽度不足时先省略标题，显示身份与命中矩形必须保持一致；
- Pane Tab 不显示 `X`，关闭和恢复走 Window 菜单或对应命令。

### 交互合同

- 按下任意 Tab 只建立 Session-owned pointer gesture；在 `6` logical px 统一阈值内放手才提交激活，
  超过阈值后进入拖动。inactive Tab 不需要先点击激活再开始拖动；
- Pane 内容 availability 不控制 Tab 是否可激活、移动或隐藏。Unavailable Pane 激活后必须在内容区
  显示明确原因，不得把 Tab 禁用到用户无法查看原因；
- 拖动单个 Pane Tab 只移动该 Pane；Tab Group Drag 使用下节独立入口和状态机；
- 单 Pane 拖动期间源位置保留低透明度占位，鼠标右下方持续显示同规格 Ghost；Ghost 复用 Pane Tab
  的字体、图标、紧凑宽度和上圆角，不建立第二套视觉；
- 同组排序只显示一个准确插入线，Preview 期间 Accepted Tab 顺序不变；在合法插入槽放手后由 Session
  原子提交；进入其他 Primary/浮窗宿主时按其明确 Dock Target 生成 Candidate，离开全部已知宿主放手
  创建 Floating Tool Window；Escape 或没有 Prepared Candidate 时取消；
- 产品 interaction disabled 时不产生 Pane Tab gesture 或 activation intent。
- Tab 激活被 Workspace 接受后立即转移逻辑焦点，不要求再次点击内容。点击 Pane 内容或空白区域
  同样聚焦，悬停不转移；工具栏与 Chrome 保留 Pane 记忆。focused 样式只消费 Workbench 的展示投影。

## Tab Group Drag 入口

Tab Group Drag 是一个位于同组第一个 Tab 之前的小型工具入口，用于移动整组 Tab。入口与阈值、
Ghost、Dock Target、Preview、Session 事务和持久化同一路径接入；单 Tab 组不显示该入口。

### 视觉合同

- 只有同一 Tab group 包含两个或以上 Tab 时显示；单 Tab 时完全不显示且不占位；
- 使用 `EditorDockGroupDrag` 六点图标，图标保持 SVG 原始白色，不根据交互状态做 tint 变色；
- rest 状态使用与 Asset Browser 下方工具栏一致的 `SurfaceRaised`，让入口向下视觉连通；
- hover 使用 Editor Undo/Redo 工具按钮相同的 `SurfaceRaisedHover` 暗色底；
- pointer 按下并持续按住时，按钮底使用 `Accent` 橙色，中间六点图标仍保持白色；
- 按钮宽度为 `22` logical px，图标画布尺寸为 `16` logical px；按钮只在左上、右上使用
  `3` logical px 圆角，左下、右下必须为直角；入口必须复用所属 TabBar 的实际纵向度量，
  顶边、底边与相邻 Tab 对齐，图标在该真实矩形内完整居中，不允许用独立高度或经验像素
  偏移补偿；
- 原生 Tab 的 hover/selected 背景不得透过该入口，避免灰色闪烁或与批准状态叠加。

### 交互合同

- 按下入口只建立独立的 Session-owned Group Drag 手势，与 Pane Tab、Bottom Strip Span 互斥；在
  `6` logical px 统一阈值内放手不改布局；
- 超过阈值后移动整个 PaneGroup，保留内部 Tab、active Tab 和顺序；Ghost 用同一套 Pane Tab 皮横排
  只显示图标，当前激活项保持 selected；不得叠层、不得只画一张、也不得复制带标题的整条 Tab 条；
- 丢到同类别组的中心或 Tab 条时插入整段源 Tab；丢到方向 Target 时整组 Split；离开全部已知宿主放手
  直接创建 Floating Tool Window。自己这条 Tab 条上放手、普通空白且无 detach 条件或 Escape 都取消；
  Group 直接 detach/redock 与逐个 Tab 移动后再合并必须产生同一种 topology。

## Floating Tool Window Chrome

Floating Tool Window 是同一 Workspace Pane tree 的原生宿主，不是第二套 Workspace UI。

### 视觉合同

- Chrome 高度 `28` logical px，窗口控制宽度 `36` logical px；
- 左侧只显示 active Pane 标题；右侧只显示 Maximize/Restore 与 Close；
- 控制区只显示 Maximize/Restore 与 Close；标题区不叠加宿主类型副标题；
- active/inactive 复用 Editor Chrome 现有 theme role；底部分隔线为 `1` logical px；
- 窗口过窄时优先保留合法 caption 与 Close，可选控制退让；不得因标题和按钮放不下返回整帧错误；
- Chrome 自身只占一层。浮窗内部单 Pane 不重复标题；Tab Group 保留 Pane Tab，Split leaf 使用既有
  Pane Header/Tab 语言。

### 交互合同

- 原生 caption 只移动整个 OS 窗口；Pane Tab 与 Group Grip 才能改变 Dock topology；
- caption 中按钮区域必须从拖动命中排除；窗口边缘/角继续提供原生 resize；
- Maximize/Restore 只改变 native placement；Close 原子隐藏完整 floating root；
- Close 只隐藏完整 floating root，不改变 Bottom Strip coverage；
- minimum 来自当前 Pane tree emergency minimum + Chrome；work-area 约束必须保留至少 `28 x 72`
  logical px 的可取回 caption；
- 浮窗保持 Primary owner relation，不出现在任务栏、不是 topmost。

## Bottom Strip Span Grip

Bottom Strip Span Grip 是唯一底栏容器自己的宽度选择入口，不属于任何 Pane、Pane Tab 或内部
PaneGroup。无论 Bottom Strip 内部是一个 Tab Group、左右 Split 还是更多合法 Split，外层右上角始终只
显示一个 Grip；Bottom Strip 不存在时该控件完全缺席。

### 视觉合同

- Grip 固定贴住完整 Bottom Strip 外框的右上角，属于该容器 Tab 行最右侧的工具入口，不跟随某个内部
  叶子，不因内部 Split 数量重复绘制；
- 宽度为 `22` logical px；高度必须使用当前 Pane Tab 条的实际高度，顶边、底边与相邻 Tab 对齐，
  不得写死独立高度或用经验像素做纵向补偿；
- 命中矩形仍为 Tab 行最右侧 `22` logical px 宽的整段高度；rest 不画底板和描边，图标直接坐在 Tab
  条画布上。hover 才铺 `SurfaceRaisedHover`，按下或手势进行中才铺 `Accent`；这两态底板只在左上、
  右上使用 `3` logical px 圆角，左下、右下保持直角，底边与 Tab / 内容交界齐平；
- 右上角容器级控制组：Span Grip 紧邻收起/展开入口左侧，收起/展开入口固定最右。两个入口拥有独立
  图形、命中、状态和 typed intent，不把单击与长按复用成同一按钮的两种产品动作；
- 图形使用 `EditorBottomStripSpan`：`16` logical px 画布上的开口朝上底边支架。禁止工作区外框、
  窗口、标题栏、加粗实心底边，也禁止复用 Tab Group Drag 的六点图标；
- rest 和 hover 的图标使用 `TextSecondary`；按下或手势进行中图标改用 `TextPrimary`，不得把图标
  刷成 Accent；
- Bottom Strip 收起后仍复用这一个 Span Grip，不另做第二份收起态 Grip。

### 交互合同

- pointer 按下立即建立 Session-owned Span Gesture 并显示 active 反馈；原地持续按住 `250 ms`，或在此之前
  移动超过 `6` logical px，都会立即显示四个固定 Target。长按不要求任何移动方向；该计时只属于 Span
  Gesture 的显式激活，不复用普通 Pane 的范围走廊、Scope 稳定计时或 Pane Tab payload；
- Target 固定在 Grip 上方，不追随 pointer。四个 Target 的组中心固定，不因 enabled/disabled 或当前
  容器缺席而偏移；顺序固定为 `[V]`、`[L + V]`、`[V + R]`、`[L + V + R]`；图形中的底边
  覆盖条必须直接表达各自范围；
- 四个状态 Target 的 visible rect 固定为 `32 x 32` logical px，hit rect 固定为同中心
  `40 x 40` logical px。该可见尺寸与 Viewport Outer Target 一致；不得随 Local Target 缩成
  `24 x 24`；
- 四个语义槽位始终保留，即使当前 Tool Station 或右侧 Panel 缺席、两个结果暂时具有相同矩形也不
  去重。当前范围是中性 no-op；Policy 或 Geometry 无法兑现的候选显示 disabled，不高亮、不产生
  Preview、不提交；所有槽位都不重排；
- 只有命中 Target 才显示精确 Candidate Preview；Preview 必须等于 release 后提交的完整 Bottom Strip
  最终矩形，并保留底栏内部 Tab、active Tab、Split 树和比例；
- 空白处放手、Escape 或 revision 变化都取消。release 不做邻近猜测；
- Pane Target 与 Viewport Local Target 不修改 Bottom Strip coverage。Viewport Outer Left / Right 是
  例外：为了兑现新 Side 延伸到 Workspace 底部的明确 Preview，同一 Candidate 分别清除左/右 coverage；
  Bottom Strip root 缺席时也更新休眠 coverage；
- Span Gesture 只提交 `bottomStrip.coverage` 并重新求解固定 Workspace Geometry；它不修改 Main/Side/Bottom
  roots、Tool Station 固定位置或任何内部 Tab/Split。若用户在 Outer Dock 后再次选择 coverage，最后
  一次明确操作决定最终覆盖关系，Side 的容器身份不变。

## Bottom Strip 收起入口与恢复条

收起/展开是唯一 Bottom Strip 容器的位置能力，不是 Pane、PaneGroup 或任意 Split 叶子的通用能力。
入口与 Span Grip 组成右上角控制组；收起后整棵底部子树让出高度，只留下一条紧凑恢复条。

### 视觉合同

- 收起/展开入口固定在完整 Bottom Strip 外框右上角最右侧，Span Grip 在它左侧。Bottom Strip 不存在
  时两个入口都缺席；不因内部 Split 数量重复绘制；
- 入口宽度为 `22` logical px；高度必须使用当前 Pane Tab 条的实际高度，顶边、底边与相邻 Tab 对齐，
  不得写死独立高度或用经验像素做纵向补偿；
- rest 不画底板和描边。hover 铺 `SurfaceRaisedHover`，按下铺 `SurfaceActive`（与命令菜单 pressed
  同族）。不得使用 `Accent`：橙底留给 Span Grip / Group Drag 等持续手势入口，避免单击开合被读成
  拖动手势。底板只在左上、右上使用 `3` logical px 圆角，左下、右下保持直角，底边与 Tab / 内容
  交界齐平；
- 图形使用身份 chevron，`16` logical px 画布居中：展开态为 `EditorChevronDown`，收起态为
  `EditorChevronUp`。两枚图标与现有 Chevron 家族同规格（白描边、圆端），经 atlas 与 `AddIcon`
  绘制；禁止 `AddLine` 自绘 V 形，禁止复用 Context Deck 的 filled collapse 图标，禁止复用 Span
  Grip 或 Group Drag 图标；
- rest 和 hover 的图标使用 `TextSecondary`；按下时图标改用 `TextPrimary`，不得把图标刷成 Accent；
- 收起后 Bottom Strip 外框高度等于当前 Pane Tab 条高度，不画 Pane 内容，也不另做一条空白底边或
  overlay。内部左右 Split 仍按列画各自现有 Pane Tab 条，不熔成一条总 Tab 条；
- 恢复条继续使用已批准的 Pane Tab 皮：active、顺序、身份图标和标题都还在。容器级控制组仍贴住
  外框右上角；Span Grip 图形不因收起更换。

### 交互合同

- 单击收起/展开入口只提交该容器的开合，不建立 Drag 手势，也不与 Span Grip 的按住/拖动共用命中；
- 收起把整棵 `bottomStrip.root` 子树作为整体折叠，释放高度给上方相邻区域；这不是关闭 Pane，不改
  Tab 顺序、active 或 Split 结构；
- 点恢复条上的某个 Tab：展开并激活该 Tab。点朝上 chevron，或点恢复条上不属于 Tab / 控制组的空白：
  展开并保持收起前的 active。展开不使用 overlay，按记忆高度恢复完整结构；
- 收起状态下仍接收合法 Utility Tab 合并；不提供局部 Split、整棵底部子树 Split 或无法兑现的展开
  区域 Split Preview。Preview 只画恢复条中的 Tab 插入槽或目标 Group 高亮。

## Dock Target、范围反馈与 Dock Preview

Dock Target 和 Dock Preview 使用 Editor Graphite 的克制工业风格。Target 外壳使用暗色抬升表面、
`1` logical px 边框、`5` logical px 圆角和轻微阴影；内部轮廓矩形与方向块分别适配 `24 x 24`
的 Pane/Local 外壳和 `32 x 32` 的 Outer 外壳。普通状态使用 Graphite 中性色；高亮状态只使用主题
`Accent`（Duct Orange）及其透明度变体，内部图形使用主文字色。不得引入第二种暖橙、ImGui 蓝色
或局部硬编码品牌色。Dock Preview 使用同一 `Accent` 的低透明度填充和 `1` logical px 实线边框，
并严格覆盖 Session 发布的最终 Preview 矩形。

### 交互几何合同

- 普通 Pane Tab 和 Pane Group Drag 只按指针当前命中的直接宿主选择目标：同类别普通 Pane 叶子，或
  由字面 `viewportLeaf` 求出的 `viewportDockHostRect`。局部 Pane、状态栏和 Bottom Strip 不算
  Viewport；没有延迟激活、边界滞回或透明穿透；
- 指针落在跨类别 Pane、Tool Station、Bottom Strip 外壳空白、普通工作区空白、状态栏或窗口边缘时，
  不显示普通 Dock Target，不把该区域当成透明层继续寻找其他宿主；
- Pane Target 与 Viewport Local Target 的可见矩形固定为 `24 x 24` logical px；Viewport Outer
  Target 的可见矩形固定为 `32 x 32` logical px；三者实际 hit rect 均固定为同中心的
  `40 x 40` logical px。`4` logical px 是相邻 hit rect 的最小空隙；visible rect 和 hit rect 必须
  独立计算；
- 普通 Pane 叶子使用以叶子中心为原点的中心、左、右、上、下固定十字槽位。被 Policy 拒绝的槽位
  以 disabled 状态保留时，其余槽位不重排；
- Viewport 使用 Local L/R/B 与 Outer L/R/B 六个固定槽位。Local 中心距为 `44` logical px，Outer
  中心距为 `88` logical px：Left / Right 沿横轴排列，Bottom 沿纵轴排列。槽位先确定 hit center，
  再按 Local `24 x 24`、Outer `32 x 32` 绘制；尺寸差异不得改变 center。整个模板以
  `viewportDockHostRect` 居中，不能按 `mainWorkAreaRoot`、状态栏或 Bottom Strip 矩形居中；
- Local 使用 `3` logical px 方向条和普通内框；Outer 使用 `7` logical px 方向条和加粗内框。两组
  共享同一颜色与高亮语言，但必须能直接区分；
- Policy 或完整 Candidate 判定不可用的槽位保留在原位并绘制 disabled；不能删掉两个槽位后把剩余
  目标偏到一侧，也不能因可用性变化重排；
- 直接宿主变化时立即清除旧 target highlight 和 Preview；只有命中合法的可见 Dock Target 才能产生
  高亮和最终 Preview；
- 同一时刻最多一个宿主、一组目标、一个高亮目标和一个最终 Preview。Geometry 不缩小、夹紧或重排
  目标；六个 Viewport hit rect 无法完整容纳或发生重叠时整组安全缺席；
- 所有坐标和尺寸以逻辑像素定义，并随 Editor UI Scale 换算。

### 产品语义

- 普通 Pane 按类别和 capability 显示中心 Tab 合并及合法方向；Pane 内操作继承目标 Pane 的容器身份；
- Viewport Local L/R/B 永远 Split 字面 `viewportLeaf` 并留在 `mainWorkAreaRoot`。Local Bottom 与
  Bottom Strip 是否存在无关；已有 Viewport-owned 直接下方分支时 Local Bottom disabled；
- Viewport Outer L/R/B 分别修改 `leftSideRoot`、`rightSideRoot`、`bottomStrip.root`。Outer Target
  指向源 Pane 当前所属容器时 disabled；容器内部排布使用 Pane Target；
- Outer Left / Right 接收具备 Split capability 的 Panel 或 Utility；Outer Bottom 只接收 Utility；
- Outer Left / Right 必须让对应 Side 延伸到 Workspace 底部，因此同一 Prepared Proposal 分别清除
  Bottom Strip 的左/右 coverage，并在 Preview 中同时显示 coverage 的最终结果；
- Local Left / Outer Left 共享左侧 remembered width，Local Right / Outer Right 共享右侧 remembered
  width。同方向 Preview 的 Side Column 宽度一致，Outer 只增加 Workspace 底部纵向范围；Candidate
  Column 的 usable minimum 更大时，直接 Dock 与 Tab/Group 合并都在同一 Candidate 中提升对应
  remembered width；remembered width 是首选值，临时空间收紧只能改变本次实际宽度，不能写小记忆值；
- Side Target 使用完整 Candidate 做方向无关的容量判断：现有 Side 与 Main 内相邻分支可压到当前
  size tier minimum，Tool Station 与 Bottom Strip 不参与横向借空间；当前 ratio 或首选宽度暂时放不下
  不能提前禁用 Target；
- Bottom Strip root 缺席时，Outer Bottom 创建 root 但复用现有 coverage、collapsed 和
  rememberedHeight；
- 现有 Pane 叶子的中心合并、方向 Split 和 splitter resize 保留其容器 root membership。只有明确选择
  另一 scope target，或命中另一个容器中的 Pane leaf，才改变容器身份；
- Pane Target 的方向 Split 与 Local Bottom 以 50/50 为偏好，按移动后两边各自的 minimum 夹紧；
  空间不足时在同一宿主重排，再使用紧凑下限。浮窗可在提交时扩到 monitor work area 内最小足够尺寸，
  主窗不自动改变 OS 尺寸。Hover 只显示候选，不拉伸窗口；中心合并、方向拆分与 scope 语义不互换。
  Viewport Local Left / Right 不使用半屏规则，而以对应 Side remembered width 为首选；首选宽度放不下
  时使用 Column minimum 与首选值之间的最大可行宽度。只有 Column minimum 超过 Side 最大宽度，或
  完整 Workspace 的活动 minimum 仍放不下时 Target disabled；
- target highlight、Tab 插入线与 Preview 必须表达同一个 PreparedProposal；离开目标立即清除两者；release 时
  没有 PreparedProposal 就取消，不能从邻近宿主猜测或补投；
- 宿主判定、目标集合与 PreparedProposal 属于 `editor::workspace::Session` 的 Interaction 状态；Geometry
  只输出无状态矩形，Immediate Dock View 只绘制并回传 typed intent，不得各自保存第二份交互真值。

Bottom Strip Span Grip 保留 Main、LeftAndMain、MainAndRight、Full 四个固定语义槽位，每个 Target
可见 `32 x 32`、命中 `40 x 40`。Span Gesture 与 Dock Gesture 不共享宿主或手势状态；但 Outer
Left/Right 的 Prepared Proposal 必须按产品合同原子更新 coverage，不能把 Side 几何与 coverage 拆成
两个先后提交。

## Editor Settings 模态

[已批准布局和控件映射](settings.md)。File 的 Project Settings… 打开 Rendering，Edit 的
Preferences…（Ctrl+,）打开 General，Global Toolbar 的齿轮打开本进程最后访问页，首次打开 General。
齿轮在模态打开时保持选中，不显示第二套缩放菜单。

- `StructuredModal`：732 × 488 logical px（按可用面积夹紧、按 UI Scale 缩放一次），头脚各
  44 px、侧栏 156 px。模态外框 6 logical px 圆角；头脚与侧栏边界用单像素分隔线。
  标题栏可拖动，关闭 × 默认灰色，悬停时红底白叉。Header 使用 `SearchField(ModalHeader)`：输入聚焦后整圈 Accent，Utility 图标清空；点分类也清空。
- `Row(Navigation)`：PROJECT / EDITOR 下的分类使用圆角选中底，左侧 Accent 条上下各内缩 4 px。
  每页分类显示功能图标，选中图标用 Accent。仅 Settings 正文使用 `DrawFormGroupHeading` 的常规大小写标题；仅相邻组之间绘制单像素分隔线，滚动条预留 11 logical px。
- `Select`、`NumberField`、`SegmentedControl`：跨页搜索只显示可见项，结果标注来源页。
  AA、Exposure Mode 和 Mobility 共用等宽文字分段 recipe。Settings 与 Inspector 的下拉框、分段选择统一采用 SurfaceInset，选项保持橙色描边。只读路径使用 TextSecondary，与标签同色，不画底条。
- `Button(Dialog)`：页脚仅有右对齐的 Reset Page（Secondary + Normal），采用工作区页签的凸面 recipe、Duct 橙（Accent）底和深色图文；禁用的 Reset Page 降低底色亮度、去掉浮雕。复位槽紧邻值控件（有 Restart 时位于标签右侧），
  只对偏离默认的可复位值出现 Utility 图标。不在表单中铺说明文字；Restart 标签
  的原因通过 `DrawStandardTooltip` 获得。

## Asset Browser 操作与状态

维护者于 2026-09-05 授权本任务按现有 UI 风格自行落实交互细节，AB-1～4 完成后统一人工验收。

- Import 使用 Asset Browser toolbar 的 raised 命令按钮（与 Add→Import 同一动作）；Refresh 使用
  搜索框左侧的扫描图标。扫描中禁用 Add / Import / Refresh 的重复提交。紧凑布局的 Import 使用
  同族安静图标按钮。
- 工具栏面包屑放不下时从左侧折叠：保留 Content 根与当前目录，中间连续段合并为不可点击的 `…` 段，
  优先保留靠近当前目录的段；仍放不下时再省略根；当前目录始终显示，超出部分在 Refresh 左侧裁剪。
  紧凑布局不显示面包屑。
- 状态用中性文字，列表增加 Status 列，网格在名称下方显示类型与状态；产物登记不表达 Loaded。
  成功导入与 Scene 的 status 留空；`Untracked` 只用于可导入但未登记的外来源。
- 用户在 R0 实测后否决原设计：内容区不绘制信息浮层。操作反馈与诊断使用产品状态栏左侧
  “选择 / 工具”之后的只读消息位置，反馈优先，过长尾部省略；右侧文档、工作区、就绪状态
  位置不变。沿用现有字体与颜色，反馈生命周期由 AssetBrowserSession 持有，状态栏不保存或
  清除消息。无诊断的成功操作在完成边界写一条 Info，失败写 Warn；导入有告警时，状态栏只显示数量，明细逐条以 AssetBrowser/Warn 写入 Output Log。不在绘制时写日志。
  选中资产的项目相对路径显示在内容标题行右侧，过长中间省略；没有选中时不显示。
  Baked Reflection 例外：这里显示逻辑归属 `Scene / Probe`，不是磁盘路径。
- 空目录与搜索/过滤无结果使用不同文字；首次扫描失败保留可重试入口。
- `Sort: Name` 使用自然排序，连续数字段按数值比较；数值相等时按名称原文、同名时按稳定身份
  确定顺序。`Sort: Type` 保持既有类型和名称排序规则。
- Content 主区闲置（无搜索、Filter=All）先显示当前目录的直接子文件夹，再显示该目录的父卡：
  一份导入源一张父卡（根 Mesh）；展开后材质/贴图作为标准尺寸子卡紧跟父卡排进同一个流式
  网格，不成为独立文件资产。登记的附属源文件在内容、搜索和左树均不显示。搜索或类型过滤
  范围是当前目录及子孙；命中子资产时摊平到内容区，并显示相对当前目录的路径。网格/列表单击
  选中文件夹，双击或 Enter 进入；树单击仍选中并进入。Backspace 回到上一级。消费与左侧树相同
  的目录数据和导航 owner。搜索匹配文件夹名称，子文件夹不受资产类型过滤影响。
  标题分别统计文件夹和资产，空目录提示依据两者共同判定。内容头只统计当前目录，不绘制分组说明。
-   网格中的文件夹使用 `EditorAssetFolderPreview`（内容区尺寸）与居中名称，长名称中间省略；树与
  列表使用 20px `EditorAssetFolder` 角色（约 16–20 logical px），不得把 20px 拉到卡片预览尺寸。
  源树 Trash 节点使用 20px `EditorAssetTrash`，不得画成文件夹。贴图行使用 `EditorTexture`，
  不得复用 Asset Browser 窗口图标。Scene 资产沿用单色 `EditorSceneRoot`，不使用彩色工作区页签图标。
  网格文件夹使用相同的正方形预览区域和标题基线，但常态无底色，54 logical px 图标居中。
  悬停只高亮整卡；选中整卡使用 `surfaceSelected` 与 Accent 描边。
- Import 支持 glTF/GLB 模型及 Radiance `.hdr`；HDRI 以 `HDRI Environment` 与
  `EditorEnvironment` 图标显示，使用普通类型占位。它的拖放只指派 Inspector 的 HDRI 槽，不执行视口放置。
- Import/Reimport、资产 Rename/Move、Trash/Restore 复用命令菜单、owner-window 文件选择器
  与标准对话框。文件夹 New Folder / Rename 走就地命名 recipe，不进入资产对话框。动作角色和危险操作后果继续服从本目录的 Action Semantics。
- 右键资产先选择该资产，再打开该对象的命令菜单：活源为 Reimport / Rename / Move / Delete；Trash
  视图条目只有 Restore。右键文件夹先选择该文件夹，再打开文件夹菜单（New Folder / Rename / Delete）。
  Content 根菜单只有 New Folder，省略 Rename / Delete。内容区空白右键打开针对**当前目录**的菜单
  （New Folder / Import…）。菜单 label 只有命令名；该对象没有的命令省略，不把诊断写进字。扫描中
  仍显示同一组命令并禁用，原因走底部反馈。删除入口显示 Delete，确认按钮
  使用 DestructiveCommit。文件夹 Delete 先 `PreviewTrashFolder`，确认框列出文件夹名、按类型分组
  的条目和挡删除的外部引用者路径，确认后才 `TrashFolder`。活的 Content 目录不显示
  `presence == Trashed` 行；源树在 Content 旁有虚拟 **Trash** 节点（不是 Content 文件夹，也不把
  `.duct/trash` 画进 Content），树行使用 `EditorAssetTrash`，从该视图按条目 Restore。
  业务操作仍执行引用检查和可 Restore 的 Trash 归档。网格展开三角画在预览左上角的底板上，
  类型说明不是热区。网格从展开父卡到最后一张子卡共用现有 surface 底色带，换行时每行各画
  一段，所有网格单元格尺寸一致；不绘制向下增高的子面板。列表和左树保留缩进子行。
  展开三角、意图和 session 状态沿用，不新增 popup / 下拉。贴图标题为“材质名 · 用途”
  （Albedo / Normal / MetallicRoughness / Emissive / Occlusion），空材质名沿用原有标题。
- Reflection Probe 是场景组件；烘焙结果资产的类型名为 **Baked Reflection**。
  Scene 父卡沿用现有展开三角，默认折叠；结果按 recipe 的 `sourceScene` / `probeId` 归组，
  名称取探针名，不解析文件名、不展示内部 UUID。树、网格和列表共用这份分组；搜索/过滤命中结果时
  摊平显示，位置和选中标题为人类可读的逻辑归属。Scene 同名时附所在目录；同场景探针同名时
  用 Hierarchy 路径，仍同名或多个历史结果再附显示序号，不改实体名或资产身份。
  当前作者 Scene 的未保存改名及 Undo 即时反映；未打开 Scene 读保存的实体名录，目录刷新时后台读取，
  不打开文档、不加载资源。缺失或损坏时保留 `Missing Scene` / `Missing Probe` 条目和具体诊断，
  诊断走选中后的既有状态栏。只含已归组结果的物理目录不重复显示，混有用户文件的目录保留。
  Baked Reflection 的 Rename/F2 禁用，名称在 Hierarchy 改；Move/Delete/Restore 沿用原资产管理、
  引用检查和确认框，删除确认显示逻辑名称，显式 Move 路径输入仍使用真实磁盘路径。
  Clear Baked 仅解除引用，不从 Browser 删除结果；历史结果不按同名合并。归组是展示关系，
  不是 Scene 的持久 subasset；不改 recipe、sidecar 或文件名。无新缩略图或独立打开工具。
- Texture 资产和贴图子卡在缩略图 Ready 时，按原图宽高比居中显示实际图像；Mesh 显示携带导入材质的
  网格，Material（含子资产）显示内置球体上的材质。1:1 图像铺满预览井，其他比例居中且不拉伸；
  资产标题中间省略，二级说明尾部省略。Pending / Unavailable 与没有预览的 Prefab / Scene 等采用
  同一模板：暗井、居中弱对比类型图标、井底 2 logical px 类型色条。surface 只显示产品传入的
  UI 纹理句柄、UV 和状态，
  并回报可见卡片身份；后台读取、缓存、GPU 上传和离屏预览由产品 owner 调度。预览使用专用 world
  和输出，不进入编辑场景或四个视口槽；网格及材质缩略图只在会话内缓存，与贴图共用一张图集。
- 资产拖放使用现有 Viewport 放置政策；表面只提交意图，合法性和 Scene 命令由业务 owner 处理。
- 原生拖拽提示使用 Body 字体、中性色背景和边框，长名称在 240 logical px 内中间省略；原生
  放置目标框消费主题 Accent 橙色，字体、间距和边框随统一 UI Scale 缩放。

Asset Browser 的 F2、Ctrl+Shift+N、Enter、Backspace 和文件夹 Delete 由 Workbench 按已确认的
Pane 焦点分发，表面不查询全局业务按键。菜单绑定打开时的真实文件夹 / 资产身份；目标消失即取消。
Import Asset… 与 Ctrl+Shift+I 不依赖 Pane 焦点，统一经 ProductSurface::QueuePaneAction 送到
AssetBrowserSession；当前目录须在 Content 内且 importAssets 可用，modal / NameEdit 阻断。
Filter 共用普通下拉的 popup 绘制并使用原生 Popup 输入占用；菜单关闭键不继续触发下层动作。Delete Folder
仍须点击明确的 Delete 按钮，默认场景删除保护继续有效，失败摘要显示在对话框、完整错误进入日志。
Console 命令框的 Enter、Tab 与上下历史键使用该原生控件的按键结果，搜索框不触发 Console 命令。
Inspector、Console 与 Output Log 中的 Delete 不向场景删除透传。

## Asset Browser 文件夹命名

Asset Browser 文件夹创建与重命名使用现有 `dgui_controls` 文本输入（`dgui::TextInput` /
`DynamicTextInputDesc`），登记为就地命名 recipe，不是第二套模态，也不走 `assetPathForm`。

- 入口：Add 菜单、树 / 文件夹 / 空白右键、**Ctrl+Shift+N** 创建；**F2** 重命名已选中的非根文件夹。
- New Folder 立即在当前目录创建 `New Folder`（冲突则为 `New Folder (2)` …）；catalog 接纳后按
  stableId 选中该文件夹并进入同一输入框。pending 编辑跨 catalog revision 存活。
- Enter 或失焦提交到 `ProjectAssets::RenameFolder`（含非空目录，一次事务更新 locator）。
  Esc 取消编辑：首次创建编辑保留磁盘上的 `New Folder`；已有文件夹还原为提交前名称。
- 空名 / `.` / `..` / 分隔符 / 冲突：留在编辑、底部诊断说明原因、磁盘保持提交前名称。
- 扫描中不提交；提交进行中禁用文件夹命令。资产 Rename 已使用同一就地输入框，Move 仍走现有路径表单。
- 同一文件夹在树和内容区同时可见时，只提交一个原生编辑框，另一处展示草稿；Delete / Ctrl+Z
  归原生文本编辑，Escape 只提交一次取消。F2 后排队的编辑键等待原生焦点完成再处理。

## Hierarchy Scene 树

Scene 树使用 23 logical px 行高，行起点为 `8 + depth × 14`，类型图标 15 logical px。
Scene Root 可折叠、可接收根级投放，不参与选择，也不画眼睛或锁。
Manual 直接显示场景根序和兄弟序；按名称/类型排序或过滤只改变视图，只允许落入目标成为子级。
名称排序不区分大小写，同名按原始文本决胜。搜索以淡白底、亮白字标记显示文本中的匹配段，输入框右侧 × 与输入框内
Escape 清空。面板聚焦时 Ctrl+F 聚焦搜索；非输入态下方向键沿可见实体行选择、折叠或展开，
选择变化时将目标行滚入视区。
拖拽使用 DGUI 输入和 Canvas：4 logical px 起拖、行上中下三个插槽、36 logical px 根级留白、
400 ms 悬停展开、28 logical px 边缘滚动带。中区将源变为子级，画整行 12% 橙底和 1 logical px 橙框。
上、下区插在目标分支之前、之后，保持为目标的兄弟节点；目标已展开时，下插入线画在整棵可见分支之后。
插入线为 2 logical px，左端为空心圆环。
拖放仅在合法且实际改变位置时进入一次 Undo。拖拽浮标在前景层绘制，仅显示图标、名称和额外成员数。
眼睛与锁的局部状态独立于祖先；祖先开启任意一项时只向下继承。继承锁指向锁源，点击时锁源图标闪橙
500 ms。锁定导致投放被拒绝时，松手后定位锁源并闪烁。锁定子孙不阻止编辑未锁父节点，只阻止会移除子孙的 Delete / Cut。
Scene / Layers / Sets 复用标准纯文字 Tab；当前项亮字、底部 2 logical px 橙线，不铺选中底板。
Layers / Sets 显示可折叠的两级树；组头复用 Tree Row 的选中底色与左橙条，成员数在动作列前用 Annotation 徽章显示。
三页均只用箭头点击展开或折叠，标题点击不触发展开；箭头在释放时切换，不改变场景选区。Scene 的 `Alt` 点击递归。
过滤时匹配分支默认展开，可单独收起；退出过滤恢复原展开状态。
Scene 标题单击选择实体、双击定位实体；Scene Root 标题不选择、不展开。Layers / Sets 组头单击只聚焦组，双击或四角勾选按钮选择成员。
集合身份和选成员按钮共用原生图集的 `EditorSelectionSet`。
组头动作列固定为加、减、选成员、眼睛、锁。未过滤时拖组名至另一组标题的上半或下半，组和成员一起重排；
插入线在目标分支前或后。顺序随场景保存，可撤销；Default 固定第一。拖成员到另一组仍只改变归层或集合成员关系，目标用整行投放框；
成员行 × 和组页 Delete 绝不删除场景实体。Layers 的 7 logical px 圆色点打开六色场景图层色板，Default 不改名、不改色、不删除。
底部保留 22 logical px 选区条；组头和成员的键盘焦点独立于场景选区。继承的图层锁定位到 Layers 的锁源行。
Scene 行菜单的 New Set from Selection 用当前选区创建集合。Inspector 在身份栏用标准 Select 选择归层；
跨层多选显示 Mixed，选择后批量归层。

## Hierarchy 实体就地命名

Hierarchy 行复用 Asset Browser 的 `dgui::TextInput` / `DynamicTextInputDesc` recipe，在 label 区域
绘制 Body 输入框。F2 编辑主选中行；Edit / 视口 Selected / Hierarchy Row 菜单仅在单选时可用。
输入框使用透明背景，延续行的选中底色；文字与普通 label 垂直居中对齐，内边距随 UI Scale 缩放。
开始编辑展开祖先与场景根，并按现有滚动偏移把行置于可见区域，聚焦且全选草稿。
Enter 或失焦提交，Esc 取消；失败保留草稿并重新聚焦，完整错误进入 Output Log，不中止整帧；
目标删除或文档切换静默结束编辑。
首尾去空白，允许重名且不限长度；空名或名称不变不新增撤销步。

## Scene Context Deck 多选标题

- 状态：待接线。Scene Context Deck 的多选标题尚未接通，当前仍显示工具标题；本条仅登记目录，不改变产品。

## Viewport 分格 Splitter

- Owner：ViewportController 持有各预设已提交比例与临时捕获手势；ViewportWorkspaceState
  持久化比例。Pane Surface 计算实时几何、组合交互并提交 intent，dispatcher 是唯一提交入口。
  capture 不进入跨帧 pane 几何；几何排除共用 `PaneGeometry::ContainsSplitter`。
  按下时的比例与指针锚点归 Controller，拖动按位移计算，返回按下位置精确保留原比例。
- 引用“Workspace 产品 Splitter”的视觉合同：gap 中心两侧共 4 logical px 命中区，静止无
  surface；hover 为中心 1 logical px BorderStrong，拖动为 2 logical px Accent，均乘 UI Scale。
- TwoColumns 调 x，TwoRows 调 y；Three 调列 x 或右列 y；Four 共用十字 x / y，竖线调 x，
  横线调 y，中心交叉区同时调两轴。Single 没有 splitter。
- 竖线使用 EW、横线使用 NS、Four 中心使用双向 resize cursor。按下捕获，离开命中区继续
  拖动；松手提交一次，双击只复位命中的轴为 0.5 并提交一次。切布局、失焦或 disabled 取消。
- 拖动下限为每格 120 logical px（乘 UI Scale）；可用范围不足时使用可行区间。
  被动缩窗仍按记忆比例布局，不更改持久值、不因低于拖动下限报错。
- splitter 优先于画面：hover、按下、拖动与滚轮排除点选、gizmo、放置、资产拖放、右键菜单、
  active 槽位切换与相机导航。disabled 或无面积时无视觉反馈和 cursor。

## Viewport 布局与投影选择

- Owner：ViewportController 持有布局、四个稳定槽位的相机、渲染模式与 active 槽位；Scene Viewport
  Surface 组合控件与分格内容并提交 intent；`ContextIconDropdown` 家族拥有 trigger 视觉，
  `SelectPopup` 拥有候选项浮层交互与视觉，均不保存产品值。
  Surface 绘制要求真实 DGUI Context，不保留无交互的手绘 dropdown 分支；同一次 pane
  绘制的 chrome 命中与控件绘制共用已测量的控件几何。
- 布局入口使用上述 `ContextIconDropdown` 家族的固定 `ViewportLayout` SVG 加 chevron，
  表示打开布局选择，不随当前预设变化；popup 候选项显示各自分格 SVG、不显示文字列表。
  枚举为 Single、TwoColumns、TwoRows、Three、Four；
  TwoColumns 左右并排，TwoRows 上下排列，Three 左侧整块、右侧上下两块，Four 为 2 × 2。
  Three 的大视图默认 Perspective。布局依次显示稳定槽位 0 至 N−1，不重排相机身份。
- 布局 trigger 和图标候选项没有可见文字，按 Tooltip 规则显示名称；有文字的相邻视口菜单不重复名字。
- 每个 cell 左上角使用同一家族的当前文字加 chevron 内容，选项为
  Perspective / Top / Front / Left / Right；允许多个槽位选择相同投影。Right 从 +X 看向 -X，
  Left 从 -X 看向 +X；两者网格均为 ZY，平移方向按视角镜像。四视图默认为
  Perspective / Top / Front / Right。
- 投影右侧为同一家族的渲染模式文字加 chevron，不显示图标；菜单分为 SHADING（Lit、Wireframe）和 LIGHTING
  （Direct Lighting、Indirect Lighting、Ambient Occlusion）。分别对应 Normal、Wireframe、
  IndirectOff、IndirectOnly、AOOnly，按钮显示当前模式名，单选互斥，按钮状态沿用现状。
  分组标题使用 Annotation 字体、TextSecondary，与候选文字左对齐，不加底板或分隔线；
  标题上下各留 4 logical px，后续组前额外留 4 logical px。标题计入测量，不建立候选ID、
  命中或选中状态；每组首项通过 sectionLabel 提供标题，其余候选留空。来源诊断项仅在对应生产者功能实现后加入。诊断选择按槽位、Editor/Play 分开，
  只放内存；选择 Lit/Wireframe 清除当前世界的诊断选择。
  默认按稳定槽位指定：槽 0 为 Lit，槽 1/2/3 为 Wireframe，与布局预设无关。
  不支持线框的设备禁用 Wireframe 候选项；已存 Wireframe 的槽位保留存储值，渲染请求、
  trigger 文字与 popup 选中点均生效为 Lit。此时选择 Lit 会真正把存储值改为 Lit。
  能力拒绝在产品 dispatcher，控件仅解释 disabled 事实，Controller 不绑定设备能力。
- 播放 / 暂停 / 停止没有产品 owner，移除这组占位及其 chrome 命中区域；顶部各 cell
  的投影行与右上布局入口使用同一 18 logical px 行和垂直基线，不因中央占位换行。
- trigger 引用 `ContextIconDropdown` 家族的 Viewport 区域视觉：18 logical px 高、Body 字体，
  常态透明、无常驻描边。投影和渲染模式文字左对齐，宽度由实际字体测量加左右各 4、文字 / 箭头间距 4、
  7 px chevron 求得；布局为 18 px SVG、间距 5、7 px chevron、左右各 5，共 40 px。
  工具栏左 / 上边距为 8，各控件相隔 4。每格始终显示投影与渲染模式，只有 active 格显示
  Show 开关菜单和 Camera 既有占位；其图标为 12、图文间距 4、左右边距各 4，与 trigger 共用
  行高和垂直基线。两种文字 trigger 的宽度均为实测文字宽 + 19 logical px。
- 布局 trigger 距整个 viewport 右边 10 logical px，绘制和 chrome 命中使用同一矩形；
  不保留无产品行为的 Panel 占位图标，也不为它预留空间。
- hover 使用 TextPrimary 的 31/255 alpha，pressed / open 使用 51/255 alpha，
  不使用实心黑底或橙色下划线；常态文字 TextSecondary，交互文字 TextPrimary，disabled
  使用 TextDisabled。键盘 focus 使用 BorderStrong 的 128/255 alpha 细轮廓。
- popup 复用 `SelectPopup` 的 24 logical px 行、Body 字体与 4 px 外壳内边距，Viewport
  区域外壳使用 SurfaceSelected 的 153/255 alpha、BorderStrong 的 56/255 alpha 细边框、
  圆角 3；不模糊背后的场景。投影与渲染模式菜单共用 SelectPopupRegion::ViewportText，
  左锚定、最小外宽 112，按最长标签加左 18 / 右 10
  行边距求宽；布局菜单右锚定、外宽 64，18 px SVG 居中，无文字或 tooltip。
  菜单距 trigger 下沿 4，行 hover / pressed 使用同 trigger 的半透明灰，选中只显示 4 px
  Accent 状态点，不铺实心选中底。所有尺寸随 UI Scale 缩放。
- 固定布局入口及五个候选项的 SVG 形状以已确认图稿为准，使用中性白源与运行时 theme tint，经正式 manifest、
  atlas 和 `Canvas::AddIcon` 绘制；禁止以 canvas 线段拼分格图。active cell 使用现有 Accent
  边框，其他 cell 使用 BorderStrong，不新增色彩语义。
- 打开、取消 popup 不改变产品值；选择提交 `SetLayoutIntent`、带槽位的
  `SetProjectionIntent` 或 `SetRenderModeIntent`，投影和渲染模式各用 surface 自有枚举，
  dispatcher 映射到产品类型。投影和渲染模式选择不改变 active；布局收起 active 槽位时
  激活槽位 0；相机和渲染模式保留以便再次显示。
  投影切换围绕相机显式观察点，透视距离与正交高度按当前 vFOV 换算，保持观察点处的画面尺度；
  Frame Selected / Home 更新观察距离，正交平移只沿观察平面、缩放只改变正交高度。
- 画面上的点击、导航、缩放、资产拖放激活对应槽位，F / Home 作用于 active；标准控件的
  chrome 命中不触发画面点选。正交视图只平移和缩放，不旋转。

## Viewport 变换读数

移动、旋转和缩放的实时读数由 DGUI 的 gizmo 适配层绑定 Body 字体与 TextSecondary 颜色，
字号消费当前 UI Scale。每次绘制结束恢复原生字体与 gizmo 样式；变换计算和输入所有权继续
沿既有 gizmo 路径执行。

## Asset Browser Filter 入口

Asset Browser Filter 是带状态的过滤命令入口，不是普通下拉选择框：

popup 外壳与选项行同普通下拉，入口仍保持图标按钮。

- trigger 使用现有 Asset Filter 图标；过滤生效时由同一图标入口表达 active 状态；
- 点击图标展开过滤菜单，候选项为 All assets、Static Mesh、Scene、Material、Texture；
- 选择 `All assets` 是清除过滤的唯一菜单动作；不得再增加独立文本 `x` 清除按钮；
- Asset Browser Sort 仍使用普通下拉选择框，Filter 的图标入口不得扩散到 Sort。

## Editor 工作托盘默认高度

Scene Workspace 的 Asset Browser / Console / Output Log 共用底部工作托盘。默认打开 Asset Browser
时，托盘使用 `420` logical px 的首选高度；Asset Browser 的最小高度为 `260` logical px。两者随
用户 UI Scale 缩放，用户仍可通过 splitter 在约束范围内调整高度。展开状态的最大高度按
`max(preferred, min(560 logical px, hostHeight * 45%))` 求解；host 空间不足时使用统一
effective-minimum 等比压缩规则，不单独发明 Work Tray fallback。

Context Deck 展开/折叠分别固定为 `263` / `40` logical px，不提供 splitter 拉伸。Hierarchy 与
Inspector 所在右侧 stack 以 `334` logical px 为默认 remembered width，以 `520` logical px 为最大宽度；
用户 splitter drag 的 `120` logical px floor 属于 Workspace outer interaction policy，不是 pane catalog
minimum。surface 不得另建局部 clamp 或维护第二份尺寸常量。

字体和图标的物理像素吸附只消费当前 UI generation 的 `UiScaleEnvironment`；surface 不得再次从
native UI 全局状态查询 framebuffer scale，也不得建立局部 DPI policy。

## Output Log

- 工具栏沿用 Work Tray 的 Select、Search 和文字按钮。Error、Warning、Info、Debug 分别切换，
  前三项默认开启，Debug 默认关闭；各按钮显示暂停／清除窗口内的原始条数。选中标记分别用
  Error、Warning、Info、中性色。窄空间工具栏换行，不让搜索框覆盖按钮。
- TIME、SEVERITY、CHANNEL、MESSAGE 使用同一组列边界。每列独立裁剪，超宽文本使用尾部省略；
  只有 CHANNEL 实际被截断时，悬停才显示完整频道名。列表为 Work Tray scrollbar 保留独立 gutter。
- Collapse 默认开启，在过滤结果内按级别、频道和正文合并，保留最近一次的时间与诊断，重复条数用
  右侧中性 `×N` 徽章显示。关闭后恢复原始时序。状态栏分别报告显示行数、原始总数和 Error／Warning
  数量；Collapse 不改变计数。Verbose 不进入此面板。
- 点击任何行选中并在列表下方打开可滚动详情。再次点击同一行或点 Close 收起；详情保留完整正文、
  时间、级别、频道、重复次数和错误链。Copy 复制整条；条目有 Open Source 或 Locate Asset
  动作时在详情工具栏显示对应按钮。详情不占满列表，至少保留一行列表空间。
- 右键先选中条目，再用标准 CommandMenu 提供 Copy Message、Copy Full Entry、Copy All Visible、
  Filter to Channel、Clear Log。Copy All Visible 复制整个过滤结果，不限当前滚动窗口；Clear
  只清当前 Output Log 视图，不删除文件日志。Delete 不向场景删除透传。

## Scrollbar

Scrollbar 只在内容真实溢出时出现，并占用 surface 已预留的固定 gutter；当前不批准 overlay
scrollbar，也不改变原有内容宽度、滚轮方向或滚动范围。
滚动内容的命中同样裁剪在当前有效可见区域内，不得穿过头部或相邻 Pane。

### 既有区域视觉族

- **Work Tray**：Console 与 Output Log 保留整条 `SurfaceInset` gutter、左侧 `Divider` 分界线和
  内缩 `2` logical px 的中性 thumb；最小 thumb 高度 `24` logical px，圆角 `3` logical px。
  rest / hover 分别使用 `Border` / `BorderStrong`。
- **Inspector**：保留 `11` logical px gutter；内部 track 距 gutter 左侧 `3` logical px、上下各
  `4` logical px，宽 `6` logical px；最小 thumb 高度 `28` logical px，track 与 thumb 圆角均为
  `3` logical px。颜色使用 `ScrollbarBackground` / `ScrollbarGrab` / `ScrollbarGrabHovered`，并
  保留迁移前透明度。
- **Hierarchy**：保留 `10` logical px gutter；内部 track 距 gutter 左侧 `2` logical px、上下各
  `4` logical px，宽 `6` logical px；最小 thumb 高度 `28` logical px，track 与 thumb 圆角均为
  `3` logical px。track 使用 `SurfaceInset` 并保留 alpha `150`；thumb 使用 `TextDisabled`，rest / hover
  保留 alpha `180` / `220`。
- **Asset Browser**：source tree 与 content 各自保留固定 gutter、整条 `SurfaceInset` 背景、左侧
  `Divider` 分界线和内缩 `2` logical px 的中性 thumb；最小 thumb 高度 `24` logical px，圆角
  `3` logical px，rest / hover 使用 `Border` / `BorderStrong`。它与 Work Tray 可以共享内部 gutter
  recipe，但 public region kind 必须保持独立，不得借 Work Tray 名义消费。

### 所有权与交互合同

- 唯一 canvas owner 是 `editor_widgets::Scrollbar(context, canvas, desc)`；它绘制已登记区域的
  gutter / track / thumb，完成 thumb hit 与拖动换算，并返回本帧 interaction 和物理 offset。
- surface 继续拥有溢出判定、gutter 预留、wheel 解释、逻辑单位换算、typed intent、Console/Output
  日志策略和 Output 自动滚到底；widget 不保存跨帧 offset，也不直接修改产品状态。
- thumb drag 只返回本帧候选 offset；产品 owner 成功处理 typed intent 后，下一帧 model 才投影
  新位置。interaction disabled 时不得产生拖动结果。
- 所有几何随用户 UI Scale 等比缩放；不得再次查询 native/global framebuffer scale。

## Editor Workspace Reset 确认模态

`Reset Workspace Layout` 使用紧凑 Editor dialog 规格，不继承 Project Manager 大表单密度：

- `100%` UI Scale 下 modal 为 `400 × 184` logical px，header/body/footer 分别为
  `48 / 80 / 56` logical px；所有几何只乘一次用户 UI Scale；
- 标题使用 `PanelTitleStrong`，正文与动作按钮使用 `Body`；不得改用通用
  `Heading` / `Ui` 字体造成局部放大；
- Cancel 与 Reset 使用标准 Dialog 视觉，按钮为 `88 × 32` logical px，间距 `8` logical px；
- 固定结构不提供原生 scrollbar、wheel scroll 或 resize；popup 只提供屏幕原点，产品布局拥有
  modal/header/body/footer 的尺寸；
- Reset、Cancel、关闭按钮与 Escape 的事务所有权保持在 Editor product surface。

本条由用户于 2026-08-25 明确批准。

## 动作按钮

动作语义与绘制方式是两件事。V2 统一“这个动作是什么”，不把 Project Manager、Asset Browser、
Console/Output、Workspace Empty 与 modal footer 强制画成同一种按钮。调用方必须提交动作角色和
操作后果；控件所在区域再用本节登记的既有视觉族表达它们。

### 动作角色

- **Primary（主要）**：当前页面、modal 或局部操作组中最主要的前进/提交动作；一个操作组通常
  只有一个。Open Project、Create Project、Save Template 的 Save、Unsaved Changes 的 Save 属于
  Primary；不能因为按钮位于 footer 右侧或是唯一按钮就自动升级为 Primary。
- **Secondary（普通）**：需要清晰 affordance、但不是主要前进动作的普通动作。Cancel、Close、
  Dismiss、Rename、Duplicate、Browse、Open Folder、Save as Template 属于 Secondary。
- **Utility（工具）**：toolbar、筛选、导航、小型图标、行内辅助等工具动作。PM Filter、Asset
  toolbar、Console/Output toolbar 与 modal header 关闭钮属于 Utility。

Primary 不等于“橙色实心”，Secondary 不等于某个固定灰色皮肤，Utility 也不等于 Ghost。角色只
表达动作在当前操作组中的职责；具体外观由视觉族决定。

### 操作后果

- **Normal（普通）**：本次动作不产生破坏性结果。
- **Destructive Entry（危险入口）**：本次点击只进入明确的二次确认，不提交最终破坏事务。
- **Destructive Commit（危险提交）**：本次点击直接删除、移除、清空用户持有的数据，或放弃
  尚未保存的工作；包含确认 modal 的最终按钮以及没有二次确认的危险动作。

Remove from List、Delete Template 与 Reset Recent List 的 surface 入口属于 Destructive Entry；
对应 confirmation modal 的最终动作属于 Destructive Commit。Unsaved Changes 的 Discard 没有
二次确认，属于 Destructive Commit。Cancel、Close、Dismiss、导航、过滤与普通设置提交属于
Normal。关闭临时 UI surface 本身不构成危险操作。

Danger 是操作后果，不是按钮角色或通用视觉变体。不得从按钮文案、颜色或所在 surface 反推
操作后果，也不得用 Ghost 一类绘制名冒充产品语义。

### 正交状态

disabled、selected、default focus、hover 与 pressed 都是正交状态，不改变动作角色或操作后果。
Output Log 的 Error／Warning／Info／Debug 是内容筛选状态，其标记颜色不表示危险操作。

### 既有视觉族

- **Project Manager 主 surface**：保留迁移前的大按钮结构和图标/文字布局。Primary + Normal 使用
  原橙色实心主按钮；Secondary + Normal 使用原中性按钮；Destructive Entry 使用原中性底、红色
  文字/图标、静止中性边框，hover 时才允许红色边框。这里不使用 Destructive Commit。
- **Project Manager modal footer**：保留迁移前的 footer 尺寸与布局。Primary + Normal 使用原
  橙色实心按钮；Secondary + Normal 使用原中性按钮；Destructive Commit 使用红色实心按钮；
  Destructive Entry 使用中性底与红色内容。
- **标准 dialog button row**：使用 editor_widgets 的标准 dialog 视觉；按角色和后果映射到产品
  style sheet，但不得把这套视觉反向覆盖上述区域专属视觉族。
- **Asset Browser toolbar**：保留迁移前的工具条视觉。Add 常驻中性 raised surface 并保留橙色
  Add 图标；Import 为同权重的 raised 命令按钮；Refresh 为搜索旁图标；导航为安静工具动作；
  Filter/Grid/List 的 selected 使用原底部橙色标记。
- **Console toolbar**：30px 高，作用域胶囊只筛选记录并影响补全排序；错误计数、Wrap、Clear 与带清空按钮的搜索并列。命令与多行结果用 Mono；回车提示在 30px 输入栏尾部，补全浮层在托盘前景。
- **Output toolbar**：静止无常驻按钮块，hover 轻微提亮，选中使用 raised surface 与 2px 状态色标记。
- **Workspace Empty**：保留迁移前的中性 control/hover 表达。
- **modal header 关闭钮**：保留小型安静按钮；静止无常驻皮肤，hover 只做中性提亮，不能使用
  Danger hover。

### 共同规则与 V2 边界

- PM 的 Button、TextButton、FilterButton 名称不再决定语义；调用点必须显式提交角色与后果；
- surface 可以保留或实现本目录已登记视觉族的局部 presenter，但不得再定义局部产品语义枚举、
  tone 或通过颜色推断语义；
- V2 允许为修复语义错误产生必要的小幅变化，但“统一语义”不授权抹平既有区域视觉语言；
- V2 只覆盖 Modal 与动作按钮，不得扩散到窗口 chrome、选中色、scrollbar 或 token 全面收敛，
  也不得为本目录未覆盖的控件现场发明视觉。

## Project Manager Operation Feedback 模态关闭行为

Project Manager operation feedback 模态保留现有视觉，本条目只裁定关闭行为：

- 标题栏关闭按钮、`Dismiss` 按钮和 Escape 必须进入同一 typed dismiss action；
- dismiss action 由 finalized frame 后的 Project Manager product session 清除 feedback owner 状态；
  surface 不得只关闭本帧 popup、留下下一帧重新打开的 feedback；
- 每次用户关闭只提交一次 dismiss action，不得执行其他项目操作；
- 带 `Reset Recent List` recovery 的 feedback 在进入确认流程时也必须先结束当前 feedback 模态，
  不能让 feedback 在下一帧覆盖确认模态。

## Editor UI 帧恢复诊断 Banner

当正式 Editor 的一帧 UI 语义绘制失败、render transaction 已恢复并准备显示诊断时，使用唯一的
`FeedbackBanner` canvas recipe：

- 产品层决定 Banner 何时显示、占据哪个显式矩形、诊断正文是什么，以及成功 present 后何时清除；
- Banner 使用 `SurfacePopup` 底、`Error` 1px 边框、左侧 4px error rail 和 6px 圆角；
- 标题固定为 `Editor UI frame recovered`，使用 Heading 字体与 Primary 文字；诊断正文使用 UI
  字体与 Secondary 文字，并裁剪在显式内容区域内；
- 本条目是纯显示的恢复诊断，不提供 badge、action、dismiss、toast stack 或通用通知生命周期；
- 全窗口恢复背景仍由 `EditorRenderPath` 组合。产品层不得重复绘制 Banner 内部底板、边框、rail、
  标题或正文。

## Project Manager 主内容工作区底板

Project Manager 的主内容工作区使用一整面连续的 `SurfaceToolbar` 中性底板，与项目工具栏的
背景保持一致。项目列表、列表外的响应式留白和窗口内容边缘不得露出更黑的 application canvas；
项目卡片、详情面板、顶部导航与 status bar 继续使用各自既有语义角色，本条目不改变这些构件的
颜色。

## Project Manager 项目 Row 与模板 Card

Project Manager 的两个 selectable item 必须进入标准家族，同时保持当前已经验收的区域像素：

- Projects 页的项目条目属于 **Row** 家族，使用 `Row` 的
  `ProjectManagerProject` 区域 recipe；
- Templates 页的模板条目属于 **Card** 家族，使用 `Card` 的
  `ProjectManagerTemplate` 区域 recipe；
- 家族 owner 只拥有稳定 `Id`、整块 hit、hover、selected 背景与边框；Project Manager
  surface 继续拥有缩略图、收藏标记、名称、路径、描述、metadata、tag/status 与选择状态；
- 迁移必须保留原有 `SurfaceRaised` / `SurfaceRaisedHover`、普通 Border、selected Accent、
  5px 圆角以及 1px / selected 1.5px 边框，不授权统一成 Tree/Property/Log 的皮；
- Card 当前只准入 Project Manager template 这个真实产品消费者，不得扩张成万能 Card、容器
  layout 或业务内容 owner。

本条由用户于 2026-08-17 明确批准。

## Editor Global Toolbar Play / Simulate

本条由用户于 2026-10-13 确认。Surface 只提交操作意图，DomainSession 拥有编辑器会话模式，
Application 拥有克隆世界及模拟。替换未接通的 debug session toggle，不保存会话到 workspace。

- tabs 后分隔线位置不变。其右侧 16px 起放两个 28×28px 的 Play／Simulate 切换按钮，间距 4px，
  无组底板或分隔线，无下拉、构建配置、独立 Stop 或状态标签。尺寸乘 LayoutScale。
  按钮随 tabs 锚定，不随工具栏宽度或视口停靠位置居中；本摆放由用户于 2026-10-14 验收确认。
- 复用 GlobalSessionCommand ToolbarItem；20px 正式 EditorPlay / EditorSimulate SVG。
  无会话时 Play 为 Success 绿色，Simulate 为 Info 蓝色，分别请求 Play／Simulate，
  admission=startSessionAvailable；Simulate 使用用户提供的齿轮加三角 SVG。
- 当前运行项换 EditorStop、Danger tone、SurfaceSelected 底和 Accent 1px 边框，点击停止，
  admission=stopSessionAvailable；另一项保留图标并禁用。hover/pressed 分别用
  对应 tone 的 Hovered/Active token，disabled 为 TextDisabled，其余沿用 Global chrome。
- 标准 Tooltip：Play (Alt+G) / Simulate (Alt+S)，运行项为 Stop (Esc)。
  宽度随文字加标准内缩收缩，不保留 174px 的空白。
  Alt+G / Alt+S 用 BindingRegistry 的 Global context；Alt+P 保留既有清除父级绑定。
- 只有启动握手 Ready 后才允许开始；请求待处理或错误模态未关闭时禁止新的开始请求。
  实际会话存在且没有待处理请求时允许 Stop。Stop 失败保留原模式，关闭错误后可再次 Stop。
- Play 在帧边界生效后立即捕获，Shift+F1 释放，左键点击当前画面重新捕获，Esc 停止。
  无游戏相机时使用 DomainSession 会话观察相机，编辑机位保持。Stop、失焦、关闭、pane 消失
  与错误 Modal 展示前统一释放鼠标与游戏 Input。Simulate 不捕获。
- 会话期间 ToolRail 保留当前工具标记、Hierarchy 保留冻结选择标记，但均不可重新激活或选择；
  “已选中”是显示状态，“可操作”是 admission，不能把二者绑定为模型校验条件。

- Play 画面不显示常驻操作提示；捕获、释放和停止的操作说明保留在文档。
- Play 当前视口的 grid.visible=false，objectMask 省略选中集合；其他视口保留 grid/outline。
  Play / Simulate 都禁用 gizmo，Simulate 保留 grid/outline。
- Hierarchy / Inspector 按冻结的选择 id 只读显示 Play 世界。选择目标在 Play 世界中消失时，
  Inspector 按正常缺失显示，不报错，也不更改编辑选择；本批不提供独立的 Play 选择。

## Editor Play 会话失败

本条由用户于 2026-10-13 确认。复用既有 ModalFrame 与标准 dialog button row：

- 标题按失败操作为 `Play session failed` / `Simulate session failed` / `Stop failed`；
  正文由 FormatError 提供，保留根因和上下文。
- Close 为 Secondary + Normal；关闭只清除展示错误，不改变实际会话。
  失败的 Stop 不伪装成 Edit，仍可在关闭后再次 Stop。
- 不新增 toast、通知栈、通用反馈生命周期或第二份错误 owner。

## Editor Profiler

[HTML 视觉基准](profiler.html) 展示同一套 Viewport、Hotspots、Details、Frames 与 Timeline。计时定义、数据缺失与
所有权见 [Profiler 与 Stats Overlay](../../architecture/05-infrastructure/editor-app.md#profiler-与-stats-overlay)。
工作区、Frames 绘图区和 Timeline 时间画布为 SurfaceCanvas；左侧轨道列与 Hotspots 列表为 SurfacePreview；
Details 为 SurfacePanel；Frames / Timeline 标题和 Hotspots 表头为 SurfaceToolbar；
顶部读数工具条及 Frames 读数行为 SurfaceMetadata。轨道头不另加底色，列表不画隔行底色。
外壳对齐整个 Scene：顶部读数行用 `Toolbar::Context`；Frames / Timeline 标题用 `PanelHeader::Workspace`，
分别保持 24 / 28 高，标题字形、内缩、圆角与 HeaderDropShadow 由该 recipe 拥有。标题内仍组合原有操作，
不增加可停靠 Pane 或一套 Profiler 专用控件。GPU / CPU 页签直接消费 Pane Tab 主题度量（基准高 19、宽按内容），
表头贴页签下沿。Workspace Splitter 静止不画线、hover 为 1 px BorderStrong、drag 为 2 px Accent。
图表轴向细线与事件边框采用同一 1 logical px 缩放规则，位置与外框对齐 framebuffer 像素网格，
不混用默认描线宽度、缩放描线和未经对齐的细矩形；GPU 折叠箭头沿用 Chevron 图标。
标准控件继续走既有家族：Pause / Resume 使用
`Button::ConsoleToolbar`（IconAndText，高 22，图标 14）：Pause 为 Utility + Normal、中性样式；
Resume 为 Primary + Normal、selected，Accent 实心填充（hover 为 AccentHovered），文字与图标 SurfaceChrome。
分别使用已登记的 EditorPause / EditorPlay 图标；Output 的 Utility 样式保持原 recipe。
右侧 Mode / Backend / 帧计数为 Annotation / TextSecondary 的只读文本，无 Tag 或分辨率。
实例与帧导航使用 `Button::ConsoleToolbar`（Utility）；GPU / CPU 页签使用 Pane Tab；轨道筛选使用 Select；搜索使用
Work Tray SearchField，尾部始终显示当前/总数（无命中为 0/0）与导航，匹配限当前显示帧并自动选中首个；Ctrl+F 请求输入焦点；表格、轨道与 Details
滚动条使用 Inspector Scrollbar；区间分隔使用 Workspace SplitterFeedback。Tooltip 使用标准
Tooltip 家族：帧柱显示 Interval / CPU work / GPU，Timeline 事件显示 Duration / Start；
GPU 事件、pass 名和 Details 标题提示用完整注册名，允许换行、不省略。无 GPU 数据显示 GPU —。
标题加至多三行读数，宽 174–280 logical px，延迟 400 ms、移出消失；
上一帧/下一帧单行提示保留 [ / ]，按内容实际宽度求宽，
不设 174 px 最小值，其他 Tooltip 沿用默认 recipe。Timeline 标题行下方仅保留标准 HeaderDropShadow，不另画全宽 Divider。

Tag、时间柱、事件条、轨道和数值表是本页领域数据绘制，不另建通用控件家族。
表格排序使用已登记的 EditorChevronUp / EditorChevronDown 图标，不用字体三角字形。
CPU 头无箭头、无命中；GPU 头行可折叠（默认展开），pass 行名按完整注册身份选择对应统计行，
子行悬停 SurfaceRaised、选中 SurfaceSelected，
不加 Accent 竖条；CPU/GPU 头仍无底色。共享 Viewport 沿现有 Scene Viewport
家族绘制；Profiler 中不显示分屏布局选择，且不保留其命中区，其余视图控制继续沿现有规则。Stats Overlay 只读，无输入区域。以上运行时状态
本批均不持久化。

CPU Hotspots 只有 Flat，按 scope 名与登记线程合并，默认 Excl avg 降序；无 Flat/Tree 控件或调用路径状态。
CPU 使用同一表格绘制、22 高行区与 Inspector Scrollbar；Scene / Editor 小计只填 Excl avg。
CPU 截断在范围摘要后显示 TagWarning truncated，Tooltip 标题为 Scope limit reached (<该捕获的每线程上限>)，当前为 1024；GPU 截断提示同样使用捕获时的 pass 上限（普通帧 64、详细 recording 1024），多帧范围含不同上限时显示最小到最大值。
CPU 轨道按整个缓冲的最大嵌套深度保留泳道，线程头保持无命中；事件复用 2 px 绘制、6 px 命中及已有搜索、定位、实例导航。

- 尺寸为 logical px。工具条高 32，上半区约 52%（最小 240），Viewport 最小宽 320；右栏宽 420（最小 320），
  默认 Hotspots 占约 60%，Hotspots / Details 最小高 120 / 96。Frames 默认高 132、最小 96；Timeline 最小高 160，
  轨道列宽 180，可调 140–320。复用 Workspace Splitter。数据正文用 Body 11、区标题 12、次要读数用 Annotation 10；
  数字保留两位小数，非零且不足 0.01 显示为 `<0.01`。
- Frames 固定 16.67 ms 预算，纵轴档位为 16.67 / 33.33 / 66.67 / 133.33 ms。CPU 柱用 TextSecondary，GPU 柱用
  Info，超预算顶部 2 px 和预算虚线用 Warning。每桶不足绘制双柱时用 2 px 桶取最大值，交互仍映射到实际帧。
  单击选帧、主键拖拽框选，Esc 或点空白恢复跟随；滚轮以指针为中心缩放（60–1000 帧），中键拖拽平移。
- Timeline 在选中帧的 CPU 帧开始标 0 ms。行高 18、事件条高 16、圆角 2，短条按中心保持绘制和命中下限。
  Scene 用 SurfaceSelected 和半透明 Info 描边，Editor 用 SurfaceRaisedHover / BorderStrong；Wait 用 Divider，
  CPU / GPU 汇总段用 SurfaceRaised / 半透明 Info。选中只改 Accent 边框；搜索命中用 AccentHovered，
  未命中整体降至 35% alpha。条内先省耗时、再省略名称，小于 24 px 不写字。
  滚轮缩放时间轴（最短 0.05 ms），中键或右键拖动平移；单击事件联动 Hotspots 和 Details，双击定位并放至
  事件宽度的 110%；F 定位选中事件或整帧。方括号或工具行箭头逐帧切换，Ctrl+F 聚焦搜索，
  Enter / Shift+Enter 切换命中。Space 切换暂停，以上快捷键只归数据区焦点，不抢 Viewport / Play 输入。
- Hotspots 数值右对齐，时间单元格不带单位，Share 只显示百分比；列表选中用 SurfaceSelected 与 2 px Accent 竖条。
  固定小计及 GPU Unattributed 在行少时紧跟列表，不参与排序。Details 无选择只显示 No selection；
  选中事件和统计行分别显示 Duration 或 Avg；20 px 主读数外不再加大字号。多实例提供定位导航，
  单实例不显示计数组。GPU 未回读或不可用时，GPU 页分别显示 `Waiting for GPU results` /
  `GPU timing unavailable`；Frames 只画 CPU 柱，不显示 GPU 图例或数据轨。尚无帧时保留空轴和空表。
  Stats Overlay 在 Scene 活动视口右上角（距边 8、宽 168），SurfaceChrome α217、
  Border 1 px、圆角 4、内缩 6/8；四行 FPS / Frame / CPU / GPU 各高 16，限制方读数使用 Accent。

## Viewport Entity Marker

方向光的 Scene viewport 标记使用 `EditorLight` 太阳形 SVG（中心圆环与八条短射线），由 48 px 源图生成 atlas。
36 logical px 图形、40 logical px 命中，固定屏幕尺寸，随 UI Scale 缩放；无底板，默认
TextSecondary、hover TextPrimary、selected Accent。只给最上方可拾取图标 hover 反馈，遵守
Chrome / Gizmo / 导航 / Create 的输入所有权。图标与选中方向辅助线裁剪到各自 viewport。
选中方向辅助线为单条箭头，侧视基准 72 logical px、2 px 线宽、12 px 实心箭头，沿真实世界方向自然透视缩短，不参与拾取。中心圆盘显示灯色。变换 Gizmo 绘制在标记上方并保留输入优先权。
名称 tooltip 复用 Tooltip 的排版与定位，单行、内容宽度、无最小宽度，限制在本 viewport；
视口名称提示使用 SurfaceSelected 的 153/255 alpha 半透明灰底、无边框，不使用工具栏的不透明黑底。
Hierarchy、Inspector 身份和 Scene viewport 都按灯组件选用同一套单色图形：Directional 保持
`EditorLight` 八射线太阳形；Point 使用灯泡；Spot 使用斜向筒灯。
外框使用独立 48 px SVG，沿现有 1x / 2x atlas 管线；Spot 图形本身不随灯旋转。
同一实体有多种灯组件时，只显示一个灯图标，按 Rectangle → Spot → Point → Directional 取第一个存在的组件，
不依赖对象名字或启用状态。视口沿用 36 logical px 图形。Point / Spot 由独立 SVG 蒙版按灯腔或灯口填入灯色，与外框留缝。
两层共用绘制矩形；hover 和 selected 只改变外框 tint，关闭 Enabled 时只省略填色。原圆形色盘和
72 px 箭头仅用于 Directional。Rectangle 使用已登记的 `EditorAreaLight` / `EditorAreaLightFill`，
36 logical px 绘制、40 px 命中，禁用只省略填色。图集与登记是独立发布依赖。
主选 Rectangle 的发光面另画四边轮廓，使用宽高与世界旋转、不继承缩放；关灯仍可见，宽高非法不画。
轮廓随本视口 Icons 隐藏，只在可编辑场景显示，不参与拾取，变换柄置顶；不画范围线、箭头或拖边柄。
所有灯标共用场景拾取：普通点击替换选择，Shift 扩选，Ctrl 切换。隐藏或
本槽关闭 Icons 时不画、不拾取；锁定时显示但不可在视口点选。按住拖标记不移动灯；用现有
W/E 变换柄移灯、转灯，范围线不参与命中。关闭 Icons 不写 Enabled，不改变场景光照。
Play / Simulate 不显示标记或范围线，也不接收场景编辑；Stop 后恢复原槽 Icons 状态。

本视图 `Show` 使用既有 `ToolbarItem::ContextIconDropdown` 与 `CommandMenu`，只有已接通的
`Icons` 与 `Reflection Probes` 两个独立 checked 行；CommandMenuRegion::Viewport 使用与 ViewportText 共源的半透明外壳，
Body 字体、24 logical px 行高、4 px 内边距、3 px 圆角、112 px 最小外宽，距 trigger 下沿4 px。
左右文字边距、hover/pressed 与 ViewportText 一致；Icons 沿用 CommandMenu 的 6 px Accent 实心圆点。
普通 CommandMenu 继续使用既有 SurfaceChrome、PanelTitle 与160 px最小外宽。
View → Show 使用相同的两个命令和当前 viewport slot 状态，不产生场景编辑。实体行为、过滤、会话边界见
[Scene 方向光编辑](scene-tool-panels.md#scene-方向光编辑)。Profiler 不画图标、名称或编辑框；Show 中 Icons 禁用，原因为 `Not available in Profiler`。
Reflection Probes 仍可执行并反映 slot 0，球照常渲染但不可拾取，切回 Scene 后状态一致。

反射探针在视口只画固定世界半径 0.25 m 的解析球，不使用 SVG 图标；`EditorReflectionProbe`
资源继续用于 Hierarchy / Inspector。Reflection Probes 独立于 Icons，默认开启；关闭后不画球、
不可在视口点选，Hierarchy 仍能选择。只有选中时画外盒 SelectionOutline（橙色）、有效内缩盒
TextSecondary（灰白色）；均为 1 logical px 连续线，独立受 Show → Volume Bounds 控制，
不受 Icons / Reflection Probes 开关影响。悬停不画范围框，框不可拾取。
参照方向光的状态优先级，球悬停时增加 1 logical px TextPrimary 轮廓，选中为 Accent 轮廓；
只给最上方可拾取标记 hover 反馈，遵守原 Chrome / Gizmo / 导航输入所有权。
轮廓是编辑器辅助线，不改变球内部的反射颜色；按真实球体切线圆投影，不能拿包围矩形代替。
有可用数据时采样自身 cube LOD 0；无数据/Not baked/无效时同一 shader 使用金属占位材质。
维护者最新参考为光滑深灰金属球：上方单个柔亮斑、暗部与下方弱反光，不要条纹。
占位材质直接由相机空间法线计算三个各向同性柔光瓣及弱边缘反光；不采样 MatCap，
不使用场景灯光/阴影/环境贴图，不创建材质资产或控件。已烘焙球不叠此材质。此版已由维护者实机确认。
两者写 HDR 与深度，随后统一曝光/tonemap；选中或悬停不改变球内材质。
球只按投影圆拾取，命中半径就是投影半径，重叠时取离相机最近的球。
未选中的探针悬停时恢复与方向光相同的单行名称 tooltip：SurfaceSelected 153/255 alpha、无边框，
复用既有 Tooltip 排版与定位，不使用不透明黑底。选中且球显示时绘制 Hierarchy 中的当前实体名：Body 字体、
TextPrimary、轻暗描边，无底板/边框。名称在球投影上方水平居中，相距 8 logical px；顶部不足放到下方，
限制在所属视口内，过长单行末尾省略。已选中球不再重复弹同名 tooltip。
多选各自显示名称，文字和轮廓不参与拾取、不抢 Gizmo 输入。
Play/Simulate、Wireframe、AO Only、反射捕获不提交球，不回退图标；相机在球内时跳过该球。
Profiler 照常渲染但不显示名称/盒框、不可拾取，Reflection Probes 控制 slot 0，Icons 禁用原因为
`Not available in Profiler`。Gizmo 绘制/输入保持现状。
完整产品规则见 [Scene 反射探针编辑](scene-tool-panels.md#scene-反射探针编辑)。

## ColorPicker / NumberField

Rectangle Light 使用主选实体的可折叠段，行序 Enabled、Color、Luminance、
Width、Height、Range。初始为 Enabled、白色、10.00 cd/m²、0.600 × 0.300 m、Range 5.000 m。
Color 复用无 Alpha HDR 色盘；Luminance 有限且非负，显示两位小数，拖动 0.10 cd/m²/px、Ctrl 吸附 1 cd/m²；
宽、高、范围使用米制三位小数、0.01 m/px、Ctrl 吸附 0.1 m，各自下限 0.010 m。
沿用局部灯预览、单步提交、Esc 恢复和编辑焦点。非法值保留并在段末显示
`Light not rendered. Check Color, Luminance, Width, Height and Range.`；关闭合法灯不显示警告。

本轮用户批准的方向光定稿以 Color 色块作为入口；公共 recipe 位于 `editor_widgets`，DGUI 只提供绘图、环形命中、弹层和数字输入。

- ColorPicker：Inset 色块入口；360×252 logical px 的 SurfacePopup 弹层，Border 边框，4 px 圆角。绑定色块所在的平台窗口，在窗口内向下或向上展开并收进边界，不能脱离为独立窗口。左侧色相环与内接饱和度/明度方块，右侧 Original / Current 色块和 R/G/B、H/S/V 数值，底部 Cancel / Apply 复用 Dialog Button；Apply 使用 Primary Accent。没有 Alpha。
- owner 小于弹层时限制弹层尺寸，主体按完整内容范围提供横/纵向滚动；Footer 尽量固定，按钮右对齐。
  宽度连两按钮也放不下时 Footer 自身可滚动，全部控件仍可访问。打开后缩小窗口及 UI 缩放同样适用；
  不提高 owner 的最小尺寸。正常尺寸布局不变。HSV 会话保留黑色无法表达的饱和度，重开时重新初始化。
- RGB 为线性值；H 为度、S 为 0–1、V 与 RGB 为非负浮点并允许大于 1。打开不会修改数值；HDR 色块仅显示归一化色度。色相编辑保留 HDR 明度；SV 方块是 0–1 的直接选择，HDR 明度通过 V/RGB 数值输入。
- 弹层内连续修改均为同一预览会话；Apply 提交一条 Undo，Cancel / 无数字编辑时的 Escape / 点击弹层外恢复打开前值。打开期间鼠标移出属性行不会终止会话；切换选择、文档或隐藏 owner 沿用产品取消规则。无变化的 Apply 不创建撤销步。

### NumberField：点击输入，横拖调值

Inspector 的整数、浮点、向量、旋转与颜色弹层的 R/G/B/H/S/V 均使用
`editor_widgets::NumberField(context, canvas, desc)`；`dgui::NumberEdit` 负责手势与原生文字输入，
recipe 负责 InsetSurface、轴字母和单位。DGUI Runtime 拥有正在进行的数字会话，字段消失、帧中止或
runtime reset 时释放；属性预览、回滚及 Undo 仍由产品 CommandStack 管理。数值手势统一走 NumberEdit。
产品外部取消还通过 `inputGeneration` 同步到字段：终止旧的 raw、文字缓冲与原生焦点，
不再次发送旧会话的 Update/Commit。默认 generation 不要求其他调用者接入 Inspector 事务。
控件自身取消已结束输入，不使同帧刚开始的替代字段失效；属性事件仅由 Surface 按旧终结先于新 Begin 归序。

- 悬停用 SurfaceControlHover（普通背景为 SurfaceInset），光标为左右双箭头。禁用时不响应悬停、拖动或文字编辑。
- 按下后水平位移不超过 3 logical px 就松开：进入原生文字编辑并全选数值，显示 I 形光标。
  水平位移超过 3 logical px 才拖动；从按下值累计，移出字段仍继续，光标可见、不回绕。
- 每 logical px：长度 0.01 m，角度 0.2°，无单位浮点按 hint.step（缺省 0.01），整数 0.1（每 10 px 为 1，四舍五入）。
- 内部维护不吸附的 `raw`：每帧 `raw += 位移 × 当前速率`。Shift 只把之后的速率乘 0.1，不重算已累计值。
  Ctrl 按住时显示和提交 `round(raw / snapStep) × snapStep`，松开回到 raw；随后按 min/max 钳制。
  snapStep：长度 0.1 m、角度 5°、整数 1、无单位 0.1。两个修饰键同时按下时先精调再吸附。
  按 Ctrl 时跳到最近格点是预期行为；反复按松不把吸附误差写回 raw。
- 拖动中 Esc / 右键恢复按下值，不创建 Undo。一次拖动松手或一次文字提交只产生一条 Undo，值没变不记录。
- 文字编辑：Enter / 点击外部提交；Tab 提交并依次跳到 X→Y→Z→下一行，Shift+Tab 反向；Esc 恢复进入编辑前值。
  继续用原生输入处理键盘、剪贴板、光标和选择。
- 仅接受十进制（可带正负号、小数和科学计数）、可选本字段单位后缀，忽略首尾空格；不支持表达式、NaN 或 Infinity。
  解析失败恢复原值、不提交、不弹窗。整数字段四舍五入；数值按 hint min/max 钳制。滚轮只滚面板，永不改数值。
- 展示域允许非有限值：`NaN`、`Inf`、`-Inf` 使用 Warning，与 Reflection 的 `Invalid value` 一致，不带单位。
  非有限字段无调值光标、不能拖动；单击仍进入原生文字编辑并全选。仅有限输入可提交，非法输入或 Esc 恢复原值；滚轮不编辑。
  向量逐轴处理；非有限四元数的三个欧拉角均显示 `NaN`，修复一个轴时其余两轴为 0，取消/Undo 保留原始四元数。
  非有限 RGB 的色块位置显示 Warning 文字 `Invalid`；点击以黑色（不透明）初始化现有取色器，Apply 可撤销地替换原值。
- 字段高 20 logical px、2 px 圆角、InsetSurface；值左对齐，TextPrimary。向量三格等宽、间距 4 px，
  左内边距 6 px 后画 XYZ 轴色字母，再留 4 px 放数值；不画轴色竖条。
- 单位 TextDisabled：米前空一格（`2.000 m`），度紧贴数值（`22.5°`，颜色 H 同样如此）；Scale 不带单位。
  长度 3 位小数、角度 1 位、Scale 3 位、整数无小数；RGB/S/V 3 位、H 1 位。
  Camera FOV 的源值仍为弧度，字段按度显示与编辑并转换回弧度；near/far/orthoSize 按米显示，不改数据含义。
- 旋转编辑期间保持三个欧拉角，只修改当前轴；会话结束再按四元数刷新。缓存归 Inspector UI owner，不写入场景。
  取消恢复本次手势开始时的整项旋转，再处理同帧新轴编辑，不保留已取消轴的缓存值。
- 颜色弹层 Original/Current、R/G/B/H/S/V 标签及数字均用 Body 正文字号。
  数值正在编辑时 Esc 先取消该字段；没有数值编辑时 Esc 取消整个颜色预览。Apply/Cancel 的弹层会话合同不变。

### Inspector：紧凑行与纯文字状态

- 属性行高 24 logical px；label 列宽 `clamp(面板宽 × 38%, 96, 160)`，label 用 TextSecondary；
  列间在 label 列末端使用现有 CompactDivider 四带凹槽线，跟随列宽变化。
- 单值 float/int 和颜色色条的宽度等于向量单格宽度，左侧与 X 格对齐；Checkbox 从 X 格起点放置。
  文字输入、Select、资产引用组仍占满值列，不缩成单格。
- `editor_widgets::SegmentedControl` 用于网格实体 Transform 段末的 `Mobility` 文字分段选择：`Static` 在左、`Movable` 在右，两档在同一行内常显，点击直切，
  不打开浮层。两个等宽段共用 4 px 圆角近黑 SurfaceInset 和 1 px Border，内段圆角 3 px；选中保留底色，用 Accent 细描边和正文主色，
  未选中段用次要文字，悬停与按压分别使用 SurfaceChrome 和 SurfaceActive。只读仍显示当前档，不提交编辑。
  默认与属性值列对齐；窄到标题和选项不能同时显示时，优先保留两档。提示挂在各档，标签不重复提示：
  `Static` 参与 Lightmap 烘焙，但仍可在编辑器里移动；`Movable` 不使用表面 Lightmap。
  这行写回 Mesh Renderer 的原属性，一次切换只产生一条 Undo，不进入组件快调栏，不锁定 Transform。
  原已挂载的 Lightmap 失效时，状态放在烘焙入口常显，不放在 Transform 或 Tooltip；不改变烘焙行为。
- Directional Light 顺序：Color、Intensity、Ambient Strength、Casts Shadow、Shadow Depth Bias、
  Shadow Normal Offset、Shadow Distance、Angular Diameter、Contact Length；阴影参数只在
  Casts Shadow 开启时显示，隐藏时保留值。Contact Length 使用米制 NumberField（0–0.50 m、
  步进 0.01 m），0 关闭接触阴影。
  Angular Diameter 复用 Spot Light 角度的 NumberField（弧度存储、以度显示，0–10°，两位小数，
  非法文字不提交）。这是阴影设置，不加入 Scene Context Bar；Directional 快调仍只有 Color、Intensity。
- Directional Light 的 Light Shafts 复用无单位 NumberField（0–1，步进 0.01，
  0 关闭）。它独立于 Casts Shadow 常显，走标准场景 Undo；这是依赖天空和透视视口的
  低频效果设置，不加入 Scene Context Bar。
- Point、Spot、Rectangle 的 **Bake Direct Light** 只控制是否将直射及其阴影烘进 Lightmap。
  关闭时，这些灯仍贡献烘焙间接光，直射、阴影和高光走实时路径。有对应 Lightmap 的表面
  使用烘焙直射时，不再计算该灯的实时直射和镜面高光。
- Point、Spot、Rectangle 在 Bake Direct Light 后常显 Casts Shadow，开启后显示 Shadow Depth Bias 与
  Shadow Normal Offset。两项是无量纲倍率，范围 [0, 4]，文字输入超界时取消本次编辑。
  Point、Spot 在 Shadow Normal Offset 后显示 Source Radius：米制 NumberField（0–2.00 m、
  步进 0.01 m），0 保持固定半径的 PCF；关闭 Casts Shadow 隐藏但保值。Rectangle 不显示此项。
  这些设置均不上 Scene Context Bar：投影开关不能表达 Atlas 预算是否分配，其余为低频校准项。
- Point Light / Spot Light 是 Transform 前的可折叠段，编辑主选实体。Point 行序：Enabled、Color、
  Intensity、Range；Spot 依序追加 Inner Half Angle、Outer Half Angle。默认勾选 Enabled、Color 为白色线性 RGB；
  关闭 Enabled 不禁用其他字段。Color 复用上述无 Alpha 的 HDR ColorPicker 和同一 Apply / Cancel 预览事务。
- Point / Spot 的 Intensity 默认显示 `2.00`，数值无后缀，只在悬停数值字段时提示 `cd`；
  速率 0.01 cd/px，Ctrl 吸附 0.1 cd，下限 0 cd。Range 默认 `5.000 m`，下限 0.010 m，
  速率 0.01 m/px，Ctrl 吸附 0.1 m。Spot 两个半角以弧度存储，以度编辑，默认 `20.0°` / `30.0°`，
  速率 0.2°/px，Ctrl 吸附 5°。正常时内角范围 [0°, 外角]、外角范围 [max(0.1°, 内角), 90°]；
  若对侧非有限或超出自身绝对域（内 [0°, 90°]、外 [0.1°, 90°]），只按本字段绝对域修复，不改对侧。
- 局部灯数值非法时，段末分割线之后显示无标签全宽 Warning：`Light not rendered. Check Intensity, Range and angles.`。
  行推进 40 logical px；EditorWarning 16 logical px、Warning tint，距段左 12、行顶 4，图文间距 6，Body 自动换行。
  字段保留可修复；整灯恢复合法后警告消失，Undo 回到非法值时重现。仅关闭 Enabled 不警告。
- 只读状态用无输入框的纯文字：正常状态 TextPrimary，无效原因 Warning。
- 分组标题高 26 logical px，保留凸起底板、外侧渐变阴影和内缘渐变高光；内容仅折叠箭头和标题，
  不画橙色竖条。底板左右内缩 3 px、上下内缩 1.5 px，阴影向外扩 3 px，内缘高光宽 1 px，
  均随 LayoutScale 缩放；组间留 8 px。
- 实体身份状态只有 `Editable`、`Read only`、`Has unknown components`。
  `Editable` 不显示；另两种按文字宽度用 TextSecondary 显示，不画边框和箭头，不提供菜单或切换动作。
- Reflection Probe 保持 Reflection（只读状态）、Capture Offset、Priority、Blend Distance；大小通过 Transform Scale 编辑。

Irradiance Volume 段固定为 Irradiance、Probe Spacing、Spacing Scale、Probes、Invalid Probes、Bounds、旋转警告；
领域组件段与 Reflection Probe 一样位于 Transform 前。
Irradiance 复用 Reflection 的只读状态行；Probe Spacing 复用米制 NumberField。
Spacing Scale 复用无单位 XYZ 数值行，默认 (1,1,1)，表示各轴请求间距相对 Probe Spacing 的倍率；不新增控件。
Probes 的总数为 TextPrimary、网格维度为 TextMuted，超限时整行 Error；Invalid Probes 的比例为
TextMuted，无结果的 `—` 也为 TextMuted。值与辅文间距 8 logical px，数字带千位分隔符。
Bounds 复用标准 dialog button 的 Secondary / Normal、Body 字体，按钮 `Fit to Scene` 放在值列，
自身宽度左对齐，不新增按钮变体。
维护者已批准扩展现有无标签 Warning 文字行：使用 EditorWarning、16 logical px、Warning tint，
图标与 Body 文字间距 6 logical px，文字自动换行，位于列分割线结束后的段末。
文案为 `Rotation ignored. The volume is always axis-aligned.`；无旋转时整行不显示。
完整文案和状态见 [体积编辑](scene-tool-panels.md#scene-irradiance-volume-编辑)。

## Viewport Show：绘制对象与视口范围

Show 命令菜单顺序：Grid、Icons、Reflection Probes、Irradiance Volumes、Volume Bounds、Bounds，选中沿用橙色实心点。
六项按视口独立、只在内存中保存，不改变场景/Undo。除 Mesh Bounds 默认关，其余五项默认开。
Grid 控制解析网格，Profiler 可切换 slot 0；Play 输出不画网格。
Bounds 为每个选中的非隐藏 MeshRenderer 画世界 AABB（mesh 本地 bounds × LocalToWorld，不合并子级）；
使用 viewport style.text，线宽与探针框一致，Canvas 最上层不做深度遮挡。Play 不画；Profiler 禁用，
原因 `Not available in Profiler`，与 Icons 相同。Reflection Probes 在 Profiler 可切换，状态同步 Scene slot 0。
Irradiance Volumes 默认开启，关闭同时隐藏该视口的体积盒和探针球。
Volume Bounds 只控制选中的 GI / Reflection Probe 外框与 blend 内框，不改变探针球、图标或 Gizmo；
关闭后更换选择不会重新开启。Profiler 禁用该项，原因 `Not available in Profiler`，回到 Scene 保留各槽位状态。
两类体积框仅在选中、非隐藏且 Volume Bounds 开启时绘制；反射盒仍不受 Icons / Reflection Probes 开关影响。
盒线由 `BoxOutlinePass` 在 tonemap 后读取场景深度、不写深度，分别绘制两层连续细线：
可见段 LessOrEqual，SelectionOutline RGB / 40% 原 alpha；遮挡段 Greater，RGB 与自身亮度各混合 50%、10% 原 alpha。
两层均为 1 logical px（随 UI scale 与视口 DPI 换算），不加虚线或填面。变换 Gizmo 仍由 UI 置顶绘制。
Irradiance Volume 未选中时盒与球均不画；
选中并有结果时全部球位于实际重定位位置，有效球按法线采样自身 E 后除以 π，无效球纯红；半径为 `clamp(0.05 × 最小轴间距, 0.05 m, 0.2 m)`。
选中但无结果时只画盒。Irradiance Volume 实体图标使用 EditorIrradianceVolume，独立跟随 Icons；不新增名称、颜色控件或持久设置。
变换手柄跟随当前工具，选中探针的外框/内框沿用已有规则，不设额外的变换辅助开关。
