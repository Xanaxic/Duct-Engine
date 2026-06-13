---
id: serialization
layer: 3
title: Serialization
status: v0
path: engine/serialization/
group: runtime
cmake_targets: [duct_serialization]
depends_on: [core]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: implements
  components-pure-data: n/a
---

# L3: Serialization & Reflection

## 职责

提供 C++ 运行时的反射能力，以及基于反射的序列化/反序列化系统。该系统是 Duct Engine 的数据中枢，负责将内存中的对象状态与持久化存储或网络流进行转换。其核心职责包括：

1.  **反射元数据管理**：在运行时提供类、结构体、枚举的结构信息（名称、大小、成员、类型、偏移量、元数据）。
2.  **多格式序列化支持**：
    -   **二进制格式**：追求极致性能与空间效率，用于存档、资产包和网络同步。
    -   **TOML 文本格式**：追求人类可读性与版本控制友好性，用于配置文件、预制体定义和场景描述。
3.  **版本兼容性 (Schema Evolution)**：处理代码变更后的旧数据加载，支持字段增删、重命名、类型转换及结构性重构。
4.  **深度集成 ECS**：实现 Component 的自动序列化、Entity 引用解析、World 状态快照及 Prefab 实例化。
5.  **编辑器驱动**：为 Inspector 面板提供数据描述，支持基于属性修改的自动 UI 生成及 Undo/Redo 系统。
6.  **资产管线基础**：定义引擎原生资产格式（.ductmesh, .ductmat, .ductscene）的底层存储逻辑。
7.  **网络同步优化**：基于反射实现属性差异检测（Delta Detection）、数据量化（Quantization）和高效的 RPC 参数打包。

**核心挑战**：C++ 缺乏原生反射。本系统通过宏注入和静态注册技术，在不引入外部预处理器（如 Unreal Header Tool）的前提下，实现了一套编译期安全且运行时高效的反射方案。

## 依赖

- `01-core/01-platform.md` — 字节序处理、平台特定类型定义。
- `01-core/02-core-foundation.md` — 核心依赖：`duct::core::StableTypeHash` (FNV-1a
  64-bit，用于稳定 TypeHash)、`TypeRegistry` / `PropertyInfo` / enum metadata、`VFS`
  (虚拟文件系统)、`Memory` (分配器)、`Log` (错误报告)。
- `01-core/04-ecs.md` — 同层协作：Serialization 通过 TypeRegistry 读取 ECS 的 Component 存储布局和 EntityHandle 结构。不直接依赖 ECS 的内部实现细节。
- `02-systems/06-resource.md` — **运行时协作（非编译期依赖）**：ResourceHandle 与 GUID 的相互转换、资产路径解析通过前向声明和延迟解析实现，不引入编译期链接依赖。见 `module-registry.md` §3 关键规则。

---

## TypeRegistry 接口

ECS 和 Serialization 通过共享的 TypeRegistry 解耦：

TypeRegistry (定义在 Core Foundation L0, namespace `duct::core`):
  RegisterComponent(desc: ComponentTypeDesc) -> Result<void>
    注册 Component 类型及其反射信息

  RegisterEnum(desc: EnumTypeDesc) -> Result<void>
    注册 enum 稳定名、稳定 hash、name/value 映射与 flags 标记

  GetComponentType(hash: uint64 | name: string) → Result<ComponentTypeDesc>
    按名称查询 Component 类型描述

  ValidateStoredTypeIdentity(hash: uint64, name: string) -> Result<void>
    反序列化入口用来交叉校验文件中保存的 type name/hash 与本地注册类型一致

  ForEachComponent(callback: (ComponentTypeDesc) → void)
    遍历所有已注册的 Component 类型

ComponentTypeDesc:
  name: string
  typeHash: StableTypeHash      // `duct::core::StableTypeHash(stableName)`
  size: size_t
  alignment: size_t
  properties: PropertyInfo[]    // 属性列表（用于序列化和 editor/runtime 反射）

