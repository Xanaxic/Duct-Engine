# Duct Engine — 技术债清理与"不留坑"计划

> 制定日期：2026-05-29
> 范围目标：**不推进游戏引擎新功能**，只把*已开发完成*的代码 / 文档 / 杂项里"存在问题、会给后续留坑"的部分修干净。
> 适用前提：以执行时的仓库事实为准（CMake target、CTest 数量、文档数量均需现场查询），不在本计划里固化会漂移的统计数字；分层、错误处理、句柄模型、测试覆盖整体质量良好，本计划只针对**局部问题**。
>
> **当前状态（2026-06-04）**：本文是历史清理计划 / 先行记录，不是当前下一批执行入口。
> 高优先级修复已落地或并入 `industrialization-foundation-plan.md`、
> `industrialization-gap-register.md` 与 `docs/architecture/IMPLEMENTATION_STATUS.md` 跟踪。
> 后续工作以这些现行文档为准。

---

## 0. 指导原则（每条 issue 都按这个分类处理）

把每个问题归到下面**四类之一**，避免把"清理"误做成"开发新功能"：

| 类别 | 含义 | 处理方式 |
|---|---|---|
| **FIX 修复** | 真实正确性 / 一致性 / 契约缺陷 | 现在改 |
| **HARDEN 加固** | v0 简陋实现*保持 v0*，但要"失败响亮 + 文档写清" | 只加护栏，**不实现完整功能** |
| **DOCUMENT 说真话** | 宣称与现实不符 / 设计文档与 as-built 脱节 | 改文档，区分"设计意图"与"当前实现" |
| **DEFER 明确推迟** | 真正的功能（frame graph 编译器、异步加载、timeline 信号量、bindless…） | **本轮不做**，只在文档里标成"未来方向" |

### 最高优先级判据：**"格式/契约稳定性"问题排在最前**

凡是会被**固化进磁盘格式或跨模块契约**的东西（序列化 type hash、二进制校验、ResourceRef 布局），现在数据还少，改动代价低；**一旦未来积累了资产文件再改，就是迁移噩梦**。这类是最典型的"坑"，优先处理。

---

## 1. 工作流总览（按优先级）

| ID | 工作项 | 类别 | 优先级 | 工作量 | 风险 |
|----|--------|------|--------|--------|------|
| **A1** | 反射类型名 → on-disk type hash 稳定性加固 | FIX | 🔴 P0 | M | 中 |
| **A2** | 二进制格式校验和 additive→CRC32（趁数据少） | FIX | 🔴 P0 | S | 低 |
| **D1** | `CLAUDE.md` 三处过期信息更正 | DOCUMENT | 🔴 P0 | S | 无 |
| **A3** | `ResourceRef::cachedHandle` 线程契约 + 序列化不变量显式化 | HARDEN/DOC | 🟠 P1 | S | 低 |
| **B1** | Vulkan 全后端迁移到 `synchronization2`（submit2 + barrier2，已定方案A） | FIX/HARDEN | 🟠 P1 | M | 中 |
| **D2** | 架构文档加"实现状态"层（设计 vs as-built） | DOCUMENT | 🟠 P1 | M | 无 |
| **B2** | Vulkan 重复代码抽取（FindMemoryType / 调试命名） | FIX | 🟡 P2 | S | 低 |
| **B3** | 描述符池固定上限 → 具名常量 + 响亮失败 + 注明 v0 | HARDEN | 🟡 P2 | S | 低 |
| **A4** | `resource_load_queue.cpp` 裸 `assert` → `DUCT_ASSERT` | FIX | 🟡 P2 | XS | 低 |
| **D3** | frame_graph 等处 v0/v1 注释一致性 + as-built 说明 | DOCUMENT | 🟡 P2 | S | 无 |
| **D4** | README 项目状态/范围诚实化 | DOCUMENT | 🟡 P2 | S | 无 |
| **E1** | 防"文档再次腐烂"的自动校验（targets / 测试数） | HARDEN | 🟢 P3 | M | 低 |
| **C1** | `Result<T>` Ok 路径携带 `std::string` 的开销（选做） | FIX | 🟢 P3 | M | 中 |
| **C2** | NOLINT / 抑制项审计 + 错误返回 bool 启发式复查 | DOCUMENT | 🟢 P3 | S | 低 |

> XS≈<1h，S≈半天，M≈1–2天，L≈3+天（按单人专注估）。

---

## 2. 详细方案

