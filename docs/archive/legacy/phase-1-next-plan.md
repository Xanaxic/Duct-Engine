# Phase 1 下一步实施计划 — RHI 完整化 + Frame Graph + Shader + GPU Bridge + 三角形

> 文档性质：可分发给次级模型执行的任务计划。
> 当前基线：Phase 0 代码已落地，Phase 1 rendering-core work 已启动。`cmake --preset debug-vcpkg`、`cmake --build --preset debug-vcpkg`、`ctest --preset debug --output-on-failure` 是默认验证入口。当前默认 CTest 注册 63 个条目，61 个默认启用，2 个 GPU/window integration tests 需通过 GPU preset 显式启用。
> 核心目标：从“Vulkan 清屏”推进到“通过 Frame Graph 渲染一个基础三角形”，并形成可维护的 RHI/Shader/GPU Bridge 基础。
> 约束来源：`.github/copilot-instructions.md`、`docs/engineering/agent-coding-guidelines.md`、`docs/engineering/project-coding-overrides.md`、`docs/architecture/01-core/03a-rendering-rhi.md`、`docs/architecture/01-core/03b-gpu-resource-bridge.md`。

复审补强摘要：

- RHI handle 不是 typedef 任务，必须同时定义 device-owned registry、generation 失效、destroy 语义和测试口径。
- GPU Bridge v0 只能依赖 RHI 暴露的 buffer/copy/barrier 能力，不能为了上传方便直接 include Vulkan。
- Shader v0 即使选择提交 `.spv`，也必须保留源文件、生成命令和可复现说明，不能交付黑盒二进制。
- GPU/window integration test 必须区分环境 skip、测试配置错误和引擎失败，不能 silent exit 或 assert。
- Frame Graph v0 可以顺序执行，但必须保留 pass 声明、resource 声明、execute callback 的边界，不要退化成“函数列表”。
- `duct_rhi -> duct_platform` 是当前真实状态。普通任务不要顺手重构 headless RHI；如需拆分必须升级给上级模型。

---

## 0. 当前状态复核

### 0.1 已完成

- `duct_core`：Result、Log、CVar、EngineConfig、Memory、Profiler、VFS、TypeRegistry、Math。
- `duct_platform`：SDL3 初始化、主窗口、事件转换、事件队列、输入快照、Timer、Vulkan surface bridge。
- `duct_rhi`：Vulkan instance、debug messenger、physical device、logical device、surface、swapchain、frame data、clear/present。
- `duct_application`：Application 生命周期、Game loop、config 接入、runtime 主循环。
- 测试：core/math/platform/rendering unit tests、math benchmark、disabled Vulkan clear integration test。
- CI：Windows/Linux build、依赖边界检查、unit 标签测试。

### 0.2 已验证命令

本机验证结果：

```powershell
& 'C:\Program Files\CMake\bin\cmake.exe' --preset debug-vcpkg
& 'C:\Program Files\CMake\bin\cmake.exe' --build --preset debug-vcpkg
& 'C:\Program Files\CMake\bin\ctest.exe' --preset debug --output-on-failure
python tools\check_include_boundaries.py --root .
```

结果：

- Configure：通过。
- Build：通过，Ninja 报告 `no work to do`。
- CTest：63 个条目注册，61 个默认启用；2 个 GPU/window integration tests disabled，需 GPU preset 显式启用。
- Include boundary check：通过。

### 0.3 当前风险

- `duct_test_vulkan_clear.exe` 直接运行返回 exit code 1 且没有输出。这个测试不能作为可靠诊断门禁。
- README 宣称 Phase 0 完成，但 Vulkan clear 的本地手动测试仍需要更可诊断的输出。
- RHI 目前只有清屏路径，没有长期 RHI resource/command/pipeline 抽象。
- RHI public header 当前边界基本干净，后续 Phase 1 最容易因为贪快泄漏 Vulkan 类型。
- `duct_rhi` 当前链接 `duct_platform`，这是 Phase 0 surface 创建需要。后续如果要拆出 headless RHI，需要单独设计，不要让小模型顺手重构。
- `docs/architecture/05-infrastructure/module-registry.md` 里 RHI 的理想依赖和当前 CMake 真实依赖可能不完全一致。执行任务时以当前 CMake 为事实，以架构文档为方向；不允许小模型擅自做跨模块重构。

---

## 1. 总方向

下一步不要进入 ECS、Scene Renderer、PBR、Resource asset pipeline 或 Editor。Phase 1 的正确方向是：

1. 先把 Phase 0 的 GPU/window 验证变成可诊断、可跳过、可手动执行。
2. 把 RHI 从“清屏 API”扩展到可创建 buffer、texture、shader、pipeline、command list 的最小稳定接口。
3. 实现 Vulkan backend 对这些 RHI 概念的最小映射。
4. 建立 Shader System 第一版，能编译或加载三角形 shader。
5. 建立 Frame Graph v0，哪怕先很小，也要让三角形通过 Frame Graph pass 执行。
6. 建立 GPU Resource Bridge v0，先处理 staging upload 和每帧资源回收，不做完整 bindless。
7. 用 `duct_runtime` 或 integration test 渲染一个基础三角形。

推荐大阶段：

```text
P1.R0 Phase 0 交付复核与 GPU 测试诊断
  -> P1.R1 RHI public contract 完整化
  -> P1.R2 Vulkan resource backend
  -> P1.R3 Command list、frame sync、pipeline
  -> P1.R4 Shader System v0
  -> P1.R5 Frame Graph v0
  -> P1.R6 GPU Resource Bridge v0
  -> P1.R7 Triangle render 闭环
  -> P1.R8 测试、CI、文档收口
```

---

## 2. 给次级模型的统一执行协议

每个任务派发时必须附上本节。

### 2.1 必读文件

所有任务必读：

