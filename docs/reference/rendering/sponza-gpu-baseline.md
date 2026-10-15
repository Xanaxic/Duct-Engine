# Sponza GPU 基线

测量日期：2026-10-15。对应 [样例场景计划 §5](../../plans/rendering-sample-scenes-plan.md#5-性能预算)
的 R0 第一次实测预算分配；数值是当前导入/渲染路径的性能记录，不是画面正确性或 golden 批准。

## 配置与来源

- 源码：main，干净提交 `9c83840801bb6879cdfe2c731ec2048aff1c4bcb`。本次只在测量后修改文档。
- Windows / MSVC Debug，`debug-msvc-vcpkg-ninja-gpu`，`DUCT_ENABLE_PROFILING=OFF`。
- **validation off**：基准临时配置明确写入 `validation = "disabled"`、
  `gpu_based_validation = false`（`tests/benchmark/rendering/bench_gpu_frame_timing.cpp:371–379`），
  Application 将它们传给 RHI（`engine/application/application.cpp:575–579`）。
  D3D12 不启用 debug layer / GPU-based validation（`d3d12_validation_diagnostics.cpp:77–81`）；
  Vulkan 不启用 validation layer / GPU-AV（`vk_instance.cpp:127–157`）。
- **shader 调试编译关闭**：运行时从仓库 `shaders/shader_packages.ductshader` 加载已提交的字节码，
  不随 C++ Debug 预设重新编译。实际使用的 scene、skybox、tonemap 共 12 个字节码的 SHA256 均匹配清单；
  6 个 SPIR-V 与 `glslangValidator -V -S <stage>` 默认编译的反汇编逐字一致，无调试信息；
  6 个 DXIL 的入口 shader flags 均为 0，无禁用优化位和调试信息块。
  [DXIL 合同](https://github.com/microsoft/DirectXShaderCompiler/blob/main/docs/DXIL.rst#shader-flags)
  规定 bit 0 对应 `/Od`。此处确认未使用调试/禁用优化模式，不宣称另开了 `-Os` 或 `-O3`。
  核查结果与反汇编保留在 `build/verification/R0/configuration-audit/`；无需因此重测。
- NVIDIA GeForce RTX 5060 Ti，驱动 616.56；Vulkan / D3D12，requested/actual present 均为 Immediate。
- glTF 样例 commit：`8ea0867004bd62e22abc5a80fc827f5e734a3833`。
  清单 SHA256：`d1a07a1a068b5081cb50a20284615c38de2eb2ff45b9cb52d88adbdfe72a60f1`。
  `duct_fetch_gltf_samples` 成功命中有效 stamp，全部 114 个文件重新逐项 SHA256 校验通过；
  最初逐文件下载的执行证据保留在 R0 交付记录。本轮未重复下载已校验的缓存。
- `--sample Sponza`，192496 顶点、786801 索引、25 个材质槽；方向光加 kiara_1_dawn，
  固定 600 帧环绕相机路线；每次 `--warmup-frames 120 --frames 600`，通过 Application scene 产品路径。
- 六组首次采样加两组 1440p 复测均 exit 0，每份 600 行，共 4800 帧；不混合不同运行的帧计算百分位。
- 原始 CSV、summary、完整命令、退出码、二进制 SHA256：
  `build/verification/R0/budget-run-20261015-185557/`，其中 `run.json`、`rechecks.json`、`summary.json`
  记录来源及统计。原先 `build/verification/R0/bench/` 的六份记录保留，不覆盖。

## 整帧 GPU 时间

全部单位为毫秒。P50/P99 用 nearest-rank；最慢 1% 是每次最慢六帧的均值，沿用基准程序口径。

| 后端 | 分辨率 | 运行 | 均值 | P50 | P99 | 最慢 1% 均值 | 最大值 |
|---|---|---|---:|---:|---:|---:|---:|
| Vulkan | 1920×1080 | 首次 | 0.502221 | 0.420768 | 0.810848 | 0.909579 | 1.112224 |
| Vulkan | 2560×1440 | 首次 | 0.587222 | 0.594528 | 0.806272 | 0.932245 | 1.039808 |
| Vulkan | 3840×2160 | 首次 | 1.059310 | 1.074016 | 1.441504 | 1.591547 | 2.030528 |
| D3D12 | 1920×1080 | 首次 | 0.432492 | 0.447488 | 0.789376 | 0.924805 | 0.977728 |
| D3D12 | 2560×1440 | 首次 | 0.553865 | 0.517568 | 0.776768 | 1.085893 | 1.813440 |
| D3D12 | 3840×2160 | 首次 | 0.963617 | 0.980448 | 1.234976 | 1.332320 | 1.396544 |
| Vulkan | 2560×1440 | 复测 | 0.594059 | 0.597664 | 1.001056 | 1.029963 | 1.057248 |
| D3D12 | 2560×1440 | 复测 | 0.509145 | 0.510240 | 0.779008 | 0.924123 | 1.150080 |

## 逐 pass GPU 时间

单元格为 **均值 / P99**，毫秒。CSV 中 scene_color 和 tonemap 列名后缀为 `/benchmark.viewport`。

| 后端 | 分辨率 / 运行 | scene_color | tonemap | scene_presentation | unattributed |
|---|---|---:|---:|---:|---:|
| Vulkan | 1080p 首次 | 0.475181 / 0.770336 | 0.026664 / 0.038848 | 0.000321 / 0.000352 | 0.000055 / 0.000128 |
| Vulkan | 1440p 首次 | 0.549935 / 0.767264 | 0.036918 / 0.039360 | 0.000323 / 0.000352 | 0.000046 / 0.000096 |
| Vulkan | 4K 首次 | 0.960993 / 1.342080 | 0.097950 / 0.103968 | 0.000323 / 0.000352 | 0.000044 / 0.000096 |
| D3D12 | 1080p 首次 | 0.403881 / 0.746528 | 0.026212 / 0.037856 | 0.000639 / 0.000672 | 0.001759 / 0.003072 |
| D3D12 | 1440p 首次 | 0.511859 / 0.712000 | 0.039588 / 0.062656 | 0.000639 / 0.000672 | 0.001780 / 0.002944 |
| D3D12 | 4K 首次 | 0.865584 / 1.118304 | 0.095246 / 0.100800 | 0.000645 / 0.000672 | 0.002142 / 0.002656 |
| Vulkan | 1440p 复测 | 0.556334 / 0.962848 | 0.037347 / 0.045152 | 0.000323 / 0.000352 | 0.000055 / 0.000192 |
| D3D12 | 1440p 复测 | 0.471889 / 0.719968 | 0.034805 / 0.053536 | 0.000641 / 0.000672 | 0.001810 / 0.002752 |

各 pass 包含其前置屏障；unattributed 仅含 pass 范围外的工作，包括 ExecuteFinalBarriers 和图外录制。
逐行按 CSV 数值核算，三 pass 加 unattributed 与 gpuFrameMs 的最大差为 0 ms。
此 Application 基准没有编辑器 UI，因此没有 editor_swapchain 列。

## 用于预算的边界

本轮所有同分辨率运行中，取整帧最慢 1% 均值的最大值，再向上取整到 0.1 ms，
得到 1080p / 1440p / 4K 基础预留 **1.0 / 1.1 / 1.6 ms**。
总目标和后续功能可分配余量只在计划 §5 维护，不在本文件建立第二份预算表。
这项取整是规划选择，不是置信区间或自动性能门禁；单帧最大值完整列出，不承诺每帧均落在预留内。

当前路径仍存在 R0 缺陷清单中的材质/导入问题；例如 material_asset_output.cpp:441–446 构造材质时
没有传入 alphaMode/cutoff/doubleSided，不能将这些基准当成完整正确的 Sponza 渲染成本。
R1 修复后重测基础成本，后续阴影、GI、多灯、后处理在各自规格中取得 pass 预算并核对总预算。

1440p 复测的均值相对首次为 Vulkan +1.16%、D3D12 -8.07%，保留全部记录。
复测频率日志覆盖启动 P3 与渲染 P0 的变化；没有锁频，没有把采样相关性当成波动的唯一根因。
旧 R0 版本和本轮的测量有差异，不据此声称发生了某项性能优化，也不把 GPU 时间倒数当成编辑器帧率。
