# Scene 工具面板设计语言

> Status: 设计稿（2026-09-29），待原型确认后并入 [控件目录](control-catalog.md)。
> 交互原型：[scene-tool-panels.html](scene-tool-panels.html)（浏览器直接打开）。
> 视觉来源：Modeling Studio v3（`labs/modeling_lab/studio/style/*.css`、`src/icons-duct.js`），token、类与图标原样拷贝，不另起风格。
> 适用：Workspace 左侧工具条（ToolRail）+ 视口顶部上下文栏（context toolbar）+ 工具面板（SceneContextDeck）。

## 1. 三层分工

| 层 | 放什么 | 状态归属 |
|---|---|---|
| 工具条 | Q Select · W Move · E Rotate · R Scale · T Transform · Shift+C Create | 当前工具 |
| 上下文栏 | 模式 Object/Edit · 空间 World/Local · Pivot 中心/主选中/各自原点 · 吸附开关 · 移动步长 · 旋转步长 | **全局共享**，所有工具读同一份 |
| 工具面板 | 只属于当前工具的状态、数值、模式、带参动作 | 每个工具一份 |

上下文栏已有的东西，面板里不再出现。Pivot 工具（Insert）在轴心存储方式定下前不显示。

## 2. 准入规则

一项内容满足下面**至少一条**才能进面板：

1. **要看的状态**：不看就不知道，如选中数量、主选中对象、拖动中的增量。
2. **要输入的数值**：快捷键给不了具体数字。
3. **持续的模式**：切换后一直生效的行为。
4. **带参数的批量动作**：方向、轴或数值快捷键表达不出。

禁止进面板：

- 纯编辑通用命令（全选、删除、撤销）——它们在菜单和快捷键里。
- 上下文栏已有的设置。
- 没有后端的选项——不做就不显示。

与 v3 工具箱一致的两条：

- **命令网格**（v3 `.tools`，3 列、右上角快捷键徽标）承载“工具/动词”，与菜单、快捷键同源生成；这不算重复。
- **暂不可用**用 v3 `.tool.off`（38% 透明）并在 tooltip 给出原因（v3 `commandReason`）；无原因的灰显不允许。

## 3. 面板骨架

沿用 v3 工具箱结构：头部 → 分组体 → 底部上下文卡。分组为空时**整组不出现**。

| 部位 | 内容 | v3 类 |
|---|---|---|
| 头部 | 工具名（大写小字）+ 右侧等级 `Object`/`Edit`（橙色等宽） | `.tb-head` `.lvl` |
| 分组标题 | 大写 10px + 延伸细线；可带一句灰色说明 | `.group-label` |
| 模式 | 本工具的持续模式，2–3 段互斥；能用图标就用图标段，含义要靠词才清楚时用文字段 | `.seg` / `.seg.icons` |
| 数值 | 轴色条 + 等宽右对齐数字；多选值不一致显示 `—`，输入后统一写入；Enter 提交一步撤销，Esc 还原 | `.vec` `.num` |
| 动作 | 带参动作：可独立成词的用命令网格 `.tool`（图标 + 短词）；轴向动作用“轴选择段 X/Y/Z + 图标按钮”一行 | `.tools` / `.seg.axis` + `.act` |
| 上下文卡 | 选中对象名/数量、一行摘要、拖动读数、当前工具常用键 | `.tb-context` `.ctx-grid` |

**读数**放上下文卡，静止时显示灰色提示，拖动时变橙并填入增量；行高固定，面板不跳。

**空选区**：分组体只显示一行 `.empty` 提示（例：`Select an object to edit its position.`），不堆禁用控件。

**文案**：界面文字一律英文。优先图标；图标说不清时才用短词（`Absolute` / `Offset`、`To Floor`）。每个图标按钮必须有 v3 tooltip（标题 + 快捷键 + 一句说明）。

这套骨架直接覆盖建模 Edit 模式：挤出的距离/段数进数值区，沿法线/沿轴进模式区，拖动距离进读数区。

## 4. 各工具内容（Object 模式）

**Select（Q）**
- 上下文卡：`3 objects` · `primary Crate_01`
- `SELECTION`：选区列表，最多 8 行，超出折叠为 `+N`；主选中带橙色左边线，点一行设为主选中。
- `MARQUEE`：图标段 Touching / Enclosed；图标段 Visible only / Select through。
- `SELECT ALL OF TYPE`：命令网格 Mesh · Light · Camera · Empty。
- `SELECT RELATED`（有选中时）：命令网格 Mesh · Material · Children · Parent。

