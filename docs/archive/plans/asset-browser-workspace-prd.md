# Asset Browser 工作区产品需求

> 归档：2026-09-29。对应代码已经在仓库里。现行行为以源码和架构文档为准，本文不再是施工入口。

> Status: **approved**（维护者 2026-09-06 同意第 2 稿方案，含 §10 决定变更）
> Date: 2026-09-06
> Surface: Editor Workspace · Asset Browser
> Authority after approval: 本文覆盖 Asset Browser 的**一源一父卡结构、标题/类型/状态、Scene 作为原生类型、Filter/Search 递归与摊开子资产、文件夹对象模型（选中/进入/右键/就地命名/重命名）、文件夹删除、Trash 视图、工具条权重、文件夹图标**。
> 不覆盖：源/产物身份分层本身、Import cook、Scene 放置、C-1/C-2 owner 修正、把 glb 从 Content 拿掉。
>
> 配套：[产品闭环计划](asset-browser-product-closure-plan.md)（AB-1～4 历史接线）；
> [架构修正计划](asset-browser-architecture-correction-plan.md)（capability / 命令交接）；
> [工作区实施计划](asset-browser-workspace-plan.md)（本文的执行切片与前置）；
> [交互修正计划](asset-browser-interaction-correction-plan.md)（人工门后的对象菜单 / Trash 图标 / 网格子行 / popup 边）；
> [控件目录](../../reference/editor-ui/control-catalog.md)（批准后由实现批次同步修订，不得长期双合同）；
> [身份库](../../architecture/02-systems/06a-asset-identity-database.md)；
> [ADR-0004](../../adr/0004-asset-publication-and-render-resolution-boundaries.md)。

## 0. 交付结构

本文是一份 PRD，但验收分三块交付，每块有独立前置。实施计划按此切片。

| 块 | 内容 | 前置 | 状态 |
|---|---|---|---|
| **A 投影与状态** | 一源一父卡、子行折叠、Scene 状态空白、Filter 类型表、递归范围、摊开子资产、工具条权重、文件夹图标、去掉死信息 | 无 writer 改动 | 批准即可做 |
| **B 文件夹对象** | 文件夹选中/双击进入、三处右键菜单、就地 New Folder、就地 Rename（含非空）、键盘 | writer 文件夹重命名（一次事务） | writer 前置先落 |
| **C 删除与 Trash** | 递归删除文件夹、引用检查、原子事务、Trash 视图与 Restore | Scene 身份登记 + writer 文件夹删除 | 身份前置先落 |

A 不依赖 B、C。B 的写侧前置和 C 的身份前置是**架构缺口**，不是本 PRD 可以用产品限制绕过的东西（见 §9）。

## 1. 主区到底呈现什么

### 1.1 合同（Duct 对象，Unity 结构）

Duct 一份导入源对应 **一个根 Mesh AssetId**（importer 把源内全部 mesh 合并为一个 `MeshResource`，多 submesh），外加材质/贴图子资产（各自有 AssetId，登记在同一份 `.ductmeta`）。没有 Unity 那种「Model Prefab + 里面再塞一个 Mesh」的双对象。所以：

- 文件夹默认只列 **每个源文件一张父卡**。父卡就是那份可拖进场景的网格。
- 材质、贴图是这份源的**子行**，默认折叠。不是文件夹里的平级卡。
- **不要**再画一张和父卡重复的网格子行。只有导入真的产生多个根 Mesh 时才出现多个网格对象（当前 importer 一份源一个 Mesh，本 PRD 不发明第二张网格卡）。
- 父卡 = 根 Mesh 是 Duct 当前的对象模型（Unity 的父是 GameObject、Godot 是 PackedScene、O3DE 是源文件）。将来引入 Prefab / 层级对象时，父卡对象需重新决定；本 PRD 不预支。

`Content/Scenes` 未展开：

| 标题 | 类型 | 状态 |
|---|---|---|
| `DamagedHelmet` | Static Mesh | 空白 |
| `Main` | Scene | 空白 |

展开 `DamagedHelmet` 之后，**附在这张卡下面**（列表缩进 / 网格不进入文件夹平级流）：

| 标题 | 类型 |
|---|---|
| `DefaultMaterial` | Material |
| 各贴图对象名 | Texture |

规则：

- 父卡标题 = 源文件名去掉扩展名。类型栏已经说明是 Mesh / Scene，标题不写 `.glb` / `.ductscene` / `.ductmesh`。
- 子行标题 = 材质或贴图自己的名字。禁止 `DamagedHelmet.glb / material:0`。
- 成功导入不写状态。禁止 `Artifact recorded`。
- **Scene 是原生作者文件**，类型栏写 Scene，状态空白。禁止把身份库的 `Untracked` 写在 `.ductscene` 上（Godot `.tscn` / Unity Scene / Unreal `.umap` 都不当「没导入」）。`Untracked` 只允许出现在**可 Import 却尚未登记**的外来源（例如有人拷进 Content 的 loose `.glb`）。
- 选中父卡或子行，底部显示源路径 `Content/Scenes/DamagedHelmet.glb`。选中 Scene 则显示其 `.ductscene` 路径。
- 拖父卡 = 现有可放置 Mesh AssetId。材质/贴图子行不能当网格放进 Viewport。
- Content 树不出现 `.duct`，主区不出现 `DamagedHelmet.ductmesh` 卡片。

**闲置主区**（无搜索、Filter = All）：只显示父卡；子资产必须挂在该父卡下，不能变成目录里新的一排卡。

