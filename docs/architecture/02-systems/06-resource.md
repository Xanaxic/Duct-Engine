# L4: Resource Management

## 职责

管理引擎中所有非代码资产（纹理、模型、音频、Shader 等）的全生命周期：导入 → 处理 → 存储 → 加载 → 卸载 → 缓存。同时负责资源之间的依赖关系追踪、跨资源引用管理、热重载、内存流式加载、资源生命周期与垃圾回收、以及资源系统的运行时调试与统计。

## 依赖

- `02-core-foundation.md` — File I/O（VFS）、Memory、Job System、Logging
- `03b-gpu-resource-bridge.md` — GPU 资源（纹理、Mesh、Material）的实际创建
- `03a-rendering-rhi.md` — RHI 层 Buffer/Texture 创建
- `04-ecs.md` — 资源引用通过 Handle 存于 Component
- `05-infrastructure/error-policy.md` — `Result<T>` 错误处理合约、错误码定义

---

## 核心概念：Asset Pipeline

```
  源文件 (.fbx .png .gltf .wav)
        │
   [Import]  读取源文件 → 引擎中间格式 (.ductasset)
        │
   [Cook]    平台优化 → 运行时格式 (.ductbundle)
        │
   [Runtime]  资源加载、缓存、卸载
```

---

## 资产管线阶段

资产管线分为三个阶段，每个阶段有明确的执行环境和职责边界。**Import 和 Cook 属于离线工具链，不在引擎运行时执行。运行时只消费 .ductbundle。**

### Stage 1 — Import（离线，Editor/CLI 工具）

- **执行环境**：Editor 或 CLI 工具，**不在运行时执行**
- **职责**：将源格式转换为引擎中间格式（`.ductasset`）
- **输入**：源文件（FBX, PNG, WAV, GLTF 等）
- **输出**：`.ductasset` 文件（引擎中间格式，保留人类可读元数据 + 二进制数据）
- **使用的库**：Assimp, stb_image, dr_wav, cgltf 等

| 源格式 | 中间格式 | 导入库 |
|--------|---------|--------|
| `.fbx` / `.gltf` / `.obj` | `.ductmesh` | assimp / cgltf |
| `.png` / `.jpg` / `.hdr` | `.ducttexture` | stb_image |
| `.wav` / `.ogg` / `.mp3` | `.ductaudio` | miniaudio / stb_vorbis |
| `.glsl` / `.hlsl` | `.ductshader` | shaderc / DXC |

**设计要点**：Editor 需要快速预览而不必执行完整 Cook。`.ductasset` 保留元数据供 Editor 检查和修改。

#### Import 阶段的依赖发现

Import 阶段不仅转换格式，还负责**发现和记录资源间的依赖关系**：

```
Import 流程（以 FBX 为例）:
  1. 解析 FBX 文件 → 提取所有子资源
     - 几何数据（Mesh）
     - 材质引用（Material slot name → 后续需映射到 GUID）
     - 骨骼/蒙皮数据（Skeleton + Skin）
     - 动画片段（Animation clip）
     - 嵌入纹理引用（Embedded texture → 提取并导入为独立纹理）
  2. 为每个子资源生成 GUID
  3. 记录子资源间的引用关系到 .ductasset 元数据：
     Mesh → Material slot → Texture GUID（后续在 Cook 阶段解析）
     Skeleton ↔ Animation（双向引用标记）
  4. 写入 .ductasset：Header + 元数据（JSON）+ 二进制 Blob

Import 阶段不解析材质到纹理的最终映射——
只记录材质名称和嵌入纹理的 GUID，具体映射在 Cook 阶段完成。
```

### Stage 2 — Cook（离线，构建工具）

- **执行环境**：CLI 构建工具，**不在运行时执行**
- **职责**：将 `.ductasset` 转换为优化的运行时格式（`.ductbundle`）
- **输入**：`.ductasset` 文件
- **输出**：`.ductbundle` 文件（二进制、压缩、GPU-ready）
- **使用的库**：zstd 压缩、GPU 特定优化工具

| 资源类型 | Cook 处理 |
|---------|----------|
| Texture | BC1-BC7 压缩、Mipmap 生成、Cube/2D Array 打包 |
| Mesh | 顶点去重、索引优化（顶点缓存优化）、Quantization（FP32→FP16）、Meshlet 生成、生成 AABB/Sphere |
| Shader | 变体编译（所有 define 组合）→ SPIR-V 字节码 |
| Audio | 转码为引擎运行时格式（可选压缩）、关键帧动画压缩 |

**设计要点**：`.ductbundle` 是单一二进制 Blob，支持内存映射（mmap），GPU-ready，运行时无需解析开销。

#### Cook 阶段的依赖解析

Cook 阶段完成所有资源引用的最终解析：

```
Cook 流程:
  1. 读取 .ductasset 元数据
  2. 解析所有资源引用：
     - 材质名称 → 查找 Asset Registry → 获取 Texture GUID
     - Shader 引用 → 查找 Shader GUID → 验证变体组合
     - Prefab 引用 → 递归解析子资源 GUID
  3. 构建依赖表（Dependency Table），嵌入 .ductbundle：
     - 每个资源的依赖 GUID 列表
     - 依赖类型（Hard / Soft）
  4. 平台优化：
     - GPU 格式转换（纹理 BCn、网格顶点布局）
     - SPIR-V 编译
     - 数据压缩（zstd，纹理 BCn 不二次压缩）
  5. 写入 .ductbundle：Header + Dependency Table + Resource Table + Resource Blobs
```

### Stage 3 — Runtime（运行时，Engine）

- **执行环境**：引擎进程（`duct_runtime` / `duct_editor`）
- **职责**：加载 `.ductbundle` 文件，管理资源生命周期
- **核心组件**：`ResourceHandle<T>`、`AssetRegistry`、`ResourceRegistry`、异步加载系统
- **功能**：
  - 通过 VFS 加载 `.ductbundle` 文件
  - 异步加载 + GPU 资源创建（通过 GPU Resource Bridge）
  - 引用计数、缓存、热重载检测
  - 显式错误返回（加载失败时返回 `Err`，不自动回退；编辑器层可选 `UnwrapOr` 回退）

> **注意**：Import 和 Cook 属于离线工具链，不在引擎运行时执行。运行时只消费 .ductbundle。离线工具链的详细设计见 [待创建] tools/asset-pipeline.md。

> **当前 v0 实现状态（2026-05-13）：** `duct_core` 提供 `Guid`/`AssetId`（128-bit 资源身份，含 canonical UUID parse/format、v4 生成和 `AssetIdHash`）。`duct_resource` 已实现：`ResourceHandle<T>`（运行时 handle）、`ResourceRef<T>`（持久 AssetId + 缓存 handle，`cachedHandle` 为弱运行时缓存不持有强引用）、`ResourceRegistry`（VFS 路径加载、`RegisterLoaded<T>` 程序化注册、`FindLoaded<T>` 弱查找不增引用计数）、`ResourceBase`、`ResourceTraits<T>`、`RawData`、`MeshResource`（含 `.ductmesh` v0 二进制读写：`WriteMeshToBytes()` / `LoadFromBytes()`，32-byte header + 顶点/索引/submesh 数据 + 尾部 AABB，端到端 roundtrip 已验证）、`MaterialResource`（含 `MaterialTextureSlots`，通过 `ResourceRef<TextureResource>` 引用纹理）、`AssetRegistry` v0（`AssetId`→path/typeHash 映射含 `GetRegisteredTypeHash`，同时维护 path→`AssetId` 索引用于拒绝不同 AssetId 复用同一 VFS path，不做自动 Resolve/Load）、`TextureResource`（CPU 侧 byte storage + format enum，RGBA8 UNorm/SRGB）、`ResolveRef<T>` 自由函数（声明于 `resource_ref_resolve.h`，解析流程：缓存优先 → `FindLoaded` → `Load` 回退）。`AssetManifest` v2（含 `ManifestEntry`/`ManifestDependency`，使用 `ManifestAssetKind`/`ManifestDependencyUsage` 强类型枚举）提供运行时 manifest 数据模型；JSON 外部表示使用 canonical UUID 字符串，不接受旧 32-hex imported-output ID。`ValidateAssetManifest()` 验证结构并用 AssetId 索引解析依赖，`RegisterManifestAssets()` 将 manifest 条目批量注册到 `AssetRegistry` 并拼接 VFS root。**Manifest 消费 API（v0）：** `MountAssetManifest()` 消费已解析的 `AssetManifest` 进行结构化注册，支持 `ManifestMountDesc`（`virtualRoot` + `allowIdempotent` 控制）和 `ManifestMountResult`（含 `ManifestMountedAsset`/`ManifestMountedDependency` 汇总）；`ResourceLoadRequest` 结构化加载请求（`For<T>()` / `FromMountedAsset()` 工厂），`LoadResourceNow<T>()` 同步加载函数通过 `AssetRegistry` 解析并调用 `ResourceRegistry::Load<T>()`，请求形态兼容未来 async `QueueLoad`。**工具侧：** `duct_asset_database` 是离线工具侧项目资产数据库，按项目相对 `(sourcePath, kind, slot, outputPath)` 为生成工件分配并复用稳定 AssetId，数据库内不写入机器绝对路径；`LoadAndMountManifest()`（`duct_asset_manifest_io`）是 editor/tool/dev 专用 VFS+JSON 全管线便利函数，自动读取、解析、推导 virtualRoot 并调用 `MountAssetManifest()`；runtime 不链接 `duct_asset_manifest_io` 或 `duct_asset_database`。`duct_gpu_upload` 新增（Layer L2b 胶水，CPU 资源→GPU Buffer 上传：`GpuMeshBuffers`、`ValidateMeshForUpload`、`UploadMeshBuffers`、`DestroyMeshBuffers`）。**离线工具链：** `duct_asset_importer`（Assimp 后端，`.gltf`/`.glb` whitelist，`ImportMesh()` → `MeshResource` → `WriteMeshToBytes()` → `.ductmesh`）要求 `--asset-db`，已增加 importer-only material slot metadata、structured warnings、vertex/index caps、Draco preflight rejection、scene source reporting、`--force` CLI overwrite handling，以及自动输出 `.ductmanifest` v2（JSON 格式，记录本次导入产生的所有资源 AssetId/typeName/相对路径/dependencies；JSON 的 kind/usage 仍保持字符串）。`duct_asset_manifest_io` 和 `duct_asset_database` 依赖 `nlohmann-json`（PRIVATE）。`.ductmesh` runtime binary layout remains unchanged. Assimp / nlohmann-json 仅限离线工具使用，不链接运行时。

