---
id: vfx
layer: 5
title: VFX Particles
status: planned
group: renderer
cmake_targets: []
depends_on: [rendering-rhi, gpu-resource-bridge, ecs, resource, scene]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: implements
---

# L5: VFX — Particle System 粒子特效系统

## 职责

GPU 驱动的粒子模拟与渲染系统。提供 Compute Shader 为主路径的大规模粒子仿真（10M+ 粒子 @ 60fps），CPU 回退路径用于 CI 测试（SwiftShader 有限 Compute 支持）和低粒子数场景。ParticleEmitter 作为 ECS Component 挂载于任意 Entity，ParticleSystem 作为 Resource 资产定义粒子外观与行为。通过 Scene 的空间查询实现发射器级视锥剔除，通过 Scene Renderer 的粒子渲染 Pass 输出绘制命令。

**不包含**：RHI 缓冲区/纹理类型定义（见 `03a-rendering-rhi.md`）、GPU 资源生命周期管理（见 `03b-gpu-resource-bridge.md`）、ECS 核心机制（见 `04-ecs.md`）、资产管线通用机制（见 `06-resource.md`）、场景空间结构（见 `05-scene-world.md`）、PBR 光照计算（见 `03c-rendering-scene.md`）。

---

## 依赖

- `03a-rendering-rhi.md` (L2a-RHI & Frame Graph) — Compute Shader dispatch、粒子渲染 Pass 声明、Command Buffer 录制、RHIBuffer/RHIPipeline 创建
- `03b-gpu-resource-bridge.md` (L2b-GPU Resource Bridge) — 粒子缓冲区上传、Bindless 描述符访问纹理图集、Upload Ring Buffer
- `04-ecs.md` (L3-ECS) — ParticleEmitter Component 注册、Query 查询、System DAG 调度、ECB 延迟修改
- `06-resource.md` (L4-Resource) — ParticleSystem 资产加载/卸载、ResourceHandle<ParticleSystem>、纹理图集资源、Mesh 资源（网格粒子）
- `05-scene-world.md` (L5-Scene) — Transform 层级（发射器世界位置）、Loose Octree 空间查询（发射器视锥剔除）、VisibilityState
- `02-core-foundation.md` (L1-Core Foundation) — JobSystem（CPU 粒子并行更新）、Math 库（AABB、随机数）、Memory Allocator

**不依赖**：L6+ 模块（Physics、Animation、Audio、Scripting、Editor 等）。上层模块通过 ECS Component 和 Resource Handle 与粒子系统交互，无直接依赖。

**不需要依赖 Serialization (L3)**：ParticleEmitter Component 的序列化通过 TypeRegistry (L1 Core Foundation) 反射自动完成，无需 VFX 直接调用 Serialization API。ParticleSystem 资产的序列化由 Resource (L4) 内部处理——VFX 只获得 ResourceHandle<ParticleSystem>，不直接接触序列化格式。

---

## 模块划分

### 5.1 ParticleEmitter Component (ECS)

挂载于任意 Entity 的 ECS Component，声明该实体为粒子发射器。组件为纯数据（POD），不含逻辑。

