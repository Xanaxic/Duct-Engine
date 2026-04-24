# L5: Scene & World

## 职责

管理 3D 场景中的空间组织、Transform 层级、可见性剔除和 LOD。场景是 ECS 世界中的一组 Entity 及其空间关系的上层视图。

场景是"View"——不对 ECS 做额外包装，而是定义一组用于空间管理的 System 和 Component。

## 依赖

- `04-ecs.md` — 所有数据以 Component 形式存储，通过 System 驱动
- `03-rendering.md` — 剔除结果提交给渲染
- `02-core-foundation.md` — Math、Job System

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

```
Component SceneSection:
  region: AABB           // 区域包围盒
  loadDistance: float    // 加载距离
  unloadDistance: float  // 卸载距离（比 loadDistance 大，防抖动）
  state: Unloaded | Loading | Loaded | Unloading
```

**System "SceneStreaming"**：
1. 遍历所有 SceneSection
2. 计算与相机距离
3. 距离 < loadDistance → 触发加载
4. 距离 > unloadDistance → 触发卸载

---

## 被依赖

- `03-rendering.md` — 接收剔除后的可见 Entity 列表渲染
- `07-physics.md` — 物理系统需要 Transform 和空间查询
- `11-editor.md` — 编辑器 Scene Hierarchy 面板展示场景结构
