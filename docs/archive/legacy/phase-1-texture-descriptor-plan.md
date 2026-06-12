# Phase 1 下一步实施计划 - Texture / Sampler / Descriptor v0

> 文档性质：可分发给次级模型执行的详细任务计划。
> 更新时间：2026-04-29。
> 当前基线：Phase 0 完成；Phase 1 已有 clear、triangle、RHI public API 去 Vulkan 化、Frame Graph v1、GPU Bridge 同步 buffer 上传和 runtime triangle path。下一步不要进入 ECS / Resource / Scene Renderer，而是补齐 L2 Rendering Core 的 Texture / Sampler / Descriptor 最小可用链路。
> 完成状态（2026-04-29）：本计划已落地。当前实现包含 Vulkan Texture2D/Sampler、descriptor layout/set/update/bind、GPU Bridge `UploadTexture2D`、runtime `textured_quad` mode、textured quad shaders 和 GPU integration test；本地 `ctest --preset debug --output-on-failure` 为 65/65 通过。

---

## 1. 本次扫描结论

### 1.1 已核对的代码事实

当前仓库已经完成了旧计划中的大部分 post-triangle 稳定化工作：

| 区域 | 当前状态 | 证据路径 |
|------|----------|----------|
| RHI handle/desc | 已有 typed handle、buffer/texture/sampler desc、shader/pipeline desc | `engine/rendering/rhi/rhi_handles.h`, `rhi_resource_desc.h`, `rhi_shader.h`, `rhi_pipeline.h` |
| Buffer backend | 已有 Vulkan buffer 创建、map/write、copy | `engine/rendering/vulkan/vk_buffer.*`, `vk_device.cpp` |
| Shader/Pipeline backend | 已有 SPIR-V shader module 和无 descriptor graphics pipeline | `engine/rendering/vulkan/vk_shader.*`, `vk_pipeline.*` |
| Command list | 已有 dynamic rendering、pipeline、viewport、scissor、vertex buffer、draw | `engine/rendering/vulkan/vk_command_list.cpp` |
| Frame Graph | 已有 pass、builder、resource declaration、ExecuteContext | `engine/rendering/frame_graph/frame_graph.*` |
| GPU Bridge | 已有同步 `UploadBuffer()`，CPU-visible 直接写，GPU-only 走 staging + `CopyBuffer()` | `engine/rendering/gpu_bridge/gpu_resource_bridge.*` |
| Runtime triangle | 已有 `TriangleRenderPath`，Application 可按 `rendering.mode == "triangle"` 初始化 | `engine/application/triangle_render_path.*`, `application.cpp`, `game_loop.cpp` |
| Include boundary | 当前检查通过 | `tools/check_include_boundaries.py` |
| 测试 | 当前本地 `ctest --preset debug --output-on-failure` 64/64 通过 | 2026-04-29 本次扫描 |

### 1.2 计划启动时的关键缺口

| 缺口 | 现状 | 影响 |
|------|------|------|
| Vulkan Texture2D | `VulkanDevice::CreateTexture()` 仍返回 `"not implemented yet"` | 不能创建可采样纹理，后续 Resource/Material 无法接入 |
| Vulkan Sampler | `VulkanDevice::CreateSampler()` 仍返回 `"not implemented yet"` | shader 不能采样 texture |
| Descriptor API | 只有 `DescriptorSetHandle`，没有 `rhi_descriptor.h`、layout/set/update/bind API | pipeline layout 只能为空，不能绑定 uniform 或 texture |
| Texture upload | GPU Bridge 只有 buffer 上传，没有 texture 上传请求 | 不能把 CPU 图片数据传到 GPU texture |
| Copy buffer to texture | RHI 没有 `CopyBufferToTexture()` 或等价能力 | GPU Bridge 不能在不碰 Vulkan 的情况下上传纹理 |
| Textured quad test | 只有 clear 和 triangle GPU integration tests | 无法验证 texture/sampler/descriptor 全链路 |
| `config/engine.toml` 示例 | parser 支持 `rendering.mode`，但默认配置文件未显式写出 | 容易让使用者不知道如何切换 triangle |

### 1.3 当前已验证命令

本次扫描已执行：

```powershell
python tools\check_include_boundaries.py --root .
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure
```

结果：

- Include boundary：通过。
- CTest：64/64 通过。本地 build 目录当前启用了 GPU/window tests，`duct_test_vulkan_clear` 和 `duct_test_triangle_frame_graph` 均通过。

---

## 2. 下一步总目标

本阶段目标是把 Phase 1 的 Rendering Core 从 “triangle 可见” 推进到 “纹理采样链路可用”：

1. RHI 能创建、销毁 Texture2D 和 Sampler。
2. GPU Bridge 能把 CPU RGBA8 数据上传到 Texture2D。
3. RHI 有 descriptor layout / descriptor set / descriptor update / command list bind 能力。
4. Vulkan backend 能支持 uniform buffer 和 combined image sampler 的 descriptor v0。
5. 新增 textured quad GPU integration test，验证 shader 采样真实 GPU texture。
6. 文档、README、测试标签和 include boundary 保持准确。