### 🔴 A1 — 反射类型名 → on-disk type hash 稳定性

**问题**
`StaticTypeHash()` = `StableTypeHash(QualifiedTypeName<T>())`，而 `QualifiedTypeName` 靠 `constexpr` 解析 `__FUNCSIG__` / `__PRETTY_FUNCTION__` 字符串切片得到类型名。

**证据**
- `engine/serialization/reflection_registry.h:45-73`（`__FUNCSIG__` / `__PRETTY_FUNCTION__` 解析）
- `engine/serialization/reflection_macros.h:47-49`（hash 由 type name 推导）
- 该 hash 写入二进制文件的类型表：`engine/serialization/binary_writer.h:17-22`

**为什么是坑**
本项目同时支持 MSVC / clang-cl / gcc / clang 四套前端。任一编译器升级或新增前端改变签名格式 → 切片逻辑产出**不同的类型名** → type hash 改变 → 旧序列化文件按新 hash 找不到类型 → **静默不兼容**。且不同编译器之间若产出不一致的限定名（如 `struct` 前缀、匿名命名空间表示），跨平台读写也会裂开。

**方案（FIX，不是新功能）**
1. **加编译期自检**：对一组已知类型 `static_assert` 其解析结果等于人工期望值（如 `static_assert(QualifiedTypeName<duct::scene::Transform>() == "duct::scene::Transform")`）。这样一旦哪个编译器格式变了，**编译直接红**，而不是运行期静默错。
2. **锁定现有 normalizer，而不是重写**：`QualifiedTypeName` 已经有 `StripLeadingTypeKeyword()` 去掉 `struct `/`class `/`enum ` 前缀；本项只允许在测试暴露差异时扩展这个 normalizer（如空格归一），不得另起一套字符串切片逻辑。
3. **跨编译器一致性必须落在工具链矩阵上**：普通单机 unit test 只能证明当前编译器，不等于“跨编译器一致”。需要让同一个 `tests/unit/serialization/` 用例在 MSVC/NMake、clang-cl、WSL GCC/Clang（或 CI 等价矩阵）都跑；Windows 本地可用 `.\tools\run_wsl_linux_verification.ps1 -Compiler both` 覆盖 Linux 前端。
4. **显式锚定关键持久化类型，但不得改变既有 hash**：新增宏变体建议为 `DUCT_REFLECT_BEGIN_STABLE(TypeName, "duct::scene::Transform")`（命名可在实现时按本仓库宏风格微调），稳定名 literal 必须使用当前 C++ 限定名格式 `duct::scene::Transform`，不是 dotted name。迁移第一批已持久化核心类型时，稳定名必须与当前 `QualifiedTypeName<T>()` 结果一致，从而保持现有 type hash 不变。
5. **如果未来要改稳定名格式**（例如改成 dotted name），那就是持久化格式变更：必须 bump binary format version，并明确旧文件是拒绝、迁移，还是双读；不得在 A1 里悄悄改变 on-disk hash。
6. 在文档里写明："序列化 type hash 的稳定性契约 = 显式稳定类型名；未显式标注的 `QualifiedTypeName` 只适合非持久化/测试类型或过渡期回退；重命名持久化类型 = 破坏旧文件，必须走格式版本策略"。

**边界（不做）**：不引入 codegen / 不上完整 RTTI 系统。只是给现有宏加护栏。

**验证**：新增 static_assert 编译通过；MSVC/NMake、clang-cl、WSL GCC/Clang（或 CI 等价矩阵）同一批 type-name/hash 测试全绿；写一个"已知字节"金样本文件回读测试，锁定 hash 不漂移。

---

### 🔴 A2 — 二进制格式校验和 additive → CRC32

> **执行状态（2026-05-30）：已完成。** 当前二进制格式为 v2，校验和已升级为 CRC-32/ISO-HDLC（8-byte footer 内 zero-extended），reader 明确拒绝 v1 additive 文件。

**原问题（已修复）**
校验和曾是逐字节累加和。

**原证据**：旧实现位于 `engine/serialization/binary_writer.cpp:174-178`
```cpp
std::uint64_t checksum = 0;
for (... i ...) checksum += static_cast<std::uint64_t>(impl_->buffer[i]);
WriteU64(checksum);
```

**为什么是坑（修复前）**
加法**可交换**：字节重排、对称位翻转都检测不出来；抗损坏能力很弱。现在持久化数据还很少，**正是换格式的最佳时机**——晚了要做格式迁移。

