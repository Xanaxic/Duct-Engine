---
id: save
layer: 6
title: Save System
status: planned
group: runtime
cmake_targets: []
depends_on: [ecs, serialization, resource, scene]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: implements
  versioned-persistent-format: implements
  components-pure-data: implements
---

# L6: Save & Load System

## 职责

提供游戏存档与读档的完整生命周期管理：完整世界状态快照、增量/差分存档、检查点系统、自动存档、存档文件加密与验证、云存档同步、玩家配置分离、版本迁移管线。基于序列化系统（`14-serialization.md`）实现，依赖 VFS 进行文件 I/O，依赖 ECS 进行 World 状态捕获。

存档系统的核心目标是：**保证玩家进度永不丢失**——即便在游戏崩溃、磁盘满、云同步冲突、存档版本不兼容等边缘情况下，也要尽可能恢复数据或给出明确的诊断信息。

## 依赖

- `14-serialization.md` — Entity/Component 序列化、反射系统
- `04-ecs.md` — World 序列化、Entity 遍历、Singleton 管理
- `06-resource.md` — VFS（存档文件存储、路径抽象）
- `identity-handles.md` — 区分可落盘 persistent ID 与 runtime handle/cache
- `scene-identity-prefab.md` — `SceneEntityId`、Prefab instance、override path 和 save-delta 身份边界
- `02-core-foundation.md` — File I/O、压缩（zstd）、加密（AES-256-GCM）、异步任务
- `01-platform.md` — Timer（游戏时间跟踪）、Clipboard（调试用）
- 外部依赖：OpenSSL / libsodium（加密）、zstd（压缩）

---

## 当前状态与身份边界

| 范围 | 当前事实 | Save planned 合同 |
|------|----------|-------------------|
| Save System | 本文档为 planned；当前没有独立 `duct_save` target 或完整存档运行时。 | 实现时必须先满足版本化格式、原子写入、校验和身份边界。 |
| Scene 输入 | `Serializer` 当前写 v7、读 v6/v7：v7 含场景级 Lightmap AssetId，随后为 `SceneEntityId` table + 自描述 component record 流；父子关系以 parent `SceneEntityId` 重建；可持久化组件为 Transform、MeshRenderer、DirectionalLight、EnvironmentComponent（显式分类表，有实例才有记录）。未知 / schema-mismatch 记录无损直通。仓库没有历史 record-order scene 资产集。 | Save 不得把 record index 视作长期实体 ID，也不得引入 runtime 旧格式兼容分支。 |
| Runtime entity | `ecs::EntityHandle` 只在一个 `ecs::World` 生命周期内有效。 | Save 文件、delta、checkpoint、cross-entity reference 不得保存 runtime handle。 |
| Persistent scene identity | `core::SceneEntityId` 与 `scene::SceneId` 已落地，SceneWorld 维护 `SceneEntityId <-> EntityHandle` runtime remap。 | Save delta、Prefab override、动态实体恢复必须以 `SceneEntityId`、`PrefabInstanceId` 或 save-owned dynamic persistent ID 为主键。 |
| Resource reference | `ResourceRef<T>` 的 `AssetId` 可落盘；`cachedHandle` 是 runtime cache。 | 存档只保存 `AssetId`/asset reference 和版本化数据，不保存 `ResourceHandle<T>`、bindless slot 或 RHI handle。 |

因此，本文件描述的是未来 Save 合同，而不是当前 Scene serializer 的直接扩展。虽然 SceneEntityId foundation
已落地，增量存档、Prefab override 和跨加载会话实体引用仍必须保持 planned，直到 save/prefab 拥有自己的版本化格式和
恢复策略；不得用 runtime handle、record order、Name、Tag、VFS path 或 path hash 临时代替。

## 核心设计原则

| 原则 | 说明 |
|------|------|
| **数据不丢失** | 任何边缘情况（崩溃、磁盘满、版本不兼容）下优先保留旧数据，写入新文件后原子替换 |
| **异步优先** | 序列化、压缩、加密、磁盘写入全在后台线程，主线程仅做快照捕获 |
| **版本可追溯** | 每个存档有独立的 Schema Version，迁移规则可注册、可链式组合、可用金文件测试 |
| **持久身份优先** | 存档引用实体、Prefab、资源和动态对象时只保存 persistent ID；runtime handle/cache 只在加载时重建 |
| **安全默认** | 默认启用 AES-256-GCM 加密、HMAC 完整性校验、结构级校验防止损坏 |
| **分层保存** | 全量存档 / 增量差分 / 检查点 / 自动存档，各层职责清晰，互不干扰 |
| **玩家配置分离** | 游戏存档与玩家配置（设置、键位、元数据）独立存储，支持多配置切换 |

---

## 模块划分

### 1. 存档范围

#### 存档内容

| 数据 | 说明 |
|------|------|
| World State | 所有 Entity + Component（Transform、Health、Inventory...） |
| Singleton State | 全局状态（GameTime、Weather、QuestProgress） |
| Player State | 玩家位置、装备、技能 |
| Dynamic Entities / Resources | 运行时生成/修改的数据；必须有明确持久策略：transient、save-owned dynamic ID，或 promoted scene entity |
| Meta | 存档时间、截图缩略图、游戏版本 |

#### 不存档的内容

| 数据 | 原因 |
|------|------|
| Static World Geometry | 从原始资产加载，不存档 |
| Shaders / Materials | 从 Cooked 资产加载 |
| UI State | 从游戏逻辑重建（除非特意设计） |

---

### 2. 存档文件结构

#### Save File

```
SaveFile:
  header:
    magic: "DUCT"
    version: uint32           // SaveFile 格式版本（独立于引擎版本）
    schemaVersion: uint32     // 存档 Schema 版本（用于迁移判断）
    gameVersion: string (如 "0.1.0")
    engineVersion: string (如 "0.1.0")
    timestamp: uint64         // Unix 时间戳（UTC）
    playTime: float           // 总游戏时间秒数
    levelName: string         // 当前关卡/地图名称
    levelUuid: string         // 关卡唯一标识符（用于检测关卡被删除/重命名）
    thumbnail: PNG blob (320×180 截图)
    compressed: bool
    encrypted: bool           // 是否加密（AES-256-GCM）
    saveType: SaveType enum   // Full | Incremental | Checkpoint | AutoSave
    baseSaveHash: string?     // 增量存档的基底存档哈希（非增量时为 null）
    difficulty: string        // 难度等级名称
    modList: string[]         // 存档时的 Mod 列表
    customMetadata: map<string, string>  // 游戏/Mod 自定义元数据

  body:
    worldData: CompressedBlob (zstd 压缩的二进制 World 序列化)
    singletonData: CompressedBlob
    customData: map<string, Blob> (Mod/插件自定义数据)

  footer:
    checksum: uint64          // 整个文件（header + body）的 XXH64 校验和
    hmac: byte[32]            // HMAC-SHA256 签名（加密时使用）
```

#### WorldData 身份规则

