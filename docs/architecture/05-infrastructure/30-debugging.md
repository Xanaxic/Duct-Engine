---
id: debugging
layer: 12
title: Debugging
status: planned
group: infrastructure
cmake_targets: []
depends_on: [core, rendering-rhi, runtime-ui, platform]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L12: Debugging & Development Console

## 职责

提供开发和调试工具：游戏内控制台、CVar 系统、Debug Draw、性能叠加层、崩溃报告、断言对话框、远程调试控制台、内存调试工具、作弊码系统、ImGui 调试面板、GPU Debug Markers。这些工具在 Release 构建中完全剔除。

Debugging 模块是引擎的"诊断神经系统"——它贯穿所有子系统，提供运行时可见性、交互式调试和性能分析能力。从简单的 `printf` 风格控制台输出到复杂的 GPU 性能分析叠加层，本模块确保开发者在引擎生命周期的每个阶段都能获得所需的诊断信息。

## 依赖

- `02-core-foundation.md` — Logging、Profiler、EngineConfig/Project 配置值、TypeRegistry、Math、Memory Allocators；本 planned 文档的 CVar 系统尚需随真实控制台消费者实现
- `03a-rendering-rhi.md` — Debug Draw 的顶点缓冲管理、GPU Debug Markers（VK_EXT_debug_utils）、独立 Debug Pass
- `01-platform.md` — 输入（控制台快捷键 ~ 键）、网络（远程调试控制台的 TCP/IP 套接字）、文件系统（断言日志、控制台历史持久化）
- `13-runtime-ui.md` — ImGui 调试面板（ECS 浏览器、Component 检视器、系统耗时图、资产引用图）
- `04-ecs.md` — ECS World 访问（Entity 浏览器、Component 检视、System 执行时间采集）
- `11-editor.md` — 编辑器 Console 面板共享 Console 后端、编辑器 Docking 布局集成
- `01-core/error-policy.md` — DUCT_ASSERT/DUCT_VERIFY 宏定义、Result<T> 错误处理合约

---

## 模块划分

### 1. In-Game Console

游戏内控制台是开发者与引擎交互的主要文本界面。它提供命令执行、CVar 读写、日志查看和自动补全功能。控制台在 Development 和 Debug 构建中可用，Release 构建中完全剔除。

#### 1.1 功能概述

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

#### 1.2 特性总览

| 功能 | 说明 |
|------|------|
| 历史记录 | ↑ ↓ 浏览命令历史 |
| 自动补全 | Tab 补全命令名和参数 |
| 输出缓冲 | 滚动回溯（最近 500 行） |
| 过滤 | 输入过滤 + Tag 过滤 |
| 执行脚本 | `exec config/cheats.cfg` 批量执行命令 |
| 别名 | `alias god "set player.invincible true"` |

#### 1.3 命令注册系统

控制台通过全局 `ConsoleCommandRegistry` 管理所有可用命令。各模块在初始化时通过注册宏或运行时 API 注册命令。

**命令描述符结构**：

```cpp
namespace duct::debug {

enum class ConsoleCommandFlags : uint32_t {
    None        = 0,
    Cheat       = 1 << 0,  // 标记为作弊命令，Release 构建中禁用
    DevOnly     = 1 << 1,  // 仅在 Development/Debug 构建中可用
    Hidden      = 1 << 2,  // 不在 help 列表和自动补全中显示
    NoUndo      = 1 << 3,  // 不支持撤销
};

struct ConsoleCommandDesc {
    std::string_view name;                      // 命令名（如 "teleport"）
    std::string_view description;               // 一键帮助文本
    std::string_view usage;                     // 用法示例（如 "teleport <x> <y> <z>"）
    std::vector<std::string_view> argNames;     // 参数名列表
    std::vector<ConsoleArgType> argTypes;       // 参数类型列表
    ConsoleCommandFlags flags;
    std::function<Result<void>(ConsoleContext&)> execute;
};

// 参数类型
enum class ConsoleArgType {
    String,      // 任意字符串（支持引号包裹含空格文本）
    Int,         // 有符号 64 位整数
    Float,       // 双精度浮点数
    Bool,        // true/false, 1/0, yes/no, on/off
    Enum,        // 枚举值（需提供枚举值列表用于补全）
    Entity,      // Entity ID 或名称（支持自动补全已存在的 Entity）
    ResourcePath,// 资源路径（支持 VFS 路径补全）
    CVarName,    // CVar 名称（支持 CVar 列表补全）
    Rest,        // 消费剩余所有文本（用于 lua/lua_reload 类命令）
};

} // namespace duct::debug
```

**注册方式**：

```cpp
// 方式 1：静态宏注册（编译期）
DUCT_CONSOLE_COMMAND(teleport, "Teleport the player to a world position",
                     "teleport <x> <y> <z>",
                     {"x", "y", "z"},
                     {ConsoleArgType::Float, ConsoleArgType::Float, ConsoleArgType::Float},
                     ConsoleCommandFlags::Cheat)
{
    float x = ctx.GetArg<float>(0);
    float y = ctx.GetArg<float>(1);
    float z = ctx.GetArg<float>(2);
    // ... 传送逻辑
    ctx.Print("Teleported to ({:.1f}, {:.1f}, {:.1f})", x, y, z);
    return Result<void>::Success();
}

// 方式 2：运行时 API 注册（脚本/插件/蓝图）
Console::RegisterCommand(ConsoleCommandDesc{
    .name = "spawn_enemy",
    .description = "Spawn an enemy at the given position",
    .usage = "spawn_enemy <x> <y> <z> [type]",
    .argNames = {"x", "y", "z", "type"},
    .argTypes = {ConsoleArgType::Float, ConsoleArgType::Float,
                 ConsoleArgType::Float, ConsoleArgType::String},
    .flags = ConsoleCommandFlags::Cheat,
    .execute = [](ConsoleContext& ctx) -> Result<void> {
        // ... 生成逻辑
        return Result<void>::Success();
    }
});
```

**模块注册时机**：各模块在 `ModuleInit()` 阶段调用 `Console::RegisterCommand()`。注册表使用无锁的 `std::unordered_map<string, ConsoleCommandDesc>` 存储，因为所有注册发生在引擎启动阶段（单线程），运行时只有读取操作。

#### 1.4 参数解析器

控制台输入经过完整的解析管线：词法分析 -> 语法分析 -> 类型转换 -> 命令分发。

**词法分析（Tokenizer）**：

```
输入: teleport 100 50 "Level Boss Room" true
输出 Token 流:
  [Identifier: "teleport"]
  [Number: 100.0]
  [Number: 50.0]
  [QuotedString: "Level Boss Room"]
  [Bool: true]
```

词法分析器处理以下规则：
- **空白分隔**：空格和 Tab 作为 token 分隔符（连续空白合并）
- **引号字符串**：双引号 `"..."` 内为单一 token，支持转义 `\"`、`\\`、`\n`、`\t`
- **数字字面量**：整数（`42`、`-10`）、浮点（`3.14`、`-0.5`、`1e6`）
- **布尔字面量**：`true`/`false`、`1`/`0`、`yes`/`no`、`on`/`off`（大小写不敏感）
- **标识符**：未加引号的字母数字文本（如命令名、CVar 名、枚举值）
- **注释**：`//` 到行尾的内容被跳过

**类型转换与校验**：

```cpp
// ConsoleContext 提供类型安全的参数访问
template<typename T>
auto GetArg(size_t index) -> T;

// 转换失败时自动生成可读的错误消息
// 例：如果用户输入 "teleport abc 50 200"，GetArg<float>(0) 返回错误：
//   "Expected number at argument 1 ('abc'), got invalid float literal"
```

**Rest 参数语义**：标记为 `ConsoleArgType::Rest` 的参数消费输入流的剩余全部文本（不做词法分析）。典型用例：
- `lua print("hello world")` — 命令后的全部文本作为 Lua 代码
- `say The quick brown fox` — 全部文本作为聊天消息

#### 1.5 自动补全实现

自动补全基于 **Trie（前缀树）** 实现，提供 O(k) 的前缀搜索（k 为前缀长度）。

**Trie 数据结构**：

```
Trie 节点结构:
  struct CompletionNode {
      std::string_view completion;           // 完整命令/CVar 名称
      ConsoleCompletionType type;            // Command | CVar | Entity | ResourcePath
      std::string_view description;          // 简短描述（tooltip 显示）
      // 子节点（按首字符索引，使用紧凑的 array_map<char, Node*> 或哈希表）
      std::unordered_map<char, std::unique_ptr<CompletionNode>> children;
  };

Trie 示例（命令 + CVar）:
  Root
  ├─ 'l' → "list_entities" (Command)
  │        └─ 'u' → "lua" (Command)
  │                 └─ 'r' → "lua_reload" (Command)
  ├─ 'r' → "resource.list" (Command)
  │        └─ 'e' → "resource.reload" (Command)
  │        └─ 'w' → "r.wireframe" (CVar)
  │        └─ 's' → "r.shadow.quality" (CVar)
  └─ 't' → "teleport" (Command)
           └─ 'i' → "timescale" (CVar)
```

**补全策略**：

| 场景 | 行为 |
|------|------|
| 输入为空或仅空格 | 列出所有以字母开头的命令和 CVar（按字母排序） |
| 输入为部分单词 | 列出所有匹配前缀的候选项 |
| 输入为命令名 + 空格 | 依据命令的 `argTypes` 提供上下文补全（如 Entity 名、资源路径、枚举值） |
| 唯一匹配 | 自动完成并追加空格 |
| 多个匹配 | 显示公共前缀；再次 Tab 列出所有候选项（带简短描述） |
| 无匹配 | 无操作（或发出提示音） |

