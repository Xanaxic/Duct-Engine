# Agent 代码准则（Base）

更新时间：2026-05-13
适用范围：本仓库内所有由 Agent 生成、修改、重构、测试的代码与文档。

## 1. 目标

建立可复用、可扩展、可审计的统一编码规则，确保不同 Agent、不同阶段、不同模块输出风格一致，降低维护成本。

## 2. 规则优先级

当规则冲突时，按以下顺序决策：

1. 用户当次明确要求
2. 工作区 AI 入口：`AGENTS.md`（仓库根，IDE 中立，全助手通用唯一真身）
3. 本文档（`docs/engineering/agent-coding-guidelines.md`）
4. 对应架构文档（`docs/architecture/`）
5. 通用语言/工具默认规范

## 3. 开始编码前（必须）

1. 先定位并阅读对应模块架构文档，再写代码。
2. 明确任务边界：本次只改解决问题所需的最小文件集合。
3. 先确认依赖方向合法（上层依赖下层，不可反向）。
4. 对外部可见行为变更，先定义验收标准（至少包含构建/测试通过标准）。

## 4. 代码风格与命名（强约束）

1. 语言标准：C++20。
2. 命名空间：`duct::<module>`。
3. 类型与函数：PascalCase；数学基础类型例外，沿用 shader/GLM 风格的小写维度名（如 `float3`、`float4x4`）。
4. 私有/受保护 class 状态：camelCase + 尾随下划线（如 `entityId_`）。公开纯数据字段（`*Desc`、config、event、component/resource 数据结构）使用 camelCase，不加尾随下划线。
5. 常量：`kPascalCase`。
6. 文件名：`snake_case.h/.cpp`。
7. 格式化基线：遵循仓库 `.clang-format`（4 空格缩进，列宽 100，左对齐指针）。
8. Public 头文件必须自包含，不依赖隐式 include。
9. Internal/private 头文件也应尽量能被 clangd 独立解析；定义嵌套类型（如 `Outer::Impl`）时，必须显式 include 声明 `Outer` 的头文件，而不是依赖 `.cpp` 的 include 顺序。

### 4.1 C++ 可维护性习惯（强约束）

1. 成员变量必须在声明处给默认值，或在所有构造函数的初始化列表中初始化；禁止让基础类型、指针、句柄、枚举等成员进入未定义初始状态。
2. 局部变量必须尽量靠近首次使用处声明，并在声明时初始化；禁止沿用“函数顶部集中声明变量”的旧 C 风格。
3. 默认优先使用栈对象和值语义；只有确实需要动态生命周期、可选所有权或多态所有权时才放到堆上。
4. 禁止日常代码使用裸 `new` / `delete` 管理对象生命周期；需要独占所有权时优先 `std::unique_ptr`，需要共享所有权时必须说明共享原因并使用 `std::shared_ptr`。
5. API 设计必须让正确用法简单、错误用法困难：必需对象用引用，允许缺失才用指针，并在入口处显式处理 `nullptr`。
6. 不修改输入的参数使用 `const` 引用或值传递；能标记为 `const` 的成员函数应标记为 `const`。
7. 资源生命周期必须使用 RAII 表达；文件句柄、GPU/SDL/Vulkan 句柄、临时分配等资源不得依赖调用者手动按顺序释放。
8. 避免返回或保存悬空引用、悬空指针、临时对象视图；跨作用域持有数据时必须明确所有权或借用生命周期。
9. 优先使用强类型表达约束：`enum class`、专用 handle/ID 类型、`std::span`、`std::optional`、`Result<T>` 等，避免用裸整数、裸指针或魔法值编码语义。
10. 缩小作用域和可变状态：能放在 `if`/循环初始化语句里的变量不要提升到外层；能用不可变临时值表达的逻辑不要复用同一个可变变量。

### 4.2 C++20 写法取舍（强约束）

本节规则在**落笔时**就要遵守，不假设本地或 CI 会运行 `clang-tidy`、也不假设后续有人按诊断逐条“修风格”。**不得以“稍后再跑静态分析”为由**省略本节。有冲突时优先顺序：**安全与 ABI 正确性** → **可读性** → **性能** → **本次 diff 范围与可验证性**（与 §7 一致）。`clang-tidy` 在仓库中用于合并前**复核与一致性**，不能代替你对上述取舍的判断。

- **新写代码**：默认按下列条款执行。
- **修改已有代码**：只动与任务直接相关的区域；禁止借题全文件/全仓库“现代化”（与条 1、10 同旨）。

