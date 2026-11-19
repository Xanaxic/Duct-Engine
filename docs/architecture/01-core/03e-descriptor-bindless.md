---
id: descriptor-bindless
layer: 2
title: Descriptor And Bindless
status: planned
group: renderer
cmake_targets: []
depends_on: [core, rendering-rhi, gpu-feature-profile]
depends_on_planned: [gpu-runtime]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L2: Descriptor And Bindless

## 职责

定义 RHI bind group layout/group 的所有权、瞬时与全局 descriptor storage 分配策略，以及未来 bindless 表的 slot 生命周期。

本文档只定义 GPU descriptor 合约，不定义资产身份、材质语义或 shader 编译流程。上层资源可以持有 bindless slot 值，
但不能让 L2 反向依赖 Resource、Scene 或 Editor。

## 依赖

- `03a-rendering-rhi.md` — 提供 backend-neutral bind group handle、layout、write 和 bind 原语。
- `03b-gpu-runtime.md` — 未来承载 bind group allocator、backend descriptor storage 与 bindless table 的运行时 owner。
- `gpu-feature-profile.md` — 提供 descriptor indexing / bindless 能力、slot 上限和 Tier 策略。

---

## 当前状态

| 范围 | 当前事实 |
|------|----------|
| RHI bind group API | `BindingType` 支持 `UniformBuffer`、`CombinedImageSampler` 和 compute-only 读写 `StorageBuffer`；固定 descriptor 数组的 count 必须大于 0。 |
| Vulkan backend | 使用 device-owned bounded growable explicit-set pools；默认每池 64 sets / 64 uniform buffers / 64 combined image samplers / 64 storage buffers，默认最多 8 池，达到总预算后返回带预算细节的 `DescriptorPoolExhausted`。Vulkan 设备探测会查询 descriptor-indexing features/properties；满足 sampled/storage/buffer/sampler bindless baseline 时才启用对应 Vulkan 1.2 features 并让 `FeatureProfile::supportsBindless` 为 true。 |
| D3D12 backend | Bounded descriptor storage 已实现 backend-private CBV/SRV/UAV heap 与 SAMPLER heap，固定预算、free-list、generation、non-zero fence retirement、high-water exhaustion 诊断和 Resource Binding Tier 3 bindless material/scene gate；`StorageBuffer` 映射为 structured UAV table，`UniformBuffer` 映射为 CBV table，`CombinedImageSampler` 拆成 SRV table + sampler table。它已服务 public bind group layout/group/update/free、root-signature/PSO construction 和 command-list `SetBindGroup`；未写 descriptor 在 bind 时显式失败。它仍不是完整 03e global/frame/transient allocator，也不让 public `FeatureProfile` 宣称 D3D12 bindless 可执行能力。 |
| handle 安全 | `BindGroupLayoutHandle` 与 `BindGroupHandle` 是 index + generation 运行时 handle，stale handle 查询返回 `Result` 错误。 |
| GPU Runtime v0 | `duct_gpu_runtime` 已定义 backend-neutral global/frame/transient descriptor records、per-scope fixed capacity/high-water diagnostics、fixed-capacity bindless slot tables、index+generation+kind handle、stale-handle rejection、same-slot write token、sampler cache 和 GPU progress retirement。 |
| backend pool 生命周期 | GPU Runtime 已有 global/frame/transient 与 bindless table 语义；现有 RHI bind group allocation 仍走 backend explicit-set/heap 路径，尚未迁移到统一 descriptor allocator，也没有 backend per-frame pool reset。 |
| bindless backend integration | `duct_gpu_runtime` 已有 slot allocator/data model；ShaderSystem 已定义命名 layout role/numbering validator；Vulkan/D3D12 已有 bindless-required feature/tier gate。实际 shader-visible bindless descriptor table allocation/update/binding 还未接入 product draw path。 |
| shader layout | 当前运行时 Vulkan 路径加载已提交 `.spv`，bind group layout 由调用方显式传入；D3D12 public shader/pipeline path 会用 DXIL reflection 验证 backend-private root signature / PSO construction。ShaderSystem 已提供 `GlobalFrame`/`SamplerHeap`/`EditorOverlay` conventionally-bound role 与 `Bindless*` table role 的编号契约；reflection 尚未成为所有 public runtime layout 的唯一 owner。 |

D3D12 的 Forward Frame 布局把连续像素 SRV（`t2–t5, space0`，含图集的验收布局扩至
`t6`）映射到一张根描述符表。各逻辑绑定与 sampler register 保持不变。绑定组把各 SRV
直接写入同一连续堆区间，提交后仍按现有帧完成值退休；取消未提交帧不会给这些描述符留下
未完成的 GPU 使用记录。

---

## 计划合约

### 1. Descriptor 所有权

| 类型 | Owner | 生命周期 | 释放规则 |
|------|-------|----------|----------|
| Bind group layout | RHI device registry | 跨帧，可被 pipeline layout 引用 | pipeline layout 销毁后才能销毁相关 layout。 |
| Global bind group | GPU Runtime | 长生命周期，用于材质、bindless 表、常驻系统资源 | 必须显式释放；释放进入延迟回收，直到 GPU 不再引用。 |
| Frame bind group | GPU Runtime frame pool | 单 frame-in-flight | 对应 frame fence/timeline retired 后 reset pool。 |
| Transient descriptor write | 调用方临时数据 | 单次 update 调用 | backend 必须在调用内复制必要信息，不保留悬空指针。 |

