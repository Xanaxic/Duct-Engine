# Editor Workspace UI 宏观计划(v1 专业面板骨架)

> 状态:**active(设计阶段)** · 创建:2026-07-16
> 范围:Editor Workspace(打开工程后的主编辑器页面)的产品逻辑与面板布局设计。
> v1 交付物 = 专业面板骨架 + 空场景 viewport;各面板先立契约与空态,内容逐步填充。
>
> 依据现实:`docs/architecture/CODEBASE_REALITY.md`、
> `docs/architecture/04-editor/editor-framework.md`、`docs/architecture/04-editor/dgui.md`。
> 前置批次:UI0(`docs/plans/batch-ui0-editor-ui-foundation-reconstruction-spec.md`)。

---

## 1. 定位:推翻什么,保留什么

现有 workspace(v0)只是"能跑通闭环"的验证品:Hierarchy / Inspector / Project 三块面板加一个
viewport,布局、视觉、信息架构都不具备产品参考性。**本计划推翻的是 workspace 的产品面**:

| 推翻(重新设计) | 保留(UI0 已固化的底座,禁止绕过) |
|---|---|
| 面板组合、默认布局、信息架构 | DGUI facade(产品代码唯一绘制边界,禁止 `<imgui.h>`) |
| 窗口 chrome(菜单栏 / 工具栏 / 状态栏)的内容与视觉 | PreviewGraphite 主题 token(禁止硬编码颜色 / 尺寸) |
| 各面板内部呈现与空态 | `EditorShell` + dock 布局服务 + 版本化布局持久化 |
| v0 面板的"临时感"交互 | 面板 / 菜单 / 命令 / 文档注册表(L10 框架层) |
| — | `EditorRenderPath` viewport 纹理管线(离屏 → LDR → UI 采样) |
| — | Project Manager 页面(PM3 独立收口,不在本计划范围) |

教训沿用 PM3:**不允许用通用 widget 重新拼凑出"差不多的"视觉**;像素与结构以设计稿 / 视觉
oracle 为准,新面板的绘制内核走 `editor_surfaces` / `editor_widgets` 的既有分层。

---

## 2. 产品逻辑(Product Logic)

### 2.1 心智模型:文档中心的工作台

Workspace 是一个**以场景文档(SceneDocument)为中心的工作台**,对齐业界惯例
(Unity / Unreal / Godot 的公约数),不发明新交互范式:

```
Project Manager ──打开工程──▶ Workspace(加载默认场景,可为空场景)
                                    │
                        ┌───────────┼───────────┐
                     观察层       操作层       资产层
                   Viewport    Hierarchy     Content Browser
                   (看世界)   + Properties   (工程资产,v1 空壳)
                              (选中→编辑)
```

核心循环(v1 即须成立的最小闭环):

1. **选择**:在 Hierarchy 或 Viewport 中选中实体 → 全局唯一 selection(单一事实源,
   由 L10 edit context 持有,面板只订阅不私藏)。
2. **观察**:Viewport 渲染场景(v1 = 空场景:网格地面 + 天空背景 + 编辑器相机)。
3. **编辑**:Properties 显示选中对象属性;修改经命令系统(undo/redo 就绪的
   command registry)落到 SceneDocument。
4. **持久化**:脏标记 → 菜单 / 快捷键保存 → 场景序列化 v5。

### 2.2 全局状态与归属(架构闭环检查点)

| 状态 | 唯一 owner | 面板角色 |
|---|---|---|
| 当前工程 | editor-app bootstrap(L12) | 只读展示 |
| 当前场景文档 + 脏标记 | document registry(L10) | 订阅 / 发命令 |
| 选中集(selection) | edit context(L10) | 订阅 / 发起变更 |
| 激活工具(select/translate/…) | tool manager(L11) | 工具栏发起,viewport 消费 |
| 布局(dock 状态) | editor layout manager(L10,版本化 blob) | 无感知 |
| 主题 token | UiThemeRuntimeStore(L9) | 只读消费 |

规则:**面板之间不直接通信**。所有跨面板协作走上表的 owner(选中、命令、文档事件)。
这是 v1 骨架期就要立住的边界,否则填内容时必然长出面板间私联。

### 2.3 生命周期与失败行为

- 打开工程 → 场景加载失败:进入 workspace 但 viewport 显示错误态(不是崩溃、不是静默空白),
  错误细节进未来的 Console;v1 先在状态栏 + viewport 空态给出可读错误。
- 布局 blob 损坏 / 版本不符:静默回退默认布局(既有行为,保留)。
- 关闭:脏场景 → 保存确认对话框(既有 close seam,保留)。

---

## 3. 布局设计(v1 默认布局)

### 3.1 区域划分

