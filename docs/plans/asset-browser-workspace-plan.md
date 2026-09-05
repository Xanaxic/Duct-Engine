# Asset Browser 工作区实施计划

> Status: draft；执行前置于 [工作区 PRD](asset-browser-workspace-prd.md) 的书面批准（PRD §10 的决定变更须逐条确认）。
> 现行 owner：[duct-asset-browser-architecture.svg](../reference/rendering/duct-asset-browser-architecture.svg)；owner 修正：[架构修正计划](asset-browser-architecture-correction-plan.md)（C-1/C-2，与本计划并行、互不缠绕）。
> 身份合同：[06a 身份库](../architecture/02-systems/06a-asset-identity-database.md)；[ADR-0004](../adr/0004-asset-publication-and-render-resolution-boundaries.md)。
> 本任务未授权提交 Git commit。

## 1. 目标与切片

把 PRD 的 A / B / C 三块落成可独立验收的批次，先补两个架构前置，再做产品面。任何一块不得用产品限制替代前置。

| 批次 | 交付 | 依赖 | 触及层 |
|---|---|---|---|
| **W-A** 投影与状态 | PRD §5.1 第 1–5 项，P-1～P-11 | 无 | `editor-app` projector、`engine/ui/editor_surfaces` model / surface、控件目录 |
| **W-0a** writer 文件夹重命名 | `EditorProjectAssets::RenameFolder`：一次事务改目录 + 子树内全部源 locator | 无 | `tools/asset_database`、`tools/asset_importer`、`editor-app` product |
| **W-B** 文件夹对象 | PRD §5.1 第 6–7 项，P-12～P-16 | W-0a | surface、product composition、dispatcher 交接点 |
| **W-0b** Scene 身份登记 | `.ductscene` 作为原生作者源持有 AssetId + `.ductmeta`；Trash / Restore / 引用检查同一套 | 无（但含一项维护者决定） | `tools/asset_database`、scene 文档保存路径、projector |
| **W-0c** writer 文件夹删除 | `EditorProjectAssets::TrashFolder`：递归收集 + 集合引用检查 + 同一事务 Trash 全部条目 + 去目录 | W-0b | `tools/asset_database`、`editor-app` product |
| **W-C** 删除与 Trash 视图 | PRD §5.1 第 8–9 项，P-17～P-21 | W-0c、W-B（文件夹菜单） | surface、product composition |

顺序：W-A 可立即开始；W-0a → W-B；W-0b → W-0c → W-C。W-A 与 W-0a / W-0b 可并行。

## 2. 现状证据（到达时须复核）

- 投影：`editor-app/app/product/projection/editor_asset_browser_projector.cpp` 对每条 `ProjectAssetRecord` 出一行，含 `.ductmeta` `subassets` 的每个 key；label = 文件名（含扩展名）+ ` / ` + `subassetKey`；status 串含 `Untracked` / `Artifact recorded` 等；只保留 `parentFolderId == currentFolderId` 的行。
- 模型：`engine/ui/editor_surfaces/editor_asset_browser_model.{h,cpp}` Filter 枚举 `All, StaticMesh, Prefab, Material, Texture`；搜索匹配 label / type，仅当前目录。
- Surface：`engine/ui/editor_surfaces/editor_asset_browser_surface.cpp` 文件夹单击即导航、无双击、无文件夹 / 空白右键；Add 菜单 = New Folder / New Material / New Prefab，`addEnabled = createFolder || createMaterial || createPrefab`；头部 `Sort: … · Group: None`；文件夹图标树 24、网格 ≤48、列表 16。
- Product：`editor-app/app/product/editor_product_surface.cpp` 用 `erase_if` 摘走 NewFolder / Rename / Move / Trash / Restore intent 并打开 `assetPathForm`（New Folder 默认空名）。C-2 会把这段换成显式交接；本计划的 B / C 在到达时以当时的交接形式接入，不复制 `erase_if`。
- Writer：`editor-app/app/product/editor_project_assets.h` 有 `ImportSource` / `Reimport` / `Move` / `CreateFolder` / `Trash` / `Restore`；`Move` 通过 `MoveProjectAsset` 更新 `.ductmeta` 与索引；`Trash` 需要引用回调，归档到 `.duct/trash/<AssetId>/` + `record.json`（`tools/asset_database/project_asset_trash.h`）。`ProjectAssetWriteSession` 只有 `Begin` / `StagingRoot` / `Commit(updates, cancelled, newDirectories)`，journal `.duct/asset-transaction.json`。
- 身份：`tools/asset_database/asset_database.h` `SourceMeta{assetId, subassets, optional<SourceImportRecord> imported}`；`imported` 为空即可表达「有身份、无导入」。`.ductscene` 今天无 sidecar → catalog `identity = Untracked`。`QueryProjectAssets` 合同是只读、不分配 ID。
- 引用检查：`editor-app/app/product/editor_asset_references.cpp` `ValidateProjectAssetRemoval`：打开场景字节、已保存 `.ductscene`、manifest、glTF URI、材质；未知 Content 扩展名阻挡。
- DGUI：`engine/ui/dgui/internal/dgui_native_interaction.cpp` 已提供 `doublePressed` / `contextPressed`；`engine/ui/dgui/dgui_controls.{h,cpp}` 已有文本输入。就地编辑不需要新控件家族。
- 测试：`tests/unit/editor_surfaces/test_editor_asset_browser_model_contract.cpp`、`test_editor_asset_browser_surface_contract.cpp`、`tests/unit/editor_app/test_editor_project_assets.cpp`、`test_project_asset_write_session.cpp`、`test_asset_database.cpp`。

