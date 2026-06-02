---
standard: components-pure-data
title: ECS 组件是纯数据
severity: blocking
applies_to_layers: [3, 4, 5, 6]
---

## 规则（What）

ECS Component 只保存状态数据，不拥有业务逻辑、系统调度、IO 或跨模块服务调用。

## 为什么不可妥协（Why）

组件混入逻辑会破坏数据局部性、序列化、编辑器检查、并行系统调度和 deterministic replay。

## 如何判定遵守（How to verify）

检查组件类型是否为纯数据字段集合；行为应位于 System、service 或明确的 domain API。

## 可接受的延后（Acceptable defer）

对非 ECS 模块可声明 `n/a`。ECS 相关模块不得把逻辑塞进组件后再延后。

## 反面教材（Anti-patterns）

- Component 方法里加载资源
- Component 析构时释放 GPU 对象
- Component 内部持有系统指针并主动调度
