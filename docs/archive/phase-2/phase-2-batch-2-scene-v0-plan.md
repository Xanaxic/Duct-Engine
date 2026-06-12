<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Phase 2 Batch 2 — Scene v0 最小核心实施计划

> 文档性质：可分发给次级模型执行的任务计划。
> 创建日期：2026-04-30，复审修订：2026-05-02
> 当前基线：Phase 2 Batch 1 完成（ECS + Serialization 模块落地，`duct_ecs` / `duct_serialization` 构建通过，测试通过）。
> 核心目标：建立 L5 Scene 模块的最小可用核心（Transform 层级、名称/标签查找、二进制场景文件保存/加载），为后续 Scene Renderer、Physics 等提供场景数据骨架。
> 约束来源：`docs/engineering/agent-coding-guidelines.md`、`docs/engineering/project-coding-overrides.md`、`docs/architecture/00-overview.md`、`docs/architecture/01-core/04-ecs.md`、`docs/architecture/01-core/14-serialization.md`、`docs/architecture/02-systems/05-scene-world.md`。

---

## 1. 复审摘要

方向正确：Scene v0 应作为纯 ECS 驱动的 L5 模块，提供 Transform 层级、名称/标签查找和最小场景二进制 save/load，不依赖 rendering/platform/application。

前一版计划不可直接执行，主要阻塞点：

- 使用了 `doctest`，而仓库当前单元测试是独立的 `assert` 可执行文件（`int main()` 模式）。
- include-boundary 规则格式不匹配 `tools/check_include_boundaries.py` 当前要求的 `(scope_glob, forbidden_patterns, description)` 三元组。
- 多处 `duct::ecs::World`、`Result<T>`、`System`、`BinaryWriter`/`BinaryReader` API 细节与当前仓库实际不符。
- 将层级循环检测留给调用方，与 `docs/architecture/02-systems/05-scene-world.md` 要求冲突（该文档要求防御性循环处理）。
- 未明确定义 facade 所有权规则、tag 索引重建行为、load 前置条件、重复 tag 失败处理、部分加载行为。
- 序列化描述为"通用组件序列化"，但实际仅序列化场景部分。本修订使 v0 文件格式明确化。

---

## 2. 给次级模型的统一执行协议

### 2.1 必读文件

所有任务必读：

- `.github/copilot-instructions.md`
- `docs/engineering/agent-coding-guidelines.md`
- `docs/engineering/project-coding-overrides.md`
- `docs/architecture/00-overview.md`
- `docs/architecture/01-core/04-ecs.md`
- `docs/architecture/01-core/14-serialization.md`
- `docs/architecture/02-systems/05-scene-world.md`
- 本文档

按任务区域额外阅读：

| 任务区域 | 额外阅读 |
|----------|----------|
| Task 1: 序列化扩展 | `engine/serialization/reflection_registry.h`、`engine/serialization/binary_writer.cpp`、`engine/serialization/binary_reader.cpp` |
| Task 2-3: Scene target + 组件 | `engine/ecs/world.h`、`engine/ecs/system.h`、现有 `engine/scene/CMakeLists.txt` 同级 target 的 CMake 模式 |
| Task 4: ECS 查询 API | `engine/ecs/world.h`（现有 `ForEach` / `AddComponent` 位置）、`tests/unit/ecs/test_world.cpp`、`tests/unit/ecs/test_system.cpp` |
| Task 5: 层级计算 | `engine/scene/components/transform.h`、`engine/scene/components/hierarchy.h` |
| Task 6: SceneWorld | `engine/ecs/world.h`（EntityHandle、CreateEntity / DestroyEntity API） |
| Task 7: 序列化 | `engine/serialization/binary_writer.h`、`engine/serialization/binary_reader.h`、`engine/scene/scene_world.h` |
| Task 8: include boundary | `tools/check_include_boundaries.py` |

### 2.2 每个任务的固定输出

次级模型完成每个任务后必须报告：