## 3. 批次合同

### W-A 投影与状态

**入口 / owner：** projector 产出父子结构与显示串；model 负责 filter / search；surface 只画。projector 不得依赖 `EditorProjectAssets`。

**要做：**

1. projector：按 `sourcePath` 归组，源行为父、`subassets` 为子；`title` 去扩展名；子行 `title` = 子资产名（材质用 `materialSlots` 名 / 子资产名，不用 `material:N` key；贴图同理）；新增 `parentStableId` / `childCount`；status 规则：Valid+Present+Recorded → 空；Scene 类型 → 空（不出 `Untracked` / `Not imported`）；`Untracked` 只给非 Scene、非 `.duct` 的 Content 外来源。
2. projector：范围改为当前目录及子孙；每行带 `folderRelativePath`（相对当前目录），闲置态只显示 `folderRelativePath` 为空的父行 + 直接子文件夹。
3. model：Filter 枚举改为 `All, StaticMesh, Scene, Material, Texture`；filter / search 命中子行时摊平列出，命中父行时按父行显示；闲置 All 只显示父行；子文件夹不受类型过滤影响。
4. surface：列表三角展开、网格父卡展开控制；子目录命中项显示 `folderRelativePath`；去掉 `Group: None`；Add 菜单 = New Folder + Import…；Import 升为命令按钮；Refresh 改图标；`addEnabled` = `!scanning`；文件夹图标按 PRD §6.5 尺寸（网格使用独立更大栅格角色，若图集无此角色则新增角色，不拉伸 20px）。
5. 控件目录、`editor-app.md` 同 diff 更新。

**不做：** 不改 writer、不改 dispatcher、不加文件夹菜单。

**退出标准：** 模型 / 投影单测锁住：父子分组、标题无扩展名、Scene status 空、递归范围、Material 过滤摊出子行、Filter 无 Prefab；surface 契约测试锁住 Add 菜单两项、无 `Group:`；人工走 P-1～P-11。

### W-0a writer 文件夹重命名

**入口 / owner：** `EditorProjectAssets::RenameFolder(contentRelativeFolder, newName)`（owner 线程提交，worker 执行）→ `tools/asset_importer` 层新增 `RenameProjectFolder`（与 `MoveProjectAsset` 同层、同 locator 更新逻辑）→ 一次 `ProjectAssetWriteSession::Commit`。

**合同：**

- 收集子树内所有源（含 `.ductmeta` sidecar），为每个源生成新 locator 的 `.ductmeta` + 索引 `sourcePath` 更新，目录改名与文件搬移在同一事务；任一步失败整次回滚，磁盘与索引保持提交前状态。
- 拒绝：Content 根、目标名非法（空、`.`、`..`、分隔符、越界）、目标已存在、扫描中。
- 若子树内存在 Trashed 条目的 `record.json` 原路径，不改写（Restore 时目标不存在则建回目录，现行合同）。
- 子树内存在**未登记**文件（无 sidecar）：允许随目录搬移（它们没有 locator），但在结果诊断里列出数量。

**退出标准：** `test_editor_project_assets.cpp` 新增：含源的目录改名后 AssetId 不变、`.ductmeta` 与索引路径更新；改名冲突失败且磁盘不变；根拒绝；journal 中断后 `Begin` 恢复。

