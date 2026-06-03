# Batch 2 — 身份地基 + 持久格式不变量

> Wave 2｜类别 FIX/HARDEN｜范围 IG-001 / IG-020 / IG-021 / IG-033 / IG-057 + IG-058 / IG-059｜依赖：Batch 0｜建议分支 `foundation/batch-2-identity`
> **本 batch 最大，拆成三个 PR，按序合并**：
> - **2a-i 源身份地基**（IG-001/020/033/057 source 侧）：强类型 ID、`.ductmeta` sidecar、asset database 索引化。**不需要 SHA，不派生/记录 `ArtifactId`**（只预先建立 `ArtifactId` 强类型，供 2a-ii 复用）。
> - **2a-ii 产物身份派生**（IG-021/057 artifact 侧）：SHA-256、`ArtifactId` 确定性派生、源内容哈希、importer profile。**依赖 2a-i**。
> - **2b 持久格式不变量 + type hash 防碰撞**（IG-058/059）：与 2a 独立，可并行。
> 重点（plan §2）：**不是把现有 key 做成确定性，而是先把身份契约改对，再确定性派生。**
> 前置标准：S1（持久格式）、S2（身份：AssetId vs ArtifactId）。

---

## PR 2a — 身份地基（共享背景，拆 2a-i / 2a-ii 实施）

### 现状（实测）
- `tools/asset_database/asset_database.cpp:138-142` `EntryKey(sourcePath, kind, slot, outputPath)` —— **outputPath 进了身份键**。
- 用于：去重校验 `:193`、查找 `:265-275`（`entry.latestOutputPath == normalizedOutput`）、存储 `:283`。
- 新建走 `:278 entry.assetId = duct::core::GenerateGuidV4();` —— **随机**。
- `AssetDatabaseEntry`(`asset_database.h:19-26`)：`assetId / sourcePath / kind / slot / typeName / latestOutputPath`。schema 常量 `asset_database.h:17 kAssetDatabaseSchemaVersion = 1`，校验 `:343-347`，JSON 读 `:354-363`、写 `:413-422`。
- sidecar 身份耦合输出名：`material_asset_output.cpp:175-189 MakeSidecarOutputPath`（stem+slot+ext），喂给 `FindOrCreateAsset`(`:247-251` 纹理 / `:287-291` 材质)。
- 导入器 CLI（`main.cpp:432-465`）只有 `--input/-o/--asset-db/--force`；**无 importer profile / source hash**（grep 确认）。mesh AssetId 在 `main.cpp:500-510`。
- `AssetId = Guid`(`engine/core/identity/asset_id.h:7`)；`GenerateGuidV4`(`guid.cpp:34-42`)。

### 决策（共享背景）：两类 ID，生成方式不同

> **关键纠正（OVR-000 + `docs/standards/stable-guid-identity.md`）：`AssetId` 绝不能从 path 派生。** "用 path hash 作为 `AssetId`" 是标准点名的**反面教材**。path 只是 **mutable locator**，不是身份。

- **`AssetId`（source/project 身份）= 持久在源文件旁的 `.ductmeta` sidecar、随文件走、铸一次随机 v4 复用**。→ **2a-i** 实现。
- **`ArtifactId`（cook 产物身份）= 确定性派生** `= Derive(AssetId + sourceContentHash + importerProfile + subassetKey + platform)`（可复现烘焙，IG-057 对**产物**的诉求）。→ **2a-ii** 实现。
- 两者必须是**强类型，编译期不可互换**（→ 2a-i 建立类型机制）。

---

## PR 2a-i — 源身份 sidecar + 强类型 + DB 索引化

> 范围 IG-001 / IG-020 / IG-033 / IG-057(source 侧)｜**不需要 SHA，只定义 `ArtifactId` 强类型，不派生/记录产物身份**｜建议分支 `foundation/batch-2a-i-source-identity`

