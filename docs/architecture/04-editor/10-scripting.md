---
id: scripting
layer: 8
title: Scripting
status: planned
group: tools
cmake_targets: []
depends_on: [core, ecs]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L8: Scripting

> **状态：** docs-only / `planned`。无 CMake target，无实现代码。本文是规划文档，不是现行实现说明。

## 职责

提供运行时脚本能力，允许游戏逻辑用脚本语言编写，支持与 ECS 的双向绑定和编辑器内热重载。脚本层是引擎"逻辑可编程性"的核心——它桥接了 C++ 高性能底层与 Lua 快速迭代的游戏逻辑层，使得策划和设计师无需重新编译引擎即可修改游戏行为。

### 核心目标与设计哲学

1. **快速迭代（Rapid Iteration）**：
   游戏逻辑用脚本编写，修改后通过 Hot Reload 立即生效，无需重启引擎。编辑-测试循环从"编译-链接-重启"的数分钟缩短到"保存-刷新"的数秒。

2. **安全隔离（Safe Isolation）**：
   脚本运行在沙箱化的 Lua VM 中，脚本崩溃不应导致引擎崩溃。错误通过 pcall 边界捕获、记录日志并降级处理，而非 propagate 到 C++ 调用栈。

3. **双向绑定（Bidirectional Binding）**：
   脚本可以创建/查询/修改 ECS Entity 和 Component，C++ System 可以调用脚本函数。绑定层通过 sol2 实现零手写胶水代码的自动类型转换。

4. **多 VM 隔离（Multi-VM Isolation）**：
   每个 World 拥有独立的 Lua VM 实例，确保多个 World（如编辑器预览窗口）之间脚本互不干扰。World 销毁时 VM 随之清理。

5. **可调试性（Debuggability）**：
   编辑器内置 Lua 调试器，支持断点、单步执行、变量检查、调用栈查看。开发期全功能调试，发布期可剥离。

## 依赖

- `04-ecs.md` — 脚本可创建 Entity、读写 Component、调用 System
- `02-core-foundation.md` — 文件 I/O、Logging、Tracy Profiler 集成
- `01-platform.md` — 通过 ActionMap 查询输入，事件订阅

---

## 语言选择：Lua（首选）

| 候选 | 优势 | 劣势 |
|------|------|------|
| **Lua (LuaJIT)** | 极快（JIT）、极轻量、嵌入成熟、游戏行业标准 | 语法老旧 |
| Wren | 现代语法、原生 OOP | 生态小、JIT 不成熟 |
| C# (NativeAOT) | 生态丰富、编辑器脚本统一 | 重量、嵌入复杂 |

**推荐**：**先用 Lua + LuaJIT**，后续如需 C# 可通过插件系统扩展。

### Lua 运行时配置

| 配置项 | 开发期 | 发布期 | 说明 |
|--------|--------|--------|------|
| **解释器** | LuaJIT 2.1 | LuaJIT 2.1 | JIT 编译，性能接近 C |
| **JIT 开关** | `jit.on()` | `jit.on()` | 发布期也可关闭（`jit.off()`）以减少内存 |
| **GC 模式** | Incremental | Incremental | 增量 GC，步长限制防卡顿 |
| **Debug 库** | 加载 | 可选剥离 | 调试钩子、断点支持 |
| **IO 库** | VFS 沙箱 | VFS 沙箱 | 禁止直接文件系统访问 |
| **OS 库** | 部分禁用 | 部分禁用 | 禁止 `os.execute()`、`os.exit()` |
| **FFI 库** | 禁用 | 禁用 | 安全考虑，禁止直接 C 调用 |
| **内存上限** | 256MB | 64MB | 每 VM 可配置 |

---

## 架构

```
┌──────────────────────────────────────────────────────────┐
│           Script Host (Lua VM per World)                 │
│  ┌─────────────┐  ┌──────────────────────────────────┐   │
│  │ Lua 脚本     │  │    C++ ECS Binding (sol2)        │   │
│  │ (游戏逻辑)   │  │  ┌──────────┐ ┌──────────────┐  │   │
│  │             │  │  │ Entity   │ │ Component    │  │   │
│  │ ┌─────────┐ │  │  │ API      │ │ API          │  │   │
│  │ │ Module  │ │  │  ├──────────┤ ├──────────────┤  │   │
│  │ │ System  │ │  │  │ World    │ │ Math Types   │  │   │
│  │ │(require)│ │  │  │ API      │ │(vec3/quat)   │  │   │
│  │ └─────────┘ │  │  ├──────────┤ ├──────────────┤  │   │
│  │             │  │  │ Event    │ │ Coroutine    │  │   │
│  │ ┌─────────┐ │  │  │ System   │ │ Scheduler    │  │   │
│  │ │Coroutine│ │  │  └──────────┘ └──────────────┘  │   │
│  │ │ System  │ │  └──────────────────────────────────┘   │
│  │ └─────────┘ │                                         │
│  └─────────────┘                                         │
└──────────────────────────────────────────────────────────┘
           ⬆ ⬇ 绑定层 (sol2 + duct::script 命名空间)
┌──────────────────────────────────────────────────────────┐
│              ECS World                                    │
│   Entity · Component · System                            │
└──────────────────────────────────────────────────────────┘
```

### 绑定方案

使用 **sol2**（现代 C++ Lua 绑定库）减少手写胶水代码。sol2 通过 C++ 模板元编程自动生成 Lua-C++ 类型转换、函数重载解析、属性访问器等胶水代码。性能关键路径（每帧调用的 OnUpdate）通过 sol2 的 `sol::function` 缓存函数引用，避免每次按名称查找的开销。

---

## 核心设计原则

| 原则 | 说明 |
|------|------|
| **零崩溃传播** | 所有脚本回调（OnCreate/OnUpdate/OnDestroy/OnCollision）通过 `sol::protected_function` 调用，Lua 错误被捕获为 C++ 日志，不触发 C++ 异常或 abort |
| **一 World 一 VM** | 每个 `duct::ecs::World` 拥有独立的 `lua_State*`，World 间完全隔离。编辑器预览窗口创建临时 World/VM，关闭即清理 |
| **VFS 封装文件访问** | 脚本加载、`require()` 搜索路径、模块缓存全部走 Virtual File System，禁止直接文件系统访问 |
| **热重载无状态保留** | 热重载时销毁旧脚本实例并重新初始化，不尝试序列化/迁移 Lua 状态 |
| **ECS 访问走 ECB 延迟** | World 结构修改（创建/销毁 Entity、增删 Component）通过 ECB 延迟执行，保证迭代安全 |
| **绑定即文档** | C++ 侧通过 `duct::script::Expose*()` 系列函数显式注册类型和函数，未注册者 Lua 不可见——注册表即 API 文档 |

---

## 模块划分

### 1. Lua VM 管理

负责 `lua_State*` 的创建、配置、销毁，以及 VM 与 World 的生命周期绑定。

#### VM 创建流程

```
ScriptHost::CreateForWorld(world):
  1. lua_State* L = luaL_newstate()
  2. luaL_openlibs(L)                           // 加载标准库
  3. 移除危险库函数:
     - os.execute → nil
     - os.exit → nil
     - io.popen → nil
     - debug.setmetatable → 保留但限制
     - package.loadlib → nil
  4. 注入 VFS 包装的文件 I/O 函数:
     - 替换 io.open / io.lines 为 VFS 版本
     - 替换 loadfile / dofile 为 VFS 路径解析版本
     - 注册自定义 searcher 到 package.searchers
  5. 设置 GC 参数:
     - lua_gc(L, LUA_GCSETPAUSE, 150)   // GC 暂停阈值
     - lua_gc(L, LUA_GCSETSTEPMUL, 200) // GC 步长倍数
     - lua_gc(L, LUA_GCSETSTEP, 16384)  // 单步最大分配字节数
  6. 设置内存限制回调:
     - lua_setallocf(L, &script::MemoryLimitAlloc, &allocCtx)
  7. 注册 C++ 绑定:
     - ExposeMathTypes(L)        // vec2, vec3, vec4, quat, mat4
     - ExposeECSAPI(L, world)    // Entity, Component, World
     - ExposeUtilityAPI(L)       // Log, Input, Time
     - ExposeCoroutineAPI(L)     // WaitForSeconds, WaitForFrame
  8. 返回 ScriptHost{ L, world }
```