### W-B 文件夹对象

**入口 / owner：** surface 产生 typed intent（`SelectFolder`、`EnterFolder`、`OpenFolderMenu`、`BeginFolderRename`、`CommitFolderRename`、`CancelFolderRename`、`NewFolder`）；composition 拥有 pending-rename 状态与 writer 提交；dispatcher 按当时 C-2 形式交接（若 C-2 未落地，在 product surface 现有交接点接入，不新增第二种剥离方式）。

**要做：**

1. surface：文件夹单击选中（`selectedFolderId`）、双击 / Enter 进入、Backspace 上一级；树 / 网格文件夹 / 空白三处右键菜单（New Folder、Rename、Delete；Delete 在 W-C 前禁用并给原因）；Ctrl+Shift+N；F2；Esc。
2. 就地字段：消费 `dgui_controls` 文本输入；控件目录登记为「Asset Browser 文件夹命名」recipe。
3. composition：New Folder → `CreateFolder("New Folder"/(n))` → 快照接纳后选中并进入编辑（pending 结构跨 revision 存活，按 stableId 匹配）；Enter / 失焦提交 → `RenameFolder`；非法留在编辑并写底部诊断；Esc 首次保留默认名，Rename 场景还原。
4. `assetPathForm` 不再承载 New Folder；资产 Rename / Move 不变。

**退出标准：** surface 契约测试：单击不导航、双击导航、三处菜单、快捷键；composition 测试：pending rename 跨 revision、非法名不丢目录、Esc 语义；人工 P-12～P-16。

### W-0b Scene 身份登记

**合同：** `.ductscene` 是原生作者源。身份 = `SourceMeta{assetId, subassets = {}, imported = nullopt}` 写在 `Main.ductscene.ductmeta`；catalog 记录 `identity = Valid`，artifact 状态对原生源**不适用**（catalog / projector 增加「原生源」分类，不再对它计算 Unrecorded / Not imported）。Trash / Restore / `ValidateProjectAssetRemoval` 对它与 glTF 源同一套路径。

**登记时机（维护者决定 D-1，未决前本批次不开工）：**

- 选项 1：**保存即登记**。scene 文档保存到 Content 时，保存路径通过 `EditorProjectAssets::RegisterAuthoredSource(path)` 在同一事务写 sidecar；已存在但无 sidecar 的 `.ductscene` 在下一次保存时登记，Browser 期间显示为 Scene（status 空）但 Trash 禁用并给原因。
- 选项 2：**扫描时登记**（Unity `.meta` / Godot UID 模型）。Refresh 发现无 sidecar 的原生源类型 → 通过 writer 事务分配 AssetId。这会改变 `QueryProjectAssets` 只读、不分配 ID 的合同，需要同步改 06a。

推荐选项 1（不动查询只读合同，写入仍有单一 owner）；选项 2 更接近成熟引擎但改动身份库合同。两者都不允许在 Draw / projector 里分配 ID。

**要做（选项 1 下）：** `EditorProjectAssets::RegisterAuthoredSource`；scene 文档保存路径调用；catalog 原生源分类；projector 状态规则（W-A 已把 Scene 状态置空，这里让它建立在身份而不是类型例外上）；06a 文档更新。

**退出标准：** `test_asset_database.cpp` / `test_editor_project_assets.cpp`：保存后 sidecar 存在、AssetId 稳定跨重开；Trash / Restore `.ductscene` 走 `.duct/trash/<AssetId>/`；`ValidateProjectAssetRemoval` 把已登记 Scene 当已登记条目。

### W-0c writer 文件夹删除

**入口 / owner：** `EditorProjectAssets::TrashFolder(contentRelativeFolder, scene, types)` → `tools/asset_importer` 层 `TrashProjectFolder`：

1. 递归收集：已登记条目（源 + 子资产同包）、子文件夹、未登记文件。
2. 未登记文件存在 → 返回带清单的 `Err`（PRD §6.6 第 2 条）。
3. 集合引用检查：对每个已登记条目调用 `ValidateProjectAssetRemoval`，引用者路径若在被删子树内则不算外部；打开 Scene 按 PRD §6.6 第 3 条处理；任一外部引用 → `Err` 且带引用者路径清单。
4. 通过后一次事务：每个条目按现有 Trash 归档；空目录自底向上移除；journal 记录。
5. `PreviewTrashFolder` 只做 1–3、返回确认清单（供 W-C 确认框），不写入。