```
Component ParticleEmitter:
  // 资产引用
  particleSystem: ResourceHandle<ParticleSystem>   // 粒子系统资产（外观+行为定义）

  // 发射参数
  emitting: bool                = true              // 是否正在发射
  spawnRate: float              = 100.0             // 每秒发射数量
  burstCount: uint32            = 0                 // 单次爆发数量（0 = 无爆发）
  burstInterval: float          = 0.0               // 爆发间隔（秒）

  // 发射器形状
  emitterShape: EmitterShape    = EmitterShape::Point
  emitterSize: float3           = (0, 0, 0)         // Box/Sphere/Cone 尺寸
  emitterMesh: ResourceHandle<Mesh>                 // Mesh 表面发射（Shape::Mesh 时有效）

  // 速度继承
  inheritVelocity: float        = 0.0               // [0,1] 继承发射器速度比例

  // 时间控制
  timeScale: float              = 1.0               // 粒子时间缩放（慢动作/加速）

  // 运行时状态（不序列化，由 VFXStepSystem 写入）
  accumulatedTime: float        = 0.0               // 累计发射时间
  currentBursts: uint32         = 0                 // 当前帧待爆发数量
  activeParticleCount: uint32   = 0                 // 活跃粒子数（GPU 回读或 CPU 计数）
  bounds: AABB                  = {}                // 发射器包围盒（用于视锥剔除）
  gpuBufferIndex: uint32        = UINT32_MAX        // GPU 粒子缓冲区分配索引
  isGpuPath: bool               = true              // 当前使用 GPU 还是 CPU 路径

enum EmitterShape:
  Point                                          // 点发射
  Box                                            // 盒体内随机
  Sphere                                         // 球体内随机
  Cone                                           // 锥体方向发射
  Mesh                                           // Mesh 表面随机（需要 emitterMesh）
```

**设计要点**：
- `ResourceHandle<ParticleSystem>` 通过 Resource 模块（L4）加载，引用计数自动管理
- `emitterMesh` 仅当 `emitterShape == Mesh` 时有效，其他形状下为空 Handle
- 运行时状态字段不参与序列化——由 `VFXStepSystem` 每帧重新计算
- `gpuBufferIndex` 由 VFXWorld 在初始化时分配，标识该发射器在全局粒子缓冲区中的偏移

---

### 5.2 Particle Component (CPU 回退路径)

CPU 回退路径下，每个粒子作为轻量级 ECS Component 存在。仅在 GPU Compute 不可用时使用（CI 环境、SwiftShader）。

```
Component Particle:
  position: float3
  velocity: float3
  lifetime: float2             // x = remaining, y = initial（归一化用）
  size: float
  color: uint32                // RGBA8 打包
  rotation: float              // 弧度
  tileIndex: uint32            // Flipbook 帧索引
  emitterEntity: EntityHandle  // 所属发射器（用于查询 ParticleSystem 配置）
```

**使用约束**：
- 仅在 `isGpuPath == false` 时创建 Particle 实体
- 粒子数 < 500 时自动切换到 CPU 路径（可配置阈值）
- 粒子死亡通过 ECB 延迟销毁 Entity，避免迭代期间结构修改
- GPU 路径下**不存在** Particle Component 实体——粒子完全在 GPU 缓冲区中生存

**为什么 GPU 路径不用 ECS 实体**：ECS 组件变更（Entity 创建/销毁）是 O(Component group) 操作。粒子每帧生死 10K+ 次，1M+ ECS Entity 的创建/销毁会严重拖慢组件迁移和存储紧凑化。GPU 端粒子生命周期完全绕过 ECS，仅通过缓冲区偏移管理。

---

### 5.3 ParticleSystem Resource

定义粒子外观与行为的资产，通过 Resource 模块（L4）加载，可被多个 ParticleEmitter 共享。

```
struct ParticleSystemDesc:
  // 纹理
  textureAtlas: ResourceHandle<Texture>            // Flipbook 纹理图集
  tilesX: uint32               = 1                 // 图集列数
  tilesY: uint32               = 1                 // 图集行数

  // 生命周期
  duration: float              = -1.0              // -1 = 循环，>0 = 单次播放时长
  startLifetime: FloatRange    = (1.0, 2.0)        // 初始寿命范围
  startSpeed: FloatRange       = (1.0, 5.0)        // 初始速度范围
  startSize: FloatRange        = (0.1, 0.3)        // 初始大小范围
  startColor: ColorRange       = (white, white)    // 初始颜色范围
  startRotation: FloatRange    = (0, 0)            // 初始旋转范围（弧度）

  // 材质
  material: MaterialHandle                         // PBR 材质（支持光照粒子）

  // 空间模式
  localSpace: bool             = false             // true = 发射器局部空间，false = 世界空间

  // 渲染模式
  billboarding: BillboardingMode = BillboardingMode::Screen
  sorting: SortingMode         = SortingMode::None
  renderGeometry: RenderGeometry = RenderGeometry::Billboard

  // 容量
  maxParticles: uint32         = 10000             // 硬性上限

  // 行为模块（最多 8 个）
  moduleCount: uint32          = 0
  modules: ParticleModule[8]

struct FloatRange:
  min: float
  max: float

struct ColorRange:
  min: Color    // RGBA float4
  max: Color

enum BillboardingMode:
  None                                           // 不面向相机（网格粒子）
  Screen                                         // 完全面向屏幕
  YAxis                                          // 仅绕 Y 轴旋转（草地/尘埃）
  Stretched                                      // 沿速度方向拉伸

enum SortingMode:
  None                                           // 不排序（Additive 混合）
  ByDistance                                      // 按距相机距离排序（Alpha 混合）
  ByAge                                          // 按年龄排序（旧粒子在前）

enum RenderGeometry:
  Billboard                                       // 四边形 Billboard
  Mesh                                            // 网格实例化
  Trail                                           // 拖尾/丝带
  Ribbon                                          // 飘带（连续网格）
```

