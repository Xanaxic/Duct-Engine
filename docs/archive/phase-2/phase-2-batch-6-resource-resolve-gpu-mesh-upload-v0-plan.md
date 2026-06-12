# Phase 2 Batch 6 — Resource Resolve + GPU Mesh Upload v0 实施计划

> 创建日期：2026-05-04
> 基线：Phase 2 Batch 5 完成后 CTest 注册 90 个，87 个默认启用，3 个 GPU/window integration 测试默认 disabled；Batch 6 完成后当前 CTest 注册 93 个，89 个默认启用，4 个 GPU/window integration 测试默认 disabled。
> 目标：让 `ResourceRef<T>` 可以安全 resolve 到 `ResourceHandle<T>`，并让程序化 `MeshResource` 可以上传成 RHI vertex/index buffer。
> Review 状态：已按三轮 review 收紧到可执行规格；实现时以本文约束为准。

---

## Review 结论

| 轮次 | 重点 | 发现 | 修订 |
|------|------|------|------|
| Round 1 | 真实 API 校准 | 原计划假设 `ResolveRef<MeshResource>()` 可通过 `ResourceRegistry::Load<MeshResource>()` 成功，但当前 `MeshResource::LoadFromBytes()` 固定返回 `InvalidData` | 新增 `ResourceRegistry::RegisterLoaded<T>()`，用于程序化资源进入 registry，解决 Batch 6 的 MeshResource resolve 成功路径 |
| Round 2 | GPU/RHI 可执行性 | RHI/GPU Bridge API 名称基本正确，但测试目录、CMake 接入和 GPU 测试归属不贴合现有 repo | 新模块放入 `engine/rendering/gpu_upload/`，单测放 `tests/unit/rendering/`，真实 GPU 测试放 `tests/integration/rendering/` 并默认 disabled |
| Round 3 | 缓存、回滚、边界 | 原 `ResolveRef()` 永远走 Load 会反复增加 ResourceRegistry refcount；上传失败回滚缺少默认单测规格；include-boundary 未覆盖新模块 | `ResolveRef()` 先验证 cached handle；添加 mock RHIDevice 单测覆盖成功和回滚；更新 include-boundary checker 规则 |
| Round 4 | 技术债压缩 | `ResourceRef<T>` 是可复制的序列化值类型，不能暗中拥有 refcount；`GpuMeshBuffers` 若可拷贝会制造双重释放/泄漏风险；mesh buffer usage 若只给 Vertex/Index，后续 Visibility Buffer shader 读取会返工 | 新增 `ResourceRegistry::FindLoaded<T>()`，`ResolveRef<T>()` 的 cache 是 weak lookup，不按 ResourceRef 拷贝数增加 refcount；`GpuMeshBuffers` 改为非拷贝、可移动、显式 `DestroyMeshBuffers()`；vertex/index buffer 预留 `Storage` usage |
| Round 5 | SubMesh 与上传验证 | 空 `MeshResource::subMeshes` 语义未定义会把分支推给 Scene Renderer；submesh 起点未约束可能切到 triangle-list 中间；mock 单测不校验上传字节会漏掉 stride/size/offset bug | 空 submeshes 上传时合成一个全量 `GpuSubMeshRange`；submesh `indexOffset` 和 `indexCount` 都要求 3 对齐；mock device 必须记录 staging 写入与 copy 结果并断言 vertex/index bytes 与源数据一致 |

**最终判断：** 本批次可以推进。它比单纯资源增强更有推进价值，也没有直接跳到 Scene Renderer 的依赖爆炸。核心风险是 `ResourceRegistry::RegisterLoaded<T>()` / `FindLoaded<T>()` 的生命周期语义、GPU upload 失败回滚，以及新模块边界。

---

## 0. 动机

Batch 5 之后，引擎可以定义 CPU 侧资源身份：

```
MeshRenderer.meshRef
  -> ResourceRef<MeshResource>
  -> AssetId 可序列化
```

但它还不能稳定进入运行时渲染路径：

```
当前缺口：
  ResourceRef<MeshResource> 不能可靠变成 ResourceHandle<MeshResource>
  MeshResource 不能上传成 RHI Buffer
```

Batch 6 的终点：

```
AssetId
  -> ResolveRef<MeshResource>()
  -> ResourceHandle<MeshResource>
  -> ResourceRegistry::Get<MeshResource>()
  -> UploadMeshBuffers()
  -> GpuMeshBuffers { vertexBuffer, indexBuffer, subMeshes, boundingBox }
```

本批次不发 draw call，不做 Camera，不做 Scene Renderer。它只交付 Scene Renderer 需要的资源解析和 GPU mesh buffer 基础。

---

## 1. 架构决策

### 1.1 新增 `duct_gpu_upload` 模块

新增路径：

```
engine/rendering/gpu_upload/
  CMakeLists.txt
  gpu_upload.cpp
  mesh_upload.h
  mesh_upload.cpp
```

新增 target：

```
duct_gpu_upload
```

职责：
- CPU resource -> RHI/GPU bridge 的转换胶水
- v0 只支持 `MeshResource -> GpuMeshBuffers`
- 不拥有 GPU buffer 生命周期
- 不知道 Scene、ECS、Serialization