**Filter 或搜索命中时**：匹配的子资产**摊进当前内容区**（对齐 Unity `t:Material` 会找到 FBX 里的材质）。这不是闲置态的平级卡。列表/树用三角；网格展开三角在预览左上角的底板上（类型行只是说明、不是热区）；行为与列表同一套父子模型。

不改成 Unreal：导入后把 glb 从浏览器拿掉、在 Content 生成独立原生资产。那是另一套身份分层。

调研摘要与引用见文末附录。其余交互见 §4、§6。

## 2. 问题

当前导入与身份合同是对的：Content 里保留 glTF 源，`.ductmesh` 写在 `.duct/artifacts/`，Scene 引用 AssetId。错的是 **投影结构与文件夹模型**：

- 把一份源的材质/贴图拆成文件夹里的平级卡片，标题还带 `文件名 / key`（`editor_asset_browser_projector.cpp` 对每条 `ProjectAssetRecord` 出一行）。
- 成功导入的每张卡写 `Artifact recorded`；Scene 卡片写 `Untracked`，看起来像导入失败。
- Filter 菜单有 Prefab（分类器从不产出 Prefab，永远空）；Filter Material 依赖「子资产当平级卡」，嵌套之后会空。
- 搜索与 Filter 只看当前目录，不含子目录。
- `+ Add` 菜单里只有 New Folder 能用，`New Material` / `New Prefab` 是 disabled 占位；`addEnabled` 由三者 OR 撑着。
- New Folder 走结构化模态（`assetPathForm`，空名 + Cancel / Apply），不像资源管理器。
- 文件夹不能选中（单击即进入）、没有双击、不能右键、不能重命名、不能删除；网格把 20px 文件夹 glyph 拉到 48px，发糊。
- Import / Refresh 和 Add 排成同一组幽灵文字，权重不对。
- Delete 后靠原位 `Trashed` 幽灵行 Restore；删掉文件夹后还原入口跟着目录一起没了。
- `.ductscene` 在身份库里没有登记（无 `.ductmeta`、无 AssetId），所以既显示 `Untracked`，又无法进入 Trash / 引用模型。

## 3. 用户与场景

- **用户**：在 Duct Editor 里搭场景的人，刚导入一个 glTF，或要在 Content 下建目录。
- **主路径**：Import glTF → 文件夹里看见一张 `DamagedHelmet` 父卡 → 展开看到材质/贴图 → 把父卡拖进 Viewport。
- **目录路径**：Add 菜单、右键（树 / 文件夹 / 空白）或 Ctrl+Shift+N → 出现 `New Folder` → 就地改名。
- **整理路径**：右键文件夹 → Rename → 就地改名（文件夹里有资产也可以）。
- **删除路径**：右键文件夹 → Delete → 确认清单 → 整棵子树离开 Content → 出现在 Trash 视图，从那里 Restore。
- **查找路径**：Filter Material / 搜索材质名 → 当前目录及子目录里匹配的子行摊出来，不必先展开父卡。
- **现行绕路**：看扩展名和 `Artifact recorded` 猜是否导入成功；用模态给文件夹起名；Add 菜单里唯一能点的是 New Folder。

## 4. 已锁定决定

| 主题 | 决定 |
|---|---|
| 源与产物分层 | **不变。** 不把 `.ductmesh` 复制进 Content，不改 AssetId / ArtifactId。 |
| 浏览器结构 | **一源一父卡（父卡 = 根 Mesh）。材质/贴图嵌在下面。** 不克隆 Unity 的 Model Prefab + Mesh 双行，也不做 Unreal 的独立原生资产目录。 |
| Scene 状态 | **Scene 是原生类型。** 类型 Scene，状态空白。不在 `.ductscene` 上显示 `Untracked`。 |
| Scene 身份 | **Scene 进入身份库。** `.ductscene` 作为原生作者源登记 AssetId + `.ductmeta`，无 cook 产物。这是 C 块前置（见 §9），不是显示层修饰。 |
| Filter | 类型列表只含现有种类：**All assets、Static Mesh、Scene、Material、Texture**。没有 Prefab。 |
| 搜索 / 类型过滤 | 范围是**当前文件夹及其子文件夹**（对齐 Unreal `FilterRecursively` / Unity 搜索）。闲置 All：只显示父卡。Filter 或搜索命中子资产时**摊平列出**（对齐 Unity `t:Material`）。命中的子目录项在卡片/行上显示相对所在目录。 |
| `+ Add` | **保留**在工具条，是「在当前目录新建内容」的入口。菜单：**New Folder**、**Import…**。不放 disabled 占位；有真实资产工厂时再加项（对齐 Unreal Add 菜单 = Import to… + New Folder + 资产类型）。 |
| New Folder 入口 | Add 菜单、右键（树 / 文件夹 / 空白）、**Ctrl+Shift+N**（Unity / Unreal 同键）。 |
| 新建文件夹 | 立即创建默认名，**就地编辑**。不弹 New Folder 模态。 |
| 默认文件夹名 | `New Folder`（与现行英文 UI 一致）。冲突为 `New Folder (2)`、`New Folder (3)`。 |
| 首次改名 Esc | 结束编辑，**保留**这个文件夹及其默认名（对齐 Unreal / Explorer）。 |
| 就地编辑失焦 | 点击别处 = **提交**（对齐 Unity / Unreal / Explorer）。非法则按 §6.3 留在编辑。 |
| 文件夹 Rename | **就地，含非空文件夹。** writer 在一次事务里改目录名并更新其中全部源的 locator（`.ductmeta` 与索引）；与现有单资产 `Move` 同一套 locator 更新，不是「先复制再删」。不接受「仅空文件夹」的产品限制。 |
| 资产 Rename / Move | 单资产对话框行为**本 PRD 不改**（后续统一为就地是已知欠账，见 §5.2）。 |
| 删除文件夹 | **递归、原子。** 子树内所有已登记文件（源包含其子资产、Scene）走同一套 per-AssetId Trash；外部引用无法证明安全则整次失败，不半删。 |
| Trash / Restore | 活的 Content 里**不再留幽灵卡**。Restore 入口是源树里的 **Trash 视图**（虚拟节点，不是 Content 下的 `.duct` 文件夹）。这是 Duct 自己的设计（没有 Undo、又不用 OS 回收站时的箱子），不是对齐某家引擎。还原写回原来的源路径，父目录不在了就建回来。按条目 Restore，不要求「一条目还原整棵文件夹」。 |
| 键盘 | 主区：Enter 打开 / 进入，Backspace 上一级，F2 重命名，Delete 删除（走确认），Esc 取消编辑。 |

