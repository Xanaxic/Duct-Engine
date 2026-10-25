---
id: asset-identity-database
layer: 4
title: Asset Identity Database
status: v0
path: tools/asset_database/
group: tooling
cmake_targets: [duct_asset_database]
depends_on: [core, resource]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: implements
  versioned-persistent-format: implements
  components-pure-data: n/a
---

# Asset Identity Database

## 职责

定义项目级资产身份的来源、落盘格式和边界。当前 v0 已把 source/project 身份与
import/cook 产物身份分离：`AssetId` 来自源文件旁 `.ductmeta` sidecar，`ArtifactId`
由源内容 SHA-256、importer profile、subasset key、platform/format 等结构化输入确定性派生。
运行时仍只消费已注册的 `AssetId` 到 VFS path/type 的映射。

## Current Contract

- `duct_asset_database` 是项目所属的离线可重建索引。`duct_asset_importer --project`
  先加载 `.ductproj`，再从项目根推导唯一数据库路径；身份权威不在 DB 铸造。
- 源身份保存在 `<source>.ductmeta`：`metaVersion: 3`、source `assetId`、可持久引用
  subasset `AssetId` 表和 CRC32 checksum。源文件与 `.ductmeta` 一起移动/改名时，
  `AssetId` 不变。
- `.ductscene` 是原生作者源。保存进 Content 时登记 `SourceMeta{assetId, subassets = {},
  imported = nullopt}` sidecar（例如 `Main.ductscene.ductmeta`），不写入 cook 产物、不新增
  `assets.json` 字段。`imported` 为空表示有身份、无导入。查询按扩展名把原生源分类出来，
  产物状态对其不适用；查询本身仍不分配 AssetId。未登记的 `.ductscene` 仍可显示，下一次保存
  才写入 sidecar。Trash / Restore 与导入源共用 `.duct/trash/<AssetId>/`。
- 数据库固定保存为 `<project>/.duct/assets.json`。JSON schemaVersion 为 `3`，资产路径
  相对项目根保存，不写机器绝对路径。
  schema 3 记录 `assetId/sourcePath/kind/slot/subassetKey/typeName/latestOutputPath` 以及
  `artifactId/sourceContentHash/importerProfile/platform/format`。旧 schema 明确报错，不双读。
- `latestOutputPath` 是 mutable metadata，不参与任何 source 或 artifact identity key。
- `kind`由资源模块冻结的`AssetKindRegistry`解析，数据库与manifest共用稳定ID和类型校验；
  原JSON文本逐字保留，不把运行时枚举数值写入磁盘。显示名/扩展名和子资产前缀来自描述符；
  mesh仍用源根AssetId，material/albedo/normal/metallic_roughness/emissive/occlusion的既有
  `prefix:slot`身份键不变。没有导入槽策略的种类仍不能走PrepareAsset，未知ID明确报错。
- ReflectionProbe的`reflection_probe`/`.ductreflection`通过`PrepareDerivedAsset`使用作者预先确定的
  `.ductbake.ductmeta`根AssetId，不分配import slot、不从路径/内容派生AssetId。
  recipe schema 1保存源Scene AssetId、probe SceneEntityId；最终提交补SourceRevision、cube尺寸、
  sample数与依赖AssetId/已发布版本locator。源/目标身份和Scene的已发布reflection引用分开；
  目标只在内存准备，recipe/sidecar 随完整产物最终事务一次写入；取消提交前工作不留下占位资产。
  准备和发布均不改 Scene，关联结果是明确作者命令。
