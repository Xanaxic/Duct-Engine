# Testing Strategy

## 职责

定义引擎的测试体系和工具链。保证各模块在开发中不引入回归错误。**测试不是"后续补"的工作 -- 从 Phase 0 开始写。**

## 依赖

- `15-build-system.md` -- CMake 测试集成

---

## 测试金字塔

```
        ╱  E2E Tests  ╲         少量，慢，测试完整场景
       ╱────────────────╲
      ╱  Integration Tests ╲     中量，中速，测试模块间交互
     ╱──────────────────────╲
    ╱    Unit Tests           ╲   大量，快速，测试单个函数/类
   ╱──────────────────────────╲
```

---

## 当前测试现状（Phase 2 Asset-to-Frame v1 closure 后）

### 测试文件统计

```
tests/
├── unit/                              # 107 个默认启用的 CTest entries
│   ├── core/       (12 文件)          # smoke, result, assert, log, allocator, cvar, vfs, type_registry, profiler, engine_config, asset_id
│   ├── math/       (39 文件)          # vec2/3/4, int2/3/4, double2/3/4, mat3/4, quat, dual_quat, color, geometry, etc.
│   ├── platform/   (4 文件)           # timer, platform_types, event_queue, input_snapshot
│   ├── rendering/  (14 文件)          # rhi_types, rhi_resource_desc, rhi_descriptors, frame_graph, shader_pipeline, gpu_bridge_types, gpu_mesh_upload, rhi_indexed_draw, render_camera_system, gpu_mesh_cache, gpu_texture_cache, gpu_material_cache, postprocess, scene_renderer_unit
│   ├── ecs/        (5 文件)           # world, system, component_traits, ecb, ecs_serialization
│   ├── serialization/ (4 文件)        # reflection_macros, binary_writer, binary_reader, schema_evolution
│   ├── resource/   (17 文件)          # handle, registry, raw data, mesh/material/texture resource, refs, asset manifest/mount, load request/queue/plan
│   ├── scene/      (6 文件)           # components, compute_world_transforms, scene_world, scene_serializer, mesh_renderer
│   ├── camera/     (1 文件)           # camera system
│   └── tools/      (5 文件)           # manifest JSON/database/import manifest/load-and-mount, mesh import core
├── integration/                       # 14 个 CTest entries（其中 7 个 rendering GPU/window 默认 disabled）
│   ├── rendering/  (7 文件)           # vulkan_clear, triangle_frame_graph, gpu_mesh_upload, textured_quad, scene_renderer, scene_renderer_e2e, textured_material_draw
│   ├── tools/      (6 entries)        # mesh_import_assimp, asset_importer_cli/launch, textured_material, manifest, manifest_e2e_load
│   └── asset_to_frame/ (1 文件)       # CPU asset-to-frame E2E
├── benchmark/                         # ~6 个测试可执行文件
│   └── math/       (6 文件)           # mat4, vec3, simd, culling, bvh, noise + bench_utils.h
├── data/                              # optional external sample fetch target; no default CTest entries
└── CMakeLists.txt
```

**总计 127 个 CTest entries**，其中 120 个默认启用，7 个 rendering GPU/window integration 测试默认 disabled。每个测试文件编译为独立的二进制并被 CTest 注册，按标签（`unit`, `integration`, `benchmark`, `gpu`, `window`, `vulkan`, `tools`, `asset_to_frame`）分组。

### 运行模式

所有测试（包括单元、集成、基准）采用 **独立可执行文件 + CTest** 模式：

- 每个 `.cpp` 测试文件定义自己的 `int main()`
- `CMakeLists.txt` 用 `add_executable` + `add_test` 将其注册为 CTest 测试
- 测试标签通过 `set_tests_properties(... LABELS unit|integration|benchmark)` 设置
- CI 通过 `ctest -L <label>` 按标签选择性运行

当前测试主干**尚未使用 doctest `TEST_CASE` 宏**，而是采用原始 `assert()` 的手写测试函数模式。doctest 已作为依赖保留，后续可按模块逐步迁移。

### Optional External Test Assets