```
WorldData:
  PersistentEntityId = SceneEntityId | PrefabInstanceId+PrefabLocalEntityId | SaveDynamicEntityId

  entities:
    sceneEntityId: SceneEntityId?        // 关卡/Prefab 中已有实体
    prefabInstanceId: PrefabInstanceId?  // Prefab 实例范围，若实体属于 Prefab instance
    dynamicEntityId: SaveDynamicEntityId? // 存档拥有的运行时生成实体
    components: ComponentData[]

  references:
    entityRef: PersistentEntityId
    assetRef: AssetId
```

- `ecs::EntityHandle`、`ResourceHandle<T>`、RHI handle、bindless slot、record index、array index 和 pointer 不得写入 SaveFile。
- Save/Prefab 上层格式落地前，即使 scene 文件已有 `SceneEntityId`，Save 仍只能做全量快照草案或测试隔离；不能声明支持跨版本 delta/Prefab override。
- Runtime-only spawned entity 必须由游戏或 Scene 明确标注为 transient、save-owned dynamic entity，或提升为 scene-authored entity。
- 缺失 persistent ID、重复 ID、版本不兼容或无法 resolve 的 asset/entity reference 必须产生显式验证错误。

#### 文件格式版本演进

SaveFile 自身有一个格式版本 `version`，与存档内容 Schema 版本 `schemaVersion` 独立：

| version | 变更 |
|---------|------|
| 1 | 初始格式：header + body（无 footer/checksum） |
| 2 | 添加 footer（checksum + hmac）、添加 `encrypted` 标志 |
| 3 | 添加 `saveType`、`baseSaveHash`（支持增量存档） |
| 4（当前） | 添加 `modList`、`difficulty`、`customMetadata` |

向后兼容：新引擎应能读取所有旧版本的 SaveFile；若 `version` 不兼容，必须明确报错。

#### 存档位置

```
Windows: %APPDATA%/DuctEngine/Saves/<GameName>/
Linux:   ~/.local/share/DuctEngine/Saves/<GameName>/

目录结构:
  <GameName>/
    ├── profile.json                    # 玩家配置（设置、键位等）
    ├── save_index.json                 # 存档索引（所有存档的元数据摘要）
    ├── saves/
    │   ├── save_<slot>_<timestamp>.ductsav       # 手动/全量存档
    │   ├── save_<slot>_<timestamp>.ductdelta     # 增量差分存档
    │   ├── auto_<slot>_<timestamp>.ductsav       # 自动存档
    │   └── checkpoint_<id>_<timestamp>.ductsav   # 检查点存档
    └── thumbnails/
        └── <hash>.png                  # 缩略图缓存
```

文件命名: `{type}_{slot/checkpointId}_{timestamp}.{ext}`

---

### 3. 存档元数据

每次存档生成丰富的元数据，用于存档选择界面和存档管理。

#### 元数据字段

```
SaveMetadata:
  slot: uint32               // 存档槽位
  saveType: SaveType          // Full | Incremental | Checkpoint | AutoSave
  timestamp: uint64           // UTC 时间戳
  displayTime: string         // 本地化时间字符串（如 "2026-04-27 14:30:00"）
  playTime: float             // 总游戏时间（秒）
  levelName: string           // 关卡/位置名称
  levelDisplayName: string    // 本地化关卡名称（如 "暗影森林 - 第三章"）
  difficulty: string          // 难度等级
  thumbnailPath: string       // 缩略图文件路径
  fileSize: uint64            // 存档文件大小（字节）
  gameVersion: string         // 存档时的游戏版本
  engineVersion: string       // 存档时的引擎版本
  schemaVersion: uint32       // Schema 版本
  playerName: string          // 玩家角色名称
  playerLevel: uint32         // 玩家等级（若有）
  isCorrupted: bool           // 是否检测到损坏
  needsMigration: bool        // 需要版本迁移
  isEncrypted: bool           // 是否加密
  modList: string[]           // 存档时的 Mod 列表
  tags: string[]              // 用户自定义标签（如 "Boss战前"、"100%收集"）
  description: string         // 用户自定义备注
```

#### 缩略图生成

存档时异步生成缩略图，避免阻塞主线程：

```
Thumbnail 生成流程:
  1. 存档请求时，记录当前帧的渲染命令
  2. 创建一个小型离屏 RenderTarget（320×180）
  3. 用简化的渲染路径渲染当前视角（跳过 UI/Editor Gizmo）
  4. Readback 到 staging buffer（异步 GPU → CPU 传输）
  5. 编码为 PNG（可在 worker 线程执行）
  6. 保存到 thumbnails/ 目录，哈希命名去重

  降级策略:
    - 若 GPU readback 失败 → 使用空白的默认缩略图
    - 若 PNG 编码失败 → 存储原始像素 + 重建标志
    - 编辑器 Play Mode 存档 → 渲染游戏视口而非编辑器视口
```

#### 存档索引（save_index.json）

为避免每次枚举存档时解析所有存档文件，维护一个轻量级索引：

```json
{
  "version": 1,
  "gameName": "MyGame",
  "lastModified": 1714235400,
  "saves": [
    {
      "slot": 1,
      "filename": "save_1_1714235300.ductsav",
      "metadata": { ... }    // 完整 SaveMetadata（不含 body，去掉 blob 引用）
    }
  ],
  "autoSaves": [ ... ],
  "checkpoints": [ ... ]
}
```

**写入时机**：每次存档成功/删除后增量更新索引（原子写：写临时文件 → rename）。

**不一致处理**：若索引与实际文件不匹配（手动删除文件、权限问题），在枚举时自动重建索引。

---

### 4. 玩家配置系统

玩家配置（Profile）与游戏存档分离存储，支持多配置切换和访客模式。

#### 配置内容

```
PlayerProfile:
  profileId: string           // UUID
  profileName: string         // 显示名称
  createdAt: uint64           // 创建时间
  lastUsedAt: uint64          // 最后使用时间
  isGuest: bool               // 是否为访客配置

  // 游戏设置（全局，不属于特定存档）
  settings:
    video: VideoSettings
    audio: AudioSettings
    gameplay: GameplaySettings
    accessibility: AccessibilitySettings

  // 输入绑定（用户自定义键位）
  inputBindings: ActionMap    // 覆盖默认 ActionMap 的用户绑定

  // 存档管理
  saveSlots: SaveSlotInfo[]
    SaveSlotInfo:
      slotIndex: uint32
      currentSave: string?    // 此槽位的最新存档文件名
      saveCount: uint32

  // 成就/统计（全局，跨存档）
  totalPlayTime: float
  achievements: AchievementState[]
  stats: map<string, float>
```

#### 配置切换

```
ProfileManager:
  LoadProfile(profileId: string) → Result<PlayerProfile>
  CreateProfile(name: string) → Result<PlayerProfile>
  DeleteProfile(profileId: string) → Result<void>
  ListProfiles() → PlayerProfile[]
  GetCurrentProfile() → PlayerProfile
  SwitchToProfile(profileId: string) → Result<void>

  // 访客模式
  EnterGuestMode() → PlayerProfile    // 创建临时配置，退出后丢弃
  IsGuestMode() → bool
```