**上下文感知补全**：

```
第一个参数位置:
  - 按前缀匹配命令名和 CVar 名

第二个及后续参数位置（根据命令的 argTypes）:
  - Entity 类型: 搜索场景中 Entity 名称（从 ECS 的 NameComponent 读取）
  - ResourcePath 类型: 搜索 VFS 挂载路径（从 VFS 文件列表读取）
  - Enum 类型: 显示枚举值列表
  - CVarName 类型: 仅匹配 CVar 名称
  - 其他类型: 无上下文补全

示例（输入 "inspect <tab>"）:
  → 列出所有场景 Entity 名称（Player, Enemy_01, Door_03, ...）
```

**Trie 构建与维护**：
- 命令 Trie：启动时构建（所有注册命令的名称 -> 命令描述符指针）
- CVar Trie：启动时构建，CVar 注册/注销时增量更新
- Entity Trie：每帧增量更新（通过 ECS 的 `on_construct`/`on_destroy` 回调）
- 资源路径 Trie：VFS 挂载/卸载时增量更新

#### 1.6 历史记录与持久化

**历史记录结构**：

```
ConsoleHistory:
  entries: std::deque<std::string>       // 最多 256 条
  currentIndex: int = -1                 // -1 = 不在浏览历史模式
  dirtyEntries: bool                     // 是否有新的未持久化条目

浏览行为:
  - 上箭头: currentIndex--, 显示 entries[currentIndex]
  - 下箭头: currentIndex++, 显示 entries[currentIndex]（超出范围返回空行）
  - 开始输入新文本: currentIndex = -1（退出历史浏览）
  - 执行命令: 命令文本追加到 entries 队列末尾（去重相邻重复）
```

**持久化策略**：

```
存储位置: UserConfig/console_history.txt

持久化流程:
  1. 引擎正常关闭时: 将 entries 队列全部写入文件（最多 100 条）
  2. 引擎启动时: 从文件读取历史到 entries 队列
  3. 崩溃恢复: 每次执行命令后异步追加一行到文件（append-only, no corruption risk）

文件格式（每行一条命令）:
  set timescale 0.5
  stat fps
  teleport 100 50 200
  r.wireframe true
```

**跨会话去重**：加载历史时跳过连续重复条目（保留最近一次）。执行命令时若与队列尾部相同则跳过追加。

#### 1.7 控制台输出缓冲与滚动

**输出缓冲区**：

```
ConsoleOutputBuffer:
  lines: std::deque<ConsoleLine>         // 最多 500 行
  maxLines: uint32_t = 500
  scrollOffset: int = 0                  // 0 = 最新行（底部），正数 = 向上滚动行数
  autoScroll: bool = true                // 有新输出时自动滚到底部
  paused: bool = false                   // 暂停自动滚动（用户手动上滚时自动设置）

ConsoleLine:
  text: std::string                      // 输出文本
  color: uint32_t                        // RGBA 颜色
  timestamp: float                       // 引擎时间（秒）
  logLevel: LogLevel                     // 日志级别（用于按级别过滤）
  tag: std::string_view                  // 日志标签（用于按 Tag 过滤）
```

**滚动行为**：

| 用户操作 | 行为 |
|----------|------|
| PageUp / 鼠标滚轮上 | scrollOffset++，autoScroll = false |
| PageDown / 鼠标滚轮下 | scrollOffset--（min 0），到达底部时 autoScroll = true |
| 执行命令产生新输出 | 若 autoScroll 为 true，自动滚到最新行 |
| 按下 End 键 | scrollOffset = 0, autoScroll = true |
| 过滤条件改变 | 重置 scrollOffset = 0, autoScroll = true |

**过滤系统**：

```
输出过滤:
  级别过滤: 复选框 [Verbose] [Debug] [Info] [Warn] [Error] [Fatal]
  Tag 过滤: 文本输入框 "Rendering.Vulkan" → 仅显示匹配标签的行
  文本过滤: 文本输入框 "allocation failed" → 仅显示包含该文本的行

过滤实现:
  - 过滤条件变化 → 重建可见行索引列表
  - scrollOffset 对应可见行（非原始缓冲行）
  - 底层缓冲始终保留最多 500 行原始输出
```

---

### 2. CVar System (Console Variables)

CVar 系统由 Core Foundation（`02-core-foundation.md`）定义和拥有。Debugging 模块将 CVar 暴露给游戏内控制台，支持运行时读写、自动补全和变更回调。

#### 2.1 集成架构

```
┌──────────────────────────────────────┐
│         duct::config::CVarSystem     │  Core Foundation (L1)
│  CVar<T> 模板类                      │
│  CVarRegistry (哈希表)               │
│  Archive 持久化 (TOML)               │
│  OnChanged 回调链                    │
└──────────────┬───────────────────────┘
               │ 读取/写入接口
┌──────────────▼───────────────────────┐
│    duct::debug::ConsoleCVarBridge    │  Debugging (L12)
│  控制台 get/set 命令                 │
│  CVar 自动补全（Trie）               │
│  CVar 列表命令 (list_cvars)          │
│  CVar 变更通知 → 控制台输出          │
└──────────────────────────────────────┘
```

#### 2.2 命名规范

遵循 Core Foundation 的 `模块.子模块.变量名` 规范：

```
"engine.timescale" = 1.0       // 时间缩放
"physics.gravity" = -9.81      // 重力
"r.shadow.quality" = 2         // 阴影质量 (0=Off, 1=Low, 2=High)
"cheat.godmode" = false        // 无敌
```

#### 2.3 类型

| 类型 | 示例 |
|------|------|
| Bool | `r.vsync true` |
| Int | `r.shadow.quality 2` |
| Float | `engine.timescale 0.5` |
| String | `load_scene "level_02"` |
| Enum | `r.aa_mode TAA` |

**持久化**：标记为 `Archive` 的 CVar 由 Core Foundation 在引擎关闭时写入 `config/user.toml`，下次启动自动恢复。

#### 2.4 控制台 CVar 读写

**读取 CVar（`get` 命令）**：

```
> get r.shadow.quality
  r.shadow.quality = 2 (High) [default: 2, range: 0-2, flags: Archive]
  描述: Shadow map quality level
```

**写入 CVar（`set` 命令）**：

```
> set r.shadow.quality 1
  r.shadow.quality: 2 → 1 (Low)
  Note: Change will apply on next shadow render pass

输入简写支持（无 "set" 前缀的直接赋值）：
> r.shadow.quality 1
  r.shadow.quality: 2 → 1 (Low)
```

**类型校验与范围钳制**：

```cpp
// ConsoleCVarBridge::SetCVar() 内部逻辑
Result<void> SetCVar(std::string_view name, std::string_view valueStr) {
    auto* cvar = CVarRegistry::Find(name);
    if (!cvar) { return Error("Unknown CVar: '{}'", name); }

    // 1. 类型转换（string → CVar 实际类型）
    // 2. 范围校验（若 CVar 有 min/max 限制，钳制或报错）
    // 3. 标志检查（ReadOnly CVar 拒绝写入）
    // 4. 调用 Set(value) → 触发 OnChanged 回调
    // 5. 输出变更消息到控制台
}
```

**CVar 变更回调与实时调参**：

```cpp
// 模块注册 CVar 变更回调
CVar<float> r_shadow_bias("r.shadow.bias", 0.005f, "Shadow depth bias",
                          CVarFlags::Archive,
                          [](float oldVal, float newVal) {
    // 回调在 CVar::Set() 中同步调用
    // 执行轻量操作：更新缓存值、标记 dirty flag
    // 重操作通过帧末 System 批量处理
    RenderConfig::MarkDirty(RenderDirtyFlags::Shadow);
});
```

回调约束：回调中禁止申请锁、禁止分配内存、禁止调用其他 CVar 的 `Set()`（防止递归）。这些约束由 CVarSystem 在 Debug 构建中通过断言检查。

#### 2.5 CVar 自动补全

CVar 名称使用点号分隔的层级结构，Trie 实现中每个点号分隔的段作为一级子节点：

```
Trie 中 CVar 部分的组织:
  r
  └─ '.' → r.shadow
  │        └─ '.' → r.shadow.quality (CVar)
  │        └─ '.' → r.shadow.bias (CVar)
  │        └─ '.' → r.shadow.resolution (CVar)
  └─ '.' → r.vsync (CVar)
  └─ '.' → r.wireframe (CVar)
  └─ '.' → r.aa_mode (CVar)

补全行为:
  > r.<tab>               → 列出 r.shadow, r.vsync, r.wireframe, r.aa_mode
  > r.shadow.<tab>        → 列出 r.shadow.quality, r.shadow.bias, r.shadow.resolution
  > r.shadow.q<tab>       → 唯一匹配 r.shadow.quality，自动完成
```

#### 2.6 辅助命令

| 命令 | 说明 |
|------|------|
| `list_cvars [prefix]` | 列出所有 CVar（按命名空间分组）；可选前缀过滤 |
| `cvars_find <text>` | 在 CVar 名称和描述中搜索匹配文本 |
| `cvars_writeconfig [path]` | 将所有标记为 Archive 的 CVar 写入指定配置文件 |
| `cvars_loadconfig [path]` | 从指定配置文件加载 CVar 值 |
| `cvars_reset [prefix]` | 将指定前缀的 CVar 重置为默认值 |

