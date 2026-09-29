# RHI 与后端维护性整理计划

> 归档：2026-09-29。对应代码已经在仓库里。现行行为以源码和架构文档为准，本文不再是施工入口。

| 项目 | 约定 |
|---|---|
| 状态 | 未开始。用户 2026-09-27 决定：只做维护性整理，不推进任何新渲染能力 |
| 角色 | 本文由负责判断者编写；执行者按 [维护规则 §3.2](../../engineering/code-maintenance.md#32-执行者开工施工与停止) 施工；验收者读实际 diff 与原始输出 |
| 与总计划关系 | [codebase-renovation-plan](../../plans/codebase-renovation-plan.md) 的 R11 已收口；本计划是后续专题，不改 R11 记录 |
| 基线 | HEAD `72cb7a45`，全量非 benchmark CTest 4333/4333（总计划记录）。开工前执行者必须重新 `git status` 与 `git log -1`，基线不同就先报告 |
| 提交 | 未授权，任何包都不提交、不推送 |

## 0. 执行者必读（每个包都适用）

这一节是硬规则。任何一条和"让测试变绿"冲突时，以本节为准，停下来报告。

### 0.1 目标是什么

每个包的目标都是：**运行行为完全不变**，代码更少、更一致。所以验收标准永远是"改之前能跑的，改之后以同样结果跑"，不是"编译通过"。测试全绿但行为变了，就是失败。

### 0.2 一次只做一个包

- 按 P1 → P2 → P3 → P3b → P4 → P5 → P6 → P8 顺序（P7 暂缓）。上一包验收通过（进度表写"已验收"）之前，不开始下一包。
- 进度表"需用户确认"列为"是"的包，在用户确认前不能动。
- 只改该包"允许修改的文件"里列出的文件。编译报错指向列表外的文件时，停下报告，不要去改。

### 0.3 禁止事项

1. 不改测试期望值、不删测试、不加 `DISABLED_`、`GTEST_SKIP()`，也不改 CTest `DISABLED` 属性。例外只有本计划明确写出的机械替换（例如把 `FrameResourceState::X` 换成 `rhi::ResourceState::X`）。
2. `tests/data/` 下任何文件不得变化，不重录 golden。
3. 不写兼容别名、转发或开关：`using FrameResourceState = ...`、`#define`、宏开关、`#pragma warning` 屏蔽告警、`// NOLINT`、`using namespace` 都不行。
4. 不改 `vcpkg.json`、`vcpkg-configuration.json`、`CMakePresets.json`、`config/*.toml`、`.clang-format`。
5. 不新建源文件。唯一例外是 P4 指定的两个文件。
6. 不碰第 3 节 D1–D7 登记项，也不"顺手"修包外发现的问题。发现的问题写进交付的"摩擦/缺口"行。
7. 不用 CPU 测试结果替代 GPU gate。GPU 测试没跑或被跳过，就写"未跑/跳过"，不写"通过"。
8. 不 `git stash`、`reset`、`clean`、`checkout -- <file>`，不动别人未提交的修改。
9. 不另建构建树，不清 CMake cache，不换 preset。

### 0.4 构建与测试命令（照抄，只替换尖括号）

在仓库根目录用 PowerShell 执行。

```powershell
# 日常树：具名目标构建（可以一次给多个 target）
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target <target1> <target2>

# 先列出测试，确认过滤器命中数 > 0；命中 0 就是过滤器写错了，报告而不是跳过
.\tools\with_msvc_env.ps1 ctest --test-dir build/debug-msvc-ninja/<tests子目录> -N -R "<regex>"

# 运行
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --test-dir build/debug-msvc-ninja/<tests子目录> -R "<regex>" --output-on-failure

# GPU 树（真实 GPU gate）。树已存在（build/debug-msvc-ninja-gpu），不要删除它
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target <targets>
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --test-dir build/debug-msvc-ninja-gpu/tests/integration/rendering -L <d3d12|vulkan> --output-on-failure

# 全量非 benchmark 回归（只在包里写明时跑）
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure

# 格式与空白
python tools/check_clang_format.py
git diff --check
```

测试目录对应关系：

| 目录 | 内容 |
|---|---|
| `tests/unit/rendering` | `duct_test_frame_graph`、`duct_test_frame_graph_physicalize`、`duct_test_forward_pipeline`、`duct_test_rhi_*`、`duct_test_d3d12_*`（单元）、`duct_test_gpu_runtime` 等 |
| `tests/unit/rendering_vulkan` | `duct_test_vulkan_*`（单元）、`duct_test_vk_common_format`、`duct_test_rhi_blend` |
| `tests/integration/rendering` | `duct_test_d3d12_*` / `duct_test_vulkan_*` 集成测试。标签 `gpu;window`，只在 GPU 树启用 |

CTest 测试名格式是 `<target>::<Suite>.<Case>`，所以 regex 用 `^duct_test_frame_graph::` 这样的前缀。

失败时先分类（代码、过滤器、锁文件、环境、过期产物），修正原因后只补跑受影响的检查。同一原因不原样重试。

### 0.5 每包交付格式

```text
包：Px
改动文件：<git diff --stat 原样粘贴>
验收 grep：<命令 + 原样输出>
构建：<命令> → 成功/失败
测试：<命令> → <N passed / M failed / K skipped>（每个过滤器分别列）
GPU gate：<命令 + 结果>，或"未跑：原因"
未完成/保留：<内容或"无">
摩擦/缺口：<一行，没有写"无">
```

## 1. 证据级别

- **已核实**：2026-09-27 在当前工作树里读源码或搜索确认过。
- 行号是当时的位置，只作定位参考。施工以符号名为准，行号对不上不算事实冲突。

## 2. 执行包

### P1 — 删除两处死代码（Vulkan 旧屏障函数、D3D12 恒等函数）

**事实（已核实）：**
- [vk_resource_state.h](../../../engine/rendering/vulkan/vk_resource_state.h) 声明、[vk_resource_state.cpp](../../../engine/rendering/vulkan/vk_resource_state.cpp) 定义的 `PipelineStageForLayout` 和 `AccessMaskForLayout`（不带 `2` 后缀、返回 `VkPipelineStageFlags` / `VkAccessFlags` 的旧版），全仓没有调用方。所有调用都走 `PipelineStageForLayout2` / `AccessMaskForLayout2`。
- [d3d12_resource_registry.cpp](../../../engine/rendering/d3d12/d3d12_resource_registry.cpp) 匿名命名空间里的 `RootSignatureVersionMajor(D3D_ROOT_SIGNATURE_VERSION)`，两个分支都返回 `1`，唯一调用在 `QueryBackendCapabilities` 里。

**允许修改的文件：** `engine/rendering/vulkan/vk_resource_state.h`、`engine/rendering/vulkan/vk_resource_state.cpp`、`engine/rendering/d3d12/d3d12_resource_registry.cpp`。

**固定决定：**
- 删除旧版 `PipelineStageForLayout`、`AccessMaskForLayout` 的声明和定义。带 `2` 的版本一个字符都不改。
- 删除 `RootSignatureVersionMajor` 函数，调用点改成 `snapshot.rootSignatureVersionMajor = 1;`，上一行加注释 `// D3D12 root signature versions queried here are 1.0 and 1.1; both have major version 1.`
- `RootSignatureVersionMinor`、`BackendCapabilitySnapshot` 字段、诊断文字都不动。

**步骤：**
1. 先搜调用方：`rg -n "\bPipelineStageForLayout\(|\bAccessMaskForLayout\(" engine tests labs editor-app runtime-app`。除定义和声明外还有命中，就停下报告。
2. 删除并修改。

**验收：**
- 上面的 `rg` 零命中。
- 构建 `duct_rhi_vulkan duct_rhi_d3d12 duct_test_vulkan_command_list duct_test_d3d12_resource_registry`。
- 测试 `tests/unit/rendering_vulkan` 下的 `^duct_test_vulkan_`，以及 `tests/unit/rendering` 下的 `^duct_test_d3d12_resource_registry::`。

**停止条件：** 第 1 步搜到调用方。

### P2 — 测试里重复的空 CommandList 换成共享 mock

**事实（已核实）：**
- [test_rhi_frame_resource.cpp](../../../tests/unit/rendering/test_rhi_frame_resource.cpp) 定义了本地 `NullCommandList`，所有方法都返回 Ok，只在一处用作 `SubmitAndPresent` 的参数。文件已经 include [mock_rhi_device.h](../../../tests/shared/rendering/mock_rhi_device.h)，里面有 `duct::tests::rendering::MockCommandList`。
- 其他本地 CommandList 各有独立职责，**保留不动**：
  - `test_frame_graph.cpp` 的 `MockCommandList` 把 pass 回调插入的命名事件和 barrier 交错记录，`SetIndexBuffer`/`DrawIndexed`/`PushConstants` 故意返回错误。
  - `test_postprocess.cpp` 的 `PostprocessCommandList` 做故障注入。
  - `tests/shared/rendering/recording_command_list.h` 供 imgui 测试记录命令流。

**允许修改的文件：** 只有 `tests/unit/rendering/test_rhi_frame_resource.cpp`。

**固定决定：** 删除 `NullCommandList` 类，使用处改成 `duct::tests::rendering::MockCommandList cmdList;`（可以在文件顶部已有的 `using` 旁加 `using duct::tests::rendering::MockCommandList;`）。不改任何 `TEST` 的断言。

**验收：** 构建 `duct_test_rhi_frame_resource`；运行 `tests/unit/rendering` 下的 `^duct_test_rhi_frame_resource::`。用例数与改前相同，改前先 `-N` 记录一次数量。

**停止条件：** 换成共享 mock 后有断言失败。这说明该测试依赖"所有调用都成功"，停下报告，不要改断言。

### P3 — D3D12 头文件统一到 vcpkg DirectX-Headers

**事实（已核实）：**
- vcpkg 的 `directx-headers` 包导出 `Microsoft::DirectX-Headers`（include 目录 `vcpkg_installed/x64-windows/include`，头文件在 `directx/` 子目录）和 `Microsoft::DirectX-Guids`（静态库）。
- `D3D12MemoryAllocator` 导出的 target 已经以 INTERFACE 形式带上 `Microsoft::DirectX-Headers;Microsoft::DirectX-Guids` 和定义 `D3D12MA_USING_DIRECTX_HEADERS`。所以 D3D12MA 按 `<directx/d3d12.h>` 编译。
- 仓库代码 17 个引擎文件和 3 个测试文件写的是 `#include <d3d12.h>`，解析到 Windows SDK 的 d3d12.h。只有 [d3d12_agility_exports.cpp](../../../engine/rendering/d3d12/d3d12_agility_exports.cpp) 用 `<directx/d3d12.h>`。两套头的 include guard 相同，所以一个 TU 里实际生效哪套，取决于谁先被 include。这就是要消除的不确定性。
- [d3d12/CMakeLists.txt](../../../engine/rendering/d3d12/CMakeLists.txt) 的 `duct_rhi_d3d12` 以 PRIVATE 链接 `GPUOpen::D3D12MemoryAllocator d3d12.lib dwmapi.lib dcomp.lib dxgi.lib dxguid.lib`，没有直接链接 `Microsoft::DirectX-Headers`。测试通过 `duct_rhi_d3d12` 的 PUBLIC 依赖拿不到 DirectX-Headers 的 include 目录。
- DirectX-Headers **不含** `dxgi1_6.h` / `dxgidebug.h`，这两个继续来自 Windows SDK。

**允许修改的文件：**
- `engine/rendering/d3d12/CMakeLists.txt`
- 以下文件中的 `#include <d3d12.h>` 这一行（每个文件只改这一行）：
  - `engine/rendering/d3d12/`：`d3d12_adapter.cpp`、`d3d12_debug.h`、`d3d12_descriptor_storage.h`、`d3d12_device_internal.h`、`d3d12_device_lost.h`、`d3d12_device_util.h`、`d3d12_device.cpp`、`d3d12_frame_executor.h`、`d3d12_gpu_allocator.h`、`d3d12_pipeline.h`、`d3d12_presentation_target.h`、`d3d12_resource_registry.cpp`、`d3d12_resource_registry.h`、`d3d12_resource_state.h`、`d3d12_root_signature.h`、`d3d12_validation_diagnostics.h`
  - `tests/unit/rendering/`：`test_d3d12_descriptor_pipeline.cpp`、`test_d3d12_device_lost_debug.cpp`、`test_d3d12_resource_draw.cpp`

**固定决定：**
1. 以上文件的 `#include <d3d12.h>` 全部改为 `#include <directx/d3d12.h>`，位置不动。
2. `<dxgi.h>`、`<dxgi1_6.h>`、`<dxgidebug.h>`、`<wrl/client.h>` 不改。
3. CMake：在已有 `find_package(D3D12MemoryAllocator CONFIG REQUIRED)` 旁加 `find_package(directx-headers CONFIG REQUIRED)`。把 `Microsoft::DirectX-Headers` 加进 `duct_rhi_d3d12` 的 **PUBLIC** 链接（因为公共头 include 它，测试也要用），`Microsoft::DirectX-Guids` 加进 **PRIVATE**。
4. `d3d12.lib`、`dxgi.lib`、`dxguid.lib`、`dwmapi.lib`、`dcomp.lib` 保持原样。**不要**链接 `Microsoft::DirectX12-Core` / `-Layers` / `-Agility`。这几个是 SHARED IMPORTED target，会改变运行时 DLL 的推导和拷贝；Agility DLL 的部署已经由 `cmake/DuctRuntimeDlls.cmake` 负责，本包不碰。
5. `IMPORTED_GLOBAL` 两行、`/INCLUDE:D3D12SDKVersion` 链接选项都不动。

**步骤：**
1. **改前取证**：从缓存读出 Ninja 路径 `Select-String -Path build/debug-msvc-ninja/CMakeCache.txt -Pattern '^CMAKE_MAKE_PROGRAM'`；用 `<ninja> -C build/debug-msvc-ninja -t targets all | Select-String 'd3d12_device.cpp.obj'` 找到 obj 路径；再用 `<ninja> -C build/debug-msvc-ninja -t deps <obj路径> | Select-String 'd3d12\.h'` 记录当前实际用了哪个 d3d12.h（Windows Kits 路径还是 vcpkg_installed 路径）。原样放进交付。
2. 修改 CMake 和 include。
3. 构建（见验收）。如果出现头文件类型冲突或重定义错误，**停下报告**，不要用宏、调整 include 顺序或加 `WIN32_LEAN_AND_MEAN` 之类的办法绕过。
4. **改后取证**：对同一个 obj 重复第 1 步的 `-t deps`，必须只出现 `vcpkg_installed\...\include\directx\d3d12.h`，没有任何 `Windows Kits\...\um\d3d12.h`。另取 `d3d12_gpu_allocator.cpp.obj` 做同样检查。

**验收：**
- `rg -n "#include <d3d12\.h>" engine tests labs editor-app runtime-app` 零命中。
- 第 4 步的 deps 输出符合要求。
- 日常树构建 `duct_rhi_d3d12 duct_editor duct_runtime`，加上 `tests/unit/rendering/CMakeLists.txt` 里所有 `duct_test_d3d12_*` target（用 `rg -n "duct_add_gtest\(duct_test_d3d12_" tests/unit/rendering/CMakeLists.txt` 列出，逐个写进 `--target`）。
- 日常树运行 `tests/unit/rendering` 下的 `^duct_test_d3d12_`。
- GPU 树构建 `tests/integration/rendering/CMakeLists.txt` 里所有 `duct_test_d3d12_*` target，运行 `-L d3d12`。依赖外部资产而跳过的用例，如实写"跳过"。
- `duct_test_d3d12_forward_pipeline`（golden）必须通过，且不改任何期望值或 `tests/data`。

**停止条件：** 统一后出现编译错误、API 差异，或需要改 vcpkg 版本或最低 Windows 版本；GPU 测试有任何新失败。

### P3b — D3D12 设备与命令列表接口升级到 `ID3D12Device5` / `ID3D12GraphicsCommandList4`【用户 2026-09-27 要求；P3 验收后才能做】

**事实（已核实）：**
- 全仓只用基础接口，没有任何带编号的 `ID3D12Device*` / `ID3D12GraphicsCommandList*`。存储点只有这些：
  - [d3d12_device_internal.h](../../../engine/rendering/d3d12/d3d12_device_internal.h)：`Impl` 的 `Microsoft::WRL::ComPtr<ID3D12Device> device_;`，内部 `CommandList` 的构造参数 `ID3D12GraphicsCommandList& commandList` 和成员 `ID3D12GraphicsCommandList& commandList_;`
  - [d3d12_frame_executor.h](../../../engine/rendering/d3d12/d3d12_frame_executor.h)：`InternalCopyCommandList::commandList`、成员 `commandList_`（都是 `ComPtr<ID3D12GraphicsCommandList>`），以及 `NativeCommandList()` / `ResetCurrentCommandList()` 的返回类型 `ID3D12GraphicsCommandList*`
- 设备在 [d3d12_device.cpp](../../../engine/rendering/d3d12/d3d12_device.cpp) 用 `D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(impl->device_.GetAddressOf()))` 创建；命令列表在 [d3d12_frame_executor.cpp](../../../engine/rendering/d3d12/d3d12_frame_executor.cpp) 两处 `CreateCommandList(..., IID_PPV_ARGS(...))` 创建。
- 大量函数参数是 `ID3D12Device&` / `ID3D12Device*`，只调用基础接口方法。

**为什么选这个版本（判断者裁定）：** `ID3D12Device5` / `ID3D12GraphicsCommandList4` 是 Windows 10 1809 系统自带运行时就提供的接口（DXR、render pass 那一代）。即使 Agility SDK 没加载成功、退回系统运行时，设备也能创建，所以这一步不改变最低平台要求。再往上走（enhanced barriers 需要的 `ID3D12Device10` / `ID3D12GraphicsCommandList7`）就依赖 Agility 运行时和驱动能力查询，属于渲染扩展，留在 D2。

**允许修改的文件：** `d3d12_device_internal.h`、`d3d12_device.cpp`、`d3d12_frame_executor.h`、`d3d12_frame_executor.cpp`，以及构建时因返回类型变化而报错的 `engine/rendering/d3d12/` 内文件（只改类型名那一处）。

**固定决定：**
1. 只改**存储类型和创建处**：
   - `ComPtr<ID3D12Device> device_` 改为 `ComPtr<ID3D12Device5> device_`；
   - 所有 `ComPtr<ID3D12GraphicsCommandList>` 改为 `ComPtr<ID3D12GraphicsCommandList4>`；
   - 内部 `CommandList` 的 `ID3D12GraphicsCommandList&` 参数和成员改为 `ID3D12GraphicsCommandList4&`；
   - `NativeCommandList()`、`ResetCurrentCommandList()` 的返回类型改为 `ID3D12GraphicsCommandList4*`（含 `Result<...>` 里的类型）。
2. 创建处保持 `IID_PPV_ARGS(x.GetAddressOf())` 写法不变，类型跟着 ComPtr 走，不加 `As()` 或 `QueryInterface`。拿不到接口时，`D3D12CreateDevice` / `CreateCommandList` 直接返回失败 HRESULT，走现有错误路径。**不写**"拿不到 5 就退回基础接口"的回退分支。
3. 函数参数里的 `ID3D12Device&` / `ID3D12Device*` / `ID3D12GraphicsCommandList&` **一律不改**。派生接口会隐式转换成基类，只需要基础方法的 helper 保持基础类型。
4. 不调用任何新接口方法。本包结束后，除了类型名，代码行为完全相同。
5. `D3D_FEATURE_LEVEL_11_0`（`d3d12_device.cpp` 和 `d3d12_adapter.cpp` 的两处 probe）不改。是否提升 feature level 由用户另行决定。
6. 测试文件里的 `ComPtr<ID3D12Device>`（WARP 设备 helper）不改。

**步骤：**
1. 改前执行 `rg -n "ID3D12Device5|ID3D12GraphicsCommandList4" engine tests`，应当零命中，记录下来。
2. 按固定决定改类型。
3. 构建。只修正"不能从基类指针转成派生类指针"一类的类型错误，每处都只是把类型名改成带编号的版本。需要 `static_cast` 下行转换或 `As()` 时，停下报告。

**验收：**
- `rg -n "ComPtr<ID3D12Device>|ComPtr<ID3D12GraphicsCommandList>" engine/rendering/d3d12` 零命中。
- `rg -n "As\(&|QueryInterface" engine/rendering/d3d12` 的命中与改前完全相同（改前先记录一次）。
- 日常树构建 `duct_rhi_d3d12 duct_editor duct_runtime` 和 `tests/unit/rendering` 的全部 `duct_test_d3d12_*`，并运行 `^duct_test_d3d12_`。
- GPU 树构建并运行 `tests/integration/rendering` 的 `-L d3d12`，必须全部通过，包括 `duct_test_d3d12_forward_pipeline`（golden）和 `duct_test_d3d12_ray_tracing_unsupported_or_smoke`。

**停止条件：** 任何测试里设备或命令列表创建失败（包括 WARP）；需要下行转换；有任何非类型名的改动。

### P4 — 分配器域类型与映射收回 RHI 公共层

**事实（已核实）：** 下列内容在 [vk_gpu_allocator.h](../../../engine/rendering/vulkan/vk_gpu_allocator.h)/[.cpp](../../../engine/rendering/vulkan/vk_gpu_allocator.cpp) 和 [d3d12_gpu_allocator.h](../../../engine/rendering/d3d12/d3d12_gpu_allocator.h)/[.cpp](../../../engine/rendering/d3d12/d3d12_gpu_allocator.cpp) 中逐行相同，并且只依赖公共类型 `MemoryUsage` / `GpuMemoryDomain`（在 `rhi_resource_desc.h`）：
- `enum class GpuAllocationDomain`（DeviceLocal、DeviceLocalHostVisible、Upload、Readback、TransientFrame、BackendPrivate、Count）
- `enum class GpuAllocationResourceKind`（Buffer、Texture、BackendPrivate）
- `constexpr auto kGpuAllocationDomainCount`
- `ToString(GpuAllocationDomain)`、`ToString(GpuAllocationResourceKind)`
- `DomainForMemoryUsage(MemoryUsage)`、`DomainForGpuMemoryDomain(GpuMemoryDomain)`

两者的差异只在 `GpuAllocationPolicy`、`BuildGpuAllocationPolicy`、`MemoryPropertyFlagsForDomain`、`IsMappableDomain`、`MappingCoherencyForMemoryProperties`、`RequiresGpuVirtualAddress`、stats 与分配器类本身。这些都是后端专属的，**全部留在原处**。

**判断者裁定：** 新建一对后端共享的内部文件，与现有 `rhi_validation_diagnostics_internal.h`（两个后端共用）同类：
- `engine/rendering/rhi/rhi_gpu_allocation_internal.h`
- `engine/rendering/rhi/rhi_gpu_allocation_internal.cpp`

命名空间用 `duct::rhi`（不用 `detail`），这样后端命名空间里的非限定名和 ADL 都能找到，调用点不用改。

**允许修改的文件：** 上面两个新文件、`engine/rendering/rhi/CMakeLists.txt`、四个 allocator 源文件、`tests/unit/rendering_vulkan/test_vulkan_gpu_allocator.cpp`、`tests/unit/rendering/test_d3d12_gpu_allocator.cpp`、`tests/unit/rendering/test_d3d12_resource_draw.cpp`、`tests/unit/rendering/test_rhi_resource_desc.cpp`。

**固定决定：**
1. 上面列出的 7 项从两个后端各剪一份，**逐字**搬进新文件：声明放 .h，函数体放 .cpp。switch 分支、返回值、字符串一个字符都不改。
2. 新 .h 以 `#pragma once` 开头，include `"engine/rendering/rhi/rhi_resource_desc.h"`、`<cstddef>`、`<cstdint>`，头部自包含。
3. 两个新文件都加进 `engine/rendering/rhi/CMakeLists.txt` 的 `add_library(duct_rhi ...)` 列表和 `source_group(...)` 列表，放在 `rhi_gpu_diagnostics.h` 之后。
4. 两个后端的 allocator 头 include 新头，删掉本地副本。
5. 三个测试文件里的 `using duct::rhi::vulkan::GpuAllocationDomain;` / `using duct::rhi::d3d12::...` 改为 `using duct::rhi::GpuAllocationDomain;` / `using duct::rhi::GpuAllocationResourceKind;`。其余断言不动。
6. 在 `test_rhi_resource_desc.cpp` 新增 **一个** TEST `RhiGpuAllocation.DomainMappingsAndNamesAreStable`，逐个断言：
   - `DomainForGpuMemoryDomain` 对 `GpuMemoryDomain` 全部 8 个值的结果（AccelerationStructure、AccelerationStructureScratch → DeviceLocal）；
   - `DomainForMemoryUsage` 对 3 个 `MemoryUsage` 值的结果；
   - 两个 `ToString` 对每个枚举值的字符串，以及 `ToString(GpuAllocationDomain::Count)` 为 `"Unknown"`。
   期望值从搬移前的实现抄，不许根据"应该是什么"自己写。

**验收：**
- `rg -n "enum class GpuAllocationDomain|enum class GpuAllocationResourceKind|auto DomainForMemoryUsage|auto DomainForGpuMemoryDomain" engine` 每个模式只命中 `rhi_gpu_allocation_internal.*`。
- 构建 `duct_rhi duct_rhi_vulkan duct_rhi_d3d12 duct_test_vulkan_gpu_allocator duct_test_d3d12_gpu_allocator duct_test_d3d12_resource_draw_unit duct_test_rhi_resource_desc duct_editor`。
- 运行 `^duct_test_vulkan_gpu_allocator::`（rendering_vulkan），以及 `^duct_test_d3d12_gpu_allocator::|^duct_test_d3d12_resource_draw_unit::|^duct_test_rhi_resource_desc::`（rendering）。每个前缀单独 `-N` 确认命中数 > 0。
- target 对应关系（已核实）：`test_d3d12_resource_draw.cpp` → `duct_test_d3d12_resource_draw_unit`；`test_rhi_resource_desc.cpp` → `duct_test_rhi_resource_desc`（只链接 `duct_core duct_rhi`，新文件在 `duct_rhi` 里，不需要改测试 CMake）。
- 不跑 GPU 树（本包不改运行时行为；分配结果由上述单测覆盖）。

**停止条件：** 发现两个后端的这 7 项有任何一个字符不同；新头引起循环 include；`check_include_boundaries.py` 报违规（运行 `python tools/check_include_boundaries.py`）。

### P5 — FrameGraph 状态枚举并入 `rhi::ResourceState`【用户 2026-09-27 已确认合一】

**事实（已核实）：**
- `frame_graph::FrameResourceState`（[frame_graph_compile_plan.h](../../../engine/rendering/frame_graph/frame_graph_compile_plan.h)）和 `rhi::ResourceState`（[rhi_resource_desc.h](../../../engine/rendering/rhi/rhi_resource_desc.h)）底层类型都是 `std::uint16_t`，18 个枚举值顺序完全一致，唯一差别是最后一个名字：`Scratch` 对应 `AccelerationStructureScratch`。
- 两者靠 [frame_graph_compile_plan.cpp](../../../engine/rendering/frame_graph/frame_graph_compile_plan.cpp) 的 `ToFrameResourceState` / `ToRhiResourceState` 两个 switch 互转。
- FrameGraph 已经依赖 RHI：`TextureDesc::initialState` 本身就是 `rhi::ResourceState`，`Builder::Read/Write` 同时有 `rhi::ResourceState` 和 `FrameResourceState` 两套重载（前者转成后者再转发）。
- `BuildDebugDump` **不输出状态名**，所以 golden 和 dump 文本不会变。
- 没有对该枚举做 `static_cast`、hash 或序列化。
- 使用处：引擎 `frame_graph_compile_plan.h/.cpp`、`frame_graph.h/.cpp`、`render_transient_runtime/frame_graph_physicalize.cpp`；测试 `test_frame_graph.cpp`、`test_analytic_grid_overlay.cpp`、`test_postprocess.cpp`、`test_render_runtime.cpp`、`test_d3d12_frame_graph_barriers.cpp`、`test_forward_transparency.cpp`、`test_gpu_real_model_e2e.cpp`、`test_scene_renderer.cpp`；文档 `03a-rendering-rhi.md`、`CODEBASE_REALITY.md` 各一句 "backend-neutral `FrameResourceState`"。

**裁定（用户已确认）：** 合一，FrameGraph 直接使用 `rhi::ResourceState`。理由：`rhi::ResourceState` 本身就是后端中立的公共枚举；FrameGraph 的公共 API 已经暴露它；独立枚举没有表达任何 RHI 无法表达的状态，只多了两个 switch 和一套重载。

**允许修改的文件：** 上面"使用处"列出的全部文件。`docs/archive/` 不动。

**固定决定：**
1. 删除 `enum class FrameResourceState`，以及 `ToFrameResourceState`、`ToRhiResourceState` 的声明和定义。
2. 所有 `FrameResourceState` 类型改为 `rhi::ResourceState`；`FrameResourceState::X` 改为 `rhi::ResourceState::X`，其中 `FrameResourceState::Scratch` 改为 `rhi::ResourceState::AccelerationStructureScratch`。测试里 `duct::frame_graph::FrameResourceState::X` 改为 `duct::rhi::ResourceState::X`；文件顶部的 `using duct::frame_graph::FrameResourceState;` 改为 `using duct::rhi::ResourceState;`，前提是该文件没有别的 `ResourceState` 名字冲突，冲突就写全限定名。
3. `ToRhiResourceState(x)` 的调用直接改成 `x`；`ToFrameResourceState(x)` 同样直接改成 `x`。
4. `Builder`：删除接收 `FrameResourceState` 的 `Read`、`Write` 两个重载。把它们的函数体移进接收 `rhi::ResourceState` 的重载，替换原来的转发调用。行为必须和改前经由转发执行的完全一致。
5. `frame_graph_compile_plan.h` 需要显式 include `"engine/rendering/rhi/rhi_resource_desc.h"`（已有则不加）。
6. 文档两句改为 "使用 RHI 公共 `rhi::ResourceState` 的 compile plan"，其余文字不动。只改正文，不动 front-matter，不触发 archmap。
7. 测试断言只做第 2 条的机械替换，比较的状态值不变。

**验收：**
- `rg -n "FrameResourceState|ToRhiResourceState|ToFrameResourceState" engine tests labs editor-app runtime-app docs --glob "!docs/archive/**" --glob "!docs/plans/rhi-backend-maintainability-plan.md"` 零命中。
- `git diff --stat -- tests/data` 为空。
- 构建日常树 `all`（公共头改动影响面广，用 `cmake --build --preset debug-msvc-vcpkg-ninja`，不带 `--target`）。
- 运行全量非 benchmark CTest，通过数不少于基线（4333 加上本计划新增的用例）。
- GPU 树构建并运行 `-L d3d12` 和 `-L vulkan`（`tests/integration/rendering`）。

**停止条件：** 发现任何按 `FrameResourceState` 数值做的比较、排序或持久化；替换后有测试比较的状态值改变；需要改 archmap 声明的依赖。

### P6 — `03a-rendering-rhi.md` §14 失真代码块

**事实（已核实）：** [03a-rendering-rhi.md](../../architecture/01-core/03a-rendering-rhi.md) 中以 `inline constexpr std::uint32_t kApiVersion = 3;` 开头的 ```cpp 代码块（约 L760–L833，到 `} // namespace duct::rhi` 结束，紧接在 `### 15. Frame Graph 资源别名示例` 之前）有这些失真：
- 版本写 3，实际 [rhi_device.h](../../../engine/rendering/rhi/rhi_device.h) 是 `kApiVersion = 5`；
- `ResourceBarrierKind` 缺 `Aliasing`（实际定义在 [rhi_rendering.h](../../../engine/rendering/rhi/rhi_rendering.h)）；
- `CommandList` 方法写成 `void` 返回、以对象引用传参，实际全部返回 `Result<void>`、以 handle 传参；
- 列出了公共 RHI 里不存在的 `DrawIndirect`、`DrawMeshTasks`、`Dispatch`、`CreateComputePipeline`。