---

### 资源标识：GUID

每个资源用 128-bit UUID 标识，**与文件路径解耦**。

```
AssetID = UUID("550e8400-e29b-41d4-a716-446655440000")
```

**为什么不用路径**：
- 路径变化时引用不失效
- 支持重命名/移动
- 多项目共享时无冲突

**路径映射**：
```
AssetRegistry:
  UUID → (sourcePath, cookedPath, metadata)
```

---

### Resource Handle

```
template<typename T>
ResourceHandle<T> {
    uint32 index;
    uint32 generation;
}

// 使用
ResourceHandle<Texture> brickTexture = resources.Load<Texture>("brick_albedo");
```

**特性**：
- 类型安全（`Handle<Texture>` 和 `Handle<Mesh>` 不可混淆）
- 引用计数：内部追踪，资源无引用时自动卸载
- Debug 名称：`brick_albedo`（方便识别）
- 显式错误：`Get<T>(handle)` 返回 `Result<T&>`，失败时返回 `Err(AssetNotFound)` / `Err(AssetCorrupted)` / `Err(AssetNotReady)`，不自动回退

### 当前 v0 资源类型

| 类型 | 目标 | 当前能力 | 暂不支持 |
|------|------|----------|----------|
| `RawData` | 验证 VFS + Registry + trait 加载链路 | 从字节流构造资源，保留原始数据 | 类型化解析 |
| `MeshResource` | Scene Renderer v0 的 CPU mesh 输入 | `StaticPbr` 顶点、`uint32` 索引、AABB、SubMesh、程序化构造；可通过 `duct_gpu_upload` 上传为 `GpuMeshBuffers` | 文件导入、自身持有 GPU buffer、LOD、meshlet、skinning |
| `MaterialResource` | Scene Renderer v0/v1 的 CPU material 输入 | albedo/metallic/roughness/normalScale/emissive 因子、程序化构造、`ValidateMaterial()`、`.ductmaterial` v1 二进制写出（所有因子 + albedo/normal/metallic-roughness/emissive AssetId），并严格读取 v0/v1 | 材质图、bindless 材质表、完整 PBR shader |
| `TextureResource` | GPU 纹理输入 | width/height/format/pixels (CPU byte storage)、`.ducttexture` v0 二进制读写（RGBA8 UNorm/SRGB，28-byte header + pixel data） | GPU upload、streaming、mip/compression |

#### Handle 生命周期状态机

每个 ResourceHandle 在运行时经历明确定义的状态转换：

```
ResourceHandle 状态机:
  [Null]          Handle 未初始化（index == 0 && generation == 0）
       │
       ▼
  [Loading]       LoadAsync<T>() 已调用, 资源正在加载
       │
       ├──▶ [Failed]     加载失败（FileNotFound / Corrupted / OutOfMemory）
       │        │
       │        ▼
       │    [Null]       调用方释放 Handle
       │
       ├──▶ [Ready]      加载成功, GPU 资源已创建
       │     │
       │     ▼
       │   [HotReloading]  源文件变更, 正在热重载（Ready 期间旧版本仍可用）
       │     │
       │     └──▶ [Ready]  热重载完成, 新版本替换旧版本
       │
       └──▶ [Cancelled]  CancelLoad() 被调用, 加载已中止
              │
              ▼
          [Null]         调用方释放 Handle

状态查询:
  handle.IsValid() → bool       // 非 Null
  handle.IsReady() → bool       // Ready 或 HotReloading
  handle.IsLoading() → bool     // Loading 或 HotReloading
  handle.IsFailed() → bool      // Failed
  handle.GetState() → ResourceState  // 完整枚举
```

### ResourceRef vs ResourceHandle 边界

| 类型 | 所属 | 职责 | 序列化 |
|------|------|------|--------|
| `ResourceHandle<T>` | Resource L4 | 运行时 handle {index, generation}，由 ResourceRegistry 管理生命周期 | 不可（缺 GUID） |
| `ResourceRef<T>` | Resource L4 | 持久身份 AssetId + 可选缓存 handle | 可（AssetId 16 bytes，通过 PropertyType::AssetId） |
| `AssetId` | Core L1 | 128-bit 资源身份（hi/lo uint64_t） | 可（BinaryWriter/Reader 直接支持） |

使用原则：
- **序列化/持久化场景**（组件字段、场景文件、Asset 引用）→ `ResourceRef<T>`
- **运行时资源管理场景**（加载、生命周期、缓存查找）→ `ResourceHandle<T>`
- `ResourceRef<T>` 的 `cachedHandle` 是 mutable 的，允许通过 const getter 填充缓存；序列化时只写入 `assetId`（16 bytes），`cachedHandle` 不参与序列化

### ResourceRegistry v0 扩展 API

#### RegisterLoaded（程序化资源注册）

`RegisterLoaded<T>(path, resource)` 允许将程序化构造的资源实例注册到 ResourceRegistry，使其拥有与 `Load<T>(path)` 完全相同的 path→handle 映射和 generation 语义。典型场景：代码生成的 fallback 资源（DefaultTexture、ErrorMesh 等），以及 GPU Upload 批次产出的 GPU 侧资源。

- 注册后可通过 `Get<T>(handle)` 获取引用
- 被注册资源进入 Ready 状态，不触发异步加载
- 重复注册同一 path 返回 `AlreadyExists`

#### FindLoaded（弱查找）

`FindLoaded<T>(path)` 通过 path 查询 ResourceRegistry 中已加载资源的 handle，但不增加引用计数（不调用 AddRef）。若资源未加载则返回 `Err(ErrorCode::ResourceNotFound)`。

- 与 `Get<T>(handle)` 的区别：`Get` 要求已持有 handle，`FindLoaded` 仅凭 path 查询
- 弱查找不持有强引用；长期驻留应由 `Load<T>()` / `RegisterLoaded<T>()` 的初始引用或后续 Renderer/Residency 缓存策略负责
- 典型使用场景：`ResolveRef` 的缓存查找阶段、编辑器资源面板的只读快照
- 返回的 handle 不代表新增所有权；调用方不得因为 `FindLoaded<T>()` 返回成功就额外调用 `Unload<T>()`

#### ResolveRef<T> 自由函数

声明于 `engine/resource/resource_ref_resolve.h`：

```cpp
template<typename T>
auto ResolveRef(ResourceRef<T>& ref,
                const AssetRegistry& assets,
                ResourceRegistry& resources) -> Result<ResourceHandle<T>>;
```

解析流程：
1. **缓存优先** — 若 `ref.GetCachedHandle()` 非空，先通过 `ResourceRegistry::IsValid<T>(cachedHandle)` 验证其仍然有效（generation 匹配）。有效则直接返回该 handle；失效则清空缓存。
2. **类型校验 + FindLoaded** — 缓存未命中时，先通过 `AssetRegistry::GetRegisteredTypeHash(ref.assetId)` 校验资源类型，再通过 `assets.GetPath(ref.assetId)` 获取路径，并调用 `resources.FindLoaded<T>(path)` 弱查找。命中表明资源已被其他调用者加载，更新 `ref.cachedHandle` 缓存并返回。
3. **Load 回退** — 上述两步均未命中时，调用 `resources.Load<T>(path)` 触发同步加载，加载成功后将 handle 缓存到 `ref.cachedHandle`。

> **注意：** `ResourceRef<T>::cachedHandle` 是弱运行时缓存，不持有强引用。缓存的生命周期由 ResourceRegistry 管理——若资源被卸载，缓存的 handle 变为失效（generation 不匹配），下次 ResolveRef 将重新走 FindLoaded → Load 路径。
>
> **所有权约束：** `ResolveRef<T>()` 返回的 handle 只表示“当前可访问的资源位置”，不表示调用方获得了一份新的强引用。只有 `Load<T>()` / `RegisterLoaded<T>()` 成功路径会建立 ResourceRegistry refcount 所有权；Renderer/Residency cache 若需要长期驻留，必须显式拥有并释放自己的强引用，不能把 `ResourceRef<T>` 或 `ResolveRef<T>()` 当作 RAII owner 使用。

---

## Asset Registry（资产注册表）

> **v0 状态：** AssetRegistry v0 已实现 Identity→Path 映射（RegisterAsset / IsRegistered / GetPath / GetRegisteredTypeHash / Unregister）。`GetRegisteredTypeHash(AssetId)` 通过 AssetId 查询已注册资源的 typeHash，未注册时返回 `Err(AssetNotFound)`。不做自动 Resolve/Load（属于异步加载批次）。错误语义：null AssetId → InvalidData、empty path → InvalidPath、zero typeHash → InvalidData、重复注册 → AlreadyExists、查询不存在 → AssetNotFound。以下完整设计描述未来 Phase 3+ 目标。

Asset Registry 是资源系统的中心索引，记录所有已知资源的元数据和状态。

### 注册表数据结构

