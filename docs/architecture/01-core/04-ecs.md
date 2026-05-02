# L3: ECS (EnTT-based)

## 职责

Duct Engine 的核心数据架构。ECS（Entity-Component-System）不仅是数据存储层，更是驱动整个引擎逻辑运行的"脊髓"。基于 EnTT 库实现——我们构建 System DAG 调度层和 World 管理，EnTT 提供底层 Component 存储和 Query 引擎。

### 核心目标与设计哲学

1. **内存局部性（Memory Locality）**：
   EnTT 的 dense storage（默认）将同类型组件在内存中连续排列，消除随机访问。CPU 预取器能够高效工作，最大化 L1/L2 缓存利用率。基于 EnTT 基准测试：dense storage 遍历性能与自定义 SoA 相近（~5% 差异）。

2. **数据驱动（Data-Oriented Design）**：
   逻辑与数据完全解耦。对象不再通过复杂的继承树构建，而是通过组件的动态组合。这使得引擎能够支持运行时的动态行为改变，例如在运行时给一个静态物体添加物理组件使其变为动态，或者在调试时动态移除渲染组件。

3. **极致并行（Massive Parallelism）**：
   利用组件读写权限声明，System DAG 能自动识别无冲突的任务并将其分发到 Job System。这种"自动并行化"是 Duct Engine 支撑大规模场景（如数万个 AI 实体或复杂的物理模拟）的关键。

4. **确定性（Determinism）**：
   保证在相同输入和帧步进下，系统执行顺序和结果的一致性。这对于物理模拟的稳定性、录像回放系统以及基于状态同步的网络架构至关重要。

5. **模块化与解耦（Modularity）**：
   各系统独立运行，互不感知。它们通过观察组件状态的变化进行隐式通信，极大地降低了代码的维护成本和重构难度。

## 依赖

- `02-core-foundation.md` — 提供 Memory Allocators（Pool/TLSF）、Job System、Math 库支持。
- `14-serialization.md` — 同层协作：通过共享的 TypeRegistry 接口提供组件反射和序列化能力。ECS 不直接依赖 Serialization 的实现，仅依赖其注册到 TypeRegistry 的反射信息。
- **EnTT** — header-only，零链接依赖。通过 vcpkg 引入，编译期集成，无运行时链接开销。
- // 调试/Profiling 支持通过 Core Foundation 的 Tracy 集成提供（02-core-foundation.md），ECS 不直接依赖调试模块
- // Rendering (L2) 通过 ECS Query 读取渲染组件数据 — 这是 Rendering 对 ECS 的依赖，ECS 本身不依赖 Rendering

---

## 核心概念

### Entity（实体）

Entity 是一个轻量级的唯一标识符，由 EnTT 内部管理。

#### 类型定义

```cpp
namespace duct::ecs {
    // 包装 entt::entity，提供模块隔离和类型安全
    using Entity = entt::entity;

    // 空实体哨兵
    constexpr Entity NullEntity = entt::null;
}
```

- **内部表示**：`entt::entity` 默认为 `uint32_t`（可通过 `ENTT_USE_64BIT` 启用 64 位）。包含 index + generation，由 EnTT 内部管理位分配。
- **Generation 检查**：EnTT 自动维护版本号，销毁实体后重新分配时 generation 递增，解决 ABA 问题。
- **Null 哨兵**：`entt::null` 为空实体标识，等价于旧设计的 `Entity::Null`。
- **EntityHandle**：我们保留 `EntityHandle` 包装类，提供类型安全和模块隔离，避免模块间直接依赖 entt 头文件细节。

```cpp
struct EntityHandle {
    Entity entity;

    bool IsNull() const { return entity == entt::null; }
    bool operator==(const EntityHandle& other) const { return entity == other.entity; }
    bool operator!=(const EntityHandle& other) const { return entity != other.entity; }
};
```

#### 调试与元数据
- **EntityName**：可选组件。在编辑器中，系统会自动为实体挂载此组件以显示名称。
- **EntityVersion**：内部组件，记录实体的创建帧和最后修改帧，用于增量更新和编辑器撤销/重做系统。

---

### Component（组件）

组件是纯粹的数据结构（POD），代表实体的某种属性或状态。

#### 类型标识

EnTT 使用 `entt::type_info` / `entt::type_index` 管理运行时类型标识，无需自定义 TypeID 生成。我们的 TypeRegistry（02-core-foundation.md）仍负责序列化元数据注册——两者职责不重叠：