PropertyInfo:
  name: string
  offset: size_t                // 在 Component 中的字节偏移；仅 POD fast path 可直接复制
  type: PropertyType            // int, float, string, Handle<T>, etc.
  hints: PropertyHints          // ReadOnly / Hidden / Transient 等由 API 行为执行
  access: PropertyAccessor      // OffsetTrivialCopy 或 callback getter/setter

EnumTypeDesc:
  enumName: string
  enumHash: StableTypeHash
  isFlags: bool
  values: EnumValueInfo[]       // name -> int64 与 int64 -> name 查找；重复显式 Err

---

## 反射系统 (Reflection System)

### 设计目标与原则

| 目标 | 详细说明 |
|------|----------|
| **手工注册类型** | 采用宏在代码中显式注册，不依赖复杂的 Clang 插件或外部构建步骤，确保构建环境简单。 |
| **编译期验证** | 利用 `offsetof` 和模板元编程，在编译阶段检查属性名称是否匹配、类型是否支持，避免运行时崩溃。 |
| **极低运行时开销** | 反射信息存储在静态内存中。访问属性通过“基地址 + 偏移量”直接操作内存，性能接近原生访问。 |
| **支持继承体系** | 自动处理基类属性继承，支持多态对象的类型识别和序列化。 |
| **元数据扩展性** | 支持为属性添加自定义标签（Hints），用于指导编辑器 UI 生成或特定逻辑处理。 |

### 类型注册流程 (Registration Flow)

反射系统的初始化分为三个阶段，确保在引擎启动时所有元数据均已就绪：

1.  **静态声明阶段**：在 `.h` 文件类定义中使用 `DUCT_REFLECT()` 宏。该宏声明
    `StaticTypeName()`、`StaticTypeHash()` 和 `RegisterReflection(...)`。
2.  **静态注册阶段**：在 `.cpp` 文件中使用 `DUCT_REFLECT_BEGIN_STABLE(T,
    "duct::namespace::T")` 或 `DUCT_REFLECT_BEGIN(T)`。需要写入持久数据的类型必须使用
    stable 变体；parser-based 变体只用于 transient/test 类型。
3.  **注册表构建阶段**：启动路径显式调用 `RegisterReflection(...)`，由
    `duct::serial::ReflectionRegistry` 转交 `duct::core::TypeRegistry`。
    -   **基类合并**：`DUCT_BASE_CLASS(Base)` 会先注册 base，再把 base properties 合并到 derived。
    -   **哈希生成**：stable 类型使用 `duct::core::StableTypeHash(stableName)`；transient/test
        类型可使用 compiler signature parser 生成的 `QualifiedTypeName<T>()`。
    -   **冲突检测**：同 hash 且同 name 的重复宏注册幂等；同 hash 但不同 name 返回
        `Err(AlreadyExists)`，反序列化还必须用 `ValidateStoredTypeIdentity` 交叉校验 stored name/hash。

### 反射宏实现细节 (Macro Implementation)

为了实现零开销反射，系统内部采用了以下宏展开逻辑：

#### 1. 类内声明宏 `DUCT_REFLECT()`
该宏在类内部展开为：
```cpp
public:
    static auto StaticTypeName() noexcept -> std::string_view;
    static auto StaticTypeHash() noexcept -> std::uint64_t;
    static auto RegisterReflection(duct::serial::ReflectionRegistry& registry)
        -> duct::Result<void>;
private:
    friend class duct::serial::ReflectionRegistry;
```

#### 2. 静态注册宏 `DUCT_REFLECT_BEGIN_STABLE(T, "...")`
stable 变体硬编码持久类型名，hash 直接来自 `duct::core::StableTypeHash(literal)`：
```cpp
auto T::StaticTypeName() noexcept -> std::string_view {
    return "duct::namespace::T";
}

auto T::StaticTypeHash() noexcept -> std::uint64_t {
    return duct::core::StableTypeHash("duct::namespace::T");
}
```

