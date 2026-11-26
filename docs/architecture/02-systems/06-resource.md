---
id: resource
layer: 4
title: Resource
status: v0
path: engine/resource/
group: runtime
cmake_targets: [duct_resource, duct_mesh_resource_kernel]
depends_on: [core]
depends_on_planned: [ecs, gpu-runtime, serialization]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: implements
  versioned-persistent-format: implements
  components-pure-data: n/a
---

# L4: Resource

## 职责

`duct_resource` 是运行时资源注册、解析和 CPU-side resource storage 模块。它负责把稳定
`AssetId` 映射到 VFS path/type，加载已注册资源，维护运行时 handle/cache，并为上层 Scene/Renderer
提供可解析的 `resource::Ref<T>`。

本文是 Resource 总入口。项目资产身份、导入图、cook/pack、运行时挂载和热重载边界已经拆到 06a-06d，
不要再把所有资产管线细节塞回本文。

反射探针的 `ReflectionProbeData` 是完整快照、CPU 资源和后台发布任务共用的不可变描述符；
像素只持有一份。Resource 实例仍走 Registry 的独立 lease/引用生命周期，不共享 RHI handle，
也不缩短 GPU 退休。`MountAssetManifests` 可整体预检并采用多个独立作者源；kind/slot 在各源内
保持原身份，跨源 AssetId/path 必须唯一。原单 manifest 入口使用同一套实现，持久格式不变。

## 依赖

- `02-core-foundation.md` - `Result<T>`、VFS、hash/type utilities、内存基础。
- `identity-handles.md` - `AssetId`、`resource::Handle<T>`、`resource::Ref<T>` 的持久/运行时边界。
- `06a-asset-identity-database.md` - tool/editor 侧项目资产身份来源。
- `06b-import-graph.md` - import 输出、依赖边、reimport 判定。
- `06c-cook-pack-pipeline.md` - planned cook cache、bundle/pack、平台 profile。
- `06d-runtime-resource-resolution.md` - runtime mount、resolve、hot reload transaction。
- `03d-gpu-upload.md` - CPU resource 到 GPU resource 的上层 glue。

## 当前 v0

当前运行时实现集中在 `engine/resource/`：

| Area | Current contract |
|---|---|
| Identity | `duct::core::AssetId` 是 canonical UUID identity；null/invalid identity 显式报错。 |
| Registry | `AssetRegistry` 保存 `AssetId -> VFS path/typeHash`，并维护 path index 防止不同 `AssetId` 复用同一路径。 |
| Runtime handles | `resource::Handle<T>` 是进程内 generation/index handle，不可序列化。 |
| Persistent refs | `resource::Ref<T>` 只序列化 `AssetId`；`cachedHandle` 是弱运行时缓存。 |
| Resource storage | `resource::Registry` 是 owner-thread v0（无内部同步），会拒绝同路径 loading 中的重入加载，并支持 `Load<T>()`、`RegisterLoaded<T>()`、`FindLoaded<T>()`、`Get<T>()`、`Unload<T>()`。 |
| Resolve | `ResolveRef<T>()`（engine/resource）顺序为 cache validation -> type/path lookup -> weak loaded lookup（`FindLoaded` 借用）-> load fallback（`Load` AddRef）并写 cache；渲染层 `scene_renderer/loaded_resource_resolver.h` 的 `FindLoadedResourceRef<T>()` 是 borrow-only（`FindLoaded`，无 load fallback），scene-renderer/Forward 生产使用。两者所有权语义不同，保留并存，不为接口一致合并。 |
| Resource types | `RawData`、`MeshResource`、`MaterialResource`、`TextureResource`、`EnvironmentResource`、`ReflectionProbeResource`、`IrradianceVolumeResource`。 |
| Manifest consumption | `AssetManifest` v3 records import artifact IDs; runtime validation/mount still consumes `AssetId`/path/typeHash. |
| Manifest type contract | `AssetKindRegistry::ResolveTypeHash()` is the shared stable-kind/typeName contract for runtime mount and offline tools; the registry owns display name, extension, type identity and existing imported-slot identity metadata. |
| Load request | `resource::LoadRequest`、`LoadResourceNow<T>()`、`LoadQueue`（v0，保留、无生产消费者）、`LoadPlan`/`BuildLoadPlan`（保留、有集成测试消费者）。 |
| Tool boundary | `duct_asset_manifest_io`、`duct_asset_database`、`duct_asset_importer` 不属于 shipping runtime dependency。 |