依赖：

```
duct_gpu_upload
  -> duct_core
  -> duct_resource
  -> duct_gpu_bridge
  -> duct_rhi
```

边界说明：
- `duct_resource` 保持 CPU-only，不新增 rendering 依赖。
- `duct_gpu_bridge` 仍然不 include Resource。
- `duct_gpu_upload` 是上层 glue target，允许 include Resource + GPU Bridge + RHI。
- 新模块必须加入 `tools/check_include_boundaries.py`，禁止 include Vulkan backend、Platform、ECS、Scene、Serialization。

### 1.2 Resolve 放在独立 header

`ResourceRef<T>` 仍然是轻量值类型，不引入 `AssetRegistry` 或 `ResourceRegistry`。

新增：

```
engine/resource/resource_ref_resolve.h
```

职责：
- 提供 `ResolveRef<T>()` 自由函数
- include `resource_ref.h`、`asset_registry.h`、`resource_registry.h`、`resource_traits.h`
- 只被需要 resolve 的调用方 include

### 1.3 先补程序化资源注册

当前 v0 的 `MeshResource`、`MaterialResource`、`TextureResource` 都只支持程序化构造，`LoadFromBytes()` 返回 `InvalidData`。如果只实现 `ResolveRef<T>() -> ResourceRegistry::Load<T>(path)`，`ResolveRef<MeshResource>()` 在本批次无法成功。

因此 Batch 6 必须先新增：

```
ResourceRegistry::RegisterLoaded<T>(std::string_view path, T resource)
```

它把已经构造好的 CPU resource 放入 `ResourceRegistry`，使用同一套 path cache、handle、generation、refcount、Unload 语义。随后 `ResolveRef<MeshResource>()` 会先通过 `FindLoaded<MeshResource>(path)` 命中已注册资源并返回 handle，不会走 `LoadFromBytes()`。

### 1.4 所有权边界必须固定

`ResourceRef<T>` 必须保持纯数据语义：
- `assetId` 是持久身份。
- `cachedHandle` 是 weak runtime cache，只用于减少重复查表。
- `ResourceRef<T>` 复制、移动、序列化、反序列化时不改变 ResourceRegistry refcount。
- 不给 `ResourceRef<T>` 增加析构、RAII、强引用释放或生命周期回调。

`ResolveRef<T>()` 是解析/查找工具，不是资源驻留所有者。它可以在资源缺失时通过 `Load<T>()` 触发 v0 同步加载，但不能因为同一个 `AssetId` 出现在多个组件里就额外增加 refcount。后续 Scene Renderer 的资源驻留、GPU buffer cache、场景卸载释放策略应由单独的 `ResourceResidency` / renderer cache 类负责，不能塞进 `ResourceRef<T>`。

---

## 2. Resource API 设计

### 2.1 AssetRegistry::GetRegisteredTypeHash

文件：

```
engine/resource/asset_registry.h
engine/resource/asset_registry.cpp
```

新增 API：

```cpp
[[nodiscard]] auto GetRegisteredTypeHash(duct::core::AssetId assetId) const
    -> duct::Result<std::uint64_t>;
```

错误语义：
- `assetId.IsNull()` -> `Err(ErrorCode::InvalidData)`
- missing id -> `Err(ErrorCode::AssetNotFound)`
- success -> registered `typeHash`

现有 `RegisterAsset()` / `GetPath()` / `Unregister()` 语义不变。

### 2.2 ResourceRegistry::RegisterLoaded<T>

文件：

```
engine/resource/resource_registry.h
```

新增模板 API：

```cpp
template <typename T>
[[nodiscard]] auto RegisterLoaded(std::string_view path, T resource)
    -> Result<ResourceHandle<T>>;
```

语义：
1. `T` 必须继承 `ResourceBase`，且 move-constructible。
2. 路径走现有 `NormalizeResourcePath()`。
3. `resource.GetTypeHash()` 必须等于 `ResourceTraits<T>::GetTypeHash()`，否则 `ResourceTypeMismatch`。
4. normalized path 已存在：
   - 已存在资源 typeHash 与 `T` 相同 -> `AlreadyExists`
   - 已存在资源 typeHash 与 `T` 不同 -> `ResourceTypeMismatch`
5. 成功时分配或复用 slot：
   - `slot.base = std::make_unique<T>(std::move(resource))`
   - `slot.path = normalizedPath`
   - `slot.base->SetState(ResourceState::Ready)`
   - `slot.base->AddRef()`
   - `pathIndex_[normalizedPath] = slotIdx`
   - `++loadedCount_`
   - return `{ToHandleIndex(slotIdx), slot.generation}`

为什么不改 `Load<T>()`：
- `Load<T>()` 继续负责 VFS bytes -> `ResourceTraits<T>::LoadFromBytes()`
- `RegisterLoaded<T>()` 只负责程序化/测试/后续 importer 输出的内存资源进入 registry
- 二者共享 `pathIndex_`，所以 `Load<T>(samePath)` 会命中已注册资源并返回同一个 handle，同时按现有逻辑 `AddRef()`