**配置切换流程**：
1. 保存当前配置（防止未保存的修改丢失）
2. 卸载当前配置
3. 加载目标配置
4. 应用视频/音频/输入设置
5. 刷新存档列表（不同配置可能有不同的存档槽位分配）

**Guest 配置**：存储在临时目录，引擎退出时可选择保留或丢弃。适合主机游戏的"路过玩家"场景。

---

### 5. 全量存档与读档

#### 存档操作

```
SaveSystem:
  Save(slot: int) → Result<void>
  Load(slot: int) → Result<void>
  Delete(slot: int) → Result<void>
  ListSaves() → SaveMetadata[]
  GetLatestSave() → SaveMetadata?
  GetSaveMetadata(slot: int) → Result<SaveMetadata>
  
  // 存档索引
  RebuildIndex() → void               // 重新扫描磁盘重建索引
  ValidateSave(slot: int) → Result<SaveValidationReport>
```

#### 全量存档流程

```
Save(slot):
  1. 快照捕获（主线程，耗时 < 1ms）:
     a. 创建 Entity Snapshot：遍历 World 中所有 Entity + Component
     b. 通过反射系统获取每个 Component 的序列化数据
     c. 捕获 Singleton 状态
     d. 注意：快照是"复制"而非"引用"，后续修改不污染快照
  
  2. 调度后台任务:
     a. 将快照传递给 Worker Thread
     b. 主线程立即继续游戏循环（不暂停、无卡顿）
  
  3. 后台线程处理（异步）:
     a. BinaryWriter 序列化快照 → 原始字节缓冲区
     b. zstd 压缩（压缩级别 3，平衡速度与体积）
     c. AES-256-GCM 加密（若启用）
     d. 计算 XXH64 checksum
     e. 写入临时文件（*.tmp）
     f. 生成缩略图（从渲染线程获取的 GPU readback 数据）
     g. fsync / FlushFileBuffers 确保落盘
     h. 原子 rename 替换旧存档文件
  
  4. 完成回调（主线程）:
     a. 更新存档索引
     b. 通知 UI（若存档界面打开）
     c. 触发脚本事件 OnSaveCompleted(slot)
```

**为什么用"快照复制"而非"暂停游戏"？**
- 现代游戏世界可能有数十万个 Entity，深层遍历和序列化可能需要数百毫秒
- 暂停游戏会造成明显的帧停顿（hitch），破坏玩家体验
- 快照是轻量级的——只拷贝序列化所需的"脏标记"和 Component 索引，实际序列化在后台进行
- 代价：快照后的游戏状态修改不会反映在此次存档中（可接受的折中）

#### 读档流程

```
Load(slot):
  1. 验证存档文件存在且可读
  
  2. 读取 SaveFile header（不解压 body）:
     - 格式版本检查
     - Schema 版本检查 → 判断是否需要迁移
     - 加密检查 → 判断是否需要解密密钥
     - Mod 列表检查 → 警告缺失的 Mod
  
  3. 版本检查:
     if saveVersion < currentVersion → RunMigrationPipeline(saveData)
     if saveVersion > currentVersion → Error "存档来自更新版本，请更新游戏"
     if migrationFailed → Error "版本迁移失败：{原因}"
  
  4. 加载 Loading Screen（如果配置了）:
     - 显示 Loading UI（进度条、提示文字）
     - 此阶段引擎不响应游戏输入
  
  5. 后台线程处理:
     a. 读取完整文件到内存
     b. HMAC 验证（若加密）
     c. AES-256-GCM 解密（若加密）
     d. XXH64 checksum 校验
     e. zstd 解压
     f. BinaryReader 反序列化 → 中间表示（SaveIR）
  
  6. 主线程应用（World 重建）:
     a. 清空当前 World
     b. 从 SaveIR 恢复 Entity:
       for each EntityData:
         entity = World.CreateEntity()
         for each ComponentData:
           反序列化 → entity.SetComponent()
     c. 恢复 Singleton
     d. 恢复自定义数据（Mod/插件）
     e. 触发 OnLoad 事件（蓝图/脚本）
  
  7. 关闭 Loading Screen，恢复游戏
  
  8. 通知脚本 OnLoadCompleted(slot)
```

#### 读档 Loading Screen 设计

```
LoadingScreen:
  state: LoadingState
  
  LoadingState:
    NotLoading | Loading | ReadyToShow | Finished
  
  Progress:
    phase: LoadingPhase
      LoadingPhase: ReadingFile | Decrypting | Decompressing | 
                    Deserializing | BuildingWorld | RestoringSingletons |
                    Finalizing
    percent: float (0.0 - 1.0)
    detail: string (如 "正在恢复实体 1234/5678...")
    elapsedTime: float
    estimatedTimeRemaining: float
  
  // 每阶段回调（可用于更新进度 UI）
  OnProgressUpdate: callback(Progress)
```

---

### 6. 增量/差分存档

增量存档只保存自上次全量存档以来的变更，大幅减少存档体积和写入时间，适合大世界频繁存档场景。

#### 增量存档格式

```
DeltaSave:
  header:
    baseSaveHash: string       // 基底全量存档的 XXH64 哈希
    baseSlot: uint32           // 基底存档槽位
    schemaVersion: uint32      // 与基底存档的 schemaVersion 一致
    timestamp: uint64          // 差分时间
    entityCountDelta: int32    // 实体数量变化（新增 - 删除）
    changedEntityIds: PersistentEntityId[] // 变更的持久实体 ID 列表

  body:
    addedEntities: EntityData[]        // 新增的完整 Entity
    removedEntityIds: PersistentEntityId[] // 删除的持久实体 ID
    changedComponents: {               // 变更的 Component
      entityId: PersistentEntityId:
        componentTypeId: uint32:
          serializedData: Blob         // 该 Component 的完整最新数据
    }
    changedSingletons: {               // 变更的 Singleton
      typeId: uint32:
        serializedData: Blob
    }
    customDataDelta: map<string, Blob?> // null = 删除该 key

  footer:
    checksum: uint64
```

#### 差分存档流程

```
SaveDelta(baseSlot: int, deltaSlot: int):
  1. 确保 baseSlot 存在有效的全量存档
  2. 加载基底存档的 Entity ID 索引（不含 Component 数据，轻量级）
  3. 快照当前 World（同全量存档的快照机制）
  4. 对比快照与基底索引:
     - 新增持久 Entity → addedEntities（带 SceneEntityId 或 SaveDynamicEntityId）
     - 删除持久 Entity → removedEntityIds
     - 修改 Component → changedComponents（以 persistent entity ID 为键，全量覆盖，不做字段级 diff）
  5. 序列化差分数据
  6. 压缩、加密、写入（同全量存档流程）
  7. 如果无变更 → 记录为"空差分"（标记与基底相同，不写文件）
```

#### 从增量存档恢复

```
LoadDelta(deltaSlot):
  1. 读取差分存档
  2. 读取基底全量存档
  3. 从基底恢复完整 World
  4. 应用差分:
     a. 删除 removedEntityIds 中的 Entity
     b. 创建 addedEntities 中的 Entity
     c. 覆盖 changedComponents 中的 Component 数据
     d. 更新 changedSingletons
  5. 校验结果一致性（Entity 计数、Singleton 完整性）
```