- 修改文件列表（按目录分组）
- 新增/修改的 public API（函数签名、类定义、枚举值）
- 是否改变 CMake target / link 关系
- 是否新增第三方依赖（本批次不应有）
- 新增/修改的测试名称和 CTest 标签
- 实际执行的验证命令和完整输出
- 未完成项、阻塞项、后续风险

### 2.3 禁止事项

- 不要将 EnTT 类型（`entt::entity`、`entt::registry`、`entt::view` 等）暴露到 Scene public header 中；Scene 通过 `duct_ecs` 公开 API 访问 ECS
- 不要让 Scene 依赖 `duct_platform`、`duct_rhi`、`duct_frame_graph`、`duct_gpu_bridge`、`duct_application`
- 不要在 Component 中放置业务逻辑；Component 保持纯数据结构
- 不要用 `bool` / `nullptr` / 静默 fallback 表达错误；统一使用 `duct::Result<T>` / `duct::Result<void>`
- 不要使用 C++ 异常
- 不要修改与任务无关的文件
- 不要做大面积格式化或重排无关代码
- 不要通过注释掉测试、禁用警告来"修复"构建问题

### 2.4 必须停止并升级的情况

次级模型遇到以下情况不得继续：

- 需要在 `engine/rendering/` 或 `engine/platform/` 或 `engine/application/` 中修改代码
- 需要直接 include `<entt/...>` 或 `entt::registry`（应通过 `duct_ecs` API）
- Component 设计需要包含逻辑（应放到 System/Facade/Serializer）
- 测试失败且无法在 30 分钟内定位原因

---

## 3. 本批次范围

### 3.1 范围内

- 新 static library target：`duct_scene`
- 纯数据组件：
  - `duct::scene::Transform`（position/rotation/scale + 反射）
  - `duct::scene::LocalToWorld`（运行时缓存）
  - `duct::scene::Parent` / `duct::scene::Children`（层级）
  - `duct::scene::TransformDirty`（脏标记 tag）
  - `duct::scene::Name` / `duct::scene::Tag`（查找）
- `Transform` 反射和 binary round-trip 支持
- `DeducePropertyType<duct::math::float3>()` 和 `DeducePropertyType<duct::math::Quat>()`
- `BinaryWriter` / `BinaryReader` 支持 `PropertyType::Quat`
- ECS 公开查询 API 基础：`TryGetComponent`、`HasAllComponents`、`ForEachEntityWith`，替换旧的 `ForEach`
- `ComputeWorldTransforms` 系统（dirty-subtree 遍历、循环检测、最大深度守卫）
- `SceneWorld` facade（场景实体创建/销毁、父子管理、名称查找、唯一标签查找、索引重建）
- 最小 `.ductscene` 二进制 buffer 序列化器（Transform + Parent/Name/Tag 元数据）
- 每个任务的单元测试
- `engine/scene/**` 的 include-boundary 规则

### 3.2 范围外

- 渲染集成、Mesh 组件、Camera、Light、Visibility、Culling、LOD、Octree/Spatial 查询、Streaming Sector、Prefab、编辑器 UI、脚本绑定、物理集成、多场景合成
- 通用 ECS World 序列化（v0 仅序列化通过 `SceneWorld::CreateEntity()` 创建或拥有 `Transform` 的实体）

---

## 4. 代码风格硬约束

Scene 组件必须保持纯数据结构：

```cpp
// ✅ 正确：纯数据，DUCT_REFLECT 宏
namespace duct::scene {

struct Transform {
    duct::math::float3 position{};
    duct::math::Quat rotation = duct::math::Quat::Identity();
    duct::math::float3 scale{1.0F, 1.0F, 1.0F};

    DUCT_REFLECT()
};

} // namespace duct::scene

// ❌ 错误：组件中包含逻辑
struct Transform {
    float3 position;
    void UpdateMatrix() { ... }  // 不允许
};
```

### 4.1 全局约束