测试要求：
- `RegisterLoaded<RawData>()` 成功，`Get()` 可读
- `RegisterLoaded<MeshResource>()` 成功，`Get()` 可读
- duplicate same type -> `AlreadyExists`
- duplicate different type -> `ResourceTypeMismatch`
- invalid path -> `InvalidPath`
- wrong resource type hash -> `ResourceTypeMismatch`（可用测试专用 ResourceBase 派生类型覆盖）
- `RegisterLoaded<T>()` 后 `FindLoaded<T>()` 可返回同一 handle，且不增加 refcount

### 2.3 ResourceRegistry::FindLoaded<T>

文件：

```
engine/resource/resource_registry.h
```

新增模板 API：

```cpp
template <typename T>
[[nodiscard]] auto FindLoaded(std::string_view path) const
    -> Result<ResourceHandle<T>>;
```

语义：
1. 路径走现有 `NormalizeResourcePath()`。
2. normalized path 不存在 -> `ResourceNotFound`。
3. path 存在但 typeHash 与 `T` 不同 -> `ResourceTypeMismatch`。
4. slot 存在但资源不是 Ready -> `ResourceNotLoaded`。
5. success -> 返回 `{index, generation}`，不调用 `AddRef()`。

为什么必须新增：
- `Load<T>()` 当前兼具“加载”和“增加 refcount”语义。
- `ResolveRef<T>()` 需要弱缓存查找；如果每个 `ResourceRef` 都调用 `Load<T>()`，同一 asset 被多个组件引用时 refcount 会随组件数量膨胀。
- `FindLoaded<T>()` 把“查是否已驻留”和“取得强引用”拆开，后续做 ResourceResidency / Scene Renderer cache 时不用重构 `ResourceRef<T>`。

测试要求：
- loaded path -> success
- missing path -> `ResourceNotFound`
- wrong type -> `ResourceTypeMismatch`
- repeated `FindLoaded<T>()` 不增加 refcount：`Load<T>()` 一次 + `FindLoaded<T>()` 两次后，`Unload(handle)` 一次应使 `GetLoadedCount()` 归零

### 2.4 ResolveRef<T>

文件：

```
engine/resource/resource_ref_resolve.h
```

API：

```cpp
namespace duct::resource {

template <typename T>
[[nodiscard]] auto ResolveRef(ResourceRef<T>& ref,
                              const AssetRegistry& assets,
                              ResourceRegistry& resources)
    -> Result<ResourceHandle<T>>;

} // namespace duct::resource
```

行为顺序必须固定：

1. `ref.IsNull()` -> `Err(ErrorCode::InvalidData)`
2. `auto cached = ref.GetCachedHandle()`
3. 如果 `resources.IsValid<T>(cached)` -> return cached，不调用 `Load<T>()`
4. 如果 cached 非 null 但已失效 -> `ref.InvalidateCache()`，继续完整 resolve
5. `registeredType = assets.GetRegisteredTypeHash(ref.assetId)`
6. 如果 missing/null -> 透传 `InvalidData` / `AssetNotFound`
7. 如果 `registeredType != ResourceTraits<T>::GetTypeHash()` -> `Err(ErrorCode::ResourceTypeMismatch)`
8. `path = assets.GetPath(ref.assetId)`，失败时透传
9. `loaded = resources.FindLoaded<T>(path)`
10. 如果 `loaded` 成功：`ref.CacheHandle(loadedHandle)` 并 return
11. 如果 `loaded` 失败且错误不是 `ResourceNotFound`：透传错误
12. `handle = resources.Load<T>(path)`，失败时透传
13. `ref.CacheHandle(handle)`
14. return handle

为什么必须先检查 cache：
- `ResourceRegistry::Load<T>()` 对同一路径会增加 refcount。
- 如果 `ResolveRef()` 每次都调用 `Load<T>()`，反复 resolve 会造成 refcount 膨胀，调用方一次 `Unload()` 无法释放资源。

为什么还要 `FindLoaded<T>()`：
- 两个不同 `ResourceRef<T>` 指向同一 `AssetId` 时，它们的 cache 独立。
- 第二个 ref 首次 resolve 时如果直接 `Load<T>()`，仍会增加 refcount。
- 先 `FindLoaded<T>()` 可以让 resolve 成为 weak lookup；同一资源已驻留时不会因为组件数量增长而改变生命周期。

测试要求：
- null ref -> `InvalidData`
- missing asset id -> `AssetNotFound`
- type mismatch -> `ResourceTypeMismatch`
- `ResolveRef<RawData>()` 从 VFS 成功，cache 写入
- `ResolveRef<MeshResource>()` 命中 `RegisterLoaded<MeshResource>()` 成功
- same ref repeated resolve 命中 cache，不二次增加 refcount：连续 resolve 两次后，`Unload(handle)` 一次应使 `GetLoadedCount()` 归零
- two refs same AssetId 不按 ref 数增加 refcount：两个 `ResourceRef<T>` 首次 resolve 同一 asset 后，`Unload(handle)` 一次应使 `GetLoadedCount()` 归零
- copied ref 的 cached handle 是 weak cache：复制已 resolve 的 `ResourceRef<T>` 后，释放资源再 resolve 副本，应先 invalidate stale cache 再重新 resolve
- stale cached handle 会 invalidate 并重新 resolve，返回新 generation handle
- `MeshResource` 未通过 `RegisterLoaded()` 且 `LoadFromBytes()` 失败时，错误透传 `InvalidData`