#### 3. 属性注册宏 `DUCT_PROPERTY(field, name, ...)`
利用 `offsetof` 获取偏移量，并使用模板推导类型：
```cpp
info.properties.push_back({
    .name = #field,
    .displayName = name,
    .type = duct::serial::DeducePropertyType<decltype(T::field)>(),
    .offset = (uint32)offsetof(T, field),
    .size = sizeof(T::field),
    .access = duct::core::MakePropertyAccessor<T, decltype(T::field), &T::field>(),
    // ... 其他元数据
});
```

### 类型哈希 (TypeHash) 与冲突处理

-   **生成算法**：当前实现使用 `duct::core::StableTypeHash`（FNV-1a 64-bit）。
-   **稳定名输入**：需要持久化的类型必须显式声明完整稳定名，例如
    `DUCT_REFLECT_BEGIN_STABLE(duct::scene::Transform, "duct::scene::Transform")`。
-   **parser 边界**：`duct::serial::detail::QualifiedTypeName<T>()` 只保留给 transient/test 类型；
    持久格式不依赖 compiler signature parser。
-   **注册期校验**：`TypeRegistry` 对同 hash 不同 name 返回 `Err(AlreadyExists)`；宏层对同
    hash+同 name 的重复注册保持幂等。
-   **反序列化校验**：反序列化入口和 B4 schema gate 可调用
    `ValidateStoredTypeIdentity(hash, name)`，同时比对 hash 和 stored name，避免 hash
    collision 或类型重命名后静默读错。

### 类型继承与属性合并

当一个类声明了基类时：
```cpp
DUCT_REFLECT_BEGIN(Derived)
    DUCT_BASE_CLASS(Base)
    DUCT_PROPERTY(derivedField, "Derived Field")
DUCT_REFLECT_END()
```
`ReflectionRegistry` 会执行以下逻辑：
1.  **递归查找**：查找 `Base` 的 `TypeInfo`。如果 `Base` 尚未注册，则将 `Derived` 挂起。
2.  **属性拷贝**：将 `Base` 的所有 `PropertyInfo` 拷贝到 `Derived` 的属性列表中。
3.  **偏移量校验**：确保派生类字段不会意外覆盖基类内存（针对非标准布局类）。
4.  **建立基类链**：`Derived->TypeInfo->base = Base->TypeInfo`，支持运行时的 `IsA<T>()` 检查。
5.  **多重继承限制**：为简化序列化逻辑，反射系统仅支持单继承。若检测到多重继承，注册宏将产生编译错误。

### 属性提示 (Property Hints) 深度解析

属性提示不仅是标签，它们直接决定了数据在编辑器中的呈现方式和交互逻辑：

-   **数值约束**：
    -   `Range(min, max, step)`：限制数值范围，编辑器显示为滑动条。
    -   `Logarithmic`：用于音量或频率，滑动条采用对数刻度。
-   **资源与引用**：
    -   `AssetRef(AssetType)`：指定该属性只能引用特定类型的资产（如 `Texture2D`）。编辑器会过滤资产浏览器。
    -   `FilePick(extensions)`：点击后弹出系统文件选择对话框，过滤指定后缀。
-   **视觉呈现**：
    -   `Color`：将 `float3/4` 解释为颜色，弹出颜色拾取器。
    -   `Gradient`：用于粒子系统或材质，显示渐变色条。
    -   `Curve`：显示曲线缩略图，点击进入曲线编辑器。
-   **逻辑控制**：
    -   `ReadOnly`：数据在 Inspector 中可见但不可编辑。
    -   `Hidden`：数据参与序列化，但在编辑器中完全隐藏。
    -   `Transient`：数据仅存在于内存反射中，不写入存档，不参与网络同步。
    -   `Category("Name")`：在编辑器中将属性归类到折叠面板下。
    -   `Tooltip("Description")`：鼠标悬停时显示的帮助文本。

### 复杂类型支持细节

1.  **嵌套结构体 (Nested Structs)**：
    -   反射系统支持无限层级的递归。当遇到一个属性本身也是已注册的结构体时，序列化器会进入该结构体的 `TypeInfo` 进行深度遍历。
    -   内存访问：通过 `ParentOffset + ChildOffset` 计算绝对地址。