### Asset kind registration

`AssetKindId` owns the persistent manifest `kind` text; it is independent of AssetId and runtime
resource handles. The existing nine IDs remain byte-identical, without a schema migration.
`AssetKindRegistry` owns descriptors and rejects duplicate IDs/invalid metadata at registration.
`RegisterResourceAssetKinds` registers the existing resource kinds; ReflectionProbeResource owns
`RegisterReflectionProbeAssetKind` for `reflection_probe` / `.ductreflection`, displayed as
**Baked Reflection** in asset UI (the Scene component remains Reflection Probe).
`RegisterIrradianceVolumeAssetKind` registers `irradiance_volume` / `.ductirradiance` as
**Baked Irradiance**, without an imported-slot prefix. `DefaultAssetKinds`
composes and freezes these registrations before its first read and exposes only a const catalog.
Explicit compositions freeze their own registry and pass it through manifest parse/write,
validation and mount. Existing callers use the frozen default without an extra startup step.
Unknown IDs return InvalidData, and a mismatched typeName remains an error; no Unknown kind or
closed kind-name/type switch is retained. Imported-slot prefixes describe only the current importer
identity contract (an empty prefix is its root); absent prefixes, including ReflectionProbe, reject
PrepareAsset rather than inventing slot-based identities for future publishers. This is a metadata registry, not a resource loader or
service locator. `ManifestDependencyUsage` keeps its existing material-to-texture contract;
baked source provenance belongs to the reflection resource, not those sampling edges.

`resource::Registry` 的获取/借用/释放合同（R07.1）：`Load<T>()` 命中已加载资源时 AddRef，首次
成功提交也 AddRef；`RegisterLoaded<T>()` AddRef；`FindLoaded<T>()` 只查不增（借用句柄，调用方不
持有引用）；`Get<T>()`/`IsValid<T>()` 不增 refcount。`Unload<T>()` 释放一次引用，refcount 归零
才回收槽位（erase `pathIndex_`、`++generation`、归还 `freeList_`、`--loadedCount_`）。
`GetLoadedCount()` 是"活槽数"而非引用总数，不能用它不增长证明引用平衡；配对语义以
`tests/unit/resource/test_resource_registry.cpp` 的 `RegistryUnloadDecRefThenDestroy` 为参照。
`Handle<T>` = {index, generation}，stale 判定为越界、generation 不符、槽空或类型/状态不符。路径经
`NormalizeResourcePath()` 规范化：反斜杠→正斜杠、折叠重复斜杠、去尾斜杠、拒绝 `..` traversal。

未消费设施裁定（R07.4）：`LoadPlan`/`BuildLoadPlan` 保留——有真实集成消费者
`tests/integration/asset_to_frame/test_asset_to_frame_e2e.cpp`（batch 排序与环检测语义），并对应
下方 Planned Work 的 async load。`LoadQueue` 保留——v0、当前无 engine/editor/runtime 生产消费者、
接线属 planned；引用内存专题 MEM-07（`docs/plans/memory-observation-plan.md`）与
industrialization-gap IG-026 的已知缺口，不接进产品、不删除。

