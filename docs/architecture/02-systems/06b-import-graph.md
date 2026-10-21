---
id: import-graph
layer: 4
title: Import Graph
status: v0
path: tools/asset_importer/
group: tooling
cmake_targets: []
depends_on: [core, resource, asset-identity-database, texture-codec, job-system]
depends_on_planned: [serialization]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: implements
  versioned-persistent-format: implements
  components-pure-data: n/a
---

# Import Graph

## 职责

定义源资产、导入设置、生成工件和依赖边之间的离线图模型。Import Graph 用于决定
reimport、cook 输入、编辑器预览和诊断，不是运行时加载图。

## Current v0

- `duct_asset_importer` 支持 `.gltf` / `.glb` mesh import。
- 离线环境模式 `--import-environment <input.hdr> --output <output.ductenv>` 用已有 stb 读取
  Radiance HDR，经 render-assets 的 CPU shared jobs 完成 cube、cosine irradiance 和 GGX 卷积，
  再由统一 codec 按 face/mip 编码 env/prefilter 为 BC6H，保留 FP16 irradiance，写出 DENV2 与 meta。
  该模式不登记项目资产、不新增 UI，也不另建 executable；不再使用 Python 环境生成器。
  完整资源验证/编码/序列化成功后才原子替换输出；meta 包含源/输出摘要、参数和实际 encoder profile。
  CLI 固定参数：env 1024/11 mip、irradiance 32/128 samples、prefilter 256/9 mip/64 samples。
- glTF/GLB 只经 importer-private cgltf 1.15（MIT，vcpkg 固定基线）解析；Assimp 的非 glTF
  直接 API `ImportMeshAssimp` 保留并拒绝 glTF/GLB；OBJ 由现有导入测试覆盖，其他格式不作额外产品支持承诺。
  它仅供直接工具调用，编辑器与项目导入仍只接收 glTF/GLB，不新增格式或后端开关。
- glTF material slot 等于源 `materials[]` 下标；primitive 的 material 引用直接绑定该槽，
  不按遍历顺序重编号，也不依赖材质名。额外的默认槽位于源材质数组末尾。
  `KHR_texture_transform.texCoord` 覆盖普通 textureInfo.texCoord；offset/rotation/scale 直接读取源值。
- 导入输出 `.ductmesh`，并可生成 `.ductmat`、`.ducttex` sidecar。
- 材质先生成完整语义 mip，再经 `duct_texture_codec` 编码：BaseColor/Emissive 为 BC7 sRGB，
  Normal 为 BC5 UNorm，MetallicRoughness/Occlusion 为 BC7 UNorm；同一材质的共享 ORM 共用资产，
  一次导入内按源 glTF/profile、image URI（或 embedded image index）、目标格式、法线像素/mip 处理复用解码、mip 和编码。
  跨材质仍分别登记 AssetId、subasset key、依赖和文件；不合并身份，Sampler/UV 绑定仍归各材质。
  顶层任一尺寸非 4 倍数则保持 DTEX3 RGBA8，每个输出一条带尺寸的 warning。
  BC5 输入包括 mip0 先归一化 XYZ，存 XY；负 Z 和 XY 超单位圆的源 texel 只统计警告，不拒绝。
  RGBA8 例外保持原始顶层数据和原有 mip 语义。导入 profile 同时包含格式/mip 规则与
  `texture_codec::kEncoderProfile` 的 encoder 版本、CPU 质量、参数和线程策略。
- 编码先冻结本次 mip 输入，按 image/mip 交给调用方的 shared JobSystem，等待全部任务结束再
  序列化并进入已有 WriteSession；不在 SDK 内开 OpenMP。编辑器传现有项目 jobs，CLI 拥有一份
  Duct jobs；未提供 jobs 的直接工具调用仍可串行执行。源像素只由本次导入持有，不借用 world/registry。
- `<source>.ductmeta` 为 source asset/subasset 提供稳定 `AssetId`；`<project>/.duct/assets.json`
  schema 3 是可重建索引，并记录最近一次 import 的 `ArtifactId`、有效源 SHA-256、
  importer profile、platform、format 和 latest output path。
- mesh、material、texture 产物统一登记完整捕获源包的 sourceContentHash。任一源包输入变化都使
  整包产物过期；显式重新导入后更新 ArtifactId，贴图缩略图 key 随之失效。已有项目需重新导入，
  不做身份迁移，不改变 AssetId 或 schema 版本。
- `.ductmeta` 的 `attachedFiles` 记录实际源包中的附属输入归属；外部多文件导入先进入当前
  Content 目录下的同名源文件夹（不含扩展名），目录已存在则 AlreadyExists；Content 内导入
  不复制，单文件导入不加目录。登记附属随源的文件事务移动、删除和恢复，不作为独立资产。
- `.ductmanifest` v3 记录本次导入产生的 assets、artifactId、typeName、relative path、
  kind、slot，以及当前 material -> albedo/normal/metallic_roughness/emissive/occlusion texture role
  dependencies。
- occlusion 进入 StandardPBR 材质与依赖图；transmission 尚不实现，沿 sidecar warning 通道明确报告。
- 多文件输出有 preflight、`.tmp`、backup/finalize/cleanup 语义， predictable failure 不应留下
  已知 partial sidecar。

## Planned Graph Model

Import Graph 节点：

| 节点 | 说明 |
|---|---|
| SourceAsset | 项目源文件或 editor-authored asset |
| ImportSettings | importer 版本、用户设置、platform-independent 选项 |
| ImportedArtifact | `.ductmesh`、`.ductmat`、`.ducttex` 等中间产物 |
| ExternalDependency | 源文件引用的纹理、shader、skeleton、include、embedded data |

Import Graph 边：

| 边 | 说明 |
|---|---|
| source -> settings | 哪组设置生成输出 |
| source -> external dependency | glTF/FBX/material/shader include 等源依赖 |
| source/settings -> artifact | 导入输出及其 artifact identity |
| artifact -> artifact | material -> texture、mesh -> material 等导入后依赖 |

## Change Detection

每次 import 必须比较：

- source content hash，而不是只依赖 mtime。
- importer/schema version。
- import settings hash。
- external dependency hash。
- 上一次 artifact manifest 和输出完整性。

当源文件 moved/renamed 时，源文件旁 `.ductmeta` 随文件移动，project database 迁移
`sourcePath` 并保留 source `AssetId`。
当源文件 missing/deleted 时，graph 保留旧身份和依赖记录，直到 editor/tool transaction 明确清理。

## Manifest Role

`.ductmanifest` 的职责仅限 import-output metadata：

- 描述一次导入输出的 artifact set。
- 允许 dev/editor 工具把输出注册进 `AssetRegistry` 做预览或测试。
- 记录有限的 artifact dependency 供后续 cook/pack 消费。

它不是：

- 项目资产数据库。
- runtime shipping bundle manifest。
- 完整 import graph 数据库。
- stable source identity 的唯一来源。

## Runtime/Tooling Boundary

- Import Graph 由 editor/import/cook 工具维护。
- Runtime 不解析源格式，不运行 Assimp，不读项目数据库，不执行 reimport。
- Runtime 可以消费 cook 后 pack manifest 或 dev-only mounted import manifest。

## Anti-Shortcut Constraints

- 不得把当前 v0 material texture role dependencies 称为完整 import graph。
- 不得用 artifact path 或 sidecar 文件名代替 source asset identity。
- 不得在 runtime public contract 中泄漏 importer-only metadata。
