---
id: pipeline-cache
layer: 2
title: Pipeline Cache
status: v0
group: renderer
path: engine/rendering/shader_system/
cmake_targets: [duct_shader_system]
depends_on: [core, rendering-rhi]
depends_on_planned: [descriptor-bindless, gpu-feature-profile, gpu-runtime]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: implements
  components-pure-data: n/a
---

# L2: Pipeline Cache

## 职责

定义 shader package、reflection-owned pipeline layout、graphics/compute pipeline 的 cache key、
版本化、磁盘缓存兼容性和 ray tracing PSO/SBT schema seam。

Pipeline cache 是 backend/runtime 内部性能缓存，不是资产数据库、不是 shader source 管理器，也不是用户可编辑格式。

## 依赖

- `03a-rendering-rhi.md` — 提供 shader module、pipeline layout、graphics pipeline 的 RHI-native 描述。
- `03e-descriptor-bindless.md` — bind group layout 与 push constant contract 会进入 pipeline layout key。
- `gpu-feature-profile.md` — device/driver/capability profile 决定 cache 兼容性。
- `shaders/README.md` — 当前运行时只加载已提交 `.spv`，不要求 runtime shader compiler。

---

## 当前状态

| 范围 | 当前事实 |
|------|----------|
| Pipeline API | RHI 支持 shader module、pipeline layout、graphics / compute pipeline handle；compute 在现有 graphics queue 录制，不引入独立 queue 或 cache。 |
| Graphics pipeline | Vulkan 使用 dynamic rendering，D3D12 使用 graphics PSO；当前公开状态包含 vertex/可选 fragment shader、单 color attachment 或 depth-only、可选 depth attachment、动态 viewport/scissor、blend、fill、cull 和 front-face。 |
| Pipeline cache | `duct_shader_system` 已提供 deterministic `PipelineCacheKey`、schema/backend/device/driver compatibility report 与 hash/equality。当前 key schema 2 纳入 CullMode / FrontFace，二者变化分别影响 equality、hash 和兼容报告；尚未写 driver blob 或磁盘 payload，也尚未接成产品 PSO 查找缓存。 |
| Shader package | `shaders/shader_packages.ductshader` 是当前 checked-in package manifest；每个 package row 声明 `artifact_sha256`，普通 package 启动读取时校验 SHA-256；v3 的 inline RayQuery package 只在显式 variant lookup 时读取与校验。Manifest 继续读取 v2；v3 的 `require` 行关联 Compute 6.5 与 `inline_ray_query`，其 Compute TLAS 反射使用 `acceleration_structure`。摘要不一致返回 `FileCorrupted`。resource 行第十列可声明固定数组 count，省略为标量 1；非法值或 0 拒绝。reflection 的 resource/push 名与 shader source 标识符对齐，由 `tools/validate_shaders.py` 交叉锁定。 |
| Shader module | Package artifact 显式声明 SPIR-V / DXIL；Vulkan 只接受 SPIR-V，D3D12 seam 只接受 DXIL，格式 mismatch 返回 `Result` 诊断，不 fallback。`shader::ExpectedBytecodeFormatForBackend()` 是 backend→bytecode format 的唯一映射，package 校验与各 pass 前置检查共用它。 |
| Reflection | `ShaderReflection` / `PipelineLayoutDescriptor` 使用 semantic binding group + slot，不把 Vulkan descriptor set 编号作为 public contract。Forward pipeline 已从 package reflection 派生 bind group layout 与 push constants；test/sample 直读仍是 migration bridge。 |
| Runtime shader compiler | 不存在；运行时消费已提交 `.spv`。 |
| Ray tracing seam | `RayTracingShaderStage`、`ShaderBindingTableLayout`、`RayTracingPipelineDescriptor` 已存在，并在 backend/setup feature 不支持时返回 setup-time diagnostic；真实 Vulkan/DXR draw parity 留后续批次。 |

---

## 计划合约

### 1. Pipeline Key