- `.github/copilot-instructions.md`
- `docs/engineering/agent-coding-guidelines.md`
- `docs/engineering/project-coding-overrides.md`
- `docs/architecture/05-infrastructure/error-policy.md`
- `docs/architecture/05-infrastructure/module-registry.md`
- `docs/architecture/01-core/03a-rendering-rhi.md`
- 本任务负责目录的现有代码和 CMake

按任务额外阅读：

- GPU Bridge 任务：`docs/architecture/01-core/03b-gpu-resource-bridge.md`
- Shader/Frame Graph 任务：`docs/architecture/01-core/03a-rendering-rhi.md` 的 Shader System、Frame Graph 章节
- Application integration 任务：`docs/architecture/05-infrastructure/12-application.md`
- 测试任务：`docs/architecture/05-infrastructure/28-testing.md`
- GPU feature 检查任务：`docs/architecture/05-infrastructure/gpu-feature-profile.md`

### 2.2 禁止事项

- 不要实现 ECS、Scene、Resource asset pipeline、Material、PBR、Editor。
- 不要把 Vulkan 类型暴露进 `engine/rendering/rhi/*.h`。
- 不要让 `runtime-app` include `engine/rendering/vulkan/**`。
- 不要在普通任务中改变模块依赖方向。
- 不要擅自引入 shaderc、glslang、DXC、SPIRV-Cross 等依赖；依赖引入必须是单独任务。
- 不要把 Phase 0 `ClearAndPresent()` 当成长期渲染入口；Phase 1 应逐步迁移到 command list / Frame Graph。
- 不要一次性做“完整引擎渲染器”。每个任务只完成一层明确能力。
- 不要通过 disabled 测试掩盖失败。需要跳过时必须有清晰 skip 原因。
- 不要让 `engine/rendering/gpu_bridge/**` include Vulkan header。GPU Bridge 只能调用 RHI。
- 不要让 `engine/rendering/frame_graph/**` include Vulkan header。Frame Graph 只认识 RHI resource/pass 概念。
- 不要把临时 `std::span`、局部数组、栈内存指针保存到跨帧或异步执行对象里。
- 不要提交无法再生成的 `.spv`。如果提交 `.spv`，必须一起提交源文件、生成命令和校验说明。

### 2.3 必须升级给上级模型的情况

次级模型遇到以下情况必须停止并汇报：

- 需要新增第三方依赖或修改 `vcpkg.json`。
- 需要重写 RHI public API，而不是增量扩展。
- 需要改 `duct_platform` / `duct_rhi` / `duct_application` 的 target 依赖方向。
- Vulkan feature requirement 与 Phase 1 目标冲突。
- 需要支持无窗口 headless RHI。
- 三角形渲染需要绕过 Frame Graph 才能跑通。
- GPU 测试在本机失败但没有输出。
- RHI handle 设计影响资源生命周期、跨帧销毁或多线程访问。
- Frame Graph 需要接触 `VkImage`、`VkCommandBuffer`、`VkSemaphore` 等 Vulkan 类型。
- GPU Bridge 需要直接调用 Vulkan 才能完成任务，说明 RHI contract 不足，必须先补 RHI。

### 2.4 每个任务交付清单

每个任务完成时必须写：

- 修改文件列表。
- 新增/修改 API 列表。
- 依赖变化：CMake target、vcpkg、include 边界。
- 测试变化：新增测试名、标签、是否默认运行。
- 实际验证命令和结果。
- 未完成项和下一任务风险。

### 2.5 Phase 1 硬边界

本节是给次级模型的“不可自由发挥区”。任何任务只要碰到这些边界，优先按本节执行。

#### 2.5.1 RHI 资源所有权

- `RHIDevice` 或 Vulkan backend 内部 registry 拥有真实 GPU 资源。
- `BufferHandle`、`TextureHandle`、`ShaderHandle`、`PipelineHandle` 等 handle 只保存 `index + generation + type identity`，不拥有资源。
- destroy 后必须递增 generation 或等价失效机制，旧 handle 再访问必须失败或返回明确错误。
- handle 只能被创建它的 `RHIDevice` 解释。不要设计跨 device 全局 handle。
- Phase 1 v0 使用显式 destroy 或 device teardown 统一销毁，不引入 `shared_ptr` 资源所有权。

#### 2.5.2 Command List 与 frame lifecycle

- v0 只支持主线程、单 graphics queue、primary command buffer。
- command list 生命周期绑定当前 frame-in-flight，不能跨 frame 保存后复用。
- swapchain acquire 成功后才 reset fence，避免 Phase 0 已规避的 deadlock 回归。
- out-of-date/suboptimal 是可恢复状态，device lost 才是不可恢复错误。
- recoverable Vulkan error 返回 `Result`，不要用 fatal macro 直接终止进程。

#### 2.5.3 Shader 输入与可复现性

- Shader 源文件是权威输入，SPIR-V 是派生产物。
- 如果 Phase 1 提交 `.spv`，同目录必须有 `.glsl` 源文件和 README/脚本说明生成命令。
- 如果引入 `glslangValidator`、`glslc`、`shaderc` 或 DXC，必须单独做依赖决策任务。
- v0 不做 reflection、include graph、hot reload、material parameter binding。

#### 2.5.4 GPU Bridge v0 范围

- 只做 CPU 数据到 RHI buffer 的上传。
- 不做 bindless descriptor table、texture streaming、asset GUID、ResourceManager 集成。
- 不做 JobSystem、transfer queue、多线程 upload。
- 如果 RHI 没有 copy/update/barrier 能力，GPU Bridge 任务只能先补接口或停止汇报，不能绕到 Vulkan。

#### 2.5.5 测试返回语义

- GPU/window 测试成功返回 `0`。
- 环境缺失导致无法运行时返回 `0` 并打印 `SKIP: <reason>`，确保 CI 不因无 GPU/window 失败。
- 引擎逻辑失败返回 `1` 并打印具体阶段和错误。
- 测试配置错误返回 `2`，例如 shader 文件不存在、测试 fixture 缺失、命令行参数非法。

