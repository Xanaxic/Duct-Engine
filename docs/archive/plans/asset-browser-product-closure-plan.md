# Asset Browser 产品闭环执行计划

> 归档：2026-09-29。对应代码已经在仓库里。现行行为以源码和架构文档为准，本文不再是施工入口。

> Status: AB-1～4 产品接线已落地；人工视觉/交互验收仍开放。
> ReloadRequired 已由重导入换绑取代（ADR-0004 §7，2026-09-29 修订）。
> Baseline: `main @ 80faeb6845f6cf4deee0902aab6baedbc3890140`；产品接线提交谱系含 `51726003`。
> 本文件保留 AB-1～4 历史合同与验收记录。现行 owner 以架构图为准，不要把图再读成“尚未实现的目标草图”。
> Authority: [ADR-0004](../../adr/0004-asset-publication-and-render-resolution-boundaries.md)。
> 配套：[Rendering 执行入口](../../plans/render-stack-architecture-convergence-plan.md)；
> [现行架构图](../../reference/rendering/duct-asset-browser-architecture.svg)；
> [架构修正计划](asset-browser-architecture-correction-plan.md)（capability 粒度与命令交接）；
> [工作区 PRD](asset-browser-workspace-prd.md)（一源一父卡、文件夹对象与就地编辑、Trash 视图；批准前不覆盖本文 AB 接线史）；
> [工作区实施计划](asset-browser-workspace-plan.md)（PRD 的 A / B / C 切片与 writer / 身份前置）。

## 1. 交付边界

先做真正的项目资产目录与操作闭环，再扩展渲染预览。复用现有 Browser 外观、DGUI、布局、
命令路由和 Scene command；不重做 Dock，不新增全局 AssetManager，不启动 RenderStack/插件框架。

第一条用户闭环：打开项目 → 浏览真实资产/状态 → 导入支持的源 → 选择可用 mesh → 放入 Scene →
Undo/Redo → 保存、关闭、重开，资产身份仍能解析。后续分批加 reimport、move/rename、受控删除。

不是本轮前置：GPU 材质球/模型缩略图、Prefab importer、Material Graph、shipping bundle、Mesh
Shader、GI。现有 UI 有某种图标/菜单，不代表对应业务已经可用；未实现动作保持显式 unavailable。

## 2. 已核实的现实与缺口

| 位置 | 事实 | 本计划的处置 |
|---|---|---|
| `editor-app/app/product/projection/editor_asset_browser_projector.*` | 已接项目资产快照的只读呈现转换；登记行使用 AssetId 键 | 继续补 Refresh 产品入口与状态视觉，不把未登记 locator 当持久 AssetId |
| `editor_asset_browser_intent_dispatcher.cpp` | Import/Create 分支目前只检查 capability，未执行 IO | 开启按钮前必须接真实服务命令及结果，禁止返回假成功 |
| `tools/asset_database/asset_database.h` | `.ductmeta` + DB schema 3 + import artifact 记录已存在 | 复用身份，不重造 UUID/第二数据库 |
| `asset_database.cpp::ValidateEntries` | 每条记录要求有效 artifact/profile/output | 源目录与产物记录分层，支持未导入/失败/missing，不伪造空产物 |
| `asset_database.cpp::WriteSourceMeta` | 使用 core 原子替换；身份预检失败保留原 sidecar | 单文件替换已修复；整套产物发布仍需 writer 互斥与 journal 恢复 |
| `asset_database.cpp::SemanticSubassetKey` | material/texture key 含 slot | reimport 需身份匹配验证，数组重排不能静默重定向引用 |
| `engine/resource/resource_registry.h` | 单线程 owner，按路径复用已加载对象 | 磁盘导入与 live resource version 分开 |
| `engine/ui/editor_documents/create_mesh_entity_command.*` | 已有 AssetId 驱动、失败回滚的 Scene command | 放置资产复用它和现有 Scene edit coordinator |

这里的缺口是实施任务，不是本次文档提交已修复的代码。

## 3. Owner 与依赖方向

```text
Browser surface → typed intents → Editor project asset coordinator
                                      ↓
                   project asset service / shared tool libraries
                         ↓                 ↓
                 .ductmeta + index     importer + validated artifacts
                         ↓                 ↓
                    immutable catalog revision
                         ↓
                 Browser projection / status

Ready asset → Scene edit coordinator → Scene command → AssetId references
                                                    ↓
                        existing resource + rendering product path
```