- `lighting_bake_package`在tools负责recipe编解码及WriteSession。最终完整stage的所有probe、
  recipe/sidecar、DRFL和索引在同一事务中发布；产品先校验来源，通过 ProjectAssets 的共享 jobs 写任务提交，再由 owner 采用目录。
  每次写入有独立 operation receipt，记录提交结果、预期 ArtifactId/locator 和采用 revision；
  烘焙以整批产物为采用单元，目录/query/runtime mount 失败是终态，不能用已注册代替本次采用。
  最终完整 FP16 结果先经 render_runtime 的 GPU Quality 编码，commit 前取消或过期不发布。
  后台任务只持有不可变 BC6H 像素与已解析来源；不读取 Registry/world，也不冻结作者编辑。
  recipe 的读写共用 1 MiB 字节预算；发布在提交前拒绝超限，保留先前完整包。
  引用扫描复用 recipe 的 schema/身份/来源依赖解析，源 Scene 与 sourceAssets 都参与删除引用检查；
  `.ductbake` 不是无引用叶子，也不阻塞无关资产的 path-only 移动。
  新产物采用 `.duct/artifacts/<ArtifactId>/reflection.ductreflection` 分组布局。
  缓存清理也识别已有的 `<ArtifactId>.ductreflection` 平铺文件，同时遵守索引、in-use ID/path、
  未提交 journal 的保护，不搬移仍在使用的产物；removedDirectoryCount 仍只计删除的目录。
  `.ductbake`有派生产物，不按`.ductscene`的NotApplicable处理；其profile
  `duct.reflection-bake.v2.gpu-bc6h-quality`以规范recipe字节SHA-256作为sourceContentHash，
  `importerProfile=duct.reflection-bake.v2.gpu-bc6h-quality`、`platform=portable`、`format=DRFL:2`共同派生ArtifactId。目录的Current校验
  证明recipe包未变；源Scene的内存SourceRevision及依赖版本仍由产品bake owner校验，不能用目录revision代替。
  源Scene/依赖属于reflection provenance，不扩ManifestDependencyUsage。
- `WriteSession`、ProjectAssets的准备/原子提交/恢复和Asset Browser继续消费同一数据库/manifest；
  不新增发布owner或第二套种类表。Browser从描述符取显示名/扩展名，原Static Mesh/Material/Texture
  分类与过滤不变。
- `duct_resource::AssetRegistry` 是运行时注册表，只保存 `AssetId -> VFS path/typeHash`；
  它不是项目数据库，不负责扫描源文件、分配 GUID、迁移或 cook 决策。

## Read-only catalog

`QueryAssets` 读取项目 Content 文件、项目 sidecar 与固定位置 schema 3 索引，输出拥有
数据的目录与源/子资产记录。查询不写 sidecar、索引或目录，不分配 AssetId。项目 `.git` 和
`.duct` 内部目录不作源扫描；其他项目位置的 sidecar 参与身份冲突检查，Browser 只投影 Content。
源存在性、身份状态、产物记录/文件状态分别表达。损坏索引保留源目录并报告 diagnostic，产物
状态为 Unknown；无索引为 Unrecorded；Recorded 只表示已记录产物文件存在，不证明 Loaded、
输入未变化、依赖完整或 import 成功历史。schema 3 没有最近失败任务或 live binding 信息。
原生作者源（当前为 `.ductscene`）的产物状态为 NotApplicable：有 sidecar 时 identity 为
Valid，无 sidecar 时为 Untracked，查询都不把它们算成 Unrecorded / 未导入。

查询支持 cooperative cancellation，默认最多检查 100000 个文件系统条目及 100000 条资产记录；
索引读取限制 64 MiB，单个 sidecar 限制 1 MiB；导入输入指纹校验默认最多读取 1 GiB。超限、
目录枚举失败与路径越界显式失败，不返回冒充完整目录的截断结果。目录/metadata 链接被拒绝；
源文件和 sidecar 的读取故障保留诊断。查询持有项目只读锁；首次 writer 出现会使未加锁的初始
观察失效。待恢复的 journal 阻止查询。项目会话在后台请求恢复，再重新查询；查询本身始终不写。
metadata 中有导入记录时，查询在字节预算内重新校验输入 SHA-256，分别报告 Current、Changed、
Missing、Unreadable；超出查询指纹预算的剩余输入保持 Unknown，并带
“verification deferred / exceeds query byte budget”诊断，目录与身份行仍完整返回。

Writer 与批量文件操作通过 `IdentityIndex` 一次扫描项目 sidecar，再按 AssetId
查找重复身份；`ValidateIdentity` 仍可供单次调用，每次会独立扫描。

Writer 失败码统一从 `Result<T>::Err` / `Error(code, message, subsystem)` 构造（R08.1 后不再有
`WriteError`/`FileError`/`PathError` 等同形 helper）——路径/符号链接
`InvalidPath`，平台 inspect/read/remove `PlatformFailure`，超限与持久 payload `InvalidData`，
目标/身份碰撞 `AlreadyExists`，缺失 `FileNotFound`，身份或 metadata 竞态 `InvalidState`。
不要按「文件事务一律 InvalidState」写恢复或 UI 分支。