**资产管线集成**：
- ParticleSystem 资产通过 Resource 模块的 Import/Cook 管线处理（见 `06-resource.md`）
- 源格式：`.vfx`（TOML 描述文件，引用纹理/Mesh GUID）
- Cook 输出：二进制 `ParticleSystemDesc`，打包进 Bundle（zstd 压缩）
- 支持热重载：修改 `.vfx` 文件后，Resource 模块触发异步重新加载，所有引用该资产的 Emitter 自动更新

---

### 5.4 ParticleModule（模块化行为）

模块修改粒子属性随生命周期的变化。每个模块独立运作，按数组顺序依次执行。

```
struct ParticleModule:
  type: ModuleType
  enabled: bool               = true
  // 各模块特有数据以 union 或变体方式存储

enum ModuleType:
  ColorOverLifetime                               // 颜色渐变
  SizeOverLifetime                                // 大小曲线
  VelocityOverLifetime                            // 速度偏移（含噪声）
  RotationOverLifetime                            // 旋转速度
  TextureSheetAnimation                           // Flipbook 帧动画
  ForceOverLifetime                               // 外力（重力/风/湍流）
  Collision                                       // 碰撞（世界/平面/球体）
  SubEmitter                                      // 子发射器（死亡/出生/碰撞时触发）
  Noise                                           // Curl Noise 扰动
  Trail                                           // 拖尾配置
  Render                                          // 渲染几何选择覆盖
```

**模块伪代码**：

```
// 通用更新接口（CPU 路径）
Module.Update(particles: Particle[], count: uint32, dt: float, normalizedLifetime: float[]):
  // 各模块实现不同

// GPU 路径：模块参数作为 Uniform/Storage Buffer 传入 Compute Shader
// Shader 内按 module type 分支执行对应逻辑
```

**关键模块说明**：

| 模块 | 参数 | GPU 实现 |
|------|------|----------|
| ColorOverLifetime | Gradient（最多 8 个关键帧） | 1D 纹理查找 或 Shader 内线性插值 |
| SizeOverLifetime | AnimationCurve（最多 8 点） | Uniform 数组 + Shader 插值 |
| VelocityOverLifetime | float3 速度 + Noise 标度 | Curl Noise 3D 纹理采样 |
| ForceOverLifetime | float3 力 + 噪声参数 | 同 VelocityOverLifetime |
| Collision | 碰撞类型 + 反弹系数 + 粒子损失 | SDF 碰撞（世界）/ 解析碰撞（平面/球体） |
| SubEmitter | 触发条件 + ParticleSystem Handle + 数量 | GPU 原子计数器触发子发射 |
| TextureSheetAnimation | 帧率 / 生命周期映射 | tileIndex = floor(normalizedLifetime * frameCount) |

---

### 5.5 GPU Particle Simulation

GPU 路径是主路径，粒子完全在 GPU 缓冲区中生存和模拟，CPU 仅追踪发射器级状态。

#### 缓冲区布局（SoA）

