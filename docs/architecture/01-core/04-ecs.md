# L3: ECS Core

## 职责

Duct Engine 的核心数据架构。ECS（Entity-Component-System）不仅是数据存储层，更是驱动整个引擎逻辑运行的“脊髓”。它通过 **Archetype-based**（基于原型）的存储模型，将内存布局优化至极致，确保 CPU 缓存命中率，并提供自动化的并行调度能力。

### 核心目标与设计哲学

1. **内存局部性（Memory Locality）**：
   同类型组件在内存中连续排列，消除随机访问。通过 SoA（Structure of Arrays）布局，确保 CPU 预取器（Prefetcher）能够高效工作，最大化 L1/L2 缓存利用率。在现代 CPU 架构下，内存访问速度远慢于计算速度，因此减少缓存失效（Cache Miss）是性能优化的重中之重。

2. **数据驱动（Data-Oriented Design）**：
   逻辑与数据完全解耦。对象不再通过复杂的继承树构建，而是通过组件的动态组合。这使得引擎能够支持运行时的动态行为改变，例如在运行时给一个静态物体添加物理组件使其变为动态，或者在调试时动态移除渲染组件。

3. **极致并行（Massive Parallelism）**：
   利用组件读写权限声明，系统能够自动识别无冲突的任务并将其分发到 Job System。这种“自动并行化”是 Duct Engine 支撑大规模场景（如数万个 AI 实体或复杂的物理模拟）的关键。

4. **确定性（Determinism）**：
   保证在相同输入和帧步进下，系统执行顺序和结果的一致性。这对于物理模拟的稳定性、录像回放系统以及基于状态同步的网络架构至关重要。

5. **模块化与解耦（Modularity）**：
   各系统独立运行，互不感知。它们通过观察组件状态的变化进行隐式通信，极大地降低了代码的维护成本和重构难度。

## 依赖

- `02-core-foundation.md` — 提供 Memory Allocators（Pool/TLSF）、Job System、Math 库支持。
- `14-serialization.md` — 同层协作：通过共享的 TypeRegistry 接口提供组件反射和序列化能力。ECS 不直接依赖 Serialization 的实现，仅依赖其注册到 TypeRegistry 的反射信息。
- // 调试/Profiling 支持通过 Core Foundation 的 Tracy 集成提供（02-core-foundation.md），ECS 不直接依赖调试模块
- // Rendering (L2) 通过 ECS Query 读取渲染组件数据 — 这是 Rendering 对 ECS 的依赖，ECS 本身不依赖 Rendering

---

## 核心概念

### Entity（实体）

Entity 是一个轻量级的唯一标识符，本质上是一个 64 位的整数。

#### ID 布局与位域划分
为了平衡实体数量、复用安全性和内存占用，我们将 64 位 ID 划分为两个主要部分：

| 位区间 | 名称 | 长度 | 职责 |
|-------|------|------|------|
| 0 - 39 | **Index** | 40 bits | 实体在内部元数据数组中的索引。支持约 1.1 万亿个实体。 |
| 40 - 63 | **Generation** | 24 bits | 版本号。每当索引被回收并重新分配时增加，用于检测失效句柄。 |

#### 句柄安全与失效检测
引擎不直接暴露原始 `uint64_t`，而是使用 `EntityHandle` 包装类。

```cpp
struct EntityHandle {
    uint64_t id;

    // 提取索引
    uint64_t GetIndex() const { return id & 0x000000FFFFFFFFFF; }
    // 提取版本号
    uint32_t GetGeneration() const { return static_cast<uint32_t>(id >> 40); }
    // 检查是否为空
    bool IsNull() const { return id == 0xFFFFFFFFFFFFFFFF; }
    
    bool operator==(const EntityHandle& other) const { return id == other.id; }
    bool operator!=(const EntityHandle& other) const { return id != other.id; }
};
```

**失效检测流程**：
1. 提取句柄中的 `Index`。
2. 访问全局实体元数据表 `m_EntityMeta[Index]`。
3. 比对元数据表中的 `Generation` 与句柄中的 `Generation`。
4. 如果不匹配，说明该实体已被销毁，句柄已失效（Stale Handle）。
5. 这种机制有效地解决了“ABA 问题”，即旧句柄意外访问到新创建实体的问题。

