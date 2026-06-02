---
id: physics
layer: 6
title: Physics
status: planned
group: runtime
cmake_targets: []
depends_on: [core, ecs, scene]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: implements
---

# L6: Physics (Jolt)

## 职责

提供完整的刚体物理模拟系统，包括刚体动力学、碰撞检测与响应、角色控制器、射线与形状查询、约束/关节系统、触发器以及物理世界的流式加载。

选用 **Jolt Physics**（开源、MIT 许可、与 Horizon Forbidden West 同款）作为物理后端。Jolt 提供与 PhysX 5 相当的物理特性集，同时具备更现代的 C++ API 和优秀的多线程扩展性。通过 ECS 桥接层将 Jolt 的物理体同步到 ECS 的 Transform，确保单数据源原则。

### 核心目标与设计哲学

1. **确定性模拟（Deterministic Simulation）**：固定物理步长（1/60s），独立于渲染帧率。只要输入相同，物理模拟结果在任何硬件上都一致。这对录像回放、网络同步和自动化测试至关重要。

2. **数据驱动架构（Data-Oriented Architecture）**：物理数据以 ECS Component 形式存储，System 负责每帧将 ECS 状态同步到 Jolt 并回读结果。物理引擎是纯计算层，不持有游戏逻辑状态。

3. **性能可扩展（Performance Scalability）**：Jolt 内置任务并行（宽相位、窄相位、求解器均可并行），与 Duct 的 JobSystem 集成后可在多核 CPU 上线性扩展物理帧时间。

4. **完整物理特性集（Full Physics Feature Set）**：不仅提供基本刚体模拟，还包括约束网络（ragdoll、载具）、角色控制器、连续碰撞检测、形状投射查询和触发器——覆盖 3D 动作游戏和开放世界游戏的全部物理需求。

5. **编辑器友好（Editor-Friendly）**：所有物理参数均可通过编辑器可视化配置。碰撞体支持调试绘制，物理材质可在 Inspector 中实时调整并预览效果。

## 依赖

- `04-ecs.md` — 物理相关 Component 存于 ECS，System 按帧驱动
- `05-scene-world.md` — 空间查询依赖场景的空间索引；Sector 流式加载时批量创建/销毁物理体
- `02-core-foundation.md` — Math（向量/矩阵/四元数转换）、JobSystem（多线程物理）、Memory Allocators（物理内存池）、Tracy Profiler（物理性能标记）

---

## 核心概念

### Physics World

Physics World 是物理模拟的顶层容器，一个 ECS World 对应一个 Physics World 实例。

```
Duct::PhysicsWorld:
  ├─ JPH::PhysicsSystem          // Jolt 物理系统核心
  │   ├─ JPH::BodyInterface       // 线程安全的刚体操作接口
  │   ├─ JPH::BodyLockInterface   // 线程安全的刚体锁定接口
  │   └─ JPH::ConstraintManager   // 约束管理器
  ├─ JPH::TempAllocator          // Jolt 帧内临时内存分配器
  ├─ JPH::JobSystem              // 集成 Duct JobSystem 的 Jolt 任务调度器
  ├─ BroadPhaseLayerInterface    // 宽相位层映射
  ├─ ObjectVsBroadPhaseLayerFilter // 对象-层碰撞过滤
  ├─ ObjectLayerPairFilter       // 层对碰撞过滤
  ├─ BodyCreationSettings Cache  // 刚体创建参数缓存（减少重复分配）
  └─ ContactListener             // 碰撞/触发器事件回调
```

### 刚体类型（Motion Type）

Jolt 支持三种运动类型，映射到 ECS 的 `RigidBody::motionType`：

| MotionType | 描述 | Jolt 内部 | 典型用途 |
|-----------|------|----------|---------|
| **Static** | 永不移动，质量无限大 | `EMotionType::Static` | 地形、建筑、静态碰撞体 |
| **Kinematic** | 由代码控制位置（每帧设置速度/位置），不受力影响 | `EMotionType::Kinematic` | 移动平台、电梯、动画驱动对象 |
| **Dynamic** | 受力、碰撞、重力影响，完全物理模拟 | `EMotionType::Dynamic` | 可推动的箱子、弹丸、载具、角色（非 CharacterController 时） |

**类型转换规则**：
- Static -> Dynamic：允许（如破坏后的碎片），需重新计算质量属性
- Dynamic -> Static：允许（如落入卡槽的物体），速度归零
- Static/Dynamic -> Kinematic：允许（用于过场动画接管物理对象）
- Kinematic -> Dynamic：允许（过场结束，归还物理控制），需设置初始速度以保持连续性

### 坐标系

- **Jolt 内部**：右手坐标系，Y-up（与 Duct Engine 一致），长度单位米
- **ECS Transform**：`float3 position`（米）、`quaternion rotation`（Jolt 用四元数表示朝向）、`float3 scale`（仅非等比缩放时烘焙到 ConvexHull/Mesh 的顶点中，等比缩放通过 Jolt 的 `ScaledShape` 支持）
- **碰撞回调中的速度**：世界空间，单位 m/s

---

## 模块划分

### 1. Physics Scene Configuration

物理场景的全局参数在 `PhysicsWorld` 创建时配置，影响精度、性能和稳定性。

#### 配置结构

```
PhysicsSceneConfig:
  gravity: float3 = (0, -9.81, 0)          // 重力向量（世界空间，m/s^2）
  broadPhaseType: BroadPhaseType = QuadTree // 宽相位算法
  objectLayerCount: uint32 = 5              // 对象层数量
  maxBodies: uint32 = 65536                 // 最大刚体数
  maxBodyPairs: uint32 = 262144             // 最大潜在碰撞对
  maxContactConstraints: uint32 = 131072    // 最大接触约束数
  solverIterations: uint32 = 4              // 求解器迭代次数
  speculativeContactDistance: float = 0.02  // 推测接触距离（米）
  penetrationSlop: float = 0.02             // 穿透容忍（米）
  bouncinessThreshold: float = 0.2          // 恢复系数阈值（低于此值视为非弹性）
  allowedPenetrations: uint32 = 4           // 容许的永久穿透数
  activeEdgeThreshold: float = 0.01         // 凸包边阈值（米）
  collisionTolerance: float = 0.001         // 碰撞检测容差（米）
```

#### 宽相位算法选择

| 算法 | 适用场景 | 优缺点 |
|------|---------|--------|
| **QuadTree** | 通用场景，物体在 XZ 平面分布 | 默认选择，大多数场景表现最佳 |
| **EQuadTree** | 与 QuadTree 类似，但包含边缘缓存 | 比 QuadTree 快约 10-20%，使用稍多内存 |
| **Mixed** | 混合 QuadTree + SAP | 实验性，未推荐生产使用 |

#### 求解器迭代次数调优

求解器迭代次数直接影响约束收敛质量：

| 场景 | 推荐迭代次数 | 说明 |
|------|-------------|------|
| 简单刚体堆叠（<10 体） | 2-4 | 快速收敛 |
| 复杂堆叠 / Ragdoll | 8-12 | 需要更多迭代解决约束网络 |
| 载具悬挂 | 4-6 | 悬挂约束敏感 |
| 绳索/布料（大量约束） | 10-20 | 约束链越长需要越多迭代 |

**自适应迭代**：如果 `solverIterations = 0`（默认），Jolt 根据当前约束图复杂度自动选择迭代次数（一般为 2-8），适合大多数场景。手动设置用于特定的精度需求。

#### 推测接触距离（Speculative Contact Distance）

Jolt 使用推测接触防止快速物体"穿越"（tunneling）。接触生成器在物体实际距离小于此值时开始生成接触约束。值越大越不容易漏检，但会增加假阳性接触和计算量。