粒子数据以 Structure of Arrays 布局存储，匹配 GPU 缓存行访问模式：

```
// 全局粒子缓冲区（每个发射器分配一段连续区域）
Buffer positions:     float3[]     // 世界位置
Buffer velocities:    float3[]     // 速度
Buffer lifetimes:     float2[]     // x = remaining, y = initial
Buffer sizes:         float[]      // 当前大小
Buffer colors:        uint32[]     // RGBA8 打包
Buffer rotations:     float[]      // 旋转弧度
Buffer tileIndices:   uint32[]     // Flipbook 帧索引
Buffer aliveFlags:    uint32[]     // 0 = 死亡, 1 = 存活（用于紧凑化）
```

#### 双缓冲策略

```
Frame N:
  Simulation: 读取 Buffer A → 写入 Buffer B
  Rendering:  读取 Buffer A（上一帧结果）
Frame N+1:
  Simulation: 读取 Buffer B → 写入 Buffer A
  Rendering:  读取 Buffer B（上一帧结果）
```

- 避免同一帧内 GPU 读写冲突
- 交换通过指针/索引切换实现，无内存拷贝
- 缓冲区大小 = maxParticles * sizeof(所有列)，由 ParticleSystemDesc.maxParticles 决定

#### Compute Shader 调度流程

```
// 1. 发射阶段（ParticleEmit.comp）
//    输入：EmitterParams Uniform（位置、形状、spawnRate、burstCount）
//    输出：在 Buffer B 中初始化新粒子
Dispatch(spawnCountThisFrame / 64 + 1)

// 2. 更新阶段（ParticleUpdate.comp）
//    输入：Buffer A（当前状态）、EmitterParams、ModuleParams、dt
//    输出：Buffer B（更新后状态）
//    逻辑：积分位置/速度、应用模块、检测死亡、更新 tileIndex
Dispatch(maxParticles / 64)

// 3. 紧凑化阶段（ParticleCompact.comp）
//    输入：Buffer B 的 aliveFlags
//    输出：紧凑的存活粒子索引列表 + IndirectDrawArgs
//    逻辑：Prefix Sum 计算存活粒子偏移，写入 indirect draw 参数
Dispatch(maxParticles / 64)
//    输出 indirect draw args:
//      vertexCount = 6（四边形两个三角形）
//      instanceCount = aliveParticleCount
//      firstVertex = 0
//      firstInstance = 0
```

#### 发射器参数上传

每帧通过 Upload Ring Buffer（见 `03b-gpu-resource-bridge.md`）上传所有活跃发射器的参数：

```
struct GPUEmitterParams:
  worldPosition: float3
  worldRotation: quat
  worldScale: float3
  emitterShape: uint32
  emitterSize: float3
  spawnCount: uint32           // 本帧发射数量
  bufferOffset: uint32         // 在全局缓冲区中的起始偏移
  maxParticles: uint32
  timeScale: float
  inheritVelocity: float3
  padding: float
```

---

### 5.6 Particle Renderer

粒子渲染集成到 Scene Renderer（L5，见 `03c-rendering-scene.md`）的渲染管线中，作为独立的 Frame Graph Pass 执行。

#### 渲染管线位置

```
Scene Renderer Pass 顺序:
  1. Shadow Pass
  2. Geometry Pass (Visibility Buffer)
  3. Lighting Resolve
  4. Particle Sim Pass (Compute)          ← 粒子模拟
  5. Particle Render Pass (Graphics)      ← 粒子绘制
  6. Translucency Pass                    ← 透明物体
  7. Post-Processing
```

- 粒子在 Opaque 之后、Translucency 之前渲染
- Additive 混合粒子可跳过排序，直接绘制
- Alpha 混合粒子需要 GPU 排序后绘制

#### Billboard 渲染