#### 实体回收算法
- **Free List (空闲列表)**：销毁实体后，其索引被推入一个线程安全的空闲列表。
- **Generation Bump**：在从空闲列表取出索引分配给新实体时，强制增加其 Generation。如果 Generation 溢出，则重置为 1。
- **Sentinel Value**：`0xFFFFFFFFFFFFFFFF` 被保留为 `Entity::Null`。

#### 调试与元数据
- **EntityName**：可选组件。在编辑器中，系统会自动为实体挂载此组件以显示名称。
- **EntityVersion**：内部组件，记录实体的创建帧（Creation Frame）和最后修改帧（Last Modified Frame），用于增量更新和编辑器撤销/重做系统。

---

### Component（组件）

组件是纯粹的数据结构（POD），代表实体的某种属性或状态。

#### 类型注册与 TypeID
利用 C++20 的 `constexpr` 特性，在编译时通过类型名称的哈希值生成唯一的 `TypeID`。

```cpp
template<typename T>
struct ComponentType {
    static constexpr TypeID ID = HashName(TypeName<T>());
    static constexpr size_t Size = sizeof(T);
    static constexpr size_t Alignment = alignof(T);
};
```

#### 组件特性 (Component Traits)
通过模板特化 `ComponentTraits<T>` 定义组件的底层行为：

| 特性 | 描述 | 迁移行为 |
|------|------|---------|
| **IsZeroable** | 是否可以通过 `memset(0)` 初始化 | 使用 `memset` 快速清零 |
| **IsTrivial** | 是否为平凡类型（POD） | 使用 `memcpy` 进行迁移 |
| **IsBlittable** | 是否可以直接进行二进制拷贝 | 支持网络同步和磁盘直接写入 |
| **HasDestructor** | 是否拥有非平凡析构函数 | 迁移或销毁时必须显式调用析构 |
| **IsTag** | 是否为零大小标记组件 | 不占用 Chunk 存储空间 |

#### 组件关系约束
- **ExclusiveGroup**：定义互斥组。例如 `Static` 和 `Dynamic` 属于同一个互斥组，尝试同时添加会导致错误。
- **RequiredComponents**：定义依赖。例如添加 `RigidBody` 组件会自动触发添加 `Transform` 组件。
- **IncompatibleComponents**：定义不兼容。例如 `Player` 和 `AI` 不能同时存在。

#### Singleton Component (单例组件)
用于存储全局唯一的数据，如 `Time`、`InputState`、`GlobalRendererConfig`。
- **存储位置**：World 内部有一个专门的单例存储区，不参与 Archetype 迁移。
- **访问优化**：单例组件的访问不经过 Query 过滤，直接通过 `World::GetSingleton<T>()` 获取指针，开销极低。

#### 脏标记追踪 (Change Tracking)
每个 Chunk 为每种组件维护一个脏位掩码（Dirty Mask）。
- **Bitmask 机制**：每 64 个实体占用一个 `uint64_t` 的掩码位。
- **自动标记**：通过 `SetComponent` 修改数据时，自动设置对应实体的脏位。
- **用途**：`Query<Changed<T>>` 能够跳过所有未发生变化的 Chunk。

---

### Archetype 与内存布局 (Archetype & Memory Layout)

Archetype 是具有相同组件集合的实体的容器。

#### Archetype 身份标识
- **TypeSet**：一个经过排序的 `ComponentID` 列表。
- **Deterministic Hash**：对 `TypeSet` 进行哈希计算。

#### Archetype 图 (Archetype Graph)
Archetype 之间通过组件的增删操作构成一个有向图。

```mermaid
graph TD
    A[Empty] -->|Add Transform| B[Transform]
    B -->|Add Mesh| C[Transform, Mesh]
    B -->|Add Physics| D[Transform, Physics]
    C -->|Add Physics| E[Transform, Mesh, Physics]
    D -->|Add Mesh| E
```

- **边 (Edges)**：代表“添加组件 T”或“移除组件 T”的转换。
- **路径搜索**：当实体需要同时增删多个组件时，系统会计算目标 Archetype，并直接进行一次性迁移。

#### Chunk 详细结构
Chunk 是 Archetype 内部实际存储数据的物理容器，固定大小为 16KB。

