# Asset Browser 架构修正计划

> Status: active remediation plan；AB-1～4 产品接线已落地，本文件只收口实现时挪对 owner 之后剩下的粒度问题。
> 当前架构图：[duct-asset-browser-architecture.svg](../reference/rendering/duct-asset-browser-architecture.svg)（现行 owner，不是原目标草图）。
> AB-1～4 历史合同：[asset-browser-product-closure-plan.md](asset-browser-product-closure-plan.md)。
> Browser 展示与文件夹交互：[asset-browser-workspace-prd.md](asset-browser-workspace-prd.md)（不在本修正范围内）。
> Authority: [ADR-0004](../adr/0004-asset-publication-and-render-resolution-boundaries.md)。
> 本任务未授权提交 Git commit。

## 1. 结论

实现把若干职责放到了比原 SVG 字面更好的位置。那些 owner **保留**。

本计划只修三处粒度：

1. Capability 按动作 + 当前选择的 cheap catalog 事实来，不再用一个 `!IsScanning` 代替所有文件操作。
2. Folder / file 动作由 dispatcher **显式交还** composition form，不再在 `editor_product_surface.cpp` 里 `erase_if`。
3. 若要让绑定版本更可读，只允许在 snapshot 上加运行时投影；**禁止**把 Loaded 写入 schema 3。

Preview、live rebind、Prefab / NewMaterial / 独立 Texture importer、Browser 展示/就地编辑不在本计划；那些产品合同见工作区 PRD。

## 2. 保留的现行 owner（禁止改回去）

| 职责 | 现行 owner | 不要改成 |
|---|---|---|
| Draw / typed intents | `editor_asset_browser_surface` | 在 Draw 里扫盘、写 DB、调 RHI |
| Catalog 投影 | `EditorAssetBrowserCatalog` / projector | 让 projector 依赖 `IsScanning()` / `CanImport()` |
| 会话 epoch、取消、Busy、Poll | `EditorDomainSession` + `EditorProjectAssets` | Browser 私有数据库或第二套 importer |
| 只读查询 / 写入事务 | `QueryProjectAssets` + `ProjectAssetWriteSession` | 先删旧文件再 rename |
| Folder / file 对话框跨帧 | product composition (`assetPathForm`) | 把 native/modal 塞进 dispatcher |
| 引用证明 / NeedsRemap / Trash | writer 命令点 | 每帧 capability 扫描全项目 |
| Drop 再验证 | `PrepareMeshPlacement` owner-thread 查询 | 信任拖拽开始时的旧 snapshot |
| ReloadRequired / 绑定失败 | snapshot 运行时列表 | 持久化进 `.duct/assets.json` |
| Scene 放置 | `EditorSceneEditCoordinator` + `CreateMeshEntityCommand` | payload 携带 GPU handle |

会话忙闲继续由 composition 与 session 会合。引用检查继续失败闭合，发生在确认后的 writer，不进 Draw。

## 3. 要修的缺口

### C-1 Capability 粒度

**现在：** `Projection::Capabilities()` 几乎全关。`editor_product_surface.cpp` 用

- `refresh = !IsScanning()`
- `importAssets / reimport = CanImport()`
- `createFolder / rename / move / trash / restore = refresh`

行级 `sourceAvailable` / `trashed` 只在 surface 菜单上临时关掉。

**目标：**

```text
session idle / CanImport     →  能不能提交任何资产 writer
catalog cheap facts          →  这一行能不能开这个动作
writer proof                 →  提交后仍可因引用不完整等原因失败
```

Cheap 事实只使用已有 `ProjectAssetRecord`：

- Refresh：会话空闲
- Import / New Folder：会话空闲且 `CanImport()` / 非扫描
- Reimport / Rename / Move：登记行 `Valid` + `Present` + 有 source `AssetId`
- Trash：同上，且非 Trash 中
- Restore：`Trashed`
- NewMaterial / NewPrefab：已从 Action 与 Capabilities 删除（产品功能未实现，不再保留撒谎开关）

不要把 `ValidateProjectAssetRemoval` 提前到开菜单。被 Scene 引用的资产可以仍显示 Trash，确认后失败并给出原因。

入口：`EditorAssetBrowserProjection::Capabilities()` 只贡献 catalog/选择侧；composition 继续覆盖 session 侧。禁止 projector 包含 `EditorProjectAssets`。

### C-2 命令交接

**现在：** dispatcher 处理 Refresh / Import / Reimport。New Folder / Rename / Move / Trash / Restore 在 product surface 从 intent 列表摘走再开 form。

**目标：** owner 不变（composition 仍拥有 form / `NotifyModalOpening` / owner window）。dispatcher 或同层小路由返回明确的 `requestedAction`，surface 不再 `erase_if`。

非法动作仍 `Err`，禁止假成功。

### C-3 绑定投影（可选、小）

**现在：** `EditorProjectAssetSnapshot::reloadRequired` 足够表达 “旧版本仍活跃”。

**允许：** snapshot 增加只读绑定视图（Registered / ReloadRequired / BindFailed），供投影拼 status。

**禁止：** schema 迁移、把 Loaded 当索引字段、把 Imported 写成已热更新。

本项不阻塞 C-1 / C-2。

## 4. 实现顺序

1. 定义 capability 会合：catalog 选择事实 + session idle。单测：空闲但 Untracked 不能 Reimport；Trashed 只能 Restore；扫描中全部 writer 关。
2. dispatcher 显式交还 folder/file 动作；删掉 surface 的 intent 剥离。现有对话框、Trash 引用检查、journal 恢复行为不变。
3. 需要时再加 snapshot 绑定视图。不改 DB。

涉及文件（以到达时源码为准）：

- `editor-app/app/product/projection/editor_asset_browser_projector.*`
- `editor-app/app/product/dispatch/editor_asset_browser_intent_dispatcher.*`
- `editor-app/app/product/editor_product_surface.cpp`
- `tests/unit/editor_app/**`、`tests/unit/editor_surfaces/test_editor_asset_browser_surface_contract.cpp`（只在 capability 合同影响到 surface 时）

## 5. 非目标

- Asset Browser 视觉 / 控件目录皮
- AB-5 Preview
- seamless live rebind
- Prefab、New Material、独立 Texture importer
- 新 engine 库、新持久 schema、Dock 改动

## 6. 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_editor_app duct_test_editor_surfaces duct_editor
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^(duct_test_editor_app|duct_test_editor_surfaces)(::|$)"
python tools/check_include_boundaries.py
git diff --check
```

人工：扫描中 Refresh/Import/文件操作关闭；Untracked 不能 Reimport/Trash；Trash 中只能 Restore；仍被 Scene 引用的源在确认后失败且不删文件。不把本计划当成视觉验收。

## 7. 停止条件

- 把 Loaded / 绑定版本写入项目索引
- 在 Draw 或每帧 capability 里跑完整引用扫描
- 让 projector 依赖 `EditorProjectAssets`
- 把 native/modal form 搬进 dispatcher
- 用 path hash 充当 `AssetId`
- 借机改 Preview / Dock / live rebind

## 8. 交接

| 字段 | 内容 |
|---|---|
| Starting point | AB-1～4 产品接线已在 `EditorProjectAssets` 路径上；SVG 已改为现行 owner |
| Deliverable | C-1 capability 会合 + C-2 显式 action 交接；C-3 可选 |
| Fixed contract | 上表保留的 owner；cheap 事实 vs writer 证明 |
| Discretion | `requestedAction` 的具体类型形状，只要不把 form 所有权挪走 |
| Stop | §7 |
| Proof | §6 测试 + 人工忙闲/行态，不是 GPU preview |
