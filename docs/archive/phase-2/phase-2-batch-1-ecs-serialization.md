# Phase 2 Batch 1 — ECS + Serialization 实施计划

> 文档性质：可分发给次级模型执行的详细任务计划。
> 创建日期：2026-04-30
> 当前基线：Phase 0 完成，Phase 1 Rendering Core 完成（65/65 测试通过，include boundary 干净）。
> 核心目标：建立 L3 ECS 和 Serialization 模块的最小可用核心，为 Phase 2 后续的 Resource、Scene Renderer、Physics 等提供数据骨架。
> 约束来源：`docs/engineering/agent-coding-guidelines.md`、`docs/engineering/project-coding-overrides.md`、`docs/architecture/01-core/04-ecs.md`、`docs/architecture/01-core/14-serialization.md`、`docs/architecture/05-infrastructure/error-policy.md`、`docs/architecture/05-infrastructure/module-registry.md`。

---

## 1. 当前基线

### 1.1 已就绪的前置条件

| 前置项 | 状态 | 位置 |
|--------|------|------|
| EnTT (vcpkg) | 已在 `vcpkg.json` 中声明 | `vcpkg.json` → `"entt"` |
| `duct_core` TypeRegistry | 已实现 `RegisterComponent` / `GetComponentType` / `Clear` | `engine/core/reflection/type_registry.h/.cpp` |
| `duct_core` Result\<T\> | 已实现，含 `[[nodiscard]]`、`UnwrapOr`、`UnwrapOrElse` | `engine/core/error/result.h` |
| `duct_core` ErrorCode | 已实现基础错误码 | `engine/core/error/error_code.h` |
| `duct_core` VFS | 已实现 physical mount、路径解析、防逃逸 | `engine/core/io/vfs.h/.cpp` |
| `duct_core` Log | 已实现 Fatal/Error/Warn/Info/Debug 五级日志 | `engine/core/log/log.h` |
| `duct_core` Memory | 已实现 Pool/Linear/Default 分配器 | `engine/core/memory/` |
| `duct_core` Profiler | 已实现 Tracy 可选封装 | `engine/core/profiler/profiler.h` |
| 构建系统 | `duct_core` target 包含 TypeRegistry | `engine/core/CMakeLists.txt` |

### 1.2 本批次完成后将新增的 target

| Target | 依赖 | 说明 |
|--------|------|------|
| `duct_ecs` | `duct_core` + external `EnTT::EnTT` | ECS 核心：EntityHandle、World、System、ECB |
| `duct_serialization` | `duct_core` | 序列化核心：反射宏、BinaryWriter/Reader、Schema Evolution |

### 1.3 已验证命令

```powershell
# 构建和默认测试（需在 VS Developer PowerShell 或通过 with_msvc_env.ps1）
cmake --preset debug-vcpkg
cmake --build --preset debug-vcpkg
ctest --preset debug --output-on-failure

# Include boundary 检查
python tools/check_include_boundaries.py --root .
```

---

## 2. 本批次不做什么

以下内容不在本批次范围，次级模型必须严格遵守：

- **不做** System DAG 调度层（拓扑排序、并行调度、SystemGroup）—— 本批次只需 `System` 基类，手动顺序调用
- **不做** World Streaming / Sector 管理
- **不做** Prefab 系统
- **不做** TOML 序列化格式 —— 本批次只做二进制格式
- **不做** 完整的 Schema Evolution Upgrade Pipeline —— 仅定义版本号字段，实际迁移逻辑延后
- **不做** 网络序列化 / Delta 序列化 / RPC 打包
- **不做** 编辑器 Inspector 集成 / Undo/Redo
- **不做** 资产管线 / Resource 模块
- **不做** Scene / Scene Renderer / Physics / Animation / Camera
- **不做** `entt::group` —— v0 只提供回调式 `World::ForEach` 查询封装，不向调用方返回 `entt::view`
- **不做** `entt::meta` 反射 —— 反射走自研宏系统
- **不做** 异步序列化 / 流式加载
- **不做** 嵌套反射对象 / 容器 / 数组属性序列化 —— v0 只覆盖标量、字符串、基础 math 向量和 `EntityHandle`
- **不做** 压缩（zstd）集成（二进制格式预留 flag 位即可）
- **不做** 对现有 `duct_application` / `duct_runtime` 的集成 —— ECS 和 Serialization 独立构建和测试即可
- **不做** 多线程 ECS 访问 —— v0 主线程 only
- **不改** `vcpkg.json` —— EnTT 已在依赖列表中
- **不改** 现有 `duct_platform`、`duct_rhi` 等模块的 public API；`duct_core` 仅允许本计划 E0/E1.T1 明确列出的 ErrorCode、TypeRegistry 元数据和 `EntityHandle` 扩展
- **不改** `tools/check_include_boundaries.py` 除非本计划明确要求

---

## 3. 给次级模型的统一执行协议

每个任务派发时必须附带本节。

### 3.1 必读文件

所有任务必读：

- `docs/engineering/agent-coding-guidelines.md`
- `docs/engineering/project-coding-overrides.md`
- `docs/architecture/00-overview.md`
- `docs/architecture/01-core/04-ecs.md`
- `docs/architecture/01-core/14-serialization.md`
- `docs/architecture/05-infrastructure/error-policy.md`
- `docs/architecture/05-infrastructure/module-registry.md`
- 本文档
- 任务涉及目录下的现有代码和 `CMakeLists.txt`

按任务区域额外阅读：

| 任务区域 | 额外阅读 |
|----------|----------|
| ECS EntityHandle/World | `engine/core/reflection/type_registry.h`、EnTT 头文件（`<entt/entt.hpp>`） |
| ECS System/ECB | 同上 + 现有 `engine/core/memory/` 分配器接口 |
| Serialization 反射宏 | `engine/core/reflection/type_registry.h/.cpp`、`engine/core/error/result.h` |
| Serialization BinaryWriter/Reader | `engine/core/io/vfs.h`、`engine/core/error/error_code.h` |

### 3.2 每个任务的固定输出

次级模型完成每个任务后必须报告：

- 修改文件列表（按目录分组）
- 新增/修改的 public API（函数签名、类定义、枚举值）
- 是否改变 CMake target / link 关系
- 是否新增第三方依赖（本批次不应有）
- 新增/修改的测试名称和 CTest 标签
- 实际执行的验证命令和完整输出（不得省略失败信息）
- 未完成项、阻塞项、后续风险

### 3.3 禁止事项（本批次通用）

- 不要把 `entt::entity`、`entt::registry`、`entt::view` 等 EnTT 类型暴露到 `duct_ecs` 的 public API 签名中；ECS public header 可以为模板实现包含 EnTT，但 public 函数参数、返回值和调用示例不得要求用户写 EnTT 类型
- 不要让 `duct_serialization` 依赖 `duct_ecs`（两者是 L3 同层模块，通过 `duct_core::TypeRegistry` 解耦）
- 不要让 `duct_ecs` 或 `duct_serialization` 依赖 `duct_platform`、`duct_rhi`、`duct_frame_graph`、`duct_gpu_bridge`、`duct_application`
- 不要在 public header 中使用裸指针作为所有权转移手段；用 `std::unique_ptr` 或值语义
- 不要用 `bool` / `nullptr` / 静默 fallback 表达错误；统一使用 `duct::Result<T>` / `duct::Result<void>`
- 不要使用 C++ 异常（`try`/`catch`/`throw`）
- 不要在 Component 中放置业务逻辑；Component 保持纯数据结构
- 不要引入全局单例（ECS World、TypeRegistry、序列化上下文都应是显式传递的实例）；反射注册和 BinaryReader/Writer 必须接收显式 registry/context 参数
- 不要存储跨帧悬挂的 `std::string_view` 或 `std::span`
- 不要写死魔法数字作为默认值；使用命名常量或 `*Desc` 结构体内联默认值
- 不要修改与任务无关的文件
- 不要做大面积格式化或重排无关代码
- 不要通过注释掉测试、禁用警告来"修复"构建问题
- 不要在非 ECS 模块的 public header 中 include EnTT；ECS 模块如因模板组件 API 需要包含 EnTT，必须保证 EnTT 类型不出现在 public API 签名中

### 3.4 必须停止并升级的情况

次级模型遇到以下情况不得继续：