`tests/data` defines `DUCT_FETCH_TEST_ASSETS` and the `duct_fetch_gltf_samples` target for explicitly fetching a pinned subset of Khronos glTF sample assets into `${CMAKE_BINARY_DIR}/test_data/gltf_samples`. The option is `OFF` by default; normal configure, build, and CTest runs must remain offline and reproducible. Tests that depend on downloaded samples must detect missing files, print a skip message, and return success for that optional path.

---

## Unit Tests

### 框架：doctest

```
选择 doctest: 单头文件、编译快、与 Catch2 语法兼容
```

当前测试主干逻辑使用原始 `assert()` 宏，尚未集成 doctest 的 `TEST_CASE`/`SUBCASE` 宏。doctest 框架头文件已纳入工程依赖，后续可逐步迁移现有测试到 doctest 风格，并获得以下能力：

1. 自动测试发现（无需手动注册）
2. `CHECK` 宽松断言（失败继续运行，收集更多失败信息）
3. `SUBCASE` 正交参数矩阵（减少测试代码重复）
4. `doctest::Approx()` 浮点比较（内置 epsilon 容差）
5. `--test-case=<filter>` 命令行过滤单个测试

### 迁移后目标模式

```cpp
#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

TEST_CASE("Float3 - add/sub") {
    float3 a{1, 2, 3};
    float3 b{4, 5, 6};

    SUBCASE("addition") {
        auto c = a + b;
        CHECK(c.x == doctest::Approx(5.0f));
        CHECK(c.y == doctest::Approx(7.0f));
        CHECK(c.z == doctest::Approx(9.0f));
    }

    SUBCASE("subtraction") {
        auto c = a - b;
        CHECK(c.x == doctest::Approx(-3.0f));
        CHECK(c.y == doctest::Approx(-3.0f));
    }
}
```

### CMake 集成模式（每个测试文件）

```cmake
add_executable(duct_test_some_module
    test_some_module.cpp
)
target_link_libraries(duct_test_some_module PRIVATE
    duct_core
)
duct_set_target_warnings(duct_test_some_module)
add_test(NAME duct_test_some_module COMMAND duct_test_some_module)
set_tests_properties(duct_test_some_module PROPERTIES LABELS unit)
```

**关键规则**：

1. 每个测试 `.cpp` 一个可执行文件 -- 并行编译，单例失败不影响其他
2. 测试二进制名 = `duct_test_<module_name>`，CTest 测试名同
3. 只链接被测模块的最小依赖集
4. 标签决定 CI 运行策略

### GTEST 声明宏（未来可选扩展）

对于 doctest 不支持的边缘场景（多线程断言、死亡测试），可在可执行文件内部混合使用 doctest 和 Google Test，但默认优先使用 doctest。

### 覆盖目标

| 模块 | 测试重点 | 当前状态 |
|------|---------|---------|
| Math | 向量/矩阵/四元数运算正确性、边界、NaN、SIMD 路径 | 34 文件，覆盖核心运算 |
| Memory | 分配器泄漏、对齐、OOM 处理、池复用 | 1 文件，Default/Linear/Pool 分配器 |
| Core/Result | Result<T>/Result<void> Ok/Err 语义、UnwrapOr/UnwrapOrElse | 1 文件，覆盖完整 API 表面 |
| Core/CVar | 类型注册、获取/设置、范围锁、配置刷新 | 1 文件 |
| Core/VFS | 挂载/卸载、路径解析、优先级、路径遍历防护、ReadText/ReadBinary | 1 文件，12 个测试用例 |
| Core/TypeRegistry | 类型注册、哈希一致性、跨平台稳定性 | 1 文件 |
| Core/Profiler | Init/Shutdown 幂等性、宏展开安全 | 1 文件 |
| Core/Config | EngineConfig 解析、验证、文件回写 | 1 文件 |
| Platform | Timer、平台类型、事件队列、输入快照 | 4 文件 |
| RHI | 格式/描述符/资源描述类型正确性、Pipeline 参数 | 4 文件 |
| FrameGraph | Pass 添加、编译验证、执行顺序、错误处理、重置 | 1 文件，17 个测试用例 |
| GPU Bridge | 类型注册、布局兼容性 | 1 文件 |
| ECS | Entity 创建/销毁、Component 读写、组件迁移、Query 正确性 | 未开始 |
| Serialization | 序列化到反序列化往返一致性、版本迁移 | 未开始 |
| Job System | 并行正确性（无 data race）、工作窃取 | 未开始 |
| Resource | Handle 引用计数、加载/卸载生命周期 | 未开始 |