**方案（FIX）**
- 换成 **CRC32**（够用、便宜、查表实现几十行；引擎已无外部哈希依赖，自己写一份放 `engine/core/hash/` 即可，和现有 `stable_type_hash.h` 同目录）。
- **保持现有 8-byte footer 宽度**：写入 `std::uint64_t{crc32}`（高 32 bit 为 0），避免本轮同时改 footer 长度和 checksum 语义；若未来要改 footer schema，再单独 bump。
- **bump 二进制格式版本号**（`binary_writer.h` header version 1→2），并把 reader 版本检查从“只拒绝未来版本”改成“只接受当前版本”。当前 v1 additive 文件必须返回明确 `SchemaVersionMismatch`，不得继续走 CRC 校验后给模糊错误。
- 加用例：篡改 1 字节必须被 CRC 拒绝；版本不匹配返回明确 `ErrorCode`。

**边界（不做）**：不上加密签名 / 不做压缩。只换校验算法 + 版本位。

**验证**：`tests/unit/serialization/` 新增"位翻转检测""版本不匹配"用例；现有序列化测试全绿（含 schema evolution）。

---

### 🟠 A3 — `ResourceRef::cachedHandle` 线程契约 & 序列化不变量显式化

**问题**
`ResourceRef<T>` 含 `mutable ResourceHandle<T> cachedHandle`，且整个结构体被标记为"可序列化布局"（trivially copyable + standard layout）。

**证据**
- `engine/resource/resource_ref.h:13`（`mutable cachedHandle`）、`:30-34`（`kResourceRefSerializableLayout` 整体可平凡拷贝）
- `engine/resource/resource_ref_resolve.h:23-29`（**好消息**：`ResolveRef` 已校验缓存有效性 `IsValid<T>` 并在失效时 `InvalidateCache`，所以"类型混淆"风险已被缓解）
- `engine/scene/serialization/asset_reflection_bridge.h:10-16`（通过 `DeducePropertyType<ResourceRef<T>>() -> PropertyType::AssetId` 让具体组件字段按 `AssetId` 序列化）
- `engine/scene/components/mesh_renderer.cpp:14-22`（`MeshRenderer` 对 `ResourceRef<MeshResource>` / `ResourceRef<MaterialResource>` 做 offset 0 layout guard，并把字段注册进反射）

**为什么是坑（核对源码后修正：不是序列化泄漏，剩余为线程契约 + 注释误导 + materialRef 测试补强）**
1. **线程安全（真实、潜伏）**：`mutable` 缓存在多线程同时 `ResolveRef` 同一个 ref 时是数据竞争。当前加载是单线程，所以是**潜伏坑**——未来谁加了异步加载并默认 `ResourceRef` 线程安全，就会踩。
2. **`cachedHandle` 落盘：实际已被防住，且已有测试覆盖**。核对序列化路径：写端 `binary_writer.cpp:287-290` 对 `AssetId` 字段只 `WriteU64(id.hi)/WriteU64(id.lo)`（仅 16 字节 Guid），**不是 memcpy 整个 `ResourceRef`**；读端 `binary_reader.cpp:442-443` 先 `memset(buffer,0,prop.size)` 再写回 AssetId，所以 **`cachedHandle` 不落盘、roundtrip 后必为 Null**。**该不变量已有单测锁定**：`tests/unit/scene/test_mesh_renderer_serialization.cpp:43-65`（`TestMeshRendererCacheNotSerialized`：写前 `meshRef.CacheHandle({42,5})`，读后断言 `GetCachedHandle().IsNull()`），场景级 `:105-107` 还覆盖了 load 后 meshRef/materialRef 均为 Null。残留问题只剩：(a) `mesh_renderer.cpp:14` 注释 "for memcpy-based serialization" **有误导**——真实路径是字段级 AssetId 提取，不是整体 memcpy；(b) 现有测试只对 **`meshRef`** 显式 `CacheHandle` 后验证清零，**`materialRef` 未被显式塞 cache 再验证**，可补强。