---

## 3. GPU Upload API 设计

### 3.1 GpuMeshBuffers

文件：

```
engine/rendering/gpu_upload/mesh_upload.h
```

```cpp
namespace duct::gpu_upload {

struct GpuSubMeshRange {
    std::uint32_t indexOffset = 0;
    std::uint32_t indexCount = 0;
    std::uint32_t materialSlot = 0;
};

struct GpuMeshBuffers {
    GpuMeshBuffers() = default;
    GpuMeshBuffers(const GpuMeshBuffers&) = delete;
    auto operator=(const GpuMeshBuffers&) -> GpuMeshBuffers& = delete;
    GpuMeshBuffers(GpuMeshBuffers&& other) noexcept;
    auto operator=(GpuMeshBuffers&& other) noexcept -> GpuMeshBuffers& = delete;

    duct::rhi::BufferHandle vertexBuffer{};
    duct::rhi::BufferHandle indexBuffer{};
    std::uint32_t vertexCount = 0;
    std::uint32_t indexCount = 0;
    std::vector<GpuSubMeshRange> subMeshes{};
    duct::math::AABB boundingBox{};
};

void DestroyMeshBuffers(duct::rhi::RHIDevice& device, GpuMeshBuffers& buffers) noexcept;

} // namespace duct::gpu_upload
```

约束：
- `GpuMeshBuffers` 是显式生命周期的唯一 handle bundle：不自动析构 GPU 资源，但不可拷贝，避免同一组 handles 被多个对象销毁。
- 调用方负责最终调用 `DestroyMeshBuffers(device, buffers)`。
- `DestroyMeshBuffers()` 对 invalid handles 安全，销毁后必须把 `buffers` reset 为默认值。
- move construction 必须转移 handles，并把 moved-from 的 handles 清空，避免 moved-from 后误 destroy。
- move assignment 默认禁止：该类型没有 `RHIDevice`，无法在覆盖已有 handles 前安全释放旧资源。
- v0 索引格式固定为 `uint32_t`，不加 `IndexFormat` 字段。
- `subMeshes` 非空时从 `MeshResource::SubMesh` 拷贝。
- `MeshResource::GetSubMeshes()` 为空时，`UploadMeshBuffers()` 必须合成一个全量 range：`{indexOffset = 0, indexCount = mesh.GetIndices().size(), materialSlot = 0}`。这样 Scene Renderer v0 可以统一遍历 `GpuMeshBuffers::subMeshes`，不需要为“无 submesh”写额外分支。
- `boundingBox` 从 `MeshResource::GetBoundingBox()` 拷贝。

### 3.2 ValidateMeshForUpload

API：

```cpp
[[nodiscard]] auto ValidateMeshForUpload(const duct::resource::MeshResource& mesh)
    -> duct::Result<void>;
```

检查项：
- `mesh.GetFormat() == MeshVertexFormat::StaticPbr`
- `mesh.GetVertices()` 非空
- `mesh.GetIndices()` 非空
- vertex span size 和 index span size 都必须 `<= std::numeric_limits<std::uint32_t>::max()`，不要只依赖 `MeshResource::GetVertexCount()` / `GetIndexCount()` 的 debug assert
- index count 必须是 3 的倍数；v0 明确上传 triangle list
- `sizeof(StaticMeshVertex) == 48` 用 `static_assert` 保证，不做不可达的 runtime stride mismatch 测试
- vertex byte size / index byte size 必须用 checked multiplication 计算，不能让 `size_t` 或 `uint64_t` wrap 后进入 `BufferDesc::size`
- 对每个 submesh 做 checked range 校验：用 `std::uint64_t end = indexOffset + indexCount`，确保 `end <= mesh.GetIndices().size()`
- 每个 submesh 的 `indexOffset` 和 `indexCount` 都必须是 3 的倍数。严格来说 GPU draw 的 `firstIndex` 可以从任意位置开始，但 Duct v0 把 index buffer 定义为全局 triangle-list；submesh range 必须落在 triangle 边界，避免 importer/test 把材质区间切到半个三角形中。

错误码统一：
- invalid/unsupported mesh data -> `ErrorCode::InvalidData`

注意：
- 当前 `MeshVertexFormat` 只有 `StaticPbr`，format check 是未来兼容 guard；不要为了测试它而构造非法 enum 值或破坏对象不变量。
- `MeshResource` 构造函数已用 `DUCT_ASSERT` 检查 submesh 范围，但 release 下 assert 可能关闭，所以 upload 入口仍应防御性校验。

### 3.3 UploadMeshBuffers

API：

```cpp
[[nodiscard]] auto UploadMeshBuffers(duct::rhi::RHIDevice& device,
                                     duct::gpu::GPUResourceBridge& bridge,
                                     const duct::resource::MeshResource& mesh)
    -> duct::Result<GpuMeshBuffers>;
```

实现步骤：

1. `ValidateMeshForUpload(mesh)`，失败则直接返回错误。
2. 取得 spans：
   - `auto vertices = mesh.GetVertices();`
   - `auto indices = mesh.GetIndices();`
   - `auto vertexBytes = std::as_bytes(vertices);`
   - `auto indexBytes = std::as_bytes(indices);`