- **默认 0.02m（2cm）**：适合大多数场景
- **高速物体场景**（子弹/赛车）：提升到 0.05-0.1m，同时启用 CCD
- **精度要求场景**：降低到 0.005m，但动态步进需更小（1/120s）

---

### 2. Component 定义

#### RigidBody

```
Component RigidBody:
  motionType: Static | Kinematic | Dynamic
  mass: float
  linearDamping: float            // 线性速度衰减（0 = 无衰减）
  angularDamping: float           // 角速度衰减（0 = 无衰减）
  friction: float                 // 摩擦系数（与 PhysicsMaterial 合并，取较大值）
  restitution: float              // 恢复系数/弹性（与 PhysicsMaterial 合并，取较大值）
  gravityFactor: float (默认 1.0) // 重力倍率（0 = 无视重力）
  maxLinearVelocity: float = 500  // 最大线性速度（防止数值爆炸）
  maxAngularVelocity: float = 50  // 最大角速度（rad/s）
  allowSleeping: bool = true      // 是否允许休眠（静止物体自动进入休眠以节省计算）
  isSensor: bool = false          // Jolt 原生 Sensor Body（用于触发器替代方案）
  ccdEnabled: bool = false        // 是否启用连续碰撞检测
  ccdMotionThreshold: float = 0.0 // CCD 运动阈值（m/s），0 = 使用默认值
```

#### Collider

```
Component Collider:
  shape: Box | Sphere | Capsule | Cylinder | ConvexHull | Mesh | Compound | TaperedCapsule
  params:
    Box:       halfExtent: float3
    Sphere:    radius: float
    Capsule:   radius: float, halfHeight: float
    TaperedCapsule: topRadius: float, bottomRadius: float, halfHeight: float
    Cylinder:  radius: float, halfHeight: float
    ConvexHull: hullHandle: ResourceHandle<ConvexHull>
    Mesh:      meshHandle: ResourceHandle<PhysicsMesh>
    Compound:  subShapes: SubShape[]
  isTrigger: bool
  collisionLayer: uint16 (位掩码，定义自己属于哪些层)
  collisionMask: uint16 (位掩码，定义与哪些层碰撞)
  materialHandle: ResourceHandle<PhysicsMaterial> = InvalidHandle  // 物理材质引用
  collisionGroup: uint32 = 0       // 碰撞组 ID（同一组内不碰撞）
  collisionSubGroup: uint32 Flags  // 碰撞子组过滤（按位过滤）
```

#### Compound Shape（复合形状）

复合形状允许一个 Collider 由多个子形状组合而成，非常适合非凸物体或精细碰撞：

```
SubShape:
  shape: Box | Sphere | Capsule | Cylinder | ConvexHull  // 子形状（不支持嵌套 Compound）
  localTransform: float4x4                                // 相对于 RigidBody 原点的变换
  materialHandle: ResourceHandle<PhysicsMaterial>?        // 可覆盖父 Collider 的材质

用途示例：
  - L 形走廊：两个 Box 子形状
  - 哑铃：两个 Sphere + 一个 Cylinder
  - 角色精确碰撞：Capsule（身体） + Sphere（头） + Box（四肢简化）
```

#### CharacterController

```
Component CharacterController:
  height: float                    // 角色站立高度
  radius: float                    // 角色包围圆柱半径
  mass: float = 70.0               // 角色质量（影响与 Dynamic 物体的推动）
  maxSlopeAngle: float = 50.0      // 最大爬坡角度（度）
  stepOffset: float = 0.3          // 台阶高度（米）
  maxStrength: float = 100.0       // 最大推动力（推动 Dynamic 物体）
  innerBodyShape: Shape?           // 可选的内部形状（用于精确碰撞——详见角色控制器章节）
```

---

### 3. Physics Material

Physics Material 定义表面的物理交互属性（摩擦和恢复）。它是一个独立的资源类型，可在 Collider 和 RigidBody 上引用。当两者都设置了材质属性时，取较大值（与大多数物理引擎一致）。

#### 资源定义

```
Resource PhysicsMaterial:
  staticFriction: float = 0.3         // 静摩擦系数（0 = 冰面，1 = 砂纸）
  dynamicFriction: float = 0.2        // 动摩擦系数（滑动时的摩擦）
  restitution: float = 0.0            // 恢复系数/弹性（0 = 非弹性，1 = 完全弹性）
  frictionCombineMode: CombineMode    // 摩擦合并策略
  restitutionCombineMode: CombineMode // 恢复系数合并策略
  surfaceType: SurfaceType = Default  // 表面类型标签（用于音效/粒子/VFX 选择）
```

#### 合并策略（CombineMode）

两个碰撞体之间的最终物理属性由各自的材质合并决定：

| 模式 | 公式 | 说明 |
|------|------|------|
| **Average** | `(a + b) / 2` | 默认，取平均值 |
| **Min** | `min(a, b)` | 取较小值（更滑/更软） |
| **Max** | `max(a, b)` | 取较大值（更粗糙/更弹）——默认的 friction 合并 |
| **Multiply** | `a * b` | 相乘（1 = 不改变对方，0 = 完全消除） |

**默认策略**：`frictionCombineMode = Max`, `restitutionCombineMode = Average`。这个选择反映物理直觉——两个粗糙面接触时，整体应该是粗糙的（Max）；而弹性取决于较软的面（Average）。

#### 表面类型（SurfaceType）与效果映射

物理材质不仅影响物理行为，还作为音效和粒子系统的触发器标签：

```
SurfaceType 枚举:
  Default     // 默认
  Concrete    // 混凝土/石材
  Metal       // 金属
  Wood        // 木材
  Grass       // 草地
  Dirt        // 泥土
  Sand        // 沙地
  Water       // 浅水
  Ice         // 冰面
  Glass       // 玻璃
  Rubber      // 橡胶
  Flesh       // 血肉（角色/怪物）

材质交互表（用于 Audio/VFX）:
  Metal + Concrete → 金属刮擦声 + 火花粒子
  Flesh + Wood    → 钝器击中声 + 木屑粒子
  Metal + Metal   → 金属撞击声 + 火花/碎片粒子
```

#### 与 Collider 和 RigidBody 的优先级

```
最终属性 = max(RigidBody.friction, PhysicsMaterial.friction)
最终恢复系数 = max(RigidBody.restitution, PhysicsMaterial.restitution)

// 若 Collider 设置了 materialHandle，使用材质属性
// 若 RigidBody 也设置了 friction/restitution，取两者较大值
// 若 Collider 未设置 materialHandle，仅使用 RigidBody 的 friction/restitution
```

---

### 4. Constraint System (约束/关节系统)

约束系统用于在两个刚体之间建立力学关系，是实现 ragdoll、载具、可交互机关、绳索等高级物理效果的基础。Duct Engine 通过 ECS Component 定义约束，底层映射到 Jolt 的 `TwoBodyConstraint` 体系。

#### 约束组件通用字段

```
Component Constraint (基类):
  entityA: Entity                  // 约束连接的第一个实体
  entityB: Entity                  // 约束连接的第二个实体（NullEntity = 世界锚点）
  enabled: bool = true             // 约束是否启用
  breakForce: float = INF          // 断裂力阈值（N），超出后约束自动断开
  breakTorque: float = INF         // 断裂扭矩阈值（Nm）
  priority: uint8 = 0              // 求解器优先级（值越大越优先求解）
```

#### 约束类型映射

##### HingeConstraint（铰链/合页约束）

单轴旋转约束——绕指定轴自由旋转，其他轴锁定。最典型的应用是门、盖板、摆锤。