本阶段完成后，才适合进入 Phase 2 的 ECS / Serialization / Resource / Scene Renderer。

---

## 3. 明确不做什么

下游模型必须严格遵守：

- 不做 ECS。
- 不做 Serialization。
- 不做 Resource asset pipeline、GUID、bundle、async asset loading。
- 不做 Scene、Transform、Camera component、Scene Renderer、PBR、lighting、postprocess。
- 不做 Editor、ImGui、Material Editor。
- 不做 bindless 100000 slots。
- 不做 descriptor indexing。
- 不做 shader reflection、SPIRV-Cross、hot reload。
- 不引入 shaderc、glslang、DXC、VMA 迁移等新依赖。
- 不把 Vulkan 类型暴露到 `engine/rendering/rhi/*.h`。
- 不让 `engine/rendering/gpu_bridge/**` include `engine/rendering/vulkan/**`。
- 不让 `engine/application/**` 或 `runtime-app/**` include Vulkan backend。
- 不把 texture/sampler/descriptor 功能写死成 textured quad 专用特例。

如果某个任务发现不引入新依赖就无法完成，必须停止并升级给上级模型。

---

## 4. 给次级模型的统一执行协议

每个任务派发时必须附带本节。

### 4.1 必读文件

所有任务必读：

- `.github/copilot-instructions.md`
- `docs/engineering/agent-coding-guidelines.md`
- `docs/engineering/project-coding-overrides.md`
- `docs/architecture/00-overview.md`
- `docs/architecture/01-core/03a-rendering-rhi.md`
- `docs/architecture/01-core/03b-gpu-resource-bridge.md`
- `docs/architecture/05-infrastructure/error-policy.md`
- `docs/architecture/05-infrastructure/module-registry.md`
- 本文档

按任务额外阅读：

| 任务区域 | 额外阅读 |
|----------|----------|
| Vulkan texture/sampler | `engine/rendering/vulkan/vk_buffer.*`, `vk_swapchain.*`, `vk_common.h` |
| Descriptor | `engine/rendering/rhi/rhi_pipeline.h`, `engine/rendering/vulkan/vk_pipeline.*`, `vk_command_list.*` |
| GPU Bridge texture upload | `engine/rendering/gpu_bridge/gpu_resource_bridge.*`, `engine/rendering/rhi/rhi_device.h` |
| GPU integration test | `tests/integration/rendering/test_triangle_frame_graph.cpp`, `docs/architecture/05-infrastructure/28-testing.md` |
| Runtime config/doc | `engine/core/config/engine_config.*`, `config/engine.toml`, `README.md` |

### 4.2 每个任务固定输出

每个次级模型完成后必须报告：

- 修改文件列表。
- 新增/修改 public API。
- 是否改变 CMake target/link 关系。
- 是否新增第三方依赖。
- 新增/修改测试名和标签。
- 实际执行的验证命令和结果。
- 未完成项、阻塞项、后续风险。

### 4.3 代码风格硬约束

- C++20。
- namespace 使用 `duct::<module>`，沿用现有 `duct::rhi`、`duct::rhi::vulkan`、`duct::gpu`。
- 类型/函数 PascalCase；私有成员 `camelCase_`；公开 desc/data 字段 `camelCase`。
- public headers 必须自包含。
- 可失败操作返回 `Result<T>` / `Result<void>`，不能用 `bool`/`nullptr` 表达失败。
- 析构和 destroy 必须 RAII 安全；Vulkan handle 销毁顺序必须明确。
- 不做大面积格式化，不重排无关代码。
- 测试继续沿用当前 raw `assert()` 风格，不在本阶段迁移 doctest。

### 4.4 必须停止并升级的情况

遇到以下情况，次级模型不得硬做：

- 需要新增或修改 `vcpkg.json`。
- 需要重构 `RHIDevice` 整体生命周期模型。
- 需要把 `PipelineHandle` 全面拆成 `PipelineLayoutHandle` + `GraphicsPipelineHandle` 才能继续。
- 需要引入 VMA 或重写 buffer allocation。
- 需要支持 non-RGBA8 texture upload、mipmap generation、compressed texture。
- 需要多队列 transfer / async compute / timeline semaphore。
- Descriptor v0 需要 bindless 或 descriptor indexing。
- Frame Graph 需要直接操作 `VkImage` / `VkImageView` / `VkDescriptorSet`。
- GPU Bridge 需要直接调用 Vulkan。
- GPU test 失败但没有明确阶段和错误输出。

---

## 5. 路线图总览

建议按顺序执行：

```text
TD0 当前基线与文档小修
  -> TD1 Texture2D / Sampler backend
  -> TD2 Texture upload path
  -> TD3 Descriptor layout/set v0
  -> TD4 Textured quad GPU integration test
  -> TD5 Runtime demo 与配置收口（可选但推荐）
  -> TD6 Phase 1 收口门禁
```

并行原则：

