# Editor UI 控件目录

本文档是 Duct Engine 所有 UI 视觉与交互语言裁定的唯一裁决源。

当前仅完成“下拉选择框”、Editor Global Toolbar 的临时 Settings 入口、Asset Browser
Filter 入口、动作按钮四种变体与 Danger 强调级别，以及 Project Manager operation feedback
模态关闭行为的用户裁定。其余控件类别仍未裁定，禁止从这些条目推导其他控件的视觉、区域映射
或交互契约。

现有代码事实见[控件语义盘点报告](control-inventory.md)。

## 下拉选择框

### 语义

下拉选择框用于从一组有限候选项中选择一个当前值。用户点击 trigger 后展开候选项，提交某个候选项后更新产品 owner 持有的当前值。

以下控件不属于下拉选择框：

- 点击后执行命令的菜单，例如 Asset Browser Add；
- 资源或对象选择器，例如 Inspector Asset Property；
- 项目切换等包含独立产品工作流的入口；
- 只有下拉外观、尚未定义产品选择语义的展示字段。

### 默认规则

频繁出现、信息权重较低的下拉选择统一使用普通下拉选择框。产品区域不同本身不构成新增视觉变体的理由。

普通下拉选择框的视觉语言固定为：

- 紧凑的小矩形 trigger，轮廓接近直角矩形，只保留极轻微圆角；不得使用卡片式、胶囊式
  或明显可见的大圆角；
- trigger 显示当前值，右侧显示向下 chevron；
- 使用普通控件的背景、边框、文字、hover、pressed、open、focus、disabled 与 selection 主题语义，不使用功能专属颜色；
- popup 与 option row 使用统一的普通浮层和选择状态；
- 宽度可以由所在布局决定，但不得因调用位置不同重新发明圆角、颜色、option row 或 popup shell。

普通下拉选择框适用于：

- Project Manager Settings 选择与 Project Sort；
- Asset Browser Sort；
- Output Log Channel；
- Inspector Enum；
- Scene Context Bar Grid Size 与 Angle Step；
- Scene Context Deck Choices；
- Console Context。

### 特殊语义

特殊视觉只允许用于语义本身明显不同、需要更高识别权重的下拉选择框。特殊样式必须在本目录中逐项登记；不得因为控件位于新的 panel、toolbar 或 window 就创建新样式。

#### Debug Configuration

Editor Global Toolbar 的 Debug Configuration 绑定运行与构建配置语义，保留独立于普通下拉选择框的强调样式：

- trigger 与 Debug 运行控制形成同一语义组；
- 当前配置与 chevron 保持紧凑 toolbar 表达；
- popup 选中行使用 graphite selected surface、橙色语义强调和左侧强调 rail；
- 该样式只属于 Debug Configuration，不得扩散到同一 toolbar 的 UI Scale 或其他普通选择。

Editor 主 chrome 的 Project 入口尚未完成项目切换工作流裁定，不属于本条目的 Debug Configuration 特例，也不得暂时套用普通下拉选择框。

### 交互契约

- 点击 trigger 打开或关闭候选项 popup；不得直接循环到下一个值。
- hover、浏览候选项、点击外部或取消 popup 不提交选择。
- 点击候选项只提交一次稳定 option identity，并关闭 popup。
- 控件不拥有产品当前值，不得在 draw 阶段直接改写调用方状态。
- 产品 dispatcher 成功后，下一帧 model 才显示新值。
- 产品 backend 拒绝选择时，保留原值并走现有显式错误路径；不得伪装成功、吞掉错误或静默 fallback。
- Scene Context Bar 与 Scene Context Deck 在产品 backend 尚未接通期间，选择候选项触发现有显式错误属于预期行为；打开、浏览和取消 popup 不应触发该错误。

## Editor Global Toolbar 临时 Settings 入口

Editor Global Toolbar 的 UI Scale 不是普通下拉选择框。当前 Settings 窗口尚未实现，因此使用
Settings 齿轮图标作为临时入口：

- toolbar 只显示 Settings 齿轮图标，不常驻显示 `UI Scale` 文本 trigger；
- 点击齿轮打开临时 UI Scale popup，候选项为 Auto、100%、125%、150%；
- 该 popup 只是在 Settings 窗口缺席期间承载现有 UI Scale 设置的占位方案，不定义未来 Settings
  窗口的视觉或信息架构；
- Settings 窗口接入后，UI Scale 应迁入该窗口；不得把当前临时 popup 扩展为第二套 Settings 系统。

## Asset Browser Filter 入口

Asset Browser Filter 是带状态的过滤命令入口，不是普通下拉选择框：

- trigger 使用现有 Asset Filter 图标；过滤生效时由同一图标入口表达 active 状态；
- 点击图标展开过滤菜单，候选项为 All assets、Static Mesh、Prefab、Material、Texture；
- 选择 `All assets` 是清除过滤的唯一菜单动作；不得再增加独立文本 `x` 清除按钮；
- Asset Browser Sort 仍使用普通下拉选择框，Filter 的图标入口不得扩散到 Sort。

## 动作按钮