- 需要在 `engine/rendering/` 或 `engine/platform/` 中修改代码
- 需要修改 `duct_core` 的 TypeRegistry public API（E0.T2 明确列出的字段和 `ForEachComponent` 除外）
- EnTT 头文件找不到或版本不兼容（需要检查 vcpkg 安装）
- 需要引入 EnTT 以外的第三方库
- 序列化需要依赖 ECS 才能完成
- 反射宏的编译期计算与项目编译器不兼容
- 测试失败且无法在 30 分钟内定位原因

---

## 4. 代码风格硬约束

以下约束优先级高于 EnTT 官方示例或网络教程中的写法：

```cpp
// ✅ 正确：namespace + PascalCase + 成员初始化
namespace duct::ecs {

struct EntityHandle {
    // Public stable index is one-based. 0 is reserved for Null().
    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    bool IsNull() const noexcept { return index == 0 && generation == 0; }
    bool operator==(const EntityHandle&) const = default;
};

} // namespace duct::ecs

// ❌ 错误：裸全局类型，无 namespace，未初始化成员
struct Entity { uint32_t id; };
```

### 4.1 具体规则

1. **命名空间**：`duct::ecs`（ECS 模块）、`duct::serial`（Serialization 模块）。不要把 ECS/Serialization 新模块代码放进 `duct::core`；E0 对现有 TypeRegistry 的扩展仍位于既有 `duct::core` 命名空间。
2. **类型/函数**：PascalCase
3. **私有成员变量**：camelCase_（尾随下划线）
4. **公开纯数据字段**（`*Desc`、Component、config 结构体）：camelCase，无尾随下划线
5. **常量**：kPascalCase
6. **文件名**：`snake_case.h` / `snake_case.cpp`
7. **头文件保护**：`#pragma once`（沿用项目现有风格）
8. **public header 自包含**：每个 `.h` 文件可以独立被 include，不依赖隐式包含顺序
9. **成员变量默认值**：所有成员变量必须在声明处给默认值
10. **局部变量就近声明并初始化**
11. **优先栈对象和值语义**；需要动态生命周期时用 `std::unique_ptr`

### 4.2 ECS 特定的命名约定

| 概念 | C++ 类型名 | 文件 |
|------|-----------|------|
| 实体句柄 | `EntityHandle` | `engine/core/identity/entity_handle.h` |
| 空实体哨兵 | `EntityHandle::Null()` 静态方法 | `identity/entity_handle.h` |
| ECS 世界 | `World` | `world.h` |
| 系统基类 | `System` | `system.h` |
| 实体命令缓冲区 | `ECB`（EntityCommandBuffer 缩写） | `ecb.h` |
| 组件特性 | `ComponentTraits<T>` | `component_traits.h` |

---

## 5. 路线图总览

```
E0 前置：ErrorCode 扩展 + TypeRegistry 补强
  → E1 ECS 核心：EntityHandle + World + 基础组件操作
  → E2 ECS 系统：System 基类 + ECB
  → E3 Serialization 反射：宏系统 + PropertyType + PropertyHints
  → E4 Serialization 二进制：BinaryWriter + BinaryReader + Schema 版本
  → E5 集成验证：ECS + Serialization 联合测试 + 文档收口
```

并行原则：

| 批次 | 可并行性 | 说明 |
|------|----------|------|
| E0 | 独立执行 | 只改 `duct_core`，不影响其他模块 |
| E1 | 先 E1.T1，再 E1.T2 | EntityHandle 定义后才能实现 World |
| E2 | E1 完成后执行 | System 和 ECB 依赖 World |
| E3 | E0 完成后可启动，与 E1/E2 并行 | 反射宏只依赖 TypeRegistry，不依赖 ECS |
| E4 | E3 完成后执行 | 二进制格式使用反射信息 |
| E5 | E1+E2+E4 全部完成后执行 | 联合测试需要两边都就绪 |

---

## 6. E0：前置 — ErrorCode 扩展 + TypeRegistry 补强

目标：为 ECS 和 Serialization 补齐 `ErrorCode` 枚举值，并给 `PropertyInfo` 增加类型枚举和 Hints 以支持序列化。

### E0.T1 扩展 ErrorCode 枚举

**只允许修改**：

- `engine/core/error/error_code.h`
- `tests/unit/core/test_result.cpp`（如有 ErrorCode 相关断言）

**任务**：

在 `ErrorCode` 枚举中新增以下值：

```cpp
// Serialization（Phase 2+）
ComponentTypeNotFound,   // Serialized data references an unregistered component type
SchemaVersionMismatch,   // Stored schema version is incompatible with current code

// ECS（Phase 2+）
EntityNotFound,          // EntityHandle references an entity that no longer exists
EntityVersionMismatch,   // Entity generation does not match the live entity version
ComponentRequired,       // Entity is missing a required component
ComponentTypeMismatch,   // Reflection passed an unexpected component type identifier

// Asset（Phase 2+）
AssetNotFound,           // Resource::Load(guid) found no matching asset
AssetCorrupted,          // Asset payload or metadata is corrupted
AssetVersionMismatch,    // Asset or bundle version is incompatible
```

**实现要求**：

- 新枚举值追加在现有枚举末尾，不要重排现有值（保持 ABI 兼容）
- 不要删除或修改任何现有枚举值
- 枚举注释必须用英文，格式与现有注释一致

**验收**：

- `duct_core` 编译通过
- 所有现有测试通过

---

### E0.T2 扩展 PropertyInfo 以支持序列化类型系统

**只允许修改**：

- `engine/core/reflection/type_registry.h`
- `engine/core/reflection/type_registry.cpp`
- `tests/unit/core/test_type_registry.cpp`

**任务**：

1. 在 `duct::core` 命名空间中新增 `PropertyType` 枚举：

```cpp
enum class PropertyType : std::uint8_t {
    Unknown,
    Bool,
    Int8,
    Int16,
    Int32,
    Int64,
    Uint8,
    Uint16,
    Uint32,
    Uint64,
    Float32,
    Float64,
    String,
    Float2,
    Float3,
    Float4,
    Double2,
    Double3,
    Double4,
    Quat,
    EntityHandle,      // 对 EntityHandle 的引用
    ResourceHandle,    // 对 ResourceHandle<T> 的引用（Phase 2+ 使用）
};
```

2. 在 `duct::core` 命名空间中新增 `PropertyHints` 枚举（位掩码）：

```cpp
enum class PropertyHints : std::uint32_t {
    None = 0,
    ReadOnly = 1 << 0,       // 编辑器可见但不可编辑
    Hidden = 1 << 1,         // 编辑器不可见，但参与序列化
    Transient = 1 << 2,      // 不序列化，不网络同步
    Range = 1 << 3,          // 数值范围约束
    Color = 1 << 4,          // 颜色选择器
    FilePick = 1 << 5,       // 文件选择对话框
    AssetRef = 1 << 6,       // 资产引用
    Category = 1 << 7,       // 分类分组
};
```

3. 在 `PropertyInfo` 结构体中新增字段：

```cpp
struct PropertyInfo {
    std::string name{};
    std::size_t offset = 0;
    std::size_t size = 0;
    std::uint64_t typeHash = 0;
    PropertyType type = PropertyType::Unknown;    // 新增
    PropertyHints hints = PropertyHints::None;    // 新增
    std::uint32_t version = 1;                    // 新增：属性版本号（Schema Evolution）
};
```

4. 在 `ComponentTypeDesc` 结构体中新增字段：

```cpp
struct ComponentTypeDesc {
    std::uint64_t typeHash = 0;
    std::string typeName{};
    std::size_t size = 0;
    std::size_t alignment = 0;
    std::uint32_t schemaVersion = 1;              // 新增：组件整体 Schema 版本
    std::vector<PropertyInfo> properties{};
};
```

5. TypeRegistry 新增方法：

```cpp
// 遍历所有已注册的 Component 类型
void ForEachComponent(std::function<void(const ComponentTypeDesc&)> callback) const;
```

**实现要求**：

- `PropertyHints` 必须支持位运算（提供 `operator|`、`operator&`、`operator|=`、`operator&=`）
- `ForEachComponent` 的实现应简单遍历 `entries_`，对每个 entry 调用 callback
- `ForEachComponent` 遇到空 `std::function` 时使用 `DUCT_ASSERT` 捕获调用方 bug，不要让 `std::bad_function_call` 异常泄漏
- 不要删除或修改 `TypeRegistry` 现有 public API 签名；本任务只允许追加字段、追加 `ForEachComponent`
- 不要引入 EnTT 或任何新依赖
- 枚举不要使用 `DUCT_` 前缀（这是 `duct::core` 命名空间内的类型，不需要宏前缀）

