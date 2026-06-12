<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Phase 1 Post-Triangle 实施计划 - Rendering Core 稳定化

> 文档性质：可分发给次级模型执行的详细任务计划。
> 更新时间：2026-04-28。
> 当前判断：Phase 0 已完成；Phase 1 已经完成“GPU/window integration test 中的基础 triangle 路径”。下一步不是进入 ECS/PBR/Editor，而是把 triangle spike 收敛成可维护的 Rendering Core。
> 适用范围：`duct_rhi`、`duct_frame_graph`、`duct_gpu_bridge`、`duct_application` 的渲染接入，以及相关测试和文档。

---

## 1. 当前进行到哪一步

### 1.1 已完成的关键事实

当前仓库已经不再停留在 Vulkan clear：

| 区域 | 当前状态 | 证据路径 |
|------|----------|----------|
| Phase 0 foundation | 已完成 | `README.md`, `docs/implementation/phase-0-plan.md` |
| RHI handles / desc | 已有基础 | `engine/rendering/rhi/rhi_handles.h`, `engine/rendering/rhi/rhi_resource_desc.h` |
| Vulkan buffer | 已有 host-visible / GPU-only buffer wrapper | `engine/rendering/vulkan/vk_buffer.*` |
| Vulkan shader module | 已有 backend wrapper | `engine/rendering/vulkan/vk_shader.*` |
| Vulkan graphics pipeline | 已有空 descriptor triangle pipeline | `engine/rendering/vulkan/vk_pipeline.*` |
| Command list | 已有 begin/render/draw/submit/present 路径 | `engine/rendering/vulkan/vk_command_list.*`, `vk_device.cpp` |
| Frame Graph v0 | 已有顺序 pass 执行 | `engine/rendering/frame_graph/frame_graph.*` |
| GPU Bridge v0 | 已有接口和校验，但上传仍被阻塞 | `engine/rendering/gpu_bridge/gpu_resource_bridge.*` |
| Triangle shader | 已有 GLSL 和 SPIR-V | `shaders/triangle/*` |
| Triangle GPU test | 已有 GPU/window integration test | `tests/integration/rendering/test_triangle_frame_graph.cpp` |
| GPU test gating | 已有 `DUCT_ENABLE_GPU_TESTS` 和 GPU presets | `CMakePresets.json`, `tests/integration/rendering/CMakeLists.txt` |

### 1.2 还不能算完成的部分

Triangle 已经做了，但它目前更像一个 “vertical slice/spike”，还不是稳定渲染核心：

| 问题 | 影响 | 下一步方向 |
|------|------|------------|
| `test_triangle_frame_graph.cpp` 直接 include Vulkan backend 并 `static_cast<VulkanDevice&>` | 上层绕过 RHI，后续小模型容易继续把 Vulkan 泄漏到高层 | 补 RHI public contract，把 triangle test 改成只走 RHI |
| `RHIDevice` public API 还没有 buffer/shader/pipeline 创建接口 | RHI 抽象不完整，GPU Bridge 不能真实上传 | 增量扩展 `RHIDevice`，保留 Vulkan 在 backend 内 |
| `GPUResourceBridge::UploadBuffer()` 目前明确返回 not implemented | Phase 1 的 L2b 上传能力未完成 | 先支持 CPU-visible buffer 写入，再支持 staging copy 到 GPU-only buffer |
| Frame Graph v0 只有 pass list 和 callback | 没有资源声明、backbuffer import、读写访问声明 | 增加 resource model v1，不做完整 aliasing |
| Runtime 主循环仍然调用 `ClearAndPresent()` | Triangle 只在 integration test，不是 runtime 可配置模式 | 增加 `rendering.mode = "clear" | "triangle"` |
| Pipeline/shader 创建接口使用 Vulkan 类型 | 不利于后续 Resource/Scene Renderer 接入 | 定义 RHI `ShaderDesc` / `GraphicsPipelineDesc` |
| `vk_pipeline.cpp` 硬编码 triangle 顶点布局 | 之后画 quad、mesh 或 debug line 时会继续堆 backend 特例 | 增加 RHI vertex format / vertex layout desc |
| `BeginFrame()` 后如果中途失败，缺少 abort/recovery 语义 | runtime 中可能 reset fence 后没有 submit，下一帧存在同步状态风险 | 增加 frame lifecycle failure policy 和 `AbortFrame`/等价机制 |
| `RenderingInfo` 缺少 load/store ops | Frame Graph 无法表达 clear/load/dont-care，后续 pass 语义会混乱 | 增加 RHI `LoadOp` / `StoreOp` |
| Runtime shader 路径未定义 | integration test 有 `DUCT_SHADER_DIR`，runtime 没有稳定 shader 根目录 | 增加 shader runtime path policy |
| 没有 texture/sampler/descriptor lane | 下一步无法走 textured quad、material 参数、bindless 前置能力 | 在 RHI clean-up 后做 descriptor v0 |

### 1.3 总结

当前进度可以描述为：

```text
Phase 0: 完成
Phase 1 rendering core:
  已完成: clear path, RHI handle/desc foundations, Vulkan buffer/shader/pipeline/command list,
          Frame Graph v0, triangle GPU integration test
  未完成: RHI public abstraction clean-up, GPU Bridge real upload, Frame Graph resource model,
          runtime triangle mode, texture/sampler/descriptor lane, GPU test/readback hardening
```

下一步应该做 “Post-Triangle Rendering Core Stabilization”，目标是把 triangle 从测试里的 backend spike 变成真正可复用的 L2 渲染核心。

---

## 2. 大方向

### 2.1 本计划的核心目标

把 Phase 1 从 “triangle 能跑” 推进到 “Rendering Core 可以承载 Phase 2 的 Resource、Scene Renderer、Postprocess”。

最小完成定义：

1. Triangle integration test 不再直接依赖 Vulkan backend headers。
2. Runtime 可以通过配置切换 clear 和 triangle。
3. GPU Bridge 可以真实上传 buffer 数据，至少支持 CPU-visible buffer；随后支持 staging copy 到 GPU-only buffer。
4. Frame Graph 有资源声明、外部 backbuffer import、pass read/write/access 声明。
5. RHI public headers 不泄漏 Vulkan 类型。
6. Include boundary 脚本能防止常见层级违规。
7. 默认 CPU/unit 测试仍可在无 GPU 环境通过，GPU/window 测试继续显式 opt-in。
8. Graphics pipeline 的 vertex layout、topology、render target format 由 RHI descriptor 提供，不在 Vulkan backend 里硬编码 triangle。
9. `BeginFrame()` 后任意阶段失败都有明确 frame abort/recovery 语义，不留下未提交 frame。
10. Frame Graph 能表达 attachment load/store 语义，至少支持 clear 和 store。
11. Runtime shader 查找路径可复现、可诊断，不依赖当前工作目录偶然正确。