| 批次 | 可并行性 | 说明 |
|------|----------|------|
| TD0 | 可独立 | 文档/config 小修，不改核心 API |
| TD1 | Texture 和 Sampler 可并行，但 registry 接入需串行合并 | 都改 `vk_device.*`，注意避免冲突 |
| TD2 | 必须等 TD1 texture 可创建 | 依赖 `TextureHandle` 后端资源 |
| TD3 | 可在 TD1 后设计，TD2 前后均可实现 | 但 textured quad 必须等 TD2+TD3 |
| TD4 | 必须等 TD2+TD3 | 验证完整链路 |
| TD5 | 等 TD4 稳定后执行 | 防止 runtime 路径引入不可诊断错误 |
| TD6 | 最后执行 | 文档、README、门禁同步 |

---

## 6. TD0：当前基线与文档小修

目标：先把仓库展示出来的默认配置和当前状态对齐，避免后续模型从旧文档误判。

### TD0.T1 更新默认 config 示例

允许修改：

- `config/engine.toml`

任务：

- 在 `[rendering]` 下显式加入：

```toml
mode = "clear" # clear | triangle
shader_dir = "shaders"
```

注意：

- `engine_config.cpp` 当前支持 `mode`，但尚未解析 `shader_dir`。如果只做 config 示例，要么不要加 `shader_dir`，要么同时做 TD0.T2。
- 不要把默认 mode 改成 triangle；默认保持 clear。

验收：

- `duct_test_engine_config` 通过。
- README 中的运行说明和默认 config 不冲突。

### TD0.T2 解析 `rendering.shader_dir`

允许修改：

- `engine/core/config/engine_config.cpp`
- `tests/unit/core/test_engine_config.cpp`

任务：

- 解析 `[rendering] shader_dir = "..."` 到 `RenderingConfig::shaderDir`。
- 空字符串视为非法配置，返回 `FileCorrupted`。
- 不做路径存在检查；路径存在属于 Application/TriangleRenderPath 创建时的错误。

验收：

- unit test 覆盖默认值、自定义 shader_dir、空 shader_dir 错误。

### TD0.T3 标注旧计划状态

允许修改：

- `docs/implementation/phase-1-post-triangle-plan.md`
- `README.md`

任务：

- 明确旧 post-triangle 计划中的 PT6 “Texture/Sampler/Descriptor lane” 当前只完成了 RHI desc/interface stub，Vulkan backend 与 descriptor 尚未完成。
- 不要大段重写旧计划；只加状态备注或链接到本文档。

验收：

- 后续模型不会看到旧文档末尾 “PT0-PT7 完成” 就误以为 texture/descriptor 已可用。

---

## 7. TD1：Texture2D / Sampler Backend

目标：实现 RHI Texture2D 和 Sampler 的 Vulkan backend。先做最小稳定能力，不做 descriptor、不做 upload。

### TD1.T1 增加 `VulkanTexture`

允许修改：

- 新增 `engine/rendering/vulkan/vk_texture.h`
- 新增 `engine/rendering/vulkan/vk_texture.cpp`
- `engine/rendering/rhi/CMakeLists.txt`
- `engine/rendering/vulkan/vk_device.h`
- `engine/rendering/vulkan/vk_device.cpp`

任务：

- 实现 RAII wrapper：
  - `VkImage`
  - `VkDeviceMemory`
  - `VkImageView`
  - `VkFormat`
  - extent/mip/array metadata
  - 当前 image layout（v0 可记录在 wrapper 内）
- 只支持 `TextureDimension::Texture2D`。
- 只支持 `mipLevels == 1`、`arrayLayers == 1`、`samples == 1`。
- 支持格式：
  - `R8G8B8A8_UNorm`
  - `R8G8B8A8_SRGB`
  - `B8G8R8A8_UNorm`
  - `B8G8R8A8_SRGB`
- 支持 usage 映射：
  - `Sampled` -> `VK_IMAGE_USAGE_SAMPLED_BIT`
  - `TransferDst` -> `VK_IMAGE_USAGE_TRANSFER_DST_BIT`
  - `TransferSrc` -> `VK_IMAGE_USAGE_TRANSFER_SRC_BIT`
  - `ColorAttachment` -> `VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT`

实现要求：

- 先调用 `rhi::Validate(TextureDesc)`。
- 不要使用 VMA；沿用当前 `vk_buffer.cpp` 的手动 `vkAllocateMemory` 风格。
- memory type 选择逻辑可复用/抽取，但不要把 Vulkan helper 暴露到 RHI header。
- image view 创建失败时必须释放 image/memory。
- debug name best-effort，失败不影响结果。
- `Destroy()` 顺序：先 image view，再 image，再 memory。
- move-only，不可 copy。

验收：

- `VulkanDevice::CreateTexture()` 不再返回 not implemented。
- `DestroyTexture()` 对 invalid/stale handle 安全 no-op。
- `TextureHandle` stale lookup 返回 `InvalidData`。
- Include boundary 通过。

### TD1.T2 Texture registry 接入

允许修改：

- `engine/rendering/vulkan/vk_device.*`

任务：

- 在 `VulkanDevice::Impl` 中新增 texture registry：
  - `std::vector<TextureEntry> textures_`
  - `std::vector<std::uint32_t> freeTextureIndices_`
  - `generation` 失效语义与 buffer/shader/pipeline 一致。
