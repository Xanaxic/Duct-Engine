# Asset Browser 架构修正计划

> 归档：2026-09-29。对应代码已经在仓库里。现行行为以源码和架构文档为准，本文不再是施工入口。

> Status: C-1 / C-2 已实施；C-3 按需保留。验证与人工欠账统一见[翻新主计划](../../plans/codebase-renovation-plan.md) §7.6。
> AB-1～4 系统边界图：[duct-asset-browser-architecture.svg](../../reference/rendering/duct-asset-browser-architecture.svg)；Browser 工作流的细分以本文 C-2 为准。
> AB-1～4 历史合同：[asset-browser-product-closure-plan.md](asset-browser-product-closure-plan.md)。
> Browser 展示与文件夹交互：[asset-browser-workspace-prd.md](asset-browser-workspace-prd.md)（不在本修正范围内）。
> Authority: [ADR-0004](../../adr/0004-asset-publication-and-render-resolution-boundaries.md)。
> 用户已授权完成后提交并复查；推送与 hosted workflow 触发仍待单独授权。

## 1. 结论

实现把若干职责放到了比原 SVG 字面更好的位置。那些 owner **保留**。

本计划只修三处粒度：

1. Capability 按动作 + 当前选择的 cheap catalog 事实来，不再用一个 `!IsScanning` 代替所有文件操作。
2. Folder / file 动作由 `AssetBrowserSession` 直接消费 typed intents，ProductSurface 不再维护二次动作协议。
3. 若要让绑定版本更可读，只允许在 snapshot 上加运行时投影；**禁止**把 Loaded 写入 schema 3。

Preview、live rebind、Prefab / NewMaterial / 独立 Texture importer、Browser 视觉或就地编辑行为变更不在本计划；那些产品合同见工作区 PRD。

## 2. 保留的现行 owner（禁止改回去）

| 职责 | 现行 owner | 不要改成 |
|---|---|---|
| Draw / typed intents | `editor_asset_browser_surface` | 在 Draw 里扫盘、写 DB、调 RHI |
| Catalog 投影 | `AssetBrowserCatalog` / projector | 让 projector 依赖 `IsScanning()` / `CanImport()` |
| 会话 epoch、取消、Busy、Poll | `DomainSession` + `ProjectAssets` | Browser 私有数据库或第二套 importer |
| 只读查询 / 写入事务 | `asset_database::QueryAssets` + `asset_database::WriteSession` | 先删旧文件再 rename |
| Folder / file 编辑及操作等待 | `AssetBrowserSession`；ProductSurface 绘制并通知 modal/window | 第二套 importer 或 composition 二次动作协议 |
| 引用证明 / NeedsRemap / Trash | writer 命令点 | 每帧 capability 扫描全项目 |
| Drop 再验证 | `PrepareMeshPlacement` owner-thread 查询 | 信任拖拽开始时的旧 snapshot |
| 重导入换绑 / 绑定失败 | snapshot 的 `reboundAssets` | 持久化进 `.duct/assets.json` |
| Scene 放置 | `SceneEditCoordinator` + `CreateMeshEntityCommand` | payload 携带 GPU handle |

会话忙闲继续由 composition 与 session 会合。引用检查继续失败闭合，发生在确认后的 writer，不进 Draw。

## 3. 已落实的合同与保留项

### C-1 Capability 粒度

**已实施：** `AssetBrowserProjection::Capabilities()` 根据当前目录、选择及 catalog 行的可用/Trash 状态给出动作准入。`OverlayAssetBrowserSessionCapabilities()` 再会合会话忙闲、`CanImport()` 和改名状态；不再把所有文件操作都等同于 Refresh。

保留三层事实：

```text
session idle / CanImport     →  能不能提交任何资产 writer
catalog cheap facts          →  这一行能不能开这个动作
writer proof                 →  提交后仍可因引用不完整等原因失败
```

Cheap 事实只使用已有 catalog 行与选择：