### 2.2 本计划不做什么

这些内容不是下一步：

- 不做 ECS。
- 不做 Scene/Transform/Camera component。
- 不做 PBR、lighting、shadow、postprocess。
- 不做 Resource asset pipeline、GUID、bundle。
- 不做 Editor viewport。
- 不做 ImGui。
- 不做 bindless 100000 slots 完整实现。
- 不做多队列、async compute、transfer queue 并发。
- 不做 shader reflection、hot reload、material graph。

原因：这些都依赖稳定 L2 Rendering Core。当前应该先把 RHI/FrameGraph/GPUBridge 的边界和最小能力打稳。

---

## 3. 给次级模型的统一执行协议

每个任务派发时，必须附上本节或等价摘要。

### 3.1 必读文件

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
| Application/runtime | `docs/architecture/05-infrastructure/12-application.md` |
| 测试/CI | `docs/architecture/05-infrastructure/28-testing.md` |
| GPU feature / Vulkan init | `docs/architecture/05-infrastructure/gpu-feature-profile.md` |
| Future resource pipeline 影响评估 | `docs/architecture/02-systems/06-resource.md`，只读，不实现 |

### 3.2 每个任务的固定输出

每个次级模型完成任务后，必须报告：

- 修改文件列表。
- 新增或修改的 public API。
- 是否改变 CMake target/link 关系。
- 是否新增第三方依赖。
- 新增/修改的测试名和标签。
- 实际执行的验证命令和结果。
- 未完成项、阻塞项、后续风险。

### 3.3 禁止事项

- 不要把 Vulkan 类型放进 `engine/rendering/rhi/*.h`。
- 不要让 `engine/rendering/frame_graph/**` include Vulkan。
- 不要让 `engine/rendering/gpu_bridge/**` include Vulkan、ECS、Resource、Scene。
- 不要让 `engine/application/**` include `engine/rendering/vulkan/**`。
- 不要让 `runtime-app/**` include `engine/rendering/vulkan/**`。
- 不要在普通任务里修改 `vcpkg.json`。需要新依赖时升级给上级模型。
- 不要用 `assert()` 代替 `Result<T>` 错误传播。
- 不要 silent skip GPU 测试。skip 必须打印原因并返回 0。
- 不要删除 `ClearAndPresent()`。先保留为 Phase 0 compatibility wrapper。
- 不要把 triangle 相关代码扩展成 Scene Renderer。
- 不要把 vertex layout 写死在 Vulkan pipeline backend。
- 不要在 `BeginFrame()` 成功后遇到错误直接 `continue` 下一帧，除非已经显式 abort 或恢复 frame 状态。
- 不要让 runtime shader 加载依赖“从仓库根目录启动程序”这个隐含条件。

### 3.4 必须停止并升级的情况

次级模型遇到以下情况必须停止：

- 需要新增 shaderc/glslang/DXC/SPIRV-Cross/VMA 等依赖。
- 需要改模块层级或 target 依赖方向。
- 需要 headless RHI。
- 需要跨队列同步、timeline semaphore、多线程 command recording。
- Frame Graph 需要直接操作 `VkImage`、`VkImageView`、`VkCommandBuffer`。
- GPU Bridge 需要直接 include Vulkan 才能完成。
- Triangle runtime 必须绕过 RHI 才能显示。
- GPU test 失败但无法输出明确阶段和错误。
- 需要改变 frame lifecycle 基本模型，例如把 acquire/submit/present 改成全新对象模型。
- 需要让 pipeline desc 支持复杂 vertex input、descriptor reflection 或 material 参数绑定。

---

## 4. 路线图总览

建议按下列顺序执行：

```text
PT0 当前基线确认
  -> PT1 RHI Public Contract 去 Vulkan 化
  -> PT2 Buffer 写入 / Copy / Barrier 能力
  -> PT3 GPU Bridge 上传 v1
  -> PT4 Frame Graph 资源模型 v1
  -> PT5 Runtime Triangle Mode
  -> PT6 Texture / Sampler / Descriptor v0
  -> PT7 测试、CI、文档收口
```

并行原则：

| 批次 | 可并行性 | 说明 |
|------|----------|------|
| PT0 | 可独立执行 | 状态确认和文档/测试基线，不改核心 API |
| PT1 | 不建议拆太碎 | RHI public API 牵动后续所有任务 |
| PT2 | 由强模型连续执行 | Vulkan map/copy/barrier 容易引入同步 bug |
| PT3 | 可在 PT2 后由中强模型执行 | 只能走 RHI，不能碰 Vulkan |
| PT4 | 可在 PT1 后启动，PT2 后完成 triangle 资源接入 | Frame Graph API 需要和 RHI command lifecycle 对齐 |
| PT5 | 等 PT1/PT3/PT4 完成后执行 | Runtime 不应使用 backend shortcut |
| PT6 | PT1 后可设计，PT5 后实现更稳 | Texture/descriptor 是下一条能力线 |
| PT7 | 贯穿全程，最终集中收口 | include boundary、docs、README |

---

## 5. PT0：当前基线确认

目标：先确认仓库真实状态，避免次级模型从旧计划重新做已经完成的 triangle。

### PT0.T1 生成当前 Rendering Core 状态快照

允许修改：

- `docs/implementation/phase-1-post-triangle-plan.md`
- 可选 `README.md`

必须读取：

- `docs/implementation/phase-1-next-plan.md`
- `tests/integration/rendering/test_triangle_frame_graph.cpp`
- `engine/rendering/rhi/*`
- `engine/rendering/vulkan/*`
- `engine/rendering/frame_graph/*`
- `engine/rendering/gpu_bridge/*`

任务：

- 列出当前已完成能力和未完成能力。
- 明确 triangle 是否只在 integration test。
- 明确 runtime 当前是否仍走 clear path。
- 明确 GPU Bridge 上传是否仍未实现。

验收：

- 文档中没有把已完成的 triangle 当成下一步待办。
- 文档中清楚标出 “triangle spike 已有，但 runtime triangle 和 RHI abstraction cleanup 未完成”。

### PT0.T2 执行默认无 GPU 验证

允许修改：

- 不修改源码，除非发现文档命令错误。

任务：

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure
python tools\check_include_boundaries.py --root .
```

验收：

- 默认测试通过或失败原因明确。
- 如果失败，只修复和当前任务直接相关的配置/测试问题，不做渲染重构。

### PT0.T3 执行 GPU opt-in 验证

允许修改：

- 不修改源码，除非测试输出不可诊断。

任务：

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure
```

验收：

