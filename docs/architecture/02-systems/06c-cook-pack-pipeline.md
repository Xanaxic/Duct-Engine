---
id: cook-pack-pipeline
layer: 4
title: Cook Pack Pipeline
status: planned
group: tooling
cmake_targets: []
depends_on: [core, resource, asset-identity-database, import-graph]
depends_on_planned: [gpu-resource-bridge, serialization]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: implements
  versioned-persistent-format: implements
  components-pure-data: n/a
---

# Cook Pack Pipeline

## 职责

定义从 import artifacts 到平台运行时数据、bundle 和 mount manifest 的离线管线。
Cook/Pack 只在 editor/CLI/CI 工具链运行，shipping runtime 只加载已 cook/pack 的结果。

## Current v0

- 当前仓库没有 `duct-cook` 或 pack/bundle target。
- `.ductmesh`、`.ductmaterial`、`.ducttexture` 是 import/dev 输出，可被 v0 runtime 通过 VFS
  加载。
- `.ductmanifest` v3 可被 tool/dev 便利函数读取并 mount 到 `AssetRegistry`；它记录
  `ArtifactId`，但 runtime mount 仍只注册 `AssetId -> path/typeHash`。
- 当前没有 cook cache、platform profile、bundle manifest、pack index、deterministic cook gate、
  或 interrupted run recovery 数据库。

## Cook Inputs

Planned cook 输入：

- Project asset database source `AssetId`。
- Import Graph 输出 artifact 和依赖边。
- Platform profile：OS、GPU family、texture compression、shader target、endianness/alignment。
- Cook settings：quality、LOD、compression、streaming、debug symbol policy。
- Tool versions：importer/cooker/shader compiler/schema versions。

## Cook Outputs

| 输出 | 说明 |
|---|---|
| Cook artifact | 平台优化后的 resource payload，拥有 artifact identity |
| Cook cache record | 输入 hash、settings hash、tool version、输出 hash、diagnostics |
| Pack manifest | bundle 内 `AssetId -> chunk/offset/type/dependencies` 映射 |
| Bundle/chunk | shipping runtime 可 mount 的二进制包 |

Cook 输出必须 deterministic：同一输入、profile、settings 和工具版本产生相同 payload hash。

## Interrupted Run Recovery

Cook/Pack 写入必须 transactional：

1. 先写入临时 artifact/chunk。
2. 校验 hash、size、manifest 内部引用。
3. 原子发布 manifest 或 bundle index。
4. 失败时保留旧 published 输出，并清理临时文件。

Runtime 不得观察半写入 bundle。Editor/dev watch 模式也必须通过 transaction 发布可见结果。

## Pack and Mount Semantics

Pack manifest 是 runtime-facing 数据结构，区别于 `.ductmanifest`：

- 描述 bundle、chunk、offset、size、compression、resource type、dependency table。
- 允许 runtime mount 后通过 source `AssetId` 或 resolved runtime artifact entry 定位 payload。
- 不包含 importer-only 源路径、Assimp metadata、JSON-only tool diagnostics。
- 必须有格式版本、兼容范围和完整性校验。

## Runtime/Tooling Boundary

- Cook/Pack 可以链接 importer/database/JSON/compression/shader compiler 等 tool 依赖。
- Runtime bundle loader 只依赖 core/resource/VFS 和必要的 runtime decompression。
- Runtime 不链接 `duct_asset_importer`、`duct_asset_database`、`duct_asset_manifest_io`、
  Assimp 或 nlohmann-json 来加载 shipping assets。
- RF-00 rendering schema lock：runtime 不允许隐式兼容旧 material、mesh、shader 或 cook schema。
  旧 schema 只能由显式 migration/import/cook 工具升级并写出当前版本 payload；runtime loader 遇到
  未支持版本必须返回可诊断错误，不得双读、猜字段、回退默认 shader/material/mesh 或把 import/dev
  输出当作 shipping compatibility layer。

## Anti-Shortcut Constraints

- 不得把 `.ductmanifest` 宣称为 pack manifest。
- 不得把 import/dev sidecar 直接定义为最终 shipping bundle contract。
- 不得用 mtime-only 增量 cook 作为长期缓存键。
- 不得让 failed cook 覆盖上一次可用 runtime artifact。
- 不得让 runtime 为历史 rendering schema 保留 silent compatibility；migration/cook 是唯一升级路径。