```
Component HingeConstraint:
  pointA: float3                   // 铰链点在 entityA 本地空间
  pointB: float3                   // 铰链点在 entityB 本地空间
  hingeAxisA: float3               // 旋转轴在 entityA 本地空间
  hingeAxisB: float3               // 旋转轴在 entityB 本地空间
  normalAxisA: float3              // 垂直轴（定义 0 角度参考）
  normalAxisB: float3

  // 限位
  limitsEnabled: bool = false      // 是否启用角度限制
  minAngle: float = -180           // 最小角度（度）
  maxAngle: float = 180            // 最大角度（度）

  // 马达
  motorEnabled: bool = false
  motorTarget: MotorTarget         // 目标类型
  motorSpeed: float = 0.0          // 目标角速度（rad/s）
  motorForce: float = 0.0          // 最大马达力（Nm）

MotorTarget 枚举:
  Position    // 驱动到指定角度
  Velocity    // 驱动到指定角速度

Jolt 映射: JPH::HingeConstraint
```

##### BallConstraint（球窝/点约束）

三轴旋转约束——绕连接点自由旋转，不允许平移。典型应用：ragdoll 关节、链条连接、破坏后的碎片悬挂。

```
Component BallConstraint:
  pointA: float3                   // 球窝点在 entityA 本地空间
  pointB: float3                   // 球窝点在 entityB 本地空间

  // 限位（锥形限位）
  limitsEnabled: bool = false
  limitConeHalfAngle: float = 90   // 锥形半角（度）
  limitMinAngle: float = -90       // 扭转角最小值（度）
  limitMaxAngle: float = 90        // 扭转角最大值（度）

Jolt 映射: JPH::BallConstraint
```

##### SliderConstraint（滑动约束）

单轴平移约束——沿指定轴自由滑动，旋转锁定。典型应用：活塞、抽屉、电梯导轨。

```
Component SliderConstraint:
  pointA: float3
  pointB: float3
  sliderAxisA: float3              // 滑动轴在 entityA 本地空间
  sliderAxisB: float3              // 滑动轴在 entityB 本地空间

  // 限位
  limitsEnabled: bool = false
  minDistance: float = 0.0         // 最小滑动距离（米）
  maxDistance: float = 1.0         // 最大滑动距离（米）

  // 马达
  motorEnabled: bool = false
  motorSpeed: float = 0.0          // 目标速度（m/s）
  motorForce: float = 0.0          // 最大马达力（N）

Jolt 映射: JPH::SliderConstraint
```

##### FixedConstraint（固定约束）

零自由度约束——两刚体完全锁定在一起，无相对运动。用于将物理对象焊接在一起。

```
Component FixedConstraint:
  // 仅继承 Constraint 基类字段，无额外参数
  // autoDetect = true 时自动从当前 Transform 计算相对变换

Jolt 映射: JPH::FixedConstraint
```

##### DistanceConstraint（距离约束）

保持两刚体之间固定距离的约束——允许任意角度旋转，仅限制距离。典型应用：绳索、链条、牵引。

```
Component DistanceConstraint:
  pointA: float3
  pointB: float3
  minDistance: float = 0.0         // 最小距离（0 = 松弛状态）
  maxDistance: float = 1.0         // 最大距离
  frequency: float = 0.0           // 弹簧频率（Hz, 0 = 硬约束）
  damping: float = 0.0             // 弹簧阻尼（0-1）

Jolt 映射: JPH::DistanceConstraint
```

##### SpringConstraint（弹簧约束）

弹性距离约束——两个刚体之间通过弹簧连接，允许一定范围的弹性拉伸和压缩。

```
Component SpringConstraint:
  pointA: float3
  pointB: float3
  restLength: float = 0.5          // 弹簧自然长度（米）
  minDistance: float = 0.0         // 最小压缩距离
  maxDistance: float = 1.0         // 最大拉伸距离
  frequency: float = 2.0           // 弹簧频率（Hz）
  damping: float = 0.5             // 弹簧阻尼（0-1，1 = 临界阻尼）

Jolt 映射: JPH::DistanceConstraint (spring mode)
```

#### 约束断裂

当约束上的力/扭矩超过 `breakForce`/`breakTorque` 时，约束自动移除：

```
约束断裂回调:
  OnConstraintBroke(constraintEntity: Entity, force: float, torque: float)

典型使用：
  - 木门被爆炸冲击波吹开：铰链的 breakForce = 5000N
  - Ragdoll 肢体撕裂：ball constraint 的 breakForce 阈值
  - 可破坏的锁链：distance constraint 的 breakForce 阈值
```

#### 约束求解器优先级

在复杂的约束网络中（如 ragdoll），求解顺序影响稳定性。高优先级约束先求解，低优先级约束后求解并在满足高优先级约束的前提下尽量满足：

```
优先级建议:
  0   - 默认（普通约束）
  1-4 - 重要约束（载具悬挂、角色抓取点）
  5-9 - 关键约束（ragdoll 脊柱链）
```

---

### 5. Character Controller Deep Dive

Character Controller 提供专门用于玩家/角色移动的物理接口。不同于 RigidBody（完全物理模拟），Character Controller 直接控制速度并通过 Jolt 的 `CharacterVirtual` 解决碰撞和滑动。

#### 架构

```
ECS CharacterControllerComponent
       │
       ▼
duct::CharacterController (C++ wrapper)
       │ wraps
       ▼
JPH::CharacterVirtual       // Jolt 角色虚拟类
       │ uses
       ▼
JPH::CharacterVirtualSettings  // 创建参数（形状、质量、接触参数）
```

#### 角色形状

Jolt 的 `CharacterVirtual` 支持多种内部形状（inner body shape），用于精确碰撞检测：

| 形状 | 适用场景 |
|------|---------|
| **Capsule**（默认） | 站立角色，圆滑的表面适合在楼梯和不规则地面上移动 |
| **Cylinder** | 纯圆柱碰撞（如桶状机器人、滚动障碍物） |
| **TaperedCapsule** | 上窄下宽的角色（精确匹配视觉模型） |
| **Compound（多个子形状）** | 最精确——身体用 Capsule，头用 Sphere，四肢用 Box |

#### 角色移动流水线

每一物理帧，CharacterController 通过以下流程计算最终位置：

```
1. 输入阶段（PrePhysics System）
   ├─ 读取 Input Action "Move" → float2 输入方向
   ├─ 读取角色朝向（摄像机或输入方向）→ 世界空间速度向量
   ├─ 特殊状态处理：蹲伏（降低 height）、冲刺（速度倍率）、游泳（y 轴速度）
   └─ 输出：desiredVelocity (世界空间, float3)

2. 地面检测（CharacterVirtual 内部）
   ├─ JPH::CharacterVirtual::GetGroundState() → OnGround | OnSteepGround | InAir
   ├─ 地面法线、地面实体、地面材质获取
   ├─ 站立检测：角色脚下发射短射线（~0.1m），检查支撑面
   └─ 斜率检测：地面法线与世界 up 的夹角 > maxSlopeAngle → 视为斜坡/墙面

3. 速度修正（PrePhysics System）
   ├─ 空中：应用重力加速度 + 输入速度（可控制空中移动）
   ├─ 地面：水平移动 = desiredVelocity.horizontal * speed，垂直 = 重力保持在地面
   ├─ 跳跃：设置 y 速度为 jumpSpeed，标记 InAir
   └─ 阶梯处理：检测前方障碍物高度 < stepOffset → 向上偏移

4. 碰撞解决（JPH::CharacterVirtual::ExtendedUpdate）
   ├─ 使用 desiredVelocity 预测下一位置
   ├─ 宽相位：查找角色 Expanded Bounding Box 内的潜在碰撞体
   ├─ 窄相位：角色形状 vs 碰撞体形状的精确碰撞检测
   ├─ 滑动算法：碰到墙面时沿墙面法线投影速度（不卡住）
   ├─ 穿透解决：如果角色嵌入几何体→推回到表面
   └─ 输出：newPosition（世界空间）, newVelocity（碰撞后速度）, groundState

5. 同步阶段（PostPhysics System）
   ├─ Jolt newPosition → ECS Transform.position
   ├─ 更新 CharacterController 内部状态（地面状态缓存）
   └─ 触发 GroundStateChanged 事件（着陆/起跳时）
```