- Refresh：会话空闲
- Import：当前目录属于 Content，且 `CanImport()`
- New Folder：当前目录属于 Content、会话空闲且没有改名编辑
- Reimport：源可用、非 Trash，且扩展名属于可导入外部源
- Move / Trash：选中资产的源可用且非 Trash；文件夹 Trash 保留独立准入与引用证明
- Rename：使用 model 的共享行/文件夹准入，再叠加会话空闲与编辑状态
- Restore：`Trashed`
- NewMaterial / NewPrefab：已从 Action 与 Capabilities 删除（产品功能未实现，不再保留撒谎开关）

不要把完整引用检查提前到开菜单。被 Scene 引用的资产可以仍显示 Trash，确认后失败并给出原因。

入口：`AssetBrowserProjection::Capabilities()` 只贡献 catalog/选择侧；composition 继续覆盖 session 侧。禁止 projector 包含 `ProjectAssets`。

### C-2 工作流收口

2026-09-20 用户批准修订：同层具体 `AssetBrowserSession` 替换 dispatcher，直接消费原 typed intents，拥有跨帧改名与路径表单等待。删除 `CompositionAction` 及返回多项标志后由 ProductSurface 再解释的协议。

ProductSurface 继续组织绘制、窗口服务、`NotifyModalOpening` 和整帧提交；浏览状态只有一份 accepted 值，Session 应用到帧候选。丢弃帧候选不能取消已经提交给 ProjectAssets 的操作或丢掉其等待状态。ProjectAssets 继续管理文件事务、恢复和 catalog 发布。回执在建立下一帧 projection 前应用。

快捷键与菜单使用相同的 Session 命令入口；表单保留呈现职责。非法动作返回错误，合法操作遭拒保留可读反馈；不改变已有内联改名、扩展名、焦点与 Trash 行为。

### C-3 绑定投影（可选、小）

**现在：** 重导入在下一帧把 AssetId 换绑到新产物路径，`reboundAssets` 记录这一 revision 换绑的 id。

**允许：** snapshot 增加只读绑定视图（Registered / Rebound / BindFailed），供投影拼 status。

**禁止：** schema 迁移、把 Loaded 当索引字段、把 Imported 写成已热更新。

本项不阻塞 C-1 / C-2。

## 4. 实现顺序

1. 定义 capability 会合：catalog 选择事实 + session idle。单测：空闲但 Untracked 不能 Reimport；Trashed 只能 Restore；扫描中全部 writer 关。
2. Session 直接消费 typed intents，并接管改名、路径表单与外部操作等待；ProductSurface 保留绘制和整帧提交。现有对话框、Trash 引用检查、journal 恢复行为不变。
3. 需要时再加 snapshot 绑定视图。不改 DB。

涉及文件（以到达时源码为准）：

- `editor-app/app/product/projection/editor_asset_browser_projector.*`
- `editor-app/app/product/dispatch/editor_asset_browser_session.*`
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
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_editor_utility_pane_integration duct_test_editor_workspace duct_test_editor_surfaces duct_editor
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_(editor_utility_pane_integration|editor_workspace|editor_surfaces)::"
python tools/check_include_boundaries.py
git diff --check
```

人工：扫描中 Refresh/Import/文件操作关闭；Untracked 不能 Reimport/Trash；Trash 中只能 Restore；仍被 Scene 引用的源在确认后失败且不删文件。不把本计划当成视觉验收。

## 7. 停止条件

- 把 Loaded / 绑定版本写入项目索引
- 在 Draw 或每帧 capability 里跑完整引用扫描
- 让 projector 依赖 `ProjectAssets`
- 把 native 绘制或窗口生命周期搬进 Session（表单状态与命令提交由 Session 管理）
- 用 path hash 充当 `AssetId`
- 借机改 Preview / Dock / live rebind

## 8. 交接

| 字段 | 内容 |
|---|---|
| Starting point | AB-1～4 产品接线已在 `ProjectAssets` 路径上；C-1 / C-2 已实施 |
| Deliverable | C-1 capability 会合 + C-2 Session 工作流收口；C-3 可选 |
| Fixed contract | 上表保留的 owner；cheap 事实 vs writer 证明 |
| Discretion | Session 内局部写法；typed intent、帧候选与已提交操作等待边界不变 |
| Stop | §7 |
| Proof | §6 测试 + 人工忙闲/行态，不是 GPU preview |