#### 差分链与压紧（Compaction）

增量存档可以链式叠加——在差分 B 之上再创建差分 C：

```
FullSave(v1) → Delta(v1→v2) → Delta(v2→v3) → Delta(v3→v4)
```

**压紧策略**：当差分链过长时（默认 > 10 个差分或累积变更 > 全量存储的 60%），自动触发压紧：

```
Compaction 流程:
  1. 加载基底全量存档
  2. 依次应用所有差分 → 得到完整最新状态
  3. 保存为新的全量存档（新版本号）
  4. 标记旧基底 + 所有旧差分为可回收
  5. 删除旧文件（可延迟到下次启动时清理）
```

**触发条件**（满足任一条件即触发）：
- 差分链长度 >= 10
- 累积差分总大小 >= 基底全量存档大小的 60%
- 用户手动触发"完整存档"
- 游戏版本变更（需要重新建立基线）

---

### 7. 自动存档策略

自动存档是防止进度丢失的最后防线。设计目标：**在玩家感知不到的时机，悄无声息地保护进度**。

#### 触发器类型

| 触发器 | 条件 | 优先级 | 示例 |
|--------|------|--------|------|
| **TimerInterval** | 每 N 分钟 | 低 | 每 10 分钟自动保存 |
| **OnCheckpoint** | 玩家触达检查点 | 中 | 覆盖检查点槽位 |
| **OnZoneTransition** | 玩家进入新区域/关卡 | 高 | 加载新地图后 |
| **OnAppSuspend** | 应用进入后台（移动/主机关机） | 最高 | 强制保存 |
| **OnBossEncounter** | Boss 战开始 | 中 | Boss 战斗前保存 |
| **OnQuestComplete** | 主要任务完成 | 低 | 任务里程碑 |
| **OnLowHealth** | 玩家生命值低于阈值 | 中 | 危险状态前 |
| **OnIdle** | 玩家 N 秒无操作 | 低 | 暂停菜单前 |

#### 自动存档配置

```
AutoSaveConfig:
  enabled: bool = true
  intervalSeconds: float = 600        // 定时器间隔（10 分钟）
  maxSlots: uint32 = 5                // 最大自动存档槽位数
  slotRotation: RotationPolicy = RotationPolicy::OldestFirst
  
  triggers:
    timerEnabled: bool = true
    onCheckpoint: bool = false        // 检查点有自己的存档
    onZoneTransition: bool = true
    onAppSuspend: bool = true
    onBossEncounter: bool = true
    onQuestComplete: bool = false
    onLowHealth: bool = false
    lowHealthThreshold: float = 0.15  // 15% 生命值
    onIdle: bool = false
    idleTimeoutSeconds: float = 300   // 5 分钟无操作

  pauseGameplayTriggers: TriggerSet   // 哪些触发器需要暂停游戏
    // 默认：仅 OnAppSuspend 暂停
```

#### 槽位轮转策略

```
RotationPolicy 枚举:
  OldestFirst        // 新存档覆盖最旧的（默认）
  RoundRobin         // 依次写入每个槽位
  KeepAll            // 不删除，超出 maxSlots 时报 warning
```

**槽位轮转示例**（OldestFirst, maxSlots=5）：

```
auto_0: 14:00:00 (最旧)  ← 下一个被覆盖
auto_1: 14:10:00
auto_2: 14:20:00
auto_3: 14:30:00
auto_4: 14:40:00 (最新)

保存 14:50:00 → 覆盖 auto_0 → 重命名为 auto_0:14:50:00
```

#### 自动存档流程

```
AutoSave():
  1. 检查条件:
     if SaveSystem.IsSaveInProgress() → 跳过（等下次触发）
     if not PlayerHasChangedSinceLastAutoSave() → 跳过（无变化，省 I/O）
  
  2. 确定槽位（轮转）
  
  3. 快照当前世界状态（异步，同全量存档）
  
  4. 不暂停游戏、不显示存档通知（可配置为显示短暂的角落消息）
  
  5. 后台存档完成 → 更新索引
```

**避免性能尖峰（hitch）**：
- 自动存档与全量存档共享同一个异步存档管线
- 快照操作锁定在 1ms 以下（仅复制索引，不拷贝数据）
- 若上一次自动存档仍在进行中，本次触发被忽略
- 压缩级别可在自动存档时降为 1（更快、稍大的体积）

**App Suspend 特殊处理**：
- 这是最高优先级触发器，收到 OS 挂起信号后立即同步保存
- 使用独立槽位 `suspend_<timestamp>.ductsav`（不计入 maxSlots）
- 同步写入（不异步），因为应用即将被终止
- 若写入失败 → 记录错误日志，不可能重试
- 恢复时自动加载此存档并迁移到正常槽位

---

### 8. 存档加密

存档加密保护玩家数据不被篡改和窥探，是反作弊和隐私保护的基础。

#### 加密方案：AES-256-GCM

选择 AES-256-GCM 的理由：
- **认证加密（AEAD）**：同时提供机密性和完整性，单个算法完成加密 + 防篡改
- **GCM 模式**：硬件加速广泛（AES-NI x86、ARM Crypto Extensions），加密速度极快
- **无专利问题**：NIST 标准，广泛使用

#### 密钥管理

```
EncryptionKeySource 枚举:
  None              // 不加密（开发/调试用）
  PlatformKeychain   // 使用 OS 密钥链（Windows Credential Store / Linux Secret Service）
  UserPassword       // 用户提供的密码（PBKDF2 派生密钥）
  StaticKey          // 编译期硬编码密钥（仅用于非敏感数据，如 Demo 版）
```

**派生流程（UserPassword 模式）**：

```
UserPassword → PBKDF2-HMAC-SHA256(100000 iterations, 32-byte salt) → 256-bit key
  盐（salt）: 随机生成，存储在存档文件 header 中
```

**PlatformKeychain 流程**：

```
首次启动:
  1. 生成随机 256-bit master key
  2. 存储到 OS Keychain（service: "DuctEngine", account: "<GameName>"）
  
每次存档:
  1. 从 Keychain 读取 master key
  2. 使用 master key 直接加密（无需用户输入）
  3. 若 Keychain 读取失败 → fallback 到 UserPassword 模式
```

#### 加密存档格式

```
EncryptedSaveFile:
  header (明文):
    magic: "DUCT"
    version: uint32
    encrypted: true
    keySource: EncryptionKeySource
    salt: byte[32]              // PBKDF2 salt（UserPassword 模式）
    iv: byte[12]                // GCM 初始化向量（随机生成）
    
  encryptedBody:
    AES-256-GCM(
      plaintext = original header fields + body,
      key = derivedKey,
      iv = random 96-bit nonce,
      aad = header fields before encryptedBody  // 关联认证数据
    )
    
  gcmTag: byte[16]              // GCM 认证标签（在 footer 中）
  
  footer (明文):
    hmac: byte[32]              // HMAC-SHA256(encryptedBody || gcmTag, derivedKey)
```

