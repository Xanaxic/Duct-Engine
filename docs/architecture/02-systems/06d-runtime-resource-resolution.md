---
id: runtime-resource-resolution
layer: 4
title: Runtime Resource Resolution
status: v0
path: engine/resource/
group: runtime
cmake_targets: []
depends_on: [core, resource]
depends_on_planned: [gpu-runtime, cook-pack-pipeline]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: implements
  versioned-persistent-format: implements
  components-pure-data: n/a
---

# Runtime Resource Resolution

## 职责

定义运行时如何把持久 `AssetId` 解析为已加载资源，并规定 dev manifest、pack mount、
hot reload 和 tool/runtime 边界。

## Current v0

- `resource::Ref<T>` 保存持久 `AssetId` 和弱缓存 `resource::Handle<T>`；序列化只应保存
  `AssetId`。
- `AssetRegistry` 保存 `AssetId -> VFS path/typeHash`，拒绝不同 `AssetId` 复用同一 VFS path。
- `MountAssetManifest()` 消费已解析 `AssetManifest`，预检冲突后注册 manifest assets；
  `rebindChangedPaths` 允许同 id 同类型换路径。
  不读取 JSON，不加载资源。
- `LoadResourceNow<T>()` 验证 request typeHash、registry typeHash，再通过 `resource::Registry::Load<T>()`
  同步加载。
- `resource::LoadQueue` 是 owner-thread v0 队列；当前仍同步 drain，且状态不和后续 registry unload
  完全同步。保留、不接进产品、不删除（R07.4 裁定）：当前无 engine/editor/runtime 生产消费者，
  接线属 planned；已知缺口见内存专题 MEM-07 与 industrialization-gap IG-026。
- `LoadAndMountManifest()` 位于 `duct_asset_manifest_io`，是 editor/tool/dev 便利函数，不是
  shipping runtime 依赖。
- 独立开发入口 `duct_runtime --project` 显式读 `[runtime].asset_manifest`，借 dev manifest JSON
  reader 解析已有文件，使用 `MountAssetManifest()` 注册定位。manifest 和 payload 均位于
  `/project`，不依赖编辑器目录、数据库或导入器；正式 pack 尚不由此入口提供。
- 若 v7 场景引用 Surface Lightmap，dev manifest 需登记它和接收者网格的实际 ArtifactId。
  启动持有 DLM0 并挂载 Atlas；缺失或损坏的 Lightmap 记 Warn，场景仍可运行。
  其他 manifest payload 的启动校验不变。

## Planned Resolution Flow

```text
Persistent AssetId
  -> mounted pack/dev manifest lookup
  -> resource type + payload locator
  -> resource::Registry load/cache
  -> optional GPU upload/residency
  -> resource::Handle<T> for frame/runtime use
```

Runtime resolution 必须显式失败并返回 `Result<T>`；editor 可在上层选择显示 error/default
asset，但 resource 层不得 silent fallback。

## Hot Reload Transaction

Planned hot reload 必须按 transaction 执行：

1. 发现 source/import/cook 输出变更。
2. 在后台构建新 runtime payload 和依赖闭包。
3. 验证类型、版本、依赖、GPU upload readiness。
4. 成功后原子替换 registry entry 或 residency record。
5. 失败时保留旧资源和旧 handle 可用，并报告错误与 diagnostics。

热重载期间旧资源不能在 GPU fence/timeline 退休前被销毁。失败 reload 不得把 resource 置空、
不得自动降级到 unrelated fallback。

## Dependency and Lifetime Rules

- `AssetId` 是持久引用；`resource::Handle<T>` 是进程内访问令牌。
- Runtime dependency table 来自 pack manifest 或 dev import manifest，不从源格式重新推导。
- hard dependency 必须在 resource ready 前解析；soft dependency 可延迟，但缺失必须可诊断。
- unload/eviction 由 `resource::Registry`、residency manager 和 GPU lifetime contract 共同决定。

## Runtime/Tooling Boundary

| 允许在 runtime | Tool/editor/dev only |
|---|---|
| `duct_resource` registry/load/request/ref | `duct_asset_database` |
| pack manifest mount/loader | `duct_asset_importer` |
| VFS payload read | `duct_asset_manifest_io` JSON convenience |
| runtime decompression | Assimp、nlohmann-json、source format parsers |

## Anti-Shortcut Constraints

- 不得序列化 `resource::Handle<T>` 或 cached handle。
- 不得让 runtime 通过源路径 hash、source file scan 或 importer metadata 解析 shipping asset。
- 不得把 dev-only `.ductmanifest` mount 当成最终 pack/bundle mount 合同。
- 不得把 failed hot reload 变成 silent fallback 或永久覆盖旧资源。