§29 "对外接口摘要" 已明确声明是长期目标形态，本包不动。

**允许修改的文件：** 只有 `docs/architecture/01-core/03a-rendering-rhi.md`，而且只改上述代码块。

**固定决定：** 整个代码块替换为：
1. 一句话："当前合同以公共头为准：[rhi_device.h]、[rhi_command_list.h]、[rhi_rendering.h]、[rhi_resource_desc.h]（`kApiVersion = 5`）。" 链接用相对路径 `../../../engine/rendering/rhi/<file>`。
2. 一个列表，列出 `rhi_command_list.h` 中 `CommandList` 的实际纯虚方法名。执行者打开该头逐个抄写，只写方法名，不写签名。
3. 一句话："公共 RHI 当前没有 indirect draw、mesh shader、compute dispatch 和 compute pipeline；它们属于未开始的渲染扩展，不在本合同内。"

不动 front-matter，不改其他节。

**验收：** 第 2 条列表里的每个名字都能在 `engine/rendering/rhi/rhi_command_list.h` 中 `rg` 到；链接路径指向存在的文件；`git diff --check`。

### P7 — Vulkan barrier 录制合批【暂缓：用户同意判断者建议，本计划不施工】

**事实（已核实）：** [vk_command_list.cpp](../../../engine/rendering/vulkan/vk_command_list.cpp) 的 `CommandList::TransitionResources` 先把整批 barrier 准备成 `prepared`（`NativeBarrier` 是 `VkImageMemoryBarrier2` / `VkBufferMemoryBarrier2` 的 variant），再对 **每一个** 单独调用 `vkCmdPipelineBarrier2`。R11.2 的"先准备、后录制、失败不留半批"协议必须保持。