#### 完整性验证链

```
验证顺序:
  1. HMAC-SHA256(encryptedBody || gcmTag) vs stored hmac
     → 失败: "存档被篡改或损坏（HMAC 验证失败）"
  
  2. AES-GCM 解密（自动验证认证标签）
     → 失败: "存档解密失败（密钥错误或数据损坏）"
  
  3. XXH64 checksum（解密后）
     → 失败: "存档数据损坏（校验和不匹配）"
  
  4. Schema 结构验证
     → 失败: "存档结构无效（可能来自不兼容的版本）"
```

#### 反篡改措施

| 威胁 | 对策 |
|------|------|
| 直接修改二进制存档数据 | AES-GCM 认证标签验证失败 → 拒绝加载 |
| 替换存档文件 | HMAC + 密钥绑定（不同机器密钥不同） |
| 重放旧的存档文件 | 存档包含 timestamp + playTime，检测时间倒流 |
| 内存修改存档数据后重新保存 | 密钥存储在 Keychain 中，攻击者需要提权 |
| 删除存档文件 | 云存档备份（见下一章） |

**注意**：存档加密不能完全阻止作弊（客户端数据本质上可被修改），但它显著提高了篡改的门槛。对于需要服务器端权威验证的反作弊需求，关键数据应存储在服务器上。

---

### 9. 云存档集成

云存档系统将本地存档同步到云端，提供跨设备游戏和备份保护。

#### 抽象后端

```
ICloudSaveBackend (接口):
  Initialize(config: CloudSaveConfig) → Result<void>
  Shutdown() → void
  
  // 状态查询
  IsLoggedIn() → bool
  IsAvailable() → bool          // 平台服务是否可用
  GetQuotaInfo() → Result<CloudQuota>
  
  // 同步操作
  Upload(localPath: string, metadata: SaveMetadata) → Result<string>  // 返回云端 ID
  Download(cloudId: string, localPath: string) → Result<void>
  Delete(cloudId: string) → Result<void>
  ListRemoteSaves() → Result<CloudSaveEntry[]>
  
  // 批量同步
  SyncAll(localSaves: SaveMetadata[], remoteSaves: CloudSaveEntry[]) → Result<SyncResult>
  
  // 进度回调
  OnProgressUpdate: callback(CloudProgress)

CloudSaveConfig:
  platform: CloudPlatform       // Steam | EpicOnlineServices | Custom
  appId: string                 // 平台应用 ID
  autoSync: bool = true         // 是否自动同步
  maxCloudSaves: uint32 = 100   // 最多云存档数
  conflictPolicy: ConflictResolution = ConflictResolution::ManualMerge

CloudQuota:
  totalBytes: uint64
  usedBytes: uint64
  maxFileSize: uint64           // 单个文件大小上限

CloudSaveEntry:
  cloudId: string
  slot: uint32
  saveType: SaveType
  timestamp: uint64
  fileSize: uint64
  metadata: SaveMetadata (摘要)
```

#### 平台实现

| 平台 | 后端实现 | 特性 |
|------|----------|------|
| **Steam Cloud** | `SteamCloudSaveBackend` | Steamworks SDK，自动同步，配额 100MB/用户 |
| **Epic Online Services** | `EOSCloudSaveBackend` | EOS SDK，Player Data Storage，配额 200MB/用户 |
| **自定义** | `HttpCloudSaveBackend` | HTTP API，自建服务器，无配额限制 |

**Steam Cloud 集成细节**：

```
SteamCloudSaveBackend:
  使用 ISteamRemoteStorage API:
    FileWriteAsync()     → 上传存档
    FileReadAsync()      → 下载存档
    FileDelete()         → 删除云端存档
    GetFileCount()       → 获取云端存档数量
    GetFileSize()        → 获取单个文件大小
    GetQuota()           → 获取配额信息
  
  Steam 自动同步:
    - Steam 在游戏退出后自动上传标记的文件
    - 在游戏启动前自动下载云端文件到本地
    - 我们需要在存档成功后调用 SetSyncFlag() 标记文件待上传
```

#### 冲突解决

当本地和云端都有修改时（多设备交叉游玩），需要冲突解决策略：

```
ConflictResolution 枚举:
  ServerWins        // 云端版本覆盖本地（默认）
  ClientWins        // 本地版本覆盖云端
  ManualMerge       // 弹出 UI 让玩家选择
  AutoMerge         // 自动合并（保留最新的文件，但保留两个存档）
  KeepBoth          // 同时保留两个版本（重命名冲突的存档）
```

**冲突检测**：

```
DetectConflict(localMetadata, remoteMetadata) → bool:
  // 冲突条件：双方 timestamp 不同 且 双方都早于对方（即双方各自独立修改）
  if localMetadata.lastModified > localMetadata.lastSynced &&
     remoteMetadata.lastModified > localMetadata.lastSynced:
     return true
  return false
```

**ManualMerge 流程**：

```
1. 检测到冲突
2. 弹出冲突解决 UI（通常在主菜单/加载界面）
3. 展示:
   - 本地存档信息（时间、游戏时间、关卡、缩略图）
   - 云端存档信息（同上）
4. 玩家选择:
   [保留本地] [保留云端] [两者都保留]
5. 执行选择 → 同步
```

**AutoMerge 实现**：

```
AutoMerge:
  - 比较双方存档的 playTime
  - 保留 playTime 更大（进度更靠后）的存档
  - 将另一个存档重命名为 "{name}_backup_{timestamp}.ductsav"
  - 记录合并日志
```

#### 上传/下载进度

```
CloudProgress:
  phase: CloudPhase
  currentFile: string         // 当前处理文件名
  totalFiles: uint32
  completedFiles: uint32
  currentFileBytes: uint64    // 当前文件总字节数
  transferredBytes: uint64    // 当前文件已传输字节数
  totalBytes: uint64          // 总传输字节数
  
CloudPhase 枚举:
  Idle
  EnumeratingLocal            // 扫描本地存档
  EnumeratingRemote           // 扫描云端存档
  Uploading                   // 上传中
  Downloading                 // 下载中
  ResolvingConflicts          // 处理冲突
  Completed
  Failed
```

---

### 10. 存档验证

#### 加载前完整性检查

```
ValidateSave(filePath: string) → Result<SaveValidationReport>:

SaveValidationReport:
  isValid: bool
  errors: ValidationError[]
  warnings: ValidationWarning[]
  schemaVersion: uint32
  currentSchemaVersion: uint32
  needsMigration: bool
  missingMods: string[]

ValidationError (阻断加载):
  FileNotFound               // 文件不存在
  FileCorrupted              // 文件无法解析（magic 不匹配、截断）
  ChecksumMismatch           // XXH64 不匹配
  HMACVerificationFailed     // HMAC 签名验证失败
  DecryptionFailed           // 密钥错误或数据损坏
  IncompatibleVersion        // 存档版本高于引擎支持的最高版本
  MigrationFailed            // 版本迁移过程中失败
  EntityCountOverflow        // 存档中 Entity 数超出引擎限制
  DependencyMissing          // 存档依赖的 Mod/资源缺失

ValidationWarning (可继续但提示):
  SchemaMigrationRequired    // 需要迁移（可自动处理）
  ModListChanged             // Mod 列表与存档时不同
  LevelFileMissing           // 关卡文件不存在（可能被删除）
  ThumbnailMissing           // 缩略图丢失（不影响游戏）
  LargeFileSize              // 存档文件超过正常大小范围
  SaveTimeInFuture           // timestamp 在系统时间之后（时钟不同步）
  DeltaBaseMissing           // 增量存档的基底存档不存在
```

