# Modeling workspace

独立 HTML / WebGL 建模交互原型，运行于本机，不接入原生引擎。连接、补洞、焊接与融边复用现有操作会话、展开栏、浮层和文档历史。PRD 未修改，用户视觉验收未完成。

## 运行

```powershell
node labs/modeling_workspace/serve.cjs 4387
```

打开 http://127.0.0.1:4387 。依赖全部本地提供。

## 当前工作方式

- Object 处理场景对象：创建、选择、变换、复制、删除、Hierarchy 和 Inspector。建模工具及参数不出现在 Object。
- Object 的 Join 将所选对象合入活动对象（最后选中、Hierarchy 左侧橙线标识），保留它的身份、名称、轴心及变换；其他网格转换到其局部坐标，保持世界位置，镜像变换修正绕序，不焊接重合顶点。右键 Join、Objects 栏和 Ctrl J 共用文档命令，一步撤销恢复原对象及选区；输入框不触发，Modeling 不提供 Join。零缩放目标无法逆变换时拒绝，且不改变文档。保留各来源的面材质归属、表面颜色、已有逐角 UV、独立边和点；镜像时 UV 与面绕序一同反转。
- Object 的 Origin / Edit（Ctrl .）只移动所选对象的轴心，补偿局部顶点以保持世界几何；复用 Move 手柄、G、轴约束、吸附和精确输入，Inspector 的 Origin 坐标编辑活动对象。Center / Bottom 设到世界包围盒中心／底面中心。操作中 Esc 取消当前移动，空闲 Esc 退出轴心编辑；切换工具或模式退出，普通 Move 继续当前轴心编辑。后续旋转／缩放使用新轴心。
- Separate 使用当前拓扑而非 Join 历史：右键或 P 按不连通部分／材质拆分；Modeling 可将选中点、边、面分离成独立对象。继承原对象变换、面材质及已有 UV，不自动重置轴心；新对象使用新身份，原对象保留第一部分。Object 下选中全部结果，Modeling 留在原对象，均支持一步撤销／重做。不是恢复 Join 前名字、属性的历史 Unjoin；独立线框和点具有渲染、拾取、移动、删除及再次合并能力。
- Modeling 左侧固定展开栏包含 Create / Edit / Surface。Edit 展示紧凑的几何工具入口与当前／最近操作的完整参数；选择命令位于视口上沿 Select 菜单。侧边图标轨道提供折叠状态下的入口。
- Create 支持 Box / Plane / Cylinder 的尺寸、放置预览、连续创建和吸附；Surface 可为对象或当前选中面分配表面颜色，并复用对象内已有材质。当前材质数据是原型的命名颜色槽，不是引擎完整材质资源编辑器。
- Extrude、Bevel、Loop Cut 在视口中操作。浮层保留当前操作的快速数值输入，展开栏同时读取同一个操作的完整参数；确认后展开栏原位保留为最近操作，直接输入修改原结果，Enter 或离开字段提交，Escape 恢复修改前结果。修改参数替换同一条撤销记录。
- Extrude 准备距离为 0；浮层图标可切 Region / Individual，准备时切方式或输出不创建事务、不改变网格。开始拖动或输入距离才预览；Shift E 沿用已准备的方式。
- 快捷键先归视口／输入控件／菜单／飞行操作所有者，再匹配完整组合键；实时操作消费其按键，Q 或 Esc 可退出，不让 E、R 等落入普通工具切换。Shift E、Ctrl B、Ctrl R 分别调用挤出、倒角、环切。
- Delete 在 Object 删除对象，在 Modeling 删除当前选中点／边／面及其关联面，并清理孤立顶点；清空网格保留场景对象，支持一步撤销。右键使用同一命令。独立线框和孤立点也可删除；Dissolve 是独立命令，保留表面并消除内部拓扑，不等同 Delete。
- 再次调用工具开始新一步；不通过最近操作参数叠加操作。开始新操作时不展示上一步参数；操作中的两个界面不持有参数副本。F9 聚焦左栏最近操作字段。
- 倒角保留零宽度开始、鼠标调宽度、滚轮调段数、键盘精确输入、确认与取消。环切保留悬停预览、滚轮调圈数、单击切割或按住拖动滑移。拾取覆盖光标命中的整个四边面，按邻近边确定方向，并在方向交界处保留 8 像素缓冲；轮廓外保留 12 像素拾取容差，不穿透其他对象或不可切面。
- Select boundary edges 是一次选择转换：已选面区域转为边界边，内部共用边排除。Select 菜单与右键菜单共用命令定义和文档判断；空选区、无边界的封闭整网格及几何预览期间不提供该命令，不存在等待点面的 Boundary 工具状态。Loop / Ring 支持点和边域；面域提供 Face Loop。Alt 点击边以确定方向，并在当前域输出点／边／面选区；Ctrl Alt 在点／边域选择 Ring，Shift 追加。面循环沿四边面带延伸，遇到非四边面或非流形分支停止。点／面菜单进入边方向预览后单击提交，Esc 取消；预览与提交共用文档拓扑函数，不增加几何历史。
- 右键菜单随模式及选择域变化；场景飞行、平移、框选、聚焦、撤销与重做保留。