---

### 3. Remote Debug Console

远程调试控制台允许开发者通过网络（TCP/IP）连接到运行中的引擎实例，执行控制台命令并接收输出。这是移动设备、游戏主机和远程 PC 调试的核心基础设施。

#### 3.1 架构

```
┌──────────────────────┐         TCP/IP (port 23456)        ┌──────────────────────┐
│   Duct Engine        │◄══════════════════════════════════►│   Remote Client       │
│                      │                                     │                      │
│  RemoteConsoleServer │  ← 监听端口，管理多个客户端连接    │  Telnet-like 终端     │
│  ┌────────────────┐  │                                     │  duct-console CLI     │
│  │ ClientSession  │  │  ← 每连接一个会话，独立输出缓冲    │  WebSocket 浏览器界面  │
│  │ ClientSession  │  │                                     │                      │
│  │ ...            │  │                                     │                      │
│  └────────────────┘  │                                     │                      │
│         │             │                                     │                      │
│  ┌──────▼──────────┐ │                                     │                      │
│  │ ConsoleBackend  │ │  ← 与控制台共享命令执行后端        │                      │
│  └─────────────────┘ │                                     │                      │
└──────────────────────┘                                     └──────────────────────┘
```

#### 3.2 协议设计

使用简单的 **行导向文本协议**（类 Telnet），易于通过 `telnet`、`nc`（netcat）或自定义 CLI 工具连接。

**协议格式**：

```
请求（客户端 → 服务端）:
  <command_text>\n

响应（服务端 → 客户端）:
  <output_line>\n
  ...
  <output_line>\n
  \0                   ← 命令完成标记（null byte）

认证握手:
  客户端连接 → 服务端发送 "AUTH_REQUIRED\n"
  客户端发送 "AUTH <password>\n"
  认证成功 → 服务端发送 "AUTH_OK\n"
  认证失败 → 服务端发送 "AUTH_FAIL\n" → 关闭连接
```

**命令输出流式传输**：长命令（如 `list_entities`）的输出在生成时逐行发送，客户端无需等待命令完全执行即可看到输出。命令执行完成后发送 `\0` 字节作为命令完成信号。

**输出类型标记（可选扩展协议）**：

```
扩展输出格式（通过 CVar debug.remote_console_extended=true 启用）:
  E|error text\n       ← Error 级别输出（客户端显示为红色）
  W|warning text\n     ← Warning 级别输出（客户端显示为黄色）
  I|info text\n        ← Info 级别输出（客户端显示为白色）
  D|debug text\n       ← Debug/Verbose 级别输出（客户端显示为灰色）
  P|partial_line       ← 部分行（命令仍在执行），无换行符
  \0                    ← 命令完成
```

#### 3.3 认证

```
认证配置（通过 CVar 控制）:
  debug.remote_console_enabled = true         // 是否启用远程控制台服务
  debug.remote_console_port = 23456           // 监听端口
  debug.remote_console_password = "duct-dev"  // 认证密码（空字符串 = 无认证）
  debug.remote_console_max_clients = 4        // 最大并发客户端数
  debug.remote_console_bind_addr = "127.0.0.1" // 绑定地址（默认仅本地）

认证流程:
  1. 客户端 TCP 连接 → 服务端接受 → 创建 ClientSession
  2. 若有密码 → 发送 "AUTH_REQUIRED\n"，等待 AUTH 命令（超时 10 秒）
  3. 三次认证失败 → 服务端关闭连接（防止暴力破解）
  4. 认证成功 → 进入命令模式
  5. 无密码配置 → 跳过认证，直接进入命令模式
```

安全考量：
- Release 构建中默认 `debug.remote_console_enabled = false`
- 默认绑定 `127.0.0.1`（仅本地连接），需要通过 CVar 显式改为 `0.0.0.0`
- 密码使用 SHA-256 哈希存储，不在日志中记录
- 连接速率限制：同一 IP 每秒最多 1 个连接

#### 3.4 会话管理

```
ClientSession:
  socket: TCP socket handle
  sendBuffer: std::vector<char>       // 异步发送缓冲区
  authenticated: bool
  connectedAt: std::chrono::time_point
  lastActivityAt: std::chrono::time_point

  超时管理:
    - 空闲超时: 300 秒无活动 → 服务端发送 "TIMEOUT\n\0" → 关闭连接
    - 认证超时: 连接后 10 秒未完成认证 → 关闭连接
    - 心跳: 每 60 秒空闲时服务端发送 "\0"（null byte keep-alive）
```

**并发模型**：远程控制台服务运行在专用线程上，使用非阻塞 I/O + `select`/`poll` 管理多个客户端连接。命令执行结果通过线程安全的输出队列传递到网络线程。

---

### 4. Assertion Dialog System

当 `DUCT_ASSERT` 在 Development/Debug 构建中触发时，断言对话框系统提供交互式选项和诊断信息，帮助开发者快速定位和理解断言失败的原因。

#### 4.1 断言等级与行为

| 宏 | 构建 | 行为 |
|------|------|------|
| `DUCT_ASSERT(cond, msg)` | Debug/Development | 断言失败 → 弹出对话框（Debug）或记录+断点（Development） |
| `DUCT_VERIFY(cond, msg)` | 全部 | 记录 Warning 日志，不中断（Release 中也执行表达式） |
| `DUCT_FATAL(msg)` | 全部 | 记录 Fatal → 生成崩溃报告 → 终止进程 |

#### 4.2 断言对话框 UI

```
┌──────────────────────────────────────────────────────────────┐
│  Assertion Failed                                            │
│                                                              │
│  Expression: player != nullptr                               │
│  Message:    Player entity was null during attack processing │
│  File:       D:\Duct-Engine\engine\gameplay\combat.cpp       │
│  Line:       247                                             │
│  Function:   CombatSystem::ProcessAttack(Entity, Entity)     │
│  Thread:     Main (id=0x1a2c)                                │
│                                                              │
│  Call Stack:                                                 │
│  ┌────────────────────────────────────────────────────────┐ │
│  │ CombatSystem::ProcessAttack()  combat.cpp:247           │ │
│  │ CombatSystem::OnUpdate()       combat.cpp:89            │ │
│  │ SystemDAG::Execute()           system_dag.cpp:312       │ │
│  │ Engine::Tick()                 engine.cpp:156           │ │
│  │ Application::Run()             application.cpp:78       │ │
│  │ main()                         main.cpp:12              │ │
│  └────────────────────────────────────────────────────────┘ │
│                                                              │
│  ┌──────────┐ ┌──────────┐ ┌──────────┐ ┌──────────────┐  │
│  │  Break   │ │ Continue │ │  Ignore  │ │ Copy to      │  │
│  │  (debug) │ │  (once)  │ │   All    │ │ Clipboard    │  │
│  └──────────┘ └──────────┘ └──────────┘ └──────────────┘  │
└──────────────────────────────────────────────────────────────┘
```

**按钮行为**：

| 按钮 | 行为 |
|------|------|
| **Break** | 触发调试断点（`__debugbreak()` / `SIGTRAP`），开发者可附加调试器检查完整状态 |
| **Continue** | 跳过当前断言但继续执行（仅本次断言被忽略，后续相同表达式仍触发） |
| **Ignore All** | 跳过当前断言，并将该断言位置（file:line）加入忽略列表，本次会话不再触发 |
| **Copy to Clipboard** | 将对话框中的所有信息（表达式、消息、文件、行号、调用栈）复制到系统剪贴板，方便粘贴到 Jira/飞书/邮件 |

#### 4.3 调用栈采集

调用栈在断言触发时通过平台 API 采集：

```
Windows:
  - CaptureStackBackTrace() 获取原始返回地址数组
  - SymInitialize() + SymFromAddr() 符号解析
  - 需要在构建时生成 PDB 文件 + 运行时 PDB 可访问

Linux:
  - backtrace() 获取返回地址数组
  - backtrace_symbols() 符号解析（或使用 libunwind + libdw 获取更详细信息）
  - 需要编译时 -g -rdynamic，或保留 .debug_info 段的外部文件

符号解析缓存:
  - 解析后的符号字符串缓存到 LRU Cache
  - 避免重复帧（如主循环帧）每帧都做昂贵的符号查找
  - 缓存 key: (moduleBase, offset), value: 符号字符串
```

#### 4.4 断言日志文件

所有断言失败（无论用户选择 Break、Continue 还是 Ignore All）都追加写入断言日志文件：

```
文件位置: UserConfig/logs/assertion_log.txt

日志条目格式:
  [2025-03-15 14:35:22.123] ASSERT FAILED
    Expression: player != nullptr
    Message:    Player entity was null during attack processing
    File:       combat.cpp:247
    Function:   CombatSystem::ProcessAttack
    Thread:     Main (id=0x1a2c)
    Call Stack:
      CombatSystem::ProcessAttack()  combat.cpp:247
      CombatSystem::OnUpdate()       combat.cpp:89
      ...
    User Action: Break
```

**日志轮转**：断言日志超过 1MB 时重命名为 `assertion_log.old.txt`，创建新文件。

---

### 5. Debug Draw Architecture

Debug Draw 提供运行时在 3D 世界中绘制调试几何体的能力——线段、箭头、球体、包围盒、文字等。所有调试几何体在独立的 Debug Pass 中渲染，不干扰正常渲染管线。

#### 5.1 绘制原语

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

#### 5.2 顶点缓冲管理