---

## 测试命名规范

### 测试文件命名

```
test_<feature_name>.cpp          # 单元测试源文件
bench_<feature_name>.cpp         # 基准测试源文件
```

### CTest 测试名

```
duct_test_<feature_name>         # 对应 test_<feature_name>.cpp
duct_bench_<feature_name>        # 对应 bench_<feature_name>.cpp
```

### 测试内部函数命名

使用 `PascalCase` 动词短语，描述测试场景：

```cpp
void TestAllocating64BytesReturnsNonNullPointer() { ... }
void TestDoubleFreeRaisesAssert() { ... }
void TestCompileDuplicateNameFails() { ... }
void TestExecuteStopsAtFirstFailure() { ... }
```

### CTest 标签

```cmake
# 无硬件依赖的纯逻辑测试
set_tests_properties(duct_test_foo PROPERTIES LABELS unit)

# 需要特定硬件或较长运行时间
set_tests_properties(duct_bench_bar PROPERTIES LABELS benchmark)

# 多模块集成测试（可能需要 GPU）
set_tests_properties(duct_test_vulkan_clear PROPERTIES
    LABELS "integration;vulkan;gpu;window"
    DISABLED $<NOT:$<BOOL:${DUCT_ENABLE_GPU_TESTS}>>
)
```

---

## 如何添加一个新测试

### 1. 创建测试文件

在对应类别的子目录下创建 `test_your_feature.cpp`：

```cpp
// tests/unit/core/test_your_feature.cpp
#include "engine/core/your_module.h"
#include <cassert>

namespace {

void TestHappyPath() {
    // Arrange
    auto input = ...;
    // Act
    auto result = YourFunction(input);
    // Assert
    assert(result.IsOk());
}

void TestErrorPath() {
    auto result = YourFunction(InvalidInput{});
    assert(result.IsErr());
}

} // namespace

int main() {
    TestHappyPath();
    TestErrorPath();
    return 0;
}
```

### 2. 注册到 CMake

在对应子目录的 `CMakeLists.txt` 中添加：

```cmake
add_executable(duct_test_your_feature
    test_your_feature.cpp
)

target_link_libraries(duct_test_your_feature PRIVATE
    duct_core
)

duct_set_target_warnings(duct_test_your_feature)

add_test(NAME duct_test_your_feature COMMAND duct_test_your_feature)
set_tests_properties(duct_test_your_feature PROPERTIES LABELS unit)
```

### 3. 本地验证

```bash
# 先编译
cmake --build --preset debug-vcpkg --target duct_test_your_feature

# 运行
ctest --preset debug -R duct_test_your_feature --output-on-failure
```

### 4. 多文件共享辅助逻辑

如果多个测试文件需要共享辅助代码（创建临时目录、测试数据生成等），将辅助函数放入 `.h` 头文件而非 `.cpp`，避免引入独立的链接库。例如 `bench_utils.h` 的模式：

```cpp
// tests/benchmark/math/bench_utils.h
#pragma once
#include <chrono>
#include <cstdio>
// ... shared BenchmarkSummary, Measure, PrintResult
```

### 5. 检查清单

- [ ] 测试文件放在正确的子目录下（`unit/<module>/` 或 `integration/<category>/`）
- [ ] 只链接被测模块的最小依赖集
- [ ] 设置了正确的 CTest 标签
- [ ] 测试编译通过：`cmake --build --preset debug-vcpkg --target duct_test_your_feature`
- [ ] 测试在 CI 标签集中通过：`ctest -L unit --output-on-failure`
- [ ] 无 GPU 依赖（如果是 unit 标签）

---

## 测试夹具与辅助工具

### 临时文件系统夹具

VFS 测试使用 RAII 临时目录模式：

```cpp
namespace {
auto CreateTempDir(const std::string& name) -> std::filesystem::path {
    auto dir = std::filesystem::temp_directory_path() / name;
    std::filesystem::create_directories(dir);
    return dir;
}

void RemoveTempDir(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    (void)ec;
}
} // namespace
```

每个测试函数创建独立的临时目录，测试结束后清理。避免测试间文件系统污染。

### 自定义断言宏

对于需要详细失败信息的测试，定义轻量级 `DUCT_TEST_CHECK` 宏覆盖 `assert`：