```
┌──────────────────────────────────────────────────────────────────┐
│ ① Menu Bar    File  Edit  Window  Help                           │
├──────────────────────────────────────────────────────────────────┤
│ ② Main Toolbar(全局:snap*/相机* 占位组)        │ [▶ play*] │ … │
├──┬──────────────────────────────────────────────┬────────────────┤
│⑧│                                              │ ③              │
│T │ ④  Viewport(激活态:橙色描边)              │  Hierarchy     │
│o │     (场景视图,空场景:                      │                │
│o │      网格 + 天空 + 编辑器相机)              ├────────────────┤
│l │                                              │ ⑤              │
│s │────────────────────────────────────────────│  Properties    │
│  │ ⑥  Content Browser │ Console(tab)           │                │
│  │     (v1 空壳)      │  (v1 空壳)              │                │
├──┴──────────────────────────────────────────────┴────────────────┤
│ ⑦ Status Bar  scene: untitled ● │ FPS │ grid*/snap* │ 消息        │
└──────────────────────────────────────────────────────────────────┘
                                                       * = 占位,禁用态
```

结构取向 = **Blender / Hammer 2 公约数**:左侧只有窄竖条工具,中央 viewport 最大化,
右侧一整栏是"结构 + 属性"堆叠(Blender 的 Outliner 上 / Properties 下,Hammer 的
Outliner / Object Properties 同理)。选中实体时视线只在右栏内垂直移动(树中选 →
下方改属性),不必横跨整屏。

⑧ **左侧竖向 Tool Strip** 是 Hammer/Maya 系专业 DCC 的标志性结构:一列固定宽度的小尺寸
图标按钮(Select / Move / Rotate / Scale,后续扩展拾取模式、体块工具等),激活工具高亮橙。
工具类操作全部收进竖条;顶部 Main Toolbar 只放全局项(play、snap / 相机设置占位),
避免顶部横排随功能膨胀成两米长。

默认比例(1080p 基准,全部走 metric token,禁止 magic number 直写):
工具条固定窄列;右栏 ~24%,栏内 Hierarchy ≈ 40% / Properties ≈ 60% 垂直分割;
viewport 下方底部区 ~28% 高(仅覆盖中央列,不侵入右栏)。全部面板可拖拽重排 / 关闭,
经 `Window` 菜单可重新打开;`Window → Reset Layout` 恢复默认布局。

### 3.2 面板清单与 v1 骨架范围

| # | 面板 | v1 骨架交付 | 空态文案方向 | 后续填充(非 v1) |
|---|---|---|---|---|
| ① | Menu Bar | File(New/Open/Save/Save As/Recent/Exit)、Edit(Undo/Redo 占位)、Window(面板开关 + Reset Layout)、Help(About) | — | 完整命令 + keymap |
| ② | Main Toolbar | Play 按钮**禁用态占位**;snap / 相机设置占位组(灰置) | — | Play Mode、snap 设置、相机速度 |
| ⑧ | Tool Strip(左竖条) | Select/Move/Rotate/Scale 图标按钮,绑定既有 gizmo tools;激活工具橙色高亮 | — | 拾取模式、更多编辑工具、分组分隔 |
| ③ | Hierarchy(右栏上) | 场景树(空场景 = 仅场景根节点);右键菜单骨架(Create Empty / Delete / Rename) | "Scene is empty — right-click to create an entity" | 拖拽重排父子、搜索、多选 |
| ④ | Viewport | 空场景渲染(网格 overlay + 清屏天空色)、编辑器相机导航(orbit/pan/zoom,既有)、gizmo(既有);左上角小型信息角标(相机模式) | 场景加载失败时显示错误态卡片 | 视图模式切换、多 viewport、拾取 |
| ⑤ | Properties(右栏下) | 无选中 → 空态;选中 → 名称 + Transform 分区(既有反射命令写入) | "Select an entity to inspect its properties" | 组件增删、通用反射属性编辑 |
| ⑥a | Content Browser | **纯空壳**:面板注册 + 空态,不做资产扫描 | "Asset browser coming soon" | asset database 落地后接入 |
| ⑥b | Console | **纯空壳**:面板注册 + 空态 | "No messages" | 接 log sink、过滤、severity |
| ⑦ | Status Bar | 场景名 + 脏标记 ●、FPS;右侧消息槽 | — | 后台任务进度、通知中心 |

原 v0 的 "Project 面板"(工程元数据展示)**取消独立面板**,信息并入状态栏 / Help→About,
避免占用一个 dock 位展示低频信息。

### 3.3 视觉语言:DUCT 石墨黑 × Hammer 2 密度 × Maya 工业图标

美学定调(参考基准已由维护者拍板):**Project Manager 的 DUCT 主题(石墨黑 + 橙)是全局
基因;workspace 的密度与工业感对齐 Hammer 2(Source 2 编辑器);图标语言对齐 Maya 式
功能主义 pictogram。** PM 是门面(大留白、营销页式),workspace 是车间(工具密度优先)。