**Move（W）**
- `POSITION`：文字段 Absolute / Offset；数值行 Pos（或 Offset）X Y Z。
- `ALIGN`（选中 ≥ 2）：轴选择段 + 图标 Align min / center / max；选中 ≥ 3 追加 Distribute。
- `PLACE`：命令 To Floor（End）。
- 读数：`Δ x y z · distance m`。

**Rotate（E）**
- `ROTATION`：数值行 Euler X Y Z（°）。
- `TURN`：轴选择段 + `−90°` `+90°` `180°`（数值本身就是标签）。
- 读数：`Δ Y +30.0°`。

**Scale（R）**
- `SCALE`：数值行 Factor X Y Z，行尾锁图标切换 Uniform。
- `FLIP`：命令网格 Flip X / Y / Z。
- `FIT TO SIZE`：数值行 Size X Y Z（目标包围盒边长）。
- 读数：`× 1.25`。

**Transform（T）**
- `TRANSFORM`：Pos / Rot / Scale 三行。
- `RESET`：命令网格 Position（Alt+W）· Rotation（Alt+E）· Scale（Alt+R）；只在这里出现。

**Create（Shift+C）**
- `PRIMITIVE`：命令网格，当前只有 Box（B）；建模的新建入口以后也在这里。
- `PLACE AT`：图标段 Click point / View center / World origin。
- `SIZE`：数值行 Box X Y Z。

## 5. 视觉规则

- 全部取 v3 token（`base.css` 注释标明对应 `ui_theme.cpp` 角色）：面板 `#1c1c1c`，Accent `#f58020`，
  字体 Inter 12px / JetBrains Mono 数字，圆角 3–4px，1px 暗分隔 + 1px 亮内阴影。
- 轴色 `#e35b52 / #7cc244 / #4e8fe6`，与 gizmo 和 Inspector 一致。
- 大面积只用中性灰；橙色只用于当前工具、当前等级、主选中左边线和拖动读数。
- 上下文栏 World/Local、Pivot 三模式、Snap 都是图标段，步长用等宽数字。
- 新画的图标（pivot 三模式、marquee 两种、align、to floor、reset、place）沿用 v3 20px 线宽 1.5 语言，登记进 `resources/source/design/icons/20` 前需设计确认。

## 6. 需要新增的控件

目录里没有，需要按本稿原型登记：

- **分段按钮（SegmentedControl）**：v3 `.seg`，2–4 段互斥选择；文字段、图标段（`.seg.icons`）、轴段（`.seg.axis`，轴色字母）三种外观；不是 Select，不是 Toolbar。
- **数值行（NumericField 行）**：v3 `.vec`/`.num`，轴色条 + 标签 + 可拖动/可输入数字框；支持混合值 `—`；
  先核对 Inspector 属性行能否直接承载，能就复用，不另造。
- **图标动作按钮**：`.act`，24px 高、与轴段同行等分宽度；内容为图标或等宽数值标签。

## 7. 待定

- Pivot 轴心存储（新增持久偏移字段并升组件版本，或“移动物体、反向补偿子级”）。
- Transform（T）三合一 gizmo 是否由 ImGuizmo 直接支持。


## Scene 方向光编辑

- `Create → Light → Directional` 在世界原点创建根实体并选中；有有效 Scene 视图时立即按已有 Frame Selected 规则取景。
  初始光线朝 world −Y，白色、intensity 1、castsShadow 关闭。命令冻结身份和初始 Transform，Redo 不重新取相机。
- Transform 是方向的唯一输入：local +Z 为光线传播方向，世界旋转包含父级，平移与任意缩放不改变光照方向。
  W 移动编辑锚点，E 旋转光照及阴影，R 沿用普通对象/子树缩放但不改变光强、光向或图标尺寸。
- Scene viewport 使用 `EditorLight` 的太阳形 SVG：36 logical px 绘制、40 logical px 命中，随 UI Scale 等比缩放，固定屏幕大小。48 px 源图经现有 atlas 生成 1x / 2x 图像。
  无底板；默认 TextSecondary、hover TextPrimary、selected Accent。Hierarchy 及 Inspector 以组件类型选择 Light 图标。