```cpp
[[noreturn]] void FailCheck(const char* expression, const char* file, int line) {
    std::fprintf(stderr, "Check failed: %s (%s:%d)\n", expression, file, line);
    std::abort();
}

void Check(bool condition, const char* expression, const char* file, int line) {
    if (!condition) { FailCheck(expression, file, line); }
}

#define DUCT_TEST_CHECK(expression) Check((expression), #expression, __FILE__, __LINE__)
#undef assert
#define assert(expression) DUCT_TEST_CHECK(expression)
```

这比原始 `assert` 提供更清晰的失败信息（打印表达式文本和源位置），且不依赖 `NDEBUG` （release 构建下仍然执行断言）。

### VFS 测试辅助

```cpp
void WriteFile(const std::filesystem::path& path, const std::string& content) {
    std::ofstream stream(path, std::ios::out | std::ios::binary);
    stream << content;
}

void WriteBinaryFile(const std::filesystem::path& path, const std::vector<char>& data) {
    std::ofstream stream(path, std::ios::out | std::ios::binary);
    stream.write(data.data(), static_cast<std::streamsize>(data.size()));
}
```

---

## Mock 模式

### 接口 Mock（FrameGraph 单元测试示例）

对于依赖 RHI 设备接口的模块，通过派生并重写虚函数创建 Mock：

```cpp
class MockDevice final : public duct::rhi::RHIDevice {
public:
    Backend GetBackend() const noexcept override { return Backend::Vulkan; }
    auto BeginFrame() -> Result<void> override { return Result<void>::Ok(); }
    auto ClearAndPresent(const ClearColor&) -> Result<void> override {
        return Result<void>::Ok();
    }
    void WaitIdle() noexcept override {}
    void OnFramebufferResize(uint32_t, uint32_t) override {}
    auto GetSwapchain() const -> Result<std::reference_wrapper<const RHISwapchain>> override {
        return Result<std::reference_wrapper<const RHISwapchain>>::Err(
            ErrorCode::InvalidData, "mock: no swapchain");
    }
    auto BeginCommandList() -> Result<RHICommandList*> override {
        return Result<RHICommandList*>::Err(ErrorCode::InvalidData, "mock: no command list");
    }
};
```

**Mock 设计约束**：

1. Mock 类继承自接口的公开头部（如 `rhi_device.h`），不引入 Vulkan 后端实现依赖
2. 默认返回成功，按需注入失败
3. 测试通过 lambda 捕获外部状态验证调用顺序和副作用

### Mock 注入模式

```cpp
void TestExecuteSinglePass() {
    FrameGraph graph;
    bool executed = false;
    graph.AddPass({.name = "test", .execute = [&](RHIDevice& device) {
        executed = true;
        assert(device.GetBackend() == Backend::Vulkan);
        return Result<void>::Ok();
    }});
    assert(graph.Compile().IsOk());
    MockDevice device;
    assert(graph.Execute(device).IsOk());
    assert(executed);       // 验证回调被调用
}
```

通过 lambda 闭包捕获 `bool`、`std::vector<int>` 等变量，跟踪执行顺序、调用次数和副作用。

### Mock 适用范围

| 接口 | Mock 位置 | 何时使用 |
|------|----------|---------|
| `RHIDevice` | 测试内匿名命名空间 | FrameGraph 单元测试、RHI 类型测试 |
| `IAllocator` | 测试内匿名命名空间 | 测试分配器消费者 |
| `ILogSink` | 测试内匿名命名空间 | 测试日志输出路径 |
| 文件系统 | 真实临时目录 | VFS 单元测试（比 mock 文件系统更可靠） |

---

## Integration Tests

### 定义

集成测试验证多个引擎模块协同工作，其特点是：

1. **跨模块边界** -- 涉及至少两个引擎层
2. **可能有硬件依赖** -- 部分需要 GPU
3. **优雅跳过** -- 环境不满足时返回 0 而非 FAIL

### 测试示例