```
AssetRegistry:
  entries: HashMap<UUID, AssetEntry>     // GUID → 资源元数据
  pathIndex: HashMap<string, UUID>       // 路径 → GUID（反向索引）
  typeIndex: MultiMap<ResourceType, UUID> // 按类型快速查找
  bundleIndex: HashMap<string, UUID[]>   // Bundle 文件 → 包含的 GUID 列表

AssetEntry:
  guid: UUID                          // 资源唯一标识
  type: ResourceType enum             // Texture, Mesh, Shader, Material, Audio, Animation, Skeleton, Prefab, Script
  sourcePath: string                  // 源文件路径（Import 阶段用）
  cookedPath: string                  // .ductbundle 内的路径
  bundleFile: string                  // 所属 Bundle 文件
  state: AssetState enum              // NotLoaded, Loading, Ready, Failed, HotReloading
  dependencies: UUID[]                // 本资源依赖的其他资源 GUID
  dependents: UUID[]                  // 依赖本资源的其他资源 GUID（反向边）
  memoryUsage: uint64                 // CPU 内存占用（字节）
  gpuMemoryUsage: uint64              // GPU 内存占用（字节）
  loadTime: float                     // 最近一次加载耗时（秒）
  accessCount: uint64                 // 累计访问次数
  lastAccessFrame: uint64             // 最近访问帧号（LRU 淘汰用）
  flags: AssetFlags                   // 标志位（见下方）
  metadata: VariantMap                // 类型特定的元数据

AssetFlags 位掩码:
  kAlwaysResident = 1 << 0           // 常驻内存，不参与 LRU 淘汰
  kStreamable     = 1 << 1           // 支持流式加载（Mip/LOD）
  kHotReloadable  = 1 << 2           // 支持热重载
  kCoreAsset      = 1 << 3           // 引擎核心资源（ErrorTexture 等），不可卸载
  kCorrupted      = 1 << 4           // 资源已损坏（加载失败标记）
```

### 启动时的资产发现

```
引擎启动 → AssetRegistry 初始化:

  1. 扫描资产目录:
     VFS::ListFiles("/assets/") → 所有 .ductbundle 文件列表
     
  2. 读取 Bundle Header（不加载 Blob）:
     for each .ductbundle:
       读取 Header + Resource Table
       解析每个 ResourceEntry → 注册到 AssetRegistry
     
  3. 构建索引:
     - GUID → AssetEntry
     - Path → GUID 反向索引
     - Type → GUID[] 类型索引
     - 依赖拓扑排序（检测循环依赖）
     
  4. 注册引擎核心资源（Core Assets）:
     - ErrorTexture（粉红纹理，编辑器缺失资源可视化）
     - DefaultCube（1x1x1 立方体，编辑器占位）
     - DefaultMaterial（灰色 PBR 材质）
     这些资源的 kCoreAsset | kAlwaysResident 标志置位，

  5. 启动完成: 所有资源处于 NotLoaded 状态，
     等待首次 LoadAsync<T>() 调用时按需加载。
```

### 增量注册表更新

编辑器运行期间，资产可能被添加、删除或修改：

```
增量更新触发源:
  - 编辑器 Asset Browser 导入新资产
  - CLI 工具 cook 新 Bundle 后通知编辑器
  - VFS 文件监控检测到 Bundle 文件变更

增量更新流程:
  1. 检测新的/修改的 Bundle 文件
  2. 读取 Bundle Header + Resource Table（仅新/变部分）
  3. 对比当前 Registry:
     - 新增 GUID → 插入 AssetEntry（state = NotLoaded）
     - 已有 GUID + 依赖变更 → 更新 dependencies/dependents
     - 删除的 GUID（Bundle 移除）→ 标记为 Stale（等待已加载资源卸载后移除）
  4. 重建受影响的反向索引
  5. 发出事件: AssetRegistryChanged（编辑器 UI 刷新）
```

### 注册表序列化

为加速启动，Asset Registry 可在编辑器关闭时序列化到缓存文件：

```
RegistryCache 格式 (.ductregistrycache):
  ┌─────────────────────────────────┐
  │  Header                         │
  │    magic: "DREG"                │
  │    version: uint32              │
  │    entryCount: uint32           │
  │    lastModified: uint64         │  Bundle 文件最近修改时间
  ├─────────────────────────────────┤
  │  AssetEntry[] (flatbuffer):     │
  │    guid, type, paths, flags,    │
  │    dependencies[], metadata     │
  ├─────────────────────────────────┤
  │  Index Payload:                 │
  │    pathIndex entries            │
  │    typeIndex entries            │
  └─────────────────────────────────┘

启动优化:
  - 若 RegistryCache 存在且所有 Bundle 修改时间未变 → 直接加载缓存（跳过 Bundle Header 读取）
  - 若任何 Bundle 修改时间变化 → 增量验证（仅重新读取变更的 Bundle Header）
  - 若 RegistryCache 不存在 → 完整发现流程（扫描全部 Bundle）
```

---

## 加载失败处理

按照 error-policy.md 的统一错误策略，资源加载失败返回显式错误：

```cpp
// 引擎底层 — 返回 Err
auto result = registry.Get<Texture>(handle);  // Result<Texture&>
if (!result) {
    // result.GetError() == ErrorCode::AssetNotFound
    // 或 ErrorCode::AssetCorrupted
    // 或 ErrorCode::AssetNotReady
    return result.GetError();
}
```

**引擎核心不自动回退** — `Get<T>()` 失败就是失败。不提供默认贴图、默认模型。

**编辑器层可选回退** — 编辑器或 Debug 视图可以显式调用：
```cpp
auto texture = registry.Get<Texture>(handle).UnwrapOr(EditorResources::ErrorTexture());
auto mesh    = registry.Get<Mesh>(handle).UnwrapOr(EditorResources::DefaultCube());
```

这些回退资源（ErrorTexture, DefaultCube）在 Editor 模块中定义，引擎核心不依赖它们。

**设计理由**:
- 静默回退掩盖真实问题，使资产管线 bug 难以发现
- 编辑器需要可视化缺失资源（粉红贴图），但引擎核心不应耦合编辑器资源
- 脚本调用 Get<T>() 失败时，Lua 层可以根据 error code 决定是否 fallback

---

## Resource Dependency Graph（资源依赖图）

资源不是孤岛——Mesh 引用 Material，Material 引用 Texture，Prefab 引用 Mesh/Material/Animation。资源系统维护一个完整的运行时依赖图来管理这些关系。

### 依赖类型

| 依赖类型 | 含义 | 加载行为 | 卸载行为 |
|---------|------|---------|---------|
| **Hard** | 被依赖资源是主资源必不可少的组成部分 | 加载主资源时自动递归加载 | 主资源卸载时自动递归卸载 |
| **Soft** | 被依赖资源可延迟加载，缺失时主资源仍可用 | 主资源加载完成后异步加载（后台） | 主资源卸载时不自动卸载 |
| **Runtime** | 运行时动态建立的依赖（如脚本绑定的纹理） | 按需加载，不阻塞主资源 | 引用计数管理，不级联卸载 |

```
依赖图示例:

  Character.prefab (Prefab)
    ├── [Hard] → Character.skeleton (Skeleton)
    ├── [Hard] → Character.mesh (Mesh)
    │     ├── [Hard] → Character_Albedo.texture (Texture)
    │     ├── [Hard] → Character_Normal.texture (Texture)
    │     └── [Hard] → Character.material (Material)
    │           ├── [Hard] → Character_Albedo.texture (Texture) ← 共享依赖
    │           └── [Hard] → Character_Normal.texture (Texture) ← 共享依赖
    ├── [Hard] → Character_Idle.animation (Animation)
    │     └── [Hard] → Character.skeleton (Skeleton) ← 共享依赖
    └── [Soft] → Character_Emissive.texture (Texture)  ← 可选, 背景加载
```

### 自动依赖加载

加载主资源时，依赖系统自动处理所有 Hard 依赖：

```
LoadAsync<Prefab>("Character.prefab") 触发:
  1. 查询依赖图 → 获取所有 Hard 依赖的 GUID
  2. 对依赖列表进行拓扑排序（确保被依赖者先加载）
  3. 按序加载:
     Step 1: Character.skeleton       (无依赖)
     Step 2: Character_Albedo.texture (无依赖)  ─┐ 并行
     Step 2: Character_Normal.texture (无依赖)  ─┘
     Step 3: Character.material       (依赖 Albedo + Normal → 等待 Step 2)
     Step 4: Character.mesh           (依赖 Material → 等待 Step 3)
     Step 5: Character_Idle.animation (依赖 Skeleton → 等待 Step 1)
     Step 6: Character.prefab         (所有依赖就绪)
  4. Soft 依赖（Emissive.texture）在 Prefab Ready 后后台加载
```

**共享依赖处理**：`Character_Albedo.texture` 同时被 `Character.mesh` 和 `Character.material` 依赖。依赖加载器只加载一次，引用计数 +2。卸载时，两次 Release 后引用计数归零才会卸载。

### 循环依赖检测

循环依赖是非法状态，在 Cook 阶段和运行时加载前各检测一次：

```
Cook 阶段检测（离线）:
  1. 构建所有 Bundle 内资源的全局依赖图
  2. 运行 Tarjan's SCC 算法检测强连通分量
  3. 若检测到循环:
     报错并列出循环路径:
       Error: Circular dependency detected:
         A.material → B.material → C.material → A.material
     拒绝 Cook，构建失败

运行时检测（动态）:
  1. LoadAsync<T>() 调用时，沿依赖链 DFS 遍历
  2. 维护已访问路径栈
  3. 若发现当前路径中已存在的 GUID → 循环依赖
  4. 返回 Err(ErrorCode::CircularDependency, "cycle: A → B → C → A")
```

### 依赖图可视化（Debug）

为调试资产管线问题，提供依赖图的文本和图形化输出：

```
// 控制台命令
resource.deps <GUID-or-path> [depth=2]

// 输出示例
> resource.deps Character.prefab 3

Character.prefab (Prefab) [Ready, 24MB]
├── Character.skeleton (Skeleton) [Ready, 1.2MB]
│   └── (no deps)
├── Character.mesh (Mesh) [Ready, 15MB]
│   ├── Character.material (Material) [Ready, 0.1MB]
│   │   ├── Character_Albedo.texture (Texture) [Ready, 8MB]
│   │   │   └── (no deps)
│   │   └── Character_Normal.texture (Texture) [Ready, 8MB]
│   │       └── (no deps)
│   └── (vertex data)
├── Character_Idle.animation (Animation) [Ready, 2.5MB]
│   └── Character.skeleton (Skeleton) [Ready, 1.2MB] (shared)
└── Character_Emissive.texture (Texture) [Soft, Loading 45%]

Total: 7 resources, 58.7MB CPU, 42.3MB GPU
```