- 图标覆盖几何，不做深度遮挡或距离淡出；锚点在相机背后、近远裁剪外、视图外时不显示。绘制裁剪到本视图。
  重叠时从远到近画，同深度按 SceneEntityId 排序；命中最上方可拾取图标，不新增循环选择。
- 左键图标进入既有 Picker，优先于几何；Gizmo、Chrome、导航及 Create 保持原优先级。
  Shift Extend、Ctrl Toggle（同时按下时 Shift 优先）；空白点击沿用选择规则。
  图标拖拽不移动实体；使用现有变换柄。右键复用既有 context-click 识别与对象菜单，不抢 RMB 导航。
- 方向光选中时显示单条沿真实光向的箭头：侧视基准 72 logical px，2 px 线宽、实心箭头，按世界投影自然缩短；箭头不参与拾取。方向光标记圆心显示灯色，Point / Spot 按灯腔或灯口填色，见 [Viewport Entity Marker](control-catalog.md#viewport-entity-marker)。HDR 色样按最大通道归一化显示，不修改 authored RGB。变换 Gizmo 后绘制，保持操作柄优先。hover tooltip 只显示对象名，Gizmo 拥有 hover 时不显示图标 tooltip。
  F 对无网格对象使用锚点的有限包围范围，不采用无限方向光范围。
- 本视图 `Show → Icons` 控制图标、方向箭头和局部灯范围线，默认 on；只保存在每 viewport slot 的会话状态，布局切换保留，
  不写场景/工作区，不影响变换 Gizmo。View → Show → Icons 对当前活动视图执行同一开关。
- 继承已有隐藏/锁定筛选：隐藏后不绘制/命中；锁定仍绘制，但不能从视口拾取，Hierarchy 仍能选择。
  这不新增 light enabled 语义，也不改变既有隐藏对实际光照的行为。
- Profiler 共享 Viewport 不显示本组编辑标记。Play / Simulate 隐藏并禁用编辑，Stop 后恢复原 Show 状态。
  无效光向不隐藏位置有效的图标，可从 Hierarchy/viewport 修复；无效位置无法投影，仍可从 Hierarchy 选择。
- 删除独立 authored direction 字段，直接更新测试场景；无兼容别名、旧场景读取特例或迁移设施。
- Inspector 的 Quaternion 以 XYZ 度数编辑，使用 math 现有 intrinsic ZYX 转换；写回及持久化仍为 Quaternion。Color 使用公共 ColorPicker，线性 RGB / HSV 数值允许 HDR，拖动实时预览；Apply 一次撤销，Cancel / Escape / 点击弹层外 / 目标失效恢复原值。颜色事务和旋转事务复用 SceneInteractionSession。
- Inspector 数值拖动必须由当前窗口的真实命中结果取得编辑权，弹层覆盖的底层行不能仅凭坐标开始编辑；滚轮同样遵守窗口/弹层输入所有权。Intensity、Ambient Strength、Shadow Depth Bias、Shadow Normal Offset 的拖动下限为 0。阴影的 0–4 texels 是调参提示，不把 4 当作硬上限。


## Scene 局部灯编辑

[Create 菜单](main-menu.md#create) 按 Directional、Point、Spot、Rectangle 排序。顶栏和 Hierarchy 空白从世界原点创建并选中，
有可用视图时按既有规则取景；视口空白和选中菜单从打开菜单时的快照落位，保持相机不动。
一次创建只提交一条 Undo；首次取唯一名称（例如 Rectangle Light、Rectangle Light.001），Redo 恢复原 ID、名称和姿态，
不再读取鼠标。失败或取消不留下半实体或 Undo；Duplicate / Paste 分配新 ID。Paste 保留自己的原始拾取点。

Point 不用方向；Spot 与 Rectangle 的 local +Z 为发光方向，用世界旋转（含父级），R 只改变 Transform，
不改灯的 Range、角度、亮度或宽高。Rectangle 为单面发光，local X / Y 对应宽 / 高。
[Inspector 字段](control-catalog.md#colorpicker--numberfield)沿用拖动预览、单步提交和退出还原；非法磁盘值保留以便修复，
单个坏灯不渲染、不影响其他灯。复合实体在 Inspector 按组件分段、渲染按组件分别贡献；
[灯型标记优先级](control-catalog.md#viewport-entity-marker)只决定画哪个图标。

范围线仅在 Scene 编辑态、当前槽 Icons 开启且灯为主选时显示，不可拾取，不抢变换柄。
关灯仍显示有效范围；非法几何参数仅停画对应范围线。Point 是 Range 半径的三个世界轴平面大圆，各 64 段。
Spot 为一条轴、外圈 64 段及四条外母线；内圈 64 段用 TextSecondary，不画内母线。
每圈半径 R·sinθ、圆心距灯 R·cosθ；内角为零或内外角相同省略内圈，外角 90° 时外圈位于灯心平面。
Point / Spot 范围先画淡化遮挡段，再画可见段，复用每视图深度的 WorldLinePass。
Rectangle 仅画发光面四边，按 Width / Height 和世界旋转定位，不继承缩放，不附加 Range 线或拖边手柄。

已验收同 DPI 四格的逐格选中、受光区与标记／范围不串槽；四格仍共用一个原生窗口，
原生混合 DPI 没有验证，不能用 Editor UI Scale 的结果替代。Rectangle 的技术回归和作者接线不代表手工签收：
原清单中的改宽、改高、等面积换向和关灯需要在同一机位用真实 Editor 确认，保留为待人工复核。

## Scene 反射探针编辑

- `Create → Environment → Reflection Probe` 在世界原点创建根实体、选中并按 Frame Selected 取景；
  名称 `Reflection Probe` 按现有 `.001` 规则去重。初始位置零、旋转单位、Scale=(10,10,10)。
  创建命令冻结身份及名称，Undo/Redo 不重新取相机；主菜单与视口/Hierarchy 空白 Create 共用描述。
- Transform 决定世界轴对齐盒：中心是世界位置，各轴边长取 LocalToWorld 对应列的长度。
  盒子与世界轴对齐，旋转不改变盒子朝向；在非均匀缩放的父级下旋转会改变各轴边长。
  父级和负缩放生效。capture=中心+世界轴米制 Capture Offset，不旋转或缩放 offset。
  世界边长必须有限且正、capture 在盒内（含边界）、Blend Distance 有限且非负。
  影响盒应越过地面与外墙至少 Blend Distance。
  影响盒不应包含能直接看到天空的外表面，否则这些表面的天空镜面会被盒内捕获结果替代。
- Inspector `Reflection Probe` 第一行为只读 `Reflection` 状态，其后仅自动行 `Capture Offset`、
  `Priority`、`Blend Distance`（m，下限0）。资产字段保持普通反射属性以便持久化、引用扫描、clone；
  projector 按组件类型+字段名隐去 bake-owned reference，不改变 Hidden 的读写合同。
  只有 `Bake Lighting` 命令直接写关联；Duplicate/Paste 清空该派生引用，Play clone 保留已发布引用。
- Hierarchy 行和 Inspector 身份图标按组件选择：DirectionalLight 优先用 `EditorLight`，
  其次 ReflectionProbe 用 `EditorReflectionProbe`，IrradianceVolume 用 `EditorIrradianceVolume`，其余用 `EditorObject`；
  重命名不改变图标。探针采用维护者于 2026-10-20 批准的实心球＋负形高光设计，
  Hierarchy、Inspector 共用 `icon-editor-reflection-probe-48-filled.svg`；视口只画球，方向光图形保持不变。
- 反射探针在视口中只使用球标记，不画 `EditorReflectionProbe` 图标。球心为 capture 点，
  世界半径固定 0.25 m，不受实体缩放或选中/悬停影响，不限选中或 K=8 局部采样候选。
- `View → Show → Reflection Probes`（`duct.command.view.show.reflection_probes`）默认开启，
  按活动 viewport slot 保存会话状态；布局切换保留，不写场景/工作区，不产生撤销或 dirty。
  Icons 控制方向光和 Irradiance Volume 实体图标，不影响反射球。关闭 Reflection Probes 后探针不可见、不可在视口拾取，
  仍可从 Hierarchy 选择；选中外/内框不受这两个开关影响。
- 有 Ready 数据时，球直接采样自身 cubemap 的 LOD 0；烘焙中优先使用 PreviewForFrame 的完整快照，
  否则使用已发布结果。不加直接光、阴影、底色、视差校正、混合或高亮环。
  无数据、Not baked、无效或无可用资源时，同一 pass / shader 按每球标志画金属占位球：
  已确认效果按维护者提供的光滑深灰金属参考：上方柔亮斑、暗部与下方弱反光，不加条纹。
  直接由相机空间法线计算，不采样 MatCap、不读场景光照、不新建材质资产或控件；
  规则以 [控件目录](control-catalog.md) 为准。
  两者均写 tonemap 前线性 HDR scene color，随场景曝光/tonemap，深度测试并写深度。
  显式指定的坏资产仍按已有错误合同报错；上传、绑定失败不吞错。
- Play/Simulate、反射捕获、Wireframe、AO Only 不提交球，也不回退图标。
  Normal、Indirect Off、Indirect Only 照常显示，球内容不受诊断模式影响。
  相机距 capture 小于 0.25 m 时跳过该球；非有限捕获位置无法投影，仍可从 Hierarchy 选择。
- 球仅按投影圆拾取，命中半径就是投影半径，不加图标最小命中范围；重叠时取离相机最近的球。
  隐藏不画/不命中，锁定仍画但不可从视口拾取。悬停时球显示 1 logical px TextPrimary 轮廓，
  未选中球显示与方向光相同的半透明单行名称 tooltip，不用不透明黑底；遵守原输入所有权。
  只在选中且球显示时画当前实体名（重命名即时更新），Body / TextPrimary、轻暗描边，无底板/边框。
  名称在球投影上方居中、间距 8 logical px；顶部不足改为下方，限制在本视口内，过长单行省略。
  多选各自显示；选中球不重复弹同名 tooltip。名称不参与拾取或 Gizmo 输入。
  关闭 Reflection Probes 同时隐藏名称、轮廓及 tooltip。
- 选中外框12棱；blend>0 且内缩后三轴仍为正时加内框。
  未选中或仅 hover 不画范围框。Show → Volume Bounds 默认开、按视口独立，关闭只隐藏范围框，
  更换选择不自动开启；原 Mesh Bounds 仍默认关。
  范围框由渲染 overlay 读取场景深度、不写深度；与 GI 体积框共用 1 logical px 连续线，
  外框使用 SelectionOutline，内框使用 TextSecondary（灰白色）；两者可见段保留 40% 原 alpha，
  遮挡段降低 50% 饱和度 / 10% 原 alpha，不加虚线或填面。
  选中球增加 1 logical px Accent 轮廓；轮廓和盒线都不可拾取。
  齐次近平面裁剪后才投影，屏幕映射沿用场景 Y-down 约定，不再次翻转 Y；Gizmo 最后绘制且输入优先。
  F 使用世界盒；尺寸仅通过 R、Inspector Scale 或父级缩放编辑。R 手柄沿世界盒轴调整对应 Scale
  分量，不通过剪切世界矩阵实现；对象已有旋转仍可单轴拉长，World/Local 不旋转尺寸手柄。
- Profiler 共享视口照常渲染球，固定消费 slot 0 的 Reflection Probes 开关；不画名称、图标或盒线，
  球不可拾取，Gizmo 不变。Reflection Probes 可执行，切回 Scene 保留 slot 0 状态；
  Icons 禁用原因为 `Not available in Profiler`。
  Forward 的独立 `Reflection probe previews` GPU pass 在 GPU Hotspots 单独成行。
  Release editor 在 Profiler 页测 8 个已烘焙、可见且未遮挡的球，Icons 固定关；该 pass GPU 时间
  ≤0.5 ms，并报告 Reflection Probes 开/关帧时间，不新增测量设施。
- DomainSession 持有 LightingBake。Auto Preview 默认关闭、会话内保存；作者编辑/Undo/Redo/相关热重载标过期，
  手势结束才冻结并排队。选择、相机、切页不触发；开场景不自动烘焙。关闭 Auto Preview 后只标过期。
  没有体积且没有有效反射探针时不发任务；无效反射探针原因按实体记录，其余探针继续。
  GI 的核心有效性在重定位后判定，全部无效也保留外圈采集及完整固定值导出；坏资产按原错误合同报告。
- 方向光的烘焙输入为世界空间方向、颜色、强度、捕获使用的 Ambient Strength 与阴影参数。平移、缩放及绕光轴旋转不使 GI/反射过时；改变方向使两者过时。仅输入修订的方向分量采用 `1e-5` 精度，实际渲染方向不量化；此精度内的细微变化不要求过时。输入计算方式调整后，既有含方向光 recipe 显示旧结果并标过时，不迁移持久数据。
- Preview 先完成 GI Preview，再使用它采集反射；结果只进视口，不发布，不要求保存或项目身份。
  Auto Preview 在手势结束后执行相同的预览流程，永不进入 Final 或自动发布，已关联资产也不例外。
  按过时阶段处理：只改反射探针不使 GI 过时。Preview 的 GI 仍新鲜时只重捕反射；Bake 在完整 Final GI（内存或已发布）新鲜、仅反射过时时复用该 Final GI，只重捕反射。
  Bake 仅运行过期阶段；GI 变化时反射随后更新。只有表面 Lightmap 过期时保留探针结果，直接烘表面；
  全部最新时不启动工作，状态栏显示 `Lighting: Up to date.`。同输入的完整 GI Preview 可直接续 Final。
  Bake Lightmaps Only 仅烘表面；Rebuild All 忽略阶段缓存，从头烘焙所有存在的阶段。
  新目标物理路径为 `<SceneDir>/<SceneStem>_Lighting/Reflection Probe <SceneAssetId>_<ProbeId>.ductbake`，
  内部身份不随实体改名变化；Asset Browser 不展示该文件名，而是在 Scene 父卡下以探针名显示
  **Baked Reflection**，当前 Scene 的未保存改名及 Undo 同步显示。未打开的 Scene 使用保存的实体名录。
  Move/Delete/Restore 仍操作独立资产；Clear Baked 不删除这些条目。Save As 不转移旧结果的归属。
  一次事务发布全部有效探针，等 ProjectAssets 采用/AssetId 可解析、且手势结束后，以一步 `Bake Lighting` 关联。
  发布期间新开始的 Inspector 编辑会推迟关联，保持 `Saving`；手势结束重新核对输入，过期结果不关联。
  无新增关联不加撤销步；关联及其 Undo/Redo 不是烘焙输入。Undo 保留文件，最新预览显示 Not saved。
  已登记项目场景按 GI、Lightmap、Reflection 的依赖顺序运行所需阶段。Lightmap 先显示，
  再独立落盘并以 `Bake Lighting` 关联；保存场景才写入引用。已过期的 Lightmap 在静态不透明
  接收者集合与网格版本一致时继续作为预览；不一致时解除挂载。状态栏按 GI、Lightmaps、
  Reflections 的顺序点名过期层，菜单始终显示 `Bake`。只发布表面结果时显示 `Lightmaps baked`，
  不把仍需重烘的探针报告为完成。
  未登记场景若有可见 Static 接收者，Bake 可走内存路径；仅烘探针的正式 Bake 须有已登记的项目场景。
- 菜单顺序见 [Scene → Lighting](main-menu.md#scene--lighting)，无快捷键或上栏 Bake 按钮。
  在途时仅 Cancel Bake 和 Auto Preview 可用；其他命令返回 `Cancel the bake first`，不会覆盖在途工作。
  预览无需保存，须有探针；Bake Lightmaps Only 须有可见 Static 非空网格。
  Play/Simulate 时不可发起烘焙；Cancel Bake 空闲时为 `No bake running`。
- Clear Baked 以一次可撤销场景编辑 `Clear Baked Lighting` 清空当前场景的反射探针、辐照度体积和表面 Lightmap 引用，
  同时撤掉内存预览，状态栏列出未烘焙的层；不删除或重写任何 `.ductbake` 资产文件，不自动保存场景。
  Undo 恢复引用并重新使用原已发布结果，Redo 再次清空；清除及其 Undo/Redo 与 Bake 关联一样不算烘焙输入，
  Auto Preview 开启也不因此排队。Play/Simulate 中禁用原因为 `Stop Play first`，烘焙进行中为 `Cancel the bake first`，
  无已发布引用或内存完整结果时为 `No baked lighting in this scene`。仅有内存预览时直接清除，不增加空撤销步。
  执行后消息槽显示 `Baked lighting cleared` 并写入 Output Log；Lighting 段按现有规则显示 `Not baked`。
- 每探针状态：无效时仅 `Box size must be positive` / `Capture point outside box` / `Invalid value`；
  其余按最新发布、未发布 Final、当前 Preview、过期结果、无结果依次显示
  `Baked` / `Not saved` / `Preview` / `Out of date` / `Not baked`。Preview 包括使用 Preview GI 采集的反射。
  活动以 ` · ` 追加：`Queued`、`Baking N/M`、`Saving`、`Cancelled`、`Failed`；空闲/完成不追加。
  Cancelled 只表示用户 Cancel；失败保留最后完整结果，不自动重试，不写黑图/半成品。
  Cancel Final 恢复仍为当前输入的完整 Preview 并保留续接状态；Preview 未完成则不建立续接点。
  续接状态归 LightingBake 所有，包含冻结场景、offset/有效性和 GPU 快照；GI 输入变化、文档/项目切换、
  Clear Baked 或关闭程序释放它。
- 状态栏在 status.tool 后加 `Lighting: <文案>`：活动用 Secondary，否则按
  Not baked > Out of date > Preview > Not saved > Baked 取最差的有效探针并用 Muted；无探针或空闲全 Baked 隐藏。
  表面烘焙准备显示 `Lighting: Preparing lightmaps…`，GPU 执行显示 `Lighting: Lightmaps <N>%`。
  消息槽复用 Asset Browser 生命周期：失败 `Lighting bake failed: <根因消息>` 并记 warning 上下文；
  手动保存完成 `Lighting baked` 并记 info（探针数/样本/cube尺寸/耗时）；用户取消 `Lighting bake cancelled`。
  自动完成/取消/过期安静。视口不加烘焙信息。
- Play/Simulate 不取消作者烘焙，Play world 只消费已发布数据，期间标记隐藏、Bake 禁用。

## Scene Irradiance Volume 编辑

- `Create → Environment → Irradiance Volume` 与 Reflection Probe 同组，在世界原点创建根实体，
  自动选中并按 Frame Selected 取景；名称沿用 `.001` 去重，默认 Scale=(10,4,10) m，Probe Spacing=2 m。
  创建与 Fit 都使用现有场景命令/Undo，不新增持久格式。
- Transform 决定世界轴对齐盒；世界位置和各列长度分别确定中心与边长，父级和负缩放生效。
  旋转不改变盒的轴向。Probe Spacing 范围为 0.25–8 m，每轴请求间距为 Probe Spacing × Spacing Scale，数量采用格子中心规则，每体积上限 32,768。
- Inspector 段顺序与 Reflection Probe 一致：`Irradiance Volume` 在前，`Transform` 在后。
  bake-owned 资产引用不显示为作者字段。只消费现有行/NumberField/Button/只读文字 recipe，
  标签和值之间使用贯穿内容区的连续分割线。体积段顺序为：
  1. `Irradiance`：与 `Reflection` 同位置、同样式的只读状态。状态为 `Not baked`、`Out of date`、
     `Preview`、`Not saved`、`Baked`；活动追加 ` · Queued`、` · Baking 640/1,050`、` · Saving`、
     ` · Cancelled` 或 ` · Failed`。这里不显示阶段或 Bounce；`Preview` 只作为结果质量状态。
  2. `Probe Spacing`：现有米制 NumberField，默认 2，范围 0.25–8。
  3. `Spacing Scale`：无单位 XYZ 行，默认 (1,1,1)，每轴必须为有限正数。
     用它沿薄夹层的窄轴加密，避免全局或无关轴同时加密；旧场景缺字段时默认 (1,1,1)。
  4. `Probes`：主文字为 `1,050`，Muted 辅文为 `  15 × 7 × 10`；不显示等式。
     超限时标签和值都为 Error 色，值为 `40,000 · Limit 32,768`。
  5. `Invalid Probes`：始终显示。已有结果时为 `79` 加 Muted `  7.5%`；比例使用该烘焙结果的
     探针总数，不使用已编辑的新网格。无效数为零显示 `0`，无结果显示 Muted `—`。
  6. `Bounds`：值列左对齐、自身宽度的 Secondary 按钮 `Fit to Scene`，将位置/缩放设为当前
     可渲染物的世界 AABB 每侧外扩一个当前 Probe Spacing，进入一次 Undo；不撑满行，不占用标签列。
     后续改变 Spacing 不自动重新外扩；没有可渲染物时保持现有行为。
     手动框选时，朝外的表面与 Bounds 之间至少留一个 Probe Spacing，否则这些表面会从室内探针插值；
     贴合密闭室内的体积可以不留。
  7. 有旋转时在段末显示无标签 Warning 行：`EditorWarning` 图标加
     `Rotation ignored. The volume is always axis-aligned.`。复用并扩展现有 Warning 文字行。
- Hierarchy、Inspector 身份标题、视口实体图标、Asset Browser 的 Baked Irradiance 结果使用
  `EditorIrradianceVolume`，源文件为 `icon-editor-irradiance-volume-48-filled.svg`。
  图形为方框内 3 × 3 实心圆点，沿用现有 tint。视口实体图标跟随 Show → Icons，隐藏不画/不命中，
  锁定仍画但不可从视口拾取。创建菜单与 Reflection Probe 一致，现有条目都不带图标。
- `View → Show → Irradiance Volumes` 位于 Reflection Probes 之后，每视口独立、默认开启，
  仅保存会话内存状态。关闭时只隐藏该视口的体积盒和探针球，实体图标仍由 Icons 控制。
  - 未选中不画盒体或探针球；选中时画盒体 12 棱，沿用 Reflection Probe 选中外框的
    1 logical px Accent、投影和裁剪规则。有结果时增加全部探针球，位置采用实际重定位结果；
    无结果时只有盒体。Show → Irradiance Volumes 同时控制该视口的盒体和探针球。
  有效球按球面法线采样自身 E 并除以 π，无效球纯红，二者半径均为
  `clamp(0.05 × 最小轴间距, 0.05 m, 0.2 m)`。球不受光、不参与光照计算，
  写入 tonemap 前线性 HDR scene color，随场景曝光/tonemap，深度测试并写深度。
- 烘焙与预览入口见 [Scene → Lighting](main-menu.md#scene--lighting)。
  Preview 完成重定位和两轮 32²；Final 复用该完整 GPU 结果、offset/有效性和外圈 Sky，只做一轮 64²。
  Final 不重新放置/分类；三次反弹分别来自 64²、32²、32²，完整 Final 后才采集正式反射。
  传输只计有效核心探针，放置和外圈采集不变；完整集合图集超限在任何采集前报错。
  状态栏依次使用 `Lighting: Placing probes 300/1,050`、
    `Lighting: Placing sky samples 300/786`、`Lighting: Sky visibility 300/786`（额外外侧几何样本）、
  `Lighting: Irradiance preview · Bounce 1/2 · 640/1,050`、
  `Lighting: Irradiance 640/1,050`、`Lighting: Reflections 5/8`。
  空闲显示聚合后的最差状态 `Lighting: Not baked` / `Lighting: Out of date` / `Lighting: Preview` / `Lighting: Not saved`，
  全部 Baked 后隐藏。所有数量带千位分隔符。
- Auto Preview 默认关闭；开启后在手势结束时排队，不因选择、相机或 Clear Baked 重烘。
  全局与局部体积一起烘焙，最多 32 个；保存、关联、过期标记与 Clear Baked 作用于完整集合。
  Clear Baked 以一次撤销操作清除两类结果引用与内存预览，不删除资产；状态回到 `Not baked`，
  Invalid Probes 为 `—`。保存并重新打开场景会重新采用已关联结果。
- 烘焙资产按 recipe 的真实 kind、来源 Scene 与实体身份显示为 **Baked Irradiance**，使用实体名称，
  与 Baked Reflection 共用 Scene 分组、实时改名与 Undo 展示。两类 `.ductbake` 不按扩展名互相猜测。
  原实体已删除或来源 Scene 不存在的结果保留缺失诊断，不自动删资产。

## 视口 Show

Grid、Icons、Reflection Probes、Irradiance Volumes、Bounds 均为每视口的内存设置，不持久化，不改变场景保存状态。
Grid 默认开，控制解析网格；Bounds 默认关，仅为选中且未隐藏的 MeshRenderer 各画一个世界轴对齐包围盒，
不合并子级、不改变探针外框/内框。Bounds 用 TextPrimary、与探针框相同的线宽，Canvas 最上层无深度遮挡。
Play 输出无网格和 Bounds；Profiler 中 Grid/Reflection Probes 控制 slot 0，Icons/Bounds 禁用并提示 `Not available in Profiler`。

### 全局覆盖与局部细节

保留覆盖全场景的原全局体积，在薄墙/空气夹层附近增加较小的精细体积。
重叠处按实际单元体积从小到大选，平局按稳定 SceneEntityId；对象命名、选择和遍历顺序不改变结果。
局部 Bounds 应把接收表面包含在内，并将切换边界放到墙内或光照相容的区域，不能恰好贴着重建表面；
不在明暗两侧之间淡入混光。`Fit to Scene` 仍为全景包围操作，局部范围由 Transform 手动配置。
局部 `Not baked` 时仍可使用已就绪的全局来源；局部结果就绪后，即使有效值为黑或邻域无支持也不回退全局。
`Invalid Probes` 报告几何内部探针数量；它不代表每个接收点都有足够支持。
每个体积继续保存独立 v3 资源，不要求旧单体积工程迁移文件格式。
