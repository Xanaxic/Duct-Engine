# R3a 第3–4片验证记录

日期：2026-10-19。受测源码为`59b347ea`加本文件所在提交的第3–4片改动。

精简结果保留于此；下文日志/CSV/图片文件名均相对本机原始证据目录：
`build/verification/r3-indirect-lighting/r3a-local-reflections/`。原始运行产物不入Git。

## 结果与范围

已完成纯数据组件、独立反射资产、冻结提取、每view K=8候选、每draw bounds mask，以及Vulkan/D3D12的局部specular选择和采样。基础仍是第1–2片的QueryIndirectLighting与诊断视图。资产字段/版本/身份与组件默认值先写入R3规格§6.2，再实施。

- ReflectionProbe：captureOffset=(0,0,0)，世界盒由LocalToWorld列长与世界位置决定（默认Transform为1米盒），priority=0，blendDistance=0.5米，reflection未指定。三个自动属性行与首行只读Reflection状态；reflection为普通属性但在Inspector排除，Scene持久化、引用扫描与clone保留引用。clone不携带资源缓存。
- ReflectionProbeResource：独立`.ductreflection`，DRFL little-endian格式1；104字节头，face-major RGBA16F完整cube mip链，capture/盒/priority/过渡/源SceneEntityId，源Scene AssetId、SourceRevision、依赖AssetId列表。稳定资产身份仍由AssetId持有。源依赖由第5片填充。
- 未指定引用是NotBaked，不参与选择；显式缺失/错误类型/损坏引用传播Result错误。
- B02先选priority降序→capture离相机距离升序→稳定SceneEntityId前8个；D02槽内再按priority→小体积→稳定ID排序。最高优先级覆盖集只取top-2，盒校正，边缘权重与global剩余项之和为1。
- 现有Environment组追加8个分别命名的cube；原UBO扩为400字节。不增加组、不使用非一致descriptor索引。局部只改specular，diffuse E仍全局。global-only沿原layout及准入条件。
- cube上传/驻留/事务回滚/卸载/预算驱逐/设备丢失和退休均由既有RenderResidency承担。每view/retired frame slot/draw mask的UBO与descriptor由Forward Environment持有。
- 没有capture、预滤波、bake任务/UI、来源菜单、新依赖、其他规格或Sponza场景保存。

## 构建与单元门禁

Windows使用watchdog + with_msvc_env；日常树`debug-msvc-vcpkg-ninja`，GPU树`debug-msvc-vcpkg-ninja-gpu`，parallel=2。最终构建包含Editor、相关单元、两个既有Forward GPU目标和既有GPU计时目标。

| 证据 | 结果 |
|---|---|
| build-daily-final-default-path.log | exit 0；duct_editor、Forward/runtime及编辑器资产目标 |
| build-gpu-final-default-path.log | exit 0；双后端Forward GPU与bench |
| duct_test_environment_resource-final.log | 8通过 |
| duct_test_environment_component-final.log | 5通过 |
| duct_test_render_environment_system-final.log | 13通过 |
| duct_test_editor_reflection_context-final.log | 5通过 |
| duct_test_forward_pipeline-delivery.log | 54通过 |
| duct_test_render_residency_unit-final.log | 43通过 |
| duct_test_gpu_runtime-final.log | 38通过 |
| duct_test_render_runtime-delivery.log | 63通过 |
| editor-assets-final.log | 107通过；AssetBrowserOperations/Projector/ProjectAssets |
| duct_test_scene_serializer.log | 47通过 |
| duct_test_scene_subtree_snapshot.log | 35通过 |

合计418个不同单元/CPU集成用例。覆盖排序、独立view容量、NotBaked、坏资源、序列化/clone、属性投影、权重和为1、top-2、负priority、边界与parallax平行轴。采样权重单元适配器编译实际共用shader数学代码，断言来自明确合同值；GPU期望值独立来自解析fixture颜色。

## GPU与图像