---

## 3. P1.R0：Phase 0 交付复核与 GPU 测试诊断

目标：先把“清屏是否真的可运行”这件事变成可诊断事实。不要急着写 Frame Graph。

### P1.R0.T1 修复 Vulkan clear 集成测试诊断

负责文件：

- `tests/integration/rendering/test_vulkan_clear.cpp`
- `tests/integration/rendering/CMakeLists.txt`
- 可选 `engine/core/log/*`

目标：

- `duct_test_vulkan_clear.exe` 失败时必须输出原因。
- 无 Vulkan loader/GPU/display 时必须 skip，不要 silent exit。
- SDL 初始化失败、window 创建失败、instance 创建失败、device 创建失败都要打印具体 message。

实现要求：

- 不要使用 `assert()` 作为主要错误处理；integration test 应打印错误并返回明确 code。
- 每个 `Result` 失败都输出 `GetError()` 和 `GetMessage()`。
- 测试开头打印：是否有 Vulkan loader、是否有 physical device、SDL video driver、是否创建 window。
- 对于 CI，保持默认 `DISABLED TRUE` 或只在显式选项开启时运行。
- `HasVulkanCapableGPU()` 不能只检查 loader。至少区分 loader、instance、physical device、surface extension、window surface 创建失败。
- SDL 失败必须打印 `SDL_GetCurrentVideoDriver()` 和 `SDL_GetError()`；如果没有当前 driver，也要明确写 `none`。
- validation layer 不存在不能让测试失败，除非测试明确声明 validation layer 是必需条件。
- 测试返回语义必须符合 2.5.5：环境缺失是 `SKIP`，引擎失败才是 failure。

验收：

- 本地直接运行 exe 时，不管成功或失败，都有可读输出。
- CTest disabled 状态不变，除非新增显式 GPU preset。

### P1.R0.T2 增加手动 GPU 测试入口

负责文件：

- `CMakePresets.json`
- `tests/integration/rendering/CMakeLists.txt`
- `README.md`

目标：

- 提供一个明确命令运行 GPU/window 测试。

建议：

```powershell
ctest --test-dir build/debug -L "gpu" --output-on-failure
```

但 disabled test 不会被普通 label 跑起。可以选择：

- 新增 CMake option `DUCT_ENABLE_GPU_TESTS`，ON 时不 disable。
- 或保留 disabled，README 给出直接运行 exe 的路径。

推荐：新增 `DUCT_ENABLE_GPU_TESTS`，默认 OFF。

验收：

- 默认 CI 不跑 GPU 测试。
- 本地配置 `-DDUCT_ENABLE_GPU_TESTS=ON` 后，CTest 可以调度 GPU 测试。
- GPU/window 测试标签至少包含 `integration;gpu;window`。
- README 明确默认测试只覆盖 CPU/unit，GPU/window 需要显式打开。

### P1.R0.T3 Phase 0 状态文档校准

负责文件：

- `README.md`
- `docs/implementation/phase-0-plan.md`
- 可选 `docs/implementation/post-math-roadmap.md`

目标：

- 明确 Phase 0 当前是“启用测试全绿，GPU clear 手动测试待诊断/待环境验证”还是“GPU clear 已在本机验证”。

验收：

- README 不再含糊宣称所有 GPU 路径都已默认测试。
- 文档列出当前验证命令和 disabled test 原因。

---

## 4. P1.R1：RHI Public Contract 完整化

目标：先定义 RHI 长期接口，再写 Vulkan 实现。不要先在 Vulkan 层堆代码再倒推接口。

### P1.R1.T1 RHI Handles 与 Descriptor Types

负责文件：

- `engine/rendering/rhi/rhi_types.h`
- 新增 `engine/rendering/rhi/rhi_handles.h`
- `engine/rendering/rhi/CMakeLists.txt`
- `tests/unit/rendering/test_rhi_types.cpp`

建议内容：

- `BufferHandle`
- `TextureHandle`
- `SamplerHandle`
- `ShaderHandle`
- `PipelineHandle`
- `DescriptorSetHandle`
- `CommandListHandle`
- generation + index 形式，避免裸指针长期暴露。

实现要求：

- Handle 是轻量值类型，trivially copyable。
- 无效 handle 有明确值。
- 不包含 Vulkan 类型。
- 不引入资源系统 GUID。
- Handle 不拥有资源，不析构 GPU 对象，不保存 backend 指针。
- 每种 handle 只能和同类型比较；不要让 `BufferHandle` 可以误传成 `TextureHandle`。
- 提供 `IsValid()`、`Reset()` 或等价 helper，避免业务代码手写 magic invalid 值。
- 如果实现 generic handle 模板，必须保持 public API 简单，不要暴露模板细节污染调用侧。

验收：

- 单元测试覆盖 invalid、equality、generation、hash。
- 单元测试覆盖 destroy/recreate 后旧 generation 不能误命中新资源。若本任务暂不实现 registry，必须在后续 registry 任务里列为门禁。

### P1.R1.T2 Buffer/Texture/Sampler 描述符

负责文件：

- `engine/rendering/rhi/rhi_types.h`
- 新增 `engine/rendering/rhi/rhi_resource_desc.h`
- `tests/unit/rendering/test_rhi_resource_desc.cpp`

建议内容：

- `BufferDesc { size, usage, memoryUsage, debugName }`
- `TextureDesc { width, height, depth, mipLevels, arrayLayers, format, usage, samples, debugName }`
- `SamplerDesc { filter, addressMode, mipLodBias, anisotropy }`
- `ResourceState` / `TextureLayout` 可先简化。

实现要求：