Debug Draw 使用**动态环形缓冲区（Dynamic Ring Buffer）**管理顶点数据，每帧写入、单帧有效。

```
DebugDrawRingBuffer:
  总大小: 4 MB（可配置 CVar: debug.draw.buffer_size_mb）
  布局:
    ┌──────────────────────────────────────────────────────────┐
    │ Frame N data    │ Frame N+1 data (写入中) │ 空闲空间     │
    │ (GPU 正在读取)  │                          │              │
    └──────────────────────────────────────────────────────────┘
    ▲                  ▲                         ▲
    readOffset         writeOffset               bufferEnd

  帧间同步:
    - 使用 Fence 追踪每帧 GPU 消费进度
    - CPU 写入不低于 Fence 标记的 readOffset
    - 三重缓冲: 允许 CPU 领先 GPU 2 帧（避免阻塞）

  写入策略:
    1. BeginFrame(): writeOffset = readOffset（读取端追上 GPU 完成的帧）
    2. 各 System 调用 DebugDraw::Line/Sphere/... → 追加顶点到 writeOffset
    3. 空间不足 → 忽略 Debug Draw（不阻塞，不扩展缓冲）
    4. EndFrame(): 记录本帧写入范围，提交 GPU 绘制
```

**顶点格式**：

```cpp
struct DebugVertex {
    float3 position;          // 世界空间位置（12 bytes）
    uint32_t color;           // RGBA8 打包颜色（4 bytes）
    // Total: 16 bytes per vertex
};
// 简单线段需要 2 个顶点，简单三角形需要 3 个顶点
```

#### 5.3 绘制调用批处理

Debug Draw 将所有几何体合并为单次绘制调用（或按深度测试模式分组的少数几次调用）：

```
批处理策略:
  1. 所有线段（Line, Arrow, Box wireframe, AABB wireframe, Grid, Frustum wireframe）
     → 合并为一个线段列表 → 1 draw call

  2. 所有填充三角形（Sphere, Box solid, Frustum solid）
     → 合并为一个三角形列表 → 1 draw call

  3. 所有文字 → 通过字形图集渲染 → 1 draw call

分裂条件（需要额外 draw call）:
  - 深度测试模式切换（Always / Never / Less / Equal）
  - 顶点数据超出单次 draw call 最大量（通常不会，因为缓冲区只有 4MB）
```

#### 5.4 深度测试模式

```
深度测试模式（Draw call 级别属性，8 个可能的深度模式组合）:

  enum class DebugDepthMode : uint8_t {
      Always,      // 始终通过深度测试（如准星、HUD 元素在 3D 空间）
      Never,       // 始终失败（如仅用于模板缓冲写）
      Less,        // 标准深度测试（被遮挡则隐藏）
      LessEqual,   // 深度 <= 深度缓冲值（默认模式）
      Equal,       // 仅深度完全匹配
      Greater,     // 仅前方物体可见（用于可视化哪些物体在焦点前）
      NotEqual,    // 深度不匹配时可见
      GreaterEqual,
  };

使用场景:
  - LessEqual: 标准调试几何体（物理碰撞体、AI 导航路径）
  - Always:    始终可见的关键信息（如选中的 Entity 高亮边框、Gizmo）
  - Greater:   X-Ray 模式——被遮挡的物体反而可见（在实体渲染之上以不同颜色显示）
```

#### 5.5 生命周期管理

**基于持续时间的自动移除**：

```cpp
// DebugDrawManager 每帧 Tick
void DebugDrawManager::Tick(float deltaTime) {
    // 遍历所有活跃的 debug draw 条目
    for (auto& entry : activeEntries) {
        if (entry.duration > 0.0f) {  // duration > 0: 计时
            entry.remainingTime -= deltaTime;
            if (entry.remainingTime <= 0.0f) {
                entry.markedForRemoval = true;
            }
        }
        // duration == 0: 单帧（下一帧自然移除，因为每帧重建）
        // duration == -1: 持续（不自动移除）
    }
    // 移除到期条目
    EraseIf(activeEntries, [](auto& e) { return e.markedForRemoval; });
}
```

**手动移除**：通过 `DebugDraw::Remove(handle)` 或 `DebugDraw::RemoveCategory("Physics")` 提前取消正在显示的几何体。

#### 5.6 类别过滤

调试几何体按类别组织，支持在运行时按类别显示/隐藏：

```
预定义类别:
  Physics       // 碰撞体、刚体、约束
  AI            // 导航网格、寻路路径、感知范围
  Animation     // 骨骼、关节、运动轨迹
  Camera        // 视锥体、相机路径
  Audio         // 音源范围、混响区域
  Rendering     // 光源范围、剔除边界
  Scripting     // 脚本调试可视化
  User          // 用户自定义（脚本/蓝图调用的 DebugDraw）

类别过滤 API:
  DebugDraw::SetCategoryVisible("Physics", true);   // 显示物理调试
  DebugDraw::SetCategoryVisible("AI", false);        // 隐藏 AI 调试
  DebugDraw::SetAllCategoriesVisible(true);          // 全部显示
  DebugDraw::SetAllCategoriesVisible(false);         // 全部隐藏

控制台命令:
  debug_draw_show <category>      // 显示指定类别
  debug_draw_hide <category>      // 隐藏指定类别
  debug_draw_toggle <category>    // 切换指定类别
  debug_draw_list                 // 列出所有类别及其状态
```

---

### 6. Profiler Overlay

Profiler Overlay 提供实时性能数据可视化覆盖层，在 Development 和 Debug 构建中通过热键或控制台命令切换。

#### 6.1 FPS 计数器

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

#### 6.2 帧时间图

帧时间图是滚动折线图，显示最近 N 帧的 CPU 和 GPU 时间历史：

```
帧时间图（右上角 400x120 像素区域）:

  ms
  16 ┤                                    ╭─╮
  14 ┤              ╭╮  ╭╮               ╭╯ ╰╮
  12 ┤   ╭╮  ╭╮   ╭╯╰──╯╰─╮   ╭╮   ╭╮  ╭╯   ╰╮
  10 ┤  ╭╯╰──╯╰─╮─╯      ╰─╮─╯╰─╮─╯╰──╯     ╰─
   8 ┤──╯        ╯         ╰╮   ╰╯
   6 ┤                      ╰─╮              ████ CPU (蓝)
   4 ┤                        ╰────────────── ████ GPU (红)
   2 ┤
   0 ┼─────────────────────────────────────────────
      0    30    60    90    120   150   180   210
                        Frame

  实现:
    - 环形缓冲区存储最近 300 帧的 CPU/GPU 时间
    - 每帧头部追加新数据，尾部移除旧数据
    - 使用 ImGui::PlotLines() 或自绘折线渲染
    - 60fps 目标线: 在 16.67ms 处绘制红色虚线
    - 30fps 目标线: 在 33.33ms 处绘制黄色虚线（仅在启用低帧率警告时显示）
```

#### 6.3 详细视图 vs 精简视图

```
精简视图（默认，热键 Ctrl+F1）:
  ┌──────────────────────┐
  │ FPS: 120 (8.3ms)    │
  │ CPU: 8.2ms GPU:7.8ms│
  │ Mem: 1.2GB / 15.8GB │
  └──────────────────────┘

详细视图（热键 Ctrl+F2）:
  ┌──────────────────────────────────────┐
  │ FPS: 120  (8.3ms)                     │
  │ Frame: 12456    Delta: 8.33ms        │
  │                                        │
  │ CPU Breakdown:                        │
  │   Game Thread:           8.2ms ██████ │
  │     ├─ ECS Systems:      5.1ms ████   │
  │     │  ├─ Physics:       1.8ms ██     │
  │     │  ├─ Animation:     1.2ms █      │
  │     │  ├─ AI:            0.8ms █      │
  │     │  ├─ Scripting:     0.5ms █      │
  │     │  └─ Other:         0.8ms █      │
  │     ├─ Render Thread:    2.3ms ██     │
  │     └─ Other:            0.8ms █      │
  │   Render Thread:          3.2ms ███   │
  │                                        │
  │ GPU Breakdown:                        │
  │   Geometry:              3.2ms ███    │
  │   Shadow:                1.8ms ██     │
  │   Lighting:              1.5ms █      │
  │   PostProcess:           1.1ms █      │
  │   UI:                    0.5ms █      │
  │                                        │
  │ Draw Calls:   1,423                    │
  │ Triangles:    2.3M                     │
  │ Culled Objs:  8,234 (37%)              │
  │                                        │
  │ Memory:                                │
  │   CPU:          1.2 GB / 15.8 GB      │
  │   GPU (VRAM):   3.8 GB / 8.0 GB       │
  └──────────────────────────────────────┘
```

#### 6.4 内存用量计量表

```
内存计量表:

  VRAM (GPU):
    [████████████████░░░░░░░░] 3.8 GB / 8.0 GB (47%)

  System RAM:
    [██████░░░░░░░░░░░░░░░░░░] 1.2 GB / 15.8 GB (7%)

颜色编码:
  - 绿色: < 70% 使用率
  - 黄色: 70-85% 使用率
  - 红色: 85-95% 使用率
  - 红色闪烁: > 95% 使用率（警告：接近溢出）
```

#### 6.5 热键切换

| 热键 | 功能 |
|------|------|
| `Ctrl+F1` | 切换精简 Profiler Overlay |
| `Ctrl+F2` | 切换详细 Profiler Overlay |
| `Ctrl+F3` | 切换帧时间图 |
| `Ctrl+F4` | 切换内存计量表 |
| `Ctrl+F5` | 全部 Profiler 显示/隐藏 |
| `F11` | 切换 Tracy 连接/断开 |

