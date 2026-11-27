# Editor 主菜单与右键菜单

> Status: 设计稿（2026-09-29）。界面文案为英文，本文说明为中文。
> 参考：Unreal（File/Edit/Window/Tools/Build/Select/Actor/Help）、Unity（File/Edit/Assets/GameObject/Component/Window/Help）、
> Godot（Scene/Project/Debug/Editor/Help）、Blender（File/Edit/Add/Object/View）。
> 与 [scene-tool-panels.md](scene-tool-panels.md) 共用命令：菜单、工具箱、快捷键、右键菜单引用同一个命令 id。
> Import Asset… 由 ProductSurface 持有，菜单 slot 与快捷键共用 Asset Browser intent。
> 可交互原型：[scene-tool-panels.html](scene-tool-panels.html) 的顶栏菜单与视口右键菜单（样式取自 v3 `shell.css` 的 `.menus` / `.menu`）。

## 1. 规则

- **完整预留**：按成熟引擎的位置列出全部项目；没接的也放，用于标出以后要补的能力。
- **三种状态**：
  - `✓` 已接通命令或 surface-owned intent，直接可用。
  - `◐` 后端已有（command 类或 controller 方法），未注册成命令。
  - `○` 预留，后端不存在。
- **预留项的外观**：禁用（文字 `TextDisabled`），悬停 tooltip 写 `Not available yet`；不隐藏、不弹错误。
  ✓ 项的禁用表示当前条件不满足，tooltip 给出原因（例 `Select an object`）；◐/○ 项均按预留项处理。
- **快捷键**：写在菜单项右侧，与工具箱徽标同源；表中包含目标默认键位，实际展示以 BindingRegistry 已注册绑定为准。
- **子菜单**用 `▸`；分组之间用分隔线，下表以 `—` 表示。

## 2. 顶栏

`File · Edit · Create · Object · View · Scene · Build · Debug · Tools · Window · Help`

在现有 9 个标签基础上新增 `Object`（选中对象的操作，对应 Unreal Actor / Blender Object）和 `View`（视口与相机，对应 Blender View / Godot Editor 的视图部分）。

## 3. 各菜单

### File

| 项 | 键 | 状 | 备注 |
|---|---|---|---|
| New Scene | Ctrl+N | ○ | |
| Open Scene… | Ctrl+O | ✓ | `duct.command.file.open_scene` |
| Open Recent ▸ | | ○ | 最近场景列表；项目级 recent 已有，场景级没有 |
| — | | | |
| Save | Ctrl+S | ✓ | `duct.command.file.save` |
| Save As… | Ctrl+Shift+S | ✓ | `duct.command.file.save_as` |
| Save All | Ctrl+Alt+S | ○ | |
| — | | | |
| Import Asset… | Ctrl+Shift+I | ✓ | `ImportAsset` 菜单 slot；`duct.action.file.import_asset` 经 ProductSurface / AssetBrowserSession 进入当前 Content 目录的导入 intent，与工具栏共用 Apply 路径 |
| Export Selection… | | ○ | |
| — | | | |
| Project Settings… | | ✓ | 打开统一 Settings 的 Project / Rendering |
| Close Project | | ○ | 回 Project Manager |
| Exit | Alt+F4 | ○ | |

### Edit