2.  **动态容器 (std::vector / TArray)**：
    -   通过 `DUCT_ARRAY_PROPERTY` 注册。
    -   反射表记录容器的 `ElementSize`、`GetCount` 函数指针、`Resize` 函数指针和 `GetElementPtr` 函数指针。
    -   序列化时：写入 `uint32` 长度，随后循环序列化每个元素。
    -   编辑器支持：动态添加、删除、重排序元素，并触发对应的 Undo 命令。
3.  **字符串 (Strings)**：
    -   支持 `std::string` (动态) 和 `char[N]` (固定长度)。
    -   强制使用 UTF-8 编码，处理跨平台字符集问题。
    -   序列化格式：`[Length: u32] + [Data: bytes]`。
4.  **枚举 (Enums)**：
    -   当前实现由 `duct::core::EnumTypeDesc` / `TypeRegistry::RegisterEnum` 注册。
    -   enum 有稳定名、稳定 hash、`name -> int64`、`int64 -> name` 与 `isFlags` 标记。
    -   重复 enum value name 或 integer value 返回 `Err(AlreadyExists)`，不得静默覆盖。
5.  **句柄系统 (Handles)**：
    -   `EntityHandle` 是 runtime handle，不是持久身份；Persistent schema gate 已在
        `engine/serialization/serialization_schema.*` 中机器强制拒绝它进入长期格式。
    -   `ResourceRef<T>` / 资源引用长期持久化边界保存 `AssetId`，不是 cached runtime handle；
        scene 层通过 asset reflection bridge 把它暴露成 AssetId-only logical property。

### Persistent Schema Gate

Runtime reflection metadata describes what exists in memory; persistent serialization schema
describes what is allowed to cross the long-term storage boundary. They intentionally share
`ComponentTypeDesc` / `PropertyInfo`, but they are not the same policy.

- `SerializationSchemaKind::Persistent` is the default `BinaryWriter::WriteObject` /
  `BinaryReader::ReadObject` path. It allows supported primitive values, strings, math POD
  values, `AssetId`, `SceneEntityId`, schema metadata, and approved pure data fields.
- Persistent schema requires `ComponentTypeDesc::hasStableTypeName == true`, which is set by
  `DUCT_REFLECT_BEGIN_STABLE`. Parser-derived reflection names are valid only for explicit
  transient/test schemas.
- Persistent schema rejects runtime handles (`EntityHandle`, `ResourceHandle<T>`), cached handles,
  borrowed pointer/view-style fields, unknown property types, and property types without a binary
  codec. Rejection happens at schema validation / marshal entry, before field bytes are written.
- `BinaryWriter::EndDocument()` returns `Result<std::vector<std::byte>>`; finalization failures
  must be propagated explicitly. `GetLastError()` is diagnostic state only, not the primary error
  channel.
- `BinaryWriter` and `BinaryReader` both honor `PropertyAccessor`. The writer reads through the
  getter path; the reader decodes each property into a local value, then applies it through the
  callback setter or `OffsetTrivialCopy` storage path. Reader code must not bypass setters by
  writing reflected offsets directly.
- `BinaryReader` reads property bytes through an object-local bounded cursor. Strings and other
  variable-width fields are limited by the current object `dataSize`, not by the whole document.
  The reader validates the full object payload before applying decoded properties to the target
  object.
- Schema validation also rejects missing accessors, callback properties without getter/setter,
  registered storage smaller than the binary codec width, and property storage that extends beyond
  the component size.
- `PropertyHints::Transient` marks runtime-only reflected fields. Persistent schema skips those
  fields; the in-memory value is left to caller defaults on read.
- `SerializationSchemaKind::Transient` and `SerializationSchemaKind::TestOnly` are explicit escape
  hatches for temporary/test data. They may use the low-level `EntityHandle` codec, but must not be
  used for scene/save/prefab/project/shipping data.
- `ResourceRef<T>` is not persisted as a resource-module handle. The long-term boundary remains
  AssetId-only, with the cached runtime handle invalidated after load.

### 自定义序列化器 (Custom Serializers)

