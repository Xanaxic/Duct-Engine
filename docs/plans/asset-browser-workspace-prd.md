# Asset Browser 工作区产品需求

> Status: **draft**（待维护者书面批准后才可按本文改控件目录与实现）
> Date: 2026-09-06
> Surface: Editor Workspace · Asset Browser
> Authority after approval: 本文覆盖 Asset Browser 的**一源一父卡结构、标题/类型/状态、Scene 作为原生类型、Filter/Search 摊开子资产、文件夹就地编辑/删除、Trash 视图还原、Add 与 New Folder 分家、工具条权重**。
> 不覆盖：源/产物身份分层、Import cook、Scene 放置、C-1/C-2 owner 修正、把 glb 从 Content 拿掉。
>
> 配套：[产品闭环计划](asset-browser-product-closure-plan.md)（AB-1～4 历史接线）；
> [架构修正计划](asset-browser-architecture-correction-plan.md)（capability / 命令交接）；
> [控件目录](../reference/editor-ui/control-catalog.md)（批准后由实现批次同步修订，不得长期双合同）；
> [ADR-0004](../adr/0004-asset-publication-and-render-resolution-boundaries.md)。

## 1. 主区到底呈现什么

### 1.1 合同（Duct 对象，Unity 结构）

Duct 一份导入源对应 **一个根 Mesh AssetId**，外加材质/贴图子资产。没有 Unity 那种「Model Prefab + 里面再塞一个 Mesh」的双对象。所以：

- 文件夹默认只列 **每个源文件一张父卡**。父卡就是那份可拖进场景的网格。
- 材质、贴图是这份源的**子行**，默认折叠。不是文件夹里的平级卡。
- **不要**再画一张和父卡重复的网格子行。只有导入真的产生多个根 Mesh 时才出现多个网格对象（当前 importer 一份源一个 Mesh，本 PRD 不发明第二张网格卡）。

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
- 子行标题 = 材质或贴图自己的名字。禁止 `DamagedHelmet.glb / DefaultMaterial`。
- 成功导入不写状态。禁止 `Artifact recorded`。
- **Scene 是原生作者文件**，类型栏写 Scene，状态空白。禁止把身份库的 `Untracked` 写在 `.ductscene` 上（Godot `.tscn` / Unity Scene 都不当「没导入」）。`Untracked` 只允许出现在**可 Import 却尚未登记**的外来源（例如有人拷进 Content 的 loose `.glb`）。
- 选中父卡或子行，底部显示源路径 `Content/Scenes/DamagedHelmet.glb`。选中 Scene 则显示其 `.ductscene` 路径。
- 拖父卡 = 现有可放置 Mesh AssetId。材质/贴图子行不能当网格放进 Viewport。
- Content 树不出现 `.duct`，主区不出现 `DamagedHelmet.ductmesh` 卡片。

**闲置主区**（无搜索、Filter = All）：只显示父卡；子资产必须挂在该父卡下，不能变成目录里新的一排卡。