RHI public API 只暴露 RHI-native bind group 类型。Vulkan descriptor pool、set layout flags 和 update-after-bind flags
属于 backend-private 映射细节，D3D12 descriptor heap / root signature 也必须留在 backend-private 层。
D3D12 bounded descriptor storage 不得替代这里定义的长期 Global/Frame/Transient 分层；当前
public bind group/layout/PSO 创建路径使用它验证 bounded budget、stale-safety 和 exhaustion policy，
command-list bind/draw/submit 接通前仍不能把它视为完整 GPU Runtime descriptor pool 分层。

### 2. Pool 分层

- **Global pool**：不可按帧 reset；用于 bindless table、长期材质 set、系统常驻 set。
- **Frame pool**：每个 frame slot 一组；只服务 dynamic UBO、per-pass/per-frame 临时 set。
- **Transient pool**：只在一次 command recording scope 内有效；必须在 frame retirement 后统一回收。
- **Exhaustion policy**：固定 global/frame/transient pool 与 bindless table 耗尽必须返回包含 scope/table/type/capacity/high-water 的 `Result` 错误。Growable strategy 只能在显式 safe-point rebuild/migration、generation bump 与诊断齐备时使用；禁止静默扩大固定池并掩盖预算问题。

#### 2.1 ImGui backend descriptor 预算 (E1)

`duct_imgui_backend` 通过 `ImGuiTextureRegistry` 管理 UI 纹理的 combined-image-sampler descriptor，预算在 E1 固定、不隐式扩张：

- 每个注册的 `UiTextureId` 拥有 `framesInFlight` 个 bind group（每个 frame slot 一个），避免就地改写仍被 in-flight command buffer 引用的 set。
- E1 的预算上限为 **font atlas + 单个 viewport 纹理**两类长期纹理；E1 不引入动态纹理类型增长，也不在 backend 内部扩大 descriptor pool。
- `ImTextureID` 仅存储 backend 的小整数 ID（`index + generation` 打包，非 0），绝不直接存裸 `TextureHandle`。`ResolveForFrame` 校验 generation，stale/mismatch 返回显式 `Result` 错误。
- 纹理 resize/update 只刷新当前安全 frame slot 的 descriptor，其余 slot 在各自成为 current slot 时惰性刷新——绝不 update/free 仍被 GPU 引用的 bind group。

### 3. Bindless Slot 生命周期

`BindlessSlot` 是运行时 GPU descriptor table 引用，不是资产 ID，不可序列化。

| 状态 | 含义 | 允许操作 |
|------|------|----------|
| Free | slot 未绑定有效资源 | allocate |
| Allocated | slot 持有 index + generation，但 descriptor 可尚未写入 | update, free |
| Resident | descriptor 指向当前 GPU resource，可被 shader 读取 | update, retire, free |
| Retired | CPU 已释放 slot，但旧 descriptor 可能仍被已提交 command buffer 使用 | 等待 GPU timeline/fence |
| Recycled | retired 完成，generation 递增，可重新分配 | allocate |

Slot handle 必须包含 `index + generation + type`。shader 只接收 `index`；CPU 侧所有 update/free/validate 必须检查 generation。

### 4. Stale Descriptor Safety

- 释放纹理、buffer 或 sampler 前，所有引用它的 global/bindless descriptor 必须先进入 retired 状态。
- descriptor table slot 复用前必须等待对应 GPU timeline/fence retired，防止同一 index 指向新资源而被旧 command buffer 读取。
- bindless table 允许 partially-bound slot，但空 slot 必须在 debug/validation 模式下可诊断，不能 silent fallback 到默认纹理。
- 上层可以显式提供 editor/debug fallback 资源；core RHI/GPU Runtime 不做静默替换。

### 5. Shader Reflection 边界

计划中的 shader reflection 是 bind group layout 与 push constant contract 的来源：

- shader 变体反射输出 bind groups、bindings、types、array counts、stage visibility、push constants。
- pipeline layout 创建必须验证调用方传入 layout 与 reflection contract 一致。
- hand-written bind group layout 只允许用于测试或明确定义的 sample/lab path，不能成为 L5 renderer 的长期契约。
- 当前 D3D12 D1 proof 已用 DXIL reflection 校验 CBV/SRV/Sampler register、space、stage
  visibility 与 hand-written `BindGroupLayoutDesc` 一致；layout/table 的 stage mask 必须完整覆盖
  shader resource 的 stage mask。这是 backend-private 过渡校验，不是最终 reflection-owned
  layout contract。

---

## 反捷径约束

- 不得把当前 bounded growable explicit-set pools 或 D3D12 D1 minimal bounded storage 包装成 bindless、global/frame/transient pool 或材质规模化最终方案。
- 不得把 bindless slot index 当作 `AssetId`、资源持久引用或序列化字段。
- 不得在 descriptor 失效时 silent fallback 到默认纹理；错误必须显式返回或由上层显式选择 fallback。
- 不得让 Resource/Scene 直接拥有 Vulkan descriptor 对象；它们最多持有 RHI/GPU Runtime 返回的运行时引用。
- 不得宣称 shader system 完整，直到 reflection 成为 layout 和 push constant contract 的来源。

---

## 被依赖

- `03b-gpu-runtime.md` — 未来实现 descriptor allocator 与 bindless table。
- `03c-rendering-scene.md` — 材质、纹理数组和场景常量绑定依赖本合约。
- `06-resource.md` — 资源驻留状态可缓存 bindless runtime slot，但持久资源引用仍使用 `AssetId`。