对于无法通过简单属性映射表达的复杂类型（如第三方库对象或高度优化的数据结构），支持自定义序列化：
-   **注册方式**：`DUCT_CUSTOM_SERIALIZER(ReadFunc, WriteFunc)`。
-   **函数签名**：`void Write(IWriter& writer, const void* ptr)`。
-   **应用场景**：压缩后的顶点数据、加密的密钥、复杂的物理碰撞形状。

### 反射性能优化

-   **偏移量预计算**：在注册阶段计算好所有属性的绝对偏移，运行时仅需一次加法。
-   **缓存友好性**：`TypeInfo` 中的属性列表按内存偏移顺序排列，提高序列化时的缓存命中率。
-   **有界读取**：对于二进制格式，读取器按当前 object payload 边界解码属性，并通过
    `PropertyAccessor` 应用到目标对象。简单 POD 字段仍走低开销 `OffsetTrivialCopy`，但 callback
    字段必须触发 setter。

---

## 二进制格式规范 (Binary Format Specification)

二进制格式是 Duct Engine 的生产级数据格式，设计目标是：**零冗余、极速解析、流式读取**。

### 完整布局规范 (Byte-by-Byte)

```text
[Header (32 bytes)]
  00-03: Magic "DUCT"
  04-07: Version (u32) - 引擎版本号 (Major.Minor.Patch)
  08-11: Flags (u32)   - 位掩码：[0]压缩, [1]大端, [2]加密, [3]校验开启
  12-31: Reserved (20 bytes)

[Type Table]
  00-03: TypeCount (u32) - 本文件包含的类型总数
  [Entries...]
    00-07: TypeHash (u64) - `duct::core::StableTypeHash(TypeName)`
    08-09: NameLength (u16)
    10-XX: TypeName (UTF-8)

[Data Section]
  00-03: ObjectCount (u32) - 顶层对象数量
  [Objects...]
    00-01: TypeIndex (u16) - 索引至 Type Table
    02-03: Version (u16)   - 对象版本号 (用于 Schema Evolution)
    04-07: DataSize (u32)  - 负载大小 (字节)
    08-XX: Payload (bytes) - 实际反射数据

[Footer (8 bytes)]
  00-07: CRC-32/ISO-HDLC stored in u64 - 高 32 位为 0
```

### 关键设计决策

1.  **字节序 (Endianness)**：
    -   文件始终以 **小端序 (Little-Endian)** 存储。
    -   读取器在初始化时检测当前平台字节序。如果是大端平台，则在读取 `uint16/32/64` 和 `float` 时执行位翻转。
2.  **压缩 (Compression)**：
    -   集成 `zstd` 压缩算法。
    -   **分块压缩**：对于大型存档，Data Section 会被划分为多个 64KB 的块（Blocks）独立压缩。
    -   **随机访问**：Header 中存储块索引表，允许在不解压整个文件的情况下读取特定对象。
3.  **对象引用重映射 (Reference Remapping)**：
    -   二进制流中不存储内存指针。
    -   所有引用（Entity, Resource）存储为持久化 ID。
    -   加载时，`BinaryReader` 维护一个 `RemapTable`，将持久化 ID 转换为当前运行时的内存地址或句柄。
4.  **增量编码 (Delta Encoding)**：
    -   主要用于网络同步和撤销系统。
    -   格式：`[PropertyCount: u16] + { [Offset: u16] + [Data: Var] }`。
    -   仅写入发生变化的属性，极大节省带宽。

---

## TOML 文本格式 (TOML Format)

TOML 用于需要人类干预的场景，如配置文件、预制体定义。

### 映射逻辑示例

```toml
# 这是一个 Transform 组件的 TOML 表示
[Transform]
version = 2
position = { x = 0.0, y = 10.0, z = -5.0 } # 支持内联表
rotation = [0.0, 0.0, 0.0, 1.0]            # 支持数组格式
scale = [1.0, 1.0, 1.0]

# 数组属性示例
[[MeshRenderer.materials]]
id = "mat_gold"
path = "materials/gold.ductmat"

[[MeshRenderer.materials]]
id = "mat_iron"
path = "materials/iron.ductmat"
```