3. 创建 GPU-only vertex buffer：
   - `BufferUsage::Vertex | BufferUsage::Storage | BufferUsage::TransferDst`
   - `MemoryUsage::GpuOnly`
   - `debugName = "mesh_vertex_buffer"`
4. 创建 GPU-only index buffer：
   - `BufferUsage::Index | BufferUsage::Storage | BufferUsage::TransferDst`
   - `MemoryUsage::GpuOnly`
   - `debugName = "mesh_index_buffer"`
5. 用 `GPUResourceBridge::UploadBuffer()` 上传 vertex bytes。
6. 用 `GPUResourceBridge::UploadBuffer()` 上传 index bytes。
7. 拷贝或合成 subMeshes，拷贝 boundingBox/count，返回 `GpuMeshBuffers`。

失败回滚：
- vertex buffer 创建失败：直接返回错误
- index buffer 创建失败：destroy vertex 后返回错误
- vertex upload 失败：destroy vertex + index 后返回错误
- index upload 失败：destroy vertex + index 后返回错误
- 回滚实现可以使用内部小 helper，但成功路径返回后只能由 `DestroyMeshBuffers()` 统一释放

实现注意：
- 不使用 Vulkan backend 头文件。
- 不调用 command list 或 draw API。
- 不创建 descriptor/pipeline/material state。
- 不把失败后已销毁的 handle 返回给调用方。
- 不把 `GpuMeshBuffers` 设计成可复制 POD；一旦可复制，后续 renderer cache 很容易产生重复释放。
- `Storage` usage 是为了兼容后续 Visibility Buffer / shader-side vertex fetch，不代表本批次要写 shader。

---

## 4. CMake 与目录集成

### 4.1 Engine CMake

修改：

```
engine/rendering/CMakeLists.txt
```

添加：

```cmake
add_subdirectory(gpu_upload)
```

新增：

```
engine/rendering/gpu_upload/CMakeLists.txt
```

目标：

```cmake
add_library(duct_gpu_upload STATIC
    gpu_upload.cpp
    mesh_upload.h
    mesh_upload.cpp
)

target_include_directories(duct_gpu_upload PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(duct_gpu_upload PUBLIC cxx_std_20)
target_link_libraries(duct_gpu_upload PUBLIC
    duct_core
    duct_resource
    duct_gpu_bridge
    duct_rhi
)

duct_set_target_warnings(duct_gpu_upload)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    gpu_upload.cpp
    mesh_upload.h
    mesh_upload.cpp
)
```

不修改：

```
engine/CMakeLists.txt
```

原因：现有 rendering 子模块统一由 `engine/rendering/CMakeLists.txt` 管理。

### 4.2 Include Boundary Checker

修改：

```
tools/check_include_boundaries.py
```

新增规则：

```
engine/rendering/gpu_upload/**
  forbid:
    <vulkan/
    "vulkan/
    "engine/rendering/vulkan/
    "engine/platform/
    "engine/ecs/
    "engine/scene/
    "engine/serialization/
```

允许：
- `engine/resource/`
- `engine/rendering/rhi/`
- `engine/rendering/gpu_bridge/`
- `engine/core/`

---

## 5. 测试策略

### 5.1 默认启用的纯 CPU 单测

#### Resource tests

修改：

```
tests/unit/resource/test_asset_registry.cpp
tests/unit/resource/test_resource_registry.cpp
tests/unit/resource/CMakeLists.txt
```

新增：

```
tests/unit/resource/test_resource_ref_resolve.cpp
```

新增 CTest：

```
duct_test_resource_ref_resolve
```

链接：

```
duct_resource
```

覆盖：
- `AssetRegistry::GetRegisteredTypeHash()` success/missing/null
- `ResourceRegistry::RegisterLoaded<T>()` success/duplicate/type mismatch/invalid path
- `ResourceRegistry::FindLoaded<T>()` success/missing/type mismatch/no-refcount-increment
- `ResolveRef<RawData>()` VFS success
- `ResolveRef<MeshResource>()` 通过 `RegisterLoaded<MeshResource>()` success
- null/missing/type mismatch/load failure/stale cache/repeated cache hit/two refs same asset/copied weak cache

#### GPU upload unit tests

新增：

```
tests/unit/rendering/test_gpu_mesh_upload.cpp
```

修改：

```
tests/unit/rendering/CMakeLists.txt
```

新增 CTest：

```
duct_test_gpu_mesh_upload
```

链接：

```
duct_core
duct_resource
duct_rhi
duct_gpu_bridge
duct_gpu_upload
```