| 项 | 键 | 状 | 备注 |
|---|---|---|---|
| Undo | Ctrl+Z | ✓ | 菜单项显示 `Undo <command name>` |
| Redo | Ctrl+Y | ✓ | |
| Undo History… | | ○ | |
| — | | | |
| Cut | Ctrl+X | ✓ | `duct.command.edit.cut`；先捕获会话剪贴板，删除成功后才替换，剪贴板可重复粘贴。一次撤销，撤销 Cut 恢复原 ID、原名称与 Tag。 |
| Copy | Ctrl+C | ✓ | `duct.command.edit.copy`；复制选中根的子树与复制时世界矩阵，不修改场景或撤销栈；进程内剪贴板跨文档保留，可重复粘贴。 |
| Paste | Ctrl+V | ✓ | `duct.command.edit.paste`；Edit、Hierarchy 与 Ctrl+V 将全部根放到顶层，保持复制时世界位置，分解失败不提交。视口右键 Paste 使用菜单打开时的落点，无落点则原位粘贴。一次撤销，选中全部新根，primary 为最后一个根。根名称空闲则保留，冲突才编号；Tag 仅在目标场景及本批尚未占用时保留。Copy / Cut 剪贴板均可重复使用。 |
| Duplicate | Ctrl+D | ✓ | `duct.command.edit.duplicate`；选中根子树追加到原父级末尾，local 不变；一次撤销，不改变剪贴板。按旧→新 ID 映射选择原选中项的副本（含选中子级），primary 同样映射。根名称空闲则保留，冲突才编号（源名称仍在场景中，必然冲突）；已有 Tag 占用时副本不带 Tag。 |
| Delete | Del | ✓ | `duct.command.edit.delete`；多选后删全部 |
| Rename | F2 | ✓ | surface slot `edit.rename_entity`；恰好一个有效选中实体，在 Hierarchy 就地改名。首尾去空白，空名或名称不变不产生撤销步。 |
| — | | | |
| Select All | Ctrl+A | ✓ | `duct.command.edit.select_all` |
| Deselect All | Alt+A | ✓ | `duct.command.edit.deselect_all`；Esc 已绑 `interaction.cancel` |
| Invert Selection | Ctrl+I | ✓ | `duct.command.edit.invert_selection` |
| Select All of Type ▸ | | ○ | Mesh / Light / Camera / Empty |
| Select Related ▸ | | ○ | Same Mesh / Same Material / Children / Parent |
| — | | | |
| Find… | Ctrl+F | ○ | 聚焦 Hierarchy 搜索 |
| Command Palette… | Ctrl+Shift+P | ○ | |
| — | | | |
| Preferences… | Ctrl+, | ✓ | 打开统一 Settings 的 Editor / General |
| Keyboard Shortcuts… | | ○ | |

副本命名只改根，子级名称不变，无名根保持无名。根原名在场景现有名称及本批已分配名称中
空闲则保留并记入本批；冲突时去掉末尾的点加恰好三位数字，再取最小空闲编号，
从 `.001` 开始，超过 999 使用 `.1000` 等。
名称及逐实体 Tag 保留决定在命令创建时固定，Redo 不重算；Redo 的 Tag 若被占用，预检报错且场景不变。
Tag 查询使用 SceneWorld 现有索引，本批占用只用工厂局部集合；Cut 的原 ID 撤销恢复不编号。
Ctrl+C/V/X/D 的场景快捷键与 Delete 共用焦点合同：Hierarchy / Viewport 生效，
Asset Browser 焦点下不触发，文本编辑时沿用原生文本输入拦截。

### Create

| 项 | 键 | 状 | 备注 |
|---|---|---|---|
| Empty Entity | Ctrl+Shift+N | ✓ | `duct.command.create.empty`；视口焦点启用 Workspace、不启用 Panel；Asset Browser 焦点仍由 Panel 的 folder.create 接收同键 |
| Empty Child | Alt+Shift+N | ✓ | `duct.command.create.empty_child`；CreateEntityCommand 的 parent 为 primary |
| — | | | |
| Mesh ▸ Box | | ✓ | `duct.command.create.mesh.box`；原点放置并选中新对象 |
| Mesh ▸ Sphere / Cylinder / Plane / Capsule | | ○ | |
| Light ▸ Directional | | ✓ | `duct.command.create.light.directional`；创建并选中，Inspector 中开启 Casts Shadow；支持撤销/重做 |
| Light ▸ Point | | ✓ | `duct.command.create.light.point`; 创建白色 2 cd、Range 5 m 的根实体并选中；有可用视图时取景。 |
| Light ▸ Spot | | ✓ | `duct.command.create.light.spot`; 同上，默认朝世界 −Y，内外半角 20° / 30°。 |
| Light ▸ Rectangle | | 已接通 | `duct.command.create.light.rectangle`；顶栏和 Hierarchy 空白创建朝 −Y 的原点根实体，选中后按现有 Frame Scene 条件取景。 |
| Camera | | ○ | |
| — | | | |
| Environment ▸ Environment | | ✓ | `duct.command.create.environment.environment`；创建并选中 Physical Sky 环境，可撤销／重做。已有活动环境时，新建项不激活。 |
| Environment ▸ Reflection Probe / Irradiance Volume | | ✓ | |
| Audio Source | | ○ | |
| Prefab Instance… | | ○ | |