- 新增 internal accessor：

```cpp
[[nodiscard]] auto GetTexture(TextureHandle handle)
    -> Result<std::reference_wrapper<VulkanTexture>>;
```

实现要求：

- 不把 accessor 加到 public RHI。
- `Impl::Destroy()` 中 texture 销毁必须在 device 销毁前，且在 descriptor set/pipeline 之后。
- 后续 descriptor 会依赖 `GetTexture()` 取 `VkImageView`。

验收：

- 创建、销毁、重建后旧 handle stale。
- 代码风格与 buffer registry 保持一致。

### TD1.T3 增加 `VulkanSampler`

允许修改：

- 新增 `engine/rendering/vulkan/vk_sampler.h`
- 新增 `engine/rendering/vulkan/vk_sampler.cpp`
- `engine/rendering/rhi/CMakeLists.txt`
- `engine/rendering/vulkan/vk_device.*`

任务：

- 实现 RAII wrapper：
  - `VkSampler`
  - filter/address/mipmap/compare/anisotropy mapping
- 支持：
  - `FilterMode::Nearest`
  - `FilterMode::Linear`
  - `AddressMode::Repeat`
  - `AddressMode::MirroredRepeat`
  - `AddressMode::ClampToEdge`
  - `AddressMode::ClampToBorder`

实现要求：

- 先调用 `rhi::Validate(SamplerDesc)`。
- `maxAnisotropy > 1.0f` 时必须检查 physical device feature `samplerAnisotropy`。
  - 若 device 未启用或不支持，返回 `InvalidData`，不要 silently clamp。
- `compareOp` 只有 `enableCompare == true` 时写入 Vulkan compare。
- debug name best-effort。
- move-only，不可 copy。

验收：

- `VulkanDevice::CreateSampler()` 不再返回 not implemented。
- `DestroySampler()` stale/invalid 安全 no-op。
- Include boundary 通过。

### TD1.T4 Texture/Sampler GPU smoke test

允许修改：

- 新增 `tests/integration/rendering/test_texture_sampler_create.cpp`
- `tests/integration/rendering/CMakeLists.txt`

任务：

- 创建 Platform + Window + RHI。
- 创建 2D RGBA8 texture。
- 创建 nearest sampler。
- 立刻 destroy。
- 不渲染，不需要 descriptor。

测试语义：

- 无 Vulkan/GPU/window：打印 `[SKIP]`，返回 0。
- 引擎逻辑失败：打印阶段，返回 1。
- 不需要默认启用，沿用 `DUCT_ENABLE_GPU_TESTS` gate。

验收：

- GPU preset 下新增测试可运行。
- 默认 CI 不受影响。

---

## 8. TD2：Texture Upload Path

目标：GPU Bridge 能上传 CPU RGBA8 数据到 Texture2D。Bridge 仍然只能依赖 RHI，不能 include Vulkan。

### TD2.T1 扩展 RHI texture copy 描述

允许修改：

- `engine/rendering/rhi/rhi_resource_desc.h`
- `engine/rendering/rhi/rhi_device.h`
- `tests/unit/rendering/test_rhi_resource_desc.cpp`

建议新增：

```cpp
struct TextureSubresource {
    std::uint32_t mipLevel = 0;
    std::uint32_t arrayLayer = 0;
};

struct BufferTextureCopyRegion {
    std::uint64_t bufferOffset = 0;
    std::uint32_t bufferRowLength = 0;   // 0 = tightly packed
    std::uint32_t bufferImageHeight = 0; // 0 = tightly packed
    TextureSubresource subresource{};
    std::uint32_t offsetX = 0;
    std::uint32_t offsetY = 0;
    std::uint32_t offsetZ = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t depth = 1;
};
```

建议 `RHIDevice` 新增：

```cpp
[[nodiscard]] virtual auto CopyBufferToTexture(BufferHandle src,
                                               TextureHandle dst,
                                               const BufferTextureCopyRegion& region)
    -> Result<void> = 0;
```

实现要求：

- Validation 必须检查 width/height/depth 非 0。
- v0 只支持 mip 0、array layer 0、depth 1。
- 不要引入 public Vulkan layout 类型。
- 可在 `ResourceState` 中补 `ShaderRead`，供 texture upload 后状态记录使用。

验收：

- unit tests 覆盖非法 region。
- MockDevice 更新后 unit tests 编译通过。

### TD2.T2 Vulkan `CopyBufferToTexture`

允许修改：

- `engine/rendering/vulkan/vk_device.*`
- `engine/rendering/vulkan/vk_texture.*`

任务：

- 使用 transient command buffer 记录：
  1. image layout `Undefined` 或当前 layout -> `TransferDstOptimal`
  2. `vkCmdCopyBufferToImage`
  3. image layout -> `ShaderReadOnlyOptimal`
- 同步 submit 并 wait fence，沿用当前 `CopyBuffer()` 的 immediate v0 风格。

实现要求：