| 系统 | 职责 |
|------|------|
| `entt::type_index` | 运行时组件存储身份（哪个 pool） |
| `TypeRegistry` | 编译期注册的序列化元数据（字段布局、版本号、迁移函数） |

#### 组件特性 (Component Traits)

通过模板特化 `ComponentTraits<T>` 定义组件的底层行为：

| 特性 | 描述 | EnTT 影响 |
|------|------|----------|
| **IsZeroable** | 是否可以通过 `memset(0)` 初始化 | 使用 `memset` 快速清零 |
| **IsTrivial** | 是否为平凡类型（POD） | 使用 `memcpy` 进行迁移 |
| **IsBlittable** | 是否可以直接进行二进制拷贝 | 支持网络同步和磁盘直接写入 |
| **HasDestructor** | 是否拥有非平凡析构函数 | EnTT 的 `in_place_delete` 策略 |
| **IsTag** | 是否为零大小标记组件 | EnTT 的 `empty_type` 优化 |

#### 组件关系约束
- **ExclusiveGroup**：定义互斥组。例如 `Static` 和 `Dynamic` 属于同一个互斥组，尝试同时添加会导致错误。通过 `entt::registry::on_construct<T>()` 回调强制执行。
- **RequiredComponents**：定义依赖。例如添加 `RigidBody` 组件会通过 `on_construct<RigidBody>` 回调自动触发添加 `Transform` 组件。
- **IncompatibleComponents**：定义不兼容。例如 `Player` 和 `AI` 不能同时存在，通过 `on_construct` 回调检查并拒绝。

#### Singleton Component (单例组件)

用于存储全局唯一的数据，如 `Time`、`InputState`、`GlobalRendererConfig`。

```cpp
// EnTT 的 ctx 机制提供单例存储
auto& time = registry.ctx().emplace<Time>(dt);
auto& input = registry.ctx().get<InputState>();
```

- **存储位置**：`entt::registry::ctx<Singleton>` — 不参与常规 view/group 遍历。
- **访问优化**：单例组件的访问不经过 Query 过滤，直接通过 `registry.ctx().get<T>()` 获取，开销极低。

#### 脏标记追踪 (Change Tracking)

EnTT 不内置脏标记。我们通过以下方式实现：

- **手动脏标记**：组件内嵌 `bool dirty` 字段，System 修改后设置。
- **快照比较**：对需要增量更新的组件，在帧起始保存快照，帧末比较差异。
- **`entt::registry::on_update<T>()`**：监听组件修改事件，触发脏标记设置。

---

### Registry（注册表）

`entt::registry` 是 `duct::ecs::World` 的底层存储引擎。

```cpp
entt::registry → duct::ecs::World 的底层存储
- entity + entt::basic_registry → entity identity and component storage
- dense storage (default) or sparse storage (per-component opt-in)
- entt::view<T...> → iterate all entities with T components (cache-friendly, pool iteration)
- entt::group<T...> → pre-sorted groups for even faster iteration
  (owning group sorts by T, partial/non-owning variants)
- entt::registry::compact() → defragment component storage on demand
```

#### 存储策略选择

| 策略 | 适用场景 | 声明方式 |
|------|---------|---------|
| **dense storage**（默认） | 大部分组件，高频遍历 | 无需额外声明 |
| **sparse storage** | 低频访问、稀疏分布的组件 | `ENTT_SPARSE_PAGE` 自定义或 `entt::sparse_set` 特化 |

#### 迭代模式

- **`entt::view`**：遍历拥有指定组件的所有实体。内部遍历最小 pool，对其他 pool 做包含检查。适用于绝大多数查询。
- **`entt::group`**：预排序的组件组，拥有型（owning）group 将组件在内存中重排为连续布局，遍历速度最快。适用于高频、固定组件组合（如 `Transform + LocalToWorld`）。
- **`registry::compact()`**：按需整理组件池碎片，在 Sector 卸载后调用。

---

### Query（查询）

Query 是 System 访问数据的唯一合法途径。基于 EnTT 的 view/group 机制：

```cpp
// 读写声明
entt::view<Position, const Velocity>  → Read<Velocity>, Write<Position>

// 拥有型分组（最快遍历）
entt::group<Position, const LocalToWorld> → owning group for fast iteration

// 生命周期回调（替代 OnAdd/OnRemove/OnChange）
entt::registry::on_construct<T>()  → 组件添加时触发
entt::registry::on_destroy<T>()    → 组件移除时触发
entt::registry::on_update<T>()     → 组件修改时触发

// 排除查询
entt::view<Position>(entt::exclude<Disabled>)  → None<Disabled>

// 可选组件
entt::view<T>(entt::exclude_t<D>) 模式或多次 view 查询
```