放置引用合同（R09.5）：`PrepareMeshPlacement` 与 `DomainSession::PlaceAsset` 通过
`editor-app/app/product/editor_resource_lease.h` 的 move-only `ResourceLease`
持有加载引用。会话内同一 runtime handle 只保留一条引用；重复 `Load` 命中已持有 handle 时立刻
`Unload` 多余引用。放置引用由 `DomainSession::Impl::placementLease` 持有，随会话/工作台关闭
（`Impl` 析构，与 editorBox 释放并列）和进程退出成对释放；`PrepareMeshPlacement` 早退与
`PlaceMesh` 失败会释放本次已 AddRef 的引用。
放置从已发布的目录快照定位目标，在共享读会话内只复核目标源包指纹、清单依赖和对应的数据库记录。
工作线程读取并解析唯一贴图路径，主线程按槽位首次出现顺序注册资源与取得引用；任何依赖错误
均在提交场景命令前返回。
场景引用合同：`DocumentController` 另持一份 `ResourceLease`。调用方把场景世界传给
`AcquireSceneResources`：启动时传会话持有的 world，打开场景时传与 `OpenScene` 相同的
`engine.sceneWorld`。它加载该场景 `MeshRenderer` 引用的 mesh、material 和材质贴图。单个资源加载失败记诊断并继续，不让打开场景失败。新引用先持有，再替换上一份场景
lease，因此场景之间共享的资源不会掉到 0。`DocumentController` 析构（会话结束）释放场景引用。
编辑中新增的放置和撤销引用仍由 `placementLease` 持有。`ResourceLease` 记下每个引用的 AssetId；
`ReloadAssets` 先加载当前路径上的新 handle，再卸载旧 handle。`DomainSession::BeginFrame` 在 snapshot
revision 含有换绑 id 时刷新放置 lease 和场景 lease。`Registry::GetUnloadedCount()` 是 Unload 销毁资源的
累计次数，GPU 常驻层用它跳过没有卸载的帧。渲染继续只借用 `FindLoadedResourceRef`。
`GetLoadedCount()` 是活槽数而不是引用总数，只能用于相对基线的槽位回落观察（例如会话关闭后），
不能当引用计数或泄漏判据。`ResolveRef` 的 load-fallback 仍 AddRef 且 engine 内没有产品 release
owner，其合同是调用方负责配对 `Unload`；单元测试已为每条 fallback 引用补上对称 `Unload`。
见总计划 R09.5。

`.ductreflection` uses DRFL v2 only: 108-byte little-endian fixed header, with the shared texture
format storage ID at byte 104 (2 = RGBA16F, 11 = BC6H UF16); the preceding volume, identity,
provenance lengths and pixel byte count retain their fields. Face-major full mip layout derives
from that format. CPU/in-memory progressive snapshots use RGBA16F, final GPU-encoded publications
use BC6H. DRFL1 fails with SchemaVersionMismatch and an explicit regeneration message; no old
reader or converter is retained.

`.ductirradiance` uses DIRV v3, with a 100-byte little-endian header: magic/version at 0/4,
volume SceneEntityId at 8/16, world AABB min/max at 24/36, axis counts at 48/52/56,
Dmax (meters) at 60, source Scene AssetId at 64/72, revision length/source-asset count at 80/84,
and irradiance/geometry/probe-data byte counts at 88/92/96. Payload order is revision text, source
AssetIds, irradiance atlas, geometry atlas, probe data. RGBA16F irradiance has alpha fixed to 1.
The RG16F geometry atlas covers `(Nx+2, Ny+2, Nz+2)` sky samples, including one outer cell on
every side. Each 16x24 tile contains 16x16 normalized distance moments and two side-by-side 8x8
visibility tiles for roughness (0, 1/3) and (2/3, 1). Visibility is derived from geometric sky hits, not
radiance. Each square tile has a folded octahedral border. One RGBA16F probe-data texel per geometry
slot stores relocation in meters (xyz) and binary validity (w); interior samples are shared with E.
The irradiance layout uses `ceil(sqrt(probeCount))` columns, while geometry uses
`ceil(sqrt(1.5*skySampleCount))`; both include unused slots. Irradiance tiles remain 8x8.
There are no mips or compression fields. Counts are x-major; each axis has
max(1, ceil(extent/spacing)) probes at cell centers and must total at most 32768. Actual spacing
is extent/count; Dmax equals 1.5 times that cell diagonal. The loader validates
header lengths, grid and atlas sizes before copying payload, then finite FP16 values, binary
validity, energy alpha and geometry channels in [0,1]. v1/v2 and other unsupported versions require
regeneration, without migration. Immutable
`IrradianceVolumeData` shares one immutable `IrradianceVolumeContent`: its description owns the
atlases, and `contentIdentity` caches SHA-256 of the canonical DIRV bytes. The validated loader and
GPU export create this version once. Resource registration, Editor snapshots and publication workers
share it through `GetData()`; input comparison neither copies atlas vectors nor serializes them again.
The writer and identity use the same metadata encoding; identity streams the three payload spans
without a payload-sized temporary. Registration and the default LoadQueue loader are present. GPU residency uploads all three textures in one
transaction; GI publication uses the same lighting package and adoption path as reflection data.