- usage enum 使用 bit flags，但提供安全 helper。
- desc 校验函数返回 `Result<void>`。
- 只定义 RHI 概念，不写 Vulkan 创建。
- `debugName` 不能保存悬挂 `std::string_view`。要么 desc 只在调用期使用，要么 backend 复制为 `std::string`。
- `MemoryUsage` 必须定义清楚：GPU-only、CPU-to-GPU、GPU-to-CPU 是否支持 map、是否允许 vertex/index/uniform。
- 如果 Texture v0 只实现 2D，1D/3D/Cube 要在 desc validation 或 backend creation 中明确返回 unimplemented。

验收：

- 测试覆盖非法 size、非法 format、zero extent、flag 组合。
- 测试覆盖 debug name 空值合法、过长 name 不崩溃。

### P1.R1.T3 Command、Pipeline、Render Target 描述符

负责文件：

- 新增 `engine/rendering/rhi/rhi_command_list.h`
- 新增 `engine/rendering/rhi/rhi_pipeline.h`
- 新增 `engine/rendering/rhi/rhi_rendering.h`
- `engine/rendering/rhi/rhi_device.h`
- `tests/unit/rendering/test_rhi_descriptors.cpp`

建议 API：

```cpp
class RHICommandList {
public:
    virtual auto Begin() -> Result<void> = 0;
    virtual auto End() -> Result<void> = 0;
    virtual auto BeginRendering(const RenderingInfo& info) -> Result<void> = 0;
    virtual auto EndRendering() -> Result<void> = 0;
    virtual auto SetPipeline(PipelineHandle pipeline) -> Result<void> = 0;
    virtual auto SetViewport(const Viewport& viewport) -> Result<void> = 0;
    virtual auto SetScissor(const math::IntRect& rect) -> Result<void> = 0;
    virtual auto Draw(std::uint32_t vertexCount,
                      std::uint32_t instanceCount,
                      std::uint32_t firstVertex,
                      std::uint32_t firstInstance) -> Result<void> = 0;
};
```

实现要求：

- API 能支撑三角形即可，不要一次性加 mesh shader、indirect、compute 全量。
- `RenderingInfo` 可以只支持 color attachment。
- Depth attachment 可定义但不用实现。
- 明确 command list 状态机：Initial -> Recording -> InRendering -> Executable -> Submitted。
- 非法状态调用必须返回错误或 debug assert，不能静默 no-op。
- v0 不引入 thread-local command pool。command pool 归 frame/backend 管理。

验收：

- public headers 自包含。
- `runtime-app` 不需要 include 这些低层 headers，先通过 tests 验证。

---

## 5. P1.R2：Vulkan Resource Backend

目标：为 RHI resource desc 提供 Vulkan 实现。先做 buffer 和 swapchain image view 以支撑三角形。

### P1.R2.T1 Vulkan Buffer

负责文件：

- 新增 `engine/rendering/vulkan/vk_buffer.h`
- 新增 `engine/rendering/vulkan/vk_buffer.cpp`
- `engine/rendering/vulkan/vk_device.*`
- `engine/rendering/rhi/CMakeLists.txt`
- `tests/unit/rendering/test_rhi_buffer_desc.cpp`
- 可选 `tests/integration/rendering/test_vulkan_buffer.cpp`

目标：

- 创建 vertex buffer / uniform buffer 的最小路径。

实现要求：

- Phase 1 可先手写 `vkAllocateMemory`，VMA 接入放独立任务。
- 必须正确选择 memory type。
- CPU-visible buffer 支持 map/unmap 或 upload。
- 销毁顺序清晰，move-only。
- 创建前先执行 RHI desc validation，失败时不要进入 Vulkan 调用。
- 支持 Vulkan debug name：有 `debugName` 时设置 object name；不可用时静默跳过。
- map 只允许 CPU-visible memory。GPU-only buffer map 必须返回错误。
- 明确 destruction order：buffer view/引用先清，再 destroy buffer，再 free memory。

验收：

- 可创建 host-visible vertex buffer，并写入三角形顶点。
- 可创建 GPU-only vertex buffer，不能 map，但可以作为后续 staging upload 目标。

### P1.R2.T2 Vulkan Shader Module 与 Pipeline Layout 基础

负责文件：

- 新增 `engine/rendering/vulkan/vk_shader.h`
- 新增 `engine/rendering/vulkan/vk_shader.cpp`
- 新增 `engine/rendering/vulkan/vk_pipeline.h`
- 新增 `engine/rendering/vulkan/vk_pipeline.cpp`
- `engine/rendering/rhi/CMakeLists.txt`

目标：

- 能从 SPIR-V 字节创建 `VkShaderModule`。
- 能创建无 descriptor 的最小 graphics pipeline layout。

实现要求：

- 不做 reflection。
- 不做 descriptor set。
- 不做 pipeline cache 持久化。
- shader module 创建失败返回 `Result`。
- `VkShaderModule` owner 必须 move-only，禁止复制导致 double destroy。
- SPIR-V bytes 要检查 4 字节对齐和 magic number。
- shader stage 显式由调用者传入，不能靠文件名猜测。

验收：

- 集成测试能创建 triangle graphics pipeline。

### P1.R2.T3 Vulkan Graphics Pipeline 最小版

负责文件：

- `engine/rendering/vulkan/vk_pipeline.*`
- `engine/rendering/rhi/rhi_pipeline.h`
- `tests/integration/rendering/test_vulkan_pipeline.cpp`

目标：

- 支持三角形：
  - vertex shader
  - fragment shader
  - vertex input
  - viewport/scissor dynamic state
  - color attachment format 来自 swapchain

实现要求：

- 使用 dynamic rendering pipeline info。
- 不做 depth。
- 不做 blending 复杂配置。
- 不做 descriptor。
- color attachment format 必须来自当前 swapchain/RHI backbuffer，不要硬编码。
- vertex layout v0 只支持 position/color，结构体布局要有 static assert 或测试保护。
- viewport/scissor 使用 dynamic state，不把窗口尺寸烘进 pipeline。