## Project publication

`PrepareAsset` 只准备内存中的身份与索引变更；`WriteSession` 持有跨进程独占锁，
一次发布源文件、sidecar、不可覆盖的产物、manifest 和最后的索引。assets.json schemaVersion 为 `3`；
journal schemaVersion 为 `4`，记录提交集合、前后摘要及字节数、显式新建目录、relocation
`{source, destination, identity}` 以及可选 `intermediate` / `previousPathSpelling`。
这两套版本号是独立的持久化契约。恢复仍读取 journal schema 1–3，沿用其 512 MiB 单文件边界。
未提交事务恢复前验证整个恢复集合，外部文件冲突保留日志并报错；
已提交事务仅回收日志与操作目录。暂存目录保留刷盘后的 `before` 备份；发布直接使用
内存中的更新字节，不再写无人读取的 `after` 副本。journal 保留 `afterHash`，用于恢复时
确认目标仍属于该事务的前后状态。默认单文件 512 MiB、前后字节合计 2 GiB；
`WriteSession::Begin(root, maxFileBytes)` 可显式扩大生产者的单文件预算，合计预算为其四倍
（不超过 uint64 可表达范围）。schema 4 恢复按记录的前后字节数读取，不受下一 writer 的
准入预算限制。摘要、备份和恢复使用有界流式缓冲；恢复复制在原子替换前再次确认备份摘要，
已经处于 before 状态的普通文件不再重写，case-only 文件仍恢复原拼写。
备份、journal 和最终目标均使用原子写及替换前数据刷新。
当前自动测试证明进程中断恢复，不代表已验证断电持久性。

Trash 归档位于 `.duct/trash/<SourceAssetId>/`，`record.json` schema 1 保存原始项目相对路径、
源包输入 SHA-256 与 metadata SHA-256；package 保存完整输入和 sidecar。文件夹删除把子树内每个
已登记源写入同一套 per-AssetId 归档，一次 write session 提交后再去掉空的 Content 目录。Trash 保留索引与产物，
Restore 校验归档、身份和目标冲突后原子恢复。源及 sidecar 的移动更新索引 locator，保留所有
source/subasset AssetId；跨目录移动在目标保持完整包的相对布局，登记在 `attachedFiles` 中的
附属文件随源移动或删除。未登记的依赖仍在目标复制、原件保留。恢复还原完整归档包和归属。
编辑器移动/删除前检查实际移除集合；其他 glTF 仍引用登记附属时拒绝操作，不能遗留断开的 URI。
未知引用不能视为无引用；引用检查覆盖打开的 Scene 快照、保存的 Scene、glTF URI、manifest
与 material。Scene Undo 栈不承担文件事务回滚。

Rebuildable import cache lives under `.duct/artifacts/` (and `.duct/thumbnails/` when that
directory exists). `PurgeRebuildableProjectCache` removes unreferenced directories in those
regions only. It keeps last-good `latestOutputPath` locators from `assets.json`, optional in-use
`ArtifactId`s and paths, uncommitted recovery journals, `.duct/transactions/**`, Trash archives,
source files, and `.ductmeta`. It does not rewrite or delete `assets.json`.

### Source metadata migration

metaVersion 3 在身份表和可为空的 imported（导入 profile、输入 SHA-256、材料槽指纹）之外，
保存顶层 `attachedFiles` 数组：源父目录内、由实际源包捕获确定的规范化相对路径，不含根源
和生成产物。catalog 不输出这些附属路径的独立资产行，内容、搜索和左树共用这一结果。
CRC32 覆盖规范化完整 payload。读取 metaVersion 1/2 使用对应版本 checksum，附属数组明确
为空，不根据旧指纹或目录猜测所有权；不迁移旧平铺项目。下一次显式成功写入升级到 3，
保留全部 AssetId；成功导入才登记捕获的附属输入。仅浏览不迁移。已具有子资产但
没有匹配记录的源，重导入返回 NeedsRemap，不根据当前位置悄悄复用身份。

## Storage

```text
<project>/.duct/assets.json
```

Editor、import 和 cook 工具必须共享这一个项目所属位置，不得接受任意外部数据库文件路径。
数据库后续扩展需要覆盖：

