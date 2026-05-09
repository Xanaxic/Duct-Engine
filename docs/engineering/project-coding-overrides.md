# 项目级代码准则覆盖（Template）

更新时间：2026-04-26
适用范围：仅覆盖 `docs/engineering/agent-coding-guidelines.md` 中不适合本项目的差异项。

## 使用原则

1. 只写差异，不复制 Base 全文。
2. 未在本文档声明的规则，默认沿用 Base。
3. 冲突时遵循优先级：用户要求 > 工作区 AI 入口（`.github/copilot-instructions.md`）> 本覆盖文档 > Base。
4. 所有覆盖项必须写明原因与生效范围。

## 覆盖项格式

每条覆盖使用如下结构：

### OVR-001: 覆盖标题

- Base Rule: 引用 Base 的章节或规则编号
- Override: 新规则内容
- Scope: 生效目录/模块/文件模式
- Reason: 为什么需要覆盖
- Risk: 潜在风险
- Verification: 如何验证该覆盖生效且不破坏质量

## 覆盖清单

### OVR-001: 成员布局与标志位意识

- Base Rule: 第 4.1 章 C++ 可维护性习惯；第 4.2 章 C++20 写法取舍
- Override: 新增或修改布局敏感类型时，应留意成员顺序、对齐填充和多个独立布尔状态带来的空间浪费；可在不损害语义清晰度的前提下，将大对齐成员优先放置，或把多个可组合标志合并为类型安全 flags。互斥生命周期状态仍应使用窄底层类型的 `enum class`，不要为了压缩空间表达出无效组合。
- Scope: `engine/**/*.h`、`engine/**/*.cpp` 中的组件、资源元数据、RHI/GPU 描述、序列化布局、热路径批量数据结构
- Reason: 引擎代码中存在 ECS 组件、渲染命令、资源描述等高频或批量存储类型；保持布局意识可减少无意 padding 和缓存浪费。
- Risk: 过度追求紧凑布局可能破坏字段语义顺序、designated initializer 可读性、序列化/反射/GPU/外部 ABI 兼容性。
- Verification: 对有协议含义的布局使用 `static_assert(sizeof/alignof/offsetof)` 或对应序列化/GPU 测试锁定；普通类型以代码评审确认语义清晰、未引入无效状态组合。

## 典型示例（按需删除）

### OVR-EXAMPLE-001: 允许临时跳过非关键路径测试（仅原型分支）

- Base Rule: 第 8 章 构建与测试门槛
- Override: 在 `feature/prototype-*` 分支上允许只执行定向测试，但必须在 PR 描述中补充未执行测试列表。
- Scope: 分支模式 `feature/prototype-*`
- Reason: 原型阶段迭代速度优先
- Risk: 回归风险上升
- Verification: 合并前必须回到完整测试门槛