- surface 只绘制与产生 intent；不得遍历磁盘、写 DB、解析 glTF、调用 RHI。
- Editor project session 拥有服务与任务取消；不向 EngineContext 增加 feature-level 服务指针。
- 服务复用 `tools/asset_database`、`tools/asset_importer`、`tools/asset_manifest_io` 的真实能力。
  共用操作代码落在 tool library；app-private coordinator 只做用户意图和生命周期适配。
- Editor/CLI 可以依赖工具库。`engine/ui/editor_surfaces`、`engine/resource`、shipping runtime
  不得因 Browser 接线反向依赖工具库；不把所有工具代码移动进 engine 来回避边界。
- 初始化、刷新、导入只有一个项目级写入 owner；索引仍位于项目规定位置，不接受任意 DB 路径。
- 新类/target 只有在本阶段产品路径需要时才建立。以上职责不要求每项都对应一个新类或静态库。

## 4. 身份、目录、状态

### 4.1 身份

`.ductmeta` 是 source/subasset AssetId 权威。项目索引可重建，不能在缺损 sidecar 时猜测身份。
保留现有根 mesh 使用 source AssetId 的映射；不能额外创建另一个同 ID 的 source/mesh 记录。
源文件可以生成多个有独立 AssetId 的子资产；Browser 的展示父子关系不改变持久引用。

未登记文件用 scoped source locator 表示，并标为 Untracked，不制造 path-hash AssetId。
登记动作才创建 sidecar。目录可以使用项目相对路径作导航定位符；目录不是 mesh/material 身份，
无需为导航另造 Folder GUID 系统。拖放和 Scene 引用必须使用 AssetId，不能使用路径/索引/ArtifactId。

当前 Browser 类型与 `ManifestAssetKind`、texture usage role 不是同一层级；不要把
AlbedoTexture/NormalTexture 当成两个不同的 Browser 资产类型系统。

### 4.2 状态不能挤进单个 Ready 标志

至少区分：源是否存在/冲突、导入任务状态、最近成功产物版本、当前运行时绑定版本。
失败可以伴随 last-known-good 产物；Imported 不等于 Loaded，Loaded 不等于已切换新版本。
`ReloadRequired` 不覆盖 import failure，二者可同时表达。索引模型应采用能表达这些组合的结构，
而不是增加越来越多互斥 enum 值。

源记录、artifact 记录在同一项目索引 owner 下分层。AB-1 可以从源/sidecar 与现有 artifact 记录
组成只读内存视图，不以打开 Browser 为由改写 schema。只有实际新增持久状态时才在写入阶段通过
显式工具事务迁移旧 schema 3；失败保留旧文件，不长期双读。导入设置需有可重建且纳入版本控制
的来源；不能只藏在可删除 DB。

### 4.3 能力由实际业务返回

Import、Reimport、Move、Rename、Delete、Open、Instantiate 分别报告 availability/reason。
不能仅按扩展名开启按钮。未导入、冲突、依赖缺失、类型不支持的行仍可被查看，但不能创建坏 Scene。
Prefab、NewMaterial、NewPrefab、独立 Texture importer 必须等真实 owner/格式/动作闭合后才启用。

## 5. 任务与事务合同

### 5.1 读取

扫描读取 FS 与 sidecar，不隐式分配 ID，不在 Draw 调用内 IO。服务发布 owned immutable snapshot；
surface 的 string_view/span 只在 snapshot 保活的帧内借用。snapshot 带 project-session epoch 和
catalog revision。选择按 AssetId 保留；目录消失回到最近存在的祖先并清理过期导航记录。

第一版提供显式 Refresh。文件 watcher 不是门槛；后续 watcher 只产生合并后的刷新提示，不直接写
业务状态。大目录采用增量/分页或有界扫描结果，支持取消，不无限增长 UI 队列。

### 5.2 导入及 reimport

```text
Validate request → acquire project/source writer ownership → stage
→ import dependency closure → validate outputs/identity/types
→ publish durable artifact set → commit index revision
→ publish owner-thread catalog/runtime outcome → clean staging
```