1. **Scene 不得 include 或链接** rendering、platform、application、SDL、Vulkan
2. **Scene 不得包含 `<entt/...>`** 或直接使用 `entt::registry`。所有访问通过 `duct_ecs` 公开 API
3. **Component 保持纯数据**。所有行为在 System/Facade/Serializer 中
4. **迭代期间的结构性 ECS 变更**：先收集 EntityHandle，后修改
5. **Scene-owned entity 定义**：拥有 `duct::scene::Transform` 的实体
6. **`SceneWorld` 是支持的修改路径**。直接 `World::DestroyEntity` 或 `Tag` 直接修改可能使 facade 索引过期。提供 `SceneWorld::RebuildIndices()` 用于恢复和加载
7. **`SceneSerializer::Load` v0 前置条件**：目标 `World` 必须为空。非空返回 `Err(InvalidData, ...)`
8. **空 tag 字符串 = 移除标签**。重复非空 tag 为错误
9. **空 name 字符串允许**
10. **`Children` 和 `LocalToWorld` 是运行时/缓存组件**，不直接序列化，load 后重建
11. **Scene v0 优先使用新的 ECS 查询辅助方法**：`ForEachEntityWith<T...>` / `TryGetComponent<T>` / `HasAllComponents<T...>`

---

## 5. 当前 API 事实

模型执行时必须以下述事实为准，不可假设 API：

- `duct::ecs::EntityHandle` 声明在 `engine/core/identity/entity_handle.h`，namespace `duct::ecs`
- `duct::ecs::World` 现有 API：`CreateEntity`、`DestroyEntity`、`IsEntityValid`、`AddComponent`、`RemoveComponent`、`GetComponent`、`HasComponent`、`ForEach`、`Clear`、`GetEntityCount`
- 本计划新增 `TryGetComponent`、`HasAllComponents`、`ForEachEntityWith`，**同时删除旧 `ForEach`**，并迁移所有现有调用点
- `duct::ecs::System` 存储 protected `world_`；子类构造函数调用 `duct::ecs::System(world)`
- 单元测试使用 `<cassert>` + `int main()`，非 doctest
- `Result<T>::Unwrap()` 对 lvalue 结果返回引用。不要对临时表达式取 `Unwrap()` 的地址
- `BinaryWriter`/`BinaryReader` 已支持 `Float2/3/4`、string、标量类型、`EntityHandle`；**尚未支持 `PropertyType::Quat`**

---

## 6. 任务拆分

### 任务 1：扩展反射/二进制序列化支持 Scene Math

#### 文件

- 修改 `engine/serialization/reflection_registry.h`
- 修改 `engine/serialization/binary_writer.cpp`
- 修改 `engine/serialization/binary_reader.cpp`
- 修改 `tests/unit/serialization/test_reflection_macros.cpp`
- 如在 `test_binary_reader.cpp` / `test_binary_writer.cpp` 中添加更合适的 round-trip 测试则更好

#### 实施

1. 在 `reflection_registry.h` 添加 math includes：
   - `engine/core/math/vec3.h`
   - `engine/core/math/quat.h`
2. namespace `duct::serial` 添加 `DeducePropertyType` 特化：
   - `duct::math::float3` → `duct::core::PropertyType::Float3`
   - `duct::math::Quat` → `duct::core::PropertyType::Quat`
3. `BinaryWriter::WritePropertyValue` 添加 `PropertyType::Quat` 处理：写四个 float 为 little-endian `u32` 位模式（与 `Float4` 一致）
4. `BinaryReader::ReadPropertyValue` 添加 `PropertyType::Quat` 处理：读四个 `u32`，`std::memcpy` 到 float
5. 测试使用 `assert`，扩展 `TestDeducePropertyType()` 检查 `float3` 和 `Quat`
6. 添加或扩展 binary 序列化 round-trip 测试（包含 `duct::math::Quat`，验证 x/y/z/w 存活）