1. **同一套 token,两档密度。** 颜色 / 字体角色与 PM 完全同源(PreviewGraphite);
   间距 / 行高 / chrome 厚度为 workspace 引入**紧凑档 metric 角色**(compact density):
   面板 tab 小而薄、标题条窄、分隔线细(1px)、内边距显著小于 PM。禁止面板内写死像素;
   缺角色就扩展 token,不许 magic number。
2. **橙色纪律(工业感的命门)。** 橙 = 激活 / 选中 / 焦点语义,仅用于:激活视口描边
   (对应 Hammer 的红描边)、激活工具高亮、选中项、脏标记 ●、危险 / 主要动作按钮。
   **绝不做装饰色**(不做大面积橙底、橙渐变、橙分隔线),否则密度一上来会变成海报。
3. **激活视口橙描边。** viewport 获得焦点时绘制 1–2px 橙色边框(token 化),这是 Hammer
   基因里最直接可移植、且与 DUCT 主题天然融合的一条;未来多 viewport 时该描边即"当前
   激活视口"指示器。
4. **Maya 式图标语言。** 小尺寸(统一 16/20px 网格)、扁平、几何化、单色中性灰
   (来自 token 的 icon 前景角色),激活 / 悬停态才上橙;实心与线性混用但同族一致;
   全部进现有 icon atlas 与 icon registry,禁止彩色拟物图标。工具条、面板 tab、
   Hierarchy 节点、Properties 分区头共用同一图标族。
5. **网格即空场景的"内容"。** 空场景视觉 = 深色天空清屏 + 石墨系网格线(主 / 次级两档
   灰度)+ 轴线用低饱和橙 / 蓝区分 X/Z——对齐图三 Hammer 空网格的观感,让空场景本身
   就有"专业工具待命"的气质,而不是黑屏。
6. **面板壳统一。** 面板 chrome(tab、分隔线、内边距)统一由 `editor_widgets` 的 panel
   shell primitive 提供(紧凑档),所有面板同一套壳,禁止各自画壳。
7. **空态一等公民。** 统一空态组件(居中单色图标 + 主文案 + 次级动作),保证骨架期整屏
   是"专业产品的初始状态",而不是"没写完"。

---

## 4. 分阶段拆解

- **W1 — Shell 骨架**:新默认 dock 布局(左 Tool Strip + 右栏 Hierarchy/Properties 堆叠
  的八区域)、紧凑档 metric token、菜单栏 / 工具栏 / 状态栏新 chrome、统一面板壳与空态组件、
  Window 菜单面板开关 + Reset Layout、Maya 式图标族首批(工具条 + 面板 tab 所需)。
- **W2 — 空场景 Viewport 收口**:空场景默认呈现(石墨网格 + 深色天空 + 相机角标)、
  激活视口橙描边、场景加载失败错误态、状态栏场景名 / 脏标记 / FPS 接线。
- **W3 — 最小编辑闭环回接**:Hierarchy(根节点 + Create Empty/Delete/Rename)、
  Properties(空态 + Transform 分区)、Tool Strip 工具组绑定既有 gizmo tools。
- **W4 — 空壳面板 + 验收**:Content Browser / Console 空壳注册、布局持久化回归、
  视觉验收(见 §5)。

每阶段完成后按 `docs/README.md` 生命周期规则推进;各阶段落地前另立可执行
batch-spec(`batch-w<N>-…-spec.md`),本文件只锚定方向,不承载逐文件改动清单。

## 5. 验收与验证

1. **架构边界**:`tools/check_ui_architecture_boundaries.py` 保持零违规
   (产品层无 `<imgui.h>`);面板间零直接依赖(仅经 L10 owner)。
2. **视觉 oracle**:沿用 PM3 成功模式,为 workspace 增加 fake preview 场景
   (deterministic mock:空场景 / 有选中 / 加载失败三个 scenario),视觉验收以截图矩阵为准。
3. **行为 gates**:布局持久化(重启保留 / Reset 恢复默认)、DPI 变更重建、
   close seam 脏场景确认——均不得回退。
4. **构建 / 测试**:`ctest --preset debug-no-benchmark` 全绿。

## 6. 开放问题(实现前需拍板)

- Q1:面板 tab 是否支持同区多 tab 堆叠(Content Browser / Console 共区已隐含需要)——
  确认 dock 布局服务现状是否直接支持,不支持则 W1 前补。
- Q2:空场景默认天空是纯色清屏还是渐变/程序化天空——W2 拍板,倾向先纯色 + 石墨网格
  (§3.3-5)。
- Q3:Play 按钮占位的禁用视觉(隐藏 vs 灰置)——倾向灰置 + tooltip "coming soon",
  保持布局稳定。
- Q4:Maya 式图标族的生产方式——手绘 SVG 进 atlas 流水线 vs 程序化 canvas 绘制;
  需盘点现有 icon registry 的 SVG→raster 能力后在 W1 spec 中拍板。
