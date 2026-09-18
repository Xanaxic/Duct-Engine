# 引擎实践调研：撤销预算、资源淘汰、日志保留（2026-09-18）

用于 R15.3 的三个用户保留策略项。来源均为官方文档/官方示例仓库。

## 1. 撤销历史预算

| 引擎 | 机制 | 默认 | 来源 |
|---|---|---|---|
| Blender | `undo_steps`（0–256）+ `undo_memory_limit`（MB，0=无限） | 32 步，内存不限 | [PreferencesEdit API](https://docs.blender.org/api/current/bpy.types.PreferencesEdit.html)、[System Preferences](https://docs.blender.org/manual/en/5.2/editors/preferences/system.html) |
| Unreal Editor | `[Undo] UndoBufferSize=<MB>`（EditorPerProjectUserSettings，字节预算而非步数；事务是反射增量） | 未公开默认，可配置 MB | [论坛来源+源码用法](https://forums.unrealengine.com/t/undo-history-increase-capacity/141572)、[FTransaction](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Editor/UnrealEd/FTransaction) |
| Godot | `UndoRedo` 步数上限（0 或更小=无限）；Editor 用 `EditorUndoRedoManager` 按场景/资源分历史 | 0=无限 | [UndoRedo](https://docs.godotengine.org/en/stable/classes/class_undoredo.html)、[EditorUndoRedoManager](https://docs.godotengine.org/en/stable/classes/class%5Feditorundoredomanager.html) |

**共性**：步数上限（0=无限）是主流最低配；重载荷（快照类）再加内存/字节预算。Godot 把"每条历史带引用清理"（`add_do_reference`/`_pop_history_tail` 释放）做成合同；Unreal 用反射增量，所以按 MB 计。

**对本仓映射**：`CommandStack` 无上限、删除命令带子树快照（最重的载荷）。最小落地=步数上限（默认可给 0=无限以保持现状，或 256/100）；若要覆盖快照，加"历史载荷近似字节"预算，但当前没有 `ICommand` 深层字节接口（M3 口径明确不新增）。

## 2. 资源缓存淘汰 / 自动卸载

| 引擎/设施 | 机制 | 要点 | 来源 |
|---|---|---|---|
| D3D12 Residency Starter Library（微软官方） | 预算 + LRU 淘汰 + `MakeResident`/`Evict` + 每命令列表 residency set + trim 通知 | "很久没用的都可以被淘汰"；被使用前必须 resident；GPU 用完才可淘汰；预算变化/系统 trim 触发；还提供 `D3D12_RESIDENCY_PRIORITY` 优先级桶 | [库说明](https://learn.microsoft.com/en-us/samples/microsoft/directx-graphics-samples/d3d12-residency-starter-library-win32/)、[Residency](https://learn.microsoft.com/en-us/windows/win32/direct3d12/residency) |
| Unreal 纹理流 | `r.Streaming.PoolSize`（MB，0=无限）预算内算目标 mip；保留/加载优先级 | 保留顺序：可见/角色/占用小优先，**不可见且最久未见先降 mip**；批次有临时池限制 | [Streaming Overview](https://docs.unrealengine.com/4.27/en-US/RenderingAndGraphics/Textures/Streaming/Overview/)、[Config](https://docs.unrealengine.com/4.27/en-US/RenderingAndGraphics/Textures/Streaming/Config/) |
| Unity Addressables | 引用计数；归零可卸载（AssetBundle 粒度） | **明确警告 churn**：卸载后立刻重载会伤性能，"尽量晚卸载"；`UnloadUnusedAssets` 很慢，只在加载屏调用 | [内存管理](https://docs.unity3d.com/Packages/com.unity.addressables@4.0/manual/memory-assets.html) |
| Godot | 弱引用缓存（按引用计数自动释放） | 缓存只帮助多消费者；最后一个引用释放即回收 | [ResourceLoader 讨论](https://stackoverflow.com/questions/77729092/is-resourceloader-meant-to-cache-loaded-resources) |

**共性**：预算驱动 + 最近使用顺序 + 使用中固定（pinning）+ 在安全点（加载屏/帧边界/trim）淘汰；**都避免高频卸载**。

**对本仓映射**：residency 现在只报告候选、不卸载；GPU 侧已有 placed/backing + retirement 基础设施，最贴近 D3D12 库的模式（预算 + LRU + pin 当前帧/in-flight + trim/预算变化触发）。实现要点：last-use 时间戳、可淘汰资格（无引用/非当前帧）、淘汰走既有 retirement（不提前释放）、churn 防护（淘汰后短时间不重取或按需加载）。

## 3. 日志保留

| 设施 | 机制 | 来源 |
|---|---|---|
| spdlog `rotating_file_sink` | `max_size` × `max_files` 轮转；`ringbuffer_sink` 内存保留最近 N 条；backtrace ring 出错时补打 | [Sinks wiki](https://github.com/gabime/spdlog/wiki/Sinks)、[README](https://github.com/gabime/spdlog) |
| UE Shipping | 默认 `NO_LOGGING`（发布无日志）；`bUseLoggingInShipping` 显式开启；运行期用 `[Core.Log]` 调类别 verbosity；支持自定义 `FOutputDevice` 只留最近 500 条供崩溃报告 | [Shipping 日志](https://dev.epicgames.com/community/learning/knowledge-base/vzvZ/unreal-engine-enabling-logging-in-shipping-builds)、[FOutputDeviceFile](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Runtime/Core/FOutputDeviceFile) |

**共性**：内存环 + 可选轮转文件；发布默认关或最小化；类别级 verbosity 可调；支持"最近 N 条"用于事后。

**对本仓映射**：`recent_log` 已是有界环（2048）+ `FrameLifecycle::Diagnostics` 已由 R15.3 有界化（64+丢弃计数）；类别来自编译期常量集合。与行业一致，**无需新增上限**。若未来加文件日志，采用 spdlog 式 `size × count` 轮转即可。

## 建议

1. **撤销**：先加"步数上限"（可配置，默认维持 0=无限或定 256）；快照字节预算留待需要证据。
2. **资源淘汰**：按 D3D12 库模式立项：预算（DXGI budget/trim）+ last-use LRU + pinning + churn 防护；不逐帧卸载。
3. **日志**：维持现状；未来文件日志用轮转。