**内存布局示意图**：
```
+---------------------------------------+
| Header (128 bytes)                    |
| - Entity Count, Capacity              |
| - Archetype Pointer                   |
| - Next/Prev Chunk Pointers            |
| - Version Stamp                       |
| - Dirty Bitmasks                      |
+---------------------------------------+
| Entity ID Array (8 bytes * Capacity)  |
+---------------------------------------+
| Component Column 0 (Size0 * Capacity) |
+---------------------------------------+
| Component Column 1 (Size1 * Capacity) |
+---------------------------------------+
| ...                                   |
+---------------------------------------+
| Padding (to 16KB)                     |
+---------------------------------------+
```

#### 容量计算公式
`Capacity = (16384 - sizeof(Header)) / (sizeof(EntityID) + sum(sizeof(Components)))`

#### 自由槽位管理
- **Swap-and-Pop**：删除实体时，将 Chunk 末尾的实体移动到被删除的位置，并更新其在实体查找表中的索引。这保证了 Chunk 内部数据的绝对紧凑。
- **O(1) 插入/删除**：由于不需要维护顺序，所有结构修改在 Chunk 层面都是常数时间。

---

### 4. Query 查询引擎 (Query Engine)

Query 是 System 访问数据的唯一合法途径。

#### 查询编译流程
1. **解析表达式**：提取 `All`, `Any`, `None` 约束。
2. **位图过滤**：将约束转换为 512 位的位掩码。
3. **原型匹配**：遍历 World 中所有的 Archetype，执行位运算匹配。
4. **结果缓存**：匹配成功的 Archetype 指针被存入 Query 的缓存列表中。

#### 查询类型
- **`Query<Read<A>, Write<B>>`**：声明读写权限。
- **`Query<A, Changed<B>>`**：增量查询。
- **`Query<A, Optional<C>>`**：可选查询。
- **`Query<None<Disabled>>`**：过滤查询。

#### 迭代优化
- **双层循环**：外层遍历 Archetype，中层遍历 Chunk，内层遍历实体数组。
- **向量化支持**：内层循环由于内存完全连续且对齐，编译器可以轻松生成 SIMD 指令。

---

### 5. System 调度系统 (System Scheduling)

System 承载了引擎的逻辑实现。

#### 系统声明与元数据
```cpp
SYSTEM_DECL(PhysicsSystem)
    .Stage(Stages::Update)
    .Before<AnimationSystem>()
    .After<InputSystem>()
    .Reads<Transform, Config>()
    .Writes<RigidBody, Velocity>()
    .Throttle(60.0f); // 限制为每秒 60 次执行
```

#### 依赖图构建 (DAG)
1. **收集约束**：汇总所有系统的读写声明。
2. **冲突分析**：检测 Write-Write 和 Read-Write 冲突。
3. **构建 DAG**：使用拓扑排序算法构建执行图。
4. **周期检测**：检测图中是否存在环路。

#### 并行调度策略
- **Topological Buckets**：将 DAG 划分为多个桶。同一桶内的系统互不冲突，可以完全并行。
- **Job System 集成**：每个系统被包装为一个 Job，系统内部的 Chunk 迭代也可以进一步拆分为子 Job。

---

### 6. World 与生命周期 (World & Lifecycle)

World 是一个独立的 ECS 运行环境。

#### 核心操作
- **Tick(dt)**：驱动整个 World 向前推进。负责更新时间、执行系统图、处理延迟命令。
- **EntityCommandBuffer (ECB)**：延迟执行结构性修改，保证迭代器安全。

#### 空间流式加载 (Streaming)
- **Sector Management**：World 可以划分为多个 Sector。
- **Lazy Loading**：根据相机位置，动态触发 Sector 的实体创建 and 组件加载。

---

### 7. Prefab 系统 (Prefab System)

Prefab 是实体的序列化模板。

#### 核心架构
- **Prefab Asset**：包含实体层级结构和组件初始值。
- **变体与覆盖 (Variants & Overrides)**：支持属性覆盖和继承链。

---

## 接口

### C++ 核心 API

