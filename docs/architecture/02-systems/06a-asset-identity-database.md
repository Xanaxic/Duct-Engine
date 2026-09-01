---
id: asset-identity-database
layer: 4
title: Asset Identity Database
status: v0
path: tools/asset_database/
group: tooling
cmake_targets: []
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
- 源身份保存在 `<source>.ductmeta`：`metaVersion: 1`、source `assetId`、可持久引用
  subasset `AssetId` 表和 CRC32 checksum。源文件与 `.ductmeta` 一起移动/改名时，
  `AssetId` 不变。
- 数据库固定保存为 `<project>/.duct/assets.json`。JSON schemaVersion 为 `3`，资产路径
  相对项目根保存，不写机器绝对路径。
  schema 3 记录 `assetId/sourcePath/kind/slot/subassetKey/typeName/latestOutputPath` 以及
  `artifactId/sourceContentHash/importerProfile/platform/format`。旧 schema 明确报错，不双读。
- `latestOutputPath` 是 mutable metadata，不参与任何 source 或 artifact identity key。
- 当前支持的 kind 范围跟 `.ductmanifest` v3 一致：mesh、material、
  albedo_texture、normal_texture、metallic_roughness_texture、emissive_texture。
- `duct_resource::AssetRegistry` 是运行时注册表，只保存 `AssetId -> VFS path/typeHash`；
  它不是项目数据库，不负责扫描源文件、分配 GUID、迁移或 cook 决策。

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
| Runtime `ResourceHandle<T>` | `ResourceRegistry` | 进程内、generation/index 有效期 | 否 |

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