#### 斜坡与阶梯处理详解

**斜坡处理**：
- `maxSlopeAngle`（默认 50 度）定义可站立的最大坡度。超过此坡度，角色将滑下。
- 当角色站立在斜坡上时，输入速度自动投影到斜坡平面上——角色不会"飞起来"。
- 当角色面对过陡的斜坡时，角色无法向上移动（沿斜坡法线的速度分量为零），但可以沿斜坡横向移动。
- `stickToFloor` 和 `walkStairs` 控制是否自动沿斜坡向下走（重力投射）。

**阶梯处理**：
- `stepOffset`（默认 0.3m）定义角色可以自动"踏上"的最大高度。
- Jolt 的 `CharacterVirtual::ExtendedUpdate` 在检测到前方低矮障碍物时，自动进行"抬升+前移+落下"三个步骤的阶梯攀爬：
  1. 如果前方水平障碍物高度 <= stepOffset，角色向上移动
  2. 如果顶部是可行走表面，角色前移
  3. 角色向下落回到支撑面
- `walkStairs` 参数控制楼梯方向——可以限制为仅上楼（`Stairs::WalkUp`）、下楼（`Stairs::WalkDown`）或双向（`Stairs::WalkBoth`）。

#### 蹲伏（Crouch）

蹲伏通过动态修改 CharacterController 的 height 实现：

```
蹲伏状态机:
  [Standing] → crouchAction → [Crouching (transition)]
    └─ 每帧减小 height（Lerp to crouchHeight）
    └─ 更新 CharacterVirtual 内部形状

  [Crouching] → releaseCrouch → [Standing (transition)]
    └─ 先向上检测：头顶是否有障碍物（射线检测）
    └─ 若无障碍物：每帧增大 height（Lerp to standHeight）
    └─ 若有障碍物：保持蹲伏 + 提示 UI

  [Sliding] ←→ 斜坡 + 蹲伏速度 → 自动滑行状态
```

#### 游泳（Swimming）

游泳模式通过切换 CharacterController 的重力行为和移动方式实现：

```
游泳配置:
  isSwimming: bool = false           // 由水体积触发器设置
  swimSpeed: float = 2.0             // 游泳速度
  swimGravity: float = -0.5          // 水中重力（接近中性浮力）
  swimSurfaceOffset: float = 0.5     // 浮出水面偏移

游泳行为:
  - 地面检测禁用（始终 InAir）
  - 重力减弱至 swimGravity（模拟浮力）
  - 输入方向包含 y 轴（上浮/下潜）
  - 水面检测：当角色 y > 水面 y + swimSurfaceOffset 时退出游泳状态
```

#### CharacterController vs RigidBody 选择指南

| 场景 | 推荐方案 | 原因 |
|------|---------|------|
| 玩家角色 | CharacterController | 精确的输入控制、斜坡/阶梯处理、不推飞 |
| NPC 巡逻 | CharacterController | 路径跟随、非物理驱动 |
| NPC 被击飞 | Dynamic RigidBody (ragdoll) | 完全物理模拟 |
| 推动箱子 | Dynamic RigidBody + 角色推力 | CharacterController 的 maxStrength 推动刚体 |
| 载具 | Dynamic RigidBody (WheeledVehicle) | 悬挂、轮胎摩擦物理 |

---

### 6. Trigger System（触发器系统）

触发器是特殊的碰撞体（`isTrigger = true`），不产生物理碰撞响应，仅在物体进入/停留/离开时触发事件回调。触发器是游戏逻辑与物理世界的桥梁。

#### 触发事件

```
瞬态 Component TriggerEvent（每帧生成，帧末清除）:
  triggerEntity: Entity       // 触发器实体
  otherEntity: Entity         // 进入/离开触发器的实体
  phase: Enter | Stay | Exit
  overlapAmount: float        // 重叠量（对于 Box/Sphere 触发器，表示穿透深度）
```

#### 触发条件

- 触发器实体：有 Collider 且 `isTrigger = true`
- 进入实体：有 Collider + RigidBody（任意 motionType 均可，但 Static 需特殊处理——见下方）
- 碰撞层匹配：`triggerEntity.collisionMask & otherEntity.collisionLayer != 0`
- Static 触发器与 Static 物体的交互：默认不生成事件（两者都不动）。如需检测 Static 物体放置在触发器中，在 Level 加载时手动检测 AABB 重叠。

#### 性能优化

- **触发器数量控制**：单个场景中触发器数量应 < 500。超过此数使用空间哈希手工检测。
- **形状选择**：Box > Sphere > Capsule > ConvexHull。Box 触发器的重叠检测最快。
- **静态触发器**：标记为 Static motionType 的触发器仅在物体移动进入时产生事件，省去每帧的触发器-触发器检测。

#### 典型用例

| 用例 | 触发器形状 | 行为 |
|------|----------|------|
| 拾取区域 | Box | 角色进入→自动拾取道具 |
| 传送门 | Box/Capsule | 角色进入→触发传送逻辑 |
| 过场动画触发器 | Box | 角色进入→播放过场动画 |
| 水体积 | Box（覆盖水体） | 角色进入→切换游泳模式（+ Audio + VFX） |
| 伤害区域 | Box/Sphere | 角色 Stay→每帧扣血 |
| 存档点 | Sphere | 角色进入→激活存档点 |
| 载具进入 | Box | 角色进入→进入载具 |
| 重力区域 | Box | 进入→修改 gravityFactor |
| 音频区域 | Box | 进入→激活混响/环境音效 |
| 滑索触发器 | Capsule | 角色进入→交互提示 |

#### Trigger 过滤

```
TriggerFilter 配置（在 Collider 上扩展）:
  triggerTag: uint32 = 0       // 触发器标签（按位过滤）
  triggerMask: uint32 = 0xFFFF // 仅检测匹配此掩码的实体

// 实体上添加 TriggerResponder Component 设置 responderTag
Component TriggerResponder:
  responderTag: uint32 = 0     // 触发器响应标签

// 触发条件：triggerTag & responderTag != 0
```

**使用场景**：角色 `responderTag = 1`，弹丸 `responderTag = 2`，AI 感知 `responderTag = 4`。同一个 Box 触发器可以通过不同的 triggerTag 配置同时作为"角色检测区域"和"AI 感知区域"，而不会响应弹丸。

---

### 7. Query System（查询系统）

查询系统提供不修改物理世界的只读查询接口。与碰撞检测不同，查询是即时返回的同步操作，适用于 AI、编辑器工具、技能系统等场景。

#### 查询类型

##### RayCast（射线检测）

从起点沿方向发射射线，返回命中的对象。

```
Physics.RayCast(origin, direction, maxDistance) → RayCastHit?
Physics.RayCastAll(origin, direction, maxDistance, maxHits) → RayCastHit[]

RayCastHit:
  entity: Entity
  subShapeIndex: uint32         // 命中的子形状索引（复合形状）
  point: float3                 // 世界空间命中点
  normal: float3                // 命中面法线
  distance: float               // 从原点的命中距离
  fraction: float               // normalized distance (0-1)
  bodyType: BodyType            // Static / Dynamic / Kinematic
  surfaceType: SurfaceType      // 命中的物理材质 SurfaceType
```

##### ShapeCast（形状投射）

沿方向扫掠一个形状（球/盒/胶囊），返回第一个碰撞体。比 RayCast 更精确——适用于检测"角色能否穿过通道"或"弹丸碰撞半径"。