#### 实体一致性验证

加载后验证 World 状态的一致性：

```
EntityConsistencyCheck:
  1. 引用完整性:
     - 所有 Component 的 Entity 引用是否指向存在的 Entity
     - 父-子 Entity 关系是否有效
     - 检查重复 persistent Entity ID
     - 确认没有 runtime EntityHandle、record index 或 cached handle 泄漏进持久数据
  
  2. 组件完整性:
     - 必需的 Component 是否存在（如每个 Entity 必须有 Transform）
     - 互斥的 Component 是否同时存在
  
  3. Singleton 完整性:
     - 必需的 Singleton 是否存在（如 GameTime、WorldSettings）
  
  4. 数值合理性:
     - Transform 的 scale 是否在合理范围（非零、非 NaN/Inf）
     - 数值字段是否在预期范围内
  
  5. World 结构完整性:
     - Physics Collision World 与 Visual World 的 Entity 是否一致
     - NavMesh Agent 的 Entity 是否有效
```

#### 部分损坏恢复

当检测到部分数据损坏时，尽可能恢复可用数据：

```
PartialRecovery 策略:
  1. Entity 级别:
     - 跳过损坏的 Entity（记录日志）
     - 下一个有效 Entity 继续恢复
  
  2. Component 级别:
     - 跳过一个 Entity 中损坏的 Component
     - 用该 Component 的默认值替换
     - 记录的 Entity 继续恢复其他 Component
  
  3. Singleton 级别:
     - 损坏的 Singleton 使用默认值
     - 关键 Singleton（GameTime）损坏 → 整份存档标记为不可恢复
  
  4. 恢复后:
     - 生成 RecoveryReport（哪些 Entity/Component 被跳过）
     - 弹出警告对话框通知玩家
     - 允许玩家选择"继续（可能丢失部分数据）"或"取消加载"
```

---

### 11. 版本迁移管线

存档版本与引擎版本独立演进。迁移管线将旧版存档数据转换为当前引擎可理解的格式。

#### Schema Version

```
SaveSchemaVersion: 1 (独立于引擎版本)

// 版本号递增规则：
// - 添加新字段 → 小版本号 +1（向后兼容，迁移时用默认值）
// - 重命名/移除字段 → 大版本号 +1（需要迁移规则）
// - Component 结构变更 → 大版本号 +1（需要迁移规则）
```

#### 迁移规则

```
Migration Rule:
  v1 → v2: Transform 增加了 scale 字段 → DefaultValue(float3(1,1,1))
  v2 → v3: HealthComponent 改名为 VitalComponent → Alias("Health", "Vital")
  v3 → v4: float → double 精度的 Inventory weight → UpgradeFunc

MigrationManager:
  rules: MigrationRule[] (按版本号有序)

MigrationRule:
  fromVersion: uint32
  toVersion: uint32
  description: string            // 人类可读的迁移描述
  migrateFn: (SaveData) → Result<SaveData>
  rollbackFn: (SaveData) → Result<SaveData>?  // 可选的回滚函数
  isBreaking: bool               // 是否破坏性变更（若迁移失败则存档不可用）
```

链式迁移：`v1 → v2 → v3 → v4`

#### 迁移规则注册

```
// C++ 注册示例
MigrationManager::Register(MigrationRule{
    .fromVersion = 1,
    .toVersion = 2,
    .description = "Added Vector3.scale field, default to (1,1,1)",
    .migrationFn = [](SaveData data) -> Result<SaveData> {
        for (auto& entity : data.entities) {
            for (auto& comp : entity.components) {
                if (comp.type == "Transform") {
                    if (!comp.HasField("scale")) {
                        comp.SetField("scale", float3(1.0f, 1.0f, 1.0f));
                    }
                }
            }
        }
        return data;
    }
});
```

#### 迁移管线

```
RunMigrationPipeline(saveData, fromVersion, toVersion):
  1. 查找迁移路径：
     path = FindShortestPath(fromVersion, toVersion, allRules)
     if path.empty() → Error("没有从 v{fromVersion} 到 v{toVersion} 的迁移路径")
  
  2. 创建工作副本（不修改原数据）：
     workingData = saveData.Clone()
  
  3. 链式迁移：
     for each rule in path:
       result = rule.migrateFn(workingData)
       if result.IsErr():
         // 迁移失败 → 尝试回滚
         if RollbackPipeline(workingData, fromVersion, currentVersion).IsErr():
           return Error("迁移失败且回滚失败：{error}")
         return Error("迁移 v{rule.fromVersion}→v{rule.toVersion} 失败：{error}")
       workingData = result.Value()
       workingData.schemaVersion = rule.toVersion
  
  4. 迁移后验证：
     validationResult = ValidateSchema(workingData, toVersion)
     if validationResult.HasErrors():
       return Error("迁移后数据结构无效：{errors}")
  
  5. 返回迁移后的数据
```

#### 回滚机制

```
RollbackPipeline(data, targetVersion, currentVersion):
  // 反向查找回滚路径
  rollbackPath = FindShortestPath(currentVersion, targetVersion, allRollbackRules)
  if rollbackPath.empty():
    return Error("无法回滚到 v{targetVersion}")
  
  for each rule in rollbackPath:
    if rule.rollbackFn == null:
      return Error("v{rule.fromVersion}→v{rule.toVersion} 没有回滚函数")
    result = rule.rollbackFn(data)
    if result.IsErr():
      return Error("回滚失败：{error}")
    data = result.Value()
  
  return data
```

#### 金文件测试

为每个迁移规则创建金文件测试，确保迁移正确性：

```
GoldenFileTest 结构:
  1. 手动创建一个 v{N} 版本的有效存档（金文件）
  2. 手动构建迁移后的 v{N+1} 预期结果
  3. 测试: RunMigration(v{N} 金文件) == v{N+1} 预期结果
  
  存储位置: tests/unit/data/save_migration/
    v1_basic.ductsav            # v1 金文件
    v1_to_v2_expected.ductsav   # v1→v2 预期结果
    v2_with_health.ductsav      # v2 金文件
    v2_to_v3_expected.ductsav   # v2→v3 预期结果
    ...

测试用例:
  TEST_CASE("Migration v1→v2: Transform.scale default") {
    auto v1Data = LoadGoldenFile("v1_basic.ductsav");
    auto expected = LoadGoldenFile("v1_to_v2_expected.ductsav");
    auto result = MigrationManager::Migrate(v1Data, 1, 2);
    REQUIRE(result.IsOk());
    CHECK(SaveDataEquals(result.Value(), expected));
  }
```