```cpp
// 1. 组件定义
struct Position { float x, y, z; };
struct Velocity { float vx, vy, vz; };

// 2. 系统实现
class MoveSystem : public System {
public:
    void OnUpdate() override {
        auto query = GetQuery<Write<Position>, Read<Velocity>>();
        
        query.ForEach([](Position& pos, const Velocity& vel) {
            pos.x += vel.vx * Time::DeltaTime();
            pos.y += vel.vy * Time::DeltaTime();
            pos.z += vel.vz * Time::DeltaTime();
        });
    }
};

// 3. 实体操作
void Example(World& world) {
    EntityCommandBuffer ecb(&world);
    Entity e = ecb.CreateEntity();
    ecb.AddComponent<Position>(e, {0, 0, 0});
    ecb.AddComponent<Velocity>(e, {1, 0, 0});
    ecb.Playback();
}
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| **Archetype-based 存储** | 相比 Sparse Set，Archetype 在处理大规模同类实体遍历时具有绝对的 Cache 优势。 |
| **固定大小 Chunk (16KB)** | 16KB 能够很好地适配 L1/L2 缓存。固定大小方便内存池管理。 |
| **延迟结构修改 (ECB)** | 保证了 System 逻辑的纯粹性，消除了复杂的锁机制。 |
| **24/40 位 ID 分配** | 40 位索引足以支撑任何超大规模开放世界，24 位 Generation 极大降低了 ID 碰撞风险。 |
| **显式读写声明** | 换取了完全自动化的并行调度能力。 |
| **SoA (Structure of Arrays)** | 现代 CPU 的预取器对线性内存访问非常友好。 |
| **脏位掩码 (Dirty Bits)** | 避免了每帧全量扫描，支持增量更新。 |
| **ECS 拥有 World Streaming 所有权** | Streaming 状态机、Sector 生命周期、实体创建/销毁由 ECS 统一管理，避免 Scene/Serialization/Resource 之间的状态竞争和职责模糊。Scene 提供空间输入，Serialization 提供格式工具，Resource 提供按需加载——三者均不独立驱动 Streaming。 |

---

## 详细架构设计 (Detailed Architecture)

### 1. Entity ID 位操作细节

为了实现极致的性能，Entity ID 的所有操作都通过位运算完成。

```cpp
namespace duct::ecs {
    using EntityID = uint64_t;

    constexpr uint64_t INDEX_BITS = 40;
    constexpr uint64_t GEN_BITS = 24;
    constexpr uint64_t INDEX_MASK = (1ULL << INDEX_BITS) - 1;
    constexpr uint64_t GEN_MASK = ((1ULL << GEN_BITS) - 1) << INDEX_BITS;

    inline uint64_t GetIndex(EntityID id) { return id & INDEX_MASK; }
    inline uint32_t GetGen(EntityID id) { return static_cast<uint32_t>(id >> INDEX_BITS); }
    inline EntityID MakeID(uint64_t index, uint32_t gen) {
        return (static_cast<uint64_t>(gen) << INDEX_BITS) | (index & INDEX_MASK);
    }
}
```

### 2. Archetype 迁移算法 (BFS)

当实体需要从 Archetype A 迁移到 Archetype B 时，系统会寻找最优路径。

```cpp
Archetype* World::GetOrCreateArchetype(const TypeSet& types) {
    auto it = m_ArchetypeMap.find(types);
    if (it != m_ArchetypeMap.end()) return it->second;

    Archetype* newArch = new Archetype(types);
    m_ArchetypeMap[types] = newArch;

    // 更新图连接
    for (auto typeID : types) {
        TypeSet prevTypes = types;
        prevTypes.erase(typeID);
        Archetype* prevArch = GetOrCreateArchetype(prevTypes);
        prevArch->edges[typeID].add = newArch;
        newArch->edges[typeID].remove = prevArch;
    }

    return newArch;
}
```

### 3. Query 匹配优化

Query 匹配使用位图加速。

```cpp
struct QueryMask {
    Bitset<512> all;
    Bitset<512> any;
    Bitset<512> none;

    bool Matches(const Bitset<512>& archMask) const {
        if ((archMask & all) != all) return false;
        if ((archMask & none).any()) return false;
        if (any.any() && (archMask & any).none()) return false;
        return true;
    }
};
```

### 4. 系统调度 DAG 构建

调度器使用拓扑排序构建执行计划。

```cpp
void Scheduler::BuildGraph(const std::vector<System*>& systems) {
    m_Nodes.clear();
    for (auto sys : systems) {
        Node& node = m_Nodes[sys];
        for (auto other : systems) {
            if (sys == other) continue;
            if (HasConflict(sys, other)) {
                AddEdge(sys, other);
            }
        }
    }
    m_Plan = TopologicalSort(m_Nodes);
}
```

### 5. Chunk 内存对齐细节

为了支持 SIMD，每个组件列都必须对齐。

```cpp
size_t AlignUp(size_t size, size_t alignment) {
    return (size + alignment - 1) & ~(alignment - 1);
}

