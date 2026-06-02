---
standard: layer-discipline
title: 严格单向层级依赖
severity: blocking
---

## 规则（What）

模块硬依赖只能指向同层或更低层，不得从底层依赖上层实现。

## 为什么不可妥协（Why）

反向依赖会破坏引擎的可替换性、测试边界、初始化顺序和平台移植能力，后期通常只能靠大规模拆解修复。

## 如何判定遵守（How to verify）

ArchMap 校验 `depends_on` 层级；review 时还应检查 include、CMake linkage 和 public header 是否泄漏上层类型。

## 可接受的延后（Acceptable defer）

Blocking 标准原则上不允许延后。确需临时桥接时必须隔离在 demo/test/tool adapter 内，并写 `defers#issue-N`。

## 反面教材（Anti-patterns）

- Core 依赖 Resource 或 Scene
- RHI public header 暴露 Editor 类型
- 为了调用一个工具函数让 runtime target 链接 tools target