- 有 GPU/window 环境：`duct_test_vulkan_clear` 和 `duct_test_triangle_frame_graph` 成功或给出明确 failure。
- 无 GPU/window 环境：测试打印 `SKIP: <reason>` 并返回 0。
- 不允许 silent exit。

---

## 6. PT1：RHI Public Contract 去 Vulkan 化

目标：把 triangle 所需的 buffer、shader、pipeline、command list 能力从 Vulkan backend API 提升到 RHI public API。

当前问题：`test_triangle_frame_graph.cpp` 直接 include `engine/rendering/vulkan/**`，并调用 `VulkanDevice::CreateShaderModule()`、`CreateGraphicsPipeline()`、`GetBuffer()`、`SubmitAndPresent()`。这证明底层能跑，但不是可维护的 RHI 抽象。

### PT1.T0 补齐 RHI 基础枚举

允许修改：

- `engine/rendering/rhi/rhi_types.h`
- `engine/rendering/rhi/rhi_rendering.h`
- `engine/rendering/rhi/rhi_resource_desc.h`
- `tests/unit/rendering/test_rhi_types.cpp`
- `tests/unit/rendering/test_rhi_descriptors.cpp`

目标：

- 在写 shader/pipeline descriptor 前，先把 RHI 能表达的基础状态补齐。
- 避免小模型把 Vulkan enum 或硬编码 triangle layout 留在 backend。

建议内容：

```cpp
enum class VertexFormat : std::uint8_t {
    Undefined,
    Float32,
    Float32x2,
    Float32x3,
    Float32x4,
};

enum class PrimitiveTopology : std::uint8_t {
    TriangleList,
    LineList,
};

enum class LoadOp : std::uint8_t {
    Load,
    Clear,
    DontCare,
};

enum class StoreOp : std::uint8_t {
    Store,
    DontCare,
};
```

实现要求：

- 不要复用当前 `rhi::Format` 表示 vertex attribute format，除非同时把 `Format` 明确扩展为通用 GPU format 并补测试。短期推荐单独使用 `VertexFormat`，减少语义混淆。
- `Format` 继续表示 texture/render target format。
- `RenderingColorAttachment` 增加 `loadOp` 和 `storeOp`，默认 `Clear` + `Store`，保持现有 clear 行为。
- enum 转 Vulkan 的逻辑只放在 Vulkan backend `.cpp` 或 backend-private helper。

验收：

- Unit tests 覆盖默认值、枚举值稳定性、attachment load/store 默认行为。
- RHI public headers 仍不 include Vulkan。

### PT1.T1 定义 Shader/Pipeline public descriptors

允许修改：

- `engine/rendering/rhi/rhi_types.h`
- `engine/rendering/rhi/rhi_resource_desc.h`
- 新增 `engine/rendering/rhi/rhi_shader.h`
- 新增 `engine/rendering/rhi/rhi_pipeline.h`
- `engine/rendering/rhi/CMakeLists.txt`
- `tests/unit/rendering/*`

建议 API：

```cpp
enum class ShaderStage : std::uint8_t {
    Vertex,
    Fragment,
    Compute,
};

struct ShaderModuleDesc {
    ShaderStage stage = ShaderStage::Vertex;
    std::span<const std::byte> spirv;
    const char* debugName = nullptr;
};

struct PipelineLayoutDesc {
    const char* debugName = nullptr;
};

struct VertexAttributeDesc {
    std::uint32_t location = 0;
    VertexFormat format = VertexFormat::Undefined;
    std::uint32_t offset = 0;
};

struct VertexBufferLayoutDesc {
    std::uint32_t binding = 0;
    std::uint32_t stride = 0;
    std::span<const VertexAttributeDesc> attributes;
};

struct GraphicsPipelineDesc {
    ShaderHandle vertexShader;
    ShaderHandle fragmentShader;
    PipelineHandle pipelineLayout;
    Format colorAttachmentFormat = Format::Undefined;
    PrimitiveTopology topology = PrimitiveTopology::TriangleList;
    std::span<const VertexBufferLayoutDesc> vertexBuffers;
    const char* debugName = nullptr;
};
```

实现要求：

- Descriptor 只描述 RHI 概念，不出现 Vulkan 类型。
- SPIR-V 输入必须校验空数据、4 字节对齐、magic number。
- `debugName` 只在调用期使用；backend 如需保存必须复制为 `std::string`。
- v0 只支持 vertex + fragment graphics pipeline；compute 可定义但不实现。
- Vertex layout 不要硬编码在 `vk_pipeline.cpp` 里。
- `GraphicsPipelineDesc` 不要要求 width/height。Viewport/scissor 已经是 dynamic state，尺寸应来自 command list 的 `SetViewport()` / `SetScissor()` 和 swapchain extent。
- 如果 pipeline backend 仍然需要 width/height，只能作为临时 private implementation detail，不得进入 RHI public API。
- Vertex layout validation 要检查 stride > 0、attribute format != Undefined、offset 在 stride 内、location 不重复。

验收：

- 新增 unit tests 覆盖 descriptor 默认值、非法 SPIR-V、非法 pipeline desc。
- 新增 unit tests 覆盖 triangle vertex layout：binding 0、stride 24、location 0/1、`Float32x3`。
- RHI public headers 自包含。
- Include boundary check 通过。

### PT1.T2 扩展 `RHIDevice` public resource API

允许修改：

- `engine/rendering/rhi/rhi_device.h`
- `engine/rendering/rhi/rhi_command_list.h`
- `engine/rendering/vulkan/vk_device.*`
- `engine/rendering/vulkan/vk_shader.*`
- `engine/rendering/vulkan/vk_pipeline.*`
- `engine/rendering/vulkan/vk_buffer.*`
- 相关测试

建议增量 API：

```cpp
virtual auto CreateBuffer(const BufferDesc& desc) -> Result<BufferHandle> = 0;
virtual void DestroyBuffer(BufferHandle handle) noexcept = 0;

virtual auto CreateShaderModule(const ShaderModuleDesc& desc) -> Result<ShaderHandle> = 0;
virtual void DestroyShaderModule(ShaderHandle handle) noexcept = 0;

virtual auto CreatePipelineLayout(const PipelineLayoutDesc& desc) -> Result<PipelineHandle> = 0;
virtual void DestroyPipelineLayout(PipelineHandle handle) noexcept = 0;

virtual auto CreateGraphicsPipeline(const GraphicsPipelineDesc& desc) -> Result<PipelineHandle> = 0;
virtual void DestroyGraphicsPipeline(PipelineHandle handle) noexcept = 0;

virtual auto SubmitAndPresent(RHICommandList& cmdList) -> Result<void> = 0;
```

实现要求：

