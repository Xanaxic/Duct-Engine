---
id: scene
layer: 5
title: Scene World
status: v0
path: engine/scene/
group: runtime
cmake_targets: [duct_scene]
depends_on: [ecs, serialization, resource]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: implements
  versioned-persistent-format: implements
  components-pure-data: implements
---

# L5: Scene & World

## 职责

管理 3D 场景中的空间组织、Transform 层级、可见性剔除和 LOD。场景是 ECS 世界中的一组 Entity 及其空间关系的上层视图。

场景是"View"——不对 ECS 做额外包装，而是定义一组用于空间管理的 System 和 Component。

## 依赖

- `04-ecs.md` — 所有数据以 Component 形式存储，通过 System 驱动
- `02-core-foundation.md` — Math、Job System
- `14-serialization.md` — Scene v7 使用 TypeRegistry/BinaryWriter/BinaryReader 序列化 Transform、可选渲染组件与场景元数据；Scene 不拥有全局序列化格式演进策略
- `06-resource.md` — MeshRenderer 组件持有 Mesh/Material 的 `resource::Ref<T>`；Scene 不负责资源加载、GPU 上传或资源序列化
- `identity-handles.md` — 区分 runtime `EntityHandle`、`ResourceHandle<T>` 与可落盘 persistent ID
- `scene-identity-prefab.md` — 已落地的 `SceneEntityId` foundation，以及 planned Prefab、override 和 save-delta 身份边界

> **Scene 不依赖任何渲染模块。** Scene 负责空间管理、可见性判定、LOD 选择，以及定义渲染输入所需的纯数据 Component（如 MeshRenderer）。渲染执行仍由 Scene Renderer（L5, `03c-rendering-scene.md`）通过 ECS Query 读取。

`scene_visibility.h` 的 `IsMeshVisible` 统一组合 `MeshRenderer::visible` 与按视图借用的隐藏
`SceneEntityId` 集合，不拥有会话状态、不写组件。候选收集、SceneRenderer 和 ViewportPicker
共用此判定；锁定仅影响拾取，由 ViewportPicker 额外过滤，不参与渲染可见性。

---

## 当前事实与计划身份边界

| 范围 | 当前事实 | 计划合约 |
|------|---------|----------|
| Runtime entity | 使用 `ecs::EntityHandle` 访问当前 `ecs::World` 中的实体。 | 仍只作为 runtime handle，不可作为持久身份。 |
| Serializer | v7 写入场景级 baked Lightmap AssetId、`SceneEntityId` table + 自描述 component record 流；父子关系以 `SceneEntityId` 重建；可持久化组件为 Transform、MeshRenderer、DirectionalLight、PointLight、SpotLight、EnvironmentComponent、ReflectionProbe、IrradianceVolume（显式分类表登记，有实例才有记录，无占位行）。当前 build 不认识的组件无损直通：保留 opaque payload，加载成功并逐条进入 `LoadReport`，保存时原样写回。仓库没有历史 record-order scene 资产集，runtime 不维护旧布局兼容分支（无 v5 reader）。 | 后续 prefab/save-delta/cross-scene 引用继续基于 persistent id，不回退到 record index。 |
| Scene entity identity | 已实现 `SceneEntityId` + `SceneId` 纯数据 Component；`scene::World` 维护 `SceneEntityId <-> EntityHandle` runtime remap。 | Prefab instance ID、override path、cross-scene reference、save-delta identity 仍 planned。 |
| Resource references | `resource::Ref<T>` 可落盘部分仅为 `AssetId`；`cachedHandle` 反序列化后必须重新 resolve。 | 长期可考虑纯 `AssetRef<T>` 与 runtime resolved ref 分离。 |
| Name/Tag | Name/Tag 是 lookup/editor metadata。 | 不得用作 persistent scene identity 或 prefab override path。 |
| Prefab | 尚无 prefab asset、instance、variant、nested prefab 或 override path 格式。 | 以 `scene-identity-prefab.md` 为准。 |

Scene v7 的序列化能力保证 Transform、MeshRenderer、三类灯光、EnvironmentComponent、
ReflectionProbe 和 IrradianceVolume 数据与 `SceneEntityId`
稳定保存/加载，且未知组件按"显式记录、显式呈现、原样保真"直通（`LoadReport` + `scene::World`
unknown store；Inspector 仅以 identity status 字符串标示）。它不保证 record order、runtime
`EntityHandle`、Name、Tag 或 hierarchy path 在编辑器会话、
存档、Prefab override、跨场景引用中稳定。

PointLight / SpotLight 的位置和朝向来自 Transform，组件只存开关、线性 RGB、坎德拉和米制范围；
Spot 另存两个弧度半角。重开原样保留可解码的无效字段；渲染有效性不作为文件读写门槛。
对象快照与 Play 克隆保留组件字段和既有的实体身份规则。

MeshRenderer 组件 schema 3 持久化 `mobility`，Inspector 在 Transform 段末用 `Static / Movable` 分段编辑。
运行时和编辑器都读取 schema 1/2 并保留默认 `Movable`；保存写 schema 3，场景外层写 v7。

**场景级 Lightmap 引用**：`.ductscene` v7 的小端固定头为
`SCN0:u32 | version:u32 | entityCount:u32 | bakedLightmapAssetId:(hi:u64, lo:u64)`（28 B）。
其后依次为身份表、元数据包络、组件记录，与 v6 相同。`Load` 和 `LoadForEditing` 也接受
12 B 固定头的 v6，将该引用置空。引用保存 `AssetId`，不是组件、Atlas 字节或运行时句柄。
读场景只恢复引用，不加载资源，也不挂载 Lightmap。

**持久化分类与未知组件直通**：`Serializer` 的可持久化集合由
`duct_scene` 内 `scene_component_persistence` 的显式分类表登记（Persistable / Forbidden），
不再靠"serializer 没有 include 某个组件头"隐含决定。Save 对 TypeRegistry 中每个已反射组件
要求分类（未分类即 Err），对 Forbidden 类型（如 `CameraComponent`）扫实体并拒绝落盘。
Load 遇到当前 build 不认识的 typeHash，或不在组件明确支持范围内的 schemaVersion 时，
payload 按原样进入 ECS World 单例
`UnknownComponentStore`（随 World move 一起换场景）。同一 `(SceneEntityId, typeHash)`
在文件中最多一次（schemaVersion 不参与唯一性）；当前 typed 实例与同 typeHash 的 unknown
并存时 Save `Err`。`LoadReport` 仍按 `(typeHash, schemaVersion)` 聚合，Save 原样写回。
`scene::World::DestroyEntity` 在销毁子树时同步清除对应 unknown 记录。store 含不在 live
save set 的 `SceneEntityId` 时 Save `Err`。

### CV-6 会话快照与删除原语

`scene::World::InitializeSnapshotCodecs()` 是显式、可失败且幂等的会话初始化步骤；它只登记
Scene-owned 默认 codec。Camera codec 由 `duct_camera` 的
`RegisterSceneSnapshot(scene::World&)` 从上层会话调用，`duct_scene` 不反向依赖 camera。
codec registry 使用现有 `ComponentTypeIdOf<T>()` 身份域，并提供只读 diagnostic name 查询；不同
diagnostic name 的同类型冲突会显式失败；同名但不同实现无法通过当前诊断身份区分，这是当前限制。

`CaptureSubtree` 是 const 读取；它与 `RestoreSubtree` 是会话内 undo 原语，不是 Scene v7 文件格式：Capture
fail-closed 校验完整 hierarchy，保存已登记组件、unknown payload、persistent ID、Name/Tag、
parent 与 sibling order；Restore 先做无 mutation preflight，再提交并在意外失败时恢复
entity count、SceneId/Tag index、unknown store、hierarchy 与 dirty queue。ResourceRef 只保留
assetId，cached handle 清空；view-local renderer culling results and SceneCameraView/
SceneViewport singleton 不进入实体快照。

`CloneTo` 将完整场景复制到空目标世界：先校验源 hierarchy 并捕获所有根，再继承默认及扩展
codec 注册信息，保留 SceneEntityId、兄弟顺序、组件和 unknown payload。
所有根共用一次恢复事务：源世界完整校验一次，目标索引/层级/dirty queue 只保存一次，
整批恢复后完整校验一次；失败回滚全部根。公开单子树入口仍保留自己的校验与回滚合同。
组件里的资源 handle 不复制，资源仍按 AssetId 解析。整场克隆成功后复制 baked Lightmap AssetId，
并共享已挂载的运行时 `LightmapSet`；源为空时清除对应的目标状态。任一实体缺持久 ID、组件缺 codec 或恢复失败
均返回 Err；源世界不变，失败目标不残留已恢复实体，调用 owner 不发布失败会话。顶层根没有独立
有序列表；Scene 不增加该状态。运行所需单例由 Application owner 装配，不属于实体快照。