`.ductlightmap`（`surface_lightmap`，`duct.resource.LightmapResource`）写 DLM0 v2，
读取 v1 和 v2，在 `DefaultAssetKinds` 与 `LoadQueue` 注册。v2 固定小端头为 56 B：

| 偏移 | 字段 |
| --- | --- |
| 0 / 4 | DLM0 魔数 `0x304D4C44` / 版本 `2`（各 u32） |
| 8 | 源场景 AssetId（16 B） |
| 24 / 28 | 单层 width / height（各 u32） |
| 32 / 36 / 40 / 44 | 页数 / surface 数 / inputRevision 字节数 / 依赖数（各 u32） |
| 48 | 像素字节数（u64），严格等于 `16 × width × height × pageCount` |

负载依次为 inputRevision、排序后的依赖 AssetId（16 B/项）、按实体排序的 surface
（80 B/项：三个 ID、起始页、X/Y 网格尺寸、保留零、FP32 UV 矩形），再按每页 L0、L1
排列线性 RGBA16F。读取拒绝坏版本、错误文件长度、重复实体、重叠独占页段与非有限
FP16；通过 VFS 文件和有界行块校验及上传，不分配整文件。v1 的上下半页原样解码为第
0 页的 L0、L1，不重排像素、不迁移磁盘，旧格式限制只在 v1 解码器使用。

发布包将 scene 级 recipe `<SceneStem>_Lighting/Surface Lightmap <SceneAssetId>.ductbake`、
sidecar、`.duct/artifacts/<ArtifactId>/lightmap.ductlightmap` 和 `.duct/assets.json` 放入
同一个写事务，可与探针产物同批发布。挂载以 `/@lightmap-atlas/<ArtifactId>` 复用 Atlas，
仅接受当前仍为 Static 且 mesh/ArtifactId 一致的接收者，并保活其精确 mesh artifact。
最后一个挂载对象（包括 World 克隆共享的对象）释放引用；须在 Registry owner 线程释放，
并且早于 Registry 销毁。Editor 和 Runtime 加载场景材质后，使用同一引擎入口核对 DLM0 的输入修订与全部接收者；
只有全部匹配才挂载。独立 Runtime 通过 dev manifest 解析相同资源；若场景实际环境与烘焙不同
（例如只在 Editor 使用预览天空），也按过期处理。

当前 `.ductmesh`、`.ductmat`、`.ducttex`、`.ductenv`、`.ductreflection`、`.ductirradiance`、`.ductlightmap` 是已实现的资源格式；
`.ductmesh` 当前 runtime 格式是 DMSH v3 / mesh schema 3，承载 `MeshSchemaVersion::Current` 的 versioned
`MeshAsset` / `MeshResource` 合同：显式 vertex stream layout、attribute layout、UInt32
triangle-list index layout、submesh metadata、LOD group、bounds、optional cluster/meshlet metadata，
以及 skinned/morph/deformer readiness metadata（skeleton id、joint/weight stream descriptor、
bind pose reference、morph/deformer stream metadata、previous/current pose ownership）。Runtime
loader 只接受 v3；旧 DMSH v1/v2 明确拒绝并要求重新导入，无迁移或 runtime 双读入口。
小端主机整块读取 StaticPBR 顶点和索引；流 0 的字节视图与类型化顶点共用存储。解码和 Cooked
构造入口验证完成的不可变网格，放置、写出和上传复用该保证；手动构造仍须验证。GPU residency key、resident bytes、descriptor slots、allocator handles
和 retirement policy 不属于 `.ductmesh` 持久合同。
StaticPBR 使用统一 72 字节顶点：position/normal/UV0/tangent/UV1/linear RGBA COLOR_0，
offset 依次为 0/12/24/32/48/56。切线和颜色以四个连续 float 存储，避免 math::float4 的 SIMD 对齐填充。
缺失 UV1 填 0、缺失颜色填白色；COLOR_0 的 vec3 alpha 补 1，normalized 整数解码为 float。
88 字节头独立保存整体 AABB，各 MeshSubmeshDesc 保存其索引所引用顶点的局部 AABB。
整体显式 bounds 的 roundtrip 保留，不用第一个 submesh bounds 代替整体 bounds。

