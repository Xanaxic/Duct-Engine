---
standard: versioned-persistent-format
title: 持久格式必须带版本与校验
severity: blocking
applies_to_layers: [3, 4, 5, 6, 7, 8]
---

## 规则（What）

任何落盘或跨版本保留的数据格式必须包含 format version，并具备完整性校验或等价防损坏机制。

## 为什么不可妥协（Why）

无版本格式会让后续 schema 演进、迁移、回滚、错误诊断和兼容测试无法成立。

## 如何判定遵守（How to verify）

检查文件头、manifest、serializer、反序列化路径和测试样本，确认版本、兼容策略和损坏检测存在。

## 可接受的延后（Acceptable defer）

只允许对不会提交、不跨进程、不参与用户数据的临时测试文件延后，并必须声明 `defers#issue-N`。

## 反面教材（Anti-patterns）

- 裸写二进制 blob
- JSON/TOML 无 schema version
- 反序列化失败后 silent fallback 到空对象