**方案（HARDEN/DOCUMENT，轻量）**
1. 在 `resource_ref.h` 顶部用注释**明确契约**：`ResourceRef` 的缓存是非线程安全的；并发解析需外部同步；序列化只持久化 `assetId`。
2. **不要给 `ResourceRef<T>` 自己新增 `DUCT_REFLECT`**：当前真实路径是 Scene 层用 `DUCT_ASSET_REF_REFLECT(ConcreteResourceType)` 把具体 `ResourceRef<T>` 字段映射成 `PropertyType::AssetId`。本轮应加固这条桥接路径，而不是假设 Resource 模块存在泛型反射注册。
3. **修正 `mesh_renderer.cpp:14` 的误导注释**："for memcpy-based serialization" → 说明实际是字段级 `AssetId`（offset 0）提取，`cachedHandle` 被读端 `memset` 清零、不落盘。
4. **确认并补强已有测试，而非新增**：`test_mesh_renderer_serialization.cpp:43-65` 已锁定该不变量（`meshRef` 显式 `CacheHandle({42,5})` → 读后 `IsNull()`）。本轮只需：(a) 复核该测试仍覆盖；(b) 对 **`materialRef`** 也补一次显式 `CacheHandle` 后清零的断言（当前只显式测了 `meshRef`）。**不要重复造已存在的 roundtrip 测试。**
5. （可选）把 `cachedHandle` 的类型注释成"transient/non-serialized"，或评估是否值得拆成 `ResourceRef`(纯 assetId, 可序列化) + 解析期返回的 `ResolvedHandle`。**但这会动调用点，属于偏重构，本轮只做 1+2+3+4，把拆分记入 DEFER。**

**边界（不做）**：不实现异步加载本身（DEFER）；不强行重构 ResourceRef 拆分（除非低成本）。

**验证**：复核 `test_mesh_renderer_serialization.cpp` 现有用例（含 `TestMeshRendererCacheNotSerialized` 与场景级 `:105-107`）仍全绿；补的 `materialRef` 显式 cache 断言通过；`resource_ref` / scene serialization 现有测试全绿。

---

### 🟠 B1 — Vulkan `synchronization2`：启用却没用

> **执行状态（2026-05-30）：已完成。** 当前 backend submit 已迁移到 `vkQueueSubmit2`，barrier/layout transition 已迁移到 `vkCmdPipelineBarrier2` + `VkImageMemoryBarrier2`。Timeline 信号量仍未实现，属于未来方向。

**原问题（已修复）**
设备创建时**启用了** `synchronization2` 和 `dynamicRendering` 两个 1.3 特性，但实际提交路径仍是经典 `vkQueueSubmit` + 二值信号量 + 单 in-flight fence；`dynamicRendering` 真用了，`synchronization2` **没用**，timeline 信号量也没用。

**当前实现证据**
- 启用特性：`engine/rendering/vulkan/vk_device.cpp:392-401`（`synchronization2 = VK_TRUE` + `dynamicRendering`）
- 真用了 dynamic rendering：`vk_command_list.cpp`（`vkCmdBeginRendering`）✅
- 4 处 submit 已改为 `vkQueueSubmit2`：`vk_device.cpp:591`、`:717`、`:1372`、`:1588`
- backend-owned barrier 已改为 `vkCmdPipelineBarrier2` + `VkImageMemoryBarrier2`：`vk_sync.h:60-67`、`vk_command_list.cpp:75-80`、`vk_device.cpp:547-554`、`:1520-1526`、`:1552-1559`
- `rg "vkQueueSubmit\\(|vkCmdPipelineBarrier\\(" engine/rendering/vulkan` 不再命中 backend-owned 经典同步入口。
- 帧同步原语是二值信号量 + fence：`vk_frame.h:20-21`

**为什么是坑（修复前）**
"启用了一个不用的特性"本身不是立即正确性 bug（Vulkan 1.3 允许继续使用经典同步入口），但它会误导读者，并且和 `CLAUDE.md` 宣称的"Timeline Semaphores, Synchronization2"对不上。这是典型的**宣称 ≠ 现实**，会让后续同步/上传/FrameGraph 工作建立在错误假设上。

**决策：方案 A（彻底迁移，不走捷径）—— 已定**
不删特性请求（那是封存现状的捷径），而是让**整个 backend 一致使用 synchronization2**，使"已启用 = 真正使用"。这是技术上正确的终态，也为将来的 barrier 管理打好基础。**半吊子（只改 submit 不改 barrier）不可接受**——即使经典同步入口和 sync2 入口在 Vulkan 里不一定构成 validation 错误，项目内部也会形成两套同步语义，后续排查和演进成本更高。