`.ducttex` 当前记录 CPU-side `TextureResource` 数据，格式范围包含
`R8G8B8A8_UNorm/SRGB`、`R16G16B16A16_SFloat`、`R16G16_SFloat`，以及
BC1/BC3/BC7 的 UNorm/sRGB、BC5 UNorm、BC6H UF16。
DTEX v3 的 28 字节头显式保存 format 与 mipCount，payload 按 mip-major 紧密排列；层尺寸逐级
floor-halving，最小 1×1。每层按格式推导存储布局：未压缩为 texel，BC 为 4×4 block，BC1 每块
8 B，其余 BC 每块 16 B；1×1/2×2 尾 mip 仍至少一块。`TextureFormatBlockLayout` 与 RHI
共享 core 的块布局计算；不持久化可冲突的 BPP/块宽副本。GetData 返回完整链，GetMipData 返回单层。
GetBytesPerPixel 对 BC 返回 0，存储字节计算应使用块布局。旧 v1/v2 明确拒绝并提示重新导入/生成。
BC 资产驻留前按实际格式核对 sampled、linear filter、cube 能力；缺能力返回格式/用途/资产诊断，
不全局禁止设备启动，不自动解压或换格式。运行时仅支持 BC 采样/拷贝，不支持 BC render target。
材质导入在语义 mip 生成后使用工具侧 `duct_texture_codec` 编码 BC7 sRGB / BC5 / BC7 UNorm；
engine/resource 不调用编码器，也不依赖该工具模块。法线是否重建 Z 由实际驻留格式 BC5 决定，
经既有材质 UBO 传给 Forward，而不是由纹理路径或材质槽名猜测。缩略图在 editor-app 后台任务
用同一 codec 解码为线性 RGBA，再使用原面积缩放和 sRGB 缓存。
导入工具生成完整 mip 链：面积 box，sRGB RGB 在线性空间滤波，normal 重新归一化；
Runtime 资源格式只保存层数据，不在加载时生成 mip。`.ductenv` 当前为 **DENV v2**：
每个段各自保存格式，environment / prefilter 支持 RGBA16F 或 BC6H UF16，irradiance 保持
RGBA16F。cube 为 face-major，每面完整 mip chain，顺序 `+X, -X, +Y, -Y, +Z, -Z`。
布局由 `TextureFormatBlockLayout` 推导，BC6H 的 1×1 / 2×2 尾层各占一块；不保存 BPP 副本。

64 B little-endian 头：magic、version、flags、envSize、envMipCount、irradianceSize、
prefilterSize、prefilterMipCount、maxPrefilterLod(float)、envBytes、irradianceBytes、
prefilterBytes、reserved、envFormat、irradianceFormat、prefilterFormat，之后顺序写三个 blob。
flags/reserved 必须为 0。格式字段复用 DTEX 稳定存储 tag（RGBA16F=2，BC6H UF16=11），
由 `TextureFormatStorageId/TextureFormatFromStorageId` 统一映射，不持久化 C++ enum ordinal。
loader 只读 v2；v1 / 其他版本返回 SchemaVersionMismatch 并要求重新生成，不提供旧 reader
或转换器。损坏布局返回明确 Result，不创建默认环境。