### 2a-i.1 强类型 ID（先建类型机制，2a-ii 复用）
实测 `asset_id.h:7 using AssetId = Guid;`。若再 `using ArtifactId = Guid;` 则可隐式互换，分离形同虚设。
- 引入 phantom-tag：`template <class Tag> struct TypedGuid { duct::core::Guid value; /* explicit 构造/访问，无隐式 Guid 转换 */ };`
- `TypedGuid` 必须保留当前 `Guid` 使用所需的基本能力：`Null()` / `IsNull()` / `operator==` / 显式 `ToGuid()` 或 `.value` 边界访问；同时提供 `TypedGuidHash<Tag>`，让 `AssetIdHash` / `ArtifactIdHash` 不退回裸 `GuidHash`。
- 文件组织建议：新增 `engine/core/identity/typed_guid.h`；`asset_id.h` 定义 `AssetId` / `AssetIdHash`；新增 `artifact_id.h` 在 2a-i 先定义 `ArtifactId` / `ArtifactIdHash`（派生函数留 2a-ii 填）。
- `using AssetId = TypedGuid<struct AssetIdTag>;`、`using ArtifactId = TypedGuid<struct ArtifactIdTag>;`。
- 二者无隐式转换；把 `ArtifactId` 传进要 `AssetId` 的 API **编译失败**。
- 代价：`AssetId` 现作裸 `Guid` 广泛使用，改强类型触碰调用点——**地基期一次性付**。`Guid`↔`AssetId` 显式转换集中在序列化/DB 边界（落盘仍 16 字节 Guid）。

### 2a-i.2 源 meta sidecar（`.ductmeta`）—— 身份随文件走
让 `AssetId` 跨移动/改名稳定的**正规 foundation**（对标 Unity `.meta`）。
- **位置**：`<sourcePath>.ductmeta`，紧挨源文件，随源文件移动/提交（VCS）。
- **格式**：JSON 文本。**持久格式 → 受 S1 约束**：带 `metaVersion`，不支持版本**明确报错**（不双读、不迁移），有 golden fixture。
  ```json
  { "metaVersion": 1,
    "assetId": "<uuid>",
    "subassets": { "material:0": "<uuid>", "albedo:0": "<uuid>" },
    "checksum": "crc32:<8-hex>" }
  ```
  （import settings/profile 未来可扩进此文件；本轮只放**身份**。）`checksum` 用现有 `duct::core::Crc32` 计算，输入为排除 `checksum` 字段后的 canonical JSON payload（固定字段顺序、subassets key 排序、UTF-8 字节）。读取时重算，不一致 → 明确错误；这让 `.ductmeta` 满足 S1 的完整性要求。
- **权威与流程**：导入前 `LoadOrCreateSourceMeta(sourcePath)`：存在且合法 → 读 `assetId`+`subassets` 复用；缺失 → 铸 `assetId`+所需 subasset id，**durable 写出**。不要直接依赖 `tools/asset_importer/main.cpp` anonymous namespace 里的 `FinalizeOutputFile`；把 tmp + no-clobber/replace rename 语义抽到 tool-side shared helper，或在 source-meta 模块实现等价原子写入。
- **子资产**（材质/纹理）：`AssetId` 存父 sidecar 的 `subassets` 表，key = `semanticSubassetKey`（`"material:0"`/`"albedo:0"`，**不用** `MakeSidecarOutputPath` stem），各铸一次复用（修 IG-020）。**不派生。**
- **重复检测（S5，不静默）**：两 sidecar 持相同 `assetId` → **硬错误 + 诊断**（两个冲突源路径）。自动 re-mint 属 editor 行为，DEFER。
- **缺 sidecar 策略**：缺失 = 新身份 → 铸新写出（删 `.ductmeta` = 丢身份，Unity 同语义）。**绝不**从 DB path 复活旧 id。