具体迁移清单：
1. **4 处 submit** → `vkQueueSubmit2` + `VkSubmitInfo2` + `VkSemaphoreSubmitInfo`（wait/signal，带 `VK_PIPELINE_STAGE_2_*` 阶段掩码）+ `VkCommandBufferSubmitInfo`。
2. **全部 backend-owned barrier / layout 转换** → `vkCmdPipelineBarrier2` + `VkImageMemoryBarrier2` + `VkDependencyInfo`，阶段/访问掩码换成 `VK_PIPELINE_STAGE_2_*` / `VK_ACCESS_2_*`；`PipelineStageForLayout` 同步改为返回 `VkPipelineStageFlags2`。
3. **抽一个小工具**（放 `vk_common.h`/新 `vk_sync.h`）：`MakeImageBarrier2(...)` / `SubmitToQueue2(...)`，避免 4+4 处复制粘贴（与 B2 去重同向）。**仅够用即止，不做通用同步框架。**
4. 迁移完成后再更新 `CLAUDE.md`（D1 的第二阶段）：Synchronization2 → **已用**；Timeline Semaphores → 移入"未来方向"。

**边界（不做，DEFER）**：不引入 **timeline 信号量**、不重构帧在飞机制、不上异步 compute、不改 CopyBuffer 的"立即同步"语义（只换同步原语，不换上传架构）。

**工作量修正**：原估 S–M 偏低；含 4 submit + 4 barrier + helper，实为 **M**。

**验证**：GPU 预设渲染集成测试（`tests/integration/rendering/`）仍能出帧；validation layer 零报错；`rg "vkQueueSubmit\\(|vkCmdPipelineBarrier\\(" engine/rendering/vulkan` 不再命中 backend-owned 经典同步入口；逐处对照 access/stage 掩码语义不变。

---

### 🟡 B2 — Vulkan 重复代码抽取

**问题**：`FindMemoryType` 在两处逐字重复；调试命名辅助在 6 个文件里各写一遍。

**证据**
- `engine/rendering/vulkan/vk_buffer.cpp:36` 与 `engine/rendering/vulkan/vk_texture.cpp:35`（同一份 `FindMemoryType`）
- `vkSetDebugUtilsObjectNameEXT` 散落于 `vk_buffer/​texture/​sampler/​pipeline/​shader/​descriptor.cpp`

**方案（FIX）**
- `FindMemoryType` 提到 `vk_common.h`（或新增 `vk_memory.h`）作为单一实现。
- 调试命名收敛到 `vk_debug.h/.cpp` 里一个 `SetDebugObjectName(device, type, handle, name)`，6 处改为调用。

**边界（不做）**：不顺手拆 `VulkanDevice::Impl` 这个大对象（属重构，记入 DEFER/未来），本轮只做无风险去重。

**验证**：编译通过 + 渲染测试全绿；`rg` 确认重复定义已消除。

---

### 🟡 B3 — 描述符池固定上限：加护栏 + 写清楚

**问题**：描述符池硬编码 64 UBO / 64 sampler / 64 sets，无增长、无 per-frame reset。

**证据**：`engine/rendering/vulkan/vk_descriptor.cpp:139-154`

**为什么只加固不重写**：可增长 / per-frame 池是**功能**，按用户意图属 DEFER。但"超限静默出问题"是坑，要消除。好消息：超限其实已由 `VK_ERROR_OUT_OF_POOL_MEMORY` 转成 `ErrorCode::DescriptorPoolExhausted`（`vk_descriptor.cpp:189-190`），并非完全静默。

**方案（HARDEN）**
1. 把 `64` 提成具名常量（如 `kMaxDescriptorSetsV0`），集中在一处，并写注释说明这是 v0 上限。
2. 确认耗尽路径返回的 `ErrorInfo` 足够具体；日志应在调用边界或测试入口验证，不强迫底层分配函数自己打日志。
3. 记入"Known Limitations"登记表（见 D3），并在架构状态矩阵（D2）标 🟡。

**边界（不做）**：不实现池增长 / 多池 / bindless。

**验证**：编译通过；可加一个"申请第 N 个超限返回 DescriptorPoolExhausted"的单测（用 mock 或小整数常量便于触发）。

---

### 🟡 A4 — 裸 `assert` → `DUCT_ASSERT`

**问题**：用了标准库 `assert` 而非引擎统一断言。

**证据**：`engine/resource/resource_load_queue.cpp:166`

**方案（FIX）**：改用 `engine/core/error/assert.h` 的 `DUCT_ASSERT(condition, message)`，保证各构建配置下行为一致（消息格式、是否编译掉）。顺手排查**生产源码**裸 `assert`，但排除 `tests/**`，因为当前测试体系大量使用标准 `assert` 是既有风格。