1. 输出写入唯一 operation staging，同项目受控目录，不写 active artifact 文件。
2. 记录 root 源、外部 `.bin`/texture 等实际输入依赖、导入器版本、设置、目标平台、schema 版本。
   根 glTF 未变但外部纹理变更，必须使相应任务 stale；缺失依赖不能成功。
3. `.ductmeta`、输出集、索引并不是一次 filesystem rename 可全部原子提交的对象。采用明确的
   发布点与 write-ahead journal；失败前可回滚，提交后可幂等恢复。不能“先删旧文件再试 rename”。
4. 产物定位符不可变，旧 artifact 保留至没有 CPU/GPU/Scene consumer；不以新 bytes 覆盖旧 path。
5. 任务提交前校验 session epoch、source fingerprint、operation generation。项目关闭或输入变化
   后的迟到结果不能修改新项目或覆盖较新结果；worker 不可直接调用 ResourceRegistry/ECS。
6. Editor 与 CLI 使用同一写入互斥/恢复规则。首版可禁止同项目并行 writer，并返回 Busy；禁止只加
   进程内 mutex 后宣称跨进程安全。
7. reimport 的 subasset 匹配以明确映射证明。支持已验证的稳定结构更新；删除、数组重排、重名或
   无法唯一匹配时返回 NeedsRemap，保留旧引用与产物，不擅自按 slot 重用别的材质身份。
8. 支持范围以内的 glTF 外部依赖须复制/定位为完整依赖包，保留正确相对 URI；做不到就明确拒绝该
   导入形式。不能只复制 `.gltf` 后报导入完成。拒绝越界路径、无授权网络 URI 和源目录逃逸。

### 5.3 发布到现有资源系统

新资产可在资源 owner thread、安全帧边界批量验证/注册；重名、类型冲突或某条失败不能发布半套
依赖映射。`.ductmanifest` 只作为现有 Editor/dev 适配，不作为 shipping pack 格式。

已有资源的 reimport 首版允许完成磁盘发布并标记 ReloadRequired，维持显式旧版本，要求正常
保存/重开项目后加载新产物。不要求这一批实现 seamless hot reload；不得静默替换 GPU buffer。
后续 live rebind 必须单独证明 ResourceRef/CPU cache/GPU residency 的版本切换与 retirement。

### 5.4 Move / Rename / Delete

源与 sidecar、DB 路径、受支持的依赖 locator 必须由同一个可恢复事务处理，AssetId 不变。
检查 case-only rename、目标冲突、只读目录、符号链接、路径规范化和 project root containment。

对含外部相对引用的源，只有能保持或重写其受支持 URI 的操作才允许；否则返回具体限制。
物理目录移动不可假设只更新 DB 就足够。未知文件/未知依赖扫描结果不等于“零引用”。

Delete 首先要求完整适用范围的引用检查（已保存资产、打开的 dirty Scene、活跃操作）；仍被引用
或检查不完整时阻止。首版不做 force-delete，不自动 GC artifact，不静默清空 Scene 引用。
删除启用前必须有受控 Trash/Restore 与 journal 恢复；不能用不可恢复 remove 充数。
资产操作事务/撤销与 Scene undo 不是同一个栈；不要把跨磁盘 IO 偷塞进 Scene command 的 Revert。

## 6. 分阶段执行

按依赖顺序实现 AB-1～4，后续步骤消费前序验证过的正式接口。维护者于 2026-09-05 要求
全部完成后统一人工测试；阶段之间不再以 PR 合入或逐项人工测试作为继续执行的前置。
各步骤仍需记录路径、owner、状态转换、负向测试与未实现边界；本任务未授权提交 Git commit。

### AB-1 项目目录与只读 Browser

前置：当前 main 即可；无 Rendering 重构前置。

修改面：`tools/asset_database/**` 的源/产物查询模型，app project-session/coordinator，
`editor_asset_browser_projector.*`、dispatcher 与既有 surface model。保留 UI 家族/布局合同。

顺序：定义源/产物状态与查询 → 接项目 session → 发布 snapshot → 改 Browser projection → 接
Refresh/导航/过滤/选择 → 移除正式路径的独立 Scan 事实源。visual-review fixture 继续隔离。

验收：有 sidecar/无 sidecar/missing/corrupt/duplicate ID/未导入均真实显示；扫描与读取失败可诊断；打开目录不写磁盘；
关闭项目后迟到扫描被丢弃；refresh 后选择稳定；空目录、搜索无结果、只读路径有区分。

