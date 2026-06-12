<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Phase 2 Batch 3 — Resource v0 最小核心实施计划

> 文档性质：可分发给次级模型执行的任务计划。
> 创建日期：2026-05-03
> 当前基线：Phase 2 Batch 2 完成后（Scene v0 模块落地，`duct_scene` 构建通过，测试通过）。
> 核心目标：建立 L4 Resource 模块的最小可用核心（类型安全的 ResourceHandle、ResourceRegistry 生命周期管理、RawData 资源类型），为后续 Mesh/MeshRenderer 和 Scene Renderer 提供资源引用骨架。
> 约束来源：`docs/engineering/agent-coding-guidelines.md`、`docs/engineering/project-coding-overrides.md`、`docs/architecture/00-overview.md`、`docs/architecture/01-core/02-core-foundation.md`、`docs/architecture/01-core/04-ecs.md`、`docs/architecture/02-systems/06-resource.md`、`docs/architecture/05-infrastructure/error-policy.md`。

---

## 1. 范围说明

Resource v0 不是完整资产管线。其职责是建立稳定、类型安全的 resource lifecycle contract，使下游模块（特别是 Phase 2 后续的 Mesh/MeshRenderer 和 Scene Renderer）可以通过 handles 引用资源，而不漂移到裸指针、路径字符串或模块特定的 ad-hoc 加载。

`docs/architecture/02-systems/06-resource.md` 描述了完整的 L4 模块（异步加载、GPU upload、bundle、依赖图、热重载、GC）。v0 范围**不包括**上述任何内容。本计划交付完整系统可生长的最小核心。

### 1.1 范围内

- 新 static library target：`duct_resource`
- `ResourceHandle<T>` — 类型安全 handle，index + generation（模式同 `EntityHandle`），零开销
- `ResourceBase` — 所有资源对象的共享基类（type_id、load state、引用计数）
- `ResourceRegistry` — 中央存储。拥有已加载资源。提供 `Load<T>(path)`（同步，VFS）、`Get<T>(handle)`、`Unload(handle)`、引用计数
- `ResourceTraits<T>` — 编译期 trait struct（模式同 ECS `ComponentTraits<T>`）
- 最小 v0 资源类型用于集成测试：
  - `duct::resource::RawData` — 封装 `std::vector<std::byte>`
- Error codes：`ResourceNotFound`、`ResourceTypeMismatch`、`ResourceNotLoaded`
- 所有公开 API 的单元测试
- `engine/resource/**` 的 include-boundary 规则
- 同步架构注册文档，标明 `duct_resource` 已落地但 v0 只链接 `duct_core`

### 1.2 范围外

- 异步加载、JobSystem 集成、`Future<ResourceHandle<T>>`
- GPU resource 创建（属于 GPU Resource Bridge L2b）
- 资产管线：Import、Cook、`.ductasset`、`.ductbundle`、离线工具
- GUID — v0 通过 VFS 路径标识资源。GUID 可后续添加而不改变 handle 或 registry API
- 依赖图、组加载、streaming、LOD/mip streaming
- 热重载、文件监控
- 内存预算管理、LRU eviction、GC
- `WeakResourceHandle<T>`
- 任何具体资源类型定义（Mesh、Texture、Material、Shader、Animation、Audio、Skeleton、Prefab）。这些将在各自模块实现时定义

---

## 2. 层级与依赖约束

```
L4: Resource  ←  本模块
    v0 直接依赖：L1 Core（VFS、Result、Log）
    不依赖：L2a RHI、L2b GPU Bridge、L3 ECS、L3 Serialization
    被依赖：L5 Scene Renderer、L6 Physics、L7 Audio 等（未来）
    注：v0 不使用 L1 TypeRegistry（那是给 ECS Component 用的）；v0 使用自有的 ResourceTraits + FNV-1a hash 做资源类型标识
```

关键规则：

- `docs/architecture/05-infrastructure/module-registry.md` 记录的是完整 Resource 模块的长期依赖（Core/ECS/GPU Bridge/Serialization）。本批次 v0 是 CPU-only runtime registry 子集，**故意只链接 `duct_core`**，避免为了未来 Mesh/Texture/GPU upload 过早引入 L2/L3 依赖
- Resource v0 **不包含** `<entt/...>` 或任何 ECS header。独立于 ECS
- Resource v0 **不包含** 任何 rendering/platform/application header
- `ResourceHandle<T>` 是 L4 类型。不得与 `FrameGraphResourceHandle`（L2a）或 `EntityHandle`（L3）混淆
- Resource v0 使用 `duct_core` 获取 VFS I/O（`duct::io::VFS`）和 `Result<T>` 错误处理。不使用 L1 `TypeRegistry`（那是给 ECS Component 用的）——v0 通过自有的 `ResourceTraits<T>` + FNV-1a hash 做资源类型标识
- v0 使用自有的 FNV-1a 实现计算 type hash，不依赖 `duct_serialization`
- 后续当 Mesh/Texture/GPU upload 接入时，必须单独提交依赖扩展，并同步更新 include-boundary、module registry、初始化/关闭顺序
- Resource v0 **不提供线程安全保证**。`ResourceRegistry` 和当前 `duct::io::VFS` 一样是单线程/外部同步模型；未来 async loader 接入时再引入锁、job 队列或主线程提交边界

---

## 3. 给次级模型的统一执行协议

### 3.1 必读文件

所有任务必读：

