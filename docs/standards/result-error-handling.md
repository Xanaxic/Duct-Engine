---
standard: result-error-handling
title: 统一 Result<T> 错误处理
severity: blocking
---

## 规则（What）

可失败操作必须返回统一的 `Result<T>` / `Result<void>` 或等价显式错误，不得用 silent fallback 隐藏失败。

## 为什么不可妥协（Why）

引擎工具链和运行时需要可诊断、可测试、可恢复的错误边界。`bool`、`nullptr` 和静默兜底会掩盖根因，让后续模块在错误状态上继续构建。

## 如何判定遵守（How to verify）

Review 可失败 API 的返回类型、错误信息、日志级别和调用方处理路径。测试应覆盖至少一个失败路径。

## 可接受的延后（Acceptable defer）

只有纯内部、不可失败的局部辅助逻辑可标为 `n/a`。公共 API 或 IO/资源/序列化路径不得延后。

## 反面教材（Anti-patterns）

- 失败时返回默认资源并继续
- 用 `nullptr` 表示加载失败但不提供错误原因
- 捕获异常后只打印日志并返回成功
