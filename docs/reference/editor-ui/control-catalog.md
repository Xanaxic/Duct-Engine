# Editor UI 控件目录

本文档是 Duct Engine 所有 UI 视觉与交互语言裁定的唯一裁决源。

当前仅完成“下拉选择框”的用户裁定。其余控件类别仍未裁定，禁止从下拉选择框条目推导其他控件的视觉、区域映射或交互契约。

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

- 紧凑的小矩形 trigger，使用轻微圆角；
- trigger 显示当前值，右侧显示向下 chevron；
- 使用普通控件的背景、边框、文字、hover、pressed、open、focus、disabled 与 selection 主题语义，不使用功能专属颜色；
- popup 与 option row 使用统一的普通浮层和选择状态；
- 宽度可以由所在布局决定，但不得因调用位置不同重新发明圆角、颜色、option row 或 popup shell。

普通下拉选择框适用于：

- Project Manager Settings 选择与 Project Sort；
- Editor Global Toolbar UI Scale；
- Asset Browser Filter 与 Sort；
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