验收：

- pipeline 创建成功，validation layer 无错误。

---

## 6. P1.R3：Command List 与同步

目标：把当前 `ClearAndPresent()` 内部命令录制拆成可复用 command list。Frame Graph 和 Triangle 都必须走这条路径。

### P1.R3.T1 VulkanCommandList

负责文件：

- 新增 `engine/rendering/vulkan/vk_command_list.h`
- 新增 `engine/rendering/vulkan/vk_command_list.cpp`
- `engine/rendering/vulkan/vk_frame.*`
- `engine/rendering/rhi/rhi_command_list.h`

目标：

- 封装当前帧 command buffer。
- 支持 begin/end、begin rendering、end rendering、draw、barrier。

实现要求：

- 不要每次 draw 创建 command pool。
- command buffer 生命周期由 frame data 或 device 管理。
- 暂时单线程录制，不做 secondary command buffers。
- command list 不拥有 swapchain image，只引用当前 frame/backbuffer abstraction。
- barrier v0 至少覆盖 color attachment -> present 的转换需求。
- recoverable Vulkan 结果返回 `Result`，不要用 fatal macro 吃掉错误路径。

验收：

- 清屏路径可迁移到 command list，不破坏现有 clear test。

### P1.R3.T2 Submit/Present 抽象

负责文件：

- `engine/rendering/rhi/rhi_device.h`
- `engine/rendering/vulkan/vk_device.*`
- `engine/rendering/vulkan/vk_swapchain.*`

目标：

- 拆出：
  - acquire
  - begin command list
  - submit
  - present

实现要求：

- 保留 `ClearAndPresent()` 作为兼容 wrapper，但内部调用新路径。
- fence reset 仍保持 acquire 成功后再 reset，避免死锁回归。
- out-of-date/suboptimal 处理不退化。
- `BeginFrame` 或等价 API 应返回当前 frame context / command list handle，不要让调用侧自行拼 swapchain image index。
- `Present` 必须区分 success、suboptimal、out-of-date、device lost，并记录日志。

验收：

- 现有 unit tests 通过。
- GPU clear 手动测试可诊断。

---

## 7. P1.R4：Shader System v0

目标：三角形需要 shader，但不要一口吃完整 shader pipeline。先建立“可加载/可编译”的最小系统。

### P1.R4.T1 Shader 依赖决策

负责文件：

- `docs/implementation/phase-1-next-plan.md` 或新增 `docs/implementation/shader-toolchain-decision.md`
- `vcpkg.json` 只在本任务明确决定后修改

目标：

- 决定 Phase 1 shader 输入策略：
  1. 先提交预编译 `.spv`，不引入编译器依赖。
  2. 引入 `glslang` 或 `shaderc`，构建时/运行时编译 GLSL。
  3. 引入 DXC，HLSL 到 SPIR-V。

推荐短期选择：

- Phase 1 先支持预编译 `.spv` 加载。
- Shader 编译工具作为后续 `tools/shader-compiler` 任务。
- 如果使用 Vulkan SDK 自带 `glslangValidator` 或 `glslc` 手动生成，也必须把本机命令、工具版本预期和 CI 不依赖该工具的事实写清楚。
- 如果提交 `.spv`，必须同时提交源文件和生成说明；可选记录 SHA256，方便判断二进制是否和源文件匹配。

理由：

- 避免依赖和跨平台编译问题阻塞 RHI/Frame Graph。
- 三角形只需要两个小 shader。

验收：

- 文档明确：Phase 1 v0 使用预编译 SPIR-V 或明确选择编译器。
- 如果修改 `vcpkg.json`，必须配置、构建、CI 同步。

### P1.R4.T2 Shader Asset Layout v0

负责文件：

- `shaders/triangle/triangle.vert.glsl`
- `shaders/triangle/triangle.frag.glsl`
- 可选 `shaders/triangle/triangle.vert.spv`
- 可选 `shaders/triangle/triangle.frag.spv`
- `README.md`

目标：

- 定义 shader 源文件和输出文件位置。

实现要求：

- 如果提交 `.spv`，必须说明如何再生成。
- 不要引入 Resource asset pipeline。
- 不要放进 GPU Bridge。
- 固定目录为 `shaders/triangle/`，不要散落到 `assets/`、`runtime/` 或测试目录。
- shader 代码必须使用 Vulkan clip/depth conventions，不要从 OpenGL 教程直接搬未调整版本。

验收：

- RHI 能通过 VFS 或普通文件读取 shader bytes。
- README 或同目录说明里有一条可复制的再生成命令。

### P1.R4.T3 Shader Module Loader

负责文件：

- 新增 `engine/rendering/rhi/rhi_shader.h`
- 新增 `engine/rendering/vulkan/vk_shader.*`
- `tests/unit/rendering/test_shader_module_loader.cpp`

目标：

- 读取 SPIR-V bytes 并创建 shader module。

实现要求：

- 校验 SPIR-V magic number。
- shader stage 显式传入，不做 reflection。
- 创建失败返回 `Result`。
- 文件读取失败使用 `FileNotFound` 或项目里最接近的错误码，不要返回泛化 unknown。
- v0 不做全局 shader cache；module lifetime 由 RHI device/backend 管理。

验收：

- 单元测试覆盖非法 magic、空文件。
- 集成测试覆盖合法 triangle SPIR-V。

---

## 8. P1.R5：Frame Graph v0

目标：建立最小可用 Frame Graph，让三角形通过 pass 声明执行。不要做完整资源别名和复杂 DAG。

### P1.R5.T1 Frame Graph Target 与目录

负责文件：

- 新增 `engine/rendering/frame_graph/CMakeLists.txt`
- 新增 `engine/rendering/frame_graph/frame_graph.h`
- 新增 `engine/rendering/frame_graph/frame_graph.cpp`
- `engine/rendering/CMakeLists.txt`
- `tests/unit/rendering/test_frame_graph.cpp`