编辑器提供依赖图可视化面板（Asset Dependency Viewer），以节点图形式展示资源及其依赖关系，支持：
- 缩放/平移交互
- 点击节点跳转到该资源
- 高亮循环依赖（红色高亮）
- 显示加载状态（颜色编码：绿色=Ready、黄色=Loading、红色=Failed）
- 导出依赖图为 DOT 格式（用于外部工具 Graphviz）

---

## Cross-Resource References（跨资源引用）

资源系统中的引用以稳定资产身份为核心，而非指针或路径，实现完全解耦的跨资源引用。当前 v0 代码使用 `AssetId` + `ResourceRef<T>`；`AssetId` 是 `Guid` 的资源语义别名，外部 JSON 表示为 canonical UUID。

### AssetId 引用模型

```
引用链条示例:

  Scene Entity Component:
  MeshComponent {
      meshRef: ResourceRef<Mesh>           // → AssetId: mesh_001
  }

  Mesh (AssetId: mesh_001) 的元数据:
    materialSlots:
      - slot "body": AssetId mat_body     // → Material
      - slot "eyes": AssetId mat_eyes     // → Material

  Material (AssetId: mat_body) 的参数:
    textures:
      "albedo":   AssetId tex_brick_albedo // → Texture
      "normal":   AssetId tex_brick_normal // → Texture
      "roughness": AssetId tex_brick_rough // → Texture

  Texture (AssetId: tex_brick_albedo):
    (GPU 资源, 无进一步引用)
```

所有引用最终通过 AssetRegistry 解析：

```cpp
// 解析 Mesh → Material 引用（后续 Resolve/async loading 批次）
auto& mesh = registry.Get<Mesh>(meshRef.GetCachedHandle()).Unwrap();
for (auto& slot : mesh.GetMaterialSlots()) {
    auto materialHandle = registry.Resolve<Material>(slot.materialRef.assetId);
    // materialHandle 在首次使用时触发异步加载
}
```

> **v0 实现：** 当前通过自由函数 `ResolveRef<T>(ref, assets, resources)`（声明于 `resource_ref_resolve.h`）提供引用解析能力。解析采用缓存优先策略：先检查 `ref.cachedHandle`（若有效则直接返回），其次通过 `AssetRegistry::GetPath` + `ResourceRegistry::FindLoaded` 弱查找，最后回退到 `ResourceRegistry::Load` 同步加载。详见 ResourceRegistry v0 扩展 API 节。

### 引用计数模型

每种资源维护两个引用计数：

```
per-resource 引用计数:
  strongRefs: atomic<uint32>   // 强引用：持有者需要资源保持加载
  weakRefs:   atomic<uint32>   // 弱引用：持有者不阻止卸载，但需要收到卸载通知

强引用来源:
  - ECS Component 中的 ResourceRef<T> / 已解析 ResourceHandle<T> (如 MeshRenderer.meshRef)
  - 其他资源的 Hard 依赖（如 Mesh → Material）
  - 脚本中的资源变量
  - Editor 预览窗口

弱引用来源:
  - 其他资源的 Soft 依赖
  - 编辑器缩略图缓存
  - 资源预览历史（最近打开列表）
  - Profiler/Stats 的快照引用

卸载规则:
  if strongRefs == 0:
      资源标记为可卸载（加入 LRU 淘汰候选）
      弱引用持有者收到 OnResourceUnloaded(guid) 回调
  if strongRefs == 0 && weakRefs == 0:
      资源立即卸载（不等待 LRU 淘汰）
```

### 跨类型引用验证

加载资源时验证所有依赖引用的类型匹配：

```
验证规则:
  - Material slot GUID → 必须解析为 ResourceType::Material
  - Texture parameter GUID → 必须解析为 ResourceType::Texture
  - Animation skeleton GUID → 必须解析为 ResourceType::Skeleton
  - Prefab child GUID → 必须解析为 ResourceType::Prefab 或 ResourceType::Mesh

类型不匹配处理:
  调用 registry.Get<Material>(guid) 时:
    - 若 guid 对应的资源类型是 Texture → 返回 Err(ErrorCode::TypeMismatch,
      "GUID xxx is a Texture, expected Material")
    - 此错误在 Import/Cook 阶段即应被检测和修复
    - 运行时检测到 → 报告为资源损坏 (ErrorCode::AssetCorrupted)
```

### 悬垂引用处理

当被引用的资源被删除或移动时，引用方需要可检测的处理机制：

```
悬垂引用场景:
  1. 资源被删除（从 Bundle 中移除）
     → AssetRegistry 标记为 Stale，但已加载的引用保持有效
     → 下次加载时返回 Err(ErrorCode::AssetNotFound)
  
  2. 资源 GUID 不变但路径变更（重命名/移动）
     → AssetRegistry 更新 pathIndex，引用完全不受影响
     → 这正是 GUID 优于路径的核心原因
  
  3. Bundle 文件被外部删除
     → VFS 检测到文件缺失
     → 所有从该 Bundle 加载的资源标记为 Corrupted
     → 持有这些资源 Handle 的调用方收到 OnResourceInvalidated 事件
     → 编辑器显示粉红占位符

悬垂引用检测 API:
  registry.IsValid(handle) → bool              // 资源是否仍然有效
  registry.GetDanglingReferences() → UUID[]    // 所有悬垂引用列表
  registry.OnResourceInvalidated(guid, callback)// 注册失效回调
```

---

## Resource Group Loading（资源组加载）

当一组资源在逻辑上属于同一整体时，需要原子性的组加载——要么全部成功加载，要么回滚已加载部分。

### 资源组定义

资源组是一个命名的、有序的 GUID 集合，通常在 Cook 阶段定义：

```
ResourceGroup 定义:
  name: string                        // 如 "character_player_01"
  entries: GroupEntry[]
    GroupEntry:
      guid: UUID                      // 资源 GUID
      loadPriority: LoadPriority      // Critical / High / Medium / Low
      mandatory: bool                 // true = 失败则组失败; false = 可选
  groupState: GroupState enum         // NotLoaded, Loading, PartiallyReady, Ready, Failed
  progress: float (0.0 ~ 1.0)         // 组加载进度
```

### 组加载流程

```
// API
auto future = registry.LoadGroup("character_player_01");
future.OnComplete([](Result<ResourceGroup> result) {
    if (result) {
        // 组中所有 mandatory 资源加载成功
        auto& group = *result;
        auto prefab = group.Get<Prefab>("character_prefab");
        auto anim   = group.Get<Animation>("idle");
    } else {
        // 组加载失败, 已加载的资源已自动回滚
        LOG_ERROR("Character group load failed: {}", result.GetError().message);
    }
});

组加载内部流程:
  1. 预处理阶段:
     - 解析组定义, 获取所有 GUID
     - 展开依赖图: 收集所有 Hard 依赖（不包含在组定义中的）
     - 去重: 共享依赖只加载一次
     - 拓扑排序: 确定加载顺序
     - 预分配内存: 预估总内存需求, 检查是否超过内存预算

  2. 加载阶段:
     for each entry in topological_order:
       auto result = LoadAsync<T>(entry.guid, entry.loadPriority)
       if entry.mandatory && result.IsError():
         → 进入回滚阶段
       else if !entry.mandatory && result.IsError():
         → LOG_WARN, 继续加载后续资源
       progress = loadedCount / totalCount

  3. 回滚阶段（若 mandatory 资源加载失败）:
     for each already_loaded_guid in reverse_load_order:
       registry.Release(guid)          // 释放强引用
       if strongRefs == 0:
         registry.Unload(guid)         // 立即卸载
     → 返回 Err(ErrorCode::GroupLoadFailed, "mandatory resource X failed: ...")

  4. 完成阶段:
     groupState = Ready
     progress = 1.0
     → 调用 OnComplete 回调
```

### 典型使用场景

| 场景 | 资源组内容 | Mandatory 资源 | Optional 资源 |
|------|----------|--------------|-------------|
| 角色加载 | Skeleton, Mesh, Materials, Textures, Animations | Skeleton, Mesh, 核心 Textures | 表情动画变体 |
| 关卡区域 | 区域 Mesh, 区域 Textures, 区域 Collision | 碰撞 Mesh, 地形 | 远景 LOD 资源 |
| UI 界面 | 字体纹理, UI Atlas, 界面音效 | 字体, Atlas | 音效 |
| 过场动画 | 动画数据, 音频轨道, 字幕资源 | 动画, 音频 | 字幕本地化变体 |

### 组加载进度跟踪

```
progress 报告格式:
  struct GroupProgress {
    groupName: string
    state: GroupState           // 当前状态
    overallProgress: float      // 0.0 ~ 1.0
    loadedCount: uint32
    totalCount: uint32
    failedCount: uint32
    currentResource: string     // 当前正在加载的资源名（UI 显示用）
    estimatedTimeRemaining: float  // 基于已加载资源的平均加载速度估算
    errors: ErrorInfo[]         // 非 mandatory 资源的加载错误（不阻断组加载）
  }

// 轮询或回调
registry.GetGroupProgress("character_player_01") → GroupProgress
registry.OnGroupProgress("character_player_01", callback)
```

---

## 异步加载（Stage 3 — Runtime）

以下异步加载机制属于 **Stage 3（Runtime）**，仅在引擎运行时执行。Import 和 Cook 阶段不使用此系统。

### 加载流程

```
LoadAsync<Texture>(path):
  1. 检查 Cache（已加载 → 立即返回 Handle）
  2. 创建 LoadRequest → 放入队列
  3. Job System 后台线程：
     a. VFS 读取文件 → 解压
     b. 解析格式 → 生成引擎中间数据
     c. 创建 GPU 资源（Upload Buffer → GPU Texture）
  4. 主线程回调 → 返回 Handle
```

