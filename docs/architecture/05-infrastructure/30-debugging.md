# L?: Debugging & Development Console

## 职责

提供开发和调试工具：游戏内控制台、CVar 系统、Debug Draw、性能叠加层、崩溃报告。这些工具在 Release 构建中完全剔除。

## 依赖

- `02-core-foundation.md` — Logging、Profiler
- `03-rendering.md` — Debug Draw
- `04-ecs.md` — CVar 作为 Singleton Component
- `13-runtime-ui.md` — 控制台 UI
- `01-platform.md` — 输入（控制台快捷键）

---

## 1. In-Game Console

### 功能

```
游戏内下拉控制台（按 `~` 键）:
  ┌───────────────────────────────────────────┐
  │ > set timescale 0.5                       │
  │   timescale = 0.5                         │
  │ > stat fps                                │
  │   FPS overlay enabled                     │
  │ > teleport 100 50 200                     │
  │   Teleported to (100, 50, 200)            │
  │ > list_entities                           │
  │   Entity[0]: Player                       │
  │   Entity[1]: Enemy_01                     │
  │   ...                                     │
  │ >                                         │
  └───────────────────────────────────────────┘
```

### 特性

| 功能 | 说明 |
|------|------|
| 历史记录 | ↑ ↓ 浏览命令历史 |
| 自动补全 | Tab 补全命令名和参数 |
| 输出缓冲 | 滚动回溯（最近 500 行） |
| 过滤 | 输入过滤 + Tag 过滤 |
| 执行脚本 | `exec config/cheats.cfg` 批量执行命令 |
| 别名 | `alias god "set player.invincible true"` |

---

## 2. CVar System (Console Variables)

### 设计

```
CVar = 可通过控制台读写的全局变量:

  "r.shadow.quality" = 2       // 阴影质量 (0=Off, 1=Low, 2=High)
  "r.ssao.enabled" = true      // SSAO 开关
  "timescale" = 1.0            // 时间缩放
  "physics.gravity" = -9.81    // 重力
  "player.speed" = 5.0         // 玩家速度
  "cheat.godmode" = false      // 无敌
```

### 类型

| 类型 | 示例 |
|------|------|
| Bool | `r.vsync true` |
| Int | `r.shadow.quality 2` |
| Float | `timescale 0.5` |
| String | `load_scene "level_02"` |
| Enum | `r.aa_mode TAA` |

### 实现

```
CVarRegistry (Singleton Component):
  cvars: map<string, CVar>

CVar:
  name: string
  description: string
  type: CVarType
  value: variant
  defaultValue: variant
  min/max: variant? (范围限制)
  flags: CVarFlags

CVarFlags:
  ReadOnly | Cheat | Saved | Replicated
```

**持久化**：标记为 `Saved` 的 CVar 在引擎关闭时写入 `config/user.toml`，下次启动自动恢复。

---

## 3. 调试命令

### 内置命令

| 类别 | 命令 | 说明 |
|------|------|------|
| 系统 | `quit` / `exit` | 退出引擎 |
| 系统 | `timescale <float>` | 时间缩放 (0=暂停, 1=正常) |
| 系统 | `stat fps` | 显示/隐藏 FPS |
| 系统 | `stat memory` | 显示内存使用 |
| 系统 | `stat gpu` | 显示 GPU 统计 |
| 渲染 | `r.wireframe` | 线框模式 |
| 渲染 | `r.freeze_culling` | 冻结剔除（调试可见性） |
| 渲染 | `r.show_normals` | 法线可视化 |
| 渲染 | `r.show_depth` | 深度缓冲可视化 |
| 渲染 | `r.show_overdraw` | 过度绘制热力图 |
| 渲染 | `r.profile_gpu` | GPU 时间戳采集 |
| 场景 | `teleport <x> <y> <z>` | 传送玩家 |
| 场景 | `list_entities [tag]` | 列出所有 Entity |
| 场景 | `inspect <entityID>` | 检视 Entity 的 Component |
| 物理 | `physics.pause` | 暂停物理 |
| 物理 | `physics.show_colliders` | 显示碰撞体 |
| 脚本 | `lua <code>` | 执行 Lua 代码 |
| 脚本 | `lua_reload` | 热重载所有 Lua 脚本 |
| 资源 | `resource.list` | 列出所有已加载资源 |
| 资源 | `resource.reload <path>` | 热重载指定资源 |

