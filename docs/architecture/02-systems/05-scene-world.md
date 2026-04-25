# L5: Scene & World

## 职责

管理 3D 场景中的空间组织、Transform 层级、可见性剔除和 LOD。场景是 ECS 世界中的一组 Entity 及其空间关系的上层视图。

场景是"View"——不对 ECS 做额外包装，而是定义一组用于空间管理的 System 和 Component。

## 依赖

- `04-ecs.md` — 所有数据以 Component 形式存储，通过 System 驱动
- `02-core-foundation.md` — Math、Job System

> **Scene 不依赖任何渲染模块。** Scene 负责空间管理、可见性判定、LOD 选择，结果以 ECS Component 形式写入（如 VisibilityState、SelectedLOD），由 Scene Renderer（L5, `03c-rendering-scene.md`）通过 ECS Query 读取。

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

// 由 System "ComputeWorldTransforms" 写入
```

### Hierarchy

```
Component Parent:
  entity: Entity  // 父 Entity ID

Component Children:
  entities: Entity[]  // 子 Entity ID 列表
```

**脏标记**：当 `LocalTransform` 被修改时，设置 `TransformDirty` Tag。`ComputeWorldTransforms` 只处理有脏标记的子树。

### LODSelection

```
Component SelectedLOD:
  lodIndex: int              // 当前选中的 LOD 级别
  screenSize: float          // 屏幕占比（用于混合策略）

// 由 System "LODSelection" 写入
```

### VisibilityState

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
  Reads: Transform, Parent
  Writes: LocalToWorld, TransformDirty (移除)

逻辑:
  1. 对每个标记了 TransformDirty 的 Entity：
     a. 从 LocalTransform 计算 localMatrix
     b. 如果有 Parent：localMatrix = parent.LocalToWorld * localMatrix
     c. 写入 LocalToWorld
     d. 递归更新所有 Children
```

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

class SceneWorld {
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

## 设计决策

| 决策 | 理由 |
|------|------|
| Loose Octree（松散八叉树） | 每个节点包围盒扩大 2 倍，减少物体跨节点概率；线性存储（Morton Code 排序）比指针树更 Cache 友好 |
| 基于距离的 LOD | 简单高效，适合大多数物体；Screen-size-based 作为可选混合策略 |
| Transform 脏标记传播 | 避免每帧遍历所有 Entity 重算 World Transform；只处理变更子树 |
| Octree 每帧重建 | 简化动态物体支持；静态场景可优化为增量更新 |
| VisibilityState 通过 ECS Component 传递 | Scene 将可见性结果写入 ECS Component，Scene Renderer 通过 ECS Query 读取，避免中间数据结构复制 |
| Scene 作为空间查询的统一门面 | Scene 知道引擎中所有空间数据的存在（Octree、Physics World、Terrain、NavMesh）。通过委托而非复制来统一 API，保持子系统独立性的同时提供单一入口 |

---

## 被依赖

- `03c-rendering-scene.md` — Scene Renderer 通过 ECS Query 读取 VisibilityState、SelectedLOD、Transform 数据进行渲染
- `07-physics.md` — 物理系统需要 Transform 和空间查询
- `11-editor.md` — 编辑器 Scene Hierarchy 面板展示场景结构