### Object

| 项 | 键 | 状 | 备注 |
|---|---|---|---|
| Transform ▸ Reset Position / Rotation / Scale | Alt+W / Alt+E / Alt+R | ✓ | `duct.command.object.reset_position` / `reset_rotation` / `reset_scale`；local 分量重置，整批一个撤销步 |
| Transform ▸ To Floor | End | ○ | |
| Transform ▸ Flip X / Y / Z | | ○ | |
| Align ▸ Align Min / Center / Max ▸ X/Y/Z · Distribute ▸ X/Y/Z | | ○ | 依赖多选 |
| — | | | |
| Parent ▸ Set Parent | P | ✓ | `duct.command.object.set_parent`；primary 作父，保持世界变换 |
| Parent ▸ Clear Parent | Alt+P | ✓ | `duct.command.object.clear_parent`；保持世界变换 |
| Group | Ctrl+G | ○ | 新空实体作父级 |
| — | | | |
| Pivot ▸ Edit Pivot / To Center / To Bottom | D | ○ | 待轴心存储决定 |
| — | | | |
| Hide | H | ✓ | `duct.command.object.hide`；直接隐藏选中项并移出选择，不连带子级；会话状态，不写场景或撤销栈 |
| Unhide All | Alt+H | ✓ | `duct.command.object.unhide_all`；清空本场景会话的隐藏集合；没有隐藏项时不可用 |
| Isolate | / | ✓ | `duct.command.object.isolate`；保留选中根及其子树，隐藏其余实体 |
| Lock | | ✓ | `duct.command.object.lock`；全部选中项已锁则解锁，否则全部加锁；仅阻止视口拾取，层级仍可选择 |
| — | | | |
| Add Component ▸ | | ○ | Inspector 同入口 |
| Convert to Prefab | | ○ | |

### View

| 项 | 键 | 状 | 备注 |
|---|---|---|---|
| Frame Selected | F | ✓ | `duct.command.view.frame_selected`；定位选中根及其子树，保持相机朝向；无有效选择不可用 |
| Frame All | Home | ✓ | `duct.command.view.frame_all`；定位全部场景实体，保持相机朝向；空场景不可用；两项在导航捕获中均不执行 |
| — | | | |
| Tool ▸ Select | Q | ✓ | `duct.command.tool.select` |
| Tool ▸ Move | W | ✓ | `duct.command.tool.translate` |
| Tool ▸ Rotate | E | ✓ | `duct.command.tool.rotate` |
| Tool ▸ Scale | R | ✓ | `duct.command.tool.scale` |
| Tool ▸ Transform | T | ○ | |
| Tool ▸ Create | Shift+C | ✓ | `duct.command.tool.create` |
| — | | | |
| Space ▸ World / Local | | ○ | 与上下文栏同一状态 |
| Pivot Point ▸ Median / Active / Individual | | ○ | 同上 |
| Snap | | ○ | 同上；拖动时按住 Ctrl 反转 |
| — | | | |
| Camera ▸ Perspective / Top / Front / Right | Num 5/7/1/3 | ○ | |
| Camera ▸ Align View to Selection | | ○ | |
| Shading ▸ Lit / Unlit / Wireframe | | ○ | |
| Show ▸ Icons | | ✓ | `duct.command.view.show.icons`；当前 Scene 视图会话开关，默认开启，不写场景/工作区；Profiler 禁用原因为 `Not available in Profiler` |
| Show ▸ Reflection Probes | | ✓ | `duct.command.view.show.reflection_probes`；独立于 Icons，当前视图会话开关，默认开启；Profiler 可执行且作用于 slot 0，切回 Scene 保留状态；不写场景/工作区、不产生撤销或 dirty；控制所有镜面/金属占位探针球及其名称、轮廓和 tooltip，选中盒线不受影响；关闭后不可视口拾取；Play/Wireframe/AO Only/捕获不显示且不回退图标 |
| Show ▸ Grid | | ● | 当前视口网格，默认开；Profiler 为 slot 0 |
| Show ▸ Bounds | | ● | 当前视口选中 mesh 的世界 AABB，默认关；Profiler 禁用 |
| — | | | |
| Fullscreen Viewport | Shift+Space | ○ | |