目标：

- 新增 `duct_frame_graph` target，依赖 `duct_rhi`。

实现要求：

- 不并入 `duct_rhi`，保持概念独立。
- 不依赖 ECS/Scene/Resource。
- `duct_frame_graph` 只依赖 `duct_core` 和 `duct_rhi`。如果 Application 需要使用它，只在 Application/runtime 集成任务里链接。
- public header 不 include Vulkan，不 include platform window 类型。

验收：

- 空 graph compile/execute 测试通过。

### P1.R5.T2 Pass Builder v0

负责文件：

- `engine/rendering/frame_graph/frame_graph.h`
- `engine/rendering/frame_graph/frame_graph.cpp`
- `tests/unit/rendering/test_frame_graph.cpp`

建议 API：

```cpp
class FrameGraph {
public:
    auto AddPass(std::string name, PassType type, ExecuteCallback execute) -> PassHandle;
    auto Compile() -> Result<void>;
    auto Execute(RHIDevice& device) -> Result<void>;
};
```

实现要求：

- v0 可以按添加顺序执行。
- pass name 必须用于日志/profiler。
- 不做 transient resource aliasing。
- 不做 async compute。
- 即使 v0 顺序执行，也必须保留 `Compile()`，用于验证 pass/resource 声明。
- `Compile()` 至少检查 pass name 重复、空 callback、非法 resource handle。
- execute callback 返回 `Result<void>`；graph 遇到第一个失败立即返回错误并带上 pass name。
- callback 不允许捕获跨 frame 悬挂引用。测试里要覆盖一个普通 lambda，不要依赖全局状态。

验收：

- 添加多个 pass 后执行顺序稳定。
- pass 返回 Err 时 graph 返回 Err。

### P1.R5.T3 Swapchain Backbuffer Resource v0

负责文件：

- `engine/rendering/frame_graph/*`
- `engine/rendering/rhi/rhi_swapchain.h`
- `engine/rendering/rhi/rhi_rendering.h`

目标：

- Frame Graph 能引用当前 swapchain image 作为 color attachment。

实现要求：

- 不把 `VkImage` 暴露给 Frame Graph。
- 用 RHI backbuffer abstraction。
- v0 只支持 one color attachment。
- backbuffer resource 只代表当前 frame。swapchain resize 后必须重新查询或重新 compile。
- Frame Graph 不负责 acquire/present，只负责在已取得 frame context 后录制 pass。

验收：

- 清屏 pass 可通过 Frame Graph 执行。

---

## 9. P1.R6：GPU Resource Bridge v0

目标：建立 L2b target 和最小上传能力。不要提前做完整 bindless。

### P1.R6.T1 GPU Bridge Target 与接口

架构参考：

- `docs/architecture/01-core/03b-gpu-resource-bridge.md`

负责文件：

- 新增 `engine/rendering/gpu_bridge/CMakeLists.txt`
- 新增 `engine/rendering/gpu_bridge/gpu_resource_bridge.h`
- 新增 `engine/rendering/gpu_bridge/gpu_resource_bridge.cpp`
- `engine/rendering/CMakeLists.txt`
- `tests/unit/rendering/test_gpu_bridge_types.cpp`

目标：

- 新增 `duct_gpu_bridge` target，依赖 `duct_rhi` 和 `duct_core`。

建议 API：

```cpp
namespace duct::gpu {

struct UploadRequest {
    rhi::BufferHandle dst;
    std::uint64_t dstOffset;
    std::span<const std::byte> data;
};

class GPUResourceBridge {
public:
    static auto Create(rhi::RHIDevice& device) -> Result<GPUResourceBridge>;
    auto UploadBuffer(const UploadRequest& request) -> Result<void>;
    void BeginFrame();
    void EndFrame();
};

} // namespace duct::gpu
```

实现要求：

- 不做 asset GUID。
- 不依赖 ECS/Resource。
- 不做 bindless table，最多定义未来接口占位。
- `std::span<const std::byte>` 的数据生命周期必须在函数内复制或同步完成，不能异步悬挂。
- 不 include `engine/rendering/vulkan/**`。
- 如果 RHI 缺少必要的 update/copy/barrier API，本任务只定义 Bridge interface 并记录阻塞，不要绕过 RHI。

验收：

- target 能独立构建。
- 类型测试通过。

### P1.R6.T2 Staging Upload v0

负责文件：

- `engine/rendering/gpu_bridge/*`
- `engine/rendering/rhi/rhi_device.h`
- `engine/rendering/vulkan/vk_buffer.*`

目标：

- 支持把 CPU 顶点数据上传到 GPU buffer。

实现要求：

- v0 可以同步上传，异步和 transfer queue 延后。
- 上传失败返回 `Result`。
- 不引入 JobSystem。
- 必须依赖 RHI buffer update/copy API；GPU-only 上传需要 staging/immediate submit 时，封装在 RHI/backend，不放在 GPU Bridge 里直接调 Vulkan。
- 上传范围要校验 `dstOffset + data.size() <= buffer.size`，溢出返回错误。

验收：

- triangle vertex buffer 能通过 GPU Bridge 填充。

### P1.R6.T3 Descriptor/Bindless 延后策略文档

负责文件：

- `docs/implementation/phase-1-next-plan.md`
- 可选 `docs/implementation/gpu-bridge-v0-notes.md`

目标：

- 明确 v0 不做完整 descriptor allocator / bindless。

验收：

- 后续小模型不会误以为本阶段必须一次性实现 100,000 bindless slots。

---

## 10. P1.R7：Triangle Render 闭环

目标：在 `duct_runtime` 或 integration test 中通过 Frame Graph 渲染一个三角形。

### P1.R7.T1 Triangle Pipeline Integration Test

负责文件：

