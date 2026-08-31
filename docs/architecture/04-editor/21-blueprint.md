---
id: blueprint
layer: 10
title: Blueprint
status: planned
group: tools
cmake_targets: []
depends_on: [ecs, scripting, serialization]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L10: Visual Scripting (Blueprint)

> **状态：** docs-only / `planned`。无 CMake target，无实现代码。本文是规划文档，不是现行实现说明。

## 职责

提供基于节点图的可视化脚本系统，允许设计师在不写 C++/Lua 代码的情况下创建游戏逻辑。类比 Unreal Blueprint——通过连线图定义事件、函数、变量和流程控制。

**定位**：蓝图是**Lua 脚本的图形化替代**，不是 Lua 的替代品。用户可根据偏好选择 Lua 或 Blueprint，也可混合使用。

## 依赖

- `04-ecs.md` — 蓝图通过 ECS API 操作 Entity/Component
- `10-scripting.md` — 蓝图层与 Lua 脚本并列，共享 ECS 绑定
- `14-serialization.md` — 蓝图序列化（节点图→资源文件）

---

## 架构

```
┌──────────────────────────────────────────────┐
│           Blueprint Editor                    │
│                                               │
│  ┌─────────────────┐  ┌───────────────────┐  │
│  │  Event Graph     │  │  Variable Panel    │  │
│  │  (事件节点图)     │  │  (变量列表)         │  │
│  │                  │  │                    │  │
│  │ [BeginPlay]→[ ]  │  │  Health: float     │  │
│  │              ↓   │  │  Speed: float      │  │
│  │           [Print] │  │  Target: Entity    │  │
│  └─────────────────┘  └───────────────────┘  │
│                                               │
│  ┌─────────────────────────────────────────┐ │
│  │         Detail Panel                     │ │
│  │  选中节点的属性设置                        │ │
│  └─────────────────────────────────────────┘ │
└──────────────────────────────────────────────┘
         │ 编译
         ▼
┌──────────────────────────────────────────────┐
│         Blueprint VM (虚拟机)                 │
│  解释执行节点图 或 JIT 编译为字节码            │
└──────────────────────────────────────────────┘
```

---

## Blueprint 类型

### Actor Blueprint

挂载到 Entity 的行为蓝图。类似 Unreal 的 Actor Blueprint。

```
Actor Blueprint "Enemy":
  变量: Health, Speed, PatrolPath
  组件: MeshRenderer, Collider, AudioSource
  事件图: BeginPlay → 设置初始状态, OnDamage → 扣血逻辑, OnDeath → 死亡动画
```

### Function Library

无状态的纯函数蓝图，可被其他蓝图调用。

```
Function Library "MathUtils":
  Distance(from, to) → float
  IsInRange(value, min, max) → bool
  RandomPointInSphere(center, radius) → float3
```

### Macro Library

节点宏：将一组节点打包为可复用的复合节点。

```
Macro "ForEachInArray":
  输入: Array<Entity>
  输出: Current Entity (每次触发)
```

### Interface Blueprint

定义一组可被多个蓝图实现的事件/函数签名，类似于 C++ 纯虚接口或 Unreal 的 Blueprint Interface。

```
Interface "Interactable":
  函数: OnInteract(instigator: Entity) → void
  函数: GetInteractionPrompt() → string
  事件: OnFocusBegin, OnFocusEnd
```

任何 Actor Blueprint 可实现一个或多个接口，调用方无需知道具体类型即可通过接口引用调用。

---

## 节点系统

### 执行流

节点间通过**执行引脚**（白色线）串联执行顺序：

```
[Event BeginPlay] ──→ [Delay 2s] ──→ [Print "Hello"] ──→ [Set ActorLocation]
```

### 数据流

**数据引脚**（有颜色，类型区分）传递具体值：

```
[Get PlayerHealth] ──(float)──→ [Clamp 0 to 100] ──(float)──→ [Set UI HealthBar]
```

### 节点分类

#### 事件节点

| 节点 | 说明 |
|------|------|
| `BeginPlay` | Entity 创建时触发（一次） |
| `Tick` | 每帧触发（deltaTime 输出） |
| `OnCollisionEnter` | 碰撞开始 |
| `OnCollisionExit` | 碰撞结束 |
| `OnDamage` | 受到伤害 |
| `OnInputAction` | 输入 Action 触发 |
| `Custom Event` | 用户自定义事件 |

#### 流程控制节点

| 节点 | 说明 |
|------|------|
| `Branch` | if/else 分支（bool 条件） |
| `Switch` | 多路分支（int/enum） |
| `ForLoop` | 计数循环 |
| `ForEachLoop` | 数组遍历 |
| `WhileLoop` | 条件循环 |
| `Sequence` | 顺序执行（多个输出依次触发） |
| `Delay` | 延迟执行（秒） |
| `Gate` | 门控（Open/Close 控制是否通过） |
| `DoOnce` | 只执行一次 |

#### 数学/逻辑节点

| 类别 | 节点 |
|------|------|
| 算术 | Add, Sub, Mul, Div (int/float/vector) |
| 比较 | Equal, NotEqual, Greater, Less, Between |
| 逻辑 | And, Or, Not, Xor |
| 位运算 | BitAnd, BitOr, BitNot, BitShift |
| 向量 | Length, Normalize, Dot, Cross, Lerp |

#### ECS 节点

| 节点 | 说明 |
|------|------|
| `GetComponent` | 读 Entity 的 Component 属性 |
| `SetComponent` | 写 Entity 的 Component 属性 |
| `CreateEntity` | 创建新 Entity（指定 Component） |
| `DestroyEntity` | 销毁 Entity |
| `FindEntity` | 按名称/Tag 查找 Entity |
| `QueryEntities` | 批量查询 Entity |
| `GetAllEntitiesWithTag` | 按 Tag 获取列表 |

#### 变换节点

| 节点 | 说明 |
|------|------|
| `Get Actor Location` | 获取 Entity 世界位置 |
| `Set Actor Location` | 设置 Entity 世界位置 |
| `Get Actor Rotation` | 获取 Entity 旋转 |
| `Look At` | 设置朝向目标 |
| `Move To` | 平滑移动到目标位置 |

#### 变量节点

| 节点 | 说明 |
|------|------|
| `Get Variable` | 读取蓝图变量 |
| `Set Variable` | 写入蓝图变量 |

#### 函数调用节点

可以调用任何已注册的蓝图函数、System 方法、或 Lua 函数。

---

## Event Graph Patterns（事件图模式）

蓝图的核心编程模型是事件驱动。以下是在蓝图中最常用的事件图模式和实现方式。

### 输入事件 → 游戏响应链

最常见的模式：玩家输入触发一连串游戏逻辑。

```
[OnInputAction "Jump"] → [Branch: IsGrounded?]
  ├─ True → [ApplyImpulse (0,0,500)] → [PlayAnimation "Jump"]
  └─ False → [DoNothing]
```

实现要点：
- 输入事件由 Platform 层（SDL3）捕获后，通过 InputSystem 分发到绑定了该 Action 的 Entity。
- 每个 Input Action 在蓝图中对应一个事件节点，节点携带 Action 名称作为标识符。
- 多个蓝图可同时监听同一 Input Action（例如：玩家移动 + UI 菜单快捷键），执行顺序按蓝图优先级排序。

### 计时器与延迟

| 模式 | 节点 | 说明 |
|------|------|------|
| 一次性延迟 | `Delay N seconds` | 暂停执行流 N 秒后继续 |
| 循环计时器 | `SetTimer + OnTimer` | 创建循环定时器，绑定到事件节点 |
| 帧延迟 | `Delay Until Next Frame` | 下一帧继续执行（用于等待渲染状态就绪） |
| 条件等待 | `WaitUntil` | 轮询条件为 true 时继续（内部每帧检查） |