Pipeline key 必须完全描述会影响 pipeline binary 的输入。key 只引用稳定内容 hash 或 RHI-native enum，不引用裸指针、
runtime handle 地址或 backend object。

| Key 字段 | 来源 |
|----------|------|
| shader bytecode hash | SPIR-V bytes 内容 hash；每个 stage 独立记录。 |
| shader entry point | stage + entry name。 |
| reflection layout hash | bind groups、bindings、array counts、push constants、stage visibility。 |
| render target formats | color/depth/stencil attachment format、sample count、dynamic rendering contract。 |
| fixed function state | topology、rasterization、depth/stencil、blend、multisample、vertex layout。 |
| feature profile | mesh/vertex path、descriptor indexing mode、scalar layout 等 capability flags。 |
| engine ABI version | RHI pipeline key schema version 与 engine cache version。 |

`PipelineHandle` 不是 key 的一部分；它只是当前 device registry 的运行时 handle。

### 2. 版本化磁盘格式

Pipeline cache 文件必须有独立 header：

| 字段 | 用途 |
|------|------|
| magic | 识别 Duct pipeline cache 文件。 |
| formatVersion | cache 文件 schema 版本。 |
| engineVersion | engine/RHI cache ABI 版本。 |
| backend | Vulkan 等 backend id。 |
| deviceVendorId/deviceId | 防止跨 GPU 误用。 |
| driverVersion | 防止跨 driver binary 误用。 |
| pipelineKeyHash | 与条目 payload 对应。 |
| shaderCompilerVersion | 离线 shader 编译器版本；运行时不编译但必须验证产物来源。 |
| payloadChecksum | 防损坏校验。 |

版本或设备不兼容时，必须丢弃对应条目并返回可诊断状态；禁止尝试解释未知格式或 silent fallback 成“命中”。

### 3. 创建与查找流程

1. 调用方提交 `GraphicsPipelineDesc` 或未来 `ComputePipelineDesc`。
2. RHI/GPU Runtime 计算 deterministic key。
3. 查找内存 cache；命中则返回现有 runtime pipeline handle。
4. 未命中则创建 backend pipeline，并把结果注册到 runtime registry。
5. 如果 backend 提供 driver pipeline cache blob，shutdown 或明确 flush 时写入 versioned cache 文件。
6. 下一次启动只加载兼容条目；不兼容条目记录诊断并跳过。

### 4. Shader Reflection Ownership

当前 v0 中，shader reflection 是 product Forward pipeline layout contract 的 owner：

- bind group layout 和 push constant ranges 由 reflection 生成或验证。
- 手写 layout 只能作为 test/sample/tool migration bridge；product Forward path 不再以 shader path string + manual layout 作为最终 contract。
- reflection 输出也进入 pipeline key，避免 shader 修改后复用旧 pipeline layout。

### 5. Prewarm 与错误策略

- Prewarm 只创建已知频繁 pipeline，不阻塞关键帧；失败记录为明确错误，不写入成功 cache。
- Cache miss 不是错误；cache 文件损坏、版本不兼容、device 不兼容是可诊断事件。
- Pipeline 创建失败必须返回 `Result<PipelineHandle>` 错误，不允许返回默认 pipeline。

---

## 反捷径约束

- 不得用 `GraphicsPipelineDesc` 指针、handle 数值或文件路径字符串作为 cache key。
- 不得把 driver-specific cache blob 当作跨设备、跨 driver、跨平台稳定数据。
- 不得在 shader bytecode 或 reflection contract 改变后复用旧 pipeline。
- 不得把 runtime pipeline cache 写进资产包或项目资产数据库。
- 不得宣称 shader/pipeline system 完整，直到 reflection 拥有 layout/push constant contract。

---

## 被依赖

- `03b-gpu-runtime.md` — 未来承载 cache manager、prewarm 与 stats。
- `03c-rendering-scene.md` — PBR、post-process、GPU-driven path 的 pipeline 创建依赖本合约。
- `30-debugging.md` — cache hit/miss、prewarm、compile stall 诊断依赖本合约。