**测试要求**：

- 验证 `PropertyInfo` 新字段的默认值
- 验证 `PropertyHints` 位运算
- 验证 `ForEachComponent` 能正确遍历所有已注册类型
- 验证新字段不影响已有的 `RegisterComponent` / `GetComponentType` 测试

**验收**：

- `duct_core` 编译通过
- `duct_test_type_registry` 通过
- 所有现有 core 测试通过

---

## 7. E1：ECS 核心 — EntityHandle + World + 组件操作

目标：建立 `duct_ecs` target，实现 EntityHandle、World 的基础实体/组件 CRUD。

### E1.T0 创建 `duct_ecs` target 和目录结构

**允许新建/修改**：

- `engine/ecs/CMakeLists.txt`（新建）
- `engine/ecs/ecs.cpp`（新建，target 占位源文件）
- `engine/CMakeLists.txt`（修改，添加 `add_subdirectory(ecs)`）
- `tests/unit/ecs/CMakeLists.txt`（新建）
- `tests/unit/CMakeLists.txt`（修改，添加 `add_subdirectory(ecs)`）
- `tests/CMakeLists.txt` 或上级 `CMakeLists.txt`（如需注册新测试目录）

**任务**：

1. 创建 `engine/ecs/` 目录
2. 创建 `engine/ecs/CMakeLists.txt`：

```cmake
find_package(EnTT CONFIG REQUIRED)

add_library(duct_ecs STATIC
    ecs.cpp
    # 其他文件由后续任务逐步添加
)

target_include_directories(duct_ecs PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_link_libraries(duct_ecs PUBLIC
    duct_core
    EnTT::EnTT
)

target_compile_features(duct_ecs PUBLIC cxx_std_20)

duct_set_target_warnings(duct_ecs)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    ecs.cpp
    # 其他文件由后续任务逐步添加
)
```

3. 在 `engine/CMakeLists.txt` 添加 `add_subdirectory(ecs)`
4. 创建 `tests/unit/ecs/CMakeLists.txt`
5. 在 `tests/unit/CMakeLists.txt` 添加 `add_subdirectory(ecs)`

**实现要求**：

- 严格遵循现有 CMake 风格（参考 `engine/core/CMakeLists.txt` 和 `engine/rendering/rhi/CMakeLists.txt`）
- `duct_ecs` 在 engine 内部只链接 `duct_core`，不链接其他 engine 模块；外部依赖只允许 vcpkg 的 `EnTT::EnTT`
- 编译定义沿用 `duct_core` 的方式（`DUCT_DEBUG`/`DUCT_DEVELOPMENT`/`DUCT_RELEASE` + 平台宏）
- `ecs.cpp` 只作为 target 占位源文件，避免空 static library 无法生成；不要在其中放业务逻辑
- `source_group` 必须列出所有源文件

**验收**：

- `cmake --preset debug-vcpkg` 配置成功
- `cmake --build --preset debug-vcpkg --target duct_ecs` 构建成功

---

### E1.T1 定义 EntityHandle（放在 `duct_core` 中）

> **架构说明**：`EntityHandle` 是一个纯值类型（两个 uint32_t），不含任何 EnTT 依赖。由于 ECS 和 Serialization 都需要使用它（Serialization 的 `DeducePropertyType` 需要在编译期识别 `EntityHandle` 类型以映射到 `PropertyType::EntityHandle`），它被放在 `duct_core` 中。命名空间保持 `duct::ecs`——通过 namespace block 在 core 头文件中声明即可。

**只允许修改**：

- `engine/core/identity/entity_handle.h`（新建）
- `engine/core/CMakeLists.txt`（修改，添加新文件到 `duct_core` target）
- `tests/unit/core/test_entity_handle.cpp`（新建）
- `tests/unit/core/CMakeLists.txt`（修改）

**任务**：

```cpp
// engine/core/identity/entity_handle.h
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

namespace duct::ecs {

struct EntityHandle {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    static constexpr auto Null() noexcept -> EntityHandle { return {}; }
    [[nodiscard]] constexpr bool IsNull() const noexcept {
        return index == 0 && generation == 0;
    }
    bool operator==(const EntityHandle&) const = default;
    bool operator!=(const EntityHandle&) const = default;

    struct Hash {
        std::size_t operator()(EntityHandle h) const noexcept {
            return std::hash<std::uint64_t>{}(
                (static_cast<std::uint64_t>(h.generation) << 32) | h.index);
        }
    };
};

// Null 哨兵值
inline constexpr EntityHandle kNullEntity{};

} // namespace duct::ecs
```

**实现要求**：

- 所有方法在 header 中 inline 实现
- `Null()` 返回 `{0, 0}`
- `IsNull()` 判断 `index == 0 && generation == 0`
- `index` 是对外稳定表示，采用 one-based 编码：`0` 永远保留给 Null，EnTT raw entity index 0 映射为 `EntityHandle.index == 1`
- `index == 0 && generation != 0` 是非法 handle；World 操作必须按无效实体处理，不得发生 unsigned underflow
- 成员变量 `index` 和 `generation` 是公开字段（值类型，符合代码规范中 public pure-data 字段的约定）
- 不依赖 EnTT、不依赖任何其他模块
- `duct_core/CMakeLists.txt` 需要在 `add_library(duct_core STATIC ...)` 中添加 `identity/entity_handle.h` 和在 `source_group` 中列出

**测试要求**：

- `EntityHandle::Null().IsNull()` 为 true
- 默认构造的 `EntityHandle{}` 的 `IsNull()` 为 true
- 非零 index 或 generation 的 handle 的 `IsNull()` 为 false
- 第一个由 EnTT 创建的实体不能被误判为 Null（通常 raw entity index 为 0，对外 handle.index 必须为 1）
- `operator==` 和 `operator!=` 行为正确
- `Hash` 对相同 handle 产生相同 hash，对不同 handle 大概率产生不同 hash
- 标签使用 `unit`

**验收**：

- `duct_core` 编译通过
- `duct_test_entity_handle` 通过

---

### E1.T2 定义 World（实体 + 组件 CRUD）

**只允许修改**：

- `engine/ecs/world.h`（新建）
- `engine/ecs/world.cpp`（新建）
- `engine/core/identity/entity_handle.h`（不修改，仅使用）
- `engine/ecs/CMakeLists.txt`（修改）
- `tests/unit/ecs/test_world.cpp`（新建）
- `tests/unit/ecs/CMakeLists.txt`（修改）

**任务**：

实现 `duct::ecs::World` 类，包装 `entt::registry`：

```cpp
namespace duct::ecs {

class World {
public:
    World();
    ~World();

    // 禁止拷贝，允许移动
    World(const World&) = delete;
    World& operator=(const World&) = delete;
    World(World&&) noexcept;
    World& operator=(World&&) noexcept;

    // ── 实体操作 ──
    [[nodiscard]] auto CreateEntity() -> EntityHandle;
    auto DestroyEntity(EntityHandle entity) -> Result<void>;

    [[nodiscard]] auto IsEntityValid(EntityHandle entity) const noexcept -> bool;

    // ── 组件操作 ──
    template<typename T, typename... Args>
    auto AddComponent(EntityHandle entity, Args&&... args) -> Result<std::reference_wrapper<T>>;

    template<typename T>
    auto RemoveComponent(EntityHandle entity) -> Result<void>;

    template<typename T>
    [[nodiscard]] auto GetComponent(EntityHandle entity) -> Result<std::reference_wrapper<T>>;

    template<typename T>
    [[nodiscard]] auto GetComponent(EntityHandle entity) const
        -> Result<std::reference_wrapper<const T>>;

    template<typename T>
    [[nodiscard]] auto HasComponent(EntityHandle entity) const noexcept -> bool;

    // ── 单例组件（通过 entt::registry::ctx） ──
    template<typename T, typename... Args>
    auto SetSingleton(Args&&... args) -> T&;

    template<typename T>
    [[nodiscard]] auto GetSingleton() -> Result<std::reference_wrapper<T>>;

    template<typename T>
    [[nodiscard]] auto GetSingleton() const -> Result<std::reference_wrapper<const T>>;

    // ── 查询 ──
    // 回调式遍历拥有指定组件的所有实体，不向调用方返回 entt::view。
    // 用法: world.ForEach<Transform, const Velocity>([](EntityHandle e, Transform& t, const Velocity& v) { ... });
    template<typename... Component, typename Fn>
    void ForEach(Fn&& func);

    template<typename... Component, typename Fn>
    void ForEach(Fn&& func) const;

    // ── 批量操作 ──
    // 整理组件存储碎片（委托 entt::registry::compact()）
    void Compact();

    // 清空所有实体
    void Clear();

    // ── 容量查询 ──
    [[nodiscard]] auto GetEntityCount() const noexcept -> std::size_t;

private:
    entt::registry registry_;
};

} // namespace duct::ecs
```