**持久化**：Profiler Overlay 的显示状态（显示哪些组件、位置、大小）通过 CVar 记录，支持跨会话恢复。

---

### 7. Wireframe & Visualization Modes

可视化模式是注入到渲染管线中的调试 Pass，用于暴露渲染管线的内部状态，帮助开发者诊断渲染问题。

#### 7.1 线框渲染

**实现方式**：通过 RHI 的 `PolygonMode` 切换实现，无需修改几何数据或 Shader。

```
实现路径:
  1. 创建线框 PSO（PolygonMode::Line, 与实体 PSO 共享其他状态）
  2. 在主 GBuffer Pass 或独立的 Debug Render Pass 中，使用线框 PSO 重绘场景
  3. 选项 A（简单）: 覆盖全局 PolygonMode → 所有物体一次性变为线框
  4. 选项 B（精确）: 选择性线框（仅选中的 Entity 或指定材质组变线框）

控制台命令:
  r.wireframe true              // 全局线框模式
  r.wireframe_selected true     // 仅选中的 Entity 显示线框
```

**线框 PSO 从实体 PSO 派生**：

```cpp
// 从标准 GBuffer PSO 派生线框 PSO
GraphicsPipelineDesc wireframeDesc = gbufferDesc;
wireframeDesc.rasterization.polygonMode = PolygonMode::Line;
wireframeDesc.rasterization.lineWidth = 1.0f;
// 共享其他所有状态（depth/stencil/blend/shader）
RHIPipeline wireframePSO = device.CreateGraphicsPipeline(wireframeDesc);
```

#### 7.2 过度绘制可视化（Overdraw Visualization）

过度绘制可视化通过累加每像素被重写的次数来显示渲染效率问题。

```
实现方式:
  1. 创建独立的 Overdraw Render Pass（输出到 R8G8B8A8 纹理）
  2. 所有几何体在该 Pass 中以 additive blending 渲染：
     - Blend: src=One, dst=One（每次绘制像素值 +1）
     - 全部使用无纹理的纯白色 Shader
     - 禁用深度写入（保留深度测试用于可见性）
  3. 将 Overdraw 纹理映射为热力图：
     - 1x:  透明/不显示
     - 2-3x: 蓝色（轻度过度绘制）
     - 4-7x: 绿色（中度）
     - 8-15x: 黄色（高度）
     - 16-31x: 橙色（重度）
     - 32+x:  红色（严重——粒子/UI 过度绘制常见区域）

控制台命令:
  r.show_overdraw true
```

#### 7.3 光照复杂度热力图

显示每个像素接受的光源数量，用于识别光照过多导致的性能问题。

```
实现方式:
  1. 修改 Light Culling Compute Shader 输出：
     - 标准输出: per-tile light list（用于实际光照计算）
     - Debug 输出: per-pixel light count texture（StructuredBuffer → R32_UINT）
  2. 后处理 Pass 将 light count 映射为热力图：
     - 0 lights: 蓝色（无光照，可能是 Bug）
     - 1-2:     绿色（理想光照）
     - 3-4:     黄色（可接受）
     - 5-8:     橙色（偏重）
     - 8+:      红色（过重——需要优化或合并光源）

控制台命令:
  r.show_light_complexity true
```

#### 7.4 着色器复杂度视图（Shader Complexity View）

以颜色编码显示每个像素的 Shader 计算量。

```
实现方式:
  1. 使用 VK_KHR_fragment_shader_barycentric 或手动替换 Shader
  2. 目标 Shader 变体输出归一化的 ALU/TEX 指令计数值到颜色通道：
     - R: ALU 指令密度（0-1, 映射到 0-1024 ALU ops）
     - G: 纹理采样密度（0-1, 映射到 0-16 textures）
     - B: 分支密度（0-1, 映射到动态分支数量）
  3. 白色 = 高复杂度（需要优化），暗色 = 低复杂度

注意：此模式需要为所有材质 Shader 编译 Debug 变体（DUCT_DEBUG_SHADER_COMPLEXITY），
构建量较大，仅在需要时启用。
```

#### 7.5 其他可视化模式

| 模式 | 命令 | 说明 |
|------|------|------|
| 法线可视化 | `r.show_normals` | RGB 编码世界空间法线方向（R=X, G=Y, B=Z） |
| 深度可视化 | `r.show_depth` | 灰度显示深度缓冲（近=白, 远=黑），支持对数/线性映射 |
| 粗糙度/金属度 | `r.show_roughness` / `r.show_metallic` | 灰度显示 GBuffer 中的材质属性 |
| 基础色 | `r.show_albedo` | 仅显示基础色纹理（无光照），用于检查纹理质量 |
| Mipmap 可视化 | `r.show_mipmap_levels` | 彩虹色显示当前使用的 Mipmap 级别 |
| LOD 可视化 | `r.show_lod` | 颜色编码当前 Mesh LOD 级别 |
| 剔除可视化 | `r.freeze_culling` | 冻结视锥剔除结果，自由移动相机观察哪些物体被剔除 |

**可视化模式框架**：

```cpp
// 所有可视化模式通过统一的 VisualizationModeManager 管理
enum class VisualizationMode : uint32_t {
    None            = 0,
    Wireframe       = 1 << 0,
    Overdraw        = 1 << 1,
    LightComplexity = 1 << 2,
    ShaderComplexity= 1 << 3,
    Normals         = 1 << 4,
    Depth           = 1 << 5,
    Albedo          = 1 << 6,
    // ... 每种模式一个位

    // 组合支持（从可视化模式实例获取）
};

// 模式之间可以叠加（位掩码 OR）
// 例: Wireframe + Normals → 线框几何体 + 法线着色

// 互斥模式通过位掩码冲突检测：
// Wireframe 和 Overdraw 互斥（一个显示几何体结构，一个显示填充）
```

#### 7.6 管线注入

可视化模式通过 Frame Graph 的 **Pass 注入点** 实现：

```
Frame Graph:
  [GBuffer Pass]
  [* Visualization Injection Point 1]  ← 法线/粗糙度/金属度/基础色/mipmap
  [Shadow Pass]
  [Lighting Pass]
  [* Visualization Injection Point 2]  ← 光照复杂度热力图
  [Transparency Pass]
  [Debug Draw Pass]
  [PostProcess Pass]
  [* Visualization Injection Point 3]  ← 过度绘制（在透明物体之后，后处理之前）
  [UI Pass]
  [Final Blit]

注入逻辑:
  - 注入点 1: 写入 GBuffer 的 Shader 变体（额外输出 Debug 纹理）
  - 注入点 2: Compute Shader 输出 light count 纹理（仅在启用时执行）
  - 注入点 3: 独立 Render Pass 或复合到 PostProcess Pass（全屏四边形 + 混合）
```

---

### 8. Memory Debug Tools

内存调试工具提供运行时内存分配的可见性——谁分配了什么、何时分配、分配了多少、从哪里分配、是否泄漏。

#### 8.1 Heap Walker

Heap Walker 遍历所有活跃分配，提供全局内存分配的快照。

```
控制台: mem_dump
输出:
  Allocator Stats:
    TLSF (General):     12.4 MB (84,231 allocations)
    Pool (ECS):  8.2 MB  (512 blocks × 16KB)
    Linear (Frame):     4.0 MB  (per-frame temp)

  Top Allocations:
    1. Render::UploadRingBuffer: 4.0 MB
    2. ECS::Registry:    8.2 MB
    3. Texture "brick_albedo":   2.1 MB

  Leaked Allocations: NONE
```

**Heap Walker 详细输出模式**（`mem_dump --verbose`）：

```
[Size]    [Allocator]  [Age]    [Call Site]
─────────────────────────────────────────────────────────
  4.0 MB   Frame       0ms      Render::UploadRingBuffer::Init() at render_buffer.cpp:89
  2.1 MB   TLSF        3.2s     ResourceManager::LoadTexture("brick_albedo") at resource.cpp:234
  1.8 MB   TLSF        5.1s     PhysicsWorld::CreateRigidBody() at physics_world.cpp:156
  128 KB   Pool        1.2s     ECS::Registry::EnsureComponentStorage<Transform>()
   64 KB   TLSF        8.3s     LuaState::LoadScript("game/main.lua") at script.cpp:45
   32 KB   TLSF        12.5s    AudioEngine::LoadClip("bgm_forest.ogg") at audio.cpp:78
  ...

统计摘要:
  Total Allocations: 12,847
  Total Size:        14.2 MB
  Fragmentation:     3.1% (TLSF), 0% (Pool), 0% (Linear)
  Allocations/Second: 1,204 (avg over last 10s)
```

**排序选项**（`mem_dump --sort-by <field>`）：
- `size` (默认): 按分配大小降序
- `age`: 按分配年龄降序（最老的排前面）
- `count`: 按分配器分组，每组按计数降序
- `allocator`: 按分配器名称字母排序

#### 8.2 分配时间线

分配时间线以可视方式展示内存分配的时序：