**验证**：编译通过；现有 `resource_load_queue` 测试全绿；`rg -n "\bassert\(" engine tools runtime-app editor-app -g "*.h" -g "*.cpp"` 只允许 `static_assert` 或已解释的非运行时断言。

---

## 3. 文档清理（用户重点关注）

### 🔴 D1 — `CLAUDE.md` 三处过期信息

| 位置 | 现状（错） | 改成 |
|---|---|---|
| `CLAUDE.md:9` | "Phase 0 complete; Phase 2 … in progress (ECS, Serialization, Scene, Resource v0)" | 反映真实进度：ECS / Serialization / Scene / Resource / **Scene Renderer / GPU Upload / Postprocess / Camera** 均已有实质实现（v0 程度）。 |
| `CLAUDE.md:176` | "Vulkan 1.3 only — Dynamic Rendering, **Timeline Semaphores**, Synchronization2" | 已改为当前状态：Dynamic Rendering 已用；Synchronization2 已迁移到 submit2/barrier2；Timeline Semaphores 未实现、属于未来方向。 |
| `CLAUDE.md:194` | "93 CTest entries … 89 enabled … 4 disabled" | 数字已过期。**改为不写死数量**（如"详见 CI / `ctest -N`"），从源头止血（见 E1）。 |
| `CLAUDE.md` "Current CMake targets" 段 | 只列了 core/platform/rhi/frame_graph/gpu_bridge/gpu_upload/application/runtime/editor | 若继续保留 target 列表，按实际非测试 production/tool target 补齐：`duct_ecs` / `duct_serialization` / `duct_resource` / `duct_scene` / `duct_camera` / `duct_scene_renderer` / `duct_rhi_vulkan` / `duct_postprocess` / `duct_asset_database` / `duct_asset_manifest_io` / `duct_asset_importer_core` / `duct_asset_importer` 等；若改成不列全量 target，则 E1 改为禁止再出现手写全量 target 清单。二选一，不得半列。 |

**验证**：人工核对；E1 的自动校验脚本通过。

---

### 🟠 D2 — 架构文档加"实现状态"层（**解决"我没按文档走"的核心机制**）

**问题**：架构文档主要承载**未来方向**，但当前代码很多是简陋 v0、且有 as-built 偏差。直接把设计文档改成匹配简陋现状 = **毁掉路线图**；放着不管 = 误导。

**方案（DOCUMENT，不动设计内容，只加"现状层"）**
1. **先建中央矩阵，再按需给高偏差文档加状态横幅**。不要一口气机械修改所有架构文档；首轮只处理矩阵覆盖到的高漂移/高误导文档，例如 Frame Graph/Vulkan RHI、Resource Loading、GPU Upload/Copy、Descriptor、Serialization。横幅示例：
   ```markdown
   > **实现状态**：🟡 部分实现 / 骨架。本文为*设计意图（未来方向）*；
   > 当前代码实现与偏差见 docs/architecture/IMPLEMENTATION_STATUS.md。
   ```
   状态图例：✅ 已实现 ｜ 🟡 部分/骨架 ｜ 🔵 纯设计待实现 ｜ ⚪ as-built 与设计有偏差
2. **新增一份中央矩阵** `docs/architecture/IMPLEMENTATION_STATUS.md`，一张表把"设计 ↔ 现状 ↔ 偏差"对齐。矩阵中的设计文档路径必须是真实路径，不能用占位路径：

   | 子系统 | 设计文档 | 状态 | 主要 as-built 偏差 / 备注 |
   |---|---|---|---|
   | Frame Graph | `docs/architecture/01-core/03a-rendering-rhi.md` | 🟡 骨架 | 当前按声明顺序执行/校验；无自动 barrier 插入 / 资源 aliasing / 无用 pass 剔除（引用 `engine/rendering/frame_graph/frame_graph.h` / `.cpp` 具体行） |
   | Resource Loading | `docs/architecture/02-systems/06-resource.md` | 🟡 部分 | 当前以同步加载和 v0 load queue 为主；无热重载 / 无依赖卸载追踪；`ResourceLoadState` 状态需按源码核对后引用具体行 |
   | Vulkan 同步 | `docs/architecture/01-core/03a-rendering-rhi.md` | 🟡 部分 | Dynamic Rendering 已用；Synchronization2 已迁移到 submit2 + barrier2；Timeline 信号量未实现（未来方向） |
   | 描述符管理 | `docs/architecture/01-core/03a-rendering-rhi.md` | 🟡 v0 | 固定上限，无增长 / 无 per-frame reset（引用 `engine/rendering/vulkan/vk_descriptor.cpp` 具体行） |
   | GPU 上传 / Copy | `docs/architecture/01-core/03b-gpu-resource-bridge.md` | 🟡 v0 | 立即同步提交并等待，无 staging ring（引用 `engine/rendering/vulkan/vk_device.cpp` copy path 具体行） |
   | 序列化 | `docs/architecture/01-core/14-serialization.md` | 🟡 | Type hash 仍依赖编译器字符串但已有编译期护栏；binary format v2 使用 CRC-32 并拒绝 v1 additive 文件 |

   > 这张表本身就是你的"Known Limitations 登记处"，把散落各处的 v0 妥协集中到一处。