覆盖：
- `ValidateMeshForUpload()` valid mesh -> Ok
- empty vertices -> `InvalidData`
- empty indices -> `InvalidData`
- index count not divisible by 3 -> `InvalidData`
- submesh index offset not divisible by 3 -> `InvalidData`
- submesh range overflow/out-of-bounds -> `InvalidData`
- submesh index count not divisible by 3 -> `InvalidData`
- empty source subMeshes produces one full-range `GpuSubMeshRange`
- upload success with stateful mock `RHIDevice`
- created vertex/index buffers include `Storage | TransferDst` in addition to `Vertex` / `Index`
- mock device verifies staging write bytes and copied destination bytes exactly match `std::as_bytes(mesh.GetVertices())` and `std::as_bytes(mesh.GetIndices())`
- index buffer creation failure destroys vertex buffer
- vertex upload failure destroys vertex/index target buffers
- index upload failure destroys vertex/index target buffers
- returned `GpuMeshBuffers` preserves counts, subMeshes, boundingBox
- `GpuMeshBuffers` is non-copyable, move-constructible, move-assignment deleted, and move construction clears source handles
- `DestroyMeshBuffers()` destroys valid handles and resets the bundle

Mock device 要求：
- 实现 `RHIDevice` 虚接口。
- `CreateBuffer()` 返回递增 `BufferHandle` 并记录 `BufferDesc`。
- `DestroyBuffer()` 标记 handle destroyed。
- `GetBufferInfo()` 返回记录的 size/usage/memoryUsage。
- `WriteBuffer()` 验证 CPU-visible staging buffer，支持按测试 flag 返回错误。
- `WriteBuffer()` 必须把写入的 bytes 存入 mock buffer storage，不能只返回 Ok。
- `CopyBuffer()` 验证 TransferSrc/TransferDst，支持按测试 flag 返回错误，并把源 mock buffer bytes 拷贝到目标 mock buffer storage。
- success 测试必须读取目标 vertex/index buffer 的 mock storage，逐字节比对上传源数据。
- 其它 RHI 方法按现有 `test_gpu_bridge_types.cpp` 模式返回最小 stub。

### 5.2 默认 disabled 的 GPU 集成测试

新增：

```
tests/integration/rendering/test_gpu_mesh_upload.cpp
```

修改：

```
tests/integration/rendering/CMakeLists.txt
```

新增 CTest：

```
duct_test_gpu_mesh_upload_integration
```

链接：

```
duct_core
duct_platform
duct_rhi
duct_gpu_bridge
duct_resource
duct_gpu_upload
```

CTest 属性：

```cmake
set_tests_properties(duct_test_gpu_mesh_upload_integration PROPERTIES
    LABELS "integration;vulkan;gpu;window"
    DISABLED $<NOT:$<BOOL:${DUCT_ENABLE_GPU_TESTS}>>
)
```

覆盖：
- 创建真实 platform window + RHIDevice。
- 创建 `GPUResourceBridge`。
- 构造最小 indexed triangle `MeshResource`。
- 调用 `UploadMeshBuffers()`。
- 断言 vertex/index handles valid。
- 用 `device.GetBufferInfo()` 验证 size/usage/memoryUsage。
- 验证 subMeshes/boundingBox/count。
- 最后 destroy buffers + `WaitIdle()`。

跳过策略：
- 复用现有 integration rendering 测试模式：无 Vulkan runtime、无 GPU、无显示环境时输出 SKIP 并返回 0。

### 5.3 CTest 数量预期

Batch 5 基线：

```
90 total
87 enabled by default
3 disabled GPU/window integration
```

Batch 6 预期新增：

```
+ duct_test_resource_ref_resolve              enabled
+ duct_test_gpu_mesh_upload                   enabled
+ duct_test_gpu_mesh_upload_integration       disabled unless GPU preset
```

预期结果：

```
93 total
89 enabled by default
4 disabled GPU/window integration
```

最终文档必须以实际 `ctest -N` 或 CMake 注册结果为准；如果实现中拆分了更多测试文件，按实际数量更新。

---

## 6. 任务拆分

### Task 1: AssetRegistry typeHash 查询

文件：
- `engine/resource/asset_registry.h`
- `engine/resource/asset_registry.cpp`
- `tests/unit/resource/test_asset_registry.cpp`

验收：
- `GetRegisteredTypeHash()` 存在返回正确 hash。
- null id -> `InvalidData`。
- missing id -> `AssetNotFound`。

### Task 2: ResourceRegistry::RegisterLoaded<T>

文件：
- `engine/resource/resource_registry.h`
- `tests/unit/resource/test_resource_registry.cpp`

验收：
- 程序化 `RawData` / `MeshResource` 可注册并通过 `Get()` 取回。
- duplicate/type mismatch/invalid path 错误语义固定。
- `Unload()` 可释放通过 `RegisterLoaded()` 放入的资源。
- `FindLoaded<T>()` 可找到 `RegisterLoaded<T>()` 的资源且不增加 refcount。

### Task 3: ResourceRegistry::FindLoaded<T>

文件：
- `engine/resource/resource_ref_resolve.h`
- `engine/resource/resource_registry.h`
- `tests/unit/resource/test_resource_registry.cpp`

验收：
- `FindLoaded<T>()` 成功返回 loaded handle。
- missing path / type mismatch / not ready 错误语义固定。
- `FindLoaded<T>()` 不调用 `AddRef()`，不会改变 `Unload()` 次数。

### Task 4: ResolveRef<T>

文件：
- `engine/resource/resource_ref_resolve.h`
- `engine/resource/CMakeLists.txt`
- `tests/unit/resource/test_resource_ref_resolve.cpp`
- `tests/unit/resource/CMakeLists.txt`