void Archetype::ComputeLayout() {
    size_t offset = sizeof(ChunkHeader);
    offset = AlignUp(offset, 8); // Entity IDs
    m_EntityOffset = offset;
    offset += m_Capacity * sizeof(EntityID);

    for (auto& type : m_Types) {
        offset = AlignUp(offset, type.alignment);
        m_Offsets[type.id] = offset;
        offset += m_Capacity * type.size;
    }
}
```

### 6. 空间流式加载 (Sector Management)

World 被划分为多个 Sector，每个 Sector 对应一个磁盘文件。

> **ECS 是 World Streaming 的唯一权威数据源。** Scene 模块通过 ECS Query 发现需要流式加载的区域，但 Streaming 的状态机、Sector 管理、实体生命周期由 ECS 模块完全掌控。

```cpp
class Sector {
    AABB m_Bounds;
    std::string m_FilePath;
    bool m_IsLoaded;
    std::vector<EntityID> m_Entities;

    void Load(World& world) {
        if (m_IsLoaded) return;
        auto data = VFS::Read(m_FilePath);
        m_Entities = Serialization::DeserializeSector(world, data);
        m_IsLoaded = true;
    }

    void Unload(World& world) {
        if (!m_IsLoaded) return;
        for (auto e : m_Entities) world.DestroyEntity(e);
        m_IsLoaded = false;
    }
};
```

#### World Streaming 所有权

World Streaming 涉及多个模块协作，但所有权边界必须清晰：

| 模块 | 所有权范围 | 说明 |
|------|-----------|------|
| **ECS（本模块）** | Sector 状态机（Loaded/Active/Dormant/Unloaded）、实体创建/销毁 per Sector、Streaming 优先级队列 | ECS 是 Streaming 的唯一权威数据源，决定 Sector 的完整生命周期 |
| **Scene** (05-scene-world.md) | SceneSection 组件（AABB bounds、LOD level）、空间查询 | Scene 提供 SceneSection 作为 ECS Streaming 的输入，Scene 本身不管理 Sector 生命周期 |
| **Serialization** (14-serialization.md) | Chunk-based 序列化格式、Sector 数据持久化 | Serialization 是 ECS Streaming 调用的底层工具，提供 format 和 compression，不决定加载时机 |
| **Resource** (06-resource.md) | Sector 内资产加载（纹理、Mesh 等） | Resource 不知道 Sector 的存在，仅按需加载资产；ECS 通过 ResourceHandle 引用资产 |

### 7. Prefab 覆盖系统 (Override System)

变体只存储与父级不同的组件。

```cpp
struct PrefabOverride {
    ComponentID typeID;
    std::vector<uint8_t> data; // 序列化后的差异数据
};

struct PrefabVariant {
    AssetHandle parent;
    std::vector<PrefabOverride> overrides;

    Entity Instantiate(World& world) {
        Entity e = world.Instantiate(parent);
        for (auto& ov : overrides) {
            world.SetComponentData(e, ov.typeID, ov.data);
        }
        return e;
    }
};
```

---

## 性能目标 (Performance Targets)

| 指标 | 目标值 | 测试环境 |
|------|-------|---------|
| **实体创建速度** | 1,000,000 / sec | Ryzen 5950X, Single Thread |
| **组件迭代速度** | 500,000,000 / sec | Transform Update, Parallel |
| **Query 匹配开销** | < 0.1ms | 10,000 Archetypes |
| **系统调度开销** | < 0.05ms | 500 Systems |
| **内存利用率** | > 90% | Chunk Fill Rate |

---

## 常见问题 (FAQ)

**Q: 为什么选择 Archetype 而不是 Sparse Set?**
A: Archetype 在处理大规模同类实体（如 10 万个粒子或植被）时，内存访问是完全线性的，这在 3D 引擎中至关重要。Sparse Set 虽然在结构修改上更快，但遍历性能较差。

**Q: 如何处理跨实体的组件引用?**
A: 使用 `EntityHandle`。永远不要存储指向组件的原始指针，因为 Archetype 迁移会导致内存地址失效。

**Q: 系统可以有状态吗?**
A: 推荐将状态存储在单例组件或普通组件中。系统本身应该是无状态的，以便于重放和多线程调度。

---

## 术语表 (Glossary)

- **SoA (Structure of Arrays)**: 将对象的属性拆分为多个数组存储，而不是存储对象数组。
- **AOS (Array of Structures)**: 传统的对象数组存储方式。
- **Sync Point (同步点)**: 帧循环中处理延迟命令的特定时刻。
- **Topological Sort (拓扑排序)**: 一种对有向无环图进行线性排序的算法。
- **SIMD (Single Instruction, Multiple Data)**: 单指令多数据流，现代 CPU 的向量化加速技术。

---

## 变更追踪与延迟操作 (Change Tracking & Deferred Operations)

### Entity Command Buffer (ECB) 内部实现

ECB 使用一个环形缓冲区存储命令，以减少分配开销。

```cpp
class EntityCommandBuffer {
    struct Command {
        enum Type { Create, Destroy, Add, Remove };
        Type type;
        EntityID entity;
        ComponentID component;
        void* data;
    };