### Scene

| 项 | 键 | 状 | 备注 |
|---|---|---|---|
| Scene Settings… | | ○ | |
| Environment… | | ✓ | `duct.command.scene.environment`；选中现有环境（优先活动项），没有则创建。通过 Inspector 编辑天空、雾、曝光、AO 与 Bloom。 |
| Lighting ▸ Bake / Clear Baked | | ○ | |
| — | | | |
| Add Scene… | | ○ | 多场景 |
| Reload Scene | | ○ | |

### Build

| 项 | 键 | 状 | 备注 |
|---|---|---|---|
| Build Game | Ctrl+B | ○ | |
| Build and Run | Ctrl+Shift+B | ○ | |
| Build Settings… | | ○ | 目标平台、`BuildKind` |
| — | | | |
| Cook Content | | ○ | |
| Compile Shaders | | ○ | `shaders/` 有离线管线，缺编辑器入口 |
| Clean Build Cache | | ○ | |

### Debug

| 项 | 键 | 状 | 备注 |
|---|---|---|---|
| Play | Ctrl+P | ○ | |
| Pause | Ctrl+Alt+P | ○ | Ctrl+Shift+P 留给 Command Palette |
| Step Frame | | ○ | |
| — | | | |
| Stats Overlay | | ○ | |
| Profiler | | ○ | |
| GPU Capture | | ○ | |
| — | | | |
| Reload Shaders | Ctrl+R | ○ | |
| Validation Layers | | ○ | |

### Tools

| 项 | 键 | 状 | 备注 |
|---|---|---|---|
| Reimport All Assets | | ○ | |
| Modeling Studio | | ○ | 对应 `labs/modeling_lab`，进 engine 前保持预留 |
| Terrain | | ○ | |
| — | | | |
| Icon Generator | | ○ | `tools/generate_windows_icon.ps1` 的编辑器入口 |
| Environment Map Generator | | ○ | 离线已有 `duct_asset_importer --import-environment`；编辑器入口仍预留 |

### Window

| 项 | 键 | 状 | 备注 |
|---|---|---|---|
| Panels ▸ (Pane 注册表) | | ✓ | 橙色实心点表示可见 |
| Utilities ▸ (Pane 注册表) | | ✓ | |
| — | | | |
| Reset Workspace Layout | | ✓ | ProductSurface 的工作区动作；保留 workspace reset 确认流程 |
| Save Layout… / Load Layout ▸ | | ○ | |

### Help

| 项 | 键 | 状 | 备注 |
|---|---|---|---|
| Documentation | F1 | ○ | |
| Keyboard Shortcuts | ? | ○ | 只读速查表 |
| — | | | |
| Open Log Folder | | ○ | |
| Report Issue… | | ○ | |
| About Duct | | ○ | |

## 4. 右键菜单

只有视口 · 有选中和 Hierarchy · 行带标题；单选取 Hierarchy 投影行 label（含后备名称），
多选写 `N objects`。标题仅在菜单已打开或请求打开时计算，两个空白菜单不带标题。
每一项引用命令 id，状态规则同主菜单。