`RestoreSubtreeWithIds` 与原 ID 的 `RestoreSubtree` 共用 PreflightRestore / ApplyRestore /
Rollback。调用方提供覆盖快照的旧→新 ID 映射及逐实体 Tag 保留决定，根以指定 parent 追加，
可覆盖根 local Transform 与名称；内部 parent 和 unknown payload 的 owner ID 使用同一映射。
快照内部父子组只按快照检查完整、唯一的 sibling index，不读取目标世界同 ID 实体的当前子数量。
新 ID 放置的根父级与位置由 placement 决定，不校验根的旧外部父级或旧 sibling index。
原 ID 恢复使用恒等映射，保留原 Tag 与 sibling index 合同；只有此路径预检外部父级是否存在、
原兄弟序号是否可插入。两条入口仍共用完整快照校验、身份冲突检查和失败回滚。新 ID 的工厂只在目标场景和本批
尚未占用 Tag 时决定保留，Redo 复现同一决定；恢复入口不重算占用策略，Tag 冲突仍预检报错，
提交失败恢复原世界。`SubtreeSnapshot::EntityMetadata` 导出身份、名称与 Tag 元数据，不增加快照复制能力。
Duplicate / Paste 工厂从快照读取根名称：在目标场景及本批名称中空闲则保留，冲突才编号；
仅冲突时去掉末尾 `.NNN`（恰好三位数字），从 `.001` 起取最小空闲编号，超过 999 继续 `.1000`。
无名根及子级名称不变，命令创建时固定名称，Redo 不重算。
Paste 工厂把全部根放到顶层，以复制时世界矩阵（可选整体世界平移后）相对 identity
分解成 rootTransform，保持旋转、缩放与根间相对位置；原位粘贴保持复制时世界位置。

`DestroyEntity` 在修改前拒绝 invalid child、duplicate/cycle、SceneId/index
不一致及 Parent/Children 不一致；成功路径通过 ECS 批量销毁并同步清理 Scene index、tag、
unknown store 与 dirty queue，禁止半删状态。

## 核心设计原则

| 原则 | 说明 |
|------|------|
| **Scene 是 View，不是 World 封装** | Scene 不包装 ECS World，而是定义一组用于空间管理的 System 和 Component。所有数据仍在 ECS 中 |
| **数据驱动可见性** | 可见性结果写入 ECS Component，渲染层通过 Query 读取，无中间 CPU 列表拷贝或 GPU Buffer 传递 |
| **不依赖渲染模块** | Scene 判定可见性、选择 LOD、管理空间索引，但不执行任何渲染操作。渲染数据通过 ECS 反向查询 |
| **持久身份与 runtime handle 分离** | Scene 内部可使用 `ecs::EntityHandle`，但 scene/save/prefab/editor 持久引用必须使用 `SceneEntityId` 等 persistent ID |
| **统一空间查询入口** | 所有模块（物理、AI、音频、脚本）通过 Scene 门面进行空间查询，内部委托到对应子系统，调用方无需知道查询由谁处理 |
| **Component 纯数据** | Scene 定义的 Component 不含任何逻辑，所有行为在 System 中执行 |
| **松散八叉树** | 扩大节点包围盒减少物体跨节点概率；线性存储（Morton Code 排序）优化 Cache 局部性 |
| **可变帧率友好** | 可见性判定和 LOD 选择基于距离阈值 + 迟滞，避免帧率波动导致的 LOD 振荡 |

---

## 模块划分

### 1. Transform 层级系统

维护 Entity 的局部变换到世界变换的计算，包括脏标记传播、父子层级链求解、循环引用检测。详见下方 `ComputeWorldTransforms` System。

### 2. 空间索引（Loose Octree）

将场景中所有带有空间边界的 Entity 组织到松散八叉树中，支持 Frustum Culling、Sphere/Box Overlap、最近邻查询。每帧重建以支持动态物体。

### 3. LOD 管理器

根据距离、屏幕占比或感知模型为每个可见 Entity 选择 LOD 级别。支持 dithered LOD 过渡、Group LOD、LOD bias（性能/质量滑块）。

### 4. 场景流式加载

大型开放世界按空间 Sector 动态加载/卸载。Scene 模块提供 SceneSection Component 和空间查询接口；实际的流式状态机由 ECS 模块驱动。

### 5. 世界组合系统

将多个子关卡（Sub-Level）组合为单一世界。管理 Level Origin Shifting（浮点原点重定位）、Scene Layer（编辑层/加载层/渲染层）以及层对可见性和流式加载的影响。

### 6. 场景图工具

提供场景层级遍历（深度优先/广度优先）、子树包围盒计算、按名称/路径查找 Entity 等工具函数。

---

## Component 定义

### Transform

```
Component Transform:
  position: float3
  rotation: quat
  scale: float3 (默认 1,1,1)
```

### LocalToWorld（计算缓存）

```
Component LocalToWorld:
  matrix: float4x4
  rotation: Quat // 父级 rotation × 本地 rotation，不含 scale/shear

// scene::World 创建的 runtime entity 默认带有该组件。
// 由 System "ComputeWorldTransforms" 写入；系统执行期不结构性 add/remove 该组件。
```

### MeshRenderer

```
Component MeshRenderer:
  meshRef: resource::Ref<MeshResource>
  materials: resource::Ref<MaterialResource>[]  // index is SubMesh.materialSlot
  visible: bool = true

// Null mesh ref 会被 Scene Renderer 跳过。材质列表为空、槽内 null、或槽位超出 materials 是硬错误。
// Serializer 只保存 resource::Ref 的 AssetId；cached ResourceHandle 是 runtime cache，反序列化后必须重新 resolve。
// Serializer v7 对存在该组件的实体写一条自描述 record；无组件的实体不写占位行。
```

### DirectionalLight

```
Component DirectionalLight:
  color: float3 = (1, 1, 1)
  intensity: float = 1
  ambientStrength: float = 0.03
  castsShadow: bool = false
  shadowDepthBias: float = 1.0 // texel
  shadowNormalOffset: float = 1.0 // texel
  shadowDistance: float = 100.0 // metres; positive

// 纯数据 Component。方向唯一来自 Transform：local +Z 为光线传播方向。
// Scene Renderer 读取 LocalToWorld.rotation，旋转 -Z 得到 toward-light 方向；缩放和平移不参与。
// 光照校验、归一化和 renderer singleton 输出由 Scene Renderer 负责。
// Serializer v7 对存在该组件的实体写一条自描述 record；无组件的实体不写占位行。
```

### Environment

```
Component EnvironmentComponent:
  environment: resource::Ref<EnvironmentResource>
  isActive: bool = true

// 纯数据 Component。Scene 只保存当前 active environment 的资源引用输入；
// 多 active environment、空 resource::Ref 和 GPU 绑定错误由 Scene Renderer 显式诊断。
// Serializer v7 对存在该组件的实体写一条自描述 record；无组件的实体不写占位行。
```

### Irradiance Volume

`IrradianceVolume` is pure data: author spacing (default 2 m, range 0.25–8 m) and a
bake-owned `Ref<IrradianceVolumeResource>`. `ComputeIrradianceGrid` uses LocalToWorld translation
and column lengths for an axis-aligned box, matching reflection-probe volume semantics; rotation
does not orient the box. Each axis includes both ends with `max(2, ceil(extent/spacing)+1)` probes.
Actual spacing fills the box, and Dmax is 1.5 times the actual three-axis cell diagonal.
Resource validation limits the total to 32768, while grid construction can retain an over-limit
total for display. Editor creation/Bake/Inspector and GPU consumption are not yet connected.
Scene v7 persists spacing and the baked AssetId; snapshot restore and Play cloning clear its
runtime cached handle, as for ReflectionProbe. Scene owns no bake jobs or resource loading.

### Hierarchy

```
Component Parent:
  entity: Entity  // runtime 父 EntityHandle；scene 文件保存 parent SceneEntityId，不保存 runtime handle 或 record index

Component Children:
  entities: Entity[]  // runtime 子 EntityHandle 列表；不落盘为持久身份
```

`Children.entities` 的顺序是当前运行时会话内的显式 sibling order。`scene::World::SetParent`
保持 append 语义；`SetParentAt(child, parent, siblingIndex)` 在移除 child 后的目标列表中
按指定序位插入，并在任何结构修改前完成实体、循环、dirty queue、双向层级一致性与索引范围
校验。Editor undo/redo 通过该 owner 原语恢复会话内顺序，不得直接改写 `Parent` / `Children`。
Serializer v7 只按持久 parent ID 重建层级，不承诺 sibling order 跨 save/load 稳定。

`World::EntityHierarchyRevision()` 供实体列表投影判断是否需要刷新。创建、删除、改名、
重排和替换场景会使代次变化；普通变换更新不影响该代次。跨场景缓存还应区分 World 实例。

