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

定义项目级资产身份的来源、落盘格式和边界。当前 v0 只为 import 生成工件分配稳定
`AssetId`；planned 合同会把 source asset identity 提升为项目数据库的一等概念。
运行时只消费已注册的 `AssetId` 到 VFS path/type 的映射。

## Current v0

- `duct_asset_database` 是离线工具侧数据库，当前由 `duct_asset_importer --asset-db`
  使用；它保存 import 输出工件身份，不是完整 source asset database。
- 数据库 JSON schemaVersion 为 `1`，路径相对数据库文件目录保存，不写机器绝对路径。
- 当前身份键为 `(sourcePath, kind, slot, latestOutputPath)`，命中时复用原 artifact
  `AssetId`；新组合分配新的 UUID v4 `AssetId`。
- 当前支持的 kind 范围跟 `.ductmanifest` v2 一致：mesh、material、albedo_texture。
- `duct_resource::AssetRegistry` 是运行时注册表，只保存 `AssetId -> VFS path/typeHash`；
  它不是项目数据库，不负责扫描源文件、分配 GUID、迁移或 cook 决策。

## Planned Contract

完整项目数据库将成为 editor/import/cook 工具共享的 project-owned 文件，推荐路径为：

```text
<project>/.duct/assets.ductassets
```

数据库必须记录：

| 字段 | 语义 |
|---|---|
| `assetId` | 项目稳定源资产身份，使用 canonical UUID |
| `sourcePath` | 项目相对源路径，可随 move/rename 迁移 |
| `assetKind` | 源资产或子资产种类 |
| `importSettingsId` | 导入设置身份或版本 |
| `artifactIds` | 最近一次 import/cook 生成的 artifact 身份集合 |
| `state` | active、moved、deleted、missing、conflict |

## Source Asset vs Artifact Identity

| 身份 | 所属 | 生命周期 | 可持久引用 |
|---|---|---|---|
| Source `AssetId` | 项目数据库 | 随源资产保留，move/rename 不变 | 是 |
| Artifact `AssetId` | import/cook 输出 | 随输出格式、平台 profile、settings、内容 hash 变化 | 只限 manifest/bundle 内部 |
| Runtime `ResourceHandle<T>` | `ResourceRegistry` | 进程内、generation/index 有效期 | 否 |

组件、场景、prefab、save 和 editor 选择状态最终必须引用 source `AssetId` 或专用持久
ID，不得引用 artifact 文件名、VFS path、record index 或 runtime handle。v0 import/dev
sidecar 可以在 manifest 内引用 artifact `AssetId`，但不得把它升级成 authored scene/save
的长期身份合同。

## Move/Delete/Migration Rules

- Move/rename 由 editor/tool transaction 更新 `sourcePath`，保留 source `AssetId`。
- 删除源文件不自动删除身份；记录为 `deleted` 或 `missing`，等待 editor 确认清理引用。
- 不同源资产不得合并到同一个 source `AssetId`，除非执行显式迁移并写入迁移记录。
- 数据库 schema 升级必须有版本号、迁移路径和失败回滚策略。

## Runtime/Tooling Boundary

- Runtime 可挂载 manifest/bundle 注册表，但不得链接 `duct_asset_database`。
- Importer/database/JSON/Assimp 属于 tool/editor/dev 链路，不进入 shipping runtime。
- `.ductmanifest` 是导入输出清单，不是项目数据库，也不是 pack/bundle manifest。

## Anti-Shortcut Constraints

- 不得用路径 hash、文件名 hash、导入输出名或 VFS path 生成项目稳定 `AssetId`。
- 不得把 `ResourceHandle<T>`、RHI handle、entity handle 或测试映射写入持久资产引用。
- 不得把 `.ductmanifest` 当成项目资产数据库的替代品。