#### 验证

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_serialization
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_reflection_macros
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R "duct_test_reflection_macros|duct_test_binary"
```

---

### 任务 2：创建 `duct_scene` Target 和测试目录

#### 文件

- 创建 `engine/scene/CMakeLists.txt`
- 创建 `engine/scene/scene.cpp`
- 修改 `engine/CMakeLists.txt`（添加 `add_subdirectory(scene)`）
- 创建 `tests/unit/scene/CMakeLists.txt`
- 修改 `tests/unit/CMakeLists.txt`（添加 `add_subdirectory(scene)`）

#### 实施

1. `engine/CMakeLists.txt` 中在 serialization 后添加 `add_subdirectory(scene)`
2. `tests/unit/CMakeLists.txt` 中在 serialization 后添加 `add_subdirectory(scene)`
3. `engine/scene/CMakeLists.txt` 创建 static library `duct_scene`，初始包含 `scene.cpp`
4. `duct_scene` public include directory = `${PROJECT_SOURCE_DIR}`
5. `duct_scene` 公开链接 `duct_ecs` 和 `duct_serialization`
6. 匹配现有 engine target 的 compile features、compile definitions、platform definitions、`duct_set_target_warnings`、`source_group` 风格
7. `tests/unit/scene/CMakeLists.txt` 初始为空占位注释

#### 验证

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_scene
```

---

### 任务 3：添加 Scene 组件

#### 文件

- 创建 `engine/scene/components/transform.h`
- 创建 `engine/scene/components/transform.cpp`
- 创建 `engine/scene/components/hierarchy.h`
- 创建 `engine/scene/components/name_tag.h`
- 修改 `engine/scene/CMakeLists.txt`
- 创建 `tests/unit/scene/test_scene_components.cpp`
- 修改 `tests/unit/scene/CMakeLists.txt`

#### 组件约定

**`Transform`**（namespace `duct::scene`）：
- `duct::math::float3 position{}`
- `duct::math::Quat rotation = duct::math::Quat::Identity()`
- `duct::math::float3 scale{1.0F, 1.0F, 1.0F}`
- 有 `DUCT_REFLECT()`，反射属性：`position`、`rotation`、`scale`

**`LocalToWorld`**：
- `duct::math::float4x4 matrix = duct::math::float4x4::Identity()`
- v0 无反射

**`Parent`**：
- `duct::ecs::EntityHandle entity = duct::ecs::EntityHandle::Null()`
- v0 无反射（parent 作为场景元数据序列化）

**`Children`**：
- `std::vector<duct::ecs::EntityHandle> entities{}`
- 仅运行时

**`TransformDirty`**：
- 空 tag 组件

**`Name`**：
- `std::string value{}`

**`Tag`**：
- `std::string value{}`
- 唯一性由 `SceneWorld` 强制，非组件自身

#### 测试

使用 `duct_test_scene_components` 可执行文件（assert 模式）：

- `Transform` 默认值
- `LocalToWorld` identity 默认值
- `Parent` 默认 null
- `Children` 默认空
- `Name` / `Tag` 默认空
- `Transform` 反射注册成功，报告 `Float3`、`Quat`、`Float3` 属性
- `Transform` binary round-trip（含 rotation x/y/z/w）

#### 验证

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_scene_components
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R duct_test_scene_components
```

---

### 任务 4：添加 ECS 公开查询 API 基础

#### 文件

- 修改 `engine/ecs/world.h`
- 修改 `tests/unit/ecs/test_world.cpp`
- 修改 `tests/unit/ecs/test_system.cpp`
- 修改 `docs/architecture/01-core/04-ecs.md`

#### 目的

阻止 Scene 向直接 EnTT 使用漂移。`duct_ecs` 作为 EnTT 的唯一所有者；Scene 及后续系统使用小型、稳定的公开查询接口。

不得在公开头文件中暴露 `entt::registry`、`entt::view`、`entt::entity`。

#### API 约定

将以下方法添加到 `duct::ecs::World` 公开部分：

```cpp
template <typename T>
[[nodiscard]] auto TryGetComponent(EntityHandle entity) noexcept -> T*;

template <typename T>
[[nodiscard]] auto TryGetComponent(EntityHandle entity) const noexcept -> const T*;

template <typename... T>
[[nodiscard]] auto HasAllComponents(EntityHandle entity) const noexcept -> bool;