1. 禁止为了迎合工具或统一风格而做全仓库迁移；同一次变更只处理与任务相关、收益明确、可验证的代码。
2. 返回类型写法以可读性为准，不追求全局 trailing return。`int main()`、简单测试函数、短小 getter、数学函数等应保留更自然的返回类型写法；只有模板依赖返回类型、复杂嵌套返回类型或局部一致性明显受益时才使用 trailing return。
3. `auto` 不应隐藏语义。显式整数宽度、浮点精度、句柄类型、ABI/API 边界类型、强制转换目标类型、测试断言中的布局类型应保持显式。
4. Designated initializer 只用于字段顺序敏感、字段较多、语义容易错位的项目自有聚合类型。不要机械改数学值类型（如 `float3{}`、`Quat{}`、矩阵/颜色公式）或 Vulkan `Vk*CreateInfo{}` 逐字段初始化模式。
5. C 数组需要区分语义：
   - 固定大小普通数据表、顶点数据、测试输入优先用 `std::array`。
   - 动态长度 owning 数组优先考虑 `std::vector`，让长度和生命周期绑定。
   - 二进制布局、外部 ABI、宏/trait 测试、运行时 arena（如 `std::unique_ptr<std::byte[]>`）不要为消警告机械改。
6. GPU/IO 字节视图优先用 `std::as_bytes(std::span{data})`，避免手写 `reinterpret_cast<const std::byte*>` + `sizeof(...)` 的双重协议。
7. 裸 `new` / `delete`、无效 `std::move`、可避免的 callback 拷贝、返回值应检查但未 `[[nodiscard]]`、路径/字符串安全判断等，属于优先处理项。
8. 公共枚举底层类型、handle/flag 类型大小可能影响 ABI、序列化、位运算或调试可读性；不得仅因工具或诊断认为“可以更小”就改小底层类型。
9. 性能写法必须和可读性、合规性一起判断。只有位于热路径、避免真实拷贝/分配/同步成本、或能由 profiling/代码结构清楚证明收益时，才为性能改写既有代码；不要把 `push_back`/`emplace_back`、`auto`/显式类型、聚合初始化等写法做成无上下文的全局替换。热路径容器优化优先检查容量预留、生命周期复用、数据布局与访问模式，再考虑单个调用形式的微调。
10. 不要为消除诊断而禁用检查、堆叠 `NOLINT`、重排无关代码。确需抑制时，必须在同一行说明该规则在此处不适用的原因。
11. 运行格式化时只格式化本次实际修改的文件；不要为了 modernization 顺手全仓库格式化。
12. 禁止为标准库或项目已有清晰 API 套一层无语义 wrapper。只有当 wrapper 明确承担项目领域约束、统一错误处理、生命周期/所有权边界、跨平台差异隔离，或消除真实重复逻辑时才允许新增；否则优先在局部直接调用标准库或已有项目 API。不要把 `std::filesystem`、容器算法、字符串处理、时间/随机数等简单调用包装成“工具函数”来制造间接层。

**本节相关改动完成前自检（Agent 宜逐项对照）：** API/ABI 与边界类型是否显式；GPU/字节访问是否优先 `std::as_bytes` + `std::span`；是否误用 `auto` 掩盖宽度或句柄语义；性能改写是否有热路径、分配/拷贝成本或 profiling 依据；本次变更是否仍限于任务范围、未借机改无关风格；若留下告警抑制，是否单行有据、而非大面积静默。

## 5. 架构与设计约束（强约束）

1. 不允许跨层反向依赖。
2. Component 保持纯数据，不放业务逻辑。
3. 模块接口先于实现，禁止“先写一堆实现再倒推接口”。
4. 新增模块时必须补齐 CMake target、目录归属与依赖声明。
5. 禁止用捷径架构替代正规引擎概念。若任务需要稳定 GUID/UID、资产数据库、场景实体持久身份、资源生命周期所有权、真实 subsystem 边界、异步/缓存/序列化契约等基础能力，必须按正规方案补齐前置能力或先写计划收口；不得为了完成当前目标，把路径 hash、运行时 handle、硬编码 ID、magic fallback、临时映射、测试专用约定包装成最终 API。
6. 如果正规方案依赖尚未存在的 GUI/Editor/Asset Database/Project System 等上层能力，Agent 必须显式指出缺口，并选择以下之一：
   - 在当前层实现一个可长期保留的最小正规基础；
   - 把任务拆成前置 foundation batch，再执行功能 batch；
   - 停止实现并提交 repo-grounded plan。
   不允许因为上层能力暂缺而把核心数据模型做成未来必然推翻的临时模型。
