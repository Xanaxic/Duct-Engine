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

Serialization v0 提供运行时反射元数据和基于反射的二进制对象读写。当前实现是长期持久化格式的基础层，不是完整的编辑器、网络或资产流式系统。

当前 v0 合同：

1. **运行时反射元数据**：通过 `duct::core::TypeRegistry`、`ComponentTypeDesc`、`PropertyInfo`、`EnumTypeDesc` 和 `DUCT_REFLECT_*` 宏注册类型、属性、枚举和访问器。
2. **稳定类型身份**：持久化类型必须使用 `DUCT_REFLECT_BEGIN_STABLE(Type, "stable.name")`，文件中保存 `StableTypeHash(typeName)` 和 stable type name，读取时交叉校验。
3. **二进制对象流**：`BinaryWriter` / `BinaryReader` 写入和读取顶层 reflected object stream，格式版本为 `kBinaryFormatVersion == 2`。
4. **Persistent Schema Gate**：写入前验证持久格式允许的字段类型、稳定类型名、accessor、storage width 和 runtime-only 边界。
5. **PropertyAccessor 合同**：writer 通过 getter/offset 读取属性；reader 先解码到局部值，再通过 callback setter 或 `OffsetTrivialCopy` 应用，不能绕过 setter。
6. **显式错误边界**：公共可失败操作返回 `duct::Result<T>`；错误只通过返回值传播，不维护独立 `GetLastError()` 缓存。

当前 v0 不包含的能力见本文的 **Future Target（v0 未实现）**。

## 依赖

- `01-core/02-core-foundation.md` — `Result<T>`、`StableTypeHash`、`TypeRegistry`、`PropertyInfo`、`AssetId`、`SceneEntityId`、`EntityHandle`、math POD。
- `01-core/04-ecs.md` — ECS 注册 component reflection；Serialization 读取反射元数据，不直接拥有 ECS world 生命周期。
- `02-systems/06-resource.md` — 运行时资源系统是下游协作方；持久化边界保存 `AssetId`，不保存 `ResourceHandle<T>`。

---

## TypeRegistry 接口

`TypeRegistry` 定义在 Core Foundation，Serialization 只消费它提供的元数据。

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

    auto ValidateStoredTypeIdentity(std::uint64_t storedTypeHash,
                                    std::string_view storedTypeName) const -> Result<void>;

    auto GetEnumType(std::uint64_t enumHash) const
        -> Result<std::reference_wrapper<const EnumTypeDesc>>;
};

struct PropertyInfo {
    std::string name{};
    std::size_t offset = 0;
    std::size_t size = 0;
    std::uint64_t typeHash = 0;
    PropertyType type = PropertyType::Unknown;
    PropertyType elementType = PropertyType::Unknown; // PropertyType::Array only
    PropertyHints hints = PropertyHints::None;
    std::uint32_t version = 1;
    PropertyAccessor access{};
    std::uint64_t enumHash = 0; // non-zero only for PropertyType::Enum
};

struct EnumValueInfo {
    std::string name;
    std::uint64_t rawValue; // canonical underlying storage bits, masked to underlyingSize
};

struct EnumTypeDesc {
    std::uint64_t enumHash;
    std::string enumName;
    bool isFlags;
    std::size_t underlyingSize;   // 1, 2, 4, or 8 bytes
    bool underlyingIsSigned;
    std::vector<EnumValueInfo> values;

