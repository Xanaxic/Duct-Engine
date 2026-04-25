# L10b: Visual Scripting (Blueprint)

## 职责

提供基于节点图的可视化脚本系统，允许设计师在不写 C++/Lua 代码的情况下创建游戏逻辑。类比 Unreal Blueprint——通过连线图定义事件、函数、变量和流程控制。

**定位**：蓝图是**Lua 脚本的图形化替代**，不是 Lua 的替代品。用户可根据偏好选择 Lua 或 Blueprint，也可混合使用。

## 依赖

- `04-ecs.md` — 蓝图通过 ECS API 操作 Entity/Component
- `10-scripting.md` — 蓝图层与 Lua 脚本并列，共享 ECS 绑定
- `14-serialization.md` — 蓝图序列化（节点图→资源文件）
- `11-editor.md` — Blueprint Editor 面板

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

### 指令格式

```
Bytecode (简化):
  PUSH_CONST 5                   // 压入常量 5
  GET_VAR "Health"               // 读取变量 Health
  ADD                            // 弹两个，压入结果
  SET_VAR "Health"               // 写入变量
  CALL_NATIVE "Print"            // 调用原生函数
```

### 运行时

```
VM 执行循环:
  while (ip < instructions.size) {
    opcode = instructions[ip++];
    switch (opcode) {
      case PUSH_CONST: stack.push(constants[read<uint32>()]); break;
      case ADD: b = stack.pop(); a = stack.pop(); stack.push(a + b); break;
      case CALL_NATIVE: nativeFunctions[read<uint32>()](stack); break;
      ...
    }
  }
```

**性能目标**：蓝图 VM 解释执行，不追求极致性能（热路径用 C++/Lua）。对 90% 的游戏逻辑足够。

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

| 功能 | 说明 |
|------|------|
| 断点 | 在节点上设置断点，执行暂停 |
| 单步执行 | Step Over / Step Into |
| 变量监视 | 实时查看当前变量值 |
| 执行流高亮 | 当前执行的连线高亮显示 |
| 调用堆栈 | 显示当前事件→函数→宏的调用链 |

**实现**：VM 在 Debug 模式下以单步模式运行，通过编辑器通信协议（TCP）与编辑器同步。

---

## 设计决策

| 决策 | 理由 |
|------|------|
| VM 字节码执行 | 比纯解释节点图快，编译期可检测错误 |
| 与 Lua 平行 | 用户可选，不强制二选一 |
| 节点图 UI 与 Material Editor 共享框架 | 减少重复开发（都是节点图编辑器） |
| ECS 节点封装 ECS API | 蓝图不直接操作内存，安全 |
| 蓝图编译为资源 | 可版本管理、可热重载、可分发 |

---

## 后续扩展

- **Blueprint 转 C++ (Nativization)**：编译时蓝图转 C++ 代码，提升性能
- **蓝图 Diff/Merge**：可视化差异对比
- **网络复制图**：蓝图中标记变量为 Replicated，自动网络同步

---

## 被依赖

- `10-scripting.md` — Blueprint 扩展 ScriptComponent 的类型系统（统一定义见 `10-scripting.md`），ScriptComponent 统一调度 Lua/Blueprint
- `11-editor.md` — Blueprint Editor 面板
- `04-ecs.md` — 蓝图操作 ECS
- `22-sequencer.md` — Sequencer 触发蓝图事件
