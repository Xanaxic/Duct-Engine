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

定义 RHI bind group layout/group 的所有权、瞬时与全局 descriptor storage 分配策略，以及 bindless 表的 slot 生命周期。

本文档只定义 GPU descriptor 合约，不定义资产身份、材质语义或 shader 编译流程。上层资源可以持有 bindless slot 值，
但不能让 L2 反向依赖 Resource、Scene 或 Editor。

## 依赖

- `03a-rendering-rhi.md` — 提供 backend-neutral bind group handle、layout、write 和 bind 原语。
- `03b-gpu-runtime.md` — bind group 和材质表的运行时 owner。
- `gpu-feature-profile.md` — 提供 descriptor indexing / bindless 能力、slot 上限和 Tier 策略。

---

## 当前状态

| 范围 | 当前事实 |
|------|----------|
| RHI bind group API | 常规组保持原有绑定；Indexed 组单独分配物理版本。独立 Float2D sampled texture 与非比较 sampler 允许部分未写，标量 SSBO 必须写齐。写入验证绑定类型、payload、元素范围、句柄和采样视图。 |
| Vulkan | 常规组继续使用有界池。材质表使用独立的 UPDATE_AFTER_BIND pool/layout，每设备帧槽一个 set。准入分别检查非统一索引、部分绑定、sampled-image update-after-bind 与普通 / UAB 描述符限额。 |
| D3D12 | 同一 shader-visible heap 上分出常规区和材质表版本区。常规区保持 4096 view / 1024 sampler；N 个材质表版本另占 4097N view / 256N sampler。Tier 3、RS 1.1 和 SM 6.0 是本表门槛，不依赖 DXR。 |
| GPU Runtime | 持有材质表 layout、各物理版本的 group、GPU-only SSBO、staging 和唯一静态 selector。Render Residency 持有逻辑材质行与对应纹理视图、两档采样器的驻留关系。 |
| Forward | 初始化要求材质表，不再有显式逐材质组。Opaque / MASK / BLEND 颜色 pass 与 CSM、局部及 clipped 阴影、depth-normal、dynamic motion 的 MASK 分支使用同一表。Opaque 辅助 pass 无 selector，不读表。普通 combined 配额最多 23（无 Lightmap 时 22），D3D12 最重颜色布局仍是 25 root DWORD。 |
| Shader ABI | ShaderSystem manifest v4 定义 `SceneResources` 为 Fragment set / space 1。生产与受检 RHI 夹具均用单源 DXC HLSL 生成对应 SPIR-V/DXIL，已退役 GLSL/glslang；颜色与图形 MASK 入口继续共享材质表 ABI；DXIL 反射检查实际 SRV / sampler 与 selector 寄存器，SPIR-V 校验类型、访问链和 `OpKill`。 |

`SceneResources` 的 binding 0 / t0 提供 16,384 行只读材质，每行 272 B（共 4,456,448 B）。
binding 1 / t1 提供 4,096 个 Float2D 纹理；binding 2 / s2 提供 256 个材质 sampler，
按无偏置和 TAA mip bias 分为两组 128。独立 sampler 不占用 D3D12 SRV register。
4 B per-instance selector 以低位选行、最高位选择 sampler bank。CPU 行按有代际的材质和五个解析后纹理视图缓存，不因视图启用偏置而复制。颜色 selector 是 IA binding 2 / location 7，顶点到片元为 flat location 9（DXIL TEXCOORD8）。

Extract 收集逻辑材质行。FrameGraph 根据实际帧槽声明该版本的材质缓冲读取，
物理化时封存版本，并在图中用一次 Transfer 写入合并后的相邻脏行。仅成功提交后
把已录制引用交给实际 GPU retirement token；取消不发布，切偏置只更新 sampler 绑定。
压力淘汰跳过尚在录制的版本引用；对已提交工作，按单一 Graphics 前沿挂起回收，
先退逻辑行，再退不再共享的 slot，最后释放原生对象。等待完成不属于驱逐操作。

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

Slot handle 包含 `index + generation + kind + deviceEpoch`。shader 只接收表内索引；CPU 校验类型、代际与设备世代。材质行/槽位先撤出后续版本，已录制或提交的版本继续持有引用，最后才释放底层资源。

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

## 流式材质的稳定槽位

DTEX Tail、锐化图、返回 Tail 都是同一 artifact 和纹理策略的不同物理图，使用同一逻辑槽。只在帧边界更新槽内容，再准备新的 Indexed 版本；保留旧版本借用的物理图，直到旧帧与 GPU 拷贝源使用均已退休。该路径不重写 272 B 的材质行、不改 sampler bank，也不改变 shader 绑定 ABI。替换 artifact 仍独立换代，不能拷贝原 artifact 的 mip。