## 5. 范围

### 5.1 做

**A 投影与状态**

1. 资产主区改为 **一源一父卡 + 可展开的材质/贴图子行**；Scene 状态空白；按 §1.1。
2. Filter / 搜索：类型表按现有种类；范围含当前目录及子目录；命中子资产时摊平；子目录命中项显示相对目录。
3. 文件夹图标在树与网格使用匹配绘制尺寸的图，不再把 20px glyph 拉伸成内容缩略图。
4. 工具条：Add 菜单 = New Folder + Import…；Import 升为同级命令按钮；Refresh 降为图标。
5. 去掉内容区重复且无控件的 `Sort: Name · Group: None`。

**B 文件夹对象**

6. 文件夹：选中 vs 进入、三处上下文菜单、就地创建/重命名（含非空）、键盘。
7. Ctrl+Shift+N 新建文件夹。

**C 删除与 Trash**

8. 文件夹删除（含非空）：确认清单、引用检查、原子事务。
9. Trash 视图：离开 Content 的条目可 Restore；还原重建原路径。

**文档**

10. 批准后同步控件目录与 `editor-app.md` 中「New Folder 走标准对话框」的过期句子。

### 5.2 不做

- 实现 New Material / New Prefab / 独立 Texture importer / Prefab 管线（Add 菜单也不放它们的占位）。
- GPU 缩略图、材质球预览。
- 把产物文件露进 Content，或让 Browser 去读 `.duct/artifacts` 当导航根。
- Unity 式 Extract Materials（把子资产变成独立源文件）。
- 改成 Unreal：导入后从浏览器拿掉 glb、在 Content 生成独立原生资产。
- 资产就地重命名（仍用现有 Rename 对话框；文件夹就地 + 资产对话框的双轨是已知欠账，单独立项）。
- Show in Explorer、多选、拖文件夹 / 资产移动、Duplicate、Favorites、Undo 删除。这些是成熟引擎的标配，作为后续项记录，不在本 PRD 验收。
- 从确认框跳转到引用者（确认框只**列出**引用者路径）。
- 「一键 Restore 整个目录」（Restore 仍按条目）。
- 对 loose `.glb`（`Untracked`）的就地登记动作；其入口是待决产品问题（§9）。
- C-1/C-2 capability 粒度与 dispatcher 交接（仍走架构修正计划）。
- 中文 UI / 把默认文件夹名改成「新建文件夹」。
- Dock、Command Menu 家族、Hit 测试基础设施（DGUI 已有 `doublePressed`，双击不是新基础设施）。

## 6. 行为

### 6.1 主区结构

按 §1.1。

- **闲置（无搜索、Filter = All）：** 只显示当前目录的父卡与直接子文件夹。子行不得进入平级卡片流。列表用三角展开；网格展开三角在预览左上角的底板上，类型行不是热区。
- **Filter 或搜索激活：** 见 §6.7。

### 6.2 文件夹对象

文件夹是 Content 路径定位符，不是 GUID。它必须能被**选中**，不能只会「点一下就进去」。

- **网格 / 列表：** 单击选中；双击或 Enter 进入该目录。右键：先选中再打开文件夹菜单。
- **树：** 单击选中并导航到该目录（与现在一致）；右键打开同一套文件夹菜单，不额外触发进入。
- **空白内容区：** 右键打开针对**当前目录**的菜单：**New Folder**、**Import…**（能力允许时）。

文件夹菜单（能力允许时）：**New Folder**、**Rename**、**Delete**，label 只有命令名。Content 根菜单**省略** Rename / Delete，只留 New Folder。扫描中命令仍在，禁用，字不变；原因走底部反馈。不得把诊断句写进菜单字，不得假成功。

### 6.3 就地命名

New Folder 与文件夹 Rename 共用同一套就地编辑：

1. Add 菜单 / 文件夹或空白菜单 / Ctrl+Shift+N → New Folder。
2. writer 在当前目录创建空文件夹 `New Folder`（或下一个空闲序号）。
3. 扫描中禁止提交；失败用底部诊断，不弹大表单。
4. 提交到快照接纳之间：底部显示 pending，文件夹命令禁用；快照接纳后**选中该文件夹，名字进入编辑**（pending rename 必须跨 revision 活着）。
5. Enter 或失焦提交新名；非法名、空名、`.` / `..`、冲突、越界：**留在编辑**，底部说明原因，磁盘仍是提交前的名字。
6. Esc：退出编辑。若这是刚创建后的第一次编辑，文件夹留在默认名；Rename 场景恢复改名前的名字。
7. 已存在文件夹的 Rename（菜单或 F2）同一套字段。非空文件夹提交时 writer 在**一次事务**里改目录名并更新其中所有源的 locator；提交期间该文件夹命令禁用；失败则目录与 locator 都保持提交前状态。