- `RHIDevice` API 使用 RHI handles 和 RHI descriptors。
- Vulkan backend 内部负责把 RHI enum/desc 转成 Vulkan。
- 不再要求调用侧拿到 `VkShaderModule`。
- `SubmitAndPresent()` 接受 `RHICommandList&`，backend 内部做类型检查或虚接口，不要求上层 cast。
- 旧 Vulkan-specific helper 可以保留为 private/internal，但不要被 integration test 或 application 使用。
- `CreateGraphicsPipeline()` 内部通过 shader handles 查询 backend shader module，调用侧不得传 `VkShaderModule`。
- `CreateGraphicsPipeline()` 只能接受同一 device 创建的 handles。跨 device handle 必须失败。
- `Destroy*()` 必须容忍 invalid/stale handle，不崩溃；但调试日志可以记录 stale destroy。

验收：

- `test_triangle_frame_graph.cpp` 可以不 include `vk_device.h`、`vk_shader.h`、`vk_pipeline.h`、`vk_buffer.h`。
- RHI public API 能完成 triangle 所需的 shader、pipeline、buffer、submit。
- 默认 unit tests 通过。

### PT1.T3 Handle registry 与 stale handle 测试

允许修改：

- `engine/rendering/vulkan/vk_device.*`
- `tests/unit/rendering/*`
- 可选新增 `tests/integration/rendering/test_rhi_handle_lifetime.cpp`

任务：

- 补齐 buffer、shader、pipeline layout、graphics pipeline 的 registry 行为测试。
- 验证 destroy 后 generation 递增。
- 验证旧 handle lookup 失败。
- 验证 index 复用时旧 handle 不会命中新资源。

实现要求：

- Unit test 可以先用 mock registry 测 public handle 语义；真实 backend generation 行为需要 GPU integration 或 backend-level test。
- 如果无法在无 GPU unit test 覆盖真实 Vulkan registry，必须新增 GPU integration test 并 gated by `DUCT_ENABLE_GPU_TESTS`。
- 不要为了测试暴露 Vulkan 对象。

验收：

- 至少覆盖 `BufferHandle` 的真实 destroy/recreate stale 行为。
- Shader/pipeline handle 行为如暂未测完，必须在文档中列为未完成门禁，不能假装完成。

### PT1.T4 更新 triangle integration test 为 RHI-only

允许修改：

- `tests/integration/rendering/test_triangle_frame_graph.cpp`
- `tests/integration/rendering/CMakeLists.txt`
- 可选新增测试 helper

禁止：

- 禁止 include `engine/rendering/vulkan/**`。
- 禁止 include `<vulkan/vulkan.h>`，除非仅在独立 GPU probe helper 中，并且不参与渲染路径。
- 禁止 `static_cast<VulkanDevice&>`。

任务：

- 用 `RHIDevice` public API 创建 shader、pipeline、buffer。
- 用 `RHICommandList` 录制 draw。
- 用 `RHIDevice::SubmitAndPresent()` 提交。
- 保留 GPU/window skip 语义。

验收：

- Triangle GPU test 仍能在 GPU preset 下运行。
- 无 GPU 环境仍 skip。
- Include boundary 脚本可新增规则防止该测试再次 include Vulkan backend。

### PT1.T5 Include boundary 加固

允许修改：

- `tools/check_include_boundaries.py`

新增规则：

- `engine/rendering/rhi/**/*.h` 不得 include Vulkan/SDL/platform implementation。
- `engine/rendering/frame_graph/**` 不得 include Vulkan。
- `engine/rendering/gpu_bridge/**` 不得 include Vulkan/ECS/Resource/Scene。
- `engine/application/**` 不得 include Vulkan backend。
- `runtime-app/**` 不得 include Vulkan backend。
- `tests/integration/rendering/test_triangle_frame_graph.cpp` 不得 include Vulkan backend。

验收：

- 当前仓库通过检查。
- 人为加一条违规 include 时脚本能报出明确路径和规则。

---

## 7. PT2：Buffer 写入、Copy 与 Barrier 能力

目标：让 RHI 具备真实数据上传所需的最小能力，解除 GPU Bridge 当前阻塞。

### PT2.T0 Frame lifecycle failure policy

允许修改：

- `engine/rendering/rhi/rhi_device.h`
- `engine/rendering/vulkan/vk_device.*`
- `engine/rendering/vulkan/vk_swapchain.*`
- `engine/application/game_loop.cpp`
- tests

当前风险：

- 现有路径是 `BeginFrame()` acquire 并 reset fence，然后后续创建 command list、Frame Graph execute、submit/present。
- 如果 `BeginFrame()` 成功后，shader/pipeline/upload/Frame Graph 执行失败，runtime 不能简单 `continue`，否则可能留下未提交 command buffer 或未 advance 的 swapchain frame。

建议 API：

```cpp
virtual auto AbortFrame() noexcept -> void = 0;
```

或等价机制：

- `BeginFrame()` 返回一个 frame token/guard。
- guard 未 submit 时析构自动 abort。
- v0 可先用显式 `AbortFrame()`，后续再升级 guard。

实现要求：

- 明确状态机：Idle -> FrameAcquired -> CommandRecording -> Submitted/Presented -> Idle。
- `AbortFrame()` 用于 `BeginFrame()` 成功但未 submit/present 的错误路径。
- `AbortFrame()` 不应 present。
- 如果已经 reset fence 但没有 submit，需要保证下一帧不会永久等待该 fence。
- 对 swapchain out-of-date/suboptimal 的处理保持现有 recoverable 语义。
- `game_loop.cpp` 中所有 BeginFrame 成功后的 early return/continue/error path 必须调用 abort 或等价恢复。

验收：

- 新增测试或人工验证覆盖：BeginFrame 成功后模拟 render path failure，下一帧不会 deadlock。
- 文档注释写清 `BeginFrame()`、`SubmitAndPresent()`、`AbortFrame()` 的配对规则。

### PT2.T1 Buffer info 查询和 CPU-visible 写入

允许修改：

- `engine/rendering/rhi/rhi_device.h`
- `engine/rendering/rhi/rhi_resource_desc.h`
- `engine/rendering/vulkan/vk_device.*`
- `engine/rendering/vulkan/vk_buffer.*`
- `tests/unit/rendering/*`
- 可选新增 `tests/integration/rendering/test_vulkan_buffer_upload.cpp`

建议 API：

```cpp
struct BufferInfo {
    std::uint64_t size = 0;
    BufferUsage usage = BufferUsage::None;
    MemoryUsage memoryUsage = MemoryUsage::GpuOnly;
};

virtual auto GetBufferInfo(BufferHandle handle) const -> Result<BufferInfo> = 0;
virtual auto WriteBuffer(BufferHandle handle,
                         std::uint64_t offset,
                         std::span<const std::byte> data) -> Result<void> = 0;
```