```
现有:
  "test_vulkan_clear: 平台窗口 -> Vulkan RHI 初始化 -> 清屏多帧 -> 验证无崩溃"
  "test_triangle_frame_graph: 平台窗口 -> Vulkan 初始化 -> Shader 加载 ->
   Vertex Buffer 上传 -> Pipeline 创建 -> FrameGraph 编译 -> 多帧渲染三角形"

未来:
  "ECS World 序列化 -> 写入文件 -> 反序列化 -> 验证所有 Entity 恢复"
  "加载纹理资源 -> 绑定到 Material -> 渲染预览 -> 截图对比"
```

### 集成测试架构（以 test_triangle_frame_graph.cpp 为例）

```
Phase 1: 环境检测
    ├── 加载 vulkan-1.dll / libvulkan.so（动态符号查找）
    ├── vkCreateInstance → vkEnumeratePhysicalDevices
    └── 无 GPU → printf("[SKIP] ...") + return 0

Phase 2: 管线初始化
    ├── Platform::Create → 创建 SDL3 窗口
    ├── CreateRHIDevice → 初始化 Vulkan 设备 + Swapchain
    ├── CreateShaderModule ×2 → 加载 SPIR-V 二进制
    ├── CreatePipelineLayout → 创建管线布局
    └── CreateGraphicsPipeline → 关联 Shader + Layout

Phase 3: 资源上传
    ├── CreateBuffer → 创建 Vertex Buffer (CpuToGpu)
    └── Map / memcpy / Unmap → 上传顶点数据

Phase 4: 渲染循环 (固定帧数)
    └── 每帧:
        ├── BeginFrame → 获取 Swapchain Image
        ├── BeginCommandList → 获取 Command Buffer
        ├── Begin → 开始记录
        ├── FrameGraph::Compile → FrameGraph::Execute
        │   └── Pass 回调: BeginRendering → SetPipeline →
        │       SetViewport → SetScissor → BindVertexBuffer → Draw → EndRendering
        ├── End → 结束记录
        └── SubmitAndPresent → 提交到队列

Phase 5: 清理
    └── 逆序销毁资源 → WaitIdle → 释放 Device/Window/Platform

Exit Codes:
    0 → OK 或 SKIP（环境不支持，不算失败）
    1 → FAIL（引擎逻辑错误）
    2 → CONFIG（资源文件/Shader 缺失，配置错误）
```

### 退出码语义

| 退出码 | 含义 | 使用场景 | CI 判定 |
|--------|------|---------|--------|
| 0 | Pass / Skip | 测试通过，或 GPU/显示环境不可用 | PASS |
| 1 | Fail | 引擎逻辑断言失败 | FAIL |
| 2 | Config Error | Shader 文件缺失、配置损坏 | FAIL（需人工介入） |

**Skip vs Fail**: "没有 GPU" 不是 bug，退出码 0；"Shader 编译失败" 是 bug，退出码 1。CI 中两者都计为 PASS (exit 0) 或 FAIL (exit non-0)，因此测试必须正确区分环境跳过和逻辑失败。

### 平台 PE 崩溃防护（Windows）

Vulkan 集成测试在 Windows 上注册结构化异常处理 (SEH)，捕获 `vkCreateInstance` 触发的 `EXCEPTION_ACCESS_VIOLATION`，防止驱动崩溃导致测试进程挂死 CI：

```cpp
#ifdef DUCT_PLATFORM_WINDOWS
VkResult SafeCreateInstance(...) {
    __try {
        return fn(createInfo, nullptr, pInstance);
    } __except(...) { return static_cast<VkResult>(0x7FFFFFFF); }
}

LONG WINAPI VulkanCrashHandler(EXCEPTION_POINTERS*) {
    std::fprintf(stderr, "[SKIP] ...\n");
    std::exit(0);
}

// main()
SetUnhandledExceptionFilter(VulkanCrashHandler);
#endif
```

### CMake 禁用控制

GPU 集成测试通过 CMake 生成器表达式按需禁用：

```cmake
add_test(NAME duct_test_triangle_frame_graph COMMAND duct_test_triangle_frame_graph)
set_tests_properties(duct_test_triangle_frame_graph PROPERTIES
    LABELS "integration;vulkan;gpu;window"
    DISABLED $<NOT:$<BOOL:${DUCT_ENABLE_GPU_TESTS}>>
)
target_compile_definitions(duct_test_triangle_frame_graph PRIVATE
    DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
)
```

