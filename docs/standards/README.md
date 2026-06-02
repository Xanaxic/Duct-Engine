# Architecture Standards Ledger

本目录是 ArchMap 使用的标准账本。每条标准一个文件，文件名 slug 必须与模块 front-matter 中
`standards` 的 key 完全一致。

模块不能沉默跳过标准：每条适用标准必须声明 `implements`、`n/a` 或 `defers#issue-N`。

## Template

```markdown
---
standard: stable-guid-identity
title: 持久身份必须用稳定 GUID
severity: blocking
applies_to_layers: [3, 4, 5, 6]
---

## 规则（What）

一句话不可妥协的规则。

## 为什么不可妥协（Why）

违反它的长期后果。

## 如何判定遵守（How to verify）

Review 和未来机器校验可检查的判据。

## 可接受的延后（Acceptable defer）

允许 `defers#ticket` 的条件和底线。

## 反面教材（Anti-patterns）

具体的捷径模式。
```