#### 当前交付边界

维护者已将执行范围扩展到 SVG 的 NOW（AB-1～4），最后统一人工测试。
维护者随后明确确认本任务的 UI 实现细节由执行者沿用现有风格自行决定，最终统一人工测试。
本次实现 `QueryProjectAssets` → `EditorProjectAssets` → `EditorAssetBrowserCatalog` → 既有 Browser。
后台数据分别表达源、身份、产物状态；查询只读，项目会话拥有取消回收、epoch/revision 与快照。
刷新、选择修复、状态投影、只读源路径和诊断已接到 Browser；首次查询完成前保留目录入口与
查询反馈。AB-1 的新增入口与状态已通过相关自动测试；人工验收统一留到 AB-1～4 交付末尾。

schema 3 不保存最近导入失败和 live binding；AB-1 不推断这些未知状态，也不为此迁移 schema。
最近任务结果由 AB-2 的真实导入 owner 提供，Loaded/ReloadRequired 由资源接纳合同提供。
本次验证记录在相关测试目标中，不能以后台 API 覆盖代替 UI 场景验收。

2026-09-05 本地验证：MSVC + Ninja 构建 `duct_editor` 和以下四个测试目标通过。
使用同一 vcpkg CMake 4.3.2 的 CTest，`--show-only=json-v1` 逐目标核对非零 case，再按
`^目标名(::|$)` 单独执行：asset database 32/32、editor utility pane integration 14/14、
editor product projection 7/7、editor viewport picker 31/31，共 84/84。
真实 `EditorDomainSession` 的目录跨 EndFrame/AbortFrame 存活回归先失败、修复后通过。

`check_include_boundaries.py`、`archmap check --strict`、ArchMap pytest 10/10 与
`git diff --check` 通过；ArchMap outputs 已重新生成。`archmap check --generated` 的内容
比较无 stale 报告，但命令仍因三个生成文件尚未提交而失败；未通过擅自提交来满足该检查。
Editor 链接成功，runtime dependency 扫描仍报告 `HvsiFileTrust.dll` / `PdmUtilities.dll`
未解析警告。本轮没有启动可见 Editor 做人工验收，也没有把自动化产品帧测试当成 GPU/人工证据。

#### 完整 Browser UI 执行合同

复用 [控件目录](../../reference/editor-ui/control-catalog.md) 的 Asset Browser toolbar、命令菜单、
标准 dialog button row 与 Action Semantics；不建立 Browser 专属控件皮肤。

| 产品操作 | 提案 |
|---|---|
| Refresh | Import 旁的安静工具动作；扫描中禁用重复提交，保留当前快照 |
| 状态与诊断 | 中性文字；列表增加 Status，网格名称下方显示；源、任务、产物、绑定状态分别来源于正式 owner |
| Import / Reimport | 复用 owner-window 文件选择器与现有命令菜单；显示真实完成/失败，旧版本仍活跃时显示 ReloadRequired |
| New Folder / Rename / Move | 资产 Rename/Move 仍用命令菜单与标准对话框。文件夹 New Folder / Rename 的现行产品合同见 [工作区 PRD](asset-browser-workspace-prd.md)；批准前实现仍是本文的对话框路径 |
| Trash / Restore | 复用命令菜单和标准确认对话框；引用检查不完整时不可执行 Trash，恢复前检查冲突 |
| 资产到 Scene | 复用现有 Viewport 放置政策；drop 时重新验证项目、会话、资产与当前 Scene；一拖一次命令 |

本合同确定入口与表达方式，持久身份、引用检查、事务和 Scene 命令仍受上述合同约束。
Refresh、状态与诊断已接产品路径并通过相关自动测试；最终人工测试仍待维护者执行。

2026-09-05 写入前置修复验证：`duct_editor`、`duct_asset_importer`、
`duct_test_asset_database`、`duct_test_import_manifest_build` 构建通过；asset database 36/36，
import manifest build 7/7 通过。新增四项回归覆盖已有 temp 文件保留、替换失败保留目标、
新源身份预检失败不写 sidecar、已有源预检失败不扩写 subassets。此处是写入前置修复的历史验证；当前实现进展见下文。

### AB-2 真实导入、产物发布、reimport 状态

前置：AB-1。