- `DUCT_ENABLE_GPU_TESTS` 默认 `OFF`，CI 构建不会编译/注册 GPU 测试
- 开发者在本地设置 `-DDUCT_ENABLE_GPU_TESTS=ON` 启用
- Shader 搜索路径通过编译定义注入，避免硬编码相对路径

---

## 性能测试 (Benchmark)

### 框架

自建 benchmark 框架（`tests/benchmark/math/bench_utils.h`），无外部依赖。核心结构：

```cpp
struct BenchmarkSummary {
    double bestNsPerOp;      // 最佳批次平均
    double medianNsPerOp;    // 中位批次平均
    double worstNsPerOp;     // 最差批次平均
    double checksum;         // 防优化校验和
};

template <size_t BatchCount, typename Fn>
BenchmarkSummary Measure(int iterations, Fn&& batchFn);
```

### 设计要点

1. **防优化** -- `volatile static double` 接收计算结果，阻止编译器消除死代码；`std::atomic_signal_fence(std::memory_order_seq_cst)` 阻止跨批次的重排序
2. **预热** -- 首次运行 10% 迭代数预热，消除冷缓存和 JIT 影响
3. **多批次** -- 运行奇数个批次（通常 7），取中位数而非平均值，排除异常峰谷
4. **Checksum** -- 每批次返回计算的校验和，确保优化器未删除计算

### 示例

```cpp
constexpr int kIterations = 1'000'000;
constexpr size_t kBatches = 7;

duct::bench::PrintResult("float3 dot",
    duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
        double checksum = 0.0;
        for (int i = 0; i < iterations; ++i) {
            const float3 lhs = a + float3{1e-4f * i, 0, 0};
            const float3 rhs = b - float3{0, 5e-5f * i, 0};
            checksum += Dot(lhs, rhs);
        }
        return checksum;
    }));
// 输出: "float3 dot       median    4.21 ns/op   237529691 ops/sec  best    3.98  worst    4.67  checksum=123.456789"
```

### 执行方式

```bash
# 运行所有 benchmark
ctest -L benchmark --output-on-failure

# 运行单个 benchmark
ctest -R duct_bench_mat4 --output-on-failure
```

### 性能回归检测

**CI 不自动运行 benchmark**（慢，且结果受 runner 硬件影响大）。回归检测策略：

1. **本地基线** -- 开发者在同一台机器上运行 `ctest -L benchmark` 保存基线
2. **红线** -- 任何 benchmark 中位数超过上次基线 10% → 代码变更可能引入退化
3. **未来集成** -- Phase 2 可引入 GitHub Actions self-hosted runner（固定 CPU）运行 benchmark，并在 CI 中用 `ctest` 退出码做自动回归门限
4. **记录格式** -- benchmark 输出为机器可解析格式（固定列宽），可被脚本采集到性能数据库

### 当前覆盖

| Benchmark | 测量内容 | 迭代数 |
|-----------|---------|-------|
| `bench_vec3` | dot, cross, normalize, lerp | 1M |
| `bench_mat4` | mul, transpose, inverse, transform | 1M |
| `bench_simd` | SSE vs scalar multiply-add | 1M |
| `bench_culling` | frustum-AABB intersection | 100K |
| `bench_bvh` | BVH build + traversal | 10K objects |
| `bench_noise` | Perlin 2D/3D noise | 500K |

---

## 渲染回归测试

### 方法：Golden Image Test

```
Golden Image Test:
  1. 初始化渲染器（Headless，无窗口）
  2. 渲染特定场景到 RenderTexture
  3. Readback 到 CPU
  4. 与 reference PNG 像素对比
  5. 差异 < 阈值 → PASS
```

**运行模式**：黄金图像测试需要 `duct_headless` 以 `--headless-render` 标志（或编译宏 `DUCT_HEADLESS_RENDER`）启动，即 headless-render 模式。该模式初始化 Vulkan RHI（via 真实 GPU）、GPU Resource Bridge 和 Scene Renderer，渲染到离屏 Framebuffer，不创建 Swapchain。

### 阈值与容忍度

```
像素差异阈值: 默认 0.5%（每帧最多 0.5% 像素差值 > 1/255）
可配置: 针对不同 GPU 型号可放宽至 1.0%
```

输出：差异图（diff.png）高亮不一致像素，上传到 CI Artifacts 供人工审查。

### Golden Image 与真实 GPU