就地字段消费现有 DGUI 文本输入（`dgui_controls` 文本输入），由控件目录登记为 Asset Browser 文件夹命名 recipe。禁止再造一套模态当「就地」。

资产 Rename/Move 仍走现有 `assetPathForm`。文件夹 New Folder / Rename **不再**进入该表单。文件夹 Delete 走 §6.6 的确认。

### 6.4 工具条

从左到右的命令簇：

1. **Add**：保持现行 raised + 橙色加号。菜单：**New Folder**、**Import…**。两项都是能用的；扫描中整颗 Add 禁用但不隐藏。
2. **Import**：与 Add 同级的命令按钮（与 Add 菜单里的 Import… 同一动作，对齐 Unreal Add / Import 并排）。行为不变：owner-window 文件选择器，glTF/GLB。
3. 分割线，然后是后退 / 前进 / 上一级 / 面包屑。
4. **Refresh**：图标工具，放在搜索一侧或导航簇末尾。扫描中禁用。

紧凑宽度：Add / Import / Refresh 可收成图标，语义不变。

### 6.5 文件夹图标

`EditorAssetFolder` 的 20px 图集角色只用于 **树行与列表行** 的小图标，绘制边长接近图集密度（约 16–20 logical px），禁止拉到 24px 以上还不换图。

网格卡片使用**内容尺寸**的文件夹图（与卡片预览区匹配的独立角色或更大栅格），不得把 20px glyph 拉到 48 logical px。

### 6.6 删除文件夹

删的是 **Content 路径下的整棵子树**，不是「只删空目录」。今天 `EditorProjectAssets` 有 `CreateFolder`、单资产 `Move` / `Trash` / `Restore`；`Trash` 按源 AssetId 归档到 `.duct/trash/<AssetId>/` 并写 `record.json`。文件夹删除是新 writer 命令，不能假装对目录逐个调用现有 Trash。

前置：**Scene 已登记身份**（§4）。在此之前 C 块不进入实现；不允许为「无 AssetId 文件」另造第二套归档。

1. 不能删 Content 根。
2. 递归收集该路径下：已登记条目（源包含其材质/贴图子资产、Scene）、子文件夹。若子树内存在**未登记**文件（loose 外来源），确认框列出并整次拒绝，不静默删除、不静默保留。产物仍在 `.duct/artifacts/`，不作为 Content 导航项；源被 Trash 后走现有产物保留/归档合同。
3. 对每个已登记条目做现有引用检查（`ValidateProjectAssetRemoval`），但删除集合要当一个集合看：
   - **内部引用不挡**：被删子树里的 Scene / glTF / material 引用同一子树里的 Mesh，不算外部占用（对齐 Unreal / Godot / Stride：同时删的不算问题）。
   - **打开的 Scene**：若其源文件也在被删子树里，同样视为内部，确认文案要写明该 Scene 会离开 Content；若打开的 Scene **在子树外**且引用子树内资产，挡删除。
   - **外部引用挡删除**：子树外的已保存 Scene、打开 Scene、未知引用格式。未知引用不能当零引用。
4. 任一条目无法证明安全 → **整次失败**，目录和文件原样留下。禁止先删一部分再报错。
5. 确认对话框列出：文件夹名、将移除的条目数量与名称（按类型：Static Mesh / Scene，可滚动）、挡删除的外部引用者路径。主按钮是 DestructiveCommit（Delete），不是 Apply。
6. 用户确认后，**同一** `ProjectAssetWriteSession`：所有条目走 `.duct/trash/<AssetId>/`（可 Restore）；空子目录最后从 Content 去掉。
7. Restore 不在原文件夹留幽灵卡。条目出现在 §6.8 的 Trash 视图，按条目 Restore。
8. 空文件夹：没有条目则只去目录，仍要确认（避免误触）。

禁止：对 Content 做操作系统 `rmdir` / `Remove-Item -Recurse`；只删空壳留下里面的 glb；未知引用当零引用；为无 AssetId 的文件发明第二套归档；删完后在原 Content 路径留幽灵卡当 Restore UI。

### 6.7 Filter 与搜索

Filter 菜单只列现有种类：All assets、Static Mesh、Scene、Material、Texture。选择 All assets 是清除过滤的唯一菜单动作（与现行控件目录一致）。

范围：**当前文件夹及其子孙文件夹**。类型过滤仍保留目录导航（子文件夹照样出现，便于往下走）。

命中规则：

1. Filter = All 且搜索为空：只显示该层父卡（及子文件夹）。
2. Filter = Static Mesh / Scene：列出范围内匹配的父卡 / Scene 文件。
3. Filter = Material / Texture，或搜索字符串命中子资产名：把匹配的**子行摊进内容区**。用户不必先展开父卡。选中该子行时底部仍显示所属源路径。
4. 搜索同时匹配文件夹名（现行行为）和父卡标题。
5. 来自子目录的命中项在卡片副标题 / 列表列显示相对所在目录（如 `Scenes/`），避免同名混淆（对齐 Unity 搜索态显示路径、Unreal folder 列）。

禁止：闲置 All 时把子资产再画成平级卡；Filter Material 得到空目录只因为子资产被藏在未展开的父卡里。

### 6.8 Trash 视图