`resources/engine/kiara_1_dawn.ductenv` 从 Poly Haven Kiara 1 Dawn **4K** HDRI 生成。
`duct_asset_importer --import-environment <input.hdr> --output <output.ductenv>` 一步完成导入。
工具侧现有 stb/stbi_loadf 读取 HDR；render-assets 的 C++ CPU shared jobs 完成像素中心
双线性等距柱状图转 cube、2×2 box mip、带 π 的 cosine/Hammersley irradiance 与 GGX 预过滤。
固定参数为 env 1024/11 mip、irradiance 32/128 样本、prefilter 256/9 mip/64 样本。
随后 importer 按 face/mip 调统一 codec，将 env/prefilter 全链编码 BC6H UF16，irradiance
保持 FP16，验证完整资源后原子替换输出。该离线模式不需要 project，不写项目索引。
engine 不依赖 stb HDR 解码或工具侧 codec，也不在 runtime 解压回退。
同一命令根据最终文件写 meta：源与输出 hash、分段格式、卷积参数和实际 encoder profile；
已有 meta 的源许可/URL 仅在 HDR 摘要相同时保留。只有最终 kiara 和 meta 普通 Git 入库，
HDR、验证用 FP16 和局部 bake 保持本地。编辑器 project-level HDR 导入 UI 仍未实现。
`resources/engine/brdf_lut.ducttex` 由 `tools/generate_brdf_lut.py` 生成 256×256
`R16G16_SFloat` split-sum GGX LUT，并写出 metadata sidecar 记录工具版本、参数和输出 hash。
`resources/engine/scene_preview*.duct*` 是 checked-in preview sample 资源，由 Application
作为 built-in assets 注册；forward runtime 不再在运行时写临时 mesh/texture/material。
`AssetManifest` 是 import 输出清单，不是项目资产数据库，也不是最终 pack/bundle manifest。

### Material resource contract (RF-06)

`.ductmat` 当前 runtime 格式是 DMAT format v5 / schema 3（360 字节，五槽逐槽采样引用），承载
`MaterialSchemaVersion::Current` + `MaterialModelId::StandardPBR`。
五个 MaterialTextureBinding 各保存纹理 AssetId、wrapU/V、mag/min filter、UV offset/rotation/scale
与 texCoord。省略过滤设置时默认 LinearMipmapLinear，显式 glTF 设置保留。
UV0/UV1 逐槽选择在 shader 中先于该槽 UV transform 生效；COLOR_0 乘 baseColor RGB 和 alpha。
glTF 由工具私有 cgltf 解析，源材质索引与 primitive 绑定保留；扩展 texCoord 优先于普通选择。
texCoord >= 2 沿 sidecar 通道明确 warning，并在输出材质中回退为 UV0，不再警告已支持的 UV1 或扩展覆盖。
Runtime
`resource::Traits<MaterialResource>::LoadFromBytes()` 只接受当前格式；旧 DMAT 产物必须重新导入或经 cook 工具生成当前格式，不能作为 runtime 双读兼容层继续加载。

`MaterialResource` 的持久合同只包含 schema/model、参数块、texture asset refs、alpha/double-sided
声明和 texture set schema；不得写入 RHI handles、bindless slots、descriptor slots 或其它 runtime
residency state。当前 StandardPBR 声明 base color、normal、metallic-roughness、emissive、occlusion 五类
texture slot。渲染侧 color-space policy 与 explicit fallback resource 由 `duct_render_assets` 的
`render_assets/material` owner 承接。Forward pipeline 通过 `ValidateStandardPBRMaterial`
支持 opaque、mask、blend 的单面和双面 StandardPBR；未知 model/alpha 在 Forward
prepare 阶段显式失败。emissiveFactor 保存有限非负浮点数，允许大于 1；occlusionStrength 为 [0,1]，
AO 使用 R 通道，仅调制间接光。Residency 只拒绝无法 backing 的 GPU layout，不执行 Forward 支持政策。

## Runtime/Tooling Boundary