- src buffer 必须有 `TransferSrc`。
- dst texture 必须有 `TransferDst`。
- range 必须在 texture extent 内。
- row length / image height v0 可以只支持 0；非 0 返回 `InvalidData`。
- `VulkanTexture` 内记录 current layout，避免后续重复从 `Undefined` transition。
- 如果当前 layout 不是 `Undefined` 或 `ShaderReadOnlyOptimal`，先返回 `InvalidData`，不要猜。

验收：

- `CopyBufferToTexture()` 可以把 staging buffer 上传到 Texture2D。
- 失败消息包含阶段：barrier before copy、copy、barrier after copy、submit/wait。

### TD2.T3 GPU Bridge `UploadTexture2D`

允许修改：

- `engine/rendering/gpu_bridge/gpu_resource_bridge.h`
- `engine/rendering/gpu_bridge/gpu_resource_bridge.cpp`
- `tests/unit/rendering/test_gpu_bridge_types.cpp`

建议新增：

```cpp
struct TextureUploadRequest {
    rhi::TextureHandle dst;
    std::uint32_t mipLevel = 0;
    std::uint32_t arrayLayer = 0;
    std::uint32_t offsetX = 0;
    std::uint32_t offsetY = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t rowPitch = 0; // 0 = tightly packed
    std::span<const std::byte> data;
};

auto UploadTexture2D(const TextureUploadRequest& request) -> Result<void>;
```

实现要求：

- Bridge 创建 CPU-visible staging buffer，usage = `TransferSrc`。
- 写 staging，再调用 `RHIDevice::CopyBufferToTexture()`。
- v0 只支持 tightly packed RGBA8：`rowPitch == 0 || rowPitch == width * 4`。
- 空 data、invalid texture handle、width/height 0、overflow 必须返回 `InvalidData`。
- Bridge 不能知道 Vulkan，也不能拿 `VkImageView`。

验收：

- unit tests 覆盖 request defaults、empty data、overflow、invalid handle。
- GPU integration test 后续能使用它上传 checkerboard。

---

## 9. TD3：Descriptor Layout / Set v0

目标：实现最小 descriptor 能力，支持 textured quad shader 采样 `sampler2D`。不要做 bindless。

### TD3.T1 增加 RHI descriptor public API

允许修改：

- 新增 `engine/rendering/rhi/rhi_descriptor.h`
- `engine/rendering/rhi/rhi_handles.h`
- `engine/rendering/rhi/rhi_device.h`
- `engine/rendering/rhi/rhi_command_list.h`
- `engine/rendering/rhi/rhi_pipeline.h`
- `engine/rendering/rhi/CMakeLists.txt`
- `tests/unit/rendering/test_rhi_descriptors.cpp`

建议新增 handle：

```cpp
DUCT_RHI_HANDLE(DescriptorLayoutHandle)
```

保留已有 `DescriptorSetHandle`。

建议类型：

```cpp
enum class DescriptorType : std::uint8_t {
    UniformBuffer,
    CombinedImageSampler,
};

enum class ShaderStageMask : std::uint32_t {
    None = 0,
    Vertex = 1 << 0,
    Fragment = 1 << 1,
    Compute = 1 << 2,
};

struct DescriptorBindingDesc {
    std::uint32_t binding = 0;
    DescriptorType type = DescriptorType::UniformBuffer;
    ShaderStageMask stages = ShaderStageMask::None;
    std::uint32_t count = 1;
};

struct DescriptorLayoutDesc {
    std::span<const DescriptorBindingDesc> bindings;
    const char* debugName = nullptr;
};

struct DescriptorBufferInfo {
    BufferHandle buffer;
    std::uint64_t offset = 0;
    std::uint64_t range = 0;
};

struct DescriptorImageInfo {
    TextureHandle texture;
    SamplerHandle sampler;
};

struct DescriptorWrite {
    DescriptorSetHandle set;
    std::uint32_t binding = 0;
    DescriptorType type = DescriptorType::UniformBuffer;
    DescriptorBufferInfo buffer{};
    DescriptorImageInfo image{};
};
```

建议 `RHIDevice` 新增：

```cpp
[[nodiscard]] virtual auto CreateDescriptorLayout(const DescriptorLayoutDesc& desc)
    -> Result<DescriptorLayoutHandle> = 0;
virtual void DestroyDescriptorLayout(DescriptorLayoutHandle handle) noexcept = 0;

[[nodiscard]] virtual auto AllocateDescriptorSet(DescriptorLayoutHandle layout)
    -> Result<DescriptorSetHandle> = 0;
virtual void FreeDescriptorSet(DescriptorSetHandle set) noexcept = 0;

[[nodiscard]] virtual auto UpdateDescriptorSet(std::span<const DescriptorWrite> writes)
    -> Result<void> = 0;
```

建议 `RHICommandList` 新增：

```cpp
virtual auto BindDescriptorSet(std::uint32_t setIndex,
                               PipelineHandle pipelineLayout,
                               DescriptorSetHandle set) -> Result<void> = 0;
```

`PipelineLayoutDesc` 扩展：

```cpp
std::span<const DescriptorLayoutHandle> descriptorLayouts{};
```

实现要求：