7. 临时桥接只能用于清晰隔离的测试、demo 或工具入口，必须命名、注释或文档标明“temporary/imported-output/test-only”语义，并不得泄漏到 public runtime contract、持久文件格式、跨模块引用或后续架构文档中。
8. 对身份系统尤其严格：运行时 handle 不能当持久 UID；路径或输出文件名 hash 不能当项目资产 GUID；imported-output ID 不能冒充 project-stable asset identity；序列化格式一旦写入持久数据，必须有明确版本、迁移或兼容策略。

## 6. 错误处理与可观测性（强约束）

1. 可失败操作统一使用 `Result<T>` / `Result<void>`。
2. 禁止用 `bool`、`nullptr`、静默失败表达错误。
3. 禁止隐藏错误根因的兜底 fallback；问题必须显式暴露并可追踪。
4. 按严重度使用统一日志级别（Fatal/Error/Warn/Info/Debug）。
5. 仅在“逻辑上必不失败”场景使用 `Unwrap()`。

## 7. 变更策略（强约束）

1. 只做必要改动，避免无关重排和大面积格式化。
2. 不修改与当前任务无关的文件。
3. 不得引入临时绕过（注释掉逻辑、魔法常量、空实现占位不标注）。
4. 不得通过禁用告警/检查来“修复”问题。

## 8. 构建与测试门槛（提交前）

至少满足：

1. 配置成功：`cmake --preset debug-vcpkg`（或当前任务指定 preset）
2. 构建成功：`cmake --build --preset debug-vcpkg`
3. 测试通过：`ctest --preset debug --output-on-failure`

Agent 在 Windows 本地执行构建/测试时，必须优先使用 `debug-msvc-vcpkg-ninja` preset。GPU
验证使用 `debug-msvc-vcpkg-ninja-gpu`；canonical `debug-gpu` test preset 绑定该 Ninja
构建树。NMake preset 已进入淘汰期，只能在两个 Ninja 路径都真实失败或 watchdog 证明停滞后
作为临时兼容 fallback，禁止作为默认或预防性选择。

预计超过 30 秒的命令必须通过 `tools/run_with_watchdog.ps1` 包裹，避免静默构建让操作者长时间等待。
该脚本会持续打印 heartbeat，超过 no-output timeout 会终止进程树并输出日志尾部。示例：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_mesh_import_core
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R duct_test_mesh_import_core
```

若任务仅影响局部模块，可先跑定向测试；最终仍需说明未执行项与原因。

## 9. 文档同步规则

以下场景必须同步文档：

1. 公共接口变化
2. 模块依赖变化
3. 构建或测试入口变化
4. 错误处理策略变化

文档优先更新目标：

1. `README.md`（使用方式变化）
2. `docs/architecture/` 对应模块文档（设计约束变化）
3. 本文档（通用编码准则变化）

## 10. 提交信息规范

默认使用 Conventional Commits：`type(scope): subject`

要求：

1. 使用英文 subject。
2. 一个提交聚焦一个变更意图。
3. 推荐类型：`feat` `fix` `refactor` `docs` `test` `build` `ci` `chore`。

## 11. Definition of Done（DoD）

任务完成前，Agent 必须逐项自检：

1. 需求是否完整覆盖，无隐含缺口
2. 代码是否满足命名、层级、错误处理约束
3. 是否有对应测试或可验证证据
4. 是否已同步必要文档
5. 是否明确列出风险、限制与后续建议（如有）

## 12. 跨项目复用建议（管理层规则）

为避免不同项目风格漂移，建议所有项目统一采用三层文件结构：

1. `AGENTS.md`：工作区 AI 入口（仓库根，IDE 中立，短规则，所有助手共用唯一真身；`CLAUDE.md`、`.cursor/rules/*` 等为指向它的转发牌）
2. `docs/engineering/agent-coding-guidelines.md`：通用基线（本文档）
3. `docs/engineering/project-coding-overrides.md`：项目差异化覆盖（可选）

模板与接入说明：

1. 覆盖模板：`docs/engineering/project-coding-overrides.md`
2. 新项目接入清单：`docs/engineering/new-project-agent-setup-checklist.md`

建议治理流程：

1. 先更新 Base，再决定是否需要项目级覆盖。
2. 覆盖文件仅写“差异项”，禁止复制 Base 全文。
3. 代码评审时按“Base + Override”双清单检查。