**正确性约束（重要）：** 同一次 `vkCmdPipelineBarrier2` 内的多个 barrier 之间 **没有执行顺序**。同一批里同一个 image 可能先有 aliasing barrier（UNDEFINED→GENERAL）、再有 layout transition，或者连续两次 transition。把它们放进同一次调用就是同步错误，validation 不一定能报出来。

**允许修改的文件：** 只有 `engine/rendering/vulkan/vk_command_list.cpp` 中 `TransitionResources` 末尾的录制循环。

**固定决定：** 把 `prepared` 按原顺序切成若干段，每段一次 `vkCmdPipelineBarrier2`（每段的 image 和 buffer barrier 分别放进 `pImageMemoryBarriers` 和 `pBufferMemoryBarriers`）。切段规则：当前 barrier 的 `VkImage`（image barrier 的 `.image`）或 `VkBuffer`（buffer barrier 的 `.buffer`）已经在当前段里出现过，就先提交当前段，再开新段。准备阶段、校验、pending layout 的预留和发布代码一行都不动。段内容器用函数内局部 `std::vector`，不引入新类型或新 helper 文件。

**验收：** 构建 `duct_rhi_vulkan` 和 `tests/unit/rendering_vulkan` 下全部 target 并运行；GPU 树运行 `tests/integration/rendering` 的 `-L vulkan`，其中 `duct_test_vulkan_resource_contract` 的 `RejectedBarrierBatchKeepsPendingTextureLayoutsUnchanged`、`BufferAliasBarrierUsesResourceRelativeRange` 必须通过；`duct_test_vulkan_rendering_golden` 通过；测试输出中没有新的 `VUID-` 字样（改前改后各跑一次，对比）。

