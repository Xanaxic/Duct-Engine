# L6: Physics (Jolt)

## 职责

提供刚体物理模拟，包括碰撞检测、动力学、角色控制和射线查询。

选用 **Jolt Physics**（开源、高性能、与 Horizon Forbidden West 同款）作为物理后端。通过 ECS 桥接层将 Jolt 的物理体同步到 ECS 的 Transform。

## 依赖

- `04-ecs.md` — 物理相关 Component 存于 ECS，System 按帧驱动
- `05-scene-world.md` — 空间查询依赖场景的空间索引
- `02-core-foundation.md` — Math（向量/矩阵/四元数转换）

---

## Component 定义

### RigidBody

```
Component RigidBody:
  motionType: Static | Kinematic | Dynamic
  mass: float
  linearDamping: float
  angularDamping: float
  friction: float
  restitution: float
  gravityFactor: float (默认 1.0)
```

### Collider

```
Component Collider:
  shape: Box | Sphere | Capsule | Cylinder | ConvexHull | Mesh
  params:
    Box:     halfExtent: float3
    Sphere:  radius: float
    Capsule: radius: float, halfHeight: float
    Mesh:    meshHandle: ResourceHandle<PhysicsMesh>
  isTrigger: bool
  collisionLayer: uint16 (位掩码，定义自己属于哪些层)
  collisionMask: uint16 (位掩码，定义与哪些层碰撞)
```

### CharacterController

```
Component CharacterController:
  height: float
  radius: float
  maxSlopeAngle: float (最大爬坡角度)
  stepOffset: float (台阶高度)
```

---

## System 设计

### PhysicsStep

```
Stage: Update (早期)
Timestep: 固定 1/60s (独立于渲染帧率)

逻辑:
  1. 收集所有动态 RigidBody + Collider → 更新 Jolt Body 速度/力
  2. Jolt::PhysicsSystem::Update(deltaTime)
  3. 同步 Jolt Body Transform → ECS Transform Component
  4. 碰撞事件回调 → 生成 CollisionEvent Component
```

### SyncTransforms (Static/Kinematic → Jolt)

```
Stage: PostUpdate

逻辑:
  1. 遍历所有 Static/Kinematic RigidBody
  2. 如果 ECS Transform 变化 → 更新 Jolt Body 位置
```

### RaycastQuery

```
Stage: Update (需要时按需调用)

接口:
  Physics.Raycast(origin, direction, maxDistance) → RaycastHit?

RaycastHit:
  entity: Entity
  point: float3
  normal: float3
  distance: float
```

同理：`SphereCast`、`BoxCast`、`OverlapSphere`。

---

## Jolt 桥接层设计

### 初始化

```
PhysicsWorld:
  ├─ Jolt::PhysicsSystem
  ├─ Jolt::BodyInterface (线程安全)
  ├─ Jolt::BroadPhaseLayerInterface
  ├─ Jolt::ObjectVsBroadPhaseLayerFilter
  └─ Jolt::ObjectLayerPairFilter
```

**碰撞层映射**：

| 引擎 Layer | Jolt ObjectLayer | 说明 |
|-----------|-----------------|------|
| Static (0) | Layers::NON_MOVING | 地形、建筑 |
| Dynamic (1) | Layers::MOVING | 可动物体 |
| Character (2) | Layers::MOVING | 角色 |
| Trigger (3) | Layers::MOVING | 触发器 |
| Projectile (4) | Layers::MOVING | 高速物体 |

**碰撞矩阵**：配置哪些 Layer 之间发生碰撞。

### 每帧数据流

```
ECS World                          Jolt PhysicsSystem
-----------                        -------------------
 1. System: PrePhysics
    ├─ 收集 RigidBody + Collider   → 2. Jolt::Update()
    └─ 设置速度、施加力               ├─ 碰撞检测
                                     ├─ 约束求解
 3. System: PostPhysics             └─ 积分更新
    ├─ 读取 Jolt Body Transform
    ├─ 写回 ECS Transform
    └─ 分发碰撞事件
```

### 形体创建映射

| ECS Collider Shape | Jolt Shape |
|--------------------|------------|
| Box | `JPH::BoxShape` |
| Sphere | `JPH::SphereShape` |
| Capsule | `JPH::CapsuleShape` |
| Cylinder | `JPH::CylinderShape` |
| ConvexHull | `JPH::ConvexHullShape` |
| Mesh (静态) | `JPH::MeshShape` |
| Mesh (动态) | `JPH::ConvexHullShape` (分解) 或 `JPH::MutableCompoundShape` |

---

## 碰撞事件

```
Component CollisionEvent (瞬态 Component，一帧后清除):
  entityA: Entity
  entityB: Entity
  phase: Enter | Stay | Exit
  contactPoints: ContactPoint[]
  relativeVelocity: float3
```

触发条件：
- 两个 Entity 都有 Collider + RigidBody
- 都不是 Trigger（或都是 Trigger）
- 碰撞层匹配

触发器的特殊处理：如果 `isTrigger = true`，不产生物理响应，仅产生 `TriggerEvent`。

---

## 设计决策

| 决策 | 理由 |
|------|------|
| Jolt 而非 Bullet3/PhysX | 性能好、API 现代、开发活跃、MIT 许可 |
| 固定物理步长 1/60s | 确定性模拟，与渲染帧率解耦 |
| ECS 作为物理数据的权威来源 | 保证单数据源，避免状态不同步 |
| 瞬态 Component 存碰撞事件 | 无额外内存分配，Component 池复用 |
| 碰撞层位掩码 | 灵活配置碰撞关系，避免复杂的类型系统 |

---

## 被依赖

- `08-animation.md` — 动画系统可能需要物理驱动的 Ragdoll
- `10-scripting.md` — 脚本通过 ECS API 查询/修改物理属性
- `11-editor.md` — 编辑器可视化碰撞体