验收：
- ResolveRef 成功路径覆盖 RawData 和 MeshResource。
- cache hit 不重复增加 ResourceRegistry refcount。
- 多个 ResourceRef 指向同一 AssetId 时不按组件数增加 refcount。
- copied ResourceRef 的 cached handle 只作为 weak cache 处理。
- stale cache 会 invalidate 并重新 resolve。
- 错误路径完整覆盖。

### Task 5: duct_gpu_upload 模块骨架

文件：
- `engine/rendering/CMakeLists.txt`
- `engine/rendering/gpu_upload/CMakeLists.txt`
- `engine/rendering/gpu_upload/gpu_upload.cpp`
- `engine/rendering/gpu_upload/mesh_upload.h`
- `engine/rendering/gpu_upload/mesh_upload.cpp`

验收：
- target `duct_gpu_upload` 可被 tests 链接。
- 不 include Vulkan backend / Platform / ECS / Scene / Serialization。

### Task 6: ValidateMeshForUpload + UploadMeshBuffers

文件：
- `engine/rendering/gpu_upload/mesh_upload.h`
- `engine/rendering/gpu_upload/mesh_upload.cpp`

验收：
- CPU validation 明确返回 `Result<void>`。
- buffer desc usage/memory 与本文一致，vertex/index buffers 都包含 `Storage | TransferDst`。
- byte size 使用 checked multiplication，submesh range 使用 checked addition。
- submesh `indexOffset` / `indexCount` 都按 triangle-list 边界校验。
- 空 source subMeshes 会合成一个覆盖全 index buffer 的默认 `GpuSubMeshRange`。
- upload 失败路径销毁所有已创建 target buffers。
- 成功返回 counts/subMeshes/boundingBox。
- `GpuMeshBuffers` 非拷贝、可 move construct、禁止 move assignment，`DestroyMeshBuffers()` 可集中释放并 reset。

### Task 7: GPU upload tests

文件：
- `tests/unit/rendering/test_gpu_mesh_upload.cpp`
- `tests/unit/rendering/CMakeLists.txt`
- `tests/integration/rendering/test_gpu_mesh_upload.cpp`
- `tests/integration/rendering/CMakeLists.txt`

验收：
- 默认单测不需要真实 GPU。
- mock device 覆盖成功和回滚。
- integration 测试默认 disabled，GPU preset 下可运行。

### Task 8: include-boundary 更新

文件：
- `tools/check_include_boundaries.py`

验收：
- 新增 `engine/rendering/gpu_upload/**` 规则。
- `python tools\check_include_boundaries.py --root .` 通过。

### Task 9: 文档同步

文件：
- `docs/architecture/02-systems/06-resource.md`
- `docs/architecture/05-infrastructure/module-registry.md`
- `docs/architecture/00-overview.md`
- `docs/architecture/05-infrastructure/28-testing.md`
- `docs/architecture/AGENTS.md`
- `AGENTS.md`
- `CLAUDE.md`

验收：
- Resource 文档记录 `RegisterLoaded<T>()`、`FindLoaded<T>()`、`ResolveRef<T>()`、`GetRegisteredTypeHash()`。
- Resource 文档明确 `ResourceRef<T>::cachedHandle` 是 weak cache，不拥有 strong ref。
- Module registry 增加 `duct_gpu_upload`，依赖写为 `duct_core`, `duct_resource`, `duct_gpu_bridge`, `duct_rhi`。
- CTest 数量更新为实际结果。

---

## 7. 依赖图

```
Task 1 GetRegisteredTypeHash
    │
    ├── Task 4 ResolveRef<T>
    │       └── resource_ref_resolve tests
    │
Task 2 RegisterLoaded<T>
    │
    ├── Task 3 FindLoaded<T>
    │
    └── Task 4 ResolveRef<T> MeshResource success path

Task 5 duct_gpu_upload skeleton
    │
Task 6 Validate + UploadMeshBuffers
    │
Task 7 GPU upload tests

Task 8 include-boundary update
    │
Task 9 docs sync
```

推荐执行顺序：

1. Task 1 + Task 2
2. Task 3 + Task 4 + resource tests
3. Task 5
4. Task 6
5. Task 7
6. Task 8
7. 验证
8. Task 9

可并行：
- Task 1/2 与 Task 5 可并行。
- Resource tests 与 GPU upload tests 可并行。
- Docs 在测试数量稳定后再做。

---

## 8. 非目标

- 不做 Scene Renderer。
- 不做 Camera component。
- 不遍历 `MeshRenderer`。
- 不发 draw call。
- 不做 material/texture GPU upload。
- 不做 descriptor set / pipeline / shader。
- 不做 async loading。
- 不做 AssetBundle / import / cook。
- 不做 `MeshResource::LoadFromBytes()` 二进制格式。
- 不做 `ResourceRef<MaterialResource>` 或 `ResourceRef<TextureResource>` 的递归 resolve。
- 不做 GPU buffer RAII wrapper。
- 不做完整 ResourceResidency / Scene Renderer mesh cache。
- 不让 `ResourceRef<T>` 成为 strong reference 或释放 refcount 的所有者。

---

## 9. 停止条件