**脏标记**：当 `LocalTransform` 被修改时，设置 `TransformDirty.value = true`。
`TransformDirty` 是稳定运行时状态组件，不通过 add/remove 表示每帧 dirty 状态。
`scene::World` 同步维护 runtime-only `TransformDirtyQueue`（vector + sparse set 去重），
使 `ComputeWorldTransforms` 能按本帧实际 dirty entity 集合处理，而不是每帧全量扫描
所有带 `TransformDirty` 的实体。`scene::World` 构造期安装该 queue；公有 dirty API 只消费
已装配 queue，不做缺失兜底。`ValidateTransformDirtyTarget()` 暴露同一组前置检查，供上层编辑命令
在修改 `Transform` 前预检；它不创建组件或 queue，也不标 dirty。`ComputeWorldTransforms` 要求该 queue singleton 已装配；
缺失时视为 scene runtime mis-wire，记录错误并在 debug/development 触发断言。
`ComputeWorldTransforms` 只处理 `value == true` 的子树，并在计算后写回 `false`。

**编辑入口约束**：Editor / gizmo / inspector 等上层工具不得直接修改 `Transform` 后只手动写
`TransformDirty.value = true`。所有 transform editing 必须走
`scene::World::MarkTransformDirty(EntityHandle entity)` 或
`scene::World::SetTransform(EntityHandle entity, Transform value)`，由入口同时更新 `Transform` 状态和
dirty queue。

### Tag

```
Component Tag:
  tag: string          // 唯一标签名（如 "Player", "MainCamera", "BossSpawn"）

// 每个 Entity 最多一个 Tag。Tag 查询通过 Scene Query 的哈希索引加速
```

**Tag 与 Name 的区别**：
- `Tag`：全局唯一的标识标签，用于代码中查找特定 Entity（如 "Player", "MainCamera"）。应类似 enum 值，数量有限
- `Name`：显示名称，可重复，用于场景层级面板和脚本引用。可以有重名
- 两者都不是 `SceneEntityId`，不能作为 Prefab override、save delta 或跨场景引用的持久主键

### CollisionLayer

```
Component CollisionLayer:
  layerMask: uint32    // Entity 所属的碰撞层（bitmask，一个 Entity 可属于多个层）

// 预定义层（低 16 位为引擎保留，高 16 位为用户自定义层）
// CollisionLayer::Default    = 1 << 0   // 默认层
// CollisionLayer::Player     = 1 << 1
// CollisionLayer::Enemy      = 1 << 2
// CollisionLayer::Terrain    = 1 << 3
// CollisionLayer::Projectile = 1 << 4
// CollisionLayer::Trigger    = 1 << 5
// CollisionLayer::UI         = 1 << 6
// CollisionLayer::Editor     = 1 << 7
```

### SceneLayer

```
Component SceneLayer:
  editLayer: uint8      // 编辑层（仅在编辑器中可见/可编辑）
  loadLayer: uint8      // 加载层（控制流式加载分组）
  renderLayer: uint8    // 渲染层（控制可见性/后处理分组）

// 层值范围：0-31
// 编辑层：编辑器隔离工具使用，运行时忽略
// 加载层：同一 loadLayer 的 Entity 作为一个 Sector 批量加载/卸载
// 渲染层：Camera 的 cullingMask 按 renderLayer 过滤
```

### SceneSection（流式加载）

```
Component SceneSection:
  region: AABB           // 区域包围盒
  loadDistance: float    // 加载距离
  unloadDistance: float  // 卸载距离（比 loadDistance 大，防抖动）
  priority: uint8        // 加载优先级（0=最高, 255=最低）
  state: Unloaded | Loading | Loaded | Unloading
  sectorID: uint32       // 唯一 Sector 标识
```

### SceneVariant

```
Component SceneVariant:
  variantGroup: uint32           // Variant 组 ID（如 TimeOfDay=1, Weather=2, Destruction=3）
  variantState: uint32           // 当前激活的变体状态（如 Day=0, Night=1, Rain=2）
  variantDataHash: uint64        // 对应变体数据的哈希（用于验证数据一致性）
  fallbackVariant: uint32        // 数据缺失时的回退变体

// Variant 不修改 Entity 的结构——只替换 Mesh/Material/Texture 等资源引用
// 由 System "SceneVariantSystem" 根据全局变体状态批量切换
```

### LODSelection

```
Component SelectedLOD:
  lodIndex: int              // 当前选中的 LOD 级别
  screenSize: float          // 屏幕占比（用于混合策略）

// 由 System "LODSelection" 写入
```

### VisibilityState

> 当前代码尚未实现 Scene-owned `VisibilityState` / `CullObjects` / `SelectedLOD` 管线。
> 当前视锥剔除由 `duct_scene_renderer` 的 `CullingSystem` 返回 owning `ViewCullingResult`，
> 由 `RenderSceneSource` 发布进 `RenderSceneFrame`。这不是 Scene 持久可见性 contract，也不参与序列化。

```
Component VisibilityState:
  visibility: Visible | Culled | ShadowCaster
  lodIndex: int                    // 当前选中的 LOD 级别
  distanceToCamera: float          // 到相机的距离
  lastVisibleFrame: uint64         // 最后可见的帧号（用于超时剔除）

// 由 System "CullObjects" 写入，Scene Renderer 通过 ECS Query 读取
```

### 空间索引

```
Component SpatialEntry:
  octreeNode: OctreeNode*

// 由 System "UpdateSpatialStructures" 维护
```

---

## System 设计

### ComputeWorldTransforms

```
Stage: PostUpdate
Before: UpdateSpatialStructures, CullObjects

依赖:
  Reads: Transform, Parent, Children
  Writes: LocalToWorld, TransformDirty.value (清为 false), TransformDirtyQueue (消费并清空)

逻辑:
  1. 从 `TransformDirtyQueue` 收集本帧 dirty Entity；没有队列是装配错误。
  2. 对每个 `TransformDirty.value == true` 的 Entity：
     a. 从 LocalTransform 计算 localMatrix
     b. 如果有 Parent：localMatrix = parent.LocalToWorld * localMatrix
     c. 写入 LocalToWorld
     d. 递归更新所有 Children
```

**循环引用检测**：在递归更新 Children 时维护一个 `visited` 集合。若检测到实体已在该集合中，说明存在循环引用，记录 `DUCT_LOG_ERROR` 并跳过该分支，防止无限递归。

**层级深度限制**：最大支持 256 层嵌套。超过上限的 Entity 记录警告，其 LocalToWorld 使用 Identity。

### UpdateSpatialStructures

```
Stage: PostUpdate
After: ComputeWorldTransforms

逻辑:
  1. 清空 Octree
  2. 遍历所有有 SpatialEntry 的 Entity
  3. 按 LocalToWorld 计算 AABB
  4. 插入 Octree
```

**超出 Octree 边界的物体**：若 Entity 的 AABB 部分或完全超出 Octree 根节点范围，将其放入一个专门的 `OutOfBoundsList`。这些物体不会参与 Frustum Culling 的层次遍历优化，但仍可通过线性扫描进行可见性判定。渲染层可选择始终渲染超出边界的物体（如天空盒），或始终剔除它们。

### CullObjects

```
Stage: PreRender
After: UpdateSpatialStructures

依赖:
  Reads: Camera (ViewMatrix, ProjMatrix), LocalToWorld, MeshRenderer
  Writes: VisibilityState

  逻辑:
  1. 从 Camera 提取 Frustum（6 平面）
  2. 遍历 Octree：
     a. 节点完全在 Frustum 外 → 跳过
     b. 节点被 Frustum 包含 → 内部所有 Entity 可见
     c. 部分包含 → 递归子节点
  3. 可见 Entity 设置 VisibilityState = Visible

  数据通道:
  - 可见性数据通过 ECS Component（VisibilityState + SelectedLOD）传递
  - Scene Renderer 通过 ECS Query 读取，无需中间 CPU 列表或 GPU Buffer
  - Query<Read<LocalToWorld>, Read<MeshRenderer>, Read<VisibilityState>, Read<SelectedLOD>>
```

### LODSelection

```
Stage: PreRender
After: CullObjects

逻辑:
  1. 对可见 Entity：
     a. 计算与相机的距离
     b. 根据距离选择 LOD 级别
     c. 写入 SelectedLOD Component
```

### SceneVariantSystem

```
Stage: PreUpdate
Before: ComputeWorldTransforms

依赖:
  Reads: SceneVariant, GlobalVariantState (CVar 或全局单例)
  Writes: MeshRenderer (替换资源引用)

逻辑:
  1. 检查全局变体状态是否发生变化（TimeOfDay 切换、天气变化等）
  2. 若变化，遍历所有带 SceneVariant 的 Entity：
     a. 匹配 variantGroup 和 variantState
     b. 从 VariantDataStore 查找对应资源引用
     c. 更新 MeshRenderer 的 mesh/material 引用为变体版本
     d. 若变体数据不存在，使用 fallbackVariant 或默认资源
  3. 变体切换操作是批量替换资源引用，不创建/销毁 Entity
```

---

## Scene Update Ordering（帧内执行顺序）

Scene 相关系统在完整帧循环中的执行顺序和同步点如下：