> **Golden Image 测试不能用 SwiftShader。** SwiftShader 的渲染输出与真实 GPU 存在像素级偏差，无法通过差异 < 0.5% 的验证。Golden Image 测试必须在固定型号的 Tier 1 GPU 上运行以保证结果可复现。SwiftShader 仅用于 RHI 单元测试和管线验证。

**为什么 SwiftShader 不可替代真实 GPU**：

| 差异来源 | 真实 GPU | SwiftShader |
|---------|---------|------------|
| 浮点精度 | IEEE 754 (硬件) | 软实现（细节差异）|
| Texture filtering | 硬件单元位精确 | 近似实现 |
| MSAA resolve | 驱动特定 | 无 |
| 深度精度 | 硬件 24-bit | 软件模拟 |
| 着色器执行顺序 | 硬件调度 | 软件线程 |

### Golden Image 目录结构

```
tests/regression/
└── golden_images/
    ├── references/              ← 参考截图 (PNG, 固定 GPU 生成)
    │   ├── frame_graph_triangle.png
    │   ├── pbr_spheres.png
    │   └── ...
    ├── outputs/                  ← 当前运行输出（gitignored）
    └── diffs/                    ← 失败时生成的差异图（gitignored）
```

> Golden Image 测试目前处于设计阶段，未落地。当前 GPU 集成测试仅验证渲染管线无崩溃，不做像素级比对。

### 挑战

不同 GPU/驱动可能产生微小差异 → 容忍度调大，或指定测试 GPU。

---

## 编辑器测试

```
编辑器集成测试:
  "创建 Entity → Inspector 修改属性 → Undo → 验证属性恢复"
  "拖入纹理到 Asset Browser → 验证缩略图生成"
  "Play Mode 切换 → 验证复制了正确的 World 状态"
```

---

## 物理测试

```
Physics Tests:
  "Box 自由落体 → 验证 t=1s 时高度 ~ h - 1/2gt^2"
  "Raycast 命中静态平面 → 验证命中点和法线"
  "碰撞回调 → 验证 CollisionEvent phase=Enter 触发"
```

---

## CI/CD 集成

### Phase 0 实际 CI 配置（已落地）

**平台**: GitHub Actions（跨平台、免费额度充足）

当前 `.github/workflows/ci.yml` 在 Windows + Linux 矩阵上执行以下步骤：

```
Phase 0 CI Pipeline (每次 push/PR):
  Trigger: push → [main, develop], pull_request → [main]

  1. Setup Environment
     ├── Windows: msvc-dev-cmd (ilammy/msvc-dev-cmd@v1)
     ├── Linux: apt-get install ninja-build glslang-tools spirv-tools libx11-dev libxrandr-dev libwayland-dev libxkbcommon-dev
     └── VCPKG_ROOT env var: Windows=C:/vcpkg, Linux=/usr/local/share/vcpkg

  2. Configure  — cmake --preset ci -DDUCT_REQUIRE_SHADER_VALIDATION_TOOLS=ON
  3. Build      — cmake --build --preset ci

  4. Dependency Boundary Check
     └── python tools/check_include_boundaries.py --root .
         （验证 layer 依赖方向：lower-only rule）

  5. Unit Tests  — ctest --preset ci -L unit --output-on-failure
     （包含 duct_validate_shaders；跳过 gpu/integration/benchmark）
```

**矩阵**: `fail-fast: false`，Windows → ubuntu 独立运行，一个平台失败不取消另一个。

### CMake CI Preset

CI 使用专用 preset (`ci`)，与开发 preset 分离：

```json
{
  "name": "ci",
  "configurePreset": "ci-vcpkg-env",
  "inheritFrom": "ci-vcpkg-env"
}
```

CI preset 的关键差异：
- 使用 runner 预装的 vcpkg（`VCPKG_ROOT` 环境变量），不执行 `vcpkg install`
- Release 或 CI 优化构建标志
- `DUCT_ENABLE_GPU_TESTS=OFF`（默认值）

### 测试标签分类与运行策略