- `.github/copilot-instructions.md`
- `docs/engineering/agent-coding-guidelines.md`
- `docs/engineering/project-coding-overrides.md`
- `docs/architecture/00-overview.md`
- `docs/architecture/01-core/02-core-foundation.md`（VFS 部分）
- `docs/architecture/01-core/04-ecs.md`（EntityHandle 模式参考）
- `docs/architecture/02-systems/06-resource.md`（仅 §"Resource Handle" 和 §"资源标识" 对 v0 重要）
- `docs/architecture/05-infrastructure/error-policy.md`
- 本文档

按任务区域额外阅读：

| 任务区域 | 额外阅读 |
|----------|----------|
| Task 1: Error codes | `engine/core/error/error_code.h`（现有枚举和 switch 语句） |
| Task 2: Target + 目录 | 现有 `engine/scene/CMakeLists.txt`（CMake 模式参考）、`engine/CMakeLists.txt`、`docs/architecture/05-infrastructure/module-registry.md` |
| Task 3: Handle + Traits + Base | `engine/core/identity/entity_handle.h`（Handle 模式参考）、`engine/serialization/reflection_registry.h`（仅参考 FNV-1a，不 include） |
| Task 4: Registry | `engine/core/io/vfs.h`、`engine/core/error/result.h` |
| Task 5: RawData | `engine/resource/resource_registry.h`（Load 模板实现）、`engine/resource/resource_traits.h` |
| Task 6: include boundary | `tools/check_include_boundaries.py` |

### 3.2 每个任务的固定输出

次级模型完成每个任务后必须报告：

- 修改文件列表（按目录分组）
- 新增/修改的 public API（函数签名、类定义、枚举值）
- 是否改变 CMake target / link 关系
- 是否新增第三方依赖（本批次不应有）
- 新增/修改的测试名称和 CTest 标签
- 实际执行的验证命令和完整输出
- 未完成项、阻塞项、后续风险

### 3.3 禁止事项

- 不要在 Resource 模块中包含 `<entt/...>` 或任何 ECS header
- 不要让 Resource 依赖 `duct_platform`、`duct_rhi`、`duct_frame_graph`、`duct_gpu_bridge`、`duct_ecs`、`duct_serialization`、`duct_scene`、`duct_application`
- 不要将 `ResourceHandle<T>` 与 `EntityHandle` 或 `FrameGraphResourceHandle` 混淆或互转
- 不要用 `bool` / `nullptr` / 静默 fallback 表达错误；统一使用 `duct::Result<T>` / `duct::Result<void>`
- 不要使用 C++ 异常
- 不要使用 RTTI（`typeid`、`dynamic_cast`）。Type hash 由 `ResourceTraits` 编译期提供，downcast 使用 `static_cast`
- 不要修改与任务无关的文件
- 不要做大面积格式化或重排无关代码
- 不要通过注释掉测试、禁用警告来"修复"构建问题

### 3.4 必须停止并升级的情况

次级模型遇到以下情况不得继续：

- 需要在 `engine/rendering/`、`engine/platform/`、`engine/ecs/`、`engine/scene/` 中修改代码
- 需要依赖 EnTT 或 ECS 模块
- 需要引入 EnTT 以外的第三方库
- Resource v0 需要异步加载（应升级给上级模型设计 JobSystem 集成）
- 测试失败且无法在 30 分钟内定位原因

---

## 4. 代码风格硬约束

### ResourceHandle 模式

```cpp
// ✅ 正确：遵循 EntityHandle 模式
namespace duct::resource {

template <typename T>
struct ResourceHandle {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    static constexpr auto Null() noexcept -> ResourceHandle { return {}; }
    [[nodiscard]] constexpr bool IsNull() const noexcept {
        return index == 0 && generation == 0;
    }
    bool operator==(const ResourceHandle&) const = default;
    bool operator!=(const ResourceHandle&) const = default;

    struct Hash {
        std::size_t operator()(ResourceHandle h) const noexcept {
            return std::hash<std::uint64_t>{}(
                (static_cast<std::uint64_t>(h.generation) << 32) | h.index);
        }
    };
};

} // namespace duct::resource

// ❌ 错误：裸整数、无 generation、无 namespace
struct Resource { uint32_t id; };
```

### ResourceBase 继承模式

每个资源类型继承 `ResourceBase` 并传递其 type hash：

```cpp
// ✅ 正确
class RawData : public ResourceBase {
public:
    explicit RawData(std::vector<std::byte> data)
        : ResourceBase(ResourceTraits<RawData>::GetTypeHash()), data_(std::move(data)) {}
    // ...
};

// ❌ 错误：不继承 ResourceBase，无法 type-safe downcast
class RawData {
    std::vector<std::byte> data_;
};
```

注意：上面的 inline constructor 只是继承关系示意。实际 `RawData` 构造函数应在 `.cpp` 中定义，或保证 `DUCT_RESOURCE_TRAITS(RawData, ...)` 特化在构造函数定义前可见；不要在 trait 特化声明前 inline 调用 `ResourceTraits<RawData>::GetTypeHash()`。

---

## 5. 当前 API 事实

模型执行时必须以下述事实为准：

