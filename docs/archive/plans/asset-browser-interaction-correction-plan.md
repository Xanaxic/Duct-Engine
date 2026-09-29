# Asset Browser 交互修正

> 归档：2026-09-29。对应代码已经在仓库里。现行行为以源码和架构文档为准，本文不再是施工入口。

> Status: **executing**（维护者 2026-09-06 人工门后批准：按对象裁菜单 / Trash 图标 / 网格子行 / popup 边）
> Date: 2026-09-06
> Surface: Editor Workspace · Asset Browser
> 本任务未授权提交 Git commit。

配套：[工作区 PRD](asset-browser-workspace-prd.md)；[工作区实施计划](asset-browser-workspace-plan.md)（A/B/C 已落地，本文修人工门交互）；[控件目录](../../reference/editor-ui/control-catalog.md)。

不重开 writer、Scene 身份登记、C-1/C-2。网格 Scene 预览漏画已修，不在本文。

维护者已定：**Content 根右键只留 New Folder**，省略 Rename / Delete；同步改 PRD §6.2 与控件目录，不再「禁用并写进菜单字」。

## 1. 问题

同一条捷径：能力表有什么，就往现成控件上倒。

- 源树 Trash 一律画 `EditorAssetFolder`。垃圾桶 SVG 已在 `icons/20/icon-trash-20-regular.svg`，只绑了 `ProjectManagerRemove`。
- 文件夹菜单把诊断塞进 label。字体缺 em dash 会显示成 `?`。扫描中 Delete 同一写法。
- 活资产右键永远五条，含灰掉的 Restore。Trash 视图仍是这五条。
- 网格子资产画成描边面板，读成 combo，不是源卡子行。
- `SurfacePopupBorder` = `#505050`，与 `BorderStrong` 相同，近黑底上看成白线框。`Border` 已是 `#383838`。

## 2. 对象模型

| 对象 | 菜单 / 呈现 |
|---|---|
| Content 根 | New Folder only |
| Content 文件夹 | New Folder / Rename / Delete |
| 空白内容区 | New Folder / Import… |
| 活源 | Reimport / Rename / Move / Delete |
| Trash 条目 | Restore only |
| 扫描中 | 同一组项，disabled，label 仍是命令名 |
| Trash 节点 | `EditorAssetTrash` 图标；无文件夹菜单 |

不可用原因：**省略**（该对象没有这个命令）或 **灰命令名 + 底部反馈**（命令存在但此刻不能做）。禁止把句子写进菜单 label。不做命令菜单 tooltip。

## 3. 切片

### I-1 按对象裁菜单

Owner：`engine/ui/editor_surfaces/editor_asset_browser_surface.cpp` 的 `DrawFolderContextMenu` / `DrawAssetContextMenu` / `DrawContentContextMenu`。

按对象 push 项，不用固定 `std::array` 再塞长诊断串。

### I-2 Trash 图标

新角色 `EditorAssetTrash`，同一 SVG `icons/20/icon-trash-20-regular.svg`。不要在 Browser 里复用 `ProjectManagerRemove` 这个名字。树行：`folder.contentFolder ? EditorAssetFolder : EditorAssetTrash`。不改 projector 身份。

### I-3 网格子行

仍是 P-2。去掉独立 `Stroke(border)` popup 壳；面板贴父卡、同宽、与父卡同填充；子行缩进并显示类型。
展开三角画在预览左上角的底板上，类型行不是热区。列表缩进行保持。

### I-4 Popup 边

`SurfacePopupBorder` 改为与 `Border` 相同的 `#383838`。不改 `BorderStrong`，不改选中卡 Accent 描边。

## 4. 不做

命令菜单 tooltip；C-1/C-2；writer / Scene sidecar；OS 回收站；选中卡橙边重做；Restore 确认框按钮描边；中文 UI；GPU 缩略图。

## 5. 停止条件

为「给原因」去加 tooltip / 第二套菜单控件；把 `ProjectManagerRemove` 当 Browser Trash 角色名；为柔边改 `BorderStrong` 或发明 Asset Browser 私有 popup 色；把子资产再摊成闲置平级卡。

## 6. 验证

- `python tools/ui_icon_atlas/build_editor_icon_atlas.py --check`
- `ctest --preset debug-msvc-ninja-no-benchmark -R duct_test_editor_surfaces --output-on-failure`
- 人工：Content 根菜单只有 New Folder；普通文件夹三项且无长句；活卡无 Restore；Trash 节点垃圾桶图标且只有 Restore；展开头盔子行不像下拉；菜单边不再是白线框