#### VM 销毁流程

```
ScriptHost::Destroy():
  1. 调用所有活动脚本实例的 OnDestroy()
  2. 取消所有活跃协程 (coroutine.yield → nil)
  3. 清除 sol::reference 缓存（让 Lua GC 回收对象）
  4. lua_gc(L, LUA_GCCOLLECT, 0)   // 全量 GC
  5. lua_close(L)
```

#### VM 配置

```
ScriptHostDesc:
  memoryLimitMB: uint32 = 256           // 内存上限（0 = 无限制）
  instructionLimit: uint32 = 0          // 指令计数上限（0 = 无限制）
  gcPause: int = 150                    // GC 暂停阈值
  gcStepMul: int = 200                  // GC 步长倍数
  gcStepSize: int = 16384               // 单步最大分配字节数
  enableDebug: bool = true              // 加载 debug 库（发布期 false）
  enableFFI: bool = false               // 启用 FFI 库（默认禁用）
  sandboxedPaths: string[] = {}         // 允许脚本访问的 VFS 路径白名单
```

---

### 2. Script Component 生命周期（深入）

#### ScriptComponent 数据结构

```
Component ScriptComponent:
  scriptType: Lua | Blueprint       // 脚本类型
  scriptPath: string                // 脚本文件路径（Lua）或 Blueprint 资源路径
  loaded: bool                       // 是否已加载
  luaTableRef: int                  // Lua 对象引用（仅 Lua 类型）
  blueprintHandle: ResourceHandle<BlueprintAsset>  // Blueprint 资源句柄（仅 Blueprint 类型）
  instanceVariables: map<string, variant>  // 蓝图暴露变量的运行时值（仅 Blueprint 类型）
  state: ScriptState                // 当前生命周期状态
  errorCount: uint32                // 累计错误次数（用于错误降级）
  lastError: string                 // 最近一次错误的详细信息
```

注意：`scriptType` 决定使用 `luaTableRef` 还是 `blueprintHandle`。两种类型共享 `scriptPath` 字段用于查找。

#### ScriptState 状态机

```
状态机:
  [Unloaded] → [Loading] → [Loaded] → [Running]
       ↓           ↓          ↓           ↓
  [Error]    [Error]    [Error]     [Error]
       ↓           ↓          ↓           ↓
  [Unloaded]  ←  OnDestroy + GC 回收

状态转换:
  Unloaded → Loading:  实体挂载 ScriptComponent，引擎开始加载脚本文件
  Loading → Loaded:    脚本文件语法正确，Lua 环境已创建，OnCreate 尚未调用
  Loading → Error:     脚本文件不存在 / 语法错误 / require 依赖缺失
  Loaded → Running:    OnCreate() 调用成功
  Loaded → Error:      OnCreate() 抛出未捕获错误
  Running → Error:     OnUpdate() / OnCollisionEnter() 等回调抛出错误
  * → Unloaded:        实体销毁 / ScriptComponent 移除 / Hot Reload
```

#### 完整生命周期回调顺序

```
1. ScriptHost::LoadScript(scriptPath)
   ├── 检查模块缓存（若已缓存则跳过加载）
   ├── VFS 读取脚本文件
   ├── luaL_loadbuffer() → 编译为 Lua chunk
   ├── pcall 执行 chunk → 获取脚本返回的 table（模块表）
   ├── 验证必需回调函数存在（至少要有 OnCreate 或 OnUpdate 之一）
   └── 创建 sol::table 实例，存储 luaTableRef

2. OnPrepare(entity)         【可选，加载后、激活前调用】
   └── 用于一次性初始化、预加载资源、验证配置

3. OnCreate(entity)          【必需回调之一，实体激活时调用一次】
   ├── entity 参数为创建此脚本的 EntityHandle
   ├── 脚本在此处创建子 Entity、订阅事件、初始化协程
   └── 错误处理：pcall 包裹，失败 → ScriptState = Error，记录日志

4. OnUpdate(entity, dt)      【每帧调用，主循环回调】
   ├── entity: 此脚本挂载的实体
   ├── dt: 帧间隔（秒），受 Time.timeScale 影响
   └── 错误处理：pcall 包裹，连续 3 帧错误 → 暂停此脚本 60 帧后重试

5. OnLateUpdate(entity, dt)  【可选，所有 OnUpdate 执行完毕后调用】
   └── 用于需要所有脚本完成 Update 后的逻辑（如摄像机跟随）

6. OnFixedUpdate(entity, fixedDt)  【可选，固定物理步进时调用】
   └── fixedDt = 1/60 或自定义值，用于物理相关逻辑

7. OnDestroy(entity)         【实体销毁 / 脚本移除时调用】
   ├── 脚本在此处取消事件订阅、释放外部资源
   ├── 错误处理：pcall 包裹，失败仅记录日志（不阻止销毁）
   └── 调用后 luaTableRef 置空，GC 回收

碰撞回调（仅当实体有 Collider 组件时）:

8. OnCollisionEnter(entity, other, contact)
   ├── other: 碰撞对方的 EntityHandle
   └── contact: 接触点信息表 {point, normal, impulse}

9. OnCollisionExit(entity, other)

10. OnTriggerEnter(entity, other)
11. OnTriggerExit(entity, other)

输入回调（可选，需显式启用）:

12. OnInput(entity, actionName, value)
    └── 当绑定的 Action 状态变化时调用
```

#### 错误处理与降级策略

```
脚本错误分级:
  Level 1 - 警告:    OnUpdate 中偶尔的 nil 访问 → 记录日志，继续执行
  Level 2 - 暂停:    连续 3 帧错误 → 暂停脚本 60 帧（~1秒），之后复位错误计数重试
  Level 3 - 禁用:    恢复后再次连续错误 → 禁用 ScriptComponent，需编辑器手动重新启用
  Level 4 - 崩溃:    VM 级致命错误（如 C stack overflow）→ 销毁此脚本的 VM，
                      所有同 World 脚本迁移到新 VM，原有脚本实例全部重建（触发全局热重载效果）

错误日志格式:
  [ScriptError] path="scripts/player.lua" entity=12345 callback="OnUpdate" line=42
  error="attempt to index a nil value (field 'transform')"
  state=Loaded errorCount=2 nextAction=Continue

恢复策略:
  - 暂停期：每帧跳过此脚本的 OnUpdate，但仍调用 OnLateUpdate/OnFixedUpdate
  - 恢复时：调用 OnEnable(entity)（若脚本定义了此回调）
  - 若脚本未定义 OnEnable，直接恢复 OnUpdate 调用
```

#### 脚本状态与序列化

```
序列化 ScriptComponent 时:
  保存:
    - scriptType, scriptPath, state (仅 Unloaded/Loaded/Running/Error)
    - instanceVariables (Blueprint 类型)
    - 不保存 luaTableRef (Lua GC 资源无法跨会话保持)
    - 不保存协程状态
  加载:
    - state = Loading → 重新加载脚本文件 → OnCreate()
    - 脚本内部状态丢失 (符合设计决策"热重载不保留状态")

跨会话保持状态（推荐方式）:
  使用 ECS Component 存储持久数据，脚本在 OnCreate 中从 Component 恢复:
  
  -- 保存状态
  Component.SetData("PlayerState", { health = self.health, ammo = self.ammo })
  
  -- OnCreate 中恢复
  function OnCreate(entity)
      local state = Component.GetData(entity, "PlayerState")
      self.health = state.health or 100
      self.ammo = state.ammo or 30
  end
```

---

### 3. ECS 绑定系统（深入）

将 `duct::ecs::World` 的核心 API 安全、高效地暴露给 Lua。绑定层负责类型转换、内存安全、错误处理和性能优化。

#### Entity 在 Lua 中的表示