`Delay` 节点内部实现：将当前执行上下文挂起，向 TimerManager 注册回调。定时器到期后，TimerManager 将上下文重新入队到 VM 的执行队列。

### 自定义事件分发

用户可定义不含预设触发条件的 Custom Event：

```
[Custom Event "OnPlayerDied"]
  ↓
[Broadcast "OnPlayerDied" (killer: Entity, damageType: int)]
```

自定义事件可通过以下方式触发：
1. **直接调用**：在一个蓝图中通过 `Call Custom Event` 节点触发另一蓝图的同名事件（需要目标蓝图引用）。
2. **Event Dispatcher（事件分发器）**：广播模式，不指定目标，所有绑定了该分发器的蓝图均收到事件。

### Event Dispatcher（广播到多个监听者）

Event Dispatcher 是一对多的广播机制，类比 Unreal 的 Event Dispatcher 或 C# 的 event/multicast delegate。

```
Dispatcher "OnGameStateChanged":
  参数: OldState: int, NewState: int

绑定方式:
  1. 在蓝图编辑器中，将 Dispatcher 引脚连接到目标事件节点（静态绑定）。
  2. 在运行时通过 "Bind Event to Dispatcher" 节点动态绑定/解绑。
```

执行语义：
- 广播按绑定顺序依次调用所有监听者。
- 若某个监听者执行期间抛出错误，其余监听者仍继续执行（不中断广播）。
- 支持 `Unbind All from Dispatcher` 批量解绑。

### 运行时事件绑定/解绑

运行时可动态添加或移除事件监听：

```
[BeginPlay] → [Bind "OnPickupCollected" to "UpdateInventoryCount"]
[OnDestroy] → [Unbind "OnPickupCollected" from "UpdateInventoryCount"]
```

动态绑定适用于生命周期不匹配的对象（例如：UI Widget 暂时监听玩家状态变化，销毁时解除绑定防止悬垂引用）。

---

## 变量系统

```
蓝图变量:
  name: string
  type: int | float | bool | string | float3 | Entity | Handle<...> | Enum
  default: Value
  exposed: bool            // 是否在 Inspector 中显示
  editable: bool           // 是否在实例中可修改
  tooltip: string
  category: string         // 分组（如 "Combat"）
```

### 数组变量

```
Array<int> PatrolPointIndices
Array<Entity> EnemiesInRange
```

支持操作：Add, Remove, Get(index), Length, Clear, Contains, Find。

---

## Blueprint 数据类型系统

蓝图使用完整的静态类型系统，编译期检查类型兼容性。

### 类型层级

```
BlueprintType (基类)
├── Primitive
│   ├── bool
│   ├── int32, int64
│   ├── float, double
│   └── string
├── Math
│   ├── float2, float3, float4 (向量)
│   ├── quaternion (四元数)
│   └── matrix4x4
├── Engine
│   ├── Entity (实体引用 / Handle)
│   ├── ComponentRef (组件引用)
│   ├── ResourceHandle<T> (资源句柄)
│   ├── Transform (位置+旋转+缩放)
│   └── AABB, Sphere (几何)
├── Container
│   ├── Array<T>
│   ├── Map<K, V>
│   └── Set<T>
├── Struct (用户自定义结构体)
└── Enum (用户自定义枚举)
```

### 类型转换规则

| 源类型 | 目标类型 | 转换方式 | 说明 |
|--------|----------|----------|------|
| int32 | float | 隐式 (widening) | 无损 |
| float | int32 | 显式 (narrowing) | 截断小数，需用户确认 |
| int32 | string | 显式 | `ToString` 节点 |
| float3 | float | 不可转换 | 使用 `.x`, `.y`, `.z` 成员访问 |
| float | float3 | 显式 | `MakeFloat3(v, v, v)` 节点 |
| Entity | bool | 隐式 | IsValid() 检查 |
| T | Array<T> | 显式 | `MakeArray` 节点创建单元素数组 |

**自动转换（编译期插入转换节点）**：仅 widening 转换自动处理（int→float→double）。Narrowing 转换必须在节点图中显式插入转换节点，防止精度丢失。

### 容器操作

**Array<T>**

| 节点 | 签名 | 说明 |
|------|------|------|
| `Add` | Array<T>, T → Array<T> | 追加元素到末尾 |
| `AddUnique` | Array<T>, T → Array<T> | 仅当元素不存在时追加 |
| `Insert` | Array<T>, int, T → Array<T> | 指定位置插入 |
| `Remove` | Array<T>, int → Array<T> | 移除指定索引元素 |
| `RemoveItem` | Array<T>, T → Array<T> | 移除第一个匹配元素 |
| `Get` | Array<T>, int → T | 索引访问（带边界检查） |
| `Set` | Array<T>, int, T → Array<T> | 索引赋值 |
| `Length` | Array<T> → int | 返回元素数量 |
| `Clear` | Array<T> → Array<T> | 清空数组 |
| `Contains` | Array<T>, T → bool | 是否包含元素 |
| `Find` | Array<T>, T → int | 查找元素索引，-1 表示未找到 |
| `Sort` | Array<T> → Array<T> | 升序排序（需 T 支持比较） |
| `Slice` | Array<T>, int, int → Array<T> | 子数组 [start, end) |

**Map<K, V>**

| 节点 | 签名 | 说明 |
|------|------|------|
| `Add` | Map<K,V>, K, V → Map<K,V> | 添加键值对 |
| `Get` | Map<K,V>, K → V | 按键取值 |
| `Set` | Map<K,V>, K, V → Map<K,V> | 按键赋值 |
| `Remove` | Map<K,V>, K → Map<K,V> | 移除键 |
| `Contains` | Map<K,V>, K → bool | 键是否存在 |
| `Keys` | Map<K,V> → Array<K> | 获取所有键 |
| `Values` | Map<K,V> → Array<V> | 获取所有值 |
| `Length` | Map<K,V> → int | 键值对数量 |

**Set<T>**

| 节点 | 签名 | 说明 |
|------|------|------|
| `Add` | Set<T>, T → Set<T> | 添加元素（自动去重） |
| `Remove` | Set<T>, T → Set<T> | 移除元素 |
| `Contains` | Set<T>, T → bool | 是否存在 |
| `Length` | Set<T> → int | 元素数量 |
| `Union` | Set<T>, Set<T> → Set<T> | 并集 |
| `Intersection` | Set<T>, Set<T> → Set<T> | 交集 |
| `Difference` | Set<T>, Set<T> → Set<T> | 差集 |

### 结构体 & 枚举定义

设计器可在蓝图编辑器中定义自定义结构体和枚举，存储为蓝图资源的一部分：

```
Struct "DamageInfo":
  Field: Amount: float
  Field: Type: int (DamageType enum)
  Field: Instigator: Entity
  Field: Position: float3
  Field: IsCritical: bool

Enum "DamageType":
  Value: Physical = 0
  Value: Fire = 1
  Value: Ice = 2
  Value: Poison = 3
```

结构体字段访问通过 `Break Struct` / `Make Struct` 节点：
- **Break DamageInfo**：将结构体展开为多个输出引脚（Amount, Type, Instigator, Position, IsCritical）。
- **Make DamageInfo**：将多个输入引脚组合为一个结构体。
- 也支持单字段访问：`Get Field "Amount"` / `Set Field "Amount"` 节点，避免展开不需要的字段。

---

## 蓝图虚拟机 (VM)

### 编译

节点图 → 中间表示 (IR) → 字节码：

```
编译步骤:
  1. 验证: 检查类型兼容、死节点检测、循环检测
  2. 拓扑排序: 确定执行顺序
  3. 生成 IR: 类似三地址码
  4. 优化: 常量折叠、死代码消除、公共子表达式消除
  5. 生成字节码: 紧凑的指令流
  6. 序列化: 存入 Blueprint 资源文件
```