- 如果 `engine/resource/**` 需要 include `engine/rendering/**` 才能完成本批次，停止并重新设计。
- 如果 `engine/rendering/gpu_bridge/**` 需要 include `engine/resource/**`，停止；应由 `duct_gpu_upload` 做 glue。
- 如果 `ResolveRef<T>()` 需要 Serialization 或 Scene 参与，停止；resolve 属于 Resource。
- 如果 `UploadMeshBuffers()` 需要 descriptor/pipeline/shader/draw call，停止；那些属于 Scene Renderer。
- 如果默认单测必须依赖真实 GPU 才能验证核心逻辑，停止；mock `RHIDevice` 单测必须覆盖核心路径。
- 如果为了让 `ResolveRef<MeshResource>()` 成功而临时实现 mesh binary loading，停止；本批次用 `RegisterLoaded<T>()` 解锁程序化资源。
- 如果实现需要在 `ResourceRef<T>` 的复制/析构中操作 refcount，停止；`ResourceRef<T>` 必须保持可序列化纯数据。
- 如果 `GpuMeshBuffers` 被实现为默认可拷贝结构，停止；它必须至少是非拷贝、显式销毁的 handle bundle。
- 如果 mesh buffer 不包含 `Storage` usage，停止并确认是否要放弃后续 Visibility Buffer shader-side fetch；默认应保留 `Storage` 以避免下一批返工。

---

## 10. 验证命令

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure
python tools\check_include_boundaries.py --root .
```

可选 GPU preset：

```powershell
.\tools\with_msvc_env.ps1 ctest --test-dir build/debug --output-on-failure -L gpu
```

注意：
- 如果本机再次出现 MSVC/Ninja build hang，先记录卡住 target 和进程状态，不要盲目重跑。
- 默认验收必须至少包含 include-boundary + 默认 CTest；GPU integration 可以在具备 GPU/window 环境时补跑。

---

## 11. 里程碑检查清单

- [x] `AssetRegistry::GetRegisteredTypeHash()` 实现并测试
- [x] `ResourceRegistry::RegisterLoaded<T>()` 实现并测试
- [x] `ResourceRegistry::FindLoaded<T>()` 实现并测试
- [x] `ResolveRef<RawData>()` 成功、缓存、错误路径测试
- [x] `ResolveRef<MeshResource>()` 通过 `RegisterLoaded<MeshResource>()` 成功
- [x] repeated resolve 不增加额外 refcount
- [x] multiple refs same AssetId 不增加额外 refcount
- [x] copied ResourceRef cached handle 按 weak cache 处理
- [x] stale cache 可恢复
- [x] `duct_gpu_upload` target 创建并链接
- [x] `ValidateMeshForUpload()` 纯 CPU 单测通过
- [x] mesh byte size / submesh range checked overflow 已覆盖或代码审查明确
- [x] submesh indexOffset/indexCount triangle-list 对齐已覆盖
- [x] empty source subMeshes 合成 full-range submesh 已覆盖
- [x] vertex/index buffer usage 包含 `Storage | TransferDst`
- [x] mock upload success 逐字节验证 vertex/index 目标 buffer 内容
- [x] `GpuMeshBuffers` 非拷贝、可 move construct、禁止 move assignment、可显式 destroy/reset
- [x] `UploadMeshBuffers()` mock success 测试通过
- [x] buffer create failure 回滚测试通过
- [x] upload failure 回滚测试通过
- [x] GPU integration test 默认 disabled
- [x] `tools/check_include_boundaries.py` 新规则已加并通过
- [x] 文档 CTest 数量与实际注册结果一致

> Review 补充（2026-05-04）：submesh out-of-bounds 入口在 `MeshResource` debug 构造期已有 `DUCT_ASSERT`，`UploadMeshBuffers()` 仍保留 release 防御式 range check；当前没有通过破坏对象不变量来写单测。实现审查确认使用 `uint64_t` 做 submesh end 计算，`indexOffset + indexCount` 不会以 `uint32_t` wrap 后绕过校验。

---

## 12. 变更记录

| 日期 | 变更 | 说明 |
|------|------|------|
| 2026-05-04 | 初稿 | Resource Resolve + GPU Mesh Upload v0 |
| 2026-05-04 | R1-R3 review 修订 | 增加 `RegisterLoaded<T>()`；Resolve 增加 cache-first 语义；新模块落到 `engine/rendering/gpu_upload`；GPU upload 默认单测改为 mock RHIDevice；真实 GPU 测试移入 integration/rendering 并 disabled；补 include-boundary 与 CTest 数量规则 |
| 2026-05-04 | R4 技术债修订 | 增加 `FindLoaded<T>()` 防止 `ResolveRef<T>` 按组件数增加 refcount；明确 `ResourceRef<T>::cachedHandle` 是 weak cache；`GpuMeshBuffers` 改为非拷贝、move construct only、显式销毁；mesh buffer 预留 `Storage` usage；补 runtime overflow/triangle-list/submesh 校验 |
| 2026-05-04 | R5 SubMesh/测试修订 | 空 subMeshes 统一合成 full-range submesh；submesh offset/count 都要求 triangle-list 3 对齐；mock upload success 必须逐字节验证 vertex/index 上传内容 |