```
Entity 在 Lua 中是一个轻量级 userdata:
  - 内部存储: EntityHandle { entity: entt::entity, worldId: uint32 }
  - 有效性检查: 每次 API 调用前检查 entity != entt::null
  - World 绑定: worldId 用于多 World 场景下定位正确的 registry
  - 生命周期: Entity Lua 对象仅是一个句柄，Entity 销毁后句柄变为"悬空"状态

Lua 端操作:
  entity:IsValid() → bool            // 检查实体是否仍然存在
  entity:GetWorld() → World          // 获取所属 World
  entity:GetID() → uint32            // 获取实体 ID (entt::to_integral)
  entity:Destroy()                    // 销毁此实体（通过 ECB 延迟执行）
```

#### Component 读写

```lua
-- 组件读写使用 sol2 的 usertype 绑定
-- C++ 组件在 Lua 中映射为同名表（table）或 userdata

-- 获取组件（返回副本或引用取决于组件大小策略）
local t = entity:GetComponent("Transform")
-- 等价于 entity.transform（属性风格，如果注册了 property）

-- 设置组件
entity:SetComponent(t)

-- 检查组件是否存在
if entity:HasComponent("RigidBody") then ... end

-- 添加新组件
entity:AddComponent("RigidBody", { mass = 10.0, isKinematic = false })

-- 移除组件
entity:RemoveComponent("RigidBody")
```

#### 组件访问策略：拷贝 vs 引用

```
小尺寸组件（≤ 64 bytes）:
  - GetComponent 返回 Lua table 拷贝
  - 修改后必须调用 SetComponent 回写
  - 例: Transform, Velocity, Tag
  
  pro: 无悬空引用，GC 安全，修改显式可见
  con: 拷贝开销（但 ≤ 64 bytes 可忽略）

大尺寸组件（> 64 bytes）:
  - GetComponent 返回 userdata 引用（指向 ECS 存储）
  - 直接修改 userdata 字段即可（无需 SetComponent）
  - 修改自动触发 on_update 信号
  - 例: MeshData, Skeleton, AnimationState
  
  pro: 零拷贝，效率高
  con: 引用可能因 entity 重构/销毁而悬空（引擎保证在同一帧内有效）

策略选择:
  - 在组件注册时通过 ComponentTraits::IsCopyOnAccess 控制
  - 默认策略: sizeof(T) ≤ 64 → 拷贝; > 64 → 引用
```

#### Tag 操作

```lua
-- Tag 操作（Tag 是零大小组件，仅用作标记/过滤）
entity:AddTag("Player")
entity:HasTag("Player")  → true
entity:RemoveTag("Player")
entity:GetTags() → {"Player", "Enemy", "Boss"}  -- 返回所有 Tag 列表
```

#### Query 系统

```lua
-- 基本查询
local entities = World.Query("Transform", "RigidBody")
for i, e in ipairs(entities) do
    local rb = e:GetComponent("RigidBody")
    rb:ApplyForce(vec3(0, 0, 100))
end

-- 排除查询
local activeEntities = World.Query("Transform", "AI"):Exclude("Disabled")

-- 可选组件查询
local results = World.Query("Transform"):Optional("MeshRenderer")

-- 带过滤器
local nearby = World.Query("Transform", "Health")
    :Where(function(pos, health)
        return pos:DistanceTo(playerPos) < 100.0 and health.current > 0
    end)

-- 排序查询
local sorted = World.Query("Transform"):OrderBy("position.y"):Asc()
```

#### 批量操作

```lua
-- ECB 批量修改（推荐，在一次延迟执行中完成所有修改）
World.BeginBatch()
  for i = 1, 1000 do
      local e = World.CreateEntity("Transform", "Bullet")
      e:SetComponent(Transform{ position = startPos + offset * i })
  end
World.EndBatch()  -- 所有创建在此处一次性提交

-- 批量组件操作
World.ForEach("Transform", "Velocity", function(entity, t, v)
    t.position = t.position + v.velocity * dt
    entity:SetComponent(t)
end)
```

#### 事件系统

```lua
-- 碰撞事件
World.OnCollision(function(e1, e2, contact)
    if e1:HasTag("Player") then
        Audio.Play("hit_sound", e1.position)
    end
end)

-- 触发器事件
World.OnTrigger("CheckpointZone", function(trigger, entity)
    if entity:HasTag("Player") then
        GameLogic.SaveCheckpoint(trigger.position)
    end
end)

-- 组件变更事件
World.OnComponentAdded("Health", function(entity, health)
    if health.current <= 0 then
        World.ScheduleDestroy(entity, 0.1)  -- 延迟销毁
    end
end)

World.OnComponentRemoved("Weapon", function(entity)
    entity:AddComponent("Unarmed")
end)

-- 自定义事件（脚本间通信）
World.Broadcast("EnemyDefeated", { position = pos, points = 100 })

-- 订阅自定义事件
World.Subscribe("EnemyDefeated", function(data)
    Score.Add(data.points)
    Effects.Play("explosion", data.position)
end)

-- 取消订阅（OnDestroy 中自动取消）
local handle = World.Subscribe("EnemyDefeated", callback)
World.Unsubscribe(handle)
```

---

### 4. World API 完整参考

#### 实体操作

| API | 说明 | 示例 |
|-----|------|------|
| `World.CreateEntity(...components)` | 创建含指定 Component 的 Entity | `World.CreateEntity("Transform", "MeshRenderer")` |
| `World.DestroyEntity(entity)` | 销毁 Entity（通过 ECB 延迟） | `entity:Destroy()` |
| `World.EntityExists(entity)` | 检查 Entity 是否仍然有效 | `if World:EntityExists(e) then ... end` |
| `World.GetEntityCount()` | 获取 World 中活跃 Entity 数量 | `local count = World:GetEntityCount()` |
| `World.FindEntity(name)` | 按名称查找 Entity | `World:FindEntity("MainCamera")` |
| `World.FindEntitiesByTag(tag)` | 按 Tag 查找所有匹配 Entity | `World:FindEntitiesByTag("Enemy")` |
| `World.InstantiatePrefab(path)` | 实例化预制体 | `World:InstantiatePrefab("prefabs/enemy.lua")` |
| `World.DestroyAllWithTag(tag)` | 批量销毁 | `World:DestroyAllWithTag("Projectile")` |

#### 查询操作

| API | 说明 |
|-----|------|
| `World.Query(...components)` | 查询所有匹配的 Entity |
| `World.Query():Exclude(...components)` | 排除含指定组件的 Entity |
| `World.Query():Optional(...components)` | 包含可选组件 |
| `World.Query():Where(filterFn)` | 自定义过滤函数 |
| `World.Query():OrderBy(field)` | 排序 |
| `World.Query():Limit(n)` | 限制返回数量 |
| `World.Query():First()` | 返回第一个匹配 Entity |
| `World.Query():Count()` | 返回匹配数量 |
| `World.ForEach(...components, callback)` | 高效遍历（比 Query + loop 更快） |

#### 单例操作

| API | 说明 |
|-----|------|
| `World.GetSingleton("ComponentName")` | 获取全局单例 |
| `World.SetSingleton("ComponentName", data)` | 设置全局单例 |
| `World.HasSingleton("ComponentName")` | 检查单例是否存在 |

#### 时间与帧信息

| API | 说明 |
|-----|------|
| `World.GetDeltaTime()` | 获取帧间隔（秒，受 timeScale 影响） |
| `World.GetUnscaledDeltaTime()` | 获取真实帧间隔（不受 timeScale 影响） |
| `World.GetTotalTime()` | 获取总运行时间（秒） |
| `World.GetFrameCount()` | 获取总帧数 |
| `World.GetTimeScale()` | 获取当前时间缩放 |

#### 场景与层级

| API | 说明 |
|-----|------|
| `World.GetRootEntities()` | 获取所有无父级的根 Entity |
| `entity:GetParent()` | 获取父 Entity |
| `entity:GetChildren()` | 获取所有子 Entity |
| `entity:SetParent(parent)` | 设置父 Entity |
| `entity:FindChild(name)` | 按名称查找子 Entity |

#### 调试与日志

| API | 说明 |
|-----|------|
| `Log.Info(msg)` | 信息日志 |
| `Log.Warn(msg)` | 警告日志 |
| `Log.Error(msg)` | 错误日志 |
| `Log.Debug(msg)` | 调试日志（仅开发期输出） |
| `Debug.DrawLine(from, to, color, duration)` | 绘制调试线条 |
| `Debug.DrawSphere(center, radius, color, duration)` | 绘制调试球体 |
| `Debug.DrawBox(center, extent, color, duration)` | 绘制调试盒子 |