**实现要求**：

- `World` 持有 `entt::registry registry_`。这是为了让任意组件类型的模板 API 能在 header 中实例化；约束是 public API 签名不得暴露 EnTT 类型
- `EntityHandle` 与 `entt::entity` 的转换逻辑放在 `world.h` 的 `detail` namespace 或 `world_inl.h`（由 `world.h` include）中，以便模板 `ForEach` 可用；不要暴露为 public API：
  - `EntityHandle` → `entt::entity`: `index == 0` 视为 Null/无效；否则使用 `entt::entt_traits<entt::entity>::construct(index - 1, generation)`
  - `entt::entity` → `EntityHandle`: 使用 `entt::to_entity(e) + 1` 和 `entt::to_version(e)`
- `CreateEntity()` 必须返回封装好的 `EntityHandle`，包含 entt 分配的 index 和 generation
- 所有接收 `EntityHandle` 的 World API 必须先处理 `entity.index == 0`，直接判定无效/Null，不能进入 `index - 1` 转换路径
- `DestroyEntity()` 在 `index == 0` 或 raw index 不存在时返回 `EntityNotFound`；generation 不匹配时返回 `EntityVersionMismatch`；有效时调用 `registry.destroy()`
- `IsEntityValid()` 通过 `registry.valid()` 检查
- `AddComponent()` 使用 `registry.emplace<T>()`，entity 无效时返回 `EntityNotFound` / `EntityVersionMismatch`，组件已存在时返回 `AlreadyExists`
- `GetComponent()` 使用 `registry.get<T>()`，entity 无效返回 `EntityNotFound` / `EntityVersionMismatch`，组件不存在返回 `ComponentRequired`
- `RemoveComponent()` entity 无效时返回 `EntityNotFound` / `EntityVersionMismatch`；组件不存在时返回 `ComponentRequired`；有效时使用 `registry.remove<T>()`
- `HasComponent()` 对无效 entity 返回 false；有效时使用 `registry.all_of<T>()`
- `ForEach()` / const `ForEach()` 内部使用 `registry.view<Component...>().each(...)`，回调第一个参数必须是 `EntityHandle`，不得把 `entt::entity` 传给调用方
- 单例通过 `registry.ctx().insert_or_assign<T>()` / `registry.ctx().get<T>()` 实现（如 EnTT 版本 API 名称不同，以 3.16 实际 ctx API 为准，要求是重复 Set 覆盖旧值而不是触发断言）
- `GetSingleton<T>()` 在 ctx 中不存在 T 时返回 `ComponentRequired`
- 析构顺序：`World::~World()` 先调用 `Clear()`，再让 `registry_` 自然析构
- 所有可失败操作返回 `Result<T>` / `Result<void>`
- `world.h` 可以 include `<entt/entt.hpp>` 以支持模板实现，但不得在 public 函数签名、示例和测试中暴露 EnTT 类型

**EntityHandle ↔ entt::entity 转换（内部实现）**：

```cpp
// 在 world.h 的 detail namespace 或 world_inl.h 中实现：

inline auto ToEnttEntity(EntityHandle h) -> entt::entity {
    if (h.index == 0) {
        return entt::null;
    }
    using Traits = entt::entt_traits<entt::entity>;
    return Traits::construct(
        static_cast<Traits::entity_type>(h.index - 1),
        static_cast<Traits::version_type>(h.generation));
}

inline auto FromEnttEntity(entt::entity e) -> EntityHandle {
    if (e == entt::null) {
        return EntityHandle::Null();
    }
    return EntityHandle{
        .index = static_cast<std::uint32_t>(entt::to_entity(e)) + 1,
        .generation = static_cast<std::uint32_t>(entt::to_version(e)),
    };
}
```

**注意**：EnTT 3.16 提供 `entt::to_entity` / `entt::to_version` / `entt_traits::construct`。不要手写固定 32-bit 位移；默认 EnTT entity layout 是 20-bit entity + 12-bit version，硬编码 `(generation << 32) | index` 会生成无效 `entt::entity`。也不要把 EnTT raw index 直接存入 `EntityHandle.index`，否则 raw index 0 会和 Null 冲突。

**测试要求**：

- 定义 2-3 个测试用 Component 结构体（如 `Position`、`Velocity`、`Health`），放在测试文件内
- 测试实体创建/销毁
- 测试 `IsEntityValid` 对有效/已销毁实体的判断
- 测试添加/获取/移除组件
- 测试 `HasComponent`
- 测试对 Null / index 0 非法 entity 的操作返回 `EntityNotFound`
- 测试对 generation mismatch 的旧 handle 操作返回 `EntityVersionMismatch`（如 EnTT 版本 API 无法稳定区分，必须在实现报告中说明并统一返回 `EntityNotFound`）
- 测试对不存在的组件调用 `GetComponent` 返回错误
- 测试单例的 Set/Get
- 测试 `ForEach` 遍历，确认回调收到 `EntityHandle` 而不是 `entt::entity`
- 测试 `Clear` 清空所有实体
- 测试移动构造/移动赋值
- 组件结构体必须是纯数据（POD），不含逻辑
- 标签使用 `unit`

**验收**：

- `duct_ecs` 编译通过
- `duct_test_world` 通过
- public API 签名不暴露 EnTT 类型
- 所有现有测试继续通过

---

## 8. E2：ECS 系统 — System 基类 + ECB

目标：为 ECS 增加 System 基类和 EntityCommandBuffer，使 ECS 具备基本的结构修改安全机制。

### E2.T1 定义 System 基类

**只允许修改**：

- `engine/ecs/system.h`（新建）
- `engine/ecs/CMakeLists.txt`（修改）
- `tests/unit/ecs/test_system.cpp`（新建）
- `tests/unit/ecs/CMakeLists.txt`（修改）

**任务**：

```cpp
namespace duct::ecs {

class System {
public:
    explicit System(World& world);
    virtual ~System() = default;

    // 禁止拷贝
    System(const System&) = delete;
    System& operator=(const System&) = delete;

    // 每帧由 World::Tick() 或外部手动调用
    virtual void OnUpdate() = 0;

protected:
    // 子类通过 World public API 访问 ECS 数据
    World& world_;
};

} // namespace duct::ecs
```

**实现要求**：

- `System` 只持有 `World&` 引用
- v0 不提供 `entt::registry&` 的直接访问（System 通过 World 的 public API 操作实体和组件即可）
- 不引入 System DAG、Stage、Before/After 依赖声明 —— 这些是后续批次的内容
- `OnUpdate()` 不传 dt（v0 先不做帧时间传递，调用者自行管理）
- 析构函数为虚函数

**测试要求**：

- 实现一个简单的测试 System（在测试文件中）：创建实体并添加组件
- 验证 System 可以正确访问 World
- 标签使用 `unit`

**验收**：

- `duct_ecs` 编译通过
- `duct_test_system` 通过

---

### E2.T2 定义 ComponentTraits

**只允许修改**：

- `engine/ecs/component_traits.h`（新建）
- `engine/ecs/CMakeLists.txt`（修改）
- `tests/unit/ecs/test_component_traits.cpp`（新建）
- `tests/unit/ecs/CMakeLists.txt`（修改）

**任务**：

定义 `ComponentTraits<T>` 模板，用于标记组件行为。