### 2a-i.3 asset_database 退化为索引（v1→v2，source 侧）
身份权威搬到 sidecar，DB 不再铸/存权威身份，成为可重建索引。
- DB 记录（本 PR 阶段）：`assetId(来自 sidecar) / kind / sourcePath(locator, mutable) / subassetKey / typeName / latestOutputPath(metadata)`。（artifact 专属字段 contentHash/profile/platform/artifactId 在 **2a-ii** 加。）
- **`EntryKey` 移除 `latestOutputPath`**（IG-001）。`kAssetDatabaseSchemaVersion = 2`；load 时 v1 **明确报错**（`:343-347` 改 message，不双读——S1）。JSON 读/写（`:354-363`/`:413-422`）按新字段 + 强类型边界转换更新。
- API：`ResolveSourceAssetId(sourcePath) -> AssetId`、`ResolveSubassetId(sourcePath, semanticSubassetKey) -> AssetId`（内部 `LoadOrCreateSourceMeta`）。原 `FindOrCreateAsset` 的"按 output path 铸/查"语义**删除**；`:278 GenerateGuidV4()` 从 DB 移到 sidecar mint 路径。
- 调用点：`material_asset_output.cpp:247-251/287-291`、`main.cpp:500-510` 先 `Resolve*` 拿持久身份；`MakeSidecarOutputPath` 降级为"只决定 output 路径"。本 PR 阶段产物记录仍以 `latestOutputPath` 作 metadata（按 AssetId+subasset 归档），ArtifactId 留 2a-ii。
- **随机 v4 边界**：`GenerateGuidV4` 仅 (a) sidecar 首次铸 source/subasset ID、(b) 临时/编辑器会话。

### 锁定门禁（2a-i）
- 契约/类型/格式用例：`tests/unit/tools/test_asset_database.cpp` + 新建 `test_source_meta.cpp`（CMake `tests/unit/tools/CMakeLists.txt:14-25`，LABELS `asset-identity`/`persistence`）。
- 落盘/导入器二进制用例（move-stability / DB-rebuild / 缺-sidecar / 重复-id）：导入器集成测试（参照 `tests/integration/tools/test_asset_importer_cli.cpp`，LABELS `"integration;tools;asset-identity"`，用 `TempDir`）。测试必须先把 committed fixture 复制到 temp source 目录，再导入；不要把 `.ductmeta` 写到仓库 fixture 旁。

清单：
- **删除/改写** `TestDifferentOutputPathGetsDifferentIds`(`:70-95`，IG-033) → 断言**改 output path → `AssetId` 不变**；同样改写 `TestDuplicateSourceKindSlotOutputRejected`/`TestSameSourceKindSlotDifferentOutputAccepted`（`:214-225`）。
- **move-stability（sidecar 核心证明）**：导入拿 `AssetId` → 源文件 + `.ductmeta` 一起移到新路径 → 再导入 → **同一 `AssetId`**。
- **DB 重建**：删 DB 保留 sidecars → 重建 → `AssetId` 不变。
- **重复 `assetId`** → 明确报错；**缺 sidecar** → 铸新（不从 DB path 复活）。
- **AssetId 复用**：同一 source 重复导入 → 同一持久 `AssetId`。
- **强类型**：`static_assert(!std::is_convertible_v<ArtifactId, AssetId>)`；误传应编译失败。
- **sidecar 格式 S1**：`.ductmeta` golden 回读一致；未知 `metaVersion` 报错；checksum 不一致报错；v1 asset db 报错。

### 验收（2a-i）
- [ ] `AssetId` 不由 path 派生；权威在 `.ductmeta`，path 仅 locator（OVR-000 / stable-guid-identity）。
- [ ] **move-stability**：源 + `.ductmeta` 移动/改名后 `AssetId` 不变。
- [ ] 删 DB 保留 sidecar 重建 → `AssetId` 不变。
- [ ] 改 output path → `AssetId` 不变；重复导入复用持久 `AssetId`。
- [ ] 重复 `assetId` 报错；缺 sidecar 铸新（不复活）。
- [ ] `AssetId`/`ArtifactId` 强类型、编译期不可互换。
- [ ] `latestOutputPath` 不在任何 identity/locator key 的哈希里；`TestDifferentOutputPathGetsDifferentIds` 已删/改。
- [ ] `.ductmeta` / asset db 版本不支持均报错；`.ductmeta` checksum 不一致报错；`.ductmeta` 有 golden。

---

## PR 2a-ii — 产物身份 ArtifactId + SHA-256 + 内容哈希