修改面：共用 tool importer/database/manifest IO，Editor 任务与动作 dispatch，必要的 resource
批量注册边界。不能修改 renderer 算法、RenderItem 或 RHI。

当前：共享 writer/read session、journal 恢复、内存身份准备、完整输入快照、metaVersion 2
导入记录、不可覆盖的重导入产物与 CLI 共用操作已经实现。Editor Import 对话框、异步 worker、
主线程批量注册、Reimport 右键入口和 ReloadRequired 已接入。2026-09-05 当前数据库/事务
55 项、import/manifest 与文件移动 22 项通过；Editor 接线 28 项通过。
恢复测试覆盖未提交回滚、已提交保留、备份损坏、目录恢复、锁冲突和取消；不声称断电测试通过。
先闭合当前支持的 mesh/material/依赖贴图，不顺便添加 Prefab 或全类型 registry。

验收：文件对话框取消不产生任务；导入成功可定位 AssetId 与完整依赖；失败保留旧集合；外部纹理
变化触发 stale；同源重复导入身份不变；取消/关闭/两 writer/磁盘错误均有证据；reimport 不冒充
实时刷新。损坏 sidecar/子资产重排不能悄悄 mint 或复用错误 ID。

此阶段与 RF-12 共用资产发布设施：RF-12 不得另造 importer/DB。RF-12 的 shipping pack 不反过来
阻塞 AB-2 的合法 Editor/dev import path。

### AB-3 身份保持的文件操作

New Folder 已接 Add 菜单；Rename/Move、Trash/Restore 已接右键菜单 / 标准对话框；空目录使用 journal schema 2，
读 schema 1 恢复记录，case-only rename 记录原始拼写。引用检查覆盖活动及保存 Scene、glTF、
manifest 与 material；未知格式阻止 Trash，恢复冲突保留归档。相关自动化已通过。

前置：AB-2 的事务、锁与恢复已通过故障注入。

按 NewFolder → Rename/Move → 引用检查 → Trash/Restore 顺序启用。每个动作仅在真实消费链
完成时开启 capability。资源容器/子资产只能以合法粒度操作，不把派生产物当可独立移动的源文件。

验收：移动前后保存 Scene 引用不变；case-only rename 不丢文件；任一 IO 失败可恢复；引用无法
证明安全时不删；trash restore 后身份与 Browser 选择正确；处理中任务不会覆写已移动/删除资产。

### AB-4 资产到 Scene 的 authoring 闭环

产品接线完成：DGUI native payload → Viewport drop intent → domain 预检 → SceneEdit 命令。
真实源导入、CPU 资源加载、创建、Undo/Redo、保存/启动重开和过期 session 拒绝测试已通过；
Browser 原生拖放测试验证仅在 release 交付一次。多子网格与缺失 artifact 拒绝测试已通过。
首次资产目录在首帧前接纳；SceneEdit 在帧开始绑定当前文档。人工交互验收待维护者执行。

前置：AB-2；与 AB-3 可分开推进，但同一项目只允许一个资产 writer。

拖放 payload 只携带项目身份/会话与 source/subasset AssetId；drop 时重新验证资产和当前 Scene，
不能信任拖动开始时的陈旧快照。Browser 资产选择不直接改 Scene selection。

复用 `EditorSceneEditCoordinator` / `CreateMeshEntityCommand`。CPU 资源预检通过后一次命令
创建实体；成功后由现有选择 owner 更新 selection。一拖一次 undo，取消无实体，Redo 保持同一
SceneEntityId。材料来自明确资产关系/用户选项；缺失时失败，不私绑默认 PBR/material。

单 mesh+material 模式先闭合；多材质 submesh/Prefab 无正式实例化合同则显式拒绝，不能丢材质
或截成第一个 submesh。投放位置使用既有 Viewport 世界坐标/放置政策，新增交互按 control-catalog
审批，不能由服务层猜一个永久地面规则。

验收：成功放入 → 移动 → Undo/Redo → 保存 → 重开仍正确；错误类型、未导入、丢依赖、跨项目、
删除后 drop、繁忙 Scene 手势均不产生半实体/坏历史；rendering 继续走当前正式 pipeline。

### AB-5 预览后续门槛（不阻塞 AB-1～4）