### 虚拟机架构

Duct 蓝图 VM 采用**栈式虚拟机**（Stack-based VM），非寄存器式。原因：

| 属性 | 栈式 | 寄存器式 |
|------|------|----------|
| 指令密度 | 极高（操作数隐含在栈中） | 中等（需编码寄存器 ID） |
| 编译器复杂度 | 低（无需寄存器分配） | 高（需要寄存器分配算法） |
| 指令数量 | 多（更多 push/pop） | 少（直接在寄存器上操作） |
| 调试难度 | 低（栈帧清晰、变量位置确定） | 中等（变量在寄存器间移动） |
| 解释执行效率 | 中等 | 略高（较少数据搬运） |

**选型理由**：蓝图目标是设计师友好、调试简单，而非极致性能。栈式 VM 更简单，编译器生成的字节码更紧凑，且每个操作的值都在栈上，调试时容易检查。对 90% 的游戏逻辑（事件响应、UI 交互、AI 决策树）足够快。

### 完整指令集 (ISA)

指令编码格式：`[opcode: 1 byte][flags: 1 byte][operands: variable]`

#### 数据移动指令

| 助记符 | 操作码 | 操作数 | 栈效应 | 说明 |
|--------|--------|--------|--------|------|
| `PUSH_CONST` | 0x01 | const_idx: u16 | +1 | 将常量表中第 N 个常量压入栈 |
| `PUSH_VAR` | 0x02 | var_idx: u16 | +1 | 将蓝图变量值压入栈 |
| `POP_VAR` | 0x03 | var_idx: u16 | -1 | 弹出栈顶值写入蓝图变量 |
| `PUSH_LOCAL` | 0x04 | local_idx: u8 | +1 | 将局部变量压入栈 |
| `POP_LOCAL` | 0x05 | local_idx: u8 | -1 | 弹出栈顶值写入局部变量 |
| `DUP` | 0x06 | — | +1 | 复制栈顶值 |
| `SWAP` | 0x07 | — | 0 | 交换栈顶两个值 |
| `POP` | 0x08 | — | -1 | 丢弃栈顶值 |

#### 算术指令（每类覆盖 int32/int64/float/double/vec）

| 助记符 | 操作码范围 | 栈效应 | 说明 |
|--------|------------|--------|------|
| `ADD` | 0x10-0x14 | -1 | 弹两值，压入和 |
| `SUB` | 0x15-0x19 | -1 | 弹两值，压入差 (a - b) |
| `MUL` | 0x1A-0x1E | -1 | 弹两值，压入积 |
| `DIV` | 0x1F-0x23 | -1 | 弹两值，压入商 (a / b) |
| `MOD` | 0x24-0x28 | -1 | 弹两值，压入模 (仅整数) |
| `NEG` | 0x29-0x2D | 0 | 栈顶取负 |
| `ABS` | 0x2E-0x32 | 0 | 栈顶取绝对值 |

flags 字段编码类型：0=int32, 1=int64, 2=float, 3=double, 4=float3。

#### 比较 & 逻辑指令

| 助记符 | 操作码 | 栈效应 | 说明 |
|--------|--------|--------|------|
| `EQ` | 0x33 | -1 | 弹两值，压入 a == b (bool) |
| `NEQ` | 0x34 | -1 | 弹两值，压入 a != b |
| `LT` | 0x35 | -1 | 弹两值，压入 a < b |
| `LTE` | 0x36 | -1 | 弹两值，压入 a <= b |
| `GT` | 0x37 | -1 | 弹两值，压入 a > b |
| `GTE` | 0x38 | -1 | 弹两值，压入 a >= b |
| `AND` | 0x39 | -1 | 逻辑与（短路求值由编译器保证） |
| `OR` | 0x3A | -1 | 逻辑或 |
| `NOT` | 0x3B | 0 | 逻辑非 |
| `XOR` | 0x3C | -1 | 逻辑异或 |

#### 控制流指令

| 助记符 | 操作码 | 操作数 | 说明 |
|--------|--------|--------|------|
| `JMP` | 0x40 | offset: i16 | 无条件跳转（相对偏移） |
| `JMP_IF_TRUE` | 0x41 | offset: i16 | 栈顶为 true 时跳转（弹栈） |
| `JMP_IF_FALSE` | 0x42 | offset: i16 | 栈顶为 false 时跳转（弹栈） |
| `CALL` | 0x43 | func_idx: u16 | 调用蓝图函数（压栈帧） |
| `CALL_NATIVE` | 0x44 | native_idx: u16 | 调用原生 C++ 函数 |
| `CALL_INTERFACE` | 0x45 | iface_idx: u16, method_idx: u8 | 通过接口调用 |
| `RET` | 0x46 | — | 从当前函数/事件返回 |
| `HALT` | 0x47 | — | VM 停止（事件图结束） |

#### 容器操作指令

| 助记符 | 操作码 | 操作数 | 说明 |
|--------|--------|--------|------|
| `ARRAY_NEW` | 0x50 | elem_type: u8 | 创建空数组，压入引用 |
| `ARRAY_PUSH` | 0x51 | — | array, elem → array（追加元素） |
| `ARRAY_GET` | 0x52 | — | array, idx → element |
| `ARRAY_SET` | 0x53 | — | array, idx, elem → array |
| `ARRAY_LEN` | 0x54 | — | array → int |
| `ARRAY_POP` | 0x55 | — | array → array, elem（弹出末元素） |
| `MAP_NEW` | 0x56 | key_type: u8, val_type: u8 | 创建空 Map |
| `MAP_GET` | 0x57 | — | map, key → value |
| `MAP_SET` | 0x58 | — | map, key, val → map |
| `MAP_CONTAINS` | 0x59 | — | map, key → bool |
| `MAP_REMOVE` | 0x5A | — | map, key → map |

#### ECS / 引擎指令

| 助记符 | 操作码 | 操作数 | 说明 |
|--------|--------|--------|------|
| `GET_COMPONENT` | 0x60 | comp_type_id: u16 | entity → component_data |
| `SET_COMPONENT` | 0x61 | comp_type_id: u16 | entity, data → void |
| `FIND_ENTITY` | 0x62 | — | name:string → entity |
| `CREATE_ENTITY` | 0x63 | — | void → entity |
| `DESTROY_ENTITY` | 0x64 | — | entity → void |
| `GET_TRANSFORM` | 0x65 | — | entity → position, rotation, scale |
| `SET_TRANSFORM` | 0x66 | — | entity, pos, rot, scale → void |
| `GET_WORLD_POS` | 0x67 | — | entity → float3 |
| `GET_FORWARD` | 0x68 | — | entity → float3 |
| `GET_RIGHT` | 0x69 | — | entity → float3 |
| `YIELD` | 0x6A | — | 挂起当前执行（用于 Delay/异步节点） |

#### 调试 & 断言指令

| 助记符 | 操作码 | 操作数 | 说明 |
|--------|--------|--------|------|
| `BREAKPOINT` | 0xF0 | node_id: u32 | 软件断点指令（仅 Debug 模式） |
| `ASSERT` | 0xF1 | msg_idx: u16 | 栈顶 false 时触发断言失败 |
| `TRACE` | 0xF2 | node_id: u32 | 记录执行追踪（性能分析用） |

**指令总数**: ~78 条（含类型变体），覆盖所有蓝图节点语义。

### 编译示例：Walkthrough

给定以下简单节点图：

```
[Event BeginPlay]
  │
  ▼
[Branch: Health > 0?]
  ├─ True → [Print "Alive"]
  └─ False → [Print "Dead"]
```

编译过程：

**步骤 1: 解析 (Parse)**

将节点图转换为 AST 节点序列：

```
EventNode(name="BeginPlay", id=1)
  → BranchNode(condition=CompareOp::GT, id=2)
    → CallNativeNode(func="Print", args=["Alive"], id=3)
    → CallNativeNode(func="Print", args=["Dead"], id=4)
```