- `duct::ecs::EntityHandle` 提供 handle 模式参考：`{ uint32_t index; uint32_t generation; }` 含 `Null()`、`IsNull()`、`operator==`、嵌套 `Hash` 结构体
- `duct::core::TypeRegistry` 已存在并被 serialization 系统使用，但仅用于 ECS Component 类型注册。Resource v0 使用自有的 `ResourceTraits<T>` + FNV-1a hash 进行资源类型标识，不使用 TypeRegistry（资源类型与 ECS Component 类型是不同概念）
- `duct::Result<T>` / `Result<void>` 是错误处理契约
- `Result<T>::Err` 当前接收 `std::string` message，不接收裸 `std::string_view`；构造错误时传入 owning string，避免临时视图悬空
- `duct::ErrorCode` 枚举位于 `engine/core/error/error_code.h`。新错误码添加到此处
- VFS (`duct::io::VFS`) 在 `engine/core/io/vfs.h`。v0 仅需 `ReadBinary(virtualPath)` → `Result<std::vector<std::byte>>`（注意 VFS 的 public API 是 `ReadBinary`，不是 `ReadAll`）
- `VFS::Mount` 的 `MountDesc` 字段顺序为 `virtualRoot`、`physicalRoot`、`priority`；测试里优先使用 designated initializer，避免路径参数顺序写反
- 单元测试使用 `<cassert>` + `int main()`，非 doctest
- 现有 targets 遵循一致的 CMake 模式：`duct_set_target_warnings`、`source_group`、配置 defines（`DUCT_DEBUG` 等）
- public 头文件必须自包含。新增头文件不能依赖 include 顺序，例如 `resource_traits.h` 自己 include `engine/core/error/result.h`、`<span>`、`<cstddef>`、`<cstdint>`、`<string_view>`

---

## 6. 任务拆分

### 任务 1：添加 Resource 错误码

#### 文件

- 修改 `engine/core/error/error_code.h`

#### 实施

在 `ErrorCode` 枚举中现有 `Asset*` 区块后添加 Resource 专用错误码：

```cpp
// Resource — runtime handle/registry errors (Phase 2+)
// Distinct from Asset* codes (which cover pipeline/bundle/file-level errors).
// Resource* codes cover handle validation, type-checking, and registry state.
ResourceNotFound,
ResourceTypeMismatch,
ResourceNotLoaded,
```

**命名区分说明**：现有 `AssetNotFound`/`AssetCorrupted`/`AssetVersionMismatch` 属于资产管线级别（Bundle、Cooked Asset、版本不匹配）。新增 `Resource*` 属于运行时 registry/handle 操作级别（handle 失效、类型不匹配、registry 未就绪）。两者不重叠。

**不添加 `ResourceAlreadyLoaded`**：v0 的重复 `Load<T>(samePath)` 是合法引用计数行为，应返回同一 handle 并 `AddRef()`，不是错误。除非后续新增 `LoadUnique`/`RegisterExternal` 这类互斥 API，否则不要预留未使用错误码。

注意：当前代码库中无针对 `ErrorCode` 的 `switch` 语句，添加枚举值不会触发 "unhandled case" 警告。

#### 验证

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_core
```

---

### 任务 2：创建 `duct_resource` Target 和测试目录

#### 文件

- 创建 `engine/resource/CMakeLists.txt`
- 创建 `engine/resource/resource.cpp`
- 修改 `engine/CMakeLists.txt`（在 serialization 后、scene 前添加 `add_subdirectory(resource)`）
- 创建 `tests/unit/resource/CMakeLists.txt`
- 修改 `tests/unit/CMakeLists.txt`（在 serialization 后、scene 前添加 `add_subdirectory(resource)`）

#### 实施

1. `engine/CMakeLists.txt` 中在 `add_subdirectory(serialization)` 后、`add_subdirectory(scene)` 前添加 `add_subdirectory(resource)`。Resource 是 L4，必须先于未来可能依赖它的 L5 target 注册
2. `tests/unit/CMakeLists.txt` 中同样在 serialization 后、scene 前添加 `add_subdirectory(resource)`
3. `engine/resource/CMakeLists.txt` 创建 static library `duct_resource`，初始含 `resource.cpp`
4. `duct_resource` public include directory = `${PROJECT_SOURCE_DIR}`
5. `duct_resource` 公开链接 `duct_core`
6. 匹配现有 engine target 的 CMake 模式（参考 `engine/scene/CMakeLists.txt`）
7. `tests/unit/resource/CMakeLists.txt` 初始为占位注释

#### 验证

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_resource
```

---

### 任务 3：实现 `ResourceHandle<T>`、`ResourceTraits<T>` 和 `ResourceBase`

#### 文件

- 创建 `engine/resource/resource_handle.h`
- 创建 `engine/resource/resource_traits.h`
- 创建 `engine/resource/resource_base.h`
- 创建 `engine/resource/resource_base.cpp`
- 修改 `engine/resource/CMakeLists.txt`
- 创建 `tests/unit/resource/test_resource_handle.cpp`
- 修改 `tests/unit/resource/CMakeLists.txt`

#### `ResourceHandle<T>` 约定

遵循 `EntityHandle` 模式：

```cpp
// resource_handle.h must include <cstddef>, <cstdint>, <functional>.

namespace duct::resource {

template <typename T>
struct ResourceHandle {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    static constexpr auto Null() noexcept -> ResourceHandle { return {}; }

    [[nodiscard]] constexpr bool IsNull() const noexcept {
        return index == 0 && generation == 0;
    }

    bool operator==(const ResourceHandle&) const = default;
    bool operator!=(const ResourceHandle&) const = default;

    struct Hash {
        std::size_t operator()(ResourceHandle h) const noexcept {
            return std::hash<std::uint64_t>{}(
                (static_cast<std::uint64_t>(h.generation) << 32) | h.index);
        }
    };
};

} // namespace duct::resource
```