实现要求：

- `WriteBuffer()` 只支持 CPU-visible memory。
- GPU-only buffer 写入必须返回明确 unsupported/invalid error，不要偷偷 map。
- offset + size 必须校验溢出和越界。
- 对非 host-coherent memory 需要 flush；当前实现如果只分配 HOST_COHERENT，也要在注释或 docs 里写明。

验收：

- Unit tests 覆盖 invalid handle、overflow、out-of-range、empty data。
- Integration test 或 GPU test 可以创建 CPU-visible vertex buffer 并通过 `WriteBuffer()` 填充。
- Triangle test 不再直接调用 `VulkanBuffer::Map()`。

### PT2.T2 RHI CopyBuffer v0

允许修改：

- `engine/rendering/rhi/rhi_device.h`
- `engine/rendering/rhi/rhi_command_list.h`
- `engine/rendering/vulkan/vk_device.*`
- `engine/rendering/vulkan/vk_command_list.*`
- `engine/rendering/vulkan/vk_buffer.*`

建议 API：

```cpp
virtual auto CopyBuffer(BufferHandle src,
                        BufferHandle dst,
                        std::uint64_t srcOffset,
                        std::uint64_t dstOffset,
                        std::uint64_t size) -> Result<void> = 0;
```

v0 语义：

- 可以是 immediate synchronous copy。
- 内部创建/复用 command buffer，提交后 wait idle 或 wait fence。
- 不引入 transfer queue。
- 不暴露 `VkCommandBuffer`。

实现要求：

- src 必须有 `TransferSrc` usage。
- dst 必须有 `TransferDst` usage。
- offset/size 越界返回错误。
- 失败要返回 `Result`，不要 fatal。
- 若使用 graphics queue copy，文档要说明 v0 限制。
- Immediate copy 不得复用当前 frame 正在录制的 command buffer。
- 推荐使用 backend 内部 transient command pool / command buffer，submit 后等待 fence。
- 如果 copy 在 frame 内执行，必须定义它和 current frame command pool 的互斥关系；不清楚时升级给上级模型。
- CopyBuffer 成功返回时，v0 语义应是数据对后续 GPU work 可见；如果只是 enqueue，API 名称和文档必须体现 async/pending。

验收：

- 可以用 CPU-visible staging buffer 复制到 GPU-only vertex buffer。
- GPU-only vertex buffer 不需要 map。

### PT2.T3 Resource state / barrier v0

允许修改：

- `engine/rendering/rhi/rhi_resource_desc.h`
- `engine/rendering/rhi/rhi_command_list.h`
- `engine/rendering/vulkan/vk_command_list.*`
- `engine/rendering/vulkan/vk_device.*`

建议内容：

```cpp
enum class ResourceState : std::uint16_t {
    Undefined,
    CopySrc,
    CopyDst,
    VertexBuffer,
    IndexBuffer,
    ColorAttachment,
    Present,
};
```

实现要求：

- v0 可以只覆盖 buffer copy 和 swapchain color attachment/present。
- 不做完整自动状态追踪。
- Barrier API 必须是 RHI 概念，不能传 Vulkan stage/access/layout。
- 现有 `BeginRendering()` 中硬编码 `UNDEFINED -> COLOR_ATTACHMENT` 的逻辑需要逐步收口，至少不要和未来 Frame Graph barrier 冲突。

验收：

- Copy 后能 transition 到 vertex buffer usage 或在 bind 时保证可用。
- Clear/triangle present 不回归。

---

## 8. PT3：GPU Bridge 上传 v1

目标：让 `duct_gpu_bridge` 从“接口占位”变成真实可用的 CPU 数据上传层。

### PT3.T1 CPU-visible UploadBuffer

允许修改：

- `engine/rendering/gpu_bridge/gpu_resource_bridge.h`
- `engine/rendering/gpu_bridge/gpu_resource_bridge.cpp`
- `tests/unit/rendering/test_gpu_bridge_types.cpp`
- 可选新增 `tests/integration/rendering/test_gpu_bridge_upload.cpp`

依赖：

- PT2.T1 已完成。

任务：

- `UploadBuffer()` 校验 request。
- 调用 `RHIDevice::GetBufferInfo()` 验证范围。
- 如果目标 buffer 是 `CpuToGpu`，调用 `RHIDevice::WriteBuffer()`。
- `std::span` 数据必须在函数返回前同步写入，不能保存。

验收：

- Unit test mock device 能验证调用路径。
- CPU-visible buffer 上传返回 OK。
- invalid handle、empty data、overflow、out-of-range 返回 Err。

### PT3.T2 GPU-only staging upload

允许修改：

- `engine/rendering/gpu_bridge/*`
- `engine/rendering/rhi/*`
- `engine/rendering/vulkan/*`
- 相关 tests

依赖：

- PT2.T2 CopyBuffer 已完成。

任务：

- 如果目标 buffer 是 `GpuOnly`，Bridge 创建临时 CPU-visible staging buffer。
- staging buffer usage 包含 `TransferSrc`。
- target buffer usage 必须包含 `TransferDst`。
- 写 staging，再调用 RHI CopyBuffer。
- v0 可以同步等待完成。

验收：

- Triangle vertex data 可以上传到 GPU-only vertex buffer。
- GPU Bridge 不 include Vulkan。
- 上传失败能指出阶段：create staging、write staging、copy、range validation。

### PT3.T3 Bridge frame lifecycle v1

允许修改：

- `engine/rendering/gpu_bridge/*`

任务：

- `BeginFrame()` / `EndFrame()` 目前是 no-op；保留 API，增加明确注释和统计字段。
- 可增加简单 counters：uploadedBytesThisFrame、uploadCountThisFrame。
- 不做 async，不做 JobSystem，不做 ring allocator。

验收：

- Debug log 或 stats 可显示本帧上传字节数。
- 不改变渲染结果。

---

## 9. PT4：Frame Graph 资源模型 v1

目标：Frame Graph 不再只是函数列表。先建立资源声明和执行上下文，但不做完整 transient aliasing。

### PT4.T1 ResourceHandle 与 builder v1

允许修改：

- `engine/rendering/frame_graph/frame_graph.h`
- `engine/rendering/frame_graph/frame_graph.cpp`
- `tests/unit/rendering/test_frame_graph.cpp`

建议 API：