活目录里当它没了；还原发生在目录外面的箱子里。箱子是 Duct 已有的 `.duct/trash/<AssetId>/`，不是 OS 回收站。这是 Duct 自己的设计：调研的引擎在没有 Undo 时用 OS 回收站或直接永久删，Duct 有身份归档、没有 OS 回收站依赖，所以在源树里给箱子一个位置。

1. 源树在 Content **旁边**放一个虚拟 **Trash** 节点（像 Unity Favorites，不是 Content 里的普通文件夹，也不把 `.duct` 露进 Content）。
2. 条目 Trash 成功后，原 Content 路径不再显示该卡。Trash 视图列出可 Restore 的条目（名称、类型、原路径）。
3. Restore 仍走现有 per-AssetId writer：写回 `record.json` 里的原项目相对路径；父目录缺失则创建。目标冲突时失败并保留归档（现行合同）。
4. 单资产右键 Delete 确认后同样进 Trash 视图，不再在原文件夹留 Restore 行。
5. 扫描中禁用 Restore。

禁止：把 `.duct/trash` 画成 Content 导航项；用操作系统回收站充当产品 Trash。

## 7. 需求与验收

| ID | 块 | 需求 | 怎么验收 |
|---|---|---|---|
| P-1 | A | 未展开时每个源文件只有一张父卡 | `Scenes` 未展开时是 `DamagedHelmet` 与 `Main` 两张（外加文件夹），不是 8 张平级卡 |
| P-2 | A | 展开后只有材质/贴图子行，标题是对象名 | 展开 `DamagedHelmet` 可见 `DefaultMaterial` 与贴图；没有第二张 Static Mesh 子行；没有 `….glb / …` |
| P-3 | A | 成功导入不显示 Artifact recorded；Scene 不显示 Untracked | `DamagedHelmet` 与 `Main` 的 Status 均为空白；全库无 `Artifact recorded`；`.ductscene` 行无 `Untracked` |
| P-4 | A | 选中父卡或子行后底部显示源相对路径 | 选中 `DamagedHelmet` 后底部含 `Content/…/DamagedHelmet.glb` |
| P-5 | A | Add 在工具条；菜单 = New Folder + Import…；无占位 | 菜单恰好两项且都可用（空闲时）；扫描中 Add 禁用不隐藏 |
| P-6 | A | Import 为命令按钮；Refresh 为图标 | 目视：Import 有底板；Refresh 不是 Add 旁第三段文字 |
| P-7 | A | 文件夹图标清晰 | 网格文件夹边缘不呈 20px 放大；树图标不撑满 28px 行到发糊 |
| P-8 | A | 去掉 `Group: None` 死信息 | 内容头不再出现该字符串 |
| P-9 | A | 不把产物路径暴露为 Content 导航项 | Content 树不出现 `.duct`；拖放仍用 AssetId |
| P-10 | A | Filter 只含现有类型；Material/Texture 摊开子资产 | 菜单为 All / Static Mesh / Scene / Material / Texture；无 Prefab。在 `Scenes` 选 Material，不展开父卡也能看见 `DefaultMaterial` |
| P-11 | A | 搜索命中子名并覆盖子文件夹；子目录命中显示所在目录 | 在 Content 根搜 `DefaultMaterial` 能出现该子行；搜 `Helmet` 能找到 `Scenes` 下的父卡且显示 `Scenes/` |
| P-12 | B | 右键 / Add / Ctrl+Shift+N New Folder 立即落地并就地改名 | 无 New Folder 模态；三处右键、Add 菜单、快捷键都能建；Enter 改名成功；失焦提交 |
| P-13 | B | 文件夹可被选中；网格双击进入 | 单击不导航；双击 / Enter 导航；树单击仍导航；Backspace 上一级 |
| P-14 | B | 树、网格文件夹、空白处有文件夹菜单 | 三处都能 New Folder；文件夹能 Rename / Delete；Content 根菜单只有 New Folder，没有 Rename / Delete |
| P-15 | B | 非空文件夹就地重命名，内部资产身份不变 | 含 `DamagedHelmet` 的目录改名后，父卡仍可拖放（AssetId 不变），底部路径显示新目录；失败时目录与 locator 都不变 |
| P-16 | B | 就地改名非法输入不丢目录 | 空名 / `..` / 冲突：留在编辑、底部有原因、磁盘不变；Esc 首次编辑保留 `New Folder` |
| P-17 | C | 删非空文件夹递归处理里面的文件 | 含已登记源、无外部引用：条目进 `.duct/trash/<AssetId>/`，该目录从 Content 消失。子树外 Scene 仍引用其中 Mesh：整次失败且文件还在。子树内 Scene 引用其中 Mesh：不挡删除 |
| P-18 | C | Scene 与源同一套 Trash | 删含 `Main.ductscene` 的目录时确认清单以 Scene 列出该文件；Content 里消失；`.duct/trash/<SceneAssetId>/` 存在；Trash 视图能 Restore 它 |
| P-19 | C | 删空文件夹只去目录 | 空 `New Folder` 确认后消失；不能删 Content 根 |
| P-20 | C | Trash 视图还原条目；原文件夹无幽灵卡 | 删 `DamagedHelmet` 后 `Scenes` 里没有它；源树 Trash 里有；Restore 后回到原路径。删掉其所在文件夹后再 Restore，父目录被建回 |
| P-21 | C | 子树含未登记文件时拒绝 | 目录里有 loose `.glb`：确认框列出、Delete 禁用或提交失败，Content 不变 |

