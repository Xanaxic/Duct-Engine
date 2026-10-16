# Rendering 验证合同

核查日期：2026-10-02。供 RF 后续功能和渲染维护任务选择真实验证入口；这份参考不启动任何未来功能，
也不以测试 target 存在证明功能已实现。模块职责以当前架构文档、源码和 accepted ADR 为准。

## 1. 验证范围与测试目标

按 [维护规则 §2](../../engineering/code-maintenance.md#2-按影响选择验证) 选择受影响目标和测试。
下表是已有入口，不要求每次维护全跑。RHI 输出、同步或生命周期改动必须保留对应真实后端 gate；
CPU mock、构建成功和人工视觉验收分别表达，不互相替代。

| 组 | 当前 CMake target |
|---|---|
| 公共合同 | `duct_test_render_core`、`duct_test_render_runtime`、`duct_test_forward_pipeline` |
| CPU scene | `duct_test_scene_renderer_unit`、`duct_test_scene_renderer_visibility`、`duct_test_render_item_batch`、`duct_test_culling_system` |
| scene inputs/binding | `duct_test_render_camera_system`、`duct_test_render_lighting_system`、`duct_test_render_environment_system`、`duct_test_forward_frame_uniforms` |
| assets/GPU preparation | `duct_test_material`、`duct_test_shader`、`duct_test_render_residency_unit` |
| post/overlay | `duct_test_postprocess`、`duct_test_analytic_grid_overlay`、`duct_test_editor_selection_outline` |
| application/editor | `duct_test_application_render_path`、`duct_test_editor_viewport_camera`、`duct_test_editor_viewport_picker`、`duct_test_editor_viewport_input_router` |
| Vulkan product | `duct_test_forward_transparency`、`duct_test_gpu_real_model_e2e`、`duct_test_forward_real_model_golden`、`duct_test_scene_renderer_integration`、`duct_test_scene_renderer_e2e` |
| D3D12 product | `duct_test_d3d12_forward_pipeline`、`duct_test_d3d12_real_model_e2e` |

target 不等于 CTest case 名。聚合 target 不能代替实际测试执行；新行为优先进入对应已有 suite。
执行时核对当前接线，逐组确认过滤器匹配非零，不用一个大 regex 掩盖漏测。

real-model golden 的 `Manifest/RealModelGolden` 参数来自
[`gltf_samples_manifest.json`](../../../tests/data/gltf_samples_manifest.json)，由 CMake 配置时生成
共享样例数据；清单变化会触发重配置。样例档位与基线许可范围遵循
[R-U1a / R-U3](../../plans/rendering-sample-scenes-plan.md#2-评审裁定)。资产缺失沿用 skip，
基线缺失必须失败并保留实际图像。基线路径为 `tests/data/golden/real_model/<backend>/<name>.ppm`，
实际图像为构建树的 `verification/real_model_golden/<backend>/<name>.ppm`；只有用户视觉验收后才入基线。
既有 Helmet 专用纹理/材质断言仍由非基线 e2e 用例覆盖。

人工对照入口与 golden 独立：`duct_bench_real_model_comparison_vulkan` /
`duct_bench_real_model_comparison_d3d12` 的 `Manifest/RealModelComparison` 参数组覆盖清单全部样例，
通过同一个 Forward 渲染/读回函数写 PNG，不读取、写入或比较 baseline。目标位于默认不构建的
`tests/benchmark/`，带 `benchmark;gpu` label，排除于 `debug-msvc-ninja-no-benchmark`。
GPU 预设下显式构建，再用 `--gtest_filter=Manifest/RealModelComparison.*` 运行。
`DUCT_REAL_MODEL_CAPTURE_DIR` 指定输出根目录（默认仓库 `build/verification/R0/capture`），
后端各用一个子目录；`DUCT_REAL_MODEL_CAPTURE_WIDTH/HEIGHT` 默认 512，
`DUCT_REAL_MODEL_CAMERA=front|oblique` 指定正面或固定斜上方位；未指定时 Sponza 使用室内中庭机位，
其他样例使用 oblique。Sponza 的位置/目标点采用居中后的模型坐标，机位位于无遮挡的中庭通道中线，
从接近地面的高度稍向上观察材质与内部结构。
`DUCT_REAL_MODEL_CAMERA_FOV_DEGREES` 指定垂直视角，默认 60°；原 golden 不读取这些出图参数。
每张图附相机 JSON；整模取景复用 FrameCameraBounds，室内机位指定目标点与距离，
均使用既有方向光与 kiara_1_dawn。此机位选择只影响人工对照入口，不改变 golden 或性能基准路线。
同一 opt-in 目标的 `Manifest/ProjectImportComparison` 通过 ProjectAssets 记录项目导入结果。
这些本地对照图不构成基线批准，非 CC0/CC-BY 素材仍遵守 R-U1a。

## 2. Windows 执行方式

工作目录使用已确认 checkout；日常只走 `debug-msvc-vcpkg-ninja` → `build/debug-msvc-ninja`，
不并发启动同一树的 Ninja。复用已有 cache；只在树缺失或接线需要时 configure。

```powershell
git status --short
git rev-parse HEAD
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_render_core duct_test_render_runtime duct_test_forward_pipeline
.\tools\with_msvc_env.ps1 ctest --test-dir build/debug-msvc-ninja/tests/unit/rendering -N
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --test-dir build/debug-msvc-ninja/tests/unit/rendering --output-on-failure --no-tests=error -R '^duct_test_render_runtime(::|$)'
```

示例只展示命令形状。实际覆盖由改动及模块合同决定；局部 CTest 发现仍无法隔离时，使用已有测试二进制
及准确的 gtest 过滤器。全量 build/CTest 用于治理波次集成，按维护规则复用同一源码上的有效证据。

## 3. GPU、平台与工程门禁

真实 GPU/golden/失败证据使用现有 manifest 和 runner；新增或删除 case 必须说明原因。
GPU 专用树用完按 AGENTS 清理，不能替代日常树。需要 samples 时单独构建已有获取目标。

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja-gpu-assets
.\tools\run_with_watchdog.ps1 -IdleTimeoutSeconds 600 -TimeoutSeconds 1800 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -IdleTimeoutSeconds 600 -TimeoutSeconds 3600 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu
.\tools\run_with_watchdog.ps1 -- python tools/ci/run_gpu_rendering_gate.py --preset debug-gpu --manifest tools/ci/rendering_gpu_gate_manifest.json --strict-no-skips
.\tools\run_with_watchdog.ps1 -- .\tools\run_wsl_linux_verification.ps1 -Compiler both
python tools/check_include_boundaries.py --root .
```

GPU/WSL gate 按实际模块及平台影响执行；环境不可用时报告原因，不能用 skip、旧产物或 CPU 结果称通过。
修改 include checker 时运行对应 Python tests。archmap 触发范围按 AGENTS；触发时运行
`archmap check`、`archmap generate`、`archmap check --generated`、`pytest tools/archmap/tests` 和
`git diff --check`。无 console script 使用 `python -m archmap.cli`。生成文件不手改。

原始输出放忽略的 `build/verification/<task>/`，正式参考只保留版本、配置、场景、结果和必要精简证据。
用户保留的人工视觉验收不能被自动测试替代。

样例获取目标按清单逐文件下载 pinned raw URL 并校验 SHA256；构建树 `.stamp` 记录 commit 与
清单字节的 SHA256。stamp 相同且所有列出的文件存在时才跳过下载，失败不保留成功 stamp。

## 4. 图像与性能判定

`duct_bench_gpu_frame_timing --sample <name>` 从同一份生成的清单数据选择模型，默认
`DamagedHelmet`；例如 `--sample Sponza --backend d3d12 --width 2560 --height 1440`。
glTF 多文件依赖与 GLB 均按清单装配，材质按 mesh 实际槽号选择；仍走
`Application::Create` / `RenderOneFrame` 的 scene 产品路径。

同后端、同驱动、同 scene/assets/shaders/config、同 extent/camera/time 比较迁移前后图像。
优先逐像素一致；若已有 fixture 的确定性噪声要求容差，在修改前测定并记录，不能事后放宽。
新差异先查 pass/load/store、颜色、alpha、排序、相机和绑定；非确定性无法解释就停下报告。

记录 CPU capture/preparation/build 与 GPU 时间、draw/pass/upload-submit 数、persistent/transient
峰值。在相同内容下 pass/draw/upload-submit 数不得因拆模块无故增加；抽样 CPU/GPU 时间显著
变化须复测并定位。性能噪声不编造硬阈值。GPU 时间以 `duct_bench_gpu_frame_timing` 的整帧与
逐 pass timestamp 为准，统计口径按 [rendering-sample-scenes-plan §5](../../plans/rendering-sample-scenes-plan.md#5-性能预算)。
授权来源：用户同意 rendering-sample-scenes-plan P0 及其 UI/屏障归属修正。每个 pass 含前置
屏障，editor_swapchain 含其 UI；unattributed 只含计时 pass 范围之外的工作。未提供的内存峰值
明确记“未测量”和原因，不以 CPU wall time 冒充 GPU 时间。一次 residency transaction 不代表本帧只有
一次 GPU upload：当前 frame UBO 另有 UploadBuffer/ConsumeUpload，按类别对比实际提交次数。
graph 图和 mock 证明声明/错误合同，真实 GPU 图像证明渲染，用户操作证明人工体验；三者分列。

## 5. 架构验收（Deferred 为设计检查场景）

| 必须能回答的问题 | 合格证据 | 不合格做法 |
|---|---|---|
| 谁更新世界并准备 CPU 场景？ | runtime-owned scene source 的真实入口和一次调用测试 | Forward 内部 scheduler 换名 |
| 新 Pipeline 怎样获得相机/场景？ | 同一 typed source/frame + View request，按 serial 校验 | 复制 Tick、偷读 Editor/World |
| Deferred 能否自己建立 G-buffer 和 lighting 顺序？ | BuildGraph 由所选 pipeline 决定 attachments/pass，公共层只要求输出/生命周期 | 公共阶段枚举强制 scene_color=完整 PBR |
| Deferred 需要复制哪些东西？ | 只需其实际 geometry/material pass bindings 与算法；复用 scene input、资源身份和基础服务 | 复制 ECS 调度、资产扫描、窗口处理 |
| Post/overlay 是否读取 Forward 私有目标？ | typed current graph semantics 和 optional output contract | `dynamic_cast<Forward...>` / private target accessor |
| 描边是谁生产覆盖？ | Geometry mask producer；Editor 仅 ID；outline 仅合成 | Editor 获得 VB/IB 再重放 |
| GI/阴影等没实现时是什么状态？ | 未实现，现有 IBL 仍工作；没有假 registry/flags | 用 Disabled/mock 声称已支持 |
| 谁拥有 persistent GPU 对象？ | owner + real retirement token 路径/负测 | FrameGraph Reset 顺带释放一切 |
| snapshot 到底保证什么？ | owning CPU 数据、帧内资源引用规则、错帧/失败测试 | 复制 span 后称跨线程安全 |
| 当前是否支持 Deferred？ | 明确尚未实现，仅完成接入边界整理 | recording provider/test double 被称为 Deferred renderer |