```
帧循环:

[PreUpdate Stage]
  1. SceneVariantSystem        // 处理变体切换（资源引用替换）
  2. (Physics PreStep)         // 物理预步进（读取上一帧 Transform）

[Update Stage]
  3. Gameplay Systems          // 游戏逻辑修改 Transform
  4. Animation System          // 骨骼动画更新
  5. (Physics Step)            // 物理模拟 → 写入 Transform

[PostUpdate Stage]
  6. ComputeWorldTransforms    // 脏标记传播 → 计算所有 LocalToWorld
  7. UpdateSpatialStructures   // 重建 Octree（消耗 ~0.3ms @ 10K entities）
  8. SceneStreaming            // ECS 模块驱动：检查 Sector 距离，触发加载/卸载

[PreRender Stage]
  9. CullObjects               // Frustum Culling → 写入 VisibilityState
  10. LODSelection             // LOD 选择 → 写入 SelectedLOD
  11. (Render Submit)          // Scene Renderer 读取 VisibilityState + SelectedLOD
```

**关键同步点**：
- **Physics → Transform**：物理模拟在 Update Stage 写入 Transform（物理驱动的 Entity），然后 ComputeWorldTransforms 统一计算所有世界矩阵
- **Transform → Spatial Index**：Octree 必须在 ComputeWorldTransforms 之后重建，因为物体位置可能已改变
- **Spatial Index → Culling**：Frustum Culling 依赖最新的 Octree 结构
- **Culling → LOD**：LOD 选择仅对可见 Entity 进行，节省计算
- **LOD → Render**：Scene Renderer 在所有 Scene System 完成后读取结果

**帧预算参考**（目标 60fps = 16.67ms/帧，Scene 模块预算 ~2ms）：
| System | 预算 | 说明 |
|--------|------|------|
| ComputeWorldTransforms | 0.5ms | 10K entities, 通常只有 5-10% 有脏标记 |
| UpdateSpatialStructures | 0.5ms | 10K entities 全量重建；可优化为增量更新 |
| CullObjects | 0.4ms | Octree 遍历 + Frustum 测试 |
| LODSelection | 0.2ms | 仅对可见集（通常 500-2000 entities） |
| SceneVariantSystem | 0.1ms | 仅在变体切换时运行；空转时跳过 |

---

## 空间划分：Linear Octree

### 数据结构

**松散八叉树（Loose Octree）**：每个节点包围盒扩大为 2 倍，减少物体跨节点的概率。

```
Octree 参数:
  rootSize: 4096 (世界大小)
  maxDepth: 8
  nodeCapacity: 16 (每节点最多物体数)
```

**节点**：
```
OctreeNode:
  center: float3
  size: float (松散半径 = 实际半径 × 2)
  entities: Entity[] (最多 nodeCapacity 个)
  children: OctreeNode[8]? (超过 nodeCapacity 后细分)
```

### 为什么用 Linear Octree

- 节点存储在线性数组中（按 Morton Code 排序）
- 比指针 Octree 更 Cache 友好
- 减少指针追踪开销

### 操作复杂度

| 操作 | 复杂度 |
|------|--------|
| 插入 Entity | O(log n) ~ O(depth) |
| 移除 Entity | O(log n) |
| Frustum 查询 | O(log n + k)（k = 结果数） |
| 最近邻查询 | O(log n) |

### World Bounds（世界边界处理）

**问题**：Octree 有固定的世界尺寸（rootSize），但场景中可能存在超出该范围的物体（如天空盒、无限远的光源、世界组合后的远端子关卡）。

**处理策略**：

```
WorldBoundsManager:
  rootAABB: AABB               // Octree 覆盖的范围
  outOfBoundsEntities: Entity[] // 超出范围的实体列表

  分类规则:
    - 完全在 rootAABB 内 → 插入 Octree
    - 部分在 rootAABB 内 → 插入 Octree（松散节点仍可能包含）
    - 完全在 rootAABB 外 → 加入 OutOfBoundsList
```

**OutOfBoundsList 的可见性处理**：
- 默认策略：`AlwaysVisible` — 超出边界的物体始终渲染（适合天空盒、方向光）
- 可选策略：`AlwaysCulled` — 始终剔除（适合被移出世界的废弃物体）
- 可配置策略：每个 OutOfBounds Entity 可通过 `OutOfBoundsPolicy` Component 单独设置行为

**Clustering（空间聚类）**：对于超大世界的渲染优化，可将 Octree 叶子节点中的 Entity 按空间邻近性和材质相似性分组为 Cluster。每个 Cluster 作为 GPU Culling 的最小单元：

```
Cluster:
  entities: Entity[]           // 聚类内的实体
  clusterAABB: AABB            // 聚类的包围盒
  materialHash: uint64         // 材质分组键（用于合批）
  lodLevel: uint8              // 当前 LOD（Group LOD 下整个 Cluster 共享）

Cluster 构建:
  1. Octree 叶子节点内，将相同材质的静态 Entity 分组
  2. 每个 Cluster 最多 64 个 Entity（控制 GPU culling 粒度）
  3. 动态 Entity 不参与 Cluster（独立 culling）
  4. Cluster 在加载时构建，运行时不变（静态场景）
```

---

## LOD 系统

### LOD 级别定义

```
MeshLOD:
  levels: LODLevel[]

LODLevel:
  distance: float          // 距离阈值
  mesh: MeshHandle         // 不同精度的 mesh
  screenSize: float        // 屏幕占比阈值（百分比）
```

### 选择策略

| 策略 | 适用场景 |
|------|---------|
| Distance-based | 简单，适用大多数物体 |
| Screen-size-based | 更精确，适应不同 FOV |
| 混合 | 距离 × 屏幕占比 |

### LOD 过渡（Dithered LOD Transition）

LOD 级别切换时，直接替换 Mesh 会产生视觉跳变（pop-in/pop-out）。使用 Dithered Transition 实现平滑过渡：

```
DitheredLOD:
  transitionDuration: float = 0.5   // 过渡时间（秒）
  ditherPattern: Bayer8x8           // 8×8 Bayer 矩阵

  过渡逻辑:
    1. 检测到 LOD 级别即将切换时（距离进入过渡带），不立即替换
    2. 过渡期内，同时保留当前 LOD 和下一个 LOD 的 mesh
    3. 使用屏幕空间抖动（Bayer dither）混合两个 LOD：
       - 像素 (x, y) 的 dither = Bayer[x % 8][y % 8] / 64.0
       - transitionFactor = elapsedTime / transitionDuration
       - 若 dither < transitionFactor → 渲染新 LOD
       - 否则 → 渲染旧 LOD
    4. 过渡完成后，释放旧 LOD mesh 引用
```

**过渡带**：在距离阈值附近设置 ±15% 的过渡带，避免在阈值边界频繁切换（迟滞效应）。

### Group LOD

一组相关的物体（如整栋建筑、整片森林）共享同一个 LOD 级别，保证视觉一致性：

```
Component GroupLOD:
  groupID: uint32          // LOD 组标识
  groupCenter: float3      // 组的评估中心（通常为组的包围盒中心）

Group LOD 逻辑:
  1. 同一 groupID 的所有 Entity 以 groupCenter 为参考点计算距离
  2. 整个组选择相同的 LOD 级别
  3. 组内所有 Entity 同时进行 LOD 过渡
  4. 用途：
     - 建筑群：避免一栋楼的窗户和墙体使用不同 LOD
     - 森林：避免相邻树木的 LOD 不一致
     - 城市街区：整块区域的建筑同时切换 LOD
```

### LOD Bias（性能/质量调节）

允许玩家在"性能模式"和"质量模式"之间调节 LOD 切换距离：

```
LODBias:
  bias: float = 1.0        // 1.0 = 默认, <1.0 = 偏向质量（更晚降 LOD）, >1.0 = 偏向性能（更早降 LOD）

  实际切换距离 = 原始阈值 * bias

  预设:
    Performance: bias = 1.5    // LOD 切换提前 50%（更激进地降 LOD）
    Balanced:     bias = 1.0   // 默认
    Quality:      bias = 0.7   // LOD 切换延迟 30%（保持高精度更远）
    Cinematic:    bias = 0.4   // 几乎不降 LOD（用于过场动画）

  实现: bias 值存储为 CVar（config.lod_bias），运行时实时生效，无需重建任何结构
```

### 感知 LOD（Perceptual-Based LOD）

除距离外，引入人类视觉感知模型来决策 LOD 切换：

```
PerceptualLOD 因子:
  screenCoverage: float        // 物体在屏幕上的覆盖率 (%)
  contrastSensitivity: float   // 对比敏感度（高对比区域需要更高精度）
  motionVelocity: float        // 屏幕空间运动速度（快速运动的物体不需要高 LOD）
  foveationFactor: float       // 注视区域因子（预留 VR 眼动追踪）

  综合决策:
    priority = screenCoverage * contrastWeight + (1 - motionVelocity/maxVel) * motionWeight
    // priority 越高 → 越需要高 LOD
    // Phase 0 实现 screenCoverage + motionVelocity；VR foveation 为后续扩展
```

---

## Scene Variants（场景变体）

### 概念

Scene Variants 允许同一 Entity 在不同场景状态下呈现不同的视觉外观，而无需创建/销毁 Entity。典型的变体维度包括：