| 位置 | 项 |
|---|---|
| 视口 · 无选中 | Create ▸ · — · Paste · Select All · Unhide All · — · Frame All |
| 视口 · 有选中 | Create ▸ · — · Cut · Copy · Paste · Duplicate · Rename · — · Transform ▸ · Align ▸ · Parent ▸ · Pivot ▸ · — · Hide · Isolate · Frame Selected · — · Delete |
| Hierarchy · 行 | Create ▸（只含 Empty Child，显示 Empty，作子级）· — · Cut · Copy · Paste · Duplicate · Rename · — · Parent ▸ · — · Hide · Lock · Frame Selected · — · Delete |
| Hierarchy · 空白 | Create ▸ · Paste · Select All |
| Asset Browser | 保持现有菜单；另加预留 Reimport · Show in Explorer |

| 入口 | 落点 | 父级 |
|---|---|---|
| Ctrl+V / Edit 菜单 / Hierarchy 菜单 Paste | 复制或剪切时的世界位置；视口焦点、悬停和鼠标位置不改变落点 | 顶层 |
| 视口右键菜单 Paste | 打开菜单时的原始拾取点（包括标记中心），未命中则用本槽构造平面交点；无点则原位 | 顶层 |
| 视口右键 Create ▸ Light ▸ Point / Spot | 网格面沿迎向射线的面法线分别偏移 0.75 m / 0.10 m；构造平面交点不偏移；无资格时禁用 | 顶层 |
| 视口右键 Create ▸ Light ▸ Rectangle | 同一放置 slot 服务空白和选中菜单；网格面 0.10 m 沿 N 偏移并朝 N，构造面交点无偏移并朝 −Y；不改变相机 | 顶层 |
| Cut → Ctrl+V | 剪切时的世界位置；名称与 Tag 空闲则保留，新 ID；撤销 Cut 恢复原 ID 与原父级 | 顶层 |

视口两种右键菜单只有一项 Paste，以 surface slot 发出带可选落点的产品 intent，
不经 CommandRegistry 参数通道。打开菜单时冻结原始拾取点；没有命中则取射线与本槽构造平面的交点；
仍无交点时按复制时世界位置粘贴。局部灯的法线偏移和放置资格不影响 Paste。
菜单存续期间不重新拾取，也不因缺少落点禁用；空剪贴板提示 `Clipboard is empty`。
全部根放到顶层，有落点时以复制时世界原点平均值（与 Pivot Median 相同）为整体轴心
平移到落点，保持旋转、缩放和根间相对位置。共用 Paste 工厂与命名 / Tag 规则，
一次撤销，选中全部新根。Ctrl+V、Edit、Hierarchy 的 Paste 均为原位顶层粘贴。

