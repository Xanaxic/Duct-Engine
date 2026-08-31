---
id: identity-handles
layer: 0
title: Identity And Handles
status: v0
path: engine/core/identity/
group: core
cmake_targets: []
depends_on: [core, foundation-lifetime]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: implements
  versioned-persistent-format: implements
  components-pure-data: n/a
---

# Identity And Handles

## 职责

定义 Duct Engine 中 persistent ID、runtime handle、cached reference 和 serialization boundary 的统一规则。
本文约束所有跨模块身份语义：什么能落盘，什么只能在当前进程和当前 owner registry 生命周期内使用。

## 依赖

- `foundation-lifetime.md` - owner、borrowed、cached、persistent 的生命周期词汇。
- `02-core-foundation.md` - Core identity types 当前归属。
- `14-serialization.md` - 持久格式必须版本化，runtime-only 状态不得写入长期数据。
- `docs/standards/stable-guid-identity.md` - 落盘身份必须使用稳定 GUID/UID。
- `docs/standards/versioned-persistent-format.md` - 持久数据必须有版本和兼容策略。

## 身份分类

| 类别 | 当前类型 | 生命周期 | 可落盘 | 用途 |
|---|---|---|---:|---|
| Persistent ID | `core::Guid`, `core::AssetId` | 跨进程、跨版本 | 是 | 资产、长期引用、未来项目数据库 |
| Persistent scene ID | `core::SceneEntityId` | 场景/Prefab/Save 生命周期 | 是 | 稳定场景实体身份 |
| Runtime handle | `ecs::EntityHandle`, `resource::ResourceHandle<T>`, RHI handles | 当前 owner registry | 否 | 快速访问运行时槽位 |
| Runtime lookup key | `core::StringId` | 当前 `StringInterner` owner | 否 | interned string lookup、debug label/cache key 快速比较 |
| Cached reference | `resource::ResourceRef<T>` v0 的 `cachedHandle` | 可丢弃缓存 | 否 | 加速 `AssetId -> ResourceHandle<T>` 解析 |
| Borrowed pointer/view | raw pointer, reference, `span`, `string_view` | 调用方或 owner 保证 | 否 | API 传参和短期访问 |

## 当前 v0

- `core::Guid` 是 128-bit 值类型，`Guid::Null()` 为 `{0, 0}`，支持生成、解析和格式化。
- `core::AssetId` 当前是 `Guid` alias，用于资源 manifest、asset registry 和 resource references。
- `core::SceneEntityId` 是 128-bit typed GUID，用于 scene v6 的实体身份表、父链和后续 prefab/save
  identity 边界；它不等同于 runtime `EntityHandle`。
- `ecs::EntityHandle` 是 `{index, generation}` runtime handle，`{0, 0}` 为空值。
- `resource::ResourceHandle<T>` 是 `{index, generation}` runtime handle，`{0, 0}` 为空值。`ResourceRegistry`
  复用 slot 时递增 generation，跳过 0，stale handle 会在 lookup 中失败。
- RHI handles 是 backend registry 的 `{index, generation}` runtime handle，invalid index 为 `0xFFFFFFFF`。
  它们是轻量值类型，不拥有 GPU 资源。
- `core::StringId` 是 `uint64` runtime lookup key，`0` 为空值；它只在生成它的
  `StringInterner` owner 生命周期内有效。当前默认 text hash 使用 FNV-1a 64-bit，并与 owner
  epoch 混合成 runtime key；该值仍不是 persistent identity，不得替代 `AssetId`、`SceneEntityId`、
  stored type identity 或长期引用。
- `resource::ResourceRef<T>` 当前包含 `assetId` 和 mutable `cachedHandle`。序列化契约要求 `assetId` 位于
  offset 0，只有 `assetId` 落盘；反序列化后 `cachedHandle` 必须为空并可重新 resolve。
- 当前 binary property serializer 具备 `EntityHandle` 读写能力，但 Persistent schema gate 会在
  `engine/serialization/serialization_schema.*` / `BinaryWriter::WriteObject` / `BinaryReader::ReadObject`
  默认路径拒绝它进入长期格式。该 codec 只允许通过显式 `Transient` / `TestOnly` schema kind 使用；
  scene/save/prefab 公共格式不得把 runtime `EntityHandle` 作为稳定引用。
- `core::GenerationalIndex` / `core::GenerationalPool<T>` 是底层 runtime slot/generation primitive。
  它使用 1-based public index，`{0,0}` 为空值；pool 只负责 owner registry 内部的 slot 复用、stale
  检测和 generation exhaustion 报错，不替代现有 public handle 类型，不声明内部线程安全，不允许落盘。
  `GenerationalPool<T>` 要求 `T` 析构为 `noexcept`；`Acquire` 中 value move/emplace 失败时 pool
  状态保持不变，`Release` 在 free-list 记录成功前不会改变 slot/generation/live count。

## Handle Audit: Generational Pool Reuse