| 变体维度 | 示例状态 | 变化内容 |
|----------|----------|----------|
| **Time of Day** | Day, Dusk, Night, Dawn | 天空材质、光照参数、窗户发光强度 |
| **Weather** | Clear, Rain, Snow, Fog | 地面材质（干燥/湿润/积雪）、粒子效果开关 |
| **Season** | Spring, Summer, Autumn, Winter | 植被 Mesh、地形纹理混合权重 |
| **Destruction** | Intact, Damaged, Destroyed | 建筑 Mesh、碰撞体形状 |
| **Gameplay State** | Normal, Alert, Combat | 灯光颜色（蓝→红）、警报装置动画 |

### Variant 数据存储

```
VariantDataStore（每个 Entity 的变体数据）:
  variants: Map<(variantGroup, variantState), VariantData>

  VariantData:
    meshOverride: MeshHandle?          // 替换的 Mesh
    materialOverrides: MaterialHandle[] // 替换的材质列表
    textureOverrides: Map<string, TextureHandle>  // 指定纹理槽的替换
    enabledComponents: ComponentMask   // 哪些 Component 在此变体下激活
    transformOffset: Transform?        // 位置/旋转/缩放的微调
```

**存储策略**：
- Variant 数据存储在 ECS 之外的 `VariantDataStore` 中（避免 ECS Archetype 膨胀）
- 变体切换时，由 `SceneVariantSystem` 批量更新 Entity 的资源引用
- 变体数据与 Sector 数据一起序列化/反序列化

### 全局变体状态

```
GlobalVariantState（引擎全局单例，通过 CVar 控制）:
  timeOfDay: uint32      // 0=Day, 1=Dusk, 2=Night, 3=Dawn
  weather: uint32        // 0=Clear, 1=Rain, 2=Snow, 3=Fog
  season: uint32         // 0=Spring, 1=Summer, 2=Autumn, 3=Winter

  SetVariant(group: VariantGroup, state: uint32) → void
  GetVariant(group: VariantGroup) → uint32

// 通过 CVar 绑定，支持控制台切换：variant.time_of_day 2
// 编辑器提供 Variant Preview 面板实时预览不同变体组合
```

**变体切换流程**：
1. 全局变体状态变更（如 CVar `variant.weather` 从 0→1）
2. `SceneVariantSystem` 检测到变更，在下一帧 `PreUpdate` 阶段处理
3. 遍历所有带 `SceneVariant` Component 且 `variantGroup == Weather` 的 Entity
4. 从 `VariantDataStore` 查找对应 `variantState` 的数据
5. 批量更新资源引用（mesh, material, texture）
6. 发送 `SceneVariantChanged` 事件（供脚本和特效系统监听）

---

## 场景流式加载

大型场景分区域动态加载/卸载：

> **SceneSection 是 ECS World Streaming 的输入：** ECS 读取 SceneSection 的 AABB 和 LOD 信息来决定流式加载策略。Scene 本身不管理 Sector 的生命周期——Sector 的状态机（Loaded/Active/Dormant/Unloaded）、实体创建/销毁、加载优先级队列均由 ECS 模块统一管理。详见 `04-ecs.md` 的 "World Streaming 所有权" 章节。

```
Component SceneSection:
  region: AABB           // 区域包围盒
  loadDistance: float    // 加载距离
  unloadDistance: float  // 卸载距离（比 loadDistance 大，防抖动）
  state: Unloaded | Loading | Loaded | Unloading
```

**System "SceneStreaming"（由 ECS 模块拥有，Scene 不包含此 System）**：
1. 遍历所有 SceneSection（从 ECS Query 读取）
2. 计算与相机距离
3. 距离 < loadDistance → 触发加载
4. 距离 > unloadDistance → 触发卸载

> **注意**：`SceneStreaming` System 是 ECS 模块的 `WorldStreamingSystem`，定义在 `04-ecs.md` 的 "World Streaming 所有权" 章节。Scene 模块只提供 `SceneSection` 组件定义和空间查询接口，不驱动流式加载。

**数据流向**：Scene 提供 SceneSection 的空间信息（AABB、LOD）作为输入 → ECS StreamingSystem 读取这些信息并决定 Sector 的加载/卸载 → 调用 Serialization 反序列化 Sector 数据 → 通过 Resource 加载 Sector 内资产。Scene 不持有 Sector 状态，不驱动加载流程。

### Streaming 优先级队列

多个 Sector 同时满足加载条件时，按优先级排序加载：

```
StreamingPriority:
  计算因子:
    - 距离因子：距离越近优先级越高 (weight: 0.5)
    - 屏幕覆盖因子：屏幕占比越大优先级越高 (weight: 0.3)
    - 显式优先级：SceneSection.priority 手动设置 (weight: 0.2)
    - 视线方向因子：相机前方的 Sector 优先级高于后方 (bonus: +0.1)
    - 任务关键因子：剧情触发区域（标记为 Critical）无条件最高优先级

  最终优先级 = 0.5 * distanceScore + 0.3 * coverageScore + 0.2 * explicitPriority + 0.1 * facingBonus

  优先级队列:
    - 按最终优先级降序排列
    - 每帧最多加载 N 个 Sector（N = 1 in Phase 0，后续可配置）
    - 若队列中有 Critical Sector，跳过所有非 Critical 的加载
```

### Streaming Volume（触发器体积）

除了基于距离的自动加载，支持放置显式的 Streaming Volume 来强制加载/卸载：

```
StreamingVolume (放在场景中的触发体积):
  volume: AABB | Sphere | ConvexHull
  action: ForceLoad | ForceUnload | PreloadOnly
  associatedSectors: uint32[]    // 关联的 Sector ID

// 用于：
//   - 室内区域：进入建筑时强制加载内部所有 Sector（距离不足以覆盖）
//   - Boss 战区域：确保 Boss 区域完全加载，无延迟
//   - 过场动画路径：预加载镜头移动路径上的所有 Sector
//   - 传送门：穿越传送门后，新位置周围必须立即已加载
```

### 内存预算

```
StreamingMemoryBudget:
  maxLoadedSectors: uint32 = 64       // 最多同时加载的 Sector 数
  maxResidentMemory: size_t = 512 MB  // Sector 数据最大驻留内存
  targetMemoryUsage: size_t = 384 MB  // 目标内存使用（75% 阈值，超过后开始释放低优先级 Sector）
  criticalReserve: size_t = 128 MB    // 预留内存（用于突发加载，不被常规 Sector 占用）

  预算执行:
    1. 每帧检查当前驻留内存
    2. 若超过 targetMemoryUsage：
       a. 按优先级升序排列已加载的 Sector
       b. 卸载优先级最低的 Sector 直到内存降到 targetMemoryUsage 以下
       c. 跳过标记为 Pinned 的 Sector（剧情关键区域）
    3. 若超过 maxLoadedSectors：
       a. 拒绝新的加载请求（即使满足距离条件）
       b. 等待卸载完成后重新评估
    4. 若内存超过 maxResidentMemory：
       a. 触发紧急卸载（Force eviction），跳过常规卸载流程中的延迟等待
```

### Streaming 性能目标

| 指标 | 目标值 | 说明 |
|------|--------|------|
| Sector 加载延迟 | < 16ms (1帧) | 加载操作分帧：元数据解析 1 帧，资源加载异步 |
| Sector 卸载开销 | < 1ms | 批量销毁 Entity，不触发资源释放（资源有独立 GC） |
| 加载判定开销 | < 0.1ms | 仅距离比较，不做空间查询 |
| 最大并发加载数 | 2 | 1 个同步元数据解析 + 1 个异步资源加载 |
| 流式加载帧预算 | < 2ms | 包含优先级排序、状态更新、Entity 创建/销毁 |

---

## World Composition System（世界组合）

### 概念

大型开放世界由多个子关卡（Sub-Level）组合而成。World Composition System 负责将这些子关卡拼接为一个无缝的连续世界。

### Sub-Level 类型

```
SubLevel 类型:
  PersistentLevel:    // 持久关卡——始终加载（如玩家角色、全局管理器）
  AutoManaged:        // 自动管理——由 World Composition 根据距离自动加载/卸载
  AlwaysLoaded:       // 始终加载——无论距离多远（如全局音频、全局光照）
  EditorOnly:         // 仅编辑器——运行时忽略（如编辑器辅助几何体、注释）
  Blueprint:          // 蓝图关卡——由脚本触发加载（如地下城、Boss 房间）
```

### Level Origin Shifting（浮点原点重定位）

**问题**：大型世界中，距离世界原点（0,0,0）超过 5-10 km 后，float32 精度不足导致渲染抖动（vertex jitter）和物理不稳定。

**解决方案**：Level Origin Shifting——当相机移动超过阈值时，将整个世界平移，使相机始终保持在原点附近：

