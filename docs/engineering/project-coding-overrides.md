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

当前无覆盖项。

## 典型示例（按需删除）

### OVR-EXAMPLE-001: 允许临时跳过非关键路径测试（仅原型分支）

- Base Rule: 第 8 章 构建与测试门槛
- Override: 在 `feature/prototype-*` 分支上允许只执行定向测试，但必须在 PR 描述中补充未执行测试列表。
- Scope: 分支模式 `feature/prototype-*`
- Reason: 原型阶段迭代速度优先
- Risk: 回归风险上升
- Verification: 合并前必须回到完整测试门槛