- 新增 `tests/integration/rendering/test_triangle_frame_graph.cpp`
- `tests/integration/rendering/CMakeLists.txt`
- `shaders/triangle/*`

目标：

- 不依赖 Application，直接创建 Platform + Window + RHI + Shader + Pipeline + FrameGraph，渲染 3 帧。

实现要求：

- 默认 disabled 或 gated by `DUCT_ENABLE_GPU_TESTS`。
- 失败输出必须可诊断。
- 无 GPU/window 时 skip。
- 不要求 pixel readback。验收可以通过“draw path executed”日志、counter 或 validation-clean 三帧渲染确认。
- 必须打印 shader/pipeline/frame graph/pass 名称，便于定位失败阶段。

验收：

- 本地 GPU 环境可运行。
- CI 默认不跑。

### P1.R7.T2 Runtime Triangle Mode

负责文件：

- `engine/application/application.cpp`
- `engine/application/game_loop.cpp`
- `config/engine.toml`
- `README.md`

目标：

- Runtime 可配置渲染模式：
  - `clear`
  - `triangle`

实现要求：

- 默认可以仍是 clear，避免破坏 Phase 0。
- `triangle` 模式走 Frame Graph，不直接调用 Vulkan。
- 若 shader/pipeline 创建失败，返回 `Result` 并打印错误。
- 配置只加最小开关，例如 `rendering.mode = "clear" | "triangle"`，不要顺手设计完整 renderer config。
- triangle 初始化失败应让 Application 创建/启动失败并给出错误，不要黑屏继续跑。

验收：

- 修改 config 后 runtime 显示三角形。

### P1.R7.T3 移除或降级 ClearAndPresent 直接路径

负责文件：

- `engine/rendering/rhi/rhi_device.h`
- `engine/rendering/vulkan/vk_device.*`
- `engine/application/game_loop.cpp`

目标：

- `ClearAndPresent()` 保留为测试/兼容工具，主 runtime 路径迁移到 Frame Graph。

实现要求：

- 不要立即删除，先标记为 Phase 0 compatibility。
- 所有新渲染路径不再依赖它。

验收：

- clear integration 和 triangle integration 都能运行。

---

## 11. P1.R8：测试、CI、文档收口

### P1.R8.T1 测试标签整理

负责文件：

- `tests/**/CMakeLists.txt`
- `CMakePresets.json`

目标：

- 明确测试标签：
  - `unit`
  - `benchmark`
  - `integration`
  - `gpu`
  - `window`
  - `manual`

验收：

- CI 跑 `-L unit`。
- 本地手动可跑 `-L "gpu"` 或专门 preset。

### P1.R8.T2 依赖边界脚本扩展

负责文件：

- `tools/check_include_boundaries.py`

新增检查：

- `engine/rendering/frame_graph/**` 不 include Vulkan。
- `engine/rendering/gpu_bridge/**` 不 include ECS/Resource。
- `engine/rendering/gpu_bridge/**` 不 include `engine/rendering/vulkan/**`。
- `engine/rendering/rhi/*.h` 不 include Vulkan。
- `engine/application/**` 不 include `engine/rendering/vulkan/**`。
- `tests/unit/**` 不依赖 window/gpu 路径；GPU/window 测试必须在 `tests/integration/**` 并有标签。

验收：

- 脚本能拦住最常见反向 include。

### P1.R8.T3 README 与 Phase 1 状态同步

负责文件：

- `README.md`
- `docs/implementation/phase-0-plan.md`
- `docs/implementation/phase-1-next-plan.md`

目标：

- 文档准确反映：
  - Phase 0 已完成范围。
  - Phase 1 当前完成范围。
  - GPU 测试如何手动运行。
  - triangle demo 如何启动。

---

## 12. 推荐执行批次

### Batch A：Phase 0 交付复核

适合中等模型：

1. P1.R0.T1 修复 Vulkan clear 集成测试诊断。
2. P1.R0.T2 增加手动 GPU 测试入口。
3. P1.R0.T3 文档校准。

门禁：

- GPU test 成功或可诊断 skip。
- 默认 CI/unit 不受影响。

### Batch B：RHI Public Contract

适合较强模型，不能并行拆太散：

1. P1.R1.T1 Handles。
2. P1.R1.T2 Resource desc。
3. P1.R1.T3 Command/Pipeline/Rendering desc。

门禁：

- RHI public headers 不含 Vulkan。
- Handle registry/lifetime/generation 语义明确，不只是定义几个 struct。
- Unit tests 通过。

### Batch C：Vulkan Resource + Pipeline

建议强模型负责：

1. P1.R2.T1 Vulkan Buffer。
2. P1.R2.T2 Shader Module + Pipeline Layout。
3. P1.R2.T3 Graphics Pipeline。

门禁：

- 能创建 vertex buffer、shader module、graphics pipeline。
- validation layer 无明显错误。

### Batch D：Command List

建议强模型负责：

1. P1.R3.T1 VulkanCommandList。
2. P1.R3.T2 Submit/Present 抽象。

门禁：

- 旧 clear path 仍通过。
- 新 command list 可被 Frame Graph 使用。

### Batch E：Shader v0

先做依赖决策，再做实现：

1. P1.R4.T1 Shader 依赖决策。
2. P1.R4.T2 Shader asset layout。
3. P1.R4.T3 Shader module loader。

门禁：

- triangle shader bytes 可加载为 shader module。

### Batch F：Frame Graph v0

适合中强模型：

1. P1.R5.T1 target/目录。
2. P1.R5.T2 pass builder。
3. P1.R5.T3 backbuffer resource。

门禁：

- Clear pass 能通过 graph 执行。

### Batch G：GPU Bridge v0

适合中强模型：

1. P1.R6.T1 target/interface。
2. P1.R6.T2 staging upload v0。
3. P1.R6.T3 延后策略文档。

门禁：

- Triangle vertex buffer 可通过 Bridge 上传。
- GPU Bridge 不直接 include 或调用 Vulkan。