**步骤 2: 验证 (Validate)**

- 检查 Branch 条件引脚类型 = bool，组件 `Health > 0` 确实返回 bool。通过。
- 检查 Print 参数类型 = string，"Alive"/"Dead" 是 string 字面量。通过。
- 检查无不可达节点、无循环依赖。通过。

**步骤 3: 优化 (Optimize)**

- "Alive" 和 "Dead" 是常量字符串，放入常量表 index=0 和 index=1。
- Health 是蓝图变量，映射到 var_idx=0。
- 常数 0 放入常量表 index=2。

**步骤 4: 代码生成 (Code Gen)**

按拓扑序遍历 AST，逐节点生成指令：

```
// Event BeginPlay (node_id=1)
TRACE 0x00000001

// Health > 0 表达式 (node_id=2)
PUSH_VAR var_idx=0       // [Health_value]
PUSH_CONST const_idx=2   // [Health_value, 0]
GT                        // [true_or_false]

// Branch
DUP                       // [result, result]
JMP_IF_TRUE +17           // true分支 → offset to "Alive" path
                           // false分支继续

// False: Print "Dead" (node_id=4)
PUSH_CONST const_idx=1   // ["Dead"]
CALL_NATIVE native_idx=3  // Print()
JMP +9                    // 跳转到结束

// True: Print "Alive" (node_id=3)
PUSH_CONST const_idx=0   // ["Alive"]
CALL_NATIVE native_idx=3  // Print()

// End
HALT
```

最终字节码（16 进制表示）：

```
F2 00000001          // TRACE node 1
02 0000              // PUSH_VAR 0
01 0002              // PUSH_CONST 2
35 02                // GT (float type flag=2)
06                   // DUP
41 0011              // JMP_IF_TRUE +17
01 0001              // PUSH_CONST 1
2C 0003              // CALL_NATIVE 3
40 0009              // JMP +9
01 0000              // PUSH_CONST 0
2C 0003              // CALL_NATIVE 3
47                   // HALT
```

共 27 字节，3 个节点 → 平均 9 字节/节点。

### 运行时 VM 执行循环

```
VM 执行循环 (简化):
  while (ip < instructions.size) {
    opcode = instructions[ip++];
    switch (opcode) {
      case PUSH_CONST: stack.push(constants[read<uint16>()]); break;
      case PUSH_VAR: stack.push(variables[read<uint16>()]); break;
      case POP_VAR: variables[read<uint16>()] = stack.pop(); break;
      case ADD: b = stack.pop(); a = stack.pop(); stack.push(a + b); break;
      case JMP: ip += read<int16>(); break;
      case JMP_IF_TRUE:
        offset = read<int16>();
        if (stack.pop().as_bool()) ip += offset;
        break;
      case CALL_NATIVE:
        native_fn = nativeTable[read<uint16>()];
        native_fn(stack, context);
        break;
      case HALT: return;
      ...
    }
  }
```

**执行模型要点**：

- **单线程事件驱动**：VM 运行在主线程，按事件队列顺序执行。一个事件图执行完毕后，才处理下一个事件。
- **协作式抢占**：`YIELD` 指令挂起当前执行流，将控制权交还给事件循环。`Delay` 和 `WaitUntil` 节点内部生成 `YIELD`。
- **栈深度上限**：每个蓝图实例的求值栈上限为 256 个槽位，编译期可检测溢出。
- **调用深度上限**：函数调用链最大深度 128 层，防止无限递归爆栈。

### 性能特征

| 指标 | 目标值 | 说明 |
|------|--------|------|
| 单指令解释延迟 | < 20ns | 现代 CPU 上 switch-dispatch 的目标 |
| Event BeginPlay → 首个节点 | < 1us | 事件分发 + 第一条指令执行 |
| 100 节点事件图耗时 | < 5us | 典型的中等复杂 AI 决策 |
| 10000 节点/帧预算 | < 500us | 帧预算 16ms 的 ~3%，留给 C++/Physics/渲染 CPU 周期 |
| 源码大小（指令流） | ~10B/node | 平均每个节点生成的字节码大小 |

**优化手段**：
- **Computed Goto**：将 `switch(opcode)` 替换为 GCC/Clang 的 `goto *dispatch_table[opcode]`，解释循环提速 15-25%。
- **值栈预分配**：栈内存在蓝图实例化时一次性分配，避免运行时 realloc。
- **常量表共享**：同一蓝图的多个实例共享常量表（只读内存），节省 RAM。
- **类型特化**：对高频指令（ADD float、EQ int）生成类型特化的解释路径，避免 type flag 分支。

---

## Blueprint 编译管线

完整的编译管线包含五个阶段：解析 → 验证 → 优化 → 代码生成 → 链接。每个阶段以不可变的数据结构传递，支持增量编译（单个节点修改后仅重编译受影响的图）。

```
┌──────────┐    ┌──────────┐    ┌──────────┐    ┌──────────┐    ┌──────────┐
│  Parser  │ → │Validator │ → │Optimizer │ → │Code Gen  │ → │ Linker   │
│ 节点图   │    │ 类型检查  │    │ 常量折叠  │    │ AST→字节码│    │ 符号解析  │
│ → AST    │    │ 错误报告  │    │ 死代码消除│    │           │    │ 跨蓝图引用│
└──────────┘    └──────────┘    └──────────┘    └──────────┘    └──────────┘
```

### 阶段 1: 解析器 (Parser)

**输入**：用户在编辑器中构建的节点图（Node Graph）。

**输出**：抽象语法树 (AST)，包含节点列表、连接列表、变量定义。

```
解析流程:
  1. 节点拓扑排序 — 以事件节点为根，沿执行引脚走 BFS，确定节点顺序。
  2. 连接分类 — 分离执行连接和数据连接。执行连接构成控制流图 (CFG)，数据连接构成数据依赖图 (DDG)。
  3. AST 节点构造 — 每种蓝图节点类型映射到对应的 AST 节点类型：
     - EventNode: 事件入口，包含事件签名
     - BranchNode: 条件分支，包含条件表达式和两个子 CFG
     - CallNode: 函数调用，包含目标函数标识和实参 AST 列表
     - VarGetNode / VarSetNode: 变量读写
     - SequenceNode: 顺序执行子节点列表
     - LiteralNode: 常量/字面量值
  4. 表达式树构建 — 数据引脚链构成表达式树，作为对应执行节点的子 AST。
```

**AST 节点结构** (内部表示):

```
struct AstNode {
    AstNodeType type;         // Event, Branch, Call, Sequence, Literal, ...
    uint32_t sourceNodeId;    // 来源编辑器节点 ID（调试/错误报告用）
    std::vector<AstNode*> children;  // 子 AST 节点
    // 类型相关数据在派生结构中：
    //   CallNode: functionIndex, argumentNodes[]
    //   BranchNode: conditionExpr, trueBranch, falseBranch
    //   LiteralNode: value (union of all blueprint types)
};
```

### 阶段 2: 验证器 (Validator)

**输入**：AST。

**输出**：带类型标注的 AST + 错误/警告列表。