| 证据 | 结果 |
|---|---|
| gpu-vulkan-final.log / gpu-d3d12-final.log | 修改早期两个既有Forward目标各完整27/27通过（原21项+当时新增6项） |
| gpu-vulkan-delivery-final.log | 最终候选新增10/10通过，Required验证零warning/error |
| gpu-d3d12-delivery-final.log | 最终候选新增10/10通过，Required验证零warning/error |

未受后续局部修复影响的原21项结果复用；最终新增10项全部重跑。每后端本批覆盖31个不同GPU用例。

最终10项：单draw跨两个盒/盒外global/边缘过渡；最高priority同级小盒top-2；capture偏移后的方向面；粗糙度完整mip；全局diffuse E保持；阴影与诊断组合；重复帧驻留与引用清除后卸载；创建期ShaderLibrary释放后才启用局部profile；NotBaked；旧shader包global-only对照。

`tests/data/reflection_probes/`四个合成4×4 cube，每个三mips、1112字节文件（1008字节像素）。红/绿/粗糙度RGB/六方向颜色是已知输入，不用生产选择函数生成期望。读取真实资源格式，经SceneRenderer/Forward/Residency/RHI渲染和读回。

无探针：最终包与HEAD原包逐像素完全相等，旧包重拍自身也相等；NotBaked前后逐像素相等。两后端都为0差异，严于D3D12已批准容差。`global-artifact-equivalence.log`记录8份既有global/diagnostic SPIR-V/DXIL字节完全不变。global-only预处理HLSL语义token与HEAD相同；不为无变化代码重发DXIL，避免无意义编译器浮点重排。新local四组合均重新编译并验证。

实际读回图在`gpu-{vulkan,d3d12}/actual/`。已查看跨盒红/绿/蓝外部图，以及视差方向与roughness=0.5绿色mip图。图片核对用于本批解析fixture，不代替未来烘焙UI的人工作业验收。

## Shader及仓库门禁