template <typename... Component, typename Fn>
void ForEachEntityWith(Fn&& func);

template <typename... Component, typename Fn>
void ForEachEntityWith(Fn&& func) const;
```

**同时删除旧的 `ForEach` 声明和实现**。这是有意的早期 API 清理：新旧引擎代码都使用 `ForEachEntityWith`。

#### 语义

- `TryGetComponent<T>` 对 null/invalid/missing 返回 `nullptr`。不分配，不返回 `Result`（用于可选/快速路径读取）
- `HasAllComponents<T...>` 对 null/invalid handles 返回 false
- `ForEachEntityWith<T...>` 回调接收 `EntityHandle` 作为第一个参数，随后是组件引用
- Const `ForEachEntityWith<const T...>` 必须传递 const 组件引用
- 不改变 entity handle 转换语义
- 不添加直接 registry 访问器

#### 测试

扩展 `tests/unit/ecs/test_world.cpp`（assert 模式）：

- `TryGetComponent` 对存在组件返回指针，对 missing/null/destroyed 返回 nullptr
- Const `TryGetComponent` 返回 const 指针
- `HasAllComponents<A, B>` 仅当所有组件存在时为 true
- `ForEachEntityWith<A, B>` 迭代预期匹配实体
- `test_world.cpp` 不再引用 `ForEach`
- `test_system.cpp` 使用 `world_.ForEachEntityWith`

#### 验证

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_world
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_system
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R "duct_test_world|duct_test_system"
```

---

### 任务 5：实现 `ComputeWorldTransforms`

#### 文件

- 创建 `engine/scene/systems/compute_world_transforms.h`
- 创建 `engine/scene/systems/compute_world_transforms.cpp`
- 修改 `engine/scene/CMakeLists.txt`
- 创建 `tests/unit/scene/test_compute_world_transforms.cpp`
- 修改 `tests/unit/scene/CMakeLists.txt`

#### API 约定

```cpp
namespace duct::scene {

class ComputeWorldTransforms final : public duct::ecs::System {
public:
    explicit ComputeWorldTransforms(duct::ecs::World& world);
    void OnUpdate() override;

    static constexpr int kMaxHierarchyDepth = 256;
};

} // namespace duct::scene
```

#### 算法

1. 收集所有带 `TransformDirty` 的实体到 vector
2. 对每个 dirty 实体，确定更新根节点：沿 parent 链向上爬，停在第一个 clean/invalid/root parent；爬升期间检测循环，发现则 log/skip 该分支
3. 去重更新根节点
4. 对每个更新根，递归计算：
   - local matrix = `duct::math::float4x4::TRS(position, rotation, scale)`
   - world matrix = parent world * local；无 parent 时 world = local
   - 添加/赋值 `LocalToWorld`
   - 递归直接子节点（即使不 dirty，dirty parent 影响子树）
   - 移除已完成实体的 `TransformDirty`
5. 维护递归路径集合检测循环。发现循环则 `DUCT_LOG_ERROR` 并停止该分支
6. 强制执行 `kMaxHierarchyDepth`。超过则 log error/warn 并停止该分支（release build 也避免无限递归）

#### 边界情况

- Parent handle 为 null：实体为 root
- Parent handle 无效/缺失 `LocalToWorld`：视为 root，log warning/error
- 实体没有 `Transform`：跳过，如存在 dirty 则清除
- 实体 `Children` 条目过期/无效：跳过过期子节点
- 迭代中删除 `TransformDirty` 不允许。先收集，递归内/后修改

#### 测试

`duct_test_scene_compute_world_transforms`（assert 模式）：

- 单 root 计算 translation 到 `LocalToWorld`
- Parent + child world matrix 包含父子 translation
- 三层层级正确
- Dirty parent 更新 clean child 子树
- Clean parent 下的 dirty child 使用 parent world matrix
- 更新后 dirty tag 被移除
- `Children` 中的循环不挂起（如在 `SceneWorld` 阻止前手动构造循环）
- 深度 > 256 不挂起