```
OriginShiftSystem:
  shiftThreshold: float = 2000.0     // 相机距原点超过此距离时触发平移（单位：米）
  shiftDistance: float3              // 累计平移量

  平移流程:
    1. 每帧检查相机位置
    2. 若 |cameraPos - shiftDistance| > shiftThreshold：
       a. 计算平移向量 offset = cameraPos - shiftDistance
       b. 将 offset 的每个分量 snap 到阈值网格（避免频繁小幅度平移）：
          offset.x = round(offset.x / shiftThreshold) * shiftThreshold
       c. 更新 shiftDistance += offset
       d. 对所有带 Transform 的 Entity：
          - LocalTransform.position -= offset（只修改位置，保持 LocalToWorld 脏标记）
       e. 通知 Physics：更新 Jolt Physics 的世界偏移
       f. 通知 Rendering：更新 View/Projection 矩阵的偏移
    3. 目标：相机保持在原点 2000m 范围内，所有可见物体相对精度 >= 0.5mm
```

**精度分析**（float32 尾数 23 bit）：
| 距原点距离 | 精度 | 视觉影响 |
|-----------|------|----------|
| 0 m | 0.0001 mm | 无 |
| 1 km | 0.1 mm | 无 |
| 4 km | 0.5 mm | 极微（静态场景不可见） |
| 10 km | 1.2 mm | 轻微顶点抖动（需平移） |
| 50 km | 6 mm | 明显抖动（不可接受） |

使用 2000m 平移阈值可将精度始终保持在 0.5mm 以内。

### Scene Layer 系统

每个 Entity 属于三个独立的层维度：

```
Edit Layer（编辑器层）:
  用途: 编辑器隔离工作（一个关卡设计师编辑建筑层，另一个编辑植被层，互不干扰）
  实现: 编辑器为每个 Edit Layer 维护独立的可见性和锁定状态
  运行时: 完全忽略 Edit Layer

Load Layer（加载层）:
  用途: 控制流式加载的分组粒度
  示例:
    Layer 0: Essential（核心碰撞、导航网格——始终加载）
    Layer 1: Near（近距离高精度几何体和纹理）
    Layer 2: Mid（中距离简化几何体）
    Layer 3: Far（远距离 Impostor + 地形 LOD）

Render Layer（渲染层）:
  用途: 控制可见性分组和后处理
  示例:
    Layer 0: Default（默认渲染）
    Layer 1: Water（水面——先渲染用于反射/折射）
    Layer 2: Translucent（半透明——后渲染）
    Layer 3: Overlay（UI 空间 3D 元素——最后渲染）
    Layer 4-7: Custom（用户自定义渲染分组）

Camera Culling Mask:
  camera.renderLayerMask: uint32   // 按 renderLayer 位掩码过滤
  // 例如：主相机渲染 Layer 0 + 1 + 2 = 0b00000111
  //      反射相机仅渲染 Layer 1 = 0b00000010
  //      小地图相机仅渲染 Layer 0 = 0b00000001
```

**Layer 与 Streaming 的交互**：
- 同一个 Load Layer 的所有 Entity 必然属于同一个 Sector，作为一个整体加载/卸载
- Render Layer 独立于 Load Layer——一个 Sector 内可以同时有 Default 和 Water 层的物体
- 编辑器中通过 Layer 面板控制各层的可见性和可编辑性

---

## Tag & Layer System（标签与层系统）

### Tag 系统

Tag 是附加在 Entity 上的唯一字符串标识，用于快速查找特定 Entity：

```
Tag 查询（内部实现）:
  tagIndex: HashMap<string, Entity>   // 全局 Tag → Entity 映射

  操作:
    SetTag(entity, tag) → Result<void>     // 失败若 tag 已被占用
    RemoveTag(entity) → void
    FindByTag(tag) → Entity?               // O(1) 哈希查找
    HasTag(entity) → bool
    GetAllTags() → string[]                // 返回所有已注册的 Tag

  Tag 唯一性:
    - 每个 Entity 最多一个 Tag
    - 每个 Tag 值全局唯一
    - SetTag 时若 tag 已被占用，返回 Err(ErrorCode::TagAlreadyExists)
    - 要实现"先移除旧 Tag 再设置"的行为，调用方需先 RemoveTag
```

**Tag 使用规范**：
- Tag 数量应有限（< 1000）——Tag 是代码级引用，不是数据标签
- 游戏逻辑中用 Tag 查找关键 Entity：`FindByTag("Player")`, `FindByTag("MainCamera")`
- 不要用 Tag 做分类——用 CollisionLayer 或自定义 Component 进行批量分类
- Tag 不应在运行时频繁变更

### Collision Layer Mask

碰撞层使用 bitmask，控制空间查询中哪些 Entity 参与检测：

```
CollisionLayer 使用示例:

// 定义（高 16 位为用户自定义层）
namespace CollisionLayer {
  constexpr uint32_t Default    = 1 << 0;
  constexpr uint32_t Player     = 1 << 1;
  constexpr uint32_t Enemy      = 1 << 2;
  constexpr uint32_t Terrain    = 1 << 3;
  constexpr uint32_t Projectile = 1 << 4;
  constexpr uint32_t Trigger    = 1 << 5;
  constexpr uint32_t UI         = 1 << 6;
  constexpr uint32_t Editor     = 1 << 7;
  // 用户自定义从 bit 16 开始
  constexpr uint32_t Custom1    = 1 << 16;
  constexpr uint32_t Custom2    = 1 << 17;
  // ...
}

// Raycast 时指定检测哪些层
auto request = RaycastRequest{
    .origin = cameraPos,
    .direction = cameraForward,
    .collisionMask = CollisionLayer::Enemy | CollisionLayer::Terrain | CollisionLayer::Trigger
};
// 此 Raycast 只检测 Enemy、Terrain 和 Trigger 层的 Entity
```

**Layer Mask 与 Culling Mask 的关系**：
- `CollisionLayer` 用于空间查询过滤（Raycast, SphereOverlap 等）
- `SceneLayer.renderLayer` + Camera 的 `renderLayerMask` 用于渲染可见性过滤
- 两者是独立的 bitmask 系统，互不影响
- 一个 Entity 可以有 `CollisionLayer == Enemy` 但不被当前相机渲染（renderLayer 不在 camera.renderLayerMask 中）

### 自定义用户层

用户可在高 16 位定义自己的层（最多 16 个自定义 CollisionLayer + 8 个自定义 RenderLayer）：

```
// 自定义碰撞层
namespace MyGame {
  constexpr uint32_t COLLISION_Pickup    = 1 << 16;
  constexpr uint32_t COLLISION_Destructible = 1 << 17;
  constexpr uint32_t COLLISION_Vehicle   = 1 << 18;
}

// 自定义渲染层
namespace MyGame {
  constexpr uint8_t RENDER_Outline   = 4;   // 描边（后处理）
  constexpr uint8_t RENDER_Minimap   = 5;   // 小地图
  constexpr uint8_t RENDER_XRay      = 6;   // X 射线透视效果
}
```

---

## Scene Graph Utilities（场景图工具）

### 子树包围盒计算

递归计算 Entity 及其所有后代的组合包围盒：

```
ComputeSubtreeBounds(entity) → AABB:
  1. localBounds = entity 的 LocalBounds（若有 MeshRenderer）
  2. 若无 LocalBounds，localBounds = 零体积的点（entity.position）
  3. 对每个 child：
     childBounds = ComputeSubtreeBounds(child)
     localBounds = localBounds ∪ childBounds
  4. 将 localBounds 变换到父空间：worldBounds = entity.LocalToWorld * localBounds
  5. 返回 worldBounds

用途:
  - 编辑器 Scene Hierarchy 面板显示子树总包围盒
  - Group LOD 的 groupCenter 计算
  - 父级 Frustum Culling 优化：若子树包围盒完全在 Frustum 外，整棵子树跳过
```

**缓存策略**：Subtree Bounds 作为可选 Component（`SubtreeBounds`）缓存，仅在 Transform 脏标记传播时重新计算。

### 场景图遍历模式

```
TraversalMode:
  DepthFirst      // 深度优先——适合变换计算（子节点需要父级的世界矩阵）
  BreadthFirst    // 广度优先——适合层级面板显示、批量操作

// 深度优先遍历（带回调）
TraverseDepthFirst(root, callback: (Entity, depth: int) → TraverseAction):
  对每个 child（按 Children 列表顺序）：
    action = callback(child, depth)
    if action == Continue:
      TraverseDepthFirst(child, callback, depth + 1)
    if action == Skip:
      continue              // 跳过该节点的子树
    if action == Stop:
      return                // 终止遍历

TraverseAction 枚举:
  Continue     // 继续遍历（进入子节点）
  Skip         // 跳过子节点遍历（仅跳过子树，继续后续兄弟节点）
  Stop         // 完全终止遍历
```

### 按路径/名称查找 Entity

场景图支持类似文件系统的层级路径查找：

```
FindByPath(path: string) → std::optional<Entity>:
  路径格式: "/ParentName/ChildName/GrandchildName"
  或相对路径: "./SiblingName"  (从当前上下文查找)

  实现:
    1. 解析路径（按 '/' 分割）
    2. 从根（"/"开头）或当前上下文（"./"开头）开始
    3. 逐级在 Children 中按名称匹配
    4. 返回最终匹配的 Entity，任一级别未匹配返回 std::nullopt

GetChildByName(parent, name) → std::optional<Entity>:
  在 parent 的直接 Children 中按名称查找

GetAllChildren(parent) → Entity[]:
  返回 parent 的所有直接 Children

GetDescendants(parent, maxDepth: int = -1) → Entity[]:
  返回 parent 的所有后代（-1 = 无限深度）
  使用广度优先遍历以控制遍历深度
```