```
验证规则:
  1. 类型兼容性 — 每个数据连接的源类型必须可转换为目标类型。
     有向图着色算法：从已知类型（字面量、变量声明）向外推导，填入推断类型。
     不兼容 → ERROR: "Type mismatch: float3 cannot connect to int pin"
  
  2. 缺失连接检测 — 
     - 必须连接的执行引脚（如 Branch 的 True/False）不可悬空。
     - 必须连接的数据引脚（如 Add 的两个输入）不可悬空。
     - 可选引脚（如 Print 的 Duration）允许悬空（使用默认值）。
     - 悬空必需引脚 → ERROR: "Required pin 'A' on Add node is not connected"
  
  3. 循环检测 —
     在控制流图上运行 Tarjan 强连通分量算法。
     不允许的循环：纯执行引脚的无限循环（如 A→B→A 无延迟）。
     允许的循环：ForLoop/WhileLoop 节点创建的循环（有明确的迭代次数/退出条件）。
     - 非法循环 → ERROR: "Cycle detected in execution flow (node 3 → node 7 → node 3)"
  
  4. 变量作用域 — 变量在定义前使用 → ERROR。
     蓝图变量是蓝图级别的全局，局部变量仅在当前事件图/函数中可见。
  
  5. 接口一致性 — 若蓝图声明实现了某接口，必须实现接口的所有函数。
     - 缺少实现 → ERROR: "Blueprint claims to implement 'IDamageable' but missing 'OnTakeDamage'"
```

**验证成功则返回 TypeCheckedAst**，包含每个表达式的推断类型。后续阶段不需要再做类型检查。

### 阶段 3: 优化器 (Optimizer)

**输入**：TypeCheckedAst。

**输出**：优化后的 AST。

```
优化 Passes (按顺序执行):

  Pass 1: 常量折叠 (Constant Folding)
    在编译期计算所有操作数为常量的表达式。
    例: Add(3, Mul(2, 5)) → Add(3, 10) → 13
    常量表项: 将结果放入常量表，运行时仅一条 PUSH_CONST。
    
  Pass 2: 常量传播 (Constant Propagation)
    将已知常量值替换变量引用（当变量在当前事件图内未被修改时）。
    例: Speed = 100; 后续所有 Get(Speed) → PUSH_CONST 100。
    
  Pass 3: 死代码消除 (Dead Code Elimination, DCE)
    从事件节点出发，标记所有可达的 AST 节点。
    不可达节点（未连接执行引脚或条件永远为 false 的分支）从 AST 中移除。
    对于事件节点：无监听者的事件 → 整个事件图标记为 dead，编译器发出 warning。
    
  Pass 4: 死分支消除 (Dead Branch Elimination)
    若 Branch 的条件是编译期常量：
    - 恒为 true → 移除 false 分支和相关节点。
    - 恒为 false → 移除 true 分支和相关节点。
    
  Pass 5: 公共子表达式消除 (Common Subexpression Elimination, CSE)
    检测相同操作数的重复计算：
    例: 图中两处计算 Length(velocity)，且 velocity 在中间未被修改。
    → 计算一次，结果复用（存入临时局部变量）。
    
  Pass 6: 不可达代码检测 (Unreachable Code)
    检测执行流中永不可达的节点：
    - 位于 RET/HALT 之后的节点
    - Sequence 节点中无执行连接引用的尾随节点
    → WARNING: "Unreachable code detected at node N"
    (仅警告，不自动删除——可能是用户编辑中途的临时状态)
    
  Pass 7: 尾部调用优化 (Tail Call Optimization)
    若函数的最后一个操作是调用另一函数且返回值直接返回：
    将 CALL + RET → JMP（复用当前栈帧），减少 VM 栈帧深度。
```

**优化器是增量式的**：每次编辑后，仅重新优化受影响的子图。使用 dirty flag 传播机制，标记被修改节点及其下游依赖。

### 阶段 4: 代码生成器 (Code Generator)

**输入**：优化后的 AST。

**输出**：字节码指令流 + 常量表 + 符号表。

```
代码生成流程:
  1. 常量表构建 — 遍历 AST 收集所有 LiteralNode 和常量折叠结果。
     去重：相同的常量值共享一个常量表索引（字符串/结构体比较值，数值比较值）。
     
  2. 变量索引分配 — 
     - 蓝图变量: var_idx 0..N-1（按声明顺序，保证跨编译稳定）。
     - 局部变量: local_idx 0..M-1（按作用域首次使用顺序）。
     
  3. 原生函数索引 — 确定所有 CALL_NATIVE 的 native_idx。
     原生函数表在引擎初始化时注册，跨蓝图共享（见"原生函数绑定"章节）。
     
  4. 拓扑序指令生成 — 按 CFG 的执行顺序遍历 AST，每个 AST 节点调用对应的 emit 函数。
  
  5. 跳转目标回填 — 首次遍历时 JMP/JMP_IF 的目标未知，先占位。
     二次遍历回填正确的相对偏移。根据优化标志决定是否使用短跳转 (i8 vs i16)。
```

**emit 策略示例**：

- `LiteralNode(42)` → `PUSH_CONST const_idx`
- `VarGetNode("Health")` → `PUSH_VAR var_idx`
- `BinaryOpNode(ADD, left, right)` → `emit(left)`, `emit(right)`, `ADD`
- `CallNode("Print", args)` → `for a in args: emit(a)`, `CALL_NATIVE native_idx`

### 阶段 5: 链接器 (Linker)

**输入**：多个蓝图的字节码产物 + 未解析符号列表。

**输出**：可加载的完整 Blueprint 资源。

```
链接任务:
  1. 跨蓝图引用解析 —
     蓝图 A 调用蓝图 B 的函数 F。
     编译 A 时，B 可能尚未编译或已变更。
     链接器将 A 的 "待解析 CALL func@B.F" 替换为 B 的最终 func_idx。
     
  2. 接口虚拟表构建 —
     收集实现同一接口的所有蓝图，构建接口方法分发表 (vtable)。
     运行时 CALL_INTERFACE 通过 vtable 查找实际实现。
     
  3. 事件分发器注册 —
     静态绑定的事件分发器（编译期绑定的 Dispatcher→Event 连接）
     在链接时注册到全局 Dispatcher 映射表。
     
  4. 父蓝图继承解析 —
     Actor Blueprint 继承父蓝图时，链接器合并父蓝图的变量/函数/事件图。
     子蓝图可 override 父蓝图的函数和事件处理。
```

**增量链接**：当单个蓝图重新编译后，仅更新引用它的蓝图中的符号重定位（而非全量重新链接所有蓝图）。通过依赖图 (Dependency Graph) 追踪哪些蓝图需要重新链接。

---

## Blueprint Native Function Binding（原生函数绑定）

将 C++ 函数暴露给蓝图，使蓝图节点可以调用引擎的底层功能。

### 绑定机制

采用类似 Unreal `UFUNCTION()` 的宏标注方式，在编译期反射元数据：

```cpp
// C++ 侧：在引擎模块中定义可被蓝图调用的函数
class UMathLibrary {
public:
    DUCT_BLUEPRINT_FUNCTION()
    DUCT_BLUEPRINT_PURE()                    // 纯函数：无副作用，可在数据流中求值
    static float Distance(float3 a, float3 b) {
        return math::Length(a - b);
    }

    DUCT_BLUEPRINT_FUNCTION()
    DUCT_BLUEPRINT_IMPURE()                  // 非纯函数：有副作用，必须在执行流中调用
    static void PrintString(const std::string& msg, float duration = 2.0f) {
        log::Screen(msg, duration);
    }
};
```

### 注册流程

引擎启动时，所有标注了 `DUCT_BLUEPRINT_FUNCTION()` 的类/函数被自动注册到全局 `NativeFunctionRegistry`：

```
引擎初始化:
  1. 静态初始化段（C++ static init）收集所有 DUCT_BLUEPRINT_FUNCTION 元数据。
  2. NativeFunctionRegistry::Register(className, funcName, signature, fnPointer)
  3. 生成函数签名描述符（参数类型列表、返回值类型）。
  4. 蓝图编辑器加载时读取 Registry，填充节点面板中的可用函数列表。
```

### 参数编组 (Parameter Marshaling)

原生函数调用时的参数传递流程：