首版使用类型图标；真实 Texture 2D thumbnail 可独立新增 CPU decode/cache/UI texture 生命周期。
Mesh/Material/Prefab/Environment 的 GPU 预览走未来显式 Preview request 与独立 Preview scene/view，
不向正在编辑的 Scene 注入预览实体，不每张缩略图创建 device/pipeline。

缓存至少区分 AssetId、artifact/dependency revision、preview recipe/renderer version、extent 和
影响结果的 look/color contract；project epoch 校验与 GPU retirement 必须有 owner。
Browser 只接预览结果/状态，不能持有 Forward/private draw 或裸 RHI handle。

## 7. 测试与提交门槛

现有可复用目标：`duct_test_asset_database`、`duct_test_import_manifest_build`、
`duct_test_mesh_import_core`、`duct_test_asset_manifest_json`、`duct_test_manifest_load_and_mount`。
Editor/Scene tests 从对应当前 CMake 目标发现，不在文档里虚构已存在 target。

每一阶段将新场景加入真实目标，并记录 `ctest --show-only=json-v1` 的选择结果。
逐目标核对非零 case，不能用一个大 OR regex 选到任意一组就宣称全部测试存在。
支持 gtest discovery 的 `target::case` 与整目标两种名称；regex 使用 `^目标名(::|$)`。

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --show-only=json-v1
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_asset_database(::|$)"
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

其余必需目标逐一同样执行。AB-4 另做真实 Editor/Vulkan/D3D12 适用路径检查及既有 strict GPU gate；
无 GPU 证据只能标未验证，不能用 mock 等价替代。仅文档修改不表示上述引擎命令已经运行。

必做故障矩阵：写 staging/sidecar/索引前后中断、两 writer、source 改变、迟到任务、重复 UUID、
路径逃逸、Windows case-only rename、损坏依赖、subasset 顺序变化、旧资源仍驻留、undo 后迟到回调。

## 8. 退出与后续接线

AB-1～4 完成后 Browser 主体不依赖未来 GI/Mesh Shader。RF-12 消费已经闭合的资产服务；RF-13
使用已有资源路径演化 PostChain。3D preview 是独立渲染消费者，不并入资产数据库。

每阶段完成时更新 CODEBASE_REALITY/IMPLEMENTATION_STATUS 与受影响模块 doc，不能先改成绿色。
source/schema 改变必须有迁移说明；仅 UI 展示或 Look 参数改变不应触发所有 artifact 重建。

停止条件：第二数据库、路径充当资产身份、Draw 内 IO、按钮假成功、CLI/Editor 两套 importer、
worker 改 live registry、覆盖已加载产物、先删旧 sidecar、未知依赖当无引用、Prefab 占位冒充完成、
为缩略图重写 renderer、未经批准改变 Dock/UI 合同。


## 9. 本次自动化与人工交接（2026-09-05）

AB-1～4 已完成产品接线。首轮人工测试发现 UV、工具栏与拖放表现问题，修复后待人工复验。
首轮 MSVC + Ninja 的 Editor 与 CLI 构建通过；相关自动测试 305 个 CTest 条目通过：数据库/事务 55、import/manifest 22、Editor utility
28、surfaces 142、Scene editing closure 4、Scene ownership 7、viewport picker 31、CLI 13、
importer manifest / textured material / manifest E2E 各 1（集成条目内包含多个断言场景）。
原生拖放测试、真实项目创建/Undo/Redo/保存重开与 missing-source 旧产物注册均有当前证据。

Vulkan 真实 DamagedHelmet import/render/present 1/1 通过（46,356 indices、3 frames）；资源
使用仓库清单 SHA-256 校验过的本地缓存。24 个目标的 strict GPU gate 已通过：72 个 CTest case，strict-no-skips，Vulkan/D3D12 均包含真实模型路径。
首轮门禁记录：`build/debug-msvc-ninja-gpu/gpu-rendering-artifacts/invocations/20260905T075812Z-0cabe31f/`。
依赖边界、archmap strict check / generate、ArchMap pytest 10/10 与 diff whitespace 检查通过。
`archmap check --generated` 因三个生成文件未提交而返回失败，没有 stale 内容报告；本任务未提交。
这不是独立审查，也不是人工视觉验收。进程中断恢复测试不代表断电持久性已验证。

人工测试顺序：
1. 启动 `build/debug-msvc-ninja/editor-app/duct_editor.exe` 并打开测试项目，检查空目录、Refresh、
   搜索、网格/列表、状态与选择保持。