### 文本格式特性
-   **句柄表示**：资源引用存储为虚拟路径（如 `resource://textures/brick.png`），并附带 GUID 备份。
-   **格式保留**：编辑器在修改 TOML 文件时，会尝试保留用户的注释和缩进（通过自定义的解析器包装层）。
-   **差异对比友好**：属性按名称字母顺序排序写入，确保 Git diff 最小化。
-   **Tradeoffs**：
    -   **优点**：人类可读、方便版本控制、支持手动编辑。
    -   **缺点**：解析速度比二进制慢 10-50 倍，体积大 3-5 倍。

---

## 版本兼容与架构演化 (Schema Evolution)

这是序列化系统中最复杂的部分，确保引擎升级后旧存档依然可用。

### 属性级版本控制 (Per-Property Versioning)

每个属性在注册时可以携带一个版本号：
```cpp
DUCT_PROPERTY(velocity, "Velocity", PropertyHint::None, DUCT_VERSION(3))
```

**读取算法详解**：
1.  **读取元数据**：从流中读取对象的 `TypeHash` 和 `StoredVersion`。
2.  **获取当前定义**：从 `ReflectionRegistry` 获取该类型的最新 `TypeInfo`。
3.  **迭代属性**：
    -   对于最新 `TypeInfo` 中的每个属性 `P`：
        -   如果 `P.version <= StoredVersion`：
            -   从流中读取数据。
            -   如果流中该位置的数据类型与 `P` 不匹配（通过 `TypeKind` 校验），尝试执行自动转换（如 `int32` -> `float`）。
        -   如果 `P.version > StoredVersion`：
            -   说明这是新版本代码增加的字段。
            -   **跳过读取**，直接将内存中的该字段设为 `P.defaultValue`。
4.  **处理冗余数据**：如果流中仍有未读取的数据（`StoredVersion` 高于当前代码版本，或有已删除字段），根据 `ObjectSize` 跳过剩余字节（向前兼容）。

### 升级管线 (Upgrade Pipeline)

当简单的版本跳过无法满足需求时（如字段语义发生剧变），使用升级管线：

1.  **别名映射 (Aliasing)**：
    -   `DUCT_ALIAS(newField, "oldFieldName")`。
    -   如果流中找不到 `newField`，读取器会尝试查找 `oldFieldName`。
2.  **自定义升级函数**：
    -   在 `TypeInfo` 中注册 `void OnUpgrade(void* instance, uint32 oldVersion)`。
    -   在所有属性读取完成后调用，允许开发者手动计算新字段的值。
3.  **全局迁移脚本**：
    -   对于重大架构调整（如从单层场景变为多层场景），提供 Lua 迁移脚本。
    -   脚本读取旧版 JSON/TOML，转换结构后写回。
4.  **自动化测试**：
    -   建立“黄金存档”库，包含从 v1.0 开始的所有版本示例。
    -   CI 系统会自动运行加载测试，确保新代码始终能正确解析旧存档并保持数据一致性。

### 案例研究：组件演化过程

假设一个 `LightComponent` 的演化过程：

- **v1**: `{ color: float3, intensity: float }`
- **v2**: `{ color: float3, intensity: float, range: float }` (新增字段)
- **v3**: `{ color: float3, intensity: float, radius: float }` (重命名 range -> radius)

**处理逻辑**：
1. v1 存档在 v2 引擎加载：`range` 缺失，使用默认值（如 10.0）。
2. v2 存档在 v3 引擎加载：`radius` 缺失，但发现 `range` 别名，读取 `range` 的值赋给 `radius`。

---

## 流式序列化 (Streaming Serialization)

针对大型开放世界（Open World）设计的增量加载方案。

> **流式序列化（Component-based streaming）是被 ECS 的 World Streaming 调用的底层工具，而非独立的流式系统。** ECS Sector 管理器决定 "when" 和 "what"，Serialization 提供 format 和 compression。详见 `04-ecs.md` 的 "World Streaming 所有权" 章节。