| Module | Existing handle | Invalid value | Owner registry | Can use primitive internally? | Public type migration default |
|---|---|---|---|---|---|
| ECS | `ecs::EntityHandle` | `{0,0}` | `ecs::World` / EnTT registry | 否；当前语义由 EnTT entity/version encoding 决定，pool 不应包住 EnTT public handle。 | No |
| Resource | `resource::ResourceHandle<T>` | `{0,0}` | `resource::ResourceRegistry` | 可作为未来内部 slot/generation 存储复用点；仍需保留类型校验、path index、refcount/load state。 | No |
| RHI | `rhi::*Handle` | `index == 0xFFFFFFFF` | `RHIDevice` backend registry | 部分 backend slot table 可借鉴 generation 规则，但 invalid encoding、retirement/fence 语义不同，不直接迁移 public handle。 | No |
| Jobs | `jobs::JobCounter` | `index == 0` | `jobs::JobSystem` | 否；slot 回收受 task completion、failure propagation、owner-thread wait/pump 约束，且已有 mutex/condition-variable lifecycle。 | No |

`GenerationalPool<T>` 的作用域是“底层 primitive”，不是“统一所有 handle 的薄 wrapper”。调用方仍必须通过
对应 owner registry 查询；不得拆解 index/generation 直接访问对象，也不得把 pool index/generation 写入
scene、resource、save、prefab 或任何长期格式。

## 计划目标

- 引入纯数据 `AssetRef<T>`：只包含 `AssetId`，作为长期可序列化资源引用。
- 保留或替换 `ResourceRef<T>` 为 runtime resolved reference：可包含 cached handle，但不直接作为持久格式核心。
- 将已落地的 `SceneEntityId` 扩展到 prefab、save delta 和跨场景引用的上层格式。
- 所有 persistent IDs 必须明确生成方、所有者、迁移策略和格式版本；runtime registries 只负责当前进程解析。

## 失效模型

| 类型 | 空值 | Stale 判定 | Owner |
|---|---|---|---|
| `Guid` / `AssetId` | `{0, 0}` | 不适用；缺失由 registry/database 报错 | 项目资产数据库或持久格式 |
| `EntityHandle` | `{0, 0}` | index 越界、generation 不匹配或 entity 已销毁 | `ecs::World` |
| `ResourceHandle<T>` | `{0, 0}` | index 越界、generation 不匹配、slot 空或类型不匹配 | `ResourceRegistry` |
| RHI handles | `index == 0xFFFFFFFF` | index 越界、generation 不匹配或 backend slot 已释放 | `RHIDevice` backend registry |
| `StringId` | `value == 0` | owner `StringInterner` 已 `Clear()`、销毁、或从未 intern；`Clear()` 后重建同文本会产生新 id；runtime key collision 返回显式错误 | `StringInterner` |
| `ResourceRef<T>` cache | null cached handle | cache stale 时重新 resolve 或返回显式错误 | `AssetRegistry` + `ResourceRegistry` |

Runtime handles 必须通过 owner registry 查询后使用。调用方不得通过字段拆解、保存 slot index 或推断 registry
布局来访问对象。

## 序列化边界

1. 长期持久格式只能保存 persistent IDs、纯数据字段、schema/format version 和校验信息。
2. `Guid` / `AssetId` 可以落盘，但必须属于有版本的 manifest、scene、resource 或 project database。
3. Runtime handles、`StringId`、borrowed pointers、backend-native handles、cached handles、record index 和 frame-local 地址不得落盘。
4. `ResourceRef<T>` v0 只允许保存 `assetId` 字段；`cachedHandle` 反序列化后必须为空并重新 resolve。
5. 场景层需要引用实体时，必须使用 `SceneEntityId` 或明确标注为当前进程临时映射；不得把
   `EntityHandle` 作为 scene/save/prefab 的 public persistent identity。
6. 若 legacy 或测试格式暂时写入 runtime handle，必须使用显式 `Transient` / `TestOnly` schema kind
   隔离在测试/临时输入中，不能进入项目文件或 shipping 数据。
7. 若长期格式需要保存用户可读标签或 lookup name，保存原始 string 或 stable GUID/ID；`StringId`
   只能在加载后由 owner interner 重建。

## 反捷径约束

- 不得用 path hash、filename hash、VFS path、record index、entity creation order、runtime handle 或测试映射生成稳定身份。
- 不得用 `StringId`、intern table index、runtime string hash 或 debug label hash 生成稳定身份。
- 不得把 imported-output ID 或 manifest slot 伪装成 project-stable asset identity。
- 不得把 RHI handle、Vulkan/SDL/native object 指针或 descriptor slot 写入持久格式。
- 不得通过 silent fallback 创建新 ID 来掩盖缺失资产、重复 ID 或版本不兼容；必须返回显式错误。

## 被依赖

- Resource pipeline docs - 资产数据库、import graph、cook/pack 必须遵守 `AssetId` 边界。
- Scene identity docs - `SceneEntityId` 与 runtime `EntityHandle` remap 必须遵守本文。
- Save/prefab/editor docs - 用户数据只能保存 persistent IDs 和版本化数据。