最近操作只重算当前历史末项，不是任意历史步骤的修改器堆栈。后续几何编辑或对象修改会结束前一步的直接修改资格。切换点边面不改变原操作的作用范围。

## 连接、焊接与融边

Modeling 的组件选区可跨可见对象：点击替换，Shift 点击追加/移除，Shift Alt 点击追加另一对象的 Loop。选择和变换保持对象独立；跨对象 Bridge / Merge / Weld 才把参与对象的完整几何归入活动目标对象，保留其轴心。合并与几何编辑共用一次事务，取消或撤销恢复原对象及组件选区，不要求先到 Object 手动 Join。“Sew”作为连接流程，不提供猜测意图的万能按钮；Melt 的表面保留语义使用 Dissolve。

连接预览期间 Shift 点击可修改源选区，再从源网格重算；普通点击、Enter 或勾确认。无效配对不能提交旧结果，可以就地修正。Cuts 为 0 时收起依赖分段的 Smooth/Profile，加分段后显示。多组边界按输入组顺序连接；逐对象加选保留组顺序，批量全选采用对象列表顺序。当前没有单独的任意配对重排面板，需要通过源选区调整输入顺序。

点/边/面切换转换选区：面到边/点取组成元素，点/边到面要求完整边界。工具不适用新域时退出 Select，不能隐藏按钮却继续解释输入。几何撤销在 Modeling 内恢复操作前的组件域与选区；在 Object 内撤销仍留在 Object。

| 目的 | 入口与操作 | 参数与结果 |
| --- | --- | --- |
| 跨空隙接面 | Bridge；选开放边链、闭合环或面区域 | 面区域去掉输入面后接边界。滚轮调 Cuts；展开栏调整配对方向、闭环 Twist、直线/平滑、Profile、材质。多环提供 Pairs / Sequence / Closed sequence。 |
| 封闭开口 | Fill，点/边域 | 平面凹轮廓保留多边形；非平面和带洞区域三角化；嵌套内环作为孔洞，独立区域分别填充。可切三角输出。 |
| 用四边面补洞 | Grid Fill，点/边域 | 闭环，偶数边界；Span 改网格行列，Offset 改边界起点；不把无法形成完整网格的奇数边界伪装成成功。 |
| 合并点 | Merge 菜单或 M | 中心、首选点、活动点、世界距离阈值、各连通岛分别塌缩；首点/活动点只在明确逐点选择顺序存在时出现。全选不发明顺序。 |
| 对齐并焊接整条缝 | 边域 Merge → Seams | 配对边链或闭环，逐对合并；Factor 决定两侧保留位置，可反向、调整闭环起点。不会把整圈压成一个点。 |
| 拖到目标点焊接 | 点域 Weld | 从源点拖到目标点，目标位置保持；Esc/右键取消。已有源选区可以一起并入目标。 |
| 去内部拓扑、保留表面 | Dissolve 或 Ctrl X | 点、边、面域；可只处理近共面区域，默认保留材质边界和 UV 接缝；仅清理操作范围内的共线点。 |

不等顶点数的 Bridge / Seams 按两边弧长补入匹配点，同时切分相邻面并插值其逐角 UV，避免 T 接缝。Bridge 新面的 UV 为沿边界展开的条带，Fill 为投影 UV；不是自动 UV 展开器。原对象 TRS、原有材质槽和不受影响的几何保留。面域右键提供 Flip normals，支持撤销。

Bridge、Fill、Grid Fill、距离与接缝焊接先预览，再确认；确定性合并和 Dissolve 直接执行，展开栏保留最近参数。全部沿用单一事务，回改替换同一历史项，取消恢复源状态和选区。输入不足时工具允许继续选目标；只有无法生成结果时显示局部原因。分支边界、交叉补洞轮廓、重复面和非流形焊接等已检测错误整体拒绝，不静默跳过部分选区。当前不具备任意空间曲面之间的完整碰撞/自交求解。