### 核心机制
1.  **组件序列化 (Component-based)**：将世界划分为固定大小的网格单元（如 64x64m）。每个单元是一个独立的序列化文件。
2.  **增量加载**：根据相机位置动态加载/卸载周围的单元。
3.  **优先级队列**：
    -   **评分函数**：`Score = DistanceWeight * dist + VisibilityWeight * (is_in_frustum ? 0 : 1)`。
    -   距离相机最近的单元具有最高加载优先级。
    -   视锥体内的单元优先于视锥体外的单元。
4.  **异步反序列化**：
    -   在后台线程读取文件并解析为 `Staging World`。
    -   解析完成后，在主线程的帧间隔内将 `Staging World` 的实体合并（Merge）到主世界。
5.  **内存预算控制**：设定最大加载单元数，使用 LRU（最近最少使用）算法剔除远端单元。

### 跨块引用处理
如果单元 A 中的实体引用了单元 B 中的实体，使用 **Persistent GUID** 进行延迟解析。当单元 B 加载后，引用会自动从“待定”状态转为“已解析”。

---

## 网络序列化 (Networking Serialization)

专门针对高频、低带宽需求的优化。

### 差异序列化 (Delta Serialization)
-   **脏标记 (Dirty Bits)**：每个组件维护一个位掩码，记录哪些属性发生了修改。
-   **属性标识**：利用反射的 `PropertyOffset` 作为标识符，避免发送完整的属性名称。
-   **数据量化 (Quantization)**：
    -   `float` 压缩为 `uint16`（指定范围和精度）。
    -   `quat` 压缩为 `uint32`（使用 Smallest-Three 算法）。

### 核心功能
-   **兴趣管理 (Interest Management)**：根据距离和可见性过滤不需要发送给特定客户端的实体数据。
-   **生成与销毁 (Spawn/Despawn)**：
    -   首次生成时发送完整序列化包。
    -   销毁时仅发送 EntityID。
-   **RPC 序列化**：将函数调用序列化为 `[FunctionID][ParamPack]`。参数包利用反射系统进行自动打包和拆解。
-   **预测与回滚 (Prediction & Rollback)**：序列化系统必须能快速备份和恢复整个 ECS 世界的状态，以支持客户端预测失败后的回滚。

---

## 序列化上下文 (Serialization Context)

序列化操作不是孤立的，它需要环境信息来正确解析引用。

### 上下文类型
-   **SaveContext**：处理存档时的路径重映射、缩略图生成。
-   **NetworkContext**：处理 EntityID 到网络 ID 的转换、差异压缩状态。
-   **EditorContext**：处理撤销栈记录、资源路径的原始格式保留。
-   **PrefabContext**：处理实例与模板之间的属性覆盖（Property Override）逻辑。
-   **CloneContext**：在内存中快速拷贝对象，不执行 IO，仅处理指针重映射。

### 错误处理与容错

按照 error-policy.md 规范，反序列化失败返回显式错误：

```cpp
auto result = Serializer::Deserialize<T>(stream);  // Result<T>
if (!result) {
    // result.GetError() == ErrorCode::SchemaVersionMismatch
    // 或 ErrorCode::InvalidData
    // 或 ErrorCode::ComponentTypeNotFound
    return result.GetError();
}
```

**不自动回退** — Deserialize 失败时不应替代默认对象。调用者（ECS World Load、Save System）根据 error code 决定行为：
- `SchemaVersionMismatch` → 触发 Upgrade Pipeline（如果配置了）
- `ComponentTypeNotFound` → 跳过该组件，保留其余数据（防止整个存档损坏）
- `InvalidData` → 向上传播错误，由 Save System 决定是否进入安全模式

**Per-Property 默认值**：仅用于 schema evolution 的字段级兼容（如新增字段用定义时的 default），不是资产级静默回退。

**资源引用缺失**：反序列化遇到 ResourceHandle 引用的资源不存在时，返回 `Err(AssetNotFound)`，不自动回退到 ErrorTexture 或 DefaultMesh。编辑器层可显式调用 `UnwrapOr` 做可视化回退（见 06-resource.md）。

**数据校验**：加载前验证 Checksum，防止文件损坏导致程序崩溃。校验失败返回 `Err(InvalidData)`。