- `T` 是 phantom-typed — handle 在运行时不知道 T。编译期类型阻止 `ResourceHandle<Mesh>` 赋值给 `ResourceHandle<Texture>`
- `index == 0` 是 null sentinel。有效 handles 从 index 1 开始
- `generation` 防止 ABA：slot `i` 释放并复用时 generation 递增，stale handles 查找失败

#### `ResourceBase` 约定

非模板类型擦除基类，用于 registry 存储：

```cpp
namespace duct::resource {

enum class ResourceState : std::uint8_t {
    NotLoaded,
    Loading,   // v0 同步加载不使用此状态——为 Phase 3+ 异步加载预留
    Ready,
    Failed,
};

class ResourceBase {
public:
    explicit ResourceBase(std::uint64_t typeHash);
    virtual ~ResourceBase() = default;

    ResourceBase(const ResourceBase&) = delete;
    ResourceBase& operator=(const ResourceBase&) = delete;

    // Resource values may be move-constructed from loader output into registry storage.
    // Move construction preserves type identity but resets lifecycle metadata.
    ResourceBase(ResourceBase&& other) noexcept;
    ResourceBase& operator=(ResourceBase&&) = delete;

    [[nodiscard]] auto GetTypeHash() const noexcept -> std::uint64_t;
    [[nodiscard]] auto GetState() const noexcept -> ResourceState;
    [[nodiscard]] auto GetRefCount() const noexcept -> std::uint32_t;
    [[nodiscard]] auto IsReady() const noexcept -> bool;

private:
    friend class ResourceRegistry;

    // State/refcount are registry-owned lifecycle metadata.
    // Resource users receive T& from Get<T>(); they must not mutate registry refs manually.
    void SetState(ResourceState state);
    void AddRef();
    // Decrement refcount and assert if called at zero.
    // Registry owns destruction/recycling; Release() must not destroy the resource.
    void Release();

    std::uint64_t typeHash_;
    ResourceState state_ = ResourceState::NotLoaded;
    std::uint32_t refCount_ = 0;
};

} // namespace duct::resource
```

#### `ResourceTraits<T>` 模式

每类型编译期元数据（模式同 ECS `ComponentTraits<T>`）。`resource_traits.h` 必须在本任务落地，因为 `ResourceBase` 测试和后续 `ResourceRegistry` 模板实现都会引用它：

```cpp
// resource_traits.h must include:
// - "engine/core/error/result.h"
// - <cstddef>, <cstdint>, <span>, <string_view>

namespace duct::resource {

namespace detail {
template <typename>
inline constexpr bool kAlwaysFalse = false;
} // namespace detail

// FNV-1a 64-bit hash，自实现以避免依赖 duct_serialization。
// 注意：engine/serialization/reflection_registry.h 中已有 StableTypeHash 实现。
// 此处重复实现是有意识的 v0 折中：Resource (L4) 不能反向依赖 Serialization (L3)。
// 长期方案：将 StableTypeHash 提升至 engine/core/（L1），两边共用。
inline constexpr auto ResourceTypeHash(std::string_view name) noexcept -> std::uint64_t {
    constexpr std::uint64_t kFnvOffsetBasis = 14695981039346656037ULL;
    constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

    std::uint64_t hash = kFnvOffsetBasis;
    for (char c : name) {
        hash ^= static_cast<std::uint64_t>(static_cast<unsigned char>(c));
        hash *= kFnvPrime;
    }
    return hash;
}

template <typename T>
struct ResourceTraits {
    static_assert(detail::kAlwaysFalse<T>,
        "ResourceTraits<T> must be specialized with DUCT_RESOURCE_TRAITS(Type, \"Name\").");
};

} // namespace duct::resource

#define DUCT_RESOURCE_TRAITS(TypeName, StableName)                               \
    template <>                                                                  \
    struct duct::resource::ResourceTraits<TypeName> {                            \
        static constexpr auto GetTypeHash() noexcept -> std::uint64_t {          \
            return ::duct::resource::ResourceTypeHash(StableName);               \
        }                                                                        \
        static constexpr auto GetTypeName() noexcept -> std::string_view {       \
            return StableName;                                                   \
        }                                                                        \
        static auto LoadFromBytes(std::span<const std::byte> data)               \
            -> ::duct::Result<TypeName>;                                         \
    };
```

`DUCT_RESOURCE_TRAITS` 宏声明了 `LoadFromBytes` 但**不提供实现**——加载逻辑因类型而异，需在各自 `.cpp` 中手动定义。宏仅生成 `GetTypeHash` 和 `GetTypeName` 的实现体 + `LoadFromBytes` 的声明。

宏使用约束：

- `DUCT_RESOURCE_TRAITS` 必须在全局命名空间展开，不要放在 `namespace duct::resource { ... }` 内部
- `TypeName` 使用完整限定名，例如 `DUCT_RESOURCE_TRAITS(duct::resource::RawData, "duct.resource.RawData")`
- `StableName` 进入 stable hash 后就是持久类型身份；不要随 UI 展示名或文件名随意改。推荐用带模块前缀的稳定字符串，而不是短名 `"RawData"`，避免未来跨模块类型名碰撞

#### 测试

`duct_test_resource_handle` 可执行文件（assert 模式）：