```cpp
using ResourceHandle = std::uint32_t;

struct FrameGraphTextureDesc {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    rhi::Format format = rhi::Format::Undefined;
    const char* debugName = nullptr;
};

class FrameGraphBuilder {
public:
    auto CreateTexture(const FrameGraphTextureDesc& desc) -> ResourceHandle;
    auto ImportBackbuffer(const char* name) -> ResourceHandle;
    auto Read(ResourceHandle resource, rhi::ResourceState state) -> void;
    auto Write(ResourceHandle resource, rhi::ResourceState state) -> void;
    auto SetColorAttachment(ResourceHandle resource,
                            rhi::LoadOp loadOp,
                            rhi::StoreOp storeOp) -> void;
};
```

实现要求：

- v1 可以只记录声明，不分配 transient textures。
- `Compile()` 必须校验无效 resource handle、重复 pass name、空 callback、backbuffer attachment 存在。
- Attachment 声明必须记录 load/store ops；triangle pass 使用 `Clear + Store`。
- 不 include Vulkan。
- 不做 async compute。

验收：

- Unit tests 覆盖 invalid resource、read/write declaration、backbuffer import、attachment load/store。

### PT4.T2 ExecuteContext 和 command list 注入

允许修改：

- `engine/rendering/frame_graph/*`
- `tests/unit/rendering/test_frame_graph.cpp`
- `tests/integration/rendering/test_triangle_frame_graph.cpp`

建议 API：

```cpp
struct ExecuteContext {
    rhi::RHIDevice& device;
    rhi::RHICommandList& commandList;
};

using ExecuteCallback = std::function<Result<void>(ExecuteContext& ctx)>;
```

任务：

- Frame Graph execute callback 不再只拿 `RHIDevice&`。
- Integration test 不再捕获外部 `cmdList` 引用。
- `FrameGraph::Execute()` 需要显式传入 command list。

验收：

- Unit tests 覆盖 execute context 被传入。
- Triangle test callback 使用 `ctx.commandList`。

### PT4.T3 Backbuffer color pass helper

允许修改：

- `engine/rendering/frame_graph/*`
- `engine/rendering/rhi/rhi_rendering.h`
- `tests/integration/rendering/test_triangle_frame_graph.cpp`

任务：

- 为 “当前 swapchain backbuffer color attachment” 建立 RHI/FrameGraph 级别描述。
- Frame Graph 只声明 attachment，acquire/present 仍由 RHI/Application 管。
- Render width/height/format 从 `RHISwapchain` 查询，不硬编码 800x600 或 B8G8R8A8_SRGB。

验收：

- Triangle test 使用实际 swapchain extent 和 format。
- 窗口尺寸变化后不会继续用旧的 800x600 常量。

---

## 10. PT5：Runtime Triangle Mode

目标：把 triangle 从 integration test 推进到 runtime 可配置渲染模式，但仍保持 Phase 1 边界，不引入 Scene Renderer。

### PT5.T0 Runtime shader path policy

允许修改：

- `engine/application/*`
- `config/engine.toml`
- `README.md`
- 可选 `engine/core/config/engine_config.*`

当前风险：

- Integration test 通过 `DUCT_SHADER_DIR` 找 shader。
- Runtime exe 运行目录可能是 `build/debug/runtime-app`、IDE cwd、仓库根目录或安装目录。
- 如果不先定义 shader 根目录，小模型容易写出依赖当前工作目录的脆弱代码。

推荐短期策略：

- 在 config 中增加可选 `rendering.shader_dir = "shaders"`，默认相对仓库根目录或进程 cwd。
- 更稳的 v0：CMake 给 `duct_application` 或 `duct_runtime` 注入 `DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"`，仅开发期使用；README 明确这是 Phase 1 dev path。
- 二选一即可，不要同时做复杂资源系统。

实现要求：

- shader path 解析失败要输出完整尝试路径。
- 不引入 Resource/VFS asset pipeline。
- 不假设用户一定从仓库根目录启动。
- Runtime 和 integration test 的 shader 查找策略可以不同，但都要可诊断。

验收：

- 从 build 目录直接运行 runtime 能找到 triangle SPIR-V。
- 从仓库根目录运行 runtime 能找到 triangle SPIR-V。
- 临时改错 shader path 时，Application 返回明确 Err。

### PT5.T1 增加 rendering mode 配置

允许修改：

- `engine/core/config/engine_config.h`
- `engine/core/config/engine_config.cpp`
- `config/engine.toml`
- `tests/unit/core/test_engine_config.cpp`

建议：

```toml
[rendering]
mode = "clear" # clear | triangle
```

实现要求：

- 默认值为 `clear`，不破坏 Phase 0 行为。
- 支持 `"clear"` 和 `"triangle"`。
- 非法值返回 `FileCorrupted` 或已有等价错误，不 silent fallback。

验收：

- Config unit test 覆盖默认值、clear、triangle、非法值。

### PT5.T2 Application 链接 FrameGraph/GPUBridge

允许修改：

- `engine/application/CMakeLists.txt`
- `engine/application/*`

任务：

- `duct_application` 链接 `duct_frame_graph` 和 `duct_gpu_bridge`。
- Application 仍不得 include Vulkan backend。
- 如果新增 private helper，放在 `engine/application/`，例如：
  - `triangle_render_path.h`
  - `triangle_render_path.cpp`

验收：

- Include boundary check 通过。
- `duct_runtime` 不直接依赖 Vulkan backend header。

### PT5.T3 TriangleRenderPath v0

允许修改：

- `engine/application/triangle_render_path.*`
- `engine/application/application_internal.h`
- `engine/application/application.cpp`
- `engine/application/game_loop.cpp`
- `shaders/triangle/*`

任务：

- 在 Application 初始化时，如果 `rendering.mode == "triangle"`，创建 triangle render path。
- 加载 `shaders/triangle/*.spv`。
- 通过 RHI public API 创建 shader、pipeline layout、pipeline、vertex buffer。
- 通过 GPU Bridge 上传 vertex data。
- 每帧通过 Frame Graph pass 录制 triangle draw。
- Shutdown 时释放 pipeline、shader、buffer。

实现要求：

- 不要把 triangle 逻辑塞进 `game_loop.cpp` 过多；用 helper 控制生命周期。
- shader 文件找不到时，Application 创建或启动返回 Err，日志写清路径。
- 默认 clear mode 不初始化 triangle resources。
- Resize 后使用新的 swapchain extent；pipeline 如需重建，明确处理或返回 TODO error。

验收：

- `rendering.mode = "clear"`：行为与当前一致。
- `rendering.mode = "triangle"`：runtime 显示 triangle。
- 无 shader 文件时错误可诊断。

### PT5.T4 Clear path 降级为 compatibility wrapper

允许修改：

- `engine/rendering/rhi/rhi_device.h`
- `engine/rendering/vulkan/vk_device.cpp`
- `engine/application/game_loop.cpp`
- `README.md`

任务：

- `ClearAndPresent()` 保留，但文档注释明确它是 Phase 0 compatibility。
- 新 runtime triangle path 不调用它。
- 后续 clear mode 可以继续调用它，或实现为 Frame Graph clear pass。