```
Physics.SphereCast(origin, direction, radius, maxDistance) → ShapeCastHit?
Physics.BoxCast(origin, direction, halfExtent, orientation, maxDistance) → ShapeCastHit?
Physics.CapsuleCast(origin, direction, radius, halfHeight, maxDistance) → ShapeCastHit?

ShapeCastHit（继承 RayCastHit 字段）:
  // 额外字段
  contactPoint1: float3         // 第一个接触点
  contactPoint2: float3         // 第二个接触点
  penetrationAxis: float3       // 穿透方向
  penetrationDepth: float       // 穿透深度
```

##### Overlap（重叠检测）

检测某区域内所有重叠的物理对象。不产生碰撞响应，仅返回列表。

```
Physics.OverlapSphere(center, radius) → Entity[]
Physics.OverlapBox(center, halfExtent, orientation) → Entity[]
Physics.OverlapCapsule(point1, point2, radius) → Entity[]

// 带过滤器的版本
Physics.OverlapSphere(center, radius, filter: QueryFilter) → Entity[]
```

#### QueryFilter（查询过滤器）

所有查询支持以下过滤参数：

```
QueryFilter:
  layerMask: uint16 = 0xFFFF      // 碰撞层掩码（仅检测匹配的层）
  ignoreEntity: Entity = Null     // 忽略指定实体（如自身）
  ignoreEntities: Entity[] = []   // 忽略多个实体
  filterCallback: delegate?       // 自定义过滤回调
  sortResults: bool = false       // 是否按距离排序（仅对 All 查询）
  maxHits: uint32 = 1             // 最大命中数（1 = 仅最近命中）
  backfaceCulling: bool = false   // 剔除背面（仅对 Mesh/Triangle 精确）

回调签名:
  filterCallback(entity: Entity) → bool  // 返回 false = 跳过此实体
```

#### 查询性能考虑

| 查询类型 | 相对成本 | 说明 |
|---------|---------|------|
| RayCast (single) | 1x | 遍历宽相位 AABB 树，一次命中即止 |
| RayCastAll | 2-5x | 必须继续遍历直至 maxDistance |
| ShapeCast (sphere) | 3-5x | 球投射需要 GJK + 扫掠计算 |
| ShapeCast (box/capsule) | 5-8x | 复杂形状投射更昂贵 |
| OverlapSphere | 2-3x | 需要收集区域内所有重叠 |
| OverlapBox | 2-3x | 与 OverlapSphere 相近 |

**优化建议**：
- 减少每帧查询次数：AI 感知可降低到 2-4Hz 查询
- 限制 maxDistance：越短越好
- 使用 layerMask 过滤：减少无关层检测
- RayCast 优先于 ShapeCast：仅在需要体积碰撞时用 ShapeCast
- 批量查询：将多个 RayCast 合并为一次 `RayCastAll` 调用

---

### 8. Continuous Collision Detection (CCD)

CCD 解决快速移动的小物体"穿越"薄物体的隧道效应（Tunneling）。

#### 问题场景

| 物体类型 | 速度 | 物体尺寸 | 隧道风险 |
|---------|------|---------|---------|
| 子弹 | 100 m/s | 0.02m 半径 | 极高（每帧移动 1.67m，远大于半径） |
| 赛车 | 60 m/s | 2m 宽度 | 中等 |
| 角色 | 10 m/s | 0.4m 半径 | 低（每帧 0.17m，小于半径） |
| 慢速移动平台 | 2 m/s | 任意 | 无 |

**判断公式**：如果 `velocity * deltaTime > smallestFeatureSize`，则存在隧道风险。

#### Jolt 的 CCD 实现

Jolt 提供两种 CCD 模式：

##### 1. Motion Clamping（运动钳制，默认）

物体移动时，Jolt 检测是否会在本帧内"跳过"另一个物体。如果是，将运动距离钳制到安全范围。
- **优点**：零额外成本，自动处理
- **缺点**：可能导致位置不精确（运动被截断）
- **适用**：一般高速物体（赛车、投射物 < 200 m/s）

##### 2. Linear Cast（线性投射，精确 CCD）

对物体的速度向量做线性投射（Linear Cast），沿路径做连续碰撞检测：
- **优点**：精确检测"第一命中点"，不会漏过任何薄物体
- **缺点**：额外计算成本（约 3-5 倍于普通步进）
- **适用**：子弹、极快投射物（> 200 m/s）

#### CCD 配置

```
// RigidBody Component 上的 CCD 配置
ccdEnabled: bool = false            // 是否启用 CCD
ccdMotionThreshold: float = 0.0     // CCD 触发速度阈值 (m/s)，0 = 自动

// 启用 CCD 的条件（两者同时满足）：
// 1. ccdEnabled == true
// 2. velocity.length() > ccdMotionThreshold（或自动计算阈值 = 物体最小特征尺寸 / deltaTime）

// Jolt 创建参数映射：
JPH::BodyCreationSettings:
  motionQuality: Discrete | LinearCast
    // ccdEnabled = true  → LinearCast
    // ccdEnabled = false → Discrete
```

#### CCD 性能策略

- **按需启用**：仅在 `ccdEnabled = true` 的 RigidBody 上执行 CCD，其他物体使用离散检测。
- **层分离**：高速物体（Projectile 层）之间不做 CCD（不需要互相检测），仅检测 Projectile 对环境（Static 层）、角色（Character 层）的碰撞。
- **增量成本**：1000 个动态物体中，典型只有 1-5% 需要 CCD。

---

### 9. Physics World Streaming（物理世界流式加载）

随着场景 Sector 的流式加载和卸载，物理世界需要动态创建和销毁刚体，同时保证物理模拟不受影响。

#### Sector 生命周期与物理体管理

```
Sector 状态 → 物理操作:

[Unloaded] → [Loading]:
  1. 从存档反序列化 Sector 实体
  2. 收集所有带 RigidBody + Collider 的实体 → 批量创建 Jolt Body
  3. 使用 BodyInterface::AddBody() 批量添加（原子操作，可在物理步进内调用）
  4. Static/Kinematic Body 直接激活；Dynamic Body 设置初始休眠状态
  5. 加载约束：等 bodyA 和 bodyB 都创建后再创建约束

[Active] → [Dormant]:
  1. 将所有 Dynamic Body 设为休眠（BodyInterface::DeactivateBody）
  2. 不移除 Body（保持物理世界中的位置，避免重新加载时"弹出"）

[Dormant] → [Active]:
  1. 唤醒所有 Dynamic Body（BodyInterface::ActivateBody）
  2. 保持原有位置/速度不变

[Dormant] → [Unloading]:
  1. 批量移除约束（BodyInterface::RemoveConstraint）
  2. 批量移除刚体（BodyInterface::RemoveBody）
  3. 销毁 Jolt Body 对象

[Unloaded]:
  1. ECS 实体已销毁
  2. 物理世界不保留任何该 Sector 的数据
```

#### 批量添加/移除优化

单独创建每个 Body 的开销很大（每个 ~50-100us），批量接口可以将多个 Body 打包为一次操作：

```
批量加载流程:
  1. 收集所有待创建的 BodyCreationSettings → 数组
  2. BodyInterface::CreateAndAddBodies(settingsArray) → BodyID[]
     // Jolt 内部：单次宽相位更新、批量内存分配
  3. 记录 Entity ↔ BodyID 映射表（用于后续查询）

批量卸载流程:
  1. 收集所有待移除的 BodyID → 数组
  2. BodyInterface::RemoveAndDestroyBodies(bodyIDArray)
     // Jolt 内部：批量宽相位移除、批量内存释放
  3. 清除 Entity ↔ BodyID 映射

性能对比（1000 个 Body）:
  逐个添加: ~50ms（50us each）
  批量添加: ~5ms（5us each on average）
  加速比: ~10x
```