---

### 5. Lua 模块/包系统

#### require() 在引擎中的行为

Lua 的 `require()` 在引擎中被重新实现，所有模块查找走 VFS 路径系统。

```
require("game.player")  →  VFS 搜索路径:
  1. /scripts/game/player.lua        (相对于当前 World 的脚本根)
  2. /engine/scripts/game/player.lua  (引擎内置脚本)
  3. /project/scripts/game/player.lua (项目脚本目录)

自定义 searcher 注册到 package.searchers:
  package.searchers = {
      precompiledSearcher,   // 1. 预编译模块缓存 (最高优先级)
      vfsSearcher,           // 2. VFS 路径搜索
      builtinSearcher,       // 3. 内置 C 模块 (sol2 绑定)
  }
  注意：移除了默认的文件系统 searcher，强制走 VFS
```

#### 模块热重载依赖追踪

```
依赖图追踪:
  ModuleA → requires → ModuleB
  ModuleA → requires → ModuleC
  ModuleD → requires → ModuleB

当 ModuleB 文件修改时:
  1. Static Analysis 或运行时追踪识别 ModuleB 的所有反向依赖
  2. 失效列表: [ModuleA, ModuleD]
  3. 从 package.loaded 中清除 ModuleB, ModuleA, ModuleD
  4. 找到引用这些模块的所有 ScriptComponent
  5. 对所有受影响的 Entity 执行 Hot Reload 流程

注意: 如果 ModuleA 通过 require 引入了 ModuleB，
且 ModuleB 的热重载导致其 API 签名变化，
ModuleA 可能在重新加载时抛出错误。
此时 ModuleA 进入 ScriptState::Error，
直至 ModuleA 源码同样修改并保存后重新加载。
```

#### require 路径映射配置

```lua
-- config/script_paths.lua (引擎启动时加载)
ScriptPaths = {
    root = "/scripts/",               -- 脚本根目录
    modules = {                        -- 模块搜索路径映射
        ["game."]    = "game/",
        ["engine."]  = "engine/",
        ["util."]    = "utils/",
        ["ai."]      = "ai/",
    },
    precompiled = "/compiled/",        -- 预编译模块目录
}
```

---

### 6. 原生函数绑定模式

#### sol2 绑定架构

C++ 类型和函数通过集中注册表暴露给 Lua，注册发生在 VM 创建阶段。

```
类型注册层级:

// L1: 数学类型 (所有 World 共享，全局注册一次)
duct::script::ExposeMathTypes(lua_State* L)
  ├── vec2, vec3, vec4 (构造、运算符、属性)
  ├── quat (构造、euler、slerp、属性)
  ├── mat3, mat4 (构造、乘法、inverse、transpose)
  └── color (rgba、hsv 转换)

// L2: ECS 类型 (per-World 注册)
duct::script::ExposeECSAPI(lua_State* L, World* world)
  ├── EntityHandle (IsValid, GetID, GetWorld, Destroy)
  ├── World (CreateEntity, Query, GetSingleton, etc.)
  └── ECB (不直接暴露，通过 World.BeginBatch/EndBatch 间接使用)

// L3: 引擎子系统 API
duct::script::ExposeUtilityAPI(lua_State* L)
  ├── Input (GetAction, GetActionDown, GetActionUp)
  ├── Audio (Play, Stop, SetVolume)
  ├── Time (GetTime, GetDeltaTime, Wait)
  └── Log (Info, Warn, Error, Debug)
```

#### 属性风格访问

sol2 的 `property` 机制允许 Lua 侧用 `.` 语法访问 C++ getter/setter：

```cpp
// C++ 注册
sol::usertype<Transform> transformType = lua.new_usertype<Transform>("Transform",
    sol::constructors<Transform(), Transform(vec3, quat, vec3)>(),
    "position", sol::property(&Transform::GetPosition, &Transform::SetPosition),
    "rotation", sol::property(&Transform::GetRotation, &Transform::SetRotation),
    "scale",    sol::property(&Transform::GetScale, &Transform::SetScale)
);

// Lua 端使用
local t = Transform(vec3(1, 2, 3), quat.identity(), vec3(1, 1, 1))
t.position = vec3(0, 10, 0)   // 调用 SetPosition(...)
print(t.position.x)            // 调用 GetPosition().x

// 但 ECS 组件仍需要显式 GetComponent/SetComponent 来标记脏位
// 属性风格仅用于独立 Transform userdata，不用于绑定 ECS 的 Component
```

#### 重载解析

sol2 支持 C++ 函数重载，通过 `sol::overload` 显式区分：

```cpp
// 注册重载函数
lua.set_function("CreateVec3", sol::overload(
    [](float x, float y, float z) -> vec3 { return {x, y, z}; },
    [](float v) -> vec3 { return {v, v, v}; },
    [](const vec2& xy, float z) -> vec3 { return {xy.x, xy.y, z}; }
));

// Lua 端
local a = CreateVec3(1, 2, 3)      -- 3 参数版本
local b = CreateVec3(5)            -- 标量版本
local c = CreateVec3(vec2(1, 2), 3) -- vec2 + float 版本
```

#### 内存管理

```
跨语言边界的对象生命周期:

1. Lua 创建的对象 (userdata):
   - 内存由 Lua GC 管理
   - sol2 默认在 Lua GC 时调用 C++ 析构函数
   - 不支持 shared_ptr/unique_ptr 时，使用值语义

2. C++ 创建的对象 (raw pointer → userdata):
   - 使用 sol::reference 或 lightuserdata
   - EntityHandle 是值类型，无需生命周期管理
   - World* 通过 lightuserdata 传递，不持有所有权
   - 大组件引用 userdata 持有内部锁，帧末自动释放

3. 禁止模式:
   - 禁止 Lua 持有 C++ raw pointer 跨越帧边界
   - 禁止 Lua 存储 entt::registry* 或内部 pool 指针
   - 禁止 Lua 直接调用 delete / free

4. sol2 引用计数:
   - sol::table / sol::function 使用内部引用计数
   - 缓存 sol::function 以减少每帧按名称查找的开销
   - OnDestroy 中释放所有 sol::reference
```

---

### 7. 协程系统

Lua 协程是脚本层实现异步逻辑的核心机制。引擎提供协程调度器，将 Lua 协程集成到 ECS 帧循环中。

#### 协程基础原语

```lua
-- WaitForSeconds: 暂停协程指定秒数（受 timeScale 影响）
coroutine.yield(WaitForSeconds(2.0))
-- 2 秒后从此处继续执行

-- WaitForSecondsRealtime: 暂停真实秒数（不受 timeScale 影响）
coroutine.yield(WaitForSecondsRealtime(0.5))

-- WaitForFrame: 等待指定帧数
coroutine.yield(WaitForFrame(3))
-- 3 帧后从此处继续

-- WaitForSignal: 等待事件信号
local signal = coroutine.yield(WaitForSignal("DoorOpened"))
-- 收到 "DoorOpened" 信号后继续，signal.data 包含事件数据

-- WaitForCondition: 等待条件满足
coroutine.yield(WaitForCondition(function()
    return player.health > 50
end))

-- WaitForAll: 并行等待多个条件
coroutine.yield(WaitForAll(
    WaitForSignal("AnimationComplete"),
    WaitForSeconds(1.0)
))
-- 任一条件满足时继续（All 模式下全部满足才继续）

-- 协程示例：敌人行为
function EnemyBehavior(entity)
    -- 巡逻阶段
    while entity:IsValid() do
        PatrolToNextWaypoint(entity)
        coroutine.yield(WaitForSignal("ReachedWaypoint"))
    end
end

function EnemyBehavior(entity)
    -- 检测到玩家后切换行为
    while entity:IsValid() do
        -- 巡逻
        local signal = coroutine.yield(WaitForAny(
            WaitForSignal("PlayerDetected"),
            WaitForSignal("ReachedWaypoint")
        ))
        
        if signal.name == "PlayerDetected" then
            -- 追击
            while entity:IsValid() do
                MoveTowards(entity, signal.data.position)
                if DistanceTo(entity, signal.data.position) < 2.0 then
                    Attack(entity, signal.data.target)
                    break
                end
                coroutine.yield(WaitForFrame(1))
            end
        end
    end
end
```