- Public API 不出现 Vulkan。
- `ShaderStageMask` 必须提供 `operator|`、`operator&`、`HasAnyFlag()` 或等价 helper，调用侧不得手写裸整数位运算。
- v0 只支持 `UniformBuffer` 和 `CombinedImageSampler`。
- binding 不允许重复。
- count v0 只支持 1；大于 1 返回 `InvalidData`。
- stages 不能为 `None`。
- `PipelineLayoutDesc` 默认空 descriptorLayouts，保证 triangle 不破坏。
- 当前代码历史上用 `PipelineHandle` 同时表示 pipeline layout 和 graphics pipeline。TD3 不要顺手全局重命名；但 `BindDescriptorSet()` 必须在 Vulkan backend 内按 pipeline-layout registry 查询，传入 graphics-pipeline handle 时要返回明确 `InvalidData`。
- `DescriptorLayoutDesc::bindings` 与 `PipelineLayoutDesc::descriptorLayouts` 都是调用期 `std::span`，backend 只能在函数调用内读取，若需长期保存必须复制为后端自有数据。
- 不要在本任务引入 push constant。

验收：

- unit tests 覆盖 descriptor layout validation、duplicate binding、invalid stage、count > 1。
- triangle tests 仍编译运行。

### TD3.T2 Vulkan descriptor backend

允许修改：

- 新增 `engine/rendering/vulkan/vk_descriptor.h`
- 新增 `engine/rendering/vulkan/vk_descriptor.cpp`
- `engine/rendering/vulkan/vk_device.*`
- `engine/rendering/vulkan/vk_pipeline.*`
- `engine/rendering/vulkan/vk_command_list.*`
- `engine/rendering/rhi/CMakeLists.txt`

任务：

- 实现：
  - `VkDescriptorSetLayout`
  - `VkDescriptorPool`
  - `VkDescriptorSet`
  - descriptor update for uniform buffer
  - descriptor update for combined image sampler
- `VulkanPipelineLayout::Create()` 支持 descriptor set layouts。
- `VulkanCommandList::BindDescriptorSet()` 调用 `vkCmdBindDescriptorSets()`。

实现要求：

- v0 一个 device-owned descriptor pool 足够，不做 per-frame reset。
- pool size 保守即可，例如 64 uniform buffer + 64 combined image sampler + 64 sets。
- pool exhausted 返回 `DescriptorPoolExhausted` 或当前 ErrorCode 中最接近的错误码；不要崩溃。
- descriptor layout/set registry 使用 generation stale 语义。
- `UpdateDescriptorSet()` 必须通过 internal `GetBuffer()`、`GetTexture()`、`GetSampler()` 校验 handle。
- image descriptor layout 使用 `VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL`。
- 释放顺序：
  1. 等待 GPU idle 或由调用方保证。
  2. descriptor sets/layouts 在 texture/sampler/buffer 被销毁前无悬挂使用。
  3. `Impl::Destroy()` 中 descriptor set/layout/pool 要在 texture/sampler/buffer 和 device 销毁前处理。

验收：

- triangle pipeline layout 空 descriptor 仍可用。
- descriptor pipeline layout 可创建。
- invalid/stale handles 返回明确错误。

### TD3.T3 Descriptor GPU smoke test

允许修改：

- 新增 `tests/integration/rendering/test_descriptor_smoke.cpp`
- `tests/integration/rendering/CMakeLists.txt`

任务：

- 创建 uniform buffer、Texture2D、Sampler、DescriptorLayout、DescriptorSet。
- Update descriptor set。
- 不必渲染。

验收：

- GPU preset 下可运行。
- 无 GPU/window skip。
- 更新 invalid texture/sampler/buffer 时返回 failure。

---

## 10. TD4：Textured Quad GPU Integration Test

目标：用真实 draw path 验证 texture/sampler/descriptor/upload。该测试是本阶段最重要的里程碑。

### TD4.T1 Shader asset layout

允许修改：

- 新增 `shaders/textured_quad/textured_quad.vert.glsl`
- 新增 `shaders/textured_quad/textured_quad.frag.glsl`
- 新增 `shaders/textured_quad/textured_quad.vert.spv`
- 新增 `shaders/textured_quad/textured_quad.frag.spv`
- 新增或更新 `shaders/textured_quad/README.md`

要求：

- 源文件是权威输入，SPIR-V 是派生产物。
- README 必须写明可复现生成命令。
- 不引入 shader compiler 依赖。
- fragment shader 使用 set 0 binding 0 的 combined image sampler，例如：

```glsl
layout(set = 0, binding = 0) uniform sampler2D uTexture;
```

验收：

- SPIR-V magic validation 通过。
- 文件路径与 CMake `DUCT_SHADER_DIR` 约定一致。

### TD4.T2 Textured quad integration test

允许修改：

- 新增 `tests/integration/rendering/test_textured_quad.cpp`
- `tests/integration/rendering/CMakeLists.txt`

任务：