#### 跨 Sector 约束处理

当约束连接的两个刚体属于不同 Sector 时：

```
规则:
  - 约束在 bodyA 和 bodyB 都激活时才启用
  - bodyA 所在 Sector Unloaded → 约束自动禁用，不报错
  - bodyA 所在 Sector 重新 Loaded → 约束重新创建
  - bodyB 所在 Sector Unloaded → 同上

实现:
  ConstraintComponent 中记录 entityA、entityB 的 Entity Handle
  创建约束前检查 bodyA 和 bodyB 是否都已激活
  若任一未激活 → 挂起到待创建队列，等两个 Sector 都激活后创建
```

#### Sector 加载顺序保证

场景加载时必须保证物理相关 Sector 的加载顺序：

```
理想顺序:
  1. Static 碰撞体 Sector（地形/建筑）—— 先创建"地面"
  2. 约束/关节连接点 —— 保证关节两端实体存在
  3. Dynamic 物体 Sector —— 最后掉落、堆叠

若顺序无法保证（并行加载）:
  - 使用 ECB 延迟创建 Dynamic Body
  - 在 Dynamic Body 创建时检测约束所需的 Static Body 是否存在
  - 若不存在 → 延迟到下一帧重试（或报 Warning）
```

---

### 10. Multi-Threading & JobSystem Integration

Jolt 内部的任务系统可以集成 Duct 的 JobSystem，实现跨核心的物理计算并行化。

#### Jolt 任务系统集成

```
Duct JobSystem → JPH::JobSystemWithBarrier 适配器

class DuctJobSystemAdapter : public JPH::JobSystemWithBarrier {
    int GetMaxConcurrency() override {
        return duct::JobSystem::GetThreadCount();   // 返回 Duct Worker 线程数
    }

    JobHandle CreateJob(const char* name, Color color,
                        const JobFunction& callback,
                        uint32_t dependencies) override {
        // 将 Jolt Job 封装为 Duct Job，提交到 Duct JobSystem
    }

    void QueueJob(Job* job) override { /* 提交到 Duct JobSystem 队列 */ }
    void QueueJobs(Job** jobs, uint32_t count) override { /* 批量提交 */ }
    void FreeJob(Job* job) override { /* 回收 Job 内存 */ }
};
```

#### Jolt 并行阶段

Jolt 内部将物理步进分解为多个可并行阶段：

```
JPH::PhysicsSystem::Update(deltaTime) 内部:

  1. Broad Phase（宽相位）            [并行]
     └─ 更新物体 AABB，查找潜在碰撞对

  2. Narrow Phase（窄相位）           [并行]
     └─ 精确碰撞检测（GJK/EPA）

  3. Setup Constraints（约束准备）     [并行]
     └─ 初始化接触约束和关节约束

  4. Solver（求解器）                  [并行 per 独立约束岛]
     └─ 迭代求解约束 → 计算冲量 → 更新速度

  5. Integration（积分）               [并行]
     └─ 更新刚体位置/朝向

  6. Post Simulation（后处理）         [串行]
     └─ 碰撞事件回调、休眠检测
```

#### 线程数配置

Jolt 推荐使用物理核心数的 50-75% 作为 JobSystem 线程数，为渲染和其他系统留出资源：

```
推荐配置（8 核心 / 16 线程 CPU）:
  physicsMaxThreads: 6       // 6 个物理 Worker 线程
  renderingMaxThreads: 4     // 4 个渲染 Worker 线程
  audioMaxThreads: 2         // 2 个音频 Worker 线程
  // 剩余 4 个逻辑线程留给 OS 和主线程调度

推荐配置（16 核心 / 32 线程 CPU）:
  physicsMaxThreads: 12
  renderingMaxThreads: 8
  audioMaxThreads: 2
```

**自适应线程数**：在运行时根据 CPU 负载动态调整。Tracy profiler 标记可以显示各线程的利用率，帮助调优。

#### Job Batching（任务批处理）

Jolt 支持将多个小任务合并为一个批次以减少调度开销：

```
批处理配置:
  jobBatchSize: 32              // 每个批次的最小任务数
  combineNarrowPhaseJobs: true  // 合并窄相位任务
  combineSolverIslands: true    // 合并小型约束岛

// 场景：100 个独立小约束岛（每个 2-4 体）
// 不批处理：100 次 JobSystem 调度
// 批处理（batchSize=32）：4 次 JobSystem 调度
// 调度开销减少 ~96%
```

---

### 11. Performance & Debug

#### Physics Stats（物理统计）

每帧收集的物理性能数据，用于 Editor Profiler 显示：

```
PhysicsStats (每帧更新):
  // 对象计数
  activeBodies: uint32             // 当前活跃刚体数
  staticBodies: uint32             // 静态刚体数
  sleepingBodies: uint32           // 休眠刚体数
  totalBodies: uint32              // 总刚体数

  // 约束计数
  activeConstraints: uint32
  totalConstraints: uint32

  // 碰撞对
  activeBodyPairs: uint32         // 本帧活跃碰撞对
  totalBodyPairs: uint32          // 总潜在碰撞对

  // 接触
  activeContacts: uint32          // 本帧活跃接触约束

  // 性能计时（毫秒）
  broadPhaseTime: float           // 宽相位耗时
  narrowPhaseTime: float          // 窄相位耗时
  solverTime: float               // 求解器耗时
  integrationTime: float          // 积分耗时
  totalPhysicsTime: float         // 总物理帧时间

  // 内存
  physicsMemoryUsed: uint64       // 物理系统内存占用（字节）
  tempAllocatorMaxUsed: uint64    // 帧内临时分配器峰值（字节）
```

#### Tracy Profiler 集成

物理系统的每个阶段都有 Tracy 标记，用于性能分析：

```
Tracy 标记点:
  ┌─ Zone: "Physics::BroadPhase"
  ├─ Zone: "Physics::NarrowPhase"
  │   ├─ Zone: "Physics::NarrowPhase::BoxBox"
  │   ├─ Zone: "Physics::NarrowPhase::SphereSphere"
  │   ├─ Zone: "Physics::NarrowPhase::ConvexConvex"
  │   └─ Zone: "Physics::NarrowPhase::MeshShape"
  ├─ Zone: "Physics::ConstraintSetup"
  ├─ Zone: "Physics::Solver"
  │   ├─ Zone: "Physics::Solver::Contact"
  │   └─ Zone: "Physics::Solver::Constraint"
  ├─ Zone: "Physics::Integration"
  ├─ Zone: "Physics::ContactCallbacks"
  └─ Zone: "Physics::ECSSync"
      ├─ Zone: "Physics::ECSSync::JoltToECS"
      └─ Zone: "Physics::ECSSync::ECSToJolt"
```

#### 调试可视化（Debug Draw）

编辑器中的物理调试图层，用颜色编码显示物理状态：

```
物理调试图层（可通过 CVar 切换）:
  physics.show_colliders = true            // 显示所有碰撞体线框
  physics.show_collider_colors = true      // 颜色编码（见下方）
  physics.show_contacts = false            // 显示接触点/法线
  physics.show_velocities = false          // 显示速度向量
  physics.show_constraints = false         // 显示约束连接
  physics.show_broad_phase = false         // 显示宽相位 AABB 树
  physics.show_center_of_mass = false      // 显示质心
  physics.show_sleeping = false            // 高亮休眠物体
  physics.show_triggers = false            // 显示触发器边界

颜色编码（Collider）:
  绿色    = Static（静态碰撞体）
  蓝色    = Dynamic（动态）
  青色    = Kinematic（运动学）
  橙色    = Dynamic（正在休眠）
  黄色    = Trigger（触发器）
  红色    = 正在接触中（至少一个接触点）
  半透明   = 禁用碰撞（Disabled）

颜色编码（Contact）:
  红色    = 新的接触点（Enter 阶段）
  绿色    = 持续的接触点（Stay 阶段）
  蓝色    = 分离中的接触点（Exit 阶段）
  箭头    = 接触法线方向（长度 = 冲量大小）
```