```
蓝图 VM 栈                     C++ 调用帧
┌────────────┐               ┌─────────────────┐
│ arg3: float │ ──unbox────→ │ float a = 3.14  │
│ arg2: int   │ ──unbox────→ │ int b = 42      │
│ arg1: string│ ──unbox────→ │ string c = "hi" │
│ arg0: Entity│ ──unbox────→ │ Entity e = ...  │
└────────────┘               └─────────────────┘
                                    │
                    ┌───────────────┘
                    ▼
              native_fn(a, b, c, e)  // 直接 C++ 调用
                    │
                    ▼
              ┌──────────┐
              │ ret: bool│ ──box──→ stack.push(ret)
              └──────────┘
```

**编组器 (Marshaller)** 是模板化的，编译器对每种类型组合生成特化版本：

- **基础类型 (int, float, bool)**：直接 `static_cast` + 值拷贝。零额外开销。
- **字符串**：`std::string_view` 指向常量表或栈中的字符串数据。避免复制。
- **Entity**：传递 `EntityHandle` (64-bit ID)，VM 不持有引用计数。
- **float3/float4**：直接 `memcpy` 到栈上的对齐内存。
- **容器 (Array, Map)**：传递引用 (`Array&`)，C++ 函数操作 VM 堆上的容器数据。
- **Struct**：按值传递，编组器遍历结构体字段逐字段编组。

### 异步 / 计时器节点

对于需要跨越帧执行的函数（如 Delay），绑定为异步节点：

```cpp
DUCT_BLUEPRINT_ASYNC_NODE()
static void Delay(UBlueprintContext* ctx, float seconds) {
    // 标记当前上下文为挂起状态
    ctx->Yield();
    // 注册定时器回调
    TimerManager::Get().AddTimer(seconds, [ctx]() {
        ctx->Resume();  // 定时器到期后恢复执行
    });
}
```

异步节点约定：
- 第一个参数必须是 `UBlueprintContext*`（由 VM 自动传入）。
- 调用 `ctx->Yield()` 挂起执行流，VM 保存当前 IP + 栈状态。
- 异步操作完成后调用 `ctx->Resume()` 将上下文重新入队到 VM 执行队列。

支持的异步模式：
| 节点 | 异步类型 | 完成机制 |
|------|----------|----------|
| `Delay` | 定时器 | TimerManager 回调 |
| `Async Load Asset` | I/O | 资源加载完成回调 |
| `Http Request` | 网络 | HTTP 响应回调 |
| `Play Animation` | 动画 | 动画结束通知 |
| `Wait Until` | 条件轮询 | 每帧检查条件 |

### 线程安全

蓝图 VM 运行在**主线程**（游戏线程）。所有原生函数调用在 VM 的 `CALL_NATIVE` 指令执行时同步发生，因此大部分原生函数天然线程安全——它们运行在主线程上。

对于需要在工作线程执行的函数（如资产加载）：

```
[Async Load Asset "BigTexture"]
  │
  ├─ 主线程: VM 调用原生函数，函数将实际 I/O 任务提交到 TaskSystem
  ├─ 主线程: 执行 YIELD，VM 挂起当前蓝图实例
  ├─ 工作线程: TaskSystem 执行 I/O，完成后将回调入队到主线程
  └─ 主线程: 回调触发 ctx->Resume()，VM 从 YIELD 后继续执行
```

**编组器线程安全性**：Marshaller 在主线程上执行参数编组（box/unbox），因此无需并发保护。容器引用传递给工作线程时需额外标注 `DUCT_BLUEPRINT_THREAD_SAFE`，编组器会对容器做深拷贝而非引用传递。

---

## 宏与折叠图系统 (Macro & Collapsed Graph)

### 宏 (Macro)

宏是**编译期内联展开**的可复用节点组。每次在图中放置宏实例时，编译器将宏的内容从头复制到放置点，类似 C 的 `#define`。

```
定义 Macro "ClampWithLog":
  输入执行 ─→ [Clamp Value] ─→ [Branch: value != original?]
                                   ├─ True → [Log "Value clamped"] → 输出执行
                                   └─ False → 输出执行

使用:
  [Get Speed] ──(float)──→ [ClampWithLog] ──(float)──→ [Set Speed]
```

**宏编译行为**：
1. 编译器在宏定义处验证宏的内部结构（类型检查、循环检测）。
2. 宏实例化时，编译器将宏节点图拷贝到调用点，**替换参数引脚为调用方连接的实际值/表达式**。
3. 编译优化器在实例化后的完整图上运行常量折叠和死代码消除，因此：
   - 若宏的 Branch 条件在特定实例中恒为常量 → 死分支被消除。
   - 宏内部未使用的输出不会产生任何运行时开销（DCE）。

**宏 vs 函数**：

| 特性 | 宏 (Macro) | 函数 (Function) |
|------|-----------|----------------|
| 展开方式 | 编译期内联 | 运行时 CALL/RET |
| 参数传递 | 编译期替换（零开销） | 运行时压栈/弹栈 |
| 延迟节点 | 允许（用 Delay 等） | 不允许（函数必须同步返回） |
| 多输出执行引脚 | 支持（如 ForEachLoop 的 LoopBody/Completed） | 仅一个返回点 |
| 栈帧 | 不增加栈帧 | 每次调用增加一层栈帧 |
| 代码膨胀 | 每次实例化复制一份（增大字节码） | 一份代码多调用点共享 |

**使用建议**：
- 包含延迟/异步操作的复杂控制在流程 → **宏**。
- 纯计算/无副作用逻辑 → **函数**。
- 重复使用 3+ 次的小型操作 → **宏**（内联后 DCE 消除冗余）。

### 折叠图 (Collapsed Graph)

折叠图是**纯编辑器 UI 概念**，对运行时零影响。它将一组节点在编辑器中视觉上"折叠"为一个复合节点，内部结构被隐藏。

```
未折叠:
  [Get Health] → [Add 10] → [Set Health]

折叠后:
  [Restore Health]
```

**关键特性**：
- 编译器不感知折叠图——展开为原始节点后再编译。
- 折叠图仅在 `.blueprint` 资源的编辑器元数据中记录（折叠/展开状态、位置偏移）。
- 不同蓝图实例中的同一宏可以有不同的折叠状态——折叠是"个人视图偏好"。
- 可以有嵌套折叠图（折叠图内包含折叠图）。

**何时用宏 vs 折叠图**：

| 场景 | 使用 |
|------|------|
| 需要在多个蓝图中复用 | 宏 (Macro) |
| 仅当前蓝图内视觉整理 | 折叠图 (Collapsed Graph) |
| 其他团队成员需要调用 | 宏或函数 |
| 个人工作区整理，不改变运行时行为 | 折叠图 |
| 希望编译器优化跨节点边界 | 宏（展开后优化） |

---

## Blueprint 与 Script Component

Blueprint 也是一种 `ScriptComponent` 的来源：

Blueprint 使用统一的 `ScriptComponent`（定义见 `10-scripting.md`）:

当 `scriptType = Blueprint` 时：
  - `scriptPath` 指向编译后的 Blueprint 资源
  - `blueprintHandle` 持有运行时 Blueprint 实例
  - `instanceVariables` 存储蓝图暴露变量的运行时值

统一生命周期：`OnCreate → OnUpdate → OnDestroy → OnCollisionEnter` 等。

---

## 调试

### 调试架构

```
┌─────────────────────┐         TCP (port 27015)       ┌─────────────────────┐
│   Editor (Client)    │ ◄══════════════════════════► │   Runtime (Server)   │
│                      │    Binary Protocol            │                      │
│  - 设置/清除断点      │                                │  - VM 断点检测       │
│  - 单步执行          │                                │  - 栈帧序列化        │
│  - 请求变量值         │                                │  - 变量序列化        │
│  - 执行流高亮         │                                │  - 错误/异常上报     │
└─────────────────────┘                               └─────────────────────┘
```