#### Changed<T> 实现

EnTT 无内置脏标记。Changed<T> 通过以下方式实现：

1. **组件内嵌脏字段**：`struct T { bool dirty; /* ... */ };`，System 修改后设置，查询时过滤。
2. **on_update 回调**：`registry.on_update<T>().connect<&MarkDirty>()`，自动标记。
3. **快照比较**：对关键组件保存帧起始快照，帧末 diff。

---

### System DAG（系统调度）

System DAG 是 Duct Engine 在 EnTT 之上构建的调度层，负责依赖分析和并行执行。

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
3. **构建 DAG**：拓扑排序构建执行图。
4. **周期检测**：检测图中是否存在环路。

#### 并行调度策略

- **Topological Buckets**：将 DAG 划分为多个桶。同一桶内的系统互不冲突，可以完全并行。
- **Job System 集成**：每个系统被包装为一个 Job，系统内部的 view 迭代也可以进一步拆分为子 Job。

#### 系统实现模式

系统从 `GetQuery<Write<A>, Read<B>>()` 变为直接使用 EnTT view：

```cpp
class MoveSystem : public System {
    void OnUpdate() override {
        auto view = m_World.view<Position, const Velocity>();
        view.each([](auto entity, Position& pos, const Velocity& vel) {
            pos.x += vel.vx * dt;
            pos.y += vel.vy * dt;
            pos.z += vel.vz * dt;
        });
    }
};
```

---

### World（世界）

World 是一个独立的 ECS 运行环境，管理一个 `entt::registry` 实例。

#### 核心操作

- **Tick(dt)**：驱动整个 World 向前推进。负责更新时间、执行系统图、处理延迟命令。
- **EntityCommandBuffer (ECB)**：延迟执行结构性修改，保证迭代器安全。

#### 延迟结构修改

`entt::registry::defer()` 提供迭代安全的延迟结构修改：

```cpp
registry.defer([&] {
    auto e = registry.create();
    registry.emplace<Position>(e, 0.f, 0.f, 0.f);
    registry.emplace<Velocity>(e, 1.f, 0.f, 0.f);
});
```

我们的 `duct::ecs::ECB` 在 `defer()` 之上封装，增加命令合并（冗余消除、批量迁移）。

#### 空间流式加载 (Streaming)

- **Sector Management**：World 可以划分为多个 Sector。
- **Lazy Loading**：根据相机位置，动态触发 Sector 的实体创建和组件加载。

> **ECS 是 World Streaming 的唯一权威数据源。** Scene 模块通过 ECS Query 发现需要流式加载的区域，但 Streaming 的状态机、Sector 管理、实体生命周期由 ECS 模块完全掌控。

```cpp
class Sector {
    AABB m_Bounds;
    std::string m_FilePath;
    bool m_IsLoaded;
    std::vector<Entity> m_Entities;

    void Load(entt::registry& registry) {
        if (m_IsLoaded) return;
        auto data = VFS::Read(m_FilePath);
        m_Entities = Serialization::DeserializeSector(registry, data);
        m_IsLoaded = true;
    }

    void Unload(entt::registry& registry) {
        if (!m_IsLoaded) return;
        for (auto e : m_Entities) registry.destroy(e);
        m_IsLoaded = false;
    }
};
```

#### World Streaming 所有权

| 模块 | 所有权范围 | 说明 |
|------|-----------|------|
| **ECS（本模块）** | Sector 状态机（Loaded/Active/Dormant/Unloaded）、实体创建/销毁 per Sector、Streaming 优先级队列 | ECS 是 Streaming 的唯一权威数据源，决定 Sector 的完整生命周期 |
| **Scene** (05-scene-world.md) | SceneSection 组件（AABB bounds、LOD level）、空间查询 | Scene 提供 SceneSection 作为 ECS Streaming 的输入，Scene 本身不管理 Sector 生命周期 |
| **Serialization** (14-serialization.md) | Chunk-based 序列化格式、Sector 数据持久化 | Serialization 是 ECS Streaming 调用的底层工具，提供 format 和 compression，不决定加载时机 |
| **Resource** (06-resource.md) | Sector 内资产加载（纹理、Mesh 等） | Resource 不知道 Sector 的存在，仅按需加载资产；ECS 通过 ResourceHandle 引用资产 |