2. Import 一个 glTF/GLB，检查源包完整复制及反馈；Reimport 后应显示 ReloadRequired，重开接纳。
3. New Folder、Rename、Move 后核对同一资产选择及身份；尝试重名目标，应保留输入和原文件。
4. 将单子网格 Mesh 拖到 Scene，检查落点、选择、移动、Undo/Redo、保存和重开。
5. 已被 Scene 引用的源应禁止 Trash；无引用源 Trash 后可 Restore，目标冲突时保持归档。
6. 检查跨项目过期拖放、源/产物缺失、多子网格和关闭期间操作反馈；这些失败不应创建半实体。

后续边界：真实缩略图/3D Preview 为 AB-5；多子网格实例化、Prefab、新材料及独立贴图导入不在
本次合同中。Import 原生对话框归属 Editor 主窗口；浮动窗口下的焦点及标准 modal 外观需人工观察。

### 人工反馈修复

- glTF 导入保持原始 top-left UV；生成缺失切线时转换 Assimp 副切线方向，保留 authored tangent
  handedness。非对称 UV 回归先复现 V=0.2 被写为 0.8，修复后序列化往返与生成切线断言通过。
- 导入配方增加 `+gltf-texcoords-v1` 身份后缀，Reimport 生成新产物，AssetId 保持不变；项目重开
  后接纳新版本。旧项目仅 Refresh 不会修正已经发布的网格字节。
- Import / Refresh 使用同族安静按钮并居中；拖拽使用 Body 字体、限宽省略和主题 Accent 目标框。
- 右键资产提供 Reimport/Rename/Move/Delete/Restore，底部显示反馈与路径；Delete 确认执行引用
  检查及可 Restore 的归档。
- 本轮 307 项相关 CTest 通过：import/manifest 22、mesh import 13、surfaces 143、widgets 101、
  Editor utility 28。UI 原生命中、样式栈恢复、Delete 意图及真实项目操作链均有自动化证据。
  Editor / CLI 已重新构建；依赖边界与 diff whitespace 检查通过。上述不代替人工视觉复验。
- 修复后的 strict GPU gate 24 个目标、72 个 CTest case 全部通过，strict-no-skips；包含 Vulkan /
  D3D12 真实头盔导入渲染。记录为
  `build/debug-msvc-ninja-gpu/gpu-rendering-artifacts/invocations/20260905T090816Z-99664fca/`。

### 目录主区与项目产物复验

主区从同一目录模型投影当前目录的直接子文件夹，网格/列表均先列文件夹，再列资产；点击目录
提交现有导航意图。搜索匹配目录名，类型过滤保留目录导航。标题分别统计目录和资产；底部仅
显示反馈与路径，资产命令由右键菜单提供。

本轮 Editor 构建及 173 项相关 CTest 通过（surfaces 145、Editor utility 28），含两种视图的
空资产目录导航、折叠目录下的子目录投影、原生拖放与右键 Delete。依赖边界和 diff whitespace
检查通过；视觉待人工复验。渲染器和导入器代码本轮未修改，GPU 记录仍为上一轮记录。

DuctTest 项目旧头盔产物的 14,556 个顶点全部满足 artifact V = 1 - source V，索引配方仍为
`gltf-default-v1+source-package-v1`。Editor 退出后使用当前共享 CLI 导入器 Reimport，保留源、
mesh、material 和 texture AssetId；新产物全部顶点 U/V 与源一致（最大误差 0），配方包含
`+gltf-texcoords-v1`。已有场景引用通过原 AssetId 在项目重开时解析新产物。

### 变换读数与目录外观

人工确认头盔 UV 正确。后续视觉修正将 gizmo 实时读数接入 DGUI Body 字体和 TextSecondary
颜色，并恢复调用前的原生字体与样式；网格目录显示文件夹图标与居中名称，长名称中间省略，
常态背景融入主区、悬停高亮。资产预览维持原有表现。

本轮 DGUI 127、surfaces 145，共 272 项 CTest 通过。真实拖动回归在外层 48 px 字体下验证
读数仍使用 Body 字号和主题文字颜色，且调用后恢复外层字号。视觉仍待人工复验。
Editor gizmo 交互与 Undo/取消路径另有 21 项 CTest 通过，本轮合计 293 项。
