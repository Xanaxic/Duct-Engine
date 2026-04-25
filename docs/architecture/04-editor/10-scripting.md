# L10: Scripting

## 职责

提供运行时脚本能力，允许游戏逻辑用脚本语言编写，支持与 ECS 的双向绑定和编辑器内热重载。

## 依赖

- `04-ecs.md` — 脚本可创建 Entity、读写 Component、调用 System
- `02-core-foundation.md` — 文件 I/O、Logging

---

## 语言选择：Lua（首选）

| 候选 | 优势 | 劣势 |
|------|------|------|
| **Lua (LuaJIT)** | 极快（JIT）、极轻量、嵌入成熟、游戏行业标准 | 语法老旧 |
| Wren | 现代语法、原生 OOP | 生态小、JIT 不成熟 |
| C# (NativeAOT) | 生态丰富、编辑器脚本统一 | 重量、嵌入复杂 |

**推荐**：**先用 Lua + LuaJIT**，后续如需 C# 可通过插件系统扩展。

---

## 架构

```
┌──────────────────────────────────────┐
│           Script Host (Lua VM)       │
│  ┌─────────┐  ┌───────────────────┐  │
│  │ Lua 脚本 │  │  C++ ECS Binding  │  │
│  │ (游戏逻辑)│  │  (Entity/Comp API) │  │
│  └─────────┘  └───────────────────┘  │
└──────────────────────────────────────┘
         ⬆ ⬇ 绑定层 (sol2)
┌──────────────────────────────────────┐
│              ECS World               │
│   Entity · Component · System        │
└──────────────────────────────────────┘
```

### 绑定方案

使用 **sol2**（现代 C++ Lua 绑定库）减少手写胶水代码。

---

## ECS 绑定 API

### Lua 端 API 设计

```lua
-- 创建 Entity
local player = World.CreateEntity("Transform", "MeshRenderer", "RigidBody")

-- 读写 Component
local t = player:GetComponent("Transform")
t.position = vec3(0, 10, 0)
t.rotation = quat.euler(0, 45, 0)
player:SetComponent(t)

-- 查询（批量操作）
local entities = World.Query("Transform", "RigidBody")
for i, e in ipairs(entities) do
    local rb = e:GetComponent("RigidBody")
    rb:ApplyForce(vec3(0, 0, 100))
end

-- Tag 操作
player:AddTag("Player")
player:HasTag("Player")  → true

-- 事件订阅
World.OnCollision(function(e1, e2)
    if e1:HasTag("Player") then
        Audio.Play("hit_sound", e1.position)
    end
end)
```

### Script Component

```
Component ScriptComponent:
  scriptType: Lua | Blueprint       // 脚本类型
  scriptPath: string                // 脚本文件路径（Lua）或 Blueprint 资源路径
  loaded: bool                       // 是否已加载
  luaTableRef: int                  // Lua 对象引用（仅 Lua 类型）
  blueprintHandle: ResourceHandle<BlueprintAsset>  // Blueprint 资源句柄（仅 Blueprint 类型）
  instanceVariables: map<string, variant>  // 蓝图暴露变量的运行时值（仅 Blueprint 类型）
```

注意：`scriptType` 决定使用 `luaTableRef` 还是 `blueprintHandle`。两种类型共享 `scriptPath` 字段用于查找。

Entity 挂 Script Component → 引擎加载 Lua 文件 → 执行 `OnCreate(entity)` → 每帧调用 `OnUpdate(entity, deltaTime)`。

**生命周期回调**：

```lua
function OnCreate(entity)
    -- Entity 创建时调用一次
end

function OnUpdate(entity, deltaTime)
    -- 每帧调用
end

function OnDestroy(entity)
    -- Entity 销毁时调用
end

function OnCollisionEnter(entity, other)
    -- 碰撞开始时调用
end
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

## World API 暴露给 Lua

| API | 说明 |
|-----|------|
| `World.CreateEntity(...components)` | 创建含指定 Component 的 Entity |
| `World.DestroyEntity(entity)` | 销毁 Entity |
| `World.Query(...components)` | 查询所有匹配的 Entity |
| `World.GetSingleton("ComponentName")` | 获取全局单例 |
| `World.FindEntity(name)` | 按名称查找 Entity |
| `World.GetDeltaTime()` | 获取帧间隔 |
| `World.GetTotalTime()` | 获取总运行时间 |

---

## 性能考虑

| 问题 | 对策 |
|------|------|
| Lua GC 卡顿 | LuaJIT 增量 GC，设置步长限制 |
| 跨语言调用开销 | 批量 API（Query 返回 entity list 而不是逐个返回） |
| ScriptComponent 内存 | 复用 Lua Table，不常用脚本休眠不调用 OnUpdate |
| 错误处理 | pcall 包裹所有用户回调，异常不崩溃引擎 |

---

## 设计决策

| 决策 | 理由 |
|------|------|
| Lua而非一直C++ | 快速迭代游戏逻辑，不需要重新编译 |
| sol2 绑定 | 减少手写胶水代码，类型安全 |
| 每个 Entity 一个脚本文件 | 简单直观，易于查找和管理 |
| Hot Reload 不保留状态 | 避免状态不一致，保持简单 |

---

## 后续扩展

- **C# 支持**：通过 Mono / NativeAOT 作为可选的第二个脚本运行时
- **脚本 IDE**：编辑器内嵌 Lua 编辑器（代码高亮、自动补全）
- **断点调试**：Lua Debug API 集成（MobDebug）

---

## 被依赖

- `11-editor.md` — 编辑器 Script Editor 面板、Hot Reload 触发