#### 迁移失败处理

| 场景 | 行为 |
|------|------|
| 找不到迁移路径 | 错误"存档版本太旧，无可用迁移路径" |
| 迁移执行异常 | 回滚到迁移前状态 + 错误日志 + 保留原存档文件不变 |
| 迁移后验证失败 | 回滚 + 错误日志 + 标记存档为"需要手动修复" |
| 回滚也失败 | 保留迁移中间数据（*.migration_tmp）+ 致命错误通知玩家联系支持 |

---

### 12. 检查点系统

检查点是轻量级的中间存档，用于快速保存玩家进度和在死亡后恢复到最近的安全点。

#### 检查点类型

| 类型 | 触发方式 | 数据范围 | 典型场景 |
|------|----------|----------|----------|
| **Auto Checkpoint** | 玩家进入触发区域 | Player + 区域状态 | 关卡中途的安全点 |
| **Manual Checkpoint** | 玩家手动激活（如篝火/存档点） | Player + 世界状态摘要 | 主动存档点 |
| **Level Transition** | 关卡切换时 | 全量（等同于全量存档） | 加载新地图后 |
| **Boss Entrance** | Boss 战区域入口 | Player + Boss 状态 | Boss 战斗重试 |
| **Quick Resume** | 应用挂起/退出时 | 全量 | 快速恢复（主机特性） |

#### 检查点组件

```
Component Checkpoint:
  checkpointID: string            // 唯一标识符
  displayName: string             // 显示名称（如 "暗影森林入口"）
  position: float3                // 重生位置
  rotation: quat                  // 重生朝向
  isActivated: bool               // 是否已被激活
  isOneShot: bool = false         // 是否只能激活一次
  activationRadius: float = 2.0   // 触发半径（米）
  respawnPriority: int = 0        // 重生优先级（数值越大越优先）
  customData: map<string, variant> // 蓝图可写自定义数据
  linkedCheckpoints: string[]     // 关联的其他检查点 ID（用于网络/剧情）
```

#### 检查点保存范围

```
CheckpointSaveScope:
  scopeType: CheckpointScope
  
CheckpointScope 枚举:
  PlayerOnly          // 仅保存 Player Entity（默认，最小最快）
  PlayerAndRegion     // Player + 当前区域的所有 Entity
  PlayerAndWorld      // Player + 全局状态（如天气、时间）
  FullWorld           // 完整存档（等同于全量存档，用于重要节点）
```

**PlayerOnly 范围保存内容**：
- Player Entity（位置、旋转、速度）
- Player 的 Health/Mana/Stamina Component
- Player 的 Inventory Component
- Player 的 Equipment Component
- Player 的 ActiveQuests Component
- 全局 QuestProgress Singleton（保证任务状态不丢失）

#### 触发流程

```
1. 玩家进入 Checkpoint 触发区域:
   a. 检测 OnTriggerEnter 事件
   b. 检查 Checkpoint.isActivated（若已激活且 isOneShot，则跳过）
   c. 设置 Checkpoint.isActivated = true
   d. 根据 CheckpointSaveScope 保存对应范围的数据到检查点槽位
   e. 播放视觉/音效反馈（如火焰点燃、光束升起）
   f. 触发脚本事件 OnCheckpointActivated(checkpointID)

2. 玩家死亡:
   a. 死亡动画播放
   b. 查找最近激活的 Checkpoint（按 respawnPriority 排序）
   c. 从检查点存档恢复数据（不显示 Loading Screen，快速恢复）
   d. 设置 Player.position = checkpoint.position + 小偏移（防止卡几何体）
   e. 重置 Player 状态到存档时的快照
   f. 触发 OnRespawn 事件
```

#### 重生逻辑

```
Respawn(deadEntity: Entity):
  1. 查找重生点:
     checkpoint = FindBestRespawnPoint(deadEntity)
     // 优先级: respawnPriority 最高 > 最近激活 > 最近距离
  
  2. 加载检查点数据:
     checkpointData = LoadCheckpoint(checkpoint.checkpointID)
  
  3. 确定重生位置:
     spawnPos = checkpoint.position + float3(0, 1.5, 0)  // 略微抬高
     
     // 安全位置检测（射线检测向下找地面）
     if Physics.Raycast(spawnPos, -up, groundDistance, collisionMask):
       spawnPos.y -= groundDistance - 0.1  // 放在地面上
     else:
       spawnPos = checkpoint.position  // fallback 到检查点位置
  
  4. 恢复实体:
     entity.position = spawnPos
     entity.rotation = checkpoint.rotation
     ResetHealth(entity)
     ResetBuffs(entity)
  
  5. 死亡惩罚（可选，由游戏设计决定）:
     - 扣除货币/经验值
     - 敌人重新生成（但 Boss 不恢复血量）
     - 已收集的物品保留
```

---

### 13. 异步存档架构

#### 整体数据流

```
主线程（Game Loop）:
  │
  ├─ [帧 N] 触发 Save 请求
  │    └─ 创建 WorldSnapshot (move-only, ~1ms)
  │       └─ 将 WorldSnapshot 推入 SaveJobQueue
  │
  ├─ [帧 N+1 ... N+K] 游戏继续运行
  │
  └─ [帧 M] 收到 SaveCompleted 回调
       └─ 更新存档索引、通知 UI/脚本

Worker 线程:
  │
  ├─ 从 SaveJobQueue 取出 WorldSnapshot
  ├─ BinaryWriter 序列化 → ByteBuffer
  ├─ zstd 压缩
  ├─ AES-256-GCM 加密（可选）
  ├─ XXH64 checksum
  ├─ File I/O（写入 .tmp，fsync，rename）
  └─ 推送 SaveResult 到主线程回调队列
```

#### 内存预算

存档过程中的内存使用：

```
Memory Budget 估算（对于包含 50,000 个 Entity 的典型场景）:
  
  WorldSnapshot:           ~2 MB   (Entity ID 索引 + Component 索引)
  序列化缓冲区:            ~50 MB  (所有 Component 数据的原始二进制)
  压缩缓冲区:              ~15 MB  (zstd 压缩后，典型压缩比 3:1)
  加密缓冲区:              ~15 MB  (原地加密，无额外分配)
  文件写入缓冲区:          ~1 MB   (缓冲 I/O)
  
  峰值内存: ~50 MB（序列化时）
  稳态内存: ~15 MB（压缩后）
  
  优化策略:
    - 流式序列化：一次只序列化 1000 个 Entity，分批压缩
    - 阈值检查：若峰值内存 > 可用内存的 30%，降级为同步全量存档
```

#### 并发控制

```
SaveJobQueue:
  capacity: 1              // 同一时间最多 1 个待处理存档任务
  state: Idle | Pending | InProgress
  
  状态转换:
    Idle → Pending (新任务入队)
    Pending → InProgress (Worker 线程取出)
    InProgress → Idle (任务完成或失败)
    Pending → Pending (新任务入队，旧任务被覆盖)  // 去重：替换旧任务
```