**名称系统**：
- Entity 名称通过 `NameComponent { name: string }` 存储
- 名称在同一父级下应唯一（不强制，但 FindByPath 遇到重名时返回第一个匹配）
- 运行时名称与序列化名称一致（无运行时重命名导致的序列化问题）

---

## 空间查询接口

Scene 提供以下空间查询 API（基于 Octree），供物理、AI、音频等模块使用：

```
Raycast(origin: float3, direction: float3, maxDistance: float, layerMask: CollisionLayer) → RaycastHit?
  沿射线方向查询最近的 Entity，返回命中点、法线、距离、命中的 Entity

RaycastAll(origin: float3, direction: float3, maxDistance: float, layerMask: CollisionLayer) → RaycastHit[]
  沿射线方向查询所有命中的 Entity

SphereOverlap(center: float3, radius: float) → Entity[]
  查询球体内的所有 Entity（用于爆炸范围伤害、音频衰减范围等）

BoxOverlap(aabb: AABB) → Entity[]
  查询包围盒内的所有 Entity

GetEntitiesWithTag(tag: string) → Entity[]
  按 Tag 快速查找 Entity

GetEntityByName(name: string) → Entity?
  按名称查找 Entity
```

### Spatial Query Registry（空间查询注册表）

引擎中除 Scene 外，Physics、Terrain、AI Navigation 模块也各自维护空间数据结构。Spatial Query Registry 是 Scene 内部的注册表，管理这些子系统的空间查询回调：

```
SpatialQueryRegistry（Scene 内部组件）:

  RegisterSpatialProvider(provider: ISpatialProvider) → void

  ISpatialProvider 接口:
    Raycast(request) → std::optional<RaycastResult>
    RaycastAll(request) → std::vector<RaycastResult>
    SphereOverlap(center, radius) → std::vector<Entity>
    BoxOverlap(box) → std::vector<Entity>
    GetCapabilities() → SpatialCapabilities

  SpatialCapabilities:
    supportsRaycast: bool
    supportsOverlap: bool
    supportsNearestNeighbor: bool
    supportsRangeQuery: bool

默认注册的 Provider:
  1. SceneOctreeProvider    — Loose Octree 实体查找 (COLLISION_SCENE)
  2. PhysicsProvider        — Jolt Physics 射线/碰撞 (COLLISION_PHYSICS) [若 Physics 已初始化]
  3. TerrainProvider        — 地形高度场采样 (COLLISION_TERRAIN) [若 Terrain 已初始化]
  4. NavigationProvider     — NavMesh 查询 [若 AI Navigation 已初始化]
```

**自定义 Spatial Provider**：游戏模块可注册自己的空间查询回调，扩展 Raycast 的命中类型：

```
// 示例：自定义水体系统注册空间查询
class WaterSystem : public ISpatialProvider {
    SpatialCapabilities GetCapabilities() override {
        return { .supportsRaycast = true };
    }

    std::optional<RaycastResult> Raycast(const RaycastRequest& req) override {
        // 检测射线是否命中水面
        if (auto hit = waterSurface.Intersect(req.origin, req.direction)) {
            return RaycastResult{
                .hit = true,
                .point = hit.point,
                .normal = Vector3::Up(),
                .distance = hit.distance,
                .hitEntity = Entity::Null,      // 水面不是 Entity
                .customHitType = HIT_TYPE_WATER // 自定义命中类型
            };
        }
        return std::nullopt;
    }
};

// Scene 门面的 Raycast 合并所有 Provider 的结果，按距离排序
```

**查询结果合并规则**：
1. 根据 `collisionMask` 选择需要查询的 Provider
2. 并行查询所有选中的 Provider（如有 Job System 支持）
3. 合并结果并按距离排序
4. `Raycast` (Closest) 返回最近的命中；`RaycastAll` 返回所有命中
5. 若子系统未初始化（如 Physics），对应 Provider 跳过，不报错

---

## 空间查询统一外观 (Spatial Query Facade)

引擎中有四个模块提供空间查询能力，各有不同职责。为避免 API 碎片化和所有权混淆，Scene 模块提供统一的入口：

### 职责分配

| 查询类型 | 负责模块 | 内部机制 | 返回数据 |
|----------|----------|----------|----------|
| 实体空间查找 | Scene (Loose Octree) | Octree 遍历，Entity ID 查找，Tag 匹配 | List\<Entity\> |
| 物理射线/碰撞 | Physics (Jolt Physics) | Jolt BroadPhase + NarrowPhase，碰撞层过滤 | RayCastResult / CollisionResult |
| 地形高度/材质 | Terrain (HeightField) | HeightField 采样，双线性插值，材质权重混合 | Height / Normal / MaterialLayer |
| 寻路/导航网格 | AI Navigation (NavMesh) | Recast/Detour NavMesh 查询 | Path / NavMeshPoint |

### Scene 统一入口

Scene 模块提供统一的门面函数，内部路由到正确的子系统：

```cpp
namespace duct::scene {

struct RaycastRequest {
    Vector3 origin;
    Vector3 direction;
    float maxDistance = INFINITY;
    RaycastMode mode = RaycastMode::Closest;  // Closest / All
    uint32_t collisionMask = COLLISION_ALL;   // Bitmask: COLLISION_SCENE | COLLISION_PHYSICS | COLLISION_TERRAIN
};

struct RaycastResult {
    bool hit;
    Vector3 point;
    Vector3 normal;
    float distance;
    Entity hitEntity;           // Valid if COLLISION_SCENE/PHYSICS
    // Terrain-specific (valid if COLLISION_TERRAIN):
    float terrainHeight;
    uint32_t materialLayer;
};

class scene::World {
    // ... existing API ...

    // 统一射线检测 — 根据 collisionMask 路由到 Scene Octree / Physics / Terrain
    auto Raycast(const RaycastRequest&) -> RaycastResult;
    auto RaycastAll(const RaycastRequest&) -> std::vector<RaycastResult>;

    // Scene Octree 专用查询 (实体查找)
    auto SphereOverlap(const Vector3& center, float radius) -> std::vector<Entity>;
    auto BoxOverlap(const AABB& box) -> std::vector<Entity>;

    // 委托查询 — 直接路由到子系统，无需关心边界
    auto GetEntityByName(std::string_view name) -> std::optional<Entity>;
    auto GetEntitiesWithTag(std::string_view tag) -> std::vector<Entity>;

    // 委托到 Terrain 模块
    auto GetTerrainHeight(float worldX, float worldZ) -> float;
    auto GetTerrainNormal(float worldX, float worldZ) -> Vector3;
    auto GetTerrainMaterialLayer(float worldX, float worldZ) -> uint32_t;

    // 委托到 AI Navigation 模块
    auto FindPath(const Vector3& start, const Vector3& end) -> std::vector<Vector3>;
    auto GetClosestNavMeshPoint(const Vector3& point) -> Vector3;
};

} // namespace duct::scene
```

### 路由规则

- **COLLISION_SCENE 位设置** → Scene Loose Octree (实体查找)
- **COLLISION_PHYSICS 位设置** → Jolt Physics (物理射线，遵守碰撞层)
- **COLLISION_TERRAIN 位设置** → Terrain 模块 (高度场采样)
- 位掩码组合 → 同时查询多个子系统，按距离合并结果

### 设计意图

- **用户无需知道哪个子系统处理查询** — 一个 Raycast() 调用即可
- **Scene 是有边界的统一入口** — Scene 知道所有空间数据（Octree、Physics body、Terrain HeightField），但不是重复实现，而是委托
- **子系统可选** — 如果 Physics 未初始化，COLLISION_PHYSICS 查询返回 no-hit。Scene 门面不崩溃
- **不跨责任边界** — Scene 门面路由查询，子系统内部实现逻辑。Scene 不复制 Physics 的碰撞检测，不复制 Terrain 的地形采样

---

## 接口（完整 API 摘要）