```cpp
namespace duct::ecs {

// 默认 traits：根据 C++ type traits 推导平凡拷贝/析构能力；非零初始化、非 Tag
template<typename T>
struct ComponentTraits {
    static constexpr bool IsZeroable = false;     // 可通过 memset(0) 初始化
    static constexpr bool IsTrivial = std::is_trivially_copyable_v<T>;
    static constexpr bool IsBlittable = IsTrivial;
    static constexpr bool HasDestructor = !std::is_trivially_destructible_v<T>;
    static constexpr bool IsTag = false;          // 零大小标记组件
};

// 特化指南：用户可以为自己的组件特化 ComponentTraits
// 示例：
// template<>
// struct ComponentTraits<MyComponent> {
//     static constexpr bool IsZeroable = true;
//     static constexpr bool IsTrivial = true;
//     static constexpr bool IsBlittable = true;
//     static constexpr bool HasDestructor = false;
//     static constexpr bool IsTag = false;
// };

} // namespace duct::ecs
```

**实现要求**：

- `component_traits.h` 必须 include `<type_traits>`
- `IsTrivial` 的默认值应基于 `std::is_trivially_copyable_v<T>`
- `HasDestructor` 的默认值应基于 `!std::is_trivially_destructible_v<T>`
- `IsBlittable` 默认与 `IsTrivial` 一致
- 这些 traits 在后续 Serialization 任务中用于判断是否可以 `memcpy` 序列化
- 不使用宏自动生成 traits；用户手动特化

**测试要求**：

- 验证默认 traits 对 POD 类型的推导
- 验证对带 string 成员的类型 HasDestructor = true
- 标签使用 `unit`

**验收**：

- `duct_ecs` 编译通过
- `duct_test_component_traits` 通过

---

### E2.T3 定义 ECB（Entity Command Buffer）

**只允许修改**：

- `engine/ecs/ecb.h`（新建）
- `engine/ecs/ecb.cpp`（新建）
- `engine/ecs/CMakeLists.txt`（修改）
- `tests/unit/ecs/test_ecb.cpp`（新建）
- `tests/unit/ecs/CMakeLists.txt`（修改）

**任务**：

实现 `duct::ecs::ECB` 类，提供迭代安全的延迟结构修改：

```cpp
namespace duct::ecs {

class ECB {
public:
    explicit ECB(World& world);

    // 禁止拷贝
    ECB(const ECB&) = delete;
    ECB& operator=(const ECB&) = delete;

    // 记录创建实体命令
    void CreateEntity();

    // 记录销毁实体命令
    void DestroyEntity(EntityHandle entity);

    // 记录添加组件命令（数据按值捕获）
    template<typename T>
    void AddComponent(EntityHandle entity, T&& component);

    // 记录移除组件命令
    template<typename T>
    void RemoveComponent(EntityHandle entity);

    // 执行所有已记录的命令，清空命令队列
    void Playback();

    // 清空命令队列但不执行
    void Clear();

    // 命令队列是否为空
    [[nodiscard]] bool IsEmpty() const noexcept;

private:
    using Command = std::function<void(World&)>;
    void Enqueue(Command command);

    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::ecs
```

**实现要求**：

- `ecb.h` 必须 include `<functional>`、`<memory>` 和 `<type_traits>`
- 使用 PIMPL 模式；模板方法通过 private `Enqueue(std::function<void(World&)>)` 把命令交给 `Impl`
- v0 的 ECB 自身就是延迟队列，`Playback()` 时通过 `World` public API 执行命令；不要在本批次依赖 `entt::registry::defer()`，避免为 ECB 暴露 registry 访问口
- `Playback()` 内部：
  1. 遍历执行所有 `std::function<void(World&)>` 命令
  2. 命令执行后清空内部队列
- 命令存储方式：使用类型擦除（如 `std::function<void(World&)>`）或自定义命令 union
- 推荐使用 `std::vector<std::function<void(World&)>>` 作为命令队列，简单可靠
- `AddComponent` 需要捕获 component 数据的**副本**（不是引用），因为原始数据可能在 Playback 前失效；实现时用 `std::decay_t<T>` 存储，避免把 lvalue reference 捕获进命令
- `CreateEntity()` 不返回 `EntityHandle`——因为实体在 `Playback()` 时才真正创建。v0 不支持在同一个 ECB 中给新建实体继续添加组件；这需要 reservation/remap 机制，放到后续批次
- `DestroyEntity()` 在 Playback 时检查 entity 是否仍然有效
- public header 不暴露 EnTT

**测试要求**：

- 测试 CreateEntity + Playback
- 测试 DestroyEntity + Playback
- 测试 AddComponent + Playback
- 测试 RemoveComponent + Playback
- 测试混合命令（针对已存在实体的 add + remove + destroy）；不要测试“create 后立刻 add”，v0 不支持 ECB 新实体 remap
- 测试 Clear 清空队列
- 测试 Playback 后队列为空
- 标签使用 `unit`

**验收**：

- `duct_ecs` 编译通过
- `duct_test_ecb` 通过

---

## 9. E3：Serialization 反射宏系统

目标：建立 `duct_serialization` target，实现编译期反射注册宏系统。这是 Serialization 模块最基础的部分——后续二进制格式、TOML 格式、Schema 迁移都依赖它。

### E3.T0 创建 `duct_serialization` target 和目录结构

**允许新建/修改**：

- `engine/serialization/CMakeLists.txt`（新建）
- `engine/serialization/serialization.cpp`（新建，target 占位源文件）
- `engine/CMakeLists.txt`（修改，添加 `add_subdirectory(serialization)`）
- `tests/unit/serialization/CMakeLists.txt`（新建）
- `tests/unit/CMakeLists.txt`（修改，添加 `add_subdirectory(serialization)`）

**任务**：

创建 `duct_serialization` target，依赖 `duct_core`（不依赖 `duct_ecs`）。`serialization.cpp` 只作为 target 占位源文件，避免空 static library 无法生成；不要在其中放业务逻辑。

**实现要求**：

- 参考 E1.T0 的 CMake 结构
- `duct_serialization` PUBLIC 依赖 `duct_core`
- 不依赖 `duct_ecs` 或任何其他 engine 模块
- 不依赖额外第三方库

**验收**：

- `cmake --preset debug-vcpkg` 配置成功
- `cmake --build --preset debug-vcpkg --target duct_serialization` 构建成功

---

### E3.T1 定义反射宏系统

**只允许修改**：

- `engine/serialization/reflection_macros.h`（新建）
- `engine/serialization/reflection_registry.h`（新建）
- `engine/serialization/reflection_registry.cpp`（新建）
- `engine/serialization/CMakeLists.txt`（修改）
- `tests/unit/serialization/test_reflection_macros.cpp`（新建）
- `tests/unit/serialization/CMakeLists.txt`（修改）

**任务**：

实现以下反射宏：

```cpp
// === 类内声明宏 ===
// 放在 class/struct 定义的 public 区域
#define DUCT_REFLECT() \
    /* 此处展开为必要的静态函数和友元声明 */

// === 显式注册宏 ===
// 放在 .cpp 文件中，在全局作用域使用；不会创建静态初始化器
#define DUCT_REFLECT_BEGIN(TypeName) \
    /* 展开为注册块起始 */

#define DUCT_REFLECT_END() \
    /* 展开为注册块结束 */

// === 属性注册宏 ===
#define DUCT_PROPERTY(FieldName, DisplayName) \
    /* 注册一个属性 */

// === 基类注册宏 ===
#define DUCT_BASE_CLASS(BaseClass) \
    /* 注册基类，合并基类属性 */

// === 属性版本宏（可选） ===
#define DUCT_VERSION(Ver) \
    /* 标记当前属性从哪个版本开始存在 */
```

**宏展开后的行为**：

以 `TransformComponent` 为例：

```cpp
// === transform_component.h ===
struct TransformComponent {
    float3 position{0.0f, 0.0f, 0.0f};
    float4 rotation{0.0f, 0.0f, 0.0f, 1.0f};
    float3 scale{1.0f, 1.0f, 1.0f};

    DUCT_REFLECT()
};

// === transform_component.cpp ===
DUCT_REFLECT_BEGIN(TransformComponent)
    DUCT_PROPERTY(position, "Position")
    DUCT_PROPERTY(rotation, "Rotation")
    DUCT_PROPERTY(scale, "Scale")
DUCT_REFLECT_END()

// === module init / test setup ===
duct::core::TypeRegistry typeRegistry;
duct::serial::ReflectionRegistry reflectionRegistry{typeRegistry};
auto result = TransformComponent::RegisterReflection(reflectionRegistry);
DUCT_ASSERT(result.IsOk(), "TransformComponent reflection registration failed");
```