#### CVar 配置

```
// 物理模拟参数（运行时可调）
physics.fixed_timestep = 0.016667        // 固定步长（秒）
physics.max_sub_steps = 4                // 单帧最大子步数
physics.solver_iterations = 4            // 求解器迭代次数
physics.gravity = -9.81                  // 重力
physics.enable_sleeping = true           // 休眠优化
physics.time_before_sleep = 2.0          // 休眠等待时间（秒）

// 调试 CVar
physics.show_colliders = false
physics.show_contacts = false
physics.show_stats = false
physics.debug_render_alpha = 0.5
physics.debug_line_thickness = 2.0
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
     ├─ BroadPhase (宽相位 — 查找潜在碰撞对)
     ├─ NarrowPhase (窄相位 — 精确碰撞检测)
     ├─ Solver (求解器 — 约束求解)
     └─ Integration (积分 — 位置/朝向更新)
  3. 同步 Jolt Body Transform → ECS Transform Component
  4. 碰撞事件回调 → 生成 CollisionEvent / TriggerEvent Component
  5. 约束断裂回调 → 移除断裂的约束
  6. 更新 PhysicsStats
```

### SyncTransforms (Static/Kinematic → Jolt)

```
Stage: PostUpdate

逻辑:
  1. 遍历所有 Static/Kinematic RigidBody
  2. 如果 ECS Transform 变化 → 更新 Jolt Body 位置
  3. 批量激活受影响的 Dynamic Body（被推动的物体需唤醒）

为什么在 PostUpdate 而不是 Update：
  - 确保所有 System（动画、脚本）对本帧 Transform 的修改都已完成
  - 在物理步进开始前（下一帧）将最新位置传递给 Jolt
```

### CharacterStep

```
Stage: Update (在 PhysicsStep 之前)

逻辑:
  1. 遍历所有 CharacterController 组件
  2. 读取输入（Input System）→ 计算 desiredVelocity
  3. 调用 CharacterVirtual::ExtendedUpdate(desiredVelocity, gravity, deltaTime)
  4. 同步 CharacterVirtual 位置 → ECS Transform
  5. 生成 GroundStateChanged 事件（着陆/起跳）
```

### ConstraintUpdate

```
Stage: Update (在 PhysicsStep 之后)

逻辑:
  1. 检测需要创建/销毁的约束（ECS ConstraintComponent 变化）
  2. 新约束：在 Jolt 中创建 TwoBodyConstraint
  3. 移除约束：从 Jolt 移除并销毁
  4. 更新约束参数（motor target、limits 等）
```

### RaycastQuery / ShapeCastQuery / OverlapQuery

```
Stage: Update (需要时按需调用)

接口:
  Physics.Raycast(origin, direction, maxDistance, filter?) → RayCastHit?
  Physics.RaycastAll(origin, direction, maxDistance, maxHits, filter?) → RayCastHit[]
  Physics.SphereCast(origin, direction, radius, maxDistance, filter?) → ShapeCastHit?
  Physics.BoxCast(origin, direction, halfExtent, orientation, maxDistance, filter?) → ShapeCastHit?
  Physics.CapsuleCast(origin, direction, radius, halfHeight, maxDistance, filter?) → ShapeCastHit?
  Physics.OverlapSphere(center, radius, filter?) → Entity[]
  Physics.OverlapBox(center, halfExtent, orientation, filter?) → Entity[]
  Physics.OverlapCapsule(point1, point2, radius, filter?) → Entity[]

RayCastHit:
  entity: Entity
  point: float3
  normal: float3
  distance: float
  fraction: float
  surfaceType: SurfaceType
```

---

## Jolt 桥接层设计

### 初始化

```
PhysicsWorld 创建流程:
  1. 创建 JPH::TempAllocatorImpl（帧内临时内存，默认 32MB）
  2. 创建 JobSystem 适配器（集成 Duct JobSystem）
  3. 配置 JPH::PhysicsSystem 参数
  4. 注册 BroadPhaseLayerInterface
     └─ 将 Duct 碰撞层 → Jolt BroadPhaseLayer 映射
  5. 注册 ObjectVsBroadPhaseLayerFilter
     └─ 对象级别的碰撞过滤（如：同 collisionGroup 不碰撞）
  6. 注册 ObjectLayerPairFilter
     └─ 层对级别的碰撞过滤（碰撞矩阵）
  7. 注册 ContactListener
     └─ 碰撞/触发器事件回调
  8. 初始化 JPH::PhysicsSystem
```

**碰撞层映射**：

| 引擎 Layer | Jolt ObjectLayer | BroadPhaseLayer | 说明 |
|-----------|-----------------|-----------------|------|
| Static (0) | Layers::NON_MOVING | BP_NON_MOVING | 地形、建筑 |
| Dynamic (1) | Layers::MOVING | BP_MOVING | 可动物体 |
| Character (2) | Layers::MOVING | BP_MOVING | 角色 |
| Trigger (3) | Layers::MOVING | BP_MOVING | 触发器 |
| Projectile (4) | Layers::MOVING | BP_MOVING | 高速物体 |

**BroadPhaseLayer 分类逻辑**：
- BroadPhase 层面只需要区分 MOVING 和 NON_MOVING——因为 NON_MOVING vs NON_MOVING 的 AABB 永远不变，可以跳过检测
- ObjectLayer 层面有 5 层，用于精细的碰撞矩阵配置

**碰撞矩阵**：配置哪些 Layer 之间发生碰撞。

```
碰撞矩阵 (ObjectLayerPairFilter):

                Static  Dynamic  Character  Trigger  Projectile
  Static          ✗       ✓        ✓         ✗         ✓
  Dynamic         ✓       ✓        ✓         ✗         ✓
  Character       ✓       ✓        ✓         ✓         ✓
  Trigger         ✗       ✗        ✓         ✗         ✗
  Projectile      ✓       ✓        ✓         ✗         ✓

特殊规则：
  - Trigger 仅生成事件，不产生物理响应
  - Static vs Static 不需要碰撞（两者都不动）
  - Projectile vs Projectile 不需要碰撞（高速弹丸之间碰撞无意义）
  - 同 collisionGroup 且同 collisionSubGroup → 不碰撞（通过 ObjectVsBroadPhaseLayerFilter 实现）
```

### 每帧数据流

```
ECS World                          Jolt PhysicsSystem
-----------                        -------------------
 1. System: PrePhysics (SyncTransforms)
    ├─ 检测变化的 Static/Kinematic
    └─ 更新 Jolt Body 位置/朝向

 2. System: PrePhysics (CharacterStep)
    ├─ 读取 Input → desiredVelocity
    └─ CharacterVirtual::Update() → 更新角色位置

 3. System: PrePhysics (Force/Velocity)
    ├─ 收集 RigidBody 力/速度变化
    └─ BodyInterface::SetLinearVelocity/AngularVelocity/AddForce

                                 4. JPH::PhysicsSystem::Update(deltaTime)
                                    ├─ BroadPhase (宽相位)
                                    ├─ NarrowPhase (窄相位)
                                    ├─ Solver (求解器)
                                    └─ Integration (积分)

 5. System: PostPhysics (Transform Sync)
    ├─ BodyInterface::GetPosition/Rotation
    ├─ 写回 ECS Transform Component
    └─ 标记 Transform.dirty = true

 6. System: PostPhysics (Event Dispatch)
    ├─ 消费 ContactListener 事件队列
    ├─ 生成 CollisionEvent / TriggerEvent Components
    └─ 分发 ConstraintBroke 事件
```