---

### Prefab（预制体）

Prefab 是实体的序列化模板。

#### 核心架构
- **Prefab Asset**：包含实体层级结构和组件初始值。
- **变体与覆盖 (Variants & Overrides)**：支持属性覆盖和继承链。

#### 序列化与实例化

Prefab 利用 `entt::registry` 的组件迭代和 `entt::meta`（可选）反射实现序列化/反序列化。Override 系统和变体模式不变——变体只存储与父级不同的组件。

```cpp
struct PrefabOverride {
    entt::id_type typeID;          // entt::type_index
    std::vector<uint8_t> data;     // 序列化后的差异数据
};

struct PrefabVariant {
    AssetHandle parent;
    std::vector<PrefabOverride> overrides;

    Entity Instantiate(entt::registry& registry) {
        Entity e = InstantiateParent(registry, parent);
        for (auto& ov : overrides) {
            ApplyOverride(registry, e, ov.typeID, ov.data);
        }
        return e;
    }
};
```

实例化时系统递归遍历实体树，维护旧 ID 到新 ID 的映射表，确保组件内部的实体引用（如 Parent/Child）在实例化后依然正确。

---

## 接口

### C++ 核心 API

```cpp
namespace duct::ecs {
    using Entity = entt::entity;
    constexpr Entity NullEntity = entt::null;

    // World 包装 entt::registry
    class World {
    public:
        // 实体操作
        Entity CreateEntity();
        void DestroyEntity(Entity e);

        // 组件操作
        template<typename T, typename... Args>
        T& AddComponent(Entity e, Args&&... args);

        template<typename T>
        void RemoveComponent(Entity e);

        template<typename T>
        T& GetComponent(Entity e);

        template<typename T>
        bool HasComponent(Entity e);

        // 单例
        template<typename T, typename... Args>
        T& SetSingleton(Args&&... args);

        template<typename T>
        T& GetSingleton();

        // 查询
        template<typename... Owned, typename... Get, typename... Exclude>
        auto View(entt::get_t<Get...> = {}, entt::exclude_t<Exclude...> = {});

        // 公共查询辅助（Phase 2+ — 高层模块不应直接使用 EnTT）
        template<typename T> [[nodiscard]] auto TryGetComponent(EntityHandle entity) noexcept -> T*;
        template<typename T> [[nodiscard]] auto TryGetComponent(EntityHandle entity) const noexcept -> const T*;
        template<typename... T> [[nodiscard]] auto HasAllComponents(EntityHandle entity) const noexcept -> bool;
        template<typename... Component, typename Fn> void ForEachEntityWith(Fn&& func);
        template<typename... Component, typename Fn> void ForEachEntityWith(Fn&& func) const;

        // 生命周期
        void Tick(float dt);

        // 底层访问（模块内部使用）
        entt::registry& Registry() { return m_Registry; }

    private:
        entt::registry m_Registry;
        std::unique_ptr<Scheduler> m_Scheduler;
        std::vector<std::unique_ptr<System>> m_Systems;
    };

    // System 基类
    class System {
    public:
        virtual void OnUpdate() = 0;
        virtual ~System() = default;
    protected:
        World& m_World;
        entt::registry& m_Registry;
    };

    // ECB 包装
    class ECB {
    public:
        void CreateEntity();
        void DestroyEntity(Entity e);
        template<typename T> void AddComponent(Entity e, T&& data);
        template<typename T> void RemoveComponent(Entity e);
        void Playback();  // 内部调用 registry.defer() + 命令合并
    };
}
```

#### 示例系统