- 创建 Platform + Window + RHI + GPUBridge。
- 创建 2x2 或 4x4 checkerboard RGBA8 CPU 数据。
- 创建 Texture2D：usage 至少 `Sampled | TransferDst`。
- 用 `GPUResourceBridge::UploadTexture2D()` 上传数据。
- 创建 Sampler。
- 创建 DescriptorLayout/Set，并 update combined image sampler。
- 创建 pipeline layout，包含 descriptor layout。
- 创建 graphics pipeline。
- 创建 non-indexed quad vertex buffer：6 vertices，字段为 position + uv。
- 每帧：
  - BeginFrame
  - BeginCommandList
  - FrameGraph pass
  - BeginRendering
  - SetPipeline
  - BindDescriptorSet
  - SetViewport/Scissor
  - SetVertexBuffer
  - Draw(6)
  - EndRendering
  - End command
  - SubmitAndPresent
- 渲染 3 帧即可，不做 readback。

实现要求：

- 不能 include `engine/rendering/vulkan/**`。
- 不使用 Resource asset pipeline。
- 不用 index buffer，避免扩大 RHI API。
- 错误输出必须包含阶段名。
- 无 GPU/window 返回 0 + `[SKIP]`。
- shader 文件缺失返回 2 + `[CONFIG]` 或 `[FAIL]` 清晰输出。

验收：

- GPU preset 下 `duct_test_textured_quad` 可运行。
- Include boundary 通过。

### TD4.T3 Textured quad 小任务不得顺手做的事

禁止：

- 不加 Material。
- 不加 Camera。
- 不加 ECS component。
- 不加 image loader。
- 不引入 stb。
- 不把 checkerboard 写入资源目录。
- 不做 screenshot/readback。

---

## 11. TD5：Runtime Demo 与配置收口（可选但推荐）

目标：把 textured quad 作为开发期 runtime mode 暴露，方便人工确认。但如果 TD4 已经足够稳定，可以推迟到 Phase 2 前。

### TD5.T1 增加 `rendering.mode = "textured_quad"`

允许修改：

- `engine/core/config/engine_config.*`
- `tests/unit/core/test_engine_config.cpp`
- `config/engine.toml`
- `README.md`

任务：

- 支持 `"clear"`、`"triangle"`、`"textured_quad"`。
- 默认仍为 `"clear"`。
- 非法值返回 `FileCorrupted`。

验收：

- config unit tests 通过。

### TD5.T2 增加 `TexturedQuadRenderPath`

允许修改：

- 新增 `engine/application/textured_quad_render_path.h`
- 新增 `engine/application/textured_quad_render_path.cpp`
- `engine/application/CMakeLists.txt`
- `engine/application/application_internal.h`
- `engine/application/application.cpp`
- `engine/application/game_loop.cpp`

任务：

- 参照 `TriangleRenderPath`，但不要复制出大段重复逻辑。
- 可先允许少量重复，避免过早抽象。
- 使用 RHI public API + GPUBridge，不 include Vulkan。
- 内置 checkerboard 数据，不引入 image loader。

验收：

- `rendering.mode = "textured_quad"` 可显示 textured quad。
- clear/triangle 不回归。

---

## 12. TD6：Phase 1 收口门禁

目标：确认 Phase 1 Rendering Core 可以作为 Phase 2 的下层依赖。

### TD6.T1 扩展 include boundary

允许修改：

- `tools/check_include_boundaries.py`

新增检查：

- `engine/rendering/rhi/**/*.h` 不 include `engine/rendering/vulkan/**`。
- `engine/rendering/gpu_bridge/**` 不 include Vulkan、ECS、Resource、Scene。
- `engine/application/**` 不 include Vulkan。
- GPU integration tests 中只有明确允许的 GPU probe 可以 include `<vulkan/vulkan.h>`；生产路径测试不能 include backend。

验收：

```powershell
python tools\check_include_boundaries.py --root .
```

通过。

### TD6.T2 更新文档状态

允许修改：

- `README.md`
- `docs/architecture/01-core/03a-rendering-rhi.md`
- `docs/architecture/01-core/03b-gpu-resource-bridge.md`
- `docs/architecture/05-infrastructure/28-testing.md`
- `docs/implementation/phase-1-texture-descriptor-plan.md`

任务：

- 更新当前实现状态：
  - Texture2D/Sampler backend 是否完成。
  - Descriptor v0 是否完成。
  - Texture upload 是否完成。
  - Textured quad test 是否完成。
- 不要把架构文档改成实现日志；只更新“当前实现状态”备注。

验收：

- README 和架构文档不互相矛盾。
- 旧计划不会误导后续模型重复做已完成任务。

### TD6.T3 最终验证

必须执行：

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure
python tools\check_include_boundaries.py --root .
```

有 GPU/window 环境时额外执行：

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure
```

验收：

- 默认构建和测试通过。
- GPU tests 成功或明确 skip。
- 无新增 include boundary 违规。

---

## 13. 可直接派发的小任务卡

### 卡片 S1：Config shader_dir 解析

只允许修改：

- `engine/core/config/engine_config.cpp`
- `tests/unit/core/test_engine_config.cpp`
- `config/engine.toml`

任务：

- 解析 `rendering.shader_dir`。
- 添加 unit tests。

禁止：

- 不改 RHI。
- 不改 Application rendering path。

验收：

- `duct_test_engine_config` 通过。