#### 验证

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_scene_compute_world_transforms
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R duct_test_scene_compute_world_transforms
```

---

### 任务 6：实现 `SceneWorld` Facade

#### 文件

- 创建 `engine/scene/scene_world.h`
- 创建 `engine/scene/scene_world.cpp`
- 修改 `engine/scene/CMakeLists.txt`
- 创建 `tests/unit/scene/test_scene_world.cpp`
- 修改 `tests/unit/scene/CMakeLists.txt`

#### API 约定

```cpp
namespace duct::scene {

class SceneWorld {
public:
    explicit SceneWorld(duct::ecs::World& world);

    [[nodiscard]] auto GetWorld() noexcept -> duct::ecs::World&;
    [[nodiscard]] auto GetWorld() const noexcept -> const duct::ecs::World&;

    [[nodiscard]] auto CreateEntity() -> duct::ecs::EntityHandle;
    [[nodiscard]] auto DestroyEntity(duct::ecs::EntityHandle entity) -> duct::Result<void>;

    [[nodiscard]] auto SetParent(duct::ecs::EntityHandle child,
                                 duct::ecs::EntityHandle parent) -> duct::Result<void>;
    [[nodiscard]] auto ClearParent(duct::ecs::EntityHandle child) -> duct::Result<void>;
    [[nodiscard]] auto GetParent(duct::ecs::EntityHandle entity) const
        -> std::optional<duct::ecs::EntityHandle>;
    [[nodiscard]] auto GetChildren(duct::ecs::EntityHandle entity) const
        -> std::vector<duct::ecs::EntityHandle>;

    [[nodiscard]] auto SetName(duct::ecs::EntityHandle entity, std::string name)
        -> duct::Result<void>;
    [[nodiscard]] auto GetName(duct::ecs::EntityHandle entity) const -> std::string;
    [[nodiscard]] auto FindByName(std::string_view name) const
        -> std::vector<duct::ecs::EntityHandle>;

    [[nodiscard]] auto SetTag(duct::ecs::EntityHandle entity, std::string tag)
        -> duct::Result<void>;
    [[nodiscard]] auto RemoveTag(duct::ecs::EntityHandle entity) -> duct::Result<void>;
    [[nodiscard]] auto FindByTag(std::string_view tag) const
        -> std::optional<duct::ecs::EntityHandle>;

    [[nodiscard]] auto RebuildIndices() -> duct::Result<void>;
    [[nodiscard]] auto GetSceneEntityCount() const -> std::size_t;

private:
    duct::ecs::World* world_ = nullptr;
    std::unordered_map<std::string, duct::ecs::EntityHandle> tagIndex_;
};

} // namespace duct::scene
```

#### 行为约定

- **`CreateEntity()`**：创建 World 实体并添加 `Transform` + `LocalToWorld` + `TransformDirty`
- **`DestroyEntity(entity)`**：验证实体；递归销毁后代；从 parent `Children` 中移除；移除 `tagIndex_` 中所有受影响 tag；使用 visited set 防止无限递归
- **`SetParent(child, parent)`**：验证 child；null parent 委托给 `ClearParent`；验证 parent；拒绝 self-parent；通过沿 parent 祖先向上遍历拒绝循环；从旧 parent 移除 child；设置/替换 child 的 `Parent`；添加/更新 parent 的 `Children`；标记 child dirty
- **`ClearParent(child)`**：移除 parent 关系和旧 parent 的 child-list 条目
- **`GetChildren(entity)`**：返回副本，过滤过期无效 handles
- **`SetName`**：添加或更新 `Name`
- **`FindByName`**：O(n) 扫描 `Name` 组件，可返回多个实体
- **`SetTag(entity, "")`**：移除 tag
- **`SetTag(entity, tag)`**：拒绝其他有效实体持有的重复 tag
- **`FindByTag`**：通过 `tagIndex_` O(1) 查找
- **`RebuildIndices()`**：扫描 `Tag` 组件，清除 `tagIndex_`，对重复非空 tag 返回 `Err(AlreadyExists, ...)`
- 所有 facade 方法对失败返回显式 `Result`，不静默忽略

#### 测试

`duct_test_scene_world`（assert 模式）：

- `CreateEntity` 添加预期组件
- Parent/child set、clear、reparent 同时更新 `Parent` 和 `Children`
- Self-parent 和祖先循环被拒绝
- 销毁 parent 级联删除 children 并移除 tags
- 销毁 child 从 parent children 中移除
- Name 可重复，`FindByName` 返回所有匹配
- 唯一 tag 查找正确
- 重复 tag 返回 `ErrorCode::AlreadyExists`
- 空 tag 移除 tag
- `RebuildIndices` 检测手动修改组件后的重复 tag
- Invalid/null handles 返回显式错误

#### 验证

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_scene_world
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R duct_test_scene_world
```