> 范围 IG-021 / IG-057(artifact 侧)｜**依赖 2a-i**（用其 `AssetId`、`ArtifactId` 类型、DB 索引）｜建议分支 `foundation/batch-2a-ii-artifact-identity`

### 2a-ii.1 SHA-256 原语
实测 `engine/core/hash/` 无 SHA（只有 CRC32+FNV）。新增无依赖 `engine/core/hash/sha256.h/.cpp`（~150 行）。用于 (a) 源内容指纹、(b) ArtifactId 派生。

### 2a-ii.2 ArtifactId 确定性派生
- 扩展 2a-i 建好的 `engine/core/identity/artifact_id.h`：`inline constexpr Guid kArtifactIdNamespace = {...};` + `auto DeriveArtifactId(AssetId, contentHash, profile, subassetKey, platform) -> ArtifactId;`。
- `ArtifactId = Duct deterministic GUID`：`truncate128(SHA256(domain-separated structured bytes))`，设置 RFC variant + documented custom/version-8 位。**不要称为 RFC UUIDv5**（UUIDv5 是 SHA-1）；这里使用 SHA-256 是项目自定义确定性 GUID。
- 派生输入必须用结构化字节编码，不能用 `"|"` 拼字符串：固定字段 tag + little-endian 长度 + payload（`AssetId` 16 bytes、`sourceContentHash` 32 bytes、profile/subasset/platform UTF-8 bytes）。这样 profile/subasset 里出现分隔符也不会造成同字节串歧义。
- `AssetId` 来自 2a-i 的 sidecar 解析，**不是 path**。

### 2a-ii.3 内容哈希 + importer profile + 平台
- `sourceContentHash`：导入器对源文件内容算 SHA-256。
- `importerProfile`：默认字符串 `"gltf-default-v1"`，CLI 加可选 `--importer-profile`（满足 IG-021，无需完整 profile 系统）。
- `platform`：先固定 `"pc"`（PC-only），留参数位。

### 2a-ii.4 DB artifact 记录 + API
- DB 记录加 artifact 字段：`artifactId / sourceContentHash / importerProfile / platform`（2a-i 已建索引骨架）。artifact 键 = `(assetId, contentHash, profile, subassetKey, platform)`；`latestOutputPath` 仍仅 metadata。
- `RecordArtifact(assetId, contentHash, profile, platform, outputPath) -> ArtifactId`（派生 + 写 DB 索引）。`main.cpp`/`material_asset_output.cpp` 在 `Resolve*` 之后调用。

### 锁定门禁（2a-ii）
新增用例（LABELS `asset-identity` / `golden`）：
- **可复现**：同一 (assetId+内容+profile+platform+subasset) → 同一 `ArtifactId`，跨进程一致（committed 期望值 golden）。
- **输入敏感**：改 importer settings / 源内容 / platform → `ArtifactId` 变，而 `AssetId` **不变**。
- SHA-256 已知向量测试（标准测试向量）。

### 验收（2a-ii）
- [ ] `ArtifactId` 从 `AssetId + 内容 + profile + platform + subasset` 确定性派生，跨进程可复现。
- [ ] 改 settings/内容/platform → 只 `ArtifactId` 变，`AssetId` 不变。
- [ ] SHA-256 通过标准测试向量；`sourceContentHash` 用其计算。
- [ ] `ArtifactId` 不由 path 派生；无 `kAssetIdNamespace`。

---

## PR 2b — 持久格式字节序不变量 + type hash 防碰撞

### 2b-1 字节序不变量（IG-058，S1）
实测：`binary_writer.cpp:47-68` `WriteU16/32/64` 手写小端位移；`scene_serializer.cpp:29` 魔数 `0x304E4353`、`AppendU32/ReadU32:38-73` 手写小端；`<bit>` 未 include；format version 在 `binary_writer.h:18`。

改动：在 `binary_writer.cpp`、`binary_reader.cpp`、`scene_serializer.cpp` 顶部各加：
```cpp
#include <bit>
static_assert(std::endian::native == std::endian::little,
              "Duct persistent binary format is little-endian (PC-only). See docs/standards/versioned-persistent-format.md");
```
（C++20 已启用，`std::endian` 可用。）在 `docs/standards/versioned-persistent-format.md` 写明该不变量。**不做** endianness tag + swap 双模式。