**宏实现细节**：

`DUCT_REFLECT()` 在类内部展开为：

```cpp
public:
    static constexpr auto StaticTypeName() noexcept -> std::string_view;
    static constexpr auto StaticTypeHash() noexcept -> std::uint64_t;
    static auto RegisterReflection(duct::serial::ReflectionRegistry& registry)
        -> duct::Result<void>;
private:
    friend class duct::serial::ReflectionRegistry;
```

`DUCT_REFLECT_BEGIN(TypeName)` 展开为：

```cpp
constexpr auto TypeName::StaticTypeName() noexcept -> std::string_view {
    return std::string_view{#TypeName};
}

constexpr auto TypeName::StaticTypeHash() noexcept -> std::uint64_t {
    return duct::serial::StableTypeHash(std::string_view{#TypeName});
}

auto TypeName::RegisterReflection(duct::serial::ReflectionRegistry& registry)
    -> duct::Result<void> {
    if (registry.Contains(StaticTypeHash())) {
        return duct::Result<void>::Ok(); // idempotent registration
    }

    duct::core::ComponentTypeDesc desc;
    desc.typeName = std::string{StaticTypeName()};
    desc.size = sizeof(TypeName);
    desc.alignment = alignof(TypeName);
    desc.typeHash = StaticTypeHash();
    std::uint32_t currentPropertyVersion = 1;

    // 后续 DUCT_PROPERTY 宏会填充 desc.properties
```

`DUCT_PROPERTY(FieldName, DisplayName)` 展开为：

```cpp
desc.properties.push_back({
    .name = #FieldName,
    .offset = offsetof(TypeName, FieldName),
    .size = sizeof(TypeName::FieldName),
    .type = duct::serial::DeducePropertyType<decltype(TypeName::FieldName)>(),
    .hints = duct::core::PropertyHints::None,
    .version = currentPropertyVersion,
});
```

`DUCT_REFLECT_END()` 展开为：

```cpp
    return registry.Register(std::move(desc));
}
```

**实现要求**：

- `ReflectionRegistry` 是一个简单的非 owning 包装类，构造时接收 `duct::core::TypeRegistry&`，内部委托给它
- `ReflectionRegistry` v0 public API：
  ```cpp
  class ReflectionRegistry {
  public:
      explicit ReflectionRegistry(duct::core::TypeRegistry& registry);
      [[nodiscard]] auto Contains(std::uint64_t typeHash) const -> bool;
      [[nodiscard]] auto Register(duct::core::ComponentTypeDesc desc) -> duct::Result<void>;
      [[nodiscard]] auto GetType(std::uint64_t typeHash) const
          -> duct::Result<std::reference_wrapper<const duct::core::ComponentTypeDesc>>;
  private:
      duct::core::TypeRegistry* registry_ = nullptr; // non-owning, constructor asserts non-null
  };
  ```
- `ReflectionRegistry` 不提供 `Instance()` / 全局默认 registry；测试和调用方必须显式创建 `TypeRegistry` 并传入
- 不使用静态初始化器自动注册类型。v0 采用显式注册：调用方在模块初始化或测试 setup 中调用 `TypeName::RegisterReflection(registry)`
- 宏内部生成辅助符号时必须使用 `__COUNTER__` 或 `__LINE__` 组合唯一名，不要把 `TypeName` token-paste 到标识符里；带命名空间的类型名不能安全 token-paste
- `DeducePropertyType<T>()` 函数模板，将 C++ 类型映射到 `PropertyType` 枚举：
  - `bool` → `Bool`
  - `int32_t` → `Int32`
  - `float` → `Float32`
  - `float3` → `Float3`
  - `std::string` → `String`
  - `duct::ecs::EntityHandle` → `EntityHandle`
  - 等等
- `DeducePropertyType<duct::ecs::EntityHandle>` 必须 include `engine/core/identity/entity_handle.h`；不要 include `engine/ecs/**`
- 如果类型无法推导，应产生编译错误（`static_assert`）而不是静默 fallback 到 Unknown
- `DUCT_BASE_CLASS(BaseClass)` 先调用 `BaseClass::RegisterReflection(registry)`，再从 registry 中读取 BaseClass 的 `ComponentTypeDesc` 并把 properties 拷贝到 desc.properties 前部（偏移量保持不变）
- 宏中使用的 `offsetof` 对非标准布局类型会失败——反射系统只支持标准布局 Component 类型
- **不要使用 `std::hash` 作为持久化 typeHash**。v0 使用固定算法 `StableTypeHash(std::string_view)`：constexpr FNV-1a 64-bit（offset basis `14695981039346656037`, prime `1099511628211`）；后续如改为 xxHash64，必须保持已写入数据的兼容策略
- `DUCT_VERSION(Ver)` 设置后续属性的 `currentPropertyVersion` 字段为 `Ver`
- `DUCT_REFLECT_END()` 注册前必须将 `desc.schemaVersion` 设置为所有属性 `version` 的最大值（没有属性时保持 1）
- `DUCT_REFLECT_END()` 注册前必须按 `PropertyInfo::offset` 对 `desc.properties` 稳定排序，确保 BinaryWriter/Reader 的属性顺序一致
- `DUCT_PROPERTY(FieldName, DisplayName)` 的 `DisplayName` 参数在 v0 不写入 `PropertyInfo`（当前没有 displayName 字段），但保留宏参数以兼容后续 Inspector 元数据扩展；实现中可显式 `(void)sizeof(DisplayName)` 或等效方式避免未使用告警

**测试要求**：

- 定义 2 个测试用 Component（如 `TestComponentA`、`TestComponentB`），使用宏注册
- 验证显式 `RegisterReflection(registry)` 成功且重复调用幂等
- 验证通过 registry 查询到的 `typeName` 正确
- 验证通过 registry 查询到的 `properties` 包含正确的属性名称和偏移
- 验证 `DeducePropertyType` 对常见类型的推导
- 验证 `DUCT_BASE_CLASS` 合并基类属性
- 验证重复注册不产生副作用
- 标签使用 `unit`

**验收**：

- `duct_serialization` 编译通过
- `duct_test_reflection_macros` 通过

---

## 10. E4：Serialization 二进制格式

目标：实现基本的二进制写入/读取能力，支持组件级别的序列化和反序列化。

### E4.T1 定义 BinaryWriter

**只允许修改**：

- `engine/serialization/binary_writer.h`（新建）
- `engine/serialization/binary_writer.cpp`（新建）
- `engine/serialization/CMakeLists.txt`（修改）
- `tests/unit/serialization/test_binary_writer.cpp`（新建）
- `tests/unit/serialization/CMakeLists.txt`（修改）

**任务**：

实现二进制序列化写入器：

```cpp
namespace duct::serial {

// 二进制格式常量
inline constexpr std::uint32_t kBinaryFormatVersion = 1;
inline constexpr std::uint32_t kBinaryMagic = 0x54435544; // "DUCT" (little-endian)

struct BinaryHeader {
    std::uint32_t magic = kBinaryMagic;
    std::uint32_t version = kBinaryFormatVersion;
    std::uint32_t flags = 0;   // bit[0]=压缩, bit[1]=大端, bit[2]=加密, bit[3]=校验
    std::byte reserved[20]{};  // 保留
};

class BinaryWriter {
public:
    explicit BinaryWriter(duct::core::TypeRegistry& registry);

    // 开始新文档
    void BeginDocument();

    // 写入一个已注册类型的对象
    // 自动查找 TypeRegistry 中的类型信息并序列化所有属性
    auto WriteObject(const void* object, std::uint64_t typeHash) -> Result<void>;

    // 完成文档，返回序列化后的二进制数据
    [[nodiscard]] auto EndDocument() -> std::vector<std::byte>;

    // 写入过程中的错误
    [[nodiscard]] auto GetLastError() const -> std::optional<ErrorInfo>;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::serial
```

**二进制格式**（简化版 v0）：