---

## 序列化性能 (Performance)

为了确保序列化不会成为瓶颈，系统进行了以下优化：

1. **零拷贝读取 (Zero-copy)**：对于二进制格式，如果数据对齐且无需版本转换，可以直接从内存映射文件中读取指针。
2. **批处理 (Batching)**：在序列化大量相同类型的实体时，Type Table 仅写入一次，后续仅写入 Payload。
3. **SIMD 加速**：在进行属性差异检测（Delta Detection）时，使用 SIMD 指令快速对比两个内存块。
4. **异步 IO**：利用 `01-core/02-core-foundation.md` 中的异步 IO 接口，避免阻塞主线程。

---

## 序列化 API

```cpp
namespace duct::core {

class TypeRegistry {
public:
    auto RegisterComponent(ComponentTypeDesc desc) -> Result<void>;
    auto RegisterEnum(EnumTypeDesc desc) -> Result<void>;
    auto GetComponentType(std::uint64_t hash) const
        -> Result<std::reference_wrapper<const ComponentTypeDesc>>;
    auto GetComponentType(std::string_view name) const
        -> Result<std::reference_wrapper<const ComponentTypeDesc>>;
    auto ValidateStoredTypeIdentity(std::uint64_t hash, std::string_view name) const
        -> Result<void>;
};

struct PropertyInfo {
    auto CopyValue(const void* object, void* outValue) const -> Result<void>;
    auto SetRawValue(void* object, const void* value) const -> Result<void>;

    template <typename T>
    auto GetValue(const void* object) const -> Result<T>;

    template <typename T>
    auto SetValue(void* object, const T& value) const -> Result<void>;
};

} // namespace duct::core

namespace duct::serial {

class ReflectionRegistry {
public:
    auto Register(duct::core::ComponentTypeDesc desc) -> duct::Result<void>;
    auto GetType(std::uint64_t hash) const
        -> Result<std::reference_wrapper<const ComponentTypeDesc>>;
    auto ValidateStoredTypeIdentity(std::uint64_t hash, std::string_view name) const
        -> duct::Result<void>;
};

} // namespace duct::serial
```

---

## 设计决策 (Design Decisions)

| 决策 | 理由 |
|------|------|
| **宏注册而非外部生成器** | 避免复杂的构建链依赖，错误直接在 IDE 中定位，适合中小型团队开发效率。 |
| **二进制 + TOML 双格式** | 兼顾性能（存档/网络）与开发便利性（配置/版本控制）。 |
| **属性级版本号** | 极大地简化了长期开发中的数据迁移成本，支持字段的无缝增删。 |
| **StableTypeHash 类型哈希** | 当前实现统一使用 `duct::core::StableTypeHash`；持久类型名由 stable literal 声明，避免 compiler parser 漂移。 |
| **上下文驱动解析** | 使得同一套序列化逻辑可以复用于存档、网络和编辑器，仅需更换上下文。 |
| **异步流式加载** | 现代 3D 引擎处理大场景的必然选择，保证帧率平滑。 |
| **不使用 RTTI** | 标准 C++ RTTI 信息不足，且在某些平台上性能较差。自定义反射提供更多元数据。 |

---

## 被依赖 (Downstream Dependencies)

- `01-core/04-ecs.md` — 同层协作：ECS 通过 TypeRegistry 注册组件类型，Serialization 通过 TypeRegistry 读取组件布局实现序列化。ECS World Streaming 调用 Serialization 的 Component-based 流式序列化实现 Sector 数据持久化。
- `02-systems/06-resource.md` — **运行时协作**：资源引用在序列化数据中存储为 GUID，加载时由 Resource 模块异步解析为 ResourceHandle（前向声明，非编译期依赖）。
- `02-systems/25-save-system.md` — 存档系统的底层实现。
- `04-editor/11-editor.md` — 自动生成 Inspector UI，实现 Undo/Redo。
- `05-infrastructure/26-networking.md` — 状态同步与 RPC 的数据打包。
- `04-editor/21-blueprint.md` — 蓝图节点与变量的持久化。