```cpp
// 移动系统
class MoveSystem : public System {
    void OnUpdate() override {
        auto view = m_Registry.view<Position, const Velocity>();
        view.each([](auto entity, Position& pos, const Velocity& vel) {
            pos.x += vel.vx * dt;
            pos.y += vel.vy * dt;
            pos.z += vel.vz * dt;
        });
    }
};

// 物理系统
class PhysicsSystem : public System {
    void OnUpdate() override {
        auto view = m_Registry.view<Transform, const RigidBody>();
        view.each([](auto entity, Transform& t, const RigidBody& rb) {
            Jolt::UpdateBody(rb.handle, t.pos, t.rot);
        });
    }
};

// 排除查询
class ActiveAISystem : public System {
    void OnUpdate() override {
        auto view = m_Registry.view<AIContext, Perception>(entt::exclude<Disabled>);
        view.each([](auto entity, AIContext& ctx, const Perception& p) {
            ctx.behaviorTree.Tick(p.sensedEntities);
        });
    }
};
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| **使用 EnTT 替代自定义 Archetype ECS** | EnTT 是 C++ ECS 事实标准（MIT 协议，header-only，零依赖），被 Minecraft Bedrock、War Thunder 等商业项目验证。节省 ~10K 行底层实现代码，将工程精力集中于 System DAG 调度和引擎集成 |
| **自定义 System DAG 调度层** | EnTT 不提供 System 依赖分析和并行调度。我们在其之上构建拓扑排序驱动的桶式并行调度，集成 JobSystem |
| **entt::view 而非 entt::group** | group 需要预先排序存储，适用场景有限。view 对大部分查询足够高效，且数据结构动态性更好。仅对极高频率固定组合（如 Transform + LocalToWorld）考虑 group |
| **保留 EntityHandle 包装** | 提供类型安全和模块隔离，避免模块间直接依赖 entt 头文件细节。编译边界清晰 |
| **保留 TypeRegistry 用于序列化** | entt::meta 是运行时反射（较重），我们的 TypeRegistry 是编译期注册（轻量）。序列化走 TypeRegistry，编辑器/脚本 binding 可选 entt::meta |
| **ECB 基于 entt::registry::defer()** | defer() 已提供迭代安全的结构修改。我们的 ECB 封装增加命令合并（冗余消除、批量迁移） |
| **ECS 拥有 World Streaming 所有权（不变）** | 与 EnTT 无关 — 架构原则不变。ECS Sector 状态机不变，底层用 entt::registry 存储 Sector 实体 |

---

## 性能目标

| 指标 | 目标值 | 测试环境 |
|------|-------|---------|
| **实体创建速度** | 1,000,000 / sec | Ryzen 5950X, Single Thread |
| **组件迭代速度** | 500,000,000 / sec | Transform Update, Parallel |
| **系统调度开销** | < 0.05ms | 500 Systems |

> 基于 EnTT 基准测试：dense storage 遍历性能与自定义 SoA 相近（~5% 差异）。EnTT 的 `compact()` 可按需整理碎片。

---

## 组件生命周期回调

EnTT 通过信号机制提供组件生命周期回调：

### 1. OnConstruct（替代 OnAdd）
当组件被添加到实体时触发。用于初始化资源或建立引用。

```cpp
registry.on_construct<Transform>().connect<&OnTransformAdded>();
```

### 2. OnDestroy（替代 OnRemove）
当组件从实体移除时触发。用于清理资源。

```cpp
registry.on_destroy<MeshRenderer>().connect<&OnMeshRendererRemoved>();
```

### 3. OnUpdate（替代 OnChange）
当组件通过 `registry.replace<T>()` 或 `registry.patch<T>()` 修改时触发。

```cpp
registry.on_update<Transform>().connect<&OnTransformChanged>();
```

---

## 系统分组与层级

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

## 系统阶段分解

| 阶段 | 职责 | 典型系统 |
|------|------|---------|
| **PreUpdate** | 处理输入、更新时间、清理上一帧的临时状态 | `InputSystem`, `TimeSystem`, `EventCleanupSystem` |
| **Update** | 执行核心游戏逻辑、AI 决策、状态机更新 | `AISystem`, `PlayerControllerSystem`, `GameplayLogicSystem` |
| **PostUpdate** | 物理模拟、动画更新、Transform 传播 | `PhysicsSystem`, `AnimationSystem`, `TransformSystem` |
| **PreRender** | 可见性剔除、LOD 计算、渲染数据准备 | `CullingSystem`, `LODSystem`, `RenderDataSystem` |

---

## 最佳实践

1. **优先使用小组件**：将数据拆分为更小的组件，以提高 view 的灵活性和 Cache 命中率。
2. **避免在 System 中存储状态**：所有状态应存储在组件中，使 System 保持无状态，便于重放和多线程调度。
3. **合理使用 Tag 组件**：Tag 组件（`entt::tag` 或零大小类型）不占空间，是进行实体分类的高效手段。
4. **减少结构修改频率**：频繁的 emplace/erase 会导致 pool 碎片，应尽量合并操作或使用 ECB 批量执行。
5. **优先使用 view**：除非有极高频率的固定组件组合需求，否则 `entt::view` 足够高效。`entt::group` 需要预排序，动态性较差。
6. **使用 defer 保证迭代安全**：在 System 迭代期间需要创建/销毁实体或增删组件时，必须通过 ECB 或 `registry.defer()` 延迟执行。
7. **跨实体引用使用 EntityHandle**：永远不要存储指向组件的原始指针，因为 pool 重排会导致地址失效。

---

## 常见问题

**Q: 为什么选择 EnTT 而不是自定义 Archetype ECS?**
A: EnTT 是 C++ ECS 事实标准，MIT 协议，header-only，被 Minecraft Bedrock、War Thunder 等商业项目验证。自定义 ECS 需要约 10K 行底层代码（Archetype 图、Chunk 管理、Query 匹配、ECB），而 EnTT 开箱即用。我们将工程精力集中于 EnTT 不提供的 System DAG 调度和引擎集成。

**Q: EnTT 的 Sparse Set 存储比 Archetype 慢吗?**
A: 在遍历同类型组件时，Archetype 的 SoA 布局理论上更优。但 EnTT 的 dense storage 遍历性能与自定义 SoA 相近（~5% 差异），且在结构修改（增删组件）上更快。对于 3D 引擎的典型工作负载，这个差异可以忽略。

**Q: 如何处理跨实体的组件引用?**
A: 使用 `EntityHandle`。永远不要存储指向组件的原始指针，因为 EnTT pool 重排会导致内存地址失效。

**Q: 系统可以有状态吗?**
A: 推荐将状态存储在单例组件或普通组件中。系统本身应该是无状态的，以便于重放和多线程调度。

**Q: 什么时候用 entt::group 而不是 entt::view?**
A: 仅当有极高频率的固定组件组合（如每帧遍历数十万实体的 `Transform + LocalToWorld`）时考虑 group。group 需要预排序存储，增删组件时有额外开销。绝大多数场景 view 足够。

**Q: Changed<T> 怎么实现?**
A: EnTT 不内置脏标记。三种方式：(1) 组件内嵌 `bool dirty` 字段；(2) `registry.on_update<T>()` 回调自动标记；(3) 帧起始快照比较。推荐方式 1，最简单高效。

---

## 未来扩展

1. **GPU ECS**：将部分组件存储和计算迁移到 GPU，利用 Compute Shader 进行超大规模并行处理。EnTT 的 `compact()` 和自定义 allocator 为此提供基础。
2. **分布式 ECS**：支持跨机器的实体同步，为大型多人在线游戏提供底层支持。详见 `26-networking.md`。
3. **可视化调试器**：开发专门的 ECS 调试工具，实时查看 System DAG 执行计划和组件池状态。

---

## 术语表

- **EnTT**: C++ ECS 库，MIT 协议，header-only，提供 entity/component/storage/view/group/registry/signal 等原语
- **dense storage**: EnTT 默认存储策略，组件在内存中连续排列，遍历缓存友好
- **sparse storage**: EnTT 可选存储策略，适用于低频访问、稀疏分布的组件
- **entt::view**: 遍历拥有指定组件的所有实体，内部遍历最小 pool
- **entt::group**: 预排序组件组，拥有型 group 将组件在内存中重排为连续布局
- **entt::registry**: 核心容器，管理实体和组件的生命周期
- **entt::registry::defer()**: 延迟执行结构修改，保证迭代安全
- **entt::registry::ctx()**: 单例/上下文数据存储，不参与常规遍历
- **Sync Point (同步点)**: 帧循环中处理延迟命令的特定时刻
- **Topological Sort (拓扑排序)**: 一种对有向无环图进行线性排序的算法
- **SIMD (Single Instruction, Multiple Data)**: 单指令多数据流，现代 CPU 的向量化加速技术

---

## 被依赖

- **L3: Serialization** — 通过 TypeRegistry 读取 ECS 的 Component 存储布局和 EntityHandle 结构，实现组件的自动序列化。
- **L5: Scene & World** — 场景树的节点本质上是带有 `Transform` 组件的实体。
- **L6: Physics** — 物理引擎通过 `PhysicsSystem` 读取 `Transform` 并更新 `RigidBody` 状态。
- **L7: AI/Nav** — 寻路代理作为组件挂载，行为树作为系统运行。
- **L8: Animation** — 骨骼数据存储在组件中。
- **L10: Scripting** — Lua 脚本通过绑定层访问 ECS API。
- **L11: Editor** — 编辑器的所有操作最终都转化为对 ECS World 的修改。
- **Networking** — 基于脏位追踪的组件增量同步是网络层的基础。