3. 对**确有 as-built 偏差**的少数文档，在文末加一节 `## As-Built（当前实现，2026-05）`，三五行说清"设计是 X，现在是 Y，差在 Z"。不必每篇都写，只写偏差大的（Frame Graph、Resource Loading、Vulkan 同步、Descriptor）。

**边界（不做）**：**不重写设计文档正文**，不删未来方向。只叠加"现状"信息层。

**验证**：中央矩阵覆盖本计划触及的所有"🟡/⚪"子系统；被矩阵标为高偏差的文档有状态横幅；矩阵里每条引用到具体 file:line。不得把“每篇架构文档都有横幅”作为本轮 DoD。

---

### 🟡 D3 — v0/v1 注释一致性 + Known Limitations

**问题**：渲染层注释 v0/v1 混用（`frame_graph.h` 同一文件里既说 "Minimal Frame Graph — v1 adds…" 又有 "v0 AddPass compatibility"），让人分不清到底实现到哪。执行时用 `rg -n "v0|v1" engine/rendering` 现场确认具体范围，不在计划里固化命中数量。

**方案（DOCUMENT）**
- 统一口径：注释只描述**当前实现到什么程度**，未来用 "Planned:" 前缀，不要用会过期的"v1 将会…"。
- 把各处 "v0: …" 妥协**汇总进 D2 的 Known Limitations 矩阵**，代码里只留一行指向矩阵，避免同一限制散落多处各说一套。

**验证**：`rg -n "v0|v1" engine/rendering` 复查，措辞统一；矩阵收录齐全。

---

### 🟡 D4 — README 诚实化

**方案（DOCUMENT）**：README 顶部加一行明确**项目状态**（"早期 / 引擎地基阶段；渲染功能尚浅"），并让 feature 列表区分"已实现 / 计划中"。避免给读者/未来协作者过高预期。具体宣称项以 D2 矩阵为准。

**验证**：README 的"能力"描述与 D2 矩阵不矛盾。

---

## 4. 防腐化护栏（让"说真话"不再退化）

### 🟢 E1 — 自动校验，防文档再次腐烂

**问题**：CLAUDE.md 的 targets 列表、测试数这类信息**天生会过期**，靠人记不住。

**方案（HARDEN）**：加一个小脚本（放 `tools/`，POSIX + PowerShell 双版本或纯 CMake），在 CI 跑：
1. 若 `CLAUDE.md` 继续维护 production/tool target 列表，则脚本解析实际 `add_library/add_executable` 目标集合（排除 `tests/**`、`tests/benchmark/**`），与该列表比对，不一致则 CI 失败。
2. 若 D1 选择删除全量 target 列表，则脚本改为检查 `CLAUDE.md` 不再出现 "Current CMake targets" 的手写全量清单；不要同时保留半清单和校验脚本。
3. 测试数量不再写死在文档（D1 已改为指向 `ctest -N`）；E1 只检查文档中没有类似 `93 CTest entries` 这种陈旧数量宣称，不比较测试数量。

> 现有 CI 已有 "Check dependency boundaries" 这一步，可把本检查并入同一 job。

**验证**：故意把 CLAUDE.md 漏掉一个 target → CI 红；补上 → 绿。

---

### 🟢 C1 — `Result<T>` Ok 路径携带 `std::string`（选做）

**问题**：主模板同时持有 `std::optional<Value> value_` 与 `ErrorInfo error_`（含 `std::string`），即便 Ok 也带一个空 string，有轻微构造/内存开销。

**证据**：`engine/core/error/result.h:19,98-99`