```text
[Header: 32 bytes]
  magic: u32 = "DUCT"
  version: u32 = 1
  flags: u32
  reserved: 20 bytes

[Type Table]
  typeCount: u32
  [TypeEntry...]
    typeHash: u64
    nameLength: u16
    typeName: UTF-8 bytes

[Data Section]
  objectCount: u32
  [Object...]
    typeIndex: u16      // 索引到 Type Table
    schemaVersion: u16  // 对象的 Schema 版本
    dataSize: u32       // payload 字节数
    payload: bytes      // 实际反射数据

[Footer: 8 bytes]
  checksum: u64         // 简单校验和（数据区字节和）v0 不用 xxHash128
```

**实现要求**：

- 写入时自动收集类型信息到 Type Table（去重：同 typeHash 只写一次）
- `WriteObject(nullptr, ...)` 返回 `InvalidData`，不得解引用空指针
- 属性序列化按 `PropertyInfo::offset` 顺序，每个属性格式：
  - `Bool`: 1 byte (0/1)
  - `Int8/Int16/Int32/Int64`: 对应字节数，小端序
  - `Uint8/16/32/64`: 对应字节数，小端序
  - `Float32`: 4 bytes, IEEE 754, 小端序
  - `Float64`: 8 bytes, IEEE 754, 小端序
  - `String`: `u32 length` + UTF-8 bytes
  - `Float2/Float3/Float4`: 连续 float，每个 4 bytes
  - `EntityHandle`: `u64` (`generation << 32 | index`)，其中 `index` 是 one-based `EntityHandle.index`；这是序列化用稳定值，不是 `entt::entity` 内部位布局
  - 嵌套已注册 struct / array / vector：v0 不支持；遇到无法映射到 `PropertyType` 的字段时在注册阶段 `static_assert`
- `WriteObject()` 使用构造函数传入的 `TypeRegistry&` 查找类型信息；不得通过全局 registry 获取
- `ComponentTypeDesc::schemaVersion` 写入 `u16` 字段前必须检查不超过 `std::numeric_limits<std::uint16_t>::max()`，否则返回 `SchemaVersionMismatch`
- `typeName` 写入 `u16 nameLength` 前必须检查长度不超过 `std::numeric_limits<std::uint16_t>::max()`，否则返回 `InvalidData`
- `dataSize` 在写入时预计算或写入后回填
- 校验和 v0 用简单字节累加和（放在 Footer 的 u64 中）
- 所有多字节整数使用小端序
- 不要在这里处理压缩、加密——flags 位预留即可

**测试要求**：

- 定义注册的 Component 类型，使用宏注册
- 序列化一个简单 Component（如只有 1 个 float 属性）并验证输出大小
- 序列化含多个属性的 Component，验证字节布局
- 序列化含 string 属性的 Component
- 空 TypeRegistry 时 `WriteObject` 返回 `ComponentTypeNotFound`
- 标签使用 `unit`

**验收**：

- `duct_serialization` 编译通过
- `duct_test_binary_writer` 通过

---

### E4.T2 定义 BinaryReader

**只允许修改**：

- `engine/serialization/binary_reader.h`（新建）
- `engine/serialization/binary_reader.cpp`（新建）
- `engine/serialization/CMakeLists.txt`（修改）
- `tests/unit/serialization/test_binary_reader.cpp`（新建）
- `tests/unit/serialization/CMakeLists.txt`（修改）

**任务**：

实现二进制反序列化读取器：

```cpp
namespace duct::serial {

class BinaryReader {
public:
    explicit BinaryReader(duct::core::TypeRegistry& registry);

    // 从二进制数据开始读取文档
    [[nodiscard]] auto BeginDocument(std::span<const std::byte> data) -> Result<void>;

    // 读取下一个对象，返回对象的 typeHash 和反序列化后的数据
    // objectBuffer 由调用者预分配（调用者已知 typeHash 对应的 sizeof）
    [[nodiscard]] auto ReadObject(void* objectBuffer,
                                   std::uint64_t expectedTypeHash) -> Result<void>;

    // 获取文档中的对象数量
    [[nodiscard]] auto GetObjectCount() const -> std::uint32_t;

    // 校验文档完整性
    [[nodiscard]] auto ValidateChecksum() const -> Result<void>;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::serial
```

**实现要求**：

- 读取 Header 并验证 magic 和 version
- `ReadObject(nullptr, ...)` 返回 `InvalidData`，不得解引用空指针
- magic 不匹配返回 `InvalidData`，version 大于当前版本返回 `SchemaVersionMismatch`
- 解析 Type Table，建立 `typeIndex → TypeInfo` 的临时映射
- 读取对象时：
  1. 从流中读取 typeIndex
  2. 查找 Type Table 获取 typeHash 和 typeName
  3. 如果 typeName/typeHash 在构造函数传入的 TypeRegistry 中不存在 → 返回 `ComponentTypeNotFound`
  4. 读取 schemaVersion 和 dataSize
  5. 如果 schemaVersion 大于当前注册的版本 → 返回 `SchemaVersionMismatch`
  6. 按属性顺序读取 payload 到 `objectBuffer`
  7. 对 schemaVersion 小于当前版本的属性，读取后赋默认值（v0 简单策略）或跳过
- 属性反序列化时，跳过 `version > storedSchemaVersion` 的属性（这些字段用 `objectBuffer` 中已有的默认值——调用者应在传入前初始化为默认值）
- v0 payload 不写 property id/name，因此 Schema Evolution 只支持 append-only：只能在属性列表末尾追加新字段，不能插入、删除、重排或改类型。若需要这些能力，必须先升级 payload 格式为 `propertyId/nameHash + type + size + bytes`
- 每个对象读取结束时必须校验已消费 payload 字节数等于 `dataSize`；少读或多读都返回 `InvalidData`
- 校验和验证比对 Footer 中的 checksum
- 所有多字节整数按小端序读取
- 不要在这里处理解压、解密

**测试要求**：

- 使用 BinaryWriter 写入，BinaryReader 读取，验证往返一致性
- 测试 magic 不匹配返回错误
- 测试 version 不匹配返回 `SchemaVersionMismatch`
- 测试 typeHash 未注册返回 `ComponentTypeNotFound`
- 测试 checksum 不匹配返回错误
- 测试空数据返回错误
- 标签使用 `unit`

**验收**：

- `duct_serialization` 编译通过
- `duct_test_binary_reader` 通过

---

### E4.T3 Schema 版本兼容基本测试

**只允许修改**：

- `tests/unit/serialization/test_schema_evolution.cpp`（新建）
- `tests/unit/serialization/CMakeLists.txt`（修改）

**任务**：

测试基本的 Schema Evolution 兼容性：

1. 定义一个 Component v2 C++ 类型（3 个属性，第 3 个属性带 `DUCT_VERSION(2)`）
2. 在测试中构造两个显式 `TypeRegistry`：writer registry 注册同一 typeHash 的 v1 描述（只包含前 2 个属性，schemaVersion=1），reader registry 注册 v2 描述（3 个属性，schemaVersion=2）
3. 用 writer registry 写入 v1 二进制
4. 用 reader registry 读取 v1 二进制；v0 不测试插入/删除/重排字段
5. 验证前 2 个属性正确恢复，第 3 个属性保持默认值

**验收**：

- `duct_test_schema_evolution` 通过

---

## 11. E5：集成验证 + 文档收口

### E5.T1 ECS + Serialization 联合测试

**只允许修改**：

- `tests/unit/integration/test_ecs_serialization.cpp`（新建，可放在 `tests/unit/ecs/` 或新建 `tests/unit/integration/`）
- CMakeLists.txt

**任务**：

编写一个联合测试，验证完整的"注册 Component → 创建实体 → 序列化组件 → 反序列化还原"链路：

1. 创建显式 `TypeRegistry` + `ReflectionRegistry`，用宏注册一个测试 Component
2. 创建 World，添加实体和组件
3. 用 `BinaryWriter(registry)` 序列化该组件
4. 创建另一个 World，用 `BinaryReader(registry)` 反序列化
5. 验证反序列化后组件数据一致

**注意**：此测试的 CMake target 需要链接 `duct_ecs` 和 `duct_serialization`。

**验收**：

- `duct_test_ecs_serialization` 通过
- 测试不依赖 GPU/window

---

### E5.T2 Include boundary 扩展

**只允许修改**：

- `tools/check_include_boundaries.py`

**新增检查规则**：