```
// Vertex Shader 伪代码
void main():
  // 从粒子缓冲区读取实例数据
  Particle p = particleBuffer[instanceIndex]
  float3 worldPos = p.position
  float size = p.size
  float rotation = p.rotation

  // Billboard 扩展：从粒子位置 + 大小 + 旋转生成四边形顶点
  float2 quadPos = quadVertices[gl_VertexIndex]  // [-1,1] 范围
  float2 rotated = Rotate(quadPos, rotation) * size

  // 根据朝向模式计算偏移
  if billboarding == Screen:
    offset = right * rotated.x + up * rotated.y
  elif billboarding == YAxis:
    offset = right * rotated.x + float3(0, rotated.y, 0)
  elif billboarding == Stretched:
    float3 dir = normalize(p.velocity)
    offset = dir * rotated.y + cross(dir, up) * rotated.x

  worldPosition = worldPos + offset

  // Flipbook UV 计算
  float tileIndex = p.tileIndex
  float2 tileUV = float2(tileIndex % tilesX, tileIndex / tilesX) / float2(tilesX, tilesY)
  float2 cellUV = quadVertices[gl_VertexIndex] * 0.5 + 0.5
  outUV = tileUV + cellUV / float2(tilesX, tilesY)

  outColor = UnpackRGBA8(p.color)
```

#### GPU 排序（Alpha 混合粒子）

对于 `SortingMode::ByDistance` 的粒子系统，在渲染前执行 GPU Bitonic Sort：

```
// ParticleSort.comp
// 输入：粒子位置缓冲区 + 相机位置
// 输出：排序后的索引缓冲区
// 算法：Bitonic Merge Sort（O(n log²n)，完全 GPU 并行）
// 排序键：distance(particle.position, camera.position)
```

- 排序结果写入索引缓冲区，渲染 Pass 通过索引间接访问粒子数据
- Additive 混合粒子（`SortingMode::None`）跳过排序步骤

#### Mesh 粒子渲染

```
// 网格粒子使用 GPU Instancing
// 每个粒子 = 一个 Mesh 实例
// 实例数据缓冲区：per-particle transform（position + rotation + scale）
DrawIndexedIndirect:
  indexCount = meshIndexCount
  instanceCount = aliveParticleCount  // 由 Compact 阶段写入
  vertexOffset = 0
  firstInstance = 0
```

#### Trail / Ribbon 粒子

- Trail：每个粒子维护历史位置环形缓冲区（GPU 侧），Compute Shader 生成顶点条带
- Ribbon：连续粒子间插值生成平滑曲线，Compute Shader 输出顶点缓冲区
- 两者均通过 Compute 生成顶点 → 间接绘制消费

---

### 5.7 CPU Particle Fallback

当 GPU Compute 不可用（CI 环境 SwiftShader、`RHI::Device::SupportsCompute()` 返回 false）或粒子数低于阈值时，自动切换到 CPU 路径。

#### ParticleUpdateSystem

```
System ParticleUpdateSystem:
  Stage: Update
  After: ComputeWorldTransforms
  Reads: ParticleEmitter, Transform, ParticleSystem (via ResourceHandle)
  Writes: Particle (CPU path only)

  逻辑:
    1. Query<ParticleEmitter, Transform> 遍历所有发射器
    2. 对 isGpuPath == false 的发射器：
       a. 根据 spawnRate 和 dt 计算本帧发射数
       b. 通过 ECB 创建新 Entity + Particle Component
       c. Query<Particle> 遍历该发射器的粒子
       d. 更新位置、速度、生命周期
       e. 应用 ParticleModule（CPU 实现）
       f. 标记死亡粒子 → ECB 销毁 Entity
    3. 更新 ParticleEmitter.activeParticleCount
```

#### ParticleRenderSystem

```
System ParticleRenderSystem:
  Stage: PreRender
  After: ParticleUpdateSystem, CullObjects
  Reads: Particle, ParticleEmitter, VisibilityState

  逻辑:
    1. Query<ParticleEmitter, VisibilityState> 过滤可见发射器
    2. 对每个可见发射器，收集其所有存活粒子
    3. 将粒子数据打包上传至 GPU 临时缓冲区（通过 Upload Ring Buffer）
    4. 发起 Instanced Draw Call（与 GPU 路径共享 Vertex/Fragment Shader）
```