### 线程模型

加载流程中各步骤的线程归属：

| 步骤 | 线程 | 说明 |
|------|------|------|
| 1. 检查 Cache | 主线程 | 快速哈希查找，无锁 |
| 2. 创建 LoadRequest | 主线程 | 分配请求结构，入队 |
| 3a. VFS 读取 + 解压 | Worker 线程 | Job System 后台执行 |
| 3b. 解析格式 | Worker 线程 | CPU 数据解析（无 GPU 交互） |
| 3c. GPU 资源创建 | 渲染线程 | 通过 Command Buffer 提交到 GPU |
| 4. 回调 | 主线程 | 返回 ResourceHandle，触发依赖资源加载 |

**设计要点**：
- GPU 资源创建在**渲染线程**执行（通过专门的 Transfer Queue），不阻塞主线程
- Worker 线程完成 CPU 处理后，将 GPU 创建任务提交到渲染线程的命令队列
- 主线程每帧处理固定数量的回调（默认 32 个），防止单帧回调过多导致卡顿

### 加载请求生命周期

```
LoadRequest 完整状态机:
  [Created]         主线程创建请求, 分配 ID
      │
      ▼
  [Queued]          已入队, 等待 Job System 调度
      │
      ├──▶ [Cancelled]   用户取消, 请求从未执行
      │
      ▼
  [Processing]      Worker 线程正在执行（VFS 读取 + 解析）
      │
      ├──▶ [Cancelling]  用户取消, 等待 Worker 在检查点中断
      │     │
      │     └──▶ [Cancelled]
      │
      ├──▶ [Failed]      I/O 错误 / 解析失败
      │
      ▼
  [Uploading]       渲染线程正在创建 GPU 资源
      │
      ├──▶ [Failed]      GPU 资源创建失败（VRAM 不足等）
      │
      ▼
  [Completed]       加载完成, 主线程回调已触发
```

### 优先级系统

| 优先级 | 用途 |
|--------|------|
| Critical | 当前帧立即需要的（如玩家角色） |
| High | 近景物体、UI |
| Medium | 中景物体 |
| Low | 远景、预加载 |

**距离优先级**：离相机越近，优先级越高。

#### 优先级提升与降级

```
优先级动态调整:
  1. 距离提升: 相机移动 → 远景资源升高优先级
     每帧计算: priority = f(distanceToCamera, screenCoverage)
     
  2. 超时提升: 资源在队列中等待超过阈值 → 自动提升一级
     Medium 等待 > 0.5s → High
     Low 等待 > 2.0s → Medium
     
  3. 依赖提升: 当前帧 Critical 资源请求触发依赖
     → 其 Hard 依赖自动提升至 High（至少）

  4. 帧预算保护: 若本帧已处理 N 个 Critical 请求
     → 剩余 Critical 降为 High（防止帧 spike）
```

### 请求取消

每个 LoadRequest 包含一个原子取消标志。取消流程：
1. 调用 `CancelLoad(handle)` 设置取消标志
2. 如果请求尚未开始执行 → 立即从队列移除
3. 如果请求正在 Worker 线程执行 → 线程在下一个检查点中断
4. 如果 GPU 资源已创建 → 标记为"待释放"，下一帧由渲染线程回收
5. 已完成的请求不可取消

#### 批量取消

场景切换时需要批量取消加载中的资源：

```
registry.CancelAllForBundle("level_01.bundle")  // 取消特定 Bundle 的所有请求
registry.CancelAllExcept(preservedHandles)       // 取消除保留列表外的所有请求
registry.CancelAllLowPriority()                  // 取消所有 Low 优先级请求
```

### 流式加载

大型世界分区域动态加载。**流式加载由 ECS 模块的 `WorldStreamingSystem` 驱动**（见 `04-ecs.md` "World Streaming 所有权" 章节），Resource 模块仅提供加载/卸载 API。

```
// ECS WorldStreamingSystem → 调用 Resource 加载区域资源
Resource::LoadRegion(RegionDesc) → Future<std::vector<ResourceHandle>>
Resource::UnloadRegion(RegionDesc) → void
```

ECS 通过 `LoadRegion` 加载每个 Sector 的资产列表，并通过 `UnloadRegion` 释放离开范围的资源。Resource 本身不做距离判断、不维护加载队列——这些由 ECS 管理。

---

## 资源缓存

### 两级缓存

| 级别 | 位置 | 内容 |
|------|------|------|
| L1 (Hot) | 内存 + GPU | 当前活跃使用的资源 |
| L2 (Warm) | 内存（CPU） | 最近使用过的，保留在内存 |
| L3 (Cold) | 磁盘（Cooked Bundle） | 未加载 |

### 淘汰策略

- LRU（Least Recently Used）
- 内存预算：超过上限时淘汰 L2 中最久未访问的资源
- GPU 资源：特殊处理——延迟 2-3 帧释放（确保 GPU 完成使用）

### 内存预算管理

```
内存预算配置（config/cvars）:

  resource.cpuBudgetMB     = 1024    // CPU 内存预算上限（MB）
  resource.gpuBudgetMB     = 2048    // GPU 内存预算上限（MB）
  resource.cpuBudgetRatio  = 0.75    // 达到预算 75% 时开始主动淘汰

淘汰触发条件:
  if (cpuUsed > cpuBudget * cpuBudgetRatio) {
      开始 LRU 淘汰, 目标: cpuUsed < cpuBudget * 0.6
  }

淘汰优先级（从高到低——优先被淘汰）:
  1. Soft 依赖资源（仅被 Soft 引用的资源）
  2. L2 中超过 N 帧未访问的资源
  3. 有 Ready L1 副本的 L2 资源（GPU 资源已在 VRAM，CPU 副本可安全释放）
  4. LOD 高精度变体（释放高精度 LOD，保留基础 LOD）

淘汰保护:
  - kAlwaysResident 标志置位的资源不可淘汰
  - Critical/High 优先级加载队列中的资源不可淘汰
  - 当前帧被访问的资源不可淘汰
  - strongRefs > 0 的资源（仍有引用）不可淘汰——只能淘汰 strongRefs == 0 的资源
```

---

## Resource Memory Streaming（资源内存流式加载）

对于大型资源（高分辨率纹理、大型网格），一次性加载全部数据会浪费内存。流式加载允许按需加载精度级别。

### 纹理 Mip 流式加载

```
纹理 Mip 流式加载策略:

  加载请求:
    LoadTextureStreaming(guid, requiredMipLevel)

  流式加载流程:
    1. 初始加载: 仅加载 Mip 2+（低分辨率, 快速可见）
       → 资源状态: Ready（MipPartial）
    2. 后续帧: 异步加载 Mip 1, Mip 0（高分辨率）
       → 每帧加载 1-2 个 Mip 级别
       → 资源状态: Ready（MipComplete）

  距离驱动的 Mip 选择:
    distance < 5m:   加载全部 Mip (0..N)  → 完整质量
    distance 5-20m:  加载 Mip 2+          → 中等质量
    distance 20-50m: 加载 Mip 4+          → 低质量
    distance > 50m:  Mip 5+ (最低)        → 或直接使用 Impostor

  释放:
    相机远离 → 释放高精度 Mip → 仅保留当前距离所需的 Mip 级别
```

### 网格 LOD 流式加载

```
网格 LOD 流式加载策略:

  LOD 级别:
    LOD0: 完整精度（近景, < 5m）
    LOD1: 50% 三角形（中景, 5-20m）
    LOD2: 25% 三角形（远景, 20-50m）
    LOD3: 最低/Impostor（极远, > 50m）

  加载行为:
    LoadMeshStreaming(guid, LOD1):  仅加载 LOD1 数据 → 快速
    UpgradeLOD(guid, LOD0):         异步加载 LOD0 → 切换时平滑过渡
    DowngradeLOD(guid, LOD1):       释放 LOD0，保留 LOD1

  过渡策略:
    几何过渡不 pop，使用 Screen Space 误差度量:
      当 LOD1 的投影误差 < 2 像素 → 升级到 LOD0（用户无感知）
      当 LOD0 的投影误差 > 4 像素 → 降级也接受
```

### 常驻集管理（Resident Set Management）

```
常驻集 (Resident Set):
  当前在 CPU + GPU 内存中的所有资源及其部分的集合。

常驻集管理 API:
  registry.GetResidentSet() → ResidentSetStats
    ResidentSetStats:
      totalCPUBytes: uint64
      totalGPUBytes: uint64
      resourceCount: uint32
      byType: map<ResourceType, MemoryStats>
        MemoryStats: { count, cpuBytes, gpuBytes }
      streamingPending: uint32     // 等待流式加载的 Mip/LOD 数量

  强制调整:
    registry.EvictToTarget(targetCPUBytes, targetGPUBytes)
    → 按淘汰优先级释放资源直到达到目标
```

### 预取预测（Prefetch Prediction）

基于相机移动预测，提前加载未来需要的资源：

```
预取系统:
  Predictor 输入:
    - 相机当前位置和速度向量
    - 过去 N 帧的移动轨迹
    - 场景空间索引（哪些资源在哪些区域）

  Predictor 输出:
    - 未来 2-5 秒内可能需要的资源 GUID 列表
    - 每项附带概率（0.0 ~ 1.0）

  预取策略:
    probability > 0.8  → LoadAsync(priority=Medium)
    probability > 0.5  → LoadAsync(priority=Low)
    probability < 0.5  → 不预取

  预取预算:
    预取资源的加载优先级始终 ≤ Medium（不高过当前可见资源）
    预取总内存 ≤ resource.cpuBudget * 0.15（预取最多占 15% 内存预算）
```

### 内存压力响应