**方案（FIX，**先测再改**）**：考虑改为 `std::variant<Value, ErrorInfo>` 或在 Ok 时不构造 ErrorInfo。**但这是热路径类型，全仓使用，改动面大、风险中**。建议：先用 benchmark 量化开销，**无明显收益就不改**，只把结论记录下来，避免反复纠结。

**边界**：不为"优雅"而改；用数据说话。

---

### 🟢 C2 — 抑制项审计

**方案（DOCUMENT/FIX）**：
- 执行时用 `rg -n "NOLINT|clang-format off|cppcheck|tidy"` 现场列出抑制项，逐一确认是"合理"（如句柄宏的 `clang-format off`）还是"在盖问题"。给不明确的补一句"为什么抑制"。
- 执行时用 `rg -n "return (true|false);"` 生成候选清单，抽查是否存在"用 bool 冒充错误返回"违反 Result 政策的地方；正当谓词不用机械改。

---

## 5. 建议执行顺序（4 个批次）

> 每批次结束都应优先走本仓库 Windows NMake 路径：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake` + `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure -L unit`。涉及渲染/Vulkan 时还要跑 GPU 预设集成测试并检查 validation 输出。涉及跨编译器/持久化契约时补 `.\tools\run_wsl_linux_verification.ps1 -Compiler both` 或 CI 等价矩阵。建议每批次一个独立分支/PR，便于回滚。

**批次 1 — 文档止血（零代码风险，先做）**
`D1` → `D4` → 搭好 `D2` 的状态矩阵骨架。立刻消除误导信息。执行时 `CLAUDE.md` 先写 sync2 "已启用但未迁移"；B1 完成后已二次更新为 Synchronization2 已用。

**批次 2 — 格式/契约稳定性（趁数据少，最高收益）**
`A1`（反射 type hash）→ `A2`（CRC）→ `A3`（ResourceRef 契约）。这批是"最值得现在做"的防坑项，配套测试一起上。

**批次 3 — Vulkan 自洽 + 无风险清理**
`B1`（sync2 迁移，完成后再二次更新 D1/D2 的 Vulkan 同步状态）→ `B2`（去重）→ `B3`（描述符护栏）→ `A4`（生产源码 assert）→ `D3`（注释一致性）。

**批次 4 — 护栏与收尾**
`E1`（防腐化校验）→ `C2`（抑制项审计）→ `C1`（选做，先 benchmark）→ 把 D2 矩阵补全到所有 🟡/⚪ 子系统。

---

## 6. 明确"本轮不做"（DEFER，仅在 D2 矩阵标记为未来方向）

- Frame Graph 真正的图编译器（依赖重排 / 自动 barrier / 资源 aliasing / pass 剔除）
- 异步 / 流式资源加载（线程池、Future、优先级、取消）
- Timeline 信号量 / 帧在飞机制重构 / 异步 compute
- 描述符池增长 / 多池 / bindless
- GPU 上传 staging ring（替换立即同步 copy）
- `VulkanDevice::Impl` 大对象按资源类型拆分（重构）
- 数学库 AVX2 实现 / SAH BVH / 批处理向量化
- 热重载、资源依赖卸载追踪、GC

> 这些是**功能**，不是"坑"。本计划只保证它们在文档里被诚实标注为"未实现/未来方向"，不让人误以为已完成。

---

## 7. 完成判据（Definition of Done）

- [ ] 批次 1–4 全部合并，过程中每步按第 5 节命令完成对应 build/test；代码批次至少 NMake build + unit tests 全绿
- [ ] `CLAUDE.md` 无过期测试数 / Vulkan 特性宣称；若保留 target 列表则 E1 校验通过，若删除全量 target 列表则 E1 禁止半清单回潮
- [ ] 序列化格式：type hash 有编译期自检 + 工具链矩阵一致性测试；校验和为 CRC32（8-byte footer 内 zero-extended）且有篡改检测用例；格式版本号已 bump 且 v1 明确拒绝
- [ ] `ResourceRef` 线程契约写清，且有基于具体组件字段的"不持久化 cachedHandle"测试
- [ ] Vulkan：`synchronization2` 不再"启用却不用"（已用 or 已移除），文档一致
- [ ] `IMPLEMENTATION_STATUS.md` 覆盖本计划触及的所有 v0/偏差子系统；高偏差文档有实现状态横幅，且条目引用 file:line
- [ ] 生产源码无裸 `assert(`（排除 `tests/**`）；Vulkan 无重复 `FindMemoryType` / 调试命名实现
- [ ] 抑制项（NOLINT 等）逐条要么合理要么注明原因