#### 自动路径切换

```
VFXWorld::Simulate():
  if device.SupportsCompute() && emitter.activeParticleCount >= CPU_THRESHOLD:
    emitter.isGpuPath = true
    SimulateGPU(...)
  else:
    emitter.isGpuPath = false
    SimulateCPU(...)
```

- `CPU_THRESHOLD` 默认 500，可通过 CVar `vfx.cpu_threshold` 配置
- 切换时需要迁移粒子数据（GPU → CPU 下载 或 CPU → GPU 上传），仅在实际切换时发生
- CI 环境中 `device.SupportsCompute()` 返回 false，所有发射器强制 CPU 路径

---

## 接口

### C++ 公共 API

```cpp
namespace duct::vfx {

class VFXWorld {
public:
    // 生命周期
    static auto Init(ecs::World& world,
                     gpu::GPUResourceBridge& gpuBridge,
                     rhi::RHIDevice& device) -> Result<VFXWorld>;
    static auto Shutdown() -> void;

    // Component 注册（引擎初始化时调用）
    static auto RegisterComponents(ecs::World& world, serial::TypeRegistry& types) -> void;

    // 每帧模拟（由 VFXStepSystem 调用）
    auto SimulateGPU(const rhi::FrameGraph& fg, rhi::RHICommandList cmd) -> void;
    auto SimulateCPU(ecs::World& world, float dt) -> void;

    // 渲染（由 SceneRenderer 调用）
    auto Render(const rhi::FrameGraph& fg, rhi::RHICommandList cmd, const CameraView& camera) -> void;

    // 播放控制
    auto Play(ecs::EntityHandle emitter) -> void;
    auto Stop(ecs::EntityHandle emitter) -> void;
    auto Pause(ecs::EntityHandle emitter) -> void;
    auto ClearAll() -> void;

    // 查询
    auto GetActiveParticleCount(ecs::EntityHandle emitter) const -> uint32_t;
    auto GetEmitterBounds(ecs::EntityHandle emitter) const -> math::AABB;
};

// ECS System：驱动粒子模拟
class VFXStepSystem : public ecs::System {
    ecs::Query<ecs::Read<ParticleEmitter>, ecs::Read<Transform>> emitters;

    void Execute(ecs::World& world, float dt) override;
    // 逻辑：
    //   1. 遍历所有 ParticleEmitter
    //   2. 更新 accumulatedTime、计算 spawnCount
    //   3. 更新 bounds（基于 Transform + emitterSize）
    //   4. 调用 VFXWorld::SimulateGPU 或 SimulateCPU
};

} // namespace duct::vfx
```

### ECS Query 使用模式

Scene Renderer 通过以下 Query 读取粒子数据（只读）：

```cpp
// 可见粒子发射器
auto particleEmitters = world.Query<ecs::Read<LocalToWorld>,
                                    ecs::Read<ParticleEmitter>,
                                    ecs::Read<VisibilityState>>();
```

Scene 的 `CullObjects` System（见 `05-scene-world.md`）将 ParticleEmitter 实体的 `VisibilityState` 写入为 `Visible`/`Culled`，VFXWorld 仅渲染 `Visible` 状态的发射器。

### Lua API（由 Scripting 模块 L8 绑定）

```lua
-- 播放/停止粒子
entity:get_particle_emitter():play()
entity:get_particle_emitter():stop()
entity:get_particle_emitter():pause()

-- 运行时参数修改
entity:get_particle_emitter().spawn_rate = 200.0
entity:get_particle_emitter().time_scale = 0.5

-- 查询
local count = entity:get_particle_emitter():get_active_count()
```

---

## 线程安全

遵循 `threading-model.md` 定义的所有权矩阵：