```
内存压力级别:
  Level 0 (Normal):    已用 < 60% 预算 → 正常加载, 允许预取
  Level 1 (Elevated):  已用 60-80%    → 限制预取, 更激进的 Mip/LOD 降级
  Level 2 (High):      已用 80-95%    → 紧急 LRU 淘汰, 暂停所有预取
  Level 3 (Critical):  已用 > 95%     → 立即释放所有 Soft 依赖资源, 强制降级所有纹理

压力响应动作:
  Level 1:
    - 纹理: 降低 1 级 Mip（释放最高精度 Mip）
    - 网格: 对 > 30m 远的物体降级 1 LOD
  Level 2:
    - 纹理: 全部降为 Mip 2+
    - 网格: 对 > 10m 远的物体降级 2 LOD
    - 音频: 卸载未使用的音频资源
  Level 3:
    - 所有可流式资源降到最低质量
    - 强制缓存淘汰到目标预算的 75%
    - 通知上层（可触发加载界面或降低渲染分辨率）

配置（CVar）:
  resource.memoryPressureLevel (read-only)  // 当前压力级别
  resource.memoryPressureCallback            // 可选的自定义回调
```

---

## Hot-Reload Integration（热重载集成）

在编辑器开发期间，资源系统检测文件变更并触发热重载，无需重启引擎。

### 文件变更检测

```
检测机制:
  VFS 文件监控层 → resource_monitor 组件:

  启动:
    resource_monitor.Start("/assets/")     // 监控整个资产目录
    resource_monitor.SetDebounce(100ms)    // 防抖：100ms 内同文件的多次变更合并为一次

  检测模式:
    Poll (Fallback):   每 500ms 轮询文件修改时间
    Native (Primary):  Win32 ReadDirectoryChangesW / Linux inotify
    → 自动选择，优先 Native；Native 不可用时 Fallback 到 Poll

  变更通知:
    OnFileChanged(path, changeType):
      Created | Modified | Deleted | Renamed
```

### 热重载触发条件

并非所有文件变更都需要热重载——仅监控 `.ductbundle` 文件的变更：

```
热重载触发流程:
  1. VFS 检测到 .ductbundle 文件修改
  2. 读取 Bundle 的新 Header + Resource Table
  3. 与当前 AssetRegistry 对比:
     - 新增资源 → 仅注册, 不加载（等待显式加载请求）
     - 更新的资源 → 标记为 HotReloadPending
     - 删除的资源 → 标记为 Stale
  4. 对每个 HotReloadPending 资源:
     if isLoaded && hasHotReloadable flag:
       → 启动热重载流程
```

### 按资源类型的热重载行为

| 资源类型 | 热重载行为 | 额外操作 |
|---------|----------|---------|
| **Texture** | 读取新 .ductbundle → 创建新 GPU Texture → 替换旧 Texture → 释放旧 GPU 资源 | 无级联影响 |
| **Shader** | 读取新 SPIR-V → 重新创建 ShaderModule → 重建引用此 Shader 的所有 PSO（Pipeline State Object） | **级联**: PSO 重建 |
| **Material** | 读取新参数 → 重新求值材质图 → 创建新 Pipeline → 更新 Material 常量缓冲区 | 无 GPU 资源重建（仅更新 UBO） |
| **Mesh** | 读取新顶点/索引数据 → 创建新 GPU Buffer → 替换旧 Buffer | 无级联影响 |
| **Skeleton** | 读取新骨骼层级 → 更新骨骼引用 → 通知动画系统重新绑定 | **级联**: 动画系统重新绑定 |
| **Animation** | 读取新动画数据 → 更新动画轨道 → 通知动画播放中的实体 | **级联**: 播放中的动画重置 |
| **Prefab** | 读取新 Entity 定义 → 重新实例化 → 通知场景系统更新 | **级联**: 场景中的实例更新 |

### 热重载级联传播

当一个资源热重载时，引用它的资源可能需要连带更新：

```
级联传播算法:

  function HotReload(guid):
      resource = registry.Get(guid)
      
      // Step 1: 加载新版本
      newData = LoadBundleEntry(guid)  // 异步读取新的 Bundle 数据
      
      // Step 2: 创建新 GPU 资源（原资源仍在使用中）
      newGpuResource = CreateGPUResource(newData)
      
      // Step 3: 原子交换
      resource.SwapData(newData, newGpuResource)
      resource.version++
      
      // Step 4: 通知直接依赖者
      for dependentGuid in resource.dependents:
          dependent = registry.Get(dependentGuid)
          if dependent.type.canHotReload:
              dependent.OnDependencyReloaded(guid)  // 资源类型特定的级联逻辑
          
          // Step 5: 延迟释放旧 GPU 资源（2-3 帧后）
          ScheduleGPURelease(oldGpuResource, frameDelay=3)

级联示例（Shader 热重载）:
  1. fragment_shader.spv 变更 → 热重载 ShaderModule
  2. Shader.OnDependencyReloaded():
     → 查找所有使用此 Shader 的 Material
     → 对每个 Material: 重建 GraphicsPipeline (PSO)
     → Pipeline 重建在渲染线程执行（不阻塞主线程）
  3. Material.OnDependencyReloaded():
     → 更新 Material 常量缓冲区（若有 Shader 接口变更）
  4. 持有此 Material 的 MeshRenderer → 下一帧自动使用新 PSO
```

### 编辑器 vs 运行时热重载差异

| 维度 | Editor | Runtime (Development Build) |
|------|--------|---------------------------|
| 监控启用 | 始终启用 | 默认关闭（需 `resource.hotreload 1` CVar） |
| 防抖时间 | 100ms（编辑器保存文件频繁） | 500ms（游戏运行时不频繁） |
| PSO 重建 | 同步（编辑器可接受短暂卡顿） | 异步（游戏避免卡顿 spike） |
| 错误处理 | 回退到旧版本 + 显示错误 | 保留旧版本 + LOG_ERROR |
| 着色器变体 | 仅重建当前使用的变体 | 仅重建当前使用的变体 |
| 纹理格式 | 保留原始格式（编辑器需要检查） | 使用优化格式 |
| 级联范围 | 完整级联（所有引用者） | 仅级联到直接引用者 |

---

## Resource Lifetime & GC（资源生命周期与垃圾回收）

### 强引用 vs 弱引用

```
引用类型详解:

  强引用 (Strong Reference):
    - 创建: ResourceHandle<T> 构造、ConnectHardDependency() 调用
    - 计数: resource.strongRefs++
    - 语义: "我需要这个资源保持加载状态"
    - 释放: Handle 析构或 Release() → strongRefs--
    - 卸载保护: strongRefs > 0 时资源永不卸载

  弱引用 (Weak Reference):
    - 创建: WeakResourceHandle<T> 构造、ConnectSoftDependency() 调用
    - 计数: resource.weakRefs++
    - 语义: "我想知道这个资源何时被卸载，但我不阻止卸载"
    - 释放: WeakHandle 析构或 ReleaseWeak() → weakRefs--
    - 通知: 资源卸载时, 所有 WeakHandle 收到通知且变为 Invalid

WeakResourceHandle<T> API:
  WeakResourceHandle<Texture> weakTex = registry.GetWeak<Texture>(guid);

  weakTex.IsValid() → bool                    // 资源是否仍在内存
  weakTex.TryGet() → Result<T*>               // 尝试获取指针（可能返回 AssetNotReady）
  weakTex.OnInvalidated(callback)             // 资源卸载时的回调
  weakTex.Upgrade() → ResourceHandle<T>       // 升级为强引用（strongRefs++）
  weakTex.Downgrade() → WeakResourceHandle<T> // ResourceHandle 降级为弱引用

  典型用法 — 编辑器缩略图缓存:
    WeakResourceHandle<Texture> thumbnail = registry.GetWeak<Texture>(guid);
    // 缩略图不阻止纹理卸载。内存紧张时纹理被卸载, 缩略图自动失效。
    // 下次展开 Asset Browser 时重新加载。
```

### 延迟销毁（GPU 资源）

GPU 资源不能立即释放——GPU 可能仍在渲染中使用它们。采用帧延迟销毁机制：

```
GPU 资源释放流程:
  1. 用户调用 Unload(handle) 或 strongRefs 降为 0
  2. 资源进入 PendingDestroy 状态
  3. 资源加入 destructionQueue:
     destructionQueue[CurrentFrame + 2] ← oldGpuResource
  4. 渲染线程每帧处理 destructionQueue[CurrentFrame]:
     for gpuRes in queue:
         vkDestroyImage / vkDestroyBuffer / vkFreeMemory
  5. 资源从 AssetRegistry 移除

为何是 2-3 帧延迟:
  - Frame N:     资源最后一次使用（提交到 GPU Command Buffer）
  - Frame N+1:   GPU 执行 Command Buffer（可能在 Flight 中）
  - Frame N+2:   GPU 完成执行, 资源不再被引用 → 安全释放
  - 使用 Timeline Semaphore 检测 GPU 完成情况可缩短为 1 帧

配置:
  resource.gpuDestroyDelayFrames = 2   // CVar, 可调整为 1-3
```

### 资源泄漏检测

Debug 构建中追踪所有资源分配，检测泄漏：

```
Debug 构建泄漏检测:

  追踪数据结构:
    ResourceTracker:
      allocations: HashMap<UUID, AllocationInfo>
        AllocationInfo:
          guid: UUID
          type: ResourceType
          sizeBytes: uint64
          callstack: StackTrace        // 分配时的调用栈
          allocatedFrame: uint64
          strongRefs: uint32

  引擎关闭时检查:
    Platform::Shutdown() → ResourceSystem::Shutdown():
      for each entry in allocations:
        if entry.strongRefs > 0:
          LOG_ERROR("Resource leak detected!")
          LOG_ERROR("  GUID: {}", entry.guid)
          LOG_ERROR("  Type: {}", entry.type)
          LOG_ERROR("  Size: {} bytes", entry.sizeBytes)
          LOG_ERROR("  Allocated at frame: {}", entry.allocatedFrame)
          LOG_ERROR("  Remaining refs: {}", entry.strongRefs)
          LOG_ERROR("  Callstack: {}", entry.callstack)
      
      if leakCount > 0:
        DUCT_ASSERT(false, "{} resource leaks detected!", leakCount)

  运行时泄漏报告:
    resource.leaks   // 控制台命令, 列出所有 strongRefs > 0 的资源
```