顶栏、Hierarchy 空白和两个视口菜单共用同一完整 Create 描述，Light 顺序为
Directional、Point、Spot、Rectangle；保留 Hierarchy 行的子对象菜单。
视口的 Point / Spot / Rectangle 通过各自的放置 slot 消费打开菜单时的快照：Spot 与 Rectangle
网格命中朝向迎向射线的法线，构造平面命中朝世界 −Y，Point 使用单位旋转。创建后选中新灯，不移动相机。
命中标记、无有限落点或快照失效时，这三行因放置原因禁用，提示 `No placement point`。
目标删除、切换文档或布局移除快照所用的槽后，本菜单的放置资格不会因 Undo 或槽号复用而恢复。
改变活动槽或随后把鼠标移开不重新拾取。无可编辑场景时复用 `Scene action is unavailable`；
其他 Create 项保留原命令与放置行为。创建默认、撤销与视口范围辅助线见
[Scene 局部灯编辑](scene-tool-panels.md#scene-局部灯编辑)。

视口右键未选中的对象先 Replace，右键已选中的对象或空白保留选择，再按当前选择决定
Selected / Empty 菜单。Hierarchy 右键未选中行 Replace；已选中行成为 primary，选择集不变；
空白不改选择。行 Create 的 Empty Child 以被点行（primary）作父级，其他创建项不加入。

Rename 在 Edit、视口 Selected 和 Hierarchy Row 菜单共用同一 surface slot；多选时禁用，原因是
`Select one object`。F2 在 Hierarchy 有焦点时编辑主选中行，Asset Browser 的 F2 仍编辑资产或文件夹。
开始编辑会展开目标祖先与场景根，并滚动到输入行；双击仍切换折叠。

## 5. 命令菜单接线

`editor_command_menus.cpp` 是顶栏和右键菜单结构的唯一来源。菜单构建使用产品
`DomainSession` 的 CommandRegistry 与 BindingRegistry：handler 返回执行状态和禁用原因，
BindingRegistry 的 InputChord 经 FormatChord 格式化为快捷键文字。CommandMenuItem 借用
描述表、静态原因文案和构建结果所拥有的快捷键字符串；构建结果必须活过当次绘制。

预留项不注册命令，显示禁用状态和未开放原因；只有实际可用的命令返回 activatedId，
注册命令由 ProductSurface 在帧提交时调用 ExecuteByName，surface slot 则提交相应 typed intent。顶栏、视口和 Hierarchy 右键共用
DrawProductCommandMenu 的构建、绘制与 typed intent 分发路径；右键标题借用当帧调用方持有的字符串。Window 的 Panels/Utilities 保留动态 Pane
生成与显示/隐藏意图。Window 的 Panels、Utilities、Reset Workspace Layout 通过描述表的
surface 插槽接入 ProductSurface。重置行提交 ResetWorkspaceIntent，打开现有确认窗口，确认后才重置；
不注册 DomainSession 命令。没有 Workspace owner 时，三个插槽均禁用并显示无工作区原因。

File 的导入行提交 ImportAssetIntent，由 ProductSurface 进入 AssetBrowserSession::QueuePaneAction。

### Scene → Lighting

| 项 | 行为 | 命令 |
|---|---|---|
| Bake | 只烘过期阶段；全最新时状态栏显示 Up to date. | duct.command.scene.lighting.bake |
| Bake Lightmaps Only | 仅重烘表面 Lightmap；已登记场景发布资产，临时场景仅保留内存结果 | duct.command.scene.lighting.bake_lightmaps |
| Rebuild All | 从头重烘场景存在的全部阶段 | duct.command.scene.lighting.rebuild_all |
| — | 分隔线 | |
| Preview | 预览 GI／反射，仅视口、不发布 | duct.command.scene.lighting.preview |
| Auto Preview | 可切换，默认关闭；探针输入变化时请求预览 | duct.command.scene.lighting.auto |
| — | 分隔线 | |
| Cancel Bake | 有在途工作时可用 | duct.command.scene.lighting.cancel |
| Clear Baked | 清空场景引用和内存结果，不删除资产 | duct.command.scene.lighting.clear |

工作在途时仅 Cancel Bake 与 Auto Preview 可用。可用性及关联/撤销规则见
[Scene 反射探针编辑](scene-tool-panels.md#scene-反射探针编辑)。

### Show 开关的作用范围

顺序为 Grid、Icons、Reflection Probes、Bounds。四项均为真正命令，菜单状态反映当前视口；
只保存在内存中，不写项目/布局设置，不产生 Undo 或场景未保存状态。
Grid 控制 AnalyticGridPass，Play 输出仍无网格；Profiler 可切换 slot 0。
Bounds 对每个选中的可见 MeshRenderer 各画一个世界 AABB（不合并子级），使用 TextPrimary、与探针框相同的线宽，
Canvas 最上层、不做深度遮挡；Play 不画。Profiler 的 Bounds/Icons 均禁用，原因 `Not available in Profiler`。
Reflection Probes 在 Profiler 可切换 slot 0，切回 Scene 保留该状态。
不设独立的变换辅助开关：变换手柄由当前工具控制，探针框只在选中时出现，没有独立的控制对象。