- Default-constructed handle is null
- 不同 index/generation 的 handles 不相等
- `Handle::Hash` 对不同 handles 产生不同值
- `Null()` 有 index==0 和 generation==0
- `ResourceBase` 存储并返回 typeHash；默认 state 为 `NotLoaded`，refcount 为 0，`IsReady() == false`
- `ResourceBase` 禁止 copy；move construction 只保留 typeHash，移动后的新对象 state/refcount 仍为默认值，避免复制 registry 生命周期元数据
- `SetState`/`AddRef`/`Release` 不作为公开 API 暴露，只允许 `ResourceRegistry` 驱动；refcount 和 Ready 状态变化放到 registry 测试覆盖
- `ResourceTraits` 特化返回正确的 typeHash 和 typeName

#### 验证

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_resource_handle
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R duct_test_resource_handle
```

---

### 任务 4：实现 `ResourceRegistry`

#### 文件

- 创建 `engine/resource/resource_registry.h`
- 创建 `engine/resource/resource_registry.cpp`
- 可选创建 `engine/resource/resource_registry.inl`（若不想把模板实现直接写在 `.h` 末尾）
- 修改 `engine/resource/CMakeLists.txt`
- 创建 `tests/unit/resource/test_resource_registry.cpp`
- 修改 `tests/unit/resource/CMakeLists.txt`

#### 模板实现位置

`Load<T>`、`Get<T>`、`IsValid<T>`、`Unload<T>` 是 public 模板 API，定义必须对调用方可见：

- 可以直接写在 `resource_registry.h` 末尾
- 或写入 `resource_registry.inl`，并在 `resource_registry.h` 最后 `#include "engine/resource/resource_registry.inl"`
- 如果创建 `.inl`，也把它加入 `engine/resource/CMakeLists.txt` 的 source list / `source_group`，保持 IDE 文件树完整
- 不要只把模板定义放进 `resource_registry.cpp`，否则测试或下游模块实例化 `Load<RawData>` 时会链接失败

#### API 约定

```cpp
// resource_registry.h must include:
// - "engine/core/error/result.h"
// - "engine/core/io/vfs.h"
// - "engine/resource/resource_base.h"
// - "engine/resource/resource_handle.h"
// - "engine/resource/resource_traits.h"
// - <cstddef>, <cstdint>, <functional>, <memory>, <string>,
//   <string_view>, <type_traits>, <unordered_map>, <utility>, <vector>

namespace duct::resource {

class ResourceRegistry {
public:
    /// Construct a registry that reads files through the given VFS.
    /// The VFS must outlive the registry — the registry stores a non-owning pointer.
    explicit ResourceRegistry(duct::io::VFS& vfs);
    ~ResourceRegistry();

    ResourceRegistry(const ResourceRegistry&) = delete;
    ResourceRegistry& operator=(const ResourceRegistry&) = delete;
    ResourceRegistry(ResourceRegistry&&) noexcept;
    ResourceRegistry& operator=(ResourceRegistry&&) noexcept;

    template <typename T>
    [[nodiscard]] auto Load(std::string_view path) -> Result<ResourceHandle<T>>;

    template <typename T>
    [[nodiscard]] auto Get(ResourceHandle<T> handle) -> Result<std::reference_wrapper<T>>;

    template <typename T>
    [[nodiscard]] auto Get(ResourceHandle<T> handle) const
        -> Result<std::reference_wrapper<const T>>;

    template <typename T>
    [[nodiscard]] auto IsValid(ResourceHandle<T> handle) const noexcept -> bool;

    template <typename T>
    auto Unload(ResourceHandle<T> handle) -> Result<void>;

    [[nodiscard]] auto GetLoadedCount() const noexcept -> std::size_t;
    [[nodiscard]] auto GetSlotCount() const noexcept -> std::size_t;

    /// Direct access to the underlying VFS (for tests that need to mount paths).
    [[nodiscard]] auto GetVFS() noexcept -> duct::io::VFS&;

private:
    struct Slot {
        std::unique_ptr<ResourceBase> base;
        std::string path;
        std::uint32_t generation = 1;
    };

    [[nodiscard]] static auto NormalizeResourcePath(std::string_view path) -> Result<std::string>;
    [[nodiscard]] static auto ToSlotIndex(std::uint32_t handleIndex) noexcept -> std::uint32_t;
    [[nodiscard]] static auto ToHandleIndex(std::uint32_t slotIndex) noexcept -> std::uint32_t;

    duct::io::VFS* vfs_ = nullptr;
    std::vector<Slot> slots_;
    std::vector<std::uint32_t> freeList_;                 // zero-based slot indices
    std::unordered_map<std::string, std::uint32_t> pathIndex_; // normalized path -> zero-based slot index
    std::size_t loadedCount_ = 0;
};

} // namespace duct::resource
```

#### 语义

**通用实现约束**：