手动门：用测试项目打开 Asset Browser，按块走 P-1～P-21。自动门：投影测试锁住显示名/状态字符串（Scene 无 Untracked）；递归范围与子目录路径显示；Material 过滤摊出子资产；Filter 不含 Prefab；文件夹创建默认名与冲突序号；就地提交/非法名失败不丢目录；非空文件夹重命名 locator 更新与失败回滚；文件夹删除的外部引用阻挡、内部引用不挡、整次回滚、Scene 进入 `.duct/trash/<AssetId>/`；Trash 视图 Restore 重建路径。GPU 门不因本文重跑，除非误改放置路径。

## 8. 实现时必须改的文档（同一批次）

批准并落地时，同一 diff 更新：

- `docs/reference/editor-ui/control-catalog.md`：Asset Browser 操作（一源一父卡、Scene 状态、Filter 类型表、递归搜索与摊平子资产、就地命名、Add 菜单内容、文件夹删除确认、Trash 视图、Import/Refresh 权重、文件夹图标尺度、键盘）。
- `docs/architecture/05-infrastructure/editor-app.md`：删除「New Folder 走跨帧 form」作为现行合同的句子，改为就地编辑 + 资产对话框仍由 composition 拥有。
- `docs/architecture/02-systems/06a-asset-identity-database.md`：Scene 身份登记合同（C 块前置落地时）。
- 本文 Status 改为 approved 仅当维护者书面批准。

禁止只改代码不改目录，也禁止实现前把控件目录改成尚未存在的行为。

## 9. 前置、风险与停止

### 9.1 架构前置（不得用产品限制绕过）

| 前置 | 阻塞 | 现状 | 要求 |
|---|---|---|---|
| writer 文件夹重命名 | B（Rename、非空） | 只有 `CreateFolder` 与单资产 `Move`（更新 `.ductmeta` + 索引） | 一次 `ProjectAssetWriteSession` 事务：目录改名 + 子树内全部源 locator 更新。禁止「先复制再删」、禁止把 Rename 限成「仅空文件夹」 |
| Scene 身份登记 | C（Trash / 引用 / 确认清单） | `.ductscene` 无 `.ductmeta`、无 AssetId，身份库不认识它 | `.ductscene` 作为原生作者源登记 AssetId（无 cook 产物）；Trash / Restore / `ValidateProjectAssetRemoval` 对它与 glTF 源同一套。禁止为「无 AssetId 文件」另造归档 |
| writer 文件夹删除 | C | 无 | 递归收集 + 集合引用检查 + 同一事务 Trash 全部条目 + 去目录 |

### 9.2 待决产品问题

- loose `.glb`（`Untracked`）的登记入口：右键 Import（就地登记）还是只允许 Import 对话框拷入？本 PRD 不决定，A 块只保证它显示为 `Untracked` 且不可拖放。
- 资产 Rename 是否跟进就地：不在本 PRD，单独立项。

### 9.3 停止条件

- 任何把 `.ductmesh` 写进 Content、或按产物路径当 Browser 主键，停止。
- 把子资产继续画成文件夹平级卡片（只改标题），停止。
- 在父卡下再画一张重复的 Static Mesh 子行，停止。Duct 没有独立的 Model Prefab 对象。
- 在 `.ductscene` 上显示 `Untracked`，停止。
- Filter 菜单加入 Prefab，或 Filter Material 因未展开父卡而空，停止。
- Add 菜单出现 disabled 占位项，或 Add 因菜单为空被藏掉，停止。
- 就地编辑若去做第二套文本控件家族，停止，改接到现有 DGUI 文本输入 + 目录登记。
- 文件夹 Rename 用「仅空文件夹」交付、或用复制+删除模拟，停止。
- Scene 未登记身份就开始 C 块、或为无 AssetId 文件另造归档路径，停止。
- 用原 Content 路径上的幽灵卡充当 Restore UI，或把 `.duct/trash` 画进 Content 树，停止。
- 删除文件夹时对 Content 做操作系统递归删除、或只删空壳留下源文件，停止。
- 文件夹删除在引用检查失败后半删，停止。
- 启用 New Material / New Prefab 的真实写入，停止。
- C-1/C-2 与本文缠在一起改，停止。

## 10. 批准与本稿决定变更

维护者书面批准本文后，才允许改控件目录并实现。未批准前本文只是产品草案。

第 2 稿相对第 1 稿改动的决定，需维护者逐条确认：

| 主题 | 第 1 稿 | 第 2 稿 | 依据 |
|---|---|---|---|
| Add 菜单 | New Material / New Prefab 可见不可用；不含 New Folder | New Folder + Import…；无占位 | 全 disabled 菜单是死 UI；第 1 稿 §2 自己把 Filter 里的 Prefab 当 bug；Unity / Unreal / O3DE 都把 Folder 放 Create / Add |
| New Folder 入口 | 只右键 | Add + 右键 + Ctrl+Shift+N | Unity / Unreal 同键；Godot「只右键」的 New Folder 其实是对话框 |
| 文件夹 Rename | 仅空文件夹 | 含非空，writer 一次事务 | 7 个调研引擎无一限制为空；`Move` 已有 locator 更新 |
| Scene 身份 | 显示层抹掉 `Untracked`；删除时走第二套「无 AssetId 归档」且不可 Restore | Scene 登记身份，Trash 同一套；C 块前置 | AGENTS Rule 4；三家引擎场景都有稳定身份 |
| Trash 视图定位 | 「对齐 Unity/Godot/Explorer」 | Duct 自有设计 | 调研引擎无一在资产树放 Trash 节点 |
| 搜索结果 | 只在底部显示路径 | 子目录命中显示所在目录 | Unity / Unreal 递归结果都标路径 |
| 交付 | 单块 | A / B / C 三块 + 前置 | 三块前置不同，捆在一起会让 A 等 C |
| 键盘 / 失焦 | 只提 F2 | Enter / Backspace / F2 / Delete / Esc；失焦提交 | 各引擎标配 |