```
mem_timeline 命令输出（Console UI 或 ImGui 面板）:

  MB
  16 ┤                              ╭─────────────────────
  14 ┤                   ╭──────────╯
  12 ┤        ╭─────────╯
  10 ┤       ╭╯
   8 ┤    ╭──╯
   6 ┤  ╭─╯
   4 ┤╭─╯
   2 ┤╯
   0 ┼────────────────────────────────────────────────────→ Time
     0s    2s    4s    6s    8s   10s   12s   14s   16s

  图例:
    ───  Total allocated
    ─ ─  TLSF Allocator
    · ·  Pool Allocator (ECS)
    - -  Linear Allocator (Frame)

时间线缓冲:
  - 采样周期: 100ms（每秒 10 个数据点）
  - 存储最近 300 秒的数据（3000 个数据点）
  - 环形缓冲区实现
```

#### 8.3 内存碎片可视化

```
内存碎片可视化（ImGui 面板 "Memory Map"）:

TLSF Allocator 16 MB Pool:
  ┌──────────────────────────────────────────────────────────────────┐
  │██████░░██░░░░████░░░░░░██░░████████░░░░░░██░░████░░░░░░░░░░█████│
  │██████░░██░░░░████░░░░░░██░░████████░░░░░░██░░████░░░░░░░░░░█████│
  └──────────────────────────────────────────────────────────────────┘
  █ = 已分配块    ░ = 空闲块

  统计:
    - 总容量: 16 MB
    - 已使用: 12.4 MB (77.5%)
    - 空闲: 3.6 MB (22.5%) 分布在 47 个碎片中
    - 最大连续空闲块: 512 KB
    - 碎片率: 3.1%（(1 - maxContiguous/totalFree) * 100）
    - 若连续空间 < 512 KB 无法满足分配 → 需扩展池或整理碎片

内存块详情（悬停在颜色块上）:
  [Offset: 0x004A0000, Size: 1.2 MB, Allocated: 34.5s ago]
    Call Site: TextureLoader::LoadFromFile("environment/skybox.hdr")
```

#### 8.4 泄漏检测

Debug 构建在 Shutdown 时报告所有未释放的分配（TrackingAllocator）。

**按类型/年龄查找泄漏**：

```
控制台命令:

  mem_find_leaks [--type=<type>] [--older-than=<seconds>]

  示例:
    mem_find_leaks --type=Texture
      列出所有未释放的 Texture 分配及调用栈

    mem_find_leaks --older-than=60
      列出所有超过 60 秒仍活跃且可能泄漏的分配

    mem_find_leaks --summary
      摘要模式: 每种分配类型汇总（总数、总大小、最老）

输出格式:
  [LEAK] 2.1 MB | Age: 180.5s | Texture "brick_albedo" 
    Allocated at: ResourceManager::LoadTexture() at resource.cpp:234
    Last accessed: Frame 12345 (no accesses since allocation)
    RefCount: 1 (held by: MeshRenderer::material.ref)
```

**泄漏检测策略**：

```
自动泄漏检测（引擎 Shutdown 阶段）:
  1. 遍历 TrackingAllocator 的所有活跃分配
  2. 跳过"预期存活"的分配:
     - 标记为 EngineLifetime 的分配（全局单例）
     - 拥有明确所有权且尚未释放的（通过引用计数检查）
  3. 对疑似泄漏的分配生成报告
  4. 报告输出到:
     - 控制台（如果可用）
     - 日志文件（UserConfig/logs/memory_leaks.txt）
     - DebugOutput（OutputDebugString, Windows）

引用计数辅助:
  对于 GPU 资源和共享对象:
    - 通过 intrusive_ptr / shared_ptr 追踪引用
    - 泄漏检测时检查 refCount == 1（仅注册自身持有）→ 可能泄漏
    - 输出最后一个 decref 的调用栈（谁释放了最后一个非所有者引用）
```

---

### 9. Cheat System Architecture

作弊码系统允许开发者在 Development/Debug 构建中通过控制台执行特权命令，在 Release 构建中完全不可用。

#### 9.1 作弊注册

作弊命令通过与控制台命令相同的注册系统注册，但标记 `ConsoleCommandFlags::Cheat`：

```cpp
// 作弊命令注册（宏）
DUCT_CHEAT(godmode, "Toggle player invincibility")
{
    bool current = CVarSystem::Get<bool>("cheat.godmode");
    CVarSystem::Set("cheat.godmode", !current);
    ctx.Print("God mode: {}", !current ? "ON" : "OFF");
    return Result<void>::Success();
}

DUCT_CHEAT(noclip, "Toggle noclip (fly through walls)")
{
    bool current = CVarSystem::Get<bool>("cheat.noclip");
    CVarSystem::Set("cheat.noclip", !current);
    ctx.Print("Noclip: {}", !current ? "ON" : "OFF");
    return Result<void>::Success();
}

// 运行时注册（脚本）
Console.RegisterCommand(ConsoleCommandDesc{
    .name = "give_item",
    .description = "Add an item to player inventory",
    .flags = ConsoleCommandFlags::Cheat,
    .execute = [](ConsoleContext& ctx) -> Result<void> {
        auto itemName = ctx.GetArg<std::string>(0);
        auto count = ctx.GetArg<int>(1, 1);  // 默认 1 个
        // ...
    }
});
```

#### 9.2 作弊分类

| 类别 | 前缀 | 示例命令 |
|------|------|---------|
| 玩家 | `player.` / `godmode`, `noclip` | 无敌、飞行、无限生命/弹药/体力 |
| 世界 | `world.` / `timescale` | 时间缩放、天气控制、昼夜切换 |
| 战斗 | `combat.` | 一击必杀、无限技能冷却、伤害倍率 |
| 视觉 | `visual.` | 穿墙透视、夜视、隐藏 UI、自由相机 |
| 进度 | `progression.` | 解锁所有关卡、获得所有技能、跳过任务 |
| 资源 | `resource.` | 无限金钱/材料/经验、物品生成 |

**命令列表**：

```
cheat.godmode = true         // 无敌
cheat.noclip = true          // 穿墙飞行
cheat.infinite_ammo = true   // 无限弹药
cheat.all_weapons             // 解锁所有武器
cheat.speed 2.0               // 2 倍速
cheat.give_xp 10000           // 获得经验
cheat.unlock_level 5          // 解锁第 5 关
cheat.spawn_item "Sword_Legendary" 1  // 生成物品
```

#### 9.3 作弊保护

```
Release 构建保护:
  1. 所有标记为 ConsoleCommandFlags::Cheat 的命令在 Release 中不存在
     → 通过 #ifdef DUCT_RELEASE / constexpr if 完全编译剔除
  2. 所有标记为 CVarFlags::Cheat 的 CVar 在 Release 中不可写
     → Set() 返回 Error("Cheat CVars are disabled in Release builds")
  3. 存档文件中的作弊标记:
     struct SaveMetadata {
         bool cheatsEverEnabled = false;  // 一旦开启作弊，永久标记存档
         uint32_t cheatFlagsUsed;         // 使用了哪些作弊类别
     };
     → UI 中显示 "此存档使用了作弊" 标识
     → 排行榜禁用该存档的上传

  Development 构建保护:
    - 作弊可用但默认隐藏（CVar cheat.unlock_all = false）
    - 需要显式通过命令行参数 --allow-cheats 或 CVar 开启
    - 在存档元数据中记录作弊使用
```

#### 9.4 作弊持久化

```
作弊状态存储:
  - 通过标记为 Archive 的 Cheat CVar 实现
  - 存档在 UserConfig/cheats_state.toml（独立于 user.toml，便于分享/清理）

  cheats_state.toml:
    [cheat]
    godmode = false
    noclip = false
    infinite_ammo = true
    speed = 1.0
    # 仅在开发/测试会话中使用，不随游戏存档分发

  存档集成:
    - 每个 save file 内嵌 SaveMetadata（含 cheatsEverEnabled 标志）
    - Cheat CVar 值不写入游戏存档（防止作弊状态污染玩家存档）
    - 若 cheatsEverEnabled = true，游戏 UI 显示警告图标
```

---

### 10. ImGui Debug Panels

ImGui 调试面板是高级运行时诊断窗口，深度集成到编辑器的 Docking 布局中。这些面板通过 Dear ImGui 渲染，提供丰富的交互式调试体验。

#### 10.1 ECS Entity Browser

```
┌──────────────────────────────────────────────────────────────────┐
│ ECS Entity Browser                                    [X] [Pin]  │
├──────────────────────────────────────────────────────────────────┤
│ Search: [________________________] [🔍]  Archetype: [All ▼]      │
│ Show: ☑ Enabled  ☑ Disabled  ☐ Prefab instances                │
├──────┬──────────────────────────┬──────────┬──────────────────────┤
│ ID   │ Name                     │ Comps    │ Active Systems       │
├──────┼──────────────────────────┼──────────┼──────────────────────┤
│ 001  │ Player                   │ 12       │ Input, Physics, Anim │
│ 002  │ Enemy_Goblin_01          │ 8        │ AI, Physics, Anim    │
│ 003  │ Enemy_Goblin_02          │ 8        │ AI, Physics, Anim    │
│ 004  │ Door_BossRoom            │ 5        │ (none)               │
│ 005  │ Light_Directional        │ 3        │ (none)               │
│ ...  │                          │          │                      │
├──────┴──────────────────────────┴──────────┴──────────────────────┤
│ Total Entities: 1,247 | Displayed: 1,247 | Selected: 1           │
└──────────────────────────────────────────────────────────────────┘

双击 Entity → Inspector 跳转到该 Entity
右键 → "Inspect", "Teleport Camera To", "Destroy"
```

**实现细节**：