```python
# ECS 不依赖 Rendering/Platform/Application
("engine/ecs/**", ["engine/rendering/", "engine/platform/", "engine/application/",
                    "<vulkan/", "<SDL3/", "<SDL_"]),

# Serialization 不依赖 ECS/Rendering/Platform/Application
("engine/serialization/**", ["engine/ecs/", "engine/rendering/", "engine/platform/",
                              "engine/application/", "<vulkan/", "<SDL3/", "<SDL_",
                              "<entt/", "\"entt/"]),
```

**验收**：

```powershell
python tools/check_include_boundaries.py --root .
```

通过。人为加一条违规 include 时脚本能报错。

---

### E5.T3 文档状态同步

**只允许修改**：

- `docs/architecture/00-overview.md`
- `docs/architecture/AGENTS.md`
- `docs/architecture/05-infrastructure/module-registry.md`

**任务**：

- 将 `duct_ecs`、`duct_serialization` 从 planned 状态同步为当前已实现 target
- 更新当前 CTest 数量和 Phase 2 Batch 1 状态（以实际执行结果为准）
- 不改动 ECS/Serialization 架构原则；如实现中发现必须改变架构契约，停止并升级给上级模型

**验收**：

- 文档中的 current implemented target 列表与 CMake 对齐
- 不引入与 `module-registry.md` 依赖矩阵冲突的描述

---

### E5.T4 最终验证

必须执行：

```powershell
cmake --preset debug-vcpkg
cmake --build --preset debug-vcpkg
ctest --preset debug --output-on-failure
python tools/check_include_boundaries.py --root .
```

**验收**：

- 默认构建和测试全部通过
- Include boundary 检查通过
- 无新增编译警告
- EnTT 类型未出现在 public API 签名中；`engine/serialization/**` 不包含 EnTT

---

## 12. 可直接派发的小任务卡

以下任务边界窄、依赖清晰，可交给中等模型执行。

### 卡片 E0-S1：扩展 ErrorCode 枚举

**只允许修改**：

- `engine/core/error/error_code.h`

**禁止**：

- 不要修改或重排现有枚举值
- 不要修改其他文件
- 不要新增测试（枚举扩展不需要单独测试）

**验收**：

- `duct_core` 编译通过
- 所有现有测试通过

---

### 卡片 E0-S2：扩展 PropertyInfo / PropertyType / PropertyHints

**只允许修改**：

- `engine/core/reflection/type_registry.h`
- `engine/core/reflection/type_registry.cpp`
- `tests/unit/core/test_type_registry.cpp`

**禁止**：

- 不要修改 TypeRegistry 现有 public API 签名
- 不要引入 EnTT
- 不要删除现有字段

**验收**：

- `duct_test_type_registry` 通过

---

### 卡片 E1-S1：EntityHandle + 测试

**只允许修改**：

- `engine/core/identity/entity_handle.h`
- `engine/core/CMakeLists.txt`
- `tests/unit/core/test_entity_handle.cpp`
- `tests/unit/core/CMakeLists.txt`

**前提**：无。`EntityHandle` 属于 `duct_core`，供 ECS 和 Serialization 共同使用。

**禁止**：

- 不要在 `engine/core/identity/entity_handle.h` 中 include EnTT
- 不要实现 World

**验收**：

- `duct_core` 构建通过
- `duct_test_entity_handle` 通过

---

### 卡片 E2-S1：ComponentTraits + 测试

**只允许修改**：

- `engine/ecs/component_traits.h`
- `tests/unit/ecs/test_component_traits.cpp`
- `tests/unit/ecs/CMakeLists.txt`
- `engine/ecs/CMakeLists.txt`

**禁止**：

- 不要引入宏自动生成 traits
- 不要修改 World 或其他 ECS 类型

**验收**：

- `duct_test_component_traits` 通过

---

### 卡片 E3-S1：反射宏系统 + ReflectionRegistry

**只允许修改**：

- `engine/serialization/reflection_macros.h`
- `engine/serialization/reflection_registry.h`
- `engine/serialization/reflection_registry.cpp`
- `engine/serialization/CMakeLists.txt`
- `tests/unit/serialization/test_reflection_macros.cpp`
- `tests/unit/serialization/CMakeLists.txt`

**前提**：E3.T0（`duct_serialization` target 已创建）、E0.T2（PropertyInfo 已扩展）

**禁止**：

- 不要依赖 `duct_ecs`
- 不要在宏中使用 `std::hash`；使用固定稳定算法 `StableTypeHash`（v0 使用 constexpr FNV-1a 64-bit）
- 不要引入全局 `ReflectionRegistry::Instance()`；注册和 Writer/Reader 都使用显式传入的 registry
- 不要实现 BinaryWriter/Reader

**验收**：

- `duct_test_reflection_macros` 通过

---

### 卡片 E5-S1：Include Boundary 扩展

**只允许修改**：

- `tools/check_include_boundaries.py`

**禁止**：

- 不修改任何生产代码
- 不"修复"脚本发现的违规（只报告，由上级模型决定如何处理）

**验收**：

- 脚本本地通过

---

## 13. 强模型任务清单

以下任务不要交给弱模型独立执行：

- **E1.T2 World** — 涉及 EnTT registry 生命周期、EntityHandle ↔ entt::entity 转换、模板 API 设计
- **E2.T3 ECB** — 涉及类型擦除命令队列、迭代安全语义、Playback 时错误处理
- **E4.T1 BinaryWriter** — 涉及二进制格式布局、反射递归遍历、Type Table 去重
- **E4.T2 BinaryReader** — 涉及流式解析、Schema Evolution 处理、错误恢复语义
- **E5.T1 ECS + Serialization 联合测试** — 需要理解两个模块的完整 API

原因：这些任务涉及跨类型系统的数据流、二进制格式设计、模板元编程和生命周期管理，错误会污染后续所有依赖 ECS 和 Serialization 的模块。

---

## 14. 里程碑门禁

### M1：ECS 核心可用

- `duct_ecs` target 构建成功
- EntityHandle、World 的基本实体/组件 CRUD 有单元测试覆盖
- public API 签名不暴露 EnTT 类型
- 所有测试通过

### M2：ECS 系统机制可用

- System 基类定义完成
- ECB 可以缓存并执行结构修改
- ComponentTraits 可正确推导

### M3：反射系统可用

- `duct_serialization` target 构建成功
- 反射宏可以正确注册 Component 类型
- 属性类型推导和偏移量计算正确
- 不依赖 `duct_ecs`

### M4：二进制序列化可用

- BinaryWriter 可以序列化已注册类型的对象
- BinaryReader 可以反序列化并恢复数据
- 往返一致性测试通过
- 基本 Schema 版本兼容性验证通过

### M5：集成与收口

- ECS + Serialization 联合测试通过
- Include boundary 检查通过
- 默认 CTest 全部通过
- EnTT 类型未出现在 public API 签名中；Serialization public headers 不包含 EnTT

---

## 15. 推荐执行批次

### Batch A：前置工作（可并行）

1. E0.T1 扩展 ErrorCode（卡片 E0-S1）
2. E0.T2 扩展 PropertyInfo（卡片 E0-S2）
3. E1.T0 创建 `duct_ecs` target
4. E3.T0 创建 `duct_serialization` target

Batch A 完成后：两个新 target 可构建，ErrorCode 和 TypeRegistry 已就绪。

### Batch B：ECS 核心（顺序执行）

1. E1.T1 EntityHandle（卡片 E1-S1）
2. E1.T2 World（强模型任务）
3. E2.T1 System 基类
4. E2.T2 ComponentTraits（卡片 E2-S1）
5. E2.T3 ECB（强模型任务）

Batch B 完成后：ECS 基础能力完整，可独立测试。

### Batch C：Serialization 核心（顺序执行，可与 Batch B 并行）

1. E3.T1 反射宏系统（卡片 E3-S1）
2. E4.T1 BinaryWriter（强模型任务）
3. E4.T2 BinaryReader（强模型任务）
4. E4.T3 Schema Evolution 测试

Batch C 完成后：Serialization 基础能力完整。

### Batch D：收口（Batch B + C 完成后）

1. E5.T1 ECS + Serialization 联合测试
2. E5.T2 Include boundary 扩展
3. E5.T3 文档状态同步
4. E5.T4 最终验证

---

## 16. 变更追踪

| 日期 | 变更 | 说明 |
|------|------|------|
| 2026-04-30 | 初始创建 | 基于 Phase 1 完成状态（65/65 测试通过），制定 Phase 2 第一批 ECS + Serialization 详细实施计划 |