| 证据 | 结果 |
|---|---|
| shader-validation.log | 29 shader源通过；glslang/SPIR-V validator/reflection及DXIL包校验 |
| static-access-check.log、四组*.spvasm/*.dxil.txt | 4个local SPIR-V没有NonUniform decoration/capability；4个DXIL所有createHandle的nonUniformIndex=false |
| clang-format.log | 固定22.1.4，36个受影响C++文件通过 |
| error-policy.log | 1194生产文件通过 |
| archmap-check.log / archmap-generate.log / archmap-generated.log | 全部clean；CMake只在已有目标追加源/fixture定义；无生成文件差异 |
| archmap-tests.log | 13通过 |
| test-edits.log | 8个已有测试路径，逐项理由如下 |
| diff-check.log | git diff --check通过 |

### 已有测试修改理由（无删除或放宽既有断言）

| 路径（仓库相对） | 理由 |
|---|---|
| tests/benchmark/rendering/CMakeLists.txt | 给既有计时目标提供解析fixture目录定义，不增加目标或依赖 |
| tests/benchmark/rendering/bench_gpu_frame_timing.cpp | 增加none/two-boxes和shader-root对照输入；默认none，原计时范围、600帧轨道、指标口径不变 |
| tests/integration/rendering/CMakeLists.txt | 双后端既有Forward目标共用fixture目录 |
| tests/integration/rendering/test_forward_transparency.cpp | 新增10项真实Forward路径探针用例；解析纹理和BRDF LUT消除材质fallback干扰；既有测试保留 |
| tests/unit/editor_framework/test_editor_reflection_context.cpp | 组件四个反射字段/AssetId访问器；Inspector只投影三个自动编辑行与一行只读状态 |
| tests/unit/rendering/CMakeLists.txt | 新单元源进入已有environment目标并提供fixture路径 |
| tests/unit/resource/CMakeLists.txt | 独立资产格式测试进入已有environment资源目标 |
| tests/unit/scene/CMakeLists.txt | 组件默认值、序列化与clone测试进入已有environment组件目标 |

## 运行设置与已修问题

测试EXE的PATH包含共享vcpkg的debug/bin和bin。Vulkan GPU门禁发现系统OBS的x86/x64 implicit-layer重复manifest，启动即出现warning；仅该命令环境把`VK_IMPLICIT_LAYER_PATH`指向本证据目录的空`empty-implicit-layers`，仍显式开启Required验证。未改注册表或全局环境。[Vulkan Loader说明](https://github.com/KhronosGroup/Vulkan-Loader/blob/main/docs/LoaderLayerInterface.md)。性能运行撤销此覆盖，与起点before运行相同。

实现过程中修复的实际问题：
1. 局部组layout和实际draw绑定必须成对切换，不能先绑定global组再交给local PSO。
2. Application创建期ShaderLibrary短于延迟创建local profile；保留借用指针会崩溃。Forward现在持有创建输入的值快照，GeometryPass复制package后释放，并加真实生命周期回归。
3. 无探针诊断逐帧push空来源行造成多层复制分配；现只对Ready候选view生成行，无候选跳过draw bounds/mask，保留默认轻路径。
4. capture处于盒面时parallax出口方向可为零；按几何方向极限使用反射ray，平行轴不做0/0。

早期`perf-*`、`after-vulkan-*`、`*-instruction-diff.txt`属于定位过程，不是交付计时/字节码。以下只使用`delivery-*`最终运行及最初`before-*`。

## 1080p最终配对性能

DamagedHelmet + DirectionalLight（开启，CSM关闭）+ kiara_1_dawn；1920×1080；120帧预热+600帧测量；固定600帧相机轨道；Requested/actual Immediate一致。无并行构建或其他本任务测试。GPU frame范围排除Present和CPU等待；CPU列为wall帧时，含等待。P99由各次原始逐帧数据nearest-rank计算，不把pass P99相加。

两盒输入为模型中心附近相邻世界盒，分别用红/绿完整mip fixture；该测量不代表全屏重叠最坏覆盖或整个R3完成后的预算。

### none→two-boxes→two-boxes→none（ABBA）

| 后端/顺序/输入 | CPU avg/P99 ms | GPU frame avg/P99 ms | scene_color avg/P99 ms |
|---|---:|---:|---:|
| vulkan/1/none | 2.036120/4.335600 | 0.134412/0.281664 | 0.113407/0.121344 |
| vulkan/2/two-boxes | 2.158393/4.530500 | 0.139220/0.314272 | 0.117630/0.275104 |
| vulkan/3/two-boxes | 2.061494/4.742300 | 0.138212/0.162816 | 0.117448/0.137888 |
| vulkan/4/none | 1.901700/4.637200 | 0.134227/0.279200 | 0.112945/0.121568 |
| d3d12/1/none | 2.109002/4.694300 | 0.096323/0.125504 | 0.075792/0.093856 |
| d3d12/2/two-boxes | 2.219249/4.571100 | 0.100317/0.105344 | 0.079967/0.084992 |
| d3d12/3/two-boxes | 2.235675/4.547200 | 0.100178/0.104928 | 0.079958/0.084864 |
| d3d12/4/none | 2.211844/4.689200 | 0.095752/0.100224 | 0.075467/0.080320 |

| 后端 | HEAD起点GPU avg | 最终none avg | 两盒avg | 两盒新增GPU avg | scene_color新增avg |
|---|---:|---:|---:|---:|---:|
| vulkan | 0.214925 | 0.134319 | 0.138716 | +0.004397 | +0.004363 |
| d3d12 | 0.094768 | 0.096037 | 0.100247 | +0.004210 | +0.004333 |

本次两盒平均新增GPU成本：Vulkan **0.004397 ms**，D3D12 **0.004210 ms**。两组顺/逆配对的最大新增平均值约0.004808 ms；在D11的1080p 1 ms总预算中暂记 **0.005 ms**，后续capture/producer/更复杂覆盖仍须累计，不能把剩余额度宣称为完整R3成绩。1440p/4K不在本次配对范围。

### 无探针的同指令控制

下面仅替换HEAD与当前shader根；同一最终EXE、同一无探针场景，8份实际global字节码相同。此控制用来辨认计时波动，不冒充旧CPU实现的AB对照。

| 后端/顺序/shader根 | CPU avg/P99 ms | GPU frame avg/P99 ms |
|---|---:|---:|
| vulkan/1/baseline-shaders | 2.080641/4.497900 | 0.134280/0.156384 |
| vulkan/2/current | 1.973778/4.377500 | 0.137169/0.210496 |
| vulkan/3/current | 2.012251/4.516800 | 0.179365/0.357856 |
| vulkan/4/baseline-shaders | 2.009572/4.493200 | 0.134097/0.143520 |
| d3d12/1/baseline-shaders | 2.238271/4.749600 | 0.095038/0.122720 |
| d3d12/2/current | 2.156906/4.777800 | 0.095674/0.100384 |
| d3d12/3/current | 2.197416/4.594000 | 0.095266/0.100032 |
| d3d12/4/baseline-shaders | 2.062277/4.523500 | 0.094533/0.100000 |

无探针结论：实际global shader工作、descriptor布局、输出均未增加。最终none GPU均值Vulkan低于起点，D3D12比单次起点高0.001270 ms；同字节码控制也有计时波动（包括一次Vulkan 0.179365 ms），不能把计时器的正负差直接归因于新shader。

CPU wall均值：起点Vulkan/D3D12为1.936742/1.947582 ms；最终none为1.968910/2.160423 ms。它包含调度与呈现/等待，且起点只有一次运行；保留该上升，不宣称测得CPU零增量。没有专门的CPU工作时长/旧CPU同场配对，不能据此作CPU因果结论。D11此处记账的是实际GPU frame新增成本。

原始逐次数据：`delivery-perf-*.csv`、`delivery-control-*.csv`及同名summary/log；全部16次均为600测量帧，另各120预热帧。

## 重跑入口

```powershell
# 配置PATH后；GPU验证额外按上文隔离系统implicit layers
$env:DUCT_INDIRECT_BASELINE_SHADER_ROOT = 'D:/Projects/Duct-Engine/build/verification/r3-indirect-lighting/r3a-local-reflections/baseline-shaders'
$env:DUCT_GPU_GATE_CASE_ARTIFACT_DIR = 'D:/Projects/Duct-Engine/build/verification/r3-indirect-lighting/r3a-local-reflections/gpu-vulkan' # 目录须已存在
.\tools\run_with_watchdog.ps1 -- build/debug-msvc-ninja-gpu/tests/integration/rendering/duct_test_forward_transparency.exe '--gtest_filter=ForwardLocalReflections.*' --gtest_color=no
# D3D12换成duct_test_d3d12_forward_pipeline.exe与gpu-d3d12目录
# 性能先撤销VK_IMPLICIT_LAYER_PATH；依次none/two-boxes/two-boxes/none
.\tools\run_with_watchdog.ps1 -- build/debug-msvc-ninja-gpu/tests/benchmark/rendering/duct_bench_gpu_frame_timing.exe --backend vulkan --width 1920 --height 1080 --warmup-frames 120 --frames 600 --reflection-probes two-boxes --out 'D:/Projects/Duct-Engine/build/verification/r3-indirect-lighting/r3a-local-reflections/rerun.csv'
```

## 后续真实依赖

**摩擦/缺口：** 第5片的项目资产事务/目录发布触及OVR-009冻结的ManifestAssetKind；须另批批准stable-ID资产种类注册表转换后接入，不能扩枚举或借EnvironmentMap别名。本片已实现独立类型/加载/驻留和采样，不把未实施的发布链计为完成。