```
Entity 数据采集:
  - 每帧从 ECS World 遍历所有 Entity
  - 读取 NameComponent（若存在）→ 显示名称
  - 统计 Component 数量
  - 通过 ECS 的 System 注册表查询哪些 System 持有该 Entity 的 Component 查询

Archetype 过滤:
  - 基于 ECS 的 Archetype（Component 类型组合）
  - 下拉框列出所有活跃的 Archetype（"Transform+MeshRenderer+RigidBody", ...）
  - 选择特定 Archetype → 仅显示匹配的 Entity

搜索:
  - 按名称匹配（大小写不敏感，模糊匹配）
  - 按 Component 类型匹配（如搜索 "RigidBody" → 显示所有有 RigidBody 的 Entity）
  - 按 Entity ID 精确匹配
```

#### 10.2 Component Inspector

```
┌──────────────────────────────────────────────────────────────────┐
│ Component Inspector - Entity[001] "Player"           [X] [Pin]   │
├──────────────────────────────────────────────────────────────────┤
│ ┌─ Transform ───────────────────────────────────── [Reset] ────┐ │
│ │ Position:  [12.500] [0.000] [34.200]                          │ │
│ │ Rotation:  [0.000]  [45.00] [0.000]  (Euler, degrees)        │ │
│ │ Scale:     [1.000]  [1.000] [1.000]                           │ │
│ │ LocalToWorld Matrix (read-only):                               │ │
│ │ ┌──────────────────────────┐                                  │ │
│ │ │ 0.71 -0.00  0.71 12.50  │                                  │ │
│ │ │ 0.00  1.00  0.00  0.00  │                                  │ │
│ │ │-0.71  0.00  0.71 34.20  │                                  │ │
│ │ │ 0.00  0.00  0.00  1.00  │                                  │ │
│ │ └──────────────────────────┘                                  │ │
│ └──────────────────────────────────────────────────────────────┘ │
│                                                                   │
│ ┌─ Health ──────────────────────────────────── [Remove Comp] ──┐ │
│ │ Current: [85]  / Max: [100]                                   │ │
│ │ Regen Rate: [2.5] /s                                           │ │
│ │ IsAlive: ☑  IsInvincible: ☐                                   │ │
│ │ Damage History: [18, 5, 12, 0, ...] (last 10 hits)            │ │
│ └──────────────────────────────────────────────────────────────┘ │
│                                                                   │
│ [+ Add Component]                                                 │
└──────────────────────────────────────────────────────────────────┘
```

**实现**：

```
Component 数据显示:
  - 通过 TypeRegistry 反射获取 Component 的字段布局
  - 根据字段类型渲染对应的编辑器 Widget:
    - float → DragFloat（支持拖动修改，实时生效）
    - int → DragInt
    - bool → Checkbox
    - string → InputText
    - float3 → DuctVectorInput（三列彩色输入框）
    - ResourceHandle → DuctAssetField（显示缩略图 + 路径）
    - Enum → DuctEnumCombo（下拉选择）

  修改立即生效:
    - Widget 交互 → 直接调用 ECS::SetComponent(entity, newValue)
    - 触发 OnChanged 回调（如有注册）
    - 在 Pause Mode 下做运行时调试修改即时生效

  只读字段:
    - TypeRegistry 中标记为 ReadOnly 的属性灰色显示，不可编辑
    - 引擎计算值（如 LocalToWorld 矩阵）自动标记 ReadOnly
```

#### 10.3 System Execution Time Chart

```
┌──────────────────────────────────────────────────────────────────┐
│ System Execution Time                               [X] [Pin]   │
├──────────────────────────────────────────────────────────────────┤
│ Sort by: [Time (desc) ▼]  Last N frames: [60 ▼]                 │
├──────────────────────────────────┬─────────┬────────┬──────────┤
│ System Name                      │ Cur (ms)│ Avg(ms)│ Max(ms)  │
├──────────────────────────────────┼─────────┼────────┼──────────┤
│ RenderSystem::CullAndPrepare     │   3.24  │  3.15  │  4.82    │
│ PhysicsSystem::Step              │   2.18  │  2.10  │  3.45    │
│ AnimationSystem::Evaluate        │   1.82  │  1.75  │  2.31    │
│ AISystem::UpdateAgents           │   0.95  │  0.92  │  1.67    │
│ ScriptSystem::Tick               │   0.52  │  0.48  │  0.89    │
│ AudioSystem::Update              │   0.23  │  0.21  │  0.34    │
│ VFXSystem::UpdateParticles       │   0.15  │  0.14  │  0.22    │
│ ...                              │         │        │          │
├──────────────────────────────────┴─────────┴────────┴──────────┤
│ Total Frame CPU: 12.34 ms (current) / 12.10 ms (avg 60 frames) │
│                                                                   │
│ ████ 蓝色: 平均耗时     ████ 红色: 峰值耗时                     │
│ ──── 灰色虚线: 16.67ms 预算 (60fps)                              │
└──────────────────────────────────────────────────────────────────┘

点击 System 名称 → 展开详细信息:
  - 本帧执行耗时 (ms)
  - 处理的 Entity 数量
  - 生成的 Job 数量和粒度
  - 是否被 JobSystem 并行化
  - 本帧内部的 profile scope 分解（若 System 使用了 DUCT_PROFILE_SCOPE）
```

**数据来源**：

```
System 耗时采集:
  - 每个 System 的 Tick() 方法通过 DUCT_PROFILE_SCOPE 宏包裹
  - Tracy 记录精确耗时（基于硬件时间戳）
  - Debug Panel 从 Profiler 子系统读取最近 300 帧的汇总数据
  - 开销: 读取已采集的数据（无额外采集开销）
```

#### 10.4 Asset Reference Graph

```
┌──────────────────────────────────────────────────────────────────┐
│ Asset Reference Graph                               [X] [Pin]   │
├──────────────────────────────────────────────────────────────────┤
│ Focus Asset: [brick_wall.ductmat                        ] [🔍]   │
├──────────────────────────────────────────────────────────────────┤
│                                                                   │
│              ┌─────────────────────┐                             │
│              │ brick_albedo.ductex │                             │
│              │ (Texture2D)         │                             │
│              └──────────┬──────────┘                             │
│                         │ references                             │
│              ┌──────────▼──────────┐                             │
│              │ brick_wall.ductmat  │ ← FOCUS                      │
│              │ (Material)          │                             │
│              └──┬──────┬──────┬───┘                             │
│                 │ ref  │ ref  │ ref                              │
│    ┌────────────▼─┐ ┌──▼───────┐ ┌────────────▼─┐              │
│    │ wall_small.  │ │ wall_lrg.│ │ floor_tile.  │              │
│    │ ductminst    │ │ ductminst│ │ ductminst    │              │
│    │ (MatInst)    │ │ (MatInst)│ │ (MatInst)    │              │
│    └──────┬───────┘ └─────┬────┘ └──────┬───────┘              │
│           │ ref            │ ref          │ ref                   │
│    ┌──────▼───────┐ ┌─────▼────┐ ┌──────▼───────┐              │
│    │ Entity:      │ │ Entity:  │ │ Entity:      │              │
│    │ Wall_Seg_01  │ │ Wall_02  │ │ Floor_Main   │              │
│    └──────────────┘ └──────────┘ └──────────────┘              │
│                                                                   │
│ Legend: ██ = Texture  ██ = Material  ██ = MaterialInstance      │
│         ██ = Mesh    ██ = Entity                                 │
│                                                                   │
│ Reference Chain: 3 levels deep    Total referencing entities: 32 │
└──────────────────────────────────────────────────────────────────┘
```

**实现**：

```
引用图构建:
  1. 从 ResourceManager 获取指定资产的所有引用（直接引用者）
  2. 对每个引用者，递归查找引用该引用者的实体
  3. 最大递归深度: 5 层（防止无限递归和性能问题）
  4. 使用图形布局算法（Dagre / layered graph）自动排列节点
  5. 节点可点击/拖拽，点击跳转到 Entity 或打开资产编辑器

引用类型:
  - Material 引用 Texture（通过 Material::textureRefs）
  - MaterialInstance 引用 Material（通过 MaterialInstance::parentMaterial）
  - MeshRenderer 引用 MaterialInstance（通过 MeshRenderer::materialInstance）
  - Entity 持有 Component → Component 持有资源引用
```

#### 10.5 编辑器 Docking 集成

所有 ImGui 调试面板通过编辑器 Docking 系统集成：

```
调试面板注册:
  - 面板在 DebugMenu 中列出: Window → Debug → [ECS Browser | Component Inspector | ...]
  - 面板可停靠到 DockSpace 任意位置
  - 面板位置和大小由产品 Workspace owner 持久化到 `editor_workspace.json`
  - 面板可在 Play Mode 和 Pause Mode 中使用
  - 面板在 Release 构建中不存在（通过 #ifdef 条件编译）

快捷键:
  Ctrl+Shift+E → ECS Entity Browser
  Ctrl+Shift+I → Component Inspector
  Ctrl+Shift+S → System Time Chart
  Ctrl+Shift+A → Asset Reference Graph
  Ctrl+Shift+M → Memory Map
```

---

### 11. GPU Debug Markers

GPU Debug Markers 利用 `VK_EXT_debug_utils` 为 RenderDoc、PIX 和 Vulkan 验证层提供结构化的帧分析数据。

#### 11.1 Marker 区域

每个 Render Pass 通过 `vkCmdBeginDebugUtilsLabelEXT` / `vkCmdEndDebugUtilsLabelEXT` 标记：