**停止条件：** 任何 GPU 测试失败或出现新的 VUID。

### P8 — 收口

1. 在日常树完整构建一次，跑一次全量非 benchmark CTest（P5 已跑且之后只改了 P6/P7 时，只补跑 P7 的验收）。
2. **用户人工验收**（执行者不能代做，交付里写"待用户验收"）：
   - 运行 `build/debug-msvc-ninja/editor-app/duct_editor.exe`，打开一个项目，场景视图正常出图，拖动相机没有闪烁或黑屏，退出时没有报错弹窗。
   - 默认配置走 Vulkan。D3D12 的运行路径由 P3 的 GPU gate 覆盖；需要人工看 D3D12 画面时由用户自己改配置，执行者不改 `config/engine.toml`。
3. 更新本文进度表；全部完成后，由判断者把本文移入 `docs/archive/plans/`。

## 3. 登记但不在本计划施工

这些是真实缺口，但修复会改变公共合同或新增能力，超出维护性范围。实施顺序和已定结论在 [rhi-backend-extension-plan](../../plans/rhi-backend-extension-plan.md)。本维护计划的执行者仍不得提前施工。

| 编号 | 事实 | 为什么不在这里做 |
|---|---|---|
| D1 | Vulkan barrier 的 stage/access 只由 image layout 推导，`SHADER_READ_ONLY` 固定为 `FRAGMENT_SHADER`（已核实，`vk_resource_state.cpp` 的 `PipelineStageForLayout2`）。当前只有片元着色器读取，行为正确；一旦顶点或计算着色器读取，同步就会出错 | 修法是把 FrameGraph 的 `FrameAccessStage` 传到 RHI barrier，属于公共 barrier 合同变更 |
| D2 | P3b 把接口提到 `ID3D12Device5` / `ID3D12GraphicsCommandList4` 后仍然留下的部分：feature level 仍为 `D3D_FEATURE_LEVEL_11_0`；更高接口（mesh shader 需要 `CommandList6`，enhanced barriers 需要 `Device10` / `CommandList7`）依赖 Agility 运行时加载成功和驱动能力查询。当前没有核实 Agility 加载失败时是否 fail-loud。DXGI 已是 `IDXGIFactory6` / `IDXGISwapChain3`，不需要动 | 实施见扩展计划 E1、E2。feature level 已定保持 11_0。存储接口目标是 Device10 / CommandList7，且先取证 Agility |
| D3 | 公共 API 没有 Queue 对象，只有单 command list 加 `SubmitAndPresent`；每个后端只有一个图形队列；上传同步等待；没有 timeline semaphore | 属于提交模型重设计，影响 presentation、retirement、device-lost 合同 |
| D4 | `BindingType` 只有两种且禁止数组；gpu_runtime 的 `DescriptorKind` / `BindlessResourceKind` 词汇更多，且有真实消费者 | 两层词汇是否合一要随绑定模型扩展一起裁定；不能当死代码删 |
| D5 | `GraphicsPipelineDesc` 只有单个 color attachment，没有采样数；pipeline 和 layout 共用 `PipelineHandle` | 属于 pipeline 模型重设计 |
| D6 | D3D12 一开验证就强制 GPU-based validation，没有独立开关 | 新增配置项属于功能变化 |
| D7 | Vulkan 没有 volk，扩展函数每次现取 `vkGetDeviceProcAddr` | 需要新增依赖；等扩展函数增多时再引入 |
| D8 | 每给 `rhi::CommandList` 加一个虚函数，要同步改 5 个测试实现（P2 之后是 4 个） | 各自承担不同的测试职责；要减少，需要设计一个可配置的共享录制 mock，属于测试基础设施设计 |