动作按钮统一使用 Primary、Secondary、Danger、Ghost 四种变体。变体由当前动作在局部操作组中的
优先级、产品 effect 与操作阶段决定，不由旧控件类型、按钮文案、所在 surface 或当前颜色反推。
disabled、selected、default focus 是正交状态，不得通过创建新变体表达。

### Primary

Primary 是当前页面、modal 或局部操作组中最主要的正常前进/提交动作，使用现有产品橙色实心
强调。一个局部操作组通常只能有一个 Primary；不能因为按钮位于 footer 右侧或是唯一按钮就自动
升级为 Primary。

当前映射包括 Open Project、Create Project、Save Template modal 的 Save，以及 Unsaved Changes
的 Save。项目详情中的 Rename、Duplicate、Browse、Open Folder、Save as Template 等普通替代动作
不因动词本身升级为 Primary。

### Secondary

Secondary 是需要保持清晰按钮 affordance、但不是当前主要前进动作的安全普通动作，使用中性
背景、边框与文字状态。Cancel、Close、Dismiss，以及项目详情中的 Rename、Duplicate、Browse、
Open Folder、Save as Template 等普通替代动作属于 Secondary。一个操作组可以有多个 Secondary。

### Ghost

Ghost 是低强调工具动作：静止时不形成醒目的实心按钮块，只在 hover、pressed、selected、focus
等状态下提供必要反馈。小型 modal header 关闭钮、toolbar/icon utility、行内辅助动作与 PM Filter
按钮属于 Ghost；Filter 的 active 表达使用正交 selected 状态，不创建 Filter 专属变体。

Ghost 不得用于普通表单提交、需要明确按钮 affordance 的 Cancel/Close，也不得用于淡化 Danger。

### Danger 语义

Danger 表示该操作最终成功后会删除、移除或清空用户持有的文件/产品记录，或者放弃尚未保存的
工作。是否属于 Danger 由产品 effect 决定，不由按钮文案、所在页面或当前颜色反推。

当前映射包括：

- Project Manager 的 Remove from List、Delete Template 与 Reset Recent List；
- Editor Unsaved Changes 的 Discard；
- 后续具有同等产品后果的动作必须先按本条目分类，不得由 surface 自行选择颜色。

Cancel、Close、Dismiss、导航、过滤与普通设置提交不属于 Danger。关闭一个临时 UI surface 本身
也不构成 Danger。

#### 两级强调与操作阶段

Danger 只有一个破坏性语义，但按操作阶段使用两级强调：

- **Outline**：发起危险操作但本次点击不执行最终事务，只进入明确的二次确认流程；
- **Solid**：本次点击将提交最终破坏性事务，包括确认 modal 的最终动作，以及没有二次确认、
  点击后立即造成损失的动作。

具体映射固定为：

- Project Manager 普通 surface 的 Remove from List、Delete Template 入口使用 Danger Outline；
- Project Manager operation feedback 的 Reset Recent List 恢复入口虽然是推荐恢复路径，但只要
  下一步进入清空 recent list 的确认流程，也使用 Danger Outline；
- Project Manager confirmation modal 的 Remove、Delete Template、Reset 使用 Danger Solid；
- Editor Unsaved Changes 的 Discard 没有第二层确认，使用 Danger Solid；Save 使用 Primary，
  Cancel 使用 Secondary。

不得把 Outline 当作独立的非危险语义或用中性 Ghost 伪装；Outline 与 Solid 必须保留同一个
Danger 语义，供测试、可访问性与后续样式解析识别。

### 共同规则

- variant 在 disabled、default focus 或 selected 状态下保持不变；这些状态只改变对应主题状态；
- 最终 Danger 是操作组的主导动作时，不再并列一个 Primary；Cancel 保持 Secondary；
- modal header 小型关闭钮使用 Ghost，hover 只做中性提亮，不使用 Danger hover；
- PM 的 Button、TextButton、FilterButton 名称不再决定语义；迁移时按上述规则逐个映射；
- surface 的紧凑 toolbar/icon utility 使用 Ghost，独立普通命令使用 Secondary，真正的主要前进动作
  才使用 Primary。

### V2 迁移边界

批 V2 以统一上述语义为优先。为消除当前 PM 对同一操作阶段的表现冲突，允许动作按钮在迁移后
产生有限、可解释的外观变化；例如 Reset Recent List 恢复入口可由当前 Primary 改为 Danger
Outline。这项许可只覆盖 Modal 与动作按钮，不得扩散到窗口 chrome、选中色、scrollbar 或 token
全面收敛，也不授权重新设计未被本目录裁定的控件。

## Project Manager Operation Feedback 模态关闭行为

Project Manager operation feedback 模态保留现有视觉，本条目只裁定关闭行为：

- 标题栏关闭按钮、`Dismiss` 按钮和 Escape 必须进入同一 typed dismiss action；
- dismiss action 由 finalized frame 后的 Project Manager product session 清除 feedback owner 状态；
  surface 不得只关闭本帧 popup、留下下一帧重新打开的 feedback；
- 每次用户关闭只提交一次 dismiss action，不得执行其他项目操作；
- 带 `Reset Recent List` recovery 的 feedback 在进入确认流程时也必须先结束当前 feedback 模态，
  不能让 feedback 在下一帧覆盖确认模态。