### Batch H：Triangle 闭环

必须强模型负责：

1. P1.R7.T1 integration test。
2. P1.R7.T2 runtime triangle mode。
3. P1.R7.T3 clear path 降级。

门禁：

- Runtime 可显示 triangle。
- GPU integration test 可手动运行。

### Batch I：收口

适合中等模型：

1. P1.R8.T1 测试标签。
2. P1.R8.T2 include boundary 扩展。
3. P1.R8.T3 文档同步。

---

## 13. 小模型任务卡片

这些任务边界窄，可以交给便宜模型。

### 卡片 S1：RHI Handle Types

只允许修改：

- `engine/rendering/rhi/rhi_types.h`
- `engine/rendering/rhi/rhi_handles.h`
- `engine/rendering/rhi/CMakeLists.txt`
- `tests/unit/rendering/test_rhi_types.cpp`

禁止：

- 不要 include Vulkan。
- 不要实现 Vulkan backend。
- 不要设计 ECS/Resource handle。
- 不要让 handle 析构时销毁 GPU 资源。

验收：

- invalid handle、generation、equality、hash 测试通过。
- 文档或注释明确：真实资源由 `RHIDevice`/backend registry 拥有。

### 卡片 S2：RHI Resource Desc Validation

只允许修改：

- `engine/rendering/rhi/rhi_resource_desc.h`
- `engine/rendering/rhi/rhi_types.h`
- `tests/unit/rendering/test_rhi_resource_desc.cpp`

禁止：

- 不要创建 Vulkan buffer/texture。
- 不要引入 VMA。
- 不要把 `debugName` 设计成会跨调用悬挂的裸 `string_view` 存储。

验收：

- desc 校验覆盖非法 size、format、usage。
- `MemoryUsage` 和 unsupported texture dimension 有明确语义或测试。

### 卡片 S3：Frame Graph 空壳和顺序执行

只允许修改：

- `engine/rendering/frame_graph/*`
- `engine/rendering/CMakeLists.txt`
- `tests/unit/rendering/test_frame_graph.cpp`

禁止：

- 不要 include Vulkan。
- 不要做资源别名。
- 不要做 async compute。
- 不要把 Frame Graph 写成只有 `std::vector<std::function<void()>>` 的执行器；必须保留 pass 名称、compile 步骤和错误传播。

验收：

- pass 顺序执行测试通过。
- pass callback 失败时 graph 返回带 pass name 的错误。

### 卡片 S4：Include Boundary 扩展

只允许修改：

- `tools/check_include_boundaries.py`

禁止：

- 不要修改源码来适配脚本，除非发现真实违规并另开任务。

验收：

- 新规则覆盖 frame_graph、gpu_bridge、application。
- 新规则覆盖 GPU Bridge 不能 include Vulkan。
- 新规则覆盖 unit tests 不能依赖 GPU/window。
- 当前仓库通过检查。

### 卡片 S5：Shader Asset Layout

只允许修改：

- `shaders/triangle/*`
- `README.md` 或 `shaders/triangle/README.md`

禁止：

- 不要修改 `vcpkg.json`。
- 不要引入 shader 编译依赖。
- 不要只提交 `.spv` 而没有源文件和生成说明。

验收：

- triangle vertex/fragment shader 源文件存在。
- 如提交 `.spv`，同目录说明包含可复制的生成命令。

---

## 14. 强模型任务

这些任务不要交给弱模型独立执行：

- Vulkan Buffer memory allocation。
- Vulkan graphics pipeline。
- Command list + submit/present 重构。
- Shader toolchain dependency decision。
- Frame Graph backbuffer abstraction。
- Runtime triangle mode。

原因：这些任务跨 Vulkan 同步、RHI API、Application 生命周期和测试门禁，错误会污染后续所有阶段。

---

## 15. Phase 1 里程碑验收

### M1：Phase 0 验证可靠

- `duct_test_vulkan_clear` 失败时可诊断。
- GPU test 有手动运行方式。
- 默认 CI 不跑 GPU/window。

### M2：RHI Contract 稳定

- Buffer/Texture/Sampler/Shader/Pipeline/Command desc 已定义。
- RHI public headers 不泄漏 Vulkan。
- Handle 有明确 invalid、generation、device ownership、destroy/recreate 语义。
- Unit tests 覆盖 desc validation。

### M3：Vulkan 最小资源链路

- 可创建 vertex buffer。
- 可加载 shader module。
- 可创建三角形 graphics pipeline。

### M4：Command List 可用

- 清屏路径可通过 command list 执行。
- acquire/submit/present 仍稳定。
- resize/out-of-date 不回归。

### M5：Frame Graph v0 可执行

- graph pass 顺序执行。
- backbuffer color attachment 可被 pass 使用。
- clear pass 走 graph。

### M6：GPU Bridge v0 可上传

- vertex data 可上传到 GPU buffer。
- GPU Bridge 只依赖 RHI，不依赖 Vulkan backend。
- 上传范围和 `std::span` 生命周期有测试或明确实现保护。
- Bridge 不依赖 ECS/Resource。

### M7：Triangle 可见

- Integration test 可渲染三角形。
- Runtime 可用 config 切换 triangle mode。
- README 记录运行方式。

---

## 16. 立即建议

第一批不要直接做 Frame Graph。建议立刻派发：

1. P1.R0.T1：修复 Vulkan clear 测试诊断。
2. P1.R0.T2：增加 `DUCT_ENABLE_GPU_TESTS` 或明确手动 GPU 测试入口。
3. P1.R1.T1：RHI Handle Types。
4. P1.R1.T2：RHI Resource Desc Validation。

前两个任务确认 Phase 0 的 GPU 基线。后两个任务给 Phase 1 打接口地基，风险低，可以并行。等这四个完成并验证后，再让强模型做 Vulkan Buffer/Pipeline/CommandList。
