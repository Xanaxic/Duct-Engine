# L6: Save & Load System

## 职责

提供游戏存档与读档：完整世界状态快照、检查点系统、存档文件管理、版本迁移。基于序列化系统（`14-serialization.md`）实现。

## 依赖

- `14-serialization.md` — Entity/Component 序列化
- `04-ecs.md` — World 序列化
- `06-resource.md` — VFS（存档文件存储）
- `02-core-foundation.md` — File I/O、压缩

---

## 存档范围

### 存档内容

| 数据 | 说明 |
|------|------|
| World State | 所有 Entity + Component（Transform、Health、Inventory...） |
| Singleton State | 全局状态（GameTime、Weather、QuestProgress） |
| Player State | 玩家位置、装备、技能 |
| Dynamic Resources | 运行时生成/修改的资源（如 PCG 生成的 Entity） |
| Meta | 存档时间、截图缩略图、游戏版本 |

### 不存档的内容

| 数据 | 原因 |
|------|------|
| Static World Geometry | 从原始资产加载，不存档 |
| Shaders / Materials | 从 Cooked 资产加载 |
| UI State | 从游戏逻辑重建（除非特意设计） |

---

## 存档文件结构

### Save File

```
SaveFile:
  header:
    magic: "DUCT"
    version: uint32
    gameVersion: string (如 "0.1.0")
    timestamp: uint64
    playTime: float (总游戏时间秒数)
    levelName: string
    thumbnail: PNG blob (320×180 截图)
    compressed: bool

  body:
    worldData: CompressedBlob (zstd 压缩的二进制 World 序列化)
    singletonData: CompressedBlob
    customData: map<string, Blob> (Mod/插件自定义数据)
```

### 存档位置

```
Windows: %APPDATA%/DuctEngine/Saves/<GameName>/
Linux:   ~/.local/share/DuctEngine/Saves/<GameName>/

文件命名: save_<slot>_<timestamp>.ductsav
```

---

## Save System 设计

### 存档操作

```
SaveSystem:
  Save(slot: int) → bool
  Load(slot: int) → bool
  Delete(slot: int)
  ListSaves() → SaveMeta[]
  GetLatestSave() → SaveMeta?
```

### 存档流程

```
Save(slot):
  1. 暂停游戏更新（可选，保证一致性）
  2. 标记所有 Entity 为待序列化
  3. 遍历 World:
     for each Entity:
       序列化所有 Component（通过反射）→ BinaryWriter
     包含 Singleton Entity
  4. 截取当前帧作为缩略图
  5. zstd 压缩世界数据
  6. 写入 SaveFile 到磁盘
  7. 恢复游戏更新
```

### 读档流程

```
Load(slot):
  1. 读取 SaveFile
  2. 版本检查：
     if saveVersion < currentVersion → RunMigration(saveData)
     if saveVersion > currentVersion → Error "存档来自更新版本"
  3. zstd 解压
  4. 清空当前 World
  5. 从存档恢复 Entity:
     for each EntityData:
       entity = World.CreateEntity()
       for each ComponentData:
         反序列化 → entity.SetComponent()
  6. 恢复 Singleton
  7. 触发 OnLoad 事件（蓝图/脚本）
```

---

## 版本迁移

存档版本与引擎版本独立演进：

```
SaveVersion: 1 (独立于引擎版本)

Migration Rule:
  v1 → v2: Transform 增加了 scale 字段 → DefaultValue(float3(1,1,1))
  v2 → v3: HealthComponent 改名为 VitalComponent → Alias("Health", "Vital")
  v3 → v4: float → double 精度的 Inventory weight → UpgradeFunc

MigrationManager:
  rules: MigrationRule[] (按版本号有序)

MigrationRule:
  fromVersion: uint32
  toVersion: uint32
  migrateFn: (SaveData) → SaveData
```

链式迁移：`v1 → v2 → v3 → v4`

---

## 检查点系统

检查点是轻量级的中间存档：

```
Component Checkpoint:
  checkpointID: string
  position: float3
  rotation: quat
  isActivated: bool
  customData: map<string, variant> (蓝图可写自定义数据)
```

**触发**：
1. 玩家进入 Checkpoint 触发区域 → 自动存档（到 AutoSave 槽位）
2. 玩家死亡 → `Load(AutoSave)` → 恢复到最近检查点

**检查点保存**：只保存 Player Entity + 关联数据，不全量保存世界。

---

## 设计决策

| 决策 | 理由 |
|------|------|
| 二进制 + zstd 压缩 | 体积小、加载快、适合大世界 |
| 存档版本独立管理 | 与反射的 Per-Property Version 配合，精细兼容 |
| 自动存档 + 手动存档 | 防丢失 + 玩家自由 |
| 存档元数据含缩略图 | 存档选择界面更友好 |
| 分层保存（全量/检查点） | 全量慢但完整，检查点快但轻量 |

---

## 被依赖

- `13-runtime-ui.md` — 存档选择/管理 UI
- `10-scripting.md` — 脚本触发存档/读档
- `11-editor.md` — 编辑器存档管理