- `ResourceRegistry` 模板方法必须 `static_assert(std::is_base_of_v<ResourceBase, T>)`，避免非资源类型被 `static_cast` 下转
- `ResourceRegistry` 模板方法必须 `static_assert(std::is_move_constructible_v<T>)`，因为 `LoadFromBytes` 返回 `Result<T>` 后会 move 到 `std::unique_ptr<T>`。不要要求资源类型 copyable
- 从 `Result<T>` 取出资源值时必须使用 rvalue unwrap：`T resource = std::move(loadResult).Unwrap();`。当前 `Result<T>::Unwrap()` 在 lvalue 上返回 `T&`，`auto resource = loadResult.Unwrap();` 会尝试 copy move-only resource
- 当前 `Result<T>` 没有通用 `Propagate()` helper。跨返回类型传播错误时显式构造目标 Result，例如 `return Result<ResourceHandle<T>>::Err(err.GetError(), std::string(err.GetMessage()));`
- `handle.index` 是 1-based public sentinel；`slots_`、`freeList_`、`pathIndex_` 全部使用 0-based slot index。转换必须集中在 `ToSlotIndex` / `ToHandleIndex`，不要散落手写 `- 1` / `+ 1`
- `NormalizeResourcePath` 对 registry key 做轻量虚拟路径规范化：反斜杠转 `/`、保证前导 `/`、折叠重复 `/`、移除非根结尾 `/`。空路径、规范化后为 `/`、或包含 `.` / `..` path segment 时返回 `ErrorCode::InvalidPath`
- `pathIndex_` 必须使用规范化路径；`Slot::path` 存同一规范化路径，避免同一 VFS 文件因 `/a/b`、`a/b`、`\\a\\b` 被重复加载
- 不做大小写归一化。当前 VFS 实现未统一大小写，Resource v0 必须跟随当前 VFS 行为，避免 registry key 与实际解析语义不一致

**`Load<T>(path)`**：
1. 规范化 `path`。路径非法返回 `InvalidPath`
2. 检查 `pathIndex_` — 如 path 已用相同 type 加载，递增 refcount 返回已有 handle。如以不同 type 加载，返回 `ResourceTypeMismatch`
3. 通过 `vfs_->ReadBinary(normalizedPath)` 读取文件字节。`FileNotFound` 映射为 `ResourceNotFound`；其他 VFS 错误保留原始 `ErrorCode` 并补充 Resource 上下文 message
4. 从原始字节构造 `T`（通过 `ResourceTraits<T>::LoadFromBytes`）。如果 loader 返回错误，直接传播，不分配 slot；成功时用 `T resource = std::move(loadResult).Unwrap();` 取值
5. 从 `freeList_` 分配或复用 slot。新 slot 初始 generation 为 1；复用 slot 使用已递增 generation
6. `std::make_unique<T>(std::move(resource))` 存入 slot，设置 state 为 Ready，调用 `AddRef()` 使首个 handle refcount 为 1，插入 `pathIndex_`，递增 `loadedCount_`
7. 返回 `ResourceHandle<T>{.index = ToHandleIndex(slotIndex), .generation = slot.generation}`

**`Get<T>(handle)`**：
1. 验证 handle 非 null，`handle.index` 可转换为有效 slot index，slot 有资源，generation 匹配。null/stale/missing 返回 `ResourceNotFound`
2. 验证存储资源的 typeHash 与 `ResourceTraits<T>::GetTypeHash()` 匹配。不匹配返回 `ResourceTypeMismatch`
3. state != Ready 返回 `ResourceNotLoaded`
4. 返回存储 `T` 的引用

返回引用生命周期：

- `Get<T>` 返回的 `std::reference_wrapper<T>` 只在该资源仍加载、registry 未移动/销毁、且未对同一资源执行最终 `Unload` 前有效
- 调用方不得长期缓存 `T*` / `T&`。跨系统、跨帧引用应保存 `ResourceHandle<T>`，每次使用前重新 `Get<T>`
- `ResourceRegistry` v0 不保证并发 `Load/Get/Unload` 安全；多线程访问必须由调用方外部同步

**`Unload<T>(handle)`**：
1. 同 Get 验证
2. 递减 refcount。递减后 refcount > 0 返回 Ok
3. refcount 到 0：从 `pathIndex_` 移除，销毁资源，清空 path，标记 slot 为 free，递增 generation，递减 `loadedCount_`
4. generation 递增时避免回到 0；如溢出到 0，再递增一次，保证 `{0,0}` 始终只表示 null

#### 设计决策：T 继承 ResourceBase

`Get<T>` 的 downcast `static_cast<T*>(slot.base.get())` 要求 `T` 继承 `ResourceBase`。这是预期模式。每个资源类型继承 `ResourceBase`，在构造时传递 type hash。

#### 设计决策：移动语义

`ResourceRegistry` 内部使用 `duct::io::VFS*` 而不是引用成员。原因是引用成员不能被重新绑定，会让 move assignment 难以正确实现。v0 允许移动 registry，移动后：

- 目标对象接管 `vfs_`、slots、free list、path index 和 loaded count
- 源对象置为 moved-from 空状态：`vfs_ = nullptr`、容器为空、`loadedCount_ = 0`
- 对 moved-from 对象只允许析构和赋值；调用 `Load/GetVFS` 等需要 `DUCT_ASSERT(vfs_ != nullptr, ...)`

#### 测试

`duct_test_resource_registry`（assert 模式）：

测试 setup 模式：
1. 创建 `duct::io::VFS` 实例
2. `vfs.Mount({.virtualRoot = "/test/", .physicalRoot = "<temp_dir>"})` 挂载临时目录
3. 写测试文件到临时目录（如 `test_data.bin`，内容为 `"hello resource"`）
4. 创建 `ResourceRegistry registry(vfs)` — 注入 VFS 依赖
5. 通过 VFS 路径加载：`registry.Load<RawData>("/test/test_data.bin")`