| Boundary | Runtime side | Tool/editor side |
|---|---|---|
| Asset identity | 消费已存在的 `AssetId` | 分配、迁移、修复 source/artifact identity |
| File discovery | 从 mounted manifest/bundle 注册表解析 | 扫描 source tree、import outputs、settings |
| Heavy parsers | 不链接 Assimp/JSON/importer database | 可以链接 Assimp、nlohmann-json、asset database |
| Cook/pack | 只消费已 cook/mounted 数据 | 决定 cook cache、bundle layout、platform profile |
| Hot reload | 事务式替换或保留旧资源 | 触发 reimport/re-cook，报告编辑器状态 |

## Split Documents

| Doc | Owns |
|---|---|
| `06a-asset-identity-database.md` | Source `AssetId`, import/cook `ArtifactId`, asset DB fields, move/delete/migration rules. |
| `06b-import-graph.md` | Source hash, import settings, output artifacts, dependency graph, reimport invalidation. |
| `06c-cook-pack-pipeline.md` | Deterministic cook cache, platform profile, bundle manifest, interrupted run recovery. |
| `06d-runtime-resource-resolution.md` | Mount semantics, load request lifecycle, hot reload transaction, runtime error policy. |
| `03d-gpu-upload.md` | Mesh/texture/material CPU resource upload glue into GPU-side handles. |
| `identity-handles.md` | Which values can be serialized and which are runtime-only. |

## Public Contract Rules

1. Runtime `resource::Handle<T>` and RHI handles are never persistent identity.
2. `resource::Ref<T>` may be serialized only through its `AssetId`; cached handle state is ignored.
3. Runtime loading failures return explicit `Result<T>` errors. Core runtime must not silently substitute default assets.
4. Editor/debug fallback resources must be chosen by editor/debug layers, not hidden inside `duct_resource`.
5. `resource::Registry` 在 v0 中是单线程归属，live Registry 不可直接借给 worker。编辑器缩略图准备使用 worker-local Registry 和独立 VFS，完成后移动解码值；主线程用 `RegisterLoaded<T>()` 接纳，或在 Ready cache hit 上取得引用。取消 / 过期结果不接纳，shutdown 在销毁 owner 前等待工作结束；这不改变通用 `LoadQueue` 的状态或承诺流式加载。
6. Import/cook tool targets cannot be public dependencies of shipping runtime targets.
7. `.ductmanifest` v3 can register current import outputs and carry `ArtifactId`, but runtime
   registry/mount semantics remain `AssetId`/path/typeHash and cannot stand in for the project asset database.
8. Manifest kind/typeName validation and type-hash resolution must go through the public
   `AssetKindRegistry::ResolveTypeHash()` API; tools must not include resource `internal/` headers.
9. Bundle/cook formats must be versioned before they become persistent project or shipping artifacts.

## Planned Work

- Promote source asset identity from tool-side artifact database to project-owned asset database.
- Replace dev manifest mounting with cook/pack bundle mounting for shipping runtime.
- Add async load ownership, cancellation, dependency plan execution, and residency policy.
- Add hot reload transactions: failed reload keeps old resource alive and reports the failure.
- Add resource memory/residency stats after GPU memory and descriptor ownership are implemented.

## 设计决策

| 决策 | 理由 |
|---|---|
| Runtime resource remains separate from import/cook tools | Prevents Assimp/JSON/importer dependencies from leaking into runtime. |
| `AssetId` is the only persistent resource identity in v0 | Path/name/runtime handles break move/rename and serialization stability. |
| `resource::Ref<T>` caches weak runtime handles | Lets scene/component data stay persistent while avoiding repeated registry lookups. |
| GPU upload is separate glue | Keeps `duct_resource` independent from rendering while still enabling asset-to-frame paths. |
| Current doc is an index | The pipeline is too broad for one doc; split docs keep agent handoff readable. |

## 被依赖

- `03d-gpu-upload.md` - consumes CPU `MeshResource`/future CPU resources for GPU upload.
- `03c-rendering-scene.md` - resolves mesh/material/texture references for draw preparation.
- `05-scene-world.md` and `scene-identity-prefab.md` - scene and prefab data persist resource references.
- `25-save-system.md` - saves persistent `AssetId`/versioned data, not runtime handles.
- `11-editor.md`, `29-tools-cli.md` - editor/tooling invoke import/cook/project database flows.