调试通信采用 **TCP 协议**（非共享内存），原因：
- 支持远程调试（编辑器在 PC，Runtime 在开发机/主机）。
- 跨平台一致接口（Windows/Linux 均可）。
- 断点命中时暂停 VM 线程（阻塞等待编辑器命令），TCP 的阻塞语义天然匹配。

### 通信协议

二进制帧格式（长度前缀）：

```
┌────────────┬──────────┬──────────────┐
│ Length: u32│Type: u8  │ Payload: ... │
│            │          │              │
│  4 bytes   │ 1 byte   │  variable    │
└────────────┴──────────┴──────────────┘
```

**命令类型**：

| Type | 名称 | 方向 | Payload | 说明 |
|------|------|------|---------|------|
| 0x01 | `SET_BREAKPOINT` | Ed→RT | node_id:u32, condition:str (optional) | 在节点上设置断点 |
| 0x02 | `CLEAR_BREAKPOINT` | Ed→RT | node_id:u32 | 清除断点 |
| 0x03 | `CLEAR_ALL_BREAKPOINTS` | Ed→RT | — | 清除所有断点 |
| 0x04 | `BREAKPOINT_HIT` | RT→Ed | blueprint_id:u32, node_id:u32, frame_count:u16 | 通知编辑器断点命中 |
| 0x05 | `STEP_OVER` | Ed→RT | — | 单步跳过 |
| 0x06 | `STEP_INTO` | Ed→RT | — | 单步进入（跟随函数调用） |
| 0x07 | `CONTINUE` | Ed→RT | — | 继续执行 |
| 0x08 | `GET_VARIABLES` | Ed→RT | blueprint_id:u32 | 请求所有变量值 |
| 0x09 | `VARIABLES_RESPONSE` | RT→Ed | var_count:u16, entries[] | 返回变量列表 |
| 0x0A | `GET_STACK_FRAMES` | Ed→RT | — | 请求调用栈 |
| 0x0B | `STACK_FRAMES_RESPONSE` | RT→Ed | frame_count:u16, frames[] | 返回调用栈 |
| 0x0C | `EVAL_EXPRESSION` | Ed→RT | expression:str | 在当前栈帧求值表达式 |
| 0x0D | `EVAL_RESPONSE` | RT→Ed | value:variant | 返回值 |
| 0x0E | `VM_ERROR` | RT→Ed | message:str, node_id:u32 | VM 运行时错误 |
| 0x0F | `SET_WATCH` | Ed→RT | var_name:str, blueprint_id:u32 | 添加变量监视 |
| 0x10 | `WATCH_UPDATE` | RT→Ed | var_name:str, value:variant | 监视变量值变更推送 |
| 0x11 | `HEARTBEAT` | Both | — | 保活心跳（每秒） |

### 断点模型

```
断点属性:
  - node_id: 目标节点唯一标识
  - enabled: 是否启用（可暂时禁用而不删除）
  - hit_count: 累计命中次数（运行时统计）
  - condition: 条件表达式（可选，如 Health < 10）
  - hit_count_threshold: 第 N 次命中时才暂停（可选）
  - log_only: 仅日志输出，不暂停（可选，用于追踪）
```

**条件断点实现**：当 VM 执行到 `BREAKPOINT` 指令时：
1. 检查该断点是否有条件表达式。
2. 若有条件，在 VM 栈上求值表达式（使用 `EVAL_EXPRESSION` 路径的迷你编译器）。
3. 若条件为 false，继续执行（不阻塞，不通知编辑器）。
4. 若条件为 true（或无条件的断点），VM 线程阻塞，发送 `BREAKPOINT_HIT` 给编辑器，等待下一步命令。

### 栈帧检查 (Stack Frame Inspection)

```
栈帧结构:
  Frame {
    frame_index: u16         // 0 = 当前帧，1 = 调用者，...
    blueprint_name: string   // 所属蓝图名称
    function_name: string    // 函数/事件名称
    node_id: u32             // 当前执行到的节点
    ip: u32                  // 字节码指令指针
    locals: []               // 局部变量列表 (name: string, value: variant)
  }
```

调用栈从当前执行点向上回溯到事件入口。`GET_STACK_FRAMES` 返回完整调用链，编辑器在调用栈面板中显示。

### 变量监视 (Variable Watch)

- **静态监视**：用户在编辑器 Watch 面板中输入变量名，编辑器发送 `SET_WATCH` 注册。
- **动态更新**：每当 VM 执行 `POP_VAR`（写入变量）时，检查是否有匹配的监视项，若有则通过 `WATCH_UPDATE` 推送新值。
- **表达式监视**：不仅限于单个变量名，用户可输入表达式（如 `Health / MaxHealth * 100`），编辑器每帧通过 `EVAL_EXPRESSION` 求值（仅当 VM 暂停时允许——运行时不支持实时求值，影响性能）。

### 执行流高亮

当 VM 暂停在断点时，编辑器通过 `node_id` 定位到图中对应节点，将输入/输出执行引脚高亮为黄色（当前执行位置）和绿色（已执行路径）。此前已执行的节点路径由 VM 在执行时累积的 `trace_log` 提供（仅 Debug 模式下启用追踪）。

| 功能 | 说明 |
|------|------|
| 断点 | 在节点上设置断点，执行暂停 |
| 单步执行 | Step Over / Step Into |
| 变量监视 | 实时查看当前变量值 |
| 执行流高亮 | 当前执行的连线高亮显示 |
| 调用堆栈 | 显示当前事件→函数→宏的调用链 |

**实现**：VM 在 Debug 模式下以单步模式运行，通过编辑器通信协议（TCP）与编辑器同步。

---

## Blueprint Diff & Merge（蓝图差异对比与合并）

版本控制系统中的蓝图资源（JSON/二进制）难以在纯文本层面进行 diff。蓝图 diff 工具提供**节点图可视化对比**。

### 视觉差异

```
┌─────────────────────────┐    ┌─────────────────────────┐
│  Version A (local)       │    │  Version B (remote)      │
│                          │    │                          │
│  [BeginPlay]→[Print "A"] │    │  [BeginPlay]→[Print "B"] │
│       ↓                  │    │       ↓                  │
│  [Set Health=100]        │    │  [Set Health=100]        │
│       ↓                  │    │       ↓                  │
│  [Delay 1s]              │    │  [Set Speed=200]  ← Added│
└─────────────────────────┘    └─────────────────────────┘
```

**视觉语言**：
- **绿色节点/连线**：新增（仅存在于 version B）。
- **红色节点/连线**：删除（仅存在于 version A）。
- **黄色节点/连线**：修改（参数变更、类型变更）。
- **白色节点/连线**：未变更。

### 逐元素比较算法

```
Diff 算法 (分层比较):
  1. 变量比较 —
     按名称匹配变量。
     检测: 新增变量、删除变量、类型变更、默认值变更、属性变更(exposed/editable/category)。
     
  2. 节点比较 —
     按 node_id 匹配（node_id 跨版本稳定，保存在 .blueprint 文件中）。
     检测: 新增节点、删除节点、节点类型变更、节点参数/属性变更。
     对于无 node_id 匹配的节点（如重构后），使用启发式匹配：
     - 同类型 + 相同连接拓扑 → 高置信度匹配。
     - 同类型 + 相似位置（编辑器坐标） → 中置信度匹配。
     - 无匹配 → 标记为删除+新增配对（手动确认）。
     
  3. 连接比较 —
     按 (source_node, source_pin) → (target_node, target_pin) 匹配。
     检测: 新增连接、删除连接、引脚重连。
```

### 合并冲突解决

当本地和远程都修改了同一蓝图时，可能出现三种冲突：

| 冲突类型 | 示例 | 解决方式 |
|----------|------|----------|
| 同节点修改 | 两人修改同一节点的不同属性 | 字段级合并（若修改不同字段则自动合并） |
| 同连接重连 | 两人将同一输出引脚连到不同目标 | 手动选择保留哪个，或保留两者（添加 Sequence 节点） |
| 结构冲突 | A 删除节点，B 为同一节点添加连接 | 用户决策：保留节点+B的连接，或删除节点并警告 B |