测试项：
- 从 VFS 存在的文件路径 Load（使用 VFS mount 临时目录 + 测试写的测试文件）
- Load 返回有效 handle；Get 返回加载的数据
- 同一路径 Load 两次返回同一 handle（refcount > 1）
- 同一路径不同 type Load 返回 ResourceTypeMismatch。测试内可定义一个最小 `OtherRawData : ResourceBase` + `DUCT_RESOURCE_TRAITS(..., "test.resource.OtherRawData")`，不要为了这个测试新增生产资源类型
- Null handle Get 返回 ResourceNotFound
- Stale generation Get 返回 ResourceNotFound
- Unload 递减 refcount；第二次 Unload 销毁资源
- GetLoadedCount 反映 load/unload
- Move 构造/赋值正确，源对象为空
- 不存在的路径 Load 返回 ResourceNotFound
- 空路径、`"/"` 路径 Load 返回 InvalidPath
- 包含 `.` / `..` segment 的路径 Load 返回 InvalidPath
- `"/test/file.bin"` 与 `"test\\file.bin"`（Windows）/ `"test/file.bin"` 规范化后命中同一缓存项
- `IsValid<T>` 对 null、stale、wrong type、unloaded handle 返回 false；对 Ready 且 type 匹配的 handle 返回 true
- 最终 Unload 后，再次 Unload 同一 handle 返回 ResourceNotFound

#### 验证

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_resource_registry
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R duct_test_resource_registry
```

---

### 任务 5：实现 `RawData` 资源类型

#### 文件

- 修改 `engine/resource/CMakeLists.txt`
- 创建 `engine/resource/resource_types/raw_data.h`
- 创建 `engine/resource/resource_types/raw_data.cpp`
- 创建 `tests/unit/resource/test_raw_data_resource.cpp`
- 修改 `tests/unit/resource/CMakeLists.txt`

#### 目的

`RawData` 是最小具体资源类型，用于集成测试。封装 `std::vector<std::byte>`，通过读取 VFS 文件为原始字节加载。验证完整的 `Load → Get → Unload` 管线，不依赖尚不存在的 mesh/texture 代码。

#### RawData 类型

```cpp
// 在 resource_types/raw_data.h 中
// raw_data.h must include:
// - "engine/resource/resource_base.h"
// - "engine/resource/resource_traits.h"
// - <cstddef>, <vector>

namespace duct::resource {

class RawData : public ResourceBase {
public:
    RawData();
    explicit RawData(std::vector<std::byte> data);

    [[nodiscard]] auto GetData() const noexcept -> const std::vector<std::byte>&;
    [[nodiscard]] auto GetSize() const noexcept -> std::size_t;

private:
    std::vector<std::byte> data_;
};

} // namespace duct::resource

DUCT_RESOURCE_TRAITS(duct::resource::RawData, "duct.resource.RawData")
```

`RawData::LoadFromBytes` 在 `raw_data.cpp` 中、`namespace duct::resource` 内手动定义（宏仅声明，不提供实现体）：
```cpp
auto ResourceTraits<RawData>::LoadFromBytes(std::span<const std::byte> data) -> Result<RawData> {
    return Result<RawData>::Ok(RawData(std::vector<std::byte>(data.begin(), data.end())));
}
```

#### 测试

`duct_test_raw_data_resource`（assert 模式）：

测试 setup 同 Task 4（VFS + 临时目录 + `ResourceRegistry(vfs)`）。

- 将小文本文件作为 RawData 加载，验证内容匹配
- Load + Get + 验证数据指针稳定性
- Load + Unload + 再次 Load（同一路径）正确（slot 复用）
- 加载不存在的文件返回 ResourceNotFound
- `ResourceTraits<RawData>::GetTypeName()` 返回 `"duct.resource.RawData"`，hash 与 `ResourceTypeHash("duct.resource.RawData")` 一致

#### 验证

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_raw_data_resource
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R duct_test_raw_data_resource
```

---

### 任务 6：Include Boundary 规则

#### 文件

- 修改 `tools/check_include_boundaries.py`

#### 实施

在 `RULES` 中 Scene 规则附近添加：

```python
(
    "engine/resource/**",
    [
        r'"engine/rendering/',
        r'"engine/platform/',
        r'"engine/application/',
        r'"engine/ecs/',
        r'"engine/scene/',
        r'"engine/serialization/',
        r"<vulkan/",
        r'"vulkan/',
        r"<SDL3/",
        r'"SDL3/',
        r"<SDL_",
        r'"SDL_',
        r"<entt/",
        r'"entt/',
        r"<EnTT/",
        r'"EnTT/',
    ],
    "engine/resource must not include rendering, platform, application, ECS, Scene, Serialization, SDL, Vulkan, or EnTT headers",
),
```

Resource v0 允许 include `engine/core/`（VFS、Result、Log）。不依赖 `engine/serialization/`（type hash 自实现 FNV-1a）。

同时添加 Resource 单元测试边界，避免测试绕过模块边界直接 include 上层或同层实现：

```python
(
    "tests/unit/resource/**",
    [
        r'"engine/rendering/',
        r'"engine/platform/',
        r'"engine/application/',
        r'"engine/ecs/',
        r'"engine/scene/',
        r'"engine/serialization/',
        r"<vulkan/",
        r'"vulkan/',
        r"<SDL3/",
        r'"SDL3/',
        r"<entt/",
        r'"entt/',
    ],
    "resource unit tests must not include rendering, platform, application, ECS, Scene, Serialization, SDL, Vulkan, or EnTT headers",
),
```

#### 验证

```powershell
python tools\check_include_boundaries.py --root .
```

---

### 任务 7：同步架构注册文档

#### 文件

- 修改 `docs/architecture/00-overview.md`
- 修改 `docs/architecture/AGENTS.md`
- 修改 `docs/architecture/05-infrastructure/module-registry.md`

#### 实施