锁定门禁：新建 `tests/unit/serialization/test_binary_format_endianness.cpp`（LABELS `"unit;golden;persistence"`）——提交一份**已知字节 golden blob**（手写 byte 数组），用当前 reader 读出预期值，回写比对字节一致。模式参照 `test_type_name_stability.cpp:63-99` 的 golden bytes 写法。

### 2b-2 type hash 防碰撞（IG-059）
实测精确机制：
- `type_registry.cpp:24-32` 已拒绝重复 hash **和**重复 name（各自 1:1）。
- 但 `reflection_macros.h:54 if (registry.Contains(StaticTypeHash())) return Ok();` 在注册前 short-circuit——**两个不同 name 撞同一 hash 时，第二个被当成"已注册"静默跳过**，`RegisterComponent` 的 name 检查根本没机会跑。这是真碰撞被吞的点。
- reader：`binary_reader.cpp:88-106` 读出 name 存进 `typeTable`，但 `:146-158` 解析时 `GetComponentType(typeEntry.typeHash)` **只按 hash**，name 不比对。

改动：
1. **注册期**：改 `reflection_macros.h:54` 的 Contains 分支——hash 已存在时，比对已注册 name 与本类型 `StaticTypeName()`；**不一致 → 硬错误**（碰撞），一致才视为幂等跳过。可在 `ReflectionRegistry` 加 `ContainsCompatible(hash, name) -> Result<bool>`（命中且 name 一致=true 幂等；命中但 name 异=Err 碰撞；未命中=false 继续注册），宏改调它。
2. **读取期**：`binary_reader.cpp` 在 `GetComponentType(typeHash)` 拿到 `typeDesc` 后（~`:153`），比对 `typeEntry.typeName`（来自文件）与 `typeDesc.typeName`（来自注册表）；不一致 → `Err`（新增明确 ErrorCode 或复用 `ComponentTypeMismatch`）。on-disk name 已存在，本步只是"用起来"，**不改格式**。

锁定门禁：新建 `tests/unit/serialization/test_type_hash_collision.cpp`（LABELS `"unit;contract;persistence"`）：
- 合成两个不同 name、同一 hash 注册 → 第二个硬错误（可用测试专用类型 + 直接调 registry 注入相同 hash）。
- 构造一个 type table name 与注册 name 不一致的 blob → reader 拒绝。

### 验收（2b）
- [ ] 三个序列化文件有 `static_assert` 小端不变量；`versioned-persistent-format.md` 写明。
- [ ] endianness golden blob 回读+回写一致。
- [ ] 注册期碰撞（不同 name 同 hash）硬错误；幂等重复注册仍 Ok。
- [ ] reader 对 name/hash 不一致样本拒绝。

---

## 命令（2a-i / 2a-ii / 2b 通用）
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -L "unit" --output-on-failure
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -L "asset-identity" -LE "gpu|window|vulkan" --output-on-failure
# 跨编译器（type hash / 持久契约必须跨前端验证）：
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

## 退出条件
身份权威落在 `.ductmeta` sidecar、随文件走、move-stable；`AssetId`(持久)/`ArtifactId`(确定性) 强类型分离落地；DB 退化为可重建索引；持久格式小端不变量 + type hash 防碰撞均有红线；IG-033 旧测试删除。

## 不做（DEFER）
- **editor 自动 move/rename 追踪**：本轮 sidecar 靠开发者/VCS 随文件走即可拿到 move-stability；editor 监测移动并自动搬 `.ductmeta` 是后续 UX，不在本轮。
- **重复 `assetId` 自动 re-mint**：本轮只**响亮报错**；自动消歧是 editor 行为，DEFER。
- 不实现完整 importer profile/settings 系统（只引入默认 profile 字符串 + 可选 CLI 作身份输入；settings 未来可扩进 `.ductmeta`）。
- 不造迁移引擎（`.ductmeta` / asset db 旧版本直接报错，不双读）。
- 不动 IG-002 SceneEntityId（独立条目，地基外）；不实现内容寻址存储/CAS。