#### 协程调度器

```
CoroutineScheduler (per-World):
  activeCoroutines: list<CoroutineHandle>
  pendingTimeouts: priority_queue<{coroutine, resumeTime}>
  pendingSignals: multimap<signalName, coroutine>

  每帧调度流程 (在 System 层的 ScriptCoroutineSystem 中):
    1. 处理就绪的 timeout 协程:
       for each coroutine where resumeTime <= currentTime:
           resume(coroutine, "timeout")
    
    2. 分发收到的信号:
       for each signal in thisFrameSignalQueue:
           for each coroutine in pendingSignals[signal.name]:
               resume(coroutine, signal)
    
    3. 评估 WaitForCondition:
       for each coroutine in pendingConditions:
           if coroutine.condition():
               resume(coroutine)
    
    4. WaitForFrame: resumeCountdown--; if 0 → resume

协程优先级:
  priority: int (0-255, 低值优先)
  默认优先级: 128
  路由: CoroutineSystem → WaitForSeconds/Frame 时设置
```

#### 协程与热重载

```
热重载时协程处理:
  1. 标记所有活跃协程为 "orphaned"
  2. OnDestroy 中脚本应取消其创建的协程
  3. 若脚本未显式取消 → 协程在下次 resume 时检测到 owner 已销毁
  4. 孤儿协程的 resume 返回 "owner_destroyed" → 协程静默终止
  5. 新脚本在 OnCreate 中创建新的协程

协程不存活跨热重载的设计理由:
  - 协程内部状态（局部变量、执行位置）无法可靠迁移到新 Lua 函数
  - 迁移协程状态需要序列化整个 call stack，复杂度极高且不可靠
  - 游戏逻辑应使用 ECS Component 而非协程局部变量保存关键状态
```

---

### 8. 热重载系统（扩展）

编辑器模式下，检测 `.lua` 文件修改：

#### 完整热重载流程

```
1. VFS FileWatch 检测到 .lua 文件变更
2. 检查是否在防抖窗口内（默认 200ms）→ 合并连续保存
3. 解析依赖图，计算受影响的模块集合:
   transitiveClosure(modifiedFile) → { direct + indirect dependents }
4. 从 package.loaded 清除所有受影响模块
5. 找到引用这些模块的所有 Entity（ScriptComponent.scriptPath）
6. 对每个受影响的 Entity，按依赖顺序重新加载:
   a. 保存 entity 引用（避免 ECB 期间 entity 失效）
   b. 调用 OnDestroy(oldEntity) → 释放旧 Lua 对象
   c. 解析新脚本 → 编译 chunk
   d. 若编译失败 → ScriptState = Error，保留旧状态，记录编译错误
   e. 调用 OnCreate(entity)
   f. 若 OnCreate 失败 → ScriptState = Error，记录错误
   g. 若成功 → ScriptState = Running
7. 触发 EngineEvent::ScriptsReloaded { modifiedFiles, affectedEntities }
8. 编辑器 Script Panel 刷新错误标记
```

**约束**：脚本状态不保留（不序列化 Lua 变量），热重载后重新初始化。

#### 热重载防抖与批处理

```
ReloadDebouncer:
  pendingChanges: set<canonicalPath>
  debounceWindow: 200ms (默认)
  maxBatchDelay: 500ms  (最大累积延迟)

行为:
  - 每次文件变更重置防抖定时器
  - 定时器到期或有新文件变更超过 maxBatchDelay → 执行批量热重载
  - 批量热重载一次性处理所有待处理的文件
  - 避免保存多个文件时重复触发 N 次热重载
```

---

### 9. 脚本调试基础设施

#### 调试架构

```
┌─────────────────────────────────────────────┐
│              Editor (ImGui)                  │
│  ┌──────────────┐  ┌──────────────────────┐  │
│  │ Breakpoint   │  │  Variable Inspector  │  │
│  │ Panel        │  │  / Call Stack View   │  │
│  └──────┬───────┘  └────────┬─────────────┘  │
│         │                   │                │
│  ┌──────┴───────────────────┴──────────────┐  │
│  │       Debug Protocol Client             │  │
│  │       (MobDebug over TCP/pipe)          │  │
│  └──────────────────┬──────────────────────┘  │
└─────────────────────┼─────────────────────────┘
                      │ IDE 到引擎通信
┌─────────────────────┼─────────────────────────┐
│              Engine (C++)                      │
│  ┌──────────────────┴──────────────────────┐  │
│  │       Debug Protocol Server             │  │
│  │       (MobDebug 协议实现)               │  │
│  └──────────────────┬──────────────────────┘  │
│                     │                          │
│  ┌──────────────────┴──────────────────────┐  │
│  │       Lua VM (debug.sethook)             │  │
│  │  - 行钩子 (line hook)                   │  │
│  │  - 调用钩子 (call/return hook)          │  │
│  └─────────────────────────────────────────┘  │
└───────────────────────────────────────────────┘
```

#### 调试功能

```
Debug Session:
  Start(scriptPath) → 附加调试器到指定脚本
  Stop() → 停止调试会话
  IsAttached() → bool

Breakpoint:
  Set(file, line) → BreakpointID
  Remove(id)
  Enable(id, bool)
  SetCondition(id, expression: string)   // 条件断点
  SetHitCount(id, count: int)            // 命中计数断点
  SetLogMessage(id, message: string)     // 日志断点（不断住，仅打印）
  GetAll() → Breakpoint[]

执行控制:
  Continue()     → 继续执行
  StepOver()     → 步过（下一行）
  StepInto()     → 步入（进入函数调用）
  StepOut()      → 步出（执行到当前函数返回）
  Pause()        → 暂停执行（向 VM 注入中断信号）

状态查询:
  GetCallStack() → CallFrame[]
    CallFrame: { name, source, currentLine, locals: {name, value}[] }
  GetLocalVariables(frameIndex) → {name, type, value}[]
  GetGlobals() → {name, type, value}[]
  Evaluate(expression) → {type, value}     // 在暂停帧上下文求值
  GetUpvalues(function) → {name, value}[]
```

#### 调试钩子性能开销

```
钩子开销:
  - 无钩子: 0% 开销
  - 仅行钩子 (line hook): 10-30% 性能损失
  - 行 + 调用钩子: 20-50% 性能损失
  - 解释器模式下开销更高（JIT 模式下钩子会触发 trace abort）

优化策略:
  - 仅在被调试脚本上设置钩子（不全局设置）
  - 条件断点在 Lua 侧求值以减少 C↔Lua 切换
  - "步过" 使用临时断点而非逐行钩子
  - 非调试状态时自动移除所有钩子
```

---

### 10. 脚本性能分析

#### Per-Script CPU 时间追踪

```
ScriptTiming (每脚本实例每帧统计):
  onCreateTime: float (ms)
  onUpdateTime: float (ms)
  onLateUpdateTime: float (ms)
  totalFrameTime: float (ms)
  callCount: uint32
  luaGCTime: float (ms)

ScriptStats (累积统计，最近 N 帧):
  avgFrameTime: float
  maxFrameTime: float (尖峰)
  minFrameTime: float
  totalAllocations: uint64 (bytes)
  gcCycles: uint32

编辑器 Script Profiler 面板:
  ┌─────────────────────────────────────────────────────┐
  │ Script Name             │ Time(ms) │ Calls │ %Frame │
  ├─────────────────────────────────────────────────────┤
  │ scripts/player.lua      │   0.142  │    1  │  0.8%  │
  │ scripts/enemy_ai.lua    │   2.310  │   47  │ 13.9%  │ ← 热点
  │ scripts/weapon.lua      │   0.035  │    1  │  0.2%  │
  │ scripts/ui/hud.lua      │   0.210  │    1  │  1.3%  │
  └─────────────────────────────────────────────────────┘
```

#### Tracy Profiler 集成