**Filter 或搜索命中时**：匹配的子资产**摊进当前内容区**（对齐 Unity `t:Material` 会找到 FBX 里的材质）。这不是闲置态的平级卡。列表/树用三角；网格必须有明确展开控制，行为与列表同一套父子模型。[Unity Project 窗口](https://docs.unity3d.com/6000.7/Documentation/Manual/ProjectView.html) 图标预览态用 Alt+方向键展开。

不改成 Unreal：导入后把 glb 从浏览器拿掉、在 Content 生成独立原生资产。那是另一套身份分层。

调研摘要与引用见文末附录。其余交互见 §4。

## 2. 问题

当前导入与身份合同是对的：Content 里保留 glTF 源，`.ductmesh` 写在 `.duct/artifacts/`，Scene 引用 AssetId。错的是 **投影结构**：

- 把一份源的材质/贴图拆成文件夹里的平级卡片，标题还带 `文件名 / key`。
- 成功导入的每张卡写 `Artifact recorded`；Scene 卡片写 `Untracked`，看起来像导入失败。
- Filter 菜单有 Prefab（项目里没有这种资产）；Filter Material 依赖「子资产当平级卡」，嵌套之后会空。
- `+ Add` 和 New Folder 挤在同一菜单，Add 看起来像建文件夹的按钮。
- New Folder 走结构化模态（Cancel / Apply），不像资源管理器。
- 文件夹不能选中、不能右键、不能重命名、不能删除；网格把 20px 文件夹 glyph 拉到 48px，发糊。
- Import / Refresh 和 Add 排成同一组幽灵文字，权重不对。
- Delete 后靠原位幽灵卡 Restore；删掉文件夹后还原入口跟着目录一起没了。

## 3. 用户与场景

- **用户**：在 Duct Editor 里搭场景的人，刚导入一个 glTF，或要在 Content 下建目录。
- **主路径**：Import glTF → 文件夹里看见一张 `DamagedHelmet` 父卡 → 展开看到材质/贴图 → 把父卡拖进 Viewport。
- **目录路径**：在树、文件夹或空白处右键 → New Folder → 出现 `New Folder` → 就地改名。
- **删除路径**：右键文件夹 → Delete → 确认清单 → 整棵子树离开 Content → 已登记源出现在 Trash 视图，从那里 Restore。
- **查找路径**：Filter Material / 搜索材质名 → 当前目录及子目录里匹配的子行摊出来，不必先展开父卡。
- **现行绕路**：看扩展名和 `Artifact recorded` 猜是否导入成功；用模态给文件夹起名；Add 菜单里唯一能点的是 New Folder。

## 4. 已锁定决定

| 主题 | 决定 |
|---|---|
| 源与产物分层 | **不变。** 不把 `.ductmesh` 复制进 Content，不改 AssetId / ArtifactId。 |
| 浏览器结构 | **一源一父卡（父卡 = 根 Mesh）。材质/贴图嵌在下面。** 不克隆 Unity 的 Model Prefab + Mesh 双行，也不做 Unreal 的独立原生资产目录。 |
| Scene 状态 | **Scene 是原生类型。** 类型 Scene，状态空白。不在 `.ductscene` 上显示 `Untracked`。 |
| Filter | 类型列表只含现有种类：**All assets、Static Mesh、Scene、Material、Texture**。没有 Prefab。 |
| 搜索 / 类型过滤 | 范围是**当前文件夹及其子文件夹**（对齐 Unreal：current directory and children）。闲置 All：只显示父卡。Filter 或搜索命中子资产时**摊平列出**（对齐 Unity `t:Material`）。 |
| 新建文件夹 | 立即创建默认名，**就地编辑**。不弹 New Folder 模态。入口是**右键**（树 / 文件夹 / 空白），不进 Add 菜单。 |
| 默认文件夹名 | `New Folder`（与现行英文 UI 一致）。冲突为 `New Folder (2)`、`New Folder (3)`。 |
| 首次改名 Esc | 结束编辑，**保留**这个文件夹及其默认名。 |
| `+ Add` | **保留**在工具条，但是 **mint 引擎资产** 的入口，不是目录动词。不要从工具条拿掉，也不要和 New Folder 排成一家。 |
| Add 菜单 | 只列资产类型：`New Material`、`New Prefab` **可见但不可用**（占位）。**不含 New Folder。** 点击不可用项无效果、不报假成功。 |
| 删除文件夹 | **递归。** 已登记源走现有 per-source Trash；无 AssetId 的文件（含 Scene）列入确认并同一事务归档。外部引用无法证明安全则整次失败，不半删。 |
| 资产 Rename / Move | 单资产对话框行为不变。 |
| Trash / Restore | 活的 Content 里**不再留幽灵卡**。Restore 入口是源树里的 **Trash 视图**（虚拟节点，不是 Content 下的 `.duct` 文件夹）。还原写回原来的源路径，父目录不在了就建回来。仍按源 Restore，不要求「一条目还原整棵文件夹」。不另造 OS 回收站。 |

## 5. 范围

### 5.1 做

1. 资产主区改为 **一源一父卡 + 可展开的材质/贴图子行**；Scene 状态空白；按 §1.1。
2. 文件夹：选中 vs 进入、就地创建/重命名、删除（含非空）、树与网格/空白处的文件夹上下文菜单。
3. Filter / 搜索：类型表按现有种类；命中子资产时摊平；范围含当前目录及子目录。
4. Trash 视图：已登记源离开 Content 后可 Restore；还原重建原路径。
5. 文件夹图标在树与网格使用匹配绘制尺寸的图，不再把 20px glyph 拉伸成内容缩略图。
6. 工具条：Add 只承载资产类型占位；Import 升为同级命令按钮；New Folder 不进 Add；Refresh 降为图标。
7. 去掉内容区重复且无控件的 `Sort: Name · Group: None`。
8. 批准后同步控件目录与 `editor-app.md` 中「New Folder 走标准对话框」的过期句子。

### 5.2 不做

- 实现 New Material / New Prefab / 独立 Texture importer / Prefab 管线。
- GPU 缩略图、材质球预览。
- 把产物文件露进 Content，或让 Browser 去读 `.duct/artifacts` 当导航根。
- Unity 式 Extract Materials（把子资产变成独立源文件）。
- 改成 Unreal：导入后从浏览器拿掉 glb、在 Content 生成独立原生资产。
- 资产就地重命名（仍用现有 Rename 对话框）。
- Show in Explorer、多选、拖文件夹移动。
- 非空文件夹重命名（会更新其中全部源 locator；超出 CreateFolder）。本 PRD 的 Rename 只要求**空文件夹**。
- 文件夹整棵树作为单个 Trash 条目的「一键 Restore 整个目录」（Restore 仍按现有 per-source，可从 Trash 视图逐个还原）。
- 本 PRD 不验收 Trash 视图里还原 **无 AssetId 文件**（含 Scene）的菜单；那些文件仍须归档、确认清单里要出现。
- C-1/C-2 capability 粒度与 dispatcher 交接（仍走架构修正计划）。
- 中文 UI / 把默认文件夹名改成「新建文件夹」。
- Dock、Command Menu 家族、Hit 测试基础设施。

## 6. 行为

### 6.1 主区结构

按 §1.1。

- **闲置（无搜索、Filter = All）：** 只显示当前目录的父卡与直接子文件夹。子行不得进入平级卡片流。列表用三角展开；网格父卡上要有可发现的展开控制。
- **Filter 或搜索激活：** 见 §6.7。

### 6.2 文件夹对象

文件夹是 Content 路径定位符，不是 GUID。它必须能被**选中**，不能只会「点一下就进去」。

- **网格 / 列表：** 单击选中；双击进入该目录。右键：先选中再打开文件夹菜单。
- **树：** 单击选中并导航到该目录（与现在一致）；右键打开同一套文件夹菜单，不额外触发进入。
- **空白内容区：** 右键打开针对**当前目录**的菜单：**New Folder**；Import 若能力允许可同列。没有 Add。

文件夹菜单（能力允许时）：**New Folder**、**Rename**（仅空文件夹）、**Delete**。不可用项隐藏或禁用，不得假成功。不能删除 Content 根。

### 6.3 就地命名

New Folder 与文件夹 Rename 共用同一套就地编辑：

1. 文件夹或空白菜单 → New Folder（不经过 Add）。
2. writer 在当前目录创建空文件夹 `New Folder`（或下一个空闲序号）。
3. 扫描中禁止提交；失败用底部诊断，不弹大表单。
4. 快照接纳后：**选中该文件夹，名字进入编辑**（写入异步，pending rename 必须跨 revision 活着）。
5. Enter 提交新名；非法名、空名、`.` / `..`、冲突、越界：**留在编辑**，底部说明原因，磁盘仍是提交前的名字。
6. Esc：退出编辑。若这是刚创建后的第一次编辑，文件夹留在默认名。
7. 已存在文件夹的 Rename（菜单或 F2）同一套字段；Esc 恢复改名前的名字。

就地字段消费现有 DGUI 文本输入，由控件目录登记为 Asset Browser 文件夹命名 recipe。禁止再造一套模态当「就地」。

资产 Rename/Move/Delete 仍走现有 `assetPathForm`。文件夹 New Folder **不再**进入该表单。文件夹 Delete 走 §6.6 的确认，不走 New Folder 那张命名表单。

### 6.4 工具条

从左到右的命令簇：

1. **Add**：保持现行 raised + 橙色加号。菜单只有资产占位（Material / Prefab），**没有 New Folder**。Add 本身仍可点开菜单（占位要被看见）；菜单项全部 disabled 时也不要把 Add 藏掉或关掉。今天 `addEnabled` 靠 `createFolder` 撑着，Folder 离开后禁止改成「三项全 false → Add 消失」。
2. **Import**：与 Add 同级的命令按钮。行为不变：owner-window 文件选择器，glTF/GLB。
3. 分割线，然后是后退 / 前进 / 上一级 / 面包屑。
4. **Refresh**：图标工具，放在搜索一侧或导航簇末尾。扫描中禁用。

不要在 Add 旁边再放第三颗「New Folder」文字按钮。若以后要给目录一个工具条入口，放在**导航簇**（上一级/面包屑一侧）的文件夹+，不和 Add 组成创建工厂。本 PRD 不强制做这颗图标；右键是必须有的入口。

紧凑宽度：Add / Import / Refresh 可收成图标，语义不变。

### 6.5 文件夹图标

`EditorAssetFolder` 的 20px 图集角色只用于 **树行与列表行** 的小图标，绘制边长接近图集密度（约 16–20 logical px），禁止拉到 24px 以上还不换图。

网格卡片使用**内容尺寸**的文件夹图（与卡片预览区匹配的独立角色或更大栅格），不得把 20px glyph 拉到 48 logical px。

### 6.6 删除文件夹

删的是 **Content 路径下的整棵子树**，不是「只删空目录」。今天 writer 只有 `CreateFolder` 和 **按源** 的 `TrashProjectAsset`（必须有 `SourceAssetId` + `.ductmeta`）。文件夹删除是新命令，不能假装对目录调一次现有 Trash。

1. 不能删 Content 根。
2. 递归收集该路径下：已登记源（含材质/贴图子资产所属的源包）、无 AssetId 的 Content 文件、子文件夹。产物仍在 `.duct/artifacts/`，不作为 Content 导航项；源被 Trash 后走现有产物保留/归档合同，不另造一套。
3. 对每个**已登记**源做现有引用检查，但删除集合要当一个集合看：
   - **内部引用不挡**：被删子树里的 Scene / glTF / material 引用同一子树里的 Mesh，不算外部占用（对齐 Unreal：同时删的不算问题）。
   - **打开的 Scene**：若其源文件也在被删子树里，同样视为内部，确认文案要写明该 Scene 会离开 Content；若打开的 Scene **在子树外**且引用子树内资产，挡删除。
   - **外部引用挡删除**：子树外的已保存 Scene、打开 Scene、未知引用格式。未知引用不能当零引用。
4. 任一已登记源无法证明安全 → **整次失败**，目录和文件原样留下。禁止先删一部分再报错。
5. 确认对话框列出：文件夹名、将移除的源/无 AssetId 文件数量与名称（可滚动）、挡删除的外部引用。主按钮是 DestructiveCommit（Delete），不是 Apply。
6. 用户确认后，**同一** `ProjectAssetWriteSession`：
   - 已登记源走现有 `.duct/trash/<SourceAssetId>/`（可 Restore）。
   - 无 AssetId 的文件（例如 `Main.ductscene`）**不能**调用 `TrashProjectAsset`。必须在同一事务里从 Content 移入 `.duct/` 下的文件夹删除归档，journaled，不得操作系统删除。确认清单用类型名列出（Scene），不写 `Untracked`。本 PRD **不**验收「Restore 这些文件」菜单；归档必须留下可诊断路径。写不出这条归档就停止。
   - 空子目录最后从 Content 去掉。
7. Restore 不在原文件夹留幽灵卡。已登记源出现在 §6.8 的 Trash 视图，按源 Restore。不要求「一键还原整个文件夹树」。
8. 空文件夹：没有源和作者文件则只去目录，仍要确认（避免误触）。

禁止：对 Content 做操作系统 `rmdir` / `Remove-Item -Recurse`；只删空壳留下里面的 glb；未知引用当零引用；把无 AssetId 的文件假装成有 AssetId 再 Trash；删完后在原 Content 路径留幽灵卡当 Restore UI。

### 6.7 Filter 与搜索

Filter 菜单只列现有种类：All assets、Static Mesh、Scene、Material、Texture。选择 All assets 是清除过滤的唯一菜单动作（与现行控件目录一致）。

范围：**当前文件夹及其子孙文件夹**。类型过滤仍保留目录导航（子文件夹照样出现，便于往下走）。

命中规则：

1. Filter = All 且搜索为空：只显示该层父卡（及子文件夹）。
2. Filter = Static Mesh / Scene：列出范围内匹配的父卡 / Scene 文件。
3. Filter = Material / Texture，或搜索字符串命中子资产名 / 类型：把匹配的**子行摊进内容区**。用户不必先展开父卡。选中该子行时底部仍显示所属源路径。
4. 搜索同时匹配文件夹名（现行行为）和父卡标题。

禁止：闲置 All 时把子资产再画成平级卡；Filter Material 得到空目录只因为子资产被藏在未展开的父卡里。

### 6.8 Trash 视图

对齐 Unity/Godot/资源管理器：**活目录里当它没了；还原发生在目录外面的箱子里。** 箱子是 Duct 已有的 `.duct/trash/<SourceAssetId>/`，不是 OS 回收站。

1. 源树在 Content **旁边**放一个虚拟 **Trash** 节点（像 Unity Favorites，不是 Content 里的普通文件夹，也不把 `.duct` 露进 Content）。
2. 已登记源 Trash 成功后，原 Content 路径不再显示该卡。Trash 视图列出可 Restore 的源（名称、原路径）。
3. Restore 仍走现有 per-source writer：写回 `record.json` 里的原项目相对路径；父目录缺失则创建。目标冲突时失败并保留归档（现行合同）。
4. 单资产右键 Delete 确认后同样进 Trash 视图，不再在原文件夹留 Restore 行。
5. 扫描中禁用 Restore。

禁止：把 `.duct/trash` 画成 Content 导航项；用操作系统回收站充当产品 Trash。

## 7. 需求与验收

| ID | 需求 | 用户价值 | 怎么验收 |
|---|---|---|---|
| P-1 | 未展开时每个源文件只有一张父卡 | 不再平铺子资产 | `Scenes` 未展开时是 `DamagedHelmet` 与 `Main` 两张（外加文件夹），不是 8 张平级卡 |
| P-2 | 展开后只有材质/贴图子行，标题是对象名 | 对齐 Duct 子资产，不克隆多余 Mesh 行 | 展开 `DamagedHelmet` 可见 `DefaultMaterial` 与贴图；没有第二张 Static Mesh 子行；没有 `….glb / …` |
| P-3 | 成功导入不显示 Artifact recorded；Scene 不显示 Untracked | 状态不是工程腔 | `DamagedHelmet` 与 `Main` 的 Status 均为空白；全库无 `Artifact recorded`；`.ductscene` 行无 `Untracked` |
| P-4 | 选中父卡或子行后底部显示源相对路径 | 仍能核对磁盘文件 | 选中 `DamagedHelmet` 后底部含 `Content/…/DamagedHelmet.glb` |
| P-5 | Add 在工具条；菜单无 New Folder；Material/Prefab 可见不可用 | Add 是资产工厂占位 | 工具条有 Add 且能打开菜单；菜单里找不到 New Folder；后两项 disabled；点了不写入；Add 不因 Folder 离开而消失 |
| P-6 | 右键 New Folder 立即落地并就地改名 | 目录动词走右键 | 无 New Folder 模态；树/文件夹/空白右键能建；Add 里建不了；Enter 改名成功 |
| P-7 | 文件夹可被选中；网格双击进入 | 文件夹是对象 | 单击不导航；双击导航；树单击仍导航 |
| P-8 | 树、网格文件夹、空白处有文件夹菜单 | 补上右键 | 三处都能 New Folder；**空**文件夹能 Rename；文件夹能 Delete |
| P-9 | Import 为命令按钮；Refresh 为图标 | 工具条权重 | 目视：Import 有底板；Refresh 不是 Add 旁第三段文字 |
| P-10 | 文件夹图标清晰 | 去掉糊图 | 网格文件夹边缘不呈 20px 放大；树图标不撑满 28px 行到发糊 |
| P-11 | 去掉 `Group: None` 死信息 | 减少重复 chrome | 内容头不再出现该字符串 |
| P-12 | 不把产物路径暴露为 Content 导航项 | 分层不变 | Content 树不出现 `.duct`；拖放仍用 AssetId |
| P-13 | 删非空文件夹递归处理里面的文件 | 里面的文件有着落 | 含已登记源、无外部引用：源进 `.duct/trash/<SourceAssetId>/`，该目录从 Content 消失。子树外 Scene 仍引用其中 Mesh：整次失败且文件还在。子树内 Scene 引用其中 Mesh：不挡删除 |
| P-14 | 无 AssetId 的文件列入确认并归档 | Scene 文件有着落 | 删含 `Main.ductscene` 的目录时确认清单以 Scene 列出该文件，不写 Untracked；Content 里消失；不调用无 AssetId 的 Trash；`.duct/` 里能找到归档 |
| P-15 | 删空文件夹只去目录 | 空目录可清 | 空 `New Folder` 确认后消失；不能删 Content 根 |
| P-16 | Filter 只含现有类型；Material/Texture 摊开子资产 | 能按类型找到嵌套对象 | 菜单为 All / Static Mesh / Scene / Material / Texture；无 Prefab。在 `Scenes` 选 Material，不展开父卡也能看见 `DefaultMaterial` |
| P-17 | 搜索命中子名并覆盖子文件夹 | 查找不靠先展开 | 在 Content 根搜 `DefaultMaterial` 能出现该子行；搜 `Helmet` 能找到 `Scenes` 下的父卡 |
| P-18 | Trash 视图还原已登记源；原文件夹无幽灵卡 | 还原入口在箱子里 | 删 `DamagedHelmet` 后 `Scenes` 里没有它；源树 Trash 里有；Restore 后回到原路径。删掉其所在文件夹后再 Restore，父目录被建回 |

手动门：用测试项目打开 Asset Browser，走 P-1～P-18。自动门：投影测试锁住显示名/状态字符串（Scene 无 Untracked）；文件夹创建默认名与冲突序号；就地提交/非法名失败不丢目录；文件夹删除的外部引用阻挡、内部引用不挡、整次回滚、无 AssetId 文件进入 `.duct/` 归档；Filter 不含 Prefab；Material 过滤摊出子资产；Trash 视图 Restore 重建路径。GPU 门不因本文重跑，除非误改放置路径。

## 8. 实现时必须改的文档（同一批次）

批准并落地时，同一 diff 更新：

- `docs/reference/editor-ui/control-catalog.md`：Asset Browser 操作（一源一父卡、Scene 状态、Filter 类型表、搜索摊平子资产、就地命名、Add 不含 Folder、文件夹删除确认、Trash 视图、Import/Refresh 权重、文件夹图标尺度）。
- `docs/architecture/05-infrastructure/editor-app.md`：删除「New Folder 走跨帧 form」作为现行合同的句子，改为就地编辑 + 资产对话框仍由 composition 拥有。
- 本文 Status 改为 approved 仅当维护者书面批准。

禁止只改代码不改目录，也禁止实现前把控件目录改成尚未存在的行为。

## 9. 风险与停止

- **文件夹重命名 writer 今天只有 CreateFolder。** 本 PRD 只验收空文件夹改名。非空目录改名停止并问维护者，不要用「先复制再删」。
- 就地编辑若去做第二套文本控件家族，停止，改接到现有 DGUI TextInput + 目录登记。
- 任何把 `.ductmesh` 写进 Content、或按产物路径当 Browser 主键，停止。
- 把子资产继续画成文件夹平级卡片（只改标题），停止。
- 在父卡下再画一张重复的 Static Mesh 子行，停止。Duct 没有独立的 Model Prefab 对象。
- 在 `.ductscene` 上显示 `Untracked`，停止。
- Filter 菜单加入 Prefab，或 Filter Material 因未展开父卡而空，停止。
- 用原 Content 路径上的幽灵卡充当 Restore UI，或把 `.duct/trash` 画进 Content 树，停止。
- 删除文件夹时对 Content 做操作系统递归删除、或只删空壳留下源文件，停止。
- 文件夹删除在引用检查失败后半删，停止。
- 对无 AssetId 的文件调用 `TrashProjectAsset`、或写不出 `.duct/` 归档就从 Content 抹掉，停止。
- 启用 New Material / New Prefab 的真实写入，停止（占位不是授权实现）。
- 把 New Folder 留在 Add 菜单里当唯一能用的项，停止。
- Folder 离开 Add 之后把 Add 按钮关掉或藏掉，停止。
- C-1/C-2 与本文缠在一起改，停止。

## 10. 批准

维护者书面批准本文后，才允许改控件目录并实现。未批准前本文只是产品草案。

## 附录 A. 调研（不是合同）

合同以 §1.1 为准。下面只说明为什么那样写，以及不要抄错的地方。

| 产品 | 导入 glTF/FBX 后文件夹里看见什么 | 子对象 | 扩展名 | 来源 |
|---|---|---|---|---|
| Unreal Content Browser | 源 glb/fbx **不是**条目。出现的是独立 Static Mesh / Material / Texture 资产 | 与网格**平级** | 界面不写 `.uasset` | [Importing Static Meshes](https://docs.unrealengine.com/4.27/en-US/WorkingWithContent/Types/StaticMeshes/HowTo/Importing/)；Interchange 把源译成 UAsset |
| Unity Project | **一份**模型文件（主资产是 Model Prefab，不是单独再标一张 Static Mesh 父卡） | 展开后才有 Mesh / Material / Texture。[glTFast](https://docs.unity3d.com/Packages/com.unity.cloud.gltfast@6.15/manual/ImportEditor.html)：Expand it in the Project View to see the imported components | 默认藏扩展名；插件才是为了显示它 | [Asset Database sub-assets](https://docs.unity3d.com/6000.6/Documentation/Manual/AssetDatabaseCustomizingWorkflow.html)；[Project window](https://docs.unity3d.com/6000.7/Documentation/Manual/ProjectView.html) |
| Godot FileSystem | **一个** `name.glb` | 默认不出现在目录里；Extract 后才变成独立文件 | **显示** `.glb` | [Importing 3D scenes](https://docs.godotengine.org/en/stable/tutorials/assets_pipeline/importing_3d_scenes/import_configuration.html) |

Duct 落盘是源在 Content、产物在 `.duct/`，所以结构学 Unity「一源一父卡」，对象却是 Duct 自己的 **根 Mesh + 材质/贴图子资产**。不要把 Unity 的 Model Prefab 和 Mesh 两行都画出来。

Unity 图标预览态用 Alt+方向键展开，列表/树用三角，见 [Project window shortcuts](https://docs.unity3d.com/6000.7/Documentation/Manual/ProjectView.html)。Unreal 资源区进文件夹是双击（[论坛确认](https://forums.unrealengine.com/t/why-is-left-mouse-click-not-working-in-content-browser/461657)）。Windows 默认新文件夹名是 `New folder`（[How-To Geek](https://www.howtogeek.com/715225/change-default-new-folder-name-in-windows-10/)）；本文沿用编辑器英文 `New Folder`。

### 删除文件夹

| 产品 | 里面的文件怎么办 | 引用 | 来源 |
|---|---|---|---|
| Windows Explorer | 整棵子树进回收站，不是只删空文件夹 | 不检查项目引用 | 系统回收站；确认框可选 |
| Unity | 递归 `MoveAssetsToTrash`；确认框列出路径，写明不可 Undo；不能删 `Assets` 根 | 不做 Unreal 那种替换引用助手 | [ProjectWindowUtil.DeleteAssets](https://github.com/Unity-Technologies/UnityCsReference/blob/61f92bd79ae862c4465d35270f9d1d57befd1761/Editor/Mono/ProjectWindow/ProjectWindowUtil.cs) |
| Godot | 递归找出文件夹内文件，确认框列出将删文件和依赖它们的场景，再 `move_to_trash` | 有依赖对话框 | [Filesystem 教程](https://docs.godotengine.org/en/latest/tutorials/scripting/filesystem.html)；[proposal #620](https://github.com/godotengine/godot-proposals/issues/620) |
| Unreal | 递归删目录内 package；Deletion Assistant：列出引用、Replace、Force Delete、Cancel。**同时被删的内部引用不算挡** | 硬引用挡普通删除 | [UE4.1 Asset Deletion Assistant](https://www.unrealengine.com/blog/41-update-preview)；[DeleteDirectory](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Editor/UnrealEd/UEditorAssetSubsystem/DeleteDirectory) 是 Force Delete |

Duct 已有 per-source Trash 和引用检查，没有 OS 回收站。文件夹删除必须复用这套，不能 `rmdir`。活目录清空、从 Trash 视图还原，对齐回收站心智；存储仍是 `.duct/trash/<SourceAssetId>/`。

### Scene 状态

| 产品 | 场景在浏览器里 | 会不会写成没导入 | 来源 |
|---|---|---|---|
| Unity | 一等类型，`t:Scene` / Search by Type 含 Scene | 否。`Assets` 下都有 `.meta` | [Project window](https://docs.unity3d.com/6000.7/Documentation/Manual/ProjectView.html)；[Search assets](https://docs.unity3d.com/Manual/search-assets.html) |
| Unreal | Level 是 World / `.umap`，Asset Registry 原生资产 | 否 | Content Browser 只列已登记资产 |
| Godot | `.tscn` 是原生场景，Import dock **没有**导入选项 | 否 | [Import process](https://docs.godotengine.org/en/stable/tutorials/assets_pipeline/import_process.html) |

`Untracked` 是身份库用语。产品面只给**可 Import 却尚未登记**的外来源，不给 Scene。

### Filter / 搜索与子资产

| 产品 | 闲置文件夹 | 类型过滤 / 搜索 | 来源 |
|---|---|---|---|
| Unity | 默认只显示父资产，展开才见子资产 | `t:Material` **包含** FBX 内嵌材质，所以才有 `is:subasset` / `-is:subasset`。搜索可限定当前文件夹（含子目录） | [Search assets](https://docs.unity3d.com/Manual/search-assets.html)；[Asset Database sub-assets](https://docs.unity3d.com/6000.6/Documentation/Manual/AssetDatabaseCustomizingWorkflow.html) |
| Unreal | 材质本来就是平级 uasset | 搜索 = 当前目录及其子目录 | [Content Browser search](https://unrealdirective.com/resources/editor-reference/search-syntax/) |
| Godot | FileSystem 默认不列 glb 内部材质 | 现行是文件名过滤、递归 `res://`；按类型过滤仍是提案 | [proposal #855](https://github.com/godotengine/godot-proposals/issues/855)；[proposal #11716](https://github.com/godotengine/godot-proposals/issues/11716) |

Unity Search by Type 列出 **真实存在的类型**（含 Scene、Prefab）。Duct 现有种类是 Mesh / Scene / Material / Texture，Filter 按这张表，不预支 Prefab。

### Restore 入口

| 产品 | 删完后活目录里 | 从哪还原 |
|---|---|---|
| Unity | 空了，没有幽灵卡 | OS 回收站 / 源控。编辑器没有 Content/Trash 文件夹 | [讨论：check the recycle bin](https://discussions.unity.com/t/accidentally-deleted-folder/815593) |
| Godot | FileSystem 里没了 | 菜单为 Move to Trash，走 `OS.move_to_trash`。编辑器内 Undo 删除仍是提案 | [PR #41263](https://github.com/godotengine/godot/pull/41263)；[proposal #1830](https://github.com/godotengine/godot-proposals/issues/1830) |
| Unreal | Content Browser 里没了 | 会话 Undo、OS 回收站、Autosaves、源控。Redirector 是搬家用的 | [Asset Redirectors](https://dev.epicgames.com/documentation/en-us/unreal-engine/asset-redirectors-in-unreal-engine) |
| Explorer | 原处消失 | 回收站里仍是那棵文件夹 | 系统回收站 |

三家都不是「原位幽灵卡 + 右键 Restore」。Duct 已有身份归档，Trash 视图承担回收站那个**箱子**的位置，不改成 OS Recycle Bin。

### Add 和 New Folder 是不是一家

| 产品 | 工具条 | New Folder 在哪 |
|---|---|---|
| Unreal | **Add** 与 **Import** 并排（再加 Save All）。Add 里有 New Folder，也有 Material 等 | Add 菜单 + 空白/文件夹右键都有。[Artist Quick Start](https://docs.unrealengine.com/4.27/en-US/WorkingWithContent/QuickStart/) |
| Unity | **Create** 下拉：Folder 和 C# / Material 等在同一菜单 | Create + 右键 Create。[Project window toolbar](https://docs.unity3d.com/6000.1/Documentation/Manual/ProjectView.html) |
| Godot | FileSystem **没有** New Folder 按钮；有人专门提案要加 | **只靠右键** Create New → Folder。[proposal #9060](https://github.com/godotengine/godot-proposals/discussions/9060) |
| Explorer / VS Code | 没有「Add 资产」。New Folder 是独立命令 | 工具条/功能区 + 右键 New → Folder |

Unity/Unreal 可以把 Folder 放进 Create/Add，因为那些菜单里**每一项都能用**。Duct 的 Add 现在只有文件夹是活的，再塞进去会让 Add 看起来像「建文件夹」。本 PRD 按 Explorer/Godot 把 **目录动词（Folder）和资产工厂（Add）分开**：Add 留在左簇占位；New Folder 走右键。