## 附录 A. 调研（不是合同）

合同以 §1.1 为准。下面只说明为什么那样写，以及不要抄错的地方。

| 产品 | 导入 glTF/FBX 后文件夹里看见什么 | 子对象 | 扩展名 | 来源 |
|---|---|---|---|---|
| Unreal Content Browser | 源 glb/fbx **不是**条目。出现的是独立 Static Mesh / Material / Texture 资产 | 与网格**平级** | 界面不写 `.uasset` | [Working with Assets](https://dev.epicgames.com/documentation/en-us/unreal-engine/working-with-assets-in-unreal-engine) |
| Unity Project | **一份**模型文件（主资产是 Model Prefab） | 展开后才有 Mesh / Material；图标视图 Alt+→ 展开 | 默认藏扩展名 | [Sub-assets](https://docs.unity3d.com/6000.0/Documentation/Manual/AssetDatabaseCustomizingWorkflow.html)；[Project window](https://docs.unity3d.com/6000.0/Documentation/Manual/ProjectView.html) |
| Godot FileSystem | **一个** `name.glb`（PackedScene） | 默认不出现；Advanced Import Settings 里 Save to File / Extract 后才独立 | **显示** `.glb` | [Advanced Import Settings](https://docs.godotengine.org/en/4.5/tutorials/assets_pipeline/importing_3d_scenes/advanced_import_settings.html) |
| O3DE Asset Browser | 源文件一行，产物资产作为**可展开子项** | 子项 | 显示 | [Asset Browser](https://docs.o3de.org/docs/user-guide/editor/asset-browser/) |

Duct 落盘是源在 Content、产物在 `.duct/`，结构最接近 O3DE / Unity「一源一父卡」，对象却是 Duct 自己的 **根 Mesh + 材质/贴图子资产**。

### 文件夹交互

| 产品 | 网格单击 / 双击 | 树单击 | 键盘 | 来源 |
|---|---|---|---|---|
| Unity | 选中 / 进入（Enter） | 显示内容 | F2、Delete、Enter、Backspace、Ctrl+Shift+N、Alt+←/→ | [Project window](https://docs.unity3d.com/6000.0/Documentation/Manual/ProjectView.html) |
| Unreal | 选中 / 进入（`OnItemsActivated`） | 设为源 | F2、Delete、Ctrl+Shift+N | [SAssetView](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Editor/ContentBrowser/SAssetView)；[Sources panel](https://dev.epicgames.com/documentation/en-us/unreal-engine/sources-panel-reference-in-unreal-engine) |
| Godot | 选中 / 进入 | 选中并导航 | F2、Delete、Ctrl+D | [filesystem_dock.cpp](https://github.com/godotengine/godot/blob/master/editor/docks/filesystem_dock.cpp) |
| Flax | 选中 / 进入 | — | Enter、Backspace、Delete、Ctrl+D | [Content Window](https://docs.flaxengine.com/manual/editor/windows/content-window.html) |

### New Folder 与重命名

| 产品 | 入口 | 默认名 / 编辑 | 非空重命名 | 来源 |
|---|---|---|---|---|
| Unity | Create 菜单、右键、Ctrl+Shift+N | `New Folder` 就地 | 允许，GUID 引用不受影响 | [ProjectWindowUtil.cs](https://github.com/Unity-Technologies/UnityCsReference/blob/master/Editor/Mono/ProjectBrowser/ProjectWindowUtil.cs) |
| Unreal | Add 菜单、右键、Ctrl+Shift+N | `NewFolder` 立即创建就地改名；Esc 保留 | 允许，redirector | [Sources panel](https://dev.epicgames.com/documentation/en-us/unreal-engine/sources-panel-reference-in-unreal-engine) |
| Godot | **只右键**；无工具条按钮 | **对话框**，不是就地 | 允许，`_update_dependencies_after_move` + UID | [filesystem_dock.cpp](https://github.com/godotengine/godot/blob/master/editor/docks/filesystem_dock.cpp)；[Discussion #9060](https://github.com/godotengine/godot-proposals/discussions/9060) |
| Flax | 右键 | `New Folder (i)` 就地 | 允许 | [ContentWindow.cs](https://gitlab.flaxengine.com/Flax/FlaxEngine/src/commit/8e31c49f1cc02347e18ac87c194a358398ef0c26/Source/Editor/Windows/ContentWindow.cs) |
| O3DE | Create (+)、右键 | — | 允许（Asset Processor relocation，警告引用） | [Asset Browser](https://docs.o3de.org/docs/user-guide/editor/asset-browser/) |

没有一家把 Rename 限制为空文件夹。Unity / Unreal / O3DE 都把 Folder 放进 Create / Add；只有 Godot / Flax 靠右键，而 Godot 的 New Folder 是对话框。

### 删除文件夹

| 产品 | 里面的文件怎么办 | 引用 | 去向 / Undo | 来源 |
|---|---|---|---|---|
| Unity | `MoveAssetsToTrash` 一次调用（递归在 AssetDatabase 内部）；确认框列 ≤3 条路径，写明不可 Undo；不能删 `Assets` 根 | 不检查 | OS 回收站 / 无 Undo | [ProjectWindowUtil.cs](https://github.com/Unity-Technologies/UnityCsReference/blob/master/Editor/Mono/ProjectBrowser/ProjectWindowUtil.cs) |
| Godot | 递归列出将删文件和依赖它们的场景，「Remove them anyway?」 | 警告不阻挡；同批删除的不算 | 逐文件 `move_to_trash`，非原子 / 无 Undo | [dependency_editor.cpp](https://github.com/godotengine/godot/blob/16bb065a/editor/file_system/dependency_editor.cpp) |
| Unreal | 递归删目录内 package；Delete Assets：列出引用者、Replace References、Force Delete | 硬引用挡普通删除；**同时被删的内部引用不算挡** | 永久 + redirector / 无 Undo | [UE 4.1 release notes](https://www.unrealengine.com/blog/41-release-notes)；[Working with Assets](https://dev.epicgames.com/documentation/en-us/unreal-engine/working-with-assets-in-unreal-engine) |
| Stride | 收集子目录资产 | FixAssetReferences；同批删除的排除 | 会话内 **Undo 事务** | [SessionViewModel.cs](https://github.com/stride3d/stride/blob/ed26f6a3/sources/editor/Stride.Core.Assets.Editor/ViewModel/SessionViewModel.cs) |
| O3DE | 目录标志；引擎/项目根拒绝 | Asset Processor CheckDelete，警告 | 永久 / 无 Undo | [o3de commit 40cde77](https://github.com/o3de/o3de/commit/40cde772e6ab6a705878b8ab2b5592c65f09a077) |

Duct 的「外部引用硬挡」比所有引擎严（Unreal 给 Replace / Force，Godot / O3DE 警告放行）；对年轻资产库可以接受，确认框必须列出引用者路径。「同批删除的内部引用不算挡」与 Unreal / Godot / Stride 一致。原子性超过 Godot / Unity（逐文件），必须真事务。

### Scene 状态

| 产品 | 场景在浏览器里 | 会不会写成没导入 | 来源 |
|---|---|---|---|
| Unity | 一等类型，`t:Scene` 含 Scene | 否。`Assets` 下都有 `.meta` / GUID | [Project window](https://docs.unity3d.com/6000.0/Documentation/Manual/ProjectView.html) |
| Unreal | Level 是 World / `.umap`，Asset Registry 原生资产 | 否 | Content Browser 只列已登记资产 |
| Godot | `.tscn` 是原生场景，有 UID，Import dock **没有**导入选项 | 否 | [UID changes in 4.4](https://godotengine.org/article/uid-changes-coming-to-godot-4-4/) |

三家场景都有稳定身份。`Untracked` 是身份库用语，产品面只给**可 Import 却尚未登记**的外来源；Scene 的根治是登记身份，不是隐藏文字。

### Filter / 搜索与子资产

| 产品 | 闲置文件夹 | 类型过滤 / 搜索 | 范围 | 来源 |
|---|---|---|---|---|
| Unity | 只显示父资产，展开才见子资产 | `t:Material` **包含** FBX 内嵌材质；`is:subasset` | All / 选中文件夹（含子目录）；结果摊平并显示路径 | [Search assets](https://docs.unity3d.com/Manual/search-assets.html) |
| Unreal | 材质本来就是平级 uasset | 类型过滤可叠加 | 选中目录，`FilterRecursively`；folder 列 | [UContentBrowserSettings](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Editor/UnrealEd/UContentBrowserSettings) |
| Godot | 不列 glb 内部材质 | 文件名过滤 | 当前目录 | [filesystem_dock.cpp](https://github.com/godotengine/godot/blob/master/editor/docks/filesystem_dock.cpp) |
| Stride | — | 类型 OR / 标签 AND | 「仅选中文件夹」vs「含子文件夹」开关 | [Manage assets](https://doc.stride3d.net/latest/en/manual/game-studio/manage-assets.html) |

Filter 按 Duct 现有种类（Mesh / Scene / Material / Texture），不预支 Prefab。

### Restore 入口

| 产品 | 删完后活目录里 | 从哪还原 |
|---|---|---|
| Unity | 空了，没有幽灵卡 | OS 回收站 / 源控 |
| Godot | FileSystem 里没了 | OS 回收站（`OS.move_to_trash`）；编辑器内 Undo 仍是提案 |
| Unreal | Content Browser 里没了 | 会话 Undo、OS 回收站、Autosaves、源控 |
| Stride | 没了 | 会话内 Undo 事务 |
| Explorer | 原处消失 | 回收站里仍是那棵文件夹 |

没有一家用「原位幽灵卡 + 右键 Restore」，也没有一家在资产树里放 Trash 节点。Duct 的 Trash 视图是自有设计：在没有 Undo、又不依赖 OS 回收站的前提下，给 `.duct/trash` 一个可见的箱子。将来若引入编辑器 Undo 事务，Trash 视图仍是持久化兜底。

### Add 与 New Folder

| 产品 | 工具条 | New Folder 在哪 |
|---|---|---|
| Unreal | **Add** 与 **Import** 并排（再加 Save All）。Add 菜单 = Import to… + New Folder + 资产类型 | Add 菜单 + 右键 + Ctrl+Shift+N |
| Unity | **Create** 下拉：Folder 和 C# / Material 等在同一菜单 | Create + 右键 + Ctrl+Shift+N |
| O3DE | Create (+) | Create + 右键 |
| Godot | FileSystem **没有** New Folder 按钮 | 只靠右键（对话框） |
| Explorer / VS Code | New Folder 是独立命令 | 工具条/功能区 + 右键 |

主流做法是 Add / Create 里既有 Folder 也有 Import / 资产类型。Duct 的 Add 按此放 New Folder 与 Import…，资产工厂有真实实现时再加，不放占位。