验收：

- Clear test 不回归。
- Triangle runtime 不依赖 `ClearAndPresent()`。

---

## 11. PT6：Texture / Sampler / Descriptor v0

目标：完成 triangle 之后的下一条 Rendering Core 能力线，为 textured quad、material 参数、postprocess 做准备。

这组任务不是 PT5 的前置条件，但它是 Phase 1 后半段的重点。

### PT6.T1 Texture2D create/destroy

允许修改：

- `engine/rendering/rhi/rhi_resource_desc.h`
- `engine/rendering/rhi/rhi_device.h`
- 新增 `engine/rendering/vulkan/vk_texture.h`
- 新增 `engine/rendering/vulkan/vk_texture.cpp`
- `engine/rendering/rhi/CMakeLists.txt`
- tests

任务：

- 支持 `TextureDimension::Texture2D`。
- 支持 sampled、color attachment、transfer dst usage。
- 创建 image、allocate memory、bind memory、image view。
- 不做 mip generation。
- 不做 1D/3D/Cube。

验收：

- GPU integration test 能创建并销毁 2D texture。
- invalid desc 返回 Err。
- RHI public headers 不泄漏 Vulkan。

### PT6.T2 Sampler create/destroy

允许修改：

- `engine/rendering/rhi/rhi_device.h`
- 新增 `engine/rendering/vulkan/vk_sampler.h`
- 新增 `engine/rendering/vulkan/vk_sampler.cpp`
- tests

任务：

- 支持 nearest/linear filter。
- 支持 repeat/clamp address mode。
- anisotropy 默认关闭，或仅在 device feature 支持时启用。

验收：

- 创建默认 sampler 成功。
- 非法 anisotropy 返回 Err。

### PT6.T3 Descriptor layout/set v0

允许修改：

- 新增 `engine/rendering/rhi/rhi_descriptor.h`
- `engine/rendering/rhi/rhi_device.h`
- 新增 `engine/rendering/vulkan/vk_descriptor.*`
- tests

v0 范围：

- 支持 uniform buffer。
- 支持 combined image sampler。
- 支持单 set，少量 bindings。
- 不做 bindless。
- 不做 descriptor indexing。
- 不做 reflection。

验收：

- 可以创建 descriptor layout、allocate set、update uniform buffer、update texture sampler。
- RHI command list 可以 bind descriptor set。

### PT6.T4 Textured quad integration test

允许修改：

- `tests/integration/rendering/test_textured_quad.cpp`
- `shaders/textured_quad/*`
- `tests/integration/rendering/CMakeLists.txt`

目标：

- 在 triangle 后新增一个更能验证 RHI/descriptor/texture/upload 的 GPU test。

验收：

- GPU preset 下可运行。
- 默认 CI 不运行。
- 无 GPU/window skip。

---

## 12. PT7：测试、CI、文档收口

### PT7.T1 测试标签和 preset 整理

允许修改：

- `tests/**/CMakeLists.txt`
- `CMakePresets.json`
- `.github/workflows/ci.yml`
- `README.md`

要求：

- CPU unit tests 标记 `unit`。
- GPU/window tests 标记 `integration;gpu;window`。
- Benchmark 标记 `benchmark`。
- CI 只跑 unit 和 include boundary。
- GPU preset 明确 opt-in。

验收：

- `ctest --preset debug` 默认 0 failure。
- `ctest --preset debug-gpu` 只跑 GPU label。

### PT7.T2 README 更新

允许修改：

- `README.md`

内容要求：

- 当前状态：Phase 1 post-triangle work。
- 默认运行 clear mode。
- 如何切换 triangle mode。
- 如何运行 GPU tests。
- 无 GPU/window 环境的 skip 语义。
- 明确 Phase 2 尚未开始。

验收：

- README 不再只说 “下一步做 triangle”。
- README 和本文档不冲突。

### PT7.T3 Phase 1 状态表维护

允许修改：

- `docs/implementation/phase-1-post-triangle-plan.md`
- `docs/implementation/phase-1-next-plan.md` 可选，仅做状态备注

任务：

- 每完成一个 PT phase，在文档变更追踪中记录日期和验证命令。
- 不要求每个小任务都改架构文档，除非 public API 或模块依赖真实变化。

验收：

- 后续模型可以从文档判断下一步任务，不会重复做已完成项。

---

## 13. 推荐派发批次

### Batch A：低风险确认任务

适合中等模型：

1. PT0.T1 状态快照。
2. PT0.T2 默认无 GPU 验证。
3. PT7.T1 测试标签检查。

门禁：

- 不改核心渲染代码。
- 只修明显配置/文档错误。

### Batch B：RHI public API clean-up

适合强模型：

1. PT1.T0 RHI 基础枚举。
2. PT1.T1 Shader/Pipeline descriptors。
3. PT1.T2 `RHIDevice` public API。
4. PT1.T3 handle registry 与 stale handle 测试。
5. PT1.T4 triangle integration RHI-only。
6. PT1.T5 include boundary。

门禁：

- Triangle test 不再 include Vulkan backend。
- RHI headers 不出现 Vulkan。

### Batch C：Upload foundation

适合强模型：

1. PT2.T0 Frame lifecycle failure policy。
2. PT2.T1 WriteBuffer。
3. PT2.T2 CopyBuffer。
4. PT2.T3 ResourceState/Barrier v0。
5. PT3.T1 CPU-visible UploadBuffer。
6. PT3.T2 GPU-only staging upload。

门禁：

- GPU Bridge 真实上传。
- GPU Bridge 不 include Vulkan。

### Batch D：Frame Graph v1

适合中强模型：

1. PT4.T1 ResourceHandle/builder。
2. PT4.T2 ExecuteContext。
3. PT4.T3 Backbuffer helper。

门禁：

- Triangle test 不捕获外部 command list。
- Frame Graph 仍不 include Vulkan。

### Batch E：Runtime triangle

适合强模型：

1. PT5.T0 runtime shader path policy。
2. PT5.T1 config mode。
3. PT5.T2 application link。
4. PT5.T3 TriangleRenderPath。
5. PT5.T4 clear compatibility。

门禁：

- Runtime 可通过 config 切换 triangle。
- Application 不 include Vulkan backend。

### Batch F：Texture/descriptor lane

适合强模型：

1. PT6.T1 Texture2D。
2. PT6.T2 Sampler。
3. PT6.T3 Descriptor v0。
4. PT6.T4 Textured quad test。

门禁：

- 不做 bindless。
- 不做 Resource asset pipeline。

---

## 14. 可直接派发的小任务卡

### 卡片 S1：Triangle test RHI-only