| 对象 | Owner 线程 | 访问规则 |
|------|-----------|---------|
| VFXWorld | Main | Main 写入，Render 只读（通过 read-only Query） |
| ParticleEmitter Component | Main (ECS) | Job Workers 并发读（System 执行期间），Main 写（ECB 延迟） |
| GPU 粒子缓冲区 | Render | Render 线程独占——Compute dispatch + 绘制命令 |
| ParticleSystem 资产 | Main (Asset Registry) | Job Workers 读（加载），Render 读（GPU 创建） |
| Upload 数据（EmitterParams） | Main 准备 → Transfer 上传 | 通过 Upload Ring Buffer，Fence 同步 |

**关键约束**：
- GPU 粒子模拟和渲染全部在 Render 线程执行（Compute dispatch + Graphics draw）
- CPU 粒子更新在 Main 线程的 ECS System 中执行（可并行到 Job Workers）
- 粒子缓冲区创建/销毁通过 GPU Resource Bridge 提交到 Render 线程
- 不在 Job Worker 中直接调用 Vulkan 函数

---

## 设计决策

| 决策 | 理由 |
|------|------|
| GPU 粒子为主路径，CPU 为回退 | GPU Compute 可处理 10M+ 粒子 @ 60fps。CPU 路径仅用于 CI（SwiftShader Compute 支持有限）和调试 |
| 粒子不作为 ECS Entity（GPU 路径） | 1M+ Entity 创建/销毁/帧会击溃组件迁移性能。Swap-and-Pop 是 O(1) 但批量 10K+ 仍不可接受。GPU 端粒子生命周期通过缓冲区偏移管理，零 ECS 开销 |
| ParticleEmitter 是 ECS Component | 粒子应附着于 Entity——武器枪口火焰、法术特效、脚步尘埃。ECS Component 模型天然支持 Transform 层级、Scene 剔除、序列化 |
| 双缓冲粒子缓冲区 | 避免同一帧内 GPU 读写同一缓冲区的数据竞争。交换通过索引切换，零拷贝 |
| Compute Shader 间接绘制 | GPU 完全驱动粒子渲染——无 CPU 回读。Compact 阶段写入 IndirectDrawArgs，渲染 Pass 直接消费 |
| GPU Bitonic Sort 排序 | Alpha 混合粒子必须从后往前绘制。GPU 排序避免 CPU 回读和带宽开销，O(n log²n) 对 10K 粒子 < 0.1ms |
| ParticleSystem 作为 Resource 资产 | 可复用于多个发射器，支持资产管线 Import/Cook/Hot-Reload，与 Resource 模块统一管理 |
| SoA 缓冲区布局 | GPU 端按列访问（位置/速度/颜色），SoA 布局确保合并内存访问（Coalesced Access），最大化显存带宽利用率 |
| 发射器级视锥剔除 | 粒子发射器作为 ECS Entity 参与 Scene 的 Octree 剔除（见 `05-scene-world.md`）。剔除整个发射器比逐粒子剔除高效得多——一个不可见发射器的 10K 粒子全部跳过 |
| CPU 回退自动切换 | CI 环境和低粒子数场景无需 GPU Compute。切换阈值可配置，切换时迁移数据，对上层透明 |
| 模块化 ParticleModule | 行为可组合——同一 ParticleSystem 可叠加 ColorOverLifetime + ForceOverLifetime + Collision。模块数组顺序决定执行顺序，与 Unity VFX Graph / Unreal Niagara 模式一致 |

---

## 被依赖

- `03c-rendering-scene.md` (L5-Scene Renderer) — Scene Renderer 在粒子渲染 Pass 中调用 `VFXWorld::Render()`，消费粒子几何数据
- `05-scene-world.md` (L5-Scene) — Scene 的 `CullObjects` System 对 ParticleEmitter Entity 执行视锥剔除，写入 VisibilityState
- `11-editor.md` (L11-Editor) — 编辑器 Viewport 中粒子预览、ParticleSystem Inspector 面板、时间轴预览
- `10-scripting.md` (L8-Scripting) — Lua 脚本通过绑定层调用 Play/Stop/参数修改 API
- `30-debugging.md` (Debugging) — Debug Draw 可视化发射器形状、粒子包围盒、发射速率统计