```
Tracy ↔ Lua 集成点:
  - 每个 OnUpdate 调用被 Tracy Zone 包裹:
    ZoneScopedN("Script: scripts/player.lua::OnUpdate")
  - 协程 resume 同样有 Tracy Zone
  - Lua GC 周期作为独立 Tracy 事件标记
  - Tracy 消息传递 Lua 错误信息（failure/skip 不可用时）

C++ 侧:
  void ScriptHost::CallOnUpdate(ScriptInstance& inst, float dt) {
      ZoneScopedN(inst.scriptPath.c_str());
      ZoneText(inst.entityName.c_str(), strlen(inst.entityName.c_str()));
      // ... pcall OnUpdate
  }
```

#### 内存分配追踪

```
Lua 内存分配回调:
  static constexpr std::nullptr_t kLuaAllocationRejected = nullptr;

  static void* MemoryLimitAlloc(void* ud, void* ptr,
                                 size_t osize, size_t nsize) {
      auto* ctx = static_cast<AllocContext*>(ud);
      if (nsize > 0) {
          ctx->currentBytes += (nsize - (ptr ? osize : 0));
          if (ctx->limit > 0 && ctx->currentBytes > ctx->limit) {
              // Lua C API 规定 allocation failure 通过空指针哨兵通知；
              // 这是外部 C ABI 约束，不作为 Duct 引擎层错误通道使用。
              return kLuaAllocationRejected;
          }
          ctx->totalAllocated += nsize;
          ctx->allocationCount++;
      } else if (ptr) {
          ctx->currentBytes -= osize;
      }
      return realloc(ptr, nsize);
  }

Per-Script 分配归属:
  通过追踪 lua_getallocf 调用栈归属到具体脚本（利用 debug.getinfo）
  开销较大，仅在显式开启 ScriptMemProfiler 时使用
```

---

### 11. 沙箱与安全

#### 环境隔离

```lua
-- 每个脚本文件获得独立的函数环境（通过 setfenv / _ENV）
-- 脚本之间不能直接访问对方的全局变量

-- 脚本的执行环境 (sandboxed _ENV):
{
    -- 从引擎注入的安全 API
    World = <World API>,
    Entity = <Entity constructor>,
    vec2 = <vec2 constructor>,  vec3 = <vec3 constructor>,
    vec4 = <vec4 constructor>,  quat = <quat constructor>,
    mat4 = <mat4 constructor>,  color = <color constructor>,
    
    Log = { Info = ..., Warn = ..., Error = ..., Debug = ... },
    Input = { GetAction = ..., GetActionDown = ..., ... },
    Audio = { Play = ..., Stop = ..., ... },
    Time = { GetTime = ..., GetDeltaTime = ..., ... },
    Debug = { DrawLine = ..., DrawSphere = ..., ... },
    Math = { Sin = ..., Cos = ..., Clamp = ..., Lerp = ..., ... },
    
    -- Lua 标准函数（仅安全部分）
    pairs = pairs, ipairs = ipairs, next = next,
    type = type, tostring = tostring, tonumber = tonumber,
    table = { insert = ..., remove = ..., sort = ..., concat = ... },
    string = { format = ..., sub = ..., find = ..., gsub = ..., ... },
    math = { abs = ..., floor = ..., max = ..., min = ..., ... },
    coroutine = { create = ..., resume = ..., yield = ..., ... },
    
    -- 引擎协程原语
    WaitForSeconds = <function>,
    WaitForFrame = <function>,
    WaitForSignal = <function>,
    WaitForCondition = <function>,
    WaitForAll = <function>,
    WaitForAny = <function>,
    
    -- require (走 VFS 路径)
    require = <VFS-aware require>,
    
    -- 生命周期回调占位（脚本必须定义）
    OnCreate = nil,
    OnUpdate = nil,
    OnDestroy = nil,
    OnCollisionEnter = nil,
    -- ...
}

-- 排除的危险功能:
-- 无: os.execute, os.exit, io.open, io.popen, package.loadlib
-- 无: debug.setmetatable (保留 getinfo/getlocal 供调试器使用)
-- 无: loadfile, dofile (不在此环境中的版本)
-- 无: FFI 库 (jit.*, ffi.*)
```

#### 无限循环防护

```
指令计数器:
  在每个回调调用前设置指令限制:
  lua_sethook(L, &InstructionCountHook, LUA_MASKCOUNT, instructionLimit)
  
  InstructionCountHook:
    若 hook 因 instruction count 触发:
      luaL_error(L, "script exceeded instruction limit")
  
  默认限制: 10,000,000 条指令/帧/脚本
  可通过 lua_sethook 在计数过半时发出警告
  超限 → pcall 捕获 → 脚本进入 Error 状态

注意:
  - C 函数调用不计数（C 侧的循环不受此限制）
  - 等待协程不计入限制（协程 yield 重置计数器）
  - JIT 编译的函数无法进行指令计数（解释器模式下有效）
```

#### 内存限制

```
Per-VM 内存分配器拦截:
  通过 lua_setallocf 设置自定义分配器
  分配拒绝 → Lua 抛出 "not enough memory" 错误
  → pcall 捕获 → ScriptState = Error
  → 触发 GC 全量回收 → 若仍不足 → 禁用脚本

Per-Script 限额:
  lua_gc(L, LUA_GCCOUNT) → 获取当前使用量
  若超过 per-script 限额 → 警告 + 触发 GC
  若 GC 后仍超限额 → 禁用脚本
```

---

### 12. 脚本打包

#### 开发期 vs 发布期

| 阶段 | 脚本格式 | 加载方式 | Debug 支持 |
|------|---------|---------|-----------|
| **开发期** | `.lua` 源文件 | VFS / 文件系统直接读取 | 完整调试支持 |
| **发布期 (Debug)** | `.lua` 源文件 | VFS 虚拟包内读取 | 可选开启 |
| **发布期 (Release)** | `.luac` 预编译字节码 | VFS 虚拟包内读取 | 剥离 |

#### 字节码预编译

```
构建流程:
  1. Asset Pipeline 扫描 /scripts/ 目录
  2. 对每个 .lua 文件调用 luajit -b:
     luajit -b -g input.lua output.luac    // -g 保留调试符号
     luajit -b input.lua output.luac       // 剥离调试符号（Release）
  3. 将 .luac 文件打包进 VFS 虚拟文件包（.ductpak）
  4. 源代码 .lua 文件不包含在发布包中

引擎加载:
  - require() 自定义 searcher 优先查找预编译模块:
    1. 查找 /compiled/<module>.luac  →  luaL_loadbuffer() 直接加载
    2. 若未找到 → 查找源代码 .lua   →  luaL_loadfile() + 编译
```

#### 加密/混淆选项

```
Phase 0 不实现，接口预留:

ScriptEncryption 接口:
  Encrypt(source: bytes, key: Key) → encrypted: bytes
  Decrypt(encrypted: bytes, key: Key) → source: bytes

引擎加载时:
  1. VFS 读取加密字节码
  2. 解密到内存缓冲区
  3. luaL_loadbuffer() 加载

Key 管理:
  - Key 嵌入引擎二进制（基本防护，可被逆向）
  - 或通过平台 DRM API 获取（如 Steam DRM）
  
注意: Lua 字节码本身已提供足够的混淆效果（非加密），
对于大多数游戏已足够防作弊。额外加密仅在有强安全需求时使用。
```

---

### 13. 多线程

#### 线程模型

```
核心原则:
  脚本在"逻辑线程"（主线程）执行，不在 Worker 线程执行。
  Lua VM 不是线程安全的，多线程访问需要显式同步。

线程分配:
  ┌──────────────────────────────────────────────────┐
  │           Main Thread (Logic Thread)             │
  │  ScriptSystem::OnUpdate()                        │
  │    for each World:                               │
  │      for each ScriptComponent:                   │
  │        ScriptHost::CallOnUpdate(instance, dt)    │
  │                                                  │
  │  注意: 脚本中对 World API 的调用全部走 ECB 延迟  │
  │  操作，因此可以在迭代期间安全调用。              │
  └──────────────────────────────────────────────────┘

  ┌──────────────────────────────────────────────────┐
  │           Worker Threads (Job System)            │
  │  不执行 Lua 脚本。Job 可以准备数据供脚本读取，    │
  │  但不能直接调用 Lua VM API。                      │
  └──────────────────────────────────────────────────┘
```