任务：

- 修改 `tests/integration/rendering/test_triangle_frame_graph.cpp`。
- 移除 `engine/rendering/vulkan/**` includes。
- 移除 `static_cast<VulkanDevice&>`。
- 使用 `RHIDevice` public API 完成 shader/pipeline/buffer/submit。

依赖：

- PT1.T0、PT1.T1 和 PT1.T2 已完成。

禁止：

- 不改 Application。
- 不改 Frame Graph API，除非 PT4 已开始。
- 不引入新依赖。

验收：

- GPU preset 下 triangle test 可运行。
- Include boundary check 通过。

### 卡片 S2：GPU Bridge CPU-visible upload

任务：

- 实现 `GPUResourceBridge::UploadBuffer()` 对 `CpuToGpu` buffer 的真实上传。
- 使用 `RHIDevice::GetBufferInfo()` 和 `RHIDevice::WriteBuffer()`。

依赖：

- PT2.T1 已完成。

禁止：

- 不 include Vulkan。
- 不创建 staging buffer。
- 不做 async。

验收：

- Unit tests 覆盖成功和失败路径。
- `UploadBuffer()` 不再对所有请求返回 not implemented。

### 卡片 S3：Frame Graph ExecuteContext

任务：

- 把 `ExecuteCallback` 从 `Result<void>(RHIDevice&)` 改为 `Result<void>(ExecuteContext&)`。
- `ExecuteContext` 至少包含 `RHIDevice&` 和 `RHICommandList&`。
- 更新 tests。

禁止：

- 不 include Vulkan。
- 不做 transient allocation。
- 不做 async compute。

验收：

- Unit tests 通过。
- Triangle test 不捕获外部 command list。

### 卡片 S4：Rendering mode config

任务：

- 在 `EngineConfig::RenderingConfig` 中加入 `mode`。
- 支持 `clear` 和 `triangle`。
- 更新 config parser 和 unit test。

禁止：

- 不实现 triangle runtime。
- 不修改 RHI。

验收：

- 默认 mode 为 `clear`。
- 非法 mode 返回配置解析错误。

### 卡片 S5：Application include boundary

任务：

- 扩展 `tools/check_include_boundaries.py`。
- 防止 `engine/application/**` 和 `runtime-app/**` include Vulkan backend。
- 防止 `test_triangle_frame_graph.cpp` include Vulkan backend。

禁止：

- 不修改生产代码。

验收：

- 当前仓库通过。
- 临时加违规 include 时脚本能报错。

---

## 15. 强模型任务清单

以下任务不要单独交给弱模型：

- PT1.T0：RHI 基础枚举边界，尤其是 vertex format 与 render target format 的语义拆分。
- PT1.T2：`RHIDevice` public API 迁移。
- PT1.T3：真实 backend registry/stale handle 测试。
- PT2.T0：Frame lifecycle failure policy。
- PT2.T2：CopyBuffer immediate submit。
- PT2.T3：ResourceState/Barrier。
- PT3.T2：GPU-only staging upload。
- PT4.T3：Backbuffer resource/execution model。
- PT5.T3：TriangleRenderPath lifecycle。
- PT6.T3：Descriptor layout/set v0。

原因：这些任务涉及 Vulkan 同步、跨帧资源生命周期、RHI 抽象边界或 Application 生命周期，错误会污染后续所有 Phase。

---

## 16. 里程碑门禁

### M1：RHI clean triangle

- Triangle GPU test 不 include Vulkan backend。
- Triangle GPU test 不 cast `VulkanDevice`。
- RHI public API 足够创建 shader、pipeline、buffer、submit。
- Include boundary check 通过。

### M2：Upload usable

- `RHIDevice::WriteBuffer()` 可写 CPU-visible buffer。
- `RHIDevice::CopyBuffer()` 可从 staging 复制到 GPU-only buffer。
- `GPUResourceBridge::UploadBuffer()` 支持 CPU-visible 和 GPU-only。
- Triangle vertex buffer 可通过 GPU Bridge 上传。

### M3：Frame Graph resource v1

- Frame Graph 有 resource handles、backbuffer import、read/write declarations。
- Execute callback 使用 `ExecuteContext`。
- Triangle pass 不捕获外部 command list。
- Frame Graph 不 include Vulkan。

### M4：Runtime triangle

- `rendering.mode = "clear"` 默认工作。
- `rendering.mode = "triangle"` 显示 triangle。
- Application 不 include Vulkan backend。
- shader 缺失、pipeline 创建失败、upload 失败都有明确错误。

### M5：Texture/descriptor lane

- Texture2D、Sampler、Descriptor layout/set v0 可用。
- Textured quad GPU test 可运行。
- 仍未进入 Resource asset pipeline 和 Scene Renderer。

---

## 17. 立即下一步建议

第一轮建议派发：

1. PT1.T0：补齐 RHI 基础枚举，尤其是 `VertexFormat`、`LoadOp`、`StoreOp`。
2. PT1.T1：定义 RHI shader/pipeline descriptors。
3. PT1.T2：把 buffer/shader/pipeline/submit 提升到 `RHIDevice` public API。
4. PT1.T4：把 triangle integration test 改成 RHI-only。
5. PT2.T0：定义 BeginFrame 成功后失败时的 abort/recovery 语义。
6. PT2.T1：实现 `WriteBuffer()` 和 `GetBufferInfo()`。

这批完成后，当前 triangle spike 会从 “backend 直连测试” 变成真正的 RHI 能力，并且 runtime 错误路径不会留下不明确的 frame 状态。随后再做 GPU Bridge 上传和 Frame Graph resource model，风险更低。

---

## 18. 变更追踪

| 日期 | 变更 | 说明 |
|------|------|------|
| 2026-04-28 | 初始创建 | 基于当前仓库 post-triangle 状态创建下一步实施计划，聚焦 Rendering Core 稳定化 |
| 2026-04-28 | Review 补强 | 补充 vertex format/layout、load/store ops、frame abort/recovery、runtime shader path、handle registry 测试等遗漏门禁 |
| 2026-04-28 | PT0-PT7 完成 | 全部批次完成：RHI 去 Vulkan 化、Buffer write/copy、GPU Bridge 上传、Frame Graph resource model v1、Runtime Triangle Mode、Texture/Sampler 接口、README 更新；62/62 测试通过、include boundary 通过 |
| 2026-04-29 | Texture/Descriptor 完成 | PT6 后续 Texture/Sampler/Descriptor v0 已落地：Vulkan Texture2D/Sampler、descriptor layout/set/update/bind、GPU Bridge `UploadTexture2D`、runtime `textured_quad` mode 和 GPU integration test。详见 `docs/implementation/phase-1-texture-descriptor-plan.md` |