### 卡片 S2：TextureDesc validation 补强

只允许修改：

- `engine/rendering/rhi/rhi_resource_desc.h`
- `tests/unit/rendering/test_rhi_resource_desc.cpp`

任务：

- 补充 mipLevels、arrayLayers、samples、usage None 的 validation。
- 明确 v0 不支持 mipLevels > 1、arrayLayers > 1、samples != 1。

禁止：

- 不写 Vulkan backend。

验收：

- `duct_test_rhi_resource_desc` 通过。

### 卡片 S3：VulkanSampler

只允许修改：

- `engine/rendering/vulkan/vk_sampler.h`
- `engine/rendering/vulkan/vk_sampler.cpp`
- `engine/rendering/vulkan/vk_device.*`
- `engine/rendering/rhi/CMakeLists.txt`

任务：

- 实现 sampler create/destroy + registry。

禁止：

- 不做 texture。
- 不做 descriptor。

验收：

- 编译通过。
- CreateSampler 不再返回 not implemented。

### 卡片 S4：RHI descriptor 类型定义

只允许修改：

- `engine/rendering/rhi/rhi_descriptor.h`
- `engine/rendering/rhi/rhi_handles.h`
- `engine/rendering/rhi/rhi_device.h`
- `engine/rendering/rhi/rhi_command_list.h`
- `engine/rendering/rhi/rhi_pipeline.h`
- `tests/unit/rendering/test_rhi_descriptors.cpp`

任务：

- 定义 descriptor layout/set/write public API。
- 写 validation unit tests。

禁止：

- 不写 Vulkan backend。
- 不 include Vulkan。

验收：

- unit tests 通过。
- public headers 自包含。

### 卡片 S5：Textured quad shader files

只允许修改：

- `shaders/textured_quad/*`

任务：

- 添加 GLSL + SPIR-V + README 生成说明。

禁止：

- 不改 CMake。
- 不改 RHI。
- 不引入 shader compiler 依赖。

验收：

- README 有可复制的 `glslangValidator` 或 `glslc` 命令。
- SPIR-V 文件存在且非空。

---

## 14. 强模型任务清单

以下任务不要交给弱模型独立执行：

- `VulkanTexture` image/memory/image view 生命周期。
- `CopyBufferToTexture()` 与 image layout transition。
- Descriptor backend、descriptor pool、descriptor set update。
- Pipeline layout 接入 descriptor set layouts。
- Command list descriptor binding。
- Textured quad integration test 全链路调试。
- Runtime textured quad mode。

原因：这些任务涉及 Vulkan 对象生命周期、layout transition、descriptor 绑定和 RHI 抽象边界，错误会污染 Phase 2。

---

## 15. 里程碑门禁

### M1：Texture/Sampler 可创建

- `CreateTexture()` / `CreateSampler()` 不再是 stub。
- Texture2D + Sampler GPU smoke test 通过。
- stale handle 安全。

### M2：Texture upload 可用

- RHI 有 `CopyBufferToTexture()`。
- GPU Bridge 有 `UploadTexture2D()`。
- Bridge 不 include Vulkan。

### M3：Descriptor v0 可用

- 可创建 descriptor layout/set。
- 可 update uniform buffer / combined image sampler。
- command list 可 bind descriptor set。
- triangle 空 descriptor pipeline 不回归。

### M4：Textured quad 可见

- `duct_test_textured_quad` GPU preset 下可运行。
- shader 缺失、descriptor update 失败、texture upload 失败均可诊断。

### M5：Phase 2 前置条件满足

- 默认 CTest 通过。
- GPU opt-in tests 成功或明确 skip。
- include boundary 通过。
- README 和架构文档同步当前状态。
- 不存在 `CreateTexture: not implemented yet` / `CreateSampler: not implemented yet` 这类关键 stub。

---

## 16. 立即建议

第一轮建议派发：

1. TD0.T2：解析 `rendering.shader_dir`，同时更新 `config/engine.toml`。
2. TD1.T1 + TD1.T2：实现 `VulkanTexture` 和 texture registry。
3. TD1.T3：实现 `VulkanSampler` 和 sampler registry。
4. TD2.T1：先定义 `CopyBufferToTexture()` public RHI contract。
5. TD3.T1：定义 descriptor public API 和 unit tests。

第一轮完成后再派发 Vulkan descriptor backend 和 textured quad test。不要先写 textured quad，因为它会诱导下游模型绕过 RHI/Bridge 直接调用 Vulkan。

---

## 17. 变更追踪

| 日期 | 变更 | 说明 |
|------|------|------|
| 2026-04-29 | 初始创建 | 基于源码扫描和测试结果创建 Phase 1 texture/sampler/descriptor 下一步实施计划 |
| 2026-04-29 | TD0-TD4 完成 | TD0: config shader_dir + doc；TD1: VulkanTexture + VulkanSampler backend + registry；TD2: CopyBufferToTexture + UploadTexture2D；TD3: DescriptorLayout/Set/Pool v0 + BindDescriptorSet + pipeline layout 集成；TD4: textured_quad shaders + GPU integration test；include boundary 通过 |