**退出标准：** 单测：内部引用不挡；子树外 Scene 引用挡且磁盘不变；未登记文件拒绝；空目录删除；含 Scene（W-0b 后）的目录条目进 `.duct/trash/<AssetId>/`；根拒绝；journal 恢复。

### W-C 删除与 Trash 视图

**要做：**

1. 文件夹菜单 Delete → `PreviewTrashFolder` → 确认框（文件夹名、条目按类型列出、外部引用者路径、DestructiveCommit）→ `TrashFolder`。
2. 源树 Content 旁虚拟 Trash 节点；projector 从 catalog `presence == Trashed` 行生成 Trash 视图条目（名称、类型、原路径）；活目录不再显示 Trashed 行；Restore 从 Trash 视图发出，走现有 `Restore`。
3. 单资产 Delete 同样不留幽灵行。
4. 扫描中 Restore 禁用。

**退出标准：** 投影测试：Trashed 行不在活目录、出现在 Trash 视图；人工 P-17～P-21。

## 4. 涉及文件（到达时以源码为准）

- `editor-app/app/product/projection/editor_asset_browser_projector.{h,cpp}`
- `engine/ui/editor_surfaces/editor_asset_browser_model.{h,cpp}`、`editor_asset_browser_surface.{h,cpp}`
- `editor-app/app/product/editor_product_surface.cpp`、`editor-app/app/product/dispatch/editor_asset_browser_intent_dispatcher.{h,cpp}`
- `editor-app/app/product/editor_project_assets.{h,cpp}`、`editor-app/app/product/editor_asset_references.{h,cpp}`
- `tools/asset_importer/project_asset_files.{h,cpp}`（Move / Trash 同层新增 folder 操作）
- `tools/asset_database/project_asset_catalog.{h,cpp}`、`asset_database.h`、`project_asset_trash.{h,cpp}`
- scene 文档保存路径（`editor-app/app/workbench/document/editor_scene_document_controller.cpp`，W-0b）
- `tests/unit/editor_surfaces/**`、`tests/unit/editor_app/**`、`tests/unit/tools/**`（按现有 CMake 测试目标归位）
- `docs/reference/editor-ui/control-catalog.md`、`docs/architecture/05-infrastructure/editor-app.md`、`docs/architecture/02-systems/06a-asset-identity-database.md`

## 5. 非目标

PRD §5.2 全部；另外：不改 `.duct/assets.json` schema 版本（W-0b 只写 sidecar，索引字段不变；若发现必须加字段则停止并报告）；不动 C-1/C-2；不做 Undo。

## 6. 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_editor_app duct_test_editor_surfaces duct_editor
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^(duct_test_editor_app|duct_test_editor_surfaces)(::|$)"
python tools/check_include_boundaries.py
git diff --check
```

W-0a / W-0b / W-0c 另加 `tools/asset_database`、`tools/asset_importer` 对应测试目标（到达时用 `ctest -N` 确认名字）。W-0b 改 06a front-matter 时跑 `archmap check` / `generate` / `check --generated`。人工门按 PRD §7 分块执行；GPU 门不因本计划重跑。

## 7. 停止条件

PRD §9.3 全部；另外：

- W-0b 的 D-1 未决就开始写 sidecar 分配逻辑。
- 在 projector / Draw / `QueryProjectAssets` 内分配 AssetId。
- 用 `erase_if` 之外的第二种方式剥离 intent（C-2 落地前接入现有点，落地后接入显式交接）。
- 为让 Filter Material 有结果而在闲置态恢复平级子卡。
- 任何批次需要改 `.duct/assets.json` schema。

## 8. 交接

| 字段 | 内容 |
|---|---|
| Starting point | `main` 于 `6a549f23` 之后；工作树干净；C-1/C-2 未落地（product surface 仍 `erase_if`） |
| Deliverable | 按 §1 批次逐个交付，每批独立验收；W-A 可先行 |
| Fixed contract | PRD §1.1、§4、§6；§2 的 owner 表；06a 身份合同；ADR-0004 |
| Discretion | intent / pending-rename 的具体类型形状；父子行数据结构；Trash 视图节点的绘制细节；测试文件归位 |
| Prerequisites | W-B ← W-0a；W-0c ← W-0b（含 D-1）；W-C ← W-0c + W-B |
| Stop | §7 |
| Proof | §6 命令 + PRD §7 分块人工门；无指定 reviewer，执行者自证并附证据 |
