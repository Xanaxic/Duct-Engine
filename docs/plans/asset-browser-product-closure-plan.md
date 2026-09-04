# Asset Browser 产品闭环执行计划

> Status: active staged execution plan；当前入口 AB-1。
> Baseline: `main @ 80faeb6845f6cf4deee0902aab6baedbc3890140`。
> 本文件定义目标合同与分批验收，不表示这些能力已经完成。
> Authority: [ADR-0004](../adr/0004-asset-publication-and-render-resolution-boundaries.md)。
> 配套：[Rendering 执行入口](render-stack-architecture-convergence-plan.md)；
> [架构图](../reference/rendering/duct-asset-browser-architecture.svg)。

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
| `editor-app/app/product/projection/editor_asset_browser_projector.*` | `EditorProjectContentCatalog::Scan` 扫文件，行选择使用 string key | 改为项目服务的只读投影，不能把此 key 当持久 AssetId |
| `editor_asset_browser_intent_dispatcher.cpp` | Import/Create 分支目前只检查 capability，未执行 IO | 开启按钮前必须接真实服务命令及结果，禁止返回假成功 |
| `tools/asset_database/asset_database.h` | `.ductmeta` + DB schema 3 + import artifact 记录已存在 | 复用身份，不重造 UUID/第二数据库 |
| `asset_database.cpp::ValidateEntries` | 每条记录要求有效 artifact/profile/output | 源目录与产物记录分层，支持未导入/失败/missing，不伪造空产物 |
| `asset_database.cpp::WriteFileBytes` | 固定 `.tmp`；rename 失败后删除目标再试 | 写入功能前先完成安全替换、互斥和故障恢复 |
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

一次只执行一个阶段；下一阶段只消费已合入的正式接口。每阶段 PR 交付：路径、owner、状态转换、
负向测试、旧路径清理、人工场景证据与未实现边界。

### AB-1 项目目录与只读 Browser

前置：当前 main 即可；无 Rendering 重构前置。

修改面：`tools/asset_database/**` 的源/产物查询模型，app project-session/coordinator，
`editor_asset_browser_projector.*`、dispatcher 与既有 surface model。保留 UI 家族/布局合同。

顺序：定义源/产物状态与查询 → 接项目 session → 发布 snapshot → 改 Browser projection → 接
Refresh/导航/过滤/选择 → 移除正式路径的独立 Scan 事实源。visual-review fixture 继续隔离。

验收：有 sidecar/无 sidecar/missing/corrupt/duplicate ID/未导入/失败均真实显示；打开目录不写磁盘；
关闭项目后迟到扫描被丢弃；refresh 后选择稳定；空目录、搜索无结果、只读路径有区分。

### AB-2 真实导入、产物发布、reimport 状态

前置：AB-1。

修改面：共用 tool importer/database/manifest IO，Editor 任务与动作 dispatch，必要的 resource
批量注册边界。不能修改 renderer 算法、RenderItem 或 RHI。

先修 sidecar/索引安全替换和 writer ownership，再将现有 CLI 导入核心变成 Editor/CLI 共用操作。
先闭合当前支持的 mesh/material/依赖贴图，不顺便添加 Prefab 或全类型 registry。

验收：文件对话框取消不产生任务；导入成功可定位 AssetId 与完整依赖；失败保留旧集合；外部纹理
变化触发 stale；同源重复导入身份不变；取消/关闭/两 writer/磁盘错误均有证据；reimport 不冒充
实时刷新。损坏 sidecar/子资产重排不能悄悄 mint 或复用错误 ID。

此阶段与 RF-12 共用资产发布设施：RF-12 不得另造 importer/DB。RF-12 的 shipping pack 不反过来
阻塞 AB-2 的合法 Editor/dev import path。

### AB-3 身份保持的文件操作

前置：AB-2 的事务、锁与恢复已通过故障注入。

按 NewFolder → Rename/Move → 引用检查 → Trash/Restore 顺序启用。每个动作仅在真实消费链
完成时开启 capability。资源容器/子资产只能以合法粒度操作，不把派生产物当可独立移动的源文件。

验收：移动前后保存 Scene 引用不变；case-only rename 不丢文件；任一 IO 失败可恢复；引用无法
证明安全时不删；trash restore 后身份与 Browser 选择正确；处理中任务不会覆写已移动/删除资产。

### AB-4 资产到 Scene 的 authoring 闭环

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