## 4. 进度

| 包 | 需用户确认 | 状态 | 记录 |
|---|---|---|---|
| P1 | 否 | 执行者已验证 | 2026-09-28。旧 barrier 函数零调用后删除；root signature major 改为常量 1。Vulkan 单元 105/105，D3D12 registry 8/8 |
| P2 | 否 | 执行者已验证 | 2026-09-28。`NullCommandList` 换成 `MockCommandList`。改前改后都是 7 个用例，7/7 |
| P3 | 否 | 执行者已验证 | 2026-09-28。`#include <d3d12.h>` 改为 `<directx/d3d12.h>`，并 PUBLIC/PRIVATE 链接 DirectX-Headers/Guids。改前 deps 不含 d3d12.h（Windows SDK 头被外部 include 过滤）；改后 `d3d12_device.cpp.obj` 与 `d3d12_gpu_allocator.cpp.obj` 只依赖 `../debug/vcpkg_installed/x64-windows/include/directx/d3d12.h`。日常 D3D12 单元 109/109；GPU `-L d3d12` 65/65，含 golden |
| P3b | 已确认 | 执行者已验证 | 2026-09-28。存储类型改为 `ID3D12Device5` / `ID3D12GraphicsCommandList4`。适配器探测里的 `ComPtr<ID3D12Device> probeDevice` 按固定决定保留，所以验收 grep 仍有这一处。日常 D3D12 单元 109/109；GPU `-L d3d12` 65/65，含 golden 与 ray tracing smoke |
| P4 | 否 | 执行者已验证 | 2026-09-28。两份域映射逐字相同后收进 `rhi_gpu_allocation_internal.*`。Vulkan allocator 11/11，D3D12 allocator 15/15，draw unit 4/4，resource desc 59/59。`check_include_boundaries.py` 对本次文件无命中；脚本还会扫 `.kilo/worktrees` 并因路径前缀报 119 条，未改那棵树 |
| P5 | 已确认 | 执行者已验证 | 2026-09-28。`FrameResourceState` 并入 `rhi::ResourceState`。日常全量非 benchmark：4362 passed / 0 failed（4491 条里 GPU 集成测试在日常树为 Disabled，另有 5 个既有 symlink 用例 Skipped）。GPU `-L d3d12` 65/65，`-L vulkan` 48/48 |
| P6 | 否 | 执行者已验证 | 2026-09-28。§14 失真代码块改为公共头链接和 `CommandList` 纯虚方法名 |
| P7 | — | 执行者已验证 | 2026-09-28 按句柄切段录制。改前改后 GPU `-L vulkan` 都是 48/48，输出都没有 `VUID-`。单元 `tests/unit/rendering_vulkan` 117/117。未归档 |
| P8 | 否 | 待用户验收 | 代码门禁已由 P5 覆盖（之后只有 P6 文档）。编辑器出图、相机和退出由用户看。判断者在人工验收后再把本文移入 `docs/archive/plans/` |

## 5. 给执行者的粘贴提示词

```text
你是 Duct Engine 的执行者，只做维护性整理，不新增功能。

先读：AGENTS.md → docs/engineering/code-maintenance.md §2、§3.2 → docs/plans/rhi-backend-maintainability-plan.md 全文。

本轮只做 <Px>。规则：
- 只改该包"允许修改的文件"。编译错误指向列表外的文件时，停下报告。
- "固定决定"逐条照做，不做等价改写，不"顺便优化"。
- 第 0.3 节禁止事项是硬规则，尤其是：不改测试期望、不重录 golden、不写兼容别名、不碰 D1–D8。
- 命令照抄第 0.4 节。每个 ctest 过滤器先 -N，确认命中数 > 0。
- 目标是运行行为完全不变。测试全绿但行为变了，算失败。拿不准就保留原行为，停下来问。
- 需要 GPU gate 的包必须跑 GPU 树；没跑就写"未跑"，不能写"通过"。
- 不提交、不推送、不 stash/reset。完成本包后停下，不自动开始下一包。

最终回复严格按第 0.5 节格式。
```