---

### 任务 7：实现 Scene 二进制 Save/Load

#### 文件

- 创建 `engine/scene/scene_serializer.h`
- 创建 `engine/scene/scene_serializer.cpp`
- 修改 `engine/scene/CMakeLists.txt`
- 创建 `tests/unit/scene/test_scene_serializer.cpp`
- 修改 `tests/unit/scene/CMakeLists.txt`

#### API 约定

```cpp
namespace duct::scene {

class SceneSerializer {
public:
    explicit SceneSerializer(duct::core::TypeRegistry& registry);

    [[nodiscard]] auto Save(const SceneWorld& sceneWorld) const
        -> duct::Result<std::vector<std::byte>>;
    [[nodiscard]] auto Load(SceneWorld& sceneWorld, std::span<const std::byte> data) const
        -> duct::Result<void>;

private:
    duct::core::TypeRegistry* registry_ = nullptr;
};

} // namespace duct::scene
```

#### 文件格式 v0

所有整数 little-endian：

```text
[SceneHeader]
  u32 magic              // "SCN0" little-endian
  u32 version            // 1
  u32 entityCount
  u32 transformSectionSize

[TransformSection]
  bytes from BinaryWriter 包含恰好 entityCount 个 Transform 对象

[MetadataSection 重复 entityCount 次]
  u8 flags
     bit 0: hasParent
     bit 1: hasName
     bit 2: hasTag
  if hasParent: u32 parentIndex
  if hasName:   u32 utf8ByteLength + bytes
  if hasTag:    u32 utf8ByteLength + bytes
```

Parent index 引用保存的 transform 实体顺序。不要对 parent 关系写入原始 `EntityHandle` 值——运行时 handles 跨 load 不可移植。

#### Save 约定

1. 幂等注册 `Transform` 反射到 `TypeRegistry`
2. 单次 `ForEachEntityWith<Transform>` 收集中收集：entity handle 顺序、transform 组件、可选 parent handle、name、tag；建立 entity handle → saved index 映射
3. 如非 null parent 指向不在保存集合中的实体，返回 `Err(InvalidData, ...)`
4. 通过 `BinaryWriter` 每保存实体序列化恰好一个 `Transform` 对象
5. 在 transform section 后写入 metadata
6. 拒绝超过 `std::uint32_t` max 的计数/大小
7. 成功保存空场景

#### Load 约定

1. 要求目标 `sceneWorld.GetWorld().GetEntityCount() == 0`
2. 在读取任何数据前验证最小 header 大小、magic、version、section bounds、metadata bounds
3. 幂等注册 `Transform` 反射
4. 在 transform section 上开始 `BinaryReader`，要求 `reader.GetObjectCount() == entityCount`
5. 通过 `SceneWorld::CreateEntity()` 创建 `entityCount` 个场景实体
6. 每实体读取一个 `Transform` 对象并赋值给已有 `Transform`
7. 验证 transform section 校验和
8. 解析 metadata：parent index 必须 `< entityCount` 否则 `Err(InvalidData)`；检查每个 `SetParent`/`SetName`/`SetTag` 结果；加载期间重复 tag 必须失败
9. metadata 后要求 `metaOffset == data.size()`，拒绝尾部垃圾
10. 返回成功前调用 `sceneWorld.RebuildIndices()`