| 字段 | 语义 |
|---|---|
| `assetId` | 项目稳定源资产身份，使用 canonical UUID |
| `sourcePath` | 项目相对源路径，可随 move/rename 迁移 |
| `assetKind` | 源资产或子资产种类 |
| `importSettingsId` | 导入设置身份或版本 |
| `artifactIds` | 最近一次 import/cook 生成的 `ArtifactId` 集合 |
| `state` | active、moved、deleted、missing、conflict |

## Source Asset vs Artifact Identity

| 身份 | 所属 | 生命周期 | 可持久引用 |
|---|---|---|---|
| Source `AssetId` | `.ductmeta` + 项目数据库索引 | 随源资产保留，move/rename 不变 | 是 |
| `ArtifactId` | import/cook 输出 | 随输出格式、platform/profile/settings/source hash 变化 | 只限 manifest/bundle 内部 |
| Runtime `ResourceHandle<T>` | `resource::Registry` | 进程内、generation/index 有效期 | 否 |

组件、场景、prefab、save 和 editor 选择状态最终必须引用 source `AssetId` 或专用持久
ID，不得引用 artifact 文件名、VFS path、record index、`ArtifactId` 或 runtime handle。v0
import/dev manifest 可以记录 `ArtifactId`，但它是 import/cook artifact identity，不能升级成
authored scene/save 的长期身份合同。

## Move/Delete/Migration Rules

- Move/rename 时源文件与 `.ductmeta` 一起移动；tool/editor transaction 更新 DB `sourcePath`，
  保留 source `AssetId`。
- 删除源文件不自动删除身份；记录为 `deleted` 或 `missing`，等待 editor 确认清理引用。
- 不同源资产不得合并到同一个 source `AssetId`，除非执行显式迁移并写入迁移记录。
- 数据库 schema 升级必须有版本号、迁移路径和失败回滚策略。
- Rendering material/mesh/shader/cook schema upgrade follows the same rule: old schema is migrated by
  explicit editor/CLI/import/cook tools, not by runtime silent compatibility or hidden fallback.

## Runtime/Tooling Boundary

- Runtime 可挂载 manifest/bundle 注册表，但不得链接 `duct_asset_database`。
- Importer/database/JSON/Assimp 属于 tool/editor/dev 链路，不进入 shipping runtime。
- `.ductmanifest` 是导入输出清单，不是项目数据库，也不是 pack/bundle manifest。
- Editor 消费路径的现行 owner 以
  [`duct-asset-browser-architecture.svg`](../../reference/rendering/duct-asset-browser-architecture.svg)
  为准；capability 粒度不在本模块收口。
- Runtime loader encountering unsupported rendering asset schema must fail visibly with version
  diagnostics; it must not guess missing fields, synthesize default assets, or dual-read old material,
  mesh, shader, or cook layouts.

## Anti-Shortcut Constraints

- 不得用路径 hash、文件名 hash、导入输出名或 VFS path 生成项目稳定 `AssetId`。
- 不得用输出 artifact bytes、输出 path 或平台宏生成 `ArtifactId`；当前 importer 使用有效源
  SHA-256、默认 `gltf-default-v1` profile 和固定 PC platform `"pc"`。mesh/material 使用根
  glTF/GLB 内容 hash；外部 texture sidecar 使用被引用贴图文件的内容 hash，GLB embedded
  texture sidecar 使用嵌入 payload 的原始内容 hash。
- 不得把 `ResourceHandle<T>`、RHI handle、entity handle 或测试映射写入持久资产引用。
- 不得把 `.ductmanifest` 当成项目资产数据库的替代品。


## Baked lighting packages

`lighting_bake_package` owns the common `.ductbake` recipe/sidecar/artifact/index transaction for
Baked Reflection and Baked Irradiance. Reflection recipe schema/identity remains unchanged;
a volume recipe identifies kind `irradiance_volume`, source Scene and `volumeId`, with published
revision, grid counts and source dependencies. Inspection validates either schema before exposing
references. Output identity includes the corresponding profile and DIRV:3 or DRFL:2 format; blobs
use the existing `.duct/artifacts/<ArtifactId>/` cache layout. Preparation is in-memory only.
ProjectAssets runs publication through its existing shared write job and adopts the exact receipt
artifacts before linking the results. Neither published-file existence nor an older registration
counts as completion.