| 标签 | 说明 | CI 运行？ | 运行方式 |
|------|------|----------|---------|
| `unit` | 纯逻辑，无硬件依赖 | 自动 (Windows + Linux) | `ctest -L unit` |
| `integration` | 多模块协作 | 自动（排除 GPU/window/Vulkan 子集）| `ctest -L integration -LE "gpu\|window\|vulkan"` |
| `gpu` | 需要真实 GPU + 显示环境 | 不运行 | 本地 `ctest -L gpu` |
| `vulkan` | 需要 Vulkan Loader | 不运行 | 本地 `ctest -L vulkan` |
| `window` | 需要窗口系统 | 不运行 | 本地 `ctest -L window` |
| `benchmark` | 性能基准，运行慢 | 不运行 | 本地 `ctest -L benchmark` |

`duct_validate_shaders` 标记为 `unit;tools`。它编译 `shaders/**/*.glsl` 到临时 build 目录，
校验提交的 `.spv`，并用 `spirv-dis --no-header` 比较再生成 SPIR-V 与提交版本，防止
shader 源码和二进制资产漂移。

**GPU 测试策略**：需要真实 GPU 的集成测试通过 `DISABLED` 属性 + `DUCT_ENABLE_GPU_TESTS` 编译开关控制：

```cmake
set_tests_properties(duct_test_vulkan_clear PROPERTIES
    LABELS "integration;vulkan;gpu;window"
    DISABLED $<NOT:$<BOOL:${DUCT_ENABLE_GPU_TESTS}>>
)
```

### 长期目标 CI（每次 Push）

```
CI Pipeline (目标):
  1. Build (Debug + Release, Windows + Linux)
  2. Unit Tests (全部, headless-norender 模式, 无需 GPU)
  3. Integration Tests (核心流程)
  4. Lint (clang-tidy / clang-format check)
  5. Sanitizers:
     Debug: AddressSanitizer + UndefinedBehaviorSanitizer
     Optional: ThreadSanitizer (慢)
  6. (可选) Benchmark Regression Check
```

### Golden Image CI（独立 Job）

```
Golden Image Pipeline (self-hosted GPU runner, 固定真实 GPU):
  1. Build (DUCT_HEADLESS + DUCT_HEADLESS_RENDER)
  2. Golden Image Tests (headless-render 模式, 需要 Tier 1 真实 GPU)
  3. 差异报告生成（失败时上传 diff 图片到 Artifacts）
```

> Golden Image 测试需要 self-hosted GPU runner（如 NVIDIA RTX 4060），固定 GPU 型号。
> GitHub Actions 的 `windows-latest` runner 无 GPU，无法运行 Golden Image 测试。

### CI 故障排查

| 症状 | 常见原因 | 检查方式 |
|------|---------|---------|
| `ctest -L unit` 无测试运行 | build 失败或用错 preset | 检查 build 步骤输出 |
| 测试超时 | 死锁或无限循环 | 用 `ctest --timeout 30` |
| include boundary check 失败 | 引入反向依赖 | 检查新增的 #include 路径 |
| 平台差异（Windows 通过、Linux 失败） | 路径分隔符、编码、行尾 | 在对应平台本地重现 |
| VFS 测试失败 | 临时目录权限问题 | runner 的 `/tmp` 或 `%TEMP%` 权限 |

---

## 设计决策

| 决策 | 理由 |
|------|------|
| 选择 doctest 框架 | 编译极快，单头文件，无依赖，与 Catch2 语法兼容 |
| 每测试文件一个可执行文件 | 并行编译，隔离失败，简化 CTest 集成 |
| Phase 0 用原始 assert（未迁移 doctest） | 最小依赖，优先建立测试覆盖率 |
| 独立可执行文件而非 doctest 单可执行文件 | 增量编译友好，单文件变更只重编译一个目标 |
| Phase 0 开始写测试 | 越晚写成本越高 |
| GPU 测试 CTest `DISABLED` | CI 无 GPU，开发者本地按需开启 |
| Golden Image 测试 | 渲染回归唯一可靠方案 |
| 跨平台 CI | 防止平台特定 bug |
| 自建 benchmark 框架而非外部库 | 零依赖，精确控制防优化策略，checksum 验证 |
| SEH 崩溃捕获（Windows GPU 测试） | 防止驱动崩溃挂死 CI / 测试 runner |
| VFS 测试用真实临时目录而非 mock | 验证真实文件系统行为（权限、路径规范化、平台差异）|

---

## 被依赖

- 所有模块（测试覆盖）
- `15-build-system.md` -- CMake 测试集成