```
帧结构在 RenderDoc 中的视图:

  Frame #12456
  ├── [CPU] BeginFrame
  ├── [CPU] RecordCommands
  │   ├── [GPU] ShadowMap_Directional    ← VK_EXT_debug_utils label
  │   │   ├── Draw Mesh "rock_01"
  │   │   ├── Draw Mesh "tree_oak"
  │   │   └── Draw Mesh ... (384 draws)
  │   ├── [GPU] ShadowMap_Spot
  │   │   └── ...
  │   ├── [GPU] GBuffer
  │   │   ├── Draw Mesh "player"
  │   │   ├── Draw Mesh "enemy_goblin_01"
  │   │   └── Draw ... (1923 draws)
  │   ├── [GPU] Lighting
  │   │   └── Fullscreen Triangle (1 draw)
  │   ├── [GPU] Transparent
  │   │   └── ...
  │   ├── [GPU] PostProcess
  │   │   ├── Bloom
  │   │   ├── ToneMapping
  │   │   └── ...
  │   ├── [GPU] DebugDraw
  │   │   └── ... (1-3 draws)
  │   └── [GPU] ImGui
  │       └── ... (~5 draws)
  └── [CPU] EndFrame
```

#### 11.2 区域命名约定

```cpp
// 区域命名格式: "Category/PassName"
// 示例:
DUCT_GPU_SCOPE("Shadow/Directional");   // → 在 RenderDoc 中嵌套在 Shadow 组下
DUCT_GPU_SCOPE("Shadow/Spot");
DUCT_GPU_SCOPE("GBuffer/Geometry");
DUCT_GPU_SCOPE("GBuffer/Decals");
DUCT_GPU_SCOPE("Lighting/Deferred");
DUCT_GPU_SCOPE("Lighting/SSAO");
DUCT_GPU_SCOPE("PostProcess/Bloom");
DUCT_GPU_SCOPE("PostProcess/Tonemap");
DUCT_GPU_SCOPE("DebugDraw/Physics");
DUCT_GPU_SCOPE("DebugDraw/AI");
```

**宏实现**：

```cpp
#if DUCT_DEBUG || DUCT_DEVELOPMENT
  // Debug/Development 构建: 插入 GPU marker
  #define DUCT_GPU_SCOPE(name) \
      duct::rhi::ScopedDebugLabel _duct_gpu_label_##__LINE__( \
          cmdList, name, duct::ColorFromString(name) \
      )
  #define DUCT_GPU_SCOPE_COLOR(name, color) \
      duct::rhi::ScopedDebugLabel _duct_gpu_label_##__LINE__(cmdList, name, color)
#else
  // Release 构建: 完全剔除
  #define DUCT_GPU_SCOPE(name) ((void)0)
  #define DUCT_GPU_SCOPE_COLOR(name, color) ((void)0)
#endif

// ScopedDebugLabel RAII 封装:
class ScopedDebugLabel {
public:
    ScopedDebugLabel(CommandList& cmd, const char* name, float4 color)
        : cmdList_(cmd) {
        VkDebugUtilsLabelEXT label{
            .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT,
            .pLabelName = name,
            .color = {color.x, color.y, color.z, color.w}
        };
        vkCmdBeginDebugUtilsLabelEXT(cmd.GetVkCommandBuffer(), &label);
    }
    ~ScopedDebugLabel() {
        vkCmdEndDebugUtilsLabelEXT(cmdList_.GetVkCommandBuffer());
    }
private:
    CommandList& cmdList_;
};
```

#### 11.3 资源命名

所有 Vulkan 对象通过 `vkSetDebugUtilsObjectNameEXT` 设置可读名称，在 RenderDoc/PIX 中显示：

```
资源命名规范（"Type:Description"）:

  纹理:
    "Texture: brick_albedo"                    // VkImage
    "Texture: skybox_cubemap"                  // VkImage
    "TexView: brick_albedo_SRV"                // VkImageView

  缓冲区:
    "Buffer: Scene_VertexBuffer"               // VkBuffer
    "Buffer: Frame_UniformRing"                // VkBuffer
    "Buffer: Mesh_DrawIndirect"                // VkBuffer

  Pipeline:
    "PSO: GBuffer_Standard"                   // VkPipeline
    "PSO: Shadow_Directional"                 // VkPipeline
    "PSO: PostProcess_Bloom"                  // VkPipeline

  描述符:
    "DescSet: PerFrame_Global"                // VkDescriptorSet
    "DescLayout: Material_Standard"          // VkDescriptorSetLayout

  其他:
    "RenderPass: GBuffer"                    // VkRenderPass (若使用非动态渲染)
    "CmdPool: MainThread_Graphics"           // VkCommandPool
    "Fence: Frame_2_Submit"                  // VkFence
```

**自动命名策略**：

```
自动命名时机:
  - RHITexture::Create() → 调试模式下自动调用 SetDebugName
  - RHIBuffer::Create() → 基于 desc.debugName 参数
  - RHIPipeline::Create() → 基于 desc.debugName 参数

命名辅助宏:
  #define DUCT_SET_VK_NAME(obj, type, name) \
      rhi::SetDebugName(device, obj, type, name)

  // 使用:
  DUCT_SET_VK_NAME(vkImage, VK_OBJECT_TYPE_IMAGE,
                   fmt::format("Texture: {}", textureName));
```

#### 11.4 GPU 断点与着色器调试

```
GPU 断点（通过 VK_EXT_debug_utils 的 Address Binding）:
  - 在 RenderDoc 中对着色器行号设置断点
  - 需要 SPIR-V 编译时保留源码映射（debug symbols）
  - DUCT_DEBUG_GPU_CAPTURE() 宏标记特定的绘制调用，便于在 RenderDoc 中定位

GPU 捕获控制:
  console: gpu_capture_start   → 标记下一帧需要捕获（通过 VK_EXT_debug_utils 的 Tag）
  console: gpu_capture_stop    → 停止标记

  DUCT_GPU_MARK_CAPTURE("interesting frame")  → 在 RenderDoc 帧列表中可搜索
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| 独立 Console UI 层（非 ImGui） | Release/Development 构建都可用；ImGui 不能在 Release 构建中使用 |
| CVar 系统（Core Foundation 拥有） | UE/Unity 验证过的范式，简单强大；Debugging 仅暴露控制台读写接口；单一数据源避免同步问题 |
| Debug Draw 作为独立 Pass | 不干扰正常渲染，线框模式；类别过滤支持在不影响性能的条件下选择性开启 |
| 动态环形缓冲区（Debug Draw） | 4MB 环形缓冲区避免每帧分配；三重缓冲允许 CPU 领先 GPU 2 帧，消除阻塞 |
| 崩溃报告与引擎解耦 | 引擎崩溃时仍可生成报告；独立的信号处理器不受引擎堆栈污染 |
| 条件编译剔除 Debug 代码 | Release 零开销；所有调试功能通过 `#ifdef` 或 `constexpr if` 在编译期移除 |
| 远程调试控制台（TCP/IP） | 移动设备、游戏主机、远程 PC 调试的基础设施；简单文本协议兼容 telnet/nc，无需专用客户端 |
| 断言对话框交互式选项 | Break 进入调试器、Continue 跳过单次、Ignore All 记录忽略列表——三级粒度避免开发者被重复断言阻塞 |
| 基于 Trie 的自动补全 | O(k) 前缀搜索、内存紧凑、支持层级结构（CVar 点号分隔、VFS 路径斜杠分隔） |
| 上下文感知补全 | 第一个 token 补全命令名，后续 token 根据命令参数类型补全具体值（Entity 名、资源路径、枚举），提升输入效率 |
| 控制台历史跨会话持久化 | 减少开发者重复输入；append-only 写入确保崩溃时不丢失 |
| 类别过滤（Debug Draw） | 不同模块（物理/AI/音频/渲染）各自贡献调试几何体；选择性关闭不需要的类别保持画面可读 |
| 可视化模式注入 Frame Graph | 非侵入式设计：可视化模式作为可选 Pass 注入，不影响正常渲染管线的结构和性能 |
| 内存泄漏检测按类型/年龄分组 | 快速定位问题来源：按分配类型（Texture、Buffer、Entity）分组；按年龄排序识别渐进式泄漏 |
| Trace-based 系统耗时采集 | 复用 Tracy Profiler 数据，Debug Panel 仅读取已有数据——无额外采集开销 |
| GPU 资源命名自动化 | 减少手动命名遗漏；RenderDoc/PIX 中所有对象可识别；命名规范统一 |
| Cheat 完全编译剔除（Release） | 作弊码在 Release 构建中不存在——无内存占用，无命令解析开销，无法通过逆向工程恢复 |
| 双 World 调试（Editor + Game）| 编辑器和 PIE 模式共享同一套调试面板基础设施；Component Inspector 自动感知当前活跃 World |

---

## 被依赖

- 所有模块（开发调试）——控制台命令注册、CVar 读写、Debug Draw 调用、断言对话框由各模块使用
- `11-editor.md` — 编辑器 Console 面板共享 Console 后端；ImGui 调试面板集成到编辑器 Docking 布局
- `13-runtime-ui.md` — ImGui 调试面板的渲染后端（独立运行时模式下自行初始化 ImGui 上下文）
- `03a-rendering-rhi.md` — GPU Debug Markers 注入到命令流；Debug Draw Pass 集成到 Frame Graph
- `01-core/error-policy.md` — DUCT_ASSERT/DUCT_VERIFY 宏由 ErrorPolicy 定义，Debugging 模块实现断言对话框的 UI 和调用栈采集