#### 测试

`duct_test_scene_serializer`（assert 模式）：

- Save/load 空场景
- Save/load 一个命名实体，验证 transform 值
- Save/load parent-child-grandchild 层级，验证恢复的 parent
- Save/load 重复名称
- Save/load tag 及 load 后 O(1) 查找
- Bad magic 返回错误
- Newer version 返回 `SchemaVersionMismatch`
- 截断 header、transform section、metadata 返回错误
- Parent index 超出范围返回错误
- 重复 tag metadata 返回错误
- 向非空 world load 返回错误

#### 验证

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_scene_serializer
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R duct_test_scene_serializer
```

---

### 任务 8：Include Boundary 规则

#### 文件

- 修改 `tools/check_include_boundaries.py`

#### 实施

在 `RULES` 中 ECS/serialization 规则附近添加：

```python
(
    "engine/scene/**",
    [
        r'"engine/rendering/',
        r'"engine/platform/',
        r'"engine/application/',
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
    "engine/scene must not include rendering, platform, application, SDL, Vulkan, or EnTT headers",
),
```

不禁用 Scene 对 `engine/ecs/`、`engine/serialization/`、`engine/core/` 的依赖。

#### 验证

```powershell
python tools\check_include_boundaries.py --root .
```

---

### 任务 9：最终验证

运行项目基线：

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure
python tools\check_include_boundaries.py --root .
```

---

## 7. 测试 CMake 模式

每个 Scene 测试可执行文件采用以下模式：

```cmake
add_executable(duct_test_scene_components
    test_scene_components.cpp
)

target_link_libraries(duct_test_scene_components PRIVATE
    duct_scene
)

duct_set_target_warnings(duct_test_scene_components)

add_test(NAME duct_test_scene_components COMMAND duct_test_scene_components)
set_tests_properties(duct_test_scene_components PROPERTIES LABELS unit)
```

重复用于：`duct_test_scene_compute_world_transforms`、`duct_test_scene_world`、`duct_test_scene_serializer`。

---

## 8. 里程碑检查清单

- [ ] `duct_scene` target 构建通过
- [ ] `duct_test_world` 和 `duct_test_system` 迁移 off `World::ForEach` 后通过
- [ ] 序列化支持 `float3` 反射和 `Quat` 反射/binary round-trip
- [ ] `duct_test_scene_components` 通过
- [ ] `duct_test_scene_compute_world_transforms` 通过
- [ ] `duct_test_scene_world` 通过
- [ ] `duct_test_scene_serializer` 通过
- [ ] 现有 serialization 和 ECS 测试仍通过
- [ ] 完整 CTest 基线通过
- [ ] Include-boundary checker 通过
- [ ] `engine/scene/**` 无渲染/platform/application/SDL/Vulkan 依赖

---

## 9. 建议 Commit 切片

每个任务组一个 commit：

1. `feat(serialization): add scene math property support`
2. `feat(scene): add scene target and components`
3. `feat(ecs): add public query helpers`
4. `feat(scene): compute world transforms`
5. `feat(scene): add scene world facade`
6. `feat(scene): add binary scene save load`
7. `test(scene): add include boundary coverage`

---

## 10. 变更记录

| 日期 | 变更 | 说明 |
|------|------|------|
| 2026-04-30 | 初始计划 | Scene v0 范围定义 |
| 2026-05-01 | 复审修订 | 添加 Quat 序列化和两层场景格式 |
| 2026-05-02 | 可执行性复审 | 针对当前仓库 API、assert 测试、boundary checker 格式、循环/深度处理、SceneWorld 所有权规则、load/save 边界情况重写计划 |
| 2026-05-02 | ECS 查询基础 | 添加 ECS 公开查询 API 任务，确保 Scene 使用 `duct_ecs` API 而非直接 EnTT |
| 2026-05-03 | 迁移到 implementation | 从 `docs/plans/` 迁移至 `docs/implementation/`，统一实施计划格式 |