### 未引用资源 GC

当资源 strongRefs == 0 但 weakRefs > 0 时，资源进入"GC 候选"状态。GC 系统定期回收这些资源：

```
GC 触发条件（任一满足）:
  1. 定时触发: 每 300 帧（5 秒 @60fps）
  2. 内存压力触发: memoryPressureLevel >= Level 2
  3. 手动触发: resource.gc 控制台命令

GC 回收流程:
  for each resource with strongRefs == 0:
    if resource.lastAccessFrame < CurrentFrame - kGCAgeThreshold:
      if resource.weakRefs == 0:
        → 立即卸载
      else:
        → 通知所有 WeakHandle (OnInvalidated)
        → 卸载

kGCAgeThreshold 配置:
  默认: 600 帧（10 秒 @60fps）
  避免: 刚释放强引用的资源被立即回收（调用方可能短时间内重新加载）

排除条件:
  - kAlwaysResident 标志
  - 当前在 HotReloadPending 状态
  - 仍在 GPU destructionQueue 中（PendingDestroy）
```

---

## Bundle 格式

Cook 后的运行时打包格式：

```
Bundle (.ductbundle):
┌─────────────────────────────────┐
│  Header                         │
│    magic: "DUBD"                │
│    version: uint32              │
│    resourceCount: uint32        │
│    resourceTableOffset: uint64  │
│    dependencyTableOffset: uint64│
│    flags: uint32                │
├─────────────────────────────────┤
│  Dependency Table               │
│    DependencyEntry[]:           │
│      resourceIndex: uint32      │
│      dependencyCount: uint32    │
│      dependencies: uint32[]     │  (索引到 Resource Table)
│      dependencyTypes: uint8[]   │  (0=Hard, 1=Soft)
├─────────────────────────────────┤
│  Resource Table                 │
│    ResourceEntry[]:             │
│      guid: UUID                 │
│      type: ResourceType enum    │
│      offset: uint64             │
│      size: uint64               │
│      compressedSize: uint64     │
│      flags: uint32              │
│      nameHash: uint32           │  (FNV-1a 哈希, 快速查找)
├─────────────────────────────────┤
│  Resource Blobs                 │
│    per-resource compressed data │
│    (zstd compressed)            │
└─────────────────────────────────┘
```

压缩：默认 zstd（快速解压 + 好压缩比），纹理单独压缩（BCn 不再二次压缩）。

### Bundle 标志位

```
Bundle Flags (32-bit):
  bit 0: kStreamable     — Bundle 内资源支持流式加载（Mip/LOD 分离存储）
  bit 1: kMemoryMapped   — Bundle 支持内存映射（文件直接映射到虚拟内存）
  bit 2: kEncrypted      — Bundle 已加密（发布版本）
  bit 3: kHasPrebuiltLOD — Bundle 包含预构建的 LOD 链
  bits 4-31: reserved
```

---

## VFS 集成

资源加载不直接访问文件系统，而是通过 VFS：

```
VFS:
  Mount("/assets/", "cooked/textures.bundle")
  Mount("/assets/", "cooked/meshes.bundle")
  Mount("/assets/", "cooked/shaders.bundle")
  Mount("/assets/", "cooked/audio.bundle")

// 资源系统
resources.Load<Texture>("/assets/textures/brick_albedo")  // VFS 自动查找
```

### VFS 与 Bundle 的协作

```
VFS 对 Bundle 的透明处理:
  1. 逻辑路径: "/assets/textures/brick_albedo"
  2. VFS 查找: 遍历所有已挂载的 Bundle → 检查 Resource Table
     - textures.bundle → nameHash match → 找到
  3. VFS 返回: Bundle 内部偏移 + Bundle 文件句柄
  4. Resource 系统: 读取 Blob + 解压 + 创建 GPU 资源

多 Bundle 优先级:
  若同一资源在多个 Bundle 中存在:
    - 按 Mount 顺序, 先挂载的 Bundle 优先级更高
    - 编辑器挂载开发 Bundle 优先于 Cooked Bundle
    - 允许 mod/override 机制: Mount("/mods/", "mod.bundle") 后挂载
```

---

## Resource Error Recovery（资源错误恢复）

上一节"加载失败处理"定义了核心错误返回机制。本节扩展运行时错误恢复策略。

### 错误分类与恢复策略

| 错误类别 | ErrorCode | 可恢复? | 恢复策略 |
|---------|----------|---------|---------|
| **FileNotFound** | `AssetNotFound` | 否 | 报告错误, 不自动回退 |
| **FileCorrupted** | `AssetCorrupted` | 部分 | 尝试解析未损坏部分 → 报告损坏的 Blob |
| **BundleCorrupted** | `BundleHeaderCorrupted` / `BundleTableCorrupted` | 否（Bundle 级别） | 拒绝加载整个 Bundle |
| **PartialBundleCorruption** | `BundleBlobCorrupted` | 是 | 跳过损坏 Blob, 加载其余资源 |
| **OutOfMemory** | `AllocationFailed` | 是（降级） | 降级纹理 Mip / 网格 LOD 后重试 |
| **GPUResourceCreateFailed** | `GPUResourceError` | 是（降级） | 使用 CPU 端占位资源 + 标记 GPU 失败 |
| **DependencyNotFound** | `DependencyMissing` | 部分 | Hard 依赖失败 → 主资源也失败; Soft 依赖失败 → 主资源标记 but 继续 |
| **TransientIOError** | `IOTransient` | 是（重试） | 指数退避重试, 最多 3 次 |
| **CircularDependency** | `CircularDependency` | 否 | Cook 阶段应已检测; 运行时检测到则拒绝加载 |

### 部分 Bundle 损坏恢复

```
场景: Bundle 文件中大部分资源完好, 个别 Blob 损坏

恢复流程:
  1. 验证 Bundle Header（magic + version）
     → Header 损坏 → 拒绝整个 Bundle (无法定位 Resource Table)
  
  2. 验证 Resource Table:
     → Table 损坏 → 拒绝整个 Bundle
  
  3. 对于每个 ResourceEntry:
     尝试读取 Blob:
       a. zstd 解压 → CRC 校验
       b. 若校验通过 → 正常加载
       c. 若校验失败 → 标记此资源为 Corrupted
          → AssetEntry.flags |= kCorrupted
          → 记录到 damagedResources[]
          → 继续加载其余资源
  
  4. 返回结果:
     Result<BundleLoadReport>:
       loadedCount: uint32
       corruptedCount: uint32
       damages: { guid, errorCode, message }[]
       
     LOG_ERROR("Bundle {} loaded: {} ok, {} corrupted",
               bundleName, loadedCount, corruptedCount)
```

### 缺失依赖的回退链

当 Soft 依赖不可用时，提供有意义的降级：

```
Soft 依赖缺失降级链:

  Material 缺少 Emissive Texture (Soft):
    → emissiveColor 参数仍有效 → 材质可用（仅无发光效果）
    
  Material 缺少 Normal Texture (Hard):
    → 使用默认法线 (0,0,1) → 材质部分可用（仅无凹凸细节）
    → LOG_WARN（因 Normal 不是 Soft 但属于可降级的 Hard 依赖）
    
  Mesh 缺少 LOD3 (Soft):
    → 使用 LOD2 替代（较远距离时三角形数偏高但可用）
    → LOG_INFO("LOD3 missing for mesh X, using LOD2 fallback")

降级链配置（资源类型特定）:
  Texture:  缺失 Albedo → 使用灰色纹理 (r=0.5, g=0.5, b=0.5)
  Texture:  缺失 Normal → 使用平坦法线纹理 (r=0.5, g=0.5, b=1.0)
  Texture:  缺失 Roughness → 使用全白纹理 (r=1.0)
  Material: 缺失参数 → 使用 Material 类型的默认值
  Mesh:     缺失任一级别 LOD → 使用上一级 LOD 近似

这些降级纹理（灰色、平坦法线、白色）是在引擎 Core Assets 中定义的，
不同于编辑器的 ErrorTexture（粉红纹理用于可视化缺失资源）。
```

### 瞬态 I/O 错误重试

```
重试策略:
  最大重试次数: 3
  重试间隔: 指数退避（100ms, 300ms, 900ms）
  退避算法: baseDelay * (2 ^ attempt) + jitter

重试流程:
  LoadAsync<T>(guid):
    1. VFS Read → Result<Buffer>
    2. if Err(IOTransient) && attempt < maxRetries:
         scheduleRetry(guid, attempt + 1)  // 后台 Job 延时重试
         return  // 不立即返回失败
    3. if Err(IOTransient) && attempt >= maxRetries:
         return Err(ErrorCode::IOTransient, "Failed after {} retries", maxRetries)

可重试的错误:
  - 磁盘读取超时
  - 文件被锁定（临时文件被占用 → 等一会再试）
  - 网络文件系统临时不可达

不可重试的错误:
  - 文件不存在（重试无意义）
  - 权限拒绝
  - Bundle 格式错误
```

---

## Resource Statistics & Debugging（资源统计与调试）

### 控制台命令

