---
standard: stable-guid-identity
title: 持久身份必须用稳定 GUID
severity: blocking
applies_to_layers: [3, 4, 5, 6]
---

## 规则（What）

任何跨进程、跨机器、跨版本或落盘的资产、场景、实体、资源身份，必须使用稳定 GUID/UID。

## 为什么不可妥协（Why）

路径 hash、运行时 handle、导入输出文件名或测试映射都不是项目级稳定身份。它们会让重命名、移动、
重新导入、跨机器协作、Cook/Pack、Prefab、Save 和网络同步在后期集中失效。

## 如何判定遵守（How to verify）

Public API、manifest、scene 文件、resource reference、serialized payload 中出现持久引用时，必须能追溯到稳定身份来源，并说明迁移策略。

## 可接受的延后（Acceptable defer）

只允许在完全隔离的测试或一次性导入临时输出中延后，并必须写 `defers#issue-N`。延后期间不得把临时 ID 暴露为 public contract。

## 反面教材（Anti-patterns）

- 用 path hash 作为 `AssetId`
- 把 runtime handle 序列化成持久引用
- 用导入产物文件名假装项目资产 GUID