    auto GetRawValue(std::string_view valueName) const -> Result<std::uint64_t>;
    auto GetName(std::uint64_t rawValue) const -> Result<std::string_view>;
};

} // namespace duct::core
```

`PropertyAccessor` 有两种有效访问方式：

- `OffsetTrivialCopy`：只允许 bool / int / uint / float 这类固定宽度标量，以及
  `PropertyType::Enum` 的底层整数；`EntityHandle` 仅允许 transient/test schema。
- `Callback`：用于 `std::string`、math POD、`AssetId`、`SceneEntityId`、`resource::Ref<T>` 的 AssetId bridge、`std::vector<resource::Ref<T>>` 数组 bridge（`PropertyType::Array`，元素 AssetId），以及其他非平凡字段。

`TypeRegistry::RegisterComponent()` 是 component/property 集合级不变量入口。它必须拒绝空
property name、同一 component 内重复 name、property version 0、component schemaVersion 0、
schemaVersion 小于最大 property version、schemaVersion 超过 object header 的 u16 宽度、size
0、offset/size 越界或溢出，以及非 callback storage-backed property 的 range overlap。
`DUCT_BASE_CLASS` 合并 base properties 后如果出现同名 property，也必须在注册入口返回显式错误。

`PropertyInfo::size` 是该 property accessor/codec 暴露的 logical value width，不保证等于完整
C++ 字段 storage size。`OffsetTrivialCopy` 和未绑定 hand-authored metadata 把 `offset + size`
当作真实 storage range；`Callback` property 可以是 logical view，例如 `resource::Ref<T>` 通过
AssetId bridge 暴露为 `PropertyType::AssetId`，`size == sizeof(AssetId)`，实际
`resource::Ref<T>` 里的 cached runtime handle 不属于该 logical property，也不会落盘。需要真实
field storage size 的未来 editor/layout 功能必须引入单独 metadata，不能复用
`PropertyInfo::size` 当完整 C++ 字段范围。

手写 `PropertyInfo` 不能把 `String`、math POD、`AssetId`、`SceneEntityId` 或 `Array` 伪装成 `OffsetTrivialCopy`；schema gate 必须在写入前拒绝。

---

## 反射注册

### 宏路径

当前宏路径是手工注册，不依赖外部代码生成器。

```cpp
struct Transform {
    duct::math::float3 position;
    duct::math::Quat rotation;
    duct::math::float3 scale;

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(Transform, "duct::scene::Transform")
DUCT_PROPERTY(position, "Position")
DUCT_PROPERTY(rotation, "Rotation")
DUCT_PROPERTY(scale, "Scale")
DUCT_REFLECT_END()
```

`DUCT_REFLECT_BEGIN_STABLE`：

- 使用 stable literal 作为持久类型名；
- 用 `duct::core::StableTypeHash(stableName)` 生成持久 type hash；
- 设置 `ComponentTypeDesc::hasStableTypeName = true`。

`DUCT_REFLECT_BEGIN`：

- 使用 compiler signature parser 推导类型名；
- 只适合 transient/test 类型；
- Persistent schema gate 会拒绝 parser-derived 类型进入长期格式。

### 属性与版本

`DUCT_PROPERTY` 记录字段 offset、size、deduced `PropertyType`、hints、version 和 `PropertyAccessor`。

`DUCT_VERSION(n)` 影响后续属性的 property version；`DUCT_REFLECT_END()` 会把 component `schemaVersion` 设置为注册属性中的最大 version。

当前 schema evolution 只支持基于属性顺序和 version 的窄范围兼容：

- 读取旧版本对象时，version 高于 stored version 的新字段不会从流中读取，保留调用方已设置的默认值。
- 旧文件中的 payload 受 object-local `dataSize` 限制，reader 会拒绝 payload mismatch 或越界。
- 当前二进制格式不保存每个属性的名称或类型标签，因此不支持字段重命名、乱序兼容、自动类型转换或 alias lookup。

### 枚举属性（read-only inspector 用）

枚举字段通过专用宏接入反射，使只读 Inspector 能把存储的底层整数显示为枚举名而非裸整数：

```cpp
DUCT_REFLECT_BEGIN_STABLE(CameraComponent, "duct::camera::CameraComponent")
DUCT_REGISTER_ENUM_BEGIN(ProjectionType, "duct::camera::ProjectionType")
    DUCT_ENUM_VALUE(ProjectionType, Perspective)
    DUCT_ENUM_VALUE(ProjectionType, Orthographic)
DUCT_REGISTER_ENUM_END(registry);          // registry = ReflectionRegistry&
DUCT_ENUM_PROPERTY(projection, "Projection", "duct::camera::ProjectionType")
DUCT_PROPERTY(fovY, "FOV Y")
DUCT_REFLECT_END()
```

契约：

- `DUCT_REGISTER_ENUM_BEGIN/VALUE/END` 构造并注册一个 `EnumTypeDesc`（`enumHash = StableTypeHash(literal)`，并记录底层整数宽度和 signedness），经 `ReflectionRegistry::RegisterEnum` 写入 `TypeRegistry`。
- `EnumValueInfo::rawValue` 保存 canonical 底层存储 bits，而不是 `std::int64_t` 数值。1 / 2 / 4 字节 enum 的 raw value 必须 mask 到实际宽度；8 字节 unsigned enum 可以无损表达高位值（例如 `1ull << 63`）。
- 幂等 enum 注册必须完整匹配 `enumName`、`isFlags`、底层整数宽度/符号、value 数量，以及每个 value 的 `name/rawValue`；相同 hash/name 但 metadata 不同必须返回 `Err(AlreadyExists)`，不能继续使用旧 metadata。
- `DUCT_ENUM_PROPERTY(field, "Display", enumStableName)` 把属性记为 `PropertyType::Enum`，`size` 为底层整数大小，并将 `PropertyInfo::enumHash` 设为该 enum 的 stable hash。`enumStableName` 必须与 `DUCT_REGISTER_ENUM_BEGIN` 的 literal 一致。
- 非枚举属性的 `enumHash == 0`。Inspector 解析路径：读底层 raw bits → `TypeRegistry::GetEnumType(enumHash)` → `EnumTypeDesc::GetName(rawValue)`；未注册 raw value 返回显式错误，不静默回退。`underlyingIsSigned` 只影响未知值诊断展示，不参与 metadata identity。
- 枚举属性的 accessor 仍是 `OffsetTrivialCopy`（底层整数），二进制布局不变；`DUCT_ENUM_PROPERTY` 不引入新的存储格式。`EnumTypeDesc` 记录底层整数宽度和 signedness；当前支持 1 / 2 / 4 / 8 字节 enum。
- `BinaryWriter` / `BinaryReader` 把 enum 当作底层整数 codec 写读；文件中只保存底层整数 bytes，不保存 enum 名称或 `EnumValueInfo` metadata。writer/reader 使用 registry-aware schema gate，要求 `enumHash` 非零、metadata 已注册、property size 与 enum metadata 一致。
- writer 写入 enum 前必须用 `EnumTypeDesc::GetName(rawValue)` 校验对象内 raw value 已注册；reader 读到 enum raw bytes 后、写回对象前必须做同样校验。未知 raw value 返回 `InvalidData`，reader 不得把非法 enum 状态应用到目标对象。
- 无 `TypeRegistry` 的 schema validation overload 无法验证 enum metadata；遇到 `PropertyType::Enum` 必须返回 `InvalidData`，持久化读写路径必须使用 registry-aware overload。

---

## Persistent Schema Gate

Persistent schema 是长期存储边界，不等同于“内存里有这个字段就能写入文件”。

默认 `BinaryWriter::WriteObject` / `BinaryReader::ReadObject` 使用 `SchemaKind::Persistent`。

Persistent v0 允许：

- bool；
- int8 / int16 / int32 / int64；
- uint8 / uint16 / uint32 / uint64；
- float32 / float64；
- `std::string`；
- math POD codec：`Float2` / `Float3` / `Float4` / `Quat`；
- `AssetId`；
- `SceneEntityId`；
- `Enum`（1 / 2 / 4 / 8 字节底层整数，要求注册 `EnumTypeDesc`）；
- `PropertyHints::Transient` 标记的字段会被 Persistent schema 跳过。

Persistent v0 拒绝：

- `Unknown`；
- `Double2` / `Double3` / `Double4`；
- `EntityHandle` 和 `ResourceHandle<T>` 等 runtime handle；
- parser-derived type name；
- 没有 binary codec 的 property type；
- 缺失 accessor；
- callback accessor 缺少 getter 或 setter；
- storage size 小于 decoded value 的存储宽度；
- property offset/size 超出 component storage；
- `OffsetTrivialCopy` 用于非标量类型。
- `Enum` 缺少 `enumHash`、底层宽度不是 1 / 2 / 4 / 8、enum metadata 未注册、property size 与注册 metadata 不一致，或写入/读取的 raw value 未出现在注册的 `EnumTypeDesc::values` 中。

`SchemaKind::Transient` 和 `SchemaKind::TestOnly` 是显式 escape hatch，只能用于临时数据或测试，不得用于 scene/save/prefab/project/shipping data。

`serial::SerializedCodecWidth(PropertyType)` 单处定义 reader 按线格式跳过属性时消耗的固定宽度（`String` 按 u32 长度前缀显式推进，`Enum` 用 `PropertyInfo::size`，不支持的类型为 0）；它不表示内存存储宽度，schema validation 用属性元数据独立校验。Skip 用于按**当前** schema 扫描 payload 并核对 object 声明的 `dataSize`，旧版本 schema 在读取入口即按 `SchemaVersionMismatch` 拒绝，不做跨版本跳过。`EntityHandle` 的 u64 编码（低 32 位 index、高 32 位 generation）由 `serial::PackEntityHandle` / `serial::UnpackEntityHandle` 单处定义，writer 与 reader 不得各自复制布局。

---

## BinaryWriter Lifecycle

`BinaryWriter` 是有状态 document builder。

合法顺序：

```cpp
duct::serial::BinaryWriter writer(typeRegistry);
writer.BeginDocument();
DUCT_TRY(writer.WriteObject(&component, Transform::StaticTypeHash()));
auto bytes = DUCT_TRY(writer.EndDocument());
```

状态合同：

- 初始状态是 `Idle`。
- `BeginDocument()` 清空 buffer/type table/object count，并进入 `Building`。
- `WriteObject()` 只允许在 `Building` 状态调用；未 Begin、End 后继续写都会返回 `Err(InvalidData)`。
- `EndDocument()` 只允许在 `Building` 状态调用；未 Begin 或重复 End 都返回 `Err(InvalidData)`。
- `EndDocument()` 成功后进入 `Finalized` 并返回 document bytes。
- 可以再次调用 `BeginDocument()` 复用 writer 开始新 document。

写入端还必须在写坏文件前拒绝格式宽度溢出：

- object payload `DataSize` 是 `u32`；
- object count 是 `u32`；
- type index 是 `u16`；
- type name length 是 `u16`；
- component schema version 写入 object header 时必须能放入 `u16`。

`TypeRegistry` 在注册入口已经要求 `schemaVersion >= max(property.version)`，所以 writer 不允许
写出“object header 是旧 schemaVersion、payload 却包含更新字段”的自相矛盾对象。

---

## 二进制格式规范

当前 binary format 是小端格式；Header `flags` 在 v0 中保留为 0。

```text
[Header (32 bytes)]
  00-03: Magic "DUCT" (u32)
  04-07: Format Version (u32) = kBinaryFormatVersion
  08-11: Flags (u32) = 0 in v0
  12-31: Reserved (20 bytes)

[Type Table]
  00-03: TypeCount (u32)
  [Entries...]
    00-07: TypeHash (u64)
    08-09: NameLength (u16)
    10-XX: TypeName (UTF-8)

[Data Section]
  00-03: ObjectCount (u32)
  [Objects...]
    00-01: TypeIndex (u16)
    02-03: SchemaVersion (u16)
    04-07: DataSize (u32)
    08-XX: Payload bytes

[Footer (8 bytes)]
  00-07: CRC-32/ISO-HDLC stored in u64, high 32 bits zero
```

Reader v0：

- rejects unsupported format versions;
- rejects non-zero header flags and reserved bytes before parsing payload data;
- validates stored type hash + stored type name against the local registry;
- reads every property through an object-local bounded cursor;
- validates the full object payload before applying decoded values;
- reports checksum/data/schema failures through `Result<T>`.

Writer v0：

- writes supported properties in registered order, skipping Persistent transient fields;
- reads fields through `PropertyAccessor`;
- validates schema before writing object bytes;
- refuses lifecycle and fixed-width format violations through `Result<T>`.

---

## Error Handling

Serialization follows the repo-wide `Result<T>` rule:

- invalid schema returns `Err(InvalidData)` before bytes are written;
- missing component type returns `Err(ComponentTypeNotFound)`;
- stored/local type identity mismatch returns `Err(InvalidData)`;
- old checksum format / unsupported binary format returns `Err(SchemaVersionMismatch)` or `Err(InvalidData)` depending on the failure;
- corrupted object payload returns `Err(InvalidData)` before applying property writes;
- callback setter failure during the apply phase returns `Err(InvalidData)` and does not advance the reader object cursor, but properties applied earlier in that same object may remain changed on the target object.

No serialization path should silently substitute defaults for a failed document/object read. Defaults are only valid for schema evolution fields that are newer than the stored object version and were never read from the payload.

Callers that need transactional object load must pass a staging object, call `ReadObject()` on the staging object, and commit it to live state only after `Ok`. Generic reader-side rollback is not part of v0 because reflected objects can contain non-trivial fields and callback setters with side effects.

---

## Future Target（v0 未实现）

以下内容是后续设计目标，不是当前实现事实，也不能被计划或代码当作现有 API：

- nested struct recursive serialization；
- `std::vector` / `TArray` / `DUCT_ARRAY_PROPERTY`；
- custom serializer macro such as `DUCT_CUSTOM_SERIALIZER`；
- TOML reflection serializer for prefabs/scenes;
- editor inspector auto UI, undo/redo, format-preserving edits；
- binary compression, chunk index, encryption, random-access decompression；
- endian-swap runtime for big-endian platforms；
- delta encoding, dirty bits, quantization, RPC parameter packing, networking serialization；
- world/sector streaming, async IO staging, streaming merge ownership；
- context classes such as `SaveContext` / `NetworkContext` / `EditorContext` / `PrefabContext`；
- alias mapping, upgrade callbacks, migration scripts, golden archive compatibility pipeline；
- zero-copy mmap read, SIMD delta detection, serialization batch scheduler.

When these features are implemented later, the corresponding module docs and schema/format tests must be updated in the same change.

---

## 设计决策

| 决策 | 当前结论 |
|------|----------|
| Stable type name for persistent data | 持久类型必须使用 stable literal，不依赖 compiler signature parser。 |
| Binary format before text format | v0 先固化长期 binary schema gate；TOML/prefab text format 是 future target。 |
| Accessor-first read/write | 非平凡字段必须通过 callback getter/setter，避免绕过 cache invalidation 和封装边界。 |
| Runtime handles forbidden in Persistent | `EntityHandle` / `ResourceHandle<T>` 是运行时身份，不能进入长期格式。 |
| Scene identity belongs to scene layer | Scene save/load 使用 `SceneEntityId` 表；serialization 只提供字段 codec。 |
| Explicit errors only | lifecycle、schema、payload boundary、checksum 和 identity mismatch 都必须返回 `Result` 错误。 |

---

## 被依赖

- `01-core/04-ecs.md` — ECS component reflection registration and component data tests.
- `02-systems/06-resource.md` — Resource references cross the persistent boundary as `AssetId`.
- `03-scene/scene` implementation — scene save/load stores scene identity through `SceneEntityId` and uses binary component sections.
- Future editor/save/networking systems may build on this module only after their missing foundation is implemented and documented.