**去重策略**：如果在存档进行中触发新的存档请求，旧的 Pending 任务被新的替换（只保留最新状态）。这适用于"连续触发两次快速存档"的场景。

---

### 14. 错误处理策略

按照 `01-core/error-policy.md` 规范：

| 场景 | 处理 |
|------|------|
| 存档文件不存在 | `Result<SaveMetadata>::Err(ErrorCode::NotFound, "存档文件不存在")` |
| 文件权限不足（无法写入） | `Result<void>::Err(ErrorCode::FileAccessDenied, "无法写入存档文件：{path}")` |
| 磁盘空间不足 | `Result<void>::Err(ErrorCode::StorageFull, "磁盘空间不足，至少需要 {required} 字节")` |
| Magic 不匹配 | `Result<SaveData>::Err(ErrorCode::FileCorrupted, "不是有效的存档文件（magic 不匹配）")` |
| 校验和不匹配 | `Result<SaveData>::Err(ErrorCode::ChecksumMismatch, "存档文件损坏（校验和不匹配）")` |
| HMAC 验证失败 | `Result<SaveData>::Err(ErrorCode::TamperDetected, "存档被篡改或密钥错误")` |
| AES 解密失败 | `Result<SaveData>::Err(ErrorCode::DecryptionFailed, "存档解密失败：{openssl_error}")` |
| 版本不兼容 | `Result<SaveData>::Err(ErrorCode::IncompatibleVersion, "存档来自更新版本 v{ver}，当前引擎支持最高 v{current}")` |
| 迁移规则缺失 | `Result<SaveData>::Err(ErrorCode::MigrationPathNotFound, "找不到从 v{from} 到 v{to} 的迁移路径")` |
| 迁移执行失败 | `Result<SaveData>::Err(ErrorCode::MigrationFailed, "迁移 v{from}→v{to} 失败：{reason}")` + 回滚 |
| 云同步证书过期 | `Result<void>::Err(ErrorCode::AuthExpired, "需要重新登录以访问云存档")` |
| 云同步网络错误 | `Result<void>::Err(ErrorCode::NetworkError, "云存档同步失败：{http_error}")`，本地存档不受影响 |
| 增量存档基底丢失 | `Result<void>::Err(ErrorCode::DeltaBaseMissing, "增量存档的基底存档不存在，无法加载")` |
| Worker 线程异常 | 存档标记为失败 + `DUCT_LOG_ERROR`，主线程通过回调获知失败 |
| JSON 解析失败（索引/配置） | `Result<PlayerProfile>::Err(ErrorCode::FileCorrupted, "配置文件损坏：{parse_error}")` + 重建默认配置 |
| 加密库初始化失败 | `Fatal("SaveSystem", "加密库初始化失败")` — 无加密功能则无法保证数据安全 |

**调试构建中的额外检查**：
- 存档文件写入后立即读取验证（来回写测试）
- 断言校验：Entity 计数一致性、Component 类型注册表完整性
- 迁移管线在 Debug 模式下自动运行金文件测试

---

### 15. 线程安全保证

| 组件 | 线程约束 | 说明 |
|------|----------|------|
| WorldSnapshot 创建 | 主线程 only | ECS World 遍历必须在主线程 |
| BinaryWriter 序列化 | Worker 线程 | 操作的是快照副本，无竞争 |
| zstd 压缩 | Worker 线程 | 无共享状态 |
| AES 加密 | Worker 线程 | 无共享状态（可并行） |
| 文件 I/O | Worker 线程 | 使用 VFS，自带线程安全 |
| SaveJobQueue | SPSC lock-free | 主线程 push，Worker 线程 pop |
| 存档索引读写 | 主线程 only | 写延迟到存档完成回调，读仅在主线程 |
| 云同步 | Worker 线程 | 独立于本地存档管线 |
| 缩略图 Readback | 渲染线程 → Worker 线程 | GPU→CPU 传输后交给 Worker 编码 |
| PlayerProfile 读写 | 主线程 only | 配置切换仅发生在菜单/启动时 |

**核心原则**：主线程仅做"提交存档任务"和"处理完成回调"；所有重计算（序列化、压缩、加密、I/O）都在后台线程。这保证了存档过程对帧率零影响。

---

## 设计决策

| 决策 | 理由 |
|------|------|
| 二进制 + zstd 压缩 | 体积小、加载快、适合大世界 |
| 存档版本独立管理 | 与反射的 Per-Property Version 配合，精细兼容 |
| 自动存档 + 手动存档 | 防丢失 + 玩家自由 |
| 存档元数据含缩略图 | 存档选择界面更友好 |
| 分层保存（全量/检查点/增量） | 全量慢但完整，检查点快但轻量，增量兼顾速度与完整性 |
| 异步快照-序列化-写入管线 | 消除存档过程的帧停顿（hitch），主线程 < 1ms |
| AES-256-GCM 加密 | 硬件加速、认证加密、反篡改、行业标准 |
| HMAC + Checksum + GCM Tag 三重验证 | 分层防护：防损坏、防篡改、防密钥错误 |
| 增量/差分存档 + 压紧 | 大世界频繁存档时不占满磁盘、不拖慢 I/O |
| 云存档抽象后端 | 支持 Steam、EOS 和自建服务器，统一接口 |
| 冲突解决可选策略 | 不同游戏对跨设备同步有不同需求（单机 vs 在线） |
| 玩家配置与游戏存档分离 | 设置/键位是账户级别的，不应随存档切换而改变 |
| 存档索引（save_index.json） | 避免枚举时解析所有存档文件，加速存档列表加载 |
| 金文件迁移测试 | 确保迁移规则正确性，防止版本升级破坏玩家存档 |
| Entity/Component 级容错恢复 | 部分损坏不导致全部丢失，最大化数据可恢复性 |
| SPSC 存档队列 + 去重 | 防止连续快速存档堆积 Worker 线程，保证只有最新状态被保存 |
| 检查点分级范围（PlayerOnly ~ FullWorld） | 灵活平衡保存速度和恢复完整性 |
| App Suspend 同步保存 | 应用终止前不可能等待异步完成，牺牲帧率保全数据 |
| 缩略图异步渲染 | GPU Readback 本身是异步的，不阻塞主渲染管线 |
| SaveFile 自包含 | 每个存档文件独立、完整（增量除外），无需外部索引即可解析 |

---

## 被依赖

- `13-runtime-ui.md` — 存档选择/管理 UI、Loading Screen UI、云存档冲突解决 UI
- `10-scripting.md` — 脚本触发存档/读档、检查点激活事件、OnSaveCompleted/OnLoadCompleted 回调
- `11-editor.md` — 编辑器存档管理、编辑器 Play Mode 存档隔离、检查点编辑器工具
- `05-scene-world.md` — World 序列化接口（World::TakeSnapshot、World::RestoreFromSnapshot）
- `12-application.md` — Game Loop 中的自动存档触发器、App Suspend 处理
- `30-debugging.md` — 开发期存档可视化、存档内容检查器、迁移调试工具
- `33-steam-integration.md` — Steam Cloud 后端实现（Phase 7+ 计划）