### 自定义命令

通过蓝图/脚本注册：

```lua
Console.RegisterCommand("spawn_enemy", function(x, y, z)
    local enemy = World.CreateEntity("Transform", "RigidBody", "MeshRenderer")
    enemy:SetPosition(vec3(x, y, z))
end)

-- 控制台: spawn_enemy 100 0 200
```

---

## 4. Debug Draw

### 绘制原语

```
DebugDraw:
  Line(from, to, color, duration)
  Arrow(from, to, color, duration)
  Sphere(center, radius, color, duration)
  Box(center, halfExtent, quat, color, duration)
  AABB(aabb, color, duration)
  Frustum(viewProj, color, duration)
  Text(worldPos, text, color, duration)
  Grid(center, size, spacing)
```

**duration = 0**：显示一帧，**duration = -1**：持续显示。

**实现**：所有 debug 原语存入 Debug Vertex Buffer，在独立 Debug Pass 渲染（深度测试 + 线框）。

---

## 5. 性能叠加层

### FPS Overlay

```
┌──────────────────────┐
│ FPS: 120  (8.3ms)   │
│ Frame: 12456         │
│                      │
│ CPU:                 │
│   Update:      2.1ms │
│   Physics:     1.8ms │
│   RenderThr:   3.2ms │
│                      │
│ GPU:                 │
│   Shadow:      1.2ms │
│   GBuffer:     1.5ms │
│   Lighting:    0.8ms │
│   PostProcess: 1.0ms │
│                      │
│ DrawCalls:     1423  │
│ Triangles:     2.3M  │
│ Memory:        1.2GB │
└──────────────────────┘
```

### 性能图

时间轴折线图：每帧的 CPU/GPU 时间。

---

## 6. 内存调试

### Heap 浏览器

```
控制台: mem_dump
输出:
  Allocator Stats:
    TLSF (General):     12.4 MB (84,231 allocations)
    Pool (ECS Chunks):  8.2 MB  (512 chunks × 16KB)
    Linear (Frame):     4.0 MB  (per-frame temp)

  Top Allocations:
    1. Render::UploadRingBuffer: 4.0 MB
    2. ECS::ArchetypeStorage:    8.2 MB
    3. Texture "brick_albedo":   2.1 MB

  Leaked Allocations: NONE
```

### 泄漏检测

Debug 构建在 Shutdown 时报告所有未释放的分配（TrackingAllocator）。

---

## 7. 崩溃报告

```
CrashHandler:
  ├─ 捕获 SEH (Windows) / SIGSEGV (Linux)
  ├─ 生成 MiniDump (Windows) / Core Dump (Linux)
  ├─ 记录崩溃堆栈 (backward-cpp 或 libunwind)
  ├─ 保存最后 100 帧日志 (RingBuffer)
  └─ 写入 crash_report_<timestamp>.dmp
```

**Release 构建可选保留**（最小化信息）。

---

## 8. 作弊码

```
CheatManager:
  解析命令，标记 CVarFlags::Cheat
  Release 构建中默认禁用

cheat.godmode = true     // 无敌
cheat.noclip = true      // 穿墙飞行
cheat.infinite_ammo = true
cheat.all_weapons
cheat.speed 2.0          // 2 倍速
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| 独立 Console UI 层（非 ImGui） | Release/Development 构建都可用 |
| CVar 系统 | UE/Unity 验证过的范式，简单强大 |
| Debug Draw 作为独立 Pass | 不干扰正常渲染，线框模式 |
| 崩溃报告与引擎解耦 | 引擎崩溃时仍可生成报告 |
| 条件编译剔除 Debug 代码 | Release 零开销 |

---

## 被依赖

- 所有模块（开发调试）
- `11-editor.md` — 编辑器 Console 面板共享 Console 后端