```
// ═══════════════════════════════════════════
// 生命周期
// ═══════════════════════════════════════════

scene::World::Create(world: ECSWorld&) → scene::World
  // scene::World 绑定到已有 ECS World，不为 Entity 创建独立容器

scene::World::Shutdown() → void

// ───────────────────────────────────────────
// Entity 创建（结果型，失败回滚）
// ───────────────────────────────────────────

scene::World:
  CreateEntity() → Result<Entity>
    // 创建带 fresh SceneEntityId 的 runtime entity，并装配标准组件
    // (Transform / LocalToWorld / TransformDirty / SceneId) + 入队 dirty。
    // 任一组件装配失败即回滚（销毁半构造 entity）并返回 Err，调用方
    // 永远不会观察到部分构造的 entity。当前 fresh entity 路径不应发生
    // 组件冲突，但组件装配仍跨越 Result 型 ECS 边界，失败必须传播而非吞掉。
  CreateEntityWithId(id: SceneEntityId) → Result<Entity>
    // load 路径：绑定到已有持久身份。id 为 null 或已存在于场景时失败；
    // 组件装配遵循与 CreateEntity 相同的回滚契约。

// ═══════════════════════════════════════════
// Transform 层级
// ═══════════════════════════════════════════

scene::World:
  MarkTransformDirty(entity: Entity) → Result<void>
  SetTransform(entity: Entity, transform: Transform) → Result<void>
  SetParent(child: Entity, parent: Entity?) → Result<void>
  SetParentAt(child: Entity, parent: Entity, siblingIndex: size_t) → Result<void>
    // siblingIndex 按 child 从旧位置移除后的目标 Children 列表解释；
    // SetParent 仍是 append，SetParentAt 用于会话内精确顺序恢复。
  GetParent(entity: Entity) → Entity?
  GetChildren(entity: Entity) → Entity[]
  GetDescendants(entity: Entity, maxDepth: int = -1) → Entity[]

Free dirty protocol helper:
  ValidateTransformDirtyTarget(world: ECSWorld&, entity: Entity) → Result<void>
    // 检查 entity 有效、TransformDirty 组件存在、TransformDirtyQueue singleton 已装配；
    // 不修改 ECS。Editor 写回先调用它，避免 dirty 失败后留下无 undo 记录的半修改。

  // 包围盒
  ComputeSubtreeBounds(entity: Entity) → AABB
  GetLocalBounds(entity: Entity) → AABB

// ═══════════════════════════════════════════
// Tag
// ═══════════════════════════════════════════

scene::World:
  SetTag(entity: Entity, tag: string) → Result<void>   // 失败若 tag 已被占用
  RemoveTag(entity: Entity) → void
  FindByTag(tag: string) → Entity?                      // O(1)
  GetAllTags() → string[]

// ═══════════════════════════════════════════
// 名称
// ═══════════════════════════════════════════

scene::World:
  SetName(entity: Entity, name: string) → void
  GetName(entity: Entity) → string
  FindByName(name: string) → Entity?                    // 首个匹配（可能有重名）
  FindByPath(path: string) → Entity?                   // "/Root/Child/Grandchild"

// ═══════════════════════════════════════════
// Layer
// ═══════════════════════════════════════════

scene::World:
  SetCollisionLayer(entity: Entity, mask: uint32) → void
  GetCollisionLayer(entity: Entity) → uint32
  SetSceneLayer(entity: Entity, editLayer: uint8, loadLayer: uint8, renderLayer: uint8) → void
  GetSceneLayer(entity: Entity) → { editLayer, loadLayer, renderLayer }

// ═══════════════════════════════════════════
// 空间查询
// ═══════════════════════════════════════════

scene::World:
  Raycast(request: RaycastRequest) → RaycastResult
  RaycastAll(request: RaycastRequest) → vector<RaycastResult>
  SphereOverlap(center: float3, radius: float, layerMask: uint32 = COLLISION_ALL) → vector<Entity>
  BoxOverlap(box: AABB, layerMask: uint32 = COLLISION_ALL) → vector<Entity>
  GetEntitiesInFrustum(frustum: Frustum, layerMask: uint32 = COLLISION_ALL) → vector<Entity>

// ═══════════════════════════════════════════
// 地形委托
// ═══════════════════════════════════════════

scene::World:
  GetTerrainHeight(worldX: float, worldZ: float) → float
  GetTerrainNormal(worldX: float, worldZ: float) → float3
  GetTerrainMaterialLayer(worldX: float, worldZ: float) → uint32_t

// ═══════════════════════════════════════════
// 导航委托
// ═══════════════════════════════════════════

scene::World:
  FindPath(start: float3, end: float3) → vector<float3>
  GetClosestNavMeshPoint(point: float3) → float3

// ═══════════════════════════════════════════
// Variant
// ═══════════════════════════════════════════

scene::World:
  SetGlobalVariant(group: VariantGroup, state: uint32) → void
  GetGlobalVariant(group: VariantGroup) → uint32

// ═══════════════════════════════════════════
// 空间查询注册
// ═══════════════════════════════════════════

scene::World:
  RegisterSpatialProvider(provider: ISpatialProvider*) → void
  UnregisterSpatialProvider(provider: ISpatialProvider*) → void

// ═══════════════════════════════════════════
// 调试
// ═══════════════════════════════════════════

scene::World:
  GetOctreeStats() → OctreeStats    // 节点数、深度、Entity 分布
  DrawOctreeDebug(debugRenderer)    // 可视化 Octree 结构（编辑器调试用）
  GetVisibleEntityCount() → int     // 当前帧可见 Entity 数量
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| Loose Octree（松散八叉树） | 每个节点包围盒扩大 2 倍，减少物体跨节点概率；线性存储（Morton Code 排序）比指针树更 Cache 友好 |
| 基于距离的 LOD | 简单高效，适合大多数物体；Screen-size-based 作为可选混合策略 |
| Transform 脏标记传播 | SceneWorld 维护去重 dirty queue，避免每帧遍历所有 Entity 重算 World Transform；只处理变更子树 |
| Octree 每帧重建 | 简化动态物体支持；静态场景可优化为增量更新 |
| VisibilityState 通过 ECS Component 传递 | Future Scene-owned culling contract：Scene 将可见性结果写入 ECS Component，Scene Renderer 通过 ECS Query 读取。当前 renderer 使用 view-local `ViewCullingResult`，不写回 World 组件。 |
| Scene 作为空间查询的统一门面 | Scene 知道引擎中所有空间数据的存在（Octree、Physics World、Terrain、NavMesh）。通过委托而非复制来统一 API，保持子系统独立性的同时提供单一入口 |
| Dithered LOD 过渡 | 使用 Bayer 抖动在屏幕空间混合 LOD，消除明显的 pop-in/out 跳变。过渡期内共存两个 LOD mesh，增加过渡期内存但时间极短（< 0.5s） |
| Group LOD | 避免视觉不一致（同一建筑的窗户和墙体使用不同 LOD）；以 groupCenter 而非各 Entity 位置计算距离，保证组内一致 |
| LOD Bias 作为 CVar | 允许运行时无重启切换性能/质量配置；bias 仅缩放距离阈值，零额外开销 |
| Level Origin Shifting | 解决 float32 大规模世界精度问题；阈值 2000m 保证渲染精度 >= 0.5mm；对物理和渲染透明（通过偏移量通知） |
| 三个独立的层维度 | Edit/Load/Render Layer 解耦编辑器、流式加载和渲染的需求；一个 Entity 的层状态在不同上下文中独立配置 |
| CollisionLayer bitmask | 比单一 layer ID 更灵活——一个 Entity 可同时属于多个层；空间查询通过 bitmask AND 高效过滤 |
| Tag 唯一性 + O(1) 查找 | 强制全局唯一避免歧义；哈希索引保证代码级关键 Entity 查找为常数时间 |
| Streaming 优先级队列 | 多 Sector 同时需要加载时按优先级排序（距离+屏幕占比+显式优先级+视线方向）；Critical Sector 无条件最高优先级 |
| Variant 数据存储于 ECS 外部 | 变体数据量大（每 Entity 多套资源引用），存于 ECS 内会导致 Archetype 膨胀；外部存储 + 批量切换更高效 |
| 每帧重建 Octree 而非增量更新 | Phase 0 优先正确性和简单性；增量更新引入边界情况（物体跨节点、节点合并/分裂）；后续 Phase 可基于 profiling 数据优化 |
| Spatial Query Registry 支持自定义 Provider | 游戏系统可注册自己的空间查询回调（如水体、自定义触发器）；Scene 门面自动合并结果，无需修改引擎代码 |

---

## 被依赖

- `03c-rendering-scene.md` — Scene Renderer 当前通过 ECS Query 读取 Transform/MeshRenderer；view-local `ViewCullingResult` 由 `RenderSceneSource` 拥有。future Scene-owned culling 将读取 `VisibilityState`、`SelectedLOD`
- `07-physics.md` — 物理系统需要 Transform 和空间查询
- `11-editor.md` — 编辑器 Scene Hierarchy 面板展示场景结构

### DirectionalLight 持久字段

DirectionalLight 的持久 schema 为 3；方向由 Transform 旋转决定，不再持久化 directionTowardLight。
castsShadow（默认 false）、shadowDepthBias（1.0 texel）、shadowNormalOffset（1.0 texel）登记为版本 3。
shadowDistance 同属 schema 3，单位米、默认 100；Inspector 在阴影开启时显示，最小输入 0.01 m。
非有限值按既有 InvalidLightData 策略处理；非正距离只关闭本帧阴影，保留直接光，不修改作者数据。
schema 2 的含方向 payload 不解码为当前组件，整个记录原样进入 opaque store，场景仍可打开和保存。
Inspector 只在 castsShadow 开启时显示两项偏移，范围提示为 0–4 texels。
不提供旧字段别名、旧 schema 解码或方向迁移。已知组件仅解码当前 schema；不匹配版本继续按既有
opaque record 合同保存，并非本批提供的迁移路径。测试场景直接使用当前组件字段和 Transform 旋转。