#### 多 World 隔离

```
多 World 场景:
  - 每个 World 拥有独立的 lua_State*
  - World A 的脚本不能访问 World B 的 Entity
  - World A 的脚本模块缓存与 World B 独立

编辑器场景:
  - 编辑器 World（编辑模式）→ VM_Editor
  - 预览 World（Play 模式）→ VM_Preview
  - 两个 VM 完全隔离，编辑器脚本操作不影响预览中的游戏逻辑
  - 进入 Play 模式时，VM_Preview 从 VM_Editor 复制模块缓存（非共享）

跨 World 通信:
  脚本不直接跨 World 通信。
  若需数据传递，通过序列化/反序列化 ECS Component 进行:
  
  VM_Preview 脚本 → 写 Component → 编辑模式暂停时
  → 序列化到临时 buffer → VM_Editor 读取
```

#### 线程安全访问模式

```
脚本间通信:
  - 同 World 内脚本通过 World.Broadcast/Subscribe 事件通信（线程安全，单线程）
  - 脚本通过 ECS Component 共享数据（读/写由 System DAG 控制顺序）
  - 脚本不直接持有 C++ 对象的引用跨越系统边界

Job System 集成（Phase 0 后扩展）:
  Read-Only 脚本组:
    标记为 ReadOnly 的脚本可以在 Worker 线程并行执行:
    - 要求: 脚本仅读取 Component，不写入
    - System DAG 保证无 Write-Write 冲突
    - 每个 Worker 线程访问共享的 lua_State* 需要读锁
  
  Per-Job VM 方案:
    为长时间运行的并行 Job 创建临时 Lua VM:
    - 复制必要数据到 Job 专用 VM（不共享 lua_State）
    - Job 完成 → 写回结果 → 销毁临时 VM
    - 适用于: 大量独立实体的相同脚本逻辑（如 AI 评估）
```

---

## Hot Reload

编辑器模式下，检测 `.lua` 文件修改：

1. 重新加载脚本文件
2. 找到引用该脚本的所有 Entity（`ScriptComponent.scriptPath`）
3. 调用 `OnDestroy(oldEntity)` → 释放旧 Lua 对象
4. 解析新脚本 → 调用 `OnCreate(entity)`

**约束**：脚本状态不保留（不序列化 Lua 变量），热重载后重新初始化。

---

## 接口（C++ 核心 API）

```cpp
namespace duct::script {

    // ═══════════════════════════════════════════
    // ScriptHost — 管理单个 World 的 Lua VM
    // ═══════════════════════════════════════════

    class ScriptHost {
    public:
        static Result<ScriptHost> Create(ScriptHostDesc desc, World* world);
        void Destroy();

        // 脚本生命周期
        Result<ScriptInstanceID> LoadScript(const std::string& scriptPath, Entity entity);
        void UnloadScript(ScriptInstanceID id);
        void HotReload(const std::string& scriptPath);  // 热重载指定文件

        // 帧回调
        void CallOnCreate(ScriptInstanceID id, Entity entity);
        void CallOnUpdate(ScriptInstanceID id, Entity entity, float dt);
        void CallOnLateUpdate(ScriptInstanceID id, Entity entity, float dt);
        void CallOnFixedUpdate(ScriptInstanceID id, Entity entity, float fixedDt);
        void CallOnDestroy(ScriptInstanceID id, Entity entity);

        // 碰撞回调
        void CallOnCollisionEnter(ScriptInstanceID id, Entity entity, Entity other, Contact contact);
        void CallOnCollisionExit(ScriptInstanceID id, Entity entity, Entity other);
        void CallOnTriggerEnter(ScriptInstanceID id, Entity entity, Entity other);
        void CallOnTriggerExit(ScriptInstanceID id, Entity entity, Entity other);

        // 调试
        void AttachDebugger();
        void DetachDebugger();
        bool IsDebuggerAttached() const;

        // 统计
        ScriptStats GetStats(ScriptInstanceID id) const;

        // 底层访问
        lua_State* GetLuaState() { return m_L; }
        World* GetWorld() { return m_World; }

    private:
        lua_State* m_L;
        World* m_World;
        std::unordered_map<ScriptInstanceID, ScriptInstance> m_Instances;
        std::unordered_map<std::string, sol::table> m_ModuleCache;
        CoroutineScheduler m_CoroutineScheduler;
        DebugServer m_DebugServer;
    };

    // ═══════════════════════════════════════════
    // ScriptSystem — ECS System 封装
    // ═══════════════════════════════════════════

    class ScriptSystem : public ecs::System {
    public:
        void OnUpdate() override {
            auto view = m_Registry.view<ScriptComponent>();
            for (auto [entity, sc] : view.each()) {
                if (sc.state != ScriptState::Running) continue;
                auto instId = GetInstanceId(sc);
                m_ScriptHost->CallOnUpdate(instId, ecs::EntityHandle{entity}, m_DeltaTime);
            }
        }
    };

    // ═══════════════════════════════════════════
    // 绑定注册 API（VM 创建时调用）
    // ═══════════════════════════════════════════

    void ExposeMathTypes(lua_State* L);       // vec2/3/4, quat, mat3/4, color
    void ExposeECSAPI(lua_State* L, World* world);  // Entity, World, Component
    void ExposeUtilityAPI(lua_State* L);      // Log, Input, Time, Audio
    void ExposeCoroutineAPI(lua_State* L);    // WaitFor*, 协程原语

} // namespace duct::script
```

---

## 性能考虑

| 问题 | 对策 |
|------|------|
| Lua GC 卡顿 | LuaJIT 增量 GC，设置步长限制 |
| 跨语言调用开销 | 批量 API（Query 返回 entity list 而不是逐个返回） |
| ScriptComponent 内存 | 复用 Lua Table，不常用脚本休眠不调用 OnUpdate |
| 错误处理 | pcall 包裹所有用户回调，异常不崩溃引擎 |

### 扩展性能指标

| 问题 | 对策 | 目标 |
|------|------|------|
| OnUpdate 调用开销 | 缓存 `sol::function` 引用，避免 `operator[]` 按名称查找 | < 0.001ms per call (空回调) |
| 大量 Entity 遍历 | `World.ForEach()` 提供 C++ 侧循环 + Lua 回调，减少跨语言调用次数 | 10K entities < 5ms |
| 协程调度开销 | 优先队列 + 信号映射表，O(log N) 查找 | 1000 活跃协程 < 0.5ms |
| Debug 钩子开销 | 仅在被调试脚本上设置钩子，非调试状态零开销 | 调试时 < 30% 性能损失 |
| 模块缓存 | `require()` 结果缓存在 `package.loaded`，避免重复加载/编译 | 首次加载后零开销 |
| 字符串内化 | 常用字符串（组件名、事件名）在 VM 创建时预内化到 registry | 避免重复 string interning |

### LuaJIT 特定优化