### 形体创建映射

| ECS Collider Shape | Jolt Shape | 说明 |
|--------------------|------------|------|
| Box | `JPH::BoxShape` | 最常用的形状，运行时创建最快 |
| Sphere | `JPH::SphereShape` | 球体，速度最快（GJK 几乎零开销） |
| Capsule | `JPH::CapsuleShape` | 圆柱+半球端盖，角色/柱子等 |
| TaperedCapsule | `JPH::TaperedCapsuleShape` | 锥形胶囊，精确匹配角色视觉 |
| Cylinder | `JPH::CylinderShape` | 纯圆柱（平端盖） |
| ConvexHull | `JPH::ConvexHullShape` | 从顶点云/网格生成凸包 |
| Mesh (静态) | `JPH::MeshShape` | 三角网格，仅用于 Static 物体 |
| Mesh (动态) | `JPH::ConvexHullShape` (分解) 或 `JPH::MutableCompoundShape` | 自动 V-HACD 分解 + Compound |
| HeightField | `JPH::HeightFieldShape` | 高度图地形，比 Mesh 快得多 |
| Compound | `JPH::StaticCompoundShape` 或 `JPH::MutableCompoundShape` | 多个子形状组合 |

**形状性能排名（从最快到最慢）**：
1. Sphere —— 最简单的碰撞检测
2. Box —— 分离轴定理（SAT），极快
3. Capsule / TaperedCapsule —— 内部由两个球 + 一个圆柱/锥形组成
4. Cylinder —— GJK/EPA 算法
5. ConvexHull —— GJK/EPA，顶点数越多越慢（建议 < 64 顶点）
6. HeightField —— 2D 查找 + 三角形检测
7. MeshShape —— 最慢，仅用于 Static

---

## 碰撞事件

```
瞬态 Component CollisionEvent（一帧后清除）:
  entityA: Entity
  entityB: Entity
  phase: Enter | Stay | Exit
  contactPoints: ContactPoint[]
  relativeVelocity: float3
  appliedImpulse: float           // 施加的冲量大小

ContactPoint:
  pointA: float3                  // 在 entityA 上的世界空间接触点
  pointB: float3                  // 在 entityB 上的世界空间接触点
  normal: float3                  // 接触法线（从 B 指向 A）
  penetrationDepth: float         // 穿透深度
  appliedImpulse: float           // 本接触点的冲量
  frictionImpulse: float2         // 本接触点的摩擦力
  combinedFriction: float         // 合并的摩擦系数
  combinedRestitution: float      // 合并的恢复系数
```

触发条件：
- 两个 Entity 都有 Collider + RigidBody
- 都不是 Trigger（或都是 Trigger）
- 碰撞层匹配

触发器的特殊处理：如果 `isTrigger = true`，不产生物理响应，仅产生 `TriggerEvent`。

### 碰撞事件消费模式

```
OnCollisionEnter(e):  // 两物体刚接触 — 第一帧
  → 播放撞击音效、生成粒子、造成伤害、记录统计

OnCollisionStay(e):   // 两物体持续接触 — 每帧
  → 持续伤害（如电击区域）、挤压检测、推动力

OnCollisionExit(e):   // 两物体分离 — 最后一帧
  → 停止持续效果、分离逻辑

OnTriggerEnter(e):    // 物体进入触发器
  → 拾取道具、激活机关、进入区域

OnTriggerStay(e):     // 物体在触发器中 — 每帧
  → 持续区域效果（回血、扣血、力场）

OnTriggerExit(e):     // 物体离开触发器
  → 离开区域、取消效果
```

### 碰撞事件过滤

```
// 系统可以注册特定碰撞对的过滤回调
PhysicsWorld::SetContactFilter(
  filter: (Entity, Entity) → ContactResult
)

ContactResult 枚举:
  Accept      // 接受此碰撞，生成碰撞事件和物理响应
  Reject      // 拒绝此碰撞，物体互相穿过，无事件
  TriggerOnly // 仅生成 TriggerEvent，无物理响应

使用场景:
  - "队友之间不碰撞" → Reject
  - "标记为 Dead 的实体不碰撞" → Reject
  - "潜行状态的角色不触发激光触发器" → Reject
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| Jolt 而非 Bullet3/PhysX | 性能好、API 现代、开发活跃、MIT 许可；与 PhysX 5 特性对齐但无 GPU/NVIDIA 依赖 |
| 固定物理步长 1/60s | 确定性模拟，与渲染帧率解耦；1/60s 是游戏行业事实标准 |
| ECS 作为物理数据的权威来源 | 保证单数据源，避免状态不同步；ECS 的 ECB 机制天然支持安全的批量结构修改 |
| 瞬态 Component 存碰撞事件 | 无额外内存分配，Component 池复用；System 在 Update 阶段自然消费 |
| 碰撞层位掩码 | 灵活配置碰撞关系，避免复杂的类型系统；16 位宽足够 3D 游戏使用 |
| PhysicsMaterial 为独立资源 | 材质可跨项目复用；编辑器中可视化编辑；表面类型驱动 Audio/VFX 系统 |
| Constraint 通过 Component 定义 | 保持 ECS 单数据源原则；可在编辑器中可视化编辑约束参数；支持 Prefab 中的约束 |
| CharacterController 而非 RigidBody 驱动角色 | 精确的输入响应，无"推飞"问题；内置阶梯/斜坡处理；Jolt CharacterVirtual 是专用角色碰撞方案 |
| 触发器通过碰撞层 + isTrigger 标志实现 | 简单有效，与物理系统同一次遍历，零额外开销；利用现有的碰撞检测流水线 |
| CCD 按需启用（默认关闭） | 绝大多数物体不需要 CCD（速度低于阈值）；仅在特定高速物体上启用，最小化额外成本 |
| 物理调试可视化使用 CVar 控制 | 编辑器开发者可随时开关调试信息；不污染 ECS 数据；性能开销可测量 |
| Tracy 标记覆盖所有物理阶段 | 精确识别瓶颈（是 BroadPhase 慢还是 Solver 慢）；支持帧级性能对比 |
| 批量 Body 创建/销毁接口 | Sector 流式加载场景中一次性创建数百个 Body，批量接口比逐个创建快 ~10 倍 |
| Jolt JobSystem 集成到 Duct JobSystem | 统一的任务调度器避免线程竞争；Tracy 可追踪跨系统任务依赖 |
| BroadPhase 仅区分 MOVING/NON_MOVING | 最大化宽相位效率——NON_MOVING vs NON_MOVING 对完全跳过检测 |
| 碰撞事件 + 触发器事件分离 | 碰撞事件用于物理响应（音效/粒子），触发器事件用于游戏逻辑（区域检测）；消费者可按需订阅 |

---

## 被依赖

- `08-animation.md` — 动画系统可能需要物理驱动的 Ragdoll；骨骼与物理约束的绑定
- `10-scripting.md` — 脚本通过 ECS API 查询/修改物理属性；Lua 注册碰撞/触发器事件回调
- `11-editor.md` — 编辑器可视化碰撞体、约束调试绘制、物理材质编辑器
- `09-audio.md` — 音频系统根据 PhysicsMaterial 的 SurfaceType 选择碰撞音效
- `vfx-particles.md` — 粒子系统根据碰撞事件的 SurfaceType 和冲量生成对应粒子
- `05-scene-world.md` — 场景流式加载时通过物理批处理接口创建/销毁 Sector 物理体
- `12-application.md` — Game Loop 驱动物理步进累加器，保证固定时间步长