## 文件职责

- `document.js`：源网格、操作事务、撤销和重做。
- `component_selection.js`：以对象身份分组的组件选择、显式点击顺序和域转换；`state.elements` 仅为活动对象的派生视图，不持有另一份选区。跨对象变换、删除、材质、分离、挤出和倒角按组执行；连接操作在文档输入边界映射到活动对象局部空间。
- `mesh_data.js`：独立边、面材质与逐角 UV，网格分组、提取、追加及拓扑变更的属性映射。
- `mesh_operations.js`：Bridge / Fill / Grid Fill / Merge / Dissolve 的纯几何计算、边界配对和属性插值；输入不原地改写，失败不返回部分结果。
- `bevel.js`：倒角几何计算；按连通部分处理，避免把 Join 后重合但未连接的网格隐式焊接。
- `viewport.js`：Three.js 渲染、拾取、相机、直接操作与预览。
- `app.js`：工具、模式、场景面板与快捷键接线，不保存每种建模工具的操作阶段或参数副本。
- `operation_session.js`：全部参数化建模命令共用的操作入口、参数定义和校验。待选目标时持有准备参数；操作开始后只读取文档事务中的参数，确认后只读取历史末项。
- `operation_editor.js`：左栏 Last operation 的字段渲染与输入处理；不调用几何算法、不保存操作参数。视口模态输入由 `viewport.js` 持有手势状态，参数仍交给 `operation_session.js`。
- `index.html` / `styles.css` / `icons.js`：界面结构、样式和 SVG 图标。
- `vendor/`：本地 Three.js，许可证见其中的 `THREE-LICENSE.txt`。

## 验证入口

```powershell
npx.cmd --yes --package @playwright/cli playwright-cli -s=duct-modeling open http://127.0.0.1:4387 --headed
Get-ChildItem labs/modeling_workspace -Filter '*_checks.mjs' | ForEach-Object { node $_.FullName; if ($LASTEXITCODE) { throw $_.Name } }
Get-ChildItem labs/modeling_workspace -Filter '*_acceptance.cjs' | ForEach-Object { npx.cmd --yes --package @playwright/cli playwright-cli -s=duct-modeling run-code --filename $_.FullName; if ($LASTEXITCODE) { throw $_.Name } }
npx.cmd --yes --package @playwright/cli playwright-cli -s=duct-modeling run-code --filename labs/modeling_workspace/acceptance.cjs
```

2026-09-24：12 个 Node 检查脚本、16 个 `*_acceptance.cjs` 浏览器脚本全部通过，其中 Task 01 主验收有 31 项断言。2026-09-25：12 个 Node 检查脚本复跑通过；场景交互 53/53、单独的基线 `acceptance.cjs` 69/69。浏览器检查通过真实鼠标、键盘和字段操作；`modelingProbe` 只用于读状态。生成截图在被忽略的 `output/`；Task 01 的四张交付截图在 `task01_screenshots/`。自动检查不替代用户视觉验收。

## 操作归属与引擎映射边界

```text
左栏 Last operation（OperationEditor）    视口手势与模态输入（ModelingViewport）
                   ↓                                ↓
              OperationSession：begin / preview / commit / cancel
                                    ↓
             ModelingDocument：源快照、几何结果、单一事务、撤销记录
                                    ↓
                           各工具的几何计算
```

操作阶段由当前事务及准备参数推导，不再维护三套 new / adjust / recent 标志。修改最近结果沿用原始源快照，通过事务的 replacing 引用替换原记录；开始新一步则建立新事务。无效参数不得提交最后一次有效预览。文档统一决定历史末项是否仍可修改，表单不自行判断对象或历史资格。

视口只保留手势所需的指针锚点、捕获、键入中的文本和环切目标；这些不属于几何参数或历史。鼠标、滚轮、精确字段都向同一个操作会话提交参数变化。构造操作通过同一结束入口释放手势并提交。

上述职责用于解释原型接线，不批准引擎 API 或模块设计。迁入引擎时需映射到其实际命令、文档和输入所有者；不照搬 DOM、Three.js 或 JavaScript 类结构。PRD 仍待用户验收后另行修订。

重组前的完整原型保存在 `output/prototype-backups/modeling-workspace-before-rebuild.zip`。任意复杂曲面的完整自交处理、完整 Surface 工具集及原生编辑器接线仍未实现。