    std::vector<Command> m_Queue;

    void Playback(World& world) {
        for (auto& cmd : m_Queue) {
            switch (cmd.type) {
                case Command::Create: world.InternalCreate(cmd.entity); break;
                case Command::Destroy: world.InternalDestroy(cmd.entity); break;
                case Command::Add: world.InternalAdd(cmd.entity, cmd.component, cmd.data); break;
                case Command::Remove: world.InternalRemove(cmd.entity, cmd.component); break;
            }
        }
        m_Queue.clear();
    }
};
```

### 脏标记传播细节

脏标记在 Chunk 层面进行聚合，以加速 Query 过滤。

```cpp
void Chunk::MarkDirty(uint32_t entityIndex, ComponentID typeID) {
    uint32_t typeIndex = m_Archetype->GetTypeIndex(typeID);
    m_DirtyMasks[typeIndex] |= (1ULL << (entityIndex % 64));
    m_Archetype->MarkChunkDirty(this, typeID);
}
```

---

## 序列化与版本控制 (Serialization & Versioning)

### 组件版本迁移

当组件结构发生变化时，序列化系统会自动处理迁移。

```cpp
struct Transform_V1 { float3 pos; };
struct Transform_V2 { float3 pos; quat rot; };

void Migrate(Transform_V1& oldData, Transform_V2& newData) {
    newData.pos = oldData.pos;
    newData.rot = quat::Identity();
}
```

### 二进制布局稳定性

为了支持热重载和快速加载，组件的二进制布局在同一主版本内保持稳定。

---

## 网络集成 (Networking Integration)

### 状态同步 (State Replication)

基于脏标记的增量同步。

```cpp
void NetSystem::OnUpdate() {
    auto query = GetQuery<Changed<Networked>>();
    query.ForEachChunk([](Chunk& chunk) {
        if (chunk.IsDirty<Networked>()) {
            Net::SendDelta(chunk);
        }
    });
}
```

### 预测与回滚 (Prediction & Rollback)

ECS 的确定性使得回滚变得简单：只需恢复 World 的快照并重新 Tick。

---

## 脚本绑定 (Scripting Binding)

### Lua / sol2 集成

通过元编程自动生成 Lua 绑定。

```cpp
void BindECS(lua_state* L) {
    sol::state_view lua(L);
    lua.new_usertype<EntityHandle>("Entity",
        "add_transform", [](EntityHandle e, float3 p) { ... },
        "get_transform", [](EntityHandle e) { ... }
    );
}
```

---

## 编辑器集成 (Editor Integration)

### Inspector 自动生成

利用反射信息自动构建 UI。

```cpp
void DrawInspector(Entity e) {
    for (auto& comp : world.GetComponents(e)) {
        if (ImGui::CollapsingHeader(comp.Name())) {
            DrawFields(comp);
        }
    }
}
```

### 选中与 Gizmos

编辑器世界中的实体可以引用游戏世界中的实体，实现跨世界的交互。

---

## 性能优化技巧 (Performance Optimization)

### 缓存行填充 (Cache Line Padding)

防止伪共享（False Sharing）。

```cpp
struct alignas(64) ThreadLocalData {
    uint32_t counter;
    char padding[60];
};
```

### 预取指令 (Prefetching)

在迭代大 Chunk 前手动触发预取。

```cpp
void Iterate(Chunk& chunk) {
    _mm_prefetch(chunk.Data(), _MM_HINT_T0);
    // ... 处理逻辑
}
```

---

## 详细系统阶段分解 (Detailed System Stage Breakdown)

### 1. PreUpdate 阶段
- **职责**：处理输入、更新时间、清理上一帧的临时状态。
- **典型系统**：`InputSystem`, `TimeSystem`, `EventCleanupSystem`。

### 2. Update 阶段
- **职责**：执行核心游戏逻辑、AI 决策、状态机更新。
- **典型系统**：`AISystem`, `PlayerControllerSystem`, `GameplayLogicSystem`。

### 3. PostUpdate 阶段
- **职责**：物理模拟、动画更新、Transform 传播。
- **典型系统**：`PhysicsSystem`, `AnimationSystem`, `TransformSystem`（计算 WorldTransform）。

### 4. PreRender 阶段
- **职责**：可见性剔除、LOD 计算、渲染数据准备。
- **典型系统**：`CullingSystem`, `LODSystem`, `RenderDataSystem`。

---

## 内存管理深度解析 (Memory Management Deep Dive)

### 1. Chunk 分配器
使用 **Pool Allocator** 管理固定大小的 Chunk。
- **优势**：消除碎片，分配/释放速度极快（O(1)）。
- **实现**：内部维护一个空闲 Chunk 链表。

### 2. 组件数据对齐
所有组件列起始地址强制 32 字节对齐，以支持 AVX-512 指令集。

### 3. 线程局部存储 (TLS)
ECB 在每个线程拥有独立的存储空间，避免竞争。

---

## 框架对比 (Comparison with other ECS)

| 特性 | Duct ECS | EnTT | Unity DOTS | Flecs |
|------|----------|------|------------|-------|
| **存储模型** | Archetype | Sparse Set | Archetype | Archetype |
| **遍历性能** | 极高 (SoA) | 高 | 极高 (SoA) | 极高 (SoA) |
| **结构修改开销** | 中 | 低 | 中 | 中 |
| **并行调度** | 自动 (DAG) | 手动 | 自动 (C# Job) | 自动 |
| **脚本支持** | Lua (原生) | 需第三方 | C# | C/C++ |

---

## 典型用例分析 (Typical Use Cases)

### 1. 物理模拟 (Physics Simulation)
物理引擎作为 ECS 系统运行，读取 `Transform` 和 `RigidBody` 组件，计算后更新 `Transform`。

```cpp
void PhysicsSystem::OnUpdate() {
    auto query = GetQuery<Write<Transform>, Read<RigidBody>>();
    query.ForEach([](Transform& t, const RigidBody& rb) {
        // 调用 Jolt Physics 接口
        Jolt::UpdateBody(rb.handle, t.pos, t.rot);
    });
}
```

### 2. 动画混合 (Animation Blending)
动画系统读取 `AnimationState`，计算骨骼矩阵并存储在 `Skeleton` 组件中。

```cpp
void AnimationSystem::OnUpdate() {
    auto query = GetQuery<Write<Skeleton>, Read<AnimationState>>();
    query.ForEach([](Skeleton& sk, const AnimationState& as) {
        sk.matrices = BlendAnimations(as.clips, as.weights);
    });
}
```

### 3. AI 行为树 (AI Behavior Trees)
AI 系统每隔几帧运行一次（通过 Throttle），更新 `AIContext`。

```cpp
void AISystem::OnUpdate() {
    auto query = GetQuery<Write<AIContext>, Read<Perception>>();
    query.ForEach([](AIContext& ctx, const Perception& p) {
        ctx.behaviorTree.Tick(p.sensedEntities);
    });
}
```

---

## 最佳实践 (Best Practices)

1. **优先使用小组件**：将数据拆分为更小的组件，以提高 Query 的灵活性和 Cache 命中率。
2. **避免在 System 中存储状态**：所有状态应存储在组件中，使 System 保持无状态。
3. **合理使用 Tag 组件**：Tag 组件不占空间，是进行实体分类的高效手段。
4. **减少结构修改频率**：频繁的 Add/Remove Component 会导致大量的 Archetype 迁移，应尽量合并操作。
5. **利用脏标记**：对于不需要每帧更新的逻辑，务必使用 `Changed<T>` 过滤。

---

## 未来扩展 (Future Extensions)

1. **GPU ECS**：将部分 Archetype 的存储 and 计算迁移到 GPU，利用 Compute Shader 进行超大规模并行处理。
2. **分布式 ECS**：支持跨机器的实体同步，为大型多人在线游戏提供底层支持。
3. **可视化调试器**：开发专门的 ECS 调试工具，实时查看 Archetype 图和系统执行计划。

---

## 组件生命周期回调 (Component Lifecycle Callbacks)

### 1. OnAdd
当组件被添加到实体时触发。用于初始化资源或建立引用。

```cpp
void OnAdd(Entity e, Transform& t) {
    // 初始化逻辑
}
```

### 2. OnRemove
当组件从实体移除时触发。用于清理资源。

```cpp
void OnRemove(Entity e, MeshRenderer& mr) {
    // 释放 GPU 资源
}
```

### 3. OnChange
当组件数据被修改时触发。

---

## 系统分组与层级 (System Grouping & Hierarchy)

### 1. 逻辑分组
将功能相关的系统组织在一起。

```cpp
auto group = world.CreateSystemGroup<PhysicsGroup>();
group->AddSystem<CollisionSystem>();
group->AddSystem<SolverSystem>();
```

### 2. 层级调度
Group 可以作为一个整体参与依赖分析。

---

## 世界流式加载与 Sector 管理 (World Streaming & Sector Management)

### 1. Sector 划分
将世界划分为固定大小的网格（如 100m x 100m）。

### 2. 动态加载逻辑
根据玩家位置动态加载/卸载 Sector。

```cpp
void StreamingSystem::OnUpdate() {
    float3 playerPos = GetPlayerPos();
    for (auto& sector : m_Sectors) {
        float dist = Distance(playerPos, sector.center);
        if (dist < LoadDistance) sector.Load(world);
        else if (dist > UnloadDistance) sector.Unload(world);
    }
}
```

---

## 调度算法深度解析 (Scheduling Algorithms Deep Dive)

### 1. 周期检测 (Tarjan's Algorithm)
在构建系统依赖图时，使用 Tarjan 算法寻找强连通分量（SCC）。如果 SCC 的大小大于 1，说明存在循环依赖。

### 2. 拓扑排序 (Kahn's Algorithm)
使用 Kahn 算法对系统进行排序。算法维护每个节点的入度，并将入度为 0 的节点放入队列。每次从队列取出一个节点，将其从图中移除，并更新其邻居的入度。

### 3. 桶式并行 (Topological Buckets)
将拓扑排序的结果划分为多个“桶”。桶 0 包含所有初始入度为 0 的系统，桶 1 包含所有在桶 0 完成后入度变为 0 的系统。同一桶内的系统可以完全并行执行。

---

## 内存布局优化 (Memory Layout Optimization)

### 1. 缓存行对齐 (Cache Line Alignment)
Chunk Header 和每个组件列的起始地址都强制 64 字节对齐，以匹配现代 CPU 的缓存行大小，防止伪共享。

### 2. 预取策略 (Prefetching Strategy)
在 ForEachChunk 迭代中，系统会提前预取下一个 Chunk 的数据到 L1 缓存。

---

## 变更合并逻辑 (Command Buffer Merging)

### 1. 冗余消除
如果在同一帧内对同一实体执行了 `Add<A>` 然后 `Remove<A>`，ECB 会在 Playback 前将其抵消。

### 2. 批量迁移
如果一个实体在同一帧内被添加了多个组件，ECB 会计算最终的 Archetype，并执行一次性迁移，而不是多次中间迁移。

---

## 预制体实例化细节 (Prefab Instantiation Details)

### 1. 深度克隆 (Deep Clone)
实例化 Prefab 时，系统会递归遍历实体树。

### 2. ID 重映射 (ID Remapping)
在克隆过程中，系统会维护一个旧 ID 到新 ID 的映射表，以确保组件内部的实体引用（如 Parent/Child）在实例化后依然正确。

---

## 被依赖

- **L3: Serialization** — 通过 TypeRegistry 读取 ECS 的 Component 存储布局和 EntityHandle 结构，实现组件的自动序列化。
- **L5: Scene & World** — 场景树的节点本质上是带有 `Transform` 组件的实体。
- **L6: Physics** — 物理引擎通过 `PhysicsSystem` 读取 `Transform` 并更新 `RigidBody` 状态。
- **L7: AI/Nav** — 寻路代理作为组件挂载，行为树作为系统运行。
- **L8: Animation** — 骨骼数据存储在组件中。
- **L10: Scripting** — Lua 脚本通过绑定层访问 ECS API。
- **L11: Editor** — 编辑器的所有操作最终都转化为对 ECS World 的修改。
- **L26: Networking** — 基于脏位追踪的组件增量同步是网络层的基础。