```
JIT 友好编码指南 (传递给脚本作者):
  - 优先使用局部变量（local 声明）
  - 避免在热路径中使用 table.insert / table.remove（预分配大小）
  - 避免混用不同类型作为 table key
  - 数学运算使用 math.xxx 或 local 化（local sin = math.sin）
  - 避免在循环中创建 table/closure（提到循环外）
  - 使用 # 获取数组长度而非 table.getn
  - 避免使用 unpack() 在循环中（使用 select 或直接索引）

JIT 编译监控:
  jit.util.funcinfo(func) → { bytecodes, traces, samples }
  编辑器 Profiler 面板显示 JIT trace 统计
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| Lua而非一直C++ | 快速迭代游戏逻辑，不需要重新编译 |
| sol2 绑定 | 减少手写胶水代码，类型安全 |
| 每个 Entity 一个脚本文件 | 简单直观，易于查找和管理 |
| Hot Reload 不保留状态 | 避免状态不一致，保持简单 |

### 扩展设计决策

| 决策 | 理由 |
|------|------|
| **一 World 一 VM** | 确保多 World（编辑器预览窗口）间完全隔离；销毁 World = 销毁 VM，资源清理路径清晰；避免跨 World 的 Lua 对象引用导致的 use-after-free |
| **小组件拷贝 / 大组件引用** | ≤ 64 bytes 的组件拷贝开销可忽略，且消除了悬空引用风险；大组件如 MeshData 拷贝成本过高，必须走引用路径，但引擎保证帧内引用有效 |
| **禁止 FFI** | LuaJIT FFI 允许直接调用 C 函数和访问内存，绕过了所有安全检查和沙箱限制。禁用 FFI 是防御性措施，防止脚本作者意外（或恶意）导致引擎崩溃 |
| **VFS 封装所有 I/O** | 统一资源路径管理；发布期脚本自动打包进虚拟文件包；禁止绝对路径访问提高安全性；支持加密/压缩的虚拟文件包 |
| **协程而非回调** | 协程使异步逻辑读起来像同步代码，大幅提高脚本可读性；Lua 原生协程机制成熟稳定；不需要复杂的 Promise/Future 链式调用 |
| **MobDebug 协议** | 被 Lua 社区广泛采用的调试协议，编辑器端有现成的 VS Code / ZeroBrane 集成参考实现；基于 socket 的通信方式支持本地和远程调试 |
| **不解密热重载状态** | 迁移协程状态和局部变量需要序列化完整调用栈，复杂度极高；发布期推荐用 ECS Component 保存持久状态，脚本 OnCreate 从 Component 恢复；保持简单带来的可靠性收益远超"减少重建开销" |
| **脚本在主线程执行** | Lua VM 非线程安全；脚本执行与 ECS System 迭代共享同一帧循环，数据一致性好；Worker 线程并行化留给 C++ System（通过 Write/Read 声明实现自动并行） |
| **require 走依赖图热重载** | 单个文件修改可能导致多个上游脚本行为变化；自动追踪依赖图确保所有受影响的脚本都重新加载；依赖检测为静态 import 图（不追踪 require 的动态调用） |
| **显式注册表即 API 文档** | 所有暴露给 Lua 的 C++ 类型和函数通过 `duct::script::Expose*` 显式注册；未注册的函数 Lua 侧不可见——注册表定义了 Lua API 的边界，消除了"我能调用什么"的疑问 |
| **环境沙箱而非 VM 沙箱** | 每个脚本文件获取独立的 `_ENV` 表而非独立 VM，开销更低；共享 `lua_State*` 意味着脚本可以通过 `World.Broadcast` 和 ECS 安全通信；独立 VM 方案下脚本间通信需要 IPC，复杂度过高 |
| **ScriptComponent 与 Blueprint 统一** | 同一个 ScriptComponent 支持 Lua 脚本和 Blueprint 图两种形式，通过 scriptType 字段区分；两种形式共享生命周期回调接口，上层逻辑无需区分脚本来源 |

---

## 后续扩展

- **C# 支持**：通过 Mono / NativeAOT 作为可选的第二个脚本运行时
- **脚本 IDE**：编辑器内嵌 Lua 编辑器（代码高亮、自动补全）
- **断点调试**：Lua Debug API 集成（MobDebug）

### 扩展后续扩展

- **脚本可视化（Blueprint 图）**：类似 Unreal 的蓝图系统，节点式可视化脚本编辑。底层映射到相同的 ScriptComponent，与 Lua 脚本共享生命周期接口。
- **脚本单元测试框架**：为 Lua 脚本提供断言库和测试运行时，集成到 CTest。`luaunit` 或自定义轻量框架。
- **AI 脚本行为树 DSL**：在 Lua 中嵌入行为树 DSL（领域特定语言），编译为协程或状态机高效执行。
- **脚本版本迁移系统**：当引擎更新导致 Lua API 变化时，提供自动化的脚本 API 迁移工具（基于 AST 分析和替换）。
- **远程调试**：通过 WebSocket 支持远程调试（开发机与运行机分离的场景，如移动设备、主机开发机）。
- **脚本覆盖率分析**：记录哪些代码行被执行过，用于测试覆盖率统计和死代码检测。
- **Lua 类型检查**：集成 LuaLS（Lua Language Server）或 teal 类型注解，提供编译期类型检查。

---

## 常见问题

**Q: 为什么不直接用 C++ 写所有逻辑？**
A: 脚本提供快速迭代能力——修改游戏逻辑不需要重新编译引擎（编译时间可能数分钟）。此外，脚本层降低了编程门槛，策划和设计师可以直接修改游戏行为。性能关键路径仍在 C++ 中。

**Q: 脚本性能瓶颈在哪里？**
A: 主要是跨语言调用（C++ ↔ Lua）和 Lua GC 停顿。通过批量 API、函数引用缓存和增量 GC 缓解。单个实体每帧的 OnUpdate 调用开销约 0.001ms（空函数），1000 个活跃脚本约 1ms。

**Q: 热重载后协程状态丢失怎么办？**
A: 将关键状态存储在 ECS Component 中，协程在恢复时从 Component 读取。例如：`self.phase = "patrol"` → `Component.SetData(entity, "AIState", {phase = "patrol"})` → OnCreate 中恢复。

**Q: 如何跨脚本共享数据？**
A: 三种方式：(1) ECS Component（推荐，类型安全，可序列化）；(2) World.Broadcast 事件（临时通知）；(3) 单例 Component（全局共享数据如游戏状态）。

**Q: 脚本可以创建协程吗？**
A: 可以。使用 `coroutine.create` + `coroutine.resume` 配合引擎提供的 `WaitForSeconds` / `WaitForSignal` 等原语。引擎在帧循环的固定位置调度协程。

**Q: 发布时如何处理脚本？**
A: 预编译为字节码（.luac），打包进 VFS 虚拟文件包，源代码不出现在发布包中。可选剥离调试符号和 JIT trace 统计。

**Q: 多个脚本可以挂载到同一个 Entity 吗？**
A: 可以。一个 Entity 可以有多个 ScriptComponent。它们的 OnCreate 按添加顺序调用，OnUpdate 按 System 遍历顺序（与添加顺序一致）。脚本之间通过 ECS Component 通信。

---

## 术语表

- **sol2**: 现代 C++ Lua 绑定库，header-only，通过模板元编程自动生成胶水代码
- **lua_State**: Lua VM 实例，存储全局环境、GC 状态、调用栈
- **pcall**: Lua 的受保护调用，捕获调用栈中的任何错误而不终止程序
- **_ENV**: Lua 5.2+ 的环境表，控制函数可见的全局变量集合——沙箱化的核心机制
- **sol::function**: sol2 包装的 Lua 函数引用，缓存后可避免按名称查找的开销
- **sol::usertype**: sol2 注册 C++ 类型到 Lua 的声明式接口
- **MobDebug**: Lua 调试器协议，基于 socket 通信，支持断点/单步/变量检查
- **Coroutine**: Lua 协作式多任务机制，通过 yield/resume 实现
- **ECB (Entity Command Buffer)**: 延迟执行的 ECS 结构修改队列，保证迭代安全
- **VFS (Virtual File System)**: 引擎统一文件访问层，支持真实文件系统和虚拟包
- **JIT (Just-In-Time)**: LuaJIT 的即时编译器，将热点 Lua 代码编译为机器码
- **GC (Garbage Collection)**: Lua 的自动内存管理，增量模式通过步长控制减少卡顿
- **Trace**: LuaJIT 的编译单元，将解释器执行的热路径编译为机器码
- **Hook**: Lua 调试钩子，可在每行、每次函数调用/返回时触发回调
- **Lightuserdata**: Lua 中的轻量指针类型，不携带元表，不被 GC 管理

---

## 被依赖

- `11-editor.md` — 编辑器 Script Editor 面板、Hot Reload 触发、断点管理
- `05-scene-world.md` — 场景通过 ScriptSystem 驱动所有脚本组件的 OnUpdate
- `07-physics.md` — Physics 系统触发 OnCollisionEnter/Exit 回调
- `13-runtime-ui.md` — 运行时 UI 可通过 Lua 脚本控制
- `21-blueprint.md` — ScriptComponent 支持 Blueprint 作为脚本替代，共享相同生命周期接口
- `12-application.md` — Game Loop 通过 ScriptSystem 顺序调用脚本回调