1. `00-overview.md` 的 Phase 2 status update 补充：`duct_resource` v0 target 已落地，当前为 CPU-only ResourceHandle/ResourceRegistry/RawData 核心，尚未接入 GPU Bridge、ECS、Serialization、Asset Pipeline
2. `docs/architecture/AGENTS.md` 如有当前 target/status 清单，补充 Resource v0 已实现状态
3. `module-registry.md` 同步三处信息：
   - 当前已实现 target 列表加入 `duct_resource`
   - Resource 行说明区分“当前 v0 直接依赖：`duct_core`”与“完整规划依赖：`duct_core`、`duct_ecs`、`duct_gpu_bridge`、`duct_serialization`”
   - target_link_libraries 示例或传递依赖表中给 `duct_resource` 标注 v0 只链接 `duct_core`，未来 Mesh/Texture/GPU upload 批次再扩展
4. 不修改完整 Resource 架构方向：`06-resource.md` 仍描述最终系统；本批次只补当前实现状态，避免把 v0 限制误写成长期架构

#### 验证

文档同步任务不需要单独构建；最终验证阶段覆盖仓库构建和 include-boundary。

---

### 任务 8：最终验证

运行项目基线：

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure
python tools\check_include_boundaries.py --root .
```

---

## 7. 测试 CMake 模式

每个 Resource 测试可执行文件采用以下模式：

```cmake
add_executable(duct_test_resource_handle
    test_resource_handle.cpp
)

target_link_libraries(duct_test_resource_handle PRIVATE
    duct_resource
)

duct_set_target_warnings(duct_test_resource_handle)

add_test(NAME duct_test_resource_handle COMMAND duct_test_resource_handle)
set_tests_properties(duct_test_resource_handle PROPERTIES LABELS unit)
```

重复用于：`duct_test_resource_registry`、`duct_test_raw_data_resource`。

---

## 8. 里程碑检查清单

- [ ] `duct_resource` target 构建通过
- [ ] `ResourceHandle<T>` null/equality/hash 正确
- [ ] `ResourceBase` typeHash/default state/move-only 语义正确
- [ ] `ResourceRegistry::Load<T>` 产生有效 handles
- [ ] `ResourceRegistry::Get<T>` 返回正确的类型化引用
- [ ] `ResourceRegistry::Unload<T>` 释放 refcount 并回收 slots
- [ ] 重复 Load 返回同一 handle，不同 type 的 Load 返回错误
- [ ] Stale handle 的 Get/Unload 返回 ResourceNotFound
- [ ] `RawData` 资源类型加载并正确 round-trip 文件内容
- [ ] 现有 core/serialization/ECS/scene 测试仍通过
- [ ] 完整 CTest 基线通过
- [ ] Include-boundary checker 通过
- [ ] `engine/resource/**` 无 rendering/platform/application/ECS/Serialization/EnTT 依赖
- [ ] `tests/unit/resource/**` 无 rendering/platform/application/ECS/Serialization/EnTT 依赖
- [ ] `00-overview.md`、`docs/architecture/AGENTS.md`、`module-registry.md` 已同步 Resource v0 当前状态

---

## 9. 建议 Commit 切片

1. `feat(core): add resource error codes`
2. `feat(resource): add resource target, ResourceHandle, ResourceTraits, and ResourceBase`
3. `feat(resource): add ResourceRegistry with Load/Get/Unload`
4. `feat(resource): add RawData resource type`
5. `test(resource): add include boundary coverage`
6. `docs(resource): sync resource v0 architecture status`

---

## 10. 变更记录

| 日期 | 变更 | 说明 |
|------|------|------|
| 2026-05-03 | 初始计划 | Resource v0 范围定义 — 最小 handle/registry/lifecycle 为下游 Mesh/Scene Renderer 提供资源引用骨架 |
| 2026-05-03 | 迁移到 implementation | 从 `docs/plans/` 迁移至 `docs/implementation/`，统一实施计划格式 |
| 2026-05-03 | 深度 review 修复 | (1) ResourceRegistry 添加 VFS 依赖注入 (2) 区分 Resource* vs Asset* 错误码语义 (3) DUCT_RESOURCE_TRAITS 宏补全 LoadFromBytes 声明 (4) include-boundary 追加 engine/serialization/ (5) 标注 Loading 状态为 async 预留 (6) 标注 FNV-1a 重复为已知技术债务 (7) 修正 VFS API 名称为 ReadBinary (8) 修正 TypeRegistry 使用说明 (9) 补充测试 VFS setup 模式 |
| 2026-05-03 | 计划 review 加固 | 修正 CMake 顺序、移除未使用 `ResourceAlreadyLoaded`、前移 `ResourceTraits`、细化 registry slot/index/path/refcount/move 语义，并补充架构注册文档同步任务 |
| 2026-05-03 | 二轮查漏补缺 | 补充模板实现必须在 header/inl、`ResourceTypeHash` 必须 header inline constexpr、trait 宏全局展开约束、引用生命周期、线程安全边界、路径 traversal 校验、Resource 单元测试 include-boundary |
| 2026-05-03 | 工程化收尾 | (1) `DUCT_RESOURCE_TRAITS` 宏尾部加 `;`，消除 MSVC call-site 强依赖 (2) FNV-1a 提取至 `engine/core/hash/stable_type_hash.h`（L1），Serialization 和 Resource 共用，消除代码重复 (3) 资源类型构造使用 `ResourceTypeHash("name")` 直接计算 hash，构造可 inline 无需等待 trait 特化可见 |