```
资源系统控制台命令:

  resource.list [filter]
    列出所有已加载资源
    过滤器: type=<Texture|Mesh|Shader|...> state=<Ready|Loading|Failed>
    示例:
      > resource.list type=Texture state=Ready
      [0] brick_albedo.ducttexture     GUID:550e8400...  8MB GPU   Ready
      [1] brick_normal.ducttexture     GUID:550e8401...  8MB GPU   Ready
      [2] grass_albedo.ducttexture     GUID:550e8402...  4MB GPU   Ready
      Total: 3 textures, 20MB GPU

  resource.stats
    显示资源系统的全局统计
    示例:
      > resource.stats
      Resource System Statistics
      ═══════════════════════════
      Loaded Resources:  247
        Texture:    142 (1.2 GB GPU, 0.3 GB CPU)
        Mesh:        45 (0.8 GB GPU, 0.4 GB CPU)
        Material:    32 (0.01 GB CPU)
        Shader:      18 (0.05 GB GPU)
        Animation:    8 (0.1 GB CPU)
        Audio:        2 (0.02 GB CPU)
      Loading:           3 (Medium: 2, High: 1)
      Failed:            1 (check resource.errors)
      Cache Hit Rate:   94.3%
      Avg Load Time:    2.3ms (Texture), 15.7ms (Mesh)
      Memory Budget:    1024MB CPU / 2048MB GPU
      Memory Used:      576MB CPU / 1523MB GPU
      Memory Pressure:  Level 1 (Elevated)
      Bundles Loaded:   4 / 12 available
      HotReload:        Enabled (Editor mode)

  resource.deps <GUID-or-path> [depth=2]
    显示资源的依赖树（见"依赖图可视化"章节）

  resource.top <N=10>
    显示内存占用最高的 N 个资源
    示例:
      > resource.top 5
      Top 5 by GPU Memory:
      1. terrain_atlas.ducttexture    GUID:...  256MB  (Terrain)
      2. skybox_cubemap.ducttexture   GUID:...  128MB  (Sky)
      3. character_mesh.ductmesh      GUID:...   96MB  (Player)
      4. building_set.ductmesh        GUID:...   64MB  (Level)
      5. particle_atlas.ducttexture   GUID:...   48MB  (VFX)

  resource.errors
    列出当前所有加载失败的资源及其错误信息
    示例:
      > resource.errors
      Failed Resources (1):
      missing_texture.ducttexture  GUID:xxx  Error: FileNotFound
        ↑ Referenced by: enemy_material.ductmaterial (GUID:yyy)

  resource.gc
    手动触发垃圾回收（回收 strongRefs == 0 的资源）

  resource.reload <GUID-or-path>
    手动触发单个资源的热重载
```

### 内存占用按类型分解

```
资源内存统计的数据结构:

  ResourceMemoryStats:
    byType: map<ResourceType, TypeMemoryStats>
      TypeMemoryStats:
        count: uint32                // 加载数量
        cpuBytes: uint64             // CPU 内存
        gpuBytes: uint64             // GPU 内存
        avgSize: uint64              // 平均大小
        maxSize: uint64              // 最大单个资源
        streamingBytes: uint64       // 流式部分（未完整加载的 Mip/LOD）
        peakCpuBytes: uint64         // 历史峰值
        peakGpuBytes: uint64         // 历史峰值

    totals:
      totalCpuBytes: uint64
      totalGpuBytes: uint64
      totalStreamingBytes: uint64
    
    memoryPressure:
      currentLevel: MemoryPressureLevel
      cpuUsageRatio: float           // 0.0 ~ 1.0
      gpuUsageRatio: float

  // API
  registry.GetMemoryStats() → ResourceMemoryStats
```

### 加载耗时追踪

```
加载计时统计:

  LoadTimingStats:
    byType: map<ResourceType, TimingStats>
      TimingStats:
        avgLoadMs: float             // 平均加载时间（毫秒）
        minLoadMs: float             // 最快
        maxLoadMs: float             // 最慢
        p50LoadMs: float             // 中位数
        p95LoadMs: float             // 95th 百分位
        p99LoadMs: float             // 99th 百分位
        avgIOMs: float               // 其中 I/O 部分的时间
        avgDecompressMs: float       // 其中解压部分的时间
        avgGPUUploadMs: float        // 其中 GPU 上传部分的时间
        sampleCount: uint64

    slowestResources: LoadRecord[]   // 最近最慢的加载记录
      LoadRecord:
        guid: UUID
        path: string
        type: ResourceType
        loadMs: float
        frame: uint64
        breakdown: { ioMs, decompressMs, gpuUploadMs }

  控制台命令:
    resource.loadtimes type=Mesh    // 按类型显示加载时间统计
    resource.slowest 10            // 显示最近最慢的 10 个加载
```

### 编辑器资源可视化

编辑器提供资源系统的可视化面板，用于调试和分析：

```
Resource Visualizer 面板功能:

  1. 资源列表视图 (Resource List View):
     - 可排序的表格: Name, Type, State, CPU Mem, GPU Mem, Refs, Last Access
     - 过滤器: 类型、状态、Bundle、名称搜索
     - 点击行 → 选中资源, 显示详情

  2. 资源详情面板 (Resource Detail Panel):
     - 基本信息: GUID, Path, Type, State, Version
     - 内存饼图: CPU vs GPU, 加载部分 vs 流式部分
     - 引用信息: Strong Refs count, Weak Refs count, Dependents list
     - 依赖树可视化（如"依赖图可视化"章节所述）
     - 加载历史: 时间线显示加载时间的变化

  3. 内存概览 (Memory Overview):
     - 按类型分组的柱状图（CPU + GPU 内存）
     - 内存使用时间线（过去 N 帧）
     - 内存预算使用率仪表盘
     - 内存压力级别指示器

  4. Bundle 浏览器 (Bundle Browser):
     - 所有已加载 Bundle 的列表
     - 每个 Bundle 内的资源列表（包括未加载的）
     - Bundle 大小和压缩比

  5. 热重载日志 (HotReload Log):
     - 最近热重载的时间和资源
     - 热重载失败的错误日志
     - 热重载耗时
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| 128-bit UUID 标识资源（非路径） | 路径变化时引用不失效；支持重命名和移动；多项目共享无冲突 |
| 两级缓存（L1 GPU + L2 CPU 内存） | L1 零延迟（已在 VRAM），L2 快速回退（内存热缓存），L3 磁盘兜底 |
| zstd 压缩（非 LZ4） | zstd 压缩比显著优于 LZ4（~2x），解压速度可接受；纹理 BCn 不再二次压缩 |
| 异步加载 + 优先级队列 | 主线程不被 I/O 阻塞；距离优先级确保近景资源优先加载 |
| GPU 资源在渲染线程创建 | 遵循 Vulkan 线程安全模型；避免 Worker 线程直接操作 VkDevice |
| 引用计数自动卸载 | 无手动释放，无悬垂指针；延迟 2-3 帧释放 GPU 资源确保 GPU 完成使用 |
| 显式错误返回（不自动回退） | 引擎核心 `Get<T>()` 失败返回 `Err`，不提供默认贴图/模型；编辑器层可显式 `UnwrapOr(ErrorTexture)` 做可视化回退。静默回退掩盖真实问题，使资产管线 bug 难以发现 |
| 三阶段管线（Import→Cook→Runtime） | 职责分离：Import 处理格式多样性，Cook 处理平台优化，Runtime 只负责加载。Import/Cook 永远不触碰运行时内存 |
| .ductasset 作为中间格式 | Editor 需要快速预览而不必执行完整 Cook。.ductasset 保留元数据供 Editor 检查 |
| .ductbundle 作为运行时唯一格式 | 单一二进制 Blob，支持内存映射，GPU-ready。运行时无解析开销 |
| Import/Cook 作为离线工具运行，不在引擎进程内 | 避免在运行时中附带重型库（Assimp、压缩器等）。安全性：不受信的源资产永远不触碰引擎运行时内存 |
| 依赖图在 Cook 阶段构建、运行时维护 | Cook 阶段解析所有引用关系、检测循环依赖；运行时依赖图支持自动加载、热重载级联、引用计数管理；分离关注点 |
| GUID 跨资源引用而非指针 | 资源可独立加载和卸载；引用不因内存地址变化而失效；支持编辑器中的资源替换（替换后引用自动指向新 GUID） |
| 资源组原子加载 | 逻辑上不可分割的一组资源（角色 = 骨骼 + 网格 + 动画）要么全部可用要么都不加载；避免部分加载导致的渲染错误或崩溃 |
| Hard/Soft 依赖分离 | Hard 依赖保证核心功能完整；Soft 依赖允许渐进增强和可选功能；内存紧张时 Soft 依赖资源优先淘汰 |
| Mip/LOD 流式加载 | 大型纹理和网格不需要一次性全部在内存；根据相机距离动态加载精度；大幅降低内存占用而视觉质量损失最小 |
| 内存压力分级响应 | 分级响应比二元阈值更平滑；Level 1 时用户无感知；Level 2-3 时保障引擎不崩溃（牺牲质量保稳定性） |
| 热重载在编辑器和开发版中的不同策略 | 编辑器需要即时反馈（同步 PSO 重建可接受）；Runtime 开发版要避免卡顿（异步重建） |
| 延迟 GPU 资源销毁 | Vulkan 的异步执行模型——提交到 Command Buffer 后 GPU 可能仍未完成执行；等待数帧确保安全 |
| Resource Handle 状态机 | 显式状态比隐式的 "ready-or-not" 更可靠；调用方可精确查询加载状态、处理中间态（Loading/HotReloading）；避免竞态条件 |
| 资产发现延迟到首次加载 | 启动时仅扫描 Bundle Header（O（Bundle 数量）、非 O（资源总数））；大型项目有数千资源 → 启动快；仅加载时按需创建 GPU 资源 |
| 编辑器资源可视化面板 | 资源管理是复杂系统，可视化调试（依赖图、内存分解、加载历史）比纯控制台命令更直观；编辑器内建面板降低调试难度 |

---

## 被依赖

- `03c-rendering-scene.md` — 渲染通过 Resource Handle 引用纹理/Mesh
- `05-scene-world.md` — 场景 Component 持有 Resource Handle
- `duct_gpu_upload` (L2b) — CPU 资源→GPU Buffer 上传胶水（MeshResource → GpuMeshBuffers），消费已解析/已取得的 CPU 侧资源，不让 Resource 反向依赖 Rendering
- `07-physics.md` — 物理碰撞 mesh 作为资源
- `08-animation.md` — 动画数据作为资源
- `09-audio.md` — 音频作为资源
- `11-editor.md` — 编辑器 Asset Browser 管理资源
- `10-scripting.md` — Lua 脚本通过 Resource API 加载和引用资源
- `13-runtime-ui.md` — UI 系统加载字体纹理和 Atlas 资源
- `30-debugging.md` — 资源调试命令（resource.list, resource.stats 等）通过调试控制台暴露