**合并 UI**：
- 并排显示三个面板：Base（共同祖先）、Local、Remote。
- 冲突项在顶部列表中列出，点击跳转到对应节点。
- 每个冲突项提供"Accept Local"/"Accept Remote"/"Edit Manually"按钮。
- 手动编辑模式下，用户可在合并面板中直接修改节点图。

### 版本控制集成

蓝图文件存储为**人类可读的文本格式**（JSON/YAML），便于纯文本 diff 作为兜底方案：

```
.blueprint 文件结构 (JSON):
{
  "format_version": 1,
  "blueprint_type": "ActorBlueprint",
  "blueprint_name": "Enemy",
  "parent": null,
  "variables": [...],
  "nodes": [
    {
      "id": 1,
      "type": "Event_BeginPlay",
      "position": {"x": 0, "y": 0},
      "pins": [...]
    },
    ...
  ],
  "connections": [
    {"from_node": 1, "from_pin": "exec_out", "to_node": 5, "to_pin": "exec_in"},
    ...
  ],
  "editor_meta": {
    "collapsed_graphs": [...],
    "comments": [...],
    "zoom": 1.0,
    "pan": {"x": 0, "y": 0}
  }
}
```

Git 集成：除内置可视化 diff 工具外，可配置 `.gitattributes` 使用蓝图感知的 merge driver：

```
# .gitattributes
*.blueprint merge=blueprint-merge
```

`blueprint-merge` 驱动调用引擎的命令行蓝图 diff 工具，在无冲突时自动合并（基于 node_id 的稳定匹配），有冲突时生成冲突标记供用户在编辑器内手动解决。

---

## Blueprint 性能分析 (Performance Profiling)

蓝图 VM 内置性能分析支持，帮助定位游戏逻辑瓶颈。

### 指令执行计数

每个蓝图实例维护一个**执行计数器表**：

```
Per-Blueprint Instance Profiling Data:
  - total_instructions_executed: 本帧总指令数
  - per_event_instructions: map<event_name, count>
  - per_node_executions: map<node_id, count>  // 每个节点的 TRACE 指令计数
  - per_native_call: map<native_idx, count_and_time>
  - yield_count: 挂起次数
  - max_stack_depth: 本帧最大栈深度
```

`TRACE` 指令（操作码 0xF2）在 Debug/Development 构建中插桩到每个蓝图节点的字节码前。Release 构建中 TRACE 指令被编译为 NOP（或完全移除）。

### 调用频率热力图 (Heatmap)

在蓝图编辑器中，节点图上叠加性能热力图：

```
颜色编码:
  🔴 红色 (Hot):    > 1000 次/帧 或 > 100us/帧
  🟠 橙色 (Warm):    100-1000 次/帧
  🟡 黄色 (Cool):      10-100 次/帧
  ⚪ 白色 (Cold):      < 10 次/帧
  ⬛ 灰色 (Never):      0 次/帧 (未执行)
```

**叠加模式切换**：
- **频率视图**：按节点执行次数着色（高频率 = 热色）。
- **耗时视图**：按节点累计执行耗时着色（高耗时 = 热色）。耗时 = TRACE 指令对之间的 wall-clock 时间（通过 `std::chrono` 在每对 TRACE 间测量）。
- **混合视图**：频率 x 单次耗时 = 总开销，按总开销着色。

### 每个事件图的耗时

性能分析面板提供事件图级别的时间分解：

```
Event Graph Performance (当前帧):
┌─────────────────────────────────────────────────────────┐
│ Event Graph              │ Calls │ Total Time │ % Frame │
├─────────────────────────────────────────────────────────┤
│ BeginPlay (Enemy_1)       │     1 │    145 us  │   0.9%  │
│ Tick (Enemy_* x 43)       │    43 │    820 us  │   5.1%  │
│ OnDamage (Enemy_7)        │     2 │     45 us  │   0.3%  │
│ Tick (UI_HealthBar)       │     1 │     12 us  │   0.1%  │
│ Tick (UI_Minimap)         │     1 │     95 us  │   0.6%  │
│ OnInputAction "Jump"      │     1 │      8 us  │   0.0%  │
├─────────────────────────────────────────────────────────┤
│ Total Blueprint           │     - │   1125 us  │   7.0%  │
│ Frame Budget (16.6ms)     │     - │          - │ 100.0%  │
└─────────────────────────────────────────────────────────┘
```

### 查找瓶颈的方法论

1. **全局帧分析** — 先用 Tracy profiler 确定蓝图的总体 CPU 占比。若蓝图总耗时 < 10% 帧预算，继续在 C++/Physics/渲染中寻找瓶颈。
2. **热力图筛选** — 在编辑器中对可疑蓝图开启热力图，查看哪些节点是 Hot（红色）。
3. **事件图时间分解** — 找到哪类事件的 Tick/事件处理器占比最高。高 Tick 开销通常意味着需要降低 Tick 频率或用事件驱动替代轮询。
4. **原生函数耗时** — `per_native_call` 统计揭示哪些 C++ 函数被高频或高开销调用。考虑将该逻辑移入 C++ 或 System 层。
5. **YIELD 分析** — 高 `yield_count` 可能表明过多的小延迟或条件等待，考虑合并条件或使用 Timer 替代逐帧检查。
6. **优化策略**：
   - 将热点蓝图函数标记为 Nativization 候选（后续蓝图转 C++ 功能）。
   - 将热点逻辑迁移到 Lua（LuaJIT 解释更快）或 C++ System。
   - 减少 Tick 频率（将 `Tick` 改为 `Timer(0.5s)`）。
   - 在蓝图中使用 Collapsed Graph 组织节点后，对热点区域手动重组节点执行顺序以减少分支。

### 性能数据序列化

分析数据可通过 `SAVE_PROFILE_DATA` CVar 导出为 Chrome Tracing JSON 格式，在 `chrome://tracing` 中可视化：

```bash
duct_runtime.exe +exec "CVar.Set profiling.save true"
# 生成 blueprint_profile_trace.json，可拖入 chrome://tracing
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| VM 字节码执行 | 比纯解释节点图快，编译期可检测错误 |
| 与 Lua 平行 | 用户可选，不强制二选一 |
| 节点图 UI 与 Material Editor 共享框架 | 减少重复开发（都是节点图编辑器） |
| ECS 节点封装 ECS API | 蓝图不直接操作内存，安全 |
| 蓝图编译为资源 | 可版本管理、可热重载、可分发 |
| 栈式 VM 而非寄存器式 | 编译简单、调试友好、指令紧凑；蓝图不追求极致性能 |
| JSON 格式存储 .blueprint | 人类可读、Git 友好、可做纯文本 diff 兜底 |
| 编译管线五阶段分离 | 每阶段独立测试、增量编译仅重跑受影响的阶段 |
| TCP 调试协议 | 支持远程调试、跨平台一致、阻塞语义天然匹配断点暂停 |
| 宏编译期内联 | 允许宏内包含延迟/异步节点，零调用开销 |

## 后续扩展

- **Blueprint 转 C++ (Nativization)**：编译时蓝图转 C++ 代码，提升性能
- **蓝图 Diff/Merge**：可视化差异对比
- **网络复制图**：蓝图中标记变量为 Replicated，自动网络同步
- **蓝图单元测试框架**：在编辑器内编写和运行蓝图行为测试，不依赖完整游戏运行
- **蓝图版本迁移**：引擎升级时自动迁移旧版蓝图节点和 API 调用

---

## 被依赖

- `11-editor.md` — Blueprint Editor 面板由编辑器框架承载
- `22-sequencer.md` — Sequencer 触发蓝图事件（Event Track 调用 Blueprint 函数）
